#pragma once
/**
 * @file room_resonances.hpp
 * @brief A szoba zengéseinek (rezonanciáinak) listája a megtartott impulzusválaszból, külön az állandó zajok listája,
 *        és a mérés előtti csend zajgörbéje a mért görbe frekvenciarácsán.
 *
 * Tisztán számoló függvények (foglalnak): csak a mérés utáni háttérszálról hívandók, a valós idejű szálról soha.
 * A mérés a csend elemzését (NoiseProfile) a ponttal együtt őrzi meg (stored_point.hpp); a zengéslista kérésre készül
 * (room_analysis.hpp, "resonances").
 *
 * Alapelv (tankönyvi teremakusztika és módusanalízis):
 *  - A szoba egy sajátmódusa a gerjesztés után lecsengő szinusz: e^(−d·t)·cos(ω·t + φ), T60 = ln(1000) / d.
 *  - Véges ablak DFT-binjein az ilyen jel spektruma pontosan c / (1 − e^((−d + jω − jω_m)/fs)). A módusokat egy keskeny
 *    sávban együtt illesztjük (legkisebb négyzetek; a lineáris együtthatók kivetítve, a frekvencia és a csillapítás
 *    csillapított Gauss–Newton-lépésekkel), a sávon kívüli módusok hatását másodfokú háttér írja le. Nincs sávszűrő,
 *    ezért a szűrő saját lecsengése sem torzítja a T60-at.
 *  - Az állandó zaj (brumm, ventilátor) nem cseng le: a dekonvolúció után is állandó szinusz (a felvétel és az inverz
 *    szűrő konvolúciója lineáris, időfüggetlen), ezért d ≈ 0.
 *
 * Miből dől el, hogy valami a hang megérkezése ELŐTT is ott volt:
 *  1. a felvétel mérőjel előtti csendjéből (computeNoiseProfile, 0,8 s: ±2,5 Hz-es felbontás): ez a biztos út;
 *  2. a mérőjel utáni csendből (megerősítés);
 *  3. az impulzusválaszból: a farkában nem cseng le, és a csúcs előtti részben is megvan.
 * A 3. út önmagában gyenge. A megtartott válasz a csúcs előtt legfeljebb 0,1 s (deconvPreMs), ez 20 Hz-en 2, 50 Hz-en
 * 5 periódus, a felbontása 10 Hz. Ráadásul a sáv alján a dekonvolúció eredménye a csúcs elé is szétterül. Ezért
 * kPreMinCycles periódus alatt (0,1 s-nál: 50 Hz alatt) a csúcs előtti részből nem következtetünk (Seen::Unknown), és a
 * csak az impulzusválaszból talált állandó zaj ott bizonytalan.
 *
 * Bizonytalanság: a kiírható érték mellett mindig ott a hibája (az illesztés kovarianciája és az önellenőrző illesztések
 * – más kezdőpont, más sávszélesség, kVariants – eltérése együtt), és jelzők mondják meg az okot (ResonanceFlag). Ha nincs
 * elfogadható illesztés, vagy a T60 hibája nagyobb az érték felénél, a T60 NaN: a csúcs helye és szintje marad meg.
 */

#include "deconv.hpp"
#include "hum_remove.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace aqulify::room {

/** A bizonytalanság okai (bitmező). */
enum ResonanceFlag : uint32_t {
    kResWeakFit = 1u << 0,       // az illesztés gyenge: a maradék a zengéshez képest nagy
    kResShortWindow = 1u << 1,   // rövid ablak: a lecsengésből túl kevés látszik
    kResLowSnr = 1u << 2,        // a zengés alig emelkedik ki a zajból
    kResOverlap = 1u << 3,       // egy másik zengés másfél sávszélességnél közelebb van
    kResNearNoise = 1u << 4,     // állandó zaj van ugyanott
    kResUnstable = 1u << 5,      // a különböző illesztések eltérő értéket adnak
    kResNoDecay = 1u << 6        // csúcs van, de a lecsengési ideje nem határozható meg (T60 = NaN)
};

/** A jelzők rövid kódja (a kész szöveg a felületé). */
inline std::vector<std::string> resonanceFlagNames(uint32_t flags) {
    static const char* const kNames[] = { "weak_fit", "short_window", "low_snr", "overlap", "near_noise", "unstable", "no_decay" };
    std::vector<std::string> out;
    for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
        if (flags & (1u << i)) out.emplace_back(kNames[i]);
    return out;
}

/** Egy zengés. A hibák nagyjából kétszeres szórásnak felelnek meg. */
struct Resonance {
    double hz = 0.0, hzErr = 0.0;
    double levelDb = 0.0;        // a mért görbe szintje itt a ±fél oktávos környezet mediánjához képest (dB)
    double t60Sec = std::numeric_limits<double>::quiet_NaN();      // lecsengési idő 60 dB-re vetítve; NaN: nem ismert
    double t60ErrSec = std::numeric_limits<double>::quiet_NaN();
    double snrDb = std::numeric_limits<double>::quiet_NaN();       // a csúcs a zaj fölött az illesztés ablakában; NaN: nincs zajadat
    double fitDb = 0.0;          // a zengés és az illesztési maradék energiaaránya
    double seenDecayDb = 0.0;    // ennyi lecsengés fér az illesztés ablakába
    uint32_t flags = 0;
    bool reliable = false;       // nincs bizonytalansági ok
};

/** Látszik-e valahol: Unknown, ha ott nem dönthető el. */
enum class Seen : uint8_t { Unknown, No, Yes };

/** Egy állandó zaj (szinuszos vonal), ami nem a szoba zengése. */
struct SteadyNoise {
    double hz = 0.0, hzErr = 0.0;
    double lineDb = 0.0;         // a vonal a környezete fölött ott, ahol megtaláltuk (dB)
    double irAmp = 0.0;          // az amplitúdója az impulzusválaszban (annak egységében)
    int mainsHz = 0;             // 50 vagy 60: hálózati frekvencia vagy felharmonikusa; 0: más
    int harmonic = 0;            // hányszorosa (1: az alap)
    Seen before = Seen::Unknown;   // a hang megérkezése előtt
    Seen after = Seen::Unknown;    // a mérőjel utáni csendben, vagy az impulzusválasz farkában
    bool inIr = false;           // az impulzusválasz farkában is megtaláltuk (a zengések keresése előtt kivonjuk)
    bool uncertain = false;      // nem igazolható, hogy előtte és utána is szólt
};

/** A mérés előtti csend: zajgörbe és állandó vonalak. */
struct NoiseProfile {
    bool ok = false;
    std::string reason;              // ha !ok: "no_silence" | "short_silence" | "not_finite" | "digital_silence" | "bad_input"
    std::vector<FreqPoint> curve;    // a kapott rácson; ugyanaz a skála, mint a mért görbéé (refDb és kalibráció levonva)
    std::vector<float> sigmaDb;      // pontonként a becslés szórása (dB)
    double windowMs = 0.0;           // a kiértékelő ablak hossza
    int segments = 0;                // ennyi (félig átfedő) ablak átlaga
    double resolutionHz = 0.0;       // ennél közelebbi zajok nem válnak szét
    double trustLowHz = 0.0;         // ez alatt a görbe nem megbízható (4 periódusnál kevesebb az ablakban)
    bool uncertain = false;          // a csend rövidebb a mérés ablakánál: az állandó vonalak szintje pontatlan
    std::vector<SteadyNoise> lines;
    bool linesChecked = false;       // a csend elég hosszú volt a vonalak kereséséhez
    // A vonalak nélküli zaj teljesítménysűrűsége az impulzusválasz egységében (E|DFT|² / Σw²) a rács frekvenciáin
    std::vector<double> floorHz, floorPow;
};

struct NoiseProfileParams {
    double preMs = 100.0;     // a kiértékelt szelet a mérésben (deconvPreMs és 300 ms): a zajgörbe ablaka ugyanez
    double postMs = 300.0;
    double refDb = 0.0;       // a mért görbe 0 dB-je (MeasureResult::midbandLevelDb)
    double lineMinHz = 20.0;
    double lineMaxHz = 400.0;
};

struct ResonanceParams {
    double fMin = 20.0;
    double fMax = 200.0;          // legfeljebb 400; efölött egy szobában az egyes módusok már nem válnak szét
    double startMs = 20.0;        // az illesztés a csúcs után ennyivel kezdődik (a közvetlen hang kimarad)
    double maxWindowSec = 2.5;
    double minLevelDb = 0.0;      // a környezete alatti szintű módus (gödörben) nem kerül a listába
    std::vector<FreqPoint> micCal;   // csak a levelDb-hez
};

