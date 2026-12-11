/**
 * @file aq_ui_defaults.hpp
 * @brief A felület rendszerszintű alapértékei (/etc/aqulify/ui-defaults.conf) a linuxos ablakhoz.
 *
 * A Raspberry Pi-csomag telepítője (tools/pi/ui-defaults.sh) Pi-n megírja ezt a fájlt (`graphics=low`). A helyi
 * ablak (aether_gui_linux.cpp) induláskor beolvassa, és a lap betöltése előtt egy előtöltő szkripttel átadja a
 * felületnek: `window.__aqDefaults`. A motor nem küldi, és a WebSocket-protokoll sem változik: a Pi felületét
 * távoli böngésző is megnyithatja, ott nem kell alacsony grafika.
 *
 * Formátum: soronként `kulcs=érték`, `#` kezdetű megjegyzés, üres sor. Ismert kulcs: `graphics` (`low` | `full`).
 * Minden más sort figyelmen kívül hagy. Ha nincs érvényes érték (hiányzó, üres vagy hibás fájl), nem ad át semmit.
 */
#pragma once

#include <cstdio>
#include <optional>
#include <string>

namespace aq_ui_defaults {

/** Az alapérték-fájl helye. Próbához az AQULIFY_UI_DEFAULTS környezeti változó írja felül (az ablak kezeli). */
inline constexpr const char* kDefaultPath = "/etc/aqulify/ui-defaults.conf";

struct UiDefaults {
    std::optional<std::string> graphics;   ///< "low" vagy "full"; üres, ha a fájl nem ad meg érvényes értéket
    bool empty() const { return !graphics; }
};

namespace detail {
inline std::string trim(const std::string& s) {
    const char* ws = " \t\r\n";
    const size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}
} // namespace detail

/** A fájl szövegének értelmezése. Ugyanaz a kulcs többször: az utolsó érvényes érték számít. */
inline UiDefaults parse(const std::string& text) {
    UiDefaults out;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        const std::string line = detail::trim(text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        if (!line.empty() && line[0] != '#') {
            const size_t eq = line.find('=');
            if (eq != std::string::npos) {
                const std::string key = detail::trim(line.substr(0, eq));
                const std::string val = detail::trim(line.substr(eq + 1));
                if (key == "graphics" && (val == "low" || val == "full")) out.graphics = val;
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

/** A fájl beolvasása és értelmezése. Hiányzó, olvashatatlan vagy túl nagy (> 4 KiB) fájl: üres eredmény. */
inline UiDefaults readFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    std::string text;
    char buf[1024];
    size_t n = 0;
    bool tooBig = false;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        text.append(buf, n);
        if (text.size() > 4096) { tooBig = true; break; }
    }
    std::fclose(f);
    return tooBig ? UiDefaults{} : parse(text);
}

/**
 * Az előtöltő szkript (a lap betöltése előtt fut): `window.__aqDefaults = Object.freeze({graphics:"low"});`.
 * Üres alapértéknél üres szöveg: ekkor az ablak nem tesz be szkriptet, és a `window.__aqDefaults` nincs definiálva.
 * Az érték csak "low" vagy "full" lehet (a parse ezt biztosítja), ezért nincs mit escape-elni.
 */
inline std::string initScript(const UiDefaults& d) {
    if (d.empty()) return {};
    return "window.__aqDefaults = Object.freeze({graphics:\"" + *d.graphics + "\"});";
}

} // namespace aq_ui_defaults
