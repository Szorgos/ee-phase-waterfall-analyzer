/**
 * @file test_dynamics.cpp
 * @brief A Kompresszor hangfeldolgozó magjának (include/dynamics.hpp) és a láncba kötésének ellenőrzése a terv számaihoz.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <memory>
#include <new>
#include <random>
#include <vector>

#include "aether_chain.hpp"
#include "compressor.hpp"
#include "dynamics.hpp"
#include "magic_dsp.hpp"
#include "night_mode.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::dynamics;

static std::atomic<long> g_allocs{ 0 };
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t n) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static int g_ok = 0;
static int g_fail = 0;
#define CHECK(cond, ...)                                                                        \
    do {                                                                                        \
        const bool ok_ = (cond);                                                                \
        std::printf(ok_ ? "  [OK]   " : "  [HIBA] ");                                           \
        std::printf(__VA_ARGS__);                                                               \
        std::printf("\n");                                                                      \
        ok_ ? ++g_ok : ++g_fail;                                                                \
    } while (0)

using Vec = std::vector<float>;

static double dbToAmp(double db) { return std::pow(10.0, db / 20.0); }
static double ampToDb(double a) { return 20.0 * std::log10(std::max(a, 1e-15)); }

static double rmsDb(const Vec& x, size_t from, size_t to) {
    double s = 0.0;
    for (size_t i = from; i < to; ++i) s += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    return 10.0 * std::log10(s / static_cast<double>(to - from) + 1e-20);
}

/** Sávszűrt zaj (200–4000 Hz), pontosan a kért RMS dBFS szinten (mint a proba.py noise()). */
static Vec bandNoise(double sr, double sec, double levelDb, unsigned seed) {
    const size_t n = static_cast<size_t>(std::llround(sr * sec));
    std::mt19937 rng(seed);
    std::normal_distribution<double> nd(0.0, 1.0);
    Biquad2Ch hp, lp;
    hp.highpass(200.0, sr, kInvSqrt2);
    lp.lowpass(4000.0, sr, kInvSqrt2);
    std::vector<double> tmp(n);
    double sq = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double v = lp.step(0, hp.step(0, nd(rng)));
        tmp[i] = v;
        sq += v * v;
    }
    const double curDb = 10.0 * std::log10(sq / static_cast<double>(n) + 1e-20);
    const double scale = dbToAmp(levelDb - curDb);
    Vec out(n);
    for (size_t i = 0; i < n; ++i) out[i] = static_cast<float>(tmp[i] * scale);
    return out;
}

/** Szinusz pontosan a kért RMS dBFS szinten (csúcs = sqrt(2) * RMS). */
static Vec sineRms(double sr, double sec, double freqHz, double rmsLevelDb) {
    const size_t n = static_cast<size_t>(std::llround(sr * sec));
    const double amp = dbToAmp(rmsLevelDb) * kSqrt2;
    Vec out(n);
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<float>(amp * std::sin(2.0 * kPi * freqHz * static_cast<double>(i) / sr));
    }
    return out;
}

/** Hann-ablakos spektrum a jel végéről (0 dBFS = egységnyi csúcsú szinusz). */
struct Spectrum {
    std::vector<double> db;
    double df = 1.0;

    Spectrum(const Vec& x, double sr, size_t skip) {
        size_t n = 1;
        while (n * 2 <= x.size() - skip) n *= 2;
        magic::Fft fft;
        fft.init(n);
        std::vector<std::complex<double>> a(n);
        const size_t at = x.size() - n;
        for (size_t i = 0; i < n; ++i) {
            const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
            a[i] = static_cast<double>(x[at + i]) * w;
        }
        fft.forward(a);
        db.resize(n / 2);
        for (size_t k = 0; k < n / 2; ++k) {
            db[k] = ampToDb(std::abs(a[k]) * 4.0 / static_cast<double>(n));
        }
        df = sr / static_cast<double>(n);
    }

    double peak(double loHz, double hiHz) const {
        double m = -300.0;
        const size_t k0 = static_cast<size_t>(std::max(0.0, std::ceil(loHz / df)));
        for (size_t k = k0; k < db.size() && static_cast<double>(k) * df <= hiHz; ++k) {
            m = std::max(m, db[k]);
        }
        return m;
    }
};

// ------------------------------------------------------------------ 1. Bitazonosság

static void testBitExact() {
    std::printf("[1] Bitazonosság kikapcsolva, 0%%-on és csupa 0 dB-es sávokkal\n");
    const Vec xL = bandNoise(48000.0, 0.25, -18.0, 1);
    const Vec xR = bandNoise(48000.0, 0.25, -21.0, 2);

    auto runCheck = [&](const char* name, const Params& p, double sr) {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(sr);
        d->setParams(p);
        Vec L = xL, R = xR;
        for (size_t i = 0; i < L.size(); i += 333) {
            d->process(&L[i], &R[i], std::min<size_t>(333, L.size() - i));
        }
        const bool same = std::memcmp(L.data(), xL.data(), xL.size() * sizeof(float)) == 0 &&
                          std::memcmp(R.data(), xR.data(), xR.size() * sizeof(float)) == 0;
        CHECK(same && d->latency() == 0, "%s (%.0f Hz): bitre azonos, késés 0", name, sr);
    };

    // Kikapcsolva
    {
        Params p = makePreset(Preset::NightMovie);
        p.enabled = false;
        runCheck("kikapcsolva (3 sáv)", p, 48000.0);
    }
    // 0% mérték
    {
        Params p = makePreset(Preset::NightMovie);
        p.amountPct = 0.0f;
        runCheck("0%% mérték (3 sáv)", p, 48000.0);
    }
    // Minden sáv kikapcsolva (csupa 0 dB-es sáv)
    {
        Params p;
        p.enabled = true;
        p.bands = 4;
        p.amountPct = 65.0f;
        p.bandEnabled = { false, false, false, false };
        runCheck("minden sáv ki (4 sáv, 0 dB)", p, 48000.0);
    }
    // Bekapcsolva, de mind a 4 sáv az átlagán (±3 dB holtsávban -> minden sáv 0 dB-en marad)
    {
        Params p;
        p.enabled = true;
        p.bands = 4;
        p.amountPct = 65.0f;
        const size_t totalN = 48000 * 5;
        Vec s(totalN);
        const double amp = dbToAmp(-24.0) * kSqrt2;
        for (size_t i = 0; i < totalN; ++i) {
            const double t = static_cast<double>(i) / 48000.0;
            s[i] = static_cast<float>(amp * (std::sin(2.0 * kPi * 50.0 * t) +
                                             std::sin(2.0 * kPi * 390.0 * t) +
                                             std::sin(2.0 * kPi * 2240.0 * t) +
                                             std::sin(2.0 * kPi * 12000.0 * t)));
        }
        const auto d = std::make_unique<Dynamics>();
        d->prepare(48000.0);
        d->setParams(p);
        Vec L = s, R = s;
        // 4,5 s beállás, utána a maradék 0,5 s bitre azonos kell legyen
        const size_t warmN = 48000 * 4 + 24000;
        d->process(L.data(), R.data(), warmN);
        const Vec origTail(s.begin() + static_cast<ptrdiff_t>(warmN), s.end());
        Vec L2 = origTail, R2 = origTail;
        d->process(L2.data(), R2.data(), L2.size());
        const bool same = std::memcmp(L2.data(), origTail.data(), origTail.size() * sizeof(float)) == 0;
        CHECK(same, "4 sáv aktív, minden sáv 0 dB (állandó 4 sávos jel az átlagán): bitre azonos");
    }
    // Ellenpróba: bekapcsolva, dinamikus jelnél tényleg módosít
    {
        Params p = makePreset(Preset::NightMovie);
        const auto d = std::make_unique<Dynamics>();
        d->prepare(48000.0);
        d->setParams(p);
        Vec L = bandNoise(48000.0, 0.5, -27.0, 3);
        Vec hi = bandNoise(48000.0, 0.5, -10.0, 4);
        L.insert(L.end(), hi.begin(), hi.end());
        Vec R = L, orig = L;
        d->process(L.data(), R.data(), L.size());
        const bool changed = std::memcmp(L.data(), orig.data(), orig.size() * sizeof(float)) != 0;
        CHECK(changed, "ellenpróba: bekapcsolva módosítja a dinamikus jelet");
    }
}

// ------------------------------------------------------------------ 2. Szintgörbe

static void testCurve() {
    std::printf("[2] Szintgörbe a terv táblázatának pontjain (±0,3 dB)\n");
    static const double kInputs[7] = { -40, -30, -20, -10, 0, 10, 20 };
    static const double kAmounts[3] = { 0.25, 0.45, 0.65 };
    static const char* kNames[3] = { "Enyhe 25%%", "Közepes 45%%", "Erős 65%%" };
    static const double kWant[3][7] = {
        { +2.6, +6.1, +4.1, +1.7, 0.0, -1.7, -4.2 },
        { +3.5, +9.2, +6.8, +3.1, 0.0, -3.1, -7.2 },
        { +3.9, +10.8, +8.7, +4.3, 0.0, -4.5, -9.8 }
    };

    // 2a: közvetlen képletellenőrzés
    double worstFormula = 0.0;
    for (int a = 0; a < 3; ++a) {
        for (int i = 0; i < 7; ++i) {
            const double got = Dynamics::evalCurve(kInputs[i], 0.0, kAmounts[a], 12.0, 18.0, 45.0);
            const double err = std::fabs(got - kWant[a][i]);
            worstFormula = std::max(worstFormula, err);
        }
    }
    const double belowFloor = Dynamics::evalCurve(-46.0, 0.0, 0.65, 12.0, 18.0, 45.0);
    CHECK(worstFormula <= 0.1 && std::fabs(belowFloor) < 1e-9,
          "evalCurve 21 ponton: max eltérés %.3f dB, -46 dB-nél %.2f dB", worstFormula, belowFloor);

    // 2b: valódi Dynamics::process() a táblázat minden pontján
    constexpr double kSr = 48000.0;
    constexpr double kRefDb = -24.0;
    const Vec warmup = sineRms(kSr, 120.0, 1000.0, kRefDb);
    for (int a = 0; a < 3; ++a) {
        double worstProc = 0.0;
        for (int i = 0; i < 7; ++i) {
            const auto d = std::make_unique<Dynamics>();
            d->prepare(kSr);
            Params p;
            p.enabled = true;
            p.bands = 1;
            p.amountPct = static_cast<float>(kAmounts[a] * 100.0);
            p.attackMs = 15.0f;
            p.releaseMs = 350.0f;
            p.maxUpDb = 12.0f;
            p.maxDownDb = 18.0f;
            p.noiseFloorDb = 45.0f;
            p.sidechainHpHz = 100.0f;
            d->setParams(p);

            // Felvétel átlagának telítése -24 dBFS-re (120 s: a rövid próba nem húzza el)
            Vec wL = warmup, wR = warmup;
            d->process(wL.data(), wR.data(), wL.size());

            // Próbaszint: felfelé 2,2 s (release 350 ms -> >99,8%), lefelé 0,25 s (attack 15 ms -> >99,99%)
            const double dur = (kInputs[i] < 0.0) ? 2.2 : 0.25;
            const Vec x = sineRms(kSr, dur, 1000.0, kRefDb + kInputs[i]);
            Vec L = x, R = x;
            d->process(L.data(), R.data(), L.size());

            const size_t tail = static_cast<size_t>(kSr * 0.05);
            const double gainDb = rmsDb(L, L.size() - tail, L.size()) - rmsDb(x, x.size() - tail, x.size());
            const double err = std::fabs(gainDb - kWant[a][i]);
            worstProc = std::max(worstProc, err);
        }
        CHECK(worstProc <= 0.3, "%s (valódi process, 7 pont): max eltérés %.2f dB (határ ±0,3 dB)", kNames[a], worstProc);
    }
}

// ------------------------------------------------------------------ 3. Átlaghoz igazodás (-27 vs -11 dB)

