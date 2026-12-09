#pragma once
/**
 * @file phase_analysis.hpp
 * @brief R3a: fázis, csoportkésleltetés, minimál- és többletfázis, frekvenciafüggő ablakozás (FDW) és minimálfázisú
 *        IR a megtartott, mért impulzusválaszból. Háttérszálon hívandó; a valós idejű szálhoz nem nyúl.
 *
 * Források:
 *  - Oppenheim, A. V. & Schafer, R. W.: Discrete-Time Signal Processing, 3. kiad. (2010):
 *     - a DTFT deriválási tulajdonsága, FT{n·x[n]} = j·dX/dω; ebből a csoportkésleltetés fáziskibontás nélkül:
 *       τ(ω) = −dφ/dω = Re{ FT{n·x[n]} / FT{x[n]} };
 *     - minimálfázisú rendszerek, valós kepsztrum, homomorf minimálfázisú rekonstrukció: c = IDFT(ln|X|), a kepsztrum
 *       „összehajtása” (c_min[0] = c[0], c_min[n] = 2·c[n] ha 0 < n < N/2, c_min[N/2] = c[N/2], egyébként 0), és
 *       H_min = exp(DFT(c_min)). Ebből a minimálfázis Im DFT(c_min) (eleve kibontva), a csoportkésleltetése
 *       Re DFT(n·c_min).
 *  - Preis, D. (1982): Phase distortion and phase equalization in audio signal processing – a tutorial review,
 *    JAES 30(11): a fázis felbontása minimálfázisú és mindentáteresztő (többlet-) részre; a többletfázis és a
 *    többlet-csoportkésleltetés a mért és a minimálfázisú érték különbsége.
 *  - Karjalainen, M. & Paatero, T. (2001): Frequency-dependent signal windowing, IEEE WASPAA: az időablak hossza a
 *    frekvenciával fordítottan arányos. Itt az ablak a referencia (a fő csúcs) után frekvenciánként N ciklus hosszú,
 *    és minden rácsponton közvetlenül (DTFT-vel) számolódik.
 *
 * Időreferencia: a fázis és a csoportkésleltetés a fő csúcshoz (a megtartott IR `peak` helyéhez) képest értendő, mint
 * az R0 komplex válaszánál (complex_response.hpp). A tiszta késés ezért levonódik; a referenciától független
 * függvények (pl. computeGroupDelayAt) ref = 0 mellett a teljes késést adják.
 * A mikrofon-kalibráció csak az amplitúdóra hat; a minimálfázis a kalibrálatlan amplitúdóból készül, így a mért és a
 * minimálfázis ugyanazt a mikrofont tartalmazza, és a különbségük (a többletfázis) ettől független.
 */

#include "deconv.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <vector>

