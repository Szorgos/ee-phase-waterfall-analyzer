#pragma once
/**
 * @file overload_policy.hpp
 * @brief Valódi túlterhelés: a tiszta döntési logika (2. lépés) – állapotgép, tulajdonítás, a könnyítések rangsora és
 *        a régi `loadAdvisor` mezők szabályai.
 *
 * Mit csinál:
 *   - Másodpercenként kap egy OverloadTickInput-ot (rt_load_stats.hpp) és a motor tényeit (Facts), és megmondja,
 *     melyik állapotban van a tanácsadó (`phase`), melyik rész akad (`where`), és melyik könnyítés ajánlható.
 *   - Túlterhelést csak akkor állapít meg, ha a hallható tünet (T1–T4) tartós, ÉS a tünethez tartozó szál CPU-idő
 *     hányada a saját feldolgozásunkra mutat. A CPU-hányad önmagában soha nem indít javaslatot.
 *
 * Mit NEM csinál (szándékosan):
 *   - Nincs benne óra, szál, zár, I/O, JSON és motorhívás. Az időt a hívó adja (tickTimeMs, nowMs: ugyanaz a monoton
 *     ezredmásodperces óra). A bekötés (saját 1 s-os ütem, protokollmezők, üzenetek, pillanatkép-fájl) a 3a és a 3b
 *     lépés dolga.
 *   - Nem állít át semmit: a requestApply() csak azt dönti el, hogy a kért lépés most ajánlott-e, és elindítja az
 *     `applying` állapotot. A beállítást a motor írja át, a visszaigazolást a Facts futó értékei adják.
 *
 * Szálhasználat: egyetlen szál (a motor figyelő szála) hívja minden tagfüggvényét. Nem valós idejű szálra való.
 *
 * Az időzítők egysége (terv 4.1): minden ablak és számláló MEGFIGYELT hangot adó másodpercben lép (hangot adó ütem,
 * kizárás és türelmi idő nélkül). Kivétel a „Most nem” (30 perc), az alkalmazás határideje (10 s), a sáv legrövidebb
 * megjelenése (20 s), a régi `recentUnderruns` 10 másodperce és az elévülés: ezek valós idők.
 *
 * Eltérések a tervtől és a rögzített döntések (a jelentés részletezi):
 *   - Összeg vagy nagyobbik (9.3/2): alapból a nagyobbik szál hányada dönt (ratioMax). Ha a két szál EGY magon fut
 *     (PathFacts::threadsShareCore), az összeg (ratioSum) a valódi teher, és az dönt. Ok: Linuxon az új szál örökli
 *     a létrehozó szál magkijelölését; ha a segédszálat a dedikált magra rögzített dekódoló szál hozza létre
 *     (számváltás a decodeLoop-ban), a segédszál ugyanarra a magra kerül. Ugyanez a helyzet, ha a folyamat egy
 *     magra van szorítva.
 *   - T3 (9.4 a): a hányad a `dsp` és a `helper` közül a nagyobbik, a hely azé, amelyiké nagyobb. Ha a `helper`
 *     hányad nem mérhető (valid == false), de futhat segédszál (Facts::helpersRunning), akkor az alacsony `dsp`
 *     hányadból NEM következik, hogy „más program” a hibás: az ilyen másodperc nem szavaz helyre.
 *   - A `reserve.dsp` (9.4) ugyanígy a `dsp` és a `helper` hányad közül a nagyobbikból számol: a hangszál és a
 *     segédszál közül a kisebb tartalék megy ki.
 *   - A pontosság-lépés (9.5 b) nincs a könnyítések között.
 *   - A T4 azonnali jel, de a döntés nem épít rá: a mostani zita-változattal túlterhelésből nem old ki.
 *   - A küszöbök (0,3 / 0,7 / 0,85) a terv értékei, nem az 1. lépés abszolút számaiból származnak; a mérésekből
 *     csak a megbízható SORRENDEK épültek be (FFT-DD > FFT64 > libsoxr; az FFT-motorok költsége nem függ a
 *     pontosságtól). A határok körül hiszterézis van.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

#include "rt_load_stats.hpp"

namespace ee_analyzer::load::overload {

// =================================================================================================
// 1. Nevek és alaptípusok (a protokoll szövegei az 5.1 szerint; a JSON-t a 3a építi)
// =================================================================================================

/** Az állapotgép állapota (terv 4.1, 5.1 `phase`). */
enum class Phase : uint8_t { Ok, Watch, Overload, Applying, Observe, Resolved, Snoozed };

/** Melyik rész akadozik (terv 2.4, 5.1 `where`). None: nem közölhető, a mező kimarad. */
enum class Where : uint8_t { None, Decoder, Bridge, Dsp, Helper, Io, System, Mixed };

/**
 * Könnyítő lépés azonosítója (terv 3.2, 5.1 `id`). A pontosság-lépés (`precision`) a 9.5 b döntés szerint nincs a
 * listán; a régi `step` mező `precision24` értéke (LegacyStep) ettől független, az marad.
 */
enum class StepId : uint8_t { TwoThreads, Engine, MaxRate, LiveOff, Tier, UpsampleOff, Preload };

/** Minőségi fokozat; az értékek a liveq::Tier (live_quality.hpp) értékeivel egyeznek. Custom: „Egyéni”. */
enum class Tier : int8_t { Custom = 0, Low = 1, Balanced = 2, Best = 3 };

/** A régi `loadAdvisor.step` mező értékei (load_advisor.hpp, Step). */
enum class LegacyStep : uint8_t { None, TwoThreads, Precision24, LowerTarget, UpsampleOff };

/** Esemény, amit egy ütem a motornak jelez (a 3b ebből küld hibát, illetve ír vissza pillanatképet). */
enum class Event : uint8_t {
    None,
    ApplyConfirmed,  // applying -> observe: a futó adatfolyam az új beállítást jelzi
    ApplyFailed,     // 10 s alatt nem jött visszajelzés: az állapot visszaállt; a motor hibát küld és visszaír
    Resolved,        // observe -> resolved: a figyelés alatt nem volt rossz másodperc
    StillStuttering, // observe -> overload: az átállítás után is tartós az akadozás (következő javaslat)
    SnoozeExpired,   // a „Most nem” 30 perce lejárt
};

/** A requestApply() eredménye (terv 5.2: `not_offered`, `busy`). */
enum class ApplyResult : uint8_t { Accepted, NotOffered, Busy };

inline constexpr const char* phaseName(Phase p) noexcept {
    switch (p) {
    case Phase::Watch: return "watch";
    case Phase::Overload: return "overload";
    case Phase::Applying: return "applying";
    case Phase::Observe: return "observe";
    case Phase::Resolved: return "resolved";
    case Phase::Snoozed: return "snoozed";
    default: return "ok";
    }
}

/** A `where` mező szövege; Where::None esetén üres (a mező kimarad). */
inline constexpr const char* whereName(Where w) noexcept {
    switch (w) {
    case Where::Decoder: return "decoder";
    case Where::Bridge: return "bridge";
    case Where::Dsp: return "dsp";
    case Where::Helper: return "helper";
    case Where::Io: return "io";
    case Where::System: return "system";
    case Where::Mixed: return "mixed";
    default: return "";
    }
}

inline constexpr const char* stepIdName(StepId s) noexcept {
    switch (s) {
    case StepId::TwoThreads: return "two_threads";
    case StepId::Engine: return "engine";
    case StepId::MaxRate: return "max_rate";
    case StepId::LiveOff: return "live_off";
    case StepId::Tier: return "tier";
    case StepId::UpsampleOff: return "upsample_off";
    default: return "preload";
    }
}

/** A `tier` lépés `from` / `to` szövege (5.1). Custom: üres (ilyen lépés nem készül). */
inline constexpr const char* tierName(Tier t) noexcept {
    switch (t) {
    case Tier::Low: return "low";
    case Tier::Balanced: return "balanced";
    case Tier::Best: return "best";
    default: return "";
    }
}

