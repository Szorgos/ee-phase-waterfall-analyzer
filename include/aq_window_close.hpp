/**
 * @file aq_window_close.hpp
 * @brief A natív ablakok bezárása: mikor kérdez a felület, és mikor zár az ablak (Windows, Linux, macOS közös része).
 *
 * A bezáró gombra a lap kérdez (tálcára / bezárás), és az ablak a válaszára zár. A lap jelzi (aetherCloseAck), ha a
 * kérdés látszik; ha kAnswerMs alatt nem jelez (nincs betöltve, lefagyott), az ablak magától zárul. Minden újabb bezárás
 * új kérdés, új határidővel: egy elveszett válasz vagy egy eltűnt kérdés nem teheti bezárhatatlanná az ablakot.
 * Szálat, órát, ablakot nem ismer; csak az ablak szála hívhatja.
 */
#pragma once

namespace aq_window_close {

/** Ennyi ideje van a lapnak jelezni, hogy a kérdés látszik (ms). */
constexpr int kAnswerMs = 1500;

enum class Engine {
    running,
    stopped,
    exiting   // a felhasználó a tálcán kilépett: a motor az ablak bezárása után áll le
};

/**
 * A kérdés a lapnak. Ha a motor nem fut vagy épp kilép, nincs miről dönteni: a lap elmenti a függő állításokat, és
 * kérdés nélkül zár. Az aqRequestClose nélküli (még töltődő) lap helyett az ablak zár.
 */
constexpr const char* askScript(Engine engine) {
    switch (engine) {
        case Engine::stopped: return "window.aqRequestClose ? window.aqRequestClose(false) : window.aetherCloseWindow('tray')";
        case Engine::exiting: return "window.aqRequestClose ? window.aqRequestClose('exiting') : window.aetherCloseWindow('tray')";
        default: return "window.aqRequestClose ? window.aqRequestClose(true) : window.aetherCloseWindow('tray')";
    }
}

class Controller {
public:
    enum class Action {
        close,   // az ablak bezárható
        ask,     // askScript a lapnak, és kAnswerMs múlva expired(ticket())
        wait     // a lap még nem jelzett, a határidő fut: a sietős kattintás nem tolja ki
    };

    /** A bezáró gomb, Alt+F4 stb. */
    Action request() {
        if (allowed_) return Action::close;
        if (waiting_) return Action::wait;
        waiting_ = true;
        ++ticket_;
        return Action::ask;
    }

    /** Kilépés a tálcáról: nincs kérdés, a határidő végén az ablak mindenképp zárul (a látszó kérdés sem tartja nyitva). */
    Action exit() {
        if (allowed_) return Action::close;
        if (exiting_) return Action::wait;
        exiting_ = waiting_ = true;
        ++ticket_;
        return Action::ask;
    }

    /** Az utolsó kérdés sorszáma: egy korábbi kérdés határideje nem zárhatja be az ablakot. */
    int ticket() const { return ticket_; }

    /** Lejárt a határidő. Igaz: a lap nem jelzett, az ablak bezárandó. */
    bool expired(int ticket) {
        if (!waiting_ || ticket != ticket_) return false;
        allowed_ = true;
        return true;
    }

    /** A lap jelzett (a kérdés látszik), vagy a felhasználó elvetette a kérdést: az ablak nyitva marad. */
    void answered() { waiting_ = exiting_; }

    /** A bezárás eldőlt: a következő kérés már zár. */
    void allow() { allowed_ = true; }

private:
    bool allowed_ = false;
    bool waiting_ = false;
    bool exiting_ = false;
    int ticket_ = 0;
};

} // namespace aq_window_close
