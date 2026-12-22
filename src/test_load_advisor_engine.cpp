/**
 * @file test_load_advisor_engine.cpp
 * @brief Egységtesztek a túlterhelés-tanácsadó motor oldali vezérlőjéhez (include/load_advisor_engine.hpp, 1w K2)
 *        és a hangzás-lánc védelméhez (K3: könnyítés nem állíthatja le az EQ-t).
 *
 * A tesztek a valódi vezérlőt (AdvisorEngine), a valódi figyelőt (Watcher, saját órával léptetett tickOnce()) és a
 * valódi ActionLog-ot hívják. A motort egy ál-motor helyettesíti: a hangopciókat és a paramétereket tartja, számolja
 * az élesítést, a paraméterírást, az újranyitást és a mentést, a pillanatkép-fájl pedig egy szöveg a memóriában.
 */
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio_options.hpp"
#include "live_quality.hpp"
#include "load_advisor_actions.hpp"
#include "load_advisor_engine.hpp"
#include "load_watcher.hpp"
#include "mini_json.hpp"
#include "overload_policy.hpp"
#include "param_block.hpp"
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

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

/** Kiinduló hangopciók: felmintavételezés be, libsoxr, automatikus szálak, nincs korlát, rendszerhang ki. */
audioopt::AudioOptions baseOpts() {
    audioopt::AudioOptions o;
    o.upsampleRule = audioopt::UpsampleRule::MaxOutput;
    o.upsampleEngine = 0;
    o.upsampleThreads = 0;
    o.upsampleMaxRate = 0;
    o.upsampleSystemAudio = false;
    o.preload = false;
    o.loadAdvisor = true;
    return o;
}

/** Kiinduló lánc: a „Legjobb” fokozat mezői. */
ParamData bestParams() {
    ParamData p{};
    p.ditherMode = 1;
    liveq::applyTier(p, liveq::kTierBest);
    return p;
}

/** Kiinduló tények (mint a test_load_watcher-ben): a lejátszó 44,1 -> 176,4 kHz, libsoxr, egy szál, 8 mag. */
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
    f.dspModulesActive = true;
    f.outputRate = 176400;
    f.advisorEnabled = true;
    f.upsampleOn = true;
    f.precisionSetting = 28;
    f.legacyCurrentTarget = 176400;
    return f;
}

/** A tények a rendszerhang-híddal: fut a híd is (44,1 -> 176,4 kHz), a rendszerhang-felmintavételezés be. */
Facts liveFacts() {
    Facts f = baseFacts();
    f.systemAudioOn = true;
    f.live.active = true;
    f.live.engine = 0;
    f.live.precision = 28;
    f.live.sourceRate = 44100;
    f.live.targetRate = 176400;
    f.live.threadsInUse = 1;
    f.live.stereo = true;
    return f;
}

/** Egy ütem: T1 (dekódoló) vagy T3 (hangszál) tünet a megadott hányaddal (ezrelék; negatív: a szál nem dolgozott). */
struct Step {
    bool playing = true;
    uint64_t t1 = 0;
    uint64_t t3 = 0;
    int decoder = 200;
    int dsp0 = 100;
};

Step badT1() {
    Step t;
    t.decoder = 900;
    t.t1 = 2;
    return t;
}

Step badT3() {
    Step t;
    t.dsp0 = 900;
    t.t3 = 1;
    return t;
}

void addThread(ThreadCpuSnapshot& s, int permille, uint64_t dtMs) {
    if (permille < 0) return;
    s.audioTimeNs += dtMs * 1'000'000ULL;
    s.cpuTimeNs += static_cast<uint64_t>(permille) * dtMs * 1000ULL;
}

/**
 * Próbapad: ál-motor + valódi figyelő + valódi vezérlő. A forrásolvasó a motor útját követi: a `busy()` a
 * Facts::applyBusy, és Windows-szabálynál (windowsRule) a keepEqChain() a mostani rendszerhang-beállítással.
 */
struct Rig {
    // --- az ál-motor
    std::mutex audioMu;
    audioopt::AudioOptions opts = baseOpts();
    std::mutex paramMu;
    ParamData params = bestParams();
    std::string file;               // a load_advisor.json tartalma (üres: nincs fájl)
    bool saveOk = true;
    int commits = 0, paramWrites = 0, reopens = 0, saves = 0;
    bool busyDuringEdit = false;
    // A rendszerhang-híd, ahogy a motorokban: a fokozatból és a hangopciókból együtt kap szűrőt (liveUpsampleOptions)
    int32_t bridgeTier = liveq::kTierBest;
    int longLive = 0;               // ahányszor egy írás után a híd a hosszú (Referencia) szűrőt kapná
    void lookBridge() {
        if (liveq::usesFilterOf(liveq::liveUpsampleOptions(opts, bridgeTier, false), 4)) ++longLive;
    }
    std::vector<std::string> lines;
    bool windowsRule = false;       // a forrásolvasó a Windows-motor K3 sorát alkalmazza (keepEqChain)
    bool playerReleased = false;    // a lejátszó kimenete elengedve (a Windows-motor dropReleasedPlayer sora)
    // --- a figyelő bemenete
    WatchSample s;
    uint64_t now = 5'000'000;
    Watcher w;
    std::unique_ptr<AdvisorEngine> ctl;

