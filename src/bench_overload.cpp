/**
 * @file bench_overload.cpp
 * @brief A túlterhelés-terv 1. lépésének hat mérése (terv 6.3 lista), szál-CPU-idővel.
 *
 * Használat:
 *   ./build/bench_overload [opcionális_hangfájl_útvonal]
 *
 * Nem CI-célpont; tesztzenét és helyi útvonalat nem tartalmaz. A 5. méréshez (reopenOutput)
 * opcionálisan elfogad egy hangfájl-útvonalat argumentumként (hiányában saját ideiglenes WAV-on mér).
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "aether_chain.hpp"
#include "audio_options.hpp"
#include "file_player.hpp"
#include "live_quality.hpp"
#include "mini_json.hpp"
#include "param_block.hpp"
#include "rt_load_stats.hpp"
#include "thread_cpu_clock.hpp"
#include "upsample_engine.hpp"

namespace {

using namespace ee_analyzer;
using namespace ee_analyzer::load;
using namespace ee_analyzer::player;

constexpr double kPi = 3.14159265358979323846;

/** Sztereó próbahang (több szinusz összege, [-0,5..0,5] tartományban). */
std::vector<float> makeStereoSignal(uint32_t sr, double sec) {
    const size_t frames = static_cast<size_t>(std::llround(sec * sr));
    std::vector<float> buf(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sr);
        const float l = static_cast<float>(0.30 * std::sin(2.0 * kPi * 440.0 * t) +
                                           0.15 * std::sin(2.0 * kPi * 3100.0 * t) +
                                           0.05 * std::sin(2.0 * kPi * 11000.0 * t));
        const float r = static_cast<float>(0.28 * std::sin(2.0 * kPi * 660.0 * t + 0.4) +
                                           0.14 * std::sin(2.0 * kPi * 4700.0 * t + 0.9) +
                                           0.05 * std::sin(2.0 * kPi * 13500.0 * t));
        buf[2 * i] = l;
        buf[2 * i + 1] = r;
    }
    return buf;
}

struct EngineBenchResult {
    bool ok = false;
    int actualEngine = -1;
    double ratioMax = 0.0;
    double ratioSum = 0.0;
    double primaryMs = 0.0;
    double workerMs = 0.0;
    double audioMs = 0.0;
    size_t outFrames = 0;
};

EngineBenchResult benchUpsample(uint32_t srcRate, uint32_t dstRate, const audioopt::AudioOptions& opts,
                                int threads, const std::vector<float>& inStereo, std::vector<float>* outCapture = nullptr) {
    EngineBenchResult res;
    UpsampleEngine eng;
    eng.setThreads(threads);
    if (!eng.initWithOptions(srcRate, dstRate, 2, opts)) return res;
    res.actualEngine = eng.engineType();

    const size_t totalIn = inStereo.size() / 2;
    const size_t chunk = 1024;
    const size_t ratioCeil = static_cast<size_t>(std::ceil(static_cast<double>(dstRate) / srcRate)) + 2;
    const size_t outCap = std::max<size_t>(chunk * ratioCeil + 8192, 65536u);
    std::vector<float> outBuf(outCap * 2, 0.0f);
    if (outCapture) {
        outCapture->clear();
        outCapture->reserve(static_cast<size_t>(static_cast<double>(totalIn) * dstRate / srcRate + 4096) * 2);
    }

    PlatformThreadCpuMeter primaryMeter;
    const ThreadPairCpuSnapshot s0{ primaryMeter.snapshot(), eng.workerCpuSnapshot() };

    size_t pos = 0;
    while (pos < totalIn) {
        const size_t take = std::min(chunk, totalIn - pos);
        size_t got = 0;
        const uint64_t t0 = primaryMeter.beginSpan();
        const bool ok = eng.process(inStereo.data() + pos * 2, take, outBuf.data(), outCap, got);
        primaryMeter.endSpanFrames(t0, take, srcRate);
        if (!ok) return res;
        res.outFrames += got;
        if (outCapture && got > 0) {
            outCapture->insert(outCapture->end(), outBuf.begin(), outBuf.begin() + static_cast<ptrdiff_t>(got * 2));
        }
        pos += take;
    }
    // Kiürítés csak akkor, ha bitre összehasonlítás kell (a folyamatos feldolgozásnál a fő ciklus a mérvadó)
    if (outCapture) {
        for (int i = 0; i < 64; ++i) {
            size_t got = 0;
            if (!eng.flush(outBuf.data(), outCap, got) || got == 0) break;
            res.outFrames += got;
            outCapture->insert(outCapture->end(), outBuf.begin(), outBuf.begin() + static_cast<ptrdiff_t>(got * 2));
        }
    }

    const ThreadPairCpuSnapshot s1{ primaryMeter.snapshot(), eng.workerCpuSnapshot() };
    const ThreadLoadRatio r = computeCpuRatio(s0, s1);
    res.ok = r.valid;
    res.ratioMax = r.ratioMax;
    res.ratioSum = r.ratioSum;
    res.primaryMs = static_cast<double>(counterDelta(s0.primary.cpuTimeNs, s1.primary.cpuTimeNs)) * 1e-6;
    res.workerMs = static_cast<double>(counterDelta(s0.worker.cpuTimeNs, s1.worker.cpuTimeNs)) * 1e-6;
    res.audioMs = static_cast<double>(r.audioTimeNs) * 1e-6;
    return res;
}

