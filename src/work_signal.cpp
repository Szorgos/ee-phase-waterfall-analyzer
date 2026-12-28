/**
 * @file work_signal.cpp
 * @brief A WorkSignal rendszerfüggő része (a leírás: work_signal.hpp).
 */
#include "work_signal.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/semaphore.h>
#include <mach/task.h>
#include <cstdint>
#else
#include <cerrno>
#include <ctime>
#include <new>
#include <semaphore.h>
#endif

namespace ee_analyzer {

#if defined(_WIN32)

WorkSignal::WorkSignal() : handle_(::CreateEventW(nullptr, /*bManualReset=*/FALSE, /*bInitialState=*/FALSE, nullptr)) {}
WorkSignal::~WorkSignal() {
    if (handle_) ::CloseHandle(handle_);
}
void WorkSignal::wake() noexcept {
    if (handle_) ::SetEvent(handle_);
}
bool WorkSignal::wait(int ms) noexcept {
    if (handle_) return ::WaitForSingleObject(handle_, static_cast<DWORD>(std::max(0, ms))) == WAIT_OBJECT_0;
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return false;
}

#elif defined(__APPLE__)

namespace {
semaphore_t sem(void* h) { return static_cast<semaphore_t>(reinterpret_cast<uintptr_t>(h)); }
} // namespace

WorkSignal::WorkSignal() {
    semaphore_t s = SEMAPHORE_NULL;
    if (::semaphore_create(mach_task_self(), &s, SYNC_POLICY_FIFO, 0) == KERN_SUCCESS)
        handle_ = reinterpret_cast<void*>(static_cast<uintptr_t>(s));
}
WorkSignal::~WorkSignal() {
    if (handle_) ::semaphore_destroy(mach_task_self(), sem(handle_));
}
void WorkSignal::wake() noexcept {
    if (handle_) ::semaphore_signal(sem(handle_));
}
bool WorkSignal::wait(int ms) noexcept {
    if (handle_) {
        const mach_timespec_t t{ static_cast<unsigned int>(ms / 1000), static_cast<clock_res_t>((ms % 1000) * 1000000) };
        return ::semaphore_timedwait(sem(handle_), t) == KERN_SUCCESS;   // megszakításnál korábban tér vissza: a kör nem árt
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return false;
}

#else

WorkSignal::WorkSignal() {
    auto* s = new (std::nothrow) sem_t;
    if (s && ::sem_init(s, 0, 0) == 0) handle_ = s;
    else delete s;
}
WorkSignal::~WorkSignal() {
    if (!handle_) return;
    auto* s = static_cast<sem_t*>(handle_);
    ::sem_destroy(s);
    delete s;
}
void WorkSignal::wake() noexcept {
    if (handle_) ::sem_post(static_cast<sem_t*>(handle_));
}
bool WorkSignal::wait(int ms) noexcept {
    if (!handle_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        return false;
    }
    auto* s = static_cast<sem_t*>(handle_);
    // Ahol van, a monoton óra szerint: a gép órájának átállítása ne nyújtsa meg az alvást
#if defined(__GLIBC__) && __GLIBC_PREREQ(2, 30)
    constexpr clockid_t kClock = CLOCK_MONOTONIC;
    const auto waitUntil = [s](const timespec& t) { return ::sem_clockwait(s, kClock, &t); };
#else
    constexpr clockid_t kClock = CLOCK_REALTIME;
    const auto waitUntil = [s](const timespec& t) { return ::sem_timedwait(s, &t); };
#endif
    timespec t{};
    ::clock_gettime(kClock, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += static_cast<long>(ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) {
        ++t.tv_sec;
        t.tv_nsec -= 1000000000L;
    }
    while (waitUntil(t) != 0)
        if (errno != EINTR) return false;
    return true;
}

#endif

} // namespace ee_analyzer
