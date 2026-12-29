/**
 * @file test_video_library.cpp
 * @brief A macOS-es videó rendszerfüggetlen részei: a telepítés folyamatcsoportja (macos/app/group_process.hpp), a libmpv megkeresése (macos/engine/video_library.hpp) ideiglenes mappákban
 *        utánzott csomagkezelőkkel, és a rajzolás mérete lassú gépen (macos/video/render_scale.hpp).
 */
#include "../macos/app/group_process.hpp"
#include "../macos/engine/video_library.hpp"
#include "../macos/video/render_scale.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace fs = std::filesystem;
using aq_mac_video::Library;
using aq_mac_video::Place;
using State = Library::State;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "[OK]  " : "[HIBA]", what);
    if (!ok) ++failures;
}

/** Egy csomagkezelő mappája, ahogy a Homebrew készíti: lib/libmpv.2.dylib -> ../Cellar/mpv/0.42.0/lib/libmpv.2.dylib */
static void brew(const fs::path& root) {
    fs::create_directories(root / "lib");
    fs::create_directories(root / "Cellar/mpv/0.42.0/lib");
    std::ofstream(root / "Cellar/mpv/0.42.0/lib/libmpv.2.dylib") << "x";
    fs::create_symlink("../Cellar/mpv/0.42.0/lib/libmpv.2.dylib", root / "lib/libmpv.2.dylib");
    for (const char* d : { "", "lib", "Cellar", "Cellar/mpv", "Cellar/mpv/0.42.0", "Cellar/mpv/0.42.0/lib" }) ::chmod((root / d).c_str(), 0755);
    ::chmod((root / "Cellar/mpv/0.42.0/lib/libmpv.2.dylib").c_str(), 0644);
}

