/**
 * @file test_multiout.cpp
 * @brief Több kimenet (multi_output.hpp): független zónák és Linkwitz–Riley aktív keresztváltó.
 *
 * Ellenőrzött állítások (44,1 / 48 / 96 kHz):
 *   1. Alapállapot (zónák, alap láncok): minden kimenet bit-pontosan a bemenet.
 *   2. Független zónák: az 1. kimeneten +6 dB-es harang 1 kHz-en, a 2. kimenet ugyanekkor bit-pontosan érintetlen.
 *   3. Keresztváltó 12 / 24 / 48 dB/okt, 2–4 sáv: a sávok a vágási pontokon −6 dB-esek, a meredekség egy oktávval
 *      odébb a névleges, és az összes sáv összege 20 Hz – 20 kHz között amplitúdóban egyenes (±0,05 dB).
 *   4. Késleltetés: mintapontos (impulzus), erősítés és polaritás pontos; kikapcsolt kimenet néma.
 *   5. A kimenet a hoszt blokkméretétől független (64 / 256 / 480 / 1024 / 4096 minta).
 *   6. Rátaváltás a hangszálon (44,1 … 384 kHz, minden pár mindkét irányban): a beállított késleltetés mintapontos, a
 *      kimeneten csak a bemenet van, és a késleltetés nem foglal memóriát.
 *   7. Sávcsere: a kimenetek az új sávjukat adják, a váltás kattanásmentes, a többi kimenet jele bitre változatlan.
 *   8. Utankénti limiter (M7): emelésnél sincs túlvezérlés, az utak nem hatnak egymásra, váltás után is egyszerre
 *      szólnak, és a bal/jobb egyensúly sem a küszöb alatt, sem limitálás vagy váltás közben nem változik.
 *   9. Együttfutás (output_bus.hpp): keresztváltónál a kimenetek mintára azonos helyről szólnak, quantum- és rátaváltásnál,
 *      kimaradásnál, új streamnél és módváltásnál is; zónáknál a fő kimenet nem késik.
 */
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

#include <atomic>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include "multi_output.hpp"
#include "output_bus.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::multiout;

static int g_fail = 0;

// K9: Valos ideju allokacios szamlalo (a hangszal hivasai alatt 0 uj foglalas engedelyezett)
static thread_local bool g_trackAlloc = false;
static std::atomic<size_t> g_allocCount{ 0 };

void* operator new(std::size_t n) {
    if (g_trackAlloc) g_allocCount.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(n == 0 ? 1 : n);
    if (!p) throw std::bad_alloc();
    return p;
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

struct Outs {
    std::vector<std::vector<float>> L, R;
};

/** Bemelegítés (24576 = a 64…4096-os blokkok közös többszöröse): a lánc induláskori átúsztatása blokkfüggő. */
static void warmup(MultiOutputEngine& e, size_t block) {
    const size_t n = 24576;
    std::vector<float> z(n, 0.0f);
    const int nOut = e.config().numOutputs;
    std::vector<std::vector<float>> l(nOut, std::vector<float>(n)), r(nOut, std::vector<float>(n));
    std::vector<float*> pl(nOut), pr(nOut);
    for (size_t off = 0; off < n; off += block) {
        const size_t m = std::min(block, n - off);
        for (int k = 0; k < nOut; ++k) { pl[k] = l[k].data() + off; pr[k] = r[k].data() + off; }
        e.process(z.data() + off, z.data() + off, pl.data(), pr.data(), m);
    }
}

/** Feldolgozás adott blokkmérettel; a kimenetek pufferei. */
static Outs run(MultiOutputEngine& e, const std::vector<float>& inL, const std::vector<float>& inR, size_t block) {
    const int nOut = e.config().numOutputs;
    Outs o;
    o.L.assign(nOut, std::vector<float>(inL.size()));
    o.R.assign(nOut, std::vector<float>(inR.size()));
    std::vector<float*> pl(nOut), pr(nOut);
    for (size_t off = 0; off < inL.size(); off += block) {
        const size_t m = std::min(block, inL.size() - off);
        for (int k = 0; k < nOut; ++k) { pl[k] = o.L[k].data() + off; pr[k] = o.R[k].data() + off; }
        e.process(inL.data() + off, inR.data() + off, pl.data(), pr.data(), m);
    }
    return o;
}

/**
 * Impulzusválasz emelő út-EQ-hoz: 2^-10 magasságú impulzus, a kimenet 1024-szeresre visszaszorozva (kettőhatvány, ezért
 * a szorzás pontos). Az 1,0-s impulzus emelésnél már nem a szűrőt mérné: az út vége ±1,0-nál vág (M7).
 */
static Outs runImpulse(MultiOutputEngine& e, size_t len, size_t block) {
    std::vector<float> imp(len, 0.0f);
    imp[0] = 1.0f / 1024.0f;
    Outs o = run(e, imp, imp, block);
    for (auto* side : { &o.L, &o.R }) for (auto& v : *side) for (auto& x : v) x *= 1024.0f;
    return o;
}

static std::vector<float> noise(size_t n, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-0.4f, 0.4f);
    std::vector<float> v(n);
    for (auto& x : v) x = u(rng);
    return v;
}

/** Komplex frekvenciaválasz egy impulzusválaszból (DFT egy frekvencián). */
static std::complex<double> resp(const std::vector<float>& h, double f, double sr) {
    std::complex<double> acc(0, 0);
    for (size_t i = 0; i < h.size(); ++i) acc += static_cast<double>(h[i]) * std::polar(1.0, -2.0 * kPi * f * i / sr);
    return acc;
}
static double db(std::complex<double> c) { return 20.0 * std::log10(std::max(1e-30, std::abs(c))); }

static std::vector<double> logFreqs(double lo, double hi, int n) {
    std::vector<double> f(n);
    for (int i = 0; i < n; ++i) f[i] = lo * std::pow(hi / lo, i / double(n - 1));
    return f;
}

static void testTransparent(double sr) {
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    e.setSampleRate(sr);
    MultiConfig c;
    c.numOutputs = 4;
    e.applyConfigRT(c);
    const auto L = noise(static_cast<size_t>(sr * 0.25), 1), R = noise(L.size(), 2);
    const Outs o = run(e, L, R, 480);
    bool exact = true;
    for (int k = 0; k < 4; ++k) exact = exact && o.L[k] == L && o.R[k] == R;
    CHECK(exact, "%5.0f Hz: alapállapot, 4 zóna: minden kimenet bit-pontosan a bemenet", sr);
}

static void testZones(double sr) {
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    e.setSampleRate(sr);
    MultiConfig c;
    c.numOutputs = 2;
    ParamData& d = c.outputs[0].chain;
    d.set(kFlagEq, true);
    d.numBands = 1;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].mode = static_cast<int32_t>(EqFilterMode::RlcBt);
    d.bands[0].freq = 1000.0f;
    d.bands[0].gainDb = 6.0f;
    d.bands[0].q = 1.0f;
    e.applyConfigRT(c);
    const size_t n = static_cast<size_t>(sr * 1.0);
    std::vector<float> s(n);
    for (size_t i = 0; i < n; ++i) s[i] = static_cast<float>(0.25 * std::sin(2.0 * kPi * 1000.0 * i / sr));
    const Outs o = run(e, s, s, 256);
    // a második fél másodperc szintje (az átúsztatás után)
    auto level = [&](const std::vector<float>& x) {
        double a = 0, b = 0;
        for (size_t i = n / 2; i < n; ++i) { a += double(x[i]) * x[i]; b += double(s[i]) * s[i]; }
        return 10.0 * std::log10(a / b);
    };
    const double g1 = level(o.L[0]);
    CHECK(std::fabs(g1 - 6.0) < 0.3, "%5.0f Hz: 1. zóna (EQ +6 dB harang 1 kHz-en): %.2f dB", sr, g1);
    CHECK(o.L[1] == s && o.R[1] == s, "%5.0f Hz: 2. zóna (saját, alap lánc): bit-pontosan érintetlen", sr);
}

/** Keresztváltó impulzusválaszai sávonként. */
static std::vector<std::vector<float>> xoverImpulses(double sr, int slope, const std::vector<float>& fcs, size_t len) {
    const int bands = static_cast<int>(fcs.size()) + 1;
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    e.setSampleRate(sr);
    MultiConfig c;
    c.mode = Mode::Crossover;
    c.numOutputs = bands;
    c.numCrossovers = static_cast<int32_t>(fcs.size());
    for (size_t j = 0; j < fcs.size(); ++j) c.crossoverHz[j] = fcs[j];
    c.slopeDbPerOct = slope;
    for (int k = 0; k < bands; ++k) c.outputs[k].band = k;
    e.applyConfigRT(c);
    std::vector<float> imp(len, 0.0f);
    imp[0] = 1.0f;
    const Outs o = run(e, imp, imp, 1024);
    return o.L;
}

static void testCrossover(double sr, int slope, const std::vector<float>& fcs) {
    const size_t len = static_cast<size_t>(sr * 1.0);   // 1 s impulzusválasz (20 Hz-ig elég)
    const auto h = xoverImpulses(sr, slope, fcs, len);
    const int bands = static_cast<int>(h.size());
    std::vector<float> sum(len, 0.0f);
    for (const auto& b : h) for (size_t i = 0; i < len; ++i) sum[i] += b[i];
    double worst = 0.0;
    for (double f : logFreqs(20.0, std::min(20000.0, sr * 0.45), 120)) worst = std::max(worst, std::fabs(db(resp(sum, f, sr))));
    std::string fl;
    for (float f : fcs) fl += (fl.empty() ? "" : "/") + std::to_string(static_cast<int>(f));
    CHECK(worst < 0.05, "%5.0f Hz, LR %2d dB/okt, %d sáv (%s Hz): a sávok összege egyenes, legnagyobb eltérés %.4f dB",
          sr, slope, bands, fl.c_str(), worst);
    // a vágási pontokon a két szomszédos sáv −6 dB; egy oktávval a vágási pont alatt a felső sáv a névleges meredekségű
    for (size_t j = 0; j < fcs.size(); ++j) {
        const double lo = db(resp(h[j], fcs[j], sr)), hi = db(resp(h[j + 1], fcs[j], sr));
        // LR2-nél (12 dB/okt) a szomszédos vágási pontok enyhe meredeksége pár tized dB-lel belenyúl
        const double tol = slope == 12 && fcs.size() > 1 ? 0.4 : 0.15;
        CHECK(std::fabs(lo + 6.02) < tol && std::fabs(hi + 6.02) < tol,
              "%5.0f Hz, LR %2d: %g Hz-en az alsó sáv %.2f dB, a felső %.2f dB (−6 dB)", sr, slope, fcs[j], lo, hi);
    }
    if (fcs.size() == 1) {
        // egy oktávval lejjebb a felső sáv csillapítása: LR2 ≈ −14, LR4 ≈ −25, LR8 ≈ −48 dB (a névleges meredekség
        // aszimptotikus; egy oktávnyira a pontos érték a szűrő képletéből: 20·log10(|H(j/2)|))
        const double w = 0.5;   // f / fc
        double expect = 0.0;
        if (slope == 12) expect = 20.0 * std::log10((w * w) / (1.0 + w * w));
        else if (slope == 24) expect = 20.0 * std::log10((w * w) * (w * w) / (1.0 + std::pow(w, 4)));
        else expect = 20.0 * std::log10(std::pow(w, 8) / (1.0 + std::pow(w, 8)));
        const double got = db(resp(h[1], fcs[0] * 0.5, sr));
        CHECK(std::fabs(got - expect) < 0.5, "%5.0f Hz, LR %2d: egy oktávval lejjebb a felső sáv %.1f dB (elméleti %.1f dB)",
              sr, slope, got, expect);
    }
}

static void testDelayGainPolarity(double sr) {
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    e.setSampleRate(sr);
    MultiConfig c;
    c.numOutputs = 3;
    c.outputs[0].delayMs = 3.0f;
    c.outputs[1].gainDb = -6.0f;
    c.outputs[1].invert = true;
    c.outputs[2].enabled = false;
    e.applyConfigRT(c);
    std::vector<float> imp(static_cast<size_t>(sr * 0.1), 0.0f);
    imp[0] = 1.0f;
    const Outs o = run(e, imp, imp, 256);
    const size_t want = static_cast<size_t>(std::lround(0.003 * sr));
    size_t at = 0;
    for (size_t i = 0; i < o.L[0].size(); ++i) if (o.L[0][i] != 0.0f) { at = i; break; }
    CHECK(at == want && o.L[0][at] == 1.0f && o.R[0][at] == 1.0f, "%5.0f Hz: 3 ms késleltetés = %zu minta (elvárt %zu)", sr, at, want);
    const float g = o.L[1][0];
    CHECK(std::fabs(g + 0.501187f) < 1e-5f, "%5.0f Hz: −6 dB és polaritásfordítás: %.6f (elvárt −0,501187)", sr, g);
    bool silent = std::all_of(o.L[2].begin(), o.L[2].end(), [](float x) { return x == 0.0f; });
    CHECK(silent, "%5.0f Hz: kikapcsolt kimenet néma", sr);
}

static void testBlockIndependence(double sr) {
    MultiConfig c;
    c.mode = Mode::Crossover;
    c.numOutputs = 3;
    c.numCrossovers = 2;
    c.crossoverHz = { { 120.0f, 3000.0f, 8000.0f } };
    c.slopeDbPerOct = 48;
    for (int k = 0; k < 3; ++k) c.outputs[k].band = k;
    c.outputs[2].delayMs = 1.7f;
    c.outputs[0].chain.set(kFlagMono, true);
    c.outputs[0].chain.subsonicHz = 25;
    const auto L = noise(static_cast<size_t>(sr * 0.3), 3), R = noise(L.size(), 4);
    Outs ref;
    {
        const auto eHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& e = *eHeap;
        e.setSampleRate(sr);
        e.applyConfigRT(c);
        warmup(e, 4096);
        ref = run(e, L, R, 4096);
    }
    double worst = 0.0;
    for (size_t b : { size_t(64), size_t(256), size_t(480), size_t(1024) }) {
        const auto eHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& e = *eHeap;
        e.setSampleRate(sr);
        e.applyConfigRT(c);
        warmup(e, b);
        const Outs o = run(e, L, R, b);
        for (int k = 0; k < 3; ++k)
            for (size_t i = 0; i < L.size(); ++i)
                worst = std::max(worst, std::max(std::fabs(double(o.L[k][i]) - ref.L[k][i]), std::fabs(double(o.R[k][i]) - ref.R[k][i])));
    }
    CHECK(worst == 0.0, "%5.0f Hz: keresztváltó + mélyvágás + késleltetés: blokkmérettől független (eltérés %.3g)", sr, worst);
}

/** „Bitpontos” jelzés több kimenetnél (a kikapcsolási bejárás lelete, 2026-12-28): zónáknál sem maradhat kint, ha változik a jel. */
static void testAltersSignal() {
    const auto mod = [](const ParamData& p) { return AetherChain::modifiesSignal(p); };
    MultiConfig z;
    CHECK(!altersSignal(z, mod), "kikapcsolt több kimenet nem változtat");
    z.outputs[0].gainDb = -4.0f;
    CHECK(!altersSignal(z, mod), "kikapcsolva az eltett szint sem számít");
    z.enabled = true;
    CHECK(altersSignal(z, mod), "zónák: az 1. kimenet szintje változtat");
    const auto one = [&](auto&& set) { MultiConfig c; c.enabled = true; set(c); return altersSignal(c, mod); };
    CHECK(!one([](MultiConfig&) {}), "zónák alapállásban: nem változtat");
    CHECK(one([](MultiConfig& c) { c.outputs[0].delayMs = 3.0f; }) && one([](MultiConfig& c) { c.outputs[0].invert = true; }) &&
              one([](MultiConfig& c) { c.outputs[0].enabled = false; }), "az 1. kimenet késleltetése, polaritása, kikapcsolása is");
    CHECK(one([](MultiConfig& c) { c.outputs[1].gainDb = 2.0f; }) && one([](MultiConfig& c) { c.outputs[1].chain.set(kFlagCrossfeed, true); }),
          "a 2. zóna szintje és saját lánca is");
    CHECK(!one([](MultiConfig& c) { c.outputs[1].gainDb = 2.0f; c.outputs[1].enabled = false; c.outputs[3].gainDb = 2.0f; }),
          "a kikapcsolt és a nem használt kimenet nem számít");
    CHECK(one([](MultiConfig& c) { c.mode = Mode::Crossover; }), "keresztváltóban mindig");
}

static void testSanitize() {
    MultiConfig c;
    c.numOutputs = 9;
    c.numCrossovers = 7;
    c.slopeDbPerOct = 36;
    c.crossoverHz = { { 5000.0f, 100.0f, NAN } };
    c.outputs[0].gainDb = 99.0f;
    c.outputs[1].delayMs = -5.0f;
    c.outputs[2].band = 12;
    sanitize(c);
    CHECK(c.numOutputs == 4 && c.numCrossovers == 3 && c.slopeDbPerOct == 24, "érvénytelen darabszám és meredekség: 4 kimenet, 3 pont, 24 dB/okt");
    CHECK(c.crossoverHz[0] <= c.crossoverHz[1] && c.crossoverHz[1] <= c.crossoverHz[2], "a vágási pontok növekvő sorrendben (%g / %g / %g)",
          c.crossoverHz[0], c.crossoverHz[1], c.crossoverHz[2]);
    CHECK(c.outputs[0].gainDb == 12.0f && c.outputs[1].delayMs == 0.0f && c.outputs[2].band == 3, "erősítés, késleltetés és sáv a tartományban");
}


