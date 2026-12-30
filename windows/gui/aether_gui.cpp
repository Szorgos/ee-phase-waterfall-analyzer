/**
 * @file aether_gui.cpp
 * @brief Aqulify grafikus felület saját ablakban (WebView2).
 *
 * Az 5.0 felületet (gui\gui5\index.html) egy beágyazott WebView2 (Chromium) vezérlőben jeleníti meg,
 * böngészőfülek és címsor nélkül. A régi (4.x) felület megszűnt (2026-12-21); a gui5 a közös fájlokat
 * (gui_i18n.js stb.) a szülő gui\ mappából olvassa, ezért a virtuális cím a gui\ mappára mutat.
 * A felület ugyanúgy a motor WebSocket-hídján (127.0.0.1) kommunikál.
 * A fájlokat a "https://aqulify.local/" virtuális címről szolgálja ki (biztonságos eredet,
 * a localStorage és a fájlválasztó rendesen működik).
 *
 * Ha a gépen nincs WebView2 futtatókörnyezet, a felület az alapértelmezett böngészőben nyílik meg.
 * Egyszerre egy ablak: a második indítás az előzőt hozza előtérbe.
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>

#include <string>

/** A beágyazott böngésző adatmappája a következő ablakhoz; a webview.h az ablak létrehozásakor olvassa ki. */
static std::wstring g_browserDataDir;
#define WEBVIEW_DATA_FOLDER g_browserDataDir
#define WEBVIEW_MSWEBVIEW2_BUILTIN_IMPL 1
#include "webview/webview.h"

#include <shlobj.h>

#include <cstdio>
#include <memory>

#include "aq_i18n.hpp"
#include "aq_window_close.hpp"
#include "aq_window_fullscreen.hpp"
#include "bridge_key.hpp"
#include "open_files_win.hpp"
#include "external_url_allow.hpp"
#include "../common/browser_data.hpp"
#include "../common/eqapo_paths.hpp"
#include "../common/gui_window.hpp"
#include "keep_awake.hpp"
#include "video_package_win.hpp"
#include "video_window_win.hpp"
#include "window_fullscreen.hpp"

namespace {

/** Hibanapló a felülethez: %LOCALAPPDATA%\Aqulify\gui.log (miért nem indult a saját ablak). */
void guiLog(const std::string& msg) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) || !p) return;
    std::wstring dir = std::wstring(p) + L"\\Aqulify";
    CoTaskMemFree(p);
    CreateDirectoryW(dir.c_str(), nullptr);
    FILE* f = _wfopen((dir + L"\\gui.log").c_str(), L"a");
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(f, "%04u-%02u-%02u %02u:%02u:%02u %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, msg.c_str());
    std::fclose(f);
}

#ifndef AQULIFY_VERSION
#define AQULIFY_VERSION "0.0.0"
#endif
constexpr const wchar_t* kTitle = L"Aqulify";
constexpr const char* kTitleUtf8 = "Aqulify " AQULIFY_VERSION;   // az ablak címsora a verziószámmal
constexpr const wchar_t* kVirtualHost = L"aqulify.local";
constexpr const char* kPageOrigin = "https://aqulify.local";
constexpr const char* kStartUrl = "https://aqulify.local/gui5/index.html";
constexpr const wchar_t* kStartFile = L"\\gui5\\index.html";   // a gui\ mappához képest

std::wstring exeDirectory() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf, n);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring(L".") : p.substr(0, slash);
}

bool fileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/** A felület mappája, amelyben a gui5\index.html van (telepítve: <exe>\gui). */
std::wstring findGuiFolder() {
    const std::wstring dir = exeDirectory();
    for (const std::wstring& d : { dir + L"\\gui", dir, dir + L"\\.." }) {
        if (fileExists(d + kStartFile)) return d;
    }
    return {};
}

std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