    /** keepEqHook: a vezérlő második K3-védvonala (AdvisorHooks::keepEqChain), a Windows-motor szerint. */
    explicit Rig(const Facts& f = baseFacts(), bool keepEqHook = false)
        : w([this] { return sample(); }, 30.0, Tuning{}, [] { return 0.0; }) {
        s.facts = f;
        s.ctx.bridgeOutRateHz = 384000;
        AdvisorHooks h = hooks();
        h.keepEqChain = keepEqHook;
        ctl = std::make_unique<AdvisorEngine>(w, std::move(h));
    }

    WatchSample sample() {
        WatchSample x = s;
        x.facts.applyBusy = ctl && ctl->busy();
        dropReleasedPlayer(x.facts, playerReleased);
        if (windowsRule) {
            std::lock_guard<std::mutex> lk(audioMu);
            keepEqChain(x.facts, opts.upsampleSystemAudio);
        }
        return x;
    }

    AdvisorHooks hooks() {
        AdvisorHooks h;
        h.readOpts = [this] {
            std::lock_guard<std::mutex> lk(audioMu);
            return opts;
        };
        h.readParams = [this] {
            std::lock_guard<std::mutex> lk(paramMu);
            return params;
        };
        h.modifyAudio = [this](const std::function<void(audioopt::AudioOptions&)>& edit) {
            std::lock_guard<std::mutex> lk(audioMu);
            busyDuringEdit = ctl && ctl->busy();
            audioopt::AudioOptions o = opts;
            edit(o);
            if (o == opts) return false;
            opts = o;
            ++commits;
            lookBridge();
            return true;
        };
        h.writeParams = [this](const ParamData& p) {
            std::lock_guard<std::mutex> lk(paramMu);
            params = p;
            ++paramWrites;
            bridgeTier = p.qualityTier;
            lookBridge();
        };
        h.announceTier = [this](int32_t t) {
            bridgeTier = t;
            lookBridge();
        };
        h.reopenForSettings = [this] { ++reopens; };
        h.saveDoc = [this](const std::string& d) {
            ++saves;
            if (!saveOk) return false;
            file = d;
            return true;
        };
        h.loadDoc = [this] { return file; };
        h.log = [this](const std::string& l) { lines.push_back(l); };
        h.clockMs = [this] { return now; };
        h.unixNow = [] { return static_cast<int64_t>(1765700000); };
        return h;
    }

    Published step(const Step& t, uint64_t dtMs = 1000) {
        s.ctx.playerPlaying = t.playing;
        s.symptoms.playerUnderruns += t.t1;
        s.symptoms.lateAudioPeriods += t.t3;
        addThread(s.decoderCpu.primary, t.decoder, dtMs);
        addThread(s.dspCpu[0], t.dsp0, dtMs);
        now += dtMs;
        w.tickOnce(now);
        return w.published();
    }

    Published run(const Step& t, int n) {
        Published p;
        for (int i = 0; i < n; ++i) p = step(t);
        return p;
    }

    /** Beállás, majd tartós tünet, amíg túlterhelés nem lesz (legfeljebb 20 ütem). */
    Published reachOverload(const Step& bad) {
        run(Step{}, 8);
        Published p;
        for (int i = 0; i < 20; ++i) {
            p = step(bad);
            if (p.decision.phase == Phase::Overload) break;
        }
        return p;
    }

    bool hasLine(const char* part) const {
        for (const auto& l : lines) {
            if (has(l, part)) return true;
        }
        return false;
    }

    /** A javaslatok azonosítói a figyelő JSON-jából, vesszővel elválasztva. */
    std::string optionIds() const {
        const std::string frag = w.json(LegacyLive{}, ctl->appliedJson());
        json::Value root;
        if (frag.empty() || frag[0] != ',' || !json::parse("{" + frag.substr(1) + "}", root)) return "?";
        const json::Value* la = root.get("loadAdvisor");
        const json::Value* o = la ? la->get("options") : nullptr;
        if (!o || o->type != json::Value::Type::Array) return "";
        std::string ids;
        for (const json::Value& e : o->arr) {
            const json::Value* id = e.get("id");
            if (!ids.empty()) ids += ",";
            ids += id ? id->str : std::string("?");
        }
        return ids;
    }

