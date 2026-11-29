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
 *  - Elsőbbség a beépített lejátszónak: amikor a FilePlayer számot nyit, a híd azonnal bezárja a DAC-kimenetet,
 *    és a lejátszás végén automatikusan visszaindul.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "apo_detect.hpp"
#include "audio_options.hpp"
#include "exclusive_dsp.hpp"
#include "live_upsample_bridge.hpp"
#include "proc_rate.hpp"
#include "player_output_wasapi.hpp"
#include "player_output_win.hpp"
#include "upsample_engine.hpp"
#include "wasapi_loopback.hpp"
#include "win_default_device.hpp"

namespace ee_analyzer::win {

/** Eszközválasztás eredménye (virtuális bemenet + valódi fizikai kimenet). */
struct WinBridgeDevicePlan {
    bool ok = false;
    std::string reason;          // "no_virtual_device", "no_output_device", "loop_prevented"
    std::wstring captureId;
    std::string captureIdUtf8;
    std::string captureName;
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
    void setStateFile(const std::wstring& path) {
        std::lock_guard<std::mutex> lk(mu_);
        if (started_) return;
        stateFile_ = path;
        defState_ = loadDefaultDeviceState(path);
    }

    void start(player::ExclusiveDsp* dsp, std::function<bool()> isPlayerActive) {
        std::lock_guard<std::mutex> lk(mu_);
        if (started_) return;
        dsp_ = dsp;
        isPlayerActive_ = std::move(isPlayerActive);
        output_.setExclusiveDsp(dsp_);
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
        // Kilépés: a rendszer kimenete visszaáll a valódi eszközre (különben a hang a kábelben elveszne)
        if (defState_.engaged) releaseDefault(WasapiLoopback::listRenderEndpoints());
        std::lock_guard<std::mutex> lk(mu_);
        started_ = false;
    }

