/**
 * @file video_window_win.cpp
 * @brief Videó az Aqulify windowsos ablakában (lásd video_window_win.hpp).
 */
#include "video_window_win.hpp"

#include <dxgi1_6.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "WebView2.h"
#include "audio_types.hpp"
#include "../common/video_delay.hpp"
#include "open_files_win.hpp"
#include "video_film.hpp"
#include "video_gpu_win.hpp"
#include "video_mini_win.hpp"
#include "video_mpv_load.hpp"
#include "video_package_win.hpp"
#include "video_platform_win.hpp"
#include "video_surface_win.hpp"
#include "video_thumbs.hpp"
#include "video_types.hpp"

using Microsoft::WRL::ComPtr;

namespace aq_video {

namespace json = ee_analyzer::json;
namespace fs = std::filesystem;

namespace {

constexpr UINT_PTR kTick = 1;
constexpr UINT kTickMs = 50;
/** A húzott fájlok üzenete; a webview könyvtár ismeretlen nevű hívásként eldobja. Ugyanez van a pageScript-ben. */
constexpr const wchar_t* kDropMessage = L"{\"id\":\"\",\"method\":\"aqVideoDropFiles\",\"params\":[]}";

std::string narrow(const wchar_t* w) {
    const int n = w ? WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr) : 0;
    std::string s(n > 1 ? static_cast<size_t>(n - 1) : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

/** A "key" esemény a lapnak egy billentyűüzenetből, a módosítókkal; üres: nem továbbítható (a rendszeré vagy a WM_CHAR hozza). */
std::string keyEvent(UINT m, WPARAM w) {
    const auto down = [](int vk) { return GetKeyState(vk) < 0; };
    bool ctrl = down(VK_CONTROL), alt = down(VK_MENU);
    std::string n;
    if (m == WM_CHAR) {
        if (ctrl && !alt) return {};        // a Ctrl-os betűt a WM_KEYDOWN küldi
        ctrl = alt = false;                 // AltGr: maga a karakter számít
        if (w >= 0x20 && w < 0x7F) n = std::string(1, static_cast<char>(w));
    } else if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
        if (alt && (w == VK_F4 || w == VK_SPACE)) return {};
        switch (w) {
        case VK_ESCAPE: n = "Escape"; break;
        case VK_LEFT: n = "ArrowLeft"; break;
        case VK_RIGHT: n = "ArrowRight"; break;
        case VK_UP: n = "ArrowUp"; break;
        case VK_DOWN: n = "ArrowDown"; break;
        default:
            if (w >= VK_F1 && w <= VK_F12) n = "F" + std::to_string(w - VK_F1 + 1);
            else if (ctrl != alt)
                if (const UINT c = MapVirtualKeyW(static_cast<UINT>(w), MAPVK_VK_TO_CHAR) & 0xFFFF; c > 0x20 && c < 0x7F)
                    n = std::string(1, static_cast<char>(down(VK_SHIFT) ? c : std::tolower(static_cast<int>(c))));
        }
    }
    if (n.empty()) return {};
    const auto mod = [](const char* k, bool on) { return std::string(",\"") + k + "\":" + (on ? "true" : "false"); };
    return "{\"event\":\"key\",\"key\":" + Film::quote(n) + mod("ctrl", ctrl) + mod("shift", down(VK_SHIFT)) + mod("alt", alt) + "}";
}

/** Egy WebView2-esemény kezelője egy függvényből. */
template <class I, class Args>
class Handler final : public I {
public:
    Handler(const IID& iid, std::function<void(Args*)> fn) : iid_(iid), fn_(std::move(fn)) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG r = InterlockedDecrement(&refs_);
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, iid_) ? static_cast<I*>(this) : nullptr;
        if (!*out) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, Args* args) override { fn_(args); return S_OK; }

private:
    ~Handler() = default;
    IID iid_;
    std::function<void(Args*)> fn_;
    LONG refs_ = 0;
};

struct Screen {
    HMONITOR mon = nullptr;
    std::string id, name;
    RECT r{};
    bool primary = false, hdr = false;
    float peak = 0;   // cd/m²
};

BOOL CALLBACK addScreen(HMONITOR m, HDC, LPRECT, LPARAM p) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(m, &mi)) return TRUE;
    Screen s;
    s.mon = m;
    s.id = narrow(mi.szDevice);
    s.r = mi.rcMonitor;
    s.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    reinterpret_cast<std::vector<Screen>*>(p)->push_back(std::move(s));
    return TRUE;
}

/** A csatlakoztatott kijelzők; a név a kijelzőé (pl. a tévé típusa), névtelennél üres. */
std::vector<Screen> screens() {
    std::vector<Screen> v;
    EnumDisplayMonitors(nullptr, nullptr, addScreen, reinterpret_cast<LPARAM>(&v));

    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) == ERROR_SUCCESS) {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) == ERROR_SUCCESS)
            for (UINT32 i = 0; i < np; ++i) {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
                src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                src.header.size = sizeof src;
                src.header.adapterId = paths[i].sourceInfo.adapterId;
                src.header.id = paths[i].sourceInfo.id;
                DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
                tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
                tgt.header.size = sizeof tgt;
                tgt.header.adapterId = paths[i].targetInfo.adapterId;
                tgt.header.id = paths[i].targetInfo.id;
                if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS || DisplayConfigGetDeviceInfo(&tgt.header) != ERROR_SUCCESS) continue;
                const std::string gdi = narrow(src.viewGdiDeviceName);
                for (Screen& s : v)
                    if (s.id == gdi && s.name.empty()) s.name = narrow(tgt.monitorFriendlyDeviceName);
            }
    }
    ComPtr<IDXGIFactory1> f;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) {
        ComPtr<IDXGIAdapter1> a;
        for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; ++i) {
            ComPtr<IDXGIOutput> o;
            for (UINT k = 0; a->EnumOutputs(k, &o) == S_OK; ++k) {
                ComPtr<IDXGIOutput6> o6;
                DXGI_OUTPUT_DESC1 d{};
                if (FAILED(o.As(&o6)) || FAILED(o6->GetDesc1(&d))) continue;
                for (Screen& s : v)
                    if (s.mon == d.Monitor) {
                        s.hdr = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                        s.peak = d.MaxLuminance;
                    }
            }
        }
    }
    // a \\.\DISPLAY1 forma eleje fölösleges; a név is kell, mert a sorszám egy másik kijelzőé is lehet később
    for (Screen& s : v) s.id = (s.id.size() > 4 ? s.id.substr(4) : s.id) + ":" + s.name;
    return v;
}