static void testAdaptiveRef() {
    std::printf("[3] Ugyanaz az anyag -27 és -11 dB-es átlaggal (±0,5 dB)\n");
    constexpr double kSr = 48000.0;
    auto measureAt = [&](double baseDb) -> std::array<double, 3> {
        const Vec s0 = bandNoise(kSr, 8.0, baseDb, 11);
        const Vec s1 = bandNoise(kSr, 5.0, baseDb - 18.0, 12);
        const Vec s2 = bandNoise(kSr, 4.0, baseDb + 9.0, 13);
        Vec x;
        x.reserve(s0.size() + s1.size() + s2.size());
        x.insert(x.end(), s0.begin(), s0.end());
        x.insert(x.end(), s1.begin(), s1.end());
        x.insert(x.end(), s2.begin(), s2.end());

        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = 1;
        p.amountPct = 45.0f;
        p.sidechainHpHz = 100.0f;
        d->setParams(p);

        Vec L = x, R = x;
        d->process(L.data(), R.data(), L.size());

        const size_t b[4] = { 0, s0.size(), s0.size() + s1.size(), x.size() };
        std::array<double, 3> out{};
        for (int i = 0; i < 3; ++i) {
            const size_t from = b[i] + static_cast<size_t>(2.0 * kSr);
            const size_t to = b[i + 1] - 100;
            out[static_cast<size_t>(i)] = rmsDb(L, from, to) - rmsDb(x, from, to);
        }
        return out;
    };

    const auto a = measureAt(-27.0);
    const auto b = measureAt(-11.0);
    double maxDiff = 0.0;
    for (size_t i = 0; i < 3; ++i) maxDiff = std::max(maxDiff, std::fabs(a[i] - b[i]));
    CHECK(maxDiff <= 0.5,
          "-27 dB: %+.2f / %+.2f / %+.2f | -11 dB: %+.2f / %+.2f / %+.2f | max eltérés %.3f dB",
          a[0], a[1], a[2], b[0], b[1], b[2], maxDiff);

    // resetReference() ellenőrzése (új szám)
    const auto d = std::make_unique<Dynamics>();
    d->prepare(kSr);
    Params p;
    p.enabled = true;
    p.bands = 1;
    p.amountPct = 45.0f;
    d->setParams(p);
    Vec loud = bandNoise(kSr, 2.0, -10.0, 21), loudR = loud;
    d->process(loud.data(), loudR.data(), loud.size());
    const float refBefore = d->meter().refDb;
    d->resetReference();
    const float refAfterReset = d->meter().refDb;
    Vec quiet = bandNoise(kSr, 1.0, -32.0, 22), quietR = quiet;
    d->process(quiet.data(), quietR.data(), quiet.size());
    const float refNewSong = d->meter().refDb;
    CHECK(std::fabs(refBefore + 10.0f) < 1.0f && std::fabs(refAfterReset + 23.0f) < 0.1f &&
              std::fabs(refNewSong + 32.0f) < 1.0f,
          "resetReference: %.1f -> %.1f -> új szám %.1f dB", refBefore, refAfterReset, refNewSong);
}

// ------------------------------------------------------------------ 4. 25 dB-es ugrás

static void testTransients() {
    std::printf("[4] 25 dB-es ugrás (90%% visszavétel <= 60 ms, visszatérés 0,5–1,5 s)\n");
    constexpr double kSr = 48000.0;
    const Vec s0 = bandNoise(kSr, 8.0, -27.0, 31);
    const Vec s1 = bandNoise(kSr, 4.0, -42.0, 32);
    const Vec s2 = bandNoise(kSr, 3.0, -17.0, 33);
    const Vec s3 = bandNoise(kSr, 4.0, -42.0, 34);
    Vec x;
    x.reserve(s0.size() + s1.size() + s2.size() + s3.size());
    x.insert(x.end(), s0.begin(), s0.end());
    x.insert(x.end(), s1.begin(), s1.end());
    x.insert(x.end(), s2.begin(), s2.end());
    x.insert(x.end(), s3.begin(), s3.end());

    const auto d = std::make_unique<Dynamics>();
    d->prepare(kSr);
    Params p;
    p.enabled = true;
    p.bands = 1;
    p.amountPct = 65.0f;
    p.attackMs = 15.0f;
    p.releaseMs = 350.0f;
    p.sidechainHpHz = 100.0f;
    d->setParams(p);

    Vec L = x, R = x;
    const size_t nSteps = x.size() / 16;
    std::vector<double> gTrace(nSteps);
    for (size_t s = 0; s < nSteps; ++s) {
        d->process(&L[s * 16], &R[s * 16], 16);
        gTrace[s] = d->meter().bandGainDb[0];
    }

    const size_t t0 = static_cast<size_t>(12.0 * kSr) / 16;
    const size_t t1 = static_cast<size_t>(15.0 * kSr) / 16;
    const double before = gTrace[t0 - 10];
    double afterSum = 0.0;
    for (size_t s = t1 - 320; s < t1 - 10; ++s) afterSum += gTrace[s];
    const double after = afterSum / 310.0;

    double backSum = 0.0;
    const size_t bFrom = t1 + static_cast<size_t>(2.0 * kSr) / 16;
    const size_t bTo = nSteps - 20;
    for (size_t s = bFrom; s < bTo; ++s) backSum += gTrace[s];
    const double back = backSum / static_cast<double>(bTo - bFrom);

    size_t hitStep = t1 - t0;
    for (size_t s = t0; s < t1; ++s) {
        if (gTrace[s] < after + 0.1 * (before - after)) {
            hitStep = s - t0;
            break;
        }
    }
    size_t retStep = nSteps - t1;
    for (size_t s = t1; s < nSteps; ++s) {
        if (gTrace[s] > back - 0.1 * (back - after)) {
            retStep = s - t1;
            break;
        }
    }
    const double hitMs = static_cast<double>(hitStep * 16) / kSr * 1000.0;
    const double retMs = static_cast<double>(retStep * 16) / kSr * 1000.0;
    CHECK(hitMs <= 60.0 && retMs >= 500.0 && retMs <= 1500.0,
          "erősítés %+.1f -> %+.1f -> %+.1f dB | 90%% visszavétel %.1f ms | visszatérés %.0f ms",
          before, after, back, hitMs, retMs);
}

// ------------------------------------------------------------------ 5. Sztereó kép

static void testStereo() {
    std::printf("[5] Sztereó: 12 dB-es oldalkülönbség megmarad (±0,05 dB)\n");
    constexpr double kSr = 48000.0;
    const Vec L0 = bandNoise(kSr, 6.0, -12.0, 41);
    const Vec R0 = bandNoise(kSr, 6.0, -24.0, 42);
    const size_t qFrom = static_cast<size_t>(2.0 * kSr);
    const size_t qTo = static_cast<size_t>(5.0 * kSr);
    const double origDiff = rmsDb(L0, qFrom, qTo) - rmsDb(R0, qFrom, qTo);

    for (int bands : { 1, 3 }) {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = bands;
        p.amountPct = 65.0f;
        d->setParams(p);
        Vec L = L0, R = R0;
        d->process(L.data(), R.data(), L.size());
        const double outDiff = rmsDb(L, qFrom, qTo) - rmsDb(R, qFrom, qTo);
        CHECK(std::fabs(outDiff - origDiff) <= 0.05,
              "%d sáv: eredeti %.2f dB, kimenet %.2f dB (eltérés %+.4f dB)",
              bands, origDiff, outDiff, outDiff - origDiff);
    }
}

// ------------------------------------------------------------------ 6. Sávok (TPT mozgó polcok)

/** Impulzusválasz + DFT a valódi ShelfBank osztályon adott frekvencián. */
static double shelfBankMagDb(const ShelfBank& initBank, double sr, double freqHz) {
    ShelfBank bank = initBank;
    bank.clear();
    const size_t n = static_cast<size_t>(std::min(sr, 48000.0));
    std::complex<double> acc(0.0, 0.0);
    const double w = -2.0 * kPi * freqHz / sr;
    for (size_t i = 0; i < n; ++i) {
        double l = (i == 0) ? 1.0 : 0.0;
        double r = 0.0;
        bank.processSample(l, r);
        acc += l * std::polar(1.0, w * static_cast<double>(i));
    }
    return ampToDb(std::abs(acc));
}

static void testBands() {
    std::printf("[6] Sávok: sávközép (±0,7 dB) és kiugrás (<= 0,3 dB)\n");
    constexpr double kSr = 48000.0;
    const std::array<float, 3> xo = { 150.0f, 1000.0f, 5000.0f };

    // A proba.py 4 kombinációja
    const std::array<std::array<double, 4>, 4> cases = {{
        { 0.0, 0.0, 0.0, 0.0 },
        { -6.0, -6.0, -6.0, -6.0 },
        { -9.0, 0.0, 0.0, 0.0 },
        { -8.0, -2.0, +3.0, -4.0 }
    }};

    double worstOver = 0.0;
    for (const auto& g : cases) {
        ShelfBank bank;
        bank.setImmediate(4, xo, kSr, g);
        const double lo = *std::min_element(g.begin(), g.end());
        const double hi = *std::max_element(g.begin(), g.end());
        double overHi = 0.0, overLo = 0.0;
        // 160 logaritmikusan elosztott frekvencia 20 Hz – 20 kHz között
        for (int k = 0; k <= 160; ++k) {
            const double f = 20.0 * std::pow(1000.0, static_cast<double>(k) / 160.0);
            const double m = shelfBankMagDb(bank, kSr, f);
            overHi = std::max(overHi, m - hi);
            overLo = std::max(overLo, lo - m);
        }
        worstOver = std::max({ worstOver, overHi, overLo });
        CHECK(overHi <= 0.3 && overLo <= 0.3,
              "4 sáv [%.0f, %.0f, %.0f, %.0f]: kilógás fel %.3f dB / le %.3f dB (határ 0,3 dB)",
              g[0], g[1], g[2], g[3], overHi, overLo);
    }

    // Sávközepek ellenőrzése a [-8, -2, +3, -4] kombináción
    {
        const std::array<double, 4> g = { -8.0, -2.0, +3.0, -4.0 };
        const double mids[4] = { 50.0, 390.0, 2240.0, 12000.0 };
        ShelfBank bank;
        bank.setImmediate(4, xo, kSr, g);
        double maxMidErr = 0.0;
        double got[4]{};
        for (int b = 0; b < 4; ++b) {
            got[b] = shelfBankMagDb(bank, kSr, mids[b]);
            maxMidErr = std::max(maxMidErr, std::fabs(got[b] - g[static_cast<size_t>(b)]));
        }
        CHECK(maxMidErr <= 0.7,
              "sávközepek (50/390/2240/12000 Hz): %+.2f / %+.2f / %+.2f / %+.2f dB (max hiba %.2f dB, határ 0,7)",
              got[0], got[1], got[2], got[3], maxMidErr);
    }

    // 3 sáv ellenőrzése (Esti film határok: 160 / 2500 Hz)
    {
        const std::array<float, 3> xo3 = { 160.0f, 2500.0f, 6000.0f };
        const std::array<double, 4> g3 = { -9.0, +4.0, -3.0, 0.0 };
        const double mids3[3] = { 55.0, 630.0, 10000.0 };
        ShelfBank bank;
        bank.setImmediate(3, xo3, kSr, g3);
        double maxErr = 0.0, over = 0.0;
        for (int b = 0; b < 3; ++b) {
            maxErr = std::max(maxErr, std::fabs(shelfBankMagDb(bank, kSr, mids3[b]) - g3[static_cast<size_t>(b)]));
        }
        for (int k = 0; k <= 120; ++k) {
            const double f = 20.0 * std::pow(1000.0, static_cast<double>(k) / 120.0);
            const double m = shelfBankMagDb(bank, kSr, f);
            over = std::max({ over, m - 4.0, -9.0 - m });
        }
        CHECK(maxErr <= 0.7 && over <= 0.3,
              "3 sáv [-9, +4, -3]: sávközép max hiba %.2f dB, kilógás %.3f dB", maxErr, over);
    }
}

// ------------------------------------------------------------------ 7. Gyors erősítésmozgás zöreje (16 vs 32)

