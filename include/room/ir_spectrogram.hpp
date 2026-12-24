#pragma once
/**
 * @file ir_spectrogram.hpp
 * @brief Az impulzusválasz idő–frekvencia képe: zaj vagy zengés. A zengés a hang megérkezése után indul és elhalkul, az
 *        állandó zaj (brumm) vízszintes csík, ami a megérkezés előtt is ott van.
 *
 * Tisztán számoló függvény (foglal): csak a mérés utáni háttérszálról hívandó, a valós idejű szálról soha.
 *
 * Módszer (tankönyvi rövid idejű Fourier-elemzés): minden cella egy Hann-ablakos DFT értéke. Az ablak kSpecCycles periódus
 * hosszú, kSpecMinWindowSec és kSpecMaxWindowSec között: a mélyben így válik szét két szomszédos zengés, a magasban így
 * marad éles az idő. Az ablak hosszát frekvenciánként megadjuk (winMs): ennél finomabb időbeli részlet a képen nincs.
 *
 * A megérkezés (a fő csúcs, t = 0) két oldalának ablakai soha nem lógnak át egymásra:
 *  - t ≥ 0: az ablak bal fele legfeljebb a megérkezésig nyúl. Különben a zengés már a hang előtt látszana, mintha zaj volna.
 *  - t < 0: csak a megérkezés előtti minták. A megtartott válasz itt legfeljebb 0,1 s (deconvPreMs): ha ebbe kPreMinCycles
 *    periódus sem fér, nincs érték (NaN), mert ott nem dönthető el, volt-e zaj. Az elő-rész alján (50–100 Hz) a
 *    dekonvolúció is szétken valamennyit a csúcs elé, ezért a biztos adat a mérés előtti csendé (noiseDb).
 *
 * Szint: egy állandó szinusz szintje minden időpontban ugyanaz (a megérkezés utáni fél ablaknyi részt kivéve, ott
 * legfeljebb 6 dB-lel kisebb), a közvetlen hangé t = 0-nál a frekvenciamenet. 0 dB a kép legnagyobb értéke t ≥ 0-nál.
 */

#include "room_resonances.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace aqulify::room {

constexpr double kSpecCycles = 10.0;
constexpr double kSpecMinWindowSec = 0.010;
constexpr double kSpecMaxWindowSec = 0.400;
constexpr double kSpecGuardSec = 0.004;        // a csúcs előtti ennyi a közvetlen hang felfutásáé
constexpr double kSpecLowBandHz = 380.0;       // eddig a csökkentett mintavételű jelből (a reso::lowBand 400 Hz-ig egyenes)
constexpr double kSpecFloorDb = -120.0;
// Méretkorlát: a válasz és a számítás ideje a cellák számával arányos
constexpr int kSpecMinSlices = 10, kSpecMaxSlices = 240;
constexpr int kSpecMinPoints = 10, kSpecMaxPoints = 240;
constexpr int kSpecMaxCells = 30000;
constexpr double kSpecMinRangeMs = 50.0, kSpecMaxRangeMs = 3000.0;

struct SpectrogramParams {
    double rangeMs = 800.0;   // a megérkezés utáni rész (előtte a teljes megtartott elő-rész látszik)
    int slices = 120;         // időpontok
    int points = 120;         // frekvenciák (log-rács)
    double fMin = 20.0;
    double fMax = 20000.0;
};

struct SpectrogramView {
    bool ok = false;
    std::vector<float> tMs;                // a megérkezéshez képest; a 0 mindig rajta van
    std::vector<float> freq;
    std::vector<float> winMs;              // frekvenciánként az ablak hossza
    std::vector<std::vector<float>> db;    // [idő][frekvencia]; NaN: ott nem dönthető el
    std::vector<float> noiseDb;            // a mérés előtti csend ugyanezen a skálán; NaN: nem megbízható; üres: nincs adat
    double preMs = 0.0;                    // a megtartott elő-rész
    double preMinHz = 0.0;                 // ez alatt a t < 0 oldal üres
};

