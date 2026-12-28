/**
 * @file video_layer_check.cpp
 * @brief A videó rétegeinek próbája: a kép a webes felület alatt van-e, a felület fölötte látszik-e, és a helye pontos-e.
 *        A valódi VideoSurface-t és a valódi WebView2-ablakot használja; a filmet egy színt váltó utánzat adja, libmpv nem
 *        kell hozzá. Hangot nem ad, a motorhoz nem kapcsolódik, a felhasználó fájljaihoz nem nyúl.
 *
 * Bejelentkezett asztalon kell futnia (a távoli parancssor munkamenetében nincs asztali kép). Néhány másodpercre a jobb alsó
 * sarokban megnyit egy kis ablakot, amely nem veszi el a fókuszt, a saját képpontjait visszaolvassa, és magától bezárul.
 *   video_layer_check.exe [napló]      kilépési kód: 0 rendben, 1 hiba, 2 a próba itt nem végezhető el
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>

#include <d3d11.h>

#include <atomic>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define WEBVIEW_MSWEBVIEW2_BUILTIN_IMPL 1
#include "webview/webview.h"

#include "../gui/video_surface_win.hpp"

namespace {

FILE* g_log = nullptr;
int g_fail = 0;
void check(bool ok, const char* what, COLORREF got = 0) {
    std::fprintf(g_log, "  [%s] %s (%d, %d, %d)\n", ok ? "OK" : "HIBA", what, GetRValue(got), GetGValue(got), GetBValue(got));
    std::fflush(g_log);
    if (!ok) ++g_fail;
}

// ---- utánzott film: minden kocka egyszínű; a szín a tesztből állítható
struct Fake {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    void (*update)(void*) = nullptr;
    void* arg = nullptr;
    std::atomic<uint32_t> color{ 0xFF00FF };
    std::atomic<int> frames{ 0 }, skipped{ 0 }, w{ 0 }, h{ 0 };
    std::atomic<bool> quit{ false };
    std::mutex m;
    std::thread th;
} g_film;

int createRc(aq_mpv::RenderContext** r, aq_mpv::Handle*, aq_mpv::RenderParam* p) {
    for (; p->type; ++p)
        if (p->type == aq_mpv::kD3d11Init) g_film.dev = static_cast<ID3D11Device*>(static_cast<aq_mpv::D3d11Init*>(p->data)->device);
    if (!g_film.dev) return -18;
    g_film.dev->GetImmediateContext(&g_film.ctx);
    *r = reinterpret_cast<aq_mpv::RenderContext*>(&g_film);
    return 0;
}
void setUpdate(aq_mpv::RenderContext*, void (*fn)(void*), void* a) {
    std::lock_guard<std::mutex> l(g_film.m);
    g_film.update = fn;
    g_film.arg = a;
}
uint64_t updated(aq_mpv::RenderContext*) { return aq_mpv::kUpdateFrame; }
int render(aq_mpv::RenderContext*, aq_mpv::RenderParam* p) {
    ID3D11Texture2D* t = nullptr;
    bool skip = false;
    for (; p->type; ++p) {
        if (p->type == aq_mpv::kD3d11Fbo) t = static_cast<ID3D11Texture2D*>(static_cast<aq_mpv::D3d11Fbo*>(p->data)->tex);
        if (p->type == aq_mpv::kSkipRendering) skip = *static_cast<int*>(p->data) != 0;
    }
    if (skip) { ++g_film.skipped; return 0; }
    D3D11_TEXTURE2D_DESC d{};
    t->GetDesc(&d);
    g_film.w = static_cast<int>(d.Width);
    g_film.h = static_cast<int>(d.Height);
    if (!(d.BindFlags & D3D11_BIND_RENDER_TARGET) || d.Usage != D3D11_USAGE_DEFAULT || d.SampleDesc.Count != 1) return -1;   // a libmpv kikötései
    ID3D11RenderTargetView* v = nullptr;
    if (FAILED(g_film.dev->CreateRenderTargetView(t, nullptr, &v))) return -1;
    const uint32_t c = g_film.color;
    const float k[4] = { static_cast<float>(c >> 16 & 255) / 255.0f, static_cast<float>(c >> 8 & 255) / 255.0f, static_cast<float>(c & 255) / 255.0f, 1.0f };
    g_film.ctx->ClearRenderTargetView(v, k);
    v->Release();
    ++g_film.frames;
    return 0;
}
void freeRc(aq_mpv::RenderContext*) { if (g_film.ctx) g_film.ctx->Release(); g_film.ctx = nullptr; }
const char* errorText(int) { return "utánzott hiba"; }

COLORREF pixel(HWND w, int x, int y) {
    POINT p{ x, y };
    ClientToScreen(w, &p);
    const HDC dc = GetDC(nullptr);
    const COLORREF c = GetPixel(dc, p.x, p.y);
    ReleaseDC(nullptr, dc);
    return c;
}
bool close(COLORREF a, uint32_t rgb) {
    const auto d = [](int x, int y) { return x > y ? x - y : y - x; };
    return d(GetRValue(a), rgb >> 16 & 255) < 12 && d(GetGValue(a), rgb >> 8 & 255) < 12 && d(GetBValue(a), rgb & 255) < 12;
}

/** A lap: zöld felület, benne egy átlátszó lyuk, azon egy kék gomb. A helyek CSS-képpontban. */
constexpr const char* kPage = R"HTML(<!doctype html><html style="background:transparent"><body style="margin:0;background:transparent;overflow:hidden">
<style>.z{position:absolute;background:rgb(0,160,0)}</style>
<div class=z style="left:0;top:0;width:100%;height:60px"></div><div class=z style="left:0;top:260px;width:100%;height:2000px"></div>
<div class=z style="left:0;top:60px;width:80px;height:200px"></div><div class=z style="left:480px;top:60px;width:4000px;height:200px"></div>
<button id=g style="position:absolute;left:100px;top:200px;width:120px;height:40px;border:0;background:rgb(0,0,220)" onclick="clicked('')"></button>
</body></html>)HTML";

