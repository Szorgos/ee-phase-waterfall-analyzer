/**
 * @file page_lock.cpp
 * @brief A zene memóriájának védelme a lapozás ellen (a leírás: page_lock.hpp).
 */
#include "page_lock.hpp"

#include <cstdio>
#include <fstream>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace ee_analyzer::pagelock {

#ifdef _WIN32

namespace {
std::mutex g_wsMutex;

/** A munkakészlet határainak eltolása: a VirtualLock csak az alsó határig enged rögzíteni. */
bool growWorkingSet(size_t n, bool up) {
    SIZE_T lo = 0, hi = 0;
    const HANDLE me = ::GetCurrentProcess();
    if (!::GetProcessWorkingSetSize(me, &lo, &hi)) return false;
    const SIZE_T d = n + (1u << 20);   // a lapokra kerekítésnek és a folyamat többi részének
    if (!up && (lo <= d || hi <= d)) return false;
    return ::SetProcessWorkingSetSize(me, up ? lo + d : lo - d, up ? hi + d : hi - d) != 0;
}
} // namespace

bool lock(void* p, size_t n) {
    if (!p || n == 0) return false;
    std::lock_guard<std::mutex> lk(g_wsMutex);
    if (!growWorkingSet(n, true)) return false;
    if (::VirtualLock(p, n)) return true;
    growWorkingSet(n, false);
    return false;
}

void unlock(void* p, size_t n) {
    if (!p || n == 0) return;
    std::lock_guard<std::mutex> lk(g_wsMutex);
    ::VirtualUnlock(p, n);
    growWorkingSet(n, false);
}

const char* callName() noexcept { return "virtuallock"; }

#else

bool lock(void* p, size_t n) { return p && n > 0 && ::mlock(p, n) == 0; }
void unlock(void* p, size_t n) {
    if (p && n > 0) ::munlock(p, n);
}
const char* callName() noexcept { return "mlock"; }

#endif

#if defined(__linux__)

namespace {
std::string readLine(const std::string& path) {
    std::ifstream f(path);
    std::string s;
    std::getline(f, s);
    return s;
}

bool writeLine(const std::string& path, const std::string& v) {
    std::ofstream f(path);
    f << v;
    f.close();
    return !f.fail();
}

/** A motor saját szolgáltatásának memory.swap.max fájlja; üres: nem a saját szolgáltatásában fut. */
std::string ownSwapFile(const std::string& selfFile, const std::string& root) {
    std::ifstream self(selfFile);
    std::string line;
    while (std::getline(self, line)) {
        if (line.rfind("0::/", 0) != 0) continue;
        const std::string dir = line.substr(3), name = dir.substr(dir.find_last_of('/') + 1);
        const std::string ext = ".service";
        if (name.rfind("aqulify", 0) != 0 || name.size() <= ext.size() || name.compare(name.size() - ext.size(), ext.size(), ext) != 0) return {};
        return root + dir + "/memory.swap.max";
    }
    return {};
}

/** A szolgáltatás beállított MemorySwapMax értéke a systemd szerint („infinity”: nincs korlát); üres: nem kérdezhető le. */
std::string askSystemd(const std::string& unit) {
    if (unit.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789@._-") != std::string::npos) return {};
    FILE* p = ::popen(("systemctl --user show -p MemorySwapMax --value -- " + unit + " 2>/dev/null").c_str(), "re");
    if (!p) return {};
    char b[64] = {};
    const bool ok = std::fgets(b, sizeof(b), p) != nullptr;
    ::pclose(p);
    std::string s = ok ? b : "";
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
} // namespace

void SwapGuard::recover(const std::function<std::string(const std::string&)>& ask) {
    if (!file_.empty()) return;
    const std::string f = ownSwapFile(selfFile_, root_);
    if (f.empty() || readLine(f) != "0") return;
    const std::string dir = f.substr(0, f.find_last_of('/')), unit = dir.substr(dir.find_last_of('/') + 1);
    const std::string want = ask ? ask(unit) : askSystemd(unit);
    if (want == "infinity") writeLine(f, "max");
    else if (want != "0" && !want.empty() && want.find_first_not_of("0123456789") == std::string::npos) writeLine(f, want);
}

bool SwapGuard::engage() {
    if (!file_.empty()) {
        if (readLine(file_) == "0") return true;
        return writeLine(file_, "0") && readLine(file_) == "0";   // a rendszer közben felülírta
    }
    const std::string f = ownSwapFile(selfFile_, root_);
    if (f.empty()) return false;
    const std::string was = readLine(f);
    if (was.empty() || was == "0") return was == "0";   // eleve tiltva: nincs mit visszaállítani
    if (!writeLine(f, "0")) return false;
    file_ = f;
    original_ = was;
    return readLine(f) == "0";
}

void SwapGuard::release() {
    if (file_.empty()) return;
    writeLine(file_, original_);
    file_.clear();
}

#else

void SwapGuard::recover(const std::function<std::string(const std::string&)>&) {}
bool SwapGuard::engage() { return false; }
void SwapGuard::release() {}

#endif

} // namespace ee_analyzer::pagelock
