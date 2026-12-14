#pragma once
/**
 * @file rt_load_stats.hpp
 * @brief Valódi túlterhelés-érzékelés közös mérőszám-szerkezetei és tiszta segédfüggvényei (1a lépés).
 *
 * Feladata a közös felület rögzítése két párhuzamos későbbi lépés számára:
 *   - 1. lépés (mérés): halmozott számlálók és platformspecifikus szál-CPU-óra bekötése a közös hídba,
 *     a lejátszóba, a hangszálba és a segédszálakba.
 *   - 2. lépés (döntési logika, overload_policy.hpp): másodpercenkénti állapotgép, tulajdonítás és rangsor.
 *
 * Valós idejű szál szabályai:
 *   - A valós idejű oldalon csak std::atomic<uint64_t>::fetch_add(..., std::memory_order_relaxed) történik.
 *   - Nincs memóriafoglalás, zár, I/O, naplózás vagy kivétel.
 *   - A számlálók halmozottak: sem a configure(), sem az olvasás nem nullázza őket.
 *   - A platformfüggő CPU-óra olvasása (CLOCK_THREAD_CPUTIME_ID, QueryThreadCycleTime stb.) nem ide tartozik;
 *     a ThreadCpuMeter az órát sablonparaméterként kapja, így a tesztek determinisztikusan injektálhatják.
 *
 * Rögzített döntések (2026-12-13, terv 9.3):
 *   1. helper: a FIR- és konvolver-segédszál CPU-idejét mérjük (1. lépés, ThreadCpuMeter szakasz-módban);
 *      csak belső (watch-előjelzés és hibajelentés), a protokoll reserve mezőjébe nem kerül; T4 hányadtól független.
 *   2. Összeg vagy nagyobbik (K8): a döntés (0,3 / 0,7 tulajdonítás, 0,85 watch, protokoll reserve) a nagyobbik
 *      szál hányadát (ratioMax, ratio() / reserve()) használja; a ratioSum csak diagnosztika (hibajelentés).
 *   3. T1 és T3 neve: playerUnderruns (T1), lateAudioPeriods (T3).
 *   4. Csökkenő számláló: a counterDelta féltartományos szabálya marad (túlcsordulásnál pontos, csökkenésnél 0).
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

namespace ee_analyzer::load {

/** Két 1 s-os figyelő-ütem közötti küszöb (ms): ennél nagyobb ugrás alvás vagy megakadás (terv 2.3 / J3). */
inline constexpr uint64_t kSleepGapThresholdMs = 2500;

/** A híd feldolgozási éhezésének (T2) kezdő küszöbe (ms / s, terv 2.2 / K3). */
inline constexpr double kBridgeLagThresholdMs = 2.0;

/**
 * Előjel nélküli 64 bites számlálók különbsége túlcsordulás-biztosan és csökkenés ellen védve.
 *
 * - Ha curr >= prev: pontos különbség (curr - prev).
 * - Ha curr < prev, de az előjel nélküli különbség (curr - prev mod 2^64) kisebb 2^63-nál:
 *   valódi 64 bites túlcsordulásnak tekinti és visszaadja a modulo különbséget.
 * - Egyébként (curr < prev és a visszaugrás az alsó féltartományból történt, pl. számlálócsere vagy
 *   újraindult objektum után): 0-t ad vissza.
 */
inline constexpr uint64_t counterDelta(uint64_t prev, uint64_t curr) noexcept {
    if (curr >= prev) return curr - prev;
    const uint64_t wrapped = curr - prev;
    constexpr uint64_t kHalfRange = uint64_t{1} << 63;
    return wrapped < kHalfRange ? wrapped : 0u;
}

/**
 * Hangkeretek átszámítása nanoszekundumra, uint64_t túlcsordulás nélkül.
 * Ha frames == 0 vagy sampleRateHz == 0, 0-t ad vissza.
 */
inline constexpr uint64_t framesToNs(uint64_t frames, uint32_t sampleRateHz) noexcept {
    if (frames == 0 || sampleRateHz == 0) return 0u;
    constexpr uint64_t kNsPerSec = 1'000'000'000ULL;
    const uint64_t sr = static_cast<uint64_t>(sampleRateHz);
    const uint64_t wholeSec = frames / sr;
    const uint64_t remFrames = frames % sr;
    constexpr uint64_t kMaxWholeSec = std::numeric_limits<uint64_t>::max() / kNsPerSec;
    if (wholeSec >= kMaxWholeSec) return std::numeric_limits<uint64_t>::max();
    const uint64_t wholeNs = wholeSec * kNsPerSec;
    // remFrames < sr <= UINT32_MAX, ezért remFrames * 10^9 < 4,3 * 10^18 < UINT64_MAX.
    const uint64_t remNs = (remFrames * kNsPerSec) / sr;
    if (wholeNs > std::numeric_limits<uint64_t>::max() - remNs) {
        return std::numeric_limits<uint64_t>::max();
    }
    return wholeNs + remNs;
}

/**
 * Hangkeretek átszámítása ezredmásodpercre (a T2 >= 2 ms / s küszöb kiértékeléséhez).
 * Ha frames == 0 vagy sampleRateHz == 0, 0,0-t ad vissza.
 */
inline constexpr double framesToMs(uint64_t frames, uint32_t sampleRateHz) noexcept {
    if (frames == 0 || sampleRateHz == 0) return 0.0;
    return (static_cast<double>(frames) * 1000.0) / static_cast<double>(sampleRateHz);
}

/**
 * Valós idejű tartalék számítása CPU-idő hányadból: clamp(1 - ratio, 0, 1).
 * Nem véges (NaN / Inf) bemenetre 0,0-t ad vissza.
 */
inline double reserveFromRatio(double ratio) noexcept {
    if (!std::isfinite(ratio)) return 0.0;
    return std::clamp(1.0 - ratio, 0.0, 1.0);
}

