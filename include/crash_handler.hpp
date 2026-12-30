#pragma once
/**
 * @file crash_handler.hpp
 * @brief Összeomláskor egy rövid, helyi jel (crash.txt) a következő indítás jelentéséhez (beépített hibajelentés, R2).
 *
 * - Linux / macOS: jelzéskezelő (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT) és std::terminate.
 * - Windows: SetUnhandledExceptionFilter, a CRT SIGABRT-jelzése és std::terminate. A sérült memóriát
 *   (0xC0000374) a Windows a kezeletlen kivétel kezelője nélkül zárja le, ezért azt egy vektoros kezelő jegyzi fel.
 *   Betelt veremhez (0xC00000FD) a szálak tartalék vermet kapnak (crash_stack.hpp).
 *   A bejegyzés végén a hibázó modul és az azon belüli eltolás áll (module=exe+0x…, a főprogram betöltési címe:
 *   base=0x…); ebből a tools/crash_symbol.py a kiadás térképfájljával megadja a függvényt. Útvonal nincs benne.
 * - Utána: access=read|write|execute (csak Windowson), at=<a hibás memóriacím> és crashed=<az összeomlott szál neve>
 *   (a szívverés-regiszterből; „?”: nem figyelt szál). A cím csak akkor íródik ki, ha 64 KB alatti (NULL körüli) vagy
 *   lefoglalt memóriára mutat; különben at=unmapped / other, mert egy felülírt mutató értéke felhasználói adat is lehet.
 *   NINCS MEGVALÓSÍTVA: fail-fast (0xC0000409) – a Windows folyamaton belüli kezelőt ilyenkor nem hív.
 * - A kezelőben CSAK aszinkron-jelzésbiztos művelet van: előre megnyitott fájlleíró, write / WriteFile, kézi
 *   számkiírás; nincs foglalás, printf, iostream, zár. (A tools/check_signal_safe.py ezt a jelölt részt ellenőrzi.)
 * - Memóriakép nincs. A kezelő után a folyamat a rendszer alapértelmezése szerint áll le.
 */
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>

#include "watchdog.hpp"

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
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#endif