inline constexpr const char* legacyStepName(LegacyStep s) noexcept {
    switch (s) {
    case LegacyStep::TwoThreads: return "two_threads";
    case LegacyStep::Precision24: return "precision24";
    case LegacyStep::LowerTarget: return "lower_target";
    case LegacyStep::UpsampleOff: return "upsample_off";
    default: return "none";
    }
}

/**
 * Egy lépés JSON-ja az 5.1 szerint (`options` / `applied` eleme): {"id":…,"from"?,"to"?}. A `tier` értéke szöveg
 * (`best` / `balanced` / `low`), a többié szám; az értéket nem hordozó lépésnél csak az `id` megy ki.
 */
inline std::string stepJson(StepId id, bool hasValue, int64_t from, int64_t to) {
    std::string s = std::string("{\"id\":\"") + stepIdName(id) + "\"";
    if (hasValue) {
        if (id == StepId::Tier) {
            s += std::string(",\"from\":\"") + tierName(static_cast<Tier>(from)) + "\",\"to\":\"" +
                 tierName(static_cast<Tier>(to)) + "\"";
        } else {
            s += ",\"from\":" + std::to_string(from) + ",\"to\":" + std::to_string(to);
        }
    }
    s += "}";
    return s;
}

/** Saját feldolgozásra mutató hely-e (ilyenkor ajánlható könnyítés). */
inline constexpr bool isOwnPlace(Where w) noexcept {
    return w == Where::Decoder || w == Where::Bridge || w == Where::Dsp || w == Where::Helper || w == Where::Mixed;
}

/** A tünet helye bitenként (a `mixed` mögötti tényleges helyek; ezekhez válogat a rangsor). */
inline constexpr uint8_t kSiteDecoder = 1;
inline constexpr uint8_t kSiteBridge = 2;
inline constexpr uint8_t kSiteDsp = 4;
inline constexpr uint8_t kSiteHelper = 8;

/** Felmintavételező út bitenként (melyik úton alkalmazható egy lépés). */
inline constexpr uint8_t kPathPlayer = 1;
inline constexpr uint8_t kPathLive = 2;

/** Hatáscímkék bitenként (terv 3.2). 0 = „Nem változtat a hangon”. A feliratot a felület írja ki. */
inline constexpr uint8_t kEffectNone = 0;      // „Nem változtat a hangon”
inline constexpr uint8_t kEffectInaudible = 1; // „Mérhetetlenül kis változás”
inline constexpr uint8_t kEffectOtherRate = 2; // „Más mintavételen szól”
inline constexpr uint8_t kEffectAudible = 4;   // „Hallható lehet”
inline constexpr uint8_t kEffectChainOn = 8;   // „Bekapcsol a hangzás-lánc”

/**
 * A `two_threads` lépés címkéje: igaz esetén „Nem változtat a hangon”, hamis esetén „Mérhetetlenül kis változás”.
 *
 * Mérés (terv 9.4 c, a tulajdonos döntése 9.7): `bench_overload --only-2`, x86_64, Linux (WSL2), GCC Release. Egy
 * sztereó libsoxr-példány és két mono példány (két szálas számítás) kimenetének mintánkénti összevetése azonos
 * szűrővel: 39 beállításból 39 bitre azonos (felmintavételezés, 0-s / 25-ös / 50-es fázis, három rátapár, 24 / 28 /
 * 32 bit). A mérés csak felmintavételezést fed le; a lépés is csak felmintavételező úton kerül a listára.
 * ARM64-en (Pi) és más architektúrán nincs mérés, ott a címke a régi marad, amíg ott is meg nem mérik.
 */
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
inline constexpr bool kTwoThreadsBitExactAllPhases = true;
#else
inline constexpr bool kTwoThreadsBitExactAllPhases = false;
#endif

/** A DSP-lánc legnagyobb mintavétele (audioopt::kMaxDspRate tükre; a teszt az eredetivel veti össze). */
inline constexpr uint32_t kMaxDspRateHz = 384000;

/**
 * A célráta-korlát létrája. Mindig a 48-as család értéke megy ki, mert a korlát közös a két családra és a két útra:
 * 192 000 mellett a 44,1-es család 176 400-on szól, a 48-as 192 000-en. Egy 44,1-es korlát (176 400) a 48-as
 * család anyagát 96 000-re vágná. Mindhárom érték szerepel az audioopt::kUpsampleMaxRateChoices listában.
 */
inline constexpr std::array<uint32_t, 3> kCapLadderHz{ 384000, 192000, 96000 };

// =================================================================================================
// 2. Állandók egy helyen (terv 4.1: az élő próba hangolja őket)
// =================================================================================================

/** A döntés minden állandója. A [B] jelűek a terv becslései; az 5. lépés (élő próba) hangolja őket. */
struct Tuning {
    // Tulajdonítás (terv 2.4). A határok a terv értékei, nem mért abszolút hányadokból származnak.
    double ownRatio = 0.70;          // >= : a saját feldolgozásunk (decoder / bridge / dsp / helper)
    double otherRatio = 0.30;        // <  : nem a mi feldolgozásunk (io / system)
    double ratioHysteresis = 0.05;   // holtsáv a két határ körül: kis ingadozás nem váltja át az előző besorolást

    // Előjelzés tünet nélkül (terv 2.4, `watch`): be watchSec „meleg” másodperc után, ki ugyanennyi „hideg” után.
    double watchRatio = 0.85;        // >= : meleg másodperc
    double watchClearRatio = 0.75;   // <  : hideg másodperc; a kettő között a számláló áll (hiszterézis)
    uint32_t watchSec = 10;

    // Tartós akadozás (terv 4.1), megfigyelt hangot adó másodpercben.
    uint32_t windowSec = 30;         // az ablak hossza (legfeljebb kWindowCap)
    uint32_t minBadSec = 3;          // legalább ennyi rossz másodperc …
    uint32_t minSpreadSec = 5;       // … és az első és az utolsó között legalább ennyi másodperc
    uint32_t manyBadSec = 10;        // vagy ennyi rossz másodperc, eloszlástól függetlenül
    uint32_t exitBadSec = 1;         // a túlterhelés-állapot addig marad, amíg ennél több rossz másodperc van (hiszterézis)
    uint32_t okQuietSec = 60;        // ennyi rossz másodperc nélküli másodperc után `ok`
    uint32_t settleSec = 3;          // türelmi idő alvás / megakadás, visszavonás és beállításváltás után

    // Alkalmazás és figyelés (terv 4.1).
    uint64_t applyTimeoutMs = 10'000;   // valós idő: eddig várunk a futó adatfolyam visszajelzésére
    uint32_t observeSettleSec = 5;      // beállás az átállítás után
    uint32_t observeSec = 30;           // figyelés

    // Valós idők.
    uint64_t snoozeMs = 30ull * 60ull * 1000ull; // „Most nem” és visszavonás után
    uint64_t bannerMinMs = 20'000;      // a sáv legalább eddig látszik (nem villog)
    uint64_t legacyRecentMs = 10'000;   // a régi `recentUnderruns` ablaka
    uint64_t staleMs = 5ull * 60ull * 1000ull; // ennél régebbi rossz másodperc elévül (hosszú szünet után ne álljon régi állítás)
    uint64_t sleepGapMs = kSleepGapThresholdMs;  // két ütem között ennél több: alvás vagy megakadás (J3)

    // T2 (terv 2.2 / K3) [B]: ennyi ms hiány másodpercenként; a hosszabb ütemre arányosan nő.
    double bridgeLagMsPerSec = kBridgeLagThresholdMs;
};

// =================================================================================================
// 3. A motor tényei (a figyelő szál tölti ki a TÉNYLEGES, futó értékekből – terv 3.2)
// =================================================================================================

