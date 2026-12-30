#pragma once
/**
 * @file aether_chain.hpp
 * @brief A teljes Aqulify DSP lánc (Linux PipeWire csomópont és Windows EQ APO plugin közös magja).
 *
 *   Magic Touch -> Preamp -> Mélyvágás -> Equalizer (LSP) -> Loudness (LSP loudcomp) -> Bass Enhancer (Calf) -> Felharmonikusok -> Kompresszor -> Stereo Tools -> Mono-keverés
 *   -> Crossfeed (bs2b) -> Convolver (zita) -> Autogain (libebur128)
 *   -> csatornák (késleltetés / szint / polaritás) -> kimeneti fokozat: szorzó (több kimenetnél az útszint) és
 *   Limiter (LSP) -> dither
 *   Keresztváltóban a kimeneti fokozat az utak végén fut (multi_output.hpp, setStageOutsideRT).
 *
 * A Magic Touch (magic_touch.hpp) a felvételt javítja, ezért a lánc elején van; az elemzése a háttérszálon fut.
 * A modulok az EasyEffects-szel azonos könyvtárakat és beállítás-leképezést használnak (ee_dsp.hpp).
 * A konvolver kernelét (újramintavételezés, szélesség, autogain) és a zita példányt (FFTW tervek, szálak)
 * egy háttérszál készíti. Az elkészült példányt a valós idejű szál zármentesen veszi át, egy blokknyi
 * keresztúsztatással; a régit a háttérszál szabadítja fel.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "param_block.hpp"
#include "audio_options.hpp"
#include "live_quality.hpp"
#include "ir_data.hpp"
#include "ee_dsp.hpp"
#include "compressor.hpp"
#include "harmonics.hpp"
#include "magic_touch.hpp"
#include "mono_bass.hpp"
#include "phase_smooth.hpp"
#include "param_glide.hpp"
#include "autogain.hpp"
#include "change_view.hpp"
#include "ab_compare.hpp"
#include "out_stage.hpp"
#include "rt_load_stats.hpp"
#include "thread_cpu_clock.hpp"
#include "watchdog.hpp"
#include "work_signal.hpp"

namespace ee_analyzer {

class AetherChain {
public:
    /** Egy hívásban feldolgozott legnagyobb blokk (a PipeWire legnagyobb kvantuma is ennyi). */
    static constexpr size_t kChunk = 8192;

    AetherChain() {
        ee::initDsp();
        monoBass_.setHelperCpuCounters(&helperCpuCounters_[load::kHelperSubFir], &helperCpuCounters_[load::kHelperMixFir]);
        for (auto* v : { &aL_, &aR_, &bL_, &bR_, &dryL_, &dryR_ }) v->assign(kChunk, 0.0f);
        limiter_.setOn(false, true);
        current_ = transparentParams();
        saved_ = current_;
        setSampleRateInternal(48000);
    }

    ~AetherChain() {
        stopWorker();
        if (Update* u = irStage_.pending.exchange(nullptr)) { delete u->inst; delete u; }
        deleteRetired(irStage_.retired.exchange(nullptr));
        if (Update* u = irStage_.warming) { delete u->inst; delete u; }
        irStage_.warming = nullptr;
        delete irStage_.active;
        irStage_.active = nullptr;
    }

    AetherChain(const AetherChain&) = delete;
    AetherChain& operator=(const AetherChain&) = delete;

    // ------------------------------------------------------------ vezérlés (nem valós idejű)

    /**
     * Mintavételi frekvencia (hívás csak leállított feldolgozás mellett; foglal és zárol): prepareSampleRate +
     * setSampleRateRT. Futó háttérszál mellett az EQ új rátához tartozó FIR / FFT / SPM kernele is itt, a hívó szálán
     * készül el (ee::Equalizer::serviceWorker), így az első process() már készen találja.
     */
    void setSampleRate(double sr) {
        if (sr <= 0) return;
        prepareSampleRate(sr);
        setSampleRateInternal(static_cast<uint32_t>(std::lround(sr)));
        if (workerRunning_.load()) eq_.serviceWorker();
        signalWorkRT();
    }

    /**
     * Nem valós idejű előkészítés az `sr` mintavételre: az EQ ehhez a rátához tartozó FIR-rangú példányának lefoglalása
     * (ee::Equalizer::prepare). A feldolgozás közben, másik szálról is hívható. false: a foglalás nem sikerült.
     */
    bool prepareSampleRate(double sr) {
        if (sr <= 0) return false;
        const uint32_t r = static_cast<uint32_t>(std::lround(sr));
        if (r > audioopt::kMaxDspRate) return true;   // fölötte a lánc átenged, az EQ nem kap új rátát
        return eq_.prepare(r);
    }

    /**
     * Mintavétel-váltás a feldolgozó szálon (a PipeWire visszahívásából). Az EQ nem foglal: ha a prepareSampleRate(sr)
     * előtte elkészítette az új rangú példányt, átveszi, különben a régi ranggal fut tovább.
     */
    void setSampleRateRT(double sr) {
        if (sr <= 0) return;
        setSampleRateInternal(static_cast<uint32_t>(std::lround(sr)));
        signalWorkRT();
    }

    /** Az EQ futó FIR/FFT/SPM rangja (teszteknek; a feldolgozó szálról vagy leállított láncnál olvasd). */
    size_t eqFirRank() const { return eq_.firRank(); }
    /** Az EQ futó kernele a legutóbb alkalmazott beállításé-e (teszteknek; a feldolgozó szálról vagy leállított láncnál). */
    bool eqKernelCurrent() const { return eq_.kernelCurrent(); }
    /** A feldolgozó szálon, illetve a háttérszálon épült EQ-kernelek száma (ee::Equalizer; bármely szálról). */
    uint64_t eqRtKernelBuilds() const { return eq_.rtKernelBuilds(); }
    uint64_t eqWorkerKernelBuilds() const { return eq_.workerKernelBuilds(); }
    /** Az EQ biztonsági őre ennyiszer nullázott (ee::Equalizer::guardTrips; bármely szálról). */
    uint64_t eqGuardTrips() const { return eq_.guardTrips(); }
    /** Ugyanez a Loudness őrére (ee::Loudness::guardTrips). */
    uint64_t loudnessGuardTrips() const { return loudness_.guardTrips(); }
    /** A lánc bemenetén eddig ennyi NaN / végtelen minta helyére került 0 (bármely szálról). */
    uint64_t inputNonFiniteSamples() const { return inputNonFinite_.load(std::memory_order_relaxed); }
    /**
     * A NaN és a végtelen minták helyére 0 (valós idejű: foglalás, zár nélkül). Bitvizsgálat (a kitevő csupa 1), így
     * fordítói kapcsolótól (fast-math) függetlenül működik; a véges minták bitjei nem változnak. A cseréltek száma.
     */
    static uint32_t zeroNonFinite(float* x, size_t n) {
        uint32_t bad = 0;
        for (size_t i = 0; i < n; ++i) {
            uint32_t u;
            std::memcpy(&u, &x[i], sizeof u);
            if ((u & 0x7f800000u) == 0x7f800000u) {
                x[i] = 0.0f;
                ++bad;
            }
        }
        return bad;
    }

    /**
     * A lejátszó saját láncának EQ-alaprangja (ParamData::playerEqRank; 0 = automatikus, különben 12..16 48 kHz-en, a
     * rátával nő, legfeljebb ee::Equalizer::kMaxRank). Csak a ChainPlayerDsp hívja: az élő láncok (rendszerhang, zónák)
     * automatikus rangon maradnak, mert ott a késési korlát él. Nem valós idejű (a futó feldolgozás mellett, másik
     * szálról is): az új rangú példányt itt foglalja le; a feldolgozó szál egy le-fel úsztatott váltással veszi át.
     */
    void setPlayerEqRank(int32_t base) {
        playerRank_.store(true, std::memory_order_relaxed);
        eq_.setRankBase(base);
        prepareSampleRate(static_cast<double>(sampleRate_.load()));
    }

    /**
     * A lánc belső állapotának ürítése a következő process() előtt (bármely szálról): a késleltető vonalak, a szűrők és
     * a konvolver utózengése. A lejátszó tekeréskor, szünetkor és kézi számváltáskor hívja (a régi hang ne szóljon). A
     * konvolver példányát a háttérszál újraépíti; addig a konvolver ága nem szól tovább a régi jelből.
     */
    void requestFlush() { flushReq_.store(true, std::memory_order_release); }

    double sampleRate() const { return sampleRate_.load(); }

    /** 384 kHz fölötti mintavételen a lánc nem dolgozik (bitpontos átvitel); bármely szálról olvasható. */
    bool dspBypassedForRate() const { return dspBypassFlag_.load(std::memory_order_relaxed); }

    /** Új impulzusválasz a konvolvernek (bármely szálról, nem valós idejű). */
    void submitIr(IrData ir) {
        const double delay = ir.mainDelaySeconds();
        std::lock_guard<std::mutex> lk(irMutex_);
        ir_ = std::move(ir);
        irDelaySec_.store(delay, std::memory_order_relaxed);
        irEmpty_.store(ir_.empty(), std::memory_order_relaxed);
        irVersion_.fetch_add(1);
        if (!dropSignals_) work_.post();
    }

    IrData irCopy() const {
        std::lock_guard<std::mutex> lk(irMutex_);
        return ir_;
    }

    /**
     * Háttérszál indítása. A tick (opcionális) kb. 15 ms-onként lefut (pl. közös memória figyelése, amelyről nem jön jelzés).
     * Tick nélkül a szál a jelzésig alszik (work_): álló láncnál csak kWorkerIdleMs-onként néz körül. Innentől az EQ
     * FIR / FFT / SPM kernelét is a háttérszál építi (ee::Equalizer::setAsync), a feldolgozó szál csak átveszi.
     */
    void startWorker(std::function<void()> tick = {}) {
        if (workerRunning_.exchange(true)) return;
        tick_ = std::move(tick);
        eq_.setAsync(true);
        worker_ = std::thread(&AetherChain::workerLoop, this);
    }

    /** A háttérszál leállítása. Utána az EQ kernele újra a feldolgozó szálon épül (ami függőben maradt, az is). */
    void stopWorker() {
        if (!workerRunning_.exchange(false)) return;
        work_.post();
        if (worker_.joinable()) worker_.join();
        eq_.setAsync(false);
    }

    /**
     * Teszteknek (és a valós időnél gyorsabb feldolgozásnak): megvárja, amíg a háttérszál minden változást feldolgozott,
     * az EQ kért kernelét is. A kész példányokat a következő process() veszi át.
     */
    bool waitIdle(int timeoutMs = 5000) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < until) {
            if (workerIdle_.load() && workerParams_.currentSeq() == workerSeenSeq_.load() &&
                irVersion_.load() == workerSeenIr_.load() && quantum_.load() == workerSeenQuantum_.load() &&
                eq_.workerIdle()) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }

    // ------------------------------------------------------------ valós idejű szál

    /**
     * Új paraméterek alkalmazása (valós idejű szálból, foglalás nélkül).
     *
     * Modul be/ki kapcsolásakor és késleltetést változtató beállításnál (EQ mód, decramp, limiter
     * túlmintavételezés) a váltás kattanásmentes: rövid leúsztatás, váltás, majd a kimenet az új
     * késleltetés kitelte után úsztatva tér vissza. A csúszkák, a Limiter, a Magic Touch, a Felharmonikusok és a
     * Kompresszor be- és kikapcsolása, az előretekintés és a csatornák késleltetése a modulokban simul, a hang
     * közben végig szól (param_glide.hpp).
     *
     * Láncos profil betöltésekor (a kProfileLoadMask számlálója változott) a váltás mindig úsztatott, puszta szintváltozásnál
     * is, és utána a kimenet kSoftStartSec alatt fut fel: az új lánc akár 12 dB-lel hangosabb lehet (például kikapcsol az
     * Autogain). Az első beállítás (új lánc, új plugin-példány) nem betöltés, és az sem, ha csak a számláló más (a
     * fájlból induló plugin megkapja a motor számlálóját). Két átlátszó beállítás között a jel végig érintetlen.
     */
    void applyParamsRT(const ParamData& in) {
        struct AtTheEnd {
            AetherChain& c;
            ~AtTheEnd() { c.signalWorkRT(); }
        } signal{ *this };
        ParamData d = in;
        sanitizeParams(d);
        // Más-e a beállítás a betöltés-számlálón kívül. Bekapcsolt konvolvernél igen: ott a szűrő változhat, és az nem itt jön.
        saved_.flags = (saved_.flags & ~kProfileLoadMask) | (d.flags & kProfileLoadMask);
        const bool changed = d.has(kFlagConvolver) || std::memcmp(&saved_, &d, sizeof(ParamData)) != 0;
        saved_ = d;
        // S10 zár (zóna mód): a közös fázissimítás ilyenkor a fő láncban sem fut (setPhaseSmoothBlockedRT)
        if (phaseSmoothBlocked_.load(std::memory_order_relaxed)) d.set(kFlagPhaseSmooth, false);
        // Élő út (setLiveCap): a modulok (és a háttérszál FIR-építése) a korlát alá léptetett hatásos másolatot kapják;
        // a hívó ParamData-ja (a mentett beállítás) nem változik. Csak mezőírás és számolás, foglalás nélkül.
        const uint32_t ov = liveCap_.load(std::memory_order_relaxed)
                                ? liveq::applyLive(d, sampleRate_.load(std::memory_order_relaxed),
                                                   lowPower_.load(std::memory_order_relaxed), firLatency())
                                : 0u;
        workerParams_.write(d);
        const uint32_t load = d.flags & kProfileLoadMask;
        const bool soft = loadSeenValid_ && load != 0 && load != loadSeen_ && changed && !dspBypass_ &&
                          (modifiesSignal(current_) || modifiesSignal(d));
        loadSeen_ = load;
        loadSeenValid_ = true;
        softPending_ = softPending_ || soft;
        if (fade_ == Fade::Out) { pending_ = d; pendingOv_ = ov; return; }   // a leúsztatás végén ez lép életbe
        if (soft || needsDeclick(current_, d, !stageOutside_.load(std::memory_order_relaxed)) || harm_.needsFade(d)) {
            pending_ = d;
            pendingOv_ = ov;
            // Felúsztatás közben a pillanatnyi szintről indul a leúsztatás (néma várakozásnál azonnal vált)
            if (fade_ == Fade::None) fadePos_ = fadeLen_;
            fade_ = Fade::Out;
            return;
        }
        // A 0 %-ról induló Felharmonikusok, Kompresszor és Magic Touch úsztatás nélkül, a modulban áll be; az A/B ága üresen indul
        if (magicActive(d) && !magicRunning()) {
            magic_.reset();
            magicWarm_ = glideSamples(sampleRate_.load(std::memory_order_relaxed), kMagicWarmMs);
        }
        if (d.has(kFlagOutStage) && !current_.has(kFlagOutStage)) outStage_.reset();   // a késleltető vonalban régi hang lehet
        if (harm::active(d) && !harm_.running()) abHarm_.reset();
        if (comp::active(d) && !comp_.running()) abComp_.reset();
        current_ = d;
        activeOv_.store(ov, std::memory_order_relaxed);
        applyParamsInternal(d);
    }

    /**
     * S10 zár (terv 4.3, US11800309 (iii)): kimenetenként eltérő all-pass nem lehet. Független zóna módban a fő lánc
     * csak az 1. kimeneten szól, ezért ott a közös fázissimítás a fő láncban sem fut (a zónák láncából a
     * multiout::sanitize törli). A MultiOutputEngine::applyConfigRT hívja a hangszálon; változáskor a mentett
     * beállítás újra életbe lép (a be/ki váltás a szokásos úsztatással). Blokkolva a blokk nem módosít, így a lánc
     * átlátszó marad, és a dither sem indul el miatta.
     */
    void setPhaseSmoothBlockedRT(bool blocked) {
        if (phaseSmoothBlocked_.exchange(blocked, std::memory_order_relaxed) == blocked) return;
        applyParamsRT(saved_);
    }

    // ------------------------------------------------------------ kimeneti fokozat (több kimenet, M7)
    // Szorzó -> limiter, kikapcsolt limiternél kemény vágás ±1,0-nál. Független zónában a lánc végén fut. Keresztváltóban
    // a közös lánc kihagyja, és minden út végén egy zónalánc (ott különben álló) fokozata fut, a közös lánc
    // limiter-beállításával. Mind a hangszálról hívandó, foglalás nélkül. Alapállapotban (szorzó 1) a lánc útja a régi.

    /** A limiter előtti szorzó (útszint, előjellel); 15 ms alatt úszik, a két csatornán azonosan. snap: azonnal. */
    void setPostGainRT(float g, bool snap) {
        if (snap) {
            postCur_ = postTo_ = g;
            postLeft_ = 0;
        } else if (g != postTo_) {
            postTo_ = g;
            postLeft_ = static_cast<uint32_t>(std::max(1L, std::lround(0.015 * sampleRate())));
            postStep_ = (g - postCur_) / static_cast<float>(postLeft_);
        }
    }

    /**
     * Keresztváltó: a lánc a kimeneti fokozatát kihagyja (outside = true), a limiter beállításait a stageParams adja
     * tovább. Visszaváltáskor a saját limiter üresen indul; fadeIn: a kimenet a késleltetése kiteltéig néma, majd
     * 5 ms alatt úszik fel.
     */
    void setStageOutsideRT(bool outside, bool fadeIn) {
        if (stageOutside_.exchange(outside, std::memory_order_relaxed) == outside) return;
        if (outside) publishStage(effectiveParams(current_));
        else restoreStageRT(fadeIn);
    }
    /** A kölcsönadott limiter visszaállítása a lánc saját beállítására, üres állapottal. */
    void restoreStageRT(bool fadeIn) {
        // A függő váltás most lép életbe: a kimenet itt néma, a régi beállítás már nem szólalhat meg
        if (fadeIn && fade_ == Fade::Out) switchToPending();
        limiter_.update(effectiveParams(current_));
        limiter_.setOn(current_.has(kFlagLimiter), true);
        limiter_.clearState();
        publishLatencyRT();
        if (!fadeIn) return;
        if (fade_ == Fade::None) eqWasReset_ = loudnessWasReset_ = harmWasReset_ = false;
        limWasReset_ = current_.has(kFlagLimiter);
        fade_ = Fade::In;
        fadePos_ = 0;
        sinceSwitch_ = 0;
    }
    /** A limiter hatásos beállítása az utaknak; a stageEpoch nő, ha ez változott, a stageFlushes a lánc ürítésekor. */
    const ParamData& stageParams() const { return stageParams_; }
    uint32_t stageEpoch() const { return stageEpoch_; }
    uint32_t stageFlushes() const { return stageFlushes_; }
    /**
     * Keresztváltó: változik-e a túlmintavételezés vagy a be/ki állapot (ilyenkor az utak együtt, le-fel úsztatva váltanak).
     * Minden mást, az előretekintést is, a limiterek maguk úsztatnak át, minden úton ugyanattól a mintától, ugyanannyi ideig.
     */
    static bool stageNeedsDeclick(const ParamData& a, const ParamData& b) {
        return a.has(kFlagLimiter) != b.has(kFlagLimiter) || (b.has(kFlagLimiter) && a.limOversampling != b.limOversampling);
    }
    /** Egy út limiterének beállítása a közös lánc értékeire; clear: üres állapotból indul. */
    void setStageLimiterRT(const ParamData& p, bool clear) {
        limiter_.update(p);
        limiter_.setOn(true, true);   // hogy szól-e, azt a processStageRT hívója mondja meg
        if (clear) limiter_.clearState();
    }
    /** Az út jele a kimeneti fokozaton, helyben. */
    void processStageRT(float* L, float* R, size_t n, bool limiterOn) {
        ee::DspScope scope;
        runOutputStage(L, R, n, limiterOn);
    }
    /** Az út limiterének késleltetése (mintában) és erősítéscsökkentése (pozitív dB). */
    size_t stageLatency() const { return dspBypass_ ? 0 : limiter_.latency(); }
    float stageGainReductionDb() const { return limiter_.gainReductionDb(); }
    /** Keresztváltóban az utak legnagyobb erősítéscsökkentése: a gainReductionDb ezt adja a mérőnek. */
    void setStageGainReduction(float db) { stageGr_.store(db, std::memory_order_relaxed); }

    /** Le van-e tiltva a fázissimítás zóna mód miatt (bármely szálról; az M2 állapotjelzéséhez). */
    bool phaseSmoothBlocked() const noexcept { return phaseSmoothBlocked_.load(std::memory_order_relaxed); }

    /**
     * Módosít-e ezen a láncon a mentett beállítás (bármely szálról): mint a modifiesSignal, de a zóna mód miatti
     * fázissimítás-tiltást (setPhaseSmoothBlockedRT) is figyelembe veszi. A motor állapotjelzései (path.transparent,
     * dspTransparent, dspModulesActive) ebből számolnak, így zóna módban nem áll tévesen „DSP aktív”.
     */
    bool modifiesSignalHere(const ParamData& wanted) const {
        if (!phaseSmoothBlocked()) return modifiesSignal(wanted);
        ParamData d = wanted;
        d.set(kFlagPhaseSmooth, false);
        return modifiesSignal(d);
    }

    /**
     * Érintetlenül megy-e most át a jel (a feldolgozó szálon, a process() után): a futó beállítás nem módosít, nincs
     * folyamatban váltás vagy felúsztatás, és a szintek 1,0-n állnak. Ilyenkor a kimenet a bemenettel azonos, kivéve a
     * kikapcsolt limiter ±1,0-s vágását.
     */
    bool passThroughRT() const {
        return fade_ == Fade::None && !softStartRT() && preamp_.still() && preamp_.value() == 1.0f && outGainCur_ == 1.0f && postCur_ == 1.0f &&
               !modifiesSignal(current_) && !tailRT();
    }

    /** Tart-e még a láncos profil betöltése utáni felfutás (a feldolgozó szálon). */
    bool softStartRT() const { return softPos_ < softLen_; }

    /** A ténylegesen futó (hatásos) beállítás: élő úton a korlát alá léptetett módokkal. */
    const ParamData& params() const { return current_; }

    // ------------------------------------------------------------ élő út: késési korlát (ParamData::liveCapMs)

    /**
     * Élő úti lánc-e (rendszerhang, zónák): ilyenkor a ParamData::liveCapMs korlátja hat (live_quality.hpp, applyLive).
     * Alapból ki: a lejátszó saját lánca (ChainPlayerDsp) a teljes beállítással fut. lowPower: Raspberry Pi (a Legjobb
     * fokozat élő Loudness-e ott a 2-es mód). Bármely szálról hívható, futás közben is: változáskor a következő
     * process() a mentett beállítást az új korláttal újra alkalmazza.
     */
    void setLiveCap(bool on, bool lowPower = false) {
        const bool was = liveCap_.exchange(on, std::memory_order_relaxed);
        const bool wasLow = lowPower_.exchange(lowPower, std::memory_order_relaxed);
        if (was != on || wasLow != lowPower) liveCapGen_.fetch_add(1, std::memory_order_release);
    }
    bool liveCapEnabled() const { return liveCap_.load(std::memory_order_relaxed); }

    /** A Mono FIR-ágának késleltetése a mostani rátán (bármely szálról); a mélyvágásé képlet (mono::subsonicFirLatency). */
    liveq::FirLatency firLatency() const {
        liveq::FirLatency f;
        f.mix = firLatMix_.load(std::memory_order_relaxed);
        return f;
    }

    /** A wanted (mentett) beállítás hatásos másolata ezen a láncon (élő úton a korlát alá léptetve; bármely szálról). */
    ParamData effectiveFor(const ParamData& wanted, uint32_t* overrides = nullptr) const {
        ParamData w = wanted;
        sanitizeParams(w);
        if (phaseSmoothBlocked_.load(std::memory_order_relaxed)) w.set(kFlagPhaseSmooth, false);
        const uint32_t ov = liveCap_.load(std::memory_order_relaxed)
                                ? liveq::applyLive(w, sampleRate_.load(std::memory_order_relaxed),
                                                   lowPower_.load(std::memory_order_relaxed), firLatency())
                                : 0u;
        liveq::applyEffectiveDither(w, wanted, deviceDitherBits_.load(std::memory_order_relaxed));
        if (overrides) *overrides = ov;
        return w;
    }

    /** A ténylegesen futó beállításban lefelé léptetett modulok (liveq::Override bitjei; a le-fel úsztatott váltás
     *  végén frissül; bármely szálról). */
    uint32_t activeLiveOverrides() const { return activeOv_.load(std::memory_order_relaxed); }

    /**
     * A kimeneti eszköz bitmélysége a ditherhez (0 = ismeretlen / lebegőpontos, 16 = 16 bit, 24 = 24 bit).
     * Bármely szálról hívható: változáskor a következő process() újraszámolja a tényleges dither- és limiter-beállítást.
     */
    void setDeviceDitherBits(int bits) noexcept {
        const int norm = (bits == 16 || bits == 24) ? bits : 0;
        if (deviceDitherBits_.exchange(norm, std::memory_order_relaxed) != norm)
            deviceBitsGen_.fetch_add(1, std::memory_order_release);
    }
    int deviceDitherBits() const noexcept { return deviceDitherBits_.load(std::memory_order_relaxed); }

    /**
     * Jelzi a láncnak, hogy a bemeneti jel a lánc előtt már módosult (felmintavételezés, ReplayGain, csatorna-keverés,
     * DSD->PCM). Valós idejű szálról is hívható (csak atomi írás).
     */
    void setInputModified(bool modified) noexcept { inputModified_.store(modified, std::memory_order_relaxed); }
    bool inputModified() const noexcept { return inputModified_.load(std::memory_order_relaxed); }

    /**
     * Kimeneti hangerő (lineáris, 0..1) a limiter után, a dither előtt: a Windows-lejátszó kizárólagos módjában
     * (hardveres hangerő nélküli eszközön) a csúszka itt szabályoz. Bármely szálról; 5 ms alatt úszik. 1: érintetlen.
     */
    void setOutputGain(float g) { outGainTarget_.store(std::clamp(g, 0.0f, 1.0f), std::memory_order_relaxed); }
    float outputGain() const { return outGainTarget_.load(std::memory_order_relaxed); }
    /**
     * Új hangfolyam: a hangerő rögtön a beállított értéken indul, nem az előzőről (első nyitáskor 100 %-ról) úszik be. Csak
     * álló feldolgozásnál (prepare).
     */
    void snapOutputGain() { outGainTo_ = outGainCur_ = outGainTarget_.load(std::memory_order_relaxed); }

    /** Helyben végzett sztereó feldolgozás. */
    void process(float* L, float* R, size_t n) {
        ee::DspScope scope;
        trackCallSize(n);
        eq_.pollKernel();   // a háttérszálon elkészült EQ-kernel átvétele (mutatócsere, foglalás és zár nélkül)
        if (flushReq_.load(std::memory_order_relaxed) && flushReq_.exchange(false, std::memory_order_acq_rel)) flushRT();
        if (playerRank_.load(std::memory_order_relaxed)) checkEqRankRT();
        // Futás közben átkapcsolt élő korlát (setLiveCap, pl. a hangforrás szerinti döntés): a mentett beállítást az új
        // korláttal újra alkalmazzuk (a szokásos le-fel úsztatott váltással). Csak mezőírás, foglalás nélkül.
        if (const uint32_t g = liveCapGen_.load(std::memory_order_acquire); g != appliedCapGen_) {
            appliedCapGen_ = g;
            applyParamsRT(saved_);
        }
        if (const uint32_t dg = deviceBitsGen_.load(std::memory_order_acquire); dg != appliedDeviceBitsGen_) {
            appliedDeviceBitsGen_ = dg;
            applyParamsInternal(current_);
        }
        size_t off = 0;
        while (off < n) {
            const size_t m = std::min(kChunk, n - off);
            processChunk(L + off, R + off, m);
            off += m;
        }
        irSeen_ = irVersion_.load(std::memory_order_acquire);   // a hívó a következő beállítást már ezután olvassa
        irSeenValid_ = true;
        publishLatencyRT();
        if (magicRunning()) magicDue_ += n;
        signalWorkRT();
    }

    /** Limiter erősítéscsökkentés dB-ben (negatív szám, 0 = nincs csillapítás). */
    double gainReductionDb() const {
        if (!current_.has(kFlagLimiter)) return 0.0;
        return stageOutside_.load(std::memory_order_relaxed) ? -stageGr_.load(std::memory_order_relaxed) : -limiter_.gainReductionDb();
    }
    /** A Bass Enhancer által keltett felharmonikusok szintje dB-ben (a Calf "meter_drive"; kikapcsolva -100). */
    double bassHarmonicsDb() const { return current_.has(kFlagBass) ? bass_.harmonicsDb() : -100.0; }
    /** A Felharmonikusok végfok-modelljének élő értékei; in = -1: most nem az fut. */
    HarmonicsLive harmonicsInput() const { return harm::active(current_) && current_.harmMode != 0 ? harm_.live() : HarmonicsLive{}; }
    /** A Kompresszor élő értékei (bármely szálról); bands = 0: nem fut. */
    CompressorLive compressorLive() const { return compOn_.load(std::memory_order_relaxed) ? comp::live(comp_.meter()) : CompressorLive{}; }
    /** Új szám kezdődik (bármely szálról): a Kompresszor a felvétel átlagát elölről méri. Hangváltozást, kattanást nem okoz. */
    void newTrack() noexcept { newTrack_.store(true, std::memory_order_release); }
    float stereoToolsPhaseCorrelation() const { return current_.has(kFlagStereoTools) ? stereoTools_.phaseCorrelation() : 0.0f; }
    size_t stereoToolsLatencySamples() const { return latStereoTools_.load(std::memory_order_relaxed); }
    size_t limiterLatencySamples() const { return latLim_.load(std::memory_order_relaxed); }
    /** Az Autogain pillanatnyi erősítése dB-ben (0 = nincs változtatás). A valós idejű szál írja, ezért csak leállított láncnál olvasd. */
    double autogainDb() const { return autogain_.gainDb(); }
    size_t eqLatencySamples() const { return latEq_.load(std::memory_order_relaxed); }
    size_t loudnessLatencySamples() const { return latLoud_.load(std::memory_order_relaxed); }
    /** A mélyvágás és a mono-keverés késleltetése (FIR módban; IIR-ben 0). Bármely szálról. */
    size_t subsonicLatencySamples() const { return latSub_.load(std::memory_order_relaxed); }
    /** A Felharmonikusok késleltetése mintában (kikapcsolva és 0 %-os hatásnál 0). Bármely szálról. */
    size_t harmonicsLatencySamples() const { return latHarm_.load(std::memory_order_relaxed); }
    size_t monoLatencySamples() const { return latMono_.load(std::memory_order_relaxed); }
    /**
     * A lánc teljes saját késleltetése mintában (bármely szálról): EQ, Loudness, mélyvágás, mono-keverés, konvolver
     * (a futó példányé; még ismeretlen, 0 `quantum` mellett nem számít) és limiter. 384 kHz fölött (átengedés) 0. Az
     * állapotsor és a lejátszó késleltetés-jelentése ezt használja.
     */
    size_t dspLatencySamples(uint32_t quantum) const {
        if (dspBypassedForRate()) return 0;
        return eqLatencySamples() + loudnessLatencySamples() + subsonicLatencySamples() + monoLatencySamples() +
               harmonicsLatencySamples() + limiterLatencySamples() +
               (latConvOn_.load(std::memory_order_relaxed) && quantum ? convolverLatencySamples() : 0);
    }
    /** A futó konvolver-példány késleltetése mintában (nincs példány: 0). Bármely szálról. */
    size_t convolverLatencySamples() const { return convLatency_.load(std::memory_order_relaxed); }

    /**
     * A betöltött impulzusválasz saját késése a d beállítással (s; bármely szálról): lineáris fázisú vagy bevezető
     * csenddel mentett IR-nél a hang a fő csúcs idejével később szól. Ez a szűrő tulajdonsága, a dspLatencySamples-ben
     * nincs benne. Ha a közvetlen (dry) ág legalább olyan hangos, mint a konvolvált, az számít: 0.
     */
    double irDelaySeconds(const ParamData& d) const {
        return d.has(kFlagConvolver) && d.convWetDb > d.convDryDb ? irDelaySec_.load(std::memory_order_relaxed) : 0.0;
    }

    /**
     * A „Mit változtat?” kép mérőpárja (change_view.hpp): a lánc bemenete, és a kimeneti fokozat utáni jel (a váltások
     * úsztatása, a kimeneti hangerő és a dither előtt). Kikapcsolva a hangszálon egyetlen mutató olvasása; a hanghoz bekapcsolva
     * sem nyúl.
     */
    change::ChangeHost& changeView() noexcept { return change_; }
    /**
     * A bemenet és a mérőpár kimeneti pontja közti teljes késés mintában (a hangszálon). A dspLatencySamples-től eltér: benne van
     * a Magic Touch helyreállításának, a betöltött szűrőnek és a két csatorna közös késleltetésének ideje is, a kívül futó
     * limiteré (keresztváltó) viszont nincs.
     */
    size_t alignLatencyRT() const {
        const bool limiterHere = !stageOutside_.load(std::memory_order_relaxed);
        size_t n = eqLatencyRT() + loudnessLatencyRT() + subsonicLatencyRT() + monoLatencyRT() + harmonicsLatencyRT();
        if (limiterHere) n += limiterLatencyRT();
        if (current_.has(kFlagConvolver) && irStage_.active)
            n += convolverLatencySamples() + static_cast<size_t>(std::lround(std::max(0.0, irDelaySeconds(current_)) * sampleRate()));
        if (magicRunning()) n += magic_.restoreLatency();
        if (current_.has(kFlagOutStage))
            n += static_cast<size_t>(std::lround(std::max(0.0f, std::min(current_.chDelayMs[0], current_.chDelayMs[1])) * 1e-3 * sampleRate()));
        return n;
    }

    /**
     * Mennyivel később szól a jel a láncon át (ms; bármely szálról): a lánc saját késleltetése, az impulzusválasz késése és
     * a két csatorna beállított késleltetésének közös része. A kép és a hang szinkronjához (av_delay_export.hpp).
     */
    double audibleDelayMs(uint32_t quantum) const {
        const double sr = sampleRate();
        if (dspBypassedForRate() || sr <= 0) return 0.0;
        const double irSec = latConvWet_.load(std::memory_order_relaxed) ? irDelaySec_.load(std::memory_order_relaxed) : 0.0;
        return 1000.0 * (static_cast<double>(dspLatencySamples(quantum)) / sr + irSec) +
               latChDelayMs_.load(std::memory_order_relaxed);
    }

    /** A process() hívások méretének változásai (diagnosztika): hányszor változott, és legutóbb miről mire. */
    struct CallSizeInfo {
        uint64_t changes = 0;
        uint32_t from = 0, to = 0;
    };
    /** Bármely szálról. A mintavétel váltása utáni első hívás nem számít változásnak. */
    CallSizeInfo callSizeInfo() const noexcept {
        const uint64_t last = callSizeLast_.load(std::memory_order_relaxed);
        return { callSizeChanges_.load(), static_cast<uint32_t>(last >> 32), static_cast<uint32_t>(last) };
    }
    /** A Mono és a Mélyvágás FIR-állapota (a ténylegesen futó mód, a teszteknek a bemelegedés). */
    const mono::MonoBass& monoBass() const { return monoBass_; }
    /**
     * A state.monoBass futásidejű mezői (bármely szálról). wanted: a kért (mentett) beállítás. known = false, amíg a lánc
     * a mono és a mélyvágás módját még nem vette át (csak hang feldolgozásakor veszi át). 384 kHz fölött (átengedés)
     * nincs késleltetés.
     */
    MonoRuntime monoRuntime(const ParamData& wanted) const {
        MonoRuntime r;
        if (dspBypassedForRate()) { r.known = true; return r; }
        const ParamData w = effectiveFor(wanted);
        if (monoSubHz_.load(std::memory_order_relaxed) != w.subsonicHz ||
            monoSubMode_.load(std::memory_order_relaxed) != w.subsonicMode ||
            monoMixMode_.load(std::memory_order_relaxed) != w.monoMode ||
            monoOn_.load(std::memory_order_relaxed) != w.has(kFlagMono))
            return r;
        r.known = true;
        r.modeActive = monoMixActive_.load(std::memory_order_relaxed);
        r.subModeActive = monoSubActive_.load(std::memory_order_relaxed);
        const double sr = sampleRate();
        if (sr > 0) {
            r.latencyMs = 1000.0 * static_cast<double>(monoLatencySamples()) / sr;
            r.subLatencyMs = 1000.0 * static_cast<double>(subsonicLatencySamples()) / sr;
        }
        return r;
    }
    bool isLoudnessClipping() const { return current_.has(kFlagLoudness) && loudness_.isClipping(); }
    bool convolverActive() const { return irStage_.active != nullptr; }
    /**
     * Bármely szálról: a most betöltött szűrő nem szól, mert nem készült belőle konvolver (érvénytelen, vagy nem indult el).
     * Ha csak egy későbbi újraépítése nem sikerült (más blokkméret vagy beállítás), és a már futó példánya szól tovább, az nem hiba.
     */
    bool convolverBuildFailed() const {
        const uint64_t key = irVersion_.load() + 1;
        return !irEmpty_.load(std::memory_order_relaxed) && convGaveUp_.load(std::memory_order_relaxed) == key &&
               (convActiveIr_.load(std::memory_order_relaxed) != key || convFailed_.load(std::memory_order_relaxed));
    }
    /** T4: FIR- és konvolver-segédszál leállások halmozott száma (átmenetenként egyszer nő; nem nullázódik). */
    uint64_t helperStops() const noexcept { return monoBass_.helperStops() + convHelperStops_.load(); }
    /** T4 reteszelt állapot (J4): jelenleg is IIR-tartalékon fut-e a FIR-rész, vagy leállt-e a futó konvolver. */
    bool helperFallbackActive() const noexcept {
        return monoBass_.helperFallbackActive() || convFailed_.load(std::memory_order_relaxed);
    }
    /**
     * FIR- és konvolver-segédszálak (zita Convlevel) szintenkénti halmozott CPU-pillanatképe, modulonként külön
     * (K1, U5: mélyvágás FIR, mono-keverés FIR, konvolver). A hangidőt a hangszál modulonként könyveli, csak az adott
     * modul aktív blokkjainál; nem támogatott CPU-óra (pl. Windows) esetén minden audioTimeNs 0 marad, így
     * computeCpuRatio() garantáltan valid == false értéket ad.
     */
    load::HelperModulesCpuSnapshot helperCpuSnapshot() const noexcept {
        load::HelperModulesCpuSnapshot s;
        for (size_t k = 0; k < load::kHelperModules; ++k) s.modules[k] = helperCpuCounters_[k].snapshot();
        return s;
    }
    /** Ürítés után a konvolver új, üres példánya még készül (addig az ága csendes); a feldolgozó szálról olvasd. */
    bool convolverRebuilding() const { return convHold_; }
    /** Teszteknek: a háttérszál következő konvolver-építései sikertelenek (mintha a példány nem férne a memóriába). */
    void setConvolverBuildFailForTest(bool fail) { convFailForTest_.store(fail); }
    /** Teszteknek: a háttérszál ennyi ideig alszik jelzés nélkül; drop: a jelzések elmaradnak. Az indítás előtt hívandó. */
    void setWorkerSignalForTest(int idleMs, bool drop) {
        workerIdleMs_ = idleMs;
        dropSignals_ = drop;
    }
    /** A háttérszál köreinek száma (diagnosztika). */
    uint64_t workerRounds() const noexcept { return workerRounds_.load(std::memory_order_relaxed); }

    /** A Magic Touch mérései és beavatkozásai (bármely szálról). false, ha még nincs adat. */
    bool magicDiag(magic::MagicDiag& out) const { return magic_.diag(out); }

    /** A Magic Touch fut-e (bekapcsolva, nem 0 % intenzitással). */
    static bool magicActive(const ParamData& d) { return d.has(kFlagMagic) && d.magicAmount > 0.0f; }

    /** Módosítja-e a lánc a jelet (ha nem, a kimenet bitpontos, és a dither sem fut). A mélyvágás a Mono nélkül is. */
    static bool modifiesSignal(const ParamData& d) {
        const uint32_t mods = kFlagEq | kFlagLoudness | kFlagBass | kFlagStereoTools | kFlagMono | kFlagCrossfeed | kFlagConvolver | kFlagLimiter | kFlagAutogain;
        return (d.flags & mods) != 0 || d.subsonicHz > 0 || magicActive(d) || phase::active(d) || harm::active(d) || comp::active(d) ||
               (d.has(kFlagOutStage) && !outstage::OutStage::neutral(d));
    }

    void reset() {
        magic_.reset();
        eq_.reset();
        loudness_.reset();
        bass_.reset();
        harm_.reset();
        comp_.flush();
        stereoTools_.reset();
        monoBass_.reset();
        phaseSmooth_.reset();
        autogain_.reset();
        abEq_.reset();
        abLoud_.reset();
        abConv_.reset();
        abBass_.reset();
        abHarm_.reset();
        abComp_.reset();
        abStereoTools_.reset();
        abMono_.reset();
        abSub_.reset();
        crossfeed_.reset();
        limiter_.reset();
        outStage_.reset();
        if (irStage_.active) irStage_.active->reset();
    }

