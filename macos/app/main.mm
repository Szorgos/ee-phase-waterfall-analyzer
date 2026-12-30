/**
 * @file main.mm
 * @brief Aqulify macOS-re: menüsor-ikon, saját ablak (WKWebView) és a motor egy alkalmazásban.
 *
 * A motor (Core Audio, AetherChain) az alkalmazás indulásától a kilépésig fut; az ablak bezárásakor csak a
 * felület áll le, a hang feldolgozása folytatódik. A felület ugyanaz az 5.0-s gui5 (Resources/gui/gui5/index.html),
 * mint Linuxon és Windowson, és ugyanazon a WebSocket hídon (127.0.0.1:47810–47814, végső tartalék: 8080) csatlakozik.
 * A beállítások helye: ~/Library/Application Support/Aqulify, a napló: ~/Library/Logs/Aqulify/aqulify.log.
 */
#import <Cocoa/Cocoa.h>
#import <ServiceManagement/ServiceManagement.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <WebKit/WebKit.h>

#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "aq_i18n.hpp"
#include "aq_window_close.hpp"
#include "aq_window_fullscreen.hpp"
#include "audio_options.hpp"
#include "av_delay_export.hpp"
#include "external_url_allow.hpp"
#include "live_quality.hpp"
#include "live_source_cap.hpp"
#include "load_advisor.hpp"
#include "load_advisor_engine.hpp"
#include "linux_store.hpp"
#include "mac_engine.hpp"
#include "multi_output.hpp"
#include "pw_latency_policy.hpp"
#include "mac_media.hpp"
#include "ws_bridge.hpp"
#include "crossover_guard.hpp"
#include "startup_restore.hpp"
#include "file_player.hpp"
#include "quiet_mode.hpp"
#include "chain_player_dsp.hpp"
#include "player_output_coreaudio.hpp"
#include "preload_copy.hpp"
#include "player_output_coreaudio_exclusive.hpp"
#include "output_turns.hpp"
#include "player_output_select.hpp"
#include "music_library.hpp"
#include "library_bridge.hpp"
#include "video_controller.hpp"
#include "video_library.hpp"
#include "video_types.hpp"
#import "video_view.h"
#import "../video/video_xpc.h"
#include "lyrics.hpp"
#include "radio_bridge.hpp"
#include "upnp_bridge.hpp"
#include "streamer_bridge.hpp"
#include "play_queue.hpp"
#include "playlists.hpp"
#include "play_stats.hpp"
#include "smart_lists.hpp"
#include "phone_cache.hpp"
#include "mac_updater.hpp"
#include "health_monitor.hpp"
#include "report_sender.hpp"

using namespace ee_analyzer;
using aq_i18n::Msg;

namespace {

namespace ov = load::overload;

// A GUI (gui5/src/ws/client.ts: DEFAULT_WS_PORTS) ugyanezt a listát próbálja végig
const int kEnginePorts[] = { 47810, 47811, 47812, 47813, 47814, 8080 };

/** A felület és a híd közös kulcsa. Itt a kettő egy folyamat, ezért futásonként új, és nem kerül fájlba. */
const std::string& windowKey() {
    static const std::string key = bridge_key::generate();
    return key;
}

NSString* NS(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
NSString* T(Msg m) { return NS(aq_i18n::tr(m)); }

std::string jsonEscape(const std::string& in) {
    std::string out;
    for (unsigned char c : in) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else out += static_cast<char>(c);
    }
    return out;
}

/** Csak ezek nyílnak meg a rendszer böngészőjében (közös lista és karaktertilalom: external_url_allow.hpp). */
bool allowedExternalUrl(NSString* url) {
    if (!url) return false;
    NSData* data = [url dataUsingEncoding:NSUTF8StringEncoding];
    if (!data || data.length == 0) return false;
    return aqulify::isAllowedExternalUrl(
        std::string_view(static_cast<const char*>(data.bytes), data.length));
}

/** A felület (JavaScript) hibái a naplóba; csak az első 20, hogy egy képkockánként ismétlődő hiba ne töltse tele. */
void logGuiError(id body) {
    static int count = 0;
    if (++count > 20) {
        if (count == 21) std::cerr << "[Felület] A további hibák nem kerülnek a naplóba.\n";
        return;
    }
    NSString* s = [body isKindOfClass:[NSString class]] ? (NSString*)body : [body description];
    if (s.length > 400) s = [s substringToIndex:400];
    std::cerr << "[Felület] Hiba: " << s.UTF8String << "\n";
}

std::string logPath() {
    const char* h = std::getenv("HOME");
    return std::string(h && *h ? h : ".") + "/Library/Logs/Aqulify/aqulify.log";
}

/** Finderből indítva a szabványos kimenet sehova sem megy: a napló fájlba kerül (2 MB fölött új fájl). */
void redirectLog() {
    if (isatty(STDOUT_FILENO)) return;
    const std::string path = logPath();
    const std::string dir = path.substr(0, path.rfind('/'));
    mkdir(dir.substr(0, dir.rfind('/')).c_str(), 0755);
    mkdir(dir.c_str(), 0755);
    struct stat st{};
    if (stat(path.c_str(), &st) == 0 && st.st_size > 2 * 1024 * 1024) std::rename(path.c_str(), (path + ".1").c_str());
    if (std::freopen(path.c_str(), "a", stdout)) setvbuf(stdout, nullptr, _IOLBF, 0);
    if (std::freopen(path.c_str(), "a", stderr)) setvbuf(stderr, nullptr, _IOLBF, 0);
}

/** A motor és a híd állapota (a híd szálából és a fő szálból is elérhető). */
struct Core {
    mac::Engine engine;

    std::mutex paramMutex;
    ParamData current = transparentParams();   // a felhasználó beállítása (ez mentődik, és ezt kapják a kliensek)
    // Az élő láncot a kapu küldi ki: mérés alatt a mérésit, egyébként a `current`-et (K1)
    aqulify::room::ParamGate paramGate{ paramMutex, current, [this](const ParamData& live) {
        engine.setLiveQualityTier(live.qualityTier);   // a rendszerhang-híd szűrőválasztásához
        engine.params.write(live);
        playerDsp.setParams(live);
    } };
    bool dirty = false;
    std::chrono::steady_clock::time_point lastChange = std::chrono::steady_clock::now();

    std::mutex presetMutex;
    std::string presetDoc;

    // Több kimenet: a beállítás, a 2–4. kimenet eszközének UID-je és lánca (multiout.bin, zoneN_ir.bin)
    std::mutex multiMutex;
    multiout::MultiConfig multiState;
    std::array<std::string, 3> multiTargets{};
    std::atomic<bool> multiDirty{false};
    /**
     * A kimenetek élő beállítása: a felhasználóé, a film alatt az éjszakai réteggel (a keresztváltó útjai a fő láncból kapják).
     * A film BlackHole-forrásnál megy át a zónákon; rendszerhang-tapnél csak a gép más hangja. A multiMutex alatt hívandó.
     */
    multiout::MultiConfig liveMulti() const {
        multiout::MultiConfig m = multiState;
        if (paramGate.night() && m.mode == multiout::Mode::Zones)
            for (int k = 1; k < multiout::kMaxOutputs; ++k) m.outputs[k].chain = night::apply(m.outputs[k].chain);
        return m;
    }
    void applyMulti() { engine.setMultiOutput(liveMulti(), multiTargets); }   // a multiMutex alatt

    // Haladó hangkimenet (audio.json): macOS-en csak a pufferméret állítható (a mintavételt és az órajel-eltérést a
    // Core Audio kezeli; az IOProc folyamatosan fut, így a hangkártya nem alszik el)
    std::mutex audioMutex;
    audioopt::AudioOptions audioOpts;

    // Élő korlát a hangforrás szerint: a böngészőnél és a videónál rövid késés (live_source.hpp, Policy)
    livesrc::SourceCap liveCap{ [this](bool on) { engine.setLiveCapEnabled(on); } };
    const liveq::FirLatency liveFir48 = liveq::firLatencyFor(48000);
    /** Kell-e figyelni a hangforrást: Automatikus mód, és a korlát változtatna a láncon (vagy épp él). */
    bool liveSourceNeeded() {
        {
            std::lock_guard<std::mutex> lk(audioMutex);
            if (audioOpts.liveCapMode != 0) return false;
        }
        if (liveCap.active()) return true;
        std::lock_guard<std::mutex> lk(paramMutex);
        return liveq::chainLatency(current, 48000, liveFir48) > static_cast<size_t>(std::max(0, current.liveCapMs)) * 48;
    }
    static int64_t steadyMs() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    /** macOS-en ezek nem állíthatók (a mintavételt és az órajel-eltérést a Core Audio kezeli). */
    static void pinMacAudioFields(audioopt::AudioOptions& o) {
        o.keepAwake = false;
        o.rateMode = audioopt::RateMode::System;
        o.resampleQuality = -1;
    }

    // Indításkori visszaállítás (startup_restore.hpp): a mentett állapot, és hogy a felület kérdez-e
    std::mutex restoreMutex;
    startup_restore::Pref restorePref;
    std::atomic<bool> restorePending{false};
    bool startCrossover = false;                 // induláskor a keresztváltó kérdés nélkül visszaállt (crossover_guard.hpp)
    std::atomic<bool> autoCrossover{false};      // … és azóta nem módosították
    ParamData savedChain = transparentParams();
    bool hasChain = false;
    IrData savedIr;
    bool hasIr = false;
    multiout::MultiConfig savedMulti;
    std::array<std::string, 3> savedTargets{};
    bool hasMulti = false;
    std::array<IrData, multiout::kMaxOutputs> savedZoneIr{};
    audioopt::AudioOptions savedAudio;
    bool hasAudio = false;

    /** A felületnek és a menünek szóló hiba. A beragadt motor „nem indítható kimenet”, kivéve, ha a kizárólagos kimenet szól. */
    mac::Problem shownProblem() const {
        if (engine.stalled() && !playerExclusive()) return mac::Problem::Device;
        const mac::Problem p = engine.problem();
        return p == mac::Problem::None && playerWaitsForMic() ? mac::Problem::Permission : p;
    }
    /** A beépített lejátszó a macOS mikrofonkérdésére vár (bemenettel is rendelkező kimenet; tcc_access.hpp). */
    static bool playerWaitsForMic() { return mac::MicPermission::shared().waiting(aq::inperm::Client::Player); }
    /** Problem::Permission esetén: a mikrofon engedélye hiányzik (különben a rendszerhang-felvételé). */
    bool micPermissionMissing() const {
        return engine.micPermissionMissing() || (engine.problem() == mac::Problem::None && playerWaitsForMic());
    }

    /** Az állapotfájl motor-része (a fő szálon, 1 s-onként hívva: 2 s-onként; az őrszál csak ezt a másolatot olvassa). */
    void healthTick() {
        if (healthTicks++ % 2 != 0) return;
        audioopt::AudioOptions o;
        {
            std::lock_guard<std::mutex> lk(audioMutex);
            o = audioOpts;
        }
        std::string path;
        if (filePlayer.hasTrack())
            path = "PCM " + std::to_string(filePlayer.streamRate()) + " Hz, " +
                   (playerExclusive()  ? "exclusive Core Audio (hog mode)"
                    : playerOwnChain() ? "player via Core Audio, own DSP chain"
                                       : "player via Core Audio");
        else if (engine.processing())
            path = "Core Audio (system sound via " + engine.sourceName() + ")";
        else
            path = "Core Audio (not processing)";
        char buf[576];
        std::snprintf(buf, sizeof(buf),
                      "{\"path\":\"%s\",\"rate\":%u,\"player\":%s,\"processing\":%s,\"problem\":%d,\"overruns\":%u,"
                      "\"ca_overloads\":%llu,\"player_underruns\":%llu,\"upsample\":%s,\"audio_opts\":",
                      jsonEscape(path).c_str(), static_cast<unsigned>(engine.sampleRate()), filePlayer.hasTrack() ? "true" : "false",
                      engine.processing() ? "true" : "false", static_cast<int>(engine.problem()),
                      static_cast<unsigned>(engine.overruns()), static_cast<unsigned long long>(engine.processorOverloads()),
                      static_cast<unsigned long long>(filePlayer.underruns()), filePlayer.isUpsampleActive() ? "true" : "false");
        // A kimenet diagnosztikája (io_calls, io_start, tcc, out_hog_pid…, hibajelentés #116) és a túlterhelés-figyelő
        // összegzése (1m; ca_overloads: a Core Audio túlterhelés-jelzései): pillanatkép, nem a WebSocket-protokoll része
        health.setSection("engine", std::string(buf) + audioopt::toJson(o) + engine.outputDiagJson(playerExclusive()) +
                                        (loadWatcher ? "," + loadWatcher->reportJson() : std::string()) + "}");
    }

    /** A kért részek élesítése (indításkor „always” módban, vagy a felület kérésére). */
    void applyRestoreParts(const startup_restore::Parts& want) {
        if (want.chain) {
            if (hasChain) paramGate.update([this](ParamData& user) { user = savedChain; });
            if (hasIr) {
                engine.chain.submitIr(IrData(savedIr));
                playerDsp.submitIr(IrData(savedIr));
            }
        }
        if (want.multi && hasMulti) {
            std::lock_guard<std::mutex> lk(multiMutex);
            multiState = savedMulti;
            multiTargets = savedTargets;
            for (int k = 1; k < multiout::kMaxOutputs; ++k)
                if (!savedZoneIr[k].empty()) engine.zoneChain(k).submitIr(IrData(savedZoneIr[k]));
            applyMulti();
            multiDirty = true;
        }
        if (want.multi && hasMulti) syncExclusiveGuard();
        if (want.audio && hasAudio) {
            if (!want.chain && hasChain) {
                // Csak a hangopciók állnak vissza: a fokozat jelölése (a szűrő gazdája) velük jön, a lánc nem változik
                std::lock_guard<std::mutex> lk(paramMutex);
                current.qualityTier = savedChain.qualityTier;
                engine.setLiveQualityTier(current.qualityTier);
            }
            std::lock_guard<std::mutex> lk(audioMutex);
            audioOpts = savedAudio;
            audioOpts.keepAwake = false;                      // macOS-en ezek nem állíthatók (lásd setAudioOptions)
            audioOpts.rateMode = audioopt::RateMode::System;
            audioOpts.resampleQuality = -1;
            engine.setBufferFrames(static_cast<uint32_t>(audioOpts.bufferFrames));
            engine.setLiveUpsampleOptions(audioOpts);
            liveCap.setPolicy(steadyMs(), audioOpts.liveCapMode, audioOpts.liveCapApps);
            filePlayer.setReplayGain(audioOpts.replayGain, audioOpts.rgPreampDb, audioOpts.rgPreventClip);
            filePlayer.setPreload(audioOpts.preload || audioOpts.quietPlayback);
            quiet.setEnabled(audioOpts.quietPlayback);
            filePlayer.setUpsampleOptions(audioOpts);
            if (playerSel && playerSel->wantExclusive() != audioOpts.exclusive) {
                playerSel->setExclusive(audioOpts.exclusive);
                std::cout << "[Lejátszó] Core Audio kizárólagos kimenet (hog mode): " << (audioOpts.exclusive ? "be" : "ki")
                          << " (a következő számtól).\n";
            }
        }
    }

    /**
     * Hangszóróvédelem: élő keresztváltónál a lejátszónak nincs kizárólagos kimenete (hog módban teljes sávot adna egy
     * hangszóróra). A most így szóló szám ugyanott folytatódik a megosztott úton. Az csak BlackHole-forrásnál megy át a
     * keresztváltón: a rendszerhang-tap a saját folyamatot kizárja (createTap). A multiMutex nélkül hívandó.
     */
    std::mutex guardMutex;   // csak a syncExclusiveGuard; a legkülső zár
    void syncExclusiveGuard() {
        std::lock_guard<std::mutex> glk(guardMutex);
        bool guard = false, exclusive = false;
        { std::lock_guard<std::mutex> lk(audioMutex); exclusive = audioOpts.exclusive; }   // az újranyitás már nélküle
        {
            std::lock_guard<std::mutex> mlk(multiMutex);
            guard = xguard::crossoverLive(multiState);
        }
        if (!playerSel || playerSel->exclusiveBlocked() == guard) return;
        const bool wasOpen = playerSel->setExclusiveBlocked(guard);
        if (guard && exclusive)
            std::cout << "[Lejátszó] Élő keresztváltó: a kizárólagos mód szünetel, a lejátszó a megosztott kimeneten szól.\n";
        if (!wasOpen) return;
        if (playerSel->exclusiveActive()) filePlayer.reopenOutput();
        if (playerSel->exclusiveActive()) filePlayer.stop();
    }

