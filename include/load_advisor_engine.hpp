#pragma once
/**
 * @file load_advisor_engine.hpp
 * @brief Túlterhelés-tanácsadó, a motor oldali vezérlő (1w, K2). A Windows-motor és a macOS-motor (1m) közös
 *        része: a könnyítő lépés beírása, a visszavonás, a határidőig át nem vett lépés visszaírása, a külső
 *        beállításváltás és a pillanatkép-fájl. A Linux-motor ugyanezt a logikát a saját forrásában tartja
 *        (src/pipewire_plugin.cpp, 3b), az ebben a lépésben nem változott; a vezérlő annak a mintáját követi.
 *
 * Felépítés:
 *   - A figyelő (Watcher, load_watcher.hpp) bírálja el, hogy egy lépés szerepel-e most a javaslatok között.
 *   - Az érvényben lévő könnyítések listája és a mezőnkénti visszavonás az ActionLog (load_advisor_actions.hpp).
 *   - A motor a saját zárjait, beállítás-útjait és a fájlt visszahívásokkal adja (AdvisorHooks).
 *
 * Zársorrend: a vezérlő zárja (mu_) a legkülső. Alatta jöhet a motor hangopció-zárja (modifyAudio), a paraméterzár
 * (readParams, writeParams) és a figyelő zárjai. A visszahívások ezért soha nem hívhatják a vezérlőt.
 *
 * K3 (a tulajdonos döntése): könnyítés nem állíthatja le a hangzás-láncot (EQ). Windowson a rendszerhang-híd
 * leállítása (`live_off`, illetve bekapcsolt rendszerhang mellett az `upsample_off`) pontosan ezt tenné, ezért a
 * Windows-motor a keepEqChain()-nel kiveszi őket a javaslatok közül, és második védvonalként a vezérlő apply()-a is
 * elutasítja őket (AdvisorHooks::keepEqChain, stepKeepsEqChain()).
 */

#include <atomic>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <functional>
#include <mutex>
#include <string>
#include <utility>

#include "audio_options.hpp"
#include "load_advisor_actions.hpp"
#include "load_advisor_result.hpp"
#include "load_watcher.hpp"
#include "mini_json.hpp"
#include "overload_policy.hpp"
#include "param_block.hpp"

