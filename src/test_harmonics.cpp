/**
 * @file test_harmonics.cpp
 * @brief Felharmonikusok (harmonics.hpp): a valódi modul és a valódi lánc mérése az elfogadott terv számaihoz.
 *
 *   test_harmonics            ellenőrzések
 *   test_harmonics --bench    CPU-terhelés a szál CPU-idejével (Linux, macOS)
 */
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <vector>

#include "aether_chain.hpp"
#include "magic_dsp.hpp"

using namespace ee_analyzer;

static std::atomic<long> g_allocs{0};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"   // a párja itt van, a beágyazott hívásnál téves riasztás
#endif
void* operator new(std::size_t n) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { const bool ok_ = (cond); std::printf(ok_ ? "  [OK]   " : "  [HIBA] "); std::printf(__VA_ARGS__); \
                              std::printf("\n"); ok_ ? ++g_ok : ++g_fail; } while (0)

using Vec = std::vector<float>;
static constexpr double kPi = 3.14159265358979323846;
static double dbToAmp(double db) { return std::pow(10.0, db / 20.0); }
static double toDb(double a) { return 20.0 * std::log10(std::max(a, 1e-15)); }

static Vec tone(double sr, double sec, std::initializer_list<std::pair<double, double>> parts) {   // { Hz, dBFS }
    Vec v(static_cast<size_t>(sr * sec));
    for (size_t i = 0; i < v.size(); ++i) {
        double y = 0.0;
        for (const auto& [f, db] : parts) y += dbToAmp(db) * std::sin(2.0 * kPi * f * static_cast<double>(i) / sr);
        v[i] = static_cast<float>(y);
    }
    return v;
}

/** Hann-ablakos spektrum a jel végéről, 0 dBFS = egységnyi szinusz. */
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
        for (size_t i = 0; i < n; ++i) a[i] = x[at + i] * (0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n)));
        fft.forward(a);
        db.resize(n / 2);
        for (size_t k = 0; k < n / 2; ++k) db[k] = toDb(std::abs(a[k]) * 4.0 / static_cast<double>(n));
        df = sr / static_cast<double>(n);
    }
    double peak(double lo, double hi) const {
        double m = -300.0;
        for (size_t k = static_cast<size_t>(std::ceil(lo / df)); k < db.size() && static_cast<double>(k) * df <= hi; ++k) m = std::max(m, db[k]);
        return m;
    }
    double at(double f, double bw = 15.0) const { return peak(f - bw, f + bw); }
};

/** Egy pontos frekvencia szintje a jel utolsó másodpercéből (egész Hz-re pontos, nincs vonalak közti hiba). */
static double level(const Vec& x, double sr, double f) {
    const size_t n = static_cast<size_t>(sr), at = x.size() - n;
    std::complex<double> s;
    for (size_t i = 0; i < n; ++i)
        s += x[at + i] * (0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n))) *
             std::polar(1.0, -2 * kPi * f * static_cast<double>(i) / sr);
    return toDb(std::abs(s) * 4.0 / static_cast<double>(n));
}

static ParamData base() {
    ParamData d = transparentParams();
    d.set(kFlagHarmonics, true);
    d.harmMatch = 0;
    d.harmDynamics = 0;
    std::memset(d.harmPct, 0, sizeof d.harmPct);
    return d;
}
static void all(ParamData& d, float h2, float h3, float h4, float h5) {
    for (auto& b : d.harmPct) { b[0] = h2; b[1] = h3; b[2] = h4; b[3] = h5; }
}
static ParamData tubeParams(int topology, int mismatch, float drive) {
    ParamData d = base();
    d.harmMode = 1;
    d.harmTubeTopology = topology;
    d.harmTubeMismatch = mismatch;
    d.harmTubeDrive = drive;
    return d;
}

/** A modul önmagában (a lánc nélkül), DspScope alatt. */
static void run(const ParamData& d, uint32_t sr, Vec& L, Vec& R, size_t blk = 512) {
    const auto h = std::make_unique<harm::Harmonics>();
    h->setSampleRate(sr);
    h->update(d);
    h->reset();
    ee::DspScope scope;
    for (size_t i = 0; i < L.size(); i += blk) h->process(&L[i], &R[i], std::min(blk, L.size() - i));
}
static Vec left(const ParamData& d, uint32_t sr, const Vec& x, size_t blk = 512) {
    Vec L = x, R = x;
    run(d, sr, L, R, blk);
    return L;
}

/** A valódi lánc: a beállítás a process előtt, utána végig. flush: a modulok a legelső mintán, készen állva indulnak. */
static void runChain(const ParamData& d, uint32_t sr, Vec& L, Vec& R, size_t blk = 480, size_t* lat = nullptr, bool flush = false) {
    const auto c = std::make_unique<AetherChain>();
    c->setSampleRate(sr);
    c->applyParamsRT(d);
    if (flush) c->requestFlush();
    for (size_t i = 0; i < L.size(); i += blk) c->process(&L[i], &R[i], std::min(blk, L.size() - i));
    if (lat) *lat = c->dspLatencySamples(static_cast<uint32_t>(blk));
}

static Vec noise(size_t n, unsigned seed, double rmsDb = -18.0) {
    std::mt19937 g(seed);
    std::normal_distribution<double> nd(0.0, dbToAmp(rmsDb));
    Vec v(n);
    for (float& x : v) x = static_cast<float>(std::clamp(nd(g), -1.0, 1.0));
    return v;
}
/** Rózsazaj (Voss-szerű szűrősor helyett: -3 dB/oktáv hat elsőrendű taggal), -18 dBFS RMS. */
static Vec pink(size_t n, unsigned seed) {
    std::mt19937 g(seed);
    std::normal_distribution<double> nd;
    double b[7] = {};
    std::vector<double> y(n);
    double e = 0.0;
    for (double& v : y) {
        const double w = nd(g);
        b[0] = 0.99886 * b[0] + w * 0.0555179; b[1] = 0.99332 * b[1] + w * 0.0750759; b[2] = 0.96900 * b[2] + w * 0.1538520;
        b[3] = 0.86650 * b[3] + w * 0.3104856; b[4] = 0.55000 * b[4] + w * 0.5329522; b[5] = -0.7616 * b[5] - w * 0.0168980;
        v = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362;
        b[6] = w * 0.115926;
        e += v * v;
    }
    const double k = dbToAmp(-18.0) / std::sqrt(e / static_cast<double>(n));
    Vec v(n);
    for (size_t i = 0; i < n; ++i) v[i] = static_cast<float>(y[i] * k);
    return v;
}
static double kLoudness(const Vec& x, double sr, size_t skip) {
    magic::BiquadD a, b;
    magic::designKShelf(a, sr);
    magic::designKHighpass(b, sr);
    double e = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double y = b.process(a.process(x[i]));
        if (i >= skip) e += y * y;
    }
    return 10.0 * std::log10(e / static_cast<double>(x.size() - skip));
}

static const uint32_t kRates[] = { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };

// ------------------------------------------------------------------ érintetlen jel

static void testBitExact() {
    std::printf("[1] Kikapcsolva és 0 %%-nál bitre azonos\n");
    struct Case { const char* name; ParamData d; };
    std::vector<Case> cs;
    { ParamData d = base(); all(d, 20, 15, 8, 6); d.set(kFlagHarmonics, false); cs.push_back({ "kikapcsolva", d }); }
    { ParamData d = base(); all(d, 20, 15, 8, 6); d.harmAmount = 0.0f; d.harmMatch = 1; cs.push_back({ "Mennyi legyen? 0 %", d }); }
    { ParamData d = base(); d.harmMatch = 1; cs.push_back({ "minden csúszka 0", d }); }
    { ParamData d = base(); all(d, 20, 15, 8, 6); d.harmBandOn = 0; cs.push_back({ "minden sáv ki", d }); }
    { ParamData d = tubeParams(0, 0, 0.0f); d.harmMatch = 1; cs.push_back({ "kivezérlés 0 %", d }); }
    for (uint32_t sr : { 44100u, 48000u, 96000u, 192000u, 384000u, 768000u }) {
        const Vec x = noise(sr / 4, 1), y = noise(sr / 4, 2);
        bool ok = true;
        const char* bad = "";
        for (const Case& c : cs) {
            Vec L = x, R = y;
            size_t lat = 1;
            runChain(c.d, sr, L, R, 333, &lat);
            const bool same = std::memcmp(L.data(), x.data(), x.size() * 4) == 0 && std::memcmp(R.data(), y.data(), y.size() * 4) == 0;
            if (!same || lat != 0 || AetherChain::modifiesSignal(c.d)) { ok = false; bad = c.name; }
        }
        CHECK(ok, "%u Hz: %zu eset, a kimenet bájtra a bemenet, késés 0 %s", sr, cs.size(), bad);
    }
    ParamData d = base();
    all(d, 20, 15, 8, 6);
    const Vec x = noise(200000, 3);
    Vec L = x, R = x;
    runChain(d, 705600, L, R);
    CHECK(std::memcmp(L.data(), x.data(), x.size() * 4) == 0, "705,6 kHz: bekapcsolva is érintetlenül átenged");
    Vec M = x, N = x;
    runChain(d, 48000, M, N);
    CHECK(std::memcmp(M.data(), x.data(), x.size() * 4) != 0, "ellenpróba: 48 kHz-en bekapcsolva változik a jel");
}

// ------------------------------------------------------------------ Hangulatok

