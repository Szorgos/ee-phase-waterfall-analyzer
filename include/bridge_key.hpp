#pragma once
/**
 * @file bridge_key.hpp
 * @brief A felület és a motor közös helyi kulcsa: a fájlból betöltött felület ezzel igazolja magát a hídnál.
 *
 * A kulcs 32 véletlen bájt (64 hexadecimális jegy) a felhasználó saját beállítási mappájában, a language.txt mellett
 * (bridge.key; Linuxon 0600). Egyszer jön létre, és megmarad: a motor újraindulása után a nyitva lévő ablak is vissza
 * tud csatlakozni. A motor és az ablak közül az hozza létre, amelyik előbb indul (kizárólagos létrehozás).
 *
 * Az ablak a lap betöltése előtt futó szkripttel adja át (initScript). Ha a felület böngészőben nyílik, egy csak a
 * felhasználónak olvasható indítólap viszi tovább (launchPage), így a kulcs nem kerül a parancssorba.
 *
 * A kulcs naplóba, hibajelentésbe és hibaüzenetbe nem kerülhet; a függvények hibaszövege csak az okot tartalmazza.
 */
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <system_error>
#include <thread>

#include "aq_i18n.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ee_analyzer::bridge_key {

constexpr size_t kHexLen = 64;

inline bool valid(const std::string& k) {
    return k.size() == kHexLen &&
           std::all_of(k.begin(), k.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

/** Új kulcs (std::random_device: /dev/urandom, arc4random, rand_s). */
inline std::string generate() {
    static const char* hx = "0123456789abcdef";
    std::random_device rd;
    std::string k;
    while (k.size() < kHexLen) {
        uint32_t v = rd();
        for (int i = 0; i < 8; ++i, v >>= 4) k += hx[v & 15];
    }
    return k;
}

/** A felhasználó beállítási mappája (ahol a language.txt is van); üres, ha nincs ilyen. */
inline std::filesystem::path directory(bool create) {
    const auto f = aq_i18n::settingsFile(create);
    return f.empty() ? std::filesystem::path() : std::filesystem::path(f).parent_path();
}

inline std::filesystem::path defaultPath(bool create) {
    const std::filesystem::path d = directory(create);
    return d.empty() ? d : d / "bridge.key";
}

namespace detail {

enum class Read { Ok, Missing, Bad };

#ifdef _WIN32
/** Csak a kód: a rendszer szövege a gép kódlapján jönne, az UTF-8-as naplóban olvashatatlanul. */
inline std::string systemError(DWORD e) { return "Windows-hibakód " + std::to_string(e); }

/** loose: más felhasználó is olvashatta (Windowson a mappa jogai döntenek, ezért mindig hamis). */
inline Read readFile(const std::filesystem::path& p, std::string& out, bool* loose = nullptr) {
    if (loose) *loose = false;
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? Read::Missing : Read::Bad;
    }
    char buf[kHexLen + 1];
    DWORD n = 0;
    const BOOL ok = ReadFile(f, buf, sizeof(buf), &n, nullptr);
    CloseHandle(f);
    out.assign(buf, ok ? n : 0);
    return valid(out) ? Read::Ok : Read::Bad;
}

/** Új fájl, csak ha még nincs ilyen; exists: már volt. A %LOCALAPPDATA% jogai öröklődnek (a felhasználó és a rendszer). */
inline bool writeNew(const std::filesystem::path& p, const std::string& data, bool& exists, std::string& err) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        exists = e == ERROR_FILE_EXISTS;
        err = systemError(e);
        return false;
    }
    exists = false;
    DWORD n = 0;
    const bool ok = WriteFile(f, data.data(), static_cast<DWORD>(data.size()), &n, nullptr) && n == data.size();
    if (!ok) err = systemError(GetLastError());
    CloseHandle(f);
    if (!ok) DeleteFileW(p.c_str());
    return ok;
}

inline bool replace(const std::filesystem::path& from, const std::filesystem::path& to, std::string& err) {
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    err = systemError(GetLastError());
    return false;
}

inline unsigned long processId() { return GetCurrentProcessId(); }
#else
/** loose: a fájl jogai szerint más felhasználó is olvashatta. */
inline Read readFile(const std::filesystem::path& p, std::string& out, bool* loose = nullptr) {
    if (loose) *loose = false;
    const int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT ? Read::Missing : Read::Bad;
    struct stat st{};
    // Csak a saját, közönséges fájlunk jó
    const bool own = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == ::geteuid();
    if (loose) *loose = own && (st.st_mode & 077) != 0;
    char buf[kHexLen + 1];
    const ssize_t n = own ? ::read(fd, buf, sizeof(buf)) : 0;
    ::close(fd);
    out.assign(buf, n > 0 ? static_cast<size_t>(n) : 0);
    return valid(out) ? Read::Ok : Read::Bad;
}

/** Új, csak a felhasználónak olvasható fájl, csak ha még nincs ilyen; exists: már volt. */
inline bool writeNew(const std::filesystem::path& p, const std::string& data, bool& exists, std::string& err) {
    const int fd = ::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        exists = errno == EEXIST;
        err = std::strerror(errno);
        return false;
    }
    exists = false;
    const bool ok = ::write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size());
    if (!ok) err = std::strerror(errno);
    ::close(fd);
    if (!ok) ::unlink(p.c_str());
    return ok;
}

