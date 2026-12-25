/**
 * @file aq_window_fullscreen.hpp
 * @brief A natív ablakok teljes képernyőjének közös állapotkezelője (Linux, Windows, macOS): tiszta logika, ablak nélkül.
 *
 * A felület kérése: `window.aetherWindowFullscreen(on)`. Ha nem a felület lép ki (F11, ablakkezelő, macOS zöld gomb),
 * a lap a kExitEventJs eseményt kapja. A lejátszás alatti kijelző-ébrentartást a felület az
 * `window.aetherKeepDisplayAwake(on)` hívással kéri; csak teljes képernyőn érvényes, és a kilépés magától visszavonja.
 *
 * A teljes képernyőt más is bekapcsolhatja (Linux: Pi-nézet, --fullscreen, F11; macOS: zöld gomb). Ilyenkor a
 * felület kilépése nem veszi el: az ablak abba az állapotba tér vissza, amelyben a kérés előtt volt.
 *
 * Az ablakkezelő aszinkron, ezért egyszerre egy váltás van úton: a közben érkező kérés csak a célt írja át, és a
 * visszajelzés után megy ki a következő parancs. Elmaradt visszajelzésre legfeljebb kTransitionTimeoutMs-ig vár.
 * Minden hívás a felület (fő) szálán történik; nincs benne zár.
 */
#pragma once

#include <cstdint>
#include <string>

namespace aq_window_fullscreen {

inline constexpr int64_t kTransitionTimeoutMs = 2000;

/** A lapon futtatandó kód, ha a teljes képernyőből nem a felület kérésére léptünk ki. */
inline constexpr const char* kExitEventJs = "window.dispatchEvent(new Event(\"aether-fullscreen-exit\"))";

/**
 * Minden lapbetöltés elején fut (csak a főkeretben): újratöltés vagy a lap összeomlása után a felület már nem tud a
 * teljes képernyőjéről, ezért az ablak se maradjon benne. Ha nem a felület kérte, a hívás nem csinál semmit.
 */
inline constexpr const char* kPageStartJs =
    "if (window === window.top && window.aetherWindowFullscreen) window.aetherWindowFullscreen(false);";

/** Az ablak saját billentyűje (Linux: F11) teljes képernyőre váltott: az Analóg nézet erre megnyitja a saját rétegét. */
inline constexpr const char* kEnterEventJs = "window.dispatchEvent(new Event('aether-fullscreen-enter'));";

/** A híd kérése (JSON tömb, pl. `[true]`): 1 = be, 0 = ki, -1 = nem értelmezhető. */
inline int parseRequest(const std::string& req) {
    if (req.find("true") != std::string::npos) return 1;
    if (req.find("false") != std::string::npos) return 0;
    return -1;
}

/** Teendő egy esemény után. */
struct Step {
    int command = -1;          ///< -1 = nincs, 0 = kilépés a teljes képernyőből, 1 = belépés
    bool notifyExit = false;   ///< a lapon le kell futtatni a kExitEventJs-t
};

class Controller {
public:
    /** A felület kérése. Ugyanazzal az értékkel ismételve nem csinál semmit. */
    Step pageRequest(bool on, int64_t nowMs) {
        if (on == page_) return {};
        page_ = on;
        if (on) {
            owned_ = !wanted_;
            return owned_ ? go(true, nowMs) : Step{};
        }
        displayWanted_ = false;
        const bool leave = owned_;
        owned_ = false;
        return leave ? go(false, nowMs) : Step{};
    }

    /** Más natív kérés (Linux: Pi-nézet, indítási kapcsoló). A kikapcsolás a felület teljes képernyőjét is zárja. */
    Step nativeRequest(bool on, int64_t nowMs) {
        const bool notify = !on && page_;
        owned_ = false;   // innentől nem a felületé: a kilépése nem veszi el
        if (!on) dropPage();
        Step s = go(on, nowMs);
        s.notifyExit = notify;
        return s;
    }

    /** F11: a mostani állapot ellentettje. */
    Step toggle(int64_t nowMs) { return nativeRequest(!(busy(nowMs) ? wanted_ : actual_), nowMs); }

    /** Az ablak tényleges állapota megváltozott (a saját parancsunkra vagy a rendszertől). */
    Step windowChanged(bool fullscreen, int64_t nowMs) {
        actual_ = fullscreen;
        if (inFlight_) {
            if (fullscreen != sent_) return {};   // még a korábbi állapot jelzése
            inFlight_ = false;
            return wanted_ != fullscreen ? go(wanted_, nowMs) : Step{};
        }
        if (fullscreen == wanted_) return {};
        wanted_ = fullscreen;   // a rendszer (ablakkezelő, zöld gomb) váltott
        Step s;
        if (!fullscreen) {
            s.notifyExit = page_;
            dropPage();
        }
        return s;
    }

    /** A belépés nem sikerült: a felület rétege se higgye, hogy teljes képernyőn van. */
    Step enterFailed() {
        inFlight_ = false;
        actual_ = wanted_ = false;
        Step s;
        s.notifyExit = page_;
        dropPage();
        return s;
    }

    /** A felület kérése: lejátszás közben ne sötétüljön el a kijelző. */
    void requestDisplayAwake(bool on) { displayWanted_ = on; }

    /** Most ébren kell-e tartani a kijelzőt: csak a felület teljes képernyőjén, tényleges teljes képernyőn. */
    bool displayAwake() const { return displayWanted_ && page_ && actual_; }

    bool fullscreen() const { return actual_; }
    bool pageActive() const { return page_; }

private:
    bool busy(int64_t nowMs) const { return inFlight_ && nowMs - sentAt_ < kTransitionTimeoutMs; }

    void dropPage() { page_ = owned_ = displayWanted_ = false; }

    Step go(bool on, int64_t nowMs) {
        wanted_ = on;
        if (busy(nowMs) || actual_ == on) return {};
        inFlight_ = true;
        sent_ = on;
        sentAt_ = nowMs;
        Step s;
        s.command = on ? 1 : 0;
        return s;
    }

    bool actual_ = false;          ///< az ablak jelzett állapota
    bool wanted_ = false;          ///< a legutóbb kért állapot
    bool inFlight_ = false;        ///< parancs kiadva, a visszajelzés még nem jött meg
    bool sent_ = false;            ///< az úton lévő parancs célja
    int64_t sentAt_ = 0;
    bool page_ = false;            ///< a felület teljes képernyős rétege nyitva
    bool owned_ = false;           ///< a teljes képernyőt a felület kapcsolta be (a kilépése ki is kapcsolja)
    bool displayWanted_ = false;   ///< a felület kérte a kijelző ébren tartását
};

} // namespace aq_window_fullscreen