struct ResonanceResult {
    bool ok = false;
    std::string reason;           // ha !ok: "empty" | "bad_input" | "not_finite" | "silent" | "short_ir"
    std::vector<Resonance> items; // frekvencia szerint
    std::vector<SteadyNoise> noises;
    double windowMs = 0.0;        // az illesztés ablaka
    double resolutionHz = 0.0;    // 1 / ablak
    double preMs = 0.0;           // a csúcs előtti rész
    double preMinHz = 0.0;        // ez alatt a csúcs előtti részből nem dönthető el, hogy volt-e ott zaj
};

namespace reso {

using cplx = std::complex<double>;
constexpr double kLn1000 = 6.907755278982137;
constexpr double kPi = 3.14159265358979323846;
constexpr double kBandMaxHz = 400.0;         // a csökkentett mintavételű jel hasznos sávja
constexpr double kLowRateHz = 1600.0;        // a csökkentett mintavétel legalább ennyi
constexpr double kLineMinDb = 12.0;          // egy vonal ennyivel a környezete mediánja fölött
constexpr double kLineConfirmDb = 9.0;       // a megerősítő ablakban elég ennyi
constexpr double kLineSureDb = 16.0;         // csak az impulzusválaszból: ennél gyengébb vonal bizonytalan
constexpr double kLineMaxDecay = 1.5;        // 1/s; ennél lassabb lecsengés (T60 > 4,6 s) nem szobazengés
constexpr double kPreMinCycles = 5.0;        // ennyi periódus kell a csúcs előtti részben a döntéshez
constexpr double kMinPostSec = 0.25;         // ennél rövidebb válaszból nem számolunk
constexpr double kMinSilenceSec = 0.1;
constexpr double kMinLineSilenceSec = 0.25;
constexpr double kPeakPromDb = 3.0;          // zengés-jelölt: kiemelkedés a két oldali völgy fölött
constexpr double kBigPeakDb = 6.0;           // ekkora csúcs lecsengési idő nélkül is a listába kerül
constexpr double kPeakNoiseDb = 10.0;        // és a zaj fölött
constexpr double kMinQ = 3.0;                // ennél szélesebb csúcs nem zengés (hangszóró sávszéle, közvetlen hang)
constexpr double kDecayMin = 0.3, kDecayMax = 150.0;   // 1/s: T60 23 s … 46 ms
constexpr size_t kMaxCandidates = 24;
constexpr size_t kMaxPoles = 6;
constexpr double kFitTarget = 3e-4;          // ennyi maradék (-35 dB) alatt az illesztés nem kap újabb tagot
// A bizonytalanság határai
constexpr double kMinFitDb = 15.0;
constexpr double kMinSnrDb = 20.0;
constexpr double kMinSeenDecayDb = 20.0;
constexpr double kMinWindowSec = 0.4;
constexpr double kMaxT60RelErr = 0.20;       // efölött bizonytalan
constexpr double kGiveUpT60RelErr = 0.50;    // efölött nincs kiírható érték (T60 = NaN)
constexpr double kMaxHzErr = 0.5, kMaxHzRelErr = 0.01;
constexpr double kOverlapWidths = 1.5;
// A hibák alsó határa. A modell (néhány módus és sima háttér) valódi szobában közelítés, amit az illesztés szórása nem
// mutat: valódi méréseken ugyanannak a zengésnek a T60-a a kiszámolt hibánál jobban szórt.
constexpr double kMinT60RelErr = 0.05, kMinHzErrFloor = 0.05;

inline bool allFinite(const std::vector<float>& x) {
    return std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v); });
}

/** A jel 400 Hz-ig, csökkentett mintavétellel. A t0 az első minta ideje a középponthoz képest (s). */
struct LowBand {
    std::vector<double> y;
    double fs = 0.0;
    double t0 = 0.0;
    int factor = 1;
    size_t at(double t) const {   // az első minta, aminek az ideje legalább t
        const double i = std::ceil((t - t0) * fs - 1e-9);
        return i <= 0.0 ? 0 : std::min(y.size(), static_cast<size_t>(i));
    }
};

/**
 * Aluláteresztés (ablakozott sinc, 4 tagú Blackman–Harris) és egész arányú ritkítás. A kimenet egyik mintája pontosan a
 * center (tört) helyre esik. A szűrő fele a két végén elvész, hogy a levágás ne keltsen tranzienst.
 */
inline LowBand lowBand(const std::vector<float>& x, uint32_t sr, double center) {
    LowBand b;
    b.factor = std::max(1, static_cast<int>(static_cast<double>(sr) / kLowRateHz));
    b.fs = static_cast<double>(sr) / b.factor;
    if (b.factor == 1) {
        b.y.assign(x.begin(), x.end());
        b.t0 = -center / sr;
        return b;
    }
    const double fc = 0.5 * b.fs;                                          // −6 dB
    const double half = 4.0 * sr / (fc - kBandMaxHz) * 0.5;                // a főnyaláb fele ≤ fc − 400 Hz
    const long H = static_cast<long>(std::ceil(half));
    const double c0 = std::floor(center), frac = center - c0;
    std::vector<double> h(static_cast<size_t>(2 * H + 1));
    double sum = 0.0;
    for (long k = -H; k <= H; ++k) {
        const double u = (static_cast<double>(k) - frac);
        const double a = 2.0 * fc / sr * u;
        const double s = std::fabs(a) < 1e-12 ? 1.0 : std::sin(kPi * a) / (kPi * a);
        const double p = kPi * (u + H + 1.0) / (H + 1.0);
        const double w = 0.35875 - 0.48829 * std::cos(p) + 0.14128 * std::cos(2.0 * p) - 0.01168 * std::cos(3.0 * p);
        h[static_cast<size_t>(k + H)] = s * w;
        sum += s * w;
    }
    for (auto& v : h) v /= sum;
    const long n = static_cast<long>(x.size());
    const long c = static_cast<long>(c0);
    const long first = -((c - H) / b.factor);   // a legkisebb j, amelynél c + j·factor − H ≥ 0 (c ≥ H)
    for (long j = c >= H ? first : (H - c + b.factor - 1) / b.factor;; ++j) {
        const long m = c + j * b.factor;
        if (m + H >= n) break;
        if (b.y.empty()) b.t0 = static_cast<double>(j) / b.fs;
        double acc = 0.0;
        for (long k = -H; k <= H; ++k) acc += h[static_cast<size_t>(k + H)] * x[static_cast<size_t>(m + k)];
        b.y.push_back(acc);
    }
    return b;
}

/** Σ v[i]·e^(−jωi) forgatással. */
inline cplx dftAt(const double* v, size_t n, double omega) {
    const double cr = std::cos(omega), sr = -std::sin(omega);
    double zr = 1.0, zi = 0.0, ar = 0.0, ai = 0.0;
    for (size_t i = 0; i < n; ++i) {
        ar += v[i] * zr;
        ai += v[i] * zi;
        const double t = zr * cr - zi * sr;
        zi = zr * sr + zi * cr;
        zr = t;
    }
    return { ar, ai };
}

/** |DFT|² a k·hz rácson (0 … fs/2), nullákkal legalább négyszeres hosszra kiegészítve: a rács sűrűbb 0,25 / ablaknál. */
struct PowerGrid {
    std::vector<double> p;
    double hz = 1.0;
    PowerGrid(const std::vector<double>& v, double fs) {
        size_t n = 1;
        while (n < 4 * v.size()) n <<= 1;
        std::vector<cplx> X(n);
        for (size_t i = 0; i < v.size(); ++i) X[i] = v[i];
        fftRadix2(X, false);
        p.resize(n / 2 + 1);
        for (size_t i = 0; i < p.size(); ++i) p[i] = std::norm(X[i]);
        hz = fs / static_cast<double>(n);
    }
};

inline double medianOf(std::vector<double> v) {
    if (v.empty()) return 0.0;
    const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

/** Hann-ablakos teljesítményspektrum tetszőleges frekvencián, az átlag levonása után. */
struct HannView {
    std::vector<double> hx;
    double fs = 0.0, sumW = 0.0, sumW2 = 0.0;
    HannView(const double* v, size_t n, double rate) : hx(n), fs(rate) {
        double mean = 0.0;
        for (size_t i = 0; i < n; ++i) mean += v[i];
        mean /= static_cast<double>(std::max<size_t>(1, n));
        for (size_t i = 0; i < n; ++i) {
            const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(n));
            hx[i] = w * (v[i] - mean);
            sumW += w;
            sumW2 += w * w;
        }
    }
    double seconds() const { return static_cast<double>(hx.size()) / fs; }
    double power(double f) const { return std::norm(dftAt(hx.data(), hx.size(), 2.0 * kPi * f / fs)); }
    double amplitude(double f) const { return sumW > 0.0 ? 2.0 * std::sqrt(power(f)) / sumW : 0.0; }
    /** A környezet mediánja a vonaltól 3–10 binre, mindkét oldalon. */
    double surround(double f) const {
        std::vector<double> nb;
        const double df = 1.0 / seconds();
        for (double k = 3.0; k <= 10.0; k += 1.0) {
            if (f - k * df > df) nb.push_back(power(f - k * df));
            nb.push_back(power(f + k * df));
        }
        return medianOf(std::move(nb));
    }
    double ratioDb(double f) const { return 10.0 * std::log10(std::max(power(f), 1e-300) / std::max(surround(f), 1e-300)); }
};