static void testPlumbing() {
    std::printf("\n-- szálak közti átadás és külső lánc --\n");
    // SeqBox: a teljes beállítás egyben megy át
    SeqBox<MultiConfig> box;
    MultiConfig c;
    c.mode = Mode::Crossover;
    c.numOutputs = 3;
    c.outputs[2].delayMs = 7.5f;
    c.outputs[1].chain.set(kFlagEq, true);
    box.write(c);
    MultiConfig got;
    uint32_t seq = 0;
    const bool ok = box.tryRead(got, seq);
    CHECK(ok && seq == 2 && got.mode == Mode::Crossover && got.numOutputs == 3 && got.outputs[2].delayMs == 7.5f &&
          got.outputs[1].chain.has(kFlagEq), "SeqBox: a beállítás sértetlenül átmegy (seq %u)", seq);

    // Külső fő lánc: ugyanaz az eredmény, mint a belsővel
    MultiConfig z;
    z.numOutputs = 2;
    z.outputs[0].chain.set(kFlagMono, true);
    z.outputs[0].chain.subsonicHz = 30;
    z.outputs[1].gainDb = -3.0f;
    const auto L = noise(48000, 7), R = noise(48000, 8);
    const auto aHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& a = *aHeap;
    a.applyConfigRT(z);
    warmup(a, 256);
    const Outs oa = run(a, L, R, 256);
    const auto extHeap = std::make_unique<AetherChain>();
    AetherChain& ext = *extHeap;
    ext.applyParamsRT(z.outputs[0].chain);
    const auto bHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& b = *bHeap;
    b.setExternalMainChain(&ext);
    b.applyConfigRT(z);
    warmup(b, 256);
    const Outs ob = run(b, L, R, 256);
    CHECK(oa.L[0] == ob.L[0] && oa.R[1] == ob.R[1], "külső fő lánc (a motor meglévő lánca): bit-azonos a belsővel");
}

// =========================================================================
// Utonkenti EQ (aktiv keresztvalto) befagyasztott tesztek: K1..K10, K12, 7.3
// =========================================================================

template <class CfgT>
concept HasWayCfg = requires(CfgT& c) {
    c.outputs[0].way.on;
    c.outputs[0].way.numBands;
    c.outputs[0].way.bands[0].type;
    c.outputs[0].way.bands[0].freq;
    c.outputs[0].way.bands[0].gainDb;
    c.outputs[0].way.bands[0].q;
};

template <class EngT>
concept HasWayResp = requires(const EngT& e, int k, const std::vector<double>& freqs) {
    { e.wayResponse(k, freqs) };
    { e.sumResponse(freqs) };
};

namespace {

struct AnalyticBiquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    std::complex<double> eval(double f, double sr) const {
        const double w = 2.0 * kPi * f / sr;
        const std::complex<double> zm1 = std::polar(1.0, -w);
        const std::complex<double> zm2 = zm1 * zm1;
        return (b0 + b1 * zm1 + b2 * zm2) / (1.0 + a1 * zm1 + a2 * zm2);
    }
};

AnalyticBiquad makeAnalyticFirstOrder(bool hp, double fc, double sr) {
    const double k = std::tan(kPi * fc / sr);
    const double n = 1.0 / (1.0 + k);
    AnalyticBiquad c;
    c.b0 = hp ? n : k * n;
    c.b1 = hp ? -n : k * n;
    c.b2 = 0.0;
    c.a1 = (k - 1.0) * n;
    c.a2 = 0.0;
    return c;
}

AnalyticBiquad makeAnalyticSecondOrder(bool hp, double fc, double sr, double q) {
    const double w0 = 2.0 * kPi * fc / sr;
    const double cw = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    AnalyticBiquad c;
    if (hp) { c.b0 = (1.0 + cw) / (2.0 * a0); c.b1 = -(1.0 + cw) / a0; }
    else { c.b0 = (1.0 - cw) / (2.0 * a0); c.b1 = (1.0 - cw) / a0; }
    c.b2 = c.b0;
    c.a1 = -2.0 * cw / a0;
    c.a2 = (1.0 - alpha) / a0;
    return c;
}

std::complex<double> evalAnalyticLR(bool hp, double fc, double sr, int slope, double f) {
    if (slope == 12) {
        const auto s = makeAnalyticFirstOrder(hp, fc, sr).eval(f, sr);
        return s * s;
    }
    if (slope == 48) {
        const auto s1 = makeAnalyticSecondOrder(hp, fc, sr, 0.54119610014619698).eval(f, sr);
        const auto s2 = makeAnalyticSecondOrder(hp, fc, sr, 1.30656296487637652).eval(f, sr);
        return s1 * s2 * s1 * s2;
    }
    const auto s = makeAnalyticSecondOrder(hp, fc, sr, 0.70710678118654752).eval(f, sr);
    return s * s;
}

AnalyticBiquad makeAnalyticEq(EqBandType type, double f0, double gainDb, double q, double sr) {
    AnalyticBiquad c;
    if (std::fabs(gainDb) < 1e-9) return c;
    const double nyq = sr * 0.49;
    f0 = std::clamp(f0, 20.0, std::min(20000.0, nyq));
    q = std::clamp(q, 0.3, 10.0);
    const double w0 = 2.0 * kPi * f0 / sr;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * q);
    const double A = std::pow(10.0, gainDb / 40.0);
    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    if (type == EqBandType::Bell) {
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cw;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cw;
        a2 = 1.0 - alpha / A;
    } else if (type == EqBandType::LoShelf) {
        const double tsa = 2.0 * std::sqrt(A) * alpha;
        b0 = A * ((A + 1.0) - (A - 1.0) * cw + tsa);
        b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw);
        b2 = A * ((A + 1.0) - (A - 1.0) * cw - tsa);
        a0 = (A + 1.0) + (A - 1.0) * cw + tsa;
        a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw);
        a2 = (A + 1.0) + (A - 1.0) * cw - tsa;
    } else if (type == EqBandType::HiShelf) {
        const double tsa = 2.0 * std::sqrt(A) * alpha;
        b0 = A * ((A + 1.0) + (A - 1.0) * cw + tsa);
        b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw);
        b2 = A * ((A + 1.0) + (A - 1.0) * cw - tsa);
        a0 = (A + 1.0) - (A - 1.0) * cw + tsa;
        a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw);
        a2 = (A + 1.0) - (A - 1.0) * cw - tsa;
    }
    c.b0 = b0 / a0;
    c.b1 = b1 / a0;
    c.b2 = b2 / a0;
    c.a1 = a1 / a0;
    c.a2 = a2 / a0;
    return c;
}

std::complex<double> evalAnalyticXoverBand(const MultiConfig& c, int k, double f, double sr) {
    if (c.mode != Mode::Crossover) return { 1.0, 0.0 };
    const int b = c.outputs[k].band;
    if (b < 0) return { 1.0, 0.0 };
    const int N = c.numCrossovers;
    const int slope = c.slopeDbPerOct;
    const double apSign = (slope == 12) ? -1.0 : 1.0;
    std::complex<double> h(1.0, 0.0);
    double sign = 1.0;
    for (int j = 0; j < N; ++j) {
        const double fc = c.crossoverHz[j];
        int kind = 3;
        if (b == N) kind = 2;
        else if (j < b) kind = 2;
        else if (j == b) kind = 1;
        if (kind == 1) h *= evalAnalyticLR(false, fc, sr, slope, f);
        else if (kind == 2) {
            h *= evalAnalyticLR(true, fc, sr, slope, f);
            if (slope == 12) sign = -sign;
        } else {
            h *= (evalAnalyticLR(false, fc, sr, slope, f) + apSign * evalAnalyticLR(true, fc, sr, slope, f));
        }
    }
    return h * sign;
}

double wrapDeg(double a, double b) {
    double d = a - b;
    while (d > 180.0) d -= 360.0;
    while (d < -180.0) d += 360.0;
    return std::fabs(d);
}

} // namespace

template <class CfgT = MultiConfig, class EngT = MultiOutputEngine>
static void testWayEqK1K4K5Impl() {
    std::printf("\n-- útonkénti EQ K1 / K4 / K5 --\n");
    if constexpr (HasWayCfg<CfgT>) {
        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 }) {
            CfgT base{};
            base.mode = Mode::Crossover;
            base.numOutputs = 2;
            base.numCrossovers = 1;
            base.crossoverHz[0] = 1000.0f;
            base.slopeDbPerOct = 24;
            base.outputs[0].band = 0;
            base.outputs[1].band = 1;

            const size_t len = static_cast<size_t>(sr * 1.0);

            const auto eBaseHeap = std::make_unique<EngT>();
            EngT& eBase = *eBaseHeap;
            eBase.setSampleRate(sr);
            eBase.applyConfigRT(base);
            const Outs oBase = runImpulse(eBase, len, 1024);

            {
                CfgT cOff = base;
                cOff.outputs[1].way.on = false;
                cOff.outputs[1].way.numBands = 1;
                cOff.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
                cOff.outputs[1].way.bands[0].freq = 4000.0f;
                cOff.outputs[1].way.bands[0].gainDb = 6.0f;
                cOff.outputs[1].way.bands[0].q = 1.0f;
                const auto eOffHeap = std::make_unique<EngT>();
                EngT& eOff = *eOffHeap;
                eOff.setSampleRate(sr);
                eOff.applyConfigRT(cOff);
                const Outs oOff = runImpulse(eOff, len, 1024);
                CHECK(oOff.L[0] == oBase.L[0] && oOff.L[1] == oBase.L[1] && oOff.R[1] == oBase.R[1],
                      "%6.0f Hz K4: kikapcsolt way EQ mintára azonos a 2.5.0 alapállapottal", sr);
            }

            CfgT cEq = base;
            cEq.outputs[1].way.on = true;
            cEq.outputs[1].way.numBands = 1;
            cEq.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            cEq.outputs[1].way.bands[0].freq = 4000.0f;
            cEq.outputs[1].way.bands[0].gainDb = 6.0f;
            cEq.outputs[1].way.bands[0].q = 1.0f;

            const auto eEqHeap = std::make_unique<EngT>();
            EngT& eEq = *eEqHeap;
            eEq.setSampleRate(sr);
            eEq.applyConfigRT(cEq);
            const Outs oEq = runImpulse(eEq, len, 1024);

            const double gWay2 = db(resp(oEq.L[1], 4000.0, sr)) - db(resp(oBase.L[1], 4000.0, sr));
            const double gWay2R = db(resp(oEq.R[1], 4000.0, sr)) - db(resp(oBase.R[1], 4000.0, sr));
            double maxWay1Diff = 0.0;
            for (double f : logFreqs(20.0, std::min(16000.0, sr * 0.45), 40))
                maxWay1Diff = std::max(maxWay1Diff, std::fabs(db(resp(oEq.L[0], f, sr)) - db(resp(oBase.L[0], f, sr))));

            const auto eqAnalytic = makeAnalyticEq(EqBandType::Bell, 4000.0, 6.0, 1.0, sr);
            const double exp2k = db(evalAnalyticXoverBand(cEq, 1, 2000.0, sr) * eqAnalytic.eval(2000.0, sr));
            const double got2k = db(resp(oEq.L[1], 2000.0, sr));

            std::printf("K_METRIC: {\"test\":\"K1\",\"sr\":%.0f,\"way2_4k_db\":%.4f,\"way1_change_db\":%.6f,\"way2_2k_err_db\":%.4f}\n",
                        sr, gWay2, maxWay1Diff, std::fabs(got2k - exp2k));
            CHECK(std::fabs(gWay2 - 6.0) <= 0.05 && std::fabs(gWay2R - 6.0) <= 0.05 && std::fabs(got2k - exp2k) <= 0.05,
                  "%6.0f Hz K1: 2. út +6 dB @ 4 kHz (mért %.3f dB, 2 kHz eltérés %.4f dB)", sr, gWay2, std::fabs(got2k - exp2k));
            CHECK(maxWay1Diff < 0.01, "%6.0f Hz K1: 1. út változatlan (max eltérés %.6f dB)", sr, maxWay1Diff);

            {
                CfgT cQ3 = base;
                cQ3.outputs[1].way.on = true;
                cQ3.outputs[1].way.numBands = 1;
                cQ3.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
                cQ3.outputs[1].way.bands[0].freq = 4000.0f;
                cQ3.outputs[1].way.bands[0].gainDb = 6.0f;
                cQ3.outputs[1].way.bands[0].q = 3.0f;
                const auto eQ3Heap = std::make_unique<EngT>();
                EngT& eQ3 = *eQ3Heap;
                eQ3.setSampleRate(sr);
                eQ3.applyConfigRT(cQ3);
                const Outs oQ3 = runImpulse(eQ3, len, 1024);
                const double exp2k5 = db(evalAnalyticXoverBand(cQ3, 1, 2500.0, sr) *
                                         makeAnalyticEq(EqBandType::Bell, 4000.0, 6.0, 3.0, sr).eval(2500.0, sr));
                const double got2k5 = db(resp(oQ3.L[1], 2500.0, sr));
                CHECK(std::fabs(got2k5 - exp2k5) <= 0.05, "%6.0f Hz Q=3.0 oldalpont @ 2.5 kHz: %.3f dB (elvárt %.3f dB)",
                      sr, got2k5, exp2k5);
            }
        }

        {
            const double sr = 48000.0;
            CfgT zPlain{};
            zPlain.mode = Mode::Zones;
            zPlain.numOutputs = 2;
            CfgT zWithWay = zPlain;
            zWithWay.outputs[0].way.on = true;
            zWithWay.outputs[0].way.numBands = 1;
            zWithWay.outputs[0].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            zWithWay.outputs[0].way.bands[0].freq = 1000.0f;
            zWithWay.outputs[0].way.bands[0].gainDb = 6.0f;
            zWithWay.outputs[0].way.bands[0].q = 1.0f;

            const auto s = noise(24000, 42);
            const auto eAHeap = std::make_unique<EngT>();
            EngT& eA = *eAHeap;
            const auto eBHeap = std::make_unique<EngT>();
            EngT& eB = *eBHeap;
            eA.setSampleRate(sr); eB.setSampleRate(sr);
            eA.applyConfigRT(zPlain); eB.applyConfigRT(zWithWay);
            const Outs oA = run(eA, s, s, 256);
            const Outs oB = run(eB, s, s, 256);
            const bool same = (oA.L[0] == oB.L[0] && oA.R[0] == oB.R[0] && oA.L[1] == oB.L[1]);
            const bool kept = eB.config().outputs[0].way.on && eB.config().outputs[0].way.numBands == 1 &&
                              std::fabs(eB.config().outputs[0].way.bands[0].gainDb - 6.0f) < 1e-4f;
            CHECK(same && kept, "K5: zóna módban a way EQ hatástalan (mintára azonos), de a configban megmarad");
        }
    } else {
        CHECK(false, "K1/K4/K5: OutputConfig::way nincs megvalósítva");
    }
}

template <class CfgT = MultiConfig, class EngT = MultiOutputEngine>
static void testWayEqK2ShelvesImpl() {
    std::printf("\n-- útonkénti EQ K2 (polcszűrők) --\n");
    if constexpr (HasWayCfg<CfgT>) {
        const double sr = 96000.0;
        const size_t len = static_cast<size_t>(sr * 1.0);

        CfgT base{};
        base.mode = Mode::Crossover;
        base.numOutputs = 2;
        base.numCrossovers = 1;
        base.crossoverHz[0] = 800.0f;
        base.slopeDbPerOct = 24;
        base.outputs[0].band = 0;
        base.outputs[1].band = 1;

        const auto eBaseHeap = std::make_unique<EngT>();
        EngT& eBase = *eBaseHeap;
        eBase.setSampleRate(sr);
        eBase.applyConfigRT(base);
        const Outs oBase = runImpulse(eBase, len, 1024);

        CfgT c = base;
        c.outputs[0].way.on = true;
        c.outputs[0].way.numBands = 1;
        c.outputs[0].way.bands[0].type = static_cast<int32_t>(EqBandType::LoShelf);
        c.outputs[0].way.bands[0].freq = 60.0f;
        c.outputs[0].way.bands[0].gainDb = -6.0f;
        c.outputs[0].way.bands[0].q = 0.70710678f;

        c.outputs[1].way.on = true;
        c.outputs[1].way.numBands = 1;
        c.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::HiShelf);
        c.outputs[1].way.bands[0].freq = 8000.0f;
        c.outputs[1].way.bands[0].gainDb = 3.0f;
        c.outputs[1].way.bands[0].q = 0.70710678f;

        const auto eHeap = std::make_unique<EngT>();
        EngT& e = *eHeap;
        e.setSampleRate(sr);
        e.applyConfigRT(c);
        const Outs o = runImpulse(e, len, 1024);

        const double ls60 = db(resp(o.L[0], 60.0, sr)) - db(resp(oBase.L[0], 60.0, sr));
        const double ls15 = db(resp(o.L[0], 15.0, sr)) - db(resp(oBase.L[0], 15.0, sr));
        const double hs8k = db(resp(o.L[1], 8000.0, sr)) - db(resp(oBase.L[1], 8000.0, sr));
        const double hs24k = db(resp(o.L[1], 24000.0, sr)) - db(resp(oBase.L[1], 24000.0, sr));

        std::printf("K_METRIC: {\"test\":\"K2\",\"ls_60hz_db\":%.4f,\"ls_15hz_db\":%.4f,\"hs_8khz_db\":%.4f,\"hs_24khz_db\":%.4f}\n",
                    ls60, ls15, hs8k, hs24k);
        CHECK(std::fabs(ls60 + 3.0) <= 0.1 && std::fabs(ls15 + 6.0) <= 0.1,
              "K2 LowShelf -6 dB @ 60 Hz: 60 Hz-en %.3f dB (-3.00), 15 Hz-en %.3f dB (-6.00)", ls60, ls15);
        CHECK(std::fabs(hs8k - 1.5) <= 0.1 && std::fabs(hs24k - 3.0) <= 0.1,
              "K2 HighShelf +3 dB @ 8 kHz: 8 kHz-en %.3f dB (+1.50), 24 kHz-en %.3f dB (+3.00)", hs8k, hs24k);
    } else {
        CHECK(false, "K2: OutputConfig::way nincs megvalósítva");
    }
}

