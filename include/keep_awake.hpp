#pragma once
/**
 * @file keep_awake.hpp
 * @brief Ébren tartás (Windows): a burn-in alatt a gép ne aludjon el (a kijelző elalhat); a felület teljes képernyőjén,
 *        lejátszás közben a kijelző se sötétüljön el.
 *
 * A Windows-os felület (windows/gui) hívja, mindig ugyanarról a szálról: a SetThreadExecutionState szálanként él, és
 * minden hívás a teljes kérést írja felül, ezért a két kérés együtt megy ki. Linuxon a systemd-inhibit zár és a
 * munkamenet képernyővédő-szolgáltatása való erre (src/aether_gui_linux.cpp), macOS-en a kijelzőt az ablak tartja
 * ébren (macos/app/main.mm), burn-in alatti ébren tartás ott nincs.
 */
#ifdef _WIN32
#include <windows.h>
#endif

namespace ee_analyzer {
namespace keepawake {

#ifdef _WIN32
/** A két kérésnek megfelelő végrehajtási állapot. Ébren tartott kijelzőnél a gép sem aludhat el. */
inline EXECUTION_STATE stateFor(bool system, bool display) {
    EXECUTION_STATE s = ES_CONTINUOUS;
    if (system || display) s |= ES_SYSTEM_REQUIRED;
    if (display) s |= ES_DISPLAY_REQUIRED;
    return s;
}
#endif

/** Az érvényben lévő kérések (egyetlen szál használja). */
struct Requests {
    bool system = false;
    bool display = false;
};
inline Requests& requests() {
    static Requests r;
    return r;
}

/** @return a Windows hívás sikere (nem Windows-on mindig false) */
inline bool apply() {
#ifdef _WIN32
    return SetThreadExecutionState(stateFor(requests().system, requests().display)) != 0;
#else
    return false;
#endif
}

/** true: a rendszer ne aludjon el (ES_SYSTEM_REQUIRED); false: a kérés visszavonva. A kijelző kérését nem érinti. */
inline bool set(bool on) {
    requests().system = on;
    return apply();
}

/** true: a kijelző se sötétüljön el (ES_DISPLAY_REQUIRED); false: a kérés visszavonva. A burn-in kérését nem érinti. */
inline bool setDisplay(bool on) {
    requests().display = on;
    return apply();
}

} // namespace keepawake
} // namespace ee_analyzer
