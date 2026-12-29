#pragma once
/**
 * @file win_live_bridge.hpp
 * @brief Windows rendszerhang-felmintavételező híd (virtuális kábel -> saját SRC -> WASAPI Exclusive / ASIO).
 *
 * Windowson az Equalizer APO a Windows megosztott keverőjében, rögzített mintavételen fut, ezért a rendszerhang
 * (Spotify, YouTube, Tidal, böngésző stb.) valódi felmintavételezéséhez a hangot egy telepített virtuális
 * hangkábelen (pl. VB-Cable, Virtual Audio Cable, VoiceMeeter) keresztül rögzítjük WASAPI loopback-kel, majd
 * a saját motorral (libsoxr / Aqulify FFT64) és a meglévő DSP-lánccal (ExclusiveDsp) kizárólagos WASAPI vagy
 * ASIO kimeneten közvetlenül a valódi DAC-ra küldjük.
 *
 * Szigorú biztonsági szabályok:
 *  - Visszacsatolás-védelem: a rögzítési virtuális kábel és a kimeneti fizikai DAC azonosítója soha nem egyezhet.
 *  - Elsőbbség a beépített lejátszónak: amikor a FilePlayer számot nyit (vagy szünetből folytat), a híd azonnal
 *    bezárja a DAC-kimenetet. Ha a lejátszó már nem szól (szünetel, véget ért, leállt), a híd kPlayerGrace múlva
 *    visszaveszi a DAC-ot: előbb a lejátszó engedi el a kimenetét (releasePlayer), csak utána nyit a híd, így az
 *    eszköz sosem nyílik meg kétszer.
 *  - A kábel mintavétele: a híd a kábel lejátszó és rögzítő oldalát is a felületen választott rátára
 *    (AudioOptions::systemCableRate, alapból kCableRate = 44,1 kHz) állítja (win_cable_format.hpp), kikapcsoláskor,
 *    kilépéskor és összeomlás után visszaállítja.
 */
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "apo_detect.hpp"
#include "audio_options.hpp"
#include "exclusive_dsp.hpp"
#include "live_quality.hpp"
#include "live_bridge_pair.hpp"
#include "live_upsample_bridge.hpp"
#include "player_output_wasapi.hpp"
#include "player_output_win.hpp"
#include "pw_latency_policy.hpp"
#include "upsample_engine.hpp"
#include "wasapi_loopback.hpp"
#include "win_cable_format.hpp"
#include "win_default_device.hpp"
#include "win_output_select.hpp"

namespace ee_analyzer::win {

/** Eszközválasztás eredménye (virtuális bemenet + valódi fizikai kimenet). */
struct WinBridgeDevicePlan {
    bool ok = false;
    std::string reason;          // "no_virtual_device", "no_output_device", "loop_prevented"
    std::wstring captureId;
    std::string captureIdUtf8;
    std::string captureName;     // a rögzítés forrása (a felületnek; kizárólagos lejátszónál a kábel rögzítő oldala)
    std::string cableName;       // a kábel lejátszó oldala (ide szólnak a programok, ez a Windows kimenete)
    std::wstring outputId;       // üres, ha ASIO a kimenet
    std::string outputName;
};

/**
 * Tiszta eszközválasztó és visszacsatolás-ellenőrző (platformfüggetlen tesztelésre is alkalmas).
 * - preferredCaptureUtf8: a felhasználó által választott virtuális kábel azonosítója vagy neve (üres = első virtuális).
 * - useAsio: ha igaz, a kimenet ASIO meghajtón megy, így nem szükséges külön fizikai WASAPI eszköz.
 */
inline WinBridgeDevicePlan chooseWinBridgeDevices(const std::vector<WasapiEndpointInfo>& devices,
                                                  const std::string& preferredCaptureUtf8,
                                                  bool useAsio,
                                                  const std::wstring& preferredOutputId = {}) {
    WinBridgeDevicePlan plan;

    // 1. Virtuális hangkábel kiválasztása
    const WasapiEndpointInfo* cap = nullptr;
    if (!preferredCaptureUtf8.empty()) {
        for (const auto& d : devices) {
            if (d.idUtf8 == preferredCaptureUtf8 || d.name == preferredCaptureUtf8) {
                cap = &d;
                break;
            }
        }
    }
    if (!cap) {
        for (const auto& d : devices) {
            if (d.isVirtual) {
                cap = &d;
                break;
            }
        }
    }
    if (!cap) {
        plan.reason = "no_virtual_device";
        return plan;
    }

    plan.captureId = cap->id;
    plan.captureIdUtf8 = cap->idUtf8;
    plan.captureName = cap->name;
    plan.cableName = cap->name;

    if (useAsio) {
        plan.ok = true;
        plan.outputName = "ASIO";
        return plan;
    }

    // 2. Fizikai WASAPI kimeneti eszköz kiválasztása (visszacsatolás-védelemmel)
    // Elsőként a megjegyzett valódi eszköz (amelyről a rendszer kimenetét a kábelre állítottuk), mert utána
    // már a kábel az alapértelmezett
    const WasapiEndpointInfo* out = nullptr;
    if (!preferredOutputId.empty()) {
        for (const auto& d : devices) {
            if (d.id == preferredOutputId && d.id != cap->id && !d.isVirtual) {
                out = &d;
                break;
            }
        }
    }
    for (const auto& d : devices) {
        if (out) break;
        if (d.id != cap->id && !d.isVirtual && d.isDefault) {
            out = &d;
            break;
        }
    }
    if (!out) {
        for (const auto& d : devices) {
            if (d.id != cap->id && !d.isVirtual) {
                out = &d;
                break;
            }
        }
    }
    if (!out) {
        plan.reason = "no_output_device";
        return plan;
    }
    if (out->id == cap->id) {
        plan.reason = "loop_prevented";
        return plan;
    }

    plan.outputId = out->id;
    plan.outputName = out->name;
    plan.ok = true;
    return plan;
}

/**
 * Ennyi teljes csend után a híd megállítja a DAC-kimenetét (a hangfolyam nyitva marad, csak nem fut). Futó kimeneti
 * hangfolyam mellett a Windows nem tud alvó (Modern Standby) állapotba lépni, és hibernálni sem (hibajelentés
 * 2026-12-04, powercfg /sleepstudy: „Audio Activity”). Az első hallható mintára a kimenet azonnal újraindul.
 */
constexpr std::chrono::milliseconds kBridgeIdleAfter{10000};

/** Álljon-e meg a futó híd kimenete (tiszta logika): csak futó kimenetnél, kBridgeIdleAfter csend után. */
inline bool bridgeShouldIdle(bool outputRunning, std::chrono::steady_clock::duration silentFor) {
    return outputRunning && silentFor >= kBridgeIdleAfter;
}

/** A beépített lejátszó szünete / vége után ennyit vár a híd, mielőtt visszaveszi a DAC-ot (gyors szünet-folytatásnál ne váltogasson). */
constexpr std::chrono::milliseconds kPlayerGrace{2000};
/** A suspendForPlayer() jelzője legfeljebb eddig tartja vissza a hidat, ha a lejátszó közben nem szólalt meg (hibás nyitás). */
constexpr std::chrono::milliseconds kPlayerSuspendTimeout{10000};

/**
 * Foglalja-e még a beépített lejátszó a DAC-ot (tiszta logika, platformfüggetlenül tesztelhető).
 * playing: a lejátszó most szól; suspended / sinceSuspend: a lejátszó épp nyit (suspendForPlayer óta eltelt idő);
 * everPlayed / sincePlaying: mikor szólt utoljára.
 */
inline bool playerHoldsDac(bool playing, bool suspended, std::chrono::steady_clock::duration sinceSuspend, bool everPlayed,
                           std::chrono::steady_clock::duration sincePlaying) {
    if (playing) return true;
    if (suspended && sinceSuspend < kPlayerSuspendTimeout) return true;
    return everPlayed && sincePlaying < kPlayerGrace;
}

// ---------------------------------------------------------------------------------------------------------------
// Forrásráta-követés (automatikus): ha egy lejátszó (pl. a TIDAL „Exclusive Mode”-ja) kizárólagosan foglalja a kábel
// lejátszó oldalát, a loopback nem hall semmit, viszont a lejátszó a saját rátáján, a Windows keverője nélkül szól a
// kábelbe. Ilyenkor a híd a kábel rögzítő oldaláról (pl. „CABLE Output”) olvas; ha a kábel kizárólagos módban egyetlen
// rátát fogad el, az a forrás rátája, és azon nyit. Különben megosztott módban (a kábel formátumán) rögzít.
// ---------------------------------------------------------------------------------------------------------------

/**
 * Ennyi ideig kell a kábelnek folyamatosan szabadnak lennie, hogy a híd visszatérjen a loopbackre: számváltáskor a
 * kizárólagos lejátszó (pl. TIDAL) röviden elengedi és újranyitja a kábelt, ez nem forrásváltás. Valódi idő, nem
 * körszám: a figyelőszál beállítás- és eszközváltozáskor 1 s-nál sűrűbben is ébred.
 */
constexpr std::chrono::milliseconds kFollowReleaseDelay{5000};

/** A kizárólagos forrás állapota: kizárólagosan foglalt kábel → rögzítő oldal; tartósan szabad kábel → loopback. */
struct SourceFollowState {
    bool exclusiveSource = false;
    bool freeing = false;                                 // a kábel szabad, a visszaváltás ideje fut
    std::chrono::steady_clock::time_point freeSince{};    // mióta folyamatosan szabad
};

inline bool updateSourceFollow(SourceFollowState& s, bool heldNow, std::chrono::steady_clock::time_point now) {
    if (heldNow) {
        s.exclusiveSource = true;
        s.freeing = false;
    } else if (s.exclusiveSource) {
        if (!s.freeing) {
            s.freeing = true;
            s.freeSince = now;
        } else if (now - s.freeSince >= kFollowReleaseDelay) {
            s = SourceFollowState{};
        }
    }
    return s.exclusiveSource;
}

/** A forrás rátája a kábel kizárólagosan elfogadott rátáiból: csak akkor ismert, ha egyetlen ilyen van (0: nem ismert). */
inline uint32_t pickFollowRate(const std::vector<uint32_t>& exclusiveRates) {
    return exclusiveRates.size() == 1 ? exclusiveRates.front() : 0;
}

namespace follow_detail {
inline std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
/** Zárójeles utótag a névben, pl. "(VB-Audio Virtual Cable)". */
inline std::string suffix(const std::string& name) {
    const size_t p = name.rfind('(');
    return p == std::string::npos ? std::string() : lower(name.substr(p));
}
inline bool genericContainer(const std::string& c) {
    const std::string l = lower(c);
    return l.empty() || l == "{00000000-0000-0000-ffff-ffffffffffff}" || l == "{00000000-0000-0000-0000-000000000000}";
}
} // namespace follow_detail

/**
 * A kábel lejátszó oldalához tartozó rögzítő oldal (pl. „CABLE Input” → „CABLE Output”). Sorrend: azonos adapter
 * (PKEY_DeviceInterface_FriendlyName), azonos, nem általános tároló-azonosító, végül a név (azonos zárójeles utótag,
 * „Output” a névben). Több találatnál az „Output” nevű az első. nullptr: nincs egyértelmű pár.
 */
inline const EndpointKeyInfo* pickCablePair(const EndpointKeyInfo& render, const std::vector<EndpointKeyInfo>& captures) {
    using namespace follow_detail;
    auto choose = [&](auto pred) -> const EndpointKeyInfo* {
        std::vector<const EndpointKeyInfo*> m;
        for (const auto& c : captures)
            if (pred(c)) m.push_back(&c);
        if (m.size() == 1) return m.front();
        const EndpointKeyInfo* out = nullptr;
        int outs = 0;
        for (const auto* c : m)
            if (lower(c->name).find("output") != std::string::npos) { out = c; ++outs; }
        return outs == 1 ? out : nullptr;
    };
    if (!render.iface.empty())
        if (const auto* c = choose([&](const EndpointKeyInfo& c) { return c.iface == render.iface; })) return c;
    if (!genericContainer(render.container))
        if (const auto* c = choose([&](const EndpointKeyInfo& c) { return c.container == render.container; })) return c;
    const std::string suf = suffix(render.name);
    if (!suf.empty())
        if (const auto* c = choose([&](const EndpointKeyInfo& c) { return suffix(c.name) == suf; })) return c;
    return nullptr;
}

class WinLiveBridge {
public:
    WinLiveBridge()
        : loopback_("live-loopback"),
          output_(std::make_unique<player::WasapiPlayerOutput>("live-wasapi"),
                  std::make_unique<player::AsioPlayerOutput>()) {}

