#pragma once
/**
 * @file durable_file.hpp
 * @brief Fájlírás, amely írás közbeni leállásnál (összeomlás, áramkimaradás) is ép állapotot hagy.
 *
 * Menete: ideiglenes fájl („<név>.tmp”) → a tartalom lemezre ürítése → átnevezés a végleges névre. A cél így vagy a
 * régi, vagy az új tartalmat adja, felet soha. Az ürítés hibája is hiba (tele lemez, kihúzott meghajtó).
 *
 * POSIX-on a fájl joga 0600. Az átnevezés tartóssá tételéhez a mappát is üríteni kell (syncDir); Windowson ezt a
 * MOVEFILE_WRITE_THROUGH végzi.
 *
 * Valós idejű (audió-) szálról soha nem hívható: lemezműveletre vár.
 */
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace aqulify::durable {

enum class Status {
    Ok,
    Failed,    // a cél változatlan, az ideiglenes fájl törölve
    Crashed    // csak teszt: a megadott lépésnél „megállt a program”, a lemez úgy maradt
};

/**
 * Teszt-illesztés: a megadott lépés előtt hívódik ("open", "data": a tartalom fele már kiírva, "sync", "rename").
 * Ok: folytatás; Failed: a lépés hibát ad; Crashed: azonnali megállás, takarítás nélkül.
 */
using FaultHook = std::function<Status(const char* step, const std::filesystem::path& target)>;

#ifndef _WIN32
/** A megnyitott fájl lemezre ürítése (macOS-en a meghajtó saját gyorsítótárán át is, ha a fájlrendszer tudja). */
inline bool flushFd(int fd) {
#if defined(__APPLE__) && defined(F_FULLFSYNC)
    if (::fcntl(fd, F_FULLFSYNC) == 0) return true;
#endif
    int r;
    do { r = ::fsync(fd); } while (r != 0 && errno == EINTR);
    return r == 0;
}
#endif

/** Az adatok kiírása egy új (vagy lenullázott) fájlba, a végén lemezre ürítéssel. */
inline Status writeTemp(const std::filesystem::path& tmp, const std::filesystem::path& target, const void* data, size_t size,
                        const FaultHook& fault) {
    const char* p = static_cast<const char*>(data);
    const size_t half = size / 2;
    if (fault) {
        if (const Status s = fault("open", target); s != Status::Ok) return s;
    }
#ifdef _WIN32
    HANDLE h = CreateFileW(tmp.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return Status::Failed;
    auto put = [&](size_t from, size_t to) {
        while (from < to) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(to - from, 256 * 1024));
            DWORD written = 0;
            if (!WriteFile(h, p + from, chunk, &written, nullptr) || written == 0) return false;
            from += written;
        }
        return true;
    };
    auto flush = [&] { return FlushFileBuffers(h) != 0; };
    auto shut = [&] { return CloseHandle(h) != 0; };
#else
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return Status::Failed;
    auto put = [&](size_t from, size_t to) {
        while (from < to) {
            const ssize_t w = ::write(fd, p + from, to - from);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return false;
            from += static_cast<size_t>(w);
        }
        return true;
    };
    auto flush = [&] { return flushFd(fd); };
    auto shut = [&] { return ::close(fd) == 0; };
#endif
    Status st = put(0, half) ? Status::Ok : Status::Failed;
    if (st == Status::Ok && fault) st = fault("data", target);
    if (st == Status::Ok && !put(half, size)) st = Status::Failed;
    if (st == Status::Ok && fault) st = fault("sync", target);
    if (st == Status::Ok && !flush()) st = Status::Failed;
    if (!shut() && st == Status::Ok) st = Status::Failed;
    return st;
}

/** Fájl cseréje vagy létrehozása (lásd a fájl elején). A mappa ürítése a hívó dolga: több fájl után elég egyszer. */
inline Status writeFile(const std::filesystem::path& target, const void* data, size_t size, const FaultHook& fault = nullptr) {
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    Status st = writeTemp(tmp, target, data, size, fault);
    if (st == Status::Ok && fault) st = fault("rename", target);
    if (st == Status::Ok) {
#ifdef _WIN32
        // A víruskereső vagy a keresőindex rövid időre foghatja a fájlt: néhány próba
        st = Status::Failed;
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (MoveFileExW(tmp.wstring().c_str(), target.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                st = Status::Ok;
                break;
            }
            const DWORD err = GetLastError();
            if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION) break;
            Sleep(20);
        }
#else
        if (::rename(tmp.c_str(), target.c_str()) != 0) st = Status::Failed;
#endif
    }
    if (st == Status::Failed) {
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    }
    return st;
}

/** A mappa bejegyzéseinek lemezre ürítése (új nevek, törlések); ahol nem támogatott, nem hiba. */
inline void syncDir(const std::filesystem::path& dir) {
#ifndef _WIN32
    const int fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    (void)flushFd(fd);
    ::close(fd);
#else
    (void)dir;
#endif
}

} // namespace aqulify::durable
