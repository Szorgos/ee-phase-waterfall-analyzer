#pragma once
/**
 * @file video_link_win.hpp
 * @brief Videó Windowson, motoroldal: mennyit késik a hang a lejátszó után. A számok a közös memórián jutnak az ablakhoz
 *        (common/video_delay.hpp), a kép ehhez igazodik.
 *
 * Két út van:
 *  - Equalizer APO: a lánc a hangszolgáltatásban fut, és a késését nem jelenti. A beállításokból számoljuk, ugyanazokkal a
 *    képletekkel, amelyekkel a lánc is dolgozik (live_quality.hpp); a teszt a valódi lánccal veti össze.
 *  - „Minden hang” híd: a pufferek középértéke, a motorban futó lánc mért késése és a kimenet pufferei.
 *
 * Windows-fejléc nem kell hozzá, így a számítás minden gépen tesztelhető.
 */
#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "ee_dsp.hpp"
#include "live_quality.hpp"
#include "param_block.hpp"
#include "pw_latency_policy.hpp"

namespace ee_analyzer::win {

/** A Windows hangmotorja 10 ms-os blokkokkal hívja a feldolgozókat; ekkora blokkhoz készül a pluginban a konvolver. */
inline uint32_t apoBlock(uint32_t rate) { return std::max<uint32_t>(1, rate / 100); }

/**
 * A pluginban futó lánc várható késése. hasIr: van betöltött impulzusválasz; irDelaySec: annak saját késése
 * (AetherChain::irDelaySeconds); fir: liveq::firLatencyFor(rate) (drága, rátánként egyszer kell kiszámolni).
 */
inline double pluginChainDelayMs(ParamData d, uint32_t rate, const liveq::FirLatency& fir, bool hasIr, double irDelaySec) {
    if (rate == 0 || rate > audioopt::kMaxDspRate) return 0.0;   // fölötte a lánc átenged
    sanitizeParams(d);
    const bool conv = d.has(kFlagConvolver) && hasIr;
    pw_latency::Inputs in;
    in.dspRate = rate;
    in.dspSamples = liveq::chainLatency(d, rate, fir) + (conv ? ee::ZitaInstance::latencyFor(apoBlock(rate)) : 0);
    if (conv) in.irMs = 1000.0 * irDelaySec;
    if (d.has(kFlagOutStage)) in.outputDelayMs = std::min(d.chDelayMs[0], d.chDelayMs[1]);
    return static_cast<double>(pw_latency::ownLatency(in).ns) / 1e6;
}

/** A híd útjának késése; a pillanatnyi töltöttség fűrészfoga helyett az átlaga számít (pw_latency::BridgeAverage). */
class BridgeDelay {
public:
    /** Egy leolvasás a futó, előtöltött hídról (kb. 50 ms-onként); epoch: az alul- és túlcsordulások száma. */
    void sample(double bridgeMs, uint64_t epoch) { avg_.add(bridgeMs, epoch); }
    /** dspMs: a motorban futó lánc késése az impulzusválaszéval együtt; outMs: a kimenet pufferei. */
    double ms(double dspMs, double outMs) const { return avg_.ms() + dspMs + outMs; }
    /** Van-e már elég leolvasás. */
    bool known() const { return avg_.ms() > 0.0; }

private:
    pw_latency::BridgeAverage avg_;
};

} // namespace ee_analyzer::win