    std::string phase() const {
        const std::string frag = w.json(LegacyLive{});
        json::Value root;
        if (frag.empty() || frag[0] != ',' || !json::parse("{" + frag.substr(1) + "}", root)) return "?";
        const json::Value* la = root.get("loadAdvisor");
        const json::Value* ph = la ? la->get("phase") : nullptr;
        return ph ? ph->str : std::string();
    }
};

/** A `to` mező a kliens üzenetéből (a híd ugyanígy adja át). */
struct ToValue {
    json::Value root;
    explicit ToValue(const char* text) { json::parse(std::string("{\"to\":") + text + "}", root); }
    const json::Value* get() const { return root.get("to"); }
};

bool entriesInFile(const std::string& doc, size_t& n) {
    ActionLog log;
    if (!log.deserialize(doc)) return false;
    n = 0;
    json::Value v;
    if (!json::parse(doc, v)) return false;
    const json::Value* e = v.get("entries");
    n = e ? e->arr.size() : 0;
    return true;
}

// 1. Elutasított parancsok: semmi nem íródik.
void testRejected() {
    std::printf("[1] Elutasított parancsok\n");
    Rig r;
    r.ctl->attach(false);
    using C = LoadAdvisorResult::Code;
    check(r.ctl->command("apply", "two_threads", nullptr).code == C::NotOffered, "ok állapotban: not_offered");
    check(r.ctl->command("apply", "nincs_ilyen", nullptr).code == C::NotOffered, "ismeretlen lépés: not_offered");
    check(r.ctl->command("valami", "", nullptr).code == C::NotOffered, "ismeretlen parancs: not_offered");
    check(r.ctl->command("undo", "", nullptr).code == C::NotOffered, "üres listánál a visszavonás: not_offered");
    check(r.ctl->command("live_retry", "", nullptr).code == C::NotOffered, "védőháló nélkül a live_retry: not_offered");
    check(r.commits == 0 && r.paramWrites == 0 && r.reopens == 0 && r.saves == 0, "semmi nem íródott");
    check(r.ctl->poll().code == C::Ok, "nincs utólagos esemény");
    // A max_rate a listán csak a megadott értékkel szerepel: más `to` nem fogadható el.
    r.reachOverload(badT1());
    const ToValue bad("192000");
    check(r.ctl->command("apply", "max_rate", bad.get()).code == C::NotOffered, "más `to` érték: not_offered");
    check(r.ctl->command("apply", "max_rate", nullptr).code == C::NotOffered, "`to` nélkül: not_offered");
    check(r.commits == 0 && r.saves == 0, "elutasítás után sincs írás");
}

// 2. Alkalmazás -> visszaigazolás -> visszavonás.
void testApplyConfirmUndo() {
    std::printf("[2] Alkalmazás, visszaigazolás, visszavonás\n");
    using C = LoadAdvisorResult::Code;
    Rig r;
    r.ctl->attach(false);
    check(r.reachOverload(badT1()).decision.phase == Phase::Overload, "túlterhelés elérve");
    check(r.optionIds() == "two_threads,max_rate,upsample_off", "a javaslatok (Linux-alapértékkel)");

    const ToValue to("96000");
    const LoadAdvisorResult res = r.ctl->command("apply", "max_rate", to.get());
    check(res.code == C::Ok && res.optsChanged && !res.paramsChanged, "max_rate: ok, a hangopciók változtak");
    check(r.opts.upsampleMaxRate == 96000 && r.commits == 1, "a motor élesítette a 96 kHz-es korlátot");
    check(r.busyDuringEdit && !r.ctl->busy(), "írás közben busy, utána nem");
    check(r.reopens == 1, "az átalakító lépése a szóló számot újranyitja");
    check(r.paramWrites == 0, "a paraméterekhez nem nyúlt");
    check(r.ctl->hasApplied() && has(r.ctl->appliedJson(), "\"id\":\"max_rate\"") &&
              has(r.ctl->appliedJson(), "\"appliedAt\":1765700000"),
          "az `applied` töredékben a lépés és az idő");
    size_t n = 0;
    check(entriesInFile(r.file, n) && n == 1, "a pillanatkép-fájlban egy bejegyzés");
    check(r.phase() == "applying", "a figyelő azonnal applying");
    check(r.hasLine("Könnyítés") && r.hasLine("max_rate"), "naplósor a lépésről");

    check(r.ctl->command("apply", "two_threads", nullptr).code == C::Busy, "alkalmazás közben: busy");
    check(r.ctl->command("snooze", "", nullptr).code == C::Busy, "alkalmazás közben a snooze: busy");

    // A futó adatfolyam az új célrátát jelzi: visszaigazolás, observe.
    r.s.facts.player.targetRate = 88200;
    r.step(Step{});
    check(r.phase() == "observe", "visszajelzés után observe");
    check(r.ctl->poll().code == C::Ok, "sikeres alkalmazásnál nincs hibaesemény");

    const LoadAdvisorResult u = r.ctl->command("undo", "", nullptr);
    check(u.code == C::Ok && u.optsChanged && !u.paramsChanged, "visszavonás: ok, a hangopciók változtak");
    check(r.opts.upsampleMaxRate == 0, "a korlát visszaállt (nincs korlát)");
    check(r.reopens == 2, "a szóló szám a visszaállított beállítással nyílik újra");
    check(!r.ctl->hasApplied() && r.ctl->appliedJson().empty(), "a lista üres, az `applied` töredék is");
    check(entriesInFile(r.file, n) && n == 0, "a fájlban sincs bejegyzés");
    check(r.phase() == "snoozed", "visszavonás után snoozed");
    check(r.ctl->command("undo", "", nullptr).code == C::NotOffered, "második visszavonás: not_offered");
}

