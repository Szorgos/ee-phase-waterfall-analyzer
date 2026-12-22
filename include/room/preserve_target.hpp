#pragma once
/**
 * @file preserve_target.hpp
 * @brief S1: a „hangzást megőrző” célgörbe (cél: "room_preserve"): a mért görbe saját széles burkolója.
 *
 * A keskeny szobacsúcsok kiemelkednek a burkolóból, ezért a javaslat vágja őket; a több oktávos hangszín-trend (a hangfal
 * és a kalibrálatlan mikrofon lassú menete) a célban is benne van, így nem változik.
 *
 * A számítás:
 *  1. A bemenet a korrekció nélküli mérés simítatlan görbéje (két csatornánál a közös energiaátlag). Előbb 1/6 oktávos
 *     energiasimítás, hogy egy keskeny, mély kioltás ne húzza le a burkolót.
 *  2. A hasznos sáv: a két szélső, meredeken eső rész (a hangfal alsó határa, a mérőjel vége) kimarad a burkolóból, különben
 *     lehúzná a szomszédos sávot, és a javaslat ott vágna. A sávon kívül a cél a mért görbét követi: ott nincs javítás.
 *  3. Széles simítás dB-ben, log-frekvencián: háromszög súlyú helyi egyenes illesztés. A simítás effektív szélessége (az
 *     azonos területű téglalapé) 300 Hz alatt 1 oktáv, 1 kHz fölött 2 oktáv, közte folyamatos az átmenet. Az egyenes
 *     illesztés miatt a rács két végén sem torzul egy egyenletesen lejtő görbe.
 *  4. Két további menet: a burkolótól kPreserveClipDb-nél jobban eltérő pontok csak ennyivel számítanak, így maga a
 *     javítandó csúcs kevésbé emeli meg a célt.
 *  5. 0 dB-re igazítás a 300 Hz – 3 kHz átlaghoz, mint a mért görbéknél.
 *
 * Tiszta függvény, a mérés munkaszálán fut (nem valós idejű). Egypontos cél: helyek közti szórást nem használ.
 */
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace aqulify::room {

constexpr double kPreserveLowHz = 300.0;       // ez alatt kPreserveLowOct széles a simítás
constexpr double kPreserveHighHz = 1000.0;     // e fölött kPreserveHighOct széles
constexpr double kPreserveLowOct = 1.0;
constexpr double kPreserveHighOct = 2.0;
constexpr double kPreserveClipDb = 1.0;
constexpr int kPreservePasses = 3;
constexpr double kPreserveEdgeDropDb = 6.0;    // a szélső pont ennyivel a befelé eső 1 oktáv átlaga alatt: a sávon kívül van
constexpr double kPreserveEdgeFadeOct = 1.0 / 3.0;

/** A burkoló simításának effektív szélessége (oktáv) f-nél. */
inline double preserveWidthOct(double f) {
    if (f <= kPreserveLowHz) return kPreserveLowOct;
    if (f >= kPreserveHighHz) return kPreserveHighOct;
    const double t = std::log(f / kPreserveLowHz) / std::log(kPreserveHighHz / kPreserveLowHz);
    return kPreserveLowOct * std::pow(kPreserveHighOct / kPreserveLowOct, t);
}

/**
 * A hangzást megőrző célgörbe a reference rácsán.
 * @param reference a korrekció nélküli mérés simítatlan görbéje (növekvő frekvenciák)
 */
inline std::vector<FreqPoint> buildPreserveTarget(const std::vector<FreqPoint>& reference) {
    std::vector<FreqPoint> out = smoothSpectrum(reference, 6);
    const size_t n = out.size();
    std::vector<double> x(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        x[i] = std::log2(std::max(1e-3, static_cast<double>(out[i].freq)));
        y[i] = out[i].magDb;
    }
    // A hasznos sáv [lo, hi]: kívülről befelé, amíg a pont meredek esésben van
    auto falling = [&](size_t i, int inward) {
        double s = 0.0;
        int c = 0;
        for (size_t k = i; k < n && std::fabs(x[k] - x[i]) <= 1.0; k += static_cast<size_t>(inward)) { s += y[k]; ++c; }
        return y[i] < s / c - kPreserveEdgeDropDb;
    };
    size_t lo = 0, hi = n > 0 ? n - 1 : 0;
    while (lo < hi && falling(lo, 1)) ++lo;
    while (hi > lo && falling(hi, -1)) --hi;

    auto envelope = [&](const std::vector<double>& in) {
        std::vector<double> r = y;
        for (size_t i = lo; i <= hi && i < n; ++i) {
            // A háromszög fél talpa = az azonos területű téglalap teljes szélessége
            const double half = preserveWidthOct(out[i].freq);
            double sw = 0.0, sx = 0.0, sxx = 0.0, sy = 0.0, sxy = 0.0;
            for (size_t k = lo; k <= hi; ++k) {
                const double d = x[k] - x[i];
                const double w = 1.0 - std::fabs(d) / half;
                if (w <= 0.0) continue;
                sw += w;
                sx += w * d;
                sxx += w * d * d;
                sy += w * in[k];
                sxy += w * d * in[k];
            }
            const double det = sw * sxx - sx * sx;
            r[i] = det > 1e-9 ? (sy * sxx - sx * sxy) / det : sy / sw;
        }
        return r;
    };
    std::vector<double> env = envelope(y);
    for (int pass = 1; pass < kPreservePasses; ++pass) {
        std::vector<double> c = y;
        for (size_t i = 0; i < n; ++i) c[i] = std::clamp(y[i], env[i] - kPreserveClipDb, env[i] + kPreserveClipDb);
        env = envelope(c);
    }
    // A sávon kívül a mért görbe; a sáv szélén lévő eltérés 1/3 oktáv alatt tűnik el, hogy ne legyen lépcső
    for (size_t i = 0; i < n; ++i) {
        if (i >= lo && i <= hi) continue;
        const size_t e = i < lo ? lo : hi;
        env[i] = y[i] + (env[e] - y[e]) * std::max(0.0, 1.0 - std::fabs(x[i] - x[e]) / kPreserveEdgeFadeOct);
    }

    double sum = 0.0;
    int cnt = 0;
    for (size_t i = 0; i < n; ++i) {
        if (out[i].freq >= 300.0f && out[i].freq <= 3000.0f) { sum += env[i]; ++cnt; }
    }
    const double mid = cnt > 0 ? sum / cnt : 0.0;
    for (size_t i = 0; i < n; ++i) {
        out[i].magDb = static_cast<float>(env[i] - mid);
        out[i].phaseDeg = 0.0f;
    }
    return out;
}

} // namespace aqulify::room