namespace ee_analyzer::load::overload {

/**
 * K3: a hangzás-láncot (EQ) leállító könnyítések tiltása. Windowson a rendszerhang-híd csak bekapcsolt rendszerhang-
 * felmintavételezés MELLETT, nem „Ki” szabállyal fut (win_live_bridge.hpp). Ha leáll, a Windows kimenete a virtuális
 * kábelről visszaáll a valódi eszközre, és a rendszerhang onnan Equalizer APO nélkül EQ nélkül szólna. Ezért:
 *   - `live_off` soha (az mindig a hidat állítja le);
 *   - `upsample_off` csak kikapcsolt rendszerhang-felmintavételezésnél (akkor csak a lejátszó átalakítója áll le,
 *     a lánc tovább fut a lejátszóban).
 * A többi lépés (két szál, motor, felső határ, fokozat, előbetöltés) a láncot nem kapcsolja ki.
 */
inline void keepEqChain(Facts& f, bool systemAudioSetting) noexcept {
    f.liveOffAllowed = false;
    f.upsampleOffAllowed = !systemAudioSetting;
}

/**
 * K3, második védvonal (a vezérlő apply()-a hívja, ha AdvisorHooks::keepEqChain igaz): a lépés a beírandó
 * hangopciók mellett nem állítja-e le a hangzás-láncot. Ugyanaz a szabály, mint a keepEqChain(): a `live_off` soha,
 * az `upsample_off` bekapcsolt rendszerhang-felmintavételezésnél nem írható be. Akkor is véd, ha a javaslatlista
 * valamiért mégis felajánlaná.
 */
inline bool stepKeepsEqChain(StepId id, const audioopt::AudioOptions& o) noexcept {
    if (id == StepId::LiveOff) return false;
    if (id == StepId::UpsampleOff && o.upsampleSystemAudio) return false;
    return true;
}

/**
 * Elengedett kimenetű lejátszó (Windows: FilePlayer::releaseOutput(), a rendszerhang-híd veszi át a DAC-ot). A
 * lejátszó futó tényei (átalakítás, motor, célráta) ilyenkor a legutóbbi számról beragadnak, pedig a lejátszó nem
 * szól és nem is nyitható újra a beállításért (a reopenForSettings() elengedett kimenetnél nem nyit). Ezért:
 *   - a lejátszó útja nem fut (`player.active` hamis): a lépések útja csak az élő út, és a visszaigazolás is az élő
 *     úton (vagy, ha az sem fut, a beírt beállításon, 9.8 K2) múlik, nem a beragadt lejátszó-célon;
 *   - a régi `step` mező célrátája az élő úté (ha fut), különben 0.
 * A forrásolvasó a lejátszó tényeinek kitöltése UTÁN hívja.
 */
inline void dropReleasedPlayer(Facts& f, bool outputReleased) noexcept {
    if (!outputReleased) return;
    f.player.active = false;
    f.legacyCurrentTarget = f.live.active ? f.live.targetRate : 0;
}

/** A motor visszahívásai. A `modifyAudio`, a `readOpts`, a `readParams` és a `writeParams` kötelező. */
struct AdvisorHooks {
    /** A mostani hangopciók másolata (a motor a saját zárja alatt másol). */
    std::function<audioopt::AudioOptions()> readOpts;
    /** A mostani DSP-paraméterek másolata. */
    std::function<ParamData()> readParams;
    /**
     * A hangopciók módosítása a motor zárja alatt: a motor egy másolatot ad az `edit`-nek. Ha a másolat utána eltér a
     * mostanitól, a motor élesíti és menti, ugyanúgy, mint a kliens set_audio_opts üzenetét, de a külső-váltás jelzése
     * nélkül. Igaz, ha élesített.
     */
    std::function<bool(const std::function<void(audioopt::AudioOptions&)>& edit)> modifyAudio;
    /** A paraméterek beírása a kliens útja MELLETT (a tanácsadó saját írása nem külső váltás). */
    std::function<void(const ParamData&)> writeParams;
    /**
     * A visszaírandó fokozat előre, a hangopciók élesítése ELŐTT (csak ha a Legjobb áll vissza): a rendszerhang-híd a
     * kettőből együtt választ szűrőt (liveq::liveUsesFastFilter), és így nem kapja meg átmenetileg a hosszú szűrőt.
     * A motor zárja alatt fut: csak a híd fokozatát állíthatja. Üres: nincs.
     */
    std::function<void(int32_t qualityTier)> announceTier;
    /** A szóló szám újranyitása a helyén: a lejátszó az átalakító új beállítását csak így veszi át. Üres: nincs. */
    std::function<void()> reopenForSettings;
    /** A pillanatkép (load_advisor.json) mentése és betöltése. A betöltés üres szöveget ad, ha nincs fájl. */
    std::function<bool(const std::string& doc)> saveDoc;
    std::function<std::string()> loadDoc;
    /** `live_upsample_retry`. Üres: a platformnak nincs védőhálója, a válasz not_offered. */
    std::function<LoadAdvisorResult()> liveRetry;
    /** K3, második védvonal: igaz esetén az apply() a láncot leállító lépést (stepKeepsEqChain) `failed`-del elutasítja. */
    bool keepEqChain = false;
    /** Naplósor (a motor naplójába). Üres: nincs napló. */
    std::function<void(const std::string&)> log;
    /** A figyelő órája (ms). Üres: watchClockMs(); a teszt a saját óráját adja. */
    std::function<uint64_t()> clockMs;
    /** Unix-idő (s) az `appliedAt` mezőhöz. Üres: std::time. */
    std::function<int64_t()> unixNow;
};

class AdvisorEngine {
public:
    AdvisorEngine(Watcher& watcher, AdvisorHooks hooks) : w_(watcher), h_(std::move(hooks)) {}

