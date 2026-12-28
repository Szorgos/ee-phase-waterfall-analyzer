/**
 * @file test_change_view.cpp
 * @brief A Spektrogram „Mit változtat?” képének számai: igazítás, különbség, hangerő-eltolás, elfedés (change_view.hpp).
 *
 *   test_change_view            ellenőrzések
 *   test_change_view --bench    CPU-terhelés a szál CPU-idejével (Linux, macOS)
 */
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <memory>
#include <new>
#include <random>
#include <thread>
#include <vector>

#include "aether_chain.hpp"
#include "change_view.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::change;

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

using Vec = std::vector<float>;   // interleaved
static constexpr double kPi = 3.14159265358979323846;

/** Ismert görbéjű csúcsszűrő (RBJ). */
struct Peak {
    double b0, b1, b2, a1, a2, sr, z[2][2] = {};
    Peak(double hz, double gain, double q, double rate) : sr(rate) {
        const double A = std::pow(10.0, gain / 40.0), w = 2.0 * kPi * hz / rate, al = std::sin(w) / (2.0 * q), a0 = 1.0 + al / A;
        b0 = (1.0 + al * A) / a0;
        a1 = b1 = -2.0 * std::cos(w) / a0;
        b2 = (1.0 - al * A) / a0;
        a2 = (1.0 - al / A) / a0;
    }
    void run(Vec& x) {
        for (size_t i = 0; i < x.size(); ++i) {
            auto& s = z[i & 1];
            const double v = x[i], y = b0 * v + s[0];
            s[0] = b1 * v - a1 * y + s[1];
            s[1] = b2 * v - a2 * y;
            x[i] = static_cast<float>(y);
        }
    }
    double db(double hz) const {
        const std::complex<double> e = std::polar(1.0, -2.0 * kPi * hz / sr), e2 = e * e;
        return 20.0 * std::log10(std::abs((b0 + b1 * e + b2 * e2) / (1.0 + a1 * e + a2 * e2)));
    }
};

/** Rózsaszín zaj, a két oldalon részben közös. */
static Vec pink(double sr, double sec, float level = 0.05f) {
    std::mt19937 rng(7);
    std::normal_distribution<float> g(0.0f, level);
    Vec v(static_cast<size_t>(sr * sec) * 2);
    double s[3][3] = {};
    const auto next = [&](double(&z)[3]) {
        const double w = g(rng);
        z[0] = 0.99765 * z[0] + w * 0.0990460;
        z[1] = 0.963 * z[1] + w * 0.2965164;
        z[2] = 0.57 * z[2] + w * 1.0526913;
        return 0.5 * (z[0] + z[1] + z[2] + w * 0.1848);
    };
    for (size_t i = 0; i < v.size(); i += 2) {
        const double c = next(s[0]);
        v[i] = static_cast<float>(c + 0.5 * next(s[1]));
        v[i + 1] = static_cast<float>(c + 0.5 * next(s[2]));
    }
    return v;
}

struct Result {
    std::vector<ChangeFrame> frames;   // csak a beállt képek
    size_t unsettled = 0;
    double hz(size_t b) const { static const SpectrumAnalyzer a(4096, kBands); return a.bandCenterHz(b); }
    double meanWeight(const std::function<bool(double)>& where) const {
        double s = 0.0;
        size_t n = 0;
        for (const auto& f : frames)
            for (size_t b = 0; b < kBands; ++b)
                if (const double h = hz(b); h > 25.0 && h < 16000.0 && where(h) && !std::isnan(f.db[b])) s += f.weight[b], ++n;
        return n ? s / static_cast<double>(n) : -1.0;
    }
    float maxWeight() const {
        float m = 0.0f;
        for (const auto& f : frames) for (float w : f.weight) m = std::max(m, w);
        return m;
    }
    float maxAbsDb() const {
        float m = 0.0f;
        for (const auto& f : frames) for (float d : f.db) if (!std::isnan(d)) m = std::max(m, std::fabs(d));
        return m;
    }
    double gain() const { double s = 0.0; for (const auto& f : frames) s += f.gainDb; return s / static_cast<double>(frames.size()); }
    /** Az ismert görbétől való eltérés: a sávonkénti időmedián legrosszabbja, és a cellák 90 %-a ez alatt. */
    std::pair<double, double> error(const std::function<double(double)>& want) const {
        double worst = 0.0;
        std::vector<double> all;
        for (size_t b = 0; b < kBands; ++b) {
            if (hz(b) < 30.0 || hz(b) > 16000.0) continue;
            std::vector<double> e;
            for (const auto& f : frames) if (!std::isnan(f.db[b])) e.push_back(f.db[b] + f.gainDb - want(hz(b)));
            if (e.size() < frames.size() / 2) continue;
            for (double x : e) all.push_back(std::fabs(x));
            std::nth_element(e.begin(), e.begin() + static_cast<std::ptrdiff_t>(e.size() / 2), e.end());
            worst = std::max(worst, std::fabs(e[e.size() / 2]));
        }
        if (all.empty()) return { 99.0, 99.0 };
        std::sort(all.begin(), all.end());
        return { worst, all[all.size() * 9 / 10] };
    }
};

