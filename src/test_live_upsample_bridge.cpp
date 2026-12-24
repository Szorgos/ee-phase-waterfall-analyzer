// Egységteszt: platformfüggetlen élő rendszerhang-felmintavételező híd (include/live_upsample_bridge.hpp)
// [L1] AudioOptions rendszerhang mezők (JSON oda-vissza, sanitize) és virtuális kábel felismerés
// [L2] Élő felmintavételezési minőség: libsoxr + Aqulify FFT64 (50/25/0 fázis), 44,1->96 kHz és 48->192 kHz
// [L3] Órajel-drift stresszteszt: +40 ppm és -40 ppm 30 másodpercen át, 0 underrun, 0 overrun
// [L4] Valós idejű foglalásmentesség: pushInput() és pullOutput() alatt 0 heap-allokáció
// [L5] Aszinkron munkaszál, DSP visszahívás, rátaváltás (44,1 -> 48 kHz) és szálbiztos leállítás
// [L11] A Legjobb fokozat a rendszerhangon: a híd a Lineárist kapja, az előtöltés és a valódi késés nem nő
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "audio_options.hpp"
#include "live_quality.hpp"
#include "live_upsample_bridge.hpp"

static std::atomic<bool> g_trackAlloc{false};
static std::atomic<uint64_t> g_allocCount{0};

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t sz) {
    if (g_trackAlloc.load(std::memory_order_relaxed)) {
        g_allocCount.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(sz ? sz : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

using namespace ee_analyzer;
using namespace ee_analyzer::livebridge;

static int g_fail = 0;
#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        const bool c = (cond);                                                \
        if (c) std::printf("  [OK]   %s\n", msg);                             \
        else { std::printf("  [HIBA] %s\n", msg); ++g_fail; }                 \
    } while (0)

static constexpr double kPi = 3.14159265358979323846;

static double db(double v) { return 20.0 * std::log10(std::max(v, 1e-30)); }

/** Hann-ablakolt egypontos DFT amplitúdó sztereó csatornán (0=L, 1=R). */
static double toneAmp(const std::vector<float>& stereo, int ch, size_t startFrame, size_t lenFrames,
                      double freqHz, double rateHz) {
    double cr = 0.0, ci = 0.0, wsum = 0.0;
    for (size_t i = 0; i < lenFrames; ++i) {
        const double w = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(lenFrames)));
        const double x = static_cast<double>(stereo[(startFrame + i) * 2 + ch]) * w;
        const double ph = 2.0 * kPi * freqHz * static_cast<double>(i) / rateHz;
        cr += x * std::cos(ph);
        ci -= x * std::sin(ph);
        wsum += w;
    }
    return 2.0 * std::hypot(cr, ci) / std::max(wsum, 1e-12);
}

/** A híd valódi késése szimulált időben (10 ms-os blokkok): egy impulzus csúcsa ennyivel később jön ki, ms-ban. */
static double impulseDelayMs(uint32_t src, uint32_t dst, const audioopt::AudioOptions& o, double* prefillMs) {
    LiveUpsampleBridge br;
    if (!br.configure(src, dst, o, nullptr, false)) return -1.0;
    *prefillMs = 1000.0 * static_cast<double>(br.targetFillFrames()) / dst;
    const size_t bi = src / 100, bo = dst / 100;
    std::vector<float> in(bi * 2), out(bo * 2);
    const int impulseBlock = 300, blocks = 520;
    double best = 0.0, at = -1.0;
    for (int b = 0; b < blocks; ++b) {
        std::fill(in.begin(), in.end(), 0.0f);
        if (b == impulseBlock) in[0] = in[1] = 0.5f;
        br.pushInput(in.data(), bi);
        while (br.stepOnce()) {}
        br.pullOutput(out.data(), bo);
        for (size_t i = 0; i < bo; ++i) {
            if (std::fabs(out[2 * i]) > best) { best = std::fabs(out[2 * i]); at = static_cast<double>(b * bo + i); }
        }
    }
    return 1000.0 * at / dst - impulseBlock * 10.0;
}