    ~WinLiveBridge() { stop(); }

    WinLiveBridge(const WinLiveBridge&) = delete;
    WinLiveBridge& operator=(const WinLiveBridge&) = delete;

    /**
     * A megőrzött alapértelmezett-eszköz állapot fájlja (start() előtt). Ha az előző futás a kábelen hagyta a
     * rendszer kimenetét (összeomlás, kilőtt folyamat), a figyelőszál első köre visszaállítja, ha a híd most ki van kapcsolva.
     */
    void setStateFile(const std::wstring& path, const std::wstring& cablePath = {}, const std::wstring& cableCapturePath = {}) {
        std::lock_guard<std::mutex> lk(mu_);
        if (started_) return;
        stateFile_ = path;
        defState_ = loadDefaultDeviceState(path);
        syncRealOutputId();
        // A kábel eredeti formátuma (ha az előző futás átállítva hagyta): kikapcsolt hídnál az első kör visszaállítja
        cableIn_.file = cablePath;
        cableIn_.st = loadCableFormatState(cablePath);
        cableOut_.file = cableCapturePath;
        cableOut_.st = loadCableFormatState(cableCapturePath);
    }

    /**
     * isPlayerPlaying: szól-e most a beépített lejátszó. releasePlayer: a nem szóló (szünetelő / véget ért) lejátszó
     * engedje el a kimenetét; true, ha a DAC szabad (nincs nyitott kimenete). A híd a DAC megnyitása előtt hívja.
     */
    void start(player::ExclusiveDsp* dsp, std::function<bool()> isPlayerPlaying, std::function<bool()> releasePlayer = {}) {
        std::lock_guard<std::mutex> lk(mu_);
        if (started_) return;
        dsp_ = dsp;
        isPlayerActive_ = std::move(isPlayerPlaying);
        releasePlayer_ = std::move(releasePlayer);
        output_.setExclusiveDsp(dsp_);
        // A híd csak kizárólagos módban szólhat: sikertelen kizárólagos nyitásnál a DAC-ot meg sem nyitjuk megosztottan
        // (a megnyitás-bezárás 10 s-onként megzavarta a DAC-on szóló programok hangját)
        output_.wasapi().setExclusiveOnly(true);
        quit_ = false;
        started_ = true;
        watchThread_ = std::thread(&WinLiveBridge::watchLoop, this);
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!started_) return;
            quit_ = true;
        }
        cv_.notify_all();
        if (watchThread_.joinable()) watchThread_.join();
        teardownPipeline();
        // Kilépés: a rendszer kimenete visszaáll a valódi eszközre (különben a hang a kábelben elveszne), utána a kábel
        // eredeti formátuma (ekkor már senki nem szól a kábelre, a váltás mást nem zavar)
        if (defState_.engaged) releaseDefault(WasapiLoopback::listRenderEndpoints());
        releaseCable();
        std::lock_guard<std::mutex> lk(mu_);
        started_ = false;
    }

    void setOptions(const audioopt::AudioOptions& o) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            savedOpts_ = o;
            opts_ = liveq::liveUpsampleOptions(savedOpts_, qualityTier_, kLiveCapImplemented);
            wake_ = true;
            optsGen_++;
        }
        cv_.notify_all();
    }

    /**
     * A legutóbb alkalmazott fokozat (ParamData::qualityTier; bármely szálról). A híd a Legjobb fokozat hosszú szűrője
     * helyett a Lineárist futtatja (liveq::liveUsesFastFilter); csak akkor tervez újra, ha emiatt más szűrő kell.
     */
    void setQualityTier(int32_t tier) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (tier == qualityTier_) return;
            qualityTier_ = tier;
            audioopt::AudioOptions o = liveq::liveUpsampleOptions(savedOpts_, qualityTier_, kLiveCapImplemented);
            if (sameBridgeOpts(o, opts_)) return;
            opts_ = std::move(o);
            wake_ = true;
            optsGen_++;
        }
        cv_.notify_all();
    }

    /**
     * Böngésző vagy videó szól (az élő korlát döntése; bármely szálról): a híd is kis késésű szűrőre vált (live_bridge_pair.hpp).
     * now: a felhasználó saját kapcsolása, nem vár csendre.
     */
    void setShortPath(bool on, bool now = false) { bridge_.setShort(on, now); }
    /** Fut-e olyan híd, amelynek a késését a rövid út csökkentené. */
    bool shortPathMatters() const { return isActive() && bridge_.shortWouldHelp(); }

    /**
     * A felületen választott kimeneti eszköz (start() előtt; a motor élettartamáig él). Ha csatlakoztatva van, ez a
     * híd kimenete; különben a megjegyzett valódi eszköz (amelyről a Windows kimenetét a kábelre állítottuk).
     */
    void setOutputSelection(OutputSelection* sel) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!started_) outputSel_ = sel;
    }
    /** A választás változott: a figyelőszál azonnal újratervez (más eszköznél a DAC-kimenet újranyílik). */
    void outputSelectionChanged() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            wake_ = true;
            optsGen_++;
        }
        cv_.notify_all();
    }

    /**
     * Szinkron felfüggesztés, mielőtt a beépített lejátszó (FilePlayer) kinyitná a DAC-ot (megnyitás, szünetből
     * folytatás). A jelző törlődik, amint a lejátszó szól (onnan az isPlayerPlaying dönt), vagy kPlayerSuspendTimeout után.
     */
    void suspendForPlayer() {
        suspendSince_.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
        suspendedForPlayer_.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> plk(pipeMu_);
        teardownPipelineLocked();
    }

    /**
     * Videó indul a zene után: a lejátszó már áll, és a film hangja a hídon jön, ezért a híd a kPlayerGrace kivárása nélkül
     * veszi vissza a DAC-ot (különben a film eleje néma volna).
     */
    void handOverToSystem() {
        skipGrace_.store(true, std::memory_order_release);
        resumeAfterPlayer();
    }

    /** A beépített lejátszó bezárása után a figyelőszál újranyithatja a rendszerhang-hidat. */
    void resumeAfterPlayer() {
        suspendedForPlayer_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(mu_);
            wake_ = true;
        }
        cv_.notify_all();
    }

    /**
     * A Windows alvó állapotba lép (true) / felébredt (false). Alvás előtt a híd szinkron leáll (a kábel és a DAC
     * hangfolyama is), hogy ne tartsa ébren a gépet; ébredés után a figyelőszál a szokásos módon újranyit. A Windows
     * kimenete közben a kábelen marad (ébredés után ugyanoda szól a hang).
     */
    void setSleeping(bool sleeping) {
        sleeping_.store(sleeping, std::memory_order_release);
        if (sleeping) {
            std::lock_guard<std::mutex> plk(pipeMu_);
            teardownPipelineLocked();
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            wake_ = true;
        }
        cv_.notify_all();
    }

    bool isActive() const { return active_.load(std::memory_order_acquire); }
    /** A híd kimenete csend miatt áll (kBridgeIdleAfter); az első hallható mintára újraindul. */
    bool isIdle() const { return idle_.load(std::memory_order_acquire); }
    /** A híd fut, és a kimenete kizárólagos (WASAPI exclusive vagy ASIO): a DSP-lánc ilyenkor a hídban fut. */
    bool dspInEngine() const { return active_.load(std::memory_order_acquire) && output_.exclusiveActive(); }
    /**
     * A rögzítés, a híd és a kimeneti puffer késése (ms), a lánc nélkül: ennyivel később szól a hang a kábelhez képest. nullopt: nem fut,
     * csend miatt áll, vagy még nincs elég leolvasás. A motor főszála hívja, kb. 250 ms-onként (av_delay_export.hpp).
     */
    std::optional<double> sampleRouteDelayMs() {
        const auto st = bridge_.status();
        const uint64_t rates = (static_cast<uint64_t>(st.srcRate) << 32) | st.dstRate;
        if (!isActive() || rates != delayRates_) {
            delayAvg_.reset();
            delayRates_ = rates;
            bridgeMs_.store(0.0, std::memory_order_relaxed);
        }
        if (!isActive() || isIdle() || !st.prefilled) return std::nullopt;
        delayAvg_.add(st.latencyMs, st.delayEpoch);
        if (delayAvg_.ms() <= 0.0) return std::nullopt;
        const double ms = delayAvg_.ms() + kCaptureMs;
        bridgeMs_.store(ms, std::memory_order_relaxed);
        return ms + output_.bufferDelayMs();
    }
    uint32_t actualRate() const { return active_.load(std::memory_order_acquire) ? appliedDstRate_.load(std::memory_order_relaxed) : 0; }

    // ---- Túlterhelés-figyelő (1w): a közös híd és a híd kimenetének halmozott mérőszámai. Bármely szálról (a
    // hangszálról nem); mind atomi olvasás, a status() a híd meglévő állapotolvasója. A számlálók a híd
    // újrakonfigurálásakor és a kimenet újranyitásakor sem nullázódnak.
    /** A közös híd állapota (forrás- és célráta, motor, előtöltés); nem futó hídnál is a legutóbbi beállítás. */
    livebridge::BridgeStatus bridgeStatus() const { return bridge_.status(); }
    /** T2: a híd feldolgozási éhezésének és a bemenet érkezésének számlálói. */
    load::BridgeCountersSnapshot loadCountersSnapshot() const noexcept { return bridge_.loadCountersSnapshot(); }
    /** A híd munkaszálának és felmintavételező segédszálának CPU- és hangideje. */
    load::ThreadPairCpuSnapshot bridgePairCpuSnapshot() const noexcept { return bridge_.bridgePairCpuSnapshot(); }
    /** A híd felmintavételezőjének tényleges szálszáma és pontossága (bit). */
    int threadsInUse() const noexcept { return bridge_.threadsInUse(); }
    int precisionInUse() const noexcept { return bridge_.precisionInUse(); }
    /** T3: a híd kimenetének (kizárólagos WASAPI / ASIO) elkésett periódusai. */
    uint64_t outputLateAudioPeriods() const noexcept { return output_.lateAudioPeriods(); }
    /** A híd kimeneti szálának CPU- és hangideje (a DSP-lánc a hídnál itt fut). */
    load::ThreadCpuSnapshot outputDspCpuSnapshot() const noexcept { return output_.dspCpuSnapshot(); }
    /**
     * A kimenet nem a miénk (1w-2, a figyelő `outputNotOurs` kizárása): a kizárólagos kimenetet más foglalja, a híd
     * 10 s-onként újrapróbál („device_busy”). Ilyenkor a mérés nem számít.
     */
    bool outputBusy() const {
        std::lock_guard<std::mutex> lk(statusMu_);
        return lastReason_ == "device_busy";
    }
    /** A híd valódi kimeneti WASAPI-eszközének azonosítója (üres, ha a híd nem nyitott WASAPI-t vagy ASIO fut). */
    std::wstring currentOutputId() const {
        std::lock_guard<std::mutex> lk(statusMu_);
        return currentOutId_;
    }
    /**
     * A valódi DAC, amelyre a beépített lejátszónak szólnia kell, amíg a Windows kimenete a kábelen áll (különben a
     * lejátszó az alapértelmezett eszközre, azaz a kábelbe szólna, némán). Üres: a híd nem állította át a kimenetet.
     */
    std::wstring playerDeviceId() const {
        std::lock_guard<std::mutex> lk(statusMu_);
        return realOutId_;
    }

    /** A telepített virtuális kábelek listája JSON-tömbként (caps.virtualCables). */
    static std::string virtualCablesJson() {
        std::string j = "[";
        bool first = true;
        for (const auto& d : WasapiLoopback::listRenderEndpoints()) {
            if (!d.isVirtual) continue;
            if (!first) j += ",";
            first = false;
            j += "{\"id\":\"" + audioopt::jsonStringBody(d.idUtf8) + "\",\"name\":\"" +
                 audioopt::jsonStringBody(d.name) + "\",\"isDefault\":" + (d.isDefault ? "true" : "false") + "}";
        }
        j += "]";
        return j;
    }

    /** Állapot JSON mező (vesszővel kezdve, a cb.statusFields-hez). */
    std::string statusJson() const {
        const bool act = active_.load(std::memory_order_acquire);
        const auto st = act ? bridge_.status() : livebridge::BridgeStatus{};
        std::string reason, capName, outName;
        uint32_t src = 0, tgt = 0;
        {
            std::lock_guard<std::mutex> lk(statusMu_);
            reason = lastReason_;
            capName = captureName_;
            outName = outputName_;
            src = lastSrcRate_;
            tgt = lastTargetRate_;
        }
        // Az átlagos késés, amelyet a böngészőbővítmény is kap (sampleRouteDelayMs); amíg nincs elég leolvasás, a pillanatnyi
        const double known = bridgeMs_.load(std::memory_order_relaxed), bridgeMs = !act ? 0.0 : known > 0.0 ? known : st.latencyMs + kCaptureMs;
        // Átengedés (a DAC nem tud többet, mint a kábel): a hang átalakítás nélkül, a DSP-láncon át megy a DAC-ra
        const char* conv = (act && st.srcRate != st.dstRate)
            ? audioopt::upsampleConverterCode(st.engineType)
            : "none";
        // A rögzítés módja (forrásráta-követés): "loopback" (a kábel keverése után, a kábel formátumán), "exclusive"
        // (kizárólagos lejátszó, a kábel rögzítő oldaláról a forrás saját rátáján), "capture" (kizárólagos lejátszó, a
        // rögzítő oldalról megosztott módban: a forrás rátája nem állapítható meg)
        const char* mode = !captureEndpointActive_.load(std::memory_order_acquire) ? "loopback"
                           : loopback_.exclusiveCapture()                         ? "exclusive"
                                                                                  : "capture";
        char buf[640];
        std::snprintf(buf, sizeof(buf),
                      ",\"liveUpsample\":{\"active\":%s,\"ownEngine\":%s,\"engine\":%d,"
                      "\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                      "\"latencyMs\":%.1f,\"driftPpm\":%.1f,\"underruns\":%llu,"
                      "\"reason\":\"%s\",\"converter\":\"%s\",\"captureMode\":\"%s\","
                      "\"captureDevice\":\"%s\",\"outputDevice\":\"%s\"%s%s}",
                      act ? "true" : "false",
                      act ? "true" : "false",
                      act ? st.engineType : 0,
                      act ? st.srcRate : src,
                      act ? st.dstRate : tgt,
                      act ? output_.actualRate() : 0u,
                      bridgeMs,
                      act ? st.driftPpm : 0.0,
                      static_cast<unsigned long long>(act ? st.underruns : 0),
                      audioopt::jsonStringBody(reason).c_str(),
                      conv,
                      mode,
                      audioopt::jsonStringBody(capName).c_str(),
                      audioopt::jsonStringBody(outName).c_str(),
                      st.shortPath ? ",\"shortPath\":true" : "",
                      st.shortFailed ? ",\"shortFailed\":true" : "");
        if (!act) return buf;
        char out[48];
        std::snprintf(out, sizeof(out), ",\"liveOutputMs\":%.1f", output_.bufferDelayMs());   // a kizárólagos kimenet puffere
        return std::string(buf) + out;
    }