/**
 * Tartalék WebView2 nélkül: a felület saját alkalmazásablakban az Edge-dzsel (--app: nincsenek fülek és
 * címsor), és csak ha az sem indul, az alapértelmezett böngészőben.
 */
int openInBrowser(const std::wstring& guiFolder) {
    if (guiFolder.empty()) {
        aq_i18n::init();
        MessageBoxW(nullptr, aq_i18n::trw(aq_i18n::Msg::gui_filesMissing).c_str(), kTitle, MB_ICONERROR | MB_OK);
        return 1;
    }
    std::wstring html = guiFolder + kStartFile;
    std::wstring url = L"file:///" + html;
    for (auto& c : url) if (c == L'\\') c = L'/';
    // A helyi kulcsot egy indítólap adja tovább (bridge_key.hpp): így nem kerül a parancssorba
    std::string keyErr;
    if (const auto page = ee_analyzer::bridge_key::launchPage(toUtf8(url), keyErr); !page.empty()) {
        html = page.wstring();
        url = L"file:///" + html;
        for (auto& c : url) if (c == L'\\') c = L'/';
    } else {
        guiLog("Az indítólap nem írható (" + keyErr + "); a felület így nem tud csatlakozni a motorhoz.");
    }
    const std::wstring args = L"--app=\"" + url + L"\" --start-maximized --window-size=1480,940";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"msedge.exe", args.c_str(), nullptr, SW_SHOWMAXIMIZED)) > 32)
        return 0;
    ShellExecuteW(nullptr, L"open", html.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return 0;
}

/** A már nyitott ablakunk (bármelyik verzióé); nullptr: nincs. */
HWND findExistingWindow() { return ee_analyzer::win::nextGuiWindow(nullptr); }

/** Ha már nyitva van egy ablakunk, előtérbe hozzuk. */
bool activateExistingWindow() {
    const HWND w = findExistingWindow();
    if (!w) return false;
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    else ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    return true;
}

/** A fájlok átadása a futó ablaknak. Ha az még csak most indul, legfeljebb 10 másodpercig várunk rá. */
bool handOver(const aq_open::Request& r) {
    for (int i = 0; i < 100; ++i, Sleep(100))
        if (const HWND w = findExistingWindow(); w && aq_open::sameUser(w) && aq_open::send(w, r.files)) return true;
    return false;
}

/** Fut-e a motor (vagy még tart a leállása). Ha a jele létezik, de nem nyitható meg (emelt jogú motor), akkor is igen. */
bool engineRunning() {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\AqulifyEngine");
    if (!m) return GetLastError() != ERROR_FILE_NOT_FOUND;
    CloseHandle(m);
    return true;
}

/** Fájllal indítva a motor még nem biztos, hogy fut: ilyenkor az ablak indítja el, a háttérben. */
void ensureEngine() {
    if (engineRunning()) return;
    const std::wstring dir = exeDirectory(), exe = dir + L"\\Aqulify.exe";
    std::wstring cmd = L"\"" + exe + L"\" --background";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        guiLog("A motor nem indítható (Windows-hibakód " + std::to_string(GetLastError()) + ").");
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

/** A címsor a felület témáját követi; régebbi Windowson (10) csak a sötét / világos mód hat, a szín nem. */
void setTitlebarTheme(HWND hwnd, bool light) {
    const BOOL dark = light ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    // Windows 11: a címsor a felület fejlécének színét kapja
    const COLORREF caption = light ? RGB(233, 238, 244) : RGB(10, 15, 21);
    const COLORREF text = light ? RGB(15, 23, 42) : RGB(232, 238, 244);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof(text));
}

void styleWindow(HWND hwnd) {
    // Ikon a saját erőforrásból (1-es ICON)
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (HICON big = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                    GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0)))
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
    if (HICON small = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                      GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0)))
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
    setTitlebarTheme(hwnd, false);   // a felület betöltése után a saját témája szerint (aetherSetTheme)
}

