#pragma once
/**
 * @file pipewire_sink_node.hpp
 * @brief Aqulify virtuális hangeszköz PipeWire alatt.
 *
 * Két pw_stream (ugyanaz a felépítés, mint a PipeWire saját module-filter-chain-jénél):
 *  - "Aqulify" virtuális kimeneti eszköz (media.class = Audio/Sink): ide játszanak az alkalmazások,
 *    ha a hangbeállításokban ezt választod (vagy ez az alapértelmezett kimenet);
 *  - lejátszó stream (Stream/Output/Audio), amelyet a munkamenet-kezelő (WirePlumber) automatikusan
 *    a valódi hangkártyára / DAC-ra köt.
 * A közös node.link-group miatt a WirePlumber a kettőt soha nem köti egymásba (nincs visszacsatolás).
 * A feldolgozás a lejátszó stream valós idejű szálán fut (a capture stream ezt indítja), egy
 * quantumnyi többletkésleltetés nélkül.
 *
 * Több kimenet (2–4 hangkártya): a további kimenetek külön lejátszó streamek, megadott céleszközzel
 * (target.object). A közös node.group miatt a PipeWire egy ütemezőhöz (driverhez) rendeli őket, a többi
 * hangkártya követőként, adaptív újramintavételezéssel fut, így az órajelek eltérése nem halmozódik.
 * A fő hangszál a kimenetek jelét közös pufferbe írja; a további streamek a gráf-ütem azonosítójából számolt helyről,
 * mindig pontosan egy quantummal az írási hely mögött olvasnak (output_bus.hpp). Keresztváltónál a fő kimenet is innen,
 * ugyanennyi késleltetéssel szól, így az utak közt 0 minta az eltolódás; független zónáknál a fő kimenet nem késik.
 * A hangkártyák saját (hardveres) késleltetését ez nem egyenlíti ki.
 * A céleszköz eltűnésekor a stream nem kapcsolódik át máshová (node.dont-reconnect).
 *
 * Haladó hangkimenet (audio_options.hpp): a pufferméret a csomópontok node.latency kérése (futás közben is
 * változtatható; a gráf a legkisebb kérést veszi). Ébren tartásnál egy csendes, nem passzív hangfolyam szól a saját
 * virtuális eszközünkre, így a lánc és a hangkártya akkor sem alszik el, ha éppen senki nem játszik.
 *
 * Késésjelzés (pw_latency_policy.hpp): a fő hurok az Aqulify eszköz bemenetén jelzi a lánc és a mögötte lévő kimenet
 * késését (SPA_PARAM_Latency), hogy a videólejátszók és a böngészők a képet a hallott hanghoz igazíthassák.
 */
#include <pipewire/pipewire.h>
#include <spa/node/command.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/latency-utils.h>
#include <spa/pod/builder.h>
#include <spa/utils/result.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <pthread.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "aether_chain.hpp"
#include "audio_options.hpp"
#include "crossover_guard.hpp"
#include "live_bridge_pair.hpp"
#include "live_source.hpp"
#include "live_source_cap.hpp"
#include "live_upsample.hpp"
#include "live_upsample_bridge.hpp"
#include "log_debounce.hpp"
#include "multi_output.hpp"
#include "output_bus.hpp"
#include "aq_i18n.hpp"
#include "param_block.hpp"
#include "pw_keepalive_policy.hpp"
#include "pw_latency_policy.hpp"
#include "pw_live_upsample_policy.hpp"
#include "pw_reconnect_policy.hpp"
#include "pw_silence_watchdog.hpp"
#include "tap_ring.hpp"
#include "thread_cpu_clock.hpp"

namespace ee_analyzer {

/**
 * A PipeWire lezárása a folyamat legvégén: a main() elején deklarálva ez szűnik meg utoljára, így a többi PipeWire-t
 * használó objektum (pl. a beépített lejátszó saját hurka) még lezárás előtt leáll.
 */
struct PwDeinitGuard {
    bool armed = false;   // a pw_init() megtörtént (AetherSinkNode::start)
    ~PwDeinitGuard() { if (armed) pw_deinit(); }
};

class AetherSinkNode {
public:
    struct pw_main_loop* loop = nullptr;
    struct pw_context* context = nullptr;
    struct pw_core* core = nullptr;
    struct pw_stream* capture = nullptr;
    struct pw_stream* playback = nullptr;
    struct spa_hook captureListener{};
    struct spa_hook playbackListener{};
    struct spa_hook coreListener{};

    AetherChain chain;
    StereoTapRing<65536> visualizerTap;
    ParamBlock params;

    std::atomic<uint32_t> sampleRate{48000};
    std::atomic<uint32_t> graphRate{0};
    uint32_t actualGraphRate() const {
        const uint32_t tr = targetSinkRate_.load(std::memory_order_relaxed);
        if (tr > 0) return tr;
        const uint32_t g = graphRate.load(std::memory_order_relaxed);
        return g > 0 ? g : sampleRate.load(std::memory_order_relaxed);
    }
    std::atomic<bool> playbackStreaming{false};
    std::atomic<bool> coreError{false};

    // Hibajelentés-diagnosztika („nincs hang”): hová megy a kimenet, milyen állapotú a kimeneti stream, és mikor jött
    // utoljára nem néma hang az Aqulify eszközre. A valós idejű szálak csak atomikus értéket írnak.
    std::atomic<int> playbackState{PW_STREAM_STATE_UNCONNECTED};
    std::atomic<int64_t> lastInputSignalNs{0};   // CLOCK_MONOTONIC; 0: még nem jött hang
    std::atomic<float> inputPeak_{0.0f};         // a lánc bemenetének legnagyobb mintája a legutóbbi takeInputPeak() óta
    /** A lánc bemenetének csúcsa az előző hívás óta (1,0 = teljes kivezérlés). Csak a videó figyeli, egyetlen helyről. */
    float takeInputPeak() { return inputPeak_.exchange(0.0f, std::memory_order_relaxed); }
    /** A fő kimenet céleszközének node.name-je; üres: a PipeWire alapértelmezett kimenete. */
    std::string outputTarget() const { std::lock_guard<std::mutex> lk(diagMu_); return outputTarget_; }
    /** A kimeneti stream állapota szövegesen (a jelentéshez). */
    const char* playbackStateName() const {
        switch (playbackState.load(std::memory_order_relaxed)) {
            case PW_STREAM_STATE_ERROR: return "error";
            case PW_STREAM_STATE_UNCONNECTED: return "unconnected";
            case PW_STREAM_STATE_CONNECTING: return "connecting";
            case PW_STREAM_STATE_PAUSED: return "paused";
            case PW_STREAM_STATE_STREAMING: return "streaming";
            default: return "unknown";
        }
    }
    /** Hány ms-a jött utoljára nem néma hang az Aqulify eszközre (-1: az indulás óta még nem). */
    int64_t inputSignalAgeMs() const {
        const int64_t t = lastInputSignalNs.load(std::memory_order_relaxed);
        return t > 0 ? (monoNs() - t) / 1000000 : -1;
    }
    // Őrszem (beépített hibajelentés): a kimeneti visszahívás csak időbélyeget ír (valós idejű szál); jelzést csak
    // szóló hangfolyamnál várunk, és kizárólagos ALSA mód alatt (amikor a DAC a PipeWire alól elvész) nem.
    std::atomic<bool> externalExclusiveActive_{false};
    std::atomic<bool> outputHeartbeatExpected_{false};
    aq::wd::Heartbeat outputHeartbeat{ "pw-output", &outputHeartbeatExpected_ };

    void updateOutputHeartbeatExpected() {
        outputHeartbeatExpected_.store(
            playbackStreaming.load(std::memory_order_acquire) && !externalExclusiveActive_.load(std::memory_order_acquire),
            std::memory_order_release);
    }

    /** Kizárólagos ALSA mód jelzése: amíg aktív, a pw-output őrszem nem riaszt; elengedéskor újracsatlakozunk, ha kell. */
    void setExternalExclusiveActive(bool active) {
        const bool prev = externalExclusiveActive_.exchange(active, std::memory_order_acq_rel);
        updateOutputHeartbeatExpected();
        if (prev && !active && loop && targetEvent_) {
            pw_loop_signal_event(pw_main_loop_get_loop(loop), targetEvent_);
        }
    }

    /** Van-e legalább egy valódi (nem saját, nem dummy/auto_null) külső Audio/Sink a regiszterben. */
    bool hasPhysicalSink() const { return physicalSinkCount_.load(std::memory_order_acquire) > 0; }

    /** A fő kimenet valódi fizikai hangkártyára van-e kötve (streaming vagy passzív paused; nem hibás, nem dummy). */
    bool hasReadyPhysicalOutput() const {
        if (physicalSinkCount_.load(std::memory_order_acquire) <= 0) return false;
        const int st = playbackState.load(std::memory_order_acquire);
        if (st != PW_STREAM_STATE_STREAMING && st != PW_STREAM_STATE_PAUSED) return false;
        const std::string t = outputTarget();
        return !t.empty() && !pw_reconnect::isDummyOrNullSink(t);
    }

    static constexpr int kExtraZones = multiout::kMaxOutputs - 1;
    static constexpr uint32_t kScratch = 16384;       // a legnagyobb feldolgozott quantum
    using ZoneBus = multiout::OutputBus<2 * kScratch, multiout::kMaxOutputs>;

    /** Egy további kimenet (2.–4.): lejátszó stream a céleszköz felé és a közös puffer olvasója. */
    struct ZoneStream {
        AetherSinkNode* owner = nullptr;
        int index = 0;                                // 1–3 (a 0. a fő kimenet)
        struct pw_stream* stream = nullptr;
        struct spa_hook listener{};
        multiout::BusReader<ZoneBus> reader;          // csak a stream saját szála
        std::string target;                           // a céleszköz node.name-je (csak a fő hurok szála)
        uint32_t targetId = 0;                        // a céleszköz csomópontja, amelyhez a stream készült (fő hurok)
        std::atomic<bool> fresh{false};               // új stream: az olvasó alaphelyzetbe
        std::atomic<bool> streaming{false};
        std::atomic<uint32_t> underruns{0};
        std::atomic<uint32_t> availMin{~0u}, availMax{0}, reads{0}, lastN{0};   // diagnosztika: töltöttség olvasáskor
        std::atomic<uint32_t> rate{0};                // a stream rátája (SPA_PARAM_Format; 0: még nem ismert)
        int createdQuality = -1;                      // az újramintavételezés minősége a létrehozáskor
        bool createdDecoupled = false;                // szétválasztott fő kimenet mellé készült-e (fő hurok)
    };

    /** lowPower: Raspberry Pi (az élő késési korlát léptetéséhez, AetherChain::setLiveCap). */
    explicit AetherSinkNode(uint32_t initialRate = 48000, bool lowPower = false) : liveLowPower_(lowPower) {
        outputHeartbeat.setLabel("pw-output: process");
        sampleRate.store(initialRate);
        // A rendszerhang és a zónák élő úton futnak. Induláskor nincs késési korlát (ParamData::liveCapMs): a hangforrás
        // szerinti döntés (decideLiveCapLocked, live_source.hpp) kapcsolja be ismert videós forrásnál vagy Mindig rövid
        // módban. A lowPower így is beíródik (a későbbi bekapcsolás ezzel léptet).
        chain.setLiveCap(false, lowPower);
        multi_.setLiveCap(false, lowPower);
        chain.setSampleRate(initialRate);
        chain.startWorker();
        multi_.setExternalMainChain(&chain);
        multi_.setSampleRate(initialRate);
        multi_.startWorkers();
        inL_.assign(kScratch, 0.0f);
        inR_.assign(kScratch, 0.0f);
        capInterleaved_.assign(kScratch * 2, 0.0f);
        playInterleaved_.assign(kScratch * 2, 0.0f);
        for (int k = 0; k < kExtraZones; ++k) {
            zones_[k] = std::make_unique<ZoneStream>();
            zones_[k]->owner = this;
            zones_[k]->index = k + 1;
            zoneL_[k].assign(kScratch, 0.0f);
            zoneR_[k].assign(kScratch, 0.0f);
        }
    }

    /**
     * Több kimenet beállítása (bármely szálról). targets[k]: a (k+1). kimenet céleszköze (node.name; üres: nincs).
     * A streamek a fő hurok szálán jönnek létre vagy szűnnek meg; a DSP-beállítás a hangszálon lép életbe.
     */
    void setMultiOutput(const multiout::MultiConfig& cfg, const std::array<std::string, kExtraZones>& targets) {
        multiCfg_.write(cfg);
        {
            std::lock_guard<std::mutex> lk(zoneMutex_);
            for (int k = 0; k < kExtraZones; ++k) {
                const bool used = cfg.enabled && k + 1 < cfg.numOutputs;
                wantedTargets_[k] = used ? targets[k] : std::string();
            }
        }
        if (loop && zoneEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), zoneEvent_);
        // Élő keresztváltónál a fő kimenet az eszközéhez kötött; a stream ehhez (és a feloldáshoz) egyszer újraépül
        const bool lock = cfg.enabled && cfg.mode == multiout::Mode::Crossover;
        bool changed = false;
        {
            std::string pref;
            { std::lock_guard<std::mutex> lk(targetMu_); pref = preferredTarget_; }
            const std::string cur = xguard::lockTarget(pref, !pref.empty() && bestPhysicalSink(pref) == pref, outputTarget());
            std::lock_guard<std::mutex> lk(targetMu_);
            changed = mainLocked_.exchange(lock, std::memory_order_acq_rel) != lock;
            if (changed && lock && !cur.empty() && !pw_reconnect::isDummyOrNullSink(cur)) preferredTarget_ = cur;
        }
        if (changed && loop && targetEvent_) {
            rebuildTargetWanted_.store(true, std::memory_order_release);
            pw_loop_signal_event(pw_main_loop_get_loop(loop), targetEvent_);
        }
    }

    /** Élő keresztváltónál a fő kimenet az eszközéhez kötött (bármely szálról). */
    bool mainOutputLocked() const { return mainLocked_.load(std::memory_order_acquire); }
    /** Kötött fő kimenet, amelynek az eszköze most nincs jelen: szándékosan néma, nem kell újracsatlakoztatni. */
    bool mainOutputHeld() const { return mainOutputLocked() && resolveMainTarget().empty(); }

