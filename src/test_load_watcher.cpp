/**
 * @file test_load_watcher.cpp
 * @brief Egységtesztek a túlterhelés-figyelőhöz (include/load_watcher.hpp, 3a-2 lépés).
 *
 * A tesztek a valódi Watcher-t futtatják, benne a valódi buildOverloadTickInput()-tal és OverloadPolicy-val. A
 * forrásolvasót és az órát a teszt adja (halmozott pillanatképeket léptet, ahogy a motor számlálói nőnek), így a
 * szál CPU-órája nem kell hozzá. A JSON-t a motor valódi olvasója (mini_json.hpp) elemzi; a régi 12 mező formátumát a
 * valódi load::Tracker::json() kimenetével veti össze. Valódi szál és valós óra csak a szál élettartamának tesztjében
 * van: az állapotra vár (bő időkorláttal), pontos ütemhosszt nem ellenőriz.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "audio_options.hpp"
#include "load_advisor.hpp"
#include "load_watcher.hpp"
#include "mini_json.hpp"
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

bool has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

/** A híd kimeneti rátája a tesztekben: 2 ms = 768 keret. */
constexpr uint32_t kBridgeOutRate = 384000;

/** Egy ütem leírása. A hányadok ezrelékben (700 = 0,7); negatív: a szál nem dolgozott (a hányad érvénytelen). */
struct Step {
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
    int dsp0 = 100;             // hangszál, megosztott út
    int dsp1 = -1;              // hangszál, a lejátszó saját kimenete
    int helper0 = -1;           // konvolver-segédszál, megosztott út
    int helper1 = -1;           // konvolver-segédszál, a lejátszó saját lánca
    int helperAudioPm = 1000;   // a segédszálas modul hangideje az ütem ezrelékében
    uint64_t dtMs = 1000;
};

void addThread(ThreadCpuSnapshot& s, int permille, uint64_t dtMs) {
    if (permille < 0) return; // a szál nem dolgozott: sem hangidő, sem CPU-idő
    s.audioTimeNs += dtMs * 1'000'000ULL;
    s.cpuTimeNs += static_cast<uint64_t>(permille) * dtMs * 1000ULL;
}

/** Egy modul egy szintjének munkája: hangidő (ns) és CPU-idő (ns) közvetlenül. */
void addHelperRaw(HelperModulesCpuSnapshot& h, size_t module, uint64_t audioNs, uint64_t cpuNs) {
    h.modules[module].audioTimeNs += audioNs;
    h.modules[module].levelCpuNs[0] += cpuNs;
}

void addHelper(HelperModulesCpuSnapshot& h, int permille, uint64_t dtMs, int audioPm) {
    if (permille < 0) return;
    const uint64_t audioNs = dtMs * 1000ULL * static_cast<uint64_t>(audioPm);
    addHelperRaw(h, kHelperConvolver, audioNs, audioNs / 1000ULL * static_cast<uint64_t>(permille));
}

/** Kiinduló tények: a lejátszó 44,1 -> 176,4 kHz-re alakít libsoxr-rel, 28 biten, egy szálon; 8 mag. */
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
    f.advisorEnabled = true;
    f.upsampleOn = true;
    f.upsampleThreadsSetting = 0;
    f.precisionSetting = 28;
    f.legacyCurrentTarget = 176400;
    return f;
}

/**
 * Próbapad: a motor helyett ad forrásolvasót, órát és CPU-százalékot a valódi Watcher-nek. A `s` a motor halmozott
 * számlálóinak felel meg; a step() hozzáadja egy ütem munkáját, és lefuttat egy valódi tickOnce()-t.
 */
struct Rig {
    WatchSample s;
    uint64_t now = 5'000'000;
    double cpu = 0.0;
    int readerCalls = 0;
    Watcher w;

    explicit Rig(const Facts& f = baseFacts(), double thresholdPct = 30.0)
        : w([this] { ++readerCalls; return s; }, thresholdPct, Tuning{}, [this] { return cpu; }) {
        s.facts = f;
        s.ctx.bridgeOutRateHz = kBridgeOutRate;
    }

    Published tick(uint64_t dtMs = 1000) {
        now += dtMs;
        w.tickOnce(now);
        return w.published();
    }

    Published step(const Step& t) {
        s.ctx.playerPlaying = t.playing;
        s.symptoms.playerUnderruns += t.t1;
        s.symptoms.lagUnderrunFrames += t.lagFrames;
        s.symptoms.inputOverrunFrames += t.overrunFrames;
        if (t.bridge) s.symptoms.inFrames += 48 * t.dtMs;
        s.symptoms.lateAudioPeriods += t.t3;
        s.symptoms.helperStops += t.t4;
        addThread(s.decoderCpu.primary, t.decoder, t.dtMs);
        if (t.decoderWorker > 0) s.decoderCpu.worker.cpuTimeNs += static_cast<uint64_t>(t.decoderWorker) * t.dtMs * 1000ULL;
        addThread(s.bridgeCpu.primary, t.bridgeRatio, t.dtMs);
        addThread(s.dspCpu[0], t.dsp0, t.dtMs);
        addThread(s.dspCpu[1], t.dsp1, t.dtMs);
        addHelper(s.helperCpu[0], t.helper0, t.dtMs, t.helperAudioPm);
        addHelper(s.helperCpu[1], t.helper1, t.dtMs, t.helperAudioPm);
        return tick(t.dtMs);
    }

    Published run(const Step& t, int n) {
        Published p;
        for (int i = 0; i < n; ++i) p = step(t);
        return p;
    }

    /** Az induláskori beállás (az első ütem és az utána következő settleSec másodperc) átlépése tiszta ütemekkel. */
    void warm(const Step& t = Step{}, int n = 8) { run(t, n); }

    std::string json(const LegacyLive& live = LegacyLive{}) const { return w.json(live); }
};

Step badT1(int decoderPm = 900) {
    Step t;
    t.decoder = decoderPm;
    t.t1 = 2;
    return t;
}

Step badT3(int dsp0, int dsp1) {
    Step t;
    t.dsp0 = dsp0;
    t.dsp1 = dsp1;
    t.t3 = 1;
    return t;
}

/** A json() kimenetének (",\"loadAdvisor\":{...}") elemzése a motor valódi olvasójával; a `loadAdvisor` objektumot adja. */
bool parseAdvisor(const std::string& fragment, json::Value& advisor) {
    if (fragment.empty() || fragment[0] != ',') return false;
    json::Value root;
    if (!json::parse("{" + fragment.substr(1) + "}", root)) return false;
    const json::Value* la = root.get("loadAdvisor");
    if (!la || la->type != json::Value::Type::Object) return false;
    advisor = *la;
    return true;
}

/**
 * Soha ki nem mehető kulcsok: a telefonos app foglalt nevei (terv 5.4) és a belső jelző. A `v` képességjelző csak
 * bekapcsolva (setAnnounceV2) mehet ki; az `applied` / `appliedAt` csak akkor, ha a hívó átadja a töredéket. A
 * tesztek, amelyek ezt a segédet hívják, egyiket sem kapcsolják be.
 */
void checkNoForbidden(const std::string& j, const char* label) {
    static const char* const kForbidden[] = { "\"v\"", "\"applied\"", "\"appliedAt\"", "\"active\"", "\"why\"",
                                              "\"stepText\"", "\"preloadHint\"", "\"la_action\"" };
    bool clean = true;
    for (const char* k : kForbidden) clean = clean && !has(j, k);
    check(clean, label);
}

/**
 * Csak az ismert kulcsok szerepelnek-e (a 12 régi és az újak), a `reserve` alatt csak a három hely, az `options`
 * és az `applied` elemeiben csak `id`, `from`, `to`. Az `options` csak `overload` és `watch` mellett, az
 * `observeSec` csak `observe` mellett szerepelhet.
 */