struct Line {
    double hz = 0.0, hzErr = 0.0, db = 0.0, amp = 0.0;
};

/** A legközelebbi helyi maximum pontos helye f körül ±span Hz-en belül; NaN, ha a maximum a tartomány szélén van. */
inline double refinePeak(const HannView& v, double f, double span) {
    double lo = f - span, hi = f + span;
    for (int pass = 0; pass < 4; ++pass) {
        constexpr int kN = 8;
        int best = 0;
        double bp = -1.0;
        for (int i = 0; i <= kN; ++i) {
            const double p = v.power(lo + (hi - lo) * i / kN);
            if (p > bp) { bp = p; best = i; }
        }
        if (pass == 0 && (best == 0 || best == kN)) return std::numeric_limits<double>::quiet_NaN();
        const double c = lo + (hi - lo) * best / kN, st = (hi - lo) / kN;
        lo = c - st;
        hi = c + st;
    }
    return 0.5 * (lo + hi);
}

/** Szinuszos vonalak egy ablakban: a környezetük mediánja fölött legalább kLineMinDb-lel. */
inline std::vector<Line> findLines(const HannView& v, double fLo, double fHi) {
    std::vector<Line> all, out;
    const double T = v.seconds();
    if (!(T > 0.0) || !(fHi > fLo)) return out;
    const PowerGrid g(v.hx, v.fs);
    const std::vector<double>& p = g.p;
    const size_t from = std::max<size_t>(1, static_cast<size_t>(fLo / g.hz));
    for (size_t i = from; i + 1 < p.size() && static_cast<double>(i) * g.hz <= fHi; ++i) {
        if (!(p[i] > p[i - 1]) || p[i] < p[i + 1]) continue;
        // Gyors előszűrés a rácson, 3 dB tartalékkal: a pontos vizsgálat jelöltenként drága
        std::vector<double> nb;
        for (double k = 3.0; k <= 10.0; k += 1.0) {
            const size_t d = static_cast<size_t>(std::lround(k / T / g.hz));
            if (i > d) nb.push_back(p[i - d]);
            if (i + d < p.size()) nb.push_back(p[i + d]);
        }
        if (10.0 * std::log10(std::max(p[i], 1e-300) / std::max(medianOf(std::move(nb)), 1e-300)) < kLineMinDb - 3.0) continue;
        const double f = refinePeak(v, static_cast<double>(i) * g.hz, 0.4 / T);
        if (!std::isfinite(f) || f < fLo || f > fHi) continue;
        const double db = v.ratioDb(f);
        if (db < kLineMinDb) continue;
        // A frekvencia szórása Hann-ablaknál (mint hum_remove.hpp: kFreqSigmaScale), kétszeresen
        const double sigma = hum::kFreqSigmaScale / (kPi * T * std::sqrt(std::pow(10.0, db / 10.0)));
        all.push_back({ f, 2.0 * sigma, db, v.amplitude(f) });
    }
    std::sort(all.begin(), all.end(), [](const Line& a, const Line& b) { return a.amp > b.amp; });
    for (const auto& l : all) {
        const bool shadow = std::any_of(out.begin(), out.end(), [&](const Line& s) {
            const double d = std::fabs(s.hz - l.hz) * T;   // a Hann-ablak főnyalábja ±2 bin, az oldalnyalábok −31 dB alatt
            return d < 2.5 || (d < 10.0 && l.amp < s.amp * 0.03);
        });
        if (!shadow) out.push_back(l);
    }
    std::sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.hz < b.hz; });
    return out;
}

/** 50 vagy 60 Hz (vagy felharmonikusa) ± a hálózat tűrése. Közös többszörösnél (300 Hz) az 50 Hz marad. */
inline void markMains(SteadyNoise& s) {
    for (int m : { 50, 60 }) {
        const int k = static_cast<int>(std::lround(s.hz / m));
        if (k >= 1 && std::fabs(s.hz - static_cast<double>(k) * m) <= k * hum::kMainsTolHz + s.hzErr) {
            s.mainsHz = m;
            s.harmonic = k;
            return;
        }
    }
}

/** Az inverz szűrő teljesítményátvitele. */
struct InversePower {
    std::vector<double> p;   // |Inv|² a bineken (n/2 + 1)
    double binHz = 1.0;
    InversePower(const std::vector<float>& inv, uint32_t sr) {
        size_t n = 1;
        while (n < inv.size()) n <<= 1;
        std::vector<cplx> X(n);
        for (size_t i = 0; i < inv.size(); ++i) X[i] = inv[i];
        fftRadix2(X, false);
        p.resize(n / 2 + 1);
        for (size_t i = 0; i < p.size(); ++i) p[i] = std::norm(X[i]);
        binHz = static_cast<double>(sr) / static_cast<double>(n);
    }
    double mean(double lo, double hi) const {
        size_t a = static_cast<size_t>(std::max(0.0, std::ceil(lo / binHz)));
        size_t b = static_cast<size_t>(std::max(0.0, std::floor(hi / binHz)));
        a = std::min(a, p.size() - 1);
        b = std::min(b, p.size() - 1);
        if (b <= a) return p[std::min(p.size() - 1, static_cast<size_t>(std::llround(std::max(0.0, 0.5 * (lo + hi)) / binHz)))];
        double s = 0.0;
        for (size_t i = a; i <= b; ++i) s += p[i];
        return s / static_cast<double>(b - a + 1);
    }
};

/** Egy lecsengő (vagy fixed esetén állandó) szinusz az illesztésben: ω és d rad/s, illetve 1/s. */
struct Pole {
    double w = 0.0, d = 10.0;
    bool fixed = false;
    cplx c{ 0.0, 0.0 };
    double sigW = 0.0, sigD = 0.0;
};

struct PoleFit {
    bool ok = false;
    std::vector<Pole> poles;
    double eRes = 0.0;            // a maradék energiája
    std::vector<cplx> residual;   // bineken
};

/** Az illesztendő bin-spektrum: a jel egy szakaszának DFT-je a k/T frekvenciákon. */
struct BinSpectrum {
    double fs = 0.0;
    size_t n = 0;                 // az ablak hossza (minta)
    size_t k0 = 0;                // az első bin sorszáma
    std::vector<cplx> X;
    double hz(size_t i) const { return static_cast<double>(k0 + i) * fs / static_cast<double>(n); }
    double seconds() const { return static_cast<double>(n) / fs; }
};

inline BinSpectrum binSpectrum(const std::vector<double>& y, size_t from, double fs, double fLo, double fHi, size_t maxLen) {
    BinSpectrum b;
    b.fs = fs;
    if (from >= y.size()) return b;
    b.n = std::min(maxLen, y.size() - from);
    const double df = fs / static_cast<double>(b.n);
    b.k0 = static_cast<size_t>(std::max(1.0, std::floor(fLo / df)));
    const size_t k1 = std::min(b.n / 2, static_cast<size_t>(std::ceil(fHi / df)));
    for (size_t k = b.k0; k <= k1; ++k)
        b.X.push_back(dftAt(y.data() + from, b.n, 2.0 * kPi * static_cast<double>(k) / static_cast<double>(b.n)));
    return b;
}

/** Kis, sűrű, szimmetrikus rendszer megoldása és inverze (Gauss–Jordan, főelem-kiválasztással). */
inline bool invertSmall(std::vector<double> a, size_t n, std::vector<double>& inv) {
    inv.assign(n * n, 0.0);
    for (size_t i = 0; i < n; ++i) inv[i * n + i] = 1.0;
    for (size_t c = 0; c < n; ++c) {
        size_t p = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::fabs(a[r * n + c]) > std::fabs(a[p * n + c])) p = r;
        if (!(std::fabs(a[p * n + c]) > 1e-300)) return false;
        for (size_t k = 0; k < n && p != c; ++k) { std::swap(a[p * n + k], a[c * n + k]); std::swap(inv[p * n + k], inv[c * n + k]); }
        const double q = 1.0 / a[c * n + c];
        for (size_t k = 0; k < n; ++k) { a[c * n + k] *= q; inv[c * n + k] *= q; }
        for (size_t r = 0; r < n; ++r) {
            const double f = a[r * n + c];
            if (r == c || f == 0.0) continue;
            for (size_t k = 0; k < n; ++k) { a[r * n + k] -= f * a[c * n + k]; inv[r * n + k] -= f * inv[c * n + k]; }
        }
    }
    return true;
}