    std::mutex outputMutex;
    std::string selectedOutput;   // UID, vagy üres: a rendszer alapértelmezettje
    std::string sinksJson = "[]", currentSink = "default", currentSinkKind = "";
    autoprofile::OutputDevice currentOutputDev;   // a ténylegesen szóló eszköz (automatikus profilváltás)
    std::chrono::steady_clock::time_point lastSinkQuery{};

    uint64_t readPos = 0;
    media::MacMediaSession media;   // a gépen szóló lejátszó („most szól”, vezérlés)
    vercheck::Checker versionChecker;   // a legújabb kiadás ellenőrzése (a híd előtt: utána szűnik meg)
    std::unique_ptr<WebSocketBridge> bridge;
    std::function<void(const std::string&)> broadcast;
    mac::Updater updater;   // frissítés a felület „Frissítés” gombjára: a DMG letöltése, ellenőrzése, megnyitása
    // Beépített hibajelentés: őrszál, állapotfájl (~/Library/Application Support/Aqulify/diag), az előző futás
    // rendellenes végének helyi jelentése. Küldés nincs (3. szakasz).
    aq::health::Monitor health;
    aq::report::Service reportService;
    int healthTicks = 0;


    // Beépített lejátszó és zenetár (2.x): megosztott (CoreAudio) vagy kizárólagos (hog mode). A saját DSP-lánc a
    // kizárólagos módban mindig fut, a megosztottban akkor, ha a motor a lejátszó hangját nem látja (rendszerhang-tap)
    uint64_t playerReadPos = 0;
    player::ChainPlayerDsp playerDsp{transparentParams()};
    player::SelectablePlayerOutput* playerSel = nullptr;
    player::CoreAudioPlayerOutput* playerShared = nullptr;
    player::CoreAudioExclusiveOutput* playerHog = nullptr;
    bool playerExclusive() const { return playerSel && playerSel->exclusiveActive(); }
    /**
     * A lejátszó hangja most a saját láncán szól-e (playerDsp): kizárólagos módban, vagy megosztott módban lejátszás
     * közben, ha ott a lánca fut. Ilyenkor a spektrum, a szintmérő és az állapot a lejátszó láncát mutatja; egyébként a
     * motorét. A kettő egyszerre is szólhat (rendszerhang a lejátszó mellett): akkor a lejátszóé látszik.
     */
    bool playerOwnChain() const {
        return playerExclusive() || (playerShared && playerShared->dspRunning() && filePlayer.isPlaying());
    }
    player::OutputTurns outputTurns;                    // zene vagy film: egyszerre csak az egyiké a kimenet és a playerDsp
    player::FilePlayer filePlayer{[this] {
        player::preload::removeStale();   // egy korábbi, összeomlott futás ott maradt másolatai (élő motoréhoz nem nyúl)
        auto exclOut = std::make_unique<player::CoreAudioExclusiveOutput>();
        exclOut->setExclusiveDsp(&playerDsp);
        playerHog = exclOut.get();
        auto sharedOut = std::make_unique<player::CoreAudioPlayerOutput>();
        sharedOut->setDsp(&playerDsp, &engine.playerChain());
        playerShared = sharedOut.get();
        auto selOut = std::make_unique<player::SelectablePlayerOutput>(std::make_unique<player::MusicOutput>(std::move(sharedOut), outputTurns),
                                                                      std::make_unique<player::MusicOutput>(std::move(exclOut), outputTurns));
        playerSel = selOut.get();
        return selOut;
    }()};
    player::FilmOutput filmOutput{*playerShared, outputTurns};
    bool inputModWired = [this] {
        filePlayer.setInputModifiedSink(
            [](void* ctx, bool m) noexcept { static_cast<player::ChainPlayerDsp*>(ctx)->setInputModified(m); },
            &playerDsp);
        // Új szám: a Kompresszor a felvétel átlagát elölről méri
        filePlayer.setTrackStartSink([](void* ctx) noexcept { static_cast<player::ChainPlayerDsp*>(ctx)->newTrack(); }, &playerDsp);
        return true;
    }();
    // Zene közben a zenetár magától induló bejárása és a frissítéskeresés vár (mindig; a bekötés: holdWired); a memória védelme az
    // „Audiofil úri huncutság” kapcsolóé
    player::QuietMode quiet{filePlayer};
    library::MusicLibrary musicLibrary;
    bool holdWired = [this] {
        musicLibrary.setHoldCheck([this] { return quiet.backgroundWait(); });
        versionChecker.setHoldCheck([this] { return quiet.backgroundWait(); });
        return true;
    }();
    /** A kereső szála a quiet-et kérdezi, amely a versionChecker után jön létre, tehát előtte szűnne meg: ezért itt előbb leáll. */
    ~Core() { versionChecker.stop(); }
    player::PlayStats playStats{[](const std::string& doc) {
        if (!linux_store::saveStats(doc)) std::cerr << "[Lejátszó] Figyelem: a stats.json nem írható.\n";
    }};
    player::PhoneCache phoneCache{linux_store::configDir(true) + "/phone-cache"};
    /**
     * Videó a sorban (video_controller.hpp). A képet a libmpv egy külön folyamatban rajzolja, a hang a lejátszó láncán szól.
     * Ha az alkalmazásban nincs benne ez a folyamat, a videó be sincs kötve: a felület ilyenkor nem kínálja fel ("caps").
     * A sor előtt áll, mert a sor a megszűnéséig hívja.
     */
    const bool videoBuiltIn = [] {
        NSURL* x = [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/XPCServices/" AQ_MAC_VIDEO_SERVICE @".xpc"];
        return static_cast<bool>([NSFileManager.defaultManager fileExistsAtPath:x.path]);
    }();
    std::function<void(uint64_t client, const std::string& text)> videoSend;   // a híd beállításakor kap értéket
    player::VideoStore videoStore{[](const std::string& doc) {
        if (!linux_store::saveVideos(doc)) std::cerr << "[Videó] Figyelem: a videos.json nem írható.\n";
    }};
    std::atomic<bool> measuring{ false };   // szól-e épp mérőjel (a lánc mérési módban)
    player::VideoController videoCtl{videoStore, [this] {
        player::VideoController::Config v;
        v.send = [this](uint64_t client, const std::string& text) { if (videoSend) videoSend(client, text); };
        v.beforePlay = [this] {
            radioCtl.stop();
            media.pauseIfPlaying();
        };
        v.ended = [this](uint64_t token) { playQueue.videoEnded(token); };
        v.failed = [this](uint64_t token, bool fatal) { playQueue.videoFailed(token, fatal); };
        // Hangszóróvédelem: a film a lejátszó megosztott kimenetén teljes sávban szólna (a rendszerhang-tap a saját folyamatot
        // kizárja, a keresztváltón tehát nem menne át), ezért élő keresztváltónál nem indul, a szóló film pedig leáll
        // A mérőjelre és a felvételbe se szóljon film
        v.refuse = [this] {
            if (measuring) return std::string("measuring");
            std::lock_guard<std::mutex> lk(multiMutex);
            return std::string(xguard::crossoverLive(multiState) ? "crossover" : "");
        };
        v.night = [this](bool on) {   // a kapu a motor és a lejátszó láncára is kiteszi; a film az utóbbin szól
            paramGate.setNight(on);
            std::lock_guard<std::mutex> lk(multiMutex);
            if (multiState.enabled && multiState.mode == multiout::Mode::Zones) applyMulti();
        };
        v.nightLimiter = [this] { return paramGate.nightLimiter(); };
        v.device = "";   // a gazda a csőbe játszik, nem hangeszközre
        return v;
    }()};
    player::PlayQueue playQueue{
        filePlayer, [this](const std::string& id, std::string& path) -> bool {
            if (id.rfind("p_", 0) == 0) {
                if (phoneCache.resolve(id, path)) return true;
                if (broadcast) broadcast("{\"type\":\"phone_track_demand\",\"id\":\"" + media::jsonEscape(id) + "\"}");
                return phoneCache.waitForTrack(id, std::chrono::milliseconds(2500), path);
            }
            if (player::VideoStore::isVideoId(id)) return videoStore.resolve(id, path);
            return musicLibrary.trackPath(id, path);
        },
        [](const std::string& doc) {
            if (!linux_store::saveQueue(doc)) std::cerr << "[Lejátszó] Figyelem: a queue.json nem írható.\n";
        }
    };
    player::PlaylistStore playlists{[](const std::string& doc) {
        if (!linux_store::savePlaylists(doc)) std::cerr << "[Lejátszó] Figyelem: a playlists.json nem írható.\n";
    }};
    player::MarkStore marks{[](const std::string& doc) {
        if (!linux_store::saveMarks(doc)) std::cerr << "[Lejátszó] Figyelem: a marks.json nem írható.\n";
    }};
    // Dalszöveg a szóló fájl mellől vagy a címkéjéből (saját szálon olvas, a lejátszás nem vár rá)
    lyrics::LyricsService lyricsService;
    // Internetrádió: a felhasználó állomáslistája (radio.json); a vezérlő a lejátszó előtt szűnik meg
    radio::StationStore radioStations{[](const std::string& doc) {
        if (!linux_store::saveRadio(doc)) std::cerr << "[Rádió] Figyelem: a radio.json nem írható.\n";
    }};
    radio::RadioController radioCtl{filePlayer, radioStations};
    // UPnP / DLNA lejátszó (upnp_bridge.hpp): a híd beállításakor jön létre (a hangerő a híd hívásait használja); a
    // híd után, a lejátszó előtt szűnik meg
    std::unique_ptr<upnp::UpnpService> upnpService;
    // Streamer-cél (streamer_bridge.hpp): a sor, a "media" parancsok és a hangerő-csúszka a kiválasztott streamerre
    // mennek. A híd leállítása (stop) után, a sor és a lejátszó előtt szűnik meg.
    std::unique_ptr<upnp::target::StreamerService> streamerTarget;

    // Terhelés-tanácsadó (1m): a figyelő (load_watcher.hpp) és a közös vezérlő (load_advisor_engine.hpp). A híd
    // beállításakor jönnek létre (startBridge), és a többi tag ELŐTT szűnnek meg (a forrásolvasó a lejátszót, a motort
    // és a láncokat olvassa). A figyelő a vezérlő előtt szűnik meg (a destruktora leállítja a szálát, ami a busy()-t
    // kérdezi); a szálat a leállítás a WebSocket-híd után külön is leállítja.
    std::atomic<uint64_t> loadChainEpoch{0};   // új IR: a segédszálas modul újraépül (beállási kulcs)
    std::unique_ptr<ov::AdvisorEngine> advisor;
    std::unique_ptr<ov::Watcher> loadWatcher;

    /** A felület kimenetválasztója: első a rendszer alapértelmezettje, utána az eszközök. */
    void refreshSinks() {
        const auto devices = engine.outputDevices();
        std::string selected;
        {
            std::lock_guard<std::mutex> lk(outputMutex);
            selected = selectedOutput;
        }
        bool selectedPresent = false;
        std::string defaultName;
        for (const auto& d : devices) {
            if (d.uid == selected) selectedPresent = true;
            if (d.isDefault) defaultName = d.name;
        }
        // A választott eszköz eltűnt (pl. kihúzták): a motor az alapértelmezetten szól
        const bool useDefault = selected.empty() || !selectedPresent;
        // Alapértelmezett módban az az eszköz, amin a motor szól (BlackHole módban a rendszer kimenete maga a BlackHole)
        if (const std::string active = engine.activeOutputName(); useDefault && !active.empty()) defaultName = active;
        // Az alapértelmezett eszköz tényleges fajtája (pl. "bluetooth") a devKind mezőhöz.
        // A kind mező marad "default" – a régi felület és a telefon ez alapján írja ki az „Alapértelmezett" feliratot.
        std::string defaultDevKind;
        for (const auto& d : devices)
            if (d.isDefault) { defaultDevKind = d.kind; break; }
        // kind + desc: a felület ezekből építi a feliratot a választott nyelven (a label tartalék)
        std::string json = "[{\"id\":\"default\",\"name\":\"default\",\"kind\":\"default\",\"devKind\":\"" +
                           jsonEscape(defaultDevKind) + "\",\"desc\":\"" +
                           jsonEscape(defaultName) + "\",\"label\":\"" +
                           jsonEscape(aq_i18n::fmt(Msg::mac_defaultOutput, { { "name", defaultName.empty() ? "—" : defaultName } })) +
                           "\",\"active\":" + (useDefault ? "true" : "false") + "}";
        for (const auto& d : devices) {
            json += ",{\"id\":\"" + jsonEscape(d.uid) + "\",\"name\":\"" + jsonEscape(d.uid) + "\",\"kind\":\"" + d.kind +
                    "\",\"desc\":\"" + jsonEscape(d.name) + "\",\"label\":\"" + jsonEscape(d.name) +
                    "\",\"active\":" + (!useDefault && d.uid == selected ? "true" : "false") + "}";
        }
        json += "]";
        // Az aktuális kimenet fajtája a bitpontosság-jelzőhöz (Bluetooth = soha nem bitpontos).
        // "default" módban az alapértelmezett eszköz fajtájával dolgozunk (pl. BT-fejhallgató mint rendszer-kimenet).
        std::string sinkKind;
        for (const auto& d : devices) {
            const bool match = useDefault ? d.isDefault : (d.uid == selected);
            if (match) { sinkKind = d.kind; break; }
        }
        // Automatikus profilváltás: a ténylegesen szóló eszköz (alapértelmezett módban az, amin a motor szól; ha az
        // nem azonosítható, a rendszer alapértelmezettje)
        autoprofile::OutputDevice eff;
        auto take = [&](const auto& d) { eff.key = d.uid; eff.desc = d.name; eff.kind = d.kind; };
        if (!useDefault) {
            for (const auto& d : devices)
                if (d.uid == selected) { take(d); break; }
        } else {
            const std::string active = engine.activeOutputName();
            for (const auto& d : devices)
                if (!active.empty() && d.name == active) { take(d); break; }
            if (eff.key.empty())
                for (const auto& d : devices)
                    if (d.isDefault) { take(d); break; }
        }
        std::lock_guard<std::mutex> lk(outputMutex);
        sinksJson = json;
        currentSink = useDefault ? "default" : selected;
        currentSinkKind = sinkKind;
        currentOutputDev = eff;
        lastSinkQuery = std::chrono::steady_clock::now();
    }

    std::string statusFields() {
        bool stale = false;
        {
            std::lock_guard<std::mutex> lk(outputMutex);
            stale = std::chrono::steady_clock::now() - lastSinkQuery > std::chrono::seconds(1);
        }
        if (stale) refreshSinks();

        char buf[220];
        if (playerExclusive()) {
            std::snprintf(buf, sizeof(buf),
                          "\"platform\":\"macos\",\"dspActive\":true,\"sr\":%u,\"gr\":%.2f,\"source\":\"Core Audio (hog mode)\"",
                          playerDsp.sampleRate(), playerDsp.gainReductionDb());
        } else {
            const bool own = playerOwnChain();
            std::snprintf(buf, sizeof(buf), "\"platform\":\"macos\",\"dspActive\":%s,\"sr\":%u,\"gr\":%.2f",
                          own || engine.processing() ? "true" : "false", own ? playerDsp.sampleRate() : engine.sampleRate(),
                          own ? playerDsp.gainReductionDb() : engine.chain.gainReductionDb());
        }

        std::string s = buf;
        const std::string src = engine.sourceName();
        if (!playerExclusive()) s += ",\"source\":\"" + jsonEscape(src.empty() ? "Core Audio" : src) + "\"";
        switch (shownProblem()) {
        case mac::Problem::Permission: s += ",\"problem\":\"permission\""; break;
        case mac::Problem::NoSource: s += ",\"problem\":\"nosource\""; break;
        case mac::Problem::Device: s += ",\"problem\":\"device\""; break;
        case mac::Problem::None: break;
        }
        bool isBtOutput = false;
        {
            std::lock_guard<std::mutex> lk(outputMutex);
            s += ",\"currentSink\":\"" + jsonEscape(currentSink) + "\",\"outputSinks\":" + sinksJson;
            isBtOutput = (currentSinkKind == "bluetooth");
        }
        {
            float lv = 0.0f;
            bool mu = false;
            if (playerExclusive()) {
                s += ",\"volume\":{\"level\":" + std::to_string(playerDsp.volumeLevel()) + ",\"muted\":" +
                     (playerDsp.volumeMuted() ? "true" : "false") + ",\"digital\":true}";
            } else if (engine.outputVolume(lv, mu))
                s += ",\"volume\":{\"level\":" + std::to_string(lv) + ",\"muted\":" + (mu ? "true" : "false") + "}";
        }
        // Jelút és késleltetés: az IO-puffer, a DSP saját késleltetése, terhelés, bitpontosság
        ParamData p = paramGate.effective();
        bool multiAlters = false;
        {
            std::lock_guard<std::mutex> lk(multiMutex);
            multiAlters = multiout::altersSignal(liveMulti(), [](const ParamData& z) { return AetherChain::modifiesSignal(z); });
        }
        const double sr = std::max<uint32_t>(1, engine.sampleRate());
        const uint32_t q = engine.bufferFrames();
        const size_t eqLat = p.has(kFlagEq) ? engine.chain.eqLatencySamples() : 0;
        const size_t limLat = p.has(kFlagLimiter) ? engine.chain.limiterLatencySamples() : 0;
        const size_t convLat = p.has(kFlagConvolver) && q ? engine.chain.convolverLatencySamples() : 0;
        // A teljes DSP-késleltetés (a Loudness, a mélyvágás és a mono FIR-je is); az eqLat / limLat / convLat mezők maradnak
        const double dspMs = 1000.0 * static_cast<double>(engine.chain.dspLatencySamples(q)) / sr, bufMs = 1000.0 * q / sr;
        int reqBuf = 0;
        { std::lock_guard<std::mutex> lk(audioMutex); reqBuf = audioOpts.bufferFrames; }
        const bool hog = playerExclusive() && playerHog;
        player::FilePlayer::DirectOutput direct = hog ? playerHog->directOutput() : player::FilePlayer::DirectOutput{};
        direct.volumeTouches = playerDsp.volumeTouches();
        const bool playerIntact = filePlayer.samplesIntact(hog ? &direct : nullptr);
        char pb[512];
        std::snprintf(pb, sizeof(pb),
                      ",\"path\":{\"quantum\":%u,\"bufReq\":%d,\"bufMs\":%.2f,\"eqLat\":%zu,\"limLat\":%zu,\"convLat\":%zu,"
                      "\"dspMs\":%.2f,\"totalMs\":%.1f,\"load\":%.1f,\"peak\":%.1f,\"overruns\":%u,\"transparent\":%s,"
                      "\"keepAwake\":false,\"playerRate\":%u,\"playerGain\":%.2f}",
                      q, reqBuf, bufMs, eqLat, limLat, convLat, dspMs, 2.0 * bufMs + dspMs, 100.0 * engine.dspLoad(),
                      100.0 * engine.takeDspPeak(), engine.overruns(),
                      // Bluetooth-kimeneten nem bitpontos (tömörített codec), ezért isBtOutput esetén false; a lánc mellett a
                      // lejátszó mintái is számítanak (dekóder, ReplayGain, kizárólagos módban a hangkártya formátuma)
                      !isBtOutput && !engine.chain.modifiesSignalHere(p) && !multiAlters && playerIntact ? "true" : "false",
                      filePlayer.streamRate(), filePlayer.hasTrack() ? filePlayer.currentGainDb() : 0.0f);
        const bool uActive = filePlayer.isUpsampleActive();
        const uint32_t uSrc = filePlayer.upsampleSrcRate();
        const uint32_t uTgt = filePlayer.upsampleTargetRate();
        const uint32_t uActual = playerOwnChain() ? playerDsp.sampleRate() : engine.sampleRate();
        const bool uResampleWarn = uActive && uActual > 0 && uTgt > 0 && uActual != uTgt;
        const std::string uReason = filePlayer.upsampleReason();
        char ubuf[384];
        std::snprintf(ubuf, sizeof(ubuf),
                      ",\"upsample\":{\"active\":%s,\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                      "\"resampleWarning\":%s,\"reason\":\"%s\",\"clippedSamples\":%llu,"
                      "\"processedFrames\":%llu,\"delayMs\":%.2f}",
                      uActive ? "true" : "false", uSrc, uTgt, uActual,
                      uResampleWarn ? "true" : "false", uReason.c_str(),
                      static_cast<unsigned long long>(filePlayer.upsampleClippedSamples()),
                      static_cast<unsigned long long>(filePlayer.upsampleProcessedFrames()),
                      filePlayer.upsampleDelayMs());
        const bool lActive = engine.liveUpsampleActive();
        const auto lSt = lActive ? engine.liveUpsampleStatus() : livebridge::BridgeStatus{};
        const char* lConv = lActive ? audioopt::upsampleConverterCode(lSt.engineType) : "none";
        const std::string lReason = engine.liveUpsampleReason();
        char lbuf[384];
        std::snprintf(lbuf, sizeof(lbuf),
                      ",\"liveUpsample\":{\"active\":%s,\"ownEngine\":%s,\"engine\":%d,"
                      "\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                      "\"latencyMs\":%.1f,\"driftPpm\":%.1f,\"underruns\":%llu,"
                      "\"reason\":\"%s\",\"converter\":\"%s\"},\"liveOutputMs\":%.1f",
                      lActive ? "true" : "false", lActive ? "true" : "false",
                      lActive ? lSt.engineType : 0,
                      lActive ? lSt.srcRate : 0u,
                      lActive ? lSt.dstRate : 0u,
                      engine.sampleRate(),
                      // az átlag, amelyet a böngészőbővítmény is kap (avDelayTick); addig a pillanatnyi
                      !lActive ? 0.0 : avBridgeMs.load(std::memory_order_relaxed) > 0.0 ? avBridgeMs.load(std::memory_order_relaxed) : lSt.latencyMs,
                      lActive ? lSt.driftPpm : 0.0,
                      static_cast<unsigned long long>(lActive ? lSt.underruns : 0),
                      jsonEscape(lReason).c_str(), lConv, 2.0 * bufMs);   // egy be- és egy kimeneti puffer
        const bool dspBypassed = engine.chain.dspBypassedForRate() || filePlayer.streamRate() > audioopt::kMaxDspRate;
        // Terhelés-tanácsadó (1m): a figyelő json()-ja csak olvas, az állapot a saját ütemén lép (a régi mezők és az új
        // `loadAdvisor` mezők; a célráta a forrásolvasó tényeiből jön)
        std::string loadJson;
        if (loadWatcher && advisor)
            loadJson = loadWatcher->json(ov::LegacyLive{ filePlayer.underruns(), dspBypassed, filePlayer.upsampleThreadsInUse(),
                                                         filePlayer.dedicatedCoreApplied() },
                                         advisor->appliedJson());
        // A szám betöltése a memóriába (állapot, a kimaradás oka), és a mód tényleges hatása
        return s + pb + ubuf + lbuf + loadJson + ",\"preload\":" + filePlayer.preloadJson() + ",\"quiet\":" + quiet.json();
    }

    /**
     * Túlterhelés-figyelő (1m): a figyelő forrásolvasója (a figyelő szálán, másodpercenként). A motor zárait egyenként,
     * röviden veszi fel, és nem várakozó olvasókat hív; a hangszálat nem érinti.
     *   - T3 (elkésett periódus): a motor IOProc-ja (faliórával) és a Core Audio túlterhelés-jelzése az aggregált
     *     eszközön (mac_engine.hpp, lateAudioPeriods), valamint a lejátszó render-visszahívása, ha ott fut a saját lánca.
     *   - dspCpu: [0] a motor IOProc-ja (rendszerhang és zónák lánca), [1] a lejátszó render-szála, amikor a saját lánca
     *     ott fut (kizárólagos mód, vagy megosztott mód rendszerhang-tapnél). Lánc nélkül (BlackHole mód) a megosztott
     *     lejátszó csak átadja a mintákat, azt nem mérjük, mint Linuxon a PipeWire-kimenetét sem.
     *   - NINCS MEGVALÓSÍTVA: outputNotOurs és bridgeSilentIdle (macOS-en nincs forrásuk; hamis marad), és a kizárólagos
     *     kimenet (hog mode) eszközén nem figyeljük a Core Audio túlterhelés-jelzését (csak a render-idő számít).
     */
    ov::WatchSample loadSample() {
        ov::WatchSample w;
        audioopt::AudioOptions o;
        { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; }
        ParamData p = paramGate.effective();
        bool zonesOn = false;
        { std::lock_guard<std::mutex> lk(multiMutex); zonesOn = multiState.enabled; }
        const bool liveOn = engine.liveUpsampleActive();
        const livebridge::BridgeStatus bst = liveOn ? engine.liveUpsampleStatus() : livebridge::BridgeStatus{};
        const bool bridgeOn = liveOn && bst.active;
        const bool exclusive = playerExclusive();
        const bool ownChain = playerOwnChain();
        // A lánc mintavétele ott, ahol szól: a lejátszó saját lánca, ha az fut, egyébként a motoré
        const uint32_t chainRate = ownChain ? playerDsp.sampleRate() : engine.sampleRate();

        // Tünetek (T1–T4) és szálankénti mérők; a dsp és a helper két forrása külön marad (a figyelő a nagyobbikat veszi)
        w.symptoms.playerUnderruns = filePlayer.playerUnderruns();
        w.symptoms.setBridge(engine.liveBridgeLoadCounters());
        w.symptoms.lateAudioPeriods = engine.lateAudioPeriods() + filePlayer.outputLateAudioPeriods();
        w.symptoms.helperStops = engine.chain.helperStops() + engine.zoneHelperStops() + playerDsp.helperStops();
        w.decoderCpu = filePlayer.decoderPairCpuSnapshot();
        w.bridgeCpu = engine.liveBridgeCpuSnapshot();
        w.dspCpu[0] = engine.dspCpuSnapshot();
        w.dspCpu[1] = filePlayer.outputDspCpuSnapshot();
        w.helperCpu[0] = engine.chain.helperCpuSnapshot();
        w.helperCpu[1] = playerDsp.helperCpuSnapshot();
        w.ctx.playerPlaying = filePlayer.isPlaying();
        w.ctx.helperFallbackActive =
            engine.chain.helperFallbackActive() || engine.zoneHelperFallbackActive() || playerDsp.helperFallbackActive();
        w.ctx.bridgeOutRateHz = bst.dstRate;
        w.bridgePrefilling = bst.active && !bst.prefilled;   // előtöltés alatt (ha jön bemenet) a mérés nem számít

        // A motor futó tényei
        const unsigned usable = ov::usableCores();
        ov::Facts& f = w.facts;
        f.cores = usable;
        const bool uActive = filePlayer.isUpsampleActive();
        const uint32_t uSrc = filePlayer.upsampleSrcRate();
        const uint32_t streamTarget = filePlayer.targetRateInUse();
        const int eng = filePlayer.engineInUse();
        // Két szálra csak a libsoxr-ág bont (UpsampleEngine::init); az FFT-motoroknál a kért 2 szál mellett is 1 fut
        const bool split = eng == 0 && filePlayer.upsampleThreadsInUse() == 2;
        const int workerCore = filePlayer.upsampleWorkerCore();
        f.player.active = uActive && eng >= 0 && uSrc > 0 && streamTarget > uSrc;
        f.player.engine = std::max(eng, 0);
        f.player.precision = filePlayer.precisionInUse();
        f.player.sourceRate = uSrc;
        f.player.targetRate = streamTarget;
        f.player.threadsInUse = split ? 2 : 1;
        f.player.stereo = true;   // a lejátszó felmintavételezője mindig két csatornát kap
        f.player.threadsShareCore = usable <= 1 || (split && workerCore >= 0 && workerCore == filePlayer.dedicatedCoreApplied());
        f.live.active = bridgeOn && bst.srcRate > 0 && bst.dstRate > bst.srcRate;
        f.live.engine = bst.engineType;
        f.live.precision = engine.liveBridgePrecisionInUse();
        f.live.sourceRate = bst.srcRate;
        f.live.targetRate = bst.dstRate;
        f.live.threadsInUse = engine.liveBridgeThreadsInUse();
        f.live.stereo = true;
        f.live.threadsShareCore = usable <= 1;   // a híd szálait senki nem rögzíti magra
        const bool firHelpers = (p.has(kFlagMono) && p.monoMode >= mono::kModeFir) ||
                                (p.subsonicHz > 0 && p.subsonicMode >= mono::kModeFir);
        // A zónák segédszálainak CPU-idejét nem mérjük: bekapcsolt zónáknál a „futhat segédszál” óvatos feltevés marad
        f.helpersRunning = zonesOn || p.has(kFlagConvolver) || firHelpers;
        f.dspModulesActive = engine.chain.modifiesSignalHere(p);   // zóna módban a tiltott fázissimítás nem számít
        f.outputRate = chainRate;
        // A fokozat ugyanúgy, ahogy a state.quality adja: a mentett mezők ÉS a felmintavételezési szűrő egyezése
        int32_t tier = liveq::matchTierParams(p);
        if (!liveq::matchesUpsample(o, tier)) tier = liveq::kTierNone;
        f.tier = static_cast<ov::Tier>(tier);
        f.localFile = filePlayer.audibleIsPlainFile();
        f.engineSetting = o.upsampleEngine;
        f.maxRateSetting = o.upsampleMaxRate;
        f.applyBusy = advisor && advisor->busy();
        f.preloadOn = o.preload;
        f.advisorEnabled = o.loadAdvisor;
        f.upsampleOn = o.upsampleRule != audioopt::UpsampleRule::Off;
        f.systemAudioOn = o.upsampleSystemAudio;
        f.upsampleThreadsSetting = o.upsampleThreads;
        f.precisionSetting = o.upsamplePrecision;
        f.legacyCurrentTarget = uActive ? filePlayer.upsampleTargetRate() : uSrc;
        // Elengedett kimenetű lejátszó: macOS-en nincs releaseOutput() (a kimenetet senki nem veszi át), ezért ez itt csak
        // védőkorlát; a szüneteltetett vagy véget ért szám a beállításért újranyitható (FilePlayer::reopenForSettings)
        ov::dropReleasedPlayer(f, filePlayer.outputReleased());
        // K3: macOS-en a `live_off` és az `upsample_off` nem állítja le a hangzás-láncot. A motor IOProc-ja (mac_engine.mm,
        // process()) a felmintavételező híd nélkül is a forrásból olvas, és a láncon (chain / multi.process) vezeti át;
        // a kizárólagos lejátszó lánca a render-visszahívásban az átalakítótól függetlenül fut. Ezért itt nincs
        // keepEqChain(), és a vezérlő második védvonala sincs bekapcsolva (AdvisorHooks::keepEqChain hamis).

        // Beállási kulcs: ha bármelyik eleme változik, a következő másodpercek mérése nem számít
        ov::SettleKey& k = w.settleKey;
        k.playerEpoch = filePlayer.settleEpoch();
        k.streamRate = streamTarget;
        k.exclusive = exclusive;
        k.bridgeOn = bst.active;
        k.bridgeSrcRate = bst.srcRate;
        k.bridgeDstRate = bst.dstRate;
        k.bridgeEngine = bst.engineType;
        k.graphRate = chainRate;
        k.outputDevice = std::hash<std::string>{}(engine.activeOutputUid());
        // A segédszálas modulok újraépülése (új IR, a FIR-módok és a határfrekvenciák, az IO-puffer), és a motor
        // újraépítése (eszköz- vagy rátaváltás, #116 újrapróba; Engine::buildEpoch): az áttűnés alatti másodpercek nem
        // megbízhatók
        uint64_t ce = loadChainEpoch.load(std::memory_order_relaxed);
        const auto mix = [&ce](uint64_t v) { ce = (ce ^ v) * 1099511628211ull; };
        mix(p.has(kFlagConvolver) ? 1u : 0u);
        mix(p.has(kFlagMono) ? 1u : 0u);
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.monoMode)));
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.subsonicHz)));
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.subsonicMode)));
        mix(static_cast<uint64_t>(std::lround(static_cast<double>(p.monoFreqHz) * 10.0)));
        mix(engine.bufferFrames());
        mix(engine.buildEpoch());
        mix(ownChain ? 1u : 0u);
        k.chainEpoch = ce;
        return w;
    }

    /**
     * A hangopciók élesítése és mentése; az audioMutex alatt hívandó. A kliens set_audio_opts üzenete és a
     * terhelés-tanácsadó (1m) közös útja.
     */
    void commitAudioLocked(const audioopt::AudioOptions& o) {
        audioOpts = o;
        health.setEnabled(o.errorReports);
        reportService.setEnabled(o.errorReports);
        engine.setBufferFrames(static_cast<uint32_t>(o.bufferFrames));
        engine.setLiveUpsampleOptions(o);
        liveCap.setPolicy(steadyMs(), o.liveCapMode, o.liveCapApps);
        filePlayer.setReplayGain(o.replayGain, o.rgPreampDb, o.rgPreventClip);
        filePlayer.setPreload(o.preload || o.quietPlayback);   // a mód a RAM-lejátszást is kéri, a saját kapcsoló állása marad
        quiet.setEnabled(o.quietPlayback);
        filePlayer.setUpsampleOptions(o);
        if (upnpService) upnpService->apply(o.upnp, o.upnpName, o.upnpFixedVolume, o.upnpAllow);
        if (playerSel && playerSel->wantExclusive() != o.exclusive) {
            playerSel->setExclusive(o.exclusive);   // a következő számtól
            std::cout << "[Lejátszó] Core Audio kizárólagos kimenet (hog mode): " << (o.exclusive ? "be" : "ki")
                      << " (a következő számtól).\n";
        }
        if (!linux_store::saveAudioOptions(audioopt::toJson(o))) std::cerr << "[Hangkimenet] Figyelem: az audio.json nem írható.\n";
    }

    void setOutput(const std::string& target) {
        const std::string uid = target == "default" ? std::string() : target;
        if (!uid.empty()) {
            bool known = false;
            for (const auto& d : engine.outputDevices()) known = known || d.uid == uid;
            if (!known) {
                std::cerr << "[Core Audio] A kért kimenet nem található.\n";
                return;
            }
        }
        {
            std::lock_guard<std::mutex> lk(outputMutex);
            selectedOutput = uid;
            lastSinkQuery = {};
        }
        engine.setOutput(uid);
        if (!linux_store::saveOutputSink(uid)) std::cerr << "[Beállítások] Figyelem: az output_sink.txt nem írható.\n";
    }

    /**
     * A böngészőbővítménynek: mennyivel később szól a programok hangja (av_delay_export.hpp). A fő szál hívja másodpercenként.
     * A saját utunk a tap mögött: egy bemeneti és egy kimeneti puffer, a lánc, és ha fut, a felmintavételező híd. Az eszköz
     * késését a böngésző tap mellett maga is ismeri. NINCS MEGVALÓSÍTVA: BlackHole módban a böngésző csak a BlackHole-t
     * látja, a valódi eszköz (például Bluetooth) késése itt hiányzik a számból.
     */
    void avDelayTick() {
        std::optional<int> ms;
        if (!engine.processing()) {
            avBridge.reset();
            ms = 0;
        } else {
            const double sr = std::max<uint32_t>(1, engine.sampleRate());
            const uint32_t q = engine.bufferFrames();
            avdelay::Path p{ engine.chain.audibleDelayMs(q), 0.0, 2000.0 * q / sr };
            {
                std::lock_guard<std::mutex> lk(multiMutex);
                if (multiState.enabled) p.chainMs += multiState.outputs[0].delayMs + (xguard::crossoverLive(multiState) ? 1000.0 * q / sr : 0.0);
            }
            bool known = true;
            if (engine.liveUpsampleActive()) {
                const auto st = engine.liveUpsampleStatus();
                if (st.prefilled) avBridge.add(st.latencyMs, st.delayEpoch);
                p.bridgeMs = avBridge.ms();
                avBridgeMs.store(p.bridgeMs, std::memory_order_relaxed);
                known = st.prefilled && p.bridgeMs > 0.0;
            } else {
                avBridge.reset();
                avBridgeMs.store(0.0, std::memory_order_relaxed);
            }
            if (known) ms = avdelay::totalMs(p);
        }
        avDelay.update(ms, std::chrono::steady_clock::now());
    }
    pw_latency::BridgeAverage avBridge;   // csak a fő szál
    std::atomic<double> avBridgeMs{0.0};  // a híd átlagos késése az állapot-JSON-nak (0: még nincs)
    avdelay::RunLock avRunning{ linux_store::configDir(true) };   // a segédprogram ebből tudja, hogy fut az Aqulify
    avdelay::Publisher avDelay{ [](const std::string& s) {
        return linux_store::writeAtomic(linux_store::configDir(true) + "/av-delay.txt", std::vector<char>(s.begin(), s.end()));
    } };

    void saveTick() {
        ParamData snapshot;
        {
            std::lock_guard<std::mutex> lk(paramMutex);
            if (!dirty || std::chrono::steady_clock::now() - lastChange < std::chrono::milliseconds(600)) return;
            dirty = false;
            snapshot = current;
        }
        if (!linux_store::saveParams(snapshot))
            std::cerr << "[Beállítások] Figyelem: a " << linux_store::configDir(false) << "/params.bin nem írható.\n";
    }

    void saveMultiTick() {
        if (!multiDirty.exchange(false)) return;
        std::lock_guard<std::mutex> lk(multiMutex);
        if (!linux_store::saveMultiOut(multiState, multiTargets)) std::cerr << "[Több kimenet] Figyelem: a multiout.bin nem írható.\n";
    }
};

} // namespace

