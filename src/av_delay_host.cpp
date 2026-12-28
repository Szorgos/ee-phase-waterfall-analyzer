/**
 * @file av_delay_host.cpp
 * @brief A böngésző indítja (Native Messaging): a motor által kiírt késést (av_delay_export.hpp) adja tovább a bővítménynek.
 *
 * Üzenet csak kifelé megy: 4 bájt hossz (a gép bájtsorrendjében), majd {"v":1,"on":true,"ms":478}. on: fut-e a motor (ha
 * nem, ms = 0). Induláskor egyszer, utána csak változáskor. A bejövő bájtokat nem értelmezi, csak eldobja; a bemenet lezárása (a böngésző vagy a bővítmény leállt) a
 * kilépés jele. Hálózatot nem használ, nem ír semmit, és az Aqulify mappájából egyetlen fájlt olvas, a számot.
 */
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <csignal>
#endif

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "av_delay_export.hpp"

using namespace ee_analyzer;

namespace {

constexpr std::chrono::milliseconds kPoll{500};

#ifdef _WIN32
std::wstring delayFile() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    std::wstring p = std::wstring(buf, n) + L"\\Aqulify\\";
    for (const char* c = avdelay::kFileName; *c; ++c) p += static_cast<wchar_t>(*c);
    return p;
}

/** Fut-e a motor: a mutexét csak megnyitja, nem várja meg és nem foglalja le. */
bool engineRunning(const std::wstring&) {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, avdelay::kEngineMutex);
    if (m) CloseHandle(m);
    return m || GetLastError() == ERROR_ACCESS_DENIED;
}

std::string readDelay(const std::wstring& path) {
    // A megosztás mindent enged: a motor közben is lecserélheti a fájlt
    const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    char buf[avdelay::kMaxFileBytes + 1];
    DWORD n = 0;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = GetFileType(f) == FILE_TYPE_DISK && GetFileInformationByHandle(f, &info) &&
                    !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                    ReadFile(f, buf, sizeof(buf), &n, nullptr);
    CloseHandle(f);
    return ok ? std::string(buf, n) : std::string();
}

bool readSome(char* buf, size_t cap) {
    DWORD n = 0;
    return ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, static_cast<DWORD>(cap), &n, nullptr) && n > 0;
}
bool writeAll(const char* p, size_t n) {
    while (n > 0) {
        DWORD w = 0;
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), p, static_cast<DWORD>(n), &w, nullptr) || w == 0) return false;
        p += w;
        n -= w;
    }
    return true;
}
#else
std::string delayFile() {
    const char* home = std::getenv("HOME");
#ifdef __APPLE__
    if (!home || !*home) return {};
    return std::string(home) + "/Library/Application Support/Aqulify/" + avdelay::kFileName;
#else   // Linuxon nem telepítjük (a rendszer jelzi a késést), csak a teszteknek
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) return std::string(xdg) + "/aqulify/" + avdelay::kFileName;
    return home && *home ? std::string(home) + "/.config/aqulify/" + avdelay::kFileName : std::string();
#endif
}

/** Fut-e a motor: zárolva tartja-e a fájlját (RunLock). */
bool engineRunning(const std::string& path) {
    const std::string lock = path.substr(0, path.find_last_of('/') + 1) + avdelay::kLockName;
    const int f = ::open(lock.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (f < 0) return false;
    const bool held = ::flock(f, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    ::close(f);
    return held;
}

std::string readDelay(const std::string& path) {
    const int f = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);   // csőre, hivatkozásra nem vár, nem követi
    if (f < 0) return {};
    struct stat st{};
    char buf[avdelay::kMaxFileBytes + 1];
    ssize_t n = -1;
    if (::fstat(f, &st) == 0 && S_ISREG(st.st_mode)) n = ::read(f, buf, sizeof(buf));
    ::close(f);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
}

bool readSome(char* buf, size_t cap) {
    ssize_t n;
    do n = ::read(STDIN_FILENO, buf, cap); while (n < 0 && errno == EINTR);
    return n > 0;
}
bool writeAll(const char* p, size_t n) {
    while (n > 0) {
        const ssize_t w = ::write(STDOUT_FILENO, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        p += w;
        n -= static_cast<size_t>(w);
    }
    return true;
}
#endif

bool send(bool on, int ms) {
    const std::string body = std::string("{\"v\":1,\"on\":") + (on ? "true" : "false") + ",\"ms\":" + std::to_string(ms) + "}";
    const uint32_t len = static_cast<uint32_t>(body.size());
    std::string frame(sizeof(len), '\0');
    std::memcpy(frame.data(), &len, sizeof(len));
    frame += body;
    return writeAll(frame.data(), frame.size());
}

} // namespace

int main() {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    // A bezárt bemenet azonnal leállítja a programot; a szálat ezért nem kell bevárni
    std::thread([] {
        char buf[4096];
        while (readSome(buf, sizeof(buf))) {}
        std::_Exit(0);
    }).detach();

    const auto path = delayFile();
    int last = -1;
    bool lastOn = false;
    for (;;) {
        // Hiányzó, hibás vagy épp cserélt fájl: 0, tehát nincs igazítás
        const bool on = !path.empty() && engineRunning(path);
        const int ms = on ? avdelay::parse(readDelay(path)).value_or(0) : 0;
        if (ms != last || on != lastOn) {
            if (!send(on, ms)) return 0;
            last = ms;
            lastOn = on;
        }
        std::this_thread::sleep_for(kPoll);
    }
}