/** A WebView2 háttere betöltés előtt is a felület háttérszíne (nincs fehér villanás). */
void setWebViewBackground(webview::webview& w) {
    auto res = w.browser_controller();
    if (!res.ok()) return;
    auto* controller = static_cast<ICoreWebView2Controller*>(res.value());
    ICoreWebView2Controller2* controller2 = nullptr;
    if (SUCCEEDED(controller->QueryInterface(IID_ICoreWebView2Controller2, reinterpret_cast<void**>(&controller2)))
        && controller2) {
        controller2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{ 255, 10, 15, 21 });
        controller2->Release();
    }
}

/** A gui mappa kiszolgálása a https://aqulify.local/ virtuális címen. */
bool mapVirtualHost(webview::webview& w, const std::wstring& folder) {
    auto res = w.browser_controller();
    if (!res.ok()) return false;
    auto* controller = static_cast<ICoreWebView2Controller*>(res.value());
    ICoreWebView2* core = nullptr;
    if (FAILED(controller->get_CoreWebView2(&core)) || !core) return false;
    bool ok = false;
    ICoreWebView2_3* core3 = nullptr;
    if (SUCCEEDED(core->QueryInterface(IID_ICoreWebView2_3, reinterpret_cast<void**>(&core3))) && core3) {
        ok = SUCCEEDED(core3->SetVirtualHostNameToFolderMapping(kVirtualHost, folder.c_str(),
                                                                COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW));
        core3->Release();
    }
    // A böngésző saját gyorsbillentyűi (Ctrl+P nyomtatás, F5 stb.) maradnak; a jobb klikkes menü is
    core->Release();
    return ok;
}


/** JS-ből hívható külső link (pl. támogatás): csak engedélyezett https címeket nyit meg a rendszer böngészőjében. */
std::string allowedExternalUrl(const std::string& req) {
    // req: JSON tömb, pl. ["https://revolut.me/gergoqhg6"]
    const size_t a = req.find('"');
    const size_t b = a == std::string::npos ? std::string::npos : req.find('"', a + 1);
    if (b == std::string::npos) return {};
    const std::string url = req.substr(a + 1, b - a - 1);
    return aqulify::isAllowedExternalUrl(url) ? url : std::string{};
}

/** Az ablak látható kerete (árnyék nélkül), képernyő-koordinátában. */
RECT visibleFrame(HWND h) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, 9 /* DWMWA_EXTENDED_FRAME_BOUNDS */, &r, sizeof(r)))) GetWindowRect(h, &r);
    return r;
}

BOOL CALLBACK addMonitor(HMONITOR, HDC, LPRECT r, LPARAM rgn) {
    HRGN m = CreateRectRgnIndirect(r);
    CombineRgn(reinterpret_cast<HRGN>(rgn), reinterpret_cast<HRGN>(rgn), m, RGN_OR);
    DeleteObject(m);
    return TRUE;
}

/**
 * Teljesen eltakarja-e az ablakot a felette lévő ablakok (vagy a képernyőkön kívül van-e). A WebView2 ezt nem
 * jelzi a lapnak (csak a kis méretre tételt), ezért a felület takart ablakban is rajzolna. Nem takar: a rejtett, a
 * kis méretre tett, a más virtuális asztalon lévő (DWM „cloaked”), az átkattintható (WS_EX_TRANSPARENT, pl. a
 * képernyőfedők) és az áttetsző réteges ablak.
 */
