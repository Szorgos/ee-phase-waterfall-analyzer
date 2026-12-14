#pragma once
/**
 * @file load_watcher.hpp
 * @brief Valódi túlterhelés: a másodpercenkénti figyelő (3a-2 lépés). Összeköti a motor halmozott mérőszámait
 *        (rt_load_stats.hpp) a tiszta döntési logikával (overload_policy.hpp), és kiadja a `loadAdvisor` mezőit.
 *
 * Mit csinál:
 *   - Saját szálon (`aq-loadwatch`), másodpercenként egyszer meghívja a motortól kapott forrásolvasót, a nyers
 *     pillanatképekből a valódi buildOverloadTickInput()-tal bemenetet épít, lefuttatja az OverloadPolicy::tick()-et,
 *     és a kész eredményt rövid zár alatt közzéteszi.
 *   - A json() és a reportJson() CSAK OLVAS: a közzétett eredményt lemásolja, és a zár elengedése után formáz. Az
 *     állapot attól nem lép, hogy hány kliens és milyen sűrűn kéri (a régi load::Tracker a json() hívásából lépett).
 *
 * Három szabály, amit a figyelő ad hozzá (terv 2.3):
 *   1. Két forrás, a nagyobbik. A hangszál (`dsp`) és a segédszál (`helper`) hányadának két-két forrása van: a
 *      megosztott út (a PipeWire-csomópont lánca) és a lejátszó saját kimenete (kizárólagos mód). A kettő egyszerre is
 *      haladhat (kizárólagos lejátszó + rendszerhang), ezért külön pillanatképből külön hányad készül, és a NAGYOBBIK
 *      megy a döntéshez. Összeadni tilos: két 0,4-es szál nem egy 0,8-es szál.
 *   2. Simítás. A `helper` hányad az utolsó kHelperRatioWindowTicks ütem különbségéből számol (a zita nagy szintjei
 *      ritkán, lökésekben dolgoznak, az egy ütemes hányad ingadozna). Az a modul, amelyik az ablak idejének
 *      kHelperMinAudioShare részénél rövidebb hangot dolgozott fel, nem dönt (kevés mintából nagy, hamis hányad
 *      jönne ki). Beállás és ütemkihagyás után az ablak újraindul.
 *   3. Beállás. Ha a beállási kulcs (SettleKey) megváltozott, vagy a lejátszó Playing állapotba lépett, a következő
 *      másodpercek mérése nem számít (ExclusionFlags::settling): a kizárás minden olyan ütemre él, amelyik a változás
 *      észlelése utáni Tuning::settleSec másodpercbe (valós idő) belelóg. A híd előtöltése alatt is él, ha a hídba
 *      abban az ütemben érkezett bemenet; a forrásolvasó ezen felül is kérhet kizárást (TickContext).
 *
 * Parancsok (3b lépés): requestApply(), abortApply(), notifyUndo(), snoozeOrDismiss(), notifyLoadSettingsChanged().
 *   Az állapotgépet léptetik (rövid zár alatt), és a közzétett állapotot is azonnal igazítják. Az ütemben történt
 *   átmenetről (pl. sikertelen alkalmazás) az eseménykezelő értesíti a motort.
 *
 * Mit NEM csinál:
 *   - Nem ír a motor beállításaiba: az elfogadott lépést a motor írja be (load_advisor_actions.hpp), és ő nyitja
 *     újra a szóló számot. A figyelő csak az állapotgépet vezeti és visszaigazol.
 *   - Az `outputNotOurs` és a `bridgeSilentIdle` kizárást a forrásolvasó adja: Windowson a híd állapotából (1w),
 *     Linuxon és macOS-en (1m) nincs forrásuk, ott hamis marad.
 *   - NINCS MEGVALÓSÍTVA: macOS-en az alvás alatt álló óra kezelése (az 1m sem oldotta meg). Az ütem ideje Linuxon a
 *     CLOCK_BOOTTIME, Windowson a GetTickCount64; mindkettő alvás alatt is jár, így az ébredés ütemkihagyásnak látszik.
 *     macOS-en a std::chrono::steady_clock; hogy alvás alatt jár-e, Macen nincs ellenőrizve.
 *
 * Szálhasználat:
 *   - tickOnce(): egyetlen szál hívja (a saját figyelő szál, vagy szál nélkül a teszt). A forrásolvasó és az
 *     eseménykezelő is ezen fut; az eseménykezelő a figyelő zárjai nélkül.
 *   - json(), reportJson(), published(), ticks() és a parancsok: bármely szálról (a hangszálról nem).
 *   - start() / stop(): a motor fő szála. A stop() megvárja a futó ütem végét: a visszatérése után a forrásolvasó
 *     többé nem fut, a forrásai lebonthatók. Valós idejű (hang)szálról semmi nem hívható.
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <time.h>
#elif defined(_WIN32)
// A windows.h szándékosan nincs behúzva (a min / max / near makrók ütköznének, mint a thread_cpu_clock.hpp-ban); a
// deklarációk a windows.h-éval azonosak. A GetProcessAffinityMask DWORD_PTR paramétere csak 64 biten unsigned long long.
extern "C" {
__declspec(dllimport) unsigned long long __stdcall GetTickCount64(void);
#if defined(_WIN64)
__declspec(dllimport) void* __stdcall GetCurrentProcess(void);
__declspec(dllimport) int __stdcall GetProcessAffinityMask(void* hProcess, unsigned long long* lpProcessAffinityMask,
                                                            unsigned long long* lpSystemAffinityMask);
#endif
}
#endif

#include "load_meter.hpp"
#include "overload_policy.hpp"
#include "rt_load_stats.hpp"

namespace ee_analyzer::load::overload {

/** A `helper` hányad simító ablaka ütemben (terv 2.3 / 2.; az élő próba hangolja). */
inline constexpr size_t kHelperRatioWindowTicks = 3;