static void testLevels() {
    // A terv próbája ablakos spektrumból olvasott, ezért az 1 kHz és a 3 kHz aránya nála 0,65 dB-lel nagyobb (-29,8 a
    // beállított -30,5 helyett). Itt ugyanazzal a módszerrel mérünk; a pontos érték az egyenkénti próbában van.
    std::printf("[2] A kísérőhangok szintje a hangerő függvényében (1 kHz, 5/3/1,5/1 %%; terv 2. pont)\n");
    static const double lv[] = { -40, -30, -24, -18, -12, -6, -3 };
    static const double even[7][4] = { { -28.1, -34.1, -42.8, -48.5 }, { -26.3, -30.3, -37.3, -41.0 }, { -26.1, -29.9, -36.7, -40.3 },
        { -26.0, -29.8, -36.5, -40.0 }, { -26.0, -29.8, -36.5, -40.0 }, { -26.0, -29.8, -36.5, -40.0 }, { -26.0, -29.8, -36.5, -40.0 } };
    static const double dyn[7][4] = { { -42.2, -62.1, -84.8, -104.5 }, { -35.5, -48.4, -64.3, -77.1 }, { -32.5, -42.1, -54.7, -64.3 },
        { -29.9, -36.3, -45.8, -52.2 }, { -27.6, -31.4, -38.1, -41.6 }, { -25.9, -28.6, -34.7, -38.1 }, { -25.3, -28.1, -34.5, -38.0 } };
    for (int mode = 0; mode < 2; ++mode) {
        double worst = 0.0;
        for (int i = 0; i < 7; ++i) {
            // Egyetlen széles közép sávban, hogy a sávhatár ne számítson (a terv próbája is sávbontás nélkül mért)
            ParamData d = base();
            all(d, 5.0f, 3.0f, 1.5f, 1.0f);
            d.harmDynamics = mode;
            d.harmBands = 3;
            d.harmXoverHz[0] = 40.0f;
            d.harmXoverHz[1] = 14000.0f;
            const Spectrum s(left(d, 48000, tone(48000, 1.2, { { 1000, lv[i] } })), 48000, 14400);
            const double f1 = s.at(1000);
            for (int k = 0; k < 4; ++k) {
                const double e = s.at(1000.0 * (k + 2)) - f1 - (mode ? dyn : even)[i][k];
                if (std::fabs(e) > std::fabs(worst)) worst = e;
            }
        }
        CHECK(std::fabs(worst) < 0.35, "%s: 28 érték, a legnagyobb eltérés a tervtől %+.2f dB", mode ? "Hangerővel erősödő" : "Egyenletes", worst);
    }
    // Egyenként kapcsolva a többi nem szólal meg
    double worst = -300.0;
    for (int k = 0; k < 4; ++k) {
        ParamData d = base();
        for (auto& b : d.harmPct) b[k] = 5.0f;
        d.harmBands = 3;
        d.harmXoverHz[0] = 40.0f;
        d.harmXoverHz[1] = 14000.0f;
        const Vec y = left(d, 48000, tone(48000, 1.5, { { 1000, -12 } }));
        const double f1 = level(y, 48000, 1000);
        for (int j = 0; j < 4; ++j)
            if (j != k) worst = std::max(worst, level(y, 48000, 1000.0 * (j + 2)) - f1);
        const double h = level(y, 48000, 1000.0 * (k + 2)) - f1;
        CHECK(std::fabs(h + 26.02) < 0.05, "csak a %d. felharmonikus: %.2f dB (5 %% = -26,02)", k + 2, h);
    }
    CHECK(worst < -65.0, "egyenként kapcsolva a többi legfeljebb %.1f dB (a terv legrosszabbja: -71,1)", worst);
}

static void testImd() {
    std::printf("[3] Keveredési mellékhangok (terv 3. pont)\n");
    const Vec x = tone(48000, 1.6, { { 60, -6 }, { 7000, -18 } });
    ParamData d = base();
    all(d, 6, 4, 0, 0);
    const Spectrum s(left(d, 48000, x), 48000, 14400);
    const double c = s.at(7000, 5);
    const double s1 = std::max(s.at(6940, 5), s.at(7060, 5)) - c, s2 = std::max(s.at(6880, 5), s.at(7120, 5)) - c;
    CHECK(s1 < -80.0 && s2 < -80.0, "60 Hz + 7 kHz, 4 sáv: ±60 Hz %.1f dB, ±120 Hz %.1f dB (terv: -86,9 / -88,8)", s1, s2);
    const Vec y = tone(48000, 1.6, { { 19000, -9 }, { 20000, -9 } });
    ParamData h2 = base(), h3 = base();
    h2.harmPct[3][0] = 5.0f;
    h3.harmPct[3][1] = 5.0f;
    const Spectrum a(left(h2, 48000, y), 48000, 14400), b(left(h3, 48000, y), 48000, 14400);
    const double d1 = a.at(1000) - a.at(19000), d18 = b.at(18000) - b.at(19000);
    CHECK(std::fabs(d1 + 40.6) < 1.0 && std::fabs(d18 + 40.7) < 1.0, "19 + 20 kHz: 1 kHz %.1f dB (terv -40,6), 18 kHz %.1f dB (-40,7)", d1, d18);
}

static void testAliasing() {
    std::printf("[4] Tükrözés és a 20 kHz fölötti tartalom (terv 4. pont)\n");
    for (uint32_t sr : kRates) {
        ParamData d = base();
        const float h[4] = { 8, 6, 4, 3 };
        std::copy(h, h + 4, d.harmPct[3]);
        const Spectrum s(left(d, sr, tone(sr, 0.8, { { 15000, -6 } })), sr, sr / 4);
        const double f1 = s.at(15000, 40), m = std::max(s.peak(40, 14800), s.peak(15200, 20000)) - f1;
        CHECK(m < -100.0, "%u Hz, 15 kHz: a legnagyobb új összetevő 20 kHz-ig %.1f dB", sr, m);
    }
    for (uint32_t sr : { 96000u, 192000u, 384000u }) {
        ParamData d = base();
        const float h3[4] = { 3, 2, 0, 0 }, h4[4] = { 8, 5, 1, 1 };
        std::copy(h3, h3 + 4, d.harmPct[2]);
        std::copy(h4, h4 + 4, d.harmPct[3]);
        double m = -300.0;
        for (const Vec& x : { tone(sr, 0.7, { { 21000, -40 }, { 30000, -40 } }), tone(sr, 0.7, { { 40000, -30 } }),
                              tone(sr, 0.7, { { 38000, -30 }, { 45000, -30 } }) })
            m = std::max(m, Spectrum(left(d, sr, x), sr, sr / 4).peak(20, 20000));
        CHECK(m < -110.0, "%u Hz, csak 20 kHz fölötti jel: a hallható sávban legfeljebb %.1f dBFS (terv: -117,9)", sr, m);
    }
}

static void testDcAndGain() {
    std::printf("[5] Egyenáram, hangerő-kiegyenlítés, csúcs (terv 5–7. pont)\n");
    ParamData d = base();
    d.harmPct[0][0] = 10.0f;
    d.harmPct[0][2] = 4.0f;
    const Vec x = tone(48000, 2.0, { { 20, -6 } }), y = left(d, 48000, x);
    double m = 0.0;
    const size_t whole = 48000;   // 20 egész periódus
    for (size_t i = y.size() - whole; i < y.size(); ++i) m += y[i];
    const double dc = toDb(std::fabs(m / static_cast<double>(whole)));
    const double f = Spectrum(y, 48000, 19200).at(20, 3) - Spectrum(x, 48000, 19200).at(20, 3);
    CHECK(dc < -100.0 && std::fabs(f) < 0.01, "20 Hz, 10 / 4 %%: egyenáram %.1f dBFS, az alaphang eltérése %+.4f dB", dc, f);

    // Hangulatok (proba.py) és az erős próba: 1 kHz és rózsazaj, az állandó szorzó értéke
    struct Mood { const char* name; float h[4][4]; double g; };
    static const Mood moods[] = {
        { "Finom melegség", { { 2, 0, 0, 0 }, { 5, 0, 1, 0 }, { 3, 0, 0, 0 }, { 1, 0, 0, 0 } }, -0.00 },
        { "Meleg középhang", { { 3, 0, 0, 0 }, { 10, 1, 3, 0 }, { 7, 1, 2, 0 }, { 1, 0, 0, 0 } }, -0.02 },
        { "Telt mélyek", { { 12, 6, 2, 0 }, { 3, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } }, -0.01 },
        { "Szalagos telítés", { { 2, 8, 0, 2 }, { 2, 9, 0, 3 }, { 1, 5, 0, 2 }, { 0, 2, 0, 0 } }, -0.01 },
        { "erős próba", { { 25, 15, 8, 5 }, { 25, 15, 8, 5 }, { 25, 15, 8, 5 }, { 25, 15, 8, 5 } }, -0.39 },
    };
    const Vec pn = pink(144000, 5), s1 = tone(48000, 3.0, { { 1000, -12 } });
    for (const Mood& q : moods) {
        ParamData p = base();
        std::memcpy(p.harmPct, q.h, sizeof q.h);
        p.harmMatch = 1;
        const auto h = std::make_unique<harm::Harmonics>();
        h->update(p);
        const double g = toDb(h->matchGainTarget());
        const double dp = kLoudness(left(p, 48000, pn), 48000, 14400) - kLoudness(pn, 48000, 14400);
        const double ds = kLoudness(left(p, 48000, s1), 48000, 14400) - kLoudness(s1, 48000, 14400);
        CHECK(std::fabs(g - q.g) < 0.02 && std::fabs(dp) < 0.25 && std::fabs(ds) < 0.35,
              "%s: szorzó %.2f dB (terv %.2f), rózsazaj %+.2f dB, 1 kHz %+.2f dB", q.name, g, q.g, dp, ds);
    }
    ParamData p = base();
    all(p, 20, 15, 8, 6);
    float pk = 0.0f;
    for (float v : left(p, 48000, tone(48000, 0.8, { { 1000, -0.5 } }))) pk = std::max(pk, std::fabs(v));
    CHECK(toDb(pk) < 1.6, "-0,5 dBFS, legnagyobb beállítás: csúcs %+.2f dBFS (terv +1,07; a kiegyenlítés nélkül)", toDb(pk));
}

