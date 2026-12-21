#pragma once
/**
 * @file hum_remove.hpp
 * @brief S3 L2: a hálózati brumm (50 / 60 Hz és a 2–3. felharmonikus) becslése a felvétel mérőjel nélküli
 * ablakaiból, a hatása a mért görbén, és a kivonása a felvételből.
 *
 * Tiszta DSP, platformfüggetlen. A mérés utáni háttérszálon fut, a valós idejű szálon soha: foglal, és nem
 * jelzésbiztos. A mérésbe még nincs bekötve (L3).
 *
 * Menet (terv: _eszkozok/terv-s3-windows-meres-2026-12-21.md, 4. pont):
 *  1. detect():   durva frekvencia egy ablakból (Hann-ablakos DFT, a vonal a környezete mediánja fölött ≥ 12 dB).
 *  2. fit():      ablakonként a helyi alapfrekvencia (rácskeresés + parabola), ezekből közös frekvencia és lineáris
 *                 vándorlás; utána az ablakokon együtt harmonikusonként egy közös amplitúdó és fázis (legkisebb
 *                 négyzetek). A kapu az ablakonként külön illesztett fázist és amplitúdót a közös modellhez méri.
 *  3. effect():   a brummal és a modell kivonásával kapott felvételt ugyanazon a dekonvolúciós úton (inverz szűrő,
 *                 farinaDeconvolve, frekvenciamenet, simítás) értékeli ki, és a két görbe legnagyobb eltérését adja.
 *  4. subtract(): a modell kivonása egy felvételszeletből (csak ha a kapu átengedte).
 *
 * Eltérés a tervtől (indoklással, L2-jelentés):
 *  - A frekvencia nem közös rácskereséssel jön a fázisok összhangjára, hanem az ablakonkénti helyi frekvenciákból.
 *    Két ablaknál a közös rácskeresés a két ablak fáziseltérését mindig eltüntetné, és a kapu vak maradna.
 *  - A lineáris vándorlás (Hz/s) a modell része: ha a helyi frekvenciák eltérnek, a fázis négyzetes tagot kap.
 *  - A durva frekvencia a Grandke-féle Hann-becslővel számol (a Hann-ablakra pontos), és a vonal környezete a
 *    vonaltól 3–8 binre van (0,8 s-os Hann-ablaknál a főnyaláb ±2,5 Hz, a ±2 Hz-es környezet a vonal része lenne).
 */

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "deconv.hpp"
#include "smoothing.hpp"
#include "sweep.hpp"