    /**
     * Pufferméret-kérés (mintában, 0: automatikus) és a hangkártya ébren tartása (bármely szálról). A változás a fő
     * hurok szálán lép életbe; az újramintavételezés minőségének változásakor a további kimenetek újraépülnek.
     * autoFrames: a rendszer alapértelmezett quantuma. A PipeWire a már beállított node.latency-t nem törli, ezért
     * automatikusra visszaváltáskor ezt kérjük (a hangfolyam létrehozásakor automatikusnál nincs kérés).
     */
    void setAudioOptions(int bufferFrames, bool keepAwake, int autoFrames = 1024) {
        latencyReq_.store(static_cast<uint32_t>(std::max(0, bufferFrames)));
        autoLatency_.store(static_cast<uint32_t>(std::max(32, autoFrames)));
        keepAwakeWanted_.store(keepAwake);
        if (loop && optsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), optsEvent_);
    }

    /**
     * Forrás-követés (bármely szálról): ha be van kapcsolva és az ébren tartás is, külső hangfolyam idején
     * az ébren tartás csendesen szünetel, hogy a gráf a forrás mintavételét kövesse.
     */
    void setRateFollow(bool on) {
        rateFollow_.store(on, std::memory_order_release);
        if (loop && optsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), optsEvent_);
    }

    /** A beépített lejátszó miatti belső, csendes keepAlive szüneteltetés (nem írja felül a felhasználói beállítást). */
    void setKeepAliveSuppressedForPlayer(bool suppressed) {
        playerKeepAliveSuppressed_.store(suppressed, std::memory_order_release);
        if (loop && optsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), optsEvent_);
    }

    /** PipeWire-átalakítós élő felmintavételezés (clock.force-rate aktív) miatti csendes keepAlive szüneteltetés. */
    void setLiveRateForced(bool forced) {
        liveRateForced_.store(forced, std::memory_order_release);
        if (loop && optsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), optsEvent_);
    }

    /**
     * Saját motorral (libsoxr / Aqulify FFT64) történő élő rendszerhang-felmintavételezés be- vagy kikapcsolása
     * (bármely szálról). A playback stream szétválasztása / újraösszekapcsolása a PipeWire fő hurkának szálán
     * történik; a valós idejű szál nem foglal és nem zárol.
     */
    void setLiveUpsample(bool enable, uint32_t srcRate, uint32_t dstRate, const audioopt::AudioOptions& opts) {
        {
            std::lock_guard<std::mutex> lk(liveUpsMu_);
            liveUpsWanted_.enable = enable && srcRate > 0 && dstRate > srcRate;
            liveUpsWanted_.srcRate = srcRate;
            liveUpsWanted_.dstRate = dstRate;
            liveUpsWanted_.opts = opts;
        }
        if (loop && liveUpsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), liveUpsEvent_);
    }

    /** Aktív-e a saját motorral működő élő rendszerhang-felmintavételezés (csak ha a stream-ráták is egyeznek). */
    bool liveUpsampleActive() const {
        return liveUpsActive_.load(std::memory_order_acquire) &&
               liveBridgeRateMatched_.load(std::memory_order_acquire);
    }

    /** Szétválasztott (link-group nélküli, node.dont-reconnect=true) módban van-e a playback stream. */
    bool liveUpsampleDecoupled() const { return liveUpsActive_.load(std::memory_order_acquire); }

    /** A ráta-invariáns őrző utolsó visszalépési ok-kódja (pl. "dac_unsupported", "no_output_device", vagy üres). */
    std::string liveUpsampleGuardReason() const {
        std::lock_guard<std::mutex> lk(liveUpsGuardMu_);
        return liveUpsGuardReason_;
    }

    /** A ráta-invariáns őrző ping-pong tiltásának törlése (pl. beállítás- vagy kimenetváltáskor). */
    void resetLiveUpsampleGuard() {
        {
            std::lock_guard<std::mutex> lk(liveUpsMu_);
            liveUpsGuardResetWanted_ = true;
        }
        if (loop && liveUpsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), liveUpsEvent_);
    }

    /**
     * A végső védőháló kapcsolta-e ki a rendszerhang felmintavételezését (súlyos, tartós akadozás), és a tiltás még
     * él (`liveUpsample.safetyOff`). Bármely szálról olvasható.
     */
    bool liveUpsampleSafetyOff() const { return liveUpsSafetyOff_.load(std::memory_order_acquire); }

    /**
     * „Újrapróbálás” (live_upsample_retry): a védőháló tiltásának feloldása a futó forrásmunkameneten belül (bármely
     * szálról). A feloldás a fő hurok szálán történik; a híd a következő eseménynél újraindul. A ráta-eltérés és a
     * DAC-korlát miatti tiltást nem oldja fel.
     */
    void retryLiveUpsampleAfterSafetyOff() {
        {
            std::lock_guard<std::mutex> lk(liveUpsMu_);
            liveUpsRetryWanted_ = true;
        }
        if (loop && liveUpsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), liveUpsEvent_);
    }

    /** A capture és playback streamek tényleges, PipeWire által kitárgyalt mintavételei (diagnosztika). */
    uint32_t captureRate() const { return captureRate_.load(std::memory_order_relaxed); }
    uint32_t playbackRate() const { return playbackRate_.load(std::memory_order_relaxed); }

    /** A saját motoros élő felmintavételező híd telemetriája (szálbiztos). */
    /** A felmintavételező híd átlagos késése (ms), amelyet a rendszernek is jelzünk; amíg nincs, a most mért. */
    double bridgeDelayMs(double now) const { const double v = bridgeDelayMs_.load(std::memory_order_relaxed); return v > 0.0 ? v : now; }
    /** A kimenet (hangkártya, Bluetooth) jelzett késése (ms); -1: most nem ismert. */
    double outputDelayMs() const { return outputDelayMs_.load(std::memory_order_relaxed); }
    livebridge::BridgeStatus liveUpsampleStatus() const { return liveBridge_.status(); }

    /** A felhasználó által választott kimeneti eszköz (bármely szálról). Saját aqulify* vagy dummy csomópont elutasítva. */
    void setPreferredOutput(const std::string& target) {
        bool valid = false;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(targetMu_);
            if (target.empty() || (!pw_reconnect::isOwnAqulifyNode(target, sinkName_) && !pw_reconnect::isDummyOrNullSink(target))) {
                changed = (preferredTarget_ != target);
                preferredTarget_ = target;
                valid = !target.empty();
            }
        }
        // Kimenetváltáskor az élő felmintavételezés őrzője újraértékelhet (pl. hangszóró -> USB DAC)
        if (changed && loop && liveUpsEvent_) {
            pw_loop_signal_event(pw_main_loop_get_loop(loop), liveUpsEvent_);
        }
        // Ha a kimeneti stream hibás vagy még nincs fizikai célra rögzítve, ébresszük a fő hurkot az újracsatlakozáshoz
        if (valid && loop && targetEvent_) {
            const int st = playbackState.load(std::memory_order_relaxed);
            const std::string cur = outputTarget();
            if (st == PW_STREAM_STATE_ERROR || st == PW_STREAM_STATE_UNCONNECTED ||
                cur.empty() || pw_reconnect::isDummyOrNullSink(cur)) {
                pw_loop_signal_event(pw_main_loop_get_loop(loop), targetEvent_);
            }
        }
    }

    /** Külső áthelyezés (pactl move-sink-input) után az aktuális céleszköz frissítése a diagnosztikához és a rátafigyelőhöz. */
    void noteCurrentOutputTarget(const std::string& target) {
        if (target.empty() || pw_reconnect::isOwnAqulifyNode(target, sinkName_) || pw_reconnect::isDummyOrNullSink(target)) return;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(diagMu_);
            changed = (outputTarget_ != target);
            outputTarget_ = target;
        }
        if (changed && loop) {
            if (targetEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), targetEvent_);
            if (liveUpsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), liveUpsEvent_);
        }
    }

    /**
     * Közvetlen (pactl nélküli) kimenetváltás és rögzítés a fő hurok szálán: beállítja a választott fizikai
     * céleszközt, és szükség esetén újracsatlakoztatja a playback streamet az új PW_KEY_TARGET_OBJECT-tel.
     */
    void switchPlaybackTarget(const std::string& target) {
        if (target.empty() || pw_reconnect::isOwnAqulifyNode(target, sinkName_) || pw_reconnect::isDummyOrNullSink(target)) return;
        {
            std::lock_guard<std::mutex> lk(targetMu_);
            preferredTarget_ = target;
        }
        rebuildTargetWanted_.store(true, std::memory_order_release);
        if (loop) {
            if (targetEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), targetEvent_);
            if (liveUpsEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), liveUpsEvent_);
        }
    }

    /** Az Aqulify saját virtuális nyelójének (aqulify_sink) PipeWire csomópont-azonosítója (0, ha még nem ismert). */
    uint32_t ownSinkNodeId() const { return ownSinkNodeId_.load(std::memory_order_acquire); }

    /** A regiszterben látott összes valódi külső fizikai nyelő (priority.session sorrendben; szálbiztos). */
    std::vector<pw_reconnect::SinkCandidate> knownPhysicalSinks() const {
        std::vector<pw_reconnect::SinkCandidate> cands;
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            cands.reserve(knownSinksById_.size());
            for (const auto& [id, ks] : knownSinksById_) cands.push_back(ks);
        }
        return pw_reconnect::sortPhysicalSinkCandidates(cands, sinkName_);
    }

    /** Adott nevű (vagy a legjobb tartalék) külső fizikai nyelő teljes regiszter-metaadatainak lekérése (szálbiztos). */
    bool resolvePhysicalSink(const std::string& preferred, pw_reconnect::SinkCandidate& out) const {
        std::vector<pw_reconnect::SinkCandidate> cands;
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            cands.reserve(knownSinksById_.size());
            for (const auto& [id, ks] : knownSinksById_) cands.push_back(ks);
        }
        return pw_reconnect::resolveCandidateOrFallbackByPriority(preferred, cands, out, sinkName_);
    }

    /** A regiszterben látott legmagasabb prioritású valódi fizikai nyelő (bármely szálról). */
    std::string bestPhysicalSink(const std::string& preferred = {}) const {
        pw_reconnect::SinkCandidate sc;
        return resolvePhysicalSink(preferred, sc) ? sc.name : std::string();
    }

    /** A fő kimenet célja: élő keresztváltónál csak a saját eszköze (üres, ha nincs jelen), különben tartalékkal. */
    std::string resolveMainTarget() const {
        std::string pref;
        {
            std::lock_guard<std::mutex> lk(targetMu_);
            pref = preferredTarget_;
        }
        std::vector<pw_reconnect::SinkCandidate> known;
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            known.reserve(knownSinksById_.size());
            for (const auto& [id, ks] : knownSinksById_) known.push_back(ks);
        }
        if (!mainOutputLocked()) return pw_reconnect::resolveTargetOrFallbackByPriority(pref, known, sinkName_);
        std::vector<std::string> zones;
        {
            std::lock_guard<std::mutex> lk(zoneMutex_);
            zones.assign(wantedTargets_.begin(), wantedTargets_.end());
        }
        return pw_reconnect::resolveLockedMainTarget(pref, known, zones, sinkName_);
    }

    /** Kérés a fő huroknak: ellenőrizze a kimeneti streamet, és ha hibás / rögzítetlen, csatlakozzon újra. */
    void requestReconnectIfNeeded() {
        if (loop && targetEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), targetEvent_);
    }

    /**
     * A láncban lévő hang elhalkítása (10 ms) és ürítése, ha más program nem szól rajta (bármely szálról): a saját videó
     * szünetekor hosszú láncnál különben még másodpercekig szólna a hang az álló kép mellett. A rendszerhang-
     * felmintavételező híd pufferét nem üríti.
     */
    void requestQuietFlush() {
        if (loop && flushEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), flushEvent_);
    }
    /** Hányszor ürült a lánc a requestQuietFlush kérésére (diagnosztika, tesztek). */
    uint32_t quietFlushes() const { return quietFlushes_.load(std::memory_order_relaxed); }

    /** A legutóbbi feldolgozott blokk hossza (a gráf tényleges quantuma) mintában. */
    uint32_t actualQuantum() const { return lastQuantum_.load(std::memory_order_relaxed); }
    /** A feldolgozás átlagos terhelése a quantum idejéhez képest (0–1, csúszó átlag). */
    float dspLoad() const { return loadAvg_.load(std::memory_order_relaxed); }
    /** A legnagyobb terhelés az előző lekérdezés óta (a lekérdezés nullázza). */
    float takeDspPeak() { return loadPeak_.exchange(0.0f, std::memory_order_relaxed); }
    /** Hányszor tartott a feldolgozás tovább, mint egy quantum ideje (akadásveszély) az indítás óta. */
    uint32_t overruns() const { return overruns_.load(std::memory_order_relaxed); }
    /** T3: elkésett hangperiódusok halmozott 64 bites számlálója (soha nem nullázódik; figyelő szál olvassa). */
    uint64_t lateAudioPeriods() const noexcept { return lateAudioPeriods_.load(); }
    /** A hangszál (DSP-lánc) halmozott CPU- és hangideje (figyelő szál olvassa, nem nulláz). */
    load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept { return rtCpuMeter_.snapshot(); }
    /** A rendszerhang-felmintavételező híd halmozott T2 számlálói (figyelő szál olvassa). */
    load::BridgeCountersSnapshot liveBridgeLoadCounters() const noexcept { return liveBridge_.loadCountersSnapshot(); }
    /** A rendszerhang-felmintavételező híd fő- és segédszálának CPU-pillanatképe (K8; figyelő szál olvassa). */
    load::ThreadPairCpuSnapshot liveBridgeCpuSnapshot() const noexcept { return liveBridge_.bridgePairCpuSnapshot(); }
    /** A híd tényleges számítási szálszáma (1 vagy 2) és pontossága (bit); csak aktív hídnál van értelmük. */
    int liveBridgeThreadsInUse() const noexcept { return liveBridge_.threadsInUse(); }
    int liveBridgePrecisionInUse() const noexcept { return liveBridge_.precisionInUse(); }
    /** Fut-e az ébren tartó hangfolyam. */
    bool keepAwakeActive() const { return keepAliveStreaming_.load(); }
    /** Van-e egynél több aqulify_sink csomópont a PipeWire-gráfban (pl. régi, zár nélküli motor is fut). */
    bool hasDuplicateAqulifySink() const { return duplicateAqulifySink_.load(std::memory_order_relaxed); }

    /** A k-adik kimenet (1–3) saját lánca, pl. impulzusválasz egy zónának (submitIr szálbiztos). */
    AetherChain& zoneChain(int k) { return multi_.chain(k); }

    /**
     * T4 (U1): a további kimenetek (2–4.) saját láncainak halmozott FIR- és konvolver-leállásai összesen (figyelő szál
     * olvassa, nem nulláz). Az 1. kimenet a `chain` tag (külső fő lánc), az nincs benne. A zónák CPU-hányada nincs
     * lefedve (fő terv 2.5).
     */
    uint64_t zoneHelperStops() const noexcept {
        uint64_t sum = 0;
        for (int k = 1; k < multiout::kMaxOutputs; ++k) sum += multi_.chain(k).helperStops();
        return sum;
    }
    /** T4 reteszelt állapot (U1): a további kimenetek bármelyik lánca IIR-tartalékon fut, vagy leállt a konvolvere. */
    bool zoneHelperFallbackActive() const noexcept {
        for (int k = 1; k < multiout::kMaxOutputs; ++k) {
            if (multi_.chain(k).helperFallbackActive()) return true;
        }
        return false;
    }

    /** A további kimenetek állapota JSON-ként (a felületnek): céleszköz, szól-e, alulcsordulások. */
    std::string multiStatusJson() {
        std::lock_guard<std::mutex> lk(zoneMutex_);
        std::string s = "[";
        for (int k = 0; k < kExtraZones; ++k) {
            if (k) s += ",";
            s += "{\"output\":" + std::to_string(k + 2) + ",\"target\":\"" + wantedTargets_[k] + "\",\"streaming\":" +
                 (zones_[k]->streaming.load() ? "true" : "false") + ",\"underruns\":" + std::to_string(zones_[k]->underruns.load()) +
                 ",\"fillMin\":" + std::to_string(zones_[k]->availMin.load() == ~0u ? 0 : zones_[k]->availMin.load()) +
                 ",\"fillMax\":" + std::to_string(zones_[k]->availMax.load()) + ",\"reads\":" + std::to_string(zones_[k]->reads.load()) +
                 ",\"quantum\":" + std::to_string(zones_[k]->lastN.load()) + "}";
        }
        return s + "]";
    }

    ~AetherSinkNode() { shutdown(); }

    AetherSinkNode(const AetherSinkNode&) = delete;
    AetherSinkNode& operator=(const AetherSinkNode&) = delete;

    /** Csatlakozás a PipeWire démonhoz és a két stream létrehozása. */
    bool start(int argc, char* argv[], const std::string& sinkName = "aqulify_sink",
               const std::string& description = "Aqulify") {
        pw_init(&argc, &argv);
        loop = pw_main_loop_new(nullptr);
        if (!loop) return fail("a PipeWire eseményhurok nem hozható létre");
        context = pw_context_new(pw_main_loop_get_loop(loop), nullptr, 0);
        if (!context) return fail("a PipeWire környezet nem hozható létre");
        core = pw_context_connect(context, nullptr, 0);
        if (!core) return fail("nem érhető el a PipeWire démon (fut a pipewire szolgáltatás?)");

        static const struct pw_core_events coreEvents = [] {
            pw_core_events e{};
            e.version = PW_VERSION_CORE_EVENTS;
            e.error = onCoreError;
            return e;
        }();
        pw_core_add_listener(core, &coreListener, &coreEvents, this);

        const std::string group = "aqulify-" + std::to_string(static_cast<long>(getpid()));

        // 1. Virtuális kimeneti eszköz (ide szólnak az alkalmazások)
        // Megjegyzés: a PW_KEY_NODE_SUSPEND_ON_IDLE = "true" szándékosan NINCS beállítva az aqulify_sink-en.
        // PipeWire 1.6.x alatt gyors link-váltáskor (pl. Brave szünet -> folytatás, vagy keepAlive lekapcsolása
        // egy új forrás csatlakozásával egy időben) a suspend-on-idle azonnali Suspend/Resume versenyt indít,
        // amely után az audioadapter/audiomixer aktív forrás-linkek mellett is tartósan SPA_CHUNK_FLAG_EMPTY
        // csendpuffereket ad (a monitor porton is). A PipeWire 1.0.x DAC-váltáskori formátum-újratárgyalást
        // az explicit suspendOwnCaptureNode() hívások (createAndConnectPlayback / onResumeTimer) biztosítják.
        struct pw_properties* cprops = pw_properties_new(
            PW_KEY_MEDIA_CLASS, "Audio/Sink",
            PW_KEY_NODE_NAME, sinkName.c_str(),
            PW_KEY_NODE_DESCRIPTION, description.c_str(),
            PW_KEY_NODE_VIRTUAL, "true",
            PW_KEY_NODE_GROUP, group.c_str(),
            PW_KEY_NODE_LINK_GROUP, group.c_str(),
            PW_KEY_AUDIO_CHANNELS, "2",
            SPA_KEY_AUDIO_POSITION, "FL,FR",
            "device.icon-name", "audio-card",
            nullptr);
        applyLatencyProp(cprops);
        capture = pw_stream_new(core, (sinkName + "_input").c_str(), cprops);
        if (!capture) return fail("a virtuális eszköz nem hozható létre");

        static const struct pw_stream_events captureEvents = [] {
            pw_stream_events e{};
            e.version = PW_VERSION_STREAM_EVENTS;
            e.process = onCaptureProcess;
            e.param_changed = onParamChanged;
            return e;
        }();
        pw_stream_add_listener(capture, &captureListener, &captureEvents, this);
        group_ = group;
        appliedCaptureGroup_ = group;
        sinkName_ = sinkName;
        description_ = description;
        zoneEvent_ = pw_loop_add_event(pw_main_loop_get_loop(loop), onZoneEvent, this);
        optsEvent_ = pw_loop_add_event(pw_main_loop_get_loop(loop), onOptsEvent, this);
        liveUpsEvent_ = pw_loop_add_event(pw_main_loop_get_loop(loop), onLiveUpsEvent, this);
        targetEvent_ = pw_loop_add_event(pw_main_loop_get_loop(loop), onTargetEvent, this);
        flushEvent_ = pw_loop_add_event(pw_main_loop_get_loop(loop), onFlushEvent, this);
        appliedLatency_ = latencyReq_.load();

        // Formátum: 32 bites lebegőpontos, sztereó, nem-interleaved; a mintavételt a gráf adja (rate = 0)
        uint8_t buf[1024];
        struct spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32P;
        info.channels = 2;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;

        struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
        const struct spa_pod* cparams[1] = { spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info) };
        int captureFlags = PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS;
#if PW_CHECK_VERSION(0, 3, 73)
        captureFlags |= PW_STREAM_FLAG_ASYNC; // a buffereket a lejátszó stream szála veszi ki
#endif
        if (pw_stream_connect(capture, PW_DIRECTION_INPUT, PW_ID_ANY,
                              static_cast<pw_stream_flags>(captureFlags), cparams, 1) < 0)
            return fail("a virtuális eszköz nem csatlakoztatható");

        // Regiszter létrehozása még a lejátszó stream előtt: külső Stream/Output/Audio (forrás-követés)
        // és külső Audio/Sink (célválasztás, DAC visszatérés) figyelése
        struct pw_loop* l = pw_main_loop_get_loop(loop);
        registry_ = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
        if (registry_) {
            static const struct pw_registry_events regEvents = [] {
                pw_registry_events e{};
                e.version = PW_VERSION_REGISTRY_EVENTS;
                e.global = onRegistryGlobal;
                e.global_remove = onRegistryGlobalRemove;
                return e;
            }();
            pw_registry_add_listener(registry_, &registryListener_, &regEvents, this);
        }

        // 2. Lejátszó stream a valódi hangeszköz felé (hiba után a fő hurok időzítője újracsatlakoztatja)
        reconnectTimer_ = pw_loop_add_timer(l, onReconnectTimer, this);
        liveUpsGuardTimer_ = pw_loop_add_timer(l, onLiveUpsGuardTimer, this);
        latencyTimer_ = pw_loop_add_timer(l, onLatencyTimer, this);
        if (!createAndConnectPlayback()) return fail("a lejátszó stream nem csatlakoztatható");
        reconcileKeepAlive();

        // Az ébren tartás és a mintavétel-naplózás időzített kiértékelése (negyedmásodpercenként)
        resumeTimer_ = pw_loop_add_timer(l, onResumeTimer, this);
        struct timespec iv{ 0, 250 * 1000000L };
        pw_loop_update_timer(l, resumeTimer_, &iv, &iv, false);
        return true;
    }

    /** Fő eseményhurok (blokkol, amíg quit() nem hívódik). */
    void run() { if (loop) pw_main_loop_run(loop); }

    // ------------------------------------------------------------ élő korlát a hangforrás szerint (M1b)

    /** Az üzemmód és az alkalmazásonkénti felülbírálás (AudioOptions::liveCapMode / liveCapApps); bármely szálról. A
     *  döntés azonnal, a legutóbb felismert forrásokkal újra lefut. */
    void setLiveCapPolicy(int mode, std::map<std::string, int> apps) {
        std::lock_guard<std::mutex> lk(liveSrcMu_);
        liveMode_ = std::clamp(mode, 0, 2);
        liveApps_ = std::move(apps);
        decideLiveCapLocked(true);
    }
    /** Fut-e most az élő korlát (bármely szálról). */
    bool liveCapActive() const { return liveCapOn_.load(std::memory_order_acquire); }
    /** A döntés és a felismert források (ws_bridge BridgeCallbacks::liveCapStatus formája; bármely szálról). */
    std::string liveCapStatusJson() const {
        std::lock_guard<std::mutex> lk(liveSrcMu_);
        return liveStatusJson_;
    }

    /** Szálbiztos leállítás-kérés (szignálkezelőből is hívható). */
    void quit() { if (loop) pw_main_loop_quit(loop); }

    /** Periodikus feladat a fő hurokban (pl. beállítások mentése). */
    struct spa_source* addTimer(void (*fn)(void*, uint64_t), void* data, uint64_t intervalMs) {
        if (!loop) return nullptr;
        struct pw_loop* l = pw_main_loop_get_loop(loop);
        struct spa_source* s = pw_loop_add_timer(l, fn, data);
        struct timespec value{ static_cast<time_t>(intervalMs / 1000), static_cast<long>((intervalMs % 1000) * 1000000) };
        pw_loop_update_timer(l, s, &value, &value, false);
        return s;
    }

    void shutdown() {
        reconnect_.reset();
        liveBridgeRateMatched_.store(false, std::memory_order_release);
        liveUpsActive_.store(false, std::memory_order_release);
        if (loop) {
            struct pw_loop* l = pw_main_loop_get_loop(loop);
            if (reconnectTimer_) { pw_loop_destroy_source(l, reconnectTimer_); reconnectTimer_ = nullptr; }
            if (liveUpsGuardTimer_) { pw_loop_destroy_source(l, liveUpsGuardTimer_); liveUpsGuardTimer_ = nullptr; }
            if (resumeTimer_) { pw_loop_destroy_source(l, resumeTimer_); resumeTimer_ = nullptr; }
            if (latencyTimer_) { pw_loop_destroy_source(l, latencyTimer_); latencyTimer_ = nullptr; }
            if (liveUpsEvent_) { pw_loop_destroy_source(l, liveUpsEvent_); liveUpsEvent_ = nullptr; }
            if (targetEvent_) { pw_loop_destroy_source(l, targetEvent_); targetEvent_ = nullptr; }
            if (flushEvent_) { pw_loop_destroy_source(l, flushEvent_); flushEvent_ = nullptr; }
        }
        for (auto& z : zones_) if (z && z->stream) { pw_stream_destroy(z->stream); z->stream = nullptr; }
        destroyKeepAlive();
        chain.stopWorker();
        multi_.stopWorkers();
        // Előbb a playback streamet bontjuk szálbiztosan (capture RT in-flight megvárásával), utána a capture-t
        setCaptureDecoupledProps(false, 0);
        destroyPlaybackSafe();
        if (capture) { pw_stream_destroy(capture); capture = nullptr; }
        waitRtIdle(captureInFlight_, "capture");
        liveBridge_.stop();
        unbindTargetSinkMonitor();
        unbindOwnSinkProxy();
        for (auto& [fid, f] : feederNodes_) {
            (void)fid;
            spa_hook_remove(&f->listener);
            pw_proxy_destroy(reinterpret_cast<struct pw_proxy*>(f->proxy));
        }
        feederNodes_.clear();
        registryLinks_.clear();
        if (registry_) { pw_proxy_destroy(reinterpret_cast<struct pw_proxy*>(registry_)); registry_ = nullptr; }
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            knownSinksById_.clear();
        }
        physicalSinkCount_.store(0, std::memory_order_release);
        if (core) { pw_core_disconnect(core); core = nullptr; }
        if (context) { pw_context_destroy(context); context = nullptr; }
        // a pw_deinit()-et a hívó végzi a legvégén (PwDeinitGuard): a lejátszó saját PipeWire-hurka ezután áll le
        if (loop) { pw_main_loop_destroy(loop); loop = nullptr; }
    }

