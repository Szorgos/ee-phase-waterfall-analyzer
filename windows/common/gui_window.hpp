#pragma once
/**
 * @file gui_window.hpp
 * @brief A felület ablakának megkeresése, és bezárása a tálca „Kilépés” pontjára (motor és felület közös része).
 */
#include <windows.h>

#include <cwchar>
#include <vector>

namespace ee_analyzer::win {

inline constexpr const wchar_t* kGuiWindowClass = L"webview";
inline constexpr const wchar_t* kGuiWindowTitle = L"Aqulify";   // a címsor eleje; utána a verziószám áll

/** Ennyit vár a kilépő motor, hogy az ablak elmentse a függő állítást, és bezáruljon. */
inline constexpr DWORD kGuiExitWaitMs = 500;

/** A motor üzenete az ablaknak: a felhasználó a tálcán kilépett (aq_window_close.hpp, Engine::exiting). */
inline UINT guiExitMessage() {
    static const UINT m = RegisterWindowMessageW(L"AqulifyTrayExit");
    return m;
}

/** A felület következő ablaka az after után, bármelyik verzióé; csak a saját munkamenet asztalán keres. nullptr: nincs. */
inline HWND nextGuiWindow(HWND after, const wchar_t* cls = kGuiWindowClass) {
    HWND w = after;
    while ((w = FindWindowExW(nullptr, w, cls, nullptr)) != nullptr) {
        wchar_t title[64];
        GetWindowTextW(w, title, 64);
        if (wcsncmp(title, kGuiWindowTitle, wcslen(kGuiWindowTitle)) == 0) return w;
    }
    return nullptr;
}

/** Az ablak ugyanazé a felhasználóé-e, mint ez a folyamat. (A küldő azonosítóját a küldő adja: tájékoztató erejű.) */
inline bool sameUser(HWND w) {
    struct User {
        std::vector<BYTE> b;
        PSID sid() { return b.empty() ? nullptr : reinterpret_cast<TOKEN_USER*>(b.data())->User.Sid; }
        explicit User(HANDLE process) {
            HANDLE t = nullptr;
            DWORD n = 0;
            if (!OpenProcessToken(process, TOKEN_QUERY, &t)) return;
            GetTokenInformation(t, TokenUser, nullptr, 0, &n);
            b.resize(n);
            if (n == 0 || !GetTokenInformation(t, TokenUser, b.data(), n, &n)) b.clear();
            CloseHandle(t);
        }
    };
    DWORD pid = 0;
    if (!w || !GetWindowThreadProcessId(w, &pid) || !pid) return false;
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    User other(p), own(GetCurrentProcess());
    CloseHandle(p);
    return other.sid() && own.sid() && EqualSid(other.sid(), own.sid());
}

/**
 * A tálca „Kilépés” pontja: a saját felhasználó nyitott felülete is záruljon. Megvárja a bezárást, de legfeljebb waitMs
 * ideig; a lassabb ablak a motor nélkül is bezárul. Visszatérés: hány ablak kapta meg az üzenetet.
 */
inline int closeGuiForExit(DWORD waitMs = kGuiExitWaitMs, const wchar_t* cls = kGuiWindowClass) {
    std::vector<HWND> asked;
    for (HWND w = nextGuiWindow(nullptr, cls); w; w = nextGuiWindow(w, cls))
        if (sameUser(w) && PostMessageW(w, guiExitMessage(), 0, 0)) asked.push_back(w);
    const ULONGLONG end = GetTickCount64() + waitMs;
    for (const HWND w : asked)
        while (IsWindow(w) && GetTickCount64() < end) Sleep(10);
    return static_cast<int>(asked.size());
}

} // namespace ee_analyzer::win
