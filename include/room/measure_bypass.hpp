#pragma once
/**
 * @file measure_bypass.hpp
 * @brief A DSP-lánc mérési módjai (U1): mit kapcsol ki a szobamérés a lánc beállításában.
 *
 * Két szint van:
 *  - Full (korrekció nélküli mérés, a régi és alapértelmezett mód): az EQ, a konvolver, a hangszínező modulok, a
 *    Mono-keverés és a kimeneti fokozat ki, az előerősítés 0 dB, a mélyvágás ki. A keresztváltó és a limiter marad
 *    (a hangszórók védelme).
 *  - Verify (ellenőrző mérés, "verify": true): ugyanaz kapcsol ki, mint a Full módban, a korrekció kivételével: a
 *    hangszínező modulok (crossfeed, Bass Enhancer, Magic Touch, Loudness, Stereo Tools, Autogain), a Mono-keverés
 *    és a mélyvágás (subsonicHz = 0). Bent marad, ahogy a felhasználó beállította: az EQ, a konvolver, az
 *    előerősítés és a kimeneti fokozat; a keresztváltó és a limiter úgy, mint a Full módban. Így a két mérés között
 *    csak a korrekció a különbség. A tulajdonos döntése (2026-12-20): a mérés legyen nyers; a Mono-keverés
 *    bent maradva a bal csatorna mérésének mélyén a jobb hangszórót is megszólaltatná, a mélyvágás pedig a
 *    felhasználó hardveréhez igazodó védelem, nem a korrekció része (a felszerelés védelme a korrekció dolga). Az
 *    A/B összehasonlító kapcsolók (az eredeti jel szólna) kikapcsolnak, mert az ellenőrző mérésnek a korrekciót
 *    kell mérnie.
 *
 * A számolás tiszta függvény (nincs állapota): a híd (ws_bridge.hpp, setMeasureBypass) a mérés előtti beállításból
 * számolja, és a meglévő úton (setParams → paraméterblokk, seqlock) adja át a valós idejű szálnak. A mérés végén a
 * híd a mérés előtti beállítást állítja vissza (Off).
 */
#include "param_block.hpp"

#include <cstdint>

namespace aqulify::room {

enum class MeasureBypass {
    Off,     // nincs mérés: a felhasználó beállítása
    Full,    // korrekció nélküli mérés (a régi mód)
    Verify,  // ellenőrző mérés: mint a Full, de a korrekció (EQ, konvolver, előerősítés, kimeneti fokozat) bent marad
};

/**
 * A Full módban kikapcsolt modulok (a 2026-12-20 előtti setMeasureBypass(true) maszkja, kiegészítve a közös
 * fázissimítással: az is korrekció, és a nyers mérés a közös fázist méri, amit simítani akarunk). Verify módban a
 * fázissimítás a korrekció részeként bent marad.
 */
constexpr uint32_t kMeasureFullOffFlags =
    ee_analyzer::kFlagEq | ee_analyzer::kFlagCrossfeed | ee_analyzer::kFlagConvolver | ee_analyzer::kFlagBass |
    ee_analyzer::kFlagMagic | ee_analyzer::kFlagMono | ee_analyzer::kFlagAutogain | ee_analyzer::kFlagOutStage |
    ee_analyzer::kFlagLoudness | ee_analyzer::kFlagStereoTools | ee_analyzer::kFlagPhaseSmooth;

/** A Verify módban kikapcsolt modulok: a hangszínezők és a Mono-keverés (a mélyvágást a subsonicHz = 0 veszi ki). */
constexpr uint32_t kMeasureVerifyOffFlags =
    ee_analyzer::kFlagCrossfeed | ee_analyzer::kFlagBass | ee_analyzer::kFlagMagic | ee_analyzer::kFlagLoudness |
    ee_analyzer::kFlagStereoTools | ee_analyzer::kFlagAutogain | ee_analyzer::kFlagMono;

/** A mérés alatt érvényes beállítás a mérés előtti beállításból (saved). Off: változatlan. */
inline ee_analyzer::ParamData measureBypassParams(const ee_analyzer::ParamData& saved, MeasureBypass mode) {
    ee_analyzer::ParamData p = saved;
    switch (mode) {
        case MeasureBypass::Off:
            break;
        case MeasureBypass::Full:
            p.flags &= ~kMeasureFullOffFlags;
            p.subsonicHz = 0;   // a mélyvágás a Mono kapcsolójától független, ezért külön kell kikapcsolni
            p.preampDb = 0.0f;
            break;
        case MeasureBypass::Verify:
            p.flags &= ~kMeasureVerifyOffFlags;
            p.subsonicHz = 0;   // a mérés nyers, mint a Full módban (a tulajdonos döntése, 2026-12-20)
            // Az A/B kapcsolók: 1-nél az eredeti jel szólna, és a mérés nem a korrekciót mutatná (a Mono ki van, a
            // monoCompare 0-ra állítása ártalmatlan, és visszakapcsolt Monónál sem maradhat bent)
            p.eqCompare = 0;
            p.convCompare = 0;
            p.monoCompare = 0;
            break;
    }
    return p;
}

} // namespace aqulify::room