static void testModulationNoise() {
    std::printf("[7] Gyors erősítésmozgás zöreje: 1 kHz szinusz + gyorsan mozgó mélysáv (16 vs 32 minta)\n");
    constexpr double kSr = 48000.0;
    const size_t nWarm = static_cast<size_t>(kSr * 2.0);
    const size_t nMeas = static_cast<size_t>(kSr * 2.0);

    auto measureNoise = [&](size_t step, double& gainSwingDb, double& stepBandPeakDb, int bands = 3) -> double {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        d->setStepSamples(step);
        Params p;
        p.enabled = true;
        p.bands = bands;
        p.xoverHz = { 150.0f, 2500.0f, 6000.0f };
        p.amountPct = 75.0f;
        p.bandAmountPct = { 100.0f, 100.0f, 100.0f, 100.0f };
        p.attackMs = 5.0f;
        p.releaseMs = 60.0f;
        p.sidechainHpHz = 0.0f;
        d->setParams(p);

        // Bemelegítés: -18 dBFS 1 kHz + -24 dBFS 60 Hz (így az 1 kHz a középső sáv átlagán áll)
        Vec wL(nWarm), wR(nWarm);
        for (size_t i = 0; i < nWarm; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const float v = static_cast<float>(dbToAmp(-18.0) * kSqrt2 * std::sin(2.0 * kPi * 1000.0 * t) +
                                               dbToAmp(-24.0) * kSqrt2 * std::sin(2.0 * kPi * 60.0 * t));
            wL[i] = wR[i] = v;
        }
        d->process(wL.data(), wR.data(), wL.size());

        // Mérés: állandó -18 dBFS 1 kHz + gyorsan (10 Hz-es burkolóval) erősödő-csökkenő 60 Hz (-40 .. -4 dBFS)
        Vec L(nMeas), R(nMeas);
        for (size_t i = 0; i < nMeas; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const double mod = 0.5 * (1.0 - std::cos(2.0 * kPi * 10.0 * t)); // 0..1 sima 10 Hz
            const double bassDb = -40.0 + 36.0 * mod;
            const float v = static_cast<float>(dbToAmp(-18.0) * kSqrt2 * std::sin(2.0 * kPi * 1000.0 * t) +
                                               dbToAmp(bassDb) * kSqrt2 * std::sin(2.0 * kPi * 60.0 * t));
            L[i] = R[i] = v;
        }

        double gMin = 100.0, gMax = -100.0;
        for (size_t i = 0; i < nMeas; i += step) {
            const size_t m = std::min(step, nMeas - i);
            d->process(&L[i], &R[i], m);
            const double g0 = d->meter().bandGainDb[0];
            if (i > nMeas / 4) {
                gMin = std::min(gMin, g0);
                gMax = std::max(gMax, g0);
            }
        }
        gainSwingDb = gMax - gMin;

        // Spektrum: az 1 kHz-hez képest az új összetevők 300..950 Hz és 1050..20000 Hz között,
        // valamint külön a lépésköz-frekvencia (fs/step ± 1 kHz) körüli zörej
        const Spectrum sp(L, kSr, nMeas / 4);
        const double f1 = sp.peak(990.0, 1010.0);
        const double spur = std::max(sp.peak(300.0, 950.0), sp.peak(1050.0, 20000.0)) - f1;
        const double fStep = kSr / static_cast<double>(step); // 3000 Hz (16) vagy 1500 Hz (32)
        stepBandPeakDb = std::max(sp.peak(fStep - 1100.0, fStep - 900.0), sp.peak(fStep + 900.0, fStep + 1100.0)) - f1;
        return spur;
    };

    double swing16 = 0.0, step16 = 0.0;
    double swing32 = 0.0, step32 = 0.0;
    const double spur16 = measureNoise(16, swing16, step16);
    const double spur32 = measureNoise(32, swing32, step32);

    std::printf("         16 minta: mélysáv mozgás %.1f dB | legnagyobb új összetevő %.1f dB | lépésköz-oldalsáv (3 kHz±1 kHz) %.1f dB\n",
                swing16, spur16, step16);
    std::printf("         32 minta: mélysáv mozgás %.1f dB | legnagyobb új összetevő %.1f dB | lépésköz-oldalsáv (1,5 kHz±1 kHz) %.1f dB\n",
                swing32, spur32, step32);
    // Három sávnál a mély csak a többivel együtt mozoghat (kBandSpreadDb), ezért a nagy mozgást az egyben szabályozás méri
    double swing1 = 0.0, step1 = 0.0;
    const double spur1 = measureNoise(16, swing1, step1, 1);
    CHECK(swing16 > 2.0 && spur16 < -50.0 && spur32 < -50.0 && swing1 > 3.0 && step1 < -70.0,
          "gyors mozgás zöreje: 3 sáv (16 / 32 minta) %.1f / %.1f dB, a mély lengése %.1f dB; egyben %.1f dB-es lengésnél a lépésköz oldalsávja %.1f dB (minden új összetevő %.1f)",
          spur16, spur32, swing16, swing1, step1, spur1);
}

// ------------------------------------------------------------------ 8. 40 Hz torzítás

static void testLowFreqDistortion() {
    std::printf("[8] 40 Hz torzítása erős beállításnál (<= -60 dB)\n");
    constexpr double kSr = 48000.0;

    auto measureThd40 = [&](float scHpHz, double& avgGainDb) -> double {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = 1;
        p.amountPct = 65.0f;
        p.attackMs = 15.0f;
        p.releaseMs = 350.0f;
        p.sidechainHpHz = scHpHz;
        d->setParams(p);

        // Referencia beállítása -24 dBFS-re (60 s bemelegítés 1 kHz-en)
        Vec wL = sineRms(kSr, 60.0, 1000.0, -24.0);
        Vec wR = wL;
        d->process(wL.data(), wR.data(), wL.size());

        // 40 Hz szinusz -12 dBFS RMS (+12 dB az átlag fölött -> erős visszavétel)
        Vec L = sineRms(kSr, 4.0, 40.0, -12.0);
        Vec R = L;
        d->process(L.data(), R.data(), L.size());
        avgGainDb = d->meter().bandGainDb[0];

        const Spectrum sp(L, kSr, static_cast<size_t>(kSr * 2.0));
        const double f1 = sp.peak(37.0, 43.0);
        double hSq = 0.0;
        for (int m = 2; m <= 7; ++m) {
            const double hk = sp.peak(40.0 * m - 3.0, 40.0 * m + 3.0);
            hSq += std::pow(dbToAmp(hk), 2);
        }
        return 10.0 * std::log10(hSq + 1e-30) - f1;
    };

    double g100 = 0.0, g0 = 0.0;
    const double thd100 = measureThd40(100.0f, g100);
    const double thd0 = measureThd40(0.0f, g0);
    CHECK(thd100 <= -60.0 && thd0 <= -60.0,
          "40 Hz THD: 100 Hz SC-HP %.1f dB (erősítés %+.1f dB) | SC-HP nélkül %.1f dB (erősítés %+.1f dB)",
          thd100, g100, thd0, g0);
}

// ------------------------------------------------------------------ 9. Szélsőséges jelek, blokkméret, kattanás

static void testEdgeCasesAndBlocks() {
    std::printf("[9] Csend, NaN, végtelen, nagy jel, blokkméret-függetlenség és kattanás\n");
    constexpr double kSr = 48000.0;

    // 9a: Csend, NaN, +Inf, -Inf, nagyon nagy jel -> minden kimenet véges
    {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        d->setParams(makePreset(Preset::NightMovie));

        Vec L(16384, 0.0f), R(16384, 0.0f);
        L[100] = std::numeric_limits<float>::quiet_NaN();
        R[101] = std::numeric_limits<float>::infinity();
        L[102] = -std::numeric_limits<float>::infinity();
        L[200] = 1e6f;
        R[200] = -1e6f;
        for (size_t i = 500; i < 4000; ++i) {
            L[i] = R[i] = static_cast<float>(0.1 * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / kSr));
        }
        d->process(L.data(), R.data(), L.size());
        bool allFinite = true;
        for (size_t i = 0; i < L.size(); ++i) {
            if (!std::isfinite(L[i]) || !std::isfinite(R[i])) allFinite = false;
        }
        CHECK(allFinite, "csend, NaN, ±Inf, 1e6 jel: minden kimeneti minta véges");
    }

    // 9b: Blokkméret-függetlenség (1, 7, 16, 333, 8192 minta -> bitre azonos)
    for (int bands : { 1, 3, 4 }) {
        const Vec xL = bandNoise(kSr, 0.35, -16.0, 51);
        const Vec xR = bandNoise(kSr, 0.35, -22.0, 52);
        Params p;
        p.enabled = true;
        p.bands = bands;
        p.amountPct = 65.0f;

        auto runBlk = [&](size_t blk) -> Vec {
            const auto d = std::make_unique<Dynamics>();
            d->prepare(kSr);
            d->setParams(p);
            Vec L = xL, R = xR;
            for (size_t i = 0; i < L.size(); i += blk) {
                d->process(&L[i], &R[i], std::min(blk, L.size() - i));
            }
            return L;
        };

        const Vec ref = runBlk(8192);
        bool same = true;
        for (size_t blk : { size_t{ 1 }, size_t{ 7 }, size_t{ 16 }, size_t{ 333 } }) {
            const Vec cur = runBlk(blk);
            if (std::memcmp(ref.data(), cur.data(), ref.size() * sizeof(float)) != 0) same = false;
        }
        CHECK(same, "%d sáv: 1 / 7 / 16 / 333 / 8192 mintás blokkal bitre azonos", bands);
    }

    // 9c: sanitizeParams NaN / Inf / határértékek
    {
        Params bad;
        bad.enabled = true;
        bad.amountPct = std::numeric_limits<float>::quiet_NaN();
        bad.bands = 99;
        bad.xoverHz = { 9000.0f, 100.0f, std::numeric_limits<float>::infinity() };
        bad.bandAmountPct = { -5.0f, 250.0f, std::numeric_limits<float>::quiet_NaN(), 50.0f };
        bad.attackMs = -10.0f;
        bad.releaseMs = 1e9f;
        bad.maxUpDb = -3.0f;
        bad.maxDownDb = 999.0f;
        bad.noiseFloorDb = 1.0f;
        bad.sidechainHpHz = std::numeric_limits<float>::quiet_NaN();

        const Params s = sanitizeParams(bad);
        const bool asc = s.xoverHz[0] < s.xoverHz[1] && s.xoverHz[1] < s.xoverHz[2];
        CHECK(std::isfinite(s.amountPct) && s.bands == 4 && asc &&
                  s.bandAmountPct[0] == 0.0f && s.bandAmountPct[1] == 100.0f &&
                  s.attackMs == 1.0f && s.releaseMs == 3000.0f &&
                  s.maxUpDb == 0.0f && s.maxDownDb == 36.0f &&
                  s.noiseFloorDb == 20.0f && std::isfinite(s.sidechainHpHz),
              "sanitizeParams: NaN/Inf/határok megfogva (xover %.0f/%.0f/%.0f Hz)",
              s.xoverHz[0], s.xoverHz[1], s.xoverHz[2]);
    }

    // 9d: Kattanásmentesség be/kikapcsolásnál, sávszám- és mértékváltásnál (8 kHz fölötti csúcs 1 kHz-es szinuszon)
    {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Vec L = sineRms(kSr, 2.5, 1000.0, -12.0);
        Vec R = L;
        Params p;
        p.enabled = false;
        p.bands = 1;
        p.amountPct = 65.0f;
        d->setParams(p);

        const size_t blk = 480;
        for (size_t i = 0; i < L.size(); i += blk) {
            if (i == 24000) { p.enabled = true; d->setParams(p); }              // bekapcsolás
            if (i == 48000) { p.bands = 3; d->setParams(p); }                   // 1 -> 3 sáv
            if (i == 72000) { p.amountPct = 20.0f; d->setParams(p); }           // mértékváltás
            if (i == 96000) { p.enabled = false; d->setParams(p); }             // kikapcsolás
            d->process(&L[i], &R[i], std::min(blk, L.size() - i));
        }
        // 8 kHz-es 4. rendű HPF a kattanás méréséhez
        Biquad2Ch hp1, hp2;
        hp1.highpass(8000.0, kSr, kInvSqrt2);
        hp2.highpass(8000.0, kSr, kInvSqrt2);
        double maxClick = 0.0;
        for (size_t i = 0; i < L.size(); ++i) {
            const double v = hp2.step(0, hp1.step(0, L[i]));
            if (i >= 12000) maxClick = std::max(maxClick, std::fabs(v));
        }
        const double clickDb = ampToDb(maxClick);
        CHECK(clickDb < -60.0, "be/ki, 1->3 sáv, mértékváltás: 8 kHz fölötti kattanáscsúcs %.1f dBFS", clickDb);
    }
}

// ------------------------------------------------------------------ 10. Mintavételi frekvenciák

