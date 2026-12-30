/**
 * @file test_video_win.cpp
 * @brief A videó windowsos részei, amelyekhez nem kell képernyő: a könyvtár ellenőrzött betöltése (saját próba-DLL-lel), a
 *        lánc késésének átadása két folyamatrész között, a kis képek kódolása, és hogy a rajzolás hibája nem akaszt meg semmit.
 *        A rétegek (a kép a felület alatt) a windows/tools/video_layer_check programmal nézhetők meg, bejelentkezett asztalon.
 */
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "../windows/common/video_delay.hpp"
#include "../windows/gui/video_key_win.hpp"
#include "../windows/gui/video_mini_win.hpp"
#include "../windows/gui/video_mpv_load.hpp"
#include "../windows/gui/video_package_win.hpp"
#include "../windows/gui/video_platform_win.hpp"
#include "../windows/gui/video_surface_win.hpp"
#include "external_url_allow.hpp"
#include "test_video_fake_mpv.hpp"
#include "video_film.hpp"

using namespace aq_video;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

static std::string bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
static void write(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary).write(s.data(), static_cast<std::streamsize>(s.size())); }
static std::string sum(const std::string& s) {
    ee_analyzer::Sha256 h;
    h.update(s.data(), s.size());
    return h.hexDigest();
}
/** A programba ágyazott próba-DLL (1: 2-es, 2: 3-as főverzió). */
static std::string resource(int id) {
    const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    const HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    return g ? std::string(static_cast<const char*>(LockResource(g)), SizeofResource(nullptr, r)) : std::string();
}