// 3. A határidőig át nem vett lépés visszaíródik, a híd hibát kap.
void testApplyFailed() {
    std::printf("[3] Sikertelen alkalmazás: visszaírás\n");
    using C = LoadAdvisorResult::Code;
    Rig r;
    r.ctl->attach(false);
    r.reachOverload(badT1());
    check(r.ctl->command("apply", "two_threads", nullptr).code == C::Ok && r.opts.upsampleThreads == 2,
          "két szál beírva");
    // A futó adatfolyam nem veszi át (a tény marad 1 szál): 10 s után ApplyFailed.
    for (int i = 0; i < 12 && r.opts.upsampleThreads == 2; ++i) r.step(Step{});
    check(r.opts.upsampleThreads == 0, "a határidő után a szálszám visszaíródott");
    check(!r.ctl->hasApplied() && r.ctl->appliedJson().empty(), "a lista üres");
    const LoadAdvisorResult p = r.ctl->poll();
    check(p.code == C::Failed && p.optsChanged && !p.paramsChanged, "a híd Failed-et kap, a hangopciók változtak");
    check(r.ctl->poll().code == C::Ok, "a hibaesemény egyszer jön");
    check(r.hasLine("határidőig"), "naplósor a visszaírásról");
    check(r.phase() == "overload", "a javaslat újra látszik");
}

// 4. Külső (kézi) beállításváltás: az érintett könnyítés kiesik.
void testExternalChange() {
    std::printf("[4] Külső beállításváltás\n");
    using C = LoadAdvisorResult::Code;
    Rig r;
    r.ctl->attach(false);
    r.reachOverload(badT1());
    const ToValue to("96000");
    r.ctl->command("apply", "max_rate", to.get());
    r.s.facts.player.targetRate = 88200;
    r.step(Step{});
    const int savesBefore = r.saves;
    audioopt::AudioOptions before, after;
    {
        std::lock_guard<std::mutex> lk(r.audioMu);
        before = r.opts;
        r.opts.upsampleMaxRate = 192000;   // a felhasználó kézzel átállította
        after = r.opts;
    }
    r.ctl->externalChange(loadSettingsDiffer(before, after));
    check(!r.ctl->hasApplied() && r.saves == savesBefore + 1, "a könnyítés kiesett, a fájl frissült");
    check(r.phase() == "ok", "terhelést érintő váltás: a figyelő ok");
    check(r.ctl->command("undo", "", nullptr).code == C::NotOffered && r.opts.upsampleMaxRate == 192000,
          "a visszavonás nem írja felül a kézi értéket");

    // Nem terhelést érintő váltás (a fájl változatlan, ha nincs mit kivenni)
    const int s2 = r.saves;
    r.ctl->externalChange(false);
    check(r.saves == s2, "üres listánál nincs mentés");
}