static void testSampleRates() {
    std::printf("[10] Mintavétel: 44,1 / 48 / 96 / 192 / 384 kHz azonos viselkedés\n");
    static const double kRates[5] = { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 };

    auto runRate = [](double sr) -> std::array<double, 2> {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(sr);
        Params p;
        p.enabled = true;
        p.bands = 1;
        p.amountPct = 45.0f;
        p.sidechainHpHz = 100.0f;
        d->setParams(p);

        const Vec s0 = sineRms(sr, 4.0, 1000.0, -24.0);
        const Vec s1 = sineRms(sr, 2.0, 1000.0, -42.0); // -18 dB
        const Vec s2 = sineRms(sr, 0.5, 1000.0, -14.0); // +10 dB
        Vec x;
        x.reserve(s0.size() + s1.size() + s2.size());
        x.insert(x.end(), s0.begin(), s0.end());
        x.insert(x.end(), s1.begin(), s1.end());
        x.insert(x.end(), s2.begin(), s2.end());

        Vec L = x, R = x;
        d->process(L.data(), R.data(), L.size());

        const size_t tail = static_cast<size_t>(sr * 0.1);
        const size_t e1 = s0.size() + s1.size();
        const size_t e2 = x.size();
        const double gQuiet = rmsDb(L, e1 - tail, e1) - rmsDb(x, e1 - tail, e1);
        const double gLoud = rmsDb(L, e2 - tail, e2) - rmsDb(x, e2 - tail, e2);
        return { gQuiet, gLoud };
    };

    const auto ref = runRate(48000.0);
    double maxErr = 0.0;
    for (double sr : kRates) {
        const auto cur = runRate(sr);
        const double e = std::max(std::fabs(cur[0] - ref[0]), std::fabs(cur[1] - ref[1]));
        maxErr = std::max(maxErr, e);

        // 4 sávos polcok sávközepei ezen a rátán is
        const std::array<float, 3> xo = { 150.0f, 1000.0f, 5000.0f };
        const std::array<double, 4> g = { -8.0, -2.0, +3.0, -4.0 };
        const double mids[4] = { 50.0, 390.0, 2240.0, 12000.0 };
        ShelfBank bank;
        bank.setImmediate(4, xo, sr, g);
        double shelfErr = 0.0;
        for (int b = 0; b < 4; ++b) {
            shelfErr = std::max(shelfErr, std::fabs(shelfBankMagDb(bank, sr, mids[b]) - g[static_cast<size_t>(b)]));
        }
        CHECK(e <= 0.3 && shelfErr <= 0.7,
              "%.0f Hz: halk %+.2f / hangos %+.2f dB (eltérés 48 kHz-től %.2f dB) | polcok max hiba %.2f dB",
              sr, cur[0], cur[1], e, shelfErr);
    }
}

// ------------------------------------------------------------------ 11. Zero allocation & presetek

static void testZeroAllocAndPresets() {
    std::printf("[11] Foglalás a process() alatt: 0 (és kész beállítások ellenőrzése)\n");
    const auto d = std::make_unique<Dynamics>();
    d->prepare(48000.0);
    Vec L = bandNoise(48000.0, 0.5, -18.0, 71);
    Vec R = bandNoise(48000.0, 0.5, -20.0, 72);

    const Params presets[3] = {
        makePreset(Preset::NightMovie),
        makePreset(Preset::BackgroundMusic),
        makePreset(Preset::NoisyPlace)
    };

    const long before = g_allocs.load(std::memory_order_relaxed);
    for (int step = 0; step < 30; ++step) {
        d->setParams(presets[step % 3]);
        if (step == 10) d->resetReference();
        if (step == 20) {
            Params off = presets[0];
            off.enabled = false;
            d->setParams(off);
        }
        d->process(&L[static_cast<size_t>(step) * 512], &R[static_cast<size_t>(step) * 512], 512);
        const MeterData m = d->meter();
        (void)m;
    }
    const long diff = g_allocs.load(std::memory_order_relaxed) - before;
    CHECK(diff == 0, "30 ciklus (setParams, resetReference, process, meter): %ld foglalás", diff);

    // Kész beállítások érvényessége
    const Params nm = makePreset(Preset::NightMovie);
    const Params bg = makePreset(Preset::BackgroundMusic);
    const Params np = makePreset(Preset::NoisyPlace);
    CHECK(nm.bands == 1 && nm.amountPct == 65.0f && nm.sidechainHpHz == 0.0f && nm.bandAmountPct[0] == 100.0f &&
              bg.bands == 1 && bg.sidechainHpHz == 100.0f && bg.amountPct == 25.0f &&
              np.bands == 3 && np.maxUpDb > nm.maxUpDb,
          "kész beállítások: Esti film (egyben, 0 Hz SC), Háttérzene (1 sáv, 100 Hz SC), Zajos hely (3 sáv, emelő)");
}

// ------------------------------------------------------------------ 12. Beragadó átlag (javító kör 1.)

static void testStickyRefUnlock() {
    std::printf("[12] Beragadó átlag: 15 s után áttérés, 10 s halk jelenet nem húzza le, 0,5 s esemény nem nulláz\n");
    constexpr double kSr = 48000.0;

    // (a) -10 dB -> -32 dB nullázás nélkül: 35 s után <= 1,5 dB-re, közben az erősítés nem ugrik
    {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = 1;
        p.amountPct = 45.0f;
        p.sidechainHpHz = 100.0f;
        d->setParams(p);

        Vec loud = bandNoise(kSr, 5.0, -10.0, 81), loudR = loud;
        d->process(loud.data(), loudR.data(), loud.size());
        const float refStart = d->meter().refDb;

        Vec quiet = bandNoise(kSr, 35.0, -32.0, 82), quietR = quiet;
        double maxGainJump = 0.0;
        double prevGain = d->meter().bandGainDb[0];
        const size_t blk = 16;
        for (size_t i = 0; i < quiet.size(); i += blk) {
            const size_t m = std::min(blk, quiet.size() - i);
            d->process(&quiet[i], &quietR[i], m);
            const double g = d->meter().bandGainDb[0];
            if (i >= static_cast<size_t>(14.0 * kSr)) {
                maxGainJump = std::max(maxGainJump, std::fabs(g - prevGain));
            }
            prevGain = g;
        }
        const float refEnd = d->meter().refDb;
        const float bandRefEnd = d->meter().bandRefDb[0];
        CHECK(std::fabs(refEnd + 32.0f) <= 1.5f && std::fabs(bandRefEnd + 32.0f) <= 1.5f && maxGainJump < 0.05,
              "(a) -10 -> -32 dB (35 s): ref %.1f -> %.2f dB (sáv %.2f), max lépés-ugrás %.4f dB",
              refStart, refEnd, bandRefEnd, maxGainJump);
    }

    // (b) 10 s-os, 20 dB-lel halkabb jelenet: az átlag <= 0,5 dB-t változik
    {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = 1;
        p.amountPct = 45.0f;
        d->setParams(p);

        Vec loud = bandNoise(kSr, 8.0, -12.0, 83), loudR = loud;
        d->process(loud.data(), loudR.data(), loud.size());
        const float refBefore = d->meter().refDb;

        Vec scene = bandNoise(kSr, 10.0, -32.0, 84), sceneR = scene;
        d->process(scene.data(), sceneR.data(), scene.size());
        const float refAfter = d->meter().refDb;
        CHECK(std::fabs(refAfter - refBefore) <= 0.5f,
              "(b) 10 s halk jelenet (-20 dB): ref %.2f -> %.2f dB (eltérés %.3f dB, határ 0,5)",
              refBefore, refAfter, std::fabs(refAfter - refBefore));
    }

    // (c) -10 -> -32 dB közben 0,5 s-os hangos (-10 dB) esemény 7 s-nál: nem indítja újra a 15 s-ot
    {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = 3; // többsávoson is ellenőrizzük (szélessávú + sávonkénti ref)
        p.amountPct = 55.0f;
        d->setParams(p);

        Vec loud = bandNoise(kSr, 5.0, -10.0, 85), loudR = loud;
        d->process(loud.data(), loudR.data(), loud.size());

        Vec q1 = bandNoise(kSr, 7.0, -32.0, 86), q1R = q1;
        Vec burst = bandNoise(kSr, 0.5, -10.0, 87), burstR = burst;
        Vec q2 = bandNoise(kSr, 27.5, -32.0, 88), q2R = q2;
        d->process(q1.data(), q1R.data(), q1.size());
        d->process(burst.data(), burstR.data(), burst.size());
        d->process(q2.data(), q2R.data(), q2.size());
        const MeterData m = d->meter();
        // Szélessávú ref -32 dB-hez, középsáv (150-1000 Hz) ref a saját új bemeneti szintjéhez közelít
        CHECK(std::fabs(m.refDb + 32.0f) <= 1.5f && std::fabs(m.bandRefDb[1] - m.bandInputDb[1]) <= 1.5f,
              "(c) 0,5 s hangos eseménnyel (35 s, 3 sáv): széles ref %.2f dB, középsáv ref %.2f dB (be %.2f dB)",
              m.refDb, m.bandRefDb[1], m.bandInputDb[1]);
    }
}

// ------------------------------------------------------------------ 13. Sávhatár húzása (javító kör 2.)

/** 8. rendű 8 kHz-es Butterworth felüláteresztő csúcsa (az 1 kHz-et <-140 dB-re csillapítja). */
static double hfPeak8k(const Vec& x, double sr, size_t from) {
    Biquad2Ch hp[4];
    for (int k = 0; k < 4; ++k) {
        const double q = 1.0 / (2.0 * std::cos(kPi * (2.0 * k + 1.0) / 16.0));
        hp[k].highpass(8000.0, sr, q);
    }
    double m = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        double v = x[i];
        for (auto& f : hp) v = f.step(0, v);
        if (i >= from) m = std::max(m, std::fabs(v));
    }
    return ampToDb(m);
}

static void testXoverSweep() {
    std::printf("[13] Sávhatár húzása: 1 kHz szinusz, sávok -9 / +4 / -3 dB (8 kHz fölötti kattanás)\n");
    constexpr double kSr = 48000.0;
    const std::array<double, 4> gains = { -9.0, +4.0, -3.0, 0.0 };

    auto measureSweep = [&](int steps, bool useGlide) -> double {
        ShelfBank bank;
        std::array<float, 3> xo = { 150.0f, 2500.0f, 6000.0f };
        std::array<float, 3> curXo = xo;
        bank.setImmediate(3, curXo, kSr, gains);

        const Vec in = sineRms(kSr, 2.0, 1000.0, -12.0);
        Vec out(in.size(), 0.0f);
        const size_t tStart1 = 24000;  // 0,5 s: 150 -> 400 Hz
        const size_t tStart2 = 57600;  // 1,2 s: 2500 -> 1200 Hz
        const size_t stepGap = (steps > 1) ? (12000 / static_cast<size_t>(steps)) : 1; // 0,25 s alatt 50 lépés

        for (size_t i = 0; i < in.size(); ++i) {
            if (steps == 1) {
                if (i == tStart1) xo[0] = 400.0f;
                if (i == tStart2) xo[1] = 1200.0f;
            } else {
                if (i >= tStart1 && i < tStart1 + stepGap * static_cast<size_t>(steps) && (i - tStart1) % stepGap == 0) {
                    const double frac = static_cast<double>((i - tStart1) / stepGap + 1) / static_cast<double>(steps);
                    xo[0] = static_cast<float>(150.0 * std::pow(400.0 / 150.0, frac));
                }
                if (i >= tStart2 && i < tStart2 + stepGap * static_cast<size_t>(steps) && (i - tStart2) % stepGap == 0) {
                    const double frac = static_cast<double>((i - tStart2) / stepGap + 1) / static_cast<double>(steps);
                    xo[1] = static_cast<float>(2500.0 * std::pow(1200.0 / 2500.0, frac));
                }
            }

            if (i % 16 == 0) {
                if (useGlide) {
                    for (size_t s = 0; s < 2; ++s) {
                        curXo[s] = static_cast<float>(Dynamics::glideXover(curXo[s], xo[s], 16.0 / kSr));
                    }
                } else {
                    curXo = xo;
                }
                bank.setRamp(curXo, kSr, gains, 16);
            }
            double l = in[i], r = in[i];
            bank.processSample(l, r);
            out[i] = static_cast<float>(l);
        }
        return hfPeak8k(out, kSr, 12000);
    };

    const double jump1 = measureSweep(1, false);
    const double jump50 = measureSweep(50, false);
    const double glide1 = measureSweep(1, true);
    const double glide50 = measureSweep(50, true);
    std::printf("         csúszás nélkül: 1 lépés %.1f dBFS | 50 lépés %.1f dBFS\n", jump1, jump50);
    std::printf("         4 oktáv/s csúszással: 1 lépés %.1f dBFS | 50 lépés %.1f dBFS\n", glide1, glide50);
    CHECK(glide1 < -80.0 && glide50 < -80.0,
          "sávhatár húzás (8 kHz fölött): csúszás nélkül %.1f / %.1f dBFS | 4 okt/s csúszással %.1f / %.1f dBFS",
          jump1, jump50, glide1, glide50);

    // Valódi Dynamics::process() ellenőrzése: 1 lépéses setParams sávhatárváltás simán csúszik
    {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true;
        p.bands = 3;
        p.xoverHz = { 150.0f, 2500.0f, 6000.0f };
        p.amountPct = 65.0f;
        d->setParams(p);
        Vec L = sineRms(kSr, 1.5, 1000.0, -12.0), R = L;
        for (size_t i = 0; i < L.size(); i += 480) {
            if (i == 24000) {
                p.xoverHz = { 400.0f, 1200.0f, 6000.0f };
                d->setParams(p);
            }
            d->process(&L[i], &R[i], std::min<size_t>(480, L.size() - i));
        }
        const double dynClick = hfPeak8k(L, kSr, 12000);
        const auto finXo = d->currentXoverHz();
        CHECK(dynClick < -80.0 && std::fabs(finXo[0] - 400.0f) < 0.1f && std::fabs(finXo[1] - 1200.0f) < 0.1f,
              "valódi Dynamics sávhatár-csúszás (150->400, 2500->1200 Hz): 8 kHz fölött %.1f dBFS, végérték %.0f/%.0f Hz",
              dynClick, finXo[0], finXo[1]);
    }
}