namespace aq::crash {

namespace detail {

#ifdef _WIN32
inline std::atomic<HANDLE>& fileHandle() { static std::atomic<HANDLE> h{ INVALID_HANDLE_VALUE }; return h; }
constexpr DWORD kHeapCorruption = 0xC0000374;     // STATUS_HEAP_CORRUPTION
inline std::atomic<bool> g_heapRecorded{ false };   // a sérült memória bejegyzése egyszer készül
inline std::atomic<uintptr_t> g_exeBase{ 0 };       // a főprogram betöltési címe (install)
#else
inline std::atomic<int>& fileFd() { static std::atomic<int> fd{ -1 }; return fd; }
alignas(16) inline char g_altStack[64 * 1024];
#endif
inline std::atomic<aq::wd::Registry*>& registry() { static std::atomic<aq::wd::Registry*> r{ nullptr }; return r; }

// AQ_SIGNAL_SAFE_BEGIN – innentől a jelölt végéig csak aszinkron-jelzésbiztos művelet (tools/check_signal_safe.py)
inline void putRaw(const char* s, size_t n) noexcept {
#ifdef _WIN32
    const HANDLE h = fileHandle().load();
    DWORD w = 0;
    if (h != INVALID_HANDLE_VALUE) WriteFile(h, s, static_cast<DWORD>(n), &w, nullptr);
    const HANDLE e = GetStdHandle(STD_ERROR_HANDLE);
    if (e != nullptr && e != INVALID_HANDLE_VALUE) WriteFile(e, s, static_cast<DWORD>(n), &w, nullptr);
#else
    const int fd = fileFd().load();
    if (fd >= 0) { const ssize_t r = ::write(fd, s, n); (void)r; }
    const ssize_t r2 = ::write(2, s, n);
    (void)r2;
#endif
}

inline void putStr(const char* s) noexcept {
    size_t n = 0;
    while (s[n]) ++n;
    putRaw(s, n);
}

inline void putNum(unsigned long long v) noexcept {
    char b[24];
    int i = 23;
    b[i] = 0;
    do { b[--i] = static_cast<char>('0' + v % 10); v /= 10; } while (v && i > 0);
    putStr(b + i);
}

inline void putHex(unsigned long long v) noexcept {
    char b[24];
    int i = 23;
    b[i] = 0;
    do { const unsigned d = static_cast<unsigned>(v & 0xF); b[--i] = static_cast<char>(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; } while (v && i > 2);
    b[--i] = 'x';
    b[--i] = '0';
    putStr(b + i);
}

inline const char* sigName(int sig) noexcept {
    switch (sig) {
        case SIGABRT: return "SIGABRT";
        case SIGSEGV: return "SIGSEGV";
        case SIGILL: return "SIGILL";
        case SIGFPE: return "SIGFPE";
#ifndef _WIN32
        case SIGBUS: return "SIGBUS";
#endif
        default: return "?";
    }
}

inline int64_t monotonicNs() noexcept {
#ifdef _WIN32
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return static_cast<int64_t>(static_cast<double>(c.QuadPart) * 1e9 / static_cast<double>(f.QuadPart));
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
#endif
}

/** A szálak utolsó címkéje (a regiszter atomikus mezőiből, másolás és foglalás nélkül). */
inline void dumpThreads() noexcept {
    aq::wd::Registry* reg = registry().load();
    if (!reg) return;
    const int64_t now = monotonicNs();
    const aq::wd::Slot* slots = reg->slots();
    for (int i = 0; i < aq::wd::kMaxSlots; ++i) {
        const aq::wd::Slot& s = slots[i];
        if (!s.used.load(std::memory_order_acquire)) continue;
        char name[aq::wd::kNameLen];
        for (size_t k = 0; k < aq::wd::kNameLen; ++k) name[k] = s.name[k];
        name[aq::wd::kNameLen - 1] = 0;
        const char* label = s.label.load(std::memory_order_relaxed);
        const int64_t last = s.lastNs.load(std::memory_order_relaxed);
        putStr("thread=");
        putStr(name);
        putStr(" label=");
        putStr(label ? label : "");
        putStr(" age_ms=");
        if (last <= 0) putStr("-1");
        else putNum(now > last ? static_cast<unsigned long long>((now - last) / 1000000) : 0ULL);
        putStr("\n");
    }
}

/** Az összeomlott (hívó) szál neve: " crashed=player-decoder"; több bejegyzésnél a legutóbb jelzőé, "?": nem figyelt szál. */
inline void putCrashedThread() noexcept {
    putStr(" crashed=");
    aq::wd::Registry* reg = registry().load();
    const uintptr_t self = aq::wd::threadId();
    const aq::wd::Slot* hit = nullptr;
    int64_t latest = 0;
    for (int i = 0; reg && i < aq::wd::kMaxSlots; ++i) {
        const aq::wd::Slot& s = reg->slots()[i];
        if (!s.used.load(std::memory_order_acquire) || s.threadId.load(std::memory_order_relaxed) != self) continue;
        const int64_t last = s.lastNs.load(std::memory_order_relaxed);
        if (last > latest) { latest = last; hit = &s; }
    }
    if (!hit) { putStr("?"); return; }
    char name[aq::wd::kNameLen];
    for (size_t k = 0; k < aq::wd::kNameLen; ++k) name[k] = hit->name[k];
    name[aq::wd::kNameLen - 1] = 0;
    putStr(name);
}

constexpr uintptr_t kNullZone = 0x10000;   // NULL + eltolás: ennyi alatt a cím biztosan nem adat

/** at: a hibás memóriacím, ha a rendszer megadta (POSIX: SIGSEGV / SIGBUS). */
inline void onSignal(int sig, const void* at = nullptr, bool hasAt = false) noexcept {
    putStr("AQ_CRASH signal=");
    putNum(static_cast<unsigned long long>(sig));
    putStr(" (");
    putStr(sigName(sig));
    putStr(")");
    if (hasAt) {
        putStr(" at=");
        if (reinterpret_cast<uintptr_t>(at) < kNullZone) putHex(reinterpret_cast<uintptr_t>(at));
        else putStr("other");
    }
    putCrashedThread();
    putStr("\n");
    dumpThreads();
#ifndef _WIN32
    // SA_RESETHAND: a kezelő már az alapértelmezett; az újra kiváltott jelzés a kezelő után leállítja a folyamatot
    raise(sig);
#endif
}

inline void onTerminate() noexcept {
    putStr("AQ_CRASH terminate (uncaught exception or std::terminate)");
    putCrashedThread();
    putStr("\n");
    std::abort();
}

#ifdef _WIN32
/** A saját memória olvasása rendszerhívással: hibás címnél hamis, nem újabb kivétel. */
inline bool readSelf(uintptr_t from, void* to, size_t n) noexcept {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(from), to, n, &got) && got == n;
}

/**
 * Egy betöltött DLL saját neve az exporttáblájából (pl. ntdll.dll). A betöltő zárját nem veszi fel, ezért nem a
 * GetModuleFileName adja. Csak egyszerű fájlnév fogadható el (betű, szám, . _ - +): útvonal nem kerülhet ki.
 */
inline bool moduleName(uintptr_t base, char* out, size_t cap) noexcept {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS nt;
    IMAGE_EXPORT_DIRECTORY ex;
    if (!readSelf(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (!readSelf(base + static_cast<uintptr_t>(dos.e_lfanew), &nt, sizeof(nt)) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
    const IMAGE_DATA_DIRECTORY& dir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (dir.VirtualAddress == 0 || !readSelf(base + dir.VirtualAddress, &ex, sizeof(ex)) || ex.Name == 0) return false;
    for (size_t i = 0; i < cap; ++i) {
        char c = 0;
        if (!readSelf(base + ex.Name + i, &c, 1)) return false;
        out[i] = c;
        if (c == 0) return i > 0;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_' || c == '-' || c == '+';
        if (!ok) return false;
    }
    return false;   // túl hosszú
}

/** A cím helye: " module=exe+0x… base=0x…"; más modulnál a DLL neve vagy "other", modulon kívül "?". */
inline void putModule(uintptr_t address) noexcept {
    const uintptr_t exe = g_exeBase.load();
    MEMORY_BASIC_INFORMATION mi;
    uintptr_t base = 0;
    if (VirtualQuery(reinterpret_cast<const void*>(address), &mi, sizeof(mi)) == sizeof(mi) && mi.State == MEM_COMMIT &&
        mi.Type == MEM_IMAGE)
        base = reinterpret_cast<uintptr_t>(mi.AllocationBase);
    putStr(" module=");
    if (base == 0) {
        putStr("?");
    } else {
        char name[48];
        if (base == exe) putStr("exe");
        else putStr(moduleName(base, name, sizeof(name)) ? name : "other");
        putStr("+");
        putHex(address - base);
    }
    putStr(" base=");
    putHex(exe);
}

/** Hozzáférési hiba: " access=write at=0x8" (a művelet és a hibás memóriacím); más kivételnél semmi. */
inline void putAccess(const EXCEPTION_RECORD& r) noexcept {
    if ((r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION && r.ExceptionCode != EXCEPTION_IN_PAGE_ERROR) || r.NumberParameters < 2) return;
    const ULONG_PTR op = r.ExceptionInformation[0], at = r.ExceptionInformation[1];
    putStr(op == 0 ? " access=read" : op == 1 ? " access=write" : op == 8 ? " access=execute" : " access=?");
    putStr(" at=");
    MEMORY_BASIC_INFORMATION mi;
    if (at == ~static_cast<ULONG_PTR>(0)) putStr("?");   // nem kanonikus cím: a processzor nem adja meg
    else if (at < kNullZone) putHex(at);
    else if (VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof(mi)) == sizeof(mi) && mi.State != MEM_FREE) putHex(at);
    else putStr("unmapped");
}

inline void recordException(const EXCEPTION_POINTERS* ep) noexcept {
    putStr("AQ_CRASH exception=");
    putHex(ep && ep->ExceptionRecord ? static_cast<unsigned long long>(ep->ExceptionRecord->ExceptionCode) : 0ULL);
    putStr(" address=");
    putHex(ep && ep->ExceptionRecord ? reinterpret_cast<unsigned long long>(ep->ExceptionRecord->ExceptionAddress) : 0ULL);
    if (ep && ep->ExceptionRecord) {
        putModule(reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress));
        putAccess(*ep->ExceptionRecord);
    }
    putCrashedThread();   // a kivételkezelő a hibázó szálon fut
    putStr("\n");
    dumpThreads();
}

inline DWORD exceptionCode(const EXCEPTION_POINTERS* ep) noexcept {
    return ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
}

inline LONG WINAPI onException(EXCEPTION_POINTERS* ep) noexcept {
    // Ha egy Windows-változat a sérült memóriánál ezt a kezelőt is hívja, ne legyen két bejegyzés
    if (exceptionCode(ep) != kHeapCorruption || !g_heapRecorded.exchange(true)) recordException(ep);
    return EXCEPTION_CONTINUE_SEARCH;
}

/** Minden kivételnél lefut (a lekezelteknél is), ezért csak a sérült memóriát jegyzi fel: az mindig végzetes. */
inline LONG WINAPI onVectored(EXCEPTION_POINTERS* ep) noexcept {
    if (exceptionCode(ep) == kHeapCorruption && !g_heapRecorded.exchange(true)) recordException(ep);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif
// AQ_SIGNAL_SAFE_END

} // namespace detail

/**
 * A kezelők telepítése; a jel a crashFile-ba kerül (a fájl most nyílik meg, üresen). Folyamatonként egyszer
 * értelmes (a motor indításakor); a tesztek gyermekfolyamatban hívják.
 */
inline bool install(const std::filesystem::path& crashFile, aq::wd::Registry* reg = nullptr) {
    detail::registry().store(reg ? reg : &aq::wd::Registry::global());
#ifdef _WIN32
    const HANDLE h = CreateFileW(crashFile.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const HANDLE old = detail::fileHandle().exchange(h);
    if (old != INVALID_HANDLE_VALUE) CloseHandle(old);
    detail::g_exeBase.store(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    SetUnhandledExceptionFilter(&detail::onException);
    static void* const vectored = AddVectoredExceptionHandler(0, &detail::onVectored);   // egyszer, a sor végére
    (void)vectored;
    reserveHandlerStack();   // a hívó (a motorban a fő) szál
    std::signal(SIGABRT, [](int sig) { detail::onSignal(sig); });
#else
    const int fd = ::open(crashFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    const int old = detail::fileFd().exchange(fd);
    if (old >= 0) ::close(old);
    stack_t ss{};
    ss.ss_sp = detail::g_altStack;
    ss.ss_size = sizeof(detail::g_altStack);
    sigaltstack(&ss, nullptr);   // verem-túlcsordulás a fő szálon: a kezelő a saját vermén fut
    struct sigaction sa{};
    sa.sa_sigaction = [](int sig, siginfo_t* si, void*) {
        // Csak a rendszer által adott cím számít (SEGV_MAPERR / SEGV_ACCERR, BUS_*); SI_KERNEL-nél a cím nem ismert
        const bool known = si && (sig == SIGSEGV || sig == SIGBUS) && si->si_code > 0 && si->si_code < 0x80;
        detail::onSignal(sig, known ? si->si_addr : nullptr, known);
    };
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND | SA_ONSTACK | SA_SIGINFO;
    for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT }) sigaction(sig, &sa, nullptr);
#endif
    std::set_terminate(&detail::onTerminate);
    return true;
}

/** Rendes leálláskor: a jelfájl lezárása (egy későbbi jelzés már nem ír bele). */
inline void disarm() {
#ifdef _WIN32
    const HANDLE h = detail::fileHandle().exchange(INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
#else
    const int fd = detail::fileFd().exchange(-1);
    if (fd >= 0) ::close(fd);
#endif
}

} // namespace aq::crash