// 5. Újraindítás: a pillanatkép visszatölt, a visszavonás utána is megy; visszaállítás-kérdésnél késleltetett ellenőrzés.
void testRestart() {
    std::printf("[5] Újraindítás és hibás fájl\n");
    using C = LoadAdvisorResult::Code;
    std::string file;
    audioopt::AudioOptions opts;
    {
        Rig r;
        r.ctl->attach(false);
        r.reachOverload(badT1());
        const ToValue to("96000");
        r.ctl->command("apply", "max_rate", to.get());
        r.s.facts.player.targetRate = 88200;
        r.step(Step{});
        file = r.file;
        opts = r.opts;
    }
    {
        Rig r;
        r.file = file;
        r.opts = opts;
        r.ctl->attach(false);
        check(r.ctl->hasApplied() && has(r.ctl->appliedJson(), "\"id\":\"max_rate\""), "újraindítás után a lista visszatölt");
        const LoadAdvisorResult u = r.ctl->command("undo", "", nullptr);
        check(u.code == C::Ok && r.opts.upsampleMaxRate == 0, "a visszavonás újraindítás után is megy");
    }
    {
        // Visszaállítás-kérdés alatt (restorePending) nincs ellenőrzés; a válasz után (externalChange) igen.
        Rig r;
        r.file = file;
        r.opts = opts;
        r.opts.upsampleMaxRate = 192000;   // a mentett beállítás még nem lépett életbe
        r.ctl->attach(true);
        check(r.ctl->hasApplied(), "restorePending: a lista megmarad");
        r.ctl->externalChange(true);
        check(!r.ctl->hasApplied(), "a válasz után a már nem érvényes könnyítés kiesik");
    }
    {
        Rig r;
        r.file = "{\"v\":7}";
        r.ctl->attach(false);
        check(!r.ctl->hasApplied() && r.hasLine("hibás"), "hibás fájl: üres lista, naplósor");
    }
    {
        Rig r;
        r.saveOk = false;
        r.ctl->attach(false);
        r.reachOverload(badT1());
        const ToValue to("96000");
        check(r.ctl->command("apply", "max_rate", to.get()).code == C::Ok, "nem írható fájl mellett is beíródik");
        check(r.hasLine("nem írható") && r.ctl->hasApplied(), "naplósor, a lista a memóriában él");
    }
}

// 6. A képességjelző (v: 2) és a fokozatlépés paraméterírása.
void testAnnounceAndTier() {
    std::printf("[6] Képességjelző és fokozatlépés\n");
    using C = LoadAdvisorResult::Code;
    Facts f = baseFacts();
    f.player.active = false;   // csak a hangszál a tünet helye: a fokozat a javaslat
    f.upsampleOn = false;
    f.tier = Tier::Best;
    Rig r(f);
    r.opts.upsampleRule = audioopt::UpsampleRule::Off;
    r.opts.upsampleEngine = 0;
    audioopt::applyUpsamplePreset(r.opts, 4);
    const audioopt::AudioOptions optsBefore = r.opts;
    check(!has(r.w.json(LegacyLive{}), "\"v\":2"), "bekötés előtt nincs `v`");
    r.ctl->attach(false);
    check(has(r.w.json(LegacyLive{}), "\"v\":2"), "bekötés után `v`: 2");
    r.reachOverload(badT3());
    check(r.optionIds() == "tier", "hangszál-tünetnél a fokozat a javaslat");
    const ToValue to("\"balanced\"");
    const LoadAdvisorResult res = r.ctl->command("apply", "tier", to.get());
    check(res.code == C::Ok && res.paramsChanged, "tier: ok, a paraméterek változtak");
    check(r.paramWrites == 1 && r.params.has(kFlagInitialized), "a paraméter a tanácsadó útján íródott, inicializálva");
    check(liveq::matchTierParams(r.params) == liveq::kTierBalanced, "a lánc a „Kiegyensúlyozott” fokozaton");
    check(res.optsChanged && liveq::matchesUpsample(r.opts, liveq::kTierBalanced) && r.opts.upsamplePrecision == 28 &&
              r.opts.upsamplePassbandEnd == 0.95 && r.opts.upsamplePhase == 25.0,
          "a szűrő tényleges értékei is a „Kiegyensúlyozott” fokozatéi");
    check(r.reopens == 0, "a fokozatlépés nem nyitja újra a számot");
    const LoadAdvisorResult u = r.ctl->command("undo", "", nullptr);
    check(u.code == C::Ok && u.paramsChanged && liveq::matchTierParams(r.params) == liveq::kTierBest,
          "visszavonás: a „Legjobb” fokozat vissza");
    check(r.opts == optsBefore && r.opts.upsamplePrecision == 32 && r.opts.upsamplePassbandEnd == 0.997 && r.opts.upsamplePhase == 50.0,
          "visszavonás: a szűrő tényleges értékei is vissza");
    check(r.longLive == 0, "a lépés és a visszavonás közben a rendszerhang-híd egyszer sem kapja a hosszú szűrőt");
}

