/**
 * @file test_video_library.cpp
 * @brief A libmpv megkeresése macOS-en (macos/engine/video_library.hpp), ideiglenes mappákban utánzott csomagkezelőkkel.
 */
#include "../macos/engine/video_library.hpp"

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

    std::error_code ec;
    fs::remove_all(t, ec);
    std::printf("%s (%d hiba)\n", failures ? "SIKERTELEN" : "Minden rendben", failures);
    return failures ? 1 : 0;
}
