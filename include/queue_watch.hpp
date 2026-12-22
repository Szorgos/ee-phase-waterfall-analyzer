#pragma once
/**
 * @file queue_watch.hpp
 * @brief Egy soros feladatsor (macOS: a hangmotor sora) beragadásának felismerése az őrszem (watchdog.hpp) számára.
 *
 * A sor feladata Task-kal jelzi, hogy dolgozik, és minden hosszabbra nyúlható rendszerhívás előtt step()-pel, hogy hol
 * tart. Beragadás az, ha EGY lépés tart túl sokáig: a sok rövid lépésből álló, lassú felépítés nem az, és a tétlen sor sem.
 * Az őrszem naplósora az utolsó lépés címkéjét mondja, vagyis azt a hívást, amelyik nem tért vissza.
 */
#include <atomic>
#include <cstdint>

#include "watchdog.hpp"

namespace aq::wd {

class QueueWatch {
public:
    /** Óra a stuck()-hoz. macOS-en olyan kell, amely alvás közben áll, különben az ébredés beragadásnak látszana. */
    using Clock = int64_t (*)();

    explicit QueueWatch(const char* name, Clock clock = [] { return nowNs(); }, Registry* reg = nullptr)
        : clock_(clock), heartbeat_(name, &busy_, reg) {}

    /** Egy feladat a sorban (RAII). A címkék szövegliterálok. */
    class Task {
    public:
        Task(QueueWatch& w, const char* label) : w_(w) {
            w_.step(label);
            w_.busy_.store(true, std::memory_order_release);
        }
        ~Task() {
            w_.heartbeat_.beat("a sor feladata befejeződött");   // lassú, de lefutott lépésnél: „ismét jelez”
            w_.busy_.store(false, std::memory_order_release);
        }
        Task(const Task&) = delete;
        Task& operator=(const Task&) = delete;

    private:
        QueueWatch& w_;
    };

    /** A feladat következő lépése. Foglalás- és zármentes. */
    void step(const char* label) noexcept {
        stepNs_.store(clock_(), std::memory_order_relaxed);
        heartbeat_.beat(label);
    }

    /** Igaz, ha a mostani lépés legalább ennyi ideje tart (bármely szálról). */
    bool stuck(double seconds) const {
        return busy_.load(std::memory_order_acquire) &&
               clock_() - stepNs_.load(std::memory_order_relaxed) >= static_cast<int64_t>(seconds * 1e9);
    }

private:
    Clock clock_;
    std::atomic<bool> busy_{ false };
    std::atomic<int64_t> stepNs_{ 0 };
    Heartbeat heartbeat_;
};

} // namespace aq::wd
