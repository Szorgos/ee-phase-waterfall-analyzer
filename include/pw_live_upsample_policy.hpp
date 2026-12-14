#pragma once
/**
 * @file pw_live_upsample_policy.hpp
 * @brief PipeWire saját motoros rendszerhang-felmintavételezés ráta-invariáns őrzője és biztonsági politikája.
 *
 * PipeWire-független, determinisztikus szabályok és állapotgép (#51, #52):
 *  - A szétválasztott (saját motoros) mód kizárólag érvényes, nem saját aqulify*, nem dummy/auto_null fizikai
 *    kimeneti céllal indulhat (visszacsatolási hurok kizárása).
 *  - A lejátszási sebesség- és hangmagasság-invariáns:
 *        (playbackRate / captureRate) * (bridgeSrc / bridgeDst) == 1.0
 *    csak akkor teljesül, ha captureRate == bridgeSrc és playbackRate == bridgeDst.
 *    Ha a PipeWire-gráf (vagy egy csak 48 kHz-et tudó hardver, pl. Intel sof-hda-dsp) miatt a captureRate,
 *    a playbackRate vagy a hardveres driver-órajel (driverClockRate) eltér a kért pártól, az őrző tisztán
 *    visszalép közvetlen módba és blokkolja az ismételt hibás próbálkozást (ping-pong védelem), amíg a
 *    kimeneti eszköz, a mintavételi mód vagy a kért rátapár nem változik.
 */
#include <algorithm>
#include <cstdint>
#include <string>

#include "pw_reconnect_policy.hpp"
#include "rt_load_stats.hpp"