// ======================================================================== alkalmazás

@interface AppDelegate : NSObject <NSApplicationDelegate, NSMenuDelegate, NSWindowDelegate, WKUIDelegate,
                                   WKNavigationDelegate, WKScriptMessageHandler, WKScriptMessageHandlerWithReply>
@end

@implementation AppDelegate {
    std::unique_ptr<Core> core_;
    NSStatusItem* statusItem_;
    NSWindow* window_;
    WKWebView* web_;
    AqVideoView* video_;   // csak ha a videófolyamat az alkalmazásban van (Core::videoBuiltIn)
    aq_window_close::Controller close_;   // ablak bezárása: a felület kérdez, és a válaszára zár
    aq_window_fullscreen::Controller fullscreen_;   // a felület teljes képernyős nézete és a zöld gomb közös állapota
    id<NSObject> displayAwake_;                     // lejátszás közben, teljes képernyőn ébren tartott kijelző
    NSTimer* saveTimer_;
    dispatch_source_t liveSourceTimer_;
    dispatch_source_t termSource_;
    dispatch_source_t intSource_;
}

- (void)applicationDidFinishLaunching:(NSNotification*)note {
    // Beépített hibajelentés: a diagnosztikai mappa és a napló tükre (a jelentés utolsó sorai ebből), a lehető
    // legkorábban. A beállítás (errorReports, audio.json) az indításkori visszaállítástól független: kikapcsolva csak
    // az előző futás naplója marad.
    const std::string diagDir = linux_store::configDir(true) + "/diag";
    {
        bool errorReportsSaved = false;
        json::Value v;
        const std::string doc = linux_store::loadAudioOptions();
        if (!doc.empty() && json::parse(doc, v)) errorReportsSaved = audioopt::fromJson(v).errorReports;
        aq::health::LogTee::install(diagDir + "/engine.log", !errorReportsSaved);
    }
    std::cout << "========================================================\n";
    std::cout << " Aqulify • Fázis & Akusztikai Vízesés – macOS (" AQULIFY_VERSION ")\n";
    std::cout << "========================================================\n";
    aq_i18n::init();
    core_ = std::make_unique<Core>();
    Core* c = core_.get();

    // Indításkori visszaállítás: a mentett részek (lánc, IR, több kimenet, hangkimenet) a restore.json szerint állnak
    // vissza; mód „ask” esetén a felület kérdez, addig az alapállapot marad (a mentett fájlok érintetlenek)
    c->restorePref = startup_restore::parsePref(linux_store::loadRestorePref());
    c->hasChain = linux_store::loadParams(c->savedChain);
    c->hasIr = linux_store::loadIr(c->savedIr);
    c->hasMulti = linux_store::loadMultiOut(c->savedMulti, c->savedTargets);
    if (c->hasMulti) {
        for (int k = 1; k < multiout::kMaxOutputs; ++k)
            linux_store::loadIrFile("zone" + std::to_string(k + 1) + "_ir.bin", c->savedZoneIr[k]);
    }
    {
        const std::string doc = linux_store::loadAudioOptions();
        json::Value v;
        c->hasAudio = !doc.empty() && json::parse(doc, v);
        if (c->hasAudio) c->savedAudio = audioopt::fromJson(v);
        else {
            // Új telepítés (még nincs audio.json): szinkron kimeneti felmintavételezés a beépített lejátszóban. A „Minden
            // hang” alapból ki van kapcsolva, a híd a beállítást a bekapcsoláskor (setAudioOptions) kapja meg.
            c->audioOpts = audioopt::newInstallDefaults();
            c->filePlayer.setUpsampleOptions(c->audioOpts);
        }
        c->audioOpts.errorReports = c->savedAudio.errorReports;           // hozzájárulás: a visszaállítás módjától függetlenül él
        c->audioOpts.errorReportsAsked = c->savedAudio.errorReportsAsked; // első indításkori kérdés állapota
        c->audioOpts.upnp = c->savedAudio.upnp;                           // UPnP: szolgáltatás, mindig visszaáll
        c->audioOpts.upnpName = c->savedAudio.upnpName;
        c->audioOpts.upnpFixedVolume = c->savedAudio.upnpFixedVolume;
        c->audioOpts.upnpAllow = c->savedAudio.upnpAllow;
    }
    c->engine.params.write(c->current);
    c->presetDoc = linux_store::loadPresets();
    c->selectedOutput = linux_store::loadOutputSink();
    if (!c->selectedOutput.empty()) c->engine.setOutput(c->selectedOutput);
    const xguard::StartPlan plan = xguard::planStart(c->restorePref, { c->hasChain || c->hasIr, c->hasMulti, c->hasAudio },
                                                     c->hasMulti && xguard::crossoverLive(c->savedMulti));
    // Hangszóróvédelem: a visszaálló keresztváltó már a hangmotor indulása előtt él, teljes sávú jel előtte sem szól
    if (plan.now.multi && xguard::crossoverLive(c->savedMulti)) c->engine.setMultiOutput(c->savedMulti, c->savedTargets);
    c->engine.start();
    c->media.start();
    c->applyRestoreParts(plan.now);
    c->startCrossover = plan.autoCrossover;
    c->autoCrossover = plan.autoCrossover;
    c->restorePending = plan.ask;
    if (c->restorePending) std::cout << "[Beállítások] Indításkor a felület megkérdezi, mit állítson vissza.\n";

    if (![self startBridge]) {
        NSAlert* a = [NSAlert new];
        a.alertStyle = NSAlertStyleCritical;
        a.messageText = NS(aq_i18n::fmt(Msg::engine_portsBusy, { { "ports", "47810–47814, 8080" } }));
        a.informativeText = T(Msg::engine_portsHint);
        [a runModal];
        [NSApp terminate:nil];
        return;
    }

    // Az őrszál és az állapotfájl a híd indulása után (a híd szála ekkor már jelez)
    {
        aq::health::Config hc;
        hc.dir = diagDir;
        hc.logPath = diagDir + "/engine.log";
        hc.version = AQULIFY_VERSION;
        hc.platform = "macos";
        hc.package = "dmg";
        {
            std::lock_guard<std::mutex> lk(c->audioMutex);
            hc.enabled = c->audioOpts.errorReports;
        }
        hc.crashHandlers = true;
        if (const char* s = std::getenv("AQULIFY_WATCHDOG_SECONDS"); s && std::atof(s) >= 1.0) hc.thresholdSec = std::atof(s);
        for (const auto& n : aq::report::namesFromJson(linux_store::loadRemote())) hc.scrubNames.push_back(n);
        for (const auto& n : aq::report::namesFromJson(linux_store::loadRemoteTargets())) hc.scrubNames.push_back(n);
        if (!c->health.start(hc)) std::cerr << "[Hibajelentés] A diagnosztikai mappa nem írható: " << diagDir << "\n";
        c->reportService.start(hc.dir, hc.logPath, hc.scrubNames, hc.enabled);
        c->reportService.setNamesProvider([] {
            std::vector<std::string> names;
            for (const auto& n : aq::report::namesFromJson(linux_store::loadRemote())) names.push_back(n);
            for (const auto& n : aq::report::namesFromJson(linux_store::loadRemoteTargets())) names.push_back(n);
            return names;
        });
    }
    c->healthTick();

    [self buildMainMenu];
    statusItem_ = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    NSImage* img = nil;
    if (@available(macOS 11.0, *)) img = [NSImage imageWithSystemSymbolName:@"waveform" accessibilityDescription:@"Aqulify"];
    if (img) {
        [img setTemplate:YES];   // (a "template" C++ kulcsszó: pont-szintaxissal nem írható)
        statusItem_.button.image = img;
    } else {
        statusItem_.button.title = @"Aqulify";
    }
    statusItem_.button.toolTip = @"Aqulify";
    NSMenu* menu = [NSMenu new];
    menu.delegate = self;
    menu.autoenablesItems = NO;
    statusItem_.menu = menu;

    c->avDelay.reset();
    saveTimer_ = [NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer*) {
        c->saveTick();
        c->saveMultiTick();
        c->avDelayTick();
        c->healthTick();
    }];

    // Melyik program szól (élő korlát): saját sorban, mert a Core Audio-lekérdezés lassú is lehet
    liveSourceTimer_ = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
                                              dispatch_queue_create("aqulify.live-source", DISPATCH_QUEUE_SERIAL));
    dispatch_source_set_timer(liveSourceTimer_, dispatch_time(DISPATCH_TIME_NOW, 0), DISPATCH_TIME_FOREVER, 50 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(liveSourceTimer_, ^{
        std::vector<livesrc::Source> src;
        const bool needed = c->liveSourceNeeded();
        const bool ok = !needed || mac::Engine::readLiveSources(src);   // kis késésű láncnál nem kérdez
        c->liveCap.tick(Core::steadyMs(), ok, src);
        // Hang mellett sűrűbben; csendben is fél másodpercen belül kell észrevennie a böngészőt
        const uint64_t ms = !needed ? 1000 : src.empty() ? 450 : 250;
        dispatch_source_set_timer(self->liveSourceTimer_, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(ms * NSEC_PER_MSEC)),
                                  DISPATCH_TIME_FOREVER, 50 * NSEC_PER_MSEC);
    });
    dispatch_resume(liveSourceTimer_);

    // killall / kijelentkezés: rendes leállítás (BlackHole módban a rendszer kimenete visszaáll)
    signal(SIGTERM, SIG_IGN);
    signal(SIGINT, SIG_IGN);
    termSource_ = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
    intSource_ = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGINT, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(termSource_, ^{ [NSApp terminate:nil]; });
    dispatch_source_set_event_handler(intSource_, ^{ [NSApp terminate:nil]; });
    dispatch_resume(termSource_);
    dispatch_resume(intSource_);

    // Bejelentkezéskor indítva csak a menüsorban fut; egyébként a felület is megnyílik
    if (![self launchedAsLoginItem]) [self showWindow:nil];
}

