/**
 * @file test_video_setup.cpp
 * @brief A videócsomag beszerzése: a letöltő (elfogadott címek, átirányítás, megszakítás, hibák), és a telepítő videós lépése
 *        (keresés, három mód, a „Később” emléke, eltávolítás), és hogy az új szövegek minden nyelven kiférnek.
 *
 * A letöltést helyi kiszolgáló adja (127.0.0.1, a rendszer által választott port); az internethez nem nyúl. A mappák
 * ideiglenesek, a registry-ág a HKCU alatti próbaág: a gép valódi könyvtárához és beállításaihoz nem ér. A próbakönyvtár nem
 * valódi DLL, és semmi nem tölti be.
 */
#include <winsock2.h>
#include <ws2tcpip.h>

#include "../windows/installer/video_ops.hpp"
#include "../windows/installer/wizard_layout.hpp"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <thread>

using namespace aq_video;
namespace fs = std::filesystem;
namespace video = aether_setup::video;

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

static std::string bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
static void write(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(s.data(), static_cast<std::streamsize>(s.size()));
}
static std::string sum(const std::string& s) {
    ee_analyzer::Sha256 h;
    h.update(s.data(), s.size());
    return h.hexDigest();
}

/** Helyi kiszolgáló: útvonalanként egy teljes válasz; a „lassú” útvonal a fejléc és egy kevés adat után vár. */
class Server {
public:
    struct Reply { std::string head, body; bool stall = false; };
    std::map<std::string, Reply> replies;
    std::atomic<int> hits{ 0 };

