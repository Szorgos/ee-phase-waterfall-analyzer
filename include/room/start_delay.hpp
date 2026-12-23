#pragma once
/**
 * @file start_delay.hpp
 * @brief A lejátszás valódi késésének mérése a helyi mikrofon felvételéből (K22).
 *
 * A hang a lejátszás kérése után a kimenet megnyitásával, a DAC átállási csendjével (FilePlayer::kRateSettleMs), a
 * pufferekkel és a hang útjával később ér a mikrofonhoz: tizedmásodpercektől bő egy másodpercig bármennyi lehet. A
 * mérés ablakait (zajszint, brumm, a bal és a jobb szakasz) ehhez a késéshez kell igazítani, különben a sweep vége
 * vagy a lecsengés kimarad.
 *
 * Két mérőszám:
 *  - findReferenceDelay: egy ismert, zajszerű jel (a bemelegítő zaj) helye a felvételben, kifehérített
 *    keresztkorrelációval (GCC-PHAT). A kifehérítés miatt a hálózati brumm és a mély szobazaj nem téveszti meg, és a
 *    burkoló csúcsát nézi, ezért a polaritás sem számít. Elég, ha a zaj egy része hallatszik (lágyan induló DAC).
 *  - findSweepDelay: tartalék, ha a zaj nem hallható ki: a 20 dB-lel hangosabb sweep helye az inverz szűrővel.
 *
 * A mérés háttérszálán fut (FFT, foglalás), nem a valós idejű szálon.
 */
#include "deconv.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aqulify::room::start_delay {

constexpr double kBandLowHz = 300.0;     // a keresés sávja: szinte minden hangszóró és mikrofon viszi
constexpr double kBandHighHz = 8000.0;
/**
 * A burkoló csúcsa ennyiszerese a többi hely effektív értékének. Zajra a burkoló Rayleigh-eloszlású: a 6-szoros szint
 * esélye egy helyen e^−36, a teljes keresési tartományban is elhanyagolható.
 */
constexpr double kMinScore = 6.0;
constexpr double kSweepMinDb = 18.0;     // a sweep csúcsa ennyivel a dekonvolvált jel átlagos szintje fölött (a zaj csúcsa kb. 14 dB)
constexpr double kSweepPairMinDb = 10.0; // "both": a másik sweep csúcsa a várt helyén legalább ennyivel
constexpr double kSweepEarlySec = 0.020; // a sweepből mért késés ennyivel korábbra: mélysugárzónál a csúcs késik a kezdethez

struct Hit {
    bool ok = false;
    size_t samples = 0;   // a késés mintában
    double score = 0.0;   // csúcs / effektív érték
};

/**
 * A ref helye rec[from]-hoz képest, a [lagLo, lagHi] tartományban (mintában). A felvételből a [from + lagLo,
 * from + lagHi + ref hossza) rész számít; ha rövidebb, a hiányzó rész csend.
 */
inline Hit findReferenceDelay(const std::vector<float>& ref, const std::vector<float>& rec, size_t from, size_t lagLo,
                              size_t lagHi, uint32_t sr) {
    Hit h;
    if (ref.empty() || lagHi <= lagLo || sr == 0 || from + lagLo >= rec.size()) return h;
    const size_t lags = lagHi - lagLo + 1;
    const size_t segLen = lags - 1 + ref.size();
    size_t n = 1;
    while (n < segLen) n <<= 1;   // a 0..lags−1 helyeken a körkörös korreláció nem fordul át
    std::vector<std::complex<double>> X(n), R(n);
    const size_t base = from + lagLo, have = std::min(segLen, rec.size() - base);
    for (size_t i = 0; i < have; ++i) X[i] = rec[base + i];
    for (size_t i = 0; i < ref.size(); ++i) R[i] = ref[i];
    fftRadix2(X, false);
    fftRadix2(R, false);
    // Csak a pozitív frekvenciák a sávban: az eredmény analitikus jel, az abszolút értéke a korreláció burkolója
    const size_t kLo = static_cast<size_t>(std::ceil(kBandLowHz * static_cast<double>(n) / sr));
    const size_t kHi = std::min(n / 2 - 1, static_cast<size_t>(kBandHighHz * static_cast<double>(n) / sr));
    for (size_t k = 0; k < n; ++k) {
        std::complex<double> c(0.0, 0.0);
        if (k >= kLo && k <= kHi) {
            c = X[k] * std::conj(R[k]);
            const double a = std::abs(c);
            c = a > 1e-24 ? c / a : std::complex<double>(0.0, 0.0);
        }
        X[k] = c;
    }
    fftRadix2(X, true);
    size_t peak = 0;
    double mx = 0.0;
    for (size_t i = 0; i < lags; ++i) {
        const double a = std::abs(X[i]);
        if (a > mx) { mx = a; peak = i; }
    }
    if (!(mx > 0.0)) return h;
    const size_t excl = sr / 50;   // ± 20 ms: a csúcs és a korai visszaverődések nem számítanak a zajszintbe
    double ss = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < lags; ++i) {
        if (i + excl >= peak && i <= peak + excl) continue;
        ss += std::norm(X[i]);
        ++cnt;
    }
    if (cnt == 0 || !(ss > 0.0)) return h;
    h.score = mx / std::sqrt(ss / static_cast<double>(cnt));
    // Ha egy visszaverődés erősebb a közvetlen hangnál: a legkorábbi, legalább fele akkora csúcs 30 ms-on belül
    const size_t back = std::min(peak, static_cast<size_t>(sr / 100 * 3));
    for (size_t i = peak - back; i < peak; ++i)
        if (std::abs(X[i]) >= 0.5 * mx) { peak = i; break; }
    while (peak + 1 < lags && std::abs(X[peak + 1]) > std::abs(X[peak])) ++peak;   // a felfutó oldalról a helyi csúcsra
    h.samples = lagLo + peak;
    h.ok = h.score >= kMinScore;
    return h;
}