static void testStereo() {
    std::printf("[6] Sztereó kép: 12 dB-lel féloldalas jel (terv 2. pont, hibrid burkoló)\n");
    for (int mode = 0; mode < 2; ++mode) {
        ParamData d = base();
        all(d, 8, 6, 0, 0);
        d.harmDynamics = mode;
        Vec L = tone(48000, 1.2, { { 1000, -6 } }), R = tone(48000, 1.2, { { 1000, -18 } });
        run(d, 48000, L, R);
        const Spectrum a(L, 48000, 14400), b(R, 48000, 14400);
        const double e1 = a.at(1000) - b.at(1000), e2 = a.at(2000) - b.at(2000), e3 = a.at(3000) - b.at(3000);
        CHECK(std::fabs(e1 - 12) < 0.05 && std::fabs(e2 - 12.06) < 0.1 && std::fabs(e3 - 12.13) < 0.1,
              "%s: L-R %.2f / %.2f / %.2f dB 1 / 2 / 3 kHz-en (terv 12,00 / 12,06 / 12,13)", mode ? "Hangerővel erősödő" : "Egyenletes", e1, e2, e3);
    }
    {
        // A „Hangerővel erősödő” szorzó a két csatorna közös (négyzetes átlag) szintjéből jön: felcserélve is ugyanaz
        ParamData d = base();
        all(d, 8, 6, 0, 0);
        d.harmDynamics = 1;
        d.harmBands = 3;            // egyetlen széles közép sáv: az 1 kHz ne essen sávhatárra
        d.harmXoverHz[0] = 40.0f;
        d.harmXoverHz[1] = 14000.0f;
        const Vec hi = tone(48000, 1.5, { { 1000, -6 } }), lo = tone(48000, 1.5, { { 1000, -18 } });
        Vec L = hi, R = lo, L2 = lo, R2 = hi;
        run(d, 48000, L, R);
        run(d, 48000, L2, R2);
        const double r = std::sqrt(0.5 * (std::pow(dbToAmp(-6), 2) + std::pow(dbToAmp(-18), 2))) / dbToAmp(-12);
        const double want = toDb(0.08 * 1.25 * std::tanh(std::sqrt(r) / 1.25)), got = level(L, 48000, 2000) - level(L, 48000, 1000);
        CHECK(std::fabs(got - want) < 0.05 && L == R2 && R == L2, "közös szint: H2 %.2f dB (képlet %.2f), felcserélt csatornákkal bitre azonos", got, want);
    }
    // Egy oldalon szóló jelből a másik oldalon nem lesz semmi
    ParamData d = base();
    all(d, 20, 15, 8, 6);
    Vec L = noise(48000, 9), R(48000, 0.0f);
    run(d, 48000, L, R);
    float m = 0.0f;
    for (float v : R) m = std::max(m, std::fabs(v));
    CHECK(m == 0.0f, "csak bal jel: a jobb csatorna végig néma");
}

// ------------------------------------------------------------------ késés, blokkméret, valós idejű szabályok

static void testLatency() {
    std::printf("[7] Késés: a jelentett = a mért, minden rátán (terv 8. pont)\n");
    for (uint32_t sr : kRates) {
        size_t got[2] = {}, rep[2] = {};
        bool ok = true;
        for (int mode = 0; mode < 2; ++mode) {
            ParamData d = mode ? tubeParams(0, 0, 0.01f) : base();
            if (!mode) all(d, 0.001f, 0, 0, 0);
            Vec x = noise(sr / 2, 11), L = x, R = x;
            runChain(d, sr, L, R, 480, &rep[mode]);
            // A legkisebb eltérésű egész eltolás a jel végén
            double best = 1e30;
            for (size_t k = 0; k < 1400; ++k) {
                double e = 0.0;
                for (size_t i = x.size() - 4096; i < x.size(); ++i) e += std::pow(static_cast<double>(L[i]) - x[i - k], 2);
                if (e < best) { best = e; got[mode] = k; }
            }
            ok = ok && got[mode] == rep[mode] && rep[mode] == harm::latencyFor(d, sr) && best < 1e-6;
        }
        // A túlmintavételezésé, a 2 ms-os előretekintés 32 belső mintára kerekítve, és a csúcsszint-visszavételé (kb. 1,1 ms)
        const size_t os = harm::oversampling(sr), want = (os == 4 ? 55 : os == 2 ? 47 : 0) + static_cast<size_t>(std::lround(0.002 * sr * static_cast<double>(os) / 32.0)) * 32 / os + harm::retreatDelay(sr);
        CHECK(ok && got[0] == want, "%u Hz: Hangulatok %zu minta (%.2f ms), végfok-modell %zu minta (%.2f ms)", sr, got[0],
              1000.0 * static_cast<double>(got[0]) / sr, got[1], 1000.0 * static_cast<double>(got[1]) / sr);
    }
}

static void testBlocks() {
    std::printf("[8] Blokkmérettől független, foglalás nélkül, sérült jelre visszaáll\n");
    for (int mode = 0; mode < 2; ++mode) {
        ParamData d = mode ? tubeParams(1, 1, 90.0f) : base();
        if (!mode) { all(d, 12, 8, 4, 3); d.harmDynamics = 1; d.harmBands = 5; }
        d.harmTubeLoad = mode ? 2 : 0;
        for (uint32_t sr : { 44100u, 96000u, 384000u }) {
            const Vec x = noise(20000, 21);
            const Vec a = left(d, sr, x, 20000);
            bool same = true;
            for (size_t blk : { size_t{1}, size_t{7}, size_t{64}, size_t{333}, size_t{4096} }) {
                const Vec b = left(d, sr, x, blk);
                same = same && std::memcmp(a.data(), b.data(), a.size() * 4) == 0;
            }
            CHECK(same, "%s, %u Hz: 1 / 7 / 64 / 333 / 4096-os hívással bitre azonos", mode ? "végfok-modell" : "Hangulatok", sr);
        }
    }
    const auto h = std::make_unique<harm::Harmonics>();
    Vec L = noise(48000, 4), R = L;
    ParamData d = base();
    const long before = g_allocs.load();
    for (int step = 0; step < 40; ++step) {
        all(d, static_cast<float>(step % 20), 3, 2, 1);
        d.harmMode = step / 10 % 2;
        d.harmBands = 3 + step % 3;
        d.harmTubeLoad = step % 4;
        d.harmXoverHz[0] = 100.0f + 5.0f * static_cast<float>(step);
        h->update(d);
        if (step % 10 == 0) h->setSampleRate(kRates[step / 10 % 8]);
        h->process(&L[static_cast<size_t>(step) * 1000], &R[static_cast<size_t>(step) * 1000], 1000);
    }
    CHECK(g_allocs.load() == before, "beállítás, rátaváltás és feldolgozás: %ld foglalás", g_allocs.load() - before);

    const auto c = std::make_unique<harm::Harmonics>();
    ParamData q = base();
    all(q, 10, 5, 2, 1);
    c->update(q);
    c->reset();
    Vec a = tone(48000, 1.0, { { 1000, -12 } }), b = a;
    a[10000] = b[10000] = std::nanf("");
    c->process(a.data(), b.data(), a.size());
    bool fin = true;
    for (size_t i = 10000 + c->latency() + 1; i < a.size(); ++i) fin = fin && std::isfinite(a[i]);
    CHECK(fin && c->guardTrips() == 1, "egy NaN minta után a modul magához tér (őr: %u)", c->guardTrips());
}

// ------------------------------------------------------------------ helye a láncban

static void testOrder() {
    std::printf("[9] Hely a láncban: a Bass Enhancer után, a Stereo Tools előtt\n");
    const Vec x = noise(48000, 31, -24.0), y = noise(48000, 32, -24.0);
    ParamData bass = transparentParams(), hd = base(), st = transparentParams();
    bass.set(kFlagBass, true); bass.bassAmountDb = 12.0f;
    all(hd, 15, 10, 5, 3);
    st.set(kFlagStereoTools, true); st.stSlevDb = 6.0f; st.stMlevDb = -3.0f;
    ParamData full = hd;
    full.set(kFlagBass, true); full.bassAmountDb = bass.bassAmountDb;
    full.set(kFlagStereoTools, true); full.stSlevDb = st.stSlevDb; full.stMlevDb = st.stMlevDb;
    // A részek sorban, külön láncokon; az utolsó 24 000 mintán (a bekapcsolás átmenete után) vetjük össze
    const auto seq = [&](std::initializer_list<const ParamData*> order) {
        Vec L = x, R = y;
        for (const ParamData* p : order) runChain(*p, 48000, L, R, 480, nullptr, true);   // a csúcstartás ablaka mindenhol ugyanott kezdődjön
        return L;
    };
    const auto err = [&](const Vec& a, const Vec& b) {
        double e = 0.0;
        for (size_t i = 24000; i < a.size(); ++i) e = std::max(e, std::fabs(static_cast<double>(a[i]) - b[i]));
        return e;
    };
    const Vec f = seq({ &full });
    const double good = err(f, seq({ &bass, &hd, &st })), before = err(f, seq({ &hd, &bass, &st })), after = err(f, seq({ &bass, &st, &hd }));
    CHECK(good < 1e-6 && before > 1e-4 && after > 1e-4, "Bass -> Felharmonikusok -> Stereo Tools: eltérés %.1e (más sorrenddel %.1e / %.1e)", good, before, after);
}

// ------------------------------------------------------------------ kattanás

/** A 1 kHz-es szinusz fölötti (6–20 kHz-es) legnagyobb jel egy rövid ablakban: a kattanás szélessávú. */
static double hfPeak(const Vec& x, size_t from, size_t to) {
    harm::Bq q[4];
    for (int k = 0; k < 4; ++k) q[k].highpass(8000.0, 48000.0, 1.0 / (2.0 * std::cos(kPi * (2 * k + 1) / 16.0)));
    double m = 0.0;
    for (size_t i = from > 4000 ? from - 4000 : 0; i < to; ++i) {
        double v = x[i];
        for (auto& b : q) v = b.step(0, v);
        if (i >= from) m = std::max(m, std::fabs(v));
    }
    return toDb(m);
}