namespace spec {

/** Egy frekvenciára lekevert jel: z[i] = x[i]·e^(−jωt). A t0 az első minta ideje a megérkezéshez képest (s). */
struct Mixed {
    std::vector<std::complex<double>> z;
    double fs = 0.0, t0 = 0.0;
};

template <class T> void mix(const std::vector<T>& x, double fs, double t0, double hz, Mixed& m) {
    m.fs = fs;
    m.t0 = t0;
    m.z.resize(x.size());
    const std::complex<double> step = std::polar(1.0, -2.0 * reso::kPi * hz / fs);
    std::complex<double> r(1.0, 0.0);
    for (size_t i = 0; i < x.size(); ++i) {
        m.z[i] = static_cast<double>(x[i]) * r;
        r *= step;
        if ((i & 1023) == 1023) r /= std::abs(r);
    }
}

struct Frame { double amp = 0.0, sumW = 0.0; };

/** Hann-ablak a tc körül, külön bal és jobb félszélességgel (s); az ablak csúcsa 1. */
inline Frame frame(const Mixed& m, double tc, double left, double right) {
    Frame f;
    const long n = static_cast<long>(m.z.size());
    const double c = (tc - m.t0) * m.fs, l = left * m.fs, r = right * m.fs;
    const long a = std::max(0L, static_cast<long>(std::ceil(c - l))), b = std::min(n - 1, static_cast<long>(std::floor(c + r)));
    std::complex<double> s(0.0, 0.0);
    // cos(π·(i − c)/h) forgatással, félablakonként
    auto run = [&](long from, long to, double half) {
        if (to < from || !(half > 0.0)) return;
        const std::complex<double> st = std::polar(1.0, reso::kPi / half);
        std::complex<double> q = std::polar(1.0, reso::kPi * (static_cast<double>(from) - c) / half);
        for (long i = from; i <= to; ++i) {
            const double w = 0.5 * (1.0 + q.real());
            s += w * m.z[static_cast<size_t>(i)];
            f.sumW += w;
            q *= st;
        }
    };
    const long mid = std::clamp(static_cast<long>(std::ceil(c)), a, b + 1);
    run(a, mid - 1, l);
    run(mid, b, r);
    f.amp = std::abs(s);
    return f;
}

/** A Hann-ablak átvitele a közepéhez (1) képest, ha a vonal az ablak binjeiben u-ra van. */
inline double hannGain(double u) {
    u = std::fabs(u);
    if (u < 1e-6) return 1.0;
    if (std::fabs(u - 1.0) < 1e-6) return 0.5;
    return std::fabs(std::sin(reso::kPi * u) / (reso::kPi * u * (1.0 - u * u)));
}

}  // namespace spec

/**
 * @param ir       a hosszú impulzusválasz (StoredIr::ir)
 * @param peakPos  a fő csúcs helye benne (tört minta): a megérkezés, t = 0
 * @param noise    a mérés előtti csend elemzése, ha van (noiseDb)
 * A paramétereket a határokra vágja; ha az impulzusválasz rövidebb a kért időnél, a kép is.
 */