namespace aqulify::room {

/** A kepsztrumhoz: |X| alsó korlátja a legnagyobb érték −120 dB-jén (a log ne legyen −∞). */
constexpr double kPhaseFloorRel = 1e-6;
/** Ahol egy rácspont átlagos teljesítménye a legnagyobbénál 140 dB-lel kisebb, ott nincs fázis- és késésérték. */
constexpr double kPhaseNullRel = 1e-14;
/** A legkisebb FFT-méret (a rövid, ablakolt IR is sűrű frekvenciarácsot kap, és kisebb a kepsztrum átlapolása). */
constexpr size_t kPhaseMinFft = 65536;
/** Ablakolásnál ennyi marad meg a referencia előtt (Hann-felfutással), ms. */
constexpr double kPhasePreMs = 1.0;
/**
 * A mérőjel (sweep) adatai: a MeasureConfig alapja (startFreq 10 Hz, endFreq 20 kHz; a híd ezeket nem változtatja) és
 * a generateLogSweep ki-/beúsztatása (fadeMs 20 ms, a mérőjelen és az inverz szűrőn is).
 */
constexpr double kSweepStartHz = 10.0;
constexpr double kSweepEndHz = 20000.0;
constexpr double kSweepFadeMs = 20.0;
/**
 * A kiértékelt sáv alsó széle: a sweep szándékosan egy oktávval alatta indul (MeasureConfig.startFreq), mert a gyors
 * mély sweepszakasz (1 s-nál ~90 ms/oktáv, miközben 10 Hz-en egy periódus 100 ms) alatt a dekonvolvált amplitúdó még
 * a mérési láncé, nem a rendszeré.
 */
constexpr double kSweepEvalLoHz = 20.0;

/**
 * A mért amplitúdó érvényes sávja. Rajta kívül a dekonvolvált IR amplitúdója nem a rendszeré, hanem a gerjesztésé:
 * a ki-/beúsztatás alatt bejárt frekvenciákon a szint leesik, a sweep végén túl a −120 dB-es padlóig. A minimálfázis a
 * teljes amplitúdóból számolódik (Hilbert-kapcsolat), ezért ez a szakadék a sávon belül is nagy, nem létező fáziskésést
 * adna (élő digitális hurokban 15 kHz-en ~130°, a többletfázisban ugyanennyi ál-érték). Ezért a kepsztrum előtt a
 * log-amplitúdó a sávon kívül a sávszél szintjén marad (a sávszél előtti 1/12 oktáv átlaga).
 */
struct PhaseBand {
    double lo = 0.0;   // 0, 0: nincs sávszél-tartás (a teljes amplitúdó számít; szintetikus, nem mért IR-hez)
    double hi = 0.0;
};

/**
 * A sweep hosszából (s) az érvényes sáv: a log sweep a t időpontban f1·(f2/f1)^(t/T)-nél jár, így az utolsó (és az
 * első) fadeMs alatt bejárt frekvenciák kimaradnak, és alul legalább kSweepEvalLoHz. Pl. 3 s: 20 Hz – 19,0 kHz; 1 s:
 * 20 Hz – 17,2 kHz; 0,5 s: 20 Hz – 14,8 kHz. Ismeretlen hossznál (≤ 0) 20 Hz – 20 kHz.
 */
inline PhaseBand sweepValidBand(double sweepSec) {
    PhaseBand b{ kSweepEvalLoHz, kSweepEndHz };
    const double fade = kSweepFadeMs * 1e-3;
    if (!std::isfinite(sweepSec) || !(sweepSec > 4.0 * fade)) return b;
    const double r = std::log(kSweepEndHz / kSweepStartHz);
    b.lo = (std::max)(kSweepEvalLoHz, kSweepStartHz * std::exp(fade / sweepSec * r));
    b.hi = kSweepEndHz * std::exp(-fade / sweepSec * r);
    return b;
}

/** Az FFT mérete: a hossz feletti kettőhatvány kétszerese (a kepsztrum átlapolása ellen), legalább kPhaseMinFft. */
inline size_t phaseFftSize(size_t len) {
    size_t n = 1;
    while (n < len) n <<= 1;
    return (std::max)(kPhaseMinFft, n * 2);
}

namespace phase_detail {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

inline double wrapRad(double a) {
    return a - 2.0 * M_PI * std::floor((a + M_PI) / (2.0 * M_PI));
}

/** Kibontás a log-frekvenciás rácson: a szomszédos (érvényes) pontok közti ugrás ±180°-on belülre kerül (R0 módja). */
inline std::vector<float> unwrapGridDeg(const std::vector<float>& w) {
    std::vector<float> out(w.size(), std::numeric_limits<float>::quiet_NaN());
    double offset = 0.0, prev = kNaN;
    for (size_t i = 0; i < w.size(); ++i) {
        const double v = w[i];
        if (!std::isfinite(v)) continue;
        if (std::isfinite(prev)) {
            const double d = v - prev;
            if (d > 180.0) offset -= 360.0 * std::ceil((d - 180.0) / 360.0);
            else if (d < -180.0) offset += 360.0 * std::ceil((-d - 180.0) / 360.0);
        }
        prev = v;
        out[i] = static_cast<float>(v + offset);
    }
    return out;
}

/** Log-frekvenciás rács (fMin-től ppo ponttal oktávonként fMax-ig, a Nyquist alatt). */
inline std::vector<double> logGrid(double fMin, double fMax, int ppo, uint32_t sr) {
    std::vector<double> f;
    if (ppo <= 0 || fMin <= 0.0 || sr == 0) return f;
    fMax = (std::min)(fMax, 0.5 * sr * 0.999);
    if (fMax <= fMin) return f;
    const int count = static_cast<int>(std::floor(std::log2(fMax / fMin) * ppo)) + 1;
    f.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) f.push_back(fMin * std::pow(2.0, static_cast<double>(i) / ppo));
    return f;
}

/** Amplitúdó (dB) mikrofon-kalibrációval, a 300 Hz – 3 kHz átlagához igazítva (0 dB), mint a mérés többi görbéje. */
inline std::vector<float> normalizedMag(const std::vector<double>& freq, const std::vector<double>& powDb,
                                       const std::vector<FreqPoint>& micCal) {
    std::vector<FreqPoint> mag;
    mag.reserve(freq.size());
    for (size_t i = 0; i < freq.size(); ++i)
        mag.push_back({ static_cast<float>(freq[i]), static_cast<float>(powDb[i]), 0.0f });
    applyMicCalibration(mag, micCal);
    double ref = 0.0;
    int refN = 0;
    for (const auto& p : mag)
        if (p.freq >= 300.0f && p.freq <= 3000.0f && std::isfinite(p.magDb)) { ref += p.magDb; ++refN; }
    ref = refN > 0 ? ref / refN : 0.0;
    std::vector<float> out;
    out.reserve(mag.size());
    for (const auto& p : mag) out.push_back(static_cast<float>(p.magDb - ref));
    return out;
}
}  // namespace phase_detail

