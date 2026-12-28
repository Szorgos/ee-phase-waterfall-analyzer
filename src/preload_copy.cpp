/**
 * @file preload_copy.cpp
 * @brief A korábbi verziók fájlmásolatainak takarítása (a leírás: preload_copy.hpp).
 */
#include "preload_copy.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ee_analyzer::player::preload {

namespace fs = std::filesystem;

namespace {

/** UTF-8 szöveg <-> útvonal (Windowson is helyes; C++20-ban a u8string char8_t). */
fs::path pathFromUtf8(const std::string& s) {
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
#else
    return fs::u8path(s);
#endif
}

std::string pathToUtf8(const fs::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

constexpr const char* kPrefix = "aq-";
constexpr const char* kLockExt = ".lock";
constexpr size_t kTagLen = 16;

/** Valódi (nem hivatkozás) mappa-e, és POSIX-on a mi felhasználónké-e (a /tmp közös). */
bool isOwnDirectory(const fs::path& dir) {
#ifdef _WIN32
    std::error_code ec;
    return fs::symlink_status(dir, ec).type() == fs::file_type::directory && !ec;
#else
    struct stat st {};
    return ::lstat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == ::geteuid();
#endif
}

/** A zárfájl megnyitása és zárolása várakozás nélkül; -1: nem sikerült (pl. a gazda él). */
intptr_t openLocked(const fs::path& p, bool create) {
#ifdef _WIN32
    // Megosztás nélkül nyitva: amíg a gazda folyamata fut, más nem nyithatja meg és nem törölheti
    const HANDLE h = ::CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, create ? CREATE_NEW : OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    return h == INVALID_HANDLE_VALUE ? -1 : reinterpret_cast<intptr_t>(h);
#else
    // O_CLOEXEC: a motor által indított segédprogram ne örökölje (és ne tartsa életben) a zárat
    const int fd = ::open(p.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT | O_EXCL : 0), 0600);
    if (fd < 0) return -1;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
#endif
}

void closeLocked(intptr_t h) {
    if (h == -1) return;
#ifdef _WIN32
    ::CloseHandle(reinterpret_cast<HANDLE>(h));
#else
    ::close(static_cast<int>(h));
#endif
}

/** „aq-<jel>.lock” névből a jel; üres: nem ilyen név. */
std::string tagOfLock(const std::string& name) {
    const std::string pre = kPrefix, ext = kLockExt;
    if (name.size() != pre.size() + kTagLen + ext.size()) return {};
    if (name.compare(0, pre.size(), pre) != 0 || name.compare(pre.size() + kTagLen, ext.size(), ext) != 0) return {};
    const std::string tag = name.substr(pre.size(), kTagLen);
    return tag.find_first_not_of("0123456789abcdef") == std::string::npos ? tag : std::string();
}

} // namespace

fs::path directory() {
    std::error_code ec;
    if (const char* x = std::getenv("XDG_RUNTIME_DIR"); x && *x && fs::is_directory(x, ec)) return fs::path(x) / "aqulify-preload";
    return fs::temp_directory_path(ec) / "aqulify-preload";
}

std::shared_ptr<Owner> Owner::create(const fs::path& dir) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!isOwnDirectory(dir)) return nullptr;
#ifndef _WIN32
    ::chmod(dir.c_str(), 0700);
#endif
    std::random_device rd;
    for (int i = 0; i < 8; ++i) {
        char tag[kTagLen + 1];
        std::snprintf(tag, sizeof(tag), "%08x%08x", static_cast<unsigned>(rd()), static_cast<unsigned>(rd()));
        const fs::path lock = dir / (std::string(kPrefix) + tag + kLockExt);
        const intptr_t h = openLocked(lock, /*create=*/true);
        if (h == -1) continue;
        std::shared_ptr<Owner> o(new Owner);
        o->dir_ = dir;
        o->lockPath_ = lock;
        o->tag_ = tag;
        o->handle_ = h;
        return o;
    }
    return nullptr;
}

Owner::~Owner() {
    std::error_code ec;
#ifdef _WIN32
    closeLocked(handle_);   // Windowson a megosztás nélkül nyitott fájl csak bezárás után törölhető
    fs::remove(lockPath_, ec);
#else
    fs::remove(lockPath_, ec);
    closeLocked(handle_);
#endif
}

fs::path Owner::nextPath(const fs::path& ext) {
    fs::path p = dir_ / (std::string(kPrefix) + tag_ + "-" + std::to_string(counter_++));
    p += ext;
    return p;
}

uint64_t fileBytes(const std::string& path) {
    std::error_code ec;
    const uint64_t n = fs::file_size(pathFromUtf8(path), ec);
    return ec ? 0 : n;
}

size_t removeStale(const fs::path& dir) {
    if (!isOwnDirectory(dir)) return 0;
    std::error_code ec;
    std::vector<std::pair<fs::path, std::string>> files;   // útvonal és név; a bejárás alatt nem törlünk
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->symlink_status(e2).type() != fs::file_type::regular || e2) continue;   // hivatkozást nem követünk
        files.emplace_back(it->path(), pathToUtf8(it->path().filename()));
    }
    size_t removed = 0;
    for (const auto& [lockPath, lockName] : files) {
        const std::string tag = tagOfLock(lockName);
        if (tag.empty()) continue;
        const intptr_t h = openLocked(lockPath, /*create=*/false);
        if (h == -1) continue;   // a gazda él (vagy nem dönthető el): nem nyúlunk hozzá
        const std::string own = std::string(kPrefix) + tag + "-";
        for (const auto& [p, name] : files)
            if (name.compare(0, own.size(), own) == 0 && fs::remove(p, ec)) ++removed;
#ifdef _WIN32
        closeLocked(h);
        fs::remove(lockPath, ec);
#else
        fs::remove(lockPath, ec);
        closeLocked(h);
#endif
    }
    return removed;
}

} // namespace ee_analyzer::player::preload
