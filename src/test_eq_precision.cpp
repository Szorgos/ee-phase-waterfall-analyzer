/**
 * @file test_eq_precision.cpp
 * @brief Az EQ (ee::Equalizer) biztonsági őre és pontossága, a valódi feldolgozáson mérve.
 *
 * - Őr: NaN-os bemenet és float-túlcsordulás (végtelen kimenet) esetén a blokk csend, az EQ állapota nullázódik, és
 *   utána a szűrő újra helyesen szól; elszálló szűrőnél (384 kHz, 10 Hz, Q 2, −6 dB) a kimenet véges. Ép, nagyon hangos
 *   (+60 dB fölötti) kimenetnél az őr nem lép közbe.
 */
#include "ee_dsp.hpp"
#include "param_block.hpp"

#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using namespace ee_analyzer;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static const double kPi = 3.14159265358979323846;

/** Egysávos EQ-beállítás. */
static ParamData oneBand(int type, int mode, int slope, float f0, float gainDb, float q, int eqMode = 0, int decramp = 0) {
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.numBands = 1;
    d.bands[0] = EqBandPod{};
    d.bands[0].type = type;
    d.bands[0].mode = mode;
    d.bands[0].slope = slope;
    d.bands[0].freq = f0;
    d.bands[0].gainDb = gainDb;
    d.bands[0].q = q;
    d.eqMode = eqMode;
    d.eqDecramp = decramp;
    return d;
}

/** Előkészített EQ (a második update() után már nem simít). */
static void setup(ee::Equalizer& eq, uint32_t fs, const ParamData& d) {
    eq.prepare(fs);
    eq.setSampleRate(fs);
    eq.update(d);
    eq.update(d);
    eq.reset();
}

static void processBlocks(ee::Equalizer& eq, std::vector<float>& L, std::vector<float>& R, size_t block = 1024) {
    for (size_t o = 0; o < L.size(); o += block) eq.process(L.data() + o, R.data() + o, std::min(block, L.size() - o));
}

/** Determinisztikus fehér zaj (xorshift32), ±amp. */
static void noise(std::vector<float>& x, float amp, uint32_t seed) {
    uint32_t s = seed;
    for (float& v : x) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        v = amp * (static_cast<float>(s) / 4294967295.0f * 2.0f - 1.0f);
    }
}

static bool allFinite(const std::vector<float>& x) {
    for (float v : x) if (!std::isfinite(v)) return false;
    return true;
}

/** Szinuszos mérés: a kimenet amplitúdója (dB) egy frekvencián, a bemenethez képest (a második fél másodpercben). */
static double toneGainDb(ee::Equalizer& eq, uint32_t fs, double f) {
    const size_t n = fs;   // 1 s
    std::vector<float> L(n), R(n);
    for (size_t i = 0; i < n; ++i) L[i] = R[i] = 0.25f * static_cast<float>(std::sin(2.0 * kPi * f * double(i) / fs));
    processBlocks(eq, L, R);
    std::complex<double> acc = 0.0;
    for (size_t i = n / 2; i < n; ++i) acc += double(L[i]) * std::polar(1.0, -2.0 * kPi * f * double(i) / fs);
    return 20.0 * std::log10(std::abs(acc) / (0.25 * double(n - n / 2) / 2.0));
}

// ============================================================ őr
static void testGuardRunaway() {
    std::printf("[1] Őr: 384 kHz, 10 Hz, Q 2, −6 dB harang (IIR), 2 s zaj + impulzus\n");
    const uint32_t fs = 384000;
    ee::Equalizer eq;
    setup(eq, fs, oneBand(1, 0, 0, 10.0f, -6.0f, 2.0f));
    std::vector<float> L(2 * fs), R(2 * fs);
    noise(L, 0.1f, 12345);
    noise(R, 0.1f, 54321);
    L[0] = R[0] = 1.0f;
    processBlocks(eq, L, R);
    // Az őr szabálya: NaN és végtelen nem jut tovább (az elszálló float szűrő is végtelenig nőne). A float úton a szűrő
    // itt elszáll, és az őr nulláz.
    CHECK(allFinite(L) && allFinite(R), "a kimenet minden mintája véges (őr-esetek: %llu)",
          static_cast<unsigned long long>(eq.guardTrips()));
}

/**
 * Ép, nagyon hangos kimenet: az őr nem léphet közbe (eddig a limiter kezelte folyamatosan). Szinusz f0-n; a második
 * másodperc minden 1024-es blokkjának csúcsa a legnagyobb blokkcsúcs 90%-a fölött van (nincs néma blokk, nincs
 * újrafelfutás), a kimenet véges, és 1000 (+60 dBFS) fölé megy.
 */