// 7. K3: könnyítés nem állíthatja le a hangzás-láncot (EQ) Windowson.
void testKeepEqChain() {
    std::printf("[7] K3: a hangzás-lánc nem áll le\n");
    using C = LoadAdvisorResult::Code;
    constexpr uint8_t kAllSites = kSiteDecoder | kSiteBridge | kSiteDsp | kSiteHelper;
    {
        Facts f = liveFacts();
        const OptionList linux = buildOptions(kAllSites, f);
        check(linux.find(StepId::LiveOff) && linux.find(StepId::UpsampleOff), "alapból (Linux) a live_off és az upsample_off a listán");
        Facts w = f;
        keepEqChain(w, true);
        const OptionList win = buildOptions(kAllSites, w);
        check(!win.find(StepId::LiveOff) && !win.find(StepId::UpsampleOff),
              "Windows, bekapcsolt rendszerhang: sem live_off, sem upsample_off");
        check(win.find(StepId::TwoThreads) && win.find(StepId::MaxRate), "a láncot nem érintő lépések megmaradnak");
        Facts w2 = f;
        keepEqChain(w2, false);
        const OptionList win2 = buildOptions(kAllSites, w2);
        check(!win2.find(StepId::LiveOff) && win2.find(StepId::UpsampleOff),
              "Windows, kikapcsolt rendszerhang: live_off nincs, upsample_off (csak a lejátszóé) van");
        // A régi `step` mező sem javasolhatja a kikapcsolást.
        Facts lg = f;
        lg.precisionSetting = 24;
        lg.upsampleThreadsSetting = 2;
        lg.legacyCurrentTarget = 176400;
        check(legacyStepFor(Where::Decoder, true, lg) == LegacyStep::UpsampleOff, "alapból a régi létra vége upsample_off");
        keepEqChain(lg, true);
        check(legacyStepFor(Where::Decoder, true, lg) == LegacyStep::None, "Windows-szabállyal a régi létra vége none");
    }
    {
        // A vezérlőn át: a dekódoló túlterhelésénél az upsample_off nem ajánlható, a kérés not_offered.
        Rig lin(liveFacts());
        lin.opts.upsampleSystemAudio = true;
        lin.ctl->attach(false);
        lin.reachOverload(badT1());
        check(has(lin.optionIds(), "upsample_off"), "Linux-szabállyal (összevetés): upsample_off ajánlott");

        Rig r(liveFacts());
        r.opts.upsampleSystemAudio = true;
        r.windowsRule = true;
        r.ctl->attach(false);
        check(r.reachOverload(badT1()).decision.phase == Phase::Overload, "Windows-szabály: túlterhelés elérve");
        check(!has(r.optionIds(), "upsample_off") && !has(r.optionIds(), "live_off"), "a listán nincs leállító lépés");
        check(r.ctl->command("apply", "upsample_off", nullptr).code == C::NotOffered, "upsample_off kérés: not_offered");
        check(r.ctl->command("apply", "live_off", nullptr).code == C::NotOffered, "live_off kérés: not_offered");
        check(r.opts.upsampleSystemAudio && r.opts.upsampleRule != audioopt::UpsampleRule::Off && r.commits == 0,
              "a rendszerhang-híd beállítása érintetlen");
    }
    {
        // A hangszál túlterhelésénél (élő út): Linuxon a live_off ajánlott, Windows-szabállyal nem.
        Rig lin(liveFacts());
        lin.opts.upsampleSystemAudio = true;
        lin.ctl->attach(false);
        lin.reachOverload(badT3());
        check(has(lin.optionIds(), "live_off"), "Linux-szabállyal (összevetés): live_off ajánlott");

        Rig r(liveFacts());
        r.opts.upsampleSystemAudio = true;
        r.windowsRule = true;
        r.ctl->attach(false);
        check(r.reachOverload(badT3()).decision.phase == Phase::Overload, "Windows-szabály, hangszál: túlterhelés");
        check(!has(r.optionIds(), "live_off") && !has(r.optionIds(), "upsample_off"), "a listán nincs leállító lépés");
        check(r.ctl->command("apply", "live_off", nullptr).code == C::NotOffered, "live_off kérés: not_offered");
        check(r.opts.upsampleSystemAudio && r.commits == 0, "a rendszerhang-felmintavételezés bekapcsolva marad");
    }
}

