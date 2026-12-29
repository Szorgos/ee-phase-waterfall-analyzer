#pragma once
/**
 * @file quiet_mode.hpp
 * @brief Mi történjen a motorban, amíg a saját lejátszó egy számot szólaltat meg. Két része van; a hangmintákhoz egyik sem nyúl.
 *
 * 1. Mindig, beállítás nélkül: a zenetár magától induló bejárása és a frissítéskeresés vár (a kézi indítás nem). Ehhez nincs külön szál:
 *    a két háttérmunka a saját szálán, amikor esedékes, a backgroundWait()-ből tudja meg, mennyit várjon.
 * 2. Az „Audiofil úri huncutság” kapcsolóval (audio_opts.quietPlayback): a zene memóriája védett a lapozás ellen. Linuxon a motor saját
 *    szolgáltatásának lapozástiltásával; ha az nem megy (és más rendszeren), a hangpuffer és a betöltött számok rögzítésével. A szám a
 *    memóriába töltődik (ezt a motor a setPreload-dal kéri), a grafikonokat pedig a felület szünetelteti a status.quiet.active szerint.
 *    Saját szál, amely csak bekapcsolva él; másodpercenként néz körül. A status.quiet a tényleges, visszaolvasott állapotot adja.
 *
 * Szünet vagy megállás után 30 s-mal, élő adásnál, szobamérésnél és (a 2. résznél) kikapcsoláskor azonnal minden visszaáll. Más
 * programhoz és a rendszer tartós beállításaihoz nem nyúl.
 */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include "page_lock.hpp"

namespace ee_analyzer::player {

class FilePlayer;

class QuietMode {
public:
    /** grace: ennyivel a szünet után áll vissza minden. */
    explicit QuietMode(FilePlayer& player, std::chrono::milliseconds grace = std::chrono::seconds(30),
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

    /**
     * Mennyit várjon egy magától induló háttérmunka, mielőtt újra megkérdezi (0: mehet). A kapcsolótól független. Bármely szálról, az
     * objektum élettartamán belül. Zene közben legfeljebb 10 s, a szünet után a türelmi idő maradéka.
     */
    std::chrono::milliseconds backgroundWait() const;

    /** A status.quiet mező. Bármely szálról. */
    std::string json() const;

private:
    void loop();
    void step();
    void leave();

    FilePlayer& player_;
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