namespace ee_analyzer::pw_live_ups {

inline constexpr int kGuardCheckIntervalMs = 200;
inline constexpr int kSettleGraceMs = 1500;       // indulás utáni türelmi ablak a driver-órajel beállásáig
inline constexpr int kMismatchConfirmMs = 350;    // stream formátum-eltérés megerősítése (callback-sorrend ellen)
// Végső védőháló (túlterhelés-terv 4.5): a híd csak SÚLYOS, tartós akadozásnál lép vissza magától. Egy mérőszelet
// (kSafetySliceMs) súlyos, ha a hangnak legalább a fele hiányzott belőle, miközben volt bemenet; a visszalépéshez
// kSafetyHoldMs ideig egymást követő súlyos szeletek kellenek. Közepes túlterhelésre a tanácsadó javaslata jön.
inline constexpr int kSafetySliceMs = 1000;
inline constexpr int kSafetyHoldMs = 5000;
inline constexpr double kSafetyMissingRatio = 0.5;
// Bemeneti szünet (#118): ennyi ideig nem érkezett bemenet a capture streamen (pl. a forrás szünetel, „corked”).
// Hosszabb a leghosszabb szokásos capture-kvantumnál (8192 keret 48 kHz-en = 171 ms), így futó forrásnál nem jelez.
inline constexpr int kInputGapMs = 300;

/**
 * Egy PipeWire hangfolyam node.latency nevezőjének meghatározása: szétválasztott módban a capture és a playback
 * külön mintavételen fut, ezért a nevezőnek a saját stream mintavételéhez kell igazodnia (különben pl. 128/96000
 * kerülne a 44,1 kHz-es bemenetre, ami csak ~58 minta).
 */
inline uint32_t computeStreamLatencyRate(bool decoupled, bool isCapture,
                                         uint32_t captureRate, uint32_t playbackRate,
                                         uint32_t bridgeSrc, uint32_t bridgeDst,
                                         uint32_t fallbackRate) {
    if (decoupled) {
        const uint32_t r = isCapture ? (bridgeSrc > 0 ? bridgeSrc : captureRate)
                                     : (bridgeDst > 0 ? bridgeDst : playbackRate);
        if (r > 0) return r;
    } else {
        // Közvetlen módban a capture és a playback közös link-group-ban fut a playback/DAC órajelén,
        // ezért szétválasztott módból való visszatéréskor sem szabad az elavult captureRate-et örökölni.
        const uint32_t r = playbackRate > 0 ? playbackRate : captureRate;
        if (r > 0) return r;
    }
    return fallbackRate > 0 ? fallbackRate : 48000u;
}

/** Közvetlen módban eltér-e egymástól a capture és a playback mintavétele (0,5x/2x másolás tiltása). */
inline bool directModeRatesMismatch(bool liveUpsActive, uint32_t captureRate, uint32_t playbackRate) {
    return !liveUpsActive && captureRate > 0 && playbackRate > 0 && captureRate != playbackRate;
}

/** Valódi külső fizikai kimeneti eszköz-e (üres, saját aqulify* vagy dummy/auto_null elutasítva). */
inline bool hasValidPhysicalTarget(const std::string& target, const std::string& sinkName = "aqulify_sink") {
    return !target.empty() &&
           !pw_reconnect::isOwnAqulifyNode(target, sinkName) &&
           !pw_reconnect::isDummyOrNullSink(target);
}

/**
 * Szétválasztott (link-group nélküli, node.dont-reconnect=true) playback stream létrehozásának feltétele:
 * kizárólag aktív kérésnél, érvényes dstRate > 0, elérhető PipeWire Dummy-Driver és validált külső fizikai cél
 * esetén (visszacsatolás- és elakadás-védelem).
 */
inline bool canUseDecoupledPlayback(bool enable, uint32_t dstRate, const std::string& target,
                                    const std::string& sinkName = "aqulify_sink",
                                    bool hasDummyDriver = true) {
    return enable && dstRate > 0 && hasDummyDriver && hasValidPhysicalTarget(target, sinkName);
}

/**
 * Kimenetváltás szétválasztott módban (node.dont-reconnect=true): ha a kívánt fizikai cél eltér attól,
 * amelyre a jelenlegi playback stream épült, a streamet az új céllal újra kell építeni.
 */
inline bool needsPlaybackRebuildForTarget(bool decoupledActive, const std::string& appliedTarget,
                                          const std::string& wantedTarget) {
    return decoupledActive && !wantedTarget.empty() && appliedTarget != wantedTarget;
}

/**
 * Valós idejű ráta-invariáns: a híd csak akkor dolgozhat, ha a capture stream tényleges rátája megegyezik
 * a híd bemeneti rátájával, és a playback stream tényleges rátája megegyezik a híd kimeneti rátájával.
 */
inline bool ratesMatchBridge(uint32_t captureRate, uint32_t playbackRate, uint32_t bridgeSrc, uint32_t bridgeDst) {
    return bridgeSrc > 0 && bridgeDst > bridgeSrc &&
           captureRate == bridgeSrc && playbackRate == bridgeDst;
}

/** Tényleges lejátszási sebesség- és hangmagasság-arány (ideálisan pontosan 1.0). */
inline double effectiveSpeedRatio(uint32_t captureRate, uint32_t playbackRate, uint32_t bridgeSrc, uint32_t bridgeDst) {
    if (captureRate == 0 || playbackRate == 0 || bridgeSrc == 0 || bridgeDst == 0) return 1.0;
    return (static_cast<double>(playbackRate) / static_cast<double>(captureRate)) *
           (static_cast<double>(bridgeSrc) / static_cast<double>(bridgeDst));
}

/** Ping-pong elleni kulcs: az őrző az adott (kimenet, forrás->cél, rateMode) négyesre lépett vissza. */
struct FallbackKey {
    std::string target;
    uint32_t srcRate = 0;
    uint32_t dstRate = 0;
    int rateMode = 0;