namespace aqulify::room::hum {

constexpr double kPi = 3.14159265358979323846;
/** A durva észlelés küszöbe: a vonal ennyivel a környezete mediánja fölött (dB). */
constexpr double kDetectMinDb = 12.0;
/** A modell harmonikusai (alap + 2. + 3.). */
constexpr int kHarmonics = 3;
/** A legrövidebb használható ablak (s): ennél rövidebbből a helyi frekvencia pontatlan. */
constexpr double kMinWindowSec = 0.25;
/** Helyi frekvencia: durva rács ±kCoarseSpanHz, kCoarseStepHz lépéssel; finom rács ±kFineSpanHz, kFineStepHz. */
constexpr double kCoarseSpanHz = 0.4;
constexpr double kCoarseStepHz = 0.010;
constexpr double kFineSpanHz = 0.015;
constexpr double kFineStepHz = 0.0005;
/** Kapu: az ablakonként illesztett alapharmonikus fázisa / amplitúdója ennyinél jobban nem térhet el a közöstől. */
constexpr double kGatePhaseRad = 0.3;
constexpr double kGateAmpRel = 0.20;
/** A vándorlás felső határa (Hz/s): efölött a becslés nem hihető (a hálózat ennél jóval lassabban vándorol). */
constexpr double kMaxDriftHzPerSec = 0.05;
/** Felharmonikus csak akkor kerül a modellbe, ha az amplitúdója a becslés szórásának legalább ennyiszerese. */
constexpr double kHarmonicMinSigma = 6.0;
/** D4: a felület ekkora hatás fölött kínálja fel a kivonást (dB). */
constexpr double kOfferDb = 0.5;

/** Ablak a felvételben (mintaindex és hossz). */
struct Window {
    size_t start = 0;
    size_t count = 0;
};

struct Detection {
    int mainsHz = 0;          // 0: nincs brumm; 50 vagy 60
    double coarseHz = 0.0;    // a durva alapfrekvencia
    double lineDb = 0.0;      // a (győztes) vonal a környezete mediánja fölött (dB)
};

struct Harmonic {
    double a = 0.0, b = 0.0;  // y = a·cos(kΦ) + b·sin(kΦ)
    double amp = 0.0;         // √(a² + b²)
    bool used = false;        // a modell része (az alap mindig, ha a fit ok)
};

struct WindowCheck {
    double freqHz = 0.0;      // a helyi alapfrekvencia
    double centerSec = 0.0;   // az ablak közepe a felvételben (s)
    double phaseDevRad = 0.0; // az alapharmonikus fázisa a közös modellhez képest
    double ampDevRel = 0.0;   // az alapharmonikus amplitúdója a közöshöz képest (relatív)
};

struct Fit {
    bool ok = false;          // van modell (észlelt brumm, illeszthető ablakok)
    bool rejected = false;    // a brumm nem állandó (vagy nem illeszthető): kivonás nincs
    int mainsHz = 0;
    uint32_t sampleRate = 0;
    double f0 = 0.0;          // az alapfrekvencia a tcSec időpontban (Hz)
    double driftHzPerSec = 0.0;
    double tcSec = 0.0;       // a modell időbeli középpontja (a felvétel elejétől)
    Harmonic h[kHarmonics];
    double maxPhaseDevRad = 0.0;
    double maxAmpDevRel = 0.0;
    std::vector<WindowCheck> windows;
};

struct EffectParams {
    float startFreq = 10.0f;
    float endFreq = 20000.0f;
    float durationSec = 3.0f;
    float levelDb = -20.0f;
    int smoothingFraction = 6;
};

struct Effect {
    bool ok = false;
    double maxDb = 0.0;       // a brummos és a brumm nélküli (modellel tisztított) görbe legnagyobb eltérése
    double atHz = 0.0;        // ennél a frekvenciánál
};

namespace detail {

inline bool windowValid(const std::vector<float>& x, const Window& w, uint32_t sr) {
    return sr > 0 && w.count >= static_cast<size_t>(kMinWindowSec * sr) && w.start <= x.size() &&
           w.count <= x.size() - w.start;
}

/** Szimmetrikus Hann-súly; a közepe a (count − 1) / 2. minta. */
inline std::vector<double> hannWeighted(const std::vector<float>& x, const Window& w) {
    std::vector<double> hx(w.count);
    for (size_t i = 0; i < w.count; ++i)
        hx[i] = (0.5 - 0.5 * std::cos(2.0 * kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(w.count))) *
                static_cast<double>(x[w.start + i]);
    return hx;
}

/** |Σ hx[i]·e^(−j2πf·i/sr)|² (forgató szorzással). */
inline double powerAt(const std::vector<double>& hx, double f, uint32_t sr) {
    const double dw = -2.0 * kPi * f / static_cast<double>(sr);
    const std::complex<double> rot(std::cos(dw), std::sin(dw));
    std::complex<double> z(1.0, 0.0), acc(0.0, 0.0);
    for (double v : hx) {
        acc += v * z;
        z *= rot;
    }
    return std::norm(acc);
}

/**
 * Helyi alapfrekvencia egy ablakban: durva rács, finom rács, parabola a log-teljesítményen. NAN, ha a csúcs a
 * keresett tartomány szélén van (a durva becslés rossz volt).
 */
inline double localFreqHz(const std::vector<float>& x, const Window& w, uint32_t sr, double centerHz) {
    const auto hx = hannWeighted(x, w);
    const int nc = static_cast<int>(std::lround(kCoarseSpanHz / kCoarseStepHz));
    int bestC = 0;
    double bestP = -1.0;
    for (int j = -nc; j <= nc; ++j) {
        const double p = powerAt(hx, centerHz + j * kCoarseStepHz, sr);
        if (p > bestP) { bestP = p; bestC = j; }
    }
    if (bestC == -nc || bestC == nc || !(bestP > 0.0)) return NAN;
    const double fc = centerHz + bestC * kCoarseStepHz;
    const int nf = static_cast<int>(std::lround(kFineSpanHz / kFineStepHz));
    std::vector<double> p(static_cast<size_t>(2 * nf + 1));
    int best = 0;
    for (int j = -nf; j <= nf; ++j) {
        p[static_cast<size_t>(j + nf)] = powerAt(hx, fc + j * kFineStepHz, sr);
        if (p[static_cast<size_t>(j + nf)] > p[static_cast<size_t>(best + nf)]) best = j;
    }
    if (best == -nf || best == nf) return NAN;
    const double y0 = std::log(std::max(1e-300, p[static_cast<size_t>(best + nf - 1)]));
    const double y1 = std::log(std::max(1e-300, p[static_cast<size_t>(best + nf)]));
    const double y2 = std::log(std::max(1e-300, p[static_cast<size_t>(best + nf + 1)]));
    const double den = y0 - 2.0 * y1 + y2;
    const double frac = std::abs(den) > 1e-300 ? std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5) : 0.0;
    return fc + (best + frac) * kFineStepHz;
}

/** A modell alapfázisa a felvétel i. mintájánál. */
inline double phaseAt(const Fit& f, double i) {
    const double tau = i / static_cast<double>(f.sampleRate) - f.tcSec;
    return 2.0 * kPi * (f.f0 * tau + 0.5 * f.driftHzPerSec * tau * tau);
}

/** cos(kΦ), sin(kΦ) k = 1..3-ra egyetlen cos/sin hívásból. */
inline void harmonicBasis(double phi, double c[kHarmonics], double s[kHarmonics]) {
    const double c1 = std::cos(phi), s1 = std::sin(phi);
    c[0] = c1;
    s[0] = s1;
    c[1] = 2.0 * c1 * c1 - 1.0;
    s[1] = 2.0 * s1 * c1;
    c[2] = c1 * (4.0 * c1 * c1 - 3.0);
    s[2] = s1 * (3.0 - 4.0 * s1 * s1);
}

struct Sums {
    double cc = 0.0, cs = 0.0, ss = 0.0, xc = 0.0, xs = 0.0;
    void add(const Sums& o) { cc += o.cc; cs += o.cs; ss += o.ss; xc += o.xc; xs += o.xs; }
    bool solve(double& a, double& b) const {
        const double det = cc * ss - cs * cs;
        if (!(std::abs(det) > 1e-300)) return false;
        a = (xc * ss - xs * cs) / det;
        b = (xs * cc - xc * cs) / det;
        return true;
    }
};

inline double modelAt(const Fit& f, double i) {
    double c[kHarmonics], s[kHarmonics];
    harmonicBasis(phaseAt(f, i), c, s);
    double y = 0.0;
    for (int k = 0; k < kHarmonics; ++k)
        if (f.h[k].used) y += f.h[k].a * c[k] + f.h[k].b * s[k];
    return y;
}

inline std::vector<float> removeDc(const std::vector<float>& x) {
    std::vector<float> y(x.size());
    if (x.empty()) return y;
    double mean = 0.0;
    for (float v : x) mean += static_cast<double>(v);
    mean /= static_cast<double>(x.size());
    for (size_t i = 0; i < x.size(); ++i) y[i] = static_cast<float>(static_cast<double>(x[i]) - mean);
    return y;
}

}  // namespace detail