/** Egy segédszálas modul csak akkor dönt, ha az ablak idejének legalább ekkora részében dolgozott fel hangot. */
inline constexpr double kHelperMinAudioShare = 0.25;

/** A figyelő üteme (ms). */
inline constexpr uint64_t kWatchTickMs = 1000;

/** A `dsp` és a `helper` hányad forrásai: [0] a megosztott út (csomópont), [1] a lejátszó saját kimenete. */
inline constexpr size_t kChainSources = 2;

/**
 * Beállási kulcs (terv 2.3 / 3.): ha bármelyik eleme megváltozik az előző ütemhez képest, beállás indul.
 * Csak számok: eszköznév vagy útvonal nem kerül bele (a kimeneti eszköz a nevének hash-e).
 */
struct SettleKey {
    uint64_t playerEpoch = 0;   // a lejátszó beállási számlálója (indulás, számváltás, újranyitás, tekerés)
    uint32_t streamRate = 0;    // a lejátszó futó adatfolyamának mintavétele (Hz; 0: nincs)
    bool exclusive = false;     // a lejátszó kizárólagos kimeneten szól
    bool bridgeOn = false;      // a rendszerhang-híd fut
    uint32_t bridgeSrcRate = 0; // a híd forrásrátája (Hz)
    uint32_t bridgeDstRate = 0; // a híd célrátája (Hz)
    int bridgeEngine = 0;       // a híd motorja (0 libsoxr, 1 FFT64, 2 FFT-DD)
    uint32_t graphRate = 0;     // a gráf (a megosztott lánc) mintavétele (Hz)
    uint64_t outputDevice = 0;  // a kimeneti eszköz azonosítója (a név hash-e)
    uint64_t chainEpoch = 0;    // a hangzás-lánc segédszálas részének újraépítése (új IR, FIR-mód váltása)

    bool operator==(const SettleKey& o) const noexcept {
        return playerEpoch == o.playerEpoch && streamRate == o.streamRate && exclusive == o.exclusive &&
               bridgeOn == o.bridgeOn && bridgeSrcRate == o.bridgeSrcRate && bridgeDstRate == o.bridgeDstRate &&
               bridgeEngine == o.bridgeEngine && graphRate == o.graphRate && outputDevice == o.outputDevice &&
               chainEpoch == o.chainEpoch;
    }
    bool operator!=(const SettleKey& o) const noexcept { return !(*this == o); }
};

/** Egy ütem nyers adata a motorból. A forrásolvasó tölti ki, a figyelő szálán. A számlálók halmozottak. */
struct WatchSample {
    SymptomSnapshot symptoms;                                     // T1–T4, minden forrásból összeadva (eseményszám: itt az összeg a helyes)
    ThreadPairCpuSnapshot decoderCpu;                             // a lejátszó dekódoló szála + felmintavételező segédszála
    ThreadPairCpuSnapshot bridgeCpu;                              // a híd munkaszála + segédszála
    std::array<ThreadCpuSnapshot, kChainSources> dspCpu{};        // hangszál: [0] megosztott út, [1] a lejátszó kimenete
    std::array<HelperModulesCpuSnapshot, kChainSources> helperCpu{}; // FIR / konvolver segédszálak, forrásonként
    TickContext ctx;                                              // Playing, T4 reteszelés, a híd kimeneti rátája, kizárások
    bool bridgePrefilling = false;                                // a híd fut, de még előtölt (a kimenete csendet ad)
    Facts facts;                                                  // a motor futó tényei és a régi mezők beállításai
    SettleKey settleKey;                                          // beállási kulcs
};

