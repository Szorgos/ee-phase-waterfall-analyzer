#pragma once
/**
 * @file coreaudio_render_meter.hpp
 * @brief A lejátszó Core Audio render-visszahívásának terhelésmérője (túlterhelés-figyelő, 1m): elkésett periódusok
 *        (faliórával) és a hangszál CPU-ideje. Írja a render-visszahívás (csak óra és relaxed atomi művelet, foglalás és
 *        zár nélkül), olvassa a figyelő szál; a számlálók halmozottak, az olvasás nem nulláz.
 */
#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <ctime>

#include "rt_load_stats.hpp"
#include "thread_cpu_clock.hpp"

namespace ee_analyzer::player {

class RenderMeter {
public:
    using Start = struct timespec;
    static Start now() noexcept {
        Start t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return t;
    }

    void setRate(uint32_t sampleRate) noexcept { rate_.store(sampleRate, std::memory_order_relaxed); }

    /** A visszahívás végén: t0 a kezdete, frames a kiadott keretek. */
    void note(const Start& t0, uint32_t frames) noexcept {
        const uint32_t sr = rate_.load(std::memory_order_relaxed);
        if (frames == 0 || sr == 0) return;
        const Start t1 = now();
        const double dt = static_cast<double>(t1.tv_sec - t0.tv_sec) + 1e-9 * static_cast<double>(t1.tv_nsec - t0.tv_nsec);
        if (dt * static_cast<double>(sr) > static_cast<double>(frames)) late_.add(1);
        // Egyetlen szál-CPU-óra olvasás (J1); új render-szálnál (új megnyitás) új alap, a számlálók megmaradnak
        const pthread_t cur = pthread_self();
        if (!threadSet_ || !pthread_equal(cur, thread_)) {
            thread_ = cur;
            threadSet_ = true;
            cpu_.prime();
        } else {
            cpu_.markStepFrames(frames, sr);
        }
    }

    uint64_t latePeriods() const noexcept { return late_.load(); }
    load::ThreadCpuSnapshot cpu() const noexcept { return cpu_.snapshot(); }

private:
    std::atomic<uint32_t> rate_{0};
    load::AtomicCounter late_;
    load::PlatformThreadCpuMeter cpu_;
    pthread_t thread_{};       // csak a render-visszahívás
    bool threadSet_ = false;
};

} // namespace ee_analyzer::player