static void testGuardLoudValid() {
    std::printf("[2a] Őr: ép, nagyon hangos kimenet (az őr nem lép közbe)\n");
    struct Case { const char* name; ParamData d; float f; float amp; };
    ParamData two = oneBand(1, 0, 0, 100.0f, 36.0f, 1.0f);   // két azonos helyű +36 dB-es RLC BT harang
    two.numBands = 2;
    two.bands[1] = two.bands[0];
    ParamData lp = oneBand(4, 0, 3, 1000.0f, 0.0f, 12.0f);   // RLC BT aluláteresztő, x4, Q 12
    const Case cases[] = { { "két +36 dB-es harang, 100 Hz", two, 100.0f, 0.5f },
                           { "RLC BT aluláteresztő x4, Q 12, 1 kHz", lp, 1000.0f, 1.0f } };   // f0-n +65 dB
    const uint32_t fs = 48000;
    for (const Case& c : cases) {
        ee::Equalizer eq;
        setup(eq, fs, c.d);
        std::vector<float> L(2 * fs), R(2 * fs);
        for (size_t i = 0; i < L.size(); ++i)
            L[i] = R[i] = c.amp * static_cast<float>(std::sin(2.0 * kPi * c.f * double(i) / fs));
        processBlocks(eq, L, R);
        double peak = 0.0, minBlockPeak = 1e30;
        for (size_t o = fs; o + 1024 <= L.size(); o += 1024) {
            double bp = 0.0;
            for (size_t i = o; i < o + 1024; ++i) bp = std::max(bp, double(std::fabs(L[i])));
            peak = std::max(peak, bp);
            minBlockPeak = std::min(minBlockPeak, bp);
        }
        const double gainDb = 20.0 * std::log10(peak / c.amp);
        CHECK(allFinite(L) && allFinite(R) && peak > 1000.0 && minBlockPeak > 0.9 * peak && eq.guardTrips() == 0,
              "%s: csúcs %.0f (%.1f dB erősítés f0-n), a legkisebb blokkcsúcs a legnagyobb %.1f%%-a, őr-esetek: %llu", c.name,
              peak, gainDb, 100.0 * minBlockPeak / peak, static_cast<unsigned long long>(eq.guardTrips()));
    }
}

/**
 * Végtelen kimenet (float-túlcsordulás): a double kaszkád kimenete float-ra kerekítve végtelen. Az a blokk csend, az
 * őr egyszer lép közbe, és utána a szűrő helyesen szól.
 */
static void testGuardOverflow() {
    std::printf("[2b] Őr: végtelen kimenet float-túlcsordulásból (48 kHz, 1 kHz, +36 dB, Q 1)\n");
    const uint32_t fs = 48000;
    ee::Equalizer eq;
    setup(eq, fs, oneBand(1, 0, 0, 1000.0f, 36.0f, 1.0f));
    std::vector<float> L(1024), R(1024);
    for (size_t i = 0; i < L.size(); ++i) L[i] = R[i] = 1e37f * static_cast<float>(std::sin(2.0 * kPi * 1000.0 * double(i) / fs));
    const uint64_t trips0 = eq.guardTrips();
    eq.process(L.data(), R.data(), L.size());
    bool zero = true;
    for (size_t i = 0; i < L.size(); ++i) zero &= (L[i] == 0.0f && R[i] == 0.0f);
    CHECK(zero && eq.guardTrips() == trips0 + 1, "a túlcsorduló blokk csend lett, az őr egyszer lépett közbe (%llu)",
          static_cast<unsigned long long>(eq.guardTrips() - trips0));
    const double after = toneGainDb(eq, fs, 1000.0);
    CHECK(std::abs(after - 36.0) < 0.05 && eq.guardTrips() == trips0 + 1, "utána a szűrő újra helyesen szól: 1 kHz-en %.3f dB",
          after);
}

static void testGuardNaN() {
    std::printf("[2] Őr: NaN a bemeneten (48 kHz, 1 kHz, +6 dB, Q 1, IIR)\n");
    const uint32_t fs = 48000;
    ee::Equalizer eq;
    setup(eq, fs, oneBand(1, 0, 0, 1000.0f, 6.0f, 1.0f));
    const double before = toneGainDb(eq, fs, 1000.0);
    std::vector<float> L(1024, 0.1f), R(1024, 0.1f);
    L[100] = std::numeric_limits<float>::quiet_NaN();
    const uint64_t trips0 = eq.guardTrips();
    eq.process(L.data(), R.data(), L.size());
    bool zero = true;
    for (size_t i = 0; i < L.size(); ++i) zero &= (L[i] == 0.0f && R[i] == 0.0f);
    CHECK(zero && eq.guardTrips() == trips0 + 1, "a NaN-os blokk csend lett, az őr egyszer lépett közbe (%llu)",
          static_cast<unsigned long long>(eq.guardTrips() - trips0));
    const double after = toneGainDb(eq, fs, 1000.0);
    CHECK(std::abs(after - before) < 0.01 && std::abs(after - 6.0) < 0.05 && eq.guardTrips() == trips0 + 1,
          "utána a szűrő újra helyesen szól: 1 kHz-en %.3f dB (előtte %.3f dB)", after, before);
}

int main() {
    ee::initDsp();
    ee::DspScope scope;
    testGuardRunaway();
    testGuardNaN();
    testGuardLoudValid();
    testGuardOverflow();
    std::printf("\n%s (%d hiba)\n", g_fail ? "HIBÁS" : "MINDEN RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