void checkOnlyKnownKeys(const json::Value& la, const char* label) {
    static const std::set<std::string> kKeys{ "cpu", "sustainedSec", "threshold", "underruns", "recentUnderruns", "warn",
                                              "step", "cores", "threads", "dspBypassed", "affinity", "coreApplied",
                                              "v", "phase", "where", "badSec30", "reserve", "sustained", "helperFallback",
                                              "options", "applied", "appliedAt", "observeSec" };
    static const std::set<std::string> kReserve{ "decoder", "bridge", "dsp" };
    static const std::set<std::string> kStepKeys{ "id", "from", "to" };
    static const std::set<std::string> kStepIds{ "two_threads", "engine", "max_rate", "live_off", "tier", "upsample_off",
                                                 "preload" };
    bool ok = true;
    for (const auto& kv : la.obj) ok = ok && kKeys.count(kv.first) == 1;
    const std::string phase = la.get("phase") ? la.get("phase")->str : std::string();
    for (const char* listName : { "options", "applied" }) {
        const json::Value* list = la.get(listName);
        if (!list) continue;
        ok = ok && list->type == json::Value::Type::Array;
        for (const json::Value& st : list->arr) {
            ok = ok && st.type == json::Value::Type::Object && st.get("id") && kStepIds.count(st.get("id")->str) == 1;
            for (const auto& kv : st.obj) ok = ok && kStepKeys.count(kv.first) == 1;
            ok = ok && (st.get("from") != nullptr) == (st.get("to") != nullptr);
        }
    }
    if (la.get("options")) ok = ok && (phase == "overload" || phase == "watch");
    if (la.get("observeSec")) ok = ok && phase == "observe";
    if (const json::Value* r = la.get("reserve")) {
        ok = ok && r->type == json::Value::Type::Object && !r->obj.empty();
        for (const auto& kv : r->obj) {
            ok = ok && kReserve.count(kv.first) == 1 && kv.second.type == json::Value::Type::Number &&
                 kv.second.num >= 0.0 && kv.second.num <= 1.0;
        }
    }
    check(ok, label);
}

/** A régi 12 mező mai formátuma (load_advisor.hpp, Tracker::json), a záró kapcsos zárójel nélkül. */
std::string legacyPrefix(double cpu, double sustained, double threshold, uint64_t underruns, uint64_t recent, bool warn,
                         const char* step, int threads, bool dspBypassed, int coreApplied) {
    char buf[400];
    std::snprintf(buf, sizeof(buf),
                  ",\"loadAdvisor\":{\"cpu\":%.1f,\"sustainedSec\":%.0f,\"threshold\":%.0f,\"underruns\":%llu,"
                  "\"recentUnderruns\":%llu,\"warn\":%s,\"step\":\"%s\",\"cores\":%u,\"threads\":%d,"
                  "\"dspBypassed\":%s,\"affinity\":%s,\"coreApplied\":%d",
                  cpu, sustained, threshold, static_cast<unsigned long long>(underruns),
                  static_cast<unsigned long long>(recent), warn ? "true" : "false", step, logicalCores(), threads,
                  dspBypassed ? "true" : "false", affinitySupported() ? "true" : "false", coreApplied);
    return buf;
}

// 1. A json() csak olvas: akárhány hívás két ütem között nem lépteti az állapotot.
void testJsonOnlyReads() {
    std::printf("[1] A json() és a reportJson() csak olvas\n");
    Rig r;
    r.cpu = 55.0;
    r.warm();
    r.run(badT1(), 2);
    const Published before = r.w.published();
    const int callsBefore = r.readerCalls;
    const std::string first = r.json();
    const std::string report = r.w.reportJson();
    bool same = true;
    for (int i = 0; i < 100; ++i) {
        same = same && r.json() == first && r.w.reportJson() == report;
    }
    const Published after = r.w.published();
    check(same, "100 hívás ugyanazt a szöveget adja");
    check(r.readerCalls == callsBefore, "a json() nem hívja a forrásolvasót");
    check(r.w.ticks() == before.tick && after.tick == before.tick, "az ütemszámláló nem lép");
    check(after.decision.badSec30 == before.decision.badSec30 && after.decision.badSec30 == 2, "a rossz másodpercek száma nem változik");
    check(nearEq(after.sustainedSec, before.sustainedSec) && nearEq(after.cpuPct, 55.0), "a CPU-mezők nem változnak");
    check(after.decision.legacy.recentUnderruns == before.decision.legacy.recentUnderruns, "a recentUnderruns nem változik");
    checkNoForbidden(first, "nincs tiltott kulcs");
}

// 2. A kimenet érvényes JSON a leghosszabb esetben is (nincs csonkolás).
void testJsonValidLongest() {
    std::printf("[2] Érvényes JSON a leghosszabb esetben\n");
    Facts f = baseFacts();
    f.upsampleThreadsSetting = 2;
    f.precisionSetting = 24;
    f.legacyCurrentTarget = 384000; // a régi létra: lower_target (a leghosszabb lépésnév egyike)
    Rig r(f);
    r.cpu = 100.0;
    r.s.ctx.helperFallbackActive = true;
    Step busy;
    busy.bridge = true;
    busy.bridgeRatio = 250;
    r.warm(busy);
    Step bad = busy;
    bad.decoder = 900;
    bad.t1 = 3;
    const Published p = r.run(bad, 40);
    check(p.decision.phase == Phase::Overload && p.decision.where == Where::Decoder, "túlterhelés a dekódolónál");
    check(p.decision.badSec30 == 30, "az ablak tele van rossz másodperccel");

    LegacyLive live;
    live.underrunsTotal = UINT64_MAX;
    live.dspBypassed = true;
    live.threadsInUse = 2;
    live.coreApplied = 2147483647;
    const std::string j = r.json(live);
    std::printf("    minta: %s\n", j.c_str());
    json::Value la;
    const bool ok = parseAdvisor(j, la);
    check(ok, "a kimenet érvényes JSON");
    if (!ok) return;
    checkOnlyKnownKeys(la, "csak ismert kulcsok");
    checkNoForbidden(j, "nincs tiltott kulcs");
    check(la.get("phase") && la.get("phase")->str == "overload", "phase = overload");
    check(la.get("where") && la.get("where")->str == "decoder", "where = decoder");
    check(la.get("badSec30") && nearEq(la.get("badSec30")->num, 30.0), "badSec30 = 30");
    const json::Value* res = la.get("reserve");
    check(res && res->get("decoder") && nearEq(res->get("decoder")->num, 0.10, 0.005), "reserve.decoder = 0,10");
    check(res && res->get("bridge") && nearEq(res->get("bridge")->num, 0.75, 0.005), "reserve.bridge = 0,75");
    check(res && res->get("dsp") && nearEq(res->get("dsp")->num, 0.90, 0.005), "reserve.dsp = 0,90");
    check(la.get("sustained") && la.get("sustained")->type == json::Value::Type::Bool && la.get("sustained")->b, "sustained = true");
    check(la.get("helperFallback") && la.get("helperFallback")->b, "helperFallback = true");
    check(la.get("warn") && la.get("warn")->b, "warn = true");
    check(la.get("step") && la.get("step")->str == "lower_target", "step = lower_target");
    check(la.get("recentUnderruns") && nearEq(la.get("recentUnderruns")->num, 10.0), "recentUnderruns = 10 (az utolsó 10 másodperc)");
    check(la.get("underruns") && la.get("underruns")->num > 1.8e19, "a legnagyobb számláló is belefér");
    check(la.get("coreApplied") && nearEq(la.get("coreApplied")->num, 2147483647.0), "coreApplied megvan (a régi utolsó mező)");
    check(la.get("cpu") && nearEq(la.get("cpu")->num, 100.0), "cpu = 100");
    check(!j.empty() && j.back() == '}', "a kimenet lezárt");
}