void measure1_EngineCostOrder() {
    std::printf("\n=== [1] Motorok költségsorrendje (CPU-idő hányad, 2,0 s sztereó próbahang) ===\n");
    struct Pair { uint32_t src, dst; };
    const Pair pairs[] = { { 44100, 352800 }, { 96000, 384000 }, { 192000, 768000 } };
    const int precs[] = { 24, 28, 32 };
    struct Cfg { const char* name; int engine; int threads; };
    const Cfg cfgs[] = {
        { "libsoxr (1 szál)", 0, 1 },
        { "libsoxr (2 szál)", 0, 2 },
        { "FFT64",            1, 1 },
        { "FFT-DD",           2, 1 },
    };

    for (const auto& p : pairs) {
        const auto sig = makeStereoSignal(p.src, 2.0);
        std::printf("\nRátapár: %u -> %u Hz\n", p.src, p.dst);
        std::printf("%-18s | %-4s | %-6s | %-8s | %-8s | %-10s | %-10s\n",
                    "Motor", "Bit", "Aktív", "ratioMax", "ratioSum", "főszál ms", "segéd ms");
        for (const auto& c : cfgs) {
            for (int bit : precs) {
                audioopt::AudioOptions o;
                o.upsampleEngine = c.engine;
                o.upsamplePrecision = bit;
                o.upsamplePassbandEnd = (bit >= 32) ? 0.99 : 0.95;
                o.upsampleStopbandBegin = 1.00;
                o.upsamplePhase = 50.0;
                o.upsampleHeadroomDb = -1.0f;
                const auto r = benchUpsample(p.src, p.dst, o, c.threads, sig);
                if (!r.ok) {
                    std::printf("%-18s | %3d  | HIBA   | -        | -        | -          | -\n", c.name, bit);
                } else {
                    std::printf("%-18s | %3d  | %6d | %8.4f | %8.4f | %10.2f | %10.2f\n",
                                c.name, bit, r.actualEngine, r.ratioMax, r.ratioSum, r.primaryMs, r.workerMs);
                }
            }
        }
    }
}