/** A régi mezők azon része, amit a json() hívója a hívás pillanatában olvas ki (ahogy eddig is). */
struct LegacyLive {
    uint64_t underrunsTotal = 0; // `underruns`: a lejátszó összes hangkimaradása
    bool dspBypassed = false;    // `dspBypassed`
    int threadsInUse = 0;        // `threads`
    int coreApplied = -1;        // `coreApplied`
};

/** A közzétett eredmény: egy ütem kimenete (a json() és a hibajelentés ebből formáz; a tesztek is ezt olvassák). */
struct Published {
    uint64_t tick = 0;           // hányadik ütem eredménye (0: még nem volt ütem)
    double cpuPct = 0.0;         // a folyamat terhelése a gép teljes kapacitásához (%; csak tájékoztató)
    double sustainedSec = 0.0;   // mióta van a terhelés a küszöb fölött (s; csak tájékoztató)
    bool settling = false;       // az ütem beállás miatt nem számított
    Decision decision;           // a döntési logika eredménye
    LoadRatios ratios;           // az ütem hányadai (a dsp és a helper már a két forrásból kiválasztva)
    SymptomSnapshot symptoms;    // a halmozott tünetszámlálók (hibajelentés)
};

/** Két hányad közül a nagyobbik (ratioMax szerint); érvénytelen mellett a másik. Soha nem összeg. */
inline ThreadLoadRatio largerRatio(const ThreadLoadRatio& a, const ThreadLoadRatio& b) noexcept {
    if (!a.valid) return b;
    if (!b.valid) return a;
    return b.ratioMax > a.ratioMax ? b : a;
}

/**
 * Egy lánc segédszálainak hányada egy több ütemes ablakra (terv 2.3 / 2.), modulonkénti pillanatképekből.
 *
 * Ugyanaz, mint a computeCpuRatio(HelperModulesCpuSnapshot) (a döntés hányada a legjobban terhelt modulé, az összeg
 * csak diagnosztika), egy kiegészítéssel: az a modul, amelyik az ablak valós idejének minAudioShare részénél
 * rövidebb hangot dolgozott fel, kimarad. Ok: a hányad CPU-idő / hangidő; néhány tized másodperc hangból (modul
 * be- vagy kikapcsolása, áttűnés) a zita lökésszerű munkája miatt nagy és hamis érték jönne ki.
 */
inline ThreadLoadRatio helperWindowRatio(const HelperModulesCpuSnapshot& prev, const HelperModulesCpuSnapshot& curr,
                                         uint64_t windowMs, double minAudioShare = kHelperMinAudioShare) noexcept {
    ThreadLoadRatio r;
    const double minAudioNs = static_cast<double>(windowMs) * 1.0e6 * minAudioShare;
    for (size_t k = 0; k < kHelperModules; ++k) {
        const ThreadLoadRatio m = computeCpuRatio(prev.modules[k], curr.modules[k]);
        if (!m.valid || static_cast<double>(m.audioTimeNs) < minAudioNs) continue;
        if (!r.valid || m.ratioMax > r.ratioMax) {
            r.ratioMax = m.ratioMax;
            r.maxThreadCpuNs = m.maxThreadCpuNs;
        }
        r.valid = true;
        r.ratioSum += m.ratioSum;
        r.cpuTimeNs = (r.cpuTimeNs > UINT64_MAX - m.cpuTimeNs) ? UINT64_MAX : (r.cpuTimeNs + m.cpuTimeNs);
        r.audioTimeNs = std::max(r.audioTimeNs, m.audioTimeNs);
    }
    return r;
}

/**
 * A folyamat számára használható logikai magok száma. Linux: a hívó szál magkijelölése; Windows (64 bit): a folyamat
 * affinitásmaszkja (csak a saját processzorcsoportja, 64 magig); máshol az összes mag.
 */
inline unsigned usableCores() noexcept {
#if defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        const int n = CPU_COUNT(&set);
        if (n > 0) return static_cast<unsigned>(n);
    }
#elif defined(_WIN32) && defined(_WIN64)
    unsigned long long procMask = 0, sysMask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &procMask, &sysMask) != 0 && procMask != 0) {
        unsigned n = 0;
        for (unsigned long long m = procMask; m != 0; m &= m - 1) ++n;
        return n;
    }