static void testClicks() {
    std::printf("[10] Kattanás paraméterváltásnál (1 kHz, -12 dBFS, a teljes láncon; a 8 kHz fölötti csúcs)\n");
    struct Step { const char* name; void (*edit)(ParamData&); bool fade; };
    static const Step steps[] = {
        { "bekapcsolás", [](ParamData& d) { d.set(kFlagHarmonics, true); }, false },
        { "mértékek 5 -> 20 %", [](ParamData& d) { all(d, 20, 3, 0, 0); }, false },
        { "Mennyi legyen? 100 -> 10 %", [](ParamData& d) { d.harmAmount = 10.0f; }, false },
        { "Mennyi legyen? 10 -> 100 %", [](ParamData& d) { d.harmAmount = 100.0f; }, false },
        { "sávhatár 1000 -> 2500 Hz", [](ParamData& d) { d.harmXoverHz[1] = 2500.0f; }, false },
        { "sávhatár 2500 -> 700 Hz", [](ParamData& d) { d.harmXoverHz[1] = 700.0f; }, false },
        { "Hangerővel erősödő", [](ParamData& d) { d.harmDynamics = 1; }, false },
        { "hangerő-kiegyenlítés be", [](ParamData& d) { d.harmMatch = 1; }, false },
        { "önálló sáv", [](ParamData& d) { d.harmSolo = 2; }, false },
        { "önálló sáv vége", [](ParamData& d) { d.harmSolo = 0; }, false },
        { "5 sáv", [](ParamData& d) { d.harmBands = 5; }, true },
        { "végfok-modell", [](ParamData& d) { d.harmMode = 1; }, true },
        { "kivezérlés 40 -> 100 %", [](ParamData& d) { d.harmTubeDrive = 100.0f; }, false },
        { "kivezérlés 100 -> 5 %", [](ParamData& d) { d.harmTubeDrive = 5.0f; }, false },
        { "ellenütemű", [](ParamData& d) { d.harmTubeTopology = 1; }, true },
        { "csőpár-eltérés 10 %", [](ParamData& d) { d.harmTubeMismatch = 2; }, true },
        { "visszahatás erős", [](ParamData& d) { d.harmTubeLoad = 3; }, true },
        { "Hallod: Eredeti", [](ParamData& d) { d.harmCompare = 1; }, false },
        { "kikapcsolás", [](ParamData& d) { d.set(kFlagHarmonics, false); }, true },   // közben az eredeti szól (A/B)
    };
    const size_t seg = 48000;
    const Vec x = tone(48000, 1.0 * (std::size(steps) + 1), { { 1000, -12 } });
    const auto c = std::make_unique<AetherChain>();
    ParamData d = base();
    d.set(kFlagHarmonics, false);
    all(d, 5, 3, 0, 0);
    c->applyParamsRT(d);
    Vec L = x, R = x;
    for (size_t s = 0; s <= std::size(steps); ++s) {
        if (s > 0) { steps[s - 1].edit(d); c->applyParamsRT(d); }
        for (size_t i = 0; i < seg; i += 480) c->process(&L[s * seg + i], &R[s * seg + i], 480);
    }
    // Viszonyítás: a lánc szokásos le-fel úsztatott modulkapcsolása (Stereo Tools és Limiter, semleges beállítással)
    double refFade = -300.0;
    for (uint32_t flag : { static_cast<uint32_t>(kFlagStereoTools), static_cast<uint32_t>(kFlagLimiter) }) {
        for (size_t phase = 0; phase < 48; phase += 4) {   // a kapcsolás a hullám különböző pontjain
        const auto r = std::make_unique<AetherChain>();
        Vec a = tone(48000, 1.1, { { 1000, -12 } });
        a.erase(a.begin(), a.begin() + static_cast<ptrdiff_t>(phase));
        a.resize(48000);
        Vec b = a;
        ParamData p = transparentParams();
        r->applyParamsRT(p);
        for (size_t i = 0; i < a.size(); i += 480) {
            if (i == 24000) { p.set(flag, true); r->applyParamsRT(p); }
            r->process(&a[i], &b[i], 480);
        }
        refFade = std::max(refFade, hfPeak(a, 24000, 34000));
        }
    }
    double worstGlide = -300.0, worstSmooth = -300.0, worstFade = -300.0;
    const char *ns = "", *nf = "";
    for (size_t s = 1; s <= std::size(steps); ++s) {
        const double v = hfPeak(L, s * seg, s * seg + 46000);
        std::printf("         %-30s %6.1f dBFS%s\n", steps[s - 1].name, v, steps[s - 1].fade ? "  (úsztatott váltás)" : "");
        if (std::strncmp(steps[s - 1].name, "sávhatár", 9) == 0) worstGlide = std::max(worstGlide, v);
        else if (steps[s - 1].fade) { if (v > worstFade) { worstFade = v; nf = steps[s - 1].name; } }
        else if (v > worstSmooth) { worstSmooth = v; ns = steps[s - 1].name; }
    }
    CHECK(worstSmooth < -75.0, "simított változás: legfeljebb %.1f dBFS (%s)", worstSmooth, ns);
    CHECK(worstGlide < -90.0, "sávhatár húzása: legfeljebb %.1f dBFS", worstGlide);
    CHECK(worstFade < refFade + 3.0, "úsztatott váltás: legfeljebb %.1f dBFS (%s), a lánc szokásos kapcsolása %.1f dBFS", worstFade, nf, refFade);
}

/**
 * Zengő akkord: hét egymásba érő, lassan elhaló hang (220–880 Hz), ahogy egy zongora vagy hárfa szól. A csúcsa az átlagának
 * többszöröse; a hangok ötszöröse (4,4 kHz) alatt van minden, amit a modulnak hozzá szabad adnia.
 */
static Vec ringing(double sec, double sr = 48000.0) {
    static const double f[] = { 220.0, 277.18, 329.63, 440.0, 554.37, 659.26, 880.0 };
    Vec v(static_cast<size_t>(sr * sec), 0.0f);
    for (int k = 0; k * 0.3 < sec - 0.5; ++k) {
        const size_t at = static_cast<size_t>(k * 0.3 * sr);
        for (size_t i = at; i < v.size(); ++i) {
            const double t = static_cast<double>(i - at) / sr, in = std::min(t / 0.03, 1.0);
            v[i] += static_cast<float>(0.05 * (0.5 - 0.5 * std::cos(kPi * in)) * std::exp(-t / 1.2) * std::sin(2.0 * kPi * f[k * 3 % 7] * t));
        }
    }
    return v;
}

/**
 * A hozzáadott rész 8 kHz fölötti rövid csúcsai, ahogy hallatszanak: a kimenet és az igazított száraz jel különbsége. Álló
 * beállítással, és közben a sávhatárt, a mértéket vagy mindkettőt húzva, 10 ms-onként állítva (a hallgatási próba 9. tétele).
 */
static void testCrackle() {
    std::printf("[10b] Serceg-e a hozzáadott rész zengő akkordon (8 kHz fölött, csúcs dBFS)\n");
    const Vec x = ringing(8.0);
    double top = 0.0;
    for (float v : x) top = std::max(top, static_cast<double>(std::fabs(v)));
    static const float mid[4][4] = { { 3, 0, 0, 0 }, { 10, 1, 3, 0 }, { 7, 1, 2, 0 }, { 1, 0, 0, 0 } };   // Meleg középhang
    double worst = -300.0;
    for (int dyn = 0; dyn < 2; ++dyn)
        for (int move = 0; move < 4; ++move) {
            ParamData d = base();
            std::memcpy(d.harmPct, mid, sizeof mid);
            d.harmDynamics = dyn;
            const auto h = std::make_unique<harm::Harmonics>();
            const size_t lat = harm::latencyFor(d, 48000);
            Vec L = x, R = x;
            for (size_t i = 0; i < L.size(); i += 480) {
                const double t = static_cast<double>(i) / 48000.0;
                if (move & 1) d.harmXoverHz[1] = static_cast<float>(std::round(400.0 * std::pow(7.5, 0.5 - 0.5 * std::cos(2.0 * kPi * t / 6.0))));
                if (move & 2) d.harmAmount = static_cast<float>(std::round(60.0 + 40.0 * std::sin(2.0 * kPi * t / 4.0)));
                h->update(d);
                h->process(&L[i], &R[i], std::min<size_t>(480, L.size() - i));
            }
            for (size_t i = L.size(); i-- > lat;) L[i] -= x[i - lat];
            const double v = hfPeak(L, 4800, L.size());
            worst = std::max(worst, v);
            static const char* const name[] = { "álló beállítás", "sávhatár 400 – 3000 Hz között húzva", "mérték 20 – 100 % között húzva", "mindkettő húzva" };
            std::printf("         %s, %s: %.1f\n", dyn ? "Hangerővel erősödő" : "Egyenletes", name[move], v);
        }
    CHECK(worst < -75.0, "zengő akkord (csúcs %.1f dBFS): a hozzáadott részben legfeljebb %.1f dBFS a 8 kHz fölötti csúcs", toDb(top), worst);
}

static const struct Mood { const char* name; float h[4][4]; int dyn; } kMoods[] = {   // a gui5/src/dsp/harmonics.ts MOODS táblája
    { "Finom melegség", { { 3, 0, 0, 0 }, { 8, 0, 1.5f, 0 }, { 5, 0, 0, 0 }, { 2, 0, 0, 0 } }, 1 },
    { "Meleg középhang", { { 5, 0, 0, 0 }, { 16, 2, 5, 0 }, { 4, 1.5f, 1, 0 }, { 0, 0, 0, 0 } }, 1 },
    { "Fényes magasak", { { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 4.5f, 3, 0, 0 }, { 12, 7.5f, 1.5f, 0 } }, 0 },
    { "Telt mélyek", { { 20, 15, 8, 4 }, { 15, 7, 3, 1 }, { 3, 0, 0, 0 }, { 0, 0, 0, 0 } }, 1 },
    { "Élénk jelenlét", { { 0, 0, 0, 0 }, { 6, 6, 2, 1 }, { 14, 12, 2, 3 }, { 6, 4, 0, 0 } }, 1 },
    { "Sűrű mélyközép", { { 6, 2, 2, 0 }, { 12, 4, 5, 1 }, { 6, 3, 2, 0 }, { 0, 0, 0, 0 } }, 1 },
    { "Szalagos telítés", { { 2.5f, 10, 0, 2.5f }, { 2.5f, 11, 0, 3.5f }, { 1, 6, 0, 2.5f }, { 0, 2.5f, 0, 0 } }, 1 },
};

/**
 * Hangindítás: a hangok ötszöröse (4,4 kHz) alatt van minden, amit a modulnak hozzá szabad adnia; ami 7 kHz fölött megszólal, az
 * zörej. Zengő akkord rendes és -1 dBFS-es csúccsal, és csendből, 10 ms alatt induló, pengetett hangok, mind a hét hangulattal,
 * mindkét módban. A mérték a hozzáadott rész legzajosabb 5 ms-a a jel átlagos szintjéhez képest.
 */