struct Step { int waitMs; std::function<void()> run; };
std::vector<Step> g_steps;
size_t g_next = 0;
std::function<void()> g_done;
void CALLBACK step(HWND w, UINT, UINT_PTR id, DWORD) {
    KillTimer(w, id);
    g_steps[g_next].run();
    if (++g_next < g_steps.size()) SetTimer(w, 1, static_cast<UINT>(g_steps[g_next].waitMs), step);
    else g_done();
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR arg, int) {
    g_log = arg && *arg ? _wfopen(arg, L"w") : stdout;
    if (!g_log) return 2;
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    if (session == 0) { std::fprintf(g_log, "A 0. munkamenetben nincs asztal: a próba itt nem végezhető el.\n"); return 2; }
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER", (std::wstring(tmp) + L"aq-video-reteg").c_str());

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int rc = 0;
    try {
        // saját ablak: a webview könyvtáré előtérbe kerülne, és elvenné a fókuszt
        constexpr int kW = 600, kH = 340;
        RECT area{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
        const int x0 = area.right - kW - 8, y0 = area.bottom - kH - 8;
        const HWND win = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, x0, y0, kW, kH, nullptr, nullptr, inst, nullptr);
        ShowWindow(win, SW_SHOWNOACTIVATE);
        webview::webview w(false, const_cast<HWND*>(&win));
        g_done = [&] { w.terminate(); };
        // idegen ablakban a webview könyvtár a gyerekablakát nem méretezi
        const HWND widget = static_cast<HWND>(w.widget().value());
        SetWindowPos(widget, nullptr, 0, 0, kW, kH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        const auto view = static_cast<ICoreWebView2Controller*>(w.browser_controller().value());
        view->put_ZoomFactor(96.0 / GetDpiForWindow(win));   // egy lap-képpont egy valódi képpont
        ICoreWebView2Controller2* v2 = nullptr;
        view->QueryInterface(IID_ICoreWebView2Controller2, reinterpret_cast<void**>(&v2));
        std::atomic<bool> clicked{ false };
        w.bind("clicked", [&](const std::string&) -> std::string { clicked = true; return "null"; });
        w.set_html(kPage);

        aq_mpv::Api api;
        api.error_string = errorText;
        api.render_context_create = createRc;
        api.render_context_set_update_callback = setUpdate;
        api.render_context_update = updated;
        api.render_context_render = render;
        api.render_context_free = freeRc;
        aq_video::VideoSurface surface;
        std::string why;
        if (!surface.start(win, api, nullptr, LUID{}, why)) { std::fprintf(g_log, "  [HIBA] a rajzolás nem indult: %s\n", why.c_str()); return 1; }
        g_film.th = std::thread([] {   // 60 kép/mp
            while (!g_film.quit) {
                { std::lock_guard<std::mutex> l(g_film.m); if (g_film.update) g_film.update(g_film.arg); }
                Sleep(16);
            }
        });

        const auto px = [](int v) { return v; };
        const auto at = [&](int x, int y) { return pixel(win, px(x), px(y)); };
        const auto rect = [&](int x, int y, int cw, int ch) { return RECT{ px(x), px(y), px(x + cw), px(y + ch) }; };
        HWND out = nullptr;
        int before = 0;
        g_steps = {
            { 1500, [&] {
                 if (v2) v2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{ 0, 0, 0, 0 });
                 surface.place(true, rect(80, 60, 400, 200));
             } },
            { 700, [&] {
                 check(close(at(300, 120), 0xFF00FF), "a film a lyukban látszik", at(300, 120));
                 check(close(at(82, 62), 0xFF00FF) && close(at(477, 257), 0xFF00FF), "a kép a lyuk sarkáig ér", at(82, 62));
                 check(close(at(40, 120), 0x00A000) && close(at(300, 30), 0x00A000) && close(at(300, 300), 0x00A000), "a felület a kép körül látszik", at(40, 120));
                 check(close(at(160, 220), 0x0000DC), "a gomb a film fölött van", at(160, 220));
                 check(g_film.w == px(480) - px(80) && g_film.h == px(260) - px(60), "a képlánc mérete a hely valódi képpontszáma");
                 g_film.color = 0xFFA000;
             } },
            { 400, [&] {
                 check(close(at(300, 120), 0xFFA000), "a film halad: az új kocka látszik", at(300, 120));
                 surface.place(true, rect(80, 60, 200, 100));
             } },
            { 400, [&] {
                 check(close(at(180, 100), 0xFFA000), "átméretezve is jó helyen van", at(180, 100));
                 check(close(at(400, 200), 0x000000), "a lyuk kép nélküli része fekete", at(400, 200));
                 // valódi egér helyett ablaküzenet: a tulajdonos egerét nem mozdítjuk
                 HWND c = win;
                 POINT p{ px(160), px(220) };
                 for (HWND n; (n = ChildWindowFromPointEx(c, p, CWP_SKIPINVISIBLE)) && n != c;) { MapWindowPoints(c, n, &p, 1); c = n; }
                 wchar_t cls[64] = L"";
                 GetClassNameW(c, cls, 64);
                 check(wcsncmp(cls, L"Chrome", 6) == 0 || wcsstr(cls, L"D3D"), "az egér alatt a felület van, nem a film");
                 out = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP | WS_VISIBLE, area.right - 328, y0 - 188, 320, 180,
                                       nullptr, nullptr, inst, nullptr);
                 surface.showOut(out, 320, 180);
             } },
            { 500, [&] {
                 check(close(pixel(out, 160, 90), 0xFFA000), "a film a másik ablakban is látszik", pixel(out, 160, 90));
                 check(close(at(180, 100), 0xFFA000), "közben a főablakban is (kicsinyítve)", at(180, 100));
                 check(g_film.w == 320 && g_film.h == 180, "a film a másik ablak méretében készül");
                 surface.hideOut();
                 DestroyWindow(out);
             } },
            { 400, [&] {
                 check(close(at(180, 100), 0xFFA000), "visszatérve a film megint az ablakban van", at(180, 100));
                 surface.setHdr(true);
             } },
            { 400, [&] {
                 check(surface.running(), "10 bites kimenetre váltva is fut");
                 surface.setHdr(false);
                 before = g_film.skipped;
                 surface.place(false, RECT{});
             } },
            { 500, [&] {
                 check(!close(at(180, 100), 0xFFA000), "kikapcsolva a film nem látszik", at(180, 100));
                 check(g_film.skipped > before + 10, "a képkockák közben is fogynak");
                 check(GetForegroundWindow() != win, "az ablak nem vette el a fókuszt");
             } },
        };
        SetTimer(win, 1, static_cast<UINT>(g_steps[0].waitMs), step);
        w.run();
        g_film.quit = true;
        g_film.th.join();
        surface.stop();
        DestroyWindow(win);
        std::fprintf(g_log, "  %d kocka készült\n", g_film.frames.load());
        if (v2) v2->Release();
        rc = g_fail ? 1 : 0;
    } catch (const std::exception& e) {
        std::fprintf(g_log, "  [HIBA] a WebView2-ablak nem indult: %s\n", e.what());
        rc = 1;
    }
    std::fprintf(g_log, "%s: %d hiba\n", rc ? "SIKERTELEN" : "RENDBEN", g_fail);
    std::fclose(g_log);
    return rc;
}