bool isOccluded(HWND self) {
    if (!IsWindowVisible(self) || IsIconic(self)) return false;   // a kis méretre tételt a WebView2 maga jelzi
    const RECT fr = visibleFrame(self);
    HRGN left = CreateRectRgnIndirect(&fr);
    HRGN screens = CreateRectRgn(0, 0, 0, 0);
    EnumDisplayMonitors(nullptr, nullptr, addMonitor, reinterpret_cast<LPARAM>(screens));
    CombineRgn(left, left, screens, RGN_AND);                        // csak a képernyőn lévő rész számít
    DeleteObject(screens);
    RECT box{};
    int kind = GetRgnBox(left, &box);
    for (HWND h = GetWindow(self, GW_HWNDPREV); h && kind != NULLREGION; h = GetWindow(h, GW_HWNDPREV)) {
        if (!IsWindowVisible(h) || IsIconic(h)) continue;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof(cloaked))) && cloaked) continue;
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if (ex & WS_EX_TRANSPARENT) continue;
        if (ex & WS_EX_LAYERED) {
            BYTE alpha = 255;
            DWORD flags = 0;
            if (GetLayeredWindowAttributes(h, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha < 255) continue;
        }
        const RECT r = visibleFrame(h);
        if (r.right <= r.left || r.bottom <= r.top) continue;
        HRGN cover = CreateRectRgnIndirect(&r);
        kind = CombineRgn(left, left, cover, RGN_DIFF);
        DeleteObject(cover);
    }
    kind = GetRgnBox(left, &box);
    DeleteObject(left);
    return kind == NULLREGION;
}

webview::webview* g_view = nullptr;
HWND g_viewHwnd = nullptr;
bool g_occluded = false;

/** Fél másodpercenként: ha a takarás változott, a lap leállítja / folytatja a vízesés rajzolását. */
void CALLBACK occlusionTimer(HWND, UINT, UINT_PTR, DWORD) {
    if (!g_view || !g_viewHwnd) return;
    const bool occ = isOccluded(g_viewHwnd);
    if (occ == g_occluded) return;
    g_occluded = occ;
    g_view->eval(occ ? "window.aqSetOccluded && window.aqSetOccluded(true)"
                     : "window.aqSetOccluded && window.aqSetOccluded(false)");
}

// ---------------------------------------------------------------- Teljes képernyő
// A felület kérésére (aetherWindowFullscreen): állapot az aq_window_fullscreen.hpp-ban, maga az ablak a
// window_fullscreen.hpp-ban. Lejátszás közben, teljes képernyőn a kijelző sem sötétül el (aetherKeepDisplayAwake).
aq_window_fullscreen::Controller g_fullscreen;
aq_win_fullscreen::BorderlessWindow g_borderless;
/** Videó az ablakban (video_window_win.hpp); az ablak előtt szűnik meg. */
std::unique_ptr<aq_video::VideoWindow> g_video;
bool g_displayAsked = false;   // a felület kérése: lejátszás közben ne sötétüljön el a kijelző

int64_t nowMs() { return static_cast<int64_t>(GetTickCount64()); }

void applyFullscreen(HWND hwnd, aq_window_fullscreen::Step s) {
    bool notify = s.notifyExit;
    const bool was = g_borderless.active();
    if (s.command >= 0) {
        if (s.command == 1) {
            if (g_borderless.enter(hwnd)) g_fullscreen.windowChanged(true, nowMs());
            else notify = g_fullscreen.enterFailed().notifyExit;
        } else {
            g_borderless.leave(hwnd);
            g_fullscreen.windowChanged(false, nowMs());
        }
        // A billentyűzet a felületnél marad (Esc, Szóköz)
        if (g_view && GetForegroundWindow() == hwnd)
            if (auto c = g_view->browser_controller(); c.ok())
                static_cast<ICoreWebView2Controller*>(c.value())->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
    if (notify && g_view) g_view->eval(aq_window_fullscreen::kExitEventJs);
    if (g_video && g_borderless.active() != was) g_video->windowFullscreen(!was);
    // másik kijelzőn vagy a kisablakban futó filmnél az ablak nem teljes képernyős, de a kijelző akkor sem sötétülhet el
    const bool outside = g_video && ((g_displayAsked && g_video->onOtherScreen()) || g_video->miniPlaying());
    if (const bool awake = outside || g_fullscreen.displayAwake(); awake != ee_analyzer::keepawake::requests().display)
        ee_analyzer::keepawake::setDisplay(awake);
}

// ---------------------------------------------------------------- Ablak bezárása
// A bezárás gombra a felület kérdez (tálcára / bezárás), és az ablak a válaszára zár; ha a felület nem jelez, magától
// zárul, a motor pedig fut tovább a tálcán (aq_window_close.hpp).
constexpr UINT_PTR kCloseTimerId = 0xA0C2;
WNDPROC g_origWndProc = nullptr;
aq_window_close::Controller g_winClose;

void CALLBACK closeTimer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    KillTimer(hwnd, id);
    if (g_winClose.expired(g_winClose.ticket())) PostMessageW(hwnd, WM_CLOSE, 0, 0);   // az új kérdés SetTimer-e a régit leváltja
}

