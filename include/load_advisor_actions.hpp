#pragma once
/**
 * @file load_advisor_actions.hpp
 * @brief Valódi túlterhelés, 3b lépés: a könnyítő lépések beírása a beállításokba, az érvényben lévő könnyítések
 *        listája (`applied`), a mezőnkénti visszavonás és a pillanatkép-fájl. Tiszta logika: szál, zár és motor
 *        nélkül; a hívó (a motor) sorosítja a hívásokat.
 *
 * Mit csinál:
 *   - planStep(): egy elfogadott lépésből (overload_policy.hpp, Option) kiszámolja, mely beállításmezők változnak, a
 *     mostani és az új értékükkel. A `tier` lépés a valódi fokozat-alkalmazót hívja (liveq::applyTierWithUpsample),
 *     ugyanazt, amit a set_quality_tier üzenet.
 *   - ActionLog: az érvényben lévő könnyítések. Minden mezőnek egyetlen bejegyzés a gazdája; az őrzi a tanácsadó
 *     előtti értéket (`before`) és azt, amit a tanácsadó beírt (`after`).
 *
 * A visszavonás szabálya (terv 4.2 / 5., K6):
 *   - Egy mező csak akkor áll vissza, ha a mostani értéke még az, amit a tanácsadó beírt. Amit a felhasználó közben
 *     kézzel átállított, azt a visszavonás nem írja felül.
 *   - Ha egy bejegyzés bármelyik mezőjét kézzel átállították, a bejegyzés kiesik a listából (prune()). Kivétel a
 *     dither: a kikapcsolt dither nem fokozatváltás (a fokozat a kikapcsolt dithert nem írja, liveq::applyTier).
 *
 * Mit NEM csinál:
 *   - Nem ír a motorba, nem nyitja újra a számot, és nem dönt arról, ajánlható-e egy lépés (az az OverloadPolicy).
 *   - A fájlt csak a saveToFile() / loadFromFile() érinti; a motor hívja őket.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "audio_options.hpp"
#include "live_quality.hpp"
#include "mini_json.hpp"
#include "overload_policy.hpp"
#include "param_block.hpp"

namespace ee_analyzer::load::overload {

/** A beállításmezők, amelyeket egy könnyítő lépés írhat. Az EqMode előttiek a hangopcióké, a többi a fokozat mentett mezője. */
enum class Field : uint8_t {
    UpsampleThreads,
    UpsampleEngine,
    UpsamplePreset,
    UpsampleTaps,
    UpsampleMaxRate,
    UpsampleSystemAudio,
    UpsampleRule,
    Preload,
    UpsamplePrecision,
    UpsamplePhase,
    UpsamplePassbandEnd,
    UpsampleStopbandBegin,
    EqMode,
    EqDecramp,
    PlayerEqRank,
    SubsonicMode,
    MonoMode,
    LoudMode,
    LimOversampling,
    DitherMode,
    QualityTier,
};

inline constexpr size_t kFieldCount = 21;

/** A mező neve a pillanatkép-fájlban (a hangopcióknál az audio.json kulcsa). */
inline constexpr const char* fieldName(Field f) noexcept {
    switch (f) {
    case Field::UpsampleThreads: return "upsampleThreads";
    case Field::UpsampleEngine: return "upsampleEngine";
    case Field::UpsamplePreset: return "upsamplePreset";
    case Field::UpsampleTaps: return "upsampleTaps";
    case Field::UpsampleMaxRate: return "upsampleMaxRate";
    case Field::UpsampleSystemAudio: return "upsampleSystemAudio";
    case Field::UpsampleRule: return "upsampleRule";
    case Field::Preload: return "preload";
    case Field::UpsamplePrecision: return "upsamplePrecision";
    case Field::UpsamplePhase: return "upsamplePhase";
    case Field::UpsamplePassbandEnd: return "upsamplePassbandEnd";
    case Field::UpsampleStopbandBegin: return "upsampleStopbandBegin";
    case Field::EqMode: return "eqMode";
    case Field::EqDecramp: return "eqDecramp";
    case Field::PlayerEqRank: return "playerEqRank";
    case Field::SubsonicMode: return "subsonicMode";
    case Field::MonoMode: return "monoMode";
    case Field::LoudMode: return "loudMode";
    case Field::LimOversampling: return "limOversampling";
    case Field::DitherMode: return "ditherMode";
    default: return "qualityTier";
    }
}

