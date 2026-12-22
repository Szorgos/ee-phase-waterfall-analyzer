#pragma once
/**
 * @file crossover_guard.hpp
 * @brief Hangszóróvédelem aktív keresztváltónál: közös, platformfüggetlen döntések (Linux és macOS motor).
 *
 * Élő keresztváltónál minden kimenet csak a saját sávját kaphatja; egy magassugárzóra jutó teljes sávú jel tönkreteheti
 * a hangszórót. Ezért:
 *  - a mentett keresztváltó „kérdezzen” módban kérdés nélkül, az első hang előtt visszaáll; a kérdés a többi részre
 *    vonatkozik. „Alapállapot” válasznál lekapcsol, „soha” módban nem áll vissza (ezt a felület figyelmeztetése fedi);
 *  - a lejátszó kizárólagos kimenete (saját sztereó lánc, keresztváltó nélkül) addig nem nyitható
 *    (player_output_select.hpp, setExclusiveBlocked).
 */
#include "multi_output_config.hpp"
#include "startup_restore.hpp"

namespace ee_analyzer::xguard {

/** Él-e az aktív keresztváltó az adott beállítással (független zónáknál és kikapcsolva nem). */
inline bool crossoverLive(const multiout::MultiConfig& c) {
    return c.enabled && c.mode == multiout::Mode::Crossover;
}

/** Mit állítson vissza a motor induláskor, és kérdezzen-e. */
struct StartPlan {
    startup_restore::Parts now{ false, false, false };   // azonnal visszaálló részek
    bool ask = false;                                    // a felület kérdez a többiről
    bool autoCrossover = false;                          // a keresztváltó kérdés nélkül állt vissza
};

/** saved: melyik részhez van mentett adat; savedCrossover: a mentett több kimenet élő keresztváltó. */
inline StartPlan planStart(const startup_restore::Pref& pref, const startup_restore::Parts& saved, bool savedCrossover) {
    StartPlan p;
    if (pref.mode == startup_restore::Mode::Always) {
        p.now = pref.parts;
    } else if (pref.mode == startup_restore::Mode::Ask) {
        p.autoCrossover = saved.multi && savedCrossover;
        p.now.multi = p.autoCrossover;
        p.ask = saved.chain || saved.audio || (saved.multi && !p.autoCrossover);
    }
    return p;
}

/** Az indítási kérdésre adott válasz következménye. */
struct ChoicePlan {
    startup_restore::Parts apply{ false, false, false };      // most visszaállítandó részek
    startup_restore::Parts remember{ false, false, false };   // „mindig ezt” esetén a megjegyzett részek
    bool dropCrossover = false;                               // az induláskor visszaállt keresztváltó lekapcsol
};

/**
 * restore: „Visszaállítás” (különben „Alapállapot”); parts: a felületen kijelölt részek; autoCrossover: a keresztváltó
 * induláskor kérdés nélkül visszaállt, és azóta nem módosították.
 */
inline ChoicePlan planChoice(bool restore, const startup_restore::Parts& parts, bool autoCrossover) {
    ChoicePlan c;
    if (!restore) {
        c.dropCrossover = autoCrossover;
        return c;
    }
    c.apply = c.remember = parts;
    if (autoCrossover) {
        c.apply.multi = false;      // már él
        c.remember.multi = true;    // a felületen nem választható le: a következő indításkor is álljon vissza
    }
    return c;
}

} // namespace ee_analyzer::xguard
