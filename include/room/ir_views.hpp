#pragma once
/**
 * @file ir_views.hpp
 * @brief Időtartománybeli nézetek a mért (hosszú) impulzusválaszból (R1): ETC, lépésválasz, kumulatív spektrális
 *        lecsengés (CSD, vízesés).
 *
 * Források:
 *  - Heyser, R. C. (1971): az energia–idő görbe (ETC) az analitikus jel burkolója, 10·lg(h² + H{h}²); a
 *    Hilbert-transzformált FFT-vel (a negatív frekvenciák nullázása, a pozitívak kétszerezése).
 *  - Berman, J. M. & Fincham, L. R. (1977): The Application of Digital Techniques to the Measurement of
 *    Loudspeakers, JAES 25 – a kumulatív spektrális lecsengés: csúszó kezdőpontú ablakkal vett spektrumok sora.
 *
 * Saját döntések: a CSD itt állandó hosszú ablakkal csúszik (szobához: a mély felbontása szeletenként azonos),
 * az ablak bal széle rövid emelt koszinuszos felfutás (a szelet kezdőpontjáig tart), a jobb széle az ablak utolsó
 * negyedében emelt koszinuszosan lecseng. Az idő mindenhol a fő csúcshoz (közvetlen hang) képest értendő.
 *
 * Szálkezelés: tisztán számoló függvények (foglalnak), csak háttérszálról hívandók.
 */

#include "deconv.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>
#include <vector>

namespace aqulify::room {

/** Egyenletes időrácsú görbe: az i. pont ideje t0Ms + i·dtMs (a fő csúcshoz képest). */
struct TimeCurve {
    bool ok = false;
    double t0Ms = 0.0;
    double dtMs = 0.0;
    std::vector<float> v;
};

/** Az ETC kiemelt csúcsa (lehetséges visszaverődés): idő a fő csúcshoz képest (ms), szint (dB, a maximum 0 dB). */
struct EtcPeak {
    double tMs = 0.0;
    double db = 0.0;
};

struct EtcView {
    TimeCurve curve;            // dB, a maximum 0 dB; ritkításnál a vödör legnagyobb értéke (csúcstartás)
    std::vector<EtcPeak> peaks; // időrendben
};

namespace detail {
/** Az ablak kezdő mintája és hossza: [peak − preMs, peak + lenMs], az IR-re vágva. */
inline bool viewWindow(size_t irSize, double peakPos, uint32_t sr, double preMs, double lenMs, size_t& i0, size_t& i1) {
    if (irSize == 0 || sr == 0) return false;
    const double s0 = std::max(0.0, std::floor(peakPos - preMs * 0.001 * sr));
    const double s1 = std::min(static_cast<double>(irSize), std::ceil(peakPos + lenMs * 0.001 * sr) + 1.0);
    if (s1 <= s0 + 1.0) return false;
    i0 = static_cast<size_t>(s0);
    i1 = static_cast<size_t>(s1);
    return true;
}
}  // namespace detail

/**
 * ETC a fő csúcs körül: preMs-mal előtte kezdődik, lenMs-ig tart; legfeljebb maxPoints pont (csúcstartó
 * ritkítással). A kiemelt csúcsok a teljes felbontású görbe helyi maximumai a maximumtól legfeljebb peakRangeDb-lel
 * lejjebb, egymástól legalább 0,5 ms-ra (az erősebb marad), legfeljebb maxPeaks darab; az idő parabolaillesztéssel
 * tört mintás.
 */
inline EtcView computeEtc(const std::vector<float>& ir, double peakPos, uint32_t sr, double preMs, double lenMs,
                          size_t maxPoints, double peakRangeDb = 30.0, size_t maxPeaks = 16) {
    EtcView out;
    size_t i0 = 0, i1 = 0;
    if (maxPoints < 2 || !detail::viewWindow(ir.size(), peakPos, sr, preMs, lenMs, i0, i1)) return out;
    // Analitikus jel: az egész IR (a körkörös átfedés ellen nullákkal kétszeresre kiegészítve)
    size_t n = 1;
    while (n < 2 * ir.size()) n <<= 1;
    std::vector<std::complex<double>> X(n);
    for (size_t i = 0; i < ir.size(); ++i) X[i] = ir[i];
    fftRadix2(X, false);
    for (size_t k = 1; k < n / 2; ++k) X[k] *= 2.0;
    for (size_t k = n / 2 + 1; k < n; ++k) X[k] = 0.0;
    fftRadix2(X, true);
    std::vector<double> db(i1 - i0);
    double mx = 0.0;
    for (size_t i = i0; i < i1; ++i) mx = std::max(mx, std::norm(X[i]));
    if (!(mx > 0.0)) return out;
    for (size_t i = i0; i < i1; ++i) db[i - i0] = 10.0 * std::log10(std::max(std::norm(X[i]) / mx, 1e-15));

    const double msPerSample = 1000.0 / sr;
    const size_t k = (db.size() + maxPoints - 1) / maxPoints;
    out.curve.t0Ms = (static_cast<double>(i0) - peakPos) * msPerSample;
    out.curve.dtMs = static_cast<double>(k) * msPerSample;
    for (size_t s = 0; s < db.size(); s += k) {
        double m = -150.0;
        for (size_t i = s; i < std::min(db.size(), s + k); ++i) m = std::max(m, db[i]);
        out.curve.v.push_back(static_cast<float>(m));
    }
    out.curve.ok = true;

    // Kiemelt csúcsok
    struct Cand { double t, d; };
    std::vector<Cand> cands;
    for (size_t i = 1; i + 1 < db.size(); ++i) {
        if (db[i] < -peakRangeDb || db[i] <= db[i - 1] || db[i] < db[i + 1]) continue;
        double frac = 0.0;
        const double den = db[i - 1] - 2.0 * db[i] + db[i + 1];
        if (std::fabs(den) > 1e-12) frac = std::clamp(0.5 * (db[i - 1] - db[i + 1]) / den, -0.5, 0.5);
        const double d = db[i] - 0.25 * (db[i - 1] - db[i + 1]) * frac;
        cands.push_back({ (static_cast<double>(i0 + i) + frac - peakPos) * msPerSample, std::min(d, 0.0) });
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d > b.d; });
    for (const auto& c : cands) {
        if (out.peaks.size() >= maxPeaks) break;
        bool tooClose = false;
        for (const auto& p : out.peaks) tooClose = tooClose || std::fabs(p.tMs - c.t) < 0.5;
        if (!tooClose) out.peaks.push_back({ c.t, c.d });
    }
    std::sort(out.peaks.begin(), out.peaks.end(), [](const EtcPeak& a, const EtcPeak& b) { return a.tMs < b.tMs; });
    return out;
}