/**
 * Halmozott, soha nem nullázódó 64 bites atomi számláló.
 *
 * Szálhasználat:
 *   - Írja: a hozzárendelt valós idejű hangszál vagy munkaszál (kizárólag add(), relaxed fetch_add).
 *   - Olvassa: a figyelő szál (1 s-os ütem) és a hibajelentés (load(), relaxed).
 *   - Szándékosan nincs nullázó (reset / exchange) művelete: sem a configure(), sem az olvasás nem nullázza.
 */
class AtomicCounter {
public:
    constexpr AtomicCounter() noexcept = default;
    AtomicCounter(const AtomicCounter&) = delete;
    AtomicCounter& operator=(const AtomicCounter&) = delete;
    AtomicCounter(AtomicCounter&&) = delete;
    AtomicCounter& operator=(AtomicCounter&&) = delete;

    /** Valós idejű szálról hívható növelés: 0 foglalás, 0 zár, csak relaxed fetch_add. */
    void add(uint64_t delta = 1) noexcept {
        value_.fetch_add(delta, std::memory_order_relaxed);
    }

    /** Halmozott érték kiolvasása (nem nulláz). Figyelő szál vagy hibajelentés hívja. */
    uint64_t load() const noexcept {
        return value_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<uint64_t> value_{0}; // írja: termelő (RT/munka) szál; olvassa: figyelő szál / hibajelentés
};

// =================================================================================================
// 1. Halmozott tünetszámlálók (terv 2.2: T1–T4)
// =================================================================================================

/** A közös felmintavételező híd (LiveUpsampleBridge) halmozott számlálóinak pillanatképe (terv 2.2, T2). */
struct BridgeCountersSnapshot {
    uint64_t lagUnderrunFrames = 0;  // T2: kimeneti alulcsordulás keretei, amikor a bemeneten várt keret (írta: kimenet RT-szál; olvassa: figyelő szál)
    uint64_t inputOverrunFrames = 0; // T2: eldobott bemeneti keretek futó kimenet és szabad kimeneti gyűrű mellett (írta: rögzítő RT-szál; olvassa: figyelő szál)
    uint64_t inFrames = 0;           // T2/K3: a hídba érkezett bemeneti keretek halmozott száma (írta: rögzítő RT-szál; olvassa: figyelő szál)
};

/**
 * A közös felmintavételező hídba ágyazható, halmozott atomi számlálók (terv 2.2, T2).
 * A configure() és a snapshot() nem nullázza őket.
 */
struct BridgeCounters {
    AtomicCounter lagUnderrunFrames;  // írja: kimenet RT-szál (pullOutput); olvassa: figyelő szál / hibajelentés
    AtomicCounter inputOverrunFrames; // írja: rögzítő RT-szál (pushInput); olvassa: figyelő szál / hibajelentés
    AtomicCounter inFrames;           // írja: rögzítő RT-szál (pushInput); olvassa: figyelő szál / hibajelentés

    /** Pillanatkép kiolvasása (nem nulláz). Figyelő szál vagy hibajelentés hívja. */
    BridgeCountersSnapshot snapshot() const noexcept {
        return BridgeCountersSnapshot{
            lagUnderrunFrames.load(),
            inputOverrunFrames.load(),
            inFrames.load(),
        };
    }
};

/** Az összes halmozott tünetszámláló (T1–T4) pillanatképe (nem nullázódó értékek). */
struct SymptomSnapshot {
    uint64_t playerUnderruns = 0;    // T1: a lejátszó gyűrűje lejátszás közben kiürült (írta: lejátszó kimeneti RT-szál; olvassa: figyelő szál)
    uint64_t lagUnderrunFrames = 0;  // T2: híd feldolgozási éhezés, hiányzó kimeneti keretek (írta: kimenet RT-szál; olvassa: figyelő szál)
    uint64_t inputOverrunFrames = 0; // T2: híd bemeneti túlcsordulás, eldobott keretek (írta: rögzítő RT-szál; olvassa: figyelő szál)
    uint64_t inFrames = 0;           // T2/K3: hídba érkezett bemeneti keretek (írta: rögzítő RT-szál; olvassa: figyelő szál)
    uint64_t lateAudioPeriods = 0;   // T3: elkésett hangperiódusok (írta: kimenet RT-szál / node / WASAPI / ASIO / ALSA / IOProc; olvassa: figyelő szál)
    uint64_t helperStops = 0;        // T4: FIR- vagy konvolver-segédszál leállások (írta: hangszál vagy FIR/konvolver szál; olvassa: figyelő szál)

    /** A híd számlálóinak átvétele egy BridgeCountersSnapshot-ból (figyelő szálon). */
    void setBridge(const BridgeCountersSnapshot& b) noexcept {
        lagUnderrunFrames = b.lagUnderrunFrames;
        inputOverrunFrames = b.inputOverrunFrames;
        inFrames = b.inFrames;
    }
};

/**
 * Összesített halmozott tünetszámláló-készlet (T1–T4).
 * Használható egyben is, vagy külön komponensenként (AtomicCounter / BridgeCounters) kiolvasva SymptomSnapshot-ba.
 */
struct SymptomCounters {
    AtomicCounter playerUnderruns;  // T1: írja: lejátszó kimeneti RT-szál; olvassa: figyelő szál / hibajelentés
    BridgeCounters bridge;          // T2: írja: kimenet és rögzítő RT-szál; olvassa: figyelő szál / hibajelentés
    AtomicCounter lateAudioPeriods; // T3: írja: kimenet RT-szál; olvassa: figyelő szál / hibajelentés
    AtomicCounter helperStops;      // T4: írja: hangszál vagy FIR/konvolver feldolgozó szál; olvassa: figyelő szál / hibajelentés

