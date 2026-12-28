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
#include <string>
#include <vector>

#include "audio_options.hpp"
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

int main() {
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
    std::printf(g_fail ? "%d HIBA\n" : "MINDEN OK\n", g_fail);
    return g_fail ? 1 : 0;
}