/** A két jel a valódi úton: valós idejű oldal, igazítás, elemzés 30/mp-cel. `latency` a „után” késése. */
static Result run(const Vec& before, const Vec& after, double sr, size_t latency = 0) {
    auto tap = std::make_unique<ChangeTap>();
    auto an = std::make_unique<ChangeAnalyzer>();
    ChangeAligner al;
    al.start(*tap);
    tap->enable(true);
    Result r;
    constexpr size_t kBlock = 480;
    std::vector<float> bl(kBlock), br(kBlock), alL(kBlock), alR(kBlock);
    const size_t every = static_cast<size_t>(sr / 30.0);
    size_t since = 0;
    for (size_t at = 0; (at + kBlock) * 2 <= before.size(); at += kBlock) {
        for (size_t i = 0; i < kBlock; ++i) {
            bl[i] = before[2 * (at + i)];
            br[i] = before[2 * (at + i) + 1];
            const bool has = at + i >= latency;
            alL[i] = has ? after[2 * (at + i - latency)] : 0.0f;
            alR[i] = has ? after[2 * (at + i - latency) + 1] : 0.0f;
        }
        if (tap->beginRT(bl.data(), br.data(), kBlock))
            tap->endRT(alL.data(), alR.data(), kBlock, latency, static_cast<uint32_t>(sr), false);
        al.pump(*tap, [&](const float* b, const float* a, size_t n, uint32_t rate, bool ok) { an->push(b, a, n, rate, ok); });
        if ((since += kBlock) >= every) {
            since -= every;
            ChangeFrame f;
            an->compute(f);
            if (f.settled) r.frames.push_back(f);
            else ++r.unsettled;
        }
    }
    r.frames.erase(r.frames.begin(), r.frames.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(30, r.frames.size())));
    return r;
}

static void testOff() {
    std::printf("[1] Kikapcsolva és a valós idejű szálon\n");
    auto tap = std::make_unique<ChangeTap>();
    Vec l(512, 0.1f), r(512, 0.1f);
    CHECK(!tap->beginRT(l.data(), r.data(), 512), "kikapcsolva nem másol");
    ChangeAligner al;
    al.start(*tap);
    size_t got = 0;
    al.pump(*tap, [&](const float*, const float*, size_t n, uint32_t, bool) { got += n; });
    CHECK(got == 0, "kikapcsolva az olvasó oldalra nem jut semmi");
    tap->enable(true);
    const long before = g_allocs.load();
    for (int i = 0; i < 5000; ++i)   // olvasó nélkül: a sor és a gyűrű is túlcsordul
        if (tap->beginRT(l.data(), r.data(), 512)) tap->endRT(l.data(), r.data(), 512, 0, 48000, false);
    CHECK(g_allocs.load() == before, "a valós idejű oldal nem foglal, túlcsordulásnál sem");
    al.stop();
    CHECK(!al.running(), "leállítva a késleltető puffer felszabadul");
}

/** A „után” jel a változó késéssel eltolt sorszám: az igazítás hibája mintára pontosan látszik. */
static void testAlign() {
    std::printf("[2] Igazítás, menet közben változó késéssel\n");
    auto tap = std::make_unique<ChangeTap>();
    ChangeAligner al;
    al.start(*tap);
    tap->enable(true);
    std::mt19937 rng(3);
    uint64_t pos = 0;
    size_t valid = 0, wrong = 0, invalid = 0;
    const auto val = [](uint64_t k) { return static_cast<float>((k * 2654435761u) & 0xffff) / 65536.0f; };
    for (const size_t lat : { size_t{0}, size_t{64}, size_t{5000}, size_t{98304}, size_t{202112}, size_t{420000}, size_t{37} }) {
        for (size_t left = lat + 300000; left > 0;) {
            const size_t n = std::min<size_t>(left, 1 + rng() % 8192);
            std::vector<float> a(n), b(n);
            for (size_t i = 0; i < n; ++i) {
                a[i] = val(pos + i);
                b[i] = pos + i >= lat ? val(pos + i - lat) : 0.0f;
            }
            if (tap->beginRT(a.data(), a.data(), n)) tap->endRT(b.data(), b.data(), n, lat, 384000, false);
            al.pump(*tap, [&](const float* x, const float* y, size_t m, uint32_t, bool ok) {
                if (!ok) { invalid += m; return; }
                valid += m;
                for (size_t i = 0; i < 2 * m; ++i) wrong += x[i] != y[i];
            });
            pos += n;
            left -= n;
        }
    }
    CHECK(wrong == 0 && valid > 1900000, "minden érvényes minta a saját párja mellett van (%zu érvényes, %zu hibás)", valid, wrong);
    // Váltás után kimarad: 50 ms (384 kHz-en 19 200 minta) és az új késés, mert az új szűrő késleltető vonala még üres
    CHECK(invalid < 726213 + 7 * (19200 + 2 * 2048), "a késés váltásánál csak az új késés és 50 ms marad ki (%zu minta)", invalid);
}