// 3. A 12 régi mező neve, típusa és sorrendje: a kimenet eleje bájtra a mai formátum.
void testLegacyPrefix() {
    std::printf("[3] A régi 12 mező bájtra a mai formátum\n");
    {
        // Friss állapotban a valódi régi Tracker kimenetével egyezik (csak az új mezők jönnek utána).
        audioopt::AudioOptions o;
        Tracker old(30.0);
        const std::string oldJson = old.json(o, 176400, 7, true, 2, 3);
        Rig r;
        LegacyLive live{ 7, true, 2, 3 };
        const std::string j = r.json(live);
        check(!oldJson.empty() && oldJson.back() == '}', "a régi kimenet lezárt objektum");
        check(j == oldJson.substr(0, oldJson.size() - 1) + ",\"phase\":\"ok\"}", "friss állapot: régi kimenet + phase");
    }
    {
        Rig r;
        r.cpu = 42.5;
        r.warm(Step{}, 6); // az első ütem dt-je 0, utána 5 x 1 s a küszöb fölött
        LegacyLive live{ 7, true, 2, 3 };
        const std::string j = r.json(live);
        const std::string want = legacyPrefix(42.5, 5.0, 30.0, 7, 0, false, "none", 2, true, 3);
        check(j.compare(0, want.size(), want) == 0, "értékekkel: a kimenet eleje a mai formátum");
        check(j.compare(want.size(), std::string::npos, ",\"phase\":\"ok\",\"reserve\":{\"decoder\":0.80,\"dsp\":0.90}}") == 0,
              "az új mezők a coreApplied után jönnek");
    }
    {
        // Túlterhelésnél is: a régi mezők új szabály szerinti értékei ugyanabban a formátumban és sorrendben.
        Rig r;
        r.warm();
        const Published p = r.run(badT1(), 8);
        LegacyLive live{ 123456789012345ULL, false, 1, -1 };
        const std::string j = r.json(live);
        const std::string want = legacyPrefix(0.0, 0.0, 30.0, 123456789012345ULL, p.decision.legacy.recentUnderruns,
                                              p.decision.legacy.warn, legacyStepName(p.decision.legacy.step), 1, false, -1);
        check(p.decision.legacy.warn && p.decision.legacy.recentUnderruns == 8, "8 rossz másodperc, warn igaz");
        check(j.compare(0, want.size(), want) == 0, "túlterhelésnél: a kimenet eleje a mai formátum");
        static const char* const kOrder[] = { "\"cpu\":", "\"sustainedSec\":", "\"threshold\":", "\"underruns\":",
                                              "\"recentUnderruns\":", "\"warn\":", "\"step\":", "\"cores\":", "\"threads\":",
                                              "\"dspBypassed\":", "\"affinity\":", "\"coreApplied\":", "\"phase\":",
                                              "\"where\":", "\"badSec30\":", "\"reserve\":", "\"sustained\":" };
        size_t pos = 0;
        bool ordered = true;
        for (const char* k : kOrder) {
            const size_t at = j.find(k, pos);
            ordered = ordered && at != std::string::npos;
            if (at != std::string::npos) pos = at + 1;
        }
        check(ordered, "a kulcsok sorrendje: 12 régi, utána az újak");
    }
}

// 4. Mezőszabályok.
void testFieldRules() {
    std::printf("[4] Mezőszabályok\n");
    {
        Rig r;
        r.warm();
        const std::string j = r.json();
        json::Value la;
        check(parseAdvisor(j, la), "ok állapot: érvényes JSON");
        checkOnlyKnownKeys(la, "ok állapot: csak ismert kulcsok");
        checkNoForbidden(j, "ok állapot: nincs tiltott kulcs");
        check(la.get("phase") && la.get("phase")->str == "ok", "ok állapot: phase = ok");
        check(!la.get("where") && !la.get("badSec30") && !la.get("sustained") && !la.get("helperFallback"),
              "ok állapot: nincs where, badSec30, sustained, helperFallback");
        const json::Value* res = la.get("reserve");
        check(res && res->get("decoder") && res->get("dsp") && !res->get("bridge"), "a reserve csak a dolgozó szálakat tartalmazza");
    }
    {
        // Semmi nem dolgozik: a reserve teljesen kimarad.
        Rig r;
        Step idle;
        idle.playing = false;
        idle.decoder = -1;
        idle.dsp0 = -1;
        r.warm(idle);
        const std::string j = r.json();
        json::Value la;
        check(parseAdvisor(j, la) && !la.get("reserve"), "tétlen motor: nincs reserve");
        check(la.get("phase") && la.get("phase")->str == "ok", "tétlen motor: phase = ok");
    }
    {
        // Egy rossz másodperc: watch, megállapított hellyel.
        Rig r;
        r.warm();
        const Published p = r.step(badT1());
        const std::string j = r.json();
        json::Value la;
        check(p.decision.phase == Phase::Watch, "egy rossz másodperc: watch");
        check(parseAdvisor(j, la) && la.get("phase") && la.get("phase")->str == "watch", "watch: phase = watch");
        check(la.get("where") && la.get("where")->str == "decoder", "watch: where = decoder");
        check(la.get("badSec30") && nearEq(la.get("badSec30")->num, 1.0), "watch: badSec30 = 1");
        check(!la.get("sustained"), "watch, egy rossz másodperc: nincs sustained");
        checkNoForbidden(j, "watch: nincs tiltott kulcs");
    }
    {
        // Rossz másodperc mérhető hányad nélkül: nincs megállapított hely, a where kimarad.
        Rig r;
        r.warm();
        Step t;
        t.decoder = -1;
        t.t1 = 1;
        r.step(t);
        json::Value la;
        check(parseAdvisor(r.json(), la) && la.get("phase") && la.get("phase")->str == "watch", "hely nélkül: watch");
        check(!la.get("where") && la.get("badSec30") && nearEq(la.get("badSec30")->num, 1.0), "hely nélkül: nincs where, van badSec30");
    }
    {
        // Tartós akadozás alacsony hányaddal: io hely, tájékoztató (sustained), javaslat és warn nélkül.
        Rig r;
        r.warm();
        const Published p = r.run(badT1(100), 12);
        const std::string j = r.json();
        json::Value la;
        check(p.decision.phase == Phase::Watch && p.decision.where == Where::Io, "io hely: watch marad");
        check(parseAdvisor(j, la) && la.get("where") && la.get("where")->str == "io", "io hely: where = io");
        check(la.get("sustained") && la.get("sustained")->b, "io hely: sustained = true");
        check(la.get("warn") && !la.get("warn")->b && la.get("step") && la.get("step")->str == "none", "io hely: nincs warn, nincs lépés");
        checkNoForbidden(j, "io hely: nincs tiltott kulcs");
    }
    {
        // T4 reteszelés: a helperFallback tünet nélkül is kimegy.
        Rig r;
        r.s.ctx.helperFallbackActive = true;
        r.warm();
        json::Value la;
        check(parseAdvisor(r.json(), la) && la.get("helperFallback") && la.get("helperFallback")->b, "helperFallback = true");
        check(la.get("phase") && la.get("phase")->str == "ok", "helperFallback mellett a phase ok maradhat");
    }
}

