#pragma once
/**
 * @file thread_cpu_clock.hpp
 * @brief Platformspecifikus, csak a hívó szál saját CPU-idejét olvasó óra (terv 2.4, J1).
 *
 * Linuxon és macOS-en a POSIX clock_gettime(CLOCK_THREAD_CPUTIME_ID) hívást használja közvetlenül
 * a mért szálon (kívülről, pthread_getcpuclockid-del soha nem mérünk).
 *
 * Windowson (1w lépés, csak x86_64): QueryThreadCycleTime(GetCurrentThread()), a ciklusszám nanoszekundumra
 * átszámítva. A szorzót a calibrateThreadCpuClock() méri EGYSZER, a motor (vagy a teszt) indulásakor, a fő szálon:
 * a TSC és a steady_clock (QueryPerformanceCounter) együttes léptét rövid alvások körül (pörgetés nincs). Feltevés:
 * a QueryThreadCycleTime a TSC ütemében számol (modern x64 Windowson így van); a test_rt_load_stats [8] ezt egy
 * pörgő és egy alvó szálon ellenőrzi.
 *   - Kalibráció előtt az óra 0-t ad, és active() hamis: a ThreadCpuMeter ilyenkor semmit nem könyvel (sem CPU-,
 *     sem hangidőt), így a hányad valid == false marad, hamis tartalék nem keletkezik.
 *   - Az Equalizer APO plugin (audiodg.exe) soha nem kalibrál: benne a mérés kikapcsolva marad.
 *   - Valós idejű szálról a calibrateThreadCpuClock() soha nem hívható (alszik).
 * Más Windows-architektúrán (ARM64, ARM64EC, 32 bit): NINCS MEGVALÓSÍTVA (kSupported = false).
 *
 * A windows.h szándékosan nincs behúzva (ez a fejléc a DSP-lánc fejlécein át sok helyre bekerül, a min / max / near
 * makrók ott ütköznének); a két szükséges Win32-függvény deklarációja a windows.h-ével azonos.
 */

#include <cstdint>

#if defined(_WIN32)
#if (defined(_M_X64) || defined(__x86_64__)) && !defined(_M_ARM64EC)
#define AQ_THREAD_CPU_CLOCK_WIN 1
#include <atomic>
#include <chrono>
#include <thread>
#include <utility>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
extern "C" {
__declspec(dllimport) void* __stdcall GetCurrentThread(void);
__declspec(dllimport) int __stdcall QueryThreadCycleTime(void* ThreadHandle, unsigned long long* CycleTime);
}
#endif
#else
#include <time.h>
#endif

#include "rt_load_stats.hpp"

namespace ee_analyzer::load {

#if defined(AQ_THREAD_CPU_CLOCK_WIN)
namespace detail {
/** Nanoszekundum / ciklus (0: még nincs kalibrálva). Írja: calibrateThreadCpuClock(); olvassa: a mért szálak. */
inline std::atomic<double> gThreadCycleNs{0.0};
// A valós idejű szál olvassa: zár nélkülinek kell lennie (x64-en az)
static_assert(std::atomic<double>::is_always_lock_free, "a szál-CPU-óra szorzója zár nélküli atomi kell legyen");
} // namespace detail
#endif

/**
 * A hívó szál saját CPU-ideje nanoszekundumban (valós idejű szálról is hívható: 0 foglalás, 0 zár).
 */
struct PlatformThreadCpuClock {
#if defined(AQ_THREAD_CPU_CLOCK_WIN)
    static constexpr bool kSupported = true;

    /** Mér-e most az óra (Windowson: megtörtént-e a kalibráció). Relaxed atomi olvasás. */
    static bool active() noexcept { return detail::gThreadCycleNs.load(std::memory_order_relaxed) > 0.0; }

    uint64_t operator()() const noexcept {
        const double k = detail::gThreadCycleNs.load(std::memory_order_relaxed);
        if (!(k > 0.0)) return 0u;
        unsigned long long cycles = 0;
        if (QueryThreadCycleTime(GetCurrentThread(), &cycles) == 0) return 0u;
        return static_cast<uint64_t>(static_cast<double>(cycles) * k);
    }
#elif defined(_WIN32)
    // NINCS MEGVALÓSÍTVA: szál-CPU-óra x86_64-en kívüli Windowson (ARM64, ARM64EC, 32 bit)
    static constexpr bool kSupported = false;
    static constexpr bool active() noexcept { return false; }

    uint64_t operator()() const noexcept { return 0u; }
#else
    static constexpr bool kSupported = true;
    static constexpr bool active() noexcept { return true; }

    uint64_t operator()() const noexcept {
        struct timespec ts{};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0u;
        if (ts.tv_sec < 0 || ts.tv_nsec < 0) return 0u;
        return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ULL +
               static_cast<uint64_t>(ts.tv_nsec);
    }
#endif
};

/**
 * A szál-CPU-óra kalibrálása (Windows x86_64; máshol nincs teendő, igazat ad). Egyszer, induláskor, a fő szálon,
 * mielőtt bármely mért szál (lejátszó, híd, hangkimenet, FIR / konvolver) elindulna; kb. 60 ms alvás, CPU-t nem visz.
 * Valós idejű szálról tilos hívni. Többször is hívható (a második hívás azonnal visszatér).
 * @return true, ha az óra mér (Windowson: a mért TSC-frekvencia 0,1–10 GHz között van).
 */
inline bool calibrateThreadCpuClock() noexcept {
#if defined(AQ_THREAD_CPU_CLOCK_WIN)
    if (PlatformThreadCpuClock::active()) return true;
    double hz[3] = { 0.0, 0.0, 0.0 };
    for (double& f : hz) {
        const auto t0 = std::chrono::steady_clock::now();
        const unsigned long long c0 = __rdtsc();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const unsigned long long c1 = __rdtsc();
        const auto t1 = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(t1 - t0).count();
        if (sec > 0.0 && c1 > c0) f = static_cast<double>(c1 - c0) / sec;
    }
    // A három mérés mediánja (egy félresikerült, pl. megszakított mérés nem számít)
    double lo = hz[0], mid = hz[1], hi = hz[2];
    if (lo > mid) std::swap(lo, mid);
    if (mid > hi) std::swap(mid, hi);
    if (lo > mid) std::swap(lo, mid);
    if (!(mid >= 1.0e8 && mid <= 1.0e10)) return false;
    detail::gThreadCycleNs.store(1.0e9 / mid, std::memory_order_relaxed);
    return true;
#else
    return PlatformThreadCpuClock::active();
#endif
}

/** Kényelmi típusnév a platformspecifikus szál-CPU-idő mérőhöz. */
using PlatformThreadCpuMeter = ThreadCpuMeter<PlatformThreadCpuClock>;

} // namespace ee_analyzer::load
