#pragma once
/**
 * @file mic_start_handshake.hpp
 * @brief Egy felvevőszál indulásának megvárása időkorláttal, és a beragadt szál elengedése.
 *
 * A felvevő (pl. WASAPI) a saját szálán nyitja meg az eszközt. Ha egy rendszerhívás (Activate, Initialize) nem tér
 * vissza, a hívó nem várhat rá végtelenül, és a szálat sem tudja megszakítani. Ezért:
 *  - a hívó legfeljebb a megadott ideig vár (`wait`); ha lejár, a kézfogást „lemondott”-ra állítja, és a szálat
 *    leválasztja (detach);
 *  - a szál minden lépés után megnézi (`abandoned`), hogy lemondtak-e róla; ha igen, takarít és kilép;
 *  - a sikeres indulást a szál a `markStarted`-dal jelzi. Ez ugyanazon zár alatt dönt, mint a hívó időtúllépése, így
 *    vagy a hívó látja az indulást, vagy a szál látja a lemondást – a kettő nem fordulhat elő egyszerre.
 *
 * Élettartam: a kézfogás (és minden, amit a leválasztott szál használ) egy `std::shared_ptr`-ben él, amelyet a szál is
 * tart. A leválasztott szál így soha nem nyúl felszabadított objektumhoz, akkor sem, ha a felvevő közben megszűnt.
 *
 * Platformfüggetlen; a `test_room` Linuxon ellenőrzi.
 */
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>

namespace aqulify::room {

class MicStartHandshake {
public:
    using Clock = std::chrono::steady_clock;
    enum class Outcome { Started, Failed, TimedOut };

    MicStartHandshake() : t0_(Clock::now()) {}

    /**
     * A felvevőszál: az eszköz elindult. false: a hívó közben lemondott róla (időtúllépés) – ilyenkor a szál ne
     * vegyen fel, hanem takarítson és lépjen ki.
     */
    bool markStarted() {
        std::lock_guard<std::mutex> lk(m_);
        if (abandoned_) return false;
        started_ = true;
        startMs_ = msSinceStartLocked();
        cv_.notify_all();
        return true;
    }

    /** A felvevőszál: az indulás nem sikerült (kód: mic_capture.hpp). Az első hibakód marad meg. */
    void markFailed(const std::string& code) {
        std::lock_guard<std::mutex> lk(m_);
        if (started_ || failed_) return;
        failed_ = true;
        error_ = code.empty() ? "backend" : code;
        startMs_ = msSinceStartLocked();
        cv_.notify_all();
    }

    /** A felvevőszál: lemondtak-e róla (időtúllépés után a hívó már nem vár rá). */
    bool abandoned() const {
        std::lock_guard<std::mutex> lk(m_);
        return abandoned_;
    }

    /** A felvevőszál a legvégén (a takarítás után): véget ért. */
    void markEnded() {
        std::lock_guard<std::mutex> lk(m_);
        ended_ = true;
        endMs_ = msSinceStartLocked();
    }

    /**
     * A hívó: legfeljebb `timeout`-ig vár. Started: elindult. Failed: `error` a szál hibakódja. TimedOut: `error` =
     * "timeout", és a kézfogás innentől „lemondott” (a hívónak a szálat le kell választania).
     */
    Outcome wait(std::chrono::milliseconds timeout, std::string& error) {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait_for(lk, timeout, [this] { return started_ || failed_; });
        if (started_) return Outcome::Started;
        if (failed_) {
            error = error_;
            return Outcome::Failed;
        }
        abandoned_ = true;
        error = "timeout";
        return Outcome::TimedOut;
    }

    /** Eltelt idő a kézfogás létrehozása óta (ms). */
    long long elapsedMs() const {
        std::lock_guard<std::mutex> lk(m_);
        return msSinceStartLocked();
    }
    /** Az indulás vagy a hiba ideje (ms), -1: még egyik sem. */
    long long startMs() const {
        std::lock_guard<std::mutex> lk(m_);
        return (started_ || failed_) ? startMs_ : -1;
    }
    bool ended() const {
        std::lock_guard<std::mutex> lk(m_);
        return ended_;
    }
    long long endMs() const {
        std::lock_guard<std::mutex> lk(m_);
        return ended_ ? endMs_ : -1;
    }
    bool started() const {
        std::lock_guard<std::mutex> lk(m_);
        return started_;
    }
    /** A szál hibakódja (üres, ha nem hibázott). Lemondott szálnál is kitöltődik, ha később hibával tért vissza. */
    std::string error() const {
        std::lock_guard<std::mutex> lk(m_);
        return error_;
    }

private:
    long long msSinceStartLocked() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0_).count();
    }

    mutable std::mutex m_;
    std::condition_variable cv_;
    const Clock::time_point t0_;
    bool started_ = false;
    bool failed_ = false;
    bool abandoned_ = false;
    bool ended_ = false;
    long long startMs_ = 0;
    long long endMs_ = 0;
    std::string error_;
};

} // namespace aqulify::room
