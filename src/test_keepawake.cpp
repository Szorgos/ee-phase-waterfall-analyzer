/**
 * Ébren tartás (Windows): a keep_awake::set() a hívó szál végrehajtási állapotát állítja.
 * Az állapot a SetThreadExecutionState visszatérési értékéből olvasható vissza (az előző állapotot adja).
 * Nem Windows-on a teszt kihagyva fut, és sikeres.
 */
#include <cstdio>

#include "keep_awake.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

int main() {
#ifndef _WIN32
    std::printf("test_keepawake: kihagyva (nem Windows)\n");
    return 0;
#else
    int fail = 0;
    auto check = [&](bool cond, const char* what) {
        std::printf("  [%s] %s\n", cond ? "OK" : "HIBA", what);
        if (!cond) ++fail;
    };

    const bool okOn = ee_analyzer::keepawake::set(true);
    // Az előző állapotot olvassuk vissza úgy, hogy közben a bekapcsolt állapot marad
    const EXECUTION_STATE afterOn = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    check(okOn && (afterOn & ES_SYSTEM_REQUIRED) != 0, "bekapcsolva: a szál kéri, hogy a rendszer ne aludjon (ES_SYSTEM_REQUIRED)");

    const bool okOff = ee_analyzer::keepawake::set(false);
    const EXECUTION_STATE afterOff = SetThreadExecutionState(ES_CONTINUOUS);
    check(okOff && (afterOff & ES_SYSTEM_REQUIRED) == 0, "kikapcsolva: a kérés visszavonva");

    // Teljes képernyő lejátszás közben: a kijelző is ébren marad, és a két kérés nem törli egymást
    namespace ka = ee_analyzer::keepawake;
    auto current = [] {   // a mostani állapot kiolvasása úgy, hogy közben nem változik
        const EXECUTION_STATE s = SetThreadExecutionState(ES_CONTINUOUS);
        SetThreadExecutionState(s | ES_CONTINUOUS);
        return s;
    };
    ka::set(true);
    check((current() & ES_DISPLAY_REQUIRED) == 0, "burn-in alatt a kijelző továbbra is elalhat");
    ka::setDisplay(true);
    check((current() & ES_DISPLAY_REQUIRED) != 0, "a kijelző kérése él");
    ka::setDisplay(false);
    check((current() & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == ES_SYSTEM_REQUIRED,
          "a kijelző kérésének vége után a burn-in kérése megmarad");
    ka::setDisplay(true);
    ka::set(false);
    check((current() & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED),
          "a burn-in vége a kijelző kérését nem törli");
    ka::setDisplay(false);
    check((current() & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == 0, "a végén nem marad kérés");

    std::printf("\n%s (%d hiba)\n", fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", fail);
    return fail ? 1 : 0;
#endif
}
