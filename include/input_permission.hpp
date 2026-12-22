#pragma once
/**
 * @file input_permission.hpp
 * @brief Mikrofonengedély a hangeszköz megnyitása előtt (macOS): mikor kell kérni, és mi történik a válasz után.
 *
 * A macOS a bemenettel is rendelkező eszköz (pl. USB-headset) megnyitásakor akkor is a mikrofonengedélyt ellenőrzi, ha a
 * program csak a kimenetet használja. Amíg a felhasználó nem döntött, a megnyitó hívás nem tér vissza (mérve: macOS 15,
 * 2026-12-22; a motornál és a beépített lejátszónál is). Ezért előbb kérdezünk, és az eszközt csak a válasz után nyitjuk
 * meg. Kivétel, ha maga a forrás bemenet (BlackHole): elutasítva abból csak csend jönne, ezért nem nyitjuk meg.
 *
 * A motornak és a lejátszónak közös kapuja van, így egyszerre egy kérés fut. Platformfüggetlen és nem szálbiztos (macOS-en
 * a MicPermission zárja: macos/engine/tcc_access.hpp). Teszt: `test_watchdog` [16].
 */

namespace aq::inperm {

enum class Access {
    Granted,
    Denied,
    Undecided,     ///< a felhasználó még nem döntött
    Unavailable,   ///< nem kérdezhető le vagy nem kérhető: a megnyitás úgy megy, mint az ellenőrzés nélkül
};

enum class Step {
    Open,     ///< az eszköz megnyitható
    Ask,      ///< most kell elindítani a kérést; az eszköz zárva marad
    Wait,     ///< a kérés már fut; az eszköz zárva marad
    Refuse,   ///< a forrás elutasított bemenet: nem nyitjuk meg
};

enum class Client : unsigned { Engine = 1, Player = 2 };

class Gate {
public:
    /**
     * Megnyitás előtt. hasInputs: a megnyitandó eszközök valamelyikének bemenete is van; inputIsSource: a hang maga is
     * bemenetről jön (BlackHole); now: a rendszer szerinti állapot.
     */
    Step next(Client c, bool hasInputs, bool inputIsSource, Access now) {
        waiting_ &= ~bit(c);
        ready_ &= ~bit(c);
        if (!hasInputs && !inputIsSource) return Step::Open;
        // A megkapott válasz érvényes akkor is, ha a rendszer lekérdezése még a régi állapotot mutatja (nincs új kérdés)
        if (now == Access::Undecided && answered_) now = answer_;
        if (now == Access::Undecided) {
            waiting_ |= bit(c);
            if (asking_) return Step::Wait;
            asking_ = true;
            return Step::Ask;
        }
        return now == Access::Denied && inputIsSource ? Step::Refuse : Step::Open;
    }

    /** Válasz: a kérésé, vagy az állapot ismételt lekérdezéséé. Hamis, ha már nem fut kérés (a második válasz nem számít). */
    bool answered(Access a) {
        if (!asking_) return false;
        asking_ = false;
        answered_ = true;
        answer_ = a == Access::Undecided ? Access::Unavailable : a;
        ready_ |= waiting_;
        waiting_ = 0;
        return true;
    }

    bool asking() const { return asking_; }
    /** A válaszra vár-e a megnyitása. */
    bool waiting(Client c) const { return (waiting_ & bit(c)) != 0; }
    /** Megjött-e a válasz arra, amire várt (egyszer igaz). Ha közben bemenet nélküli eszközre váltott, hamis. */
    bool takeReady(Client c) {
        const bool r = (ready_ & bit(c)) != 0;
        ready_ &= ~bit(c);
        return r;
    }

    /** Már nem a válaszra vár (a kimenete közben bemenet nélküli eszköz lett). A futó kérés és a másik hívó marad. */
    void stopWaiting(Client c) { waiting_ &= ~bit(c); }

private:
    static unsigned bit(Client c) { return static_cast<unsigned>(c); }
    bool asking_ = false, answered_ = false;
    unsigned waiting_ = 0, ready_ = 0;
    Access answer_ = Access::Unavailable;
};

} // namespace aq::inperm