    /** Pillanatkép kiolvasása (nem nulláz). Figyelő szál vagy hibajelentés hívja. */
    SymptomSnapshot snapshot() const noexcept {
        SymptomSnapshot s;
        s.playerUnderruns = playerUnderruns.load();
        s.setBridge(bridge.snapshot());
        s.lateAudioPeriods = lateAudioPeriods.load();
        s.helperStops = helperStops.load();
        return s;
    }
};

/** Két SymptomSnapshot közötti különbség (egy 1 s-os ütem eseményei, csak a figyelő szál használja). */
struct SymptomDelta {
    uint64_t playerUnderruns = 0;    // T1 különbség az ütemben (írja és olvassa: figyelő szál)
    uint64_t lagUnderrunFrames = 0;  // T2 hiányzó kimeneti keretek az ütemben (írja és olvassa: figyelő szál)
    uint64_t inputOverrunFrames = 0; // T2 eldobott bemeneti keretek az ütemben (írja és olvassa: figyelő szál)
    uint64_t inFrames = 0;           // T2/K3 beérkezett bemeneti keretek az ütemben (írja és olvassa: figyelő szál)
    uint64_t lateAudioPeriods = 0;   // T3 elkésett hangperiódusok az ütemben (írja és olvassa: figyelő szál)
    uint64_t helperStops = 0;        // T4 FIR/konvolver-leállások az ütemben (írja és olvassa: figyelő szál)

    /** A híd feldolgozási éhezése ezredmásodpercben a megadott kimeneti mintavételen. */
    constexpr double bridgeLagMs(uint32_t bridgeOutRateHz) const noexcept {
        return framesToMs(lagUnderrunFrames, bridgeOutRateHz);
    }

    constexpr bool hasT1() const noexcept { return playerUnderruns > 0; }

    /**
     * T2 fennáll-e az ütemben (terv 2.2 / K3): bemeneti túlcsordulás, vagy a kimeneti éhezés eléri a küszöböt.
     * Ha bridgeOutRateHz == 0, a keretszámból nem számolható ms, így a lag-ág hamis marad.
     * A küszöb (2 ms) egy ütemre vonatkozik. Mivel egy ütem 2,5 s-ig nyúlhat, a 2. lépés a dtMs-sel arányosíthatja.
     */
    constexpr bool hasT2(uint32_t bridgeOutRateHz,
                         double lagThresholdMs = kBridgeLagThresholdMs) const noexcept {
        if (inputOverrunFrames > 0) return true;
        if (bridgeOutRateHz == 0) return false;
        return bridgeLagMs(bridgeOutRateHz) >= lagThresholdMs;
    }

    constexpr bool hasT3() const noexcept { return lateAudioPeriods > 0; }
    constexpr bool hasT4() const noexcept { return helperStops > 0; }
};

/** Két halmozott tünetszámláló-pillanatkép különbsége (túlcsordulás-biztos, csökkenésnél 0). */
inline constexpr SymptomDelta diffSymptoms(const SymptomSnapshot& prev,
                                           const SymptomSnapshot& curr) noexcept {
    return SymptomDelta{
        counterDelta(prev.playerUnderruns, curr.playerUnderruns),
        counterDelta(prev.lagUnderrunFrames, curr.lagUnderrunFrames),
        counterDelta(prev.inputOverrunFrames, curr.inputOverrunFrames),
        counterDelta(prev.inFrames, curr.inFrames),
        counterDelta(prev.lateAudioPeriods, curr.lateAudioPeriods),
        counterDelta(prev.helperStops, curr.helperStops),
    };
}

// =================================================================================================
// 2. Szálankénti CPU-idő és feldolgozott hang ideje, hányad (terv 2.4, K8, 6.1)
// =================================================================================================

/** Egyetlen szál halmozott CPU-idejének és feldolgozott hangidejének pillanatképe. */
struct ThreadCpuSnapshot {
    uint64_t cpuTimeNs = 0;   // halmozott szál-CPU-idő (ns) (írta: a mért szál; olvassa: figyelő szál / hibajelentés)
    uint64_t audioTimeNs = 0; // halmozott feldolgozott hangidő (ns) (írta: a mért szál; olvassa: figyelő szál / hibajelentés)
};

/**
 * Egyetlen szál halmozott CPU-idő és hangidő számlálói.
 * A mért szál csak relaxed fetch_add műveleteket végez; az olvasás nem nulláz.
 */
class ThreadCpuCounters {
public:
    constexpr ThreadCpuCounters() noexcept = default;
    ThreadCpuCounters(const ThreadCpuCounters&) = delete;
    ThreadCpuCounters& operator=(const ThreadCpuCounters&) = delete;
    ThreadCpuCounters(ThreadCpuCounters&&) = delete;
    ThreadCpuCounters& operator=(ThreadCpuCounters&&) = delete;

    /** Csak CPU-idő hozzáadása (pl. két szálas segédszál, ahol a hangidőt a főszál könyveli). */
    void addCpuNs(uint64_t cpuNs) noexcept { cpuTimeNs_.add(cpuNs); }

    /** Csak feldolgozott hangidő hozzáadása. */
    void addAudioNs(uint64_t audioNs) noexcept { audioTimeNs_.add(audioNs); }

    /** Egy feldolgozási lépés CPU- és hangidejének könyvelése (RT-biztonságos). */
    void record(uint64_t cpuNs, uint64_t audioNs) noexcept {
        cpuTimeNs_.add(cpuNs);
        audioTimeNs_.add(audioNs);
    }

    /** Egy feldolgozási lépés könyvelése keretszámból és mintavételi rátából (RT-biztonságos). */
    void recordFrames(uint64_t cpuNs, uint64_t frames, uint32_t sampleRateHz) noexcept {
        record(cpuNs, framesToNs(frames, sampleRateHz));
    }

