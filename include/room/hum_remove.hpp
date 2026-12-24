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
 *  - A lineáris vándorlás (Hz/s) a modell része: ha a helyi frekvenciák eltérnek, a fázis négyzetes tagot kap.
 *
 * L4-javítás (az első valódi felvételek után: egy laptopventilátor 49,76 Hz-es zúgását a régi kapu átengedte):
 *  - Csak hálózati frekvencia (50 / 60 Hz ± kMainsTolHz) lehet brumm, már az észlelésnél (a felület így nem jelez
 *    brummot), és az illesztés után is.
 *  - Az ablakonkénti helyi frekvencia bizonytalanságát (σ) a vonal kiemelkedéséből becsüljük. A közös frekvencia és
 *    a vándorlás ezzel súlyozott; a vándorlás csak akkor kerül a modellbe, ha a bizonytalanságánál nagyobb, és
 *    kMaxDriftHzPerSec fölött (a bizonytalanságon túl) elvetés.
 *  - Utána összefüggő (a fázisokat is egyeztető) frekvenciakeresés az összes ablakon, de csak a helyi becslés
 *    ±max(kCoherentSigmas · σ, kCoherentMinHz) környezetében. Ha a fázisok csak ezen kívül egyeznének (a legjobb
 *    pont a tartomány szélén van), a brumm nem állandó: elvetés. Ez a régi fáziskapu helyett dolgozik: két ablaknál
 *    a közös keresés a fáziseltérést a tartományon belül eltüntetné, ezért a tartomány szélessége maga a kapu.
 *    Gyenge vonalnál (nagy σ) a tartomány széles, és a kapu kevésbé szigorú; ott a hatás is kicsi.
 *  - Két ablaknál az amplitúdó-kapu szigorúbb (a becslés bizonytalanságától függően kGateAmpRel2Min..kGateAmpRel).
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
/** A vándorlás felső határa (Hz/s): efölött nem hálózati (a hálózat egy mérés néhány másodperce alatt ennél jóval
 *  lassabban vándorol). L4: 0,05-ről 0,005-re. */
constexpr double kMaxDriftHzPerSec = 0.005;
/** L4: hálózati brumm csak 50 / 60 Hz ± ennyi lehet (az európai és az amerikai hálózat tartósan ezen belül marad). */
constexpr double kMainsTolHz = 0.2;
/** L4: a helyi frekvencia szórása σ = kFreqSigmaScale / (π · T · √L) (L: a vonal és a környezete teljesítményaránya).
 *  Az 1 / (π · T · √L) a Cramér–Rao-korlát; a Hann-ablakos rácskereső tényleges hibája ennek kb. 2–2,5-szerese
 *  (test_room H11: −70 dBFS-es brumm −65 dBFS-es zajban, 80 szakasz), ezért 2,5. */
constexpr double kFreqSigmaScale = 2.5;
/** L4: az összefüggő frekvenciakeresés tartománya a helyi becslés körül: ±max(kCoherentSigmas · σ, kCoherentMinHz). */
constexpr double kCoherentSigmas = 3.0;
constexpr double kCoherentMinHz = 0.002;
/** L4: az észlelésnél a helyi frekvencia ennyi szórással együtt is a hálózati sávban kell legyen. A gyenge vonal
 *  (≈ 22 dB alatti kiemelkedés 0,8 s-os ablakban) így nem brumm: a frekvenciája nem igazolható, és a hatása is kicsi. */
constexpr double kDetectSigmas = 2.0;
/** L4: a vándorlás csak ennyi szórásnyi eltérés fölött számít valódinak (alatta a modell vándorlása 0). */
constexpr double kDriftSigmas = 2.0;
/** L4: két ablaknál az amplitúdó-kapu: kAmpSigmas · σ, kGateAmpRel2Min és kGateAmpRel közé szorítva. */
constexpr double kGateAmpRel2Min = 0.05;
constexpr double kAmpSigmas = 4.0;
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
    double localHz = 0.0;     // L4: a helyi (finom) frekvencia, ha volt kiemelkedő vonal
    int offMainsHz = 0;       // L4: 50 / 60 Hz közelében kiemelkedő vonal volt, de a frekvenciája nem hálózati
};