static void testOnsets() {
    std::printf("[10d] Hangindítás: zörej 7 kHz fölött, 7 hangulat, Egyenletes és Hangerővel erősödő\n");
    for (uint32_t sr : { 44100u, 48000u, 96000u, 384000u }) {
        Vec sig[3] = { ringing(3.0, sr), {}, Vec(static_cast<size_t>(2.4 * sr), 0.0f) };
        float top = 0.0f;
        for (float v : sig[0]) top = std::max(top, std::fabs(v));
        sig[1] = sig[0];
        for (float& v : sig[0]) v *= 0.35f / top;
        for (float& v : sig[1]) v *= 0.891f / top;
        for (size_t i = 0; i < sig[2].size(); ++i) {
            static const double f[] = { 440.0, 660.0, 880.0 };
            const size_t k = i / static_cast<size_t>(0.4 * sr);
            const double t = static_cast<double>(i) / sr - 0.4 * static_cast<double>(k);
            if (t < 0.38) sig[2][i] = static_cast<float>(0.35 * (0.5 - 0.5 * std::cos(kPi * std::min(t / 0.01, 1.0))) * std::exp(-t / 0.1) * std::min(1.0, (0.38 - t) / 0.03) * std::sin(2.0 * kPi * f[k % 3] * t));
        }
        static const char* const names[] = { "zengő akkord", "zengő akkord, -1 dBFS", "pengetés, 10 ms" };
        for (int n = 0; n < 3; ++n) {
            double worst = -300.0;
            const char* who = "";
            double e = 0.0;
            for (float v : sig[n]) e += static_cast<double>(v) * v;
            const double ref = 10.0 * std::log10(e / static_cast<double>(sig[n].size()));
            for (int dyn = 0; dyn < 2; ++dyn)
                for (const Mood& q : kMoods) {
                    ParamData d = base();
                    std::memcpy(d.harmPct, q.h, sizeof q.h);
                    d.harmDynamics = dyn;
                    const Vec y = left(d, sr, sig[n]);
                    const size_t lat = harm::latencyFor(d, sr), win = sr / 200;
                    harm::Bq hp[8];
                    for (int k = 0; k < 8; ++k) hp[k].highpass(7000.0, sr, 1.0 / (2.0 * std::cos(kPi * (2 * k + 1) / 32.0)));
                    double sum = 0.0;
                    for (size_t i = lat; i < y.size(); ++i) {
                        double v = static_cast<double>(y[i]) - sig[n][i - lat];
                        for (auto& b : hp) v = b.step(0, v);
                        sum += v * v;
                        if ((i - lat) % win == win - 1) {
                            const double r = 10.0 * std::log10(sum / static_cast<double>(win) + 1e-30) - ref;
                            if (r > worst) { worst = r; who = q.name; }
                            sum = 0.0;
                        }
                    }
                }
            CHECK(worst < -75.0, "%u Hz, %s: a legzajosabb 5 ms %.1f dB a jelhez képest (%s)", sr, names[n], worst, who);
        }
    }
}

/** Zengő akkord felhangokkal, ahogy egy zongora szól: hangonként `parts` részhang, a k. szintje 1/k, és k szerint gyorsabban hal el. */
static Vec piano(double sec, double sr, int parts, float peak) {
    static const double f[] = { 220.0, 277.18, 329.63, 440.0, 554.37, 659.26, 880.0 };
    Vec v(static_cast<size_t>(sr * sec), 0.0f);
    for (int n = 0; n * 0.3 < sec - 0.5; ++n)
        for (int k = 1; k <= parts; ++k) {
            const double w = 2.0 * kPi * f[n * 3 % 7] * k / sr;
            for (size_t at = static_cast<size_t>(n * 0.3 * sr), i = at; i < v.size(); ++i) {
                const double t = static_cast<double>(i - at) / sr;
                v[i] += static_cast<float>((0.5 - 0.5 * std::cos(kPi * std::min(t / 0.03, 1.0))) / k * std::exp(-t * (0.8 + 0.25 * (k - 1))) * std::sin(w * static_cast<double>(i - at) + k));
            }
        }
    float top = 0.0f;
    for (float x : v) top = std::max(top, std::fabs(x));
    for (float& x : v) x *= peak / top;
    return v;
}

static ParamData moodParams(const Mood& q, int dyn, float amount) {
    ParamData d = base();
    std::memcpy(d.harmPct, q.h, sizeof q.h);
    d.harmDynamics = dyn;
    d.harmAmount = amount;
    d.harmMatch = 1;
    return d;
}

/** Csúcsszint: a hozzáadott rész nem viheti a kimenetet 0 dBFS fölé; ahol nincs túllépés, ott semmi nem változik. */
static void testPeaks() {
    std::printf("[10e] Csúcsszint: a hozzáadott rész visszavétele\n");
    {   // A visszavétel önmagában: túllépés nélkül a hozzáadott rész bitre a késleltetett bemenet
        const auto r = std::make_unique<harm::Retreat>();
        std::mt19937 g(5);
        std::uniform_real_distribution<double> u(-1.0, 1.0);
        bool same = true, tight = true, back = true;
        for (uint32_t sr : { 44100u, 48000u, 96000u, 384000u }) {
            r->setSampleRate(sr);
            const size_t lag = harm::retreatDelay(sr);
            std::vector<double> in(20000), dry(20000);
            for (size_t i = 0; i < in.size(); ++i) {
                dry[i] = 0.7 * u(g);
                in[i] = (i >= 6000 && i < 6400 ? 0.9 : 0.25) * u(g);   // csak itt lép túl
            }
            size_t last = 0;
            for (size_t i = 0; i < in.size(); ++i) {
                const double d[2] = { dry[i], -dry[i] };
                double a[2] = { in[i], -in[i] };
                r->step(d, a, 1.0);
                if (i < lag) continue;
                const double was = in[i - lag], x = dry[i - lag];
                tight = tight && std::fabs(x + a[0]) <= 1.0 + 1e-12 && a[1] == -a[0];
                if (a[0] != was) last = i - lag;
                if (i - lag < 6000 - 2 * lag) same = same && a[0] == was;
            }
            back = back && last > 6400 && last < 6400 + static_cast<size_t>(0.7 * sr) + lag;
            if (6400 + static_cast<size_t>(0.7 * sr) + lag < in.size()) same = same && last < in.size() - 1;
            tight = tight && r->segments() > 0;
        }
        CHECK(same && tight && back, "túllépés nélkül bitre a késleltetett bemenet; túllépésnél legfeljebb 1,0, a két csatornán azonosan");
    }
    double top = 0.0, loud = 0.0, noise = -300.0;
    uint32_t hits = 0, quiet = 0;
    const char* who = "";
    for (uint32_t sr : { 44100u, 48000u, 96000u, 384000u })
        for (const Mood& q : kMoods)
            for (int dyn = 0; dyn < 2; ++dyn) {
                if (sr != 48000 && dyn != q.dyn) continue;   // a másik mód elég egy rátán
                const Vec x = piano(1.2, sr, 12, 1.0f);
                const auto play = [&](const Vec& in, uint32_t& n) {
                    const auto h = std::make_unique<harm::Harmonics>();
                    h->setSampleRate(sr);
                    h->update(moodParams(q, dyn, 100.0f));
                    h->reset();
                    Vec L = in, R = in;
                    for (size_t i = 0; i < L.size(); i += 512) h->process(&L[i], &R[i], std::min<size_t>(512, L.size() - i));
                    n += h->retreats();
                    return L;
                };
                for (float v : play(x, hits)) if (std::fabs(v) > top) { top = std::fabs(v); who = q.name; }
                // A bemenet maga 0 dBFS fölött: a hozzáadott rész nem növeli tovább, a száraz jel megmarad
                Vec over = x;
                for (float& v : over) v *= 1.4f;
                const Vec y = play(over, hits);
                const size_t lat = harm::latencyFor(moodParams(q, dyn, 100.0f), sr);
                for (size_t i = lat; i < y.size(); ++i)
                    if (const double d = std::fabs(over[i - lat]); d > 1.0) loud = std::max(loud, std::fabs(y[i]) / d);
                Vec low = x;
                for (float& v : low) v *= 0.5f;
                play(low, quiet);
                // Zörej: felhang nélküli akkordon, teljes szinten, amikor a visszavétel dolgozik
                Vec c = ringing(1.4, sr);
                float m = 0.0f;
                for (float v : c) m = std::max(m, std::fabs(v));
                double e = 0.0;
                for (float& v : c) { v /= m; e += static_cast<double>(v) * v; }
                const Vec z = play(c, hits);
                harm::Bq hp[8];
                for (int k = 0; k < 8; ++k) hp[k].highpass(7000.0, sr, 1.0 / (2.0 * std::cos(kPi * (2 * k + 1) / 32.0)));
                const size_t win = sr / 200;
                double sum = 0.0;
                for (size_t i = lat; i < z.size(); ++i) {
                    double v = static_cast<double>(z[i]) - c[i - lat];
                    for (auto& b : hp) v = b.step(0, v);
                    sum += v * v;
                    if ((i - lat) % win == win - 1) { noise = std::max(noise, 10.0 * std::log10(sum / static_cast<double>(win) / (e / static_cast<double>(c.size())) + 1e-30)); sum = 0.0; }
                }
            }
    CHECK(top <= 1.0 && hits > 0, "7 hangulat, két mód, 0 dBFS-es, felhangdús akkord, 44,1–384 kHz: a kimenet csúcsa %+.4f dBFS (%s); visszavétel %u szakaszban", toDb(top), who, hits);
    CHECK(loud <= 1.0 + 1e-6, "0 dBFS fölötti bemenet: a hozzáadott rész nem növeli tovább (legfeljebb %+.5f dB)", toDb(loud));
    CHECK(quiet == 0, "-6 dBFS-es bemeneten a visszavétel nem dolgozik");
    CHECK(noise < -75.0, "a visszavétel nem kattan és nem serceg: a legzajosabb 5 ms 7 kHz fölött %.1f dB a jelhez képest", noise);
}

/**
 * A hét hangulat hangolásának őre: a hallgatási próbákon (2026-12-27 és 28) elfogadott hangzás mérőszámai. „Kilógás”: egyszerűsített
 * elfedési mérce, hány dB-lel áll ki a hozzáadott rész a zene mögül (1024-es ablak, Bark-sávok, terjedés +12 / -27 dB sávonként, küszöb
 * -14 dB), az idő és a sávok átlaga; külön a 2,3–4,4 kHz-es sáv, mert ott zavart. Ha ez a teszt bukik, a hangzás változott: előbb
 * hallgatási próba kell, csak utána új számok.
 */