// 8. Elengedett kimenetű lejátszó (F1): a beragadt lejátszó-tények nem számítanak, a max_rate az élő úton igazol vissza.
void testReleasedPlayer() {
    std::printf("[8] Elengedett kimenetű lejátszó\n");
    using C = LoadAdvisorResult::Code;
    {
        // A segéd maga
        Facts f = liveFacts();
        Facts same = f;
        dropReleasedPlayer(same, false);
        check(same.player.active && same.legacyCurrentTarget == f.legacyCurrentTarget, "nem elengedett kimenetnél nem változik semmi");
        Facts rel = f;
        rel.legacyCurrentTarget = 352800;   // a lejátszó régi célja
        dropReleasedPlayer(rel, true);
        check(!rel.player.active && rel.legacyCurrentTarget == 176400, "elengedve: a lejátszó útja nem fut, a régi cél az élő úté");
        Facts none = baseFacts();
        dropReleasedPlayer(none, true);
        check(!none.player.active && none.legacyCurrentTarget == 0, "elengedve, híd nélkül: a régi cél 0");
    }
    {
        // Második arc: a beragadt 705,6 kHz-es lejátszó-cél miatt a max_rate fel sem ajánlódott
        Facts f = liveFacts();
        f.player.targetRate = 705600;
        check(!buildOptions(kSiteDsp, f).find(StepId::MaxRate), "beragadt 705,6 kHz-es lejátszó-céllal nincs max_rate (a hiba)");
        dropReleasedPlayer(f, true);
        const OptionList list = buildOptions(kSiteDsp, f);
        const Option* mr = list.find(StepId::MaxRate);
        check(mr && mr->paths == kPathLive && mr->from == 176400, "elengedett lejátszóval a max_rate az élő úton, az élő célról");
    }
    {
        // Összevetés (a hiba): a beragadt lejátszó-cél miatt a lépés nem igazol vissza, és visszaíródik
        Rig c(liveFacts());
        c.opts.upsampleSystemAudio = true;
        c.windowsRule = true;
        c.ctl->attach(false);
        c.reachOverload(badT3());
        const ToValue to("96000");
        check(c.ctl->command("apply", "max_rate", to.get()).code == C::Ok, "összevetés: max_rate beírva");
        c.s.facts.live.targetRate = 88200;   // a híd átállt, a lejátszó tényei a régiek
        for (int i = 0; i < 12 && c.opts.upsampleMaxRate == 96000; ++i) c.step(Step{});
        check(c.opts.upsampleMaxRate == 0 && c.ctl->poll().code == C::Failed,
              "összevetés: segéd nélkül a beragadt lejátszó-cél miatt visszaíródik");
    }
    {
        Rig r(liveFacts());
        r.opts.upsampleSystemAudio = true;
        r.windowsRule = true;
        r.playerReleased = true;
        r.ctl->attach(false);
        check(r.reachOverload(badT3()).decision.phase == Phase::Overload, "élő túlterhelés, elengedett lejátszóval");
        check(r.optionIds() == "max_rate", "a javaslat a max_rate (live_off a K3 miatt nincs)");
        const ToValue to("96000");
        check(r.ctl->command("apply", "max_rate", to.get()).code == C::Ok && r.opts.upsampleMaxRate == 96000,
              "max_rate beírva");
        check(r.reopens == 0, "a lejátszó útja nem érintett: nincs újranyitás");
        r.s.facts.live.targetRate = 88200;   // a híd átállt; a lejátszó beragadt tényei változatlanok
        r.step(Step{});
        check(r.phase() == "observe", "az élő út visszajelzése után observe");
        r.run(Step{}, 12);
        check(r.opts.upsampleMaxRate == 96000 && r.ctl->poll().code == C::Ok && r.ctl->hasApplied(),
              "a határidő után sincs visszaírás, a könnyítés érvényben marad");
    }
}

