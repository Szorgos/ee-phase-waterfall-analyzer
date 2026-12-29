/**
 * @file test_bridge_delay.cpp
 * @brief A rendszerhang-híd kiírt késése a valódihoz mérve: impulzus a LiveUpsampleBridge-en át, hangkártya nélkül, virtuális
 *        időben (a rögzítés és a kimenet 10 ms-os adagokkal jár, mint Windowson).
 *
 * Valódi késés: a jel ideje a kábelen → az az idő, amikor a kimenet elviszi. Két dolgot nem tartalmaz, mert a hídon kívül van:
 * a kimenet saját pufferét (ezt a Windows-motor adja hozzá) és a kábel saját pufferét.
 */
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "audio_options.hpp"
#include "live_bridge_pair.hpp"
#include "live_upsample_bridge.hpp"
#include "pw_latency_policy.hpp"

using namespace ee_analyzer;

static int g_fail = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (!ok_) ++g_fail; std::printf(ok_ ? "  [OK]   " : "  [HIBA] "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

struct Result {
    bool ok = false;
    double real = 0.0;                    // mért késés (ms)
    double shown = 0.0;                   // a kiírt késés átlaga (ms)
    double lo = 1e9, hi = 0.0;            // a pillanatnyi kiírt érték szélei
    double prefill = 0.0, start = 0.0;    // előtöltés (ms); ennyi idő után szól először
    uint64_t under = 0;
};

/** lag: a munkaszál ennyi ms-onként jut szóhoz (a valódi szál a rögzítésre ébred; a blokkok számítása is időbe telik). */
static Result measure(uint32_t src, uint32_t dst, const audioopt::AudioOptions& o, int lagMs = 1) {
    Result r;
    livebridge::LiveUpsampleBridge b;
    if (!b.configure(src, dst, o)) return r;
    r.prefill = 1000.0 * static_cast<double>(b.targetFillFrames()) / dst;
    const size_t inN = src / 100, outN = dst / 100;      // 10 ms
    std::vector<float> in(inN * 2), out(outN * 2);
    const uint64_t tick = 4000;                          // ms; az impulzus 3 s-nál, amikor a szabályzó már beállt
    const uint64_t pulseAt = 3u * src + src / 137;       // nem adaghatárra esik
    uint64_t inPos = 0;
    double best = 0.0, sum = 0.0, bestAt = 0.0;
    int n = 0;
    for (uint64_t ms = 0; ms < tick + 3000; ++ms) {
        if (ms % 10 == 9) {                              // a rögzítés a 10 ms-os adag végén adja át a teljes adagot
            std::fill(in.begin(), in.end(), 0.0f);
            if (pulseAt >= inPos && pulseAt < inPos + inN) in[2 * (pulseAt - inPos)] = in[2 * (pulseAt - inPos) + 1] = 0.5f;
            b.pushInput(in.data(), inN);
            inPos += inN;
        }
        if (ms % static_cast<uint64_t>(lagMs) == 0) while (b.stepOnce()) {}
        if (ms % 10 == 4) {
            b.pullOutput(out.data(), outN);
            const bool pre = b.status().prefilled;
            if (pre && r.start == 0.0) r.start = static_cast<double>(ms);
            for (size_t i = 0; i < outN; ++i)
                if (std::fabs(out[2 * i]) > best) { best = std::fabs(out[2 * i]); bestAt = static_cast<double>(ms) + 1000.0 * static_cast<double>(i) / dst; }
        }
        if (ms >= 2500 && ms % 7 == 3) {                 // az állapot tetszőleges pillanatokban
            const double v = b.status().latencyMs;
            sum += v;
            ++n;
            r.lo = std::min(r.lo, v);
            r.hi = std::max(r.hi, v);
        }
    }
    r.under = b.status().underruns;
    r.real = bestAt - 1000.0 * static_cast<double>(pulseAt) / src;
    r.shown = n ? sum / n : 0.0;
    r.ok = best > 0.05;
    return r;
}

// ------------------------------------------------------------------ a rövid és a hosszú út váltása (live_bridge_pair.hpp)

static constexpr double kPi = 3.14159265358979323846;
static int64_t g_now = 0;   // virtuális idő (ns)

/** A valódi LiveBridgePair virtuális időben: 1 ms-os lépések, a bemenet és a kimenet 10 ms-os adagokkal. */
struct PairSim {
    livebridge::LiveBridgePair b;
    uint32_t src, dst;
    int64_t ms = 0;
    uint64_t inPos = 0;
    int stallUntil = 0;                                   // eddig áll a munkaszál (ms)
    std::vector<float> out;                               // bal csatorna
    std::vector<float> inBuf, outBuf;
    std::function<float(uint64_t)> sig = [](uint64_t) { return 0.0f; };

    PairSim(uint32_t s, uint32_t d, const audioopt::AudioOptions& o, bool shortNow = false) : b(10.0), src(s), dst(d) {
        if (g_now == 0) g_now = 1'000'000'000'000LL;
        b.setManual([] { return g_now; });
        if (shortNow) b.setShort(true);
        b.configure(s, d, o);
    }
    void run(int msCount, int lag = 1) {
        for (const int64_t end = ms + msCount; ms < end; ++ms, g_now += 1'000'000) {
            if (ms % 10 == 9) {
                const size_t n = static_cast<size_t>((inPos / (src / 100) + 1) * (src / 100) - inPos);
                inBuf.resize(n * 2);
                for (size_t i = 0; i < n; ++i) inBuf[2 * i] = inBuf[2 * i + 1] = sig(inPos + i);
                b.pushInput(inBuf.data(), n);
                inPos += n;
            }
            if (ms >= stallUntil && ms % lag == 0) b.stepLanes();
            if (ms % 10 == 2) b.tick();
            if (ms % 10 == 4) {
                outBuf.resize(dst / 100 * 2);
                b.pullOutput(outBuf.data(), dst / 100);
                for (size_t i = 0; i < dst / 100; ++i) out.push_back(outBuf[2 * i]);
            }
        }
    }
    bool isShort() const { return b.status().shortPath; }
};

static float peakOf(const std::vector<float>& v, size_t from = 0) {
    float m = 0.0f;
    for (size_t i = from; i < v.size(); ++i) m = std::max(m, std::fabs(v[i]));
    return m;
}
static float stepOf(const std::vector<float>& v, size_t from = 0) {
    float m = 0.0f;
    for (size_t i = std::max<size_t>(1, from); i < v.size(); ++i) m = std::max(m, std::fabs(v[i] - v[i - 1]));
    return m;
}
static size_t loudCount(const std::vector<float>& v, size_t from) {
    size_t n = 0;
    for (size_t i = from; i < v.size(); ++i) n += std::fabs(v[i]) > 1e-3f;
    return n;
}

static audioopt::AudioOptions reported() {   // a bejelentett beállítás: FFT64, Köztes
    audioopt::AudioOptions o;
    audioopt::applyUpsamplePreset(o, 1);
    o.upsampleEngine = 1;
    return o;
}

static void testPair() {
    std::printf("Rövid út: késés és kifogyás rátánként (20 ms-ig akadó munkaszállal is)\n");
    const uint32_t rates[][2] = { { 48000, 96000 }, { 44100, 88200 }, { 44100, 96000 }, { 48000, 192000 }, { 44100, 352800 }, { 48000, 384000 } };
    for (const auto& r : rates) {
        for (int lag : { 1, 20 }) {
            PairSim s(r[0], r[1], reported(), true);
            const uint32_t src = r[0];
            const uint64_t pulse = 3u * src + 313;
            s.sig = [pulse](uint64_t n) { return n == pulse ? 0.5f : 0.02f * static_cast<float>(std::sin(0.05 * static_cast<double>(n))); };
            s.run(6000, lag);
            size_t at = 0;
            for (size_t i = 0; i < s.out.size(); ++i) if (std::fabs(s.out[i]) > std::fabs(s.out[at])) at = i;
            const double real = 1000.0 * static_cast<double>(at) / r[1] + 4.0 - 1000.0 * static_cast<double>(pulse) / src;
            const auto st = s.b.status();
            CHECK(st.shortPath && st.underruns == 0 && real < 115.0 && std::fabs(peakOf(s.out)) > 0.2f,
                  "%u → %u Hz, munkaszál %d ms: valódi %.0f ms, kiírt %.0f ms, kifogyás %llu", r[0], r[1], lag, real, st.latencyMs + 10.0,
                  static_cast<unsigned long long>(st.underruns));
        }
    }

    std::printf("Váltás rövidre szóló hang közben: nincs kattanás és hangerőugrás\n");
    for (double hz : { 50.0, 997.0 }) {
        PairSim s(48000, 96000, reported());
        s.sig = [hz](uint64_t n) { return 0.5f * static_cast<float>(std::sin(2.0 * kPi * hz * static_cast<double>(n) / 48000.0)); };
        s.run(4000);
        const size_t mid = s.out.size();
        const float refPeak = peakOf(s.out, mid - 96000), refStep = stepOf(s.out, mid - 96000);
        s.b.setShort(true);
        s.run(3000);
        const float slope = 2.0f * refPeak / (0.020f * 96000.0f);   // ennyit az átúsztatás maga is változtat mintánként
        const float p = peakOf(s.out, mid), st = stepOf(s.out, mid);
        CHECK(s.isShort() && p <= refPeak * 1.002f && st <= refStep * 1.01f + slope,
              "%.0f Hz: csúcs előtte %.4f, váltás közben és utána %.4f; legnagyobb lépés %.5f → %.5f (megengedett %.5f)", hz, refPeak, p,
              refStep, st, refStep * 1.01f + slope);
        const size_t back = s.out.size();
        s.b.setShort(false, true);   // „Zenét hallgatok benne”: a felhasználó kapcsolja, nem vár csendre
        s.run(4000);
        const float p2 = peakOf(s.out, back), st2 = stepOf(s.out, back);
        CHECK(!s.isShort() && p2 <= refPeak * 1.002f && st2 <= refStep * 1.01f + slope && s.b.status().latencyMs > 700.0,
              "%.0f Hz, vissza a felhasználó kérésére: csúcs %.4f, legnagyobb lépés %.5f, késés %.0f ms", hz, p2, st2, s.b.status().latencyMs);
    }

    std::printf("Vissza csendben: semmi nem marad ki és nem ismétlődik, bármikor szólal meg a következő hang\n");
    {
        const auto burst = [](uint64_t n, uint64_t at) {   // 200 ms-os hang
            return n >= at && n < at + 9600 ? 0.5f * static_cast<float>(std::sin(2.0 * kPi * 997.0 * static_cast<double>(n - at) / 48000.0)) : 0.0f;
        };
        size_t lo = SIZE_MAX, hi = 0;
        int longs = 0, runs = 0;
        for (int off = 0; off <= 900; off += 23) {
            PairSim s(48000, 96000, reported(), true);
            uint64_t second = UINT64_MAX;
            s.sig = [&](uint64_t n) { return n < 48000 ? burst(n, 9600) : burst(n, second); };
            s.run(1000);
            s.b.setShort(false);
            s.run(off % 10);
            second = s.inPos + static_cast<uint64_t>(off) * 48;
            const size_t from = s.out.size();
            s.run(off + 3000);
            const size_t n = loudCount(s.out, from);
            lo = std::min(lo, n);
            hi = std::max(hi, n);
            longs += !s.isShort();
            ++runs;
        }
        CHECK(lo > 18800 && hi < 19600 && longs == runs, "%d eltolás: a 200 ms-os hang mindig egyszer szól (%zu–%zu minta a 19 200-ból), %d-szer a hosszú úton végzett",
              runs, lo, hi, longs);
    }

    std::printf("Terhelt gép: két elakadás után magától vissza, és nem próbálja újra percenként\n");
    {
        PairSim s(48000, 96000, reported(), true);
        s.sig = [](uint64_t n) { return 0.3f * static_cast<float>(std::sin(0.1 * static_cast<double>(n))); };
        s.run(2000);
        s.stallUntil = static_cast<int>(s.ms) + 150;
        s.run(3000);
        const bool once = s.isShort();
        s.stallUntil = static_cast<int>(s.ms) + 150;
        s.run(3000);
        const auto st = s.b.status();
        CHECK(once && !st.shortPath && st.shortFailed, "egy elakadás: marad a rövid; a második után a hosszú szól, és ezt jelzi is");
        s.b.setShort(false);
        s.run(100);
        s.b.setShort(true);
        s.run(5 * 60 * 1000);
        CHECK(!s.isShort(), "a következő böngészőnél és 5 perc múlva sem próbálja újra");
        g_now += 30LL * 60'000'000'000LL;
        s.run(1000);
        CHECK(s.isShort(), "fél óra múlva egyszer újra");
        s.b.setShort(false);
        s.run(100);
    }
    {
        PairSim s(48000, 96000, reported(), true);
        s.sig = [](uint64_t n) { return (n / 24000) % 2 ? 0.0f : 0.3f * static_cast<float>(std::sin(0.1 * static_cast<double>(n))); };
        s.run(1000);
        for (int i = 0; i < 6; ++i) {                        // a forrás szünetel: nem jön bemenet, ez nem elakadás
            g_now += 700'000'000;
            for (int k = 0; k < 70; ++k) s.b.pullOutput(s.outBuf.data(), 960);
            s.b.tick();
            s.run(1500);
        }
        CHECK(s.isShort() && !s.b.status().shortFailed, "a szünet és a folytatás nem számít elakadásnak");
    }

    std::printf("Rövid beállított útnál nincs mit váltani\n");
    {
        audioopt::AudioOptions o;
        audioopt::applyUpsamplePreset(o, 0);
        o.upsampleEngine = 0;
        PairSim s(48000, 96000, o, true);
        s.run(2000);
        CHECK(!s.isShort() && !s.b.shortWouldHelp(), "libsoxr, Lineáris: marad a beállított út (%.0f ms)", s.b.status().latencyMs);
    }

    std::printf("Valódi szálakkal: a rögzítés, a kimenet és a kapcsolgatás egyszerre\n");
    {
        livebridge::LiveBridgePair b(10.0);
        b.configure(48000, 96000, reported());
        b.start();
        std::atomic<bool> quit{false};
        std::atomic<float> peak{0.0f};
        const auto pace = [&](auto fn) {
            auto t = std::chrono::steady_clock::now();
            while (!quit.load()) { fn(); std::this_thread::sleep_until(t += std::chrono::milliseconds(10)); }
        };
        std::thread cap([&] {
            std::vector<float> x(960);
            uint64_t n = 0;
            pace([&] {
                for (int i = 0; i < 480; ++i, ++n) x[2 * i] = x[2 * i + 1] = 0.5f * static_cast<float>(std::sin(0.13 * static_cast<double>(n)));
                b.pushInput(x.data(), 480);
            });
        });
        std::thread play([&] {
            std::vector<float> y(1920);
            pace([&] {
                b.pullOutput(y.data(), 960);
                for (float v : y) if (std::fabs(v) > peak.load()) peak.store(std::fabs(v));
            });
        });
        int toShort = 0, toLong = 0;
        for (int i = 0; i < 4; ++i) {
            const bool on = i % 2 == 0;
            b.setShort(on, !on);
            for (int k = 0; k < 400 && b.status().shortPath != on; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            (on ? toShort : toLong) += b.status().shortPath == on;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        b.configure(48000, 192000, reported());   // beállításváltás szóló hang közben (a kimenet itt is hívja)
        b.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        quit = true;
        cap.join();
        play.join();
        b.stop();
        CHECK(toShort == 2 && toLong == 2 && peak.load() < 0.51f, "%d váltás rövidre, %d vissza, csúcs %.3f", toShort, toLong, peak.load());
    }
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "valtas") {
        testPair();
        std::printf(g_fail ? "%d HIBA\n" : "MINDEN OK\n", g_fail);
        return g_fail ? 1 : 0;
    }
    std::printf("A híd kiírt és valódi késése (a rögzítés 10 ms-os gyűjtési ideje a valódiban benne van)\n");
    struct Case { const char* name; uint32_t src, dst; int engine, preset, taps; };
    const Case cases[] = {
        { "FFT64, Köztes, 48 → 96 kHz (a bejelentett beállítás)", 48000, 96000, 1, 1, 0 },
        { "FFT64, Lineáris, 48 → 96 kHz", 48000, 96000, 1, 0, 0 },
        { "FFT64, Minimum, 48 → 96 kHz", 48000, 96000, 1, 2, 0 },
        { "FFT64, Referencia, 48 → 96 kHz", 48000, 96000, 1, 4, 0 },
        { "FFT64, 1000 tap, 48 → 96 kHz", 48000, 96000, 1, 0, 1000 },
        { "FFT-DD, Köztes, 48 → 96 kHz", 48000, 96000, 2, 1, 0 },
        { "libsoxr, Köztes, 48 → 96 kHz", 48000, 96000, 0, 1, 0 },
        { "libsoxr, Lineáris, 48 → 96 kHz", 48000, 96000, 0, 0, 0 },
        { "libsoxr, Referencia, 48 → 96 kHz", 48000, 96000, 0, 4, 0 },
        { "FFT64, Köztes, 44,1 → 88,2 kHz", 44100, 88200, 1, 1, 0 },
        { "átalakítás nélkül, 48 kHz", 48000, 48000, 0, 1, 0 },
        { "FFT64, Referencia, 44,1 → 352,8 kHz", 44100, 352800, 1, 4, 0 },
        { "FFT64, Köztes, 44,1 → 96 kHz", 44100, 96000, 1, 1, 0 },
        { "libsoxr, Referencia, 48 → 384 kHz", 48000, 384000, 0, 4, 0 },
    };
    for (const auto& c : cases) {
        audioopt::AudioOptions o;
        audioopt::applyUpsamplePreset(o, c.preset);
        o.upsampleEngine = c.engine;
        o.upsampleTaps = c.taps;
        for (int lag : { 1, 20 }) {
            const Result r = measure(c.src, c.dst, o, lag);
            CHECK(r.ok && std::fabs(r.shown - r.real) < 12.0,
                  "%s%s: valódi %.0f ms, kiírt átlag %.0f ms (%.0f–%.0f), előtöltés %.0f ms, indul %.0f ms-nál, alulcsordulás %llu", c.name,
                  lag > 1 ? ", ritkán futó munkaszál" : "", r.real, r.shown, r.lo, r.hi, r.prefill, r.start, static_cast<unsigned long long>(r.under));
        }
    }
    std::printf("Szűrőváltás menet közben: az átlag nem húzza magával a régi késést\n");
    {
        livebridge::LiveUpsampleBridge b;
        pw_latency::BridgeAverage avg;
        std::vector<float> in(960, 0.0f), out(1920, 0.0f);
        double shown[2] = { 0.0, 0.0 };
        const int engines[2] = { 1, 0 };                 // FFT64 (kb. 770 ms), utána libsoxr (kb. 110 ms)
        for (int k = 0; k < 2; ++k) {
            audioopt::AudioOptions o;
            audioopt::applyUpsamplePreset(o, k == 0 ? 1 : 0);
            o.upsampleEngine = engines[k];
            b.configure(48000, 96000, o);
            for (int ms = 0; ms < (k == 0 ? 30000 : 4000); ms += 10) {
                b.pushInput(in.data(), 480);
                while (b.stepOnce()) {}
                b.pullOutput(out.data(), 960);
                const auto st = b.status();
                if (ms % 250 == 0 && st.prefilled) avg.add(st.latencyMs, st.delayEpoch);
            }
            shown[k] = avg.ms();
        }
        CHECK(shown[0] > 700.0 && shown[1] < 130.0, "30 s FFT64 után libsoxr: %.0f ms, 4 s múlva %.0f ms", shown[0], shown[1]);
    }
    testPair();
    std::printf(g_fail ? "%d HIBA\n" : "MINDEN OK\n", g_fail);
    return g_fail ? 1 : 0;
}
