/**
 * @file test_overload.cpp
 * @brief Egységtesztek a túlterhelés-tanácsadó tiszta döntési logikájához (include/overload_policy.hpp).
 *
 * A tesztek a valódi fejlécet hívják. A bemenet a valódi buildOverloadTickInput()-on megy át: a teszt halmozott
 * számláló-pillanatképeket léptet (ahogy a motor figyelő szála fogja), az időt pedig maga adja (injektált óra).
 * A régi `step` mezőt a valódi load::advise() ellen, a korlátértékeket a valódi audioopt::sanitize() ellen veti össze.
 */
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "audio_options.hpp"
#include "live_quality.hpp"
#include "load_advisor.hpp"
#include "overload_policy.hpp"
#include "rt_load_stats.hpp"

namespace {

using namespace ee_analyzer;
using namespace ee_analyzer::load;
using namespace ee_analyzer::load::overload;

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  [HIBA] %s\n", label);
    }
}

bool nearEq(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) <= eps;
}

bool same(const char* a, const char* b) {
    return std::strcmp(a, b) == 0;
}

/** Egy ütem leírása. A hányadok ezrelékben (700 = 0,7); negatív: a szál nem dolgozott (a hányad érvénytelen). */
struct Tick {
    bool playing = true;        // a lejátszó Playing állapotban van
    bool bridge = false;        // a híd kapott bemenetet az ütemben
    uint64_t t1 = 0;            // T1: lejátszó-alulcsordulások
    uint64_t lagFrames = 0;     // T2: hiányzó kimeneti keretek
    uint64_t overrunFrames = 0; // T2: eldobott bemeneti keretek
    uint64_t t3 = 0;            // T3: elkésett hangperiódusok
    uint64_t t4 = 0;            // T4: segédszál-leállások
    int decoder = 200;          // a dekódoló főszál hányada
    int decoderWorker = 0;      // a felmintavételező segédszál hányada (csak CPU-idő)
    int bridgeRatio = -1;       // a híd munkaszálának hányada
    int dsp = 100;              // a hangszál hányada
    int helper = -1;            // a FIR / konvolver segédszál hányada
    bool settling = false;
    bool outputNotOurs = false;
    bool bridgeSilentIdle = false;
    bool helperFallback = false;
    uint64_t dtMs = 1000;
};

/** A híd kimeneti rátája a tesztekben: 2 ms = 768 keret. */
constexpr uint32_t kBridgeOutRate = 384000;

/**
 * Próbapad: halmozott pillanatképeket léptet, és a valódi buildOverloadTickInput()-tal állítja elő a döntés bemenetét.
 * Az idő a teszté (injektált óra): minden ütem a megadott dtMs-sel lép.
 */
class Sim {
public:
    explicit Sim(const Facts& f, const Tuning& tuning = Tuning{}) : pol(tuning), facts(f) {
        cur_.timeMs = 1'000'000;
        prev_ = cur_;
    }

    const Decision& step(const Tick& t) {
        cur_.timeMs += t.dtMs;
        cur_.symptoms.playerUnderruns += t.t1;
        cur_.symptoms.lagUnderrunFrames += t.lagFrames;
        cur_.symptoms.inputOverrunFrames += t.overrunFrames;
        if (t.bridge) cur_.symptoms.inFrames += 48000;
        cur_.symptoms.lateAudioPeriods += t.t3;
        cur_.symptoms.helperStops += t.t4;
        addWork(cur_.decoderCpu.primary, t.decoder, t.dtMs);
        if (t.decoderWorker > 0) cur_.decoderCpu.worker.cpuTimeNs += static_cast<uint64_t>(t.decoderWorker) * t.dtMs * 1000ULL;
        addWork(cur_.bridgeCpu.primary, t.bridgeRatio, t.dtMs);
        addWork(cur_.dspCpu, t.dsp, t.dtMs);
        addWork(cur_.helperCpu, t.helper, t.dtMs);

        TickContext ctx;
        ctx.playerPlaying = t.playing;
        ctx.helperFallbackActive = t.helperFallback;
        ctx.bridgeOutRateHz = kBridgeOutRate;
        ctx.exclusions.settling = t.settling;
        ctx.exclusions.outputNotOurs = t.outputNotOurs;
        ctx.exclusions.bridgeSilentIdle = t.bridgeSilentIdle;
        const OverloadTickInput in = buildOverloadTickInput(prev_, cur_, ctx);
        prev_ = cur_;
        return pol.tick(in, facts);
    }

    const Decision& run(const Tick& t, int n) {
        for (int i = 0; i < n - 1; ++i) step(t);
        return step(t);
    }

    uint64_t now() const { return cur_.timeMs; }

    OverloadPolicy pol;
    Facts facts;

private:
    static void addWork(ThreadCpuSnapshot& s, int permille, uint64_t dtMs) {
        if (permille < 0) return; // a szál nem dolgozott: sem hangidő, sem CPU-idő
        s.audioTimeNs += dtMs * 1'000'000ULL;
        s.cpuTimeNs += static_cast<uint64_t>(permille) * dtMs * 1000ULL;
    }

    RtLoadRawSnapshot prev_;
    RtLoadRawSnapshot cur_;
};

/** Kiinduló tények: a lejátszó 44,1 -> 176,4 kHz-re alakít libsoxr-rel, 28 biten, egy szálon; 8 mag; „Legjobb”. */
Facts baseFacts() {
    Facts f;
    f.player.active = true;
    f.player.engine = 0;
    f.player.precision = 28;
    f.player.sourceRate = 44100;
    f.player.targetRate = 176400;
    f.player.threadsInUse = 1;
    f.player.stereo = true;
    f.cores = 8;
    f.helpersRunning = false;
    f.dspModulesActive = true;
    f.outputRate = 176400;
    f.tier = Tier::Best;
    f.localFile = true;
    f.advisorEnabled = true;
    f.upsampleOn = true;
    f.systemAudioOn = false;
    f.upsampleThreadsSetting = 0;
    f.precisionSetting = 28;
    f.legacyCurrentTarget = 176400;
    return f;
}

Tick clean(int decoderPm = 200) {
    Tick t;
    t.decoder = decoderPm;
    return t;
}

Tick badT1(int decoderPm = 900) {
    Tick t;
    t.decoder = decoderPm;
    t.t1 = 2;
    return t;
}

Tick badT2(int bridgePm, uint64_t lagFrames = 4000) {
    Tick t;
    t.playing = false;
    t.decoder = -1;
    t.bridge = true;
    t.bridgeRatio = bridgePm;
    t.lagFrames = lagFrames;
    return t;
}

Tick badT3(int dspPm, int helperPm = -1) {
    Tick t;
    t.dsp = dspPm;
    t.helper = helperPm;
    t.t3 = 1;
    return t;
}

Tick silent() {
    Tick t;
    t.playing = false;
    t.decoder = -1;
    t.dsp = -1;
    return t;
}

/** Tartós saját túlterhelés a dekódolón: rossz másodperc a 0., a 2. és az 5. másodpercben. */
const Decision& reachOverload(Sim& s) {
    s.step(badT1());
    s.step(clean());
    s.step(badT1());
    s.step(clean());
    s.step(clean());
    return s.step(badT1());
}