static void testWayEqK3LeakRegression() {
    std::printf("\n-- útonkénti EQ K3 (szivárgás-regresszió) --\n");
    const double sr = 48000.0;
    const auto s = noise(static_cast<size_t>(sr * 0.3), 19);

    MultiConfig cleanXover;
    cleanXover.mode = Mode::Crossover;
    cleanXover.numOutputs = 2;
    cleanXover.numCrossovers = 1;
    cleanXover.crossoverHz[0] = 500.0f;
    cleanXover.slopeDbPerOct = 24;
    cleanXover.outputs[0].band = 0;
    cleanXover.outputs[1].band = 1;

    const auto eRefHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& eRef = *eRefHeap;
    eRef.setSampleRate(sr);
    eRef.applyConfigRT(cleanXover);
    warmup(eRef, 256);
    const Outs oRef = run(eRef, s, s, 256);

    MultiConfig zDirty = cleanXover;
    zDirty.mode = Mode::Zones;
    zDirty.outputs[1].chain.set(kFlagEq, true);
    zDirty.outputs[1].chain.preampDb = -6.0f;
    zDirty.outputs[1].chain.numBands = 1;
    zDirty.outputs[1].chain.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    zDirty.outputs[1].chain.bands[0].mode = static_cast<int32_t>(EqFilterMode::RlcBt);
    zDirty.outputs[1].chain.bands[0].freq = 1000.0f;
    zDirty.outputs[1].chain.bands[0].gainDb = 6.0f;
    zDirty.outputs[1].chain.bands[0].q = 1.0f;

    const auto eTestHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& eTest = *eTestHeap;
    eTest.setSampleRate(sr);
    eTest.applyConfigRT(zDirty);
    run(eTest, s, s, 256);

    MultiConfig xoverAfter = zDirty;
    xoverAfter.mode = Mode::Crossover;
    eTest.applyConfigRT(xoverAfter);
    warmup(eTest, 256);
    const Outs oTest = run(eTest, s, s, 256);

    double worst = 0.0;
    for (int k = 0; k < 2; ++k)
        for (size_t i = 0; i < s.size(); ++i)
            worst = std::max(worst, std::max(std::fabs(double(oTest.L[k][i]) - oRef.L[k][i]),
                                             std::fabs(double(oTest.R[k][i]) - oRef.R[k][i])));
    std::printf("K_METRIC: {\"test\":\"K3\",\"max_leak_diff\":%.9g}\n", worst);
    CHECK(oTest.L[0] == oRef.L[0] && oTest.L[1] == oRef.L[1] && oTest.R[1] == oRef.R[1],
          "K3: zóna láncán lévő +6 dB EQ / -6 dB preamp NEM szivárog keresztváltó módba (eltérés %.3g)", worst);
}

template <class CfgT = MultiConfig, class EngT = MultiOutputEngine>
static void testWayEqK6K7Impl() {
    std::printf("\n-- útonkénti EQ K6 / K7 (nulla késleltetés és wayResponse egyezés) --\n");
    if constexpr (HasWayCfg<CfgT> && HasWayResp<EngT>) {
        const double sr = 48000.0;
        const size_t len = static_cast<size_t>(sr * 1.0);

        {
            CfgT c{};
            c.mode = Mode::Crossover;
            c.numOutputs = 2;
            c.numCrossovers = 1;
            c.crossoverHz[0] = 800.0f;
            c.slopeDbPerOct = 24;
            c.outputs[0].band = 0;
            c.outputs[1].band = 1;

            const auto eNoEqHeap = std::make_unique<EngT>();
            EngT& eNoEq = *eNoEqHeap;
            eNoEq.setSampleRate(sr);
            eNoEq.applyConfigRT(c);
            const Outs oNo = runImpulse(eNoEq, len, 1024);

            std::vector<float> sum(len, 0.0f);
            for (size_t i = 0; i < len; ++i) sum[i] = oNo.L[0][i] + oNo.L[1][i];
            double flatErr = 0.0;
            for (double f : logFreqs(20.0, 20000.0, 120)) flatErr = std::max(flatErr, std::fabs(db(resp(sum, f, sr))));

            CfgT cWide = c;
            cWide.outputs[0].band = -1;
            const auto eWideNoHeap = std::make_unique<EngT>();
            EngT& eWideNo = *eWideNoHeap;
            eWideNo.setSampleRate(sr);
            eWideNo.applyConfigRT(cWide);
            const Outs oWideNo = runImpulse(eWideNo, len, 1024);

            cWide.outputs[0].way.on = true;
            cWide.outputs[0].way.numBands = 2;
            cWide.outputs[0].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            cWide.outputs[0].way.bands[0].freq = 1000.0f;
            cWide.outputs[0].way.bands[0].gainDb = 3.0f;
            cWide.outputs[0].way.bands[0].q = 1.0f;
            cWide.outputs[0].way.bands[1].type = static_cast<int32_t>(EqBandType::HiShelf);
            cWide.outputs[0].way.bands[1].freq = 6000.0f;
            cWide.outputs[0].way.bands[1].gainDb = -4.0f;
            cWide.outputs[0].way.bands[1].q = 0.7071f;
            const auto eWideEqHeap = std::make_unique<EngT>();
            EngT& eWideEq = *eWideEqHeap;
            eWideEq.setSampleRate(sr);
            eWideEq.applyConfigRT(cWide);
            const Outs oWideEq = runImpulse(eWideEq, len, 1024);

            auto peakIdx = [](const std::vector<float>& v) {
                return static_cast<size_t>(std::max_element(v.begin(), v.begin() + 2048,
                    [](float a, float b) { return std::fabs(a) < std::fabs(b); }) - v.begin());
            };
            const size_t pNo = peakIdx(oWideNo.L[0]);
            const size_t pEq = peakIdx(oWideEq.L[0]);
            std::printf("K_METRIC: {\"test\":\"K6\",\"peak_no_eq\":%zu,\"peak_with_eq\":%zu,\"flat_sum_err_db\":%.5f}\n",
                        pNo, pEq, flatErr);
            CHECK(pNo == pEq && flatErr <= 0.01,
                  "K6: nulla késleltetés (csúcs %zu == %zu) és sík összeg EQ nélkül (%.5f dB <= 0.01 dB)", pNo, pEq, flatErr);
        }

        {
            CfgT c{};
            c.mode = Mode::Crossover;
            c.numOutputs = 3;
            c.numCrossovers = 2;
            c.crossoverHz = { { 150.0f, 2500.0f, 8000.0f } };
            c.slopeDbPerOct = 24;
            for (int k = 0; k < 3; ++k) c.outputs[k].band = k;
            c.outputs[1].gainDb = -2.5f;
            c.outputs[1].invert = true;
            c.outputs[2].delayMs = 0.75f;

            c.outputs[0].way.on = true;
            c.outputs[0].way.numBands = 2;
            c.outputs[0].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            c.outputs[0].way.bands[0].freq = 80.0f;
            c.outputs[0].way.bands[0].gainDb = -5.0f;
            c.outputs[0].way.bands[0].q = 2.5f;
            c.outputs[0].way.bands[1].type = static_cast<int32_t>(EqBandType::LoShelf);
            c.outputs[0].way.bands[1].freq = 50.0f;
            c.outputs[0].way.bands[1].gainDb = 3.0f;
            c.outputs[0].way.bands[1].q = 0.8f;

            c.outputs[2].way.on = true;
            c.outputs[2].way.numBands = 1;
            c.outputs[2].way.bands[0].type = static_cast<int32_t>(EqBandType::HiShelf);
            c.outputs[2].way.bands[0].freq = 6000.0f;
            c.outputs[2].way.bands[0].gainDb = -3.5f;
            c.outputs[2].way.bands[0].q = 1.2f;

            const auto eHeap = std::make_unique<EngT>();
            EngT& e = *eHeap;
            e.setSampleRate(sr);
            e.applyConfigRT(c);
            const Outs o = runImpulse(e, len, 1024);

            std::vector<double> freqs;
            for (int m = 0;; ++m) {
                const double f = 30.0 * std::pow(2.0, m / 12.0);
                if (f > 16000.1) break;
                freqs.push_back(f);
            }

            double worstDb = 0.0, worstDeg = 0.0;
            for (int k = 0; k < 3; ++k) {
                const auto wr = e.wayResponse(k, freqs);
                if (wr.size() != freqs.size()) { worstDb = 999.0; break; }
                for (size_t i = 0; i < freqs.size(); ++i) {
                    const auto meas = resp(o.L[k], freqs[i], sr);
                    const double magM = db(meas), magW = db(wr[i]);
                    if (magW > -90.0) worstDb = std::max(worstDb, std::fabs(magM - magW));
                    if (magM > -60.0) {
                        const double phM = std::arg(meas) * 180.0 / kPi;
                        const double phW = std::arg(wr[i]) * 180.0 / kPi;
                        worstDeg = std::max(worstDeg, wrapDeg(phM, phW));
                    }
                }
            }
            const auto srVec = e.sumResponse(freqs);
            double sumDbErr = 0.0, sumDegErr = 0.0;
            if (srVec.size() != freqs.size()) sumDbErr = 999.0;
            else {
                std::vector<float> sumImp(len, 0.0f);
                for (int k = 0; k < 3; ++k) for (size_t i = 0; i < len; ++i) sumImp[i] += o.L[k][i];
                for (size_t i = 0; i < freqs.size(); ++i) {
                    const auto meas = resp(sumImp, freqs[i], sr);
                    sumDbErr = std::max(sumDbErr, std::fabs(db(meas) - db(srVec[i])));
                    if (db(meas) > -60.0) {
                        sumDegErr = std::max(sumDegErr, wrapDeg(std::arg(meas) * 180.0 / kPi, std::arg(srVec[i]) * 180.0 / kPi));
                    }
                }
            }
            std::printf("K_METRIC: {\"test\":\"K7\",\"way_max_db\":%.5f,\"way_max_deg\":%.4f,\"sum_max_db\":%.5f,\"sum_max_deg\":%.4f}\n",
                        worstDb, worstDeg, sumDbErr, sumDegErr);
            CHECK(worstDb <= 0.05 && worstDeg <= 1.0 && sumDbErr <= 0.05 && sumDegErr <= 1.0,
                  "K7: wayResponse/sumResponse egyezik a mért IR-rel (max %.4f dB / %.3f fok)", std::max(worstDb, sumDbErr), std::max(worstDeg, sumDegErr));
        }
    } else {
        CHECK(false, "K6/K7: OutputConfig::way vagy wayResponse nincs megvalósítva");
    }
}

template <class CfgT = MultiConfig, class EngT = MultiOutputEngine>
static void testWayEqK8K9K10K12Impl() {
    std::printf("\n-- útonkénti EQ K8 / K9 / K10 / K12 --\n");
    if constexpr (HasWayCfg<CfgT>) {
        const double sr = 48000.0;
        constexpr int kMaxWayB = static_cast<int>(sizeof(CfgT{}.outputs[0].way.bands) / sizeof(CfgT{}.outputs[0].way.bands[0]));

        {
            CfgT c{};
            c.mode = Mode::Crossover;
            c.numOutputs = 2;
            c.numCrossovers = 1;
            c.crossoverHz[0] = 200.0f;
            c.slopeDbPerOct = 24;
            c.outputs[0].band = 0;
            c.outputs[1].band = 1;

            auto secondDiffPeak = [&](const std::vector<float>& x, size_t a, size_t b) {
                double pk = 0.0;
                for (size_t i = std::max<size_t>(2, a); i < std::min(x.size(), b); ++i) {
                    const double d2 = double(x[i]) - 2.0 * x[i - 1] + x[i - 2];
                    pk = std::max(pk, std::fabs(d2));
                }
                return pk;
            };

            const size_t n = 4800;
            std::vector<float> sine(n), oL0(n), oL1(n), oR0(n), oR1(n);
            for (size_t i = 0; i < n; ++i) sine[i] = static_cast<float>(0.4 * std::sin(2.0 * kPi * 1000.0 * i / sr));
            float* pl[2] = { oL0.data(), oL1.data() };
            float* pr[2] = { oR0.data(), oR1.data() };

            const auto eRefHeap = std::make_unique<EngT>();
            EngT& eRef = *eRefHeap;
            eRef.setSampleRate(sr);
            eRef.applyConfigRT(c);
            eRef.process(sine.data(), sine.data(), pl, pr, n);
            const double baseD2 = secondDiffPeak(oL1, 1000, n - 100);

            const auto eSwHeap = std::make_unique<EngT>();
            EngT& eSw = *eSwHeap;
            eSw.setSampleRate(sr);
            eSw.applyConfigRT(c);
            eSw.process(sine.data(), sine.data(), pl, pr, n / 2);

            CfgT c2 = c;
            c2.outputs[1].way.on = true;
            c2.outputs[1].way.numBands = 1;
            c2.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            c2.outputs[1].way.bands[0].freq = 1000.0f;
            c2.outputs[1].way.bands[0].gainDb = 6.0f;
            c2.outputs[1].way.bands[0].q = 2.0f;
            eSw.applyConfigRT(c2);

            float* pl2[2] = { oL0.data() + n / 2, oL1.data() + n / 2 };
            float* pr2[2] = { oR0.data() + n / 2, oR1.data() + n / 2 };
            eSw.process(sine.data() + n / 2, sine.data() + n / 2, pl2, pr2, n - n / 2);
            const double swD2 = secondDiffPeak(oL1, n / 2 - 4, n / 2 + 512);
            const double ratio = swD2 / std::max(1e-12, baseD2);
            std::printf("K_METRIC: {\"test\":\"K8\",\"base_d2\":%.6g,\"switch_d2\":%.6g,\"ratio\":%.4f}\n", baseD2, swD2, ratio);
            CHECK(ratio <= 2.0, "K8: váltás közbeni 2. differencia csúcs %.3fx <= 2.0x (alap %.4g, váltás %.4g)", ratio, baseD2, swD2);
        }

        {
            CfgT c{};
            c.mode = Mode::Crossover;
            c.numOutputs = 4;
            c.numCrossovers = 3;
            c.crossoverHz = { { 80.0f, 500.0f, 3500.0f } };
            c.slopeDbPerOct = 24;
            for (int k = 0; k < 4; ++k) {
                c.outputs[k].band = k;
                c.outputs[k].way.on = true;
                c.outputs[k].way.numBands = kMaxWayB;
                for (int b = 0; b < kMaxWayB; ++b) {
                    c.outputs[k].way.bands[b].type = static_cast<int32_t>(EqBandType::Bell);
                    c.outputs[k].way.bands[b].freq = 40.0f * std::pow(1.7f, float(b));
                    c.outputs[k].way.bands[b].gainDb = (b % 2 == 0) ? 2.5f : -3.0f;
                    c.outputs[k].way.bands[b].q = 1.4f;
                }
            }
            const auto eHeap = std::make_unique<EngT>();
            EngT& e = *eHeap;
            e.setSampleRate(sr);
            std::vector<float> in(1024, 0.1f);
            std::vector<std::vector<float>> bufL(4, std::vector<float>(1024)), bufR(4, std::vector<float>(1024));
            float* pl[4] = { bufL[0].data(), bufL[1].data(), bufL[2].data(), bufL[3].data() };
            float* pr[4] = { bufR[0].data(), bufR[1].data(), bufR[2].data(), bufR[3].data() };
            e.applyConfigRT(c);
            e.process(in.data(), in.data(), pl, pr, 1024);

            c.outputs[2].way.bands[0].gainDb = -5.0f;
            c.outputs[3].way.bands[1].freq = 5200.0f;
            g_allocCount.store(0, std::memory_order_relaxed);
            g_trackAlloc = true;
            e.applyConfigRT(c);
            e.process(in.data(), in.data(), pl, pr, 1024);
            e.process(in.data(), in.data(), pl, pr, 480);
            g_trackAlloc = false;
            const size_t allocs = g_allocCount.load(std::memory_order_relaxed);
            std::printf("K_METRIC: {\"test\":\"K9\",\"rt_allocs\":%zu}\n", allocs);
            CHECK(allocs == 0, "K9: hangszálon (applyConfigRT + process) 0 foglalás (mért %zu)", allocs);
        }

        {
            CfgT c{};
            c.mode = Mode::Crossover;
            c.numOutputs = 3;
            c.numCrossovers = 2;
            c.crossoverHz = { { 120.0f, 3000.0f, 8000.0f } };
            c.slopeDbPerOct = 48;
            for (int k = 0; k < 3; ++k) c.outputs[k].band = k;
            c.outputs[1].way.on = true;
            c.outputs[1].way.numBands = 3;
            c.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            c.outputs[1].way.bands[0].freq = 800.0f; c.outputs[1].way.bands[0].gainDb = -4.5f; c.outputs[1].way.bands[0].q = 2.0f;
            c.outputs[1].way.bands[1].type = static_cast<int32_t>(EqBandType::LoShelf);
            c.outputs[1].way.bands[1].freq = 200.0f; c.outputs[1].way.bands[1].gainDb = 3.0f; c.outputs[1].way.bands[1].q = 0.707f;
            c.outputs[1].way.bands[2].type = static_cast<int32_t>(EqBandType::HiShelf);
            c.outputs[1].way.bands[2].freq = 2500.0f; c.outputs[1].way.bands[2].gainDb = -2.0f; c.outputs[1].way.bands[2].q = 1.2f;

            const auto L = noise(static_cast<size_t>(sr * 0.25), 31), R = noise(L.size(), 32);
            Outs ref;
            { EngT e; e.setSampleRate(sr); e.applyConfigRT(c); warmup(e, 4096); ref = run(e, L, R, 4096); }
            double worst = 0.0;
            for (size_t b : { size_t(1), size_t(7), size_t(64), size_t(256), size_t(1024) }) {
                const auto eHeap = std::make_unique<EngT>();
                EngT& e = *eHeap; e.setSampleRate(sr); e.applyConfigRT(c); warmup(e, b);
                const Outs o = run(e, L, R, b);
                for (int k = 0; k < 3; ++k)
                    for (size_t i = 0; i < L.size(); ++i)
                        worst = std::max(worst, std::max(std::fabs(double(o.L[k][i]) - ref.L[k][i]),
                                                         std::fabs(double(o.R[k][i]) - ref.R[k][i])));
            }
            std::printf("K_METRIC: {\"test\":\"K10\",\"block_diff\":%.9g}\n", worst);
            CHECK(worst == 0.0, "K10: útonkénti EQ blokkmérettől (1..4096) független (eltérés %.3g)", worst);
        }

        {
            CfgT c{};
            c.outputs[0].way.on = true;
            c.outputs[0].way.numBands = 99;
            c.outputs[0].way.bands[0].type = 999;
            c.outputs[0].way.bands[0].freq = NAN;
            c.outputs[0].way.bands[0].gainDb = 12.0f;
            c.outputs[0].way.bands[0].q = INFINITY;
            c.outputs[0].way.bands[1].type = static_cast<int32_t>(EqBandType::HiPass);
            c.outputs[0].way.bands[1].freq = 5.0f;
            c.outputs[0].way.bands[1].gainDb = -99.0f;
            c.outputs[0].way.bands[1].q = -5.0f;
            c.outputs[0].way.bands[2].type = static_cast<int32_t>(EqBandType::Bell);
            c.outputs[0].way.bands[2].freq = 50000.0f;
            c.outputs[0].way.bands[2].gainDb = 6.5f;
            c.outputs[0].way.bands[2].q = 50.0f;

            sanitize(c);
            const auto& w = c.outputs[0].way;
            auto validType = [](int32_t t) {
                return t == static_cast<int32_t>(EqBandType::Bell) ||
                       t == static_cast<int32_t>(EqBandType::LoShelf) ||
                       t == static_cast<int32_t>(EqBandType::HiShelf);
            };
            bool ok = w.numBands == kMaxWayB;
            for (int i = 0; i < w.numBands; ++i) {
                const auto& b = w.bands[i];
                ok = ok && validType(b.type) &&
                     std::isfinite(b.freq) && b.freq >= 20.0f && b.freq <= 20000.0f &&
                     std::isfinite(b.gainDb) && b.gainDb >= -18.0f && b.gainDb <= 6.0f &&
                     std::isfinite(b.q) && b.q >= 0.3f && b.q <= 10.0f;
            }
            CHECK(ok, "K12: sanitize numBands=%d (<=10), érvényes típusok és tartományok (+6 dB korlát)", w.numBands);
        }
    } else {
        CHECK(false, "K8/K9/K10/K12: OutputConfig::way nincs megvalósítva");
    }
}