- (BOOL)launchedAsLoginItem {
    NSAppleEventDescriptor* ev = NSAppleEventManager.sharedAppleEventManager.currentAppleEvent;
    return ev.eventID == kAEOpenApplication && [ev paramDescriptorForKeyword:keyAEPropData].enumCodeValue == keyAELaunchedAsLogInItem;
}

- (BOOL)startBridge {
    Core* c = core_.get();
    BridgeCallbacks cb;
    cb.liveCap = true;   // a rendszerhang (tap) és a zónák láncán fut a késési korlát (mac_engine.mm)
    cb.liveCapActive = [c]() { return c->liveCap.active(); };
    cb.liveCapStatus = [c]() { return c->liveCap.status(); };
    cb.liveChainDelayMs = [c]() -> std::optional<double> {
        if (!c->engine.processing()) return std::nullopt;
        return c->engine.chain.audibleDelayMs(c->engine.bufferFrames());
    };
    cb.playerLongFilter = true;   // M2: a lejátszó saját lánca (ChainPlayerDsp) a hosszú EQ-szűrővel fut
    cb.pullAudio = [c](float* lr, size_t maxFrames) {
        if (c->playerOwnChain()) return readTapRing(c->playerDsp.tap(), c->playerReadPos, lr, maxFrames);
        return readTapRing(c->engine.visualizerTap, c->readPos, lr, maxFrames);
    };
    cb.changeSource = [c]() -> change::ChangeSource {
        const bool own = c->playerOwnChain();
        if (own ? c->playerDsp.dspBypassed() : c->engine.chain.dspBypassedForRate()) return { nullptr, "rate" };
        return { own ? &c->playerDsp.changeView() : &c->engine.chain.changeView(), "ok" };
    };
    cb.sampleRate = [c]() {
        if (c->playerOwnChain()) return static_cast<double>(c->playerDsp.sampleRate());
        return static_cast<double>(c->engine.sampleRate());
    };

    cb.getParams = [c]() {
        std::lock_guard<std::mutex> lk(c->paramMutex);
        return c->current;
    };
    cb.setParams = [c](const ParamData& p) {
        c->paramGate.update([&](ParamData& user) {
            user = p;
            c->dirty = true;
            c->lastChange = std::chrono::steady_clock::now();
        });
    };
    cb.setMeasureMode = [c](aqulify::room::MeasureBypass mode) {
        c->measuring = mode != aqulify::room::MeasureBypass::Off;
        c->quiet.setMeasuring(c->measuring);
        c->paramGate.setMode(mode);
    };
    cb.irDelayMs = [c](const ParamData& d) { return 1000.0 * c->engine.chain.irDelaySeconds(d); };
    cb.monoRuntime = [c](int zone, const ParamData& w) -> MonoRuntime {
        if (zone > 0) return zone < multiout::kMaxOutputs ? c->engine.zoneChain(zone).monoRuntime(w) : MonoRuntime{};
        if (c->playerOwnChain()) return c->playerDsp.monoRuntime(w);
        return c->engine.chain.monoRuntime(w);
    };
    cb.gainReduction = [c]() {
        if (c->playerOwnChain()) return c->playerDsp.gainReductionDb();
        return c->engine.chain.gainReductionDb();
    };
    cb.bassHarmonics = [c]() {
        return c->playerOwnChain() ? c->playerDsp.bassHarmonicsDb() : c->engine.chain.bassHarmonicsDb();
    };
    cb.compressorLive = [c]() { return c->playerOwnChain() ? c->playerDsp.compressorLive() : c->engine.chain.compressorLive(); };
    cb.harmonicsInput = [c]() { return c->playerOwnChain() ? c->playerDsp.harmonicsInput() : c->engine.chain.harmonicsInput(); };
    cb.setOutputSink = [c](const std::string& target) { c->setOutput(target); };
    // Automatikus profilváltás: a beállítás fájlja és a ténylegesen szóló eszköz (a rendszer kimenetének váltása,
    // az eszköz eltűnése is). A híd szála hívja; legfeljebb 1 s-os gyorsítótár.
    cb.loadAutoProfile = [] { return linux_store::loadAutoProfile(); };
    cb.saveAutoProfile = [](const std::string& doc) { return linux_store::saveAutoProfile(doc); };
    cb.currentOutputDevice = [c]() {
        bool stale = false;
        {
            std::lock_guard<std::mutex> lk(c->outputMutex);
            stale = std::chrono::steady_clock::now() - c->lastSinkQuery > std::chrono::seconds(1);
        }
        if (stale) c->refreshSinks();
        std::lock_guard<std::mutex> lk(c->outputMutex);
        return c->currentOutputDev;
    };
    cb.statusFields = [c]() { return c->statusFields() + c->updater.statusJson(); };
    cb.updateInstall = [c](const std::string& version, std::string& error) { return c->updater.start(version, error); };
    cb.setIr = [c](IrData&& ir) {
        if (!linux_store::saveIr(ir)) std::cerr << "[Konvolver] Figyelem: az IR nem menthető.\n";
        c->playerDsp.submitIr(IrData(ir));
        c->engine.chain.submitIr(std::move(ir));
    };
    cb.getIr = [c]() { return c->engine.chain.irCopy(); };
    cb.irFailed = [c]() { return c->engine.chain.convolverBuildFailed(); };
    cb.loadLibraryIr = linux_store::loadLibraryIr;
    cb.saveLibraryIr = linux_store::saveLibraryIr;
    cb.removeLibraryIr = linux_store::removeLibraryIr;
    cb.getPresets = [c]() {
        std::lock_guard<std::mutex> lk(c->presetMutex);
        return c->presetDoc;
    };
    cb.setPresets = [c](const std::string& doc) {
        std::lock_guard<std::mutex> lk(c->presetMutex);
        c->presetDoc = doc;
        if (!linux_store::savePresets(doc)) std::cerr << "[Profilok] Figyelem: a presets.json nem írható.\n";
    };
    cb.magicDiagJson = [c]() {
        {
            std::lock_guard<std::mutex> lk(c->paramMutex);
            if (!(c->current.has(kFlagMagic) && c->current.magicAmount > 0.0f)) return std::string();
        }
        magic::MagicDiag d;
        const bool ok = c->playerOwnChain() ? c->playerDsp.magicDiag(d) : c->engine.chain.magicDiag(d);
        return ok ? magic::diagToJson(d) : std::string();
    };
    c->playStats.load(linux_store::loadStats());
    if (c->videoBuiltIn) {
        c->videoStore.load(linux_store::loadVideos());
        c->videoSend = [relay = cb.relay](uint64_t client, const std::string& text) { relay->sendTo(client, text); };
        c->playQueue.setVideoOutput(&c->videoCtl);
        cb.videoHost = [c](uint64_t client, const std::string& type, const json::Value& msg) { c->videoCtl.hostMessage(client, type, msg); };
        cb.videoHostGone = [c](uint64_t client) { c->videoCtl.hostGone(client); };
        cb.videoSet = [c](const json::Value& msg, bool remote) { c->videoCtl.set(msg, remote); };
        cb.videoList = [c](uint64_t client) { c->videoCtl.sendList(client); };
        cb.videoStateJson = [c](bool remote, bool guest) { return c->videoCtl.stateJson(remote, guest); };
        cb.videoVersion = [c] { return c->videoCtl.version(); };
        cb.compressorTouched = [c] { c->videoCtl.compressorTouched(); };
        const aq_mac_video::Library lib = aq_mac_video::find();
        std::cout << "[Videó] A libmpv " << (lib.state == aq_mac_video::Library::State::Found ? "megvan (" + lib.source + ")."
                                            : lib.state == aq_mac_video::Library::State::Unsafe ? "nem használható: más is írhatja, vagy rossz helyre mutat."
                                                                                                : "nincs a gépen.") << "\n";
    }
    c->playQueue.restore(linux_store::loadQueue());
    c->playlists.load(linux_store::loadPlaylists());
    c->playQueue.setPlayedCallback([c](const std::string& id) { c->playStats.record(id); });
    c->playlists.seedOnce(library::defaultSmartLists(aq_i18n::code()));
    library::relocalizeDefaultSmartLists(c->playlists, aq_i18n::code());   // korábban más nyelven magolt nevek

    c->musicLibrary.setCacheStorage([] { return linux_store::loadLibraryCache(); },
                                    [](const std::string& doc) {
                                        if (!linux_store::saveLibraryCache(doc))
                                            std::cerr << "[Zenetár] Figyelem: a library-cache.json nem írható.\n";
                                    });
    c->musicLibrary.setRoots(library::startupRoots(linux_store::loadLibrary(), library::MusicLibrary::defaultMusicDir()));

    // „Most szól”: a szüneteltetett / véget ért helyi szám nem takarja el a közben szóló másik lejátszót (pl. TIDAL)
    auto mediaPick = std::make_shared<media::SourcePicker>();
    auto mediaUsePlayer = [c, mediaPick](const media::Info& ext) {
        const media::Info v = c->videoCtl.info();
        c->quiet.setOtherPlaying(ext.playing || v.playing);
        return mediaPick->usePlayer(v.available || c->filePlayer.hasTrack(), v.playing || c->filePlayer.isPlaying(), ext.available, ext.playing);
    };
    cb.mediaJson = [c, mediaUsePlayer]() {
        if (c->streamerTarget && c->streamerTarget->active()) {   // a streamer szól (vagy áll)
            media::Info s = c->playQueue.mediaInfo();
            c->lyricsService.annotate(s);
            return media::toJson(s);
        }
        const media::Info ext = c->media.snapshot();
        if (!mediaUsePlayer(ext)) return media::toJson(ext);
        media::Info m = c->playQueue.mediaInfo();
        if (c->upnpService) c->upnpService->patchInfo(m);
        c->lyricsService.annotate(m);
        return media::toJson(m);
    };
    cb.mediaCommand = [c, mediaUsePlayer](const std::string& action, double value) {
        if (c->streamerTarget && c->streamerTarget->mediaCommand(action, value)) return;
        const media::Info ext = c->media.snapshot();
        // (bezárt ablak után a sor videója várhat: más lejátszó híján a „lejátszás” azt folytatja)
        if (mediaUsePlayer(ext) || (!ext.available && c->playQueue.videoWaiting())) c->playQueue.command(action, value);
        else c->media.command(action == "stop" ? "pause" : action, value);   // más lejátszót csak szüneteltetünk
    };
    cb.mediaArt = [c](const std::string& id, std::string& mime, std::string& bytes, std::string& url) {
        if (c->filePlayer.art(id, mime, bytes)) return true;
        return c->media.art(id, mime, bytes, url);
    };
    cb.mediaLyrics = [c](const std::string& id) { return c->lyricsService.reply(id); };
    cb.playerOpen = [c](const std::string& path, std::string& error) {
        if (!c->filePlayer.open(path, &error)) {
            std::cerr << "[Lejátszó] " << path << ": " << error << "\n";
            return false;
        }
        std::cout << "[Lejátszó] Szól: " << path << "\n";
        return true;
    };
    cb.playerOpenBypass = [c](const std::string& path, std::string& error) {
        return c->filePlayer.open(path, &error, 0, /*bypassUpsample=*/true);
    };
    cb.playerStop = [c] { c->filePlayer.stop(); };
    // Szobamérés: mikrofonfelvétel Core Audióval (room/mic_capture_coreaudio.hpp; az első használatkor a rendszer
    // engedélyt kér – Info.plist: NSMicrophoneUsageDescription)
    cb.makeMicCapture = [] { return aqulify::room::createMicCapture(); };
    cb.micCalDir = [] { return linux_store::configDir(true) + "/mic-cal"; };   // K2: kalibrációtár
    cb.measurementsDir = [] { return linux_store::configDir(true) + "/measurements"; };   // N8: a szobamérések megőrzése
    // Média-hivatkozás (URL) megnyitása a macOS alapértelmezett böngészőjében
    cb.openUrl = [](const std::string& u) -> bool {
        NSString* s = [NSString stringWithUTF8String:u.c_str()];
        if (!s) return false;
        NSURL* url = [NSURL URLWithString:s];
        if (!url) return false;
        dispatch_async(dispatch_get_main_queue(), ^{
            [NSWorkspace.sharedWorkspace openURL:url];
        });
        return true;
    };
    // Van-e alkalmazás a protokollhoz (pl. "tidal"): ha igen, a szolgáltatás hivatkozása abban nyílik meg
    cb.hasUrlHandler = [](const std::string& scheme) -> bool {
        NSString* s = [NSString stringWithFormat:@"%s://", scheme.c_str()];
        NSURL* probe = [NSURL URLWithString:s];
        return probe && [NSWorkspace.sharedWorkspace URLForApplicationToOpenURL:probe] != nil;
    };

    library::attachLibrary(cb, c->musicLibrary, c->playQueue, c->playlists, c->playStats, [](const std::string& doc) {
        if (!linux_store::saveLibrary(doc)) std::cerr << "[Zenetár] Figyelem: a library.json nem írható.\n";
    }, &c->phoneCache, c->videoBuiltIn ? &c->videoStore : nullptr);
    c->marks.load(linux_store::loadMarks());
    library::attachPlayback(cb, c->musicLibrary, c->playQueue, c->marks, c->videoBuiltIn ? &c->videoStore : nullptr);
    c->radioStations.load(linux_store::loadRadio());
    radio::attachRadio(cb, c->radioCtl, c->radioStations);
    // Helyi zene / rádió / UPnP indítása előtt a szóló külső lejátszót (MediaRemote) szüneteltetjük,
    // és megszakítjuk az esetlegesen még csatlakozó internetrádiót, így nem szólhat két zene egymásra.
    c->filePlayer.setBeforePlayCallback([c]() {
        c->radioCtl.cancelPendingIfExternal();
        c->media.pauseIfPlaying();
        c->videoCtl.stopForOther();   // rádió, UPnP, mérőjel: a videó előbb leáll
    });
    // setPlayGate itt nem kell: a film hangja a mi kimenetünkön szól, és a zene a le nem állt filmtől is elveszi (output_turns.hpp)
    cb.loadRemote = [] { return linux_store::loadRemote(); };
    cb.saveRemote = [](const std::string& doc) { return linux_store::saveRemote(doc); };
    cb.localKey = [] { return windowKey(); };
    cb.loadTargets = [] { return linux_store::loadRemoteTargets(); };
    cb.saveTargets = [](const std::string& doc) { return linux_store::saveRemoteTargets(doc); };
    // Ablak bezárása „Bezárás” választással: az alkalmazás kilép (a motor vele áll le, a hang nem változik)
    cb.quitEngine = [] { dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; }); };

    cb.setVolume = [c](double level, int mute) {
        if (c->playerExclusive()) { c->playerDsp.setVolume(level, mute); return; }
        c->engine.setOutputVolume(static_cast<float>(level), mute);
    };
    c->upnpService = std::make_unique<upnp::UpnpService>(c->filePlayer, c->playQueue, cb.setVolume, cb.getVolume);
    cb.selfUpnpUdn = [] { return upnp::UpnpService::udn(); };
    {
        // A UPnP-lejátszó (fent) a helyi hangerőt kapta: a telefonos vezérlő továbbra is a gépet szabályozza
        upnp::target::StreamerService::Config sc;
        sc.selfUdn = [] { return upnp::UpnpService::udn(); };
        c->streamerTarget = std::make_unique<upnp::target::StreamerService>(c->playQueue, c->filePlayer, sc);
        upnp::target::StreamerService* st = c->streamerTarget.get();
        cb.streamerSelect = [st](const std::string& id, const std::string& mode, bool remote) { return st->select(id, mode, remote); };
        cb.streamerTargetJson = [st] { return st->targetJson(); };
        cb.streamerVersion = [st] { return st->version(); };
        cb.streamersFound = [st](const std::vector<streamer::Device>& d) { st->devicesFound(d); };
        cb.streamerSinkJson = [st](const std::string& id) { return st->sinkJson(id); };
        auto localSet = cb.setVolume;
        cb.setVolume = [st, localSet](double level, int mute) {
            if (!st->setVolume(level, mute)) localSet(level, mute);
        };
    }
    {
        std::lock_guard<std::mutex> lk(c->audioMutex);
        c->upnpService->apply(c->audioOpts.upnp, c->audioOpts.upnpName, c->audioOpts.upnpFixedVolume, c->audioOpts.upnpAllow);
    }
    cb.audioOptionsJson = [c]() -> std::string {
        std::lock_guard<std::mutex> lk(c->audioMutex);
        return "{\"opts\":" + audioopt::toJson(c->audioOpts) +
               ",\"caps\":{\"buffer\":true,\"keepAwake\":false,\"rate\":false,\"resample\":false,\"player\":true,\"upsample\":true,\"quietPlayback\":true,"
               "\"systemUpsample\":true,\"exclusive\":true,\"exclusiveKind\":\"hog\",\"upnp\":true}" +
               ",\"upnpState\":" + (c->upnpService ? c->upnpService->statusJson() : std::string("{\"state\":\"off\"}")) + "}";
    };
    cb.setAudioOptions = [c](const json::Value& v) {
        std::lock_guard<std::mutex> lk(c->audioMutex);
        audioopt::AudioOptions o = audioopt::fromJson(v, c->audioOpts);
        Core::pinMacAudioFields(o);
        if (o == c->audioOpts) return;
        c->commitAudioLocked(o);
    };

    // A több kimenet alapja induláskor kikapcsolt; a mentett állapot a visszaállítás (multi rész) után él
    c->applyMulti();
    cb.restoreStatus = [c]() {
        std::lock_guard<std::mutex> lk(c->restoreMutex);
        // Amíg a kérdés nyitva van, a már visszaállt keresztváltó nem választható
        const bool multiAsk = c->hasMulti && !(c->restorePending.load() && c->startCrossover);
        return startup_restore::statusMessage(c->restorePending.load(), c->restorePref, c->hasChain || c->hasIr, multiAsk, c->hasAudio);
    };
    cb.restoreRequest = [c](const std::string& type, const json::Value& msg) {
        std::lock_guard<std::mutex> lk(c->restoreMutex);
        if (type == "restore_choice") {
            const bool restore = msg.get("choice") && msg.get("choice")->stringOr("") == "restore";
            const xguard::ChoicePlan plan = xguard::planChoice(
                restore, startup_restore::partsFromJson(msg.get("parts"), startup_restore::Parts{}), c->startCrossover);
            const startup_restore::Parts want = plan.remember;
            if (c->restorePending.exchange(false)) {
                c->applyRestoreParts(plan.apply);
                // „Alapállapot”: a kérdés nélkül visszaállt keresztváltó is lekapcsol (ha azóta nem módosították); a mentése marad
                if (plan.dropCrossover) {
                    {
                        std::lock_guard<std::mutex> mlk(c->multiMutex);
                        if (c->autoCrossover.exchange(false)) {
                            c->multiState = multiout::MultiConfig{};
                            c->multiTargets = {};
                            for (int k = 1; k < multiout::kMaxOutputs; ++k)
                                if (!c->savedZoneIr[k].empty()) c->engine.zoneChain(k).submitIr(IrData{});
                            c->applyMulti();
                            c->multiDirty = false;
                        }
                    }
                    c->syncExclusiveGuard();
                }
            }
            const json::Value* rem = msg.get("remember");
            if (rem && rem->type == json::Value::Type::Bool && rem->b) {
                c->restorePref.parts = want;
                c->restorePref.mode = startup_restore::anyPart(want) ? startup_restore::Mode::Always : startup_restore::Mode::Never;
                if (!linux_store::saveRestorePref(startup_restore::serializePref(c->restorePref)))
                    std::cerr << "[Beállítások] Figyelem: a restore.json nem írható.\n";
            }
        } else if (type == "restore_mode") {
            if (const json::Value* m = msg.get("mode"); m && m->type == json::Value::Type::String)
                c->restorePref.mode = startup_restore::modeFromName(m->str);
            c->restorePref.parts = startup_restore::partsFromJson(msg.get("parts"), c->restorePref.parts);
            if (!linux_store::saveRestorePref(startup_restore::serializePref(c->restorePref)))
                std::cerr << "[Beállítások] Figyelem: a restore.json nem írható.\n";
        }
    };
    cb.setMultiOut = [c](const multiout::MultiConfig& in, const std::array<std::string, 3>& sinks) {
        const auto devices = c->engine.outputDevices();
        std::unique_lock<std::mutex> lk(c->multiMutex);
        c->autoCrossover = false;
        multiout::MultiConfig cfg = in;
        for (int k = 1; k < multiout::kMaxOutputs; ++k) cfg.outputs[k].chain = c->multiState.outputs[k].chain;
        multiout::sanitize(cfg);
        for (int k = 0; k < 3; ++k) {
            bool known = false;
            for (const auto& d : devices) known = known || (!sinks[k].empty() && d.uid == sinks[k]);
            if (!sinks[k].empty() && !known) std::cerr << "[Több kimenet] Ismeretlen eszköz, kihagyva: " << sinks[k] << "\n";
            c->multiTargets[k] = known ? sinks[k] : std::string();
        }
        c->multiState = cfg;
        c->applyMulti();
        c->multiDirty = true;
        // A keresztváltó fő kimenetének eszköze a következő indításkor is ugyanaz legyen (mint Linuxon)
        if (xguard::crossoverLive(cfg) && linux_store::loadOutputSink().empty()) {
            const std::string main = c->engine.activeOutputUid();
            const bool zone = std::find(c->multiTargets.begin(), c->multiTargets.end(), main) != c->multiTargets.end();
            if (!main.empty() && !zone && !linux_store::saveOutputSink(main))
                std::cerr << "[Beállítások] Figyelem: az output_sink.txt nem írható.\n";
        }
        lk.unlock();
        c->syncExclusiveGuard();
    };
    cb.multiOutStatus = [c]() -> std::string {
        std::string sinks = "[";
        bool first = true;
        for (const auto& d : c->engine.outputDevices()) {
            if (!first) sinks += ",";
            first = false;
            sinks += "{\"id\":\"" + jsonEscape(d.uid) + "\",\"name\":\"" + jsonEscape(d.uid) + "\",\"kind\":\"" + d.kind +
                     "\",\"desc\":\"" + jsonEscape(d.name) + "\",\"label\":\"" + jsonEscape(d.name) + "\"}";
        }
        sinks += "]";
        std::lock_guard<std::mutex> lk(c->multiMutex);
        const auto& m = c->multiState;
        std::string s = "{\"enabled\":" + std::string(m.enabled ? "true" : "false") + ",\"mode\":\"" +
                        (m.mode == multiout::Mode::Crossover ? "crossover" : "zones") + "\",\"slope\":" + std::to_string(m.slopeDbPerOct) +
                        ",\"crossovers\":[";
        for (int j = 0; j < m.numCrossovers; ++j) s += (j ? "," : "") + std::to_string(m.crossoverHz[j]);
        s += "],\"outputs\":[";
        for (int k = 0; k < m.numOutputs; ++k) {
            const auto& o = m.outputs[k];
            if (k) s += ",";
            s += "{\"sink\":\"" + jsonEscape(k == 0 ? std::string() : c->multiTargets[k - 1]) + "\",\"band\":" + std::to_string(o.band) +
                 ",\"gain\":" + std::to_string(o.gainDb) + ",\"delay\":" + std::to_string(o.delayMs) + ",\"invert\":" +
                 (o.invert ? "true" : "false") + ",\"enabled\":" + (o.enabled ? "true" : "false") +
                 ",\"way\":" + multiout::wayEqToJson(o.way) + "}";
        }
        const double curSr = std::max(1.0, static_cast<double>(c->engine.sampleRate()));
        return s + "],\"zones\":" + c->engine.multiStatusJson() + ",\"response\":" + multiout::multiResponseJson(m, curSr) + ",\"sinks\":" + sinks + "}";
    };
    cb.getMultiOut = [c]() -> multiout::MultiConfig {
        std::lock_guard<std::mutex> lk(c->multiMutex);
        return c->multiState;
    };
    cb.setWayEq = [c](int output, const multiout::WayEq& w) {
        std::lock_guard<std::mutex> lk(c->multiMutex);
        if (output < 0 || output >= c->multiState.numOutputs || output >= multiout::kMaxOutputs) return;
        c->multiState.outputs[output].way = w;
        multiout::sanitize(c->multiState);
        c->applyMulti();
        c->multiDirty = true;
    };
    cb.getZoneParams = [c](int zone) -> ParamData {
        std::lock_guard<std::mutex> lk(c->multiMutex);
        return c->multiState.outputs[std::clamp(zone, 0, multiout::kMaxOutputs - 1)].chain;
    };
    cb.setZoneParams = [c](int zone, const ParamData& p) {
        std::lock_guard<std::mutex> lk(c->multiMutex);
        c->multiState.outputs[std::clamp(zone, 1, multiout::kMaxOutputs - 1)].chain = p;
        c->applyMulti();
        c->multiDirty = true;
    };
    cb.setZoneIr = [c](int zone, IrData&& ir) {
        if (zone < 1 || zone >= multiout::kMaxOutputs) return;
        if (!linux_store::saveIrFile("zone" + std::to_string(zone + 1) + "_ir.bin", ir))
            std::cerr << "[Több kimenet] Figyelem: a zóna IR-je nem menthető.\n";
        c->engine.zoneChain(zone).submitIr(std::move(ir));
    };
    cb.getZoneIr = [c](int zone) -> IrData {
        return (zone < 1 || zone >= multiout::kMaxOutputs) ? IrData{} : c->engine.zoneChain(zone).irCopy();
    };
    cb.getLanguage = [] { return aq_i18n::savedLanguage(); };
    __weak AppDelegate* weakSelf = self;
    cb.setLanguage = [weakSelf, c](const std::string& l) {
        if (aq_i18n::set(l)) {
            if (!aq_i18n::saveLanguage(l)) std::cerr << "[Nyelv] Figyelem: a language.txt nem írható.\n";
            library::relocalizeDefaultSmartLists(c->playlists, aq_i18n::code());
        }
        dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf languageChanged]; });
    };
    // A legújabb kiadás ellenőrzése (6 óránként, a rendszer curl programjával; AQULIFY_NO_UPDATE_CHECK=1: kikapcsolva)
    if (!std::getenv("AQULIFY_NO_UPDATE_CHECK")) {
        c->versionChecker.start(vercheck::fetchWithCurl, AQULIFY_VERSION);
        cb.versionStatus = [c] { return c->versionChecker.statusJson(); };
    }
    cb.errorReportStatus = [c] { return c->reportService.statusJson(); };
    cb.errorReportPreview = [c](const std::string& kind, const std::string& symptom, const std::string& note,
                                std::string& preview, size_t& bytes, bool& configured) {
        c->reportService.buildPreview(kind, symptom, note, preview, bytes, configured);
    };
    cb.errorReportSend = [c](const std::string& kind, const std::string& symptom, const std::string& note,
                             std::function<void(bool, long long, const std::string&)> onDone) {
        c->reportService.sendAsync(kind, symptom, note, [onDone = std::move(onDone)](const aq::report::SendResult& r) {
            if (onDone) onDone(r.ok, r.id, r.error);
        });
    };
    cb.errorReportSave = [c](const std::string& kind, const std::string& symptom, const std::string& note,
                             std::string& filename, std::string& err) {
        return c->reportService.saveReport(kind, symptom, note, filename, err);
    };
    cb.errorReportDismissPrevious = [c] { c->reportService.dismissPrevious(); };
    cb.errorLogRead = [c](int lines, int& outLines) { return c->reportService.readLog(lines, outLines); };

    // ---------------------------------------------------------------------------------------------------------
    // Terhelés-tanácsadó (1m): valódi túlterhelés-érzékelés a macOS-motor forrásaiból (Core::loadSample), és a könnyítő
    // lépések beírása a közös vezérlővel (load_advisor_engine.hpp), ugyanúgy, mint Windowson. A figyelő saját szálon,
    // másodpercenként olvassa a halmozott mérőszámokat; maga semmit nem állít át. Itt, minden visszahívás beállítása
    // UTÁN jön létre, hogy a burkolók a végleges utakat fogják közre.
    //   - K3: macOS-en a `live_off` és az `upsample_off` nem állítja le az EQ-t (Core::loadSample, K3 megjegyzés), ezért
    //     nincs keepEqChain() és második védvonal sem.
    //   - NINCS MEGVALÓSÍTVA: `live_upsample_retry` (macOS-en nincs védőháló a rendszerhang-felmintavételezésre; a
    //     válasz not_offered).
    //   - NINCS MEGVALÓSÍTVA: ébredés utáni külön jelzés (Windowson loadResumeEpoch). macOS-en csak a motor újraépítése
    //     (Engine::buildEpoch) kerül a beállási kulcsba.
    //   - NINCS MEGVALÓSÍTVA (Linux-paritás): beépített lejátszó és rendszerhang-híd nélkül (pl. böngészőből szóló zene,
    //     kikapcsolt „Minden hang”) nincs megfigyelt másodperc, így a motor láncának túlterhelése nem jelez; a Core Audio
    //     túlterhelés-jelzése ilyenkor csak az állapotfájlba (ca_overloads) kerül.
    //   - Élő Mac-próbára vár: kizárólagos (hog mode) lejátszás alatt a motor IOProc-jának késése és CPU-ideje is
    //     beleszámít (téves jelzés kockázata, átnézés A2).
    // ---------------------------------------------------------------------------------------------------------
    c->loadWatcher = std::make_unique<ov::Watcher>([c] { return c->loadSample(); }, load::defaultThresholdPct());
    {
        // A tanácsadó a paramétereket a kliensek útja MELLETT írja (a lenti külső burkolók nélkül): a saját írása nem
        // „külső beállításváltás”, nem oldja fel az állapotot.
        ov::AdvisorHooks h;
        h.readOpts = [c] {
            std::lock_guard<std::mutex> lk(c->audioMutex);
            return c->audioOpts;
        };
        h.readParams = [c] {
            std::lock_guard<std::mutex> lk(c->paramMutex);
            return c->current;
        };
        h.modifyAudio = [c](const std::function<void(audioopt::AudioOptions&)>& edit) {
            std::lock_guard<std::mutex> lk(c->audioMutex);
            audioopt::AudioOptions o = c->audioOpts;
            edit(o);
            Core::pinMacAudioFields(o);
            if (o == c->audioOpts) return false;
            c->commitAudioLocked(o);
            return true;
        };
        h.writeParams = cb.setParams;   // még a lenti burkoló nélkül
        h.announceTier = [c](int32_t tier) { c->engine.setLiveQualityTier(tier); };
        h.reopenForSettings = [c] { c->filePlayer.reopenForSettings(); };
        h.saveDoc = [](const std::string& doc) {
            return linux_store::writeAtomic(linux_store::configDir(true) + "/load_advisor.json",
                                            std::vector<char>(doc.begin(), doc.end()));
        };
        h.loadDoc = [] {
            std::ifstream f(linux_store::configDir(false) + "/load_advisor.json", std::ios::binary);
            if (!f) return std::string();
            std::string doc((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            return doc.size() > 64 * 1024 ? std::string() : doc;   // a pillanatkép néhány száz bájt; a nagyobb hibás
        };
        h.log = [](const std::string& line) { std::cout << line << "\n"; };
        h.keepEqChain = false;   // K3: macOS-en egyik lépés sem állítja le a láncot (lásd fent)
        c->advisor = std::make_unique<ov::AdvisorEngine>(*c->loadWatcher, std::move(h));
    }
    cb.loadAdvisorCommand = [c](const std::string& command, const std::string& idName, const json::Value* to) {
        return c->advisor->command(command, idName, to);
    };
    cb.loadAdvisorPoll = [c] { return c->advisor->poll(); };
    // A kliensek beállító útjai mostantól jelzik a tanácsadónak a külső váltást
    {
        const auto base = cb.setAudioOptions;
        cb.setAudioOptions = [c, base](const json::Value& v) {
            audioopt::AudioOptions before, after;
            { std::lock_guard<std::mutex> lk(c->audioMutex); before = c->audioOpts; }
            base(v);
            { std::lock_guard<std::mutex> lk(c->audioMutex); after = c->audioOpts; }
            c->advisor->externalChange(ov::loadSettingsDiffer(before, after));
        };
    }
    {
        const auto base = cb.setParams;
        cb.setParams = [c, base](const ParamData& p) {
            ParamData before;
            { std::lock_guard<std::mutex> lk(c->paramMutex); before = c->current; }
            base(p);
            c->advisor->externalChange(ov::loadSettingsDiffer(before, p));
        };
    }
    {
        const auto base = cb.setIr;
        cb.setIr = [c, base](IrData&& ir) {
            c->loadChainEpoch.fetch_add(1, std::memory_order_relaxed);
            base(std::move(ir));
            c->loadWatcher->notifyLoadSettingsChanged();   // új impulzusválasz: a konvolver terhe más
        };
    }
    {
        const auto base = cb.setOutputSink;
        cb.setOutputSink = [c, base](const std::string& target) {
            base(target);
            c->loadWatcher->notifyLoadSettingsChanged();   // másik kimeneti eszköz
        };
    }
    {
        const auto base = cb.restoreRequest;
        cb.restoreRequest = [c, base](const std::string& type, const json::Value& msg) {
            base(type, msg);
            if (type == "restore_choice") c->advisor->externalChange(true);   // a mentett beállítások most léptek életbe (vagy nem)
        };
    }
    // Indulás: képességjelző, eseménykezelő, a pillanatkép betöltése. Ha a felület még megkérdezi, mit állítson vissza,
    // az ellenőrzés a válasz után fut (fent, restore_choice).
    c->advisor->attach(c->restorePending.load());

    for (int p : kEnginePorts) {
        auto b = std::make_unique<WebSocketBridge>(p);
        if (b->start(cb)) {
            c->bridge = std::move(b);
            c->broadcast = [relay = cb.relay](const std::string& text) { relay->send(text); };
            c->loadWatcher->start();   // a híd indulása után (a figyelő szála a WebSocket-híd után áll le)
            return YES;
        }
        std::cout << "[Info] A " << p << " port foglalt, a következőt próbálom.\n";
    }
    std::cerr << "[Hiba] Minden kapcsolódási port foglalt; a felület nem tud csatlakozni.\n";
    return NO;
}

/** A felületen választott nyelv: a menüsor menüi és az alapértelmezett kimenet felirata is ezen a nyelven. */
- (void)languageChanged {
    [self buildMainMenu];
    if (!core_) return;
    std::lock_guard<std::mutex> lk(core_->outputMutex);
    core_->lastSinkQuery = {};
}

- (void)applicationWillTerminate:(NSNotification*)note {
    if (!core_) return;
    [saveTimer_ invalidate];
    if (liveSourceTimer_) dispatch_source_cancel(liveSourceTimer_);
    core_->avDelay.reset();
    core_->broadcast = nullptr;
    if (core_->bridge) core_->bridge->stop();
    core_->videoCtl.stop();   // a félbehagyott film helye megmarad
    [video_ close:YES];
    core_->playQueue.setVideoOutput(nullptr);
    if (core_->loadWatcher) core_->loadWatcher->stop();   // a híd után, a lejátszó és a motor leállítása előtt
    core_->streamerTarget.reset();   // a híd után (a visszahívásai már nem futnak); a streamer megáll, a sor visszaáll a gépre
    core_->updater.stop();
    core_->filePlayer.setBeforePlayCallback(nullptr);
    core_->media.stop();
    if (!core_->engine.stop(3.0)) {
        // A motor egy Core Audio-hívásban vár. A lejátszó leállítása is ugyanarra várhatna, ezért a mentés után a folyamat
        // azonnal kilép (a rendszer felszabadítja a tapet). Nem „rendben leállt”: a futás-jel megmarad a hibajelentésnek.
        {
            std::lock_guard<std::mutex> lk(core_->paramMutex);
            if (core_->dirty) linux_store::saveParams(core_->current);
        }
        std::cerr << "[Info] Leállítás: a hangmotor 3 s alatt nem állt le, a program a bevárása nélkül lép ki." << std::endl;
        std::fflush(nullptr);
        _exit(0);
    }
    if (core_->upnpService) core_->upnpService->apply(false, "", false, "");
    core_->filePlayer.stop();
    {
        std::lock_guard<std::mutex> lk(core_->paramMutex);
        if (core_->dirty) linux_store::saveParams(core_->current);
    }
    std::cout << "[Info] Leállítás.\n";
    core_->reportService.stop(); // nem vár hálózati időkorlátra
    core_->health.stopClean();   // a „rendben leállt” jel: a következő indítás nem készít rendellenes-vég jelentést
    // A kereső szála a quiet-et és a lejátszót kérdezi. A legvégén áll le, mert egy épp futó letöltést megvár (legfeljebb 15 s);
    // addigra minden mentve van
    core_->versionChecker.stop();
}

- (BOOL)applicationShouldHandleReopen:(NSApplication*)app hasVisibleWindows:(BOOL)visible {
    [self showWindow:nil];
    return NO;
}

- (void)applicationDidBecomeActive:(NSNotification*)note {
    // Visszatérés a Rendszerbeállításokból: ha közben engedélyt adott, vagy telepítette a BlackHole-t
    if (core_ && core_->engine.problem() != mac::Problem::None) core_->engine.retry();
}

// ------------------------------------------------------------------ menük

- (void)buildMainMenu {
    NSMenu* bar = [NSMenu new];

    NSMenu* app = [NSMenu new];
    [app addItemWithTitle:T(Msg::mac_about) action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:T(Msg::mac_hide) action:@selector(hide:) keyEquivalent:@"h"];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:T(Msg::mac_quit) action:@selector(terminate:) keyEquivalent:@"q"];
    [bar addItemWithTitle:@"Aqulify" action:nil keyEquivalent:@""].submenu = app;

    NSMenu* edit = [[NSMenu alloc] initWithTitle:T(Msg::mac_edit)];
    [edit addItemWithTitle:T(Msg::mac_undo) action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:T(Msg::mac_redo) action:@selector(redo:) keyEquivalent:@"Z"];
    [edit addItem:NSMenuItem.separatorItem];
    [edit addItemWithTitle:T(Msg::mac_cut) action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:T(Msg::mac_copy) action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:T(Msg::mac_paste) action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:T(Msg::mac_selectAll) action:@selector(selectAll:) keyEquivalent:@"a"];
    [bar addItemWithTitle:T(Msg::mac_edit) action:nil keyEquivalent:@""].submenu = edit;

    NSMenu* win = [[NSMenu alloc] initWithTitle:T(Msg::mac_window)];
    [win addItemWithTitle:T(Msg::mac_minimize) action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [win addItemWithTitle:T(Msg::mac_closeWindow) action:@selector(performClose:) keyEquivalent:@"w"];
    [bar addItemWithTitle:T(Msg::mac_window) action:nil keyEquivalent:@""].submenu = win;
    NSApp.windowsMenu = win;

    NSApp.mainMenu = bar;
}

- (NSMenuItem*)addItem:(NSMenu*)menu title:(NSString*)title action:(SEL)action {
    NSMenuItem* it = [menu addItemWithTitle:title action:action keyEquivalent:@""];
    it.target = self;
    return it;
}

/** A menüsor-ikon menüje minden megnyitáskor friss állapottal (és a felületen választott nyelven) épül. */
- (void)menuNeedsUpdate:(NSMenu*)menu {
    [menu removeAllItems];
    Core* c = core_.get();
    if (!c) return;
    const mac::Problem problem = c->shownProblem();
    std::vector<std::string> lines;
    if (c->engine.processing()) {
        lines.push_back(aq_i18n::fmt(Msg::tray_source, { { "src", c->engine.sourceName() } }));
        lines.push_back(aq_i18n::fmt(Msg::mac_output, { { "name", c->engine.activeOutputName() } }));
    } else if (problem == mac::Problem::Permission) {
        lines.push_back(aq_i18n::tr(Msg::mac_statusPermission));
    } else if (problem == mac::Problem::NoSource) {
        lines.push_back(aq_i18n::tr(Msg::mac_statusNoSource));
    } else if (problem == mac::Problem::Device) {
        lines.push_back(aq_i18n::tr(Msg::mac_statusDevice));
    } else {
        lines.push_back(aq_i18n::tr(Msg::mac_statusStarting));
    }
    for (const auto& l : lines) [menu addItemWithTitle:NS(l) action:nil keyEquivalent:@""].enabled = NO;   // állapotsor
    if (problem == mac::Problem::Permission) [self addItem:menu title:T(Msg::mac_openPrivacy) action:@selector(openPrivacy:)];
    if (problem == mac::Problem::NoSource || (problem == mac::Problem::Permission && !c->micPermissionMissing()))
        [self addItem:menu title:T(Msg::mac_getBlackHole) action:@selector(openBlackHole:)];
    [menu addItem:NSMenuItem.separatorItem];

    [self addItem:menu title:T(Msg::tray_open) action:@selector(showWindow:)];
    if (@available(macOS 13.0, *)) {
        NSMenuItem* login = [self addItem:menu title:T(Msg::mac_loginItem) action:@selector(toggleLoginItem:)];
        login.state = SMAppService.mainAppService.status == SMAppServiceStatusEnabled ? NSControlStateValueOn : NSControlStateValueOff;
    }
    [self addItem:menu title:T(Msg::tray_log) action:@selector(openLog:)];
    [menu addItem:NSMenuItem.separatorItem];
    [menu addItemWithTitle:T(Msg::mac_quit) action:@selector(terminate:) keyEquivalent:@"q"].target = NSApp;
}

- (void)openPrivacy:(id)sender {
    NSString* pane = core_ && core_->micPermissionMissing() ? @"Privacy_Microphone" : @"Privacy_AudioCapture";
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:[@"x-apple.systempreferences:com.apple.preference.security?" stringByAppendingString:pane]]];
}