/**
 * Durva észlelés egy mérőjel nélküli ablakból (a terv E ablaka). Az 50 és a 60 Hz közül az nyer, amelyiknek a vonala
 * jobban kiemelkedik; kDetectMinDb alatt nincs brumm.
 */
inline Detection detect(const std::vector<float>& x, const Window& w, uint32_t sr) {
    Detection d;
    if (!detail::windowValid(x, w, sr)) return d;
    const auto hx = detail::hannWeighted(x, w);
    const double df = static_cast<double>(sr) / static_cast<double>(w.count);
    auto mag = [&](long m) { return std::sqrt(detail::powerAt(hx, static_cast<double>(m) * df, sr)); };
    for (int mains : {50, 60}) {
        const long m0 = std::lround(mains / df);
        long k = m0;
        double best = -1.0;
        for (long m = m0 - 1; m <= m0 + 1; ++m) {
            const double v = mag(m);
            if (v > best) { best = v; k = m; }
        }
        std::vector<double> nb;
        for (long dist = 3; dist <= 8; ++dist) {
            if (k - dist > 0) nb.push_back(mag(k - dist) * mag(k - dist));
            nb.push_back(mag(k + dist) * mag(k + dist));
        }
        std::nth_element(nb.begin(), nb.begin() + static_cast<std::ptrdiff_t>(nb.size() / 2), nb.end());
        const double med = nb[nb.size() / 2];
        const double lineDb = 10.0 * std::log10(std::max(1e-300, best * best) / std::max(1e-300, med));
        if (lineDb >= kDetectMinDb && (d.mainsHz == 0 || lineDb > d.lineDb)) {
            // Grandke: a Hann-ablakos vonal tört binje a nagyobbik szomszédból (tiszta szinuszra pontos)
            const double lo = mag(k - 1), hi = mag(k + 1);
            const double alpha = std::max(lo, hi) / std::max(1e-300, best);
            const double delta = std::clamp((2.0 * alpha - 1.0) / (alpha + 1.0), 0.0, 0.5) * (hi >= lo ? 1.0 : -1.0);
            d.mainsHz = mains;
            d.coarseHz = (static_cast<double>(k) + delta) * df;
            d.lineDb = lineDb;
        }
    }
    return d;
}