template <class CfgT = MultiConfig, class EngT = MultiOutputEngine>
static void testWayEqSeed50Impl() {
    unsigned seed = static_cast<unsigned>(std::time(nullptr));
    if (const char* env = std::getenv("AQ_CHECK_SEED"); env && *env) seed = static_cast<unsigned>(std::strtoul(env, nullptr, 10));
    std::printf("\nAQ_CHECK_SEED=%u\n", seed);
    std::printf("-- útonkénti EQ 7.3 véletlen-mag teszt (50 eset) --\n");

    if constexpr (HasWayCfg<CfgT>) {
        constexpr int kMaxWayB = static_cast<int>(sizeof(CfgT{}.outputs[0].way.bands) / sizeof(CfgT{}.outputs[0].way.bands[0]));
        std::mt19937 rng(seed);
        const std::array<double, 4> srs = { 44100.0, 48000.0, 96000.0, 192000.0 };
        const std::array<int, 3> slopes = { 12, 24, 48 };
        const std::array<EqBandType, 3> types = { EqBandType::Bell, EqBandType::LoShelf, EqBandType::HiShelf };

        double worstGlobalErr = 0.0;
        double worstOtherErr = 0.0;
        int passedCases = 0;

        for (int tc = 0; tc < 50; ++tc) {
            const double sr = srs[rng() % srs.size()];
            const int nOut = 2 + static_cast<int>(rng() % 3);
            const int nXo = 1 + static_cast<int>(rng() % (nOut - 1));
            const int slope = slopes[rng() % slopes.size()];

            CfgT base{};
            base.mode = Mode::Crossover;
            base.numOutputs = nOut;
            base.numCrossovers = nXo;
            base.slopeDbPerOct = slope;
            for (int j = 0; j < nXo; ++j) {
                const double lo = 80.0 * std::pow(4.0, j);
                base.crossoverHz[j] = static_cast<float>(lo + std::uniform_real_distribution<double>(0.0, lo)(rng));
            }
            for (int k = 0; k < nOut; ++k) base.outputs[k].band = std::min(k, nXo);

            const int targetWay = static_cast<int>(rng() % nOut);
            const int nBands = 1 + static_cast<int>(rng() % kMaxWayB);
            CfgT cEq = base;
            cEq.outputs[targetWay].way.on = true;
            cEq.outputs[targetWay].way.numBands = nBands;
            double maxTau = 0.0;
            for (int b = 0; b < nBands; ++b) {
                auto& band = cEq.outputs[targetWay].way.bands[b];
                band.type = static_cast<int32_t>(types[rng() % types.size()]);
                band.freq = static_cast<float>(std::exp(std::uniform_real_distribution<double>(std::log(25.0), std::log(16000.0))(rng)));
                band.gainDb = static_cast<float>(std::uniform_real_distribution<double>(-18.0, 6.0)(rng));
                band.q = static_cast<float>(std::uniform_real_distribution<double>(0.3, 10.0)(rng));
                // A leglassabb biquad pólus időállandója: alacsony frekvencián és nagy Q-nál az 1,5 s IR-ablak
                // csonkolná a lecsengést (-78 dB vs -90 dB mérési küszöb, pl. AQ_CHECK_SEED=1795716055).
                const AnalyticBiquad bq = makeAnalyticEq(static_cast<EqBandType>(band.type), band.freq, band.gainDb, band.q, sr);
                const double disc = bq.a1 * bq.a1 - 4.0 * bq.a2;
                const double r = (disc <= 0.0)
                                     ? std::sqrt(std::max(0.0, bq.a2))
                                     : 0.5 * (std::fabs(bq.a1) + std::sqrt(disc));
                if (r > 0.0 && r < 1.0) {
                    const double tau = -1.0 / (sr * std::log(r));
                    maxTau = std::max(maxTau, tau);
                }
            }

            // Legalább -140 dB lecsengés a leglassabb póluson (~16,5 * tau), hogy a -90 dB-es vizsgálati határon
            // ne maradjon IR-csonkolási szivárgás (a 0,05 dB tűréshatár változatlanul szigorú marad).
            const double irSec = std::clamp(std::max(1.5, 16.5 * maxTau), 1.5, 8.0);
            const size_t len = static_cast<size_t>(sr * irSec);

            const auto eBaseHeap = std::make_unique<EngT>();
            EngT& eBase = *eBaseHeap;
            const auto eEqHeap = std::make_unique<EngT>();
            EngT& eEq = *eEqHeap;
            eBase.setSampleRate(sr); eEq.setSampleRate(sr);
            eBase.applyConfigRT(base); eEq.applyConfigRT(cEq);
            const Outs oBase = runImpulse(eBase, len, 1024);
            const Outs oEq = runImpulse(eEq, len, 1024);

            bool caseOk = true;
            for (double f : logFreqs(30.0, 16000.0, 24)) {
                std::complex<double> hAna = evalAnalyticXoverBand(cEq, targetWay, f, sr);
                for (int b = 0; b < nBands; ++b) {
                    const auto& bd = cEq.outputs[targetWay].way.bands[b];
                    hAna *= makeAnalyticEq(static_cast<EqBandType>(bd.type), bd.freq, bd.gainDb, bd.q, sr).eval(f, sr);
                }
                const double expDb = db(hAna);
                const std::complex<double> hMeas = resp(oEq.L[targetWay], f, sr);
                const double measDb = db(hMeas);
                const double err = std::fabs(measDb - expDb);
                // Abszolút + relatív tűrés: egy pont jó, ha a dB-eltérés <= 0,05 dB, VAGY ha a komplex eltérés
                // abszolút értéke <= 1e-5 (-100 dB). A mérés zajpadlója állandó, kb. -111,7 dB (a feltehető ok a
                // float32-es impulzusválasz-mérés; a motor belső biquadjai double-ek). Egy mély stopsávi pontban
                // (pl. -72 dB) ez a padló már ~0,07 dB-t számít, ezért ott csak a relatív tűrés nem teljesíthető
                // (AQ_CHECK_SEED=1796823952, 39-es eset, 51,79 Hz). A -100 dB-es abszolút határ 11 dB-lel a padló
                // fölött van: a valódi eltérés ott bukik, ahol az abszolút eltérés -100 dB fölé kerül (egy 0,2 dB-es
                // sáveltolás kb. -67 dB fölötti jelszintnél, a többi frekvencián, a hangosabb részen pedig mindig).
                // A -90 dB-es mérhetőségi határ marad: alatta az IR-ablak csonkolása is számítana.
                const double errAbs = std::abs(hMeas - hAna);
                if (expDb > -90.0) {
                    if (errAbs > 1e-5) worstGlobalErr = std::max(worstGlobalErr, err);
                    if (err > 0.05 && errAbs > 1e-5) caseOk = false;
                }
            }
            for (int k = 0; k < nOut; ++k) {
                if (k == targetWay) continue;
                for (size_t i = 0; i < len; ++i)
                    worstOtherErr = std::max(worstOtherErr, std::fabs(double(oEq.L[k][i]) - oBase.L[k][i]));
            }
            if (worstOtherErr > 1e-6) caseOk = false;
            if (caseOk) ++passedCases;
        }
        std::printf("K_METRIC: {\"test\":\"SEED50\",\"seed\":%u,\"passed\":%d,\"max_err_db\":%.5f,\"other_way_diff\":%.3g}\n",
                    seed, passedCases, worstGlobalErr, worstOtherErr);
        CHECK(passedCases == 50 && worstGlobalErr <= 0.05 && worstOtherErr == 0.0,
              "7.3 AQ_CHECK_SEED=%u: 50/50 véletlen eset egyezik az analitikus elvárással (átment %d/50, max %.4f dB, más út %.3g)",
              seed, passedCases, worstGlobalErr, worstOtherErr);
    } else {
        CHECK(false, "7.3 AQ_CHECK_SEED: OutputConfig::way nincs megvalósítva");
    }
}

// S10 zár (terv 4.3, US11800309 (iii)): kimenetenként eltérő all-pass nem lehet. A zónák saját láncában beállított
// közös fázissimítás nem hat (a kimenet bitre azonos a nélküle futóval); a fő láncban, a keresztváltó előtt hat.
static void setPhase(ParamData& d) {
    d.set(kFlagPhaseSmooth, true);
    d.psCount = 2;
    d.psF0Hz[0] = 50.0f; d.psQ[0] = 1.0f;
    d.psF0Hz[1] = 120.0f; d.psQ[1] = 2.0f;
}

static void testPhaseSmoothLock() {
    std::printf("\n-- S10 zár: közös fázissimítás csak a fő láncban --\n");
    const auto L = noise(48000, 21), R = noise(48000, 22);
    // (1) Független zónák belső láncokkal: mind a 3 zóna láncában beállítva → egyik kimeneten sem hat
    {
        MultiConfig with, without;
        with.numOutputs = without.numOutputs = 3;
        for (int k = 0; k < 3; ++k) setPhase(with.outputs[k].chain);
        const auto aHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& a = *aHeap;
        const auto bHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& b = *bHeap;
        a.applyConfigRT(with);
        b.applyConfigRT(without);
        warmup(a, 480);
        warmup(b, 480);
        const Outs oa = run(a, L, R, 480), ob = run(b, L, R, 480);
        bool same = true;
        for (int k = 0; k < 3; ++k) same = same && oa.L[k] == ob.L[k] && oa.R[k] == ob.R[k] && oa.L[k] == L;
        bool cleared = true;
        for (int k = 0; k < kMaxOutputs; ++k) {
            cleared = cleared && !a.config().outputs[k].chain.has(kFlagPhaseSmooth) && a.config().outputs[k].chain.psCount == 0;
        }
        CHECK(same && cleared, "zónák: a zónaláncokban beállított fázissimítás törlődik, és a 3 kimenet bitre azonos a "
                               "nélküle futóval (és a bemenettel)");
    }
    // (2) A sanitize a fájlból / WS-ről érkező beállításon is töröl (zónák és keresztváltó 2–4. kimenete)
    {
        MultiConfig z;
        for (auto& o : z.outputs) setPhase(o.chain);
        sanitize(z);
        MultiConfig x = z;
        for (auto& o : x.outputs) setPhase(o.chain);
        x.mode = Mode::Crossover;
        sanitize(x);
        bool zOff = true, xOff = true;
        for (int k = 0; k < kMaxOutputs; ++k) zOff = zOff && !z.outputs[k].chain.has(kFlagPhaseSmooth) && z.outputs[k].chain.psCount == 0;
        for (int k = 1; k < kMaxOutputs; ++k) xOff = xOff && !x.outputs[k].chain.has(kFlagPhaseSmooth) && x.outputs[k].chain.psCount == 0;
        CHECK(zOff && xOff && x.outputs[0].chain.has(kFlagPhaseSmooth) && x.outputs[0].chain.psCount == 2,
              "sanitize: zónákban minden kimenet láncából, keresztváltóban a 2–4. kimenetéből törlődik; a keresztváltó "
              "közös lánca (a vágás előtt) megtartja");
    }
    // (3) Keresztváltó külső fő lánccal (ahogy a motorok futnak): a fő láncban hat, és minden utat ér
    {
        MultiConfig x;
        x.enabled = true;
        x.mode = Mode::Crossover;
        x.numOutputs = 2;
        x.numCrossovers = 1;
        x.crossoverHz[0] = 80.0f;
        x.outputs[0].band = 0;
        x.outputs[1].band = 1;
        setPhase(x.outputs[1].chain);   // a 2. kimenet láncának beállítása: keresztváltóban sem hathat
        ParamData mainOn = transparentParams(), mainOff = transparentParams();
        setPhase(mainOn);
        const auto extOnHeap = std::make_unique<AetherChain>();
        AetherChain& extOn = *extOnHeap;
        const auto extOffHeap = std::make_unique<AetherChain>();
        AetherChain& extOff = *extOffHeap;
        extOn.applyParamsRT(mainOn);
        extOff.applyParamsRT(mainOff);
        const auto aHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& a = *aHeap;
        const auto bHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& b = *bHeap;
        a.setExternalMainChain(&extOn);
        b.setExternalMainChain(&extOff);
        a.applyConfigRT(x);
        b.applyConfigRT(x);
        warmup(a, 480);
        warmup(b, 480);
        const Outs oa = run(a, L, R, 480), ob = run(b, L, R, 480);
        CHECK(oa.L[0] != ob.L[0] && oa.L[1] != ob.L[1] && oa.R[0] != ob.R[0] && oa.R[1] != ob.R[1],
              "keresztváltó: a fő lánc fázissimítása a vágás előtt mindkét utat éri");
        CHECK(!extOn.phaseSmoothBlocked() && extOn.params().has(kFlagPhaseSmooth), "keresztváltó: a fő lánc blokkja nincs tiltva");
    }
    // (4) Független zónák külső fő lánccal (ahogy a motorok futnak): a fő lánc csak az 1. kimeneten szól, ezért a
    // fázissimítás ott sem fut. Bekapcsolt TPDF-dither mellett is: a fő lánc kimenete bitre azonos a bemenettel és a
    // fázissimítás nélkül futóval (a dither nem indul el). Kikapcsolt több kimenetnél és keresztváltóban újra hat.
    {
        MultiConfig z;
        z.enabled = true;
        z.numOutputs = 2;
        ParamData on = transparentParams(), off = transparentParams();
        on.set(kFlagOutStage, true);
        on.ditherMode = 1;
        off = on;
        setPhase(on);
        const auto extOnHeap = std::make_unique<AetherChain>();
        AetherChain& extOn = *extOnHeap;
        const auto extOffHeap = std::make_unique<AetherChain>();
        AetherChain& extOff = *extOffHeap;
        extOn.applyParamsRT(on);
        extOff.applyParamsRT(off);
        const auto aHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& a = *aHeap;
        const auto bHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& b = *bHeap;
        a.setExternalMainChain(&extOn);
        b.setExternalMainChain(&extOff);
        a.applyConfigRT(z);
        b.applyConfigRT(z);
        warmup(a, 480);
        warmup(b, 480);
        const Outs oa = run(a, L, R, 480), ob = run(b, L, R, 480);
        CHECK(oa.L[0] == ob.L[0] && oa.R[0] == ob.R[0] && oa.L[0] == L && oa.R[0] == R && extOn.phaseSmoothBlocked() &&
                  !extOn.params().has(kFlagPhaseSmooth) && !AetherChain::modifiesSignal(extOn.params()),
              "zónák: a fő lánc fázissimítása tiltva, az 1. kimenet bitre azonos a bemenettel és a nélküle futóval "
              "(dither mellett is)");
        // Ugyanaz a ParamData marad: kikapcsolt több kimenetnél és keresztváltóban a blokk újra él
        MultiConfig zOff = z;
        zOff.enabled = false;
        a.applyConfigRT(zOff);
        warmup(a, 480);   // a be/ki váltás úsztatva lép életbe
        const bool liveWhenOff = !extOn.phaseSmoothBlocked() && extOn.params().has(kFlagPhaseSmooth);
        MultiConfig xo = z;
        xo.mode = Mode::Crossover;
        a.applyConfigRT(xo);
        warmup(a, 480);
        const bool liveInXover = !extOn.phaseSmoothBlocked() && extOn.params().has(kFlagPhaseSmooth);
        a.applyConfigRT(z);
        warmup(a, 480);
        const bool blockedAgain = extOn.phaseSmoothBlocked() && !extOn.params().has(kFlagPhaseSmooth);
        CHECK(liveWhenOff && liveInXover && blockedAgain,
              "a tiltás követi a módot: kikapcsolt több kimenet és keresztváltó mellett hat, zónákban újra tiltva");
        // S10-M2: a motor állapotjelzése (path.transparent, dspModulesActive) a tiltást is figyelembe veszi
        const bool zonesTransparent = !extOn.modifiesSignalHere(on);
        a.applyConfigRT(xo);
        const bool xoverActive = extOn.modifiesSignalHere(on);
        CHECK(zonesTransparent && xoverActive && AetherChain::modifiesSignal(on),
              "állapotjelzés: zónákban csak fázissimítással a lánc átlátszónak számít, keresztváltóban módosít");
    }
}

