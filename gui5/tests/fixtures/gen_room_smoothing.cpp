// Referenciaadat a felület (gui5) simítójához: a motor include/room/smoothing.hpp smoothSpectrum-jának kimenete
// rögzített, determinisztikus bemeneten. A gui5 TS-portjának tesztje ehhez méri magát.
//
// Fordítás és futtatás (WSL, a tároló gyökeréből):
//   g++ -std=c++17 -O2 -I include gui5/tests/fixtures/gen_room_smoothing.cpp -o /tmp/gen_room_smoothing
//   /tmp/gen_room_smoothing > gui5/tests/fixtures/room-smoothing-cpp.json
//
// Két rács:
//   "r240": 240 pont, 20 Hz – 20 kHz log-rács (mint a calculateFrequencyResponse: a measured_raw_dbs rácsa);
//   "r48":  1/48 oktávos rács 10 Hz – 20 kHz (mint az FDW analysis_result f[] rácsa).
// A bemenet lejtő + néhány rezonancia + egy keskeny, mély bemélyedés + determinisztikus „érdesség”. Az értékeket
// float pontossággal írja ki (%.9g), és a simító is ugyanezekből a float értékekből számol, ahogy a motor.
#include "room/smoothing.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

using aqulify::room::FreqPoint;
using aqulify::room::smoothSpectrum;

static double peak(double f, double f0, double gainDb, double q) {
    const double w = f / f0 - f0 / f;
    return gainDb / (1.0 + q * q * w * w);
}

static float shape(double f) {
    double db = -2.0 * std::log2(f / 1000.0) * 0.5;      // enyhe lejtő (−1 dB/oktáv)
    db += peak(f, 45.0, 9.0, 4.0);                        // mély módus
    db += peak(f, 120.0, -12.0, 6.0);                     // mély kioltás
    db += peak(f, 700.0, 4.0, 2.0);
    db += peak(f, 2500.0, -18.0, 12.0);                   // keskeny, mély bemélyedés
    db += peak(f, 9000.0, 5.0, 3.0);
    db += 1.5 * std::sin(f * 0.013) * std::cos(std::sqrt(f) * 0.7);   // determinisztikus érdesség
    return static_cast<float>(db);
}

static std::vector<FreqPoint> grid240() {
    std::vector<FreqPoint> v;
    const int n = 240;
    for (int i = 0; i < n; ++i) {
        const double f = 20.0 * std::pow(20000.0 / 20.0, static_cast<double>(i) / (n - 1));
        v.push_back({ static_cast<float>(f), shape(f), 0.0f });
    }
    return v;
}

static std::vector<FreqPoint> grid48() {
    std::vector<FreqPoint> v;
    for (int i = 0;; ++i) {
        const double f = 10.0 * std::pow(2.0, i / 48.0);
        if (f > 20000.0) break;
        v.push_back({ static_cast<float>(f), shape(f), 0.0f });
    }
    return v;
}

static void printArr(const char* key, const std::vector<FreqPoint>& v, bool freq, bool comma) {
    std::printf("    \"%s\": [", key);
    for (size_t i = 0; i < v.size(); ++i)
        std::printf("%s%.9g", i ? "," : "", freq ? static_cast<double>(v[i].freq) : static_cast<double>(v[i].magDb));
    std::printf("]%s\n", comma ? "," : "");
}

static void printGrid(const char* name, const std::vector<FreqPoint>& in, const std::vector<int>& fracs, bool comma) {
    std::printf("  \"%s\": {\n", name);
    printArr("f", in, true, true);
    printArr("db", in, false, true);
    std::printf("    \"smoothed\": {\n");
    for (size_t k = 0; k < fracs.size(); ++k) {
        char key[16];
        std::snprintf(key, sizeof key, "%d", fracs[k]);
        std::printf("  ");
        printArr(key, smoothSpectrum(in, fracs[k]), false, k + 1 < fracs.size());
    }
    std::printf("    }\n  }%s\n", comma ? "," : "");
}

int main() {
    std::printf("{\n");
    std::printf("  \"source\": \"include/room/smoothing.hpp smoothSpectrum (octaveFraction: 0 = nincs, -1 = változó)\",\n");
    printGrid("r240", grid240(), { 0, 3, 6, 12, 24, -1 }, true);
    printGrid("r48", grid48(), { 3, 6, 12, -1 }, false);
    std::printf("}\n");
    return 0;
}