static void testOverrun() {
    std::printf("[3] Lemaradó olvasó és egyidejű írás\n");
    auto tap = std::make_unique<ChangeTap>();
    ChangeAligner al;
    al.start(*tap);
    tap->enable(true);
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> written{0};
    std::thread rt([&] {
        std::vector<float> a(256);
        for (uint64_t pos = 0; !stop.load(std::memory_order_relaxed); pos += 256) {
            for (size_t i = 0; i < 256; ++i) a[i] = static_cast<float>((pos + i) & 0xffffff);
            if (tap->beginRT(a.data(), a.data(), 256)) tap->endRT(a.data(), a.data(), 256, 0, 48000, false);
            written = pos + 256;
            if (pos % 32768 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));   // egyetlen magon az olvasó is szóhoz jusson
        }
    });
    size_t valid = 0, wrong = 0, rounds = 0;
    const auto t0 = std::chrono::steady_clock::now();
    while (valid < 3000000 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(20)) {
        ++rounds;
        al.pump(*tap, [&](const float* x, const float* y, size_t m, uint32_t, bool ok) {
            if (!ok) return;
            valid += m;
            for (size_t i = 0; i < m; ++i) wrong += x[2 * i] != y[2 * i] || (i && x[2 * i] != x[2 * i - 2] + 1.0f && x[2 * i] != 0.0f);
        });
        if (rounds % 50 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(6));   // néha lemarad
    }
    stop = true;
    rt.join();
    CHECK(valid > 0 && valid < written.load() && wrong == 0, "felülírt mintát soha nem ad érvényesként (%zu érvényes, %zu hibás)", valid, wrong);
}

static void testPicture(double sr) {
    std::printf("[4] A kép, %.0f Hz\n", sr);
    const Vec x = pink(sr, 8.0);
    {
        const Result r = run(x, x, sr);
        CHECK(r.frames.size() > 150 && r.maxAbsDb() == 0.0f && r.maxWeight() == 0.0f, "azonos jel: üres kép (%zu képoszlop)", r.frames.size());
    }
    {
        Vec y = x;
        for (float& v : y) v *= 0.5f;
        const Result r = run(x, y, sr);
        CHECK(std::fabs(r.gain() + 6.02) < 0.1 && r.maxWeight() == 0.0f, "csak hangerő: az eltolás %.2f dB, a kép üres (%.3f)", r.gain(), static_cast<double>(r.maxWeight()));
    }
    const auto eq = [&](std::vector<Peak> f, size_t latency) {
        Vec y = x;
        for (auto& p : f) p.run(y);
        return run(x, y, sr, latency);
    };
    const std::vector<Peak> two{ Peak(100, 6, 1, sr), Peak(3000, -6, 1.4, sr) };
    const auto curve = [&](double hz) { return two[0].db(hz) + two[1].db(hz); };
    for (const size_t lat : { size_t{0}, size_t{12345} }) {
        const Result r = eq(two, lat);
        const auto [band, cell] = r.error(curve);
        const double on = r.meanWeight([&](double h) { return std::fabs(curve(h)) > 3.0; }), off = r.meanWeight([&](double h) { return std::fabs(curve(h)) < 0.1; });
        CHECK(band <= 0.5 && cell <= 1.0, "ismert EQ, %zu minta késés: a görbétől sávonként legfeljebb %.2f, cellánként (90 %%) %.2f dB", lat, band, cell);
        CHECK(on > 0.9 && off < 0.02, "  a változtatott rész látszik (%.2f), a változatlan nem (%.3f)", on, off);
    }
    {
        const Result r = eq({ Peak(1000, 0.5, 1, sr) }, 0);
        CHECK(r.maxWeight() == 0.0f, "0,5 dB-es EQ: üres kép");
    }
    {   // a mély szinte üres: ott az emelést a felette szóló zene elfedi
        Vec q = x;
        Peak(22, -26, 0.7, sr).run(q);
        Vec y = q;
        Peak(25, 6, 1.4, sr).run(y);
        const double w = run(q, y, sr).meanWeight([](double h) { return h < 32.0; });
        CHECK(w >= 0.0 && w < 0.3, "alig szóló mélyben a +6 dB alig látszik (%.2f)", w);
    }
    {   // csak az oldaljel nő: a közös (bal+jobb) jel változatlan
        Vec y = x;
        for (size_t i = 0; i < y.size(); i += 2) {
            const float m = 0.5f * (x[i] + x[i + 1]), s = 0.5f * (x[i] - x[i + 1]);
            const float hp = 3.0f * s;
            y[i] = m + hp;
            y[i + 1] = m - hp;
        }
        Vec z = x;   // csak 2 kHz fölött, hogy ne puszta hangerő legyen
        Vec dl(y.size());
        for (size_t i = 0; i < y.size(); ++i) dl[i] = y[i] - x[i];
        double lp[2] = {};
        const double a = 1.0 - std::exp(-2.0 * kPi * 4000.0 / sr);
        for (size_t i = 0; i < y.size(); ++i) { lp[i & 1] += a * (dl[i] - lp[i & 1]); z[i] = x[i] + dl[i] - static_cast<float>(lp[i & 1]); }
        const double w = run(x, z, sr).meanWeight([](double h) { return h > 6000.0; });
        CHECK(w > 0.3, "csak az oldaljel változik: a kép nem üres (%.2f)", w);
    }
}