/**
 * Pólusok illesztése a [i0, i1) bineken. A lineáris együtthatók (pólusonként egy, és a másodfokú háttér) minden lépésben
 * a legkisebb négyzetek szerint, a frekvenciák és a csillapítások Levenberg–Marquardt-lépésekkel (változókivetítés).
 */
inline PoleFit fitPoles(const BinSpectrum& b, size_t i0, size_t i1, std::vector<Pole> poles, double dMin = kDecayMin) {
    PoleFit out;
    const size_t M = i1 > i0 ? i1 - i0 : 0;
    const size_t K = poles.size();
    size_t nFree = 0;
    for (const auto& p : poles) nFree += p.fixed ? 0 : 1;
    const size_t bg = 3, cols = K + bg;
    if (K == 0 || 2 * M < 2 * cols + 2 * nFree + 4) return out;
    const double wLo = 2.0 * kPi * b.hz(i0), wHi = 2.0 * kPi * b.hz(i1 - 1);

    std::vector<cplx> turn(M);   // e^(−jω_m/fs)
    for (size_t m = 0; m < M; ++m) turn[m] = std::polar(1.0, -2.0 * kPi * b.hz(i0 + m) / b.fs);
    std::vector<std::vector<cplx>> Q(cols), dphi(K);
    std::vector<cplx> R(cols * cols), r(M);
    // A maradék és (ha kell) a derivált oszlopok az adott pólusokkal
    auto evaluate = [&](std::vector<Pole>& ps, std::vector<cplx>& res) {
        for (size_t k = 0; k < cols; ++k) Q[k].assign(M, {});
        for (size_t k = 0; k < K; ++k) {
            dphi[k].assign(M, {});
            const cplx z = std::polar(std::exp(-ps[k].d / b.fs), ps[k].w / b.fs);
            for (size_t m = 0; m < M; ++m) {
                const cplx u = z * turn[m], q = 1.0 - u;
                const cplx phi = std::conj(q) / std::norm(q);
                Q[k][m] = phi;
                dphi[k][m] = u * phi * phi / b.fs;
            }
        }
        for (size_t m = 0; m < M; ++m) {
            const double x = 2.0 * static_cast<double>(m) / static_cast<double>(M - 1) - 1.0;
            Q[K][m] = 1.0;
            Q[K + 1][m] = x;
            Q[K + 2][m] = x * x;
        }
        std::fill(R.begin(), R.end(), cplx{});
        std::vector<double> rel(cols, 0.0);
        for (size_t k = 0; k < cols; ++k) {   // módosított Gram–Schmidt, kétszer
            double before = 0.0;
            for (const auto& v : Q[k]) before += std::norm(v);
            for (int pass = 0; pass < 2; ++pass)
                for (size_t j = 0; j < k; ++j) {
                    cplx s{};
                    for (size_t m = 0; m < M; ++m) s += std::conj(Q[j][m]) * Q[k][m];
                    R[j * cols + k] += s;
                    for (size_t m = 0; m < M; ++m) Q[k][m] -= s * Q[j][m];
                }
            double nrm = 0.0;
            for (const auto& v : Q[k]) nrm += std::norm(v);
            if (!(nrm > 1e-20 * before) || !(before > 0.0) || !std::isfinite(nrm)) return false;   // két azonos pólus
            nrm = std::sqrt(nrm);
            R[k * cols + k] = nrm;
            for (auto& v : Q[k]) v /= nrm;
        }
        res.assign(b.X.begin() + static_cast<std::ptrdiff_t>(i0), b.X.begin() + static_cast<std::ptrdiff_t>(i1));
        std::vector<cplx> q(cols);
        for (size_t k = 0; k < cols; ++k) {
            cplx s{};
            for (size_t m = 0; m < M; ++m) s += std::conj(Q[k][m]) * res[m];
            q[k] = s;
            for (size_t m = 0; m < M; ++m) res[m] -= s * Q[k][m];
        }
        std::vector<cplx> c(cols);
        for (size_t k = cols; k-- > 0;) {
            cplx s = q[k];
            for (size_t j = k + 1; j < cols; ++j) s -= R[k * cols + j] * c[j];
            c[k] = s / R[k * cols + k];
        }
        for (size_t k = 0; k < K; ++k) ps[k].c = c[k];
        return true;
    };
    auto energy = [](const std::vector<cplx>& v) { double e = 0.0; for (const auto& x : v) e += std::norm(x); return e; };

    if (!evaluate(poles, r)) return out;
    double e = energy(r);
    const size_t P = 2 * nFree;
    std::vector<double> A(P * P), g(P), Ainv;
    double lambda = 1e-2;
    for (int it = 0; it < 40 && P > 0; ++it) {
        // Jacobi a pillanatnyi pontban (Kaufman): −P⊥·∂φ·c
        std::vector<std::vector<cplx>> J;
        J.reserve(P);
        for (size_t k = 0; k < K; ++k) {
            if (poles[k].fixed) continue;
            for (int part = 0; part < 2; ++part) {
                std::vector<cplx> col(M);
                const cplx f = poles[k].c * (part == 0 ? cplx(0.0, 1.0) : cplx(-1.0, 0.0));
                for (size_t m = 0; m < M; ++m) col[m] = -f * dphi[k][m];
                for (const auto& qv : Q) {
                    cplx s{};
                    for (size_t m = 0; m < M; ++m) s += std::conj(qv[m]) * col[m];
                    for (size_t m = 0; m < M; ++m) col[m] -= s * qv[m];
                }
                J.push_back(std::move(col));
            }
        }
        for (size_t a = 0; a < P; ++a) {
            for (size_t c = a; c < P; ++c) {
                double s = 0.0;
                for (size_t m = 0; m < M; ++m) s += (std::conj(J[a][m]) * J[c][m]).real();
                A[a * P + c] = A[c * P + a] = s;
            }
            double s = 0.0;
            for (size_t m = 0; m < M; ++m) s += (std::conj(J[a][m]) * r[m]).real();
            g[a] = s;
        }
        bool stepped = false, converged = false;
        for (int tries = 0; tries < 8 && !stepped; ++tries) {
            std::vector<double> B = A;
            for (size_t a = 0; a < P; ++a) B[a * P + a] += lambda * A[a * P + a] + 1e-300;
            if (!invertSmall(B, P, Ainv)) { lambda *= 10.0; continue; }
            std::vector<Pole> next = poles;
            size_t a = 0;
            double move = 0.0;
            for (auto& p : next) {
                if (p.fixed) continue;
                double dw = 0.0, dd = 0.0;
                for (size_t c = 0; c < P; ++c) { dw -= Ainv[a * P + c] * g[c]; dd -= Ainv[(a + 1) * P + c] * g[c]; }
                a += 2;
                const double lim = 2.0 * kPi * 3.0;   // lépésenként legfeljebb 3 Hz, a csillapítás legfeljebb háromszoros
                const double w0 = p.w, d0 = p.d;
                p.w = std::clamp(p.w + std::clamp(dw, -lim, lim), wLo, wHi);
                p.d = dMin >= 0.0 ? std::clamp(p.d + dd, std::max(dMin, p.d / 3.0), std::min(kDecayMax, p.d * 3.0))
                                  : std::clamp(p.d + dd, dMin, kDecayMax);
                move = std::max({ move, std::fabs(p.w - w0), std::fabs(p.d - d0) });
            }
            std::vector<cplx> rn;
            if (!evaluate(next, rn)) { lambda *= 10.0; continue; }
            const double en = energy(rn);
            if (en <= e) {
                converged = move < 1e-5 || (e - en) <= 1e-9 * e;
                poles = std::move(next);
                r = std::move(rn);
                e = en;
                lambda = std::max(1e-9, lambda * 0.2);
                stepped = true;
            } else {
                lambda *= 8.0;
            }
        }
        if (!stepped) {
            if (!evaluate(poles, r)) return out;   // a Q és a deriváltak vissza a legjobb ponthoz
            break;
        }
        if (converged) break;
    }
    // Kovariancia: σ²·(JᵀJ)⁻¹, σ² a maradékból
    if (P > 0) {
        std::vector<std::vector<cplx>> J;
        for (size_t k = 0; k < K; ++k) {
            if (poles[k].fixed) continue;
            for (int part = 0; part < 2; ++part) {
                std::vector<cplx> col(M);
                const cplx f = poles[k].c * (part == 0 ? cplx(0.0, 1.0) : cplx(-1.0, 0.0));
                for (size_t m = 0; m < M; ++m) col[m] = f * dphi[k][m];
                for (const auto& qv : Q) {
                    cplx s{};
                    for (size_t m = 0; m < M; ++m) s += std::conj(qv[m]) * col[m];
                    for (size_t m = 0; m < M; ++m) col[m] -= s * qv[m];
                }
                J.push_back(std::move(col));
            }
        }
        for (size_t a = 0; a < P; ++a)
            for (size_t c = 0; c < P; ++c) {
                double s = 0.0;
                for (size_t m = 0; m < M; ++m) s += (std::conj(J[a][m]) * J[c][m]).real();
                A[a * P + c] = s;
            }
        const double s2 = e / static_cast<double>(2 * M - 2 * cols - P);
        if (!invertSmall(A, P, Ainv)) return out;
        size_t a = 0;
        for (auto& p : poles) {
            if (p.fixed) continue;
            p.sigW = std::sqrt(std::max(0.0, s2 * Ainv[a * P + a]));
            p.sigD = std::sqrt(std::max(0.0, s2 * Ainv[(a + 1) * P + a + 1]));
            a += 2;
        }
    }
    out.poles = std::move(poles);
    out.eRes = e;
    out.residual = std::move(r);
    out.ok = true;
    return out;
}