static void testTuning() {
    std::printf("[10f] A hét hangulat hallhatósága és zöreje (az elfogadott hangolás)\n");
    constexpr int W = 1024, H = 256, B = 25;
    const Vec x = piano(4.0, 48000.0, 8, 0.35f);
    magic::Fft fft;
    fft.init(W);
    int band[W / 2 + 1];
    double win[W];
    for (int i = 0; i < W; ++i) win[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (W - 1));
    for (int i = 0; i <= W / 2; ++i) {
        const double f = 48000.0 * i / W;
        band[i] = std::min(B - 1, static_cast<int>(13.0 * std::atan(0.00076 * f) + 3.5 * std::atan((f / 7500.0) * (f / 7500.0))));
    }
    const auto bands = [&](const std::vector<double>& v) {
        std::vector<std::array<double, B>> o;
        std::vector<std::complex<double>> a(W);
        for (size_t at = 0; at + W < v.size(); at += H) {
            for (int i = 0; i < W; ++i) a[static_cast<size_t>(i)] = v[at + static_cast<size_t>(i)] * win[i];
            fft.forward(a);
            std::array<double, B> p{};
            for (int i = 0; i <= W / 2; ++i) p[static_cast<size_t>(band[i])] += std::norm(a[static_cast<size_t>(i)]) / (W * 0.375) / W * 4.0;
            o.push_back(p);
        }
        return o;
    };
    std::vector<double> dry(x.begin(), x.end());
    auto mask = bands(dry);
    for (auto& p : mask) {
        std::array<double, B> t{};
        for (int j = 0; j < B; ++j) {
            for (int i = 0; i < B; ++i) t[static_cast<size_t>(j)] += p[static_cast<size_t>(i)] * std::pow(10.0, (j >= i ? -12.0 * (j - i) : -27.0 * (i - j)) / 10.0);
            t[static_cast<size_t>(j)] = t[static_cast<size_t>(j)] * std::pow(10.0, -1.4) + std::pow(10.0, -9.5);
        }
        p = t;
    }
    // Az elfogadott számok: kilógás 55 %-on, 100 %-on, és a 2,3–4,4 kHz-es sávban 100 %-on (dB)
    static const double want[7][3] = { { 0.297, 0.504, 0.198 }, { 0.546, 0.944, 0.311 }, { 1.283, 2.076, 1.096 }, { 0.542, 0.951, 0.295 }, { 0.552, 1.142, 0.834 }, { 0.503, 0.869, 0.458 }, { 0.346, 0.662, 0.400 } };
    bool ok = true;
    for (int m = 0; m < 7; ++m) {
        double got[3] = {};
        for (int k = 0; k < 2; ++k) {
            ParamData d = moodParams(kMoods[m], kMoods[m].dyn, k ? 100.0f : 55.0f);
            d.harmMatch = 0;
            const Vec y = left(d, 48000, x);
            const size_t lat = harm::latencyFor(d, 48000);
            std::vector<double> a(x.size(), 0.0);
            for (size_t i = lat; i < y.size(); ++i) a[i - lat] = static_cast<double>(y[i]) - x[i - lat];
            const auto p = bands(a);
            double all = 0.0, mid = 0.0;
            for (size_t t = 0; t < p.size(); ++t)
                for (int j = 0; j < B; ++j) {
                    const double r = std::max(0.0, 10.0 * std::log10(p[t][static_cast<size_t>(j)] / mask[t][static_cast<size_t>(j)] + 1e-9));
                    all += r;
                    if (j >= 14 && j < 18) mid += r;
                }
            got[k] = all / static_cast<double>(p.size() * B);
            if (k) got[2] = mid / static_cast<double>(p.size() * 4);
        }
        const bool good = std::fabs(got[0] - want[m][0]) < 0.02 && std::fabs(got[1] - want[m][1]) < 0.02 && std::fabs(got[2] - want[m][2]) < 0.04;
        std::printf("         %-18s %.3f / %.3f, 2,3–4,4 kHz: %.3f%s\n", kMoods[m].name, got[0], got[1], got[2], good ? "" : "  <- eltér az elfogadottól");
        ok = ok && good;
    }
    CHECK(ok, "a kilógás mind a hét hangulatnál az elfogadott (±0,02 dB, a kiemelt sávban ±0,04)");
}

/**
 * 0 % és érték között, a valódi láncon, zengő akkordon: nem kattan, a hang nem halkul el közben (a lánc le-fel úsztatása itt
 * 11–15 dB-es, 5–10 ms-os kihagyást adott), és 0 %-on előtte is, utána is bitre a bemenet szól, késés nélkül.
 */
static void testFromZero() {
    std::printf("[10c] 0 %% -> érték és érték -> 0 %%, zengő akkordon, a teljes láncon\n");
    const Vec x = ringing(4.0), y = [&] { Vec v = x; for (float& s : v) s *= 0.7f; return v; }();
    const size_t t0 = 72000, t1 = 132000;   // itt indul el 0 %-ról, és itt megy vissza
    static const char* const way[] = { "ugrással", "1 %-onként húzva", "a kapcsolóval" };
    double worst = -300.0, dip = 0.0, still = -300.0;
    bool exact = true, lat = true;
    const char* bad = "";
    const auto c = std::make_unique<AetherChain>();
    for (int mode = 0; mode < 3; ++mode)
        for (int w = 0; w < 3; ++w)
            for (size_t phase : { size_t{0}, size_t{17}, size_t{31} }) {   // a hullám különböző pontjain
                ParamData d = mode ? tubeParams(mode - 1, 1, 0.0f) : base();
                if (!mode) all(d, 10, 5, 3, 2);
                d.harmMatch = 1;
                const auto set = [&](float v) {
                    if (w == 2) d.set(kFlagHarmonics, v > 0.0f);
                    (mode ? d.harmTubeDrive : d.harmAmount) = w == 2 ? 60.0f : v;
                    c->applyParamsRT(d);
                };
                const size_t in = x.size() - phase;
                Vec L(x.begin() + static_cast<ptrdiff_t>(phase), x.end()), R(y.begin() + static_cast<ptrdiff_t>(phase), y.end());
                c->setSampleRate(44100);
                c->setSampleRate(48000);
                set(0.0f);
                size_t rep[3] = {};
                for (size_t i = 0; i < in; i += 480) {
                    if (i == t0 - 480) rep[0] = c->dspLatencySamples(480);
                    if (i == t1 - 480) rep[1] = c->dspLatencySamples(480);
                    const size_t from = i >= t1 ? t1 : t0;
                    if (i >= t0 && (w == 1 ? i <= from + 28800 : i == from)) {
                        const float u = w == 1 ? static_cast<float>(i - from) / 28800.0f : 1.0f;
                        set(std::round(60.0f * (from == t0 ? u : 1.0f - u)));
                    }
                    c->process(&L[i], &R[i], std::min<size_t>(480, in - i));
                }
                rep[2] = c->dspLatencySamples(480);
                lat = lat && rep[0] == 0 && rep[2] == 0 && rep[1] == harm::latencyFor([&] { ParamData q = d; q.set(kFlagHarmonics, true); (mode ? q.harmTubeDrive : q.harmAmount) = 60.0f; return q; }(), 48000);
                // Előtte és a kiúszás (0,4 s) után bitre a bemenet
                const size_t back = t1 + (w == 1 ? 28800 : 0) + 19680;
                for (size_t i = 0; i < in; ++i)
                    if ((i < t0 || i >= back) && (std::memcmp(&L[i], &x[i + phase], 4) != 0 || std::memcmp(&R[i], &y[i + phase], 4) != 0)) { exact = false; bad = way[w]; }
                for (size_t from : { t0, t1 }) {
                    const double v = hfPeak(L, from, from + 40000);
                    if (v > worst) worst = v;
                }
                still = std::max(still, hfPeak(L, t1 - 12000, t1 - 480));
                for (size_t i = t0 - 480; i + 960 < in; i += 120) {   // 10 ms-os szint a (0 és a teljes késés között illesztett) bemenetéhez képest
                    double a = 0.0, e = 300.0;
                    for (size_t j = i; j < i + 480; ++j) a += std::pow(static_cast<double>(L[j]), 2);
                    for (size_t k = 0; k <= 210; k += 10) {
                        double b = 0.0;
                        for (size_t j = i; j < i + 480; ++j) b += std::pow(static_cast<double>(x[j + phase - k]), 2);
                        if (const double q = 10.0 * std::log10(a / b); std::fabs(q) < std::fabs(e)) e = q;
                    }
                    if (std::fabs(e) > std::fabs(dip)) dip = e;
                }
            }
    CHECK(worst < -80.0, "Hangulatok, egyvégű és ellenütemű végfok; ugrással, húzva, kapcsolóval: a 8 kHz fölötti csúcs legfeljebb %.1f dBFS (álló beállítással %.1f)", worst, still);
    CHECK(std::fabs(dip) < 1.5, "a hang közben végig szól: a 10 ms-os szint legfeljebb %+.2f dB-lel tér el a bemenetétől", dip);
    CHECK(exact && lat, "0 %%-on előtte és utána bitre a bemenet, a késés 0; értékkel a szokásos %s", bad);
}

// ------------------------------------------------------------------ végfok-modell

/** A jelleggörbe felharmonikusai: a kimenet spektrumából, az alaphanghoz képest. */
static std::array<double, 4> tubeHarmonics(const ParamData& d, double db) {
    const Vec y = left(d, 48000, tone(48000, 1.6, { { 1000, db } }));
    std::array<double, 4> h{};
    for (int k = 0; k < 4; ++k) h[static_cast<size_t>(k)] = level(y, 48000, 1000.0 * (k + 2)) - level(y, 48000, 1000);
    return h;
}

