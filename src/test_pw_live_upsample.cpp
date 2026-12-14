/**
 * Egységteszt: PipeWire saját motoros rendszerhang-felmintavételezés ráta-invariáns őrzője (#51, #52).
 *
 * Ellenőrzi:
 *  [1] Sebesség- és hangmagasság-invariáns: #52 (capture=96k, playback=96k, híd=48->96k -> 0,5x) és
 *      #51 (capture=48k, playback=48k, híd=48->96k -> 0,5x) azonnali felismerése és tiltása.
 *  [2] Valódi LiveUpsampleBridge frekvencia-szimuláció: az őrző nélkül 96 kHz bemenettel 500 Hz (0,5x) szól,
 *      egyező 48->96 kHz rátákkal pontos 1000 Hz (0 overrun).
 *  [3] Fizikai cél visszacsatolás-védelme: üres, aqulify_sink, auto_null, dummy elutasítva; valódi DAC elfogadva.
 *  [4] RateInvariantGuard állapotgép: #52 capture-eltérés, #51 hardveres 48 kHz-en ragadó DAC (sof-hda-dsp),
 *      ping-pong blokkolás, majd feloldás kimenetváltáskor (dac_a -> dac_b) és rateMode-váltáskor (system -> follow).
 *  [#118] A forrás szünetel: a kiürülő híd nem tartós akadás (nincs visszalépés), a folytatás előtöltéssel indul,
 *      a tartós akadás miatti tiltás a forrás munkamenetének végén feloldódik.
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio_options.hpp"
#include "live_upsample_bridge.hpp"
#include "pw_keepalive_policy.hpp"
#include "pw_live_upsample_policy.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::pw_live_ups;

static int g_fail = 0;
#define CHECK(cond, ...)                                                           \
    do {                                                                           \
        if (!(cond)) {                                                             \
            ++g_fail;                                                              \
            std::printf("  [HIBA] " __VA_ARGS__);                                  \
        } else {                                                                   \
            std::printf("  [OK]   " __VA_ARGS__);                                  \
        }                                                                          \
        std::printf("\n");                                                         \
    } while (0)

static constexpr double kPi = 3.14159265358979323846;

static double db(double v) { return 20.0 * std::log10(std::max(v, 1e-30)); }

/** Hann-ablakolt egypontos DFT amplitúdó sztereó bal csatornán. */
static double toneAmp(const std::vector<float>& stereo, size_t startFrame, size_t lenFrames,
                      double freqHz, double rateHz) {
    double cr = 0.0, ci = 0.0, wsum = 0.0;
    for (size_t i = 0; i < lenFrames; ++i) {
        const double w = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(lenFrames)));
        const double x = static_cast<double>(stereo[(startFrame + i) * 2]) * w;
        const double ph = 2.0 * kPi * freqHz * static_cast<double>(i) / rateHz;
        cr += x * std::cos(ph);
        ci -= x * std::sin(ph);
        wsum += w;
    }
    return 2.0 * std::hypot(cr, ci) / std::max(wsum, 1e-12);
}