private:
    /** Kiúszik-e még a 0 %-ra állított vagy kikapcsolt Felharmonikusok, Kompresszor, Magic Touch, Mélyvágás vagy Limiter (legfeljebb 0,4 s). */
    bool tailRT() const {
        return !dspBypass_ && (harm_.running() || comp_.running() || magicRunning() || monoBass_.subRunning() ||
                               (!stageOutside_.load(std::memory_order_relaxed) && limiter_.running()));
    }
    /** Fut-e a Magic Touch: hat, vagy még kiúszik. */
    bool magicRunning() const { return !(magicMix_.still() && magicMix_.value() == 0.0f); }

    /** Miből készült egy példány: a betöltött szűrő és a kernelébe épített beállítások. */
    struct ConvBuild {
        uint64_t irVersion = 0;
        int32_t width = -1, autogain = -1;
        bool sameParams(const ParamData& d) const { return width == d.convIrWidth && autogain == d.convAutogain; }
    };
    struct Update {
        ee::ZitaInstance* inst = nullptr; // nullptr = a konvolver kikapcsolása
        ee::ZitaInstance* old = nullptr;  // a valós idejű szál ide teszi a lecserélt példányt
        uint32_t sr = 0;                  // ezen a mintavételen szólhat a példány (kikapcsolásnál nem számít)
        bool sizeOnly = false;            // csak a hívásméret változott: a futó példány jó, a csere ráér (warming)
        Update* dropped = nullptr;        // egy félbemaradt warming: a példányával együtt törlendő
        ConvBuild built{};                // miből készült (kikapcsolásnál nem számít)
    };
    /** A konvolver szintjei. A szűrővel együtt váltanak: a régi szűrő soha nem szól az újhoz szánt erősítéssel. */
    struct ConvGains {
        float in = 1.0f, out = 1.0f, dry = 0.0f, wet = 1.0f;
        bool same(const ConvGains& o) const { return in == o.in && out == o.out && dry == o.dry && wet == o.wet; }
    };
    struct Stage {
        std::atomic<Update*> pending{nullptr};
        std::atomic<Update*> retired{nullptr};
        ee::ZitaInstance* active = nullptr; // csak a valós idejű szál használja
        // Az új hívásmérethez készült példány, amely még csak töltődik a jellel (csak a valós idejű szál használja)
        Update* warming = nullptr;
        size_t warmLeft = 0;               // ennyi minta kell még, hogy teljes legyen az utócsengése
        size_t mixPos = 0, mixLen = 1;     // utána az átúsztatás helye és hossza
    };

    /**
     * Valós idejű: a hoszt hívásméretének követése. A háttérszál a tartós méretre (quantum_) épít: az első hívásé azonnal
     * az, később csak az, amelyik legalább negyed másodpercig változatlan. Egy-egy eltérő hívás nem épít át semmit, a futó
     * konvolver-példány bármekkora hívást feldolgoz.
     */
    void trackCallSize(size_t n) {
        if (n == 0) return;
        const uint32_t c = static_cast<uint32_t>(std::min<size_t>(n, UINT32_MAX));
        if (c == callSize_) {
            callRun_ += c;
        } else {
            if (callSize_ != 0) {
                callSizeLast_.store(static_cast<uint64_t>(callSize_) << 32 | c, std::memory_order_relaxed);
                callSizeChanges_.add(1);
            }
            callSize_ = c;
            callRun_ = c;
        }
        if (callFresh_ || callRun_ >= sampleRate_.load(std::memory_order_relaxed) / 4) {
            callFresh_ = false;
            quantum_.store(static_cast<uint32_t>(std::min<size_t>(c, kChunk)), std::memory_order_relaxed);
        }
    }

    void setSampleRateInternal(uint32_t sr) {
        callSize_ = 0;       // új ráta: az első hívás mérete azonnal számít, és nem változás
        callFresh_ = true;
        // A modulok (LSP) legfeljebb audioopt::kMaxDspRate-re vannak méretezve: fölötte a lánc bitpontosan átenged,
        // és a modulok mintavétele nem változik (nem kapnak érvénytelen értéket)
        dspBypass_ = sr > audioopt::kMaxDspRate;
        dspBypassFlag_.store(dspBypass_, std::memory_order_relaxed);
        if (dspBypass_) {
            softPos_ = softLen_;   // itt a jel érintetlen, és a visszaváltás már nem profilbetöltés
            softPending_ = false;
            fadeSamples_ = 0.005f * static_cast<float>(sr);   // a kimeneti hangerő úszásához
            sampleRate_.store(sr);
            return;
        }
        magic_.setSampleRate(sr);
        eq_.setSampleRate(sr);
        loudness_.setSampleRate(sr);
        limiter_.setSampleRate(sr);
        bass_.setSampleRate(sr);
        harm_.setSampleRate(sr);
        comp_.prepare(sr);
        stereoTools_.setSampleRate(sr);
        monoBass_.setSampleRate(sr);
        firLatMix_.store(monoBass_.mixFirLatency(), std::memory_order_relaxed);
        phaseSmooth_.setSampleRate(sr);
        autogain_.setSampleRate(sr);
        abEq_.setSampleRate(sr, kChunk);
        abLoud_.setSampleRate(sr, kChunk);
        abConv_.setSampleRate(sr, kChunk);
        abBass_.setSampleRate(sr, kChunk);
        abHarm_.setSampleRate(sr, kChunk);
        abComp_.setSampleRate(sr, kChunk);
        abStereoTools_.setSampleRate(sr, kChunk);
        abMono_.setSampleRate(sr, kChunk);
        abSub_.setSampleRate(sr, kChunk);
        crossfeed_.setSampleRate(sr);
        outStage_.setSampleRate(sr);
        sampleRate_.store(sr);
        // Mintavétel-váltáskor a lánc úgyis újraindul: a függő váltás azonnal érvényes
        if (fade_ == Fade::Out) { current_ = pending_; activeOv_.store(pendingOv_, std::memory_order_relaxed); }
        // Élő úton a korlát mintában rátafüggő: a mentett beállításból újra léptetünk (a háttérszál is ezt kapja)
        if (liveCap_.load(std::memory_order_relaxed)) {
            ParamData d = saved_;
            const uint32_t ov = liveq::applyLive(d, sr, lowPower_.load(std::memory_order_relaxed), firLatency());
            current_ = d;
            pending_ = d;
            pendingOv_ = ov;
            activeOv_.store(ov, std::memory_order_relaxed);
            workerParams_.write(d);
        }
        fade_ = Fade::None;
        fadeSamples_ = std::max(1.0f, 0.005f * static_cast<float>(sr));   // 5 ms
        fadeLen_ = static_cast<size_t>(fadeSamples_ + 0.5f);
        fadePos_ = fadeLen_;
        preamp_.setLength(glideSamples(sr));
        magicMix_.setLength(glideSamples(sr, kMagicFadeMs));
        // A felfutás az új rátán ugyanonnan folytatódik; a most életbe lépett profilbetöltésé elölről indul
        const double softAt = static_cast<double>(softPos_) / static_cast<double>(softLen_);
        softLen_ = std::max<size_t>(1, static_cast<size_t>(std::lround(kSoftStartSec * sr)));
        softPos_ = softAt >= 1.0 ? softLen_ : static_cast<size_t>(softAt * static_cast<double>(softLen_));
        if (softPending_) startSoftRT();
        applyParamsInternal(current_);
        settleModules();
        eq_.reset();
        loudness_.reset();
        limiter_.reset();
        crossfeed_.reset();
        // A futó konvolver-példány a régi rátára készült: az új elkészültéig csend, mint ürítéskor. A háttérszál a
        // számláló miatt akkor is újat épít, ha a váltást oda-vissza kapta, és közben a másik rátát nem is látta.
        if (irStage_.active && (convHold_ || convRate_ != sr)) holdConvolver();
        publishLatencyRT();
    }

    /** Valós idejű: a konvolver futó példánya elhallgat, amíg a háttérszál újat nem ad (runConvolver). */
    void holdConvolver() {
        convHold_.store(true);
        convRebuild_.fetch_add(1, std::memory_order_release);
    }

    /**
     * requestFlush végrehajtása a feldolgozó szálon (foglalás nélkül, csak nullázás): minden modul és A/B-késleltető
     * üres, a konvolver régi példánya nem szól tovább (a háttérszál újat épít ugyanabból a kernelből). Utána a kimenet
     * a késleltető modulok kiteltéig néma, majd 5 ms alatt felúsztat (applyFade); a folyamatban lévő váltás azonnal
     * életbe lép.
     */
    void flushRT() {
        reset();
        ++stageFlushes_;
        if (irStage_.active) holdConvolver();
        if (fade_ == Fade::Out) switchToPending();   // a függő váltás most, a néma pillanatban
        eqWasReset_ = current_.has(kFlagEq);
        loudnessWasReset_ = current_.has(kFlagLoudness);
        harmWasReset_ = harm::active(current_);
        limWasReset_ = current_.has(kFlagLimiter);
        fade_ = Fade::In;
        fadePos_ = 0;
        sinceSwitch_ = 0;
        publishLatencyRT();
    }

    /**
     * A lejátszó EQ-rangja (setPlayerEqRank) eltér-e a futótól, és kész-e az új példány: ha igen, le-fel úsztatott
     * váltás indul (a switchToPending veszi át, mert a késleltetés változik). Kikapcsolt EQ-nál azonnal átveszi; IIR
     * módban a rang nem számít, ott a következő váltásig vár (az IIR-szűrő állapota ne vesszen el).
     */
    void checkEqRankRT() {
        if (fade_ != Fade::None || eq_.firRank() == eq_.wantedRank() || !eq_.spareReady()) return;
        if (!current_.has(kFlagEq)) {
            eq_.adoptWantedRank();
            eq_.update(current_);
            return;
        }
        if (current_.eqMode == static_cast<int32_t>(EqMode::Iir)) return;
        pending_ = current_;
        pendingOv_ = activeOv_.load(std::memory_order_relaxed);
        fadePos_ = fadeLen_;
        fade_ = Fade::Out;
    }

    /** Kell-e kattanásmentes (le-fel úsztatott) váltás a két beállítás között. */
    static bool needsDeclick(const ParamData& a, const ParamData& b, bool limiterHere) {
        const uint32_t mods = kFlagEq | kFlagLoudness | kFlagBass | kFlagStereoTools | kFlagMono | kFlagCrossfeed | kFlagConvolver | kFlagAutogain;
        if ((a.flags & mods) != (b.flags & mods)) return true;
        // A kFlagOutStage önmagában (semleges csatornákkal, csak ditherhez) nem változtat késést vagy szintet; bekapcsolva a
        // csatornák késleltetése, szintje és polaritása a modulban simul
        if (a.has(kFlagOutStage) != b.has(kFlagOutStage) && !outstage::OutStage::neutral(a.has(kFlagOutStage) ? a : b)) return true;
        // A mélyvágás be/ki, a frekvenciája és a módja a modulban úszik át (mono_bass.hpp). Itt csak akkor úsztat, ha a Mono A/B-je
        // miatt közben az eredeti jel szól, és annak a késleltetése is változik
        if (b.has(kFlagMono) && (a.monoCompare != 0 || b.monoCompare != 0) &&
            ((a.subsonicHz > 0) != (b.subsonicHz > 0) || (b.subsonicHz > 0 && a.subsonicMode != b.subsonicMode) ||
             (b.subsonicMode != 0 && a.subsonicHz != b.subsonicHz)))
            return true;
        if (b.has(kFlagMono) && a.monoMode != b.monoMode) return true;
        // Közös fázissimítás: be/ki és a szakaszszám váltása úsztat (az f0 / Q változása a modulban csúszik)
        if (phase::active(a) != phase::active(b) || (phase::active(b) && a.psCount != b.psCount)) return true;
        // Felharmonikusok és Kompresszor: a be/ki (a 0 %-os mérték is ki) a modulban simul, itt csak akkor úsztat, ha közben az
        // eredeti jel szól (A/B). A Felharmonikusok szerkezeti váltását a needsFade jelzi (applyParamsRT).
        if (harm::active(a) != harm::active(b) && (a.harmCompare != 0 || b.harmCompare != 0)) return true;
        if (comp::active(a) != comp::active(b) && (a.compCompare != 0 || b.compCompare != 0)) return true;
        if (b.has(kFlagEq) && (a.eqMode != b.eqMode || a.eqDecramp != b.eqDecramp)) return true;
        if (b.has(kFlagLoudness) && (a.loudMode != b.loudMode || a.loudStd != b.loudStd || a.loudApprox != b.loudApprox)) return true;
        // A Limiter be- és kikapcsolása és az előretekintése a modulban úszik át (ee::Limiter::setOn, update)
        return limiterHere && a.has(kFlagLimiter) && b.has(kFlagLimiter) && a.limOversampling != b.limOversampling;
    }

    /** Váltás a függő beállításra (néma pillanatban, a leúsztatás végén). */
    void switchToPending() {
        const ParamData old = current_;
        current_ = pending_;
        activeOv_.store(pendingOv_, std::memory_order_relaxed);
        // A lejátszó EQ-rangja (setPlayerEqRank): a néma pillanatban veszi át az elkészült új példányt (üres késleltető vonal)
        const bool rankChanged = playerRank_.load(std::memory_order_relaxed) && eq_.adoptWantedRank();
        applyParamsInternal(current_);
        settleModules();
        // A most bekapcsolt modul ne a régi (elavult) belső állapotából induljon
        eqWasReset_ = current_.has(kFlagEq) &&
                      (rankChanged || !old.has(kFlagEq) || old.eqMode != current_.eqMode || old.eqDecramp != current_.eqDecramp);
        if (eqWasReset_) eq_.reset();
        loudnessWasReset_ = current_.has(kFlagLoudness) &&
                            (!old.has(kFlagLoudness) || old.loudMode != current_.loudMode || old.loudStd != current_.loudStd || old.loudApprox != current_.loudApprox);
        if (loudnessWasReset_) loudness_.reset();
        limWasReset_ = current_.has(kFlagLimiter);   // a közben, szóló hangnál bekapcsolt Limiter nem némít
        if (limWasReset_ && !stageOutside_.load(std::memory_order_relaxed)) limiter_.reset();
        if (current_.has(kFlagBass) && !old.has(kFlagBass)) bass_.reset();
        harmWasReset_ = harm::active(current_) && (!harm::active(old) || harm::structureDiffers(old, current_));
        if (harmWasReset_) { harm_.reset(); abHarm_.reset(); }
        else if (!harm::active(current_)) harm_.reset();   // a néma pillanatban nincs mit kiúsztatni
        if (comp::active(current_) && !comp::active(old)) { comp_.reset(); abComp_.reset(); }
        else if (!comp::active(current_)) comp_.reset();
        if (current_.has(kFlagStereoTools) && !old.has(kFlagStereoTools)) stereoTools_.reset();
        if (current_.has(kFlagMono) && !old.has(kFlagMono)) monoBass_.resetMix();
        if (phase::active(current_) && (!phase::active(old) || old.psCount != current_.psCount)) phaseSmooth_.reset();
        if (current_.has(kFlagAutogain) && !old.has(kFlagAutogain)) autogain_.reset();
        if (current_.has(kFlagCrossfeed) && !old.has(kFlagCrossfeed)) crossfeed_.reset();
        if (current_.has(kFlagOutStage) &&
            (!old.has(kFlagOutStage) || old.chDelayMs[0] != current_.chDelayMs[0] || old.chDelayMs[1] != current_.chDelayMs[1]))
            outStage_.reset();
        if (magicActive(current_) && !magicActive(old)) magic_.reset();
        if (softPending_) startSoftRT();
    }

    /** Néma pillanatban: minden modulban a most életbe lépett beállítás szól, a simítások és az átúsztatások befejezve. */
    void settleModules() {
        preamp_.snap();
        magicMix_.snap();
        magicWarm_ = 0;
        eq_.settle();
        loudness_.settle();
        bass_.settle();
        stereoTools_.settle();
        monoBass_.settle();
        monoBass_.settleSub(current_.has(kFlagMono) && current_.monoCompare != 0);   // A/B közben az eredeti ág késése nem léphet
        crossfeed_.settle();
        outStage_.settle();
        if (stageOutside_.load(std::memory_order_relaxed)) return;
        limiter_.settle();
        limiter_.setOn(current_.has(kFlagLimiter), true);
    }

    // ------------------------------------------------------------ felfutás láncos profil betöltése után

    static constexpr double kSoftStartSec = 1.0;       // a felfutás hossza (egyenes a lineáris erősítésben)
    static constexpr double kSoftStartWaitSec = 3.0;   // legfeljebb ennyit vár összesen a készülő szűrőre

    void startSoftRT() {
        softPending_ = false;
        softPos_ = 0;
        softWaitLeft_ = static_cast<size_t>(kSoftStartWaitSec * sampleRate());
    }

    /**
     * Készül-e még az új beállítás szűrője (konvolver, FIR módú mélyvágás vagy mono). Amíg igen, a felfutás áll: különben
     * lejárna, mire az új szűrő megszólal, és az már teljes szinten jönne.
     */
    bool filterBuildingRT() const {
        if (!workerRunning_.load(std::memory_order_relaxed)) return false;
        if (current_.has(kFlagConvolver) && !irEmpty_.load(std::memory_order_relaxed)) {
            const uint64_t want = irVersion_.load(std::memory_order_relaxed) + 1;
            if (convGaveUp_.load(std::memory_order_relaxed) != want &&
                (convHold_.load(std::memory_order_relaxed) || convActiveIr_.load(std::memory_order_relaxed) != want ||
                 !convBuilt_.sameParams(current_)))
                return true;
        }
        if (monoBass_.helperFallbackActive()) return false;
        return (current_.subsonicHz > 0 && current_.subsonicMode != 0 && !monoBass_.subFirReady()) ||
               (current_.has(kFlagMono) && current_.monoMode != 0 && !monoBass_.mixFirReady());
    }

    /**
     * A felfutás a kimeneten, az applyFade ELŐTT: a leúsztatás így a pillanatnyi szintről indul, és közben jött új váltásnál
     * sincs lépcső. A váltás utáni néma szakaszban (chainLatency) nem telik. A végén a minták érintetlenek (nincs szorzás).
     */
    void applySoftStart(float* L, float* R, size_t m) {
        const float inv = 1.0f / static_cast<float>(softLen_);
        size_t i = 0;
        if (fade_ == Fade::In) {
            if (const size_t lat = chainLatency(); sinceSwitch_ < lat) i = std::min(m, lat - sinceSwitch_);
        }
        if (softWaitLeft_ > 0 && filterBuildingRT()) {
            softWaitLeft_ -= std::min(softWaitLeft_, m);
            const float g = static_cast<float>(softPos_) * inv;
            for (; i < m; ++i) { L[i] *= g; R[i] *= g; }
            return;
        }
        for (; i < m; ++i) {
            if (++softPos_ >= softLen_) { softPos_ = softLen_; break; }
            const float g = static_cast<float>(softPos_) * inv;
            L[i] *= g;
            R[i] *= g;
        }
    }

    /**
     * Váltás után ennyi mintáig néma a kimenet: csak az újraindított (üres késleltető vonalú) modulok
     * késleltetése számít. A változatlanul futó EQ (pl. FIR módban, más modul kapcsolásakor) folytatja
     * a jelet, ott nem kell kivárni a késleltetését. Az EQ a pontos értéket a feldolgozás után adja meg.
     * A Mono és a Mélyvágás FIR-ága ezt maga kezeli: induláskor, amíg az új példány el nem készül és a késleltető vonala ki
     * nem telik, a kimenete néma, utána 5 ms alatt felúsztat (mono_bass.hpp), így itt nem kell kivárni.
     */
    size_t chainLatency() const {
        return (eqWasReset_ && current_.has(kFlagEq) ? eq_.latency() : 0) +
               (loudnessWasReset_ && current_.has(kFlagLoudness) ? loudness_.latency() : 0) +
               (harmWasReset_ ? harmonicsLatencyRT() : 0) +
               (limWasReset_ && current_.has(kFlagLimiter) && !stageOutside_.load(std::memory_order_relaxed) ? limiter_.latency() : 0);
    }

    /**
     * Le-, illetve felúsztatás a kimeneten (a feldolgozott blokk után). Az erősítés fadePos_ / fadeLen_.
     * A leúsztatás a blokk végére igazodik (előtte a szint változatlan), így a váltás pontosan a blokkhatáron
     * történik, és nem marad néma blokkmaradék; csak az újraindított modulok késleltetéséig néma a kimenet.
     */
    void applyFade(float* L, float* R, size_t m) {
        const float inv = 1.0f / static_cast<float>(fadeLen_);
        if (fade_ == Fade::Out) {
            const size_t hold = fadePos_ < m ? m - fadePos_ : 0;   // a hátralévő leúsztatás a blokk végére esik
            const float g0 = static_cast<float>(fadePos_) * inv;
            size_t i = 0;
            for (; i < hold; ++i) { L[i] *= g0; R[i] *= g0; }
            for (; i < m && fadePos_ > 0; ++i) {
                --fadePos_;
                const float g = static_cast<float>(fadePos_) * inv;
                L[i] *= g;
                R[i] *= g;
            }
            if (fadePos_ == 0) {
                for (; i < m; ++i) { L[i] = 0.0f; R[i] = 0.0f; }
                switchToPending();
                fade_ = Fade::In;
                sinceSwitch_ = 0;
            }
            return;
        }
        // Fade::In: az újraindított modulok késleltetésének kiteltéig csend (üres késleltető vonal), utána felúsztatás
        const size_t lat = chainLatency();
        for (size_t i = 0; i < m; ++i, ++sinceSwitch_) {
            if (sinceSwitch_ < lat) { L[i] = 0.0f; R[i] = 0.0f; continue; }
            if (++fadePos_ >= fadeLen_) { fadePos_ = fadeLen_; fade_ = Fade::None; break; }
            const float g = static_cast<float>(fadePos_) * inv;
            L[i] *= g;
            R[i] *= g;
        }
    }

    void applyParamsInternal(const ParamData& d) {
        // Az előerősítés az EQ része (EasyEffects: Equalizer "inputGain"): kikapcsolt EQ-nál nem hat
        preamp_.set(d.has(kFlagEq) ? ee::dbToGain(d.preampDb) : 1.0f);
        magicMix_.set(magicActive(d) ? 1.0f : 0.0f);
        magic_.setControl(d.magicAmount, d.magicCompare != 0, d.has(kFlagCrossfeed), d.magicCharacter, d.magicContent);
        eq_.update(d);
        loudness_.update(d);
        bass_.update(d);
        harm_.update(d);
        comp_.setParams(comp::toParams(d));
        compOn_.store(comp::active(d), std::memory_order_relaxed);
        stereoTools_.update(d);
        monoBass_.update(d);
        phaseSmooth_.update(d);
        autogain_.update(d);
        const ParamData eff = effectiveParams(d);
        crossfeed_.update(d);
        if (stageOutside_.load(std::memory_order_relaxed)) publishStage(eff);
        else {
            limiter_.update(eff);
            limiter_.setOn(d.has(kFlagLimiter), false);
        }
        outStage_.update(eff);
        convWant_.in = ee::dbToGain(d.convInputGainDb);
        convWant_.out = ee::dbToGain(d.convOutputGainDb);
        convWant_.dry = d.convDryDb <= -100.0f ? 0.0f : ee::dbToGain(d.convDryDb);
        convWant_.wet = d.convWetDb <= -100.0f ? 0.0f : ee::dbToGain(d.convWetDb);
        publishLatencyRT();
    }

    // Hangszálon belüli késleltetés-lekérdezések (a belső állapotot olvassák, publishLatencyRT() publikálja őket)
    size_t stereoToolsLatencyRT() const { return current_.has(kFlagStereoTools) ? stereoTools_.latency() : 0; }
    size_t limiterLatencyRT() const { return current_.has(kFlagLimiter) ? limiter_.latency() : 0; }
    size_t eqLatencyRT() const { return current_.has(kFlagEq) ? eq_.latency() : 0; }
    size_t loudnessLatencyRT() const { return current_.has(kFlagLoudness) ? loudness_.latency() : 0; }
    size_t subsonicLatencyRT() const { return current_.subsonicHz > 0 ? monoBass_.subLatency() : 0; }
    size_t harmonicsLatencyRT() const { return harm::active(current_) ? harm_.latency() : 0; }
    size_t monoLatencyRT() const { return current_.has(kFlagMono) ? monoBass_.mixLatency() : 0; }

    /** A késleltetés- és mono-részek kiírása atomi változókba (hangszálról, zár és foglalás nélkül). */
    void publishLatencyRT() noexcept {
        latStereoTools_.store(stereoToolsLatencyRT(), std::memory_order_relaxed);
        latLim_.store(limiterLatencyRT(), std::memory_order_relaxed);
        latEq_.store(eqLatencyRT(), std::memory_order_relaxed);
        latLoud_.store(loudnessLatencyRT(), std::memory_order_relaxed);
        latSub_.store(subsonicLatencyRT(), std::memory_order_relaxed);
        latHarm_.store(harmonicsLatencyRT(), std::memory_order_relaxed);
        latMono_.store(monoLatencyRT(), std::memory_order_relaxed);
        latConvOn_.store(current_.has(kFlagConvolver), std::memory_order_relaxed);
        latConvWet_.store(current_.has(kFlagConvolver) && current_.convWetDb > current_.convDryDb, std::memory_order_relaxed);
        latChDelayMs_.store(current_.has(kFlagOutStage) ? std::min(current_.chDelayMs[0], current_.chDelayMs[1]) : 0.0f,
                            std::memory_order_relaxed);
        monoSubHz_.store(current_.subsonicHz, std::memory_order_relaxed);
        monoSubMode_.store(current_.subsonicMode, std::memory_order_relaxed);
        monoMixMode_.store(current_.monoMode, std::memory_order_relaxed);
        monoOn_.store(current_.has(kFlagMono), std::memory_order_relaxed);
        monoMixActive_.store(monoBass_.mixModeActive(), std::memory_order_relaxed);
        monoSubActive_.store(monoBass_.subModeActive(), std::memory_order_relaxed);
    }

    /** A beállítás a hatásos ditherrel (a limiter és a kimeneti dither ezt kapja). */
    ParamData effectiveParams(const ParamData& d) const {
        ParamData eff = d;
        liveq::applyEffectiveDither(eff, saved_, deviceDitherBits_.load(std::memory_order_relaxed));
        return eff;
    }

    /** Keresztváltó: a limiter beállítása az utaknak; csak a limitert érintő változás új (stageEpoch). */
    void publishStage(const ParamData& p) {
        const ParamData& o = stageParams_;
        const bool same = stageEpoch_ != 0 && o.has(kFlagLimiter) == p.has(kFlagLimiter) && o.limMode == p.limMode &&
                          o.limOversampling == p.limOversampling && o.limDither == p.limDither &&
                          o.limThresholdDb == p.limThresholdDb && o.limLookaheadMs == p.limLookaheadMs &&
                          o.limAttackMs == p.limAttackMs && o.limReleaseMs == p.limReleaseMs &&
                          o.limGainBoost == p.limGainBoost && o.limStereoLink == p.limStereoLink && o.limAlr == p.limAlr &&
                          o.limAlrAttackMs == p.limAlrAttackMs && o.limAlrReleaseMs == p.limAlrReleaseMs &&
                          o.limAlrKneeDb == p.limAlrKneeDb && o.limAlrKneeSmoothDb == p.limAlrKneeSmoothDb &&
                          o.limInputGainDb == p.limInputGainDb && o.limOutputGainDb == p.limOutputGainDb;
        if (same) return;
        stageParams_ = p;
        ++stageEpoch_;
    }

    /** A limiter előtti szorzó; a rámpa mintáról mintára ugyanaz a két csatornán. */
    void applyPostGain(float* L, float* R, size_t m) {
        size_t i = 0;
        for (; i < m && postLeft_ > 0; ++i) {
            postCur_ = --postLeft_ == 0 ? postTo_ : postCur_ + postStep_;
            L[i] *= postCur_;
            R[i] *= postCur_;
        }
        if (postCur_ == 1.0f) return;
        for (; i < m; ++i) { L[i] *= postCur_; R[i] *= postCur_; }
    }

    /** Kimeneti fokozat: szorzó, majd limiter vagy kemény vágás (384 kHz fölött csak a szorzó). */
    void runOutputStage(float* L, float* R, size_t m, bool limiterOn) {
        applyPostGain(L, R, m);
        if (dspBypass_) return;
        if (limiterOn) {
            limiter_.process(L, R, m);
        } else {
            // Bit-pontosan érintetlen [-1.0, 1.0] között; csak a túlcsorduló csúcsokat vágjuk,
            // megelőzve az ALSA integer túlcsordulást / négyszögesítést
            for (size_t i = 0; i < m; ++i) {
                if (L[i] > 1.0f) L[i] = 1.0f; else if (L[i] < -1.0f) L[i] = -1.0f;
                if (R[i] > 1.0f) R[i] = 1.0f; else if (R[i] < -1.0f) R[i] = -1.0f;
            }
        }
    }

    /**
     * EasyEffects Convolver::process egy példányra (ready ág). Szűrő nélkül (!ready ág) a kimeneti erősítés csak halkíthat:
     * a felhasználó egy halk szűrőhöz állított nagy erősítése a nyers jelet nem emelheti. `from`: az előző blokk szintjei;
     * ha eltérnek, a váltás a blokk alatt egyenletes (nincs lépcső, így kattanás sem).
     */
    void convolverPath(ee::ZitaInstance* inst, const ConvGains& g, float* L, float* R, size_t m, const ConvGains* from = nullptr) {
        if (!inst || inst->failed()) { // nincs kész példány: !ready ág
            const float out = std::min(g.out, 1.0f);
            for (size_t i = 0; i < m; ++i) { L[i] *= out; R[i] *= out; }
            return;
        }
        if (from && !from->same(g)) {
            const float inv = 1.0f / static_cast<float>(m);
            const auto at = [inv](float a, float b, size_t i) { return a + (b - a) * (static_cast<float>(i) + 1.0f) * inv; };
            for (size_t i = 0; i < m; ++i) { const float v = at(from->in, g.in, i); L[i] *= v; R[i] *= v; }
            std::memcpy(dryL_.data(), L, m * sizeof(float));
            std::memcpy(dryR_.data(), R, m * sizeof(float));
            inst->process(L, R, m);
            convFailed_.store(inst->failed(), std::memory_order_relaxed);
            for (size_t i = 0; i < m; ++i) {
                const float wet = at(from->wet * from->out, g.wet * g.out, i), dry = at(from->dry * from->out, g.dry * g.out, i);
                L[i] = (wet * L[i]) + (dry * dryL_[i]);
                R[i] = (wet * R[i]) + (dry * dryR_[i]);
            }
            return;
        }
        if (g.in != 1.0f)
            for (size_t i = 0; i < m; ++i) { L[i] *= g.in; R[i] *= g.in; }
        std::memcpy(dryL_.data(), L, m * sizeof(float));
        std::memcpy(dryR_.data(), R, m * sizeof(float));
        inst->process(L, R, m); // sikertelen hívásnál a puffer a bemenet marad (EasyEffects-ben is)
        convFailed_.store(inst->failed(), std::memory_order_relaxed);
        for (size_t i = 0; i < m; ++i) {
            L[i] = (g.wet * L[i]) + (g.dry * dryL_[i]);
            R[i] = (g.wet * R[i]) + (g.dry * dryR_[i]);
        }
        if (g.out != 1.0f)
            for (size_t i = 0; i < m; ++i) { L[i] *= g.out; R[i] *= g.out; }
    }

    /** A futó példány cseréje (a convBuilt_ frissítése után); a késleltetését és a szűrőjét a többi szál is látja. */
    void setActiveConvolver(ee::ZitaInstance* inst) {
        irStage_.active = inst;
        convActiveIr_.store(inst ? convBuilt_.irVersion + 1 : 0, std::memory_order_relaxed);
        convLatency_.store(inst ? static_cast<uint32_t>(inst->latency()) : 0u, std::memory_order_relaxed);
    }

    /**
     * Tartós hívásméret-váltás: a futó példány szól tovább, az új ugyanazt a bemenetet kapja, de csak akkor veszi át a
     * hangot (20 ms átúsztatással), amikor már az utócsengése is teljes. Így a csere sem szakítja meg a konvolúciót.
     */
    void runWarming(float* L, float* R, size_t m) {
        Stage& st = irStage_;
        Update* u = st.warming;
        std::memcpy(bL_.data(), L, m * sizeof(float));
        std::memcpy(bR_.data(), R, m * sizeof(float));
        convolverPath(u->inst, convUse_, bL_.data(), bR_.data(), m);
        const bool ready = !u->inst->failed();
        convolverPath(st.active, convUse_, L, R, m);
        if (!ready) return;   // a háttérszál a leállt példány helyett újat ad
        if (st.warmLeft > 0) {
            st.warmLeft -= std::min(st.warmLeft, m);
            return;
        }
        const float inv = 1.0f / static_cast<float>(st.mixLen);
        for (size_t i = 0; i < m; ++i) {
            const float t = std::min(1.0f, static_cast<float>(st.mixPos + i + 1) * inv);
            L[i] += t * (bL_[i] - L[i]);
            R[i] += t * (bR_[i] - R[i]);
        }
        st.mixPos = std::min(st.mixPos + m, st.mixLen);
        if (st.mixPos < st.mixLen || st.retired.load(std::memory_order_acquire) != nullptr) return;
        u->old = st.active;
        setActiveConvolver(u->inst);
        convRate_ = u->sr;
        st.warming = nullptr;
        st.retired.store(u, std::memory_order_release);
    }

    /**
     * Konvolver fokozat: ha van új példány, egy blokknyi keresztúsztatással cserél (csak a hívásméret változásánál: lásd
     * runWarming). Kikapcsolva (on = false) a jel érintetlen: az utánhangzás nem szól tovább, a példányt a munkaszál
     * cseréli le a háttérben.
     *
     * Szűrőváltás: amíg a most betöltött szűrő el nem készül, a régi szól a régi szintjeivel, utána a kettő egyszerre vált.
     * A szűrő közvetlenül érkezik, a beállítás viszont a hangszálon át, tehát később: a háttérszál az új szűrőt még a régi
     * beállítással (például automatikus szint nélkül) is elkészítheti. Ezért csak olyan példány szólalhat meg, amely a
     * legutóbb betöltött szűrőből és a legfrissebb beállítással készült, és amelynek a betöltése óta a hívó már átadhatta a
     * beállítást (irSeen_). Modulváltás leúsztatása közben nincs csere. Bekapcsoláskor, amíg az első példány készül, csend
     * van: a nyers jel az előzőnél sokkal hangosabb lehetne.
     */
    void runConvolver(float* L, float* R, size_t m, bool on) {
        Stage& st = irStage_;
        Update* u = nullptr;
        const uint64_t irNow = irVersion_.load(std::memory_order_acquire);
        const ParamData& latest = fade_ == Fade::Out ? pending_ : current_;
        const bool mayTake = !irSeenValid_ || (irNow == irSeen_ && fade_ != Fade::Out);
        if (mayTake && st.retired.load(std::memory_order_acquire) == nullptr) {
            u = st.pending.exchange(nullptr, std::memory_order_acq_rel);
        }
        if (u && u->inst && (u->built.irVersion != irNow || !u->built.sameParams(latest))) {   // elavult: a háttérszál újat készít
            u->old = u->inst;
            u->inst = nullptr;
            st.retired.store(u, std::memory_order_release);
            u = nullptr;
        }
        const bool gaveUp = convGaveUp_.load(std::memory_order_relaxed) == irNow + 1;
        const ConvGains oldGains = convUse_;
        if (st.active && convBuilt_.irVersion == irNow && (convBuilt_.sameParams(latest) || gaveUp)) convUse_ = convWant_;
        // Bekapcsolva, de a szűrő még készül (nem üres, és a háttérszál nem adta fel)
        const bool building = !st.active && workerRunning_.load(std::memory_order_relaxed) &&
                              !irEmpty_.load(std::memory_order_relaxed) && !gaveUp;
        const auto restartWarming = [&st, this] {
            st.warmLeft = st.warming->inst->settleSamples();
            st.mixPos = 0;
            st.mixLen = std::max<size_t>(1, sampleRate_.load(std::memory_order_relaxed) / 50);
        };
        if (u && u->sizeOnly && on && st.active && !st.active->failed() && !convHold_ && u->sr == convRate_) {
            if (Update* half = st.warming) {   // közben megint más méret jött: a félig telt példány már nem kell
                half->old = half->inst;
                st.retired.store(half, std::memory_order_release);
            }
            st.warming = u;
            restartWarming();
            u = nullptr;
        }
        if (!u) {
            // Ürítés és rátaváltás után (convHold_) a régi példány nem szól, és a száraz jel sem (az konvolúció nélkül
            // szólna): amíg az új, üres példány el nem készül, csend; utána egy blokk alatt úszik be
            if (on && st.active) {
                if (convHold_) {
                    std::memset(L, 0, m * sizeof(float));
                    std::memset(R, 0, m * sizeof(float));
                } else if (st.warming) {
                    runWarming(L, R, m);
                } else {
                    convolverPath(st.active, convUse_, L, R, m, &oldGains);
                }
                rawPlaying_ = false;
            } else if (on) {
                if (building) {
                    // Az első szűrő betöltésekor eddig a nyers jel szólt: egy blokk alatt úszik csendbe
                    if (rawPlaying_) {
                        const float out = std::min(convWant_.out, 1.0f), inv = 1.0f / static_cast<float>(m);
                        for (size_t i = 0; i < m; ++i) {
                            const float v = out * (1.0f - (static_cast<float>(i) + 1.0f) * inv);
                            L[i] *= v;
                            R[i] *= v;
                        }
                    } else {
                        std::memset(L, 0, m * sizeof(float));
                        std::memset(R, 0, m * sizeof(float));
                    }
                    rawPlaying_ = false;
                } else {
                    convolverPath(nullptr, convWant_, L, R, m);
                    rawPlaying_ = true;
                }
            } else {
                if (st.warming) restartWarming();   // kikapcsolva nem kap jelet: a töltődés elölről kezdődik
                rawPlaying_ = false;                // bekapcsoláskor a kimenet a néma pillanatból indul
            }
            return;
        }
        if (st.warming) {   // más ok miatt új példány jött (IR, ürítés, ráta): a töltődő már nem kell
            u->dropped = st.warming;
            st.warming = nullptr;
        }
        ee::ZitaInstance* oldInst = st.active;
        ee::ZitaInstance* newInst = u->inst;
        const bool hold = convHold_;
        // A közben elkészült, de már nem erre a rátára való példány nem szólhat: átvesszük (a lecserélt így szabadul
        // fel), de a csend a helyes példányig tart; azt a háttérszál a ráta változása miatt mindenképp megépíti.
        const bool stale = newInst && u->sr != sampleRate_.load(std::memory_order_relaxed);
        if (newInst) {
            convBuilt_ = u->built;
            convUse_ = convWant_;
        }
        convRate_ = u->sr;
        convHold_.store(stale);   // különben az új (még nem használt) példány üres
        if (stale && on) {
            std::memset(L, 0, m * sizeof(float));
            std::memset(R, 0, m * sizeof(float));
        }
        const bool wasRaw = rawPlaying_;
        rawPlaying_ = on && !newInst;
        if (!on || stale) {
            setActiveConvolver(newInst);
            u->old = oldInst;
            st.retired.store(u, std::memory_order_release);
            return;
        }
        std::memcpy(aL_.data(), L, m * sizeof(float));
        std::memcpy(aR_.data(), R, m * sizeof(float));
        std::memcpy(bL_.data(), L, m * sizeof(float));
        std::memcpy(bR_.data(), R, m * sizeof(float));
        if (hold || (!oldInst && newInst && !wasRaw && !irEmpty_.load(std::memory_order_relaxed))) {   // eddig csend volt
            std::memset(aL_.data(), 0, m * sizeof(float));
            std::memset(aR_.data(), 0, m * sizeof(float));
        } else {
            convolverPath(oldInst, oldInst ? oldGains : convWant_, aL_.data(), aR_.data(), m);
        }
        convolverPath(newInst, newInst ? convUse_ : convWant_, bL_.data(), bR_.data(), m);
        const float inv = 1.0f / static_cast<float>(m);
        for (size_t i = 0; i < m; ++i) {
            const float t = (static_cast<float>(i) + 1.0f) * inv;
            L[i] = aL_[i] + t * (bL_[i] - aL_[i]);
            R[i] = aR_[i] + t * (bR_[i] - aR_[i]);
        }
        setActiveConvolver(newInst);
        u->old = oldInst;
        st.retired.store(u, std::memory_order_release);
    }

    void processChunk(float* L, float* R, size_t m) {
        const bool stageHere = !stageOutside_.load(std::memory_order_relaxed);
        // 384 kHz fölött a modulok (LSP) nem futhatnak: a jel bitpontosan, érintetlenül megy tovább. A kimeneti hangerő és a némítás
        // viszont ott is hat (hangerő-védelem)
        if (dspBypass_) {
            if (stageHere) applyPostGain(L, R, m);
            const float vol = outGainTarget_.load(std::memory_order_relaxed);
            if (vol != 1.0f || outGainCur_ != 1.0f) applyOutputGain(L, R, m, vol);
            return;
        }
        const ParamData& d = current_;

        // Sérült bemeneti minta (NaN / végtelen) helyére 0, mielőtt bármelyik rekurzív modul (fázissimítás, mélyvágás,
        // mono, A/B-szintmérő, EQ …) állapotába kerülne, és ott a lánc ürítéséig bent ragadna. Csak az adott minta
        // változik; a véges minták (a nagyon nagyok is) bitre érintetlenek. Kikapcsolt DSP mellett (modifiesSignal
        // hamis) nem fut: ott nincs rekurzív állapot, és a jel útjához nem nyúlunk.
        if (modifiesSignal(d) || tailRT()) {
            const uint32_t bad = zeroNonFinite(L, m) + zeroNonFinite(R, m);
            if (bad != 0) inputNonFinite_.fetch_add(bad, std::memory_order_relaxed);
        }
        change::ChangeTap* const view = change_.rt();
        const bool viewing = view != nullptr && view->beginRT(L, R, m);

        if (magicRunning()) {
            // 0 % (vagy kikapcsolt modul) és a működő állapot között a bemenet és a feldolgozott jel között úszik át
            const bool fading = !magicMix_.still();
            if (fading) {
                std::memcpy(aL_.data(), L, m * sizeof(float));
                std::memcpy(aR_.data(), R, m * sizeof(float));
            }
            magic_.process(L, R, m);
            if (fading)
                for (size_t i = 0; i < m; ++i) {
                    const float w = magicWarm_ > 0 ? (--magicWarm_, 0.0f) : magicMix_.next();
                    if (w == 1.0f) continue;
                    L[i] = aL_[i] + w * (L[i] - aL_[i]);
                    R[i] = aR_[i] + w * (R[i] - aR_[i]);
                }
        }

        preamp_.apply(L, R, m);   // az előerősítés változása is simul; 1,0-nál a jel érintetlen

        // Mélyvágás a Bass Enhancer előtt: a hallható tartomány alatti zörejből így nem keletkezik hallható felharmonikus.
        // A Mono modultól független (subsonicHz > 0). Saját A/B-je még nincs (a protokoll egyeztetése után): bekapcsolt
        // Mono mellett a Mono A/B-je hat rá, mint eddig. Az eredeti ág a mélyvágás késleltetésével illeszkedik.
        // U5: modulonként külön jelző, mert a segédszál-hányad modulonként számolódik
        bool helperSub = false, helperMix = false, helperConv = false;
        if (!monoBass_.subRunning()) {
            monoBass_.subIdle();
        } else {
            abSub_.process(L, R, m, monoBass_.subPlayingLatency(), d.has(kFlagMono) && d.monoCompare != 0,
                           [this](float* a, float* b, size_t n) { monoBass_.processSubsonic(a, b, n); });
            helperSub = monoBass_.hasActiveSubFir();
        }

        // Közös fázissimítás: az EQ módjától független all-pass blokk, mindkét csatornán azonos szűrővel. A keresztváltó
        // (több kimenet) a lánc után jön, így minden utat egyformán ér. Kikapcsolva nem fut (a jel érintetlen).
        if (phase::active(d)) phaseSmooth_.process(L, R, m);

        if (d.has(kFlagEq)) abEq_.process(L, R, m, eq_.latency(), d.eqCompare != 0,
                                          [this](float* a, float* b, size_t n) { eq_.process(a, b, n); });
        if (d.has(kFlagLoudness)) abLoud_.process(L, R, m, loudness_.latency(), d.loudCompare != 0,
                                                  [this](float* a, float* b, size_t n) { loudness_.process(a, b, n); });
        // A Bass Enhancer nem késleltet; a Mono FIR-ben a saját (állandó) késleltetésével illeszkedik
        if (d.has(kFlagBass)) abBass_.process(L, R, m, 0, d.bassCompare != 0,
                                              [this](float* a, float* b, size_t n) { bass_.process(a, b, n); });
        if (harm_.running()) abHarm_.process(L, R, m, harm_.latency(), d.harmCompare != 0,
                                             [this](float* a, float* b, size_t n) { harm_.process(a, b, n); });
        if (newTrack_.load(std::memory_order_relaxed) && newTrack_.exchange(false, std::memory_order_acq_rel)) comp_.resetReference();
        if (comp_.running()) abComp_.process(L, R, m, 0, d.compCompare != 0,
                                             [this](float* a, float* b, size_t n) { comp_.process(a, b, n); }, d.compMatch != 0);
        if (d.has(kFlagStereoTools)) abStereoTools_.process(L, R, m, 0, d.stCompare != 0,
                                                            [this](float* a, float* b, size_t n) { stereoTools_.process(a, b, n); });
        if (d.has(kFlagMono)) {
            abMono_.process(L, R, m, monoBass_.mixLatency(), d.monoCompare != 0,
                            [this](float* a, float* b, size_t n) { monoBass_.processMix(a, b, n); });
            helperMix = monoBass_.hasActiveMixFir();
        }
        if (d.has(kFlagCrossfeed)) crossfeed_.process(L, R, m);
        if (d.has(kFlagConvolver)) {
            // A futó példány késleltetése (blokkméret-illesztés): ugyanannyival késlelteti az eredeti ágat
            const size_t delay = irStage_.active ? irStage_.active->latency() : ee::ZitaInstance::latencyFor(static_cast<uint32_t>(m));
            abConv_.process(L, R, m, delay, d.convCompare != 0,
                            [this](float* a, float* b, size_t n) { runConvolver(a, b, n, true); });
            helperConv = irStage_.active != nullptr && !convHold_;
        } else {
            runConvolver(L, R, m, false);
        }
        if constexpr (load::PlatformThreadCpuClock::kSupported) {
            // Legfeljebb három relaxed fetch_add (aktív modulonként egy); nincs foglalás, zár, I/O. Windowson csak a
            // kalibrált órával (a pluginban, az audiodg-ben soha): óra nélkül a hangidő sem könyvelődik.
            if ((helperSub || helperMix || helperConv) && load::PlatformThreadCpuClock::active()) {
                const uint32_t sr = sampleRate_.load(std::memory_order_relaxed);
                if (helperSub) helperCpuCounters_[load::kHelperSubFir].addAudioFrames(m, sr);
                if (helperMix) helperCpuCounters_[load::kHelperMixFir].addAudioFrames(m, sr);
                if (helperConv) helperCpuCounters_[load::kHelperConvolver].addAudioFrames(m, sr);
            }
        }

        if (d.has(kFlagAutogain)) autogain_.process(L, R, m);
        if (d.has(kFlagOutStage)) outStage_.processChannels(L, R, m);

        if (stageHere) runOutputStage(L, R, m, limiter_.running());
        if (viewing) view->endRT(L, R, m, alignLatencyRT(), sampleRate_.load(std::memory_order_relaxed), viewSettlingRT());

        const bool softNow = softStartRT();
        if (softNow) applySoftStart(L, R, m);
        if (fade_ != Fade::None) applyFade(L, R, m);
        const float og = outGainTarget_.load(std::memory_order_relaxed);
        if (og != 1.0f || outGainCur_ != 1.0f) applyOutputGain(L, R, m, og);
        // Dither a legvégén, csak ha a lánc vagy az előtte lévő feldolgozás módosítja a jelet (érintetlen jelnél bitpontos marad)
        if (liveq::endDitherOn(d) &&
            (modifiesSignal(d) || tailRT() || softNow || outGainCur_ != 1.0f || (stageHere && postCur_ != 1.0f) || inputModified_.load(std::memory_order_relaxed)))
            outStage_.processDither(L, R, m);
    }

    /**
     * Üres-e még egy újraindított modul késleltető vonala, vagy készül-e a szűrője: addig a kimenet nem a beállítást mutatja.
     * Puszta csúszkahúzás és a késést nem változtató kapcsolás nem ilyen.
     */
    bool viewSettlingRT() const {
        const bool restarted = (eqWasReset_ && eqLatencyRT() > 0) || (loudnessWasReset_ && loudnessLatencyRT() > 0) ||
                               (harmWasReset_ && harmonicsLatencyRT() > 0);
        return (fade_ == Fade::In && restarted && sinceSwitch_ < chainLatency()) || filterBuildingRT();
    }

    /**
     * A kimeneti hangerő (setOutputGain) alkalmazása, a változás 5 ms alatt úszik. A lépés a változáskor számolódik, nem blokkonként:
     * az 5 ms-nál rövidebb blokkoknál különben csak közelítené a célt, és 100 %-on sokáig nem volna bitpontos.
     */
    void applyOutputGain(float* L, float* R, size_t m, float target) {
        if (outGainCur_ == target) {
            outGainTo_ = target;
            for (size_t i = 0; i < m; ++i) { L[i] *= target; R[i] *= target; }
            return;
        }
        if (outGainTo_ != target) {
            outGainTo_ = target;
            outGainStep_ = (target - outGainCur_) / fadeSamples_;
        }
        const float step = outGainStep_;
        for (size_t i = 0; i < m; ++i) {
            if (outGainCur_ != target) {
                outGainCur_ += step;
                if ((step > 0.0f && outGainCur_ >= target) || (step <= 0.0f && outGainCur_ <= target)) outGainCur_ = target;
            }
            L[i] *= outGainCur_;
            R[i] *= outGainCur_;
        }
    }

    // ------------------------------------------------------------ háttérszál
    struct IrKey {
        uint64_t version = 0;
        uint32_t sr = 0;
        int32_t width = -1;
        int32_t autogain = -1;
        bool on = false;
        bool operator==(const IrKey& o) const {
            return version == o.version && sr == o.sr && width == o.width && autogain == o.autogain && on == o.on;
        }
    };

    /** sizeOnly: ugyanaz a kernel, csak a tartós hívásméret más. */
    void publish(ee::ZitaInstance* inst, uint32_t sr, bool sizeOnly, const ConvBuild& built) {
        Update* u = new Update{inst, nullptr, sr, sizeOnly};
        u->built = built;
        Update* stale = irStage_.pending.exchange(nullptr, std::memory_order_acq_rel);
        // Ha az előzőt a valós idejű szál még nem vette át, annak az oka (IR, ürítés, ráta) erre is érvényes
        if (stale && !stale->sizeOnly) u->sizeOnly = false;
        irStage_.pending.store(u, std::memory_order_release);
        if (stale) {
            delete stale->inst; // a valós idejű szál még nem vette át: eldobható
            delete stale;
        }
    }

    /** A visszaadott csere törlése. Igaz, ha épp a legutóbb közzétett példány szűnt meg (elavultként jött vissza). */
    bool freeRetired(const ee::ZitaInstance*& published) {
        Update* r = irStage_.retired.exchange(nullptr, std::memory_order_acq_rel);
        const bool lost = r && published && r->old == published;
        if (lost) published = nullptr;
        deleteRetired(r);
        return lost;
    }

    /**
     * Van-e a háttérszálnak dolga: minden, amit a hangszál változtat, és amit a háttérszál a körében megnéz. A hangszál a
     * háttérszál nyugtáihoz (workerSeen*) hasonlít, ezért amíg a munka nincs elvégezve, a jelzés blokkonként megismétlődik.
     */
    bool workNeededRT() {
        if (workerParams_.currentSeq() != workerSeenSeq_.load(std::memory_order_relaxed) ||
            quantum_.load(std::memory_order_relaxed) != workerSeenQuantum_.load(std::memory_order_relaxed) ||
            sampleRate_.load(std::memory_order_relaxed) != workerSeenRate_.load(std::memory_order_relaxed) ||
            convRebuild_.load(std::memory_order_relaxed) != workerSeenRebuild_.load(std::memory_order_relaxed) ||
            irStage_.retired.load(std::memory_order_relaxed) != nullptr || !eq_.workerIdle())
            return true;
        if (irStage_.active && irStage_.active->failed() && irStage_.pending.load(std::memory_order_relaxed) == nullptr) return true;
        // A Magic Touch elemzése a szóló jelből dolgozik, kb. 15 ms-onként
        if (magicDue_ >= static_cast<size_t>(sampleRate_.load(std::memory_order_relaxed)) * 15 / 1000) return true;
        return monoBass_.workerNeededRT(!dspBypass_);
    }
    /** A hangszálról: ha van dolga, a háttérszál ébresztése (nem vár, nem zárol; WorkSignal). */
    void signalWorkRT() {
        if (!workerRunning_.load(std::memory_order_relaxed) || dropSignals_ || !workNeededRT()) return;
        magicDue_ = 0;
        work_.post();
    }

    /** A valós idejű szál által visszaadott csere: a régi példány és az esetleg félbemaradt warming törlése. */
    static void deleteRetired(Update* r) {
        if (!r) return;
        delete r->old;
        if (r->dropped) {
            delete r->dropped->inst;
            delete r->dropped;
        }
        delete r;
    }

    void workerLoop() {
        aq::wd::Heartbeat hb("dsp-worker");   // őrszem: a DSP háttérszála (legalább kWorkerIdleMs-onként jelez)
        IrKey lastIr;
        ee::ConvKernel kernel;
        uint32_t builtQuantum = 0;
        uint32_t seenConvRebuild = convRebuild_.load();
        bool published = false;
        const ee::ZitaInstance* publishedInst = nullptr;
        uint32_t publishedSr = 0;
        uint64_t publishedIr = 0;
        bool returned = false;   // a hangszál a közzétett példányt elavultként visszaadta: újat kell készíteni
        int eqTries = 0;         // hányszor nem lehetett egymás után kiszolgálni az EQ kérését
        while (workerRunning_) {
            const auto roundStart = std::chrono::steady_clock::now();
            work_.begin();   // előbb a jelzés átvétele, és csak utána a munka megnézése: így egy jelzés sem vész el
            workerRounds_.fetch_add(1, std::memory_order_relaxed);
            hb.beat("dsp: loop");
            workerIdle_ = false;
            if (tick_) tick_();
            if (freeRetired(publishedInst)) returned = true;
            magic_.analyze();   // csak az új mintákat dolgozza fel (kikapcsolva nincs új minta)

            ParamData d;
            uint32_t seq = 0;
            const uint32_t seqNow = workerParams_.currentSeq();
            bool haveParams = workerParams_.tryRead(d, seq);
            if (!haveParams) {
                if (seqNow != 0) { // éppen írás zajlik: a következő körben újra
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                d = transparentParams(); // még senki nem állított semmit
            }
            const uint32_t sr = sampleRate_.load();
            const uint32_t quantum = quantum_.load(std::memory_order_relaxed);
            const uint32_t rebuildNow = convRebuild_.load(std::memory_order_acquire);

            // Mono / Mélyvágás FIR: a kért beállításhoz tartozó kernel és zita-példány (384 kHz fölött csak felszabadítás)
            hb.beat("dsp: mono fir");
            monoBass_.serviceWorker(d, sr, !dspBypassFlag_.load(std::memory_order_relaxed));

            // EQ: a feldolgozó szál által kért FIR / FFT / SPM kernel (a legutolsó beállításé)
            hb.beat("dsp: eq kernel");
            const bool eqDone = eq_.serviceWorker();   // hamis: a hangszál épp ír vagy átvesz, hamarosan újra
            // Az EQ biztonsági őre a feldolgozó szálon csak számol; a napló innen, a háttérszálról íródik, legfeljebb
            // 10 másodpercenként egy sor (az azóta gyűlt esetek számával), hogy egy tartós hiba ne árassza el a naplót
            if (const uint64_t trips = eq_.guardTrips(); trips != loggedEqGuardTrips_) {
                const auto now = std::chrono::steady_clock::now();
                if (!eqGuardLogged_ || now - lastEqGuardLog_ >= std::chrono::seconds(10)) {
                    std::fprintf(stderr,
                                 "[aqulify] EQ-őr: NaN vagy végtelen minta az EQ kimenetén (az EQ-ból vagy a lánc korábbi "
                                 "részéből): a blokk csend, az EQ állapota nullázva; %llu eset az előző sor óta "
                                 "(összesen %llu)\n",
                                 static_cast<unsigned long long>(trips - loggedEqGuardTrips_),
                                 static_cast<unsigned long long>(trips));
                    loggedEqGuardTrips_ = trips;
                    lastEqGuardLog_ = now;
                    eqGuardLogged_ = true;
                }
            }
            // A Loudness őre ugyanígy
            if (const uint64_t trips = loudness_.guardTrips(); trips != loggedLoudGuardTrips_) {
                const auto now = std::chrono::steady_clock::now();
                if (loggedLoudGuardTrips_ == 0 || now - lastLoudGuardLog_ >= std::chrono::seconds(10)) {
                    std::fprintf(stderr,
                                 "[aqulify] Loudness-őr: NaN vagy végtelen minta a Loudness kimenetén (a modulból vagy a "
                                 "lánc korábbi részéből): a blokk csend, a modul állapota nullázva; %llu eset az előző sor "
                                 "óta (összesen %llu)\n",
                                 static_cast<unsigned long long>(trips - loggedLoudGuardTrips_),
                                 static_cast<unsigned long long>(trips));
                    loggedLoudGuardTrips_ = trips;
                    lastLoudGuardLog_ = now;
                }
            }
            // A bemeneti szűrő ugyanígy: legfeljebb 10 másodpercenként egy sor
            if (const uint64_t bad = inputNonFinite_.load(std::memory_order_relaxed); bad != loggedInputNonFinite_) {
                const auto now = std::chrono::steady_clock::now();
                if (!inputNonFiniteLogged_ || now - lastInputNonFiniteLog_ >= std::chrono::seconds(10)) {
                    std::fprintf(stderr,
                                 "[aqulify] a feldolgozás bemenetén NaN vagy végtelen minta jött, a helyére csend került: "
                                 "%llu minta az előző sor óta (összesen %llu)\n",
                                 static_cast<unsigned long long>(bad - loggedInputNonFinite_),
                                 static_cast<unsigned long long>(bad));
                    loggedInputNonFinite_ = bad;
                    lastInputNonFiniteLog_ = now;
                    inputNonFiniteLogged_ = true;
                }
            }

            IrKey want;
            IrData ir;
            uint64_t irVer = 0;
            {
                std::lock_guard<std::mutex> lk(irMutex_);
                irVer = irVersion_.load();
                want.on = d.has(kFlagConvolver) && !ir_.empty();
                if (want.on) {
                    want.version = irVer;
                    want.sr = sr;
                    want.width = d.convIrWidth;
                    want.autogain = d.convAutogain;
                    if (!(want == lastIr)) ir = ir_;
                }
            }
            if (want.on) {
                bool rebuild = false, sizeOnly = false;
                if (!(want == lastIr)) {
                    hb.beat("dsp: convolver prepare");
                    kernel = ee::prepareConvKernel(ir.left, ir.right, ir.sampleRate, sr, want.width, want.autogain != 0, ir.lr, ir.rl);
                    lastIr = want;
                    rebuild = true;
                }
                // A hoszt tartós blokkmérete változott, vagy a futó példány leállt (failed): új példány. Ha csak a méret
                // más, a futó példány addig is hibátlanul szól; az új a CPU-idő és a késleltetés miatt jobb
                if (quantum != 0 && quantum != builtQuantum) {
                    sizeOnly = !rebuild && published && builtQuantum != 0;
                    rebuild = true;
                }
                // Ürítés (requestFlush): a régi példány a régi jel utózengését tartja, üres példány kell
                if (const uint32_t fr = convRebuild_.load(std::memory_order_acquire); fr != seenConvRebuild) {
                    seenConvRebuild = fr;
                    rebuild = true;
                    sizeOnly = false;
                }
                if (returned || (published && publishedInst && publishedInst->failed())) {
                    rebuild = true;
                    sizeOnly = false;
                }
                returned = false;
                if (rebuild && quantum != 0) {
                    bool ready = false;
                    if (kernel.valid()) {
                        auto* inst = new ee::ZitaInstance();
                        inst->setStopCounter(&convHelperStops_);
                        inst->setHelperCpuCounters(&helperCpuCounters_[load::kHelperConvolver]);
                        ready = !convFailForTest_.load(std::memory_order_relaxed) && inst->init(kernel, quantum);
                        if (ready) {
                            convFailed_.store(false, std::memory_order_relaxed);
                            publish(inst, kernel.rate, sizeOnly, ConvBuild{ irVer, want.width, want.autogain });
                            publishedInst = inst;
                            publishedSr = kernel.rate;
                            publishedIr = irVer;
                            published = true;
                        } else {
                            delete inst;
                        }
                    }
                    // A hangszál ebből tudja, hogy erre a szűrőre nem érdemes várni (irVer + 1, hogy a 0 „soha” legyen);
                    // az érvénytelen szűrőre (nincs mintavétele, üres az átmintavételezés után) sem
                    convGaveUp_.store(ready ? 0 : irVer + 1, std::memory_order_relaxed);
                    builtQuantum = quantum; // sikertelen építésnél ugyanarra a méretre nem próbálkozunk újra
                    // Az új példány nem épült fel, a feldolgozó szál viszont erre vár, csendben (convHold_): a tartást
                    // fel kell oldani, különben a lánc néma maradna. A jel ilyenkor konvolver nélkül megy tovább, mint
                    // amikor már az első példány sem készül el. (Ürítéskor a tartás a számláló előtt áll be, ezért itt
                    // látszik; rátaváltáskor a közzétett példány rátája mutatja.)
                    // Ugyanígy, ha a most betöltött szűrőből nem készült példány: az előző szűrő a hozzá képest már
                    // megváltozott beállítással nem maradhat.
                    if (!ready && published && (convHold_.load() || publishedSr != sr || publishedIr != irVer)) {
                        publish(nullptr, 0, false, ConvBuild{});
                        published = false;
                        publishedInst = nullptr;
                    }
                }
            } else if (published) {
                convFailed_.store(false, std::memory_order_relaxed);
                convGaveUp_.store(0, std::memory_order_relaxed);   // a szűrő szólt, bekapcsoláskor újra épül: nem hibás
                publish(nullptr, 0, false, ConvBuild{});
                published = false;
                publishedInst = nullptr;
                lastIr = IrKey{};
                kernel = ee::ConvKernel{};
                builtQuantum = 0;
            }

            workerSeenSeq_ = haveParams ? seq : seqNow;
            workerSeenIr_ = irVer;
            workerSeenQuantum_ = quantum;
            workerSeenRate_ = sr;
            workerSeenRebuild_ = rebuildNow;
            workerIdle_ = true; // minden ismert változás feldolgozva (az átvétel a valós idejű szálon történik)
            // Alvás a következő jelzésig (signalWorkRT, submitIr, setSampleRate, stopWorker). Az EQ kernelének szerkezetváltás után
            // az első keret végéig (élő úton kb. 43 ms) meg kell érkeznie, különben a feldolgozó szál építi meg. Az idő letelte csak
            // tartalék: a naplósorok, és az álló láncban maradt példányok felszabadítása.
            // Ha az EQ kérése most nem volt kiszolgálható, 5 ms múlva újra; álló hangszálnál ez nem oldódik meg, ezért csak párszor
            eqTries = eqDone ? 0 : eqTries + 1;
            const int restMs = eqTries > 0 && eqTries <= 20 ? 5 : (tick_ || !work_.ok()) ? 15 : workerIdleMs_;
            // Az első kérés azonnal sorra kerül, a rá kWorkerMergeMs-on belül jövők egy körbe esnek: gyors húzásnál nem épül minden
            // köztes állásra külön szűrő
            if (workerRunning_ && work_.wait(restMs) && workerRunning_)
                std::this_thread::sleep_until(roundStart + std::chrono::milliseconds(kWorkerMergeMs));
        }
    }

    // A segédszál-mérőknek tovább kell élniük, mint a monoBass_ és az irStage_ (fordított destruktor-sorrend)
    // K1, U5: modulonként külön (load::kHelperSubFir / kHelperMixFir / kHelperConvolver); írja: az adott modul
    // Convlevel szálai és a hangszál; olvassa: figyelő szál
    std::array<load::HelperCpuCounters, load::kHelperModules> helperCpuCounters_{};
    load::AtomicCounter convHelperStops_;       // T4 (konvolver): írja: hangszál (ZitaInstance átmenetkor); olvassa: figyelő szál

    // valós idejű állapot
    magic::MagicTouch magic_;
    ee::Equalizer eq_;
    ee::Loudness loudness_;
    ee::BassEnhancer bass_;
    harm::Harmonics harm_;   // Felharmonikusok: a Bass Enhancer után
    dynamics::Dynamics comp_;   // Kompresszor: a Felharmonikusok után, a Stereo Tools előtt
    std::atomic<bool> compOn_{false}, newTrack_{false};
    ee::StereoTools stereoTools_;
    mono::MonoBass monoBass_;
    phase::PhaseSmooth phaseSmooth_;   // közös fázissimítás (S10-M1): a mélyvágás után, az EQ előtt
    agc::Autogain autogain_;
    // Az EQ FIR/FFT-késleltetése + blokk: a lejátszó 16-os rangján 98 304 minta (+ a decramp túlmintavételezője) + 8192
    abcmp::AbCompare abEq_{ size_t{1} << 17 };
    abcmp::AbCompare abLoud_{ size_t{1} << 18 };   // a Loudness FFT-késleltetése (legfeljebb 65 536 minta) + blokk
    abcmp::AbCompare abConv_, abBass_, abHarm_, abStereoTools_;
    abcmp::AbCompare abComp_{abcmp::kRing, 30000.0};
    abcmp::AbCompare abMono_{ size_t{1} << 16 };   // a mono FIR-késleltetése (384 kHz-en kb. 30 000 minta) + blokk
    // A mélyvágás FIR-késleltetése (S2, BW4: 384 kHz-en 10 Hz: 201 600 + 512 = 202 112 minta) + a 8192-es blokk
    static constexpr size_t kAbSubRing = size_t{1} << 18;
    static constexpr size_t kMaxSubFirLatency =
        static_cast<size_t>(mono::kSubFirHalfPerHz * audioopt::kMaxDspRate / kSubsonicMinHz) + 1 + 512;   // ceil-re felfelé + a legnagyobb FIR-blokk (mono::firBlock felső korlátja)
    static_assert(kMaxSubFirLatency + kChunk <= kAbSubRing,
                  "a mélyvágás legnagyobb FIR-késleltetése és a blokk nem fér az A/B-gyűrűbe (abSub_)");
    abcmp::AbCompare abSub_{ kAbSubRing };
    ee::Crossfeed crossfeed_;
    ee::Limiter limiter_;
    outstage::OutStage outStage_;
    ParamData current_;
    ParamData pending_;                 // le-fel úsztatott váltásnál a leúsztatás végén lép életbe
    uint32_t pendingOv_ = 0;            // a pending_ lefelé léptetett moduljai (liveq::Override)
    ParamData saved_;                   // a legutóbb kapott (mentett) beállítás, az élő korlát előtt
    enum class Fade { None, Out, In };
    change::ChangeHost change_;   // a „Mit változtat?” kép mérőpárja
    Fade fade_ = Fade::None;
    float fadeSamples_ = 240.0f;        // 5 ms (a mintavételi frekvenciából számolva)
    size_t fadeLen_ = 240, fadePos_ = 240;   // úsztatás hossza mintában; pillanatnyi erősítés = fadePos_ / fadeLen_
    size_t sinceSwitch_ = 0;
    // Felfutás láncos profil betöltése után (applySoftStart): az erősítés softPos_ / softLen_, a végén nincs szorzás
    size_t softLen_ = 48000, softPos_ = 48000;
    size_t softWaitLeft_ = 0;           // ennyi mintát várhat még a készülő szűrőre
    bool softPending_ = false;          // a folyamatban lévő leúsztatás végén felfutás indul
    uint32_t loadSeen_ = 0;             // a legutóbb kapott betöltés-számláló (kProfileLoadMask)
    bool loadSeenValid_ = false;        // az első beállítás csak rögzít
    bool eqWasReset_ = false;           // a legutóbbi váltásnál újraindult-e az EQ (üres késleltető vonal)
    bool loudnessWasReset_ = false;     // a legutóbbi váltásnál újraindult-e a Loudness
    bool harmWasReset_ = false;         // a legutóbbi váltásnál újraindult-e a Felharmonikusok
    bool limWasReset_ = false;          // a legutóbbi váltásnál üresen indult-e a Limiter
    Glide preamp_;                      // az EQ előerősítése
    static constexpr double kMagicFadeMs = 30.0;
    static constexpr double kMagicWarmMs = 100.0;   // induláskor a burkolói (2–40 ms) ennyi idő alatt állnak be; addig a bemenet szól
    uint32_t magicWarm_ = 0;
    Glide magicMix_{ 0.0f };            // Magic Touch: 0 = a bemenet szól, 1 = a feldolgozott jel
    ConvGains convWant_;                    // a beállítás szerinti szintek
    ConvGains convUse_;                     // a szóló szűrő szintjei (szűrőváltáskor az új szűrővel együtt frissülnek)
    ConvBuild convBuilt_;                   // miből készült a szóló példány (csak a hangszál)
    uint64_t irSeen_ = 0;                   // a legutóbbi process végén betöltött szűrő: az azóta adott beállítás legalább ilyen friss
    bool irSeenValid_ = false;              // volt-e már process
    bool rawPlaying_ = false;               // bekapcsolt konvolvernél a legutóbbi blokk szűrő nélkül (nyersen) szólt
    std::atomic<bool> irEmpty_{true};
    std::atomic<uint64_t> convGaveUp_{0};   // irVersion + 1, ha abból a szűrőből a legutóbbi építés nem sikerült; 0: nincs ilyen
    std::atomic<uint64_t> convActiveIr_{0}; // a futó példány szűrője (irVersion + 1; 0: nincs példány); írja: a hangszál
    float outGainCur_ = 1.0f;           // a kimeneti hangerő pillanatnyi értéke (setOutputGain)
    float outGainTo_ = 1.0f, outGainStep_ = 0.0f;   // a folyó úszás célja és mintánkénti lépése
    // Kimeneti fokozat (több kimenet): a limiter előtti szorzó, és keresztváltóban az utaknak átadott beállítás
    float postCur_ = 1.0f, postTo_ = 1.0f, postStep_ = 0.0f;
    uint32_t postLeft_ = 0;
    std::atomic<bool> stageOutside_{false};   // írja: a hangszál; a mérő más szálról olvassa
    std::atomic<float> stageGr_{0.0f};
    ParamData stageParams_{};
    uint32_t stageEpoch_ = 0, stageFlushes_ = 0;
    // Ürítés és rátaváltás után a konvolver régi példánya nem szól. A valós idejű szál írja; a háttérszál olvassa
    std::atomic<bool> convHold_{false};
    std::atomic<bool> convFailForTest_{false};
    uint32_t convRate_ = 0;             // az irStage_.active kernelének mintavétele (csak a valós idejű szál)
    std::vector<float> aL_, aR_, bL_, bR_, dryL_, dryR_;
    Stage irStage_;

    // megosztott
    std::atomic<float> outGainTarget_{1.0f};
    std::atomic<uint32_t> activeOv_{0};         // a futó beállítás lefelé léptetett moduljai (activeLiveOverrides)
    std::atomic<bool> phaseSmoothBlocked_{false};   // S10 zár: zóna módban a fázissimítás a fő láncban sem fut
    std::atomic<bool> liveCap_{false};          // élő úti lánc: a ParamData::liveCapMs korlátja hat (setLiveCap)
    std::atomic<bool> lowPower_{false};         // Raspberry Pi (setLiveCap)
    std::atomic<uint32_t> liveCapGen_{0};       // setLiveCap változásainak számlálója (a process() ebből látja)
    uint32_t appliedCapGen_ = 0;                // csak a valós idejű szál
    std::atomic<int> deviceDitherBits_{0};      // 0 = ismeretlen / lebegőpontos, 16 vagy 24 (H4/a)
    std::atomic<uint32_t> deviceBitsGen_{0};    // setDeviceDitherBits változásainak számlálója
    uint32_t appliedDeviceBitsGen_ = 0;         // csak a valós idejű szál
    std::atomic<bool> inputModified_{false};    // a jel a lánc előtt már módosult (H4/b)
    std::atomic<bool> playerRank_{false};       // lejátszó lánca: az EQ-rang a setPlayerEqRank szerint
    std::atomic<bool> flushReq_{false};         // requestFlush: a következő process() üríti a láncot
    std::atomic<uint32_t> convRebuild_{0};      // ürítéskor nő: a háttérszál üres konvolver-példányt épít
    std::atomic<size_t> firLatMix_{0};       // a mono-keverés FIR-késleltetése (a mélyvágásé képlet: mono::subsonicFirLatency)
    std::atomic<uint32_t> sampleRate_{48000};
    bool dspBypass_ = false;                    // csak a valós idejű szál olvassa (a mintavétel leállított láncnál változik)
    std::atomic<bool> dspBypassFlag_{false};
    std::atomic<uint32_t> quantum_{0};          // a tartós hívásméret (trackCallSize): erre épül a konvolver
    std::atomic<double> irDelaySec_{0.0};       // a betöltött IR fő csúcsának ideje (submitIr)
    std::atomic<uint32_t> convLatency_{0};      // a futó konvolver-példány késleltetése (írja: a valós idejű szál)
    // Késleltetés- és mono-pillanatkép: a hangszál írja (publishLatencyRT), bármely szál olvassa (zár nélkül)
    std::atomic<size_t> latStereoTools_{0}, latLim_{0}, latEq_{0}, latLoud_{0}, latSub_{0}, latHarm_{0}, latMono_{0};
    std::atomic<bool> latConvOn_{false}, latConvWet_{false};
    std::atomic<float> latChDelayMs_{0.0f};
    std::atomic<int32_t> monoSubHz_{0}, monoSubMode_{0}, monoMixMode_{0}, monoMixActive_{0}, monoSubActive_{0};
    std::atomic<bool> monoOn_{false};
    uint32_t callSize_ = 0;                     // a legutóbbi process() hívás mérete (csak a valós idejű szál)
    uint64_t callRun_ = 0;                      // ennyi minta jött egyfolytában ekkora hívásokkal (csak a valós idejű szál)
    bool callFresh_ = true;                     // a következő hívás mérete azonnal a tartós méret (csak a valós idejű szál)
    std::atomic<uint64_t> callSizeLast_{0};     // a legutóbbi változás: régi méret << 32 | új méret
    load::AtomicCounter callSizeChanges_;       // írja: a valós idejű szál; olvassa: bármelyik
    ParamBlock workerParams_;

    mutable std::mutex irMutex_;
    IrData ir_;
    std::atomic<uint64_t> irVersion_{0};

    std::atomic<bool> workerRunning_{false};
    std::atomic<bool> workerIdle_{true};
    uint64_t loggedEqGuardTrips_ = 0;   // csak a háttérszál: az EQ-őr eddig naplózott eseteinek száma
    std::chrono::steady_clock::time_point lastEqGuardLog_{};   // csak a háttérszál: az utolsó EQ-őr naplósor ideje
    bool eqGuardLogged_ = false;        // csak a háttérszál: volt-e már EQ-őr naplósor
    uint64_t loggedLoudGuardTrips_ = 0;   // csak a háttérszál: a Loudness-őr eddig naplózott eseteinek száma (0: még nincs sor)
    std::chrono::steady_clock::time_point lastLoudGuardLog_{};   // csak a háttérszál: az utolsó Loudness-őr naplósor ideje
    std::atomic<uint64_t> inputNonFinite_{0};   // a bemeneten nullára cserélt NaN / végtelen minták (valós idejű szál írja)
    uint64_t loggedInputNonFinite_ = 0;  // csak a háttérszál: ebből eddig naplózva
    std::chrono::steady_clock::time_point lastInputNonFiniteLog_{};   // csak a háttérszál
    bool inputNonFiniteLogged_ = false;  // csak a háttérszál
    std::atomic<uint32_t> workerSeenSeq_{0};
    std::atomic<uint64_t> workerSeenIr_{0};
    std::atomic<uint32_t> workerSeenQuantum_{0};
    std::atomic<bool> convFailed_{false};       // T4 reteszelt jelző (konvolver): írja: hangszál / háttérszál; olvassa: figyelő szál
    std::function<void()> tick_;
    static constexpr int kWorkerIdleMs = 500;       // jelzés nélkül ennyi időnként néz körül a háttérszál
    static constexpr int kWorkerMergeMs = 5;        // két köre között legalább ennyi idő telik el
    WorkSignal work_;                               // a háttérszál ébresztője
    std::atomic<uint32_t> workerSeenRate_{0}, workerSeenRebuild_{0};
    std::atomic<uint64_t> workerRounds_{0};
    size_t magicDue_ = 0;                           // hangszál: ennyi minta szólt a Magic Touch legutóbbi jelzése óta
    int workerIdleMs_ = kWorkerIdleMs;              // csak a teszt írja át (setWorkerSignalForTest)
    bool dropSignals_ = false;
    std::thread worker_;
};

} // namespace ee_analyzer