- (void)openBlackHole:(id)sender {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://existential.audio/blackhole/"]];
}

- (void)openLog:(id)sender {
    NSURL* url = [NSURL fileURLWithPath:NS(logPath())];
    if ([NSFileManager.defaultManager fileExistsAtPath:url.path]) [NSWorkspace.sharedWorkspace openURL:url];
}

- (void)toggleLoginItem:(id)sender {
    if (@available(macOS 13.0, *)) {
        SMAppService* s = SMAppService.mainAppService;
        NSError* err = nil;
        if (s.status == SMAppServiceStatusEnabled) {
            [s unregisterAndReturnError:&err];
        } else {
            [s registerAndReturnError:&err];
            if (s.status == SMAppServiceStatusRequiresApproval) [SMAppService openSystemSettingsLoginItems];
        }
        if (err) std::cerr << "[Indítás] A bejelentkezési elem nem állítható: " << err.localizedDescription.UTF8String << "\n";
    }
}

// ------------------------------------------------------------------ ablak

- (NSURL*)guiDirectory {
    NSURL* dir = [NSBundle.mainBundle.resourceURL URLByAppendingPathComponent:@"gui" isDirectory:YES];
    // A régi (4.x) felület megszűnt (2026-12-21): a gui5-öt nyitjuk meg közvetlenül
    if ([NSFileManager.defaultManager fileExistsAtPath:[dir URLByAppendingPathComponent:@"gui5/index.html"].path]) return dir;
    return nil;
}

