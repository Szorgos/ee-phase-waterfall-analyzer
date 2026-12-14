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
 * Mit NEM csinál:
 *   - Nem állít át semmit, és nem fogad parancsot (az a 3b lépés). Emiatt a `phase` itt csak `ok`, `watch` vagy
 *     `overload` lehet.
 *   - NINCS MEGVALÓSÍTVA: az `outputNotOurs` és a `bridgeSilentIdle` kizárás forrása (Windows, 1w lépés); a
 *     forrásolvasó adja, Linuxon hamis marad.
 *   - NINCS MEGVALÓSÍTVA: macOS-en az alvás alatt álló óra kezelése (1m lépés); Linuxon az ütem ideje a
 *     CLOCK_BOOTTIME, ami alvás alatt is jár, így az ébredés ütemkihagyásnak látszik.
 *
 * Szálhasználat:
 *   - tickOnce(): egyetlen szál hívja (a saját figyelő szál, vagy szál nélkül a teszt). A forrásolvasó is ezen fut.
 *   - json(), reportJson(), published(), ticks(): bármely szálról; csak a közzétett eredményt olvassák.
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

/** A folyamat számára használható logikai magok száma (Linux: a hívó szál magkijelölése; máshol az összes mag). */
inline unsigned usableCores() noexcept {
#if defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        const int n = CPU_COUNT(&set);
        if (n > 0) return static_cast<unsigned>(n);
    }
#endif
    return logicalCores();
}

/**
 * A figyelő órája (ms, monoton). Linuxon CLOCK_BOOTTIME: alvás alatt is jár, így ébredés után a két ütem közti
 * ugrás látszik (J3). Máshol a steady_clock.
 */
inline uint64_t watchClockMs() noexcept {
#if defined(__linux__)
    timespec ts{};
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) {
        return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1'000'000u;
    }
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
        : reader_(std::move(reader)), cpuSampler_(std::move(cpuSampler)), thresholdPct_(thresholdPct), policy_(tuning) {}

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

        // 3. Döntés.
        const Decision& d = policy_.tick(in, s.facts);

        // A folyamat CPU-százaléka: csak tájékoztató, a `warn` már nem függ tőle.
        if (cpu > thresholdPct_) sustainedSec_ += static_cast<double>(dtMs) / 1000.0;
        else sustainedSec_ = 0.0;

        // 4. Közzététel (rövid zár alatt; a figyelő a saját zárja alatt nem hív ki a motorba).
        Published p;
        p.tick = ++tick_;
        p.cpuPct = cpu;
        p.sustainedSec = sustainedSec_;
        p.settling = settling;
        p.decision = d;
        p.ratios = in.ratios;
        p.symptoms = s.symptoms;
        {
            std::lock_guard<std::mutex> lk(pubMu_);
            pub_ = p;
        }
        ticks_.store(p.tick, std::memory_order_release);

        prevRaw_ = cur;
        prevDsp_ = s.dspCpu;
        prevKey_ = s.settleKey;
        prevPlaying_ = s.ctx.playerPlaying;
    }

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
     *   - `phase`: mindig (`ok` / `watch` / `overload`);
     *   - `where`: ha a phase `watch` vagy `overload`, és van megállapított hely;
     *   - `badSec30`: ha a phase nem `ok`;
     *   - `reserve` { decoder?, bridge?, dsp? } (0–1): csak azokkal az almezőkkel, amelyek szála dolgozott;
     *   - `sustained`: csak ha igaz; `helperFallback`: csak ha igaz.
     * A régi `recentUnderruns`, `warn` és `step` az új szabály szerint számol (overload_policy.hpp, LegacyFields).
     */
    std::string json(const LegacyLive& live) const {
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

        // A 3a-ban nincs átállítás, így más állapot nem fordulhat elő; ha mégis, a kliens `ok`-t lát.
        const bool watch = d.phase == Phase::Watch;
        const bool overload = d.phase == Phase::Overload;
        detail::appendf(out, ",\"phase\":\"%s\"", overload ? "overload" : watch ? "watch" : "ok");
        if ((watch || overload) && d.where != Where::None) detail::appendf(out, ",\"where\":\"%s\"", whereName(d.where));
        if (watch || overload) detail::appendf(out, ",\"badSec30\":%u", static_cast<unsigned>(d.badSec30));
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

    // --- csak a tickOnce() szála írja és olvassa ---
    Reader reader_;
    CpuSampler cpuSampler_;
    double thresholdPct_;
    OverloadPolicy policy_;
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
