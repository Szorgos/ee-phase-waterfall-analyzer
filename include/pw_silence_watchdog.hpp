#pragma once
/**
 * @file pw_silence_watchdog.hpp
 * @brief Közvetlen módú „beragadt csend” őr az aqulify_sink -> aqulify_sink_output úton (Linux, PipeWire).
 *
 * Tünet (Brave, szünet -> folytatás, biztonsági háló): a böngésző portján van jel, a link aktív, a gráf fut, de
 * az aqulify_sink capture pufferei SPA_CHUNK_FLAG_EMPTY jelzővel pontosan nullák (vagy az onPlaybackProcess a
 * csend-ágban ragad: ráta-eltérés, hiányzó puffer, elmaradó trigger). Az aqulify_sink felfüggesztése (Suspend)
 * azonnal helyreállítja.
 *
 * PipeWire-független, determinisztikus szabályok (a fő hurok 250 ms-os időzítője hívja):
 *  - „Beragadt”: közvetlen módban a capture vagy a playback feldolgozás fut (van hívás), és az időablakban
 *    (a) egyetlen bemeneti puffert sem másoltunk át, vagy (b) egy futó (RUNNING) külső stream van az eszközre
 *    kötve, de minden átmásolt bemenet SPA_CHUNK_FLAG_EMPTY + pontosan nulla.
 *  - Javítási kísérletek a beragadás kezdetétől: 1 s, 3 s, 7 s, 15 s, utána 15 s-onként.
 *  - Ha valódi (nem üres) bemenet jut át, egyszer jelzi a helyreállást; ha a forrás leáll, csendben nulláz.
 *    Álló gráf (nincs hívás) nem nulláz: a saját Suspend után sem indul elölről a kísérletek ütemezése.
 */
#include <cstdint>

namespace ee_analyzer::pw_silence_watchdog {

inline constexpr int64_t kFirstAttemptMs = 1000;
inline constexpr int64_t kRepeatAttemptMs = 15000;

/** Egy időzítő-ütem bemenete: a valós idejű számlálók növekménye az előző ütem óta. */
struct Inputs {
    int64_t nowMs = 0;
    bool directMode = false;      // nem szétválasztott (liveUps nélküli) közvetlen út
    uint32_t captureCalls = 0;    // onCaptureProcess hívások (közvetlen mód)
    uint32_t playbackCalls = 0;   // onPlaybackProcess hívások (közvetlen mód)
    uint32_t copied = 0;          // átmásolt bemeneti pufferek (a csend-ágon kívül)
    uint32_t zeroInput = 0;       // ebből pontosan nulla bemenet
    bool feederRunning = false;   // RUNNING állapotú külső stream van az aqulify_sink-re kötve
};

struct Decision {
    bool stuck = false;           // jelenleg beragadt csendben van
    bool attempt = false;         // most kell javítási kísérletet tenni
    bool recovered = false;       // most jutott át újra valódi jel egy korábbi beragadás után
    int attemptNo = 0;            // az aktuális (vagy utolsó) kísérlet sorszáma (1-től)
    int64_t stuckMs = 0;          // a beragadás óta eltelt idő
};

/** Az n. (1-től számolt) kísérlet ideje a beragadás kezdetétől: 1, 3, 7, 15, 30, 45, ... s. */
inline int64_t attemptDueMs(int n) {
    if (n <= 0) return 0;
    if (n <= 4) return kFirstAttemptMs * ((int64_t{1} << n) - 1);
    return kRepeatAttemptMs * (n - 3);
}

class SilenceWatchdog {
public:
    Decision update(const Inputs& in) {
        Decision d;
        d.attemptNo = attempts_;
        if (!in.directMode) {
            reset();
            return d;
        }
        const bool zeroFed = in.copied > 0 && in.feederRunning && in.zeroInput >= in.copied;
        if (in.copied > 0 && !zeroFed) {
            d.recovered = stuckSinceMs_ != 0 && attempts_ > 0 && in.zeroInput < in.copied;
            if (stuckSinceMs_ != 0) d.stuckMs = in.nowMs - stuckSinceMs_;
            reset();
            return d;
        }
        // Álló gráf (szünet, vagy épp a saját Suspend-ünk): nincs döntés, de az állapot megmarad, hogy a
        // kísérletek ütemezése ne induljon újra minden felfüggesztés után
        if (in.captureCalls == 0 && in.playbackCalls == 0) return d;
        if (stuckSinceMs_ == 0) stuckSinceMs_ = in.nowMs;
        d.stuck = true;
        d.stuckMs = in.nowMs - stuckSinceMs_;
        if (d.stuckMs >= attemptDueMs(attempts_ + 1)) {
            ++attempts_;
            d.attempt = true;
        }
        d.attemptNo = attempts_;
        return d;
    }

    void reset() { stuckSinceMs_ = 0; attempts_ = 0; }

private:
    int64_t stuckSinceMs_ = 0;
    int attempts_ = 0;
};

/**
 * Közvetlen módú ütemhibák (diagnosztika). A valós idejű szál csak számol; a fő hurok ütemenként a növekményt adja
 * át, és ez az osztály dönti el, mikor kerüljön egy összegző sor a naplóba.
 *  - noInput:   a playback ütemben nem volt bemeneti puffer, csend ment ki
 *  - emptyIn:   volt bemeneti puffer, de üres (0 hosszú) volt, csend ment ki
 *  - dropped:   egy ütemben több bemeneti puffer gyűlt össze, a régebbi(ek) tartalma elveszett
 *  - noOutput:  nem volt szabad kimeneti puffer, a bemenet tartalma elveszett
 *  - mismatch:  a capture és a playback rátája eltért, csend ment ki
 * Az első esemény azonnal naplózható, utána legfeljebb kMinLogIntervalMs-onként egy összegzés (a köztes események
 * összeadódnak, nem vesznek el).
 */
struct GapCounts {
    uint32_t noInput = 0, emptyIn = 0, dropped = 0, noOutput = 0, mismatch = 0;
    bool any() const { return (noInput | emptyIn | dropped | noOutput | mismatch) != 0; }
    void add(const GapCounts& o) {
        noInput += o.noInput; emptyIn += o.emptyIn; dropped += o.dropped; noOutput += o.noOutput; mismatch += o.mismatch;
    }
};

inline constexpr int64_t kMinLogIntervalMs = 10000;

class GapLog {
public:
    /** Egy fő hurok ütem. true: most kell naplózni; ekkor out a legutóbbi napló óta összegyűlt események összege,
     *  spanMs pedig az első ilyen esemény óta eltelt idő. */
    bool update(int64_t nowMs, const GapCounts& delta, GapCounts& out, int64_t& spanMs) {
        if (delta.any()) {
            if (!pending_.any()) firstMs_ = nowMs;
            pending_.add(delta);
            total_.add(delta);
        }
        if (!pending_.any()) return false;
        if (logged_ && nowMs - lastLogMs_ < kMinLogIntervalMs) return false;
        out = pending_;
        spanMs = nowMs - firstMs_;
        pending_ = GapCounts{};
        lastLogMs_ = nowMs;
        logged_ = true;
        return true;
    }
    /** Az indulás óta összesen (a naplósorhoz). */
    const GapCounts& total() const { return total_; }

private:
    GapCounts pending_{}, total_{};
    int64_t firstMs_ = 0, lastLogMs_ = 0;
    bool logged_ = false;
};

} // namespace ee_analyzer::pw_silence_watchdog