    AdvisorEngine(const AdvisorEngine&) = delete;
    AdvisorEngine& operator=(const AdvisorEngine&) = delete;

    /**
     * Bekötés a Watcher::start() előtt: a képességjelző (az új mezők és mind a négy üzenet; a `live_upsample_retry`
     * válasza védőháló nélkül, pl. Windowson, mindig not_offered), az eseménykezelő és a
     * pillanatkép betöltése. Ami már nem a tanácsadó által beírt értéken áll, kiesik. Ha a felület még megkérdezi, mit
     * állítson vissza (`restorePending`), ez az ellenőrzés a válasz után fut (externalChange(true)).
     */
    void attach(bool restorePending) {
        w_.setAnnounceV2(true);
        w_.setEventHandler([this](Event ev, const Option&) { onEvent(ev); });
        std::lock_guard<std::mutex> alk(mu_);
        const std::string doc = h_.loadDoc ? h_.loadDoc() : std::string();
        if (!doc.empty() && !log_.deserialize(doc)) say("[Terhelés] A load_advisor.json hibás: nincs visszavonható könnyítés.");
        if (!log_.empty() && !restorePending) {
            if (log_.prune(h_.readOpts(), h_.readParams())) save();
        }
        refreshJson();
    }

    /** A motor épp ír / újranyit: a figyelő addig nem igazol vissza (Facts::applyBusy; bármely szálról). */
    bool busy() const noexcept { return busy_.load(std::memory_order_relaxed); }

    /** Az érvényben lévő könnyítések kész töredéke (`applied`, `appliedAt`) a Watcher::json()-hoz; bármely szálról. */
    std::string appliedJson() const {
        std::lock_guard<std::mutex> lk(jsonMu_);
        return appliedJson_;
    }

    /** Van-e visszavonható könnyítés (teszthez és naplóhoz). */
    bool hasApplied() const {
        std::lock_guard<std::mutex> alk(mu_);
        return !log_.empty();
    }

    /** A BridgeCallbacks::loadAdvisorCommand: apply / undo / snooze / live_retry. */
    LoadAdvisorResult command(const std::string& cmd, const std::string& idName, const json::Value* to) {
        LoadAdvisorResult res;
        if (cmd == "undo") return undo();
        if (cmd == "snooze") {
            // `resolved` állapotban bezárás, különben „Most nem”; alkalmazás közben nem megy
            if (!w_.snoozeOrDismiss(now())) res.code = LoadAdvisorResult::Code::Busy;
            return res;
        }
        if (cmd == "live_retry") {
            if (h_.liveRetry) return h_.liveRetry();
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        }
        StepId id = StepId::Preload;
        int64_t toVal = 0;
        if (cmd != "apply" || !stepIdFromName(idName, id) || !parseStepTo(id, to, toVal)) {
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        }
        return apply(id, toVal);
    }

    /** A BridgeCallbacks::loadAdvisorPoll: Failed, ha egy elfogadott lépést a motor a határidő után visszaírt. */
    LoadAdvisorResult poll() {
        LoadAdvisorResult res;
        const uint32_t a = async_.exchange(0, std::memory_order_relaxed);
        if ((a & kAsyncFailed) != 0) {
            res.code = LoadAdvisorResult::Code::Failed;
            res.optsChanged = (a & kAsyncOpts) != 0;
            res.paramsChanged = (a & kAsyncParams) != 0;
        }
        return res;
    }