std::wstring openFile(HWND owner, const wchar_t* title, const std::wstring& pattern, const std::wstring& folder) {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return {};
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST);
    const COMDLG_FILTERSPEC spec[] = { { title, pattern.c_str() }, { L"*.*", L"*.*" } };
    dlg->SetFileTypes(2, spec);
    ComPtr<IShellItem> dir;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&dir)))) dlg->SetFolder(dir.Get());
    ComPtr<IShellItem> item;
    PWSTR p = nullptr;
    if (FAILED(dlg->Show(owner)) || FAILED(dlg->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return {};
    std::wstring r = p;
    CoTaskMemFree(p);
    return r;
}

Film::Options platformOptions(const Film::Options& extra) {
    Film::Options o{
        { "ao", "wasapi" }, { "audio-exclusive", "no" },   // megosztott mód: az Equalizer APO (vagy a híd) csak így hallja
        { "media-controls", "no" },                        // a rendszer médiagombjai a motoréi
        { "tls-verify", "yes" },
        { "sws-allow-zimg", "no" },                    // leállíthatja a programot, lásd video_thumbs.cpp
    };
    o.insert(o.end(), extra.begin(), extra.end());
    return o;
}

} // namespace

std::wstring pickVideoFile(HWND owner) {
    std::wstring pat;
    for (const std::string e : ee_analyzer::player::kVideoExtensions) pat += (pat.empty() ? L"*." : L";*.") + std::wstring(e.begin(), e.end());
    return openFile(owner, L"Video", pat, L"");
}

struct VideoWindow::Impl {
    struct PageRect { double x = 0, y = 0, w = 0, h = 0; bool shown = false; };   // a lap CSS-képpontjaiban

    HWND win;
    ComPtr<ICoreWebView2Controller> view;
    std::function<void(const std::string&)> emit;
    std::function<void(const std::string&)> log;
    HWND msg = nullptr;                  // üzenetek és időzítő; ezen át futnak a háttérszálak kérései
    bool ticking = false;

    std::thread loader;
    aq_mpv::Api loadedApi;               // a betöltőszál írja, utána csak az ablak szála olvassa
    std::string loadWhy;
    enum class Lib { Checking, Missing, Ready, Damaged } lib = Lib::Checking;
    std::vector<std::function<void()>> whenChecked;            // a könyvtár ellenőrzésére váró kérdések
    std::thread installer;
    std::vector<std::function<void(const std::string&)>> installFor;   // a futó beállításra várók; üres: nem fut
    std::wstring chosenZip;
    std::shared_ptr<FetchStop> download;                       // a futó letöltés megszakítása; üres: nem tölt

    VideoSurface surface;
    std::vector<std::pair<uint64_t, LUID>> lostGpus;           // melyik film alól melyik videókártya szűnt meg
    Film film;
    std::unique_ptr<Thumbs> thumbs;
    fs::path lastShot;
    std::vector<std::wstring> dragged;   // az elengedett filmek és zenék a húzás sorrendjében, amíg a lap el nem kéri
    bool droppedAny = false;             // elengedtek valamit; ha a dragged üres, egyik sem nyitható meg

    ee_analyzer::win::VideoDelayLink delay{ false };
    ee_analyzer::win::VideoDelayFollower follow;
    ULONGLONG delayNext = 0;

    PageRect rect;
    double lift = 0;
    bool transparent = false, hdrOn = false;

    HWND out = nullptr;                  // a film ablaka a másik kijelzőn
    HMONITOR outMon = nullptr;
    std::string outId, outName;
    int outNumber = 0;
    ULONGLONG outCloseAt = 0;            // a másik kijelző vagy a kisablak ekkor zárul be, ha addig nem jön újabb film
    std::unique_ptr<MiniWindow> small;   // a kisablak; a képét ugyanaz a felület adja, mint a másik kijelzőét
    mini::Look miniLook;                 // a lap adatai (némítás, téma, feliratok) és a film állása
    bool miniPlays = false;              // a kisablakban megy a film
    std::function<void()> miniChanged;
    std::vector<HMONITOR> known;
    EventRegistrationToken navToken{}, failToken{}, msgToken{};

    Impl(HWND window, ICoreWebView2Controller* v, std::function<void(const std::string&)> em, std::function<void(const std::string&)> lg, const Film::Options& extra)
        : win(window), view(v), emit(std::move(em)), log(std::move(lg)),
          film(host(), platformOptions(extra), platform::dataDir() / L"video-fut") {}