    /** Halmozott pillanatkép kiolvasása (nem nulláz). Figyelő szál vagy hibajelentés hívja. */
    ThreadCpuSnapshot snapshot() const noexcept {
        return ThreadCpuSnapshot{ cpuTimeNs_.load(), audioTimeNs_.load() };
    }

private:
    AtomicCounter cpuTimeNs_;   // írja: a mért szál (RT hangszál, dekódoló, híd vagy segédszál); olvassa: figyelő szál / hibajelentés
    AtomicCounter audioTimeNs_; // írja: a mért szál; olvassa: figyelő szál / hibajelentés
};

template <typename Clock, typename = void>
struct ClockSupportTrait : std::true_type {};

template <typename Clock>
struct ClockSupportTrait<Clock, std::void_t<decltype(Clock::kSupported)>>
    : std::bool_constant<static_cast<bool>(Clock::kSupported)> {};

/** Igaz, ha a Clock sablonparaméter ezen a platformon valóban mér (kSupported hiányában true). */
template <typename Clock>
inline constexpr bool kClockSupported = ClockSupportTrait<Clock>::value;

/**
 * Futásidejű kapcsoló (1w): ha a Clock-nak van statikus active() tagja, az mondja meg, mér-e most az óra (Windowson
 * a kalibráció után igaz). Ilyen tag hiányában mindig igaz (a POSIX-óra és a tesztek injektált órái).
 */
template <typename Clock, typename = void>
struct ClockActiveTrait {
    static bool active() noexcept { return true; }
};

template <typename Clock>
struct ClockActiveTrait<Clock, std::void_t<decltype(Clock::active())>> {
    static bool active() noexcept { return static_cast<bool>(Clock::active()); }
};

/**
 * Sablonparaméteres szál-CPU-idő mérő (terv 2.4, J1, 6.1).
 *
 * A Clock sablonparaméter egy hívható objektum, amely a mért szál aktuális halmozott CPU-idejét adja
 * vissza nanoszekundumban (`uint64_t`). Ha a Clock `static constexpr bool kSupported = false` tagot
 * definiál (pl. még nem megvalósított platformon), a mérő nem könyvel hang- és CPU-időt, így a
 * computeCpuRatio() garantáltan valid == false eredményt ad.
 *
 * Két mérési mód támogatott:
 *   1. Egy-olvasásos mód (hangszál visszahívásának végén, J1): prime() + markStep(audioNs).
 *      Két egymást követő óraolvasás különbsége adja a szál CPU-idejét.
 *   2. Szakasz-mód (munkaszál vagy segédszál egy munkalépésére): beginSpan() + endSpan(start, audioNs).
 *
 * Szálhasználat:
 *   - prime(), markStep*(), beginSpan(), endSpan*(): kizárólag a mért szál hívja (nem zárol, nem foglal).
 *   - Szakasz-mód több szálról: egy szakasz (beginSpan + endSpan*) mindig egyetlen szálon fut, és annak a szálnak
 *     az óráját olvassa, ezért több szál is mérhet ugyanabba a mérőbe. Az endSpan*() azonban nem atomi tagot is ír,
 *     ezért több szálról csak külső zárral hívható (példa: a lejátszó dekódoló mérője az m_ zár alatt). Ugyanazon a
 *     mérőn az egy-olvasásos és a több szálas szakasz-mód nem keverhető.
 *   - snapshot(), counters(): a figyelő szál vagy hibajelentés hívja (nem nulláz).
 */
template <typename Clock>
class ThreadCpuMeter {
public:
    static constexpr bool kSupported = kClockSupported<Clock>;

    explicit ThreadCpuMeter(Clock clock = Clock{}) noexcept(std::is_nothrow_move_constructible_v<Clock>)
        : clock_(std::move(clock)) {}

    /**
     * Kiinduló óraérték rögzítése a mért szálon (pl. ciklus indításakor vagy szál-újraindulásnál).
     * A halmozott számlálókat NEM nullázza.
     */
    void prime() noexcept {
        if constexpr (!kSupported) return;
        if (!clockActive()) return;
        lastCpuNs_ = static_cast<uint64_t>(clock_());
        initialized_ = true;
    }

    /**
     * Egy-olvasásos mérési lépés a mért szálon (J1: egyetlen órahívás a visszahívás végén).
     * Ha még nem volt prime(), az első hívás csak az alapot rögzíti (0-t könyvel mindkét számlálóba),
     * így a szál korábbi CPU-ideje nem torzítja az első ablakot.
     * Visszaadja a hozzáadott CPU-időt (ns).
     */
    uint64_t markStep(uint64_t audioNs) noexcept {
        if constexpr (!kSupported) {
            (void)audioNs;
            return 0u;
        }
        if (!clockActive()) return 0u;
        const uint64_t now = static_cast<uint64_t>(clock_());
        if (!initialized_) {
            lastCpuNs_ = now;
            initialized_ = true;
            return 0u;
        }
        const uint64_t dCpu = counterDelta(lastCpuNs_, now);
        lastCpuNs_ = now;
        counters_.record(dCpu, audioNs);
        return dCpu;
    }

    /** Egy-olvasásos mérési lépés keretszámmal és mintavételi rátával (RT-biztonságos). */
    uint64_t markStepFrames(uint64_t frames, uint32_t sampleRateHz) noexcept {
        return markStep(framesToNs(frames, sampleRateHz));
    }

    /**
     * Egy-olvasásos mérési lépés csak CPU-idővel (két szálas segédszálhoz, ahol a hangidőt a főszál méri, K8).
     */
    uint64_t markStepCpuOnly() noexcept {
        if constexpr (!kSupported) return 0u;
        if (!clockActive()) return 0u;
        const uint64_t now = static_cast<uint64_t>(clock_());
        if (!initialized_) {
            lastCpuNs_ = now;
            initialized_ = true;
            return 0u;
        }
        const uint64_t dCpu = counterDelta(lastCpuNs_, now);
        lastCpuNs_ = now;
        counters_.addCpuNs(dCpu);
        return dCpu;
    }

    /** Szakasz-mód kezdete a mért szálon: visszaadja a kezdő CPU-óra értéket (ns). */
    uint64_t beginSpan() noexcept {
        if constexpr (!kSupported) return 0u;
        if (!clockActive()) return 0u;
        return static_cast<uint64_t>(clock_());
    }

    /** Szakasz-mód vége a mért szálon: a startCpuNs óta eltelt CPU-időt és a hangidőt könyveli. */
    uint64_t endSpan(uint64_t startCpuNs, uint64_t audioNs) noexcept {
        if constexpr (!kSupported) {
            (void)startCpuNs;
            (void)audioNs;
            return 0u;
        }
        if (!clockActive()) return 0u;
        const uint64_t now = static_cast<uint64_t>(clock_());
        const uint64_t dCpu = counterDelta(startCpuNs, now);
        lastCpuNs_ = now;
        initialized_ = true;
        counters_.record(dCpu, audioNs);
        return dCpu;
    }