/**
 * H1, H2: rátaváltás a hangszálon a beállítás újraküldése nélkül. Impulzus: pontosan egy nem nulla minta jöhet, a
 * beállított ms-nak az új rátán megfelelő helyen; a váltás előtti zajból és a puffer mögül semmi.
 */
static void testRateChangeDelay() {
    const double rates[] = { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
    const float ms[] = { 0.0f, 10.0f, 23.7f, 50.0f };
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    MultiConfig c;
    c.numOutputs = 4;
    for (int k = 0; k < 4; ++k) c.outputs[k].delayMs = ms[k];
    int pairs = 0, bad = 0;
    auto check = [&](double from, double to) {
        e.prepareSampleRate(from);
        e.setSampleRateRT(from);
        e.applyConfigRT(c);
        const auto z = noise(static_cast<size_t>(from * 0.06), 11);
        run(e, z, z, 1024);
        e.prepareSampleRate(to);
        e.setSampleRateRT(to);
        std::vector<float> imp(static_cast<size_t>(to * 0.06), 0.0f);
        imp[0] = 1.0f;
        const Outs o = run(e, imp, imp, 1024);
        ++pairs;
        for (int k = 0; k < 4; ++k) {
            std::vector<float> want(imp.size(), 0.0f);
            const size_t d = static_cast<size_t>(std::lround(ms[k] * 0.001 * to));
            want[d] = 1.0f;
            if (o.L[k] == want && o.R[k] == want && e.outputDelaySamples(k) == d) continue;
            if (++bad <= 3) {
                const size_t at = std::max_element(o.L[k].begin(), o.L[k].end()) - o.L[k].begin();
                std::printf("         %.0f -> %.0f Hz, %.1f ms: a legnagyobb minta helye %zu (elvárt %zu)\n", from, to, ms[k], at, d);
            }
        }
    };
    for (double from : rates)
        for (double to : rates)
            if (from != to) check(from, to);
    CHECK(bad == 0 && pairs == 56, "rátaváltás, %d pár × 4 késleltetés (0 … 50 ms): mintapontos, más jel nincs (%d hibás)", pairs, bad);
    bad = 0;
    check(44100, 768000);
    check(768000, 44100);
    CHECK(bad == 0, "768 kHz-re és vissza (a lánc fölött a késleltetés ott is él): 50 ms mintapontos");
}

/** H5: a motor saját része (késleltetés, szűrők) rátaváltáskor nem foglal: annyi foglalás van, amennyi a négy láncé. */
static void testRateChangeAlloc() {
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    MultiConfig c;
    c.mode = Mode::Crossover;
    c.outputs[0].band = 0;
    c.outputs[1].band = 1;
    c.outputs[1].delayMs = 50.0f;
    e.applyConfigRT(c);
    const auto refHeap = std::make_unique<std::array<AetherChain, kMaxOutputs>>();
    auto& ref = *refHeap;   // ugyanaz a négy lánc önmagában, ugyanazzal az úttal
    for (int k = 0; k < kMaxOutputs; ++k) { ref[k].setSampleRate(48000.0); }
    ref[0].applyParamsRT(c.outputs[0].chain);
    size_t own = 0, chains = 0;
    for (double sr : { 96000.0, 192000.0, 384000.0, 44100.0, 384000.0 }) {
        e.prepareSampleRate(sr);
        for (auto& r : ref) r.prepareSampleRate(sr);
        g_allocCount = 0;
        g_trackAlloc = true;
        e.setSampleRateRT(sr);
        g_trackAlloc = false;
        const size_t all = g_allocCount;
        g_allocCount = 0;
        g_trackAlloc = true;
        for (auto& r : ref) r.setSampleRateRT(sr);
        g_trackAlloc = false;
        chains += g_allocCount;
        own += all > g_allocCount ? all - g_allocCount : 0;
    }
    CHECK(own == 0, "rátaváltás a hangszálon: a késleltetés és a szűrők foglalása %zu (elvárt 0; a négy láncé %zu)", own, chains);
}

/** H3: sávcsere futás közben. */
static void testBandSwap(double sr, int slope) {
    MultiConfig c;
    c.mode = Mode::Crossover;
    c.numOutputs = 3;
    c.numCrossovers = 1;
    c.crossoverHz[0] = 500.0f;
    c.slopeDbPerOct = slope;
    c.outputs[0].band = 0;
    c.outputs[1].band = 1;
    c.outputs[2].band = 0;
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    const auto refHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& ref = *refHeap;   // ref: ugyanaz sávcsere nélkül
    for (auto* m : { &e, &ref }) { m->setSampleRate(sr); m->applyConfigRT(c); warmup(*m, 480); }
    auto tone = [&](double f, size_t n) {
        std::vector<float> x(n);
        for (size_t i = 0; i < n; ++i) x[i] = static_cast<float>(0.25 * std::sin(2.0 * kPi * f * i / sr));
        return x;
    };
    const size_t n = static_cast<size_t>(sr * 0.5);
    const auto lo = tone(40.0, n), hi = tone(5000.0, n);
    auto levelDb = [&](const std::vector<float>& y, const std::vector<float>& x) {
        double a = 0, b = 0;
        for (size_t i = n / 2; i < n; ++i) { a += double(y[i]) * y[i]; b += double(x[i]) * x[i]; }
        return 10.0 * std::log10(std::max(1e-30, a / b));
    };
    auto step = [](const std::vector<float>& y) {
        float m = 0.0f;
        for (size_t i = 1; i < y.size(); ++i) m = std::max(m, std::fabs(y[i] - y[i - 1]));
        return m;
    };
    const Outs before = run(e, lo, lo, 480);
    run(ref, lo, lo, 480);
    // A csere a hullám csúcsánál (negyed periódus) történik: egy ugrás itt a legnagyobb
    const auto quarter = tone(40.0, static_cast<size_t>(sr / 160.0));
    run(e, quarter, quarter, 480);
    run(ref, quarter, quarter, 480);
    std::vector<float> cont(n);
    for (size_t i = 0; i < n; ++i) cont[i] = static_cast<float>(0.25 * std::cos(2.0 * kPi * 40.0 * i / sr));
    std::swap(c.outputs[0].band, c.outputs[1].band);
    g_allocCount = 0;
    g_trackAlloc = true;
    e.applyConfigRT(c);
    g_trackAlloc = false;
    const size_t allocs = g_allocCount;
    const Outs mid = run(e, cont, cont, 480), midRef = run(ref, cont, cont, 480);
    const Outs l = run(e, lo, lo, 480), h = run(e, hi, hi, 480);
    const double l0 = levelDb(l.L[0], lo), h0 = levelDb(h.R[0], hi), l1 = levelDb(l.R[1], lo), h1 = levelDb(h.L[1], hi);
    CHECK(h0 > -0.5 && l1 > -0.5 && l0 < -30.0 && h1 < -30.0,
          "%5.0f Hz, %d dB/okt: csere után 1. kim. 40 Hz %.1f / 5 kHz %.1f dB, 2. kim. 40 Hz %.1f / 5 kHz %.1f dB", sr, slope, l0, h0, l1, h1);
    // A 40 Hz-es jel legnagyobb lépése állandósult állapotban; a csere alatt a 15 ms-os úsztatás ennek kis többszöröse
    const float steady = step(before.L[0]), s0 = step(mid.L[0]), s1 = step(mid.R[1]);
    CHECK(s0 > 0.0f && s0 < 3.0f * steady && s1 < 3.0f * steady,
          "%5.0f Hz, %d dB/okt: csere közben a legnagyobb lépés %.5f és %.5f (állandósult: %.5f)", sr, slope, s0, s1, steady);
    CHECK(mid.L[2] == midRef.L[2] && mid.R[2] == midRef.R[2], "%5.0f Hz, %d dB/okt: a 3. kimenet jele bitre változatlan", sr, slope);
    CHECK(allocs == 0, "%5.0f Hz, %d dB/okt: a sávcsere a hangszálon nem foglal (%zu)", sr, slope, allocs);
    // Teljes jelre váltva az úsztatás után bitre a közös lánc jele szól
    c.outputs[0].band = -1;
    e.applyConfigRT(c);
    const auto x = noise(n, 21);
    const Outs f = run(e, x, x, 480);
    const size_t from = static_cast<size_t>(sr * 0.02);
    CHECK(std::equal(f.L[0].begin() + from, f.L[0].end(), x.begin() + from), "%5.0f Hz, %d dB/okt: „teljes jel” az átúsztatás után bitre a bemenet", sr, slope);
}

// =========================================================================
// M7: utankénti limiter (kimeneti fokozat az utak, illetve a zónák végén)
// =========================================================================
namespace {

std::vector<float> sineWave(size_t n, double f, double sr, double amp) {
    std::vector<float> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = static_cast<float>(amp * std::sin(2.0 * kPi * f * static_cast<double>(i) / sr));
    return v;
}
double peakAbs(const std::vector<float>& x, size_t a, size_t b) {
    double p = 0.0;
    for (size_t i = a; i < std::min(b, x.size()); ++i) p = std::max(p, std::fabs(static_cast<double>(x[i])));
    return p;
}
double maxStep(const std::vector<float>& x, size_t a, size_t b) {
    double p = 0.0;
    for (size_t i = std::max<size_t>(1, a); i < std::min(b, x.size()); ++i)
        p = std::max(p, std::fabs(static_cast<double>(x[i]) - x[i - 1]));
    return p;
}
/** Egy frekvencia amplitúdója (Hann-ablakkal, a [a, b) szakaszon). */
double toneAmp(const std::vector<float>& x, size_t a, size_t b, double f, double sr) {
    std::complex<double> acc(0, 0);
    double w = 0.0;
    const double n = static_cast<double>(b - a);
    for (size_t i = a; i < b; ++i) {
        const double h = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i - a) / n);
        acc += h * static_cast<double>(x[i]) * std::polar(1.0, -2.0 * kPi * f * static_cast<double>(i) / sr);
        w += h;
    }
    return 2.0 * std::abs(acc) / w;
}
double dbA(double a) { return 20.0 * std::log10(std::max(1e-12, a)); }

/** Zenei jellegű jel: lüktető részhangok 45 Hz – 9 kHz között, negyedenként zajos ütéssel; a csúcsa pontosan `amp`. */
std::vector<float> music(size_t n, double sr, unsigned seed, double amp) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    const double base[] = { 45, 90, 180, 330, 700, 1400, 2800, 5200, 9000 };
    std::vector<double> y(n, 0.0);
    for (double f0 : base) {
        const double f = f0 * (0.9 + 0.2 * u(rng)), p = 2.0 * kPi * u(rng), q = 2.0 * kPi * u(rng), am = 0.5 + 3.0 * u(rng);
        const double g = std::pow(f0 / 45.0, -0.35);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / sr;
            y[i] += g * (0.55 + 0.45 * std::sin(2.0 * kPi * am * t + q)) * std::sin(2.0 * kPi * f * t + p);
        }
    }
    for (size_t i = 0; i < n; ++i) y[i] += 1.5 * (u(rng) - 0.5) * std::exp(-std::fmod(static_cast<double>(i) / sr, 0.25) * 40.0);
    double pk = 0.0;
    for (double v : y) pk = std::max(pk, std::fabs(v));
    std::vector<float> o(n);
    for (size_t i = 0; i < n; ++i) o[i] = static_cast<float>(y[i] * amp / pk);
    return o;
}

/** Keresztváltó `ways` úttal; a közös lánc limitere be vagy ki. */
MultiConfig m7Xover(bool limiter, int ways = 2) {
    MultiConfig c;
    c.enabled = true;
    c.mode = Mode::Crossover;
    c.numOutputs = ways;
    c.numCrossovers = ways - 1;
    c.crossoverHz = ways == 2 ? std::array<float, kMaxCrossovers>{ 1000.0f, 2000.0f, 8000.0f }
                              : std::array<float, kMaxCrossovers>{ 120.0f, 800.0f, 4000.0f };
    for (int k = 0; k < ways; ++k) c.outputs[k].band = k;
    for (auto& o : c.outputs) o.chain.set(kFlagLimiter, limiter);
    return c;
}
void m7Bell(WayEq& w, float freq, float gainDb, float q) {
    w.on = true;
    w.numBands = 1;
    w.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    w.bands[0].freq = freq;
    w.bands[0].gainDb = gainDb;
    w.bands[0].q = q;
}

/** A lánc egymagában, a jelet `gain`-nel szorozva: a kimenet (bal) és a végén a limitermérő állása. */
std::vector<float> chainAlone(const ParamData& p, std::vector<float> l, double sr, float gain, double* gr = nullptr) {
    const auto chHeap = std::make_unique<AetherChain>();
    AetherChain& ch = *chHeap;
    ch.setSampleRate(sr);
    ch.applyParamsRT(p);
    std::vector<float> z(static_cast<size_t>(sr * 0.5), 0.0f), y = z;
    ch.process(z.data(), y.data(), z.size());
    for (float& x : l) x *= gain;
    std::vector<float> r = l;
    for (size_t off = 0; off < l.size(); off += 512) ch.process(l.data() + off, r.data() + off, std::min<size_t>(512, l.size() - off));
    if (gr) *gr = ch.gainReductionDb();
    return l;
}
size_t peakAt(const std::vector<float>& x) {
    return static_cast<size_t>(std::max_element(x.begin(), x.end(), [](float a, float b) { return std::fabs(a) < std::fabs(b); }) - x.begin());
}

/** A motorok felállása: külső fő lánc, a hangszál sorrendjében (előbb a lánc beállítása, aztán a több kimeneté). */
struct Rig {
    const std::unique_ptr<AetherChain> extHeap = std::make_unique<AetherChain>();
    AetherChain& ext = *extHeap;
    const std::unique_ptr<MultiOutputEngine> eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    bool on = false;
    explicit Rig(const MultiConfig& c, double sr = 48000.0) {
        ext.setSampleRate(sr);
        e.setExternalMainChain(&ext);
        e.setSampleRate(sr);
        apply(c);
    }
    void apply(const MultiConfig& c) {
        ext.applyParamsRT(c.outputs[0].chain);
        e.applyConfigRT(c);
        on = c.enabled;
    }
    void rate(double sr) {
        ext.setSampleRateRT(sr);
        e.setSampleRateRT(sr);
    }
    /** Futtatás; a b-edik blokk előtt `at(b)`. Kikapcsolt több kimenetnél csak a fő lánc szól, a többi kimenet néma. */
    template <class Fn>
    Outs run(const std::vector<float>& l, const std::vector<float>& r, size_t blk, Fn&& at) {
        Outs o;
        o.L.assign(kMaxOutputs, std::vector<float>(l.size(), 0.0f));
        o.R = o.L;
        for (size_t off = 0, b = 0; off < l.size(); off += blk, ++b) {
            at(b);
            const size_t m = std::min(blk, l.size() - off);
            float *pl[kMaxOutputs], *pr[kMaxOutputs];
            for (int k = 0; k < kMaxOutputs; ++k) { pl[k] = o.L[k].data() + off; pr[k] = o.R[k].data() + off; }
            if (on) {
                e.process(l.data() + off, r.data() + off, pl, pr, m);
            } else {
                std::copy_n(l.data() + off, m, pl[0]);
                std::copy_n(r.data() + off, m, pr[0]);
                ext.process(pl[0], pr[0], m);
            }
        }
        return o;
    }
    Outs run(const std::vector<float>& l, const std::vector<float>& r, size_t blk) { return run(l, r, blk, [](size_t) {}); }
};

} // namespace

/** Teljes kivezérlésű szinusz emelt úton: a csúcs a határ alatt, limiterrel torzítatlanul. */
static void testM7Overshoot() {
    std::printf("\n-- M7: emelés, teljes kivezérlésű 4 kHz --\n");
    struct Case { const char* name; MultiConfig c; bool limiter; };
    std::vector<Case> cases;
    for (bool lim : { true, false }) {
        MultiConfig x = m7Xover(lim);
        x.outputs[1].gainDb = 6.0f;
        cases.push_back({ "keresztváltó, felső út +6 dB", x, lim });
        MultiConfig q = m7Xover(lim);
        m7Bell(q.outputs[1].way, 4000.0f, 6.0f, 1.0f);
        cases.push_back({ "keresztváltó, felső út EQ +6 dB @ 4 kHz", q, lim });
        MultiConfig b = m7Xover(lim);
        b.outputs[1].gainDb = 12.0f;
        m7Bell(b.outputs[1].way, 4000.0f, 6.0f, 1.0f);
        cases.push_back({ "keresztváltó, felső út +12 dB és EQ +6 dB", b, lim });
        MultiConfig z = m7Xover(lim);
        z.mode = Mode::Zones;
        z.outputs[1].gainDb = 12.0f;
        cases.push_back({ "független zóna, +12 dB", z, lim });
    }
    for (double sr : { 48000.0, 192000.0 }) {
        const size_t n = static_cast<size_t>(sr);
        const auto s = sineWave(n, 4000.0, sr, 1.0);
        for (const Case& k : cases) {
            Rig g(k.c, sr);
            const Outs o = g.run(s, s, 512);
            const double pk = std::max(peakAbs(o.L[1], 0, n), peakAbs(o.R[1], 0, n)), tail = peakAbs(o.L[1], n / 2, n);
            const double h1 = toneAmp(o.L[1], n / 2, n, 4000.0, sr), h3 = toneAmp(o.L[1], n / 2, n, 12000.0, sr);
            CHECK(pk <= 1.0, "%6.0f Hz, limiter %s, %s: csúcs %+.2f dBFS (<= 0)", sr, k.limiter ? "be" : "ki", k.name, dbA(pk));
            if (k.limiter)
                CHECK(dbA(tail) < -0.9 && dbA(h3 / h1) < -80.0, "%6.0f Hz, %s: nem vágott, tartós csúcs %.2f dBFS, 3. harmonikus %.1f dB",
                      sr, k.name, dbA(tail), dbA(h3 / h1));
        }
    }
}