/** A minimálfázisú spektrum a valós kepsztrumból (Oppenheim & Schafer). Üres, ha a bemenet csupa nulla. */
struct MinPhaseSpectrum {
    std::vector<std::complex<double>> H;   // exp(DFT(c_min)): |H| = max(|X|, padló), arg H a minimálfázis
    std::vector<double> phase;             // Im DFT(c_min): a minimálfázis radiánban, kibontva (k = 0..N−1)
    std::vector<double> gdSamples;         // Re DFT(n·c_min): a minimálfázis csoportkésleltetése mintában
};

/**
 * @param X       egy valós jel DFT-je (N kettőhatvány)
 * @param sr      mintavételi frekvencia; ha 0, nincs sávszél-tartás (a teljes amplitúdó számít)
 * @param bandLo  a mérőjel sávjának alsó széle, Hz (alatta a log-amplitúdó a sávszél szintjén marad)
 * @param bandHi  a mérőjel sávjának felső széle, Hz (fölötte a log-amplitúdó a sávszél szintjén marad)
 */
inline MinPhaseSpectrum minimumPhaseSpectrum(const std::vector<std::complex<double>>& X, uint32_t sr = 0,
                                             double bandLo = 0.0, double bandHi = 0.0) {
    MinPhaseSpectrum mp;
    const size_t n = X.size();
    if (n < 4 || (n & (n - 1)) != 0) return mp;
    double peakMag = 0.0;
    for (const auto& v : X) peakMag = (std::max)(peakMag, std::abs(v));
    if (!(peakMag > 0.0) || !std::isfinite(peakMag)) return mp;
    const double floorMag = peakMag * kPhaseFloorRel;
    const size_t half = n / 2;
    std::vector<double> logMag(half + 1);
    for (size_t k = 0; k <= half; ++k) logMag[k] = std::log((std::max)(std::abs(X[k]), floorMag));
    if (sr > 0 && bandLo > 0.0 && bandHi > bandLo) {
        const double binHz = static_cast<double>(sr) / static_cast<double>(n);
        const size_t kLo = (std::min)(half - 1, (std::max)(static_cast<size_t>(1), static_cast<size_t>(std::ceil(bandLo / binHz))));
        const size_t kHi = (std::min)(half - 1, (std::max)(kLo, static_cast<size_t>(std::floor(bandHi / binHz))));
        const double r12 = std::pow(2.0, 1.0 / 12.0);
        const size_t kLoEnd = (std::min)(kHi, (std::max)(kLo, static_cast<size_t>(std::floor(kLo * r12))));
        const size_t kHiBeg = (std::max)(kLo, (std::min)(kHi, static_cast<size_t>(std::ceil(kHi / r12))));
        double holdLo = 0.0, holdHi = 0.0;
        for (size_t k = kLo; k <= kLoEnd; ++k) holdLo += logMag[k];
        for (size_t k = kHiBeg; k <= kHi; ++k) holdHi += logMag[k];
        holdLo /= static_cast<double>(kLoEnd - kLo + 1);
        holdHi /= static_cast<double>(kHi - kHiBeg + 1);
        for (size_t k = 0; k < kLo; ++k) logMag[k] = holdLo;
        for (size_t k = kHi + 1; k <= half; ++k) logMag[k] = holdHi;
    }
    std::vector<std::complex<double>> c(n);
    for (size_t k = 0; k <= half; ++k) c[k] = logMag[k];
    for (size_t k = 1; k < half; ++k) c[n - k] = logMag[k];   // valós jel: |X| páros
    fftRadix2(c, true);   // valós kepsztrum (a képzetes rész kerekítési hiba)
    std::vector<std::complex<double>> cf(n), cn(n);
    cf[0] = c[0].real();
    cf[half] = c[half].real();
    for (size_t i = 1; i < half; ++i) cf[i] = 2.0 * c[i].real();
    for (size_t i = 0; i <= half; ++i) cn[i] = static_cast<double>(i) * cf[i].real();
    fftRadix2(cf, false);
    fftRadix2(cn, false);
    mp.H.resize(n);
    mp.phase.resize(n);
    mp.gdSamples.resize(n);
    for (size_t k = 0; k < n; ++k) {
        mp.H[k] = std::exp(cf[k]);
        mp.phase[k] = cf[k].imag();
        mp.gdSamples[k] = cn[k].real();
    }
    return mp;
}

