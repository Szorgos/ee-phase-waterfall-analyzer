#pragma once
/**
 * @file masking.hpp
 * @brief Egyszerűsített elfedési mérce: Bark-skála, terjedés a szomszédos sávokra, csendküszöb.
 *
 * Ezt használja a Felharmonikusok hangolásának őrtesztje (test_harmonics 10f) és a Spektrogram „Mit változtat?” képe
 * (change_view.hpp). A számokat a tulajdonos hallgatási próbáival vetettük össze (2026-12-27 és 28): ha itt valami változik,
 * előbb új hallgatási próba kell.
 */
#include <algorithm>
#include <cmath>

namespace ee_analyzer {
namespace mask {

/** A terjedés meredeksége sávonként (dB): a magasabb hangok felé lassabban, a mélyebbek felé gyorsabban csökken. */
constexpr double kUpwardDb = 12.0, kDownwardDb = 27.0;

/** Hangmagasság Barkban (0 – kb. 25). */
inline double barkOf(double hz) {
    return 13.0 * std::atan(0.00076 * hz) + 3.5 * std::atan((hz / 7500.0) * (hz / 7500.0));
}

/** Egy hang teljesítményének ekkora része számít `dz` Barkkal feljebb (negatív: lejjebb). */
inline double spreadGain(double dz) {
    return std::pow(10.0, (dz >= 0.0 ? -kUpwardDb * dz : kDownwardDb * dz) / 10.0);
}

/** Csendküszöb dBFS-ben (Terhardt közelítése); `splAtFullScale`: ekkora hangnyomást (dB) feltételezünk 0 dBFS-nél. */
inline double quietThresholdDb(double hz, double splAtFullScale) {
    const double k = std::max(0.02, hz / 1000.0);
    return 3.64 * std::pow(k, -0.8) - 6.5 * std::exp(-0.6 * (k - 3.3) * (k - 3.3)) + 1e-3 * std::pow(k, 4.0) - splAtFullScale;
}

}  // namespace mask
}  // namespace ee_analyzer