/** A fokozat mentett mezője-e (ParamData); különben hangopció (AudioOptions). */
inline constexpr bool isParamField(Field f) noexcept { return static_cast<uint8_t>(f) >= static_cast<uint8_t>(Field::EqMode); }

/** A lejátszó futó adatfolyamának átalakítóját meghatározó hangopció-e (csak újranyitással hat a szóló számra). */
inline constexpr bool isStreamField(Field f) noexcept {
    return f == Field::UpsampleThreads || f == Field::UpsampleEngine || f == Field::UpsampleMaxRate ||
           f == Field::UpsampleRule;
}

/** A lépés a lejátszó futó átalakítóját állítja-e (two_threads, engine, max_rate, upsample_off). */
inline constexpr bool isConverterStep(StepId id) noexcept {
    return id == StepId::TwoThreads || id == StepId::Engine || id == StepId::MaxRate || id == StepId::UpsampleOff;
}

inline bool fieldFromName(const std::string& name, Field& out) noexcept {
    for (size_t i = 0; i < kFieldCount; ++i) {
        const Field f = static_cast<Field>(i);
        if (name == fieldName(f)) {
            out = f;
            return true;
        }
    }
    return false;
}

/** A lépésazonosító a protokoll nevéből (5.1 `id`); ismeretlen névre hamis. */
inline bool stepIdFromName(const std::string& name, StepId& out) noexcept {
    constexpr std::array<StepId, 7> kAll{ StepId::TwoThreads, StepId::Engine,      StepId::MaxRate, StepId::LiveOff,
                                          StepId::Tier,       StepId::UpsampleOff, StepId::Preload };
    for (const StepId s : kAll) {
        if (name == stepIdName(s)) {
            out = s;
            return true;
        }
    }
    return false;
}

/** A fokozat a protokoll nevéből (`best` / `balanced` / `low`); más névre Tier::Custom. */
inline Tier tierFromName(const std::string& name) noexcept {
    if (name == "best") return Tier::Best;
    if (name == "balanced") return Tier::Balanced;
    if (name == "low") return Tier::Low;
    return Tier::Custom;
}

/**
 * A `load_advisor_apply` üzenet `to` mezője (terv 5.1): a `tier` lépésnél név (`best` / `balanced` / `low`), az
 * `engine` és a `max_rate` lépésnél egész szám; a többi lépés nem hordoz értéket (a mező nem számít).
 * Hamis, ha az értéket hordozó lépésnél a mező hiányzik, rossz típusú vagy nem egész.
 */
inline bool parseStepTo(StepId id, const json::Value* to, int64_t& out) noexcept {
    out = 0;
    if (id == StepId::Tier) {
        if (to == nullptr || to->type != json::Value::Type::String) return false;
        const Tier t = tierFromName(to->str);
        if (t == Tier::Custom) return false;
        out = static_cast<int64_t>(t);
        return true;
    }
    if (id == StepId::Engine || id == StepId::MaxRate) {
        if (to == nullptr || to->type != json::Value::Type::Number || !std::isfinite(to->num)) return false;
        if (to->num < 0.0 || to->num > 1.0e9 || to->num != std::floor(to->num)) return false;
        out = static_cast<int64_t>(to->num);
        return true;
    }
    return true;
}

/**
 * Terhelést érintő hangopció változott-e (a „Most nem” ettől oldódik fel, és beállási idő indul): a
 * felmintavételezés mezői, a rátamód és a kizárólagos mód. Más mező (pl. ReplayGain, hálózati vevő) nem számít.
 */
inline bool loadSettingsDiffer(const audioopt::AudioOptions& a, const audioopt::AudioOptions& b) noexcept {
    return a.upsampleRule != b.upsampleRule || a.upsampleEngine != b.upsampleEngine ||
           a.downsampleEngine != b.downsampleEngine || a.upsampleSystemAudio != b.upsampleSystemAudio ||
           a.upsamplePreset != b.upsamplePreset || a.upsamplePassbandEnd != b.upsamplePassbandEnd ||
           a.upsampleStopbandBegin != b.upsampleStopbandBegin || a.upsamplePrecision != b.upsamplePrecision ||
           a.upsamplePhase != b.upsamplePhase || a.upsampleTaps != b.upsampleTaps || a.upsampleThreads != b.upsampleThreads ||
           a.upsampleMaxRate != b.upsampleMaxRate || a.dedicatedCore != b.dedicatedCore || a.rateMode != b.rateMode ||
           a.fixedRate != b.fixedRate || a.exclusive != b.exclusive;
}