// „Megnyitás ezzel”: a lapra váró fájlok (open_files_win.hpp)
aq_open::Inbox g_opened;
aq_open::Checker g_openCheck;
aq_open::Request g_asked;   // amivel ezt a példányt indították
constexpr UINT_PTR kOpenTimerId = 0xA0C3;
constexpr UINT kOpenChecked = WM_APP + 0x4F;

void CALLBACK openTimer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    KillTimer(hwnd, id);
    if (g_view) g_view->eval("window.aqOpenPending && window.aqOpenPending()");   // ha a lap még tölt, kapcsolódáskor magától kéri
}

LRESULT CALLBACK closeWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COPYDATA) {
        aq_open::Request r;
        if (!aq_open::sameUser(reinterpret_cast<HWND>(wp)) || !aq_open::unpack(reinterpret_cast<const COPYDATASTRUCT*>(lp), r)) return FALSE;
        g_openCheck.start(hwnd, kOpenChecked, std::move(r));
        return TRUE;
    }
    if (msg == kOpenChecked) {
        for (const aq_open::Request& r : g_openCheck.collect()) {
            g_opened.put(r);
            SetTimer(hwnd, kOpenTimerId, aq_open::Inbox::kGatherMs, openTimer);
        }
        return 0;
    }
    const bool exiting = msg == ee_analyzer::win::guiExitMessage();   // a tálca „Kilépés” pontja
    if (exiting && !IsWindowEnabled(hwnd)) return 0;                  // nyitott fájlválasztó alól az ablak nem zárható be
    if ((msg == WM_CLOSE || exiting) && g_view) {
        using namespace aq_window_close;
        const auto act = exiting ? g_winClose.exit() : g_winClose.request();
        if (act == Controller::Action::ask) {
            g_view->eval(askScript(exiting ? Engine::exiting : engineRunning() ? Engine::running : Engine::stopped));
            SetTimer(hwnd, kCloseTimerId, kAnswerMs, closeTimer);
        }
        if (exiting || act != Controller::Action::close) return 0;
    }
    if (msg == WM_DESTROY) g_video.reset();   // a film és a képréteg az ablak előtt
    const LRESULT r = CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
    g_borderless.afterMessage(hwnd, msg, lp);
    if (g_video) g_video->afterMessage(msg);
    return r;
}

/** A motor leállítása a tálcaablakán át (ugyanaz, mint a tálcamenü „Kilépés” pontja), ha még fut. */
void quitEngineWindow() {
    if (HWND eng = FindWindowW(L"AqulifyEngineWnd", nullptr)) PostMessageW(eng, WM_CLOSE, 0, 0);
}

} // namespace