/**
 * Minimálfázisú IR ugyanazzal az amplitúdóval (a −120 dB-es padló felett), az eredetivel azonos hosszon.
 * Mért IR-nél (sr > 0, band = sweepValidBand): az érvényes sávon kívül az amplitúdó a sávszél szintje, így az IR
 * fázisa ugyanaz, mint az elemzés minimálfázis-görbéje; band nélkül a teljes amplitúdó marad.
 * A minimálfázisú IR energiája az elején sűrűsödik; a levágott vég a kettőzött FFT-méret miatt elhanyagolható
 * (a teszt az amplitúdót a sávban ±0,1 dB-re ellenőrzi). Üres, ha a bemenet üres vagy csupa nulla.
 */
inline std::vector<float> minimumPhaseIr(const std::vector<float>& ir, uint32_t sr = 0, PhaseBand band = {}) {
    if (ir.empty()) return {};
    const size_t n = phaseFftSize(ir.size());
    std::vector<std::complex<double>> X(n);
    for (size_t i = 0; i < ir.size(); ++i) X[i] = ir[i];
    fftRadix2(X, false);
    MinPhaseSpectrum mp = minimumPhaseSpectrum(X, sr, band.lo, band.hi);
    if (mp.H.empty()) return {};
    fftRadix2(mp.H, true);
    std::vector<float> out(ir.size());
    for (size_t i = 0; i < ir.size(); ++i) {
        const double v = mp.H[i].real();
        if (!std::isfinite(v)) return {};
        out[i] = static_cast<float>(v);
    }
    return out;
}

/**
 * Egyetlen frekvencián a csoportkésleltetés mintában, az IR elejétől (ref = 0) mérve: Re{FT{n·x}/FT{x}}.
 * (Ellenőrzéshez és a tesztekhez; a rácsos számolás ugyanezt a képletet használja binenként.)
 */
inline double computeGroupDelayAt(const std::vector<float>& x, double f, uint32_t sr) {
    if (x.empty() || sr == 0) return phase_detail::kNaN;
    const double w = 2.0 * M_PI * f / sr;
    std::complex<double> X(0.0, 0.0), Xn(0.0, 0.0);
    for (size_t i = 0; i < x.size(); ++i) {
        const std::complex<double> e = std::polar(1.0, -w * static_cast<double>(i));
        X += static_cast<double>(x[i]) * e;
        Xn += static_cast<double>(i) * static_cast<double>(x[i]) * e;
    }
    const double p = std::norm(X);
    return p > 0.0 ? std::real(Xn * std::conj(X)) / p : phase_detail::kNaN;
}