/** A fokozat mentett mezői vagy a konvolver kapcsolója változott-e (terhelést érintő láncbeállítás). */
inline bool loadSettingsDiffer(const ParamData& a, const ParamData& b) noexcept {
    return a.eqMode != b.eqMode || a.eqDecramp != b.eqDecramp || a.playerEqRank != b.playerEqRank ||
           a.subsonicMode != b.subsonicMode || a.monoMode != b.monoMode || a.loudMode != b.loudMode ||
           a.limOversampling != b.limOversampling || a.ditherMode != b.ditherMode || a.qualityTier != b.qualityTier ||
           a.has(kFlagConvolver) != b.has(kFlagConvolver);
}

/** A tört szűrőértékek egészként (milliomod), a mentett audio.json hat tizedesével azonos pontossággal. */
inline int64_t toMicro(double v) noexcept { return static_cast<int64_t>(std::llround(v * 1e6)); }
inline double fromMicro(int64_t v) noexcept { return static_cast<double>(v) / 1e6; }

inline int64_t readField(Field f, const audioopt::AudioOptions& o, const ParamData& p) noexcept {
    switch (f) {
    case Field::UpsampleThreads: return o.upsampleThreads;
    case Field::UpsampleEngine: return o.upsampleEngine;
    case Field::UpsamplePreset: return o.upsamplePreset;
    case Field::UpsampleTaps: return o.upsampleTaps;
    case Field::UpsampleMaxRate: return static_cast<int64_t>(o.upsampleMaxRate);
    case Field::UpsampleSystemAudio: return o.upsampleSystemAudio ? 1 : 0;
    case Field::UpsampleRule: return static_cast<int64_t>(o.upsampleRule);
    case Field::Preload: return o.preload ? 1 : 0;
    case Field::UpsamplePrecision: return o.upsamplePrecision;
    case Field::UpsamplePhase: return toMicro(o.upsamplePhase);
    case Field::UpsamplePassbandEnd: return toMicro(o.upsamplePassbandEnd);
    case Field::UpsampleStopbandBegin: return toMicro(o.upsampleStopbandBegin);
    case Field::EqMode: return p.eqMode;
    case Field::EqDecramp: return p.eqDecramp;
    case Field::PlayerEqRank: return p.playerEqRank;
    case Field::SubsonicMode: return p.subsonicMode;
    case Field::MonoMode: return p.monoMode;
    case Field::LoudMode: return p.loudMode;
    case Field::LimOversampling: return p.limOversampling;
    case Field::DitherMode: return p.ditherMode;
    default: return p.qualityTier;
    }
}

inline void writeField(Field f, int64_t v, audioopt::AudioOptions& o, ParamData& p) noexcept {
    switch (f) {
    case Field::UpsampleThreads: o.upsampleThreads = static_cast<int>(v); break;
    case Field::UpsampleEngine: o.upsampleEngine = static_cast<int>(v); break;
    case Field::UpsamplePreset: o.upsamplePreset = static_cast<int>(v); break;
    case Field::UpsampleTaps: o.upsampleTaps = static_cast<int>(v); break;
    case Field::UpsampleMaxRate: o.upsampleMaxRate = static_cast<uint32_t>(v); break;
    case Field::UpsampleSystemAudio: o.upsampleSystemAudio = v != 0; break;
    case Field::UpsampleRule: o.upsampleRule = static_cast<audioopt::UpsampleRule>(static_cast<int>(v)); break;
    case Field::Preload: o.preload = v != 0; break;
    case Field::UpsamplePrecision: o.upsamplePrecision = static_cast<int>(v); break;
    case Field::UpsamplePhase: o.upsamplePhase = fromMicro(v); break;
    case Field::UpsamplePassbandEnd: o.upsamplePassbandEnd = fromMicro(v); break;
    case Field::UpsampleStopbandBegin: o.upsampleStopbandBegin = fromMicro(v); break;
    case Field::EqMode: p.eqMode = static_cast<int32_t>(v); break;
    case Field::EqDecramp: p.eqDecramp = static_cast<int32_t>(v); break;
    case Field::PlayerEqRank: p.playerEqRank = static_cast<int32_t>(v); break;
    case Field::SubsonicMode: p.subsonicMode = static_cast<int32_t>(v); break;
    case Field::MonoMode: p.monoMode = static_cast<int32_t>(v); break;
    case Field::LoudMode: p.loudMode = static_cast<int32_t>(v); break;
    case Field::LimOversampling: p.limOversampling = static_cast<int32_t>(v); break;
    case Field::DitherMode: p.ditherMode = static_cast<int32_t>(v); break;
    default: p.qualityTier = static_cast<int32_t>(v); break;
    }
}