    Film::Host host() {
        Film::Host h;
        h.emit = [this](const std::string& s) {
            emit(s);
            if (s.find("\"event\":\"loaded\"") != std::string::npos) applyHdr();   // hogy a film HDR-e, csak itt derül ki
            refreshMini();
        };
        h.wake = [this] { PostMessageW(msg, WM_APP, 0, 0); };
        h.awake = [this] { ensureTick(); };
        h.ensureOutput = [this] {
            return surface.running() || startSurface("", 0, 0);   // a film adatai még nem ismertek: egyelőre a kijelző kártyája
        };
        h.pickOutput = [this](const std::string& codec, int w, int hh) { return startSurface(codec, w, hh); };
        h.outputAlive = [this] { return surfaceAlive(); };
        h.gpu = [this] { return surface.cardName(); };
        h.setScreen = [this](const std::string& id) { setScreen(id); };
        h.onOtherScreen = [this] { return out || small; };
        h.setMini = [this](bool on) { return setMini(on); };
        h.changed = [this] { ensureTick(); applyRect(); };
        h.finished = [this] { if ((out || small) && !outCloseAt) { outCloseAt = GetTickCount64() + 2500; ensureTick(); } };   // a sor következő filmje ugyanott folytatódik
        h.thumbs = [this](uint64_t t, const std::string& p) { if (thumbs) thumbs->film(t, p); };
        h.audioFiles = true;
        h.log = [this](const std::string& s) { log(s); };
        h.findCrop = [this](uint64_t t) {
            if (thumbs) thumbs->crop(t, [this](uint64_t tok, const Crop& c) { film.cropFound(tok, c); });
            else film.cropFound(t, {});
        };
        h.grab = [this](int page) { return surface.grab(page, Film::kGrabMs); };
        h.split = [this](double p) { surface.split(p); };
        h.audioDevice = [this](const std::string& d) { return audioDevice(d); };
        h.shotDir = platform::shotDir;
        h.shotSaved = [this](const fs::path& f) { lastShot = f; if (thumbs) thumbs->shot(u8Text(f)); };
        return h;
    }

    /** A rajzolás azon a videókártyán, amelyik a filmhez a legjobb (video_gpu_pick.hpp); üres codec: még nem tudni, milyen a film. */
    bool startSurface(const std::string& codec, int w, int h) {
        auto cards = videoCards(filmMonitor());
        std::vector<GpuCard> list;
        for (const GpuInfo& g : cards) {
            list.push_back(g.card);
            for (const auto& [t, id] : lostGpus) list.back().lost |= t == film.token() && sameGpu(id, g.id);
        }
        const bool ask = !codec.empty() && !film.safeMode();
        const GpuPick p = pickGpu(list, ask && onBattery(), [&](size_t i) { return ask && gpuDecodes(cards[i].id, codec, w, h); });
        std::string why;
        const bool ok = surface.start(win, film.api(), film.mpv(), p.card < cards.size() ? cards[p.card].id : LUID{}, why);
        if (!ok) log("[Videó] A kép nem jeleníthető meg: " + why);
        return ok;
    }

    /** A kijelző, amelyiken a film látszik. */
    HMONITOR filmMonitor() const { return out ? outMon : MonitorFromWindow(small ? small->window() : win, MONITOR_DEFAULTTONEAREST); }

    /** Él-e még a rajzolás. Ha a videókártya-eszköz megszűnt (meghajtófrissítés, kihúzott kártya), feljegyzi: a film folytatása másik kártyát kap. */
    bool surfaceAlive() {
        if (surface.running()) return true;
        log("[Videó] A videókártya-eszköz megszűnt (" + surface.cardName() + ").");
        if (!lostGpus.empty() && lostGpus.front().first != film.token()) lostGpus.clear();
        lostGpus.emplace_back(film.token(), surface.card());
        return false;
    }

