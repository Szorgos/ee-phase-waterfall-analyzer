#pragma once
/**
 * @file work_signal.hpp
 * @brief Ébresztés egy háttérszálnak, a valós idejű szálból is: a szál nem jár körbe, hanem a jelzésig alszik.
 *
 * post(): bármely szálról. Nem vár, nem zárol, nem foglal: egy atomi csere, és ha a háttérszál a legutóbbi jelzést már átvette, a
 * rendszer nem blokkoló jelzése (Linux: sem_post, Windows: SetEvent, macOS: semaphore_signal). A háttérszál következő köréig érkező
 * további jelzések összevonódnak, rendszerhívás nélkül.
 *
 * A háttérszál köre: wait(), begin(), és csak utána olvassa, mi a teendő. Így jelzés nem veszhet el: ha a post() még a begin() előtt
 * jött, a kör már látja a munkát (a cserék sorrendje miatt), ha utána, a következő wait() azonnal visszatér.
 */
#include <atomic>

namespace ee_analyzer {

class WorkSignal {
public:
    WorkSignal();
    ~WorkSignal();
    WorkSignal(const WorkSignal&) = delete;
    WorkSignal& operator=(const WorkSignal&) = delete;

    void post() noexcept {
        if (!pending_.exchange(true, std::memory_order_acq_rel)) wake();
    }
    /** Csak a háttérszál, a munka megnézése előtt: az eddigi jelzések átvéve. */
    void begin() noexcept { pending_.exchange(false, std::memory_order_acq_rel); }
    /** Csak a háttérszál: legfeljebb ms ideig alszik. false: letelt az idő. */
    bool wait(int ms) noexcept;
    /** Létrejött-e a rendszer jelzője; ha nem, a wait() csak alszik, ezért a hívó rövid időt adjon. */
    bool ok() const noexcept { return handle_ != nullptr; }

private:
    void wake() noexcept;
    std::atomic<bool> pending_{ false };
    void* handle_ = nullptr;
};

} // namespace ee_analyzer