/** Az önellenőrző illesztések: más kezdőpont (late: kLateSec-kal később), más sávszélesség, és új vagy a kész indulás. */
struct Variant { bool late; double halfHz; bool seeded; };
constexpr Variant kVariants[] = { { true, 8.0, true }, { false, 11.0, false }, { true, 6.0, false }, { true, 9.5, false } };
constexpr double kLateSec = 0.100;

/** Az illesztett pólus járuléka az f frekvencián. */
inline cplx poleAt(const Pole& p, double f, double fs) {
    return p.c / (1.0 - std::exp(cplx(-p.d, p.w - 2.0 * kPi * f) / fs));
}

/** Állandó szinusz legkisebb négyzetes illesztése a megadott mintatartományokon: y ≈ a·cos(ωi) + b·sin(ωi). */
struct SineFit {
    double a = 0.0, b = 0.0, amp = 0.0;
};
inline SineFit fitSine(const std::vector<double>& y, const std::vector<std::pair<size_t, size_t>>& parts, double omega) {
    hum::detail::Sums s;
    for (const auto& pr : parts) {
        cplx z = std::polar(1.0, omega * static_cast<double>(pr.first));
        const cplx rot = std::polar(1.0, omega);
        for (size_t i = pr.first; i < pr.second; ++i) {
            s.cc += z.real() * z.real();
            s.cs += z.real() * z.imag();
            s.ss += z.imag() * z.imag();
            s.xc += y[i] * z.real();
            s.xs += y[i] * z.imag();
            z *= rot;
        }
    }
    SineFit f;
    if (s.solve(f.a, f.b)) f.amp = std::hypot(f.a, f.b);
    return f;
}

inline void subtractSine(std::vector<double>& y, const SineFit& f, double omega) {
    cplx z(1.0, 0.0);
    const cplx rot = std::polar(1.0, omega);
    for (auto& v : y) {
        v -= f.a * z.real() + f.b * z.imag();
        z *= rot;
    }
}

/** Egy jelölt helyi illesztése: a jelölthöz közeli csúcsokkal indul, és addig bővül, amíg a maradék indokolja. */
struct LocalFit {
    bool ok = false;
    PoleFit fit;
    size_t i0 = 0, i1 = 0;
};

inline LocalFit fitAround(const BinSpectrum& b, double f, double halfHz, const std::vector<double>& peaks,
                          const std::vector<double>& lines, double binNoise, const std::vector<Pole>* seed) {
    LocalFit out;
    if (b.X.empty()) return out;
    const double df = b.fs / static_cast<double>(b.n);
    const double half = std::max(halfHz, 5.5 * df);
    const double lo = f - half, hi = f + half;
    while (out.i0 < b.X.size() && b.hz(out.i0) < lo) ++out.i0;
    out.i1 = out.i0;
    while (out.i1 < b.X.size() && b.hz(out.i1) <= hi) ++out.i1;
    const size_t M = out.i1 - out.i0;
    if (M < 6) return out;
    std::vector<Pole> init;
    if (seed) {
        init = *seed;
    } else {
        init.push_back({ 2.0 * kPi * f, 10.0 });
        std::vector<double> closest(peaks);
        std::sort(closest.begin(), closest.end(), [&](double a, double c) { return std::fabs(a - f) < std::fabs(c - f); });
        for (double p : closest)
            if (std::fabs(p - f) > 0.5 * df && p > lo + df && p < hi - df && init.size() < 4) init.push_back({ 2.0 * kPi * p, 10.0 });
        for (double l : lines)
            if (l > lo && l < hi) { Pole q; q.w = 2.0 * kPi * l; q.d = 0.05; q.fixed = true; init.push_back(q); }
    }
    // Túl sok pólushoz kevés a bin: a legtávolabbiakat elhagyjuk
    while (init.size() > 1 && 2 * M < 4 * init.size() + 6 + 8 && !init.back().fixed) init.pop_back();
    out.fit = fitPoles(b, out.i0, out.i1, init);
    if (!out.fit.ok && !seed && init.size() > 1) out.fit = fitPoles(b, out.i0, out.i1, { init.front() });
    if (!out.fit.ok || seed) {
        out.ok = out.fit.ok;
        return out;
    }
    double eTot = 0.0;
    for (size_t i = out.i0; i < out.i1; ++i) eTot += std::norm(b.X[i]);
    const double target = std::max(2.0 * binNoise * static_cast<double>(M), kFitTarget * eTot);
    while (out.fit.eRes > target && out.fit.poles.size() < kMaxPoles && 2 * M >= 4 * (out.fit.poles.size() + 1) + 6 + 8) {
        size_t im = 0;
        for (size_t m = 1; m < M; ++m)
            if (std::norm(out.fit.residual[m]) > std::norm(out.fit.residual[im])) im = m;
        PoleFit best;
        for (double d : { 6.0, 25.0 }) {
            std::vector<Pole> ps = out.fit.poles;
            ps.push_back({ 2.0 * kPi * (b.hz(out.i0 + im) + 0.1 * df), d });
            PoleFit t = fitPoles(b, out.i0, out.i1, ps);
            if (t.ok && (!best.ok || t.eRes < best.eRes)) best = std::move(t);
        }
        if (!best.ok || best.eRes > 0.5 * out.fit.eRes) break;   // a bővítés nem indokolt
        out.fit = std::move(best);
    }
    out.ok = true;
    return out;
}

/** A jelölthöz tartozó pólus: amelyik ott a legtöbbet adja, és a közelében van. -1: nincs ilyen. */
inline int poleFor(const PoleFit& fit, double f, double fs, double windowSec) {
    int best = -1;
    double bp = 0.0;
    for (size_t k = 0; k < fit.poles.size(); ++k) {
        const Pole& p = fit.poles[k];
        if (p.fixed) continue;
        const double tol = std::max(1.0 / windowSec, p.d / kPi * 0.5);
        if (std::fabs(p.w / (2.0 * kPi) - f) > tol) continue;
        const double v = std::norm(poleAt(p, f, fs));
        if (v > bp) { bp = v; best = static_cast<int>(k); }
    }
    return best;
}

}  // namespace reso

/**
 * A mérés előtti csend zajgörbéje és állandó vonalai.
 *
 * A görbe azt mutatja, mennyi zaj van a mért görbében: a csend ugyanazzal az ablakkal (a kiértékelt szelet alakja,
 * farinaDeconvolve) és ugyanazzal az inverz szűrővel kerül a mért görbe skálájára, amellyel a mérőjel. Így az állandó
 * vonal (brumm) szintje is összevethető a mért görbével.
 *
 * @param before   a felvétel mérőjel előtti csendje (a mérésben: a sweep előtti utolsó legfeljebb 0,8 s)
 * @param after    a mérőjel utáni csend (üres is lehet; csak a vonalak megerősítéséhez)
 * @param inverse  a mérés inverz szűrője (generateInverseFilter, ugyanazokkal az értékekkel)
 * @param grid     a mért görbe pontjai (MeasureResult::rawResponse): csak a frekvenciájuk számít
 */