/** 3 és 4 sávnál a sávok együtt mozognak: mély lökések alatt sem csúsznak szét, és a hangszín nem hullámzik. */
static void testBandsTogether() {
    std::printf("[13c] A sávok összehangolt mozgása (közép -26 dBFS, 4 s-onként 1,2 s-os mély lökés -8 dBFS)\n");
    constexpr double kSr = 48000.0;
    const size_t n = static_cast<size_t>(20.0 * kSr);
    Vec x = bandNoise(kSr, 20.0, -26.0, 5);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kSr, u = std::fmod(t, 4.0);
        const double env = t > 6.0 ? std::clamp(std::min((u - 2.4) / 0.02, (3.6 - u) / 0.02), 0.0, 1.0) : 0.0;
        x[i] += static_cast<float>(env * dbToAmp(-5.0) * std::sin(2.0 * kPi * 55.0 * t));
    }
    for (int bands : { 3, 4 }) {
        const auto d = std::make_unique<Dynamics>();
        d->prepare(kSr);
        Params p;
        p.enabled = true; p.bands = bands; p.amountPct = 65.0f; p.sidechainHpHz = 0.0f;
        if (bands == 3) p.xoverHz = { 160.0f, 2500.0f, 6000.0f };
        d->setParams(p);
        Vec L = x, R = x;
        double spread = 0.0, low = 0.0, mid = 0.0;
        for (size_t i = 0; i < n; i += 480) {
            d->process(&L[i], &R[i], 480);
            const auto m = d->meter();
            const auto [a, b] = std::minmax_element(m.bandGainDb.begin(), m.bandGainDb.begin() + bands);
            spread = std::max(spread, static_cast<double>(*b - *a));
            low = std::min(low, static_cast<double>(m.bandGainDb[0]));
            mid = std::min(mid, static_cast<double>(m.bandGainDb[1]));
        }
        CHECK(spread <= 2.0 * kBandSpreadDb + 0.05 && low < -4.0 && low < mid - 1.5,
              "%d sáv, 65 %%: a sávok legfeljebb %.1f dB-re kerülnek egymástól; a lökésre a mély %.1f, a közép %.1f dB", bands, spread, low, mid);
    }
}

/**
 * Csak zajt tartalmazó felső sáv, miközben a műsor 20 dB-lel lehalkul és a többi sáv emelkedik: a zaj nem jön fel velük, és a
 * többi sáv ugyanannyit emelkedik, mint zaj nélkül.
 */
static void testNoiseBand() {
    std::printf("[13d] Zaj a felső sávban, 20 dB-es halk szakaszok (80 Hz + 600 Hz-es műsor)\n");
    constexpr double kSr = 48000.0;
    const size_t n = static_cast<size_t>(24.0 * kSr);
    std::mt19937 rng(11);
    std::normal_distribution<double> nd(0.0, 1.0);
    Biquad2Ch hp[4];
    for (int k = 0; k < 4; ++k) hp[k].highpass(6500.0, kSr, 1.0 / (2.0 * std::cos(kPi * (2.0 * k + 1.0) / 16.0)));
    Vec prog(n), noise(n);
    double sq = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kSr, u = std::fmod(t, 8.0);
        const double quiet = std::clamp(std::min((u - 5.0) / 0.02, (8.0 - u) / 0.02), 0.0, 1.0);
        prog[i] = static_cast<float>(dbToAmp(-20.0 * quiet) * (dbToAmp(-21.0) * std::sin(2.0 * kPi * 80.0 * t) + dbToAmp(-19.0) * std::sin(2.0 * kPi * 600.0 * t)));
        double v = nd(rng);
        for (auto& f : hp) v = f.step(0, v);
        noise[i] = static_cast<float>(v);
        sq += v * v;
    }
    struct Case { const char* name; Preset preset; int bands; };
    for (const Case& c : { Case{ "Zajos hely, 3 sáv", Preset::NoisyPlace, 3 }, Case{ "Esti film, 4 sáv", Preset::NightMovie, 4 } }) {
        const auto gains = [&](double noiseDb) {   // a felső sáv legnagyobb és a közép átlagos emelése a halk szakaszokon
            const double g = noiseDb > -200.0 ? dbToAmp(noiseDb) / std::sqrt(sq / static_cast<double>(n)) : 0.0;
            Vec L(n);
            for (size_t i = 0; i < n; ++i) L[i] = prog[i] + static_cast<float>(g) * noise[i];
            Vec R = L;
            Params p = makePreset(c.preset);
            p.bands = c.bands;
            if (c.bands == 4) p.xoverHz = { 150.0f, 1000.0f, 5000.0f };
            const auto d = std::make_unique<Dynamics>();
            d->prepare(kSr);
            d->setParams(p);
            double top = -100.0, mid = 0.0;
            int k = 0;
            for (size_t i = 0; i < n; i += 480) {
                d->process(&L[i], &R[i], 480);
                const double t = static_cast<double>(i) / kSr, u = std::fmod(t, 8.0);
                if (t < 8.0 || u < 6.5 || u > 7.9) continue;
                const auto m = d->meter();
                top = std::max(top, static_cast<double>(m.bandGainDb[static_cast<size_t>(c.bands - 1)]));
                mid += static_cast<double>(m.bandGainDb[1]);
                ++k;
            }
            return std::pair{ top, mid / k };
        };
        const auto clean = gains(-300.0), low = gains(-70.0), high = gains(-50.0);
        CHECK(low.first < 3.0 && high.first < 3.0 && low.second > 5.0 && std::fabs(low.second - clean.second) < 0.5 && std::fabs(high.second - clean.second) < 0.5,
              "%s: a zajos sáv legfeljebb %+.1f / %+.1f dB (-70 / -50 dBFS zaj), a közép %+.1f / %+.1f dB (zaj nélkül %+.1f)", c.name, low.first,
              high.first, low.second, high.second, clean.second);
    }
}

/**
 * Zengő, egymásba érő hangok (220–880 Hz), közben a sávhatár és a mérték húzva, ahogy egy csúszkát húznak: a bemenetben nincs
 * semmi 8 kHz fölött, ezért ami ott megszólal, az kattanás vagy sercegés.
 */
static void testDragOnRinging() {
    std::printf("[13b] Sávhatár és mérték húzása zengő akkordon (8 kHz fölötti csúcs)\n");
    constexpr double kSr = 48000.0;
    static const double f[] = { 220.0, 277.18, 329.63, 440.0, 554.37, 659.26, 880.0 };
    Vec x(static_cast<size_t>(8.0 * kSr), 0.0f);
    for (int k = 0; k * 0.3 < 7.5; ++k)
        for (size_t i = static_cast<size_t>(k * 0.3 * kSr), at = i; i < x.size(); ++i) {
            const double t = static_cast<double>(i - at) / kSr, in = std::min(t / 0.03, 1.0);
            x[i] += static_cast<float>(0.05 * (0.5 - 0.5 * std::cos(kPi * in)) * std::exp(-t / 1.2) * std::sin(2.0 * kPi * f[k * 3 % 7] * t));
        }
    const double ref = hfPeak8k(x, kSr, 4800);
    double worst = -300.0;
    for (int bands : { 1, 3, 4 })
        for (int move = 0; move < 4; ++move) {
            if (bands == 1 && (move & 1)) continue;
            const auto d = std::make_unique<Dynamics>();
            d->prepare(kSr);
            Params p;
            p.enabled = true; p.bands = bands; p.amountPct = 65.0f;
            Vec L = x, R = x;
            for (size_t i = 0; i < L.size(); i += 480) {
                const double t = static_cast<double>(i) / kSr;
                if (move & 1) {
                    p.xoverHz[1] = static_cast<float>(std::round(400.0 * std::pow(7.5, 0.5 - 0.5 * std::cos(2.0 * kPi * t / 6.0))));
                    p.xoverHz[0] = static_cast<float>(std::round(200.0 + 100.0 * std::sin(2.0 * kPi * t / 5.0)));
                }
                if (move & 2) p.amountPct = static_cast<float>(std::round(60.0 + 40.0 * std::sin(2.0 * kPi * t / 4.0)));
                d->setParams(p);
                d->process(&L[i], &R[i], std::min<size_t>(480, L.size() - i));
            }
            const double v = hfPeak8k(L, kSr, 4800);
            static const char* const name[] = { "álló", "sávhatár húzva", "mérték húzva", "mindkettő húzva" };
            std::printf("         %d sáv, %s: %.1f dBFS\n", bands, name[move], v);
            worst = std::max(worst, v);
        }
    CHECK(worst < -90.0, "zengő akkord: legfeljebb %.1f dBFS (a bemenetben %.1f)", worst, ref);
}

// ------------------------------------------------------------------ 14–18. A láncban

static ParamData compParams(int bands, float amount) {
    ParamData d = transparentParams();
    d.set(kFlagInitialized, true);
    d.set(kFlagCompressor, true);
    d.compBands = bands;
    d.compAmount = amount;
    sanitizeParams(d);
    return d;
}

/** Egyforma blokkokban a láncon át; after: minden blokk után hívódik (a feldolgozott mintaszámmal). */
template <class F>
static void runChain(AetherChain& c, Vec& L, Vec& R, F&& after, size_t blk = 480) {
    for (size_t i = 0; i < L.size(); i += blk) {
        c.process(&L[i], &R[i], std::min(blk, L.size() - i));
        after(i + blk);
    }
}
static void runChain(AetherChain& c, Vec& L, Vec& R) { runChain(c, L, R, [](size_t) {}); }

static std::unique_ptr<AetherChain> makeChain(const ParamData& d, uint32_t sr = 48000) {
    auto c = std::make_unique<AetherChain>();
    c->setSampleRate(sr);
    c->reset();
    c->applyParamsRT(d);
    return c;
}

static Vec join(std::initializer_list<Vec> parts) {
    Vec o;
    for (const Vec& p : parts) o.insert(o.end(), p.begin(), p.end());
    return o;
}

static void testUnlockEvent() {
    std::printf("[14] Áttérés az új szintre: egy rövid, hangos esemény nem szakítja meg\n");
    constexpr double sr = 48000.0;
    const auto refAt = [&](double eventAt, double eventSec) {
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        Params p;
        p.enabled = true;
        dyn->setParams(p);
        Vec x = join({ bandNoise(sr, 30.0, -10.0, 1), bandNoise(sr, 28.0, -32.0, 2) });
        if (eventSec > 0.0) {
            const Vec ev = bandNoise(sr, eventSec, -8.0, 3);
            std::copy(ev.begin(), ev.end(), x.begin() + static_cast<ptrdiff_t>((30.0 + eventAt) * sr));
        }
        Vec r = x;
        for (size_t i = 0; i < x.size(); i += 480) dyn->process(&x[i], &r[i], 480);
        return static_cast<double>(dyn->meter().refDb);
    };
    const double plain = refAt(0.0, 0.0), ev = refAt(17.0, 0.3), two = refAt(16.5, 0.5);
    CHECK(plain < -30.5 && std::fabs(ev - plain) < 1.0 && std::fabs(two - plain) < 1.0,
          "-10 -> -32 dB, 28 s múlva: átlag %.1f dB; 0,3 s-os hangos eseménnyel a 17. mp-ben %.1f, 0,5 s-ossal a 16,5.-ben %.1f", plain, ev, two);
}