private:
    uint32_t appliedParamSeq_ = 0;
    uint32_t appliedMultiSeq_ = 0;
    bool multiOn_ = false;                            // csak a hangszál
    bool crossoverOn_ = false;                        // csak a hangszál: élő keresztváltó (teljes sáv nem szólhat)
    multiout::MultiOutputEngine multi_;
    multiout::SeqBox<multiout::MultiConfig> multiCfg_;
    std::unique_ptr<ZoneBus> bus_ = std::make_unique<ZoneBus>();   // a kimenetek jele a fő hangszáltól a streamekhez
    std::array<std::unique_ptr<ZoneStream>, kExtraZones> zones_{};
    std::array<std::string, kExtraZones> wantedTargets_{};
    mutable std::mutex zoneMutex_;
    struct spa_source* zoneEvent_ = nullptr;
    struct spa_source* optsEvent_ = nullptr;
    std::atomic<uint32_t> latencyReq_{0};             // a kért pufferméret mintában (0: automatikus)
    std::atomic<uint32_t> autoLatency_{1024};         // automatikusra visszaváltáskor kért érték
    uint32_t appliedLatency_ = 0;                     // csak a fő hurok szála
    std::atomic<bool> keepAwakeWanted_{false};
    std::atomic<bool> playerKeepAliveSuppressed_{false}; // belső szünet a beépített lejátszó miatt (nem írja felül userWanted-et)
    std::atomic<bool> liveRateForced_{false};            // PipeWire-átalakítós élő felmintavételezés (clock.force-rate aktív)
    struct pw_stream* keepAlive_ = nullptr;              // csak a fő hurok szála
    struct spa_hook keepAliveListener_{};
    std::atomic<bool> keepAliveStreaming_{false};
    std::atomic<bool> rateFollow_{false};                // a forrást követi (setRateFollow)
    std::unordered_map<uint32_t, pw_keepalive::RegistryStreamNode> registryOutputStreams_; // regiszter Stream/Output/Audio csomópontjai (fő hurok)
    pw_keepalive::KeepAlivePolicy keepAlivePolicy_;      // csak a fő hurok szála
    aq::log::StableStateLogger rateChangeLogger_{1200};  // Mintavétel-követés napló-hiszterézis (fő hurok)
    uint32_t lastLoggedGraphRate_ = 0;                   // utolsó naplózott gráf-mintavétel (fő hurok)
    struct pw_registry* registry_ = nullptr;          // csak a fő hurok szála
    struct spa_hook registryListener_{};
    struct spa_source* resumeTimer_ = nullptr;        // csak a fő hurok szála
    struct spa_source* latencyTimer_ = nullptr;       // csak a fő hurok szála: a lánc késésének követése szóló hangnál
    struct spa_source* reconnectTimer_ = nullptr;     // csak a fő hurok szála (lejátszó stream újracsatlakozás)
    struct spa_source* targetEvent_ = nullptr;        // csak a fő hurok szála (célváltozás / ALSA elengedés ébresztése)
    struct spa_source* flushEvent_ = nullptr;         // csak a fő hurok szála (requestQuietFlush)
    std::atomic<bool> flushWanted_{false};            // fő hurok -> valós idejű szál: halkítás, majd ürítés
    std::atomic<uint32_t> quietFlushes_{0};
    uint32_t flushFadePos_ = 0;                       // csak a valós idejű szál: a halkításból már lefutott minták
    pw_reconnect::State reconnect_;                   // csak a fő hurok szála
    mutable std::mutex sinksMu_;
    std::unordered_map<uint32_t, pw_reconnect::SinkCandidate> knownSinksById_; // külső (nem aqulify*, nem dummy) Audio/Sink csomópontok
    std::atomic<int> physicalSinkCount_{0};
    mutable std::mutex targetMu_;
    std::string preferredTarget_;                     // felhasználó által választott kimenet (ha van)
    mutable std::mutex diagMu_;
    std::string outputTarget_;                        // a fő kimenet ténylegesen kért céleszköze (jelentéshez)

    // Szálbiztos RT életciklus: a playback stream törlése és a liveBridge_ újrakonfigurálása csak akkor fut,
    // miután az RT data-loop callbackjei (onCaptureProcess / onPlaybackProcess) kiléptek (0 lock az RT szálon).
    std::atomic<struct pw_stream*> playbackPtr_{nullptr};
    std::atomic<bool> playbackTriggerReady_{false};
    std::atomic<int> captureInFlight_{0};
    std::atomic<int> playbackInFlight_{0};

    struct RtInFlightGuard {
        std::atomic<int>& counter;
        explicit RtInFlightGuard(std::atomic<int>& c) noexcept : counter(c) {
            counter.fetch_add(1, std::memory_order_acq_rel);
        }
        ~RtInFlightGuard() noexcept {
            counter.fetch_sub(1, std::memory_order_release);
        }
    };

    static void waitRtIdle(std::atomic<int>& counter, const char* name) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        while (counter.load(std::memory_order_acquire) > 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        const int rem = counter.load(std::memory_order_acquire);
        if (rem > 0) {
            std::cerr << "[PipeWire] Figyelem: a(z) " << name
                      << " RT visszahívás 200 ms után sem lépett ki (aktív: " << rem << ").\n";
        }
    }

    /** A playback stream szálbiztos megszüntetése a fő hurok szálán: előbb elrejti az RT capture elől, majd megvárja. */
    void destroyPlaybackSafe() {
        playbackTriggerReady_.store(false, std::memory_order_release);
        liveBridgeRateMatched_.store(false, std::memory_order_release);
        playbackStreaming.store(false, std::memory_order_release);
        playbackRate_.store(0, std::memory_order_relaxed);
        driverClockRate_.store(0, std::memory_order_relaxed);
        downLatency_ = {};
        captureMismatchTicks_ = 0;
        updateOutputHeartbeatExpected();
        struct pw_stream* old = playbackPtr_.exchange(nullptr, std::memory_order_acq_rel);
        playback = nullptr;
        waitRtIdle(captureInFlight_, "capture");
        if (old) {
            pw_stream_destroy(old);
        }
        waitRtIdle(playbackInFlight_, "playback");
    }
    static int64_t monoNs() {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
    }
    static int64_t monoMs() { return monoNs() / 1000000; }
    /** Nem néma bemenet jelzése (valós idejű szál: csak egy atomikus írás, ha a csúcs ~−100 dBFS fölött van). */
    float noteInput(const float* a, const float* b, uint32_t n) {
        float pk = 0.0f;
        for (uint32_t i = 0; i < n; ++i) pk = std::max(pk, std::max(std::fabs(a[i]), std::fabs(b[i])));
        if (pk > 1e-5f) lastInputSignalNs.store(monoNs(), std::memory_order_relaxed);
        if (pk > inputPeak_.load(std::memory_order_relaxed)) inputPeak_.store(pk, std::memory_order_relaxed);
        return pk;
    }
    std::vector<uint32_t> aqulifySinkIds_;            // látott aqulify_sink csomópontok (dupla példány jelzéséhez)
    std::atomic<uint32_t> ownSinkNodeId_{0};          // a saját aqulify_sink PipeWire node ID-ja (wpctl tartalékhoz)
    std::atomic<bool> duplicateAqulifySink_{false};
    std::atomic<bool> mainLocked_{false};             // élő keresztváltó: a fő kimenet az eszközéhez (preferredTarget_) kötött
    bool mainHeldLogged_ = false;                     // fő hurok: az eszköze hiánya már a naplóban van
    std::atomic<bool> rebuildTargetWanted_{false};    // közvetlen (pactl nélküli) kimenetváltási kérés a fő hurok felé
    std::atomic<uint32_t> lastQuantum_{0};
    std::atomic<float> loadAvg_{0.0f}, loadPeak_{0.0f};
    std::atomic<uint32_t> overruns_{0};
    // T3 és hangszál CPU-mérő (valós idejű szál írja relaxed/egy-olvasásos módban; figyelő szál olvassa, nem nulláz)
    load::AtomicCounter lateAudioPeriods_;
    load::PlatformThreadCpuMeter rtCpuMeter_;
    pthread_t rtCpuThread_{};                         // kizárólag a hangszál írja/olvassa (szálváltás felismeréséhez)
    bool rtCpuThreadSet_ = false;                     // kizárólag a hangszál írja/olvassa
    std::string group_, sinkName_, description_;
    bool playbackCreatedOnce_ = false;                // csak a fő hurok szála
    bool playbackDecoupled_ = false;                  // a fő kimenet szétválasztott módban készült (csak a fő hurok szála)
    struct pw_node* ownSinkProxy_ = nullptr;          // saját aqulify_sink pw_node proxy (SPA_NODE_COMMAND_Suspend küldéséhez)
    uint32_t ownSinkProxyId_ = 0;                     // csak a fő hurok szála
    // Késésjelzés (csak a fő hurok szála)
    pw_latency::Latency downLatency_{};               // a lejátszó stream mögötti út (hangkártya) jelentett késése
    pw_latency::Latency sentLatency_{};               // az Aqulify eszközön legutóbb jelzett késés
    pw_latency::ChangeFilter ownLatency_;
    pw_latency::BridgeAverage bridgeLatency_;
    std::atomic<double> bridgeDelayMs_{0.0}, outputDelayMs_{-1.0};   // az állapotsornak; írja: a fő hurok (evaluateLatency)
    bool latencyDecoupled_ = false;                   // a legutóbbi kiértékelés szétválasztott módban futott
    uint32_t latencyParamSeq_ = 0;                    // a szóló lánc által már átvett beállítás sorszáma
    bool latencyLiveCap_ = false;                     // ugyanakkor az élő késési korlát
    int captureMismatchTicks_ = 0;                    // közvetlen módban tartós capture!=playback ráta-eltérés számláló (fő hurok)
    // Beragadt csend őr (közvetlen mód): a valós idejű szálak csak növelik, a fő hurok az ütemenkénti különbséget nézi
    std::atomic<uint32_t> rtCaptureCalls_{0}, rtPlaybackCalls_{0}, rtCopied_{0}, rtMismatchQ_{0}, rtNoInputQ_{0};
    std::atomic<uint32_t> rtInZeroQ_{0};              // átmásolt, SPA_CHUNK_FLAG_EMPTY jelzőjű, pontosan nulla bemenet
    // Ütemhiba-diagnosztika (közvetlen mód): üres bemeneti puffer, eldobott régebbi bemenet, kimeneti puffer nélküli
    // ütem. A valós idejű szál csak növeli; a fő hurok ritkítva naplózza (gapLog_).
    std::atomic<uint32_t> rtEmptyInQ_{0}, rtDroppedInQ_{0}, rtNoOutQ_{0};
    pw_silence_watchdog::GapLog gapLog_;              // csak a fő hurok szála
    uint32_t glLastNoInput_ = 0, glLastEmptyIn_ = 0, glLastDropped_ = 0, glLastNoOut_ = 0, glLastMismatch_ = 0;
    uint32_t wdLastCapture_ = 0, wdLastPlayback_ = 0, wdLastCopied_ = 0, wdLastMismatch_ = 0, wdLastNoInput_ = 0;
    uint32_t wdStuckMismatch_ = 0, wdStuckNoInput_ = 0, wdStuckCapture_ = 0, wdStuckPlayback_ = 0;
    pw_silence_watchdog::SilenceWatchdog silenceWatchdog_;  // csak a fő hurok szála
    uint32_t wdLastInZero_ = 0;
    // Külső Stream/Output/Audio csomópontok állapota (pw_node info) és a linkek (a beragadt csend őr „van-e
    // RUNNING forrás az aqulify_sink-en” kérdéséhez); csak a fő hurok szála
    struct FeederNode {
        struct pw_node* proxy = nullptr;
        struct spa_hook listener{};
        enum pw_node_state state = PW_NODE_STATE_IDLE;
        std::string appName, binary;   // application.name / application.process.binary (a node teljes tulajdonságaiból)
    };
    std::unordered_map<uint32_t, std::unique_ptr<FeederNode>> feederNodes_;
    struct LinkEnds { uint32_t outNode = 0, inNode = 0; };
    std::unordered_map<uint32_t, LinkEnds> registryLinks_;
    // Élő korlát a hangforrás szerint (M1b, live_source.hpp): a liveSrcMu_ alatt (fő hurok + a beállító szál)
    const bool liveLowPower_ = false;
    mutable std::mutex liveSrcMu_;
    int liveMode_ = 0;
    std::map<std::string, int> liveApps_;
    std::vector<livesrc::Source> liveSources_;
    livesrc::Decider liveDecider_;
    std::string liveStatusJson_;
    std::atomic<bool> liveCapOn_{false};              // induláskor nincs korlát (a konstruktor és a Decider így indul)
    std::vector<float> inL_, inR_;
    std::vector<float> capInterleaved_, playInterleaved_;
    std::array<std::vector<float>, kExtraZones> zoneL_, zoneR_;

    // Saját motoros (libsoxr / Aqulify FFT64 / FFT-DD) élő rendszerhang-felmintavételezés
    struct LiveUpsRequest {
        bool enable = false;
        uint32_t srcRate = 0;
        uint32_t dstRate = 0;
        audioopt::AudioOptions opts;
    };
    livebridge::LiveBridgePair liveBridge_;
    std::atomic<bool> liveUpsActive_{false};          // true: capture -> liveBridge_ -> playback (szétválasztott)
    std::atomic<bool> liveBridgeRateMatched_{false};  // RT kapu: csak ha captureRate == bridgeSrc és playbackRate == bridgeDst
    std::atomic<uint32_t> captureRate_{48000};        // a capture stream aktuális mintavétele (SPA_PARAM_Format)
    std::atomic<uint32_t> playbackRate_{0};           // a playback stream aktuális mintavétele (SPA_PARAM_Format)
    std::atomic<uint32_t> captureDriverClockRate_{0}; // a capture stream (Dummy-Driver) pw_stream_get_time_n órajele
    std::atomic<int64_t> liveLastInputMs_{0};         // szétválasztott módban az utolsó, a hídba tolt bemenet ideje (#118)
    std::atomic<uint32_t> driverClockRate_{0};        // a playback stream pw_stream_get_time_n órajele
    std::atomic<uint32_t> targetSinkRate_{0};         // a fizikai célszköz (pw_node) valódi SPA_PARAM_Format mintavétele
    std::atomic<pthread_t> playbackRtThread_{};       // a lejátszó stream feldolgozó szála (csak a naplózáshoz)
    std::atomic<bool> playbackRtThreadKnown_{false};
    uint32_t lastPreparedDspRate_ = 0;                // csak a param_changed eseményeket futtató szál
    struct pw_node* targetNodeProxy_ = nullptr;       // csak a fő hurok szála (cél-sink valódi rátájának figyelése)
    struct spa_hook targetNodeListener_{};
    uint32_t targetNodeId_ = 0;                       // csak a fő hurok szála
    std::atomic<uint32_t> liveBridgeSrcRate_{0};      // a híd konfigurált bemeneti mintavétele (RT kapuhoz)
    std::atomic<uint32_t> liveBridgeDstRate_{0};      // a híd konfigurált kimeneti mintavétele (RT kapuhoz)
    struct spa_source* liveUpsEvent_ = nullptr;       // csak a fő hurok szála
    struct spa_source* liveUpsGuardTimer_ = nullptr;  // csak a fő hurok szála (ráta-invariáns őrző időzítő)
    std::mutex liveUpsMu_;
    LiveUpsRequest liveUpsWanted_;                    // liveUpsMu_ alatt
    bool liveUpsGuardResetWanted_ = false;            // liveUpsMu_ alatt
    bool liveUpsRetryWanted_ = false;                 // liveUpsMu_ alatt (live_upsample_retry)
    std::atomic<bool> liveUpsSafetyOff_{false};       // írja: fő hurok szála (az őrző állapotából); olvassa: bármely szál
    LiveUpsRequest liveUpsApplied_;                   // csak a fő hurok szála
    std::string liveUpsAppliedTarget_;                // a szétválasztott playback stream aktuális fizikai célja (fő hurok)
    uint32_t appliedCaptureForceRate_ = 0;            // a capture streamen beállított node.force-rate (csak a fő hurok szála)
    std::string appliedCaptureGroup_;                 // a capture stream aktuális node.group tulajdonsága (csak a fő hurok szála)
    bool captureLatencyTouched_ = false;              // true, ha a capture streamre már írtunk node.latency értéket (fő hurok)
    std::string dummyDriverGroup_{"pipewire.dummy"};  // a PipeWire Dummy-Driver csoportneve (regiszterből frissítve)
    uint32_t dummyDriverId_ = 0;                      // a PipeWire Dummy-Driver csomópont ID-ja (fő hurok)
    bool dummyDriverAvailable_ = false;               // észleltünk-e élő Dummy-Driver csomópontot (fő hurok)
    bool loggedMissingDummyDriver_ = false;           // napló-zaj elleni jelző, amíg nincs Dummy-Driver
    pw_live_ups::RateInvariantGuard liveUpsGuard_;    // csak a fő hurok szála
    mutable std::mutex liveUpsGuardMu_;
    std::string liveUpsGuardReason_;                  // liveUpsGuardMu_ alatt

    /**
     * A capture stream (aqulify_sink) node.force-rate és node.group tulajdonságainak frissítése (stream törlése nélkül).
     * Szétválasztott módban a Dummy-Driver csoportjába (pipewire.dummy) és a forrás natív mintavételére (srcRate)
     * helyezi a capture streamet, így teljesen külön órajel-szigeten fut a fizikai DAC-ot hajtó playback streamtől.
     * Közvetlen módba visszatérve visszaállítja a saját aqulify-<pid> csoportot és a 0 (szabad) force-rate-et.
     */
    void setCaptureDecoupledProps(bool decoupled, uint32_t srcRate) {
        if (!capture) return;
        const uint32_t wantRate = decoupled ? srcRate : 0;
        const std::string wantGroup = decoupled ? dummyDriverGroup_ : group_;
        if (wantRate == appliedCaptureForceRate_ && wantGroup == appliedCaptureGroup_) return;
        appliedCaptureForceRate_ = wantRate;
        appliedCaptureGroup_ = wantGroup;
        captureDriverClockRate_.store(0, std::memory_order_relaxed);
        char rateBuf[24];
        std::snprintf(rateBuf, sizeof(rateBuf), "%u", wantRate);
        char latBuf[32];
        const uint32_t latReq = latencyReq_.load(std::memory_order_relaxed);
        if (latReq > 0 || captureLatencyTouched_) {
            const uint32_t req = latReq > 0 ? latReq : autoLatency_.load(std::memory_order_relaxed);
            const uint32_t latRate = pw_live_ups::computeStreamLatencyRate(
                decoupled, /*isCapture=*/true,
                captureRate_.load(std::memory_order_relaxed),
                playbackRate_.load(std::memory_order_relaxed),
                wantRate, liveUpsApplied_.dstRate, sampleRate.load(std::memory_order_relaxed));
            std::snprintf(latBuf, sizeof(latBuf), "%u/%u", req, latRate);
            captureLatencyTouched_ = true;
            struct spa_dict_item items[3] = {
                SPA_DICT_ITEM_INIT(PW_KEY_NODE_FORCE_RATE, rateBuf),
                SPA_DICT_ITEM_INIT(PW_KEY_NODE_GROUP, wantGroup.c_str()),
                SPA_DICT_ITEM_INIT(PW_KEY_NODE_LATENCY, latBuf),
            };
            struct spa_dict dict = SPA_DICT_INIT(items, 3);
            pw_stream_update_properties(capture, &dict);
        } else {
            struct spa_dict_item items[2] = {
                SPA_DICT_ITEM_INIT(PW_KEY_NODE_FORCE_RATE, rateBuf),
                SPA_DICT_ITEM_INIT(PW_KEY_NODE_GROUP, wantGroup.c_str()),
            };
            struct spa_dict dict = SPA_DICT_INIT(items, 2);
            pw_stream_update_properties(capture, &dict);
        }
        // PipeWire 1.0.x audioadapter have_format nullázása csoport- vagy force-rate váltáskor is
        suspendOwnCaptureNode(/*retrigger=*/false, /*allowDecoupled=*/true);
    }

    /** A saját aqulify_sink pw_node proxy felszabadítása (fő hurok szála). */
    void unbindOwnSinkProxy() {
        if (ownSinkProxy_) {
            pw_proxy_destroy(reinterpret_cast<struct pw_proxy*>(ownSinkProxy_));
            ownSinkProxy_ = nullptr;
        }
        ownSinkProxyId_ = 0;
    }

    /** A saját aqulify_sink csomóponthoz kötött pw_node proxy lekérése (on-demand; fő hurok szála). */
    struct pw_node* ensureOwnSinkProxy() {
        if (!registry_) return nullptr;
        const uint32_t id = ownSinkNodeId_.load(std::memory_order_acquire);
        if (id == 0) return nullptr;
        if (ownSinkProxy_ && ownSinkProxyId_ == id) return ownSinkProxy_;
        unbindOwnSinkProxy();
        ownSinkProxy_ = static_cast<struct pw_node*>(
            pw_registry_bind(registry_, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
        if (ownSinkProxy_) ownSinkProxyId_ = id;
        return ownSinkProxy_;
    }

    /**
     * Közvetlen módban a saját aqulify_sink csomópont SPA_NODE_COMMAND_Suspend parancsának elküldése.
     * PipeWire 1.0.x alatt az audioadapter kizárólag Suspend parancsnál nullázza a korábbi formátumot (have_format),
     * így kimenetváltáskor (pl. 44,1 kHz-es DAC-ról fix 48 kHz-es DAC-ra) akkor is az új driver rátájára tárgyalja
     * újra a capture streamet, ha a cél-driver rátája önmagában nem változott.
     * retrigger=true esetén a már futó playback mellett egy node deactivate/activate párossal újra is indítja a gráfot
     * (proxy nélkül is, hogy legalább a capture stream újrainduljon). Visszatérés: elküldtük-e a Suspend parancsot.
     */
    bool suspendOwnCaptureNode(bool retrigger, bool allowDecoupled = false) {
        if (!capture || (!allowDecoupled && liveUpsActive_.load(std::memory_order_acquire))) return false;
        struct pw_node* proxy = ensureOwnSinkProxy();
        if (proxy) {
            struct spa_command cmd = SPA_NODE_COMMAND_INIT(SPA_NODE_COMMAND_Suspend);
            pw_node_send_command(proxy, &cmd);
        }
        if (retrigger) {
            pw_stream_set_active(capture, false);
            pw_stream_set_active(capture, true);
        }
        return proxy != nullptr;
    }

    /** Külső Stream/Output/Audio csomópont állapotának követése (pw_node info; fő hurok szála). */
    void bindFeederNode(uint32_t id) {
        if (!registry_ || feederNodes_.count(id)) return;
        auto* node = static_cast<struct pw_node*>(
            pw_registry_bind(registry_, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
        if (!node) return;
        static const struct pw_node_events feederEvents = [] {
            pw_node_events e{};
            e.version = PW_VERSION_NODE_EVENTS;
            e.info = [](void* d, const struct pw_node_info* info) {
                if (!info) return;
                auto* f = static_cast<FeederNode*>(d);
                if (info->change_mask & PW_NODE_CHANGE_MASK_STATE) f->state = info->state;
                // A hangforrás felismeréséhez (élő korlát, live_source.hpp): a regiszter globális tulajdonságai nem
                // mindig tartalmazzák a program nevét és fájlját, a node teljes tulajdonságai igen
                if ((info->change_mask & PW_NODE_CHANGE_MASK_PROPS) && info->props) {
                    if (const char* a = spa_dict_lookup(info->props, PW_KEY_APP_NAME)) f->appName = a;
                    if (const char* b = spa_dict_lookup(info->props, PW_KEY_APP_PROCESS_BINARY)) f->binary = b;
                }
            };
            return e;
        }();
        auto f = std::make_unique<FeederNode>();
        f->proxy = node;
        pw_node_add_listener(node, &f->listener, &feederEvents, f.get());
        feederNodes_[id] = std::move(f);
    }

    /**
     * Élő korlát (M1b): a saját aqulify_sink-re kötött külső hangfolyamok (a program neve és fájlja, szól-e) és a döntés
     * újraszámolása (fő hurok szála, negyedmásodpercenként: a hiszterézis ideje is ebből telik).
     */
    void evaluateLiveSources() {
        std::vector<livesrc::Source> src;
        const uint32_t own = ownSinkNodeId_.load(std::memory_order_acquire);
        if (own != 0) {
            std::vector<uint32_t> seen;
            for (const auto& [lid, ends] : registryLinks_) {
                (void)lid;
                if (ends.inNode != own || std::find(seen.begin(), seen.end(), ends.outNode) != seen.end()) continue;
                auto it = feederNodes_.find(ends.outNode);
                if (it == feederNodes_.end()) continue;   // nem külső hangfolyam (saját lejátszó, ébren tartás)
                seen.push_back(ends.outNode);
                livesrc::Source s;
                s.binary = it->second->binary;
                s.name = it->second->appName;
                if (s.name.empty()) {
                    if (auto r = registryOutputStreams_.find(ends.outNode); r != registryOutputStreams_.end())
                        s.name = r->second.appName.empty() ? r->second.nodeName : r->second.appName;
                }
                s.active = it->second->state == PW_NODE_STATE_RUNNING;
                src.push_back(std::move(s));
            }
        }
        std::lock_guard<std::mutex> lk(liveSrcMu_);
        liveSources_ = std::move(src);
        decideLiveCapLocked();
    }

    /** A döntés (liveSrcMu_ alatt) és a láncok korlátjának átkapcsolása, ha változott. */
    void decideLiveCapLocked(bool byUser = false) {
        const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()).count();
        const livesrc::Decision d =
            liveDecider_.update(now, static_cast<livesrc::Mode>(liveMode_), true, liveSources_, liveApps_);
        if (d.cap != liveCapOn_.load(std::memory_order_relaxed)) {
            liveCapOn_.store(d.cap, std::memory_order_release);
            chain.setLiveCap(d.cap, liveLowPower_);
            multi_.setLiveCap(d.cap, liveLowPower_);
            liveBridge_.setShort(d.cap, byUser);   // a „Minden hang” hídja is ugyanerre vált
            std::cout << "[Hangminőség] Az élő út késési korlátja: " << (d.cap ? "be" : "ki")
                      << " (" << livesrc::reasonName(d.reason) << ")\n";
        }
        liveStatusJson_ = livesrc::statusJson(d, true, liveSources_, liveApps_);
    }

    /** Van-e RUNNING állapotú külső stream a saját aqulify_sink-re kötve (fő hurok szála). otherThanVideo: a saját
     *  videólejátszónkon kívül. */
    bool hasRunningFeeder(bool otherThanVideo = false) const {
        const uint32_t own = ownSinkNodeId_.load(std::memory_order_acquire);
        if (own == 0) return false;
        for (const auto& [lid, ends] : registryLinks_) {
            (void)lid;
            if (ends.inNode != own) continue;
            auto it = feederNodes_.find(ends.outNode);
            if (it == feederNodes_.end() || it->second->state != PW_NODE_STATE_RUNNING) continue;
            if (!otherThanVideo || it->second->appName != livesrc::kOwnVideoName) return true;
        }
        return false;
    }

    /**
     * Beragadt csend őr (fő hurok, 250 ms): közvetlen módban fut a feldolgozás, de bemenet nem jut a kimenetre,
     * vagy egy RUNNING külső forrás mellett a capture pufferek pontosan nullák (Brave szünet -> folytatás).
     * Ilyenkor a belső állapotot naplózza, és az aqulify_sink felfüggesztésével (mint a pactl suspend-sink)
     * újratárgyaltatja a capture formátumát; elmaradt trigger-engedélyt is visszaállít.
     */
    void evaluateSilenceWatchdog() {
        const uint32_t cap = rtCaptureCalls_.load(std::memory_order_relaxed);
        const uint32_t pb = rtPlaybackCalls_.load(std::memory_order_relaxed);
        const uint32_t cp = rtCopied_.load(std::memory_order_relaxed);
        const uint32_t mm = rtMismatchQ_.load(std::memory_order_relaxed);
        const uint32_t ni = rtNoInputQ_.load(std::memory_order_relaxed);
        pw_silence_watchdog::Inputs in;
        in.nowMs = monoMs();
        in.directMode = !liveUpsActive_.load(std::memory_order_acquire) &&
                        playbackPtr_.load(std::memory_order_acquire) != nullptr;
        in.captureCalls = cap - wdLastCapture_;
        in.playbackCalls = pb - wdLastPlayback_;
        in.copied = cp - wdLastCopied_;
        const uint32_t iz = rtInZeroQ_.load(std::memory_order_relaxed);
        in.zeroInput = iz - wdLastInZero_;
        wdLastInZero_ = iz;
        in.feederRunning = hasRunningFeeder();
        const uint32_t dMm = mm - wdLastMismatch_, dNi = ni - wdLastNoInput_;
        wdLastCapture_ = cap; wdLastPlayback_ = pb; wdLastCopied_ = cp; wdLastMismatch_ = mm; wdLastNoInput_ = ni;

        const auto d = silenceWatchdog_.update(in);
        if (d.recovered) {
            std::cout << "[PipeWire] Beragadt csend megszűnt " << d.stuckMs << " ms után (" << d.attemptNo
                      << ". kísérlet).\n" << std::flush;
        }
        if (!d.stuck) {
            if (in.copied > 0 || !in.directMode) wdStuckMismatch_ = wdStuckNoInput_ = wdStuckCapture_ = wdStuckPlayback_ = 0;
            return;
        }
        wdStuckMismatch_ += dMm; wdStuckNoInput_ += dNi;
        wdStuckCapture_ += in.captureCalls; wdStuckPlayback_ += in.playbackCalls;
        if (!d.attempt) return;

        const bool triggerWasReady = playbackTriggerReady_.load(std::memory_order_acquire);
        // Napló-korlát: ha egy külső kliens szünet alatt mégis SPA_CHUNK_FLAG_EMPTY jelzővel küldene csendet,
        // csak az 1., majd a 4–8. (15 s+) kísérletek kerülnek a naplóba
        const bool logAttempt = d.attemptNo == 1 || (d.attemptNo >= 4 && d.attemptNo <= 8);
        if (logAttempt) {
            std::cout << "[PipeWire] Beragadt csend (közvetlen mód, " << d.stuckMs << " ms): capture="
                      << captureRate_.load(std::memory_order_relaxed) << " Hz, playback="
                      << playbackRate_.load(std::memory_order_relaxed) << " Hz, playbackStreaming="
                      << (playbackStreaming.load(std::memory_order_acquire) ? 1 : 0) << ", triggerReady="
                      << (triggerWasReady ? 1 : 0) << ", ownSink=" << ownSinkNodeId_.load(std::memory_order_acquire)
                      << "; ütemek: capture=" << wdStuckCapture_ << ", playback=" << wdStuckPlayback_
                      << ", ráta-eltérés=" << wdStuckMismatch_ << ", nincs bemenet=" << wdStuckNoInput_
                      << ", futó forrás=" << (in.feederRunning ? 1 : 0) << ", nulla bemenet=" << in.zeroInput
                      << "/" << in.copied
                      << " -> újraindítás (" << d.attemptNo << ".)\n" << std::flush;
        }
        // Közvetlen módban a playback-et a capture triggereli; az engedély csak hibánál/bontásnál eshet ki
        if (!triggerWasReady) playbackTriggerReady_.store(true, std::memory_order_release);
        captureMismatchTicks_ = 0;
        if (!suspendOwnCaptureNode(/*retrigger=*/true) && logAttempt) {
            std::cout << "[PipeWire] Beragadt csend: az aqulify_sink node nem érhető el, csak a capture indult újra.\n"
                      << std::flush;
        }
    }

    /**
     * Közvetlen módú ütemhibák ritkított naplója (fő hurok, 250 ms): csendes, eldobott és kimenet nélküli ütemek.
     * Az első esemény azonnal, utána legfeljebb 10 s-onként egy összegző sor kerül a naplóba.
     */
    void evaluateGapLog() {
        const uint32_t ni = rtNoInputQ_.load(std::memory_order_relaxed);
        const uint32_t ei = rtEmptyInQ_.load(std::memory_order_relaxed);
        const uint32_t dr = rtDroppedInQ_.load(std::memory_order_relaxed);
        const uint32_t no = rtNoOutQ_.load(std::memory_order_relaxed);
        const uint32_t mm = rtMismatchQ_.load(std::memory_order_relaxed);
        pw_silence_watchdog::GapCounts d;
        d.noInput = ni - glLastNoInput_;
        d.emptyIn = ei - glLastEmptyIn_;
        d.dropped = dr - glLastDropped_;
        d.noOutput = no - glLastNoOut_;
        d.mismatch = mm - glLastMismatch_;
        glLastNoInput_ = ni; glLastEmptyIn_ = ei; glLastDropped_ = dr; glLastNoOut_ = no; glLastMismatch_ = mm;
        pw_silence_watchdog::GapCounts sum;
        int64_t spanMs = 0;
        if (!gapLog_.update(monoMs(), d, sum, spanMs)) return;
        const pw_silence_watchdog::GapCounts& tot = gapLog_.total();
        std::cout << "[PipeWire] Közvetlen mód, ütemhiba " << (spanMs / 1000) << "." << ((spanMs % 1000) / 100)
                  << " s alatt: bemenet nélkül " << sum.noInput << ", üres bemenet " << sum.emptyIn
                  << ", eldobott bemenet " << sum.dropped << ", kimeneti puffer nélkül " << sum.noOutput
                  << ", ráta-eltérés " << sum.mismatch << " (indulás óta: " << tot.noInput << "/" << tot.emptyIn << "/"
                  << tot.dropped << "/" << tot.noOutput << "/" << tot.mismatch << ")\n" << std::flush;
    }

    /** A cél fizikai Audio/Sink csomópont valódi SPA_PARAM_Format mintavételének figyelése (fő hurok szála). */
    void unbindTargetSinkMonitor() {
        if (targetNodeProxy_) {
            spa_hook_remove(&targetNodeListener_);
            pw_proxy_destroy(reinterpret_cast<struct pw_proxy*>(targetNodeProxy_));
            targetNodeProxy_ = nullptr;
        }
        targetNodeId_ = 0;
        targetSinkRate_.store(0, std::memory_order_relaxed);
    }

    /** PipeWire globális vagy pw_node_info tulajdonságok kiolvasása egy külső Audio/Sink jelöltbe. */
    static void applySinkProps(pw_reconnect::SinkCandidate& sc, const struct spa_dict* props) {
        if (!props) return;
        if (const char* ps = spa_dict_lookup(props, PW_KEY_PRIORITY_SESSION)) sc.priority = std::atoi(ps);
        else if (const char* pd = spa_dict_lookup(props, PW_KEY_PRIORITY_DRIVER)) sc.priority = std::atoi(pd);
        if (const char* desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION); desc && *desc) {
            sc.description = desc;
            if (sc.description.size() > 200) sc.description.resize(200);
        }
        if (const char* ac = spa_dict_lookup(props, "alsa.card"); ac && *ac) {
            const int c = liveups::parseAlsaCardNumber(ac);
            if (c >= 0) sc.alsaCard = c;
        } else if (const char* aac = spa_dict_lookup(props, "api.alsa.card"); aac && *aac) {
            const int c = liveups::parseAlsaCardNumber(aac);
            if (c >= 0) sc.alsaCard = c;
        }
        if (sc.alsaCard < 0) {
            if (const char* ap = spa_dict_lookup(props, "api.alsa.path"); ap && *ap) {
                const int c = liveups::parseAlsaCardFromPath(ap);
                if (c >= 0) sc.alsaCard = c;
            } else if (const char* op = spa_dict_lookup(props, "object.path"); op && *op) {
                const int c = liveups::parseAlsaCardFromPath(op);
                if (c >= 0) sc.alsaCard = c;
            }
        }
        if (const char* aid = spa_dict_lookup(props, "alsa.id"); aid && *aid)
            sc.alsaId = aid;
        else if (const char* aaid = spa_dict_lookup(props, "api.alsa.card.id"); aaid && *aaid)
            sc.alsaId = aaid;
        if (const char* ar = spa_dict_lookup(props, "audio.allowed-rates"); ar && *ar) {
            auto rates = liveups::parseRatesList(ar);
            if (!rates.empty()) sc.allowedRates = std::move(rates);
        }
    }

    void bindTargetSinkMonitorByName(const std::string& targetName) {
        if (!registry_ || targetName.empty()) {
            unbindTargetSinkMonitor();
            return;
        }
        uint32_t foundId = 0;
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            for (const auto& [id, ks] : knownSinksById_) {
                if (ks.name == targetName) { foundId = id; break; }
            }
        }
        if (foundId == 0) {
            unbindTargetSinkMonitor();
            return;
        }
        if (targetNodeProxy_ && targetNodeId_ == foundId) return;
        unbindTargetSinkMonitor();
        auto* node = static_cast<struct pw_node*>(
            pw_registry_bind(registry_, foundId, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
        if (!node) return;
        static const struct pw_node_events nodeEvents = [] {
            pw_node_events e{};
            e.version = PW_VERSION_NODE_EVENTS;
            e.info = onTargetNodeInfo;
            e.param = onTargetNodeParam;
            return e;
        }();
        spa_zero(targetNodeListener_);
        pw_node_add_listener(node, &targetNodeListener_, &nodeEvents, this);
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            auto it = knownSinksById_.find(foundId);
            if (it != knownSinksById_.end()) it->second.enumFormatRates.clear();
        }
        uint32_t paramIds[2] = { SPA_PARAM_Format, SPA_PARAM_EnumFormat };
        pw_node_subscribe_params(node, paramIds, 2);
        targetNodeProxy_ = node;
        targetNodeId_ = foundId;
    }

    /** SPA_PARAM_EnumFormat objektumból a szűrt hardveres mintavételi frekvenciák kiolvasása (nyitott adapter-tartomány nélkül). */
    static std::vector<uint32_t> extractEnumFormatRates(const struct spa_pod* param) {
        std::vector<uint32_t> out;
        if (!param || !spa_pod_is_object(param)) return out;
        const struct spa_pod_prop* prop = spa_pod_find_prop(param, nullptr, SPA_FORMAT_AUDIO_rate);
        if (!prop) return out;
        const struct spa_pod* val = &prop->value;
        if (spa_pod_is_int(val)) {
            int32_t r = 0;
            if (spa_pod_get_int(val, &r) == 0 && r >= 8000 && r <= 768000) {
                out.push_back(static_cast<uint32_t>(r));
            }
            return out;
        }
        if (spa_pod_is_choice(val)) {
            const auto* ch = reinterpret_cast<const struct spa_pod_choice*>(val);
            if (ch->body.child.type != SPA_TYPE_Int) return out;
            const uint32_t bodyBytes = ch->pod.size > sizeof(struct spa_pod_choice_body)
                                           ? (ch->pod.size - sizeof(struct spa_pod_choice_body))
                                           : 0u;
            const uint32_t nVals = bodyBytes / sizeof(int32_t);
            const auto* vals = reinterpret_cast<const int32_t*>(SPA_POD_CHOICE_VALUES(ch));
            if (ch->body.type == SPA_CHOICE_None && nVals >= 1) {
                if (vals[0] >= 8000 && vals[0] <= 768000) out.push_back(static_cast<uint32_t>(vals[0]));
            } else if (ch->body.type == SPA_CHOICE_Enum && nVals >= 1) {
                const uint32_t start = (nVals > 1) ? 1u : 0u;
                for (uint32_t i = start; i < nVals; ++i) {
                    if (vals[i] >= 8000 && vals[i] <= 768000) out.push_back(static_cast<uint32_t>(vals[i]));
                }
            } else if (ch->body.type == SPA_CHOICE_Range && nVals >= 3) {
                out = liveups::expandHardwareRateRange(vals[1], vals[2]);
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    /** A cél pw_node teljes tulajdonságlistája (alsa.card, audio.allowed-rates stb. csak itt érkeznek meg!). */
    static void onTargetNodeInfo(void* data, const struct pw_node_info* info) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (!info || !info->props || self->targetNodeId_ == 0) return;
        std::lock_guard<std::mutex> lk(self->sinksMu_);
        auto it = self->knownSinksById_.find(self->targetNodeId_);
        if (it != self->knownSinksById_.end()) {
            applySinkProps(it->second, info->props);
        }
    }

    /** Az aktuális fizikai cél (vagy a legjobb ismert fizikai nyelő) SPA_PARAM_Format figyelésének frissítése (fő hurok). */
    void syncTargetSinkMonitor() {
        std::string monitorName = outputTarget();
        if (monitorName.empty() || pw_reconnect::isOwnAqulifyNode(monitorName, sinkName_) ||
            pw_reconnect::isDummyOrNullSink(monitorName)) {
            monitorName = resolvePhysicalTargetForLiveUps();
        }
        if (!monitorName.empty()) bindTargetSinkMonitorByName(monitorName);
    }

    static void onTargetNodeParam(void* data, int, uint32_t id, uint32_t, uint32_t, const struct spa_pod* param) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (id == SPA_PARAM_EnumFormat) {
            if (!param || self->targetNodeId_ == 0) return;
            const auto rates = extractEnumFormatRates(param);
            if (rates.empty()) return;
            std::lock_guard<std::mutex> lk(self->sinksMu_);
            auto it = self->knownSinksById_.find(self->targetNodeId_);
            if (it != self->knownSinksById_.end()) {
                auto& dst = it->second.enumFormatRates;
                dst.insert(dst.end(), rates.begin(), rates.end());
                std::sort(dst.begin(), dst.end());
                dst.erase(std::unique(dst.begin(), dst.end()), dst.end());
            }
            return;
        }
        if (id != SPA_PARAM_Format) return;
        if (!param) {
            self->targetSinkRate_.store(0, std::memory_order_relaxed);
            return;
        }
        struct spa_audio_info_raw info{};
        if (spa_format_audio_raw_parse(param, &info) >= 0 && info.rate > 0) {
            self->targetSinkRate_.store(info.rate, std::memory_order_relaxed);
            if (self->liveUpsActive_.load(std::memory_order_acquire) && self->loop && self->liveUpsEvent_) {
                pw_loop_signal_event(pw_main_loop_get_loop(self->loop), self->liveUpsEvent_);
            }
        }
    }

    void setLiveUpsGuardReason(const std::string& reason) {
        syncLiveUpsSafetyOff();
        std::lock_guard<std::mutex> lk(liveUpsGuardMu_);
        liveUpsGuardReason_ = reason;
    }

    /** A fő hurok szálán: a védőháló jelzőjének frissítése az őrző tiltásából (minden tiltás-változás után). */
    void syncLiveUpsSafetyOff() {
        liveUpsSafetyOff_.store(liveUpsGuard_.safetyOff(), std::memory_order_release);
    }

    void updateLiveBridgeRateGate() {
        const bool ok = liveUpsActive_.load(std::memory_order_acquire) &&
                        pw_live_ups::ratesMatchBridge(
                            captureRate_.load(std::memory_order_relaxed),
                            playbackRate_.load(std::memory_order_relaxed),
                            liveBridgeSrcRate_.load(std::memory_order_relaxed),
                            liveBridgeDstRate_.load(std::memory_order_relaxed));
        liveBridgeRateMatched_.store(ok, std::memory_order_release);
    }

    void startLiveUpsGuardTimer() {
        if (!loop || !liveUpsGuardTimer_) return;
        struct pw_loop* l = pw_main_loop_get_loop(loop);
        struct timespec iv{ 0, pw_live_ups::kGuardCheckIntervalMs * 1000000L };
        pw_loop_update_timer(l, liveUpsGuardTimer_, &iv, &iv, false);
    }

    void stopLiveUpsGuardTimer() {
        if (!loop || !liveUpsGuardTimer_) return;
        struct pw_loop* l = pw_main_loop_get_loop(loop);
        struct timespec zero{ 0, 0 };
        pw_loop_update_timer(l, liveUpsGuardTimer_, &zero, &zero, false);
    }

    /** Aktuálisan elérhető, érvényes külső fizikai céleszköz (üres, ha nincs biztonságos cél). */
    std::string resolvePhysicalTargetForLiveUps() {
        std::vector<pw_reconnect::SinkCandidate> known;
        {
            std::lock_guard<std::mutex> lk(sinksMu_);
            known.reserve(knownSinksById_.size());
            for (const auto& [id, ks] : knownSinksById_) known.push_back(ks);
        }
        std::string target = resolveMainTarget();
        if (mainOutputLocked()) return target;   // élő keresztváltó: más eszközre nem lép
        if (!pw_live_ups::hasValidPhysicalTarget(target, sinkName_)) {
            const std::string cur = outputTarget();
            if (pw_live_ups::hasValidPhysicalTarget(cur, sinkName_)) {
                for (const auto& ks : known) {
                    if (ks.name == cur) { target = cur; break; }
                }
            }
        }
        return pw_live_ups::hasValidPhysicalTarget(target, sinkName_) ? target : std::string();
    }

    /** Ráta-eltérés vagy hiányzó fizikai cél esetén tiszta visszalépés közvetlen módba (0,5x/2x védelem). */
    void fallbackLiveUpsToDirect(const pw_live_ups::FallbackKey& key, const char* reasonCode,
                                 const char* detailHu, pw_live_ups::GuardVerdict verdict) {
        const uint32_t capR = captureRate_.load(std::memory_order_relaxed);
        const uint32_t playR = playbackRate_.load(std::memory_order_relaxed);
        const uint32_t tSinkR = targetSinkRate_.load(std::memory_order_relaxed);
        const uint32_t clkR = tSinkR > 0 ? tSinkR : driverClockRate_.load(std::memory_order_relaxed);
        const uint32_t bSrc = liveUpsApplied_.srcRate;
        const uint32_t bDst = liveUpsApplied_.dstRate;
        stopLiveUpsGuardTimer();
        unbindTargetSinkMonitor();
        liveUpsGuard_.stopSession();
        if (key.valid()) liveUpsGuard_.blockKey(key, reasonCode, verdict);
        else liveUpsGuard_.setTransientReason(reasonCode);
        setLiveUpsGuardReason(reasonCode);
        liveBridgeRateMatched_.store(false, std::memory_order_release);
        liveBridgeSrcRate_.store(0, std::memory_order_relaxed);
        liveBridgeDstRate_.store(0, std::memory_order_relaxed);
        liveUpsActive_.store(false, std::memory_order_release);
        setCaptureDecoupledProps(false, 0);
        destroyPlaybackSafe();
        liveBridge_.stop();
        liveUpsApplied_ = LiveUpsRequest{};
        liveUpsAppliedTarget_.clear();
        createAndConnectPlayback();
        reconcileKeepAlive();
        std::cout << "[Felmintavételezés] Saját motor (rendszerhang) visszalépett közvetlen módba ("
                  << (detailHu && *detailHu ? detailHu : reasonCode)
                  << "; kért: " << bSrc << " -> " << bDst
                  << " Hz, capture=" << capR << " Hz, playback=" << playR
                  << " Hz, DAC=" << clkR << " Hz).\n";
    }

    /** A fő hurok szálán: az aktív szétválasztott híd ráta-invariánsának ellenőrzése. */
    void evaluateLiveUpsGuard() {
        if (!liveUpsActive_.load(std::memory_order_acquire) || !liveUpsApplied_.enable) return;
        updateLiveBridgeRateGate();
        const std::string target = resolvePhysicalTargetForLiveUps();
        if (!pw_live_ups::hasValidPhysicalTarget(target, sinkName_)) {
            fallbackLiveUpsToDirect(pw_live_ups::FallbackKey{}, "no_output_device",
                                    "nincs érvényes fizikai kimeneti eszköz", pw_live_ups::GuardVerdict::Ok);
            return;
        }
        const uint32_t tSinkR = targetSinkRate_.load(std::memory_order_relaxed);
        const uint32_t effectiveDacClock = tSinkR > 0 ? tSinkR : driverClockRate_.load(std::memory_order_relaxed);
        // Bemeneti szünet (#118): a forrás szünetel, nem jön bemenet. Ha a szünet előtti utolsó hang már elszólt (a kimeneti
        // gyűrű üres), a hidat újra előtöltésre állítjuk: addig csendet ad alulcsordulás-számlálás nélkül, és a
        // folytatáskor a teljes célpufferrel indul (nem üres gyűrűvel). Üres gyűrűnél, mert különben a benne maradt régi
        // hangra rakódna az új előtöltés, és a késleltetés tartósan megnőne. Az őrző a kiürülést nem számolja akadásnak.
        const bool inputIdle = liveUpsGuard_.inputIdle(monoMs(), liveLastInputMs_.load(std::memory_order_relaxed));
        if (inputIdle && liveBridge_.outAvailableFrames() == 0) liveBridge_.reprime();
        const auto verdict = liveUpsGuard_.evaluate(
            monoMs(),
            captureRate_.load(std::memory_order_relaxed),
            playbackRate_.load(std::memory_order_relaxed),
            effectiveDacClock,
            playbackStreaming.load(std::memory_order_acquire),
            dummyDriverAvailable_,
            captureDriverClockRate_.load(std::memory_order_relaxed),
            liveBridge_.loadCountersSnapshot(),   // végső védőháló: a T2 tünet számlálói (terv 4.5)
            inputIdle);
        if (verdict == pw_live_ups::GuardVerdict::FallbackMissingDummyDriver) {
            fallbackLiveUpsToDirect(pw_live_ups::FallbackKey{},
                                    pw_live_ups::verdictReasonCode(verdict),
                                    pw_live_ups::verdictDetailHu(verdict),
                                    verdict);
            loggedMissingDummyDriver_ = true;
            return;
        }
        if (verdict == pw_live_ups::GuardVerdict::FallbackCaptureMismatch ||
            verdict == pw_live_ups::GuardVerdict::FallbackPlaybackMismatch ||
            verdict == pw_live_ups::GuardVerdict::FallbackDacRateMismatch ||
            verdict == pw_live_ups::GuardVerdict::FallbackBridgeStarvation) {
            const pw_live_ups::FallbackKey key{
                target, liveUpsApplied_.srcRate, liveUpsApplied_.dstRate,
                static_cast<int>(liveUpsApplied_.opts.rateMode)
            };
            fallbackLiveUpsToDirect(key,
                                    pw_live_ups::verdictReasonCode(verdict),
                                    pw_live_ups::verdictDetailHu(verdict),
                                    verdict);
        }
    }

    static void onLiveUpsGuardTimer(void* data, uint64_t) {
        static_cast<AetherSinkNode*>(data)->evaluateLiveUpsGuard();
    }

    static bool sameLiveUpsConfig(const LiveUpsRequest& a, const LiveUpsRequest& b) {
        return a.enable == b.enable && a.srcRate == b.srcRate && a.dstRate == b.dstRate &&
               a.opts.rateMode == b.opts.rateMode &&
               a.opts.upsampleEngine == b.opts.upsampleEngine &&
               a.opts.upsamplePreset == b.opts.upsamplePreset &&
               a.opts.upsamplePrecision == b.opts.upsamplePrecision &&
               std::abs(a.opts.upsamplePhase - b.opts.upsamplePhase) < 1e-4 &&
               std::abs(a.opts.upsamplePassbandEnd - b.opts.upsamplePassbandEnd) < 1e-4 &&
               std::abs(a.opts.upsampleStopbandBegin - b.opts.upsampleStopbandBegin) < 1e-4 &&
               std::abs(a.opts.upsampleHeadroomDb - b.opts.upsampleHeadroomDb) < 1e-3f &&
               a.opts.upsampleTaps == b.opts.upsampleTaps &&
               a.opts.upsampleThreads == b.opts.upsampleThreads &&
               a.opts.dedicatedCore == b.opts.dedicatedCore;
    }

    /** A fő hurok szálán: a saját motoros rendszerhang-felmintavételezés be-/kikapcsolása és újrakonfigurálása. */
    static void onLiveUpsEvent(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        LiveUpsRequest want;
        bool resetGuard = false;
        bool retry = false;
        {
            std::lock_guard<std::mutex> lk(self->liveUpsMu_);
            want = self->liveUpsWanted_;
            resetGuard = self->liveUpsGuardResetWanted_;
            self->liveUpsGuardResetWanted_ = false;
            retry = self->liveUpsRetryWanted_;
            self->liveUpsRetryWanted_ = false;
        }
        if (resetGuard) {
            self->liveUpsGuard_.clearBlocked();
            self->setLiveUpsGuardReason("");
        }
        // „Újrapróbálás”: csak a védőháló tiltását oldja fel; ha a kérés él, a híd lejjebb újraépül.
        if (retry && self->liveUpsGuard_.retryAfterSafetyOff()) {
            self->setLiveUpsGuardReason("");
            std::cout << "[Felmintavételezés] Saját motor (rendszerhang): újrapróbálás a védőháló után.\n";
        }

        const std::string target = self->resolvePhysicalTargetForLiveUps();
        const bool targetChanged = pw_live_ups::needsPlaybackRebuildForTarget(
            self->liveUpsApplied_.enable, self->liveUpsAppliedTarget_, target);
        self->liveUpsGuard_.onTargetChanged(target);
        if (want.enable) {
            self->liveUpsGuard_.onRateModeChanged(static_cast<int>(want.opts.rateMode));
        }
        self->syncLiveUpsSafetyOff();   // a kimenet- vagy módváltás a tiltást (és a jelzőt) is törölheti

        if (want.enable) {
            // Visszacsatolás-védelem: érvényes külső fizikai kimenet nélkül nem lépünk szétválasztott módba
            if (!pw_live_ups::hasValidPhysicalTarget(target, self->sinkName_)) {
                if (self->liveUpsApplied_.enable) {
                    self->fallbackLiveUpsToDirect(pw_live_ups::FallbackKey{}, "no_output_device",
                                                  "nincs érvényes fizikai kimeneti eszköz",
                                                  pw_live_ups::GuardVerdict::Ok);
                } else {
                    self->liveUpsGuard_.setTransientReason("no_output_device");
                    self->setLiveUpsGuardReason("no_output_device");
                }
                return;
            }
            // Két órajel-sziget feltétele: a PipeWire-ben jelen kell lennie a Dummy-Driver csomópontnak
            if (!self->dummyDriverAvailable_) {
                if (self->liveUpsApplied_.enable) {
                    self->fallbackLiveUpsToDirect(
                        pw_live_ups::FallbackKey{},
                        pw_live_ups::verdictReasonCode(pw_live_ups::GuardVerdict::FallbackMissingDummyDriver),
                        pw_live_ups::verdictDetailHu(pw_live_ups::GuardVerdict::FallbackMissingDummyDriver),
                        pw_live_ups::GuardVerdict::FallbackMissingDummyDriver);
                    self->loggedMissingDummyDriver_ = true;
                } else {
                    self->liveUpsGuard_.setTransientReason("rate_mismatch");
                    self->setLiveUpsGuardReason("rate_mismatch");
                    if (!self->loggedMissingDummyDriver_) {
                        self->loggedMissingDummyDriver_ = true;
                        std::cout << "[Felmintavételezés] Saját motor (rendszerhang) visszalépett közvetlen módba ("
                                  << pw_live_ups::verdictDetailHu(pw_live_ups::GuardVerdict::FallbackMissingDummyDriver)
                                  << "; kért: " << want.srcRate << " -> " << want.dstRate << " Hz).\n";
                    }
                }
                return;
            }
            // Ping-pong védelem: ha erre a (kimenet, forrás->cél, rateMode) négyesre az őrző már visszalépett,
            // nem indítjuk újra ciklikusan, csak megtartjuk az őszinte ok-kódot
            const pw_live_ups::FallbackKey key{
                target, want.srcRate, want.dstRate, static_cast<int>(want.opts.rateMode)
            };
            if (self->liveUpsGuard_.isBlocked(key)) {
                self->setLiveUpsGuardReason(self->liveUpsGuard_.lastReason());
                return;
            }
            if (!targetChanged && sameLiveUpsConfig(want, self->liveUpsApplied_)) {
                self->evaluateLiveUpsGuard();
                return;
            }
        } else {
            // A forrás munkamenete véget ért: a tartós akadás miatti tiltás a következő forrásnál újrapróbálható (#118)
            if (self->liveUpsGuard_.onSourceSessionEnded()) self->setLiveUpsGuardReason("");
            if (!self->liveUpsApplied_.enable) {
                if (self->liveUpsGuard_.lastReason() == "no_output_device" ||
                    (!self->dummyDriverAvailable_ && self->liveUpsGuard_.lastReason() == "rate_mismatch")) {
                    self->liveUpsGuard_.setTransientReason("");
                    self->setLiveUpsGuardReason("");
                    self->loggedMissingDummyDriver_ = false;
                }
                return;
            }
        }

        // Ha mindkét állapot aktív, a kimeneti eszköz ÉS a célmintavétel (dstRate) nem változott, a playback stream maradhat,
        // de a liveBridge_ újrakonfigurálása előtt megvárjuk a futó RT capture/playback hívásokat!
        if (!targetChanged && want.enable && self->liveUpsApplied_.enable && want.dstRate == self->liveUpsApplied_.dstRate) {
            self->liveBridgeRateMatched_.store(false, std::memory_order_release);
            self->liveUpsActive_.store(false, std::memory_order_release);
            self->waitRtIdle(self->captureInFlight_, "capture");
            self->waitRtIdle(self->playbackInFlight_, "playback");
            if (self->liveBridge_.configure(want.srcRate, want.dstRate, want.opts) && self->liveBridge_.start()) {
                self->liveUpsApplied_ = want;
                self->setCaptureDecoupledProps(true, want.srcRate);
                self->liveBridgeSrcRate_.store(want.srcRate, std::memory_order_relaxed);
                self->liveBridgeDstRate_.store(want.dstRate, std::memory_order_relaxed);
                self->liveUpsGuard_.resetSession(monoMs(), want.srcRate, want.dstRate);
                self->setLiveUpsGuardReason("");
                self->liveUpsActive_.store(true, std::memory_order_release);
                self->updateLiveBridgeRateGate();
                self->startLiveUpsGuardTimer();
                std::cout << "[Felmintavételezés] Saját motor (rendszerhang) frissítve: " << want.srcRate << " -> "
                          << want.dstRate << " Hz ("
                          << audioopt::upsampleEngineLabel(want.opts.upsampleEngine)
                          << ").\n";
                self->evaluateLiveUpsGuard();
                return;
            }
        }

        // Üzemmód-, kimenet- vagy célmintavétel-váltás: a playback streamet szálbiztosan leállítjuk, majd az új módban/céllal nyitjuk újra
        self->stopLiveUpsGuardTimer();
        self->unbindTargetSinkMonitor();
        self->liveUpsGuard_.stopSession();
        self->liveBridgeRateMatched_.store(false, std::memory_order_release);
        self->liveBridgeSrcRate_.store(0, std::memory_order_relaxed);
        self->liveBridgeDstRate_.store(0, std::memory_order_relaxed);
        self->liveUpsActive_.store(false, std::memory_order_release);
        self->destroyPlaybackSafe();
        if (want.enable) {
            self->liveUpsApplied_ = want;
            self->liveUpsAppliedTarget_ = target;
            const bool bridgeOk = self->liveBridge_.configure(want.srcRate, want.dstRate, want.opts) &&
                                  self->liveBridge_.start();
            if (!bridgeOk) {
                self->setCaptureDecoupledProps(false, 0);
                self->liveUpsApplied_ = LiveUpsRequest{};
                self->liveUpsAppliedTarget_.clear();
                self->createAndConnectPlayback();
                std::cerr << "[Felmintavételezés] A saját motoros híd nem indítható; visszatérés alapmódba.\n";
                return;
            }
            // A capture stream (aqulify_sink) külön órajel-szigeten (Dummy-Driver) marad a forrás natív mintavételén
            self->setCaptureDecoupledProps(true, want.srcRate);
            self->bindTargetSinkMonitorByName(target);
            self->liveBridgeSrcRate_.store(want.srcRate, std::memory_order_relaxed);
            self->liveBridgeDstRate_.store(want.dstRate, std::memory_order_relaxed);
            self->liveUpsGuard_.resetSession(monoMs(), want.srcRate, want.dstRate);
            self->setLiveUpsGuardReason("");
            self->liveUpsActive_.store(true, std::memory_order_release);
            self->reconcileKeepAlive();
            self->updateLiveBridgeRateGate();
            if (!self->createAndConnectPlayback()) {
                self->unbindTargetSinkMonitor();
                self->liveUpsGuard_.stopSession();
                self->liveBridgeRateMatched_.store(false, std::memory_order_release);
                self->liveBridgeSrcRate_.store(0, std::memory_order_relaxed);
                self->liveBridgeDstRate_.store(0, std::memory_order_relaxed);
                self->liveUpsActive_.store(false, std::memory_order_release);
                self->setCaptureDecoupledProps(false, 0);
                self->waitRtIdle(self->captureInFlight_, "capture");
                self->liveBridge_.stop();
                self->liveUpsApplied_ = LiveUpsRequest{};
                self->liveUpsAppliedTarget_.clear();
                self->createAndConnectPlayback();
                self->reconcileKeepAlive();
                std::cerr << "[Felmintavételezés] A szétválasztott kimeneti stream nem indítható; visszatérés alapmódba.\n";
                return;
            }
            self->startLiveUpsGuardTimer();
            std::cout << "[Felmintavételezés] Saját motor (rendszerhang): " << want.srcRate << " -> "
                      << want.dstRate << " Hz ("
                      << audioopt::upsampleEngineLabel(want.opts.upsampleEngine)
                      << ", kimenet: " << target << ").\n";
        } else {
            self->setCaptureDecoupledProps(false, 0);
            self->liveBridge_.stop();
            self->liveUpsApplied_ = LiveUpsRequest{};
            self->liveUpsAppliedTarget_.clear();
            self->createAndConnectPlayback();
            self->reconcileKeepAlive();
            std::cout << "[Felmintavételezés] Saját motor (rendszerhang): ki (visszatérés közvetlen módba).\n";
        }
    }

    /** Egy jelen lévő külső nyelő csomópont-azonosítója név szerint (0: nincs); a keep, ha az is ilyen nevű (fő hurok). */
    uint32_t presentSinkId(const std::string& name, uint32_t keep) {
        std::lock_guard<std::mutex> lk(sinksMu_);
        uint32_t found = 0;
        for (const auto& [id, ks] : knownSinksById_) {
            if (ks.name != name) continue;
            found = id;
            if (id == keep) break;
        }
        return found;
    }

    /** Megjelent vagy eltűnt egy külső nyelő: a további kimenetek streamjeinek összevetése (fő hurok). */
    void signalZones() {
        if (loop && zoneEvent_) pw_loop_signal_event(pw_main_loop_get_loop(loop), zoneEvent_);
    }

    /**
     * A fő hurok szálán: a kívánt céleszközöknek megfelelő streamek létrehozása / megszüntetése. Stream csak jelen lévő
     * céleszközhöz készül: a hiányzó cél kimenete néma, és ha az eszköz megjön (vagy visszajön), új streamet kap.
     */
    static void onZoneEvent(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        std::array<std::string, kExtraZones> want;
        {
            std::lock_guard<std::mutex> lk(self->zoneMutex_);
            want = self->wantedTargets_;
        }
        for (int k = 0; k < kExtraZones; ++k) {
            ZoneStream& z = *self->zones_[k];
            const uint32_t id = want[k].empty() ? 0 : self->presentSinkId(want[k], z.targetId);
            if (z.stream && z.target == want[k] && z.targetId == id && z.createdQuality == audioopt::resampleQuality().load() &&
                z.createdDecoupled == self->playbackDecoupled_) continue;
            if (z.stream) {
                pw_stream_destroy(z.stream);
                z.stream = nullptr;
                z.streaming = false;
                std::cout << "[PipeWire] " << (k + 2) << ". kimenet leállítva (" << z.target << ")\n";
            }
            const bool newlyMissing = id == 0 && !want[k].empty() && (z.target != want[k] || z.targetId != 0);
            z.target = want[k];
            z.targetId = id;
            if (id != 0) self->createZoneStream(z);
            else if (newlyMissing) std::cout << "[PipeWire] " << (k + 2) << ". kimenet: a céleszköz nincs jelen, néma (" << z.target << ")\n";
        }
    }

    void createZoneStream(ZoneStream& z) {
        const std::string name = sinkName_ + "_zone" + std::to_string(z.index + 1) + "_output";
        const std::string desc = description_ + " – " + std::to_string(z.index + 1) + ". kimenet";
        struct pw_properties* props = pw_properties_new(
            PW_KEY_MEDIA_CLASS, "Stream/Output/Audio",
            PW_KEY_NODE_NAME, name.c_str(),
            PW_KEY_NODE_DESCRIPTION, desc.c_str(),
            PW_KEY_NODE_GROUP, group_.c_str(),           // egy ütemező: az órajelek eltérését a PipeWire kezeli
            PW_KEY_TARGET_OBJECT, z.target.c_str(),
            PW_KEY_NODE_DONT_RECONNECT, "true",          // a céleszköz eltűnésekor nem szól máshol
            "node.dont-fallback", "true",                // ha a céleszköz (még) nem köthető, nem az alapértelmezettre köt
            "node.linger", "true",                       // hanem kapcsolat nélkül megvárja
            PW_KEY_NODE_PASSIVE, "true",
            PW_KEY_AUDIO_CHANNELS, "2",
            SPA_KEY_AUDIO_POSITION, "FL,FR",
            PW_KEY_MEDIA_ROLE, "DSP",
            nullptr);
        // Soha nem kötődik a saját virtuális eszközünkre. Szétválasztott módban elmarad (ahogy a fő kimenetnél is), mert a
        // link-group a capture ütemezőjére húzná a kimenetet; ott a jelen lévő, külső céleszköz a visszacsatolás-védelem.
        if (!playbackDecoupled_) pw_properties_set(props, PW_KEY_NODE_LINK_GROUP, group_.c_str());
        z.createdDecoupled = playbackDecoupled_;
        z.createdQuality = audioopt::resampleQuality().load();
        if (z.createdQuality >= 0) pw_properties_set(props, "resample.quality", std::to_string(z.createdQuality).c_str());
        applyLatencyProp(props);
        z.stream = pw_stream_new(core, name.c_str(), props);
        if (!z.stream) {
            std::cerr << "[PipeWire] a(z) " << (z.index + 1) << ". kimenet streamje nem hozható létre\n";
            return;
        }
        static const struct pw_stream_events zoneEvents = [] {
            pw_stream_events e{};
            e.version = PW_VERSION_STREAM_EVENTS;
            e.process = onZoneProcess;
            e.state_changed = onZoneState;
            e.param_changed = onZoneParamChanged;
            return e;
        }();
        pw_stream_add_listener(z.stream, &z.listener, &zoneEvents, &z);
        uint8_t buf[1024];
        struct spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32P;
        info.channels = 2;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
        const struct spa_pod* params[1] = { spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info) };
        z.fresh = true;
        z.rate = 0;
        z.underruns = 0;
        if (pw_stream_connect(z.stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                              static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                                           PW_STREAM_FLAG_RT_PROCESS),
                              params, 1) < 0) {
            std::cerr << "[PipeWire] a(z) " << (z.index + 1) << ". kimenet nem csatlakoztatható\n";
            pw_stream_destroy(z.stream);
            z.stream = nullptr;
            return;
        }
        std::cout << "[PipeWire] " << (z.index + 1) << ". kimenet: " << z.target << "\n";
    }

    static void onZoneState(void* data, enum pw_stream_state, enum pw_stream_state state, const char* error) {
        auto* z = static_cast<ZoneStream*>(data);
        z->streaming = (state == PW_STREAM_STATE_STREAMING);
        if (state == PW_STREAM_STATE_ERROR)
            std::cerr << "[PipeWire] " << (z->index + 1) << ". kimenet hiba: " << (error ? error : "") << "\n";
    }

    static void onZoneParamChanged(void* data, uint32_t id, const struct spa_pod* param) {
        if (!param || id != SPA_PARAM_Format) return;
        struct spa_audio_info_raw info{};
        if (spa_format_audio_raw_parse(param, &info) >= 0) static_cast<ZoneStream*>(data)->rate.store(info.rate, std::memory_order_relaxed);
    }

    /** A gráf-ütem azonosítója: az ütemező órája az ütem kezdetén, a gráf minden streamjénél azonos (valós idejű szál). */
    static int64_t graphCycle(struct pw_stream* s) {
        struct pw_time t{};
        return pw_stream_get_time_n(s, &t, sizeof(t)) == 0 ? t.now : 0;
    }

    /** A további kimenet saját valós idejű szála: a közös pufferből olvas, az ütem azonosítójából számolt helyről. */
    static void onZoneProcess(void* data) {
        auto* z = static_cast<ZoneStream*>(data);
        struct pw_buffer* out = pw_stream_dequeue_buffer(z->stream);
        if (!out) return;
        struct spa_buffer* ob = out->buffer;
        if (ob->n_datas < 2 || !ob->datas[0].data || !ob->datas[1].data) {
            pw_stream_queue_buffer(z->stream, out);
            return;
        }
        float* L = static_cast<float*>(ob->datas[0].data);
        float* R = static_cast<float*>(ob->datas[1].data);
        const uint32_t maxFrames = std::min(ob->datas[0].maxsize, ob->datas[1].maxsize) / sizeof(float);
        uint32_t n = out->requested ? std::min<uint32_t>(static_cast<uint32_t>(out->requested), maxFrames) : 0;
        if (n == 0) n = std::min<uint32_t>(1024, maxFrames);

        if (z->fresh.exchange(false)) z->reader.reset();
        const auto res = z->reader.read(*z->owner->bus_, z->index, graphCycle(z->stream), n, z->rate.load(std::memory_order_relaxed), L, R);
        if (res.audible) {
            if (res.fill < z->availMin.load(std::memory_order_relaxed)) z->availMin.store(res.fill, std::memory_order_relaxed);
            if (res.fill > z->availMax.load(std::memory_order_relaxed)) z->availMax.store(res.fill, std::memory_order_relaxed);
        }
        if (res.underrun) z->underruns.fetch_add(1, std::memory_order_relaxed);
        z->reads.fetch_add(1, std::memory_order_relaxed);
        z->lastN.store(n, std::memory_order_relaxed);
        for (uint32_t i = 0; i < 2; ++i) {
            ob->datas[i].chunk->offset = 0;
            ob->datas[i].chunk->size = n * sizeof(float);
            ob->datas[i].chunk->stride = sizeof(float);
        }
        pw_stream_queue_buffer(z->stream, out);
    }

    /** A kért pufferméret a létrehozandó hangfolyam tulajdonságai közé (node.latency = N/mintavétel). */
    void applyLatencyProp(struct pw_properties* props, uint32_t rateOverride = 0) const {
        const uint32_t n = latencyReq_.load();
        const uint32_t r = rateOverride > 0 ? rateOverride : sampleRate.load();
        if (n > 0 && r > 0) pw_properties_setf(props, PW_KEY_NODE_LATENCY, "%u/%u", n, r);
    }

    /** A fő hurok szálán: a pufferméret frissítése a meglévő hangfolyamokon, az ébren tartás be / ki. */
    static void onOptsEvent(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        const uint32_t n = self->latencyReq_.load();
        if (n != self->appliedLatency_) {
            self->appliedLatency_ = n;
            const uint32_t req = n > 0 ? n : self->autoLatency_.load();
            const bool dec = self->liveUpsActive_.load(std::memory_order_acquire);
            const uint32_t capRate = pw_live_ups::computeStreamLatencyRate(
                dec, /*isCapture=*/true,
                self->captureRate_.load(std::memory_order_relaxed),
                self->playbackRate_.load(std::memory_order_relaxed),
                self->liveBridgeSrcRate_.load(std::memory_order_relaxed),
                self->liveBridgeDstRate_.load(std::memory_order_relaxed),
                self->sampleRate.load(std::memory_order_relaxed));
            const uint32_t pbRate = pw_live_ups::computeStreamLatencyRate(
                dec, /*isCapture=*/false,
                self->captureRate_.load(std::memory_order_relaxed),
                self->playbackRate_.load(std::memory_order_relaxed),
                self->liveBridgeSrcRate_.load(std::memory_order_relaxed),
                self->liveBridgeDstRate_.load(std::memory_order_relaxed),
                self->sampleRate.load(std::memory_order_relaxed));
            auto updateStreamLat = [req](struct pw_stream* st, uint32_t rate) {
                if (!st) return;
                char val[32];
                std::snprintf(val, sizeof(val), "%u/%u", req, rate);
                struct spa_dict_item item = SPA_DICT_ITEM_INIT(PW_KEY_NODE_LATENCY, val);
                struct spa_dict dict = SPA_DICT_INIT(&item, 1);
                pw_stream_update_properties(st, &dict);
            };
            updateStreamLat(self->capture, capRate);
            self->captureLatencyTouched_ = true;
            updateStreamLat(self->playback, pbRate);
            updateStreamLat(self->keepAlive_, pbRate);
            for (auto& z : self->zones_) if (z && z->stream) updateStreamLat(z->stream, pbRate);
            std::cout << "[PipeWire] Pufferméret: " << (n ? std::to_string(n) + " minta" : std::string("automatikus")) << "\n";
        }
        self->reconcileKeepAlive();
        onZoneEvent(data, 0);   // az újramintavételezés minősége változhatott
    }

    /**
     * A keepAlive stream állapotának összevetése a KeepAlivePolicy döntésével (csak a fő hurok szálán).
     * A külső Stream/Output/Audio állapot minden híváskor frissen számítódik újra a regiszterből (nincs számláló).
     */
    void reconcileKeepAlive() {
        pw_keepalive::KeepAliveInputs in{};
        in.nowMs = monoMs();
        in.userWanted = keepAwakeWanted_.load(std::memory_order_acquire);
        in.rateFollow = rateFollow_.load(std::memory_order_acquire);
        in.playerSuppressed = playerKeepAliveSuppressed_.load(std::memory_order_acquire);
        in.liveUpsampleActive = liveUpsActive_.load(std::memory_order_acquire);
        in.hasExternalStream = pw_keepalive::hasExternalAudioOutputStream(registryOutputStreams_);
        in.externalAudioActive = (keepAlive_ == nullptr) && playbackStreaming.load(std::memory_order_acquire);
        in.liveRateForced = liveRateForced_.load(std::memory_order_acquire);
        const auto d = keepAlivePolicy_.evaluate(in);
        if (d.logUserChange) {
            std::cout << "[PipeWire] Hangkártya ébren tartása: " << (d.userEnabled ? "be" : "ki") << "\n" << std::flush;
        }
        if (d.shouldRun && !keepAlive_) {
            createKeepAlive(/*silent=*/true);
        } else if (!d.shouldRun && keepAlive_) {
            destroyKeepAlive(/*silent=*/true);
        }
    }

    /** Tartós gráf-mintavétel-váltás naplózása hiszterézissel (1,2 s), tranziens villanások elnyomásával (fő hurok). */
    void reconcileRateLog() {
        const uint32_t cur = graphRate.load(std::memory_order_relaxed);
        if (cur == 0) return;
        int logged = 0;
        if (rateChangeLogger_.update(static_cast<int>(cur), static_cast<uint64_t>(monoMs()), logged)) {
            const uint32_t prev = lastLoggedGraphRate_;
            lastLoggedGraphRate_ = static_cast<uint32_t>(logged);
            if (prev > 0 && prev != lastLoggedGraphRate_) {
                std::cout << "[PipeWire] Mintavétel-követés: " << prev << " → " << lastLoggedGraphRate_ << " Hz\n" << std::flush;
            }
        }
    }

    /**
     * A DSP-láncok előkészítése egy új feldolgozási mintavételre (param_changed, nem valós idejű szál): az EQ új
     * FIR-rangú példányát itt foglaljuk le, a feldolgozó visszahívás csak átveszi (setSampleRateRT). A sampleRate
     * tárolása (release) ez után jöjjön, hogy a feldolgozó szál már a kész példányt lássa.
     */
    void prepareDspRate(uint32_t rate) {
        if (rate == 0) return;
        const bool ok = chain.prepareSampleRate(rate);
        multi_.prepareSampleRate(rate);
        if (rate != lastPreparedDspRate_) {
            lastPreparedDspRate_ = rate;
            const char* onRt = "ismeretlen (még nem futott)";
            if (playbackRtThreadKnown_.load(std::memory_order_acquire))
                onRt = pthread_equal(pthread_self(), playbackRtThread_.load(std::memory_order_relaxed)) ? "IGEN" : "nem";
            std::cout << "[PipeWire] DSP előkészítve " << rate << " Hz-re (EQ FIR-rang "
                      << ee::Equalizer::firRankFor(rate) << (ok ? "" : ", foglalás sikertelen: a régi rang marad")
                      << "); a feldolgozó szálon: " << onRt << "\n" << std::flush;
        }
    }

    /**
     * Ébren tartás: csendes, nem passzív hangfolyam a saját virtuális eszközünkre (nem a link-group tagja, így a
     * WirePlumber rá köti). Amíg szól, a lánc fut, és a hangkártya nem függesztődik fel.
     */
    void createKeepAlive(bool silent = false) {
        if (keepAlive_ || !core) return;
        struct pw_properties* props = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Audio",
            PW_KEY_MEDIA_CATEGORY, "Playback",
            PW_KEY_NODE_NAME, (sinkName_ + "_keepalive").c_str(),
            PW_KEY_NODE_DESCRIPTION, (description_ + " – ébren tartás").c_str(),
            PW_KEY_APP_NAME, "Aqulify",
            PW_KEY_TARGET_OBJECT, sinkName_.c_str(),
            PW_KEY_NODE_DONT_RECONNECT, "true",
            PW_KEY_AUDIO_CHANNELS, "2",
            SPA_KEY_AUDIO_POSITION, "FL,FR",
            nullptr);
        applyLatencyProp(props);
        keepAlive_ = pw_stream_new(core, (sinkName_ + "_keepalive").c_str(), props);
        if (!keepAlive_) return;
        static const struct pw_stream_events events = [] {
            pw_stream_events e{};
            e.version = PW_VERSION_STREAM_EVENTS;
            e.process = onKeepAliveProcess;
            e.state_changed = onKeepAliveState;
            return e;
        }();
        spa_zero(keepAliveListener_);
        pw_stream_add_listener(keepAlive_, &keepAliveListener_, &events, this);
        uint8_t buf[1024];
        struct spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32P;
        info.channels = 2;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
        const struct spa_pod* params[1] = { spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info) };
        if (pw_stream_connect(keepAlive_, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                              static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                                           PW_STREAM_FLAG_RT_PROCESS),
                              params, 1) < 0) {
            pw_stream_destroy(keepAlive_);
            keepAlive_ = nullptr;
            std::cerr << "[PipeWire] az ébren tartó hangfolyam nem csatlakoztatható\n";
            return;
        }
        if (!silent) std::cout << "[PipeWire] Hangkártya ébren tartása: be\n";
    }

    void destroyKeepAlive(bool silent = false) {
        if (!keepAlive_) return;
        pw_stream_destroy(keepAlive_);
        keepAlive_ = nullptr;
        keepAliveStreaming_ = false;
        if (!silent) std::cout << "[PipeWire] Hangkártya ébren tartása: ki\n" << std::flush;
    }

    /**
     * Lejátszó stream létrehozása és csatlakoztatása (a fő hurok szálán: induláskor és újracsatlakozáskor).
     * sameDevice: a stream ugyanarra a rendben működő eszközre épül újra (a keresztváltó be- vagy kikapcsolása). Ilyenkor a
     * capture formátuma érvényes marad, és nem kap Suspend parancsot: PipeWire 1.6.2-n az a szóló forrás egyik csatornájának
     * összekötését paused állapotban hagyta, ha a forrást más is hallgatta, és az a csatorna néma maradt.
     */
    bool createAndConnectPlayback(bool sameDevice = false) {
        if (!core) return false;
        const std::string target = resolveMainTarget();
        const bool locked = mainOutputLocked();

        const bool decoupled = pw_live_ups::canUseDecoupledPlayback(
            liveUpsApplied_.enable, liveUpsApplied_.dstRate, target, sinkName_, dummyDriverAvailable_);
        if (decoupled != playbackDecoupled_) {   // a további kimenetek a fő kimenettel együtt váltanak ütemezőt
            playbackDecoupled_ = decoupled;
            onZoneEvent(this, 0);
        }
        if (locked) {
            if (target.empty()) {
                // Hangszóróvédelem: az eszköze nélkül a fő kimenetnek nincs streamje; ha az eszköz megjön, az
                // onRegistryGlobal újracsatlakoztat
                { std::lock_guard<std::mutex> lk(diagMu_); outputTarget_.clear(); }
                playbackState.store(static_cast<int>(PW_STREAM_STATE_UNCONNECTED), std::memory_order_relaxed);
                if (!mainHeldLogged_) std::cout << "[PipeWire] Élő keresztváltó: a fő kimenet eszköze nincs jelen, néma, amíg vissza nem jön.\n" << std::flush;
                mainHeldLogged_ = true;
                return true;
            }
            std::lock_guard<std::mutex> lk(targetMu_);
            if (preferredTarget_.empty()) preferredTarget_ = target;   // az első cél marad a kimenet eszköze
        }
        if (mainHeldLogged_) std::cout << "[PipeWire] A fő kimenet eszköze: " << target << "\n" << std::flush;
        mainHeldLogged_ = false;
        struct pw_properties* pprops = pw_properties_new(
            PW_KEY_MEDIA_CLASS, "Stream/Output/Audio",
            PW_KEY_NODE_NAME, (sinkName_ + "_output").c_str(),
            PW_KEY_NODE_DESCRIPTION, aq_i18n::fmt(aq_i18n::Msg::pw_outputNode, { { "name", description_ } }).c_str(),
            PW_KEY_NODE_PASSIVE, decoupled ? "false" : "true",
            PW_KEY_AUDIO_CHANNELS, "2",
            SPA_KEY_AUDIO_POSITION, "FL,FR",
            PW_KEY_MEDIA_ROLE, "DSP",
            nullptr);
        if (!decoupled) {
            if (playbackCreatedOnce_ && !sameDevice) suspendOwnCaptureNode(/*retrigger=*/false);
            pw_properties_set(pprops, PW_KEY_NODE_GROUP, group_.c_str());
            pw_properties_set(pprops, PW_KEY_NODE_LINK_GROUP, group_.c_str());
        } else {
            // Szétválasztott mód (2 külön PipeWire driver-sziget): a capture ilyenkor a Dummy-Driver csoportjában van
            // (setCaptureDecoupledProps), így a capture (@ srcRate) és a playback (fizikai DAC @ dstRate) független
            // órajelen fut. A node.group a további kimenetekkel közös: azok a playback ütemezőjén és rátáján futnak.
            pw_properties_set(pprops, PW_KEY_NODE_GROUP, group_.c_str());
            // Visszacsatolás-védelem: target garantáltan validált fizikai nyelő + node.dont-reconnect = true.
            pw_properties_setf(pprops, PW_KEY_NODE_FORCE_RATE, "%u", liveUpsApplied_.dstRate);
            pw_properties_set(pprops, PW_KEY_NODE_DONT_RECONNECT, "true");
        }
        if (!target.empty()) pw_properties_set(pprops, PW_KEY_TARGET_OBJECT, target.c_str());
        if (locked) {   // mint a további kimeneteknél: a WirePlumber se kösse máshová, ha az eszköz eltűnik
            pw_properties_set(pprops, PW_KEY_NODE_DONT_RECONNECT, "true");
            pw_properties_set(pprops, "node.dont-fallback", "true");
            pw_properties_set(pprops, "node.linger", "true");
        }
        { std::lock_guard<std::mutex> lk(diagMu_); outputTarget_ = target; }
        syncTargetSinkMonitor();
        applyLatencyProp(pprops, decoupled ? liveUpsApplied_.dstRate : 0);
        // Lokális mutatóval hozzuk létre és csatlakoztatjuk; trigger engedélyezés csak sikeres connect után!
        struct pw_stream* s = pw_stream_new(core, (sinkName_ + "_output").c_str(), pprops);
        if (!s) return false;

        static const struct pw_stream_events playbackEvents = [] {
            pw_stream_events e{};
            e.version = PW_VERSION_STREAM_EVENTS;
            e.process = onPlaybackProcess;
            e.state_changed = onPlaybackState;
            e.param_changed = onPlaybackParamChanged;
            return e;
        }();
        spa_zero(playbackListener);
        pw_stream_add_listener(s, &playbackListener, &playbackEvents, this);

        uint8_t buf[1024];
        struct spa_audio_info_raw info{};
        info.format = SPA_AUDIO_FORMAT_F32P;
        info.channels = 2;
        info.position[0] = SPA_AUDIO_CHANNEL_FL;
        info.position[1] = SPA_AUDIO_CHANNEL_FR;
        if (decoupled) info.rate = liveUpsApplied_.dstRate;
        struct spa_pod_builder b2 = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
        const struct spa_pod* pparams[1] = { spa_format_audio_raw_build(&b2, SPA_PARAM_EnumFormat, &info) };
        int pflags = PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS;
        if (!decoupled) pflags |= PW_STREAM_FLAG_TRIGGER;
        playbackTriggerReady_.store(false, std::memory_order_release);
        playback = s;
        playbackPtr_.store(s, std::memory_order_release);
        if (pw_stream_connect(s, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                              static_cast<pw_stream_flags>(pflags),
                              pparams, 1) < 0) {
            playbackPtr_.store(nullptr, std::memory_order_release);
            playback = nullptr;
            waitRtIdle(playbackInFlight_, "playback");
            pw_stream_destroy(s);
            return false;
        }
        playbackTriggerReady_.store(!decoupled, std::memory_order_release);
        playbackCreatedOnce_ = true;
        return true;
    }

    /** Egyszeri (one-shot) újracsatlakozási időzítő ütemezése a PipeWire fő hurkában. */
    void scheduleReconnect(int delayMs) {
        if (!loop || !reconnectTimer_ || delayMs <= 0) return;
        struct pw_loop* l = pw_main_loop_get_loop(loop);
        struct timespec val{ static_cast<time_t>(delayMs / 1000), static_cast<long>((delayMs % 1000) * 1000000L) };
        struct timespec zero{ 0, 0 };
        pw_loop_update_timer(l, reconnectTimer_, &val, &zero, false);
    }

    void cancelReconnectTimer() {
        if (!loop || !reconnectTimer_) return;
        struct pw_loop* l = pw_main_loop_get_loop(loop);
        struct timespec zero{ 0, 0 };
        pw_loop_update_timer(l, reconnectTimer_, &zero, &zero, false);
    }

    /** Fő hurkos időzítő: a hibás lejátszó stream megszüntetése és újranyitása (nem az onPlaybackState-ből!). */
    static void onReconnectTimer(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (!self->reconnect_.pending() || !self->core) return;
        if (self->liveUpsActive_.load(std::memory_order_acquire)) {
            if (!self->dummyDriverAvailable_) {
                self->fallbackLiveUpsToDirect(
                    pw_live_ups::FallbackKey{},
                    pw_live_ups::verdictReasonCode(pw_live_ups::GuardVerdict::FallbackMissingDummyDriver),
                    pw_live_ups::verdictDetailHu(pw_live_ups::GuardVerdict::FallbackMissingDummyDriver),
                    pw_live_ups::GuardVerdict::FallbackMissingDummyDriver);
                self->loggedMissingDummyDriver_ = true;
                return;
            }
            const std::string target = self->resolvePhysicalTargetForLiveUps();
            if (!pw_live_ups::canUseDecoupledPlayback(self->liveUpsApplied_.enable, self->liveUpsApplied_.dstRate,
                                                      target, self->sinkName_, self->dummyDriverAvailable_)) {
                self->fallbackLiveUpsToDirect({}, "no_output_device",
                                              "nincs érvényes fizikai kimeneti eszköz", pw_live_ups::GuardVerdict::Ok);
                return;
            }
            self->liveUpsAppliedTarget_ = target;
            self->bindTargetSinkMonitorByName(target);
        }
        self->destroyPlaybackSafe();
        if (!self->createAndConnectPlayback()) {
            const auto a = self->reconnect_.onAttemptFailed();
            if (a.schedule) self->scheduleReconnect(a.delayMs);
        }
    }

    /** Fő hurkos esemény: új céleszköz beállításakor vagy ALSA elengedésekor hibás/rögzítetlen stream újracsatlakoztatása. */
    static void onTargetEvent(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (!self->core) return;
        self->syncTargetSinkMonitor();
        if (self->externalExclusiveActive_.load(std::memory_order_acquire)) return;
        const bool wantRebuild = self->rebuildTargetWanted_.exchange(false, std::memory_order_acq_rel);
        const int st = self->playbackState.load(std::memory_order_relaxed);
        const std::string cur = self->outputTarget();
        if (wantRebuild && !self->liveUpsActive_.load(std::memory_order_acquire)) {
            const bool healthy = st == PW_STREAM_STATE_PAUSED || st == PW_STREAM_STATE_STREAMING;
            const bool sameDevice = healthy && !self->reconnect_.pending() && !self->playbackDecoupled_ && !cur.empty() &&
                                    cur == self->resolveMainTarget();
            self->destroyPlaybackSafe();
            if (!self->createAndConnectPlayback(sameDevice)) {
                const auto a = self->reconnect_.onAttemptFailed();
                if (a.schedule) self->scheduleReconnect(a.delayMs);
            }
            return;
        }
        const bool broken = self->reconnect_.pending() || st == PW_STREAM_STATE_ERROR || st == PW_STREAM_STATE_UNCONNECTED;
        const bool unpinnedWithPhysical = !self->knownSinksById_.empty() &&
                                          (cur.empty() || pw_reconnect::isDummyOrNullSink(cur));
        if (broken || unpinnedWithPhysical) {
            const auto a = self->reconnect_.requestImmediate(pw_reconnect::kNewSinkDelayMs);
            if (a.schedule) self->scheduleReconnect(a.delayMs);
        }
    }

    /**
     * Új csomópont a gráfban (a fő hurok szálán):
     * - külső Audio/Sink: nyilvántartjuk (célválasztáshoz), és ha a lejátszó stream újracsatlakozásra vár,
     *   vagy még nem rögzült valódi fizikai kimenetre (pl. indulás / auto_null), azonnal ütemezzük az újranyitást;
     * - külső Stream/Output/Audio: forrás-követésnél az ébren tartás rövid szüneteltetése (némán;
     *   csak a tényleges mintavétel-váltás naplózódik az onPlaybackParamChanged-ben).
     */
    static void onRegistryGlobal(void* data, uint32_t id, uint32_t, const char* type, uint32_t, const struct spa_dict* props) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (type && props && std::strcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
            const char* o = spa_dict_lookup(props, PW_KEY_LINK_OUTPUT_NODE);
            const char* i = spa_dict_lookup(props, PW_KEY_LINK_INPUT_NODE);
            if (o && i) {
                self->registryLinks_[id] = LinkEnds{ static_cast<uint32_t>(std::strtoul(o, nullptr, 10)),
                                                     static_cast<uint32_t>(std::strtoul(i, nullptr, 10)) };
            }
            return;
        }
        if (!type || !props || std::strcmp(type, PW_TYPE_INTERFACE_Node) != 0) return;
        const char* cls = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
        const char* nodeName = spa_dict_lookup(props, PW_KEY_NODE_NAME);
        if (nodeName && std::strcmp(nodeName, "Dummy-Driver") == 0) {
            self->dummyDriverId_ = id;
            self->dummyDriverAvailable_ = true;
            self->loggedMissingDummyDriver_ = false;
            if (const char* dg = spa_dict_lookup(props, PW_KEY_NODE_GROUP); dg && *dg) {
                self->dummyDriverGroup_ = dg;
            }
            if (self->liveUpsGuard_.lastReason() == "rate_mismatch" &&
                !self->liveUpsActive_.load(std::memory_order_acquire) &&
                self->loop && self->liveUpsEvent_) {
                pw_loop_signal_event(pw_main_loop_get_loop(self->loop), self->liveUpsEvent_);
            }
        }
        if (!cls) return;
        if (std::strcmp(cls, "Audio/Sink") == 0) {
            // Második Aqulify virtuális eszköz észlelése (régi, flock nélküli 2.7.0–2.8.3 motor)
            if (nodeName && self->sinkName_ == nodeName) {
                if (std::find(self->aqulifySinkIds_.begin(), self->aqulifySinkIds_.end(), id) == self->aqulifySinkIds_.end())
                    self->aqulifySinkIds_.push_back(id);
                if (!self->aqulifySinkIds_.empty())
                    self->ownSinkNodeId_.store(self->aqulifySinkIds_.front(), std::memory_order_release);
                self->duplicateAqulifySink_.store(self->aqulifySinkIds_.size() > 1, std::memory_order_relaxed);
            } else if (nodeName && !pw_reconnect::isOwnAqulifyNode(nodeName, self->sinkName_) &&
                       !pw_reconnect::isDummyOrNullSink(nodeName)) {
                pw_reconnect::SinkCandidate sc;
                sc.name = nodeName;
                sc.nodeId = id;
                applySinkProps(sc, props);
                int count = 0;
                {
                    std::lock_guard<std::mutex> lk(self->sinksMu_);
                    self->knownSinksById_[id] = std::move(sc);
                    count = static_cast<int>(self->knownSinksById_.size());
                }
                self->physicalSinkCount_.store(count, std::memory_order_release);
                self->signalZones();
                if (self->targetNodeId_ == 0) self->syncTargetSinkMonitor();
                {
                    std::string pref;
                    { std::lock_guard<std::mutex> lk(self->targetMu_); pref = self->preferredTarget_; }
                    const bool needLiveReeval =
                        self->liveUpsGuard_.lastReason() == "no_output_device" ||
                        (self->liveUpsActive_.load(std::memory_order_acquire) &&
                         (self->targetNodeId_ == 0 || (!pref.empty() && pref == nodeName && self->liveUpsAppliedTarget_ != pref)));
                    if (needLiveReeval && self->loop && self->liveUpsEvent_) {
                        pw_loop_signal_event(pw_main_loop_get_loop(self->loop), self->liveUpsEvent_);
                    }
                }
                if (!self->externalExclusiveActive_.load(std::memory_order_acquire)) {
                    const auto a = self->reconnect_.onNewExternalSink(nodeName, self->sinkName_);
                    if (a.schedule) {
                        self->scheduleReconnect(a.delayMs);
                    } else {
                        std::string pref;
                        { std::lock_guard<std::mutex> lk(self->targetMu_); pref = self->preferredTarget_; }
                        const std::string curTarget = self->outputTarget();
                        const int st = self->playbackState.load(std::memory_order_relaxed);
                        const bool notRunning = (st == PW_STREAM_STATE_ERROR || st == PW_STREAM_STATE_UNCONNECTED);
                        const bool dummyTarget = pw_reconnect::isDummyOrNullSink(curTarget);
                        const bool prefReturned = !pref.empty() && pref == nodeName && curTarget != pref;
                        // Működő (PAUSED/STREAMING) streamet üres curTarget miatt ne kössünk át önkényesen:
                        // azt a defaultThread rögzíti a tényleges sinkre, kivéve ha hibás/dummy vagy a választott DAC tért vissza.
                        if (notRunning || dummyTarget || prefReturned) {
                            const auto req = self->reconnect_.requestImmediate(pw_reconnect::kNewSinkDelayMs);
                            if (req.schedule) self->scheduleReconnect(req.delayMs);
                        }
                    }
                }
            }
            return;
        }
        if (std::strcmp(cls, "Stream/Output/Audio") != 0) return;
        const char* appName = spa_dict_lookup(props, PW_KEY_APP_NAME);
        self->registryOutputStreams_[id] = pw_keepalive::RegistryStreamNode{
            id,
            nodeName ? std::string(nodeName) : std::string(),
            appName ? std::string(appName) : std::string()
        };
        if (pw_keepalive::isExternalAudioOutputStream(nodeName ? nodeName : "", appName ? appName : "")) {
            self->bindFeederNode(id);
        }
        self->reconcileKeepAlive();
    }

    static void onRegistryGlobalRemove(void* data, uint32_t id) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (id == self->targetNodeId_) self->unbindTargetSinkMonitor();
        if (id == self->ownSinkProxyId_) self->unbindOwnSinkProxy();
        self->registryLinks_.erase(id);
        if (auto fit = self->feederNodes_.find(id); fit != self->feederNodes_.end()) {
            spa_hook_remove(&fit->second->listener);
            pw_proxy_destroy(reinterpret_cast<struct pw_proxy*>(fit->second->proxy));
            self->feederNodes_.erase(fit);
        }
        if (id == self->dummyDriverId_) {
            self->dummyDriverId_ = 0;
            self->dummyDriverAvailable_ = false;
            if (self->liveUpsActive_.load(std::memory_order_acquire)) {
                self->evaluateLiveUpsGuard();
            }
        }
        if (self->registryOutputStreams_.erase(id) > 0) {
            self->reconcileKeepAlive();
        }
        bool erased = false;
        int count = 0;
        std::string removedName;
        {
            std::lock_guard<std::mutex> lk(self->sinksMu_);
            if (auto kit = self->knownSinksById_.find(id); kit != self->knownSinksById_.end()) removedName = kit->second.name;
            erased = self->knownSinksById_.erase(id) > 0;
            count = static_cast<int>(self->knownSinksById_.size());
        }
        if (erased) {
            self->physicalSinkCount_.store(count, std::memory_order_release);
            self->signalZones();
            // Élő keresztváltó: a fő kimenet eszköze tűnt el, a stream lebomlik (a visszatérő eszköz újat kap)
            if (self->mainOutputLocked() && removedName == self->outputTarget() &&
                !self->externalExclusiveActive_.load(std::memory_order_acquire)) {
                const auto a = self->reconnect_.requestImmediate(1);
                if (a.schedule) self->scheduleReconnect(a.delayMs);
            }
            if (self->targetNodeId_ == 0 && count > 0) self->syncTargetSinkMonitor();
            if (self->liveUpsActive_.load(std::memory_order_acquire) && self->loop && self->liveUpsEvent_) {
                pw_loop_signal_event(pw_main_loop_get_loop(self->loop), self->liveUpsEvent_);
            }
        }
        auto it = std::find(self->aqulifySinkIds_.begin(), self->aqulifySinkIds_.end(), id);
        if (it != self->aqulifySinkIds_.end()) {
            self->aqulifySinkIds_.erase(it);
            self->ownSinkNodeId_.store(self->aqulifySinkIds_.empty() ? 0u : self->aqulifySinkIds_.front(),
                                       std::memory_order_release);
            self->duplicateAqulifySink_.store(self->aqulifySinkIds_.size() > 1, std::memory_order_relaxed);
        }
    }

    /** A lánc saját késésének követése (fő hurok; szóló hangnál 50, különben 250 ms); a változást továbbadja a rendszernek. */
    void evaluateLatency() {
        const bool decoupled = liveUpsActive_.load(std::memory_order_acquire);
        if (decoupled != latencyDecoupled_) {
            latencyDecoupled_ = decoupled;
            bridgeLatency_.reset();
        }
        pw_latency::Inputs in;
        in.dspRate = sampleRate.load(std::memory_order_acquire);
        if (!chainLatencyNow(in)) return;   // éppen írják a beállítást: a következő ütemben
        multiout::MultiConfig mc;
        uint32_t seq = 0;
        if (!multiCfg_.tryRead(mc, seq)) return;   // éppen írják: a következő ütemben
        if (mc.enabled) {
            in.crossover = mc.mode == multiout::Mode::Crossover;
            in.outputDelayMs += mc.outputs[0].delayMs;
        }
        if (decoupled) {
            const livebridge::BridgeStatus st = liveBridge_.status();
            if (st.active && st.prefilled) bridgeLatency_.add(st.latencyMs, st.delayEpoch);
            in.bridgeMs = bridgeLatency_.ms();
        }
        bridgeDelayMs_.store(in.bridgeMs, std::memory_order_relaxed);
        {
            const double rate = playbackRate_.load(std::memory_order_relaxed), q = lastQuantum_.load(std::memory_order_relaxed);
            const double ms = 1e-6 * static_cast<double>(downLatency_.maxNs) +
                              (rate > 0.0 ? 1000.0 * (static_cast<double>(downLatency_.maxQuantum) * q + downLatency_.maxRate) / rate : 0.0);
            outputDelayMs_.store(playbackStreaming.load(std::memory_order_acquire) ? ms : -1.0, std::memory_order_relaxed);
        }
        ownLatency_.update(pw_latency::ownLatency(in),
                           decoupled ? pw_latency::kBridgeToleranceNs : pw_latency::kToleranceNs);
        publishLatency();
    }

    /**
     * A lánc és az impulzusválasz késése (fő hurok). A lánc az új beállítást csak hang feldolgozásakor veszi át: ha csendben
     * változott, a várható késést számoljuk, hogy a következő lejátszás már a helyes értékkel induljon. A beállítást a
     * saját másolatunkból olvassuk (a lánc params() mezőit a valós idejű szál írja). false: most nem olvasható.
     */
    bool chainLatencyNow(pw_latency::Inputs& in) {
        ParamData wanted;
        uint32_t seq = 0;
        if (!params.tryRead(wanted, seq)) return false;
        const bool cap = chain.liveCapEnabled();
        if (playbackStreaming.load(std::memory_order_acquire) || (seq == latencyParamSeq_ && cap == latencyLiveCap_)) {
            latencyParamSeq_ = seq;
            latencyLiveCap_ = cap;
            in.dspSamples = chain.dspLatencySamples(lastQuantum_.load(std::memory_order_relaxed));
        } else {
            in.dspSamples = liveq::chainLatency(chain.effectiveFor(wanted), in.dspRate, chain.firLatency()) +
                            (wanted.has(kFlagConvolver) ? chain.convolverLatencySamples() : 0);
        }
        if (in.dspRate <= audioopt::kMaxDspRate) addFixedDelays(in, wanted);   // fölötte a lánc átenged
        return true;
    }

    /** Az impulzusválasz saját késése és a két csatorna beállított késleltetésének közös része. */
    void addFixedDelays(pw_latency::Inputs& in, const ParamData& d) const {
        in.irMs = 1000.0 * chain.irDelaySeconds(d);
        if (d.has(kFlagOutStage)) in.outputDelayMs += std::min(d.chDelayMs[0], d.chDelayMs[1]);
    }

    /** A jelzett késés frissítése az Aqulify eszköz bemenetén, ha változott (fő hurok). */
    void publishLatency() {
        if (!capture || pw_stream_get_state(capture, nullptr) < PW_STREAM_STATE_PAUSED) return;
        const pw_latency::Latency l = pw_latency::combine(downLatency_, ownLatency_.published(), latencyDecoupled_,
                                                          lastQuantum_.load(std::memory_order_relaxed),
                                                          playbackRate_.load(std::memory_order_relaxed));
        if (l == sentLatency_) return;
        sentLatency_ = l;
        struct spa_latency_info info{};
        info.direction = SPA_DIRECTION_INPUT;
        info.min_quantum = l.minQuantum;
        info.max_quantum = l.maxQuantum;
        info.min_rate = l.minRate;
        info.max_rate = l.maxRate;
        info.min_ns = l.minNs;
        info.max_ns = l.maxNs;
        uint8_t buf[256];
        struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
        const struct spa_pod* params[1] = { spa_latency_build(&b, SPA_PARAM_Latency, &info) };
        pw_stream_update_params(capture, params, 1);
    }

    static void onLatencyTimer(void* data, uint64_t) { static_cast<AetherSinkNode*>(data)->evaluateLatency(); }

    /** Az ébren tartás és a mintavétel-naplózás időzített kiértékelése (a fő hurok szálán). */
    static void onResumeTimer(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        self->reconcileKeepAlive();
        self->reconcileRateLog();
        self->evaluateSilenceWatchdog();
        self->evaluateGapLog();
        self->evaluateLiveSources();
        if (!self->playbackStreaming.load(std::memory_order_acquire)) self->evaluateLatency();   // szóló hangnál: latencyTimer_
        if (!self->liveUpsActive_.load(std::memory_order_acquire) &&
            self->playbackStreaming.load(std::memory_order_acquire)) {
            const uint32_t pbR = self->playbackRate_.load(std::memory_order_relaxed);
            const uint32_t capR = self->captureRate_.load(std::memory_order_relaxed);
            if (pbR > 0 && capR > 0 && capR != pbR) {
                ++self->captureMismatchTicks_;
                const int t = self->captureMismatchTicks_;
                if (t == 2 || t == 6 || t == 14 || (t >= 30 && (t % 20 == 0))) {
                    self->suspendOwnCaptureNode(/*retrigger=*/true);
                }
            } else {
                self->captureMismatchTicks_ = 0;
            }
        } else {
            self->captureMismatchTicks_ = 0;
        }
    }

    static void onKeepAliveState(void* data, enum pw_stream_state, enum pw_stream_state state, const char*) {
        static_cast<AetherSinkNode*>(data)->keepAliveStreaming_ = (state == PW_STREAM_STATE_STREAMING);
    }

    static void onKeepAliveProcess(void* data) {
        auto* self = static_cast<AetherSinkNode*>(data);
        struct pw_buffer* out = pw_stream_dequeue_buffer(self->keepAlive_);
        if (!out) return;
        struct spa_buffer* ob = out->buffer;
        const uint32_t maxFrames = ob->n_datas ? ob->datas[0].maxsize / sizeof(float) : 0;
        uint32_t n = out->requested ? std::min<uint32_t>(static_cast<uint32_t>(out->requested), maxFrames) : 0;
        if (n == 0) n = std::min<uint32_t>(1024, maxFrames);
        for (uint32_t i = 0; i < ob->n_datas; ++i) {
            if (ob->datas[i].data) std::memset(ob->datas[i].data, 0, std::min<uint32_t>(n * sizeof(float), ob->datas[i].maxsize));
            ob->datas[i].chunk->offset = 0;
            ob->datas[i].chunk->size = n * sizeof(float);
            ob->datas[i].chunk->stride = sizeof(float);
        }
        pw_stream_queue_buffer(self->keepAlive_, out);
    }

    /** A feldolgozás terhelése: az eltelt idő a quantum idejéhez képest (valós idejű szál, foglalás nélkül). */
    void noteLoad(const struct timespec& t0, uint32_t n) {
        struct timespec t1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const double dt = static_cast<double>(t1.tv_sec - t0.tv_sec) + 1e-9 * static_cast<double>(t1.tv_nsec - t0.tv_nsec);
        const uint32_t sr = sampleRate.load(std::memory_order_relaxed);
        if (n == 0 || sr == 0) return;
        const float load = static_cast<float>(dt * sr / n);
        lastQuantum_.store(n, std::memory_order_relaxed);
        const float avg = loadAvg_.load(std::memory_order_relaxed);
        loadAvg_.store(avg + 0.05f * (load - avg), std::memory_order_relaxed);
        if (load > loadPeak_.load(std::memory_order_relaxed)) loadPeak_.store(load, std::memory_order_relaxed);
        if (load > 1.0f) {
            overruns_.fetch_add(1, std::memory_order_relaxed);
            lateAudioPeriods_.add(1);
        }
        // Hangszál CPU-idő: egyetlen clock_gettime(CLOCK_THREAD_CPUTIME_ID) hívás a visszahívás végén (J1).
        // Ha a PipeWire új adatszálat indított, prime() új alapértéket vesz a halmozott számlálók megőrzésével.
        const pthread_t curThread = pthread_self();
        if (!rtCpuThreadSet_ || !pthread_equal(curThread, rtCpuThread_)) {
            rtCpuThread_ = curThread;
            rtCpuThreadSet_ = true;
            rtCpuMeter_.prime();
        } else {
            rtCpuMeter_.markStepFrames(n, sr);
        }
    }

    bool fail(const char* what) {
        std::cerr << "[Hiba] PipeWire: " << what << "\n";
        return false;
    }

    static void onCoreError(void* data, uint32_t id, int seq, int res, const char* message) {
        auto* self = static_cast<AetherSinkNode*>(data);
        (void)seq;
        // Ha a lejátszó stream épp újracsatlakozásra vár (nincs céleszköz), a köztes ENOENT próbákat nem naplózzuk újra;
        // tétlen cél-sinknél a pw_node_subscribe_params(SPA_PARAM_Format) -EIO válasza szintén ártalmatlan.
        const bool benignIdleFormat = (res == -EIO && message &&
                                       (std::strstr(message, "enum params id:4") != nullptr ||
                                        std::strstr(message, "enum params id:3") != nullptr));
        if (!benignIdleFormat && !(res == -ENOENT && self->reconnect_.errorLogged())) {
            std::cerr << "[PipeWire] hiba (id " << id << "): " << (message ? message : "") << " (" << spa_strerror(res) << ")\n";
        }
        if (id == PW_ID_CORE && res == -EPIPE) {
            self->coreError = true;
            self->quit(); // a démon leállt: kilépünk, a systemd újraindít
        }
    }

    static void onParamChanged(void* data, uint32_t id, const struct spa_pod* param) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (!param || id != SPA_PARAM_Format) return;
        struct spa_audio_info_raw info{};
        if (spa_format_audio_raw_parse(param, &info) >= 0 && info.rate > 0) {
            self->captureRate_.store(info.rate, std::memory_order_relaxed);
            // Szétválasztott felmintavételezésnél a DSP lánc a playback mintavételén fut, nem a capture-én;
            // a ráta-invariáns kapu azonnal frissül, és a fő hurok őrzője megvizsgálja az esetleges eltérést
            if (self->liveUpsActive_.load(std::memory_order_acquire)) {
                self->updateLiveBridgeRateGate();
                if (self->loop && self->liveUpsEvent_)
                    pw_loop_signal_event(pw_main_loop_get_loop(self->loop), self->liveUpsEvent_);
            } else {
                const uint32_t pbRate = self->playbackRate_.load(std::memory_order_relaxed);
                if (pbRate == 0 || info.rate == pbRate) {
                    self->prepareDspRate(info.rate);
                    self->sampleRate.store(info.rate, std::memory_order_release);
                    self->captureMismatchTicks_ = 0;
                }
            }
        }
    }

    static void onPlaybackParamChanged(void* data, uint32_t id, const struct spa_pod* param) {
        auto* self = static_cast<AetherSinkNode*>(data);
        if (param && id == SPA_PARAM_Latency) {
            // A lejátszó stream mögötti út (hangkártya, Bluetooth) késése: a lánc késésével együtt adjuk tovább
            struct spa_latency_info li{};
            if (spa_latency_parse(param, &li) >= 0 && li.direction == SPA_DIRECTION_INPUT) {
                self->downLatency_ = { li.min_quantum, li.max_quantum, li.min_rate, li.max_rate, li.min_ns, li.max_ns };
                self->publishLatency();
            }
            return;
        }
        if (!param || id != SPA_PARAM_Format) return;
        struct spa_audio_info_raw info{};
        if (spa_format_audio_raw_parse(param, &info) >= 0 && info.rate > 0) {
            self->playbackRate_.store(info.rate, std::memory_order_relaxed);
            self->graphRate.store(info.rate, std::memory_order_relaxed);
            self->prepareDspRate(info.rate);   // a DSP a playback rátáján fut (felmintavételezéskor is)
            self->sampleRate.store(info.rate, std::memory_order_release);
            self->reconcileRateLog();
            if (self->liveUpsActive_.load(std::memory_order_acquire)) {
                self->updateLiveBridgeRateGate();
                if (self->loop && self->liveUpsEvent_)
                    pw_loop_signal_event(pw_main_loop_get_loop(self->loop), self->liveUpsEvent_);
            }
        }
    }

    static void onPlaybackState(void* data, enum pw_stream_state old, enum pw_stream_state state, const char* error) {
        auto* self = static_cast<AetherSinkNode*>(data);
        (void)old;
        const bool streaming = (state == PW_STREAM_STATE_STREAMING);
        self->playbackStreaming.store(streaming, std::memory_order_release);
        self->updateOutputHeartbeatExpected();
        self->playbackState.store(static_cast<int>(state), std::memory_order_relaxed);
        if (self->latencyTimer_) {
            struct timespec iv{ 0, streaming ? 50 * 1000000L : 0 };
            pw_loop_update_timer(pw_main_loop_get_loop(self->loop), self->latencyTimer_, &iv, &iv, false);
        }
        if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED) {
            self->playbackTriggerReady_.store(false, std::memory_order_release);
        }
        if (state == PW_STREAM_STATE_ERROR) {
            // A streamet itt nem szabad törölni/újranyitni: csak jelezzük, és a fő hurok időzítője végzi el.
            const auto a = self->reconnect_.onError();
            if (a.logError) std::cerr << "[PipeWire] lejátszó stream hiba: " << (error ? error : "") << "\n";
            if (a.schedule) self->scheduleReconnect(a.delayMs);
        } else if (streaming) {
            if (!self->liveUpsActive_.load(std::memory_order_acquire)) {
                self->playbackTriggerReady_.store(true, std::memory_order_release);
            }
            self->cancelReconnectTimer();
            if (self->reconnect_.onStreaming()) {
                std::cout << "[PipeWire] Lejátszó stream újracsatlakoztatva.\n" << std::flush;
            }
        }
    }

    static void onCaptureProcess(void* data) {
        auto* self = static_cast<AetherSinkNode*>(data);
        RtInFlightGuard rtGuard(self->captureInFlight_);
        if (!self->liveUpsActive_.load(std::memory_order_acquire)) {
            self->rtCaptureCalls_.fetch_add(1, std::memory_order_relaxed);
            if (self->playbackTriggerReady_.load(std::memory_order_acquire)) {
                if (struct pw_stream* pb = self->playbackPtr_.load(std::memory_order_acquire)) {
                    pw_stream_trigger_process(pb);
                }
            }
            return;
        }
        // Szétválasztott mód (saját motoros rendszerhang-felmintavételezés): capture -> SPSC gyűrű (0 allokáció, 0 zár).
        // Csak egyező rátapár (liveBridgeRateMatched_) esetén tápláljuk a hidat, hogy 0,5x/2x tempóhiba ne léphessen fel.
        struct pw_time cwt{};
        if (pw_stream_get_time_n(self->capture, &cwt, sizeof(cwt)) == 0 && cwt.rate.denom > 0) {
            self->captureDriverClockRate_.store(cwt.rate.denom, std::memory_order_relaxed);
        }
        const bool gateOk = self->liveBridgeRateMatched_.load(std::memory_order_acquire);
        while (struct pw_buffer* in = pw_stream_dequeue_buffer(self->capture)) {
            if (gateOk && in->buffer->n_datas >= 2) {
                struct spa_data* d0 = &in->buffer->datas[0];
                struct spa_data* d1 = &in->buffer->datas[1];
                const uint32_t off0 = std::min(d0->chunk->offset, d0->maxsize);
                const uint32_t off1 = std::min(d1->chunk->offset, d1->maxsize);
                const uint32_t size = std::min(std::min(d0->chunk->size, d0->maxsize - off0),
                                               std::min(d1->chunk->size, d1->maxsize - off1));
                const uint32_t total = size / sizeof(float);
                if (d0->data && d1->data && total > 0) {
                    const float* sL = SPA_PTROFF(d0->data, off0, float);
                    const float* sR = SPA_PTROFF(d1->data, off1, float);
                    self->noteInput(sL, sR, total);
                    // Bemenet érkezett (a néma is bemenet): a fő hurok ebből ismeri fel a forrás szünetét (#118)
                    self->liveLastInputMs_.store(monoMs(), std::memory_order_relaxed);
                    uint32_t done = 0;
                    while (done < total) {
                        const uint32_t chunk = std::min<uint32_t>(total - done, kScratch);
                        float* dst = self->capInterleaved_.data();
                        for (uint32_t i = 0; i < chunk; ++i) {
                            dst[i * 2]     = sL[done + i];
                            dst[i * 2 + 1] = sR[done + i];
                        }
                        self->liveBridge_.pushInput(dst, chunk);
                        done += chunk;
                    }
                }
            }
            pw_stream_queue_buffer(self->capture, in);
        }
    }

    static void onFlushEvent(void* data, uint64_t) {
        auto* self = static_cast<AetherSinkNode*>(data);
        // Álló gráfnál a kérés a következő program elejét halkítaná el, ezért csak futó kimenetnél él
        if (self->playbackStreaming.load(std::memory_order_acquire) && !self->hasRunningFeeder(true))
            self->flushWanted_.store(true, std::memory_order_release);
    }

    /** Valós idejű: a kért ürítés előtti lineáris halkítás a kész kimeneteken; a végén a láncok üresen folytatják (a
     *  felúsztatás a láncé, AetherChain::flushRT). Kérés nélkül a jelhez nem nyúl. */
    void quietFlushRT(float* const* L, float* const* R, int outputs, uint32_t n, uint32_t sr) {
        if (!flushWanted_.load(std::memory_order_acquire)) return;
        const uint32_t len = std::max<uint32_t>(64, sr / 100);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t p = std::min(len, flushFadePos_ + i);
            const float g = static_cast<float>(len - p) / static_cast<float>(len);
            for (int k = 0; k < outputs; ++k) { L[k][i] *= g; R[k][i] *= g; }
        }
        flushFadePos_ += n;
        if (flushFadePos_ < len) return;
        flushFadePos_ = 0;
        flushWanted_.store(false, std::memory_order_relaxed);
        chain.requestFlush();
        for (int k = 1; k < multiout::kMaxOutputs; ++k) multi_.chain(k).requestFlush();
        quietFlushes_.fetch_add(1, std::memory_order_relaxed);
    }

    static void onPlaybackProcess(void* data) {
        auto* self = static_cast<AetherSinkNode*>(data);
        RtInFlightGuard rtGuard(self->playbackInFlight_);
        struct pw_stream* pb = self->playbackPtr_.load(std::memory_order_acquire);
        if (!pb) return;
        self->outputHeartbeat.beat();
        if (!self->playbackRtThreadKnown_.load(std::memory_order_relaxed)) {   // csak a naplózáshoz (prepareDspRate)
            self->playbackRtThread_.store(pthread_self(), std::memory_order_relaxed);
            self->playbackRtThreadKnown_.store(true, std::memory_order_release);
        }
        struct timespec t0;
        clock_gettime(CLOCK_MONOTONIC, &t0);

        const bool liveUps = self->liveUpsActive_.load(std::memory_order_acquire);

        // Közvetlen módban a legfrissebb bemeneti buffer (a régebbieket visszaadjuk);
        // szétválasztott módban a capture-t az onCaptureProcess üríti a hídba.
        struct pw_buffer* in = nullptr;
        if (!liveUps) {
            while (struct pw_buffer* t = pw_stream_dequeue_buffer(self->capture)) {
                if (in) {
                    pw_stream_queue_buffer(self->capture, in);
                    self->rtDroppedInQ_.fetch_add(1, std::memory_order_relaxed);   // a régebbi bemenet elveszett
                }
                in = t;
            }
        }
        struct pw_buffer* out = pw_stream_dequeue_buffer(pb);
        if (!out) {
            if (in) {
                pw_stream_queue_buffer(self->capture, in);
                self->rtNoOutQ_.fetch_add(1, std::memory_order_relaxed);   // kimenet nélkül: a bemenet elveszett
            }
            return;
        }

        struct spa_buffer* ob = out->buffer;
        if (ob->n_datas < 2 || !ob->datas[0].data || !ob->datas[1].data) {
            pw_stream_queue_buffer(pb, out);
            if (in) pw_stream_queue_buffer(self->capture, in);
            return;
        }
        float* outL = static_cast<float*>(ob->datas[0].data);
        float* outR = static_cast<float*>(ob->datas[1].data);
        uint32_t maxFrames = std::min(ob->datas[0].maxsize, ob->datas[1].maxsize) / sizeof(float);

        uint32_t n = 0;
        if (liveUps) {
            n = out->requested ? std::min<uint32_t>(static_cast<uint32_t>(out->requested), maxFrames) : 0;
            if (n == 0) n = std::min<uint32_t>(1024, maxFrames);
            n = std::min<uint32_t>(n, kScratch);
            if (self->liveBridgeRateMatched_.load(std::memory_order_acquire)) {
                float* buf = self->playInterleaved_.data();
                self->liveBridge_.pullOutput(buf, n);
                for (uint32_t i = 0; i < n; ++i) {
                    outL[i] = buf[i * 2];
                    outR[i] = buf[i * 2 + 1];
                }
            } else {
                std::memset(outL, 0, n * sizeof(float));
                std::memset(outR, 0, n * sizeof(float));
            }
        } else {
            // Közvetlen módban, ha a capture és a playback mintavétele átmenetileg eltér (pl. PipeWire 1.0.x have_format),
            // nem másoljuk át 1:1-ben a puffert (az 0,5x/2x szétesést okozna); csendet adunk, amíg a suspend újratárgyalja.
            const bool rateMismatch = pw_live_ups::directModeRatesMismatch(
                false, self->captureRate_.load(std::memory_order_relaxed),
                self->playbackRate_.load(std::memory_order_relaxed));
            if (!rateMismatch && in && in->buffer->n_datas >= 2) {
                struct spa_data* d0 = &in->buffer->datas[0];
                struct spa_data* d1 = &in->buffer->datas[1];
                const uint32_t off0 = std::min(d0->chunk->offset, d0->maxsize);
                const uint32_t off1 = std::min(d1->chunk->offset, d1->maxsize);
                const uint32_t size = std::min(std::min(d0->chunk->size, d0->maxsize - off0),
                                               std::min(d1->chunk->size, d1->maxsize - off1));
                n = std::min<uint32_t>(size / sizeof(float), maxFrames);
                if (d0->data && d1->data && n > 0) {
                    std::memcpy(outL, SPA_PTROFF(d0->data, off0, float), n * sizeof(float));
                    std::memcpy(outR, SPA_PTROFF(d1->data, off1, float), n * sizeof(float));
                    // Valódi szüneteltetett böngésző (Brave ~10 s-ig) flags=0 mellett küld 0.0f mintákat;
                    // beragadt audioadapter/audiomixer viszont SPA_CHUNK_FLAG_EMPTY (0x2) jelzővel ad csendet.
                    const bool emptyChunk = (d0->chunk->flags & SPA_CHUNK_FLAG_EMPTY) != 0 &&
                                            (d1->chunk->flags & SPA_CHUNK_FLAG_EMPTY) != 0;
                    if (self->noteInput(outL, outR, n) == 0.0f && emptyChunk) {
                        self->rtInZeroQ_.fetch_add(1, std::memory_order_relaxed);
                    }
                } else {
                    n = 0;
                }
            }
            self->rtPlaybackCalls_.fetch_add(1, std::memory_order_relaxed);
            if (n > 0) self->rtCopied_.fetch_add(1, std::memory_order_relaxed);
            else if (rateMismatch) self->rtMismatchQ_.fetch_add(1, std::memory_order_relaxed);
            else if (!in) self->rtNoInputQ_.fetch_add(1, std::memory_order_relaxed);
            else self->rtEmptyInQ_.fetch_add(1, std::memory_order_relaxed);
            if (n == 0) {
                // Nincs bemenet (senki nem játszik ide): csend, a gráf által kért hosszban
                n = out->requested ? std::min<uint32_t>(static_cast<uint32_t>(out->requested), maxFrames) : 0;
                if (n == 0) n = std::min<uint32_t>(1024, maxFrames);
                std::memset(outL, 0, n * sizeof(float));
                std::memset(outR, 0, n * sizeof(float));
            }
        }

        // A gráf valódi órajele a playback stream pw_time szerkezetéből (K12 / U15)
        struct pw_time pwt{};
        if (pw_stream_get_time_n(pb, &pwt, sizeof(pwt)) == 0 && pwt.rate.denom > 0) {
            self->graphRate.store(pwt.rate.denom, std::memory_order_relaxed);
            self->driverClockRate_.store(pwt.rate.denom, std::memory_order_relaxed);
        }
        // Mintavétel-váltás (allowed-rates): ritka esemény, a lánc újrahangolása itt történik. Az EQ új rangú
        // példányát a param_changed már lefoglalta (prepareDspRate), itt csak átvesszük (setSampleRateRT).
        const uint32_t sr = self->sampleRate.load(std::memory_order_acquire);
        if (sr > 0 && static_cast<uint32_t>(self->chain.sampleRate()) != sr) {
            self->chain.setSampleRateRT(sr);
            self->multi_.setSampleRateRT(sr);
        }

        // GUI-ból érkezett új beállítások (nem blokkoló seqlock olvasás)
        const uint32_t seq = self->params.currentSeq();
        if (seq != self->appliedParamSeq_) {
            ParamData pd;
            uint32_t readSeq = 0;
            if (self->params.tryRead(pd, readSeq)) {
                self->chain.applyParamsRT(pd);
                self->appliedParamSeq_ = readSeq;
            }
        }

        // Több kimenet: új beállítás (nem blokkoló olvasás)
        const uint32_t mseq = self->multiCfg_.currentSeq();
        if (mseq != self->appliedMultiSeq_) {
            multiout::MultiConfig mc;
            uint32_t readSeq = 0;
            if (self->multiCfg_.tryRead(mc, readSeq)) {
                self->multi_.applyConfigRT(mc);
                self->multiOn_ = mc.enabled;
                self->crossoverOn_ = mc.enabled && mc.mode == multiout::Mode::Crossover;
                self->appliedMultiSeq_ = readSeq;
            }
        }

        // H4/b: ha a rendszerhang-felmintavételező híd átalakította a mintavételt, a jel a lánc előtt már módosult
        const bool bridgeModified = liveUps && self->liveBridgeRateMatched_.load(std::memory_order_acquire) &&
                                    self->liveBridge_.srcRate() != self->liveBridge_.dstRate();
        self->chain.setInputModified(bridgeModified);
        if (self->multiOn_ && n <= kScratch) {
            self->multi_.setInputModified(bridgeModified);
            // Az 1. kimenet a fő lánc (a felület beállításai), a többi a saját láncán / sávján; a további
            // kimenetek jele a gyűrűpufferekbe kerül
            std::memcpy(self->inL_.data(), outL, n * sizeof(float));
            std::memcpy(self->inR_.data(), outR, n * sizeof(float));
            float* oL[multiout::kMaxOutputs] = { outL, self->zoneL_[0].data(), self->zoneL_[1].data(), self->zoneL_[2].data() };
            float* oR[multiout::kMaxOutputs] = { outR, self->zoneR_[0].data(), self->zoneR_[1].data(), self->zoneR_[2].data() };
            self->multi_.process(self->inL_.data(), self->inR_.data(), oL, oR, n);
            // A futó beállításból, a feldolgozás után: módváltásnál a régi mód az úsztatás végéig él
            const auto& cfg = self->multi_.config();
            self->quietFlushRT(oL, oR, multiout::kMaxOutputs, n, sr);
            self->bus_->publish(cfg.mode == multiout::Mode::Crossover, cfg.numOutputs, oL, oR, n, pwt.now, sr);
        } else if (self->crossoverOn_) {
            // A munkapuffernél nagyobb quantum: a keresztváltó nem fut le, teljes sáv helyett csend (hangszóróvédelem)
            std::memset(outL, 0, n * sizeof(float));
            std::memset(outR, 0, n * sizeof(float));
            self->bus_->bypass(outL, outR, n, sr);
        } else {
            self->chain.process(outL, outR, n);
            self->quietFlushRT(&outL, &outR, 1, n, sr);
            self->bus_->bypass(outL, outR, n, sr);
        }
        self->visualizerTap.write(outL, outR, n);

        for (uint32_t i = 0; i < 2; ++i) {
            ob->datas[i].chunk->offset = 0;
            ob->datas[i].chunk->size = n * sizeof(float);
            ob->datas[i].chunk->stride = sizeof(float);
        }
        pw_stream_queue_buffer(pb, out);
        if (in) pw_stream_queue_buffer(self->capture, in);
        self->noteLoad(t0, n);
    }
};

} // namespace ee_analyzer