/**
 * Illesztés az ablakokon együtt (a terv E, F és „both” módban K ablaka). Kevesebb mint két használható ablaknál a
 * brumm állandósága nem ellenőrizhető: rejected = true.
 */
inline Fit fit(const std::vector<float>& x, uint32_t sr, const std::vector<Window>& windows, const Detection& det) {
    Fit f;
    f.mainsHz = det.mainsHz;
    f.sampleRate = sr;
    if (det.mainsHz == 0 || sr == 0) return f;
    std::vector<Window> ws;
    for (const auto& w : windows)
        if (detail::windowValid(x, w, sr)) ws.push_back(w);
    f.ok = true;
    if (ws.size() < 2) { f.rejected = true; return f; }

    // 1. Helyi frekvenciák, és belőlük közös frekvencia + lineáris vándorlás (súlyozott regresszió)
    double sw = 0.0, st = 0.0;
    for (const auto& w : ws) {
        WindowCheck wc;
        wc.freqHz = detail::localFreqHz(x, w, sr, det.coarseHz);
        wc.centerSec = (static_cast<double>(w.start) + 0.5 * static_cast<double>(w.count - 1)) / sr;
        if (!std::isfinite(wc.freqHz)) { f.rejected = true; return f; }
        f.windows.push_back(wc);
        sw += static_cast<double>(w.count);
        st += static_cast<double>(w.count) * wc.centerSec;
    }
    f.tcSec = st / sw;
    double sf = 0.0, stt = 0.0, stf = 0.0;
    for (size_t i = 0; i < ws.size(); ++i) {
        const double wgt = static_cast<double>(ws[i].count), dt = f.windows[i].centerSec - f.tcSec;
        sf += wgt * f.windows[i].freqHz;
        stt += wgt * dt * dt;
        stf += wgt * dt * f.windows[i].freqHz;
    }
    f.f0 = sf / sw;
    f.driftHzPerSec = stt > 0.0 ? stf / stt : 0.0;
    if (std::abs(f.driftHzPerSec) > kMaxDriftHzPerSec) { f.rejected = true; return f; }

    // 2. Harmonikusonként közös amplitúdó és fázis (legkisebb négyzetek), ablakonként külön is (a kapuhoz)
    std::vector<detail::Sums> per(ws.size() * kHarmonics);
    for (size_t wi = 0; wi < ws.size(); ++wi) {
        for (size_t i = ws[wi].start; i < ws[wi].start + ws[wi].count; ++i) {
            double c[kHarmonics], s[kHarmonics];
            detail::harmonicBasis(detail::phaseAt(f, static_cast<double>(i)), c, s);
            const double v = x[i];
            for (int k = 0; k < kHarmonics; ++k) {
                auto& q = per[wi * kHarmonics + static_cast<size_t>(k)];
                q.cc += c[k] * c[k];
                q.cs += c[k] * s[k];
                q.ss += s[k] * s[k];
                q.xc += v * c[k];
                q.xs += v * s[k];
            }
        }
    }
    size_t nTotal = 0;
    for (const auto& w : ws) nTotal += w.count;
    for (int k = 0; k < kHarmonics; ++k) {
        detail::Sums all;
        for (size_t wi = 0; wi < ws.size(); ++wi) all.add(per[wi * kHarmonics + static_cast<size_t>(k)]);
        if (!all.solve(f.h[k].a, f.h[k].b)) { f.rejected = true; return f; }
        f.h[k].amp = std::hypot(f.h[k].a, f.h[k].b);
        f.h[k].used = true;
    }
    // A maradék szórásából: melyik harmonikus emelkedik ki a becslés zajából
    double rr = 0.0;
    for (const auto& w : ws)
        for (size_t i = w.start; i < w.start + w.count; ++i) {
            const double e = static_cast<double>(x[i]) - detail::modelAt(f, static_cast<double>(i));
            rr += e * e;
        }
    const double sigmaAmp = std::sqrt(rr / static_cast<double>(nTotal)) * std::sqrt(2.0 / static_cast<double>(nTotal));
    for (int k = 0; k < kHarmonics; ++k) f.h[k].used = f.h[k].amp >= kHarmonicMinSigma * sigmaAmp;
    if (!f.h[0].used) { f.rejected = true; return f; }

    // 3. Kapu az alapharmonikuson: a fázismutató a = Re, −b = Im (y = Re{(a − jb)·e^(jΦ)})
    const std::complex<double> pj(f.h[0].a, -f.h[0].b);
    for (size_t wi = 0; wi < ws.size(); ++wi) {
        double a = 0.0, b = 0.0;
        if (!per[wi * kHarmonics].solve(a, b)) { f.rejected = true; return f; }
        const std::complex<double> pw(a, -b);
        auto& wc = f.windows[wi];
        wc.phaseDevRad = std::abs(std::arg(pw * std::conj(pj)));
        wc.ampDevRel = std::abs(std::abs(pw) - std::abs(pj)) / std::abs(pj);
        f.maxPhaseDevRad = std::max(f.maxPhaseDevRad, wc.phaseDevRad);
        f.maxAmpDevRel = std::max(f.maxAmpDevRel, wc.ampDevRel);
    }
    if (f.maxPhaseDevRad > kGatePhaseRad || f.maxAmpDevRel > kGateAmpRel) f.rejected = true;
    return f;
}