int indexOf(const OptionList& l, StepId id) {
    for (size_t i = 0; i < l.size(); ++i) {
        if (l[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

/** Egy lépés másolata a rangsorból (a lista ideiglenes, ezért érték szerint). */
struct Picked {
    bool found = false;
    Option o;
    explicit operator bool() const { return found; }
    const Option* operator->() const { return &o; }
};

Picked pick(uint8_t sites, const Facts& f, StepId id) {
    const OptionList l = buildOptions(sites, f);
    const Option* p = l.find(id);
    Picked r;
    if (p != nullptr) {
        r.found = true;
        r.o = *p;
    }
    return r;
}

// ---------------------------------------------------------------------------------------------------------------------

void testPause() {
    std::printf("[1] Szünet: hang nélkül semmi nem számít rossz másodpercnek...\n");
    {
        Sim s(baseFacts());
        Tick t = silent();
        t.t1 = 5;
        t.lagFrames = 100000;
        t.t3 = 3;
        t.t4 = 1;
        const Decision& d = s.run(t, 40);
        check(d.phase == Phase::Ok, "szünetben a tünetszámlálók növekedése mellett is ok");
        check(d.badSec30 == 0, "szünetben nincs rossz másodperc");
        check(d.legacy.recentUnderruns == 0 && !d.legacy.warn, "szünetben a régi mezők is nyugalomban vannak");
        check(d.where == Where::None && d.options.empty(), "szünetben nincs hely és nincs javaslat");
    }
    {
        // A híd csend miatt áll (Windows, E10): a beérkező keretek ellenére sem hangot adó másodperc.
        Sim s(baseFacts());
        Tick t = badT2(900);
        t.bridgeSilentIdle = true;
        const Decision& d = s.run(t, 15);
        check(d.phase == Phase::Ok && d.badSec30 == 0, "csend miatt álló híd hiánya nem tünet");
    }
    {
        // A lejátszó áll, a híd szól: a lejátszó számlálója (T1) nem tünet.
        Sim s(baseFacts());
        Tick t = silent();
        t.bridge = true;
        t.bridgeRatio = 100;
        t.t1 = 4;
        const Decision& d = s.run(t, 15);
        check(d.phase == Phase::Ok && d.badSec30 == 0, "álló lejátszó T1-számlálója nem számít");
    }
}

void testSingleBurst() {
    std::printf("[2] Egyetlen lökés nem túlterhelés; 60 tiszta másodperc után ok...\n");
    {
        Sim s(baseFacts());
        s.run(clean(), 5);
        const Decision& d = s.step(badT1());
        check(d.phase == Phase::Watch, "egy rossz másodperc: watch");
        check(d.where == Where::Decoder && d.badSec30 == 1, "a hely és a darabszám már látszik");
        check(d.options.empty() && !d.legacy.warn, "egy rossz másodpercre nincs javaslat és nincs régi figyelmeztetés");
        check(!d.sustained, "egy rossz másodperc nem tartós");
    }
    {
        Sim s(baseFacts());
        const Decision& d = s.run(badT1(), 3);
        check(d.phase == Phase::Watch && d.badSec30 == 3, "három egymást követő rossz másodperc (egy lökés): még watch");
        const Decision& d59 = s.run(clean(), 59);
        check(d59.phase == Phase::Watch, "59 tiszta másodperc után még watch");
        const Decision& d60 = s.step(clean());
        check(d60.phase == Phase::Ok && d60.where == Where::None, "60 tiszta másodperc után ok");
    }
}

void testSpreadOverload() {
    std::printf("[3] Három széthúzott rossz másodperc: túlterhelés...\n");
    {
        Sim s(baseFacts());
        s.step(badT1());
        s.step(clean());
        s.step(badT1());
        s.step(clean());
        const Decision& d4 = s.step(badT1()); // 0., 2., 4. másodperc: csak 4 s a távolság
        check(d4.phase == Phase::Watch && d4.badSec30 == 3, "három rossz másodperc 4 s-on belül: még nem tartós");
        const Decision& d5 = s.step(badT1());
        check(d5.phase == Phase::Overload, "a következő rossz másodperccel (5 s távolság) túlterhelés");
    }
    {
        Sim s(baseFacts());
        const Decision& d = reachOverload(s);
        check(d.phase == Phase::Overload, "rossz másodperc a 0., 2. és 5. másodpercben: overload");
        check(d.where == Where::Decoder && d.sites == kSiteDecoder, "a hely a dekódoló");
        check(d.badSec30 == 3 && d.sustained, "badSec30 = 3, tartós");
        check(!d.options.empty() && d.options[0].id == StepId::TwoThreads, "van javaslat, az első a két szál");
        check(d.legacy.warn && d.legacy.recentUnderruns == 3, "a régi warn igaz, recentUnderruns = 3");
    }
    {
        // A „legalább 10 rossz másodperc” ág önállóan: az eloszlási feltétel itt soha nem teljesülhet.
        Tuning tn;
        tn.minSpreadSec = 1000;
        Sim s(baseFacts(), tn);
        const Decision& d9 = s.run(badT1(), 9);
        check(d9.phase == Phase::Watch, "9 rossz másodperc eloszlási feltétel nélkül: még watch");
        const Decision& d10 = s.step(badT1());
        check(d10.phase == Phase::Overload, "10 rossz másodperc: overload");
    }
}

void testExclusions() {
    std::printf("[4] Beállás, újranyitás, idegen kimenet és alvás nem számít...\n");
    {
        Sim s(baseFacts());
        Tick t = badT1();
        t.settling = true; // indulás, tekerés, számváltás, újranyitás, rátaváltás: a motor jelzi
        const Decision& d = s.run(t, 12);
        check(d.phase == Phase::Ok && d.badSec30 == 0, "beállás / újranyitás alatt a tünet nem rossz másodperc");
    }
    {
        Sim s(baseFacts());
        Tick t = badT1();
        t.outputNotOurs = true;
        const Decision& d = s.run(t, 12);
        check(d.phase == Phase::Ok && d.badSec30 == 0, "ha a kimenet nem a miénk, a tünet nem számít");
    }
    {
        Sim s(baseFacts());
        s.step(badT1());
        const Decision& before = s.step(badT1());
        check(before.badSec30 == 2, "alvás előtt két rossz másodperc az ablakban");
        Tick gap = badT1();
        gap.dtMs = 3000; // > 2,5 s: alvás vagy megakadás
        const Decision& dg = s.step(gap);
        check(dg.badSec30 == 0, "ütemkihagyás (> 2,5 s): az ablak elvész, a kihagyott ütem tünete nem számít");
        const Decision& dgrace = s.run(badT1(), 3);
        check(dgrace.badSec30 == 0 && dgrace.phase != Phase::Overload, "utána 3 s türelmi idő: a tünet nem számít");
        const Decision& dafter = s.step(badT1());
        check(dafter.badSec30 == 1, "a türelmi idő után a tünet újra számít");
    }
    {
        // A határ: pontosan 2,5 s még nem alvás.
        Sim s(baseFacts());
        s.step(badT1());
        Tick t = badT1();
        t.dtMs = 2500;
        const Decision& d = s.step(t);
        check(d.badSec30 == 2, "2,5 s-os ütem még nem alvás: az ablak megmarad");
    }
}

void testObserveOnlyAudibleSeconds() {
    std::printf("[5] Csak hangot adó másodperc lép: a szüneteltetett figyelés nem jut el resolved-ig...\n");
    Sim s(baseFacts());
    reachOverload(s);
    check(s.pol.requestApply(StepId::TwoThreads, 0, s.now()) == ApplyResult::Accepted, "a két szál elfogadva");
    s.facts.player.threadsInUse = 2; // a futó adatfolyam az új beállítást jelzi
    const Decision& d0 = s.step(clean());
    check(d0.phase == Phase::Observe && d0.event == Event::ApplyConfirmed, "visszajelzés után observe");
    check(d0.observeSecLeft == 35, "5 s beállás + 30 s figyelés van hátra");
    const Decision& d10 = s.run(clean(), 10);
    check(d10.phase == Phase::Observe && d10.observeSecLeft == 25, "10 hangot adó másodperc után 25 s van hátra");
    const Decision& dp = s.run(silent(), 120);
    check(dp.phase == Phase::Observe && dp.observeSecLeft == 25, "120 s szünet alatt a figyelés áll");
    const Decision& d24 = s.run(clean(), 24);
    check(d24.phase == Phase::Observe && d24.observeSecLeft == 1, "folytatás után még 1 s van hátra");
    const Decision& dr = s.step(clean());
    check(dr.phase == Phase::Resolved && dr.event == Event::Resolved, "az utolsó hangot adó másodperccel resolved");
}

void testApply() {
    std::printf("[6] Alkalmazás: az ablak törlődik, observe csak visszajelzés után, 10 s után visszaállás...\n");
    {
        Sim s(baseFacts());
        check(s.pol.requestApply(StepId::TwoThreads, 0, s.now()) == ApplyResult::NotOffered,
              "ok állapotban semmi nem alkalmazható (not_offered)");
        const Decision& d = reachOverload(s);
        check(d.options.find(StepId::Engine) == nullptr, "libsoxr mellett nincs motor-lépés a listán");
        check(s.pol.requestApply(StepId::Engine, 1, s.now()) == ApplyResult::NotOffered,
              "a listán nem szereplő lépés: not_offered");
        check(s.pol.requestApply(StepId::MaxRate, 192000, s.now()) == ApplyResult::NotOffered,
              "más `to` értékkel kért lépés: not_offered");
        check(s.pol.phase() == Phase::Overload, "elutasított kérés nem vált állapotot");

        check(s.pol.requestApply(StepId::MaxRate, 96000, s.now()) == ApplyResult::Accepted,
              "a listán szereplő lépés ugyanazzal a `to` értékkel: elfogadva");
        check(s.pol.last().phase == Phase::Applying && s.pol.last().options.empty(), "elfogadás után applying, javaslat nélkül");
        check(s.pol.last().badSec30 == 0, "alkalmazáskor az ablak törlődik");
        check(s.pol.requestApply(StepId::TwoThreads, 0, s.now()) == ApplyResult::Busy, "alkalmazás közben újabb kérés: busy");
        check(!s.pol.snooze(s.now()), "alkalmazás közben a „Most nem” nem fogadható el");

        // A régi adatfolyam még szól (és akadozik): nincs visszajelzés, a tünet nem számít.
        const Decision& d1 = s.run(badT1(), 3);
        check(d1.phase == Phase::Applying && d1.where == Where::Decoder, "visszajelzés nélkül marad applying, a hely megmarad");
        check(d1.badSec30 == 0 && d1.event == Event::None, "alkalmazás alatt a régi beállítás tünete nem kerül az ablakba");
        // Az újranyitás pillanata: épp nem fut adatfolyam, és a beállítás sincs még beírva. Ez még nem visszajelzés.
        s.facts.player.active = false;
        const Decision& d2 = s.step(silent());
        check(d2.phase == Phase::Applying, "amíg nem fut adatfolyam, nincs visszajelzés");
        // Az új adatfolyam elindult, de még a régi célrátával: nem visszajelzés.
        s.facts.player.active = true;
        const Decision& d3 = s.step(clean());
        check(d3.phase == Phase::Applying, "a régi célrátával futó adatfolyam nem visszajelzés");
        // Az új adatfolyam az új korláton belül szól (176,4 -> 88,2 kHz).
        s.facts.player.targetRate = 88200;
        const Decision& d4 = s.step(clean());
        check(d4.phase == Phase::Observe && d4.event == Event::ApplyConfirmed,
              "observe csak akkor, amikor a futó adatfolyam az új beállítást jelzi");
        check(d4.where == Where::Decoder && d4.badSec30 == 0, "observe alatt a hely megmarad, az ablak üres");
    }
    {
        // Határidő: 10 s (valós idő, hang nélkül is) visszajelzés nélkül.
        Sim s(baseFacts());
        reachOverload(s);
        check(s.pol.requestApply(StepId::MaxRate, 96000, s.now()) == ApplyResult::Accepted, "a célráta-korlát elfogadva");
        const Decision& d9 = s.run(silent(), 9);
        check(d9.phase == Phase::Applying, "9 s után még applying");
        const Decision& d10 = s.step(silent());
        check(d10.phase == Phase::Overload && d10.event == Event::ApplyFailed, "10 s visszajelzés nélkül: visszaállás és hibaesemény");
        check(d10.badSec30 == 3 && d10.where == Where::Decoder, "a visszaállással az ablak és a hely is visszajön");
        check(d10.options.find(StepId::MaxRate) != nullptr, "a javaslat újra látszik");
        check(s.pol.requestApply(StepId::TwoThreads, 0, s.now()) == ApplyResult::Accepted, "a hiba után másik lépés kérhető");
    }
}

void testUndoAndSnooze() {
    std::printf("[7] Visszavonás után snoozed; a „Most nem” csak terhelést érintő beállításra oldódik fel...\n");
    {
        Sim s(baseFacts());
        reachOverload(s);
        check(s.pol.snooze(s.now()), "a „Most nem” elfogadva");
        check(s.pol.last().phase == Phase::Snoozed, "utána snoozed");
        const Decision& d1 = s.run(badT1(), 40);
        check(d1.phase == Phase::Snoozed, "tartós akadozás nem oldja fel");
        check(!d1.legacy.warn && d1.options.empty() && d1.where == Where::None, "snoozed alatt nincs sáv (régi és új sem)");
        check(d1.badSec30 == 30, "a mérés közben tovább fut");
        const Decision& d2 = s.run(silent(), 60);
        check(d2.phase == Phase::Snoozed, "szünet nem oldja fel");
        const Decision& d3 = s.run(clean(), 100);
        check(d3.phase == Phase::Snoozed, "tiszta lejátszás nem oldja fel");

        s.pol.notifyLoadSettingsChanged();
        check(s.pol.last().phase == Phase::Ok, "terhelést érintő beállításváltás feloldja");
        const Decision& d4 = s.run(badT1(), 3);
        check(d4.badSec30 == 0, "a beállításváltás után 3 s türelmi idő van");
        const Decision& d5 = s.run(badT1(), 6);
        check(d5.phase == Phase::Overload, "utána a figyelés újra él");
    }
    {
        // A „Most nem” 30 perce (valós idő).
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.snooze(s.now());
        const Decision& d1 = s.run(silent(), 1799);
        check(d1.phase == Phase::Snoozed, "29 perc 59 másodperc után még snoozed");
        const Decision& d2 = s.step(silent());
        check(d2.phase != Phase::Snoozed && d2.event == Event::SnoozeExpired, "30 perc után feloldódik");
    }
    {
        // Visszavonás a figyelés alatt és a resolved állapotból.
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        s.step(clean());
        check(s.pol.phase() == Phase::Observe, "figyelés fut");
        s.pol.notifyUndo(s.now());
        check(s.pol.last().phase == Phase::Snoozed, "visszavonás a figyelés alatt: snoozed");
        s.facts.player.threadsInUse = 1;
        const Decision& d = s.run(badT1(), 20);
        check(d.phase == Phase::Snoozed && !d.legacy.warn, "visszavonás után az akadozás nem hoz azonnal új javaslatot (nincs hurok)");
    }
    {
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        const Decision& d = s.run(clean(), 36);
        check(d.phase == Phase::Resolved, "resolved elérve");
        s.pol.notifyUndo(s.now());
        check(s.pol.last().phase == Phase::Snoozed, "visszavonás resolved állapotból: snoozed");
    }
}

/** Egyetlen rossz másodperc helye friss állapotból (watch alatt a `where` a másodperc besorolása). */
Where placeOf(const Tick& t, const Facts& f) {
    Sim s(f);
    return s.step(t).where;
}

void testAttribution() {
    std::printf("[8] Tulajdonítás: 0,3 / 0,7 határ mindhárom tünetre, mixed, holtverseny, hiszterézis...\n");
    const Facts f = baseFacts();

    // T1: dekódoló / mixed / io.
    check(placeOf(badT1(700), f) == Where::Decoder, "T1, hányad 0,700: decoder");
    check(placeOf(badT1(699), f) == Where::Mixed, "T1, hányad 0,699: mixed");
    check(placeOf(badT1(300), f) == Where::Mixed, "T1, hányad 0,300: mixed");
    check(placeOf(badT1(299), f) == Where::Io, "T1, hányad 0,299: io");

    // T2: híd / mixed / system; a 2 ms / s küszöb és a túlcsordulás.
    check(placeOf(badT2(700), f) == Where::Bridge, "T2, hányad 0,700: bridge");
    check(placeOf(badT2(699), f) == Where::Mixed, "T2, hányad 0,699: mixed");
    check(placeOf(badT2(300), f) == Where::Mixed, "T2, hányad 0,300: mixed");
    check(placeOf(badT2(299), f) == Where::System, "T2, hányad 0,299: system");
    {
        Sim s(f);
        check(s.step(badT2(900, 767)).badSec30 == 0, "T2: 2 ms alatti hiány (767 keret 384 kHz-en) nem tünet");
        check(s.step(badT2(900, 768)).badSec30 == 1, "T2: pontosan 2 ms hiány már tünet");
        Tick longTick = badT2(900, 768);
        longTick.dtMs = 2000;
        check(s.step(longTick).badSec30 == 1, "T2: 2 s-os ütemben 2 ms hiány (1 ms / s) nem tünet");
        Tick over = badT2(900, 0);
        over.overrunFrames = 1;
        check(s.step(over).badSec30 == 2, "T2: bemeneti túlcsordulás tünet");
    }

    // T3: a dsp és a helper közül a nagyobbik (9.4 a).
    check(placeOf(badT3(700), f) == Where::Dsp, "T3, dsp 0,700: dsp");
    check(placeOf(badT3(699), f) == Where::Mixed, "T3, dsp 0,699: mixed");
    check(placeOf(badT3(300), f) == Where::Mixed, "T3, dsp 0,300: mixed");
    check(placeOf(badT3(299), f) == Where::System, "T3, dsp 0,299, segédszál nem fut: system");
    check(placeOf(badT3(100, 800), f) == Where::Helper, "T3, dsp 0,1 és helper 0,8: helper (a nagyobbik dönt)");
    check(placeOf(badT3(800, 750), f) == Where::Dsp, "T3, dsp 0,8 és helper 0,75: dsp");
    check(placeOf(badT3(200, 100), f) == Where::System, "T3, dsp 0,2 és mért helper 0,1: system");
    {
        Sim s(f);
        const Decision& d = s.step(badT3(200, 500));
        check(d.where == Where::Mixed && d.sites == kSiteHelper, "T3, helper 0,5 a nagyobbik: mixed, a tényleges hely a segédszál");
    }
    {
        // A helper hányad nem mérhető (valid == false), de futhat segédszál: az alacsony dsp hányad nem bizonyít.
        Facts fh = f;
        fh.helpersRunning = true;
        Sim s(fh);
        const Decision& d = s.step(badT3(100));
        check(d.badSec30 == 1 && d.where == Where::None, "T3, alacsony dsp, mérhetetlen helper: rossz másodperc, de nincs hely");
        s.step(clean());
        s.step(badT3(100));
        s.run(clean(), 2);
        const Decision& d3 = s.step(badT3(100));
        check(d3.sustained && d3.phase == Phase::Watch, "tartósan is: se javaslat, se „más program” állítás");
        check(d3.where == Where::None && !d3.legacy.warn, "a hely ismeretlen marad");
        check(placeOf(badT3(800), fh) == Where::Dsp, "mérhetetlen helper mellett a magas dsp hányad így is dsp");
        check(placeOf(badT3(500), fh) == Where::Mixed, "mérhetetlen helper mellett a közepes dsp hányad mixed");
    }
    {
        // Érvénytelen hányad (a szál nem dolgozott, vagy a platformon nincs szál-CPU-óra): a másodperc nem szavaz.
        Sim s(f);
        const Decision& d = s.run(badT1(-1), 12);
        check(d.badSec30 == 12 && d.sustained, "érvénytelen hányadnál a rossz másodperc számít");
        check(d.phase == Phase::Watch && d.where == Where::None && d.options.empty(),
              "de hely és javaslat nincs (hányad nélkül nem állítunk túlterhelést)");
        check(d.legacy.recentUnderruns == 10 && !d.legacy.warn, "a régi recentUnderruns számol, a warn hamis");
    }

    // Több hely egyszerre: a leggyakoribb nyer, holtversenyben mixed.
    {
        Sim s(f);
        s.step(badT1(900));
        s.step(badT3(100));
        s.step(badT1(900));
        s.step(badT3(100));
        s.step(clean());
        const Decision& d = s.step(badT1(900));
        check(d.where == Where::Decoder && d.phase == Phase::Overload, "3 decoder és 2 system szavazat: decoder");
    }
    {
        Sim s(f);
        s.step(badT1(900));
        s.step(badT3(100));
        s.run(clean(), 3);
        s.step(badT1(900));
        const Decision& d = s.step(badT3(100));
        check(d.where == Where::Mixed && d.sites == kSiteDecoder, "2 decoder és 2 system szavazat: holtverseny, mixed");
        check(d.phase == Phase::Overload && d.options.find(StepId::TwoThreads) != nullptr,
              "mixed helynél a tünet helyén segítő lépések jönnek");
        check(d.options.find(StepId::Tier) == nullptr, "a dekódoló mögötti mixed nem ajánl fokozatot");
    }
    {
        Sim s(f);
        s.step(badT1(100));
        s.step(badT3(100));
        s.run(clean(), 3);
        s.step(badT1(100));
        const Decision& d = s.step(badT3(100));
        check(d.where == Where::System, "io és system holtversenye: system (nem mixed)");
        check(d.phase == Phase::Watch && d.sustained && d.options.empty(), "nem saját hely: tartósan sincs overload és javaslat");
        check(!d.legacy.warn && d.legacy.recentUnderruns > 0, "a régi warn hamis, a recentUnderruns számol");
    }
    {
        // io hely tartósan: tájékoztató, a betöltés felajánlható helyi fájlnál.
        Sim s(f);
        s.step(badT1(100));
        s.run(clean(), 2);
        s.step(badT1(100));
        s.run(clean(), 2);
        const Decision& d = s.step(badT1(100));
        check(d.where == Where::Io && d.phase == Phase::Watch && d.sustained, "tartós T1 alacsony hányaddal: io, watch");
        check(d.preloadHint, "helyi fájlnál a következő szám átmásolása felajánlható");
        s.facts.localFile = false;
        check(!s.step(badT1(100)).preloadHint, "hálózati forrásnál nem");
    }

    // Hiszterézis a határok körül.
    {
        check(placeOf(badT1(660), f) == Where::Mixed, "friss állapotból 0,66: mixed");
        Sim s(f);
        s.step(badT1(900));
        const Decision& d = s.step(badT1(660));
        check(d.where == Where::Decoder, "decoder besorolás után 0,66 (a holtsávon belül) még decoder");
        const Decision& d2 = s.step(badT1(640));
        check(d2.where == Where::Decoder && d2.badSec30 == 3, "0,64 már mixed szavazat (2 decoder : 1 mixed)");
        Sim s2(f);
        s2.step(badT1(100));
        check(s2.step(badT1(330)).where == Where::Io, "io besorolás után 0,33 (a holtsávon belül) még io");
        check(placeOf(badT1(330), f) == Where::Mixed, "friss állapotból 0,33: mixed");
    }

    // Egy magon futó szálpár: az összeg a valódi teher (eltérés a 9.3/2-től, indokkal).
    {
        Tick t = badT1(400);
        t.decoderWorker = 400;
        check(placeOf(t, f) == Where::Mixed, "külön magon 0,4 + 0,4: a nagyobbik (0,4) dönt, mixed");
        Facts fs = f;
        fs.player.threadsShareCore = true;
        check(placeOf(t, fs) == Where::Decoder, "egy magon 0,4 + 0,4: az összeg (0,8) dönt, decoder");
        Tick t2 = badT1(200);
        t2.decoderWorker = 200;
        check(placeOf(t2, f) == Where::Io, "külön magon 0,2 + 0,2: io");
        check(placeOf(t2, fs) == Where::Mixed, "egy magon 0,2 + 0,2: mixed");
        Sim a(f), b(fs);
        check(nearEq(a.step(t).reserveDecoder.value, 0.6), "tartalék külön magon: 1 - 0,4");
        check(nearEq(b.step(t).reserveDecoder.value, 0.2), "tartalék egy magon: 1 - 0,8");
        check(a.pol.last().reserveDsp.valid && !a.pol.last().reserveBridge.valid, "a nem dolgozó szál tartaléka kimarad");
    }

    // reserve.dsp (9.4): a dsp és a helper hányad közül a nagyobbikból, vagyis a kisebb tartalék megy ki.
    {
        const auto reserveDspOf = [&](int dspPm, int helperPm) {
            Tick t = clean();
            t.dsp = dspPm;
            t.helper = helperPm;
            Sim s(f);
            return s.step(t).reserveDsp;
        };
        const ReserveValue onlyDsp = reserveDspOf(200, -1);
        check(onlyDsp.valid && nearEq(onlyDsp.value, 0.8), "reserve.dsp: csak a hangszál dolgozik (0,2): 0,8");
        const ReserveValue helperBigger = reserveDspOf(200, 600);
        check(helperBigger.valid && nearEq(helperBigger.value, 0.4),
              "reserve.dsp: a segédszál (0,6) a nagyobbik: 1 - 0,6 = 0,4 (nem a hangszál 0,8-a)");
        const ReserveValue dspBigger = reserveDspOf(700, 300);
        check(dspBigger.valid && nearEq(dspBigger.value, 0.3), "reserve.dsp: a hangszál (0,7) a nagyobbik: 0,3");
        const ReserveValue onlyHelper = reserveDspOf(-1, 500);
        check(onlyHelper.valid && nearEq(onlyHelper.value, 0.5), "reserve.dsp: csak a segédszál mérhető (0,5): 0,5");
        const ReserveValue none = reserveDspOf(-1, -1);
        check(!none.valid, "reserve.dsp: egyik szál sem dolgozott: kimarad");
    }
}

/** A korlát a valódi beállítás-ellenőrzésen (audioopt::sanitize) változatlanul megy át-e. */
bool capSurvivesSanitize(int64_t cap) {
    audioopt::AudioOptions o;
    o.upsampleMaxRate = static_cast<uint32_t>(cap);
    audioopt::sanitize(o);
    return o.upsampleMaxRate == static_cast<uint32_t>(cap) && cap != 0;
}

void testOptionRanking() {
    std::printf("[9] A könnyítések rangsora és alkalmazhatósága...\n");
    const Facts base = baseFacts();

    {
        const OptionList l = buildOptions(kSiteDecoder, base);
        check(l.size() == 3, "alapeset (libsoxr, 28 bit, 1 szál, 44,1 -> 176,4 kHz): három lépés");
        check(l.size() == 3 && l[0].id == StepId::TwoThreads && l[1].id == StepId::MaxRate && l[2].id == StepId::UpsampleOff,
              "sorrend: két szál, célráta-korlát, felmintavételezés ki (pontosság-lépés nincs, 9.5 b)");
        const Option* m = l.find(StepId::MaxRate);
        check(m && m->from == 176400 && m->to == 96000, "korlát: 176,4 kHz-es célról 96 kHz-es korlát (88,2 kHz-en szól)");
        check(m && m->effects == kEffectOtherRate, "a korlát címkéje: más mintavételen szól");
        const Option* t = l.find(StepId::TwoThreads);
        check(t && !t->hasValue && t->effects == (kTwoThreadsBitExactAllPhases ? kEffectNone : kEffectInaudible),
              "a két szál címkéje a jelzőt követi");
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
        check(kTwoThreadsBitExactAllPhases && t && t->effects == kEffectNone,
              "x86_64: a két szál címkéje „Nem változtat a hangon” (bench_overload --only-2: 39/39 bitre azonos)");
#else
        check(!kTwoThreadsBitExactAllPhases && t && t->effects == kEffectInaudible,
              "nem x86_64 (pl. ARM64 / Pi): mérés nélkül marad a „Mérhetetlenül kis változás”");
#endif
        check(l.find(StepId::Tier) == nullptr && l.find(StepId::Engine) == nullptr && l.find(StepId::LiveOff) == nullptr,
              "fokozat, motor és rendszerhang-lépés itt nem jár");
    }

    // two_threads: csak libsoxr-rel, sztereóra, legalább 4 magon, és ha a TÉNYLEGES szálszám 1.
    {
        Facts f = base;
        f.player.engine = 1;
        check(buildOptions(kSiteDecoder, f).find(StepId::TwoThreads) == nullptr, "két szál: FFT64 motorral nem");
        f = base;
        f.player.threadsInUse = 2;
        f.upsampleThreadsSetting = 0;
        check(buildOptions(kSiteDecoder, f).find(StepId::TwoThreads) == nullptr,
              "két szál: ha már ténylegesen két szál fut (automatikus mód), nem");
        f = base;
        f.cores = 2;
        check(buildOptions(kSiteDecoder, f).find(StepId::TwoThreads) == nullptr, "két szál: 4 mag alatt nem");
        f = base;
        f.player.stereo = false;
        check(buildOptions(kSiteDecoder, f).find(StepId::TwoThreads) == nullptr, "két szál: nem sztereó anyagra nem");
    }

    // Motor; a pontosság-lépés sehol (9.5 b).
    {
        Facts f = base;
        f.player.engine = 2;
        f.player.precision = 32;
        const OptionList l = buildOptions(kSiteDecoder, f);
        const Option* e = l.find(StepId::Engine);
        check(l.size() >= 1 && l[0].id == StepId::Engine && e && e->from == 2 && e->to == 1, "FFT-DD: az első lépés a motor, 2 -> 1");
        f.player.engine = 1;
        const Picked e1 = pick(kSiteDecoder, f, StepId::Engine);
        check(e1 && e1->from == 1 && e1->to == 0, "FFT64: 1 -> 0");

        // Egyik lépés sem „precision” nevű, semmilyen pontosság, motor, hely és út mellett.
        bool anyPrecision = false;
        for (const int engine : { 0, 1, 2 }) {
            for (const int precision : { 20, 24, 28, 32 }) {
                for (const uint8_t sites : { kSiteDecoder, kSiteBridge, kSiteDsp, kSiteHelper,
                                             static_cast<uint8_t>(kSiteDecoder | kSiteBridge | kSiteDsp | kSiteHelper) }) {
                    Facts g = base;
                    g.player.engine = engine;
                    g.player.precision = precision;
                    g.live = g.player;
                    g.systemAudioOn = true;
                    const OptionList lg = buildOptions(sites, g);
                    for (size_t i = 0; i < lg.size(); ++i) {
                        if (same(stepIdName(lg[i].id), "precision")) anyPrecision = true;
                    }
                }
            }
        }
        check(!anyPrecision, "a pontosság-lépés egyik esetben sem kerül a listára (9.5 b)");
    }

    // max_rate 384 kHz-en belül: érvényes érték, soha nem a forrás alá.
    {
        const auto capFor = [&](uint32_t src, uint32_t tgt) -> int64_t {
            Facts f = base;
            f.player.sourceRate = src;
            f.player.targetRate = tgt;
            const Picked m = pick(kSiteDecoder, f, StepId::MaxRate);
            return m ? m->to : 0;
        };
        check(capFor(96000, 384000) == 192000, "96 -> 384 kHz: 192 kHz-es korlát");
        check(capFor(192000, 384000) == 0, "192 -> 384 kHz: nincs korlát-lépés (az már a kikapcsolás volna)");
        check(capFor(48000, 192000) == 96000, "48 -> 192 kHz: 96 kHz-es korlát");
        check(capFor(48000, 96000) == 0, "48 -> 96 kHz: nincs lejjebb");
        check(capFor(44100, 352800) == 192000, "44,1 -> 352,8 kHz: 192 kHz-es korlát (176,4 kHz-en szól)");
        check(capFor(44100, 88200) == 0, "44,1 -> 88,2 kHz: nincs lejjebb");
        check(capFor(88200, 176400) == 0, "88,2 -> 176,4 kHz: nincs korlát-lépés");

        bool allValid = true, neverBelowSource = true, alwaysLower = true;
        int produced = 0;
        constexpr std::array<uint32_t, 8> kSources{ 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
        for (const uint32_t src : kSources) {
            for (uint32_t tgt = src * 2; tgt <= 768000; tgt *= 2) {
                Facts f = base;
                f.dspModulesActive = false; // így a 384 kHz fölötti változat is előáll
                f.player.sourceRate = src;
                f.player.targetRate = tgt;
                const Picked m = pick(kSiteDecoder, f, StepId::MaxRate);
                if (!m) continue;
                ++produced;
                allValid = allValid && capSurvivesSanitize(m->to);
                // A korlát mellett szóló ráta a forrás családjában.
                const int64_t sounding = (src % 44100 == 0) ? m->to / 480 * 441 : m->to;
                neverBelowSource = neverBelowSource && sounding > static_cast<int64_t>(src);
                alwaysLower = alwaysLower && sounding < static_cast<int64_t>(tgt);
            }
        }
        check(produced >= 10, "a végigjárt forrás–cél párokra készül korlát-lépés");
        check(allValid, "minden korlátérték átmegy a valódi beállítás-ellenőrzésen (nem lesz belőle 0 = korlát nélkül)");
        check(neverBelowSource, "a korlát mellett szóló ráta mindig a forrás fölött marad");
        check(alwaysLower, "a korlát mindig ténylegesen csökkenti a célrátát");
    }

    // max_rate 384 kHz fölött: a felmintavételezési lépések végén, és a motor is számít.
    {
        Facts f = base;
        f.player.sourceRate = 44100;
        f.player.targetRate = 705600;
        f.player.threadsInUse = 2;
        f.outputRate = 705600;
        check(buildOptions(kSiteDecoder, f).find(StepId::MaxRate) == nullptr,
              "705,6 kHz, libsoxr, aktív modulok: a 384 kHz-es lépés nem ajánlott (a lánc terhe nagyobb a megtakarításnál)");
        f.player.engine = 1;
        check(buildOptions(kSiteDecoder, f).find(StepId::MaxRate) == nullptr, "FFT64 és aktív modulok mellett sem");
        f.player.engine = 2;
        const Picked m = pick(kSiteDecoder, f, StepId::MaxRate);
        check(m && m->from == 705600 && m->to == 384000, "FFT-DD mellett igen: 705,6 kHz -> 384 kHz-es korlát");
        check(m && m->effects == (kEffectOtherRate | kEffectAudible | kEffectChainOn),
              "címkék: más mintavétel, hallható lehet, bekapcsol a hangzás-lánc");
        check(buildOptions(kSiteDecoder | kSiteDsp, f).find(StepId::MaxRate) == nullptr,
              "ha a hangszál is a tünet helye, FFT-DD mellett sem");

        f.player.engine = 0;
        f.dspModulesActive = false;
        const Picked m2 = pick(kSiteDecoder, f, StepId::MaxRate);
        check(m2 && m2->to == 384000 && m2->effects == (kEffectOtherRate | kEffectAudible),
              "aktív modul nélkül libsoxr-rel is, „bekapcsol a lánc” jelölés nélkül");

        // Sorrend: a rendszerhang kikapcsolása után, a felmintavételezés kikapcsolása előtt.
        f.systemAudioOn = true;
        f.live = f.player;
        f.live.sourceRate = 48000;
        f.live.targetRate = 768000;
        const OptionList l = buildOptions(kSiteDecoder | kSiteBridge, f);
        const int iLive = indexOf(l, StepId::LiveOff), iMax = indexOf(l, StepId::MaxRate), iOff = indexOf(l, StepId::UpsampleOff);
        check(iLive >= 0 && iMax > iLive && iOff > iMax, "384 kHz fölött: live_off, utána a korlát, a végén a kikapcsolás");
        const Option* m3 = l.find(StepId::MaxRate);
        check(m3 && m3->paths == (kPathPlayer | kPathLive), "a közös korlát mindkét futó utat érinti");
    }
    {
        // 384 kHz-en belül a korlát megelőzi a rendszerhang kikapcsolását.
        Facts f = base;
        f.player.active = false;
        f.systemAudioOn = true;
        f.live = base.player;
        f.live.sourceRate = 48000;
        f.live.targetRate = 384000;
        f.live.threadsInUse = 1;
        const OptionList l = buildOptions(kSiteBridge, f);
        check(indexOf(l, StepId::TwoThreads) == 0, "híd: az első a két szál (a hídban az automatikus mód egy szál)");
        const int iMax = indexOf(l, StepId::MaxRate), iLive = indexOf(l, StepId::LiveOff), iOff = indexOf(l, StepId::UpsampleOff);
        check(iMax >= 0 && iLive > iMax && iOff > iLive, "híd: korlát, live_off, kikapcsolás sorrend");
        check(l.find(StepId::Tier) == nullptr, "híd: a fokozat nem segít (K2)");
        f.systemAudioOn = false;
        check(buildOptions(kSiteBridge, f).find(StepId::LiveOff) == nullptr, "live_off csak bekapcsolt rendszerhang-felmintavételezésnél");
    }

    // tier: csak a hangszálnak, névvel azonosítható fokozatnál, 384 kHz-ig.
    {
        Facts f = base;
        f.outputRate = 192000;
        const Picked t = pick(kSiteDsp, f, StepId::Tier);
        check(t && t->from == static_cast<int64_t>(Tier::Best) && t->to == static_cast<int64_t>(Tier::Balanced) &&
                  t->effects == kEffectAudible,
              "dsp hely, Legjobb: fokozat Legjobb -> Kiegyensúlyozott, „hallható lehet”");
        f.tier = Tier::Balanced;
        const Picked t2 = pick(kSiteHelper, f, StepId::Tier);
        check(t2 && t2->to == static_cast<int64_t>(Tier::Low), "helper hely, Kiegyensúlyozott -> Kis gépigény");
        f.tier = Tier::Low;
        check(buildOptions(kSiteDsp, f).find(StepId::Tier) == nullptr, "Kis gépigény alatt nincs lejjebb");
        f.tier = Tier::Custom;
        check(buildOptions(kSiteDsp, f).find(StepId::Tier) == nullptr, "„egyéni” fokozatnál nincs fokozat-lépés");
        f.tier = Tier::Best;
        f.outputRate = 705600;
        check(buildOptions(kSiteDsp, f).find(StepId::Tier) == nullptr, "384 kHz fölött nincs fokozat-lépés (a lánc nem fut)");
        f.outputRate = 0;
        check(buildOptions(kSiteDsp, f).find(StepId::Tier) == nullptr, "ismeretlen kimeneti rátánál nincs fokozat-lépés");
        f.outputRate = 192000;
        check(buildOptions(kSiteDecoder, f).find(StepId::Tier) == nullptr, "dekódoló helyre nincs fokozat-lépés (M4)");
    }

    // dsp hely: korlát, (élő úton) live_off, fokozat; az átalakítás lépései nem.
    {
        Facts f = base;
        f.player.sourceRate = 48000;
        f.player.targetRate = 384000;
        f.outputRate = 384000;
        f.systemAudioOn = true;
        f.live = f.player;
        const OptionList l = buildOptions(kSiteDsp, f);
        check(l.size() == 3 && l[0].id == StepId::MaxRate && l[1].id == StepId::LiveOff && l[2].id == StepId::Tier,
              "dsp hely: korlát, live_off, fokozat");
        f.live.active = false;
        check(buildOptions(kSiteDsp, f).find(StepId::LiveOff) == nullptr, "dsp hely, a híd nem fut: nincs live_off");
        check(buildOptions(kSiteDsp, f).find(StepId::UpsampleOff) == nullptr, "dsp helyre nincs felmintavételezés-kikapcsolás");
    }

    // Üres lista és a kikapcsolt felmintavételezés.
    {
        Facts f = base;
        f.player.active = false; // pl. DSD -> PCM: nincs állítható átalakítás
        check(buildOptions(kSiteDecoder, f).empty(), "ha nem fut átalakítás, a lista üres („Nincs alkalmazható könnyítés”)");
        f = base;
        f.upsampleOn = false;
        check(buildOptions(kSiteDecoder, f).find(StepId::UpsampleOff) == nullptr, "kikapcsolt felmintavételezést nem lehet kikapcsolni");
    }

    // Visszaigazolás a futó értékekből.
    {
        Facts f = base;
        Option e;
        e.id = StepId::Engine;
        e.hasValue = true;
        e.from = 2;
        e.to = 1;
        e.paths = kPathPlayer;
        f.player.engine = 2;
        check(!optionInEffect(e, f), "motor: a régi értékkel futó adatfolyam nem visszaigazolás");
        f.player.engine = 1;
        check(optionInEffect(e, f), "motor: az új értékkel futó adatfolyam visszaigazolás");
        // Nem fut adatfolyam (megállított lejátszó): a BEÍRT beállítás a visszaigazolás (9.8 K2).
        f.player.active = false;
        check(!optionInEffect(e, f), "motor: adatfolyam nélkül, ismeretlen beállítással nincs visszaigazolás");
        f.engineSetting = 2;
        check(!optionInEffect(e, f), "motor: adatfolyam nélkül a régi beállítás nem visszaigazolás");
        f.engineSetting = 1;
        check(optionInEffect(e, f), "motor: adatfolyam nélkül a beírt beállítás a visszaigazolás");
        f.player.active = true;
        f.player.engine = 2;
        check(!optionInEffect(e, f), "motor: futó adatfolyamnál a beírt beállítás kevés, a futó érték dönt");

        Option two;
        two.id = StepId::TwoThreads;
        two.paths = kPathPlayer;
        f = base;
        check(!optionInEffect(two, f), "két szál: a futó adatfolyam egy szálon megy");
        f.player.threadsInUse = 2;
        check(optionInEffect(two, f), "két szál: a futó adatfolyam két szálon megy");
        f = base;
        f.player.active = false;
        check(!optionInEffect(two, f), "két szál: adatfolyam nélkül, automatikus beállítással nincs visszaigazolás");
        f.upsampleThreadsSetting = 2;
        check(optionInEffect(two, f), "két szál: adatfolyam nélkül a beírt beállítás a visszaigazolás");

        Option cap;
        cap.id = StepId::MaxRate;
        cap.hasValue = true;
        cap.from = 176400;
        cap.to = 96000;
        cap.paths = kPathPlayer;
        f = base;
        check(!optionInEffect(cap, f), "korlát: a futó cél még a régi");
        f.player.targetRate = 88200;
        check(optionInEffect(cap, f), "korlát: a futó cél a korláton belül (44,1-es család: 88,2 kHz)");
        f = base;
        f.player.active = false;
        check(!optionInEffect(cap, f), "korlát: adatfolyam nélkül, korlát nélküli beállítással nincs visszaigazolás");
        f.maxRateSetting = 192000;
        check(!optionInEffect(cap, f), "korlát: adatfolyam nélkül a nagyobb korlát nem visszaigazolás");
        f.maxRateSetting = 96000;
        check(optionInEffect(cap, f), "korlát: adatfolyam nélkül a beírt korlát a visszaigazolás");

        Option lo;
        lo.id = StepId::LiveOff;
        lo.paths = kPathLive;
        f = base;
        f.live.active = true;
        check(!optionInEffect(lo, f), "live_off: amíg a híd alakít, nem hat");
        f.systemAudioOn = true;
        check(!optionInEffect(lo, f), "live_off: amíg a híd alakít, nem hat");
        f.live.active = false;
        check(!optionInEffect(lo, f), "live_off: a híd áll (pl. szünet), de a beállítás még be van kapcsolva: nem visszaigazolás");
        f.systemAudioOn = false;
        check(optionInEffect(lo, f), "live_off: a beállítás ki van kapcsolva és a híd leállt");

        Option ti;
        ti.id = StepId::Tier;
        ti.hasValue = true;
        ti.to = static_cast<int64_t>(Tier::Balanced);
        f = base;
        check(!optionInEffect(ti, f), "fokozat: még a régi");
        f.tier = Tier::Balanced;
        check(optionInEffect(ti, f), "fokozat: az új");

        Option off;
        off.id = StepId::UpsampleOff;
        off.paths = kPathPlayer;
        f = base;
        check(!optionInEffect(off, f), "kikapcsolás: még fut az átalakítás");
        f.player.active = false;
        check(!optionInEffect(off, f), "kikapcsolás: nem fut átalakítás, de a beállítás még be van kapcsolva: nem visszaigazolás");
        f.upsampleOn = false;
        check(optionInEffect(off, f), "kikapcsolás: a beállítás ki van kapcsolva és nem fut átalakítás");

        Option pre;
        pre.id = StepId::Preload;
        f = base;
        f.preloadOn = true;
        check(!optionInEffect(pre, f), "előbetöltés: nincs alkalmazási állapota (nem ezen az úton igazolódik vissza)");
    }
}

void testOwnerDecisions98() {
    std::printf("[12] A 3b döntései (9.8): bezárás a snooze üzenettel, beírt beállítás, előbetöltés a listán...\n");
    {
        // K1: `resolved` állapotban a snooze üzenet bezárás (-> ok), 30 perces némítás nélkül.
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        check(s.run(clean(), 36).phase == Phase::Resolved, "resolved elérve");
        check(s.pol.snoozeOrDismiss(s.now()), "resolved: a snooze üzenet elfogadva");
        check(s.pol.last().phase == Phase::Ok, "resolved: bezárás után ok (nem snoozed)");
        // Nincs némítás: az újabb tartós akadozás azonnal javaslatot hoz.
        s.facts.player.threadsInUse = 1;
        check(reachOverload(s).phase == Phase::Overload, "bezárás után a figyelés él (nincs 30 perces némítás)");
        // Minden más állapotban „Most nem”.
        check(s.pol.snoozeOrDismiss(s.now()) && s.pol.last().phase == Phase::Snoozed, "overload: a snooze üzenet „Most nem”");
        Sim a(baseFacts());
        reachOverload(a);
        a.pol.requestApply(StepId::TwoThreads, 0, a.now());
        check(!a.pol.snoozeOrDismiss(a.now()) && a.pol.phase() == Phase::Applying, "alkalmazás közben nem fogadható el");
    }
    {
        // K2: megállított lejátszónál a beírt beállítás a visszaigazolás; a figyelés csak szóló hangnál lép.
        Sim s(baseFacts());
        reachOverload(s);
        check(s.pol.requestApply(StepId::MaxRate, 96000, s.now()) == ApplyResult::Accepted, "a korlát elfogadva");
        s.facts.player.active = false;     // a felhasználó közben megállította a zenét
        s.facts.applyBusy = true;          // a motor még ír
        s.facts.maxRateSetting = 96000;
        check(s.step(silent()).phase == Phase::Applying, "amíg a motor dolgozik az átállításon, nincs visszaigazolás");
        s.facts.applyBusy = false;
        const Decision& d = s.step(silent());
        check(d.phase == Phase::Observe && d.event == Event::ApplyConfirmed, "zene nélkül a beírt beállítás a visszaigazolás");
        check(d.observeSecLeft == 35, "a figyelés teljes hossza van hátra");
        const Decision& dq = s.run(silent(), 300);
        check(dq.phase == Phase::Observe && dq.observeSecLeft == 35 && dq.event == Event::None,
              "hang nélkül a figyelés áll (nincs hibaesemény, nincs resolved)");
        s.facts.player.active = true;
        s.facts.player.targetRate = 88200;
        const Decision& dr = s.run(clean(), 35);
        check(dr.phase == Phase::Resolved, "a következő indítás után, 35 hangot adó másodperccel resolved");
    }
    {
        // K2 ellenpróba: ha a beállítás nincs beírva, zene nélkül is lejár a határidő.
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::MaxRate, 96000, s.now());
        s.facts.player.active = false;
        const Decision& d = s.run(silent(), 10);
        check(d.phase == Phase::Overload && d.event == Event::ApplyFailed, "beírt beállítás nélkül 10 s után hibaesemény");
    }
    {
        // A motor nem tudta beírni a lépést: az állapot azonnal visszaáll, esemény nélkül.
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::MaxRate, 96000, s.now());
        s.pol.abortApply(s.now());
        check(s.pol.last().phase == Phase::Overload && s.pol.last().where == Where::Decoder && s.pol.last().event == Event::None,
              "megszakított alkalmazás: overload, a hely megmarad");
        const Decision& d = s.step(badT1());
        check(d.phase == Phase::Overload && d.badSec30 == 4 && d.options.find(StepId::MaxRate) != nullptr,
              "az ablak visszajött, a javaslat újra látszik");
        s.pol.abortApply(s.now());
        check(s.pol.phase() == Phase::Overload, "nem applying állapotban a megszakítás nem hat");
    }
    {
        // K3: tartós `io` akadozás helyi fájlnál: a lista egyetlen eleme az előbetöltés, `watch` mellett.
        Sim s(baseFacts());
        s.step(badT1(100));
        s.run(clean(), 2);
        s.step(badT1(100));
        s.run(clean(), 2);
        const Decision& d = s.step(badT1(100));
        check(d.phase == Phase::Watch && d.where == Where::Io && d.sustained, "io hely, tartósan: watch");
        check(d.options.size() == 1 && d.options[0].id == StepId::Preload && !d.options[0].hasValue,
              "a lista egyetlen eleme az előbetöltés, érték nélkül");
        check(!d.legacy.warn, "a régi sáv ettől nem jelenik meg");
        check(s.pol.requestApply(StepId::TwoThreads, 0, s.now()) == ApplyResult::NotOffered, "más lépés itt nem kérhető");
        check(s.pol.requestApply(StepId::Preload, 0, s.now()) == ApplyResult::Accepted, "az előbetöltés elfogadva");
        check(s.pol.phase() == Phase::Watch && s.pol.last().options.empty() && !s.pol.last().preloadHint,
              "nincs applying / observe: az állapot marad, a lépés lekerül a listáról");
        check(s.pol.requestApply(StepId::Preload, 0, s.now()) == ApplyResult::NotOffered, "másodszor már nem kérhető");
        s.facts.preloadOn = true; // a motor bekapcsolta
        const Decision& d2 = s.step(badT1(100));
        check(d2.phase == Phase::Watch && d2.options.empty() && !d2.preloadHint, "bekapcsolt előbetöltésnél nincs több javaslat");
    }
    {
        // K3 határai: hálózati forrásnál, nem tartós akadozásnál és más helynél nincs előbetöltés-javaslat.
        Facts f = baseFacts();
        f.localFile = false;
        Sim s(f);
        s.step(badT1(100));
        s.run(clean(), 2);
        s.step(badT1(100));
        s.run(clean(), 2);
        const Decision& d = s.step(badT1(100));
        check(d.where == Where::Io && d.sustained && d.options.empty(), "hálózati forrás: nincs javaslat");
        check(s.pol.requestApply(StepId::Preload, 0, s.now()) == ApplyResult::NotOffered, "hálózati forrás: nem kérhető");

        Sim one(baseFacts());
        const Decision& d1 = one.step(badT1(100));
        check(d1.phase == Phase::Watch && d1.where == Where::Io && d1.options.empty(), "egyetlen rossz másodperc: nincs javaslat");

        Sim own(baseFacts());
        const Decision& d3 = reachOverload(own);
        check(d3.options.find(StepId::Preload) == nullptr, "saját túlterhelésnél az előbetöltés nincs a listán");
        check(own.pol.requestApply(StepId::Preload, 0, own.now()) == ApplyResult::NotOffered, "overload alatt nem kérhető");
    }
}

void testLegacyFields() {
    std::printf("[10] Régi mezők: warn, recentUnderruns, step...\n");

    // A `step` a mai advise() létra változatlanul: összevetés a valódi régi kóddal.
    {
        bool allEqual = true;
        int cases = 0;
        const std::array<audioopt::UpsampleRule, 2> rules{ audioopt::UpsampleRule::Off, audioopt::UpsampleRule::Double };
        for (const auto rule : rules) {
            for (const unsigned cores : { 2u, 4u, 8u }) {
                for (const int threads : { 0, 1, 2 }) {
                    for (const int precision : { 20, 24, 28, 32 }) {
                        for (const uint32_t target : { 96000u, 192000u, 352800u, 384000u, 768000u }) {
                            audioopt::AudioOptions o;
                            o.upsampleRule = rule;
                            o.upsampleThreads = threads;
                            o.upsamplePrecision = precision;
                            const load::Advice old = load::advise(load::Snapshot{ 0.0, 0.0, 1 }, load::Config{}, o, cores, target);
                            Facts f;
                            f.upsampleOn = rule != audioopt::UpsampleRule::Off;
                            f.cores = cores;
                            f.upsampleThreadsSetting = threads;
                            f.precisionSetting = precision;
                            f.legacyCurrentTarget = target;
                            for (const Where w : { Where::Decoder, Where::Bridge, Where::Mixed }) {
                                ++cases;
                                allEqual = allEqual &&
                                           same(legacyStepName(legacyStepFor(w, true, f)), load::stepName(old.step));
                            }
                        }
                    }
                }
            }
        }
        check(cases == 2 * 3 * 3 * 4 * 5 * 3 && allEqual, "decoder / bridge / mixed helyen a step a valódi régi létrával egyezik (1080 eset)");
    }
    {
        Facts f = baseFacts();
        f.legacyCurrentTarget = 384000;
        check(legacyStepFor(Where::Dsp, true, f) == LegacyStep::LowerTarget, "dsp hely, cél > 192 kHz: lower_target");
        f.legacyCurrentTarget = 192000;
        check(legacyStepFor(Where::Dsp, true, f) == LegacyStep::None, "dsp hely, cél 192 kHz: none");
        f.legacyCurrentTarget = 384000;
        check(legacyStepFor(Where::Helper, true, f) == LegacyStep::None && legacyStepFor(Where::System, true, f) == LegacyStep::None &&
                  legacyStepFor(Where::Io, true, f) == LegacyStep::None && legacyStepFor(Where::None, true, f) == LegacyStep::None,
              "helper, system, io és ismeretlen hely: none");
        check(legacyStepFor(Where::Decoder, false, f) == LegacyStep::None, "figyelmeztetés nélkül: none");
    }

    // warn: csak overload állapotban és recentUnderruns > 0 mellett.
    {
        Sim s(baseFacts());
        const Decision& d = reachOverload(s);
        check(d.legacy.warn && d.legacy.recentUnderruns == 3 && d.legacy.step == LegacyStep::TwoThreads,
              "túlterhelésnél: warn, recentUnderruns = 3, step = two_threads");
        const Decision& d9 = s.run(silent(), 9);
        check(d9.phase == Phase::Overload && d9.legacy.recentUnderruns == 1 && d9.legacy.warn,
              "9 s szünet után az utolsó rossz másodperc még 10 s-on belül van: warn");
        const Decision& d10 = s.step(silent());
        check(d10.phase == Phase::Overload && d10.legacy.recentUnderruns == 0, "10 s után a recentUnderruns 0 (a régi szöveg igaz marad)");
        check(!d10.legacy.warn && d10.legacy.step == LegacyStep::None, "recentUnderruns = 0 mellett a warn hamis és a step none");
    }
    {
        Sim s(baseFacts());
        s.facts.advisorEnabled = false;
        const Decision& d = reachOverload(s);
        check(d.phase == Phase::Overload && !d.options.empty(), "kikapcsolt figyelmeztetésnél a mérés és az állapot tovább él");
        check(!d.legacy.warn && d.legacy.step == LegacyStep::None, "de a régi warn hamis");
    }
    {
        // dsp hely a régi mezőkben: csak lower_target.
        Facts f = baseFacts();
        f.legacyCurrentTarget = 384000;
        Sim s(f);
        s.step(badT3(900));
        s.run(clean(), 2);
        s.step(badT3(900));
        s.run(clean(), 2);
        const Decision& d = s.step(badT3(900));
        check(d.phase == Phase::Overload && d.where == Where::Dsp && d.legacy.warn && d.legacy.step == LegacyStep::LowerTarget,
              "dsp túlterhelés: warn, step = lower_target");
    }
}

void testStateMachineDetails() {
    std::printf("[11] T4, előjelzés, hiszterézis, elévülés, a figyelés kimenetei, nevek...\n");

    // T4: azonnali jel, a hely a segédszál, hányadtól függetlenül.
    {
        Sim s(baseFacts());
        Tick t = clean();
        t.t4 = 1;
        t.helperFallback = true;
        const Decision& d = s.step(t);
        check(d.phase == Phase::Overload && d.where == Where::Helper && d.sites == kSiteHelper, "T4: azonnal overload, a hely helper");
        check(d.helperFallbackActive, "a reteszelt IIR-tartalék jelzője átmegy");
        check(d.options.find(StepId::Tier) != nullptr && d.options.find(StepId::TwoThreads) == nullptr,
              "helper helyre a fokozat jár, a két szál nem");
        const Decision& d29 = s.run(clean(), 29);
        check(d29.phase == Phase::Overload, "amíg a T4 az ablakban van, az állapot marad");
        const Decision& d30 = s.step(clean());
        check(d30.phase == Phase::Watch, "a T4 kiesése után (és 20 s-on túl) watch");

        Sim s2(baseFacts());
        Tick ts = clean();
        ts.t4 = 1;
        ts.settling = true;
        check(s2.step(ts).phase == Phase::Ok, "beállás alatti T4 nem számít");
    }

    // Előjelzés tünet nélkül: 10 másodperc >= 0,85; hiszterézissel old.
    {
        Sim s(baseFacts());
        const Decision& d9 = s.run(clean(900), 9);
        check(d9.phase == Phase::Ok && !d9.prewarn, "9 másodperc 0,9-es hányaddal: még ok");
        const Decision& d10 = s.step(clean(900));
        check(d10.phase == Phase::Watch && d10.prewarn && d10.where == Where::Decoder, "10 másodperc után watch, a hely a dekódoló");
        check(d10.badSec30 == 0 && d10.options.empty() && !d10.legacy.warn, "az előjelzés nem ad javaslatot: tünet nélkül nincs sáv");
        check(nearEq(d10.reserveDecoder.value, 0.1), "a mért tartalék 0,1");
        const Decision& dmid = s.run(clean(800), 30);
        check(dmid.prewarn, "0,75 és 0,85 között az előjelzés megmarad (hiszterézis)");
        const Decision& dc9 = s.run(clean(500), 9);
        check(dc9.prewarn, "9 hideg másodperc után még él");
        const Decision& dc10 = s.step(clean(500));
        check(!dc10.prewarn, "10 hideg másodperc után megszűnik");
        const Decision& dlong = s.run(clean(990), 200);
        check(dlong.phase == Phase::Watch && dlong.options.empty(), "tünet nélkül a legnagyobb hányad sem lesz overload");
    }

    // A sáv legalább 20 s-ig látszik, és a hely közben nem ugrik nem saját helyre.
    {
        Sim s(baseFacts());
        reachOverload(s);
        const Decision& d = s.run(badT3(100), 4); // 4 system szavazat a 3 decoder ellen
        check(d.phase == Phase::Overload && isOwnPlace(d.where) && !d.options.empty(),
              "20 s-on belül a sáv megmarad, és a hely nem ugrik nem saját helyre");
        const Decision& d2 = s.run(badT3(100), 16);
        check(d2.phase == Phase::Watch && d2.where == Where::System && d2.options.empty(),
              "20 s után, ha a többség már nem saját hely: watch, system");
    }

    // Kilépési hiszterézis: belépni 3 rossz másodperc kell, maradni 2 is elég.
    {
        Sim s(baseFacts());
        reachOverload(s);                       // rossz másodperc a 0., 2., 5. másodpercben
        const Decision& d31 = s.run(clean(), 26); // a 31. másodperc: a 0. már kiesett, kettő maradt
        check(d31.phase == Phase::Overload && d31.badSec30 == 2, "két rossz másodperccel az állapot még marad");
        const Decision& d32 = s.step(clean());
        check(d32.phase == Phase::Watch && d32.badSec30 == 1, "egy rossz másodpercnél watch");
    }

    // Elévülés: hosszú szünet után a régi akadozásról nem állítunk semmit.
    {
        Sim s(baseFacts());
        reachOverload(s);
        const Decision& d = s.run(silent(), 297);
        check(d.phase == Phase::Overload && d.badSec30 == 2, "szünetben a sáv megmarad, amíg a rossz másodpercek el nem évülnek");
        const Decision& d2 = s.step(silent());
        check(d2.phase == Phase::Watch && d2.badSec30 == 1, "5 perc után a régi rossz másodpercek elévülnek: a sáv eltűnik");
        const Decision& d3 = s.run(silent(), 3);
        check(d3.badSec30 == 0, "végül az ablak kiürül");
    }

    // A figyelés kimenetei.
    {
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        s.step(clean());
        const Decision& dg = s.run(badT1(), 5);
        check(dg.phase == Phase::Observe && dg.badSec30 == 0, "az átállítás utáni 5 s beállás tünete nem számít");
        s.step(badT1());
        s.step(clean());
        s.step(badT1());
        s.run(clean(), 2);
        const Decision& d = s.step(badT1());
        check(d.phase == Phase::Overload && d.event == Event::StillStuttering, "ha a figyelés alatt újra tartós: overload, „még mindig akadozik”");
        check(!d.options.empty() && d.options[0].id == StepId::MaxRate, "a következő javaslat jön (a két szál már fut)");
    }
    {
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        s.step(clean());
        s.run(clean(), 10);
        s.step(badT1());
        const Decision& d = s.run(clean(), 24);
        check(d.phase == Phase::Watch && d.event == Event::None, "egy rossz másodperc a figyelés alatt: a végén watch, nem resolved");
    }
    {
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        const Decision& d = s.run(clean(), 36);
        check(d.phase == Phase::Resolved, "tiszta figyelés: resolved");
        const Decision& d59 = s.run(clean(), 59);
        check(d59.phase == Phase::Resolved, "resolved 59 tiszta másodpercig marad");
        check(s.step(clean()).phase == Phase::Ok, "60 után ok");

        Sim s2(baseFacts());
        reachOverload(s2);
        s2.pol.requestApply(StepId::TwoThreads, 0, s2.now());
        s2.facts.player.threadsInUse = 2;
        s2.run(clean(), 36);
        s2.pol.dismiss();
        check(s2.pol.last().phase == Phase::Ok, "resolved bezárása: ok");

        Sim s3(baseFacts());
        reachOverload(s3);
        s3.pol.requestApply(StepId::TwoThreads, 0, s3.now());
        s3.facts.player.threadsInUse = 2;
        s3.run(clean(), 36);
        check(s3.step(badT1()).phase == Phase::Watch, "resolved után új rossz másodperc: watch");
    }
    {
        // Kívülről jövő beállításváltás a figyelés alatt megszakítja a figyelést.
        Sim s(baseFacts());
        reachOverload(s);
        s.pol.requestApply(StepId::TwoThreads, 0, s.now());
        s.facts.player.threadsInUse = 2;
        s.step(clean());
        s.pol.notifyLoadSettingsChanged();
        check(s.pol.last().phase == Phase::Ok && s.pol.last().options.empty(), "beállításváltás: ok, a korábbi mérés érvényét veszti");
    }

    // Nevek: a protokoll (5.1) szövegei, a valódi fokozat- és lépésnevekkel összevetve.
    {
        check(same(phaseName(Phase::Ok), "ok") && same(phaseName(Phase::Watch), "watch") && same(phaseName(Phase::Overload), "overload") &&
                  same(phaseName(Phase::Applying), "applying") && same(phaseName(Phase::Observe), "observe") &&
                  same(phaseName(Phase::Resolved), "resolved") && same(phaseName(Phase::Snoozed), "snoozed"),
              "phase nevek");
        check(same(whereName(Where::Decoder), "decoder") && same(whereName(Where::Bridge), "bridge") && same(whereName(Where::Dsp), "dsp") &&
                  same(whereName(Where::Helper), "helper") && same(whereName(Where::Io), "io") && same(whereName(Where::System), "system") &&
                  same(whereName(Where::Mixed), "mixed") && same(whereName(Where::None), ""),
              "where nevek");
        check(same(stepIdName(StepId::TwoThreads), "two_threads") && same(stepIdName(StepId::Engine), "engine") &&
                  same(stepIdName(StepId::MaxRate), "max_rate") &&
                  same(stepIdName(StepId::LiveOff), "live_off") && same(stepIdName(StepId::Tier), "tier") &&
                  same(stepIdName(StepId::UpsampleOff), "upsample_off") && same(stepIdName(StepId::Preload), "preload"),
              "lépésazonosítók");
        bool precisionName = false;
        for (int v = 0; v <= static_cast<int>(StepId::Preload); ++v) {
            if (same(stepIdName(static_cast<StepId>(v)), "precision")) precisionName = true;
        }
        check(!precisionName, "nincs „precision” lépésazonosító (9.5 b)");
        check(same(tierName(Tier::Best), liveq::tierName(liveq::kTierBest)) && same(tierName(Tier::Balanced), liveq::tierName(liveq::kTierBalanced)) &&
                  same(tierName(Tier::Low), liveq::tierName(liveq::kTierLow)),
              "a fokozatnevek a valódi fokozatnevekkel egyeznek");
        check(static_cast<int>(Tier::Best) == liveq::kTierBest && static_cast<int>(Tier::Balanced) == liveq::kTierBalanced &&
                  static_cast<int>(Tier::Low) == liveq::kTierLow && static_cast<int>(Tier::Custom) == liveq::kTierNone,
              "a fokozatok értékei a valódi fokozatokéval egyeznek");
        check(same(legacyStepName(LegacyStep::TwoThreads), load::stepName(load::Step::TwoThreads)) &&
                  same(legacyStepName(LegacyStep::Precision24), load::stepName(load::Step::Precision24)) &&
                  same(legacyStepName(LegacyStep::LowerTarget), load::stepName(load::Step::LowerTarget)) &&
                  same(legacyStepName(LegacyStep::UpsampleOff), load::stepName(load::Step::UpsampleOff)) &&
                  same(legacyStepName(LegacyStep::None), load::stepName(load::Step::None)),
              "a régi step nevei a valódi régi nevekkel egyeznek");
        check(kMaxDspRateHz == audioopt::kMaxDspRate, "a lánc legnagyobb rátája a valódi állandóval egyezik");
        bool ladderValid = true;
        for (const uint32_t cap : kCapLadderHz) ladderValid = ladderValid && capSurvivesSanitize(cap);
        check(ladderValid, "a korlát-létra minden eleme érvényes upsampleMaxRate érték");
    }
}

} // namespace

int main() {
    std::printf("=== test_overload: a túlterhelés-tanácsadó döntési logikája ===\n");
    testPause();
    testSingleBurst();
    testSpreadOverload();
    testExclusions();
    testObserveOnlyAudibleSeconds();
    testApply();
    testUndoAndSnooze();
    testAttribution();
    testOptionRanking();
    testLegacyFields();
    testStateMachineDetails();
    testOwnerDecisions98();
    std::printf("\nEredmény: %d OK, %d HIBA\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