int main() {
    ::umask(022);
    char tpl[] = "/tmp/aq-konyvtar-XXXXXX";
    if (!::mkdtemp(tpl)) return 2;
    const fs::path t = fs::canonical(tpl), h = t / "homebrew", m = t / "macports";
    const std::vector<Place> both = { { h.string(), "homebrew" }, { m.string(), "macports" } };
    const auto state = [&] { return aq_mac_video::find(both).state; };

    std::printf("A libmpv megkeresése\n");
    check(state() == State::Missing, "sehol sincs");
    fs::create_directories(m / "lib");
    check(state() == State::Missing, "a csomagkezelő megvan, a könyvtár nincs");
    brew(h);
    Library l = aq_mac_video::find(both);
    check(l.dir == (h / "lib").string(), "a felületnek a megszokott mappa");
    check(l.state == State::Found && l.source == "homebrew" && l.path == (h / "Cellar/mpv/0.42.0/lib/libmpv.2.dylib").string(), "Homebrew: a fájl valódi helye");
    check(aq_mac_video::find(both, ::getuid() + 1).state == (::getuid() == 0 ? State::Found : State::Unsafe), "más felhasználóé: nem jó");

    for (const char* d : { "lib", "Cellar/mpv", "Cellar/mpv/0.42.0/lib/libmpv.2.dylib", "" }) {
        const fs::path f = h / d;
        const mode_t was = fs::is_directory(f) ? 0755 : 0644;
        ::chmod(f.c_str(), was | 0002);
        const Library x = aq_mac_video::find(both);
        check(x.state == State::Unsafe && fs::equivalent(x.path, f), (std::string("bárki írhatja, nem jó: ") + (*d ? d : "a csomagkezelő mappája")).c_str());
        ::chmod(f.c_str(), was);
    }
    struct stat s{};
    s.st_uid = ::getuid();
    s.st_mode = S_IFDIR | 0775;
    s.st_gid = 80;
    check(aq_mac_video::ownOnly(s, ::getuid()), "a rendszergazdák csoportja írhatja: jó (a Homebrew ilyen)");
    s.st_gid = 20;
    check(!aq_mac_video::ownOnly(s, ::getuid()), "minden felhasználó csoportja írhatja: nem jó");

    // kifelé mutató hivatkozás, a mappa nevével kezdődő másik mappába is
    const fs::path out = t / "homebrew-mas";
    brew(out);
    fs::remove(h / "lib/libmpv.2.dylib");
    fs::create_symlink(out / "Cellar/mpv/0.42.0/lib/libmpv.2.dylib", h / "lib/libmpv.2.dylib");
    check(state() == State::Unsafe, "a csomagkezelő mappájából kifelé mutat: nem jó");
    brew(m / "x");   // a MacPorts sima fájlt tesz a lib mappába
    fs::copy_file(m / "x/Cellar/mpv/0.42.0/lib/libmpv.2.dylib", m / "lib/libmpv.2.dylib");
    l = aq_mac_video::find(both);
    check(l.state == State::Found && l.source == "macports" && l.path == (m / "lib/libmpv.2.dylib").string(), "ha az első helyen gyanús, a második még jó lehet");
    fs::remove(m / "lib/libmpv.2.dylib");
    fs::remove(h / "lib/libmpv.2.dylib");
    fs::create_symlink("../Cellar/nincs/libmpv.2.dylib", h / "lib/libmpv.2.dylib");
    check(state() == State::Unsafe, "sehová nem mutató hivatkozás: nem jó, és nem is dob kivételt");
    fs::remove(h / "lib/libmpv.2.dylib");
    fs::create_directory(h / "lib/libmpv.2.dylib");
    check(state() == State::Unsafe, "mappa a fájl helyén: nem jó");

    std::printf("A telepítés haladása (a sorok a valódi kimenetből)\n");
    using aq_mac_video::brewItem;
    check(brewItem("\x1b[32m==>\x1b[0m \x1b[1mInstalling mpv dependency: \x1b[32mmolten-vk\x1b[39m (1.4.2)\x1b[0m") == "molten-vk", "függőség neve");
    check(brewItem("\x1b[32m==>\x1b[0m \x1b[1mInstalling \x1b[32mmpv\x1b[39m\x1b[0m") == "mpv" && brewItem("==> Installing mpv") == "mpv", "maga a csomag, színekkel és nélkülük");
    check(brewItem("==> Installing dependencies for mpv: dav1d, mpg123").empty() && brewItem("==> Pouring mpv--0.42.0_1.arm64_tahoe.bottle.tar.gz").empty() &&
          brewItem("==> Installing <b>x</b>").empty() && brewItem("").empty(), "más sorból nem lesz név");

    std::printf("A telepítés folyamatcsoportja\n");
    using aq_mac_video::GroupProcess;
    {
        std::mutex mu;
        std::vector<std::string> lines;
        std::atomic<int> code{ -1 }, ends{ 0 };
        const auto line = [&](const std::string& s) { std::lock_guard<std::mutex> g(mu); lines.push_back(s); };
        const auto exit = [&](int c) { code = c; ++ends; };
        const auto run = [&](const char* script) {
            { std::lock_guard<std::mutex> g(mu); lines.clear(); }
            code = -1;
            ends = 0;
            return GroupProcess::start("/bin/sh", { "-c", script }, { "PATH=/usr/bin:/bin", "PROBA=ertek" }, line, exit);
        };
        const auto settle = [&] { for (int i = 0; i < 200 && ends == 0; ++i) ::usleep(10000); };
        auto p = run("echo egy; echo $PROBA >&2; read x || echo ures; exit 3");
        const bool ended = p && p->waitFor(3000);
        settle();
        check(ended && code == 3 && lines == std::vector<std::string>({ "egy", "ertek", "ures" }), "sorok, hibakimenet, üres bemenet, kilépési kód");
        ends = 0;
        code = -1;
        p = GroupProcess::start("/nincs/ilyen", {}, {}, line, exit);
        if (p) settle();   // van rendszer, ahol a hiba csak a gyerekben derül ki
        check(!p || code == 127, "nem létező parancs: hibával tér vissza, nem lóg");
        for (const char* script : { "sleep 300 & sleep 300 & echo indul; wait", "trap '' INT; (trap '' INT; sleep 300) & echo indul; while :; do sleep 0.1; done", "(sleep 300) & echo indul; exec sleep 300" }) {
            p = run(script);
            for (int i = 0; i < 200; ++i) { { std::lock_guard<std::mutex> g(mu); if (!lines.empty()) break; } ::usleep(10000); }
            const pid_t group = p->pid();
            const auto t0 = std::chrono::steady_clock::now();
            p->cancel();
            const bool quick = std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(50), over = p->waitFor(9000);
            settle();
            ::usleep(50000);
            check(quick && over && ends == 1 && ::kill(-group, 0) != 0, (std::string("megszakítás: azonnal visszatér, és egy gyerek sem marad: ") + std::string(script).substr(0, 26)).c_str());
        }
        p = run("sleep 300 & echo kesz");
        const pid_t left = p->pid();
        check(p->waitFor(3000), "háttérben maradt gyerek nyitva tartja a kimenetet: a vége akkor is megjön");
        settle();
        ::kill(-left, SIGKILL);
        check(code == 0 && ends == 1, "rendes végnél a kilépési kód számít");
    }

    std::printf("A rajzolás mérete\n");
    aq_mac_video::RenderScale r;
    r.film(30);
    int steps = 0;
    for (int i = 0; i < 3000; ++i) steps += r.add(i % 20 == 0 ? 0.2 : 0.010);
    check(steps == 0 && r.size(1920) == 1920, "gyors gép, egy-egy akadással: teljes méret");
    const auto settle = [&r](double fullCost) { for (int i = 0; i < 200; ++i) r.add(fullCost * r.scale() * r.scale()); return fullCost * r.scale() * r.scale(); };
    for (const double cost : { 0.060, 0.100, 0.200 }) {
        r.film(30);
        check(settle(cost) <= 0.8 / 30, (std::to_string(static_cast<int>(cost * 1000)) + " ms-os kocka: addig kicsinyít, amíg belefér").c_str());
    }
    settle(0.001);
    check(r.scale() < 1, "film közben nem nő vissza");
    r.film(24);
    check(r.scale() == 1, "új filmnél teljes mérettel kezd");
    r.film(60);
    r.add(0.020);
    settle(0.020);
    check(r.scale() == 0.75, "60 kép/s-nál szűkebb a határ");
    settle(5);
    check(r.scale() == 0.25 && r.size(0) == 0 && r.size(20) == 16, "a legkisebbnél megáll; a nem látszó kép mérete 0 marad");

    std::error_code ec;
    fs::remove_all(t, ec);
    std::printf("%s (%d hiba)\n", failures ? "SIKERTELEN" : "Minden rendben", failures);
    return failures ? 1 : 0;
}
