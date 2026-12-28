/**
 * @file video_film_check.cpp
 * @brief Valódi film a valódi könyvtárral az Aqulify videóablakában (video_window_win.cpp), hang NÉLKÜL (ao=null), motor
 *        nélkül: a lap üzeneteit ez a program adja, az eseményeket és az ablak képét ő nézi. Új könyvtárváltozat felvételekor
 *        és a videó windowsos részének módosítása után érdemes lefuttatni.
 *
 *   video_film_check.exe <munkamappa> <libmpv-2.dll vagy a letöltött .zip> <film> [feliratsáv]
 * ZIP-nél a csomag beállítását is végigjárja (üres adatmappából).
 * A jobb alsó sarokban nyit egy kis ablakot, amely nem veszi el a fókuszt, és legfeljebb 10 másodpercig él. A napló és a saját
 * ablakáról készült képek a munkamappába kerülnek; a felhasználó mappáihoz nem nyúl.
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#define WEBVIEW_MSWEBVIEW2_BUILTIN_IMPL 1
#include "webview/webview.h"

#include "mini_json.hpp"
#include "video_film.hpp"
#include "../gui/video_package_win.hpp"
#include "../gui/video_platform_win.hpp"
#include "../gui/video_window_win.hpp"

namespace json = ee_analyzer::json;
namespace fs = std::filesystem;

namespace {
FILE* g_log = nullptr;
int g_fail = 0;
constexpr int kW = 640, kH = 400, kHoleX = 20, kHoleY = 20, kHoleW = 600, kHoleH = 338;
ULONGLONG g_start = 0;

void say(const std::string& s) { std::fprintf(g_log, "%6llu ms  %s\n", GetTickCount64() - g_start, s.c_str()); std::fflush(g_log); }
void check(bool ok, const std::string& what) { say((ok ? "[OK] " : "[HIBA] ") + what); if (!ok) ++g_fail; }

struct Shot { std::vector<uint32_t> px; };
/** Az ablak saját területe a képernyőről (BGRA); más ablak nem kerülhet rá, mert ez mindig felül van. */
Shot grab(HWND w, const fs::path& file = {}) {
    Shot s;
    s.px.resize(kW * kH);
    RECT r{};
    GetWindowRect(w, &r);
    const HDC dc = GetDC(nullptr), mem = CreateCompatibleDC(dc);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), kW, -kH, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    void* bits = nullptr;
    const HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, kW, kH, dc, r.left, r.top, SRCCOPY);
    GdiFlush();
    std::memcpy(s.px.data(), bits, s.px.size() * 4);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, dc);
    if (!file.empty()) {
        std::vector<unsigned char> rgb(s.px.size() * 3);
        for (size_t i = 0; i < s.px.size(); ++i) { rgb[3 * i] = s.px[i] >> 16; rgb[3 * i + 1] = s.px[i] >> 8; rgb[3 * i + 2] = s.px[i]; }
        const std::string j = aq_video::platform::jpegFromRgb(rgb.data(), kW, kH);
        if (FILE* f = _wfopen(file.c_str(), L"wb")) { std::fwrite(j.data(), 1, j.size(), f); std::fclose(f); }
    }
    return s;
}
/** A lyuk képpontjainak hányada, amely két kép között változott. */
double moved(const Shot& a, const Shot& b) {
    int n = 0;
    for (int y = kHoleY; y < kHoleY + kHoleH; ++y)
        for (int x = kHoleX; x < kHoleX + kHoleW; ++x) {
            const uint32_t p = a.px[y * kW + x], q = b.px[y * kW + x];
            int d = 0;
            for (int s = 0; s < 24; s += 8) d += std::abs(static_cast<int>(p >> s & 255) - static_cast<int>(q >> s & 255));
            n += d > 30;
        }
    return static_cast<double>(n) / (kHoleW * kHoleH);
}
/** A lyuk nem fekete képpontjainak hányada. */
double lit(const Shot& a) {
    int n = 0;
    for (int y = kHoleY; y < kHoleY + kHoleH; ++y)
        for (int x = kHoleX; x < kHoleX + kHoleW; ++x) n += (a.px[y * kW + x] & 0xF0F0F0) != 0;
    return static_cast<double>(n) / (kHoleW * kHoleH);
}

constexpr const char* kPage = R"HTML(<!doctype html><html style="background:transparent"><body style="margin:0;background:transparent;overflow:hidden">
<style>.z{position:absolute;background:rgb(20,30,40)}</style>
<div class=z style="left:0;top:0;width:100%;height:20px"></div><div class=z style="left:0;top:358px;width:100%;height:900px"></div>
<div class=z style="left:0;top:20px;width:20px;height:338px"></div><div class=z style="left:620px;top:20px;width:900px;height:338px"></div>
<div id=s style="position:absolute;left:20px;width:600px;top:310px;text-align:center;color:#fff;font:20px sans-serif;text-shadow:0 0 4px #000"></div>
<script>window.aqVideoEvent=function(e){if(e.event==='subtitle')document.getElementById('s').textContent=e.text}</script></body></html>)HTML";

