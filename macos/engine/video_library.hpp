#pragma once
/**
 * @file video_library.hpp
 * @brief A libmpv megkeresése macOS-en: csak a csomagkezelők rögzített mappáiban, és csak ha más felhasználó nem írhatja.
 *
 * Környezeti változóból, PATH-ból, a munkamappából nem keresünk. Betölteni nem ez a kód tölti be: a könyvtár a külön
 * videófolyamatba kerül, ott dől el, hogy használható-e. A megadott útvonal a fájl valódi helye, hogy az ellenőrzés után a
 * hivatkozás átállítása már ne számítson.
 *
 * Amit nem véd ki: a felhasználó saját jogaival futó program kicserélheti a könyvtárat (a Homebrew mappája a felhasználóé).
 */
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

namespace aq_mac_video {

struct Library {
    enum class State {
        Missing,   // egyik helyen sincs
        Unsafe,    // van, de más is írhatja, vagy kifelé mutat a csomagkezelő mappájából
        Found,
    };
    State state = State::Missing;
    std::string path;     // Found: a betöltendő fájl; Unsafe: a gyanús fájl vagy mappa (naplóba, felületre nem)
    std::string source;   // "homebrew" | "macports"
};

struct Place { std::string prefix, source; };

/** Ahol a futó program fajtájához (Apple Silicon vagy Intel) való könyvtár lehet. */
inline std::vector<Place> places() {
#if defined(__x86_64__)
    return { { "/usr/local", "homebrew" }, { "/opt/local", "macports" } };
#else
    return { { "/opt/homebrew", "homebrew" }, { "/opt/local", "macports" } };
#endif
}

/**
 * A rendszeré vagy a sajátunk, és más nem írhatja. A csoport csak akkor írhatja, ha a rendszergazdáké (macOS: wheel 0,
 * admin 80): a Homebrew mappái ilyenek, és ők úgyis bármit átírhatnak.
 */
inline bool ownOnly(const struct stat& s, uid_t me) {
    if (s.st_uid != 0 && s.st_uid != me) return false;
    if (s.st_mode & S_IWOTH) return false;
    return !(s.st_mode & S_IWGRP) || s.st_gid == 0 || s.st_gid == 80;
}

inline Library find(const std::vector<Place>& where = places(), uid_t me = ::getuid()) {
    namespace fs = std::filesystem;
    Library bad;
    for (const Place& p : where) {
        std::error_code ec;
        const fs::path link = fs::path(p.prefix) / "lib" / "libmpv.2.dylib";
        if (!fs::exists(fs::symlink_status(link, ec))) continue;
        Library l;
        l.source = p.source;
        l.path = link.string();
        l.state = Library::State::Unsafe;
        const fs::path root = fs::canonical(p.prefix, ec);
        const fs::path real = ec ? fs::path() : fs::canonical(link, ec);
        bool ok = !ec && fs::is_regular_file(real, ec);
        if (ok) {   // a valódi hely a csomagkezelő mappáján belül van-e (mappánként hasonlítva: /opt/homebrew-x nem az)
            const auto [r, f] = std::mismatch(root.begin(), root.end(), real.begin(), real.end());
            ok = r == root.end() && f != real.end();
        }
        // a hivatkozás mappájától és a fájltól a csomagkezelő mappájáig minden szint
        for (fs::path start : { fs::canonical(link.parent_path(), ec), real }) {
            while (ok) {
                struct stat s{};
                if (::stat(start.c_str(), &s) != 0 || !ownOnly(s, me)) {
                    ok = false;
                    l.path = start.string();
                }
                if (start == root || !start.has_relative_path()) break;
                start = start.parent_path();
            }
        }
        if (ok) {
            l.path = real.string();
            l.state = Library::State::Found;
            return l;
        }
        if (bad.state == Library::State::Missing) bad = l;   // a másik helyen még lehet jó
    }
    return bad;
}

} // namespace aq_mac_video