void measure2_TwoThreadsBitExact() {
    std::printf("\n=== [2] libsoxr 1 vs. 2 szál bitre egyezése (fázis: 50, 25, 0 + előbeállítások, H4) ===\n");
    struct Pair { uint32_t src, dst; };
    const Pair pairs[] = { { 44100, 352800 }, { 96000, 384000 }, { 48000, 192000 } };
    const int precs[] = { 24, 28, 32 };
    struct PhaseCase { const char* name; double phase; };
    const PhaseCase phases[] = {
        { "Lineáris (50)",       50.0 },
        { "Kiegyensúlyozott (25)", 25.0 },
        { "Alacsony (0)",         0.0 },
    };

    auto runOne = [](const char* label, uint32_t src, uint32_t dst, const audioopt::AudioOptions& o,
                     const std::vector<float>& sig) {
        std::vector<float> out1, out2;
        const auto r1 = benchUpsample(src, dst, o, 1, sig, &out1);
        const auto r2 = benchUpsample(src, dst, o, 2, sig, &out2);
        const size_t minN = std::min(out1.size(), out2.size());
        const bool sameLen = (out1.size() == out2.size());
        const bool bitExact = sameLen && (minN > 0) && (std::memcmp(out1.data(), out2.data(), minN * sizeof(float)) == 0);
        size_t diffCount = 0;
        double maxAbsDiff = 0.0;
        uint32_t maxUlp = 0;
        for (size_t i = 0; i < minN; ++i) {
            uint32_t u1 = 0, u2 = 0;
            std::memcpy(&u1, &out1[i], 4);
            std::memcpy(&u2, &out2[i], 4);
            if (u1 != u2) {
                ++diffCount;
                maxAbsDiff = std::max(maxAbsDiff, std::fabs(static_cast<double>(out1[i]) - static_cast<double>(out2[i])));
                const uint32_t d = (u1 > u2) ? (u1 - u2) : (u2 - u1);
                if (d > maxUlp) maxUlp = d;
            }
        }
        std::printf("%-22s | %6u -> %6u Hz | %2d bit | pb=%.3f | ph=%4.1f | ok=%d/%d | len=%zu/%zu | bitre=%s | eltérő=%zu | maxAbs=%.3e | maxUlp=%u\n",
                    label, src, dst, o.upsamplePrecision, o.upsamplePassbandEnd, o.upsamplePhase,
                    r1.ok ? 1 : 0, r2.ok ? 1 : 0, out1.size(), out2.size(),
                    bitExact ? "IGEN" : "NEM", diffCount, maxAbsDiff, maxUlp);
    };

    for (const auto& ph : phases) {
        std::printf("\n-- Fázis: %s --\n", ph.name);
        for (const auto& p : pairs) {
            const auto sig = makeStereoSignal(p.src, 0.5);
            for (int bit : precs) {
                audioopt::AudioOptions o;
                o.upsampleEngine = 0;
                o.upsamplePrecision = bit;
                o.upsamplePassbandEnd = (bit >= 32) ? 0.99 : 0.95;
                o.upsampleStopbandBegin = 1.00;
                o.upsamplePhase = ph.phase;
                o.upsampleHeadroomDb = -1.0f;
                runOne(ph.name, p.src, p.dst, o, sig);
            }
        }
    }

    // Gyári előbeállítások (applyUpsamplePreset): Kiegyensúlyozott (1, ph=25) és Alacsony (2, ph=0) + Lineáris (0) + Referencia (4)
    std::printf("\n-- Gyári előbeállítások (applyUpsamplePreset) --\n");
    struct PresetCase { const char* name; int preset; };
    const PresetCase presets[] = {
        { "Preset: Lineáris",        0 },
        { "Preset: Kiegyensúlyozott", 1 },
        { "Preset: Alacsony",        2 },
        { "Preset: Referencia",      4 },
    };
    for (const auto& p : pairs) {
        const auto sig = makeStereoSignal(p.src, 0.5);
        for (const auto& pr : presets) {
            audioopt::AudioOptions o;
            o.upsampleEngine = 0;
            audioopt::applyUpsamplePreset(o, pr.preset);
            o.upsampleHeadroomDb = -1.0f;
            runOne(pr.name, p.src, p.dst, o, sig);
        }
    }
}