/** L4: miért vetette el a kapu a modellt (a próbaprogram és a jelentések kiírásához). */
enum class RejectReason { None, FewWindows, NoFrequency, OffMains, Drift, Incoherent, Weak, Phase, Amplitude };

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
    double freqSigmaHz = 0.0; // L4: a helyi frekvencia becsült szórása
    double lineRatio = 0.0;   // L4: a vonal és a környezete teljesítményaránya (lineáris)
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
    RejectReason reason = RejectReason::None;   // L4
    double freqSigmaHz = 0.0;   // L4: a helyi becslésekből számolt közös frekvencia szórása
    double driftRawHzPerSec = 0.0;   // L4: a helyi frekvenciákból becsült vándorlás (a modellbe csak szignifikánsan)
    double gateAmpRel = 0.0;    // L4: az alkalmazott amplitúdó-kapu
    double gatePhaseRad = 0.0;  // L4: az alkalmazott fáziskapu
};

inline const char* rejectReasonText(RejectReason r) {
    switch (r) {
        case RejectReason::None: return "átengedi";
        case RejectReason::FewWindows: return "kevés használható ablak";
        case RejectReason::NoFrequency: return "a frekvencia nem becsülhető";
        case RejectReason::OffMains: return "a frekvenciája nem hálózati";
        case RejectReason::Drift: return "túl gyorsan vándorol";
        case RejectReason::Incoherent: return "a fázisa nem folytonos (nem állandó)";
        case RejectReason::Weak: return "az alap nem emelkedik ki a zajból";
        case RejectReason::Phase: return "a fázisa ablakonként eltér";
        case RejectReason::Amplitude: return "a szintje ablakonként eltér";
    }
    return "";
}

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

/**
 * L4: a vonal (f) és a környezete teljesítményaránya egy Hann-súlyozott ablakban. A környezet a vonaltól 5–12 binre
 * (a medián), hogy a Hann-ablak oldalnyalábja (3 binnél −31 dB) ne számítson zajnak.
 */
inline double lineRatioAt(const std::vector<double>& hx, double f, uint32_t sr) {
    const double df = static_cast<double>(sr) / static_cast<double>(hx.size());
    std::vector<double> nb;
    for (int dist = 5; dist <= 12; ++dist) {
        if (f - dist * df > 0.0) nb.push_back(powerAt(hx, f - dist * df, sr));
        nb.push_back(powerAt(hx, f + dist * df, sr));
    }
    std::nth_element(nb.begin(), nb.begin() + static_cast<std::ptrdiff_t>(nb.size() / 2), nb.end());
    return powerAt(hx, f, sr) / std::max(1e-300, nb[nb.size() / 2]);
}

/**
 * L4: összefüggő teljesítmény az ablakokon együtt: |Σ_ablak Σ_i hann·x[i]·e^(−jΦ(i))|², Φ(i) = 2π(f·τ + d·τ²/2),
 * τ = i/sr − tc. A fázis forgatással (csipogó jelre: a forgató is forog), ablakonként egy cos/sin.
 */