private:
    static constexpr double kCaptureMs = 10.0;   // a loopback 10 ms-os adagokban ad (test_bridge_delay.cpp méri)

    void setStatus(const std::string& reason, const std::string& capName, const std::string& outName,
                   uint32_t srcRate, uint32_t targetRate) {
        std::lock_guard<std::mutex> lk(statusMu_);
        lastReason_ = reason;
        captureName_ = capName;
        outputName_ = outName;
        lastSrcRate_ = srcRate;
        lastTargetRate_ = targetRate;
    }

    void teardownPipeline() {
        std::lock_guard<std::mutex> plk(pipeMu_);
        teardownPipelineLocked();
    }

    /** Foglalja-e még a beépített lejátszó a DAC-ot (csak a figyelőszál hívja). */
    bool playerHolds() {
        const auto now = std::chrono::steady_clock::now();
        const bool playing = isPlayerActive_ && isPlayerActive_();
        if (skipGrace_.exchange(false, std::memory_order_acq_rel) && !playing) playerEverPlayed_ = false;
        if (playing) {
            lastPlayerPlaying_ = now;
            playerEverPlayed_ = true;
            suspendedForPlayer_.store(false, std::memory_order_release);   // az átadás kész: innen a lejátszó állapota dönt
        }
        const bool suspended = suspendedForPlayer_.load(std::memory_order_acquire);
        const auto since = now - std::chrono::steady_clock::time_point(
                                     std::chrono::steady_clock::duration(suspendSince_.load(std::memory_order_relaxed)));
        const bool holds = playerHoldsDac(playing, suspended, since, playerEverPlayed_, now - lastPlayerPlaying_);
        if (suspended && !holds) suspendedForPlayer_.store(false, std::memory_order_release);   // a lejátszó nem szólalt meg
        return holds;
    }

    void setCurrentOutId(const std::wstring& id) {
        std::lock_guard<std::mutex> lk(statusMu_);
        currentOutId_ = id;
    }

    static int64_t nowNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    /** A kábelről érkező blokk (a lehallgatás szálán): hallható-e, és ha a kimenet csend miatt áll, ébresztés. */
    void onCaptureFrames(const float* lr, size_t frames) {
        if (!active_.load(std::memory_order_relaxed)) return;
        if (hasSound(lr, frames * 2)) {
            lastSoundNs_.store(nowNs(), std::memory_order_relaxed);
            // A kimenet csend miatt áll: a blokk már a hídba megy, a DAC-ot a figyelőszál azonnal elindítja
            if (idle_.exchange(false, std::memory_order_acq_rel)) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    wake_ = true;
                }
                cv_.notify_all();
            }
        }
        // Álló kimenetnél nem töltjük a hidat (különben a felgyűlt csend késleltetné a hangot az újrainduláskor)
        if (!idle_.load(std::memory_order_acquire)) bridge_.pushInput(lr, frames);
    }

    /**
     * Csend miatti megállítás / újraindítás (a figyelőszál, pipeMu_ alatt). A hangfolyam nyitva marad (a DAC a hídé),
     * csak a WASAPI / ASIO kimenet áll: futó hangfolyam nélkül a Windows elalhat.
     */
    void applyIdleLocked() {
        if (!pipeRunning_ || !active_.load(std::memory_order_acquire)) return;
        const auto silent = std::chrono::nanoseconds(nowNs() - lastSoundNs_.load(std::memory_order_relaxed));
        if (!idle_.load(std::memory_order_acquire) && bridgeShouldIdle(true, silent)) {
            idle_.store(true, std::memory_order_release);
            // A beállítás után újra: ha közben hang jött, a lehallgatás már törölte a jelzőt (lent újraindul)
            output_.setActive(false);
            outputPaused_ = true;
            std::cout << "[Felmintavételezés/Win] Csend: a rendszerhang-híd kimenete megáll (a gép elalhat).\n";
        }
        if (outputPaused_ && !idle_.load(std::memory_order_acquire)) {
            bridge_.reprime();   // az újraindulás előtöltéssel (nincs alulfutás az első pillanatban)
            output_.setActive(true);
            outputPaused_ = false;
            std::cout << "[Felmintavételezés/Win] Hang érkezett: a rendszerhang-híd kimenete újraindul.\n";
        }
    }

    /** A csend-állapot alaphelyzete (a kimenet nyitásakor / zárásakor). */
    void resetIdle() {
        idle_.store(false, std::memory_order_release);
        outputPaused_ = false;
        lastSoundNs_.store(nowNs(), std::memory_order_relaxed);
    }

    /** Csak a DAC-kimenet és a konverter leállítása (a kábel lehallgatása marad, hogy a mintavétele látsszon). */
    void closeOutputLocked() {
        if (!pipeRunning_) return;
        resetIdle();
        active_.store(false, std::memory_order_release);
        output_.setActive(false);
        output_.close();
        bridge_.stop();
        pipeRunning_ = false;
        appliedSrcRate_ = 0;
        appliedDstRate_.store(0, std::memory_order_relaxed);
        appliedOutId_.clear();
        setCurrentOutId({});
    }

    static const WasapiEndpointInfo* findDefault(const std::vector<WasapiEndpointInfo>& devices) {
        for (const auto& d : devices)
            if (d.isDefault) return &d;
        return nullptr;
    }

    void syncRealOutputId() {
        std::lock_guard<std::mutex> lk(statusMu_);
        realOutId_ = defState_.engaged ? defState_.restoreId : std::wstring{};
    }

    void persistDefaultState() {
        syncRealOutputId();
        if (!saveDefaultDeviceState(stateFile_, defState_))
            std::cerr << "[Felmintavételezés/Win] Az eszközállapot nem menthető.\n";
    }

    /**
     * A kábel egyik oldala, amelynek formátumát a híd átállítja: a lejátszó oldal (pl. „CABLE In 16ch”, ide szólnak a
     * programok), illetve a rögzítő oldal (pl. „CABLE Output”, kizárólagos lejátszónál innen olvas a híd). Mindkettő
     * saját állapotfájllal, hogy összeomlás után is visszaálljon.
     */
    struct CableSide {
        std::wstring file;
        CableFormatState st;
        std::wstring failId;   // ezen az eszközön nem sikerült a formátumváltás (a híd kikapcsolásáig nem próbáljuk újra)
        uint32_t failRate = 0; // erre a rátára nem sikerült (más ráta választásakor újrapróbáljuk)
    };

    static void persistSide(CableSide& s) {
        if (!s.file.empty() && !saveCableFormatState(s.file, s.st))
            std::cerr << "[Felmintavételezés/Win] A kábel formátumának állapota nem menthető.\n";
    }

    /**
     * Az eszköz mintavétele rate legyen (a felületen választott kábelráta; a rögzítés indítása előtt: a formátumváltás
     * az eszköz nyitott hangfolyamait érvényteleníti, ezért a kábel lehallgatása csak utána indulhat). Ilyenkor a
     * programok még a valódi eszközre szólnak (a kábelre csak a híd sikeres indulása után áll át a rendszer), a váltás
     * őket nem zavarja. Ha a felhasználó szólás közben választ új rátát, a kábelre szóló programok hangfolyama
     * újranyílik (rövid szünet).
     */
    static void applySide(CableSide& s, const std::wstring& id, const std::string& name, uint32_t rate) {
        if (id.empty()) return;
        if (s.st.saved() && s.st.cableId != id) releaseSide(s);   // másik kábelre váltottak
        if (s.failRate != rate) s.failId.clear();                 // új rátát választottak: újrapróbálható
        if (s.failId == id) return;
        FormatBlob dev, mix;
        if (!getCableFormats(id, dev, mix)) {
            s.failId = id;
            s.failRate = rate;
            std::cerr << "[Felmintavételezés/Win] A kábel (" << name << ") formátuma nem olvasható; marad a Windows beállítása.\n";
            return;
        }
        const uint32_t was = formatBlobRate(dev);
        const auto a = planCableEngage(s.st, id, dev, mix, rate);
        if (a.stateChanged) persistSide(s);
        if (!a.set) return;
        if (setCableFormats(id, a.deviceFmt, a.mixFmt)) {
            std::cout << "[Felmintavételezés/Win] A kábel (" << name << ") mintavétele: " << was << " -> " << rate
                      << " Hz.\n";
            Sleep(100);   // a Windows hangmotorja újraindítja a végpontot
            return;
        }
        s.failId = id;
        s.failRate = rate;
        std::cerr << "[Felmintavételezés/Win] A kábel (" << name << ") nem állítható " << rate << " Hz-re; marad "
                  << was << " Hz (a Windows alakít át).\n";
        // Semmi nem változott: ha a mostani formátum az eredeti, nincs mit visszaállítani
        if (formatBlobRate(s.st.deviceFmt) == was) {
            s.st = CableFormatState{};
            persistSide(s);
        }
    }

    /** Az eszköz eredeti formátuma vissza (kikapcsolás, kilépés, összeomlás utáni indulás kikapcsolt híddal). */
    static void releaseSide(CableSide& s) {
        if (!s.st.saved()) return;
        const std::wstring id = s.st.cableId;
        FormatBlob dev, mix;
        if (!getCableFormats(id, dev, mix)) return;   // a kábel most nem érhető el: az állapot marad, később újra
        const auto a = planCableRelease(s.st, dev);
        if (a.stateChanged) persistSide(s);
        if (!a.set) return;
        if (setCableFormats(id, a.deviceFmt, a.mixFmt))
            std::cout << "[Felmintavételezés/Win] A kábel mintavétele visszaállt: " << formatBlobRate(a.deviceFmt) << " Hz.\n";
        else
            std::cerr << "[Felmintavételezés/Win] A kábel eredeti formátuma nem állítható vissza.\n";
    }

    /** Mindkét oldal eredeti formátuma vissza. */
    void releaseCable() {
        releaseSide(cableIn_);
        releaseSide(cableOut_);
    }

    /** A kábel rögzítő oldala (pl. „CABLE Output”); kábelenként egyszer keressük meg. Üres, ha nincs egyértelmű pár. */
    void ensurePair(const WinBridgeDevicePlan& plan) {
        if (pairForId_ == plan.captureId) return;
        pairForId_ = plan.captureId;
        const EndpointKeyInfo* p =
            pickCablePair(WasapiLoopback::endpointKeysById(plan.captureId), WasapiLoopback::listCaptureEndpoints());
        pairId_ = p ? p->id : std::wstring{};
        pairName_ = p ? p->name : std::string{};
    }

    /** A rendszer kimenete a kábelre (a programok oda szólnak, a híd viszi a DAC-ra). */
    void engageDefault(const std::vector<WasapiEndpointInfo>& devices, const WinBridgeDevicePlan& plan) {
        const WasapiEndpointInfo* def = findDefault(devices);
        std::wstring fallback = plan.outputId;
        if (fallback.empty()) {   // ASIO: a visszaállítási cél az első valódi eszköz
            for (const auto& d : devices)
                if (!d.isVirtual && d.id != plan.captureId) { fallback = d.id; break; }
        }
        const auto a = planEngage(defState_, def ? def->id : std::wstring{}, def ? def->isVirtual : false,
                                  plan.captureId, fallback);
        if (a.stateChanged) persistDefaultState();
        if (!a.setDefault) return;
        if (setDefaultRenderDeviceId(a.target)) {
            std::cout << "[Felmintavételezés/Win] A Windows hangkimenete: " << plan.cableName << " (rendszerhang a hídon át).\n";
            setDefaultFailLogged_ = false;
        } else if (!setDefaultFailLogged_) {
            setDefaultFailLogged_ = true;
            std::cerr << "[Felmintavételezés/Win] A Windows alapértelmezett hangkimenete nem állítható át a kábelre.\n";
        }
    }

    /** A rendszer kimenete vissza a megjegyzett valódi eszközre (normál üzem, virtuális kábel nélkül). */
    void releaseDefault(const std::vector<WasapiEndpointInfo>& devices) {
        if (!defState_.engaged) return;
        const WasapiEndpointInfo* def = findDefault(devices);
        std::wstring target = defState_.restoreId;
        bool targetPresent = false;
        for (const auto& d : devices)
            if (d.id == target && !d.isVirtual) targetPresent = true;
        const auto a = planRelease(defState_, def ? def->id : std::wstring{}, def ? def->isVirtual : false);
        if (a.stateChanged) persistDefaultState();
        if (!a.setDefault || !targetPresent) return;
        if (setDefaultRenderDeviceId(a.target)) {
            std::string name;
            for (const auto& d : devices)
                if (d.id == a.target) name = d.name;
            std::cout << "[Felmintavételezés/Win] A Windows hangkimenete visszaállt: " << name << ".\n";
        } else {
            std::cerr << "[Felmintavételezés/Win] A Windows alapértelmezett hangkimenete nem állítható vissza.\n";
        }
    }

    /**
     * A DAC kimenete csak megosztott módban nyílt meg (más program foglalja: "busy"), vagy menet közben került oda.
     * Megosztott módban a hídban nem fut a DSP-lánc, a valódi eszköz Equalizer APO-ja pedig a kábelé mellett másodszor
     * dolgozna: a híd ezért leáll, a rendszer kimenete visszakerül a valódi eszközre (normál üzem, a plugin egyszer
     * dolgozik), és 10 s múlva (vagy új beállításnál) újrapróbálja. A kábel lehallgatása marad.
     */
    void busyFallbackLocked(const WinBridgeDevicePlan& plan, const std::string& key, uint32_t srcRate, uint32_t dstRate) {
        resetIdle();
        active_.store(false, std::memory_order_release);
        output_.setActive(false);
        output_.close();
        bridge_.stop();
        pipeRunning_ = false;
        appliedSrcRate_ = 0;
        appliedDstRate_.store(0, std::memory_order_relaxed);
        appliedOutId_.clear();
        setCurrentOutId({});
        releaseDefault(WasapiLoopback::listRenderEndpoints());
        failKey_ = key;
        failTime_ = std::chrono::steady_clock::now();
        failRetry_ = std::chrono::seconds(10);
        {
            std::lock_guard<std::mutex> lk(mu_);
            failGen_ = optsGen_;
        }
        setStatus("device_busy", plan.captureName, plan.outputName, srcRate, dstRate);
        if (!busyLogged_) {
            busyLogged_ = true;
            std::cout << "[Felmintavételezés/Win] A kimenet (" << plan.outputName
                      << ") nem nyitható meg kizárólagosan (foglalt): normál üzem, 10 s-onként újrapróba.\n";
        }
    }

    void teardownPipelineLocked() {
        if (!pipeRunning_ && !loopbackRunning_) return;
        resetIdle();
        active_.store(false, std::memory_order_release);
        output_.setActive(false);
        output_.close();
        loopback_.setFrameCallback(nullptr);
        loopback_.stop();
        loopbackRunning_ = false;
        bridge_.stop();
        pipeRunning_ = false;
        appliedSrcRate_ = 0;
        appliedDstRate_.store(0, std::memory_order_relaxed);
        appliedCapId_.clear();
        appliedCfg_ = CaptureConfig{};
        captureEndpointActive_.store(false, std::memory_order_release);
        appliedOutId_.clear();
        setCurrentOutId({});
    }

    static bool sameBridgeOpts(const audioopt::AudioOptions& a, const audioopt::AudioOptions& b) {
        return a.upsampleEngine == b.upsampleEngine &&
               a.upsamplePreset == b.upsamplePreset &&
               a.upsamplePrecision == b.upsamplePrecision &&
               std::abs(a.upsamplePhase - b.upsamplePhase) < 1e-4 &&
               std::abs(a.upsamplePassbandEnd - b.upsamplePassbandEnd) < 1e-4 &&
               std::abs(a.upsampleStopbandBegin - b.upsampleStopbandBegin) < 1e-4 &&
               std::abs(a.upsampleHeadroomDb - b.upsampleHeadroomDb) < 1e-3f &&
               a.upsampleTaps == b.upsampleTaps &&
               a.upsampleThreads == b.upsampleThreads &&
               a.dedicatedCore == b.dedicatedCore &&
               a.asio == b.asio &&
               a.asioDriver == b.asioDriver;
    }

    void watchLoop() {
        for (;;) {
            audioopt::AudioOptions o;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait_for(lk, std::chrono::milliseconds(1000), [&] { return wake_ || quit_; });
                if (quit_) return;
                wake_ = false;
                o = opts_;
                if (optsGen_ != failGen_) failKey_.clear();   // új beállítás: a korábbi nyitási hiba újrapróbálható
            }

            // Csend miatti megállás / újraindulás: elsőként, hogy az első hangra a DAC késlekedés nélkül induljon
            {
                std::lock_guard<std::mutex> plk(pipeMu_);
                applyIdleLocked();
            }

            // A Windows alszik (setSleeping): semmilyen hangfolyam ne fusson, ébredésig nem nyitunk újra
            if (sleeping_.load(std::memory_order_acquire)) {
                teardownPipeline();
                continue;
            }

            // Kikapcsolt híd: normál üzem, a rendszer kimenete vissza a valódi eszközre
            if (!o.upsampleSystemAudio || o.upsampleRule == audioopt::UpsampleRule::Off) {
                teardownPipeline();
                busyLogged_ = false;
                if (defState_.engaged) releaseDefault(WasapiLoopback::listRenderEndpoints());
                releaseCable();
                cableIn_.failId.clear();
                cableOut_.failId.clear();
                followState_ = SourceFollowState{};
                pairForId_.clear();
                pairMissingLogged_ = false;
                setStatus("off", "", "", 0, 0);
                continue;
            }

            const auto devices = WasapiLoopback::listRenderEndpoints();
            // A kimenet: a felületen választott eszköz (ha csatlakoztatva van), különben a megjegyzett valódi eszköz.
            // ASIO-nál a választás nem számít (a híd az ASIO-meghajtón szól).
            const OutputChoice choice = (outputSel_ && !o.asio) ? outputSel_->resolve(devices) : OutputChoice{};
            WinBridgeDevicePlan plan = chooseWinBridgeDevices(devices, o.systemCaptureDevice, o.asio,
                                                              effectiveOutputId(choice, defState_.restoreId));
            if (!plan.ok) {
                teardownPipeline();
                releaseDefault(devices);
                setStatus(plan.reason, plan.captureName, plan.outputName, 0, 0);
                continue;
            }

            // A beépített lejátszó elsőbbsége: amíg szól (vagy épp nyit, vagy kPlayerGrace-nél rövidebb ideje állt meg),
            // a DAC az övé; a rendszer kimenete marad, ahol van. A szüneteltetett / véget ért szám nem tartja vissza a hidat.
            if (playerHolds()) {
                teardownPipeline();
                setStatus("player_active", "", "", 0, 0);
                continue;
            }

            std::lock_guard<std::mutex> plk(pipeMu_);
            // Az alvásjelzés a fenti ellenőrzés után is jöhetett (setSleeping a zárra várva már leállított): ne nyissunk újra
            if (sleeping_.load(std::memory_order_acquire)) {
                teardownPipelineLocked();
                continue;
            }
            // Ha közben a lejátszó elindult, azonnal engedjük el. Különben a nem szóló lejátszó előbb elengedi a
            // kimenetét (a pozíció megmarad), és csak utána nyit a híd: a DAC nem nyílik meg kétszer.
            if (playerHolds() || (releasePlayer_ && !releasePlayer_())) {
                teardownPipelineLocked();
                setStatus("player_active", "", "", 0, 0);
                continue;
            }

            // Forrásráta-követés: ha egy lejátszó kizárólagosan foglalja a kábelt (pl. TIDAL Exclusive Mode), a saját
            // rátáján szól bele, a loopback viszont nem hallja: ilyenkor a kábel rögzítő oldaláról olvasunk
            std::wstring capId = plan.captureId;
            CaptureConfig capCfg;
            ensurePair(plan);
            if (updateSourceFollow(followState_, WasapiLoopback::renderEndpointHeldExclusively(plan.captureId),
                                   std::chrono::steady_clock::now())) {
                if (pairId_.empty() && !pairMissingLogged_) {
                    pairMissingLogged_ = true;
                    std::cerr << "[Felmintavételezés/Win] A kábelt (" << plan.cableName
                              << ") kizárólagosan foglalja egy lejátszó, de a rögzítő oldala nem található.\n";
                }
                if (!pairId_.empty()) {
                    capId = pairId_;
                    capCfg.captureEndpoint = true;
                    const std::vector<uint32_t> rates = WasapiLoopback::exclusiveCaptureRates(pairId_);
                    const uint32_t r = pickFollowRate(rates);
                    // A saját kizárólagos rögzítésünk közben a próba nem mindig ad választ: ilyenkor marad a mostani ráta
                    const bool ours = loopbackRunning_ && appliedCapId_ == pairId_ && appliedCfg_.exclusiveRate &&
                                      loopback_.active();
                    capCfg.exclusiveRate = (ours && r == 0) ? appliedCfg_.exclusiveRate : r;
                    if (!ours) lastProbeRates_ = rates;
                    plan.captureName = pairName_;   // a felületen a tényleges rögzítő eszköz látszik
                }
            }

            // 1. Virtuális kábel loopback (vagy rögzítő oldal) indítása / átváltása (előtte a kábel mintavétele: a
            //    felületen választott ráta, alapból kCableRate)
            const uint32_t cableRate = o.systemCableRate ? o.systemCableRate : kCableRate;
            if (!loopbackRunning_ || appliedCapId_ != capId || appliedCfg_ != capCfg || appliedCableRate_ != cableRate) {
                // Ha a híd már szól, csak a rögzítést cseréljük: a DAC nyitva marad, a híd újra kivárja az előtöltést
                // (rövid csend, nincs eszköz-újranyitás). Ha az új forrás rátája más, lent a szokásos újranyitás jön.
                // Új kábelráta: a formátumváltás a rögzítést érvényteleníti, ezért a híd teljesen újranyit.
                const bool swapOnly = pipeRunning_ && loopbackRunning_ && appliedCableRate_ == cableRate;
                if (swapOnly) {
                    loopback_.setFrameCallback(nullptr);
                    loopback_.stop();
                    loopbackRunning_ = false;
                    bridge_.reprime();
                } else {
                    teardownPipelineLocked();   // a rögzítés eszköze vagy módja változik: a híd is újranyit
                }
                // A kábel mindkét oldala a választott rátán: a lejátszó oldal a megosztott forrásoknak (kizárólagosan
                // foglalt kábelen nem állítható), a rögzítő oldal a kizárólagos forrásnak, ha a rátája nem állapítható
                // meg (a VB-Cable rögzítő oldala bármely rátát elfogad, ilyenkor a megosztott formátuma dönt)
                if (!capCfg.captureEndpoint) applySide(cableIn_, plan.captureId, plan.cableName, cableRate);
                applySide(cableOut_, pairId_, pairName_, cableRate);
                if (capCfg.captureEndpoint) {
                    std::string list;
                    for (size_t i = 0; i < lastProbeRates_.size(); ++i) list += (i ? ", " : "") + std::to_string(lastProbeRates_[i]);
                    std::cout << "[Felmintavételezés/Win] A kábelt kizárólagosan foglalja egy lejátszó: rögzítés innen: "
                              << pairName_ << ", "
                              << (capCfg.exclusiveRate ? "kizárólagosan, " + std::to_string(capCfg.exclusiveRate) + " Hz-en (a forrás rátája)"
                                                       : std::string("megosztott módban (a forrás rátája nem állapítható meg)"))
                              << "; a kábel kizárólagos rátái: " << (list.empty() ? "nincs" : list) << ".\n";
                } else if (appliedCfg_.captureEndpoint || followLogged_) {
                    std::cout << "[Felmintavételezés/Win] A kábel szabad: vissza a loopbackre (" << plan.cableName << ").\n";
                }
                followLogged_ = capCfg.captureEndpoint;
                loopback_.setTargetDeviceId(capId);
                loopback_.setCaptureConfig(capCfg);
                loopback_.setFrameCallback([this](const float* lr, size_t frames, uint32_t) { onCaptureFrames(lr, frames); });
                loopback_.start();
                loopbackRunning_ = true;
                appliedCapId_ = capId;
                appliedCfg_ = capCfg;
                appliedCableRate_ = cableRate;
                captureEndpointActive_.store(capCfg.captureEndpoint, std::memory_order_release);
                // Rövid várakozás, hogy a loopback beolvassa a kábel mintavételi frekvenciáját
                for (int i = 0; i < 20 && !loopback_.active(); ++i) Sleep(25);
                if (swapOnly && loopback_.active() && loopback_.sampleRate() == appliedSrcRate_)
                    std::cout << "[Felmintavételezés/Win] Csak a rögzítés forrása váltott (" << loopback_.sampleRate()
                              << " Hz): a DAC nyitva marad.\n";
            }

            const uint32_t srcRate = loopback_.sampleRate();
            if (!loopback_.active() || srcRate < 8000) {
                setStatus("waiting_capture", plan.captureName, plan.outputName, srcRate, 0);
                continue;
            }

            // 2. Cél mintavétel kiszámítása a valódi DAC támogatott rátái alapján
            output_.setExclusive(true);
            output_.setAsio(o.asio, o.asioDriver);
            if (!o.asio) output_.wasapi().setTargetDeviceId(plan.outputId);
            const auto supported = output_.supportedRates();
            std::string reason;
            uint32_t dstRate = UpsampleEngine::selectTargetRate(
                srcRate, o.upsampleRule, supported, o.upsampleCustom,
                /*bypassUpsample=*/false, /*isDsd=*/false, &reason, o.upsampleMaxRate);

            // Nincs mire felmintavételezni (a DAC nem tud többet, mint a kábel): átengedés változatlan mintavétellel,
            // hogy a rendszerhang ne álljon meg. Ha a DAC a kábel mintavételét sem tudja, normál üzem (kábel nélkül).
            if (dstRate <= srcRate) {
                const bool dacTakesSrc =
                    supported.empty() || std::find(supported.begin(), supported.end(), srcRate) != supported.end();
                if (!dacTakesSrc) {
                    closeOutputLocked();
                    releaseDefault(devices);
                    setStatus(reason.empty() ? "dac_unsupported" : reason, plan.captureName, plan.outputName, srcRate, 0);
                    continue;
                }
                dstRate = srcRate;
            }

            // Ugyanez a nyitás nemrég nem sikerült: normál üzem, 30 s múlva (vagy új beállításnál) újrapróba
            const std::string key = std::to_string(srcRate) + "|" + std::to_string(dstRate) + "|" +
                                    WasapiLoopback::wideToUtf8(plan.outputId.c_str());
            if (!failKey_.empty() && failKey_ == key &&
                std::chrono::steady_clock::now() - failTime_ < failRetry_) {
                releaseDefault(devices);
                continue;
            }

            // A futó híd kimenete menet közben megosztott módba került (pl. az eszköz újranyílt, és közben más program
            // foglalta le): a DSP-lánc ilyenkor nem fut a hídban, ezért vissza a normál üzemre, és később újrapróba.
            // Ha a visszalépés oka már ismert (lastExclusiveFailure), azonnal leállunk (nincs 3 s-os dupla-DSP ablak).
            if (pipeRunning_ && !o.asio && !output_.exclusiveActive()) {
                const bool fellBack = !output_.wasapi().lastExclusiveFailure().empty();
                if (fellBack || ++sharedRounds_ >= 3) {
                    sharedRounds_ = 0;
                    busyFallbackLocked(plan, key, srcRate, dstRate);
                    continue;
                }
            } else {
                sharedRounds_ = 0;
            }

            const bool needReopen = !pipeRunning_ || appliedSrcRate_ != srcRate ||
                                    appliedDstRate_.load(std::memory_order_relaxed) != dstRate ||
                                    appliedOutId_ != plan.outputId ||
                                    !sameBridgeOpts(appliedOpts_, o);
            if (!needReopen) {
                // A rendszer kimenete maradjon a kábelen (ha a felhasználó közben másik valódi eszközt választott,
                // az lesz a híd kimenete, a rendszer pedig visszakerül a kábelre)
                engageDefault(devices, plan);
                setStatus("", plan.captureName, plan.outputName, srcRate, dstRate);
                continue;
            }

            // 3. Újranyitás az új mintavétellel / motorral
            resetIdle();
            active_.store(false, std::memory_order_release);
            output_.setActive(false);
            output_.close();
            bridge_.stop();

            auto markFailed = [&] {
                failKey_ = key;
                failTime_ = std::chrono::steady_clock::now();
                failRetry_ = std::chrono::seconds(30);
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    failGen_ = optsGen_;
                }
                setCurrentOutId({});
                releaseDefault(devices);   // a hang ne vesszen el a kábelben
            };
            if (!bridge_.configure(srcRate, dstRate, o) || !bridge_.start()) {
                pipeRunning_ = false;
                setStatus("bridge_failed", plan.captureName, plan.outputName, srcRate, dstRate);
                markFailed();
                continue;
            }
            // A nyitás előtt rögzítjük a valódi céleszközt, hogy a PlayerDsp::prepare() ezen ellenőrizze a hardveres hangerőt
            setCurrentOutId(o.asio ? std::wstring{} : plan.outputId);
            std::string err;
            const bool bridgeResampled = (srcRate != dstRate);
            if (!output_.open(dstRate, [this, bridgeResampled](float* dst, size_t n) {
                    bridge_.pullOutput(dst, n);
                    if (dsp_) dsp_->setInputModified(bridgeResampled);
                }, &err)) {
                // A kizárólagos nyitás nem sikerült (a híd nem lép vissza megosztott módba, setExclusiveOnly): az eszközt
                // más program használja, vagy nem engedi / nem tudja a formátumot. Normál üzem, 10 s múlva újrapróba
                // (ugyanúgy, mint korábban a megosztott visszalépés után), csak most a DAC-hoz nem nyúltunk.
                if (!o.asio && !output_.wasapi().lastExclusiveFailure().empty()) {
                    busyFallbackLocked(plan, key, srcRate, dstRate);
                    continue;
                }
                bridge_.stop();
                pipeRunning_ = false;
                setStatus(err.empty() ? "open_failed" : err, plan.captureName, plan.outputName, srcRate, dstRate);
                std::cerr << "[Felmintavételezés/Win] A kimenet nem nyitható meg (" << plan.outputName
                          << ", " << dstRate << " Hz): " << err << "\n";
                markFailed();
                continue;
            }
            // A kimenet megnyílt, de nem kizárólagosan (az eszközt más program foglalja: "busy"): megosztott módban a
            // DSP-lánc nem fut a hídban, a valódi eszköz Equalizer APO-ja pedig a kábelével együtt kétszer dolgozna.
            // Ezért a híd nem indul: normál üzem (a rendszer kimenete a valódi eszközön), 5 s múlva újrapróba.
            if (!o.asio && !output_.exclusiveActive()) {
                busyFallbackLocked(plan, key, srcRate, dstRate);
                continue;
            }
            failKey_.clear();
            if (busyLogged_) {
                std::cout << "[Felmintavételezés/Win] A kimenet felszabadult, a rendszerhang-híd elindul.\n";
                busyLogged_ = false;
            }
            // Csak a sikeres nyitás után: a programok hangja innentől a kábelen és a hídon át jut a DAC-ra
            engageDefault(devices, plan);

            appliedSrcRate_ = srcRate;
            appliedDstRate_.store(dstRate, std::memory_order_relaxed);
            appliedOutId_ = plan.outputId;
            appliedOpts_ = o;
            pipeRunning_ = true;
            resetIdle();   // friss indulás: a csendidő innen számít
            active_.store(true, std::memory_order_release);
            output_.setActive(true);
            setStatus("", plan.captureName, plan.outputName, srcRate, dstRate);
            std::cout << "[Felmintavételezés/Win] Rendszerhang aktív: " << plan.captureName << " (" << srcRate
                      << " Hz) -> " << plan.outputName << " (" << dstRate << " Hz, "
                      << (dstRate == srcRate ? std::string("átengedés") : audioopt::upsampleEngineLabel(o.upsampleEngine))
                      << ").\n";
            // Diagnosztikai tájékoztató (eszközönként egyszer): ha a céleszközön gyártói hangfeldolgozás (APO) aktív,
            // a kizárólagos mód azt megkerüli, ezért a hangszín eltérhet a Windows megosztott módjától
            if (!o.asio && !plan.outputId.empty() && plan.outputId != vendorApoLoggedId_) {
                vendorApoLoggedId_ = plan.outputId;
                const auto vendorApos = vendorAposOnRenderDevice(plan.outputId);
                if (!vendorApos.empty()) {
                    std::string list;
                    for (size_t i = 0; i < vendorApos.size(); ++i) {
                        if (i) list += ", ";
                        list += vendorApos[i];
                    }
                    std::cout << "[Felmintavételezés/Win] Megjegyzés: a(z) „" << plan.outputName
                              << "” eszközön gyártói hangfeldolgozás aktív (" << list
                              << "); kizárólagos módban ez kimarad, ezért a hangszín eltérhet a normál módtól.\n";
                }
            }
        }
    }

    player::ExclusiveDsp* dsp_ = nullptr;
    OutputSelection* outputSel_ = nullptr;   // a felületen választott kimenet (a motoré; nullptr: nincs választó)
    std::function<bool()> isPlayerActive_;   // szól-e a beépített lejátszó
    std::function<bool()> releasePlayer_;    // a nem szóló lejátszó engedje el a kimenetét (true: a DAC szabad)
    std::chrono::steady_clock::time_point lastPlayerPlaying_{};   // csak a figyelőszál
    bool playerEverPlayed_ = false;
    std::atomic<bool> skipGrace_{false};   // handOverToSystem()
    std::atomic<std::chrono::steady_clock::rep> suspendSince_{0};
    WasapiLoopback loopback_;
    livebridge::LiveBridgePair bridge_{ 10.0 };   // a loopback és a kizárólagos kimenet is kb. 10 ms-os adagokban jár
    player::BasicWinPlayerOutput<player::WasapiPlayerOutput> output_;

    std::mutex mu_;
    std::condition_variable cv_;
    static constexpr bool kLiveCapImplemented = true;   // az élő korlát a PlayerDsp láncán fut (aether_engine.cpp)
    audioopt::AudioOptions savedOpts_;   // a beállított hangopciók
    audioopt::AudioOptions opts_;        // a híd hatásos hangopciói (liveq::liveUpsampleOptions)
    int32_t qualityTier_ = liveq::kTierNone;
    bool started_ = false;
    bool wake_ = false;
    bool quit_ = false;
    std::thread watchThread_;

    std::atomic<bool> suspendedForPlayer_{false};
    std::atomic<bool> sleeping_{false};          // a Windows alszik (setSleeping): nincs hangfolyam
    std::atomic<bool> idle_{false};              // csend miatt álljon a kimenet (a lehallgatás törli az első hangra)
    std::atomic<int64_t> lastSoundNs_{0};        // utolsó hallható minta (steady_clock, ns)
    bool outputPaused_ = false;                  // a kimenet tényleg áll (csak pipeMu_ alatt)
    std::atomic<bool> active_{false};
    std::atomic<uint32_t> appliedDstRate_{0};
    pw_latency::BridgeAverage delayAvg_;   // csak a sampleRouteDelayMs hívója
    uint64_t delayRates_ = 0;
    std::atomic<double> bridgeMs_{0.0};    // a legutóbbi átlagos késés az állapot-JSON-nak (0: még nincs)

    std::mutex pipeMu_;
    bool loopbackRunning_ = false;
    bool pipeRunning_ = false;
    uint32_t appliedSrcRate_ = 0;
    std::wstring appliedCapId_, appliedOutId_;
    CaptureConfig appliedCfg_;             // a rögzítés módja (loopback, vagy a kábel rögzítő oldala)
    uint32_t appliedCableRate_ = 0;        // a kábel mintavétele, amellyel a rögzítés indult (a felületen választható)
    std::atomic<bool> captureEndpointActive_{false};   // ugyanez az állapot-JSON-nak (más szálról olvasva)
    audioopt::AudioOptions appliedOpts_;

    // Forrásráta-követés (csak a figyelőszál)
    SourceFollowState followState_;
    std::wstring pairForId_, pairId_;      // melyik kábelhez kerestük a rögzítő oldalt, és az
    std::string pairName_;
    std::vector<uint32_t> lastProbeRates_; // a kábel rögzítő oldalának legutóbb próbált kizárólagos rátái (napló)
    bool followLogged_ = false;
    bool pairMissingLogged_ = false;       // „nincs rögzítő oldal” naplósor egyszer (a kikapcsolásig)

    // Alapértelmezett lejátszóeszköz (csak a figyelőszál és a leállítás használja)
    std::wstring stateFile_;
    DefaultDeviceState defState_;
    bool setDefaultFailLogged_ = false;
    // A kábel formátuma (csak a figyelőszál, a leállítás és az indítás előtti setStateFile használja)
    CableSide cableIn_;                    // a kábel lejátszó oldala (ide szólnak a programok)
    CableSide cableOut_;                   // a kábel rögzítő oldala (kizárólagos lejátszónál innen olvas a híd)
    uint64_t optsGen_ = 0, failGen_ = 0;   // mu_ védi
    std::string failKey_;
    std::chrono::steady_clock::time_point failTime_{};
    std::chrono::seconds failRetry_{30};   // a sikertelen nyitás utáni várakozás (foglalt eszköznél rövidebb)
    int sharedRounds_ = 0;                 // hány egymást követő körben nem kizárólagos a futó híd kimenete
    bool busyLogged_ = false;              // a „foglalt” naplósor csak egyszer (a felszabadulásig)
    std::wstring vendorApoLoggedId_;       // melyik kimeneti eszközre írtuk már ki a gyártói APO tájékoztatót

    mutable std::mutex statusMu_;
    std::string lastReason_ = "off";
    std::string captureName_, outputName_;
    std::wstring currentOutId_;
    std::wstring realOutId_;               // a megjegyzett valódi DAC, amíg a Windows kimenete a kábelen áll
    uint32_t lastSrcRate_ = 0, lastTargetRate_ = 0;
};

} // namespace ee_analyzer::win
