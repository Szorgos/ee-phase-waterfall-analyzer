#pragma once
/**
 * @file io_start_guard.hpp
 * @brief Az elindított hangkimenet felügyelete: hívja-e egyáltalán a rendszer a kimeneti visszahívást (IOProc).
 *
 * Háttér (hibajelentés #116, macOS 5.1.2): az `AudioDeviceStart` hiba nélkül visszatért, a motor „feldolgozás
 * aktív”-at jelzett, de a Core Audio az IOProc-ot egyszer sem hívta. A felület így hamisan „aktív”-at mutatott, a
 * rendszerhang pedig néma volt (a tap az eredetit némítja).
 *
 * A döntési logika platformfüggetlen és órafüggetlen (az idő paraméter), így macOS nélkül is tesztelhető
 * (`test_watchdog` [13]). A valós idejű szál ebből semmit nem hív: csak egy atomikus számlálót növel, amit a
 * vezérlő szál ad át ide.
 *
 * Menet: minden sikeres indítás után arm(). A türelmi idő letelte után check():
 *  - a számláló nőtt              → Running (a felügyelet véget ér, az újrapróbák száma nullázódik);
 *  - nem nőtt, van még újrapróba  → Retry (a hívó újraépít, majd újra arm());
 *  - nem nőtt, nincs több próba   → GiveUp (a hívó leállítja a feldolgozást, és őszinte hibakódot ad).
 * A felhasználó vagy a rendszer által kért újraépítés előtt resetRetries(): az ilyen indítás újra kap próbát.
 */
#include <cstdint>
#include <string>

namespace aq::iostart {

enum class Verdict {
    Idle,      ///< nincs felügyelt indítás
    Wait,      ///< még a türelmi időn belül vagyunk
    Running,   ///< a visszahívás fut
    Retry,     ///< nem fut: egy újraépítés jöhet
    GiveUp,    ///< nem fut, és elfogyott az újrapróba
};

/** A felügyelet állapota szövegként (az állapotfájl „io_start” mezője). */
inline const char* stateName(Verdict v) {
    switch (v) {
    case Verdict::Idle: return "idle";
    case Verdict::Wait: return "waiting";
    case Verdict::Running: return "running";
    case Verdict::Retry: return "retrying";
    case Verdict::GiveUp: return "failed";
    }
    return "idle";
}

class Guard {
public:
    explicit Guard(int64_t graceNs = 3'000'000'000LL, int maxRetries = 1) : graceNs_(graceNs), maxRetries_(maxRetries) {}

    int64_t graceNs() const { return graceNs_; }
    int retries() const { return retries_; }
    bool armed() const { return armed_; }
    /** Az utolsó döntés (az állapotfájlhoz; a GiveUp a következő arm()-ig megmarad). */
    Verdict last() const { return last_; }

    /** Új (nem a felügyelet kérte) indítás előtt: az újrapróbák száma nullázódik. */
    void resetRetries() { retries_ = 0; }

    /** Sikeres indítás után: a számláló mostani értéke és az időpont a viszonyítási alap. */
    void arm(uint64_t callsNow, int64_t nowNs) {
        armed_ = true;
        baseCalls_ = callsNow;
        startNs_ = nowNs;
        last_ = Verdict::Wait;
    }

    /** A felügyelet vége a döntés nélkül (pl. leállítás vagy sikertelen felépítés). */
    void disarm() {
        armed_ = false;
        if (last_ == Verdict::Wait) last_ = Verdict::Idle;
    }

    /** Egy ellenőrzés. A Retry és a GiveUp a felügyeletet lezárja (Retry után a hívó újraépít és újra arm()-ol). */
    Verdict check(uint64_t callsNow, int64_t nowNs) {
        if (!armed_) return Verdict::Idle;
        if (callsNow != baseCalls_) {
            armed_ = false;
            retries_ = 0;
            return last_ = Verdict::Running;
        }
        if (nowNs - startNs_ < graceNs_) return last_ = Verdict::Wait;
        armed_ = false;
        if (retries_ < maxRetries_) {
            ++retries_;
            return last_ = Verdict::Retry;
        }
        return last_ = Verdict::GiveUp;
    }

private:
    int64_t graceNs_;
    int maxRetries_;
    int retries_ = 0;
    bool armed_ = false;
    uint64_t baseCalls_ = 0;
    int64_t startNs_ = 0;
    Verdict last_ = Verdict::Idle;
};

/**
 * A kimenet diagnosztikája a hibajelentés állapotfájljába (a `sections.engine` objektum végére fűzött mezők; a
 * hibajelentés helyi fájlja, nem a WebSocket-protokoll). Az egész értékeknél -1: ismeretlen / nem kérdezhető le.
 */
struct OutputDiag {
    uint64_t ioCalls = 0;           ///< a kimeneti visszahívás hívásszáma (összesen) a pillanatkép idején
    Verdict ioStart = Verdict::Idle;
    std::string tcc;                ///< "authorized" / "denied" / "unknown" / "" (nem értelmezett)
    int tapOwnExcluded = -1;        ///< 1: a saját folyamat ki van zárva a tapből; 0: nem sikerült kizárni
    int hogPid = -1;                ///< a kimenetet kizárólagosan foglaló folyamat (-1: senki / ismeretlen)
    int runningSomewhere = -1;      ///< a kimeneti eszköz fut-e valahol (bármely folyamatban)
    int aggRunning = -1;            ///< a saját aggregált eszköz IO-ja fut-e
    std::string osVersion;
    std::string defaultOutput;      ///< a rendszer alapértelmezett kimenete (név)
    std::string engineOutput;       ///< amire a motor szól (név)
    std::string playerOutput;       ///< hova szól a beépített lejátszó ("system_default" / "exclusive")
};

inline std::string jsonEsc(const std::string& in) {
    std::string o;
    o.reserve(in.size() + 2);
    for (char c : in) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (static_cast<unsigned char>(c) < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

/** A mezők JSON-töredékként, vezető vesszővel (",\"io_calls\":…"), egy meglévő objektum végére fűzéshez. */
inline std::string toJsonFields(const OutputDiag& d) {
    std::string s;
    s += ",\"io_calls\":" + std::to_string(d.ioCalls);
    s += ",\"io_start\":\"" + std::string(stateName(d.ioStart)) + "\"";
    s += ",\"tcc\":\"" + jsonEsc(d.tcc) + "\"";
    s += ",\"tap_own_excluded\":" + std::to_string(d.tapOwnExcluded);
    s += ",\"out_hog_pid\":" + std::to_string(d.hogPid);
    s += ",\"out_running_somewhere\":" + std::to_string(d.runningSomewhere);
    s += ",\"agg_running\":" + std::to_string(d.aggRunning);
    s += ",\"os\":\"" + jsonEsc(d.osVersion) + "\"";
    s += ",\"default_output\":\"" + jsonEsc(d.defaultOutput) + "\"";
    s += ",\"engine_output\":\"" + jsonEsc(d.engineOutput) + "\"";
    s += ",\"player_output\":\"" + jsonEsc(d.playerOutput) + "\"";
    return s;
}

} // namespace aq::iostart