- (void)showWindow:(id)sender {
    if (!window_ && ![self createWindow]) return;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];   // ablak nyitva: a Dockban is látszik
    [window_ makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (BOOL)createWindow {
    NSURL* dir = [self guiDirectory];
    if (!dir) {
        NSAlert* a = [NSAlert new];
        a.messageText = T(Msg::mac_guiMissing);
        [a runModal];
        return NO;
    }
    const NSRect screen = NSScreen.mainScreen ? NSScreen.mainScreen.visibleFrame : NSMakeRect(0, 0, 1480, 940);
    const CGFloat w = MIN(1480, screen.size.width - 40), h = MIN(940, screen.size.height - 40);
    const NSRect frame = NSMakeRect(NSMidX(screen) - w / 2, NSMidY(screen) - h / 2, w, h);
    window_ = [[NSWindow alloc] initWithContentRect:frame
                                          styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                    NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    window_.title = [NSString stringWithUTF8String:"Aqulify " AQULIFY_VERSION];   // az ablak címsora a verziószámmal
    window_.releasedWhenClosed = NO;
    window_.delegate = self;
    window_.minSize = NSMakeSize(1000, 640);
    // A felület sötét: a címsor is (a rendszertémától függetlenül), betöltés előtt sincs fehér villanás
    window_.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    NSColor* bg = [NSColor colorWithSRGBRed:10 / 255.0 green:15 / 255.0 blue:21 / 255.0 alpha:1.0];
    window_.backgroundColor = bg;
    window_.titlebarAppearsTransparent = YES;
    [window_ setFrameAutosaveName:@"AqulifyMain"];
    window_.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
    fullscreen_ = {};

    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    WKUserContentController* ucc = [WKUserContentController new];
    [ucc addScriptMessageHandler:self name:@"aetherOpenUrl"];
    [ucc addUserScript:[[WKUserScript alloc]
                           initWithSource:@"window.aetherOpenUrl = function (u) { window.webkit.messageHandlers.aetherOpenUrl.postMessage(String(u)); };"
                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                         forMainFrameOnly:YES]];
    // A híd a fájlból betöltött felületet csak a helyi kulccsal fogadja (bridge_key.hpp)
    [ucc addUserScript:[[WKUserScript alloc] initWithSource:[NSString stringWithUTF8String:bridge_key::initScript(windowKey()).c_str()]
                                              injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                           forMainFrameOnly:YES]];
    // A felület témája: a címsor és az ablak háttere követi (aetherTheme: "light" / "dark")
    [ucc addScriptMessageHandler:self name:@"aetherTheme"];
    // Ablak bezárása: a felület kérdez (menüsorra / bezárás), a válasza "tray", "quit" vagy "cancel"
    [ucc addScriptMessageHandler:self name:@"aetherClose"];
    [ucc addUserScript:[[WKUserScript alloc]
                           initWithSource:@"window.aetherCloseAck = function () { window.webkit.messageHandlers.aetherClose.postMessage('ack'); };"
                                           "window.aetherCloseWindow = function (a) { window.webkit.messageHandlers.aetherClose.postMessage(String(a)); };"
                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                         forMainFrameOnly:YES]];
    // Teljes képernyő a felület kérésére, és alatta, lejátszás közben a kijelző ébren tartása (aq_window_fullscreen.hpp)
    [ucc addScriptMessageHandler:self name:@"aetherWindowFullscreen"];
    [ucc addScriptMessageHandler:self name:@"aetherKeepDisplayAwake"];
    [ucc addUserScript:[[WKUserScript alloc]
                           initWithSource:@"window.aetherWindowFullscreen = function (on) { window.webkit.messageHandlers.aetherWindowFullscreen.postMessage(!!on); };"
                                           "window.aetherKeepDisplayAwake = function (on) { window.webkit.messageHandlers.aetherKeepDisplayAwake.postMessage(!!on); };"
                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                         forMainFrameOnly:YES]];
    [ucc addUserScript:[[WKUserScript alloc] initWithSource:[NSString stringWithUTF8String:aq_window_fullscreen::kPageStartJs]
                                              injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                           forMainFrameOnly:YES]];
    close_ = {};
    // A felület hibái a naplóba (az ablakban nincs fejlesztői konzol)
    [ucc addScriptMessageHandler:self name:@"aetherLog"];
    [ucc addUserScript:[[WKUserScript alloc]
                           initWithSource:@"(function () {"
                                           "  var log = function (m) { try { window.webkit.messageHandlers.aetherLog.postMessage(String(m)); } catch (e) {} };"
                                           "  window.addEventListener('error', function (e) {"
                                           "    log(e.message + ' (' + String(e.filename || '').split('/').pop() + ':' + e.lineno + ')'); });"
                                           "  window.addEventListener('unhandledrejection', function (e) {"
                                           "    log('Promise: ' + (e.reason && e.reason.message ? e.reason.message : e.reason)); });"
                                           "})();"
                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                         forMainFrameOnly:YES]];
    // Natív mappa- és hangfájl-választó a Zenei mappák ablakhoz (NSOpenPanel, Promise visszatéréssel)
    [ucc addScriptMessageHandlerWithReply:self contentWorld:WKContentWorld.pageWorld name:@"aetherPickFolder"];
    [ucc addScriptMessageHandlerWithReply:self contentWorld:WKContentWorld.pageWorld name:@"aetherPickAudioFile"];
    [ucc addUserScript:[[WKUserScript alloc]
                           initWithSource:@"window.aetherPickFolder = function () { return window.webkit.messageHandlers.aetherPickFolder.postMessage(null); };"
                                           "window.aetherPickAudioFile = function () { return window.webkit.messageHandlers.aetherPickAudioFile.postMessage(null); };"
                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                         forMainFrameOnly:YES]];
    // Fájlmentés a felületből (grafikon képe, szövegexport): a WKWebView a blob: letöltést nem menti, ezért
    // natív mentési ablak (NSSavePanel). Válasz: "saved", "cancelled" vagy "error".
    [ucc addScriptMessageHandlerWithReply:self contentWorld:WKContentWorld.pageWorld name:@"aetherSaveFile"];
    [ucc addUserScript:[[WKUserScript alloc]
                           initWithSource:@"window.aetherSaveFile = function (n, d) { return window.webkit.messageHandlers.aetherSaveFile.postMessage({ name: String(n), data: String(d) }); };"
                            injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                         forMainFrameOnly:YES]];
    // Film a felület alatt (video_view.h) és a hozzá kellő könyvtár beszerzése
    if (core_->videoBuiltIn) {
        [ucc addScriptMessageHandlerWithReply:self contentWorld:WKContentWorld.pageWorld name:@"aqVideoNative"];
        [ucc addScriptMessageHandlerWithReply:self contentWorld:WKContentWorld.pageWorld name:@"aetherPickVideoFile"];
        [ucc addUserScript:[[WKUserScript alloc]
                               initWithSource:@"window.aqVideoNative = function (r) { return window.webkit.messageHandlers.aqVideoNative.postMessage(JSON.stringify(r))"
                                               "  .then(function (s) { return JSON.parse(s || 'null'); }); };"
                                               "['Info', 'Search', 'Download', 'Cancel'].forEach(function (n) {"
                                               "  window['aqVideoPackage' + n] = function () { return window.aqVideoNative({ op: 'pkg:' + n.toLowerCase() }); }; });"
                                               "window.aetherPickVideoFile = function () { return window.webkit.messageHandlers.aetherPickVideoFile.postMessage(null); };"
                                injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                             forMainFrameOnly:YES]];
    }
    cfg.userContentController = ucc;
    web_ = [[WKWebView alloc] initWithFrame:window_.contentView.bounds configuration:cfg];
    web_.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    web_.UIDelegate = self;
    web_.navigationDelegate = self;
    @try {
        [web_ setValue:@NO forKey:@"drawsBackground"];
    } @catch (NSException*) {
    }
    if (@available(macOS 12.0, *)) web_.underPageBackgroundColor = bg;
    if (core_->videoBuiltIn) {   // a kép a felület alatt: külön nézet, felül a webes nézet
        NSView* both = [[NSView alloc] initWithFrame:window_.contentView.bounds];
        both.wantsLayer = YES;
        NSView* film = [[NSView alloc] initWithFrame:both.bounds];
        film.wantsLayer = YES;
        film.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [both addSubview:film];
        [both addSubview:web_];
        window_.contentView = both;
        __weak WKWebView* page = web_;
        video_ = [[AqVideoView alloc] initWithContainer:film output:&core_->filmOutput emit:^(NSString* json) {
            [page evaluateJavaScript:[NSString stringWithFormat:@"window.aqVideoEvent && window.aqVideoEvent(%@)", json] completionHandler:nil];
        }];
    } else {
        window_.contentView = web_;
    }
    // Az olvasási jog a teljes gui mappára szól: a gui5 a közös fájlokat (../gui_i18n.js stb.) onnan tölti be
    [web_ loadFileURL:[dir URLByAppendingPathComponent:@"gui5/index.html"] allowingReadAccessToURL:dir];
    return YES;
}

/** Takart ablakban a felület nem rajzolja a vízesést (aqSetOccluded); a rendszer jelzi a takarás változását. */
- (void)windowDidChangeOcclusionState:(NSNotification*)note {
    if (note.object != window_ || !web_) return;
    const BOOL visible = (window_.occlusionState & NSWindowOcclusionStateVisible) != 0;
    [web_ evaluateJavaScript:(visible ? @"window.aqSetOccluded && window.aqSetOccluded(false)"
                                      : @"window.aqSetOccluded && window.aqSetOccluded(true)")
           completionHandler:nil];
}

// Teljes képernyő: a rendszer saját váltása (toggleFullScreen:), nem keret nélküli ablak. Így a zöld gomb, az Esc, a
// menüsor és a Dock elrejtése, a kijelzőkivágás és a korábbi keret visszaállítása is a rendszer dolga.
- (int64_t)nowMs {
    return (int64_t)(NSProcessInfo.processInfo.systemUptime * 1000.0);
}

- (void)applyFullscreen:(aq_window_fullscreen::Step)step {
    if (step.command >= 0 && window_) {
        const BOOL isFull = (window_.styleMask & NSWindowStyleMaskFullScreen) != 0;
        if (isFull != (step.command == 1)) [window_ toggleFullScreen:nil];
    }
    if (step.notifyExit && web_)
        [web_ evaluateJavaScript:[NSString stringWithUTF8String:aq_window_fullscreen::kExitEventJs] completionHandler:nil];
    const bool awake = fullscreen_.displayAwake();
    if (awake && !displayAwake_) {
        displayAwake_ = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityIdleDisplaySleepDisabled
                                                                     reason:@"Aqulify: playback in full screen"];
    } else if (!awake && displayAwake_) {
        [NSProcessInfo.processInfo endActivity:displayAwake_];
        displayAwake_ = nil;
    }
}

/** A mentett ablakméret a normál ablaké maradjon: teljes képernyőn (bezáráskor is) nincs automatikus keretmentés. */
- (void)windowWillEnterFullScreen:(NSNotification*)note {
    if (note.object != window_) return;
    [window_ saveFrameUsingName:@"AqulifyMain"];
    [window_ setFrameAutosaveName:@""];
}

/** A váltás végén, a rendszer értesítésén kívül: a következő váltás csak így indítható biztosan. */
- (void)fullscreenChanged:(BOOL)on {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self->window_) return;
        if (!on) [self->window_ setFrameAutosaveName:@"AqulifyMain"];
        [self applyFullscreen:self->fullscreen_.windowChanged(on, [self nowMs])];
        [self->video_ windowFullscreen:on];
    });
}