/** Egy felmintavételező út (beépített lejátszó vagy rendszerhang-híd) futó állapota. */
struct PathFacts {
    bool active = false;           // ezen az úton most FELmintavételezés fut (futó adatfolyam / a híd tényleges állapota); a lefelé alakítás nem számít ide
    int engine = 0;                // a futó motor: 0 libsoxr, 1 FFT64, 2 FFT-DD (engineInUse)
    int precision = 0;             // a futó pontosság bitben (precisionInUse); csak tájékoztató, lépés nem épül rá (9.5 b)
    uint32_t sourceRate = 0;       // a forrás mintavétele (Hz)
    uint32_t targetRate = 0;       // a futó célmintavétel (Hz; targetRateInUse, illetve a híd célrátája)
    int threadsInUse = 1;          // a ténylegesen használt szálak száma (1 vagy 2)
    bool stereo = true;            // két csatorna (a két szálas számítás csak sztereóra bont)
    bool threadsShareCore = false; // a főszál és a segédszál EGY magon fut (lásd a fájl elején); ilyenkor az összeg dönt
};

/** A döntéshez kellő tények. Az alapértékek óvatosak: kitöltetlenül a logika inkább nem ajánl és nem vádol. */
struct Facts {
    PathFacts player;                // beépített lejátszó (dekódoló szál + segédszál)
    PathFacts live;                  // rendszerhang-híd (munkaszál + segédszál)
    unsigned cores = 1;              // a folyamat számára használható logikai magok száma
    bool helpersRunning = true;      // futhat FIR- vagy konvolver-segédszál a láncban (ha a helper hányad nem mérhető, ebből tudjuk, hogy ismeretlen-e)
    bool dspModulesActive = true;    // van aktív modul a hangzás-láncban (a 768 -> 384 kHz lépés szűréséhez és jelöléséhez)
    uint32_t outputRate = 0;         // a hangzás-lánc tényleges mintavétele (Hz); 0: nem ismert
    Tier tier = Tier::Custom;        // a mostani fokozat; Custom: névvel nem azonosítható
    bool localFile = false;          // a szóló szám helyi fájl (nem rádió, UPnP, hálózati vevő)
    bool preloadOn = false;          // a „Következő szám átmásolása előre” már be van kapcsolva
    // Beállítások (nem futó értékek): a régi mezőkhöz és az alkalmazhatósághoz.
    bool advisorEnabled = true;      // `loadAdvisor` („Szóljon, ha akadozik”)
    bool upsampleOn = false;         // upsampleRule != Off
    bool systemAudioOn = false;      // upsampleSystemAudio
    int upsampleThreadsSetting = 0;  // upsampleThreads (0 automatikus, 1, 2) – a régi létra a beállítást nézi
    int precisionSetting = 28;       // upsamplePrecision – a régi létra a beállítást nézi
    uint32_t legacyCurrentTarget = 0; // a régi Tracker `currentTarget` értéke (Hz)
    // A visszaigazoláshoz, ha az érintett úton épp semmi nem fut (9.8 K2): a BEÍRT beállítás.
    int engineSetting = -1;          // upsampleEngine (0–2); -1: nem ismert (ilyenkor a beállítás nem igazol vissza)
    uint32_t maxRateSetting = 0;     // upsampleMaxRate (Hz); 0: nincs korlát
    bool applyBusy = false;          // a motor még dolgozik az átállításon (beállítás írása, a szám újranyitása): addig nincs visszaigazolás
    // Platformkorlát (1w, a tulajdonos K3 döntése): ajánlható-e a `live_off` és az `upsample_off` lépés. Windowson a
    // rendszerhang-híd leállítása a Windows kimenetét a virtuális kábelről a valódi eszközre teszi, ahol a hangzás-lánc
    // (EQ) csak Equalizer APO-val szól: könnyítés nem állíthatja le az EQ-t. Alapból igaz (Linuxon nincs ilyen korlát).
    bool liveOffAllowed = true;
    bool upsampleOffAllowed = true;
};

// =================================================================================================
// 4. A döntés kimenete
// =================================================================================================

/** Egy könnyítő lépés (5.1 `options` / `applied` eleme). */
struct Option {
    StepId id = StepId::Preload;
    bool hasValue = false; // van-e `from` / `to` (engine, max_rate, tier)
    int64_t from = 0;      // engine: 0–2; max_rate: a futó célráta (Hz); tier: a Tier értéke
    int64_t to = 0;        // engine: 0–2; max_rate: az új felső korlát (Hz); tier: a Tier értéke
    uint8_t effects = kEffectNone; // hatáscímkék (kEffect*); a protokollban nem megy ki
    uint8_t paths = 0;             // melyik úton alkalmazható (kPath*); a visszaigazolás ezeket nézi
};

/** Rögzített méretű lépéslista (nincs foglalás). Az első elem az ajánlott. */
struct OptionList {
    std::array<Option, 8> items{};
    uint8_t count = 0;

    constexpr bool empty() const noexcept { return count == 0; }
    constexpr size_t size() const noexcept { return count; }
    constexpr const Option& operator[](size_t i) const noexcept { return items[i]; }
    constexpr void push(const Option& o) noexcept {
        if (count < items.size()) items[count++] = o;
    }
    /** Az adott azonosítójú lépés, vagy nullptr. */
    constexpr const Option* find(StepId id) const noexcept {
        for (size_t i = 0; i < count; ++i) {
            if (items[i].id == id) return &items[i];
        }
        return nullptr;
    }
};

/** Egy hely mért tartaléka (5.1 `reserve`); valid == false: a szál nem dolgozott, az almező kimarad. */
struct ReserveValue {
    bool valid = false;
    double value = 0.0; // 0–1
};

/** A régi `loadAdvisor` mezők új szabály szerinti értékei (terv 5.3). */
struct LegacyFields {
    uint32_t recentUnderruns = 0;       // rossz másodpercek az utolsó 10 (valós) másodpercben, minden tünetből
    bool warn = false;                  // loadAdvisor be ÉS phase == overload ÉS where != io ÉS recentUnderruns > 0
    LegacyStep step = LegacyStep::None; // a mai advise() létra, a hely szerint szűrve
};

/** Egy ütem eredménye. */
struct Decision {
    Phase phase = Phase::Ok;
    Where where = Where::None;     // 5.1: watch / overload / applying / observe állapotban; None: kimarad
    uint8_t sites = 0;             // a tünet tényleges helyei (kSite*); `mixed` mögött ezekhez válogat a rangsor
    uint32_t badSec30 = 0;         // rossz másodpercek az utolsó 30 megfigyelt hangot adó másodpercben
    bool sustained = false;        // a tartós akadozás feltétele teljesül (io / system helynél is: ott tájékoztató sáv jár)
    bool prewarn = false;          // előjelzés tünet nélkül („Kevés a tartalék”)
    bool helperFallbackActive = false; // T4 reteszelt állapot (J4): a kártya tartósan jelzi
    bool preloadHint = false;      // io hely, helyi fájl, a betöltés nincs bekapcsolva: a „Következő szám átmásolása előre” felajánlható
    ReserveValue reserveDecoder;   // 5.1 `reserve.decoder`
    ReserveValue reserveBridge;    // 5.1 `reserve.bridge`
    ReserveValue reserveDsp;       // 5.1 `reserve.dsp`
    OptionList options;            // phase == overload mellett töltött; `watch` mellett csak a `preload` lépés (preloadHint)
    uint32_t observeSecLeft = 0;   // csak phase == observe mellett: hátralévő beállás + figyelés
    Event event = Event::None;     // ebben az ütemben történt átmenet
    LegacyFields legacy;           // a régi mezők
};

// =================================================================================================
// 5. Tiszta segédfüggvények (a tesztek közvetlenül is hívják)
// =================================================================================================

/** Egy hányad a döntéshez: érvényes-e, és mennyi. */
struct RatioValue {
    bool valid = false;
    double value = 0.0;
};

/**
 * A döntés hányada egy szálpárra: külön magon a nagyobbik szálé (9.3/2), egy magon az összeg (a valódi teher).
 * Érvénytelen vagy nem véges bemenetre valid == false.
 */
inline RatioValue effectiveRatio(const ThreadLoadRatio& r, bool threadsShareCore) noexcept {
    if (!r.valid) return {};
    const double v = threadsShareCore ? r.ratioSum : r.ratioMax;
    if (!std::isfinite(v) || v < 0.0) return {};
    return { true, v };
}