// 9. K3, második védvonal: a vezérlő a láncot leállító lépést akkor is elutasítja, ha a lista felajánlaná.
void testKeepEqSecondLine() {
    std::printf("[9] K3: második védvonal a vezérlőben\n");
    using C = LoadAdvisorResult::Code;
    {
        audioopt::AudioOptions on = baseOpts(), off = baseOpts();
        on.upsampleSystemAudio = true;
        off.upsampleSystemAudio = false;
        check(!stepKeepsEqChain(StepId::LiveOff, on) && !stepKeepsEqChain(StepId::LiveOff, off), "live_off: soha");
        check(!stepKeepsEqChain(StepId::UpsampleOff, on) && stepKeepsEqChain(StepId::UpsampleOff, off),
              "upsample_off: csak kikapcsolt rendszerhangnál");
        check(stepKeepsEqChain(StepId::MaxRate, on) && stepKeepsEqChain(StepId::TwoThreads, on) &&
                  stepKeepsEqChain(StepId::Tier, on) && stepKeepsEqChain(StepId::Engine, on) &&
                  stepKeepsEqChain(StepId::Preload, on),
              "a többi lépés megengedett");
    }
    {
        // Az első védvonal (a forrásolvasó sora) hiányzik: a lista felajánlja a live_off-ot, a vezérlő mégis elutasítja.
        Rig r(liveFacts(), true);
        r.opts.upsampleSystemAudio = true;
        r.ctl->attach(false);
        r.reachOverload(badT3());
        check(has(r.optionIds(), "live_off"), "első védvonal nélkül a live_off a listán");
        check(r.ctl->command("apply", "live_off", nullptr).code == C::Failed, "live_off: failed");
        check(r.opts.upsampleSystemAudio && r.commits == 0 && r.saves == 0 && !r.ctl->hasApplied(),
              "semmi nem íródott, a rendszerhang bekapcsolva marad");
        check(r.phase() == "overload" && r.hasLine("EQ"), "az állapot visszaállt, naplósor készült");
    }
    {
        Rig r(liveFacts(), true);
        r.opts.upsampleSystemAudio = true;
        r.ctl->attach(false);
        r.reachOverload(badT1());
        check(has(r.optionIds(), "upsample_off"), "első védvonal nélkül az upsample_off a listán");
        check(r.ctl->command("apply", "upsample_off", nullptr).code == C::Failed, "bekapcsolt rendszerhangnál upsample_off: failed");
        check(r.opts.upsampleRule != audioopt::UpsampleRule::Off && r.commits == 0, "a felmintavételezés be marad");
    }
    {
        // Kikapcsolt rendszerhangnál az upsample_off (csak a lejátszóé) beírható
        Rig r(baseFacts(), true);
        r.opts.upsampleSystemAudio = false;
        r.ctl->attach(false);
        r.reachOverload(badT1());
        check(r.ctl->command("apply", "upsample_off", nullptr).code == C::Ok && r.opts.upsampleRule == audioopt::UpsampleRule::Off,
              "kikapcsolt rendszerhangnál az upsample_off beírva");
    }
}

// 10. A macOS-motor beállítása (1m, macos/app/main.mm): a forrásolvasó nem hívja a keepEqChain()-t, és a vezérlő második
// védvonala ki van kapcsolva, mert macOS-en a felmintavételező híd leállítása után is a láncon megy át a hang
// (mac_engine.mm, process()). A hangszál túlterhelésénél a live_off ajánlható ÉS beírható, és visszavonható.
// Ez a közös vezérlő viselkedését rögzíti ezzel a beállítással; a main.mm bekötését nem ellenőrzi (az Linuxon nem
// fordítható), és a K3 macOS-bizonyítéka kódolvasás, nem ez a teszt.
void testMacRule() {
    std::printf("[10] macOS-szabály: a live_off beírható\n");
    using C = LoadAdvisorResult::Code;
    Rig r(liveFacts(), /*keepEqHook=*/false);   // ahogy a main.mm köti be: windowsRule hamis, keepEqChain hamis
    r.opts.upsampleSystemAudio = true;
    r.ctl->attach(false);
    check(r.reachOverload(badT3()).decision.phase == Phase::Overload, "hangszál-tünet az élő úton: túlterhelés");
    check(has(r.optionIds(), "live_off"), "a live_off a listán");
    const LoadAdvisorResult res = r.ctl->command("apply", "live_off", nullptr);
    check(res.code == C::Ok && res.optsChanged, "live_off: ok, a hangopciók változtak");
    check(!r.opts.upsampleSystemAudio && r.commits == 1, "a rendszerhang-felmintavételezés kikapcsolva (a motor élesítette)");
    check(!r.hasLine("elutasítva"), "nincs K3-elutasítás");
    check(r.ctl->hasApplied() && has(r.ctl->appliedJson(), "\"id\":\"live_off\""), "a könnyítés a listán");
    const LoadAdvisorResult u = r.ctl->command("undo", "", nullptr);
    check(u.code == C::Ok && r.opts.upsampleSystemAudio, "visszavonás: a rendszerhang-felmintavételezés újra be");
    check(r.ctl->command("live_retry", "", nullptr).code == C::NotOffered, "védőháló nélkül (macOS) a live_retry: not_offered");
}

} // namespace

int main() {
    std::printf("=== test_load_advisor_engine: a tanácsadó motor oldali vezérlője (1w) ===\n");
    testRejected();
    testApplyConfirmUndo();
    testApplyFailed();
    testExternalChange();
    testRestart();
    testAnnounceAndTier();
    testKeepEqChain();
    testReleasedPlayer();
    testKeepEqSecondLine();
    testMacRule();
    std::printf("\n%d OK, %d HIBA\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