// 5. Két forrás: a nagyobbik megy tovább, nem az összeg (dsp és helper).
void testTwoSources() {
    std::printf("[5] Két forrás: a nagyobbik, nem az összeg\n");
    {
        Rig r;
        r.warm();
        Step t;
        t.dsp0 = 400;
        t.dsp1 = 500;
        Published p = r.run(t, 3);
        check(p.ratios.dsp.valid && nearEq(p.ratios.dsp.ratioMax, 0.5), "dsp 0,4 és 0,5: a hányad 0,5 (nem 0,9)");
        check(p.decision.reserveDsp.valid && nearEq(p.decision.reserveDsp.value, 0.5), "reserve.dsp = 0,5");
        check(has(r.json(), "\"dsp\":0.50}"), "a JSON-ban reserve.dsp = 0.50");
        check(has(r.w.reportJson(), "\"dsp\":0.50"), "a hibajelentésben dsp = 0.50");
        t.dsp0 = 600;
        t.dsp1 = 200;
        p = r.run(t, 2);
        check(nearEq(p.ratios.dsp.ratioMax, 0.6), "fordítva: 0,6 és 0,2 -> 0,6");
        t.dsp0 = -1;
        t.dsp1 = 350;
        p = r.run(t, 2);
        check(p.ratios.dsp.valid && nearEq(p.ratios.dsp.ratioMax, 0.35), "csak a második forrás dolgozik: az övé");
        t.dsp0 = -1;
        t.dsp1 = -1;
        p = r.run(t, 2);
        check(!p.ratios.dsp.valid && !p.decision.reserveDsp.valid, "egyik sem dolgozik: nincs dsp hányad");
    }
    {
        // Tulajdonítás: 0,4 és 0,5 mellett a T3 helye `mixed`; az összeg (0,9) tévesen `dsp` volna.
        Rig r;
        r.warm();
        const Published p = r.run(badT3(400, 500), 12);
        check(p.decision.phase == Phase::Overload, "tartós T3 közepes hányaddal: overload");
        check(p.decision.where == Where::Mixed, "a hely mixed (nem dsp)");
    }
    {
        Rig r;
        Step t;
        t.helper0 = 300;
        t.helper1 = 450;
        r.warm(t);
        const Published p = r.run(t, 5);
        check(p.ratios.helper.valid && nearEq(p.ratios.helper.ratioMax, 0.45, 1e-6), "helper 0,30 és 0,45: a hányad 0,45 (nem 0,75)");
        check(p.decision.reserveDsp.valid && nearEq(p.decision.reserveDsp.value, 0.55, 1e-6), "reserve.dsp a nagyobbik (helper) hányadból: 0,55");
        check(has(r.w.reportJson(), "\"helper\":0.45"), "a hibajelentésben helper = 0.45");
    }
    {
        ThreadLoadRatio a, b;
        a.valid = true;
        a.ratioMax = 0.2;
        b.ratioMax = 9.0; // érvénytelen: nem számít
        check(largerRatio(a, b).valid && nearEq(largerRatio(a, b).ratioMax, 0.2), "largerRatio: az érvénytelen nem nyer");
        check(!largerRatio(ThreadLoadRatio{}, ThreadLoadRatio{}).valid, "largerRatio: két érvénytelenből érvénytelen");
    }
}

/** A változás ütemétől számítva 4 rossz ütem kizárva (az észlelés utáni 3 másodpercbe belelógnak), az 5. számít. */
void expectSettle(Rig& r, const Step& bad, const char* label) {
    bool excluded = true;
    for (int i = 0; i < 4; ++i) {
        const Published p = r.step(bad);
        excluded = excluded && p.settling && p.decision.badSec30 == 0 && p.decision.phase == Phase::Ok;
    }
    const Published p = r.step(bad);
    const bool counted = !p.settling && p.decision.badSec30 == 1;
    if (!excluded) std::printf("    (%s: a beállás alatti rossz másodperc beszámított)\n", label);
    if (!counted) std::printf("    (%s: a beállás után a rossz másodperc nem számított)\n", label);
    check(excluded && counted, label);
}

// 6. Beállás: a kulcs minden eleme külön kizárást indít; a híd előtöltése alatt él.
void testSettle() {
    std::printf("[6] Beállás\n");
    {
        // Ellenpróba: változás nélkül a rossz másodperc azonnal számít.
        Rig r;
        r.warm();
        const Published p = r.step(badT1());
        check(!p.settling && p.decision.badSec30 == 1, "változás nélkül nincs kizárás");
    }
    {
        // Indulás: az első ütemtől számítva is beállás.
        Rig r;
        expectSettle(r, badT1(), "indulás");
    }
    struct KeyCase {
        const char* label;
        std::function<void(SettleKey&)> change;
    };
    const std::vector<KeyCase> cases{
        { "kulcs: a lejátszó beállási számlálója", [](SettleKey& k) { ++k.playerEpoch; } },
        { "kulcs: az adatfolyam mintavétele", [](SettleKey& k) { k.streamRate = 96000; } },
        { "kulcs: kizárólagos mód", [](SettleKey& k) { k.exclusive = true; } },
        { "kulcs: a híd bekapcsolt", [](SettleKey& k) { k.bridgeOn = true; } },
        { "kulcs: a híd forrásrátája", [](SettleKey& k) { k.bridgeSrcRate = 48000; } },
        { "kulcs: a híd célrátája", [](SettleKey& k) { k.bridgeDstRate = 192000; } },
        { "kulcs: a híd motorja", [](SettleKey& k) { k.bridgeEngine = 1; } },
        { "kulcs: a gráf mintavétele", [](SettleKey& k) { k.graphRate = 96000; } },
        { "kulcs: a kimeneti eszköz", [](SettleKey& k) { k.outputDevice = 42; } },
        { "kulcs: a lánc újraépülése", [](SettleKey& k) { ++k.chainEpoch; } },
    };
    for (const KeyCase& c : cases) {
        Rig r;
        r.warm();
        c.change(r.s.settleKey);
        expectSettle(r, badT1(), c.label);
    }
    {
        // A lejátszó Playing állapotba lép (szünet után): beállás.
        Rig r;
        r.warm();
        Step paused;
        paused.playing = false;
        paused.decoder = -1;
        r.run(paused, 2);
        expectSettle(r, badT1(), "a lejátszó Playing állapotba lép");
    }
    {
        // A híd előtöltése: amíg tart és jön bemenet, a T2 nem számít; utána igen.
        Rig r;
        Step live;
        live.playing = false;
        live.decoder = -1;
        live.bridge = true;
        live.bridgeRatio = 200;
        r.warm(live);
        Step bad = live;
        bad.lagFrames = 4000; // 10,4 ms hiány 384 kHz-en: T2
        r.s.bridgePrefilling = true;
        bool excluded = true;
        for (int i = 0; i < 3; ++i) {
            const Published p = r.step(bad);
            excluded = excluded && p.settling && p.decision.badSec30 == 0;
        }
        check(excluded, "előtöltés alatt a T2 nem számít");
        r.s.bridgePrefilling = false;
        const Published p = r.step(bad);
        check(!p.settling && p.decision.badSec30 == 1, "előtöltés után a T2 számít");
    }
    {
        // Bemenet nélkül álló (soha fel nem töltött) híd nem zárja ki a lejátszó másodperceit.
        Rig r;
        r.warm();
        r.s.bridgePrefilling = true;
        const Published p = r.step(badT1());
        check(!p.settling && p.decision.badSec30 == 1, "bemenet nélküli híd nem kizárás");
    }
    {
        // A forrásolvasó saját kizárása (TickContext) is él.
        Rig r;
        r.warm();
        r.s.ctx.exclusions.settling = true;
        Published p = r.step(badT1());
        check(p.settling && p.decision.badSec30 == 0, "a forrásolvasó kérte: kizárva");
        r.s.ctx.exclusions.settling = false;
        p = r.step(badT1());
        check(!p.settling && p.decision.badSec30 == 1, "a kérés megszűnt: számít");
    }
}

// 7. Ütemkihagyás (> 2,5 s): az ablak elvész, türelmi idő indul, a simító ablak újraindul.
void testTickGap() {
    std::printf("[7] Ütemkihagyás\n");
    Rig r;
    Step withHelper;
    withHelper.helper0 = 300;
    r.warm(withHelper);
    Step bad = badT1();
    bad.helper0 = 300;
    Published p = r.run(bad, 2);
    check(p.decision.badSec30 == 2 && p.ratios.helper.valid, "két rossz másodperc az ablakban, a helper hányad mérhető");
    Step gap = withHelper;
    gap.dtMs = 5000;
    p = r.step(gap);
    check(p.decision.badSec30 == 0, "az ablak elveszett");
    check(!p.ratios.helper.valid, "a simító ablak újraindult (egy pillanatképből nincs hányad)");
    bool grace = true;
    for (int i = 0; i < 3; ++i) {
        p = r.step(bad);
        grace = grace && p.decision.badSec30 == 0;
    }
    check(grace, "a türelmi idő alatt a rossz másodperc nem számít");
    check(p.ratios.helper.valid && nearEq(p.ratios.helper.ratioMax, 0.3, 1e-6), "a helper hányad újra mérhető");
    p = r.step(bad);
    check(p.decision.badSec30 == 1, "a türelmi idő után számít");
    // Pont a határon (2,5 s) még nem ütemkihagyás.
    Rig r2;
    r2.warm();
    r2.run(badT1(), 2);
    Step edge;
    edge.dtMs = 2500;
    p = r2.step(edge);
    check(p.decision.badSec30 == 2, "2,5 s még nem ütemkihagyás");
}

