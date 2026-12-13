#pragma once
/**
 * @file thread_cpu_clock.hpp
 * @brief Platformspecifikus, csak a hívó szál saját CPU-idejét olvasó óra (terv 2.4, J1).
 *
 * Linuxon és macOS-en a POSIX clock_gettime(CLOCK_THREAD_CPUTIME_ID) hívást használja közvetlenül
 * a mért szálon (kívülről, pthread_getcpuclockid-del soha nem mérünk).
 * Windowson az 1. lépésben nem valósítjuk meg (kSupported = false), így a ThreadCpuMeter nem
 * könyvel hamis adatot, és a hányad garantáltan valid == false marad.
 */

#include <cstdint>

#if !defined(_WIN32)
#include <time.h>
#endif

#include "rt_load_stats.hpp"

namespace ee_analyzer::load {

/**
 * A hívó szál saját CPU-ideje nanoszekundumban (valós idejű szálról is hívható: 0 foglalás, 0 zár).
 */
struct PlatformThreadCpuClock {
#if defined(_WIN32)
    // NINCS MEGVALÓSÍTVA: Windows szál-CPU-óra (QueryThreadCycleTime), az 1w lépés
    static constexpr bool kSupported = false;

    uint64_t operator()() const noexcept { return 0u; }
#else
    static constexpr bool kSupported = true;

    uint64_t operator()() const noexcept {
        struct timespec ts{};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0u;
        if (ts.tv_sec < 0 || ts.tv_nsec < 0) return 0u;
        return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ULL +
               static_cast<uint64_t>(ts.tv_nsec);
    }
#endif
};

/** Kényelmi típusnév a platformspecifikus szál-CPU-idő mérőhöz. */
using PlatformThreadCpuMeter = ThreadCpuMeter<PlatformThreadCpuClock>;

} // namespace ee_analyzer::load