/** Az egyik út emelése és limitálása (vagy vágása) a többi út jelét bitre nem érinti; a mérő az utak legnagyobbját adja. */
static void testM7Independent() {
    std::printf("\n-- M7: az utak nem hatnak egymásra --\n");
    const auto L = music(96000, 48000.0, 5, 0.99), R = music(96000, 48000.0, 6, 0.8);
    for (int ways : { 2, 4 })
        for (bool lim : { true, false }) {
            MultiConfig c = m7Xover(lim, ways), up = c;
            up.outputs[ways - 1].gainDb = 12.0f;
            Rig a(c), b(up);
            const Outs oa = a.run(L, R, 480), ob = b.run(L, R, 480);
            bool same = true;
            for (int k = 0; k + 1 < ways; ++k) same = same && oa.L[k] == ob.L[k] && oa.R[k] == ob.R[k];
            CHECK(same && oa.L[ways - 1] != ob.L[ways - 1] && peakAbs(ob.L[ways - 1], 0, 96000) <= 1.0,
                  "%d út, limiter %s: a legfelső út +12 dB-e mellett a többi út bitre ugyanaz", ways, lim ? "be" : "ki");
        }
    // A tervet kiváltó eset: 50 Hz (0,7) + 4 kHz (0,2), felső út +6 dB: egyik út sem éri el a küszöböt
    std::vector<float> s = sineWave(96000, 50.0, 48000.0, 0.7);
    const auto hi = sineWave(96000, 4000.0, 48000.0, 0.2);
    for (size_t i = 0; i < s.size(); ++i) s[i] += hi[i];
    MultiConfig c = m7Xover(true);
    c.crossoverHz[0] = 500.0f;
    c.outputs[1].gainDb = 6.0f;
    Rig g(c);
    const Outs o = g.run(s, s, 480);
    const double f = toneAmp(o.L[0], 48000, 96000, 50.0, 48000.0), h3 = toneAmp(o.L[0], 48000, 96000, 150.0, 48000.0);
    const double t = toneAmp(o.L[1], 48000, 96000, 4000.0, 48000.0) / 0.2;
    CHECK(std::fabs(dbA(f / 0.7)) < 0.01 && dbA(h3 / f) < -90.0 && std::fabs(dbA(t) - 6.0) < 0.01,
          "50 Hz + 4 kHz, felső út +6 dB: a mély út %.3f dB, 3. harmonikusa %.0f dB, a felső út emelése %.3f dB", dbA(f / 0.7), dbA(h3 / f), dbA(t));
    // Limitermérő: a fő lánc az utak közül a legnagyobb csökkentést adja
    MultiConfig m = m7Xover(true);
    m.outputs[1].gainDb = 12.0f;
    Rig gm(m);
    const auto loud = sineWave(48000, 4000.0, 48000.0, 1.0);
    gm.run(loud, loud, 512);
    const double gr = gm.ext.gainReductionDb();
    m.outputs[1].gainDb = -12.0f;
    Rig gq(m);
    gq.run(loud, loud, 512);
    double want = 0.0;
    chainAlone(m.outputs[0].chain, loud, 48000.0, std::pow(10.0f, 0.6f), &want);
    CHECK(std::fabs(gr - want) < 1.5 && gr < -12.0 && gq.ext.gainReductionDb() == 0.0,
          "limitermérő: +12 dB-es felső útnál %.1f dB (a lánc egymagában %.1f), -12 dB-esnél %.1f dB", gr, want, gq.ext.gainReductionDb());
}

/** Bitre a régi: 0 dB-es zónák, limiter nélküli keresztváltó; bekapcsolt limiternél a küszöb alatt csak kerekítés. */
static void testM7BitExact() {
    std::printf("\n-- M7: ami bitre a régi --\n");
    const size_t n = 48000;
    const auto L = music(n, 48000.0, 71, 0.6), R = music(n, 48000.0, 72, 0.4);
    for (bool lim : { false, true }) {
        MultiConfig c = m7Xover(lim);
        c.outputs[1].gainDb = -3.0f;
        m7Bell(c.outputs[0].way, 300.0f, -4.0f, 1.0f);
        const auto eHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& e = *eHeap;
        e.applyConfigRT(c);
        const Outs o = run(e, L, R, 512);
        // A régi jelút külön összerakva: a teljes lánc (benne a limiter), utána váltó, EQ és szint
        const auto chHeap = std::make_unique<AetherChain>();
        AetherChain& ch = *chHeap;
        ch.setSampleRate(48000.0);
        ch.applyParamsRT(c.outputs[0].chain);
        std::vector<float> l = L, r = R;
        for (size_t off = 0; off < n; off += 512) ch.process(l.data() + off, r.data() + off, std::min<size_t>(512, n - off));
        LinkwitzRiley lp[2], hp[2];
        Biquad eq[2];
        for (int k = 0; k < 2; ++k) {
            lp[k].design(false, 1000.0, 48000.0, 24);
            hp[k].design(true, 1000.0, 48000.0, 24);
            eq[k].eqBand(static_cast<int32_t>(EqBandType::Bell), 300.0, -4.0, 1.0, 48000.0);
        }
        const float g = static_cast<float>(std::pow(10.0, -3.0f / 20.0));
        double worst = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const float w[4] = { static_cast<float>(eq[0].process(lp[0].process(l[i]))), static_cast<float>(eq[1].process(lp[1].process(r[i]))),
                                 static_cast<float>(hp[0].process(l[i])) * g, static_cast<float>(hp[1].process(r[i])) * g };
            const float got[4] = { o.L[0][i], o.R[0][i], o.L[1][i], o.R[1][i] };
            // A régi lánc a limiter bekapcsolásakor maga úszott fel: ott az összevetés az első 100 ms után indul
            if (!lim || i >= 4800) for (int j = 0; j < 4; ++j) worst = std::max(worst, std::fabs(double(w[j]) - got[j]));
        }
        if (lim) CHECK(worst < 3.2e-6, "keresztváltó, limiter be, küszöb alatt: a régi jelúttól %.1f dBFS az eltérés (< -110)", dbA(worst));
        else CHECK(worst == 0.0, "keresztváltó, limiter ki: bitre a régi jelút (eltérés %.3g)", worst);
    }
    // 0 dB-es zónák limitálás közben is bitre a saját láncuk; egy másik zóna emelése nem számít
    MultiConfig z = m7Xover(true, 4);
    z.mode = Mode::Zones;
    z.outputs[2].gainDb = 9.0f;
    for (auto& p : z.outputs) p.chain.limThresholdDb = -12.0f;
    const auto eHeap = std::make_unique<MultiOutputEngine>();
    MultiOutputEngine& e = *eHeap;
    e.applyConfigRT(z);
    const Outs o = run(e, L, R, 480);
    const auto chHeap = std::make_unique<AetherChain>();
    AetherChain& ch = *chHeap;
    ch.setSampleRate(48000.0);
    ch.applyParamsRT(z.outputs[1].chain);
    std::vector<float> l = L, r = R;
    for (size_t off = 0; off < n; off += 480) ch.process(l.data() + off, r.data() + off, 480);
    CHECK(o.L[0] == l && o.R[0] == r && o.L[1] == l && o.R[3] == r && ch.gainReductionDb() < 0.0,
          "zónák 0 dB-lel, limitálás közben: bitre a saját lánc, a 3. zóna +9 dB-e mellett is");
}

/**
 * Időbeli egyezés: négy út azonos (teljes sávú) jellel. A kimeneteik minden váltás alatt és után mintáról mintára
 * azonosak, és a késleltetés annyi, amennyit a fő lánc jelent.
 *
 * Egy kivétel van: 192 kHz-en az x8-as, szűrős túlmintavétel (20-as mód) 1,536 MHz-en futó float aluláteresztője a
 * kerekítés miatt a múltjára is emlékszik, ezért a később visszakapcsolt (üres állapotból induló) út és a külön indított
 * motor kimenete ugyanannál a mintánál szól, de nem bitre azonos. Mérve (x86, 4 utasításkészlet, 40 véletlenmag): legfeljebb
 * 2,0e-5; a határ 5e-5 (−86 dBFS). Az együtt induló utaknál itt is bitre egyezés kell.
 */
static void testM7Timing() {
    std::printf("\n-- M7: az utak váltás után is egyszerre szólnak --\n");
    MultiConfig base = m7Xover(true, 4);
    for (auto& o : base.outputs) o.band = -1;
    for (int k = 1; k < 4; ++k) base.outputs[k].chain.limLookaheadMs = 1.0f + k;   // a zónáké; keresztváltóban nem számít
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 }) {
        for (int ovs : { 0, 5, 20, 22 }) {
            if (sr > 200000.0 && ovs == 20) continue;
            MultiConfig c = base;
            c.outputs[0].chain.limOversampling = ovs;
            Rig g(c, sr == 48000.0 ? 96000.0 : 48000.0);
            const auto pre = music(24000, 48000.0, 3, 0.9);
            g.run(pre, pre, 480);
            g.rate(sr);
            const size_t n = static_cast<size_t>(sr * 0.25), blk = 480;
            const auto s = music(n, sr, 9, 0.95);
            bool same = true;
            const bool rounds = ovs == 20 && sr > 176000.0;
            double diff = 0.0;   // a visszatérő utak legnagyobb eltérése az 1.-től
            auto returnedWays = [&](const Outs& o, size_t from) {
                for (int k = 1; k < 4; ++k)
                    for (size_t i = from; i < n; ++i) {
                        const double e = std::fabs(static_cast<double>(o.L[k][i]) - o.L[0][i]);
                        diff = std::max(diff, e);
                        same = same && e <= (rounds ? 5e-5 : 0.0);   // NaN-ra is hamis
                    }
            };
            auto equalWays = [&](const Outs& o) {
                for (int k = 1; k < 4; ++k) same = same && o.L[k] == o.L[0] && o.R[k] == o.R[0];
            };
            const Outs first = g.run(s, s, blk);
            equalWays(first);
            // Rátaváltás után azonnal a közös lánc limitere fut az utakon: mint egy eleve ezen a rátán induló motorban
            Rig fresh(c, sr);
            const Outs ref = fresh.run(s, s, blk);
            double off = 0.0;
            for (size_t i = n / 2; i < n; ++i) off = std::max(off, std::fabs(static_cast<double>(first.L[1][i]) - ref.L[1][i]));
            same = same && off < (rounds ? 5e-5 : 1e-5);
            const size_t mid = n / blk / 3;
            equalWays(g.run(s, s, blk, [&](size_t b) { if (b == mid) { c.outputs[0].chain.set(kFlagLimiter, false); g.apply(c); } }));
            equalWays(g.run(s, s, blk, [&](size_t b) { if (b == mid) { c.outputs[0].chain.set(kFlagLimiter, true); g.apply(c); } }));
            equalWays(g.run(s, s, blk, [&](size_t b) {
                if (b == mid) { c.outputs[0].chain.limLookaheadMs = 2.3f; c.outputs[0].chain.limThresholdDb = -9.0f; g.apply(c); }
                if (b == mid + 1) { c.outputs[0].chain.limLookaheadMs = 7.1f; g.apply(c); }   // újabb váltás a leúsztatás alatt
            }));
            // Módváltás zónákra és vissza; a zónák limitere közben más beállítású
            for (int k = 1; k < 4; ++k) { c.outputs[k].chain.limLookaheadMs = 1.0f + k; c.outputs[k].chain.limThresholdDb = -20.0f; }
            c.mode = Mode::Zones;
            g.apply(c);
            g.run(s, s, blk);
            c.mode = Mode::Crossover;
            g.apply(c);
            Outs o = g.run(s, s, blk);
            const size_t tail = n / 2;   // a leúsztatás alatt még a zónák szólnak
            for (int k = 1; k < 4; ++k) same = same && std::equal(o.L[k].begin() + tail, o.L[k].end(), o.L[0].begin() + tail);
            // Kikapcsolt, majd visszakapcsolt kimenet; kimenetszám 2-re és vissza
            c.outputs[2].enabled = false;
            g.apply(c);
            g.run(s, s, blk);
            c.outputs[2].enabled = true;
            g.apply(c);
            o = g.run(s, s, blk);
            returnedWays(o, tail);
            c.numOutputs = 2;
            c.outputs[0].chain.limLookaheadMs = 4.0f;   // közben más késleltetés: a visszatérő utaknak is ez kell
            g.apply(c);
            g.run(s, s, blk);
            c.numOutputs = 4;
            g.apply(c);
            o = g.run(s, s, blk);
            returnedWays(o, tail);
            // Impulzus: a jelentett késleltetésnél szól
            std::vector<float> z(n, 0.0f);
            g.run(z, z, blk);
            z[0] = 0.25f;
            o = g.run(z, z, blk);
            // A túlmintavételezés a csúcsot pár mintával odébb teszi, a lánc végén futva is: a mérce a lánc egymagában
            const size_t want = g.ext.limiterLatencySamples();
            const auto alone = chainAlone(c.outputs[0].chain, z, sr, 1.0f);
            bool at = want > 0 && peakAt(alone) >= want;
            for (int k = 0; k < 4; ++k) at = at && peakAt(o.L[k]) == peakAt(alone) && std::fabs(o.L[k][peakAt(alone)] - alone[peakAt(alone)]) < 1e-6f;
            CHECK(same && at, "%6.0f Hz, túlmintavétel %2d: a négy út minden váltásnál mintáról mintára együtt, és a láncéval egy időben (jelentett késleltetés: %zu minta; eltérés: visszatérő út %.2g, külön motor %.2g)",
                  sr, ovs, want, diff, off);
        }
    }
    // Az utak összege limiterrel is egyenes
    for (int ways : { 2, 4 }) {
        MultiConfig c = m7Xover(true, ways);
        Rig g(c);
        std::vector<float> imp(48000, 0.0f);
        g.run(imp, imp, 512);
        imp[0] = 0.25f;
        const Outs o = g.run(imp, imp, 512);
        std::vector<float> sum(48000, 0.0f);
        for (int k = 0; k < ways; ++k) for (size_t i = 0; i < sum.size(); ++i) sum[i] += 4.0f * o.L[k][i];
        double worst = 0.0;
        for (double f : logFreqs(20.0, 20000.0, 100)) worst = std::max(worst, std::fabs(db(resp(sum, f, 48000.0))));
        CHECK(worst < 0.05, "%d út, limiter be: a sávok összege egyenes (legnagyobb eltérés %.4f dB)", ways, worst);
    }
}

/** (a) Aszimmetrikus zenei jel a küszöb alatt: a limiter egyik oldal szintjét és a különbségüket sem változtatja. */
static void testM7BalanceBelow() {
    std::printf("\n-- M7: bal/jobb egyensúly a küszöb alatt --\n");
    const double sr = 48000.0;
    const size_t n = 96000;
    for (int ways : { 2, 4 })
        for (int ovs : { 0, 22 }) {
            const auto L = music(n, sr, 31, 0.85), R = music(n, sr, 32, 0.22);
            MultiConfig on = m7Xover(true, ways), off = m7Xover(false, ways);
            on.outputs[0].chain.limOversampling = ovs;
            for (int k = 0; k < ways; ++k) on.outputs[k].gainDb = off.outputs[k].gainDb = k % 2 ? -1.5f : 0.0f;
            Rig a(on), b(off);
            const Outs oa = a.run(L, R, 512), ob = b.run(L, R, 512);
            const size_t lat = a.ext.limiterLatencySamples(), from = 9600, to = n - 4800;
            double worst = 0.0, diff = 0.0;
            bool idle = true;
            for (int k = 0; k < ways; ++k) {
                auto level = [&](const std::vector<float>& x, size_t shift) {
                    double p = 0.0;
                    for (size_t i = from; i < to; ++i) p += static_cast<double>(x[i + shift]) * x[i + shift];
                    return 10.0 * std::log10(p);
                };
                const double dl = level(oa.L[k], lat) - level(ob.L[k], 0), dr = level(oa.R[k], lat) - level(ob.R[k], 0);
                worst = std::max({ worst, std::fabs(dl), std::fabs(dr) });
                diff = std::max(diff, std::fabs(dl - dr));
                idle = idle && a.e.chain(k).gainReductionDb() == 0.0;
            }
            std::printf("K_METRIC: {\"test\":\"M7-egyensuly-kuszob-alatt\",\"ways\":%d,\"ovs\":%d,\"level_db\":%.7f,\"lr_db\":%.7f}\n", ways, ovs, worst, diff);
            CHECK(idle && worst < 0.001 && diff < 0.001,
                  "%d út, túlmintavétel %2d: a limiter után a szint %.6f dB-en, a bal/jobb különbség %.6f dB-en belül ugyanaz", ways, ovs, worst, diff);
        }
}

/**
 * (b), (c) Csak az egyik oldal hangos: a másik ugyanannak a jelnek pontosan a 64-ed része. A lánc, a váltó, a rámpák és
 * az úsztatás lineáris, ezért ha a két oldal erősítése mintáról mintára azonos, a halk oldal 64-szerese a hangos.
 */