inline double coherentPower(const std::vector<std::vector<double>>& hx, const std::vector<Window>& ws, uint32_t sr,
                            double f, double d, double tc) {
    std::complex<double> acc(0.0, 0.0);
    const double dt = 1.0 / static_cast<double>(sr);
    for (size_t w = 0; w < ws.size(); ++w) {
        const double tau0 = static_cast<double>(ws[w].start) * dt - tc;
        const double ph0 = 2.0 * kPi * (f * tau0 + 0.5 * d * tau0 * tau0);
        // Φ(i+1) − Φ(i) = 2π(f·dt + d·τ_i·dt + d·dt²/2); a lépés lépésenként 2π·d·dt²-tel nő
        const double st0 = 2.0 * kPi * (f * dt + d * tau0 * dt + 0.5 * d * dt * dt);
        const double inc = 2.0 * kPi * d * dt * dt;
        std::complex<double> z = std::polar(1.0, -ph0), r = std::polar(1.0, -st0);
        const std::complex<double> q = std::polar(1.0, -inc);
        std::complex<double> a(0.0, 0.0);
        for (double v : hx[w]) {
            a += v * z;
            z *= r;
            r *= q;
        }
        acc += a;
    }
    return std::norm(acc);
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
            const double coarse = (static_cast<double>(k) + delta) * df;
            // L4: csak igazolhatóan hálózati frekvencián brumm: a finom helyi becslés a bizonytalanságával (kDetectSigmas ·
            // σ) együtt is a ±kMainsTolHz sávon belül van. A nem hálózati vagy bizonytalan frekvenciájú vonal (ventilátor,
            // motor, gyenge zúgás) nem brumm: a felület sem jelzi. Ha a finom becslés nem sikerül, nem brumm.
            const double lf = detail::localFreqHz(x, w, sr, coarse);
            const double fHz = std::isfinite(lf) ? lf : coarse;
            const double ratio = std::isfinite(lf) ? std::max(1.0, detail::lineRatioAt(hx, lf, sr)) : 1.0;
            const double sigma = kFreqSigmaScale / (kPi * (static_cast<double>(w.count) / sr) * std::sqrt(ratio));
            if (!std::isfinite(lf) || std::abs(fHz - mains) + kDetectSigmas * sigma > kMainsTolHz) {
                if (d.mainsHz == 0 && lineDb > d.lineDb) { d.offMainsHz = mains; d.localHz = fHz; d.lineDb = lineDb; d.coarseHz = coarse; }
                continue;
            }
            d.mainsHz = mains;
            d.coarseHz = coarse;
            d.localHz = fHz;
            d.lineDb = lineDb;
            d.offMainsHz = 0;
        }
    }
    if (d.mainsHz == 0 && d.offMainsHz == 0) d.lineDb = 0.0;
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
    auto reject = [&f](RejectReason r) { f.rejected = true; f.reason = r; return f; };
    if (ws.size() < 2) return reject(RejectReason::FewWindows);
    const double mains = static_cast<double>(det.mainsHz);

    // 1. Helyi frekvenciák és a szórásuk (a vonal kiemelkedéséből); ezekből a σ⁻²-tel súlyozott közös frekvencia és
    //    lineáris vándorlás
    std::vector<std::vector<double>> hxs;
    double sw = 0.0, st = 0.0;
    for (const auto& w : ws) {
        WindowCheck wc;
        wc.freqHz = detail::localFreqHz(x, w, sr, det.coarseHz);
        wc.centerSec = (static_cast<double>(w.start) + 0.5 * static_cast<double>(w.count - 1)) / sr;
        if (!std::isfinite(wc.freqHz)) return reject(RejectReason::NoFrequency);
        hxs.push_back(detail::hannWeighted(x, w));
        wc.lineRatio = std::max(1.0, detail::lineRatioAt(hxs.back(), wc.freqHz, sr));
        const double tw = static_cast<double>(w.count) / sr;
        wc.freqSigmaHz = kFreqSigmaScale / (kPi * tw * std::sqrt(wc.lineRatio));
        f.windows.push_back(wc);
        const double wgt = 1.0 / (wc.freqSigmaHz * wc.freqSigmaHz);
        sw += wgt;
        st += wgt * wc.centerSec;
    }
    f.tcSec = st / sw;
    double sf = 0.0, stt = 0.0, stf = 0.0;
    for (const auto& wc : f.windows) {
        const double wgt = 1.0 / (wc.freqSigmaHz * wc.freqSigmaHz), dt = wc.centerSec - f.tcSec;
        sf += wgt * wc.freqHz;
        stt += wgt * dt * dt;
        stf += wgt * dt * wc.freqHz;
    }
    const double fLocal = sf / sw;
    f.f0 = fLocal;
    f.freqSigmaHz = 1.0 / std::sqrt(sw);
    f.driftRawHzPerSec = stt > 0.0 ? stf / stt : 0.0;
    const double driftSigma = stt > 0.0 ? 1.0 / std::sqrt(stt) : 0.0;
    f.driftHzPerSec = f.driftRawHzPerSec;
    if (std::abs(fLocal - mains) > kMainsTolHz) return reject(RejectReason::OffMains);
    if (std::abs(f.driftRawHzPerSec) > kMaxDriftHzPerSec + kDriftSigmas * driftSigma) return reject(RejectReason::Drift);
    // A vándorlás csak akkor a modell része, ha a bizonytalanságánál nagyobb (különben a zajt illesztenénk)
    f.driftHzPerSec = std::abs(f.driftRawHzPerSec) <= kDriftSigmas * driftSigma
                          ? 0.0
                          : std::clamp(f.driftRawHzPerSec, -kMaxDriftHzPerSec, kMaxDriftHzPerSec);

    // 1b. Összefüggő frekvenciakeresés az összes ablakon, a helyi becslés ±R környezetében. Ha a fázisok csak ezen
    //     kívül egyeznének (a legjobb pont a tartomány szélén van), a brumm nem állandó.
    {
        const double R = std::max(kCoherentSigmas * f.freqSigmaHz, kCoherentMinHz);
        constexpr int kN = 20;
        std::vector<double> p(2 * kN + 1);
        int best = 0;
        for (int j = -kN; j <= kN; ++j) {
            p[static_cast<size_t>(j + kN)] =
                detail::coherentPower(hxs, ws, sr, fLocal + R * j / kN, f.driftHzPerSec, f.tcSec);
            if (p[static_cast<size_t>(j + kN)] > p[static_cast<size_t>(best + kN)]) best = j;
        }
        if (best == -kN || best == kN) return reject(RejectReason::Incoherent);
        const double y0 = std::log(std::max(1e-300, p[static_cast<size_t>(best + kN - 1)]));
        const double y1 = std::log(std::max(1e-300, p[static_cast<size_t>(best + kN)]));
        const double y2 = std::log(std::max(1e-300, p[static_cast<size_t>(best + kN + 1)]));
        const double den = y0 - 2.0 * y1 + y2;
        const double frac = std::abs(den) > 1e-300 ? std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5) : 0.0;
        f.f0 = fLocal + R * (best + frac) / kN;
        if (std::abs(f.f0 - mains) > kMainsTolHz) return reject(RejectReason::OffMains);
    }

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
        if (!all.solve(f.h[k].a, f.h[k].b)) return reject(RejectReason::Weak);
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
    if (!f.h[0].used) return reject(RejectReason::Weak);

    // 3. Kapu az alapharmonikuson: a fázismutató a = Re, −b = Im (y = Re{(a − jb)·e^(jΦ)}). Két ablaknál az
    //    amplitúdó-kapu a becslés bizonytalanságához igazodik (kGateAmpRel2Min..kGateAmpRel): az ablakonkénti
    //    amplitúdó relatív szórása ≈ 1 / √(3·L), a közöshöz mért eltérésé két ablaknál ennek √2 / 2-szerese.
    f.gatePhaseRad = kGatePhaseRad;
    f.gateAmpRel = kGateAmpRel;
    if (ws.size() == 2) {
        double v = 0.0;
        for (const auto& wc : f.windows) v += 1.0 / (3.0 * wc.lineRatio);
        f.gateAmpRel = std::clamp(kAmpSigmas * 0.5 * std::sqrt(v), kGateAmpRel2Min, kGateAmpRel);
    }
    const std::complex<double> pj(f.h[0].a, -f.h[0].b);
    for (size_t wi = 0; wi < ws.size(); ++wi) {
        double a = 0.0, b = 0.0;
        if (!per[wi * kHarmonics].solve(a, b)) return reject(RejectReason::Weak);
        const std::complex<double> pw(a, -b);
        auto& wc = f.windows[wi];
        wc.phaseDevRad = std::abs(std::arg(pw * std::conj(pj)));
        wc.ampDevRel = std::abs(std::abs(pw) - std::abs(pj)) / std::abs(pj);
        f.maxPhaseDevRad = std::max(f.maxPhaseDevRad, wc.phaseDevRad);
        f.maxAmpDevRel = std::max(f.maxAmpDevRel, wc.ampDevRel);
    }
    if (f.maxPhaseDevRad > f.gatePhaseRad) return reject(RejectReason::Phase);
    if (f.maxAmpDevRel > f.gateAmpRel) return reject(RejectReason::Amplitude);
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

