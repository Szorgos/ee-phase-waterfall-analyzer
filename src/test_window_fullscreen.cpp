/**
 * A natív ablakok teljes képernyőjének állapotkezelője (aq_window_fullscreen.hpp), ablak nélkül.
 * Windowson a valódi ablakváltás is fut (window_fullscreen.hpp), saját, láthatatlan asztalon: a képernyőn nem jelenik meg.
 */
#include <cstdio>
#ifdef _WIN32
#include <thread>
#endif

#include "aq_window_fullscreen.hpp"

#ifdef _WIN32
#include "../windows/gui/window_fullscreen.hpp"
#endif

using namespace aq_window_fullscreen;

static int g_fail = 0;
static void check(bool cond, const char* what) {
    std::printf("  [%s] %s\n", cond ? "OK" : "HIBA", what);
    if (!cond) ++g_fail;
}
static bool is(const Step& s, int command, bool notify) { return s.command == command && s.notifyExit == notify; }

#ifdef _WIN32
static bool same(const RECT& a, const RECT& b) { return EqualRect(&a, &b) != 0; }

static void pump(DWORD ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    MSG m;
    while (GetTickCount64() < end) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(5);
    }
}

/** Valódi ablakon: belépés, visszaállás (normál és maximalizált), méret elmozdulása teljes képernyőn, kis méret. */
static void liveWindow() {
    static aq_win_fullscreen::BorderlessWindow fs;
    WNDCLASSW wc{};
    wc.lpfnWndProc = [](HWND h, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        const LRESULT r = DefWindowProcW(h, msg, wp, lp);
        fs.afterMessage(h, msg, lp);
        return r;
    };
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AqFullscreenTest";
    RegisterClassW(&wc);
    HWND h = CreateWindowW(wc.lpszClassName, L"teszt", WS_OVERLAPPEDWINDOW, 60, 50, 500, 400, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(h, SW_SHOWNORMAL);
    pump(100);
    RECT before{}, now{}, client{};
    GetWindowRect(h, &before);
    const RECT mon = aq_win_fullscreen::monitorRect(h);
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);

    check(fs.enter(h), "ablak: belépés");
    pump(50);
    GetWindowRect(h, &now);
    GetClientRect(h, &client);
    check(same(now, mon) && client.right == mon.right - mon.left && client.bottom == mon.bottom - mon.top,
          "ablak: a kijelző teljes területét kitölti, keret nélkül");
    SetWindowPos(h, nullptr, 10, 10, 300, 300, SWP_NOZORDER | SWP_NOACTIVATE);   // a rendszer elmozdítja
    pump(400);
    GetWindowRect(h, &now);
    check(same(now, mon), "ablak: elmozdítás után újra a kijelzőhöz igazodik");
    fs.leave(h);
    pump(50);
    GetWindowRect(h, &now);
    check(same(now, before) && GetWindowLongPtrW(h, GWL_STYLE) == style, "ablak: a normál hely, méret és keret visszaáll");

    ShowWindow(h, SW_MAXIMIZE);
    pump(50);
    RECT maxed{};
    GetWindowRect(h, &maxed);
    fs.enter(h);
    pump(50);
    GetWindowRect(h, &now);
    check(same(now, mon), "ablak: maximalizáltból is teljes képernyő");
    fs.leave(h);
    pump(50);
    GetWindowRect(h, &now);
    check(IsZoomed(h) && same(now, maxed), "ablak: a maximalizált állapot visszaáll");
    ShowWindow(h, SW_RESTORE);
    pump(50);
    GetWindowRect(h, &now);
    check(same(now, before), "ablak: a maximalizálás előtti méret is megmaradt");

    ShowWindow(h, SW_MAXIMIZE);
    fs.enter(h);
    ShowWindow(h, SW_MINIMIZE);
    pump(300);
    fs.leave(h);
    pump(50);
    check(IsIconic(h) != 0, "ablak: kis méretben kilépve nem ugrik elő");
    ShowWindow(h, SW_RESTORE);
    pump(50);
    check(IsZoomed(h) != 0 && GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION, "ablak: onnan visszahozva maximalizált, kerettel");
    ShowWindow(h, SW_MINIMIZE);
    check(!fs.enter(h) && !fs.active(), "ablak: kis méretben nincs belépés");
    DestroyWindow(h);
}
#endif