/** Egy mező változása: a tanácsadó előtti és a tanácsadó által beírt érték. */
struct FieldChange {
    Field field = Field::UpsampleThreads;
    int64_t before = 0;
    int64_t after = 0;
};

/** Egy érvényben lévő könnyítés (5.1 `applied` eleme) a hozzá tartozó mezőkkel. */
struct AppliedEntry {
    StepId id = StepId::Preload;
    bool hasValue = false; // van-e `from` / `to` (engine, max_rate, tier)
    int64_t from = 0;
    int64_t to = 0;
    std::vector<FieldChange> changes;
};

/** A felmintavételezés felső korlátjának érvényes, nem nulla értéke-e (audioopt::kUpsampleMaxRateChoices). */
inline bool isValidMaxRate(int64_t hz) noexcept {
    if (hz <= 0) return false;
    return std::find(audioopt::kUpsampleMaxRateChoices.begin(), audioopt::kUpsampleMaxRateChoices.end(),
                     static_cast<int>(hz)) != audioopt::kUpsampleMaxRateChoices.end();
}

/**
 * Egy lépés beírása a beállítások MÁSOLATÁBA. Hamis, ha a lépés értéke érvénytelen (ilyenkor semmi nem változik):
 * `max_rate` csak a választható, nem nulla korláttal (minden más értéket a beállítás 0-ra, vagyis korlát nélkülire
 * igazítana, terv 3.2); `engine` 0–2; `tier` 1–3.
 */
inline bool applyStepTo(const Option& opt, audioopt::AudioOptions& o, ParamData& p) noexcept {
    switch (opt.id) {
    case StepId::TwoThreads:
        o.upsampleThreads = 2;
        return true;
    case StepId::Engine:
        if (opt.to < 0 || opt.to > 2) return false;
        o.upsampleEngine = static_cast<int>(opt.to);
        return true;
    case StepId::MaxRate:
        if (!isValidMaxRate(opt.to)) return false;
        o.upsampleMaxRate = static_cast<uint32_t>(opt.to);
        return true;
    case StepId::LiveOff:
        o.upsampleSystemAudio = false;
        return true;
    case StepId::Tier:
        if (opt.to < liveq::kTierLow || opt.to > liveq::kTierBest) return false;
        liveq::applyTierWithUpsample(p, o, static_cast<int32_t>(opt.to));
        return true;
    case StepId::UpsampleOff:
        o.upsampleRule = audioopt::UpsampleRule::Off;
        return true;
    case StepId::Preload:
        o.preload = true;
        return true;
    }
    return false;
}

/**
 * Egy lépés terve: mely mezők változnak a mostani beállításhoz képest. Hamis, ha a lépés értéke érvénytelen.
 * A `changes` lehet üres: a beállítás már az új érték, csak a futó adatfolyam nem vette még át (ilyenkor elég az
 * újranyitás, visszavonni nincs mit).
 */
inline bool planStep(const Option& opt, const audioopt::AudioOptions& o, const ParamData& p, AppliedEntry& out) {
    audioopt::AudioOptions o2 = o;
    ParamData p2 = p;
    if (!applyStepTo(opt, o2, p2)) return false;
    out = AppliedEntry{};
    out.id = opt.id;
    out.hasValue = opt.hasValue;
    out.from = opt.from;
    out.to = opt.to;
    for (size_t i = 0; i < kFieldCount; ++i) {
        const Field f = static_cast<Field>(i);
        const int64_t before = readField(f, o, p), after = readField(f, o2, p2);
        if (before != after) out.changes.push_back({ f, before, after });
    }
    return true;
}