static void testTube() {
    std::printf("[11] Végfok-modell: a felharmonikusok a csőegyenletek független számításához (ATNEZES.md)\n");
    const float nominal = static_cast<float>(harm::kTubeRealistic);
    {
        // Egy másik megoldó értékei (belső jegyzet, csoves-modell-2026-12-27): 350 V, 4000 ohm; 0 / -6 / -12 dB kivezérlés
        static const double lv[3] = { 0, -6, -12 }, want[3][4] = { { -25.1, -36.5, -71.2, -56.5 }, { -31.6, -52.0, -79.0, -85.9 },
                                                                   { -37.8, -64.7, -97.0, -110.8 } };
        for (int i = 0; i < 3; ++i) {
            const auto h = tubeHarmonics(tubeParams(0, 0, nominal), lv[i]);
            bool ok = true;
            for (size_t k = 0; k < 4; ++k) ok = ok && std::fabs(h[k] - want[i][k]) < (want[i][k] < -90 ? 1.5 : 0.3);
            CHECK(ok, "egyvégű, %.0f dB: H2 %.1f  H3 %.1f  H4 %.1f  H5 %.1f dB (számítás: %.1f / %.1f / %.1f / %.1f)", lv[i], h[0], h[1], h[2], h[3],
                  want[i][0], want[i][1], want[i][2], want[i][3]);
        }
    }
    {
        // Ellenütemű, állandósult munkaponttal: egy másik megoldó (ellenorzes_munkapont.py) értékei; 0 / 5 / 10 % csőpár-eltérés
        static const double lv[3] = { 0, -6, -12 }, want[3][3][4] = {
            { { -200, -33.31, -200, -51.89 }, { -200, -44.53, -200, -74.51 }, { -200, -56.30, -200, -98.12 } },
            { { -54.09, -33.40, -79.61, -52.05 }, { -59.51, -44.64, -96.09, -74.73 }, { -65.36, -56.42, -113.52, -98.36 } },
            { { -48.45, -33.49, -74.17, -52.21 }, { -53.90, -44.74, -90.74, -74.94 }, { -59.76, -56.53, -108.19, -98.60 } } };
        for (int mm = 0; mm < 3; ++mm)
            for (int i = 0; i < 3; ++i) {
                const auto h = tubeHarmonics(tubeParams(1, mm, nominal), lv[i]);
                const double* w = want[mm][i];
                bool ok = true;
                for (size_t k = 0; k < 4; ++k)
                    ok = ok && (w[k] < -150 ? h[k] < -130 : std::fabs(h[k] - w[k]) < (w[k] < -90 ? 1.5 : 0.3));
                CHECK(ok, "ellenütemű, eltérés %d %%, %.0f dB: H2 %.1f  H3 %.1f  H4 %.1f  H5 %.1f dB (számítás: %.1f / %.1f / %.1f / %.1f)", 5 * mm, lv[i],
                      h[0], h[1], h[2], h[3], w[0], w[1], w[2], w[3]);
            }
    }
    {
        // A kivezérlés és a jel szintje ugyanazt a görbeszakaszt járja be
        const auto a = tubeHarmonics(tubeParams(0, 0, nominal * 0.5f), 0.0), b = tubeHarmonics(tubeParams(0, 0, nominal), -6.0206);
        CHECK(std::fabs(a[0] - b[0]) < 0.05 && std::fabs(a[1] - b[1]) < 0.1, "fele kivezérlés = 6 dB-lel halkabb jel (H2 %.2f / %.2f dB)", a[0], b[0]);
    }
    {
        // Pillanatnyi görbe: a kimenet a görbe szerint, a 7 kHz-es jel mély hang általi hullámzásával együtt
        const Vec x = tone(48000, 1.0, { { 60, -8 }, { 7000, -14 } });
        const ParamData d = tubeParams(0, 0, nominal);
        const Vec y = left(d, 48000, x);
        const size_t lat = harm::latencyFor(d, 48000);
        const auto& t = harm::tables();
        double e = 0.0, w = 0.0, dc = 0.0;
        const size_t a = 24000, n = 24000;   // egész periódusok
        std::vector<double> f(n);
        for (size_t i = 0; i < n; ++i) { f[i] = harm::Tables::eval(t.seg[0], x[a + i - lat]); dc += f[i]; }
        for (size_t i = 0; i < n; ++i) {
            const double v = f[i] - dc / static_cast<double>(n);
            w += v * v;
            e += std::pow(static_cast<double>(y[a + i]) - x[a + i - lat] - v, 2);
        }
        CHECK(10 * std::log10(e / w) < -12.0, "60 Hz + 7 kHz: a hozzáadott rész időben is a görbét követi (maradék %.1f dB)", 10 * std::log10(e / w));
    }
}

/** Amit a felület élőben kap: a bemenő csúcs, és a görbéből számolt H2–H5 a kimeneten mérthez képest. */
static void testLive() {
    std::printf("[11b] Élő értékek: bemenő csúcs, a kiadott H2–H5 a kimeneten mérthez\n");
    double worst = 0.0, peakErr = 0.0;
    for (int top = 0; top < 2; ++top)
        for (float drive : { 33.0f, 66.6667f, 100.0f })
            for (double db : { -12.0, -1.0 }) {
                const ParamData d = tubeParams(top, 2, drive);
                const Vec x = tone(48000, 1.6, { { 1000, db } });
                Vec L = x, R = x;
                const auto h = std::make_unique<harm::Harmonics>();
                h->update(d);
                h->reset();
                for (size_t i = 0; i < L.size(); i += 480) h->process(&L[i], &R[i], 480);
                peakErr = std::max(peakErr, std::fabs(h->inputPeak() / (dbToAmp(db) * drive / harm::kTubeRealistic) - 1.0));
                double c[4];
                harm::curveHarmonics(harm::curveIndex(d), h->inputPeak(), c, h->biasShift());
                for (int k = 0; k < 4; ++k) {
                    const double m = level(L, 48000, 1000.0 * (k + 2)) - level(L, 48000, 1000);
                    if (m > -90.0) worst = std::max(worst, std::fabs(m - c[k]));
                }
            }
    CHECK(peakErr < 0.01 && worst < 0.25, "12 eset: a csúcs eltérése legfeljebb %.2f %%, a H2–H5 eltérése legfeljebb %.2f dB", 100 * peakErr, worst);
}

/** M1b: az ellenütemű munkapont lassú eltolódása (a várt értékek: ellenorzes_munkapont.py, független megoldó). */
static void testBias() {
    std::printf("[11c] Ellenütemű: a munkapont a csövek átlagáramát követi\n");
    const float nominal = static_cast<float>(harm::kTubeRealistic);
    const auto make = [](const ParamData& d) {
        auto h = std::make_unique<harm::Harmonics>();
        h->update(d);
        h->reset();
        return h;
    };
    {
        // Az adatlap két pontja: 23,2 és 48 V (rács-rács, effektív) = a névleges 0,5337- és 1,1041-szerese; a drive 100 % = 1,5
        double g[2];
        for (int i = 0; i < 2; ++i) {
            const double db = toDb((i ? 1.10408 : 0.53364) / 1.5);
            g[i] = level(left(tubeParams(1, 0, 100.0f), 48000, tone(48000, 1.6, { { 1000, db } })), 48000, 1000) - db;
        }
        const double ch = 100.0 * (dbToAmp(g[1] - g[0]) - 1.0);
        CHECK(ch < -2.2 && ch > -3.0, "tartós szinusz, 23 -> 48 V: az erősítés %.2f %%-kal változik (másik megoldó: -2,6; adatlap: -5,8; állandó munkaponttal +3,9)", ch);
    }
    {
        // A „valósághű” tartomány teteje: teljes szinusznál nem torzít többet az adatlap legnagyobb értékénél (1,8 %)
        const auto thd = [](double drive, int mm) {
            const auto q = tubeHarmonics(tubeParams(1, mm, static_cast<float>(drive)), 0.0);
            double s = 0.0;
            for (double v : q) s += dbToAmp(v) * dbToAmp(v);
            return 100.0 * std::sqrt(s);
        };
        const double lim = thd(harm::kTubeLimitPushPull, 1), worst = std::max({ lim, thd(harm::kTubeLimitPushPull, 0), thd(harm::kTubeLimitPushPull, 2) }), over = thd(harm::kTubeLimitPushPull + 2.0, 1);
        CHECK(worst <= 1.80 && lim > 1.70 && over > 1.80, "a valósághű határon (59 %%) a torzítás %.2f %% (adatlap: 1,80), 61 %%-nál már %.2f %%", worst, over);
    }
    {
        // Belépő halk hang: a kör időállandója Rk·C / (1 + Rk·gk) = 110 / 5,31 = 20,7 ms; utána csendben visszatér
        const auto h = make(tubeParams(1, 0, nominal));
        Vec L = tone(48000, 1.0, { { 1000, -12 } }), R = L;
        double t63 = 0.0, end = 0.0;
        std::vector<double> s;
        for (size_t i = 0; i + 48 <= L.size(); i += 48) { h->process(&L[i], &R[i], 48); s.push_back(h->biasShift()); }
        end = s.back();
        while (t63 < static_cast<double>(s.size()) && s[static_cast<size_t>(t63)] < end * (1.0 - std::exp(-1.0))) t63 += 1.0;
        const double lag = 1000.0 * static_cast<double>(harm::latencyFor(tubeParams(1, 0, nominal), 48000)) / 96000.0;
        CHECK(std::fabs(end - 0.162) < 0.01 && std::fabs(t63 - lag - 20.7) < 3.0, "-12 dBFS: %.3f V eltolódás (várt 0,162), időállandó %.0f ms (várt 20,7)", end, t63 - lag);
        Vec z(48000, 0.0f), q = z;
        h->process(z.data(), q.data(), z.size());
        CHECK(h->biasShift() == 0.0, "1 s csend után a munkapont pontosan a nyugalmi");
    }
    {
        // A két csatorna két külön végfok: a hangos bal nem változtat a jobb oldalon
        const Vec loud = tone(48000, 0.5, { { 400, 0 } }), soft = tone(48000, 0.5, { { 1000, -20 } });
        ParamData d = tubeParams(1, 1, 100.0f);
        const auto a = make(d), b = make(d);
        Vec l1 = loud, r1 = soft, l2(loud.size(), 0.0f), r2 = soft;
        a->process(l1.data(), r1.data(), l1.size());
        b->process(l2.data(), r2.data(), l2.size());
        CHECK(r1 == r2 && a->biasShift() > 3.0, "a bal csatorna %.1f V-os eltolódása a jobbat nem érinti (bitre azonos)", a->biasShift());
    }
    {
        // Szélső eset: teljes, túlvezérelt négyszög; a kimenet véges, az eltolódás a táblázaton belül marad
        const auto h = make(tubeParams(1, 2, 100.0f));
        Vec L(48000), R;
        for (size_t i = 0; i < L.size(); ++i) L[i] = i / 480 % 2 ? -2.0f : 2.0f;
        R = L;
        h->process(L.data(), R.data(), L.size());
        const bool fin = std::all_of(L.begin(), L.end(), [](float v) { return std::isfinite(v) && std::fabs(v) < 8.0f; });
        const auto se = make(tubeParams(0, 0, 100.0f));
        Vec x = tone(48000, 0.2, { { 100, 0 } }), y = x;
        se->process(x.data(), y.data(), x.size());
        CHECK(fin && h->guardTrips() == 0 && h->biasShift() <= 12.0 && h->biasShift() > 8.0 && se->biasShift() == 0.0,
              "+6 dBFS négyszög: véges, %.1f V eltolódás; az egyvégű kapcsolásnál nincs eltolódás", h->biasShift());
    }
    {
        const auto at = [&](double f) {
            const Vec y = left(tubeParams(1, 0, nominal), 48000, tone(48000, 2.0, { { f, 0 } }));
            return level(y, 48000, 3 * f) - level(y, 48000, f);
        };
        const double lo = at(40), mid = at(1000);
        CHECK(lo < mid + 1.0 && lo > mid - 3.0, "40 Hz-en is áthidal a kondenzátor: H3 %.1f dB (1 kHz-en %.1f)", lo, mid);
    }
}