// ------------------------------------------------------------------ 14b. Visszatérés halk jelenet után

/** Beszédszerű jel: sávszűrt zaj szótagokra (és néha mondatszünetre) tagolva, a kért teljes RMS-sel. */
static Vec speechLike(double sr, double sec, double levelDb, unsigned seed) {
    Vec x = bandNoise(sr, sec, 0.0, seed);
    std::mt19937 rng(seed + 1000);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    size_t at = 0;
    while (at < x.size()) {
        const size_t syl = static_cast<size_t>((0.12 + 0.14 * u(rng)) * sr);
        const size_t gap = static_cast<size_t>((u(rng) < 0.08 ? 0.3 + 0.3 * u(rng) : 0.02 + 0.08 * u(rng)) * sr);
        const double amp = dbToAmp(-4.0 + 8.0 * u(rng));
        for (size_t i = 0; i < syl && at < x.size(); ++i, ++at) {
            const double env = std::sin(kPi * (static_cast<double>(i) + 0.5) / static_cast<double>(syl));
            x[at] = static_cast<float>(x[at] * amp * std::max(0.05, env));
        }
        for (size_t i = 0; i < gap && at < x.size(); ++i, ++at) x[at] = static_cast<float>(x[at] * amp * 0.05);
    }
    const float scale = static_cast<float>(dbToAmp(levelDb - rmsDb(x, 0, x.size())));
    for (float& v : x) v *= scale;
    return x;
}

static void testReturnAfterQuiet() {
    std::printf("[14b] Halk jelenet után a beszéd 1,5 s-on belül a régi szintjén szól\n");
    constexpr double sr = 48000.0;
    const size_t s = static_cast<size_t>(sr);
    const Vec speech = speechLike(sr, 60.0, -23.0, 201);
    const Vec quiet = bandNoise(sr, 30.0, -48.0, 202);
    const Vec again(speech.begin() + static_cast<ptrdiff_t>(30 * s), speech.end());   // ugyanaz a beszéd: a kimenet összemérhető
    const Vec x = join({ speech, quiet, again });

    for (int mode = 0; mode < 2; ++mode) {
        const char* name = mode == 0 ? "Esti film" : "Éjszakai mód";
        Vec L = x, R = x;
        if (mode == 0) {
            auto dyn = std::make_unique<Dynamics>();
            dyn->prepare(sr);
            dyn->setParams(makePreset(Preset::NightMovie));
            float refSpeechMin = 0.0f, refEndSpeech = 0.0f, refEndQuiet = 0.0f;
            for (size_t i = 0; i < x.size(); i += 480) {
                dyn->process(&L[i], &R[i], std::min<size_t>(480, x.size() - i));
                if (i > 3 * s && i < 60 * s) refSpeechMin = std::min(refSpeechMin, dyn->meter().refDb);
                if (i + 480 == 60 * s) refEndSpeech = dyn->meter().refDb;
                if (i + 480 == 90 * s) refEndQuiet = dyn->meter().refDb;
            }
            std::printf("         átlag: beszéd végén %.1f (legkisebb %.1f), halk rész végén %.1f dB\n", refEndSpeech, refSpeechMin, refEndQuiet);
        } else {
            runChain(*makeChain(night::apply(transparentParams())), L, R);
        }
        const auto dev = [&](double t) {
            const size_t off = static_cast<size_t>(t * sr), len = s / 2;
            return rmsDb(L, 90 * s + off, 90 * s + off + len) - rmsDb(L, 30 * s + off, 30 * s + off + len);
        };
        std::printf("         %s: eltérés 0,5 s %+.2f | 1 s %+.2f | 1,5 s %+.2f | 2 s %+.2f | 5 s %+.2f | 20 s %+.2f dB\n",
                    name, dev(0.5), dev(1.0), dev(1.5), dev(2.0), dev(5.0), dev(20.0));
        CHECK(std::fabs(dev(1.5)) <= 1.5 && std::fabs(dev(2.0)) <= 1.5 && std::fabs(dev(5.0)) <= 1.5 && std::fabs(dev(20.0)) <= 1.5,
              "%s: 1,5 / 2 / 5 / 20 s-mal a visszatérés után legfeljebb 1,5 dB eltérés", name);
    }

    // Kattanás: a visszatérés alatt az erősítés mintánként sem ugrik (egyenletes szinuszon mérve)
    {
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        dyn->setParams(makePreset(Preset::NightMovie));
        const Vec y = join({ sineRms(sr, 20.0, 1000.0, -23.0), sineRms(sr, 30.0, 1000.0, -48.0), sineRms(sr, 3.0, 1000.0, -23.0) });
        Vec L = y, R = y;
        double prev = 0.0, maxStep = 0.0;
        for (size_t i = 0; i < y.size(); i += 16) {
            dyn->process(&L[i], &R[i], 16);
            const double g = dyn->meter().bandGainDb[0];
            if (i > 50 * s + s / 10) maxStep = std::max(maxStep, std::fabs(g - prev));
            prev = g;
        }
        CHECK(maxStep < 0.06 && hfPeak8k(L, sr, 50 * s + s / 10) < -60.0 && std::fabs(prev) < 0.5,
              "visszaállás szinuszon: legnagyobb erősítéslépés %.4f dB / 16 minta, 8 kHz fölötti csúcs %.1f dBFS, végső erősítés %+.2f dB",
              maxStep, hfPeak8k(L, sr, 50 * s + s / 10), prev);
    }

    // Az átállás elején (17 s halk rész) visszatérve ugyanígy
    {
        const Vec y = join({ speech, bandNoise(sr, 17.0, -48.0, 214), again });
        Vec L = y, R = y;
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        dyn->setParams(makePreset(Preset::NightMovie));
        dyn->process(L.data(), R.data(), L.size());
        const size_t ref0 = 30 * s + 3 * s / 2, at = 77 * s + 3 * s / 2;
        const double d = rmsDb(L, at, at + s / 2) - rmsDb(L, ref0, ref0 + s / 2);
        CHECK(std::fabs(d) <= 1.5, "17 s halk rész után, 1,5 s-mal a visszatérés után: %+.2f dB", d);
    }

    // Rövid, hangos esemény a halk részben nem rántja vissza az átlagot; tartós visszatérés igen
    float preQuiet = 0.0f;   // a halk rész előtti átlag (a legutóbbi refAfter futásból)
    const auto refAfter =[&](int bands, const std::vector<std::pair<double, double>>& events, int action) {
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        Params p = makePreset(Preset::NightMovie);
        p.bands = bands;
        dyn->setParams(p);
        const auto run = [&](Vec v) {
            Vec r = v;
            for (size_t i = 0; i < v.size(); i += 480) dyn->process(&v[i], &r[i], std::min<size_t>(480, v.size() - i));
        };
        run(speechLike(sr, 30.0, -23.0, 203));
        preQuiet = dyn->meter().refDb;
        run(bandNoise(sr, 30.0, -48.0, 204));
        if (action == 1) { dyn->resetReference(); run(bandNoise(sr, 5.0, -48.0, 205)); }
        if (action == 2) { dyn->reset(); run(bandNoise(sr, 5.0, -48.0, 205)); }
        if (action == 3) dyn->flush();
        for (const auto& [sec, db] : events) run(db > -40.0 ? bandNoise(sr, sec, db, 206) : bandNoise(sr, sec, db, 207));
        return dyn->meter();
    };
    for (int bands : { 1, 3 }) {
        const float base = refAfter(bands, { { 3.0, -48.0 } }, 0).refDb;
        const float bang = refAfter(bands, { { 0.9, -8.0 }, { 3.0, -48.0 } }, 0).refDb;
        const float clap = refAfter(bands, { { 0.9, -23.0 }, { 3.0, -48.0 } }, 0).refDb;
        const float two = refAfter(bands, { { 0.4, -8.0 }, { 1.0, -48.0 }, { 0.4, -8.0 }, { 3.0, -48.0 } }, 0).refDb;
        CHECK(base < -45.0f && bang < -45.0f && clap < -45.0f && two < -45.0f,
              "%d sáv, halk rész: átlag %.1f dB | 0,9 s robbanás %.1f | 0,9 s taps %.1f | két 0,4 s-os %.1f dB (mind < -45)",
              bands, base, bang, clap, two);
        const float back = refAfter(bands, { { 1.5, -23.0 } }, 0).refDb;
        const float flushed = refAfter(bands, { { 1.5, -23.0 } }, 3).refDb;
        CHECK(std::fabs(back - preQuiet) < 1.0f && std::fabs(flushed - preQuiet) < 1.0f && back <= preQuiet + 0.1f,
              "%d sáv: 1,5 s visszatérés után átlag %.1f dB, tekerés (flush) után %.1f dB (a halk rész előtt %.1f, fölé nem megy)",
              bands, back, flushed, preQuiet);
        const float newSong = refAfter(bands, { { 3.0, -26.0 } }, 1).refDb;
        const float wiped = refAfter(bands, { { 3.0, -26.0 } }, 2).refDb;
        CHECK(newSong < -30.0f && wiped < -30.0f, "%d sáv: új szám (%.1f) és reset (%.1f dB) törli a megjegyzett átlagot", bands, newSong, wiped);
    }

    // Foglalás nélkül az átállás és a visszaállás alatt is
    {
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        dyn->setParams(makePreset(Preset::NoisyPlace));
        Vec L = join({ speechLike(sr, 10.0, -23.0, 208), bandNoise(sr, 25.0, -48.0, 209), speechLike(sr, 3.0, -23.0, 210) }), R = L;
        const long before = g_allocs.load();
        for (size_t i = 0; i < L.size(); i += 480) dyn->process(&L[i], &R[i], std::min<size_t>(480, L.size() - i));
        const long diff = g_allocs.load() - before;
        CHECK(diff == 0, "átállás és visszaállás: %ld foglalás", diff);
    }

    // Zene: hangos–halk(20 s)–hangos; az erősítés változási sebessége (100 ms-os ablakokban, dB/s)
    for (Preset preset : { Preset::NightMovie, Preset::BackgroundMusic, Preset::NoisyPlace }) {
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        dyn->setParams(makePreset(preset));
        Vec L = join({ speechLike(sr, 40.0, -14.0, 211), speechLike(sr, 20.0, -34.0, 212), speechLike(sr, 20.0, -14.0, 213) }), R = L;
        std::vector<double> g;
        for (size_t i = 0; i < L.size(); i += 4800) {
            dyn->process(&L[i], &R[i], std::min<size_t>(4800, L.size() - i));
            g.push_back(dyn->meter().bandGainDb[0]);
        }
        const auto rate = [&](size_t from, size_t to) {
            double m = 0.0;
            for (size_t i = from * 10 + 1; i < to * 10; ++i) m = std::max(m, std::fabs(g[i] - g[i - 1]) * 10.0);
            return m;
        };
        std::printf("         zene, mód %d: legnagyobb erősítés-változás hangos %.1f | halk %.1f | visszatérés 0–2 s %.1f | utána %.1f dB/s; erősítés visszatérés után 2 s: %+.1f, 19 s: %+.1f dB\n",
                    static_cast<int>(preset), rate(10, 40), rate(41, 60), rate(60, 62), rate(62, 80), g[620], g[790]);
    }
}

// ------------------------------------------------------------------ 14c. Párbeszéd halk jelenet nélkül