/** Az R3a fázis-elemzés eredménye a log-frekvenciás rácson. Érvénytelen pontnál NaN (a JSON-ban null). */
struct PhaseAnalysis {
    bool ok = false;
    double windowMs = 0.0;                   // a használt ablak (0: teljes IR)
    std::vector<float> freq;
    std::vector<float> magDb;                // mikrofon-kalibrációval, 300 Hz – 3 kHz = 0 dB
    std::vector<float> phaseDeg;             // mért, burkolt (−180..180), a referenciához képest
    std::vector<float> phaseUnwrappedDeg;    // mért, kibontott
    std::vector<float> gdMs;                 // mért csoportkésleltetés a referenciához képest
    std::vector<float> minPhaseDeg;          // minimálfázis (kibontott)
    std::vector<float> minGdMs;              // a minimálfázis csoportkésleltetése
    std::vector<float> excessPhaseDeg;       // többletfázis (kibontott) = mért − minimál
    std::vector<float> excessGdMs;           // többlet-csoportkésleltetés = mért − minimál
};

/**
 * Fázis, csoportkésleltetés, minimál- és többletfázis a megtartott IR-ből.
 * @param peakPos   a fő csúcs helye (tört minta) – ez az időreferencia
 * @param windowMs  0: a teljes IR; különben a referencia előtt kPhasePreMs Hann-felfutás, utána windowMs hosszú
 *                  ablak, amelynek utolsó negyede Hann-lecsengés (a késői visszaverődések és a zaj kiesik)
 * A rácspont értéke a ±1/(2·ppo) oktávos sávba eső binekből: az amplitúdó az átlagos energia, a fázis a komplex
 * összeg szöge (mint az R0-nál), a csoportkésleltetés az energiával súlyozott binenkénti érték.
 * @param band      a mért amplitúdó érvényes sávja a minimálfázishoz (sweepValidBand); rajta kívül sávszél-tartás
 */
