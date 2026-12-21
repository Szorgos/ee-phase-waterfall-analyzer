/**
 * @file aq_pi_window.hpp
 * @brief A linuxos ablak (aether_gui_linux.cpp) kis kijelzős (Pi) döntései: tiszta függvények, GTK nélkül.
 *
 * Bemenet: a parancssori kapcsolók, az AQULIFY_KIOSK környezeti változó és a monitor logikai mérete.
 * Kimenet: legyen-e teljes képernyő, mekkora legyen az ablak alap- és legkisebb mérete, és milyen query-vel nyíljon
 * a felület (`?mode=pi`, kioszkban `&cursor=none`). A gui5 a `?mode=pi`-t a saját sorrendjében kezeli: a felhasználó
 * kézi választása (Asztali / Kis kijelző) erősebb nála (gui5/src/utils/displayMode.ts).
 *
 * Kapcsolók:
 *  - `--kiosk` (vagy AQULIFY_KIOSK=1): teljes képernyő + Pi-nézet + rejtett kurzor (érintőkijelzős Pi);
 *  - `--fullscreen`: teljes képernyő, a nézetet a felület dönti el;
 *  - `--windowed`: kis kijelzőn se legyen magától teljes képernyő.
 * Kis kijelző (hosszabb oldal ≤ 900 és rövidebb ≤ 540 logikai pixel) magától teljes képernyőt és Pi-nézetet kap.
 * Ismeretlen kapcsolót figyelmen kívül hagy.
 */
#pragma once

#include <algorithm>
#include <string>

namespace aq_pi_window {

inline constexpr int kSmallMaxLong = 900;    ///< a gui5 PI_SCREEN_MAX_LONG értékével egyezik
inline constexpr int kSmallMaxShort = 540;   ///< a gui5 PI_SCREEN_MAX_SHORT értékével egyezik
inline constexpr int kDefaultW = 1480, kDefaultH = 940;
inline constexpr int kDesktopMinW = 1000, kDesktopMinH = 640;
inline constexpr int kSmallMinW = 480, kSmallMinH = 320;

struct Options {
    bool kiosk = false;
    bool fullscreen = false;
    bool windowed = false;
};

/** Parancssor + környezet. `envKiosk`: az AQULIFY_KIOSK értéke (nullptr, ha nincs). */
inline Options parseOptions(int argc, const char* const* argv, const char* envKiosk) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) continue;
        const std::string a = argv[i];
        if (a == "--kiosk") o.kiosk = true;
        else if (a == "--fullscreen") o.fullscreen = true;
        else if (a == "--windowed") o.windowed = true;
    }
    if (envKiosk) {
        const std::string e = envKiosk;
        if (e == "1" || e == "true" || e == "yes") o.kiosk = true;
    }
    return o;
}

/** Kis-e a monitor (logikai pixelben)? Ismeretlen (0 vagy negatív) méret: nem. */
inline bool isSmallMonitor(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    return std::max(w, h) <= kSmallMaxLong && std::min(w, h) <= kSmallMaxShort;
}

struct Plan {
    bool fullscreen = false;   ///< gtk_window_fullscreen a maximalizálás helyett
    /// A teljes képernyőt a Pi-terv kapcsolta be (kis kijelző vagy kioszk): csak ezt vonhatja vissza a felület.
    /// A puszta --fullscreen kapcsolóét nem (fullscreenRequest).
    bool piFullscreen = false;
    bool piMode = false;      ///< `?mode=pi` a felületnek
    bool hideCursor = false;   ///< `cursor=none` (csak kioszk)
    int defaultW = kDefaultW, defaultH = kDefaultH;
    int minW = kDesktopMinW, minH = kDesktopMinH;
};

inline Plan decide(const Options& o, int monitorW, int monitorH) {
    Plan p;
    const bool small = isSmallMonitor(monitorW, monitorH);
    // A kioszk mindig teljes képernyő; a --windowed csak a magától bekapcsolót (kis kijelző) tiltja le.
    p.piFullscreen = o.kiosk || (small && !o.windowed);
    p.fullscreen = p.piFullscreen || o.fullscreen;
    p.piMode = o.kiosk || small;
    p.hideCursor = o.kiosk;
    if (small || o.kiosk) {
        p.minW = kSmallMinW;
        p.minH = kSmallMinH;
    }
    if (small) {   // a kis monitornál nagyobb alapméret lelógna
        p.defaultW = std::min(kDefaultW, monitorW);
        p.defaultH = std::min(kDefaultH, monitorH);
    }
    return p;
}

/** Az indító URL a terv szerinti query-vel (a gui_integrated_system.html átirányítása a query-t továbbadja). */
inline std::string startUrl(const std::string& base, const Plan& p) {
    std::string q;
    if (p.piMode) q += "mode=pi";
    if (p.hideCursor) q += std::string(q.empty() ? "" : "&") + "cursor=none";
    if (q.empty()) return base;
    return base + (base.find('?') == std::string::npos ? "?" : "&") + q;
}

/**
 * A felület kérése (`aetherSetFullscreen`, req: JSON tömb, pl. `[true]`) → kell-e teljes képernyő.
 * Csak a Pi-terv teljes képernyőjét (`Plan::piFullscreen`: kis kijelző vagy kioszk) kapcsolja: az „Asztali” nézet
 * kiléptet, a Pi-nézet visszatesz. Ha az ablak ablakban vagy a puszta --fullscreen kapcsolóval indult, a felület
 * kérése nem számít (asztali monitoron a kézi Pi-nézet nem rántja teljes képernyőre, és az asztali nézet sem lépteti
 * ki a --fullscreen ablakot). Az F11 ettől függetlenül mindig működik. Vissza: -1 = nincs teendő, 0 = ki, 1 = be.
 */
inline int fullscreenRequest(const std::string& req, bool piFullscreen) {
    if (!piFullscreen) return -1;
    if (req.find("true") != std::string::npos) return 1;
    if (req.find("false") != std::string::npos) return 0;
    return -1;
}

} // namespace aq_pi_window