/** Egy terv beírása a beállításokba (minden mező az `after` értékét kapja). */
inline void writeEntry(const AppliedEntry& e, audioopt::AudioOptions& o, ParamData& p) noexcept {
    for (const FieldChange& c : e.changes) writeField(c.field, c.after, o, p);
}

/** Az érvényben lévő könnyítések listája. Nem szálbiztos: a hívó sorosít. */
class ActionLog {
public:
    /** Mi változott egy visszaállításnál (a motor ebből tudja, mit kell újra beírnia és szétküldenie). */
    struct Change {
        bool opts = false;   // a hangopciók változtak
        bool params = false; // a fokozat mentett mezői változtak
        // Az átalakítót a futó adatfolyamon is érintő mező állt vissza (szálak, motor, felső korlát, a
        // felmintavételezés kapcsolója; a `tier` lépés motorja nem): a lejátszó csak újranyitással veszi át.
        bool stream = false;
        bool any() const noexcept { return opts || params; }
    };

    /** Egy bejegyzés ennyi lehet legfeljebb (a fájl olvasásánál is ez a korlát). */
    static constexpr size_t kMaxEntries = 16;

    bool empty() const noexcept { return entries_.empty(); }
    const std::vector<AppliedEntry>& entries() const noexcept { return entries_; }
    /** Az első érvényben lévő könnyítés ideje (Unix-idő, s); üres listánál 0. */
    int64_t appliedAt() const noexcept { return entries_.empty() ? 0 : appliedAt_; }

    /**
     * Egy most beírt lépés felvétele. A mezők gazdája mindig egyetlen bejegyzés:
     *   - ha egy mezőt korábbi bejegyzés már átírt, az eredeti (tanácsadó előtti) érték öröklődik, és a mező átkerül;
     *   - azonos azonosítójú lépés a meglévő bejegyzésbe olvad (a `from` az első lépésé, a `to` az utolsóé).
     * Üres tervnél (nincs változó mező) nem történik semmi. A hívás előtti állapot megmarad a rollbackLast()-hoz.
     */
    void record(const AppliedEntry& step, int64_t nowUnix) {
        prev_ = entries_;
        prevAppliedAt_ = appliedAt_;
        last_ = step;
        hasLast_ = true;
        if (step.changes.empty()) return;

        AppliedEntry e = step;
        for (FieldChange& c : e.changes) {
            for (AppliedEntry& old : entries_) {
                const auto it = std::find_if(old.changes.begin(), old.changes.end(),
                                             [&](const FieldChange& x) { return x.field == c.field; });
                if (it == old.changes.end()) continue;
                c.before = it->before;
                old.changes.erase(it);
            }
        }
        // Olyan mező, amelyik visszakerült az eredeti értékére, nem könnyítés többé.
        e.changes.erase(std::remove_if(e.changes.begin(), e.changes.end(),
                                       [](const FieldChange& c) { return c.before == c.after; }),
                        e.changes.end());

        const auto same = std::find_if(entries_.begin(), entries_.end(),
                                       [&](const AppliedEntry& x) { return x.id == e.id; });
        if (same != entries_.end()) {
            same->to = e.to;
            same->hasValue = e.hasValue;
            for (const FieldChange& c : e.changes) same->changes.push_back(c);
        } else if (!e.changes.empty()) {
            if (entries_.empty()) appliedAt_ = nowUnix;
            entries_.push_back(std::move(e));
        }
        dropEmpty();
        while (entries_.size() > kMaxEntries) entries_.erase(entries_.begin());
    }

    /**
     * A legutóbb felvett lépés visszaírása (sikertelen alkalmazás, terv 4.1): a lépés mezői a lépés előtti értéküket
     * kapják, de csak ha még a lépés által beírt értéken állnak; a lista a lépés előtti állapotra áll vissza.
     */
    Change rollbackLast(audioopt::AudioOptions& o, ParamData& p) {
        Change ch;
        if (!hasLast_) return ch;
        restoreFields(last_, o, p, ch);
        entries_ = prev_;
        appliedAt_ = prevAppliedAt_;
        clearLast();
        prune(o, p);
        return ch;
    }

    /** A legutóbbi lépés visszaigazolva: a rollbackLast() többé nem hat rá. */
    void commitLast() noexcept { clearLast(); }