inline PhaseAnalysis computePhaseAnalysis(const std::vector<float>& ir, double peakPos, uint32_t sr,
                                          double windowMs = 0.0, const std::vector<FreqPoint>& micCal = {},
                                          double fMin = 10.0, double fMax = 20000.0, int ppo = 48,
                                          PhaseBand band = {}) {
    using phase_detail::kNaN;
    PhaseAnalysis r;
    if (ir.size() < 2 || sr == 0 || !std::isfinite(peakPos) || peakPos < 0.0 ||
        peakPos >= static_cast<double>(ir.size()) || !std::isfinite(windowMs) || windowMs < 0.0)
        return r;
    const std::vector<double> grid = phase_detail::logGrid(fMin, fMax, ppo, sr);
    if (grid.empty()) return r;

    // 1. Ablak és vágás (a referencia a vágott szeletben ref)
    std::vector<double> x;
    double ref = peakPos;
    if (windowMs > 0.0) {
        const double pre = kPhasePreMs * 1e-3 * sr;
        const double win = windowMs * 1e-3 * sr;
        const double flat = 0.75 * win;
        const double a = peakPos - pre;
        const size_t s0 = a > 0.0 ? static_cast<size_t>(std::floor(a)) : 0;
        const size_t e0 = (std::min)(ir.size(), static_cast<size_t>(std::ceil(peakPos + win)) + 1);
        if (e0 <= s0 + 1) return r;
        x.resize(e0 - s0);
        for (size_t i = 0; i < x.size(); ++i) {
            const double t = static_cast<double>(s0 + i) - peakPos;
            double g = 0.0;
            if (t < -pre) g = 0.0;
            else if (t < 0.0) g = 0.5 * (1.0 - std::cos(M_PI * (t + pre) / pre));
            else if (t <= flat) g = 1.0;
            else if (t < win) g = 0.5 * (1.0 + std::cos(M_PI * (t - flat) / (win - flat)));
            x[i] = g * static_cast<double>(ir[s0 + i]);
        }
        ref = peakPos - static_cast<double>(s0);
        r.windowMs = windowMs;
    } else {
        x.assign(ir.begin(), ir.end());
    }

    // 2. Spektrumok: X = DFT(x), Xn = DFT(n·x), minimálfázis a kepsztrumból
    const size_t n = phaseFftSize(x.size());
    std::vector<std::complex<double>> X(n), Xn(n);
    for (size_t i = 0; i < x.size(); ++i) {
        X[i] = x[i];
        Xn[i] = static_cast<double>(i) * x[i];
    }
    fftRadix2(X, false);
    fftRadix2(Xn, false);
    const MinPhaseSpectrum mp = minimumPhaseSpectrum(X, sr, band.lo, band.hi);
    if (mp.H.empty()) return r;

    const size_t halfN = n / 2;
    double maxPow = 0.0;
    for (size_t k = 0; k <= halfN; ++k) maxPow = (std::max)(maxPow, std::norm(X[k]));
    const double binHz = static_cast<double>(sr) / static_cast<double>(n);
    const double bandHalf = std::pow(2.0, 0.5 / ppo);

    const size_t cnt = grid.size();
    std::vector<double> powDb(cnt);
    std::vector<float> phW(cnt), exW(cnt);
    r.freq.reserve(cnt);
    r.gdMs.resize(cnt);
    r.minPhaseDeg.resize(cnt);
    r.minGdMs.resize(cnt);
    r.excessGdMs.resize(cnt);
    const double toMs = 1000.0 / sr;
    const double toDeg = 180.0 / M_PI;
    for (size_t i = 0; i < cnt; ++i) {
        const double f = grid[i];
        size_t k0 = static_cast<size_t>(std::ceil(f / bandHalf / binHz));
        size_t k1 = static_cast<size_t>(std::floor(f * bandHalf / binHz));
        if (k1 >= halfN) k1 = halfN - 1;
        size_t kc = (std::min)(halfN - 1, static_cast<size_t>(std::llround(f / binHz)));
        if (k0 > k1) k0 = k1 = kc;
        double pw = 0.0, gdNum = 0.0, minGdNum = 0.0;
        std::complex<double> sumMeas(0.0, 0.0), sumMin(0.0, 0.0), sumEx(0.0, 0.0);
        for (size_t k = k0; k <= k1; ++k) {
            const std::complex<double> v = X[k];
            const double p = std::norm(v);
            // a referencia (fő csúcs) késésének levonása: e^{+j·2π·k·ref/N}
            const std::complex<double> vr = v * std::polar(1.0, 2.0 * M_PI * static_cast<double>(k) * ref / n);
            pw += p;
            gdNum += std::real(Xn[k] * std::conj(v));
            minGdNum += p * mp.gdSamples[k];
            sumMeas += vr;
            sumMin += mp.H[k];
            sumEx += vr * std::conj(mp.H[k]);
        }
        const double avgPow = pw / static_cast<double>(k1 - k0 + 1);
        r.freq.push_back(static_cast<float>(f));
        powDb[i] = 10.0 * std::log10((std::max)(avgPow, 1e-30));
        if (!(avgPow > maxPow * kPhaseNullRel)) {
            phW[i] = exW[i] = std::numeric_limits<float>::quiet_NaN();
            r.gdMs[i] = r.minPhaseDeg[i] = r.minGdMs[i] = r.excessGdMs[i] = std::numeric_limits<float>::quiet_NaN();
            continue;
        }
        const double gd = gdNum / pw - ref;
        const double minGd = minGdNum / pw;
        const double phiC = mp.phase[kc];
        phW[i] = static_cast<float>(std::arg(sumMeas) * toDeg);
        exW[i] = static_cast<float>(std::arg(sumEx) * toDeg);
        r.gdMs[i] = static_cast<float>(gd * toMs);
        r.minGdMs[i] = static_cast<float>(minGd * toMs);
        r.excessGdMs[i] = static_cast<float>((gd - minGd) * toMs);
        r.minPhaseDeg[i] = static_cast<float>((phiC + phase_detail::wrapRad(std::arg(sumMin) - phiC)) * toDeg);
    }
    r.magDb = phase_detail::normalizedMag(grid, powDb, micCal);
    r.phaseDeg = phW;
    r.phaseUnwrappedDeg = phase_detail::unwrapGridDeg(phW);
    r.excessPhaseDeg = phase_detail::unwrapGridDeg(exW);
    r.ok = true;
    return r;
}