    // ------------------------------------------------------------------ üzenetablak, időzítő
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto* s = reinterpret_cast<Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == platform::kPostedMessage) { platform::runPosted(l); return 0; }
        if (s && m == WM_APP) { s->film.drain(); return 0; }
        if (s && m == WM_TIMER && w == kTick) { s->tick(); return 0; }
        return DefWindowProcW(h, m, w, l);
    }
    /** A film ablaka a másik kijelzőn: a billentyűt a lap kezeli, mintha a főablakban nyomták volna meg. */
    static LRESULT CALLBACK outProc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto* s = reinterpret_cast<Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!s) return DefWindowProcW(h, m, w, l);
        switch (m) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_CHAR: case WM_SYSCHAR:
            if (const std::string k = keyEvent(m, w); !k.empty()) { s->emit(k); return 0; }
            if (m == WM_CHAR || m == WM_SYSCHAR) return 0;   // különben a rendszer hibahangot adna
            break;
        case WM_CLOSE: s->emit("{\"event\":\"key\",\"key\":\"Escape\"}"); return 0;
        case WM_SETCURSOR: SetCursor(nullptr); return TRUE;
        case WM_ERASEBKGND: return 1;
        default: break;
        }
        return DefWindowProcW(h, m, w, l);
    }

    void begin() {
        std::error_code ec;
        fs::create_directories(platform::dataDir(), ec);
        quietRuntime((platform::dataDir() / L"gui.log").wstring());   // a könyvtár belső hibája a naplóba, nem hibaablakba
        const HINSTANCE inst = GetModuleHandleW(nullptr);
        WNDCLASSEXW c{};
        c.cbSize = sizeof c;
        c.hInstance = inst;
        c.lpfnWndProc = proc;
        c.lpszClassName = L"AqulifyVideoMsg";
        RegisterClassExW(&c);
        c.lpfnWndProc = outProc;
        c.lpszClassName = L"AqulifyVideoOut";
        RegisterClassExW(&c);
        msg = CreateWindowExW(0, L"AqulifyVideoMsg", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
        if (!msg) { log("[Videó] Az üzenetablak nem jött létre; a videó nem érhető el."); return; }
        SetWindowLongPtrW(msg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        platform::setPostWindow(msg);
        for (const Screen& s : screens()) known.push_back(s.mon);
        hookPage();
        checkLibrary();
    }

    static fs::path libraryDir() { return platform::dataDir() / L"video"; }
    /**
     * A könyvtár ellenőrzése és betöltése, előbb a közös, utána a saját helyről. A teljes fájlt végigolvassa, és a közös
     * példányt az első alkalommal ki is próbálja, ezért háttérszálon: az ablak indulását nem lassítja.
     */
    void checkLibrary() {
        if (loader.joinable()) loader.join();
        lib = Lib::Checking;
        loader = std::thread([this] {
            const LibraryPlace places[] = { { platform::sharedVideoDir().wstring(), true }, { libraryDir().wstring(), false } };
            const LibLoad r = loadInstalledLibrary(places, (libraryDir() / L"kozos-proba.txt").wstring(), trustedLibs(), trialInOwnProcess, loadedApi, loadWhy);
            platform::post([this, r] {
                lib = r == LibLoad::Ok ? Lib::Ready : r == LibLoad::Missing ? Lib::Missing : Lib::Damaged;
                if (lib == Lib::Ready) {
                    film.setApi(loadedApi);
                    emit("{\"event\":\"screens\"}");   // a lap újra bejelentkezik a motornál, már a képességgel
                } else if (lib == Lib::Damaged) {
                    log("[Videó] A lejátszókönyvtár nem használható: " + loadWhy);
                }
                for (auto& f : std::exchange(whenChecked, {})) f();
            });
        });
    }

    // ------------------------------------------------------------------ a letöltött csomag (video_package_win.hpp)
    void packageInfo(std::function<void(const std::string&)> reply) {
        auto answer = [this, reply = std::move(reply)] {
            reply(packageInfoJson(trustedLibs(), lib == Lib::Ready ? "ready" : lib == Lib::Damaged ? "damaged" : "missing"));
        };
        if (lib == Lib::Checking && msg) whenChecked.push_back(std::move(answer));
        else answer();
    }
    std::string packagePick() {
        const std::wstring f = openFile(win, L"ZIP", L"*.zip", platform::knownFolder(FOLDERID_Downloads).wstring());
        if (f.empty()) return "null";
        chosenZip = f;   // az útvonal itt marad, a lap csak a nevet kapja
        return "{\"name\":" + Film::quote(u8Text(fs::path(f).filename())) + "}";
    }
    static std::string installResult(PackageResult r) { return std::string("{\"result\":\"") + packageResultName(r) + "\"}"; }
    void installDone(PackageResult r) {
        for (auto& f : std::exchange(installFor, {})) f(installResult(r));
    }
    void packageInstall(std::function<void(const std::string&)> reply) {
        if (lib == Lib::Ready) return reply(installResult(PackageResult::Ok));   // egy betöltött jó könyvtárat nem cserélünk
        if (chosenZip.empty() || !msg) return reply(installResult(PackageResult::Unreadable));
        startInstall(std::move(reply), [zip = chosenZip](std::string& why) {
            return installPackage(zip, libraryDir().wstring(), trustedLibs(), trialInOwnProcess, why);
        });
    }
    /** Letöltés a kiadótól a saját mappába, ellenőrzés, próba; a haladás eseményekben megy a lapnak, legfeljebb száz lépésben. */
    void packageDownload(std::function<void(const std::string&)> reply) {
        if (lib == Lib::Ready) return reply(installResult(PackageResult::Ok));
        if (!msg) return reply(installResult(PackageResult::WriteFailed));
        if (installFor.empty()) download = std::make_shared<FetchStop>();
        startInstall(std::move(reply), [this, stop = download](std::string& why) {
            const fs::path dir = libraryDir();
            std::error_code ec;
            fs::create_directories(dir, ec);
            for (const auto& e : fs::directory_iterator(dir, ec))   // egy korábbi, megszakadt futás maradéka; a másik ablak fájlja zárolt
                if (e.path().filename().wstring().starts_with(L"letoltes-")) { std::error_code x; fs::remove(e.path(), x); }
            int last = -1;
            const auto tell = [this](const std::string& ev) { platform::post([this, ev] { emit("{\"event\":\"package\"," + ev + "}"); }); };
            return downloadPackage((dir / (L"letoltes-" + std::to_wstring(GetCurrentProcessId()) + L".zip")).wstring(), dir.wstring(), trustedLibs(), trialInOwnProcess, *stop,
                                   [&](uint64_t got, uint64_t total) {
                                       if (const int p = static_cast<int>(100 * got / total); p != last) {
                                           last = p;
                                           tell("\"got\":" + std::to_string(got) + ",\"total\":" + std::to_string(total));
                                       }
                                   },
                                   [&] { tell("\"checking\":true"); }, why);
        });
    }
    void packageCancel() { if (download) download->cancel(); }
    /** Egyszerre egy beállítás fut; aki közben kéri, ugyanazt az eredményt kapja. */
    void startInstall(std::function<void(const std::string&)> reply, std::function<PackageResult(std::string& why)> work) {
        installFor.push_back(std::move(reply));
        if (installFor.size() > 1) return;
        if (installer.joinable()) installer.join();
        installer = std::thread([this, work = std::move(work)] {
            std::string why;
            const PackageResult r = work(why);
            platform::post([this, r, why] {
                download.reset();
                if (r != PackageResult::Ok) {
                    if (r != PackageResult::Cancelled) log("[Videó] A videócsomag nem került a helyére: " + why);
                    return installDone(r);
                }
                log("[Videó] A videócsomag a helyére került.");
                whenChecked.push_back([this] { installDone(lib == Lib::Ready ? PackageResult::Ok : PackageResult::LoadFailed); });
                checkLibrary();
            });
        });
    }

    void ensureTick() {
        if (ticking || !msg) return;
        ticking = SetTimer(msg, kTick, kTickMs, nullptr) != 0;
        delayNext = 0;
    }
    void tick() {
        const ULONGLONG now = GetTickCount64();
        if (now >= delayNext) {
            delayNext = now + 250;
            readDelay();
        }
        film.tick();
        if (film.token() && !surfaceAlive() && !film.reopen()) film.outputLost();
        if (outCloseAt && now >= outCloseAt) {
            outCloseAt = 0;
            if (!film.token()) {
                film.mini(false);
                if (out) { closeOut(); screenEvent(); }
                applyRect();
            }
        }
        // Szünetben és a film végén sem jár; a film műveletei újraindítják (Host::awake)
        if (!film.ticking() && !outCloseAt) { KillTimer(msg, kTick); ticking = false; }
    }
    /** A hang láncának késése a motortól; ha nincs új érték, a legutóbbi marad. */
    void readDelay() {
        if (const auto ms = delay.read(); ms && follow.update(*ms)) film.setChainDelay(follow.ms() / 1000.0);
    }

    /** HDR-film HDR-kijelzőn: 10 bites PQ-kimenet a kijelző csúcsfényéhez; minden más esetben a libmpv számol át. */
    void applyHdr() {
        bool on = false;
        float peak = 0;
        if (const std::string g = film.prop("video-params/gamma"); film.token() && (g == "pq" || g == "hlg")) {
            const HMONITOR here = filmMonitor();
            for (const Screen& s : screens())
                if (s.mon == here) { on = s.hdr; peak = s.peak; }
        }
        if (on == hdrOn) return;
        hdrOn = on;
        if (on) film.setColorsUsable(false);   // előbb a színek, utána a HDR: a felerősített kép egy kockára se látsszon
        film.set("target-prim", on ? "bt.2020" : "auto");
        film.set("target-trc", on ? "pq" : "auto");
        film.set("target-peak", on && peak >= 100 ? std::to_string(static_cast<int>(std::lround(peak))) : "auto");
        surface.setHdr(on);
        if (!on) film.setColorsUsable(true);
        emit("{\"event\":\"screens\"}");   // a lap újra elkéri a képességeket (picture, compare)
    }

    // ------------------------------------------------------------------ a lap
    void hookPage() {
        ComPtr<ICoreWebView2> core;
        if (!view || FAILED(view->get_CoreWebView2(&core)) || !core) return;
        core->add_NavigationStarting(new Handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2NavigationStartingEventArgs>(
            IID_ICoreWebView2NavigationStartingEventHandler, [this](ICoreWebView2NavigationStartingEventArgs*) { pageLost(); }), &navToken);
        core->add_ProcessFailed(new Handler<ICoreWebView2ProcessFailedEventHandler, ICoreWebView2ProcessFailedEventArgs>(
            IID_ICoreWebView2ProcessFailedEventHandler, [this](ICoreWebView2ProcessFailedEventArgs*) { pageLost(); }), &failToken);
        core->add_WebMessageReceived(new Handler<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2WebMessageReceivedEventArgs>(
            IID_ICoreWebView2WebMessageReceivedEventHandler, [this](ICoreWebView2WebMessageReceivedEventArgs* a) { filesDropped(a); }), &msgToken);
    }
    void unhookPage() {
        ComPtr<ICoreWebView2> core;
        if (!view || FAILED(view->get_CoreWebView2(&core)) || !core) return;
        core->remove_NavigationStarting(navToken);
        core->remove_ProcessFailed(failToken);
        core->remove_WebMessageReceived(msgToken);
    }
    /** Az elengedett fájlok valódi útvonala (a lap maga nem látja); a lap a "drop" kéréssel veszi át. */
    void filesDropped(ICoreWebView2WebMessageReceivedEventArgs* a) {
        LPWSTR text = nullptr;
        if (FAILED(a->TryGetWebMessageAsString(&text)) || !text) return;
        const bool mine = wcscmp(text, kDropMessage) == 0;
        CoTaskMemFree(text);
        ComPtr<ICoreWebView2WebMessageReceivedEventArgs2> a2;
        ComPtr<ICoreWebView2ObjectCollectionView> list;
        UINT32 n = 0;
        if (!mine || FAILED(a->QueryInterface(IID_ICoreWebView2WebMessageReceivedEventArgs2, reinterpret_cast<void**>(a2.GetAddressOf()))) ||
            FAILED(a2->get_AdditionalObjects(&list)) || !list || FAILED(list->get_Count(&n)))
            return;
        dragged.clear();
        droppedAny = n > 0;
        for (UINT32 i = 0; i < n && dragged.size() < aq_open::kMaxFiles; ++i) {
            ComPtr<IUnknown> u;
            ComPtr<ICoreWebView2File> f;
            LPWSTR p = nullptr;
            if (FAILED(list->GetValueAtIndex(i, &u)) || !u || FAILED(u->QueryInterface(IID_ICoreWebView2File, reinterpret_cast<void**>(f.GetAddressOf()))) ||
                FAILED(f->get_Path(&p)) || !p)
                continue;
            if (aq_open::wellFormed(p)) dragged.emplace_back(p);
            CoTaskMemFree(p);
        }
    }
    void drop() {
        const std::string s = aq_open::filesJson(dragged, false, std::exchange(droppedAny, false) && dragged.empty(), [](const std::wstring& p) { return Film::quote(narrow(p.c_str())); });
        dragged.clear();
        emit("{\"event\":\"drop\"," + s.substr(1));
    }
    void pageLost() {
        film.abandon();
        rect.shown = false;
        film.mini(false);
        closeOut();
        applyRect();
    }

    /** A webes nézet háttere: film alatt átlátszó, különben a felület háttérszíne. */
    void setTransparent(bool on) {
        if (on == transparent) return;
        transparent = on;
        ComPtr<ICoreWebView2Controller2> c2;
        if (view && SUCCEEDED(view->QueryInterface(IID_ICoreWebView2Controller2, reinterpret_cast<void**>(c2.GetAddressOf()))))
            c2->put_DefaultBackgroundColor(on ? COREWEBVIEW2_COLOR{ 0, 0, 0, 0 } : COREWEBVIEW2_COLOR{ 255, 10, 15, 21 });
    }
    /** Egy CSS-képpont ennyi valódi képpont (a kijelző méretezése és a lap nagyítása). */
    double cssScale() const {
        double zoom = 1.0;
        if (view) view->get_ZoomFactor(&zoom);
        return std::max(0.1, zoom) * GetDpiForWindow(win) / 96.0;
    }
    void applyRect() {
        const bool on = rect.shown && film.token() != 0 && rect.w > 0 && rect.h > 0;
        const double k = cssScale();
        const auto px = [k](double v) { return static_cast<LONG>(std::lround(v * k)); };
        setTransparent(on);
        surface.place(on, RECT{ px(rect.x), px(rect.y), px(rect.x + rect.w), px(rect.y + rect.h) });
    }

    // ------------------------------------------------------------------ hang
    /** A motor a végpont Windows-azonosítóját küldi (üres: az alapértelmezett); a libmpv listájában a GUID azonosítja. */
    std::string audioDevice(const std::string& id) {
        const size_t brace = id.rfind('{');
        if (brace == std::string::npos) return "auto";
        const std::string guid = id.substr(brace);
        json::Value v;
        if (json::parse(film.prop("audio-device-list"), v) && v.type == json::Value::Type::Array)
            for (const auto& d : v.arr) {
                const std::string name = d.get("name") ? d.get("name")->stringOr("") : "";
                if (name.rfind("wasapi/", 0) == 0 && name.find(guid) != std::string::npos) return name;
            }
        log("[Videó] A választott kimeneti eszközt a lejátszó nem látja; a film az alapértelmezett eszközön szól.");
        return "auto";
    }

    // ------------------------------------------------------------------ kisablak
    Mini setMini(bool on) {
        if (!on) { closeMini(); return Mini::Off; }
        if (small) return Mini::OnTop;
        if (!surface.running() && !startSurface("", 0, 0)) return Mini::Off;
        if (out) { closeOut(); screenEvent(); }
        MiniWindow::Host h;
        h.press = [this](mini::Button b) {
            if (b == mini::Button::Back) film.mini(false);
            else emit(std::string("{\"event\":\"mini_button\",\"button\":\"") + (b == mini::Button::Sound ? "sound" : "play") + "\"}");
        };
        h.key = [this](UINT m, WPARAM w) {
            const std::string k = keyEvent(m, w);
            if (!k.empty()) emit(k);
            return !k.empty() || m == WM_CHAR || m == WM_SYSCHAR;
        };
        h.resized = [this](int w, int hh) { if (small) surface.showOut(small->window(), w, hh); };
        h.layer = [this](std::vector<uint8_t> px, int w, int hh) { surface.layer(std::move(px), w, hh); };
        h.moved = [this] { applyHdr(); };
        surface.layer({}, 0, 0);
        auto made = std::make_unique<MiniWindow>(win, film.pictureRatio(), miniLook, platform::dataDir() / L"video-mini.json", std::move(h));
        if (!made->window()) { log("[Videó] A kisablak nem nyílt meg."); return Mini::Off; }
        outCloseAt = 0;
        small = std::move(made);
        surface.showOut(small->window(), small->width(), small->height());
        applyHdr();
        refreshMini();
        return Mini::OnTop;
    }
    void closeMini() {
        if (!small) return;
        surface.hideOut();   // a rajzolószál előbb elengedi az ablakot
        small.reset();
        surface.layer({}, 0, 0);
        setMiniPlays(false);
        applyHdr();
    }
    void setMiniPlays(bool on) {
        if (on == miniPlays) return;
        miniPlays = on;
        if (miniChanged) miniChanged();
    }
    /** A film állása és aránya a kisablaknak. A film minden eseménye után jön, így szünetben külön időzítő nem kell hozzá. */
    void refreshMini() {
        if (!small) return;
        const bool here = film.token() != 0 && film.loaded();
        const double all = here ? Film::dbl(film.prop("duration")) : 0;
        miniLook.playing = film.prop("pause") == "no" && film.prop("eof-reached") != "yes";
        miniLook.done = all > 0 ? std::clamp(film.timePos() / all, 0.0, 1.0) : -1;
        setMiniPlays(here && miniLook.playing);
        small->update(here ? film.pictureRatio() : small->ratio(), miniLook);   // amíg a következő film tölt, a méret marad
    }

    // ------------------------------------------------------------------ másik kijelző
    void screenEvent() { emit("{\"event\":\"screen\",\"id\":" + Film::quote(outId) + ",\"name\":" + Film::quote(outName) + ",\"live\":true}"); }

    /** "": az ablakban; különben a kijelző azonosítója. Ismeretlen kijelző: marad az ablakban. */
    void setScreen(const std::string& id) {
        outCloseAt = 0;
        if (id == outId) return;
        closeOut();
        if (!id.empty()) {
            const auto list = screens();
            for (size_t i = 0; i < list.size(); ++i)
                if (list[i].id == id) { openOut(list[i], static_cast<int>(i) + 1); break; }
        }
        film.screenChanged();
        applyRect();
        applyHdr();
        screenEvent();
    }
    void openOut(const Screen& s, int number) {
        const int w = s.r.right - s.r.left, h = s.r.bottom - s.r.top;
        out = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, L"AqulifyVideoOut", L"Aqulify", WS_POPUP, s.r.left, s.r.top, w, h, nullptr, nullptr,
                              GetModuleHandleW(nullptr), nullptr);
        if (!out) return;
        SetWindowLongPtrW(out, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        outMon = s.mon;
        outId = s.id;
        outName = s.name;
        outNumber = number;
        ShowWindow(out, SW_SHOWNOACTIVATE);   // a billentyűzet a főablaké marad
        surface.showOut(out, w, h);
    }
    void closeOut() {
        if (!out) return;
        surface.hideOut();
        const HWND h = out;
        out = nullptr;
        outMon = nullptr;
        outId.clear();
        outName.clear();
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        DestroyWindow(h);
    }
    /** Változott a kijelzők listája; ha az tűnt el, amelyiken a film megy, a kép visszajön, és a lejátszás megáll. */
    void displayChanged() {
        std::vector<HMONITOR> now;
        const auto list = screens();
        for (const Screen& s : list) now.push_back(s.mon);
        if (out && std::find(now.begin(), now.end(), outMon) == now.end()) {
            const std::string name = outName;
            const int number = outNumber;
            film.set("pause", "yes");
            closeOut();
            film.screenChanged();
            screenEvent();
            emit("{\"event\":\"screen_lost\",\"number\":" + std::to_string(number) + ",\"name\":" + Film::quote(name) + "}");
        } else if (out) {   // felbontásváltás
            for (const Screen& s : list)
                if (s.mon == outMon) {
                    const int w = s.r.right - s.r.left, h = s.r.bottom - s.r.top;
                    SetWindowPos(out, HWND_TOP, s.r.left, s.r.top, w, h, SWP_NOACTIVATE);
                    surface.showOut(out, w, h);
                }
        }
        if (small) small->displayChanged();
        applyRect();
        applyHdr();
        if (now != known) { known = now; emit("{\"event\":\"screens\"}"); }
    }

    // ------------------------------------------------------------------ a lap kérései
    std::string info() {
        const bool ok = film.haveApi() && film.ensure();
        if (ok && !thumbs) {
            if (film.safeMode()) log("[Videó] A felület a legutóbb videó közben állt le: most gyorsítás nélkül indul.");
            thumbs = std::make_unique<Thumbs>(film.api(), emit);
        }
        const auto b = [](bool v) { return v ? "true" : "false"; };
        std::string s = std::string("{\"ready\":") + b(ok) + ",\"mpv\":\"\",\"decoders\":" + (ok ? film.decodersJson() : "[]") + ",\"features\":" + film.featuresJson() + ",\"audioDrop\":true,\"screens\":[";   // audioDrop: zenét is be lehet húzni
        const HMONITOR here = MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST);   // ahol az Aqulify ablaka van
        const auto list = screens();
        for (size_t i = 0; i < list.size() && i < 16; ++i) {
            const Screen& m = list[i];
            s += (i ? ",{" : "{") + std::string("\"id\":") + Film::quote(m.id) + ",\"x\":" + std::to_string(m.r.left) + ",\"y\":" + std::to_string(m.r.top) +
                 ",\"name\":" + Film::quote(m.name) + ",\"width\":" + std::to_string(m.r.right - m.r.left) + ",\"height\":" +
                 std::to_string(m.r.bottom - m.r.top) + ",\"primary\":" + b(m.primary) + ",\"here\":" + b(m.mon == here) + ",\"hdr\":" + b(m.hdr) + "}";
        }
        return s + "]}";
    }
    /** Változhatott a választott felirat: a teljes felirat olvasása ilyenkor leáll. */
    void textTracks() { if (thumbs) thumbs->tracks([this](const char* k) { return film.prop(k); }); }
    /** Külső feliratfájl: a választó a natívé, a lap az útvonalat nem kapja meg. */
    void subtitleFile() {
        if (!film.token() || !film.loaded()) return;
        const uint64_t t = film.token();
        const std::wstring f = openFile(win, L"SRT, ASS, VTT, SUB, SUP", L"*.srt;*.ass;*.ssa;*.vtt;*.sub;*.sup",
                                        Film::isUrl(film.path()) ? std::wstring() : u8Path(film.path()).parent_path().wstring());
        if (f.empty() || t != film.token()) return;   // közben válthatott a film
        const std::string p = narrow(f.c_str());
        const char* a[] = { "sub-add", p.c_str(), "select", nullptr };
        film.event(t, std::string("\"event\":\"subfile\",\"ok\":") + (film.api().command(film.mpv(), a) >= 0 ? "true" : "false"));
    }
    /** Külön hangfájl a filmhez: ugyanígy. */
    void audioFile() {
        if (!film.token() || !film.loaded()) return;
        const uint64_t t = film.token();
        std::wstring pat;
        const auto add = [&pat](const char* e) { pat += (pat.empty() ? L"*." : L";*.") + std::wstring(e, e + strlen(e)); };
        for (const char* e : ee_analyzer::player::kAudioExtensions) add(e);
        for (const char* e : ee_analyzer::player::kFilmAudioExtensions) add(e);
        const std::wstring f = openFile(win, L"FLAC, WAV, MP3, AAC, AC3, DTS, MKA", pat, film.audioFolder().wstring());
        if (!f.empty() && t == film.token()) film.addAudioFile(narrow(f.c_str()));
    }

    std::string call(const std::string& request) {
        json::Value a;
        if (!json::parse(request, a) || a.type != json::Value::Type::Array || a.arr.empty()) return "null";
        const json::Value& r = a.arr[0];
        const auto number = [&](const char* k, double lo, double hi) { const json::Value* v = r.get(k); return std::clamp(v ? v->numberOr(0) : 0.0, lo, hi); };
        const std::string op = r.get("op") ? r.get("op")->stringOr("") : "";
        if (op == "init") return info();
        if (op == "open") {
            ensureTick();
            follow.restart();
            readDelay();   // a film már a helyes késéssel induljon
            film.open(r);
        } else if (op == "cmd") {
            film.command(r);
            textTracks();
        } else if (op == "lift") {
            lift = number("px", 0, 2000);
            film.setLift(lift, rect.h);
        } else if (op == "compare") {
            film.compare(r.get("on") && r.get("on")->b, r.get("x") ? r.get("x")->numberOr(0.5) : 0.5);
        } else if (op == "mini") {
            miniLook.read(r);
            refreshMini();
        } else if (op == "subfile") {
            subtitleFile();
            textTracks();
        } else if (op == "audiofile") {
            r.get("clear") && r.get("clear")->b ? film.clearAudioFile() : audioFile();
        } else if (op == "copy") {
            const bool ok = !lastShot.empty() && platform::copyImage(win, lastShot);
            emit(std::string("{\"event\":\"copied\",\"ok\":") + (ok ? "true" : "false") + "}");
        } else if (op == "drop") {
            drop();
        } else if (op == "lines" && r.get("all") && r.get("all")->b) {
            if (thumbs) thumbs->allLines(film.token(), film.timePos(), [&](const char* k) { return film.prop(k); });
        } else if (op == "lines") {
            const int sid = static_cast<int>(Film::dbl(film.prop("current-tracks/sub/id")));
            if (thumbs && sid > 0 && film.token()) thumbs->lines(film.timePos(), sid, film.prop("current-tracks/sub/external-filename"));
            else emit("{\"event\":\"lines\",\"token\":" + std::to_string(film.token()) + ",\"from\":0,\"to\":0,\"lines\":[]}");
        } else if (op == "preview") {
            if (thumbs) thumbs->preview(number("t", 0, 1e7));
        } else if (op == "learn" || op == "poster") {
            const json::Value* list = r.get(op == "learn" ? "paths" : "ids");
            if (thumbs && list && list->type == json::Value::Type::Array)
                for (const auto& x : list->arr) op == "learn" ? static_cast<void>(thumbs->learn(x.stringOr(""))) : thumbs->poster(x.stringOr(""));
        } else if (op == "rect") {
            rect = { number("x", -20000, 20000), number("y", -20000, 20000), number("w", 0, 20000), number("h", 0, 20000), r.get("shown") && r.get("shown")->b };
            applyRect();
            film.pictureMoved();
            film.setLift(lift, rect.h);
        }
        return "null";
    }

    void end() {
        unhookPage();
        packageCancel();
        cancelPackageWork();   // a futó letöltés, kibontás vagy próbabetöltés nem tartja fel a bezárást
        if (installer.joinable()) installer.join();
        if (loader.joinable()) loader.join();
        thumbs.reset();
        film.abandon();
        miniChanged = nullptr;   // a főablak már bezárul
        closeMini();
        closeOut();
        surface.stop();   // a rajzolókörnyezet a libmpv előtt szűnik meg
        film.shutdown();
        platform::setPostWindow(nullptr);
        if (!msg) return;
        KillTimer(msg, kTick);
        // a még sorban álló kérések már nem futhatnak ezen az objektumon, de a memóriájuk felszabadul
        MSG m;
        while (PeekMessageW(&m, msg, platform::kPostedMessage, platform::kPostedMessage, PM_REMOVE)) platform::dropPosted(m.lParam);
        SetWindowLongPtrW(msg, GWLP_USERDATA, 0);
        DestroyWindow(msg);
        msg = nullptr;
    }
};