/** Mintavétel átszámítása a 48-as család megfelelőjére (352 800 -> 384 000); más érték változatlan. */
inline constexpr uint32_t rateAs48Family(uint32_t rateHz) noexcept {
    return (rateHz != 0 && rateHz % 44100u == 0) ? rateHz / 441u * 480u : rateHz;
}

/**
 * A következő, kisebb célráta-korlát a futó célrátához (Hz), vagy 0, ha nincs.
 * A korlát mindig a létra (kCapLadderHz) eleme, és a mostani célnál ténylegesen kisebb rátát ad.
 */
inline constexpr uint32_t nextLowerCap(uint32_t targetRateHz) noexcept {
    const uint32_t t48 = rateAs48Family(targetRateHz);
    for (const uint32_t cap : kCapLadderHz) {
        if (cap < t48) return cap;
    }
    return 0;
}

/**
 * A régi `step` mező (terv 5.3): a mai advise() létra változatlanul, ha a hely decoder, bridge vagy mixed;
 * dsp helynél csak `lower_target`, ha a cél > 192 kHz; helper, system és io helynél `none`.
 * A régi kód szerint figyelmeztetés nélkül és kikapcsolt felmintavételezésnél `none`.
 */
inline constexpr LegacyStep legacyStepFor(Where where, bool warn, const Facts& f) noexcept {
    if (!warn || !f.upsampleOn) return LegacyStep::None;
    if (where == Where::Decoder || where == Where::Bridge || where == Where::Mixed) {
        if (f.cores >= 4 && f.upsampleThreadsSetting != 2) return LegacyStep::TwoThreads;
        if (f.precisionSetting > 24) return LegacyStep::Precision24;
        if (f.legacyCurrentTarget > 192000) return LegacyStep::LowerTarget;
        return f.upsampleOffAllowed ? LegacyStep::UpsampleOff : LegacyStep::None;
    }
    if (where == Where::Dsp) {
        return f.legacyCurrentTarget > 192000 ? LegacyStep::LowerTarget : LegacyStep::None;
    }
    return LegacyStep::None;
}

/**
 * A könnyítések rangsora (terv 3.2) a tünet helyeihez (`sites`, kSite*) a futó értékekből.
 * Csak az alkalmazható és az adott helyen segítő lépés kerül a listára; az első az ajánlott.
 *
 * Sorrend: two_threads -> engine -> max_rate (384 kHz-en belül) -> live_off ->
 *          max_rate (705,6 / 768 -> 384 kHz) -> tier -> upsample_off.
 * A pontosság-lépés (`precision`) a 9.5 b döntés szerint nincs a listán.
 *
 * A mérésekből (1. lépés) beépített sorrendi tények:
 *   - a motorok költsége FFT-DD > FFT64 > libsoxr: az `engine` lépés mindig eggyel olcsóbbra vált;
 *   - a 768 -> 384 kHz bekapcsolja a hangzás-láncot, aminek a terhe a hangszálra kerül: aktív modulok mellett
 *     csak FFT-DD motornál ajánlható, és akkor sem, ha a hangszál (dsp / helper) is a tünet helye;
 *   - a `tier` ma nem csökkenti a felmintavételező terhét (M4): csak dsp és helper helyre ajánlott.
 */
inline OptionList buildOptions(uint8_t sites, const Facts& f) noexcept {
    OptionList out;
    constexpr uint8_t kChainSites = kSiteDsp | kSiteHelper;

    // Az átalakítást könnyítő lépések útja: a dekódoló a lejátszóé, a híd a rendszerhangé.
    const bool convPlayer = f.player.active && (sites & kSiteDecoder) != 0;
    const bool convLive = f.live.active && (sites & kSiteBridge) != 0;
    // A kimeneti rátát csökkentő lépések útja: a hangszál (dsp / helper) mindkét futó úton érintett.
    const bool ratePlayer = f.player.active && (sites & (kSiteDecoder | kChainSites)) != 0;
    const bool rateLive = f.live.active && (sites & (kSiteBridge | kChainSites)) != 0;

    // 1. Két szál: libsoxr, sztereó, legalább 4 mag, és a TÉNYLEGES szálszám 1 (K8).
    {
        const auto fits = [&](const PathFacts& p) {
            return p.engine == 0 && p.stereo && p.threadsInUse == 1;
        };
        uint8_t paths = 0;
        if (f.cores >= 4) {
            if (convPlayer && fits(f.player)) paths |= kPathPlayer;
            if (convLive && fits(f.live)) paths |= kPathLive;
        }
        if (paths != 0) {
            Option o;
            o.id = StepId::TwoThreads;
            o.effects = kTwoThreadsBitExactAllPhases ? kEffectNone : kEffectInaudible;
            o.paths = paths;
            out.push(o);
        }
    }

    // 2. Motor: eggyel olcsóbbra (FFT-DD -> FFT64 -> libsoxr), ha a futó motor nem libsoxr.
    {
        uint8_t paths = 0;
        int from = 0;
        if (convPlayer && f.player.engine > 0 && f.player.engine <= 2) {
            paths |= kPathPlayer;
            from = f.player.engine;
        }
        if (convLive && f.live.engine > 0 && f.live.engine <= 2) {
            if (paths == 0) {
                from = f.live.engine;
                paths |= kPathLive;
            } else if (f.live.engine == from) {
                paths |= kPathLive;
            }
        }
        if (paths != 0) {
            Option o;
            o.id = StepId::Engine;
            o.hasValue = true;
            o.from = from;
            o.to = from - 1;
            o.effects = kEffectInaudible;
            o.paths = paths;
            out.push(o);
        }
    }

    // (A pontosság-lépés a 9.5 b döntés szerint kimaradt.)

    // 4. és 6. Célráta-korlát. A legnagyobb futó célhoz igazodik (a korlát közös a két útra).
    Option highRate;       // a 705,6 / 768 -> 384 kHz változat: a felmintavételezési lépések végére kerül
    bool hasHighRate = false;
    {
        const PathFacts* ref = nullptr;
        uint8_t refPath = 0;
        const auto consider = [&](const PathFacts& p, bool relevant, uint8_t bit) {
            if (!relevant || p.targetRate <= p.sourceRate) return;
            if (ref == nullptr || p.targetRate > ref->targetRate) {
                ref = &p;
                refPath = bit;
            }
        };
        consider(f.player, ratePlayer, kPathPlayer);
        consider(f.live, rateLive, kPathLive);
        if (ref != nullptr) {
            const uint32_t cap = nextLowerCap(ref->targetRate);
            // Soha nem a forrás alá, és nem is a forrásra: az már a felmintavételezés kikapcsolása volna.
            const bool keepsUpsampling =
                cap != 0 && static_cast<uint64_t>(rateAs48Family(ref->sourceRate)) * 2u <= cap;
            if (keepsUpsampling) {
                // A másik út is érintett, ha ott is a korlát fölötti cél fut (a korlát közös).
                const auto alsoCut = [&](const PathFacts& p, bool relevant) {
                    return relevant && p.targetRate > p.sourceRate && rateAs48Family(p.targetRate) > cap;
                };
                uint8_t paths = refPath;
                if (alsoCut(f.player, ratePlayer)) paths |= kPathPlayer;
                if (alsoCut(f.live, rateLive)) paths |= kPathLive;
                Option o;
                o.id = StepId::MaxRate;
                o.hasValue = true;
                o.from = ref->targetRate;
                o.to = cap;
                o.paths = paths;
                if (ref->targetRate > kMaxDspRateHz) {
                    // 6. sor: csak az átalakítás helyén segít; a lánc bekapcsol (9.2 b, 9.4 c).
                    const bool convRef = (refPath == kPathPlayer) ? convPlayer : convLive;
                    const bool chainSafe = !f.dspModulesActive || (ref->engine == 2 && (sites & kChainSites) == 0);
                    if (convRef && chainSafe) {
                        o.effects = static_cast<uint8_t>(kEffectOtherRate | kEffectAudible |
                                                         (f.dspModulesActive ? kEffectChainOn : kEffectNone));
                        highRate = o;
                        hasHighRate = true;
                    }
                } else {
                    o.effects = kEffectOtherRate;
                    out.push(o);
                }
            }
        }
    }

    // 5. A rendszerhang felmintavételezése ki: a hídnak és az élő úton a hangszálnak segít.
    if (f.liveOffAllowed && f.systemAudioOn && f.live.active && (sites & (kSiteBridge | kChainSites)) != 0) {
        Option o;
        o.id = StepId::LiveOff;
        o.effects = kEffectOtherRate;
        o.paths = kPathLive;
        out.push(o);
    }

    // 6. 705,6 / 768 -> 384 kHz (jelöléssel, a felmintavételezési lépések végén).
    if (hasHighRate) out.push(highRate);

    // 7. Fokozat lejjebb: csak a hangszálnak (dsp / helper), névvel azonosítható fokozatnál, 384 kHz-ig (K2, K4, K6).
    if ((sites & kChainSites) != 0 && (f.tier == Tier::Best || f.tier == Tier::Balanced) && f.outputRate != 0 &&
        f.outputRate <= kMaxDspRateHz) {
        Option o;
        o.id = StepId::Tier;
        o.hasValue = true;
        o.from = static_cast<int64_t>(f.tier);
        o.to = static_cast<int64_t>(f.tier) - 1;
        o.effects = kEffectAudible;
        out.push(o);
    }

    // 8. Felmintavételezés ki.
    if (f.upsampleOffAllowed && f.upsampleOn && (convPlayer || convLive)) {
        Option o;
        o.id = StepId::UpsampleOff;
        o.effects = kEffectOtherRate;
        o.paths = static_cast<uint8_t>((convPlayer ? kPathPlayer : 0) | (convLive ? kPathLive : 0));
        out.push(o);
    }
    return out;
}