static void testLoad() {
    std::printf("[12] A hangszóró visszahatása: a tipikus kétutas impedancia (csoves-modell TERV.md)\n");
    static const double ohm[3] = { 0.6, 1.5, 2.5 }, swing[3] = { 0.40, 0.92, 1.42 };
    const auto z = [](double f) {
        std::complex<double> v(5.6, 2 * kPi * f * 0.00018);
        for (const auto& p : { std::array<double, 3>{ 32, 12.5, 4.5 }, { 78, 15.5, 3.8 }, { 2200, 8.5, 1.4 } })
            v += p[1] / std::complex<double>(1.0, p[2] * (f / p[0] - p[0] / f));
        return v;
    };
    for (uint32_t sr : { 44100u, 192000u }) {
        for (int k = 0; k < 3; ++k) {
            ParamData d = tubeParams(0, 0, 0.0f);
            d.harmTubeLoad = k + 1;
            // Impulzusválasz, majd DFT
            Vec x(sr, 0.0f);
            x[100] = 0.5f;
            const Vec y = left(d, sr, x);
            const auto mag = [&](double f) {
                std::complex<double> s;
                for (size_t i = 0; i < y.size(); ++i) s += static_cast<double>(y[i]) * std::polar(1.0, -2 * kPi * f * static_cast<double>(i) / sr);
                return toDb(std::abs(s) / 0.5);
            };
            const auto want = [&](double f) { return toDb(std::abs(z(f) / (z(f) + ohm[k]))); };
            double err = 0.0, errHi = 0.0, lo = 1e9, hi = -1e9;
            for (int i = 0; i <= 80; ++i) {
                const double f = 20.0 * std::pow(1000.0, i / 80.0);
                if (f > 8000.0) {
                    const double m = mag(f);
                    errHi = std::max(errHi, std::fabs(m - want(f) + want(1000)));
                    hi = std::max(hi, m);
                    continue;
                }
                const double m = mag(f), w = want(f) - want(1000);
                err = std::max(err, std::fabs(m - w));
                lo = std::min(lo, m);
                hi = std::max(hi, m);
            }
            CHECK(err < 0.06 && errHi < 0.45 && std::fabs(0.5 * (hi - lo) - swing[k]) < 0.06,
                  "%u Hz, %.1f ohm: ±%.2f dB (terv ±%.2f), eltérés 8 kHz-ig %.3f dB, 8–20 kHz %.2f dB", sr, ohm[k], 0.5 * (hi - lo), swing[k], err, errHi);
        }
    }
    const Vec pn = pink(192000, 6);
    double worst = 0.0;
    for (int k = 1; k <= 3; ++k) {
        ParamData d = tubeParams(1, 1, 66.0f);
        d.harmTubeLoad = k;
        d.harmMatch = 1;
        const double e = kLoudness(left(d, 48000, pn), 48000, 14400) - kLoudness(pn, 48000, 14400);
        if (std::fabs(e) > std::fabs(worst)) worst = e;
    }
    CHECK(std::fabs(worst) < 0.15, "azonos hangerővel: rózsazajon legfeljebb %+.2f dB eltérés", worst);
}

// ------------------------------------------------------------------ mentett beállítás

static void testParams() {
    std::printf("[13] Mentett beállítások: v18 -> v19, határok\n");
    ParamData o = transparentParams();
    o.flags = kFlagInitialized | kFlagEq | kFlagBass | kFlagPhaseSmooth | kFlagHarmonics;   // az utolsó bit a v18-ban szemét
    o.preampDb = -4.0f;
    o.psCount = 2;
    o.psF0Hz[1] = 66.0f;
    all(o, 9, 9, 7, 5);   // a v18-as fájlba nem fér bele
    ParamData r{}, bad{};
    const bool ok = loadParamBytes(reinterpret_cast<const char*>(&o), kParamSizeV18, 18, static_cast<uint32_t>(kParamSizeV18), r);
    const ParamData def{};
    ParamData cmp = o;
    cmp.set(kFlagHarmonics, false);
    CHECK(ok && std::memcmp(&r, &cmp, kParamSizeV18) == 0 && !r.has(kFlagHarmonics) &&
              std::memcmp(reinterpret_cast<const char*>(&r) + kParamSizeV18, reinterpret_cast<const char*>(&def) + kParamSizeV18,
                          sizeof(ParamData) - kParamSizeV18) == 0,
          "v18-as fájl: minden régi bájt azonos, a Felharmonikusok ki, alapértékekkel");
    CHECK(!loadParamBytes(reinterpret_cast<const char*>(&o), sizeof o, 18, sizeof o, bad), "v18-as fejléc v19-es mérettel elutasítva");
    ParamData n = o;
    n.harmMode = 1; n.harmBands = 5; n.harmTubeLoad = 3; n.harmTubeDrive = 71.5f; n.harmCompare = 1; n.harmSolo = 3;
    const bool ok2 = loadParamBytes(reinterpret_cast<const char*>(&n), sizeof n, kParamLayoutVersion, sizeof n, r);
    ParamData w = n;
    w.harmCompare = 0; w.harmSolo = 0;
    CHECK(ok2 && std::memcmp(&r, &w, sizeof r) == 0, "v19-es fájl bájtra azonosan vissza; az A/B és az önálló sáv nem marad bekapcsolva");

    ParamData s = base();
    s.harmMode = 7; s.harmBands = 9; s.harmAmount = std::nanf(""); s.harmTubeDrive = 900.0f; s.harmSolo = 8; s.harmTubeMismatch = -4;
    s.harmXoverHz[0] = 9000.0f; s.harmXoverHz[1] = 100.0f; s.harmXoverHz[2] = INFINITY; s.harmXoverHz[3] = 1.0f;
    all(s, 99, 99, 99, 99);
    s.harmPct[1][1] = std::nanf("");
    s.harmPct[2][0] = -3.0f;
    sanitizeParams(s);
    bool asc = s.harmXoverHz[0] >= 40.0f && s.harmXoverHz[3] <= 14000.0f;
    for (int i = 1; i < 4; ++i) asc = asc && s.harmXoverHz[i] >= 1.2499f * s.harmXoverHz[i - 1];
    CHECK(asc && s.harmMode == 1 && s.harmBands == 5 && s.harmAmount == 100.0f && s.harmTubeDrive == 100.0f && s.harmSolo == 0 &&
              s.harmTubeMismatch == 0 && s.harmPct[0][0] == 20.0f && s.harmPct[0][3] == 6.0f && s.harmPct[1][1] == 0.0f && s.harmPct[2][0] == 0.0f,
          "határok: növekvő sávhatárok (%.0f / %.0f / %.0f / %.0f Hz), a mérték legfeljebb 20 / 15 / 8 / 6 %%, NaN -> alap", s.harmXoverHz[0],
          s.harmXoverHz[1], s.harmXoverHz[2], s.harmXoverHz[3]);
    const float def4[4] = { 150, 1000, 5000, 10000 };
    ParamData t{};
    sanitizeParams(t);
    CHECK(std::memcmp(t.harmXoverHz, def4, sizeof def4) == 0 && !harm::active(t), "az alapérték változatlan, és kikapcsolva nem hat");
}

// ------------------------------------------------------------------ terhelés

#if defined(CLOCK_THREAD_CPUTIME_ID) && !defined(_WIN32)
static double cpuNow() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}
static void bench() {
    std::printf("Felharmonikusok, egy mag CPU-ideje a hang idejéhez képest (3 mérés legkisebbje, 512-es blokk)\n");
    std::printf("  %8s  %10s  %10s  %10s  %10s\n", "Hz", "4 sáv", "5 sáv, din.", "egyvégű", "ellenüt.+vh.");
    for (uint32_t sr : kRates) {
        double res[4];
        for (int k = 0; k < 4; ++k) {
            ParamData d = k < 2 ? base() : tubeParams(k - 2, 1, 66.0f);
            if (k < 2) { all(d, 12, 8, 4, 3); d.harmBands = 4 + k; d.harmDynamics = k; }
            if (k == 3) d.harmTubeLoad = 3;
            d.harmMatch = 1;
            const auto h = std::make_unique<harm::Harmonics>();
            h->setSampleRate(sr);
            h->update(d);
            h->reset();
            const Vec x = pink(sr * 2, 8);
            res[k] = 1e9;
            for (int rep = 0; rep < 3; ++rep) {
                Vec L = x, R = x;
                ee::DspScope scope;
                const double t0 = cpuNow();
                for (size_t i = 0; i + 512 <= L.size(); i += 512) h->process(&L[i], &R[i], 512);
                res[k] = std::min(res[k], (cpuNow() - t0) / 2.0);
            }
        }
        std::printf("  %8u  %8.2f %%  %8.2f %%  %8.2f %%  %8.2f %%\n", sr, 100 * res[0], 100 * res[1], 100 * res[2], 100 * res[3]);
    }
    // Csend után nem lassul (denormálok)
    ParamData d = base();
    all(d, 12, 8, 4, 3);
    const auto h = std::make_unique<harm::Harmonics>();
    h->update(d);
    h->reset();
    Vec L = pink(48000, 8), R = L, z(48000 * 4, 0.0f), z2 = z;
    h->process(L.data(), R.data(), L.size());
    const double t0 = cpuNow();
    h->process(z.data(), z2.data(), z.size());   // DspScope nélkül: a modul saját védelme
    std::printf("  csend zene után, 48 kHz, FTZ nélkül: %.2f %%\n", 100 * (cpuNow() - t0) / 4.0);
}
#else
static void bench() { std::printf("a --bench itt nem érhető el\n"); }
#endif

int main(int argc, char** argv) {
    ee::initDsp();
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) { bench(); return 0; }
    testBitExact();
    testLevels();
    testImd();
    testAliasing();
    testDcAndGain();
    testStereo();
    testLatency();
    testBlocks();
    testOrder();
    testClicks();
    testCrackle();
    testOnsets();
    testPeaks();
    testTuning();
    testFromZero();
    testTube();
    testLive();
    testBias();
    testLoad();
    testParams();
    std::printf("\n%d rendben, %d hiba\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