/**
 * Lépésválasz: az IR halmozott összege az ablak elejétől (a fő csúcs előtt preMs), a legnagyobb abszolút értékre
 * normálva (±1); legfeljebb maxPoints pont (minden k-adik minta).
 */
inline TimeCurve computeStep(const std::vector<float>& ir, double peakPos, uint32_t sr, double preMs, double lenMs,
                             size_t maxPoints) {
    TimeCurve out;
    size_t i0 = 0, i1 = 0;
    if (maxPoints < 2 || !detail::viewWindow(ir.size(), peakPos, sr, preMs, lenMs, i0, i1)) return out;
    std::vector<double> s(i1 - i0);
    double acc = 0.0, mx = 0.0;
    for (size_t i = i0; i < i1; ++i) {
        acc += ir[i];
        s[i - i0] = acc;
        mx = std::max(mx, std::fabs(acc));
    }
    if (!(mx > 0.0)) return out;
    const size_t k = (s.size() + maxPoints - 1) / maxPoints;
    out.t0Ms = (static_cast<double>(i0) - peakPos) * 1000.0 / sr;
    out.dtMs = static_cast<double>(k) * 1000.0 / sr;
    for (size_t i = 0; i < s.size(); i += k) out.v.push_back(static_cast<float>(s[i] / mx));
    out.ok = true;
    return out;
}

/** CSD (vízesés): slices szelet, mindegyik points log-frekvencián, dB (az első szelet maximuma 0 dB). */
struct CsdView {
    bool ok = false;
    double windowMs = 0.0;
    std::vector<float> tMs;               // a szeletek kezdőpontja a fő csúcshoz képest
    std::vector<float> freq;
    std::vector<std::vector<float>> db;   // [szelet][frekvencia]
};

struct CsdParams {
    double startMs = 0.0;     // az első szelet kezdőpontja (a fő csúcshoz képest)
    double rangeMs = 300.0;   // az utolsó szelet kezdőpontja startMs + rangeMs
    int slices = 30;
    double windowMs = 300.0;  // a szeletek ablakhossza (állandó)
    double riseMs = 1.0;      // bal oldali felfutás (a kezdőpont előtt)
    double fMin = 20.0;
    double fMax = 20000.0;
    int points = 200;
};