    /** Egy könnyítő lépés elfogadása és beírása (load_advisor_apply). */
    LoadAdvisorResult apply(StepId id, int64_t to) {
        LoadAdvisorResult res;
        std::lock_guard<std::mutex> alk(mu_);
        BusyScope busyScope(busy_);
        const uint64_t t = now();
        Option opt;
        switch (w_.requestApply(id, to, t, &opt)) {
        case ApplyResult::Busy:
            res.code = LoadAdvisorResult::Code::Busy;
            return res;
        case ApplyResult::NotOffered:
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        default:
            break;
        }
        ParamData p = h_.readParams();
        const ParamData pBefore = p;
        AppliedEntry step;
        bool planned = false;
        bool chainStop = false;
        res.optsChanged = h_.modifyAudio([&](audioopt::AudioOptions& o) {
            if (h_.keepEqChain && !stepKeepsEqChain(id, o)) {   // K3, második védvonal: semmi nem íródik
                chainStop = true;
                return;
            }
            planned = planStep(opt, o, p, step);
            if (!planned) return;
            log_.record(step, unixNow());
            if (id == StepId::Preload) log_.commitLast();   // nincs mit visszaigazolni (a következő számtól hat)
            lastApplyMs_ = t;
            save();
            refreshJson();
            writeEntry(step, o, p);
        });
        if (!planned) {   // a listán szerepelt, de az értéke nem írható be: az állapot visszaáll
            if (chainStop) say(std::string("[Terhelés] A(z) ") + stepIdName(id) + " lépés leállítaná a hangzás-láncot (EQ): elutasítva.");
            w_.abortApply(t);
            res.code = LoadAdvisorResult::Code::Failed;
            return res;
        }
        if (std::memcmp(&p, &pBefore, sizeof(ParamData)) != 0) {
            writeParams(p);
            res.paramsChanged = true;
        }
        say("[Terhelés] Könnyítés: " + stepJson(opt.id, opt.hasValue, opt.from, opt.to));
        // A lejátszó a futó számra csak újranyitással veszi át az átalakító új beállítását. A híd magától
        // újrakonfigurál. A fokozat és az előbetöltés a meglévő útjukon, a következő számtól hat.
        if (isConverterStep(id) && (opt.paths & kPathPlayer) != 0 && h_.reopenForSettings) h_.reopenForSettings();
        return res;
    }

    /** Minden érvényben lévő könnyítés visszavonása (load_advisor_undo); utána a figyelő `snoozed`. */
    LoadAdvisorResult undo() {
        LoadAdvisorResult res;
        std::lock_guard<std::mutex> alk(mu_);
        if (log_.empty()) {
            res.code = LoadAdvisorResult::Code::NotOffered;
            return res;
        }
        ParamData p = h_.readParams();
        ActionLog::Change ch;
        h_.modifyAudio([&](audioopt::AudioOptions& o) {
            ch = log_.undoAll(o, p);
            announceTier(ch, p);
        });
        save();
        refreshJson();
        if (ch.params) writeParams(p);
        w_.notifyUndo(now());   // visszavonás után mindig `snoozed` (különben hurok)
        say("[Terhelés] A könnyítések visszavonva.");
        if (ch.stream && h_.reopenForSettings) h_.reopenForSettings();   // a szóló szám is a visszaállított beállítással
        res.optsChanged = ch.opts;
        res.paramsChanged = ch.params;
        return res;
    }

    /**
     * Külső beállításváltás (kliens üzenete, visszaállítás): az érintett könnyítés kiesik a listából; terhelést érintő
     * váltásnál a figyelő állapota is feloldódik, és beállási idő indul.
     */
    void externalChange(bool loadRelevant) {
        {
            std::lock_guard<std::mutex> alk(mu_);
            if (!log_.empty() && log_.prune(h_.readOpts(), h_.readParams())) {
                save();
                refreshJson();
            }
        }
        if (loadRelevant) w_.notifyLoadSettingsChanged();
    }

