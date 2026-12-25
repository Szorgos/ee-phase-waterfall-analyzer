/**
 * @file window_fullscreen.hpp
 * @brief Keret nélküli teljes képernyő a Windows-ablakhoz: belépés, pontos visszaállás, igazodás a kijelzőhöz.
 *
 * A mentett hely (WINDOWPLACEMENT) mindig a normál / maximalizált ablaké. Ha teljes képernyőn a kijelző felbontása,
 * méretezése (DPI) változik, a kijelzőt lehúzzák, vagy a rendszer átteszi az ablakot egy másikra, az ablak rövid
 * késleltetéssel annak a kijelzőnek a teljes területére igazodik, amelyiken éppen van.
 */
#pragma once

#include <windows.h>

namespace aq_win_fullscreen {

/** A kijelző teljes területe (a tálcával együtt), amelyen az ablak nagyobb része van. */
inline RECT monitorRect(HWND hwnd) {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

class BorderlessWindow {
public:
    bool active() const { return active_; }

    /** @return false, ha nem lehetett belépni (kis méretre tett ablak, vagy a hely nem olvasható) */
    bool enter(HWND hwnd) {
        if (active_) return true;
        if (!hwnd || IsIconic(hwnd)) return false;
        placement_ = {};
        placement_.length = sizeof(placement_);
        if (!GetWindowPlacement(hwnd, &placement_)) return false;
        style_ = GetWindowLongPtrW(hwnd, GWL_STYLE);
        const RECT target = monitorRect(hwnd);
        active_ = true;
        busy_ = true;
        // A WS_MAXIMIZE is lekerül: a rendszer így nem a munkaterülethez méretez, és a visszaállás teljes értékű
        SetWindowLongPtrW(hwnd, GWL_STYLE, style_ & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE));
        place(hwnd, target);
        busy_ = false;
        return true;
    }

    void leave(HWND hwnd) {
        if (!active_ || !hwnd) return;
        active_ = false;   // a legkisebb méret innentől újra él
        busy_ = true;
        KillTimer(hwnd, kRefitTimer);
        const bool iconic = IsIconic(hwnd) != 0;
        WINDOWPLACEMENT p = placement_;
        if (iconic) {   // kis méretben marad; onnan a korábbi állapotába nyílik vissza
            if (p.showCmd == SW_SHOWMAXIMIZED) p.flags |= WPF_RESTORETOMAXIMIZED;
            p.showCmd = SW_SHOWMINNOACTIVE;
        }
        SetWindowLongPtrW(hwnd, GWL_STYLE,
                          (style_ & ~static_cast<LONG_PTR>(WS_MAXIMIZE | WS_MINIMIZE)) | (iconic ? WS_MINIMIZE : 0));
        const HMONITOR from = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        SetWindowPlacement(hwnd, &p);
        // Ha közben más kijelzőre került, a visszaút a DPI-váltáskor átméretezi az ablakot: a pontos méret másodszorra áll be
        if (!iconic && MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) != from) SetWindowPlacement(hwnd, &p);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        busy_ = false;
    }

    /** Az ablakeljárásból, az eredeti kezelő után hívandó. */
    void afterMessage(HWND hwnd, UINT msg, LPARAM lp) {
        if (!active_) return;
        switch (msg) {
        case WM_GETMINMAXINFO: {   // kis (vagy nagyra méretezett) kijelzőn a legkisebb ablakméret ne lógjon túl
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            mm->ptMinTrackSize = POINT{ 1, 1 };
            break;
        }
        case WM_WINDOWPOSCHANGED:
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            // Késleltetve: kijelző lehúzásakor a rendszer több lépésben rendezi át az ablakokat
            if (!busy_) {
                self() = this;
                SetTimer(hwnd, kRefitTimer, 150, refitTimer);
            }
            break;
        default: break;
        }
    }

private:
    static constexpr UINT_PTR kRefitTimer = 0xA0C3;

    static BorderlessWindow*& self() {
        static BorderlessWindow* p = nullptr;
        return p;
    }

    static void CALLBACK refitTimer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
        KillTimer(hwnd, id);
        if (self()) self()->refit(hwnd);
    }

    void refit(HWND hwnd) {
        if (!active_ || IsIconic(hwnd)) return;
        const RECT target = monitorRect(hwnd);
        RECT now{};
        GetWindowRect(hwnd, &now);
        if (EqualRect(&now, &target)) return;
        busy_ = true;
        place(hwnd, target);
        busy_ = false;
    }

    static void place(HWND hwnd, const RECT& r) {
        SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    bool active_ = false;
    bool busy_ = false;   ///< a saját átméretezésünk alatt az ablaküzenetek nem indítanak új igazítást
    LONG_PTR style_ = 0;
    WINDOWPLACEMENT placement_{};
};

} // namespace aq_win_fullscreen