int main() {
    std::printf("[1] Ráta-invariáns és sebességarány (#51, #52)\n");
    {
        CHECK(ratesMatchBridge(48000, 96000, 48000, 96000), "egyező ráták (48 -> 96 kHz): engedélyezett");
        CHECK(std::abs(effectiveSpeedRatio(48000, 96000, 48000, 96000) - 1.0) < 1e-9,
              "egyező rátáknál a sebességarány pontosan 1,0");

        // #52: a capture stream 96 kHz-re váltott a gráffal, miközben a híd 48->96 kHz
        CHECK(!ratesMatchBridge(96000, 96000, 48000, 96000),
              "#52: capture=96k, playback=96k, híd=48->96k -> elutasítva");
        CHECK(std::abs(effectiveSpeedRatio(96000, 96000, 48000, 96000) - 0.5) < 1e-9,
              "#52: az elmaradt védelem pontosan 0,5x sebességet (-1 oktáv) okozna");

        // #51: a playback stream 48 kHz-en maradt, miközben a híd 48->96 kHz
        CHECK(!ratesMatchBridge(48000, 48000, 48000, 96000),
              "#51: capture=48k, playback=48k, híd=48->96k -> elutasítva");
        CHECK(std::abs(effectiveSpeedRatio(48000, 48000, 48000, 96000) - 0.5) < 1e-9,
              "#51: 48 kHz-es playback + 48->96 híd pontosan 0,5x sebességet okozna");

        // Ismeretlen (0) vagy érvénytelen ráták
        CHECK(!ratesMatchBridge(0, 96000, 48000, 96000), "ismeretlen captureRate (0) -> elutasítva");
        CHECK(!ratesMatchBridge(48000, 0, 48000, 96000), "ismeretlen playbackRate (0) -> elutasítva");
        CHECK(!ratesMatchBridge(48000, 48000, 48000, 48000), "nem felmintavételező (48->48) -> elutasítva");
    }

    std::printf("[2] Valódi LiveUpsampleBridge frekvencia-ellenőrzés (48k vs hibás 96k betáplálás)\n");
    {
        audioopt::AudioOptions o;
        o.upsampleEngine = 0;
        o.upsamplePhase = 25.0;
        o.upsampleHeadroomDb = 0.0f;

        auto runSim = [&](uint32_t actualCaptureRate) {
            livebridge::LiveUpsampleBridge br;
            br.configure(48000, 96000, o, nullptr, /*enableDriftControl=*/false);
            const size_t playPerTick = 960; // 10 ms @ 96 kHz
            const size_t capPerTick = actualCaptureRate / 100;
            std::vector<float> inBlk(capPerTick * 2), outBlk(playPerTick * 2), tail;
            uint64_t idx = 0;
            for (int tick = 0; tick < 120; ++tick) {
                for (size_t i = 0; i < capPerTick; ++i) {
                    const float v = 0.5f * std::sin(2.0f * static_cast<float>(kPi) * 1000.0f *
                                                    static_cast<float>(idx++) / static_cast<float>(actualCaptureRate));
                    inBlk[2 * i] = v;
                    inBlk[2 * i + 1] = v;
                }
                br.pushInput(inBlk.data(), capPerTick);
                while (br.stepOnce()) {}
                br.pullOutput(outBlk.data(), playPerTick);
                if (tick >= 80) tail.insert(tail.end(), outBlk.begin(), outBlk.end());
            }
            const double a1k = toneAmp(tail, 0, 16384, 1000.0, 96000.0);
            const double a500 = toneAmp(tail, 0, 16384, 500.0, 96000.0);
            return std::pair<double, double>{ db(a1k / 0.5), db(a500 / 0.5) };
        };

        const auto [good1k, good500] = runSim(48000);
        CHECK(std::abs(good1k) <= 0.05 && good500 <= -80.0,
              "egyező 48 kHz capture -> 96 kHz playback: 1 kHz=%.2f dB, 500 Hz=%.1f dB", good1k, good500);

        const auto [bad1k, bad500] = runSim(96000);
        CHECK(std::abs(bad500) <= 0.05 && bad1k <= -80.0,
              "őrző nélküli #52 (96 kHz capture -> 48->96 híd): 1 kHz eltűnik (%.1f dB), 500 Hz=%.2f dB (-1 oktáv)",
              bad1k, bad500);
    }

    std::printf("[3] Fizikai cél visszacsatolás-védelme\n");
    {
        CHECK(!hasValidPhysicalTarget(""), "üres cél elutasítva");
        CHECK(!hasValidPhysicalTarget("aqulify_sink"), "saját aqulify_sink elutasítva");
        CHECK(!hasValidPhysicalTarget("aqulify_sink_output"), "saját aqulify_sink_output elutasítva");
        CHECK(!hasValidPhysicalTarget("auto_null"), "auto_null dummy nyelő elutasítva");
        CHECK(!hasValidPhysicalTarget("alsa_output.dummy"), "dummy nyelő elutasítva");
        CHECK(hasValidPhysicalTarget("alsa_output.pci-0000_00_1f.3-platform-skl_hda_dsp_generic.HiFi__Speaker__sink"),
              "Intel sof-hda-dsp hangszóró elfogadva");
        CHECK(hasValidPhysicalTarget("alsa_output.usb-Generic_USB_Audio-00.analog-stereo"),
              "USB DAC elfogadva");
        CHECK(hasValidPhysicalTarget("dac_a"), "teszt fizikai nyelő (dac_a) elfogadva");

        CHECK(!canUseDecoupledPlayback(true, 96000, ""), "üres céllal nem engedélyezett a szétválasztott mód");
        CHECK(!canUseDecoupledPlayback(true, 96000, "aqulify_sink"), "saját aqulify_sink céllal tilos a szétválasztott mód");
        CHECK(!canUseDecoupledPlayback(true, 96000, "auto_null"), "auto_null céllal tilos a szétválasztott mód");
        CHECK(!canUseDecoupledPlayback(false, 96000, "dac_a"), "kikapcsolva nem szétválasztott");
        CHECK(!canUseDecoupledPlayback(true, 0, "dac_a"), "0 célrátával nem szétválasztott");
        CHECK(canUseDecoupledPlayback(true, 96000, "dac_a"), "valid fizikai céllal (dac_a) engedélyezett");

        CHECK(needsPlaybackRebuildForTarget(true, "dac_a", "dac_b"),
              "kimenetváltás szétválasztott módban (dac_a -> dac_b) playback újraépítést kér");
        CHECK(!needsPlaybackRebuildForTarget(true, "dac_a", "dac_a"),
              "azonos cél (dac_a -> dac_a) nem építi újra a playback streamet");
        CHECK(!needsPlaybackRebuildForTarget(false, "dac_a", "dac_b"),
              "közvetlen módban nem a szétválasztott újraépítés fut");
    }

    std::printf("[4] RateInvariantGuard állapotgép (#52, #51, ping-pong védelem, kimenet- és módváltás)\n");
    {
        RateInvariantGuard g;
        g.resetSession(/*nowMs=*/1000, 48000, 96000);

        // #52 eset: a playback elindul 96 kHz-en, de a capture is 96 kHz-re vált
        CHECK(g.evaluate(1100, 96000, 96000, 96000, true) == GuardVerdict::WaitSettle,
              "#52: 1. eltérésnél megerősítésre vár (0 ms)");
        CHECK(g.evaluate(1300, 96000, 96000, 96000, true) == GuardVerdict::WaitSettle,
              "#52: 200 ms-nál még a megerősítési ablakon belül");
        const GuardVerdict v52 = g.evaluate(1500, 96000, 96000, 96000, true);
        CHECK(v52 == GuardVerdict::FallbackCaptureMismatch && std::string(verdictReasonCode(v52)) == "rate_mismatch",
              "#52: 400 ms után azonnali FallbackCaptureMismatch -> rate_mismatch");

        // Playback-formátum eltérés (48 kHz maradt 96 kHz helyett) -> szintén rate_mismatch
        RateInvariantGuard gPlay;
        gPlay.resetSession(/*nowMs=*/2000, 48000, 96000);
        gPlay.evaluate(2100, 48000, 48000, 48000, true);
        const GuardVerdict vPlay = gPlay.evaluate(2500, 48000, 48000, 48000, true);
        CHECK(vPlay == GuardVerdict::FallbackPlaybackMismatch && std::string(verdictReasonCode(vPlay)) == "rate_mismatch",
              "playback formátum-eltérés (48k != 96k): FallbackPlaybackMismatch -> rate_mismatch");

        // Ping-pong blokkolás az adott (speaker, 48k->96k, follow) kulcsra
        const FallbackKey kSpeakerFollow{ "alsa_output.sof.Speaker", 48000, 96000, 1 };
        g.blockKey(kSpeakerFollow, verdictReasonCode(v52), v52);
        CHECK(g.isBlocked(kSpeakerFollow) && g.lastReason() == "rate_mismatch",
              "ping-pong védelem: ugyanaz a (kimenet, 48->96, follow) kulcs blokkolva marad (rate_mismatch)");

        // Kimenetváltás USB DAC-ra (dac_a -> dac_b): a tiltás azonnal feloldódik!
        g.onTargetChanged("alsa_output.usb.DAC");
        CHECK(!g.isBlocked(kSpeakerFollow) && g.lastReason().empty(),
              "kimenetváltáskor (hangszóró -> USB DAC) a tiltás feloldódik");

        // #51 eset: capture=48k, playback=96k (PipeWire SPA adapter), DE a hardveres driverClockRate 48k marad!
        g.resetSession(/*nowMs=*/5000, 48000, 96000);
        CHECK(g.evaluate(5800, 48000, 96000, 48000, true) == GuardVerdict::WaitSettle,
              "#51 (sof-hda-dsp 48 kHz): türelmi ablakon belül (800 ms) még vár");
        const GuardVerdict v51 = g.evaluate(6600, 48000, 96000, 48000, true);
        CHECK(v51 == GuardVerdict::FallbackDacRateMismatch && std::string(verdictReasonCode(v51)) == "dac_unsupported",
              "#51 (sof-hda-dsp 48 kHz): 1600 ms után FallbackDacRateMismatch -> dac_unsupported (nincs dupla 48->96->48)");

        // rateMode váltás (system=0 -> follow=1): a tiltás feloldódik!
        const FallbackKey kSystem{ "dac_a", 48000, 96000, 0 };
        g.blockKey(kSystem, "dac_unsupported", v51);
        CHECK(g.isBlocked(kSystem), "system módban blokkolt kulcs");
        g.onRateModeChanged(1);
        CHECK(!g.isBlocked(kSystem), "rateMode váltáskor (system -> follow) a tiltás feloldódik");

        // Tökéletes szétválasztott állapot: capture=48k, playback=96k, driverClock=96k
        g.resetSession(/*nowMs=*/10000, 48000, 96000);
        CHECK(g.evaluate(10500, 48000, 96000, 96000, true) == GuardVerdict::Ok,
              "egyező rátáknál (capture=48k, playback=96k, clock=96k) végig Ok");
        CHECK(g.evaluate(25000, 48000, 96000, 96000, true) == GuardVerdict::Ok,
              "hosszú futás után is Ok marad");
    }

    std::printf("[5] Dummy-Driver hiánya (egyedi/minimál PipeWire-konfiguráció)\n");
    {
        CHECK(!canUseDecoupledPlayback(true, 96000, "dac_a", "aqulify_sink", /*hasDummyDriver=*/false),
              "Dummy-Driver nélkül tilos a szétválasztott mód (hasDummyDriver=false)");
        CHECK(canUseDecoupledPlayback(true, 96000, "dac_a", "aqulify_sink", /*hasDummyDriver=*/true),
              "Dummy-Driver meglétével és valid fizikai céllal engedélyezett");

        // Menet közben eltűnik a Dummy-Driver -> azonnali visszalépés közvetlen módba (rate_mismatch)
        RateInvariantGuard gDummy;
        gDummy.resetSession(/*nowMs=*/1000, 48000, 96000);
        CHECK(gDummy.evaluate(1200, 48000, 96000, 96000, true, /*hasDummyDriver=*/true) == GuardVerdict::Ok,
              "Dummy-Driverrel aktív marad");
        const GuardVerdict vNoDummy = gDummy.evaluate(1250, 48000, 96000, 96000, true, /*hasDummyDriver=*/false);
        CHECK(vNoDummy == GuardVerdict::FallbackMissingDummyDriver,
              "Dummy-Driver eltűnésekor azonnali FallbackMissingDummyDriver (türelmi ablak nélkül)");
        CHECK(std::string(verdictReasonCode(vNoDummy)) == "rate_mismatch",
              "Dummy-Driver hiányának okkódja a meglévő rate_mismatch");
        CHECK(std::string(verdictDetailHu(vNoDummy)) == "nincs Dummy-Driver a PipeWire-ben",
              "Dummy-Driver hiányának naplóoka pontosan 'nincs Dummy-Driver a PipeWire-ben'");
    }

    std::printf("[6] KeepAlivePolicy (#46, #53: csendes szünet, regiszter-újraszámolás, felső határ)\n");
    {
        using namespace ee_analyzer::pw_keepalive;

        // 1. Regiszter Stream/Output/Audio újraszámolása (nincs növelő/csökkentő számláló)
        std::unordered_map<uint32_t, RegistryStreamNode> reg;
        reg[10] = { 10, "aqulify_sink_output", "Aqulify" };
        reg[11] = { 11, "aqulify_sink_keepalive", "Aqulify" };
        reg[12] = { 12, "player_out", "Aqulify" };
        CHECK(!hasExternalAudioOutputStream(reg), "csak saját Aqulify streamek -> nincs külső forrás");
        reg[20] = { 20, "Brave", "Brave" };
        CHECK(hasExternalAudioOutputStream(reg), "külső Stream/Output/Audio (Brave) jelenléte felismerve");
        reg.erase(20);
        CHECK(!hasExternalAudioOutputStream(reg), "eltávolítás után azonnal nincs külső forrás (nem ragadhat be)");

        // 2. Felhasználói kapcsolás naplózása vs belső szünetek (0 naplózaj)
        KeepAlivePolicy kp;
        KeepAliveInputs in{};
        in.nowMs = 1000;
        in.userWanted = false;
        auto d = kp.evaluate(in);
        CHECK(!d.shouldRun && !d.logUserChange, "alapból kikapcsolva: nem fut és nem naplóz");

        in.nowMs = 1100;
        in.userWanted = true;
        in.rateFollow = true;
        d = kp.evaluate(in);
        CHECK(d.shouldRun && d.logUserChange && d.userEnabled,
              "felhasználói bekapcsolás: keepAlive indul és 1x naplóz (be)");

        // Beépített lejátszó nyit -> csendes szünet (0 naplósor)
        in.nowMs = 2000;
        in.playerSuppressed = true;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun && !d.logUserChange, "beépített lejátszó alatt csendesen szünetel (nincs ki napló)");

        // Beépített lejátszó bezár -> csendes visszakapcsolás (0 naplósor)
        in.nowMs = 5000;
        in.playerSuppressed = false;
        d = kp.evaluate(in);
        CHECK(d.shouldRun && !d.logUserChange, "beépített lejátszó után csendesen visszakapcsol (nincs be napló)");

        // Saját motoros felmintavételezés (liveUpsActive) alatt végig szünetel
        in.nowMs = 6000;
        in.liveUpsampleActive = true;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun && !d.logUserChange, "aktív saját motoros felmintavételezés alatt szünetel");
        in.nowMs = 12000;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun && !d.logUserChange, "hosszú (6 s) saját motoros felmintavételezés alatt sem indul vissza");
        in.nowMs = 13000;
        in.liveUpsampleActive = false;
        d = kp.evaluate(in);
        CHECK(d.shouldRun && !d.logUserChange, "saját motor leállása után csendesen visszakapcsol");

        // 3. Aktív külső forrás (follow): amíg szól, nem indul vissza 1,5 s után sem; leállása után visszakapcsol
        in.nowMs = 20000;
        in.hasExternalStream = true;
        in.externalAudioActive = false; // épp most nyílt, még indul
        d = kp.evaluate(in);
        CHECK(!d.shouldRun && !d.logUserChange, "új külső forrásnál azonnal szünetel");
        in.nowMs = 20500;
        in.externalAudioActive = true;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun, "aktív külső hangfolyamnál szünetel (0,5 s)");
        in.nowMs = 25000;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun, "aktív külső hangfolyamnál 5 s után sem indul vissza (nincs 48<->96 oszcilláció)");
        // Külső forrás leáll
        in.nowMs = 26000;
        in.hasExternalStream = false;
        in.externalAudioActive = false;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun, "külső forrás vége után rövid lecsengési ablak (számváltás ellen)");
        in.nowMs = 26000 + kExternalPauseGraceMs;
        d = kp.evaluate(in);
        CHECK(d.shouldRun && !d.logUserChange, "külső forrás leállása után a keepAlive csendesen visszakapcsol");

        // 4. Biztonsági felső határ: bent maradó külső stream (pl. PAUSED tab), de nincs aktív hang
        in.nowMs = 30000;
        in.hasExternalStream = true;
        in.externalAudioActive = false;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun, "új külső stream hang nélkül: kezdeti ablakban szünetel");
        in.nowMs = 30000 + kExternalPauseGraceMs + kIdleSuppressCapMs - 100;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun, "biztonsági felső határ előtt még szünetel");
        in.nowMs = 30000 + kExternalPauseGraceMs + kIdleSuppressCapMs + 100;
        d = kp.evaluate(in);
        CHECK(d.shouldRun && !d.logUserChange,
              "biztonsági felső határ: hang nélkül maradó szünet legkésőbb néhány mp múlva visszakapcsol");

        // 5. Felhasználói kikapcsolás -> pontosan 1x naplóz (ki)
        in.nowMs = 40000;
        in.userWanted = false;
        d = kp.evaluate(in);
        CHECK(!d.shouldRun && d.logUserChange && !d.userEnabled,
              "felhasználói kikapcsolás: leáll és 1x naplóz (ki)");
    }

    std::printf("[7] Capture órajel-eltérés, tartós híd-alulcsordulás, node.latency és közvetlen mód védelem\n");
    {
        // node.latency nevezője szétválasztott módban külön-külön a capture és a playback mintavételét kapja
        CHECK(computeStreamLatencyRate(true, true, 44100, 96000, 44100, 96000, 96000) == 44100,
              "szétválasztott capture node.latency nevezője 44100 Hz (nem 96000)");
        CHECK(computeStreamLatencyRate(true, false, 44100, 96000, 44100, 96000, 44100) == 96000,
              "szétválasztott playback node.latency nevezője 96000 Hz (nem 44100)");
        CHECK(computeStreamLatencyRate(false, true, 96000, 96000, 0, 0, 48000) == 96000,
              "közvetlen módban a tényleges stream-mintavétel (96000 Hz) a nevező");
        CHECK(computeStreamLatencyRate(false, true, 44100, 96000, 0, 0, 96000) == 96000,
              "szétválasztott módból visszatérve a közvetlen capture a playback (96000 Hz) nevezőt veszi át");

        // Közvetlen módban capture != playback -> másolás tiltása
        CHECK(directModeRatesMismatch(false, 48000, 96000),
              "közvetlen mód: capture=48k != playback=96k -> eltérés észlelve");
        CHECK(!directModeRatesMismatch(false, 96000, 96000),
              "közvetlen mód: egyező 96k/96k -> nincs eltérés");
        CHECK(!directModeRatesMismatch(true, 44100, 96000),
              "szétválasztott módban a 44,1/96 eltérés szándékos -> nem közvetlen-mód hiba");

        // Capture driver-órajel eltérés (Dummy-Driver 48k miközben a híd 44,1 -> 96k)
        RateInvariantGuard gCap;
        gCap.resetSession(/*nowMs=*/1000, 44100, 96000);
        CHECK(gCap.evaluate(1200, 44100, 96000, 96000, true, true, 48000) == GuardVerdict::WaitSettle,
              "capture driver-órajel eltérés: előbb megerősítési ablak");
        CHECK(gCap.evaluate(1600, 44100, 96000, 96000, true, true, 48000) == GuardVerdict::FallbackCaptureMismatch,
              "capture driver-órajel tartós eltérés (48k != 44,1k) -> FallbackCaptureMismatch");
    }

    std::printf("[8] Végső védőháló: csak súlyos (>= 50 %% hiány), 5 s-ig tartó akadozás lép vissza, bemenet mellett\n");
    {
        // Az őrzőt 200 ms-onként hívjuk, mint a csomópont (kGuardCheckIntervalMs); a híd számlálóit a megadott
        // hiányarány szerint léptetjük. 44,1 -> 96 kHz: a kimeneti hiány 96 kHz-es, az eldobott bemenet 44,1 kHz-es keret.
        struct Feed {
            RateInvariantGuard g;
            ee_analyzer::load::BridgeCountersSnapshot c;
            int64_t now = 1000;
            Feed() { g.resetSession(now, 44100, 96000); }
            /** ms ideig fut; lagRatio: a hiányzó kimenet aránya, dropRatio: az eldobott bemenet aránya. */
            GuardVerdict run(int ms, double lagRatio, double dropRatio = 0.0, bool input = true, bool idle = false,
                             bool streaming = true) {
                GuardVerdict worst = GuardVerdict::Ok;
                for (int t = 0; t < ms; t += kGuardCheckIntervalMs) {
                    now += kGuardCheckIntervalMs;
                    if (input) c.inFrames += 44100u * kGuardCheckIntervalMs / 1000;
                    c.lagUnderrunFrames += static_cast<uint64_t>(lagRatio * 96000.0 * kGuardCheckIntervalMs / 1000.0);
                    c.inputOverrunFrames += static_cast<uint64_t>(dropRatio * 44100.0 * kGuardCheckIntervalMs / 1000.0);
                    const GuardVerdict v = g.evaluate(now, 44100, 96000, 96000, streaming, true, 44100, c, idle);
                    if (v != GuardVerdict::Ok && worst == GuardVerdict::Ok) worst = v;
                }
                return worst;
            }
        };
        {
            Feed f;
            CHECK(f.run(20000, 0.0) == GuardVerdict::Ok, "hiány nélkül 20 s: Ok");
            CHECK(f.run(400, 1.0) == GuardVerdict::Ok && f.run(5000, 0.0) == GuardVerdict::Ok,
                  "egyszeri 400 ms-os kiesés nem lép vissza");
        }
        {
            Feed f;
            CHECK(f.run(60000, 0.30) == GuardVerdict::Ok, "közepes akadozás (30 %% hiány) 60 s-ig sem lép vissza (a javaslat dolga)");
            CHECK(f.run(60000, 0.45) == GuardVerdict::Ok, "45 %% hiány 60 s-ig: még a határ alatt, Ok");
        }
        {
            Feed f;
            f.run(2000, 0.0); // a beállási idő elmúlt
            const int64_t start = f.now;
            CHECK(f.run(4800, 0.60) == GuardVerdict::Ok, "súlyos akadozás (60 %% hiány) 4,8 s-ig még Ok");
            const GuardVerdict v = f.run(2000, 0.60);
            CHECK(v == GuardVerdict::FallbackBridgeStarvation, "5 s-nál tovább tartó súlyos akadozás -> FallbackBridgeStarvation");
            CHECK(std::string(verdictReasonCode(v)) == "rate_mismatch",
                  "a védőháló okkódja a régi klienseknek változatlanul rate_mismatch (M5)");
            CHECK(f.now - start >= kSafetyHoldMs, "a visszalépés nem jön %d ms súlyos akadozás előtt", kSafetyHoldMs);
        }
        {
            // A sorozatot egy nem súlyos szelet megszakítja: 4 s súlyos, 1,2 s tiszta, 4 s súlyos -> Ok
            Feed f;
            f.run(2000, 0.0);
            const GuardVerdict a = f.run(4000, 0.80);
            const GuardVerdict b = f.run(1200, 0.0);
            const GuardVerdict c2 = f.run(4000, 0.80);
            CHECK(a == GuardVerdict::Ok && b == GuardVerdict::Ok && c2 == GuardVerdict::Ok,
                  "megszakított sorozat (4 s súlyos, 1,2 s tiszta, 4 s súlyos): nincs visszalépés");
            CHECK(f.run(3000, 0.80) == GuardVerdict::FallbackBridgeStarvation, "ha utána folytatódik, 5 s után visszalép");
        }
        {
            // Az eldobott bemenet is a kiesés mértéke (a bemeneti rátán mérve)
            Feed f;
            f.run(2000, 0.0);
            CHECK(f.run(8000, 0.0, 0.60) == GuardVerdict::FallbackBridgeStarvation,
                  "a bemenet 60 %%-a eldobva 5 s-nál tovább -> FallbackBridgeStarvation");
            Feed h;
            h.run(2000, 0.0);
            CHECK(h.run(20000, 0.30, 0.30) == GuardVerdict::Ok,
                  "30 %% kimeneti hiány és 30 %% eldobott bemenet: ugyanaz a kiesés két oldala, nem adódik össze (Ok)");
        }
        {
            // J6: bemenet nélkül (a forrás szünetel) a számlálók növekedése sem számít
            Feed f;
            f.run(2000, 0.0);
            CHECK(f.run(20000, 1.0, 0.0, /*input=*/false) == GuardVerdict::Ok, "bemenet nélkül a teljes hiány sem lép vissza");
            Feed i;
            i.run(2000, 0.0);
            CHECK(i.run(20000, 1.0, 0.0, true, /*idle=*/true) == GuardVerdict::Ok, "bemeneti szünetben (inputIdle) nincs visszalépés");
            // A szünet a sorozatot is nullázza: 4 s súlyos, rövid szünet, 4 s súlyos -> Ok
            Feed p;
            p.run(2000, 0.0);
            p.run(4000, 0.90);
            p.run(400, 0.0, 0.0, false, true);
            CHECK(p.run(4000, 0.90) == GuardVerdict::Ok, "a szünet megszakítja a súlyos sorozatot");
            // Nem futó kimenetnél sincs mérés
            Feed s;
            s.run(2000, 0.0);
            CHECK(s.run(20000, 1.0, 0.0, true, false, /*streaming=*/false) == GuardVerdict::Ok, "álló kimenetnél nincs visszalépés");
        }
        {
            // A beállási idő (kSettleGraceMs) alatti akadozás nem számít bele
            Feed f;
            const int64_t start = f.now;
            GuardVerdict v = GuardVerdict::Ok;
            while (v == GuardVerdict::Ok && f.now - start < 20000) v = f.run(200, 1.0);
            CHECK(v == GuardVerdict::FallbackBridgeStarvation && f.now - start >= kSettleGraceMs + kSafetyHoldMs,
                  "indulástól tartó teljes kiesés: visszalépés a beállási idő + 5 s után (%lld ms)",
                  static_cast<long long>(f.now - start));
        }
        // A szelet szabálya közvetlenül
        {
            ee_analyzer::load::SymptomDelta d;
            d.inFrames = 44100;
            d.lagUnderrunFrames = 48000;
            CHECK(safetySliceSevere(1000, d, 44100, 96000), "pontosan 50 %% hiány: súlyos");
            d.lagUnderrunFrames = 47000;
            CHECK(!safetySliceSevere(1000, d, 44100, 96000), "50 %% alatt: nem súlyos");
            d.lagUnderrunFrames = 96000;
            d.inFrames = 0;
            CHECK(!safetySliceSevere(1000, d, 44100, 96000), "bemenet nélkül soha nem súlyos");
            d.inFrames = 44100;
            CHECK(!safetySliceSevere(0, d, 44100, 96000), "nulla hosszú szelet nem súlyos");
            d.lagUnderrunFrames = 0;
            d.inputOverrunFrames = 22050;
            CHECK(safetySliceSevere(1000, d, 44100, 96000), "a bemenet fele eldobva: súlyos");
        }

        // A jelző (liveUpsample.safetyOff) és az újrapróbálás
        const FallbackKey k{ "dac_a", 44100, 96000, 1 };
        RateInvariantGuard g;
        CHECK(!g.safetyOff() && !g.retryAfterSafetyOff(), "tiltás nélkül nincs jelző, és nincs mit újrapróbálni");
        g.blockKey(k, "rate_mismatch", GuardVerdict::FallbackBridgeStarvation);
        CHECK(g.safetyOff() && g.isBlocked(k) && g.lastReason() == "rate_mismatch",
              "a védőháló tiltásánál a jelző igaz, az ok a régi rate_mismatch");
        CHECK(g.retryAfterSafetyOff() && !g.safetyOff() && !g.isBlocked(k) && g.lastReason().empty(),
              "újrapróbálás: a tiltás és az ok törlődik (a futó munkameneten belül)");
        CHECK(!g.retryAfterSafetyOff(), "másodszor már nincs mit feloldani");
        g.blockKey(k, "dac_unsupported", GuardVerdict::FallbackDacRateMismatch);
        CHECK(!g.safetyOff() && !g.retryAfterSafetyOff() && g.isBlocked(k),
              "a DAC-korlát miatti tiltásnál nincs jelző, és az újrapróbálás nem oldja fel");
        g.blockKey(k, "rate_mismatch", GuardVerdict::FallbackCaptureMismatch);
        CHECK(!g.safetyOff() && !g.retryAfterSafetyOff() && g.isBlocked(k),
              "a valódi ráta-eltérésnél (ugyanaz az okkód) nincs jelző, és az újrapróbálás nem oldja fel");
        g.blockKey(k, "rate_mismatch", GuardVerdict::FallbackBridgeStarvation);
        g.onTargetChanged("dac_b");
        CHECK(!g.safetyOff(), "kimenetváltáskor a tiltással együtt a jelző is törlődik");
        g.blockKey(k, "rate_mismatch", GuardVerdict::FallbackBridgeStarvation);
        g.onRateModeChanged(2);
        CHECK(!g.safetyOff(), "mintavételi mód váltásakor is");
        g.blockKey(k, "rate_mismatch", GuardVerdict::FallbackBridgeStarvation);
        g.resetSession(5000, 48000, 96000); // közben más rátapár futott
        g.stopSession();
        CHECK(g.safetyOff(), "más munkamenet közben a jelző megmarad, amíg a tiltás él");
    }

    std::printf("[9] Védőháló valódi híddal: az éhező feldolgozás visszalép, a közepesen lassú nem\n");
    {
        // Valódi LiveUpsampleBridge, szál nélkül: 10 ms-onként 480 bemeneti keret jön és 960 kimeneti keret megy ki; a
        // feldolgozó (stepOnce, 1024 keret lépésenként) csak minden `every`-edik ütemben jut szóhoz. every = 5: a
        // szükséges 480 keret / ütemből 205 készül el (57 %% hiány); every = 3: 341 (29 %% hiány).
        // stallAfterMs >= 0: eddig minden ütemben dolgozik, utána egyáltalán nem (megakadt vagy teljesen kiéheztetett szál).
        auto runStarved = [&](int every, int totalMs, int64_t* fallbackAtMs, int64_t stallAfterMs = -1) {
            audioopt::AudioOptions o;
            o.upsampleEngine = 0;
            o.upsampleHeadroomDb = 0.0f;
            livebridge::LiveUpsampleBridge br;
            br.configure(48000, 96000, o, nullptr, /*enableDriftControl=*/false);
            RateInvariantGuard g;
            const int64_t t0 = 1000;
            g.resetSession(t0, 48000, 96000);
            std::vector<float> inBlk(480 * 2, 0.1f), outBlk(960 * 2);
            GuardVerdict worst = GuardVerdict::Ok;
            int tick = 0;
            for (int64_t t = 0; t < totalMs && worst == GuardVerdict::Ok; t += 10, ++tick) {
                const int64_t now = t0 + t;
                br.pushInput(inBlk.data(), 480);
                if (stallAfterMs >= 0 ? t < stallAfterMs : tick % every == 0) br.stepOnce();
                br.pullOutput(outBlk.data(), 960);
                if (t % kGuardCheckIntervalMs == 0) {
                    const bool idle = g.inputIdle(now, now); // a bemenet folyamatosan jön
                    const GuardVerdict v = g.evaluate(now, 48000, 96000, 96000, true, true, 48000,
                                                      br.loadCountersSnapshot(), idle);
                    if (v != GuardVerdict::Ok) {
                        worst = v;
                        if (fallbackAtMs) *fallbackAtMs = t;
                    }
                }
            }
            return worst;
        };
        int64_t at = 0;
        const GuardVerdict starved = runStarved(5, 30000, &at);
        CHECK(starved == GuardVerdict::FallbackBridgeStarvation && at >= kSettleGraceMs + kSafetyHoldMs && at <= 12000,
              "éhező feldolgozás (57 %% hiány): a védőháló visszalép, a beállás + 5 s után (%lld ms-nál)",
              static_cast<long long>(at));
        CHECK(runStarved(3, 30000, nullptr) == GuardVerdict::Ok, "közepesen lassú feldolgozás (29 %% hiány): 30 s-ig sincs visszalépés");
        CHECK(runStarved(1, 30000, nullptr) == GuardVerdict::Ok, "rendes feldolgozás: nincs visszalépés");
        // Teljes elakadás 10 s rendes futás után: a bemenet tovább jön (a számlálója a megtelt gyűrűnél is nő), a
        // kimenet teljesen hiányzik. A visszalépés nem marad el, és öt egymást követő súlyos (1 s-os) szelet után jön. Az
        // első szelet már akkor súlyos, ha a fele hiányzik, ezért a legkorábbi időpont az elakadás + 4,5 s.
        at = 0;
        const GuardVerdict stalled = runStarved(1, 40000, &at, /*stallAfterMs=*/10000);
        CHECK(stalled == GuardVerdict::FallbackBridgeStarvation && at >= 10000 + kSafetyHoldMs - kSafetySliceMs / 2 &&
                  at <= 10000 + kSafetyHoldMs + 2 * kSafetySliceMs,
              "teljes elakadás 10 s után: a védőháló visszalép, az elakadás után 4,5–7 s-mal (%lld ms-nál)",
              static_cast<long long>(at));
    }

    std::printf("[#118] A forrás szünetel: a kiürülő híd nem tartós akadás; folytatás előtöltéssel, tiltás feloldása\n");
    {
        // Valódi LiveUpsampleBridge + valódi RateInvariantGuard, 10 ms-os lépésekkel és 200 ms-os őrző-ütemmel,
        // ugyanúgy, ahogy az AetherSinkNode::evaluateLiveUpsGuard() hívja őket (inputIdle -> reprime -> evaluate).
        struct Result {
            GuardVerdict worst = GuardVerdict::Ok;
            uint64_t undAtResume = 0;
            uint64_t undEnd = 0;
            size_t minFillAfterResume = SIZE_MAX;
            size_t target = 0;
        };
        auto runPause = [&](int pauseMs, bool withFix) {
            audioopt::AudioOptions o;
            o.upsampleEngine = 0;
            o.upsampleHeadroomDb = 0.0f;
            livebridge::LiveUpsampleBridge br;
            br.configure(48000, 96000, o, nullptr, /*enableDriftControl=*/false);
            RateInvariantGuard g;
            const int64_t t0 = 1000;
            g.resetSession(t0, 48000, 96000);
            std::vector<float> inBlk(480 * 2), outBlk(960 * 2);
            uint64_t idx = 0;
            int64_t lastInputMs = 0;
            Result r;
            r.target = br.targetFillFrames();
            const int playMs = 3000, resumeMs = 3000;
            bool resumed = false;
            for (int64_t t = 0; t < playMs + pauseMs + resumeMs; t += 10) {
                const int64_t now = t0 + t;
                const bool paused = t >= playMs && t < playMs + pauseMs;
                if (!paused) {
                    for (size_t i = 0; i < 480; ++i) {
                        const float v = 0.25f * std::sin(2.0f * static_cast<float>(kPi) * 1000.0f *
                                                         static_cast<float>(idx++) / 48000.0f);
                        inBlk[2 * i] = v;
                        inBlk[2 * i + 1] = v;
                    }
                    br.pushInput(inBlk.data(), 480);
                    lastInputMs = now;
                    while (br.stepOnce()) {}
                }
                br.pullOutput(outBlk.data(), 960);
                if (!paused && t >= playMs && !resumed) {
                    resumed = true;
                    r.undAtResume = br.status().underruns;
                }
                if (resumed && br.status().prefilled)
                    r.minFillAfterResume = std::min(r.minFillAfterResume, br.outAvailableFrames());
                if (t % pw_live_ups::kGuardCheckIntervalMs == 0) {
                    const bool idle = withFix && g.inputIdle(now, lastInputMs);
                    if (idle && br.outAvailableFrames() == 0) br.reprime();
                    const GuardVerdict v = g.evaluate(now, 48000, 96000, 96000, true, true, 48000,
                                                      br.loadCountersSnapshot(), idle);
                    if (v != GuardVerdict::Ok && r.worst == GuardVerdict::Ok) r.worst = v;
                }
            }
            r.undEnd = br.status().underruns;
            return r;
        };

        // A védőháló a T2 tünet számlálóiból mér (terv 4.5 / J6): a szünet alatt kiürülő híd alulcsordulása nem
        // feldolgozási hiány, ezért a szünet a bemeneti szünet jelzése NÉLKÜL sem válthatja ki (kettős védelem). A
        // régi, minden alulcsordulást számoló őrző itt visszalépett (#118).
        const Result bug = runPause(5000, /*withFix=*/false);
        CHECK(bug.worst == GuardVerdict::Ok,
              "5 s-os szünet a bemeneti szünet jelzése nélkül sem ad FallbackBridgeStarvation-t (a számlálók szűrnek)");
        CHECK(bug.undEnd > bug.undAtResume || bug.minFillAfterResume < bug.target / 4,
              "ugyanitt előtöltés (reprime) nélkül a folytatás üres pufferrel megy (a #118 javítása továbbra is kell)");

        const Result fix = runPause(5000, /*withFix=*/true);
        CHECK(fix.worst == GuardVerdict::Ok, "5 s-os szünet: az őrző végig Ok (nincs visszalépés)");
        CHECK(fix.undEnd == fix.undAtResume,
              "5 s-os szünet után a folytatás 0 alulcsordulással szól (%llu keret)",
              static_cast<unsigned long long>(fix.undEnd - fix.undAtResume));
        CHECK(fix.minFillAfterResume != SIZE_MAX && fix.minFillAfterResume >= fix.target / 2,
              "folytatás után újra a célpufferrel szól (legkisebb kitöltés %zu, cél %zu)",
              fix.minFillAfterResume, fix.target);

        const Result shortBug = runPause(1000, /*withFix=*/false);
        const Result shortFix = runPause(1000, /*withFix=*/true);
        CHECK(shortBug.minFillAfterResume < shortBug.target / 4,
              "javítás nélkül 1 s-os szünet után szinte üres pufferrel megy tovább (legkisebb kitöltés %zu, cél %zu)",
              shortBug.minFillAfterResume, shortBug.target);
        CHECK(shortFix.worst == GuardVerdict::Ok && shortFix.undEnd == shortFix.undAtResume &&
                  shortFix.minFillAfterResume >= shortFix.target / 2,
              "1 s-os szünet: Ok, folytatás 0 alulcsordulással, a célpufferrel (legkisebb kitöltés %zu)",
              shortFix.minFillAfterResume);

        // Futó forrásnál (bemenet 10 ms-onként) a szünet-felismerés nem jelez
        RateInvariantGuard gIdle;
        gIdle.resetSession(1000, 48000, 96000);
        CHECK(!gIdle.inputIdle(1200, 0), "a munkamenet elején (200 ms, bemenet még nincs) még nem szünet");
        CHECK(gIdle.inputIdle(1300, 0), "a munkamenet eleje óta 300 ms bemenet nélkül: szünet");
        CHECK(!gIdle.inputIdle(5000, 4830), "170 ms-os capture-kvantum (8192 keret @ 48 kHz) nem szünet");
        CHECK(gIdle.inputIdle(5000, 4700), "300 ms bemenet nélkül: szünet");
        RateInvariantGuard gOff;
        CHECK(!gOff.inputIdle(5000, 0), "inaktív őrzőnél nincs szünet");

        // (A bemenet melletti súlyos akadás visszalépését és a szünet kizárását a [8] és a [9] rész ellenőrzi.)

        // A tartós akadás miatti tiltás a forrás munkamenetének végén feloldódik, a DAC-korlát miatti nem
        const FallbackKey k{ "dac_a", 44100, 88200, 1 };
        RateInvariantGuard gBlk;
        gBlk.blockKey(k, "rate_mismatch", GuardVerdict::FallbackBridgeStarvation);
        gBlk.resetSession(2000, 48000, 96000);   // közben más rátapár futott (a lastVerdict ilyenkor Ok lesz)
        gBlk.stopSession();
        CHECK(gBlk.isBlocked(k), "a tartós akadás miatti tiltás a forrás végéig megmarad");
        CHECK(gBlk.onSourceSessionEnded() && !gBlk.isBlocked(k) && gBlk.lastReason().empty(),
              "a forrás munkamenetének végén a tartós akadás miatti tiltás feloldódik (újrapróbálható)");
        RateInvariantGuard gDac;
        gDac.blockKey(k, "dac_unsupported", GuardVerdict::FallbackDacRateMismatch);
        CHECK(!gDac.onSourceSessionEnded() && gDac.isBlocked(k),
              "a DAC-korlát miatti tiltás a forrás végén is megmarad (nincs ping-pong)");
        RateInvariantGuard gCapB;
        gCapB.blockKey(k, "rate_mismatch", GuardVerdict::FallbackCaptureMismatch);
        CHECK(!gCapB.onSourceSessionEnded() && gCapB.isBlocked(k),
              "a capture ráta-eltérés miatti tiltás a forrás végén is megmarad");
    }

    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN PW LIVE UPSAMPLE TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