/** A felület WebView2 ablakban; kivételt dob, ha a WebView2 nem indítható. */
/** JSON sztringgé alakítás (idézőjelek és visszaperjelek védelmével). */
std::string jsonQuoteUtf8(const std::wstring& w) {
    if (w.empty()) return "null";
    const std::string s = toUtf8(w);
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

/** Natív Windows mappa- vagy zenefájl-választó párbeszédablak (IFileOpenDialog). */
std::wstring pickPathDialog(HWND owner, bool pickFolder) {
    std::wstring result;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg)
        return result;
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        opts |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
        if (pickFolder) opts |= FOS_PICKFOLDERS;
        else opts |= FOS_FILEMUSTEXIST;
        dlg->SetOptions(opts);
    }
    if (!pickFolder) {
        const COMDLG_FILTERSPEC spec[] = {
            { L"Audio (*.flac;*.wav;*.wv;*.mp3;*.ogg;*.opus;*.m4a;*.aac;*.alac;*.aiff)", L"*.flac;*.wav;*.wv;*.mp3;*.mp2;*.ogg;*.opus;*.m4a;*.aac;*.alac;*.aiff;*.aif;*.ape;*.dsf;*.dff" },
            { L"*.*", L"*.*" }
        };
        dlg->SetFileTypes(2, spec);
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR psz = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                result = psz;
                CoTaskMemFree(psz);
            }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}