/**
 * A sweep késése a felvételben. inv: a sweep inverz szűrője; sweepAt: a (bal) sweep kezdete a fájlban; pairDist: a bal és
 * a jobb sweep kezdetének távolsága ("both"), 0: egyetlen sweep. Párnál mindkét sweepnek meg kell lennie, különben
 * nem dönthető el, hogy a megtalált melyik.
 */
inline Hit findSweepDelay(const std::vector<float>& rec, size_t from, const std::vector<float>& inv, size_t sweepAt,
                          size_t pairDist, uint32_t sr) {
    Hit h;
    if (inv.empty() || sr == 0 || from + sweepAt >= rec.size()) return h;
    const size_t base = from + sweepAt, len = rec.size() - base;
    double mean = 0.0;
    for (size_t i = base; i < rec.size(); ++i) mean += rec[i];
    mean /= static_cast<double>(len);
    size_t n = 1;
    while (n < len + inv.size() - 1) n <<= 1;
    std::vector<std::complex<double>> X(n), H(n);
    for (size_t i = 0; i < len; ++i) X[i] = rec[base + i] - mean;
    for (size_t i = 0; i < inv.size(); ++i) H[i] = inv[i];
    fftRadix2(X, false);
    fftRadix2(H, false);
    for (size_t i = 0; i < n; ++i) X[i] *= H[i];
    fftRadix2(X, true);
    // d késéssel érkező sweep csúcsa: d + lin0
    const size_t lin0 = inv.size() - 1;
    auto at = [&](size_t d) { return std::abs(X[d + lin0].real()); };
    double pw = 0.0, mx = 0.0;
    size_t peak = 0;
    for (size_t d = 0; d < len; ++d) {
        const double a = at(d);
        pw += a * a;
        if (a > mx) { mx = a; peak = d; }
    }
    if (!(mx > 0.0)) return h;
    const double rms = std::sqrt(pw / static_cast<double>(len));
    h.score = mx / rms;
    if (h.score < std::pow(10.0, kSweepMinDb / 20.0)) return h;
    if (pairDist > 0) {
        const size_t w = static_cast<size_t>(0.030 * sr);
        const double need = rms * std::pow(10.0, kSweepPairMinDb / 20.0);
        auto maxNear = [&](size_t c) {
            double m = 0.0;
            for (size_t d = c > w ? c - w : 0; d < std::min(len, c + w + 1); ++d) m = std::max(m, at(d));
            return m;
        };
        if (!(maxNear(peak + pairDist) >= need)) {
            if (peak + w < pairDist || !(maxNear(peak > pairDist ? peak - pairDist : 0) >= need)) return h;
            peak = peak > pairDist ? peak - pairDist : 0;
        }
    }
    const size_t early = static_cast<size_t>(kSweepEarlySec * sr);
    h.samples = peak > early ? peak - early : 0;
    h.ok = true;
    return h;
}

}  // namespace aqulify::room::start_delay