void measure3_TierEffectOnUpsamplerM4() {
    std::printf("\n=== [3] A tier (fokozatváltás) tényleges hatása a felmintavételezőre (M4) ===\n");
    const auto sig = makeStereoSignal(96000, 2.0);

    // Kiinduló állapot: „Legjobb” fokozat (Referencia előbeállítás: 32 bit, 99,7%, lineáris fázis)
    audioopt::AudioOptions startOpts;
    startOpts.upsampleEngine = 0;
    audioopt::applyUpsamplePreset(startOpts, audioopt::kUpsamplePresetReference);
    std::printf("Kiindulás (Referencia): engine=%d, preset=%d, prec=%d, pb=%.4f, phase=%.1f\n",
                startOpts.upsampleEngine, startOpts.upsamplePreset, startOpts.upsamplePrecision,
                startOpts.upsamplePassbandEnd, startOpts.upsamplePhase);
    const auto rStart = benchUpsample(96000, 384000, startOpts, 1, sig);
    std::printf("  CPU-hányad (96 -> 384 kHz, 1 szál): ratioMax=%.4f (%.2f ms / %.0f ms)\n",
                rStart.ratioMax, rStart.primaryMs, rStart.audioMs);

    // A fokozatváltás valódi útja (set_quality_tier, tier lépés): liveq::applyTierWithUpsample; mellette a javítás előtti
    // viselkedés, amikor csak az előbeállítás sorszáma íródott át
    const int32_t tiers[] = { liveq::kTierBest, liveq::kTierBalanced, liveq::kTierLow };
    const char* names[] = { "best", "balanced", "low" };
    for (int i = 0; i < 3; ++i) {
        const auto pr = liveq::preset(tiers[i]);
        json::Value v;
        const std::string js = "{\"upsampleEngine\":" + std::to_string(pr.upsampleEngine) +
                               ",\"upsamplePreset\":" + std::to_string(pr.upsamplePreset) + "}";
        json::parse(js, v);
        const audioopt::AudioOptions viaWs = audioopt::fromJson(v, startOpts);
        const auto rWs = benchUpsample(96000, 384000, viaWs, 1, sig);

        audioopt::AudioOptions withPreset = viaWs;
        ParamData tierParams = transparentParams();
        liveq::applyTierWithUpsample(tierParams, withPreset, tiers[i]);
        const auto rPreset = benchUpsample(96000, 384000, withPreset, 1, sig);

        std::printf("Tier=%-8s (preset=%d):\n", names[i], pr.upsamplePreset);
        std::printf("  Csak a sorszám (javítás előtt):   prec=%d, pb=%.4f, phase=%.1f -> ratioMax=%.4f (%.2f ms)\n",
                    viaWs.upsamplePrecision, viaWs.upsamplePassbandEnd, viaWs.upsamplePhase, rWs.ratioMax, rWs.primaryMs);
        std::printf("  A fokozat tényleges szűrője:      prec=%d, pb=%.4f, phase=%.1f -> ratioMax=%.4f (%.2f ms)\n",
                    withPreset.upsamplePrecision, withPreset.upsamplePassbandEnd, withPreset.upsamplePhase,
                    rPreset.ratioMax, rPreset.primaryMs);
    }
}