/** K23: egy csendes ablak zaja a hálózati brumm nélkül, és külön a brumm (RMS). */
struct NoiseSplit {
    double rms = 0.0;      // brumm nélkül
    double humRms = 0.0;   // a brumm: az alap és a felharmonikusok a környezetük szintje fölött; 0: nincs
    std::vector<double> lineAmp;   // a k. harmonikus (k = 1..) csúcsamplitúdója; 0: nem emelkedik ki; üres: nincs brumm
};

/** Ennyi felharmonikus számít brummnak a zajszintben (50 Hz-nél 1 kHz-ig: a kábelbe szórt brumm éles hullámalakú is lehet). */
constexpr int kNoiseHarmonics = 20;

/**
 * K23: az ablak zaja a hálózati brumm nélkül. Csak a vonalat veszi ki: harmonikusonként legkisebb négyzetes szinusz, ha
 * legalább kDetectMinDb-lel a szomszédos frekvenciák mediánja fölött van, és a környezet szintjét ott is benne hagyja.
 * A szélessávú zaj így nem lesz kisebb. Az ablak saját brummját méri, ezért nem kell, hogy a brumm állandó legyen
 * (a kivonás kapujától független).
 * @param f0 a hálózati alapfrekvencia (Detection::localHz); az ablak legyen legalább 0,15 s
 */