static void testSettle() {
    std::printf("[5] Váltás közben nincs kép\n");
    const double sr = 48000.0;
    const Vec x = pink(sr, 3.0);
    auto an = std::make_unique<ChangeAnalyzer>();
    ChangeFrame f;
    size_t at = 0;
    const auto feed = [&](double sec, bool ok) {
        for (size_t done = 0; done < static_cast<size_t>(sec * sr); done += 480, at += 960) an->push(x.data() + at, x.data() + at, 480, 48000, ok);
        an->compute(f);
        return f.settled;
    };
    CHECK(!feed(0.05, true), "az ablak megtelése előtt nincs kép");
    CHECK(feed(0.05, true) && std::isnan(f.db[2]), "85 ms után van kép, a legmélyebb sávok még üresek");
    for (int i = 0; i < 14; ++i) feed(0.033, true);
    CHECK(f.settled && !std::isnan(f.db[60]), "a mélyek fél másodpercen belül megjönnek");
    CHECK(!feed(0.01, false), "váltáskor azonnal eltűnik");
    CHECK(!feed(0.05, true) && feed(0.05, true), "és újra egy teljes ablak kell hozzá");
    const Vec zero(960, 0.0f);
    an->reset();
    for (int i = 0; i < 100; ++i) an->push(zero.data(), zero.data(), 480, 48000, true);
    an->compute(f);
    bool empty = f.settled;
    for (size_t b = 0; b < kBands; ++b) empty = empty && std::isnan(f.db[b]) && f.weight[b] == 0.0f;
    CHECK(empty, "csendben nincs különbség");
}

// ------------------------------------------------------------------ a valódi lánc (AetherChain)

/** A lánc a mérőpárral, igazítással és elemzéssel, ahogy a motorban: a beállítás a blokkok között érkezik. */
struct Rig {
    std::unique_ptr<AetherChain> c = std::make_unique<AetherChain>();
    std::unique_ptr<ChangeAnalyzer> an = std::make_unique<ChangeAnalyzer>();
    ChangeAligner al;
    double sr;
    size_t since = 0, settling = 0;
    Vec before, after;        // az igazított, érvényes minták (ha keep)
    bool keep = false;
    std::vector<ChangeFrame> frames;
    std::vector<float> L, R;

    Rig(double rate, const ParamData& d) : sr(rate) {
        c->setSampleRate(rate);
        c->startWorker();
        c->applyParamsRT(d);
        al.start(c->changeView().start());
    }
    ~Rig() { c->stopWorker(); }
    void feed(const Vec& x, size_t from, size_t n, size_t block = 480) {
        L.resize(block);
        R.resize(block);
        for (size_t at = from; at + block <= from + n; at += block) {
            for (size_t i = 0; i < block; ++i) {
                const size_t k = 2 * ((at + i) % (x.size() / 2));
                L[i] = x[k];
                R[i] = x[k + 1];
            }
            c->process(L.data(), R.data(), block);
            al.pump(c->changeView().start(), [&](const float* b, const float* a, size_t m, uint32_t rate, bool ok) {
                an->push(b, a, m, rate, ok);
                if (keep && ok) {
                    before.insert(before.end(), b, b + 2 * m);
                    after.insert(after.end(), a, a + 2 * m);
                }
            });
            if ((since += block) >= static_cast<size_t>(sr / 30.0)) {
                since = 0;
                ChangeFrame f;
                an->compute(f);
                if (f.settled) frames.push_back(f);
                else ++settling;
            }
        }
    }
    /** Beállás (a háttérszál szűrőivel együtt), majd `sec` hosszú mérés. */
    Result measure(const Vec& x, double sec) {
        for (int i = 0; i < 40; ++i) {
            feed(x, 0, static_cast<size_t>(sr * 0.05));
            c->waitIdle();
        }
        const size_t half = static_cast<size_t>(sr * 1.0);
        feed(x, 0, half);
        frames.clear();
        settling = 0;
        feed(x, half, static_cast<size_t>(sr * sec));
        Result r;
        r.frames = frames;
        r.unsettled = settling;
        return r;
    }
};