void measure4_768vs384WithDsp() {
    std::printf("\n=== [4] 768 -> 384 kHz terhe (felmintavételezés + 384 kHz-en bekapcsoló DSP-lánc) ===\n");
    const auto sig = makeStereoSignal(192000, 2.0);
    audioopt::AudioOptions o;
    o.upsampleEngine = 0;
    o.upsamplePrecision = 28;
    o.upsamplePassbandEnd = 0.95;
    o.upsampleStopbandBegin = 1.00;
    o.upsamplePhase = 50.0;
    o.upsampleHeadroomDb = -1.0f;

    // a) 192 -> 768 kHz (DSP bypass 384 kHz fölött)
    for (int thr : { 1, 2 }) {
        const auto rUp = benchUpsample(192000, 768000, o, thr, sig);
        AetherChain chain;
        chain.setSampleRate(768000);
        ParamData pd = transparentParams();
        pd.set(kFlagEq, true);
        pd.eqMode = static_cast<int32_t>(EqMode::Fir);
        pd.numBands = 2;
        pd.bands[0].freq = 80.0f;
        pd.bands[0].gainDb = 3.0f;
        pd.bands[1].freq = 8000.0f;
        pd.bands[1].gainDb = -2.0f;
        pd.set(kFlagLoudness, true);
        pd.set(kFlagLimiter, true);
        chain.applyParamsRT(pd);

        const size_t nFrames = 768000 * 2;
        std::vector<float> L(2048, 0.2f), R(2048, -0.2f);
        PlatformThreadCpuMeter dspMeter;
        const auto d0 = dspMeter.snapshot();
        for (size_t done = 0; done < nFrames; done += L.size()) {
            const uint64_t t0 = dspMeter.beginSpan();
            chain.process(L.data(), R.data(), L.size());
            dspMeter.endSpanFrames(t0, L.size(), 768000);
        }
        const auto d1 = dspMeter.snapshot();
        const auto rDsp = computeCpuRatio(d0, d1);
        std::printf("192 -> 768 kHz (%d szál): upsample ratioMax=%.4f (sum=%.4f), DSP(bypass=%d) ratio=%.4f, összes=%.4f\n",
                    thr, rUp.ratioMax, rUp.ratioSum, chain.dspBypassedForRate() ? 1 : 0, rDsp.ratio(),
                    rUp.ratioSum + rDsp.ratio());
    }

    // b) 192 -> 384 kHz (aktív DSP-lánccal: IIR EQ + Loudness + Limiter, és FIR EQ + Loudness + Limiter)
    struct DspProfile { const char* name; int eqMode; int loudMode; };
    const DspProfile profiles[] = {
        { "EQ IIR + Loudness IIR + Limiter", static_cast<int>(EqMode::Iir), 0 },
        { "EQ FIR + Loudness FFT + Limiter", static_cast<int>(EqMode::Fir), 1 },
    };
    for (int thr : { 1, 2 }) {
        const auto rUp = benchUpsample(192000, 384000, o, thr, sig);
        for (const auto& prof : profiles) {
            AetherChain chain;
            chain.setSampleRate(384000);
            ParamData pd = transparentParams();
            pd.set(kFlagEq, true);
            pd.eqMode = prof.eqMode;
            pd.numBands = 2;
            pd.bands[0].freq = 80.0f;
            pd.bands[0].gainDb = 3.0f;
            pd.bands[1].freq = 8000.0f;
            pd.bands[1].gainDb = -2.0f;
            pd.set(kFlagLoudness, true);
            pd.loudMode = prof.loudMode;
            pd.set(kFlagLimiter, true);
            chain.applyParamsRT(pd);

            std::vector<float> L(1024, 0.2f), R(1024, -0.2f);
            // 4 blokk bemelegítés (kernel-építés kizárása az állandósult feldolgozási mérésből)
            for (int w = 0; w < 4; ++w) chain.process(L.data(), R.data(), L.size());

            const size_t nFrames = 384000 * 2;
            PlatformThreadCpuMeter dspMeter;
            const auto d0 = dspMeter.snapshot();
            for (size_t done = 0; done < nFrames; done += L.size()) {
                const uint64_t t0 = dspMeter.beginSpan();
                chain.process(L.data(), R.data(), L.size());
                dspMeter.endSpanFrames(t0, L.size(), 384000);
            }
            const auto d1 = dspMeter.snapshot();
            const auto rDsp = computeCpuRatio(d0, d1);
            std::printf("192 -> 384 kHz (%d szál, %s): upsample ratioMax=%.4f (sum=%.4f), DSP ratio=%.4f, együttes sum=%.4f\n",
                        thr, prof.name, rUp.ratioMax, rUp.ratioSum, rDsp.ratio(), rUp.ratioSum + rDsp.ratio());
        }
    }
}

/** Valós idejű ütemű (10 ms) ál-kimenet a reopenOutput() megszakításának méréséhez (hang nem szól). */
class TimedNullOutput : public PlayerOutput {
public:
    explicit TimedNullOutput(bool settle) : settle_(settle) {}
    ~TimedNullOutput() override { close(); }