struct Step { int waitMs; std::function<void()> run; };
std::vector<Step> g_steps;
size_t g_next = 0;
std::function<void()> g_done;
void CALLBACK step(HWND w, UINT, UINT_PTR id, DWORD) {
    KillTimer(w, id);
    if (g_next < g_steps.size()) g_steps[g_next++].run();
    if (g_next < g_steps.size()) SetTimer(w, 1, static_cast<UINT>(g_steps[g_next].waitMs), step);
    else g_done();
}
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    int n = 0;
    LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
    if (n == 3 && wcscmp(a[1], aq_video::kVideoTrialArg) == 0) return aq_video::runVideoTrial(a[2], aq_video::trustedLibs());
    if (n < 4) return 2;
    const fs::path dir = a[1], dll = a[2], film = a[3];
    fs::create_directories(dir);
    g_log = _wfopen((dir / L"film.log").c_str(), L"w");
    if (!g_log) return 2;
    g_start = GetTickCount64();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    aq_video::platform::setDataDir(dir / L"adat");
    std::error_code ec;
    fs::create_directories(dir / L"adat" / L"video");
    const std::string sid = n > 4 ? std::to_string(_wtoi(a[4])) : "0";
    const bool package = dll.extension() == L".zip";
    if (!package && !fs::exists(dir / L"adat" / L"video" / L"libmpv-2.dll")) fs::create_hard_link(dll, dir / L"adat" / L"video" / L"libmpv-2.dll", ec);
    SetEnvironmentVariableW(L"WEBVIEW2_USER_DATA_FOLDER", (dir / L"webview").c_str());

    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    const HWND win = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, area.right - kW - 8, area.bottom - kH - 8,
                                     kW, kH, nullptr, nullptr, inst, nullptr);
    ShowWindow(win, SW_SHOWNOACTIVATE);
    try {
        webview::webview w(false, const_cast<HWND*>(&win));
        g_done = [&] { w.terminate(); };
        SetWindowPos(static_cast<HWND>(w.widget().value()), nullptr, 0, 0, kW, kH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        auto* view = static_cast<ICoreWebView2Controller*>(w.browser_controller().value());
        view->put_ZoomFactor(96.0 / GetDpiForWindow(win));

        json::Value loaded, pos;
        int ended = 0, errors = 0, shots = 0, positions = 0, stopped = 0;
        std::string lastError, subtitle, poster, preview;
        double worst = 0;
        bool playing = false, ready = false;
        std::unique_ptr<aq_video::VideoWindow> v;
        ULONGLONG opened = 0;
        const auto call = [&](const std::string& body) { return v ? v->call("[" + body + "]") : std::string("null"); };
        const auto event = [&](const std::string& s) {
            w.eval("window.aqVideoEvent && window.aqVideoEvent(" + s + ")");
            json::Value e;
            if (!json::parse(s, e)) { check(false, "az esemény nem JSON: " + s); return; }
            const std::string k = e.get("event") ? e.get("event")->stringOr("") : "";
            if (k == "loaded") { loaded = e; if (opened) { say("betöltve " + std::to_string(GetTickCount64() - opened) + " ms alatt: " + s.substr(0, 420)); opened = 0; } }
            else if (k == "position") {
                pos = e;
                ++positions;
                playing = e.get("playing")->b;
                if (playing && positions > 6) worst = std::max(worst, std::abs(e.get("avsyncMs")->numberOr(0)));
            }
            else if (k == "ended") ++ended;
            else if (k == "stopped") ++stopped;
            else if (k == "subtitle") subtitle = e.get("text")->stringOr("");
            else if (k == "snapshot") shots += e.get("ok")->b;
            else if (k == "preview") preview = e.get("src")->stringOr("");
            else if (k == "error") { ++errors; lastError = s; say(s); }
            else if (k == "screens") {
                const std::string info = call("{\"op\":\"init\"}");
                say("képességek: " + info);
                ready = info.find("\"ready\":true") != std::string::npos;
                check(ready, "a valódi könyvtár betöltődött és elindult");
                check(info.find("\"h264\"") != std::string::npos && info.find("\"hevc\"") != std::string::npos && info.find("\"eac3\"") != std::string::npos &&
                      info.find("\"dts\"") != std::string::npos && info.find("\"truehd\"") != std::string::npos && info.find("\"av1\"") != std::string::npos,
                      "H.264, H.265, AV1, E-AC-3, DTS és TrueHD dekóder is van benne");
            }
        };
        v = std::make_unique<aq_video::VideoWindow>(win, view, event, [](const std::string& s) { say(s); },
                                                    std::vector<std::pair<std::string, std::string>>{ { "ao", "null" }, { "log-file", (aq_video::u8Text(dir / L"mpv.log")) } });
        w.set_html(kPage);
        const std::string path = aq_video::Film::quote(aq_video::u8Text(film));
        const auto at = [&] { return pos.get("position") ? pos.get("position")->numberOr(-1) : -1.0; };
        const auto num = [](const json::Value& x, const char* k) { return x.get(k) ? x.get(k)->numberOr(-1) : -1.0; };
        Shot s1, s2;
        double p1 = 0;
        std::vector<std::string> installed;
        if (package) {
            v->packageInfo([&](const std::string& s) { say("csomag: " + s); check(s.find("\"missing\"") != std::string::npos, "üres adatmappa: a csomag hiányzik"); });
            v->usePackage(dll.wstring());
            for (int i = 0; i < 2; ++i) v->packageInstall([&](const std::string& s) { installed.push_back(s); say("beállítás: " + s); });
        }
        g_steps = {
            { 1200, [&] {
                 if (package && ready && installed.size() == 2) check(installed[0] == "{\"result\":\"ok\"}" && installed[1] == installed[0], "a csomag beállítva, két egyidejű kérésre is; újraindítás nem kellett");
                 if (!ready && GetTickCount64() - g_start < 40000) { g_next = 0; return; }   // a könyvtár ellenőrzése még tart
                 call("{\"op\":\"rect\",\"x\":20,\"y\":20,\"w\":600,\"h\":338,\"shown\":true}");
                 opened = GetTickCount64();
                 call("{\"op\":\"open\",\"token\":1,\"path\":" + path + ",\"start\":0,\"paused\":false,\"device\":\"\",\"aid\":0,\"sid\":" + sid + ",\"screen\":\"\"}");
             } },
            { 1500, [&] {
                 s1 = grab(win, dir / L"1-megy.jpg");
                 p1 = at();
                 check(num(loaded, "width") > 0 && lit(s1) > 0.3, "van kép (" + std::to_string(lit(s1)) + ")");
                 check(playing && p1 > 0.2, "a film halad: " + std::to_string(p1) + " mp");
                 say("dekódolás: " + (loaded.get("hwdec") ? loaded.get("hwdec")->stringOr("") : "?") + ", kodek: " + loaded.get("vcodec")->stringOr(""));
             } },
            { 700, [&] {
                 s2 = grab(win);
                 check(moved(s1, s2) > 0.005, "a kép mozog (" + std::to_string(moved(s1, s2)) + ")");
                 call("{\"op\":\"cmd\",\"token\":1,\"action\":\"pause\"}");
             } },
            { 400, [&] { s1 = grab(win); p1 = at(); } },
            { 500, [&] {
                 s2 = grab(win);
                 check(!playing && moved(s1, s2) < 0.001 && std::abs(at() - p1) < 0.05, "szünetben áll a kép");
                 call("{\"op\":\"cmd\",\"token\":1,\"action\":\"snapshot\"}");
                 call("{\"op\":\"cmd\",\"token\":1,\"action\":\"seek\",\"position\":6.5}");
             } },
            { 700, [&] {
                 s1 = grab(win, dir / L"2-tekerve.jpg");
                 check(std::abs(at() - 6.5) < 0.1 && moved(s1, s2) > 0.005, "tekerés szünetben: " + std::to_string(at()) + " mp, a kép az új helyé");
                 call("{\"op\":\"preview\",\"t\":3}");
                 call("{\"op\":\"cmd\",\"token\":1,\"action\":\"play\",\"position\":6.5}");
             } },
            { 900, [&] {
                 s1 = grab(win, dir / L"3-folytatva.jpg");
                 check(playing && at() > 6.7, "folytatás: " + std::to_string(at()) + " mp");
                 say("felirat: „" + subtitle + "”, legnagyobb jelzett eltérés " + std::to_string(worst) + " ms, eldobott képkocka " + std::to_string(static_cast<int>(num(pos, "dropped"))));
                 // más méret, mint amikor teljes képernyőre vált (itt csak kisebb: a próbaablak nem nőhet meg)
                 call("{\"op\":\"rect\",\"x\":20,\"y\":20,\"w\":300,\"h\":169,\"shown\":true}");
             } },
            { 500, [&] {
                 s2 = grab(win, dir / L"4-kisebb.jpg");
                 const uint32_t c = s2.px[300 * kW + 500] & 0xFFFFFF;
                 check(c == 0, "átméretezés: a kép az új helyen van, a többi fekete");
                 call("{\"op\":\"rect\",\"x\":20,\"y\":20,\"w\":600,\"h\":338,\"shown\":true}");
                 check(shots == 1, "a pillanatkép elkészült");
                 check(preview.size() > 1000, "az idővonal kis képe elkészült (" + std::to_string(preview.size()) + " bájt)");
             } },
            { 500, [&] {
                 grab(win, dir / L"5-vege.jpg");
                 call("{\"op\":\"cmd\",\"token\":1,\"action\":\"stop\"}");
             } },
            { 400, [&] {
                 check(stopped == 1 && errors == 0, "leállítás visszajelezve, hiba nem volt");
                 check(!fs::exists(dir / L"adat" / L"video-fut"), "az összeomlás-jel törlődött");
             } },
        };
        SetTimer(win, 1, static_cast<UINT>(g_steps[0].waitMs), step);
        w.run();
        v.reset();
        say("lezárva");
        DestroyWindow(win);
    } catch (const std::exception& e) {
        check(false, std::string("a WebView2-ablak nem indult: ") + e.what());
    }
    std::fprintf(g_log, "%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    std::fclose(g_log);
    return g_fail ? 1 : 0;
}
