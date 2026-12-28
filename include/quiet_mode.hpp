#pragma once
/**
 * @file quiet_mode.hpp
 * @brief Az „Audiofil úri huncutság” (audio_opts.quietPlayback) motorrésze: amíg a saját lejátszó egy számot szólaltat meg, a hanghoz
 *        nem kellő háttérmunka szünetel, és a zene memóriája védett a lapozás ellen. A hangmintákhoz nem nyúl.
 *
 * Mi történik, amíg hat: a zenetár magától induló bejárása és a frissítéskeresés vár (a kézi indítás nem); a szám a memóriába töltődik
 * (ezt a motor a setPreload-dal kéri); a memória: Linuxon a motor saját szolgáltatásának lapozástiltása, ha az nem megy (és más
 * rendszeren), a hangpuffer és a betöltött számok rögzítése. Szünet vagy megállás után 30 s-mal, élő adásnál, szobamérésnél és
 * kikapcsoláskor azonnal minden visszaáll. Más programhoz és a rendszer tartós beállításaihoz nem nyúl.
 *
 * Saját szál, amely csak bekapcsolva él; másodpercenként néz körül. A status.quiet a tényleges, visszaolvasott állapotot adja.
 */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "page_lock.hpp"

namespace ee_analyzer::player {

class FilePlayer;

class QuietMode {
public:
    /** hold(true): a háttérmunkák szüneteltetése, hold(false): folytatásuk. A mód szála hívja. grace: ennyivel a szünet után áll vissza. */
    QuietMode(FilePlayer& player, std::function<void(bool)> hold, std::chrono::milliseconds grace = std::chrono::seconds(30),
              std::string cgroupFile = "/proc/self/cgroup", std::string cgroupRoot = "/sys/fs/cgroup");
    ~QuietMode() { stop(); }
    QuietMode(const QuietMode&) = delete;
    QuietMode& operator=(const QuietMode&) = delete;

    void setEnabled(bool on);
    /** Fut-e szobamérés (a mérés a megszokott motorral menjen). */
    void setMeasuring(bool on);
    /** Más program szól-e a saját lejátszó helyett (csak az ok kiírásához). */
    void setOtherPlaying(bool on) { other_ = on; }
    /** Minden visszaállítása és a szál leállítása (a lejátszó megszűnése előtt). */
    void stop();

    /** A status.quiet mező. Bármely szálról. */
    std::string json() const;

private:
    void loop();
    void step();
    void leave();

    FilePlayer& player_;
    const std::function<void(bool)> hold_;
    const std::chrono::milliseconds grace_;
    std::mutex m_;
    std::condition_variable cv_;
    std::thread thread_;
    bool quit_ = false, dirty_ = false;   // m_ alatt
    std::atomic<bool> enabled_{false}, measuring_{false}, other_{false};
    std::atomic<bool> active_{false}, noSwap_{false};
    std::atomic<const char*> reason_{"off"};
    // csak a mód szála:
    pagelock::SwapGuard swap_;
    std::chrono::steady_clock::time_point lastPlay_{};
};

} // namespace ee_analyzer::player