inline NoiseSplit splitNoise(const std::vector<float>& x, const Window& w, double f0, uint32_t sr) {
    NoiseSplit out;
    if (w.count == 0 || w.start + w.count > x.size() || sr == 0) return out;
    const size_t n = w.count;
    double mean = 0.0;
    for (size_t i = 0; i < n; ++i) mean += x[w.start + i];
    mean /= static_cast<double>(n);
    std::vector<double> y(n);
    double total = 0.0;
    for (size_t i = 0; i < n; ++i) { y[i] = x[w.start + i] - mean; total += y[i] * y[i]; }
    total /= static_cast<double>(n);
    out.rms = std::sqrt(total);
    if (f0 <= 0.0 || static_cast<double>(n) < 0.15 * sr) return out;

    struct Line { double a = 0.0, b = 0.0, power = 0.0, floor = 0.0; };
    // Az y legjobban illeszkedő szinusza f-en; a teljesítménye (a² + b²) / 2
    auto fitLine = [&](double f) {
        const double st = 2.0 * kPi * f / sr;
        const std::complex<double> r = std::polar(1.0, st);
        std::complex<double> z(1.0, 0.0);
        detail::Sums s;
        for (size_t i = 0; i < n; ++i) {
            s.cc += z.real() * z.real(); s.cs += z.real() * z.imag(); s.ss += z.imag() * z.imag();
            s.xc += y[i] * z.real(); s.xs += y[i] * z.imag();
            z *= r;
        }
        Line l;
        if (s.solve(l.a, l.b)) l.power = 0.5 * (l.a * l.a + l.b * l.b);
        return l;
    };
    auto add = [&](double f, const Line& l, double sign) {
        const std::complex<double> r = std::polar(1.0, 2.0 * kPi * f / sr);
        std::complex<double> z(1.0, 0.0);
        for (size_t i = 0; i < n; ++i) { y[i] += sign * (l.a * z.real() + l.b * z.imag()); z *= r; }
    };
    const double minRatio = std::pow(10.0, kDetectMinDb / 10.0);
    std::vector<Line> lines(kNoiseHarmonics + 1);
    for (int pass = 0; pass < 3; ++pass) {   // a szomszédos vonalak áthallása miatt többször
        for (int k = 1; k <= kNoiseHarmonics; ++k) {
            const double f = k * f0;
            if (f > 0.45 * sr) break;
            Line& cur = lines[static_cast<size_t>(k)];
            if (cur.power > 0.0) add(f, cur, 1.0);
            std::vector<double> nb;
            for (double df : { 10.0, 15.0, 20.0, 25.0 }) { nb.push_back(fitLine(f - df).power); nb.push_back(fitLine(f + df).power); }
            std::nth_element(nb.begin(), nb.begin() + 4, nb.end());
            Line l = fitLine(f);
            l.floor = nb[4];
            cur = l.power >= minRatio * std::max(1e-300, l.floor) ? l : Line{};
            if (cur.power > 0.0) add(f, cur, -1.0);
        }
    }
    double rest = 0.0, hum = 0.0;
    for (double v : y) rest += v * v;
    rest /= static_cast<double>(n);
    for (const auto& l : lines) { rest += l.floor; hum += l.power - l.floor; }
    if (hum <= 0.0) return out;
    for (int k = 1; k <= kNoiseHarmonics; ++k) out.lineAmp.push_back(std::sqrt(2.0 * lines[static_cast<size_t>(k)].power));
    out.rms = std::sqrt(std::min(rest, total));
    out.humRms = std::sqrt(hum);
    return out;
}