/**
 * Kumulatív spektrális lecsengés. Szeletenként: ablak a t_k − riseMs … t_k + windowMs szakaszon (felfutás,
 * lapos rész, az utolsó negyedben lecsengés), FFT (nullákkal legalább kétszeresre), a log-rács pontjain a
 * ±1/(2·ppo) oktávos sávba eső binek átlagos energiája, mikrofon-kalibrációval (ha van). A szint az első szelet
 * maximumához képest dB, alul −150 dB-re vágva.
 * stop: szeletenként megkérdezett megszakítás (true: abbahagyja, ok = false).
 */
inline CsdView computeCsd(const std::vector<float>& ir, double peakPos, uint32_t sr, const CsdParams& p,
                          const std::vector<FreqPoint>& micCal = {}, const std::function<bool()>& stop = {}) {
    CsdView out;
    if (ir.empty() || sr == 0 || p.slices < 1 || p.points < 2 || p.windowMs <= 0.0 || p.fMin <= 0.0 ||
        p.fMax <= p.fMin)
        return out;
    const double fMax = std::min(p.fMax, 0.5 * sr * 0.999);
    if (fMax <= p.fMin) return out;
    const double rise = std::max(0.0, p.riseMs) * 0.001 * sr;
    const double win = p.windowMs * 0.001 * sr;
    const size_t span = static_cast<size_t>(std::ceil(rise + win)) + 2;
    size_t n = 1;
    while (n < 2 * span) n <<= 1;
    const double binHz = static_cast<double>(sr) / static_cast<double>(n);
    const double ppo = (p.points - 1) / std::log2(fMax / p.fMin);   // pont / oktáv
    const double half = std::pow(2.0, 0.5 / ppo);
    for (int i = 0; i < p.points; ++i)
        out.freq.push_back(static_cast<float>(p.fMin * std::pow(fMax / p.fMin, static_cast<double>(i) / (p.points - 1))));
    const double tail = 0.25 * win;
    double ref = 0.0;
    std::vector<std::complex<double>> X(n);
    const FftPlan fft(n);
    for (int s = 0; s < p.slices; ++s) {
        if (stop && stop()) return CsdView{};
        const double tk = p.startMs + (p.slices > 1 ? p.rangeMs * s / (p.slices - 1) : 0.0);
        const double c = peakPos + tk * 0.001 * sr;   // a szelet kezdőpontja (tört minta)
        std::fill(X.begin(), X.end(), std::complex<double>(0.0, 0.0));
        const long first = static_cast<long>(std::ceil(c - rise));
        for (size_t j = 0; j < span; ++j) {
            const long idx = first + static_cast<long>(j);
            if (idx < 0 || idx >= static_cast<long>(ir.size())) continue;
            const double tau = static_cast<double>(idx) - c;   // a kezdőponthoz képest (minta)
            double w;
            if (tau < -rise) w = 0.0;
            else if (tau < 0.0) w = rise > 0.0 ? 0.5 * (1.0 - std::cos(M_PI * (tau + rise) / rise)) : 1.0;
            else if (tau < win - tail) w = 1.0;
            else if (tau < win) w = 0.5 * (1.0 + std::cos(M_PI * (tau - (win - tail)) / tail));
            else w = 0.0;
            X[j] = ir[static_cast<size_t>(idx)] * w;
        }
        fft.forward(X);
        std::vector<FreqPoint> mag;
        mag.reserve(out.freq.size());
        for (float fq : out.freq) {
            const double f = fq;
            size_t k0 = static_cast<size_t>(std::ceil(f / half / binHz));
            size_t k1 = static_cast<size_t>(std::floor(f * half / binHz));
            if (k1 >= n / 2) k1 = n / 2 - 1;
            if (k0 > k1) k0 = k1 = std::min(n / 2 - 1, static_cast<size_t>(std::llround(f / binHz)));
            double pw = 0.0;
            for (size_t k = k0; k <= k1; ++k) pw += std::norm(X[k]);
            pw /= static_cast<double>(k1 - k0 + 1);
            mag.push_back({ fq, static_cast<float>(10.0 * std::log10(std::max(pw, 1e-300))), 0.0f });
        }
        applyMicCalibration(mag, micCal);
        if (s == 0) {
            ref = -1e300;
            for (const auto& m : mag) ref = std::max(ref, static_cast<double>(m.magDb));
        }
        std::vector<float> row;
        row.reserve(mag.size());
        for (const auto& m : mag) row.push_back(static_cast<float>(std::max(-150.0, m.magDb - ref)));
        out.tMs.push_back(static_cast<float>(tk));
        out.db.push_back(std::move(row));
    }
    out.windowMs = p.windowMs;
    out.ok = true;
    return out;
}

}  // namespace aqulify::room