static ParamData eqParams(int mode, std::initializer_list<std::array<float, 3>> bands, float preamp = 0.0f) {   // { Hz, dB, Q }
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.eqMode = mode;
    d.preampDb = preamp;
    d.liveCapMs = 0;
    for (const auto& b : bands) {
        EqBandPod& p = d.bands[d.numBands++];
        p.type = static_cast<int32_t>(EqBandType::Bell);
        p.mode = static_cast<int32_t>(EqFilterMode::ApoDr);
        p.freq = b[0];
        p.gainDb = b[1];
        p.q = b[2];
    }
    return d;
}
static std::function<double(double)> curveOf(const ParamData& d, double sr) {
    return [d, sr](double hz) {
        const float f = static_cast<float>(hz);
        float m = 0.0f, p = 0.0f;
        ee::Equalizer::response(d, static_cast<uint32_t>(sr), &f, 1, &m, &p);
        return static_cast<double>(m) + d.preampDb;
    };
}
static const char* const kModes[] = { "IIR", "FIR", "FFT", "SPM" };

static void testChainPicture(double sr) {
    std::printf("[6] A valódi lánc képe, %.0f Hz\n", sr);
    const Vec x = pink(sr, 6.0);
    {
        const Result r = Rig(sr, transparentParams()).measure(x, 3.0);
        CHECK(r.frames.size() > 60 && r.maxAbsDb() == 0.0f && r.maxWeight() == 0.0f, "1. üres lánc: üres kép");
    }
    {
        const Result r = Rig(sr, eqParams(0, {}, -6.0206f)).measure(x, 3.0);
        CHECK(std::fabs(r.gain() + 6.02) <= 0.1 && r.maxWeight() == 0.0f, "2. csak hangerő: az eltolás %.2f dB, a kép üres", r.gain());
    }
    for (int mode = 0; mode < (sr == 48000.0 ? 4 : 1); ++mode) {
        const ParamData d = eqParams(mode, { { 100, 6, 1 }, { 3000, -6, 1.4f } });
        const auto curve = curveOf(d, sr);
        const Result r = Rig(sr, d).measure(x, 4.0);
        const auto [band, cell] = r.error(curve);
        CHECK(!r.frames.empty() && band <= 0.5 && cell <= 1.0, "3. ismert EQ, %s: a görbétől sávonként legfeljebb %.2f, cellánként (90 %%) %.2f dB", kModes[mode], band, cell);
    }
    if (sr != 48000.0) return;
    {
        const Result r = Rig(sr, eqParams(0, { { 1000, 0.5f, 1 } })).measure(x, 3.0);
        CHECK(r.maxWeight() == 0.0f, "4. 0,5 dB-es EQ: üres kép");
    }
    {
        Vec q = x;
        Peak(22, -26, 0.7, sr).run(q);
        const double w = Rig(sr, eqParams(0, { { 25, 6, 1.4f } })).measure(q, 3.0).meanWeight([](double h) { return h < 32.0; });
        CHECK(w >= 0.0 && w < 0.3, "5. alig szóló mélyben a +6 dB alig látszik (%.2f)", w);
    }
    {
        ParamData d = transparentParams();
        d.set(kFlagPhaseSmooth, true);
        d.psCount = 2;
        d.psF0Hz[0] = 60.0f;
        d.psQ[0] = 1.0f;
        d.psF0Hz[1] = 150.0f;
        d.psQ[1] = 1.0f;
        const double w = Rig(sr, d).measure(x, 4.0).meanWeight([](double) { return true; });
        CHECK(w >= 0.0 && w < 0.03, "8. csak a fázis változik: a kép üres (%.3f)", w);
    }
    {
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stSlevDb = 9.0f;
        // Mint a felvételeken: a mélyek középen, a magasak szélesen szólnak
        Vec w = x;
        double lp[2] = {};
        const double a = 1.0 - std::exp(-2.0 * kPi * 1500.0 / sr);
        for (size_t i = 0; i < w.size(); i += 2) {
            const double m = 0.5 * (x[i] + x[i + 1]), s = 0.5 * (x[i] - x[i + 1]);
            lp[0] += a * (s - lp[0]);
            lp[1] += a * (lp[0] - lp[1]);
            const double side = 2.0 * (s - lp[0]);
            w[i] = static_cast<float>(m + side);
            w[i + 1] = static_cast<float>(m - side);
        }
        const Result r = Rig(sr, d).measure(w, 3.0);
        const double low = r.meanWeight([](double h) { return h < 300.0; }), high = r.meanWeight([](double h) { return h > 4000.0; });
        CHECK(std::max(low, high) > 0.3, "9. csak az oldaljel nő: a kép nem üres (mély %.2f, magas %.2f, eltolás %.2f dB)", low, high, r.gain());
    }
}