    /**
     * A figyelő eseménye (a figyelő szálán, a figyelő zárjai nélkül). Nyilvános, hogy a teszt a valódi Watcher nélkül is
     * meghívhassa; a motor nem hívja közvetlenül (az attach() köti be).
     */
    void onEvent(Event ev) {
        if (ev != Event::ApplyConfirmed && ev != Event::ApplyFailed) return;
        std::lock_guard<std::mutex> alk(mu_);
        if (ev == Event::ApplyConfirmed) {
            log_.commitLast();
            return;
        }
        // Sikertelen alkalmazás: a futó adatfolyam a határidőig nem vette át a lépést, a pillanatkép visszaíródik. Ha
        // közben már új lépés érkezett (a kérés megelőzte ezt a kezelőt), az marad: csak lejárt lépés íródik vissza.
        const uint64_t age = counterDelta(lastApplyMs_, now());
        if (age + 1500 < w_.applyTimeoutMs()) return;
        ParamData p = h_.readParams();
        ActionLog::Change ch;
        h_.modifyAudio([&](audioopt::AudioOptions& o) {
            ch = log_.rollbackLast(o, p);
            announceTier(ch, p);
        });
        save();
        refreshJson();
        if (ch.params) writeParams(p);
        say("[Terhelés] A könnyítés a határidőig nem lépett életbe; a beállítás visszaírva.");
        if (ch.stream && h_.reopenForSettings) h_.reopenForSettings();
        async_.fetch_or(kAsyncFailed | (ch.opts ? kAsyncOpts : 0u) | (ch.params ? kAsyncParams : 0u),
                        std::memory_order_relaxed);
    }

private:
    static constexpr uint32_t kAsyncFailed = 1u;   // utólagos esemény a hídnak: sikertelen alkalmazás
    static constexpr uint32_t kAsyncOpts = 2u;     // … és a hangopciók visszaíródtak
    static constexpr uint32_t kAsyncParams = 4u;   // … és a fokozat mentett mezői visszaíródtak

    struct BusyScope {
        std::atomic<bool>& f;
        explicit BusyScope(std::atomic<bool>& x) : f(x) { f.store(true, std::memory_order_relaxed); }
        ~BusyScope() { f.store(false, std::memory_order_relaxed); }
    };

    uint64_t now() const { return h_.clockMs ? h_.clockMs() : watchClockMs(); }
    int64_t unixNow() const { return h_.unixNow ? h_.unixNow() : static_cast<int64_t>(std::time(nullptr)); }
    void say(const std::string& line) const {
        if (h_.log) h_.log(line);
    }

    void announceTier(const ActionLog::Change& ch, const ParamData& p) const {
        if (ch.params && p.qualityTier == liveq::kTierBest && h_.announceTier) h_.announceTier(p.qualityTier);
    }

    /** mu_ alatt: a pillanatkép mentése. */
    void save() {
        if (!h_.saveDoc || !h_.saveDoc(log_.serialize())) say("[Terhelés] Figyelem: a load_advisor.json nem írható.");
    }

    /** mu_ alatt: az `applied` töredék frissítése. */
    void refreshJson() {
        const std::string j = log_.json();
        std::lock_guard<std::mutex> lk(jsonMu_);
        appliedJson_ = j;
    }

    /** A tanácsadó paraméterírása: a beállítás inicializált, és a tartományon belül marad. */
    void writeParams(ParamData p) {
        p.set(kFlagInitialized, true);
        sanitizeParams(p);
        h_.writeParams(p);
    }

    Watcher& w_;
    AdvisorHooks h_;
    mutable std::mutex mu_;
    ActionLog log_;                      // mu_ alatt
    uint64_t lastApplyMs_ = 0;           // a legutóbb elfogadott lépés ideje (a figyelő óráján); mu_ alatt
    mutable std::mutex jsonMu_;
    std::string appliedJson_;            // jsonMu_ alatt
    std::atomic<bool> busy_{false};
    std::atomic<uint32_t> async_{0};
};

} // namespace ee_analyzer::load::overload