    bool open(uint32_t sampleRate, RenderFn render, std::string*) override {
        close();
        rate_.store(sampleRate);
        {
            std::lock_guard<std::mutex> lk(mu_);
            render_ = std::move(render);
        }
        if (armedForNextOpen_.exchange(false, std::memory_order_acq_rel)) {
            firstResumedNs_.store(0, std::memory_order_relaxed);
            waitingResume_.store(true, std::memory_order_release);
        }
        quit_.store(false);
        active_.store(false);
        consumed_.store(0);
        th_ = std::thread([this, sampleRate]() {
            const size_t block = std::max<size_t>(256, sampleRate / 100); // 10 ms periódus
            std::vector<float> buf(block * 2, 0.0f);
            auto nextTick = std::chrono::steady_clock::now();
            while (!quit_.load()) {
                if (active_.load()) {
                    bool nonZero = false;
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        if (render_) render_(buf.data(), block);
                    }
                    for (float v : buf) {
                        if (std::fabs(v) > 1e-6f) { nonZero = true; break; }
                    }
                    const auto now = std::chrono::steady_clock::now();
                    if (nonZero) {
                        const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
                        lastNonZeroNs_.store(ns, std::memory_order_relaxed);
                        if (waitingResume_.load(std::memory_order_acquire)) {
                            firstResumedNs_.store(ns, std::memory_order_release);
                            waitingResume_.store(false, std::memory_order_release);
                        }
                    }
                    consumed_.fetch_add(block, std::memory_order_relaxed);
                }
                nextTick += std::chrono::milliseconds(10);
                std::this_thread::sleep_until(nextTick);
            }
        });
        return true;
    }

    void close() override {
        quit_.store(true);
        if (th_.joinable()) th_.join();
        if (armedForNextOpen_.load(std::memory_order_acquire)) {
            closedLastNonZeroNs_.store(lastNonZeroNs_.load(std::memory_order_relaxed), std::memory_order_release);
        }
        std::lock_guard<std::mutex> lk(mu_);
        render_ = nullptr;
    }
    void setActive(bool active) override { active_.store(active); }
    void lock() override { mu_.lock(); }
    void unlock() override { mu_.unlock(); }
    uint64_t consumedFrames() const override { return consumed_.load(std::memory_order_relaxed); }
    bool settlesOnRateChange() const override { return settle_; }
    std::vector<uint32_t> supportedRates() const override {
        return { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
    }

    void armGapMeasure() {
        firstResumedNs_.store(0, std::memory_order_relaxed);
        closedLastNonZeroNs_.store(0, std::memory_order_relaxed);
        armedForNextOpen_.store(true, std::memory_order_release);
    }
    int64_t lastNonZeroNs() const { return lastNonZeroNs_.load(std::memory_order_relaxed); }
    int64_t closedLastNonZeroNs() const { return closedLastNonZeroNs_.load(std::memory_order_acquire); }
    int64_t firstResumedNs() const { return firstResumedNs_.load(std::memory_order_acquire); }

private:
    bool settle_ = false;
    std::mutex mu_;
    RenderFn render_;
    std::thread th_;
    std::atomic<uint32_t> rate_{0};
    std::atomic<bool> quit_{false}, active_{false};
    std::atomic<uint64_t> consumed_{0};
    std::atomic<int64_t> lastNonZeroNs_{0};
    std::atomic<int64_t> closedLastNonZeroNs_{0};
    std::atomic<int64_t> firstResumedNs_{0};
    std::atomic<bool> armedForNextOpen_{false};
    std::atomic<bool> waitingResume_{false};
};