int main() {
    std::printf("[L1] AudioOptions rendszerhang mezők + virtuális hangkábel felismerés\n");
    {
        audioopt::AudioOptions o;
        CHECK(!o.upsampleSystemAudio && o.systemCaptureDevice.empty(), "alapértelmezett: rendszerhang-felmintavételezés ki");
        o.upsampleSystemAudio = true;
        o.systemCaptureDevice = "CABLE Input (VB-Audio Virtual Cable)";
        json::Value jv;
        const bool parsed = json::parse(audioopt::toJson(o), jv);
        const audioopt::AudioOptions o2 = audioopt::fromJson(jv);
        CHECK(parsed && o2.upsampleSystemAudio && o2.systemCaptureDevice == o.systemCaptureDevice && o2 == o,
              "upsampleSystemAudio és systemCaptureDevice JSON oda-vissza pontos");

        audioopt::AudioOptions bad;
        bad.systemCaptureDevice = "bad\x01name";
        audioopt::sanitize(bad);
        CHECK(bad.systemCaptureDevice.empty(), "sanitize elutasítja a vezérlőkarakteres eszköznevet");

        // A kábel mintavétele (Windows): alap 44,1 kHz, JSON oda-vissza, ismeretlen érték vissza az alapra
        CHECK(audioopt::AudioOptions{}.systemCableRate == 44100, "a kábel alapmintavétele 44,1 kHz");
        audioopt::AudioOptions cr;
        cr.systemCableRate = 48000;
        json::Value cj;
        const bool crParsed = json::parse(audioopt::toJson(cr), cj);
        const audioopt::AudioOptions cr2 = audioopt::fromJson(cj);
        CHECK(crParsed && cr2.systemCableRate == 48000 && cr2 == cr, "systemCableRate JSON oda-vissza pontos");
        CHECK(cr2 != audioopt::AudioOptions{}, "a kábel mintavételének változása beállításváltozás");
        cr.systemCableRate = 50000;
        audioopt::sanitize(cr);
        CHECK(cr.systemCableRate == 44100, "sanitize: ismeretlen kábelmintavétel helyett 44,1 kHz");
        json::Value old;
        CHECK(json::parse("{\"upsampleSystemAudio\":true}", old) && audioopt::fromJson(old).systemCableRate == 44100,
              "régi audio.json (mező nélkül): 44,1 kHz marad");

        CHECK(isVirtualCableName("CABLE Input (VB-Audio Virtual Cable)"), "VB-Audio kábel felismerve");
        CHECK(isVirtualCableName("BlackHole 2ch"), "BlackHole felismerve");
        CHECK(isVirtualCableName("VoiceMeeter Input"), "VoiceMeeter felismerve");
        CHECK(!isVirtualCableName("Focusrite Scarlett 2i2 USB"), "valódi USB DAC nem virtuális kábel");
    }

    std::printf("[L2] Élő híd minőség: libsoxr + Aqulify FFT64 (50 / 25 / 0 fázis)\n");
    {
        struct Case { int eng; double phase; uint32_t sr; uint32_t dr; const char* name; };
        const Case cases[] = {
            {0, 25.0, 44100,  96000, "libsoxr köztes 44,1 -> 96 kHz"},
            {1, 50.0, 44100,  96000, "Aqulify FFT64 lineáris 44,1 -> 96 kHz"},
            {1, 25.0, 44100,  96000, "Aqulify FFT64 köztes 44,1 -> 96 kHz"},
            {1,  0.0, 44100,  96000, "Aqulify FFT64 minimum 44,1 -> 96 kHz"},
            {1, 50.0, 48000, 192000, "Aqulify FFT64 lineáris 48 -> 192 kHz"},
        };
        for (const auto& tc : cases) {
            audioopt::AudioOptions o;
            o.upsampleEngine = tc.eng;
            o.upsamplePhase = tc.phase;
            o.upsamplePassbandEnd = 0.95;
            o.upsampleStopbandBegin = 1.00;
            o.upsamplePrecision = 28;
            o.upsampleHeadroomDb = 0.0f;

            LiveUpsampleBridge br;
            CHECK(br.configure(tc.sr, tc.dr, o, nullptr, /*enableDriftControl=*/false), tc.name);

            // 1,5 másodperc 10 kHz sztereó szinusz szinkron léptetéssel (0 drift)
            const size_t totalIn = static_cast<size_t>(tc.sr) * 3 / 2;
            const size_t blkIn = 512;
            const size_t blkOut = static_cast<size_t>(std::llround(static_cast<double>(blkIn) * tc.dr / tc.sr));
            std::vector<float> inBlk(blkIn * 2), outBlk(blkOut * 2), allOut;
            allOut.reserve(static_cast<size_t>(tc.dr) * 2 * 2);

            size_t inPos = 0;
            while (inPos < totalIn) {
                const size_t n = std::min(blkIn, totalIn - inPos);
                for (size_t i = 0; i < n; ++i) {
                    const float v = 0.5f * std::sin(2.0f * static_cast<float>(kPi) * 10000.0f *
                                                    static_cast<float>(inPos + i) / static_cast<float>(tc.sr));
                    inBlk[2 * i] = v;
                    inBlk[2 * i + 1] = -v;
                }
                br.pushInput(inBlk.data(), n);
                while (br.stepOnce()) {}
                if (br.outAvailableFrames() >= br.targetFillFrames()) {
                    const size_t got = br.pullOutput(outBlk.data(), blkOut);
                    allOut.insert(allOut.end(), outBlk.begin(), outBlk.begin() + static_cast<std::ptrdiff_t>(got * 2));
                }
                inPos += n;
            }
            while (br.outAvailableFrames() >= blkOut) {
                const size_t got = br.pullOutput(outBlk.data(), blkOut);
                allOut.insert(allOut.end(), outBlk.begin(), outBlk.begin() + static_cast<std::ptrdiff_t>(got * 2));
            }

            const size_t totalOut = allOut.size() / 2;
            const size_t measLen = std::min<size_t>(32768, totalOut / 2);
            const size_t measStart = totalOut > measLen + 8192 ? (totalOut - measLen - 4096) : 0;
            const double a10 = toneAmp(allOut, 0, measStart, measLen, 10000.0, tc.dr);
            const double imgFreq = static_cast<double>(tc.sr) - 10000.0;  // első tükörkép (34,1 / 38 kHz)
            const double aImg = toneAmp(allOut, 0, measStart, measLen, imgFreq, tc.dr);
            const BridgeStatus st = br.status();
            std::printf("         %s: 10 kHz=%.4f dB, tükörkép (%.1f kHz)=%.1f dB, underrun=%llu, overrun=%llu\n",
                        tc.name, db(a10 / 0.5), imgFreq / 1000.0, db(aImg / 0.5),
                        static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.overruns));
            CHECK(totalOut > tc.dr && std::abs(db(a10 / 0.5)) <= 0.03 && db(aImg / 0.5) <= -120.0 &&
                  st.underruns == 0 && st.overruns == 0,
                  "átvitel ±0,03 dB, tükörkép ≤ −120 dB, 0 underrun és 0 overrun");
        }
    }

    std::printf("[L3] Órajel-drift stresszteszt (+40 ppm és −40 ppm, 30 s szimulált folyam)\n");
    {
        for (double driftPpm : {+40.0, -40.0}) {
            audioopt::AudioOptions o;
            o.upsampleEngine = 0;  // libsoxr (és külön teszt FFT64-gyel alább)
            o.upsamplePhase = 25.0;
            o.upsampleHeadroomDb = 0.0f;

            const uint32_t sr = 48000, dr = 96000;
            LiveUpsampleBridge br;
            CHECK(br.configure(sr, dr, o, nullptr, /*enableDriftControl=*/true), "drift bridge configure");

            // 30 másodperc szimuláció: a kimenet pontosan dr, a bemenet (1 + driftPpm*1e-6) * sr ütemben érkezik!
            const double ratioInPerOutTick = (static_cast<double>(sr) / static_cast<double>(dr)) * (1.0 + driftPpm * 1e-6);
            const size_t outTick = 480;  // 5 ms-os DAC callback-ek
            const size_t totalTicks = 6000;  // 30 s
            double inAcc = 0.0;
            uint64_t inSampleIdx = 0;
            std::vector<float> inBlk, outBlk(outTick * 2), tailOut;
            tailOut.reserve(65536 * 2);

            for (size_t tick = 0; tick < totalTicks; ++tick) {
                inAcc += static_cast<double>(outTick) * ratioInPerOutTick;
                const size_t nIn = static_cast<size_t>(inAcc);
                inAcc -= static_cast<double>(nIn);
                inBlk.resize(nIn * 2);
                for (size_t i = 0; i < nIn; ++i) {
                    const float v = 0.5f * std::sin(2.0f * static_cast<float>(kPi) * 1000.0f *
                                                    static_cast<float>(inSampleIdx++) / static_cast<float>(sr));
                    inBlk[2 * i] = v;
                    inBlk[2 * i + 1] = v;
                }
                br.pushInput(inBlk.data(), nIn);
                while (br.stepOnce()) {}
                br.pullOutput(outBlk.data(), outTick);
                if (tick >= totalTicks - 200) {
                    tailOut.insert(tailOut.end(), outBlk.begin(), outBlk.end());
                }
            }

            const BridgeStatus st = br.status();
            const double a1k = toneAmp(tailOut, 0, 0, 32768, 1000.0, dr);
            std::printf("         drift=%+.0f ppm: szabályzott drift=%+.1f ppm, puffer=%.1f ms, 1 kHz=%.4f dB, underrun=%llu, overrun=%llu\n",
                        driftPpm, st.driftPpm, st.latencyMs, db(a1k / 0.5),
                        static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.overruns));
            CHECK(st.underruns == 0 && st.overruns == 0 && std::abs(st.driftPpm - driftPpm) <= 20.0 &&
                  std::abs(db(a1k / 0.5)) <= 0.05,
                  "30 s ±40 ppm órajel-eltérés: 0 underrun, 0 overrun, stabil követés és tiszta 1 kHz jel");
        }

        // Ugyanez Aqulify FFT64 motorral is (+35 ppm, 15 s)
        {
            audioopt::AudioOptions o;
            o.upsampleEngine = 1;
            o.upsamplePhase = 50.0;
            o.upsampleHeadroomDb = 0.0f;
            const uint32_t sr = 48000, dr = 96000;
            LiveUpsampleBridge br;
            br.configure(sr, dr, o, nullptr, true);
            const double ratioInPerOutTick = (static_cast<double>(sr) / static_cast<double>(dr)) * (1.0 + 35.0e-6);
            const size_t outTick = 480;
            double inAcc = 0.0;
            std::vector<float> inBlk, outBlk(outTick * 2);
            for (size_t tick = 0; tick < 3000; ++tick) {
                inAcc += static_cast<double>(outTick) * ratioInPerOutTick;
                const size_t nIn = static_cast<size_t>(inAcc);
                inAcc -= static_cast<double>(nIn);
                inBlk.assign(nIn * 2, 0.1f);
                br.pushInput(inBlk.data(), nIn);
                while (br.stepOnce()) {}
                br.pullOutput(outBlk.data(), outTick);
            }
            const BridgeStatus st = br.status();
            std::printf("         FFT64 drift=+35 ppm (15 s): szabályzott=%.1f ppm, underrun=%llu, overrun=%llu\n",
                        st.driftPpm, static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.overruns));
            CHECK(st.underruns == 0 && st.overruns == 0 && st.prefilled,
                  "Aqulify FFT64 +35 ppm drift (15 s): 0 underrun és 0 overrun");
        }
    }

    std::printf("[L4] Valós idejű foglalásmentesség (pushInput és pullOutput = 0 heap allokáció)\n");
    {
        audioopt::AudioOptions o;
        o.upsampleEngine = 1;
        o.upsamplePhase = 25.0;
        LiveUpsampleBridge br;
        br.configure(44100, 96000, o, nullptr, true);

        std::vector<float> inBlk(512 * 2, 0.25f), outBlk(1024 * 2, 0.0f);
        // Bemelegítés
        for (int i = 0; i < 40; ++i) {
            br.pushInput(inBlk.data(), 512);
            while (br.stepOnce()) {}
        }

        g_allocCount.store(0, std::memory_order_relaxed);
        g_trackAlloc.store(true, std::memory_order_release);
        for (int i = 0; i < 50; ++i) {
            br.pushInput(inBlk.data(), 512);
            br.pullOutput(outBlk.data(), 512);
        }
        g_trackAlloc.store(false, std::memory_order_release);
        const uint64_t allocs = g_allocCount.load(std::memory_order_relaxed);
        std::printf("         100 RT hívás alatt mért heap allokációk: %llu\n", static_cast<unsigned long long>(allocs));
        CHECK(allocs == 0, "pushInput() és pullOutput() 0 dinamikus memóriafoglalással fut");
    }

    std::printf("[L5] Aszinkron munkaszál, DSP-visszahívás és rátaváltás (44,1 -> 48 kHz)\n");
    {
        std::atomic<uint32_t> dspSeenRate{0};
        std::atomic<uint64_t> dspFrames{0};
        audioopt::AudioOptions o;
        o.upsampleEngine = 1;
        o.upsamplePhase = 50.0;
        o.upsampleHeadroomDb = 0.0f;

        LiveUpsampleBridge br;
        auto dspCb = [&](float* st, size_t n, uint32_t rate) {
            dspSeenRate.store(rate, std::memory_order_relaxed);
            dspFrames.fetch_add(n, std::memory_order_relaxed);
            for (size_t i = 0; i < n * 2; ++i) st[i] *= 0.5f;  // -6 dB próba DSP
        };

        CHECK(br.configure(44100, 88200, o, dspCb, true) && br.start(), "aszinkron híd indítása (44,1 -> 88,2 kHz)");
        std::vector<float> inBlk(1024 * 2, 0.4f), outBlk(1024 * 2, 0.0f);
        for (int i = 0; i < 40; ++i) {
            br.pushInput(inBlk.data(), 1024);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        for (int i = 0; i < 100 && !br.status().prefilled; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const size_t got = br.pullOutput(outBlk.data(), 1024);
        CHECK(got == 1024 && dspSeenRate.load() == 88200 && dspFrames.load() > 10000,
              "aszinkron munkaszál: 88,2 kHz DSP visszahívás és sikeres pullOutput");

        // Rátaváltás futás közben (44,1 -> 48 kHz bemenet, 96 kHz cél)
        dspSeenRate.store(0);
        CHECK(br.configure(48000, 96000, o, dspCb, true) && br.start(), "újrakonfigurálás 48 -> 96 kHz");
        for (int i = 0; i < 40; ++i) {
            br.pushInput(inBlk.data(), 1024);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        for (int i = 0; i < 100 && !br.status().prefilled; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const size_t got2 = br.pullOutput(outBlk.data(), 1024);
        br.stop();
        CHECK(got2 == 1024 && dspSeenRate.load() == 96000 && !br.isRunning(),
              "rátaváltás után 96 kHz DSP aktív és stop() szálbiztosan leállt");
    }

    std::printf("[L6] Párhuzamos stresszteszt: configure() + status() + pushInput() + pullOutput() egyidejűleg\n");
    {
        LiveUpsampleBridge br;
        audioopt::AudioOptions initOpt;
        initOpt.upsampleEngine = 0;
        initOpt.upsamplePhase = 25.0;
        CHECK(br.configure(44100, 96000, initOpt, nullptr, true) && br.start(), "stresszteszt: híd indul");

        std::atomic<bool> stopFlag{false};
        std::atomic<uint64_t> statusReads{0};
        std::atomic<uint64_t> badStatus{0};

        std::thread tCap([&] {
            std::vector<float> blk(512 * 2, 0.2f);
            while (!stopFlag.load(std::memory_order_relaxed)) {
                br.pushInput(blk.data(), 512);
                std::this_thread::sleep_for(std::chrono::microseconds(300));
            }
        });
        std::thread tPlay([&] {
            std::vector<float> blk(512 * 2, 0.0f);
            while (!stopFlag.load(std::memory_order_relaxed)) {
                br.pullOutput(blk.data(), 512);
                std::this_thread::sleep_for(std::chrono::microseconds(300));
            }
        });
        std::thread tStatus([&] {
            while (!stopFlag.load(std::memory_order_relaxed)) {
                const BridgeStatus st = br.status();
                statusReads.fetch_add(1, std::memory_order_relaxed);
                if (std::isnan(st.latencyMs) || std::isnan(st.driftPpm)) {
                    badStatus.fetch_add(1, std::memory_order_relaxed);
                }
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
        });

        // Fő szál: gyors paraméter- és motorváltások (csúszkahúzás szimulációja, beleértve a #40-es stopband=1.15174 értéket)
        // Legalább 16 átállítás, és addig folytatja, amíg közben elég állapotlekérdezés fut le: a Windows altatása durva (akár
        // 15 ms), ott 16 átállítás alatt csak 26-29 fér bele
        int cfgOk = 0, cfgs = 0;
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        for (int i = 0; i < 16 || (statusReads.load() <= 100 && std::chrono::steady_clock::now() < limit); ++i) {
            ++cfgs;
            audioopt::AudioOptions o;
            o.upsampleEngine = (i % 2 == 0) ? 0 : 1;
            o.upsamplePhase = (i % 3 == 0) ? 50.0 : 25.0;
            o.upsamplePassbandEnd = 0.95;
            o.upsampleStopbandBegin = (i % 16 == 5) ? 1.15174 : (1.00 + 0.03 * (i % 5));
            if (br.configure((i % 2 == 0) ? 44100 : 48000, 96000, o, nullptr, true) && br.start()) ++cfgOk;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        stopFlag.store(true, std::memory_order_release);
        tCap.join();
        tPlay.join();
        tStatus.join();
        br.stop();
        std::printf("         újrakonfigurálások: %d/%d, párhuzamos status() hívások: %llu, hibás: %llu\n",
                    cfgOk, cfgs, static_cast<unsigned long long>(statusReads.load()),
                    static_cast<unsigned long long>(badStatus.load()));
        CHECK(cfgOk == cfgs && cfgs >= 16 && statusReads.load() > 100 && badStatus.load() == 0 && !br.isRunning(),
              "párhuzamos configure/status/push/pull: összeomlás és NaN nélkül lefutott");
    }

    std::printf("[L7] Referencia libsoxr (32 bit / 99,7%%) és Aqulify FFT-DD: 44,1 -> 96 kHz, 0 alulcsordulás\n");
    {
        struct SharpCase { int eng; const char* name; };
        const SharpCase cases[] = {
            {0, "libsoxr Referencia (32 bit / 99,7%) 44,1 -> 96 kHz"},
            {2, "Aqulify FFT-DD 44,1 -> 96 kHz"},
        };
        for (const auto& tc : cases) {
            audioopt::AudioOptions o;
            o.upsampleEngine = tc.eng;
            if (tc.eng == 0) {
                audioopt::applyUpsamplePreset(o, audioopt::kUpsamplePresetReference);
            } else {
                o.upsamplePhase = 25.0;
                o.upsamplePassbandEnd = 0.95;
                o.upsampleStopbandBegin = 1.00;
                o.upsamplePrecision = 28;
            }
            o.upsampleHeadroomDb = 0.0f;

            const uint32_t sr = 44100, dr = 96000;
            LiveUpsampleBridge br;
            CHECK(br.configure(sr, dr, o, nullptr, /*enableDriftControl=*/true), tc.name);

            // Valósághű aszinkron PipeWire ütemezés: Dummy-Driver 1024@44.1k (23,22 ms), DAC 2048@96k (21,33 ms)
            const double dtCap = 1024.0 / static_cast<double>(sr);
            const double dtPlay = 2048.0 / static_cast<double>(dr);
            double tCap = dtCap, tPlay = dtPlay;
            const double durSec = 4.0;
            uint64_t inIdx = 0;
            std::vector<float> inBlk(1024 * 2), outBlk(2048 * 2), tailOut;
            tailOut.reserve(65536 * 2);
            double maxAbsDrift = 0.0;

            while (tCap <= durSec || tPlay <= durSec) {
                if (tCap <= tPlay) {
                    for (size_t i = 0; i < 1024; ++i) {
                        const float v = static_cast<float>(0.5 * std::sin(2.0 * kPi * 10000.0 *
                                                        static_cast<double>(inIdx++) / static_cast<double>(sr)));
                        inBlk[2 * i] = v;
                        inBlk[2 * i + 1] = -v;
                    }
                    br.pushInput(inBlk.data(), 1024);
                    while (br.stepOnce()) {}
                    tCap += dtCap;
                } else {
                    br.pullOutput(outBlk.data(), 2048);
                    const double dppm = std::abs(br.status().driftPpm);
                    if (dppm > maxAbsDrift) maxAbsDrift = dppm;
                    if (tPlay >= durSec - 0.8) {
                        tailOut.insert(tailOut.end(), outBlk.begin(), outBlk.end());
                    }
                    tPlay += dtPlay;
                }
            }
            const BridgeStatus st = br.status();
            const size_t measLen = std::min<size_t>(32768, tailOut.size() / 2);
            // A finom drift-szabályzó (±100 ppm = ±1 Hz @ 10 kHz) miatt a pontos csúcsot ±2 Hz-en belül keressük
            double a10 = 0.0;
            for (int k = -20; k <= 20; ++k) {
                const double f = 10000.0 + 0.1 * static_cast<double>(k);
                a10 = std::max(a10, toneAmp(tailOut, 0, 0, measLen, f, dr));
            }
            const double aImg = toneAmp(tailOut, 0, 0, measLen, static_cast<double>(sr) - 10000.0, dr);
            std::printf("         %s: 10 kHz=%.4f dB, tükörkép=%.1f dB, max|drift|=%.1f ppm, und=%llu, ovr=%llu\n",
                        tc.name, db(a10 / 0.5), db(aImg / 0.5), maxAbsDrift,
                        static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.overruns));
            CHECK(st.prefilled && st.underruns == 0 && st.overruns == 0 &&
                  std::abs(db(a10 / 0.5)) <= 0.08 && db(aImg / 0.5) <= -110.0 && maxAbsDrift < 120.0,
                  "0 alulcsordulás, 0 túlcsordulás, tiszta spektrum és nincs ±500 ppm drift-ütközés");
        }
    }

    std::printf("[L8] Aszinkron kvantum-lebegés (1024@44,1k vs 2048@96k, 10 s, 0 ppm valós drift)\n");
    {
        audioopt::AudioOptions o;
        o.upsampleEngine = 0;
        o.upsamplePhase = 25.0;
        o.upsampleHeadroomDb = 0.0f;
        const uint32_t sr = 44100, dr = 96000;
        LiveUpsampleBridge br;
        CHECK(br.configure(sr, dr, o, nullptr, /*enableDriftControl=*/true), "kvantum-lebegés configure");

        const double dtCap = 1024.0 / static_cast<double>(sr);
        const double dtPlay = 2048.0 / static_cast<double>(dr);
        double tCap = dtCap, tPlay = dtPlay;
        uint64_t inIdx = 0;
        std::vector<float> inBlk(1024 * 2), outBlk(2048 * 2);
        double maxAbsDrift = 0.0;
        while (tCap <= 10.0 || tPlay <= 10.0) {
            if (tCap <= tPlay) {
                for (size_t i = 0; i < 1024; ++i) {
                    const float v = 0.4f * std::sin(2.0f * static_cast<float>(kPi) * 1000.0f *
                                                    static_cast<float>(inIdx++) / static_cast<float>(sr));
                    inBlk[2 * i] = v;
                    inBlk[2 * i + 1] = v;
                }
                br.pushInput(inBlk.data(), 1024);
                while (br.stepOnce()) {}
                tCap += dtCap;
            } else {
                br.pullOutput(outBlk.data(), 2048);
                maxAbsDrift = std::max(maxAbsDrift, std::abs(br.status().driftPpm));
                tPlay += dtPlay;
            }
        }
        const BridgeStatus st = br.status();
        std::printf("         10 s 44,1->96 kHz: max|drift|=%.1f ppm, végső=%.1f ppm, und=%llu, ovr=%llu\n",
                    maxAbsDrift, st.driftPpm,
                    static_cast<unsigned long long>(st.underruns), static_cast<unsigned long long>(st.overruns));
        CHECK(st.underruns == 0 && st.overruns == 0 && maxAbsDrift < 80.0 && std::abs(st.driftPpm) < 40.0,
              "nem egész arányú kvantum-lebegésnél a PI szabályzó nyugodt marad (< 80 ppm, nem ±500 ppm)");

        // MicroDriftCompensator: 1:1 átengedés -> ±50 ppm átmenet kattanásmentessége (10 kHz @ 96 kHz)
        for (double drSign : { +50e-6, -50e-6 }) {
            MicroDriftCompensator mc;
            std::vector<float> a(2048 * 2), b(2048 * 2), out1, out2;
            for (size_t i = 0; i < 4096; ++i) {
                const float v = static_cast<float>(0.5 * std::sin(2.0 * kPi * 10000.0 * static_cast<double>(i) / 96000.0));
                if (i < 2048) { a[2 * i] = v; a[2 * i + 1] = -v; }
                else          { b[2 * (i - 2048)] = v; b[2 * (i - 2048) + 1] = -v; }
            }
            mc.process(a.data(), 2048, 0.0, out1);
            mc.process(b.data(), 2048, drSign, out2);
            // A határmenti lépésnek pontosan 1 minta (2*pi*10000/96000 rad) fázislépéshez közelinek kell lennie
            const double expected = 0.5 * std::sin(2.0 * kPi * 10000.0 * (2048.0 + drSign) / 96000.0);
            const double err = (!out2.empty()) ? std::abs(static_cast<double>(out2[0]) - expected) : 1.0;
            CHECK(out1.size() == 2048 * 2 && out2.size() >= 2040 * 2 && err < 1e-3,
                  drSign > 0 ? "MicroDriftCompensator: 0 -> +50 ppm kattanásmentes átmenet"
                             : "MicroDriftCompensator: 0 -> -50 ppm kattanásmentes átmenet");
        }
    }

    std::printf("[L9] Forráscsere ugyanazon a rátán (reprime): a rés után újra előtölt, nem fut üres pufferrel\n");
    {
        audioopt::AudioOptions o;
        o.upsampleEngine = 0;
        o.upsampleHeadroomDb = 0.0f;
        const uint32_t sr = 44100, dr = 88200;
        LiveUpsampleBridge br;
        CHECK(br.configure(sr, dr, o, nullptr, /*enableDriftControl=*/false), "reprime: configure");
        std::vector<float> inBlk(1024 * 2, 0.25f), outBlk(512 * 2);
        auto feed = [&](int blocks) {
            for (int b = 0; b < blocks; ++b) {
                br.pushInput(inBlk.data(), 1024);
                while (br.stepOnce()) {}
            }
        };
        feed(40);   // ~0,93 s bemenet: bőven az előtöltés fölött
        const size_t first = br.pullOutput(outBlk.data(), 512);
        CHECK(first == 512 && br.status().prefilled, "a híd szól (előtöltve)");
        // A régi forrás utolsó mintái elszólnak (a csere pillanatában a kimeneti puffer kiürül)
        while (br.outAvailableFrames() > 0) br.pullOutput(outBlk.data(), std::min<size_t>(512, br.outAvailableFrames()));
        br.reprime();
        const uint64_t undBefore = br.status().underruns;
        // A csere alatt nincs bemenet: a kimenet csendet ad, és nem számol alulcsordulást (újra az előtöltést várja)
        const size_t during = br.pullOutput(outBlk.data(), 512);
        bool silent = true;
        for (float v : outBlk) silent = silent && v == 0.0f;
        CHECK(during == 0 && silent && !br.status().prefilled && br.status().underruns == undBefore,
              "reprime után a rés alatt csend, alulcsordulás nélkül");
        feed(40);   // az új forrás bemenete
        const size_t after = br.pullOutput(outBlk.data(), 512);
        CHECK(after == 512 && br.status().prefilled && br.status().underruns == undBefore,
              "az új forrás bemenetével újra előtöltve szól tovább");
    }

    std::printf("[L9b] Csend a bemeneten (reprimeIfInputIdle): a szünet után teljes tartalékkal, alulcsordulás nélkül\n");
    for (const bool guard : { false, true }) {
        audioopt::AudioOptions o;
        LiveUpsampleBridge br;
        CHECK(br.configure(48000, 96000, o), "L9b: configure");
        std::vector<float> inBlk(512 * 2, 0.1f), outBlk(1024 * 2);
        const int64_t tickNs = 512LL * 1000000000LL / 48000;
        int64_t now = 0, lastIn = 0;
        bool early = false;
        auto tick = [&](bool sound) {   // 10,7 ms: a rögzítés csak hang mellett jön, a kimenet mindig jár
            now += tickNs;
            if (sound) {
                br.pushInput(inBlk.data(), 512);
                lastIn = now;
            }
            if (guard && br.reprimeIfInputIdle(now - lastIn) && now - lastIn < LiveUpsampleBridge::kInputIdleNs) early = true;
            br.pullOutput(outBlk.data(), 1024);
            while (br.stepOnce()) {}
        };
        for (int k = 0; k < 28; ++k) tick(true);     // 0,3 s hang
        const double fullMs = br.status().latencyMs;
        for (int k = 0; k < 750; ++k) tick(false);   // 8 s csend
        const uint64_t und = br.status().underruns;
        for (int k = 0; k < 400; ++k) tick(true);    // 4,3 s hang
        const double afterMs = br.status().latencyMs;
        std::printf("         védelem %d: tartalék %.0f ms -> szünet után %.0f ms, alulcsordulás utána %llu keret\n", guard ? 1 : 0,
                    fullMs, afterMs, static_cast<unsigned long long>(br.status().underruns - und));
        if (guard) {
            CHECK(!early && afterMs >= fullMs - 15.0, "L9b: a szünet után ugyanakkora a tartalék, mint előtte");
            CHECK(br.status().underruns == und, "L9b: a folytatás után nincs alulcsordulás");
            CHECK(!br.reprimeIfInputIdle(LiveUpsampleBridge::kInputIdleNs - 1) && br.status().prefilled, "L9b: 200 ms alatt nem lép");
            CHECK(!br.reprimeIfInputIdle(LiveUpsampleBridge::kInputIdleNs) && br.status().prefilled,
                  "L9b: amíg a szünet előtti hang szól, nem lép (nem vész el hang)");
        } else {
            CHECK(afterMs < fullMs - 15.0, "L9b: védelem nélkül a híd kisebb tartalékkal futna tovább (a hiba)");
        }
    }

    std::printf("[L10] Halmozott T2 számlálók (lagUnderrunFrames, inputOverrunFrames, inFrames), configure() megőrzés és CPU-mérő\n");
    {
        audioopt::AudioOptions o;
        o.upsampleEngine = 0;
        o.upsamplePrecision = 24;
        o.upsampleThreads = 2;
        o.upsampleHeadroomDb = 0.0f;
        const uint32_t sr = 48000, dr = 96000;
        LiveUpsampleBridge br;
        CHECK(br.configure(sr, dr, o, nullptr, /*enableDriftControl=*/false), "L10: configure");

        std::vector<float> inBlk(1024 * 2, 0.2f), outBlk(512 * 2, 0.0f);
        // 1. Előtöltés és kiürítés üres bemenettel: sima alulcsordulásnál lagUnderrunFrames NEM nő
        for (int b = 0; b < 16; ++b) {
            br.pushInput(inBlk.data(), 1024);
            while (br.stepOnce()) {}
        }
        CHECK(br.pullOutput(outBlk.data(), 512) == 512 && br.status().prefilled, "L10: előtöltve szól");
        while (br.outAvailableFrames() > 0) {
            br.pullOutput(outBlk.data(), std::min<size_t>(512, br.outAvailableFrames()));
        }
        CHECK(br.inAvailableFrames() == 0, "L10: bemeneti gyűrű üres");
        const auto cEmptyBefore = br.loadCountersSnapshot();
        br.pullOutput(outBlk.data(), 512);
        const auto cEmptyAfter = br.loadCountersSnapshot();
        CHECK(br.status().underruns >= 512 && cEmptyAfter.lagUnderrunFrames == cEmptyBefore.lagUnderrunFrames,
              "L10: kiürült bemenetnél underruns nő, de T2 lagUnderrunFrames nem nő");

        // 2. Késleltetett stepOnce várakozó bemenettel (>= kWorkChunk = 1024) -> lagUnderrunFrames nő
        br.pushInput(inBlk.data(), 1024);
        br.pushInput(inBlk.data(), 1024);
        CHECK(br.inAvailableFrames() >= 1024, "L10: bemeneti gyűrűben >= 1024 keret vár");
        br.pullOutput(outBlk.data(), 512);
        const auto cLag = br.loadCountersSnapshot();
        CHECK(cLag.lagUnderrunFrames == cEmptyAfter.lagUnderrunFrames + 512,
              "L10: várakozó bemenettel + késleltetett stepOnce mellett lagUnderrunFrames +512");
        CHECK(cLag.inFrames >= 18 * 1024, "L10: inFrames halmozódott");

        // 3. Szabad kimeneti gyűrű + futó kimenet mellett bemeneti túlcsordulás -> inputOverrunFrames nő
        const auto cBeforeFreeOv = br.loadCountersSnapshot();
        for (int b = 0; b < 70; ++b) br.pushInput(inBlk.data(), 1024); // > 65536 -> túlcsordul
        const auto cAfterFreeOv = br.loadCountersSnapshot();
        CHECK(br.status().overruns > 0 && cAfterFreeOv.inputOverrunFrames > cBeforeFreeOv.inputOverrunFrames,
              "L10: szabad kimeneti gyűrű mellett bemeneti túlcsordulás növeli inputOverrunFrames-t");

        // 4. Teli kimeneti gyűrűnél (freeSpace < minOutFreeFrames) a bemeneti túlcsordulás NEM növeli inputOverrunFrames-t
        while (br.stepOnce()) {}
        for (int b = 0; b < 200; ++b) {
            br.pushInput(inBlk.data(), 1024);
            while (br.stepOnce()) {}
            if (br.outAvailableFrames() > 262144 - 16384) break;
        }
        CHECK(br.outAvailableFrames() > 262144 - 16384, "L10: kimeneti gyűrű megtelt (freeSpace < minOutFreeFrames)");
        const uint64_t legacyOvBefore = br.status().overruns;
        const auto cFullBefore = br.loadCountersSnapshot();
        for (int b = 0; b < 75; ++b) br.pushInput(inBlk.data(), 1024); // inRing megtelik és túlcsordul
        const auto cFullAfter = br.loadCountersSnapshot();
        CHECK(br.status().overruns > legacyOvBefore &&
              cFullAfter.inputOverrunFrames == cFullBefore.inputOverrunFrames,
              "L10: teli kimeneti gyűrűnél a bemeneti túlcsordulás nem növeli inputOverrunFrames-t");

        // 5. configure() után a halmozott számlálók megmaradnak, míg a régi status() számlálók 0-ra állnak
        const auto beforeReconf = br.loadCountersSnapshot();
        CHECK(br.configure(sr, dr, o, nullptr, /*enableDriftControl=*/false), "L10: második configure");
        const auto afterReconf = br.loadCountersSnapshot();
        CHECK(br.status().underruns == 0 && br.status().overruns == 0,
              "L10: configure() után a régi status().underruns/overruns 0 marad (kompatibilitás)");
        CHECK(afterReconf.lagUnderrunFrames == beforeReconf.lagUnderrunFrames &&
              afterReconf.inputOverrunFrames == beforeReconf.inputOverrunFrames &&
              afterReconf.inFrames == beforeReconf.inFrames,
              "L10: configure() után a halmozott T2 számlálók megmaradnak");

        // 6. Híd CPU-mérő (Linux/macOS: főszál + 2 szálas segédszál)
        const auto cpu0 = br.bridgePairCpuSnapshot();
        for (int b = 0; b < 12; ++b) {
            br.pushInput(inBlk.data(), 1024);
            while (br.stepOnce()) {}
        }
        const auto cpu1 = br.bridgePairCpuSnapshot();
        const auto ratio = load::computeCpuRatio(cpu0, cpu1);
#if defined(_WIN32)
        CHECK(!ratio.valid, "L10: Windowson kalibráció nélkül a szál-CPU-óra nem mér -> valid == false");
#else
        CHECK(ratio.valid && ratio.audioTimeNs > 0 && ratio.cpuTimeNs > 0 &&
              cpu1.worker.cpuTimeNs > cpu0.worker.cpuTimeNs,
              "L10: híd CPU-mérő aktív főszálon és 2 szálas segédszálon");
#endif
    }

    std::printf("\n[L11] A Legjobb fokozat szűrője a rendszerhangon\n");
    {
        ParamData p{};
        audioopt::AudioOptions best;
        liveq::applyTierWithUpsample(p, best, liveq::kTierBest);
        const audioopt::AudioOptions live = liveq::liveUpsampleOptions(best, p.qualityTier, true);
        const audioopt::AudioOptions before;   // a javítás előtti Legjobb: köztes értékek
        double pfLive = 0.0, pfBest = 0.0, pfBefore = 0.0;
        const double dLive = impulseDelayMs(44100, 176400, live, &pfLive);
        const double dBest = impulseDelayMs(44100, 176400, best, &pfBest);
        const double dBefore = impulseDelayMs(44100, 176400, before, &pfBefore);
        std::printf("  44,1 -> 176,4 kHz, előtöltés / valódi késés: híd %.0f / %.0f ms, Referencia %.0f / %.0f ms, javítás előtt %.0f / %.0f ms\n",
                    pfLive, dLive, pfBest, dBest, pfBefore, dBefore);
        CHECK(pfLive < 95.0 && pfLive <= pfBefore, "L11: a híd előtöltése a Legjobb fokozatban sem nő (kb. 90 ms)");
        CHECK(dLive > 0.0 && dLive <= dBefore + 1.0, "L11: a rendszerhang valódi késése nem nagyobb, mint a javítás előtt");
        CHECK(pfBest > 500.0 && dBest > 500.0, "L11: a hosszú szűrő a hídon fél másodpercnél többet késne (ezért nem azt kapja)");
    }

    if (g_fail == 0) std::printf("\nMINDEN LIVE BRIDGE TESZT SIKERES (0 hiba)\n");
    else std::printf("\n%d HIBA: SIKERTELEN\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