static void testLoad(const fs::path& dir) {
    std::printf("1. A könyvtár ellenőrzött betöltése\n");
    const fs::path dll = dir / L"árvíz" / L"libmpv-2.dll";
    fs::create_directories(dll.parent_path());
    const std::string good = resource(1), other = resource(2);
    CHECK(!good.empty() && !other.empty(), "a próba-DLL-ek megvannak (%zu és %zu bájt)", good.size(), other.size());
    const std::string goodSum = sum(good), otherSum = sum(other);
    const TrustedLib list[] = { { goodSum.c_str(), "próba" }, { otherSum.c_str(), "próba 3" } };
    aq_mpv::Api api;
    std::string why;
    CHECK(loadMpvLibrary(dll.wstring(), list, api, why) == LibLoad::Missing, "hiányzó fájl: nincs (%s)", why.c_str());
    CHECK(loadMpvLibrary(L"", list, api, why) == LibLoad::Missing, "ismeretlen hely: nincs");

    write(dll, good);
    CHECK(loadMpvLibrary(dll.wstring(), {}, api, why) == LibLoad::Unknown && !GetModuleHandleW(dll.c_str()), "a listán nem szereplő fájl be sem töltődik");
    std::string bad = good;
    bad[bad.size() / 2] = static_cast<char>(bad[bad.size() / 2] ^ 1);
    write(dll, bad);
    CHECK(loadMpvLibrary(dll.wstring(), list, api, why) == LibLoad::Unknown && !GetModuleHandleW(dll.c_str()), "egyetlen megváltozott bit: nem töltődik be");
    write(dll, good + "x");
    CHECK(loadMpvLibrary(dll.wstring(), list, api, why) == LibLoad::Unknown, "hozzáfűzött bájt: nem töltődik be");
    write(dll, good);
    {
        const HANDLE writer = CreateFileW(dll.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(writer != INVALID_HANDLE_VALUE && loadMpvLibrary(dll.wstring(), list, api, why) == LibLoad::Missing, "amíg más írja, nem töltődik be");
        CloseHandle(writer);
    }
    {
        const std::string text = "ez nem DLL", textSum = sum(text);
        const fs::path p = dir / L"szoveg.dll";
        write(p, text);
        const TrustedLib t[] = { { textSum.c_str(), "szöveg" } };
        CHECK(loadMpvLibrary(p.wstring(), t, api, why) == LibLoad::Incomplete, "ismert összegű, de nem betölthető fájl: hiba (%s)", why.c_str());
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        const fs::path v = dir / L"masik.dll";
        fs::copy_file(fs::path(sys) / L"version.dll", v);
        const std::string vSum = sum(bytes(v));
        const TrustedLib vt[] = { { vSum.c_str(), "más könyvtár" } };
        CHECK(loadMpvLibrary(v.wstring(), vt, api, why) == LibLoad::Incomplete && why == "mpv_client_api_version", "más könyvtár: hiányzik a függvény (%s)", why.c_str());
        const fs::path o = dir / L"harmas.dll";
        write(o, other);
        CHECK(loadMpvLibrary(o.wstring(), list, api, why) == LibLoad::WrongVersion && !GetModuleHandleW(o.c_str()), "másik főverzió: nem használjuk (%s)", why.c_str());
        CHECK(!api.create, "a sikertelen próbák után sincs félig feltöltött felület");
    }
    CHECK(loadMpvLibrary(dll.wstring(), list, api, why) == LibLoad::Ok && api.create && api.render_context_render, "az ismert fájl betöltődik");
    CHECK(api.client_api_version && api.client_api_version() >> 16 == 2, "a betöltött könyvtár hívható");
    CHECK(!trustedLibs().empty() && std::string(trustedLibs()[0].sha256).size() == 64 && std::string(trustedLibs()[0].zipSha256).size() == 64 &&
          loadMpvLibrary(dll.wstring(), trustedLibs(), api, why) == LibLoad::Unknown, "a programba épített lista a próba-DLL-t nem fogadja el");
}

static void testDelay() {
    std::printf("2. A lánc késésének átadása\n");
    using namespace ee_analyzer::win;
    const std::wstring name = L"Local\\AqVideoProba" + std::to_wstring(GetCurrentProcessId());
    VideoDelayLink reader(false, name.c_str());
    CHECK(!reader.read(), "a motor nélkül nincs érték");
    {
        VideoDelayLink writer(true, name.c_str());
        CHECK(!reader.read(), "amíg a motor nem számolt, nincs érték");
        writer.publish(128.375);
        CHECK(reader.read() && std::abs(*reader.read() - 128.375) < 0.001, "az érték átmegy");
        writer.publish(-5);
        CHECK(*reader.read() == 0.0, "negatív késés nincs");
        writer.publish(std::nan(""));
        CHECK(*reader.read() == 0.0, "hibás érték nem íródik ki");
        writer.publish(60000);
        CHECK(*reader.read() == 15000.0, "a határ 15 másodperc");
        const HANDLE h = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str());
        auto* raw = h ? static_cast<VideoDelayBlock*>(MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, sizeof(VideoDelayBlock))) : nullptr;
        CHECK(raw != nullptr, "a saját felhasználó megnyithatja");
        if (raw) {
            raw->micros.store(4000000000u);
            CHECK(!reader.read(), "képtelen szám: az ablak nem veszi figyelembe");
            raw->micros.store(1000);
            raw->version.store(7);
            CHECK(!reader.read(), "más szerkezetű blokk: az ablak nem veszi figyelembe");
            UnmapViewOfFile(raw);
        }
        if (h) CloseHandle(h);
    }
    CHECK(!reader.read(), "a motor kilépése után nincs érték");
    VideoDelayLink again(true, name.c_str());
    again.publish(42);
    CHECK(reader.read() && *reader.read() == 42.0, "az újraindult motor értéke is megérkezik");

    VideoDelayFollower f;
    CHECK(f.update(100) && f.ms() == 100, "az első érték azonnal számít");
    CHECK(!f.update(104) && !f.update(104) && f.ms() == 100, "10 ms alatti változás nem mozdítja a képet");
    CHECK(!f.update(400) && f.ms() == 100, "egyetlen leolvasás még lehet átmenet");
    CHECK(f.update(400) && f.ms() == 400, "a beállt új érték számít");
    CHECK(!f.update(900) && !f.update(400) && !f.update(400) && f.ms() == 400, "egy kiugrás nem");
    f.restart();
    CHECK(f.update(0) && f.ms() == 0 && !f.update(5), "új film: ismét azonnal");
}