- (void)windowDidEnterFullScreen:(NSNotification*)note {
    if (note.object == window_) [self fullscreenChanged:YES];
}

- (void)windowDidExitFullScreen:(NSNotification*)note {
    if (note.object == window_) [self fullscreenChanged:NO];
}

- (void)windowDidFailToEnterFullScreen:(NSWindow*)window {
    if (window != window_) return;
    [window_ setFrameAutosaveName:@"AqulifyMain"];
    [self applyFullscreen:fullscreen_.enterFailed()];
}

/**
 * A bezárás gombra a felület kérdez (menüsorra / bezárás), és az ablak a válaszára zár; ha a felület nem jelez, magától
 * zárul, a motor pedig fut tovább a menüsorban (aq_window_close.hpp). A motor itt ugyanez a folyamat: mindig fut.
 */
- (BOOL)windowShouldClose:(NSWindow*)sender {
    if (sender != window_ || !web_) return YES;
    const auto act = close_.request();
    if (act == aq_window_close::Controller::Action::ask) {
        [web_ evaluateJavaScript:[NSString stringWithUTF8String:aq_window_close::askScript(aq_window_close::Engine::running)] completionHandler:nil];
        __weak AppDelegate* weakSelf = self;
        __weak NSWindow* asked = window_;   // a menüsorból közben új ablak nyílhat, azt ez a határidő nem zárhatja be
        const int ticket = close_.ticket();
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)aq_window_close::kAnswerMs * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            [weakSelf closeTimeout:ticket window:asked];
        });
    }
    return act == aq_window_close::Controller::Action::close;
}