/** Az igazított két jel maradék csúszása mintában: a normált keresztkorreláció csúcsa. */
static long residual(const Rig& r, size_t from, size_t n, long reach) {
    double best = -1.0;
    long at = 0;
    const size_t have = r.before.size() / 2;
    if (have < from + n + static_cast<size_t>(reach)) return 1L << 30;
    for (long lag = -reach; lag <= reach; ++lag) {
        double xy = 0.0;
        for (size_t i = from; i < from + n; ++i) xy += static_cast<double>(r.before[2 * i]) * r.after[2 * static_cast<size_t>(static_cast<long>(i) + lag)];
        if (std::fabs(xy) > best) best = std::fabs(xy), at = lag;
    }
    return at;
}

static void testChainAlign() {
    std::printf("[7] 6. A maradék csúszás modulonként és a teljes láncon (határ: 1 ms)\n");
    const double sr = 48000.0;
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> u(-0.25f, 0.25f);
    Vec x(static_cast<size_t>(sr) * 2 * 3);
    for (size_t i = 0; i < x.size(); i += 2) x[i] = x[i + 1] = u(rng);
    IrData ir;
    ir.sampleRate = 48000;
    ir.name = "kesleltetett";
    ir.left.assign(4096, 0.0f);
    ir.left[1500] = 1.0f;
    ir.right = ir.left;
    struct Case { const char* name; std::function<void(ParamData&)> set; bool conv; };
    const auto eq = [](ParamData& d, int mode) { const ParamData e = eqParams(mode, { { 1000, 3, 1 } }); d.set(kFlagEq, true); d.eqMode = mode; d.numBands = 1; d.bands[0] = e.bands[0]; };
    const auto harm = [](ParamData& d) { d.set(kFlagHarmonics, true); d.harmAmount = 100.0f; };
    const std::vector<Case> cases = {
        { "EQ IIR", [&](ParamData& d) { eq(d, 0); }, false },
        { "EQ FIR", [&](ParamData& d) { eq(d, 1); }, false },
        { "EQ FFT", [&](ParamData& d) { eq(d, 2); }, false },
        { "EQ SPM", [&](ParamData& d) { eq(d, 3); }, false },
        { "Loudness", [](ParamData& d) { d.set(kFlagLoudness, true); d.loudVolumeDb = -10.0f; }, false },
        { "Mélyvágás FIR", [](ParamData& d) { d.subsonicHz = 25; d.subsonicMode = 1; }, false },
        { "Mono FIR", [](ParamData& d) { d.set(kFlagMono, true); d.monoAmount = 100.0f; d.monoMode = 1; }, false },
        { "Limiter", [](ParamData& d) { d.set(kFlagLimiter, true); }, false },
        { "Felharmonikusok", harm, false },
        { "Csatornák 12 ms", [](ParamData& d) { d.set(kFlagOutStage, true); d.chDelayMs[0] = d.chDelayMs[1] = 12.0f; }, false },
        { "Konvolver, késő szűrő", [](ParamData& d) { d.set(kFlagConvolver, true); }, true },
        { "Magic Touch", [](ParamData& d) { d.set(kFlagMagic, true); d.magicAmount = 50.0f; }, false },
        { "minden együtt", [&](ParamData& d) {
             eq(d, 1); harm(d);
             d.set(kFlagLoudness, true); d.loudVolumeDb = -6.0f;
             d.subsonicHz = 20; d.subsonicMode = 1;
             d.set(kFlagMono, true); d.monoAmount = 100.0f; d.monoMode = 1;
             d.set(kFlagLimiter, true);
             d.set(kFlagOutStage, true); d.chDelayMs[0] = d.chDelayMs[1] = 3.0f; }, false },
    };
    for (const Case& k : cases) {
        ParamData d = transparentParams();
        d.liveCapMs = 0;
        k.set(d);
        Rig r(sr, d);
        if (k.conv) r.c->submitIr(ir);
        r.measure(x, 0.2);
        r.keep = true;
        r.feed(x, 0, static_cast<size_t>(sr * 1.0));
        const long lag = residual(r, 4000, 16000, 4000);
        CHECK(std::labs(lag) <= 48, "%-22s csúszás %ld minta (%.2f ms), a lánc késése %zu", k.name, lag, static_cast<double>(lag) / 48.0, r.c->alignLatencyRT());
    }
}