    /**
     * Visszavonás (terv 4.2 / 5.): minden bejegyzés minden mezője a tanácsadó előtti értékét kapja, ha a mostani
     * értéke még az, amit a tanácsadó beírt. A lista kiürül.
     */
    Change undoAll(audioopt::AudioOptions& o, ParamData& p) {
        Change ch;
        for (const AppliedEntry& e : entries_) restoreFields(e, o, p, ch);
        entries_.clear();
        appliedAt_ = 0;
        clearLast();
        return ch;
    }

    /**
     * Külső beállításváltás után: kiesik minden bejegyzés, amelynek valamelyik mezője már nem a tanácsadó által
     * beírt értéken áll. Igaz, ha a lista változott.
     */
    bool prune(const audioopt::AudioOptions& o, const ParamData& p) {
        const size_t n = entries_.size();
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                      [&](const AppliedEntry& e) { return !stillInEffect(e, o, p); }),
                       entries_.end());
        if (entries_.empty()) appliedAt_ = 0;
        if (entries_.size() != n) clearLast();
        return entries_.size() != n;
    }

    /** Egy lépés bejegyzésének eldobása (a felhasználó maga váltott fokozatot: a `tier` bejegyzés kiesik). */
    bool drop(StepId id) {
        const size_t n = entries_.size();
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const AppliedEntry& e) { return e.id == id; }),
                       entries_.end());
        if (entries_.empty()) appliedAt_ = 0;
        if (entries_.size() != n) clearLast();
        return entries_.size() != n;
    }

    /** ",\"applied\":[…],\"appliedAt\":N" a `loadAdvisor` objektumba (5.1); üres listánál üres szöveg. */
    std::string json() const {
        if (entries_.empty()) return {};
        std::string s = ",\"applied\":[";
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (i) s += ',';
            s += stepJson(entries_[i].id, entries_[i].hasValue, entries_[i].from, entries_[i].to);
        }
        s += "],\"appliedAt\":" + std::to_string(appliedAt_);
        return s;
    }

    /** A pillanatkép-fájl tartalma (JSON). Üres listánál is érvényes dokumentum. */
    std::string serialize() const {
        std::string s = "{\"v\":1,\"appliedAt\":" + std::to_string(appliedAt()) + ",\"entries\":[";
        for (size_t i = 0; i < entries_.size(); ++i) {
            const AppliedEntry& e = entries_[i];
            if (i) s += ',';
            s += std::string("{\"id\":\"") + stepIdName(e.id) + "\",\"hasValue\":" + (e.hasValue ? "true" : "false") +
                 ",\"from\":" + std::to_string(e.from) + ",\"to\":" + std::to_string(e.to) + ",\"fields\":[";
            for (size_t k = 0; k < e.changes.size(); ++k) {
                const FieldChange& c = e.changes[k];
                if (k) s += ',';
                s += std::string("{\"f\":\"") + fieldName(c.field) + "\",\"b\":" + std::to_string(c.before) +
                     ",\"a\":" + std::to_string(c.after) + "}";
            }
            s += "]}";
        }
        s += "]}";
        return s;
    }

    /**
     * A pillanatkép betöltése. Szigorú: ismeretlen verzió, azonosító vagy mezőnév, hibás típus, nem egész szám, vagy
     * egy mező két gazdával -> hamis, és a lista ÜRES marad (hibás fájlból semmit nem állítunk vissza).
     */
    bool deserialize(const std::string& text) {
        entries_.clear();
        appliedAt_ = 0;
        clearLast();
        using T = json::Value::Type;
        json::Value v;
        if (!json::parse(text, v) || v.type != T::Object) return false;
        const json::Value* ver = v.get("v");
        const json::Value* at = v.get("appliedAt");
        const json::Value* list = v.get("entries");
        int64_t atVal = 0;
        if (!ver || ver->type != T::Number || ver->num != 1.0) return false;
        if (!at || !asInt(*at, atVal) || atVal < 0) return false;
        if (!list || list->type != T::Array || list->arr.size() > kMaxEntries) return false;

        std::vector<AppliedEntry> out;
        std::array<bool, kFieldCount> owned{};
        for (const json::Value& ev : list->arr) {
            if (ev.type != T::Object) return false;
            const json::Value* id = ev.get("id");
            const json::Value* hv = ev.get("hasValue");
            const json::Value* from = ev.get("from");
            const json::Value* to = ev.get("to");
            const json::Value* fields = ev.get("fields");
            AppliedEntry e;
            if (!id || id->type != T::String || !stepIdFromName(id->str, e.id)) return false;
            if (!hv || hv->type != T::Bool) return false;
            e.hasValue = hv->b;
            if (!from || !asInt(*from, e.from) || !to || !asInt(*to, e.to)) return false;
            if (!fields || fields->type != T::Array || fields->arr.empty() || fields->arr.size() > kFieldCount) return false;
            for (const json::Value& fv : fields->arr) {
                if (fv.type != T::Object) return false;
                const json::Value* f = fv.get("f");
                const json::Value* b = fv.get("b");
                const json::Value* a = fv.get("a");
                FieldChange c;
                if (!f || f->type != T::String || !fieldFromName(f->str, c.field)) return false;
                if (!b || !asInt(*b, c.before) || !a || !asInt(*a, c.after)) return false;
                const size_t k = static_cast<size_t>(c.field);
                if (owned[k]) return false;
                owned[k] = true;
                e.changes.push_back(c);
            }
            for (const AppliedEntry& x : out) {
                if (x.id == e.id) return false;
            }
            out.push_back(std::move(e));
        }
        entries_ = std::move(out);
        appliedAt_ = entries_.empty() ? 0 : atVal;
        return true;
    }

    /** Mentés fájlba (ideiglenes fájl + átnevezés, hogy félig írt fájl ne maradjon). */
    bool saveToFile(const std::string& path) const {
        const std::string tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            const std::string doc = serialize();
            f.write(doc.data(), static_cast<std::streamsize>(doc.size()));
            if (!f) return false;
        }