/**
 * Hat-e már a lépés: a FUTÓ adatfolyam (lejátszó) vagy a híd az új beállítást jelzi-e (terv 4.2 / 3.).
 * Az értéket állító lépéseknél egyik futó érintett út sem mutathatja a régi értéket.
 *
 * Ha az érintett utak egyikén sem fut átalakítás (megállított lejátszó, nincs forrás a hídon), a BEÍRT beállítás a
 * visszaigazolás (9.8 K2): a könnyítés a következő indítástól hat, a figyelés pedig csak szóló hangnál lép. Az
 * újranyitás pillanatát (amikor átmenetileg semmi nem fut) a hívó a Facts::applyBusy jelzővel zárja ki.
 */
inline bool optionInEffect(const Option& o, const Facts& f) noexcept {
    const bool onPlayer = (o.paths & kPathPlayer) != 0 && f.player.active;
    const bool onLive = (o.paths & kPathLive) != 0 && f.live.active;
    const auto all = [&](const auto& pred, bool settingWritten) {
        if (!onPlayer && !onLive) return settingWritten;
        return (!onPlayer || pred(f.player)) && (!onLive || pred(f.live));
    };
    switch (o.id) {
    case StepId::TwoThreads:
        return all([](const PathFacts& p) { return p.threadsInUse == 2; }, f.upsampleThreadsSetting == 2);
    case StepId::Engine:
        return all([&](const PathFacts& p) { return p.engine == o.to; }, static_cast<int64_t>(f.engineSetting) == o.to);
    case StepId::MaxRate:
        return all([&](const PathFacts& p) { return static_cast<int64_t>(rateAs48Family(p.targetRate)) <= o.to; },
                   f.maxRateSetting != 0 && static_cast<int64_t>(rateAs48Family(f.maxRateSetting)) <= o.to);
    case StepId::LiveOff:
        return !f.live.active && !f.systemAudioOn;
    case StepId::Tier:
        return static_cast<int64_t>(f.tier) == o.to;
    case StepId::UpsampleOff:
        return !f.player.active && !f.live.active && !f.upsampleOn;
    default:
        return false; // preload: nincs alkalmazási állapota (requestApply azonnal elfogadja)
    }
}

// =================================================================================================
// 6. Az állapotgép
// =================================================================================================

/** Az ablak legnagyobb hossza másodpercben (a Tuning::windowSec felső korlátja). */
inline constexpr size_t kWindowCap = 64;

/**
 * A túlterhelés-tanácsadó állapotgépe (terv 4.1).
 *
 * Használat (a figyelő szálon):
 *   - tick(): másodpercenként, akkor is, ha nem szól hang (a valós idős határidők ebből lépnek);
 *   - requestApply(): a `load_advisor_apply` üzenetre; Accepted után a motor átállít, a visszaigazolást a tick()
 *     olvassa ki a Facts futó értékeiből;
 *   - notifyUndo(), snooze(), dismiss(): a megfelelő üzenetekre;
 *   - notifyLoadSettingsChanged(): ha KÍVÜLRŐL változik terhelést érintő beállítás (a felmintavételezés mezői, a
 *     fokozat, a kimeneti eszköz, a rátamód, a konvolver-IR). A tanácsadó saját átállítására nem kell hívni.
 */
class OverloadPolicy {
public:
    explicit OverloadPolicy(const Tuning& tuning = Tuning{}) noexcept : t_(sanitized(tuning)) {}