static void testChainSwitch() {
    std::printf("[8] 7. Késést változtató váltás szóló hang közben; csúszkahúzás\n");
    const double sr = 48000.0;
    const Vec x = pink(sr, 6.0);
    const auto good = [&](const Rig& r, const ParamData& d) {
        Result q;
        q.frames = r.frames;
        const auto [band, cell] = q.error(curveOf(d, sr));
        return !q.frames.empty() && band <= 0.5 && cell <= 1.0;
    };
    struct Step { const char* name; ParamData a, b; };
    const ParamData iir = eqParams(0, { { 100, 6, 1 }, { 3000, -6, 1.4f } });
    ParamData fir = iir, lim = iir;
    fir.eqMode = 1;
    lim.set(kFlagLimiter, true);
    for (const Step& s : { Step{ "EQ IIR -> FIR", iir, fir }, Step{ "EQ FIR -> IIR", fir, iir }, Step{ "Limiter be", iir, lim }, Step{ "Limiter ki", lim, iir } }) {
        Rig r(sr, s.a);
        r.measure(x, 3.0);
        const bool before = good(r, s.a);
        r.frames.clear();
        r.settling = 0;
        r.c->applyParamsRT(s.b);
        r.feed(x, 0, static_cast<size_t>(sr * 0.6));
        const size_t gap = r.settling;
        // A váltás utáni első érvényes kép is már az új beállítást mutatja
        float worst = 0.0f;
        const auto curve = curveOf(s.b, sr);
        for (size_t b = 0; b < kBands && !r.frames.empty(); ++b) {
            const double hz = Result{}.hz(b);
            if (hz > 300.0 && hz < 12000.0 && !std::isnan(r.frames[0].db[b])) worst = std::max(worst, static_cast<float>(std::fabs(r.frames[0].db[b] + r.frames[0].gainDb - curve(hz))));
        }
        for (int i = 0; i < 10; ++i) { r.feed(x, 0, 4800); r.c->waitIdle(); }
        r.frames.clear();
        r.feed(x, static_cast<size_t>(sr), static_cast<size_t>(sr * 3.0));
        CHECK(before && gap >= 2 && gap < 15 && good(r, s.b), "%s: előtte és utána pontos, közben %zu képnyi rés", s.name, gap);
        CHECK(worst < 4.0f, "  a rés utáni első kép sem hamis (legfeljebb %.1f dB)", static_cast<double>(worst));
    }
    {   // Konvolver, amelynek a szűrője 31 ms-mal később szól: a hangszín nem változik, ezért a kép végig üres
        ParamData d = transparentParams();
        d.set(kFlagConvolver, true);
        d.convAutogain = 0;
        IrData ir;
        ir.sampleRate = 48000;
        ir.name = "kesleltetett";
        ir.left.assign(4096, 0.0f);
        ir.left[1500] = 1.0f;
        ir.right = ir.left;
        Rig r(sr, transparentParams());
        r.c->submitIr(ir);
        r.measure(x, 0.5);
        r.frames.clear();
        r.settling = 0;
        r.c->applyParamsRT(d);
        for (int i = 0; i < 20; ++i) { r.feed(x, static_cast<size_t>(i) * 4800, 4800); r.c->waitIdle(); }
        Result q;
        q.frames = r.frames;
        CHECK(r.settling >= 2 && r.frames.size() > 30 && q.maxWeight() == 0.0f && r.c->convolverActive(),
              "Konvolver be: %zu képnyi rés, utána nincs hamis szín (%.2f)", r.settling, static_cast<double>(q.maxWeight()));
    }
    // Húzás: 25 ms-onként új érték; a képnek végig meg kell maradnia
    struct Drag { const char* name; std::function<void(ParamData&, int)> set; ParamData from; };
    ParamData sub = transparentParams(), firDrag = fir;
    sub.subsonicHz = 20;
    ParamData limBase = iir;
    limBase.set(kFlagLimiter, true);
    for (const Drag& g : { Drag{ "EQ-sáv szintje", [](ParamData& d, int i) { d.bands[0].gainDb = 0.25f * static_cast<float>(i % 40); }, iir },
                           Drag{ "EQ-sáv szintje, FIR", [](ParamData& d, int i) { d.bands[0].gainDb = 0.25f * static_cast<float>(i % 40); }, firDrag },
                           Drag{ "Preamp", [](ParamData& d, int i) { d.preampDb = -0.2f * static_cast<float>(i % 40); }, iir },
                           Drag{ "Limiter küszöbe", [](ParamData& d, int i) { d.limThresholdDb = -0.3f * static_cast<float>(i % 40); }, limBase },
                           Drag{ "Mélyvágás frekvenciája, IIR", [](ParamData& d, int i) { d.subsonicHz = 15 + i % 40; }, sub } }) {
        Rig r(sr, g.from);
        r.measure(x, 0.5);
        r.settling = 0;
        r.frames.clear();
        ParamData d = g.from;
        for (int i = 1; i <= 80; ++i) {
            g.set(d, i);
            r.c->applyParamsRT(d);
            r.feed(x, static_cast<size_t>(i) * 960, 960);
        }
        CHECK(r.settling == 0 && r.frames.size() > 30, "húzás, %s: a kép végig megmarad (%zu kép, %zu kimaradt)", g.name, r.frames.size(), r.settling);
    }
}