/**
 * A vonalak amplitúdója a mérőjel előtti és utáni csendből: harmonikusonként a nagyobbik (a brumm szintje ugorhat), de
 * csak ha mindkét ablakban ott van. Ami csak az egyikben szól, az nem folyamatos brumm: például egy hosszan zengő
 * szobamódus lecsengése a bemelegítő zaj után, és azt épp javítani kell.
 */
inline std::vector<double> steadyLines(const std::vector<float>& x, const Window& a, const Window& b, double f0, uint32_t sr) {
    std::vector<double> la = splitNoise(x, a, f0, sr).lineAmp;
    const std::vector<double> lb = splitNoise(x, b, f0, sr).lineAmp;
    if (la.empty() || lb.empty()) return {};
    for (size_t k = 0; k < la.size(); ++k) la[k] = la[k] > 0.0 && lb[k] > 0.0 ? std::max(la[k], lb[k]) : 0.0;
    return la;
}

/** A brumm hatássávjához mért simítás: a javaslat vágáskorlátja és a finomító kör is 1/6 oktávos görbéből dolgozik. */
constexpr int kBandSmoothing = 6;

/**
 * A brumm hatássávjai: a mért görbének azok a részei a brummvonalak körül, amelyeket a brumm kOfferDb-nél jobban
 * módosíthat. Üres: a brumm nem módosítja érdemben a görbét.
 *
 * A sáv szélessége a mérésből jön. A felvételhez a mért amplitúdójú vonalakat hozzáadva, ugyanazon a dekonvolúciós úton a
 * két impulzusválasz különbsége a „csak brumm” görbe (a dekonvolúció lineáris). Ahol ez r-szerese a mért görbének, ott a
 * brumm a görbét fázistól függően legfeljebb 20·lg(1 + r) dB-lel módosítja. A brumm fázisa és állandósága ezért nem
 * számít: az az eset is becsülhető, amelyben a kivonás kapuja elveti a modellt. Minél erősebb a brumm a mérőjelhez
 * képest, annál szélesebb a sáv; az alapszélességet a 0,4 s-os elemző ablak és a simítás adja.
 * @param lineAmp a harmonikusok csúcsamplitúdója (NoiseSplit::lineAmp)
 * @param f0 az alapfrekvencia (Detection::localHz)
 */