- (void)closeTimeout:(int)ticket window:(NSWindow*)asked {
    if (window_ && window_ == asked && close_.expired(ticket)) [window_ performClose:nil];
}

/** Bezáráskor a felület leáll (a motor fut tovább a menüsorban), és az alkalmazás eltűnik a Dockból. */
- (void)windowWillClose:(NSNotification*)note {
    if (note.object != window_) return;
    WKWebView* web = web_;
    NSWindow* win = window_;
    [video_ close:NO];
    video_ = nil;
    web_ = nil;
    window_ = nil;
    fullscreen_ = {};
    [self applyFullscreen:aq_window_fullscreen::Step{}];   // a kijelző ébren tartása is véget ér
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherOpenUrl"];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherLog"];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherTheme"];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherClose"];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherWindowFullscreen"];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherKeepDisplayAwake"];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherPickFolder" contentWorld:WKContentWorld.pageWorld];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherPickAudioFile" contentWorld:WKContentWorld.pageWorld];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherSaveFile" contentWorld:WKContentWorld.pageWorld];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aqVideoNative" contentWorld:WKContentWorld.pageWorld];
    [web.configuration.userContentController removeScriptMessageHandlerForName:@"aetherPickVideoFile" contentWorld:WKContentWorld.pageWorld];
    close_ = {};
    web.UIDelegate = nil;
    web.navigationDelegate = nil;
    win.delegate = nil;
    dispatch_async(dispatch_get_main_queue(), ^{
        [web removeFromSuperview];
        (void)win;   // az ablak csak a bezárás befejezése után szabadul fel
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    });
}

// ------------------------------------------------------------------ WKWebView

- (void)userContentController:(WKUserContentController*)ucc didReceiveScriptMessage:(WKScriptMessage*)message {
    if ([message.name isEqualToString:@"aetherLog"]) {
        logGuiError(message.body);
        return;
    }
    if ([message.name isEqualToString:@"aetherClose"]) {
        NSString* a = [message.body isKindOfClass:[NSString class]] ? (NSString*)message.body : @"";
        if ([a isEqualToString:@"ack"]) {
            close_.answered();   // a kérdés látszik
        } else if ([a isEqualToString:@"cancel"]) {
            close_.answered();
        } else if ([a isEqualToString:@"quit"]) {
            [NSApp terminate:nil];   // a motor az alkalmazással együtt áll le
        } else {
            close_.allow();
            dispatch_async(dispatch_get_main_queue(), ^{ [self->window_ performClose:nil]; });
        }
        return;
    }
    if ([message.name isEqualToString:@"aetherTheme"]) {
        const bool light = [message.body isKindOfClass:[NSString class]] && [(NSString*)message.body isEqualToString:@"light"];
        window_.appearance = [NSAppearance appearanceNamed:light ? NSAppearanceNameAqua : NSAppearanceNameDarkAqua];
        window_.backgroundColor = light ? [NSColor colorWithSRGBRed:244 / 255.0 green:246 / 255.0 blue:249 / 255.0 alpha:1.0]
                                        : [NSColor colorWithSRGBRed:10 / 255.0 green:15 / 255.0 blue:21 / 255.0 alpha:1.0];
        if (@available(macOS 12.0, *)) web_.underPageBackgroundColor = window_.backgroundColor;
        return;
    }
    if ([message.name isEqualToString:@"aetherWindowFullscreen"]) {
        if ([message.body isKindOfClass:[NSNumber class]] && window_)
            [self applyFullscreen:fullscreen_.pageRequest([(NSNumber*)message.body boolValue], [self nowMs])];
        return;
    }
    if ([message.name isEqualToString:@"aetherKeepDisplayAwake"]) {
        fullscreen_.requestDisplayAwake([message.body isKindOfClass:[NSNumber class]] && [(NSNumber*)message.body boolValue]);
        [self applyFullscreen:aq_window_fullscreen::Step{}];
        return;
    }
    if (![message.name isEqualToString:@"aetherOpenUrl"] || ![message.body isKindOfClass:[NSString class]]) return;
    NSString* url = message.body;
    if (allowedExternalUrl(url)) [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:url]];
}

/**
 * A felület által átadott fájl (név + base64 tartalom) mentése oda, ahová a felhasználó a mentési ablakban kéri.
 * A névből csak az utolsó útvonal-elem marad; felülírás előtt az NSSavePanel kérdez.
 */
- (void)saveFileFromPage:(id)body reply:(void (^)(id _Nullable reply, NSString* _Nullable errorMessage))replyHandler {
    NSDictionary* d = [body isKindOfClass:[NSDictionary class]] ? (NSDictionary*)body : nil;
    NSString* name = [d[@"name"] isKindOfClass:[NSString class]] ? [d[@"name"] lastPathComponent] : nil;
    NSString* b64 = [d[@"data"] isKindOfClass:[NSString class]] ? d[@"data"] : nil;
    NSData* data = b64 ? [[NSData alloc] initWithBase64EncodedString:b64 options:0] : nil;
    if (name.length == 0 || !data) {
        replyHandler(@"error", nil);
        return;
    }
    NSSavePanel* p = [NSSavePanel savePanel];
    p.nameFieldStringValue = name;
    p.canCreateDirectories = YES;
    void (^finish)(NSModalResponse) = ^(NSModalResponse r) {
        if (r != NSModalResponseOK || !p.URL) {
            replyHandler(@"cancelled", nil);
        } else {
            replyHandler([data writeToURL:p.URL atomically:YES] ? @"saved" : @"error", nil);
        }
    };
    if (window_) {
        [p beginSheetModalForWindow:window_ completionHandler:finish];
    } else {
        finish([p runModal]);
    }
}

- (void)userContentController:(WKUserContentController*)ucc
      didReceiveScriptMessage:(WKScriptMessage*)message
                 replyHandler:(void (^)(id _Nullable reply, NSString* _Nullable errorMessage))replyHandler {
    if ([message.name isEqualToString:@"aetherSaveFile"]) {
        [self saveFileFromPage:message.body reply:replyHandler];
        return;
    }
    if ([message.name isEqualToString:@"aqVideoNative"]) {
        if (video_ && [message.body isKindOfClass:[NSString class]]) [video_ request:message.body reply:^(NSString* json) { replyHandler(json, nil); }];
        else replyHandler(@"null", nil);
        return;
    }
    const BOOL pickFolder = [message.name isEqualToString:@"aetherPickFolder"];
    const BOOL pickAudio = [message.name isEqualToString:@"aetherPickAudioFile"];
    const BOOL pickVideo = [message.name isEqualToString:@"aetherPickVideoFile"];
    if (!pickFolder && !pickAudio && !pickVideo) {
        replyHandler(@"", nil);
        return;
    }
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.canChooseDirectories = pickFolder;
    p.canChooseFiles = pickAudio || pickVideo;
    p.allowsMultipleSelection = NO;
    p.canCreateDirectories = NO;
    p.resolvesAliases = YES;
    if (pickAudio) {
        if (@available(macOS 11.0, *)) {
            NSArray<NSString*>* exts = @[
                @"flac", @"wav", @"wv", @"ape", @"mp3", @"mp2", @"ogg", @"oga", @"opus",
                @"m4a", @"aac", @"alac", @"caf", @"aiff", @"aif", @"aifc", @"dsf", @"dff"
            ];
            NSMutableArray<UTType*>* types = [NSMutableArray arrayWithCapacity:exts.count];
            for (NSString* ext in exts) {
                UTType* t = [UTType typeWithFilenameExtension:ext];
                if (t) [types addObject:t];
            }
            if (types.count > 0) p.allowedContentTypes = types;
        }
    }
    if (pickVideo) {
        NSMutableArray<UTType*>* types = [NSMutableArray new];
        for (const char* ext : ee_analyzer::player::kVideoExtensions)
            if (UTType* t = [UTType typeWithFilenameExtension:@(ext)]) [types addObject:t];
        if (types.count > 0) p.allowedContentTypes = types;
    }
    void (^finish)(NSModalResponse) = ^(NSModalResponse r) {
        if (r == NSModalResponseOK && p.URL && p.URL.isFileURL) {
            replyHandler(p.URL.path ?: @"", nil);
        } else {
            replyHandler(@"", nil);
        }
    };
    if (window_) {
        [p beginSheetModalForWindow:window_ completionHandler:finish];
    } else {
        finish([p runModal]);
    }
}

- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationAction:(WKNavigationAction*)action
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    NSURL* url = action.request.URL;
    NSString* scheme = url.scheme.lowercaseString;
    if ([scheme isEqualToString:@"file"] || [scheme isEqualToString:@"about"] || [scheme isEqualToString:@"data"] ||
        [scheme isEqualToString:@"blob"]) {
        decisionHandler(WKNavigationActionPolicyAllow);
        return;
    }
    if (allowedExternalUrl(url.absoluteString)) [NSWorkspace.sharedWorkspace openURL:url];
    decisionHandler(WKNavigationActionPolicyCancel);
}

- (WKWebView*)webView:(WKWebView*)webView
    createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
               forNavigationAction:(WKNavigationAction*)action
                    windowFeatures:(WKWindowFeatures*)features {
    NSURL* url = action.request.URL;
    if (url && allowedExternalUrl(url.absoluteString)) [NSWorkspace.sharedWorkspace openURL:url];
    return nil;
}

- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView {
    std::cerr << "[Felület] A WebKit tartalomfolyamata leállt; újratöltés.\n";
    [video_ pageGone];
    [webView reload];
}

- (void)webView:(WKWebView*)webView didFailProvisionalNavigation:(WKNavigation*)navigation withError:(NSError*)error {
    std::cerr << "[Felület] Nem tölthető be: " << error.localizedDescription.UTF8String << "\n";
}

- (void)webView:(WKWebView*)webView didFailNavigation:(WKNavigation*)navigation withError:(NSError*)error {
    std::cerr << "[Felület] Betöltési hiba: " << error.localizedDescription.UTF8String << "\n";
}

- (void)webView:(WKWebView*)webView
    runJavaScriptAlertPanelWithMessage:(NSString*)message
                      initiatedByFrame:(WKFrameInfo*)frame
                     completionHandler:(void (^)(void))completionHandler {
    NSAlert* a = [NSAlert new];
    a.messageText = @"Aqulify";
    a.informativeText = message;
    [a addButtonWithTitle:@"OK"];
    [a beginSheetModalForWindow:window_ completionHandler:^(NSModalResponse) { completionHandler(); }];
}

- (void)webView:(WKWebView*)webView
    runJavaScriptConfirmPanelWithMessage:(NSString*)message
                        initiatedByFrame:(WKFrameInfo*)frame
                       completionHandler:(void (^)(BOOL))completionHandler {
    NSAlert* a = [NSAlert new];
    a.messageText = @"Aqulify";
    a.informativeText = message;
    [a addButtonWithTitle:@"OK"];
    [a addButtonWithTitle:T(Msg::btn_cancel)];
    [a beginSheetModalForWindow:window_
              completionHandler:^(NSModalResponse r) { completionHandler(r == NSAlertFirstButtonReturn); }];
}

- (void)webView:(WKWebView*)webView
    runJavaScriptTextInputPanelWithPrompt:(NSString*)prompt
                              defaultText:(NSString*)defaultText
                         initiatedByFrame:(WKFrameInfo*)frame
                        completionHandler:(void (^)(NSString*))completionHandler {
    NSAlert* a = [NSAlert new];
    a.messageText = @"Aqulify";
    a.informativeText = prompt;
    [a addButtonWithTitle:@"OK"];
    [a addButtonWithTitle:T(Msg::btn_cancel)];
    NSTextField* field = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 320, 24)];
    field.stringValue = defaultText ?: @"";
    a.accessoryView = field;
    a.window.initialFirstResponder = field;
    [a beginSheetModalForWindow:window_
              completionHandler:^(NSModalResponse r) { completionHandler(r == NSAlertFirstButtonReturn ? field.stringValue : nil); }];
}

- (void)webView:(WKWebView*)webView
    runOpenPanelWithParameters:(WKOpenPanelParameters*)parameters
              initiatedByFrame:(WKFrameInfo*)frame
             completionHandler:(void (^)(NSArray<NSURL*>*))completionHandler {
    // A webkitdirectory inputnál (pl. EQ-import „Mappa hozzáadása”) a WebKit allowsDirectories-szal kér mappát.
    // Ilyenkor mappát választunk, és a mappa URL-jét adjuk vissza: a fájlokat maga a WebCore gyűjti ki belőle
    // (DirectoryFileListCreator, webkitRelativePath-szal). Más inputnál marad a fájlválasztás.
    const BOOL wantsDirectory = parameters.allowsDirectories;
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.allowsMultipleSelection = parameters.allowsMultipleSelection;
    p.canChooseDirectories = wantsDirectory;
    p.canChooseFiles = !wantsDirectory;
    [p beginSheetModalForWindow:window_
              completionHandler:^(NSModalResponse r) { completionHandler(r == NSModalResponseOK ? p.URLs : nil); }];
}

@end

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        redirectLog();
        // Egy példány: a második indítás a már futó ablakát hozza elő
        NSString* bid = NSBundle.mainBundle.bundleIdentifier;
        if (bid) {
            for (NSRunningApplication* other in [NSRunningApplication runningApplicationsWithBundleIdentifier:bid]) {
                if (other.processIdentifier == getpid()) continue;
                [other activateWithOptions:NSApplicationActivateAllWindows];
                return 0;
            }
        }
        NSApplication* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        AppDelegate* delegate = [AppDelegate new];
        app.delegate = delegate;
        [app run];
        (void)argc;
        (void)argv;
    }
    return 0;
}
