#pragma once
/**
 * @file video_key_win.hpp
 * @brief A film saját ablakaiban (másik kijelző, kisablak) lenyomott billentyű átadása a lapnak.
 */
#include <windows.h>

#include <cctype>
#include <string>

#include "video_film.hpp"

namespace aq_video {

/** A "key" esemény a lapnak egy billentyűüzenetből, a módosítókkal; üres: nem továbbítható (a rendszeré vagy a WM_CHAR hozza).
 *  A "repeat" a nyomva tartott billentyű ismétlése: az lParam 30. bitje szerint a billentyű már az üzenet előtt is le volt nyomva. */
inline std::string keyEvent(UINT m, WPARAM w, LPARAM l) {
    const auto down = [](int vk) { return GetKeyState(vk) < 0; };
    bool ctrl = down(VK_CONTROL), alt = down(VK_MENU);
    std::string n;
    if (m == WM_CHAR) {
        if (ctrl && !alt) return {};        // a Ctrl-os betűt a WM_KEYDOWN küldi
        ctrl = alt = false;                 // AltGr: maga a karakter számít
        // Nyomtatható karakter UTF-8-ban, az ékezetes is; a vezérlőkarakter és a két üzenetben érkező (helyettesítő páros) kimarad
        const bool control = w < 0x20 || (w >= 0x7F && w < 0xA0), half = w >= 0xD800 && w <= 0xDFFF;
        if (const wchar_t c = static_cast<wchar_t>(w); w <= 0xFFFF && !control && !half) {
            char u[4];
            n.assign(u, static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, &c, 1, u, sizeof(u), nullptr, nullptr)));
        }
    } else if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
        if (alt && (w == VK_F4 || w == VK_SPACE)) return {};
        switch (w) {
        case VK_ESCAPE: n = "Escape"; break;
        case VK_LEFT: n = "ArrowLeft"; break;
        case VK_RIGHT: n = "ArrowRight"; break;
        case VK_UP: n = "ArrowUp"; break;
        case VK_DOWN: n = "ArrowDown"; break;
        case VK_MEDIA_NEXT_TRACK: n = "MediaTrackNext"; break;
        case VK_MEDIA_PREV_TRACK: n = "MediaTrackPrevious"; break;
        case VK_MEDIA_PLAY_PAUSE: n = "MediaPlayPause"; break;
        default:
            if (w >= VK_F1 && w <= VK_F12) n = "F" + std::to_string(w - VK_F1 + 1);
            else if (ctrl != alt)
                if (const UINT c = MapVirtualKeyW(static_cast<UINT>(w), MAPVK_VK_TO_CHAR) & 0xFFFF; c > 0x20 && c < 0x7F)
                    n = std::string(1, static_cast<char>(down(VK_SHIFT) ? c : std::tolower(static_cast<int>(c))));
        }
    }
    if (n.empty()) return {};
    const auto mod = [](const char* k, bool on) { return std::string(",\"") + k + "\":" + (on ? "true" : "false"); };
    return "{\"event\":\"key\",\"key\":" + Film::quote(n) + mod("ctrl", ctrl) + mod("shift", down(VK_SHIFT)) + mod("alt", alt) + mod("repeat", (l & (LPARAM{ 1 } << 30)) != 0) + "}";
}

} // namespace aq_video