// 8. Simítás: lökésszerűen dolgozó segédszál mellett a helper hányad a 3 ütemes ablakkal stabil.
void testSmoothing() {
    std::printf("[8] A helper hányad simítása\n");
    {
        // A legnagyobb szint másodpercenként felváltva 5 és 7 alkalommal fut (átlag 6): az átlagos hányad 0,80.
        // Egy ütemből 0,667 / 0,933 jönne ki (a 0,85-ös előjelzési küszöb két oldalán), három ütemből 0,756 / 0,844.
        Rig r;
        const uint64_t perRunNs = 800'000'000ULL / 6;
        double lo = 1e9, hi = 0.0;
        bool valid = true, calm = true;
        for (int i = 0; i < 50; ++i) {
            addHelperRaw(r.s.helperCpu[0], kHelperConvolver, 1'000'000'000ULL, perRunNs * ((i % 2) ? 7 : 5));
            const Published p = r.step(Step{});
            if (i < 10) continue; // az induláskori beállás és az ablak feltöltése
            valid = valid && p.ratios.helper.valid;
            lo = std::min(lo, p.ratios.helper.ratioMax);
            hi = std::max(hi, p.ratios.helper.ratioMax);
            calm = calm && p.decision.phase == Phase::Ok && !p.decision.prewarn;
        }
        check(valid, "5 / 7 futás: a hányad végig mérhető");
        check(lo > 0.74 && hi < 0.85, "5 / 7 futás: a hányad 0,74 és 0,85 között marad (egy ütemből 0,67 / 0,93 volna)");
        check(calm, "5 / 7 futás: nincs előjelzés");
    }
    {
        // A terv szélső esete: felváltva 0 és 12 futás (átlag 6, hányad 0,30). Egy ütemből 0 / 0,60 jönne ki.
        Rig r;
        double lo = 1e9, hi = 0.0;
        for (int i = 0; i < 40; ++i) {
            addHelperRaw(r.s.helperCpu[0], kHelperConvolver, 1'000'000'000ULL, (i % 2) ? 600'000'000ULL : 0ULL);
            const Published p = r.step(Step{});
            if (i < 10) continue;
            lo = std::min(lo, p.ratios.helper.ratioMax);
            hi = std::max(hi, p.ratios.helper.ratioMax);
        }
        check(lo > 0.19 && hi < 0.41, "0 / 12 futás: a hányad 0,2 és 0,4 között marad (soha nem 0 vagy 0,6)");
    }
    {
        // Rövid hangidejű modul nem dönt: 0,1 s hang 0,3 s CPU-idővel (3,0-s hányad) kimarad, a teljes idejű modul dönt.
        HelperModulesCpuSnapshot prev, curr;
        addHelperRaw(curr, kHelperConvolver, 100'000'000ULL, 300'000'000ULL);
        addHelperRaw(curr, kHelperSubFir, 1'000'000'000ULL, 200'000'000ULL);
        ThreadLoadRatio x = helperWindowRatio(prev, curr, 1000);
        check(x.valid && nearEq(x.ratioMax, 0.2), "a 10 %-nyi hangot feldolgozó modul nem dönt");
        check(nearEq(computeCpuRatio(prev, curr).ratioMax, 3.0), "ellenpróba: az ablak nélküli számítás 3,0-t adna");
        HelperModulesCpuSnapshot curr2;
        addHelperRaw(curr2, kHelperConvolver, 300'000'000ULL, 300'000'000ULL);
        addHelperRaw(curr2, kHelperSubFir, 1'000'000'000ULL, 200'000'000ULL);
        x = helperWindowRatio(prev, curr2, 1000);
        check(x.valid && nearEq(x.ratioMax, 1.0), "a 30 %-nyi hangot feldolgozó modul már dönt");
        HelperModulesCpuSnapshot curr3;
        addHelperRaw(curr3, kHelperConvolver, 100'000'000ULL, 300'000'000ULL);
        check(!helperWindowRatio(prev, curr3, 1000).valid, "ha csak rövid hangidejű modul van, nincs hányad");
        // A figyelőn át is: a rövid ideig futó modul nem ad hányadot, a reserve.dsp a hangszálé marad.
        Rig r;
        Step t;
        t.helper0 = 3000;
        t.helperAudioPm = 100;
        r.warm(t);
        const Published p = r.run(t, 4);
        check(!p.ratios.helper.valid && nearEq(p.decision.reserveDsp.value, 0.9), "a figyelőn át: nincs helper hányad, reserve.dsp = 0,9");
    }
}

// 9. Régi mezők: a CPU-százalék önmagában nem riaszt; rossz másodpercekkel igen.
void testLegacyWarn() {
    std::printf("[9] A warn nem függ a CPU-százaléktól\n");
    Rig r;
    r.cpu = 100.0;
    Published p = r.run(Step{}, 40);
    check(nearEq(p.cpuPct, 100.0) && p.sustainedSec >= 20.0, "100 % CPU, tartósan a küszöb fölött (a régi szabály riasztana)");
    check(p.decision.phase == Phase::Ok && !p.decision.legacy.warn, "rossz másodperc nélkül: ok, a warn hamis");
    std::string j = r.json();
    check(has(j, "\"cpu\":100.0,") && has(j, "\"warn\":false,\"step\":\"none\""), "a JSON-ban: cpu 100.0, warn false, step none");
    r.cpu = 0.0;
    p = r.run(badT1(), 8);
    check(p.decision.phase == Phase::Overload && p.decision.legacy.warn, "rossz másodpercekkel: overload, a warn igaz");
    j = r.json();
    check(has(j, "\"cpu\":0.0,\"sustainedSec\":0,"), "a CPU közben 0 %");
    check(has(j, "\"recentUnderruns\":8,\"warn\":true,\"step\":\"two_threads\""), "a JSON-ban: recentUnderruns 8, warn true, step two_threads");
    // A rossz másodpercek elmúltával a recentUnderruns 10 valós másodperc alatt elfogy, és a warn megszűnik.
    p = r.run(Step{}, 10);
    check(p.decision.legacy.recentUnderruns == 0 && !p.decision.legacy.warn, "10 tiszta másodperc után a warn hamis");
}

// 10. loadAdvisor = false: a mérés és a phase megy tovább, a warn hamis.
void testAdvisorOff() {
    std::printf("[10] Kikapcsolt tanácsadó\n");
    Facts f = baseFacts();
    f.advisorEnabled = false;
    Rig r(f);
    r.warm();
    const Published p = r.run(badT1(), 8);
    check(p.decision.phase == Phase::Overload && p.decision.where == Where::Decoder && p.decision.badSec30 == 8,
          "a mérés és a phase megy tovább");
    check(!p.decision.legacy.warn && p.decision.legacy.step == LegacyStep::None, "a warn hamis, a lépés none");
    const std::string j = r.json();
    check(has(j, "\"warn\":false,\"step\":\"none\"") && has(j, "\"phase\":\"overload\",\"where\":\"decoder\",\"badSec30\":8"),
          "a JSON-ban: warn false, phase overload");
}

/** Várakozás állapotra, bő időkorláttal (terhelés alatt is elég). */
bool waitFor(const std::function<bool()>& pred, int timeoutSec = 10) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSec);
    while (!pred()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

// 11. A figyelő szál élettartama és a leállítási sorrend.
void testThread() {
    std::printf("[11] A figyelő szál élettartama\n");
    {
        // Indítás, legalább 3 ütem, leállítás; újraindítás; a destruktor futó szállal is tisztán leáll.
        std::atomic<int> calls{0};
        Watcher w([&calls] { calls.fetch_add(1); return WatchSample{}; }, 30.0, Tuning{}, [] { return 0.0; });
        w.setTickPeriodMs(5);
        w.stop(); // indítás nélkül is hívható
        check(!w.running() && w.ticks() == 0, "indítás előtt nem fut");
        w.start();
        w.start(); // a második indítás nem csinál semmit
        check(waitFor([&] { return w.ticks() >= 3; }), "a szál ütemez (legalább 3 ütem)");
        // A motorban a híd szála a futó figyelő mellől olvas: a json() és a reportJson() közben is érvényes marad
        bool valid = true;
        int reads = 0;
        const uint64_t from = w.ticks();
        const bool advanced = waitFor([&] {
            json::Value la, root;
            valid = valid && parseAdvisor(w.json(LegacyLive{}), la) && json::parse("{" + w.reportJson() + "}", root) &&
                    la.get("phase") && la.get("phase")->str == "ok";
            ++reads;
            return w.ticks() >= from + 5;
        });
        check(advanced && valid && reads > 0, "futó szál mellett a json() és a reportJson() érvényes marad");
        w.stop();
        check(!w.running(), "stop() után nem fut");
        const uint64_t ticksAtStop = w.ticks();
        check(static_cast<uint64_t>(calls.load()) == ticksAtStop, "ütemenként egy forrásolvasás, a stop() után több nincs");
        w.stop(); // kétszer is hívható
        w.start();
        check(waitFor([&] { return w.ticks() > ticksAtStop; }), "újraindítás után tovább ütemez");
        // nincs stop(): a destruktornak kell leállítania
    }
    {
        // Leállítási sorrend: a stop() megvárja a futó ütemet; a visszatérése után a forrás lebontható.
        auto resource = std::make_unique<std::atomic<int>>(0);
        std::mutex m;
        std::condition_variable cv;
        bool entered = false, release = false;
        Watcher w([&] {
            {
                std::unique_lock<std::mutex> lk(m);
                entered = true;
                cv.notify_all();
                cv.wait(lk, [&] { return release; });
            }
            resource->fetch_add(1); // a forrás, amit a motor a stop() után bont le
            return WatchSample{};
        }, 30.0, Tuning{}, [] { return 0.0; });
        w.setTickPeriodMs(5);
        w.start();
        bool inReader = false;
        {
            std::unique_lock<std::mutex> lk(m);
            inReader = cv.wait_for(lk, std::chrono::seconds(10), [&] { return entered; });
        }
        check(inReader, "az ütem a forrásolvasóban áll");
        std::atomic<bool> stopped{false};
        std::thread stopper([&] {
            w.stop();
            stopped.store(true);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        check(!stopped.load(), "a stop() nem tér vissza, amíg az ütem fut");
        {
            std::lock_guard<std::mutex> lk(m);
            release = true;
        }
        cv.notify_all();
        check(waitFor([&] { return stopped.load(); }), "az ütem végén a stop() visszatér");
        stopper.join();
        check(resource->load() >= 1, "a futó ütem még befejeződött");
        resource.reset(); // a stop() után a forrás lebontható: a forrásolvasó többé nem fut
        check(!w.running(), "a szál leállt");
    }
    {
        // Leállításkor azonnal ébred: 10 perces ütemhossz mellett sem vár a következő ütemig.
        Watcher w([] { return WatchSample{}; }, 30.0, Tuning{}, [] { return 0.0; });
        w.setTickPeriodMs(600'000);
        w.start();
        check(waitFor([&] { return w.ticks() >= 1; }), "az első ütem azonnal lefut");
        std::atomic<bool> stopped{false};
        std::thread stopper([&] {
            w.stop();
            stopped.store(true);
        });
        const bool woke = waitFor([&] { return stopped.load(); });
        check(woke, "a stop() felébreszti a várakozó szálat");
        if (!woke) {
            std::printf("  [HIBA] a figyelő szál nem állt le; a teszt megszakad\n");
            std::fflush(stdout);
            std::_Exit(1); // a beragadt szálra nem lehet várni
        }
        stopper.join();
        check(w.ticks() == 1, "leállításkor nem fut több ütem");
    }
    {
        // A valódi óra monoton, és a használható magok száma értelmes.
        const uint64_t a = watchClockMs();
        const uint64_t b = watchClockMs();
        check(b >= a, "a figyelő órája nem megy visszafelé");
        check(usableCores() >= 1 && usableCores() <= logicalCores(), "a használható magok száma 1 és az összes mag között");
    }
}

// 12. A hibajelentés része: érvényes JSON, a számlálók a forrásolvasó értékei.
void testReportJson() {
    std::printf("[12] Hibajelentés\n");
    {
        Rig r;
        json::Value root;
        const std::string j = r.w.reportJson();
        check(json::parse("{" + j + "}", root) && root.get("load"), "ütem előtt is érvényes JSON");
        const json::Value* l = root.get("load");
        check(l && l->get("phase") && l->get("phase")->str == "ok" && l->get("ratio") && l->get("ratio")->obj.empty(),
              "ütem előtt: phase ok, üres ratio");
    }
    Rig r;
    Step t;
    t.decoder = 200;
    t.decoderWorker = 300;
    r.warm(t);
    r.s.symptoms.playerUnderruns = 11;
    r.s.symptoms.lateAudioPeriods = 22;
    r.s.symptoms.lagUnderrunFrames = 33;
    r.s.symptoms.inputOverrunFrames = 44;
    r.s.symptoms.inFrames = 55;
    r.s.symptoms.helperStops = 66;
    r.s.ctx.helperFallbackActive = true;
    const Published p = r.step(t);
    const std::string j = r.w.reportJson();
    std::printf("    minta: %s\n", j.c_str());
    json::Value root;
    const bool ok = json::parse("{" + j + "}", root) && root.get("load");
    check(ok, "érvényes JSON");
    if (!ok) return;
    const json::Value& l = *root.get("load");
    static const std::set<std::string> kKeys{ "phase", "where", "bad_sec30", "player_underruns", "late_periods",
                                              "bridge_lag_frames", "bridge_overrun_frames", "bridge_in_frames",
                                              "helper_stops", "helper_fallback", "ratio" };
    bool known = l.obj.size() == kKeys.size();
    for (const auto& kv : l.obj) known = known && kKeys.count(kv.first) == 1;
    check(known, "pontosan a rögzített kulcsok (név és útvonal nélkül)");
    const auto num = [&](const char* k) { return l.get(k) ? l.get(k)->num : -1.0; };
    check(nearEq(num("player_underruns"), 11) && nearEq(num("late_periods"), 22) && nearEq(num("bridge_lag_frames"), 33) &&
          nearEq(num("bridge_overrun_frames"), 44) && nearEq(num("bridge_in_frames"), 55) && nearEq(num("helper_stops"), 66),
          "a számlálók a forrásolvasó értékei");
    check(l.get("helper_fallback") && l.get("helper_fallback")->b, "helper_fallback = true");
    check(l.get("phase") && l.get("phase")->str == phaseName(p.decision.phase), "a phase a döntésé");
    check(l.get("where") && l.get("where")->str == whereName(p.decision.where), "a where a döntésé");
    check(nearEq(num("bad_sec30"), p.decision.badSec30) && p.decision.badSec30 == 1, "bad_sec30 a döntésé");
    const json::Value* ratio = l.get("ratio");
    check(ratio && ratio->get("decoder") && nearEq(ratio->get("decoder")->num, 0.30, 1e-9), "ratio.decoder: a nagyobbik szál (0,30)");
    check(ratio && ratio->get("decoder_sum") && nearEq(ratio->get("decoder_sum")->num, 0.50, 1e-9), "ratio.decoder_sum: az összeg (0,50)");
    check(ratio && ratio->get("dsp") && nearEq(ratio->get("dsp")->num, 0.10, 1e-9), "ratio.dsp = 0,10");
    check(ratio && !ratio->get("bridge") && !ratio->get("helper"), "az érvénytelen hányad kimarad");
    check(has(j, "\"decoder\":0.30,\"decoder_sum\":0.50,"), "a hányad két tizedesre kerekítve megy ki");
}

/** A `loadAdvisor.options` azonosítói sorrendben, vesszővel (hiányzó lista: "-"). */
std::string optionIds(const json::Value& la) {
    const json::Value* list = la.get("options");
    if (!list || list->type != json::Value::Type::Array) return "-";
    std::string s;
    for (const json::Value& st : list->arr) {
        if (!s.empty()) s += ',';
        s += st.get("id") ? st.get("id")->str : "?";
    }
    return s;
}

/** Tartós saját túlterhelés a dekódolón (a próbapadon): 8 rossz másodperc. */
Published reachOverload(Rig& r) {
    r.warm();
    return r.run(badT1(), 8);
}

// 13. A 3b parancsai és új mezői: options, applying, observe, resolved, snoozed; események; v.
void testCommands() {
    std::printf("[13] Parancsok és új mezők (3b)\n");
    struct Events {
        std::vector<Event> ev;
        std::vector<StepId> step;
        int count(Event e) const { return static_cast<int>(std::count(ev.begin(), ev.end(), e)); }
    };
    {
        Rig r;
        Events got;
        r.w.setEventHandler([&](Event e, const Option& o) {
            got.ev.push_back(e);
            got.step.push_back(o.id);
        });
        check(r.w.requestApply(StepId::TwoThreads, 0, r.now) == ApplyResult::NotOffered, "ok állapotban: not_offered");
        const Published p = reachOverload(r);
        check(p.decision.phase == Phase::Overload, "túlterhelés elérve");
        json::Value la;
        check(parseAdvisor(r.json(), la), "overload: érvényes JSON");
        checkOnlyKnownKeys(la, "overload: csak ismert kulcsok");
        checkNoForbidden(r.json(), "overload: nincs tiltott kulcs");
        check(optionIds(la) == "two_threads,max_rate,upsample_off", "overload: a javaslatok a rangsor sorrendjében");
        const json::Value& cap = la.get("options")->arr[1];
        check(cap.get("from") && cap.get("from")->num == 176400.0 && cap.get("to") && cap.get("to")->num == 96000.0,
              "max_rate: from a futó cél, to az új korlát (számok)");
        check(!la.get("options")->arr[0].get("to"), "two_threads: érték nélkül");
        check(got.ev.empty(), "eddig nincs esemény");

        // Elutasított kérések nem váltanak állapotot.
        check(r.w.requestApply(StepId::Engine, 1, r.now) == ApplyResult::NotOffered, "listán nem szereplő lépés: not_offered");
        check(r.w.requestApply(StepId::MaxRate, 192000, r.now) == ApplyResult::NotOffered, "más `to` érték: not_offered");
        check(r.w.requestApply(StepId::Preload, 0, r.now) == ApplyResult::NotOffered, "overload alatt előbetöltés: not_offered");
        check(r.w.published().decision.phase == Phase::Overload, "elutasítás után marad overload");

        // Elfogadás: a közzétett állapot azonnal applying (nem kell ütemre várni).
        Option acc;
        check(r.w.requestApply(StepId::MaxRate, 96000, r.now, &acc) == ApplyResult::Accepted, "a listán szereplő lépés elfogadva");
        check(acc.id == StepId::MaxRate && acc.to == 96000 && acc.from == 176400 && (acc.paths & kPathPlayer) != 0,
              "az elfogadott lépés a listáról jön (from, utak)");
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "applying", "azonnal: phase = applying");
        check(la.get("where") && la.get("where")->str == "decoder" && !la.get("options"), "applying: van hely, nincs javaslat");
        checkOnlyKnownKeys(la, "applying: csak ismert kulcsok");
        check(r.w.requestApply(StepId::TwoThreads, 0, r.now) == ApplyResult::Busy, "alkalmazás közben: busy");
        check(!r.w.snoozeOrDismiss(r.now), "alkalmazás közben a snooze nem megy");

        // A futó adatfolyam még a régi: marad applying. Utána az új célráta: observe + esemény.
        r.step(badT1());
        check(r.w.published().decision.phase == Phase::Applying && got.ev.empty(), "visszajelzés nélkül marad applying");
        r.s.facts.player.targetRate = 88200;
        const Published po = r.step(Step{});
        check(po.decision.phase == Phase::Observe, "a futó adatfolyam visszajelzése után observe");
        check(got.count(Event::ApplyConfirmed) == 1 && got.step.back() == StepId::MaxRate, "ApplyConfirmed esemény a lépéssel");
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "observe" && la.get("observeSec") &&
                  la.get("observeSec")->num == 35.0,
              "observe: observeSec = 35 (5 s beállás + 30 s figyelés)");
        checkOnlyKnownKeys(la, "observe: csak ismert kulcsok");

        // 35 tiszta, hangot adó másodperc: resolved + esemény.
        const Published pr = r.run(Step{}, 35);
        check(pr.decision.phase == Phase::Resolved && got.count(Event::Resolved) == 1, "resolved és Resolved esemény");
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "resolved" && !la.get("observeSec") && !la.get("where"),
              "resolved: nincs observeSec és where");
        // K1: a snooze üzenet itt bezárás.
        check(r.w.snoozeOrDismiss(r.now), "resolved: a snooze üzenet elfogadva");
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "ok", "bezárás után azonnal: phase = ok");
    }
    {
        // Határidő: visszajelzés nélkül ApplyFailed esemény, az állapot visszaáll.
        Rig r;
        Events got;
        r.w.setEventHandler([&](Event e, const Option& o) {
            got.ev.push_back(e);
            got.step.push_back(o.id);
        });
        reachOverload(r);
        check(r.w.requestApply(StepId::TwoThreads, 0, r.now) == ApplyResult::Accepted, "a két szál elfogadva");
        r.run(Step{}, 9);
        check(r.w.published().decision.phase == Phase::Applying && got.ev.empty(), "9 s után még applying");
        const Published p = r.step(Step{});
        check(p.decision.phase == Phase::Overload && got.count(Event::ApplyFailed) == 1 && got.step.back() == StepId::TwoThreads,
              "10 s visszajelzés nélkül: ApplyFailed esemény a lépéssel, overload");
        json::Value la;
        check(parseAdvisor(r.json(), la) && optionIds(la).find("two_threads") == 0, "a javaslat újra látszik");
        check(r.w.applyTimeoutMs() == 10'000, "a határidő 10 s");
    }
    {
        // A motor nem tudta beírni: abortApply azonnal visszaállít. Visszavonás: snoozed. Külső váltás: ok.
        Rig r;
        reachOverload(r);
        r.w.requestApply(StepId::TwoThreads, 0, r.now);
        r.w.abortApply(r.now);
        json::Value la;
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "overload" && la.get("where") &&
                  la.get("where")->str == "decoder",
              "megszakítás után azonnal: overload, a hellyel");
        r.w.notifyUndo(r.now);
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "snoozed" && !la.get("options") && !la.get("where"),
              "visszavonás után azonnal: snoozed, sáv nélkül");
        r.run(badT1(), 20);
        check(r.w.published().decision.phase == Phase::Snoozed, "visszavonás után az akadozás nem hoz új javaslatot");
        check(parseAdvisor(r.json(), la) && la.get("warn") && !la.get("warn")->b, "snoozed: a régi sáv sem jelenik meg");
        r.w.notifyLoadSettingsChanged();
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "ok", "terhelést érintő külső váltás: azonnal ok");
        r.run(badT1(), 12);
        check(r.w.published().decision.phase == Phase::Overload, "utána a figyelés újra él");
        check(r.w.snoozeOrDismiss(r.now), "overload: „Most nem” elfogadva");
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "snoozed", "utána snoozed");
    }
    {
        // K2: megállított lejátszónál a beírt beállítás a visszaigazolás; az applyBusy jelző kizárja az írás idejét.
        Rig r;
        Events got;
        r.w.setEventHandler([&](Event e, const Option&) { got.ev.push_back(e); });
        reachOverload(r);
        r.w.requestApply(StepId::MaxRate, 96000, r.now);
        Step idle;
        idle.playing = false;
        idle.decoder = -1;
        idle.dsp0 = -1;
        r.s.facts.player.active = false;
        r.s.facts.maxRateSetting = 96000;
        r.s.facts.applyBusy = true;
        r.step(idle);
        check(r.w.published().decision.phase == Phase::Applying, "amíg a motor ír, nincs visszaigazolás");
        r.s.facts.applyBusy = false;
        r.step(idle);
        check(r.w.published().decision.phase == Phase::Observe && got.count(Event::ApplyConfirmed) == 1,
              "zene nélkül a beírt beállítás visszaigazol");
        r.run(idle, 60);
        json::Value la;
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "observe" && la.get("observeSec")->num == 35.0,
              "hang nélkül a figyelés áll (observeSec nem csökken)");
        check(got.count(Event::ApplyFailed) == 0, "nincs hibaesemény");
    }
    {
        // K3: tartós io akadozás helyi fájlnál: watch + options [preload]; elfogadás után nincs applying.
        Facts f = baseFacts();
        f.localFile = true;
        Rig r(f);
        r.warm();
        r.run(badT1(100), 12);
        json::Value la;
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "watch" && la.get("where")->str == "io",
              "io hely, tartósan: watch");
        check(optionIds(la) == "preload" && la.get("options")->arr[0].obj.size() == 1, "options = [{\"id\":\"preload\"}]");
        check(has(r.json(), "\"options\":[{\"id\":\"preload\"}]"), "a kimenet szó szerint a terv szerinti");
        checkOnlyKnownKeys(la, "io + preload: csak ismert kulcsok");
        checkNoForbidden(r.json(), "io + preload: nincs tiltott kulcs (preloadHint sem)");
        check(la.get("warn") && !la.get("warn")->b, "a régi sáv nem jelenik meg");
        Option acc;
        check(r.w.requestApply(StepId::Preload, 0, r.now, &acc) == ApplyResult::Accepted && acc.id == StepId::Preload,
              "az előbetöltés elfogadva");
        check(parseAdvisor(r.json(), la) && la.get("phase")->str == "watch" && !la.get("options"),
              "elfogadás után azonnal: marad watch, a lista eltűnt");
        r.s.facts.preloadOn = true;
        r.run(badT1(100), 3);
        check(parseAdvisor(r.json(), la) && !la.get("options"), "bekapcsolt előbetöltésnél nincs javaslat");

        Rig net; // hálózati forrás (a próbapad alapja): nincs javaslat
        net.warm();
        net.run(badT1(100), 12);
        check(parseAdvisor(net.json(), la) && la.get("where")->str == "io" && !la.get("options"), "hálózati forrásnál nincs options");
    }
    {
        // Üres lista overload mellett is kimegy („Nincs alkalmazható könnyítés”): a T4 helye helper, lépés nincs rá.
        Facts f = baseFacts();
        f.player.active = false;
        f.upsampleOn = false;
        f.tier = Tier::Custom;
        Rig r(f);
        r.warm();
        Step t;
        t.t4 = 1;
        const Published p = r.step(t);
        json::Value la;
        check(p.decision.phase == Phase::Overload && parseAdvisor(r.json(), la) && la.get("options") &&
                  la.get("options")->type == json::Value::Type::Array && la.get("options")->arr.empty(),
              "overload, alkalmazható lépés nélkül: options = []");
        check(has(r.json(), "\"options\":[]"), "az üres lista szó szerint kimegy");
    }
    {
        // Az `applied` töredék és a `v` képességjelző.
        Rig r;
        r.warm();
        const std::string applied = ",\"applied\":[{\"id\":\"max_rate\",\"from\":176400,\"to\":96000},"
                                    "{\"id\":\"tier\",\"from\":\"best\",\"to\":\"balanced\"}],\"appliedAt\":1765700000";
        const std::string j = r.w.json(LegacyLive{}, applied);
        json::Value la;
        check(parseAdvisor(j, la), "applied töredékkel: érvényes JSON");
        checkOnlyKnownKeys(la, "applied töredékkel: csak ismert kulcsok");
        check(la.get("applied") && la.get("applied")->arr.size() == 2 && la.get("appliedAt") &&
                  la.get("appliedAt")->num == 1765700000.0,
              "az applied és az appliedAt a loadAdvisor objektumban van");
        check(la.get("applied")->arr[1].get("to")->str == "balanced", "a fokozat neve szöveg");
        check(!has(r.json(), "\"applied\"") && !has(r.json(), "\"v\""), "töredék és jelző nélkül egyik sem megy ki");

        r.w.setAnnounceV2(true);
        const std::string jv = r.json();
        check(parseAdvisor(jv, la) && la.get("v") && la.get("v")->num == 2.0, "bekapcsolva: v = 2");
        check(has(jv, "\"coreApplied\":-1,\"v\":2,\"phase\":\"ok\""), "a v a 12 régi mező után, az új mezők elején áll");
        const std::string want = legacyPrefix(0.0, 0.0, 30.0, 0, 0, false, "none", 0, false, -1);
        check(jv.compare(0, want.size(), want) == 0, "a 12 régi mező formátuma a v mellett is változatlan");
        r.w.setAnnounceV2(false);
        check(!has(r.json(), "\"v\""), "kikapcsolva nem megy ki");
    }
    {
        // Valódi szál mellett: a parancsok más szálról hívhatók, az esemény a figyelő szálán, zár nélkül érkezik
        // (a kezelőből a figyelő parancsa és json()-ja is hívható: ha zár alatt futna, itt megakadna).
        std::mutex m;
        std::condition_variable cv;
        bool failed = false;
        std::string jsonInHandler;
        WatchSample sample;
        sample.facts = baseFacts();
        std::atomic<uint64_t> t1{0};
        Tuning tun;
        tun.applyTimeoutMs = 60;   // rövid határidő: a teszt állapotra vár, nem ütemhosszt mér
        tun.settleSec = 0;
        Watcher w(
            [&] {
                WatchSample s = sample;
                // minden ütem rossz másodperc a dekódolón (900 ezrelék), halmozott számlálókkal
                const uint64_t n = t1.fetch_add(1) + 1;
                s.ctx.playerPlaying = true;
                s.symptoms.playerUnderruns = 2 * n;
                s.decoderCpu.primary.audioTimeNs = n * 1'000'000'000ULL;
                s.decoderCpu.primary.cpuTimeNs = n * 900'000'000ULL;
                return s;
            },
            30.0, tun, [] { return 0.0; });
        Watcher* wp = &w;
        w.setEventHandler([&, wp](Event e, const Option&) {
            if (e != Event::ApplyFailed) return;
            wp->notifyLoadSettingsChanged();              // parancs a kezelőből: nem akadhat meg
            const std::string j = wp->json(LegacyLive{});
            std::lock_guard<std::mutex> lk(m);
            jsonInHandler = j;
            failed = true;
            cv.notify_all();
        });
        // Szál nélkül, saját órával eljutunk a túlterhelésig (a hányad a hangidőből jön, nem a faliórából) …
        // (az óra a valódi óra múltjából indul, hogy a szál valós ideje utána következzen, ne előtte)
        const uint64_t real = watchClockMs();
        uint64_t now = real > 30'000 ? real - 30'000 : 0;
        for (int i = 0; i < 12 && w.published().decision.phase != Phase::Overload; ++i) w.tickOnce(now += 1000);
        check(w.published().decision.phase == Phase::Overload, "túlterhelés a szál indítása előtt");
        check(w.requestApply(StepId::TwoThreads, 0, watchClockMs()) == ApplyResult::Accepted, "lépés elfogadva");
        // … a határidőt már a valódi szál járatja le (valós óra).
        w.setTickPeriodMs(20);
        w.start();
        bool ok = false;
        {
            std::unique_lock<std::mutex> lk(m);
            ok = cv.wait_for(lk, std::chrono::seconds(20), [&] { return failed; });
        }
        w.stop();
        check(ok, "az ApplyFailed esemény megérkezett a figyelő szálától");
        check(has(jsonInHandler, "\"phase\":\"ok\""), "a kezelőből hívott parancs és json() lefutott (nincs zár alatt)");
    }
}

} // namespace

int main() {
    std::printf("=== test_load_watcher: a túlterhelés-figyelő ===\n");
    testJsonOnlyReads();
    testJsonValidLongest();
    testLegacyPrefix();
    testFieldRules();
    testTwoSources();
    testSettle();
    testTickGap();
    testSmoothing();
    testLegacyWarn();
    testAdvisorOff();
    testThread();
    testReportJson();
    testCommands();
    std::printf("\nEredmény: %d OK, %d HIBA\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
