#pragma once
/**
 * @file night_mode.hpp
 * @brief Éjszakai mód a filmekhez: a Kompresszor „Esti film” beállítása az élő láncon, a felhasználó beállítása fölött.
 *
 * Réteg, nem beállítás: a motorok a ParamGate-en át (room/measure_bypass.hpp) teszik az élő láncra, ezért a mentett
 * beállításba, a profilokba és a kliensek állapotába nem kerül, és a kikapcsolása után bitre a felhasználóé szól.
 *
 * Hangerővédelem: az „Esti film” 12 dB-t is emelhet, és egy hirtelen hangos rész a felfutás alatt átmenne. Ha a felhasználó
 * Limitere ki van kapcsolva, a mód bekapcsolja, a gyári értékekkel (küszöb -1 dB, erősítés nélkül): egy kikapcsolt Limiter
 * mentett értékei között kimeneti erősítés is lehet. A bekapcsolt Limiter marad, ahogy a felhasználó beállította.
 */
#include <algorithm>

#include "dynamics.hpp"
#include "param_block.hpp"

namespace ee_analyzer::night {

/** A gyári Limiter, a felhasználó túlmintavételezésével: az a fokozat (gyenge gépen a takarékos) része, a szintet nem érinti. */
inline void defaultLimiter(ParamData& p) {
    const ParamData def{};
    p.set(kFlagLimiter, true);
    p.limMode = def.limMode;
    p.limDither = def.limDither;
    p.limThresholdDb = def.limThresholdDb;
    p.limLookaheadMs = def.limLookaheadMs;
    p.limAttackMs = def.limAttackMs;
    p.limReleaseMs = def.limReleaseMs;
    p.limGainBoost = def.limGainBoost;
    p.limStereoLink = def.limStereoLink;
    p.limAlr = def.limAlr;
    p.limAlrAttackMs = def.limAlrAttackMs;
    p.limAlrReleaseMs = def.limAlrReleaseMs;
    p.limAlrKneeDb = def.limAlrKneeDb;
    p.limAlrKneeSmoothDb = def.limAlrKneeSmoothDb;
    p.limInputGainDb = def.limInputGainDb;
    p.limOutputGainDb = def.limOutputGainDb;
}

/** Az élő lánc a felhasználó beállításából, bekapcsolt éjszakai móddal. */
inline ParamData apply(const ParamData& user) {
    ParamData p = user;
    const dynamics::Params n = dynamics::makePreset(dynamics::Preset::NightMovie);
    p.set(kFlagInitialized, true);   // friss telepítésnél a film indulásakor nyíló Windows-plugin is ezt vegye át
    p.set(kFlagCompressor, true);
    p.compAmount = n.amountPct;
    p.compBands = n.bands;
    std::copy(n.xoverHz.begin(), n.xoverHz.end(), p.compXoverHz);
    p.compBandOn = 0;
    for (size_t b = 0; b < dynamics::kMaxBands; ++b) p.compBandOn |= n.bandEnabled[b] ? 1 << b : 0;
    std::copy(n.bandAmountPct.begin(), n.bandAmountPct.end(), p.compBandAmount);
    p.compAttackMs = n.attackMs;
    p.compReleaseMs = n.releaseMs;
    p.compMaxUpDb = n.maxUpDb;
    p.compMaxDownDb = n.maxDownDb;
    p.compNoiseFloorDb = n.noiseFloorDb;
    p.compSidechainHz = n.sidechainHpHz;
    p.compCompare = 0;   // különben az eredeti jel szólna
    if (!p.has(kFlagLimiter)) defaultLimiter(p);
    return p;
}

} // namespace ee_analyzer::night