    bool valid() const { return srcRate > 0 && dstRate > 0; }
    bool operator==(const FallbackKey& o) const {
        return target == o.target && srcRate == o.srcRate && dstRate == o.dstRate && rateMode == o.rateMode;
    }
    bool operator!=(const FallbackKey& o) const { return !(*this == o); }
};

enum class GuardVerdict {
    Ok,                        // a capture, playback és hardver-órajel összhangban van a híddal
    WaitSettle,                // még a beállási vagy megerősítési ablakon belül vagyunk
    FallbackCaptureMismatch,   // a capture stream rátája eltér a híd srcRate-jétől (pl. 96 kHz 48 helyett -> 0,5x lenne)
    FallbackPlaybackMismatch,  // a playback stream formátum-rátája eltér a híd dstRate-jétől
    FallbackDacRateMismatch,   // a fizikai DAC / driver tényleges órajele nem váltott dstRate-re (pl. 48 kHz-es kártya)
    FallbackMissingDummyDriver,// nincs Dummy-Driver a PipeWire-ben (nem váltható le külön órajel-szigetre a capture)
    FallbackBridgeStarvation   // végső védőháló: a híd súlyosan és tartósan akadozik (a hang legalább fele hiányzik 5 s-ig)
};

/**
 * Súlyos-e egy mérőszelet (védőháló, terv 4.5): volt bemenet, és a hang legalább kSafetyMissingRatio része hiányzott.
 * A feltétel a T2 tüneté (rt_load_stats.hpp): csak a feldolgozás miatt hiányzó kimeneti keret (lagUnderrunFrames:
 * alulcsordulás, miközben a bemeneten várt keret) és a feldolgozás miatt eldobott bemeneti keret (inputOverrunFrames)
 * számít, a forrás szünete miatt kiürülő híd nem. A kettő ugyanannak a kiesésnek a két oldala (teljes éhezésnél
 * mindkettő 100 %), ezért a nagyobbik számít, nem az összegük.
 */
inline bool safetySliceSevere(int64_t sliceMs, const load::SymptomDelta& d, uint32_t bridgeSrc, uint32_t bridgeDst) {
    if (sliceMs <= 0 || d.inFrames == 0) return false;
    const double lagMs = load::framesToMs(d.lagUnderrunFrames, bridgeDst);
    const double dropMs = load::framesToMs(d.inputOverrunFrames, bridgeSrc);
    return std::max(lagMs, dropMs) >= kSafetyMissingRatio * static_cast<double>(sliceMs);
}

/** A felület (gui_integrated_system.html) és a diagnosztika által értelmezett nyelvfüggetlen ok-kód. */
inline const char* verdictReasonCode(GuardVerdict v) {
    switch (v) {
        case GuardVerdict::FallbackCaptureMismatch:
        case GuardVerdict::FallbackPlaybackMismatch:
        case GuardVerdict::FallbackMissingDummyDriver:
        case GuardVerdict::FallbackBridgeStarvation:
            return "rate_mismatch";
        case GuardVerdict::FallbackDacRateMismatch:
            return "dac_unsupported";
        default:
            return "";
    }
}

/** Magyar naplómagyarázat a visszalépés műszaki okáról. */
inline const char* verdictDetailHu(GuardVerdict v) {
    switch (v) {
        case GuardVerdict::FallbackCaptureMismatch:
            return "a bemeneti stream (aqulify_sink) nem maradt a forrás mintavételén";
        case GuardVerdict::FallbackPlaybackMismatch:
            return "a kimeneti stream nem a célmintavételen nyílt meg";
        case GuardVerdict::FallbackDacRateMismatch:
            return "a hangkártya tényleges órajele nem váltott a célmintavételre";
        case GuardVerdict::FallbackMissingDummyDriver:
            return "nincs Dummy-Driver a PipeWire-ben";
        case GuardVerdict::FallbackBridgeStarvation:
            return "végső védőháló: a felmintavételező híd súlyosan és tartósan akadozott";
        default:
            return "";
    }
}

/**
 * Ráta-invariáns őrző állapotgép (PipeWire fő hurok szálán használható; időbélyeggel determinisztikusan tesztelhető).
 */
class RateInvariantGuard {
public:
    void resetSession(int64_t nowMs, uint32_t bridgeSrc, uint32_t bridgeDst) {
        active_ = (bridgeSrc > 0 && bridgeDst > bridgeSrc);
        bridgeSrc_ = bridgeSrc;
        bridgeDst_ = bridgeDst;
        startedMs_ = nowMs;
        mismatchSinceMs_ = 0;
        resetSafetyWindow();
        lastVerdict_ = GuardVerdict::Ok;
    }

    void stopSession() {
        active_ = false;
        bridgeSrc_ = 0;
        bridgeDst_ = 0;
        startedMs_ = 0;
        mismatchSinceMs_ = 0;
        resetSafetyWindow();
    }

    void blockKey(const FallbackKey& key, const std::string& reason, GuardVerdict verdict) {
        blockedKey_ = key;
        hasBlocked_ = key.valid();
        blockedVerdict_ = verdict;
        lastReason_ = reason;
        lastVerdict_ = verdict;
    }

    void setTransientReason(const std::string& reason) {
        lastReason_ = reason;
    }

    void clearBlocked() {
        hasBlocked_ = false;
        blockedKey_ = FallbackKey{};
        blockedVerdict_ = GuardVerdict::Ok;
        lastReason_.clear();
        lastVerdict_ = GuardVerdict::Ok;
    }

    /** Kimenetváltáskor (pl. laptop hangszóró -> USB DAC) törli az előző eszközre rögzített tiltást. */
    void onTargetChanged(const std::string& newTarget) {
        if (hasBlocked_ && blockedKey_.target != newTarget) clearBlocked();
    }

    /** Mintavételi mód váltáskor (pl. system -> follow) törli az előző módhoz tartozó tiltást. */
    void onRateModeChanged(int newRateMode) {
        if (hasBlocked_ && blockedKey_.rateMode != newRateMode) clearBlocked();
    }