int main() {
    check(parseRequest("[true]") == 1 && parseRequest("[false]") == 0 && parseRequest("[]") == -1, "a kérés értelmezése");

    {   // a felület be- és kilépése, ismételt hívással
        Controller c;
        check(is(c.pageRequest(true, 0), 1, false), "belépés: egy parancs");
        check(is(c.pageRequest(true, 1), -1, false), "ismételt belépés: semmi");
        c.requestDisplayAwake(true);
        check(!c.displayAwake(), "a kijelző csak a tényleges teljes képernyőtől marad ébren");
        check(is(c.windowChanged(true, 5), -1, false) && c.fullscreen() && c.displayAwake(), "visszajelzés: teljes képernyő, a kijelző ébren");
        c.requestDisplayAwake(false);
        check(!c.displayAwake(), "szünetben a kijelző elsötétülhet");
        c.requestDisplayAwake(true);
        check(is(c.pageRequest(false, 10), 0, false) && !c.displayAwake(), "kilépés: egy parancs, a kijelző kérése visszavonva");
        check(is(c.pageRequest(false, 11), -1, false), "ismételt kilépés: semmi");
        check(is(c.windowChanged(false, 15), -1, false), "a saját kilépésről nincs esemény a lapnak");
    }
    {   // a rendszer lép ki
        Controller c;
        c.pageRequest(true, 0);
        c.windowChanged(true, 5);
        c.requestDisplayAwake(true);
        check(is(c.windowChanged(false, 500), -1, true) && !c.pageActive() && !c.displayAwake(), "rendszer-kilépés: esemény a lapnak, a kijelző elengedve");
        check(is(c.pageRequest(false, 501), -1, false), "a lap erre adott kilépése már nem csinál semmit");
        check(is(c.pageRequest(true, 600), 1, false) && !c.displayAwake(), "utána újra be lehet lépni, régi kijelzőkérés nélkül");
    }
    {   // gyors ki-be: a parancsok sorban mennek, az esemény nem téved
        Controller c;
        check(is(c.pageRequest(true, 0), 1, false), "gyors váltás: belépés");
        check(is(c.pageRequest(false, 10), -1, false), "gyors váltás: a kilépés megvárja a belépést");
        check(is(c.windowChanged(true, 50), 0, false), "gyors váltás: a visszajelzés után megy a kilépés");
        check(is(c.pageRequest(true, 60), -1, false), "gyors váltás: az új belépés megvárja a kilépést");
        check(is(c.windowChanged(false, 90), 1, false), "gyors váltás: nincs téves esemény, újra belép");
        check(is(c.windowChanged(true, 120), -1, false) && c.fullscreen() && c.pageActive(), "gyors váltás: a vége teljes képernyő");
    }
    {   // F11
        Controller c;
        check(is(c.toggle(0), 1, false), "F11: be");
        c.windowChanged(true, 5);
        c.requestDisplayAwake(true);
        check(!c.displayAwake(), "F11 a felület rétege nélkül: a kijelző nem marad ébren");
        check(is(c.pageRequest(true, 10), -1, false), "a felület rétege a már teljes képernyős ablakban nem vált");
        check(is(c.pageRequest(false, 20), -1, false) && c.fullscreen(), "a réteg bezárása az F11-es teljes képernyőt meghagyja");
        c.pageRequest(true, 30);
        check(is(c.toggle(40), 0, true), "F11 a réteg alatt: kilépés és esemény");
        check(is(c.windowChanged(false, 45), -1, false), "az esemény csak egyszer megy ki");
        check(is(c.toggle(50), 1, false) && is(c.toggle(51), -1, false), "F11 kétszer gyorsan");
        check(is(c.windowChanged(true, 60), 0, false), "F11 kétszer: a végén ablak");
    }
    {   // Pi-nézet: a teljes képernyő nem a felület rétegéé
        Controller c;
        check(is(c.nativeRequest(true, 0), 1, false), "Pi: indításkor teljes képernyő");
        c.windowChanged(true, 5);
        c.pageRequest(true, 10);
        check(is(c.pageRequest(false, 20), -1, false) && c.fullscreen(), "Pi: a réteg bezárása után is teljes képernyő");
        check(is(c.nativeRequest(false, 30), 0, false), "Pi: az Asztali nézet kiléptet");
        c.windowChanged(false, 35);
        c.pageRequest(true, 40);
        c.windowChanged(true, 45);
        check(is(c.nativeRequest(true, 50), -1, false), "Pi: visszakérés a réteg alatt, nincs új parancs");
        check(is(c.pageRequest(false, 60), -1, false) && c.fullscreen(), "Pi: innentől a Pi-nézeté a teljes képernyő");
        c.pageRequest(true, 70);
        check(is(c.nativeRequest(false, 80), 0, true), "Pi: kiléptetés a réteg alatt: esemény a lapnak");
    }
    {   // elmaradt visszajelzés és sikertelen belépés
        Controller c;
        c.pageRequest(true, 0);
        check(is(c.pageRequest(false, 100), -1, false), "ablakkezelő nélkül: nincs mit visszavonni");
        check(is(c.toggle(kTransitionTimeoutMs + 1), 1, false), "ablakkezelő nélkül: az F11 a várakozás után újra próbál");
        Controller d;
        d.pageRequest(true, 0);
        check(is(d.enterFailed(), -1, true) && !d.pageActive(), "sikertelen belépés: a lap értesül");
        check(is(d.pageRequest(true, 10), 1, false), "sikertelen belépés után újra lehet próbálni");
    }

#ifdef _WIN32
    // Külön szál: az asztal csak ablak nélküli szálon váltható
    std::thread([] {
        HDESK desk = CreateDesktopW(L"AqFullscreenTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (desk && SetThreadDesktop(desk)) liveWindow();
        else std::printf("  [KIHAGYVA] valódi ablak: nem hozható létre külön asztal (%lu)\n", GetLastError());
    }).join();
#endif

    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