#endif
    return logicalCores();
}

/**
 * A figyelő órája (ms, monoton). Linuxon CLOCK_BOOTTIME, Windowson GetTickCount64 (kb. 16 ms-os lépés, az 1 s-os
 * ütemhez elég): mindkettő alvás alatt is jár, így ébredés után a két ütem közti ugrás látszik (J3). Máshol (macOS)
 * a steady_clock.
 */
inline uint64_t watchClockMs() noexcept {
#if defined(__linux__)
    timespec ts{};
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) {
        return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1'000'000u;
    }
#elif defined(_WIN32)
    return static_cast<uint64_t>(GetTickCount64());
#endif
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

namespace detail {

/** printf-szerű hozzáfűzés std::string-hez, rögzített méretű puffer nélkül (a kimenet soha nem csonkul). */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
inline void appendf(std::string& out, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    const int n = std::vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        const size_t at = out.size();
        out.resize(at + static_cast<size_t>(n) + 1);
        std::vsnprintf(&out[at], static_cast<size_t>(n) + 1, fmt, ap2);
        out.resize(at + static_cast<size_t>(n));
    }
    va_end(ap2);
}

/** Egy lánc segédszál-pillanatképeinek csúszó ablaka (a legrégebbi elöl). */
struct HelperWindow {
    std::array<HelperModulesCpuSnapshot, kHelperRatioWindowTicks + 1> snaps{};
    std::array<uint64_t, kHelperRatioWindowTicks + 1> timeMs{};
    size_t count = 0;

    void clear() noexcept { count = 0; }

    void push(const HelperModulesCpuSnapshot& s, uint64_t nowMs) noexcept {
        if (count == snaps.size()) {
            for (size_t i = 1; i < count; ++i) {
                snaps[i - 1] = snaps[i];
                timeMs[i - 1] = timeMs[i];
            }
            --count;
        }
        snaps[count] = s;
        timeMs[count] = nowMs;
        ++count;
    }

    /** Az ablak hányada; egyetlen pillanatképből (újraindulás után) még nincs érték. */
    ThreadLoadRatio ratio() const noexcept {
        if (count < 2) return {};
        return helperWindowRatio(snaps[0], snaps[count - 1], counterDelta(timeMs[0], timeMs[count - 1]));
    }
};

} // namespace detail

/**
 * A túlterhelés-figyelő. Használat a motorban:
 *   Watcher w(forrásolvasó, küszöb);  …  w.start();  …  w.stop();   // a stop() a források lebontása ELŐTT
 */
class Watcher {
public:
    using Reader = std::function<WatchSample()>;
    /** A folyamat terhelésének mintavétele (%); a tesztek injektálják. Üresen a ProcessLoadMeter mér. */
    using CpuSampler = std::function<double()>;

    explicit Watcher(Reader reader, double thresholdPct = 30.0, const Tuning& tuning = Tuning{},
                     CpuSampler cpuSampler = nullptr)
        : policy_(tuning), reader_(std::move(reader)), cpuSampler_(std::move(cpuSampler)), thresholdPct_(thresholdPct) {}

    ~Watcher() { stop(); }

    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    /**
     * A figyelő szál ütemhossza (alap: kWatchTickMs). Csak a teszteknek: a szál élettartamát így faliórára várás
     * nélkül lehet ellenőrizni. A motor nem hívja; a start() előtt állítandó.
     */
    void setTickPeriodMs(uint64_t ms) noexcept { periodMs_ = ms > 0 ? ms : kWatchTickMs; }

    /** A figyelő szál indítása (ha már fut, nem csinál semmit). Az első ütem azonnal lefut. */
    void start() {
        if (thread_.joinable()) return;
        {
            std::lock_guard<std::mutex> lk(wakeMu_);
            quit_ = false;
        }
        thread_ = std::thread([this] { run(); });
    }