    /** Egy ütem feldolgozása. A visszaadott hivatkozás a következő hívásig érvényes. */
    const Decision& tick(const OverloadTickInput& in, const Facts& f) noexcept {
        const uint64_t now = in.tickTimeMs;
        Event ev = Event::None;

        // Valós idős határidő: a „Most nem” lejárata.
        if (phase_ == Phase::Snoozed && counterDelta(snoozeStartMs_, now) >= t_.snoozeMs) {
            phase_ = Phase::Ok;
            ev = Event::SnoozeExpired;
        }

        // Alvás vagy megakadás (J3): az ablak elvész, türelmi idő indul.
        const bool gap = in.exclusions.sleepOrTickGap || in.dtMs > t_.sleepGapMs;
        if (gap) {
            forgetMeasurements();
            graceLeft_ = t_.settleSec;
        }

        // Megfigyelt másodperc: hangot adó ütem, kizárás és türelmi idő nélkül. Csak ezek léptetik az ablakokat.
        bool observed = false;
        if (in.audibleSec && !gap && phase_ != Phase::Applying) {
            if (graceLeft_ > 0) {
                --graceLeft_;
            } else {
                observed = !in.exclusions.settling && !in.exclusions.outputNotOurs;
            }
        }

        dropStale(now);
        if (observed) {
            const SecRecord rec = classify(in, f, now);
            pushRecord(rec);
            if (rec.bad) {
                cleanRun_ = 0;
            } else if (cleanRun_ < UINT32_MAX) {
                ++cleanRun_;
            }
            updatePrewarn(in, f);
            if (phase_ == Phase::Observe) {
                if (rec.bad) ++observeBad_;
                if (observeLeft_ > 0) --observeLeft_;
            }
        }

        // Alkalmazás: visszajelzés vagy határidő (valós idő; hang nélkül is lép).
        if (phase_ == Phase::Applying) {
            if (!f.applyBusy && optionInEffect(pending_, f)) {
                forgetMeasurements();       // a figyelés csak az új beállítás másodperceit lássa
                graceLeft_ = t_.observeSettleSec;
                observeLeft_ = t_.observeSec;
                observeBad_ = 0;
                phase_ = Phase::Observe;
                ev = Event::ApplyConfirmed;
            } else if (counterDelta(applyStartMs_, now) >= t_.applyTimeoutMs) {
                win_ = savedWin_;           // az állapot visszaáll: a javaslat újra látszik
                winCount_ = savedCount_;
                phase_ = Phase::Overload;
                overloadSinceMs_ = now;
                ev = Event::ApplyFailed;
            }
        }

        const Summary s = summarize();
        // Ha az ablakban már nincs rossz másodperc, a hiszterézis is tiszta lappal indul (régi besorolás ne húzzon).
        if (s.bad == 0) bands_ = { Band::None, Band::None, Band::None };
        const bool own = isOwnPlace(s.where);
        const bool sustained =
            (s.bad >= t_.minBadSec && s.spread >= t_.minSpreadSec) || s.bad >= t_.manyBadSec || s.hasT4;
        const bool prewarn = prewarnOn_[0] || prewarnOn_[1] || prewarnOn_[2];

        switch (phase_) {
        case Phase::Applying:
        case Phase::Snoozed:
            break;
        case Phase::Observe:
            if (sustained && own) {
                enterOverload(s, now);
                ev = Event::StillStuttering;
            } else if (observeLeft_ == 0 && graceLeft_ == 0) {
                if (observeBad_ == 0) {
                    phase_ = Phase::Resolved;
                    cleanRun_ = 0; // a „nincs kimaradás” sáv innen számítva 60 tiszta másodpercig (vagy bezárásig) marad
                    ev = Event::Resolved;
                } else {
                    phase_ = Phase::Watch;
                }
            }
            break;
        case Phase::Resolved:
            if (s.bad > 0) {
                phase_ = Phase::Watch;
                monitor(s, own, sustained, prewarn, now);
            } else if (cleanRun_ >= t_.okQuietSec) {
                phase_ = Phase::Ok;
            }
            break;
        default:
            monitor(s, own, sustained, prewarn, now);
            break;
        }

        // Az eredmény összeállítása.
        Decision d;
        d.phase = phase_;
        d.event = ev;
        d.badSec30 = s.bad;
        d.sustained = sustained;
        d.prewarn = prewarn;
        d.helperFallbackActive = in.helperFallbackActive;
        switch (phase_) {
        case Phase::Overload:
            d.where = stickyWhere_;
            d.sites = stickySites_;
            d.options = buildOptions(stickySites_, f);
            break;
        case Phase::Watch:
            if (s.where != Where::None) {
                d.where = s.where;
                d.sites = s.sites;
            } else {
                d.where = prewarnWhere();
            }
            break;
        case Phase::Applying:
            d.where = pendingWhere_;
            d.sites = stickySites_;
            break;
        case Phase::Observe:
            d.where = pendingWhere_;
            d.sites = stickySites_;
            d.observeSecLeft = graceLeft_ + observeLeft_;
            break;
        default:
            break;
        }
        d.preloadHint = phase_ == Phase::Watch && d.where == Where::Io && sustained && f.localFile && !f.preloadOn;
        // 9.8 K3: tartós `io` akadozásnál (helyi fájl) a javaslatlista egyetlen eleme a „Következő szám átmásolása előre”.
        // Az `io` hely soha nem lesz `overload`, ezért ez az egy lépés `watch` mellett megy ki.
        if (d.preloadHint) {
            Option o;
            o.id = StepId::Preload;
            d.options.push(o);
        }

        const RatioValue rd = effectiveRatio(in.ratios.decoder, f.player.threadsShareCore);
        const RatioValue rb = effectiveRatio(in.ratios.bridge, f.live.threadsShareCore);
        // reserve.dsp (9.4): a hangszál és a segédszál közül a nagyobbik hányad, vagyis a kisebb tartalék
        const RatioValue rsDsp = effectiveRatio(in.ratios.dsp, false);
        const RatioValue rsHelper = effectiveRatio(in.ratios.helper, false);
        RatioValue rs = rsDsp;
        if (rsHelper.valid && (!rs.valid || rsHelper.value > rs.value)) rs = rsHelper;
        if (rd.valid) d.reserveDecoder = { true, reserveFromRatio(rd.value) };
        if (rb.valid) d.reserveBridge = { true, reserveFromRatio(rb.value) };
        if (rs.valid) d.reserveDsp = { true, reserveFromRatio(rs.value) };

        d.legacy.recentUnderruns = recentBad(now);
        d.legacy.warn = f.advisorEnabled && phase_ == Phase::Overload && d.where != Where::Io &&
                        d.legacy.recentUnderruns > 0;
        d.legacy.step = legacyStepFor(d.where, d.legacy.warn, f);

        last_ = d;
        return last_;
    }

    /**
     * A `load_advisor_apply` kérés elbírálása (terv 5.2): a lépés MOST is szerepel-e a javaslatok között ugyanezzel
     * a `to` értékkel. Accepted után az állapot `applying`, az ablak törlődik, és indul a 10 s-os határidő.
     * Az értéket nem hordozó lépéseknél (two_threads, live_off, upsample_off) a `to` nem számít.
     *
     * A `preload` lépés (9.8 K3) kivétel: `watch` + `io` mellett szerepel a listán, a következő számtól hat, és nincs
     * `applying` / `observe` állapota. Accepted után az állapot nem változik, a lépés lekerül a listáról (a következő
     * ütem a bekapcsolt betöltést már a Facts::preloadOn mezőből látja). A hívó a pendingOption() helyett az
     * azonosítóból tudja, hogy nincs mit visszaigazolni.
     */
    ApplyResult requestApply(StepId id, int64_t to, uint64_t nowMs) noexcept {
        if (phase_ == Phase::Applying) return ApplyResult::Busy;
        if (id == StepId::Preload) {
            if (!last_.preloadHint || last_.options.find(StepId::Preload) == nullptr) return ApplyResult::NotOffered;
            last_.preloadHint = false;
            last_.options = OptionList{};
            return ApplyResult::Accepted;
        }
        if (phase_ != Phase::Overload) return ApplyResult::NotOffered;
        for (size_t i = 0; i < last_.options.size(); ++i) {
            const Option& o = last_.options[i];
            if (o.id != id || (o.hasValue && o.to != to)) continue;
            pending_ = o;
            pendingWhere_ = stickyWhere_;
            savedWin_ = win_;
            savedCount_ = winCount_;
            forgetMeasurements();
            phase_ = Phase::Applying;
            applyStartMs_ = nowMs;
            syncLast();
            return ApplyResult::Accepted;
        }
        return ApplyResult::NotOffered;
    }

    /** Visszavonás történt (terv 4.2 / 5.): minden visszavonás után `snoozed`, különben hurok lenne (K7). */
    void notifyUndo(uint64_t nowMs) noexcept {
        forgetMeasurements();
        graceLeft_ = t_.settleSec;
        phase_ = Phase::Snoozed;
        snoozeStartMs_ = nowMs;
        syncLast();
    }

    /** „Most nem”: 30 percig vagy terhelést érintő beállításváltásig nincs sáv. Alkalmazás közben nem fogadja el. */
    bool snooze(uint64_t nowMs) noexcept {
        if (phase_ == Phase::Applying) return false;
        phase_ = Phase::Snoozed;
        snoozeStartMs_ = nowMs;
        syncLast();
        return true;
    }

    /** A „nincs kimaradás” sáv bezárása. */
    void dismiss() noexcept {
        if (phase_ != Phase::Resolved) return;
        phase_ = Phase::Ok;
        syncLast();
    }

    /**
     * A `load_advisor_snooze` üzenet (9.8 K1): `resolved` állapotban a sáv bezárása (-> `ok`, 30 perces némítás
     * nélkül), minden más állapotban „Most nem”. Alkalmazás közben nem fogadja el (hamis).
     */
    bool snoozeOrDismiss(uint64_t nowMs) noexcept {
        if (phase_ == Phase::Resolved) {
            dismiss();
            return true;
        }
        return snooze(nowMs);
    }

    /**
     * Az alkalmazás megszakítása a motor oldaláról (a beállítás írása nem sikerült): az állapot úgy áll vissza, mint
     * a határidő lejártakor (a javaslat újra látszik), esemény nélkül. Csak `applying` állapotban hat.
     */
    void abortApply(uint64_t nowMs) noexcept {
        if (phase_ != Phase::Applying) return;
        win_ = savedWin_;
        winCount_ = savedCount_;
        phase_ = Phase::Overload;
        overloadSinceMs_ = nowMs;
        syncLast();
        last_.where = stickyWhere_;
        last_.sites = stickySites_;
    }