VideoWindow::VideoWindow(HWND window, ICoreWebView2Controller* view, std::function<void(const std::string&)> emit,
                         std::function<void(const std::string&)> log, const std::vector<std::pair<std::string, std::string>>& extra)
    : d_(new Impl(window, view, std::move(emit), std::move(log), extra)) {
    d_->begin();
}
VideoWindow::~VideoWindow() { d_->end(); }

const char* VideoWindow::pageScript() {
    // a húzás közben csak a fájlok típusa látszik, a nevük nem; az elengedésnél a fájlok a natív résznek mennek
    return R"JS(if (window === window.top && window.chrome && window.chrome.webview) {
  window.addEventListener("dragenter", function (e) {
    if (e.relatedTarget !== null || !e.dataTransfer || !window.aqVideoEvent) return;
    var f = Array.from(e.dataTransfer.items).filter(function (i) { return i.kind === "file"; });
    var any = function (kind) { return f.some(function (i) { return i.type.indexOf(kind) === 0; }); };
    if (f.length) window.aqVideoEvent({ event: "drag", video: any("video/"), audio: any("audio/") });
  }, true);
  window.addEventListener("drop", function (e) {
    if (e.dataTransfer && e.dataTransfer.files.length && window.chrome.webview.postMessageWithAdditionalObjects)
      window.chrome.webview.postMessageWithAdditionalObjects('{"id":"","method":"aqVideoDropFiles","params":[]}', e.dataTransfer.files);
  }, true);
})JS";
}