    /**
     * A figyelő szál leállítása: azonnal ébreszt, és megvárja a szál végét (a futó ütemet is). Visszatérése után a
     * forrásolvasó többé nem fut. Indítás nélkül és többször is hívható.
     */
    void stop() noexcept {
        {
            std::lock_guard<std::mutex> lk(wakeMu_);
            quit_ = true;
        }
        wakeCv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    bool running() const noexcept { return thread_.joinable(); }

    /**
     * Egy ütem. A figyelő szál hívja másodpercenként; a teszt közvetlenül, saját órával (nowMs: monoton, ms).
     * Egyszerre csak egy szálról hívható.
     */
    void tickOnce(uint64_t nowMs) {
        const WatchSample s = reader_ ? reader_() : WatchSample{};
        const double cpu = cpuSampler_ ? cpuSampler_() : meter_.sample();
        const Tuning& tun = policy_.tuning();

        RtLoadRawSnapshot cur;
        cur.timeMs = nowMs;
        cur.symptoms = s.symptoms;
        cur.decoderCpu = s.decoderCpu;
        cur.bridgeCpu = s.bridgeCpu;
        // A dspCpu és a helper mezők szándékosan üresek: a két-két forrásból lent, külön számolunk.

        const bool first = !primed_;
        if (first) {
            prevRaw_ = cur;
            prevDsp_ = s.dspCpu;
            prevKey_ = s.settleKey;
            prevPlaying_ = false;
            primed_ = true;
        }
        const uint64_t prevTickMs = prevRaw_.timeMs;
        const uint64_t dtMs = counterDelta(prevTickMs, nowMs);

        // 1. Beállás: a kulcs változása vagy a Playing állapotba lépés után settleSec valós másodpercig. A változás az
        //    előző ütem óta bármikor történhetett, ezért a kizárás minden olyan ütemre él, amelyik a határidő előtt
        //    KEZDŐDÖTT (így az észlelés utáni teljes settleSec másodperc kimarad).
        const bool keyChanged = first || s.settleKey != prevKey_ || (s.ctx.playerPlaying && !prevPlaying_);
        if (keyChanged) settleUntilMs_ = nowMs + static_cast<uint64_t>(tun.settleSec) * 1000u;
        // A híd előtöltése csak akkor kizárás, ha a hídba ebben az ütemben érkezett bemenet: a bemenet nélkül álló
        // (soha fel nem töltött) híd nem zárhatja ki a lejátszó másodperceit.
        const bool bridgeInput = counterDelta(prevRaw_.symptoms.inFrames, cur.symptoms.inFrames) > 0;
        const bool settling = prevTickMs < settleUntilMs_ || s.ctx.exclusions.settling ||
                              (s.bridgePrefilling && bridgeInput);

        // 2. A döntés bemenete a valódi összerakóval; a dsp és a helper hányad a két forrásból a nagyobbik.
        TickContext ctx = s.ctx;
        ctx.exclusions.settling = settling;
        OverloadTickInput in = buildOverloadTickInput(prevRaw_, cur, ctx);

        ThreadLoadRatio dsp;
        for (size_t i = 0; i < kChainSources; ++i) {
            dsp = largerRatio(dsp, computeCpuRatio(prevDsp_[i], s.dspCpu[i]));
        }
        in.ratios.dsp = dsp;

        // Beállás és ütemkihagyás után a simító ablak újraindul: csak a változás utáni mérés számít.
        const bool restartWindow = first || settling || in.exclusions.sleepOrTickGap;
        ThreadLoadRatio helper;
        for (size_t i = 0; i < kChainSources; ++i) {
            if (restartWindow) helperWin_[i].clear();
            helperWin_[i].push(s.helperCpu[i], nowMs);
            helper = largerRatio(helper, helperWin_[i].ratio());
        }
        in.ratios.helper = helper;

        // A folyamat CPU-százaléka: csak tájékoztató, a `warn` már nem függ tőle.
        if (cpu > thresholdPct_) sustainedSec_ += static_cast<double>(dtMs) / 1000.0;
        else sustainedSec_ = 0.0;

        // 3. Döntés és 4. közzététel. A kettő egy zár alatt (policyMu_ -> pubMu_), hogy egy közben érkező parancs
        //    (requestApply, notifyUndo …) közzétett állapotát ez az ütem ne írhassa felül egy régebbi eredménnyel.
        //    A figyelő a saját zárjai alatt nem hív ki a motorba: az eseménykezelő a zárak elengedése után fut.
        Published p;
        p.tick = ++tick_;
        p.cpuPct = cpu;
        p.sustainedSec = sustainedSec_;
        p.settling = settling;
        p.ratios = in.ratios;
        p.symptoms = s.symptoms;
        Option pendingOpt;
        {
            std::lock_guard<std::mutex> plk(policyMu_);
            p.decision = policy_.tick(in, s.facts);
            pendingOpt = policy_.pendingOption();
            std::lock_guard<std::mutex> lk(pubMu_);
            pub_ = p;
        }
        ticks_.store(p.tick, std::memory_order_release);

        prevRaw_ = cur;
        prevDsp_ = s.dspCpu;
        prevKey_ = s.settleKey;
        prevPlaying_ = s.ctx.playerPlaying;

        if (p.decision.event != Event::None && onEvent_) onEvent_(p.decision.event, pendingOpt);
    }

    // ---------------------------------------------------------------------------------------------
    // Parancsok (3b): bármely szálról hívhatók, kivéve a valós idejű hangszálat. Mindegyik rövid zár alatt lép az
    // állapotgépen, és a közzétett állapotot is azonnal igazítja (a következő json() már az új állapotot adja).
    // Az idő (nowMs) a figyelő órája: a motor watchClockMs()-t ad, a teszt a saját óráját.
    // ---------------------------------------------------------------------------------------------

    /**
     * Eseménykezelő: a tickOnce() hívja az ütem végén, a figyelő szálán, a figyelő zárjai NÉLKÜL, ha az ütemben
     * átmenet történt (Event). A második paraméter az alkalmazás alatt álló (vagy legutóbb alkalmazott) lépés. A
     * motor ebből írja vissza a pillanatképet sikertelen alkalmazásnál. A start() előtt állítandó.
     */
    using EventHandler = std::function<void(Event, const Option&)>;
    void setEventHandler(EventHandler h) { onEvent_ = std::move(h); }

    /**
     * A `load_advisor_apply` kérés elbírálása (OverloadPolicy::requestApply). Accepted esetén az `accepted` a
     * listáról elfogadott lépés (a `from`, a hatáscímkék és az érintett utak is kitöltve).
     */
    ApplyResult requestApply(StepId id, int64_t to, uint64_t nowMs, Option* accepted = nullptr) {
        std::lock_guard<std::mutex> plk(policyMu_);
        const ApplyResult r = policy_.requestApply(id, to, nowMs);
        if (r == ApplyResult::Accepted && accepted != nullptr) {
            if (id == StepId::Preload) {
                Option o;
                o.id = StepId::Preload;
                *accepted = o;
            } else {
                *accepted = policy_.pendingOption();
            }
        }
        republishLocked();
        return r;
    }

    /** Az alkalmazás határideje (ms, valós idő): eddig vár a figyelő a futó adatfolyam visszajelzésére. */
    uint64_t applyTimeoutMs() const noexcept { return policy_.tuning().applyTimeoutMs; }

    /** A motor nem tudta beírni az elfogadott lépést: az állapot visszaáll (a javaslat újra látszik). */
    void abortApply(uint64_t nowMs) {
        std::lock_guard<std::mutex> plk(policyMu_);
        policy_.abortApply(nowMs);
        republishLocked();
    }

    /** Visszavonás történt (`load_advisor_undo`): az állapot `snoozed`. */
    void notifyUndo(uint64_t nowMs) {
        std::lock_guard<std::mutex> plk(policyMu_);
        policy_.notifyUndo(nowMs);
        republishLocked();
    }

    /** `load_advisor_snooze`: `resolved` állapotban bezárás (-> `ok`), különben „Most nem”. Alkalmazás közben hamis. */
    bool snoozeOrDismiss(uint64_t nowMs) {
        std::lock_guard<std::mutex> plk(policyMu_);
        const bool ok = policy_.snoozeOrDismiss(nowMs);
        republishLocked();
        return ok;
    }

    /** Kívülről változott egy terhelést érintő beállítás (OverloadPolicy::notifyLoadSettingsChanged). */
    void notifyLoadSettingsChanged() {
        std::lock_guard<std::mutex> plk(policyMu_);
        policy_.notifyLoadSettingsChanged();
        republishLocked();
    }

    /**
     * A `v: 2` képességjelző kiírása (terv 5.1): azt ígéri, hogy a motor az új mezőket ÉS mind a négy új üzenetet
     * ismeri. A motor akkor kapcsolja be, amikor az üzenetek kezelői be vannak kötve. Alapból ki.
     */
    void setAnnounceV2(bool on) noexcept { announceV2_.store(on, std::memory_order_relaxed); }

    /** A lefutott ütemek száma (bármely szálról). */
    uint64_t ticks() const noexcept { return ticks_.load(std::memory_order_acquire); }

    /** A legutóbb közzétett eredmény másolata (bármely szálról). */
    Published published() const {
        std::lock_guard<std::mutex> lk(pubMu_);
        return pub_;
    }

    /**
     * ",\"loadAdvisor\":{...}" – az állapot-JSON végére fűzhető rész. Csak olvas.
     *
     * Az első 12 mező neve, típusa, sorrendje és formátuma a régi load::Tracker::json() kimenetével egyezik (a régi
     * felület, a gui5 és a telefonos app ezt olvassa); az új mezők a `coreApplied` után jönnek:
     *   - `v`: 2, ha a képességjelző be van kapcsolva (setAnnounceV2);
     *   - `phase`: mindig (`ok` / `watch` / `overload` / `applying` / `observe` / `resolved` / `snoozed`);
     *   - `where`: ha a phase `watch`, `overload`, `applying` vagy `observe`, és van megállapított hely;
     *   - `badSec30`: ha a phase nem `ok`;
     *   - `reserve` { decoder?, bridge?, dsp? } (0–1): csak azokkal az almezőkkel, amelyek szála dolgozott;
     *   - `sustained`: csak ha igaz; `helperFallback`: csak ha igaz;
     *   - `options` [{id, from?, to?}]: `overload` mellett mindig (üres lista: nincs alkalmazható könnyítés);
     *     `watch` mellett csak a `preload` lépéssel (tartós `io` akadozás, helyi fájl; 9.8 K3);
     *   - `applied`, `appliedAt`: a hívótól kapott kész töredék (ActionLog::json()); üres, ha nincs könnyítés;
     *   - `observeSec`: csak `observe` mellett, a hátralévő beállás + figyelés.
     * A telefonos app foglalt nevei (`active`, `why`, `stepText`) soha nem mennek ki (terv 5.4).
     * A régi `recentUnderruns`, `warn` és `step` az új szabály szerint számol (overload_policy.hpp, LegacyFields).
     */
    std::string json(const LegacyLive& live, const std::string& appliedJson = std::string()) const {
        const Published p = published();
        const Decision& d = p.decision;
        std::string out;
        out.reserve(384);
        detail::appendf(out,
                        ",\"loadAdvisor\":{\"cpu\":%.1f,\"sustainedSec\":%.0f,\"threshold\":%.0f,\"underruns\":%llu,"
                        "\"recentUnderruns\":%llu,\"warn\":%s,\"step\":\"%s\",\"cores\":%u,\"threads\":%d,"
                        "\"dspBypassed\":%s,\"affinity\":%s,\"coreApplied\":%d",
                        p.cpuPct, p.sustainedSec, thresholdPct_, static_cast<unsigned long long>(live.underrunsTotal),
                        static_cast<unsigned long long>(d.legacy.recentUnderruns), d.legacy.warn ? "true" : "false",
                        legacyStepName(d.legacy.step), logicalCores(), live.threadsInUse,
                        live.dspBypassed ? "true" : "false", affinitySupported() ? "true" : "false", live.coreApplied);

        if (announceV2_.load(std::memory_order_relaxed)) out += ",\"v\":2";
        const bool overload = d.phase == Phase::Overload;
        const bool placed = d.phase == Phase::Watch || overload || d.phase == Phase::Applying || d.phase == Phase::Observe;
        detail::appendf(out, ",\"phase\":\"%s\"", phaseName(d.phase));
        if (placed && d.where != Where::None) detail::appendf(out, ",\"where\":\"%s\"", whereName(d.where));
        if (d.phase != Phase::Ok) detail::appendf(out, ",\"badSec30\":%u", static_cast<unsigned>(d.badSec30));
        if (d.reserveDecoder.valid || d.reserveBridge.valid || d.reserveDsp.valid) {
            out += ",\"reserve\":{";
            bool sep = false;
            const auto put = [&](const char* name, const ReserveValue& v) {
                if (!v.valid || !std::isfinite(v.value)) return;
                detail::appendf(out, "%s\"%s\":%.2f", sep ? "," : "", name, std::clamp(v.value, 0.0, 1.0));
                sep = true;
            };
            put("decoder", d.reserveDecoder);
            put("bridge", d.reserveBridge);
            put("dsp", d.reserveDsp);
            out += "}";
        }
        if (d.sustained) out += ",\"sustained\":true";
        if (d.helperFallbackActive) out += ",\"helperFallback\":true";
        if (overload || (d.phase == Phase::Watch && !d.options.empty())) {
            out += ",\"options\":[";
            for (size_t i = 0; i < d.options.size(); ++i) {
                const Option& o = d.options[i];
                if (i) out += ',';
                out += stepJson(o.id, o.hasValue, o.from, o.to);
            }
            out += "]";
        }
        out += appliedJson;
        if (d.phase == Phase::Observe) detail::appendf(out, ",\"observeSec\":%u", static_cast<unsigned>(d.observeSecLeft));
        out += "}";
        return out;
    }

    /**
     * A hibajelentés `engine` szakaszába ágyazható rész: "\"load\":{...}" (vezető vessző nélkül). Csak olvas.
     * Csak számok és rögzített szavak. A hányad két tizedesre kerekítve megy ki, az érvénytelen hányad kimarad.
     */
    std::string reportJson() const {
        const Published p = published();
        const Decision& d = p.decision;
        std::string out;
        out.reserve(384);
        detail::appendf(out,
                        "\"load\":{\"phase\":\"%s\",\"where\":\"%s\",\"bad_sec30\":%u,\"player_underruns\":%llu,"
                        "\"late_periods\":%llu,\"bridge_lag_frames\":%llu,\"bridge_overrun_frames\":%llu,"
                        "\"bridge_in_frames\":%llu,\"helper_stops\":%llu,\"helper_fallback\":%s,\"ratio\":{",
                        phaseName(d.phase), whereName(d.where), static_cast<unsigned>(d.badSec30),
                        static_cast<unsigned long long>(p.symptoms.playerUnderruns),
                        static_cast<unsigned long long>(p.symptoms.lateAudioPeriods),
                        static_cast<unsigned long long>(p.symptoms.lagUnderrunFrames),
                        static_cast<unsigned long long>(p.symptoms.inputOverrunFrames),
                        static_cast<unsigned long long>(p.symptoms.inFrames),
                        static_cast<unsigned long long>(p.symptoms.helperStops),
                        d.helperFallbackActive ? "true" : "false");
        bool sep = false;
        const auto put = [&](const char* name, bool valid, double v) {
            if (!valid || !std::isfinite(v) || v < 0.0) return;
            detail::appendf(out, "%s\"%s\":%.2f", sep ? "," : "", name, v);
            sep = true;
        };
        put("decoder", p.ratios.decoder.valid, p.ratios.decoder.ratioMax);
        put("decoder_sum", p.ratios.decoder.valid, p.ratios.decoder.ratioSum);
        put("bridge", p.ratios.bridge.valid, p.ratios.bridge.ratioMax);
        put("dsp", p.ratios.dsp.valid, p.ratios.dsp.ratioMax);
        put("helper", p.ratios.helper.valid, p.ratios.helper.ratioMax);
        out += "}}";
        return out;
    }

private:
    /** A parancs utáni állapot közzététele; policyMu_ alatt hívandó (zársorrend: policyMu_ -> pubMu_). */
    void republishLocked() {
        std::lock_guard<std::mutex> lk(pubMu_);
        pub_.decision = policy_.last();
    }

    void run() {
#if defined(__linux__)
        pthread_setname_np(pthread_self(), "aq-loadwatch");
#endif
        auto next = std::chrono::steady_clock::now();
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(wakeMu_);
                if (wakeCv_.wait_until(lk, next, [this] { return quit_; })) return;
            }
            tickOnce(watchClockMs());
            const auto period = std::chrono::milliseconds(periodMs_);
            next += period;
            // Lemaradás (megakadás, alvás) után nem pótol ütemeket: a következő egy teljes ütem múlva jön.
            const auto now = std::chrono::steady_clock::now();
            if (next < now) next = now + period;
        }
    }

    // --- az állapotgép: a tickOnce() szála és a parancsok hívói érik el, policyMu_ alatt ---
    std::mutex policyMu_;
    OverloadPolicy policy_;
    EventHandler onEvent_;              // a start() előtt állítandó; a tickOnce() szála hívja
    std::atomic<bool> announceV2_{false};

    // --- csak a tickOnce() szála írja és olvassa ---
    Reader reader_;
    CpuSampler cpuSampler_;
    double thresholdPct_;
    ProcessLoadMeter meter_;
    bool primed_ = false;
    RtLoadRawSnapshot prevRaw_;
    std::array<ThreadCpuSnapshot, kChainSources> prevDsp_{};
    std::array<detail::HelperWindow, kChainSources> helperWin_{};
    SettleKey prevKey_;
    bool prevPlaying_ = false;
    uint64_t settleUntilMs_ = 0;
    double sustainedSec_ = 0.0;
    uint64_t tick_ = 0;

    // --- közzététel: írja a tickOnce() szála, olvassa bármely szál ---
    mutable std::mutex pubMu_;
    Published pub_;
    std::atomic<uint64_t> ticks_{0};

    // --- a figyelő szál ---
    uint64_t periodMs_ = kWatchTickMs; // a start() előtt állítható (tesztek); a szál csak olvassa
    std::thread thread_;
    std::mutex wakeMu_;
    std::condition_variable wakeCv_;
    bool quit_ = false; // wakeMu_ alatt
};

} // namespace ee_analyzer::load::overload