void runWindow(const std::wstring& guiFolder) {
    webview::webview w(false, nullptr);
    w.set_title(kTitleUtf8);
    w.set_size(1480, 940, WEBVIEW_HINT_NONE);
    w.set_size(1000, 640, WEBVIEW_HINT_MIN);

    auto win = w.window();
    const HWND hwnd = win.ok() ? static_cast<HWND>(win.value()) : nullptr;
    if (hwnd) {
        styleWindow(hwnd);
        ShowWindow(hwnd, SW_SHOWMAXIMIZED);
    }
    setWebViewBackground(w);

    w.bind("aetherPickFolder", [hwnd](const std::string&) -> std::string {
        return jsonQuoteUtf8(pickPathDialog(hwnd, true));
    });
    w.bind("aqTakeOpenFiles", [](const std::string&) -> std::string { return g_opened.take(GetTickCount64(), jsonQuoteUtf8); });
    w.bind("aetherPickAudioFile", [hwnd](const std::string&) -> std::string {
        return jsonQuoteUtf8(pickPathDialog(hwnd, false));
    });

    // A felület témája (req: ["light"] vagy ["dark"]): a címsor ugyanazt a színt kapja
    w.bind("aetherSetTheme", [hwnd](const std::string& req) -> std::string {
        if (hwnd) setTitlebarTheme(hwnd, req.find("\"light\"") != std::string::npos);
        return "null";
    });
    w.bind("aetherOpenUrl", [](const std::string& req) -> std::string {
        const std::string url = allowedExternalUrl(req);
        if (!url.empty()) {
            const int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
            std::wstring wurl(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wurl.data(), n);
            ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        return "null";
    });
    // Burn-in alatt a gép ne aludjon el (a kijelző elalhat): a felület kéri és oldja fel
    w.bind("aetherKeepAwake", [](const std::string& req) -> std::string {
        ee_analyzer::keepawake::set(req.find("true") != std::string::npos);
        return "null";
    });
    // Teljes képernyő (req: [true] / [false]) és alatta, lejátszás közben a kijelző ébren tartása
    w.bind("aetherWindowFullscreen", [hwnd](const std::string& req) -> std::string {
        const int on = aq_window_fullscreen::parseRequest(req);
        if (hwnd && on >= 0) applyFullscreen(hwnd, g_fullscreen.pageRequest(on == 1, nowMs()));
        return "null";
    });
    w.bind("aetherKeepDisplayAwake", [hwnd](const std::string& req) -> std::string {
        g_displayAsked = aq_window_fullscreen::parseRequest(req) == 1;
        g_fullscreen.requestDisplayAwake(g_displayAsked);
        applyFullscreen(hwnd, {});
        return "null";
    });
    w.init(aq_window_fullscreen::kPageStartJs);
    // Videó: a lap parancsai, és az események vissza a lapnak
    if (auto c = w.browser_controller(); hwnd && c.ok()) {
        g_video = std::make_unique<aq_video::VideoWindow>(
            hwnd, static_cast<ICoreWebView2Controller*>(c.value()),
            [&w](const std::string& ev) { w.eval("window.aqVideoEvent && window.aqVideoEvent(" + ev + ")"); }, guiLog);
        g_video->onMiniPlaying([hwnd] { applyFullscreen(hwnd, {}); });
        w.init(aq_video::VideoWindow::pageScript());
        w.bind("aqVideoNative", [](const std::string& req) -> std::string { return g_video ? g_video->call(req) : "null"; });
        // A letöltött videócsomag: adatai, kiválasztása, ellenőrzése és beállítása (a válasz a végén jön)
        w.bind("aqVideoPackageInfo", [&w](std::string id, std::string, void*) {
            if (g_video) g_video->packageInfo([&w, id](const std::string& r) { w.resolve(id, 0, r); });
            else w.resolve(id, 0, "null");
        }, nullptr);
        w.bind("aqVideoPackagePick", [](const std::string&) -> std::string { return g_video ? g_video->packagePick() : "null"; });
        w.bind("aqVideoPackageInstall", [&w](std::string id, std::string, void*) {
            if (g_video) g_video->packageInstall([&w, id](const std::string& r) { w.resolve(id, 0, r); });
            else w.resolve(id, 0, "{\"result\":\"unreadable\"}");
        }, nullptr);
        // „Letöltés most”: a cím a programba épített listából jön, a lap nem adhat meg mást
        w.bind("aqVideoPackageDownload", [&w](std::string id, std::string, void*) {
            if (g_video) g_video->packageDownload([&w, id](const std::string& r) { w.resolve(id, 0, r); });
            else w.resolve(id, 0, "{\"result\":\"unreadable\"}");
        }, nullptr);
        w.bind("aqVideoPackageCancel", [](const std::string&) -> std::string {
            if (g_video) g_video->packageCancel();
            return "null";
        });
        w.bind("aetherPickVideoFile", [hwnd](const std::string&) -> std::string { return jsonQuoteUtf8(aq_video::pickVideoFile(hwnd)); });
    }
    // Az Equalizer APO eszközválasztója (pl. új USB hangkártya bekapcsolásához): rendszergazdaként indul (UAC)
    w.bind("aetherOpenApoConfigurator", [](const std::string&) -> std::string {
        const std::wstring exe = ee_analyzer::win::eqApoConfiguratorPath();
        if (exe.empty()) return "false";
        const std::wstring dir = exe.substr(0, exe.find_last_of(L'\\'));
        const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"runas", exe.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL));
        return r > 32 ? "true" : "false";
    });
    // Ablak bezárása (lásd closeWndProc): a felület jelzi, hogy a kérdés látszik; a válasza "tray", "quit" vagy "cancel"
    w.bind("aetherCloseAck", [](const std::string&) -> std::string {
        g_winClose.answered();
        return "null";
    });
    w.bind("aetherCloseWindow", [hwnd](const std::string& req) -> std::string {
        if (req.find("\"cancel\"") != std::string::npos) {
            g_winClose.answered();
            return "null";
        }
        // "quit": a felület már kérte a motortól a leállást (engine_quit); ha nem volt kapcsolat, a tálcaablakán át
        if (req.find("\"quit\"") != std::string::npos) quitEngineWindow();
        g_winClose.allow();
        if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return "null";
    });
    // A helyi kulcs: a virtuális címről a motor nélküle is fogadja a lapot, de videót csak kulcsos kapcsolatnak ad
    // (ws_bridge.hpp, keyed); fájlból betöltve a csatlakozáshoz is kell
    const bool hosted = mapVirtualHost(w, guiFolder);
    std::string keyErr;
    const std::string key = ee_analyzer::bridge_key::ensure(keyErr);
    if (key.empty())
        guiLog("A helyi kulcs nem írható (" + keyErr + "); " + (hosted ? "a videó így nem érhető el." : "a felület így nem tud csatlakozni a motorhoz."));
    else
        w.init(ee_analyzer::bridge_key::initScript(key, hosted ? kPageOrigin : ""));
    if (hosted) {
        w.navigate(kStartUrl);
    } else {
        // Régi WebView2 futtatókörnyezet: helyi fájlként töltjük be
        std::wstring url = L"file:///" + guiFolder + kStartFile;
        for (auto& c : url) if (c == L'\\') c = L'/';
        w.navigate(toUtf8(url));
    }
    // Takarás figyelése (lásd isOccluded); az időzítő a webview üzenethurkában fut
    g_view = &w;
    g_viewHwnd = hwnd;
    if (hwnd) SetTimer(hwnd, 0xA0C1, 500, occlusionTimer);
    if (hwnd) g_origWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(closeWndProc)));
    if (hwnd && g_asked.asked) g_openCheck.start(hwnd, kOpenChecked, std::exchange(g_asked, {}));
    w.run();
    g_video.reset();
    if (hwnd) KillTimer(hwnd, 0xA0C1);
    g_view = nullptr;
    g_viewHwnd = nullptr;
}

