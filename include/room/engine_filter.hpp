#pragma once
/**
 * @file engine_filter.hpp
 * @brief A motor saját EQ-szakaszainak képlete a szobakorrekció számításaihoz (tiszta függvények, állapot nélkül).
 *
 * Itt egyetlen helyen van az, amit a motor EQ-ja (LSP, RLC BT, x1 meredekség) a harangra és az alsó polcra valóban
 * megszólaltat: ezt használja az egy körös javaslat (auto_eq.hpp), a finomító kör (refine_eq.hpp) és a
 * basszus-összhang (bass_joint.hpp). A fájl szándékosan nem húz be más szobamérő fejlécet, így mindhárom behúzhatja.
 *
 * A HARANG Q-JA. A motor harangja és a szokásos (RBJ, Audio EQ Cookbook) harang ugyanaz a szűrőcsalád, de a Q mást
 * jelent bennük: a motor harangjának sávszélessége az erősítéstől is függ. G = 10^(dB/20) lineáris erősítéssel
 *     q_rbj = (1 + 2·Q_motor) / (2·√(G + 1/G)),      Q_motor = q_rbj·√(G + 1/G) − 1/2,
 * és az így átszámított két szűrő görbéje azonos. Példa: −12 dB-nél a motor Q 4-es harangja RBJ szerint csak Q 2,19.
 * A görbe félérték-szélességéből becsült Q (auto_eq.hpp, qEst) az RBJ szerinti „alak-Q”; a motornak a fenti képlettel
 * átszámított értéket kell adni, különben a megszólaló sáv a kívántnál szélesebb.
 */
#include <algorithm>
#include <cmath>
#include <complex>

namespace aqulify::room {

namespace engine_filter {

constexpr double kPi = 3.14159265358979323846;
constexpr double kLn10Over20 = 2.30258509299404568402 / 20.0;
constexpr double kDbPerNeper = 20.0 / 2.30258509299404568402;

/** Egy szakasz (vagy szintpolc) a számoláshoz: típus, paraméterek, és a leképezés deriváltjai (u → paraméter). */
struct Sec {
    int type = 1;           // 1 harang, 5 alsó polc
    double f = 100.0, db = 0.0, q = 1.0;
    double dLnF = 0.0, dDb = 0.0, dLnQ = 0.0;   // d(ln f)/du, d(dB)/du, d(ln q)/du (0: nem szabad paraméter)
};

/**
 * Egy szakasz ln H-ja egy frekvencián, a motor szűrőivel (lsp Filter::calc_rlc_filter + bilinear_transform, x1), és a
 * deriváltjai ln f0, dB és ln Q szerint. fs: a szűrő mintavétele (decramp-rátán).
 */
inline std::complex<double> sectionLnH(const Sec& s, double fs, double f, std::complex<double>* dLnF0 = nullptr,
                                       std::complex<double>* dDb = nullptr, std::complex<double>* dLnQ = nullptr) {
    using C = std::complex<double>;
    const double f0 = std::min(s.f, 0.49 * fs);
    const double w0 = kPi * f0 / fs;
    const double fw = std::min(f, 0.499 * fs);
    const double om = std::tan(kPi * fw / fs) / std::tan(w0);
    const double lam = s.db * kLn10Over20;   // ln G (G lineáris erősítés)
    const double G = std::exp(lam);
    double t0, t1, t2, b0, b1, b2;          // H(p) = (t0 + t1 p + t2 p²) / (b0 + b1 p + b2 p²), p = jΩ
    double dt0l, dt1l, dt2l, db0l, db1l, db2l;   // d/dλ
    double dt1q, db1q;                      // d/d ln q
    if (s.type == 5) {
        const double k = 2.0 / (1.0 + s.q);
        const double g4 = std::exp(0.25 * lam), g2 = std::exp(0.5 * lam), g34 = std::exp(0.75 * lam);
        t0 = g34; t1 = k * g2; t2 = g4;
        b0 = 1.0 / g4; b1 = k; b2 = g4;
        dt0l = 0.75 * t0; dt1l = 0.5 * t1; dt2l = 0.25 * t2;
        db0l = -0.25 * b0; db1l = 0.0; db2l = 0.25 * b2;
        const double dkq = -2.0 * s.q / ((1.0 + s.q) * (1.0 + s.q));
        dt1q = dkq * g2; db1q = dkq;
    } else {
        const double g = G;
        const double den = 1.0 + 2.0 * s.q;
        const double k = 2.0 * (1.0 / g + g) / den;
        const double r = std::sqrt(1.0 + g * g);
        const double sn = g / r, cs = 1.0 / r;
        const double r3 = r * r * r;
        const double dkl = 2.0 * (g - 1.0 / g) / den;
        const double dsl = g / r3, dcl = -g * g / r3;
        t0 = 1.0; t1 = k * sn; t2 = 1.0;
        b0 = 1.0; b1 = k * cs; b2 = 1.0;
        dt0l = 0.0; dt2l = 0.0; db0l = 0.0; db2l = 0.0;
        dt1l = dkl * sn + k * dsl;
        db1l = dkl * cs + k * dcl;
        const double dkq = -4.0 * s.q * (1.0 / g + g) / (den * den);
        dt1q = dkq * sn; db1q = dkq * cs;
    }
    (void)G;
    const C N(t0 - t2 * om * om, t1 * om);
    const C D(b0 - b2 * om * om, b1 * om);
    const C lnH = std::log(N) - std::log(D);
    if (dLnF0) {
        const C dOm = C(-2.0 * t2 * om, t1) / N - C(-2.0 * b2 * om, b1) / D;
        const double dOmDlnF0 = -om * 2.0 * w0 / std::sin(2.0 * w0);
        *dLnF0 = dOm * dOmDlnF0;
    }
    if (dDb) {
        const C dl = C(dt0l - dt2l * om * om, dt1l * om) / N - C(db0l - db2l * om * om, db1l * om) / D;
        *dDb = dl * kLn10Over20;
    }
    if (dLnQ) *dLnQ = C(0.0, dt1q * om) / N - C(0.0, db1q * om) / D;
    return lnH;
}

/** √(G + 1/G) a dB-ben adott erősítéshez (G = 10^(dB/20)): az RBJ és a motorbeli harang Q-ja közti arány magja. */
inline double bellWidthFactor(double gainDb) {
    return std::sqrt(2.0 * std::cosh(gainDb * kLn10Over20));
}

} // namespace engine_filter

/** Az RBJ szerinti harang-Q-hoz (a félérték-szélességből becsült „alak-Q”) tartozó motor-Q ennél az erősítésnél. */
inline double bellQRbjToEngine(double qRbj, double gainDb) {
    return qRbj * engine_filter::bellWidthFactor(gainDb) - 0.5;
}

/** A motor harang-Q-jához tartozó RBJ szerinti Q ennél az erősítésnél (a bellQRbjToEngine fordítottja). */
inline double bellQEngineToRbj(double qEngine, double gainDb) {
    return (1.0 + 2.0 * qEngine) / (2.0 * engine_filter::bellWidthFactor(gainDb));
}

} // namespace aqulify::room