inline NoiseProfile computeNoiseProfile(const std::vector<float>& before, const std::vector<float>& after, uint32_t sr,
                                        const std::vector<float>& inverse, const std::vector<FreqPoint>& grid,
                                        const std::vector<FreqPoint>& micCal = {}, const NoiseProfileParams& p = {}) {
    using namespace reso;
    NoiseProfile out;
    auto fail = [&out](const char* why) { out.reason = why; return out; };
    if (sr < 8000 || inverse.empty() || grid.empty() || !(p.preMs >= 0.0) || !(p.postMs > 0.0) || !std::isfinite(p.refDb))
        return fail("bad_input");
    for (const auto& g : grid)
        if (!(g.freq > 0.0f) || !std::isfinite(g.freq)) return fail("bad_input");
    if (before.empty()) return fail("no_silence");
    if (!allFinite(before) || !allFinite(after) || !allFinite(inverse)) return fail("not_finite");
    if (static_cast<double>(before.size()) < kMinSilenceSec * sr) return fail("short_silence");
    double mean = 0.0, ss = 0.0;
    for (float v : before) mean += v;
    mean /= static_cast<double>(before.size());
    for (float v : before) ss += (v - mean) * (v - mean);
    if (!(ss > 0.0)) return fail("digital_silence");

    // 1. A mérés ablaka: Hann-felfutás a csúcs előtt, az utolsó harmad Hann-lecsengés; rövidebb csendnél arányosan rövidebb
    const double fullLen = (p.preMs + p.postMs) * 0.001 * sr;
    const double scale = std::min(1.0, static_cast<double>(before.size()) / fullLen);
    const size_t nPre = static_cast<size_t>(p.preMs * 0.001 * sr * scale);
    const size_t nPost = std::max<size_t>(1, static_cast<size_t>(p.postMs * 0.001 * sr * scale));
    const size_t nw = nPre + nPost, tail = nPost / 3;
    std::vector<double> w(nw, 1.0);
    for (size_t i = 0; i < nPre; ++i) w[i] = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(i) / static_cast<double>(nPre)));
    for (size_t i = 0; i < tail; ++i) w[nw - tail + i] = 0.5 * (1.0 + std::cos(kPi * static_cast<double>(i) / static_cast<double>(tail)));
    double sumW2 = 0.0;
    for (double v : w) sumW2 += v * v;
    const size_t hop = std::max<size_t>(1, nw / 2);
    out.segments = static_cast<int>(1 + (before.size() - nw) / hop);
    out.windowMs = 1000.0 * static_cast<double>(nw) / sr;
    out.uncertain = scale < 1.0;
    const double effSec = sumW2 / sr;
    out.resolutionHz = 1.0 / effSec;
    out.trustLowHz = 4000.0 / out.windowMs;

    size_t n = 1;
    while (n < 2 * nw) n <<= 1;
    const double binHz = static_cast<double>(sr) / static_cast<double>(n);
    std::vector<double> pw(n / 2 + 1, 0.0);
    std::vector<cplx> X(n);
    for (int s = 0; s < out.segments; ++s) {
        // a szegmensek a csend végéhez igazodnak (az van a legközelebb a méréshez)
        const size_t from = before.size() - nw - static_cast<size_t>(s) * hop;
        double m = 0.0, sw = 0.0;
        for (size_t i = 0; i < nw; ++i) { m += w[i] * before[from + i]; sw += w[i]; }
        m /= sw;
        std::fill(X.begin(), X.end(), cplx{});
        for (size_t i = 0; i < nw; ++i) X[i] = w[i] * (before[from + i] - m);
        fftRadix2(X, false);
        for (size_t k = 0; k < pw.size(); ++k) pw[k] += std::norm(X[k]) / out.segments;
    }

    // 2. A görbe: a rács szomszédos pontjai közé eső binek átlaga · |inverz|²; rövidebb ablaknál a mérés ablakára vetítve
    const InversePower inv(inverse, sr);
    const double toFull = 1.0 / scale;   // a zaj energiája az ablak hosszával arányos
    const double segEff = 1.0 + 0.7 * (out.segments - 1);
    std::vector<double> dens(grid.size());
    out.curve.reserve(grid.size());
    for (size_t i = 0; i < grid.size(); ++i) {
        const double f = grid[i].freq;
        const double fl = i > 0 ? std::sqrt(f * grid[i - 1].freq) : f, fh = i + 1 < grid.size() ? std::sqrt(f * grid[i + 1].freq) : f;
        const size_t a = static_cast<size_t>(std::ceil(std::min(fl, f) / binHz));
        const size_t b = std::min(pw.size() - 1, static_cast<size_t>(std::floor(std::max(fh, f) / binHz)));
        double pn = 0.0;
        if (b > a) {
            for (size_t k = a; k <= b; ++k) pn += pw[k];
            pn /= static_cast<double>(b - a + 1);
        } else {
            const double x = std::min(f / binHz, static_cast<double>(pw.size() - 1));
            const size_t k = std::min(pw.size() - 2, static_cast<size_t>(x));
            pn = pw[k] + (pw[k + 1] - pw[k]) * (x - static_cast<double>(k));
        }
        const double gi = inv.mean(std::min(fl, f - 0.5 / effSec), std::max(fh, f + 0.5 / effSec));
        dens[i] = pn * gi / sumW2;
        FreqPoint q;
        q.freq = grid[i].freq;
        q.magDb = static_cast<float>(10.0 * std::log10(std::max(pn * gi * toFull, 1e-24)) - p.refDb);
        out.curve.push_back(q);
        // Egyetlen periodogram-bin szórása 5,57 dB; átlagolva nagyjából a független becslések számának gyökével csökken
        out.sigmaDb.push_back(static_cast<float>(5.57 / std::sqrt(segEff * std::max(1.0, (fh - fl) * effSec))));
    }
    applyMicCalibration(out.curve, micCal);
    // A vonalak nélküli szint: a szomszédos pontok mediánja (a mért rácson egy vonal legfeljebb néhány pontot érint)
    for (size_t i = 0; i < grid.size(); ++i) {
        std::vector<double> nb;
        for (size_t j = i > 8 ? i - 8 : 0; j < std::min(grid.size(), i + 9); ++j) nb.push_back(dens[j]);
        out.floorHz.push_back(grid[i].freq);
        out.floorPow.push_back(static_cast<float>(medianOf(std::move(nb))));   // float: a mentett mérésből bitre ugyanez jön vissza
    }

    // 3. Állandó vonalak a mélyben: a teljes csendből (jobb felbontás), a mérőjel utáni csendben megerősítve
    if (static_cast<double>(before.size()) >= kMinLineSilenceSec * sr) {
        const LowBand lb = lowBand(before, sr, 0.5 * static_cast<double>(before.size()));
        const LowBand la = lowBand(after, sr, 0.5 * static_cast<double>(after.size()));
        const double hi = std::min(p.lineMaxHz, kBandMaxHz);
        if (static_cast<double>(lb.y.size()) >= 0.8 * kMinLineSilenceSec * lb.fs) {
            const HannView vb(lb.y.data(), lb.y.size(), lb.fs);
            out.linesChecked = true;
            const bool haveAfter = static_cast<double>(la.y.size()) >= 0.8 * kMinLineSilenceSec * la.fs;
            const HannView va(la.y.data(), haveAfter ? la.y.size() : 0, la.fs);
            for (const auto& l : findLines(vb, std::max(p.lineMinHz, 3.0 / vb.seconds()), hi)) {
                SteadyNoise s;
                s.hz = l.hz;
                s.hzErr = l.hzErr;
                s.lineDb = l.db;
                s.irAmp = l.amp * std::sqrt(inv.mean(l.hz - 0.5, l.hz + 0.5));
                s.before = Seen::Yes;
                if (haveAfter) {
                    const double fa = refinePeak(va, l.hz, 0.5 / va.seconds() + l.hzErr);
                    const double at = std::isfinite(fa) ? fa : l.hz;
                    const double rel = va.amplitude(at) / std::max(l.amp, 1e-300);
                    s.after = va.ratioDb(at) >= kLineConfirmDb && rel > 0.5 && rel < 2.0 ? Seen::Yes : Seen::No;
                }
                s.uncertain = s.after != Seen::Yes;
                markMains(s);
                out.lines.push_back(s);
            }
        }
    }
    out.ok = true;
    return out;
}

/**
 * A szoba zengései és az állandó zajok egy megtartott impulzusválaszból.
 *
 * @param ir       a hosszú impulzusválasz (FarinaResult::longIr, StoredIr::ir)
 * @param peakPos  a fő csúcs helye benne (tört minta)
 * @param noise    a mérés előtti csend elemzése (computeNoiseProfile), ha van. Nélküle az állandó zaj csak az
 *                 impulzusválaszból ismerhető fel: 0,1 s-os előrésznél 50 Hz alatt „bizonytalan” jelöléssel.
 */