static void testChainBits() {
    std::printf("[9] A hang bitre azonos, a hangszál nem foglal\n");
    const double sr = 48000.0;
    const Vec x = pink(sr, 2.0);
    ParamData d = eqParams(0, { { 100, 6, 1 }, { 3000, -6, 1.4f } }, -3.0f);
    d.set(kFlagLimiter, true);
    d.set(kFlagBass, true);
    d.set(kFlagStereoTools, true);
    d.stSlevDb = 2.0f;
    const auto play = [&](int how) {   // 0: soha, 1: végig, 2: be-ki kapcsolgatva
        const auto c = std::make_unique<AetherChain>();
        c->setSampleRate(sr);
        c->applyParamsRT(d);
        c->changeView().start();   // a foglalás előre
        c->changeView().stop();
        if (how == 1) c->changeView().start();
        Vec out;
        out.reserve(x.size());
        std::vector<float> L(480), R(480);
        long allocs = 0;
        for (size_t at = 0; (at + 480) * 2 <= x.size(); at += 480) {
            if (how == 2) (at / 480) % 7 < 3 ? (void)c->changeView().start() : c->changeView().stop();
            for (size_t i = 0; i < 480; ++i) { L[i] = x[2 * (at + i)]; R[i] = x[2 * (at + i) + 1]; }
            const long a0 = g_allocs.load();
            c->process(L.data(), R.data(), 480);
            allocs += g_allocs.load() - a0;
            for (size_t i = 0; i < 480; ++i) { out.push_back(L[i]); out.push_back(R[i]); }
        }
        return std::pair<Vec, long>{ std::move(out), allocs };
    };
    const auto [never, a0] = play(0);
    const auto [always, a1] = play(1);
    const auto [toggled, a2] = play(2);
    CHECK(std::memcmp(never.data(), always.data(), never.size() * sizeof(float)) == 0, "bekapcsolva a kimenet bitre azonos");
    CHECK(std::memcmp(never.data(), toggled.data(), never.size() * sizeof(float)) == 0, "zene közben ki-be kapcsolgatva is bitre azonos");
    CHECK(a1 == a0 && a2 == a0, "a hangszál a méréssel sem foglal (%ld / %ld / %ld)", a0, a1, a2);
}

#if !defined(_WIN32)
static void bench() {
    const auto cpu = [] { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec); };
    for (const uint32_t sr : { 48000u, 192000u, 384000u }) {
        const Vec x = pink(48000, 1.0);
        auto an = std::make_unique<ChangeAnalyzer>();
        auto tap = std::make_unique<ChangeTap>();
        ChangeAligner al;
        al.start(*tap);
        tap->enable(true);
        std::vector<float> l(256), r(256);
        for (size_t i = 0; i < 256; ++i) l[i] = x[2 * i], r[i] = x[2 * i + 1];
        ChangeFrame f;
        double rt = 0.0, bridge = 0.0;
        size_t since = 0;
        for (size_t at = 0; at < 10ull * sr; at += 256) {
            const double t0 = cpu();
            if (tap->beginRT(l.data(), r.data(), 256)) tap->endRT(l.data(), r.data(), 256, 0, sr, false);
            const double t1 = cpu();
            al.pump(*tap, [&](const float* b, const float* a, size_t n, uint32_t rate, bool ok) { an->push(b, a, n, rate, ok); });
            if ((since += 256) >= sr / 30) since = 0, an->compute(f);
            const double t2 = cpu();
            rt += t1 - t0;
            bridge += t2 - t1;
        }
        std::printf("%6u Hz: valós idejű oldal %.3f %%, híd szála %.2f %% egy magból\n", sr, rt * 10.0, bridge * 10.0);
    }
}
#endif

int main(int argc, char** argv) {
#if !defined(_WIN32)
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) { bench(); return 0; }
#else
    (void)argc; (void)argv;
#endif
    testOff();
    testAlign();
    testOverrun();
    for (const double sr : { 48000.0, 44100.0, 96000.0, 192000.0, 384000.0 }) testPicture(sr);
    testSettle();
    for (const double sr : { 48000.0, 44100.0, 192000.0 }) testChainPicture(sr);
    testChainAlign();
    testChainSwitch();
    testChainBits();
    std::printf("\n%d rendben, %d hiba\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