    void setOptions(const audioopt::AudioOptions& o) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            opts_ = o;
            wake_ = true;
            optsGen_++;
        }
        cv_.notify_all();
    }

    /** Szinkron felfüggesztés, mielőtt a beépített lejátszó (FilePlayer) kinyitná a DAC-ot. */
    void suspendForPlayer() {
        suspendedForPlayer_.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> plk(pipeMu_);
        teardownPipelineLocked();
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

    bool isActive() const { return active_.load(std::memory_order_acquire); }
    /** A híd fut, és a kimenete kizárólagos (WASAPI exclusive vagy ASIO): a DSP-lánc ilyenkor a hídban fut. */
    bool dspInEngine() const { return active_.load(std::memory_order_acquire) && output_.exclusiveActive(); }
    uint32_t actualRate() const { return active_.load(std::memory_order_acquire) ? appliedDstRate_.load(std::memory_order_relaxed) : 0; }
    /** A híd valódi kimeneti WASAPI-eszközének azonosítója (üres, ha a híd nem nyitott WASAPI-t vagy ASIO fut). */
    std::wstring currentOutputId() const {
        std::lock_guard<std::mutex> lk(statusMu_);
        return currentOutId_;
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
        std::string reason, procReason, capName, outName;
        uint32_t src = 0, tgt = 0;
        {
            std::lock_guard<std::mutex> lk(statusMu_);
            reason = lastReason_;
            procReason = procReason_;
            capName = captureName_;
            outName = outputName_;
            src = lastSrcRate_;
            tgt = lastTargetRate_;
        }
        // Átengedés (a DAC nem tud többet, mint a kábel): a hang átalakítás nélkül, a DSP-láncon át megy a DAC-ra
        const char* conv = (act && st.srcRate != st.dstRate)
            ? audioopt::upsampleConverterCode(st.engineType)
            : "none";
        // Feldolgozási ráta: a híd P-re alakít (st.dstRate), a DAC O-n szól (appliedDstRate_); a decimátor késleltetése
        // a teljes késleltetés része
        const uint32_t dac = appliedDstRate_.load(std::memory_order_relaxed);
        const uint32_t ratio = act ? appliedRatio_.load(std::memory_order_relaxed) : 1;
        const double decMs = (act && ratio > 1 && dsp_ && dac > 0)
            ? 1000.0 * static_cast<double>(dsp_->conversionDelayFrames()) / dac : 0.0;
        char buf[768];
        std::snprintf(buf, sizeof(buf),
                      ",\"liveUpsample\":{\"active\":%s,\"ownEngine\":%s,\"engine\":%d,"
                      "\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                      "\"latencyMs\":%.1f,\"driftPpm\":%.1f,\"underruns\":%llu,"
                      "\"reason\":\"%s\",\"converter\":\"%s\","
                      "\"captureDevice\":\"%s\",\"outputDevice\":\"%s\","
                      "\"procRate\":%u,\"procRatio\":%u,\"procReason\":\"%s\",\"decimatorDelayMs\":%.2f}",
                      act ? "true" : "false",
                      act ? "true" : "false",
                      act ? st.engineType : 0,
                      act ? st.srcRate : src,
                      act ? dac : tgt,
                      act ? output_.actualRate() : 0u,
                      act ? st.latencyMs + decMs : 0.0,
                      act ? st.driftPpm : 0.0,
                      static_cast<unsigned long long>(act ? st.underruns : 0),
                      audioopt::jsonStringBody(reason).c_str(),
                      conv,
                      audioopt::jsonStringBody(capName).c_str(),
                      audioopt::jsonStringBody(outName).c_str(),
                      act ? st.dstRate : 0u, ratio,
                      audioopt::jsonStringBody(procReason).c_str(), decMs);
        return buf;
    }

private:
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

    void setCurrentOutId(const std::wstring& id) {
        std::lock_guard<std::mutex> lk(statusMu_);
        currentOutId_ = id;
    }

    /** Csak a DAC-kimenet és a konverter leállítása (a kábel lehallgatása marad, hogy a mintavétele látsszon). */
    void closeOutputLocked() {
        if (!pipeRunning_) return;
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

    void persistDefaultState() {
        if (!saveDefaultDeviceState(stateFile_, defState_))
            std::cerr << "[Felmintavételezés/Win] Az eszközállapot nem menthető.\n";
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
            std::cout << "[Felmintavételezés/Win] A Windows hangkimenete: " << plan.captureName << " (rendszerhang a hídon át).\n";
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

            // Kikapcsolt híd: normál üzem, a rendszer kimenete vissza a valódi eszközre
            if (!o.upsampleSystemAudio || o.upsampleRule == audioopt::UpsampleRule::Off) {
                teardownPipeline();
                busyLogged_ = false;
                if (defState_.engaged) releaseDefault(WasapiLoopback::listRenderEndpoints());
                setStatus("off", "", "", 0, 0);
                continue;
            }

            const auto devices = WasapiLoopback::listRenderEndpoints();
            const WinBridgeDevicePlan plan =
                chooseWinBridgeDevices(devices, o.systemCaptureDevice, o.asio, defState_.restoreId);
            if (!plan.ok) {
                teardownPipeline();
                releaseDefault(devices);
                setStatus(plan.reason, plan.captureName, plan.outputName, 0, 0);
                continue;
            }

            // A beépített lejátszó elsőbbsége: a DAC-ot elengedjük, a rendszer kimenete marad, ahol van
            const bool playerBusy = suspendedForPlayer_.load(std::memory_order_acquire) ||
                                    (isPlayerActive_ && isPlayerActive_());
            if (playerBusy) {
                teardownPipeline();
                setStatus("player_active", "", "", 0, 0);
                continue;
            }

            std::lock_guard<std::mutex> plk(pipeMu_);
            // Ha közben a lejátszó elindult, azonnal engedjük el
            if (suspendedForPlayer_.load(std::memory_order_acquire) || (isPlayerActive_ && isPlayerActive_())) {
                teardownPipelineLocked();
                setStatus("player_active", "", "", 0, 0);
                continue;
            }

            // 1. Virtuális kábel loopback indítása / átváltása
            if (!loopbackRunning_ || appliedCapId_ != plan.captureId) {
                if (pipeRunning_) teardownPipelineLocked();
                loopback_.setTargetDeviceId(plan.captureId);
                loopback_.setFrameCallback([this](const float* lr, size_t frames, uint32_t) {
                    if (active_.load(std::memory_order_relaxed)) bridge_.pushInput(lr, frames);
                });
                loopback_.start();
                loopbackRunning_ = true;
                appliedCapId_ = plan.captureId;
                // Rövid várakozás, hogy a loopback beolvassa a kábel mintavételi frekvenciáját
                for (int i = 0; i < 20 && !loopback_.active(); ++i) Sleep(25);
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

            // Feldolgozási ráta (proc_rate.hpp): a híd a kábel hangját egy lépésben P = dstRate·k-ra alakítja, a lánc
            // P-n fut, és a kimenet DSP-je (PlayerDsp::pull) ÷k-val alakít vissza a DAC rátájára (dstRate)
            std::string procWhy;
            const uint32_t ratio = procrate::procRateFor(dstRate, o.procRateLevel, o.upsampleMaxRate, &procWhy).ratio;
            const uint32_t bridgeRate = dstRate * ratio;

            // Ugyanez a nyitás nemrég nem sikerült: normál üzem, 30 s múlva (vagy új beállításnál) újrapróba
            const std::string key = std::to_string(srcRate) + "|" + std::to_string(dstRate) + "|" + std::to_string(ratio) + "|" +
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
                                    appliedRatio_.load(std::memory_order_relaxed) != ratio ||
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
            // a kimenet DSP-je a következő nyitástól k·n keretet kér a hídtól
            if (!output_.setProcRatio(ratio)) {
                pipeRunning_ = false;
                setStatus("proc_ratio_failed", plan.captureName, plan.outputName, srcRate, dstRate);
                markFailed();
                continue;
            }
            if (!bridge_.configure(srcRate, bridgeRate, o) || !bridge_.start()) {
                pipeRunning_ = false;
                setStatus("bridge_failed", plan.captureName, plan.outputName, srcRate, dstRate);
                markFailed();
                continue;
            }
            // A nyitás előtt rögzítjük a valódi céleszközt, hogy a PlayerDsp::prepare() ezen ellenőrizze a hardveres hangerőt
            setCurrentOutId(o.asio ? std::wstring{} : plan.outputId);
            std::string err;
            if (!output_.open(dstRate, [this](float* dst, size_t n) { bridge_.pullOutput(dst, n); }, &err)) {
                // Más program foglalja kizárólagosan, és a megosztott visszalépés sem sikerült: ugyanaz, mint a foglalt eset
                if (!o.asio && output_.wasapi().lastExclusiveFailure() == "busy") {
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
            appliedRatio_.store(ratio, std::memory_order_relaxed);
            {
                std::lock_guard<std::mutex> lk(statusMu_);
                procReason_ = procWhy;
            }
            appliedOutId_ = plan.outputId;
            appliedOpts_ = o;
            pipeRunning_ = true;
            active_.store(true, std::memory_order_release);
            output_.setActive(true);
            setStatus("", plan.captureName, plan.outputName, srcRate, dstRate);
            std::cout << "[Felmintavételezés/Win] Rendszerhang aktív: " << plan.captureName << " (" << srcRate
                      << " Hz) -> " << plan.outputName << " (" << dstRate << " Hz, "
                      << (bridgeRate == srcRate ? std::string("átengedés") : audioopt::upsampleEngineLabel(o.upsampleEngine))
                      << (ratio > 1 ? ", feldolgozás " + std::to_string(bridgeRate) + " Hz-en (×" + std::to_string(ratio) + ")"
                                    : std::string())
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
    std::function<bool()> isPlayerActive_;
    WasapiLoopback loopback_;
    livebridge::LiveUpsampleBridge bridge_;
    player::BasicWinPlayerOutput<player::WasapiPlayerOutput> output_;

    std::mutex mu_;
    std::condition_variable cv_;
    audioopt::AudioOptions opts_;
    bool started_ = false;
    bool wake_ = false;
    bool quit_ = false;
    std::thread watchThread_;

    std::atomic<bool> suspendedForPlayer_{false};
    std::atomic<bool> active_{false};
    std::atomic<uint32_t> appliedDstRate_{0};
    std::atomic<uint32_t> appliedRatio_{1};   // feldolgozási ráta: a híd P = appliedDstRate_·k-ra alakít

    std::mutex pipeMu_;
    bool loopbackRunning_ = false;
    bool pipeRunning_ = false;
    uint32_t appliedSrcRate_ = 0;
    std::wstring appliedCapId_, appliedOutId_;
    audioopt::AudioOptions appliedOpts_;

    // Alapértelmezett lejátszóeszköz (csak a figyelőszál és a leállítás használja)
    std::wstring stateFile_;
    DefaultDeviceState defState_;
    bool setDefaultFailLogged_ = false;
    uint64_t optsGen_ = 0, failGen_ = 0;   // mu_ védi
    std::string failKey_;
    std::chrono::steady_clock::time_point failTime_{};
    std::chrono::seconds failRetry_{30};   // a sikertelen nyitás utáni várakozás (foglalt eszköznél rövidebb)
    int sharedRounds_ = 0;                 // hány egymást követő körben nem kizárólagos a futó híd kimenete
    bool busyLogged_ = false;              // a „foglalt” naplósor csak egyszer (a felszabadulásig)
    std::wstring vendorApoLoggedId_;       // melyik kimeneti eszközre írtuk már ki a gyártói APO tájékoztatót

    mutable std::mutex statusMu_;
    std::string lastReason_ = "off";
    std::string procReason_ = "off";       // a feldolgozási ráta döntésének oka (procrate::procRateFor)
    std::string captureName_, outputName_;
    std::wstring currentOutId_;
    uint32_t lastSrcRate_ = 0, lastTargetRate_ = 0;
};

} // namespace ee_analyzer::win