inline ResonanceResult computeResonances(const std::vector<float>& ir, double peakPos, uint32_t sr,
                                         const NoiseProfile* noise = nullptr, const ResonanceParams& p = {}) {
    using namespace reso;
    ResonanceResult out;
    auto fail = [&out](const char* why) { out.reason = why; return out; };
    if (ir.empty()) return fail("empty");
    const double fMax = std::min(p.fMax, kBandMaxHz);
    if (sr < 8000 || !(peakPos >= 0.0) || !(peakPos < static_cast<double>(ir.size())) || !(p.fMin >= 5.0) ||
        !(fMax > p.fMin) || !(p.startMs >= 0.0) || !(p.maxWindowSec > 0.0))
        return fail("bad_input");
    if (!allFinite(ir)) return fail("not_finite");
    if (std::none_of(ir.begin(), ir.end(), [](float v) { return std::fabs(v) > 1e-12f; })) return fail("silent");

    LowBand lb = lowBand(ir, sr, peakPos);
    std::vector<double>& y = lb.y;
    const double fs = lb.fs;
    const double endSec = lb.t0 + static_cast<double>(y.size()) / fs;
    if (y.empty() || endSec - 0.001 * p.startMs < kMinPostSec) return fail("short_ir");
    out.preMs = 1000.0 * peakPos / sr;
    out.preMinHz = out.preMs > 0.0 ? 1000.0 * kPreMinCycles / out.preMs : std::numeric_limits<double>::infinity();

    // 1. Állandó zajok. A farok (a válasz utolsó része) és a csúcs előtti rész
    const size_t tailFrom = lb.at(std::max(0.3, 0.5 * endSec));
    const size_t preTo = lb.at(-0.004);
    const double tailSec = static_cast<double>(y.size() - std::min(y.size(), tailFrom)) / fs;
    const double preSec = static_cast<double>(preTo) / fs;
    const bool tailOk = tailSec >= kMinLineSilenceSec;
    // Megvan-e a vonal a csúcs előtt is (amp: a farokban mért amplitúdó)
    auto seenBefore = [&](double hz, double amp) {
        if (hz < out.preMinHz * 0.999 || preSec * hz < 0.8 * kPreMinCycles) return Seen::Unknown;
        const double a = fitSine(y, { { 0, preTo } }, 2.0 * kPi * hz / fs).amp;
        return a > 0.5 * amp ? Seen::Yes : Seen::No;
    };
    if (noise && noise->ok) out.noises = noise->lines;
    if (tailOk) {
        const HannView vt(y.data() + tailFrom, y.size() - tailFrom, fs);
        for (auto& s : out.noises) {   // a csendben talált vonal az impulzusválaszban
            const double f = refinePeak(vt, s.hz, std::max(1.0 / tailSec, s.hzErr));
            if (!std::isfinite(f) || vt.ratioDb(f) < kLineConfirmDb) continue;
            const double a = vt.amplitude(f);
            if (a < 0.3 * s.irAmp || a > 3.0 * s.irAmp) continue;
            s.inIr = true;
            s.irAmp = a;
            if (s.after == Seen::Unknown) { s.after = Seen::Yes; s.uncertain = false; }
        }
        const BinSpectrum tb = binSpectrum(y, tailFrom, fs, 5.0, kBandMaxHz + 40.0, y.size());
        for (const auto& l : findLines(vt, std::max(p.fMin, 3.0 / tailSec), kBandMaxHz)) {
            if (std::any_of(out.noises.begin(), out.noises.end(), [&](const SteadyNoise& s) { return std::fabs(s.hz - l.hz) < 2.0 / tailSec; }))
                continue;
            // Lecseng-e: a farok saját illesztéséből
            size_t i0 = 0;
            const double half = std::max(8.0, 6.0 / tailSec);
            while (i0 < tb.X.size() && tb.hz(i0) < l.hz - half) ++i0;
            size_t i1 = i0;
            while (i1 < tb.X.size() && tb.hz(i1) <= l.hz + half) ++i1;
            const PoleFit f = fitPoles(tb, i0, i1, { Pole{ 2.0 * kPi * l.hz, 1.0 } }, -3.0);
            if (!f.ok || f.poles[0].d > kLineMaxDecay || f.poles[0].d + 2.0 * f.poles[0].sigD > 2.0 * kLineMaxDecay) continue;
            SteadyNoise s;
            s.hz = l.hz;
            s.hzErr = l.hzErr;
            s.lineDb = l.db;
            s.irAmp = l.amp;
            s.after = Seen::Yes;
            s.before = seenBefore(l.hz, l.amp);
            if (s.before == Seen::No) continue;   // a megérkezés előtt nem volt ott: nem állandó zaj
            s.inIr = true;
            // A mérés előtti csendben nem volt meg: legfeljebb bizonytalan
            s.uncertain = s.before != Seen::Yes || l.db < kLineSureDb || (noise && noise->ok && noise->linesChecked);
            markMains(s);
            out.noises.push_back(s);
        }
        // Kivonás: a farokból becsült állandó szinusz, a teljes válaszból
        for (const auto& s : out.noises) {
            if (!s.inIr) continue;
            const HannView v2(y.data() + tailFrom, y.size() - tailFrom, fs);
            const double fr = refinePeak(v2, s.hz, std::max(1.0 / tailSec, s.hzErr));
            const double om = 2.0 * kPi * (std::isfinite(fr) ? fr : s.hz) / fs;
            subtractSine(y, fitSine(y, { { tailFrom, y.size() } }, om), om);
        }
    }
    std::sort(out.noises.begin(), out.noises.end(), [](const SteadyNoise& a, const SteadyNoise& b) { return a.hz < b.hz; });
    std::vector<double> lineHz;
    for (const auto& s : out.noises)
        if (s.inIr) lineHz.push_back(s.hz);

    // 2. A zaj sűrűsége (E|DFT|² / N): a farokból, és ha a csendből mért nagyobb, abból
    std::vector<double> tailDens;
    constexpr double kDensStep = 4.0;
    if (tailSec > 0.1) {
        const HannView vt(y.data() + tailFrom, y.size() - tailFrom, fs);
        std::vector<double> raw;
        for (double f = 0.0; f <= kBandMaxHz; f += 0.5 * kDensStep) raw.push_back(vt.power(f) / vt.sumW2);
        for (size_t i = 0; i < raw.size(); ++i) {
            std::vector<double> nb;
            for (size_t j = i > 4 ? i - 4 : 0; j < std::min(raw.size(), i + 5); ++j) nb.push_back(raw[j]);
            tailDens.push_back(medianOf(std::move(nb)) / 0.693);   // exponenciális eloszlás: medián = ln2 · várható érték
        }
    }
    auto density = [&](double f) {
        double d = 0.0;
        if (!tailDens.empty()) d = tailDens[std::min(tailDens.size() - 1, static_cast<size_t>(std::lround(f / (0.5 * kDensStep))))];
        if (noise && noise->ok && !noise->floorHz.empty()) {
            const auto it = std::lower_bound(noise->floorHz.begin(), noise->floorHz.end(), f);
            const size_t i = std::min(noise->floorHz.size() - 1, static_cast<size_t>(it - noise->floorHz.begin()));
            d = std::max(d, noise->floorPow[i] / lb.factor);
        }
        return d;
    };

    // 3. Jelöltek: a megérkezés utáni rész spektrumának csúcsai
    const size_t maxLen = static_cast<size_t>(p.maxWindowSec * fs);
    const size_t from0 = lb.at(0.001 * p.startMs), from1 = lb.at(0.001 * p.startMs + kLateSec);
    const size_t n0 = std::min(maxLen, y.size() - from0);
    const double T = static_cast<double>(n0) / fs;
    out.windowMs = 1000.0 * T;
    out.resolutionHz = 1.0 / T;
    std::vector<double> seg(y.begin() + static_cast<std::ptrdiff_t>(from0), y.begin() + static_cast<std::ptrdiff_t>(from0 + n0));
    double segW2 = 0.0;
    for (size_t i = 0; i < n0; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(n0);
        const double w = u < 0.5 ? 1.0 : 0.5 * (1.0 + std::cos(2.0 * kPi * (u - 0.5)));
        seg[i] *= w;
        segW2 += w * w;
    }
    const double gLo = std::max(5.0, p.fMin - 15.0), gHi = std::min(kBandMaxHz, fMax + 15.0);
    const PowerGrid pg(seg, fs);
    const double step = pg.hz;
    const size_t g0 = static_cast<size_t>(std::ceil(gLo / step));
    std::vector<double> gridDb;
    for (size_t i = g0; i < pg.p.size() && static_cast<double>(i) * step <= gHi; ++i) gridDb.push_back(10.0 * std::log10(std::max(pg.p[i], 1e-300)));
    struct Peak { double f, prom; };
    std::vector<Peak> peaks;
    for (size_t i = 1; i + 1 < gridDb.size(); ++i) {
        if (!(gridDb[i] > gridDb[i - 1]) || gridDb[i] < gridDb[i + 1]) continue;
        double vl = gridDb[i], vr = gridDb[i];
        for (size_t j = i; j-- > 0 && gridDb[j] <= gridDb[i];) vl = std::min(vl, gridDb[j]);
        for (size_t j = i + 1; j < gridDb.size() && gridDb[j] <= gridDb[i]; ++j) vr = std::min(vr, gridDb[j]);
        const double prom = gridDb[i] - std::max(vl, vr);
        const double a = gridDb[i - 1], c = gridDb[i + 1], den = a - 2.0 * gridDb[i] + c;
        const double f = (static_cast<double>(g0 + i) + (std::fabs(den) > 1e-12 ? 0.5 * (a - c) / den : 0.0)) * step;
        if (prom >= kPeakPromDb && gridDb[i] >= 10.0 * std::log10(std::max(density(f) * segW2, 1e-300)) + kPeakNoiseDb)
            peaks.push_back({ f, prom });
    }
    std::vector<double> peakHz;
    for (const auto& q : peaks) peakHz.push_back(q.f);
    std::vector<Peak> cands;
    for (const auto& q : peaks)
        if (q.f >= p.fMin && q.f <= fMax) cands.push_back(q);
    std::sort(cands.begin(), cands.end(), [](const Peak& a, const Peak& b) { return a.prom > b.prom; });
    if (cands.size() > kMaxCandidates) cands.resize(kMaxCandidates);

    // 4. A mért görbe (a teljes válaszból, a zajvonalak nélkül) a szintekhez
    std::vector<FreqPoint> curve;
    const double cLo = std::max(10.0, p.fMin * 0.9), cHi = std::min(kBandMaxHz, fMax * 1.4143);
    auto magDb = [&](double f) {
        return 10.0 * std::log10(std::max(std::norm(dftAt(y.data(), y.size(), 2.0 * kPi * f / fs)), 1e-300));
    };
    if (!cands.empty()) {
        for (double f = cLo; f <= cHi; f *= std::pow(2.0, 1.0 / 48.0))
            curve.push_back({ static_cast<float>(f), static_cast<float>(magDb(f)), 0.0f });
        applyMicCalibration(curve, p.micCal);
    }

    // 5. Illesztés jelöltenként, önellenőrzéssel
    const BinSpectrum b0 = binSpectrum(y, from0, fs, gLo - 10.0, gHi + 10.0, maxLen);
    const BinSpectrum b1 = binSpectrum(y, from1, fs, gLo - 10.0, gHi + 10.0, maxLen);
    for (const auto& q : cands) {
        Resonance r;
        r.hz = q.f;
        r.hzErr = 0.5 / T;
        const double noiseBin = density(q.f) * static_cast<double>(n0);
        const LocalFit base = fitAround(b0, q.f, 8.0, peakHz, lineHz, noiseBin, nullptr);
        const int k = base.ok ? poleFor(base.fit, q.f, fs, T) : -1;
        bool decayOk = false;
        double ampStart = 0.0;
        if (k >= 0) {
            const Pole& pl = base.fit.poles[static_cast<size_t>(k)];
            const double hz = pl.w / (2.0 * kPi);
            decayOk = pl.d > kDecayMin * 1.001 && pl.d < kDecayMax * 0.999;
            decayOk = decayOk && kPi * hz / pl.d >= kMinQ;   // ennél szélesebb pólus nem egy zengés
            ampStart = 2.0 * std::abs(pl.c);
            r.hz = hz;
            double eSig = 0.0;
            for (size_t i = base.i0; i < base.i1; ++i) eSig += std::norm(poleAt(pl, b0.hz(i), fs));
            r.fitDb = 10.0 * std::log10(std::max(eSig, 1e-300) / std::max(base.fit.eRes, eSig * 1e-9));
            r.snrDb = 10.0 * std::log10(std::max(std::norm(poleAt(pl, hz, fs)), 1e-300) / std::max(noiseBin, 1e-300));
            if (!(noiseBin > 0.0)) r.snrDb = std::numeric_limits<double>::quiet_NaN();   // nincs mihez viszonyítani
            if (decayOk) {
                r.t60Sec = kLn1000 / pl.d;
                r.seenDecayDb = 60.0 * T / r.t60Sec;
                // Más kezdőpont és szélesebb sáv: mennyit mozdul az eredmény
                double dw = 0.0, dd = 0.0;
                int got = 0;
                for (const auto& v : kVariants) {
                    const LocalFit alt = fitAround(v.late ? b1 : b0, q.f, v.halfHz, peakHz, lineHz, noiseBin, v.seeded ? &base.fit.poles : nullptr);
                    const int ka = alt.ok ? poleFor(alt.fit, hz, fs, T) : -1;
                    if (ka < 0) continue;
                    ++got;
                    dw = std::max(dw, std::fabs(alt.fit.poles[static_cast<size_t>(ka)].w - pl.w));
                    dd = std::max(dd, std::fabs(alt.fit.poles[static_cast<size_t>(ka)].d - pl.d));
                }
                r.hzErr = std::max(kMinHzErrFloor, std::hypot(dw, 2.0 * pl.sigW) / (2.0 * kPi));
                r.t60ErrSec = std::max(kMinT60RelErr, std::hypot(dd, 2.0 * pl.sigD) / pl.d) * r.t60Sec;
                if (got < static_cast<int>(sizeof(kVariants) / sizeof(kVariants[0])) || r.t60ErrSec > kMaxT60RelErr * r.t60Sec || r.hzErr > std::max(kMaxHzErr, kMaxHzRelErr * hz))
                    r.flags |= kResUnstable;
                for (size_t j = 0; j < base.fit.poles.size(); ++j) {
                    const Pole& o = base.fit.poles[j];
                    if (static_cast<int>(j) == k || o.fixed) continue;
                    // a félteljesítményű sávszélesség d / π. Másfél sávszélességnél közelebbi szomszéd, ha itt érdemben
                    // hozzájárul: a két zengés szétosztása már az illesztésen múlik
                    if (std::fabs(o.w - pl.w) < kOverlapWidths * (pl.d + o.d) &&
                        std::norm(poleAt(o, hz, fs)) > 0.05 * std::norm(poleAt(pl, hz, fs)))
                        r.flags |= kResOverlap;
                }
            }
        }
        if (decayOk && !(r.t60ErrSec <= kGiveUpT60RelErr * r.t60Sec)) decayOk = false;   // ekkora hibával nem érték
        if (!decayOk) {
            r.hz = q.f;   // a csúcs helye mérhető, a lecsengés nem
            r.hzErr = 0.5 / T;
            r.flags |= kResNoDecay;
            r.t60Sec = r.t60ErrSec = std::numeric_limits<double>::quiet_NaN();
        }
        // Állandó zaj ugyanott: csak akkor zengés, ha a zajnál nem kisebb, és akkor is bizonytalan
        bool drop = false;
        for (const auto& s : out.noises) {
            if (std::fabs(s.hz - r.hz) > std::max(1.5 / T, 1.5) + r.hzErr) continue;
            r.flags |= kResNearNoise;
            drop = drop || !decayOk || ampStart < s.irAmp;
        }
        if (drop) continue;
        if (r.fitDb < kMinFitDb && decayOk) r.flags |= kResWeakFit;
        if (T < kMinWindowSec || (decayOk && r.seenDecayDb < kMinSeenDecayDb)) r.flags |= kResShortWindow;
        if (r.snrDb < kMinSnrDb && decayOk) r.flags |= kResLowSnr;
        r.reliable = r.flags == 0;

        const double bw = decayOk ? kLn1000 / r.t60Sec / kPi : 1.0 / T;
        const double skip = std::max(bw, r.hz * (std::pow(2.0, 1.0 / 12.0) - 1.0));
        std::vector<double> around;
        for (const auto& c : curve)
            if (c.freq >= r.hz / 1.41421356 && c.freq <= r.hz * 1.41421356 && std::fabs(c.freq - r.hz) > skip) around.push_back(c.magDb);
        std::vector<FreqPoint> here{ { static_cast<float>(r.hz), static_cast<float>(magDb(r.hz)), 0.0f } };
        applyMicCalibration(here, p.micCal);
        r.levelDb = around.empty() ? 0.0 : here[0].magDb - medianOf(std::move(around));
        if (r.levelDb < p.minLevelDb) continue;
        // Kis csúcs, értelmezhető lecsengés nélkül: nincs mit állítani. A nagyot akkor is felsoroljuk, T60 nélkül.
        if (!decayOk && q.prom < kBigPeakDb && r.levelDb < kBigPeakDb) continue;

        // Két jelölt ugyanarra a zengésre: a jobban illesztett marad
        const auto same = std::find_if(out.items.begin(), out.items.end(), [&](const Resonance& o) {
            return std::fabs(o.hz - r.hz) < std::max(0.5 / T, 0.25 * bw);
        });
        if (same == out.items.end()) out.items.push_back(r);
        else if (r.fitDb > same->fitDb) *same = r;
    }
    std::sort(out.items.begin(), out.items.end(), [](const Resonance& a, const Resonance& b) { return a.hz < b.hz; });
    out.ok = true;
    return out;
}

}  // namespace aqulify::room