    /**
     * A külső forrás munkamenete véget ért (nincs forrás, a felmintavételezés kikapcsolását kérték). A tartós
     * alul-/túlcsordulás miatti tiltás (#118) a következő forrásnál újrapróbálható, mert annak oka (pl. egy átmeneti
     * akadás) nem a kimeneti eszköz tulajdonsága. A ráta-eltérés és a DAC-korlát miatti tiltás marad (az az eszközé).
     * Visszaadja, hogy feloldott-e tiltást.
     */
    bool onSourceSessionEnded() {
        if (!safetyOff()) return false;
        clearBlocked();
        return true;
    }

    /**
     * A védőháló kapcsolta-e ki a felmintavételezést (és a tiltás még él): a felület ebből tudja, hogy a valódi ok
     * az akadozás (`liveUpsample.safetyOff`), nem a mintavétel eltérése; a régi `reason` mező értéke marad (M5).
     */
    bool safetyOff() const { return hasBlocked_ && blockedVerdict_ == GuardVerdict::FallbackBridgeStarvation; }

    /**
     * „Újrapróbálás” (live_upsample_retry): a védőháló tiltásának feloldása a futó forrásmunkameneten belül. Csak a
     * védőháló tiltását oldja fel: a ráta-eltérés és a DAC-korlát miatti tiltás marad (az az eszköz tulajdonsága, az
     * újrapróbálás csak ping-pongot okozna). Visszaadja, hogy feloldott-e tiltást.
     */
    bool retryAfterSafetyOff() {
        if (!safetyOff()) return false;
        clearBlocked();
        return true;
    }

    /**
     * Bemeneti szünet: a munkamenet kezdete (vagy az utolsó bemenet) óta legalább kInputGapMs ideje nem jött bemenet.
     * lastInputMs: a capture stream utolsó, a hídba tolt bemenetének ideje (0: még nem jött).
     */
    bool inputIdle(int64_t nowMs, int64_t lastInputMs) const {
        if (!active_) return false;
        const int64_t ref = std::max(lastInputMs, startedMs_);
        return nowMs - ref >= kInputGapMs;
    }

    bool isBlocked(const FallbackKey& key) const {
        return hasBlocked_ && key.valid() && blockedKey_ == key;
    }

    const std::string& lastReason() const { return lastReason_; }
    GuardVerdict lastVerdict() const { return lastVerdict_; }
    bool active() const { return active_; }
    uint32_t bridgeSrc() const { return bridgeSrc_; }
    uint32_t bridgeDst() const { return bridgeDst_; }