    /** Szakasz-mód vége keretszámmal és mintavételi rátával. */
    uint64_t endSpanFrames(uint64_t startCpuNs, uint64_t frames, uint32_t sampleRateHz) noexcept {
        return endSpan(startCpuNs, framesToNs(frames, sampleRateHz));
    }

    /** Szakasz-mód vége csak CPU-idővel (két szálas segédszálhoz, K8). */
    uint64_t endSpanCpuOnly(uint64_t startCpuNs) noexcept {
        if constexpr (!kSupported) {
            (void)startCpuNs;
            return 0u;
        }
        if (!clockActive()) return 0u;
        const uint64_t now = static_cast<uint64_t>(clock_());
        const uint64_t dCpu = counterDelta(startCpuNs, now);
        lastCpuNs_ = now;
        initialized_ = true;
        counters_.addCpuNs(dCpu);
        return dCpu;
    }

    /** Pillanatkép kiolvasása (nem nulláz). Figyelő szál vagy hibajelentés hívja. */
    ThreadCpuSnapshot snapshot() const noexcept { return counters_.snapshot(); }

    /** Közvetlen olvasási hozzáférés a halmozott számlálókhoz (figyelő szál / hibajelentés). */
    const ThreadCpuCounters& counters() const noexcept { return counters_; }

    /** Hozzáférés az óraobjektumhoz (főként tesztekben injektált óra léptetéséhez). */
    Clock& clock() noexcept { return clock_; }
    const Clock& clock() const noexcept { return clock_; }

private:
    /** Futásidejű kapcsoló (Windowson a kalibráció előtt hamis): ilyenkor a mérő semmit nem könyvel. */
    static bool clockActive() noexcept { return ClockActiveTrait<Clock>::active(); }

    Clock clock_;                 // csak a mért szál hívja (tesztben a tesztszál lépteti)
    ThreadCpuCounters counters_;  // írja: a mért szál; olvassa: figyelő szál / hibajelentés
    uint64_t lastCpuNs_ = 0;      // kizárólag a mért szál írja és olvassa
    bool initialized_ = false;    // kizárólag a mért szál írja és olvassa
};

/** Főszál és opcionális segédszál (két szálas felmintavételezés, K8) CPU-pillanatképe együtt. */
struct ThreadPairCpuSnapshot {
    ThreadCpuSnapshot primary; // főszál (dekódoló vagy híd munkaszál; írta: főszál; olvassa: figyelő szál)
    ThreadCpuSnapshot worker;  // felmintavételező segédszál (írta: segédszál; olvassa: figyelő szál)
};

/**
 * Egy ablak (jellemzően 1 s) kiszámított CPU-idő hányada (terv 2.4, K8).
 * Kizárólag a figyelő szál / döntési logika használja.
 * valid == false (a szál nem dolgozott az ablakban): az értékek nem használhatók. A ratio() és a reserve() ilyenkor
 * 0,0-t ad, de ez se „nincs terhelés”, se „nincs tartalék”. A döntési logika ezt a helyet kihagyja, és a protokoll
 * reserve mezőjéből is kimarad a hozzá tartozó almező (terv 5.1).
 */
struct ThreadLoadRatio {
    bool valid = false;          // igaz, ha az ablakban feldolgozott hangidő > 0 (a szál dolgozott)
    uint64_t cpuTimeNs = 0;      // az ablak összes CPU-ideje (ns; két szálnál primary + worker)
    uint64_t maxThreadCpuNs = 0; // az ablak nagyobbik szálának CPU-ideje (ns; egy szálnál == cpuTimeNs)
    uint64_t audioTimeNs = 0;    // az ablakban feldolgozott hang ideje (ns)
    double ratioSum = 0.0;       // (primary + worker) CPU-idő / feldolgozott hang ideje (K8: összeg; csak diagnosztika, hibajelentés)
    double ratioMax = 0.0;       // max(primary, worker) CPU-idő / feldolgozott hang ideje (K8: nagyobbik; a döntési logika ezt használja)

    /** A döntési logika ezt használja (0,3 / 0,7 tulajdonítás, 0,85 watch): a nagyobbik szál hányada. */
    double ratio() const noexcept { return ratioMax; }

    /** A döntési logika ezt használja (protokoll reserve mező): a nagyobbik szál tartaléka; valid == false esetén 0,0. */
    double reserve() const noexcept { return reserveMax(); }

    /** Összesített tartalék (clamp(1 - ratioSum, 0, 1); csak diagnosztika); ha nem dolgozott a szál, 0,0. */
    double reserveSum() const noexcept { return valid ? reserveFromRatio(ratioSum) : 0.0; }