static void testDialogue() {
    std::printf("[14c] 5 perc párbeszéd (1–4 s mondatok, 0,3–2 s szünet -50 dB-es háttérrel): az átlag nem süllyed\n");
    constexpr double sr = 48000.0;
    std::mt19937 rng(301);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    Vec x;
    std::vector<std::pair<size_t, size_t>> sentences;
    for (unsigned n = 0; x.size() < static_cast<size_t>(300.0 * sr); ++n) {
        const Vec say = speechLike(sr, 1.0 + 3.0 * u(rng), -23.0, 400 + n);
        sentences.emplace_back(x.size(), x.size() + say.size());
        x.insert(x.end(), say.begin(), say.end());
        const Vec pause = bandNoise(sr, 0.3 + 1.7 * u(rng), -50.0, 900 + n);
        x.insert(x.end(), pause.begin(), pause.end());
    }

    for (int mode = 0; mode < 2; ++mode) {
        const char* name = mode == 0 ? "Esti film" : "Éjszakai mód";
        Vec L = x, R = x;
        float lo = 0.0f, hi = -200.0f;
        std::unique_ptr<Dynamics> dyn;
        std::unique_ptr<AetherChain> chain;
        if (mode == 0) {
            dyn = std::make_unique<Dynamics>();
            dyn->prepare(sr);
            dyn->setParams(makePreset(Preset::NightMovie));
        } else {
            chain = makeChain(night::apply(transparentParams()));
        }
        for (size_t i = 0; i < x.size(); i += 480) {
            const size_t m = std::min<size_t>(480, x.size() - i);
            float ref;
            if (dyn) {
                dyn->process(&L[i], &R[i], m);
                ref = dyn->meter().refDb;
            } else {
                Vec a(L.begin() + static_cast<ptrdiff_t>(i), L.begin() + static_cast<ptrdiff_t>(i + m)), b = a;
                runChain(*chain, a, b);
                std::copy(a.begin(), a.end(), L.begin() + static_cast<ptrdiff_t>(i));
                ref = chain->compressorLive().ref;
            }
            if (i >= static_cast<size_t>(60.0 * sr)) {
                lo = std::min(lo, ref);
                hi = std::max(hi, ref);
            }
        }
        // Az „eleje” a 30–60. mp: az első fél percben az átlag még beáll (az első 3 s-ban a szünet is beleszámít)
        double base = 0.0, first = 0.0;
        int nBase = 0, nFirst = 0;
        std::vector<double> later;
        for (const auto& [from, to] : sentences) {
            const double g = rmsDb(L, from, to) - rmsDb(x, from, to);
            if (to <= static_cast<size_t>(60.0 * sr)) {
                first += g;
                ++nFirst;
                if (from >= static_cast<size_t>(30.0 * sr)) { base += g; ++nBase; }
            } else later.push_back(g);
        }
        base /= nBase;
        std::printf("         %s: a 30–60. mp mondatainak erősítése %+.2f dB, a teljes első percé %+.2f dB\n", name, base, first / nFirst);
        double worst = 0.0, sq = 0.0, mean = 0.0;
        for (double g : later) mean += g - base;
        mean /= static_cast<double>(later.size());
        for (double g : later) {
            worst = std::max(worst, std::fabs(g - base));
            sq += (g - base - mean) * (g - base - mean);
        }
        const double sd = std::sqrt(sq / static_cast<double>(later.size()));
        CHECK(hi - lo <= 2.0f && worst <= 1.5,
              "%s: átlag 60 s után %.2f … %.2f dB (ingás %.2f, határ 2) | mondatszint az elejéhez képest: legnagyobb %.2f dB (határ 1,5), átlagos %+.2f, szórás %.2f",
              name, lo, hi, hi - lo, worst, mean, sd);
    }

    // Ellenpróba: a valóban halk (tagolt) beszédre hangos rész után továbbra is átáll
    for (double drop : { 12.0, 15.0, 20.0 }) {
        auto dyn = std::make_unique<Dynamics>();
        dyn->prepare(sr);
        dyn->setParams(makePreset(Preset::NightMovie));
        Vec y = speechLike(sr, 30.0, -14.0, 302), r = y;
        dyn->process(y.data(), r.data(), y.size());
        const float loud = dyn->meter().refDb;
        Vec q = speechLike(sr, 40.0, -14.0 - drop, 303), qr = q;
        dyn->process(q.data(), qr.data(), q.size());
        const float quiet = dyn->meter().refDb;
        CHECK(loud - quiet >= drop - 3.0, "%.0f dB-lel halkabb beszéd, 40 s múlva: átlag %.1f -> %.1f dB (süllyedés %.1f, legalább %.0f)",
              drop, loud, quiet, loud - quiet, drop - 3.0);
    }
}

static void testChainTransparent() {
    std::printf("[15] A láncban: kikapcsolva és 0 %%-on bitre azonos, késése 0, a helye a Felharmonikusok után\n");
    std::mt19937 rng(9);
    std::uniform_real_distribution<float> u(-0.7f, 0.7f);
    bool same = true, lat = true, high = true;
    for (uint32_t sr : { 44100u, 48000u, 96000u, 192000u, 384000u, 705600u, 768000u }) {
        Vec x(sr / 4), y(sr / 4);
        for (size_t i = 0; i < x.size(); ++i) { x[i] = u(rng); y[i] = u(rng); }
        ParamData off = compParams(3, 75.0f), zero = compParams(4, 0.0f), bands = compParams(3, 75.0f);
        off.set(kFlagCompressor, false);
        bands.compBandOn = 0;
        for (const ParamData& d : { off, zero, bands }) {
            Vec a = x, b = y;
            const auto c = makeChain(d, sr);
            runChain(*c, a, b);
            same = same && a == x && b == y && !AetherChain::modifiesSignal(d) && c->compressorLive().bands == 0;
        }
        const auto on = makeChain(compParams(4, 100.0f), sr);
        lat = lat && on->dspLatencySamples(480) == 0 && AetherChain::modifiesSignal(compParams(4, 100.0f));
        Vec a = x, b = y;
        runChain(*on, a, b);
        if (sr > 384000) high = high && a == x && b == y;   // 384 kHz fölött az egész lánc átenged
        else high = high && a != x && on->compressorLive().bands == 4;
    }
    CHECK(same, "44,1–768 kHz: kikapcsolva, 0 %%-on és csupa kikapcsolt sávval bitre azonos");
    CHECK(lat && high, "késés 0 minden rátán; 384 kHz-ig dolgozik, fölötte érintetlen");

    // Sorrend: lánc(harm + comp) = comp(lánc(harm)); elöl csend, hogy a lánc 5 ms-os indulási felúsztatása ne számítson
    Vec x = join({ Vec(9600, 0.0f), bandNoise(48000, 2.0, -38.0, 4), bandNoise(48000, 1.0, -20.0, 5) });
    ParamData h = transparentParams();
    h.set(kFlagHarmonics, true);
    ParamData both = compParams(3, 75.0f);
    both.set(kFlagHarmonics, true);
    Vec a = x, b = x, l = x, r = x;
    runChain(*makeChain(both), a, b);
    runChain(*makeChain(h), l, r);
    auto dyn = std::make_unique<Dynamics>();
    dyn->prepare(48000);
    dyn->setParams(comp::toParams(both));
    dyn->process(l.data(), r.data(), l.size());
    // Fordított sorrend ellenpróbának: a Felharmonikusok a Kompresszor után
    Vec m = x, n = x;
    auto dyn2 = std::make_unique<Dynamics>();
    dyn2->prepare(48000);
    dyn2->setParams(comp::toParams(both));
    dyn2->process(m.data(), n.data(), m.size());
    runChain(*makeChain(h), m, n);
    const auto diff = [&](const Vec& v) {
        double e = 0.0;
        for (size_t i = 0; i < v.size(); ++i) e = std::max(e, std::fabs(static_cast<double>(v[i]) - a[i]));
        return ampToDb(e);
    };
    CHECK(diff(l) < -90.0 && diff(m) > -70.0 && r == l && b == a, "a Kompresszor a Felharmonikusok kimenetén dolgozik (eltérés %.0f dBFS, fordított sorrendben %.0f)", diff(l), diff(m));
}

static void testChainSwitching() {
    std::printf("[16] A láncban: be/ki kattanás nélkül, tekerés, új szám, A/B\n");
    constexpr double sr = 48000.0;
    ParamData on = compParams(3, 75.0f), off = on;
    off.set(kFlagCompressor, false);
    {
        Vec x = sineRms(sr, 6.0, 1000.0, -15.0), r = x;
        const auto c = makeChain(off);
        runChain(*c, x, r, [&](size_t at) {
            if (at == 96000 || at == 192000) c->applyParamsRT(at == 96000 ? on : off);
        });
        CHECK(hfPeak8k(x, sr, 4800) < -70.0, "be- és kikapcsolás szinusz alatt: 8 kHz fölötti csúcs %.1f dBFS (határ -70)", hfPeak8k(x, sr, 4800));
    }
    {
        // A felvétel átlaga: a tekerés (requestFlush) megtartja, az új szám (newTrack) elölről méri
        const Vec quiet = bandNoise(sr, 8.0, -40.0, 6);
        double after[2], before = 0.0;
        for (int k = 0; k < 2; ++k) {
            Vec x = bandNoise(sr, 20.0, -14.0, 7), r = x;
            const auto c = makeChain(on);
            runChain(*c, x, r);
            before = c->compressorLive().ref;
            if (k == 0) c->requestFlush(); else c->newTrack();
            Vec q = quiet, s = quiet;
            runChain(*c, q, s);
            after[k] = c->compressorLive().ref;
        }
        CHECK(std::fabs(before + 14.0) < 0.5 && std::fabs(after[0] - before) < 0.5 && std::fabs(after[1] + 40.0) < 1.0,
              "átlag %.1f dB; halk folytatás 8 s után: tekerésnél %.1f dB (marad), új számnál %.1f dB (elölről)", before, after[0], after[1]);
    }
    {
        // Valós helyzet: a jelzés után még 0,2 s-nyi régi, hangos hang jön (kimeneti puffer), csak utána az új, halk szám
        Vec x = join({ bandNoise(sr, 12.0, -9.0, 7), bandNoise(sr, 8.0, -33.0, 6) }), r = x;
        const auto c = makeChain(on);
        runChain(*c, x, r, [&](size_t at) { if (at == static_cast<size_t>(11.8 * sr)) c->newTrack(); });
        const double ref = c->compressorLive().ref;
        CHECK(std::fabs(ref + 33.0) < 1.5, "az előző szám 0,2 s-os maradéka után is az új számot méri: átlag %.1f dB (a szám -33 dB)", ref);
    }
    {
        // A/B: az eredeti a saját hangerőmozgásával szól; a kiegyenlítés lassú, és ki is kapcsolható
        const Vec loud = bandNoise(sr, 3.0, -12.0, 8), soft = bandNoise(sr, 3.0, -30.0, 9);
        Vec x;
        for (int k = 0; k < 5; ++k) x = join({ x, loud, soft });
        const auto span = [&](bool compare, int32_t match, double* mean) {
            ParamData d = compParams(1, 100.0f);
            d.compCompare = compare;
            d.compMatch = match;
            Vec a = x, b = x;
            runChain(*makeChain(d), a, b);
            const size_t n = a.size(), s1 = static_cast<size_t>(sr);
            *mean = rmsDb(a, n / 2, n) - rmsDb(x, n / 2, n);
            return rmsDb(a, n - 5 * s1, n - 3 * s1) - rmsDb(a, n - 2 * s1, n);
        };
        double mp, mo, mn;
        const double proc = span(false, 1, &mp), orig = span(true, 1, &mo), plain = span(true, 0, &mn);
        CHECK(proc < 10.0 && std::fabs(orig - 18.0) < 1.0 && std::fabs(plain - 18.0) < 0.1 && std::fabs(mo - mp) < 0.7 && std::fabs(mn) < 0.01,
              "hangos–halk különbség: feldolgozott %.1f dB, eredeti %.1f dB (a bemenet 18); átlagos hangerő: %.1f / %.1f dB, kiegyenlítés nélkül %.2f", proc, orig, mp, mo, mn);
    }
}

/**
 * 0 % és érték között, a valódi láncon, zengő akkordon, amely közben 14 dB-t halkul (így a Kompresszor emel): nem kattan, a
 * hang nem marad ki, és 0 %-on előtte is, utána is bitre a bemenet szól.
 */