static void testImages(const fs::path& dir) {
    std::printf("3. Kis képek\n");
    std::vector<unsigned char> rgb(256 * 144 * 3);
    for (size_t i = 0; i < rgb.size(); i += 3) { rgb[i] = 200; rgb[i + 1] = 40; rgb[i + 2] = 10; }
    const std::string j = platform::jpegFromRgb(rgb.data(), 256, 144);
    CHECK(j.size() > 300 && static_cast<unsigned char>(j[0]) == 0xFF && static_cast<unsigned char>(j[1]) == 0xD8, "JPEG RGB képpontokból (%zu bájt)", j.size());
    const fs::path p = dir / L"kép.jpg";
    write(p, j);
    const std::string s = platform::jpegFromFile(u8Text(p), 64);
    CHECK(!s.empty() && s.size() < j.size(), "képfájl kicsinyítve, ékezetes néven (%zu bájt)", s.size());
    write(dir / L"rossz.png", "nem kép");
    CHECK(platform::jpegFromFile(u8Text(dir / L"rossz.png"), 64).empty() && platform::jpegFromFile(u8Text(dir / L"nincs.png"), 64).empty(), "hibás és hiányzó kép: üres");
    CHECK(platform::jpegFromRgb(rgb.data(), 0, 10).empty(), "nulla méret: üres");
    std::printf("  (az alapértelmezett kimenet %s)\n", platform::defaultOutputName().empty() ? "nem ismert" : "neve lekérdezhető");
    CHECK(platform::makePrivateDir(dir / L"a" / L"b") && fs::is_directory(dir / L"a" / L"b"), "mappa létrehozása");
    std::string fromThread;
    std::thread([&] { fromThread = platform::jpegFromRgb(rgb.data(), 256, 144); }).join();
    CHECK(fromThread == j, "háttérszálról is, ugyanaz az eredmény");
}

static void testSurface() {
    std::printf("4. A rajzolás hibája nem akaszt meg semmit\n");
    const HWND w = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 320, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    const aq_mpv::Api api = fake::api();
    aq_mpv::Handle* mpv = api.create();
    VideoSurface s;
    std::string why;
    CHECK(!s.start(w, api, mpv, LUID{}, why) && !why.empty() && !s.running(), "nincs rajzolófelület: hibával visszatér (%s)", why.c_str());
    s.place(true, RECT{ 0, 0, 100, 100 });
    s.showOut(w, 100, 100);
    s.layer(std::vector<unsigned char>(100 * 100 * 4), 100, 100);
    s.layer({}, 0, 0);
    s.hideOut();
    CHECK(!s.start(w, api, mpv, LUID{}, why), "újra próbálható");
    s.stop();
    DestroyWindow(w);
}