inline SpectrogramView computeSpectrogram(const std::vector<float>& ir, double peakPos, uint32_t sr, const SpectrogramParams& p = {},
                                          const NoiseProfile* noise = nullptr, const std::vector<FreqPoint>& micCal = {}) {
    SpectrogramView out;
    if (sr < 8000 || ir.empty() || !(peakPos >= 0.0) || !(peakPos < static_cast<double>(ir.size())) || !std::isfinite(p.rangeMs) ||
        !std::isfinite(p.fMin) || !std::isfinite(p.fMax) || !reso::allFinite(ir))
        return out;
    const double fMin = std::max(p.fMin, 10.0), fMax = std::min(p.fMax, 0.45 * sr);
    if (!(fMax > fMin * 1.01)) return out;
    const int points = std::clamp(p.points, kSpecMinPoints, kSpecMaxPoints);
    const int slices = std::min(std::clamp(p.slices, kSpecMinSlices, kSpecMaxSlices), kSpecMaxCells / points);

    auto windowSec = [](double f) { return std::clamp(kSpecCycles / f, kSpecMinWindowSec, kSpecMaxWindowSec); };
    const double pre = peakPos / sr, end = static_cast<double>(ir.size()) / sr - pre;
    // Az utolsó időpont ablaka is beleférjen a válaszba
    const double range = std::min(0.001 * std::clamp(p.rangeMs, kSpecMinRangeMs, kSpecMaxRangeMs), end - 0.5 * windowSec(fMin) - 0.01);
    if (!(range >= 0.001 * kSpecMinRangeMs)) return out;
    // Egyenletes időrács, amelyen a 0 rajta van
    const int nPre = static_cast<int>(std::floor(pre / (pre + range) * (slices - 1)));
    const double step = range / (slices - 1 - nPre);
    for (int i = 0; i < slices; ++i) out.tMs.push_back(static_cast<float>(1000.0 * step * (i - nPre)));
    out.preMs = 1000.0 * pre;
    const double preUse = pre - kSpecGuardSec;
    out.preMinHz = preUse > 0.0 ? reso::kPreMinCycles / preUse : std::numeric_limits<double>::infinity();

    const reso::LowBand low = reso::lowBand(ir, sr, peakPos);
    const bool haveNoise = noise && noise->ok && !noise->floorHz.empty() && noise->floorHz.size() == noise->floorPow.size();
    out.db.assign(static_cast<size_t>(slices), std::vector<float>(static_cast<size_t>(points), std::numeric_limits<float>::quiet_NaN()));
    auto toDb = [](double amp) { return static_cast<float>(20.0 * std::log10(std::max(amp, 1e-15))); };
    spec::Mixed m;
    for (int k = 0; k < points; ++k) {
        const double f = fMin * std::pow(fMax / fMin, static_cast<double>(k) / (points - 1));
        const double L = windowSec(f), half = 0.5 * L;
        out.freq.push_back(static_cast<float>(f));
        out.winMs.push_back(static_cast<float>(1000.0 * L));
        double scale = 1.0;
        if (f <= kSpecLowBandHz && !low.y.empty()) {
            spec::mix(low.y, low.fs, low.t0, f, m);
            scale = low.factor;   // a ritkított jel DFT-je ennyivel kisebb
        } else {
            spec::mix(ir, sr, -pre, f, m);
        }
        const double fullW = half * m.fs;   // a teljes Hann-ablak súlyösszege
        for (int i = 0; i < slices; ++i) {
            const double t = step * (i - nPre);
            double amp;
            if (i >= nPre) {
                amp = scale * spec::frame(m, t, std::min(half, t + kSpecGuardSec), half).amp;
            } else {
                // A megérkezés előtt: legfeljebb a megtartott rész hosszú ablak; ahol kilógna, a széléhez húzva
                const double w = std::min(L, preUse);
                if (f < out.preMinHz) continue;
                const spec::Frame fr = spec::frame(m, std::clamp(t, -pre + 0.5 * w, -kSpecGuardSec - 0.5 * w), 0.5 * w, 0.5 * w);
                if (!(fr.sumW > 0.0)) continue;
                amp = scale * fr.amp * fullW / fr.sumW;   // a rövidebb ablak súlyával: az állandó vonal szintje ugyanaz
            }
            out.db[static_cast<size_t>(i)][static_cast<size_t>(k)] = toDb(amp);
        }
        if (haveNoise) {
            double pw = std::numeric_limits<double>::quiet_NaN();
            if (f >= noise->trustLowHz) {
                const auto it = std::lower_bound(noise->floorHz.begin(), noise->floorHz.end(), f);
                size_t j = std::min(noise->floorHz.size() - 1, static_cast<size_t>(it - noise->floorHz.begin()));
                if (j > 0 && f / noise->floorHz[j - 1] < noise->floorHz[j] / f) --j;
                pw = noise->floorPow[j] * 0.375 * L * sr;   // a Hann-ablak Σw²-e
                for (const auto& s : noise->lines) {
                    const double a = 0.5 * s.irAmp * half * sr * spec::hannGain((f - s.hz) * L);
                    pw += a * a;
                }
            }
            out.noiseDb.push_back(std::isfinite(pw) ? toDb(std::sqrt(pw)) : std::numeric_limits<float>::quiet_NaN());
        }
    }

    // Mikrofon-kalibráció, majd 0 dB = a kép legnagyobb értéke a megérkezéstől
    std::vector<FreqPoint> cal;
    for (float f : out.freq) cal.push_back({ f, 0.0f, 0.0f });
    applyMicCalibration(cal, micCal);
    float ref = -std::numeric_limits<float>::infinity();
    for (int i = nPre; i < slices; ++i)
        for (int k = 0; k < points; ++k) ref = std::max(ref, out.db[static_cast<size_t>(i)][static_cast<size_t>(k)] + cal[static_cast<size_t>(k)].magDb);
    if (!(ref > -280.0f)) return SpectrogramView{};   // néma válasz
    auto finish = [&](std::vector<float>& row) {
        for (size_t k = 0; k < row.size(); ++k)
            if (std::isfinite(row[k])) row[k] = std::max(static_cast<float>(kSpecFloorDb), row[k] + cal[k].magDb - ref);
    };
    for (auto& row : out.db) finish(row);
    finish(out.noiseDb);
    out.ok = true;
    return out;
}

}  // namespace aqulify::room