/**
 * A WebView2 adatmappájának kiválasztása (a két hely: browser_data.hpp). Az első kísérlet a rendes mappát kapja
 * (%APPDATA%\AqulifyGui.exe): ott vannak a felület böngészőben tárolt beállításai. A második a tartalékot, üresen.
 */
void chooseBrowserDataDir(bool spare) {
    auto known = [](REFKNOWNFOLDERID id) {
        PWSTR p = nullptr;
        const std::wstring dir = SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p ? p : L"";
        CoTaskMemFree(p);
        return dir;
    };
    const std::wstring local = known(FOLDERID_LocalAppData);
    g_browserDataDir = ee_analyzer::win::browserDataDir(spare, known(FOLDERID_RoamingAppData), local);
    if (spare && !g_browserDataDir.empty()) {
        CreateDirectoryW((local + L"\\Aqulify").c_str(), nullptr);
        std::wstring from = g_browserDataDir;
        from.push_back(L'\0'); // SHFileOperation: dupla nullával lezárt lista
        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = from.c_str();
        op.fFlags = FOF_NO_UI;
        SHFileOperationW(&op);
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // Próbapéldány: a letöltött videókönyvtár betölthető-e (video_package_win.hpp); ablakot nem nyit
    if (__argc == 3 && wcscmp(__wargv[1], aq_video::kVideoTrialArg) == 0) return aq_video::runVideoTrial(__wargv[2], aq_video::trustedLibs());
    const aq_open::Request asked = aq_open::fromArgs(__argc, __wargv);
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\AqulifyGui");
    const bool running = single && GetLastError() == ERROR_ALREADY_EXISTS;
    if (!asked.files.empty()) ensureEngine();
    if (running) {
        if (asked.asked) handOver(asked);
        activateExistingWindow();
        CloseHandle(single);
        return 0;
    }

    g_asked = asked;
    const std::wstring guiFolder = findGuiFolder();
    if (guiFolder.empty()) return openInBrowser(guiFolder);

    int rc = 0;
    bool shown = false;
    for (int attempt = 0; attempt < 2 && !shown; ++attempt) {
        // 2. kísérlet: másik, üres adatmappa (sérült vagy nem írható profil esetére)
        chooseBrowserDataDir(attempt > 0);
        try {
            runWindow(guiFolder);
            shown = true;
        } catch (const std::exception& e) {
            guiLog(std::string("A WebView2 ablak nem indult (") + std::to_string(attempt + 1) + ". kísérlet): " + e.what());
        }
    }
    // Nincs (vagy nem indítható) WebView2 futtatókörnyezet: Edge alkalmazásablak / böngészős tartalék
    if (!shown) rc = openInBrowser(guiFolder);

    if (single) { ReleaseMutex(single); CloseHandle(single); }
    return rc;
}