static void testMini(const fs::path& dir) {
    std::printf("4b. Kisablak: arány, gombok, billentyűk, hely\n");
    const auto sized = [](RECT r, WPARAM edge, double ratio) { mini::keepRatio(r, edge, ratio, 200); return r; };
    RECT r = sized({ 100, 100, 580, 300 }, WMSZ_RIGHT, 16.0 / 9);
    CHECK(r.left == 100 && r.top == 100 && r.right - r.left == 480 && r.bottom - r.top == 270, "jobb szél: a szélesség dönt, a bal felső sarok marad");
    r = sized({ 100, 100, 500, 460 }, WMSZ_TOPLEFT, 16.0 / 9);
    CHECK(r.right == 500 && r.bottom == 460 && r.right - r.left == 640 && r.bottom - r.top == 360, "bal felső sarok: a nagyobbik irány dönt, a jobb alsó marad");
    r = sized({ 0, 0, 60, 30 }, WMSZ_BOTTOMRIGHT, 16.0 / 9);
    CHECK(r.right == 200, "a legkisebb méretnél nem megy lejjebb");
    r = sized({ 0, 0, 60, 60 }, WMSZ_BOTTOM, 0.5);
    CHECK(r.bottom == 200 && r.right == 100, "álló filmnél a magasság a hosszabb oldal");
    const mini::Mask t = mini::textMask("Szünet – őű", 13);
    CHECK(t.w > 20 && t.h >= 13 && t.a.size() == static_cast<size_t>(t.w * t.h) && *std::max_element(t.a.begin(), t.a.end()) > 200 && t.a[0] == 0, "a felirat a rendszer betűjével (%d × %d)", t.w, t.h);
    CHECK(mini::textMask("", 13).w == 0, "üres felirat");

    const HWND owner = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 320, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    std::vector<mini::Button> pressed;
    std::vector<WPARAM> keys;
    std::vector<std::string> events;
    int sizes = 0, layers = 0, drops = 0;
    size_t last = 0;
    const auto make = [&](double ratio) {
        MiniWindow::Host h;
        h.press = [&](mini::Button b) { pressed.push_back(b); };
        h.key = [&](UINT msg, WPARAM w, LPARAM l) { keys.push_back(w); events.push_back(keyEvent(msg, w, l)); return true; };
        h.resized = [&](int, int) { ++sizes; };
        h.layer = [&](std::vector<uint8_t> px, int, int) { ++layers; last = px.size(); };
        h.moved = [&] { ++drops; };
        return std::make_unique<MiniWindow>(owner, ratio, mini::Look{}, dir / L"mini.json", std::move(h));
    };
    auto m = make(16.0 / 9);
    const HWND w = m->window();
    CHECK(w && std::abs(m->width() * 9.0 / 16 - m->height()) <= 1, "megnyílt, a film arányában (%d × %d)", m->width(), m->height());
    RECT c{};
    GetClientRect(w, &c);
    CHECK(c.right == m->width() && c.bottom == m->height() && (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST), "keret nélkül, a többi ablak fölött");
    const auto lp = [](int x, int y) { return MAKELPARAM(x, y); };
    const auto hitAt = [&](int x, int y) { POINT p{ x, y }; ClientToScreen(w, &p); return SendMessageW(w, WM_NCHITTEST, 0, lp(p.x, p.y)); };
    const double k = std::max(96u, GetDpiForWindow(w)) / 96.0;
    const mini::Layout l = mini::layout(m->width(), m->height(), k);
    const auto at = [&](int i) { return lp(static_cast<int>(l.button[i].x), static_cast<int>(l.button[i].y)); };
    CHECK(hitAt(m->width() / 4, m->height() / 5) == HTCAPTION && hitAt(1, 1) == HTTOPLEFT && hitAt(m->width() - 1, m->height() / 2) == HTRIGHT &&
          hitAt(static_cast<int>(l.button[1].x), static_cast<int>(l.button[1].y)) == HTCLIENT, "a képnél fogva mozog, a szélén méretezhető, a gomb kattintható");
    SendMessageW(w, WM_LBUTTONDOWN, 0, at(1));
    SendMessageW(w, WM_LBUTTONUP, 0, at(1));
    CHECK(pressed.empty() && layers == 1 && last == static_cast<size_t>(m->width()) * static_cast<size_t>(m->height()) * 4, "az első koppintás csak a gombokat hozza elő");
    Sleep(200);
    SendMessageW(w, WM_LBUTTONDOWN, 0, at(1));
    SendMessageW(w, WM_LBUTTONUP, 0, at(1));
    SendMessageW(w, WM_LBUTTONDOWN, 0, at(0));
    SendMessageW(w, WM_LBUTTONUP, 0, at(2));
    SendMessageW(w, WM_LBUTTONDOWN, 0, at(0));
    SendMessageW(w, WM_LBUTTONUP, 0, at(0));
    CHECK(pressed == (std::vector<mini::Button>{ mini::Button::Play, mini::Button::Sound }), "a második már gomb; elhúzva nem számít");
    const int before = layers;
    mini::Look look;
    look.done = 0.5;
    look.playing = false;
    m->update(16.0 / 9, look);
    m->update(16.0 / 9, look);
    CHECK(layers == before + 1, "az állás változására egyszer rajzol újra");
    m->update(4.0 / 3, look);
    CHECK(sizes >= 1 && std::abs(m->width() * 3.0 / 4 - m->height()) <= 1, "más arányú film: követi (%d × %d)", m->width(), m->height());
    SendMessageW(w, WM_KEYDOWN, VK_LEFT, 0);
    SendMessageW(w, WM_CHAR, L'm', 0);
    constexpr LPARAM kHeld = LPARAM{ 1 } << 30;
    SendMessageW(w, WM_KEYDOWN, VK_LEFT, kHeld | 1);
    SendMessageW(w, WM_CHAR, L'm', kHeld | 1);
    SendMessageW(w, WM_CHAR, L'm', 1);
    SendMessageW(w, WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(w, WM_CLOSE, 0, 0);
    CHECK(keys == (std::vector<WPARAM>{ VK_LEFT, L'm', VK_LEFT, L'm', L'm' }) && pressed.size() == 4 && pressed[2] == mini::Button::Back && pressed[3] == mini::Button::Back && IsWindow(w), "a billentyű a lapé, az Esc és a bezárás a Vissza gomb");
    const auto held = [&](size_t i) { return events.size() == 5 && events[i].find("\"repeat\":true}") != std::string::npos; };
    const auto fresh = [&](size_t i) { return events.size() == 5 && events[i].find("\"repeat\":false}") != std::string::npos; };
    CHECK(fresh(0) && fresh(1) && held(2) && held(3) && fresh(4) && events[3].find("\"key\":\"m\"") != std::string::npos && events[2].find("\"key\":\"ArrowLeft\"") != std::string::npos,
          "a nyomva tartott billentyű ismétlése jelölve van, az új lenyomás nem");
    SendMessageW(w, WM_CHAR, 0x0171, 0);
    CHECK(keyEvent(WM_KEYDOWN, VK_MEDIA_NEXT_TRACK, 0).find("\"key\":\"MediaTrackNext\"") != std::string::npos && keyEvent(WM_KEYDOWN, VK_MEDIA_PREV_TRACK, 0).find("\"MediaTrackPrevious\"") != std::string::npos &&
          keyEvent(WM_KEYDOWN, VK_MEDIA_PLAY_PAUSE, 0).find("\"MediaPlayPause\"") != std::string::npos, "a médiagombok is a lapé");
    const auto typed = [](unsigned c) { return keyEvent(WM_CHAR, c, 0); };
    const auto is = [](const std::string& e, const char* k) { return e.find(std::string("\"key\":\"") + k + "\",") != std::string::npos; };
    CHECK(is(events.back(), "\xC5\xB1") && is(typed(0xE9), "\xC3\xA9") && is(typed(0x20AC), "\xE2\x82\xAC") && is(typed('m'), "m") && is(typed(' '), " "), "az ékezetes és más nyomtatható karakter UTF-8-ban megy a lapnak");
    CHECK(typed(0x08).empty() && typed(0x7F).empty() && typed(0x85).empty() && typed(0xD83D).empty() && typed(0xDE00).empty(), "a vezérlőkarakter és a helyettesítő pár fele nem");
    RECT was{};
    GetWindowRect(w, &was);
    SetWindowPos(w, nullptr, was.left - 40, was.top - 30, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(w, WM_EXITSIZEMOVE, 0, 0);
    GetWindowRect(w, &was);
    m.reset();
    CHECK(!IsWindow(w) && drops == 1, "bezárva");
    m = make(4.0 / 3);
    RECT now{};
    GetWindowRect(m->window(), &now);
    CHECK(EqualRect(&was, &now), "legközelebb ugyanott, ugyanakkora");
    m.reset();
    DestroyWindow(owner);
}

static void testPackage(const fs::path& dir) {
    std::printf("5. A letöltött csomag beállítása\n");
    const fs::path src = dir / L"csomag", lib = dir / L"könyvtár";
    fs::create_directories(src);
    write(src / L"libmpv-2.dll", resource(1));
    write(src / L"LICENSE.GPL", "licenc");
    // ZIP készítése a rendszer saját programjával, ahogy a kibontás is azzal megy
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const fs::path zip = dir / L"libmpv-próba.zip";
    const std::wstring cmd = L"\"\"" + std::wstring(sys) + L"\\tar.exe\" -a -cf \"" + zip.wstring() + L"\" -C \"" + src.wstring() + L"\" LICENSE.GPL libmpv-2.dll\"";
    CHECK(_wsystem(cmd.c_str()) == 0 && fs::file_size(zip) > 1000, "a próbacsomag elkészült");
    const std::string all = bytes(zip), dllSum = sum(resource(1)), zipSum = sum(all), name = u8Text(zip.filename());
    const TrustedLib list[] = { { dllSum.c_str(), "próba", resource(1).size(), name.c_str(), zipSum.c_str(), all.size() } };
    std::string why;
    int trials = 0;
    const auto good = [&](const std::wstring&, std::string&) { ++trials; return true; };
    const auto bad = [&](const std::wstring&, std::string& w) { ++trials; w = "próba"; return false; };
    const auto put = [&](const fs::path& p, const auto& trial) { return installPackage(p.wstring(), lib.wstring(), list, trial, why); };
    const auto clean = [&] {   // a helyén legfeljebb a könyvtár maradhat
        for (const auto& e : fs::directory_iterator(lib)) if (e.path().filename() != L"libmpv-2.dll") return false;
        return true;
    };
    fs::create_directories(lib);
    write(lib / L"libmpv-2.dll", "a régi");
    CHECK(put(dir / L"nincs.zip", good) == PackageResult::Unreadable, "hiányzó fájl: unreadable");
    const fs::path half = dir / L"fel";
    fs::create_directories(half);
    write(half / zip.filename(), all.substr(0, all.size() / 2));
    CHECK(put(half / zip.filename(), good) == PackageResult::Truncated, "félbemaradt letöltés: truncated (%s)", why.c_str());
    write(dir / L"mas.zip", all.substr(0, all.size() / 2));
    CHECK(put(dir / L"mas.zip", good) == PackageResult::Wrong, "más fájl: wrong");
    std::string changed = all;
    changed[changed.size() / 3] = static_cast<char>(changed[changed.size() / 3] ^ 1);
    write(dir / L"mas.zip", changed);
    CHECK(put(dir / L"mas.zip", good) == PackageResult::Wrong && trials == 0, "egyetlen megváltozott bit: wrong, ki sem bontja");
    CHECK(put(zip, bad) == PackageResult::LoadFailed && trials == 1, "sikertelen próbabetöltés: load_failed");
    CHECK(bytes(lib / L"libmpv-2.dll") == "a régi" && clean(), "hibánál a meglévő könyvtár marad, ideiglenes fájl nem");
    CHECK(put(zip, trialInOwnProcess) == PackageResult::Ok && bytes(lib / L"libmpv-2.dll") == resource(1) && clean(), "jó csomag, valódi próbabetöltéssel: ok (%s)", why.c_str());
    write(src / L"rossz.dll", "nem könyvtár");
    CHECK(!trialInOwnProcess((src / L"rossz.dll").wstring(), why), "a próbabetöltés a rossz könyvtárat elutasítja (%s)", why.c_str());

    const std::string info = packageInfoJson(trustedLibs(), "missing");
    CHECK(info.find("\"bytes\":65742725") != std::string::npos && info.find("libmpv-v0.42.0-x86_64-w64-mingw32-gpl.zip") != std::string::npos && packageInfoJson({}, "missing") == "null",
          "a lap a listából kapja az adatokat");
    for (const TrustedLib& t : trustedLibs())
        CHECK(aqulify::isAllowedExternalUrl(t.pageUrl) && aqulify::isAllowedExternalUrl(t.helpUrl) && !aqulify::isAllowedExternalUrl(std::string(t.pageUrl) + "/x") &&
              !aqulify::isAllowedExternalUrl("https://github.com/mpv-player/"), "%s: a két cím megnyitható, más ugyanott nem", t.version);
}

static void testPlaces(const fs::path& dir) {
    std::printf("6. A közös és a saját hely sorrendje, az első próba\n");
    const fs::path shared = dir / L"közös hely", own = dir / L"saját", marker = own / L"kozos-proba.txt";
    fs::create_directories(shared);
    fs::create_directories(own);
    // A két hely könyvtára különböző tartalmú, így látszik, melyik töltődött be (a próba-DLL végéhez fűzött bájt nem zavar)
    const std::string a = resource(1), b = resource(1) + "saját", aSum = sum(a), bSum = sum(b);
    const TrustedLib list[] = { { aSum.c_str(), "közös" }, { bSum.c_str(), "saját" } };
    const LibraryPlace places[] = { { shared.wstring(), true }, { own.wstring(), false } };
    aq_mpv::Api api;
    std::string why;
    int trials = 0;
    bool trialOk = true;
    const auto load = [&](const TrustedLib* l, size_t n) {
        return loadInstalledLibrary(places, marker.wstring(), { l, n }, [&](const std::wstring&, std::string& w) { ++trials; w = "próba"; return trialOk; }, api, why);
    };
    const auto loaded = [&](const fs::path& d) { return GetModuleHandleW((d / L"libmpv-2.dll").c_str()); };
    const auto drop = [&](const fs::path& d) { if (const HMODULE h = loaded(d)) FreeLibrary(h); };

    CHECK(load(list, 2) == LibLoad::Missing && trials == 0, "sehol nincs: hiányzik");
    write(own / L"libmpv-2.dll", b);
    CHECK(load(list, 2) == LibLoad::Ok && loaded(own) && trials == 0, "csak a saját helyen: onnan töltődik be, próba nélkül");
    drop(own);
    write(shared / L"libmpv-2.dll", "nem az a fájl");
    CHECK(load(list, 2) == LibLoad::Ok && loaded(own) && !loaded(shared) && trials == 0, "a közös helyen ismeretlen fájl: be sem töltődik, a saját megy");
    drop(own);
    write(shared / L"libmpv-2.dll", a);
    trialOk = false;
    CHECK(load(list, 2) == LibLoad::Ok && loaded(own) && !loaded(shared) && trials == 1 && !fs::exists(marker), "a közös példány próbája nem sikerül: a saját megy, és jel sem marad");
    drop(own);
    fs::remove(own / L"libmpv-2.dll");
    CHECK(load(list, 2) == LibLoad::Incomplete && !loaded(shared) && why == "próba" && trials == 2, "saját nélkül a hiba oka látszik (%s)", why.c_str());
    trialOk = true;
    CHECK(load(list, 2) == LibLoad::Ok && loaded(shared) && trials == 3 && bytes(marker).starts_with(aSum), "sikeres próba után a közös példány töltődik be");
    drop(shared);
    CHECK(load(list, 2) == LibLoad::Ok && trials == 3, "másodszor már nem kell próba");
    drop(shared);
    CHECK(load(list + 1, 1) == LibLoad::Unknown && !loaded(shared), "a listáról lekerült változat nem töltődik be, hiába volt jó egyszer");
    write(shared / L"libmpv-2.dll", b);
    CHECK(load(list, 2) == LibLoad::Ok && trials == 4, "kicserélt közös könyvtár: ismét próba kell");
    drop(shared);
    write(shared / L"libmpv-2.dll", a);
    CHECK(loadInstalledLibrary(places, marker.wstring(), list, [&](const std::wstring& d, std::string&) {
              // próba közben a fájl nem cserélhető ki, de a próbafolyamat olvashatja
              const HANDLE w = CreateFileW(d.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
              const HANDLE r = CreateFileW(d.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
              const bool ok = w == INVALID_HANDLE_VALUE && r != INVALID_HANDLE_VALUE;
              if (w != INVALID_HANDLE_VALUE) CloseHandle(w);
              if (r != INVALID_HANDLE_VALUE) CloseHandle(r);
              return ok;
          }, api, why) == LibLoad::Ok, "a próba alatt a fájl zárolva van");
    drop(shared);
    fs::remove(marker);
    CHECK(loadInstalledLibrary(places, marker.wstring(), list, trialInOwnProcess, api, why) == LibLoad::Ok, "valódi próbafolyamattal is (%s)", why.c_str());
    drop(shared);
    CHECK(!platform::sharedVideoDir().empty() && platform::sharedVideoDir().filename() == L"video", "a közös hely ismert");
    platform::setDataDir(dir);
    CHECK(platform::sharedVideoDir().empty(), "más adatmappával (próbaprogram) a gép közös helyéhez nem nyúl");
    platform::setDataDir({});
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--video-proba") {   // a próbabetöltés saját folyamata
        static const std::string s = sum(resource(1));
        const TrustedLib t[] = { { s.c_str(), "próba" } };
        int n = 0;
        LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
        return runVideoTrial(a[2], t);
    }
    SetConsoleOutputCP(CP_UTF8);
    quietRuntime(L"");
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
    const fs::path dir = fs::temp_directory_path() / (L"aq-video-" + std::to_wstring(std::random_device{}()));
    fs::create_directories(dir);
    testLoad(dir);
    testDelay();
    testImages(dir);
    testSurface();
    testMini(dir);
    testPackage(dir);
    testPlaces(dir);
    // a program végéig betöltve maradna: itt elengedjük, hogy a fájlja törölhető legyen
    if (const HMODULE h = GetModuleHandleW((dir / L"árvíz" / L"libmpv-2.dll").c_str())) FreeLibrary(h);
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(!fs::exists(dir), "a próba nem hagy maga után fájlt");
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