void writeTempWav(const std::string& path, uint32_t sr, double sec) {
    const auto data = makeStereoSignal(sr, sec);
    const uint32_t dataBytes = static_cast<uint32_t>(data.size() * sizeof(float));
    const uint32_t riffSize = 36 + dataBytes;
    const uint16_t audioFmt = 3; // IEEE float
    const uint16_t channels = 2;
    const uint16_t bits = 32;
    const uint16_t blockAlign = channels * (bits / 8);
    const uint32_t byteRate = sr * blockAlign;
    const uint32_t fmtSize = 16;

    std::ofstream f(path, std::ios::binary);
    f.write("RIFF", 4); f.write(reinterpret_cast<const char*>(&riffSize), 4);
    f.write("WAVEfmt ", 8); f.write(reinterpret_cast<const char*>(&fmtSize), 4);
    f.write(reinterpret_cast<const char*>(&audioFmt), 2); f.write(reinterpret_cast<const char*>(&channels), 2);
    f.write(reinterpret_cast<const char*>(&sr), 4); f.write(reinterpret_cast<const char*>(&byteRate), 4);
    f.write(reinterpret_cast<const char*>(&blockAlign), 2); f.write(reinterpret_cast<const char*>(&bits), 2);
    f.write("data", 4); f.write(reinterpret_cast<const char*>(&dataBytes), 4);
    f.write(reinterpret_cast<const char*>(data.data()), dataBytes);
}

void measure5_ReopenGap(const std::string& filePathArg) {
    std::printf("\n=== [5] FilePlayer::reopenOutput() megszakításának hossza ===\n");
    std::string path = filePathArg;
    bool tempCreated = false;
    if (path.empty()) {
        path = (std::filesystem::temp_directory_path() / "aq_bench_reopen_192k.wav").string();
        writeTempWav(path, 192000, 10.0);
        tempCreated = true;
    }

    for (bool settle : { false, true }) {
        auto* out = new TimedNullOutput(settle);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };

        audioopt::AudioOptions o1;
        o1.upsampleRule = audioopt::UpsampleRule::PowerOfTwo;
        o1.upsampleMaxRate = 384000;
        o1.upsampleEngine = 0;
        o1.upsamplePrecision = 32;
        o1.upsampleThreads = 1;
        p.setUpsampleOptions(o1);

        std::string err;
        if (!p.open(path, &err)) {
            std::printf("  settle=%d: megnyitási hiba (%s)\n", settle ? 1 : 0, err.c_str());
            continue;
        }
        // Várunk, amíg valóban érkezik nem-nulla minta
        for (int i = 0; i < 400 && out->lastNonZeroNs() == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        double callWallSum = 0.0, callCpuSum = 0.0, audibleGapSum = 0.0;
        int runs = 0;
        for (int iter = 0; iter < 5; ++iter) {
            audioopt::AudioOptions next = o1;
            next.upsamplePrecision = (iter % 2 == 0) ? 24 : 32;
            next.upsampleMaxRate = (iter % 2 == 0) ? 192000 : 384000;
            p.setUpsampleOptions(next);

            out->armGapMeasure();
            PlatformThreadCpuClock cpuClk;
            const uint64_t c0 = cpuClk();
            const auto w0 = std::chrono::steady_clock::now();
            p.reopenOutput();
            const auto w1 = std::chrono::steady_clock::now();
            const uint64_t c1 = cpuClk();

            for (int w = 0; w < 600 && out->firstResumedNs() == 0; ++w) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            const int64_t beforeNonZero = out->closedLastNonZeroNs();
            const int64_t afterNonZero = out->firstResumedNs();
            const double wallMs = std::chrono::duration<double, std::milli>(w1 - w0).count();
            const double cpuMs = static_cast<double>(counterDelta(c0, c1)) * 1e-6;
            const double gapMs = (afterNonZero > beforeNonZero && beforeNonZero > 0)
                                     ? static_cast<double>(afterNonZero - beforeNonZero) * 1e-6
                                     : -1.0;
            if (gapMs >= 0.0) {
                callWallSum += wallMs;
                callCpuSum += cpuMs;
                audibleGapSum += gapMs;
                ++runs;
            }
            std::printf("  settle=%d, #%d: reopenOutput falidő=%.2f ms, CPU=%.2f ms, hallható megszakítás=%.2f ms (rateInUse=%u, precInUse=%d)\n",
                        settle ? 1 : 0, iter + 1, wallMs, cpuMs, gapMs, p.targetRateInUse(), p.precisionInUse());
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
        }
        if (runs > 0) {
            std::printf("  -> Átlag (settle=%d, %d mérés): reopenOutput=%.2f ms (CPU=%.2f ms), megszakítás=%.2f ms\n",
                        settle ? 1 : 0, runs, callWallSum / runs, callCpuSum / runs, audibleGapSum / runs);
        }
        p.stop();
    }

    if (tempCreated) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
}