/**
 * A modell egy szelete: a felvétel offset. mintájától n minta. onlyHarmonic: 0 = minden használt harmonikus, 1..3 =
 * csak az az egy (a tesztekhez).
 */
inline std::vector<float> render(const Fit& f, size_t offset, size_t n, int onlyHarmonic = 0) {
    std::vector<float> y(n, 0.0f);
    if (!f.ok || f.sampleRate == 0) return y;
    for (size_t i = 0; i < n; ++i) {
        double c[kHarmonics], s[kHarmonics];
        detail::harmonicBasis(detail::phaseAt(f, static_cast<double>(offset + i)), c, s);
        double v = 0.0;
        for (int k = 0; k < kHarmonics; ++k)
            if (f.h[k].used && (onlyHarmonic == 0 || onlyHarmonic == k + 1)) v += f.h[k].a * c[k] + f.h[k].b * s[k];
        y[i] = static_cast<float>(v);
    }
    return y;
}

/**
 * A modell kivonása egy felvételszeletből; a szelet 0. mintája a felvétel segOffset. mintája. Csak akkor nyúl a
 * szelethez, ha van modell és a kapu átengedte; különben a szelet bitre változatlan, és a visszatérés false.
 */
inline bool subtract(std::vector<float>& seg, size_t segOffset, const Fit& f) {
    if (!f.ok || f.rejected || f.sampleRate == 0) return false;
    for (size_t i = 0; i < seg.size(); ++i)
        seg[i] = static_cast<float>(static_cast<double>(seg[i]) - detail::modelAt(f, static_cast<double>(segOffset + i)));
    return true;
}

