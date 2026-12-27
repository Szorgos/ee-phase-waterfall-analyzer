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
 *    (player_output_select.hpp, setExclusiveBlocked);
 *  - a fő kimenet az eszközéhez kötött: ha az eltűnik, minden kimenet néma, amíg vissza nem jön (macOS: mainOutput;
 *    Linux: pw_reconnect_policy.hpp, resolveLockedMainTarget).
 */
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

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

/**
 * saved: melyik részhez van mentett adat; savedCrossover: a mentett több kimenet élő keresztváltó;
 * nobodyToAsk: képernyő nélküli gép, nincs helyi felület, amely válaszolhatna a „kérdezzen” kérdésre.
 */
inline StartPlan planStart(const startup_restore::Pref& pref, const startup_restore::Parts& saved, bool savedCrossover,
                           bool nobodyToAsk = false) {
    StartPlan p;
    if (pref.mode == startup_restore::Mode::Always) {
        p.now = pref.parts;
    } else if (pref.mode == startup_restore::Mode::Ask) {
        p.autoCrossover = saved.multi && savedCrossover;
        if (nobodyToAsk) {
            p.now = pref.parts;
            if (p.autoCrossover) p.now.multi = true;
        } else {
            p.now.multi = p.autoCrossover;
            p.ask = saved.chain || saved.audio || (saved.multi && !p.autoCrossover);
        }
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

/**
 * A fő kimenet eszköze élő keresztváltónál (azonosítók). locked: a kijelölt vagy az első indulásnál rögzített eszköz.
 * Ha az nincs jelen: üres (a kimenet néma). Ha még nincs ilyen: a rendszer alapértelmezettje, különben az első használható,
 * de sosem a további kimenetek (zones) valamelyike.
 */
inline std::string mainOutput(const std::string& locked, const std::string& systemDefault, const std::vector<std::string>& usable,
                              const std::vector<std::string>& zones) {
    const auto in = [](const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); };
    if (!locked.empty()) return in(usable, locked) ? locked : std::string();
    if (in(usable, systemDefault) && !in(zones, systemDefault)) return systemDefault;
    for (const auto& u : usable)
        if (!in(zones, u)) return u;
    return {};
}

/**
 * Melyik eszközhöz kötődjön a fő kimenet a keresztváltó bekapcsolásakor (Linux). requested: a legutóbb kért eszköz (a
 * felhasználó választása vagy a rendszer követett kártyája); current: ahová a stream most szól. Kártyaváltás közben a kettő
 * eltér, és a kért az érvényes. Ha a kért nincs jelen, a kimenet a tartalékán szól, és az marad.
 */
inline std::string lockTarget(const std::string& requested, bool requestedPresent, const std::string& current) {
    return !requested.empty() && requestedPresent ? requested : current;
}

/**
 * Több hangkártyából összefogott kimenet (macOS aggregált eszköz) őre a hangszálon: ha egy kártya kiesik, a mögötte lévők
 * csatornái előrecsúsznak, és egy sáv rossz hangszóróra jutna. A csatornaszám csökkenésétől az újraépítésig néma.
 */
class ChannelLayoutGuard {
public:
    void reset() { seen_ = 0; }
    /** Igaz, ha a kimenetnek kevesebb csatornája van, mint a felépítés óta bármikor. Valós idejű szálon hívható. */
    bool shrunk(uint32_t channels) {
        if (channels < seen_) return true;
        seen_ = channels;
        return false;
    }

private:
    uint32_t seen_ = 0;
};

} // namespace ee_analyzer::xguard
