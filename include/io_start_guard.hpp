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
 *
 * Rendszerhang-tapnél a hívás elmaradása önmagában nem hiba: a tapes aggregált eszköz (TapAutoStart) addig nem hívja a
 * visszahívást, amíg más program meg nem szólal. Ott arm(…, tap = true), és a check() megkapja, hogy most van-e csend
 * (silenceIsNormal). Csendben a felügyelet hiba nélkül vár (Silent); a türelmi idő akkor indul, amikor már szól valami.
 * Tapnél a felügyelet az indulás után is folytatódik, így egy hosszú csend vagy alvás utáni leállás is kiderül.
 */
#include <cstdint>
#include <string>

namespace aq::iostart {

enum class Verdict {
    Idle,      ///< nincs felügyelt indítás
    Wait,      ///< még a türelmi időn belül vagyunk
    Running,   ///< a visszahívás fut
    Silent,    ///< nem fut, mert nincs mit elkapni: más program nem ad ki hangot (nem hiba)
    Retry,     ///< nem fut: egy újraépítés jöhet
    GiveUp,    ///< nem fut, és elfogyott az újrapróba
};

/** A felügyelet állapota szövegként (az állapotfájl „io_start” mezője). */
inline const char* stateName(Verdict v) {
    switch (v) {
    case Verdict::Idle: return "idle";
    case Verdict::Wait: return "waiting";
    case Verdict::Running: return "running";
    case Verdict::Silent: return "silent";
    case Verdict::Retry: return "retrying";
    case Verdict::GiveUp: return "failed";
    }
    return "idle";
}

/** Amit a csend megítéléséhez a rendszertől tudunk. */
struct SourceFacts {
    bool tap = false;             ///< a forrás rendszerhang-tap
    bool permissionOk = false;    ///< a rendszerhang-felvételi engedély megvan (vagy nem kérdezhető le)
    bool hoggedByOther = false;   ///< a kimenetet más folyamat kizárólagosan foglalja
    bool hoggedBySelf = false;    ///< a saját lejátszó foglalja (kizárólagos mód): a motor addig szándékosan áll
    int otherPlaying = -1;        ///< ad-e ki hangot más folyamat (1 / 0, -1: nem kérdezhető le)
    bool deviceGone = false;      ///< a kimeneti eszköz már nem él (kihúzták)
};

/** Rendben van-e, hogy a visszahívás most nem fut. Csak ha biztosan nincs mit elkapni; kétség esetén nem. */
constexpr bool silenceIsNormal(const SourceFacts& f) noexcept {
    return f.tap && f.permissionOk && !f.deviceGone && !f.hoggedByOther && (f.hoggedBySelf || f.otherPlaying == 0);
}

class Guard {
public:
    /** Ennél nagyobb szünet két ellenőrzés között: a gép aludt, a türelmi idő újraindul. */
    static constexpr int64_t kSuspendGapNs = 10'000'000'000LL;

    explicit Guard(int64_t graceNs = 3'000'000'000LL, int maxRetries = 1) : graceNs_(graceNs), maxRetries_(maxRetries) {}

    int64_t graceNs() const { return graceNs_; }
    int retries() const { return retries_; }
    /** A számláló viszonyítási értéke (a legutóbbi indításkor vagy Running-kor). */
    uint64_t calls() const { return baseCalls_; }
    bool armed() const { return armed_; }
    /** Az utolsó döntés (az állapotfájlhoz; a GiveUp a következő arm()-ig megmarad). */
    Verdict last() const { return last_; }

    /** Új (nem a felügyelet kérte) indítás előtt: az újrapróbák száma nullázódik. */
    void resetRetries() { retries_ = 0; }

    /**
     * Sikeres indítás után: a számláló mostani értéke és az időpont a viszonyítási alap. tap: a türelmi idő csak az első
     * hangos ellenőrzéstől számít, és a felügyelet az indulás után is folytatódik.
     */
    void arm(uint64_t callsNow, int64_t nowNs, bool tap = false) {
        armed_ = true;
        tap_ = tap;
        baseCalls_ = callsNow;
        startNs_ = tap ? kNotYet : nowNs;
        lastCheckNs_ = nowNs;
        last_ = Verdict::Wait;
    }

    /** A felügyelet vége a döntés nélkül (pl. leállítás vagy sikertelen felépítés). */
    void disarm() {
        armed_ = false;
        if (last_ == Verdict::Wait || last_ == Verdict::Silent) last_ = Verdict::Idle;
    }

    /**
     * Egy ellenőrzés. silence: a hívás elmaradása most rendben van (silenceIsNormal). A Retry és a GiveUp a felügyeletet
     * lezárja (Retry után a hívó újraépít és újra arm()-ol).
     */
    Verdict check(uint64_t callsNow, int64_t nowNs, bool silence = false) {
        if (!armed_) return Verdict::Idle;
        const bool suspended = tap_ && nowNs - lastCheckNs_ > kSuspendGapNs;
        lastCheckNs_ = nowNs;
        if (callsNow != baseCalls_) {
            armed_ = tap_;
            baseCalls_ = callsNow;
            startNs_ = kNotYet;
            retries_ = 0;
            return last_ = Verdict::Running;
        }
        if (tap_ && silence) {
            startNs_ = kNotYet;
            return last_ = Verdict::Silent;
        }
        if (suspended || startNs_ == kNotYet) startNs_ = nowNs;   // most szólalt meg valami (vagy a gép most ébredt)
        if (nowNs - startNs_ < graceNs_) return last_ = Verdict::Wait;
        armed_ = false;
        if (retries_ < maxRetries_) {
            ++retries_;
            return last_ = Verdict::Retry;
        }
        return last_ = Verdict::GiveUp;
    }

private:
    static constexpr int64_t kNotYet = INT64_MIN;
    int64_t graceNs_;
    int maxRetries_;
    int retries_ = 0;
    bool armed_ = false;
    bool tap_ = false;
    uint64_t baseCalls_ = 0;
    int64_t startNs_ = 0;       // a türelmi idő kezdete (kNotYet: még nem szólt semmi)
    int64_t lastCheckNs_ = 0;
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
    int otherPlaying = -1;          ///< ad-e ki hangot más folyamat (csak tapnél lekérdezve)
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
    s += ",\"other_playing\":" + std::to_string(d.otherPlaying);
    s += ",\"os\":\"" + jsonEsc(d.osVersion) + "\"";
    s += ",\"default_output\":\"" + jsonEsc(d.defaultOutput) + "\"";
    s += ",\"engine_output\":\"" + jsonEsc(d.engineOutput) + "\"";
    s += ",\"player_output\":\"" + jsonEsc(d.playerOutput) + "\"";
    return s;
}

} // namespace aq::iostart