void measure6_MeasurementOverhead() {
    std::printf("\n=== [6] A mérés saját költsége (1 000 000 hívás) ===\n");
    constexpr uint64_t kIters = 1'000'000ULL;
    PlatformThreadCpuClock clk;

    // a) Nyers óraolvasás: clock_gettime(CLOCK_THREAD_CPUTIME_ID)
    uint64_t sink = 0;
    const uint64_t cpu0 = clk();
    const auto w0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < kIters; ++i) sink += clk();
    const auto w1 = std::chrono::steady_clock::now();
    const uint64_t cpu1 = clk();

    const double rawWallNs = std::chrono::duration<double, std::nano>(w1 - w0).count() / static_cast<double>(kIters);
    const double rawCpuNs = static_cast<double>(counterDelta(cpu0, cpu1)) / static_cast<double>(kIters);

    // b) Teljes markStepFrames() hívás (óraolvasás + counterDelta + 2 relaxed fetch_add)
    PlatformThreadCpuMeter meter;
    meter.prime();
    const uint64_t mCpu0 = clk();
    const auto mw0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i < kIters; ++i) sink += meter.markStepFrames(64, 384000);
    const auto mw1 = std::chrono::steady_clock::now();
    const uint64_t mCpu1 = clk();
    (void)sink;

    const double stepWallNs = std::chrono::duration<double, std::nano>(mw1 - mw0).count() / static_cast<double>(kIters);
    const double stepCpuNs = static_cast<double>(counterDelta(mCpu0, mCpu1)) / static_cast<double>(kIters);

    std::printf("Nyers clock_gettime(CLOCK_THREAD_CPUTIME_ID): %.1f ns/hívás (CPU), %.1f ns/hívás (falidő)\n",
                rawCpuNs, rawWallNs);
    std::printf("ThreadCpuMeter::markStepFrames(64, 384000):  %.1f ns/hívás (CPU), %.1f ns/hívás (falidő)\n",
                stepCpuNs, stepWallNs);

    struct Period { const char* label; uint64_t frames; uint32_t rate; };
    const Period periods[] = {
        { "64 keret @ 384 kHz (166,7 us)",   64,  384000 },
        { "128 keret @ 768 kHz (166,7 us)", 128,  768000 },
        { "32 keret @ 48 kHz (666,7 us)",    32,   48000 },
        { "128 keret @ 48 kHz (2666,7 us)", 128,   48000 },
    };
    for (const auto& pr : periods) {
        const double pNs = static_cast<double>(framesToNs(pr.frames, pr.rate));
        std::printf("  %-32s: nyers = %.4f %%, markStepFrames = %.4f %%\n",
                    pr.label, 100.0 * rawCpuNs / pNs, 100.0 * stepCpuNs / pNs);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string argPath = (argc >= 2 && argv[1]) ? std::string(argv[1]) : std::string();
    if (argPath == "--only-2") {
        std::printf("Aqulify túlterhelés-érzékelés (1j) – 2. mérés (két szál bitre egyezése, H4)\n");
        measure2_TwoThreadsBitExact();
        return 0;
    }
    std::printf("Aqulify túlterhelés-érzékelés (1. lépés) – hat mérés (CPU-idővel)\n");
    if (!argPath.empty()) std::printf("5. mérés bemeneti fájlja: argumentumból megadva\n");

    measure1_EngineCostOrder();
    measure2_TwoThreadsBitExact();
    measure3_TierEffectOnUpsamplerM4();
    measure4_768vs384WithDsp();
    measure5_ReopenGap(argPath);
    measure6_MeasurementOverhead();
    return 0;
}