    /** A szűk keresztmetszetet adó szál tartaléka (clamp(1 - ratioMax, 0, 1)); ha nem dolgozott, 0,0. */
    double reserveMax() const noexcept { return valid ? reserveFromRatio(ratioMax) : 0.0; }
};

/** Egyetlen szál CPU-idő hányada két pillanatkép különbségéből. */
inline ThreadLoadRatio computeCpuRatio(const ThreadCpuSnapshot& prev,
                                       const ThreadCpuSnapshot& curr) noexcept {
    ThreadLoadRatio r;
    const uint64_t dAudio = counterDelta(prev.audioTimeNs, curr.audioTimeNs);
    if (dAudio == 0) return r;
    const uint64_t dCpu = counterDelta(prev.cpuTimeNs, curr.cpuTimeNs);
    r.valid = true;
    r.cpuTimeNs = dCpu;
    r.maxThreadCpuNs = dCpu;
    r.audioTimeNs = dAudio;
    const double ratio = static_cast<double>(dCpu) / static_cast<double>(dAudio);
    r.ratioSum = ratio;
    r.ratioMax = ratio;
    return r;
}

/**
 * Két szálas számítás (főszál + segédszál) CPU-idő hányada két pillanatkép-párból (K8).
 *
 * A feldolgozott hang ideje a főszál audioTimeNs különbsége (ha az 0, a segédszálé), nem a kettő
 * összege: 1 s sztereó hang két csatornájának párhuzamos feldolgozása 1 s hangidőnek felel meg.
 * Mind az összeg (ratioSum), mind a nagyobbik szál hányada (ratioMax) kiszámítódik.
 */
inline ThreadLoadRatio computeDualThreadCpuRatio(const ThreadCpuSnapshot& prevPrimary,
                                                 const ThreadCpuSnapshot& currPrimary,
                                                 const ThreadCpuSnapshot& prevWorker,
                                                 const ThreadCpuSnapshot& currWorker) noexcept {
    ThreadLoadRatio r;
    const uint64_t dPrimaryAudio = counterDelta(prevPrimary.audioTimeNs, currPrimary.audioTimeNs);
    const uint64_t dWorkerAudio = counterDelta(prevWorker.audioTimeNs, currWorker.audioTimeNs);
    const uint64_t dAudio = dPrimaryAudio > 0 ? dPrimaryAudio : dWorkerAudio;
    if (dAudio == 0) return r;

    const uint64_t dPrimaryCpu = counterDelta(prevPrimary.cpuTimeNs, currPrimary.cpuTimeNs);
    const uint64_t dWorkerCpu = counterDelta(prevWorker.cpuTimeNs, currWorker.cpuTimeNs);
    const uint64_t dSumCpu = (dPrimaryCpu > std::numeric_limits<uint64_t>::max() - dWorkerCpu)
                                 ? std::numeric_limits<uint64_t>::max()
                                 : (dPrimaryCpu + dWorkerCpu);
    const uint64_t dMaxCpu = std::max(dPrimaryCpu, dWorkerCpu);

    r.valid = true;
    r.cpuTimeNs = dSumCpu;
    r.maxThreadCpuNs = dMaxCpu;
    r.audioTimeNs = dAudio;
    r.ratioSum = (static_cast<double>(dPrimaryCpu) + static_cast<double>(dWorkerCpu))
                 / static_cast<double>(dAudio);
    r.ratioMax = static_cast<double>(dMaxCpu) / static_cast<double>(dAudio);
    return r;
}

/** Két szálas (főszál + segédszál) hányad számítása ThreadPairCpuSnapshot párból. */
inline ThreadLoadRatio computeCpuRatio(const ThreadPairCpuSnapshot& prev,
                                       const ThreadPairCpuSnapshot& curr) noexcept {
    return computeDualThreadCpuRatio(prev.primary, curr.primary, prev.worker, curr.worker);
}

/** A zita-convolver szintjeinek felső korlátja (Convproc::MAXLEV == 8). */
inline constexpr size_t kMaxHelperLevels = 8;

/**
 * FIR- és konvolver-segédszálak (zita Convlevel) szintenkénti halmozott CPU-ideje és a hangszál által
 * feldolgozott hangidő pillanatképe (terv 9.4 / K1).
 *
 * Miért szintenkénti: egy partícionált konvolver több szintet (Convlevel) futtat külön szálakon, és
 * keresztúsztatáskor két példány azonos szintje is futhat egy időben. A döntés a legnagyobb szint
 * hányadát (ratioMax) használja (9.3/2), az összeg (ratioSum) csak diagnosztika.
 */
struct HelperCpuSnapshot {
    std::array<uint64_t, kMaxHelperLevels> levelCpuNs{}; // szintenkénti halmozott CPU-idő (ns; írta: Convlevel szálak; olvassa: figyelő szál)
    uint64_t audioTimeNs = 0;                            // halmozott hangidő aktív segédszálas feldolgozásnál (ns; írta: hangszál; olvassa: figyelő szál)
};

/**
 * FIR- és konvolver-segédszálak szintenkénti halmozott atomi számlálói (K1).
 *
 * Szálhasználat:
 *   - addLevelCpuNs(): a zita Convlevel segédszálai hívják (több szál is írhatja egyszerre azonos szintre
 *     keresztúsztatáskor -> kizárólag relaxed fetch_add, nincs nem-atomi állapot, nincs zár, nincs foglalás).
 *   - addAudioNs() / addAudioFrames(): a hangszál hívja aktív FIR/konvolver feldolgozásnál (relaxed fetch_add).
 *   - snapshot(): a figyelő szál vagy hibajelentés hívja (nem nulláz).
 */
class HelperCpuCounters {
public:
    constexpr HelperCpuCounters() noexcept = default;
    HelperCpuCounters(const HelperCpuCounters&) = delete;
    HelperCpuCounters& operator=(const HelperCpuCounters&) = delete;
    HelperCpuCounters(HelperCpuCounters&&) = delete;
    HelperCpuCounters& operator=(HelperCpuCounters&&) = delete;

    /** Szint CPU-idejének könyvelése (RT/munkaszál-biztos: csak relaxed fetch_add). */
    void addLevelCpuNs(uint32_t level, uint64_t cpuNs) noexcept {
        if (level < kMaxHelperLevels && cpuNs > 0) {
            levelCpuNs_[level].add(cpuNs);
        }
    }

    /** A hangszál által feldolgozott hangidő könyvelése (RT-biztos: csak relaxed fetch_add). */
    void addAudioNs(uint64_t audioNs) noexcept {
        if (audioNs > 0) audioTimeNs_.add(audioNs);
    }

    /** Hangidő könyvelése keretszámból és mintavételi rátából (RT-biztos). */
    void addAudioFrames(uint64_t frames, uint32_t sampleRateHz) noexcept {
        addAudioNs(framesToNs(frames, sampleRateHz));
    }