    /**
     * Az aktív szétválasztott munkamenet értékelése.
     * - captureRate: a capture stream (aqulify_sink) SPA_PARAM_Format mintavétele (0: még ismeretlen)
     * - playbackRate: a playback stream (aqulify_sink_output) SPA_PARAM_Format mintavétele (0: még ismeretlen)
     * - driverClockRate: a playback stream pw_stream_get_time_n valódi driver-órajele (0: még nem érkezett)
     * - playbackStreaming: PW_STREAM_STATE_STREAMING állapotban van-e a playback stream
     * - captureDriverClockRate: a capture stream (Dummy-Driver) pw_stream_get_time_n órajele (0: még nem érkezett)
     * - bridgeLoss: a híd halmozott tünetszámlálói (LiveUpsampleBridge::loadCountersSnapshot()); a védőháló ezekből
     *   számolja a hiányzó hang arányát (safetySliceSevere)
     * - inputIdle: bemeneti szünet (inputIdle()); ilyenkor a kiürülő híd nem túlterhelés, a sorozat nem számít (#118)
     */
    GuardVerdict evaluate(int64_t nowMs,
                          uint32_t captureRate,
                          uint32_t playbackRate,
                          uint32_t driverClockRate,
                          bool playbackStreaming,
                          bool hasDummyDriver = true,
                          uint32_t captureDriverClockRate = 0,
                          const load::BridgeCountersSnapshot& bridgeLoss = {},
                          bool inputIdle = false) {
        if (!active_) return GuardVerdict::Ok;
        if (!hasDummyDriver) return GuardVerdict::FallbackMissingDummyDriver;

        const bool captureClockOk = (captureDriverClockRate == 0 || captureDriverClockRate == bridgeSrc_);
        const bool streamRatesOk = (captureRate == bridgeSrc_) && (playbackRate == bridgeDst_) && captureClockOk;
        const bool dacClockOk = (driverClockRate == 0 || driverClockRate == bridgeDst_);

        if (streamRatesOk && dacClockOk) {
            mismatchSinceMs_ = 0;
            // Beállás után a végső védőháló figyel (terv 4.5): a mérés kSafetySliceMs hosszú szeletekben megy, és csak
            // kSafetyHoldMs ideig egymást követő SÚLYOS szeletek után lépünk vissza. Egy nem súlyos szelet a sorozatot
            // nullázza, így az egyszeri vagy közepes akadozás nem kapcsol ki (arra a tanácsadó javaslata jön).
            // Bemeneti szünetben (a forrás szünetel) a kiürülő híd nem akadás: a mérés ilyenkor alaphelyzetbe áll.
            if (playbackStreaming && !inputIdle && nowMs - startedMs_ >= kSettleGraceMs) {
                if (!sliceOpen_) {
                    sliceOpen_ = true;
                    sliceStartMs_ = nowMs;
                    sliceBase_ = bridgeLoss;
                } else if (nowMs - sliceStartMs_ >= kSafetySliceMs) {
                    const int64_t sliceMs = nowMs - sliceStartMs_;
                    load::SymptomDelta d;
                    d.lagUnderrunFrames = load::counterDelta(sliceBase_.lagUnderrunFrames, bridgeLoss.lagUnderrunFrames);
                    d.inputOverrunFrames = load::counterDelta(sliceBase_.inputOverrunFrames, bridgeLoss.inputOverrunFrames);
                    d.inFrames = load::counterDelta(sliceBase_.inFrames, bridgeLoss.inFrames);
                    severeMs_ = safetySliceSevere(sliceMs, d, bridgeSrc_, bridgeDst_) ? severeMs_ + sliceMs : 0;
                    sliceStartMs_ = nowMs;
                    sliceBase_ = bridgeLoss;
                    if (severeMs_ >= kSafetyHoldMs) return GuardVerdict::FallbackBridgeStarvation;
                }
            } else {
                resetSafetyWindow();
            }
            return GuardVerdict::Ok;
        }

        // Ha a kimeneti stream már fut és mindkét stream-formátum ismert, de eltér a hídétól (pl. capture 96 kHz-re
        // váltott 48 kHz helyett -> #52 0,5x lassulás), rövid megerősítés után azonnal visszalépünk.
        if (playbackStreaming && captureRate > 0 && playbackRate > 0 && !streamRatesOk) {
            if (mismatchSinceMs_ == 0) mismatchSinceMs_ = nowMs;
            if (nowMs - mismatchSinceMs_ >= kMismatchConfirmMs) {
                return (captureRate != bridgeSrc_ || !captureClockOk)
                           ? GuardVerdict::FallbackCaptureMismatch
                           : GuardVerdict::FallbackPlaybackMismatch;
            }
            return GuardVerdict::WaitSettle;
        }

        // Induláskori beállási ablak (pl. a playback még csatlakozik, vagy a driver-órajel épp vált)
        if (nowMs - startedMs_ < kSettleGraceMs) {
            return GuardVerdict::WaitSettle;
        }

        if (captureRate != bridgeSrc_ || !captureClockOk) return GuardVerdict::FallbackCaptureMismatch;
        if (playbackRate != bridgeDst_) return GuardVerdict::FallbackPlaybackMismatch;
        if (driverClockRate > 0 && driverClockRate != bridgeDst_) return GuardVerdict::FallbackDacRateMismatch;
        return GuardVerdict::Ok;
    }

private:
    void resetSafetyWindow() {
        sliceOpen_ = false;
        sliceStartMs_ = 0;
        sliceBase_ = load::BridgeCountersSnapshot{};
        severeMs_ = 0;
    }

    bool active_ = false;
    uint32_t bridgeSrc_ = 0;
    uint32_t bridgeDst_ = 0;
    int64_t startedMs_ = 0;
    int64_t mismatchSinceMs_ = 0;
    bool sliceOpen_ = false;                    // védőháló: fut-e mérőszelet
    int64_t sliceStartMs_ = 0;                  // a futó szelet kezdete
    load::BridgeCountersSnapshot sliceBase_{};  // a híd számlálói a szelet kezdetén
    int64_t severeMs_ = 0;                      // az egymást követő súlyos szeletek összhossza
    bool hasBlocked_ = false;
    FallbackKey blockedKey_{};
    GuardVerdict blockedVerdict_ = GuardVerdict::Ok;   // a tiltás oka (a lastVerdict_ új munkamenetnél Ok-ra áll)
    std::string lastReason_;
    GuardVerdict lastVerdict_ = GuardVerdict::Ok;
};

} // namespace ee_analyzer::pw_live_ups