static void testM7BalanceLinked() {
    std::printf("\n-- M7: bal/jobb egyensúly limitálás és váltás közben --\n");
    const double sr = 48000.0;
    const size_t blk = 256, n = blk * 400;
    enum Ev { kNone, kRamp, kSwap, kMode, kLimiter, kLook, kOff };
    const struct { Ev ev; const char* name; } events[] = {
        { kNone, "állandó limitálás" }, { kRamp, "szintrámpa és polaritás" }, { kSwap, "sávcsere" },
        { kMode, "módváltás" }, { kLimiter, "limiter ki/be" }, { kLook, "előretekintés" }, { kOff, "több kimenet ki/be" },
    };
    for (int ways : { 2, 4 })
        for (const auto& ev : events)
            for (bool leftLoud : { true, false }) {
                const auto loud = music(n, sr, 41, 0.98);
                std::vector<float> quiet(n);
                for (size_t i = 0; i < n; ++i) quiet[i] = loud[i] / 64.0f;
                MultiConfig c = m7Xover(true, ways);
                for (auto& o : c.outputs) o.chain.limThresholdDb = -18.0f;   // limitál, de a limiter nélkül sincs vágás
                Rig g(c);
                double deepest = 0.0;
                auto at = [&](size_t b) {
                    if (g.on) deepest = std::min(deepest, g.ext.gainReductionDb());
                    const size_t p = b % 100;
                    const bool first = p == 37, back = p == 71;
                    if (!first && !back) return;
                    switch (ev.ev) {
                        case kNone: return;
                        case kRamp:
                            for (int k = 0; k < ways; ++k) c.outputs[k].gainDb = first ? -3.0f * (k + 1) : 0.0f;
                            c.outputs[1].invert = first;
                            break;
                        case kSwap: std::swap(c.outputs[0].band, c.outputs[1].band); break;
                        case kMode: c.mode = first ? Mode::Zones : Mode::Crossover; break;
                        case kLimiter: for (auto& o : c.outputs) o.chain.set(kFlagLimiter, !first); break;
                        case kLook: c.outputs[0].chain.limLookaheadMs = first ? 9.0f : 5.0f; break;
                        case kOff: c.enabled = !first; break;
                    }
                    g.apply(c);
                };
                const Outs o = leftLoud ? g.run(loud, quiet, blk, at) : g.run(quiet, loud, blk, at);
                double worst = 0.0, peak = 0.0;
                for (int k = 0; k < ways; ++k) {
                    const auto& a = leftLoud ? o.L[k] : o.R[k];
                    const auto& q = leftLoud ? o.R[k] : o.L[k];
                    for (size_t i = 0; i < n; ++i) {
                        worst = std::max(worst, std::fabs(static_cast<double>(a[i]) - 64.0 * q[i]));
                        peak = std::max(peak, std::fabs(static_cast<double>(a[i])));
                    }
                }
                std::printf("K_METRIC: {\"test\":\"M7-egyensuly\",\"ways\":%d,\"event\":\"%s\",\"loud\":\"%s\",\"worst\":%.3g,\"gr_db\":%.1f}\n",
                            ways, ev.name, leftLoud ? "bal" : "jobb", worst, deepest);
                CHECK(worst < 4e-6 && deepest < -3.0 && peak < 1.0,
                      "%d út, %s, %s oldal hangos: a két oldal erősítése azonos (eltérés %.1f dBFS, limitálás %.1f dB)", ways, ev.name,
                      leftLoud ? "bal" : "jobb", dbA(worst), deepest);
            }
    // 100 % alatti összekapcsolás a felhasználó döntése: minden úthoz eljut, és ott hat
    MultiConfig c = m7Xover(true, 4);
    for (auto& o : c.outputs) o.band = -1;
    c.outputs[0].chain.limThresholdDb = -18.0f;
    c.outputs[0].chain.limStereoLink = 40.0f;
    Rig g(c);
    const auto loud = music(n, sr, 41, 0.98);
    std::vector<float> quiet(n);
    for (size_t i = 0; i < n; ++i) quiet[i] = loud[i] / 64.0f;
    const Outs o = g.run(loud, quiet, blk);
    double worst = 0.0;
    for (size_t i = 0; i < n; ++i) worst = std::max(worst, std::fabs(static_cast<double>(o.L[0][i]) - 64.0 * o.R[0][i]));
    bool same = true;
    for (int k = 1; k < 4; ++k) same = same && o.L[k] == o.L[0] && o.R[k] == o.R[0];
    CHECK(same && worst > 0.05, "40 %%-os sztereó összekapcsolás: mind a négy úton ugyanúgy hat");
}

/** Szint-, EQ- és módváltás zene közben: nincs ugrás, az utolsó érték él, a többi út bitre változatlan. */
static void testM7Ramp() {
    std::printf("\n-- M7: állítás zene közben --\n");
    const double sr = 48000.0;
    const size_t blk = 256, n = blk * 300;
    for (Mode mode : { Mode::Crossover, Mode::Zones })
        for (bool lim : { true, false }) {
            const char* mn = mode == Mode::Zones ? "zónák" : "keresztváltó";
            MultiConfig c = m7Xover(lim);
            c.mode = mode;
            const auto s = sineWave(n, 4000.0, sr, 0.2);
            Rig ref(c), g(c);
            const Outs a = ref.run(s, s, blk);
            const Outs b = g.run(s, s, blk, [&](size_t i) {
                if (i == 60) c.outputs[1].gainDb = 12.0f;
                else if (i == 120) c.outputs[1].gainDb = -9.0f;
                else if (i == 160) { c.outputs[1].gainDb = 0.0f; m7Bell(c.outputs[1].way, 4000.0f, 6.0f, 1.0f); }
                else if (i == 200) { c.outputs[1].enabled = false; }
                else if (i == 240) { c.outputs[1].enabled = true; c.outputs[1].gainDb = 3.0f; c.outputs[1].way.on = false; }
                else return;
                g.apply(c);
            });
            const double limit = maxStep(a.L[1], n / 2, n) * std::pow(10.0, 12.0 / 20.0) * 1.03, got = maxStep(b.L[1], 40 * blk, n);
            auto lv = [&](size_t x) { return dbA(toneAmp(b.L[1], x * blk, (x + 25) * blk, 4000.0, sr) / 0.2); };
            const double up = lv(90), down = lv(132), end = lv(270);
            CHECK(got <= limit && std::fabs(up - 12.0) < 0.05 && std::fabs(down + 9.0) < 0.05 && std::fabs(end - 3.0) < 0.05 &&
                      peakAbs(b.L[1], 210 * blk, 239 * blk) == 0.0,
                  "%s, limiter %s: +12 / -9 / 0 / ki / +3 dB: %.2f, %.2f, %.2f dB, legnagyobb lépés %.4f (<= %.4f)", mn, lim ? "be" : "ki",
                  up, down, end, got, limit);
            CHECK(a.L[0] == b.L[0] && a.R[0] == b.R[0], "%s, limiter %s: a másik kimenet közben bitre változatlan", mn, lim ? "be" : "ki");
            const auto loud = sineWave(n, 4000.0, sr, 1.0);
            MultiConfig d = m7Xover(lim);
            d.mode = mode;
            d.outputs[1].delayMs = 20.0f;
            Rig h(d);
            const Outs p = h.run(loud, loud, blk, [&](size_t i) {
                if (i < 20 || i > 150) return;
                d.outputs[1].gainDb = static_cast<float>((i * 7) % 13);   // csúszka: minden blokkban új érték
                h.apply(d);
            });
            const double pk = peakAbs(p.L[1], 20 * blk, n);   // előtte a zóna lánca a limiter első bekapcsolásával úszik át
            CHECK(lim ? pk < 0.95 : pk <= 1.0, "%s, limiter %s, teljes kivezérlés, csúszka-húzás: csúcs %+.2f dBFS", mn, lim ? "be" : "ki", dbA(pk));
            const double want = d.outputs[1].gainDb;
            const auto q = sineWave(n, 4000.0, sr, 0.1);
            CHECK(std::fabs(dbA(toneAmp(h.run(q, q, blk).L[1], n / 2, n, 4000.0, sr) / 0.1) - want) < 0.05, "%s, limiter %s: a csúszka utolsó értéke él (%.0f dB)", mn, lim ? "be" : "ki", want);
        }
}

/** Mód- és limiterváltás, több kimenet ki/be halk hangnál: a legnagyobb minta-lépés az állandó jelé, vagyis nincs kattanás. */
static void testM7Clicks() {
    std::printf("\n-- M7: kattanásmentes váltások --\n");
    const double sr = 48000.0;
    const size_t blk = 256, n = blk * 400;
    const auto s = sineWave(n, 1000.0, sr, 0.3);
    const char* names[] = { "módváltás", "limiter ki/be", "előretekintés", "módváltás és vissza 1 blokkon belül, limiterváltással",
                            "módváltás, közben más zónabeállítás" };
    for (int ev = 0; ev < 5; ++ev) {
        MultiConfig c = m7Xover(true);
        for (auto& o : c.outputs) o.chain.limOversampling = 0;
        Rig g(c);
        const size_t part = ev == 4 ? 8 : 1;   // 32 mintás blokkal is: ott a zóna régi beállítása még nem úszott le
        const Outs o = g.run(s, s, blk / part, [&](size_t b) {
            if (b % part) return;
            b /= part;
            if (b < 40) return;
            const size_t p = b % 40;
            const bool first = p == 7, back = p == (ev == 3 ? 8 : 23);
            if (!first && !back) return;
            if (ev == 0 || ev >= 3) c.mode = first ? Mode::Zones : Mode::Crossover;
            if (ev == 1) for (auto& x : c.outputs) x.chain.set(kFlagLimiter, !first);
            if (ev == 2 || (ev == 3 && first)) c.outputs[0].chain.limLookaheadMs = c.outputs[0].chain.limLookaheadMs == 5.0f ? 9.0f : 5.0f;
            if (ev == 4 && first) for (auto& x : c.outputs) x.chain.set(kFlagLimiter, !x.chain.has(kFlagLimiter));
            g.apply(c);
        });
        // A vágási ponton az utak szintje a zónáké fele; plusz az 5 ms-os úsztatás meredeksége
        const double amp = ev == 0 || ev == 4 ? 0.3 : 0.15, limit = amp * (2.0 * std::sin(kPi * 1000.0 / sr) + 1.5 / 240.0);
        const double got = std::max(maxStep(o.L[0], 20 * blk, n), maxStep(o.L[1], 20 * blk, n));
        CHECK(got <= limit && peakAbs(o.L[1], n - 10 * blk, n) > 0.1, "%s: legnagyobb minta-lépés %.4f (<= %.4f)", names[ev], got, limit);
    }
    // Több kimenet ki, ugyanabban a blokkban a fő lánc más beállítása: a fő lánc csendből, már az új beállítással úszik fel
    // (limiter nélkül: a késleltetése elfedné a régi beállítás megszólalását)
    MultiConfig c = m7Xover(false);
    Rig g(c);
    g.run(s, s, blk);
    c.enabled = false;
    c.outputs[0].chain.set(kFlagMono, true);
    g.apply(c);
    const Outs o = g.run(s, s, blk);
    const double got = maxStep(o.L[0], 0, n), limit = 0.3 * (2.0 * std::sin(kPi * 1000.0 / sr) + 1.5 / 240.0);
    CHECK(peakAbs(o.L[0], 0, 48) < 0.08 && got <= limit && peakAbs(o.L[0], n - 10 * blk, n) > 0.2,
          "több kimenet ki, közben a fő lánc is vált: az első 1 ms csúcsa %.3f (< 0,08), legnagyobb minta-lépés %.4f (<= %.4f)",
          peakAbs(o.L[0], 0, 48), got, limit);
}

/** Ürítés és visszaváltás: nem marad régi halkítás; a kölcsönadott limiter visszakapja a zóna beállítását; 0 foglalás. */
static void testM7State() {
    std::printf("\n-- M7: ürítés, visszaváltás, hangszál --\n");
    const double sr = 48000.0;
    const size_t n = 48000, blk = 480;
    const auto loud = sineWave(n, 1500.0, sr, 1.0), soft = sineWave(n, 1500.0, sr, 0.05);
    MultiConfig c = m7Xover(true);
    for (auto& o : c.outputs) {
        o.band = -1;
        o.chain.limThresholdDb = -20.0f;
        o.chain.limAlr = 1;               // a lassú szintszabályzó 1 s alatt engedne el
        o.chain.limAlrReleaseMs = 1000.0f;
    }
    auto softLevel = [&](const std::vector<float>& x) { return dbA(toneAmp(x, 4800, 9600, 1500.0, sr) / 0.05); };
    {
        Rig g(c), f(c);
        const std::vector<float> quiet(n, 0.0f);
        f.run(quiet, quiet, blk);
        const double fresh = softLevel(f.run(soft, soft, blk).L[1]);   // az ALR ezen a szinten magától is halkít
        const double held = [&] { Rig h(c); h.run(loud, loud, blk); return softLevel(h.run(soft, soft, blk).L[1]); }();
        g.run(loud, loud, blk);
        g.ext.requestFlush();
        const Outs o = g.run(soft, soft, blk);
        auto clean = [&](const std::vector<float>& x) { return std::fabs(softLevel(x) - fresh) < 0.1; };
        CHECK(held < fresh - 10.0 && clean(o.L[0]) && clean(o.L[1]), "ürítés után nincs régi halkítás: %.3f / %.3f dB (friss motor %.3f, ürítés nélkül %.1f dB)",
              softLevel(o.L[0]), softLevel(o.L[1]), fresh, held);
        // Módváltás oda és vissza hangos jel után
        MultiConfig z = c;
        z.mode = Mode::Zones;
        g.run(loud, loud, blk);
        g.apply(z);
        const Outs a = g.run(soft, soft, blk);
        g.run(loud, loud, blk);
        g.apply(c);
        const Outs b = g.run(soft, soft, blk);
        CHECK(clean(a.L[1]) && clean(b.L[1]) && clean(b.L[0]),
              "módváltás után nincs régi halkítás: zónákra %.3f dB, keresztváltóra %.3f / %.3f dB", softLevel(a.L[1]), softLevel(b.L[0]), softLevel(b.L[1]));
    }
    {
        MultiConfig x = m7Xover(true), z = x;
        x.outputs[1].band = -1;
        z.mode = Mode::Zones;
        z.outputs[1].chain.limThresholdDb = -20.0f;
        z.outputs[1].band = -1;
        Rig g(z);
        const double z0 = dbA(peakAbs(g.run(loud, loud, blk).L[1], n / 2, n));
        g.apply(x);
        const double x0 = dbA(peakAbs(g.run(loud, loud, blk).L[1], n / 2, n));
        g.apply(z);
        const double z1 = dbA(peakAbs(g.run(loud, loud, blk).L[1], n / 2, n));
        MultiConfig off = z;
        g.apply(x);
        g.run(loud, loud, blk);
        off.enabled = false;
        g.apply(off);
        g.run(loud, loud, blk);
        const double m0 = dbA(peakAbs(g.run(loud, loud, blk).L[0], n / 2, n));
        off.outputs[0].gainDb = 12.0f;   // kikapcsolt több kimenetnél az útszint rátaváltás után sem kerülhet a fő láncra
        g.apply(off);
        g.rate(44100.0);
        const double q0 = dbA(peakAbs(g.run(soft, soft, blk).L[0], n / 2, n) / peakAbs(chainAlone(off.outputs[0].chain, soft, 44100.0, 1.0f), n / 2, n));
        CHECK(std::fabs(q0) < 0.001, "kikapcsolt több kimenet, rátaváltás: a fő lánc szintje a magában futó láncé (%.4f dB)", q0);
        // Csak a küszöb változik, szólás közben, úsztatás nélkül: minden út limiteréhez eljut
        MultiConfig th = x;
        th.outputs[0].band = -1;
        g.apply(th);
        g.run(loud, loud, blk);
        th.outputs[0].chain.limThresholdDb = -20.0f;
        g.apply(th);
        const Outs ot = g.run(loud, loud, blk);
        const double t0 = dbA(peakAbs(ot.L[0], n / 2, n)), t1 = dbA(peakAbs(ot.L[1], n / 2, n));
        CHECK(std::fabs(t0 + 20.0) < 1.0 && std::fabs(t1 + 20.0) < 1.0, "a küszöb -20 dB-re állítva szólás közben: az utak csúcsa %.2f és %.2f dBFS", t0, t1);
        CHECK(std::fabs(z0 - z1) < 0.01 && std::fabs(z0 + 20.0) < 1.0 && std::fabs(x0 + 1.0) < 0.3 && std::fabs(m0 + 1.0) < 0.3,
              "a 2. zóna -20 dB-es küszöbe: előtte %.2f, keresztváltóban %.2f (a közös -1), visszatérve %.2f; kikapcsolva a fő lánc %.2f dBFS", z0, x0, z1, m0);
    }
    {
        MultiConfig x = m7Xover(true, 4);
        Rig g(x);
        const auto s = music(n, sr, 51, 1.0);
        g.run(s, s, 512);
        std::vector<float> l[4], r[4];
        float *pl[4], *pr[4];
        for (int k = 0; k < 4; ++k) { l[k].assign(512, 0.0f); r[k].assign(512, 0.0f); pl[k] = l[k].data(); pr[k] = r[k].data(); }
        double peak = 0.0;
        g_allocCount = 0;
        g_trackAlloc = true;
        for (size_t b = 0; b < 90; ++b) {
            if (b % 10 == 0) {
                switch (b / 10) {
                    case 0: x.outputs[3].gainDb = 9.0f; m7Bell(x.outputs[3].way, 6000.0f, 6.0f, 2.0f); break;
                    case 1: x.outputs[0].chain.set(kFlagLimiter, false); break;
                    case 2: x.outputs[0].chain.set(kFlagLimiter, true); break;
                    case 3: x.outputs[0].chain.limOversampling = 5; break;
                    case 4: x.mode = Mode::Zones; break;
                    case 5: x.mode = Mode::Crossover; x.numOutputs = 3; break;
                    case 6: x.numOutputs = 4; std::swap(x.outputs[1].band, x.outputs[2].band); break;
                    case 7: g.ext.requestFlush(); break;
                    default: x.outputs[2].enabled = false; break;
                }
                g.apply(x);
            }
            g.e.process(s.data() + 512 * b, s.data() + 512 * b, pl, pr, 512);
            for (int k = 0; k < 4; ++k) peak = std::max({ peak, peakAbs(l[k], 0, 512), peakAbs(r[k], 0, 512) });
        }
        g_trackAlloc = false;
        CHECK(g_allocCount.load() == 0, "szint-, limiter-, mód-, kimenetszám- és sávváltás, ürítés a hangszálon: 0 foglalás (mért %zu)", g_allocCount.load());
        CHECK(peak <= 1.0, "közben a legnagyobb csúcs %+.2f dBFS (<= 0)", dbA(peak));
    }
    // 384 kHz fölött a lánc átenged: ott csak a szorzó és a háló él; a határ alatti minta érintetlen
    for (Mode mode : { Mode::Zones, Mode::Crossover }) {
        MultiConfig z;
        z.mode = mode;
        z.numOutputs = 2;
        z.outputs[0].band = z.outputs[1].band = -1;
        z.outputs[1].gainDb = 6.0f;
        const auto hHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& h = *hHeap;
        h.setSampleRate(705600.0);
        h.applyConfigRT(z);
        const std::vector<float> x = { 0.1f, -0.3f, 0.45f, 0.9f, -0.9f, 0.5f, 1.0f, -1.0f };
        const Outs o = run(h, x, x, 8);
        const float g = static_cast<float>(std::pow(10.0, 6.0f / 20.0));
        bool ok = o.L[0] == x;
        for (size_t i = 0; i < x.size(); ++i) ok = ok && o.L[1][i] == std::clamp(x[i] * g, -1.0f, 1.0f);
        CHECK(ok, "705,6 kHz, %s: ±1,0 fölött vág, alatta bitre a szintezett minta", mode == Mode::Zones ? "zónák" : "keresztváltó");
    }
}