    /**
     * Kívülről változott egy terhelést érintő beállítás: a korábbi mérés már nem erre a beállításra vonatkozik.
     * Az ablak törlődik, türelmi idő indul, a „Most nem” feloldódik, a futó alkalmazás vagy figyelés megszakad.
     */
    void notifyLoadSettingsChanged() noexcept {
        forgetMeasurements();
        graceLeft_ = t_.settleSec;
        cleanRun_ = 0;
        phase_ = Phase::Ok;
        syncLast();
    }

    Phase phase() const noexcept { return phase_; }
    const Decision& last() const noexcept { return last_; }
    const Tuning& tuning() const noexcept { return t_; }
    /** Az alkalmazás alatt álló (vagy legutóbb alkalmazott) lépés; a 3b ebből tudja, mit kell visszaigazolni. */
    const Option& pendingOption() const noexcept { return pending_; }

private:
    /** Egy szavazat: a tünet besorolása és a tényleges helye. */
    struct Vote {
        Where where = Where::None;
        uint8_t site = 0;
    };

    /** Egy megfigyelt hangot adó másodperc. */
    struct SecRecord {
        uint64_t timeMs = 0;         // az ütem ideje (az elévüléshez és a régi `recentUnderruns` mezőhöz)
        bool bad = false;            // volt-e tünet
        bool t4 = false;             // volt-e segédszál-leállás
        std::array<Vote, 4> votes{}; // T1, T2, T3, T4 szavazata (None: nincs tünet, vagy nem tulajdonítható)
    };

    /** Az ablak összegzése. */
    struct Summary {
        uint32_t bad = 0;    // rossz másodpercek száma
        uint32_t spread = 0; // az első és az utolsó rossz másodperc távolsága (másodperc)
        bool hasT4 = false;
        Where where = Where::None;
        uint8_t sites = 0;
    };

    /** A hányad sávja a tulajdonításhoz. */
    enum class Band : uint8_t { None, Low, Mid, High };

    static Tuning sanitized(Tuning t) noexcept {
        t.windowSec = std::clamp<uint32_t>(t.windowSec, 1, static_cast<uint32_t>(kWindowCap));
        t.minBadSec = std::max<uint32_t>(t.minBadSec, 1);
        t.manyBadSec = std::max<uint32_t>(t.manyBadSec, t.minBadSec);
        t.exitBadSec = std::min<uint32_t>(t.exitBadSec, t.minBadSec - 1); // kilépés mindig a belépés alatt
        t.watchSec = std::max<uint32_t>(t.watchSec, 1);
        if (!(t.otherRatio < t.ownRatio)) {
            t.otherRatio = 0.30;
            t.ownRatio = 0.70;
        }
        // A holtsáv nem érhet össze a két határ között.
        t.ratioHysteresis = std::clamp(t.ratioHysteresis, 0.0, (t.ownRatio - t.otherRatio) / 2.0);
        if (!(t.watchClearRatio <= t.watchRatio)) t.watchClearRatio = t.watchRatio;
        return t;
    }

    /** Mindent elfelejt, ami mérésből származik (ablak, hiszterézis, előjelzés). Az állapotot nem bántja. */
    void forgetMeasurements() noexcept {
        winCount_ = 0;
        bands_ = { Band::None, Band::None, Band::None };
        hot_ = { 0, 0, 0 };
        prewarnOn_ = { false, false, false };
    }

    void pushRecord(const SecRecord& r) noexcept {
        if (winCount_ == t_.windowSec) {
            std::move(win_.begin() + 1, win_.begin() + static_cast<std::ptrdiff_t>(winCount_), win_.begin());
            --winCount_;
        }
        win_[winCount_++] = r;
    }

    /** A staleMs-nél régebbi másodpercek kiesnek: hosszú szünet után régi akadozásról nem állítunk semmit. */
    void dropStale(uint64_t now) noexcept {
        size_t drop = 0;
        while (drop < winCount_ && now >= win_[drop].timeMs && now - win_[drop].timeMs > t_.staleMs) ++drop;
        if (drop == 0) return;
        std::move(win_.begin() + static_cast<std::ptrdiff_t>(drop), win_.begin() + static_cast<std::ptrdiff_t>(winCount_),
                  win_.begin());
        winCount_ -= static_cast<uint32_t>(drop);
    }

    /** Hányad besorolása hiszterézissel: az előző sávot kis határátlépés nem váltja át. */
    Band bandOf(double ratio, Band& last) const noexcept {
        Band b = ratio >= t_.ownRatio ? Band::High : ratio >= t_.otherRatio ? Band::Mid : Band::Low;
        const double h = t_.ratioHysteresis;
        if (last != Band::None && b != last) {
            if (last == Band::High && ratio >= t_.ownRatio - h) b = Band::High;
            else if (last == Band::Low && ratio < t_.otherRatio + h) b = Band::Low;
            else if (last == Band::Mid && ratio >= t_.otherRatio - h && ratio < t_.ownRatio + h) b = Band::Mid;
        }
        last = b;
        return b;
    }

    /** Egy megfigyelt másodperc tüneteinek felvétele és tulajdonítása (terv 2.2, 2.4). */
    SecRecord classify(const OverloadTickInput& in, const Facts& f, uint64_t now) noexcept {
        SecRecord rec;
        rec.timeMs = now;

        // T2 küszöb: ms / s, a hosszabb ütemre arányosan (egy ütem 2,5 s-ig nyúlhat).
        const double lagThresholdMs = t_.bridgeLagMsPerSec * std::max(1.0, static_cast<double>(in.dtMs) / 1000.0);
        const bool t1 = in.playerPlaying && in.symptoms.hasT1();
        const bool t2 = in.bridgeActive && in.symptoms.hasT2(in.bridgeOutRateHz, lagThresholdMs);
        const bool t3 = in.symptoms.hasT3();
        const bool t4 = in.symptoms.hasT4();
        rec.bad = t1 || t2 || t3 || t4;
        rec.t4 = t4;

        if (t1) {
            // T1: a dekódoló (és segédszála) hányada. Érvénytelen hányadnál a másodperc nem szavaz.
            const RatioValue r = effectiveRatio(in.ratios.decoder, f.player.threadsShareCore);
            if (r.valid) {
                switch (bandOf(r.value, bands_[0])) {
                case Band::High: rec.votes[0] = { Where::Decoder, kSiteDecoder }; break;
                case Band::Mid: rec.votes[0] = { Where::Mixed, kSiteDecoder }; break;
                default: rec.votes[0] = { Where::Io, 0 }; break;
                }
            }
        }
        if (t2) {
            const RatioValue r = effectiveRatio(in.ratios.bridge, f.live.threadsShareCore);
            if (r.valid) {
                switch (bandOf(r.value, bands_[1])) {
                case Band::High: rec.votes[1] = { Where::Bridge, kSiteBridge }; break;
                case Band::Mid: rec.votes[1] = { Where::Mixed, kSiteBridge }; break;
                default: rec.votes[1] = { Where::System, 0 }; break;
                }
            }
        }
        if (t3) {
            // T3 (9.4 a): a dsp és a helper közül a nagyobbik hányad dönt, a hely azé, amelyiké nagyobb.
            const RatioValue rd = effectiveRatio(in.ratios.dsp, false);
            const RatioValue rh = effectiveRatio(in.ratios.helper, false);
            if (rd.valid || rh.valid) {
                const bool helperWins = rh.valid && (!rd.valid || rh.value > rd.value);
                const double ratio = helperWins ? rh.value : rd.value;
                const uint8_t site = helperWins ? kSiteHelper : kSiteDsp;
                switch (bandOf(ratio, bands_[2])) {
                case Band::High: rec.votes[2] = { helperWins ? Where::Helper : Where::Dsp, site }; break;
                case Band::Mid: rec.votes[2] = { Where::Mixed, site }; break;
                default:
                    // Ha a segédszál terhe nem mérhető, de futhat segédszál, az alacsony dsp hányad nem bizonyítja,
                    // hogy más program a hibás (a túlterhelt zita a hangszálat VÁRAKOZTATJA, ami nem CPU-idő).
                    if (rh.valid || !f.helpersRunning) rec.votes[2] = { Where::System, 0 };
                    break;
                }
            }
        }
        if (t4) rec.votes[3] = { Where::Helper, kSiteHelper }; // hányadtól függetlenül
        return rec;
    }

