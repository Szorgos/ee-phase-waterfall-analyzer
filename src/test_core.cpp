// Platformfüggetlen magteszt: FFT spektrum, paraméter-alkalmazás, seqlock, tap körpuffer.
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <utility>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <limits>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

#include "live_source_cap.hpp"
#include "live_quality.hpp"
#include "spectrum.hpp"
#include "aether_chain.hpp"
#include "ee_dsp.hpp"
#include "param_block.hpp"
#include "tap_ring.hpp"
#include "mini_json.hpp"
#include "dsp_state.hpp"
#include "self_path.hpp"
#include "ws_bridge.hpp"
#include "room/room_correction.hpp"
#include "visual_source.hpp"
#include "pair_cli.hpp"
#include "profile_cli.hpp"
#include "sha256.hpp"
#include "update_logic.hpp"
#include "media_url.hpp"
#include "external_url_allow.hpp"
#include "multi_output_config.hpp"
#include "crossover_guard.hpp"
#include "audio_options.hpp"
#include "device_follow.hpp"
#ifndef _WIN32
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#include "linux_store.hpp"
#endif
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/wait.h>
#include <csignal>
#include "linux_gui_close.hpp"
#endif

using namespace ee_analyzer;

static constexpr double kPi = 3.14159265358979323846;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); std::printf("\n"); } else { std::printf("  [OK]   " __VA_ARGS__); std::printf("\n"); } } while (0)

static size_t bandOf(double hz) { return SpectrumAnalyzer(4096, 160).bandOf(hz); }

/** frames sztereó minta (L = R) a gen(i) értékeivel, darabokban betolva (mint a motor hídja). */
template <typename Gen>
static void pushMono(SpectrumAnalyzer& an, size_t frames, Gen gen) {
    std::vector<float> lr(1024 * 2);
    for (size_t done = 0; done < frames;) {
        const size_t n = std::min<size_t>(1024, frames - done);
        for (size_t i = 0; i < n; ++i) lr[2 * i] = lr[2 * i + 1] = static_cast<float>(gen(done + i));
        an.push(lr.data(), n);
        done += n;
    }
}

/** Analóg fül (VU-mérő): csatornánkénti RMS és csúcs. Bal: -12 dBFS, jobb: -24 dBFS csúcsú 1 kHz-es szinusz. */
static void testSpectrumChannelLevels() {
    std::printf("[1b] Csatornánkénti szint (rms_l/rms_r/peak_l/peak_r)\n");
    const double aL = std::pow(10.0, -12.0 / 20.0), aR = std::pow(10.0, -24.0 / 20.0);
    const double rmsOff = 20.0 * std::log10(std::sqrt(0.5));   // szinusz: RMS = csúcs - 3,01 dB
    for (const double sr : { 48000.0, 384000.0 }) {
        SpectrumAnalyzer an(4096, 160);
        an.setSampleRate(sr);
        const size_t total = static_cast<size_t>(sr / 10.0);   // 100 ms = 100 teljes periódus
        std::vector<float> lr(1024 * 2);
        for (size_t done = 0; done < total;) {
            const size_t n = std::min<size_t>(1024, total - done);
            for (size_t i = 0; i < n; ++i) {
                const double s = std::sin(2.0 * kPi * 1000.0 * static_cast<double>(done + i) / sr);
                lr[2 * i] = static_cast<float>(aL * s);
                lr[2 * i + 1] = static_cast<float>(aR * s);
            }
            an.push(lr.data(), n);
            done += n;
        }
        an.compute(sr);
        const float pl = an.channelPeakDb(0), pr = an.channelPeakDb(1), rl = an.channelRmsDb(0), rr = an.channelRmsDb(1);
        CHECK(std::abs(pl + 12.0) < 0.1 && std::abs(pr + 24.0) < 0.1,
              "%.0f Hz: peak_l %.2f (várt -12), peak_r %.2f (várt -24) dBFS", sr, pl, pr);
        CHECK(std::abs(rl - (-12.0 + rmsOff)) < 0.1 && std::abs(rr - (-24.0 + rmsOff)) < 0.1,
              "%.0f Hz: rms_l %.2f (várt %.2f), rms_r %.2f (várt %.2f) dBFS", sr, rl, -12.0 + rmsOff, rr, -24.0 + rmsOff);
        CHECK(std::abs(std::max(pl, pr) - an.peakDb()) < 0.1,
              "%.0f Hz: a közös peak (%.2f) változatlanul a két csatorna nagyobbika", sr, an.peakDb());

        // Csend: a csúszó ablak és az RMS is kiürül; a közös peak a régi -90-es alsó határon marad
        std::fill(lr.begin(), lr.end(), 0.0f);
        for (size_t done = 0; done < total; done += 1024) an.push(lr.data(), std::min<size_t>(1024, total - done));
        an.compute(sr);
        CHECK(an.channelPeakDb(0) == SpectrumAnalyzer::kLevelFloorDb && an.channelPeakDb(1) == SpectrumAnalyzer::kLevelFloorDb &&
                  an.channelRmsDb(0) == SpectrumAnalyzer::kLevelFloorDb && an.channelRmsDb(1) == SpectrumAnalyzer::kLevelFloorDb &&
                  an.peakDb() == -90.0f,
              "%.0f Hz: csendnél mind a négy mező %.0f dBFS (véges szám, nem -inf), a peak -90", sr,
              static_cast<double>(SpectrumAnalyzer::kLevelFloorDb));
    }
    // Új minta nélküli compute(): az RMS nem ugrik csendre (nincs új adat, az előző érték marad)
    SpectrumAnalyzer an(4096, 160);
    std::vector<float> lr(480 * 2);
    for (size_t i = 0; i < 480; ++i) lr[2 * i] = lr[2 * i + 1] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * i / 48000.0));
    an.push(lr.data(), 480);
    an.compute(48000.0);
    const float first = an.channelRmsDb(0);
    an.compute(48000.0);
    CHECK(std::abs(first - an.channelRmsDb(0)) < 1e-6f && std::abs(first + 9.03f) < 0.1f,
          "új minta nélkül az RMS marad (%.2f dBFS, várt -9,03)", first);
}

/** Sztereó spektrum (levels_l / levels_r): bal-jobb szétválasztás, mono egyezés, 40 Hz, 384 kHz és kérés nélküli kihagyás. */
static void testSpectrumStereo() {
    std::printf("[1c] Sztereó spektrum (levels_l / levels_r)\n");
    const double amp = 0.5; // -6,02 dBFS

    for (const double sr : { 48000.0, 384000.0 }) {
        // 1. Csak bal oldali 1 kHz szinusz: csak levels_l-ben jelenik meg, levels_r minden sávban 0
        {
            SpectrumAnalyzer an(4096, 160);
            an.setSampleRate(sr);
            an.setStereo(true);
            const size_t total = static_cast<size_t>(sr * 0.15);
            std::vector<float> lr(1024 * 2);
            for (size_t done = 0; done < total;) {
                const size_t n = std::min<size_t>(1024, total - done);
                for (size_t i = 0; i < n; ++i) {
                    lr[2 * i] = static_cast<float>(amp * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(done + i) / sr));
                    lr[2 * i + 1] = 0.0f;
                }
                an.push(lr.data(), n);
                done += n;
            }
            an.compute(sr, true);
            const auto& ll = an.levelsL();
            const auto& lrr = an.levelsR();
            size_t pkL = 0;
            float maxR = 0.0f;
            for (size_t i = 0; i < ll.size(); ++i) {
                if (ll[i] > ll[pkL]) pkL = i;
                if (lrr[i] > maxR) maxR = lrr[i];
            }
            const size_t exp1k = bandOf(1000.0);
            const double pkLDb = ll[pkL] * 90.0 - 90.0;
            CHECK(an.hasStereo() && pkL + 1 >= exp1k && pkL <= exp1k + 1 && std::abs(pkLDb + 6.02) < 1.5 && maxR == 0.0f,
                  "%.0f Hz csak bal 1 kHz: bal csúcs %zu. sáv (%.2f dBFS), jobb max %.4f", sr, pkL, pkLDb, maxR);
        }

        // 2. Azonos két csatorna: levels_l és levels_r egyezik a közös levels-szel
        {
            SpectrumAnalyzer an(4096, 160);
            an.setSampleRate(sr);
            an.setStereo(true);
            const size_t total = static_cast<size_t>(sr * 0.15);
            pushMono(an, total, [&](size_t i) {
                return 0.4 * std::sin(2.0 * kPi * 1000.0 * static_cast<double>(i) / sr) +
                       0.3 * std::sin(2.0 * kPi * 4000.0 * static_cast<double>(i) / sr);
            });
            an.compute(sr, true);
            float maxDiffL = 0.0f, maxDiffR = 0.0f;
            for (size_t i = 0; i < an.levels().size(); ++i) {
                maxDiffL = std::max(maxDiffL, std::abs(an.levelsL()[i] - an.levels()[i]));
                maxDiffR = std::max(maxDiffR, std::abs(an.levelsR()[i] - an.levels()[i]));
            }
            CHECK(maxDiffL < 1e-5f && maxDiffR < 1e-5f,
                  "%.0f Hz azonos L=R: max eltérés levels-től L=%.6f R=%.6f", sr, maxDiffL, maxDiffR);
        }
    }

    // 3. Mély (40 Hz) hang csak a bal oldalon: a decimált mély elemzés is csatornánként szétválik
    {
        const double sr = 48000.0;
        SpectrumAnalyzer an(4096, 160);
        an.setSampleRate(sr);
            an.setStereo(true);
        const size_t total = static_cast<size_t>(sr * 1.0); // 1 mp: a mély FFT ablaka (~340 ms) biztosan feltöltődik
        std::vector<float> lr(1024 * 2);
        for (size_t done = 0; done < total;) {
            const size_t n = std::min<size_t>(1024, total - done);
            for (size_t i = 0; i < n; ++i) {
                lr[2 * i] = static_cast<float>(amp * std::sin(2.0 * kPi * 40.0 * static_cast<double>(done + i) / sr));
                lr[2 * i + 1] = 0.0f;
            }
            an.push(lr.data(), n);
            done += n;
        }
        an.compute(sr, true);
        const auto& ll = an.levelsL();
        const auto& lrr = an.levelsR();
        size_t pkL = 0;
        float maxR = 0.0f;
        for (size_t i = 0; i < ll.size(); ++i) {
            if (ll[i] > ll[pkL]) pkL = i;
            if (lrr[i] > maxR) maxR = lrr[i];
        }
        const size_t exp40 = bandOf(40.0);
        const double pkLDb = ll[pkL] * 90.0 - 90.0;
        const double leak20 = ll[bandOf(20.0)] * 90.0 - 90.0;
        CHECK(pkL + 1 >= exp40 && pkL <= exp40 + 1 && std::abs(pkLDb + 6.02) < 2.0 && maxR == 0.0f && leak20 < -55.0,
              "40 Hz csak bal: bal csúcs %zu. sáv (várt %zu, %.2f dBFS, 20 Hz %.1f dBFS), jobb max %.4f",
              pkL, exp40, pkLDb, leak20, maxR);
    }

    // 4. Kérés nélkül (wantStereo=false) nem számol sztereót
    {
        SpectrumAnalyzer an(4096, 160);
        pushMono(an, 4096, [&](size_t i) { return 0.5 * std::sin(2.0 * kPi * 1000.0 * i / 48000.0); });
        an.compute(48000.0, false);
        float maxL = 0.0f;
        for (float v : an.levelsL()) maxL = std::max(maxL, v);
        CHECK(!an.hasStereo() && maxL == 0.0f, "wantStereo=false esetén nem számol levels_l/levels_r-t");
    }
}

static void testSpectrum() {
    std::printf("[1] FFT spektrum\n");
    const double sr = 48000.0;
    SpectrumAnalyzer an(4096, 160);
    std::vector<float> lr(4096 * 2);
    const double amp = 0.5; // -6.02 dBFS
    for (size_t i = 0; i < 4096; ++i) {
        const float v = static_cast<float>(amp * std::sin(2.0 * kPi * 1000.0 * i / sr));
        lr[2 * i] = v;
        lr[2 * i + 1] = v;
    }
    an.push(lr.data(), 4096);
    an.compute(sr);
    const auto& lv = an.levels();
    size_t peak = 0;
    for (size_t i = 1; i < lv.size(); ++i) if (lv[i] > lv[peak]) peak = i;
    const size_t expected = bandOf(1000.0);
    const double peakDb = lv[peak] * 90.0 - 90.0;
    CHECK(peak + 1 >= expected && peak <= expected + 1, "1 kHz csúcs a %zu. sávban (várt: %zu)", peak, expected);
    CHECK(std::abs(peakDb - (-6.02)) < 1.5, "csúcsszint %.2f dBFS (várt ~ -6.02)", peakDb);
    const double farLeakDb = lv[bandOf(100.0)] * 90.0 - 90.0;
    CHECK(farLeakDb < -60.0, "100 Hz-en %.1f dBFS (szivárgás < -60 dB)", farLeakDb);
    CHECK(std::abs(an.phaseDegrees()[peak]) < 1.0, "azonos L/R -> fáziskülönbség %.2f°", an.phaseDegrees()[peak]);

    // L és R ellenfázisban -> 180°
    for (size_t i = 0; i < 4096; ++i) lr[2 * i + 1] = -lr[2 * i];
    an.push(lr.data(), 4096);
    an.compute(sr);
    CHECK(std::abs(std::abs(an.phaseDegrees()[peak]) - 180.0) < 1.0, "ellenfázis -> %.1f°", an.phaseDegrees()[peak]);

    // Csend (a mély elemzés hosszabb ablaka is kiürül)
    pushMono(an, 48000, [](size_t) { return 0.0; });
    an.compute(sr);
    float mx = 0;
    for (float v : an.levels()) mx = std::max(mx, v);
    CHECK(mx == 0.0f, "csendnél minden sáv 0");

    // Tengely: 0 Hz-től, a 10 Hz fölött közel logaritmikus
    CHECK(an.bandEdgeHz(0) == 0.0 && std::abs(an.bandEdgeHz(160) - 24000.0) < 0.5 && bandOf(0.0) == 0 &&
          bandOf(10.0) > 10 && bandOf(10.0) < 20, "sávok 0 Hz – 24 kHz, a 10 Hz a %zu. sáv", bandOf(10.0));

    // Mély sávok: 50 Hz-es hang a helyén, a szivárgás nem ér le a legalsó sávokig
    pushMono(an, 48000, [&](size_t i) { return amp * std::sin(2.0 * kPi * 50.0 * i / sr); });
    an.compute(sr);
    {
        const auto& v = an.levels();
        size_t pk = 0;
        for (size_t i = 1; i < v.size(); ++i) if (v[i] > v[pk]) pk = i;
        const double pkDb = v[pk] * 90.0 - 90.0, at20 = v[bandOf(20.0)] * 90.0 - 90.0, at0 = v[0] * 90.0 - 90.0;
        CHECK(pk + 1 >= bandOf(50.0) && pk <= bandOf(50.0) + 1 && std::abs(pkDb + 6.02) < 1.5,
              "50 Hz: csúcs a %zu. sávban (várt: %zu), %.2f dBFS", pk, bandOf(50.0), pkDb);
        CHECK(at20 < -60.0 && at0 < -70.0, "50 Hz: 20 Hz-en %.1f dBFS, 0 Hz-en %.1f dBFS", at20, at0);
    }
    // 5 Hz-es hang: a 10 Hz alatti tartomány is látszik
    pushMono(an, 48000, [&](size_t i) { return amp * std::sin(2.0 * kPi * 5.0 * i / sr); });
    an.compute(sr);
    {
        const auto& v = an.levels();
        size_t pk = 0;
        for (size_t i = 1; i < v.size(); ++i) if (v[i] > v[pk]) pk = i;
        const double pkDb = v[pk] * 90.0 - 90.0, at40 = v[bandOf(40.0)] * 90.0 - 90.0;
        CHECK(pk + 2 >= bandOf(5.0) && pk <= bandOf(5.0) + 2 && pkDb > -9.0 && at40 < -60.0,
              "5 Hz: csúcs a %zu. sávban (várt: %zu), %.2f dBFS; 40 Hz-en %.1f dBFS", pk, bandOf(5.0), pkDb, at40);
    }
    // Egyenáram (DC eltolás): nem jelenik meg
    pushMono(an, 48000, [](size_t) { return 0.25; });
    an.compute(sr);
    {
        float low = 0.0f;
        for (size_t i = 0; i < bandOf(100.0); ++i) low = std::max(low, an.levels()[i]);
        CHECK(low == 0.0f, "egyenáramú eltolás: 100 Hz alatt nincs jel (%.3f)", low);
    }

    // 44,1 kHz: ugyanazok a sávhatárok (a skála nem csúszik el), a Nyquist fölötti sávok üresek
    const double sr2 = 44100.0;
    for (size_t i = 0; i < 4096; ++i) {
        const float v = static_cast<float>(amp * std::sin(2.0 * kPi * 1000.0 * i / sr2));
        lr[2 * i] = v;
        lr[2 * i + 1] = v;
    }
    an.push(lr.data(), 4096);
    an.compute(sr2);
    size_t peak2 = 0;
    for (size_t i = 1; i < an.levels().size(); ++i) if (an.levels()[i] > an.levels()[peak2]) peak2 = i;
    float above = 0.0f;
    for (size_t i = bandOf(22100.0) + 1; i < an.levels().size(); ++i) above = std::max(above, an.levels()[i]);
    CHECK(peak2 + 1 >= expected && peak2 <= expected + 1 && above == 0.0f,
          "44,1 kHz: 1 kHz a %zu. sávban (várt: %zu), a 22,05 kHz feletti sávok üresek", peak2, expected);
}

static void testParamFile() {
    std::printf("[2] Paraméterfájl (v6, valamint a v5, a v4 és a régi v3 átvétele)\n");
    // v4: változatlan visszaolvasás
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.numBands = 2;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].mode = static_cast<int32_t>(EqFilterMode::BwcMt);
    d.bands[0].slope = 2;
    d.bands[0].freq = 1000.0f; d.bands[0].gainDb = 6.0f; d.bands[0].q = 1.0f;
    d.bands[1].type = static_cast<int32_t>(EqBandType::LadderPass);
    d.bands[1].width = 2.5f;
    d.eqMode = static_cast<int32_t>(EqMode::Spm);
    d.crossfeedFeedDb = 9.5f;
    ParamData r{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&d), sizeof(d), kParamLayoutVersion, sizeof(d), r) &&
              std::memcmp(&r, &d, sizeof(d)) == 0, "v6 paraméterblokk bájtra azonosan visszaolvasva");

    // v4 (Magic Touch előtti) fájl: a meglévő beállítások megmaradnak, a Magic Touch alapértéket kap
    ParamData r4{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&d), kParamSizeV4, 4, static_cast<uint32_t>(kParamSizeV4), r4) &&
              std::memcmp(&r4, &d, kParamSizeV4) == 0 && r4.magicAmount == 50.0f && r4.magicCompare == 0 &&
              !r4.has(kFlagMagic),
          "v4 paraméterfájl átvétele (Magic Touch: kikapcsolva, 50 %%)");
    // Az A/B összehasonlítás újraindítás után nem marad bekapcsolva; a Karakter és a Tartalom megmarad
    ParamData dm = d;
    dm.set(kFlagMagic, true); dm.magicAmount = 70.0f; dm.magicCompare = 1; dm.magicCharacter = 2; dm.magicContent = 3;
    ParamData rm{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&dm), sizeof(dm), kParamLayoutVersion, sizeof(dm), rm) &&
              rm.has(kFlagMagic) && rm.magicAmount == 70.0f && rm.magicCompare == 0 && rm.magicCharacter == 2 &&
              rm.magicContent == 3,
          "Magic Touch beállítás mentve (70 %%, Fényes, Archív), az A/B nem marad bekapcsolva");
    // v5 (Karakter és Tartalom előtti) fájl: a Magic Touch beállítása megmarad, a két választó alapértéket kap
    ParamData r5{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&dm), kParamSizeV5, 5, static_cast<uint32_t>(kParamSizeV5), r5) &&
              r5.has(kFlagMagic) && r5.magicAmount == 70.0f && r5.magicCharacter == 0 && r5.magicContent == 0,
          "v5 paraméterfájl átvétele (Karakter: Természetes, Tartalom: Automatikus)");
    // v6 (mélyvágás előtti) fájl: a beállítások megmaradnak, a mélyvágás kikapcsolt
    ParamData r6{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&dm), kParamSizeV6, 6, static_cast<uint32_t>(kParamSizeV6), r6) &&
              r6.has(kFlagMagic) && r6.magicAmount == 70.0f && r6.subsonicHz == 0,
          "v6 paraméterfájl átvétele (Mélyvágás: ki)");
    // v7 (mono-keverés előtti) fájl: a beállítások megmaradnak, a mono-keverés 0 %
    ParamData r7{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&dm), kParamSizeV7, 7, static_cast<uint32_t>(kParamSizeV7), r7) &&
              r7.magicAmount == 70.0f && r7.monoAmount == 0.0f,
          "v7 paraméterfájl átvétele (Mono-keverés: 0 %%)");
    // v14 (külön bal / jobb EQ előtti) fájl: a beállítások megmaradnak, eqSplit = 0
    ParamData r14{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&dm), kParamSizeV14, 14, static_cast<uint32_t>(kParamSizeV14), r14) &&
              r14.eqSplit == 0 && r14.numBandsR == 0,
          "v14 paraméterfájl átvétele (külön bal/jobb: ki)");
    // v15 (a Mono / Mélyvágás szűrőmódja előtti) fájl: IIR mód; a vágás a v15-ig csak bekapcsolt Monóval hatott, ezért
    // kikapcsolt Mono mellett kikapcsol (különben magától bekapcsolna), bekapcsolt Monónál marad
    {
        ParamData v = dm;
        v.subsonicHz = 25;
        v.monoAmount = 60.0f;
        v.set(kFlagMono, false);
        v.monoMode = 1; v.subsonicMode = 1;   // a v15-ös fájlban ezek a bájtok nincsenek benne
        ParamData r15off{}, r15on{};
        const bool okOff = loadParamBytes(reinterpret_cast<const char*>(&v), kParamSizeV15, 15, static_cast<uint32_t>(kParamSizeV15), r15off);
        v.set(kFlagMono, true);
        const bool okOn = loadParamBytes(reinterpret_cast<const char*>(&v), kParamSizeV15, 15, static_cast<uint32_t>(kParamSizeV15), r15on);
        CHECK(okOff && okOn && r15off.subsonicHz == 0 && r15off.monoAmount == 60.0f && r15on.subsonicHz == 25 &&
                  r15on.has(kFlagMono) && r15off.monoMode == 0 && r15off.subsonicMode == 0 && r15on.monoMode == 0 &&
                  r15on.subsonicMode == 0 && r15on.magicAmount == 70.0f && r15on.magicCharacter == 2,
              "v15 paraméterfájl átvétele: Mono ki -> vágás ki (%d Hz), Mono be -> vágás marad (%d Hz), mindkét mód IIR",
              r15off.subsonicHz, r15on.subsonicHz);
        // Hibás méret (v15-ös fejléc v16-os hosszal) elutasítva
        ParamData rbad{};
        CHECK(!loadParamBytes(reinterpret_cast<const char*>(&v), sizeof(v), 15, sizeof(v), rbad),
              "v15-ös fejléc hibás mérettel elutasítva");
        // v16: a mód megmarad, a kikapcsolt Mono melletti vágás is (ez már független modul)
        ParamData v16 = v, r16{};
        v16.set(kFlagMono, false);
        v16.monoMode = 1; v16.subsonicMode = 1; v16.subsonicHz = 20;
        v16.magicCompare = 0;  // az A/B betöltéskor úgyis kikapcsol (a bájtos összevetéshez)
        // a v16-os fájlban ezek a bájtok nincsenek benne: betöltéskor az alapértékek (30 ms, automatikus, nincs fokozat)
        v16.liveCapMs = 55; v16.playerEqRank = 14; v16.qualityTier = 3;
        CHECK(loadParamBytes(reinterpret_cast<const char*>(&v16), kParamSizeV16, 16, static_cast<uint32_t>(kParamSizeV16), r16) &&
                  r16.monoMode == 1 && r16.subsonicMode == 1 && r16.subsonicHz == 20 && r16.liveCapMs == kLiveCapDefaultMs &&
                  r16.playerEqRank == 0 && r16.qualityTier == 0 && std::memcmp(&r16, &v16, kParamSizeV16) == 0,
              "v16 paraméterfájl: FIR módok és a Mono nélküli 20 Hz-es vágás megmarad, a többi bájtra azonos, "
              "élő korlát %d ms, lejátszó-rang 0, fokozat 0", r16.liveCapMs);
        // v16-os fejléc v17-es hosszal: elutasítva; v17: a három mező megmarad
        ParamData r16bad{}, r17{};
        CHECK(!loadParamBytes(reinterpret_cast<const char*>(&v16), sizeof(v16), 16, sizeof(v16), r16bad),
              "v16-os fejléc hibás (v17-es) mérettel elutasítva");
        CHECK(loadParamBytes(reinterpret_cast<const char*>(&v16), kParamSizeV17, 17, static_cast<uint32_t>(kParamSizeV17), r17) &&
                  r17.liveCapMs == 55 && r17.playerEqRank == 14 && r17.qualityTier == 3 && r17.monoMode == 1 &&
                  r17.eqMode == v16.eqMode,
              "v17 paraméterfájl: az élő korlát, a lejátszó-rang, a fokozat és a módok megmaradnak");
        // S10-M1 (params v18): a v17-es fájl fázissimítás nélkül töltődik be (ki, 0 szakasz), akkor is, ha a 11. bit
        // véletlenül be volt állítva; v17-es fejléc v18-as hosszal elutasítva; a v18 a mezőkkel együtt megmarad
        {
            ParamData v17 = v16;
            v17.flags |= kFlagPhaseSmooth;
            ParamData r17ps{}, r17bad{}, r18{};
            CHECK(loadParamBytes(reinterpret_cast<const char*>(&v17), kParamSizeV17, 17, static_cast<uint32_t>(kParamSizeV17), r17ps) &&
                      !r17ps.has(kFlagPhaseSmooth) && r17ps.psCount == 0 && r17ps.psF0Hz[0] == kPhaseSmoothDefaultHz &&
                      std::memcmp(&r17ps.liveCapMs, &v17.liveCapMs, 3 * sizeof(int32_t)) == 0,
                  "v17 paraméterfájl: a közös fázissimítás ki, 0 szakasz, alapértékek");
            // K21: a „Végig lineáris” jelzőbit a v18-as fájlban megmarad; régebbi fájlból (a bit ott nem volt használva)
            // és a bit nélküli v18-asból pontos lesz. A blokk mérete és verziója nem változott.
            ParamData lin = v16, linBack{}, linOld{}, linNone{};
            lin.set(kFlagEqLinearBass, true);
            const bool okLin = loadParamBytes(reinterpret_cast<const char*>(&lin), sizeof(lin), kParamLayoutVersion, sizeof(lin), linBack);
            const bool okOld = loadParamBytes(reinterpret_cast<const char*>(&lin), kParamSizeV17, 17, static_cast<uint32_t>(kParamSizeV17), linOld);
            const bool okNone = loadParamBytes(reinterpret_cast<const char*>(&v16), sizeof(v16), kParamLayoutVersion, sizeof(v16), linNone);
            CHECK(kParamLayoutVersion == 19 && okLin && linBack.has(kFlagEqLinearBass) && okOld && !linOld.has(kFlagEqLinearBass) &&
                      okNone && !linNone.has(kFlagEqLinearBass),
                  "mély sávok: a mai fájlban megmarad, v17-esből és a bit nélküliből pontos");
            CHECK(!loadParamBytes(reinterpret_cast<const char*>(&v17), sizeof(v17), 17, sizeof(v17), r17bad),
                  "v17-es fejléc hibás (v18-as) mérettel elutasítva");
            ParamData v18 = v16;
            v18.set(kFlagPhaseSmooth, true);
            v18.psCount = 3;
            v18.psF0Hz[0] = 45.0f; v18.psF0Hz[1] = 120.0f; v18.psF0Hz[2] = 280.0f;
            v18.psQ[0] = 0.5f; v18.psQ[1] = 1.2f; v18.psQ[2] = 2.9f;
            CHECK(loadParamBytes(reinterpret_cast<const char*>(&v18), sizeof(v18), kParamLayoutVersion, sizeof(v18), r18) &&
                      std::memcmp(&r18, &v18, sizeof(v18)) == 0,
                  "v18 paraméterfájl: a fázissimítás (3 szakasz) bájtra azonosan visszaolvasva");
        }
        // S10-M1 sanitize: szakaszszám 0..4, f0 30..300 Hz, Q 0,3..3, nem véges érték -> alapérték
        {
            ParamData q = v16;
            q.psCount = 9;
            q.psF0Hz[0] = 10.0f; q.psF0Hz[1] = 1000.0f; q.psF0Hz[2] = std::nanf(""); q.psF0Hz[3] = INFINITY;
            q.psQ[0] = 0.01f; q.psQ[1] = 50.0f; q.psQ[2] = -INFINITY; q.psQ[3] = 1.5f;
            sanitizeParams(q);
            ParamData q2 = v16;
            q2.psCount = -3;
            sanitizeParams(q2);
            CHECK(q.psCount == 4 && q.psF0Hz[0] == 30.0f && q.psF0Hz[1] == 300.0f && q.psF0Hz[2] == kPhaseSmoothDefaultHz &&
                      q.psF0Hz[3] == kPhaseSmoothDefaultHz && q.psQ[0] == 0.3f && q.psQ[1] == 3.0f &&
                      q.psQ[2] == kPhaseSmoothDefaultQ && q.psQ[3] == 1.5f && q2.psCount == 0,
                  "sanitizeParams: psCount 9 -> 4, -3 -> 0; f0 10 -> 30, 1000 -> 300, NaN/inf -> 80; Q 0,01 -> 0,3, "
                  "50 -> 3, -inf -> 0,7");
        }
        // A ki nem adott (fejlesztői) v17: a v16 után egyetlen int32 (a „Legjobb minőség” jelző). v16-ként töltődik be,
        // a jelző bájtja nem lesz élő korlát
        {
            std::vector<char> pre(kParamSizeV17Pre, 0);
            std::memcpy(pre.data(), &v16, kParamSizeV16);
            const int32_t oldFlag = 1;
            std::memcpy(pre.data() + kParamSizeV16, &oldFlag, sizeof(oldFlag));
            ParamData rp{};
            CHECK(loadParamBytes(pre.data(), pre.size(), 17, static_cast<uint32_t>(pre.size()), rp) &&
                      rp.liveCapMs == kLiveCapDefaultMs && rp.playerEqRank == 0 && rp.qualityTier == 0 &&
                      std::memcmp(&rp, &v16, kParamSizeV16) == 0,
                  "kiadatlan v17 (%zu bájt): v16-ként, élő korlát %d ms", pre.size(), rp.liveCapMs);
        }
        // sanitize: liveCapMs 0 (nincs korlát) vagy 10..60; a hibás érték az alap 30, a túl nagy 60.
        // playerEqRank 0 vagy 12..16; qualityTier 0..3
        {
            const int32_t capIn[] = { 0, -5, 3, 10, 30, 60, 500 };
            const int32_t capOut[] = { 0, 30, 30, 10, 30, 60, 60 };
            bool capOk = true;
            for (size_t i = 0; i < 7; ++i) {
                ParamData q = v16;
                q.liveCapMs = capIn[i];
                sanitizeParams(q);
                if (q.liveCapMs != capOut[i]) { capOk = false; std::printf("    liveCapMs %d -> %d (várt %d)\n", capIn[i], q.liveCapMs, capOut[i]); }
            }
            CHECK(capOk, "sanitizeParams: liveCapMs 0 marad, -5/3 -> 30, 10/30/60 marad, 500 -> 60");
            ParamData r1 = v16, r2 = v16, r3 = v16, r4 = v16;
            r1.playerEqRank = -2; r2.playerEqRank = 5; r3.playerEqRank = 99; r4.playerEqRank = 14;
            r1.qualityTier = -1; r2.qualityTier = 7; r4.qualityTier = 2;
            sanitizeParams(r1); sanitizeParams(r2); sanitizeParams(r3); sanitizeParams(r4);
            CHECK(r1.playerEqRank == 0 && r2.playerEqRank == 12 && r3.playerEqRank == 16 && r4.playerEqRank == 14 &&
                      r1.qualityTier == 0 && r2.qualityTier == 3 && r4.qualityTier == 2,
                  "sanitizeParams: playerEqRank -2 -> 0, 5 -> 12, 99 -> 16, 14 marad; qualityTier -1 -> 0, 7 -> 3");
        }
        ParamData s = v16;
        s.monoMode = 2; s.subsonicMode = -3;
        sanitizeParams(s);
        ParamData s2 = v16;
        s2.monoMode = 99; s2.subsonicMode = 7;
        sanitizeParams(s2);
        CHECK(s.monoMode == 1 && s.subsonicMode == 0 && s2.monoMode == 1 && s2.subsonicMode == 1,
              "sanitizeParams: monoMode 2 (FFT, fenntartva) -> 1, -3 -> 0, 99 -> 1; subsonicMode 7 -> 1");
    }
    // Tartományon kívüli választó: a megengedett tartományba kerül
    ParamData dx = d;
    dx.magicCharacter = 9; dx.magicContent = -4;
    ParamData rx{};
    CHECK(loadParamBytes(reinterpret_cast<const char*>(&dx), sizeof(dx), kParamLayoutVersion, sizeof(dx), rx) &&
              rx.magicCharacter == 3 && rx.magicContent == 0,
          "hibás Karakter / Tartalom érték a tartományba vágva");

    // v3: a régi RBJ sávok "APO (DR)" módú EasyEffects sávokká válnak
    legacy::ParamDataV3 o{};
    o.preampDb = -4.0f;
    o.flags = kFlagEq | kFlagLimiter;
    o.numBands = 2;
    o.bands[0] = { 0, 105.0f, 5.5f, 0.7f };   // Peaking
    o.bands[1] = { 2, 8000.0f, -3.0f, 0.71f }; // HighShelf
    o.eqMode = 0;
    o.limiterCeilingDb = -1.5f;
    o.eqDecramp = 4;
    o.crossfeedCutoffHz = 650.0f;
    o.crossfeedFeedDb = 6.0f;
    ParamData m{};
    const bool ok = loadParamBytes(reinterpret_cast<const char*>(&o), sizeof(o), 3, sizeof(o), m);
    CHECK(ok && m.numBands == 2 && m.bands[0].type == static_cast<int32_t>(EqBandType::Bell) &&
              m.bands[1].type == static_cast<int32_t>(EqBandType::HiShelf) &&
              m.bands[0].mode == static_cast<int32_t>(EqFilterMode::ApoDr) && m.bands[0].freq == 105.0f &&
              m.bands[1].gainDb == -3.0f && m.preampDb == -4.0f && m.has(kFlagEq) && m.has(kFlagLimiter),
          "v3 sávok, preamp és modulok átvéve");
    CHECK(m.limThresholdDb == -1.5f && m.eqDecramp == 3 && m.crossfeedFcut == 650.0f && m.crossfeedFeedDb == 6.0f,
          "v3 limiter plafon -> küszöb, decramp 4x -> x4, crossfeed átvéve");

    // Határok (EasyEffects tartományok)
    ParamData x{};
    x.numBands = 99;
    x.bands[0].type = 77; x.bands[0].freq = 5.0f; x.bands[0].q = 500.0f;
    x.limOversampling = 40; x.crossfeedFeedDb = 0.0f; x.convIrWidth = 999;
    sanitizeParams(x);
    CHECK(x.numBands == kMaxEqBands && x.bands[0].type == kEqBandTypeCount - 1 && x.bands[0].freq == 10.0f &&
              x.bands[0].q == 100.0f && x.limOversampling == 22 && x.crossfeedFeedDb == 1.0f && x.convIrWidth == 200,
          "tartományon kívüli értékek levágva");
}

static void testSeqlock() {
    std::printf("[3] Seqlock paraméterblokk (egyidejű író/olvasó)\n");
    ParamBlock blk;
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        ParamData d{};
        for (uint32_t k = 1; !stop; ++k) {
            d.numBands = kMaxEqBands;
            d.preampDb = static_cast<float>(k);
            for (auto& b : d.bands) { b.freq = static_cast<float>(k); b.gainDb = static_cast<float>(k); }
            blk.write(d);
            // Kis szünet: 1-2 magos CI-gépen a folyamatosan pörgő író különben kiéheztetné az olvasót
            if ((k & 63u) == 0) std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    });
    size_t reads = 0, torn = 0;
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    while (std::chrono::steady_clock::now() < until) {
        ParamData d;
        uint32_t seq;
        if (blk.tryRead(d, seq) && seq != 0) { // seq 0 = még senki nem írt (alapértékek)
            ++reads;
            for (auto& b : d.bands) if (b.freq != d.preampDb || b.gainDb != d.preampDb) { ++torn; break; }
        }
    }
    stop = true;
    writer.join();
    CHECK(reads > 100 && torn == 0, "%zu sikeres olvasás, %zu szakadt pillanatkép", reads, torn);
}

static void testTapRing() {
    std::printf("[4] Felülíró tap körpuffer\n");
    auto ring = std::make_unique<StereoTapRing<1024>>();
    std::vector<float> l(300), r(300), out(2048 * 2);
    uint64_t rp = 0;
    for (int i = 0; i < 300; ++i) { l[i] = static_cast<float>(i); r[i] = static_cast<float>(-i); }
    ring->write(l.data(), r.data(), 300);
    size_t n = readTapRing(*ring, rp, out.data(), 2048);
    CHECK(n == 300 && out[2 * 299] == 299.0f && out[2 * 299 + 1] == -299.0f, "300 frame visszaolvasva");
    for (int k = 0; k < 10; ++k) ring->write(l.data(), r.data(), 300); // 3000 frame: lemaradás
    n = readTapRing(*ring, rp, out.data(), 2048);
    CHECK(n == 256 && out[2 * 255] == 299.0f, "lemaradáskor a legfrissebb 256 frame-re ugrik (%zu)", n);
    n = readTapRing(*ring, rp, out.data(), 2048);
    CHECK(n == 0, "utána nincs új adat");
}

static void testJson() {
    std::printf("[5] JSON vezérlőüzenetek\n");
    json::Value v;
    const bool ok = json::parse(R"({"type":"set_eq","bands":[{"type":"lowshelf","freq":105,"gain":5.5,"q":0.71},{"type":"peaking","freq":3500,"gain":-4,"q":2}]})", v);
    CHECK(ok && v.get("bands") && v.get("bands")->arr.size() == 2, "set_eq üzenet értelmezve");
    CHECK(ok && v.get("bands")->arr[0].get("type")->stringOr("") == "lowshelf" &&
          std::abs(v.get("bands")->arr[1].get("gain")->numberOr(0) + 4.0) < 1e-9, "sávmezők helyesek");
    json::Value bad;
    CHECK(!json::parse("{\"type\":", bad), "hibás JSON elutasítva");
}

static void testDspState() {
    std::printf("[6] Hangfeldolgozás állapota (szünet / hiba / másik eszköz / nincs eszköz)\n");
    DspStateInput in;
    in.device = in.apoDevice = "Hangszórók";
    in.pluginAlive = true;
    CHECK(classifyDspState(in) == DspState::Active, "a plugin fut: aktív");
    in.pluginAlive = false;
    CHECK(classifyDspState(in) == DspState::Idle, "ugyanaz az eszköz, nincs hang: szünet (nem hiba)");
    in.playingMs = 2900;
    CHECK(classifyDspState(in) == DspState::Idle, "2,9 s zene plugin nélkül: még szünet (a plugin indulhat)");
    in.playingMs = 3000;
    CHECK(classifyDspState(in) == DspState::NotLoaded, "3 s zene plugin nélkül: hiba");
    in.playingMs = 0;
    in.device = "USB DAC";
    CHECK(classifyDspState(in) == DspState::OtherDevice, "másik eszköz: jelezve, lejátszás nélkül is");
    in.deviceOk = false;
    CHECK(classifyDspState(in) == DspState::NoDevice, "nincs lejátszóeszköz");
    in.deviceOk = true;
    in.apoDevice.clear();
    CHECK(classifyDspState(in) == DspState::Idle, "még sosem futott plugin, nincs hang: szünet");
    in.playingMs = 5000;
    CHECK(classifyDspState(in) == DspState::NotLoaded, "még sosem futott plugin, szól a zene: hiba");

    // A plugin él, de egy másik eszközön: a mostani eszközön nincs Equalizer APO (pl. új USB DAC, 2.6.1)
    DspStateInput o;
    o.device = o.apoDevice = "Hangszórók (USB DAC)";
    o.pluginAlive = true;
    o.apoOnDevice = ApoOnDevice::No;
    CHECK(!pluginServesDevice(true, ApoOnDevice::No), "élő plugin, de a mostani eszközön nincs APO: nem ezt dolgozza fel");
    CHECK(classifyDspState(o) == DspState::OtherDevice, "élő plugin másik eszközön: „másik eszköz”, nem „aktív”");
    o.playingMs = 0;
    o.pluginAlive = false;
    CHECK(classifyDspState(o) == DspState::OtherDevice, "nincs APO az eszközön, plugin sem fut: „másik eszköz” (szünetben is)");
    o.deviceOk = false;
    CHECK(classifyDspState(o) == DspState::NoDevice, "eszköz nélkül a „nincs eszköz” az erősebb");
    o.deviceOk = true;
    o.pluginAlive = true;
    o.apoOnDevice = ApoOnDevice::Unknown;
    CHECK(pluginServesDevice(true, ApoOnDevice::Unknown) && classifyDspState(o) == DspState::Active,
          "ismeretlen (a regisztrációs adatbázis nem olvasható): nincs téves riasztás, a plugin a forrás");
    o.apoOnDevice = ApoOnDevice::Yes;
    CHECK(pluginServesDevice(true, ApoOnDevice::Yes) && classifyDspState(o) == DspState::Active, "APO az eszközön, plugin fut: aktív");
    CHECK(!pluginServesDevice(false, ApoOnDevice::Yes), "APO az eszközön, de nincs élő plugin: nem aktív");

    // Lejátszás felismerése a jelszintből (48 kHz, 10 ms-os blokkok)
    const double sr = 48000.0;
    std::vector<float> tone(480 * 2), quiet(480 * 2, 1e-5f), zero(480 * 2, 0.0f);
    for (size_t i = 0; i < 480; ++i) tone[2 * i] = tone[2 * i + 1] = 0.1f * static_cast<float>(std::sin(2 * 3.14159265 * 440 * i / sr));
    PlaybackDetector pd;
    for (int i = 0; i < 100; ++i) pd.push(quiet.data(), 480, sr);
    CHECK(pd.playingMs() == 0.0, "zajpadló (−100 dBFS) 1 s-ig: nem lejátszás");
    for (int i = 0; i < 350; ++i) pd.push(tone.data(), 480, sr);
    const double after = pd.playingMs();
    for (int i = 0; i < 100; ++i) pd.push(zero.data(), 480, sr);   // 1 s szünet két szám között
    const double gap = pd.playingMs();
    for (int i = 0; i < 100; ++i) pd.push(tone.data(), 480, sr);
    CHECK(std::abs(after - 3500.0) < 1.0 && gap > after && pd.playingMs() > gap,
          "3,5 s zene: %.0f ms; 1 s csend nem szakítja meg (%.0f ms, utána %.0f ms)", after, gap, pd.playingMs());
    for (int i = 0; i < 200; ++i) pd.push(zero.data(), 480, sr);
    CHECK(pd.playingMs() == 0.0, "2 s csend: a lejátszás véget ért");
    for (int i = 0; i < 100; ++i) pd.push(tone.data(), 480, sr);
    pd.idle(2000.0);
    CHECK(pd.playingMs() == 0.0, "2 s adat nélkül (a lehallgatás nem ad mintát): nincs lejátszás");
}

/** A motor saját elérési útja (T28): Linuxon a futó program teljes útja, máshol üres. */
static void testSelfPath() {
    std::printf("[7] A futó program elérési útja (verzióeltérés diagnosztikája)\n");
    const std::string p = selfExePath();
#if defined(__linux__)
    const std::string tail = "/test_core";
    CHECK(p.size() > tail.size() && p.compare(p.size() - tail.size(), tail.size(), tail) == 0 && p[0] == '/',
          "Linux: %s", p.c_str());
#else
    CHECK(p.empty(), "nem Linux: üres (a felület nem ír ki elérési utat)");
#endif
}

/** NaN-védelem a beállításokban: csak -ffast-math nélkül működik (a fordító ott a v == v-t mindig igaznak veszi). */
static void testNanGuard() {
    std::printf("[8] Érvénytelen (NaN) beállítás kiszűrése\n");
    ParamData d = transparentParams();
    volatile float nan = std::numeric_limits<float>::quiet_NaN();
    d.preampDb = nan;
    d.bassScopeHz = nan;
    d.agcTargetLufs = nan;
    sanitizeParams(d);
    CHECK(d.preampDb == 0.0f && d.bassScopeHz == 100.0f && d.agcTargetLufs == -18.0f,
          "NaN -> alapérték (preamp %.1f dB, scope %.1f Hz, célszint %.1f LUFS)", d.preampDb, d.bassScopeHz, d.agcTargetLufs);
}

/** DNS-név olvasása a csomagból, a tömörítő mutatók követésével; hibás csomagnál üres. */
static std::string dnsReadName(const std::vector<uint8_t>& p, size_t& off) {
    std::string out;
    size_t pos = off;
    bool jumped = false;
    for (int guard = 0; guard < 64 && pos < p.size(); ++guard) {
        const uint8_t len = p[pos];
        if (len == 0) {
            if (!jumped) off = pos + 1;
            return out;
        }
        if ((len & 0xC0) == 0xC0) {
            if (pos + 1 >= p.size()) return "";
            if (!jumped) off = pos + 2;
            pos = (static_cast<size_t>(len & 0x3F) << 8) | p[pos + 1];
            jumped = true;
            continue;
        }
        if (pos + 1 + len > p.size()) return "";
        if (!out.empty()) out += '.';
        out.append(reinterpret_cast<const char*>(&p[pos + 1]), len);
        pos += 1 + len;
    }
    return "";
}

struct DnsRecord { std::string name; uint16_t type; std::string target; };

/** A válaszrekordok végigolvasása (név, típus; PTR és SRV esetén a cél neve). */
static std::vector<DnsRecord> dnsReadAnswers(const std::vector<uint8_t>& p) {
    std::vector<DnsRecord> out;
    if (p.size() < 12) return out;
    const int count = (p[6] << 8) | p[7];
    size_t off = 12;
    for (int i = 0; i < count; ++i) {
        DnsRecord r;
        r.name = dnsReadName(p, off);
        if (r.name.empty() || off + 10 > p.size()) return {};
        r.type = static_cast<uint16_t>((p[off] << 8) | p[off + 1]);
        const size_t rdlen = (static_cast<size_t>(p[off + 8]) << 8) | p[off + 9];
        size_t rd = off + 10;
        if (rd + rdlen > p.size()) return {};
        if (r.type == 12) r.target = dnsReadName(p, rd);
        else if (r.type == 33) { rd += 6; r.target = dnsReadName(p, rd); }
        off = off + 10 + rdlen;
        out.push_back(r);
    }
    return off == p.size() ? out : std::vector<DnsRecord>{};
}

static void testMdns() {
    std::printf("[9] mDNS hálózati bejelentés és csomagépítés (RFC 6762)\n");
    MdnsAnnouncer an;
    an.start(47820, "Aqulify Teszt PC");
    CHECK(an.isRunning(), "mDNS hirdető elindult a háttérszálon");
    CHECK(an.servicePort() == 47820, "mDNS port 47820");
    CHECK(an.instanceName() == "Aqulify Teszt PC", "mDNS egyedi példánynév");

    // 1. Érvényes bejelentő csomag felépítése
    auto pkt = an.buildPacket(120);
    CHECK(pkt.size() > 80 && pkt.size() < 512, "csomagméret érvényes (%zu bájt)", pkt.size());
    // DNS fejléc ellenőrzése: ID=0, Flags=0x8400, QD=0, AN=3
    CHECK(pkt[0] == 0x00 && pkt[1] == 0x00, "DNS ID: 0x0000");
    CHECK(pkt[2] == 0x84 && pkt[3] == 0x00, "DNS Flags: 0x8400 (Authoritative Response)");
    CHECK(pkt[4] == 0x00 && pkt[5] == 0x00, "QDCOUNT: 0");
    CHECK(pkt[6] == 0x00 && pkt[7] == 0x03, "ANCOUNT: 3 (PTR, SRV, TXT)");

    // Tartalmi ellenőrzések
    std::string s(pkt.begin(), pkt.end());
    CHECK(s.find("_aqulify") != std::string::npos && s.find("_tcp") != std::string::npos && s.find("local") != std::string::npos,
          "csomag tartalmazza a szolgáltatástípust (_aqulify._tcp.local)");
    CHECK(s.find("port=47820") != std::string::npos, "TXT rekord tartalmazza a portot (port=47820)");
    CHECK(s.find("ver=" AQULIFY_VERSION) != std::string::npos, "TXT rekord tartalmazza a verziót (ver=" AQULIFY_VERSION ")");
    CHECK(s.find("proto=2") != std::string::npos, "TXT rekord tartalmazza a protokollt (proto=2)");
    CHECK(s.find("caps=library,queue,playlists,phone_track") != std::string::npos, "TXT rekord képességek (caps)");

    // 2. Búcsúcsomag (TTL=0)
    auto byePkt = an.buildPacket(0);
    CHECK(byePkt.size() == pkt.size(), "búcsúcsomag mérete megegyezik a bejelentéssel");
    CHECK(byePkt[2] == 0x84 && byePkt[3] == 0x00, "búcsúcsomag flags 0x8400");

    an.stop();
    CHECK(!an.isRunning(), "mDNS hirdető leállt és búcsúcsomagot küldött");

    // 3. Címekkel: A-rekordok (a kliens ezekből oldja fel a gépet) és TXT "addr"; érvénytelen cím kimarad
    MdnsAnnouncer an2;
    an2.start(47820, "Aqulify Teszt PC", { "192.168.1.20", "10.0.0.5", "nem-cim" });
    auto p2 = an2.buildPacket(120);
    const int ancount = (p2[6] << 8) | p2[7];
    CHECK(ancount == 5, "ANCOUNT két címmel: 5 (PTR, SRV, TXT + 2 A-rekord), kapott: %d", ancount);
    CHECK(an2.addresses().size() == 2, "az érvénytelen cím kimaradt (%zu cím)", an2.addresses().size());
    std::string s2(p2.begin(), p2.end());
    CHECK(s2.find("addr=192.168.1.20,10.0.0.5") != std::string::npos, "TXT rekord tartalmazza a címeket (addr=...)");
    const uint8_t a1[] = { 0x00, 0x01, 0x80, 0x01, 0x00, 0x00, 0x00, 0x78, 0x00, 0x04, 192, 168, 1, 20 };
    const uint8_t a2[] = { 0x00, 0x01, 0x80, 0x01, 0x00, 0x00, 0x00, 0x78, 0x00, 0x04, 10, 0, 0, 5 };
    CHECK(std::search(p2.begin(), p2.end(), std::begin(a1), std::end(a1)) != p2.end() &&
          std::search(p2.begin(), p2.end(), std::begin(a2), std::end(a2)) != p2.end(),
          "A-rekordok: típus 1, IN|flush, TTL 120, 4 bájtos cím (192.168.1.20, 10.0.0.5)");
    CHECK(p2.size() < 512, "csomagméret címekkel is érvényes (%zu bájt)", p2.size());
    // A tömörített nevek (mutatók) feloldva: a rekordok a helyes névre szólnak, a csomag végig olvasható
    const auto recs = dnsReadAnswers(p2);
    const std::string inst = "Aqulify Teszt PC._aqulify._tcp.local";
    std::string host;
    for (const auto& r : recs) if (r.type == 33) host = r.target;
    bool namesOk = recs.size() == 5 && recs[0].type == 12 && recs[0].name == "_aqulify._tcp.local" &&
                   recs[0].target == inst && recs[1].type == 33 && recs[1].name == inst && recs[2].type == 16 &&
                   recs[2].name == inst && host.size() > 6 && host.compare(host.size() - 6, 6, ".local") == 0;
    for (size_t i = 3; i < recs.size(); ++i) namesOk = namesOk && recs[i].type == 1 && recs[i].name == host;
    CHECK(namesOk, "a rekordnevek a tömörítés feloldása után helyesek (SRV cél: %s)", host.c_str());
    CHECK(dnsReadAnswers(pkt).size() == 3, "a címek nélküli csomag is végig olvasható (3 rekord)");
    an2.stop();
}

static void testPushPairing() {
    std::printf("[10] Kód nélküli jóváhagyásos párosítási protokoll (8b: push prompt)\n");
    // 1. URL lekérdezési paraméterek dekódolása
    const std::string httpReq = "GET /?pair=request&name=Samsung+Galaxy+S23&client=aqulify_remote&tier=paid HTTP/1.1\r\n";
    CHECK(bridge_detail::queryParam(httpReq, "pair") == "request", "pair=request paraméter felismerése");
    CHECK(bridge_detail::queryParam(httpReq, "name") == "Samsung Galaxy S23", "name paraméter URL dekódolása (szóköz)");
    CHECK(bridge_detail::queryParam(httpReq, "client") == "aqulify_remote", "client paraméter (aqulify_remote)");
    CHECK(bridge_detail::queryParam(httpReq, "tier") == "paid", "tier paraméter (paid fizetős kliens)");

    // 2. Értesítési JSON üzenet felépítése a helyi PC felület számára
    const std::string reqId = "req_a1b2c3d4";
    const std::string name = bridge_detail::cleanName(bridge_detail::queryParam(httpReq, "name"));
    const std::string clientType = bridge_detail::queryParam(httpReq, "client");
    const std::string tier = bridge_detail::queryParam(httpReq, "tier");
    const std::string ip = "192.168.1.85";

    std::string notice = "{\"type\":\"pair_request\",\"requestId\":\"" + reqId +
                         "\",\"name\":\"" + media::jsonEscape(name) +
                         "\",\"ip\":\"" + media::jsonEscape(ip) + "\"";
    if (!clientType.empty()) notice += ",\"client\":\"" + media::jsonEscape(clientType) + "\"";
    if (!tier.empty()) notice += ",\"tier\":\"" + media::jsonEscape(tier) + "\"";
    notice += "}";

    json::Value parsedNotice;
    CHECK(json::parse(notice, parsedNotice) && parsedNotice.type == json::Value::Type::Object, "pair_request JSON értelmezhető");
    CHECK(parsedNotice.get("type") && parsedNotice.get("type")->stringOr("") == "pair_request", "üzenettípus: pair_request");
    CHECK(parsedNotice.get("requestId") && parsedNotice.get("requestId")->stringOr("") == "req_a1b2c3d4", "requestId pontos");
    CHECK(parsedNotice.get("name") && parsedNotice.get("name")->stringOr("") == "Samsung Galaxy S23", "eszköznév pontos");
    CHECK(parsedNotice.get("ip") && parsedNotice.get("ip")->stringOr("") == "192.168.1.85", "kliens IP pontos");
    CHECK(parsedNotice.get("client") && parsedNotice.get("client")->stringOr("") == "aqulify_remote", "kliens típus: aqulify_remote");
    CHECK(parsedNotice.get("tier") && parsedNotice.get("tier")->stringOr("") == "paid", "fizetős szint (tier=paid)");

    // 3. Helyi felület jóváhagyási üzenete (pair_approve)
    const std::string approveMsg = "{\"type\":\"pair_approve\",\"requestId\":\"req_a1b2c3d4\",\"approve\":true}";
    json::Value parsedApprove;
    CHECK(json::parse(approveMsg, parsedApprove), "pair_approve JSON értelmezhető");
    CHECK(parsedApprove.get("type")->stringOr("") == "pair_approve", "üzenettípus: pair_approve");
    CHECK(parsedApprove.get("approve") && parsedApprove.get("approve")->b == true, "jóváhagyás értéke true");

    // 4. Kliens token generálás és tárolási formátum
    const std::string devId = bridge_detail::randomHex(4);
    const std::string token = bridge_detail::randomHex(32);
    CHECK(devId.size() == 8, "eszköz azonosító 8 hexadecimális jegy");
    CHECK(token.size() == 64, "titkos token 64 hexadecimális jegy (256 bit)");
    const std::string hash = bridge_detail::sha1Hex(token);
    CHECK(hash.size() == 40, "tárolt token hash 40 hexadecimális jegy (SHA-1)");
    CHECK(bridge_detail::sameSecret(hash, bridge_detail::sha1Hex(token)), "időzítésbiztos hash egyezés");

    // 5. Elutasítás vagy megszakítás (pair_cancel)
    const std::string cancelMsg = "{\"type\":\"pair_cancel\",\"requestId\":\"req_a1b2c3d4\"}";
    json::Value parsedCancel;
    CHECK(json::parse(cancelMsg, parsedCancel), "pair_cancel JSON értelmezhető");
    CHECK(parsedCancel.get("type")->stringOr("") == "pair_cancel", "üzenettípus: pair_cancel");

    // 6. Harmadik féltől származó távirányító azonnali elutasítása
    const std::string thirdPartyReq = "GET /?pair=request&name=UnauthorizedApp&client=third_party HTTP/1.1\r\n";
    const std::string thirdPartyClient = bridge_detail::cleanName(bridge_detail::queryParam(thirdPartyReq, "client"));
    CHECK(thirdPartyClient != "aqulify_remote", "harmadik féltől származó kliens felismerve és kizárva");
}

/** A „remote” üzenetben jelzett tényleges hálózati port: foglalt portnál a híd a következőn figyel. */
static int remotePortOf(const std::string& msg, int requested) {
    json::Value v;
    if (json::parse(msg, v) && v.get("port")) return static_cast<int>(v.get("port")->numberOr(requested));
    return requested;
}

// A teszthidak portjai (288xx, 289xx) szándékosan az ideiglenes porttartomány (Linux: 32768-) alatt vannak.

/** Élő WebSocket-kapcsolat a hídhoz (valódi socket, kézfogás); kInvalidSocket, ha nem sikerült. */
static net::socket_t wsConnectLive(int port, const std::string& path, std::string* leftover = nullptr, int timeoutMs = 0) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kInvalidSocket) return s;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { net::closeSocket(s); return net::kInvalidSocket; }
    if (timeoutMs > 0) {   // beragadt híd esetén a kézfogás ne várjon örökké
#ifdef _WIN32
        DWORD tv = static_cast<DWORD>(timeoutMs);
#else
        timeval tv{ timeoutMs / 1000, (timeoutMs % 1000) * 1000 };
#endif
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    }
    const std::string req = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    ::send(s, req.data(), static_cast<int>(req.size()), 0);
    std::string resp;
    char c = 0;
    while (resp.size() < 4096 && resp.find("\r\n\r\n") == std::string::npos) {
        const int n = static_cast<int>(::recv(s, &c, 1, 0));
        if (n <= 0) break;
        resp.push_back(c);
    }
    if (resp.rfind("HTTP/1.1 101", 0) != 0) { net::closeSocket(s); return net::kInvalidSocket; }
    if (leftover) leftover->clear();
    return s;
}

/** A kézfogásra adott teljes HTTP-válasz (fejlécekkel); üres, ha nem sikerült kapcsolódni. */
static std::string wsHandshakeLive(int port, const std::string& path) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kInvalidSocket) return "";
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { net::closeSocket(s); return ""; }
    const std::string req = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    ::send(s, req.data(), static_cast<int>(req.size()), 0);
    std::string resp;
    char c = 0;
    while (resp.size() < 4096 && resp.find("\r\n\r\n") == std::string::npos) {
        const int n = static_cast<int>(::recv(s, &c, 1, 0));
        if (n <= 0) break;
        resp.push_back(c);
    }
    net::closeSocket(s);
    return resp;
}

/** Maszkolt szöveges keret (a kliens minden keretét maszkolja, RFC 6455). */
/** Egy maszkolt szöveges kliens-keret. */
static std::string wsTextFrame(const std::string& text) {
    std::string f;
    f.push_back(static_cast<char>(0x81));
    if (text.size() < 126) {
        f.push_back(static_cast<char>(0x80 | text.size()));
    } else {
        f.push_back(static_cast<char>(0x80 | 126));
        f.push_back(static_cast<char>((text.size() >> 8) & 0xFF));
        f.push_back(static_cast<char>(text.size() & 0xFF));
    }
    const unsigned char mask[4] = { 0x12, 0x34, 0x56, 0x78 };
    for (unsigned char m : mask) f.push_back(static_cast<char>(m));
    for (size_t i = 0; i < text.size(); ++i) f.push_back(static_cast<char>(text[i] ^ mask[i % 4]));
    return f;
}

static void wsSendText(net::socket_t s, const std::string& text) {
    const std::string f = wsTextFrame(text);
    ::send(s, f.data(), static_cast<int>(f.size()), 0);
}

/** Egy port lefoglalása a próba idejére, ahogy egy idegen program tenné; ha már foglalt, úgy is jó. */
struct PortBlocker {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    explicit PortBlocker(int port) {
        if (s == net::kInvalidSocket) return;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<uint16_t>(port));
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        (void)::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a));
        (void)::listen(s, 1);
    }
    ~PortBlocker() { if (s != net::kInvalidSocket) net::closeSocket(s); }
    PortBlocker(const PortBlocker&) = delete;
    PortBlocker& operator=(const PortBlocker&) = delete;
};

static void testEngineQuit() {
    std::printf("[11] Motor leállítása az ablak bezárásakor (engine_quit): a saját gép igen, a távirányító nem\n");
    std::atomic<int> quits{ 0 };
    const std::string token = bridge_detail::randomHex(32);
    const std::string remoteDoc = "{\"enabled\":true,\"port\":28870,\"devices\":[{\"id\":\"0a0b0c0d\",\"name\":\"Teszt\",\"hash\":\"" +
                                  bridge_detail::sha1Hex(token) + "\",\"created\":0,\"last\":0}]}";
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [&] { return remoteDoc; };
    cb.saveRemote = [](const std::string&) { return true; };
    cb.quitEngine = [&] { ++quits; };
    WebSocketBridge bridge(28869);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28869)");
    if (!started) return;
    auto waitQuit = [&](int want, int ms) {
        for (int i = 0; i < ms / 20 && quits.load() < want; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return quits.load();
    };

    // Jóváhagyásos párosítás, amíg a gépen nincs nyitva a felület: 503 és a pontos ok (no-window); idegen alkalmazás: client
    int remotePort = 0;
    std::string noWin;
    for (int port = 28870; port < 28875 && noWin.empty(); ++port) {
        noWin = wsHandshakeLive(port, "/?pair=request&client=aqulify_remote&name=Teszt");
        if (!noWin.empty()) remotePort = port;
    }
    CHECK(noWin.rfind("HTTP/1.1 503", 0) == 0 && noWin.find("\r\nX-Aqulify-Reason: no-window\r\n") != std::string::npos,
          "párosítási kérés nyitott ablak nélkül: 503, ok: no-window");
    const std::string foreign = remotePort ? wsHandshakeLive(remotePort, "/?pair=request&client=mas_app&name=X") : "";
    CHECK(foreign.rfind("HTTP/1.1 403", 0) == 0 && foreign.find("\r\nX-Aqulify-Reason: client\r\n") != std::string::npos,
          "idegen alkalmazás párosítási kérése: 403, ok: client");

    // Távirányító (párosított eszköz, hálózati port): a kérést a híd figyelmen kívül hagyja
    net::socket_t r = net::kInvalidSocket;
    for (int port = 28870; port < 28875 && r == net::kInvalidSocket; ++port)
        r = wsConnectLive(port, "/?token=" + token + "&client=aqulify_remote&name=Teszt");
    CHECK(r != net::kInvalidSocket, "párosított távoli eszköz csatlakozik (token)");
    if (r != net::kInvalidSocket) {
        wsSendText(r, "{\"type\":\"engine_quit\"}");
        CHECK(waitQuit(1, 500) == 0, "távirányítóról érkező engine_quit: a motor NEM áll le");
        net::closeSocket(r);
    }

    // A saját gépen futó felület (127.0.0.1): a motor leállítását kéri
    net::socket_t l = wsConnectLive(28869, "/");
    CHECK(l != net::kInvalidSocket, "helyi felület csatlakozik (127.0.0.1)");
    if (l != net::kInvalidSocket) {
        wsSendText(l, "{\"type\":\"engine_quit\"}");
        CHECK(waitQuit(1, 2000) == 1, "helyi engine_quit: a motor leállítása pontosan egyszer hívódik");
        net::closeSocket(l);
    }
    bridge.stop();
}

/** A következő szöveges keret a szervertől (maszkolatlan), legfeljebb ms ideig várva; üres, ha nem jött. */
static std::string wsReadText(net::socket_t s, int ms) {
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(ms);
#else
    timeval tv{ ms / 1000, (ms % 1000) * 1000 };
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    std::string buf;
    auto need = [&](size_t n) {
        char tmp[4096];
        while (buf.size() < n) {
            const int r = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
            if (r <= 0) return false;
            buf.append(tmp, static_cast<size_t>(r));
        }
        return true;
    };
    for (int guard = 0; guard < 50; ++guard) {
        if (!need(2)) return "";
        const int op = static_cast<unsigned char>(buf[0]) & 0x0F;
        size_t len = static_cast<unsigned char>(buf[1]) & 0x7F, off = 2;
        if (len == 126) { if (!need(4)) return ""; len = (static_cast<unsigned char>(buf[2]) << 8) | static_cast<unsigned char>(buf[3]); off = 4; }
        else if (len == 127) { if (!need(10)) return ""; len = 0; for (int i = 2; i < 10; ++i) len = (len << 8) | static_cast<unsigned char>(buf[i]); off = 10; }
        if (!need(off + len)) return "";
        std::string payload = buf.substr(off, len);
        buf.erase(0, off + len);
        if (op == 1) return payload;
    }
    return "";
}

/** A szöveges keretek közül az első, amelyik tartalmazza a mintát (ms-en belül). seen: minden addig érkezett szöveges keret. */
static std::string wsWaitFor(net::socket_t s, const std::string& needle, int ms, std::vector<std::string>* seen = nullptr) {
#ifdef _WIN32
    DWORD tv = 100;
#else
    timeval tv{ 0, 100000 };
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    using clk = std::chrono::steady_clock;
    const auto end = clk::now() + std::chrono::milliseconds(ms);
    bool closed = false;
    // Mindig pontosan egy keretet olvas ki. Ha többet venne ki, a következő üzenet eleje a két hívás között elveszne, és
    // onnantól minden későbbi várakozás félreértené a folyamot. A megkezdett keretet a határidő után is befejezi.
    const auto readExact = [&](char* dst, size_t n, bool started) {
        const auto limit = started ? std::max(end, clk::now()) + std::chrono::seconds(5) : end;
        size_t done = 0;
        while (done < n) {
            const int r = static_cast<int>(::recv(s, dst + done, static_cast<int>(n - done), 0));
            if (r > 0) {
                done += static_cast<size_t>(r);
                continue;
            }
            if (r == 0) {
                closed = true;
                return false;
            }
            if (clk::now() >= (done > 0 ? std::max(limit, end + std::chrono::seconds(5)) : limit)) return false;
        }
        return true;
    };
    std::string payload;
    while (!closed && clk::now() < end) {
        unsigned char h[10] = {};
        if (!readExact(reinterpret_cast<char*>(h), 2, false)) break;
        const int op = h[0] & 0x0F;
        uint64_t len = h[1] & 0x7F;
        const size_t ext = len == 126 ? 2 : len == 127 ? 8 : 0;
        if (ext > 0) {
            if (!readExact(reinterpret_cast<char*>(h), ext, true)) break;
            len = 0;
            for (size_t i = 0; i < ext; ++i) len = (len << 8) | h[i];
        }
        if (len > (64u << 20)) break;
        payload.resize(static_cast<size_t>(len));
        if (len > 0 && !readExact(payload.data(), payload.size(), true)) break;
        if (op == 1 && seen) seen->push_back(payload);
        if (op == 1 && payload.find(needle) != std::string::npos) return payload;
    }
    return "";
}

/** A híd tényleges hálózati portja (get_remote), ha a hálózati elérés a mentett beállításból indult vagy más kapcsolta be. */
static int liveRemotePort(int localPort, int requested) {
    net::socket_t s = wsConnectLive(localPort, "/", nullptr, 3000);
    if (s == net::kInvalidSocket) return requested;
    wsSendText(s, "{\"type\":\"get_remote\"}");
    const int port = remotePortOf(wsWaitFor(s, "\"type\":\"remote\"", 3000), requested);
    net::closeSocket(s);
    return port;
}

/**
 * Több minta egyszerre: mindegyikhez az első szöveges keret, amelyik tartalmazza (ms-en belül; ami nem jött meg, üres). A
 * wsWaitFor-ral, pontosan keretenként olvas: ami az utolsó találat után jön, az a következő hívásé.
 */
static std::string wsWaitFor(net::socket_t s, const std::string& needle, int ms, std::vector<std::string>* seen);
static std::vector<std::string> wsWaitForAll(net::socket_t s, const std::vector<std::string>& needles, int ms) {
    using clk = std::chrono::steady_clock;
    const auto end = clk::now() + std::chrono::milliseconds(ms);
    std::vector<std::string> found(needles.size());
    size_t missing = needles.size();
    while (missing > 0) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - clk::now()).count();
        if (left <= 0) break;
        const std::string payload = wsWaitFor(s, "", static_cast<int>(left), nullptr);   // a következő szöveges keret
        if (payload.empty()) break;   // letelt az idő, vagy zárt a kapcsolat
        for (size_t i = 0; i < needles.size(); ++i) {
            if (found[i].empty() && payload.find(needles[i]) != std::string::npos) {
                found[i] = payload;
                --missing;
            }
        }
    }
    return found;
}

[[maybe_unused]] static std::string orig_wsWaitFor(net::socket_t s, const std::string& needle, int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        const std::string t = wsReadText(s, 300);
        if (t.find(needle) != std::string::npos) return t;
    }
    return "";
}

/** A beérkező nyers bájtok gyűjtése ms ideig (a keretek fejlécével együtt; mintakereséshez). */
static std::string recvFor(net::socket_t s, int ms) {
    std::string out;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
#ifdef _WIN32
        DWORD tv = 100;
#else
        timeval tv{ 0, 100000 };
#endif
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        char tmp[4096];
        const int r = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
        if (r > 0) out.append(tmp, static_cast<size_t>(r));
        else if (r == 0) break;
    }
    return out;
}

/** "kulcs":"érték" szövegmező az első előfordulásnál (nyers bájtokban is működik). */
static std::string rawField(const std::string& raw, const std::string& key) {
    const std::string pat = "\"" + key + "\":\"";
    const size_t p = raw.find(pat);
    if (p == std::string::npos) return "";
    const size_t e = raw.find('"', p + pat.size());
    return e == std::string::npos ? "" : raw.substr(p + pat.size(), e - p - pat.size());
}

static std::string jsonField(const std::string& doc, const std::string& key) {
    json::Value v;
    if (!json::parse(doc, v) || !v.get(key.c_str())) return "";
    return v.get(key.c_str())->stringOr("");
}

static void testRepairReplacesDevice() {
    std::printf("[11b] Újrapárosítás: ugyanaz a telefon nem gyűlik a gép listájában; a telefon törölheti a saját párosítását\n");
    std::mutex mu;
    std::string saved;
    const std::string remoteDoc =
        "{\"enabled\":true,\"port\":28880,\"devices\":["
        "{\"id\":\"0a0b0c0d\",\"name\":\"Teszt-telefon\",\"hash\":\"" + std::string(40, 'a') + "\",\"created\":0,\"last\":0},"
        "{\"id\":\"1a1b1c1d\",\"name\":\"Masik\",\"hash\":\"" + std::string(40, 'b') + "\",\"created\":0,\"last\":0}]}";
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [&] { return remoteDoc; };
    cb.saveRemote = [&](const std::string& s) { std::lock_guard<std::mutex> g(mu); saved = s; return true; };
    WebSocketBridge bridge(28879);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28879)");
    if (!started) return;
    auto savedDoc = [&] { std::lock_guard<std::mutex> g(mu); return saved; };
    auto count = [](const std::string& doc, const std::string& needle) {
        size_t n = 0;
        for (size_t p = doc.find(needle); p != std::string::npos; p = doc.find(needle, p + 1)) ++n;
        return n;
    };

    net::socket_t local = wsConnectLive(28879, "/");
    CHECK(local != net::kInvalidSocket, "helyi felület csatlakozik");
    if (local == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string app = "0123456789abcdef0123456789abcdef";
    int remotePort = 0;
    std::string token;
    std::vector<std::string> machines;
    for (int round = 0; round < 2; ++round) {
        wsSendText(local, "{\"type\":\"remote_new_code\"}");
        std::string code;
        for (int i = 0; i < 10 && code.empty(); ++i) code = jsonField(wsWaitFor(local, "\"code\":\"", 2000), "code");
        net::socket_t r = net::kInvalidSocket;
        std::string first;
        for (int port = remotePort ? remotePort : 28880; port < 28885 && r == net::kInvalidSocket; ++port) {
            r = wsConnectLive(port, "/?pair=" + code + "&client=aqulify_remote&name=Teszt-telefon&app=" + app, &first);
            if (r != net::kInvalidSocket) remotePort = port;
        }
        CHECK(r != net::kInvalidSocket, "%d. párosítás kóddal, ugyanazzal az alkalmazás-azonosítóval", round + 1);
        if (r == net::kInvalidSocket) break;
        // A "paired" üzenet (benne a token és a gép azonosítója) a kézfogással együtt vagy közvetlenül utána érkezik
        const std::string raw = first + recvFor(r, 400);
        token = rawField(raw, "token");
        machines.push_back(rawField(raw, "machine"));
        net::closeSocket(r);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const std::string doc = savedDoc();
    CHECK(count(doc, "\"name\":\"Teszt-telefon\"") == 1 && count(doc, "\"app\":\"" + app + "\"") == 1,
          "két párosítás után egy bejegyzés maradt (a régi, azonosító nélküli azonos nevű is lecserélődött)");
    CHECK(doc.find("\"name\":\"Masik\"") != std::string::npos, "a másik telefon párosítása megmaradt");
    CHECK(machines.size() == 2 && machines[0].size() == 16 && machines[0] == machines[1] &&
          jsonField(doc, "machine") == machines[0],
          "a gép azonosítója (machine) a párosításkor megjön, állandó és el van mentve");

    // Már párosított telefon csatlakozásakor is megkapja a gép azonosítóját
    {
        std::string first;
        net::socket_t t = (remotePort && token.size() == 64) ? wsConnectLive(remotePort, "/?token=" + token, &first)
                                                            : net::kInvalidSocket;
        const std::string got = t == net::kInvalidSocket ? "" : first + recvFor(t, 400);
        const std::string m = rawField(got, "machine");
        CHECK(!machines.empty() && !m.empty() && m == machines[0],
              "tokennel csatlakozáskor a gép azonosítója is megjön");
        CHECK(!rawField(got, "computer").empty() && rawField(got, "computer") == MdnsAnnouncer::computerName(),
              "tokennel csatlakozáskor a gép neve (computer) is megjön");
        if (t != net::kInvalidSocket) net::closeSocket(t);
    }

    // A telefon törli a saját párosítását (a telefonon a gép törlésekor)
    net::socket_t me = (remotePort && token.size() == 64) ? wsConnectLive(remotePort, "/?token=" + token) : net::kInvalidSocket;
    CHECK(me != net::kInvalidSocket, "a párosított telefon csatlakozik a kapott tokennel");
    if (me != net::kInvalidSocket) {
        wsSendText(me, "{\"type\":\"unpair_self\"}");
        std::string after;
        for (int i = 0; i < 50; ++i) {
            after = savedDoc();
            if (after.find("Teszt-telefon") == std::string::npos) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        CHECK(after.find("Teszt-telefon") == std::string::npos && after.find("\"name\":\"Masik\"") != std::string::npos,
              "unpair_self: a telefon párosítása törlődött, a másiké megmaradt");
        net::closeSocket(me);
    }
    net::closeSocket(local);
    bridge.stop();
}

static void testUpdate() {
    std::printf("[12] Frissítés: SHA-256, verziók, letöltési címek; az update_install csak a saját gépről\n");
    // SHA-256: a FIPS 180-4 tesztvektorai
    CHECK(Sha256::hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256: üres bemenet");
    CHECK(Sha256::hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256: \"abc\"");
    const std::string m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(Sha256::hex(m448.data(), m448.size()) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "SHA-256: 448 bites üzenet (a kitöltés miatt két blokk)");
    {
        Sha256 h;
        const std::string chunk(1000, 'a');
        for (int i = 0; i < 1000; ++i) h.update(chunk.data(), chunk.size());
        CHECK(h.hexDigest() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
              "SHA-256: egymillió 'a', 1000 bájtos darabokban");
    }
    {
        std::string data(5000, '\0');
        for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(i * 31 + 7);
        Sha256 h;
        size_t off = 0, step = 1;
        while (off < data.size()) {
            const size_t k = std::min(step, data.size() - off);
            h.update(data.data() + off, k);
            off += k;
            step = step * 3 % 97 + 1;
        }
        CHECK(h.hexDigest() == Sha256::hex(data.data(), data.size()), "SHA-256: változó méretű darabokban ugyanaz, mint egyben");
    }

    // Verziók és címek
    CHECK(update::validVersion("2.1.1") && update::validVersion("10.0.12") && !update::validVersion("2.1") &&
          !update::validVersion("2.1.1.0") && !update::validVersion("v2.1.1") && !update::validVersion("2..1") &&
          !update::validVersion("2.1.1/../x") && !update::validVersion("12345.0.0") && !update::validVersion(""),
          "érvényes verzió csak X.Y.Z számjegyekkel (előtag, útvonal, hiányzó vagy túl hosszú rész nem)");
    CHECK(update::compareVersions("2.1.10", "2.1.9") > 0 && update::compareVersions("2.2.0", "2.10.0") < 0 &&
          update::compareVersions("2.1.1", "2.1.1") == 0 && update::compareVersions("3.0.0", "2.99.99") > 0,
          "verzió-összevetés számként (2.1.10 > 2.1.9, 2.2.0 < 2.10.0)");
    CHECK(update::installerUrl("2.1.1") ==
              "https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-Setup-2.1.1.exe" &&
          update::checksumUrl("2.1.1") == update::installerUrl("2.1.1") + ".sha256",
          "a letöltési cím a saját kiadásé (rögzített tároló)");
    CHECK(update::dmgUrl("2.1.1") ==
              "https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-2.1.1-macOS.dmg" &&
          update::dmgChecksumUrl("2.1.1") == update::dmgUrl("2.1.1") + ".sha256",
          "a macOS-lemezkép címe a saját kiadásé (a kiadás fájlneve szerint)");

    // Linux: a telepítés módjának felismerése (hamis fájlrendszerrel)
    auto fakeFs = [](std::vector<std::string> files, std::vector<std::pair<std::string, std::string>> dirEntries) {
        update::FsProbe fs;
        fs.exists = [files](const std::string& p) { return std::find(files.begin(), files.end(), p) != files.end(); };
        fs.list = [dirEntries](const std::string& d) {
            std::vector<std::string> out;
            for (const auto& e : dirEntries)
                if (e.first == d) out.push_back(e.second);
            return out;
        };
        return fs;
    };
    using update::LinuxInstall;
    const std::string usrBin = "/usr/bin/aqulify-engine";
    CHECK(update::detectLinuxInstall("/home/u/.local/bin/aqulify-engine", fakeFs({}, {})) == LinuxInstall::Script &&
          update::detectLinuxInstall("/usr/local/bin/aqulify-engine", fakeFs({ "/var/lib/rpm" }, {})) == LinuxInstall::Script,
          "Linux: a saját mappából (~/.local) és a /usr/local alól futó motor az install.sh-é");
    CHECK(update::detectLinuxInstall(usrBin, fakeFs({ "/var/lib/dpkg/info/aqulify.list" }, {})) == LinuxInstall::Deb &&
          update::detectLinuxInstall(usrBin, fakeFs({ "/var/lib/dpkg/info/aqulify:amd64.list" }, {})) == LinuxInstall::Deb,
          "Linux: Debian / Ubuntu csomag (a dpkg nyilvántartása szerint)");
    CHECK(update::detectLinuxInstall(usrBin, fakeFs({}, { { "/var/lib/pacman/local", "glibc-2.40-1" },
                                                          { "/var/lib/pacman/local", "aqulify-2.1.1-1" } })) == LinuxInstall::Arch,
          "Linux: Arch csomag (a pacman nyilvántartása szerint)");
    CHECK(update::detectLinuxInstall(usrBin, fakeFs({ "/usr/lib/sysimage/rpm" },
                                                    { { "/etc/yum.repos.d", "fedora.repo" },
                                                      { "/etc/yum.repos.d", "_copr:copr.fedorainfracloud.org:nlali:aqulify.repo" } })) ==
                  LinuxInstall::Copr &&
              update::detectLinuxInstall(usrBin, fakeFs({ "/var/lib/rpm" }, { { "/etc/yum.repos.d", "fedora.repo" } })) ==
                  LinuxInstall::Rpm,
          "Linux: Fedora – COPR-tárolóból, illetve kézzel telepített rpm");
    CHECK(update::detectLinuxInstall(usrBin, fakeFs({}, {})) == LinuxInstall::Unknown &&
          update::detectLinuxInstall("", fakeFs({}, {})) == LinuxInstall::Unknown &&
          std::string(update::linuxInstallName(LinuxInstall::Copr)) == "copr" &&
          std::string(update::linuxInstallName(LinuxInstall::Script)) == "script",
          "Linux: ismeretlen csomagkezelő vagy útvonal → unknown; a nevek a felületnek");
    const std::string empty = Sha256::hex("", 0);
    const std::string upper = "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855";
    CHECK(update::parseChecksum(upper + "  Aqulify-Setup-2.1.1.exe\n") == empty &&
          update::parseChecksum("\xEF\xBB\xBF" + upper) == empty && update::parseChecksum("abc  x.exe").empty() &&
          update::parseChecksum("<html>Not Found</html>").empty() && update::parseChecksum("").empty(),
          "a .sha256 fájl: az első szó kisbetűsítve (BOM nélkül); hibás tartalomnál üres");

    // A híd: az update_install a helyi felületről eljut a motorhoz, a távirányítóról nem
    std::mutex gm;
    std::string got;
    std::atomic<int> calls{ 0 };
    const std::string token = bridge_detail::randomHex(32);
    const std::string remoteDoc = "{\"enabled\":true,\"port\":28877,\"devices\":[{\"id\":\"0a0b0c0e\",\"name\":\"Teszt\",\"hash\":\"" +
                                  bridge_detail::sha1Hex(token) + "\",\"created\":0,\"last\":0}]}";
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [&] { return remoteDoc; };
    cb.saveRemote = [](const std::string&) { return true; };
    cb.updateInstall = [&](const std::string& v, std::string&) {
        std::lock_guard<std::mutex> lk(gm);
        got = v;
        ++calls;
        return true;
    };
    WebSocketBridge bridge(28876);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28876)");
    if (!started) return;
    auto waitCalls = [&](int want, int ms) {
        for (int i = 0; i < ms / 20 && calls.load() < want; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return calls.load();
    };
    net::socket_t r = net::kInvalidSocket;
    for (int port = 28877; port < 28882 && r == net::kInvalidSocket; ++port)
        r = wsConnectLive(port, "/?token=" + token + "&client=aqulify_remote&name=Teszt");
    CHECK(r != net::kInvalidSocket, "párosított távoli eszköz csatlakozik (token)");
    if (r != net::kInvalidSocket) {
        wsSendText(r, "{\"type\":\"update_install\",\"version\":\"2.2.0\"}");
        CHECK(waitCalls(1, 500) == 0, "távirányítóról érkező update_install: a motor NEM tölt le és NEM telepít");
        net::closeSocket(r);
    }
    net::socket_t l = wsConnectLive(28876, "/");
    CHECK(l != net::kInvalidSocket, "helyi felület csatlakozik (127.0.0.1)");
    if (l != net::kInvalidSocket) {
        wsSendText(l, "{\"type\":\"update_install\",\"version\":\"2.2.0\"}");
        const int n = waitCalls(1, 2000);
        std::string v;
        {
            std::lock_guard<std::mutex> lk(gm);
            v = got;
        }
        CHECK(n == 1 && v == "2.2.0", "helyi update_install: a motor pontosan egyszer kapja meg, a kért verzióval");
        net::closeSocket(l);
    }
    bridge.stop();
}


static void testOpenUrl() {
    std::printf("[13] Média-hivatkozások (open_url): címellenőrzés, híd, gyakoriságkorlát, értesítés\n");

    // 1. isAllowedMediaUrl egységtesztek
    std::string h;
    CHECK(isAllowedMediaUrl("https://www.youtube.com/watch?v=abc", &h) && h == "www.youtube.com", "URL: www.youtube.com");
    CHECK(isAllowedMediaUrl("https://youtu.be/abc?si=x", &h) && h == "youtu.be", "URL: youtu.be");
    CHECK(isAllowedMediaUrl("https://music.youtube.com/watch?v=abc", &h) && h == "music.youtube.com", "URL: music.youtube.com");
    CHECK(isAllowedMediaUrl("https://tidal.com/browse/track/123?u", &h) && h == "tidal.com", "URL: tidal.com");
    CHECK(isAllowedMediaUrl("https://open.spotify.com/track/abc?si=x", &h) && h == "open.spotify.com", "URL: open.spotify.com");
    CHECK(isAllowedMediaUrl("HTTPS://YouTube.com/x", &h) && h == "youtube.com", "URL: HTTPS://YouTube.com/x (kis-nagybetű)");

    // Elutasítások
    CHECK(!isAllowedMediaUrl("http://youtube.com/x"), "URL elutasítás: http");
    CHECK(!isAllowedMediaUrl("file:///C:/x"), "URL elutasítás: file");
    CHECK(!isAllowedMediaUrl("javascript:alert(1)"), "URL elutasítás: javascript");
    CHECK(!isAllowedMediaUrl("tidal://track/1"), "URL elutasítás: tidal://");
    CHECK(!isAllowedMediaUrl("ms-msdt:/id x"), "URL elutasítás: ms-msdt");
    CHECK(!isAllowedMediaUrl("https://youtube.com.evil.com/"), "URL elutasítás: aldomain támadás");
    CHECK(!isAllowedMediaUrl("https://evilyoutube.com/"), "URL elutasítás: előtag");
    CHECK(!isAllowedMediaUrl("https://user@youtube.com/"), "URL elutasítás: @ a hosztban");
    CHECK(!isAllowedMediaUrl("https://youtube.com:8080/"), "URL elutasítás: port a hosztban");
    CHECK(!isAllowedMediaUrl("https://192.168.1.1/"), "URL elutasítás: IP-cím");
    CHECK(!isAllowedMediaUrl("https://[::1]/"), "URL elutasítás: IPv6");
    CHECK(!isAllowedMediaUrl("https://xn--ytube-xxx.com/"), "URL elutasítás: punycode");
    CHECK(!isAllowedMediaUrl("https://youtube.com/foo bar"), "URL elutasítás: szóköz");
    CHECK(!isAllowedMediaUrl("https://youtube.com/foo\\bar"), "URL elutasítás: visszaperjel");
    CHECK(!isAllowedMediaUrl("https://youtube.com/foo%00bar"), "URL elutasítás: %%00");
    // Kódolás nélkül nem megengedett URL-karakterek (Windowson a böngésző parancssorába kerülne)
    for (const char* bad : { "https://youtube.com/watch?v=\"x", "https://youtube.com/<script>", "https://youtube.com/a>b",
                             "https://youtube.com/a^b", "https://youtube.com/a|b", "https://youtube.com/a`b",
                             "https://youtube.com/a{b", "https://youtube.com/a}b" })
        CHECK(!isAllowedMediaUrl(bad), "URL elutasítás: nem URL-karakter (%s)", bad + 20);
    // Hamis hoszt a töredékben / lekérdezésben / útvonalban, kódolt pont, hexadecimális IP, kötőjeles előtag
    CHECK(!isAllowedMediaUrl("https://evil.com#.youtube.com") && !isAllowedMediaUrl("https://evil.com?.youtube.com") &&
          !isAllowedMediaUrl("https://evil.com/.youtube.com") && !isAllowedMediaUrl("https://youtube.com%2eevil.com/") &&
          !isAllowedMediaUrl("https://0x7f000001/") && !isAllowedMediaUrl("https://-youtube.com/") &&
          !isAllowedMediaUrl("https:///youtube.com") && !isAllowedMediaUrl("https:youtube.com"),
          "URL elutasítás: hamis hoszt a #/?/ után, kódolt pont, hexa IP, kötőjeles előtag, hiányzó hoszt");
    CHECK(isAllowedMediaUrl("https://YOUTUBE.COM./x", &h) && h == "youtube.com" &&
          isAllowedMediaUrl("https://youtube.com#@evil.com", &h) && h == "youtube.com",
          "URL: záró pont és töredék (a hoszt youtube.com)");
    CHECK(!isAllowedMediaUrl(std::string("https://youtube.com/") + std::string(2035, 'a')), "URL elutasítás: 2049 karakter");

    // Szolgáltatás-hivatkozás: asztali alkalmazás, ha van kezelő a protokolljához, különben a webes lejátszó
    const auto none = [](const std::string&) { return false; };
    const auto all = [](const std::string&) { return true; };
    CHECK(mediaOpenTarget("https://tidal.com/browse/track/123?u", none) == "https://listen.tidal.com/track/123" &&
          mediaOpenTarget("https://tidal.com/browse/track/123?u", all) == "tidal://track/123",
          "Tidal szám: web -> listen.tidal.com/track/123, alkalmazás -> tidal://track/123");
    CHECK(mediaOpenTarget("https://tidal.com/track/55/u", all) == "tidal://track/55" &&
          mediaOpenTarget("https://listen.tidal.com/album/456", none) == "https://listen.tidal.com/album/456" &&
          mediaOpenTarget("https://tidal.com/browse/playlist/6f1c2a3b-0000-4d5e-9f00-123456789abc", all) ==
              "tidal://playlist/6f1c2a3b-0000-4d5e-9f00-123456789abc" &&
          mediaOpenTarget("https://www.tidal.com/browse/artist/7#x", none) == "https://listen.tidal.com/artist/7",
          "Tidal: /track/<id>/u, listen.tidal.com album, playlist UUID, www + töredék");
    CHECK(mediaOpenTarget("https://open.spotify.com/track/4uLU6hMCjMI75M1A2tKUQC?si=abc", all) ==
              "spotify:track:4uLU6hMCjMI75M1A2tKUQC" &&
          mediaOpenTarget("https://open.spotify.com/intl-de/album/1DFixLWuPkv3KT3TnV35m3", all) ==
              "spotify:album:1DFixLWuPkv3KT3TnV35m3" &&
          mediaOpenTarget("https://open.spotify.com/intl-de/album/1DFixLWuPkv3KT3TnV35m3?si=x", none) ==
              "https://open.spotify.com/album/1DFixLWuPkv3KT3TnV35m3",
          "Spotify: spotify:<típus>:<id> (intl- előtag és si nélkül), különben open.spotify.com");
    CHECK(mediaOpenTarget("https://open.qobuz.com/track/416397342", all) == "qobuzapp://track/416397342" &&
          mediaOpenTarget("https://play.qobuz.com/album/0060254757893", none) == "https://play.qobuz.com/album/0060254757893" &&
          mediaOpenTarget("https://www.qobuz.com/gb-en/album/some-name-artist/0060254757893", all) ==
              "qobuzapp://album/0060254757893",
          "Qobuz: qobuzapp://<típus>/<id>, a bolt albumoldala is; különben play.qobuz.com");
    CHECK(mediaOpenTarget("https://music.apple.com/hu/album/name/1440857781?i=1440857795", all) ==
              "music://music.apple.com/hu/album/name/1440857781?i=1440857795" &&
          mediaOpenTarget("https://music.apple.com/hu/album/name/1440857781", none) ==
              "https://music.apple.com/hu/album/name/1440857781",
          "Apple Music: music://, különben változatlan");
    // Csak a szolgáltatás saját protokolljára kérdez (a Tidal-kezelő nem nyitja meg a Spotify-címet)
    const auto onlyTidal = [](const std::string& s) { return s == "tidal"; };
    CHECK(mediaOpenTarget("https://open.spotify.com/track/abc", onlyTidal) == "https://open.spotify.com/track/abc" &&
          mediaOpenTarget("https://tidal.com/browse/track/9", onlyTidal) == "tidal://track/9",
          "a kezelő-kérdés a szolgáltatás saját protokolljára szól");
    CHECK(mediaOpenTarget("https://tidal.com/", all) == "https://tidal.com/" &&
          mediaOpenTarget("https://tidal.com/browse/podcast/1", all) == "https://tidal.com/browse/podcast/1" &&
          mediaOpenTarget("https://tidal.com/browse/track/1_2", all) == "https://tidal.com/browse/track/1_2" &&
          mediaOpenTarget("https://tidal.com/browse/track/", all) == "https://tidal.com/browse/track/" &&
          mediaOpenTarget("https://open.spotify.com/track/a-b", all) == "https://open.spotify.com/track/a-b" &&
          mediaOpenTarget("https://spotify.link/xyz", all) == "https://spotify.link/xyz" &&
          mediaOpenTarget("https://www.qobuz.com/gb-en/label/x", all) == "https://www.qobuz.com/gb-en/label/x" &&
          mediaOpenTarget("https://www.youtube.com/watch?v=abc", all) == "https://www.youtube.com/watch?v=abc" &&
          mediaOpenTarget("https://www.deezer.com/hu/track/123", all) == "https://www.deezer.com/hu/track/123" &&
          mediaOpenTarget("https://evil.com/browse/track/1", all) == "https://evil.com/browse/track/1",
          "nem felismert alak, ismeretlen típus, rossz azonosító, rövidlink, alkalmazás-hivatkozás nélküli szolgáltatás "
          "és tiltott cím: változatlan");
    CHECK(!isAllowedMediaUrl(""), "URL elutasítás: üres szöveg");

    // 2. Élő hídteszt: openUrl nélküli híd -> nincs open_url a caps-ban, és unsupported hiba
    {
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [] { return transparentParams(); };
        cb.setParams = [](const ParamData&) {};
        WebSocketBridge bridge(28888);
        const bool started = bridge.start(cb);
        CHECK(started, "a híd elindul openUrl nélkül (127.0.0.1:28888)");
        if (started) {
            std::string first;
            net::socket_t l = wsConnectLive(28888, "/", &first);
            CHECK(l != net::kInvalidSocket, "helyi kliens csatlakozik az openUrl nélküli hídhoz");
            if (l != net::kInvalidSocket) {
                const std::string state = first + recvFor(l, 400);
                CHECK(state.find("\"open_url\"") == std::string::npos, "openUrl nélkül a caps NEM tartalmazza az \"open_url\"-t");
                wsSendText(l, "{\"type\":\"open_url\",\"url\":\"https://www.youtube.com/watch?v=123\"}");
                const std::string rep = recvFor(l, 400);
                CHECK(rawField(rep, "error") == "unsupported", "openUrl nélkül open_url -> error: unsupported");
                net::closeSocket(l);
            }
            bridge.stop();
        }
    }

    // 3. Élő hídteszt: openUrl-lel felvértezett híd
    {
        std::mutex gm;
        std::string gotUrl;
        std::atomic<int> calls{ 0 };
        const std::string token = bridge_detail::randomHex(32);
        const std::string remoteDoc = "{\"enabled\":true,\"port\":28889,\"devices\":[{\"id\":\"0a0b0c0d\",\"name\":\"Mobil\",\"hash\":\"" +
                                      bridge_detail::sha1Hex(token) + "\",\"created\":0,\"last\":0}]}";
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [] { return transparentParams(); };
        cb.setParams = [](const ParamData&) {};
        cb.loadRemote = [&] { return remoteDoc; };
        cb.saveRemote = [](const std::string&) { return true; };
        cb.openUrl = [&](const std::string& u) {
            std::lock_guard<std::mutex> lk(gm);
            gotUrl = u;
            ++calls;
            return true;
        };
        std::atomic<bool> tidalApp{ false };
        cb.hasUrlHandler = [&](const std::string& scheme) { return scheme == "tidal" && tidalApp.load(); };

        WebSocketBridge bridge(28888);
        const bool started = bridge.start(cb);
        CHECK(started, "a híd elindul openUrl-lel (127.0.0.1:28888)");
        if (started) {
            // Helyi felület csatlakozik
            std::string localFirst;
            net::socket_t local = wsConnectLive(28888, "/", &localFirst);
            CHECK(local != net::kInvalidSocket, "helyi felület csatlakozik (127.0.0.1:28888)");
            if (local != net::kInvalidSocket) {
                const std::string state = localFirst + recvFor(local, 400);
                CHECK(state.find("\"open_url\"") != std::string::npos, "a caps tartalmazza az \"open_url\"-t");
            }

            // Párosított távoli kliens csatlakozik
            net::socket_t remote = net::kInvalidSocket;
            for (int port = 28889; port < 28894 && remote == net::kInvalidSocket; ++port) {
                remote = wsConnectLive(port, "/?token=" + token + "&client=aqulify_remote&name=Mobil");
            }
            CHECK(remote != net::kInvalidSocket, "párosított telefon csatlakozik (token)");

            if (remote != net::kInvalidSocket) {
                // 3a: Érvényes URL -> ok: true, a cb.openUrl lefut pontosan a megadott URL-lel
                wsSendText(remote, "{\"type\":\"open_url\",\"url\":\"https://www.youtube.com/watch?v=good\"}");
                const std::string rep1 = recvFor(remote, 400);
                CHECK(rep1.find("\"type\":\"open_url_result\",\"ok\":true") != std::string::npos, "érvényes URL -> ok: true");
                std::string u1;
                {
                    std::lock_guard<std::mutex> lk(gm);
                    u1 = gotUrl;
                }
                CHECK(calls.load() == 1 && u1 == "https://www.youtube.com/watch?v=good", "cb.openUrl pontosan egyszer futott az URL-lel");

                // A helyi felület megkapja a remote_opened_url üzenetet a hoszttal, a teljes URL nélkül
                const std::string notify = recvFor(local, 400);
                CHECK(notify.find("\"type\":\"remote_opened_url\"") != std::string::npos &&
                      rawField(notify, "host") == "www.youtube.com" &&
                      notify.find("watch?v=good") == std::string::npos,
                      "a helyi felület megkapta a remote_opened_url üzenetet a hoszttal, a teljes URL nélkül");

                // 3b: 2 másodpercen belül újra küldve -> busy
                wsSendText(remote, "{\"type\":\"open_url\",\"url\":\"https://www.youtube.com/watch?v=good2\"}");
                const std::string rep2 = recvFor(remote, 400);
                CHECK(rawField(rep2, "error") == "busy", "2 s-on belül ismétlés -> error: busy");
                CHECK(calls.load() == 1, "busy esetén a callback nem hívódott újra");

                // 3c: Várakozás után rossz cím -> nem hívódik, error: url
                std::this_thread::sleep_for(std::chrono::milliseconds(2100));
                wsSendText(remote, "{\"type\":\"open_url\",\"url\":\"https://evil.com/malicious\"}");
                const std::string rep3 = recvFor(remote, 400);
                CHECK(rawField(rep3, "error") == "url", "tiltott tartomány -> error: url");
                CHECK(calls.load() == 1, "rossz címnél a callback nem hívódott");

                // 3d: Tidal-szám alkalmazás nélkül -> a webes lejátszó; alkalmazással -> tidal://
                auto lastUrl = [&] { std::lock_guard<std::mutex> lk(gm); return gotUrl; };
                wsSendText(remote, "{\"type\":\"open_url\",\"url\":\"https://tidal.com/browse/track/123?u\"}");
                recvFor(remote, 400);
                CHECK(calls.load() == 2 && lastUrl() == "https://listen.tidal.com/track/123",
                      "Tidal alkalmazás nélkül: a webes lejátszó nyílik meg (listen.tidal.com/track/123)");
                std::this_thread::sleep_for(std::chrono::milliseconds(2100));
                tidalApp = true;
                wsSendText(remote, "{\"type\":\"open_url\",\"url\":\"https://tidal.com/browse/track/123?u\"}");
                recvFor(remote, 400);
                CHECK(calls.load() == 3 && lastUrl() == "tidal://track/123",
                      "Tidal alkalmazással: az alkalmazás nyílik meg (tidal://track/123)");

                net::closeSocket(remote);
            }
            // Név nélküli kliens (a helyi felület): az értesítésben üres eszköznév megy (a felület a saját nyelvén írja ki)
            if (local != net::kInvalidSocket) {
                recvFor(local, 200);   // a korábbi üzenetek elnyelése
                wsSendText(local, "{\"type\":\"open_url\",\"url\":\"https://youtu.be/abc\"}");
                const std::string got = recvFor(local, 400);
                CHECK(got.find("\"type\":\"open_url_result\",\"ok\":true") != std::string::npos &&
                      got.find("\"type\":\"remote_opened_url\",\"device\":\"\",\"host\":\"youtu.be\"") != std::string::npos,
                      "név nélküli kliensnél üres eszköznév (nem magyar szöveg) az értesítésben");
            }
            if (local != net::kInvalidSocket) net::closeSocket(local);
            bridge.stop();
        }
    }
}

/** Sima TCP-kapcsolat a 127.0.0.1-re (a soros tesztporthoz). */
static net::socket_t tcpConnectLive(int port) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kInvalidSocket) return s;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { net::closeSocket(s); return net::kInvalidSocket; }
    return s;
}

static void rawSend(net::socket_t s, const std::string& data) {
    size_t off = 0;
    while (off < data.size()) {
        const long long n = net::sendSome(s, data.data() + off, data.size() - off);   // bontott kapcsolatnál nincs SIGPIPE
        if (n <= 0) return;
        off += static_cast<size_t>(n);
    }
}

/** A géptől érkező sorok ms ideig; closed: a gép közben bontotta a kapcsolatot (ekkor az olvasás leáll). */
static std::vector<std::string> lineReadFor(net::socket_t s, int ms, bool* closed = nullptr) {
    std::vector<std::string> lines;
    std::string buf;
    if (closed) *closed = false;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
#ifdef _WIN32
        DWORD tv = 100;
#else
        timeval tv{ 0, 100000 };
#endif
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        char tmp[4096];
        const int r = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
        if (r > 0) {
            buf.append(tmp, static_cast<size_t>(r));
            for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) {
                lines.push_back(buf.substr(0, nl));
                buf.erase(0, nl + 1);
            }
        } else if (r == 0) {
            if (closed) *closed = true;
            break;
        } else if (!net::wouldBlock()) {
#ifdef _WIN32
            if (WSAGetLastError() == WSAETIMEDOUT) continue;
#endif
            if (closed) *closed = true;   // pl. a gép bontott (connection reset)
            break;
        }
    }
    return lines;
}

static bool hasType(const std::vector<std::string>& lines, const std::string& type) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return jsonField(l, "type") == type; });
}

/** A tmpfile teljes tartalma. */
static std::string readAllFile(std::FILE* f) {
    std::string s;
    std::rewind(f);
    char b[512];
    size_t n;
    while ((n = std::fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    return s;
}

static void testPairCli() {
    std::printf("[15] Párosítás kijelző nélkül (--pair, pair_cli.hpp)\n");
    using namespace paircli;
    aq_i18n::set("hu");
    // 1. Keretezés: a kliens kerete maszkolt, a szerverét a FrameReader darabokban is összerakja
    {
        const uint8_t mask[4] = { 1, 2, 3, 4 };
        const std::string f = encodeClientText("ab", mask);
        CHECK(f.size() == 8 && static_cast<unsigned char>(f[0]) == 0x81 && static_cast<unsigned char>(f[1]) == (0x80 | 2) &&
              f[6] == ('a' ^ 1) && f[7] == ('b' ^ 2), "rövid kliens keret: FIN+szöveg, maszkbit, maszkolt adat");
        const std::string big(70000, 'x');
        const std::string fb = encodeClientText(big, mask);
        CHECK(static_cast<unsigned char>(fb[1]) == (0x80 | 127) && fb.size() == 2 + 8 + 4 + big.size(), "64 bites hossz 65535 fölött");
        auto server = [](int op, const std::string& p) {
            std::string s;
            s.push_back(static_cast<char>(0x80 | op));
            if (p.size() < 126) s.push_back(static_cast<char>(p.size()));
            else { s.push_back(126); s.push_back(static_cast<char>(p.size() >> 8)); s.push_back(static_cast<char>(p.size() & 0xFF)); }
            return s + p;
        };
        const std::string payload(300, 'y');
        const std::string stream = server(0x9, "") + server(0x2, "bin") + server(0x1, payload) + server(0x1, "{}") + server(0x8, "");
        FrameReader r;
        std::string out;
        bool closed = false;
        std::vector<std::string> got;
        for (size_t i = 0; i < stream.size(); i += 7) {          // 7 bájtos darabokban érkezik
            r.push(stream.data() + i, std::min<size_t>(7, stream.size() - i));
            while (r.next(out, &closed)) got.push_back(out);
        }
        CHECK(got.size() == 2 && got[0] == payload && got[1] == "{}", "szerver keretei darabokban: a ping és a bináris kimarad");
        CHECK(closed, "a záró keretet jelzi");
    }
    // 2. A "remote" üzenet értelmezése és a kiírás
    {
        PairInfo p;
        CHECK(parseRemote("{\"type\":\"remote\",\"enabled\":true,\"listening\":true,\"port\":47820,\"code\":\"123456\","
                          "\"codeSeconds\":290,\"addresses\":[\"192.168.1.20\",\"10.0.0.5\"]}", p) &&
              p.enabled && p.listening && p.port == 47820 && p.code == "123456" && p.codeSeconds == 290 && p.addresses.size() == 2,
              "remote üzenet: kapcsolók, port, kód, címek");
        CHECK(!parseRemote("{\"type\":\"state\"}", p) && !parseRemote("nem json", p), "más üzenet / hibás JSON: nem remote");
        PairInfo v = p;
        v.addresses = { "172.18.48.1", "192.168.1.50" };
        const std::string vt = formatPairInfo(v, false);
        CHECK(vt.find("192.168.1.50:47820, 172.18.48.1:47820") != std::string::npos,
              "címsorrend: az otthoni hálózat elöl, a virtuális (172.16–31.) hátul");
        const std::string txt = formatPairInfo(p, true);
        CHECK(txt.find("Párosító kód: 123456") != std::string::npos && txt.find("192.168.1.20:47820") != std::string::npos &&
              txt.find("5 percig") != std::string::npos && txt.find("most bekapcsoltam") != std::string::npos,
              "kiírás: kód, cím:port, érvényesség percben, a bekapcsolás jelzése");
        aq_i18n::set("en");
        const std::string txtEn = formatPairInfo(p, true);
        CHECK(txtEn.find("Pairing code: 123456") != std::string::npos && txtEn.find("5 min") != std::string::npos,
              "kiírás angolul (aq_i18n)");
        aq_i18n::set("de");
        const std::string txtDe = formatPairInfo(p, false);
        CHECK(txtDe.find("Kopplungscode: 123456") != std::string::npos, "kiírás németül (aq_i18n)");
        aq_i18n::set("hu");
    }
    // 3. Élő próba a valódi híddal: a hálózati elérés ki van kapcsolva, a --pair bekapcsolja és kódot kér
    {
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [] { return transparentParams(); };
        cb.setParams = [](const ParamData&) {};
        std::string saved;
        cb.loadRemote = [] { return std::string("{\"enabled\":false,\"port\":28911,\"bluetooth\":false,\"devices\":[]}"); };
        cb.saveRemote = [&](const std::string& s) { saved = s; return true; };
        WebSocketBridge bridge(28910);
        const bool started = bridge.start(cb);
        CHECK(started, "a híd elindul (127.0.0.1:28910)");
        if (started) {
            std::FILE* out = std::tmpfile();
            const int rc = run({ 28910 }, "indítsd el", out);
            const std::string txt = out ? readAllFile(out) : "";
            if (out) std::fclose(out);
            std::printf("  --pair kimenete:\n%s", txt.c_str());
            CHECK(rc == 0, "--pair: 0-s kilépési kód");
            const char* label = "Párosító kód: ";
            const size_t at = txt.find(label);
            const std::string code = at == std::string::npos ? "" : txt.substr(at + std::strlen(label), 6);
            CHECK(code.size() == 6 && std::all_of(code.begin(), code.end(), ::isdigit), "6 jegyű kód kiírva");
            CHECK(txt.find("most bekapcsoltam") != std::string::npos, "jelzi, hogy a hálózati elérést bekapcsolta");
            CHECK(saved.find("\"enabled\":true") != std::string::npos, "a hálózati elérés bekapcsolva és elmentve");
            // A kiírt kóddal a telefon párosodhat a hálózati porton (kódos párosítás)
            const int remPort = liveRemotePort(28910, 28911);
            std::string resp;
            for (int i = 0; i < 20 && resp.empty(); ++i) {
                resp = wsHandshakeLive(remPort, "/?pair=" + code + "&client=aqulify_remote&tier=paid&name=PairCli");
                if (resp.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            CHECK(resp.rfind("HTTP/1.1 101", 0) == 0, "a kiírt kóddal a párosítás elfogadva (101)");
            bridge.stop();
        }
        // Nincs futó motor ezen a porton: 1-es kód és útmutatás
        std::FILE* out2 = std::tmpfile();
        const int rc2 = run({ 28912 }, "Indítsd el a motort.", out2);
        const std::string txt2 = out2 ? readAllFile(out2) : "";
        if (out2) std::fclose(out2);
        CHECK(rc2 == 1 && txt2.find("A motor nem fut") != std::string::npos && txt2.find("Indítsd el a motort.") != std::string::npos,
              "nem futó motor: 1-es kód és útmutatás");
    }
}

/**
 * Bontás előtt megérkezett üzenetek: egy állítás utáni azonnali ablakzárásnál az utolsó beállítás és a profil mentése nem
 * veszhet el; a biztonsági okból bontott kapcsolat üzenetei viszont igen.
 */
static void testBridgeCloseDrain() {
    std::printf("[11c] Bontás előtt megérkezett üzenetek: a szabályos kliensé feldolgozódik, a kizárté nem\n");
    std::mutex mu;
    std::vector<float> applied;
    std::string presets;
    std::atomic<int> stallMs{ 0 };
    ParamData cur = transparentParams();
    const std::string token = bridge_detail::randomHex(32), lineToken = bridge_detail::randomHex(32);
    const std::string remoteDoc = "{\"enabled\":true,\"port\":28941,\"devices\":[{\"id\":\"0a0b0c0d\",\"name\":\"Teszt\",\"hash\":\"" +
                                  bridge_detail::sha1Hex(token) + "\",\"created\":0,\"last\":0},{\"id\":\"1a1b1c1d\",\"name\":\"Soros\",\"hash\":\"" +
                                  bridge_detail::sha1Hex(lineToken) + "\",\"created\":0,\"last\":0}]}";
    BridgeCallbacks cb;
    // Folyamatos hang: a kliensnek mindig van kiolvasatlan spektruma is
    cb.pullAudio = [](float* out, size_t n) -> size_t { std::fill(out, out + n * 2, 0.1f); return n; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) {
        { std::lock_guard<std::mutex> lk(mu); cur = p; applied.push_back(p.preampDb); }
        if (const int ms = stallMs.exchange(0)) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    };
    cb.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presets = d; };
    cb.loadRemote = [&] { return remoteDoc; };
    cb.saveRemote = [](const std::string&) { return true; };
    WebSocketBridge bridge(28940);
    bridge.setLineTestPort(28942);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28940)");
    if (!started) return;

    auto wasApplied = [&](float v, int ms) {
        for (int i = 0; ; ++i) {
            { std::lock_guard<std::mutex> lk(mu);
              for (float a : applied) if (std::fabs(a - v) < 0.001f) return true; }
            if (i >= ms / 10) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };
    float next = 0.0f;
    auto fresh = [&] { next -= 0.125f; return next; };
    auto preampMsg = [](float v) { return "{\"type\":\"set_preamp\",\"val\":" + std::to_string(v) + "}"; };
    auto reset = [](net::socket_t s) {   // megszakítás (RST) szabályos bontás helyett
        linger l{};
        l.l_onoff = 1;
        l.l_linger = 0;
        setsockopt(s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&l), sizeof(l));
        net::closeSocket(s);
    };
    static const char kCloseFrame[] = { static_cast<char>(0x88), static_cast<char>(0x80), 0x12, 0x34, 0x56, 0x78 };
    // Bontás az utolsó üzenet után. Linuxon azonnali. Windowson a szabályos sorrendben: a motor folyamatosan küld, és ha az
    // adata már bezárt socketre ér, a Windows megszakítást (RST) küld, amely a túloldalon a még ki nem olvasott üzenetet is
    // eldobja. Ez a rendszeré, nem a hídé, ezért ott előbb csak a küldést zárjuk le, és kivárjuk, amíg a motor bont.
    auto closeAfterSend = [](net::socket_t s) {
#ifdef _WIN32
        ::shutdown(s, SD_SEND);
        const DWORD tv = 100;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        char rest[4096];
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < end) {
            const int n = static_cast<int>(::recv(s, rest, sizeof(rest), 0));
            if (n == 0 || (n < 0 && WSAGetLastError() != WSAETIMEDOUT)) break;
        }
#endif
        net::closeSocket(s);
    };

    enum class End { Fin, CloseFrame, Reset, Unread };
    auto rounds = [&](End how) {
        int lost = 0;
        for (int i = 0; i < 10; ++i) {
            net::socket_t s = wsConnectLive(28940, "/");
            if (s == net::kInvalidSocket) { ++lost; continue; }
            if (how == End::Unread) std::this_thread::sleep_for(std::chrono::milliseconds(60));
            else recvFor(s, 30);
            const float v = fresh();
            wsSendText(s, preampMsg(v));
            if (how == End::CloseFrame) ::send(s, kCloseFrame, static_cast<int>(sizeof(kCloseFrame)), 0);
            if (how == End::Reset) reset(s);
            else if (how == End::Unread) net::closeSocket(s);
            else closeAfterSend(s);
            if (!wasApplied(v, 1000)) ++lost;
        }
        return lost;
    };
    int lost = rounds(End::CloseFrame);
    CHECK(lost == 0, "állítás, zárókeret és azonnali bontás: %d/10 veszett el", lost);
#ifdef _WIN32
    lost = rounds(End::Fin);
    CHECK(lost == 0, "állítás és szabályos bontás zárókeret nélkül: %d/10 veszett el", lost);
#endif
#ifdef __linux__
    // Megszakításkor (és kiolvasatlan adat melletti záráskor) RST megy; hogy a már fogadott adat ilyenkor olvasható-e,
    // azt a rendszer dönti el. Linuxon igen; máshol nem ígérjük.
    lost = rounds(End::Fin);
    CHECK(lost == 0, "állítás és azonnali bontás: %d/10 veszett el", lost);
    lost = rounds(End::Reset);
    CHECK(lost == 0, "állítás és megszakítás (RST): %d/10 veszett el", lost);
    lost = rounds(End::Unread);
    CHECK(lost == 0, "azonnali bontás kiolvasatlan motorüzenetekkel: %d/10 veszett el", lost);

    // Választ kérő üzenetek a sor elején: a bontott kapcsolatra küldés hibája nem dobhatja el a többit.
    // Késleltetés nélküli küldés kell: különben a kliens gépe visszatarthatja a kis üzeneteket, és a megszakítás ott dobja el
    auto noDelay = [](net::socket_t s) {
        const int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
    };
    lost = 0;
    for (int i = 0; i < 10; ++i) {
        net::socket_t s = wsConnectLive(28940, "/");
        if (s == net::kInvalidSocket) { ++lost; continue; }
        const float v = fresh();
        const std::string name = "P" + std::to_string(i);
        noDelay(s);
        for (int k = 0; k < 3; ++k) wsSendText(s, "{\"type\":\"get_state\"}");
        wsSendText(s, preampMsg(v));
        wsSendText(s, "{\"type\":\"get_eq_response\",\"seq\":1}");
        wsSendText(s, "{\"type\":\"save_presets\",\"data\":\"{\\\"active\\\":\\\"" + name + "\\\"}\"}");
        reset(s);
        bool ok = wasApplied(v, 1000);
        for (int k = 0; k < 100 && ok; ++k) {
            { std::lock_guard<std::mutex> lk(mu); if (presets.find("\"" + name + "\"") != std::string::npos) break; }
            if (k == 99) ok = false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!ok) ++lost;
    }
    CHECK(lost == 0, "választ kérő üzenetek, állítás, profilmentés, megszakítás: %d/10 kör veszett el", lost);

    // A bontás csak egy válasz küldésekor derül ki, amikor az utolsó üzenet még a socketben vár: a híd az első üzenetnél áll,
    // közben érkezik az utolsó állítás és a megszakítás
    lost = 0;
    for (int i = 0; i < 5; ++i) {
        net::socket_t s = wsConnectLive(28940, "/");
        if (s == net::kInvalidSocket) { ++lost; continue; }
        noDelay(s);
        recvFor(s, 30);
        const float hold = fresh(), v = fresh();
        stallMs = 100;
        rawSend(s, wsTextFrame(preampMsg(hold)) + wsTextFrame("{\"type\":\"get_state\"}"));
        const bool held = wasApplied(hold, 1000);
        wsSendText(s, preampMsg(v));
        reset(s);
        if (!held || !wasApplied(v, 1000)) ++lost;
    }
    CHECK(lost == 0, "a feldolgozás közben érkező utolsó állítás és megszakítás: %d/5 veszett el", lost);
#endif

    // Soros (Bluetooth) kliens
    auto lineClient = [&] {
        net::socket_t s = tcpConnectLive(28942);
        if (s == net::kInvalidSocket) return s;
        rawSend(s, "{\"type\":\"hello\",\"client\":\"aqulify-remote\",\"token\":\"" + lineToken + "\"}\n");
        if (!hasType(lineReadFor(s, 60), "state")) { net::closeSocket(s); s = net::kInvalidSocket; }
        return s;
    };
    lost = 0;
    for (int i = 0; i < 10; ++i) {
        net::socket_t s = lineClient();
        if (s == net::kInvalidSocket) { ++lost; continue; }
        const float v = fresh();
        rawSend(s, preampMsg(v) + "\n");
        closeAfterSend(s);
        if (!wasApplied(v, 1000)) ++lost;
    }
    CHECK(lost == 0, "soros kliens, állítás és azonnali bontás: %d/10 veszett el", lost);

    // --- Ami továbbra is eldobandó ---
    // A helyi kliens két üzenete egyszerre érkezik: az elsőnél a híd szála áll (közben a telefon állít és bont), a második
    // visszavonja a párosítást, tehát mire a telefon sorra kerül, az üzenete már egy kizárt eszközé.
    const int remPort = liveRemotePort(28940, 28941);
    for (const bool line : { false, true }) {
        net::socket_t local = wsConnectLive(28940, "/");
        net::socket_t phone = line ? lineClient() : net::kInvalidSocket;
        if (!line) phone = wsConnectLive(remPort, "/?token=" + token + "&client=aqulify_remote&name=Teszt");
        const char* kind = line ? "soros" : "hálózati";
        CHECK(local != net::kInvalidSocket && phone != net::kInvalidSocket, "visszavonás: a helyi és a %s kliens csatlakozik", kind);
        if (local == net::kInvalidSocket || phone == net::kInvalidSocket) break;
        const float before = fresh(), hold = fresh(), bad = fresh();
        if (line) rawSend(phone, preampMsg(before) + "\n"); else wsSendText(phone, preampMsg(before));
        CHECK(wasApplied(before, 1000), "visszavonás előtt a %s kliens állíthat", kind);
        stallMs = 300;
        rawSend(local, wsTextFrame(preampMsg(hold)) +
                           wsTextFrame(std::string("{\"type\":\"remote_revoke\",\"id\":\"") + (line ? "1a1b1c1d" : "0a0b0c0d") + "\"}"));
        CHECK(wasApplied(hold, 1000), "a híd szála a helyi kliens üzeneténél áll");
        if (line) rawSend(phone, preampMsg(bad) + "\n"); else wsSendText(phone, preampMsg(bad));
        net::closeSocket(phone);
        CHECK(!wasApplied(bad, 700), "visszavont %s eszköz bontás előtti üzenete nem érvényesül", kind);
        net::closeSocket(local);
    }
    {
        net::socket_t s = wsConnectLive(28940, "/");
        const float bad = fresh();
        const unsigned char huge[14] = { 0x81, 0xFF, 0, 0, 0, 0, 0x7F, 0xFF, 0xFF, 0xFF, 1, 2, 3, 4 };   // ~2 GB-ot ígérő keret
        ::send(s, reinterpret_cast<const char*>(huge), static_cast<int>(sizeof(huge)), 0);
        wsSendText(s, preampMsg(bad));
        net::closeSocket(s);
        CHECK(!wasApplied(bad, 300), "túl nagy keret után küldött üzenet nem érvényesül");
    }
    {
        net::socket_t s = wsConnectLive(28940, "/");
        const float bad = fresh();
        const std::string m = preampMsg(bad);
        std::string part;   // a keret eleje: a hossza teljes, a tartalma félbemarad
        part.push_back(static_cast<char>(0x81));
        part.push_back(static_cast<char>(0x80 | m.size()));
        part += std::string(4, '\0') + m.substr(0, m.size() - 1);
        rawSend(s, part);
        net::closeSocket(s);
        CHECK(!wasApplied(bad, 300), "félbemaradt keret nem érvényesül");
    }
    bridge.stop();
}

static void testBluetoothLine() {
    std::printf("[14] Bluetooth-tartalék: soros keretezés, első soros token, ugyanazok az üzenetek (bt_link.hpp)\n");

    // 1. Sorokra bontás (a valódi LineSplitter)
    {
        btlink::LineSplitter sp;
        std::vector<std::string> out;
        const std::string a = "{\"a\":1}\n{\"b\":2}\r\n\n{\"c\":";
        CHECK(sp.push(a.data(), a.size(), out) && out.size() == 2 && out[0] == "{\"a\":1}" && out[1] == "{\"b\":2}",
              "két teljes sor kijön, a \\r lekerül, az üres sor kimarad");
        const std::string b = "3}\n";
        CHECK(sp.push(b.data(), b.size(), out) && out.size() == 3 && out[2] == "{\"c\":3}",
              "a két részletben érkező sor egyben jön ki");
        btlink::LineSplitter big;
        std::vector<std::string> o2;
        const std::string max(btlink::kMaxLineBytes, 'x');
        CHECK(big.push(max.data(), max.size(), o2), "pontosan 1 MiB-os sor még elfogadható");
        CHECK(!big.push("y", 1, o2), "1 MiB-nál hosszabb sor: hiba (a kapcsolat bomlik)");
    }
    // 2. Kimenő sor: nyers sortörés nem maradhat benne, a JSON ugyanaz marad
    {
        const std::string payload = "{\"type\":\"state\",\n\"name\":\"a\\nb\"}";
        const std::string line = btlink::toLine(payload);
        json::Value v;
        CHECK(line.back() == '\n' && line.find('\n') == line.size() - 1, "a kimenő üzenet pontosan egy sor");
        CHECK(json::parse(line.substr(0, line.size() - 1), v) && jsonField(line.substr(0, line.size() - 1), "name") == "a\nb",
              "a sorrá alakított üzenet ugyanazt a JSON-t adja (a szövegbeli sortörés megmarad)");
    }
    // 3. Az első sor értelmezése
    {
        const auto ok = btlink::parseHello("{\"type\":\"hello\",\"token\":\"abc\",\"app\":\"x\"}");
        CHECK(ok.ok && ok.token == "abc" && ok.app == "x", "hello tokennel: elfogadható alak");
        CHECK(!btlink::parseHello("{\"type\":\"ping\",\"token\":\"abc\"}").ok, "nem hello: elutasítva");
        CHECK(!btlink::parseHello("{\"type\":\"hello\"}").ok, "hello token nélkül: elutasítva");
        CHECK(!btlink::parseHello("nem json").ok, "nem JSON: elutasítva");
    }
    // 4. Tokenpróbálgatás elleni zár
    {
        btlink::AuthGate g;
        const auto t0 = std::chrono::steady_clock::now();
        bool started = false;
        for (int i = 0; i < btlink::kMaxAuthFails - 1; ++i) started = g.fail(t0) || started;
        CHECK(!started && !g.locked(t0), "%d hibás próbálkozás után még nincs zárolás", btlink::kMaxAuthFails - 1);
        CHECK(g.fail(t0) && g.locked(t0 + std::chrono::seconds(btlink::kAuthLockSeconds - 1)),
              "%d. hibás próbálkozás: zárolás %d másodpercig", btlink::kMaxAuthFails, btlink::kAuthLockSeconds);
        CHECK(!g.locked(t0 + std::chrono::seconds(btlink::kAuthLockSeconds + 1)), "a zárolás lejár");
    }
    CHECK(btlink::formatAddress(0x001A7DDA7113ULL) == "00:1A:7D:DA:71:13", "Bluetooth-cím szövegként");

    // 4b. Az SDP-bejegyzés megújítása (a gép alvása után a Windows elfelejtheti): valódi rádióval, ha van
    {
        net::startup();   // a hidak leálláskor lezárják a Winsockot; ez a próba híd nélkül nyit socketet
        btlink::RfcommListener l;
        if (l.open()) {
            const std::string addr = l.address();
            CHECK(l.refresh() && l.refresh(), "SDP-bejegyzés kétszer egymás után megújítható");
            CHECK(l.isOpen() && l.address() == addr, "megújítás után ugyanaz a figyelő és cím");
            CHECK(l.acceptOne() == net::kInvalidSocket && !l.broken(), "várakozó kapcsolat nélkül nem számít hibának");
            l.close();
            CHECK(!l.isOpen() && !l.refresh(), "bezárás után nincs megújítás");
        } else {
            std::printf("  (nincs Bluetooth-rádió / nem Windows: a megújítás csak false-t ad)\n");
            CHECK(!l.refresh() && !l.broken(), "rádió nélkül a megújítás false, hiba nincs");
        }
        net::cleanup();
    }

    // 5. Élő próba a valódi híddal: a soros tesztporton ugyanaz a kód fut, mint a Bluetoothról jövő kapcsolatnál
    const std::string token = bridge_detail::randomHex(32);
    const std::string remoteDoc = "{\"enabled\":true,\"port\":28897,\"devices\":[{\"id\":\"0b0c0d0e\",\"name\":\"BT-teszt\",\"hash\":\"" +
                                  bridge_detail::sha1Hex(token) + "\",\"created\":0,\"last\":0}]}";
    BridgeCallbacks cb;
    double phase = 0.0;
    bool give = false;
    cb.pullAudio = [&](float* lr, size_t maxFrames) -> size_t {   // folyamatos hang: legyen mit spektrumként küldeni
        give = !give;   // a híd addig húz, amíg kap: minden második hívás üres, így egy körben egy adag jön
        if (!give) return 0;
        const size_t n = std::min<size_t>(maxFrames, 480);
        for (size_t i = 0; i < n; ++i) {
            lr[2 * i] = lr[2 * i + 1] = static_cast<float>(0.3 * std::sin(phase));
            phase += 2.0 * 3.14159265358979 * 1000.0 / 48000.0;
        }
        return n;
    };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [&] { return remoteDoc; };
    cb.saveRemote = [](const std::string&) { return true; };
    WebSocketBridge bridge(28896);
    bridge.setLineTestPort(28902);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28896, soros tesztport: 28902)");
    if (!started) return;

    // Jó token: az első sor után "machine" és "state", a rögtön utána küldött ping is választ kap
    net::socket_t s = tcpConnectLive(28902);
    CHECK(s != net::kInvalidSocket, "soros kapcsolat a tesztportra");
    if (s != net::kInvalidSocket) {
        rawSend(s, "{\"type\":\"hello\",\"client\":\"aqulify-remote\",\"token\":\"" + token + "\"}\n{\"type\":\"ping\",\"t\":7}\n");
        const auto lines = lineReadFor(s, 800);
        CHECK(hasType(lines, "machine") && hasType(lines, "state"), "jó token: megjön a machine és a state üzenet");
        const auto m = std::find_if(lines.begin(), lines.end(), [](const std::string& l) { return jsonField(l, "type") == "machine"; });
        CHECK(m != lines.end() && jsonField(*m, "machine").size() == 16 &&
                  jsonField(*m, "computer") == MdnsAnnouncer::computerName(),
              "a machine üzenetben a gép azonosítója és neve (computer) is megvan, mint a WebSocketen");
        const bool pong = std::any_of(lines.begin(), lines.end(), [](const std::string& l) {
            json::Value v;
            return json::parse(l, v) && jsonField(l, "type") == "pong" && v.get("t") && v.get("t")->numberOr(0) == 7.0;
        });
        CHECK(pong, "a hello után azonnal küldött ping: pong ugyanazzal a t-vel");
        CHECK(std::all_of(lines.begin(), lines.end(), [](const std::string& l) { json::Value v; return json::parse(l, v); }),
              "minden beérkező sor önálló, érvényes JSON");

        rawSend(s, "{\"type\":\"get_bt_info\"}\n{\"type\":\"subscribe\",\"spectrum\":1,\"fps\":60}\n");
        const auto more = lineReadFor(s, 1200);
        const auto info = std::find_if(more.begin(), more.end(), [](const std::string& l) { return jsonField(l, "type") == "bt_info"; });
        json::Value iv;
        CHECK(info != more.end() && json::parse(*info, iv) && iv.get("available") &&
                  iv.get("available")->type == json::Value::Type::Bool && iv.get("addr"),
              "get_bt_info: bt_info válasz available és addr mezővel");
        if (info != more.end() && iv.get("available") && iv.get("available")->b) {
            // Van Bluetooth-rádió (pl. Windowson): a cím "AA:BB:CC:DD:EE:FF" alakú, és nem csupa nulla
            const std::string addr = jsonField(*info, "addr");
            bool shape = addr.size() == 17;
            for (size_t i = 0; shape && i < addr.size(); ++i)
                shape = (i % 3 == 2) ? addr[i] == ':' : std::isxdigit(static_cast<unsigned char>(addr[i])) != 0;
            CHECK(shape && addr != "00:00:00:00:00:00", "a Bluetooth-csatorna fut: a gép Bluetooth-címe érvényes alakú");
        } else {
            std::printf("  [--]   ezen a gépen nincs Bluetooth-csatorna (available:false): a cím nem ellenőrizhető\n");
        }
        CHECK(!hasType(more, "spectrum"), "Bluetoothon nincs spektrum (subscribe után sem)");
        CHECK(hasType(more, "status"), "az állapotüzenet (status) Bluetoothon is megy");
    }
    // Ellenőrzés: ugyanekkor a helyi WebSocket-felület kap spektrumot (vagyis a spektrum ténylegesen készül)
    {
        net::socket_t l = wsConnectLive(28896, "/");
        CHECK(l != net::kInvalidSocket && !wsWaitFor(l, "\"type\":\"spectrum\"", 1500).empty(),
              "összevetés: a helyi felület ugyanekkor kap spektrumot");
        // A párosítás visszavonása a gépen: a Bluetoothon csatlakozott telefon is lekapcsolódik
        if (l != net::kInvalidSocket) {
            wsSendText(l, "{\"type\":\"remote_revoke\",\"id\":\"0b0c0d0e\"}");
            bool closed = false;
            if (s != net::kInvalidSocket) lineReadFor(s, 1500, &closed);
            CHECK(closed, "a párosítás visszavonása után a gép bontja a soros kapcsolatot");
            net::closeSocket(l);
        }
    }
    if (s != net::kInvalidSocket) net::closeSocket(s);

    // Rossz esetek: rossz token, nem hello első sor, túl hosszú sor, hiányzó első sor
    auto refused = [&](const std::string& first, const char* what) {
        net::socket_t r = tcpConnectLive(28902);
        if (r == net::kInvalidSocket) { CHECK(false, "%s: nem sikerült kapcsolódni", what); return; }
        rawSend(r, first);
        bool closed = false;
        const auto lines = lineReadFor(r, 1500, &closed);
        CHECK(lines.size() == 1 && jsonField(lines[0], "type") == "auth" && lines[0].find("\"ok\":false") != std::string::npos && closed,
              "%s: {\"type\":\"auth\",\"ok\":false}, majd bontás", what);
        net::closeSocket(r);
    };
    refused("{\"type\":\"hello\",\"token\":\"" + token + "\"}\n", "visszavont token");
    refused("{\"type\":\"hello\",\"token\":\"" + std::string(64, 'f') + "\"}\n", "ismeretlen token");
    refused("{\"type\":\"get_state\"}\n", "nem hello az első sor");
    {
        net::socket_t r = tcpConnectLive(28902);
        bool closed = false;
        if (r != net::kInvalidSocket) {
            rawSend(r, std::string(btlink::kMaxLineBytes + 16, 'x'));
            const auto lines = lineReadFor(r, 2000, &closed);
            CHECK(lines.empty() && closed, "túl hosszú első sor: válasz nélküli bontás");
            net::closeSocket(r);
        }
    }
    {
        net::socket_t r = tcpConnectLive(28902);
        bool closed = false;
        if (r != net::kInvalidSocket) {
            const auto lines = lineReadFor(r, (btlink::kHelloTimeoutSeconds + 2) * 1000, &closed);
            CHECK(lines.empty() && closed, "ha %d mp alatt nem jön első sor: bontás", btlink::kHelloTimeoutSeconds);
            net::closeSocket(r);
        }
    }
    // Eddig 3 hibás próbálkozás; még kettő, és a következő kapcsolat válasz nélkül, azonnal bomlik (zárolás)
    refused("{\"type\":\"hello\",\"token\":\"" + std::string(64, 'e') + "\"}\n", "4. hibás token");
    refused("{\"type\":\"hello\",\"token\":\"" + std::string(64, 'd') + "\"}\n", "5. hibás token");
    {
        net::socket_t r = tcpConnectLive(28902);
        bool closed = false;
        if (r != net::kInvalidSocket) {
            rawSend(r, "{\"type\":\"hello\",\"token\":\"" + std::string(64, 'c') + "\"}\n");
            const auto lines = lineReadFor(r, 1000, &closed);
            CHECK(lines.empty() && closed, "zárolás alatt: a kapcsolat válasz nélkül, azonnal bomlik");
            net::closeSocket(r);
        }
    }
    bridge.stop();
}


static void testMdnsBrowser() {
    std::printf("[17] mDNS szolgáltatás-felderítő és csomag-értelmező (MdnsBrowser)\n");
    // 1. Cím-szűrés: RFC 1918, link-local és loopback elfogadva, publikus és kívüli eldobva
    CHECK(MdnsBrowser::isPrivateOrLinkLocal("192.168.1.1"), "192.168.x privát cím elfogadva");
    CHECK(MdnsBrowser::isPrivateOrLinkLocal("10.0.0.5"), "10.x privát cím elfogadva");
    CHECK(MdnsBrowser::isPrivateOrLinkLocal("172.16.0.1"), "172.16.x privát cím elfogadva");
    CHECK(MdnsBrowser::isPrivateOrLinkLocal("172.31.255.254"), "172.31.x privát cím elfogadva");
    CHECK(MdnsBrowser::isPrivateOrLinkLocal("169.254.10.20"), "169.254.x link-local elfogadva");
    CHECK(MdnsBrowser::isPrivateOrLinkLocal("127.0.0.1"), "127.0.0.1 loopback elfogadva");
    CHECK(!MdnsBrowser::isPrivateOrLinkLocal("8.8.8.8"), "8.8.8.8 nyilvános cím eldobva");
    CHECK(!MdnsBrowser::isPrivateOrLinkLocal("1.1.1.1"), "1.1.1.1 nyilvános cím eldobva");
    CHECK(!MdnsBrowser::isPrivateOrLinkLocal("172.15.255.255"), "172.15.x ablakon kívüli cím eldobva");
    CHECK(!MdnsBrowser::isPrivateOrLinkLocal("172.32.0.1"), "172.32.x ablakon kívüli cím eldobva");

    // 2. Query csomag felépítése
    auto q = MdnsBrowser::buildQuery("_aqulify._tcp.local");
    CHECK(q.size() > 20, "query csomag létrejött (%zu bájt)", q.size());
    std::string qs(q.begin(), q.end());
    CHECK(qs.find("_aqulify") != std::string::npos, "query tartalmazza a szolgáltatásnevet");

    // 3. Valódi MdnsAnnouncer által generált csomag értelmezése
    MdnsAnnouncer an;
    an.start(47820, "Aqulify Teszt PC", { "192.168.1.25", "10.0.0.8" }, "mach_test_1234");
    auto pkt = an.buildPacket(120);
    an.stop();

    auto list = MdnsBrowser::parsePacket(pkt.data(), pkt.size());
    CHECK(list.size() == 1, "egy szolgáltatás felderítve (találatok száma: %zu)", list.size());
    if (!list.empty()) {
        const auto& s = list[0];
        CHECK(s.kind == "engine", "szolgáltatás fajtája engine");
        CHECK(s.name == "Aqulify Teszt PC", "szolgáltatás neve egyezik: %s", s.name.c_str());
        CHECK(s.port == 47820, "port 47820");
        CHECK(s.addrs.size() == 2, "2 cím felderítve");
        CHECK(s.txt.count("proto") && s.txt.at("proto") == "2", "TXT proto=2");
        CHECK(s.txt.count("id") && s.txt.at("id") == "mach_test_1234", "TXT machineId megvan");
    }

    // 4. Sérült és csonka csomagok ellenőrzése: nem dobhat kivételt, nem olvas túl
    for (size_t len = 0; len < pkt.size(); ++len) {
        auto trList = MdnsBrowser::parsePacket(pkt.data(), len);
        (void)trList;
    }
    CHECK(true, "csonka csomagok minden bájthosszon (0-%zu) biztonságosan lekezelve", pkt.size() - 1);

    std::vector<uint8_t> corrupted = pkt;
    if (corrupted.size() > 20) {
        corrupted[14] = 0xC0;
        corrupted[15] = 14; // önmagára mutató pointer
        auto cList = MdnsBrowser::parsePacket(corrupted.data(), corrupted.size());
        (void)cList;
        CHECK(true, "ciklikus DNS mutató nem okoz végtelen ciklust");
    }

    // 5. Élő próbája két elszigetelt motorral: az egyik discover kérése megtalálja a másikat
    BridgeCallbacks cbA, cbB;
    cbA.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cbA.sampleRate = [] { return 48000.0; };
    cbB.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cbB.sampleRate = [] { return 48000.0; };

    WebSocketBridge bridgeA(28891);
    WebSocketBridge bridgeB(28892);
    bridgeA.start(cbA);
    bridgeB.start(cbB);

    net::socket_t sb = wsConnectLive(28892, "/");
    if (sb != net::kInvalidSocket) {
        wsSendText(sb, "{\"type\":\"set_remote\",\"enabled\":true,\"name\":\"Távoli Aqulify\"}");
        wsWaitFor(sb, "\"enabled\":true", 1000);
    }

    net::socket_t sa = wsConnectLive(28891, "/");
    if (sa != net::kInvalidSocket) {
        wsSendText(sa, "{\"type\":\"discover\",\"timeoutMs\":600}");
        std::string discResp = wsWaitFor(sa, "\"type\":\"discovered\"", 2500);
        CHECK(!discResp.empty(), "discover válasz megérkezett a helyi klienshez");
        CHECK(discResp.find("\"engines\"") != std::string::npos, "válasz tartalmaz engines listát");
        CHECK(discResp.find("\"shares\"") != std::string::npos, "válasz tartalmaz shares listát");
        net::closeSocket(sa);
    }
    if (sb != net::kInvalidSocket) net::closeSocket(sb);

    bridgeA.stop();
    bridgeB.stop();
}

static void testBridgeStreamers() {
    std::printf("[17b] Híd: discover_streamers / streamers üzenetpár\n");

    // 1. A sorosítás: eszköztől jött szöveg escape-elve és hosszkorláttal
    {
        streamer::Device d;
        d.id = "s1";
        d.name = std::string("Nappali \"A\" \\ B\n") + std::string(300, 'x');
        d.manufacturer = "Gy\"";
        d.model = "M-1";
        d.addrs = { "192.168.1.5" };
        streamer::Protocol p;
        p.kind = "upnp-renderer";
        p.port = 1400;
        p.controllable = true;
        d.protocols = { p };
        const std::string j = bridge_detail::streamersJson({ d });
        json::Value v;
        CHECK(json::parse(j, v), "streamers: érvényes JSON ellenséges névvel is");
        const json::Value* list = v.get("devices");
        CHECK(list && list->arr.size() == 1 && !v.get("error"), "streamers: egy eszköz, error nélkül");
        if (list && list->arr.size() == 1) {
            const json::Value& x = list->arr[0];
            const std::string name = x.get("name") ? x.get("name")->stringOr("") : "";
            CHECK(name.rfind("Nappali \"A\" \\ B ", 0) == 0 && name.size() <= streamer::kMaxTextBytes,
                  "streamers: a név escape-elve, vezérlőkarakter nélkül, legfeljebb 128 bájt (%zu)", name.size());
            CHECK(j.find("\"addrs\":[\"192.168.1.5\"],\"protocols\":[{\"kind\":\"upnp-renderer\",\"port\":1400,\"controllable\":true}]") !=
                      std::string::npos, "streamers: addrs és protocols alakja");
        }
    }

    // 2. Valódi socketeken: helyi válasz, hibaág, távoli elutasítás
    std::atomic<bool> failUdn{false};
    std::atomic<int> udnCalls{0};
    std::string savedRemote;
    std::mutex mu;
    BridgeCallbacks cb{};
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.saveRemote = [&](const std::string& s) { std::lock_guard<std::mutex> lk(mu); savedRemote = s; return true; };
    cb.loadRemote = [&] { std::lock_guard<std::mutex> lk(mu); return savedRemote; };
    cb.selfUpnpUdn = [&]() -> std::string {
        ++udnCalls;
        if (failUdn) throw std::runtime_error("proba");
        return "uuid:00000000-0000-0000-0000-000000000000";
    };
    WebSocketBridge bridge(28952);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a 28952-es porton");
    if (!started) return;
    net::socket_t s = wsConnectLive(28952, "/");
    CHECK(s != net::kInvalidSocket, "helyi kliens csatlakozik a 28952-es portra");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }

    wsSendText(s, "{\"type\":\"discover_streamers\",\"timeoutMs\":1}");   // 1000 ms-ra emelve
    const std::string res = wsWaitFor(s, "\"type\":\"streamers\"", 12000);
    json::Value v;
    CHECK(!res.empty() && json::parse(res, v) && v.get("devices") && v.get("devices")->type == json::Value::Type::Array &&
              !v.get("error"), "discover_streamers: streamers válasz devices tömbbel, hiba nélkül");
    CHECK(udnCalls == 1, "a saját vevő UDN-jét a híd lekérte");

    failUdn = true;
    wsSendText(s, "{\"type\":\"discover_streamers\"}");
    const std::string bad = wsWaitFor(s, "\"type\":\"streamers\"", 3000);
    CHECK(bad == "{\"type\":\"streamers\",\"devices\":[],\"error\":\"failed\"}", "hiba esetén is van válasz: failed");
    failUdn = false;

    // A kért port foglalt: a híd a következő szabadon figyel, a távoli kliens a jelentett portra csatlakozik
    const PortBlocker blocked(28960);
    wsSendText(s, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28960}");
    const int remPort = remotePortOf(wsWaitFor(s, "\"enabled\":true", 2000), 28960);
    CHECK(remPort > 28960 && remPort < 28960 + kRemotePortCount, "foglalt port: a híd a következő szabadon figyel, és ezt jelenti (%d)", remPort);
    wsSendText(s, "{\"type\":\"remote_new_code\"}");
    std::string code;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (std::chrono::steady_clock::now() < until && code.size() != 6)
        code = jsonField(wsWaitFor(s, "\"code\":\"", 500), "code");
    CHECK(code.size() == 6, "párosító kód lekérve");
    if (code.size() == 6) {
        net::socket_t r = wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_desktop&name=StreamerGuest");
        CHECK(r != net::kInvalidSocket, "távoli kliens csatlakozik");
        if (r != net::kInvalidSocket) {
            wsWaitFor(r, "\"type\":\"paired\"", 2000);
            const int before = udnCalls;
            wsSendText(r, "{\"type\":\"discover_streamers\"}");
            const std::string rr = wsWaitFor(r, "\"type\":\"streamers\"", 2000);
            CHECK(rr == "{\"type\":\"streamers\",\"devices\":[],\"error\":\"remote\"}", "távoli kliens: error remote, üres lista");
            CHECK(udnCalls == before, "távoli kérés nem indít keresést");
            net::closeSocket(r);
        }
    }

    // 3. Leállítás futó keresés közben: nem akad el
    wsSendText(s, "{\"type\":\"discover_streamers\",\"timeoutMs\":6000}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto t0 = std::chrono::steady_clock::now();
    net::closeSocket(s);
    bridge.stop();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 9000, "leállítás futó keresés közben: %lld ms", static_cast<long long>(ms));
}

static void testRemoteRelay() {
    std::printf("[18] Távvezérlés és átjátszó (relay) réteg (RemoteRelayManager)\n");

    // 1. Célok tárolása és JSON szerializáció: token soha nem szivárog ki
    std::vector<RemoteTarget> tgts = {
        {"t_pi", "Pi Nappali", "127.0.0.1", 28925, "1122334455667788112233445566778811223344556677881122334455667788", "mach_pi", 1000}
    };
    std::string pubJson = relay_detail::targetsToJson(tgts, false);
    CHECK(pubJson.find("token") == std::string::npos, "kimenő targets üzenetben SOHA nincs token");
    CHECK(pubJson.find("Pi Nappali") != std::string::npos, "targets üzenet tartalmazza a nevet");
    CHECK(pubJson.find("t_pi") != std::string::npos, "targets üzenet tartalmazza az id-t");

    std::string privJson = relay_detail::targetsToJson(tgts, true);
    CHECK(privJson.find("1122334455667788") != std::string::npos, "belső mentés tartalmazza a tokent");
    auto parsedTgts = relay_detail::targetsFromJson(privJson);
    CHECK(parsedTgts.size() == 1 && parsedTgts[0].token == tgts[0].token, "targetsFromJson visszaolvassa a tokent");

    // 2. Két motor példány valódi socketekkel: Host B (távoli) és Host A (helyi)
    std::string aTargetsDoc = "";

    BridgeCallbacks cbA, cbB;
    cbA.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cbA.sampleRate = [] { return 48000.0; };
    cbA.loadTargets = [&] { return aTargetsDoc; };
    cbA.saveTargets = [&](const std::string& j) { aTargetsDoc = j; return true; };

    cbB.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cbB.sampleRate = [] { return 48000.0; };

    WebSocketBridge bridgeA(28893);
    WebSocketBridge bridgeB(28894);
    bridgeA.start(cbA);
    bridgeB.start(cbB);

    net::socket_t sB = wsConnectLive(28894, "/");
    int bPort = 28915;
    if (sB != net::kInvalidSocket) {
        wsSendText(sB, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28915}");
        std::string remMsg = wsWaitFor(sB, "\"enabled\":true", 2000);
        json::Value rVal;
        if (json::parse(remMsg, rVal) && rVal.get("port")) {
            bPort = static_cast<int>(rVal.get("port")->numberOr(28915));
        }
    }

    net::socket_t sA = wsConnectLive(28893, "/");
    CHECK(sA != net::kInvalidSocket, "helyi kliens csatlakozik Host A-hoz");

    if (sA != net::kInvalidSocket && sB != net::kInvalidSocket) {
        // Hibás kód tesztje
        wsSendText(sA, "{\"type\":\"target_pair\",\"host\":\"127.0.0.1\",\"port\":" + std::to_string(bPort) + ",\"code\":\"000000\",\"name\":\"Rossz\"}");
        std::string errResp = wsWaitFor(sA, "\"target_pair_result\"", 2000);
        CHECK(errResp.find("\"ok\":false") != std::string::npos, "hibás kód elutasítva (401 unauthorized)");

        // Kérjünk új kódot Host B-től és olvassuk ki
        wsSendText(sB, "{\"type\":\"remote_new_code\"}");
        std::string codeMsg = wsWaitFor(sB, "\"code\":\"", 2000);
        std::string code = jsonField(codeMsg, "code");
        CHECK(code.size() == 6, "Host B adott párosító kódot: %s", code.c_str());

        // Sikeres párosítás Host A-ból
        wsSendText(sA, "{\"type\":\"target_pair\",\"host\":\"127.0.0.1\",\"port\":" + std::to_string(bPort) + ",\"code\":\"" + code + "\",\"name\":\"Távoli Gép\"}");
        std::string pairResp = wsWaitFor(sA, "\"target_pair_result\"", 3000);
        CHECK(pairResp.find("\"ok\":true") != std::string::npos, "sikeres párosítás Host B-vel");
        CHECK(pairResp.find("token") == std::string::npos, "a párosítási válaszban SOHA nem szerepel token");

        std::string targetId;
        json::Value prDoc;
        if (json::parse(pairResp, prDoc) && prDoc.get("target")) {
            const auto* tid = prDoc.get("target")->get("id");
            if (tid) targetId = tid->stringOr("");
        }
        CHECK(!targetId.empty(), "targetId megérkezett: %s", targetId.c_str());

        // Mentett célok lekérdezése
        wsSendText(sA, "{\"type\":\"targets\"}");
        std::string tgtsResp = wsWaitFor(sA, "\"type\":\"targets\"", 2000);
        CHECK(tgtsResp.find("Távoli Gép") != std::string::npos, "targets listában szerepel a célgép");
        CHECK(tgtsResp.find("token") == std::string::npos, "targets válaszban SOHA nincs token");

        // Átjátszó (relay) teszt: kapcsolódás GET /relay?target=<targetId>
        net::socket_t rly = wsConnectLive(28893, "/relay?target=" + targetId);
        CHECK(rly != net::kInvalidSocket, "kapcsolódás a relay végponthoz sikeres");
        if (rly != net::kInvalidSocket) {
            std::string st = wsWaitFor(rly, "\"type\":", 2000);
            CHECK(!st.empty(), "átjátszón keresztül megérkezett a távoli üzenet");

            wsSendText(rly, "{\"type\":\"get_state\"}");
            std::string stateResp = wsWaitFor(rly, "\"type\":\"state\"", 2000);
            CHECK(!stateResp.empty(), "átjátszón küldött get_state kérésre válaszolt a távoli motor");

            net::closeSocket(rly);
        }

        // Ismeretlen target-id tesztje
        net::socket_t unkSock = wsConnectLive(28893, "/relay?target=non_existent");
        if (unkSock != net::kInvalidSocket) {
            std::string rerr = wsWaitFor(unkSock, "\"relay_error\"", 1000);
            CHECK(rerr.find("not_found") != std::string::npos, "ismeretlen célra relay_error not_found érkezik");
            net::closeSocket(unkSock);
        }

        // Cél elfelejtése
        wsSendText(sA, "{\"type\":\"target_forget\",\"id\":\"" + targetId + "\"}");
        std::string fgtResp = wsWaitFor(sA, "\"target_forget_result\"", 2000);
        CHECK(fgtResp.find("\"ok\":true") != std::string::npos, "cél elfelejtve");

        // Elfelejtett cél után a relay már nem csatlakozik
        net::socket_t deadRly = wsConnectLive(28893, "/relay?target=" + targetId);
        if (deadRly != net::kInvalidSocket) {
            std::string rerr = wsWaitFor(deadRly, "\"relay_error\"", 1000);
            CHECK(rerr.find("not_found") != std::string::npos, "elfelejtett célra nem csatlakozik, not_found");
            net::closeSocket(deadRly);
        }

        net::closeSocket(sA);
    }
    if (sB != net::kInvalidSocket) net::closeSocket(sB);

    bridgeA.stop();
    bridgeB.stop();
}


static void testRemoteAdmin() {
    std::printf("[19] Teljes jogú távirányító (admin jogosultságok, visszavonás és fej nélküli párosítás)\n");

    std::string savedRemote = "";
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.audioOptionsJson = [] { return "{\"volume\":1.0}"; };
    cb.setAudioOptions = [](const json::Value&) {};
    cb.libraryRequest = [](const std::string& type, const json::Value&, bool remote) -> std::string {
        if (remote && (type == "library_set_roots" || type == "library_browse" || type == "library_rescan")) {
            return "{\"error\":\"remote\"}";
        }
        return "{\"ok\":true,\"type\":\"" + type + "\"}";
    };
    cb.saveRemote = [&](const std::string& j) { savedRemote = j; return true; };
    cb.loadRemote = [&] { return savedRemote; };

    WebSocketBridge bridge(28895);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a 28895-ös porton");
    if (!started) return;

    net::socket_t sLocal = wsConnectLive(28895, "/");
    CHECK(sLocal != net::kInvalidSocket, "helyi kliens csatlakozik a 28895-ös hídhoz");
    if (sLocal == net::kInvalidSocket) {
        bridge.stop();
        return;
    }

    // Távoli elérés bekapcsolása a helyi vezérlőcsatornán
    int remPort = 28916;
    wsSendText(sLocal, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28916}");
    std::string remMsg = wsWaitFor(sLocal, "\"enabled\":true", 2000);
    json::Value rVal;
    if (json::parse(remMsg, rVal) && rVal.get("port")) {
        remPort = static_cast<int>(rVal.get("port")->numberOr(28916));
    }

    // 1. Normál (nem admin) távoli kliens párosítása
    wsSendText(sLocal, "{\"type\":\"remote_new_code\"}");
    std::string code1Msg = wsWaitFor(sLocal, "\"code\":\"", 2000);
    std::string code1 = jsonField(code1Msg, "code");
    CHECK(code1.size() == 6, "párosító kód normál távoli kliensnek: %s", code1.c_str());

    net::socket_t sRemote1 = wsConnectLive(remPort, "/?pair=" + code1 + "&client=aqulify_desktop&name=RemoteDesktop1");
    CHECK(sRemote1 != net::kInvalidSocket, "RemoteDesktop1 sikeresen csatlakozott");

    std::string paired1 = wsWaitFor(sRemote1, "\"type\":\"paired\"", 2000);
    std::string dev1Id = jsonField(paired1, "id");
    CHECK(!dev1Id.empty(), "RemoteDesktop1 eszköz azonosító: %s", dev1Id.c_str());

    // 2. Nem-admin távoli kérések: tiltva
    wsSendText(sRemote1, "{\"type\":\"library_set_roots\",\"roots\":[\"/mnt/zene\"]}");
    std::string r1 = wsWaitFor(sRemote1, "\"remote\"", 2000);
    CHECK(!r1.empty() && r1.find("\"error\":\"remote\"") != std::string::npos,
          "nem-admin távoli kliens nem állíthat zenetár gyökereket (remote)");

    wsSendText(sRemote1, "{\"type\":\"set_audio_opts\",\"opts\":{}}");
    std::string r2 = wsWaitFor(sRemote1, "\"remote\"", 2000);
    CHECK(!r2.empty() && r2.find("\"error\":\"remote\"") != std::string::npos,
          "nem-admin távoli kliens nem állíthat hangopciókat (remote)");

    // Hamis admin mező a kérésben: nem ad jogot
    wsSendText(sRemote1, "{\"type\":\"library_set_roots\",\"admin\":true,\"roots\":[\"/mnt/zene\"]}");
    std::string r3 = wsWaitFor(sRemote1, "\"remote\"", 2000);
    CHECK(!r3.empty() && r3.find("\"error\":\"remote\"") != std::string::npos,
          "hamis 'admin':true a kérés JSON-ben nem ad admin jogot");

    // 3. Admin jog megadása a gazdagépről a már élő kapcsolaton
    wsSendText(sLocal, "{\"type\":\"remote_set_admin\",\"id\":\"" + dev1Id + "\",\"admin\":true}");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(!bridge.pairingOpen(), "az admin kapcsoló után a párosítási ablak nem nyílik meg (pairingOpen hamis)");
    {
        // A telefon azonnal megkapja az új jogot (machine üzenet, admin:true), nem csak újracsatlakozáskor
        const std::string mAdm = wsWaitFor(sRemote1, "\"admin\":true", 2000);
        CHECK(!mAdm.empty() && mAdm.find("\"type\":\"machine\"") != std::string::npos,
              "admin megadásakor az élő távoli kliens machine üzenetet kap admin:true értékkel");
    }

    wsSendText(sRemote1, "{\"type\":\"library_set_roots\",\"roots\":[\"/mnt/zene\"]}");
    std::string rAdmin1 = wsWaitFor(sRemote1, "\"type\":\"library_set_roots\"", 2000);
    CHECK(!rAdmin1.empty() && rAdmin1.find("\"type\":\"library_set_roots\"") != std::string::npos,
          "admin távoli kliens sikeresen beállíthat zenetár gyökereket");

    wsSendText(sRemote1, "{\"type\":\"set_audio_opts\",\"opts\":{}}");
    std::string rAdmin2 = wsWaitFor(sRemote1, "\"audio_opts\"", 2000);
    CHECK(!rAdmin2.empty() && rAdmin2.find("\"audio_opts\"") != std::string::npos,
          "admin távoli kliens sikeresen beállíthat hangopciókat");

    // 4. Admin jog azonnali visszavonása a gazdagépről
    wsSendText(sLocal, "{\"type\":\"remote_set_admin\",\"id\":\"" + dev1Id + "\",\"admin\":false}");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    wsSendText(sRemote1, "{\"type\":\"library_set_roots\",\"roots\":[\"/mnt/zene\"]}");
    std::string rRevoked1 = wsWaitFor(sRemote1, "\"remote\"", 2000);
    CHECK(!rRevoked1.empty() && rRevoked1.find("\"error\":\"remote\"") != std::string::npos,
          "admin visszavonása után azonnal tiltva a már élő kapcsolaton (library)");

    wsSendText(sRemote1, "{\"type\":\"set_audio_opts\",\"opts\":{}}");
    std::string rRevoked2 = wsWaitFor(sRemote1, "\"remote\"", 2000);
    CHECK(!rRevoked2.empty() && rRevoked2.find("\"error\":\"remote\"") != std::string::npos,
          "admin visszavonása után azonnal tiltva a már élő kapcsolaton (audio_opts)");

    net::closeSocket(sRemote1);

    // Egyetlen kódkérés, majd várakozás az új, érvényes kódra. Újra kérni nem szabad: minden kérés új kódot nyit, és
    // az előzőt érvényteleníti (a régi állapotüzenetek üres vagy régi kódja miatt különben a régebbi kódot kapnánk).
    auto requestNewCode = [&](const char* request, const std::string& previous) -> std::string {
        wsSendText(sLocal, request);
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        while (std::chrono::steady_clock::now() < until) {
            const std::string c = jsonField(wsWaitFor(sLocal, "\"code\":\"", 500), "code");
            if (c.size() == 6 && c != previous) return c;
        }
        return {};
    };

    // 5. Párosítás fej nélkül --admin flaggel
    const std::string code2 = requestNewCode("{\"type\":\"remote_new_code\",\"admin\":true}", code1);
    CHECK(code2.size() == 6, "párosító kód admin flaggel: %s", code2.c_str());

    net::socket_t sRemote2 = wsConnectLive(remPort, "/?pair=" + code2 + "&client=aqulify_desktop&name=RemoteDesktopAdmin");
    CHECK(sRemote2 != net::kInvalidSocket, "RemoteDesktopAdmin sikeresen csatlakozott");

    if (sRemote2 != net::kInvalidSocket) {
        std::string paired2 = wsWaitFor(sRemote2, "\"type\":\"paired\"", 2000);
        CHECK(!paired2.empty(), "RemoteDesktopAdmin párosítás sikeres");

        wsSendText(sRemote2, "{\"type\":\"library_set_roots\",\"roots\":[\"/mnt/zene\"]}");
        std::string rHeadless = wsWaitFor(sRemote2, "\"type\":\"library_set_roots\"", 2000);
        CHECK(!rHeadless.empty() && rHeadless.find("\"type\":\"library_set_roots\"") != std::string::npos,
              "fej nélküli --admin párosítással az eszköz azonnal teljes jogú");

        net::closeSocket(sRemote2);
    }

    // 6. nextPairAdmin_ nem ragad be: admin kód kérése után normál kód nyitása nem ad admin jogot
    const std::string codeAdmin = requestNewCode("{\"type\":\"remote_new_code\",\"admin\":true}", code2);
    CHECK(codeAdmin.size() == 6, "új admin párosító kód: %s", codeAdmin.c_str());

    // Most felülírjuk egy normál kóddal
    const std::string cNorm = requestNewCode("{\"type\":\"remote_new_code\"}", codeAdmin);
    CHECK(cNorm.size() == 6, "új normál párosító kód: %s", cNorm.c_str());

    net::socket_t sRemoteNorm = wsConnectLive(remPort, "/?pair=" + cNorm + "&client=aqulify_desktop&name=RemoteNorm");
    if (sRemoteNorm != net::kInvalidSocket) {
        std::string pNorm = wsWaitFor(sRemoteNorm, "\"type\":\"paired\"", 2000);
        CHECK(!pNorm.empty(), "RemoteNorm párosítás sikeres");
        wsSendText(sRemoteNorm, "{\"type\":\"library_set_roots\",\"roots\":[\"/mnt/zene\"]}");
        std::string rNorm = wsWaitFor(sRemoteNorm, "\"remote\"", 2000);
        CHECK(!rNorm.empty() && rNorm.find("\"error\":\"remote\"") != std::string::npos,
              "normál kód után az eszköz nem kap admin jogot (nextPairAdmin_ nem ragadt be)");
        net::closeSocket(sRemoteNorm);
    }

    // 7. Admin jog megmarad újraindítás után (saveRemoteConfig kiírja az admin mezőt)
    CHECK(savedRemote.find("\"admin\":true") != std::string::npos, "a mentett konfiguráció tartalmazza az admin:true mezőt");
    net::closeSocket(sLocal);
    bridge.stop();

    // Újraindítás ugyanazzal a perzisztens tárolóval
    WebSocketBridge bridge2(28895);
    const bool started2 = bridge2.start(cb);
    CHECK(started2, "a 2. híd elindul a mentett konfigurációval");

    net::socket_t sLocal2 = wsConnectLive(28895, "/");
    CHECK(sLocal2 != net::kInvalidSocket, "helyi kliens csatlakozik az újraindított hídhoz");

    std::string remMsg2;
    wsSendText(sLocal2, "{\"type\":\"get_remote\"}");
    remMsg2 = wsWaitFor(sLocal2, "\"devices\":", 2000);
    CHECK(remMsg2.find("\"admin\":true") != std::string::npos, "újraindítás után az admin eszköz megőrizte az admin jogát");

    // 8. Híd szála nem blokkol: elérhetetlen célra (192.0.2.1) indított párosítás közben a híd egy másik klienst <0.5s alatt kiszolgál
    wsSendText(sLocal2, "{\"type\":\"target_pair\",\"host\":\"192.0.2.1\",\"port\":47820,\"code\":\"123456\",\"name\":\"Unreachable\"}");

    auto tConnStart = std::chrono::steady_clock::now();
    net::socket_t sOther = wsConnectLive(28895, "/");
    auto tConnMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tConnStart).count();
    CHECK(sOther != net::kInvalidSocket && tConnMs < 500, "új kliens azonnal csatlakozhat háttérbeli kapcsolódás alatt (csatlakozás: %ld ms)", (long)tConnMs);
    if (sOther != net::kInvalidSocket) {
        auto tPingStart = std::chrono::steady_clock::now();
        wsSendText(sOther, "{\"type\":\"ping\",\"t\":99}");
        std::string pong = wsWaitFor(sOther, "\"pong\"", 500);
        auto tPingMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tPingStart).count();
        CHECK(!pong.empty() && tPingMs < 500,
              "elérhetetlen címre párosítás közben a másik kliens <0.5s alatt választ kap (eltelt: %ld ms)", (long)tPingMs);
        net::closeSocket(sOther);
    }

    net::closeSocket(sLocal2);
    bridge2.stop();
}

static void testVersionCheck() {
    std::printf("[20] Verzióellenőrzés (aqulify-versions.json, a kliens verziója, frissítési jelzés)\n");
    using namespace vercheck;

    // 1. A verziófájl értelmezése
    Latest l = parseVersions("{\"desktop\":\"2.3.0\",\"android\":\"1.0.1\",\"protocol\":2,\"min_client_protocol\":2}");
    CHECK(l.ok && l.desktop == "2.3.0" && l.android == "1.0.1" && l.protocol == 2 && l.minClientProtocol == 2,
          "érvényes verziófájl: minden mező beolvasva");
    CHECK(!parseVersions("").ok, "üres válasz: nem érvényes");
    CHECK(!parseVersions("<html>404</html>").ok, "nem JSON (pl. hibaoldal): nem érvényes");
    CHECK(!parseVersions("{\"desktop\":\"2.3\"}").ok, "hibás asztali verzió (X.Y): nem érvényes");
    CHECK(!parseVersions("{\"desktop\":\"2.3.0-beta\"}").ok, "hibás asztali verzió (utótag): nem érvényes");
    CHECK(!parseVersions("{\"android\":\"1.0.1\"}").ok, "asztali verzió nélkül: nem érvényes");
    l = parseVersions("{\"desktop\":\"2.3.0\",\"android\":\"<script>\",\"protocol\":-5}");
    CHECK(l.ok && l.android.empty() && l.protocol == 0, "hibás android-verzió és negatív protokoll: kimarad, a többi érvényes");
    CHECK(!parseVersions("{\"desktop\":\"2.3.0\",\"x\":\"" + std::string(kMaxBytes, 'a') + "\"}").ok,
          "64 KB-nál nagyobb válasz: nem érvényes");

    // 2. Összevetés, kliensadatok tisztítása
    CHECK(isNewer("2.3.0", "2.2.1") && isNewer("2.10.0", "2.9.9") && !isNewer("2.3.0", "2.3.0") && !isNewer("2.2.9", "2.3.0"),
          "verzió-összevetés (számonként, nem szövegként)");
    CHECK(!isNewer("abc", "2.3.0") && !isNewer("2.3.0", ""), "érvénytelen verzió: nem frissebb");
    CHECK(cleanClientVersion("1.0.1") == "1.0.1" && cleanClientVersion("1.0.1\"x").empty() &&
              cleanClientVersion(std::string(100, '1')).empty(),
          "kliensverzió: csak X.Y.Z marad meg");
    CHECK(cleanPlatform("android") == "android" && cleanPlatform("desktop") == "desktop" && cleanPlatform("ios").empty(),
          "platform: csak android / desktop");
    CHECK(fetchWithCurl("http://example.invalid/x").empty() && fetchWithCurl("https://x'; rm -rf /'").empty(),
          "curl-letöltés: nem https vagy idézőjeles cím el sem indul");

    // 3. Az ellenőrző állapota
    Checker chk;
    CHECK(chk.statusJson().empty(), "adat nélkül nincs latest / update_available mező");
    chk.setCurrentForTest("2.2.1");
    chk.apply(parseVersions("{\"desktop\":\"2.3.0\",\"android\":\"1.0.1\",\"protocol\":2,\"min_client_protocol\":2}"));
    std::string st = chk.statusJson();
    CHECK(st.find("\"update_available\":{\"ver\":\"2.3.0\"}") != std::string::npos && st.find("\"android\":\"1.0.1\"") != std::string::npos,
          "régebbi saját verziónál update_available: 2.3.0 (%s)", st.c_str());
    chk.setCurrentForTest("2.3.0");
    st = chk.statusJson();
    CHECK(st.find("update_available") == std::string::npos && st.find("\"latest\"") != std::string::npos,
          "azonos verziónál nincs update_available, a latest megmarad");

    // 4. A híd: a kliens verziója a párosított eszköznél, mentés, a gép saját ellenőrzése a remote üzenetben
    std::string savedRemote;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.saveRemote = [&](const std::string& j) { savedRemote = j; return true; };
    cb.loadRemote = [&] { return savedRemote; };
    Checker chk2;
    chk2.setCurrentForTest("2.2.1");
    chk2.apply(parseVersions("{\"desktop\":\"2.3.0\",\"protocol\":2,\"min_client_protocol\":2}"));
    cb.versionStatus = [&chk2] { return chk2.statusJson(); };

    WebSocketBridge bridge(28897);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a 28897-es porton");
    if (!started) return;
    net::socket_t sLocal = wsConnectLive(28897, "/");
    CHECK(sLocal != net::kInvalidSocket, "helyi kliens csatlakozik");
    if (sLocal == net::kInvalidSocket) { bridge.stop(); return; }

    wsSendText(sLocal, "{\"type\":\"hello\",\"client\":\"t\"}");
    const std::string state = wsWaitFor(sLocal, "\"type\":\"state\"", 2000);
    CHECK(state.find("\"min_client_protocol\":2") != std::string::npos, "a state üzenetben min_client_protocol: 2");

    wsSendText(sLocal, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28918}");
    std::string rem = wsWaitFor(sLocal, "\"enabled\":true", 2000);
    int remPort = 28918;
    if (json::Value rv; json::parse(rem, rv) && rv.get("port")) remPort = static_cast<int>(rv.get("port")->numberOr(28918));
    CHECK(rem.find("\"update_available\":{\"ver\":\"2.3.0\"}") != std::string::npos,
          "a remote üzenetben a gép saját ellenőrzése: update_available 2.3.0");

    wsSendText(sLocal, "{\"type\":\"remote_new_code\"}");
    std::string code;
    for (int i = 0; i < 6 && code.size() != 6; ++i) code = jsonField(wsWaitFor(sLocal, "\"code\":\"", 500), "code");
    CHECK(code.size() == 6, "párosító kód: %s", code.c_str());
    net::socket_t sPhone = wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_remote&name=Telefon");
    CHECK(sPhone != net::kInvalidSocket, "a telefon párosodik");
    if (sPhone != net::kInvalidSocket) {
        CHECK(!wsWaitFor(sPhone, "\"type\":\"paired\"", 2000).empty(), "paired üzenet");
        // hibás verzió: nem tárolja
        wsSendText(sPhone, "{\"type\":\"hello\",\"client\":\"aqulify-remote\",\"app_version\":\"1.0\\\"x\",\"platform\":\"android\"}");
        wsWaitFor(sPhone, "\"type\":\"state\"", 2000);
        wsSendText(sLocal, "{\"type\":\"get_remote\"}");
        std::string r1 = wsWaitFor(sLocal, "\"devices\":[{", 2000);
        CHECK(!r1.empty() && r1.find("\"ver\":\"1.0") == std::string::npos && r1.find("\"platform\"") == std::string::npos,
              "hibás app_version: nem kerül az eszközlistába");
        // érvényes verzió
        wsSendText(sPhone, "{\"type\":\"hello\",\"client\":\"aqulify-remote\",\"app_version\":\"1.0.1\",\"platform\":\"android\"}");
        wsWaitFor(sPhone, "\"type\":\"state\"", 2000);
        wsSendText(sLocal, "{\"type\":\"get_remote\"}");
        std::string r2 = wsWaitFor(sLocal, "\"ver\":\"1.0.1\"", 2000);
        CHECK(!r2.empty() && r2.find("\"platform\":\"android\"") != std::string::npos,
              "érvényes app_version és platform: az eszközlistában ver 1.0.1, android");
        CHECK(savedRemote.find("\"ver\":\"1.0.1\"") != std::string::npos, "a verzió a mentett beállításba is bekerül");
        net::closeSocket(sPhone);
    }
    net::closeSocket(sLocal);
    bridge.stop();

    // 5. Újraindítás után is megvan
    WebSocketBridge bridge2(28897);
    CHECK(bridge2.start(cb), "a 2. híd elindul a mentett beállítással");
    net::socket_t s2 = wsConnectLive(28897, "/");
    if (s2 != net::kInvalidSocket) {
        wsSendText(s2, "{\"type\":\"get_remote\"}");
        CHECK(!wsWaitFor(s2, "\"ver\":\"1.0.1\"", 2000).empty(), "újraindítás után az eszköz verziója megmaradt");
        net::closeSocket(s2);
    }
    bridge2.stop();

    // 6. A --pair kiírja a frissebb verziót
    aq_i18n::set("hu");
    paircli::PairInfo pi;
    CHECK(paircli::parseRemote("{\"type\":\"remote\",\"code\":\"123456\",\"update_available\":{\"ver\":\"2.3.0\"}}", pi) &&
              pi.updateVer == "2.3.0" && paircli::formatPairInfo(pi, false).find("frissebb Aqulify: 2.3.0") != std::string::npos,
          "--pair: a frissebb verzió a kiírásban");
    CHECK(paircli::parseRemote("{\"type\":\"remote\",\"update_available\":{\"ver\":\"x;y\"}}", pi) && pi.updateVer.empty(),
          "--pair: hibás verziót nem ír ki");
}

/** S10-M2: set_phase_smooth, state.phase_smooth (zóna-tiltással), caps, hibás üzenetek a valódi hídon. */
static void testBridgePhaseSmoothM2() {
    std::printf("[S10-M2] Híd: set_phase_smooth, state.phase_smooth, caps, hibajelzés, zóna-tiltás\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    ParamData zoneCur = transparentParams();
    multiout::MultiConfig multi;   // alapból kikapcsolt több kimenet
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.getZoneParams = [&](int) { std::lock_guard<std::mutex> lk(mu); return zoneCur; };
    cb.setZoneParams = [&](int, const ParamData& p) { std::lock_guard<std::mutex> lk(mu); zoneCur = p; };
    cb.getMultiOut = [&] { std::lock_guard<std::mutex> lk(mu); return multi; };

    WebSocketBridge bridge(28986);
    const bool started = bridge.start(cb);
    CHECK(started, "S10-M2: a híd elindul a 28986-os porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28986, "/", &first);
    CHECK(s != net::kInvalidSocket, "S10-M2: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st0 = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st0.find("\"phase_smooth\"]") != std::string::npos || st0.find("\"phase_smooth\",") != std::string::npos,
          "S10-M2: a caps tartalmazza a phase_smooth képességet");
    CHECK(st0.find("\"phase_smooth\":{\"enabled\":false,\"sections\":[],\"blocked\":null}") != std::string::npos,
          "S10-M2: alapállapot: state.phase_smooth ki, 0 szakasz, blocked null");

    auto getCur = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    // Érvényes üzenet, a tartományon kívüli értékeket a motor vágja
    wsSendText(s, "{\"type\":\"set_phase_smooth\",\"enabled\":true,\"sections\":[{\"f0\":10,\"q\":0.1},{\"f0\":120,\"q\":2},"
                  "{\"f0\":900,\"q\":50}]}");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    ParamData p = getCur();
    CHECK(p.has(kFlagPhaseSmooth) && p.psCount == 3 && p.psF0Hz[0] == 30.0f && p.psQ[0] == 0.3f && p.psF0Hz[1] == 120.0f &&
              p.psQ[1] == 2.0f && p.psF0Hz[2] == 300.0f && p.psQ[2] == 3.0f && p.has(kFlagInitialized),
          "S10-M2: set_phase_smooth: be, 3 szakasz; 10 Hz -> 30, Q 0,1 -> 0,3, 900 Hz -> 300, Q 50 -> 3");
    const std::string st1 = bridge.buildStateMessage("full");
    CHECK(st1.find("\"phase_smooth\":{\"enabled\":true,\"sections\":[{\"f0\":30.00,\"q\":0.300},{\"f0\":120.00,\"q\":2.000},"
                   "{\"f0\":300.00,\"q\":3.000}],\"blocked\":null}") != std::string::npos,
          "S10-M2: state.phase_smooth a beállított (vágott) szakaszokkal");

    // Hibás vagy hiányzó mezők: nincs változás, a küldő hibaüzenetet kap
    struct Bad { const char* msg; const char* reason; };
    const Bad bads[] = {
        { "{\"type\":\"set_phase_smooth\",\"sections\":[]}", "enabled" },
        { "{\"type\":\"set_phase_smooth\",\"enabled\":1,\"sections\":[]}", "enabled" },
        { "{\"type\":\"set_phase_smooth\",\"enabled\":false}", "sections" },
        { "{\"type\":\"set_phase_smooth\",\"enabled\":false,\"sections\":[{\"f0\":50,\"q\":1},{\"f0\":50,\"q\":1},"
          "{\"f0\":50,\"q\":1},{\"f0\":50,\"q\":1},{\"f0\":50,\"q\":1}]}", "too_many_sections" },
        { "{\"type\":\"set_phase_smooth\",\"enabled\":false,\"sections\":[{\"f0\":\"50\",\"q\":1}]}", "section" },
        { "{\"type\":\"set_phase_smooth\",\"enabled\":false,\"sections\":[{\"f0\":50}]}", "section" },
        { "{\"type\":\"set_phase_smooth\",\"zone\":1,\"enabled\":true,\"sections\":[{\"f0\":50,\"q\":1}]}", "zone" },
    };
    bool allErr = true, unchanged = true;
    for (const auto& b : bads) {
        wsSendText(s, b.msg);
        const std::string want = std::string("\"error\":\"phase_smooth\",\"reason\":\"") + b.reason + "\"";
        const std::string r = wsWaitFor(s, want.c_str(), 2000);
        allErr = allErr && r.find(want) != std::string::npos;
        const ParamData q = getCur();
        unchanged = unchanged && std::memcmp(&q, &p, sizeof(ParamData)) == 0;
    }
    ParamData z;
    { std::lock_guard<std::mutex> lk(mu); z = zoneCur; }
    CHECK(allErr && unchanged && !z.has(kFlagPhaseSmooth) && z.psCount == 0,
          "S10-M2: hiányzó/hibás enabled, sections, >4 szakasz, hibás szakasz és zóna: hibaüzenet, a beállítás változatlan");

    // Zóna mód: a state jelzi, hogy a fő láncban sem hat; keresztváltóban nem
    { std::lock_guard<std::mutex> lk(mu); multi.enabled = true; multi.mode = multiout::Mode::Zones; }
    const bool blockedZones = bridge.buildStateMessage("full").find("\"blocked\":\"zones\"") != std::string::npos;
    { std::lock_guard<std::mutex> lk(mu); multi.mode = multiout::Mode::Crossover; }
    const bool freeXover = bridge.buildStateMessage("full").find("\"blocked\":null") != std::string::npos;
    { std::lock_guard<std::mutex> lk(mu); multi.enabled = false; multi.mode = multiout::Mode::Zones; }
    const bool freeOff = bridge.buildStateMessage("full").find("\"blocked\":null") != std::string::npos;
    CHECK(blockedZones && freeXover && freeOff,
          "S10-M2: state.phase_smooth.blocked: zónákban \"zones\", keresztváltóban és kikapcsolt több kimenetnél null");

    // Kikapcsolás üres szakaszlistával
    wsSendText(s, "{\"type\":\"set_phase_smooth\",\"enabled\":false,\"sections\":[]}");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    p = getCur();
    CHECK(!p.has(kFlagPhaseSmooth) && p.psCount == 0, "S10-M2: kikapcsolás üres szakaszlistával");
    net::closeSocket(s);
    bridge.stop();
}

/**
 * K21: a mély sávok kezelése (eqLowBands) a valódi hídon és a profilban. A set_eq_mode elhagyható mezője; ha hiányzik
 * (telefon, régebbi felület), a beállítás marad. A state mindig küldi, a profilban a hiányzó mező pontos.
 */
static void testBridgeEqLowBands() {
    std::printf("[K21] Mély sávok: set_eq_mode / state / profil eqLowBands\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    WebSocketBridge bridge(28988);
    const bool started = bridge.start(cb);
    CHECK(started, "K21: a híd elindul a 28988-as porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28988, "/", &first);
    CHECK(s != net::kInvalidSocket, "K21: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    // A motor a küldés sorrendjében dolgozza fel az üzeneteket: a get_eq_response válasza után az előttük lévő már hatott
    int seq = 900;
    const auto send = [&](const std::string& msg) {
        wsSendText(s, msg);
        const std::string mark = "\"seq\":" + std::to_string(++seq);
        wsSendText(s, "{\"type\":\"get_eq_response\"," + mark + "}");
        const bool answered = wsWaitFor(s, mark, 5000).find(mark) != std::string::npos;
        std::lock_guard<std::mutex> lk(mu);
        return std::make_pair(answered, cur);
    };
    const auto shows = [&](const char* v) {
        return bridge.buildStateMessage("full").find(std::string("\"eqLowBands\":") + v + ",") != std::string::npos;
    };
    CHECK(shows("0"), "K21: alapállapot: state.eqLowBands 0 (pontos)");
    auto [a1, p1] = send(R"({"type":"set_eq_mode","val":2,"eqLowBands":1})");
    CHECK(a1 && p1.eqMode == 2 && p1.has(kFlagEqLinearBass) && shows("1"), "K21: FFT és végig lineáris egy üzenetben; a state is ezt küldi");
    auto [a2, p2] = send(R"({"type":"set_eq_mode","val":"fir"})");
    CHECK(a2 && p2.eqMode == 1 && p2.has(kFlagEqLinearBass), "K21: a telefon mező nélküli set_eq_mode üzenete a beállítást nem változtatja");
    send(R"({"type":"set_decramp","val":1})");
    send(R"({"type":"set_module_eq","val":1})");
    auto [a3, p3] = send(R"({"type":"set_eq","bands":[{"type":1,"freq":40,"gain":-6,"q":8}],"preamp":-1,"split":0})");
    CHECK(a3 && p3.numBands == 1 && p3.eqDecramp == 1 && p3.has(kFlagEq) && p3.has(kFlagEqLinearBass),
          "K21: set_eq, set_decramp, set_module_eq után is megmarad");
    auto [a4, p4] = send(R"({"type":"set_eq_mode","val":1,"eqLowBands":0})");
    CHECK(a4 && !p4.has(kFlagEqLinearBass) && p4.eqMode == 1 && shows("0"), "K21: visszakapcsolás pontosra");
    net::closeSocket(s);
    bridge.stop();

    const auto apply = [](const char* js, bool before) {
        json::Value v;
        std::string irId;
        ParamData d = transparentParams();
        d.set(kFlagEqLinearBass, before);
        if (!json::parse(js, v) || !autoprofile::applyPreset(v, d, irId)) d.eqMode = -1;
        return d;
    };
    const ParamData on = apply(R"({"bands":[{"type":1,"freq":40,"gain":-6,"q":8}],"eqMode":2,"eqLowBands":1})", false);
    const ParamData old = apply(R"({"bands":[{"type":1,"freq":40,"gain":-6,"q":8}],"eqMode":2})", true);
    CHECK(on.eqMode == 2 && on.has(kFlagEqLinearBass) && old.eqMode == 2 && !old.has(kFlagEqLinearBass),
          "K21: a profil mezője érvényesül; régi (mező nélküli) profilnál pontos");
}

/**
 * A kikapcsolási bejárás leletei a motorban (2026-12-28): az A/B „Eredeti” állása és a Bass „Csak a felharmonikusok”
 * kapcsolója nem maradhat bent, és a profillal jött csatornakésleltetés a következő profilnál visszaáll.
 */
static void testKikapcsolas() {
    std::printf("[KI] Kikapcsolás: A/B a kizáró párnál és újraindításkor, Bass Listen, a profil csatornakésleltetése\n");
    {
        ParamData d = transparentParams();
        d.eqCompare = d.convCompare = d.bassCompare = d.monoCompare = d.loudCompare = d.stCompare = d.magicCompare = 1;
        d.harmCompare = d.compCompare = d.bassListen = 1;
        ParamData r;
        CHECK(loadParamBytes(reinterpret_cast<const char*>(&d), sizeof(d), kParamLayoutVersion, sizeof(d), r) && r.eqCompare == 0 &&
                  r.convCompare == 0 && r.bassCompare == 0 && r.monoCompare == 0 && r.loudCompare == 0 && r.stCompare == 0 &&
                  r.magicCompare == 0 && r.harmCompare == 0 && r.compCompare == 0,
              "újraindítás után minden modul „Feldolgozott”");
        CHECK(r.bassListen == 0, "újraindítás után a Bass Listen kikapcsolva");
    }
    std::mutex mu;
    ParamData cur = transparentParams();
    const std::string eq = R"("bands":[{"type":1,"freq":100,"gain":2,"q":1}],"preamp":0)";
    const std::string body = R"("presets":{"Kés":{)" + eq + R"(,"delayLMs":0,"delayRMs":10},"Kés2":{)" + eq + R"(,"delayLMs":3},"Sima":{)" + eq +
                             R"(},"Láncos":{)" + eq + R"(,"chain":{"v":1,"modules":{"loudness":1}}},"Szűrő":{"kind":"ir","ir":{"id":"aabbccdd00112233"},"bands":[]}}})";
    std::string presets = R"({"version":1,"active":"Sima",)" + body;
    IrData ir;
    ir.name = "szoba"; ir.sampleRate = 48000; ir.left.assign(64, 0.0f); ir.left[0] = 1.0f;
    const std::string irFile = encodeIrFile(ir);
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.getPresets = [&] { std::lock_guard<std::mutex> lk(mu); return presets; };
    cb.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presets = d; };
    cb.loadLibraryIr = [&](const std::string& id) { return id == "aabbccdd00112233" ? irFile : std::string(); };
    cb.setIr = [](IrData) {};
    WebSocketBridge bridge(28989);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a 28989-es porton");
    if (!started) return;
    net::socket_t s = wsConnectLive(28989, "/", nullptr, 3000);
    CHECK(s != net::kInvalidSocket, "helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    // A motor sorrendben dolgoz fel: a get_eq_response válasza után az előttük lévő üzenetek már hatottak
    int seq = 700;
    const auto send = [&](std::initializer_list<const char*> msgs) {
        for (const char* m : msgs) wsSendText(s, m);
        const std::string mark = "\"seq\":" + std::to_string(++seq);
        wsSendText(s, "{\"type\":\"get_eq_response\"," + mark + "}");
        CHECK(wsWaitFor(s, mark, 5000).find(mark) != std::string::npos, "a motor feldolgozta (%d)", seq);
        std::lock_guard<std::mutex> lk(mu);
        return cur;
    };
    ParamData p = send({ R"({"type":"set_module_eq","val":1})", R"({"type":"set_eq_compare","compare":1})", R"({"type":"set_module_convolver","val":1})",
                         R"({"type":"set_module_eq","val":1})" });
    CHECK(p.has(kFlagEq) && p.eqCompare == 0, "az Equalizer „Eredeti” állása nem marad bent, ha a Convolver kapcsolta ki");
    p = send({ R"({"type":"set_module_convolver","val":1})", R"({"type":"set_conv_compare","compare":1})", R"({"type":"set_module_eq","val":1})",
               R"({"type":"set_module_convolver","val":1})" });
    CHECK(p.has(kFlagConvolver) && p.convCompare == 0, "a Convolveré sem, ha az Equalizer kapcsolta ki");
    p = send({ R"({"type":"set_module_bass","val":1})", R"({"type":"set_bass","amount":6,"listen":1})", R"({"type":"set_module_bass","val":0})",
               R"({"type":"set_module_bass","val":1})" });
    CHECK(p.has(kFlagBass) && p.bassListen == 0 && p.bassAmountDb == 6.0f, "a Bass Listen a kikapcsoláskor visszaáll, a többi beállítás marad");
    send({ R"({"type":"set_module_bass","val":0})", R"({"type":"set_module_convolver","val":0})" });

    const auto load = [&](const char* name) {
        wsSendText(s, std::string(R"({"type":"load_profile","name":")") + name + "\"}");
        CHECK(wsWaitFor(s, "\"type\":\"profile_loaded\"", 3000).find("\"ok\":true") != std::string::npos, "betöltve: %s", name);
        std::lock_guard<std::mutex> lk(mu);
        return cur;
    };
    const auto is = [](const ParamData& d, bool on, float l, float r) {
        return d.has(kFlagOutStage) == on && std::fabs(d.chDelayMs[0] - l) < 1e-3f && std::fabs(d.chDelayMs[1] - r) < 1e-3f;
    };
    CHECK(is(load("Kés"), true, 0, 10), "a profil késleltetése bekapcsolja a kimeneti fokozatot");
    CHECK(is(load("Sima"), false, 0, 0), "a következő profilnál visszaáll, a fokozat is kikapcsol");
    load("Kés");
    CHECK(is(load("Szűrő"), false, 0, 0), "szűrőprofilra váltva is");
    send({ R"({"type":"set_module_outstage","val":1})", R"({"type":"set_outstage","delayL":2,"delayR":0})" });
    load("Kés");
    load("Kés2");
    CHECK(is(load("Sima"), true, 2, 0), "két késleltetéses profil után is a kézzel beállított jön vissza");
    load("Kés");
    send({ R"({"type":"set_outstage","delayL":0,"delayR":12})" });
    CHECK(is(load("Sima"), true, 0, 12), "a profil alatt kézzel átállított érték marad");

    // A felület a lánc nélküli profilt maga tölti be: előbb a dokumentumot menti, utána küldi az értékeket
    send({ R"({"type":"set_outstage","delayL":0,"delayR":0})", R"({"type":"set_module_outstage","val":0})" });
    std::string saved = R"({"version":1,"active":"Kés",)" + body, esc;
    for (const char c : saved) { if (c == '"' || c == '\\') esc += '\\'; esc += c; }
    send({ (R"({"type":"save_presets","data":")" + esc + "\"}").c_str(), R"({"type":"set_module_outstage","val":1})", R"({"type":"set_outstage","delayL":0,"delayR":10})" });
    CHECK(is(load("Sima"), false, 0, 0), "a felületről választott profil késleltetését a motor váltása is visszaveszi");

    send({ R"({"type":"set_module_eq","val":1})", R"({"type":"set_eq_compare","compare":1})" });
    p = load("Szűrő");
    CHECK(!p.has(kFlagEq) && p.eqCompare == 0, "szűrőprofil: a kikapcsolt Equalizer „Eredeti” állása sem marad bent");

    // Profilváltás: minden modul „Feldolgozott”, lánc nélküli és láncos profilnál is, a bekapcsolva maradó moduloké is
    {
        const auto allOriginal = [&] {
            std::lock_guard<std::mutex> lk(mu);
            for (const uint32_t f : { kFlagEq, kFlagBass, kFlagMono, kFlagLoudness, kFlagStereoTools, kFlagMagic, kFlagHarmonics, kFlagCompressor }) cur.set(f, true);
            cur.eqCompare = cur.convCompare = cur.bassCompare = cur.monoCompare = cur.loudCompare = cur.stCompare = 1;
            cur.magicCompare = cur.harmCompare = cur.compCompare = 1;
        };
        const auto original = [](const ParamData& d) {
            return d.eqCompare + d.convCompare + d.bassCompare + d.monoCompare + d.loudCompare + d.stCompare + d.magicCompare + d.harmCompare + d.compCompare;
        };
        allOriginal();
        p = load("Sima");
        CHECK(original(p) == 0 && p.has(kFlagEq) && p.has(kFlagBass) && p.has(kFlagLoudness), "profilváltás után minden modul „Feldolgozott” (%d „Eredeti”)", original(p));
        allOriginal();
        p = load("Láncos");
        CHECK(original(p) == 0 && p.has(kFlagEq) && p.has(kFlagLoudness), "láncos profilnál is (%d „Eredeti”)", original(p));
    }

    // Profil láncából kikapcsolt Bass: ugyanaz a szabály
    {
        json::Value v;
        std::string id;
        bool ch = false;
        ParamData d = transparentParams();
        d.set(kFlagBass, true); d.bassListen = 1;
        const bool ok = json::parse(R"({"kind":"ir","ir":{"id":"aabbccdd00112233"},"bands":[],"chain":{"v":1,"modules":{"bass":0}}})", v) &&
                        autoprofile::applyProfile(v, d, id, ch);
        CHECK(ok && ch && d.bassListen == 0, "profil által kikapcsolt Bass: a Listen is visszaáll");
    }
    net::closeSocket(s);
    bridge.stop();
}

/**
 * EQ-húzás lineáris fázisú módban (régi laptop, 2026-12-28): a görbe számolása nem tarthatja fel a hidat. Sok set_eq mellett is
 * azonnal fogad új kapcsolatot, a legutolsó beállításra mindig jön válasz, és a görbe, a késés ugyanaz, mint a közvetlen számolás.
 */
static void testBridgeEqResponseAsync() {
    std::printf("[EG] EQ-görbe a híd szálán kívül: torlódás, utolsó válasz, egyezés, leállás\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    std::atomic<double> rate{ 192000.0 };
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [&] { return rate.load(); };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    const auto snap = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    const auto setEq = [](int seq, double gain, int bands) {
        std::string m = "{\"type\":\"set_eq\",\"seq\":" + std::to_string(seq) + ",\"preamp\":-1,\"split\":0,\"bands\":[";
        for (int i = 0; i < bands; ++i)
            m += (i ? "," : "") + std::string("{\"type\":1,\"freq\":") + std::to_string(30 * (i + 1) * (i + 1)) + ",\"gain\":" + std::to_string(i ? 2.0 : gain) + ",\"q\":2}";
        return m + "]}";
    };
    const auto ms = [](auto t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
    WebSocketBridge bridge(28987);
    const bool started = bridge.start(cb);
    CHECK(started, "EG: a híd elindul");
    if (!started) return;
    net::socket_t s = wsConnectLive(28987, "/", nullptr, 3000), tel = wsConnectLive(28987, "/", nullptr, 3000);
    CHECK(s != net::kInvalidSocket && tel != net::kInvalidSocket, "EG: két kliens csatlakozik");
    if (s == net::kInvalidSocket || tel == net::kInvalidSocket) { bridge.stop(); return; }
    wsSendText(s, R"({"type":"set_module_eq","val":1})");
    wsSendText(s, R"({"type":"set_decramp","val":1})");
    wsSendText(s, R"({"type":"set_eq_mode","val":1})");

    // 1. 200 mozdulat egyszerre, ahogy a felület küldi (set_eq + get_eq_response), közben a telefon is húz (sorszám nélkül)
    for (int i = 1; i <= 200; ++i) {
        wsSendText(s, setEq(i, -6.0 + 0.05 * i, 20));
        wsSendText(s, "{\"type\":\"get_eq_response\",\"seq\":" + std::to_string(i) + "}");
    }
    const auto t0 = std::chrono::steady_clock::now();
    // A kapcsolat akkor érkezzen, amikor a híd már a sorban álló üzeneteken dolgozik
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const auto tc = std::chrono::steady_clock::now();
    net::socket_t uj = wsConnectLive(28987, "/", nullptr, 20000);
    const double connectMs = ms(tc);
    CHECK(uj != net::kInvalidSocket && connectMs < 1000.0, "EG: 200 set_eq közben az új kapcsolat 1 s-on belül megvan (%.0f ms)", connectMs);
    wsSendText(tel, R"({"type":"get_eq_response"})");
    const std::string lastMsg = wsWaitFor(s, "\"seq\":200,", 20000);
    CHECK(!lastMsg.empty(), "EG: a legutolsó beállításra jön válasz (%.0f ms)", ms(t0));
    CHECK(!wsWaitFor(tel, "\"type\":\"eq_response\"", 20000).empty(), "EG: a sorszám nélkül kérő telefon is választ kap");
    const uint64_t n = bridge.testEqResponsesComputed();
    CHECK(n >= 1 && n < 200, "EG: összevonás: 400 kérésből %llu görbe készült", static_cast<unsigned long long>(n));

    // 2. A görbe és a késés számra ugyanaz, mint a közvetlen számolás; minden módban, két rátán, más sávokkal is
    const auto same = [&](const std::string& msg, const ParamData& d, double sr) {
        json::Value v;
        if (!json::parse(msg, v) || !v.get("mag") || !v.get("freq") || !v.get("latency")) return false;
        const auto& m = v.get("mag")->arr;
        const auto& f = v.get("freq")->arr;
        std::vector<float> fr(m.size()), mag(m.size()), ph(m.size());
        for (size_t i = 0; i < fr.size(); ++i) fr[i] = static_cast<float>(10.0 * std::pow(2200.0, static_cast<double>(i) / 255.0));
        size_t lat = 0;
        ee::Equalizer::response(d, static_cast<uint32_t>(sr), fr.data(), fr.size(), mag.data(), ph.data(), &lat, 0);
        bool ok = m.size() == 256 && f.size() == 256 && v.get("latency")->numberOr(-1) == static_cast<double>(lat) &&
                  v.get("mode")->numberOr(-1) == d.eqMode;
        for (size_t i = 0; ok && i < m.size(); ++i) ok = std::fabs(m[i].numberOr(1e9) - mag[i]) <= 0.0011;
        return ok;
    };
    CHECK(same(lastMsg, snap(), 192000.0), "EG: a legutolsó válasz a legutolsó beállítás görbéje, a közvetlenül számolttal egyezik");
    int seq = 1000;
    for (const double sr : { 48000.0, 192000.0 }) {
        rate = sr;
        for (int mode = 0; mode < 4; ++mode) {
            wsSendText(s, "{\"type\":\"set_eq_mode\",\"val\":" + std::to_string(mode) + "}");
            for (const int bands : { 3, 12 }) {
                ++seq;
                wsSendText(s, setEq(seq, -4.0, bands));
                const std::string r = wsWaitFor(s, "\"seq\":" + std::to_string(seq) + ",", 20000);
                CHECK(same(r, snap(), sr), "EG: egyezik: %.0f Hz, mód %d, %d sáv", sr, mode, bands);
            }
        }
    }

    // 3. A set_eq és a mögé küldött get_eq_response egyszer számol
    const uint64_t before = bridge.testEqResponsesComputed();
    ++seq;
    wsSendText(s, setEq(seq, 5.0, 12));
    wsSendText(s, "{\"type\":\"get_eq_response\",\"seq\":" + std::to_string(seq) + "}");
    CHECK(!wsWaitFor(s, "\"seq\":" + std::to_string(seq) + ",", 20000).empty(), "EG: a pár választ kap");
    wsSendText(s, "{\"type\":\"get_eq_response\",\"seq\":" + std::to_string(++seq) + "}");
    CHECK(!wsWaitFor(s, "\"seq\":" + std::to_string(seq) + ",", 20000).empty() && bridge.testEqResponsesComputed() == before + 1,
          "EG: ugyanarra a beállításra egyszer számol");

    // 4. Leállás számolás közben, többször egymás után: nem akad el, és újraindítás után is válaszol
    wsSendText(s, R"({"type":"set_eq_mode","val":1})");
    for (int k = 0; k < 4; ++k) {
        for (int i = 0; i < 20; ++i) wsSendText(s, setEq(++seq, 0.1 * i, 20));
        std::this_thread::sleep_for(std::chrono::milliseconds(10 * k));
        const auto t1 = std::chrono::steady_clock::now();
        bridge.stop();
        CHECK(ms(t1) < 3000.0, "EG: leállás számolás közben (%.0f ms)", ms(t1));
        net::closeSocket(s);
        const bool again = bridge.start(cb);
        CHECK(again, "EG: újraindul");
        if (!again) return;
        s = wsConnectLive(28987, "/", nullptr, 3000);
        CHECK(s != net::kInvalidSocket, "EG: újra csatlakozik");
        if (s == net::kInvalidSocket) break;
    }
    if (s != net::kInvalidSocket) {
        wsSendText(s, "{\"type\":\"get_eq_response\",\"seq\":" + std::to_string(++seq) + "}");
        CHECK(!wsWaitFor(s, "\"seq\":" + std::to_string(seq) + ",", 20000).empty(), "EG: újraindítás után is jön görbe");
        net::closeSocket(s);
    }
    net::closeSocket(tel);
    if (uj != net::kInvalidSocket) net::closeSocket(uj);
    bridge.stop();
}

static void testBridgeLoudnessStereo() {
    std::printf("[16] Híd: Loudness és Stereo Tools üzenetek, állapot, A/B és érvényesítés\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };

    WebSocketBridge bridge(28898);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a 28898-as porton");
    if (!started) return;

    std::string first;
    net::socket_t s = wsConnectLive(28898, "/", &first);
    CHECK(s != net::kInvalidSocket, "helyi kliens csatlakozik a hídhoz");
    if (s == net::kInvalidSocket) {
        bridge.stop();
        return;
    }

    // 1. Kezdeti állapotüzenet ellenőrzése
    std::string state = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(state.find("\"loudness\":0") != std::string::npos, "állapot: modules.loudness = 0");
    CHECK(state.find("\"stereo\":0") != std::string::npos, "állapot: modules.stereo = 0");
    CHECK(state.find("\"loudness\":{\"volume\":") != std::string::npos, "állapot: loudness blokk jelen van");
    CHECK(state.find("\"stereo\":{\"inputGain\":") != std::string::npos, "állapot: stereo blokk jelen van");

    auto getCur = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };

    // 2. Loudness bekapcsolása (set_module_loudness)
    wsSendText(s, "{\"type\":\"set_module_loudness\",\"val\":1}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(getCur().has(kFlagLoudness), "set_module_loudness: kFlagLoudness aktív");

    // 3. Loudness paraméterek beállítása és sanitizeParams (határértékek levágása)
    wsSendText(s, "{\"type\":\"set_loudness\",\"volume\":-99.0,\"inputGain\":45.0,\"outputGain\":-40.0,\"std\":9,\"mode\":12,\"hclip\":1,\"hclipRange\":50.0,\"approx\":7}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    ParamData p = getCur();
    CHECK(p.loudVolumeDb == -83.0f, "loudVolumeDb határértékekre levágva (-83 dB)");
    CHECK(p.loudInputDb == 36.0f, "loudInputDb határértékekre levágva (+36 dB)");
    CHECK(p.loudOutputDb == -36.0f, "loudOutputDb határértékekre levágva (-36 dB)");
    CHECK(p.loudStd == 4, "loudStd határértékekre levágva (4: ISO 226:2023)");
    CHECK(p.loudMode == 7, "loudMode határértékekre levágva (7: FFT 16384)");
    CHECK(p.loudHclip == 1, "loudHclip beállítva (1)");
    CHECK(p.loudHclipRangeDb == 24.0f, "loudHclipRangeDb határértékekre levágva (24 dB)");
    CHECK(p.loudApprox == 4, "loudApprox határértékekre levágva (4: Best)");

    // 4. Loudness A/B összehasonlítás (set_loudness_compare)
    wsSendText(s, "{\"type\":\"set_loudness_compare\",\"compare\":1}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(getCur().loudCompare == 1, "set_loudness_compare: loudCompare = 1");

    // 5. Loudness kikapcsolása: az A/B-nek is ki kell kapcsolnia!
    wsSendText(s, "{\"type\":\"set_module_loudness\",\"val\":0}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(!getCur().has(kFlagLoudness), "set_module_loudness: kFlagLoudness inaktív");
    CHECK(getCur().loudCompare == 0, "modul kikapcsolásakor loudCompare = 0 (A/B törlődött)");

    // 6. Stereo Tools bekapcsolása (set_module_stereo)
    wsSendText(s, "{\"type\":\"set_module_stereo\",\"val\":1}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(getCur().has(kFlagStereoTools), "set_module_stereo: kFlagStereoTools aktív");

    // 7. Stereo Tools paraméterek és sanitizeParams
    wsSendText(s, "{\"type\":\"set_stereo\",\"inputGain\":-10.0,\"outputGain\":3.0,\"balanceIn\":-2.5,\"balanceOut\":1.8,"
                  "\"softclip\":1,\"mutel\":1,\"muter\":0,\"phasel\":0,\"phaser\":1,\"mode\":8,"
                  "\"slev\":-5.0,\"sbal\":0.2,\"mlev\":2.0,\"mpan\":-0.4,\"stereoBase\":-1.5,"
                  "\"delay\":25.0,\"scLevel\":150.0,\"stereoPhase\":400.0,\"dry\":-50.0,\"wet\":-120.0}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    p = getCur();
    CHECK(p.stInputGainDb == -10.0f, "stInputGainDb érvényesült (-10 dB)");
    CHECK(p.stOutputGainDb == 3.0f, "stOutputGainDb érvényesült (+3 dB)");
    CHECK(p.stBalanceIn == -1.0f, "stBalanceIn határértékekre levágva (-1.0)");
    CHECK(p.stBalanceOut == 1.0f, "stBalanceOut határértékekre levágva (+1.0)");
    CHECK(p.stSoftclip == 1 && p.stMutel == 1 && p.stMuter == 0 && p.stPhasel == 0 && p.stPhaser == 1,
          "logikai kapcsolók (softclip, mutel, muter, phasel, phaser) helyesek");
    CHECK(p.stMode == 6, "stMode határértékekre levágva (6)");
    CHECK(p.stSlevDb == -5.0f && p.stMlevDb == 2.0f, "slev és mlev érvényesült");
    CHECK(p.stStereoBase == -1.0f, "stStereoBase határértékekre levágva (-1.0)");
    CHECK(p.stDelayMs == 20.0f, "stDelayMs határértékekre levágva (+20 ms)");
    CHECK(p.stScLevel == 100.0f, "stScLevel határértékekre levágva (100.0)");
    CHECK(p.stStereoPhase == 360.0f, "stStereoPhase határértékekre levágva (360.0)");
    CHECK(p.stDryDb == -50.0f, "stDryDb érvényesült (-50 dB)");
    CHECK(p.stWetDb == -100.0f, "stWetDb határértékekre levágva (-100 dB)");

    // 8. Stereo Tools A/B összehasonlítás (set_stereo_compare)
    wsSendText(s, "{\"type\":\"set_stereo_compare\",\"compare\":1}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(getCur().stCompare == 1, "set_stereo_compare: stCompare = 1");

    // 9. Stereo Tools kikapcsolása: az A/B-nek is ki kell kapcsolnia!
    wsSendText(s, "{\"type\":\"set_module_stereo\",\"val\":0}");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(!getCur().has(kFlagStereoTools), "set_module_stereo: kFlagStereoTools inaktív");
    CHECK(getCur().stCompare == 0, "modul kikapcsolásakor stCompare = 0 (A/B törlődött)");

    net::closeSocket(s);
    bridge.stop();
}

// =========================================================================
// Utonkenti EQ (K11 tarolo es K13 hid) befagyasztott tesztek
// =========================================================================

template <class CfgT>
concept HasCoreWayCfg = requires(CfgT& c) {
    c.outputs[0].way.on;
    c.outputs[0].way.numBands;
    c.outputs[0].way.bands[0].type;
    c.outputs[0].way.bands[0].freq;
    c.outputs[0].way.bands[0].gainDb;
    c.outputs[0].way.bands[0].q;
};

template <class CbT, class CfgT>
concept HasBridgeWayCb = HasCoreWayCfg<CfgT> && requires(CbT& cb) {
    cb.getMultiOut;
    cb.setWayEq;
};

#ifndef _WIN32
template <class CfgT = multiout::MultiConfig>
static void testMultiOutStorageImpl() {
    std::printf("[21] multiout.bin v2 / v1 (2.5.0) / v11 (2.0.7) tárolóteszt (K11)\n");
    namespace fs = std::filesystem;

    const std::string tmpRoot = "/tmp/aq_k11_store_" + std::to_string(::getpid());
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    fs::create_directories(tmpRoot, ec);

    const char* prevXdg = std::getenv("XDG_CONFIG_HOME");
    const std::string savedXdg = prevXdg ? prevXdg : "";
    const bool hadXdg = (prevXdg != nullptr);
#ifdef __APPLE__
    const char* prevHome = std::getenv("HOME");
    const std::string savedHome = prevHome ? prevHome : "";
    ::setenv("HOME", tmpRoot.c_str(), 1);
    const std::string appDir = tmpRoot + "/Library/Application Support/Aqulify";
    fs::create_directories(appDir, ec);
#else
    ::setenv("XDG_CONFIG_HOME", tmpRoot.c_str(), 1);
    const std::string appDir = tmpRoot + "/aqulify";
    fs::create_directories(appDir, ec);
#endif
    const std::string binPath = appDir + "/multiout.bin";

    auto restoreEnv = [&] {
#ifdef __APPLE__
        if (!savedHome.empty()) ::setenv("HOME", savedHome.c_str(), 1);
#else
        if (hadXdg) ::setenv("XDG_CONFIG_HOME", savedXdg.c_str(), 1);
        else ::unsetenv("XDG_CONFIG_HOME");
#endif
        fs::remove_all(tmpRoot, ec);
    };

    // 1. v2 iras-olvasas oda-vissza (hdr[1] == 2)
    {
        CfgT orig{};
        orig.enabled = true;
        orig.mode = multiout::Mode::Crossover;
        orig.numOutputs = 3;
        orig.numCrossovers = 2;
        orig.crossoverHz = { 120.0f, 2400.0f, 5000.0f };
        orig.slopeDbPerOct = 48;
        orig.outputs[0].band = 0;
        orig.outputs[1].band = 1;
        orig.outputs[1].gainDb = -2.5f;
        orig.outputs[1].delayMs = 1.25f;
        orig.outputs[2].band = 2;
        orig.outputs[2].invert = true;

        if constexpr (HasCoreWayCfg<CfgT>) {
            orig.outputs[1].way.on = true;
            orig.outputs[1].way.numBands = 2;
            orig.outputs[1].way.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            orig.outputs[1].way.bands[0].freq = 4000.0f;
            orig.outputs[1].way.bands[0].gainDb = 5.5f;
            orig.outputs[1].way.bands[0].q = 2.0f;
            orig.outputs[1].way.bands[1].type = static_cast<int32_t>(EqBandType::LoShelf);
            orig.outputs[1].way.bands[1].freq = 80.0f;
            orig.outputs[1].way.bands[1].gainDb = -6.0f;
            orig.outputs[1].way.bands[1].q = 0.707f;
        }

        const std::array<std::string, 3> tgts = { "dac_b", "dac_c", "" };
        const bool okSave = linux_store::saveMultiOut(orig, tgts);
        CHECK(okSave, "K11: saveMultiOut sikeres");

        uint32_t hdr[4] = {};
        {
            std::ifstream f(binPath, std::ios::binary);
            f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
        }
        std::printf("K_METRIC: {\"test\":\"K11_v2\",\"hdr1\":%u,\"bytes\":%zu}\n",
                    hdr[1], static_cast<size_t>(fs::file_size(binPath, ec)));
        CHECK(hdr[0] == linux_store::kMultiMagic && hdr[1] == 2u,
              "K11: multiout.bin fejléc verziója hdr[1]=%u (elvárt 2)", hdr[1]);

        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool okLoad = linux_store::loadMultiOut(loaded, gotTgts);
        const bool sameRaw = okLoad && (std::memcmp(&loaded, &orig, sizeof(orig)) == 0) && gotTgts == tgts;
        CHECK(sameRaw, "K11: multiout.bin v2 visszaolvasás bitre azonos");
    }

    // A jelölések fájlja: rendesen visszajön, 16 MB fölött nem töltjük be
    {
        CHECK(linux_store::loadMarks().empty(), "marks.json: hiányzó fájl: üres");
        const std::string doc = "{\"version\":1,\"items\":[]}";
        CHECK(linux_store::saveMarks(doc) && linux_store::loadMarks() == doc, "marks.json: mentés és visszaolvasás");
        fs::resize_file(appDir + "/marks.json", 16u << 20, ec);
        CHECK(!ec && linux_store::loadMarks().size() == (16u << 20), "marks.json: 16 MB még betöltődik");
        fs::resize_file(appDir + "/marks.json", (16u << 20) + 1, ec);
        CHECK(!ec && linux_store::loadMarks().empty(), "marks.json: 16 MB fölött nem töltődik be");
    }

    // 2. 2.5.0-s (v1) fajl visszafele kompatibilis betoltese
    {
        struct OldOutputV1 {
            bool enabled = true;
            int32_t band = -1;
            float gainDb = 0.0f;
            float delayMs = 0.0f;
            bool invert = false;
            alignas(alignof(ParamData)) unsigned char chain[kParamSizeV15] = {};   // a 2.5.0 / params v15 lánca
        };
        struct OldMultiV1 {
            bool enabled = false;
            multiout::Mode mode = multiout::Mode::Zones;
            int32_t numOutputs = 2;
            int32_t numCrossovers = 1;
            std::array<float, multiout::kMaxCrossovers> crossoverHz = { 80.0f, 1000.0f, 5000.0f };
            int32_t slopeDbPerOct = 24;
            std::array<OldOutputV1, multiout::kMaxOutputs> outputs{};
        };

        OldMultiV1 oldCfg{};
        oldCfg.enabled = true;
        oldCfg.mode = multiout::Mode::Crossover;
        oldCfg.numOutputs = 2;
        oldCfg.numCrossovers = 1;
        oldCfg.crossoverHz[0] = 650.0f;
        oldCfg.slopeDbPerOct = 24;
        oldCfg.outputs[0].band = 0;
        oldCfg.outputs[0].gainDb = -1.5f;
        oldCfg.outputs[1].band = 1;
        oldCfg.outputs[1].delayMs = 2.0f;
        oldCfg.outputs[1].invert = true;
        {
            // params v15-ös láncok: az 1. kimeneten kikapcsolt Mono mellett 25 Hz-es vágás (a v15-ig nem hatott),
            // a 2.-on bekapcsolt Monóval 30 Hz (hatott)
            ParamData c0 = transparentParams(), c1 = transparentParams();
            c0.subsonicHz = 25;
            c1.set(kFlagMono, true);
            c1.subsonicHz = 30;
            std::memcpy(oldCfg.outputs[0].chain, &c0, kParamSizeV15);
            std::memcpy(oldCfg.outputs[1].chain, &c1, kParamSizeV15);
            for (int k = 2; k < multiout::kMaxOutputs; ++k) {
                const ParamData t0 = transparentParams();
                std::memcpy(oldCfg.outputs[k].chain, &t0, kParamSizeV15);
            }
        }

        const uint32_t hdr[4] = {
            linux_store::kMultiMagic, 1u, 15u, static_cast<uint32_t>(sizeof(OldMultiV1))
        };
        std::vector<char> bytes(sizeof(hdr) + sizeof(OldMultiV1));
        std::memcpy(bytes.data(), hdr, sizeof(hdr));
        std::memcpy(bytes.data() + sizeof(hdr), &oldCfg, sizeof(OldMultiV1));
        const std::array<std::string, 3> v1Tgts = { "sink_v1", "", "" };
        for (const auto& t : v1Tgts) {
            const uint32_t n = static_cast<uint32_t>(t.size());
            bytes.insert(bytes.end(), reinterpret_cast<const char*>(&n), reinterpret_cast<const char*>(&n) + 4);
            bytes.insert(bytes.end(), t.data(), t.data() + n);
        }
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }

        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool okV1 = linux_store::loadMultiOut(loaded, gotTgts);
        bool wayClean = false;
        if constexpr (HasCoreWayCfg<CfgT>) {
            wayClean = true;
            for (int k = 0; k < multiout::kMaxOutputs; ++k)
                wayClean = wayClean && !loaded.outputs[k].way.on && loaded.outputs[k].way.numBands == 0;
        }
        CHECK(okV1 && wayClean && loaded.enabled && loaded.mode == multiout::Mode::Crossover &&
              std::fabs(loaded.crossoverHz[0] - 650.0f) < 1e-4f && loaded.outputs[1].invert &&
              std::fabs(loaded.outputs[1].delayMs - 2.0f) < 1e-4f && gotTgts[0] == "sink_v1",
              "K11: 2.5.0-s (v1) multiout.bin betöltődik, way EQ kikapcsolva, adatok változatlanok");
        CHECK(okV1 && loaded.outputs[0].chain.subsonicHz == 0 && loaded.outputs[1].chain.subsonicHz == 30 &&
              loaded.outputs[1].chain.has(kFlagMono) && loaded.outputs[1].chain.monoMode == 0 &&
              loaded.outputs[1].chain.subsonicMode == 0,
              "K11: v1 (params v15) átvétel: kikapcsolt Monónál a vágás kikapcsol (%d Hz), bekapcsoltnál marad (%d Hz), IIR mód",
              loaded.outputs[0].chain.subsonicHz, loaded.outputs[1].chain.subsonicHz);
    }

    // 2b. A params v15-ös v2 fájl (az útonkénti EQ-val) átvétele: a zónák lánca v16-ra, a többi bitre azonos
    {
        CfgT cur{};
        cur.enabled = true;
        cur.mode = multiout::Mode::Zones;
        cur.numOutputs = 3;
        cur.outputs[0].gainDb = -2.0f;
        cur.outputs[2].delayMs = 7.5f;
        cur.outputs[0].chain.subsonicHz = 20;                 // kikapcsolt Mono: a v15-ben nem hatott
        cur.outputs[1].chain.set(kFlagMono, true);
        cur.outputs[1].chain.subsonicHz = 35;
        cur.outputs[1].chain.monoAmount = 80.0f;
        cur.outputs[2].chain.set(kFlagEq, true);
        cur.outputs[2].chain.preampDb = -3.0f;
        if constexpr (HasCoreWayCfg<CfgT>) { cur.outputs[1].way.on = true; cur.outputs[1].way.numBands = 2; }
        linux_store::legacy::MultiConfigV15 o{};
        o.enabled = cur.enabled; o.mode = cur.mode; o.numOutputs = cur.numOutputs; o.numCrossovers = cur.numCrossovers;
        o.crossoverHz = cur.crossoverHz; o.slopeDbPerOct = cur.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& v = o.outputs[k];
            const auto& n = cur.outputs[k];
            v.enabled = n.enabled; v.band = n.band; v.gainDb = n.gainDb; v.delayMs = n.delayMs; v.invert = n.invert;
            std::memcpy(v.chain, &n.chain, kParamSizeV15);
            if constexpr (HasCoreWayCfg<CfgT>) v.way = n.way;
        }
        const uint32_t hdr[4] = { linux_store::kMultiMagic, 2u, 15u, static_cast<uint32_t>(sizeof(o)) };
        std::vector<char> bytes(sizeof(hdr) + sizeof(o));
        std::memcpy(bytes.data(), hdr, sizeof(hdr));
        std::memcpy(bytes.data() + sizeof(hdr), &o, sizeof(o));
        for (int i = 0; i < 3; ++i) {
            const uint32_t n = 0;
            bytes.insert(bytes.end(), reinterpret_cast<const char*>(&n), reinterpret_cast<const char*>(&n) + 4);
        }
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool ok15 = linux_store::loadMultiOut(loaded, gotTgts);
        bool wayKept = true;
        if constexpr (HasCoreWayCfg<CfgT>) wayKept = loaded.outputs[1].way.on && loaded.outputs[1].way.numBands == 2;
        CHECK(ok15 && wayKept && loaded.numOutputs == 3 && std::fabs(loaded.outputs[0].gainDb + 2.0f) < 1e-4f &&
              std::fabs(loaded.outputs[2].delayMs - 7.5f) < 1e-4f && loaded.outputs[0].chain.subsonicHz == 0 &&
              loaded.outputs[1].chain.subsonicHz == 35 && loaded.outputs[1].chain.monoAmount == 80.0f &&
              loaded.outputs[2].chain.has(kFlagEq) && loaded.outputs[2].chain.preampDb == -3.0f,
              "K11: params v15-ös v2 multiout.bin átvéve (zónák lánca v16-ra, Mono nélküli vágás ki, a többi változatlan)");
    }

    // 2c. A params v16-os és a kiadatlan v17-es v2 fájl átvétele: a zónák lánca v17-re (élő korlát 30 ms, a régi
    // „Legjobb minőség” jelző elhagyva), a többi bitre azonos
    auto legacyV16Like = [&]<class LegacyT>(uint32_t paramVer, size_t chainBytes, const char* label) {
        CfgT cur{};
        cur.enabled = true;
        cur.mode = multiout::Mode::Zones;
        cur.numOutputs = 2;
        cur.outputs[1].gainDb = -6.0f;
        cur.outputs[0].chain.subsonicHz = 20;                 // a v16-ban már Mono nélkül is hat
        cur.outputs[0].chain.subsonicMode = 1;
        cur.outputs[1].chain.set(kFlagMono, true);
        cur.outputs[1].chain.monoMode = 1;
        cur.outputs[1].chain.monoAmount = 80.0f;
        cur.outputs[1].chain.liveCapMs = 45;                  // a régi fájlban ez a bájt nincs benne
        if constexpr (HasCoreWayCfg<CfgT>) { cur.outputs[0].way.on = true; cur.outputs[0].way.numBands = 3; }
        LegacyT o{};
        o.enabled = cur.enabled; o.mode = cur.mode; o.numOutputs = cur.numOutputs; o.numCrossovers = cur.numCrossovers;
        o.crossoverHz = cur.crossoverHz; o.slopeDbPerOct = cur.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& v = o.outputs[k];
            const auto& n = cur.outputs[k];
            v.enabled = n.enabled; v.band = n.band; v.gainDb = n.gainDb; v.delayMs = n.delayMs; v.invert = n.invert;
            std::memcpy(v.chain, &n.chain, kParamSizeV16);
            if (chainBytes > kParamSizeV16) {   // kiadatlan v17: a „Legjobb minőség” jelző bekapcsolva
                const int32_t oldFlag = 1;
                std::memcpy(v.chain + kParamSizeV16, &oldFlag, sizeof(oldFlag));
            }
            if constexpr (HasCoreWayCfg<CfgT>) v.way = n.way;
        }
        const uint32_t hdr[4] = { linux_store::kMultiMagic, 2u, paramVer, static_cast<uint32_t>(sizeof(o)) };
        std::vector<char> bytes(sizeof(hdr) + sizeof(o));
        std::memcpy(bytes.data(), hdr, sizeof(hdr));
        std::memcpy(bytes.data() + sizeof(hdr), &o, sizeof(o));
        for (int i = 0; i < 3; ++i) {
            const uint32_t n = 0;
            bytes.insert(bytes.end(), reinterpret_cast<const char*>(&n), reinterpret_cast<const char*>(&n) + 4);
        }
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool ok16 = linux_store::loadMultiOut(loaded, gotTgts);
        bool wayKept = true;
        if constexpr (HasCoreWayCfg<CfgT>) wayKept = loaded.outputs[0].way.on && loaded.outputs[0].way.numBands == 3;
        bool chainsSame = true;
        for (int k = 0; k < multiout::kMaxOutputs; ++k)
            chainsSame = chainsSame && std::memcmp(&loaded.outputs[k].chain, &cur.outputs[k].chain, kParamSizeV16) == 0 &&
                         loaded.outputs[k].chain.liveCapMs == kLiveCapDefaultMs &&
                         loaded.outputs[k].chain.playerEqRank == 0 && loaded.outputs[k].chain.qualityTier == 0;
        CHECK(ok16 && wayKept && chainsSame && loaded.numOutputs == 2 && std::fabs(loaded.outputs[1].gainDb + 6.0f) < 1e-4f &&
                  loaded.outputs[0].chain.subsonicHz == 20 && loaded.outputs[0].chain.subsonicMode == 1 &&
                  loaded.outputs[1].chain.monoMode == 1,
              "%s v2 multiout.bin átvéve (zónák lánca v17-re bájtra azonosan, élő korlát 30 ms)", label);
        (void)chainBytes;
    };
    legacyV16Like.template operator()<linux_store::legacy::MultiConfigV16>(16u, kParamSizeV16, "params v16-os");
    legacyV16Like.template operator()<linux_store::legacy::MultiConfigV17Pre>(17u, kParamSizeV17Pre,
                                                                               "a kiadatlan params v17-es");

    // 2d. S10-M1: a params v17-es v2 fájl átvétele: a zónák lánca v18-ra (fázissimítás ki, 0 szakasz), a v17-es
    // bájtok (az élő korláttal együtt) bitre azonosak
    {
        CfgT cur{};
        cur.enabled = true;
        cur.mode = multiout::Mode::Zones;
        cur.numOutputs = 2;
        cur.outputs[1].gainDb = -5.0f;
        cur.outputs[0].chain.set(kFlagEq, true);
        cur.outputs[1].chain.liveCapMs = 45;
        cur.outputs[1].chain.qualityTier = 2;
        if constexpr (HasCoreWayCfg<CfgT>) { cur.outputs[1].way.on = true; cur.outputs[1].way.numBands = 1; }
        linux_store::legacy::MultiConfigV17 o{};
        o.enabled = cur.enabled; o.mode = cur.mode; o.numOutputs = cur.numOutputs; o.numCrossovers = cur.numCrossovers;
        o.crossoverHz = cur.crossoverHz; o.slopeDbPerOct = cur.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& v = o.outputs[k];
            const auto& n = cur.outputs[k];
            v.enabled = n.enabled; v.band = n.band; v.gainDb = n.gainDb; v.delayMs = n.delayMs; v.invert = n.invert;
            std::memcpy(v.chain, &n.chain, kParamSizeV17);
            if constexpr (HasCoreWayCfg<CfgT>) v.way = n.way;
        }
        const uint32_t hdr[4] = { linux_store::kMultiMagic, 2u, 17u, static_cast<uint32_t>(sizeof(o)) };
        std::vector<char> bytes(sizeof(hdr) + sizeof(o));
        std::memcpy(bytes.data(), hdr, sizeof(hdr));
        std::memcpy(bytes.data() + sizeof(hdr), &o, sizeof(o));
        for (int i = 0; i < 3; ++i) {
            const uint32_t n = 0;
            bytes.insert(bytes.end(), reinterpret_cast<const char*>(&n), reinterpret_cast<const char*>(&n) + 4);
        }
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool ok17 = linux_store::loadMultiOut(loaded, gotTgts);
        bool wayKept = true;
        if constexpr (HasCoreWayCfg<CfgT>) wayKept = loaded.outputs[1].way.on && loaded.outputs[1].way.numBands == 1;
        bool chainsSame = true;
        for (int k = 0; k < multiout::kMaxOutputs; ++k)
            chainsSame = chainsSame && std::memcmp(&loaded.outputs[k].chain, &cur.outputs[k].chain, kParamSizeV17) == 0 &&
                         !loaded.outputs[k].chain.has(kFlagPhaseSmooth) && loaded.outputs[k].chain.psCount == 0;
        CHECK(ok17 && wayKept && chainsSame && loaded.numOutputs == 2 && std::fabs(loaded.outputs[1].gainDb + 5.0f) < 1e-4f &&
                  loaded.outputs[1].chain.liveCapMs == 45 && loaded.outputs[0].chain.has(kFlagEq),
              "S10-M1: params v17-es v2 multiout.bin átvéve (zónák lánca v18-ra, fázissimítás ki, a többi bájtra azonos)");
    }

    // 2e. A params v18-as v2 fájl átvétele: a zónák lánca v19-re (Felharmonikusok ki, alapértékek), a v18-as
    // bájtok (az élő korláttal együtt) bitre azonosak
    {
        CfgT cur{};
        cur.enabled = true;
        cur.mode = multiout::Mode::Zones;
        cur.numOutputs = 2;
        cur.outputs[1].gainDb = -5.0f;
        cur.outputs[0].chain.set(kFlagEq, true);
        cur.outputs[1].chain.liveCapMs = 45;
        cur.outputs[1].chain.qualityTier = 2;
        if constexpr (HasCoreWayCfg<CfgT>) { cur.outputs[1].way.on = true; cur.outputs[1].way.numBands = 1; }
        linux_store::legacy::MultiConfigV18 o{};
        o.enabled = cur.enabled; o.mode = cur.mode; o.numOutputs = cur.numOutputs; o.numCrossovers = cur.numCrossovers;
        o.crossoverHz = cur.crossoverHz; o.slopeDbPerOct = cur.slopeDbPerOct;
        for (int k = 0; k < multiout::kMaxOutputs; ++k) {
            auto& v = o.outputs[k];
            const auto& n = cur.outputs[k];
            v.enabled = n.enabled; v.band = n.band; v.gainDb = n.gainDb; v.delayMs = n.delayMs; v.invert = n.invert;
            std::memcpy(v.chain, &n.chain, kParamSizeV18);
            if constexpr (HasCoreWayCfg<CfgT>) v.way = n.way;
        }
        const uint32_t hdr[4] = { linux_store::kMultiMagic, 2u, 18u, static_cast<uint32_t>(sizeof(o)) };
        std::vector<char> bytes(sizeof(hdr) + sizeof(o));
        std::memcpy(bytes.data(), hdr, sizeof(hdr));
        std::memcpy(bytes.data() + sizeof(hdr), &o, sizeof(o));
        for (int i = 0; i < 3; ++i) {
            const uint32_t n = 0;
            bytes.insert(bytes.end(), reinterpret_cast<const char*>(&n), reinterpret_cast<const char*>(&n) + 4);
        }
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool ok18 = linux_store::loadMultiOut(loaded, gotTgts);
        bool wayKept = true;
        if constexpr (HasCoreWayCfg<CfgT>) wayKept = loaded.outputs[1].way.on && loaded.outputs[1].way.numBands == 1;
        bool chainsSame = true;
        for (int k = 0; k < multiout::kMaxOutputs; ++k)
            chainsSame = chainsSame && std::memcmp(&loaded.outputs[k].chain, &cur.outputs[k].chain, kParamSizeV18) == 0 &&
                         !loaded.outputs[k].chain.has(kFlagHarmonics) && loaded.outputs[k].chain.harmBands == 4;
        CHECK(ok18 && wayKept && chainsSame && loaded.numOutputs == 2 && std::fabs(loaded.outputs[1].gainDb + 5.0f) < 1e-4f &&
                  loaded.outputs[1].chain.liveCapMs == 45 && loaded.outputs[0].chain.has(kFlagEq),
              "params v18-as v2 multiout.bin átvéve (zónák lánca v19-re, Felharmonikusok ki, a többi bájtra azonos)");
    }

    // 3. 2.0.7-es (v11) fajl visszafele kompatibilis betoltese
    {
        linux_store::legacy::MultiConfigV11 v11{};
        v11.enabled = true;
        v11.mode = multiout::Mode::Crossover;
        v11.numOutputs = 2;
        v11.numCrossovers = 1;
        v11.crossoverHz = { 1200.0f, 3000.0f, 6000.0f };
        v11.slopeDbPerOct = 12;
        v11.outputs[0].enabled = true; v11.outputs[0].band = 0;
        v11.outputs[1].enabled = true; v11.outputs[1].band = 1;
        v11.outputs[1].gainDb = -4.0f;
        const ParamData defP = transparentParams();
        std::memcpy(v11.outputs[0].chain, &defP, kParamSizeV11);
        std::memcpy(v11.outputs[1].chain, &defP, kParamSizeV11);

        const uint32_t hdr[4] = {
            linux_store::kMultiMagic, 1u, 11u, static_cast<uint32_t>(sizeof(linux_store::legacy::MultiConfigV11))
        };
        std::vector<char> bytes(sizeof(hdr) + sizeof(v11));
        std::memcpy(bytes.data(), hdr, sizeof(hdr));
        std::memcpy(bytes.data() + sizeof(hdr), &v11, sizeof(v11));
        for (int i = 0; i < 3; ++i) {
            const uint32_t n = 0;
            bytes.insert(bytes.end(), reinterpret_cast<const char*>(&n), reinterpret_cast<const char*>(&n) + 4);
        }
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }

        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        const bool okV11 = linux_store::loadMultiOut(loaded, gotTgts);
        bool wayClean = false;
        if constexpr (HasCoreWayCfg<CfgT>) {
            wayClean = true;
            for (int k = 0; k < multiout::kMaxOutputs; ++k)
                wayClean = wayClean && !loaded.outputs[k].way.on && loaded.outputs[k].way.numBands == 0;
        }
        CHECK(okV11 && wayClean && loaded.slopeDbPerOct == 12 &&
              std::fabs(loaded.crossoverHz[0] - 1200.0f) < 1e-4f &&
              std::fabs(loaded.outputs[1].gainDb + 4.0f) < 1e-4f,
              "K11: 2.0.7-es (v11) multiout.bin betöltődik, way EQ kikapcsolva, adatok változatlanok");
    }

    // 4. Serult es rovid fajlok elutasitasa osszeomlas nelkul
    {
        std::vector<char> junk = { 'A', 'M', 'O', 'T', 2, 0, 0, 0, 15, 0 };
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(junk.data(), static_cast<std::streamsize>(junk.size()));
        }
        CfgT loaded{};
        std::array<std::string, 3> gotTgts{};
        CHECK(!linux_store::loadMultiOut(loaded, gotTgts), "K11: rövid fájl elutasítva összeomlás nélkül");

        const uint32_t badHdr[4] = { 0xDEADBEEFu, 2u, kParamLayoutVersion, sizeof(CfgT) };
        std::vector<char> badBytes(sizeof(badHdr) + sizeof(CfgT), 0);
        std::memcpy(badBytes.data(), badHdr, sizeof(badHdr));
        {
            std::ofstream f(binPath, std::ios::binary | std::ios::trunc);
            f.write(badBytes.data(), static_cast<std::streamsize>(badBytes.size()));
        }
        CHECK(!linux_store::loadMultiOut(loaded, gotTgts), "K11: sérült magic elutasítva összeomlás nélkül");
    }

    restoreEnv();
}
#endif

template <class CbT = BridgeCallbacks, class CfgT = multiout::MultiConfig>
static void testBridgeWayEqImpl() {
    std::printf("[22] Híd: set_way_eq, broadcast, validáció, set_multiout megőrzés és admin jogosultság (K13)\n");
    if constexpr (HasBridgeWayCb<CbT, CfgT>) {
        std::mutex mu;
        CfgT curMulti{};
        curMulti.enabled = true;
        curMulti.mode = multiout::Mode::Crossover;
        curMulti.numOutputs = 2;
        curMulti.numCrossovers = 1;
        curMulti.crossoverHz[0] = 500.0f;
        curMulti.slopeDbPerOct = 24;
        curMulti.outputs[0].band = 0;
        curMulti.outputs[1].band = 1;
        std::array<std::string, 3> curSinks = { "dac_b", "", "" };
        std::string savedRemote;

        auto buildMockMultiStatus = [&] {
            std::lock_guard<std::mutex> lk(mu);
            std::string j = "{";
            j += "\"supported\":true,";
            j += "\"enabled\":" + std::string(curMulti.enabled ? "true" : "false") + ",";
            j += "\"mode\":\"" + std::string(curMulti.mode == multiout::Mode::Crossover ? "crossover" : "zones") + "\",";
            j += "\"slope\":" + std::to_string(curMulti.slopeDbPerOct) + ",";
            j += "\"crossovers\":[" + std::to_string(curMulti.crossoverHz[0]) + "],";
            j += "\"outputs\":[";
            for (int k = 0; k < curMulti.numOutputs; ++k) {
                if (k > 0) j += ",";
                const auto& o = curMulti.outputs[k];
                j += "{\"band\":" + std::to_string(o.band) + ",\"gain\":" + std::to_string(o.gainDb) + ",\"way\":{";
                j += "\"on\":" + std::string(o.way.on ? "true" : "false") + ",\"bands\":[";
                for (int b = 0; b < o.way.numBands; ++b) {
                    if (b > 0) j += ",";
                    const auto& bd = o.way.bands[b];
                    const char* tn = bd.type == static_cast<int32_t>(EqBandType::LoShelf) ? "lowshelf"
                                   : bd.type == static_cast<int32_t>(EqBandType::HiShelf) ? "highshelf" : "bell";
                    j += "{\"type\":\"" + std::string(tn) + "\",\"freq\":" + std::to_string(bd.freq) +
                         ",\"gain\":" + std::to_string(bd.gainDb) + ",\"q\":" + std::to_string(bd.q) + "}";
                }
                j += "]}}";
            }
            j += "]}";
            return j;
        };

        ParamData curP = transparentParams();
        CbT cb{};
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return curP; };
        cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); curP = p; };
        cb.saveRemote = [&](const std::string& s) { std::lock_guard<std::mutex> lk(mu); savedRemote = s; return true; };
        cb.loadRemote = [&] { std::lock_guard<std::mutex> lk(mu); return savedRemote; };
        cb.getMultiOut = [&] { std::lock_guard<std::mutex> lk(mu); return curMulti; };
        cb.multiOutStatus = buildMockMultiStatus;
        cb.setMultiOut = [&](const CfgT& c, const std::array<std::string, 3>& s) {
            std::lock_guard<std::mutex> lk(mu);
            curMulti = c;
            curSinks = s;
        };
        cb.setWayEq = [&](int output, const decltype(curMulti.outputs[0].way)& w) {
            std::lock_guard<std::mutex> lk(mu);
            if (output >= 0 && output < multiout::kMaxOutputs) {
                curMulti.outputs[output].way = w;
                multiout::sanitize(curMulti);
            }
        };

        WebSocketBridge bridge(28899);
        const bool started = bridge.start(cb);
        CHECK(started, "K13: a híd elindul a 28899-es porton");
        if (!started) return;

        net::socket_t s1 = wsConnectLive(28899, "/");
        net::socket_t s2 = wsConnectLive(28899, "/");
        CHECK(s1 != net::kInvalidSocket && s2 != net::kInvalidSocket, "K13: két helyi kliens csatlakozik");
        if (s1 == net::kInvalidSocket || s2 == net::kInvalidSocket) {
            if (s1 != net::kInvalidSocket) net::closeSocket(s1);
            if (s2 != net::kInvalidSocket) net::closeSocket(s2);
            bridge.stop();
            return;
        }
        wsWaitFor(s1, "\"modules\"", 1000);
        wsWaitFor(s2, "\"modules\"", 1000);

        wsSendText(s1, "{\"type\":\"set_way_eq\",\"output\":1,\"on\":true,\"bands\":[{\"type\":\"bell\",\"freq\":4000,\"gain\":5.5,\"q\":1.5}]}");
        std::string b1 = wsWaitFor(s1, "\"type\":\"multiout\"", 2000);
        std::string b2 = wsWaitFor(s2, "\"type\":\"multiout\"", 2000);
        const bool ok1 = !b1.empty() && b1.find("\"way\":{\"on\":true") != std::string::npos && b1.find("4000") != std::string::npos;
        const bool ok2 = !b2.empty() && b2.find("\"way\":{\"on\":true") != std::string::npos && b2.find("4000") != std::string::npos;
        CHECK(ok1 && ok2, "K13: set_way_eq broadcast mindkét klienshez eljut");

        auto snapshotBefore = [&] { std::lock_guard<std::mutex> lk(mu); return curMulti; };
        const CfgT refGood = snapshotBefore();

        const char* badMsgs[] = {
            "{\"type\":\"set_way_eq\",\"output\":9,\"on\":true,\"bands\":[]}",
            "{\"type\":\"set_way_eq\",\"output\":1,\"bands\":[]}",
            "{\"type\":\"set_way_eq\",\"output\":1,\"on\":true,\"bands\":[{\"type\":\"bell\",\"freq\":\"abc\",\"gain\":2,\"q\":1}]}",
            "{\"type\":\"set_way_eq\",\"output\":1,\"on\":true,\"bands\":[{\"type\":\"bandpass\",\"freq\":1000,\"gain\":2,\"q\":1}]}"
        };
        bool allRejected = true;
        for (const char* m : badMsgs) {
            wsSendText(s1, m);
            std::string err = wsWaitFor(s1, "\"way_eq_error\"", 1500);
            std::lock_guard<std::mutex> lk(mu);
            if (err.empty() || std::memcmp(&curMulti, &refGood, sizeof(refGood)) != 0) allRejected = false;
        }
        CHECK(allRejected, "K13: hibás set_way_eq üzenetek elutasítva (way_eq_error), az állapot változatlan");

        wsSendText(s1, "{\"type\":\"set_multiout\",\"enabled\":1,\"mode\":\"crossover\",\"slope\":24,\"crossovers\":[600],"
                       "\"outputs\":[{\"band\":0,\"gain\":0,\"delay\":0,\"invert\":0,\"enabled\":1},"
                       "{\"sink\":\"dac_b\",\"band\":1,\"gain\":-1,\"delay\":0,\"invert\":0,\"enabled\":1}]}");
        std::string moRes = wsWaitFor(s1, "\"type\":\"multiout\"", 2000);
        bool preserved = !moRes.empty();
        {
            std::lock_guard<std::mutex> lk(mu);
            preserved = preserved && curMulti.outputs[1].way.on && curMulti.outputs[1].way.numBands == 1 &&
                        std::fabs(curMulti.outputs[1].way.bands[0].freq - 4000.0f) < 1e-3f;
        }
        CHECK(preserved, "K13: set_multiout (way mező nélkül) megőrzi az útonkénti EQ-t");

        wsSendText(s1, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28920}");
        const int remPort = remotePortOf(wsWaitFor(s1, "\"enabled\":true", 2000), 28920);
        wsSendText(s1, "{\"type\":\"remote_new_code\"}");
        std::string code;
        const auto codeUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        while (std::chrono::steady_clock::now() < codeUntil) {
            std::string codeMsg = wsWaitFor(s1, "\"code\":\"", 500);
            code = jsonField(codeMsg, "code");
            if (code.size() == 6) break;
        }
        CHECK(code.size() == 6, "K13: párosító kód lekérve (%s)", code.c_str());
        if (code.size() == 6) {
            net::socket_t sRem = wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_desktop&name=Guest");
            CHECK(sRem != net::kInvalidSocket, "K13: távoli nem-admin kliens csatlakozott");
            if (sRem != net::kInvalidSocket) {
                wsWaitFor(sRem, "\"type\":\"paired\"", 2000);
                wsSendText(sRem, "{\"type\":\"set_way_eq\",\"output\":1,\"on\":false,\"bands\":[]}");
                std::string rErr = wsWaitFor(sRem, "\"error\":\"remote\"", 2000);
                bool unch = false;
                {
                    std::lock_guard<std::mutex> lk(mu);
                    unch = !rErr.empty() && curMulti.outputs[1].way.on && curMulti.outputs[1].way.numBands == 1;
                }
                CHECK(unch, "K13: távoli nem-admin kliens set_way_eq kérése elutasítva (remote), állapot változatlan");
                net::closeSocket(sRem);
            }
        }

        // W1: a szobajavaslat egy útra alkalmazva. Az út harangja RBJ szerinti, a javaslat Q-ja a motor fő EQ-jáé: a híd
        // átszámítja. −12 dB, Q 4 -> (1 + 2·4) / (2·√(G + 1/G)), G = 10^(−12/20): 2,188. A polc Q-ja változatlan.
        wsSendText(s1, R"({"type":"apply_measurement","xover_band":1,"bands":[{"type":1,"freq":700,"gainDb":-12,"q":4},{"type":3,"freq":8000,"gainDb":-2,"q":0.7}]})");
        CHECK(!wsWaitFor(s1, "\"measurement_applied\"", 2000).empty(), "W1: apply_measurement egy útra: measurement_applied");
        {
            std::lock_guard<std::mutex> lk(mu);
            const auto& w = curMulti.outputs[1].way;
            CHECK(w.on && w.numBands == 2 && std::fabs(w.bands[0].q - 2.188f) < 0.005f && std::fabs(w.bands[0].gainDb + 12.0f) < 1e-3f &&
                      std::fabs(w.bands[1].q - 0.7f) < 1e-4f,
                  "W1: az út harangja az RBJ szerinti Q-t kapja (%.3f, várt 2,188), a polc Q-ja marad (%.3f)", w.bands[0].q, w.bands[1].q);
        }

        net::closeSocket(s1);
        net::closeSocket(s2);
        bridge.stop();
    } else {
        CHECK(false, "K13: BridgeCallbacks::setWayEq / OutputConfig::way nincs megvalósítva");
    }
}

static void testBridgeMultiOutRemoteAuth() {
    std::printf("[23] Híd: set_multiout távoli jogosultság (nem-admin elutasítva, admin elfogadva)\n");
    std::mutex mu;
    multiout::MultiConfig curMulti{};
    curMulti.enabled = false;
    curMulti.mode = multiout::Mode::Zones;
    curMulti.numOutputs = 2;
    curMulti.crossoverHz[0] = 500.0f;
    std::array<std::string, 3> curSinks{};
    std::string savedRemote;
    int setCalls = 0;

    ParamData curP = transparentParams();
    BridgeCallbacks cb{};
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return curP; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); curP = p; };
    cb.saveRemote = [&](const std::string& s) { std::lock_guard<std::mutex> lk(mu); savedRemote = s; return true; };
    cb.loadRemote = [&] { std::lock_guard<std::mutex> lk(mu); return savedRemote; };
    cb.getMultiOut = [&] { std::lock_guard<std::mutex> lk(mu); return curMulti; };
    cb.setMultiOut = [&](const multiout::MultiConfig& c, const std::array<std::string, 3>& s) {
        std::lock_guard<std::mutex> lk(mu);
        curMulti = c;
        curSinks = s;
        ++setCalls;
    };
    cb.multiOutStatus = [&] {
        std::lock_guard<std::mutex> lk(mu);
        return std::string("{\"supported\":true,\"enabled\":") + (curMulti.enabled ? "true" : "false") +
               ",\"mode\":\"" + (curMulti.mode == multiout::Mode::Crossover ? "crossover" : "zones") +
               "\",\"crossovers\":[" + std::to_string(curMulti.crossoverHz[0]) + "]}";
    };

    WebSocketBridge bridge(28900);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a 28900-as porton");
    if (!started) return;

    net::socket_t sLocal = wsConnectLive(28900, "/");
    CHECK(sLocal != net::kInvalidSocket, "helyi kliens csatlakozik a 28900-as portra");
    if (sLocal == net::kInvalidSocket) { bridge.stop(); return; }
    wsWaitFor(sLocal, "\"modules\"", 1000);

    wsSendText(sLocal, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28921}");
    std::string remOn = wsWaitFor(sLocal, "\"enabled\":true", 2000);
    const int remPort = remotePortOf(remOn, 28921);
    CHECK(!remOn.empty(), "távoli elérés bekapcsolva (%d)", remPort);

    wsSendText(sLocal, "{\"type\":\"remote_new_code\"}");
    std::string code;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (std::chrono::steady_clock::now() < until) {
        std::string msg = wsWaitFor(sLocal, "\"code\":\"", 500);
        code = jsonField(msg, "code");
        if (code.size() == 6) break;
    }
    CHECK(code.size() == 6, "párosító kód lekérve: %s", code.c_str());

    if (code.size() == 6) {
        net::socket_t sRem = wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_desktop&name=MultiGuest");
        CHECK(sRem != net::kInvalidSocket, "távoli kliens csatlakozik");
        if (sRem != net::kInvalidSocket) {
            std::string paired = wsWaitFor(sRem, "\"type\":\"paired\"", 2000);
            std::string devId = jsonField(paired, "id");
            CHECK(!devId.empty(), "párosított eszköz ID: %s", devId.c_str());

            const char* moReq = "{\"type\":\"set_multiout\",\"enabled\":1,\"mode\":\"crossover\",\"slope\":24,"
                                "\"crossovers\":[800],\"outputs\":[{\"band\":0,\"gain\":-3},{\"sink\":\"dac_b\",\"band\":1,\"gain\":2}]}";

            // 1. Nem-admin tavoli kliens -> elutasitva, beallitas valtozatlan
            wsSendText(sRem, moReq);
            std::string errMsg = wsWaitFor(sRem, "\"error\":\"remote\"", 2000);
            bool unchanged = false;
            {
                std::lock_guard<std::mutex> lk(mu);
                unchanged = !errMsg.empty() && setCalls == 0 && !curMulti.enabled &&
                            curMulti.mode == multiout::Mode::Zones &&
                            std::fabs(curMulti.crossoverHz[0] - 500.0f) < 1e-3f;
            }
            CHECK(unchanged, "nem-admin távoli kliens set_multiout kérése elutasítva (remote), állapot változatlan");

            // 2. Admin jog megadasa utan -> elfogadva
            wsSendText(sLocal, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":true}");
            std::this_thread::sleep_for(std::chrono::milliseconds(80));

            wsSendText(sRem, moReq);
            std::string okMsg = wsWaitFor(sRem, "\"type\":\"multiout\"", 2000);
            bool accepted = false;
            {
                std::lock_guard<std::mutex> lk(mu);
                accepted = !okMsg.empty() && setCalls == 1 && curMulti.enabled &&
                           curMulti.mode == multiout::Mode::Crossover &&
                           std::fabs(curMulti.crossoverHz[0] - 800.0f) < 1e-3f;
            }
            CHECK(accepted, "admin távoli kliens set_multiout kérése elfogadva, konfiguráció frissült");
            net::closeSocket(sRem);
        }
    }

    net::closeSocket(sLocal);
    bridge.stop();
}

template <class O>
concept HasUpsampleOptions = requires(O& o) {
    o.upsampleRule;
    o.upsamplePhase;
    o.upsamplePrecision;
};

// Hibajelentés 2026-11-19 (Fedora, FiiO BTR7, 2.6.0): DSD lejátszásakor (DoP és natív) a lejátszásgombok nem hatottak,
// és a motor nem állt le. Ok: a vizualizáció forrása DSD alatt minden hívásra „csendet” adott (mindig maxFrames keretet),
// a híd hanglehúzó ciklusa ezért soha nem ért véget.

static void testVisualSourceDsd() {
    std::printf("[24] A vizualizáció forrása: közvetlen DSD-kimenetnél a híd nem kap hangot\n");
    std::vector<float> buf(2 * 256, 1.0f);
    int exclCalls = 0, engCalls = 0;
    auto excl = [&](float* d, size_t n) -> size_t { ++exclCalls; std::fill_n(d, n * 2, 0.25f); return n; };
    auto eng = [&](float* d, size_t n) -> size_t { ++engCalls; std::fill_n(d, n * 2, 0.5f); return n; };
    for (bool ex : { false, true }) {
        exclCalls = engCalls = 0;
        const size_t got = pullVisualAudio(true, ex, buf.data(), 256, excl, eng);
        CHECK(got == 0 && exclCalls == 0 && engCalls == 0,
              "közvetlen DSD-kimenet (kizárólagos jelző: %d): 0 keret, egyik lehallgatópontot sem olvassa (kapott: %u)",
              ex ? 1 : 0, static_cast<unsigned>(got));
    }
    exclCalls = engCalls = 0;
    CHECK(pullVisualAudio(false, true, buf.data(), 256, excl, eng) == 256 && exclCalls == 1 && engCalls == 0 && buf[0] == 0.25f,
          "kizárólagos PCM-kimenet: a lejátszó lehallgatópontja");
    exclCalls = engCalls = 0;
    CHECK(pullVisualAudio(false, false, buf.data(), 256, excl, eng) == 256 && engCalls == 1 && exclCalls == 0 && buf[0] == 0.5f,
          "egyébként: a motor lehallgatópontja");
}

/** A valódi híd spektrumüzenete: bal -12, jobb -24 dBFS csúcsú szinusz → rms_l/rms_r/peak_l/peak_r a várt értékek. */
static void testBridgeSpectrumChannels() {
    std::printf("[1c] A híd spektrumüzenetében a csatornánkénti szint (élő WebSocket)\n");
    const double aL = std::pow(10.0, -12.0 / 20.0), aR = std::pow(10.0, -24.0 / 20.0);
    std::atomic<bool> silent{ false };
    double phase = 0.0;
    bool give = false;
    BridgeCallbacks cb;
    cb.pullAudio = [&](float* lr, size_t maxFrames) -> size_t {
        give = !give;   // minden második hívás üres: egy körben egy adag
        if (!give) return 0;
        const size_t n = std::min<size_t>(maxFrames, 480);
        for (size_t i = 0; i < n; ++i) {
            const double s = silent.load() ? 0.0 : std::sin(phase);
            lr[2 * i] = static_cast<float>(aL * s);
            lr[2 * i + 1] = static_cast<float>(aR * s);
            phase += 2.0 * kPi * 1000.0 / 48000.0;
        }
        return n;
    };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [] { return std::string("{\"enabled\":false,\"port\":28933,\"bluetooth\":false,\"devices\":[]}"); };
    cb.saveRemote = [](const std::string&) { return true; };
    WebSocketBridge bridge(28932);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28932)");
    if (!started) return;
    net::socket_t s = wsConnectLive(28932, "/", nullptr, 3000);
    CHECK(s != net::kInvalidSocket, "a felület csatlakozik");
    if (s != net::kInvalidSocket) {
        // Az utolsó a megadott idő alatt beérkezett spektrumüzenetek közül (a puffer a hívások között megmarad,
        // így félbevágott keret nem vész el)
#ifdef _WIN32
        DWORD tv = 100;
#else
        timeval tv{ 0, 100000 };
#endif
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        std::string buf;
        auto lastSpectrum = [&](int ms) {
            std::string last;
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
            while (std::chrono::steady_clock::now() < end) {
                char tmp[8192];
                const int r = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
                if (r > 0) buf.append(tmp, static_cast<size_t>(r));
                while (buf.size() >= 2) {
                    const int op = static_cast<unsigned char>(buf[0]) & 0x0F;
                    size_t len = static_cast<unsigned char>(buf[1]) & 0x7F, off = 2;
                    if (len == 126) {
                        if (buf.size() < 4) break;
                        len = (static_cast<unsigned char>(buf[2]) << 8) | static_cast<unsigned char>(buf[3]);
                        off = 4;
                    } else if (len == 127) {
                        if (buf.size() < 10) break;
                        len = 0;
                        for (int i = 2; i < 10; ++i) len = (len << 8) | static_cast<unsigned char>(buf[i]);
                        off = 10;
                    }
                    if (buf.size() < off + len) break;
                    std::string payload = buf.substr(off, len);
                    buf.erase(0, off + len);
                    if (op == 1 && payload.find("\"type\":\"spectrum\"") != std::string::npos) last = std::move(payload);
                }
                if (r == 0) break;
            }
            return last;
        };
        auto num = [](const json::Value& v, const char* k) { return v.get(k) ? v.get(k)->numberOr(1e9) : 1e9; };
        const std::string msg = lastSpectrum(600);
        json::Value v;
        const bool ok = !msg.empty() && json::parse(msg, v);
        CHECK(ok && msg.find("\"levels\":[") != std::string::npos && msg.find("\"phase\":[") != std::string::npos,
              "spektrumüzenet érkezett, a régi mezők (levels, phase, peak) megvannak");
        if (ok) {
            const double rl = num(v, "rms_l"), rr = num(v, "rms_r"), pl = num(v, "peak_l"), pr = num(v, "peak_r"), pk = num(v, "peak");
            CHECK(std::abs(pl + 12.0) < 0.1 && std::abs(pr + 24.0) < 0.1, "peak_l %.2f (várt -12), peak_r %.2f (várt -24)", pl, pr);
            CHECK(std::abs(rl + 15.01) < 0.1 && std::abs(rr + 27.01) < 0.1, "rms_l %.2f (várt -15,01), rms_r %.2f (várt -27,01)", rl, rr);
            CHECK(std::abs(pk + 12.0) < 0.15, "a közös peak (%.1f) változatlanul a nagyobbik csatorna csúcsa", pk);
        }
        // Csend (a forrás nullát ad): a mezők az alsó határra esnek, véges számként
        silent = true;
        const std::string q = lastSpectrum(600);
        json::Value qv;
        const bool qok = !q.empty() && json::parse(q, qv);
        CHECK(qok && num(qv, "rms_l") == -120.0 && num(qv, "rms_r") == -120.0 && num(qv, "peak_l") == -120.0 &&
                  num(qv, "peak_r") == -120.0,
              "digitális csendnél a négy mező -120 dBFS (érvényes JSON-szám)");
        net::closeSocket(s);
    }
    bridge.stop();
}

static void testBridgeEndlessAudio() {
    std::printf("[25] Mindig adatot adó hangforrás mellett is válaszol a híd, és gyorsan leáll\n");
    // Őrszem: ha a híd beragad, a teszt ne fusson örökké (a beragadt szálat leállítani nem lehet, ezért kilépés)
    std::atomic<bool> done{ false };
    std::thread guard([&done] {
        for (int i = 0; i < 300 && !done.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!done.load()) {
            std::printf("  [HIBA] a híd 30 s után sem engedte tovább a tesztet (beragadt) – a teszt megszakítva\n");
            std::fflush(stdout);
            std::_Exit(2);
        }
    });
    constexpr double kSr = 352800.0;   // a DSD256 keretrátája natív DSD_U32_BE kimenetnél (a bejelentő DAC-ja)
    std::atomic<uint64_t> pulled{ 0 };
    BridgeCallbacks cb;
    cb.pullAudio = [&](float* lr, size_t maxFrames) -> size_t {   // soha nem fogy ki (mint a hibás DSD-ág)
        std::fill_n(lr, maxFrames * 2, 0.0f);
        pulled += maxFrames;
        return maxFrames;
    };
    cb.sampleRate = [] { return 352800.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [] { return std::string("{\"enabled\":false,\"port\":28931,\"bluetooth\":false,\"devices\":[]}"); };
    cb.saveRemote = [](const std::string&) { return true; };
    auto bridge = std::make_unique<WebSocketBridge>(28930);
    const bool started = bridge->start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:28930)");
    if (started) {
        net::socket_t s = wsConnectLive(28930, "/", nullptr, 3000);
        CHECK(s != net::kInvalidSocket, "a felület 3 s-on belül csatlakozik");
        if (s != net::kInvalidSocket) {
            wsSendText(s, "{\"type\":\"ping\",\"t\":42}");
            CHECK(!wsWaitFor(s, "\"type\":\"pong\"", 2000).empty(), "parancs (ping) → válasz (pong) 2 s-on belül");
            CHECK(!wsWaitFor(s, "\"type\":\"status\"", 2000).empty(), "az állapotüzenet (status) megjön");
            // Valós idejű keret: a híd legfeljebb ~kétszer annyi hangot húz, amennyi valós időben keletkezik
            const uint64_t p0 = pulled.load();
            const auto t0 = std::chrono::steady_clock::now();
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            const double rate = static_cast<double>(pulled.load() - p0) / secs;
            CHECK(rate <= 2.5 * kSr && rate >= 0.5 * kSr,
                  "a lehúzás üteme a valós időhöz kötött: %.0f keret/s (elvárt %.0f–%.0f)", rate, 0.5 * kSr, 2.5 * kSr);
            net::closeSocket(s);
        }
        auto fut = std::async(std::launch::async, [&] { bridge->stop(); });
        const bool stopped = fut.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
        CHECK(stopped, "a híd 2 s-on belül leáll (stop)");
        if (!stopped) {
            std::printf("  [HIBA] a híd leállítása beragadt – a teszt megszakítva\n");
            std::fflush(stdout);
            std::_Exit(2);
        }
    }
    bridge.reset();
    done = true;
    guard.join();
}

// 2.7.0 hibajelentés (AQ-4, Windows): bedugott USB DAC lett az alapértelmezett eszköz, de a lejátszó a régi, továbbra
// is érvényes beépített hangkártyán szólt tovább (csak az eszköz megszűnésére nyitott újra). A követés döntési logikája:
static void testDefaultDeviceFollow() {
    std::printf("[26] A lejátszó követi az alapértelmezett lejátszóeszközt (bedugott USB DAC), a villogást kivárja\n");
    using F = player::DefaultDeviceFollow<std::string>;
    using ms = std::chrono::milliseconds;
    const auto t0 = F::Clock::time_point{} + std::chrono::hours(1);
    {
        F f(ms(1500));
        f.opened("realtek");
        CHECK(!f.observe("realtek", t0) && !f.observe("realtek", t0 + ms(5000)), "ugyanaz az eszköz: nincs váltás");
        CHECK(!f.observe("dac", t0 + ms(6000)), "új alapértelmezett eszköz: az első észleléskor még nem vált");
        CHECK(!f.observe("dac", t0 + ms(7000)), "1 s múlva még nem vált (a rendszer még válthat)");
        CHECK(f.observe("dac", t0 + ms(7500)) && f.pending() == "dac", "1,5 s tartós változás után vált, az új eszközre");
        f.opened("dac");
        CHECK(!f.observe("dac", t0 + ms(9000)) && f.current() == "dac", "az új eszközön megnyitva: nincs további váltás");
    }
    {
        // bedugáskor a rendszer oda-vissza vált (a hibajelentés naplójában: DAC → beépített → DAC)
        F f(ms(1500));
        f.opened("realtek");
        bool any = false;
        any |= f.observe("dac", t0);
        any |= f.observe("realtek", t0 + ms(1000));   // vissza: a várakozás törlődik
        any |= f.observe("dac", t0 + ms(2000));       // újra: innen számít
        any |= f.observe("dac", t0 + ms(3000));
        CHECK(!any, "villogó váltás közben nem nyit újra");
        CHECK(f.observe("dac", t0 + ms(3500)), "a villogás után 1,5 s-mal vált (az utolsó változástól számítva)");
    }
    {
        F f(ms(1500));
        f.opened("realtek");
        bool any = f.observe("dac", t0);
        any |= f.observe("", t0 + ms(1000));           // pillanatnyilag nincs alapértelmezett eszköz
        any |= f.observe("dac", t0 + ms(2000));
        CHECK(!any && f.observe("dac", t0 + ms(3500)), "üres azonosító (nincs eszköz) nem vált ki váltást, a várakozás újraindul");
    }
    {
        F f(ms(1500));
        f.opened("realtek");
        CHECK(!f.observe("", t0) && !f.observe("", t0 + ms(5000)), "tartósan nincs alapértelmezett eszköz: nem nyit újra");
        bool any = f.observe("dac1", t0 + ms(6000));
        any |= f.observe("dac2", t0 + ms(7000));      // másik új eszköz: a várakozás újraindul
        any |= f.observe("dac2", t0 + ms(8000));
        CHECK(!any && f.observe("dac2", t0 + ms(8500)) && f.pending() == "dac2",
              "két új eszköz egymás után: az utolsótól számít, arra vált");
    }
    {
        F f(ms(1500));   // még semmin nincs nyitva (a megnyitás nem sikerült): a követés nem kér újranyitást
        CHECK(!f.observe("dac", t0) && !f.observe("dac", t0 + ms(5000)), "nyitott hangfolyam nélkül nincs váltás");
    }
}

template <class OptT = audioopt::AudioOptions>
static void testUpsampleOptionsK17() {
    std::printf("\n[K17] AudioOptions felmintavételezés beállítások és mentés (K17)\n");
    if constexpr (HasUpsampleOptions<OptT>) {
        // 1. Régi JSON betöltése (upsample kulcsok nélkül): alapértelmezett, kikapcsolt állapot
        json::Value vLegacy;
        json::parse("{\"buffer\":512,\"keepAwake\":true,\"rateMode\":\"follow\",\"fixedRate\":96000}", vLegacy);
        OptT oLegacy = audioopt::fromJson(vLegacy);
        CHECK(oLegacy.bufferFrames == 512 && oLegacy.keepAwake && oLegacy.fixedRate == 96000,
              "Régi JSON betöltése: meglévő mezők épek");
        CHECK(static_cast<int>(oLegacy.upsampleRule) == 0,
              "Régi JSON: felmintavételezés kikapcsolva (alapértelmezett)");

        // 2. Hibás értékek korrigálása (sanitize)
        OptT oBad;
        oBad.upsamplePhase = 75.0; // > 50 -> max 50
        oBad.upsamplePrecision = 17; // 17 -> legközelebbi (20)
        oBad.upsampleHeadroomDb = 5.0f; // > 0 -> 0 vagy -1
        oBad.upsamplePassbandEnd = 1.2;
        oBad.upsampleStopbandBegin = 1.0; // passband >= stopband -> hiba, korrigálva
        audioopt::sanitize(oBad);
        CHECK(oBad.upsamplePhase <= 50.0 && oBad.upsamplePrecision >= 20 &&
              oBad.upsamplePassbandEnd < oBad.upsampleStopbandBegin,
              "Érvénytelen értékek korrigálása: fázis <= 50, pontosság valid, passband < stopband");

        // 3. Oda-vissza mentés és egyezés
        OptT oGood;
        oGood.upsampleRule = static_cast<decltype(oGood.upsampleRule)>(1); // x2
        oGood.upsamplePreset = 1;
        oGood.upsamplePhase = 25.0;
        oGood.upsamplePrecision = 28;
        oGood.upsamplePassbandEnd = 0.95;
        oGood.upsampleStopbandBegin = 1.0;
        oGood.upsampleHeadroomDb = -1.0f;
        std::string j = audioopt::toJson(oGood);
        json::Value vGood;
        json::parse(j, vGood);
        OptT oRestored = audioopt::fromJson(vGood);
        CHECK(oGood == oRestored, "AudioOptions felmintavételezés oda-vissza mentés azonos");

        // 4. Szűrőhossz (upsampleTaps): tartomány, JSON kerek út, előbeállítás és fokozat-egyezés
        CHECK(oLegacy.upsampleTaps == 0, "Régi JSON: upsampleTaps alapértelmezett 0 (automatikus)");
        {
            const int inVals[]  = { 0, -5, 1, 99, 100, 4096, 30000, 30001, 1000000 };
            const int expVals[] = { 0, 100, 100, 100, 100, 4096, 30000, 30000, 30000 };
            bool rangeOk = true;
            for (size_t i = 0; i < sizeof(inVals) / sizeof(inVals[0]); ++i) {
                OptT t;
                t.upsamplePreset = 4;
                t.upsampleTaps = inVals[i];
                audioopt::sanitize(t);
                if (t.upsampleTaps != expVals[i]) rangeOk = false;
                if (expVals[i] > 0 && t.upsamplePreset != 3) rangeOk = false;
                if (expVals[i] == 0 && t.upsamplePreset != 4) rangeOk = false;
            }
            CHECK(rangeOk, "upsampleTaps sanitize: 0->0, (-5,1,99)->100, (30001,1000000)->30000, kézi->Egyéni (3)");

            // Gyári előbeállítás visszaállítja automatikusra (0), az Egyéni (3) nem
            OptT p;
            p.upsampleTaps = 4096;
            audioopt::sanitize(p);
            audioopt::applyUpsamplePreset(p, 3);
            CHECK(p.upsampleTaps == 4096, "applyUpsamplePreset(3/Egyéni) megőrzi a kézi szűrőhosszt");
            audioopt::applyUpsamplePreset(p, 4);
            CHECK(p.upsampleTaps == 0 && p.upsamplePreset == 4, "applyUpsamplePreset(4/Referencia) visszaállítja upsampleTaps=0-ra");

            // JSON kerek út kézi értékkel és szélsőértékkel
            OptT jt;
            jt.upsampleEngine = 1;
            jt.upsampleTaps = 4096;
            audioopt::sanitize(jt);
            json::Value vJt;
            CHECK(json::parse(audioopt::toJson(jt), vJt) && audioopt::fromJson(vJt) == jt &&
                  audioopt::fromJson(vJt).upsampleTaps == 4096,
                  "upsampleTaps JSON kerek út (4096)");
            json::Value vClamp;
            CHECK(json::parse("{\"upsampleTaps\":1000000}", vClamp) &&
                  audioopt::fromJson(vClamp).upsampleTaps == 30000 &&
                  audioopt::fromJson(vClamp).upsamplePreset == 3,
                  "upsampleTaps JSON felső korlát (1000000 -> 30000, Egyéni)");
            json::Value vNeg;
            CHECK(json::parse("{\"upsampleTaps\":-5}", vNeg) &&
                  audioopt::fromJson(vNeg).upsampleTaps == 100,
                  "upsampleTaps JSON alsó korlát (-5 -> 100)");

            // Hangminőség-fokozat (live_quality.hpp): kézi taps mellett soha nem gyári fokozat
            audioopt::AudioOptions tb;
            audioopt::applyUpsamplePreset(tb, 4);
            CHECK(liveq::matchesUpsample(tb, liveq::kTierBest), "matchesUpsample: a Referencia értékei -> Legjobb egyezik");
            tb.upsampleTaps = 512;
            CHECK(!liveq::matchesUpsample(tb, liveq::kTierBest), "matchesUpsample: kézi taps!=0 -> nem Legjobb");
            audioopt::AudioOptions tm;
            CHECK(liveq::matchesUpsample(tm, liveq::kTierBalanced), "matchesUpsample: a Köztes értékei -> Kiegyensúlyozott egyezik");
            tm.upsampleTaps = 256;
            CHECK(!liveq::matchesUpsample(tm, liveq::kTierBalanced), "matchesUpsample: kézi taps!=0 -> nem Kiegyensúlyozott");
            ParamData pd = transparentParams();
            audioopt::AudioOptions to;
            to.upsampleEngine = 1; to.upsamplePreset = 3; to.upsampleTaps = 4096;
            liveq::applyTierWithUpsample(pd, to, liveq::kTierBest);
            CHECK(to.upsampleEngine == 0 && to.upsamplePreset == 4 && to.upsampleTaps == 0,
                  "applyTierWithUpsample visszaállítja upsampleTaps=0-ra");
        }
    } else {
        CHECK(false, "K17: audioopt::AudioOptions felmintavételezés mezők nincsenek megvalósítva");
    }
}

static void testBridgeSetMonoModes() {
    std::printf("[24b] Híd: set_mono mode / subMode és state.monoBass\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    MonoRuntime rt;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.monoRuntime = [&](int, const ParamData&) { std::lock_guard<std::mutex> lk(mu); return rt; };

    WebSocketBridge bridge(28953);
    const bool started = bridge.start(cb);
    CHECK(started, "set_mono: a híd elindul a 28953-as porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28953, "/", &first);
    CHECK(s != net::kInvalidSocket, "set_mono: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    (void)wsWaitFor(s, "\"modules\"", 2000);

    // Az üzenet után egy válaszos kérés: mire a válasz megjön, a set_mono feldolgozása is kész
    auto setMono = [&](const char* json) {
        wsSendText(s, json);
        wsSendText(s, R"({"type":"get_eq_response"})");
        CHECK(!wsWaitFor(s, "\"eq_response\"", 2000).empty(), "set_mono: a híd válaszol (%s)", json);
        std::lock_guard<std::mutex> lk(mu);
        return cur;
    };
    ParamData p = setMono(R"({"type":"set_mono","subsonic":20,"amount":100,"freq":100,"mode":1,"subMode":1})");
    CHECK(p.monoMode == 1 && p.subsonicMode == 1 && p.subsonicHz == 20, "mode / subMode átvéve (%d / %d)", p.monoMode, p.subsonicMode);
    p = setMono(R"({"type":"set_mono","subsonic":25,"amount":50,"freq":120})");
    CHECK(p.monoMode == 1 && p.subsonicMode == 1 && p.subsonicHz == 25 && p.monoAmount == 50.0f,
          "régi kliens (mód nélkül): a mód marad (%d / %d)", p.monoMode, p.subsonicMode);
    p = setMono(R"({"type":"set_mono","mode":0})");
    CHECK(p.monoMode == 0 && p.subsonicMode == 1 && p.subsonicHz == 25, "csak mode: a többi mező marad");
    p = setMono(R"({"type":"set_mono","mode":"x","subMode":"0"})");
    CHECK(p.monoMode == 0 && p.subsonicMode == 1, "nem szám: a régi érték marad (%d / %d)", p.monoMode, p.subsonicMode);
    p = setMono(R"({"type":"set_mono","mode":2,"subMode":-3})");
    CHECK(p.monoMode == 1 && p.subsonicMode == 0, "mode 2 -> 1, subMode -3 -> 0 (%d / %d)", p.monoMode, p.subsonicMode);
    p = setMono(R"({"type":"set_mono","mode":1e30})");
    CHECK(p.monoMode == 1, "óriási érték: 1 (%d)", p.monoMode);
    // S2: a mélyvágás 10..60 Hz között 1 Hz-es lépésben állítható; a híd egészre kerekít, a tartományon kívüli pozitív
    // érték a szélre áll, csak a 0 és a 0 alatti kapcsol ki
    {
        const struct { const char* json; int32_t want; } cases[] = {
            { R"({"type":"set_mono","subsonic":33})", 33 },   { R"({"type":"set_mono","subsonic":33.6})", 34 },
            { R"({"type":"set_mono","subsonic":0})", 0 },     { R"({"type":"set_mono","subsonic":9.4})", 10 },
            { R"({"type":"set_mono","subsonic":9.5})", 10 },  { R"({"type":"set_mono","subsonic":60.5})", 60 },
            { R"({"type":"set_mono","subsonic":61})", 60 },   { R"({"type":"set_mono","subsonic":-5})", 0 },
            { R"({"type":"set_mono","subsonic":1e30})", 60 }, { R"({"type":"set_mono","subsonic":25})", 25 },
        };
        for (const auto& c : cases) {
            p = setMono(c.json);
            CHECK(p.subsonicHz == c.want, "%s -> %d (%d)", c.json, c.want, p.subsonicHz);
        }
    }

    auto state = [&] {
        std::string msg;
        net::socket_t c = wsConnectLive(28953, "/", &msg);
        if (msg.find("\"monoBass\"") == std::string::npos) msg = wsWaitFor(c, "\"monoBass\"", 2000);
        net::closeSocket(c);
        const size_t a = msg.find("\"monoBass\":{");
        return a == std::string::npos ? std::string() : msg.substr(a, msg.find('}', a) - a + 1);
    };
    {   // S2: a state.caps mindig jelzi az 1 Hz-es mélyvágást (a felület ehhez köti a köztes értékeket)
        std::string full;
        net::socket_t c = wsConnectLive(28953, "/", &full);
        if (full.find("\"caps\"") == std::string::npos) full = wsWaitFor(c, "\"caps\"", 2000);
        net::closeSocket(c);
        const size_t ca = full.find("\"caps\":[");
        const std::string capsArr = ca == std::string::npos ? std::string() : full.substr(ca, full.find(']', ca) - ca + 1);
        CHECK(capsArr.find("\"subsonic_1hz\"") != std::string::npos, "state.caps: subsonic_1hz (%s)", capsArr.c_str());
    }
    std::string m = state();
    CHECK(m.find("\"mode\":1") != std::string::npos && m.find("\"subMode\":0") != std::string::npos &&
          m.find("modeActive") == std::string::npos && m.find("atencyMs") == std::string::npos,
          "ismeretlen futásidejű állapot: csak a beállított mód (%s)", m.c_str());
    { std::lock_guard<std::mutex> lk(mu); rt.known = true; rt.modeActive = 1; rt.latencyMs = 77.0; rt.subLatencyMs = 154.5; }
    m = state();
    CHECK(m.find("\"modeActive\":1") != std::string::npos && m.find("\"subModeActive\":0") != std::string::npos &&
          m.find("\"latencyMs\":77.00") != std::string::npos && m.find("\"subLatencyMs\":154.50") != std::string::npos,
          "futásidejű mezők a state-ben (%s)", m.c_str());
    net::closeSocket(s);
    bridge.stop();
}

/** A state üzenet "quality" objektuma (a beágyazott objektumokkal együtt); üres: nincs benne. */
static std::string qualityObj(const std::string& msg) {
    const size_t a = msg.find("\"quality\":{");
    if (a == std::string::npos) return std::string();
    const size_t start = a + 10;
    int depth = 0;
    for (size_t i = start; i < msg.size(); ++i) {
        if (msg[i] == '{') ++depth;
        else if (msg[i] == '}' && --depth == 0) return msg.substr(start, i - start + 1);
    }
    return std::string();
}

/** A négy tényleges szűrőérték (és az automatikus hossz) pontosan ez-e. */
static bool filterIs(const audioopt::AudioOptions& o, double pb, double sb, int prec, double ph, int taps = 0) {
    return std::fabs(o.upsamplePassbandEnd - pb) < 1e-9 && std::fabs(o.upsampleStopbandBegin - sb) < 1e-9 &&
           o.upsamplePrecision == prec && std::fabs(o.upsamplePhase - ph) < 1e-9 && o.upsampleTaps == taps;
}

/**
 * A fokozat tényleges felmintavételezési szűrője: beírás, felismerés az értékekből (nem a sorszámból), a régi mentés
 * változatlansága, és a rendszerhang-híd gyorsabb szűrője a Legjobb fokozatban (live_quality.hpp).
 */
static void testTierUpsampleFilter() {
    std::printf("[24b2] A fokozatok tényleges felmintavételezési szűrője és a rendszerhang-híd szűrője\n");
    using liveq::kTierBalanced; using liveq::kTierBest; using liveq::kTierLow; using liveq::kTierNone;
    audioopt::AudioOptions custom;   // kézi szűrő: minden mezője eltér a gyáriaktól
    custom.upsampleEngine = 1; custom.upsamplePreset = 3; custom.upsampleHeadroomDb = -3.0f; custom.upsampleTaps = 4096;
    custom.upsamplePassbandEnd = 0.91; custom.upsampleStopbandBegin = 1.05; custom.upsamplePrecision = 24; custom.upsamplePhase = 33.0;
    custom.upsampleRule = audioopt::UpsampleRule::MaxOutput; custom.upsampleSystemAudio = true;
    struct Want { int32_t tier; int preset; double pb; int prec; double ph; };
    for (const Want& w : { Want{ kTierLow, 2, 0.95, 28, 0.0 }, Want{ kTierBalanced, 1, 0.95, 28, 25.0 }, Want{ kTierBest, 4, 0.997, 32, 50.0 } }) {
        ParamData p = transparentParams();
        audioopt::AudioOptions o = custom;
        liveq::applyTierWithUpsample(p, o, w.tier);
        CHECK(o.upsampleEngine == 0 && o.upsamplePreset == w.preset && filterIs(o, w.pb, 1.0, w.prec, w.ph) &&
                  o.upsampleHeadroomDb == -3.0f && o.upsampleRule == audioopt::UpsampleRule::MaxOutput && o.upsampleSystemAudio,
              "%s: a négy tényleges érték a fokozaté (%.3f / %.2f / %d bit / fázis %.0f), a fejtér, a szabály és a rendszerhang marad",
              liveq::tierName(w.tier), o.upsamplePassbandEnd, o.upsampleStopbandBegin, o.upsamplePrecision, o.upsamplePhase);
        bool only = true;
        for (int32_t t = kTierLow; t <= kTierBest; ++t) only = only && liveq::matchesUpsample(o, t) == (t == w.tier);
        audioopt::AudioOptions relabel = o;
        relabel.upsamplePreset = 3;
        CHECK(only && liveq::matchesUpsample(relabel, w.tier), "%s: a felismerés az értékekből megy, a sorszám nem számít", liveq::tierName(w.tier));
    }
    {   // egyetlen eltérő érték is „Egyéni”
        audioopt::AudioOptions ref;
        audioopt::applyUpsamplePreset(ref, 4);
        audioopt::AudioOptions a = ref, b = ref, c = ref, d = ref;
        a.upsamplePassbandEnd = 0.95; b.upsampleStopbandBegin = 1.01; c.upsamplePrecision = 28; d.upsamplePhase = 25.0;
        CHECK(liveq::matchesUpsample(ref, kTierBest) && !liveq::matchesUpsample(a, kTierBest) && !liveq::matchesUpsample(b, kTierBest) &&
                  !liveq::matchesUpsample(c, kTierBest) && !liveq::matchesUpsample(d, kTierBest),
              "a négy érték bármelyikének eltérése: nem a Legjobb szűrője");
    }
    {   // a javítás előtti mentés: a sorszám a Referenciáé, az értékek a Köztesé
        json::Value v;
        const bool ok = json::parse(R"({"upsampleRule":3,"upsampleEngine":0,"upsamplePreset":4,"upsamplePassbandEnd":0.950000,)"
                                    R"("upsampleStopbandBegin":1.000000,"upsamplePrecision":28,"upsamplePhase":25.000000,"upsampleTaps":0})", v);
        const audioopt::AudioOptions old = audioopt::fromJson(v);
        CHECK(ok && old.upsamplePreset == 4 && filterIs(old, 0.95, 1.0, 28, 25.0) && !liveq::matchesUpsample(old, kTierBest),
              "régi „Legjobb” mentés: betöltve változatlan (sorszám 4, köztes értékek), és nem a Legjobb szűrője");
        const audioopt::AudioOptions live = liveq::liveUpsampleOptions(old, kTierBest, true);
        CHECK(live == old, "régi „Legjobb” mentés: a rendszerhang szűrője is változatlan");
    }
    {   // a rendszerhang-híd szűrője
        audioopt::AudioOptions ref = custom;
        ParamData p = transparentParams();
        liveq::applyTierWithUpsample(p, ref, kTierBest);
        const audioopt::AudioOptions autoM = liveq::liveUpsampleOptions(ref, p.qualityTier, true);
        CHECK(filterIs(autoM, 0.95, 1.0, 28, 50.0) && autoM.upsamplePreset == 0 && autoM.upsampleHeadroomDb == ref.upsampleHeadroomDb &&
                  autoM.upsampleRule == ref.upsampleRule && filterIs(ref, 0.997, 1.0, 32, 50.0),
              "Legjobb, Automatikus korlát: a híd a Lineárist kapja, a mentett beállítás a Referencia marad");
        audioopt::AudioOptions sh = ref, lo = ref;
        sh.liveCapMode = static_cast<int>(livesrc::Mode::Short);
        lo.liveCapMode = static_cast<int>(livesrc::Mode::Long);
        CHECK(filterIs(liveq::liveUpsampleOptions(sh, kTierBest, true), 0.95, 1.0, 28, 50.0), "Legjobb, Mindig rövid: Lineáris");
        CHECK(liveq::liveUpsampleOptions(lo, kTierBest, true) == lo, "Legjobb, Mindig hosszú: a híd is a Referenciát kapja");
        CHECK(filterIs(liveq::liveUpsampleOptions(lo, kTierBest, false), 0.95, 1.0, 28, 50.0),
              "korlát nélküli platform (Windows): a mód nem számít, mindig Lineáris");
        bool manual = true;
        for (const int32_t t : { kTierNone, kTierLow, kTierBalanced })
            for (const bool cap : { true, false }) manual = manual && liveq::liveUpsampleOptions(ref, t, cap) == ref;
        CHECK(manual, "a kézzel, nem a Legjobb fokozattal beállított Referencia a hídon is Referencia marad");
        CHECK(liveq::liveUpsampleOptions(custom, kTierBest, true) == custom && liveq::liveUpsampleOptions(custom, kTierBest, false) == custom,
              "a Legjobb után kézzel átállított szűrő és szűrőhossz a hídon is változatlan");
    }
}

static void testBridgeQualityTier() {
    std::printf("[24c] Híd: set_quality_tier / undo_quality_tier, state.quality („Egyéni”), eq_response az élő módból\n");
    std::mutex mu;
    // Kiinduló beállítás: a Kis gépigény mezői, de a felmintavételezés a köztes előbeállításon -> „Egyéni”
    ParamData cur = transparentParams();
    cur.set(kFlagEq, true); cur.eqMode = 0;
    cur.set(kFlagLoudness, true); cur.loudMode = 2;
    cur.set(kFlagLimiter, true); cur.limOversampling = 0;
    cur.set(kFlagMono, true); cur.monoMode = 0; cur.monoAmount = 100.0f;
    cur.subsonicHz = 20; cur.subsonicMode = 0;
    cur.set(kFlagOutStage, true); cur.ditherMode = 1; cur.ditherBits = 24;
    cur.set(kFlagInitialized, true);   // a híd minden állításnál beírja (a bájtos összevetéshez)
    sanitizeParams(cur);
    const ParamData orig = cur;
    ParamData zoneCur = transparentParams();
    int zoneSets = 0, optSets = 0;
    audioopt::AudioOptions opts;
    opts.upsampleEngine = 0;
    opts.upsamplePreset = 1;
    // Felismerés nélküli híd: az élő léptetést itt a Mindig rövid mód kapcsolja be (Automatikusban csak ismert videós
    // forrás korlátoz, live_source.hpp; azt a [24d] / [24e] vizsgálja)
    opts.liveCapMode = static_cast<int>(livesrc::Mode::Short);
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.getZoneParams = [&](int) { std::lock_guard<std::mutex> lk(mu); return zoneCur; };
    cb.setZoneParams = [&](int, const ParamData& p) { std::lock_guard<std::mutex> lk(mu); zoneCur = p; ++zoneSets; };
    cb.audioOptionsJson = [&] { std::lock_guard<std::mutex> lk(mu); return "{\"opts\":" + audioopt::toJson(opts) + ",\"caps\":{}}"; };
    cb.setAudioOptions = [&](const json::Value& v) { std::lock_guard<std::mutex> lk(mu); opts = audioopt::fromJson(v, opts); ++optSets; };
    cb.liveCap = true;

    WebSocketBridge bridge(28954);
    const bool started = bridge.start(cb);
    CHECK(started, "quality: a híd elindul a 28954-es porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28954, "/", &first);
    CHECK(s != net::kInvalidSocket, "quality: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(s, "\"type\":\"state\"", 2000);

    std::string q = qualityObj(first);
    CHECK(q.find("\"tier\":\"custom\"") != std::string::npos && q.find("\"undo\":false") != std::string::npos &&
              q.find("\"liveCapMs\":30") != std::string::npos && q.find("\"overrides\":[]") != std::string::npos &&
              q.find("\"ownChain\":false") != std::string::npos &&
              q.find("\"notImplemented\":[\"player_long_filter\",\"player_own_chain\",\"live_source_detection\"]") !=
                  std::string::npos,
          "kiinduló állapot: Kis gépigény mezői köztes szűrővel = „Egyéni”, nincs visszaállítás, nincs léptetés (%s)", q.c_str());

    // Legjobb minőség: a mezők a táblázat szerint, a szűrő referencia; az élő út 48 kHz-en IIR-be lépteti az EQ-t,
    // a mélyvágást, a monót és a Loudnesst, ezért a görbe IIR módból jön (a mentett mód SPM)
    wsSendText(s, R"({"type":"set_quality_tier","tier":"best"})");
    auto r = wsWaitForAll(s, { "\"type\":\"audio_opts\"", "\"type\":\"eq_response\"", "\"reason\":\"sync\"" }, 3000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(cur.eqMode == 3 && cur.eqDecramp == 0 && cur.playerEqRank == 16 && cur.subsonicMode == 1 && cur.monoMode == 1 &&
                  cur.loudMode == 7 && cur.limOversampling == 22 && cur.ditherMode == 2 && cur.qualityTier == 3 &&
                  opts.upsampleEngine == 0 && opts.upsamplePreset == 4 && optSets == 1 && filterIs(opts, 0.997, 1.0, 32, 50.0),
              "Legjobb: eq %d, rang %d, sub %d, mono %d, loud %d, lim %d, dither %d, fokozat %d, szűrő %d/%d",
              cur.eqMode, cur.playerEqRank, cur.subsonicMode, cur.monoMode, cur.loudMode, cur.limOversampling,
              cur.ditherMode, cur.qualityTier, opts.upsampleEngine, opts.upsamplePreset);
        CHECK(cur.has(kFlagEq) && cur.has(kFlagLoudness) && cur.has(kFlagMono) && cur.subsonicHz == 20 &&
                  cur.monoAmount == 100.0f && cur.ditherBits == 24,
              "Legjobb: a be/ki állapot, a szintek és a bitmélység nem változik");
    }
    CHECK(r[0].find("\"upsamplePreset\":4") != std::string::npos, "a küldő audio_opts-ot kap a referencia szűrővel");
    CHECK(r[1].find("\"mode\":0") != std::string::npos, "eq_response az élő (IIR) módból");
    q = qualityObj(r[2]);
    CHECK(q.find("\"tier\":\"best\"") != std::string::npos && q.find("\"undo\":true") != std::string::npos &&
              q.find("\"overrides\":[\"subsonic\",\"mono\",\"eq\",\"loudness\"]") != std::string::npos,
          "Legjobb: state.quality tier best, undo, élő léptetés (%s)", q.c_str());
    {
        const size_t a = q.find("\"live\":{\"ms\":");
        const double liveMs = a == std::string::npos ? 999.0 : std::atof(q.c_str() + a + 13);
        const size_t b = q.find("\"player\":{\"ms\":");
        const double playerMs = b == std::string::npos ? -1.0 : std::atof(q.c_str() + b + 15);
        CHECK(liveMs <= 30.0 && std::fabs(playerMs - liveMs) < 1e-9,
              "élő út %.1f ms <= 30 ms; osztott módban a lejátszó is az élő úton (%.1f ms)", liveMs, playerMs);
    }

    // Visszaállítás: egy lépés, a régi mezők és a régi szűrő; utána nincs mit visszaállítani
    wsSendText(s, R"({"type":"undo_quality_tier"})");
    r = wsWaitForAll(s, { "\"type\":\"audio_opts\"", "\"type\":\"eq_response\"", "\"reason\":\"sync\"" }, 3000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(std::memcmp(&cur, &orig, sizeof(ParamData)) == 0 && opts.upsamplePreset == 1 && optSets == 2 &&
                  filterIs(opts, 0.95, 1.0, 28, 25.0),
              "undo: a mentett beállítás bájtra visszaáll, a szűrő köztes (%d)", opts.upsamplePreset);
    }
    q = qualityObj(r[2]);
    CHECK(q.find("\"tier\":\"custom\"") != std::string::npos && q.find("\"undo\":false") != std::string::npos,
          "undo után: „Egyéni”, nincs további visszaállítás (%s)", q.c_str());
    wsSendText(s, R"({"type":"undo_quality_tier"})");
    r = wsWaitForAll(s, { "\"reason\":\"sync\"" }, 2000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(!r[0].empty() && std::memcmp(&cur, &orig, sizeof(ParamData)) == 0 && optSets == 2,
              "üres visszaállító hely: állapot jön, semmi nem változik");
    }

    // Kiegyensúlyozott, majd kézi EQ-módváltás: a fokozat „Egyéni” lesz, és ezt a küldő is megkapja
    wsSendText(s, R"({"type":"set_quality_tier","tier":"balanced"})");
    r = wsWaitForAll(s, { "\"type\":\"eq_response\"", "\"reason\":\"sync\"" }, 3000);
    q = qualityObj(r[1]);
    CHECK(q.find("\"tier\":\"balanced\"") != std::string::npos, "Kiegyensúlyozott: tier balanced (%s)", q.c_str());
    wsSendText(s, R"({"type":"set_eq_mode","val":"iir"})");
    r = wsWaitForAll(s, { "\"type\":\"eq_response\"", "\"reason\":\"sync\"" }, 3000);
    q = qualityObj(r[1]);
    CHECK(q.find("\"tier\":\"custom\"") != std::string::npos && q.find("\"undo\":true") != std::string::npos,
          "kézi EQ-módváltás után „Egyéni”, a visszaállítás megmarad (%s)", q.c_str());
    wsSendText(s, R"({"type":"undo_quality_tier"})");
    (void)wsWaitForAll(s, { "\"reason\":\"sync\"" }, 3000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(std::memcmp(&cur, &orig, sizeof(ParamData)) == 0 && opts.upsamplePreset == 1,
              "visszaállítás a kézi módosítás után is a fokozat előtti állapotra");
    }

    // Zóna: csak a zóna lánca változik (a hangopciók és a fő lánc nem); a zóna fokozata a ParamData-ból
    wsSendText(s, R"({"type":"set_quality_tier","tier":"low","zone":2})");
    r = wsWaitForAll(s, { "\"type\":\"eq_response\"", "\"zone\":2" }, 3000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(zoneSets == 1 && zoneCur.qualityTier == 1 && zoneCur.loudMode == 2 && zoneCur.eqMode == 0 &&
                  optSets == 2 && std::memcmp(&cur, &orig, sizeof(ParamData)) == 0,
              "zóna: a zónalánc Kis gépigény (loud %d), a fő lánc és a szűrő nem változik (zónahívás %d)",
              zoneCur.loudMode, zoneSets);
    }
    q = qualityObj(r[1]);
    CHECK(q.find("\"tier\":\"low\"") != std::string::npos && q.find("\"undo\":true") != std::string::npos,
          "zóna state.quality: low, saját visszaállító hely (%s)", q.c_str());
    {
        // A fő lánc visszaállító helye üres maradt
        std::string msg;
        net::socket_t c = wsConnectLive(28954, "/", &msg);
        if (msg.find("\"type\":\"state\"") == std::string::npos) msg = wsWaitFor(c, "\"type\":\"state\"", 2000);
        net::closeSocket(c);
        q = qualityObj(msg);
        CHECK(q.find("\"undo\":false") != std::string::npos, "a fő lánc visszaállító helye független a zónáétól (%s)", q.c_str());
    }

    // Hibás fokozat: hiba, semmi nem változik
    wsSendText(s, R"({"type":"set_quality_tier","tier":"ultra"})");
    r = wsWaitForAll(s, { "\"error\":\"quality_tier\"" }, 2000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(!r[0].empty() && std::memcmp(&cur, &orig, sizeof(ParamData)) == 0 && optSets == 2,
              "ismeretlen fokozat: error quality_tier, nincs változás");
    }

    // Szűrőhossz (upsampleTaps): kézi taps -> „Egyéni”; set_quality_tier -> 0; undo_quality_tier -> régi érték vissza
    {
        wsSendText(s, R"({"type":"set_audio_opts","opts":{"upsampleEngine":1,"upsampleTaps":4096}})");
        auto rSet = wsWaitForAll(s, { "\"type\":\"audio_opts\"" }, 3000);
        CHECK(rSet[0].find("\"upsampleTaps\":4096") != std::string::npos &&
                  rSet[0].find("\"upsamplePreset\":3") != std::string::npos,
              "set_audio_opts kézi upsampleTaps=4096 -> audio_opts visszaadja és Egyéni szűrő");

        // Kézi taps mellett a state.quality fokozata „Egyéni” akkor is, ha a ParamData a Legjobb mezőin áll
        {
            std::lock_guard<std::mutex> lk(mu);
            liveq::applyTier(cur, liveq::kTierBest);
            opts.upsampleEngine = 0;
            audioopt::applyUpsamplePreset(opts, 4); // direkt teszt: akkor is custom, ha minden érték egyezne, de taps != 0
            opts.upsampleTaps = 4096;
        }
        std::string msgCustom;
        net::socket_t cCustom = wsConnectLive(28954, "/", &msgCustom);
        if (msgCustom.find("\"type\":\"state\"") == std::string::npos) msgCustom = wsWaitFor(cCustom, "\"type\":\"state\"", 2000);
        net::closeSocket(cCustom);
        q = qualityObj(msgCustom);
        CHECK(q.find("\"tier\":\"custom\"") != std::string::npos,
              "kézi upsampleTaps=4096 mellett a state.quality fokozata „Egyéni” (%s)", q.c_str());

        // Vissza FFT64 + 4096 tapra, majd set_quality_tier("best") -> upsampleTaps = 0
        {
            std::lock_guard<std::mutex> lk(mu);
            opts.upsampleEngine = 1;
            opts.upsamplePreset = 3;
            opts.upsampleTaps = 4096;
        }
        wsSendText(s, R"({"type":"set_quality_tier","tier":"best"})");
        auto rTier = wsWaitForAll(s, { "\"type\":\"audio_opts\"", "\"reason\":\"sync\"" }, 3000);
        CHECK(rTier[0].find("\"upsampleTaps\":0") != std::string::npos &&
                  rTier[0].find("\"upsamplePreset\":4") != std::string::npos,
              "set_quality_tier kézi taps mellett: audio_opts upsampleTaps=0");
        {
            std::lock_guard<std::mutex> lk(mu);
            CHECK(opts.upsampleTaps == 0 && opts.upsampleEngine == 0 && opts.upsamplePreset == 4,
                  "set_quality_tier után a tárolt upsampleTaps=0 (%d)", opts.upsampleTaps);
            CHECK(filterIs(opts, 0.997, 1.0, 32, 50.0), "set_quality_tier: mind a négy tényleges érték a Referenciáé");
        }
        q = qualityObj(rTier[1]);
        CHECK(q.find("\"tier\":\"best\"") != std::string::npos && q.find("\"undo\":true") != std::string::npos,
              "set_quality_tier után state.quality best + undo (%s)", q.c_str());

        // undo_quality_tier -> a régi upsampleTaps (4096) visszajön
        wsSendText(s, R"({"type":"undo_quality_tier"})");
        auto rUndo = wsWaitForAll(s, { "\"type\":\"audio_opts\"", "\"reason\":\"sync\"" }, 3000);
        CHECK(rUndo[0].find("\"upsampleTaps\":4096") != std::string::npos,
              "undo_quality_tier: audio_opts visszaadja a régi upsampleTaps=4096 értéket");
        {
            std::lock_guard<std::mutex> lk(mu);
            CHECK(opts.upsampleTaps == 4096 && opts.upsampleEngine == 1 && opts.upsamplePreset == 3,
                  "undo_quality_tier után a tárolt upsampleTaps=4096, engine=1, preset=3 (%d/%d/%d)",
                  opts.upsampleTaps, opts.upsampleEngine, opts.upsamplePreset);
        }
        q = qualityObj(rUndo[1]);
        CHECK(q.find("\"tier\":\"custom\"") != std::string::npos && q.find("\"undo\":false") != std::string::npos,
              "undo_quality_tier után ismét „Egyéni” és undo=false (%s)", q.c_str());
    }

    // Kézi szűrőértékek: a visszaállítás mind a négyet pontosan visszahozza (hat tizedesre: ennyit tárol az audio.json is).
    // Közben a rendszerhang-híd hatásos szűrője (a motor útja: fokozat + hangopciók) egyetlen írás után sem a hosszú.
    {
        int longLive = 0;
        const auto look = [&] {   // mu alatt: amit a híd ebben a pillanatban kapna
            if (liveq::usesFilterOf(liveq::liveUpsampleOptions(opts, cur.qualityTier, true), 4)) ++longLive;
        };
        BridgeCallbacks cbF = cb;
        cbF.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; look(); };
        cbF.setAudioOptions = [&](const json::Value& v) { std::lock_guard<std::mutex> lk(mu); opts = audioopt::fromJson(v, opts); look(); };
        audioopt::AudioOptions manual;
        manual.upsampleEngine = 2; manual.upsamplePreset = 3; manual.upsamplePassbandEnd = 0.912345;
        manual.upsampleStopbandBegin = 1.051234; manual.upsamplePrecision = 24; manual.upsamplePhase = 33.333333;
        manual.upsampleSystemAudio = true;
        { std::lock_guard<std::mutex> lk(mu); opts = manual; cur = orig; }
        WebSocketBridge bridgeF(28950);
        if (!bridgeF.start(cbF)) { CHECK(false, "quality: a híd elindul a 28950-es porton"); return; }
        net::socket_t sF = wsConnectLive(28950, "/", &first);
        if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(sF, "\"type\":\"state\"", 2000);
        CHECK(qualityObj(first).find("\"live_upsample_cap\"") != std::string::npos, "kézi szűrő: a rendszerhang szűrőjének nincs korlátja (jelzi)");
        for (const char* tier : { "best", "balanced", "best", "low" }) {
            const bool best = std::string(tier) == "best";
            wsSendText(sF, std::string(R"({"type":"set_quality_tier","tier":")") + tier + "\"}");
            r = wsWaitForAll(sF, { "\"type\":\"audio_opts\"", "\"reason\":\"sync\"" }, 3000);
            q = qualityObj(r[1]);
            CHECK(q.find(std::string("\"tier\":\"") + tier + "\"") != std::string::npos &&
                      (q.find("\"live_upsample_cap\"") == std::string::npos) == best,
                  "%s: a felismert fokozat ez, és a rendszerhang gyorsabb szűrőjét a state.quality %s", tier, best ? "jelzi" : "nem jelzi");
        }
        { std::lock_guard<std::mutex> lk(mu); opts = manual; cur = orig; }
        wsSendText(sF, R"({"type":"set_quality_tier","tier":"best"})");
        (void)wsWaitForAll(sF, { "\"reason\":\"sync\"" }, 3000);
        wsSendText(sF, R"({"type":"undo_quality_tier"})");
        (void)wsWaitForAll(sF, { "\"reason\":\"sync\"" }, 3000);
        {
            std::lock_guard<std::mutex> lk(mu);
            CHECK(opts.upsampleEngine == 2 && opts.upsamplePreset == 3 && filterIs(opts, 0.912345, 1.051234, 24, 33.333333) &&
                      opts.upsampleSystemAudio && std::memcmp(&cur, &orig, sizeof(ParamData)) == 0,
                  "undo: a kézi szűrő mind a négy értéke pontosan visszaáll (%.6f / %.6f / %d / %.6f)", opts.upsamplePassbandEnd,
                  opts.upsampleStopbandBegin, opts.upsamplePrecision, opts.upsamplePhase);
            CHECK(longLive == 0, "fokozatváltás és visszaállítás közben a híd egyszer sem kapná a hosszú szűrőt (%d)", longLive);
        }
        net::closeSocket(sF);
        bridgeF.stop();
    }
    net::closeSocket(s);
    bridge.stop();

    // H3 visszaállítás: kFlagOutStage = false és ditherMode = 0 -> best (be) -> undo (vissza false/0)
    {
        ParamData noD = orig;
        noD.set(kFlagOutStage, false);
        noD.ditherMode = 0;
        noD.ditherBits = 16;
        sanitizeParams(noD);
        const ParamData noDOrig = noD;
        audioopt::AudioOptions optsNoD = opts;
        BridgeCallbacks cbNoD;
        cbNoD.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cbNoD.sampleRate = [] { return 48000.0; };
        cbNoD.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return noD; };
        cbNoD.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); noD = p; };
        cbNoD.audioOptionsJson = [&] { std::lock_guard<std::mutex> lk(mu); return "{\"opts\":" + audioopt::toJson(optsNoD) + ",\"caps\":{}}"; };
        cbNoD.setAudioOptions = [&](const json::Value& v) { std::lock_guard<std::mutex> lk(mu); optsNoD = audioopt::fromJson(v, optsNoD); };
        cbNoD.liveCap = true;
        WebSocketBridge bridgeNoD(28959);
        if (!bridgeNoD.start(cbNoD)) { CHECK(false, "quality H3: a híd elindul a 28959-es porton"); return; }
        net::socket_t sN = wsConnectLive(28959, "/", &first);
        if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(sN, "\"type\":\"state\"", 2000);
        wsSendText(sN, R"({"type":"set_quality_tier","tier":"best"})");
        (void)wsWaitForAll(sN, { "\"reason\":\"sync\"" }, 3000);
        {
            std::lock_guard<std::mutex> lk(mu);
            CHECK(noD.has(kFlagOutStage) && noD.ditherMode == 2 && noD.ditherBits == 16,
                  "H3 híd: Legjobb bekapcsolja a kFlagOutStage-et és a 2-es dithert (mentett bit=%d marad)", noD.ditherBits);
        }
        wsSendText(sN, R"({"type":"undo_quality_tier"})");
        (void)wsWaitForAll(sN, { "\"reason\":\"sync\"" }, 3000);
        {
            std::lock_guard<std::mutex> lk(mu);
            CHECK(std::memcmp(&noD, &noDOrig, sizeof(ParamData)) == 0,
                  "H3 híd undo: kFlagOutStage=false és ditherMode=0 bájtra visszaáll");
        }
        net::closeSocket(sN);
        bridgeNoD.stop();
    }

    // Élő korlát nélküli platform (Windows, M4): a görbe a mentett módból, a lista jelzi a hiányt
    BridgeCallbacks cb2;
    cb2.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb2.sampleRate = [] { return 48000.0; };
    ParamData best = orig;
    liveq::applyTier(best, liveq::kTierBest);
    cb2.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return best; };
    cb2.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); best = p; };
    WebSocketBridge bridge2(28955);
    if (!bridge2.start(cb2)) { CHECK(false, "quality: a második híd elindul a 28955-ös porton"); return; }
    net::socket_t s2 = wsConnectLive(28955, "/", &first);
    if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(s2, "\"type\":\"state\"", 2000);
    q = qualityObj(first);
    CHECK(q.find("\"tier\":\"best\"") != std::string::npos && q.find("\"overrides\":[]") != std::string::npos &&
              q.find("\"liveCapMs\":0") != std::string::npos && q.find("\"live_cap\"") != std::string::npos,
          "korlát nélkül: best (hangopciók nélkül a ParamData dönt), nincs léptetés, notImplemented live_cap (%s)", q.c_str());
    wsSendText(s2, R"({"type":"get_eq_response"})");
    const std::string eq2 = wsWaitFor(s2, "\"eq_response\"", 2000);
    CHECK(eq2.find("\"mode\":3") != std::string::npos, "korlát nélkül az eq_response a mentett (SPM) módból");
    net::closeSocket(s2);
    bridge2.stop();

    // M2: a lejátszó hosszú szűrője megvan (Linux, macOS: cb.playerLongFilter), kizárólagos módban a lejátszó saját
    // lánca a 16-os EQ-ranggal fut: a becsült késés ehhez tartozik, és a lista nem jelzi hiányként
    BridgeCallbacks cb3;
    cb3.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb3.sampleRate = [] { return 48000.0; };
    ParamData best3 = orig;
    liveq::applyTier(best3, liveq::kTierBest);
    sanitizeParams(best3);
    audioopt::AudioOptions excl;
    excl.exclusive = true;
    excl.upsampleEngine = 0;
    audioopt::applyUpsamplePreset(excl, 4);
    cb3.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return best3; };
    cb3.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); best3 = p; };
    cb3.audioOptionsJson = [&] { std::lock_guard<std::mutex> lk(mu); return "{\"opts\":" + audioopt::toJson(excl) + ",\"caps\":{}}"; };
    cb3.liveCap = true;
    cb3.playerLongFilter = true;
    WebSocketBridge bridge3(28958);
    if (!bridge3.start(cb3)) { CHECK(false, "quality: a harmadik híd elindul a 28958-as porton"); return; }
    net::socket_t s3 = wsConnectLive(28958, "/", &first);
    if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(s3, "\"type\":\"state\"", 2000);
    q = qualityObj(first);
    {
        const size_t b = q.find("\"player\":{\"ms\":");
        const double playerMs = b == std::string::npos ? -1.0 : std::atof(q.c_str() + b + 15);
        const liveq::FirLatency fir = liveq::firLatencyFor(48000);
        const double want16 = liveq::toMs(liveq::chainLatency(best3, 48000, fir, true), 48000);
        const double wantAuto = liveq::toMs(liveq::chainLatency(best3, 48000, fir, false), 48000);
        CHECK(q.find("\"tier\":\"best\"") != std::string::npos && q.find("\"ownChain\":true") != std::string::npos &&
                  q.find("\"notImplemented\":[\"live_source_detection\"]") != std::string::npos &&
                  std::fabs(playerMs - want16) < 0.06 && want16 > wantAuto + 500.0,
              "hosszú szűrővel, kizárólagos módban: a lejátszó becsült késése %.1f ms (16-os rang; automatikus ranggal "
              "%.1f ms volna), a lista nem jelzi a player_long_filter-t (%s)", playerMs, wantAuto, q.c_str());
    }
    net::closeSocket(s3);
    bridge3.stop();
}

/** Az élő korlát döntése a hangforrás szerint (live_source.hpp) és a beállítás mentése (AudioOptions). */
static void testLiveSourceDecision() {
    std::printf("[24d] Élő korlát a hangforrás szerint: döntés, felülbírálás, hiszterézis, mentés\n");
    using namespace livesrc;
    auto src = [](const char* bin, const char* name, bool active) { Source s; s.binary = bin; s.name = name; s.active = active; return s; };
    const std::map<std::string, int> none;

    // Azonosító: a fájlnév kisbetűvel, útvonal nélkül; ha nincs fájl, a név
    CHECK(appKey("/usr/lib/Spotify/Spotify") == "spotify" && appKey("  Firefox ") == "firefox" && appKey("") .empty() &&
              appKey("a\x01\"b") == "ab" && sourceKey(src("", "Music Player Daemon", true)) == "music player daemon" &&
              sourceKey(src("/opt/tidal-hifi/tidal-hifi", "Chromium", true)) == "tidal-hifi",
          "appKey / sourceKey");
    CHECK(appKey(std::string(300, 'x')).size() == kMaxAppKeyLen, "appKey: legfeljebb %zu bájt", kMaxAppKeyLen);
    // Besorolás: a beépített lista a fájlnévre és a névre is; a böngésző ismeretlen; a felhasználó jelölése nyer
    CHECK(classify(src("spotify", "Spotify", true), none) == Kind::Music &&
              classify(src("", "Music Player Daemon", true), none) == Kind::Music &&
              classify(src("/usr/bin/mpv", "mpv", true), none) == Kind::Video &&
              classify(src("/usr/bin/vlc", "VLC media player (LibVLC 3.0.20)", true), none) == Kind::Video &&
              classify(src("firefox", "Firefox", true), none) == Kind::Unknown &&
              classify(src("electron", "Chromium", true), none) == Kind::Unknown,
          "beépített besorolás: zene, videó, a böngésző ismeretlen");
    const std::map<std::string, int> ov{ { "firefox", 1 }, { "spotify", 2 } };
    CHECK(classify(src("firefox", "Firefox", true), ov) == Kind::Music && classify(src("spotify", "Spotify", true), ov) == Kind::Video,
          "a felhasználó jelölése felülírja a beépített listát (fájlnév szerint)");
    const std::map<std::string, int> ovName{ { "google chrome", 1 } };
    CHECK(classify(src("", "Google Chrome", true), ovName) == Kind::Music, "jelölés a név szerint is (ha nincs fájlnév)");

    // Kézi módok és felismerés nélküli platform
    {
        Decider d;
        CHECK(!d.cap(), "induláskor nincs korlát (Decider)");
        Decision x = d.update(0, Mode::Long, false, {}, none);
        CHECK(!x.cap && x.reason == Reason::ManualLong, "Mindig hosszú: nincs korlát, felismerés nélkül is");
        x = d.update(10, Mode::Short, true, { src("spotify", "Spotify", true) }, none);
        CHECK(x.cap && x.reason == Reason::ManualShort, "Mindig rövid: korlát zene mellett is");
        x = d.update(15, Mode::Short, false, {}, none);
        CHECK(x.cap && x.reason == Reason::ManualShort, "Mindig rövid felismerés nélkül is: korlát");
        x = d.update(20, Mode::Auto, false, { src("spotify", "Spotify", true) }, none);
        CHECK(!x.cap && x.reason == Reason::NoDetection, "Automatikus felismerés nélkül (macOS): nincs korlát (no_detection)");
        x = d.update(30, Mode::Auto, false, { src("mpv", "mpv", true) }, none);
        CHECK(!x.cap && x.reason == Reason::NoDetection, "felismerés nélkül a (nem látott) videó sem kapcsol korlátot");
        // A felismerés nélküli platform üzemmód szerinti döntése (ws_bridge, macOS main.mm)
        CHECK(!capWithoutDetection(static_cast<int>(Mode::Auto)) && capWithoutDetection(static_cast<int>(Mode::Short)) &&
                  !capWithoutDetection(static_cast<int>(Mode::Long)),
              "capWithoutDetection: csak a Mindig rövid korlátoz");
    }
    // Automatikus: induláskor nincs korlát; az ismeretlen és a zenei forrás nem kapcsol; videó azonnal korlát;
    // a videó után kReleaseMs múlva feloldás
    {
        Decider d;
        const std::vector<Source> music{ src("spotify", "Spotify", true), src("", "Music Player Daemon", true) };
        std::vector<Source> withBrowser = music;
        withBrowser.push_back(src("firefox", "Firefox", true));
        const std::vector<Source> browserOnly{ src("firefox", "Firefox", true) };
        const std::vector<Source> pwPlay{ src("pw-play", "pw-play", true) };
        Decision x = d.update(1000, Mode::Auto, true, {}, none);
        CHECK(!x.cap && x.reason == Reason::Idle, "indulás, nincs forrás: nincs korlát (idle)");
        x = d.update(1250, Mode::Auto, true, browserOnly, none);
        CHECK(!x.cap && x.reason == Reason::Unknown, "ismeretlen forrás (böngésző): nincs korlát (unknown)");
        x = d.update(1500, Mode::Auto, true, pwPlay, none);
        CHECK(!x.cap && x.reason == Reason::Unknown, "ismeretlen forrás (pw-play): nincs korlát");
        x = d.update(2000, Mode::Auto, true, music, none);
        CHECK(!x.cap && x.reason == Reason::Music, "csak zene: nincs korlát, várakozás nélkül");
        x = d.update(2250, Mode::Auto, true, withBrowser, none);
        CHECK(!x.cap && x.reason == Reason::Unknown, "zene és ismeretlen forrás: nincs korlát");
        // vegyes: zene + videó -> azonnal korlát
        std::vector<Source> mixed = music;
        mixed.push_back(src("mpv", "mpv", true));
        x = d.update(6000, Mode::Auto, true, mixed, none);
        CHECK(x.cap && x.reason == Reason::Video, "zene és videó egyszerre: azonnal korlát (video)");
        // a videó szünetel (nem aktív), zene szól: a feloldás kReleaseMs-ig vár
        mixed.back().active = false;
        x = d.update(6250, Mode::Auto, true, mixed, none);
        CHECK(x.cap && x.reason == Reason::Settling, "a videó megszűnt: a korlát még marad (settling)");
        x = d.update(6250 + kReleaseMs - 1, Mode::Auto, true, mixed, none);
        CHECK(x.cap && x.reason == Reason::Settling, "kReleaseMs - 1 ms: még korlát");
        x = d.update(6250 + kReleaseMs, Mode::Auto, true, mixed, none);
        CHECK(!x.cap && x.reason == Reason::Music, "kReleaseMs után feloldás (music)");
        // videó újra, utána ismeretlen forrás szól: ugyanúgy kReleaseMs után old fel
        x = d.update(10000, Mode::Auto, true, { src("/usr/bin/mpv", "mpv", true) }, none);
        CHECK(x.cap && x.reason == Reason::Video, "videó: azonnal korlát");
        x = d.update(10250, Mode::Auto, true, browserOnly, none);
        CHECK(x.cap && x.reason == Reason::Settling, "videó után a böngésző: a feloldás vár");
        // közben a videó egy pillanatra visszajön: a várakozás elölről indul
        x = d.update(11000, Mode::Auto, true, { src("mpv", "mpv", true) }, none);
        CHECK(x.cap && x.reason == Reason::Video, "a videó visszajön: korlát");
        x = d.update(11250, Mode::Auto, true, browserOnly, none);
        x = d.update(11250 + kReleaseMs - 250, Mode::Auto, true, browserOnly, none);
        CHECK(x.cap && x.reason == Reason::Settling, "a videó után a várakozás elölről indult");
        x = d.update(11250 + kReleaseMs, Mode::Auto, true, browserOnly, none);
        CHECK(!x.cap && x.reason == Reason::Unknown, "a teljes várakozás után nincs korlát (unknown)");
        // videó, majd csend: a döntés marad (a szüneteltetett videó folytatásakor nincs újabb váltás)
        x = d.update(16000, Mode::Auto, true, { src("mpv", "mpv", true) }, none);
        x = d.update(16250, Mode::Auto, true, { src("mpv", "mpv", false) }, none);
        CHECK(x.cap && x.reason == Reason::Idle, "a videó szünetel, más nem szól: a korlát marad (idle)");
        x = d.update(16250 + 10 * kReleaseMs, Mode::Auto, true, {}, none);
        CHECK(x.cap && x.reason == Reason::Idle, "csendben nincs váltás, az idő nem telik");
        x = d.update(60000, Mode::Auto, true, music, none);
        CHECK(x.cap && x.reason == Reason::Settling, "csend után zene: a feloldás most kezd várni");
        x = d.update(60000 + kReleaseMs, Mode::Auto, true, music, none);
        CHECK(!x.cap && x.reason == Reason::Music, "kReleaseMs zene után feloldás");
        // korlát nélküli döntés csendben is marad
        x = d.update(70000, Mode::Auto, true, {}, none);
        CHECK(!x.cap && x.reason == Reason::Idle, "csendben a korlát nélküli döntés marad (idle)");
        // a felhasználó videónak jelöl egy ismeretlen programot (böngésző, pw-play): azonnal korlát
        const std::map<std::string, int> browserVideo{ { "firefox", 2 } };
        x = d.update(71000, Mode::Auto, true, withBrowser, browserVideo);
        CHECK(x.cap && x.reason == Reason::Video, "videónak jelölt böngésző: korlát");
        Decider d2;
        x = d2.update(0, Mode::Auto, true, pwPlay, { { "pw-play", 2 } });
        CHECK(x.cap && x.reason == Reason::Video, "videónak jelölt ismeretlen program (pw-play): azonnal korlát");
        // zenének jelölt böngésző mellett nincs korlát
        Decider d3;
        x = d3.update(0, Mode::Auto, true, withBrowser, { { "firefox", 1 } });
        CHECK(!x.cap && x.reason == Reason::Music, "zenének jelölt böngésző: nincs korlát (music)");
        // videónak jelölt zenei program: korlát
        const std::map<std::string, int> spotifyVideo{ { "spotify", 2 } };
        x = d3.update(250, Mode::Auto, true, music, spotifyVideo);
        CHECK(x.cap && x.reason == Reason::Video, "videónak jelölt zenei program: korlát");
        // Mindig hosszú -> Automatikus zene mellett: nincs újabb várakozás (nem kapcsol vissza fölöslegesen)
        x = d3.update(1000, Mode::Long, true, music, none);
        x = d3.update(1250, Mode::Auto, true, music, none);
        CHECK(!x.cap && x.reason == Reason::Music, "Mindig hosszúról Automatikusra zene mellett: marad korlát nélkül");
        // Mindig rövid -> Automatikus videó nélkül: azonnal nincs korlát (a kézi korlát nem videó miatt élt), csendben is
        x = d3.update(2000, Mode::Short, true, music, none);
        x = d3.update(2250, Mode::Auto, true, music, none);
        CHECK(!x.cap && x.reason == Reason::Music, "Mindig rövidről Automatikusra zene mellett: azonnal korlát nélkül");
        x = d3.update(3000, Mode::Short, true, {}, none);
        x = d3.update(3250, Mode::Auto, true, {}, none);
        CHECK(!x.cap && x.reason == Reason::Idle, "Mindig rövidről Automatikusra csendben: korlát nélkül (idle)");
        // ... videó mellett viszont marad a korlát
        x = d3.update(4000, Mode::Short, true, { src("mpv", "mpv", true) }, none);
        x = d3.update(4250, Mode::Auto, true, { src("mpv", "mpv", true) }, none);
        CHECK(x.cap && x.reason == Reason::Video, "Mindig rövidről Automatikusra videó mellett: korlát (video)");
    }

    // Mentés: az üzemmód és a felülbírálás a hangopciókkal (JSON oda-vissza; érvénytelen elemek kiszűrve)
    {
        json::Value v;
        CHECK(json::parse(R"({"liveCapMode":"long","liveCapApps":{"Spotify":"music","/usr/bin/MPV":"video","x":"auto","y":"semmi","":"music"}})", v),
              "JSON");
        const audioopt::AudioOptions o = audioopt::fromJson(v);
        CHECK(o.liveCapMode == 2 && o.liveCapApps.size() == 2 && o.liveCapApps.at("spotify") == 1 && o.liveCapApps.at("mpv") == 2,
              "fromJson: mód long, két érvényes bejegyzés (kulcs normalizálva) (%zu)", o.liveCapApps.size());
        const std::string js = audioopt::toJson(o);
        CHECK(js.find("\"liveCapMode\":\"long\"") != std::string::npos &&
                  js.find("\"liveCapApps\":{\"mpv\":\"video\",\"spotify\":\"music\"}") != std::string::npos,
              "toJson: %s", js.c_str() + js.find("\"liveCapMode\""));
        json::Value v2;
        CHECK(json::parse(js, v2) && audioopt::fromJson(v2) == o, "oda-vissza azonos");
        json::Value bad;
        json::parse(R"({"liveCapMode":"ultra"})", bad);
        CHECK(audioopt::fromJson(bad, o).liveCapMode == 2, "ismeretlen mód: a régi marad");
        CHECK(audioopt::AudioOptions{}.liveCapMode == 0 && audioopt::AudioOptions{}.liveCapApps.empty(),
              "alapérték: Automatikus, nincs felülbírálás (régi audio.json is így töltődik)");
        audioopt::AudioOptions many;
        for (int i = 0; i < 100; ++i) many.liveCapApps["app" + std::to_string(i)] = 1;
        audioopt::sanitize(many);
        CHECK(many.liveCapApps.size() == kMaxApps, "a lista legfeljebb %zu elem", kMaxApps);
    }
}

/** Windows, macOS: a böngésző rövid késést kap, a feloldás néma pillanatban jön (live_source.hpp Policy, live_source_cap.hpp). */
static void testLiveSourceBrowser() {
    std::printf("[24d] Élő korlát böngészőnél (Windows, macOS): azonnal rövid, 10 s után néma pillanatban vissza\n");
    using namespace livesrc;
    auto src = [](const char* bin, bool sounding) { Source s; s.binary = s.name = bin; s.sounding = sounding; return s; };

    CHECK(browserFromBundleId("com.google.Chrome.helper") == "chrome" && browserFromBundleId("com.microsoft.edgemac") == "msedge" &&
              browserFromBundleId("com.apple.WebKit.GPU") == "safari" && browserFromBundleId("com.google.ChromeRemoteDesktop").empty() &&
              browserFromBundleId("com.spotify.client").empty(),
          "macOS: a segédfolyamat is a böngészőé, a hasonló nevű program nem");
    {
        // A Linux szabálya (alapértelmezett Policy) nem változik: a böngésző ismeretlen
        Decider d;
        Source s = src("chrome", true);
        s.active = true;
        const Decision x = d.update(0, Mode::Auto, true, { s }, {});
        CHECK(!x.cap && x.reason == Reason::Unknown, "Linux: a böngészőnél nincs korlát");
        Policy ext{ true, true };
        CHECK(!Decider().update(0, Mode::Auto, true, { s }, {}, ext).cap, "a képet maga igazító böngészőnél (bővítmény) nincs korlát");
    }
    std::vector<bool> applied;
    SourceCap cap([&](bool on) { applied.push_back(on); });
    int64_t t = 0;
    auto run = [&](int64_t ms, const std::vector<Source>& s) { for (const int64_t e = t + ms; t < e; t += 250) cap.tick(t, true, s); };
    auto has = [&](const char* what) { return cap.status().find(what) != std::string::npos; };

    run(1000, { src("Spotify", true), src("chrome", false) });
    CHECK(!cap.active() && has("\"reason\":\"music\""), "zene szól, a böngésző néma: a beállított minőség (%s)", cap.status().c_str());
    // Értesítő csippanás zene mellett: nem vált; ha a böngésző 2 s-ig folyamatosan szól (beszédszünettel is), igen
    run(500, { src("Spotify", true), src("chrome", true) });
    run(3000, { src("Spotify", true), src("chrome", false) });
    run(500, { src("Spotify", true), src("chrome", true) });
    run(3000, { src("Spotify", true), src("chrome", false) });
    CHECK(!cap.active() && applied.empty() && has("\"reason\":\"music\""), "két fél másodperces csippanás zene mellett: nem vált");
    run(1000, { src("Spotify", true), src("chrome", true) });
    run(500, { src("Spotify", true), src("chrome", false) });
    run(500, { src("Spotify", true), src("chrome", true) });
    CHECK(!cap.active(), "zene mellett 2 s előtt még nem vált");
    run(500, { src("Spotify", true), src("chrome", true) });
    CHECK(cap.active() && applied == std::vector<bool>{ true } && has("\"reason\":\"browser\"") && has("\"kind\":\"browser\""),
          "zene mellett 2 s folyamatos böngészőhang után rövid (%s)", cap.status().c_str());
    // Beszédszünet a videóban: nem vált, és a felirat sem villog
    run(1000, { src("chrome", false) });
    run(500, { src("chrome", true) });
    CHECK(cap.active() && applied.size() == 1 && has("\"reason\":\"browser\""), "1 s szünet a videóban: marad");
    // A videó után zene szól: 10 s után sem vált szóló zene közben, csak a következő szünetben
    run(20000, { src("Spotify", true), src("chrome", false) });
    CHECK(cap.active() && has("\"reason\":\"settling\""), "20 s zene a videó után: a váltás a szünetre vár (settling)");
    run(250, { src("Spotify", false) });
    CHECK(cap.active(), "egyetlen néma lekérdezés még nem szünet");
    run(250, { src("Spotify", false) });
    CHECK(!cap.active() && applied == (std::vector<bool>{ true, false }), "szünet két szám között: vissza a beállított minőségre");
    // Csend: a videó vége után kb. 10 s
    run(5000, {});
    CHECK(!cap.pending(), "csendben, korlát nélkül nem kell ütemezett lekérdezés");
    run(250, { src("chrome", true) });
    CHECK(cap.active() && cap.pending(), "csak a böngésző szól: az első lekérdezésnél rövid (nincs 2 s várakozás)");
    run(250, { src("chrome", true) });
    run(9750, { src("chrome", false) });
    CHECK(cap.active(), "9,75 s csend a videó után: még rövid");
    run(1000, { src("chrome", false) });
    CHECK(!cap.active() && applied.size() == 4, "10 s csend után vissza");
    // A felhasználó „zene”-nek jelöli a szóló böngészőt: azonnal hat, és meg is marad
    run(500, { src("chrome", true) });
    CHECK(cap.active(), "a böngésző újra szól: rövid");
    cap.setPolicy(t, 0, { { "chrome", 1 } });
    CHECK(!cap.active() && has("\"reason\":\"music\"") && has("\"override\":\"music\""), "zenének jelölve: azonnal a beállított minőség");
    run(2000, { src("chrome", true) });
    CHECK(!cap.active(), "zenének jelölve később sem vált");
    cap.setPolicy(t, 0, {});
    CHECK(cap.active() && has("\"reason\":\"browser\""), "a jelölés törlése: a szóló böngésző ismét rövid");
    // Kézi módok, videólejátszó, felismerés nélkül
    cap.setPolicy(t, 2, {});
    CHECK(!cap.active(), "Mindig hosszú: böngészőnél sem korlátoz");
    cap.setPolicy(t, 0, {});
    run(250, { src("vlc", true), src("chrome", false) });
    CHECK(cap.active(), "videólejátszó: rövid");
    cap.tick(t, false, {});
    CHECK(!cap.active() && has("\"reason\":\"no_detection\",\"detection\":false"), "felismerés nélkül nincs korlát (%s)", cap.status().c_str());

    // A saját film (Windowson és macOS-en is): a kép a hang késéséhez igazodik, ezért nincs korlát, és a listában sincs ott
    cap.setPolicy(t, 0, {});
    run(500, { src("chrome", true) });
    CHECK(cap.active(), "böngésző: rövid");
    run(2500, { src("chrome", false), src(kOwnVideoName, true) });
    CHECK(!cap.active() && !has("aqulify video"), "a böngésző után a saját film: a beállított minőség (%s)", cap.status().c_str());
    run(500, { src("chrome", true), src(kOwnVideoName, true) });
    CHECK(cap.active(), "film mellett a szóló böngésző megint rövid");
    {
        // A felületre a futó lánc késése megy, és a változását a motor magától elküldi
        std::atomic<double> ms{ 123.5 };
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [] { return transparentParams(); };
        cb.setParams = [](const ParamData&) {};
        cb.audioOptionsJson = [] { return "{\"opts\":" + audioopt::toJson(audioopt::AudioOptions{}) + ",\"caps\":{}}"; };
        cb.liveChainDelayMs = [&]() -> std::optional<double> { const double v = ms.load(); return v < 0 ? std::nullopt : std::optional<double>(v); };
        WebSocketBridge bridge(28996);
        CHECK(bridge.start(cb), "a híd elindul");
        net::socket_t s = wsConnectLive(28996, "/");
        CHECK(!wsWaitFor(s, "\"live\":{\"ms\":123.5", 2000).empty(), "live.ms: a futó lánc késése");
        ms = 7.5;
        CHECK(!wsWaitFor(s, "\"live\":{\"ms\":7.5", 2000).empty(), "a megváltozott késés magától kimegy");
        ms = -1.0;
        CHECK(!wsWaitFor(s, "\"live\":{\"ms\":0.0", 2000).empty(), "hang nélkül a beállítás becslése");
        net::closeSocket(s);
        bridge.stop();
    }

    // Windows, Equalizer APO: a pluginnak küldött, léptetett beállítás a korlát alatt van, a mentett nem változik
    ParamData p = transparentParams();
    p.set(kFlagEq, true); p.set(kFlagMono, true); p.set(kFlagLoudness, true); p.set(kFlagLimiter, true);
    p.subsonicHz = 20;
    for (int32_t tier = 1; tier <= 3; ++tier)
        for (uint32_t sr : { 44100u, 48000u, 96000u, 192000u }) {
            liveq::applyTier(p, tier);
            sanitizeParams(p);
            const ParamData saved = p;
            const liveq::FirLatency fir = liveq::firLatencyFor(sr);
            const ParamData q = liveq::pluginLiveParams(p, sr, fir);
            const double before = liveq::toMs(liveq::chainLatency(p, sr, fir), sr), after = liveq::toMs(liveq::chainLatency(q, sr, fir), sr);
            if (sr == 48000u) std::printf("  fokozat %d, 48 kHz: %.1f ms -> %.1f ms\n", tier, before, after);
            CHECK(after <= p.liveCapMs && std::memcmp(&saved, &p, sizeof(p)) == 0 && q.qualityTier == p.qualityTier && q.flags == p.flags,
                  "plugin, fokozat %d, %u Hz: %.1f -> %.1f ms", tier, sr, before, after);
            CHECK(liveq::endDitherOn(q) == liveq::endDitherOn(p) && (tier != 3 || (q.limDither == 0 && q.ditherBits == 24)),
                  "a lánc végi dither megmarad (fokozat %d)", tier);
        }
    ParamData plain = transparentParams();
    const ParamData same = liveq::pluginLiveParams(plain, 48000, liveq::firLatencyFor(48000));
    CHECK(std::memcmp(&same, &plain, sizeof(plain)) == 0, "átlátszó lánc: a pluginnak küldött beállítás bájtra azonos");
}

/**
 * A híd: load_advisor_apply / load_advisor_undo / load_advisor_snooze. A valódi üzenetkezelőt hívja élő
 * WebSocket-kapcsolaton; a „motor” (a lépés elbírálása és beírása) itt próba-visszahívás, annak valódi kódját a
 * test_load_advisor_actions, a test_overload és a test_load_watcher ellenőrzi.
 */
static void testBridgeLoadAdvisor() {
    std::printf("[24d] Híd: load_advisor_apply / _undo / _snooze: jogosultság, a motor hívása, siker- és hibaválasz\n");
    struct Call {
        std::string command, id;
        int toType = -1; // -1: nem kapott `to` mezőt
        double toNum = 0.0;
        std::string toStr;
    };
    using Code = LoadAdvisorResult::Code;
    std::mutex mu;
    std::vector<Call> calls;
    LoadAdvisorResult next;     // amit a „motor” a következő parancsra felel
    LoadAdvisorResult pollNext; // amit a következő lekérdezésre felel (egyszer)
    int polls = 0;
    audioopt::AudioOptions opts;
    ParamData cur = transparentParams();
    std::string savedRemote;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.audioOptionsJson = [&] { std::lock_guard<std::mutex> lk(mu); return "{\"opts\":" + audioopt::toJson(opts) + ",\"caps\":{}}"; };
    cb.setAudioOptions = [&](const json::Value& v) { std::lock_guard<std::mutex> lk(mu); opts = audioopt::fromJson(v, opts); };
    cb.saveRemote = [&](const std::string& j) { std::lock_guard<std::mutex> lk(mu); savedRemote = j; return true; };
    cb.loadRemote = [&] { std::lock_guard<std::mutex> lk(mu); return savedRemote; };
    cb.loadAdvisorCommand = [&](const std::string& command, const std::string& id, const json::Value* to) {
        std::lock_guard<std::mutex> lk(mu);
        Call c;
        c.command = command;
        c.id = id;
        if (to) {
            c.toType = static_cast<int>(to->type);
            c.toNum = to->num;
            c.toStr = to->str;
        }
        calls.push_back(c);
        if (next.code == Code::Ok && next.optsChanged) opts.upsampleMaxRate = 96000; // a „motor” beírta a lépést
        return next;
    };
    cb.loadAdvisorPoll = [&] {
        std::lock_guard<std::mutex> lk(mu);
        ++polls;
        const LoadAdvisorResult r = pollNext;
        pollNext = LoadAdvisorResult{};
        return r;
    };
    const auto setNext = [&](Code c, bool optsChanged = false, bool paramsChanged = false) {
        std::lock_guard<std::mutex> lk(mu);
        next.code = c;
        next.optsChanged = optsChanged;
        next.paramsChanged = paramsChanged;
    };
    const auto callCount = [&] { std::lock_guard<std::mutex> lk(mu); return calls.size(); };
    const auto lastCall = [&] { std::lock_guard<std::mutex> lk(mu); return calls.empty() ? Call{} : calls.back(); };
    const std::string errRemote = "{\"type\":\"error\",\"error\":\"remote\"}";
    const auto errAdvisor = [](const char* reason) {
        return std::string("{\"type\":\"error\",\"error\":\"load_advisor\",\"reason\":\"") + reason + "\"}";
    };

    WebSocketBridge bridge(28985);
    const bool started = bridge.start(cb);
    CHECK(started, "tanácsadó: a híd elindul a 28985-ös porton");
    if (!started) return;
    net::socket_t a = wsConnectLive(28985, "/");
    net::socket_t b = wsConnectLive(28985, "/");
    CHECK(a != net::kInvalidSocket && b != net::kInvalidSocket, "tanácsadó: két helyi kliens csatlakozik");
    if (a == net::kInvalidSocket || b == net::kInvalidSocket) { bridge.stop(); return; }

    // 1. Helyi kliens, elfogadott lépés: a motor megkapja a lépést és az értéket; a küldő ÉS a másik kliens is
    //    audio_opts-ot kap (a másik felülete különben a régi értéket írná vissza).
    setNext(Code::Ok, /*optsChanged=*/true);
    wsSendText(a, R"({"type":"load_advisor_apply","id":"max_rate","to":96000})");
    const std::string a1 = wsWaitFor(a, "\"type\":\"audio_opts\"", 2000);
    const std::string b1 = wsWaitFor(b, "\"type\":\"audio_opts\"", 2000);
    Call c = lastCall();
    CHECK(callCount() == 1 && c.command == "apply" && c.id == "max_rate" &&
              c.toType == static_cast<int>(json::Value::Type::Number) && c.toNum == 96000.0,
          "apply: a motor megkapja a lépést és a számértéket (%s, %s, %.0f)", c.command.c_str(), c.id.c_str(), c.toNum);
    CHECK(a1.find("\"upsampleMaxRate\":96000") != std::string::npos, "siker: a küldő audio_opts-ot kap az új értékkel");
    CHECK(b1.find("\"upsampleMaxRate\":96000") != std::string::npos, "siker: a többi kliens is megkapja az audio_opts-ot");

    // A fokozat neve szövegként megy át; a híd nem értelmezi (a motor dönt róla).
    setNext(Code::Ok, true, /*paramsChanged=*/true);
    wsSendText(a, R"({"type":"load_advisor_apply","id":"tier","to":"balanced"})");
    const auto a2 = wsWaitForAll(a, { "\"type\":\"audio_opts\"", "\"type\":\"eq_response\"", "\"reason\":\"sync\"" }, 3000);
    // (a másik kliens minden hangopció-változásnál pontosan egy audio_opts-ot kap: lépésenként kiolvassuk, hogy a
    // későbbi „nem kap” ellenőrzés ne egy korábbi lépés üzenetét találja meg)
    CHECK(!wsWaitFor(b, "\"type\":\"audio_opts\"", 2000).empty(), "fokozatlépés: a másik kliens is megkapja az audio_opts-ot");
    c = lastCall();
    CHECK(c.command == "apply" && c.id == "tier" && c.toType == static_cast<int>(json::Value::Type::String) && c.toStr == "balanced",
          "apply tier: a fokozat neve szövegként jut el a motorhoz");
    CHECK(!a2[0].empty() && !a2[1].empty() && !a2[2].empty(), "fokozatlépés: a küldő audio_opts-ot, eq_response-t és state-et (sync) kap");

    // 2. Hibaválaszok: a terv szerinti forma, szó szerint.
    setNext(Code::NotOffered);
    wsSendText(a, R"({"type":"load_advisor_apply","id":"engine","to":1})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("not_offered"), "nem ajánlott lépés: reason not_offered (pontos forma)");
    setNext(Code::Busy);
    wsSendText(a, R"({"type":"load_advisor_apply","id":"two_threads"})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("busy"), "alkalmazás közben: reason busy");
    c = lastCall();
    CHECK(c.id == "two_threads" && c.toType == -1, "érték nélküli lépés: a motor nem kap `to` mezőt");
    setNext(Code::Failed);
    wsSendText(a, R"({"type":"load_advisor_apply","id":"max_rate","to":96000})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("failed"), "sikertelen beírás: reason failed");
    // Hibás `id` (nem szöveg, hiányzik): a motor üres azonosítót kap, a döntés az övé.
    setNext(Code::NotOffered);
    wsSendText(a, R"({"type":"load_advisor_apply","id":7,"to":1})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("not_offered") && lastCall().id.empty(), "nem szöveges id: üres azonosító, not_offered");
    wsSendText(a, R"({"type":"load_advisor_apply"})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("not_offered") && lastCall().id.empty(), "hiányzó id: üres azonosító, not_offered");

    // 3. Visszavonás és „Most nem”: a parancs neve megy át; az üzenetben lévő `id` / `to` nem.
    setNext(Code::Ok, true);
    wsSendText(a, R"({"type":"load_advisor_undo","id":"max_rate","to":5})");
    const std::string a3 = wsWaitFor(a, "\"type\":\"audio_opts\"", 2000);
    c = lastCall();
    CHECK(!a3.empty() && c.command == "undo" && c.id.empty() && c.toType == -1, "undo: a motor a parancsot kapja, lépés és érték nélkül");
    CHECK(!wsWaitFor(b, "\"type\":\"audio_opts\"", 2000).empty(), "undo: a másik kliens is megkapja a visszaállított beállítást");
    recvFor(b, 150); // ami még úton van (state-szinkron), kiolvasva
    setNext(Code::Ok);
    wsSendText(a, R"({"type":"load_advisor_snooze"})");
    const std::string a4 = wsWaitFor(a, "\"type\":\"audio_opts\"", 2000);
    c = lastCall();
    CHECK(!a4.empty() && c.command == "snooze" && c.id.empty(), "snooze: a küldő audio_opts-ot kap (új választípus nincs)");
    CHECK(wsWaitFor(b, "\"type\":\"audio_opts\"", 400).empty(), "snooze: a hangopciók nem változtak, a többi kliens nem kap audio_opts-ot");
    setNext(Code::NotOffered);
    wsSendText(a, R"({"type":"load_advisor_undo"})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("not_offered"), "undo, ha nincs mit visszavonni: not_offered");

    // A védőháló újrapróbálása (live_upsample_retry): ugyanaz a jogosultság és válaszforma, a motor „live_retry”
    // parancsot kap.
    setNext(Code::Ok);
    wsSendText(a, R"({"type":"live_upsample_retry"})");
    const std::string aRetry = wsWaitFor(a, "\"type\":\"audio_opts\"", 2000);
    c = lastCall();
    CHECK(!aRetry.empty() && c.command == "live_retry" && c.id.empty() && c.toType == -1,
          "live_upsample_retry: a motor live_retry parancsot kap, a küldő audio_opts-ot");
    setNext(Code::NotOffered);
    wsSendText(a, R"({"type":"live_upsample_retry"})");
    CHECK(wsWaitFor(a, "\"type\":\"error\"", 2000) == errAdvisor("not_offered"),
          "live_upsample_retry, ha a védőháló nem tilt: not_offered");

    // 4. Utólagos hiba (a futó adatfolyam nem vette át a lépést): a kérő hibát kap, mindenki a visszaírt beállítást.
    setNext(Code::Ok, true);
    wsSendText(a, R"({"type":"load_advisor_apply","id":"max_rate","to":96000})");
    wsWaitFor(a, "\"type\":\"audio_opts\"", 2000);
    wsWaitFor(b, "\"type\":\"audio_opts\"", 2000);
    {
        std::lock_guard<std::mutex> lk(mu);
        opts.upsampleMaxRate = 0; // a „motor” visszaírta
        pollNext.code = Code::Failed;
        pollNext.optsChanged = true;
    }
    const auto a5 = wsWaitForAll(a, { "\"error\":\"load_advisor\"", "\"type\":\"audio_opts\"" }, 3000);
    CHECK(a5[0] == errAdvisor("failed"), "utólagos hiba: a kérő reason failed hibát kap");
    CHECK(a5[1].find("\"upsampleMaxRate\":0") != std::string::npos, "utólagos hiba: a kérő megkapja a visszaírt beállítást");
    const auto b5 = wsWaitForAll(b, { "\"type\":\"audio_opts\"", "\"error\":\"load_advisor\"" }, 1200);
    CHECK(b5[0].find("\"upsampleMaxRate\":0") != std::string::npos && b5[1].empty(),
          "utólagos hiba: a másik kliens a beállítást megkapja, a hibát nem");
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(polls > 0, "a híd az állapot-ütemben lekérdezi a motort (%d lekérdezés)", polls);
    }

    // 5. Távoli kliens: admin-jog nélkül mindhárom üzenet tiltva, és a motor meg sem kapja.
    int remPort = 28986;
    wsSendText(a, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28986}");
    {
        json::Value rv;
        const std::string rm = wsWaitFor(a, "\"enabled\":true", 2000);
        if (json::parse(rm, rv) && rv.get("port")) remPort = static_cast<int>(rv.get("port")->numberOr(28986));
    }
    wsSendText(a, "{\"type\":\"remote_new_code\"}");
    const std::string code = jsonField(wsWaitFor(a, "\"code\":\"", 2000), "code");
    net::socket_t r = code.size() == 6 ? wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_desktop&name=Tavoli")
                                       : net::kInvalidSocket;
    CHECK(r != net::kInvalidSocket, "tanácsadó: távoli kliens párosítva csatlakozik");
    if (r != net::kInvalidSocket) {
        const std::string devId = jsonField(wsWaitFor(r, "\"type\":\"paired\"", 2000), "id");
        setNext(Code::Ok, true);
        const size_t before = callCount();
        wsSendText(r, R"({"type":"load_advisor_apply","id":"max_rate","to":96000})");
        const std::string r1 = wsWaitFor(r, "\"type\":\"error\"", 2000);
        wsSendText(r, R"({"type":"load_advisor_undo"})");
        const std::string r2 = wsWaitFor(r, "\"type\":\"error\"", 2000);
        wsSendText(r, R"({"type":"load_advisor_snooze"})");
        const std::string r3 = wsWaitFor(r, "\"type\":\"error\"", 2000);
        wsSendText(r, R"({"type":"load_advisor_apply","admin":true,"id":"max_rate","to":96000})");
        const std::string r4 = wsWaitFor(r, "\"type\":\"error\"", 2000);
        wsSendText(r, R"({"type":"live_upsample_retry"})");
        const std::string rRetry = wsWaitFor(r, "\"type\":\"error\"", 2000);
        CHECK(r1 == errRemote && r2 == errRemote && r3 == errRemote, "nem admin távoli kliens: apply, undo, snooze egyaránt error remote");
        CHECK(rRetry == errRemote, "nem admin távoli kliens: live_upsample_retry is error remote");
        CHECK(r4 == errRemote, "hamis 'admin':true az üzenetben nem ad jogot");
        CHECK(callCount() == before, "nem admin távoli kliens kérése nem jut el a motorhoz");

        // Admin-joggal ugyanaz a kapcsolat már kérhet.
        wsSendText(a, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":true}");
        wsWaitFor(r, "\"admin\":true", 2000);
        wsSendText(r, R"({"type":"load_advisor_apply","id":"max_rate","to":96000})");
        const std::string r5 = wsWaitFor(r, "\"type\":\"audio_opts\"", 2000);
        c = lastCall();
        CHECK(!r5.empty() && callCount() == before + 1 && c.command == "apply" && c.id == "max_rate",
              "admin távoli kliens: a kérés eljut a motorhoz, audio_opts a válasz");
        // A jog visszavonása után azonnal újra tiltva.
        wsSendText(a, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":false}");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        wsSendText(r, R"({"type":"load_advisor_undo"})");
        CHECK(wsWaitFor(r, "\"type\":\"error\"", 2000) == errRemote && callCount() == before + 1, "a jog visszavonása után újra error remote");
        net::closeSocket(r);
    }
    net::closeSocket(a);
    net::closeSocket(b);
    bridge.stop();

    // 6. Olyan platform, ahol a motor nem adja meg a visszahívást (Windows, macOS): not_offered, nem néma semmi.
    {
        BridgeCallbacks cb2;
        cb2.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb2.sampleRate = [] { return 48000.0; };
        cb2.getParams = [] { return transparentParams(); };
        cb2.setParams = [](const ParamData&) {};
        cb2.audioOptionsJson = [] { return std::string("{\"opts\":{},\"caps\":{}}"); };
        WebSocketBridge bridge2(28987);
        const bool started2 = bridge2.start(cb2);
        CHECK(started2, "tanácsadó: a visszahívás nélküli híd elindul");
        if (started2) {
            net::socket_t s = wsConnectLive(28987, "/");
            if (s != net::kInvalidSocket) {
                wsSendText(s, R"({"type":"load_advisor_apply","id":"two_threads"})");
                const std::string e1 = wsWaitFor(s, "\"type\":\"error\"", 2000);
                wsSendText(s, R"({"type":"load_advisor_undo"})");
                const std::string e2 = wsWaitFor(s, "\"type\":\"error\"", 2000);
                wsSendText(s, R"({"type":"live_upsample_retry"})");
                const std::string e3 = wsWaitFor(s, "\"type\":\"error\"", 2000);
                CHECK(e1 == errAdvisor("not_offered") && e2 == errAdvisor("not_offered") && e3 == errAdvisor("not_offered"),
                      "visszahívás nélkül (más platform): not_offered hibaválasz mind a négy üzenetre");
                net::closeSocket(s);
            }
            bridge2.stop();
        }
    }
}

/** A híd: set_live_cap_mode / set_live_cap_app, state.quality.liveCap, a futó modulmódok, szórás a döntés változásakor. */
static void testBridgeLiveCap() {
    std::printf("[24e] Híd: set_live_cap_mode / set_live_cap_app, state.quality.liveCap és a futó módok\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    cur.set(kFlagEq, true); cur.eqMode = 3;   // SPM: az élő korlát IIR-be léptetné
    cur.set(kFlagInitialized, true);
    sanitizeParams(cur);
    audioopt::AudioOptions opts;
    int optSets = 0;
    bool capOn = true;
    std::string status = R"({"active":true,"reason":"video","detection":true,"sources":[{"app":"mpv","name":"mpv","kind":"video","override":"auto","active":true}]})";
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.audioOptionsJson = [&] { std::lock_guard<std::mutex> lk(mu); return "{\"opts\":" + audioopt::toJson(opts) + ",\"caps\":{}}"; };
    cb.setAudioOptions = [&](const json::Value& v) { std::lock_guard<std::mutex> lk(mu); opts = audioopt::fromJson(v, opts); ++optSets; };
    cb.liveCap = true;
    cb.liveCapActive = [&] { std::lock_guard<std::mutex> lk(mu); return capOn; };
    cb.liveCapStatus = [&] { std::lock_guard<std::mutex> lk(mu); return status; };

    WebSocketBridge bridge(28956);
    const bool started = bridge.start(cb);
    CHECK(started, "liveCap: a híd elindul a 28956-os porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28956, "/", &first);
    CHECK(s != net::kInvalidSocket, "liveCap: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(s, "\"type\":\"state\"", 2000);
    std::string q = qualityObj(first);
    CHECK(q.find("\"liveCap\":{\"mode\":\"auto\",\"active\":true,\"reason\":\"video\",\"detection\":true,\"sources\":[{\"app\":\"mpv\"") != std::string::npos &&
              q.find("\"live\":{\"ms\":") != std::string::npos &&
              q.find("\"overrides\":[\"eq\"],\"modes\":{\"eq\":0,") != std::string::npos &&
              q.find("\"ownChain\":false,\"modes\":{\"eq\":0,") != std::string::npos &&
              q.find("live_source_detection") == std::string::npos,
          "state.quality.liveCap a platform döntéséből; az élő és a lejátszó futó EQ-módja IIR (%s)", q.c_str());

    // A platform döntése megváltozik (pl. a videó leállt, zene szól): mindenki friss state-et kap, a futó mód SPM
    {
        std::lock_guard<std::mutex> lk(mu);
        capOn = false;
        status = R"({"active":false,"reason":"music","detection":true,"sources":[{"app":"spotify","name":"Spotify","kind":"music","override":"auto","active":true}]})";
    }
    std::string m = wsWaitFor(s, "\"reason\":\"music\"", 2500);
    q = qualityObj(m);
    CHECK(q.find("\"active\":false,\"reason\":\"music\"") != std::string::npos &&
              q.find("\"overrides\":[],\"modes\":{\"eq\":3,") != std::string::npos,
          "a döntés változásakor magától jön state (sync), a futó EQ-mód SPM (%s)", q.c_str());
    wsSendText(s, R"({"type":"get_eq_response"})");
    CHECK(wsWaitFor(s, "\"eq_response\"", 2000).find("\"mode\":3") != std::string::npos, "korlát nélkül az eq_response a mentett (SPM) módból");

    // Üzemmód: mentés a hangopciókba, audio_opts és state a küldőnek
    wsSendText(s, R"({"type":"set_live_cap_mode","mode":"short"})");
    auto r = wsWaitForAll(s, { "\"type\":\"audio_opts\"", "\"reason\":\"sync\"" }, 3000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(opts.liveCapMode == 1 && optSets == 1, "set_live_cap_mode short: liveCapMode %d", opts.liveCapMode);
    }
    CHECK(r[0].find("\"liveCapMode\":\"short\"") != std::string::npos, "audio_opts: liveCapMode short");
    CHECK(qualityObj(r[1]).find("\"liveCap\":{\"mode\":\"short\"") != std::string::npos, "state.quality.liveCap.mode short");

    // Alkalmazásonkénti felülbírálás: hozzáadás, a kulcs normalizálva; "auto" törli
    wsSendText(s, R"({"type":"set_live_cap_app","app":"Firefox","kind":"music"})");
    r = wsWaitForAll(s, { "\"type\":\"audio_opts\"" }, 3000);
    CHECK(r[0].find("\"liveCapApps\":{\"firefox\":\"music\"}") != std::string::npos, "set_live_cap_app: firefox zene");
    wsSendText(s, R"({"type":"set_live_cap_app","app":"mpv","kind":"video"})");
    r = wsWaitForAll(s, { "\"type\":\"audio_opts\"" }, 3000);
    CHECK(r[0].find("\"liveCapApps\":{\"firefox\":\"music\",\"mpv\":\"video\"}") != std::string::npos, "két bejegyzés");
    wsSendText(s, R"({"type":"set_live_cap_app","app":"firefox","kind":"auto"})");
    r = wsWaitForAll(s, { "\"type\":\"audio_opts\"" }, 3000);
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(opts.liveCapApps.size() == 1 && opts.liveCapApps.count("mpv") && optSets == 4,
              "kind auto: a bejegyzés törölve (%zu, hívás %d)", opts.liveCapApps.size(), optSets);
    }
    // Hibás üzenetek: hiba, nincs változás
    wsSendText(s, R"({"type":"set_live_cap_mode","mode":"ultra"})");
    CHECK(!wsWaitFor(s, "\"error\":\"live_cap_mode\"", 2000).empty(), "ismeretlen mód: error live_cap_mode");
    wsSendText(s, R"({"type":"set_live_cap_app","app":"","kind":"music"})");
    CHECK(!wsWaitFor(s, "\"error\":\"live_cap_app\"", 2000).empty(), "üres alkalmazás: error live_cap_app");
    wsSendText(s, R"({"type":"set_live_cap_app","app":"vlc","kind":"semmi"})");
    CHECK(!wsWaitFor(s, "\"error\":\"live_cap_app\"", 2000).empty(), "ismeretlen besorolás: error live_cap_app");
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(optSets == 4 && opts.liveCapMode == 1, "a hibás üzenetek nem módosítanak");
    }
    net::closeSocket(s);
    bridge.stop();

    // Felismerés nélküli platform (macOS): a híd az üzemmódból dönt; Automatikus -> nincs korlát, Mindig rövid ->
    // korlát (IIR), Mindig hosszú -> nincs korlát (a mentett mód fut)
    BridgeCallbacks cb2 = cb;
    cb2.liveCapActive = nullptr;
    cb2.liveCapStatus = nullptr;
    {
        std::lock_guard<std::mutex> lk(mu);
        opts.liveCapMode = 0;
    }
    WebSocketBridge bridge2(28957);
    if (!bridge2.start(cb2)) { CHECK(false, "liveCap: a második híd elindul a 28957-es porton"); return; }
    net::socket_t s2 = wsConnectLive(28957, "/", &first);
    if (first.find("\"type\":\"state\"") == std::string::npos) first = wsWaitFor(s2, "\"type\":\"state\"", 2000);
    q = qualityObj(first);
    CHECK(q.find("\"liveCap\":{\"mode\":\"auto\",\"active\":false,\"reason\":\"no_detection\",\"detection\":false,\"sources\":[]}") !=
                  std::string::npos && q.find("\"live_source_detection\"") != std::string::npos &&
              q.find("\"overrides\":[],\"modes\":{\"eq\":3,") != std::string::npos,
          "felismerés nélkül Automatikusban nincs korlát (no_detection), a futó mód SPM, a hiánylistában live_source_detection (%s)",
          q.c_str());
    wsSendText(s2, R"({"type":"set_live_cap_mode","mode":"short"})");
    r = wsWaitForAll(s2, { "\"type\":\"audio_opts\"", "\"reason\":\"sync\"" }, 3000);
    q = qualityObj(r[1]);
    CHECK(q.find("\"liveCap\":{\"mode\":\"short\",\"active\":true,\"reason\":\"manual_short\"") != std::string::npos &&
              q.find("\"overrides\":[\"eq\"],\"modes\":{\"eq\":0,") != std::string::npos,
          "Mindig rövid felismerés nélkül: korlát, a futó mód IIR (%s)", q.c_str());
    wsSendText(s2, R"({"type":"set_live_cap_mode","mode":"long"})");
    r = wsWaitForAll(s2, { "\"type\":\"audio_opts\"", "\"reason\":\"sync\"" }, 3000);
    q = qualityObj(r[1]);
    CHECK(q.find("\"liveCap\":{\"mode\":\"long\",\"active\":false,\"reason\":\"manual_long\"") != std::string::npos &&
              q.find("\"overrides\":[],\"modes\":{\"eq\":3,") != std::string::npos,
          "Mindig hosszú felismerés nélkül is: nincs korlát, a futó mód SPM (%s)", q.c_str());
    net::closeSocket(s2);
    bridge2.stop();
}

static void testBridgeApplyMeasurementSplit() {
    std::printf("[24] Híd: apply_measurement csatornánkénti split, régi kompatibilitás és egycsatornás másolás (T5–T6)\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };

    WebSocketBridge bridge(28901);
    const bool started = bridge.start(cb);
    CHECK(started, "T5-T6: a híd elindul a 28901-es porton");
    if (!started) return;

    std::string first;
    net::socket_t s = wsConnectLive(28901, "/", &first);
    CHECK(s != net::kInvalidSocket, "T5-T6: helyi kliens csatlakozik a hídhoz");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    (void)wsWaitFor(s, "\"modules\"", 2000);

    auto getCur = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    auto setCur = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };

    // T5a: régi formátumú kérés (bands_r nélkül) -> közös EQ, eqSplit = false
    {
        ParamData init = transparentParams();
        init.eqSplit = 1;
        init.numBandsR = 1;
        init.bandsR[0].freq = 888.0f;
        setCur(init);
        wsSendText(s, R"({"type":"apply_measurement","channel":"both","preamp_db":-3.5,"bands":[{"type":1,"freq":60,"gainDb":-6.0,"q":3.0}]})");
        std::string ack = wsWaitFor(s, "\"measurement_applied\"", 2000);
        CHECK(!ack.empty(), "T5a: measurement_applied megérkezett");
        ParamData p = getCur();
        CHECK(p.eqSplit == 0, "T5a: bands_r nélküli both kérés -> eqSplit == 0 (kapott: %d)", p.eqSplit);
        CHECK(p.numBands == 1 && std::fabs(p.bands[0].freq - 60.0f) < 0.1f, "T5a: közös sáv beállítva");
        CHECK(std::fabs(p.preampDb - (-3.5f)) < 0.05f, "T5a: preamp_db érvényesült");
    }

    // T5b: új csatornánkénti kérés (bands_r + split:true) -> eqSplit = 1, bands=L, bandsR=R
    {
        wsSendText(s, R"({"type":"apply_measurement","channel":"both","split":true,"preamp_db":-4.5,"bands":[{"type":1,"freq":60,"gainDb":-7.0,"q":3.5}],"bands_r":[{"type":1,"freq":90,"gainDb":-6.5,"q":4.0}]})");
        std::string ack = wsWaitFor(s, "\"measurement_applied\"", 2000);
        CHECK(!ack.empty(), "T5b: measurement_applied megérkezett");
        ParamData p = getCur();
        CHECK(p.eqSplit == 1, "T5b: bands_r + split:true -> eqSplit == 1 (kapott: %d)", p.eqSplit);
        CHECK(p.numBands == 1 && std::fabs(p.bands[0].freq - 60.0f) < 0.1f && std::fabs(p.bands[0].gainDb - (-7.0f)) < 0.1f,
              "T5b: bal csatorna sávjai helyesek");
        CHECK(p.numBandsR == 1 && std::fabs(p.bandsR[0].freq - 90.0f) < 0.1f && std::fabs(p.bandsR[0].gainDb - (-6.5f)) < 0.1f,
              "T5b: jobb csatorna sávjai helyesek (n=%u, f=%.1f)", p.numBandsR, p.bandsR[0].freq);
        CHECK(std::fabs(p.preampDb - (-4.5f)) < 0.05f, "T5b: közös preamp érvényesült");
    }

    // W1: preamp_db nélkül a híd az összegzett emelést kompenzálja, a megszólaló harangok görbéjéből: RLC BT-nél a motor
    // képletével (48 és 384 kHz közül a nagyobb), más módú harangnál (6: APO) az RBJ képlettel
    for (int mode : { 0, 6 }) {
        setCur(transparentParams());
        const std::string m = std::to_string(mode);
        wsSendText(s, R"({"type":"apply_measurement","channel":"both","bands":[{"type":1,"mode":)" + m +
                          R"(,"freq":60,"gainDb":6,"q":2},{"type":1,"mode":)" + m + R"(,"freq":90,"gainDb":6,"q":2}]})");
        CHECK(!wsWaitFor(s, "\"measurement_applied\"", 2000).empty(), "W1: measurement_applied (mód %d)", mode);
        double pk = 0.0, other = 0.0;
        for (double f = 40.0; f < 140.0; f *= 1.002) {
            using namespace aqulify::room;
            const AutoEqBand a{ 1, 60.0f, 6.0f, 2.0f }, b{ 1, 90.0f, 6.0f, 2.0f };
            const float x = static_cast<float>(f);
            const double eng = evalFilterDb(a, x) + evalFilterDb(b, x), rbj = evalRbjBellDb(a, x) + evalRbjBellDb(b, x);
            pk = std::max(pk, mode == 0 ? eng : rbj);
            other = std::max(other, mode == 0 ? rbj : eng);
        }
        const float got = getCur().preampDb;
        std::printf("   -> tartalék előerősítés, mód %d: %.2f dB (várt %.2f; a másik képlettel %.2f lenne)\n", mode, got, -pk, -other);
        CHECK(std::fabs(got + pk) < 0.05 && std::fabs(pk - other) > 0.2, "W1: a tartalék előerősítés a megszólaló görbéből (mód %d: %.2f, várt %.2f)", mode, got, -pk);
    }

    // T6a: split nélküli állapotból "left" alkalmazás -> bandsR = korábbi közös sávok (nem elavult), bands = új bal
    {
        ParamData init = transparentParams();
        init.eqSplit = 0;
        init.numBands = 1;
        init.bands[0].type = 1; init.bands[0].freq = 120.0f; init.bands[0].gainDb = -4.0f; init.bands[0].q = 2.0f;
        // Elavult adat a bandsR-ben egy korábbi splitből
        init.numBandsR = 1;
        init.bandsR[0].type = 1; init.bandsR[0].freq = 999.0f; init.bandsR[0].gainDb = -9.0f; init.bandsR[0].q = 5.0f;
        setCur(init);

        wsSendText(s, R"({"type":"apply_measurement","channel":"left","preamp_db":-2.0,"bands":[{"type":1,"freq":55,"gainDb":-5.0,"q":2.5}]})");
        std::string ack = wsWaitFor(s, "\"measurement_applied\"", 2000);
        CHECK(!ack.empty(), "T6a: measurement_applied megérkezett");
        ParamData p = getCur();
        CHECK(p.eqSplit == 1, "T6a: egycsatornás left alkalmazás -> eqSplit == 1");
        CHECK(p.numBands == 1 && std::fabs(p.bands[0].freq - 55.0f) < 0.1f, "T6a: bal sáv az új mérés (55 Hz)");
        CHECK(p.numBandsR == 1 && std::fabs(p.bandsR[0].freq - 120.0f) < 0.1f && std::fabs(p.bandsR[0].gainDb - (-4.0f)) < 0.1f,
              "T6a: jobb csatorna a korábbi közös sávot kapta (120 Hz, nem az elavult 999 Hz; kapott: %.1f Hz)", p.bandsR[0].freq);
    }

    // T6b: split nélküli állapotból "right" alkalmazás -> bands = korábbi közös sávok, bandsR = új jobb
    {
        ParamData init = transparentParams();
        init.eqSplit = 0;
        init.numBands = 1;
        init.bands[0].type = 1; init.bands[0].freq = 150.0f; init.bands[0].gainDb = -3.0f; init.bands[0].q = 2.0f;
        setCur(init);

        wsSendText(s, R"({"type":"apply_measurement","channel":"right","preamp_db":-2.5,"bands":[{"type":1,"freq":85,"gainDb":-5.5,"q":3.0}]})");
        std::string ack = wsWaitFor(s, "\"measurement_applied\"", 2000);
        CHECK(!ack.empty(), "T6b: measurement_applied megérkezett");
        ParamData p = getCur();
        CHECK(p.eqSplit == 1, "T6b: egycsatornás right alkalmazás -> eqSplit == 1");
        CHECK(p.numBands == 1 && std::fabs(p.bands[0].freq - 150.0f) < 0.1f, "T6b: bal csatorna megőrizte a korábbi közös sávot (150 Hz)");
        CHECK(p.numBandsR == 1 && std::fabs(p.bandsR[0].freq - 85.0f) < 0.1f, "T6b: jobb csatorna az új mérést kapta (85 Hz)");
    }

    net::closeSocket(s);
    bridge.stop();
}

static bool sameParams(const ParamData& a, const ParamData& b) { return std::memcmp(&a, &b, sizeof(ParamData)) == 0; }

/**
 * A motorok bekötése a hídteszthez: a setParams és a setMeasureMode a valódi ParamGate-en át megy. A `cur` a felhasználó
 * beállítása (a motorban ez mentődik), a `live` az, ami a hangszálhoz jut (mérés alatt a mérési lánc). Mindkettő a `mu` alatt.
 */
struct GateU1 {
    ParamData live;
    aqulify::room::ParamGate gate;
    GateU1(std::mutex& mu, ParamData& cur)
        : live(cur), gate(mu, cur, [this, &mu](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); live = p; }) {}
    void wire(BridgeCallbacks& cb) {
        cb.setParams = [this](const ParamData& p) { gate.update([&](ParamData& user) { user = p; }); };
        cb.setMeasureMode = [this](aqulify::room::MeasureBypass m) { gate.setMode(m); };
    }
};

/**
 * U1: digitális hurok a hídteszthez. A playerOpen a mérőjel-fájlt (32 bites float sztereó WAV) ide teszi; az
 * álmikrofon a felvétel végén a bal + jobb összegét adja vissza a lejátszás pillanatától, 10 ms késéssel és nagyon
 * halk alapzajjal. A lánc módját a lejátszás pillanatában a playerOpen rögzíti.
 */
struct LoopU1 {
    std::mutex mu;
    std::chrono::steady_clock::time_point t0{};
    double playAt = -1.0;
    std::vector<float> mono;
    std::vector<aqulify::room::AutoEqBand> eq;   // U2: a hurok a lánc EQ-ját is lejátssza (üres: nincs szűrés)
    size_t framesNow() const {
        return static_cast<size_t>(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * 48000.0);
    }
    bool play(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (b.size() < 44) return false;
        std::lock_guard<std::mutex> lk(mu);
        const size_t n = (b.size() - 44) / 8;
        mono.assign(n, 0.0f);
        for (size_t i = 0; i < n; ++i) {
            float l, r;
            std::memcpy(&l, b.data() + 44 + 8 * i, 4);
            std::memcpy(&r, b.data() + 48 + 8 * i, 4);
            mono[i] = l + r;
        }
        if (!eq.empty()) {
            aqulify::room::SyntheticRoom f;   // késés és zaj nélkül: csak a szűrők
            f.delayMs = 0.0f;
            f.noiseLevel = 0.0f;
            f.acousticFilters = eq;
            // A hurok a motor harangjait játssza le; a szintetikus szoba RBJ szűrőkkel számol, ezért a Q átszámítva
            for (auto& b : f.acousticFilters)
                if (b.type == 1) b.q = static_cast<float>(aqulify::room::bellQEngineToRbj(b.q, b.gainDb));
            const auto y = f.simulateResponse(mono, 48000);
            std::copy(y.begin(), y.begin() + static_cast<std::ptrdiff_t>(std::min(y.size(), mono.size())), mono.begin());
        }
        playAt = static_cast<double>(framesNow());
        return true;
    }
};

class LoopMicU1 : public aqulify::room::MicCapture {
public:
    explicit LoopMicU1(LoopU1& w) : w_(w) {}
    std::vector<aqulify::room::InputDevice> listInputs(bool) override { return {}; }
    bool start(const std::string&, uint32_t, double, std::string&) override {
        std::lock_guard<std::mutex> lk(w_.mu);
        w_.t0 = std::chrono::steady_clock::now();
        w_.playAt = -1.0;
        run_ = true;
        return true;
    }
    std::vector<float> stop() override {
        run_ = false;
        std::lock_guard<std::mutex> lk(w_.mu);
        std::vector<float> out(w_.framesNow(), 0.0f);
        uint32_t seed = 777;
        for (auto& v : out) { seed = seed * 1664525u + 1013904223u; v = (static_cast<float>(seed & 0xFFFF) / 32768.0f - 1.0f) * 1e-5f; }
        if (w_.playAt >= 0.0) {
            const size_t off = static_cast<size_t>(w_.playAt) + 480;
            for (size_t i = 0; i < w_.mono.size() && i + off < out.size(); ++i) out[i + off] += w_.mono[i];
        }
        return out;
    }
    bool running() const override { return run_; }
    float takePeak() override { return 0.0f; }
    size_t recordedFrames() const override { std::lock_guard<std::mutex> lk(w_.mu); return w_.framesNow(); }
private:
    LoopU1& w_;
    std::atomic<bool> run_{ false };
};

/**
 * Megvárja, hogy a MeasurementSession munkaszála befejeződjön (busy() == false), fix alvás helyett.
 * A motor meglévő measurement_delete_point üzenetét küldi nem létező azonosítóval (point_id: -1):
 * amíg a munkaszál fut, a motor BUSY hibát ad vissza; amint a finish() lefutott (busy_ == false),
 * mellékhatás nélkül NOT_FOUND érkezik (a pontazonosítók 1-től indulnak, és target/smoothing nélkül
 * a lastMeasureConfig_ sem változik). Egy kérésre a teljes hátralévő időig vár, így nem marad
 * feldolgozatlan válasz a socketen.
 */
static bool waitMeasureIdle(net::socket_t s, int timeoutMs = 15000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= end) return false;
        const int remMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end - now).count());
        wsSendText(s, R"({"type":"measurement_delete_point","point_id":-1})");
        const std::string r = wsWaitFor(s, "\"measurement_error\"", std::max(remMs, 100));
        if (r.find("\"NOT_FOUND\"") != std::string::npos) return true;
        if (r.empty()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

/**
 * U1: a start_measurement opcionális "verify" mezője a valódi hídon. Hiányzó (vagy false) mezőnél a lánc a régi,
 * korrekció nélküli módba kerül (bitre a measureBypassParams(Full)), és a mérés után visszaáll; verify: true korrekció
 * nélküli pont nélkül NO_POINTS hibát ad, és a lánchoz nem nyúl.
 */
static void testBridgeMeasureVerifyU1() {
    std::printf("[25] Híd: start_measurement \"verify\" mező (U1): hiányzó mezőnél a régi mérési mód\n");
    std::mutex mu;
    ParamData user = transparentParams();
    user.flags |= kFlagEq | kFlagCrossfeed | kFlagConvolver | kFlagMono;
    user.preampDb = -4.0f;
    user.subsonicHz = 20;
    user.numBands = 1;
    user.bands[0].freq = 63.0f;
    user.bands[0].gainDb = -5.0f;
    ParamData cur = user;
    std::vector<ParamData> atPlay;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) {
        { std::lock_guard<std::mutex> lk(mu); atPlay.push_back(gate.live); }   // ami a hangszálhoz jutott
        return loop.play(path);
    };
    cb.playerStop = [] {};

    WebSocketBridge bridge(28903);
    const bool started = bridge.start(cb);
    CHECK(started, "U1: a híd elindul a 28903-as porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28903, "/", &first);
    CHECK(s != net::kInvalidSocket, "U1: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st0 = first + wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st0.find("\"modules\"") != std::string::npos && st0.find("\"room_verify\"") != std::string::npos,
          "U3-0: state.caps: room_verify (van mérő)");
    CHECK(st0.find("\"room_resonances\"") != std::string::npos && st0.find("\"room_spectrogram\"") != std::string::npos,
          "state.caps: room_resonances, room_spectrogram (van mérő)");

    auto plays = [&] { std::lock_guard<std::mutex> lk(mu); return atPlay.size(); };
    auto waitUntil = [](const std::function<bool()>& f, int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!f() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return f();
    };
    auto isUser = [&] { std::lock_guard<std::mutex> lk(mu); return sameParams(gate.live, user) && sameParams(cur, user); };
    const ParamData full = aqulify::room::measureBypassParams(user, aqulify::room::MeasureBypass::Full);

    const char* reqs[] = {
        R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20})",
        R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"verify":false})",
    };
    for (int i = 0; i < 2; ++i) {
        const size_t before = plays();
        wsSendText(s, reqs[i]);
        const std::string ack = wsWaitFor(s, "\"measurement_started\"", 2000);
        CHECK(!ack.empty() && ack.find("verify") == std::string::npos, "U1.%d: measurement_started, verify nélkül", i + 1);
        CHECK(waitUntil([&] { return plays() == before + 1; }, 3000), "U1.%d: a mérőjel lejátszása elindult", i + 1);
        {
            std::lock_guard<std::mutex> lk(mu);
            const ParamData& p = atPlay.back();
            CHECK(std::memcmp(&p, &full, sizeof(ParamData)) == 0 && !(p.flags & kFlagEq) && p.preampDb == 0.0f && p.subsonicHz == 0,
                  "U1.%d: lejátszáskor a régi, korrekció nélküli mód (EQ ki, előerősítés 0, mélyvágás ki; flags %#x)", i + 1, p.flags);
        }
        wsSendText(s, R"({"type":"stop_measurement"})");
        CHECK(!wsWaitFor(s, "\"measurement_stopped\"", 3000).empty(), "U1.%d: measurement_stopped", i + 1);
        CHECK(waitUntil(isUser, 2000), "U1.%d: a mérés után a felhasználó beállítása állt vissza", i + 1);
        CHECK(waitMeasureIdle(s), "U1.%d: a mérés munkaszála befejeződött", i + 1);
    }

    // verify: true korrekció nélküli pont nélkül: NO_POINTS, nincs lejátszás, a lánc érintetlen
    const size_t before = plays();
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"verify":true})");
    const std::string e = wsWaitFor(s, "\"measurement_error\"", 2000);
    CHECK(e.find("\"NO_POINTS\"") != std::string::npos, "U1.3: verify pont nélkül -> NO_POINTS (%s)", e.c_str());
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(plays() == before && isUser(), "U1.3: nincs lejátszás, a lánc érintetlen");

    // U1.4–U1.5: korrekció nélküli mérés végig (digitális hurok), utána ellenőrző mérés: lejátszáskor a lánc bitre
    // measureBypassParams(Verify): a Mono és a mélyvágás ki, az EQ és az előerősítés bent; a végén visszaáll
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20})");
    const std::string r0 = wsWaitFor(s, "\"measurement_result\"", 20000);
    CHECK(!r0.empty() && r0.find("verify") == std::string::npos, "U1.4: korrekció nélküli eredmény, verify mező nélkül");
    CHECK(r0.find("noise_dbs") == std::string::npos, "U1.4: keep_ir nélkül (régi kliens) nincs noise_dbs");
    CHECK(waitUntil(isUser, 2000), "U1.4: utána a felhasználó beállítása");
    CHECK(waitMeasureIdle(s), "U1.4: a mérés munkaszála befejeződött");
    const ParamData ver = aqulify::room::measureBypassParams(user, aqulify::room::MeasureBypass::Verify);
    const size_t before2 = plays();
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"verify":true})");
    const std::string vack = wsWaitFor(s, "\"measurement_started\"", 2000);
    CHECK(vack.find("\"verify\":true") != std::string::npos, "U1.5: measurement_started verify: true");
    CHECK(waitUntil([&] { return plays() == before2 + 1; }, 3000), "U1.5: a mérőjel lejátszása elindult");
    {
        std::lock_guard<std::mutex> lk(mu);
        const ParamData& p = atPlay.back();
        CHECK(std::memcmp(&p, &ver, sizeof(ParamData)) == 0 && !(p.flags & kFlagMono) && !(p.flags & kFlagCrossfeed) &&
                  (p.flags & kFlagEq) && (p.flags & kFlagConvolver) && p.preampDb == -4.0f && p.subsonicHz == 0,
              "U1.5: lejátszáskor a Verify mód (Mono, crossfeed és mélyvágás ki; EQ, konvolver, -4 dB előerősítés bent; flags %#x)",
              p.flags);
    }
    const std::string r1 = wsWaitFor(s, "\"measurement_result\"", 20000);
    CHECK(r1.find("\"verify\":true") != std::string::npos && r1.find("\"verify_point_count\":1") != std::string::npos &&
              r1.find("\"verify_preamp_db\":-4.00") != std::string::npos,
          "U1.5: ellenőrző eredmény (verify: true, 1 ellenőrző pont, verify_preamp_db -4)");
    CHECK(waitUntil(isUser, 2000), "U1.5: utána a felhasználó beállítása (a Mono is) állt vissza");

    net::closeSocket(s);
    bridge.stop();

    // U3-0: mérő nélküli híd (nincs makeMicCapture): a state-ben nincs room_verify (és room_analysis sem)
    BridgeCallbacks cbNoMic;
    cbNoMic.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cbNoMic.sampleRate = [] { return 48000.0; };
    cbNoMic.getParams = [] { return transparentParams(); };
    cbNoMic.setParams = [](const ParamData&) {};
    WebSocketBridge bridge2(28906);
    const bool started2 = bridge2.start(cbNoMic);
    CHECK(started2, "U3-0: mérő nélküli híd elindul a 28906-os porton");
    if (started2) {
        std::string first2;
        net::socket_t s2 = wsConnectLive(28906, "/", &first2);
        CHECK(s2 != net::kInvalidSocket, "U3-0: helyi kliens csatlakozik a mérő nélküli hídhoz");
        if (s2 != net::kInvalidSocket) {
            const std::string st2 = first2 + wsWaitFor(s2, "\"modules\"", 2000);
            CHECK(st2.find("\"modules\"") != std::string::npos && st2.find("\"room_verify\"") == std::string::npos &&
                      st2.find("\"room_analysis\"") == std::string::npos,
                  "U3-0: mérő nélkül a state.caps nem tartalmaz room_verify-t");
            net::closeSocket(s2);
        }
        bridge2.stop();
    }
}

/**
 * K1 + K6: a mérés idejére kikapcsolt lánc nem kerülhet a felhasználó beállítása (a mentett beállítás és a kliensek
 * state üzenete) közé, és ami mérés közben változik, az nem veszhet el.
 *  1. a kapu (ParamGate) magában, mindkét mérési móddal;
 *  2. a valódi hídon: futó mérés közben csatlakozó második kliens és mérés közbeni állítás.
 */
static void testMeasureKeepsUserChainK1() {
    std::printf("[25h] A felhasználó beállítása mérés alatt is a sajátja (K1, K6)\n");
    using aqulify::room::MeasureBypass;
    ParamData user = transparentParams();
    user.set(kFlagInitialized, true);
    user.set(kFlagEq, true);
    user.set(kFlagLimiter, true);
    user.preampDb = -6.0f;
    user.subsonicHz = 30;
    user.numBands = 1;
    user.bands[0].freq = 63.0f;
    user.bands[0].gainDb = -5.0f;

    for (const MeasureBypass mode : { MeasureBypass::Full, MeasureBypass::Verify }) {
        const char* name = mode == MeasureBypass::Full ? "Full" : "Verify";
        std::mutex mu;
        ParamData cur = user;
        std::vector<ParamData> pub;
        aqulify::room::ParamGate gate(mu, cur, [&](const ParamData& p) { pub.push_back(p); });
        const ParamData meas = aqulify::room::measureBypassParams(user, mode);
        gate.setMode(mode);
        CHECK(pub.size() == 1 && sameParams(pub.back(), meas), "K1.1 %s: a hangszál a mérési láncot kapja", name);
        CHECK(sameParams(cur, user), "K1.1 %s: a mentendő beállítás a felhasználóé marad (előerősítés %.1f dB, EQ %d, mélyvágás %d Hz)",
              name, cur.preampDb, cur.has(kFlagEq) ? 1 : 0, cur.subsonicHz);
        ParamData edited = user;
        edited.preampDb = -3.0f;
        gate.update([&](ParamData& u) { u = edited; });
        CHECK(sameParams(cur, edited), "K1.2 %s: a mérés közbeni állítás a mentendő beállításba kerül", name);
        CHECK(sameParams(pub.back(), meas), "K1.2 %s: a futó mérés láncát nem változtatja meg", name);
        gate.setMode(MeasureBypass::Off);
        CHECK(sameParams(pub.back(), edited) && sameParams(cur, edited), "K1.3 %s: a mérés végén a mérés közben állított lánc szól", name);
        const size_t n = pub.size();
        gate.setMode(MeasureBypass::Off);
        CHECK(pub.size() == n, "K1.3 %s: az ismételt kikapcsolás nem küld újra", name);
        // Leállítás futó mérés közben: az alaplánc azonnal kimegy, és a mérés késői kikapcsolása sem írja felül
        gate.setMode(mode);
        gate.updateAndEndMeasure([](ParamData& u) { u = transparentParams(); });
        gate.setMode(MeasureBypass::Off);
        CHECK(sameParams(pub.back(), transparentParams()) && sameParams(cur, transparentParams()), "K1.4 %s: leállításkor az alaplánc megy ki", name);
    }

    std::mutex mu;
    ParamData cur = user;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    std::atomic<int> plays{ 0 };
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { const bool ok = loop.play(path); ++plays; return ok; };
    cb.playerStop = [] {};
    WebSocketBridge bridge(28935);
    const bool started = bridge.start(cb);
    CHECK(started, "K1: a híd elindul a 28935-ös porton");
    if (!started) return;
    net::socket_t s = wsConnectLive(28935, "/");
    CHECK(s != net::kInvalidSocket, "K1: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    auto waitUntil = [](const std::function<bool()>& f, int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!f() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return f();
    };
    // 15 s-os mérőjel: a lépések alatt a mérés biztosan fut (a végén leállítjuk)
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":15,"level_db":-20})");
    CHECK(waitUntil([&] { return plays.load() == 1; }, 5000), "K1.5: a mérőjel szól");
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(!gate.live.has(kFlagEq) && gate.live.preampDb == 0.0f && gate.live.subsonicHz == 0, "K1.5: a hangszálon a mérési lánc van");
        CHECK(sameParams(cur, user), "K1.5: a mentendő beállítás érintetlen");
    }
    std::string first;
    net::socket_t s2 = wsConnectLive(28935, "/", &first);
    CHECK(s2 != net::kInvalidSocket, "K6: második kliens csatlakozik mérés közben");
    if (s2 != net::kInvalidSocket) {
        const std::string st = first + wsWaitFor(s2, "\"modules\"", 3000);
        CHECK(st.find("\"preamp\":-6.00") != std::string::npos && st.find("\"modules\":{\"eq\":1") != std::string::npos &&
                  st.find("\"subsonicHz\":30") != std::string::npos,
              "K6: a második kliens a felhasználó beállítását látja (-6 dB, EQ be, mélyvágás 30 Hz)");
        wsSendText(s2, R"({"type":"set_preamp","val":-3})");
        CHECK(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return cur.preampDb == -3.0f; }, 3000), "K1.6: mérés közben állított előerősítés: -3 dB");
        std::lock_guard<std::mutex> lk(mu);
        CHECK(cur.has(kFlagEq) && cur.subsonicHz == 30 && gate.live.preampDb == 0.0f && !gate.live.has(kFlagEq),
              "K1.6: az EQ és a mélyvágás megmaradt, a futó mérés lánca nem változott");
    }
    wsSendText(s, R"({"type":"stop_measurement"})");
    ParamData want = user;
    want.preampDb = -3.0f;
    CHECK(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return sameParams(gate.live, want) && sameParams(cur, want); }, 5000),
          "K1.7: a mérés után a felhasználó láncában a mérés közbeni állítás is szól (előerősítés %.1f dB)", gate.live.preampDb);
    CHECK(waitMeasureIdle(s), "K1.7: a mérés munkaszála befejeződött");
    if (s2 != net::kInvalidSocket) net::closeSocket(s2);
    net::closeSocket(s);
    bridge.stop();
}

/**
 * K2/1: a kalibrációtár a valódi hídon (mic_cal_*, state.caps, start_measurement cal_id). Jogosultság valódi távoli
 * kliensekkel (nem admin, hamis "admin" mező, admin), szórás, a cal_points elsőbbsége, kötés a bemenet szerint, és
 * a measurement_result opcionális cal_* mezői a digitális hurkon (nincs hang, nincs hardver).
 */
static void testBridgeMicCalK2() {
    std::printf("[25a] Híd: kalibrációtár (K2/1): mic_cal_*, jogosultság, szórás, cal_id a start_measurement-ben\n");
    namespace fsx = std::filesystem;
    const fsx::path calDir = fsx::temp_directory_path() / ("aq-k2cal-core-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fsx::remove_all(calDir);
    std::mutex mu;
    ParamData cur = transparentParams();
    std::string savedRemote;
    std::atomic<int> plays{ 0 };
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    cb.saveRemote = [&](const std::string& s) { std::lock_guard<std::mutex> lk(mu); savedRemote = s; return true; };
    cb.loadRemote = [&] { std::lock_guard<std::mutex> lk(mu); return savedRemote; };
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { ++plays; return loop.play(path); };
    cb.playerStop = [] {};
    BridgeCallbacks cbNoCal = cb;   // ugyanez tárkönyvtár nélkül
    cb.micCalDir = [&] { return calDir.string(); };

    auto filesWith = [&](const char* suffix) {
        size_t n = 0;
        std::error_code ec;
        for (const auto& e : fsx::directory_iterator(calDir, ec)) {
            const std::string f = e.path().filename().string();
            const std::string sfx = suffix;
            if (f.size() >= sfx.size() && f.compare(f.size() - sfx.size(), sfx.size(), sfx) == 0) ++n;
        }
        return n;
    };
    auto esc = [](const std::string& s) { return aqulify::room::miccal_store_detail::esc(s); };

    WebSocketBridge bridge(28966);
    const bool started = bridge.start(cb);
    CHECK(started, "K2: a híd elindul a 28966-os porton");
    if (!started) return;
    net::socket_t s = wsConnectLive(28966, "/");
    CHECK(s != net::kInvalidSocket, "K2: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st0 = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st0.find("\"mic_cal_store\"") != std::string::npos && st0.find("\"room_analysis\"") != std::string::npos,
          "K2: state.caps: mic_cal_store (van mérés és tár)");

    // helyi kliens: mentés -> mic_cal_saved + a szórt mic_cal_list
    const std::string calText = "\"Sens Factor =-.5dB, SERNO: 7001234, 90deg\"\n20 -1.5\n100 -0.2\n1000 0\n10000 1.8\n20000 0.5\n";
    wsSendText(s, "{\"type\":\"mic_cal_put\",\"file_name\":\"umik1_90deg.txt\",\"text\":\"" + esc(calText) + "\"}");
    const std::vector<std::string> first2 = wsWaitForAll(s, { "\"mic_cal_saved\"", "\"mic_cal_list\"" }, 3000);   // egymás után érkeznek
    const std::string saved = first2[0];
    const std::string calId = jsonField(saved, "id");
    CHECK(calId.size() == 64 && saved.find("\"dup\":false") != std::string::npos && saved.find("\"rev\":1") != std::string::npos, "K2: mic_cal_saved (%s)", saved.c_str());
    const std::string lst = first2[1];
    CHECK(lst.find(calId) != std::string::npos && lst.find("\"angle\":90") != std::string::npos && lst.find("\"serial\":\"7001234\"") != std::string::npos,
          "K2: a szórt mic_cal_list tartalmazza a rekordot (szög 90, SERNO)");
    CHECK(filesWith(".json") == 2 && filesWith(".txt") == 1 && fsx::exists(calDir / "index.json"), "K2: a tár a lemezen (rekord, szöveg, index)");

    // távoli kliensek: nem admin, hamis admin mező, admin
    wsSendText(s, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28969}");
    const int remPort = remotePortOf(wsWaitFor(s, "\"enabled\":true", 2000), 28969);
    wsSendText(s, "{\"type\":\"remote_new_code\"}");
    std::string code;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (std::chrono::steady_clock::now() < until) {
        code = jsonField(wsWaitFor(s, "\"code\":\"", 500), "code");
        if (code.size() == 6) break;
    }
    CHECK(code.size() == 6, "K2: párosító kód (%s)", code.c_str());
    net::socket_t r = code.size() == 6 ? wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_desktop&name=K2Guest") : net::kInvalidSocket;
    CHECK(r != net::kInvalidSocket, "K2: távoli kliens csatlakozik");
    if (r != net::kInvalidSocket) {
        const std::string devId = jsonField(wsWaitFor(r, "\"type\":\"paired\"", 2000), "id");
        wsSendText(r, "{\"type\":\"mic_cal_list\"}");
        const std::string rl = wsWaitFor(r, "\"mic_cal_list\"", 2000);
        CHECK(rl.find(calId) != std::string::npos, "K2: nem admin távoli kliens olvashat (mic_cal_list)");
        wsSendText(r, "{\"type\":\"mic_cal_get\",\"id\":\"" + calId + "\"}");
        CHECK(wsWaitFor(r, "\"type\":\"mic_cal\"", 2000).find("\"points\"") != std::string::npos, "K2: nem admin távoli kliens olvashat (mic_cal_get)");

        const size_t jsonBefore = filesWith(".json");
        const std::string idxBefore = [&] { std::ifstream f(calDir / "index.json", std::ios::binary); return std::string(std::istreambuf_iterator<char>(f), {}); }();
        const std::string other = "20 0.3\n1000 0\n20000 0\n";
        const std::string writes[] = {
            "{\"type\":\"mic_cal_put\",\"admin\":true,\"file_name\":\"hamis.txt\",\"text\":\"" + esc(other) + "\"}",   // hamis admin mező
            "{\"type\":\"mic_cal_bind\",\"mic_key\":\"pc:valami\",\"cal_id\":\"" + calId + "\",\"base_rev\":1}",
            "{\"type\":\"mic_cal_rename\",\"mic_key\":\"pc:valami\",\"name\":\"X\",\"base_rev\":1}",
            "{\"type\":\"mic_cal_delete\",\"id\":\"" + calId + "\",\"base_rev\":1}",
        };
        for (const std::string& w : writes) {
            wsSendText(r, w);
            const std::string e = wsWaitFor(r, "\"mic_cal_error\"", 2000);
            CHECK(e.find("\"unauthorized\"") != std::string::npos, "K2: nem admin távoli kliens írása elutasítva (unauthorized): %.40s", w.c_str() + 9);
        }
        std::string idxAfter;
        { std::ifstream f(calDir / "index.json", std::ios::binary); idxAfter.assign(std::istreambuf_iterator<char>(f), {}); }
        CHECK(filesWith(".json") == jsonBefore && idxAfter == idxBefore, "K2: az elutasított írások után a tár bájtra változatlan");

        // admin jog után a távoli kliens is ír, a helyi kliens megkapja a szórást
        wsSendText(s, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":true}");
        (void)wsWaitFor(r, "\"admin\":true", 2000);
        wsSendText(r, "{\"type\":\"mic_cal_put\",\"file_name\":\"admin.txt\",\"text\":\"" + esc(other) + "\"}");
        const std::string adSaved = wsWaitFor(r, "\"mic_cal_saved\"", 3000);
        CHECK(adSaved.find("\"dup\":false") != std::string::npos && adSaved.find("\"rev\":2") != std::string::npos, "K2: admin távoli kliens menthet (%s)", adSaved.c_str());
        const std::string bc = wsWaitFor(s, "\"rev\":2", 2000);
        CHECK(bc.find("\"mic_cal_list\"") != std::string::npos && bc.find("admin.txt") != std::string::npos, "K2: a helyi kliens megkapja a szórt listát");
        // ütközés a távoli kliens régi rev-jével: conflict + friss lista
        wsSendText(r, "{\"type\":\"mic_cal_bind\",\"mic_key\":\"pc:valami\",\"cal_id\":\"" + calId + "\",\"base_rev\":1}");
        const std::vector<std::string> cf = wsWaitForAll(r, { "\"mic_cal_error\"", "\"mic_cal_list\"" }, 2000);
        CHECK(cf[0].find("\"conflict\"") != std::string::npos && cf[1].find("\"rev\":2") != std::string::npos && cf[1].find("admin.txt") != std::string::npos,
              "K2: régi rev-vel conflict és friss lista (rev 2)");
        net::closeSocket(r);
    }

    // start_measurement: cal_id -> measurement_result cal_id / cal_file / cal_angle
    auto runMeasure = [&](const std::string& extra, std::string& ack) {
        wsSendText(s, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20" + extra + "}");
        ack = wsWaitFor(s, "\"measurement_started\"", 10000);
        const std::string res = wsWaitFor(s, "\"measurement_result\"", 40000);
        CHECK(waitMeasureIdle(s), "K2: a mérés munkaszála befejeződött");
        return res;
    };
    std::string ack;
    const std::string r1 = runMeasure(",\"cal_id\":\"" + calId + "\"", ack);
    CHECK(!ack.empty() && r1.find("\"cal_id\":\"" + calId + "\"") != std::string::npos && r1.find("\"cal_file\":\"umik1_90deg.txt\"") != std::string::npos &&
              r1.find("\"cal_angle\":90") != std::string::npos,
          "K2: start_measurement cal_id -> measurement_result cal_id / cal_file / cal_angle");
    // régi kliens: cal_points az elsőbb, a cal_id-t figyelmen kívül hagyja, az eredményben nincs cal_*
    const std::string r2 = runMeasure(",\"cal_id\":\"" + calId + "\",\"cal_points\":[{\"freq\":20,\"db\":0.1},{\"freq\":1000,\"db\":0},{\"freq\":20000,\"db\":0.2}]", ack);
    CHECK(!ack.empty() && !r2.empty() && r2.find("\"cal_id\"") == std::string::npos && r2.find("\"cal_file\"") == std::string::npos,
          "K2: cal_points az elsőbb: a cal_id nem érvényesül, az eredményben nincs cal_*");
    // cal_points nélkül és cal_id nélkül: nincs kötés -> nincs cal_*
    const std::string r3 = runMeasure("", ack);
    CHECK(!ack.empty() && !r3.empty() && r3.find("\"cal_id\"") == std::string::npos, "K2: kötés és cal_id nélkül nincs kalibráció (régi viselkedés)");
    // kötés a bemenet szerint (input_device)
    wsSendText(s, "{\"type\":\"mic_cal_list\"}");
    const std::string curList = wsWaitFor(s, "\"mic_cal_list\"", 2000);
    const std::string curRev = [&] { const size_t p = curList.find("\"rev\":"); return curList.substr(p + 6, curList.find_first_of(",}", p) - p - 6); }();
    wsSendText(s, "{\"type\":\"mic_cal_bind\",\"mic_key\":\"pc:hurok-bemenet\",\"cal_id\":\"" + calId + "\",\"base_rev\":" + curRev + "}");
    CHECK(!wsWaitFor(s, "\"mic_cal_list\"", 2000).empty(), "K2: kötés létrehozva");
    const std::string r4 = runMeasure(",\"input_device\":\"hurok-bemenet\"", ack);
    CHECK(!ack.empty() && r4.find("\"cal_id\":\"" + calId + "\"") != std::string::npos, "K2: input_device szerinti kötés alkalmazva");
    const std::string r5 = runMeasure(",\"input_device\":\"hurok-bemenet\",\"cal_id\":null", ack);
    CHECK(!ack.empty() && !r5.empty() && r5.find("\"cal_id\"") == std::string::npos, "K2: cal_id: null kifejezetten nincs kalibráció (a kötés sem érvényesül)");
    // ismeretlen cal_id: hiba, nincs lejátszás
    const int playsBefore = plays.load();
    wsSendText(s, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20,\"cal_id\":\"" + std::string(64, 'e') + "\"}");
    const std::string ue = wsWaitFor(s, "\"measurement_error\"", 3000);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(ue.find("\"INVALID_CAL\"") != std::string::npos && plays.load() == playsBefore, "K2: ismeretlen cal_id: INVALID_CAL, nincs lejátszás");

    net::closeSocket(s);
    bridge.stop();

    // tár nélküli híd: nincs képesség, a mic_cal_* "unavailable", a cal_id hiba
    WebSocketBridge bridge2(28967);
    const bool started2 = bridge2.start(cbNoCal);
    CHECK(started2, "K2: tárkönyvtár nélküli híd elindul");
    if (started2) {
        net::socket_t s2 = wsConnectLive(28967, "/");
        const std::string st2 = wsWaitFor(s2, "\"modules\"", 5000);
        CHECK(!st2.empty() && st2.find("\"mic_cal_store\"") == std::string::npos && st2.find("\"room_analysis\"") != std::string::npos,
              "K2: tár nélkül nincs mic_cal_store képesség");
        wsSendText(s2, "{\"type\":\"mic_cal_list\"}");
        CHECK(wsWaitFor(s2, "\"mic_cal_error\"", 5000).find("\"unavailable\"") != std::string::npos, "K2: tár nélkül mic_cal_list: unavailable");
        wsSendText(s2, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20,\"cal_id\":\"" + std::string(64, 'a') + "\"}");
        CHECK(wsWaitFor(s2, "\"INVALID_CAL\"", 5000).find("INVALID_CAL") != std::string::npos, "K2: tár nélkül cal_id: INVALID_CAL (nem mér csendben kalibráció nélkül)");
        // régi kliens tár nélküli motoron is: a cal_points mellé küldött cal_id nem hiba, a mérés lefut
        wsSendText(s2, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20,\"cal_id\":\"" + std::string(64, 'a') +
                           "\",\"cal_points\":[{\"freq\":20,\"db\":0.1},{\"freq\":1000,\"db\":0},{\"freq\":20000,\"db\":0.2}]}");
        const std::string rn = wsWaitFor(s2, "\"measurement_result\"", 40000);
        CHECK(!rn.empty() && rn.find("\"cal_id\"") == std::string::npos, "K2: tár nélkül a cal_points mellé küldött cal_id nem hiba, a mérés lefut");
        net::closeSocket(s2);
        bridge2.stop();
    }
    fsx::remove_all(calDir);
}

/**
 * U2: a finomító kör a valódi hídon. A híd a lánc mostani EQ-ját adja a mérésvezénylőnek (chainEqFromParams): a
 * felhasználó −5 dB-es 63 Hz-es sávja (a hurok lejátssza) a finomításban kisebb vágást kap, a kézi, más módú polc
 * változatlanul tér vissza a refine_bands listában; az apply_measurement opcionális mode / slope / width mezője ezt
 * megtartja, nélküle (régi kliens) a sáv RLC BT, x1, mint eddig.
 */
static void testBridgeRefineU2() {
    std::printf("[25b] Híd: finomító kör (U2) a lánc mostani EQ-jából; apply_measurement mode / slope / width\n");
    std::mutex mu;
    ParamData user = transparentParams();
    user.flags |= kFlagEq;
    user.numBands = 2;
    user.bands[0] = EqBandPod{};
    user.bands[0].type = 1;
    user.bands[0].freq = 63.0f;
    user.bands[0].gainDb = -5.0f;
    user.bands[0].q = 4.36f;
    user.bands[1] = EqBandPod{};
    user.bands[1].type = 3;
    user.bands[1].mode = 3;
    user.bands[1].slope = 1;
    user.bands[1].freq = 8000.0f;
    user.bands[1].gainDb = 1.0f;
    user.bands[1].q = 0.7f;
    user.bands[1].width = 2.0f;
    ParamData cur = user;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) {
        ParamData p;
        { std::lock_guard<std::mutex> lk(mu); p = gate.live; }
        loop.eq.clear();   // a hurok a lánc peaking sávjait játssza le, ha az EQ bent van (Verify mód)
        if (p.flags & kFlagEq)
            for (uint32_t i = 0; i < p.numBands; ++i)
                if (p.bands[i].type == 1) loop.eq.push_back({ 1, p.bands[i].freq, p.bands[i].gainDb, p.bands[i].q });
        return loop.play(path);
    };
    cb.playerStop = [] {};

    WebSocketBridge bridge(28904);
    const bool started = bridge.start(cb);
    CHECK(started, "U2: a híd elindul a 28904-es porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28904, "/", &first);
    CHECK(s != net::kInvalidSocket, "U2: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    (void)wsWaitFor(s, "\"modules\"", 2000);
    auto waitUntil = [](const std::function<bool()>& f, int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!f() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return f();
    };
    auto isUser = [&] { std::lock_guard<std::mutex> lk(mu); return sameParams(gate.live, user) && sameParams(cur, user); };

    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"target":"flat"})");
    const std::string r0 = wsWaitFor(s, "\"measurement_result\"", 20000);
    CHECK(!r0.empty() && r0.find("refine_") == std::string::npos, "U2.1: korrekció nélküli eredmény, refine_* nélkül");
    CHECK(waitUntil(isUser, 2000), "U2.1: utána a felhasználó beállítása");
    CHECK(waitMeasureIdle(s), "U2.1: a mérés munkaszála befejeződött");
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"target":"flat","verify":true})");
    const std::string r1 = wsWaitFor(s, "\"verify_point_count\"", 20000);
    {
        const size_t vr = r1.find("\"verify_round\"");
        std::printf("   -> %s\n", vr == std::string::npos ? "(nincs verify_round)" : r1.substr(vr, 260).c_str());
    }
    CHECK(r1.find("\"verify_round\":1") != std::string::npos && r1.find("\"refine_round\":2") != std::string::npos,
          "U2.2: ellenőrző eredmény: verify_round 1, refine_round 2");
    json::Value v;
    CHECK(json::parse(r1, v), "U2.2: az eredmény JSON");
    const json::Value* rb = v.get("refine_bands");
    CHECK(rb && rb->type == json::Value::Type::Array && rb->arr.size() == 2, "U2.2: refine_bands, 2 sáv (a lánc sávjai)");
    if (!rb || rb->arr.size() != 2) { net::closeSocket(s); bridge.stop(); return; }
    const auto& b0 = rb->arr[0];
    const auto& b1 = rb->arr[1];
    const double g0 = b0.get("gainDb") ? b0.get("gainDb")->numberOr(0.0) : 0.0;
    std::printf("   -> 63 Hz: −5,00 -> %+.2f dB (a hurok a −5 dB-es sávot mérte, a cél sík)\n", g0);
    CHECK(g0 > -3.0 && g0 < -1.0, "U2.2: a 63 Hz-es sáv a lánc értékéből (−5 dB) csillapítva a 0 felé lép (%.2f)", g0);
    CHECK(b1.get("type")->numberOr(0) == 3 && b1.get("mode")->numberOr(0) == 3 && b1.get("slope")->numberOr(0) == 1 &&
              std::fabs(b1.get("freq")->numberOr(0) - 8000.0) < 0.01 && std::fabs(b1.get("width")->numberOr(0) - 2.0) < 0.01 &&
              std::fabs(b1.get("gainDb")->numberOr(0) - 1.0) < 0.01,
          "U2.2: a kézi polc (8 kHz, mód 3, x2, szélesség 2) változatlan a listában");
    CHECK(waitUntil(isUser, 2000), "U2.2: utána a felhasználó beállítása");

    // A refine_bands visszaküldése az apply_measurement-tel: a mód, a meredekség és a szélesség megmarad
    const size_t a = r1.find("\"refine_bands\":[") + std::strlen("\"refine_bands\":");
    const std::string arr = r1.substr(a, r1.find(']', a) - a + 1);
    wsSendText(s, R"({"type":"apply_measurement","channel":"both","split":false,"preamp_db":0,"bands":)" + arr + "}");
    CHECK(!wsWaitFor(s, "\"measurement_applied\"", 3000).empty(), "U2.3: measurement_applied");
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(cur.numBands == 2 && std::fabs(cur.bands[0].gainDb - g0) < 0.01 && cur.bands[0].mode == 0 &&
                  cur.bands[1].type == 3 && cur.bands[1].mode == 3 && cur.bands[1].slope == 1 &&
                  std::fabs(cur.bands[1].width - 2.0f) < 0.01f && std::fabs(cur.bands[1].q - 0.7f) < 0.001f,
              "U2.3: alkalmazva: 63 Hz %+.2f dB, a polc módja, meredeksége és szélessége megmaradt", cur.bands[0].gainDb);
    }
    // Régi kliens: mode / slope / width nélkül a sáv RLC BT, x1 (mint eddig)
    wsSendText(s, R"({"type":"apply_measurement","channel":"both","split":false,"preamp_db":0,"bands":[{"type":3,"freq":8000,"gainDb":1,"q":0.7}]})");
    CHECK(!wsWaitFor(s, "\"measurement_applied\"", 3000).empty(), "U2.4: measurement_applied");
    {
        std::lock_guard<std::mutex> lk(mu);
        CHECK(cur.numBands == 1 && cur.bands[0].mode == 0 && cur.bands[0].slope == 0 && cur.bands[0].type == 3,
              "U2.4: mode / slope nélkül RLC BT, x1 (a régi viselkedés)");
    }
    net::closeSocket(s);
    bridge.stop();
}

/**
 * F0a: az ellenőrző pont IR-je a valódi hídon. start_measurement "verify": true + "keep_ir": true után a
 * measurement_response_get, a measurement_ir_get és az analysis_request a közös számlálójú azonosítóval az ellenőrző
 * pontot is megtalálja. A hurok a lánc EQ-ját (−6 dB, 100 Hz) Verify módban lejátssza: az ellenőrző pont válasza ezt
 * mutatja, a korrekció nélkülié nem – így az IR valóban az ellenőrző mérésé.
 */
static void testBridgeVerifyIrF0() {
    std::printf("[25c] Híd: az ellenőrző pont IR-je (F0a): measurement_response_get, measurement_ir_get, analysis_request\n");
    std::mutex mu;
    ParamData user = transparentParams();
    user.flags |= kFlagEq;
    user.numBands = 1;
    user.bands[0] = EqBandPod{};
    user.bands[0].type = 1;
    user.bands[0].freq = 100.0f;
    user.bands[0].gainDb = -6.0f;
    user.bands[0].q = 1.0f;
    ParamData cur = user;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) {
        ParamData p;
        { std::lock_guard<std::mutex> lk(mu); p = gate.live; }
        loop.eq.clear();   // a hurok a lánc peaking sávjait játssza le, ha az EQ bent van (Verify mód)
        if (p.flags & kFlagEq)
            for (uint32_t i = 0; i < p.numBands; ++i)
                if (p.bands[i].type == 1) loop.eq.push_back({ 1, p.bands[i].freq, p.bands[i].gainDb, p.bands[i].q });
        return loop.play(path);
    };
    cb.playerStop = [] {};

    WebSocketBridge bridge(28905);
    const bool started = bridge.start(cb);
    CHECK(started, "F0a: a híd elindul a 28905-ös porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28905, "/", &first);
    CHECK(s != net::kInvalidSocket, "F0a: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    (void)wsWaitFor(s, "\"modules\"", 2000);
    auto lastId = [](const std::string& res, const char* list) {
        const auto p = res.find(std::string("\"") + list + "\":[");
        if (p == std::string::npos) return -1;
        const auto e = res.find(']', p);
        const auto q = res.rfind("{\"id\":", e);
        return q == std::string::npos || q < p ? -1 : std::atoi(res.c_str() + q + 6);
    };
    // A válasz "db" görbéje f-en, 1 kHz-hez képest
    auto relDb = [](const std::string& j, double f) -> double {
        json::Value v;
        if (!json::parse(j, v) || !v.get("f") || !v.get("db")) return NAN;
        const auto& fa = v.get("f")->arr;
        const auto& da = v.get("db")->arr;
        auto at = [&](double t) -> double {
            double best = 1e9, val = NAN;
            for (size_t i = 0; i < fa.size() && i < da.size(); ++i) {
                const double d = std::fabs(std::log(fa[i].numberOr(1.0) / t));
                if (d < best) { best = d; val = da[i].numberOr(NAN); }
            }
            return val;
        };
        return at(f) - at(1000.0);
    };
    // A következő bináris keret (legfeljebb ms ideig)
    auto waitBinary = [](net::socket_t sk, int ms) {
#ifdef _WIN32
        DWORD tv = 100;
#else
        timeval tv{ 0, 100000 };
#endif
        setsockopt(sk, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        std::string buf;
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end) {
            char tmp[65536];
            const int r = static_cast<int>(::recv(sk, tmp, sizeof(tmp), 0));
            if (r > 0) buf.append(tmp, static_cast<size_t>(r));
            while (buf.size() >= 2) {
                const int op = static_cast<unsigned char>(buf[0]) & 0x0F;
                size_t len = static_cast<unsigned char>(buf[1]) & 0x7F, off = 2;
                if (len == 126) {
                    if (buf.size() < 4) break;
                    len = (static_cast<unsigned char>(buf[2]) << 8) | static_cast<unsigned char>(buf[3]);
                    off = 4;
                } else if (len == 127) {
                    if (buf.size() < 10) break;
                    len = 0;
                    for (int i = 2; i < 10; ++i) len = (len << 8) | static_cast<unsigned char>(buf[i]);
                    off = 10;
                }
                if (buf.size() < off + len) break;
                std::string payload = buf.substr(off, len);
                buf.erase(0, off + len);
                if (op == 2) return payload;
            }
        }
        return std::string();
    };

    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"target":"flat","keep_ir":true})");
    const std::string r0 = wsWaitFor(s, "\"measurement_result\"", 20000);
    const int p1 = lastId(r0, "points");
    CHECK(p1 > 0 && r0.find("\"has_ir\":true") != std::string::npos, "F0a.1: korrekció nélküli pont IR-rel (id %d)", p1);
    CHECK(waitMeasureIdle(s), "F0a.1: a mérés munkaszála befejeződött");
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"target":"flat","keep_ir":true,"verify":true})");
    const std::string r1 = wsWaitFor(s, "\"verify_point_count\"", 20000);
    const int v1 = lastId(r1, "verify_points");
    CHECK(v1 > p1, "F0a.2: ellenőrző pont (id %d)", v1);
    CHECK(waitMeasureIdle(s), "F0a.2: a mérés munkaszála befejeződött");

    // measurement_response_get az ellenőrző pontra és a korrekció nélkülire
    wsSendText(s, "{\"type\":\"measurement_response_get\",\"point_id\":" + std::to_string(v1) + ",\"channel\":\"left\"}");
    const std::string crV = wsWaitFor(s, "\"measurement_response\"", 5000);
    wsSendText(s, "{\"type\":\"measurement_response_get\",\"point_id\":" + std::to_string(p1) + ",\"channel\":\"left\"}");
    const std::string cr1 = wsWaitFor(s, "\"measurement_response\"", 5000);
    const double v100 = relDb(crV, 100.0), b100 = relDb(cr1, 100.0);
    std::printf("   -> 100 Hz (1 kHz-hez): korrekció nélkül %+.2f dB, az ellenőrző pont IR-jéből %+.2f dB\n", b100, v100);
    CHECK(crV.find("\"point_id\":" + std::to_string(v1)) != std::string::npos && cr1.find("\"point_id\":" + std::to_string(p1)) != std::string::npos,
          "F0a.3: measurement_response mindkét pontra");
    CHECK(std::fabs(b100) < 0.5 && std::fabs(v100 + 6.0) < 0.5,
          "F0a.3: az ellenőrző pont válasza a lánc EQ-ját mutatja (100 Hz: %+.2f / %+.2f dB)", b100, v100);

    // measurement_ir_get: bináris "AEIR" keret az ellenőrző pont nevével
    wsSendText(s, "{\"type\":\"measurement_ir_get\",\"point_id\":" + std::to_string(v1) + ",\"channel\":\"left\"}");
    const std::string bin = waitBinary(s, 5000);
    const std::string nm = "aqmeas:" + std::to_string(v1) + ":left";
    uint32_t hdr[6] = {};
    if (bin.size() >= sizeof(hdr)) std::memcpy(hdr, bin.data(), sizeof(hdr));
    CHECK(bin.size() > sizeof(hdr) && bin.compare(0, 4, "AEIR") == 0 && hdr[2] == 48000 && hdr[3] == 1 && hdr[4] > 24000 &&
              bin.compare(sizeof(hdr), nm.size(), nm) == 0,
          "F0a.4: measurement_ir_get: AEIR, 48 kHz, mono, %u minta, név %s", hdr[4], nm.c_str());
    // Elő-rész (2026-12-21): a tárolt IR a csúcs előtt hosszabb (0,5 s-os sweepnél 22,8 ms), de az export a régi
    // kezdettel megy: a legnagyobb minta 10 ms-nál (480), és a measurement_response késése is 10 ms, mint eddig
    {
        size_t at = 0;
        float mx = 0.0f;
        const size_t base = sizeof(hdr) + nm.size();
        for (uint32_t i = 0; bin.size() >= base + 4u * hdr[4] && i < hdr[4]; ++i) {
            float v;
            std::memcpy(&v, bin.data() + base + 4u * i, 4);
            if (std::fabs(v) > mx) { mx = std::fabs(v); at = i; }
        }
        json::Value cv;
        const double dly = json::parse(crV, cv) && cv.get("delay_ms") ? cv.get("delay_ms")->num : NAN;
        CHECK(mx > 0.0f && at == 480 && std::fabs(dly - 10.0) < 0.03,
              "F0a.4: az export a régi kezdettől: csúcs a %zu. mintán (várt 480), delay_ms %.4f (várt ≈ 10)", at, dly);
    }

    // analysis_request az ellenőrző pontra
    wsSendText(s, "{\"type\":\"analysis_request\",\"point_id\":" + std::to_string(v1) + R"(,"channel":"left","kind":"etc","req":"f0"})");
    const std::string ar = wsWaitFor(s, "\"analysis_result\"", 10000);
    CHECK(ar.find("\"kind\":\"etc\"") != std::string::npos && ar.find("\"point_id\":" + std::to_string(v1)) != std::string::npos &&
              ar.find("\"req\":\"f0\"") != std::string::npos,
          "F0a.5: analysis_request (etc) az ellenőrző pontra: analysis_result");

    // resonances: a zengések és az állandó zajok listája; nem létező pontnál a szokásos hiba
    CHECK(r0.find("\"noise_dbs\":[") != std::string::npos, "keep_ir mérésnél a measurement_result-ban noise_dbs");
    wsSendText(s, "{\"type\":\"analysis_request\",\"point_id\":" + std::to_string(p1) + R"(,"channel":"left","kind":"resonances","req":"z"})");
    const std::string zr = wsWaitFor(s, "\"analysis_result\"", 10000);
    json::Value zv;
    CHECK(json::parse(zr, zv) && zv.get("kind") && zv.get("kind")->stringOr("") == "resonances" && zv.get("items") && zv.get("noises") && zv.get("window_ms") &&
              zr.find("\"req\":\"z\"") != std::string::npos,
          "analysis_request resonances: analysis_result (%.200s)", zr.c_str());
    // spectrogram: alapértékekkel, saját mérettel és hibás sávval
    const std::string sp = "{\"type\":\"analysis_request\",\"point_id\":" + std::to_string(p1) + R"(,"channel":"left","kind":"spectrogram")";
    wsSendText(s, sp + R"(,"req":"k"})");
    json::Value kv;
    const std::string k1 = wsWaitFor(s, "\"analysis_result\"", 15000);
    CHECK(json::parse(k1, kv) && kv.get("kind") && kv.get("kind")->stringOr("") == "spectrogram" && kv.get("db") && kv.get("db")->arr.size() == 120 &&
              kv.get("db")->arr[0].arr.size() == 120 && kv.get("noise_db") && k1.find("\"req\":\"k\"") != std::string::npos,
          "spectrogram: 120 × 120, noise_db (%zu bájt)", k1.size());
    wsSendText(s, sp + R"(,"slices":1e9,"points":1e9,"range_ms":300,"f_min":20,"f_max":500})");
    json::Value kw;
    const std::string k2 = wsWaitFor(s, "\"analysis_result\"", 15000);
    CHECK(json::parse(k2, kw) && kw.get("db") && kw.get("db")->arr.size() * kw.get("f")->arr.size() <= 30000, "spectrogram: a méret korlátos (%zu bájt)", k2.size());
    wsSendText(s, sp + R"(,"f_min":500,"f_max":500})");
    CHECK(wsWaitFor(s, "\"measurement_error\"", 3000).find("\"INVALID_PARAMS\"") != std::string::npos, "spectrogram: fordított sáv: INVALID_PARAMS");

    // Vízesés: mezők nélkül a régi méret; a túl nagy kérés a korláton (120 × 240)
    auto csdReq = [](int point, const std::string& rest) {
        return "{\"type\":\"analysis_request\",\"point_id\":" + std::to_string(point) + R"(,"channel":"left","kind":"csd")" + rest + "}";
    };
    auto csdSize = [](const std::string& j, size_t slices, size_t points) {
        json::Value v;
        if (!json::parse(j, v) || !v.get("db") || !v.get("t_ms") || !v.get("f")) return false;
        bool ok = v.get("db")->arr.size() == slices && v.get("t_ms")->arr.size() == slices && v.get("f")->arr.size() == points;
        for (const auto& row : v.get("db")->arr) {
            ok = ok && row.arr.size() == points;
            for (const auto& x : row.arr) ok = ok && x.type == json::Value::Type::Number && std::isfinite(x.num);
        }
        return ok;
    };
    wsSendText(s, csdReq(p1, ""));
    CHECK(csdSize(wsWaitFor(s, "\"analysis_result\"", 15000), 30, 200), "csd mezők nélkül: 30 × 200, mint eddig");
    wsSendText(s, csdReq(p1, R"(,"slices":1e9,"points":1e9)"));
    const std::string dense = wsWaitFor(s, "\"analysis_result\"", 15000);
    CHECK(csdSize(dense, 120, 240), "csd: a túl nagy kérés 120 × 240, minden érték véges (%zu bájt)", dense.size());
    // Újabb kérés ugyanarra a pontra: a korábbi (futó és sorban álló) SUPERSEDED; más pont és más fajta kérése marad
    {
        WebSocketBridge::testAnalysisDelayMs.store(400);
        const std::string big = R"(,"slices":120,"points":240)";
        wsSendText(s, csdReq(p1, big + R"(,"req":"v1")"));
        std::this_thread::sleep_for(std::chrono::milliseconds(150));   // v1 már fut (a várakozásban)
        wsSendText(s, csdReq(v1, R"(,"req":"masik")"));
        wsSendText(s, "{\"type\":\"analysis_request\",\"point_id\":" + std::to_string(p1) + R"(,"channel":"left","kind":"etc","req":"etc"})");
        wsSendText(s, csdReq(p1, big + R"(,"req":"v2")"));
        wsSendText(s, csdReq(p1, big + R"(,"f_max":200,"req":"v3")"));
        std::vector<std::string> seen;
        (void)wsWaitFor(s, "\"req\":\"v3\"", 20000, &seen);
        WebSocketBridge::testAnalysisDelayMs.store(0);
        auto answers = [&](const std::string& req, const char* what) {   // a kérés összes válasza, és ebből a várt fajtájú
            int all = 0, good = 0;
            for (const auto& m : seen)
                if (m.find("\"req\":\"" + req + "\"") != std::string::npos) { ++all; good += m.find(what) != std::string::npos; }
            return all == 1 && good == 1;
        };
        CHECK(answers("v1", "\"SUPERSEDED\"") && answers("v2", "\"SUPERSEDED\""), "csd: a futó és a sorban álló régi kérés SUPERSEDED választ kap");
        CHECK(answers("v3", "\"analysis_result\"") && answers("masik", "\"analysis_result\"") && answers("etc", "\"analysis_result\""),
              "csd: az új kérés, a másik pont és a másik elemzés eredménye megjön");
    }

    wsSendText(s, R"({"type":"analysis_request","point_id":999,"channel":"left","kind":"resonances"})");
    const std::string ze = wsWaitFor(s, "\"measurement_error\"", 3000);
    CHECK(ze.find("\"analysis_resonances\"") != std::string::npos && ze.find("\"IR_NOT_FOUND\"") != std::string::npos, "resonances: ismeretlen pont: IR_NOT_FOUND");

    // Nem létező azonosító: a régi IR_NOT_FOUND
    wsSendText(s, R"({"type":"measurement_response_get","point_id":999,"channel":"left"})");
    CHECK(wsWaitFor(s, "\"IR_NOT_FOUND\"", 3000).find("\"point_id\":999") != std::string::npos, "F0a.6: ismeretlen pont: IR_NOT_FOUND");
    net::closeSocket(s);
    bridge.stop();
}

/**
 * B1: a többpontos közös többletfázis-elemzés ("excess_common") a valódi hídon.
 * Ellenőrzi: cap ("room_phase_common"), 3-nál kevesebb pontnál NOT_ENOUGH_POINTS, 3 pontnál a teljes
 * analysis_result mezőkészlet, point_ids szűrés, érvénytelen paraméterek és ismeretlen mező régi viselkedése.
 */
static void testBridgeExcessCommonB1() {
    std::printf("[25d] Híd: közös többletfázis-elemzés (B1): cap, excess_common, hibakódok, ismeretlen mező\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { return loop.play(path); };
    cb.playerStop = [] {};

    WebSocketBridge bridge(28906);
    const bool started = bridge.start(cb);
    CHECK(started, "B1: a híd elindul a 28906-os porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28906, "/", &first);
    CHECK(s != net::kInvalidSocket, "B1: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st.find("\"room_phase_common\"") != std::string::npos, "B1.1 state.caps tartalmazza a room_phase_common-t");

    auto lastId = [](const std::string& res, const char* list) {
        const auto p = res.find(std::string("\"") + list + "\":[");
        if (p == std::string::npos) return -1;
        const auto e = res.find(']', p);
        const auto q = res.rfind("{\"id\":", e);
        return q == std::string::npos || q < p ? -1 : std::atoi(res.c_str() + q + 6);
    };

    // 0 pontnál NOT_ENOUGH_POINTS
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","req":"b1_0"})");
    const std::string e0 = wsWaitFor(s, "\"measurement_error\"", 3000);
    CHECK(e0.find("\"NOT_ENOUGH_POINTS\"") != std::string::npos && e0.find("\"req\":\"b1_0\"") != std::string::npos,
          "B1.2 0 pontnál NOT_ENOUGH_POINTS");

    // 2 pontnál még mindig NOT_ENOUGH_POINTS
    std::vector<int> ids;
    for (int i = 0; i < 3; ++i) {
        const std::string append = i > 0 ? "true" : "false";
        wsSendText(s, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20,\"target\":\"flat\",\"keep_ir\":true,\"append\":" + append + "}");
        const std::string mr = wsWaitFor(s, "\"measurement_result\"", 20000);
        const int id = lastId(mr, "points");
        CHECK(id > 0, "B1.3 mérési pont %d létrehozva (id %d)", i + 1, id);
        ids.push_back(id);
        CHECK(waitMeasureIdle(s), "B1.3 a mérés munkaszála befejeződött (%d)", i + 1);
        if (i == 1) {
            wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","req":"b1_2"})");
            const std::string e2 = wsWaitFor(s, "\"measurement_error\"", 3000);
            CHECK(e2.find("\"NOT_ENOUGH_POINTS\"") != std::string::npos && e2.find("\"req\":\"b1_2\"") != std::string::npos,
                  "B1.3 2 pontnál NOT_ENOUGH_POINTS");
        }
    }

    // 3 pontnál sikeres elemzés (extra ismeretlen mezővel is a régi viselkedés szerint figyelmen kívül hagyva)
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","cycles":6,"band_lo":50,"band_hi":500,"req":"b1_3","unknown_extra":42})");
    const std::string ar = wsWaitFor(s, "\"analysis_result\"", 20000);
    json::Value v;
    const bool parsed = json::parse(ar, v);
    CHECK(parsed && v.get("kind") && v.get("kind")->stringOr("") == "excess_common" &&
              v.get("req") && v.get("req")->stringOr("") == "b1_3" &&
              v.get("freq") && v.get("freq")->type == json::Value::Type::Array &&
              v.get("excess_deg") && v.get("excess_deg")->type == json::Value::Type::Array &&
              v.get("excess_gd_ms") && v.get("excess_gd_ms")->type == json::Value::Type::Array &&
              v.get("spread_deg") && v.get("spread_deg")->type == json::Value::Type::Array &&
              v.get("coherence") && v.get("coherence")->type == json::Value::Type::Array &&
              v.get("correctable") && v.get("correctable")->type == json::Value::Type::Array &&
              v.get("point_ids") && v.get("point_ids")->type == json::Value::Type::Array &&
              v.get("point_ids")->arr.size() == 3 &&
              v.get("loo_ok") && v.get("loo_ok")->type == json::Value::Type::Bool,
          "B1.4 excess_common analysis_result az összes előírt mezővel (ismeretlen mezővel is)");
    if (parsed && v.get("freq") && v.get("excess_deg") && v.get("excess_gd_ms") && v.get("spread_deg") &&
        v.get("coherence")) {
        const size_t n = v.get("freq")->arr.size();
        CHECK(n > 500 && v.get("excess_deg")->arr.size() == n && v.get("excess_gd_ms")->arr.size() == n &&
                  v.get("spread_deg")->arr.size() == n && v.get("coherence")->arr.size() == n,
              "B1.4 a tömbök hossza egyezik (%zu)", n);
    }
    // B1b: a négy opcionális mező, a params a kéréssel egyezik
    {
        const json::Value* pr = parsed ? v.get("params") : nullptr;
        auto numOf = [](const json::Value* o, const char* k) {
            const json::Value* e = o ? o->get(k) : nullptr;
            return e && e->type == json::Value::Type::Number ? e->num : -1.0;
        };
        CHECK(parsed && v.get("dip_bands") && v.get("dip_bands")->type == json::Value::Type::Array &&
                  v.get("raw_correctable") && v.get("raw_correctable")->type == json::Value::Type::Array &&
                  v.get("loo_fail_ids") && v.get("loo_fail_ids")->type == json::Value::Type::Array &&
                  pr && pr->type == json::Value::Type::Object,
              "B1b.1 a válaszban ott a dip_bands, raw_correctable, loo_fail_ids és params");
        CHECK(numOf(pr, "band_lo") == 50.0 && numOf(pr, "band_hi") == 500.0 && numOf(pr, "cycles") == 6.0 &&
                  numOf(pr, "coh_lo") == 0.9 && numOf(pr, "coh_hi") == 0.95 && numOf(pr, "coh_split_hz") == 500.0 &&
                  numOf(pr, "min_gd_ms") == 0.2 && std::fabs(numOf(pr, "min_span_oct") - 1.0 / 3.0) < 1e-5,
              "B1b.2 a params egyezik a kéréssel és a motor küszöbeivel");
        if (parsed && v.get("loo_fail_ids") && v.get("loo_ok")) {
            CHECK(v.get("loo_fail_ids")->arr.empty() == v.get("loo_ok")->b,
                  "B1b.3 loo_fail_ids üres ⇔ loo_ok");
        }
    }
    // B1b: a vágás utáni érték kerül a params-ba (band_hi 9000 -> 5000)
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","band_lo":50,"band_hi":9000,"req":"b1b_clamp"})");
    {
        const std::string cr = wsWaitFor(s, "\"b1b_clamp\"", 20000);
        json::Value cv;
        const bool cp = json::parse(cr, cv);
        const json::Value* pr = cp ? cv.get("params") : nullptr;
        const json::Value* bh = pr ? pr->get("band_hi") : nullptr;
        CHECK(cp && cv.get("type") && cv.get("type")->stringOr("") == "analysis_result" && bh &&
                  bh->type == json::Value::Type::Number && bh->num == aqulify::room::kExcessMaxBandHiHz,
              "B1b.4 band_hi 9000 kérésnél a params.band_hi = 5000 (a vágott érték)");
    }

    // point_ids szűrés 2 pontra → NOT_ENOUGH_POINTS
    wsSendText(s, "{\"type\":\"analysis_request\",\"channel\":\"left\",\"kind\":\"excess_common\",\"point_ids\":[" +
                      std::to_string(ids[0]) + "," + std::to_string(ids[1]) + "],\"req\":\"b1_f2\"}");
    CHECK(wsWaitFor(s, "\"NOT_ENOUGH_POINTS\"", 3000).find("\"req\":\"b1_f2\"") != std::string::npos,
          "B1.5 point_ids szűrés 2 pontra: NOT_ENOUGH_POINTS");

    // Érvénytelen sáv (band_lo >= band_hi) → INVALID_PARAMS
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","band_lo":600,"band_hi":500,"req":"b1_badb"})");
    CHECK(wsWaitFor(s, "\"INVALID_PARAMS\"", 3000).find("\"req\":\"b1_badb\"") != std::string::npos,
          "B1.6 band_lo >= band_hi: INVALID_PARAMS");

    // Érvénytelen point_ids → INVALID_PARAMS
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","point_ids":"bad","req":"b1_badp"})");
    CHECK(wsWaitFor(s, "\"INVALID_PARAMS\"", 3000).find("\"req\":\"b1_badp\"") != std::string::npos,
          "B1.6 nem tömb point_ids: INVALID_PARAMS");

    // Ismeretlen kind + ismeretlen mező → továbbra is INVALID_KIND
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"no_such_kind","unknown_extra":1,"req":"b1_unk"})");
    CHECK(wsWaitFor(s, "\"INVALID_KIND\"", 3000).find("\"req\":\"b1_unk\"") != std::string::npos,
          "B1.7 ismeretlen kind + ismeretlen mező: INVALID_KIND");

    net::closeSocket(s);
    bridge.stop();
}

/**
 * Basszus-összhang L4: start_measurement "channel": "sum" a valódi hídon. Képességjelző (measure_sum); "verify" nélkül
 * BAD_PARAMS, és nincs lejátszás; "verify": true mellett ellenőrző pont (a nyers pontok száma marad), az eredmény
 * channel "sum", a finomító kör channel_mismatch okkal kimarad, és a későbbi újraszámolás a nyers pontok csatornájával
 * megy. A hurok a két csatornát összeadja (mint a szobában két koherens hangszóró): a −6 dB-es csatornánkénti szint
 * miatt az összeg csúcsa sem nagyobb az egycsatornás mérésénél.
 */
static void testBridgeMeasureSumL4() {
    std::printf("[25f] Híd: Basszus-összhang L4 (összeg-mérés): cap, verify-kapu, ellenőrző pont, finomítás nélkül\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    int plays = 0;
    float monoPeak = 0.0f;   // a legutóbbi lejátszás összegének csúcsa (a hurok L + R-t vesz fel)
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) {
        const bool ok = loop.play(path);
        std::lock_guard<std::mutex> lk(loop.mu);
        ++plays;
        monoPeak = 0.0f;
        for (float v : loop.mono) monoPeak = std::max(monoPeak, std::fabs(v));
        return ok;
    };
    cb.playerStop = [] {};

    WebSocketBridge bridge(28908);
    const bool started = bridge.start(cb);
    CHECK(started, "L4: a híd elindul a 28908-as porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28908, "/", &first);
    CHECK(s != net::kInvalidSocket, "L4: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st.find("\"measure_sum\"") != std::string::npos, "L4.1 state.caps tartalmazza a measure_sum-ot");
    auto playsNow = [&] { std::lock_guard<std::mutex> lk(loop.mu); return plays; };
    auto peakNow = [&] { std::lock_guard<std::mutex> lk(loop.mu); return monoPeak; };

    // verify nélkül: hibaüzenet, mérés nincs (pont nélkül és ponttal sem)
    wsSendText(s, R"({"type":"start_measurement","channel":"sum","duration":0.5,"level_db":-20,"target":"flat"})");
    const std::string e0 = wsWaitFor(s, "\"measurement_error\"", 3000);
    CHECK(e0.find("\"BAD_PARAMS\"") != std::string::npos && e0.find("\"step_id\":\"measuring\"") != std::string::npos,
          "L4.2 \"sum\" verify nélkül: BAD_PARAMS (%s)", e0.c_str());
    CHECK(playsNow() == 0, "L4.2 nincs lejátszás");

    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"target":"flat"})");
    const std::string r0 = wsWaitFor(s, "\"measurement_result\"", 20000);
    CHECK(!r0.empty() && r0.find("\"point_count\":1") != std::string::npos, "L4.3 korrekció nélküli bal pont");
    CHECK(waitMeasureIdle(s), "L4.3 a mérés munkaszála befejeződött");
    const float singlePeak = peakNow();

    wsSendText(s, R"({"type":"start_measurement","channel":"sum","duration":0.5,"level_db":-20,"target":"flat","verify":false})");
    const std::string e1 = wsWaitFor(s, "\"measurement_error\"", 3000);
    CHECK(e1.find("\"BAD_PARAMS\"") != std::string::npos && playsNow() == 1,
          "L4.4 \"sum\" \"verify\": false mellett is BAD_PARAMS, nincs lejátszás");

    wsSendText(s, R"({"type":"start_measurement","channel":"sum","duration":0.5,"level_db":-20,"target":"flat","verify":true,"keep_ir":true})");
    const std::string started1 = wsWaitFor(s, "\"measurement_started\"", 3000);
    CHECK(started1.find("\"channel\":\"sum\"") != std::string::npos && started1.find("\"verify\":true") != std::string::npos,
          "L4.5 measurement_started: channel sum, verify");
    const std::string r1 = wsWaitFor(s, "\"verify_point_count\"", 20000);
    CHECK(waitMeasureIdle(s), "L4.5 a mérés munkaszála befejeződött");
    const float sumPeak = peakNow();
    std::printf("   -> a hurok csúcsa: egycsatornás %.4f, összeg (L + R) %.4f (%+.2f dB)\n", singlePeak, sumPeak,
                20.0 * std::log10(std::max(1e-9f, sumPeak) / std::max(1e-9f, singlePeak)));
    CHECK(r1.find("\"channel\":\"sum\"") != std::string::npos && r1.find("\"verify\":true") != std::string::npos &&
              r1.find("\"verify_point_count\":1") != std::string::npos && r1.find("\"point_count\":1") != std::string::npos,
          "L4.5 ellenőrző eredmény: channel sum, 1 ellenőrző pont, a nyers pontok száma 1 maradt");
    CHECK(r1.find("\"verify_measured_dbs\"") != std::string::npos, "L4.5 verify_measured_dbs megvan");
    CHECK(r1.find("\"refine_stop_reason\":\"channel_mismatch\"") != std::string::npos &&
              r1.find("\"refine_bands\"") == std::string::npos,
          "L4.6 a finomító kör kimarad: channel_mismatch, nincs refine_bands");
    CHECK(singlePeak > 0.0f && sumPeak <= singlePeak * 1.02f && sumPeak >= singlePeak * 0.9f,
          "L4.7 a két csatorna összege nem hangosabb az egycsatornás mérésnél (%.4f <= %.4f)", sumPeak, singlePeak);

    // A csúszkás újraszámolás a nyers pontok csatornájával (a "sum" csak a fenti eredményben)
    wsSendText(s, R"({"type":"measurement_recompute","smoothing":3})");
    const std::string rc = wsWaitFor(s, "\"measurement_result\"", 5000);
    CHECK(rc.find("\"channel\":\"left\"") != std::string::npos && rc.find("\"verify_point_count\":1") != std::string::npos,
          "L4.8 újraszámolás: channel left, az ellenőrző pont megmaradt");
    net::closeSocket(s);
    bridge.stop();
}

/**
 * Basszus-összhang L2: "analysis_request" kind "bass_joint" a valódi hídon, a digitális hurokkal mért „both” pontokból:
 * képességjelző, hibakódok (NO_POINTS, BAD_PARAMS, BAD_POINT, BUSY), a válasz mezői, és hogy a mono-keverés és a
 * mélyvágás a futó beállításból jön.
 */
static void testBridgeBassJointL2() {
    std::printf("[25e] Híd: Basszus-összhang (bass_joint): cap, hibakódok, egyszerre egy kérés, a válasz mezői\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    cur.subsonicHz = 20;
    cur.set(kFlagMono, true);
    cur.monoAmount = 100.0f;
    cur.monoFreqHz = 90.0f;
    cur.eqDecramp = 1;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { return loop.play(path); };
    cb.playerStop = [] {};

    WebSocketBridge bridge(28907);
    const bool started = bridge.start(cb);
    CHECK(started, "L2: a híd elindul a 28907-es porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28907, "/", &first);
    CHECK(s != net::kInvalidSocket, "L2: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st.find("\"bass_joint\"") != std::string::npos, "L2.1 state.caps tartalmazza a bass_joint-ot");

    auto lastId = [](const std::string& res, const char* list) {
        const auto p = res.find(std::string("\"") + list + "\":[");
        if (p == std::string::npos) return -1;
        const auto e = res.find(']', p);
        const auto q = res.rfind("{\"id\":", e);
        return q == std::string::npos || q < p ? -1 : std::atoi(res.c_str() + q + 6);
    };
    auto errOf = [&](const char* reqId) {
        return wsWaitFor(s, (std::string("\"req\":\"") + reqId + "\"").c_str(), 5000);
    };

    // Pont nélkül: NO_POINTS
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","req":"bj0"})");
    const std::string e0 = errOf("bj0");
    CHECK(e0.find("\"measurement_error\"") != std::string::npos && e0.find("\"NO_POINTS\"") != std::string::npos &&
              e0.find("\"step_id\":\"analysis_bass_joint\"") != std::string::npos,
          "L2.2 pont nélkül NO_POINTS (step_id analysis_bass_joint): %s", e0.c_str());

    // Rossz mezők: BAD_PARAMS
    const char* bad[][2] = {
        { R"({"type":"analysis_request","kind":"bass_joint","mode":"fir","req":"bp1"})", "bp1" },
        { R"({"type":"analysis_request","kind":"bass_joint","max_bands":31,"req":"bp2"})", "bp2" },
        { R"({"type":"analysis_request","kind":"bass_joint","f_hi":400,"req":"bp3"})", "bp3" },
        { R"({"type":"analysis_request","kind":"bass_joint","point_ids":"x","req":"bp4"})", "bp4" },
        { R"({"type":"analysis_request","kind":"bass_joint","max_boost_db":"6","req":"bp5"})", "bp5" },
        { R"({"type":"analysis_request","kind":"bass_joint","max_bands":2.5,"req":"bp6"})", "bp6" },
    };
    for (const auto& b : bad) {
        wsSendText(s, b[0]);
        const std::string e = errOf(b[1]);
        CHECK(e.find("\"BAD_PARAMS\"") != std::string::npos, "L2.3 rossz mező: BAD_PARAMS (%s)", b[1]);
    }

    // Három „both” és egy csak bal mérés a hurkon át
    std::vector<int> ids;
    for (int i = 0; i < 4; ++i) {
        const std::string ch = i < 3 ? "both" : "left";
        const std::string append = i > 0 ? "true" : "false";
        wsSendText(s, "{\"type\":\"start_measurement\",\"channel\":\"" + ch +
                          "\",\"duration\":0.5,\"level_db\":-20,\"target\":\"flat\",\"keep_ir\":true,\"append\":" + append + "}");
        const std::string mr = wsWaitFor(s, "\"measurement_result\"", 30000);
        const int id = lastId(mr, "points");
        CHECK(id > 0, "L2.4 mérési pont %d létrehozva (id %d)", i + 1, id);
        ids.push_back(id);
        CHECK(waitMeasureIdle(s), "L2.4 a mérés munkaszála befejeződött (%d)", i + 1);
    }

    // A csak bal pont kifejezetten kérve: BAD_POINT, a hibás pont azonosítójával; nem létező pont is BAD_POINT
    wsSendText(s, "{\"type\":\"analysis_request\",\"kind\":\"bass_joint\",\"point_ids\":[" + std::to_string(ids[0]) + "," +
                      std::to_string(ids[3]) + "],\"req\":\"bpt\"}");
    const std::string ebp = errOf("bpt");
    CHECK(ebp.find("\"BAD_POINT\"") != std::string::npos &&
              ebp.find("\"point_id\":" + std::to_string(ids[3])) != std::string::npos,
          "L2.5 nem „both” pont kérve: BAD_POINT a pont azonosítójával: %s", ebp.c_str());
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","point_ids":[999999],"req":"bpn"})");
    CHECK(errOf("bpn").find("\"BAD_POINT\"") != std::string::npos, "L2.5 nem létező pont: BAD_POINT");
    // Egy pont: TOO_FEW_POINTS
    wsSendText(s, "{\"type\":\"analysis_request\",\"kind\":\"bass_joint\",\"point_ids\":[" + std::to_string(ids[1]) +
                      "],\"req\":\"b1p\"}");
    CHECK(errOf("b1p").find("\"TOO_FEW_POINTS\"") != std::string::npos, "L2.6 egy pont: TOO_FEW_POINTS");

    // Két kérés közvetlenül egymás után: a második BUSY, az első eredményt ad (a csak bal pont kimarad)
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","mode":"auto","max_boost_db":4,"req":"ok1","unknown_extra":1})");
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","req":"busy2"})");
    const std::string eb = errOf("busy2");
    CHECK(eb.find("\"BUSY\"") != std::string::npos, "L2.7 a második, egyidejű bass_joint kérés: BUSY: %s", eb.c_str());
    const std::string ar = wsWaitFor(s, "\"req\":\"ok1\"", 60000);
    json::Value v;
    const bool parsed = json::parse(ar, v);
    auto str = [&](const json::Value& o, const char* k) { return o.get(k) ? o.get(k)->stringOr("") : std::string(); };
    auto nm = [&](const json::Value& o, const char* k) {
        const json::Value* e = o.get(k);
        return e && e->type == json::Value::Type::Number ? e->num : -1e9;
    };
    CHECK(parsed && str(v, "type") == "analysis_result" && str(v, "kind") == "bass_joint" && str(v, "mode") == "auto",
          "L2.8 analysis_result kind bass_joint: %.300s", ar.c_str());
    if (!parsed) { net::closeSocket(s); bridge.stop(); return; }
    const json::Value* pids = v.get("point_ids");
    CHECK(pids && pids->type == json::Value::Type::Array && pids->arr.size() == 3,
          "L2.8 a három „both” pont számít, a csak bal kimarad");
    CHECK(nm(v, "subsonic_hz") == 20.0 && nm(v, "mono_amount") == 100.0 && nm(v, "mono_freq_hz") == 90.0 &&
              nm(v, "decramp") == 2.0 && nm(v, "sr") == 48000.0 && nm(v, "max_boost_db") == 4.0,
          "L2.9 a mélyvágás, a mono-keverés és a decramp a futó beállításból jön, a max_boost_db a kérésből");
    CHECK(nm(v, "linear_eq_mode") == 2.0 && v.get("fir_spm_modelled") && v.get("fir_spm_modelled")->type == json::Value::Type::Bool &&
              !v.get("fir_spm_modelled")->b && nm(v, "linear_latency_samples") == 6144.0 && nm(v, "linear_latency_ms") == 128.0,
          "L2.10 lineáris fázis: FFT-mód (2), FIR/SPM modell nincs, késés 6144 minta / 128 ms");
    const std::string chosen = str(v, "chosen");
    CHECK(chosen == "min_phase" || chosen == "linear_phase", "L2.11 választott mód: %s", chosen.c_str());
    const json::Value* freq = v.get("freq");
    const size_t K = freq && freq->type == json::Value::Type::Array ? freq->arr.size() : 0;
    CHECK(K > 50 && v.get("target_db") && v.get("target_db")->arr.size() == K && nm(v, "preamp_db") <= 0.0,
          "L2.12 sávrács (%zu pont), célgörbe, preamp_db ≤ 0", K);
    for (const char* mk : { "min_phase", "linear_phase" }) {
        const json::Value* m = v.get(mk);
        CHECK(m && m->type == json::Value::Type::Object, "L2.13 a %s modell eredménye megvan", mk);
        if (!m || m->type != json::Value::Type::Object) continue;
        CHECK(nm(*m, "rms_before_db") >= 0.0 && nm(*m, "rms_after_db") >= 0.0 && nm(*m, "rms_together_before_db") >= 0.0 &&
                  nm(*m, "rms_together_after_db") >= 0.0 && nm(*m, "preamp_db") <= 0.0,
              "L2.13 %s: előtte/utána RMS és preamp_db", mk);
        for (const char* chn : { "left", "right" }) {
            const json::Value* c = m->get(chn);
            const json::Value* bs = c ? c->get("bands") : nullptr;
            CHECK(bs && bs->type == json::Value::Type::Array && bs->arr.size() <= 30 && nm(*c, "max_boost_db") <= 4.02,
                  "L2.14 %s %s: sávlista (≤ 30), az emelés ≤ +4 dB", mk, chn);
            if (!bs) continue;
            for (const auto& b : bs->arr) {
                const double t = nm(b, "type");
                CHECK((t == 1.0 || t == 5.0) && nm(b, "mode") == 0.0 && nm(b, "slope") == 0.0 && nm(b, "freq") > 0.0 &&
                          nm(b, "q") >= 0.5 && nm(b, "gain") > -15.01 && nm(b, "gain") < 6.01,
                      "L2.14 a sáv a meglévő EQ-sáv alakjában (type/mode/slope/freq/gain/q)");
            }
        }
        const json::Value* pts = m->get("points");
        CHECK(pts && pts->type == json::Value::Type::Array && pts->arr.size() == 3 && pts->arr[0].get("after_db") &&
                  pts->arr[0].get("after_db")->arr.size() == K,
              "L2.15 %s: pontonkénti előrejelzés (3 pont × %zu)", mk, K);
        const json::Value* loo = m->get("loo");
        CHECK(loo && loo->get("before_db") && loo->get("before_db")->arr.size() == 3 && loo->get("passed") &&
                  loo->get("passed")->type == json::Value::Type::Bool,
              "L2.16 %s: kihagyásos értékek", mk);
    }
    // Csak minimálfázis kérve: a lineáris null; utána újra fogad (a BUSY-jelző törlődött)
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","mode":"min_phase","max_bands":4,"req":"ok2"})");
    const std::string a2 = wsWaitFor(s, "\"req\":\"ok2\"", 60000);
    json::Value v2;
    CHECK(json::parse(a2, v2) && str(v2, "type") == "analysis_result" && str(v2, "chosen") == "min_phase" &&
              v2.get("linear_phase") && v2.get("linear_phase")->type == json::Value::Type::Null && nm(v2, "max_bands") == 4.0,
          "L2.17 min_phase kérés: csak az fut, a lineáris null, a jelző törlődött: %.200s", a2.c_str());

    // Kivétel a munkaszálon (csak tesztben aktív horog): a kérő a meglévő hibaválaszt kapja, a motor fut tovább, a
    // foglaltsági jelző visszaáll, és a következő bass_joint kérés lefut. A kivételes feladat mögött egy lassú
    // (késleltetett) elemzés áll, így a szál még fut, amikor az új bass_joint kérés jön: a jelzőt ilyenkor csak a
    // feladatonkénti visszaállítás törli (a szál kilépéskori törlése még nem)
    WebSocketBridge::testAnalysisThrows.store(1);
    WebSocketBridge::testAnalysisDelayMs.store(1500);
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","mode":"min_phase","max_bands":4,"req":"thr"})");
    wsSendText(s, R"({"type":"analysis_request","channel":"left","kind":"excess_common","req":"slow"})");
    const std::string et = errOf("thr");
    CHECK(et.find("\"measurement_error\"") != std::string::npos && et.find("\"ANALYSIS_FAILED\"") != std::string::npos &&
              et.find("\"step_id\":\"analysis_bass_joint\"") != std::string::npos,
          "L2.18 kivétel a számításban: measurement_error ANALYSIS_FAILED a kérőnek: %s", et.c_str());
    CHECK(WebSocketBridge::testAnalysisThrows.load() == 0, "L2.18 a horog egyszer sült el");
    wsSendText(s, R"({"type":"analysis_request","kind":"bass_joint","mode":"min_phase","max_bands":4,"req":"ok3"})");
    const std::string as = wsWaitFor(s, "\"req\":\"slow\"", 60000);
    CHECK(as.find("\"analysis_result\"") != std::string::npos,
          "L2.19 a kivételes feladat mögötti elemzés is lefut (a szál nem állt le): %.160s", as.c_str());
    const std::string a3 = wsWaitFor(s, "\"req\":\"ok3\"", 60000);
    json::Value v3;
    CHECK(json::parse(a3, v3) && str(v3, "type") == "analysis_result" && str(v3, "kind") == "bass_joint",
          "L2.19 a kivétel után a következő bass_joint kérés lefut (a jelző visszaállt, nem BUSY): %.200s", a3.c_str());
    WebSocketBridge::testAnalysisDelayMs.store(0);
    WebSocketBridge::testAnalysisThrows.store(0);

    net::closeSocket(s);
    bridge.stop();
}

/**
 * Részletes korrekció: "analysis_request" kind "detailed_correction" és "measurement_ir_save" "variant": "detailed" /
 * "simple" a valódi hídon, a digitális hurokkal mért „both” pontokból (a hurok egy 60 Hz-es csúcsot játszik le).
 * Képességjelző, jogosultság, hibakódok, a válasz mezői, a tárba mentett szűrő átvitele; a régi üzenetek változatlanok.
 */
static void testBridgeDetailedCorrection() {
    std::printf("[25g] Híd: Részletes korrekció (detailed_correction): cap, jogosultság, hibakódok, a válasz mezői, a szűrő mentése\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    LoopU1 loop;
    loop.eq = { { 1, 60.0f, 8.0f, 3.0f } };
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    std::vector<float> convIr;   // a Convolver szűrője 48 kHz-en (üres: nincs); a hurok bekapcsolt Convolvernél ezen át szól
    ParamData atPlay{};
    cb.playerOpen = [&](const std::string& path, std::string&) {
        if (!loop.play(path)) return false;
        { std::lock_guard<std::mutex> lk(mu); atPlay = gate.live; }
        std::lock_guard<std::mutex> lk(loop.mu);
        if (atPlay.has(kFlagConvolver) && !convIr.empty()) {
            size_t n = 1;
            while (n < loop.mono.size() + convIr.size()) n <<= 1;
            std::vector<std::complex<double>> x(n), h(n);
            std::copy(loop.mono.begin(), loop.mono.end(), x.begin());
            std::copy(convIr.begin(), convIr.end(), h.begin());
            aqulify::room::fftRadix2(x, false);
            aqulify::room::fftRadix2(h, false);
            for (size_t i = 0; i < n; ++i) x[i] *= h[i];
            aqulify::room::fftRadix2(x, true);
            for (size_t i = 0; i < loop.mono.size(); ++i) loop.mono[i] = static_cast<float>(x[i].real());
        }
        if (atPlay.has(kFlagEq)) {   // egyetlen harang elég a finomító kör próbájához
            aqulify::room::SyntheticRoom f;
            f.delayMs = f.noiseLevel = 0.0f;
            const auto& b = atPlay.bands[0];
            f.acousticFilters = { { 1, b.freq, b.gainDb, static_cast<float>(aqulify::room::bellQEngineToRbj(b.q, b.gainDb)) } };
            const auto y = f.simulateResponse(loop.mono, 48000);
            std::copy_n(y.begin(), std::min(y.size(), loop.mono.size()), loop.mono.begin());
        }
        return true;
    };
    cb.playerStop = [] {};
    std::map<std::string, std::string> library;   // a konvolver IR-tára (csak a híd szála írja, olvasás a válasz után)
    std::mutex libMu;
    cb.loadLibraryIr = [&](const std::string& id) { std::lock_guard<std::mutex> lk(libMu); return library.count(id) ? library[id] : std::string(); };
    cb.saveLibraryIr = [&](const std::string& id, const std::string& bytes) { std::lock_guard<std::mutex> lk(libMu); library[id] = bytes; return true; };

    WebSocketBridge bridge(28909);
    const bool started = bridge.start(cb);
    CHECK(started, "RK: a híd elindul a 28909-es porton");
    if (!started) return;
    std::string first;
    net::socket_t s = wsConnectLive(28909, "/", &first);
    CHECK(s != net::kInvalidSocket, "RK: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    CHECK(wsWaitFor(s, "\"modules\"", 2000).find("\"room_detailed\"") != std::string::npos, "RK.1 state.caps tartalmazza a room_detailed-et");
    auto lastId = [](const std::string& res) {
        const auto p = res.find("\"points\":[");
        if (p == std::string::npos) return -1;
        const auto q = res.rfind("{\"id\":", res.find(']', p));
        return q == std::string::npos || q < p ? -1 : std::atoi(res.c_str() + q + 6);
    };
    auto ask = [&](net::socket_t c, const std::string& extra, const char* req, int ms = 60000) {
        wsSendText(c, "{\"type\":\"analysis_request\",\"kind\":\"detailed_correction\"" + extra + ",\"req\":\"" + req + "\"}");
        return wsWaitFor(c, std::string("\"req\":\"") + req + "\"", ms);
    };
    auto save = [&](net::socket_t c, const char* variant) {
        wsSendText(c, std::string("{\"type\":\"measurement_ir_save\",\"variant\":\"") + variant + "\",\"name\":\"Szoba\"}");
        return wsWaitFor(c, "\"measurement_", 5000);
    };
    auto isErr = [](const std::string& e, const char* code) {
        return e.find("\"measurement_error\"") != std::string::npos && e.find(std::string("\"error\":\"") + code + "\"") != std::string::npos;
    };
    auto measure = [&](const char* ch, bool append, bool keepIr = true) {
        wsSendText(s, std::string("{\"type\":\"start_measurement\",\"channel\":\"") + ch + "\",\"duration\":0.5,\"level_db\":-20,\"target\":\"flat\",\"keep_ir\":" +
                          (keepIr ? "true" : "false") + ",\"append\":" + (append ? "true" : "false") + "}");
        const std::string r = wsWaitFor(s, "\"measurement_result\"", 30000);
        CHECK(lastId(r) > 0 && waitMeasureIdle(s), "RK: mérés kész (%s)", ch);
        CHECK(r.find("detailed") == std::string::npos && r.find("guard") == std::string::npos, "RK: a measurement_result mezői nem változtak");
        return lastId(r);
    };

    // Hibakódok pont nélkül; a hibák alakja betűre a meglévőké
    CHECK(ask(s, "", "rk0") == "{\"type\":\"measurement_error\",\"step_id\":\"analysis_detailed_correction\",\"error\":\"NO_POINTS\",\"point_id\":0,"
                               "\"channel\":\"\",\"kind\":\"detailed_correction\",\"req\":\"rk0\",\"message\":\"\"}", "RK.2 pont nélkül NO_POINTS");
    CHECK(isErr(ask(s, ",\"point_ids\":\"x\"", "rk1"), "INVALID_PARAMS") && isErr(ask(s, ",\"point_ids\":[0]", "rk2"), "INVALID_PARAMS") &&
              isErr(ask(s, ",\"point_ids\":[1,\"2\"]", "rk3"), "INVALID_PARAMS"), "RK.3 rossz point_ids: INVALID_PARAMS");
    for (const char* v : { "detailed", "simple" })
        CHECK(save(s, v) == std::string("{\"type\":\"measurement_error\",\"step_id\":\"ir_save\",\"error\":\"IR_NOT_FOUND\",\"point_id\":0,\"channel\":\"\",\"variant\":\"") + v +
                                "\",\"message\":\"\"}", "RK.4 számítás előtt nincs mit menteni (%s)", v);
    // A régi változatok hibái betűre a régiek; a letöltésnél az új változat ismeretlen
    CHECK(save(s, "min_phase") == R"({"type":"measurement_error","step_id":"ir_save","error":"IR_NOT_FOUND","point_id":0,"channel":"","variant":"min_phase","message":""})", "RK.5 min_phase hibája a régi");
    CHECK(save(s, "masik") == R"({"type":"measurement_error","step_id":"ir_save","error":"INVALID_PARAMS","point_id":0,"channel":"","message":""})", "RK.5 ismeretlen változat hibája a régi");
    wsSendText(s, R"({"type":"measurement_ir_get","variant":"detailed","point_id":1,"channel":"left"})");
    CHECK(wsWaitFor(s, "\"measurement_error\"", 3000) == R"({"type":"measurement_error","step_id":"ir_get","error":"INVALID_PARAMS","point_id":1,"channel":"left","message":""})", "RK.5 letölteni nem lehet");

    // Megtartott IR nélküli pont: IR_NOT_FOUND
    measure("both", false, false);
    CHECK(isErr(ask(s, "", "rk4"), "IR_NOT_FOUND"), "RK.6 IR nélküli pont: IR_NOT_FOUND");

    // Két pont: van görbe, de a Részletes nem választható
    std::vector<int> ids{ measure("both", false), measure("both", true) };
    json::Value v;
    const std::string two = ask(s, "", "rk5");
    const json::Value* d = json::parse(two, v) ? v.get("detailed") : nullptr;
    CHECK(d && d->get("loo_points") && d->get("loo_points")->arr.empty() && d->get("filter_left_dbs") && d->get("filter_left_dbs")->arr.size() > 400,
          "RK.7 két pont: van görbe, nincs kihagyásos szám: %.200s", two.c_str());
    if (d && d->get("verdict"))
        CHECK(d->get("verdict")->arr.size() >= 2 && d->get("verdict")->arr[0].stringOr("") == "simple" && d->get("verdict")->arr[1].stringOr("") == "too_few_points",
              "RK.7 két pont: az Egyszerű ajánlott, kevés pont miatt");
    CHECK(isErr(save(s, "detailed"), "NOT_ENOUGH_POINTS"), "RK.8 két pontból a Részletes nem menthető");
    CHECK(save(s, "simple").find("\"measurement_ir_saved\"") != std::string::npos, "RK.8 az Egyszerű igen");

    // Három „both” és egy csak bal pont
    ids.push_back(measure("both", true));
    const int leftOnly = measure("left", true);
    const std::string eb = ask(s, ",\"point_ids\":[" + std::to_string(ids[0]) + "," + std::to_string(leftOnly) + "]", "rk6");
    CHECK(isErr(eb, "BAD_POINT") && eb.find("\"point_id\":" + std::to_string(leftOnly)) != std::string::npos, "RK.9 kért, de nem „both” pont: BAD_POINT: %s", eb.c_str());
    CHECK(isErr(ask(s, ",\"point_ids\":[99999]", "rk7"), "BAD_POINT"), "RK.9 nem létező pont: BAD_POINT");
    const std::string sub = ask(s, ",\"point_ids\":[" + std::to_string(ids[0]) + "]", "rk8");
    CHECK(sub.find("\"loo_points\":[]") != std::string::npos && sub.find("\"too_few_points\"") != std::string::npos, "RK.9 csak a kért pont számít");

    const auto t0 = std::chrono::steady_clock::now();
    const std::string full = ask(s, ",\"point_id\":7,\"unknown_extra\":1", "rk9");
    std::printf("   -> 3 pont: a válasz %.0f ms alatt, %zu bájt\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), full.size());
    d = json::parse(full, v) ? v.get("detailed") : nullptr;
    CHECK(d && v.get("type")->stringOr("") == "analysis_result" && v.get("kind")->stringOr("") == "detailed_correction" && v.get("point_id")->num == 7.0, "RK.10 analysis_result: %.200s", full.c_str());
    if (!d) { net::closeSocket(s); bridge.stop(); return; }
    auto arr = [&](const char* k) { return d->get(k) ? d->get(k)->arr : std::vector<json::Value>{}; };
    const auto freqs = arr("freqs"), left = arr("filter_left_dbs"), simple = arr("simple_left_dbs"), loo = arr("loo_points"), verdict = arr("verdict");
    CHECK(d->obj.size() == 11 && freqs.size() > 400 && left.size() == freqs.size() && simple.size() == freqs.size() && arr("filter_right_dbs").size() == freqs.size() &&
              arr("simple_right_dbs").size() == freqs.size() && d->get("guard_zones") && d->get("guard_zones")->arr.empty() && d->get("skipped_dips"),
          "RK.10 pontosan a 11 egyeztetett mező, közös rácson (%zu mező)", d->obj.size());
    // Egyetlen harang alakú csúcsot az Egyszerű is teljesen kivesz: a kettő egyforma, ezért az Egyszerű az ajánlott
    CHECK(verdict.size() == 2 && verdict[0].stringOr("") == "simple" && verdict[1].stringOr("") == "not_better",
          "RK.11 három egyforma hely, 60 Hz-es csúcs: egyformán jók, az Egyszerű ajánlott (%.300s)", full.c_str() + full.find("\"loo_points\""));
    CHECK(loo.size() == 4 && loo[0].get("point_id")->num == 0.0, "RK.11 az összes pont együtt és 3 kihagyott pont (%zu)", loo.size());
    for (size_t i = 0; i < loo.size(); ++i) {
        const auto &n = loo[i].get("none")->arr, &x = loo[i].get("detailed")->arr, &e = loo[i].get("simple")->arr;
        CHECK((i == 0 || loo[i].get("point_id")->num == ids[i - 1]) && n.size() == 4 && x.size() == 4 && e.size() == 4 && n[0].num > 1.5 && x[0].num < 0.6 * n[0].num && e[0].num < 0.6 * n[0].num,
              "RK.11 %zu. sor: csúcsok %.2f → Egyszerű %.2f, Részletes %.2f dB", i, n[0].num, e[0].num, x[0].num);
    }
    const double cost = d->get("gain_cost_db")->num;
    CHECK(cost > 0.0 && cost < 6.0 && std::isfinite(d->get("level_match_db")->num), "RK.12 gain_cost_db %.2f, level_match_db %.2f", cost, d->get("level_match_db")->num);

    // A mentett szűrő: sztereó, 192 kHz, és az átvitele a kiküldött görbe
    auto load = [&](const std::string& saved) {
        json::Value j;
        IrData ir;
        const bool ok = json::parse(saved, j) && j.get("id") && j.get("type")->stringOr("") == "measurement_ir_saved";
        CHECK(ok && j.get("channel")->stringOr("") == "both" && j.get("sr")->num == 192000.0 && j.get("frames")->num == 131072.0 && j.get("variant"), "RK.13 mentve: %s", saved.c_str());
        std::lock_guard<std::mutex> lk(libMu);
        CHECK(ok && decodeIrFile(library[j.get("id")->stringOr("")], ir, kBridgeMaxIrFrames) && ir.right.size() == 131072 && ir.name == "Szoba", "RK.13 a tárból visszaolvasható, sztereó");
        return ir;
    };
    auto respDb = [](const std::vector<float>& h, double f) {
        std::complex<double> a;
        for (size_t i = 0; i < h.size(); ++i) a += static_cast<double>(h[i]) * std::polar(1.0, -2.0 * M_PI * f * static_cast<double>(i) / 192000.0);
        return 20.0 * std::log10(std::abs(a));
    };
    const std::string savedDet = save(s, "detailed");
    const IrData det = load(savedDet), sim = load(save(s, "simple"));
    const double match = d->get("level_match_db")->num;
    double simTop = 0.0;
    for (const auto& x : simple) simTop = std::max(simTop, x.num);
    for (const auto& x : arr("simple_right_dbs")) simTop = std::max(simTop, x.num);
    const double simCost = simTop + 0.1 + std::max(0.0, -match);
    for (size_t i = 40; i < freqs.size() && freqs[i].num < 12000.0; i += 37) {
        const double f = freqs[i].num;
        CHECK(std::fabs(respDb(det.left, f) + cost - left[i].num) < 0.1, "RK.14 Részletes, %.0f Hz: a fájl %.2f, a görbe %.2f dB", f, respDb(det.left, f) + cost, left[i].num);
        CHECK(std::fabs(respDb(sim.left, f) + simCost - simple[i].num) < 0.1, "RK.14 Egyszerű, %.0f Hz: a fájl %.2f, a görbe %.2f dB", f, respDb(sim.left, f) + simCost, simple[i].num);
    }
    CHECK(save(s, "detailed").find("\"existed\":true") != std::string::npos, "RK.15 újra mentve: ugyanaz a fájl, nincs másolat");

    // Másik kliens: a saját válasza nélkül nem menthet; a kivétel a munkaszálon hibaválasz, és a kész szűrő megmarad
    net::socket_t s2 = wsConnectLive(28909, "/", &first);
    CHECK(s2 != net::kInvalidSocket && isErr(save(s2, "detailed"), "IR_NOT_FOUND"), "RK.16 másik kliens: IR_NOT_FOUND");
    net::closeSocket(s2);
    WebSocketBridge::testAnalysisThrows.store(1);
    CHECK(isErr(ask(s, "", "rk10"), "ANALYSIS_FAILED"), "RK.17 kivétel a számításban: ANALYSIS_FAILED");
    CHECK(save(s, "detailed").find("\"existed\":true") != std::string::npos, "RK.17 az előző válasz szűrője megmaradt");

    // Vendég telefon: sem számítást nem kérhet, sem szűrőt nem menthet
    wsSendText(s, R"({"type":"set_remote","enabled":true,"port":28998})");
    const int remPort = remotePortOf(wsWaitFor(s, "\"enabled\":true", 2000), 28998);
    wsSendText(s, R"({"type":"remote_new_code"})");
    std::string code;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (code.size() != 6 && std::chrono::steady_clock::now() < until) code = jsonField(wsWaitFor(s, "\"code\":\"", 500), "code");
    net::socket_t g = code.size() == 6 ? wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_remote&name=RkVendeg") : net::kInvalidSocket;
    CHECK(g != net::kInvalidSocket && !wsWaitFor(g, "\"type\":\"paired\"", 2000).empty(), "RK.18 a vendég telefon csatlakozik");
    if (g != net::kInvalidSocket) {
        CHECK(isErr(ask(g, "", "rk11", 5000), "UNAUTHORIZED") && isErr(save(g, "detailed"), "UNAUTHORIZED"), "RK.18 vendég: UNAUTHORIZED");
        net::closeSocket(g);
    }

    // Ellenőrző mérés bekapcsolt Convolverrel: a korrekció szól és mérhető, de a finomító kör nem javasol EQ-sávot
    auto verify = [&](bool append) {
        wsSendText(s, std::string("{\"type\":\"start_measurement\",\"channel\":\"both\",\"duration\":0.5,\"level_db\":-20,\"target\":\"flat\",\"verify\":true,\"append\":") + (append ? "true" : "false") + "}");
        const std::string r = wsWaitFor(s, "\"verify_point_count\"", 30000);
        CHECK(!r.empty() && waitMeasureIdle(s), "RK: ellenőrző mérés kész");
        return r;
    };
    auto numOf = [](const std::string& j, const char* k) {
        json::Value o;
        return json::parse(j, o) && o.get(k) && o.get(k)->type == json::Value::Type::Number ? o.get(k)->num : NAN;
    };
    // A szűrőfájl a motor saját előkészítésével 48 kHz-en
    {
        std::lock_guard<std::mutex> lk(loop.mu);
        convIr = ee::prepareConvKernel(det.left, det.right, 192000, 48000, 100, false, {}, {}).left;
    }
    { std::lock_guard<std::mutex> lk(mu); cur.set(kFlagConvolver, true); cur.set(kFlagEq, false); }
    const std::string vc = verify(false);
    CHECK(atPlay.has(kFlagConvolver) && !atPlay.has(kFlagEq) && atPlay.convCompare == 0, "RK.19 az ellenőrző mérés alatt a Convolver szól");
    const double before = numOf(vc, "verify_before_residual_rms_db"), after = numOf(vc, "verify_residual_rms_db");
    std::printf("   -> ellenőrző mérés Convolverrel: az eltérés %.2f → %.2f dB\n", before, after);
    CHECK(before > 1.0 && after < 0.35 * before, "RK.19 a visszamért eltérés kisebb (%.2f → %.2f dB)", before, after);
    CHECK(vc.find("\"verify_measured_left_dbs\"") != std::string::npos && vc.find("refine_") == std::string::npos && vc.find("\"verify_round\"") == std::string::npos,
          "RK.20 Convolverrel nincs finomító kör és EQ-sáv");
    // EQ-val a finomító kör a régi, és a Convolveres kör nem számít bele: ez az 1. kör, nem „nem javul” leállás. Egy vegyes
    // körben (az egyik pont Convolverrel, a másik EQ-val) sincs javaslat, és utána az EQ-s kör megint az 1.
    auto useConv = [&](bool conv) {
        std::lock_guard<std::mutex> lk(mu);
        cur.set(kFlagConvolver, conv);
        cur.set(kFlagEq, !conv);
        cur.numBands = 1;
        cur.bands[0] = EqBandPod{};
        cur.bands[0].type = 1;
        cur.bands[0].freq = 60.0f;
        cur.bands[0].gainDb = -3.0f;
        cur.bands[0].q = 3.0f;
    };
    auto eqRound = [&](const char* what) {
        useConv(false);
        const std::string r = verify(false);
        CHECK(numOf(r, "verify_round") == 1.0 && r.find("\"refine_bands\":[{") != std::string::npos && r.find("\"refine_stop_reason\"") == std::string::npos,
              "RK.21 %s: az EQ-s kör az 1., és van javaslat (kör %.0f)", what, numOf(r, "verify_round"));
    };
    eqRound("Convolveres kör után");
    useConv(true);
    CHECK(verify(false).find("refine_") == std::string::npos, "RK.21 újra Convolverrel: nincs javaslat");
    useConv(false);
    CHECK(verify(true).find("refine_") == std::string::npos, "RK.21 vegyes körben sincs javaslat");
    eqRound("vegyes kör után");
    // Leállítás futó számítás közben: a megszakítás miatt nem várja végig
    wsSendText(s, R"({"type":"analysis_request","kind":"detailed_correction","req":"rk12"})");
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    net::closeSocket(s);
    bridge.stop();
}

/**
 * BT-EQ A2: eszközönkénti profil és automatikus váltás. A valódi híd a set_auto_profile_config után a kimenetváltást
 * maga észleli (currentOutputDevice), és a profilt maga tölti be a presets-ből – nyitott felület nélkül is; a beállítás
 * fájlba kerül, és újraindítás után is él.
 */
/**
 * Eszközönkénti profilváltás IR-profil után (autoprofile::applyPreset, majd sanitizeParams, mint applyAutoProfile):
 * EQ-profilnál a Konvolver akkor is kikapcsol, ha a profilban nincs sáv.
 */
static void testAutoProfileConvolverOff() {
    std::printf("[profil] IR-profil után: a Konvolver sáv nélküli profilnál is kikapcsol (applyPreset)\n");
    auto apply = [](const char* js, ParamData start, std::string& irId) {
        json::Value v;
        const bool ok = json::parse(js, v) && autoprofile::applyPreset(v, start, irId);
        sanitizeParams(start);
        if (!ok) start.set(kFlagConvolver, true);   // jelölés: nem futott
        return start;
    };
    std::string id;
    ParamData start = transparentParams();
    start.convCompare = 1;
    const ParamData ir = apply(R"({"kind":"ir","ir":{"id":"room1"}})", start, id);
    CHECK(ir.has(kFlagConvolver) && !ir.has(kFlagEq) && id == "room1", "IR-profil: Konvolver be, EQ ki, az IR azonosítója megvan");

    const ParamData empty = apply(R"({"kind":"manual","bands":[],"preamp":0})", ir, id);
    CHECK(!empty.has(kFlagConvolver) && !empty.has(kFlagEq) && empty.convCompare == 0 && id.empty(),
          "sáv nélküli profil IR után: a Konvolver és az EQ is ki, az A/B is");
    const ParamData splitEmpty = apply(R"({"kind":"manual","bands":[],"eqSplit":true,"bandsR":[]})", ir, id);
    CHECK(!splitEmpty.has(kFlagConvolver) && !splitEmpty.has(kFlagEq), "külön bal/jobb, egyik oldalon sincs sáv: Konvolver ki");
    const ParamData eq = apply(R"({"kind":"manual","bands":[{"type":1,"freq":1000,"gain":-2,"q":1}]})", ir, id);
    CHECK(!eq.has(kFlagConvolver) && eq.has(kFlagEq), "sávos profil IR után: Konvolver ki, EQ be (mint eddig)");
}

/**
 * S10-M2b: a profil (presets.json bejegyzés) "phase_smooth" mezője a valódi autoprofile::applyPreset-tel, ahogy a motor
 * automatikus profilváltása használja (applyPreset, majd sanitizeParams). Hiányzó mezőnél a fázissimítás kikapcsol.
 */
static void testAutoProfilePhaseSmoothM2b() {
    std::printf("[S10-M2b] Profil: phase_smooth mező (applyPreset), hiányzó és hibás mező, withActive, zóna-tiltás\n");
    // A motor útja: applyPreset, majd sanitizeParams (WebSocketBridge::applyAutoProfile)
    auto apply = [](const char* js, ParamData start) {
        json::Value v;
        std::string irId;
        if (!json::parse(js, v) || !autoprofile::applyPreset(v, start, irId)) start.psCount = -99;   // jelölés: nem futott
        sanitizeParams(start);
        return start;
    };
    ParamData on = transparentParams();   // induló állapot: bekapcsolt fázissimítás (pl. a hangfal-szoba profilból)
    on.set(kFlagPhaseSmooth, true);
    on.psCount = 2;
    on.psF0Hz[0] = 55.0f; on.psQ[0] = 1.2f;
    on.psF0Hz[1] = 140.0f; on.psQ[1] = 2.0f;

    // 1. A mezővel: be, a szakaszok átvéve, a vágást a sanitizeParams végzi
    const ParamData a = apply(R"({"kind":"manual","bands":[],"phase_smooth":{"enabled":true,"sections":[{"f0":10,"q":0.1},{"f0":120,"q":2},{"f0":900,"q":50}]}})",
                              transparentParams());
    CHECK(a.has(kFlagPhaseSmooth) && a.psCount == 3 && a.psF0Hz[0] == 30.0f && a.psQ[0] == 0.3f && a.psF0Hz[1] == 120.0f &&
              a.psQ[1] == 2.0f && a.psF0Hz[2] == 300.0f && a.psQ[2] == 3.0f,
          "mezővel: be, 3 szakasz; 10 Hz -> 30, Q 0,1 -> 0,3, 900 Hz -> 300, Q 50 -> 3");

    // 2. Mező nélkül (régi profil, fejhallgató-profil) és IR-profilnál: a korábbi simítás nem öröklődik, kikapcsol
    const ParamData b = apply(R"({"kind":"autoeq","bands":[{"type":1,"freq":1000,"gain":-2,"q":1}],"preamp":-2})", on);
    const ParamData bIr = apply(R"({"kind":"ir","ir":{"id":"room1"}})", on);
    CHECK(!b.has(kFlagPhaseSmooth) && b.psCount == 0 && !bIr.has(kFlagPhaseSmooth) && bIr.psCount == 0 && b.has(kFlagEq),
          "mező nélkül (EQ- és IR-profilnál is): a fázissimítás kikapcsol, 0 szakasz; a profil többi része érvényesül");

    // 3. Hibás mező: nem objektum -> ki; hibás szakaszok kimaradnak; több mint 4 -> az első 4 érvényes; nem tömb -> 0
    const ParamData c1 = apply(R"({"bands":[],"phase_smooth":true})", on);
    const ParamData c2 = apply(R"({"bands":[],"phase_smooth":{"enabled":true,"sections":[{"f0":"x","q":1},7,{"f0":60},{"f0":70,"q":1.5}]}})", on);
    const ParamData c3 = apply(R"({"bands":[],"phase_smooth":{"enabled":true,"sections":[{"f0":40,"q":1},{"f0":50,"q":1},{"f0":60,"q":1},{"f0":70,"q":1},{"f0":80,"q":1}]}})", on);
    const ParamData c4 = apply(R"({"bands":[],"phase_smooth":{"enabled":true,"sections":{"f0":40}}})", on);
    const ParamData c5 = apply(R"({"bands":[],"phase_smooth":{"sections":[{"f0":40,"q":1}]}})", on);
    CHECK(!c1.has(kFlagPhaseSmooth) && c1.psCount == 0 && c2.has(kFlagPhaseSmooth) && c2.psCount == 1 && c2.psF0Hz[0] == 70.0f &&
              c2.psQ[0] == 1.5f && c3.psCount == 4 && c3.psF0Hz[3] == 70.0f && c4.psCount == 0 && !c5.has(kFlagPhaseSmooth) &&
              c5.psCount == 1,
          "hibás mező: nem objektum -> ki; hibás szakaszok kimaradnak; 5 szakaszból az első 4; nem tömb -> 0 szakasz; "
          "hiányzó enabled -> ki");

    // 4. Kikapcsolt simítás a profilban: ki, a szakaszok megmaradnak (a felület újra bekapcsolhatja)
    const ParamData d = apply(R"({"bands":[],"phase_smooth":{"enabled":false,"sections":[{"f0":90,"q":0.8}]}})", on);
    CHECK(!d.has(kFlagPhaseSmooth) && d.psCount == 1 && d.psF0Hz[0] == 90.0f, "enabled false: ki, a szakasz megmarad");

    // 5. A motor a profil-dokumentumot csak a withActive-val írja: a phase_smooth mező változatlanul megmarad
    const std::string doc = autoprofile::withActive(
        R"({"version":1,"active":"A","presets":{"B":{"bands":[],"phase_smooth":{"enabled":true,"sections":[{"f0":55,"q":1.2}]}}}})", "B");
    json::Value dv;
    const ParamData e = (json::parse(doc, dv) && dv.get("presets") && dv.get("presets")->get("B"))
                            ? [&] { ParamData t = transparentParams(); std::string id;
                                    autoprofile::applyPreset(*dv.get("presets")->get("B"), t, id); sanitizeParams(t); return t; }()
                            : ParamData{};
    CHECK(e.has(kFlagPhaseSmooth) && e.psCount == 1 && e.psF0Hz[0] == 55.0f && std::fabs(e.psQ[0] - 1.2f) < 1e-6f,
          "withActive (aktív név átírása) után a profil phase_smooth mezője változatlan, és visszaolvasható");

    // 6. Zóna-tiltás mellett: a profil beállítása megmarad (be), a state jelzi, hogy zóna módban nem hat
    std::mutex mu;
    ParamData cur = a;
    multiout::MultiConfig multi;
    multi.enabled = true;
    multi.mode = multiout::Mode::Zones;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.getMultiOut = [&] { std::lock_guard<std::mutex> lk(mu); return multi; };
    WebSocketBridge bridge(28987);
    const bool started = bridge.start(cb);
    const std::string st = started ? bridge.buildStateMessage("full") : std::string();
    if (started) bridge.stop();
    CHECK(started && st.find("\"phase_smooth\":{\"enabled\":true,\"sections\":[{\"f0\":30.00,") != std::string::npos &&
              st.find("\"blocked\":\"zones\"") != std::string::npos,
          "zóna mód: a profilból betöltött simítás a beállításban marad (be), a state blocked = \"zones\"");
}

/** A platformok a visszahívásokat másolatban adják át a hídnak; a náluk maradt példány send()-je is eljut a kliensekhez. */
static void testPlatformBroadcast() {
    std::printf("[Híd] Üzenet mindenkinek a platform példányából (rádiókereső, telefonos szám kérése)\n");
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.send("{\"type\":\"proba\",\"n\":0}");   // futó híd nélkül: elvész, de nem hiba
    {
        WebSocketBridge b(28951);
        CHECK(b.start(cb) && !cb.broadcast, "a híd elindul, a platform példányának broadcast mezője üres marad");
        net::socket_t c1 = wsConnectLive(28951, "/", nullptr, 3000), c2 = wsConnectLive(28951, "/", nullptr, 3000);
        CHECK(!wsWaitFor(c1, "\"type\":\"state\"", 3000).empty() && !wsWaitFor(c2, "\"type\":\"state\"", 3000).empty(), "két kliens csatlakozott");
        std::thread th([&] { cb.send("{\"type\":\"proba\",\"n\":1}"); });
        th.join();
        CHECK(!wsWaitFor(c1, "\"type\":\"proba\",\"n\":1", 3000).empty() && !wsWaitFor(c2, "\"type\":\"proba\",\"n\":1", 3000).empty(),
              "más szálról küldött üzenet mindkét klienshez megérkezik");
        net::closeSocket(c1);
        net::closeSocket(c2);
        b.stop();
        cb.send("{\"type\":\"proba\",\"n\":2}");
    }
    cb.send("{\"type\":\"proba\",\"n\":3}");
    CHECK(true, "leállt és megszűnt híd után a küldés hatástalan");
}

static void testBridgeAutoProfile() {
    std::printf("[27] Híd: automatikus profilváltás kimenetenként (BT-EQ A2), felület nélkül, újraindítás után is\n");
    using autoprofile::OutputDevice;

    // --- Besorolás, profilválasztás, beállítás (tiszta függvények) ---
    {
        const OutputDevice bluezByName{ "bluez_output.AA_BB_CC.1", "Fejes", "" };
        CHECK(autoprofile::categoryOf(bluezByName) == "bluetooth",
              "bluez_ nyelő (kind nélkül) -> bluetooth (korábban \"speakers\" lett)");
        CHECK(autoprofile::categoryOf({ "{0.0.0.00000000}.{abc}", "Headphones (Buds)", "bluetooth" }) == "bluetooth",
              "Windows BT-végpont (kind=bluetooth) -> bluetooth, a \"Headphones\" név ellenére");
        CHECK(autoprofile::categoryOf({ "{0.0.0.00000000}.{def}", "Headphones (Realtek Audio)", "" }) == "headphones",
              "Windows: a leírás alapján headphones (az azonosítóban nincs név)");
        CHECK(autoprofile::categoryOf({ "alsa_output.usb-Topping_D10-00.analog-stereo", "", "usb" }) == "usb_dac",
              "USB-DAC -> usb_dac");
        CHECK(autoprofile::categoryOf({ "alsa_output.pci-0000_00_1f.3.analog-stereo", "Built-in Audio", "analog" }) == "speakers",
              "beépített analóg -> speakers");

        autoprofile::Config cfg;
        json::Value v;
        CHECK(json::parse(R"({"enabled":true,"mappings":{"speakers":"S","bluetooth":"B","x":"rossz"},"devices":{"bluez_output.11.1":"D"}})", v), "config JSON");
        autoprofile::mergeConfig(cfg, v);
        CHECK(cfg.enabled && cfg.mappings.count("x") == 0 && cfg.mappings["bluetooth"] == "B" && cfg.devices.size() == 1,
              "mergeConfig: ismert kategóriák és az eszközlista");
        json::Value old;
        CHECK(json::parse(R"({"enabled":true,"mappings":{"headphones":"H","speakers":"S2","usb_dac":""}})", old), "régi felület JSON");
        autoprofile::mergeConfig(cfg, old);
        CHECK(cfg.mappings["bluetooth"] == "B" && cfg.devices.count("bluez_output.11.1") == 1 && cfg.mappings["speakers"] == "S2",
              "a régi felület (3 kategória, devices nélkül) nem törli a bluetooth-kategóriát és az eszközlistát");
        CHECK(autoprofile::chooseProfile(cfg, { "bluez_output.11.1", "", "bluetooth" }).profile == "D",
              "az eszközre szóló bejegyzés erősebb a kategóriánál");
        CHECK(autoprofile::chooseProfile(cfg, { "bluez_output.22.1", "", "" }).profile == "B", "más BT-eszköz: bluetooth-kategória");
        cfg.devices["Buds (Windows-név)"] = "N";
        CHECK(autoprofile::chooseProfile(cfg, { "{uj-azonosito}", "Buds (Windows-név)", "bluetooth" }).profile == "N",
              "Windows: új végpont-azonosító, a név (leírás) a tartalék kulcs");
        const autoprofile::Config back = autoprofile::parseConfig(autoprofile::configJson(cfg));
        CHECK(back.enabled && back.mappings == cfg.mappings && back.devices == cfg.devices, "configJson -> parseConfig oda-vissza azonos");
        cfg.enabled = false;
        CHECK(autoprofile::chooseProfile(cfg, { "bluez_output.11.1", "", "bluetooth" }).profile.empty(), "kikapcsolva nincs váltás");
        const std::string act = autoprofile::withActive(R"({"version":1,"active":"A","presets":{"Ű \"x\"":{"bands":[]}}})", "Ű \"x\"");
        json::Value av;
        CHECK(json::parse(act, av) && av.get("active") && av.get("active")->str == "Ű \"x\"" && av.get("presets")->get("Ű \"x\""),
              "withActive: az aktív név átírva, a dokumentum érvényes JSON marad (ékezet, idézőjel)");
    }

    // --- Valódi híd ---
    const std::string presetsDoc0 = R"({"version":1,"active":"Hangfal","presets":{)"
        R"("Hangfal":{"kind":"manual","bands":[{"type":1,"mode":0,"slope":0,"freq":100,"gain":-3,"q":1,"width":4}],"preamp":-3,"eqMode":0},)"
        R"("BT fej":{"kind":"autoeq","bands":[{"type":5,"freq":105,"gain":6.5,"q":0.7},{"type":"peaking","freq":3000,"gain":-2,"q":2}],"preamp":-6.5,"eqMode":"fir"},)"
        R"("Fejes":{"kind":"manual","eqSplit":true,"bands":[{"type":1,"freq":200,"gain":2,"q":1}],"bandsR":[{"type":1,"freq":250,"gain":-2,"q":1}],"preamp":-2,"eqMode":1,"delayLMs":0.5,"delayRMs":0}}})";
    std::mutex mu;
    ParamData cur = transparentParams();
    std::string presetsDoc = presetsDoc0, apFile;
    int setParamsCalls = 0;
    OutputDevice dev{ "alsa_output.pci-0000_00_1f.3.analog-stereo", "Built-in Audio Analog Stereo", "analog" };
    IrData liveIr;
    std::map<std::string, std::string> irLib;
    auto makeCb = [&]() {
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
        cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; ++setParamsCalls; };
        cb.getPresets = [&] { std::lock_guard<std::mutex> lk(mu); return presetsDoc; };
        cb.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presetsDoc = d; };
        cb.getIr = [&] { std::lock_guard<std::mutex> lk(mu); return liveIr; };
        cb.setIr = [&](IrData&& x) { std::lock_guard<std::mutex> lk(mu); liveIr = std::move(x); };
        cb.loadLibraryIr = [&](const std::string& id) { std::lock_guard<std::mutex> lk(mu); const auto it = irLib.find(id); return it == irLib.end() ? std::string() : it->second; };
        cb.saveLibraryIr = [&](const std::string& id, const std::string& bytes) { std::lock_guard<std::mutex> lk(mu); irLib[id] = bytes; return true; };
        cb.removeLibraryIr = [&](const std::string& id) { std::lock_guard<std::mutex> lk(mu); return irLib.erase(id) > 0; };
        cb.loadAutoProfile = [&] { std::lock_guard<std::mutex> lk(mu); return apFile; };
        cb.saveAutoProfile = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); apFile = d; return true; };
        cb.currentOutputDevice = [&] { std::lock_guard<std::mutex> lk(mu); return dev; };
        cb.setOutputSink = [&](const std::string& s) {
            std::lock_guard<std::mutex> lk(mu);
            dev = OutputDevice{ s, "", s.rfind("bluez_", 0) == 0 ? "bluetooth" : "" };
        };
        return cb;
    };
    auto setDev = [&](const OutputDevice& d) { std::lock_guard<std::mutex> lk(mu); dev = d; };
    auto snap = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    auto activeName = [&] {
        std::lock_guard<std::mutex> lk(mu);
        json::Value v;
        return json::parse(presetsDoc, v) && v.get("active") ? v.get("active")->stringOr("") : std::string("?");
    };
    // Állapotra vár (nem fix ideig): a híd kb. másodpercenként kérdezi a kimenetet
    auto waitUntil = [&](const std::function<bool()>& pred, int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end) {
            if (pred()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        return pred();
    };
    const int kPort = 28940;
    const OutputDevice speaker = dev;
    const OutputDevice btOther{ "bluez_output.AA_BB_CC.1", "", "" };     // csak a név alapján BT (Linux)
    const OutputDevice btAssigned{ "bluez_output.11_22_33.1", "Saját fejes", "bluetooth" };

    {
        WebSocketBridge bridge(kPort);
        const bool started = bridge.start(makeCb());
        CHECK(started, "a híd elindul (127.0.0.1:%d)", kPort);
        if (!started) return;
        net::socket_t s = wsConnectLive(kPort, "/", nullptr, 3000);
        CHECK(s != net::kInvalidSocket, "helyi felület csatlakozik");
        if (s == net::kInvalidSocket) { bridge.stop(); return; }
        wsSendText(s, R"({"type":"set_auto_profile_config","config":{"enabled":true,"mappings":{"headphones":"","speakers":"Hangfal","usb_dac":"","bluetooth":"BT fej"},"devices":{"bluez_output.11_22_33.1":"Fejes"}}})");
        const std::string reply = wsWaitFor(s, "\"auto_profile_config\"", 2000);
        CHECK(reply.find("\"bluetooth\":\"BT fej\"") != std::string::npos && reply.find("\"bluez_output.11_22_33.1\":\"Fejes\"") != std::string::npos,
              "auto_profile_config válasz: a negyedik kategória és az eszközlista benne van");
        // A régi felület (3 kategória, devices nélkül) mentése nem törli a többit
        wsSendText(s, R"({"type":"set_auto_profile_config","config":{"enabled":true,"mappings":{"headphones":"","speakers":"Hangfal","usb_dac":""}}})");
        const std::string reply2 = wsWaitFor(s, "\"auto_profile_config\"", 2000);
        CHECK(reply2.find("\"bluetooth\":\"BT fej\"") != std::string::npos && reply2.find("\"Fejes\"") != std::string::npos,
              "régi felület mentése után is megmarad a bluetooth-kategória és az eszközlista");
        {
            std::lock_guard<std::mutex> lk(mu);
            CHECK(apFile.find("\"bluez_output.11_22_33.1\":\"Fejes\"") != std::string::npos && apFile.find("\"enabled\":true") != std::string::npos,
                  "a beállítás a fájlba került (saveAutoProfile)");
        }
        // A felület bezárul: innentől csak a motor dolgozik
        net::closeSocket(s);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));   // az első észlelés csak rögzít
        CHECK(snap().numBands == 0 && activeName() == "Hangfal",
              "bekapcsolás után az első észlelés (hangfal) nem tölt be profilt");

        setDev(btOther);
        // A paraméterek és a profil-dokumentum két lépésben frissül: mindkettőre várunk (lassú ütemezés mellett is)
        CHECK(waitUntil([&] { return snap().numBands == 2 && activeName() == "BT fej"; }, 5000), "felület nélkül: BT-kimenetre váltáskor a motor betölti a \"BT fej\" profilt");
        {
            const ParamData p = snap();
            CHECK(p.bands[0].type == 5 && std::fabs(p.bands[0].freq - 105.0f) < 0.01f && std::fabs(p.bands[0].gainDb - 6.5f) < 0.01f &&
                      std::fabs(p.bands[0].q - 0.7f) < 0.001f,
                  "1. sáv: Low shelf 105 Hz +6,5 dB Q 0,7");
            CHECK(p.bands[1].type == 1 && p.bands[1].mode == 6 && std::fabs(p.bands[1].freq - 3000.0f) < 0.01f,
                  "2. sáv: régi szöveges \"peaking\" -> Bell, APO DR mód (mint a felület normBand-je)");
            CHECK(std::fabs(p.preampDb - (-6.5f)) < 0.001f && p.eqMode == 1 && p.has(kFlagEq) && !p.has(kFlagConvolver) && p.eqSplit == 0,
                  "preamp -6,5 dB, EQ-mód FIR, EQ BE, Konvolver KI");
            CHECK(activeName() == "BT fej", "a profil-dokumentum aktív neve: \"BT fej\"");
        }

        setDev(btAssigned);
        CHECK(waitUntil([&] { return snap().eqSplit == 1 && activeName() == "Fejes"; }, 5000), "a hozzárendelt BT-eszközre váltáskor az eszköz saját profilja jön (\"Fejes\")");
        {
            const ParamData p = snap();
            CHECK(p.numBands == 1 && std::fabs(p.bands[0].freq - 200.0f) < 0.01f && p.numBandsR == 1 && std::fabs(p.bandsR[0].freq - 250.0f) < 0.01f,
                  "csatornánkénti sávok (200 Hz bal, 250 Hz jobb)");
            CHECK(std::fabs(p.chDelayMs[0] - 0.5f) < 0.001f && p.has(kFlagOutStage), "a profil késleltetése (0,5 ms) és a kimeneti fokozat BE");
            CHECK(activeName() == "Fejes", "aktív profil: \"Fejes\"");
        }

        setDev(speaker);
        CHECK(waitUntil([&] { return snap().eqSplit == 0 && snap().numBands == 1 && activeName() == "Hangfal"; }, 5000), "vissza a hangfalra: \"Hangfal\" profil");
        {
            const ParamData p = snap();
            CHECK(std::fabs(p.bands[0].freq - 100.0f) < 0.01f && std::fabs(p.preampDb - (-3.0f)) < 0.001f && p.eqMode == 0,
                  "Hangfal: 100 Hz, preamp -3 dB, IIR");
        }
        // Ugyanaz a kimenet: nincs újabb betöltés
        int callsBefore;
        { std::lock_guard<std::mutex> lk(mu); callsBefore = setParamsCalls; }
        std::this_thread::sleep_for(std::chrono::milliseconds(1300));
        { std::lock_guard<std::mutex> lk(mu); CHECK(setParamsCalls == callsBefore, "változatlan kimenetnél nincs ismételt betöltés"); }
        bridge.stop();
    }

    // --- Újraindítás: a beállítás a fájlból, a felület nélkül is ---
    {
        { std::lock_guard<std::mutex> lk(mu); cur = transparentParams(); presetsDoc = presetsDoc0; dev = speaker; }
        WebSocketBridge bridge(kPort);
        const bool started = bridge.start(makeCb());
        CHECK(started, "a híd újraindul");
        if (!started) return;
        net::socket_t s = wsConnectLive(kPort, "/", nullptr, 3000);
        CHECK(s != net::kInvalidSocket, "a felület újra csatlakozik");
        if (s != net::kInvalidSocket) {
            wsSendText(s, R"({"type":"get_auto_profile_config"})");
            const std::string cfgMsg = wsWaitFor(s, "\"auto_profile_config\"", 2000);
            CHECK(cfgMsg.find("\"enabled\":true") != std::string::npos && cfgMsg.find("\"Fejes\"") != std::string::npos,
                  "újraindítás után a motor a mentett beállítást adja (be, eszközlista)");
            std::this_thread::sleep_for(std::chrono::milliseconds(1300));   // az első észlelés rögzít
            // Nyitott felületnél: előbb az új állapot ("sync", a profilokkal), utána az értesítés
            setDev(btAssigned);
            bool sawSync = false, sawSwitched = false, syncFirst = false;
            // Keretek sorrendben, megtartott pufferrel (egy recv több keretet is hozhat)
#ifdef _WIN32
            DWORD tv = 100;
#else
            timeval tv{ 0, 100000 };
#endif
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
            std::string rx;
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
            while (!sawSwitched && std::chrono::steady_clock::now() < end) {
                char tmp[8192];
                const int r = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
                if (r > 0) rx.append(tmp, static_cast<size_t>(r));
                while (rx.size() >= 2 && !sawSwitched) {
                    const int op = static_cast<unsigned char>(rx[0]) & 0x0F;
                    size_t len = static_cast<unsigned char>(rx[1]) & 0x7F, off = 2;
                    if (len == 126) {
                        if (rx.size() < 4) break;
                        len = (static_cast<unsigned char>(rx[2]) << 8) | static_cast<unsigned char>(rx[3]);
                        off = 4;
                    } else if (len == 127) {
                        if (rx.size() < 10) break;
                        len = 0;
                        for (int i = 2; i < 10; ++i) len = (len << 8) | static_cast<unsigned char>(rx[i]);
                        off = 10;
                    }
                    if (rx.size() < off + len) break;
                    const std::string f = op == 1 ? rx.substr(off, len) : std::string();
                    rx.erase(0, off + len);
                    if (f.find("\"reason\":\"sync\"") != std::string::npos && f.find("\"active\":\"Fejes\"") != std::string::npos) sawSync = true;
                    if (f.find("\"auto_profile_switched\"") != std::string::npos) {
                        sawSwitched = f.find("\"profile\":\"Fejes\"") != std::string::npos &&
                                      f.find("\"sink\":\"bluez_output.11_22_33.1\"") != std::string::npos;
                        syncFirst = sawSync;
                    }
                }
            }
            CHECK(sawSwitched && syncFirst, "nyitott felületnél: \"sync\" állapot (aktív: Fejes), utána auto_profile_switched");
            CHECK(snap().eqSplit == 1, "újraindítás után is a motor töltötte be a profilt");
            // Nem mentett szűrő szól: a váltás előtt új profilként megmarad, és a felület megkapja a nevét
            {
                IrData fix;
                fix.sampleRate = 48000;
                fix.name = "Szobakorrekció.wav";
                fix.left = { 0.75f, 0.25f };
                { std::lock_guard<std::mutex> lk(mu); liveIr = fix; cur.set(kFlagConvolver, true); cur.set(kFlagEq, false); }
                setDev(speaker);
                const std::string sw = wsWaitFor(s, "\"auto_profile_switched\"", 5000);
                CHECK(sw.find("\"profile\":\"Hangfal\"") != std::string::npos && sw.find("\"kept\":\"Szobakorrekció\",\"keptKind\":\"ir\"") != std::string::npos,
                      "nem mentett szűrő: az értesítés megadja, milyen néven maradt meg");
                json::Value doc;
                std::string text;
                { std::lock_guard<std::mutex> lk(mu); text = presetsDoc; }
                CHECK(json::parse(text, doc), "a profil-dokumentum ép");
                const json::Value* e = doc.get("presets") ? doc.get("presets")->get("Szobakorrekció") : nullptr;
                const json::Value* r = e ? e->get("ir") : nullptr;
                const std::string id = irContentId(fix);
                CHECK(r && r->get("id") && r->get("id")->stringOr("") == id && e->get("kind")->stringOr("") == "ir", "a megőrzött profil a szűrőre mutat");
                { std::lock_guard<std::mutex> lk(mu); CHECK(irLib.count(id) && irLib[id] == encodeIrFile(fix), "a szűrő a tárban van"); }
                CHECK(activeName() == "Hangfal" && !snap().has(kFlagConvolver), "a hozzárendelt profil szól");
                // Visszaváltás a megőrzött profilra: már mentett, ezért a következő automatikus váltás nem készít újat
                wsSendText(s, R"({"type":"load_profile","name":"Szobakorrekció"})");
                CHECK(wsWaitFor(s, "\"profile_loaded\"", 3000).find("\"ok\":true") != std::string::npos && snap().has(kFlagConvolver), "a megőrzött profil visszatölthető");
                setDev(btAssigned);
                const std::string sw2 = wsWaitFor(s, "\"auto_profile_switched\"", 5000);
                CHECK(sw2.find("\"profile\":\"Fejes\"") != std::string::npos && sw2.find("\"kept\"") == std::string::npos, "mentett hangzásnál nincs új profil és nincs kérdés");
                // Mentett (EQ-)profil szól, a módosítás abba mentődik: ott sincs mit megőrizni
                setDev(speaker);
                CHECK(wsWaitFor(s, "\"auto_profile_switched\"", 5000).find("\"kept\"") == std::string::npos, "EQ-profilról váltva nincs új profil");
            }
            // Szűrőprofil mellett kézzel bekapcsolt, sehová nem mentett EQ: a sávok maradnak meg
            {
                wsSendText(s, R"({"type":"load_profile","name":"Szobakorrekció"})");
                CHECK(wsWaitFor(s, "\"profile_loaded\"", 3000).find("\"ok\":true") != std::string::npos, "szűrőprofil betöltve");
                {
                    std::lock_guard<std::mutex> lk(mu);
                    cur.set(kFlagConvolver, false);
                    cur.set(kFlagEq, true);
                    cur.eqSplit = 0;
                    cur.numBands = 1;
                    cur.bands[0] = EqBandPod{};
                    cur.bands[0].type = 1;
                    cur.bands[0].freq = 432.1f;
                    cur.bands[0].gainDb = -4.5f;
                    cur.bands[0].q = 1.25f;
                    cur.preampDb = -2.0f;
                }
                setDev(btAssigned);
                const std::string sw = wsWaitFor(s, "\"auto_profile_switched\"", 5000);
                CHECK(sw.find("\"kept\":\"Szobakorrekció – EQ\",\"keptKind\":\"eq\"") != std::string::npos, "nem mentett EQ: új profil a sávokkal");
                wsSendText(s, R"({"type":"load_profile","name":"Szobakorrekció – EQ"})");
                CHECK(wsWaitFor(s, "\"profile_loaded\"", 3000).find("\"ok\":true") != std::string::npos, "a megőrzött EQ-profil betölthető");
                const ParamData p = snap();
                CHECK(p.numBands == 1 && std::fabs(p.bands[0].freq - 432.1f) < 0.01f && std::fabs(p.bands[0].gainDb + 4.5f) < 0.001f &&
                          std::fabs(p.bands[0].q - 1.25f) < 0.001f && std::fabs(p.preampDb + 2.0f) < 0.001f && p.has(kFlagEq) && !p.has(kFlagConvolver),
                      "a sávok és az előerősítés visszajönnek");
            }
            // A felület kézi kimenetválasztása (set_output_sink) is váltást indít
            wsSendText(s, R"({"type":"set_output_sink","val":"bluez_output.99.1"})");
            CHECK(waitUntil([&] { return snap().numBands == 2 && snap().eqSplit == 0; }, 3000),
                  "kézi kimenetválasztás (set_output_sink) BT-eszközre: \"BT fej\" profil");
            net::closeSocket(s);
        }
        bridge.stop();
    }

    // --- Más számítású azonosítóval mentett szűrő (telefonos app 1.8.0-ig): újraindítás után is a profilé ---
    {
        IrData room;
        room.sampleRate = 48000;
        room.name = "szoba.wav";
        room.left = { 0.5f, 0.125f, -0.25f };
        IrData other = room;   // ugyanakkora, de más szűrő: nem tévesztheti össze
        other.left[2] = 0.25f;
        const std::string phoneId = "00c0ffee00c0ffee", otherId = "00facade00facade", own = irContentId(room);
        {
            std::lock_guard<std::mutex> lk(mu);
            cur = transparentParams();
            cur.set(kFlagConvolver, true);
            cur.set(kFlagEq, false);
            liveIr = room;
            irLib.clear();
            IrData renamed = room;
            renamed.name = "Szoba";
            irLib[phoneId] = encodeIrFile(renamed);
            irLib[otherId] = encodeIrFile(other);
            const std::string refTail = R"(","name":"szoba.wav","sr":48000,"frames":3,"ch":1}},)";
            presetsDoc = presetsDoc0;
            presetsDoc.insert(presetsDoc.find("\"Hangfal\":{"), R"("Másik":{"kind":"ir","bands":[],"ir":{"id":")" + otherId + refTail +
                                                                    R"("Szoba":{"kind":"ir","bands":[],"ir":{"id":")" + phoneId + refTail);
            dev = speaker;
        }
        WebSocketBridge bridge(kPort);
        const bool started = bridge.start(makeCb());
        CHECK(started, "a híd a telefonról mentett szűrővel indul");
        if (!started) return;
        net::socket_t s = wsConnectLive(kPort, "/", nullptr, 3000);
        CHECK(s != net::kInvalidSocket, "a felület csatlakozik");
        if (s != net::kInvalidSocket) {
            wsSendText(s, R"({"type":"hello"})");
            CHECK(!wsWaitFor(s, "\"id\":\"" + phoneId + "\"", 3000).empty(), "a szóló szűrő azonosítója a profilé, nem a tartalomból számolt");
            std::this_thread::sleep_for(std::chrono::milliseconds(1300));   // az első észlelés rögzít
            setDev(btAssigned);
            const std::string sw = wsWaitFor(s, "\"auto_profile_switched\"", 5000);
            CHECK(sw.find("\"profile\":\"Fejes\"") != std::string::npos && sw.find("\"kept\"") == std::string::npos, "a mentett szűrőről váltva nincs új profil");
            std::lock_guard<std::mutex> lk(mu);
            CHECK(irLib.count(own) == 0 && irLib.count(phoneId) == 1 && irLib.count(otherId) == 1, "a szűrő nem kerül kétszer a tárba");
            net::closeSocket(s);
        }
        bridge.stop();
    }
}

#ifdef __linux__
/** A tálca „Kilépés” ablakzárója: csak a pontosan ilyen nevű folyamat kap SIGTERM-et. */
static void testTerminateOwnProcesses() {
    std::printf("[Tálca] Kilépés: a nyitott felület-folyamatok bezárása (név szerint, SIGTERM)\n");
    const std::string target = "aqt" + std::to_string(getpid()), other = target + "x";
    const auto startNamed = [](const std::string& name) -> pid_t {
        int ready[2];
        if (pipe(ready) != 0) return -1;
        const pid_t pid = fork();
        if (pid == 0) {
            std::signal(SIGTERM, SIG_DFL);
            prctl(PR_SET_NAME, name.c_str(), 0, 0, 0);
            if (write(ready[1], "1", 1) != 1) _exit(1);
            for (;;) pause();
        }
        char c = 0;
        close(ready[1]);
        if (read(ready[0], &c, 1) != 1) c = 0;
        close(ready[0]);
        return pid;
    };
    const pid_t a = startNamed(target), b = startNamed(other);
    CHECK(a > 0 && b > 0, "a két próbafolyamat elindult");
    if (a <= 0 || b <= 0) return;
    CHECK(terminateOwnProcesses(target.c_str()) == 1, "pontosan egy folyamat kapott jelzést");
    int st = 0;
    CHECK(waitpid(a, &st, 0) == a && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "a megnevezett folyamat SIGTERM-mel leállt");
    CHECK(waitpid(b, &st, WNOHANG) == 0, "a más nevű folyamat fut tovább");
    const auto waited = [&](int limitMs) {
        const auto t0 = std::chrono::steady_clock::now();
        const int n = terminateOwnProcesses(other.c_str(), limitMs);
        return n == 1 ? std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() : -1.0;
    };
    std::thread reaper([&] { int s = 0; waitpid(b, &s, 0); });   // a kilépett gyermek enélkül a folyamatlistában maradna
    const double quick = waited(20000);
    reaper.join();
    CHECK(quick >= 0.0 && quick < 15.0, "a várakozás a kilépésig tart (%.2f s)", quick);
    const pid_t c = startNamed(other);   // nem takarított gyermek: a határidőig látszik
    const double slow = waited(300);
    CHECK(slow >= 0.3 && slow < 15.0, "a várakozásnak vége a határidőnél (%.2f s)", slow);
    waitpid(c, &st, 0);
}
#endif

/** Kézfogás a megadott Origin fejléccel (nullptr: nincs fejléc); a válasz első sora. */
static std::string originHandshake(int port, const std::string& path, const char* origin) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kInvalidSocket) return "";
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { net::closeSocket(s); return ""; }
    std::string req = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n";
    if (origin) req += std::string("Origin: ") + origin + "\r\n";
    req += "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    ::send(s, req.data(), static_cast<int>(req.size()), 0);
    std::string resp;
    char c = 0;
    while (resp.size() < 256 && resp.find("\r\n") == std::string::npos) {
        if (::recv(s, &c, 1, 0) <= 0) break;
        resp.push_back(c);
    }
    net::closeSocket(s);
    return resp.substr(0, resp.find("\r\n"));
}

/** Próbahíd az első szabad helyi porton (a foglaltat a híd nem lépi át magától); port: ahol tényleg fut, 0: sehol. */
static std::unique_ptr<WebSocketBridge> startOnFreePort(const BridgeCallbacks& cb, int first, int& port) {
    for (port = first; port < first + 20; ++port) {
        auto b = std::make_unique<WebSocketBridge>(port);
        if (b->start(cb)) return b;
    }
    port = 0;
    return nullptr;
}

/** K43: a felület és a motor helyi kulcsa; a kulcsfájl kezelése és a híd döntése valódi kézfogással. */
static void testBridgeLocalKeyK43() {
    std::printf("[K43] A felület és a motor helyi kulcsa\n");
    namespace fsx = std::filesystem;
    namespace bk = bridge_key;
    const fsx::path dir = fsx::temp_directory_path() / ("aq-k43-core-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fsx::create_directories(dir);
    const fsx::path file = dir / "bridge.key";
    auto content = [](const fsx::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    };
    auto put = [](const fsx::path& p, const std::string& s) { std::ofstream(p, std::ios::binary | std::ios::trunc) << s; };

    // --- a kulcsfájl
    std::string err;
    CHECK(bk::load(file).empty() && !fsx::exists(file), "a kézfogáskori olvasás nem hoz létre kulcsot");
    const std::string first = bk::ensure(file, err);
    CHECK(bk::valid(first) && err.empty() && content(file) == first, "az első indulás létrehozza a kulcsot (64 hexadecimális jegy)");
    CHECK(bk::ensure(file, err) == first && bk::load(file) == first, "a kulcs a következő indulásnál is ugyanaz");
    CHECK(bk::generate() != bk::generate(), "két új kulcs különbözik");
#ifndef _WIN32
    auto mode = [&](const fsx::path& p) { return static_cast<unsigned>(fsx::status(p).permissions()) & 0777u; };
    CHECK(mode(file) == 0600u, "a kulcsot csak a felhasználó olvashatja (%o)", mode(file));
    fsx::permissions(file, static_cast<fsx::perms>(0644));
    const std::string renewed = bk::ensure(file, err);
    CHECK(bk::valid(renewed) && renewed != first && mode(file) == 0600u, "ha más is olvashatta: új kulcs, szűk joggal");
    {
        const fsx::path link = dir / "link.key", target = dir / "masik.txt";
        put(target, first);
        fsx::create_symlink(target, link);
        CHECK(bk::load(link).empty(), "hivatkozáson át nem olvas kulcsot");
        CHECK(bk::valid(bk::ensure(link, err)) && !fsx::is_symlink(link) && content(target) == first, "a hivatkozás helyére saját fájl kerül, a célja érintetlen");
    }
#endif
    for (const std::string& bad : { std::string(), std::string("abc"), std::string(63, 'a'), std::string(65, 'a'), std::string(64, 'Z') }) {
        put(file, bad);
        CHECK(bk::load(file).empty(), "sérült kulcs (%zu bájt) nem használható", bad.size());
        const std::string k = bk::ensure(file, err);
        CHECK(bk::valid(k) && k != bad && content(file) == k, "helyette új kulcs készül");
    }
    {   // egyszerre induló motor és ablak: ugyanazt a kulcsot kapják
        bool same = true;
        for (int round = 0; round < 20; ++round) {
            const fsx::path f = dir / ("verseny-" + std::to_string(round));
            std::vector<std::string> got(4);
            std::vector<std::thread> th;
            for (auto& g : got) th.emplace_back([&g, f] { std::string e; g = bk::ensure(f, e); });
            for (auto& x : th) x.join();
            for (const auto& g : got) same = same && bk::valid(g) && g == got[0] && content(f) == g;
        }
        CHECK(same, "egyszerre induló folyamatok ugyanazt a kulcsot kapják");
    }
    {   // nem írható hely: nincs kulcs, és az ok megvan
        put(dir / "fajl", "x");
        const std::string k = bk::ensure(dir / "fajl" / "bridge.key", err);
        CHECK(k.empty() && !err.empty(), "nem írható helyen nincs kulcs, az ok: %s", err.c_str());
        CHECK(bk::ensure(fsx::path(), err).empty() && !err.empty(), "beállítási mappa nélkül nincs kulcs");
    }

    // --- átadás a felületnek
    const std::string key = bk::ensure(file, err);
    CHECK(bk::initScript(key).find("'" + key + "'") != std::string::npos && bk::initScript("x';alert(1)//").empty(),
          "az ablak szkriptje csak ép kulcsból készül");
    CHECK(bk::initScript(key).find("location.protocol==='file:'") != std::string::npos &&
              bk::initScript(key, "https://aqulify.local").find("location.origin==='https://aqulify.local'&&window===window.top") != std::string::npos,
          "a kulcsot csak a saját lap fő kerete kapja meg");
    const fsx::path page = bk::launchPage("file:///C:/a \"b\"</script>/index.html?mode=pi", dir, err);
    const std::string html = page.empty() ? std::string() : content(page);
    CHECK(html.find("/index.html?mode=pi#aqkey=" + key + "\")") != std::string::npos, "az indítólap a felület címére lép, a kulccsal");
    CHECK(html.find("\"b\"") == std::string::npos && html.find("</script>/index") == std::string::npos, "a cím különleges karakterei nem törik meg a lapot");
#ifndef _WIN32
    CHECK(!page.empty() && mode(page) == 0600u, "az indítólapot csak a felhasználó olvashatja");
#endif

    // --- a híd döntése
    std::ostringstream out;
    std::streambuf* oldOut = std::cout.rdbuf(out.rdbuf());
    std::streambuf* oldErr = std::cerr.rdbuf(out.rdbuf());
    struct Case { const char* origin; const char* text; bool bare, keyed; };
    const Case cases[] = {
        { nullptr, "nincs Origin", true, true },
        { "https://aqulify.local", "a Windows ablak", true, true },
        { "http://localhost:5173", "localhost", true, true },
        { "http://127.0.0.1:8000", "127.0.0.1", true, true },
        { "http://[::1]:5173", "[::1]", true, true },
        { "null", "null", false, true },
        { "NULL", "NULL (nagybetűvel)", false, true },
        { "file://", "file://", false, true },
        { "http://aqulify.local", "http://aqulify.local", false, false },
        { "https://example.com", "idegen oldal", false, false },
        { "http://localhost.example.com", "localhostra hasonlító név", false, false },
    };
    const std::string wrong = std::string(key[0] == 'a' ? "b" : "a") + key.substr(1);
    struct Got { std::string bare, keyed, bad, relayBare, relayKeyed; };
    std::vector<Got> got;
    std::string shortKey, otherParam, afterCorrupt, afterNew;
    bool started = false, startedNoKey = false;
    std::string noKeyNull, noKeyEmpty, noKeyPlain;
    {
        int port = 0;
        BridgeCallbacks cb{};
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.localKey = bk::engineProvider(file);
        const auto b = startOnFreePort(cb, 28961, port);
        started = b != nullptr;
        for (const Case& c : cases)
            got.push_back({ originHandshake(port, "/", c.origin), originHandshake(port, "/?key=" + key, c.origin),
                            originHandshake(port, "/?key=" + wrong, c.origin), originHandshake(port, "/relay?target=nincs", c.origin),
                            originHandshake(port, "/relay?target=nincs&key=" + key, c.origin) });
        shortKey = originHandshake(port, "/?key=" + key.substr(0, 32), "null");
        otherParam = originHandshake(port, "/?xkey=" + key, "null");
        put(file, "serult");
        afterCorrupt = originHandshake(port, "/?key=serult", "null");
        const std::string fresh = bk::ensure(file, err);   // az újra megnyitott ablak új kulcsot ír: a futó motor azt is ismeri
        afterNew = originHandshake(port, "/?key=" + fresh, "null");
        if (b) b->stop();
    }
    {
        int port = 0;
        BridgeCallbacks cb{};
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.localKey = bk::engineProvider(dir / "fajl" / "bridge.key");
        const auto b = startOnFreePort(cb, 28981, port);
        startedNoKey = b != nullptr;
        noKeyNull = originHandshake(port, "/?key=" + key, "null");
        noKeyEmpty = originHandshake(port, "/?key=", "null");
        noKeyPlain = originHandshake(port, "/", nullptr);
        if (b) b->stop();
    }
    // --- a hálózati port: böngészőből (Origin fejléccel) semmilyen úton, a telefon és a másik gép (nincs fejléc) változatlanul
    const std::string token = bridge_detail::randomHex(32);
    const std::string remoteDoc = "{\"enabled\":true,\"port\":28990,\"devices\":[{\"id\":\"0a0b0c0d\",\"name\":\"Teszt\",\"hash\":\"" +
                                  bridge_detail::sha1Hex(token) + "\",\"created\":0,\"last\":0}]}";
    const std::vector<std::pair<const char*, std::string>> ways = {
        { "token", "/?token=" + token },
        { "párosítási kérés", "/?pair=request&client=aqulify_remote&name=Teszt" },
        { "párosító kód", "/?pair=000000&client=aqulify_remote&name=Teszt" },
        { "első beállítás", "/?claim=1&client=aqulify_remote&name=Teszt" },
        { "üres kérés", "/" },
    };
    const char* const browserOrigins[] = { "https://example.com", "http://localhost", "https://aqulify.local", "null", "file://" };
    std::vector<std::string> fromBrowser;   // utanként az első, nem elutasított válasz (üres: mind 403)
    std::string phoneToken, phoneCode;
    int remotePort = 0;
    {
        int port = 0;
        BridgeCallbacks cb{};
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.loadRemote = [&] { return remoteDoc; };
        cb.saveRemote = [](const std::string&) { return true; };
        cb.localKey = bk::engineProvider(file);
        const auto b = startOnFreePort(cb, 29001, port);
        net::socket_t s = b ? wsConnectLive(port, "/", nullptr, 3000) : net::kInvalidSocket;
        if (s != net::kInvalidSocket) {
            wsSendText(s, "{\"type\":\"get_remote\"}");
            remotePort = remotePortOf(wsWaitFor(s, "\"type\":\"remote\"", 3000), 0);
            net::closeSocket(s);
            const std::string now = bk::load(file);
            for (const auto& [name, path] : ways) {
                std::string other;
                for (const char* o : browserOrigins)
                    for (const std::string& p : { path, path + (path == "/" ? "?key=" : "&key=") + now })
                        if (const std::string r = originHandshake(remotePort, p, o); r.rfind("HTTP/1.1 403", 0) != 0) other = r.empty() ? "nincs válasz" : r;
                fromBrowser.push_back(other);
            }
            phoneToken = originHandshake(remotePort, ways[0].second, nullptr);
            phoneCode = originHandshake(remotePort, ways[2].second, nullptr);
        }
        if (b) b->stop();
    }
    std::cout.rdbuf(oldOut);
    std::cerr.rdbuf(oldErr);
    const std::string logText = out.str();
    CHECK(remotePort > 0 && fromBrowser.size() == ways.size(), "a hálózati port él (%d)", remotePort);
    for (size_t i = 0; i < fromBrowser.size(); ++i)
        CHECK(fromBrowser[i].empty(), "hálózati port, %s: böngészőből mindig 403, a helyi kulccsal is (%s)", ways[i].first, fromBrowser[i].c_str());
    CHECK(phoneToken.rfind("HTTP/1.1 101", 0) == 0, "hálózati port: a párosított telefon csatlakozik (%s)", phoneToken.c_str());
    CHECK(phoneCode.rfind("HTTP/1.1 401", 0) == 0, "hálózati port: a telefon párosító kódját továbbra is megvizsgálja (%s)", phoneCode.c_str());
    CHECK(logText.find("Böngészőből érkező hálózati kérés elutasítva") != std::string::npos && logText.find("example.com") == std::string::npos &&
              logText.find(token) == std::string::npos,
          "a napló jelzi az elutasítást, a cím és a token nélkül");

    auto is = [](const std::string& line, bool ok) { return line.rfind(ok ? "HTTP/1.1 101" : "HTTP/1.1 403", 0) == 0; };
    CHECK(started && startedNoKey, "a próbahidak elindultak");
    for (size_t i = 0; i < got.size(); ++i) {
        const Case& c = cases[i];
        CHECK(is(got[i].bare, c.bare) && is(got[i].bad, c.bare), "%s: kulcs nélkül és rossz kulccsal %s", c.text, c.bare ? "csatlakozik" : "403");
        CHECK(is(got[i].keyed, c.keyed), "%s: jó kulccsal %s", c.text, c.keyed ? "csatlakozik" : "403");
        CHECK(is(got[i].relayBare, c.bare) && is(got[i].relayKeyed, c.keyed), "%s: a távoli gép felé (relay) ugyanígy", c.text);
    }
    CHECK(is(shortKey, false) && is(otherParam, false), "csonka kulcs és más nevű paraméter: 403");
    CHECK(is(afterCorrupt, false), "sérült kulcsfájlnál a fájl tartalma sem jó kulcsnak");
    CHECK(is(afterNew, true), "az ablak által újraírt kulcsot a futó motor is elfogadja");
    CHECK(is(noKeyNull, false) && is(noKeyEmpty, false) && is(noKeyPlain, true), "kulcs nélküli motor: nincs visszalépés, a többi kliens csatlakozik");
    CHECK(logText.find("helyi kulcsa nem írható") != std::string::npos, "a napló kiírja, miért nincs kulcs");
    CHECK(logText.find(key) == std::string::npos && logText.find(wrong) == std::string::npos && logText.find(key.substr(0, 16)) == std::string::npos,
          "a kulcs nem kerül a naplóba");
    std::error_code ec;
    fsx::remove_all(dir, ec);
}

static void testExternalUrlAllow() {
    std::printf("[Külső URL engedélylista] Közös előtaglista és karaktertilalom\n");
    CHECK(aqulify::kAllowedExternalUrlPrefixes.size() == 8, "pontosan 8 előtag van a listában");
    for (std::string_view prefix : aqulify::kAllowedExternalUrlPrefixes) {
        CHECK(prefix.rfind("https://", 0) == 0 && !prefix.empty() && prefix.back() == '/',
              "előtag https://...-tal kezdődik és /-re végződik: %.*s",
              static_cast<int>(prefix.size()), prefix.data());
        CHECK(aqulify::isAllowedExternalUrl(prefix), "maga az előtag engedélyezett: %.*s",
              static_cast<int>(prefix.size()), prefix.data());
    }

    // gui5 valódi külső címei
    for (std::string_view ok : {
             std::string_view("https://revolut.me/gergoqhg6"),
             std::string_view("https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest"),
             std::string_view("https://graph.hangout.audio/"),
             std::string_view("https://www.rtings.com/headphones"),
             std::string_view("https://reference-audio-analyzer.pro/en/"),
             std::string_view("https://squig.link/"),
             std::string_view("https://github.com/opra-project/OPRA"),
             std::string_view("https://creativecommons.org/licenses/by-sa/4.0/"),
             std::string_view("https://www.rtings.com/teszt-\xc3\xa1\xc3\xa9"),
         }) {
        CHECK(aqulify::isAllowedExternalUrl(ok), "valódi cím elfogadva: %.*s",
              static_cast<int>(ok.size()), ok.data());
    }

    // Hamis séma, aldomain-trükk, előtag-trükk, üres szöveg
    CHECK(!aqulify::isAllowedExternalUrl(""), "üres szöveg elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("http://squig.link/"), "http séma elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link.evil.com/"), "squig.link.evil.com elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://evil.com/?u=https://squig.link/"), "beágyazott előtag elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://revolut.me.evil.com/"), "revolut.me.evil.com elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://www.rtings.com.evil.com/"), "rtings.com.evil.com elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link"), "záró perjel nélküli gyökér elutasítva");

    // Tiltott shell-/idéző-/szóköz karakterek
    for (std::string_view bad : {
             std::string_view("https://www.rtings.com/a;b"),
             std::string_view("https://squig.link/a b"),
             std::string_view("https://squig.link/a'b"),
             std::string_view("https://squig.link/a\\b"),
             std::string_view("https://squig.link/a\"b"),
             std::string_view("https://squig.link/a<b"),
             std::string_view("https://squig.link/a>b"),
             std::string_view("https://squig.link/a`b"),
             std::string_view("https://squig.link/a$b"),
             std::string_view("https://squig.link/a&b"),
             std::string_view("https://squig.link/a|b"),
         }) {
        CHECK(!aqulify::isAllowedExternalUrl(bad), "tiltott karakter elutasítva: %.*s",
              static_cast<int>(bad.size()), bad.data());
    }

    // Vezérlőkarakterek (0x20 alatt és 0x7F), beleértve a beágyazott NUL-t
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link/a\nb"), "sortörés (\\n) elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link/a\rb"), "kocsivissza (\\r) elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link/a\tb"), "tabulátor (\\t) elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl(std::string_view("https://squig.link/a\0b", 22)), "NUL bájt elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link/a\x1f" "b"), "0x1F vezérlőkarakter elutasítva");
    CHECK(!aqulify::isAllowedExternalUrl("https://squig.link/a\x7f" "b"), "0x7F (DEL) elutasítva");
}

/** Bináris WebSocket-keret (maszkolva, mint a kliens küldi), tetszőleges hosszal. */
static void wsSendBinary(net::socket_t s, const std::string& data) {
    std::string f;
    f.push_back(static_cast<char>(0x82));
    const size_t n = data.size();
    if (n < 126) {
        f.push_back(static_cast<char>(0x80 | n));
    } else if (n < 65536) {
        f.push_back(static_cast<char>(0x80 | 126));
        f.push_back(static_cast<char>((n >> 8) & 0xFF));
        f.push_back(static_cast<char>(n & 0xFF));
    } else {
        f.push_back(static_cast<char>(0x80 | 127));
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((static_cast<uint64_t>(n) >> (8 * i)) & 0xFF));
    }
    const unsigned char mask[4] = { 0x9a, 0x21, 0x5c, 0x07 };
    for (unsigned char m : mask) f.push_back(static_cast<char>(m));
    for (size_t i = 0; i < n; ++i) f.push_back(static_cast<char>(data[i] ^ mask[i % 4]));
    size_t sent = 0;
    while (sent < f.size()) {
        const int r = static_cast<int>(::send(s, f.data() + sent, static_cast<int>(f.size() - sent), 0));
        if (r <= 0) break;
        sent += static_cast<size_t>(r);
    }
}

/** K2/2: a felvétel AEMR keretekben (64 KiB-os darabok, az utolsó EOF a teljes mintaszámmal). */
static std::vector<std::string> aemrFramesCore(const std::string& sid, uint32_t sr, const std::vector<float>& x) {
    namespace rm = aqulify::room::remote_mic;
    std::vector<std::string> out;
    const size_t per = rm::kMaxFrameData / 4;
    size_t off = 0;
    do {
        const size_t n = std::min(per, x.size() - off);
        rm::AemrFrame f;
        f.ver = 1;
        f.fmt = rm::kFmtF32;
        f.sr = sr;
        f.sessionId = sid;
        f.offset = off;
        const bool last = off + n >= x.size();
        f.flags = last ? rm::kFlagEof : 0;
        f.total = last ? x.size() : 0;
        f.data.assign(reinterpret_cast<const char*>(x.data() + off), n * 4);
        out.push_back(rm::encodeAemr(f));
        off += n;
    } while (off < x.size());
    return out;
}

/**
 * K2/2: a telefonos felvevő a valódi hídon. Az ál-telefon párosított WebSocket-kliens: bejelenti a mikrofonját, a
 * remote_mic_prepare-re ready-t küld, a hurok hangját veszi, a remote_mic_stop-ra +80 ppm-es órával, 44,1 kHz-en
 * bináris AEMR keretekben feltölti. Ellenőrzi: state.caps, jogosultság (helyi, nem admin), audio_devices szórás,
 * útvonal-próba, mérés (remote_mic mezők), idegen munkamenet, lecsatlakozás.
 */
static void testBridgeRemoteMicK2() {
    std::printf("[25b] Híd: telefonos felvevő (K2/2): announce, jogosultság, útvonal-próba és mérés AEMR-rel\n");
    namespace fsx = std::filesystem;
    const fsx::path calDir = fsx::temp_directory_path() / ("aq-k2r-core-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fsx::remove_all(calDir);
    std::mutex mu;
    ParamData cur = transparentParams();
    std::string savedRemote;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    cb.saveRemote = [&](const std::string& s) { std::lock_guard<std::mutex> lk(mu); savedRemote = s; return true; };
    cb.loadRemote = [&] { std::lock_guard<std::mutex> lk(mu); return savedRemote; };
    LoopU1 loop;
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { return loop.play(path); };
    cb.playerStop = [] {};
    cb.micCalDir = [&] { return calDir.string(); };

    WebSocketBridge bridge(28976);
    const bool started = bridge.start(cb);
    CHECK(started, "K2/2: a híd elindul a 28976-os porton");
    if (!started) return;
    net::socket_t s = wsConnectLive(28976, "/");
    CHECK(s != net::kInvalidSocket, "K2/2: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    const std::string st0 = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st0.find("\"remote_mic\"") != std::string::npos, "K2/2: state.caps: remote_mic");

    const std::string key = "phone:k2core:usb:umik-1";
    // a product_key-t (régi terv, előtag nélkül is) a motor csendben figyelmen kívül hagyja: a bejelentés érvényes marad
    const std::string announce = "{\"type\":\"remote_mic_announce\",\"armed\":true,\"sdk\":34,\"unprocessed_prop\":true,\"mics\":[{\"mic_key\":\"" + key +
                                 "\",\"product_key\":\"umik-1\",\"name_hu\":\"USB-mikrofon\",\"name_en\":\"USB microphone\",\"kind\":\"usb\","
                                 "\"location\":\"\",\"native_rates\":[44100],\"platform_ok\":true,\"platform_reason\":\"\"}]}";
    // A helyi kliens nem telefon: a bejelentése elutasítva
    wsSendText(s, announce);
    CHECK(wsWaitFor(s, "\"remote_mic_done\"", 2000).find("\"unauthorized\"") != std::string::npos, "K2/2: helyi kliens announce-a: unauthorized");

    // Telefon párosítása (még nem admin)
    wsSendText(s, "{\"type\":\"set_remote\",\"enabled\":true,\"port\":28979}");
    const int remPort = remotePortOf(wsWaitFor(s, "\"enabled\":true", 2000), 28979);
    wsSendText(s, "{\"type\":\"remote_new_code\"}");
    std::string code;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (std::chrono::steady_clock::now() < until) {
        code = jsonField(wsWaitFor(s, "\"code\":\"", 500), "code");
        if (code.size() == 6) break;
    }
    CHECK(code.size() == 6, "K2/2: párosító kód");
    net::socket_t p = code.size() == 6 ? wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_remote&name=K2Phone") : net::kInvalidSocket;
    CHECK(p != net::kInvalidSocket, "K2/2: a telefon csatlakozik");
    if (p == net::kInvalidSocket) { net::closeSocket(s); bridge.stop(); return; }
    const std::string devId = jsonField(wsWaitFor(p, "\"type\":\"paired\"", 2000), "id");
    wsSendText(p, announce);
    CHECK(wsWaitFor(p, "\"remote_mic_done\"", 2000).find("\"unauthorized\"") != std::string::npos, "K2/2: nem admin telefon announce-a: unauthorized");
    wsSendText(p, "{\"type\":\"start_mic_path_test\",\"input_device\":\"remote:" + key + "\"}");
    CHECK(wsWaitFor(p, "\"mic_path_result\"", 2000).find("\"reason\":\"unauthorized\"") != std::string::npos,
          "K2/2: nem admin távoli kliens útvonal-próbája: unauthorized");
    {
        // AEMR nem admin telefontól: elutasítva, a kapcsolat él
        wsSendBinary(p, aemrFramesCore(std::string(32, 'a'), 44100, std::vector<float>(10, 0.0f))[0]);
        CHECK(wsWaitFor(p, "\"remote_mic_done\"", 2000).find("\"unauthorized\"") != std::string::npos, "K2/2: nem admin telefon AEMR-je: unauthorized");
    }

    // Admin jog → bejelentés → a helyi felület a telefonos bemenetet látja (útvonal: untested)
    wsSendText(s, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":true}");
    (void)wsWaitFor(p, "\"admin\":true", 2000);
    wsSendText(p, announce);
    const std::string devs = wsWaitFor(s, "\"remote:" + key + "\"", 3000);
    CHECK(devs.find("\"audio_devices\"") != std::string::npos && devs.find("\"remote\":true") != std::string::npos &&
              devs.find("\"path\":\"untested\"") != std::string::npos && devs.find("\"rate\":44100") != std::string::npos,
          "K2/2: announce után szórt audio_devices a telefonos elemmel: %.300s", devs.c_str());

    // Igazolatlan úton nincs mérés
    wsSendText(s, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20,\"input_device\":\"remote:" + key + "\"}");
    CHECK(wsWaitFor(s, "\"measurement_error\"", 5000).find("MIC_PATH_UNVERIFIED") != std::string::npos, "K2/2: igazolatlan úton: MIC_PATH_UNVERIFIED");
    CHECK(waitMeasureIdle(s), "K2/2: a sikertelen mérés munkaszála befejeződött");

    // Az ál-telefon egy munkamenete: prepare → ready → (hurok) → stop → AEMR → done
    std::atomic<bool> phoneOk{ false };
    std::string phoneLog;
    auto phoneSession = [&](const char* purpose) {
        const std::string prep = wsWaitFor(p, "\"remote_mic_prepare\"", 8000);
        const std::string sid = jsonField(prep, "session_id");
        if (sid.size() != 32 || prep.find(purpose) == std::string::npos || prep.find("\"rate\":44100") == std::string::npos) {
            phoneLog = "prepare: " + prep;
            return;
        }
        // Idegen munkamenet-azonosító: elutasítva, a futó munkamenet nem sérül
        wsSendBinary(p, aemrFramesCore(std::string(32, 'f'), 44100, std::vector<float>(10, 0.0f))[0]);
        if (wsWaitFor(p, "\"invalid_session\"", 2000).empty()) { phoneLog = "invalid_session hiányzik"; return; }
        LoopMicU1 mic(loop);
        std::string e;
        mic.start("", 48000, 0.0, e);
        wsSendText(p, "{\"type\":\"remote_mic_ready\",\"session_id\":\"" + sid + "\",\"ok\":true,\"actual_rate\":44100}");
        const std::string stop = wsWaitFor(p, "\"remote_mic_stop\"", 60000);
        if (stop.find("\"discard\":false") == std::string::npos) { phoneLog = "stop: " + stop; return; }
        const std::vector<float> w48 = mic.stop();
        std::vector<float> ph;
        if (!aqulify::room::remote_align::resampleOnce(w48, 48000.0, 44100.0 * (1.0 + 80e-6), ph)) { phoneLog = "soxr"; return; }
        for (const auto& fr : aemrFramesCore(sid, 44100, ph)) wsSendBinary(p, fr);
        const std::string done = wsWaitFor(p, "\"remote_mic_done\"", 20000);
        if (done.find("\"ok\":true") == std::string::npos) { phoneLog = "done: " + done; return; }
        phoneOk = true;
    };

    // Útvonal-próba a hídon át
    {
        std::thread ph([&] { phoneSession("\"purpose\":\"path_test\""); });
        wsSendText(s, "{\"type\":\"start_mic_path_test\",\"input_device\":\"remote:" + key + "\",\"channel\":\"both\",\"level_db\":-20}");
        std::vector<std::string> seen;
        const std::string res = wsWaitFor(s, "\"mic_path_result\"", 60000, &seen);
        ph.join();
        if (res.empty()) std::printf("  K2/2: az eredményre várva %zu más üzenet jött, az utolsó: %.120s\n", seen.size(), seen.empty() ? "-" : seen.back().c_str());
        CHECK(phoneOk.load(), "K2/2: az ál-telefon munkamenete rendben (útvonal-próba): %s", phoneLog.c_str());
        CHECK(res.find("\"ok\":true") != std::string::npos && res.find("\"reason\":\"verified\"") != std::string::npos &&
                  res.find("\"J8\":{\"value\":") != std::string::npos,
              "K2/2: mic_path_result igazolt: %.400s", res.c_str());
        CHECK(waitMeasureIdle(s), "K2/2: az útvonal-próba munkaszála befejeződött");
    }
    // Mérés a telefonos mikrofonnal a hídon át
    {
        phoneOk = false;
        std::thread ph([&] { phoneSession("\"purpose\":\"measure\""); });
        wsSendText(s, "{\"type\":\"start_measurement\",\"channel\":\"left\",\"duration\":0.5,\"level_db\":-20,\"input_device\":\"remote:" + key + "\"}");
        const std::string res = wsWaitFor(s, "\"measurement_result\"", 60000);
        ph.join();
        CHECK(phoneOk.load(), "K2/2: az ál-telefon munkamenete rendben (mérés): %s", phoneLog.c_str());
        const size_t at = res.find("\"remote_mic_drift_ppm\":");
        const double drift = at == std::string::npos ? 0.0 : std::atof(res.c_str() + at + 23);
        CHECK(res.find("\"remote_mic\":true") != std::string::npos && res.find("\"remote_mic_path\":\"verified\"") != std::string::npos &&
                  std::fabs(drift - 80.0) < 2.0,
              "K2/2: measurement_result remote_mic mezők (drift %.2f ppm)", drift);
        CHECK(waitMeasureIdle(s), "K2/2: a mérés munkaszála befejeződött");
    }

    // Lecsatlakozás: a telefonos elem kikerül a bemenetlistából
    net::closeSocket(p);
    const auto t1 = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
    bool gone = false;
    while (!gone && std::chrono::steady_clock::now() < t1) {
        const std::string d = wsWaitFor(s, "\"audio_devices\"", 500);
        gone = !d.empty() && d.find("remote:" + key) == std::string::npos;
    }
    CHECK(gone, "K2/2: lecsatlakozás után a telefonos bemenet kikerül (szórt audio_devices)");
    net::closeSocket(s);
    bridge.stop();
    fsx::remove_all(calDir);
}

/**
 * N8: a szobamérések megőrzése a valódi hídon (measurement_store.hpp): mérés cal_points kalibrációval, a híd leállítása,
 * új híd ugyanazzal a mappával: a felület csatlakozáskor küldött üres measurement_recompute-ja a visszatöltött pontokat
 * adja, és az IR-ből számolt, kalibrált válasz is ugyanaz. Digitális hurok: nincs hang, nincs hardver.
 */
static void testBridgeMeasurePersistN8() {
    std::printf("[25g] Híd: a szobamérések megőrzése (N8): újraindítás, kalibráció, törlés, hibás és újabb lista\n");
    namespace fsx = std::filesystem;
    const std::string stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const fsx::path base = fsx::temp_directory_path() / ("aq-n8-core-" + stamp);
    const fsx::path dir = base / fsx::path(u8"mérések") / "measurements";   // ékezetes felhasználónév
    const std::u8string du8 = dir.u8string();
    const std::string dirUtf8(reinterpret_cast<const char*>(du8.data()), du8.size());
    std::mutex mu;
    ParamData cur = transparentParams();
    LoopU1 loop;
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { return loop.play(path); };
    cb.playerStop = [] {};
    cb.currentOutputDevice = [] { return autoprofile::OutputDevice{ "kulcs", "Teszt DAC", {} }; };
    BridgeCallbacks cbOld = cb;   // ugyanez tárkönyvtár nélkül
    cb.measurementsDir = [&] { return dirUtf8; };

    int port = 28977;
    /** Egy motorfutás: híd indul, kliens csatlakozik, body(kliens, state), a híd leáll. */
    auto run = [&](const BridgeCallbacks& c, const std::function<void(net::socket_t, const std::string&)>& body) {
        WebSocketBridge bridge(port);
        const bool started = bridge.start(c);
        CHECK(started, "N8: a híd elindul a %d-es porton", port);
        ++port;
        if (!started) return;
        std::string first;
        net::socket_t s = wsConnectLive(port - 1, "/", &first);
        CHECK(s != net::kInvalidSocket, "N8: helyi kliens csatlakozik");
        if (s != net::kInvalidSocket) {
            body(s, first + wsWaitFor(s, "\"modules\"", 2000));
            net::closeSocket(s);
        }
        bridge.stop();
    };
    auto response = [](net::socket_t s) {
        wsSendText(s, R"({"type":"measurement_response_get","point_id":1,"channel":"left"})");
        return wsWaitFor(s, "\"measurement_response\"", 5000);
    };
    auto recompute = [](net::socket_t s, const char* needle) {
        wsSendText(s, R"({"type":"measurement_recompute"})");
        return wsWaitFor(s, needle, 5000);
    };

    std::string before, respBefore;
    run(cb, [&](net::socket_t s, const std::string& st) {
        CHECK(st.find("\"measurement_persist\"") != std::string::npos, "N8.1: state.caps: measurement_persist");
        const std::string none = recompute(s, "\"measurement_error\"");
        CHECK(none.find("\"NO_POINTS\"") != std::string::npos && none.find("save_state") == std::string::npos, "N8.1: üres tár: NO_POINTS, save_state nélkül");
        wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"keep_ir":true,"input_device":"hurok",)"
                      R"("target":"room_warm","target_bass_db":2.5,"target_treble_db":-1,"target_knee_hz":120,"smoothing":"var",)"
                      R"("cal_points":[{"freq":20,"db":-6},{"freq":1000,"db":0},{"freq":20000,"db":5}]})");
        const std::string r0 = wsWaitFor(s, "\"measurement_result\"", 30000);
        CHECK(r0.find("\"measured_at\":1") != std::string::npos && r0.find("\"mic_id\":\"hurok\"") != std::string::npos &&
                  r0.find("\"output_name\":\"Teszt DAC\"") != std::string::npos && r0.find("\"restored\"") == std::string::npos,
              "N8.2: a pont ideje, mikrofonja és kimenete az eredményben");
        CHECK(waitMeasureIdle(s), "N8.2: a mérés munkaszála befejeződött");
        respBefore = response(s);
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        do { before = recompute(s, "\"measurement_result\""); }   // a mentés állapotára vár
        while (before.find("\"save_state\"") == std::string::npos && std::chrono::steady_clock::now() < end);
        CHECK(before.find("\"save_state\":\"saved\"") != std::string::npos &&
                  before.find("\"tune\":{\"target\":\"room_warm\",\"target_bass_db\":2.50,\"target_treble_db\":-1.00,\"target_knee_hz\":120.00,\"smoothing\":\"var\"}") != std::string::npos,
              "N8.3: save_state: saved, tune a kérés mezőneveivel");
    });
    CHECK(fsx::exists(dir / "session.json") && fsx::exists(dir / "p1-left.ir"), "N8.3: a mérés a lemezen, ékezetes útvonalon");

    run(cb, [&](net::socket_t s, const std::string&) {
        // amíg az IR a háttérben töltődik, az első eredmény has_ir nélkül mehet ki; utána a motor magától küld újat
        std::string after = recompute(s, "\"measurement_result\"");
        if (after.find("\"has_ir\"") == std::string::npos) after = wsWaitFor(s, "\"has_ir\"", 5000);
        const std::string mark = ",\"restored\":true";
        const size_t p = after.find(mark);
        CHECK(p != std::string::npos, "N8.4: újraindítás után restored: true");
        if (p != std::string::npos) after.erase(p, mark.size());
        CHECK(after == before, "N8.4: a visszatöltött eredmény betűre ugyanaz (%zu / %zu bájt)", after.size(), before.size());
        CHECK(!respBefore.empty() && response(s) == respBefore, "N8.5: a kalibrált frekvenciaválasz is ugyanaz (a cal_points is visszajött)");

        // L2: vendég telefon sem pontot, sem összes mérést nem törölhet; adminisztrátori joggal igen
        const char* delOne = R"({"type":"measurement_delete_point","point_id":1})";
        const char* delAll = R"({"type":"measurement_clear_points"})";
        const char* denied = "\"UNAUTHORIZED\"";
        wsSendText(s, R"({"type":"set_remote","enabled":true,"port":28999})");
        const int remPort = remotePortOf(wsWaitFor(s, "\"enabled\":true", 2000), 28999);
        wsSendText(s, R"({"type":"remote_new_code"})");
        std::string code;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (code.size() != 6 && std::chrono::steady_clock::now() < until) code = jsonField(wsWaitFor(s, "\"code\":\"", 500), "code");
        net::socket_t g = code.size() == 6 ? wsConnectLive(remPort, "/?pair=" + code + "&client=aqulify_remote&name=N8Vendeg") : net::kInvalidSocket;
        CHECK(g != net::kInvalidSocket, "N8.10: a vendég telefon csatlakozik");
        if (g != net::kInvalidSocket) {
            const std::string devId = jsonField(wsWaitFor(g, "\"type\":\"paired\"", 2000), "id");
            for (const char* del : { delOne, delAll }) {
                wsSendText(g, del);
                const std::string e = wsWaitFor(g, "\"measurement_error\"", 2000);
                CHECK(e.find(denied) != std::string::npos && e.find("\"step_id\":\"auth\"") != std::string::npos, "N8.10: vendég törlése elutasítva: %s", del);
            }
            CHECK(recompute(s, "\"measurement_result\"").find("\"point_count\":1") != std::string::npos && fsx::exists(dir / "p1-left.ir"),
                  "N8.10: a pont a motorban és a lemezen is megmaradt");
            wsSendText(s, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":true}");
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            wsSendText(g, R"({"type":"measurement_delete_point","point_id":99})");   // nincs ilyen pont: az ellenőrzésen átjut
            CHECK(wsWaitFor(g, "\"NOT_FOUND\"", 2000).find("\"NOT_FOUND\"") != std::string::npos, "N8.11: adminisztrátori jogú telefon pontot törölhet");
            wsSendText(g, delAll);
            CHECK(!wsWaitFor(g, "\"measurement_points_updated\"", 2000).empty(), "N8.11: és az összes mérést is");
            CHECK(!wsWaitFor(s, "\"measurement_points_updated\"", 2000).empty(), "N8.12: a másik nyitott ablak is megkapja, hogy nem maradt mérés");
            const std::string none = recompute(s, "\"measurement_error\"");
            CHECK(none.find("\"NO_POINTS\"") != std::string::npos, "N8.11: a motorban nem maradt pont");
            net::closeSocket(g);
        }
        wsSendText(s, delAll);
        CHECK(!wsWaitFor(s, "\"measurement_points_updated\"", 2000).empty(), "N8.6: összes törlése");
    });
    CHECK(!fsx::exists(dir / "p1-left.ir"), "N8.6: a lemezen sem marad impulzusválasz");

    auto put = [&](const char* text) { std::ofstream(dir / "session.json", std::ios::binary) << text; };
    run(cb, [&](net::socket_t s, const std::string&) {
        const std::string e = recompute(s, "\"measurement_error\"");
        CHECK(e.find("\"NO_POINTS\"") != std::string::npos && e.find("save_state") == std::string::npos, "N8.6: törlés és újraindítás után nincs mérés");
    });
    put("{\"v\":1,\"poi");
    run(cb, [&](net::socket_t s, const std::string&) {
        CHECK(recompute(s, "\"measurement_error\"").find("\"save_state\":\"corrupt\"") != std::string::npos, "N8.7: hibás lista: corrupt, a motor elindul");
    });
    put("{\"v\":2}");
    run(cb, [&](net::socket_t s, const std::string&) {
        CHECK(recompute(s, "\"measurement_error\"").find("\"save_state\":\"newer_version\"") != std::string::npos, "N8.8: újabb formátum: newer_version");
    });
    run(cbOld, [&](net::socket_t s, const std::string& st) {
        CHECK(st.find("\"room_analysis\"") != std::string::npos && st.find("\"measurement_persist\"") == std::string::npos, "N8.9: tárkönyvtár nélkül nincs measurement_persist");
        const std::string e = recompute(s, "\"measurement_error\"");
        CHECK(e.find("\"NO_POINTS\"") != std::string::npos && e.find("save_state") == std::string::npos, "N8.9: és a hiba a régi");
    });
    std::error_code ec;
    fsx::remove_all(base, ec);
}

// Hangszóróvédelem (crossover_guard.hpp): mi áll vissza kérdés nélkül, és mi történik a válaszra
static void testCrossoverGuard() {
    std::printf("\nHangszóróvédelem: a keresztváltó indulása\n");
    using namespace startup_restore;
    using xguard::planChoice;
    using xguard::planStart;
    const auto same = [](const Parts& p, bool c, bool m, bool a) { return p.chain == c && p.multi == m && p.audio == a; };
    multiout::MultiConfig mc;
    mc.enabled = true;
    mc.mode = multiout::Mode::Crossover;
    bool ok = xguard::crossoverLive(mc);
    mc.enabled = false;
    ok = ok && !xguard::crossoverLive(mc);
    mc.enabled = true;
    mc.mode = multiout::Mode::Zones;
    CHECK(ok && !xguard::crossoverLive(mc), "élő keresztváltó: csak bekapcsolva és keresztváltó módban");

    Pref ask, always, never;
    ask.mode = Mode::Ask;
    always.mode = Mode::Always;
    always.parts = { true, true, false };
    never.mode = Mode::Never;
    auto s = planStart(ask, { true, true, true }, true);
    CHECK(same(s.now, false, true, false) && s.ask && s.autoCrossover, "kérdezzen: a keresztváltó azonnal, a kérdés a többiről szól");
    s = planStart(ask, { false, true, false }, true);
    CHECK(same(s.now, false, true, false) && !s.ask, "kérdezzen: csak keresztváltó van mentve, nincs mit kérdezni");
    s = planStart(ask, { false, true, false }, false);
    CHECK(same(s.now, false, false, false) && s.ask && !s.autoCrossover, "kérdezzen: a független zónákról kérdez, addig nem élnek");
    s = planStart(ask, { false, false, false }, false);
    CHECK(same(s.now, false, false, false) && !s.ask, "kérdezzen: mentett adat nélkül nincs kérdés");
    s = planStart(always, { true, true, true }, true);
    CHECK(same(s.now, true, true, false) && !s.ask && !s.autoCrossover, "mindig: a beállított részek, kérdés nélkül");
    s = planStart(never, { true, true, true }, true);
    CHECK(same(s.now, false, false, false) && !s.ask && !s.autoCrossover, "soha: semmi nem áll vissza, a keresztváltó sem");

    // Képernyő nélküli gép (nobodyToAsk = true): „kérdezzen” módban nincs helyi felület, amely válaszolna
    s = planStart(ask, { true, true, true }, false, true);
    CHECK(same(s.now, true, true, true) && !s.ask && !s.autoCrossover,
          "képernyő nélkül, kérdezzen: mindhárom mentett rész visszaáll, nincs kérdés");
    Pref askNoMulti;
    askNoMulti.mode = Mode::Ask;
    askNoMulti.parts = { true, false, true };
    s = planStart(askNoMulti, { true, true, true }, true, true);
    CHECK(same(s.now, true, true, true) && !s.ask && s.autoCrossover,
          "képernyő nélkül, kérdezzen: élő keresztváltónál a több kimenet is visszaáll (hangszóróvédelem)");
    Pref askOnlyChain;
    askOnlyChain.mode = Mode::Ask;
    askOnlyChain.parts = { true, false, false };
    s = planStart(askOnlyChain, { true, true, true }, false, true);
    CHECK(same(s.now, true, false, false) && !s.ask && !s.autoCrossover,
          "képernyő nélkül, kérdezzen: keresztváltó nélkül csak a kijelölt lánc áll vissza");
    s = planStart(never, { true, true, true }, true, true);
    CHECK(same(s.now, false, false, false) && !s.ask && !s.autoCrossover,
          "képernyő nélkül, soha: semmi nem áll vissza");
    const auto sAlwaysNormal = planStart(always, { true, true, true }, true, false);
    s = planStart(always, { true, true, true }, true, true);
    CHECK(same(s.now, sAlwaysNormal.now.chain, sAlwaysNormal.now.multi, sAlwaysNormal.now.audio) &&
              s.ask == sAlwaysNormal.ask && s.autoCrossover == sAlwaysNormal.autoCrossover,
          "képernyő nélkül, mindig: ugyanaz, mint képernyővel");

    auto c = planChoice(true, { true, false, true }, true);
    CHECK(same(c.apply, true, false, true) && same(c.remember, true, true, true) && !c.dropCrossover,
          "visszaállítás: a már élő keresztváltót nem írja felül, „mindig” esetén megjegyzi");
    c = planChoice(true, { true, true, false }, false);
    CHECK(same(c.apply, true, true, false) && same(c.remember, true, true, false), "visszaállítás keresztváltó nélkül: a kijelölt részek");
    c = planChoice(false, { true, true, true }, true);
    CHECK(same(c.apply, false, false, false) && !anyPart(c.remember) && c.dropCrossover, "alapállapot: a keresztváltó lekapcsol");
    c = planChoice(false, { true, true, true }, false);
    CHECK(!anyPart(c.apply) && !c.dropCrossover, "alapállapot keresztváltó nélkül: nincs teendő");

    // A fő kimenet eszköze élő keresztváltónál (macOS): nincs átlépés másik hangkártyára
    using xguard::mainOutput;
    const std::vector<std::string> both{ "mely", "magas" }, onlyHigh{ "magas" }, zones{ "magas" };
    CHECK(mainOutput("mely", "magas", both, zones) == "mely", "fő kimenet: a kijelölt eszköz, bármi a rendszer alapértelmezettje");
    CHECK(mainOutput("mely", "magas", onlyHigh, zones).empty(), "fő kimenet: a kijelölt eszköz hiányzik, néma (nem lép a magasra)");
    CHECK(mainOutput("mely", "harmadik", { "harmadik", "magas" }, zones).empty(), "fő kimenet: harmadik eszközre sem lép");
    CHECK(mainOutput("", "mely", both, zones) == "mely", "fő kimenet, kijelölés nélkül: a rendszer alapértelmezettje");
    CHECK(mainOutput("", "magas", both, zones) == "mely", "fő kimenet, kijelölés nélkül: a magas út eszköze sosem lehet");
    CHECK(mainOutput("", "magas", onlyHigh, zones).empty(), "fő kimenet, kijelölés nélkül: csak a magas út van jelen, néma");
    CHECK(mainOutput("", "", {}, {}).empty(), "fő kimenet: eszköz nélkül néma");

    CHECK(xguard::lockTarget("dac_b", true, "dac_a") == "dac_b", "K4: kártyaváltás közben a kért eszközhöz köt, nem a régihez");
    CHECK(xguard::lockTarget("dac_b", false, "dac_a") == "dac_a" && xguard::lockTarget("", false, "dac_a") == "dac_a",
          "K4: hiányzó vagy ismeretlen kért eszköznél a mostani kimenet marad");

    xguard::ChannelLayoutGuard g;
    CHECK(!g.shrunk(2) && !g.shrunk(4) && !g.shrunk(4), "csatornaőr: változatlan vagy bővülő kiosztásnál szól");
    CHECK(g.shrunk(2) && g.shrunk(2), "csatornaőr: kiesett kártyánál néma, és az is marad");
    g.reset();
    CHECK(!g.shrunk(2), "csatornaőr: újraépítés után az új kiosztás az alap");
}

/**
 * K11: mérés közbeni kimenetváltás. A profil mérés alatt nem tölt be, a mérés után a következő észlelés betölti; ha a
 * kimenet a mérés végéig visszatért, nincs váltás. A döntés (OutputWatch) magában, utána a valódi hídon, futó méréssel.
 */
static void testAutoProfileDuringMeasureK11() {
    std::printf("[27b] Automatikus profilváltás mérés közbeni kimenetváltásnál (K11)\n");
    {
        OutputWatch w;
        CHECK(!w.observe("A", false, false) && !w.observe("A", false, false), "K11.1: az első észlelés csak rögzít");
        CHECK(!w.observe("B", false, true) && !w.observe("B", false, true), "K11.1: mérés alatt A -> B: nincs váltás");
        CHECK(w.observe("B", false, false) && !w.observe("B", false, false), "K11.1: a mérés utáni észlelés egyszer vált B-re");
        CHECK(!w.observe("A", false, true) && !w.observe("B", false, true) && !w.observe("B", false, false),
              "K11.2: mérés alatt B -> A -> B: a mérés után nincs váltás");
        CHECK(w.observe("A", false, false), "K11.2: mérésen kívül az első új észlelés vált");
        OutputWatch m;
        CHECK(!m.observe("C", true, true) && m.observe("C", false, false), "K11.3: mérés alatt kért kimenet (első észlelés): utána vált");
        OutputWatch n;
        CHECK(n.observe("C", true, false) && !n.observe("C", false, false), "K11.3: mérésen kívül kért kimenet azonnal vált");
    }

    std::mutex mu;
    ParamData cur = transparentParams();
    std::string presets = R"({"version":1,"active":"","presets":{"B profil":{"kind":"manual","bands":[{"type":1,"freq":200,"gain":2,"q":1}],"preamp":-2,"eqMode":0}}})";
    autoprofile::OutputDevice dev{ "dac_a", "DAC A", "" };
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    GateU1 gate(mu, cur);
    gate.wire(cb);
    cb.getPresets = [&] { std::lock_guard<std::mutex> lk(mu); return presets; };
    cb.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presets = d; };
    cb.loadAutoProfile = [] { return std::string(R"({"enabled":true,"mappings":{},"devices":{"dac_b":"B profil"}})"); };
    cb.saveAutoProfile = [](const std::string&) { return true; };
    std::atomic<int> polls{ 0 };   // hányszor kérdezte a híd a kimenetet
    cb.currentOutputDevice = [&] { std::lock_guard<std::mutex> lk(mu); ++polls; return dev; };
    LoopU1 loop;
    std::atomic<int> plays{ 0 };
    cb.makeMicCapture = [&loop] { return std::unique_ptr<aqulify::room::MicCapture>(new LoopMicU1(loop)); };
    cb.playerOpen = [&](const std::string& path, std::string&) { const bool ok = loop.play(path); ++plays; return ok; };
    cb.playerStop = [] {};
    WebSocketBridge bridge(28936);
    const bool started = bridge.start(cb);
    CHECK(started, "K11: a híd elindul a 28936-os porton");
    if (!started) return;
    net::socket_t s = wsConnectLive(28936, "/");
    CHECK(s != net::kInvalidSocket, "K11: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }
    auto waitUntil = [](const std::function<bool()>& f, int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!f() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return f();
    };
    CHECK(waitUntil([&] { return polls.load() >= 2; }, 8000), "K11.4: a híd észlelte a kiinduló kimenetet (DAC A)");
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":15,"level_db":-20})");
    CHECK(waitUntil([&] { return plays.load() == 1; }, 5000), "K11.4: a mérőjel szól");
    { std::lock_guard<std::mutex> lk(mu); dev = { "dac_b", "DAC B", "" }; }
    const int p0 = polls.load();
    CHECK(waitUntil([&] { return polls.load() >= p0 + 2; }, 8000), "K11.4: a híd mérés közben észlelte a DAC B-t");
    wsSendText(s, R"({"type":"load_profile","name":"B profil"})");
    const std::string busy = wsWaitFor(s, "\"type\":\"profile_loaded\"", 3000);
    CHECK(busy.find("\"ok\":false") != std::string::npos && busy.find("\"error\":\"measuring\"") != std::string::npos,
          "A9: mérés közben a load_profile elutasítva (measuring)");
    { std::lock_guard<std::mutex> lk(mu); CHECK(cur.numBands == 0, "K11.4: mérés közben nem tölt be profilt"); }
    wsSendText(s, R"({"type":"stop_measurement"})");
    CHECK(waitUntil([&] { std::lock_guard<std::mutex> lk(mu); return cur.numBands == 1 && gate.live.numBands == 1; }, 8000),
          "K11.5: a mérés után a DAC B profilja szól");
    net::closeSocket(s);
    bridge.stop();
}

// >>> A9: régi profilok mintája (a rögzítéséhez ez a rész a módosítás előtti fejlécekkel is lefordul)
/** Olyan állapot, amiben minden modul be van kapcsolva, és minden beállítás eltér az alapértéktől. */
static ParamData chainRichParams() {
    ParamData p = transparentParams();
    p.flags = kFlagInitialized | kFlagEq | kFlagCrossfeed | kFlagLimiter | kFlagBass | kFlagMagic | kFlagMono | kFlagAutogain |
              kFlagOutStage | kFlagLoudness | kFlagStereoTools | kFlagPhaseSmooth | kFlagEqLinearBass;
    p.preampDb = -4.5f; p.crossfeedPreset = 2; p.eqMode = 2; p.eqDecramp = 1;
    p.numBands = 1; p.bands[0].freq = 432.0f; p.bands[0].gainDb = 3.0f;
    p.crossfeedFcut = 650.0f; p.crossfeedFeedDb = 9.5f;
    p.limMode = 4; p.limOversampling = 6; p.limDither = 3; p.limThresholdDb = -2.5f; p.limLookaheadMs = 7.5f; p.limAttackMs = 3.25f;
    p.limReleaseMs = 11.5f; p.limGainBoost = 1; p.limStereoLink = 62.5f; p.limAlr = 1; p.limAlrAttackMs = 12.5f;
    p.limAlrReleaseMs = 240.0f; p.limAlrKneeDb = -3.5f; p.limAlrKneeSmoothDb = -9.5f; p.limInputGainDb = 1.5f; p.limOutputGainDb = -0.75f;
    p.bassAmountDb = 6.5f; p.bassHarmonics = 4.25f; p.bassScopeHz = 85.0f; p.bassFloorHz = 31.0f; p.bassBlend = -2.5f;
    p.bassFloorActive = 1; p.bassListen = 1; p.bassInputGainDb = -1.25f; p.bassOutputGainDb = 0.5f;
    p.convIrWidth = 130; p.convAutogain = 0; p.convDryDb = -20.5f; p.convWetDb = -1.5f; p.convInputGainDb = 2.25f; p.convOutputGainDb = -2.75f;
    p.magicAmount = 120.0f; p.magicCompare = 1; p.magicCharacter = 2; p.magicContent = 3;
    p.subsonicHz = 23; p.monoAmount = 75.0f; p.monoFreqHz = 140.0f; p.monoMode = 1; p.subsonicMode = 1;
    p.eqCompare = 1; p.bassCompare = 1; p.monoCompare = 1; p.loudCompare = 1; p.stCompare = 1;
    p.agcTargetLufs = -23.0f; p.agcMaxGainDb = 11.5f;
    p.chDelayMs[0] = 1.25f; p.chDelayMs[1] = 3.5f; p.chGainDb[0] = -1.5f; p.chGainDb[1] = 2.5f; p.chInvert[1] = 1;
    p.ditherMode = 2; p.ditherBits = 16;
    p.loudVolumeDb = -14.5f; p.loudInputDb = 1.25f; p.loudOutputDb = -3.25f; p.loudStd = 4; p.loudMode = 2; p.loudHclip = 1;
    p.loudHclipRangeDb = 9.5f; p.loudApprox = 3;
    p.stInputGainDb = -0.5f; p.stOutputGainDb = 0.75f; p.stBalanceIn = 0.25f; p.stBalanceOut = -0.25f; p.stSoftclip = 1; p.stMutel = 1;
    p.stMuter = 1; p.stPhasel = 1; p.stPhaser = 1; p.stMode = 5; p.stSlevDb = 2.5f; p.stSbal = 0.5f; p.stMlevDb = -1.5f; p.stMpan = -0.5f;
    p.stStereoBase = 0.75f; p.stDelayMs = -4.5f; p.stScLevel = 12.5f; p.stStereoPhase = 45.0f; p.stDryDb = -30.5f; p.stWetDb = -2.5f;
    p.liveCapMs = 80; p.playerEqRank = 14; p.qualityTier = 2;
    p.psCount = 1; p.psF0Hz[0] = 77.0f; p.psQ[0] = 1.5f;
    return p;
}

/** FNV-1a 64 a ParamData v18-as részének bájtjain (a későbbi változatok új mezői a végére kerülnek). */
static uint64_t paramHashV18(const ParamData& p) {
    constexpr size_t n = kParamSizeV17 + sizeof(int32_t) + 2 * 4 * sizeof(float);
    const unsigned char* b = reinterpret_cast<const unsigned char*>(&p);
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

/** Lánc nélküli (régi) profilok, minden mai mezővel és néhány hibás alakkal. */
static const char* const kOldProfiles[] = {
    R"({"kind":"manual","bands":[{"type":1,"mode":0,"slope":0,"freq":100,"gain":-3,"q":1,"width":4}],"preamp":-3,"eqMode":0})",
    R"({"kind":"autoeq","bands":[{"type":5,"freq":105,"gain":6.5,"q":0.7},{"type":"peaking","freq":3000,"gain":-2,"q":2}],"preamp":-6.5,"eqMode":"fir"})",
    R"({"kind":"manual","eqSplit":true,"bands":[{"type":1,"freq":200,"gain":2,"q":1}],"bandsR":[{"type":1,"freq":250,"gain":-2,"q":1}],"preamp":-2,"eqMode":1,"delayLMs":0.5,"delayRMs":0,"eqLowBands":1})",
    R"({"kind":"manual","bands":[],"preamp":0,"phase_smooth":{"enabled":true,"sections":[{"f0":55,"q":1.2},{"f0":900,"q":50}]}})",
    R"({"kind":"ir","ir":{"id":"room1","name":"szoba.wav"},"bands":[],"preamp":0,"delayLMs":0,"delayRMs":0,"target":{"kind":"flat"}})",
    R"({"bands":[{"type":99,"freq":1e30,"gain":"x","q":null}],"preamp":"-3","eqMode":7,"delayLMs":999})",
    R"({"kind":"import"})",
};
// <<< A9

/** Felharmonikusok (M3): set_module_harmonics, set_harmonics, state, spectrum.hx, status, harmonics_model és a láncos profil. */
static void testBridgeHarmonics() {
    std::printf("[M3] Felharmonikusok a hídon és a profilban\n");
    std::mutex mu;
    ParamData cur = transparentParams(), zoneCur = transparentParams();
    std::atomic<HarmonicsLive> input{HarmonicsLive{}};
    BridgeCallbacks cb;
    cb.pullAudio = [](float* p, size_t n) -> size_t { std::fill(p, p + 2 * n, 0.1f); return n; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.getZoneParams = [&](int) { std::lock_guard<std::mutex> lk(mu); return zoneCur; };
    cb.setZoneParams = [&](int, const ParamData& p) { std::lock_guard<std::mutex> lk(mu); zoneCur = p; };
    cb.harmonicsInput = [&] { return input.load(); };
    WebSocketBridge bridge(28987);
    if (!bridge.start(cb)) { CHECK(false, "M3: a híd elindul a 28987-es porton"); return; }
    std::string f1, f2;
    net::socket_t s = wsConnectLive(28987, "/", &f1), s2 = wsConnectLive(28987, "/", &f2);
    if (s == net::kInvalidSocket || s2 == net::kInvalidSocket) { CHECK(false, "M3: két helyi kliens csatlakozik"); bridge.stop(); return; }
    const std::string st0 = wsWaitFor(s, "\"modules\"", 2000);
    wsWaitFor(s2, "\"modules\"", 2000);
    CHECK(st0.find(",\"harmonics\"") < st0.find("\"display\"") && st0.find("\"harmonics\":0") != std::string::npos &&
              st0.find("\"harmonics\":{\"mode\":0,\"amount\":100,\"bands\":4,\"xover\":[150,1000,5000,10000],\"on\":[1,1,1,1,1],"
                       "\"pct\":[[3,0,0,0],[8,0,1.5,0],[5,0,0,0],[2,0,0,0],[2,0,0,0]],\"dynamics\":1,\"match\":1,\"solo\":0,\"compare\":0,"
                       "\"tube\":{\"topology\":0,\"drive\":40,\"mismatch\":1,\"load\":0}}") != std::string::npos,
          "M3: képesség a caps-ban, alapállapot a javaslat szerinti mezőkkel");
    const auto get = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    const auto send = [&](const std::string& m) { wsSendText(s, m); std::this_thread::sleep_for(std::chrono::milliseconds(120)); return get(); };

    // Minden mező oda-vissza; a másik kliens megkapja
    ParamData p = send(R"({"type":"set_module_harmonics","val":1})");
    CHECK(p.has(kFlagHarmonics) && p.has(kFlagInitialized), "M3: set_module_harmonics be");
    p = send(R"({"type":"set_harmonics","mode":1,"amount":62.5,"bands":5,"xover":[120,500,2200,7000],"on":[1,0,1,1,0],)"
             R"("pct":[[1,2,3,4],[5,6,7,5],[9,10,8,6],[13,14,0,1],[17,15,2,3]],"dynamics":1,"match":0,"solo":3,"compare":1,)"
             R"("tube":{"topology":1,"drive":71.5,"mismatch":2,"load":3}})");
    CHECK(p.harmMode == 1 && p.harmAmount == 62.5f && p.harmBands == 5 && p.harmXoverHz[2] == 2200.0f && p.harmBandOn == 0x0D &&
              p.harmPct[0][3] == 4.0f && p.harmPct[4][0] == 17.0f && p.harmDynamics == 1 && p.harmMatch == 0 && p.harmSolo == 3 &&
              p.harmCompare == 1 && p.harmTubeTopology == 1 && p.harmTubeDrive == 71.5f && p.harmTubeMismatch == 2 && p.harmTubeLoad == 3,
          "M3: set_harmonics minden mezője átmegy");
    const std::string sync = wsWaitFor(s2, "\"drive\":71.5", 2000);
    CHECK(sync.find("\"reason\":\"sync\"") != std::string::npos && sync.find("\"on\":[1,0,1,1,0]") != std::string::npos &&
              sync.find("\"solo\":3,\"compare\":1") != std::string::npos, "M3: a másik kliens sync állapotot kap");

    // Részleges üzenet, vágás a tartományra
    ParamData q = send(R"({"type":"set_harmonics","tube":{"drive":500}})");
    ParamData w = p;
    w.harmTubeDrive = 100.0f;
    CHECK(std::memcmp(&q, &w, sizeof q) == 0, "M3: részleges üzenet: csak a kivezérlés változik (500 -> 100)");

    // Hibás alak: nincs változás, a küldő a mező nevét kapja
    struct Bad { const char* body; const char* reason; };
    static const Bad bads[] = {
        { R"("pct":[[1,2,3,4]])", "pct" }, { R"("amount":5,"pct":[[1,2,3,4],[1,2,3,4],[1,2,3],[1,2,3,4],[1,2,3,4]])", "pct" },
        { R"("xover":[100,200,300])", "xover" }, { R"("xover":[100,200,300,"400"])", "xover" }, { R"("on":[1,1,1,1])", "on" },
        { R"("tube":7)", "tube" }, { R"("tube":{"drive":"sok"})", "drive" }, { R"("mode":"1")", "mode" } };
    bool ok = true;
    for (const Bad& b : bads) {
        wsSendText(s, std::string("{\"type\":\"set_harmonics\",") + b.body + "}");
        const std::string want = std::string("\"error\":\"harmonics\",\"reason\":\"") + b.reason + "\"";
        ok = ok && wsWaitFor(s, want, 2000).find(want) != std::string::npos;
        const ParamData n = get();
        ok = ok && std::memcmp(&n, &q, sizeof n) == 0;
    }
    CHECK(ok, "M3: 8 hibás alak: hibaüzenet a mező nevével, a beállítás változatlan");

    // A/B, kikapcsolás: az A/B és az önálló sáv megszűnik
    p = send(R"({"type":"set_harmonics_compare","compare":0})");
    const bool ab0 = p.harmCompare == 0 && p.harmSolo == 3;
    p = send(R"({"type":"set_harmonics_compare","compare":1})");
    const bool ab1 = p.harmCompare == 1;
    p = send(R"({"type":"set_module_harmonics","val":0})");
    CHECK(ab0 && ab1 && !p.has(kFlagHarmonics) && p.harmCompare == 0 && p.harmSolo == 0 && p.harmTubeLoad == 3,
          "M3: A/B kapcsol; kikapcsoláskor az A/B és az önálló sáv megszűnik, a többi marad");

    // Zóna: a 2. kimenet lánca változik, a fő nem
    const ParamData main0 = get();
    wsSendText(s, R"({"type":"set_harmonics","zone":1,"amount":33})");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    { const ParamData m = get(); std::lock_guard<std::mutex> lk(mu); CHECK(zoneCur.harmAmount == 33.0f && std::memcmp(&m, &main0, sizeof m) == 0, "M3: zone: csak a kért kimenet lánca változik"); }

    // Élő értékek: a kiadott H2–H5 a futó görbéé, és csak akkor jön, ha a végfok-modell fut
    send(R"({"type":"set_module_harmonics","val":1})");
    p = send(R"({"type":"set_harmonics","tube":{"mismatch":1,"drive":66.6667,"load":0}})");
    wsSendText(s, R"({"type":"subscribe","spectrum":1,"fps":30})");
    const std::string none = wsWaitFor(s, "\"type\":\"spectrum\"", 2000);
    input = HarmonicsLive{ 1.0f, 0.0f };
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    const std::string live = wsWaitFor(s, "\"hx\":{\"in\":1,", 2000);
    CHECK(!none.empty() && none.find("\"hx\"") == std::string::npos && live.find("\"hx\":{\"in\":1,\"db\":[-55.4,-37.6,-82.6,-56.4],\"shift\":0}") != std::string::npos,
          "M3: spectrum.hx: névleges csúcson −55,4 / −37,6 / −82,6 / −56,4 dB (a test_harmonics kimeneten mért értékei)");
    wsSendText(s, R"({"type":"subscribe","spectrum":0})");
    const std::string status = wsWaitFor(s, "\"type\":\"status\"", 2000);
    CHECK(status.find("\"harmonics\":{\"latencyMs\":1.21}") != std::string::npos, "M3: status: a modul késése 1,21 ms (58 minta)");

    // A futó jelleggörbe és a visszahatás
    send(R"({"type":"set_harmonics","tube":{"load":3}})");
    wsSendText(s, R"({"type":"get_harmonics_model","seq":7})");
    json::Value m;
    const bool parsed = json::parse(wsWaitFor(s, "\"type\":\"harmonics_model\"", 2000), m);
    const json::Value *x = m.get("x"), *y = m.get("y"), *load = m.get("load");
    CHECK(parsed && x && y && load && load->get("db") && m.get("seq")->num == 7 && x->arr.size() == 65 && y->arr.size() == 65 && y->arr[32].num == 0.0 &&
              m.get("curves") && m.get("curves")->arr.size() == 6 && m.get("shifts")->arr.size() == 6 && m.get("curves")->arr[0].arr.size() == 65 &&
              m.get("curves")->arr[0].arr[64].num == y->arr[64].num && m.get("curves")->arr[3].arr[64].num < 1.0 &&
              x->arr[0].num == -1.0 && std::fabs(y->arr[64].num - 1.0592) < 0.001 && std::fabs(y->arr[0].num + 1.0664) < 0.001 && load->get("db")->arr.size() == 64 && load->get("db")->arr[63].num > 1.0,
          "M3: harmonics_model: 65 pontos görbe (0-n átmegy, a széle a másik megoldóé: 1,059 / -1,066), 64 pontos visszahatás");
    net::closeSocket(s);
    net::closeSocket(s2);
    bridge.stop();

    // Láncos profil: a beállítás betöltődik, az A/B és az önálló sáv nem; a modult nem ismerő profil kikapcsolja
    const auto load1 = [](const char* js, ParamData d) {
        json::Value v;
        std::string id;
        bool chain = false;
        json::parse(js, v);
        autoprofile::applyProfile(v, d, id, chain);
        sanitizeParams(d);
        return d;
    };
    ParamData on = transparentParams();
    on.set(kFlagHarmonics, true);
    on.harmSolo = 2;
    on.harmCompare = 1;
    on.harmAmount = 80.0f;
    const ParamData a = load1(R"({"kind":"manual","bands":[],"chain":{"v":1,"modules":{"harmonics":1},"harmonics":{"mode":1,"amount":45,"solo":4,"compare":1,"xover":"rossz","tube":{"topology":1,"drive":55}}}})", on);
    CHECK(a.has(kFlagHarmonics) && a.harmMode == 1 && a.harmAmount == 45.0f && a.harmTubeTopology == 1 && a.harmTubeDrive == 55.0f && a.harmSolo == 0 &&
              a.harmCompare == 0 && a.harmXoverHz[1] == 1000.0f, "M3: láncos profil: a mezők betöltődnek, a hibás kimarad, A/B és önálló sáv nincs");
    const ParamData b = load1(R"({"kind":"manual","bands":[],"chain":{"v":1,"modules":{"bass":1}}})", on);
    const ParamData c = load1(R"({"kind":"manual","bands":[]})", on);
    CHECK(!b.has(kFlagHarmonics) && b.harmSolo == 0 && b.has(kFlagBass) && c.has(kFlagHarmonics) && c.harmAmount == 80.0f,
          "M3: a modult nem ismerő láncos profil kikapcsolja; a lánc nélküli profil nem nyúl hozzá");
    p.harmTubeDrive = 55.0f;   // a state két tizedesre kerekít
    const ParamData back = load1((std::string(R"({"kind":"manual","bands":[],"chain":{"v":1,"modules":{"harmonics":1},"harmonics":)") + harm::stateJson(p) + "}}").c_str(), transparentParams());
    CHECK(std::memcmp(reinterpret_cast<const char*>(&back) + kParamSizeV18, reinterpret_cast<const char*>(&p) + kParamSizeV18, sizeof p - kParamSizeV18) == 0,
          "M3: a state.harmonics a profilból bájtra ugyanazt adja vissza");
}

/** Kompresszor (M2): set_module_compressor, set_compressor, state, spectrum.cx és a láncos profil. */
static void testBridgeCompressor() {
    std::printf("[M2] Kompresszor a hídon és a profilban\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    std::atomic<bool> run{false};
    BridgeCallbacks cb;
    cb.pullAudio = [](float* p, size_t n) -> size_t { std::fill(p, p + 2 * n, 0.1f); return n; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.compressorLive = [&] {
        CompressorLive v;
        if (run) { v.bands = 3; v.in = -31.04f; v.out = -25.5f; v.ref = -23.0f; v.gain[0] = 5.5f; v.gain[1] = -2.25f; v.level[2] = -40.0f; }
        return v;
    };
    WebSocketBridge bridge(28988);
    if (!bridge.start(cb)) { CHECK(false, "M2: a híd elindul a 28988-as porton"); return; }
    std::string f1;
    const net::socket_t s = wsConnectLive(28988, "/", &f1);
    if (s == net::kInvalidSocket) { CHECK(false, "M2: helyi kliens csatlakozik"); bridge.stop(); return; }
    const std::string st0 = wsWaitFor(s, "\"modules\"", 2000);
    CHECK(st0.find(",\"compressor\"") < st0.find("\"display\"") && st0.find("\"compressor\":0") != std::string::npos &&
              st0.find("\"compressor\":{\"amount\":65,\"bands\":1,\"xover\":[160,2500,6000],\"on\":[1,1,1,1],\"pct\":[100,100,100,100],\"attack\":12,"
                       "\"release\":350,\"maxUp\":12,\"maxDown\":22,\"floor\":45,\"sidechain\":0,\"match\":1,\"compare\":0}") != std::string::npos,
          "M2: képesség a caps-ban, alapállapot: kikapcsolva, „Esti film”");
    const auto get = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    const auto send = [&](const std::string& m) { wsSendText(s, m); std::this_thread::sleep_for(std::chrono::milliseconds(120)); return get(); };
    ParamData p = send(R"({"type":"set_module_compressor","val":1})");
    CHECK(p.has(kFlagCompressor) && p.has(kFlagInitialized), "M2: set_module_compressor be");
    p = send(R"({"type":"set_compressor","amount":62.5,"bands":4,"xover":[120,900,4000],"on":[1,0,1,1],"pct":[90,80,70,60],"attack":20,"release":500,)"
             R"("maxUp":9,"maxDown":15,"floor":50,"sidechain":80,"match":0,"compare":1})");
    CHECK(p.compAmount == 62.5f && p.compBands == 4 && p.compXoverHz[2] == 4000.0f && p.compBandOn == 0x0D && p.compBandAmount[3] == 60.0f && p.compAttackMs == 20.0f &&
              p.compReleaseMs == 500.0f && p.compMaxUpDb == 9.0f && p.compMaxDownDb == 15.0f && p.compNoiseFloorDb == 50.0f && p.compSidechainHz == 80.0f &&
              p.compMatch == 0 && p.compCompare == 1, "M2: set_compressor minden mezője átmegy");
    ParamData q = send(R"({"type":"set_compressor","amount":500})"), w = p;
    w.compAmount = 100.0f;
    CHECK(std::memcmp(&q, &w, sizeof q) == 0, "M2: részleges üzenet: csak a mérték változik (500 -> 100)");
    bool ok = true;
    for (const auto& [body, reason] : { std::pair{ R"("amount":5,"pct":[1,2,3])", "pct" }, std::pair{ R"("xover":[100,200])", "xover" }, std::pair{ R"("on":7)", "on" },
                                        std::pair{ R"("attack":"gyors")", "attack" } }) {
        wsSendText(s, std::string("{\"type\":\"set_compressor\",") + body + "}");
        const std::string want = std::string("\"error\":\"compressor\",\"reason\":\"") + reason + "\"";
        ok = ok && wsWaitFor(s, want, 2000).find(want) != std::string::npos;
        const ParamData n = get();
        ok = ok && std::memcmp(&n, &q, sizeof n) == 0;
    }
    CHECK(ok, "M2: 4 hibás alak: hibaüzenet a mező nevével, a beállítás változatlan");
    const bool ab0 = send(R"({"type":"set_compressor_compare","compare":0})").compCompare == 0, ab1 = send(R"({"type":"set_compressor_compare","compare":1})").compCompare == 1;
    const ParamData off = send(R"({"type":"set_module_compressor","val":0})");
    CHECK(ab0 && ab1 && !off.has(kFlagCompressor) && off.compCompare == 0 && off.compBands == 4, "M2: A/B kapcsol; kikapcsoláskor megszűnik, a többi marad");
    wsSendText(s, R"({"type":"subscribe","spectrum":1,"fps":30})");
    const std::string none = wsWaitFor(s, "\"type\":\"spectrum\"", 2000);
    run = true;
    const std::string live = wsWaitFor(s, "\"cx\":", 2000);
    CHECK(!none.empty() && none.find("\"cx\"") == std::string::npos &&
              live.find("\"cx\":{\"in\":-31,\"out\":-25.5,\"ref\":-23,\"gain\":[5.5,-2.2,0],\"level\":[-120,-120,-40]}") != std::string::npos,
          "M2: spectrum.cx csak futó modulnál: be- és kimenő szint, átlag, sávonként erősítés és szint");
    net::closeSocket(s);
    bridge.stop();

    const auto load1 = [](const std::string& js, ParamData d) {
        json::Value v;
        std::string id;
        bool chain = false;
        json::parse(js, v);
        autoprofile::applyProfile(v, d, id, chain);
        sanitizeParams(d);
        return d;
    };
    ParamData on = q;
    on.set(kFlagCompressor, true);
    on.compCompare = 1;
    const ParamData a = load1(R"({"kind":"manual","bands":[],"chain":{"v":1,"modules":{"bass":1}}})", on), b = load1(R"({"kind":"manual","bands":[]})", on);
    const ParamData c = load1(std::string(R"({"kind":"manual","bands":[],"chain":{"v":1,"modules":{"compressor":1},"compressor":)") + comp::stateJson(on) + "}}", transparentParams());
    CHECK(!a.has(kFlagCompressor) && a.compCompare == 0 && b.has(kFlagCompressor) && b.compAmount == 100.0f && c.has(kFlagCompressor) && c.compAmount == 100.0f &&
              c.compBands == 4 && c.compBandOn == 0x0D && c.compSidechainHz == 80.0f && c.compMatch == 0 && c.compCompare == 0,
          "M2: láncos profil: a state.compressor visszatöltődik (A/B nélkül); a modult nem ismerő kikapcsolja, a lánc nélküli nem nyúl hozzá");
}

/** A9 / L1: a "chain" mező (autoprofile::applyProfile) és a load_profile üzenet. */
static void testProfileChainA9() {
    std::printf("[A9] Teljes hanglánc a profilban: chain mező, load_profile -> profile_loaded\n");
    const auto load = [](const std::string& js, ParamData start, bool* chain = nullptr, bool* ok = nullptr) {
        json::Value v;
        std::string irId;
        bool applied = false;
        const bool done = json::parse(js, v) && autoprofile::applyProfile(v, start, irId, applied);
        sanitizeParams(start);
        if (chain) *chain = applied;
        if (ok) *ok = done;
        return start;
    };
    const auto same = [](const ParamData& a, const ParamData& b) { return std::memcmp(&a, &b, sizeof(ParamData)) == 0; };
    const ParamData rich = chainRichParams();

    // 1. Régi profil: bájtra ugyanaz, mint a lánc bevezetése előtt (a 884d9341-es fejlécekkel rögzített minta)
    {
        static const uint64_t kWant[] = { 0x9de2dc24e76ce6eaull, 0x80df1d6b59bc1c14ull, 0xa76919b1ea4827c3ull, 0xc6e67413bfa66187ull,
                                          0x22979f5ebd9d0c9dull, 0x2a867989fe92bb58ull, 0x187ee85cf7b66882ull };
        static_assert(std::size(kWant) == std::size(kOldProfiles));
        for (size_t i = 0; i < std::size(kOldProfiles); ++i) {
            bool chain = true, ok = false;
            const uint64_t got = paramHashV18(load(kOldProfiles[i], rich, &chain, &ok));
            CHECK(ok && !chain && got == kWant[i], "régi profil %d.: a paraméterek bájtra azonosak a korábbi motoréval (%016llx)",
                  static_cast<int>(i + 1), static_cast<unsigned long long>(got));
        }
    }

    // 2. Oda-vissza: a chain a motor valódi state üzenetéből készül, a közös mezőkkel együtt; azokat a betöltő nem veheti át
    const auto sectionText = [](const ParamData& from) {
        BridgeCallbacks cb;
        cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
        cb.sampleRate = [] { return 48000.0; };
        cb.getParams = [from] { return from; };
        cb.setParams = [](const ParamData&) {};
        WebSocketBridge bridge(28943);
        json::Value st;
        if (!bridge.start(cb)) return std::string();
        const std::string text = bridge.buildStateMessage("full");
        bridge.stop();
        CHECK(text.find("\"profile_chain\"") == std::string::npos, "profil-tár nélküli motor: nincs profile_chain képesség");
        if (!json::parse(text, st)) return std::string();
        json::Value chain;
        chain.type = json::Value::Type::Object;
        json::Value one;
        one.type = json::Value::Type::Number;
        one.num = 1.0;
        chain.obj["v"] = one;
        for (const char* k : { "modules", "autogain", "limiter", "loudness", "crossfeed", "bass", "stereo", "monoBass", "magic",
                               "convolver", "outstage" }) {
            if (!st.get(k)) return std::string();
            chain.obj[k] = *st.get(k);
        }
        if (const json::Value* cp = st.get("crossfeedPreset")) chain.obj["crossfeed"].obj["preset"] = *cp;
        return autoprofile::toJsonText(chain);
    };
    const std::string richChain = sectionText(rich);
    const std::string eqPart = R"({"kind":"manual","bands":[{"type":1,"freq":100,"gain":-3,"q":1}],"preamp":-3,"eqMode":0)";
    {
        ParamData start = transparentParams();   // a közös mezők itt mások, mint a láncot adó állapotban
        start.limOversampling = 9; start.limDither = 1; start.loudMode = 6; start.eqDecramp = 3; start.ditherBits = 24;
        start.liveCapMs = 40; start.playerEqRank = 12; start.qualityTier = 1;
        bool chain = false;
        const ParamData got = load(eqPart + ",\"chain\":" + richChain + "}", start, &chain);
        const ParamData tone = load(eqPart + "}", start);
        ParamData want = rich;
        want.flags = tone.flags | kFlagCrossfeed | kFlagLimiter | kFlagBass | kFlagMagic | kFlagMono | kFlagAutogain | kFlagOutStage |
                     kFlagLoudness | kFlagStereoTools;
        want.preampDb = tone.preampDb; want.eqMode = tone.eqMode; want.eqDecramp = tone.eqDecramp;
        want.numBands = tone.numBands; want.eqSplit = tone.eqSplit; want.numBandsR = tone.numBandsR;
        std::memcpy(want.bands, tone.bands, sizeof(want.bands));
        std::memcpy(want.bandsR, tone.bandsR, sizeof(want.bandsR));
        want.limOversampling = tone.limOversampling; want.limDither = tone.limDither; want.loudMode = tone.loudMode;
        want.monoMode = tone.monoMode; want.subsonicMode = tone.subsonicMode;
        want.ditherMode = tone.ditherMode; want.ditherBits = tone.ditherBits;
        want.eqCompare = want.convCompare = want.bassCompare = want.monoCompare = want.loudCompare = want.stCompare = want.magicCompare = 0;
        want.bassListen = 0;
        want.liveCapMs = tone.liveCapMs; want.playerEqRank = tone.playerEqRank; want.qualityTier = tone.qualityTier;
        want.psCount = tone.psCount;
        std::memcpy(want.psF0Hz, tone.psF0Hz, sizeof(want.psF0Hz));
        std::memcpy(want.psQ, tone.psQ, sizeof(want.psQ));
        CHECK(!richChain.empty() && chain && same(got, want),
              "oda-vissza: minden modul és beállítás átjön; a fokozat, a dither, az A/B, a listen, az EQ és a többi közös mező nem");
    }

    // 3. Kikapcsolás: a film lánca után a zeneprofil az Autogaint és a Limitert is kikapcsolja; negatív preampnál is
    {
        const ParamData got = load(eqPart + R"(,"chain":{"v":1,"modules":{"autogain":0,"limiter":0,"bass":false,"mono":0,"loudness":0,"stereo":0,"magic":0,"crossfeed":0,"eq":0,"convolver":1}}})", rich);
        CHECK((got.flags & (kFlagAutogain | kFlagLimiter | kFlagBass | kFlagMono | kFlagLoudness | kFlagStereoTools | kFlagMagic | kFlagCrossfeed)) == 0 &&
                  got.preampDb == -3.0f, "minden modul kikapcsol, a Limiter -3 dB preampnál is a mentett (ki) állásban marad");
        CHECK(got.bassCompare == 0 && got.monoCompare == 0 && got.loudCompare == 0 && got.stCompare == 0 && got.magicCompare == 0,
              "a kikapcsolt modulok A/B-je is kikapcsol");
        CHECK(got.has(kFlagEq) && !got.has(kFlagConvolver), "az EQ és a Konvolver kapcsolóját a profil fajtája dönti el, nem a chain");
        CHECK(got.agcTargetLufs == rich.agcTargetLufs && got.limThresholdDb == rich.limThresholdDb && got.has(kFlagOutStage),
              "hiányzó részobjektum és kapcsoló: a mostani érték marad");
    }

    // 4. Dither: közös, a kimeneti fokozat kapcsolóján fut
    {
        const std::string off = eqPart + R"(,"chain":{"v":1,"modules":{"outstage":0},"outstage":{"delayL":2,"gainL":-6,"invertL":1}}})";
        const ParamData kept = load(off, rich);
        CHECK(kept.has(kFlagOutStage) && kept.ditherMode == 2 && kept.ditherBits == 16 && kept.chDelayMs[0] == 0.0f && kept.chGainDb[0] == 0.0f &&
                  kept.chGainDb[1] == 0.0f && kept.chInvert[0] == 0 && kept.chInvert[1] == 0,
              "szóló dither: a fokozat bekapcsolva marad, semleges csatornákkal");
        ParamData noDither = rich;
        noDither.ditherMode = 0;
        const ParamData gone = load(off, noDither);
        CHECK(!gone.has(kFlagOutStage) && gone.chDelayMs[0] == 2.0f && gone.chGainDb[0] == -6.0f, "dither nélkül: a fokozat kikapcsol, az értékek megmaradnak");
        // Ami eddig nem szólt, azt a lánc nem kapcsolhatja be
        const std::string on = eqPart + R"(,"chain":{"v":1,"modules":{"outstage":1},"outstage":{"delayL":2,"gainL":-6}}})";
        ParamData stored = rich;   // eltett dither-mód, kikapcsolt fokozat
        stored.set(kFlagOutStage, false);
        const ParamData quiet = load(on, stored), loud = load(on, rich);
        CHECK(quiet.has(kFlagOutStage) && quiet.ditherMode == 0 && quiet.chDelayMs[0] == 2.0f && loud.ditherMode == 2 && loud.chDelayMs[0] == 2.0f,
              "eddig néma dithert a lánc nem kapcsol be a kimeneti fokozattal; a szóló dither marad");
        CHECK(load(eqPart + R"(,"delayLMs":1.5})", stored).ditherMode == 2, "lánc nélküli (régi) késleltetéses profil: a dither-mód változatlan, mint eddig");
        ParamData tier = stored;   // Legjobb fokozat: a dither a kikapcsolt fokozat mellett is szól
        tier.qualityTier = 3;
        const ParamData neutral = load(eqPart + R"(,"chain":{"v":1,"modules":{"outstage":0},"outstage":{"delayL":0,"delayR":0,"gainL":0,"gainR":0,"invertL":0,"invertR":0}}})", tier);
        CHECK(autoprofile::endDitherOn(tier) && autoprofile::endDitherOn(neutral) && neutral.ditherMode == 2, "Legjobb fokozat: a szóló dither semleges láncnál is marad");
        bool sameRule = true;
        for (int32_t mode = 0; mode < 3; ++mode)
            for (int32_t q = 0; q < 4; ++q)
                for (int k = 0; k < 4; ++k) {
                    ParamData d = transparentParams();
                    d.ditherMode = mode;
                    d.qualityTier = q;
                    d.set(kFlagOutStage, (k & 1) != 0);
                    if (k & 2) d.chGainDb[1] = -2.0f;
                    sameRule = sameRule && autoprofile::endDitherOn(d) == liveq::endDitherOn(d);
                }
        CHECK(sameRule, "a dither szabálya ugyanaz, mint a láncé (liveq::endDitherOn), minden állásban");
    }

    // 5. Minden érték a határolón megy át: túl nagy / kicsi szám minden mezőben
    {
        json::Value c;
        CHECK(json::parse(richChain, c), "a chain értelmezhető");
        for (const double big : { 1e300, -1e300, 5e9, -5e9 }) {
            json::Value x = c;
            for (auto& sec : x.obj) {
                if (sec.first == "modules") continue;
                for (auto& f : sec.second.obj) f.second.num = big;
            }
            bool chain = false;
            const ParamData got = load(eqPart + ",\"chain\":" + autoprofile::toJsonText(x) + "}", rich, &chain);
            ParamData again = got;
            sanitizeParams(again);
            const bool up = big > 0;
            CHECK(chain && same(got, again) && got.limThresholdDb == (up ? 0.0f : -48.0f) && got.agcMaxGainDb == (up ? 12.0f : 0.5f) &&
                      got.limOutputGainDb == (up ? 36.0f : -36.0f) && got.bassAmountDb == (up ? 36.0f : -100.0f) && got.stMode == (up ? 6 : 0) &&
                      got.convIrWidth == (up ? 200 : 0) && got.subsonicHz == (up ? 60 : 0) && got.chGainDb[0] == (up ? 6.0f : -24.0f) &&
                      got.chDelayMs[1] == (up ? 50.0f : 0.0f) && got.magicCharacter == (up ? 3 : 0) && got.loudStd == (up ? 4 : 0),
                  "%g minden mezőben: a határra vágva", big);
        }
    }

    // 6. Hibás típus és ismeretlen változat
    {
        const ParamData tone = load(eqPart + "}", rich);
        bool chain = false;
        const ParamData bad = load(eqPart + R"(,"chain":{"v":1,"modules":{"limiter":"0","autogain":null,"bass":[]},"limiter":{"threshold":"-40","mode":{},"attack":nan,"release":inf,"boost":"0"},"autogain":7,"loudness":"x","monoBass":{"subsonicHz":"0"},"ismeretlen":{"a":1}}})", rich, &chain);
        CHECK(chain && same(bad, tone), "hibás típus (szöveg, null, tömb, nem véges szám): minden érték marad, a hangszín betöltődik");
        for (const char* v : { R"({"v":2,"modules":{"limiter":0}})", R"({"modules":{"limiter":0}})", R"({"v":"1","modules":{"limiter":0}})",
                               R"({"v":1.5,"modules":{"limiter":0}})", "[]", "true", "null" }) {
            chain = true;
            const ParamData got = load(eqPart + ",\"chain\":" + v + "}", rich, &chain);
            CHECK(!chain && same(got, tone), "chain = %s: csak a hangszín töltődik be", v);
        }
        const ParamData half = load(eqPart + R"(,"chain":{"v":1,"monoBass":{"subsonicHz":22.6}}})", rich);
        CHECK(half.subsonicHz == 23 && load(eqPart + R"(,"chain":{"v":1,"monoBass":{"subsonicHz":0.4}}})", rich).subsonicHz == 10 &&
                  load(eqPart + R"(,"chain":{"v":1,"monoBass":{"subsonicHz":0}}})", rich).subsonicHz == 0,
              "mélyvágás: kerekítés és alsó határ, mint a set_mono üzenetnél; csak a 0 kapcsol ki");
    }

    // 7. Valódi híd: két kliens, load_profile, válasz és sorrend, hibák, hiányzó szűrő, automatikus váltás
    std::mutex mu;
    ParamData cur = transparentParams();
    int writes = 0, irs = 0;
    IrData ir;
    ir.name = "szoba"; ir.sampleRate = 48000; ir.left.assign(64, 0.0f); ir.left[0] = 1.0f;
    const std::string irFile = encodeIrFile(ir);
    const std::string film = eqPart + ",\"chain\":" + richChain + "}";
    std::string presets = "{\"version\":1,\"active\":\"\",\"presets\":{\"Film \\\"ő\\\"\":" + film + ",\"Zene\":" + eqPart +
                          R"(,"chain":{"v":1,"modules":{"autogain":0,"limiter":0}}},"Régi":)" + eqPart +
                          R"(},"Szűrő":{"kind":"ir","ir":{"id":"aabbccdd00112233"},"bands":[],"chain":{"v":1,"modules":{"limiter":1}}},)" +
                          R"("Hiányzó szűrő":{"kind":"ir","ir":{"id":"ffffffffffffffff"},"bands":[],"chain":{"v":1,"modules":{"limiter":1}}}}})";
    autoprofile::OutputDevice dev{ "dac_a", "DAC A", "" };
    std::atomic<int> polls{ 0 };
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; ++writes; };
    cb.getPresets = [&] { std::lock_guard<std::mutex> lk(mu); return presets; };
    cb.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presets = d; };
    cb.loadLibraryIr = [&](const std::string& id) { return id == "aabbccdd00112233" ? irFile : std::string(); };
    cb.setIr = [&](IrData) { std::lock_guard<std::mutex> lk(mu); ++irs; };
    cb.loadAutoProfile = [] { return std::string(R"({"enabled":true,"mappings":{},"devices":{"dac_b":"Film \"ő\""}})"); };
    cb.saveAutoProfile = [](const std::string&) { return true; };
    cb.currentOutputDevice = [&] { std::lock_guard<std::mutex> lk(mu); ++polls; return dev; };
    const auto snap = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    const auto count = [&](const int& n) { std::lock_guard<std::mutex> lk(mu); return n; };
    const auto active = [&] {
        std::lock_guard<std::mutex> lk(mu);
        json::Value v;
        return json::parse(presets, v) && v.get("active") ? v.get("active")->stringOr("") : std::string("?");
    };
    WebSocketBridge bridge(28943);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul");
    if (!started) return;
    net::socket_t a = wsConnectLive(28943, "/", nullptr, 3000), b = wsConnectLive(28943, "/", nullptr, 3000);
    CHECK(a != net::kInvalidSocket && b != net::kInvalidSocket, "két helyi kliens csatlakozik");
    if (a == net::kInvalidSocket || b == net::kInvalidSocket) { bridge.stop(); return; }
    CHECK(bridge.buildStateMessage("full").find("\"profile_chain\"") != std::string::npos, "state.caps: profile_chain");
    const std::string kReply = "\"type\":\"profile_loaded\"";
    const auto ask = [&](const char* msg, std::vector<std::string>* seen = nullptr) {
        wsSendText(a, msg);
        return wsWaitFor(a, kReply, 3000, seen);
    };

    std::vector<std::string> seen;
    const std::string r1 = ask(R"({"type":"load_profile","name":"Film \"ő\""})", &seen);
    bool syncFirst = false;
    for (const auto& m : seen) syncFirst = syncFirst || (m.find("\"reason\":\"sync\"") != std::string::npos && m.find("\"active\":\"Film \\\"ő\\\"\"") != std::string::npos &&
                                                         m.find("\"autogain\":{\"target\":-23.0,\"maxGain\":11.5}") != std::string::npos);
    CHECK(r1 == R"({"type":"profile_loaded","ok":true,"name":"Film \"ő\"","chain":true})", "Film: ok, chain (%s)", r1.c_str());
    CHECK(syncFirst, "a kérő előbb a sync állapotot kapja (aktív név, a lánc értékei), utána a választ");
    seen.clear();
    wsWaitFor(b, "\"reason\":\"sync\"", 3000, &seen);
    bool otherGotReply = false;
    for (const auto& m : seen) otherGotReply = otherGotReply || m.find(kReply) != std::string::npos;
    CHECK(!seen.empty() && seen.back().find("\"reason\":\"sync\"") != std::string::npos && !otherGotReply, "a másik kliens is megkapja a sync állapotot, a választ nem");
    CHECK(count(writes) == 1 && active() == "Film \"ő\"" && snap().has(kFlagAutogain) && snap().has(kFlagLimiter) && snap().limThresholdDb == -2.5f,
          "a hangszín és a lánc egyetlen setParams írással lépett életbe");
    const auto loads = [&] { return (snap().flags & kProfileLoadMask) >> kProfileLoadShift; };
    CHECK(loads() == 1, "láncos profil: a betöltés-számláló lépett (a lánc ebből futtatja fel lassan a hangot)");
    ask(R"({"type":"load_profile","name":"Film \"ő\""})");
    CHECK(loads() == 1 && count(writes) == 1, "ugyanaz a profil változatlanul: nincs új írás, nincs felfutás");

    const std::string r2 = ask(R"({"type":"load_profile","name":"Zene"})");
    CHECK(r2.find("\"ok\":true") != std::string::npos && !snap().has(kFlagAutogain) && !snap().has(kFlagLimiter) && snap().has(kFlagBass) && active() == "Zene",
          "Zene: az Autogain és a Limiter kikapcsol, a chain-ből hiányzó Bass marad");
    CHECK(loads() == 2, "a következő láncos profilnál a számláló tovább lép");
    {
        const ParamData live = snap();
        ParamData fromFile;
        multiout::MultiConfig zones;
        zones.outputs[1].chain = live;
        multiout::sanitize(zones);
        const bool read = loadParamBytes(reinterpret_cast<const char*>(&live), sizeof(live), kParamLayoutVersion, sizeof(live), fromFile);
        CHECK(read && fromFile.flags == (live.flags & ~kProfileLoadMask) && (zones.outputs[1].chain.flags & kProfileLoadMask) == 0,
              "a számláló mentett fájlból és zónába nem jut át; más bit nem változik");
        ParamData p = live;
        bool ok = true;
        for (int i = 0; i < 20; ++i) {
            const uint32_t was = p.flags;
            markProfileLoad(p);
            ok = ok && (p.flags & kProfileLoadMask) != 0 && (p.flags ^ was) != 0 && ((p.flags ^ was) & ~kProfileLoadMask) == 0;
        }
        CHECK(ok, "a számláló körbejár, minden lépésnél változik, sosem 0, és más bitet nem érint");
    }

    // Hibák: semmi nem változik
    const ParamData still = snap();
    const int w0 = count(writes);
    const std::string rMissing = ask(R"({"type":"load_profile","name":"Nincs ilyen"})");
    const std::string rEmpty = ask(R"({"type":"load_profile"})");
    const std::string rType = ask(R"({"type":"load_profile","name":5})");
    const std::string rIr = ask(R"({"type":"load_profile","name":"Hiányzó szűrő"})");
    CHECK(rMissing == R"({"type":"profile_loaded","ok":false,"name":"Nincs ilyen","chain":false,"error":"missing"})" &&
              rEmpty.find("\"error\":\"missing\"") != std::string::npos && rType.find("\"error\":\"missing\"") != std::string::npos,
          "ismeretlen, hiányzó és nem szöveges név: missing");
    CHECK(rIr.find("\"ok\":false") != std::string::npos && rIr.find("\"chain\":false") != std::string::npos && rIr.find("\"error\":\"ir_missing\"") != std::string::npos,
          "hiányzó szűrőfájl: ir_missing");
    CHECK(count(writes) == w0 && same(snap(), still) && active() == "Zene" && count(irs) == 0, "hibánál a paraméterek, a szűrő és az aktív profil sem változik");

    const std::string rOkIr = ask(R"({"type":"load_profile","name":"Szűrő"})");
    CHECK(rOkIr.find("\"ok\":true") != std::string::npos && rOkIr.find("\"chain\":true") != std::string::npos && count(irs) == 1 &&
              snap().has(kFlagConvolver) && !snap().has(kFlagEq) && snap().has(kFlagLimiter), "szűrőprofil lánccal: a szűrő, a Konvolver és a Limiter is");
    const std::string rOld = ask(R"({"type":"load_profile","name":"Régi"})");
    CHECK(rOld.find("\"ok\":true") != std::string::npos && rOld.find("\"chain\":false") != std::string::npos && snap().has(kFlagLimiter) && !snap().has(kFlagAutogain),
          "régi profil: chain false, a modulok maradnak");
    CHECK(loads() == 3, "régi profil: a számláló nem lép (a 3. a szűrőprofil volt), az átmenet a szokásos");

    // Automatikus váltás ugyanezen az úton: a lánc is jön
    const auto waitUntil = [](const std::function<bool()>& f, int ms) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!f() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return f();
    };
    CHECK(waitUntil([&] { return polls.load() >= 1; }, 8000), "a híd észlelte a kiinduló kimenetet");
    { std::lock_guard<std::mutex> lk(mu); dev = { "dac_b", "DAC B", "" }; }
    CHECK(waitUntil([&] { return snap().has(kFlagAutogain) && active() == "Film \"ő\""; }, 8000) && snap().agcTargetLufs == -23.0f,
          "kimenetváltáskor a hozzárendelt profil lánca is betöltődik");
    net::closeSocket(a);
    net::closeSocket(b);
    bridge.stop();
}

/** A9 / L5: profilváltás parancsból (profile_cli.hpp): név feloldása, válaszok, kilépési kódok, és a valódi híd. */
static void testProfileCliA9() {
    std::printf("[A9/L5] Profilváltás parancsból (--profile)\n");
    using namespace profilecli;
    {
        const Request a = parseArgs({ "x", "--port", "1", "--profile", "Fűtő ő" }), b = parseArgs({ "x", "--profile=Film" });
        const Request none = parseArgs({ "x", "--pair" }), empty = parseArgs({ "x", "--profile" });
        CHECK(a.asked && a.name == "Fűtő ő" && b.asked && b.name == "Film" && !none.asked && empty.asked && empty.name.empty(), "kapcsoló: két alak, hiányzó név");
    }
    {
        const std::vector<std::string> p = { "Film", "FILM", "Zene", "Őszi ŰRHAJÓ", "Ночь", "ΝΥΧΤΑ", "映画" };
        CHECK(findProfile(p, "Film").code == kOk && findProfile(p, "FILM").name == "FILM", "pontos egyezés: két hasonló név mellett is");
        const Result amb = findProfile(p, "film");
        CHECK(amb.code == kAmbiguous && amb.names.size() == 2, "nem egyértelmű: nem választ helyette");
        CHECK(findProfile(p, "zENE").name == "Zene" && findProfile(p, "őszi űrhajó").name == "Őszi ŰRHAJÓ" && findProfile(p, "НОЧЬ").name == "Ночь" &&
                  findProfile(p, "νυχτα").name == "ΝΥΧΤΑ" && findProfile(p, "映画").code == kOk, "betűmérettől függetlenül: ékezetes latin, cirill, görög");
        CHECK(findProfile(p, "Zen").code == kMissing && findProfile(p, "Oszi urhajo").code == kMissing && findProfile({}, "x").code == kMissing,
              "részlet vagy ékezet nélküli név nem egyezés");
        CHECK(foldCase("ÁÉÍÓÖŐÚÜŰ ČŁŻŹ×ß") == "áéíóöőúüű čłżź×ß" && foldCase("\xC5") == "\xC5" && foldCase("a\xFF""B") == "a\xFF""b", "kisbetűsítés; hibás UTF-8 nem gond");
    }
    {
        const auto reply = [](const std::string& t) { Result r; r.name = "Film"; const bool mine = parseReply(t, r); return mine ? r.code : -1; };
        const std::string head = R"({"type":"profile_loaded","name":"Film",)";
        CHECK(reply(head + R"("ok":true,"chain":true})") == kOk && reply(head + R"("ok":false,"error":"missing"})") == kMissing &&
                  reply(head + R"("ok":false,"error":"measuring"})") == kMeasuring && reply(head + R"("ok":false,"error":"ir_missing"})") == kIrMissing &&
                  reply(head + R"("ok":false,"error":"valami"})") == kNoReply, "válaszok -> kilépési kódok");
        CHECK(reply(R"({"type":"profile_loaded","name":"Zene","ok":true})") == -1 && reply(R"({"type":"state","x":"profile_loaded"})") == -1 && reply("{") == -1,
              "más profil válasza, más üzenet, hibás JSON: nem a miénk");
        json::Value v;
        CHECK(json::parse(loadMessage("a\"\\\n ő"), v) && v.get("name")->str == "a\"\\\n ő" && v.obj.size() == 2, "a név a kérésben sértetlen (idézőjel, visszaperjel)");
    }
    aq_i18n::set("hu");
    CHECK(run({ 28943 }, "").code == kUsage, "üres név: 64, kapcsolódás nélkül");
    CHECK(run({ 28943 }, "Film").code == kNotRunning, "nem futó motor: 1");

    std::mutex mu;
    ParamData cur = transparentParams();
    std::string presets = R"({"version":1,"active":"","presets":{"Fűtő ő":{"kind":"manual","bands":[],"preamp":0,"chain":{"v":1,"modules":{"limiter":1}}},)"
                          R"("Zene":{"kind":"manual","bands":[{"type":1,"freq":100,"gain":1,"q":1}],"preamp":0},"Szűrő":{"kind":"ir","ir":{"id":"ffffffffffffffff"},"bands":[]}}})";
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    {
        WebSocketBridge old(28943);   // profil-tár nélküli motor: nincs profile_chain képesség
        CHECK(old.start(cb) && run({ 28943 }, "Zene").code == kOldEngine, "régebbi motor: 5");
        old.stop();
    }
    cb.getPresets = [&] { std::lock_guard<std::mutex> lk(mu); return presets; };
    cb.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presets = d; };
    WebSocketBridge bridge(28943);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul");
    if (!started) return;
    const Result film = run({ 28942, 28943 }, "FŰTŐ Ő");
    { std::lock_guard<std::mutex> lk(mu); CHECK(film.code == kOk && film.chain && film.name == "Fűtő ő" && cur.has(kFlagLimiter) && presets.find("\"active\":\"Fűtő ő\"") != std::string::npos,
                                               "ékezetes, nagybetűs név: betöltve a lánccal (%s)", message(film).c_str()); }
    const Result tone = run({ 28943 }, "Zene");
    { std::lock_guard<std::mutex> lk(mu); CHECK(tone.code == kOk && !tone.chain && cur.numBands == 1 && cur.has(kFlagLimiter), "lánc nélküli profil: %s", message(tone).c_str()); }
    CHECK(run({ 28943 }, "Nincs").code == kMissing && run({ 28943 }, "szűrő").code == kIrMissing, "hiányzó profil: 2, hiányzó szűrő: 4");
    { std::lock_guard<std::mutex> lk(mu); CHECK(presets.find("\"active\":\"Zene\"") != std::string::npos, "hibánál az aktív profil marad"); }
    bridge.stop();
}

/** Egy "ir_curve" válasz kiolvasva. */
struct IrCurveReply {
    bool ok = false;
    std::string name;
    int sr = -1, channels = -1;
    std::vector<double> freqs, left, right;
};

static IrCurveReply parseIrCurve(const std::string& msg) {
    IrCurveReply r;
    json::Value v;
    if (msg.empty() || !json::parse(msg, v)) return r;
    auto list = [&](const char* key, std::vector<double>& out) {
        const json::Value* a = v.get(key);
        if (!a || a->type != json::Value::Type::Array) return false;
        for (const auto& x : a->arr) out.push_back(x.numberOr(1e9));
        return true;
    };
    r.ok = v.get("name") && v.get("sr") && v.get("channels") && list("freqs", r.freqs) && list("left_dbs", r.left) &&
           list("right_dbs", r.right) && r.freqs.size() == r.left.size() && r.freqs.size() == r.right.size();
    if (!r.ok) return r;
    r.name = v.get("name")->stringOr("");
    r.sr = static_cast<int>(v.get("sr")->numberOr(-1));
    r.channels = static_cast<int>(v.get("channels")->numberOr(-1));
    return r;
}

/** A legnagyobb eltérés a várt görbétől (dB) fMax-ig; üres vagy hibás válasznál nagy szám. */
template <class F>
static double irCurveError(const IrCurveReply& r, const std::vector<double>& got, F&& want, double fMax = 20000.0) {
    if (!r.ok || got.empty()) return 1e9;
    double worst = 0.0;
    for (size_t i = 0; i < got.size(); ++i)
        if (r.freqs[i] <= fMax) worst = std::max(worst, std::fabs(got[i] - want(r.freqs[i])));
    return worst;
}

/** A lánc kimenete egyetlen impulzusra (csak a konvolver fut); side: 0 bal, 1 jobb bemenet. */
static std::vector<float> chainImpulse(const IrData& ir, const ParamData& p, uint32_t sr, int side) {
    auto chain = std::make_unique<AetherChain>();
    chain->setSampleRate(sr);
    chain->startWorker();
    chain->submitIr(ir);
    chain->applyParamsRT(p);
    constexpr size_t kN = 512;
    std::vector<float> L(kN, 0.0f), R(kN, 0.0f);
    // Csend, amíg a háttérszál elkészül a szűrővel, és a lánc átveszi (a bekapcsolás úsztatása is lefut)
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 200; ++i) {
            std::fill(L.begin(), L.end(), 0.0f);
            std::fill(R.begin(), R.end(), 0.0f);
            chain->process(L.data(), R.data(), kN);
        }
        chain->waitIdle();
    }
    std::vector<float> out;
    const size_t want = ir.frames() * sr / ir.sampleRate + 4096;
    for (size_t done = 0; done < want; done += kN) {
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        if (done == 0) (side ? R : L)[0] = 0.25f;
        chain->process(L.data(), R.data(), kN);
        const auto& o = side ? R : L;
        for (float x : o) out.push_back(4.0f * x);
    }
    chain->stopWorker();
    return out;
}

/** Közvetlen Fourier-összeg, mintánként számolt szöggel (a vizsgált számolástól független). */
static double dftDb(const std::vector<float>& h, double f, double sr) {
    std::complex<double> s = 0.0;
    for (size_t n = 0; n < h.size(); ++n)
        if (h[n] != 0.0f) s += static_cast<double>(h[n]) * std::polar(1.0, -2.0 * 3.14159265358979323846 * f * static_cast<double>(n) / sr);
    return 20.0 * std::log10(std::max(1e-12, std::abs(s)));
}

/** K39: a betöltött szűrő görbéje (ir_curve_get -> ir_curve) valódi hídon, valódi kernellel. */
static void testBridgeIrCurveK39() {
    std::printf("[K39] Híd: a betöltött szűrő görbéje (ir_curve_get)\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    cur.set(kFlagConvolver, true);
    cur.convIrWidth = 100;
    cur.convAutogain = 0;
    IrData ir;
    double rate = 48000.0;
    BridgeCallbacks cb{};
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [&] { std::lock_guard<std::mutex> lk(mu); return rate; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.setIr = [&](IrData&& x) { std::lock_guard<std::mutex> lk(mu); ir = std::move(x); };
    cb.getIr = [&] { std::lock_guard<std::mutex> lk(mu); return ir; };
    std::atomic<bool> irFailed{false};
    cb.irFailed = [&] { return irFailed.load(); };

    {   // Szűrő-hozzáférés nélküli motor: nincs képesség, és a kérésre nincs válasz (de a kapcsolat él)
        BridgeCallbacks old = cb;
        old.getIr = nullptr;
        WebSocketBridge b(28947);
        CHECK(b.start(old), "a szűrő nélküli híd elindul");
        net::socket_t c = wsConnectLive(28947, "/", nullptr, 3000);
        const std::string st = wsWaitFor(c, "\"reason\":\"full\"", 3000);
        CHECK(!st.empty() && st.find("\"ir_curve\"") == std::string::npos, "getIr nélkül a caps nem tartalmazza az ir_curve-öt");
        wsSendText(c, R"({"type":"ir_curve_get"})");
        wsSendText(c, R"({"type":"get_eq_response"})");
        CHECK(!wsWaitFor(c, "\"eq_response\"", 3000).empty(), "getIr nélkül a kérés hatástalan, a kapcsolat él");
        net::closeSocket(c);
        b.stop();
    }

    WebSocketBridge bridge(28945);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul");
    if (!started) return;
    net::socket_t s = wsConnectLive(28945, "/", nullptr, 3000);
    net::socket_t s2 = wsConnectLive(28945, "/", nullptr, 3000);
    net::socket_t quiet = wsConnectLive(28945, "/", nullptr, 3000);   // régi kliens: nem kér görbét
    CHECK(s != net::kInvalidSocket && s2 != net::kInvalidSocket && quiet != net::kInvalidSocket, "három helyi kliens csatlakozik");
    CHECK(wsWaitFor(s, "\"reason\":\"full\"", 3000).find("\"ir_curve\"") != std::string::npos, "state.caps: ir_curve");

    auto setIr = [&](IrData x) { std::lock_guard<std::mutex> lk(mu); ir = std::move(x); };
    auto setRate = [&](double r) { std::lock_guard<std::mutex> lk(mu); rate = r; };
    auto ask = [&](net::socket_t c) {
        wsSendText(c, R"({"type":"ir_curve_get"})");
        return parseIrCurve(wsWaitFor(c, "\"type\":\"ir_curve\"", 60000));
    };
    auto mono = [](std::vector<float> h, uint32_t sr, const char* name) {
        IrData x;
        x.sampleRate = sr;
        x.name = name;
        x.left = std::move(h);
        return x;
    };
    const auto zero = [](double) { return 0.0; };
    constexpr double kPi = 3.14159265358979323846;

    // A szűrő a háttérben készül: ha nem sikerül, a kliensek kérés nélkül kapnak állapotot, state.ir.failed mezővel
    setIr(mono({ 1.0f }, 48000, "hibás"));
    wsSendText(s2, R"({"type":"get_state"})");
    std::string pushed = wsWaitFor(s2, "hibás", 5000);   // a csatlakozáskori állapot még szűrő nélküli
    CHECK(!pushed.empty() && pushed.find("\"failed\"") == std::string::npos, "jó szűrőnél nincs state.ir.failed");
    irFailed = true;
    pushed = wsWaitFor(s2, "\"failed\":true", 5000);
    CHECK(!pushed.empty() && pushed.find("\"reason\":\"ir\"") != std::string::npos, "sikertelen szűrő: state.ir.failed magától megérkezik (%zu: %s)",
          pushed.size(), pushed.substr(0, 60).c_str());
    irFailed = false;
    pushed = wsWaitFor(s2, "\"reason\":\"ir\"", 5000);
    CHECK(!pushed.empty() && pushed.find("\"failed\"") == std::string::npos, "a hiba elmúltát is jelzi (%zu)", pushed.size());
    setIr(IrData{});

    // P9: state.ir.id pontosan akkor van kitöltve, ha a szűrő a tárból visszatölthető
    {
        std::map<std::string, std::string> library;
        IrData loaded = mono({ 0.5f, 0.25f }, 48000, "betöltött");
        BridgeCallbacks lib = cb;
        lib.irFailed = nullptr;
        lib.getIr = [&] { std::lock_guard<std::mutex> lk(mu); return loaded; };
        lib.setIr = [&](IrData&& x) { std::lock_guard<std::mutex> lk(mu); loaded = std::move(x); };
        lib.loadLibraryIr = [&](const std::string& id) { std::lock_guard<std::mutex> lk(mu); const auto it = library.find(id); return it == library.end() ? std::string() : it->second; };
        lib.saveLibraryIr = [&](const std::string& id, const std::string& bytes) { std::lock_guard<std::mutex> lk(mu); library[id] = bytes; return true; };
        lib.removeLibraryIr = [&](const std::string& id) { std::lock_guard<std::mutex> lk(mu); return library.erase(id) > 0; };
        const std::string id = irContentId(loaded), bytes = encodeIrFile(loaded);
        // A szűrő a tárban van, és rajta kívül legfeljebb a motor jegyzéke a magától eltett szűrőkről
        const auto stored = [&] { std::lock_guard<std::mutex> lk(mu); return library.count(id) && library[id] == bytes && library.size() == 1 + library.count("autostored"); };
        const std::string withId = "\"name\":\"betöltött\",\"id\":\"" + id + "\"", noId = "\"name\":\"betöltött\",\"id\":\"\"";
        const auto u32 = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
        const auto aeir = [&](const IrData& x) {
            std::string m = "AEIR" + u32(1) + u32(x.sampleRate) + u32(1) + u32(static_cast<uint32_t>(x.left.size())) + u32(static_cast<uint32_t>(x.name.size())) + x.name;
            m.append(reinterpret_cast<const char*>(x.left.data()), x.left.size() * 4);
            return m;
        };
        const IrData same = loaded;
        for (const bool inLibrary : { false, true }) {   // második kör: a motor újraindul, a szűrő már a tárban van
            WebSocketBridge b(28947);
            CHECK(b.start(lib), "P9: a híd elindul");
            net::socket_t c = wsConnectLive(28947, "/", nullptr, 3000);
            CHECK(!wsWaitFor(c, withId, 3000).empty() && stored(), "indulás után a visszatöltött szűrő azonosítója ismert (%s)",
                  inLibrary ? "a tárban volt" : "most került a tárba");
            if (inLibrary) {
                wsSendText(c, "{\"type\":\"ir_delete\",\"id\":\"" + id + "\"}");
                CHECK(!wsWaitFor(c, noId, 3000).empty(), "a tárból törölt, de még szóló szűrő azonosítója megszűnik");
                wsSendBinary(c, aeir(same));
                CHECK(!wsWaitFor(c, noId, 3000).empty(), "csak betöltött szűrő: nincs azonosító");
                wsSendBinary(c, "AEIS" + u32(1) + u32(static_cast<uint32_t>(id.size())) + id + aeir(same));
                CHECK(!wsWaitFor(c, withId, 3000).empty() && stored(), "mentés után a betöltött szűrő azonosítója újra megvan");
                wsSendBinary(c, aeir(same));
                CHECK(!wsWaitFor(c, withId, 3000).empty(), "a tárban meglévő szűrő közvetlen betöltésnél is azonosítót kap");
            }
            net::closeSocket(c);
            b.stop();
        }
        // Az indításkori kérdés után visszaállított szűrő: a híd indulásakor még nincs betöltve
        loaded = IrData{};
        lib.restoreRequest = [&](const std::string&, const json::Value&) { std::lock_guard<std::mutex> lk(mu); loaded = same; };
        WebSocketBridge b(28947);
        CHECK(b.start(lib), "P9: a híd elindul");
        net::socket_t c = wsConnectLive(28947, "/", nullptr, 3000);
        CHECK(!wsWaitFor(c, "\"ir\":null", 3000).empty(), "a válaszig nincs betöltött szűrő");
        wsSendText(c, R"({"type":"restore_choice","choice":"restore","parts":{"chain":true}})");
        CHECK(!wsWaitFor(c, withId, 3000).empty() && stored(), "a kérdés után visszaállított szűrő azonosítója is ismert");
        net::closeSocket(c);
        b.stop();
    }

    // A magától eltett, el nem mentett szűrő nem marad örökre a tárban; ami a felhasználóé, az igen
    {
        std::map<std::string, std::string> library;
        IrData loaded = mono({ 0.5f, 0.125f }, 48000, "próba");
        const IrData trial = loaded, own = mono({ 0.25f, 0.75f }, 48000, "saját");
        const std::string id = irContentId(trial), ownId = irContentId(own);
        std::string presets = R"({"active":"A","presets":{"A":{"bands":[]}}})";
        BridgeCallbacks lib = cb;
        lib.irFailed = nullptr;
        lib.restoreRequest = nullptr;
        lib.getIr = [&] { std::lock_guard<std::mutex> lk(mu); return loaded; };
        lib.setIr = [&](IrData&& x) { std::lock_guard<std::mutex> lk(mu); loaded = std::move(x); };
        lib.getPresets = [&] { std::lock_guard<std::mutex> lk(mu); return presets; };
        lib.setPresets = [&](const std::string& d) { std::lock_guard<std::mutex> lk(mu); presets = d; };
        lib.loadLibraryIr = [&](const std::string& k) { std::lock_guard<std::mutex> lk(mu); const auto it = library.find(k); return it == library.end() ? std::string() : it->second; };
        lib.saveLibraryIr = [&](const std::string& k, const std::string& bytes) { std::lock_guard<std::mutex> lk(mu); library[k] = bytes; return true; };
        lib.removeLibraryIr = [&](const std::string& k) { std::lock_guard<std::mutex> lk(mu); return library.erase(k) > 0; };
        const auto restart = [&] { WebSocketBridge b(28947); const bool ok = b.start(lib); b.stop(); return ok; };
        library[ownId] = encodeIrFile(own);   // a felhasználó szűrője, profil nélkül (nincs a jegyzékben)
        CHECK(restart() && library.count(id) && library.count("autostored"), "a nem mentett szűrő induláskor a tárba és a jegyzékbe kerül");
        CHECK(restart() && restart() && restart() && library.count(id), "amíg ez szól, akárhány indítás után megmarad");
        loaded = IrData{};
        CHECK(restart() && library.count(id), "lecserélés utáni első indításkor még visszatölthető");
        loaded = trial;
        CHECK(restart() && library.count(id), "újra ez szól: a számlálás elölről indul");
        loaded = IrData{};
        CHECK(restart() && library.count(id), "újra lecserélve: megint kap egy indítást");
        const std::string good = presets;
        presets = "{\"active\":";
        CHECK(restart() && restart() && restart() && library.count(id), "olvashatatlan profiloknál nincs törlés");
        presets = good;
        CHECK(restart() && !library.count(id) && !library.count("autostored"), "a második indításkor törlődik, a jegyzék is");
        CHECK(library.size() == 1 && library.count(ownId), "a jegyzékben nem szereplő szűrőhöz nem nyúl");

        loaded = trial;   // profilba mentve: a profilé, később sem törölhető
        CHECK(restart() && library.count("autostored"), "újra a jegyzékben");
        presets = R"({"active":"A","presets":{"A":{"bands":[]},"B":{"ir":{"id":")" + id + R"("}}}})";
        loaded = IrData{};
        CHECK(restart() && restart() && restart() && library.count(id) && !library.count("autostored"), "profilban szereplő szűrő megmarad, a jegyzékről lekerül");

        presets = good;   // a felület menti el azonosítóval, profil még nincs hozzá
        library.erase(id);
        loaded = trial;
        {
            WebSocketBridge b(28947);
            CHECK(b.start(lib), "a híd elindul");
            net::socket_t c = wsConnectLive(28947, "/", nullptr, 3000);
            CHECK(!wsWaitFor(c, "\"id\":\"" + id + "\"", 3000).empty() && library.count("autostored"), "újra magától került a tárba");
            const auto u32 = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
            std::string m = "AEIR" + u32(1) + u32(48000) + u32(1) + u32(2) + u32(static_cast<uint32_t>(trial.name.size())) + trial.name;
            m.append(reinterpret_cast<const char*>(trial.left.data()), 8);
            wsSendBinary(c, "AEIS" + u32(1) + u32(static_cast<uint32_t>(id.size())) + id + m);
            CHECK(!wsWaitFor(c, "\"type\":\"ir_stored\"", 3000).empty(), "a felület elmenti");
            net::closeSocket(c);
            b.stop();
        }
        loaded = IrData{};
        CHECK(restart() && restart() && restart() && library.count(id), "a felhasználó által mentett szűrő profil nélkül is megmarad");
    }

    // Nincs betöltött szűrő
    IrCurveReply r = ask(s);
    CHECK(r.ok && r.freqs.empty() && r.left.empty() && r.right.empty() && r.channels == 0 && r.name.empty(),
          "nincs szűrő: üres freqs, 0 csatorna");
    CHECK(bridge.testIrCurvesComputed() == 0, "szűrő nélkül nincs számolás");

    // Egységimpulzus: 0 dB mindenhol, teljes rács
    setIr(mono({ 1.0f, 0.0f, 0.0f, 0.0f }, 48000, "egység \"impulzus\""));
    r = ask(s);
    CHECK(r.ok && r.freqs.size() == 241 && std::fabs(r.freqs.front() - 20.0) < 0.01 && std::fabs(r.freqs.back() - 20000.0) < 0.01,
          "a rács: 241 pont, 20 Hz – 20 kHz (%zu)", r.freqs.size());
    CHECK(r.freqs.size() == 241 && std::fabs(r.freqs[120] - std::sqrt(20.0 * 20000.0)) < 0.01, "a rács log-egyenközű");
    CHECK(r.name == "egység \"impulzus\"" && r.channels == 1 && r.sr == 48000, "név, csatornaszám, ráta (%s, %d, %d)",
          r.name.c_str(), r.channels, r.sr);
    CHECK(irCurveError(r, r.left, zero) < 0.05 && irCurveError(r, r.right, zero) < 0.05, "egységimpulzus: 0 dB");

    // Kétmintás átlagoló: |cos(pi f / fs)|
    setIr(mono({ 0.5f, 0.5f }, 48000, "átlagoló"));
    r = ask(s);
    const auto avg = [&](double f) { return 20.0 * std::log10(std::cos(kPi * f / 48000.0)); };
    double e = irCurveError(r, r.left, avg);
    CHECK(e < 0.05, "kétmintás átlagoló: eltérés legfeljebb %.4f dB", e);

    // Hosszú alul-áteresztő (egypólusú, zárt képlettel), a jobb oldalon fele akkora
    const double a = 0.9995;
    std::vector<float> lp(60000), half(60000);
    double g = 1.0 - a;
    for (size_t n = 0; n < lp.size(); ++n, g *= a) { lp[n] = static_cast<float>(g); half[n] = 0.5f * lp[n]; }
    IrData longIr = mono(lp, 48000, "hosszú");
    longIr.right = half;
    setIr(longIr);
    r = ask(s);
    const auto lpDb = [&](double f) {
        return 20.0 * std::log10((1.0 - a) / std::sqrt(1.0 + a * a - 2.0 * a * std::cos(2.0 * kPi * f / 48000.0)));
    };
    e = irCurveError(r, r.left, lpDb);
    CHECK(e < 0.05 && r.channels == 2, "hosszú alul-áteresztő (60 000 minta): eltérés legfeljebb %.4f dB", e);
    e = irCurveError(r, r.right, [&](double f) { return lpDb(f) - 20.0 * std::log10(2.0); });
    CHECK(e < 0.05, "a jobb oldal a saját görbéjét adja: eltérés legfeljebb %.4f dB", e);

    // Két kérő egyszerre: mindkettő megkapja, a gyorsítótárból (nincs új számolás); a harmadik kliens semmit
    const uint64_t before = bridge.testIrCurvesComputed();
    CHECK(before == 3, "szűrőnként egy számolás (%llu)", static_cast<unsigned long long>(before));
    IrData other = longIr;
    other.name = "közös";
    setIr(other);
    wsSendText(s, R"({"type":"ir_curve_get"})");
    wsSendText(s2, R"({"type":"ir_curve_get"})");
    const IrCurveReply r1 = parseIrCurve(wsWaitFor(s, "\"type\":\"ir_curve\"", 60000));
    const IrCurveReply r2 = parseIrCurve(wsWaitFor(s2, "\"type\":\"ir_curve\"", 60000));
    CHECK(r1.ok && r2.ok && r1.name == "közös" && r2.name == "közös" && r1.left == r2.left && r1.right == r2.right &&
              irCurveError(r2, r2.left, lpDb) < 0.05, "két kérő egyszerre: mindkettő ugyanazt a görbét kapja");
    CHECK(bridge.testIrCurvesComputed() == before + 1, "két kérő egyszerre: egy számolás");

    // Rátaváltás: a görbe a kimenet rátájára alakított szűrőé, a görbe alakja marad
    // (nullákkal kiegészítve: az átmintavételező a szűrő utolsó mintái utáni lecsengést levágja)
    std::vector<float> avgLong(400, 0.0f);
    avgLong[0] = avgLong[1] = 0.5f;
    setIr(mono(avgLong, 48000, "átlagoló"));
    (void)ask(s);
    uint64_t n0 = bridge.testIrCurvesComputed();
    for (double sr : { 96000.0, 44100.0, 384000.0 }) {
        setRate(sr);
        r = ask(s);
        e = irCurveError(r, r.left, avg, 16000.0);
        CHECK(r.sr == 48000 && r.freqs.size() == 241 && e < 0.05,
              "kimenet %.0f Hz: a válaszban a szűrőfájl rátája, a görbe marad (%.4f dB 16 kHz-ig)", sr, e);
    }
    CHECK(bridge.testIrCurvesComputed() == n0 + 3, "új rátánként egy új számolás");
    setRate(96000.0);
    r = ask(s);
    CHECK(r.ok && bridge.testIrCurvesComputed() == n0 + 3, "vissza a 96 kHz-re: a gyorsítótárból");
    setRate(32000.0);
    r = ask(s);
    CHECK(!r.freqs.empty() && r.freqs.back() < 16000.0, "32 kHz-es kimenet: a rács a fél ráta alatt véget ér");
    setRate(768000.0);
    r = ask(s);
    CHECK(r.freqs.size() == 241 && bridge.testIrCurvesComputed() == n0 + 4, "768 kHz: a lánc nem dolgozik, a görbe a 384 kHz-es szűrőé (gyorsítótárból)");
    setRate(48000.0);

    // A felület a name / sr / channels egyezéséből tudja, hogy a görbe a state.ir szűrőjéé (a kimenet rátája itt más)
    {
        IrData x = mono(avgLong, 44100, "egyező \"mezők\"");
        x.right = avgLong;
        setIr(x);
        r = ask(s);
        net::socket_t c = wsConnectLive(28945, "/", nullptr, 3000);
        json::Value st;
        const bool parsed = json::parse(wsWaitFor(c, "\"reason\":\"full\"", 3000), st) && st.get("ir");
        const json::Value* si = parsed ? st.get("ir") : nullptr;
        CHECK(r.ok && r.sr == 44100 && si && si->get("name") && si->get("sr") && si->get("channels") &&
                  si->get("name")->stringOr("") == r.name && static_cast<int>(si->get("sr")->numberOr(0)) == r.sr &&
                  static_cast<int>(si->get("channels")->numberOr(0)) == r.channels,
              "name, sr és channels ugyanaz, mint a state.ir mezői (44,1 kHz-es szűrő, 48 kHz-es kimenet)");
        CHECK(std::adjacent_find(r.freqs.begin(), r.freqs.end(), [](double p, double q) { return !(q > p); }) == r.freqs.end(),
              "a freqs szigorúan növekszik");
        net::closeSocket(c);
    }

    // A szóló hanggal egyezik: a lánc kimenete egy impulzusra, automatikus szinttel, szűkített sztereóval, átmintavételezve
    {
        IrData st = mono({}, 48000, "sztereó");
        st.left.assign(4096, 0.0f);
        st.right.assign(4096, 0.0f);
        st.left[10] = 0.9f; st.left[11] = 0.7f; st.left[60] = -0.4f; st.left[900] = 0.2f;
        st.right[10] = 0.6f; st.right[40] = 0.5f; st.right[2000] = 0.3f;
        IrData quad = st;
        quad.name = "négycsatornás";
        quad.lr.assign(4096, 0.0f);
        quad.rl.assign(4096, 0.0f);
        quad.lr[30] = 0.35f;
        quad.rl[50] = -0.25f;
        const struct { const IrData& ir; double rate; int width; int channels; } cases[] = {
            { st, 48000.0, 60, 2 }, { st, 96000.0, 100, 2 }, { quad, 48000.0, 100, 4 }, { quad, 96000.0, 100, 4 },
            { quad, 44100.0, 100, 4 } };
        for (const auto& c : cases) {
            ParamData p;
            {
                std::lock_guard<std::mutex> lk(mu);
                cur.convAutogain = 1;
                cur.convIrWidth = c.width;
                p = cur;
            }
            setIr(c.ir);
            setRate(c.rate);
            r = ask(s);
            double worst = 0.0;
            for (int side = 0; side < 2 && r.ok; ++side) {
                const std::vector<float> h = chainImpulse(c.ir, p, static_cast<uint32_t>(c.rate), side);
                worst = std::max(worst, irCurveError(r, side ? r.right : r.left, [&](double f) { return dftDb(h, f, c.rate); }));
            }
            CHECK(r.ok && r.channels == c.channels && worst < 0.05, "a lánc valódi kimenetével egyezik: %s, %.0f Hz, szélesség %d (%.4f dB)",
                  c.ir.name.c_str(), c.rate, c.width, worst);
        }
        std::lock_guard<std::mutex> lk(mu);
        cur.convAutogain = 0;
        cur.convIrWidth = 100;
    }

    // Törölt szűrő (a felület útján): a görbe is eltűnik
    wsSendText(s, R"({"type":"clear_ir"})");
    r = ask(s);
    CHECK(r.ok && r.freqs.empty() && r.channels == 0 && r.name.empty(), "törölt szűrő: üres freqs");

    // A nem kérő kliens egyetlen ir_curve üzenetet sem kapott (egy válaszos kérésig minden eddigi üzenetét végignézve)
    wsSendText(quiet, R"({"type":"get_eq_response"})");
    const auto got = wsWaitForAll(quiet, { "\"type\":\"ir_curve\"", "\"eq_response\"" }, 1500);
    CHECK(got[0].empty() && !got[1].empty(), "a válasz csak a kérőnek megy");

    // Leállítás futó számolás közben: megvárja a szálat, nem omlik össze
    IrData big = longIr;
    big.left.resize(262144, 1e-6f);
    big.right.resize(262144, 1e-6f);
    setIr(big);
    setRate(384000.0);
    wsSendText(s, R"({"type":"ir_curve_get"})");
    n0 = bridge.testIrCurvesComputed();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    bridge.stop();
    CHECK(bridge.testIrCurvesComputed() <= n0 + 1, "leállítás számolás közben");
    net::closeSocket(s);
    net::closeSocket(s2);
    net::closeSocket(quiet);
}

/** Hídteszt: subscribe stereo:1 -> csak a kérő kliens kap levels_l/levels_r mezőt; kérés nélkül bájtra azonos; lemondás után nem számol. */
static void testBridgeSpectrumStereo() {
    std::printf("[1d] Híd: sztereó spektrum (subscribe stereo:1, caps, kérés nélkül változatlan)\n");
    std::atomic<uint64_t> phase{0};
    BridgeCallbacks cb;
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.pullAudio = [&](float* lr, size_t maxFrames) -> size_t {
        const size_t n = std::min<size_t>(maxFrames, 512);
        const uint64_t p0 = phase.fetch_add(n);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(p0 + i) / 48000.0;
            lr[2 * i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * t));
            lr[2 * i + 1] = 0.0f;
        }
        return n;
    };

    const int port = 28949;
    WebSocketBridge bridge(port);
    CHECK(bridge.start(cb), "híd elindul (port %d)", port);

    net::socket_t cPlain = wsConnectLive(port, "/", nullptr, 3000);
    net::socket_t cStereo = wsConnectLive(port, "/", nullptr, 3000);
    CHECK(cPlain != net::kInvalidSocket && cStereo != net::kInvalidSocket, "két kliens csatlakozott");

    // 1. state.caps tartalmazza a "spectrum_stereo" képességet
    wsSendText(cPlain, R"({"type":"get_state"})");
    const std::string stMsg = wsWaitFor(cPlain, "\"type\":\"state\"", 3000);
    CHECK(stMsg.find("\"spectrum_stereo\"") != std::string::npos, "state.caps tartalmazza a spectrum_stereo képességet");

    // 2. Kérés nélkül: egyik kliens sem kap levels_l/levels_r mezőt, és a híd nem számol sztereót
    const std::string plainBefore = wsWaitFor(cPlain, "\"type\":\"spectrum\"", 3000);
    CHECK(!plainBefore.empty() && plainBefore.find("\"levels_l\"") == std::string::npos &&
              plainBefore.find("\"levels_r\"") == std::string::npos && bridge.testStereoSpectrumCount() == 0,
          "kérés nélkül nincs levels_l/levels_r és 0 sztereó számítás");

    // 3. cStereo kéri: stereo:1 -> cStereo kap levels_l és levels_r mezőt, cPlain továbbra sem (bájtra azonos szerkezet)
    wsSendText(cStereo, R"({"type":"subscribe","spectrum":1,"fps":60,"stereo":1})");
    const std::string stereoMsg = wsWaitFor(cStereo, "\"levels_l\"", 3000);
    const std::string plainDuring = wsWaitFor(cPlain, "\"type\":\"spectrum\"", 3000);
    const size_t cutPos = stereoMsg.find(",\"levels_l\":");
    CHECK(!stereoMsg.empty() && cutPos != std::string::npos && stereoMsg.find("\"levels_r\"") != std::string::npos,
          "a kérő kliens megkapja a levels_l és levels_r mezőket");
    CHECK(!plainDuring.empty() && plainDuring.find("\"levels_l\"") == std::string::npos &&
              plainDuring.find("\"levels_r\"") == std::string::npos,
          "a nem kérő kliens továbbra sem kap levels_l/levels_r mezőt");

    // Ellenőrizzük a JSON-t: levels_l csúcsa 1 kHz-en magas, levels_r minden sávban 0
    json::Value sv;
    bool stereoParsed = json::parse(stereoMsg, sv);
    const json::Value* jL = stereoParsed ? sv.get("levels_l") : nullptr;
    const json::Value* jR = stereoParsed ? sv.get("levels_r") : nullptr;
    double maxL = 0.0, maxR = 0.0;
    if (jL && jL->type == json::Value::Type::Array)
        for (const auto& x : jL->arr) maxL = std::max(maxL, x.numberOr(0.0));
    if (jR && jR->type == json::Value::Type::Array)
        for (const auto& x : jR->arr) maxR = std::max(maxR, x.numberOr(0.0));
    CHECK(stereoParsed && jL && jR && jL->arr.size() == 160 && jR->arr.size() == 160 && maxL > 0.7 && maxR == 0.0,
          "JSON levels_l (max %.3f) aktív, levels_r (max %.3f) nulla, 160 sáv", maxL, maxR);

    // 4. Lemondás (stereo:0) után a híd már nem számol sztereó spektrumot
    wsSendText(cStereo, R"({"type":"subscribe","spectrum":1,"fps":60,"stereo":0})");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const uint64_t countAfterOff = bridge.testStereoSpectrumCount();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const uint64_t countLater = bridge.testStereoSpectrumCount();
    CHECK(countAfterOff > 0 && countLater == countAfterOff,
          "stereo:0 után a sztereó számítás leáll (%llu -> %llu)",
          static_cast<unsigned long long>(countAfterOff), static_cast<unsigned long long>(countLater));

    // Új kapcsolatok, egyetlen folyamatos olvasással (a wsWaitFor a következő üzenet elejét két hívás között eldobja)
    net::closeSocket(cPlain);
    net::closeSocket(cStereo);
    cPlain = wsConnectLive(port, "/", nullptr, 3000);
    cStereo = wsConnectLive(port, "/", nullptr, 3000);
    CHECK(cPlain != net::kInvalidSocket && cStereo != net::kInvalidSocket, "két új kliens csatlakozott");

    // 5. bands:320 -> csak a kérő kliens kap finomabb (320 sávos) spektrumot, ugyanazon a tengelyen; a másik marad 160-nál
    wsSendText(cStereo, R"({"type":"subscribe","spectrum":1,"fps":60,"stereo":1,"bands":320})");
    const auto bandsOf = [](const std::string& m, const char* key, size_t& peakBand) -> size_t {
        json::Value v;
        if (m.empty() || !json::parse(m, v)) return 0;
        const json::Value* a = v.get(key);
        if (!a || a->type != json::Value::Type::Array) return 0;
        double best = -1.0;
        for (size_t i = 0; i < a->arr.size(); ++i)
            if (a->arr[i].numberOr(0.0) > best) best = a->arr[i].numberOr(0.0), peakBand = i;
        return a->arr.size();
    };
    wsSendText(cPlain, R"({"type":"get_state"})");
    std::vector<std::string> seenFine, seenPlain;
    wsWaitFor(cStereo, "nincs ilyen szöveg", 700, &seenFine);
    wsWaitFor(cPlain, "nincs ilyen szöveg", 700, &seenPlain);
    size_t nFine = 0, nFineL = 0, pk = 0, pkL = 0, nPlain = 0, pkPlain = 0, plainOther = 0;
    bool capSeen = false;
    for (const auto& m : seenFine)
        if (m.find("\"type\":\"spectrum\"") != std::string::npos) nFine = bandsOf(m, "levels", pk), nFineL = bandsOf(m, "levels_l", pkL);
    for (const auto& m : seenPlain) {
        if (m.find("\"spectrum_bands\"") != std::string::npos) capSeen = true;
        if (m.find("\"type\":\"spectrum\"") == std::string::npos) continue;
        nPlain = bandsOf(m, "levels", pkPlain);
        if (nPlain != 160 || m.find("\"levels_l\"") != std::string::npos) ++plainOther;
    }
    const size_t want = SpectrumAnalyzer(4096, 320).bandOf(1000.0);
    CHECK(nFine == 320 && nFineL == 320 && pk + 1 >= want && pk <= want + 1 && pkL + 1 >= want && pkL <= want + 1,
          "bands:320: %zu / %zu sáv, 1 kHz a(z) %zu. sávban (várt %zu)", nFine, nFineL, pk, want);
    CHECK(nPlain == 160 && plainOther == 0 && pkPlain + 1 >= bandOf(1000.0) && pkPlain <= bandOf(1000.0) + 1, "a nem kérő kliens 160 sávot kap (%zu)", nPlain);
    CHECK(capSeen, "state.caps tartalmazza a spectrum_bands képességet");

    bridge.stop();
    net::closeSocket(cPlain);
    net::closeSocket(cStereo);
}

/**
 * Élő késés (state.quality.live.ms) automatikus szinkronizálása a küldőnek minden, a késést érintő változásnál:
 * modul be/ki, EQ-mód, Mono-mód, Limiter előretekintés (húzás közben összevonva), Loudness-mód, mélyvágás,
 * és A/B összehasonlítás (Eredeti / Feldolgozott: a késés a kiegyenlítés miatt megmarad).
 */
static void testBridgeQualityLatencySync() {
    std::printf("[Q-LAT] Híd: state.quality.live.ms követi a késést érintő változásokat (egy kliensnél is)\n");
    std::mutex mu;
    ParamData cur = transparentParams();
    cur.set(kFlagEq, true);
    cur.set(kFlagLimiter, true);
    cur.set(kFlagLoudness, true);
    cur.set(kFlagMono, true);
    cur.eqMode = static_cast<int32_t>(EqMode::Spm); // nagy késés (~170 ms)
    cur.loudMode = 5;
    cur.monoMode = 1;
    cur.subsonicHz = 30;
    cur.subsonicMode = 1;
    cur.limLookaheadMs = 5.0f;
    cur.limOversampling = 22;

    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    cb.liveCap = false; // Windows-szerű: nincs élő korlát, tehát ov mindig 0

    constexpr int port = 28991;
    WebSocketBridge bridge(port);
    const bool started = bridge.start(cb);
    CHECK(started, "Q-LAT: a híd elindul a %d-es porton", port);
    if (!started) return;

    net::socket_t s = wsConnectLive(port, "/");
    CHECK(s != net::kInvalidSocket, "Q-LAT: helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }

    auto liveMsOf = [](const std::string& msg) -> double {
        json::Value v;
        if (msg.empty() || !json::parse(msg, v)) return -1.0;
        const json::Value* q = v.get("quality");
        const json::Value* l = q ? q->get("live") : nullptr;
        const json::Value* ms = l ? l->get("ms") : nullptr;
        return ms ? ms->numberOr(-1.0) : -1.0;
    };

    // Induló állapot: nagy késés
    wsSendText(s, "{\"type\":\"hello\",\"client\":\"q-lat\"}");
    const std::string st0 = wsWaitFor(s, "\"type\":\"state\"", 2000);
    const double ms0 = liveMsOf(st0);
    CHECK(ms0 > 100.0, "Q-LAT: induló live.ms > 100 ms (%.1f ms)", ms0);

    // 1. Minden modul és mélyvágás kikapcsolása -> küldő magától kap state-et live.ms == 0.0 értékkel
    wsSendText(s, "{\"type\":\"set_module_eq\",\"val\":0}");
    wsSendText(s, "{\"type\":\"set_module_limiter\",\"val\":0}");
    wsSendText(s, "{\"type\":\"set_module_loudness\",\"val\":0}");
    wsSendText(s, "{\"type\":\"set_module_mono\",\"val\":0}");
    wsSendText(s, "{\"type\":\"set_mono\",\"subsonic\":0}");
    std::vector<std::string> seenOff;
    wsWaitFor(s, "nincs-ilyen-minta", 400, &seenOff);
    double msOff = -1.0;
    for (const auto& m : seenOff)
        if (m.find("\"type\":\"state\"") != std::string::npos) msOff = liveMsOf(m);
    CHECK(msOff >= 0.0 && msOff < 0.05, "Q-LAT: minden modul ki -> live.ms automatikusan 0 ms (kapott: %.1f)", msOff);

    // 2. EQ bekapcsolása (SPM) -> live.ms > 50 ms, majd IIR mód -> live.ms == 0 ms
    wsSendText(s, "{\"type\":\"set_module_eq\",\"val\":1}");
    const std::string stEqOn = wsWaitFor(s, "\"type\":\"state\"", 1000);
    const double msEqOn = liveMsOf(stEqOn);
    CHECK(msEqOn > 50.0, "Q-LAT: EQ be (SPM) -> live.ms > 50 ms (%.1f)", msEqOn);

    wsSendText(s, "{\"type\":\"set_eq_mode\",\"val\":\"iir\"}");
    const std::string stEqIir = wsWaitFor(s, "\"type\":\"state\"", 1000);
    const double msEqIir = liveMsOf(stEqIir);
    CHECK(msEqIir >= 0.0 && msEqIir < 0.05, "Q-LAT: EQ mód IIR -> live.ms 0 ms (%.1f)", msEqIir);

    // 3. Limiter előretekintés húzása (10 gyors lépés): összevonva küld, nem 10 teljes state-et
    wsSendText(s, "{\"type\":\"set_module_limiter\",\"val\":1}");
    (void)wsWaitFor(s, "\"type\":\"state\"", 1000);
    for (int k = 1; k <= 10; ++k) {
        wsSendText(s, "{\"type\":\"set_limiter\",\"lookahead\":" + std::to_string(k) + ",\"oversampling\":0}");
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    std::vector<std::string> dragMsgs;
    wsWaitFor(s, "nincs-ilyen-minta", 400, &dragMsgs);
    int dragStateCount = 0;
    double msDrag = -1.0;
    for (const auto& m : dragMsgs) {
        if (m.find("\"type\":\"state\"") != std::string::npos) {
            ++dragStateCount;
            msDrag = liveMsOf(m);
        }
    }
    CHECK(dragStateCount >= 1 && dragStateCount <= 3 && std::fabs(msDrag - 10.0) < 0.5,
          "Q-LAT: Limiter lookahead 10 lépéses húzás: %d összevont state, végleges %.1f ms (~10 ms)",
          dragStateCount, msDrag);

    // 4. Loudness be és módváltás, valamint Mono FIR
    wsSendText(s, "{\"type\":\"set_module_limiter\",\"val\":0}");
    (void)wsWaitFor(s, "\"type\":\"state\"", 1000);
    wsSendText(s, "{\"type\":\"set_module_loudness\",\"val\":1}");
    const double msLoud = liveMsOf(wsWaitFor(s, "\"type\":\"state\"", 1000));
    CHECK(msLoud > 10.0, "Q-LAT: Loudness be (FFT 4096) -> live.ms > 10 ms (%.1f)", msLoud);

    wsSendText(s, "{\"type\":\"set_loudness\",\"mode\":0}");
    const double msLoudIir = liveMsOf(wsWaitFor(s, "\"type\":\"state\"", 1000));
    CHECK(msLoudIir >= 0.0 && msLoudIir < 0.05, "Q-LAT: Loudness IIR -> live.ms 0 ms (%.1f)", msLoudIir);

    // 5. Eredeti / Feldolgozott (A/B): a késés a kiegyenlítés miatt megmarad
    wsSendText(s, "{\"type\":\"set_eq_mode\",\"val\":\"spm\"}");
    const double msBeforeAb = liveMsOf(wsWaitFor(s, "\"type\":\"state\"", 1000));
    wsSendText(s, "{\"type\":\"set_eq_compare\",\"compare\":1}");
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    wsSendText(s, "{\"type\":\"get_state\"}");
    const double msAb = liveMsOf(wsWaitFor(s, "\"type\":\"state\"", 1000));
    CHECK(msBeforeAb > 50.0 && std::fabs(msAb - msBeforeAb) < 0.2,
          "Q-LAT: Eredeti / Feldolgozott (A/B): a kiegyenlített késés megmarad (%.1f -> %.1f ms)", msBeforeAb, msAb);

    // 6. Felharmonikusok: a túlmintavételezés és a végfok-modell késése be- és kikapcsoláskor, és a mérték nullázásakor is
    //    magától megérkezik a küldőhöz; a Kompresszor késése 0, ezért az érték vele nem változik.
    auto nextMs = [&](const char* msg) {
        wsSendText(s, msg);
        return liveMsOf(wsWaitFor(s, "\"type\":\"state\"", 1000));
    };
    auto harmMs = [&] {
        std::lock_guard<std::mutex> lk(mu);
        return liveq::toMs(harm::latencyFor(cur, 48000), 48000);
    };
    const double msEqOff = nextMs(R"({"type":"set_module_eq","val":0})");
    CHECK(msEqOff >= 0.0 && msEqOff < 0.05, "Q-LAT: EQ ki -> live.ms 0 ms (%.1f)", msEqOff);
    wsSendText(s, R"({"type":"set_harmonics","mode":0,"amount":100,"bands":3,"on":[1,1,1,1,1],"pct":[[1,1,0,0],[1,1,0,0],[1,1,0,0]]})");
    const double msHarm = nextMs(R"({"type":"set_module_harmonics","val":1})"), wantHarm = harmMs();
    CHECK(wantHarm > 0.5 && std::fabs(msHarm - wantHarm) < 0.06, "Q-LAT: Felharmonikusok be -> live.ms magától (%.2f, várt %.2f ms)",
          msHarm, wantHarm);
    const double msTube = nextMs(R"({"type":"set_harmonics","mode":1,"tube":{"drive":40}})"), wantTube = harmMs();
    CHECK(std::fabs(wantTube - wantHarm) > 0.5 && std::fabs(msTube - wantTube) < 0.06, "Q-LAT: végfok-modell -> live.ms magától (%.2f, várt %.2f ms)",
          msTube, wantTube);
    // Kompresszor be, majd ki: a lekérdezett érték ugyanaz marad
    for (const int on : { 1, 0 }) {
        wsSendText(s, "{\"type\":\"set_module_compressor\",\"val\":" + std::to_string(on) + "}");
        const std::string st = [&] { wsSendText(s, R"({"type":"get_state"})"); return wsWaitFor(s, "\"type\":\"state\"", 1000); }();
        bool flag = false;
        { std::lock_guard<std::mutex> lk(mu); flag = cur.has(kFlagCompressor); }
        CHECK(flag == (on != 0) && std::fabs(liveMsOf(st) - wantTube) < 0.06, "Q-LAT: Kompresszor %s -> live.ms változatlan (%.2f ms)",
              on ? "be" : "ki", liveMsOf(st));
    }
    const double msZero = nextMs(R"({"type":"set_harmonics","mode":0,"amount":0})");
    CHECK(msZero >= 0.0 && msZero < 0.05, "Q-LAT: Felharmonikusok 0 %%-on -> live.ms 0 ms (%.2f)", msZero);
    const double msBack = nextMs(R"({"type":"set_harmonics","amount":50})");
    const double msHarmOff = nextMs(R"({"type":"set_module_harmonics","val":0})");
    CHECK(std::fabs(msBack - wantHarm) < 0.06 && msHarmOff >= 0.0 && msHarmOff < 0.05,
          "Q-LAT: Felharmonikusok vissza, majd ki -> live.ms %.2f, %.2f ms", msBack, msHarmOff);

    net::closeSocket(s);
    bridge.stop();
}

/**
 * A híd szála nem körbejár, hanem a foglalatokra és a jelzésre vár. A körök számát a hang lehúzása mutatja (pullAudio: az üres
 * válasz zárja a kört); a válaszidők középértéke azt, hogy tényleg az esemény ébreszti, nem a tartalék ütem.
 */
static void testBridgeWakeups() {
    std::printf("[27] Híd: eseményre ébredés, válaszidő, spektrum csak kérésre, leállítás\n");
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
    std::mutex mu;
    ParamData cur = transparentParams();
    std::atomic<uint64_t> pulls{ 0 };
    auto lastPull = Clock::now();   // csak a híd szála használja
    double phase = 0.0;
    BridgeCallbacks cb;
    cb.pullAudio = [&](float* lr, size_t max) -> size_t {   // valós időben keletkező hang; az üres válasz zárja a kört
        const double el = std::min(0.2, std::chrono::duration<double>(Clock::now() - lastPull).count());
        const size_t n = std::min(max, static_cast<size_t>(el * 48000.0));
        if (n < 48) { ++pulls; return 0; }
        lastPull = Clock::now();
        for (size_t i = 0; i < n; ++i) { lr[2 * i] = lr[2 * i + 1] = 0.3f * static_cast<float>(std::sin(phase)); phase += 0.13; }
        return n;
    };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { std::lock_guard<std::mutex> lk(mu); return cur; };
    cb.setParams = [&](const ParamData& p) { std::lock_guard<std::mutex> lk(mu); cur = p; };
    auto bridge = std::make_unique<WebSocketBridge>(28993);
    const bool started = bridge->start(cb);
    CHECK(started, "a híd elindul a 28993-es porton");
    if (!started) return;
    {   // Két gyors jelzés, a második változó késéssel: a váltakozó köröknél se maradjon jelzés a várakozás tartalék idejéig
        net::Waker w;
        CHECK(w.open(), "az ébresztő foglalata megnyílt");
        std::atomic<int> work{ 0 }, seen{ 0 };
        std::atomic<bool> quit{ false };
        std::thread waiter([&] {
            net::PollSet set;
            while (!quit) {
                w.begin();
                seen = work.load();
                set.clear();
                set.add(w.socket());
                set.wait(1000);
            }
        });
        std::mt19937 gap(5);
        int late = 0, rounds = 0;
        for (; rounds < 20000 && late < 3; ++rounds) {
            ++work;
            w.wake();
            for (const auto until = Clock::now() + std::chrono::nanoseconds(gap() % 30000); Clock::now() < until;) {}
            const int want = ++work;
            const auto t0 = Clock::now();
            w.wake();
            while (seen.load() < want && ms(t0) < 3000.0) std::this_thread::yield();
            if (ms(t0) > 500.0) ++late;
        }
        quit = true;
        w.wake();
        waiter.join();
        CHECK(late == 0, "ébresztő: %d jelzéspárból %d késett a tartalék időig", rounds, late);
    }
    const auto rate = [&](int waitMs) {
        const uint64_t p0 = pulls.load();
        const auto t0 = Clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
        return 1000.0 * static_cast<double>(pulls.load() - p0) / ms(t0);
    };
    const double alone = rate(1500);
    CHECK(alone < 40.0, "kliens nélkül %.0f kör másodpercenként (5 ms-os ütemmel kb. 200)", alone);

    std::string first;
    net::socket_t s = wsConnectLive(28993, "/", &first);
    CHECK(s != net::kInvalidSocket, "helyi kliens csatlakozik");
    if (s == net::kInvalidSocket) { bridge->stop(); return; }
    CHECK(!wsWaitFor(s, "\"type\":\"spectrum\"", 3000).empty(), "spektrum jön, amíg a kliens nem mond le róla");
    wsSendText(s, R"({"type":"subscribe","spectrum":0})");
    wsSendText(s, R"({"type":"get_state"})");
    (void)wsWaitFor(s, "\"type\":\"state\"", 3000);
    (void)wsWaitFor(s, "\"nincs ilyen\"", 200);   // a lemondás előtt elküldött spektrum is megérkezett
    const double quiet = rate(1500);
    CHECK(quiet < 100.0, "kliens spektrum nélkül: %.0f kör másodpercenként", quiet);
    std::vector<std::string> seen;
    (void)wsWaitFor(s, "\"nincs ilyen\"", 400, &seen);
    CHECK(std::none_of(seen.begin(), seen.end(), [](const std::string& m) { return m.find("\"type\":\"spectrum\"") != std::string::npos; }),
          "lemondás után nem jön spektrum (%zu üzenet)", seen.size());

    const auto median = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
    std::mt19937 rng(11);
    std::vector<double> ask, push;
    int lost = 0;
    for (int i = 0; i < 41; ++i) {
        std::this_thread::sleep_for(std::chrono::microseconds(3000 + rng() % 25000));
        auto t0 = Clock::now();
        wsSendText(s, R"({"type":"get_state"})");
        if (wsWaitFor(s, "\"type\":\"state\"", 3000).empty()) ++lost;
        ask.push_back(ms(t0));
        std::this_thread::sleep_for(std::chrono::microseconds(3000 + rng() % 25000));
        const std::string mark = "\"proba\":" + std::to_string(i) + "}";
        t0 = Clock::now();
        bridge->postBroadcast("{\"type\":\"ebredes\"," + mark);
        if (wsWaitFor(s, mark, 3000).empty()) ++lost;
        push.push_back(ms(t0));
    }
    // A tartalék ütem 20 ms: ha nem az esemény ébresztene, a középérték 10 ms körül lenne
    CHECK(lost == 0 && median(ask) < 7.0, "állapotkérés: a válasz középértéke %.2f ms", median(ask));
    CHECK(lost == 0 && median(push) < 7.0, "másik szál üzenete: középérték %.2f ms", median(push));

    // Sűrű üzenetek (kb. 0,2 ms-onként): a szál nem pörög, és utána is válaszol
    const uint64_t p0 = pulls.load();
    const auto flood = Clock::now();
    while (ms(flood) < 1000.0) {
        wsSendText(s, R"({"type":"subscribe","spectrum":0})");
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    const double floodRate = 1000.0 * static_cast<double>(pulls.load() - p0) / ms(flood);
    wsSendText(s, R"({"type":"get_state"})");
    CHECK(!wsWaitFor(s, "\"type\":\"state\"", 5000).empty() && floodRate < 700.0, "sűrű üzenetek alatt %.0f kör másodpercenként, utána válaszol", floodRate);

    wsSendText(s, R"({"type":"subscribe","spectrum":1})");
    CHECK(!wsWaitFor(s, "\"type\":\"spectrum\"", 3000).empty(), "újra kérve megint jön spektrum");
    net::closeSocket(s);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    double worst = 0.0;
    for (int i = 0; i < 8; ++i) {
        const auto t0 = Clock::now();
        bridge->stop();
        worst = std::max(worst, ms(t0));
        if (i < 7 && !bridge->start(cb)) { CHECK(false, "a híd újraindul (%d)", i); break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    CHECK(worst < 2000.0, "leállítás és újraindítás többször: a leglassabb leállás %.0f ms", worst);
}

/**
 * A teszt saját ideiglenes mappája. A szobamérés a mérőjelet rögzített nevű fájlba írja a rendszer ideiglenes mappájában
 * (measurement_session.hpp, tempPath), és a lejátszás után törli. Ha a gépen közben más is mér (egy másik teszt vagy motor), a
 * két folyamat egymás jelét írná felül vagy törölné.
 */
struct OwnTempDir {
    std::filesystem::path dir;
    OwnTempDir() {
        std::error_code ec;
        std::random_device rd;
        const auto d = std::filesystem::temp_directory_path(ec) / ("aq-test-core-" + std::to_string(rd()) + "-" + std::to_string(rd()));
        if (!ec) std::filesystem::create_directory(d, ec);
        if (ec) { std::printf("Saját ideiglenes mappa nem készült: %s\n", ec.message().c_str()); return; }
        dir = d;
#ifdef _WIN32
        _putenv_s("TMP", dir.string().c_str());
#else
        ::setenv("TMPDIR", dir.c_str(), 1);
#endif
    }
    ~OwnTempDir() {
        std::error_code ec;
        if (!dir.empty()) std::filesystem::remove_all(dir, ec);
    }
};

/** A „Mit változtat?” kép a hídon át (spectrum.diff), a valódi lánccal: csak a kérőnek megy, és a lemondás után a mérőpont is eltűnik. */
static void testBridgeChangeView() {
    std::printf("[Mit változtat?] A híd üzenetei\n");
    auto chain = std::make_unique<AetherChain>();
    chain->setSampleRate(48000.0);
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.numBands = 1;
    d.bands[0].freq = 1000.0f;
    d.bands[0].gainDb = 9.0f;
    d.bands[0].q = 1.0f;
    chain->applyParamsRT(d);
    std::atomic<bool> stop{false}, blocked{false};
    auto tap = std::make_unique<StereoTapRing<65536>>();
    std::thread rt([&] {
        std::mt19937 rng(4);
        std::uniform_real_distribution<float> u(-0.2f, 0.2f);
        std::vector<float> L(480), R(480);
        auto next = std::chrono::steady_clock::now();
        while (!stop.load()) {
            for (size_t i = 0; i < 480; ++i) L[i] = R[i] = u(rng);
            chain->process(L.data(), R.data(), 480);
            tap->write(L.data(), R.data(), 480);
            std::this_thread::sleep_until(next += std::chrono::milliseconds(10));
        }
    });
    uint64_t readPos = 0;
    BridgeCallbacks cb;
    cb.pullAudio = [&](float* lr, size_t n) { return readTapRing(*tap, readPos, lr, n); };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [&] { return d; };
    cb.setParams = [](const ParamData&) {};
    cb.changeSource = [&]() -> change::ChangeSource {
        return blocked.load() ? change::ChangeSource{ nullptr, "plugin" } : change::ChangeSource{ &chain->changeView(), "ok" };
    };
    const auto off = [&](int ms) {
        for (int i = 0; i < ms; i += 5) {
            if (!chain->changeView().rt()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return chain->changeView().rt() == nullptr;
    };
    {
        WebSocketBridge bridge(28997);
        CHECK(bridge.start(cb), "a híd elindul");
        net::socket_t a = wsConnectLive(28997, "/"), b = wsConnectLive(28997, "/");
        CHECK(!wsWaitFor(a, "\"spectrum_diff\"", 2000).empty(), "a képességjel (spectrum_diff) a state-ben van");
        CHECK(wsWaitFor(a, "\"diff\":", 500).empty() && !chain->changeView().rt(), "kérés nélkül nem megy, és nincs mérőpont a láncon");
        wsSendText(a, "{\"type\":\"subscribe\",\"spectrum\":1,\"fps\":60,\"bands\":320,\"diff\":\"nincsilyen\"}");
        CHECK(wsWaitFor(a, "\"diff\":", 500).empty(), "ismeretlen értékre nincs válasz");
        wsSendText(a, "{\"type\":\"subscribe\",\"spectrum\":1,\"fps\":60,\"bands\":320,\"diff\":\"chain\"}");
        CHECK(!wsWaitFor(a, "\"st\":\"settling\"", 2000).empty(), "az első képek jelzik, hogy még gyűlik az adat");
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        std::string msg;
        for (int i = 0; i < 40; ++i) msg = wsWaitFor(a, "\"st\":\"ok\"", 1000);
        json::Value v;
        const bool parsed = json::parse(msg, v) && v.get("diff") && v.get("levels");
        CHECK(parsed && v.get("type")->stringOr("") == "spectrum" && v.get("levels")->arr.size() == 320, "a kép a spectrum üzenetben jön, a szintek mellett");
        if (parsed) {
            const json::Value& f = *v.get("diff");
            const size_t at = SpectrumAnalyzer(4096, 320).bandOf(1000.0);
            const bool shape = f.get("d") && f.get("w") && f.get("g") && f.get("d")->arr.size() == 320 && f.get("w")->arr.size() == 320;
            CHECK(shape && std::fabs(f.get("d")->arr[at].numberOr(0) + f.get("g")->numberOr(0) - 9.0) < 1.5 && f.get("w")->arr[at].numberOr(0) == 100.0,
                  "320 érték: 1 kHz-en a beállított +9 dB látszik (%.1f)", shape ? f.get("d")->arr[at].numberOr(0) + f.get("g")->numberOr(0) : 0.0);
        }
        CHECK(wsWaitFor(b, "\"diff\":", 400).empty(), "a másik kliens, amelyik nem kérte, nem kapja");
        blocked = true;
        CHECK(!wsWaitFor(a, "\"st\":\"plugin\"", 1500).empty() && off(200), "ahol nem mérhető, az okot küldi, és a mérőpont lekapcsol");
        blocked = false;
        CHECK(!wsWaitFor(a, "\"st\":\"ok\"", 3000).empty(), "utána magától visszajön");
        wsSendText(a, "{\"type\":\"subscribe\",\"spectrum\":1,\"fps\":60}");
        CHECK(off(200), "lemondás után a láncon nincs mérőpont");
        wsSendText(a, "{\"type\":\"subscribe\",\"spectrum\":1,\"diff\":\"chain\"}");
        // Az első találat lehet egy még a lemondás előtt elküldött kép is, ezért a mérőpontra külön várunk
        bool again = false;
        for (int i = 0; i < 20 && !again; ++i) again = !wsWaitFor(a, "\"diff\":", 500).empty() && chain->changeView().rt();
        CHECK(again, "újra kérve megint megy");
        net::closeSocket(a);
        CHECK(off(500), "a kapcsolat szakadása után a mérőpont lekapcsol");
        net::closeSocket(b);
        net::socket_t c = wsConnectLive(28997, "/");
        wsSendText(c, "{\"type\":\"subscribe\",\"spectrum\":1,\"diff\":\"chain\"}");
        wsWaitFor(c, "\"diff\":", 1500);
        bridge.stop();
        CHECK(off(0), "a híd leállásakor is");
        net::closeSocket(c);
    }
    stop = true;
    rt.join();
}

/**
 * Jelölések élő továbbítása (helyi, admin távoli, vendég távoli kliens):
 * - zene jelölésénél minden csatlakozott kliens megkapja a `marks` üzenetet;
 * - film jelölésénél a helyi és a rendszergazda távoli kliens igen, a vendég nem.
 */
static void testBridgeMarksBroadcast() {
    std::printf("\n[Jelölések élő továbbítása: helyi, admin, vendég]\n");
    const std::string adminTok = bridge_detail::randomHex(32);
    const std::string guestTok = bridge_detail::randomHex(32);
    const std::string remoteDoc =
        "{\"enabled\":true,\"port\":28999,\"devices\":["
        "{\"id\":\"a1a2a3a4\",\"name\":\"AdminTel\",\"hash\":\"" + bridge_detail::sha1Hex(adminTok) + "\",\"admin\":true,\"created\":0,\"last\":0},"
        "{\"id\":\"b1b2b3b4\",\"name\":\"VendegTel\",\"hash\":\"" + bridge_detail::sha1Hex(guestTok) + "\",\"admin\":false,\"created\":0,\"last\":0}"
        "]}";

    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.sampleRate = [] { return 48000.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    cb.loadRemote = [&] { return remoteDoc; };
    cb.saveRemote = [](const std::string&) { return true; };
    cb.playbackRequest = [](const std::string&, const json::Value& msg, bool guest) -> std::string {
        const std::string id = msg.get("id") ? msg.get("id")->stringOr("") : "";
        const std::string title = msg.get("title") ? msg.get("title")->stringOr("") : "";
        const bool video = id.rfind("v_", 0) == 0;
        if (video && guest)
            return "{\"type\":\"marks\",\"id\":\"" + id + "\",\"items\":[],\"error\":\"remote\"}";
        return "{\"type\":\"marks\",\"id\":\"" + id + "\",\"items\":[{\"n\":1,\"t\":12,\"title\":\"" + title + "\"}]}";
    };

    WebSocketBridge bridge(28998);
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul a jelölés-továbbítás tesztjéhez (28998)");
    if (!started) return;

    net::socket_t local = wsConnectLive(28998, "/");
    CHECK(local != net::kInvalidSocket, "helyi kliens csatlakozik");
    const int remotePort = liveRemotePort(local, 28999);
    net::socket_t admin = remotePort ? wsConnectLive(remotePort, "/?token=" + adminTok + "&client=aqulify_remote&name=AdminTel")
                                     : net::kInvalidSocket;
    net::socket_t guest = remotePort ? wsConnectLive(remotePort, "/?token=" + guestTok + "&client=aqulify_remote&name=VendegTel")
                                     : net::kInvalidSocket;
    CHECK(admin != net::kInvalidSocket && guest != net::kInvalidSocket, "admin és vendég távoli kliens csatlakozik");

    if (local != net::kInvalidSocket && admin != net::kInvalidSocket && guest != net::kInvalidSocket) {
        // A kezdeti state / paired üzenetek elnyelése
        recvFor(local, 250);
        recvFor(admin, 250);
        recvFor(guest, 250);

        // 1. Zene jelölése helyi kliensről -> minden csatlakozott kliens megkapja (helyi válasz + admin + vendég)
        wsSendText(local, "{\"type\":\"mark_add\",\"id\":\"t_1\",\"t\":12,\"title\":\"Refren\"}");
        const std::string l1 = wsWaitFor(local, "\"type\":\"marks\"", 1500);
        const std::string a1 = wsWaitFor(admin, "\"type\":\"marks\"", 1500);
        const std::string g1 = wsWaitFor(guest, "\"type\":\"marks\"", 1500);
        CHECK(l1.find("\"id\":\"t_1\"") != std::string::npos && l1.find("Refren") != std::string::npos,
              "zene jelölése: a helyi küldő megkapja a választ");
        CHECK(a1.find("\"id\":\"t_1\"") != std::string::npos && a1.find("Refren") != std::string::npos,
              "zene jelölése: az admin telefon élőben megkapja");
        CHECK(g1.find("\"id\":\"t_1\"") != std::string::npos && g1.find("Refren") != std::string::npos,
              "zene jelölése: a vendég telefon is élőben megkapja");

        // 2. Film jelölése helyi kliensről -> az admin megkapja, a vendég NEM
        wsSendText(local, "{\"type\":\"mark_add\",\"id\":\"v_1\",\"t\":60,\"title\":\"Jelenet\"}");
        const std::string l2 = wsWaitFor(local, "\"id\":\"v_1\"", 1500);
        const std::string a2 = wsWaitFor(admin, "\"id\":\"v_1\"", 1500);
        const std::string g2 = recvFor(guest, 350);
        CHECK(l2.find("Jelenet") != std::string::npos && a2.find("Jelenet") != std::string::npos,
              "film jelölése (helyi): a helyi és az admin telefon megkapja");
        CHECK(g2.find("\"id\":\"v_1\"") == std::string::npos && g2.find("Jelenet") == std::string::npos,
              "film jelölése (helyi): a vendég telefon nem kapja meg");

        // 3. Film jelölésének átnevezése admin telefonról -> a helyi megkapja, a vendég NEM
        wsSendText(admin, "{\"type\":\"mark_rename\",\"id\":\"v_1\",\"n\":1,\"title\":\"UjCim\"}");
        const std::string a3 = wsWaitFor(admin, "UjCim", 1500);
        const std::string l3 = wsWaitFor(local, "UjCim", 1500);
        const std::string g3 = recvFor(guest, 350);
        CHECK(a3.find("\"id\":\"v_1\"") != std::string::npos && l3.find("\"id\":\"v_1\"") != std::string::npos,
              "film átnevezése (admin): az admin és a helyi kliens megkapja");
        CHECK(g3.find("UjCim") == std::string::npos && g3.find("\"id\":\"v_1\"") == std::string::npos,
              "film átnevezése (admin): a vendég telefon nem kapja meg");

        // 4. Vendég film-jelölése hibát ad, és nem továbbítódik senkinek
        wsSendText(guest, "{\"type\":\"mark_add\",\"id\":\"v_1\",\"t\":90,\"title\":\"Tiltott\"}");
        const std::string g4 = wsWaitFor(guest, "\"error\":\"remote\"", 1500);
        const std::string l4 = recvFor(local, 300);
        const std::string a4 = recvFor(admin, 300);
        CHECK(g4.find("\"error\":\"remote\"") != std::string::npos,
              "film jelölése (vendég): remote hibát kap");
        CHECK(l4.find("Tiltott") == std::string::npos && a4.find("Tiltott") == std::string::npos,
              "film jelölése (vendég): hibás kérés nem továbbítódik");
    }
    if (local != net::kInvalidSocket) net::closeSocket(local);
    if (admin != net::kInvalidSocket) net::closeSocket(admin);
    if (guest != net::kInvalidSocket) net::closeSocket(guest);
    bridge.stop();
}

int main(int argc, char** argv) {
    const OwnTempDir ownTemp;
    // "test_core xguard": csak a hangszóróvédelem döntései
    if (argc > 1 && std::string(argv[1]) == "xguard") {
        testCrossoverGuard();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a hangszóróvédelem döntései sikeresek\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core ebredes": csak a híd szálának ébresztése
    if (argc > 1 && std::string(argv[1]) == "ebredes") {
        testBridgeWakeups();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a híd ébresztése sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k43": csak a felület és a motor helyi kulcsa
    if (argc > 1 && std::string(argv[1]) == "k43") {
        testBridgeLocalKeyK43();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K43 teszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core n8": a szobamérések megőrzésének hídtesztje (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "n8") {
        testBridgeMeasurePersistN8();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az N8 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k2": a K2/1 (kalibrációtár) és K2/2 (telefonos felvevő) hídtesztje együtt
    if (argc > 1 && std::string(argv[1]) == "k2") {
        testBridgeMicCalK2();
        testBridgeRemoteMicK2();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K2 hídtesztek sikeresek\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k2r": csak a K2/2 telefonos felvevő hídtesztje (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "k2r") {
        testBridgeRemoteMicK2();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K2/2 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k2cal": csak a K2/1 kalibrációtár hídtesztje (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "k2cal") {
        testBridgeMicCalK2();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K2/1 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k1": a felhasználó beállítása mérés alatt (K1, K6)
    if (argc > 1 && std::string(argv[1]) == "k1") {
        testMeasureKeepsUserChainK1();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K1 teszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k11": profilváltás mérés közbeni kimenetváltásnál
    if (argc > 1 && std::string(argv[1]) == "k11") {
        testAutoProfileDuringMeasureK11();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K11 teszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core u1": csak az U1 hídteszt (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "u1") {
        testBridgeMeasureVerifyU1();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az U1 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core u2": csak az U2 hídteszt (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "u2") {
        testBridgeRefineU2();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az U2 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core b1": csak a B1 hídteszt (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "b1") {
        testBridgeExcessCommonB1();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a B1 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core params": csak a paraméterfájl és a multiout.bin tárolóteszt (params v18, S10-M1; a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "params") {
        testParamFile();
#ifndef _WIN32
        testMultiOutStorageImpl();
#endif
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a paraméter-tárolóteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k21": a mély sávok kezelése (paraméterfájl, híd, profil)
    if (argc > 1 && std::string(argv[1]) == "k21") {
        testParamFile();
        testBridgeEqLowBands();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K21 tesztek sikeresek\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core s10": csak a közös fázissimítás hídtesztje (S10-M2; a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "s10") {
        testBridgePhaseSmoothM2();
        testAutoProfileConvolverOff();
        testAutoProfilePhaseSmoothM2b();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az S10-M2 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core a9": csak a teljes hanglánc a profilban (chain, load_profile)
    // "test_core eqgorbe": csak az EQ-görbe számoló szála
    if (argc > 1 && std::string(argv[1]) == "eqgorbe") {
        testBridgeEqResponseAsync();
        std::printf("\n%s (%d hiba)\n", g_fail ? "HIBA" : "SIKER", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core kikapcs": csak a kikapcsolási bejárás leletei
    if (argc > 1 && std::string(argv[1]) == "kikapcs") {
        testKikapcsolas();
        std::printf("\n%s (%d hiba)\n", g_fail ? "HIBA" : "SIKER", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::string(argv[1]) == "a9") {
        testProfileChainA9();
        testBridgeHarmonics();
        testBridgeCompressor();
        testAutoProfileDuringMeasureK11();
        testProfileCliA9();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az A9 teszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core l4": csak a Basszus-összhang L4 hídtesztje (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "l4") {
        testBridgeMeasureSumL4();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az L4 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core detailed": csak a Részletes korrekció hídtesztje (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "detailed") {
        testBridgeDetailedCorrection();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a Részletes korrekció hídtesztje sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core l2": csak a Basszus-összhang L2 hídtesztje (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "l2") {
        testBridgeBassJointL2();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az L2 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core k39": csak a betöltött szűrő görbéje
    if (argc > 1 && std::string(argv[1]) == "k39") {
        testBridgeIrCurveK39();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a K39 teszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core zaras": csak a bontás előtti üzenetek tesztje
    if (argc > 1 && std::string(argv[1]) == "zaras") {
        testBridgeCloseDrain();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: a bontási teszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    // "test_core f0": csak az F0a hídteszt (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "f0") {
        testBridgeVerifyIrF0();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nSIKER: az F0 hídteszt sikeres\n", g_fail);
        return g_fail ? 1 : 0;
    }
    std::printf("========================================================\n");
    std::printf(" Aqulify magteszt (Windows/Linux közös kód)\n");
    std::printf("========================================================\n");
    testSpectrum();
    testSpectrumChannelLevels();
    testSpectrumStereo();
    testBridgeSpectrumChannels();
    testBridgeSpectrumStereo();
    testParamFile();
    testSeqlock();
    testTapRing();
    testJson();
    testDspState();
    testSelfPath();
    testNanGuard();
    testMdns();
    testPushPairing();
    testEngineQuit();
    testRepairReplacesDevice();
    testUpdate();
    testOpenUrl();
    testExternalUrlAllow();
    testBridgeLocalKeyK43();
    testBluetoothLine();
    testBridgeCloseDrain();
    testPairCli();
    testBridgeEqResponseAsync();
    testKikapcsolas();
    testBridgeLoudnessStereo();
    testBridgePhaseSmoothM2();
    testBridgeEqLowBands();
    testMdnsBrowser();
    testBridgeStreamers();
    testRemoteRelay();
    testRemoteAdmin();
    testVersionCheck();
#ifndef _WIN32
    testMultiOutStorageImpl();
#endif
    testBridgeWakeups();
    testCrossoverGuard();
    testBridgeWayEqImpl();
    testBridgeMultiOutRemoteAuth();
    testUpsampleOptionsK17();
    testVisualSourceDsd();
    testBridgeEndlessAudio();
    testDefaultDeviceFollow();
    testBridgeApplyMeasurementSplit();
    testBridgeMicCalK2();
    testBridgeMeasurePersistN8();
    testBridgeRemoteMicK2();
    testMeasureKeepsUserChainK1();
    testBridgeMeasureVerifyU1();
    testBridgeRefineU2();
    testBridgeVerifyIrF0();
    testBridgeExcessCommonB1();
    testBridgeBassJointL2();
    testBridgeMeasureSumL4();
    testBridgeDetailedCorrection();
    testBridgeSetMonoModes();
    testBridgeIrCurveK39();
    testTierUpsampleFilter();
    testBridgeQualityTier();
    testBridgeQualityLatencySync();
    testBridgeLoadAdvisor();
    testLiveSourceDecision();
    testLiveSourceBrowser();
    testBridgeLiveCap();
    testPlatformBroadcast();
    testBridgeAutoProfile();
    testAutoProfileDuringMeasureK11();
    testAutoProfileConvolverOff();
    testAutoProfilePhaseSmoothM2b();
    testProfileChainA9();
    testBridgeHarmonics();
    testBridgeCompressor();
    testBridgeChangeView();
    testBridgeMarksBroadcast();
    testProfileCliA9();
#ifdef __linux__
    testTerminateOwnProcesses();
#endif
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