inline bool replace(const std::filesystem::path& from, const std::filesystem::path& to, std::string& err) {
    if (std::rename(from.c_str(), to.c_str()) == 0) return true;
    err = std::strerror(errno);
    return false;
}

inline unsigned long processId() { return static_cast<unsigned long>(::getpid()); }
#endif

/** Csere átmeneti fájlon át: a cél vagy a régi, vagy az új tartalom, félkész soha. */
inline bool writeReplacing(const std::filesystem::path& p, const std::string& data, std::string& err) {
    std::filesystem::path tmp = p;
    tmp += "." + std::to_string(processId()) + ".tmp";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);   // egy korábbi, azonos folyamatszámú futás maradéka
    bool exists = false;
    if (!writeNew(tmp, data, exists, err)) return false;
    if (replace(tmp, p, err)) return true;
    std::filesystem::remove(tmp, ec);
    return false;
}

}  // namespace detail

/** A meglévő kulcs; üres, ha nincs vagy nem használható. Nem hoz létre semmit (a híd ezt hívja kézfogáskor). */
inline std::string load(const std::filesystem::path& p) {
    std::string k;
    return !p.empty() && detail::readFile(p, k) == detail::Read::Ok ? k : std::string();
}
inline std::string load() { return load(defaultPath(false)); }

/**
 * A kulcs betöltése; ha még nincs, létrehozza, ha sérült vagy más is olvashatta, újat ír a helyére.
 * @param err hiba esetén az ok (a kulcs nélkül). Üres visszatérés: nincs használható kulcs, a hívó nem léphet tovább nélküle.
 */
inline std::string ensure(const std::filesystem::path& p, std::string& err) {
    err.clear();
    if (p.empty()) { err = "nincs beállítási mappa"; return {}; }
    std::string k;
    for (int i = 0; i < 10; ++i) {
        bool loose = false;
        const detail::Read r = detail::readFile(p, k, &loose);
        if (r == detail::Read::Ok && !loose) return k;
        if (r == detail::Read::Ok) break;   // más is olvashatta: új kulcs kell
        if (r == detail::Read::Missing) {
            const std::string fresh = generate();
            bool exists = false;
            if (detail::writeNew(p, fresh, exists, err)) { err.clear(); return fresh; }
            if (!exists) return {};
        }
        // Épp most írja a másik folyamat: megvárjuk, amíg teljes lesz
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // Olyan fájlrendszeren, amely nem ismeri a jogokat (pl. exFAT), az új fájl is mindenkinek olvasható: ott ez marad
    if (!detail::writeReplacing(p, generate(), err)) return {};
    if (detail::readFile(p, k) == detail::Read::Ok) { err.clear(); return k; }
    err = "a frissen írt fájl nem olvasható vissza";
    return {};
}
inline std::string ensure(std::string& err) { return ensure(defaultPath(true), err); }

/** A motor oldala (BridgeCallbacks::localKey): induláskor gondoskodik a kulcsról, kézfogáskor a fájlból olvassa. */
inline std::function<std::string()> engineProvider(const std::filesystem::path& p) {
    std::string err;
    if (ensure(p, err).empty())
        std::cerr << "[Hiba] A felület helyi kulcsa nem írható (" << p.string() << "): " << err
                  << ". A fájlból vagy böngészőben megnyitott felület így nem tud csatlakozni.\n";
    return [p] { return load(p); };
}
inline std::function<std::string()> engineProvider() { return engineProvider(defaultPath(true)); }

/**
 * A lap betöltése előtt futó szkript a saját ablakhoz; csak a saját lap fő keretének adja át: alapból a fájlból
 * betöltöttnek, origin megadásakor (a Windows-ablak virtuális címe) csak annak.
 */
inline std::string initScript(const std::string& key, const std::string& origin = {}) {
    if (!valid(key)) return {};
    const std::string own = origin.empty() ? "location.protocol==='file:'" : "location.origin==='" + origin + "'";
    return "if(" + own + "&&window===window.top)window.__aqBridgeKey='" + key + "';";
}

/** Az indítólap tartalma: a felület címére lép, a kulcsot a cím # utáni részében adja át. */
inline std::string launchPageHtml(const std::string& url, const std::string& key) {
    static const char* hx = "0123456789abcdef";
    std::string js;
    for (const char ch : url) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == '"' || c == '\\' || c == '<' || c == '>' || c == '&') js += std::string("\\x") + hx[c >> 4] + hx[c & 15];
        else js += ch;
    }
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Aqulify</title></head><body><script>location.replace(\"" + js +
           "#aqkey=" + key + "\");</script></body></html>\n";
}

/**
 * Böngészőben nyíló felülethez: az indítólap megírása a kulcs mellé. Üres visszatérés: nem sikerült (a hívó az eredeti
 * címet nyithatja meg, de az a felület kulcs nélkül nem csatlakozik).
 */
inline std::filesystem::path launchPage(const std::string& url, const std::filesystem::path& dir, std::string& err) {
    if (dir.empty()) { err = "nincs beállítási mappa"; return {}; }
    const std::string key = ensure(dir / "bridge.key", err);
    if (key.empty()) return {};
    const std::filesystem::path page = dir / "open-ui.html";
    return detail::writeReplacing(page, launchPageHtml(url, key), err) ? page : std::filesystem::path();
}
inline std::filesystem::path launchPage(const std::string& url, std::string& err) { return launchPage(url, directory(true), err); }

}  // namespace ee_analyzer::bridge_key