    /** Előjelzés tünet nélkül (terv 2.4, 9.3/1): dekódoló, híd és segédszál; integráló számláló hiszterézissel. */
    void updatePrewarn(const OverloadTickInput& in, const Facts& f) noexcept {
        const std::array<RatioValue, 3> r{
            effectiveRatio(in.ratios.decoder, f.player.threadsShareCore),
            effectiveRatio(in.ratios.bridge, f.live.threadsShareCore),
            effectiveRatio(in.ratios.helper, false),
        };
        for (size_t i = 0; i < r.size(); ++i) {
            if (!r[i].valid) continue; // a szál nem dolgozott: a számláló áll
            if (r[i].value >= t_.watchRatio) {
                if (hot_[i] < t_.watchSec) ++hot_[i];
            } else if (r[i].value < t_.watchClearRatio) {
                if (hot_[i] > 0) --hot_[i];
            }
            if (hot_[i] >= t_.watchSec) prewarnOn_[i] = true;
            else if (hot_[i] == 0) prewarnOn_[i] = false;
        }
    }

    Where prewarnWhere() const noexcept {
        constexpr std::array<Where, 3> kPlaces{ Where::Decoder, Where::Bridge, Where::Helper };
        Where w = Where::None;
        for (size_t i = 0; i < kPlaces.size(); ++i) {
            if (!prewarnOn_[i]) continue;
            w = (w == Where::None) ? kPlaces[i] : Where::Mixed;
        }
        return w;
    }

    /** Az ablak összegzése: rossz másodpercek, eloszlás, és a leggyakoribb hely (holtversenyben `mixed`). */
    Summary summarize() const noexcept {
        Summary s;
        std::array<uint32_t, 8> counts{};
        std::array<uint8_t, 8> sites{};
        bool first = true;
        uint32_t firstIdx = 0, lastIdx = 0;
        for (uint32_t i = 0; i < winCount_; ++i) {
            const SecRecord& r = win_[i];
            if (!r.bad) continue;
            ++s.bad;
            s.hasT4 = s.hasT4 || r.t4;
            if (first) {
                firstIdx = i;
                first = false;
            }
            lastIdx = i;
            for (const Vote& v : r.votes) {
                if (v.where == Where::None) continue;
                const size_t k = static_cast<size_t>(v.where);
                ++counts[k];
                sites[k] = static_cast<uint8_t>(sites[k] | v.site);
            }
        }
        s.spread = lastIdx - firstIdx;

        uint32_t best = 0;
        for (const uint32_t c : counts) best = std::max(best, c);
        if (best > 0) {
            uint32_t tied = 0;
            bool anyOwn = false;
            uint8_t ownSites = 0;
            Where single = Where::None;
            for (size_t k = 1; k < counts.size(); ++k) {
                if (counts[k] != best) continue;
                ++tied;
                single = static_cast<Where>(k);
                if (isOwnPlace(single)) {
                    anyOwn = true;
                    ownSites = static_cast<uint8_t>(ownSites | sites[k]);
                }
            }
            if (tied == 1) {
                s.where = single;
                s.sites = sites[static_cast<size_t>(single)];
            } else if (anyOwn) {
                s.where = Where::Mixed; // holtverseny, és van benne saját hely (terv 2.4)
                s.sites = ownSites;
            } else {
                s.where = Where::System; // io és system holtversenye: mindkét szál kívülről akad
            }
        }
        // A T4 biztos saját tünet: ha a szavazatok nem saját helyre mutatnak, a hely a segédszál.
        if (s.hasT4 && !isOwnPlace(s.where)) {
            s.where = Where::Helper;
            s.sites = kSiteHelper;
        }
        return s;
    }

    /** A régi `recentUnderruns`: rossz másodpercek az utolsó 10 valós másodpercben. */
    uint32_t recentBad(uint64_t now) const noexcept {
        uint32_t n = 0;
        for (uint32_t i = 0; i < winCount_; ++i) {
            const SecRecord& r = win_[i];
            if (r.bad && now >= r.timeMs && now - r.timeMs < t_.legacyRecentMs) ++n;
        }
        return n;
    }

    void enterOverload(const Summary& s, uint64_t now) noexcept {
        phase_ = Phase::Overload;
        overloadSinceMs_ = now;
        stickyWhere_ = s.where;
        stickySites_ = s.sites;
    }

    /** Az ok / watch / overload állapotok közti átmenetek. */
    void monitor(const Summary& s, bool own, bool sustained, bool prewarn, uint64_t now) noexcept {
        if (phase_ == Phase::Overload) {
            // Hiszterézis: belépni tartós akadozásra lehet, maradni kevesebb rossz másodperc is elég.
            const bool stay = own && (s.bad > t_.exitBadSec || s.hasT4);
            if (stay) {
                stickyWhere_ = s.where;
                stickySites_ = s.sites;
                return;
            }
            if (counterDelta(overloadSinceMs_, now) < t_.bannerMinMs) return; // a sáv nem villog
            phase_ = Phase::Watch;
        }
        if (sustained && own) {
            enterOverload(s, now);
        } else if (s.bad > 0 || prewarn) {
            phase_ = Phase::Watch;
        } else if (phase_ == Phase::Watch && cleanRun_ < t_.okQuietSec) {
            // marad `watch`, amíg nincs meg a 60 tiszta másodperc
        } else {
            phase_ = Phase::Ok;
        }
    }

    /** Parancs után a legutóbbi eredmény állapotfüggő részeinek igazítása (a következő ütemig ez olvasható). */
    void syncLast() noexcept {
        last_.phase = phase_;
        last_.event = Event::None;
        last_.options = OptionList{};
        last_.observeSecLeft = 0;
        last_.preloadHint = false;
        last_.sustained = false;
        last_.prewarn = false;
        last_.badSec30 = 0;
        last_.where = phase_ == Phase::Applying ? pendingWhere_ : Where::None;
        last_.sites = phase_ == Phase::Applying ? stickySites_ : uint8_t{0};
        last_.legacy = LegacyFields{};
    }

    Tuning t_;
    Phase phase_ = Phase::Ok;
    Decision last_;

    std::array<SecRecord, kWindowCap> win_{};      // az utolsó megfigyelt hangot adó másodpercek (a legrégebbi elöl)
    uint32_t winCount_ = 0;
    std::array<SecRecord, kWindowCap> savedWin_{}; // az ablak az alkalmazás előtt (sikertelen alkalmazásnál visszaáll)
    uint32_t savedCount_ = 0;

    std::array<Band, 3> bands_{ Band::None, Band::None, Band::None }; // a T1, T2, T3 előző sávja (hiszterézis)
    std::array<uint32_t, 3> hot_{ 0, 0, 0 };                          // előjelzés: dekódoló, híd, segédszál
    std::array<bool, 3> prewarnOn_{ false, false, false };

    uint32_t graceLeft_ = 0;   // hátralévő türelmi idő (hangot adó másodperc)
    uint32_t cleanRun_ = 0;    // egymást követő rossz másodperc nélküli megfigyelt másodpercek
    uint32_t observeLeft_ = 0; // hátralévő figyelés (megfigyelt másodperc)
    uint32_t observeBad_ = 0;  // rossz másodpercek a figyelés alatt

    uint64_t overloadSinceMs_ = 0;
    uint64_t applyStartMs_ = 0;
    uint64_t snoozeStartMs_ = 0;

    Where stickyWhere_ = Where::None;  // a túlterhelés helye (a sáv ideje alatt nem ugrál nem saját helyre)
    uint8_t stickySites_ = 0;
    Option pending_;                   // az alkalmazás alatt álló lépés
    Where pendingWhere_ = Where::None; // a hely az elfogadás pillanatában (applying / observe alatt ez megy ki)
};

} // namespace ee_analyzer::load::overload