std::string VideoWindow::call(const std::string& request) { return d_->call(request); }
void VideoWindow::windowFullscreen(bool on) { d_->emit(std::string("{\"event\":\"window\",\"fullscreen\":") + (on ? "true" : "false") + "}"); }
bool VideoWindow::onOtherScreen() const { return d_->out || d_->small; }
bool VideoWindow::miniPlaying() const { return d_->miniPlays; }
void VideoWindow::onMiniPlaying(std::function<void()> changed) { d_->miniChanged = std::move(changed); }
void VideoWindow::pageLost() { d_->pageLost(); }
void VideoWindow::packageInfo(std::function<void(const std::string&)> reply) { d_->packageInfo(std::move(reply)); }
std::string VideoWindow::packagePick() { return d_->packagePick(); }
void VideoWindow::packageInstall(std::function<void(const std::string&)> reply) { d_->packageInstall(std::move(reply)); }
void VideoWindow::packageDownload(std::function<void(const std::string&)> reply) { d_->packageDownload(std::move(reply)); }
void VideoWindow::packageCancel() { d_->packageCancel(); }
void VideoWindow::usePackage(const std::wstring& zip) { d_->chosenZip = zip; }
void VideoWindow::afterMessage(UINT msg) {
    if (msg == WM_DISPLAYCHANGE) d_->displayChanged();
    else if (msg == WM_DPICHANGED || msg == WM_SIZE) d_->applyRect();
}

} // namespace aq_video