static void testFromZero() {
    std::printf("[16b] 0 %% -> érték és érték -> 0 %%, zengő akkordon, a teljes láncon\n");
    constexpr double sr = 48000.0;
    static const double f[] = { 220.0, 277.18, 329.63, 440.0, 554.37, 659.26, 880.0 };
    Vec x(static_cast<size_t>(7.0 * sr), 0.0f);
    for (int k = 0; k * 0.3 < 6.5; ++k)
        for (size_t i = static_cast<size_t>(k * 0.3 * sr), at = i; i < x.size(); ++i) {
            const double t = static_cast<double>(i - at) / sr, in = std::min(t / 0.03, 1.0);
            x[i] += static_cast<float>(0.05 * (0.5 - 0.5 * std::cos(kPi * in)) * std::exp(-t / 1.2) * std::sin(2.0 * kPi * f[k * 3 % 7] * t));
        }
    for (size_t i = 0; i < x.size(); ++i) {
        const double u = std::clamp((static_cast<double>(i) / sr - 3.5) / 0.3, 0.0, 1.0);
        x[i] *= static_cast<float>(std::pow(10.0, -0.7 * (0.5 - 0.5 * std::cos(kPi * u))));
    }
    const size_t t0 = 72000, t1 = 216000;
    double worst = -300.0, low = 0.0, gain = 0.0;
    bool exact = true;
    for (int bands : { 1, 3, 4 })
        for (int w = 0; w < 3; ++w)
            for (size_t phase : { size_t{0}, size_t{17}, size_t{31} }) {
                ParamData d = compParams(bands, 0.0f);
                const auto set = [&](float v) {
                    if (w == 2) d.set(kFlagCompressor, v > 0.0f);
                    d.compAmount = w == 2 ? 90.0f : v;
                };
                set(0.0f);
                const auto c = makeChain(d);
                Vec L(x.begin() + static_cast<ptrdiff_t>(phase), x.end()), R = L;
                const Vec in = L;
                for (size_t i = 0; i < L.size(); i += 480) {
                    const size_t from = i >= t1 ? t1 : t0;
                    if (i >= t0 && (w == 1 ? i <= from + 28800 : i == from)) {
                        const float u = w == 1 ? static_cast<float>(i - from) / 28800.0f : 1.0f;
                        set(std::round(90.0f * (from == t0 ? u : 1.0f - u)));
                        c->applyParamsRT(d);
                    }
                    if (i == t1 - 480) gain = std::max(gain, static_cast<double>(c->compressorLive().gain[0]));
                    c->process(&L[i], &R[i], std::min<size_t>(480, L.size() - i));
                }
                const size_t back = t1 + (w == 1 ? 28800 : 0) + 1920;
                for (size_t i = 0; i < L.size(); ++i) if ((i < t0 || i >= back) && (L[i] != in[i] || R[i] != in[i])) exact = false;
                worst = std::max(worst, hfPeak8k(L, sr, t0));
                for (size_t i = t0 - 480; i + 480 < L.size(); i += 120) low = std::min(low, rmsDb(L, i, i + 480) - rmsDb(in, i, i + 480));
            }
    CHECK(worst < -80.0 && gain > 3.0, "1 / 3 / 4 sáv; ugrással, húzva, kapcsolóval (a mélysáv emelése %.1f dB): a 8 kHz fölötti csúcs legfeljebb %.1f dBFS", gain, worst);
    CHECK(low > -2.5 && exact, "a hang nem marad ki (a 10 ms-os szint legfeljebb %.1f dB-lel kisebb a bemenetnél); 0 %%-on előtte és utána bitre a bemenet", low);
}

/** Autogain a Kompresszor után: a változó hangerejű, 60 s-os anyagon egyik se rángassa a másikat. */
static void testWithAutogain() {
    std::printf("[17] Autogainnel együtt, 60 s-os, változó hangerejű anyag\n");
    constexpr double sr = 48000.0;
    // Film-szerű: párbeszéd, halk jelenet, robbanás, zene; a végén 20 s egyenletes szakasz
    const Vec film = join({ bandNoise(sr, 8, -26, 1), bandNoise(sr, 6, -40, 2), bandNoise(sr, 1.5, -9, 3), bandNoise(sr, 8, -27, 4), bandNoise(sr, 5, -16, 5),
                            bandNoise(sr, 1, -8, 6), bandNoise(sr, 10.5, -34, 7), bandNoise(sr, 20, -25, 8) });
    struct Res { double spread, agcTurns, agcEnd, compEnd; };
    const auto measure = [&](bool compOn, bool agcOn) {
        ParamData d = compParams(3, 75.0f);
        d.set(kFlagCompressor, compOn);
        d.set(kFlagAutogain, agcOn);
        Vec a = film, b = film;
        const auto c = makeChain(d);
        std::vector<double> agc, lev;
        runChain(*c, a, b, [&](size_t) { agc.push_back(c->autogainDb()); });
        const size_t s1 = static_cast<size_t>(sr);
        double lo = 200, hi = -200;
        for (size_t t = 6; t < 59; ++t) { const double v = rmsDb(a, t * s1, (t + 1) * s1); lo = std::min(lo, v); hi = std::max(hi, v); }
        Res r{ hi - lo, 0, 0, 0 };
        // Irányváltások az Autogainben, 0,5 dB-nél nagyobb lengéssel
        double ext = agc[0];
        int dir = 0;
        for (double v : agc) {
            if (dir >= 0 && v < ext - 0.5) { if (dir > 0) ++r.agcTurns; dir = -1; ext = v; }
            else if (dir <= 0 && v > ext + 0.5) { if (dir < 0) ++r.agcTurns; dir = 1; ext = v; }
            else if ((dir > 0 && v > ext) || (dir < 0 && v < ext)) ext = v;
        }
        const auto wobble = [&](const std::vector<double>& q) {   // az utolsó 8 s mozgása
            const auto [mn, mx] = std::minmax_element(q.end() - 800, q.end());
            return *mx - *mn;
        };
        r.agcEnd = wobble(agc);
        r.compEnd = rmsDb(a, 52 * s1, 56 * s1) - rmsDb(a, 56 * s1, 60 * s1);
        return r;
    };
    const Res none = measure(false, false), comp1 = measure(true, false), agc = measure(false, true), both = measure(true, true);
    CHECK(both.agcTurns <= agc.agcTurns && both.agcEnd < 0.3 && std::fabs(both.compEnd) < 0.3,
          "az Autogain irányváltásai: egyedül %.0f, a Kompresszorral %.0f; az egyenletes végén a mozgása %.2f dB, a kimenet elcsúszása %.2f dB",
          agc.agcTurns, both.agcTurns, both.agcEnd, both.compEnd);
    CHECK(comp1.spread < none.spread - 6.0 && both.spread - comp1.spread <= agc.spread - none.spread + 0.5,
          "az 1 s-os hangerő terjedelme: eredeti %.1f dB, Kompresszor %.1f, Autogain %.1f, a kettő együtt %.1f dB", none.spread, comp1.spread, agc.spread, both.spread);
}

static void testParams() {
    std::printf("[18] Beállítások: alap, kész módok, tartomány, régi fájl\n");
    const Params a = comp::toParams([] { ParamData d{}; d.set(kFlagCompressor, true); return d; }()), n = makePreset(Preset::NightMovie);
    CHECK(a.enabled && a.amountPct == n.amountPct && a.bands == n.bands && a.xoverHz == n.xoverHz && a.bandEnabled == n.bandEnabled &&
              a.bandAmountPct == n.bandAmountPct && a.attackMs == n.attackMs && a.releaseMs == n.releaseMs && a.maxUpDb == n.maxUpDb &&
              a.maxDownDb == n.maxDownDb && a.noiseFloorDb == n.noiseFloorDb && a.sidechainHpHz == n.sidechainHpHz,
          "az alapbeállítás az „Esti film”");
    ParamData d{};
    d.compAmount = std::nanf(""); d.compBands = 2; d.compXoverHz[0] = 5000.0f; d.compXoverHz[1] = 100.0f; d.compBandOn = 0xFFFF;
    d.compBandAmount[1] = 900.0f; d.compAttackMs = 0.0f; d.compReleaseMs = 1e9f; d.compMaxUpDb = -3.0f; d.compNoiseFloorDb = 0.0f; d.compSidechainHz = 12.0f; d.compCompare = 9;
    sanitizeParams(d);
    const Params p = comp::toParams(d), q = sanitizeParams(p);
    CHECK(d.compAmount == 65.0f && d.compBands == 3 && d.compXoverHz[1] == 6250.0f && d.compXoverHz[2] == 7812.5f && d.compBandOn == 0xF && d.compBandAmount[1] == 100.0f &&
              d.compAttackMs == 1.0f && d.compReleaseMs == 3000.0f && d.compMaxUpDb == 0.0f && d.compNoiseFloorDb == 20.0f && d.compSidechainHz == 20.0f && d.compCompare == 1 &&
              p.xoverHz == q.xoverHz && p.sidechainHpHz == q.sidechainHpHz && p.bands == q.bands,
          "hibás értékek a tartományba kerülnek, és a mag nem vág rajtuk tovább");
    ParamData old = compParams(4, 60.0f), back;
    old.compCompare = 1;
    const bool okNew = loadParamBytes(reinterpret_cast<const char*>(&old), sizeof old, kParamLayoutVersion, sizeof old, back);
    const bool kept = back.has(kFlagCompressor) && back.compAmount == 60.0f && back.compBands == 4 && back.compCompare == 0;
    const bool ok18 = loadParamBytes(reinterpret_cast<const char*>(&old), kParamSizeV18, 18, kParamSizeV18, back);
    CHECK(okNew && kept && ok18 && !back.has(kFlagCompressor) && back.compAmount == 65.0f, "v19: megmarad (az A/B nem); v18-as fájl: kikapcsolva, alapértékkel");
}

// ------------------------------------------------------------------ 14. Terhelés (--bench és rövid mérés)

#if defined(CLOCK_THREAD_CPUTIME_ID) && !defined(_WIN32)
static double threadCpuSec() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) + 1e-9 * static_cast<double>(ts.tv_nsec);
}

static void printLoadAvg() {
    if (FILE* f = std::fopen("/proc/loadavg", "r")) {
        char buf[128] = {};
        if (std::fgets(buf, sizeof(buf), f)) {
            if (char* nl = std::strchr(buf, '\n')) *nl = '\0';
            std::printf("  Gép terhelése (/proc/loadavg): %s\n", buf);
        }
        std::fclose(f);
    }
}

static void runBench(double audioSec, int repeats) {
    std::printf("[CPU] Terhelés (%.0f s hanganyag, %d mérés legkisebbje, egy mag %%, szál CPU-idő)\n", audioSec, repeats);
    printLoadAvg();
    std::printf("  %8s  %10s  %10s  %10s\n", "Hz", "1 sáv", "3 sáv", "4 sáv");
    static const double kRates[3] = { 48000.0, 192000.0, 384000.0 };
    static const int kBands[3] = { 1, 3, 4 };
    for (double sr : kRates) {
        const size_t n = static_cast<size_t>(std::llround(sr * audioSec));
        Vec src(n);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / sr;
            src[i] = static_cast<float>(0.2 * std::sin(2.0 * kPi * 120.0 * t) + 0.15 * std::sin(2.0 * kPi * 1100.0 * t));
        }
        double pct[3]{};
        for (int bi = 0; bi < 3; ++bi) {
            const auto d = std::make_unique<Dynamics>();
            d->prepare(sr);
            Params p;
            p.enabled = true;
            p.bands = kBands[bi];
            p.amountPct = 65.0f;
            d->setParams(p);

            double best = 1e9;
            for (int r = 0; r < repeats; ++r) {
                Vec L = src, R = src;
                const double t0 = threadCpuSec();
                for (size_t i = 0; i < n; i += 512) {
                    d->process(&L[i], &R[i], std::min<size_t>(512, n - i));
                }
                best = std::min(best, threadCpuSec() - t0);
            }
            pct[bi] = 100.0 * best / audioSec;
        }
        std::printf("  %8.0f  %8.2f %%  %8.2f %%  %8.2f %%\n", sr, pct[0], pct[1], pct[2]);
    }
}
#else
static void runBench(double, int) { std::printf("[CPU] --bench ezen a platformon nem érhető el\n"); }
#endif

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) {
        runBench(10.0, 3);
        return 0;
    }
    std::printf("=== Kompresszor hangfeldolgozó mag (dynamics.hpp) tesztek ===\n");
    testBitExact();
    testCurve();
    testAdaptiveRef();
    testTransients();
    testStereo();
    testBands();
    testModulationNoise();
    testLowFreqDistortion();
    testEdgeCasesAndBlocks();
    testSampleRates();
    testZeroAllocAndPresets();
    testStickyRefUnlock();
    testXoverSweep();
    testDragOnRinging();
    testBandsTogether();
    testNoiseBand();
    testUnlockEvent();
    testReturnAfterQuiet();
    testDialogue();
    testChainTransparent();
    testChainSwitching();
    testFromZero();
    testWithAutogain();
    testParams();
    runBench(10.0, 1);
    std::printf("=== Összesen: %d OK, %d HIBA ===\n", g_ok, g_fail);
    return g_fail == 0 ? 0 : 1;
}