    /** Halmozott pillanatkép kiolvasása (nem nulláz). Figyelő szál vagy hibajelentés hívja. */
    HelperCpuSnapshot snapshot() const noexcept {
        HelperCpuSnapshot s;
        for (size_t k = 0; k < kMaxHelperLevels; ++k) {
            s.levelCpuNs[k] = levelCpuNs_[k].load();
        }
        s.audioTimeNs = audioTimeNs_.load();
        return s;
    }

private:
    std::array<AtomicCounter, kMaxHelperLevels> levelCpuNs_{}; // írja: Convlevel segédszálak; olvassa: figyelő szál / hibajelentés
    AtomicCounter audioTimeNs_;                                // írja: hangszál; olvassa: figyelő szál / hibajelentés
};

/**
 * FIR / konvolver segédszálak CPU-idő hányada két szintenkénti pillanatkép különbségéből (K1, 9.3/2).
 *
 * A döntés a legnagyobb szintű segédszál hányadát (ratioMax, ratio()) használja; a szintek összege
 * (ratioSum) csak diagnosztika. Ha dAudio == 0 (nem futott segédszálas modul, vagy a platform órája nem
 * támogatott), valid == false.
 */
inline ThreadLoadRatio computeCpuRatio(const HelperCpuSnapshot& prev,
                                       const HelperCpuSnapshot& curr) noexcept {
    ThreadLoadRatio r;
    const uint64_t dAudio = counterDelta(prev.audioTimeNs, curr.audioTimeNs);
    if (dAudio == 0) return r;

    uint64_t dMaxCpu = 0;
    uint64_t dSumCpu = 0;
    double dSumDouble = 0.0;
    for (size_t k = 0; k < kMaxHelperLevels; ++k) {
        const uint64_t dk = counterDelta(prev.levelCpuNs[k], curr.levelCpuNs[k]);
        if (dk > dMaxCpu) dMaxCpu = dk;
        dSumCpu = (dSumCpu > std::numeric_limits<uint64_t>::max() - dk)
                      ? std::numeric_limits<uint64_t>::max()
                      : (dSumCpu + dk);
        dSumDouble += static_cast<double>(dk);
    }

    r.valid = true;
    r.cpuTimeNs = dSumCpu;
    r.maxThreadCpuNs = dMaxCpu;
    r.audioTimeNs = dAudio;
    r.ratioSum = dSumDouble / static_cast<double>(dAudio);
    r.ratioMax = static_cast<double>(dMaxCpu) / static_cast<double>(dAudio);
    return r;
}

/**
 * A segédszálas modulok sorszáma egy láncon belül (U5). Minden modul saját HelperCpuCounters-be ír, hogy két
 * egyszerre aktív modul azonos szintjei ne adódjanak össze (közös számlálóval két 0,3-as modul 0,6-nak látszana).
 */
inline constexpr size_t kHelperSubFir = 0;     // mélyvágás FIR-je (MonoBass, sub)
inline constexpr size_t kHelperMixFir = 1;     // mono-keverés FIR-je (MonoBass, mix)
inline constexpr size_t kHelperConvolver = 2;  // konvolver (ZitaInstance)
inline constexpr size_t kHelperModules = 3;

/** Egy lánc segédszálas moduljainak pillanatképei, modulonként külön (U5; figyelő szál olvassa). */
struct HelperModulesCpuSnapshot {
    std::array<HelperCpuSnapshot, kHelperModules> modules{};
};

/** Nőtt-e bármelyik modul hangideje a két pillanatkép között (volt-e segédszálas feldolgozás). */
inline bool helperAudioAdvanced(const HelperModulesCpuSnapshot& prev,
                                const HelperModulesCpuSnapshot& curr) noexcept {
    for (size_t k = 0; k < kHelperModules; ++k) {
        if (counterDelta(prev.modules[k].audioTimeNs, curr.modules[k].audioTimeNs) > 0) return true;
    }
    return false;
}

/**
 * A lánc segédszálainak hányada modulonkénti pillanatképekből (U5).
 *
 * Modulonként a szintenkénti computeCpuRatio() fut. A döntés hányada (ratioMax) a modulok legnagyobb ratioMax
 * értéke, vagyis a legjobban terhelt egyetlen segédszálé. A ratioSum a modulok ratioSum értékeinek összege (csak
 * diagnosztika). Az audioTimeNs a modulok közül a leghosszabb feldolgozott hangidő, a cpuTimeNs az összeg. Ha egyik
 * modul sem dolgozott, valid == false.
 */
inline ThreadLoadRatio computeCpuRatio(const HelperModulesCpuSnapshot& prev,
                                       const HelperModulesCpuSnapshot& curr) noexcept {
    ThreadLoadRatio r;
    for (size_t k = 0; k < kHelperModules; ++k) {
        const ThreadLoadRatio m = computeCpuRatio(prev.modules[k], curr.modules[k]);
        if (!m.valid) continue;
        if (!r.valid || m.ratioMax > r.ratioMax) {
            r.ratioMax = m.ratioMax;
            r.maxThreadCpuNs = m.maxThreadCpuNs;
        }
        r.valid = true;
        r.ratioSum += m.ratioSum;
        r.cpuTimeNs = (r.cpuTimeNs > std::numeric_limits<uint64_t>::max() - m.cpuTimeNs)
                          ? std::numeric_limits<uint64_t>::max()
                          : (r.cpuTimeNs + m.cpuTimeNs);
        r.audioTimeNs = std::max(r.audioTimeNs, m.audioTimeNs);
    }
    return r;
}

// =================================================================================================
// 3. A döntési logika másodpercenkénti bemeneti szerkezete (terv 2., 2.3, 2.4, 4.1)
// =================================================================================================

/** CPU-idő hányadok helyenként (kizárólag a figyelő szál és a döntési logika használja). */
struct LoadRatios {
    ThreadLoadRatio decoder; // dekódoló szál + felmintavételező segédszál (K8)
    ThreadLoadRatio bridge;  // a híd munkaszála + segédszála (K8; csak felmintavételezés, K2)
    ThreadLoadRatio dsp;     // a kimenet hangszála (DSP-lánc lejátszón és élő úton, K2)
    ThreadLoadRatio helper;  // FIR / konvolver segédszál (U5: a legjobban terhelt modul); a protokoll reserve.dsp mezője a dsp és a helper közül a nagyobbik hányadból számol (9.4); a T4 tulajdonítása hányadtól független
};

/** Kizárások jelzői egy 1 s-os ütemre (terv 2.3; a figyelő szál állítja össze, a döntési logika olvassa). */
struct ExclusionFlags {
    bool settling = false;         // beállás alatt (3 s indulás/tekerés/számváltás/újranyitás/rátaváltás/eszközváltás/configure, vagy híd előtöltés)
    bool sleepOrTickGap = false;   // alvás vagy megakadás: két ütem között > 2,5 s telt el (J3)
    bool outputNotOurs = false;    // a kimenet nem a miénk (ups.liveBusy, kizárólagos eszköz foglalt, kimenetváltás)
    bool bridgeSilentIdle = false; // a híd csend miatt áll (Windowson E10; kizárja a bridgeActive jelzőt)