/**
 * Hatásbecslés: a szeletet (a dekonvolúcióba menő felvételt) a brummal és a modell kivonásával is kiértékeli a mérés
 * útján (DC-eltávolítás, inverz szűrő, farinaDeconvolve a mérés csúcs előtti részével és 300 ms-mal, frekvenciamenet,
 * simítás), és a két görbe legnagyobb eltérését adja a kiértékelt sávban. A kapu döntésétől független (a modell akkor
 * is van, ha a kapu elvetette). ok = false, ha nincs modell, vagy a két dekonvolúció csúcsa nem ugyanott van.
 */
inline Effect effect(const std::vector<float>& seg, size_t segOffset, const Fit& f, uint32_t sr, const EffectParams& p) {
    Effect e;
    if (!f.ok || sr == 0 || seg.empty()) return e;
    std::vector<float> clean = seg;
    {
        Fit g = f;
        g.rejected = false;   // a becsléshez a modellt a kapu döntésétől függetlenül kivonjuk
        subtract(clean, segOffset, g);
    }
    const auto a = detail::removeDc(seg);
    const auto b = detail::removeDc(clean);
    const float amp = static_cast<float>(std::pow(10.0, std::clamp(p.levelDb, -60.0f, -6.0f) / 20.0));
    const auto inv = generateInverseFilter(p.startFreq, p.endFreq, p.durationSec, sr, amp);
    const double preMs = deconvPreMs(p.durationSec, p.startFreq, p.endFreq, 5.0);
    const FarinaResult ra = farinaDeconvolve(a, inv, sr, preMs, 300.0);
    const FarinaResult rb = farinaDeconvolve(b, inv, sr, preMs, 300.0);
    if (!ra.ok || !rb.ok || ra.ir.size() != rb.ir.size() || ra.peakInIr != rb.peakInIr ||
        std::abs(ra.arrivalSamples - rb.arrivalSamples) >= 0.5)
        return e;
    const auto sa = smoothSpectrum(calculateFrequencyResponse(ra.ir, sr, 240), p.smoothingFraction);
    const auto sb = smoothSpectrum(calculateFrequencyResponse(rb.ir, sr, 240), p.smoothingFraction);
    const float evalLow = std::max(20.0f, p.startFreq * 2.0f);
    for (size_t i = 0; i < sa.size() && i < sb.size(); ++i) {
        if (sa[i].freq < evalLow || sa[i].freq > p.endFreq) continue;
        const double d = std::abs(static_cast<double>(sa[i].magDb) - static_cast<double>(sb[i].magDb));
        if (d > e.maxDb) { e.maxDb = d; e.atHz = sa[i].freq; }
    }
    e.ok = true;
    return e;
}

/** D4: a felület felkínálja-e a kivonást. */
inline bool shouldOffer(const Effect& e) { return e.ok && e.maxDb >= kOfferDb; }

}  // namespace aqulify::room::hum