/** Az FDW-ablak súlya a referenciától mért t időpontban (mintában): a két oldal Hann-félablak, left/right hosszal. */
inline double fdwWeight(double t, double left, double right) {
    if (t >= 0.0) return (right <= 0.0 || t >= right) ? 0.0 : 0.5 * (1.0 + std::cos(M_PI * t / right));
    if (left <= 0.0 || t <= -left) return 0.0;
    return 0.5 * (1.0 + std::cos(M_PI * t / left));
}

/** Frekvenciafüggő ablakozás (FDW) eredménye. */
struct FdwResult {
    bool ok = false;
    double cycles = 0.0;
    std::vector<float> freq;
    std::vector<float> magDb;                // mikrofon-kalibrációval, 300 Hz – 3 kHz = 0 dB
    std::vector<float> phaseDeg;             // burkolt, a referenciához képest
    std::vector<float> phaseUnwrappedDeg;
    std::vector<float> winMs;                // az ablak hossza a referencia után (cycles / f, a rendelkezésre álló IR-ig)
};

/**
 * FDW (Karjalainen & Paatero 2001 elve): minden rácsponton a referencia után cycles/f hosszú (Hann-félablakos)
 * ablak, előtte ugyanilyen hosszú felfutás, amennyi a referencia előtt rendelkezésre áll. A rácspont értéke az
 * ablakolt IR DTFT-je azon a frekvencián, a referenciához igazított fázissal. Ha az ablak túlnyúlna az IR végén, a
 * vége az IR vége (a winMs ezt a tényleges hosszt mutatja).
 */
inline FdwResult computeFdw(const std::vector<float>& ir, double peakPos, uint32_t sr, double cycles,
                            const std::vector<FreqPoint>& micCal = {}, double fMin = 10.0, double fMax = 20000.0,
                            int ppo = 48) {
    FdwResult r;
    if (ir.size() < 2 || sr == 0 || !std::isfinite(peakPos) || peakPos < 0.0 ||
        peakPos >= static_cast<double>(ir.size()) || !std::isfinite(cycles) || cycles <= 0.0)
        return r;
    const std::vector<double> grid = phase_detail::logGrid(fMin, fMax, ppo, sr);
    if (grid.empty()) return r;
    const double avail = static_cast<double>(ir.size() - 1) - peakPos;
    if (avail <= 0.0) return r;
    const size_t cnt = grid.size();
    std::vector<double> powDb(cnt);
    std::vector<float> phW(cnt);
    r.freq.reserve(cnt);
    r.winMs.reserve(cnt);
    for (size_t i = 0; i < cnt; ++i) {
        const double f = grid[i];
        const double right = (std::min)(cycles * sr / f, avail);
        const double left = (std::min)(right, peakPos);
        const size_t n0 = static_cast<size_t>(std::ceil(peakPos - left));
        const size_t n1 = (std::min)(ir.size() - 1, static_cast<size_t>(std::floor(peakPos + right)));
        const double w = 2.0 * M_PI * f / sr;
        const std::complex<double> step = std::polar(1.0, -w);
        std::complex<double> e = std::polar(1.0, -w * (static_cast<double>(n0) - peakPos));
        std::complex<double> sum(0.0, 0.0);
        for (size_t nIdx = n0, c = 0; nIdx <= n1; ++nIdx, ++c) {
            if (c == 4096) {   // a forgató kerekítési hibájának korlátozása
                e = std::polar(1.0, -w * (static_cast<double>(nIdx) - peakPos));
                c = 0;
            }
            const double g = fdwWeight(static_cast<double>(nIdx) - peakPos, left, right);
            if (g > 0.0) sum += (g * static_cast<double>(ir[nIdx])) * e;
            e *= step;
        }
        const double p = std::norm(sum);
        r.freq.push_back(static_cast<float>(f));
        r.winMs.push_back(static_cast<float>(right * 1000.0 / sr));
        powDb[i] = 10.0 * std::log10((std::max)(p, 1e-30));
        phW[i] = p > 0.0 ? static_cast<float>(std::arg(sum) * 180.0 / M_PI) : std::numeric_limits<float>::quiet_NaN();
    }
    r.magDb = phase_detail::normalizedMag(grid, powDb, micCal);
    r.phaseDeg = phW;
    r.phaseUnwrappedDeg = phase_detail::unwrapGridDeg(phW);
    r.cycles = cycles;
    r.ok = true;
    return r;
}

}  // namespace aqulify::room