#if defined(_WIN32)
        std::remove(path.c_str()); // Windowson az átnevezés létező célra nem megy
#endif
        return std::rename(tmp.c_str(), path.c_str()) == 0;
    }

    /** Betöltés fájlból. Hiányzó fájl: üres lista, igaz. Hibás fájl: üres lista, hamis. */
    bool loadFromFile(const std::string& path) {
        entries_.clear();
        appliedAt_ = 0;
        clearLast();
        std::ifstream f(path, std::ios::binary);
        if (!f) return true;
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return deserialize(text);
    }

private:
    static bool asInt(const json::Value& v, int64_t& out) noexcept {
        if (v.type != json::Value::Type::Number || !std::isfinite(v.num)) return false;
        if (v.num < -9.0e15 || v.num > 9.0e15 || v.num != std::floor(v.num)) return false;
        out = static_cast<int64_t>(v.num);
        return true;
    }

    /** A mező a tanácsadó által beírt értéken áll-e (a kikapcsolt dither nem számít kézi váltásnak). */
    static bool fieldUntouched(const FieldChange& c, const audioopt::AudioOptions& o, const ParamData& p) noexcept {
        const int64_t cur = readField(c.field, o, p);
        return cur == c.after || (c.field == Field::DitherMode && cur == 0);
    }

    static bool stillInEffect(const AppliedEntry& e, const audioopt::AudioOptions& o, const ParamData& p) noexcept {
        for (const FieldChange& c : e.changes) {
            if (!fieldUntouched(c, o, p)) return false;
        }
        return !e.changes.empty();
    }

    static void restoreFields(const AppliedEntry& e, audioopt::AudioOptions& o, ParamData& p, Change& ch) noexcept {
        for (const FieldChange& c : e.changes) {
            if (readField(c.field, o, p) != c.after) continue; // kézzel átállították (vagy a dither ki van kapcsolva)
            writeField(c.field, c.before, o, p);
            if (isParamField(c.field)) ch.params = true;
            else ch.opts = true;
            if (e.id != StepId::Tier && isStreamField(c.field)) ch.stream = true;
        }
    }

    void dropEmpty() {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                      [](const AppliedEntry& e) { return e.changes.empty(); }),
                       entries_.end());
        if (entries_.empty()) appliedAt_ = 0;
    }

    void clearLast() noexcept {
        hasLast_ = false;
        prev_.clear();
        last_ = AppliedEntry{};
    }

    std::vector<AppliedEntry> entries_;
    int64_t appliedAt_ = 0;
    // A legutóbbi record() előtti állapot és maga a lépés (a sikertelen alkalmazás visszaírásához).
    std::vector<AppliedEntry> prev_;
    int64_t prevAppliedAt_ = 0;
    AppliedEntry last_;
    bool hasLast_ = false;
};

} // namespace ee_analyzer::load::overload