    bool start() {
        s_ = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int len = sizeof a;
        if (bind(s_, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(s_, 8) || getsockname(s_, reinterpret_cast<sockaddr*>(&a), &len)) return false;
        port_ = ntohs(a.sin_port);
        t_ = std::thread([this] { loop(); });
        return true;
    }
    ~Server() {
        end_ = true;
        closesocket(s_);
        if (t_.joinable()) t_.join();
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port_) + path; }
    UrlPolicy policy() const { return [base = package::widen(url("/").c_str())](const std::wstring& u, int) { return u.starts_with(base); }; }

private:
    void loop() {
        while (!end_) {
            const SOCKET c = accept(s_, nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            std::string q;
            char b[2048];
            for (int n; q.find("\r\n\r\n") == std::string::npos && (n = recv(c, b, sizeof b, 0)) > 0;) q.append(b, static_cast<size_t>(n));
            ++hits;
            const std::string path = q.substr(4, q.find(' ', 4) - 4);
            const auto it = replies.find(path);
            const Reply r = it == replies.end() ? Reply{ "HTTP/1.1 404 Not Found\r\nContent-Length: 0", "" } : it->second;
            const std::string all = r.head + "\r\nConnection: close\r\n\r\n" + r.body;
            for (size_t at = 0; at < all.size();) {
                const int n = send(c, all.data() + at, static_cast<int>(std::min<size_t>(all.size() - at, 65536)), 0);
                if (n <= 0) break;
                at += static_cast<size_t>(n);
            }
            if (r.stall) recv(c, b, sizeof b, 0);   // amíg a másik oldal le nem zárja
            shutdown(c, SD_SEND);
            closesocket(c);
        }
    }
    SOCKET s_ = INVALID_SOCKET;
    int port_ = 0;
    std::atomic<bool> end_{ false };
    std::thread t_;
};
static Server::Reply ok(const std::string& body) { return { "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()), body }; }
static Server::Reply to(const std::string& url) { return { "HTTP/1.1 302 Found\r\nContent-Length: 0\r\nLocation: " + url, "" }; }

static void testUrls() {
    std::printf("1. Az elfogadott címek\n");
    for (const TrustedLib& t : trustedLibs()) {
        const std::wstring u = package::widen(t.zipUrl);
        CHECK(videoUrlAllowed(u, 0) && u.ends_with(L"/" + package::widen(t.zipName)), "%s: a listán szereplő cím kérhető", t.version);
        CHECK(!videoUrlAllowed(u, 1) && !videoUrlAllowed(u + L"x", 0) && !videoUrlAllowed(u + L"?a", 0), "%s: ugyanaz másként írva vagy átirányításként nem", t.version);
    }
    CHECK(videoUrlAllowed(L"https://release-assets.githubusercontent.com/a/b?sig=1", 1) && videoUrlAllowed(L"https://OBJECTS.githubusercontent.com/x", 2), "átirányítás a kiadó tárhelyére: mehet");
    for (const wchar_t* bad : { L"http://release-assets.githubusercontent.com/a", L"https://release-assets.githubusercontent.com.pelda.hu/a", L"https://pelda.hu/release-assets.githubusercontent.com",
                                L"https://release-assets.githubusercontent.com:8443/a", L"https://release-assets.githubusercontent.com@pelda.hu/a", L"https://a:b@release-assets.githubusercontent.com/a",
                                L"https://x.release-assets.githubusercontent.com/a", L"file:///C:/x.zip", L"/a", L"" })
        CHECK(!videoUrlAllowed(bad, 1), "elutasítva: %ls", bad);
}

static void testFetch(const fs::path& dir, Server& srv) {
    std::printf("2. A letöltés\n");
    std::string body(3 * 1024 * 1024 + 17, '\0');
    for (size_t i = 0; i < body.size(); ++i) body[i] = static_cast<char>(i * 31 + (i >> 9));
    srv.replies = {
        { "/jo", ok(body) },
        { "/at", to(srv.url("/at2")) },
        { "/at2", to(srv.url("/jo")) },
        { "/idegen", to("http://127.0.0.2:9/jo") },
        { "/kor", to(srv.url("/kor")) },
        { "/viszonylagos", to("/jo") },
        { "/csonka", { "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()), body.substr(0, 100000) } },
        { "/mas", ok(body + "x") },
        { "/hosszabb", { "HTTP/1.1 200 OK", body + "x" } },
        { "/rovidebb", { "HTTP/1.1 200 OK", body.substr(1) } },
        { "/lassu", { "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()), body.substr(0, 300000), true } },
    };
    const fs::path dest = dir / L"letöltés" / L"csomag.zip";
    fs::create_directories(dest.parent_path());
    const auto get = [&](const char* path, FetchStop& stop, uint64_t limit = kVideoFetchMs, const std::function<void(uint64_t, uint64_t)>& p = {}) {
        return fetchVideoZip(package::widen(srv.url(path).c_str()), dest.wstring(), body.size(), stop, p, srv.policy(), limit);
    };
    const auto fails = [&](const char* path, Fetch want) {
        FetchStop s;
        return get(path, s) == want && !fs::exists(dest);
    };
    {
        FetchStop s;
        uint64_t last = 0;
        bool grows = true;
        const Fetch r = get("/jo", s, kVideoFetchMs, [&](uint64_t a, uint64_t t) { grows = grows && a > last && t == body.size(); last = a; });
        CHECK(r == Fetch::Ok && bytes(dest) == body && grows && last == body.size(), "a teljes fájl megjön, a haladás végig nő");
        fs::remove(dest);
        FetchStop s2;
        CHECK(get("/at", s2) == Fetch::Ok && bytes(dest) == body, "két elfogadott átirányítás után is");
        fs::remove(dest);
    }
    const int before = srv.hits;
    CHECK(fails("/idegen", Fetch::Refused) && srv.hits == before + 1, "idegen helyre irányítva: nem követi");
    CHECK(fails("/kor", Fetch::Refused) && fails("/viszonylagos", Fetch::Refused), "végtelen kör és nem teljes cím: elutasítva");
    CHECK(fails("/nincs", Fetch::Network), "404: hálózati hiba, fájl nem marad");
    CHECK(fails("/csonka", Fetch::Network) && fails("/rovidebb", Fetch::Network), "félbeszakadt letöltés: hiba, a csonka fájl törlődik");
    CHECK(fails("/mas", Fetch::Wrong) && fails("/hosszabb", Fetch::Wrong), "más vagy a vártnál nagyobb méret: nem az a fájl");
    {
        FetchStop s;
        CHECK(fetchVideoZip(L"http://127.0.0.1:9/jo", dest.wstring(), 10, s, {}) == Fetch::Refused, "éles szabállyal helyi vagy http cím el sem indul");
        CHECK(fetchVideoZip(package::widen(srv.url("/jo").c_str()), (dir / L"nincs" / L"x.zip").wstring(), body.size(), s, {}, srv.policy()) == Fetch::Disk, "nem írható hely: lemezhiba");
    }
    {
        FetchStop s;
        std::thread stopper([&] { while (!fs::exists(dest)) Sleep(5); Sleep(100); s.cancel(); });
        const ULONGLONG t0 = GetTickCount64();
        const Fetch r = get("/lassu", s);
        const ULONGLONG ms = GetTickCount64() - t0;
        stopper.join();
        CHECK(r == Fetch::Cancelled && !fs::exists(dest) && ms < static_cast<ULONGLONG>(kVideoStepMs) / 2, "elakadt letöltés megszakítása: azonnal vége (%llu ms)", static_cast<unsigned long long>(ms));
        const int h = srv.hits;
        CHECK(get("/jo", s) == Fetch::Cancelled && srv.hits == h, "már megszakítva: el sem indul");
    }
    {
        FetchStop s;
        std::atomic<bool> first{ true };
        CHECK(get("/jo", s, 50, [&](uint64_t, uint64_t) { if (first.exchange(false)) Sleep(120); }) == Fetch::Timeout && !fs::exists(dest), "a teljes időkorlát lejár");
    }
}

/** Próbacsomag: a könyvtár itt csak adat, nem DLL. */
struct Pack {
    std::string dll, zip, dllSum, zipSum, url;
    std::wstring name;
    std::string name8;
    bool make(const fs::path& dir, const std::string& content, const char* file) {
        dll = content;
        name8 = file;
        name = package::widen(file);
        write(dir / L"forras" / ee_analyzer::win::kVideoDll, dll);
        write(dir / L"forras" / L"LICENSE.GPL", "licenc");
        const std::wstring args = L"-a -cf \"" + (dir / name).wstring() + L"\" -C \"" + (dir / L"forras").wstring() + L"\" LICENSE.GPL " + ee_analyzer::win::kVideoDll;
        if (package::run(package::systemFile(L"tar.exe"), args, 60000) != 0) return false;
        zip = bytes(dir / name);
        dllSum = sum(dll);
        zipSum = sum(zip);
        return zip.size() > 100;
    }
    TrustedLib entry() const { return { dllSum.c_str(), "próba", dll.size(), name8.c_str(), zipSum.c_str(), zip.size(), "", "", "", "", url.c_str() }; }
};

static void testSetup(const fs::path& dir, Server& srv) {
    std::printf("3. A telepítő videós lépése\n");
    Pack now, old;
    std::string content(400000, 'a');
    for (size_t i = 0; i < content.size(); i += 7) content[i] = static_cast<char>(i);
    if (!now.make(dir / L"p1", content, "libproba-v2-x64.zip") || !old.make(dir / L"p2", content + "régi", "libproba-v1-x64.zip")) {
        CHECK(false, "a próbacsomag nem készült el");
        return;
    }
    now.url = srv.url("/csomag");
    const TrustedLib list[] = { now.entry(), old.entry() };
    const fs::path shared = dir / L"közös hely" / L"Aqulify" / L"video", dll = shared / ee_analyzer::win::kVideoDll, work = dir / L"munka";
    fs::create_directories(work);
    const auto clean = [&] {   // a közös mappában legfeljebb a könyvtár van, a munkamappa üres
        for (const auto& e : fs::directory_iterator(shared)) if (e.path() != dll) return false;
        return fs::is_empty(work);
    };
    int steps = 0;
    video::Hooks hooks;
    hooks.allowed = srv.policy();
    hooks.workFile = [&] { return (work / L"video.zip").wstring(); };
    hooks.step = [&](bool) { ++steps; };
    const auto run = [&](video::Mode m, const video::Found& f = {}, const std::wstring& file = {}) {
        FetchStop stop;
        return video::install(m, f, file, shared.wstring(), list, stop, hooks);
    };
    using video::Mode;
    using video::Outcome;
    using Kind = video::Found::Kind;

    const int h0 = srv.hits;
    CHECK(run(Mode::None) == Outcome::NotRequested && run(Mode::Later) == Outcome::Later && steps == 0 && srv.hits == h0 && !fs::exists(shared),
          "csendes telepítés és „később”: se letöltés, se mappa");

    write(dll, "elavult könyvtár");
    srv.replies["/csomag"] = ok(now.zip.substr(0, now.zip.size() - 1) + static_cast<char>(now.zip.back() ^ 1));
    CHECK(run(Mode::Download) == Outcome::WrongFile && bytes(dll) == "elavult könyvtár" && clean(), "egyező méretű, de más tartalmú letöltés: nem kerül a helyére");
    srv.replies["/csomag"] = { "HTTP/1.1 500 Hiba\r\nContent-Length: 0", "" };
    CHECK(run(Mode::Download) == Outcome::DownloadFailed && clean(), "kiszolgálóhiba: a letöltés nem sikerült");
    {
        video::Hooks none = hooks;
        none.workFile = [] { return std::wstring(); };
        FetchStop stop;
        const int h = srv.hits;
        CHECK(video::install(Mode::Download, {}, {}, shared.wstring(), list, stop, none) == Outcome::InstallFailed && srv.hits == h, "védett munkamappa nélkül el sem kezdi");
        stop.cancel();
        CHECK(video::install(Mode::Download, {}, {}, shared.wstring(), list, stop, hooks) == Outcome::Skipped && clean(), "kihagyás");
    }
    srv.replies["/csomag"] = ok(now.zip);
    CHECK(run(Mode::Download) == Outcome::Installed && bytes(dll) == now.dll && clean(), "jó letöltés: az elavult könyvtárat lecseréli, más nem marad utána");

    fs::remove(dll);
    CHECK(run(Mode::File, {}, (dir / L"p2" / L"forras" / L"LICENSE.GPL").wstring()) == Outcome::WrongFile && !fs::exists(dll), "kiválasztott rossz fájl: elutasítva");
    CHECK(run(Mode::File, {}, (dir / L"p1" / now.name).wstring()) == Outcome::Installed && bytes(dll) == now.dll && clean(), "kiválasztott jó csomag: a helyére kerül");

    // Keresés
    video::Places p;
    p.shared = shared.wstring();
    p.own = (dir / L"saját").wstring();
    p.downloads = (dir / L"Letöltések").wstring();
    p.path = { L"", L"rossz|mappa", (dir / L"path mappa").wstring() };
    const auto kind = [&] { return video::find(p, list).kind; };
    CHECK(kind() == Kind::Ready && run(Mode::UseFound, video::find(p, list)) == Outcome::Present, "a közös helyen megvan: nincs teendő");
    write(dll, old.dll);
    CHECK(kind() == Kind::Ready, "régebbi, de elfogadott változat: nincs kérdés");
    CHECK(video::find(p, { list, 1 }).kind == Kind::None, "a listáról lekerült változat hiányzónak számít");
    fs::remove(dll);
    CHECK(kind() == Kind::None, "sehol nincs: kérdezni kell");
    write(fs::path(p.downloads) / L"libproba-v2-x64.zip", now.zip.substr(0, 1000));
    write(fs::path(p.downloads) / L"libproba-v2-x64 (1).zip", now.zip.substr(1) + "x");
    CHECK(kind() == Kind::None, "félbemaradt és egyező méretű, de más ZIP a Letöltésekben: nem számít");
    write(fs::path(p.downloads) / L"libproba-v2-x64 (2).zip", now.zip);
    video::Found f = video::find(p, list);
    CHECK(f.kind == Kind::Package && f.path.ends_with(L" (2).zip") && run(Mode::UseFound, f) == Outcome::Installed && bytes(dll) == now.dll && fs::exists(f.path),
          "jó ZIP a Letöltésekben: kérdés nélkül a helyére kerül, az eredeti megmarad");
    fs::remove(dll);
    write(fs::path(p.path[2]) / ee_analyzer::win::kVideoDll, std::string(now.dll.size(), 'x'));
    CHECK(kind() == Kind::Package, "azonos méretű idegen könyvtár a PATH-ban: nem számít");
    write(fs::path(p.path[2]) / ee_analyzer::win::kVideoDll, now.dll);
    f = video::find(p, list);
    CHECK(f.kind == Kind::Library && run(Mode::UseFound, f) == Outcome::Installed && bytes(dll) == now.dll && clean(), "elfogadott könyvtár a PATH-ban: a másolata kerül a helyére");
    fs::remove(dll);
    write(f.path, std::string(now.dll.size(), 'y'));
    CHECK(run(Mode::UseFound, f) == Outcome::WrongFile && !fs::exists(dll) && clean(), "ha a keresés óta kicserélték: a másolat nem kerül a helyére");
    write(fs::path(p.own) / ee_analyzer::win::kVideoDll, now.dll);
    CHECK(kind() == Kind::Ready, "a felhasználó saját példánya: nincs teendő");
    CHECK(video::find({}, list).kind == Kind::None, "ismeretlen mappák: nem hibázik");

    // A „Később” emléke
    const std::wstring key = L"Software\\AqulifyTeszt-video-" + std::to_wstring(GetCurrentProcessId());
    const auto later = [&] { return video::chosenLater(HKEY_CURRENT_USER, key.c_str()); };
    const auto remember = [&](Outcome o) { video::rememberChoice(o, HKEY_CURRENT_USER, key.c_str()); };
    remember(Outcome::DownloadFailed);
    remember(Outcome::Skipped);
    CHECK(!later(), "sikertelen vagy kihagyott letöltés után a következő varázsló ismét kérdez");
    remember(Outcome::Later);
    CHECK(later(), "a „később” megmarad");
    remember(Outcome::NotRequested);
    CHECK(later(), "csendes frissítés nem írja át");
    remember(Outcome::Installed);
    CHECK(!later(), "beállított csomag után törlődik");
    aether_setup::regDeleteTree(HKEY_CURRENT_USER, key.c_str());

    // Eltávolítás
    write(dll, now.dll);
    write(dir / L"közös hely" / L"idegen.txt", "x");
    CHECK(video::uninstall(shared.wstring()) && !fs::exists(shared.parent_path()) && fs::exists(dir / L"közös hely" / L"idegen.txt"), "eltávolítás: a könyvtár és a kiürült mappája eltűnik, a szomszédja nem");
    write(dll, now.dll);
    write(shared.parent_path() / L"Aqulify.exe", "x");
    CHECK(video::uninstall(shared.wstring()) && !fs::exists(shared) && fs::exists(shared.parent_path() / L"Aqulify.exe"), "a program mappájának többi fájljához nem nyúl");
    CHECK(video::uninstall(L"") && video::uninstall(shared.wstring()), "hiányzó könyvtár: nincs teendő");
}

/** A telepítő betűjével, a szokásos nagyításokon: minden szöveg elfér a helyén. */
static void testTexts() {
    std::printf("4. A szövegek minden nyelven kiférnek\n");
    namespace layout = aether_setup::layout;
    using aq_i18n::Msg;
    const std::string lang = aq_i18n::code();
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof ncm;
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    HDC dc = CreateCompatibleDC(nullptr);
    const TrustedLib& lib = trustedLibs().front();
    for (const char* code : aq_i18n::kLangCodes) {
        aq_i18n::set(code);
        const auto T = [](Msg m) { return aq_i18n::trw(m); };
        const auto with = [](Msg m, const char* k, const std::wstring& v) { return aq_i18n::fmtw(m, { { k, aq_i18n::narrow(v) } }); };
        std::string bad;
        int finish = 0, offline = 0, note = 0;
        for (const int dpi : { 96, 120, 144, 168, 192 }) {
            const auto S = [dpi](int v) { return layout::scaled(v, dpi); };
            LOGFONTW lf = ncm.lfMessageFont;
            lf.lfHeight = -MulDiv(13, dpi, 96);
            HFONT font = CreateFontIndirectW(&lf);
            HGDIOBJ old = SelectObject(dc, font);
            const auto size = [&](const std::wstring& s, int w) {
                RECT r{ 0, 0, w ? S(w) : 0, 0 };
                DrawTextW(dc, s.c_str(), -1, &r, DT_CALCRECT | DT_NOPREFIX | (w ? DT_WORDBREAK : DT_SINGLELINE));
                return SIZE{ r.right, r.bottom };
            };
            const auto line = [&](const char* what, const std::wstring& s, int w, int h) {
                const SIZE z = size(s, 0);
                if (s.empty() || z.cx > S(w) || z.cy > S(h)) bad += std::string(" ") + what + "@" + std::to_string(dpi);
            };
            const int dy = std::max(0, static_cast<int>(MulDiv(size(T(Msg::setup_videoText), layout::kVideoW).cy, 96, dpi)) + 1 - layout::kVideoTextH);
            line("letöltés", T(Msg::setup_videoGet), layout::kVideoW - 20, layout::kVideoRadioH);
            line("adatok", aq_i18n::fmtw(Msg::setup_videoGetInfo, { { "mb", "66" }, { "disk", "160" }, { "source", lib.source }, { "license", lib.license } }), layout::kVideoInfoW, layout::kVideoInfoH);
            line("fájl", T(Msg::setup_videoHave), layout::kVideoHaveW - 20, layout::kVideoRadioH);
            line("később", T(Msg::setup_videoLater), layout::kVideoW - 20, layout::kVideoRadioH);
            line("jó fájl", with(Msg::setup_videoPickOk, "file", package::widen(lib.zipName)), layout::kVideoInfoW, layout::kVideoInfoH);
            line("rossz fájl", with(Msg::setup_videoPickWrong, "file", package::widen(lib.zipName)), layout::kVideoInfoW, layout::kVideoInfoH);
            line("szakasz", T(Msg::setup_phaseVideo), 570, 22);
            line("szakasz 2", T(Msg::setup_phaseVideoInstall), 570, 22);
            line("kihagyás", T(Msg::btn_skip), 96 - 10, 30);
            const int noteH = static_cast<int>(size(T(Msg::setup_videoNote), layout::kVideoW).cy), room = S(458 - layout::kVideoNoteY - dy - 6);
            note = std::max(note, noteH * 100 / std::max(1, room));
            // A záró oldal: a leghosszabb szokásos eset (plugin-újraindítás) a leghosszabb videós sorral
            std::wstring worst;
            for (const Msg why : { Msg::setup_videoErrSkipped, Msg::setup_cableErrDownload, Msg::setup_cableErrVerify, Msg::setup_cableErrExtract })
                if (const std::wstring s = with(Msg::setup_videoFailed, "reason", T(why)); s.size() > worst.size()) worst = s;
            const std::wstring all = T(Msg::setup_donePluginReboot) + L"\n\n" + worst + L"\n\n" + T(Msg::setup_doneTray);
            finish = std::max(finish, static_cast<int>(size(all, layout::kFinishTextW).cy) * 100 / S(244));
            // Internet nélkül a hangkábel és a videó is meghiúsul: a két hiba a tálcáról szóló mondat nélkül fér el
            const std::wstring cable = aq_i18n::fmtw(Msg::setup_cableFailed, { { "reason", aq_i18n::narrow(T(Msg::setup_cableErrDownload)) }, { "url", "https://vb-audio.com/Cable/" } });
            offline = std::max(offline, static_cast<int>(size(T(Msg::setup_doneAnalyzer) + L"\n\n" + cable + L"\n" + worst, layout::kFinishTextW).cy) * 100 / S(244));
            SelectObject(dc, old);
            DeleteObject(font);
        }
        CHECK(bad.empty() && note <= 100 && finish <= 100 && offline <= 100, "%s: a lap és a záró szöveg elfér (megjegyzés %d%%, záró szöveg %d%%, két hibával %d%%)%s", code, note, finish, offline, bad.c_str());
    }
    DeleteDC(dc);
    aq_i18n::set(lang);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    const fs::path dir = fs::temp_directory_path() / (L"aq-video-setup-" + std::to_wstring(std::random_device{}()));
    fs::create_directories(dir);
    testUrls();
    {
        Server srv;
        CHECK(srv.start(), "a helyi próbakiszolgáló elindult");
        testFetch(dir, srv);
        testSetup(dir, srv);
    }
    testTexts();
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(!fs::exists(dir), "a próba nem hagy maga után fájlt");
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