    /** Igaz, ha a 2.3 szerinti kemény kizárás miatt az ütem nem számít rossz másodpercnek. */
    constexpr bool anyHardExclusion() const noexcept {
        return settling || sleepOrTickGap || outputNotOurs;
    }
};

/**
 * Egyetlen 1 s-os ütem nyers, halmozott mérései.
 * A figyelő szál gyűjti össze az atomi számlálókból (nem nulláz), valós idejű függés nélkül.
 */
struct RtLoadRawSnapshot {
    uint64_t timeMs = 0;              // monoton időbélyeg (ms) a kiolvasás pillanatában (figyelő szál)
    SymptomSnapshot symptoms;         // halmozott T1–T4 tünetszámlálók (figyelő szál olvassa)
    ThreadPairCpuSnapshot decoderCpu; // dekódoló főszál + segédszál (figyelő szál olvassa)
    ThreadPairCpuSnapshot bridgeCpu;  // híd munkaszál + segédszál (figyelő szál olvassa)
    ThreadCpuSnapshot dspCpu;         // kimenet hangszála (figyelő szál olvassa)
    ThreadCpuSnapshot helperCpu;      // egyszálas FIR / konvolver pillanatkép (ha helperModulesCpu hangideje nem nő, ezt használjuk)
    HelperModulesCpuSnapshot helperModulesCpu; // modulonkénti, szintenkénti FIR / konvolver segédszálak (K1, U5; ha bármelyik modul hangideje nő, elsőbbséget élvez)
};

/** Az ütem nem-számláló állapotjelzői (figyelő szál tölti ki a motor állapotából). */
struct TickContext {
    bool playerPlaying = false;        // a lejátszó Playing állapotban van
    bool helperFallbackActive = false; // T4 reteszelt állapot: FIR vagy konvolver IIR-tartalékon fut (J4)
    uint32_t bridgeOutRateHz = 0;      // a híd kimeneti mintavételi rátája (Hz), a T2 >= 2 ms küszöbhöz
    ExclusionFlags exclusions;         // a motorból ismert kizárások
};

/**
 * A döntési logika (2. lépés, overload_policy.hpp) másodpercenkénti bemenete.
 * Teljesen tiszta, valós idejű függés nélküli adatszerkezet; kizárólag a figyelő szál írja és olvassa.
 */
struct OverloadTickInput {
    uint64_t tickTimeMs = 0;           // az ütem monoton időbélyege (ms)
    uint64_t dtMs = 0;                 // az előző ütem óta eltelt idő (ms)
    bool playerPlaying = false;        // a lejátszó hangot ad (Playing)
    bool bridgeActive = false;         // a híd kapott bemenetet (inFrames nőtt és nem csendben áll)
    bool audibleSec = false;           // hangot adó másodperc-e: playerPlaying || bridgeActive (K7)
    SymptomDelta symptoms;             // T1–T4 tünetszámlálók különbsége az előző ütemhez képest
    uint32_t bridgeOutRateHz = 0;      // a híd kimeneti mintavételi rátája (Hz)
    bool helperFallbackActive = false; // T4 reteszelt állapot (J4)
    LoadRatios ratios;                 // CPU-idő hányadok helyenként: decoder, bridge, dsp, helper
    ExclusionFlags exclusions;         // kizárások (a sleepOrTickGap a dtMs > 2500 ms-ból is beáll)
};

/**
 * Másodpercenkénti döntési bemenet összerakása két nyers pillanatképből és a motor kizárásjelzőiből.
 *
 * - Kiszámolja a T1–T4 különbségeket és a négy hely CPU-idő hányadát (két szálas összeg + nagyobbik, K8).
 * - Ha az ütemek között > kSleepGapThresholdMs (2500 ms) telt el, beállítja a sleepOrTickGap kizárást (J3).
 * - A hangot adó másodpercet a lejátszó Playing állapotából vagy a híd növekvő inFrames számlálójából
 *   (nem csendben álló híd mellett) állapítja meg (K7).
 */
inline OverloadTickInput buildOverloadTickInput(const RtLoadRawSnapshot& prev,
                                                const RtLoadRawSnapshot& curr,
                                                const TickContext& ctx) noexcept {
    OverloadTickInput out;
    out.tickTimeMs = curr.timeMs;
    out.dtMs = counterDelta(prev.timeMs, curr.timeMs);
    out.symptoms = diffSymptoms(prev.symptoms, curr.symptoms);
    out.bridgeOutRateHz = ctx.bridgeOutRateHz;
    out.helperFallbackActive = ctx.helperFallbackActive;

    out.exclusions = ctx.exclusions;
    if (out.dtMs > kSleepGapThresholdMs) {
        out.exclusions.sleepOrTickGap = true;
    }

    out.playerPlaying = ctx.playerPlaying;
    out.bridgeActive = (out.symptoms.inFrames > 0) && !out.exclusions.bridgeSilentIdle;
    out.audibleSec = out.playerPlaying || out.bridgeActive;

    out.ratios.decoder = computeCpuRatio(prev.decoderCpu, curr.decoderCpu);
    out.ratios.bridge = computeCpuRatio(prev.bridgeCpu, curr.bridgeCpu);
    out.ratios.dsp = computeCpuRatio(prev.dspCpu, curr.dspCpu);
    if (helperAudioAdvanced(prev.helperModulesCpu, curr.helperModulesCpu)) {
        out.ratios.helper = computeCpuRatio(prev.helperModulesCpu, curr.helperModulesCpu);
    } else {
        out.ratios.helper = computeCpuRatio(prev.helperCpu, curr.helperCpu);
    }
    return out;
}

} // namespace ee_analyzer::load