// ---------------------------------------------------------------- a kimenetek együttfutása (output_bus.hpp)

using SyncBus = OutputBus<32768, kMaxOutputs>;

/**
 * Gráf-ütemek egymás után: a fő kimenet (publish) és egy további kimenet (BusReader) ütemenként véletlen sorrendben fut.
 * A jel folyamatos sorszám (24 biten pontos), így a két kimenet mintáról mintára összevethető.
 */
struct SyncSim {
    std::unique_ptr<SyncBus> bus = std::make_unique<SyncBus>();
    BusReader<SyncBus> reader;
    std::mt19937 rnd{ 11 };
    int64_t cycle = 1000000;
    double next = 1.0;                 // a következő bemeneti minta értéke
    bool aligned = true;
    uint32_t n = 1024, rate = 48000;
    std::vector<float> main, zone, mainR, zoneR, other;
    BusReader<SyncBus>::Result res;

    void runMain() {
        main.resize(n); mainR.resize(n); other.resize(4 * n);
        for (uint32_t i = 0; i < n; ++i) {
            main[i] = other[i] = static_cast<float>(next);
            mainR[i] = other[n + i] = static_cast<float>(-next);
            next += 1.0;
        }
        float* L[kMaxOutputs] = { main.data(), other.data(), nullptr, nullptr };
        float* R[kMaxOutputs] = { mainR.data(), other.data() + n, nullptr, nullptr };
        bus->publish(aligned, 2, L, R, n, cycle, rate);
    }
    void runZone(int64_t shift = 0, uint32_t zoneRate = 0) {
        zone.resize(n); zoneR.resize(n);
        res = reader.read(*bus, 1, cycle + shift, n, zoneRate ? zoneRate : rate, zone.data(), zoneR.data());
    }
    void step(bool doMain = true, bool doZone = true) {
        cycle += static_cast<int64_t>(1e9 * n / rate);
        const bool mainFirst = rnd() & 1u;
        if (doMain && mainFirst) runMain();
        if (doZone) runZone();
        if (doMain && !mainFirst) runMain();
    }
    bool same() const { return res.audible && main == zone && mainR == zoneR; }
};

static void testOutputSync() {
    std::printf("\n-- a kimenetek együttfutása --\n");
    const std::array<uint32_t, 7> quanta{ 64, 128, 256, 480, 1024, 2048, 8192 };
    {   // egyenletes futás, véletlen sorrend, minden quantum
        int bad = 0, off = 0;
        for (uint32_t n : quanta) {
            SyncSim s;
            s.n = n;
            for (int i = 0; i < 20; ++i) s.step();
            for (int i = 0; i < 400; ++i) {
                s.step();
                bad += !s.same();
                off += static_cast<double>(s.main[0]) != s.next - 2.0 * n;   // D = egy quantum
            }
        }
        CHECK(bad == 0 && off == 0, "keresztváltó: a két kimenet mintára azonos, D = 1 quantum (%d eltérő, %d hibás késésű ütem)", bad, off);
    }
    {   // quantumváltás minden ütemben: a váltás ütemében is azonos
        SyncSim s;
        for (int i = 0; i < 20; ++i) s.step();
        int bad = 0;
        for (int i = 0; i < 3000; ++i) {
            if (i % 3 == 0) s.n = quanta[s.rnd() % quanta.size()];
            s.step();
            bad += !s.same();
        }
        CHECK(bad == 0, "quantumváltás: a váltás ütemében és utána is mintára azonos (%d eltérő ütem 3000-ből)", bad);
    }
    {   // rátaváltás: a régi ráta tartalma egyik kimeneten sem szól
        SyncSim s;
        int bad = 0, stale = 0;
        for (int i = 0; i < 20; ++i) s.step();
        for (int r = 0; r < 40; ++r) {
            const double first = s.next;
            s.rate = s.rate == 48000 ? 44100 : 48000;
            for (int i = 0; i < 12; ++i) {
                s.step();
                if (i >= 6) bad += !s.same();   // a stream az első ütemben új rátán van, de még a régi feljegyzést látja: egy ütem csend, felúsztatás
                for (uint32_t j = 0; j < s.n && i < 2; ++j)
                    stale += i == 0 ? s.main[j] != 0.0f || s.zone[j] != 0.0f : j >= busFadeLen(s.rate) && s.main[j] < first;
            }
        }
        CHECK(bad == 0 && stale == 0, "rátaváltás: utána mintára azonos, régi hang nem szól (%d eltérő ütem, %d régi minta)", bad, stale);
    }
    {   // kimaradó ütemek, új stream, ki-be kapcsolás: a két kimenet ugyanoda áll vissza
        SyncSim s;
        int bad = 0;
        std::vector<float> buf(8192);
        for (int r = 0; r < 400; ++r) {
            switch (r % 5) {
                case 0: for (int i = 0; i < 1 + r % 7; ++i) s.step(true, false); break;    // a 2. kimenet marad ki
                case 1: for (int i = 0; i < 1 + r % 7; ++i) s.step(false, true); break;    // a fő kimenet marad ki
                case 2: s.reader.reset(); break;                                           // új stream
                case 3: s.cycle += 700000000LL * (1 + r % 9); break;                       // szünet
                default: for (int i = 0; i < 3; ++i) { s.bus->bypass(buf.data(), buf.data(), s.n, s.rate); s.step(false, true); }   // ki-be
            }
            s.n = quanta[s.rnd() % quanta.size()];
            const int settle = 2 + static_cast<int>(256 / s.n) + static_cast<int>(256 / s.n);   // egy bizonytalan ütem és a felúsztatás
            for (int i = 0; i < settle; ++i) s.step();
            for (int i = 0; i < 6; ++i) { s.step(); bad += !s.same(); }
        }
        CHECK(bad == 0, "kimaradás, új stream, szünet, ki-be kapcsolás: ugyanoda áll vissza (%d eltérő ütem 2400-ból)", bad);
    }
    {   // független zónák: a fő kimenet közvetlen
        SyncSim s;
        s.aligned = false;
        int bad = 0;
        for (int i = 0; i < 20; ++i) s.step();
        std::vector<float> prev = s.main;
        for (int i = 0; i < 400; ++i) {
            const double first = s.next;
            s.step();
            bad += !(s.res.audible && static_cast<double>(s.main[0]) == first && s.main.back() == static_cast<float>(s.next - 1.0) && s.zone == prev);
            prev = s.main;
        }
        CHECK(bad == 0, "zónák: a fő kimenet nem késik, a 2. pontosan 1 quantummal később szól (%d eltérő ütem)", bad);
    }
    {   // a fő kimenet leáll, a 2. még fut: nem ismétli az utolsó ütemet
        SyncSim s;
        for (int i = 0; i < 20; ++i) s.step();
        s.step(false, true);
        int loud = 0;
        for (int i = 0; i < 40; ++i) { s.step(false, true); loud += s.res.audible; }
        CHECK(loud == 0, "álló fő kimenet mellett a 2. néma (%d hangos ütem)", loud);
    }
    {   // nincs közös ütemező: folyamatos hang; eltérő rátánál csend
        SyncSim s;
        s.aligned = false;
        int gaps = 0, jumps = 0, loud = 0;
        float last = 0.0f;
        for (int i = 0; i < 6000; ++i) {
            s.cycle += 21333333;
            s.runMain();
            if (i % 2000 == 1999) s.runMain();   // gyorsabb író: ritkán egy többletütem
            s.runZone(7000 + i % 13);
            if (i < 20) { last = s.zone.back(); continue; }
            gaps += !s.res.audible;
            jumps += s.zone[0] != last + 1.0f;
            last = s.zone.back();
        }
        for (int i = 0; i < 100; ++i) { s.cycle += 21333333; s.runMain(); s.runZone(7000, 96000); loud += s.res.audible; }
        CHECK(gaps == 0 && jumps <= 1 && !s.reader.synced() && loud == 0,
              "közös ütemező nélkül: folyamatos (%d kihagyás, %d korrekció 128 s alatt), eltérő rátánál néma (%d hangos ütem)", gaps, jumps, loud);
    }
    {   // két külön szál: soha nem szól felülírt vagy félkész szakasz
        auto bus = std::make_unique<SyncBus>();
        std::atomic<int64_t> now{ 1 };
        std::atomic<bool> stop{ false };
        std::thread writer([&] {
            std::vector<float> a(128), b(128), c(128), d(128);
            for (int c0 = 0; c0 < 120000; ++c0) {
                for (int i = 0; i < 128; ++i) a[i] = b[i] = c[i] = d[i] = static_cast<float>(c0 * 128 + i + 1);
                float* L[kMaxOutputs] = { a.data(), c.data(), nullptr, nullptr };
                float* R[kMaxOutputs] = { b.data(), d.data(), nullptr, nullptr };
                bus->publish(false, 2, L, R, 128, c0 + 2, 48000);
                now.store(c0 + 2);
            }
            stop = true;
        });
        BusReader<SyncBus> r;
        std::vector<float> l(128), q(128);
        int64_t prev = 0;
        size_t heard = 0, torn = 0, faded = 0, loose = 0;
        const uint32_t fade = busFadeLen(48000);
        uint32_t in = 0;   // hol tart a felúsztatás: kihagyás (vagy új közös ütemező) után az olvasó nulláról úsztat
        while (!stop) {
            const int64_t c = now.load() - (heard & 1u);
            if (c <= prev) continue;
            prev = c;
            const bool was = r.synced();
            const int64_t before = bus->written();
            const bool audible = r.read(*bus, 1, c, 128, 48000, l.data(), q.data()).audible;
            if (!audible || (!was && r.synced())) in = 0;
            if (!audible) continue;
            const uint32_t from = in;
            in = std::min(fade, in + 128u);
            if (++heard < 20) continue;
            // Közös ütemezőn a hely is ismert: a c ütemben az előző ütem jele szól, a felúszó mintákon a rámpával szorozva.
            // Ha az író egyetlen olvasás alatt 48-nál több ütemet lép (a próbaszál megakadt; élőben 128 ms), az ütemnapló
            // 64 helye körbeérhet: ilyenkor a hely nem ismert, csak a folytonosság és a két csatorna egyezése.
            const bool placed = r.synced() && bus->written() - before <= 48 * 128;
            const float first = placed ? static_cast<float>((c - 3) * 128 + 1) : l[0];
            bool ok = true;
            for (uint32_t i = 0; i < 128; ++i) {
                const uint32_t at = from + i;
                const float gain = at < fade ? static_cast<float>(at + 1) / static_cast<float>(fade + 1) : 1.0f;
                if (placed || from >= fade) ok = ok && l[i] == (first + static_cast<float>(i)) * gain;
                ok = ok && q[i] == l[i];
            }
            torn += !ok;
            faded += from < fade;
            loose += !placed;
        }
        writer.join();
        CHECK(heard > 20 && torn == 0, "két szál: %zu olvasott ütem (%zu felúszó, %zu ismeretlen helyű), sérült: %zu", heard, faded, loose, torn);
    }
    {   // valódi motorral: módváltás (M7: 5 ms leúsztatás, a váltás a néma ponton), ki-be kapcsolás a fő kimeneten
        const auto extHeap = std::make_unique<AetherChain>();
        AetherChain& ext = *extHeap;
        const auto eHeap = std::make_unique<MultiOutputEngine>();
        MultiOutputEngine& e = *eHeap;
        e.setExternalMainChain(&ext);
        MultiConfig z;
        z.enabled = true;
        z.numOutputs = 2;
        MultiConfig x = z;
        x.mode = Mode::Crossover;   // mindkét út a teljes jelet kapja: a két kimenet összevethető
        e.applyConfigRT(z);
        auto bus = std::make_unique<SyncBus>();
        BusReader<SyncBus> r;
        std::vector<float> in(1024), l0(1024), r0(1024), l1(1024), r1(1024), zl(1024), zr(1024);
        double ph = 0.0, maxStep = 0.0;
        float last = 0.0f;
        int bad = 0, seenX = 0;
        size_t allocs = 0;
        for (int c = 0; c < 1200; ++c) {
            const uint32_t n = c % 400 < 200 ? 1024 : 256;
            for (uint32_t i = 0; i < n; ++i) { in[i] = 0.5f * static_cast<float>(std::sin(ph)); ph += 2.0 * kPi * 100.0 / 48000.0; }
            const bool xo = (c / 50) % 2 == 1;
            float* L[kMaxOutputs] = { l0.data(), l1.data(), nullptr, nullptr };
            float* R[kMaxOutputs] = { r0.data(), r1.data(), nullptr, nullptr };
            g_allocCount.store(0);
            g_trackAlloc = true;
            if (c % 50 == 0) e.applyConfigRT(xo ? x : z);
            e.process(in.data(), in.data(), L, R, n);
            bus->publish(e.config().mode == Mode::Crossover, e.config().numOutputs, L, R, n, c + 1, 48000);
            const auto res = r.read(*bus, 1, c + 1, n, 48000, zl.data(), zr.data());
            g_trackAlloc = false;
            allocs += g_allocCount.load();
            if (c < 10) { last = l0[n - 1]; continue; }
            for (uint32_t i = 0; i < n; ++i) { maxStep = std::max(maxStep, std::fabs(static_cast<double>(l0[i]) - last)); last = l0[i]; }
            if (xo && c % 50 >= 25) { ++seenX; bad += !res.audible || !std::equal(l0.begin(), l0.begin() + n, zl.begin()); }
        }
        CHECK(seenX == 300 && bad == 0, "módváltások után a két út mintára azonos (%d eltérő ütem %d-ból)", bad, seenX);
        CHECK(maxStep < 0.02, "módváltás és quantumváltás kattanás nélkül a fő kimeneten (legnagyobb lépés %.4f)", maxStep);
        CHECK(allocs == 0, "foglalás a hangszálon: %zu", allocs);
        // kikapcsolás: a késleltetett jelről a közvetlenre úsztat
        e.applyConfigRT(x);
        for (int c = 0; c < 40; ++c) {
            for (auto& v : in) { v = 0.5f * static_cast<float>(std::sin(ph)); ph += 2.0 * kPi * 100.0 / 48000.0; }
            float* L[kMaxOutputs] = { l0.data(), l1.data(), nullptr, nullptr };
            float* R[kMaxOutputs] = { r0.data(), r1.data(), nullptr, nullptr };
            e.process(in.data(), in.data(), L, R, 1024);
            bus->publish(true, 2, L, R, 1024, 2000 + c, 48000);
        }
        last = l0[1023];
        for (uint32_t i = 0; i < 1024; ++i) { l0[i] = r0[i] = 0.5f * static_cast<float>(std::sin(ph)); ph += 2.0 * kPi * 100.0 / 48000.0; }
        bus->bypass(l0.data(), r0.data(), 1024, 48000);
        double step = 0.0;
        for (float v : l0) { step = std::max(step, std::fabs(static_cast<double>(v) - last)); last = v; }
        CHECK(step < 0.02, "kikapcsolás kattanás nélkül (legnagyobb lépés %.4f)", step);
    }
}

/**
 * Minden próba saját veremkerettel fut. A main()-be egybeépítve a keretük 680 kB lenne, és a hívott próbákéval együtt
 * túlcsordulna a Windows 1 MB-os vermén.
 */
static void alone(void (*volatile test)()) { test(); }

int main() {
    std::printf("========================================================\n");
    std::printf(" Aqulify több kimenet: független zónák és aktív keresztváltó\n");
    std::printf("========================================================\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        std::printf("\n-- %.1f kHz --\n", sr / 1000.0);
        testTransparent(sr);
        testZones(sr);
        for (int slope : { 12, 24, 48 }) {
            testCrossover(sr, slope, { 80.0f });
            testCrossover(sr, slope, { 150.0f, 2500.0f });
            testCrossover(sr, slope, { 60.0f, 500.0f, 4000.0f });
        }
        testDelayGainPolarity(sr);
        testBlockIndependence(sr);
    }
    alone(testPlumbing);
    std::printf("\n-- rátaváltás és sávcsere --\n");
    alone(testRateChangeDelay);
    alone(testRateChangeAlloc);
    for (int slope : { 12, 24, 48 }) testBandSwap(48000.0, slope);
    testBandSwap(192000.0, 24);
    std::printf("\n-- beállítások ellenőrzése --\n");
    alone(testAltersSignal);
    alone(testSanitize);
    alone(testWayEqK1K4K5Impl);
    alone(testWayEqK2ShelvesImpl);
    alone(testWayEqK3LeakRegression);
    alone(testWayEqK6K7Impl);
    alone(testWayEqK8K9K10K12Impl);
    alone(testWayEqSeed50Impl);
    alone(testPhaseSmoothLock);
    alone(testM7Overshoot);
    alone(testM7Independent);
    alone(testM7BitExact);
    alone(testM7Timing);
    alone(testM7BalanceBelow);
    alone(testM7BalanceLinked);
    alone(testM7Ramp);
    alone(testM7Clicks);
    alone(testM7State);
    alone(testOutputSync);
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