inline std::vector<GuardBand> affectedBands(const std::vector<float>& seg, const std::vector<double>& lineAmp, double f0,
                                            int mainsHz, uint32_t sr, const EffectParams& p) {
    std::vector<GuardBand> out;
    if (seg.empty() || sr == 0 || f0 <= 0.0 || std::none_of(lineAmp.begin(), lineAmp.end(), [](double a) { return a > 0.0; })) return out;
    const auto dry = detail::removeDc(seg);
    const float amp = static_cast<float>(std::pow(10.0, std::clamp(p.levelDb, -60.0f, -6.0f) / 20.0));
    const auto inv = generateInverseFilter(p.startFreq, p.endFreq, p.durationSec, sr, amp);
    const double preMs = deconvPreMs(p.durationSec, p.startFreq, p.endFreq, 5.0);
    const FarinaResult ra = farinaDeconvolve(dry, inv, sr, preMs, 300.0);
    if (!ra.ok) return out;
    // Kicsinyítve adjuk hozzá, hogy a fő csúcs ne mozduljon el; ha mégis (két egyforma szomszéd minta), a másik előjellel nem
    std::vector<float> humIr;
    for (const double scale : { 0.01, -0.01 }) {
        std::vector<float> wet = dry;
        for (size_t k = 0; k < lineAmp.size(); ++k) {
            if (!(lineAmp[k] > 0.0)) continue;
            const std::complex<double> r = std::polar(1.0, 2.0 * kPi * f0 * static_cast<double>(k + 1) / sr);
            std::complex<double> z(scale * lineAmp[k], 0.0);
            for (float& v : wet) { v = static_cast<float>(static_cast<double>(v) + z.real()); z *= r; }
        }
        FarinaResult rb = farinaDeconvolve(wet, inv, sr, preMs, 300.0);
        if (!rb.ok || rb.ir.size() != ra.ir.size() || rb.peakInIr != ra.peakInIr || std::abs(ra.arrivalSamples - rb.arrivalSamples) >= 0.5)
            continue;
        humIr = std::move(rb.ir);
        for (size_t i = 0; i < humIr.size(); ++i) humIr[i] = static_cast<float>((static_cast<double>(humIr[i]) - ra.ir[i]) / scale);
        break;
    }
    if (humIr.empty()) return out;
    const auto all = smoothSpectrum(calculateFrequencyResponse(ra.ir, sr, 240), kBandSmoothing);
    const auto hum = smoothSpectrum(calculateFrequencyResponse(humIr, sr, 240), kBandSmoothing);
    const size_t n = std::min(all.size(), hum.size());
    if (n < 2) return out;
    auto boundDb = [&](size_t i) { return 20.0 * std::log10(1.0 + std::pow(10.0, (static_cast<double>(hum[i].magDb) - all[i].magDb) / 20.0)); };
    for (size_t k = 0; k < lineAmp.size(); ++k) {
        const double f = f0 * static_cast<double>(k + 1);
        if (!(lineAmp[k] > 0.0) || f < all.front().freq || f > all[n - 1].freq) continue;
        size_t c = 0;
        for (size_t i = 1; i < n; ++i)
            if (std::abs(std::log2(all[i].freq / f)) < std::abs(std::log2(all[c].freq / f))) c = i;
        for (const size_t i : { c > 0 ? c - 1 : c, std::min(c + 1, n - 1) })
            if (boundDb(i) > boundDb(c)) c = i;
        if (boundDb(c) < kOfferDb) continue;
        size_t lo = c, hi = c;
        while (lo > 0 && boundDb(lo - 1) >= kOfferDb) --lo;
        while (hi + 1 < n && boundDb(hi + 1) >= kOfferDb) ++hi;
        // A sáv széle az utolsó érintett és az első nem érintett rácspont között
        GuardBand b;
        b.loHz = lo > 0 ? std::sqrt(all[lo].freq * all[lo - 1].freq) : all[lo].freq;
        b.hiHz = hi + 1 < n ? std::sqrt(all[hi].freq * all[hi + 1].freq) : all[hi].freq;
        b.lineHz = static_cast<float>(mainsHz * static_cast<int>(k + 1));
        out.push_back(b);
    }
    return out;
}

}  // namespace aqulify::room::hum
