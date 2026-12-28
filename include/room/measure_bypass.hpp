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
 *    hangszínező modulok (crossfeed, Bass Enhancer, Felharmonikusok, Kompresszor, Magic Touch, Loudness, Stereo Tools, Autogain), a Mono-keverés
 *    és a mélyvágás (subsonicHz = 0). Bent marad, ahogy a felhasználó beállította: az EQ, a konvolver, az
 *    előerősítés és a kimeneti fokozat; a keresztváltó és a limiter úgy, mint a Full módban. Így a két mérés között
 *    csak a korrekció a különbség. A tulajdonos döntése (2026-12-20): a mérés legyen nyers; a Mono-keverés
 *    bent maradva a bal csatorna mérésének mélyén a jobb hangszórót is megszólaltatná, a mélyvágás pedig a
 *    felhasználó hardveréhez igazodó védelem, nem a korrekció része (a felszerelés védelme a korrekció dolga). Az
 *    A/B összehasonlító kapcsolók (az eredeti jel szólna) kikapcsolnak, mert az ellenőrző mérésnek a korrekciót
 *    kell mérnie.
 *
 * A számolás tiszta függvény (measureBypassParams). A motorok a ParamGate-en át használják: az a felhasználó
 * beállítását és a mérési módot külön tartja, ezért a mérési lánc csak a hangszálhoz jut el, a mentett beállításhoz és
 * a kliensekhez nem.
 */
#include "param_block.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <utility>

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
    ee_analyzer::kFlagLoudness | ee_analyzer::kFlagStereoTools | ee_analyzer::kFlagPhaseSmooth |
    ee_analyzer::kFlagHarmonics | ee_analyzer::kFlagCompressor;

/** A Verify módban kikapcsolt modulok: a hangszínezők és a Mono-keverés (a mélyvágást a subsonicHz = 0 veszi ki). */
constexpr uint32_t kMeasureVerifyOffFlags =
    ee_analyzer::kFlagCrossfeed | ee_analyzer::kFlagBass | ee_analyzer::kFlagMagic | ee_analyzer::kFlagLoudness |
    ee_analyzer::kFlagStereoTools | ee_analyzer::kFlagAutogain | ee_analyzer::kFlagMono | ee_analyzer::kFlagHarmonics |
    ee_analyzer::kFlagCompressor;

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

/**
 * A felhasználó beállítása és az élő lánc szétválasztása (K1, K6). A motor `user` változója (ezt menti a lemezre, és ezt
 * kapják a kliensek) mindig a felhasználó beállítása; az élő láncot (hangszál, a lejátszó lánca, Windowson a plugin
 * közös memóriája) a `publish` kapja:
 *  - mérésen kívül a felhasználó beállítását;
 *  - mérés alatt a mérés kezdetén érvényes beállításból számolt mérési láncot. Ami mérés közben változik, az a `user`-be
 *    kerül (és mentődik), de csak a mérés végén szólal meg, így a futó mérést nem rontja el.
 * Bármely (nem valós idejű) szálról hívható. A kiszámítás és a kiküldés egy zár (orderMu_) alatt fut, ezért két író
 * sorrendje nem cserélődhet fel. Zársorrend: orderMu_ → userMu; a publish a userMu nélkül fut, és nem hívhatja vissza a
 * kaput.
 */
class ParamGate {
public:
    using Publish = std::function<void(const ee_analyzer::ParamData& live)>;

    ParamGate(std::mutex& userMu, ee_analyzer::ParamData& user, Publish publish)
        : userMu_(userMu), user_(user), publish_(std::move(publish)) {}

    /** A felhasználó beállításának módosítása: az edit(ParamData&) a userMu alatt fut. */
    template <class Edit>
    void update(Edit&& edit) {
        std::lock_guard<std::mutex> order(orderMu_);
        updateLocked(std::forward<Edit>(edit));
    }

    /** Mérési mód be (Full / Verify) vagy ki (Off: a felhasználó mostani beállítása szól). */
    void setMode(MeasureBypass mode) {
        std::lock_guard<std::mutex> order(orderMu_);
        if (mode == mode_) return;
        mode_ = mode;
        ee_analyzer::ParamData live;
        {
            std::lock_guard<std::mutex> lk(userMu_);
            live = measureBypassParams(user_, mode);
        }
        publish_(live);
    }

    /** Leállítás: a mérési mód megszűnik, és a módosított beállítás mérés közben is azonnal érvényes. */
    template <class Edit>
    void updateAndEndMeasure(Edit&& edit) {
        std::lock_guard<std::mutex> order(orderMu_);
        mode_ = MeasureBypass::Off;
        updateLocked(std::forward<Edit>(edit));
    }

private:
    template <class Edit>
    void updateLocked(Edit&& edit) {
        ee_analyzer::ParamData live;
        {
            std::lock_guard<std::mutex> lk(userMu_);
            edit(user_);
            live = user_;
        }
        if (mode_ == MeasureBypass::Off) publish_(live);
    }

    std::mutex& userMu_;
    ee_analyzer::ParamData& user_;
    Publish publish_;
    std::mutex orderMu_;
    MeasureBypass mode_ = MeasureBypass::Off;   // orderMu_ alatt
};

} // namespace aqulify::room
