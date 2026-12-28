#pragma once
/**
 * @file auto_profile.hpp
 * @brief Automatikus profilváltás kimenetenként (BT-EQ terv, A2 lépés).
 *
 * A motor maga dönt és maga tölt be, a felület nélkül is:
 *  - a beállítás (auto_profile_config): be/ki, négy kategória (headphones, speakers, usb_dac, bluetooth) és az
 *    eszközre szóló lista (devices: nyelő azonosítója → profilnév); fájlba mentve, újraindítás után is megmarad;
 *  - a kimenet besorolása: a platform "kind" mezője ("bluetooth") az első, utána a név és a leírás alapján;
 *  - a profil kiválasztása: az eszközre szóló bejegyzés erősebb a kategóriánál (előbb az azonosító, utána a leírás –
 *    Windowson a BT-végpont azonosítója újrapárosításkor megváltozhat, a név marad);
 *  - a profil (presets.json bejegyzés) alkalmazása a ParamData-ra a gui5 selectPreset() szabályai szerint
 *    (sávok, csatornánkénti sávok, preamp, EQ-mód, csatornánkénti késleltetés, IR-profilnál a Konvolver);
 *  - a profil elhagyható "chain" mezője: a teljes hanglánc (applyChain). Ugyanez az út szolgálja ki a load_profile
 *    üzenetet is.
 */
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <string>

#include "compressor_json.hpp"
#include "harmonics_json.hpp"
#include "mini_json.hpp"
#include "out_stage.hpp"
#include "param_block.hpp"

namespace ee_analyzer::autoprofile {

constexpr size_t kMaxDevices = 64;      // eszközre szóló bejegyzések legfeljebb
constexpr size_t kMaxKeyLen = 512;      // nyelő azonosítója / leírása
constexpr size_t kMaxNameLen = 256;     // profilnév

/** A négy kategória (a régi kliensek az első hármat ismerik). */
inline constexpr const char* kCategories[] = { "headphones", "speakers", "usb_dac", "bluetooth" };

inline bool isCategory(const std::string& k) {
    for (const char* c : kCategories)
        if (k == c) return true;
    return false;
}

struct Config {
    bool enabled = false;
    std::map<std::string, std::string> mappings;   // kategória → profilnév (csak a négy ismert kulcs)
    std::map<std::string, std::string> devices;    // nyelő azonosítója (vagy Windowson a leírása) → profilnév
};

/** A ténylegesen szóló kimeneti eszköz (az „Alapértelmezett” választásnál is a valódi eszköz). */
struct OutputDevice {
    std::string key;    // Linux: nyelő neve (bluez_output.<MAC>.<profil>), Windows: végpont-azonosító, macOS: UID
    std::string desc;   // olvasható név
    std::string kind;   // a platform besorolása ("bluetooth", "usb", "speaker", …; lehet üres)
};

// ---------------------------------------------------------------------------------------------------------------
// JSON kiírás (a mini_json csak olvas)
// ---------------------------------------------------------------------------------------------------------------

inline void appendJsonString(std::string& out, const std::string& s) {
    out += '"';
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out += ch;   // UTF-8 változatlanul
            }
        }
    }
    out += '"';
}

inline void appendJsonNumber(std::string& out, double v) {
    if (!std::isfinite(v)) { out += "0"; return; }
    char buf[40];
    // A legrövidebb alak, ami visszaolvasva ugyanazt a számot adja
    std::snprintf(buf, sizeof(buf), "%.15g", v);
    if (std::strtod(buf, nullptr) != v) std::snprintf(buf, sizeof(buf), "%.17g", v);
    out += buf;
}

inline void appendJson(std::string& out, const json::Value& v) {
    using T = json::Value::Type;
    switch (v.type) {
    case T::Null: out += "null"; break;
    case T::Bool: out += v.b ? "true" : "false"; break;
    case T::Number: appendJsonNumber(out, v.num); break;
    case T::String: appendJsonString(out, v.str); break;
    case T::Array: {
        out += '[';
        bool first = true;
        for (const auto& item : v.arr) {
            if (!first) out += ',';
            first = false;
            appendJson(out, item);
        }
        out += ']';
        break;
    }
    case T::Object: {
        out += '{';
        bool first = true;
        for (const auto& kv : v.obj) {
            if (!first) out += ',';
            first = false;
            appendJsonString(out, kv.first);
            out += ':';
            appendJson(out, kv.second);
        }
        out += '}';
        break;
    }
    }
}

inline std::string toJsonText(const json::Value& v) {
    std::string s;
    appendJson(s, v);
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Beállítás
// ---------------------------------------------------------------------------------------------------------------

/**
 * A "config" objektum átvétele a meglévőre (set_auto_profile_config és a mentett fájl):
 *  - enabled: ha szerepel;
 *  - mappings: a jelen lévő ismert kulcsok (a régi felület csak hármat küld: a "bluetooth" ilyenkor megmarad);
 *  - devices: ha szerepel, teljes csere (a régi felület nem küldi: a lista megmarad).
 * Ismeretlen kulcs, túl hosszú név, nem szöveges érték kimarad.
 */
inline void mergeConfig(Config& cfg, const json::Value& v) {
    if (v.type != json::Value::Type::Object) return;
    if (const json::Value* e = v.get("enabled")) cfg.enabled = e->numberOr(0.0) != 0.0;
    if (const json::Value* m = v.get("mappings"); m && m->type == json::Value::Type::Object) {
        for (const auto& kv : m->obj) {
            if (!isCategory(kv.first) || kv.second.type != json::Value::Type::String) continue;
            if (kv.second.str.size() > kMaxNameLen) continue;
            cfg.mappings[kv.first] = kv.second.str;
        }
    }
    if (const json::Value* d = v.get("devices"); d && d->type == json::Value::Type::Object) {
        cfg.devices.clear();
        for (const auto& kv : d->obj) {
            if (cfg.devices.size() >= kMaxDevices) break;
            if (kv.first.empty() || kv.first.size() > kMaxKeyLen) continue;
            if (kv.second.type != json::Value::Type::String) continue;
            if (kv.second.str.empty() || kv.second.str.size() > kMaxNameLen) continue;
            cfg.devices[kv.first] = kv.second.str;
        }
    }
}

/** A mentett fájl (vagy üres / hibás szöveg: alapállapot, kikapcsolva). */
inline Config parseConfig(const std::string& text) {
    Config cfg;
    json::Value v;
    if (!text.empty() && json::parse(text, v)) mergeConfig(cfg, v);
    return cfg;
}

/** {"enabled":…,"mappings":{"headphones":…,"speakers":…,"usb_dac":…,"bluetooth":…},"devices":{…}} */
inline std::string configJson(const Config& cfg) {
    std::string s = "{\"enabled\":";
    s += cfg.enabled ? "true" : "false";
    s += ",\"mappings\":{";
    bool first = true;
    for (const char* c : kCategories) {
        if (!first) s += ',';
        first = false;
        appendJsonString(s, c);
        s += ':';
        const auto it = cfg.mappings.find(c);
        appendJsonString(s, it == cfg.mappings.end() ? std::string() : it->second);
    }
    s += "},\"devices\":{";
    first = true;
    for (const auto& kv : cfg.devices) {
        if (!first) s += ',';
        first = false;
        appendJsonString(s, kv.first);
        s += ':';
        appendJsonString(s, kv.second);
    }
    s += "}}";
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Besorolás és profilválasztás
// ---------------------------------------------------------------------------------------------------------------

inline std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/**
 * A kimenet kategóriája. A Bluetooth a platform besorolásából (kind) vagy a PipeWire-nyelő nevéből (bluez_) jön –
 * korábban a BT-fejhallgató a név alapján „speakers” lett. Utána a régi szabály, de a leírást is nézve (Windowson és
 * macOS-en a nyelő neve azonosító, abban nincs „headphone” vagy „usb”).
 */
inline std::string categoryOf(const OutputDevice& d) {
    if (d.kind == "bluetooth") return "bluetooth";
    const std::string text = lowerAscii(d.key + " " + d.desc);
    if (text.find("bluez") != std::string::npos) return "bluetooth";
    if (text.find("headphone") != std::string::npos || text.find("fejhallgat") != std::string::npos) return "headphones";
    if (d.kind == "usb" || text.find("dac") != std::string::npos || text.find("usb") != std::string::npos) return "usb_dac";
    return "speakers";
}

struct Choice {
    std::string profile;   // üres: nincs hozzárendelt profil
    std::string via;       // "device" vagy a kategória neve
};

inline Choice chooseProfile(const Config& cfg, const OutputDevice& d) {
    Choice c;
    if (!cfg.enabled || d.key.empty()) return c;
    if (const auto it = cfg.devices.find(d.key); it != cfg.devices.end() && !it->second.empty()) {
        c.profile = it->second;
        c.via = "device";
        return c;
    }
    if (!d.desc.empty()) {
        if (const auto it = cfg.devices.find(d.desc); it != cfg.devices.end() && !it->second.empty()) {
            c.profile = it->second;
            c.via = "device";
            return c;
        }
    }
    const std::string cat = categoryOf(d);
    if (const auto it = cfg.mappings.find(cat); it != cfg.mappings.end() && !it->second.empty()) {
        c.profile = it->second;
        c.via = cat;
    }
    return c;
}

// ---------------------------------------------------------------------------------------------------------------
// Profil alkalmazása (a gui5 selectPreset / normBand / normEqMode szabályai)
// ---------------------------------------------------------------------------------------------------------------

/** A JavaScript Number() megfelelője: hiányzó → NaN, null → 0, logikai → 0/1, szöveg → szám vagy NaN. */
inline double jsNumber(const json::Value* v) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    if (!v) return nan;
    switch (v->type) {
    case json::Value::Type::Null: return 0.0;
    case json::Value::Type::Bool: return v->b ? 1.0 : 0.0;
    case json::Value::Type::Number: return v->num;
    case json::Value::Type::String: {
        size_t a = 0, b = v->str.size();
        while (a < b && std::isspace(static_cast<unsigned char>(v->str[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(v->str[b - 1]))) --b;
        if (a == b) return 0.0;
        const std::string t = v->str.substr(a, b - a);
        char* end = nullptr;
        const double r = std::strtod(t.c_str(), &end);
        return (end && *end == '\0') ? r : nan;
    }
    default: return nan;
    }
}

inline double clampFinite(const json::Value* v, double lo, double hi, double fallback) {
    const double n = jsNumber(v);
    if (!std::isfinite(n)) return fallback;
    return std::min(hi, std::max(lo, n));
}

inline int clampInt(const json::Value* v, int lo, int hi, int fallback) {
    const double n = jsNumber(v);
    if (!std::isfinite(n)) return fallback;
    return static_cast<int>(std::min<double>(hi, std::max<double>(lo, std::trunc(n))));
}

/** Egy profil-sáv (presets.json) a motor sávjává; false: nem objektum (kimarad). */
inline bool normBand(const json::Value& b, EqBandPod& out) {
    if (b.type != json::Value::Type::Object) return false;
    out = EqBandPod{};
    const json::Value* type = b.get("type");
    const bool legacy = type && type->type == json::Value::Type::String;
    if (legacy) {
        const std::string t = lowerAscii(type->str);
        out.type = t == "peaking" ? 1 : t == "lowshelf" ? 5 : t == "highshelf" ? 3 : t == "lowpass" ? 4
                 : t == "highpass" ? 2 : 1;
        out.mode = 6;
        out.slope = 0;
    } else {
        out.type = clampInt(type, 0, 11, 1);
        const json::Value* mode = b.get("mode");
        out.mode = mode ? clampInt(mode, 0, 6, 0) : 0;
        const json::Value* slope = b.get("slope");
        out.slope = (slope && slope->type != json::Value::Type::Null) ? clampInt(slope, 0, 3, 0) : 0;
    }
    out.freq = static_cast<float>(clampFinite(b.get("freq"), 10.0, 24000.0, 1000.0));
    out.gainDb = static_cast<float>(clampFinite(b.get("gain"), -36.0, 36.0, 0.0));
    out.q = static_cast<float>(clampFinite(b.get("q"), 0.05, 100.0, 1.0));
    const json::Value* w = b.get("width");
    out.width = (!w || w->type == json::Value::Type::Null) ? 4.0f
                                                           : static_cast<float>(clampFinite(w, 0.01, 12.0, 4.0));
    return true;
}

inline int normEqMode(const json::Value* m) {
    if (!m) return 0;
    if (m->type == json::Value::Type::Number && std::isfinite(m->num))
        return static_cast<int>(std::max(0.0, std::min(3.0, std::trunc(m->num))));
    if (m->type == json::Value::Type::String) {
        const std::string low = lowerAscii(m->str);
        if (low == "iir") return 0;
        if (low == "fir") return 1;
        if (low == "fft") return 2;
        if (low == "spm") return 3;
        return 1;
    }
    return 0;
}

inline bool truthy(const json::Value* v) {
    if (!v) return false;
    switch (v->type) {
    case json::Value::Type::Bool: return v->b;
    case json::Value::Type::Number: return v->num != 0.0 && !std::isnan(v->num);
    case json::Value::Type::String: return !v->str.empty();
    case json::Value::Type::Array:
    case json::Value::Type::Object: return true;
    default: return false;
    }
}

/**
 * S10-M2b: a profil közös fázissimítása ("phase_smooth": {"enabled": bool, "sections": [{"f0": Hz, "q": szám}, …]},
 * a set_phase_smooth alakjában). A tartományt a hívó sanitizeParams-a vágja (30–300 Hz, Q 0,3–3).
 *  - Ha a mező hiányzik (régi profil, fejhallgató-profil) vagy nem objektum, a fázissimítás KIKAPCSOL: a hangfal-szoba
 *    simítása így nem viszi át magát egy másik profilra.
 *  - "enabled": logikai (a profilmezők szokásos laza olvasásával, truthy); "sections": tömb, legfeljebb az első 4
 *    érvényes szakasz (objektum, véges f0 és q); a hibás szakasz kimarad. Nem tömb "sections": 0 szakasz (nem hat).
 */
inline void applyPhaseSmooth(const json::Value* ps, ParamData& p) {
    p.set(kFlagPhaseSmooth, false);
    p.psCount = 0;
    if (!ps || ps->type != json::Value::Type::Object) return;
    const json::Value* secs = ps->get("sections");
    int n = 0;
    if (secs && secs->type == json::Value::Type::Array) {
        for (const auto& s : secs->arr) {
            if (n >= kPhaseSmoothMaxSections) break;
            if (s.type != json::Value::Type::Object) continue;
            const double f0 = jsNumber(s.get("f0")), q = jsNumber(s.get("q"));
            if (!std::isfinite(f0) || !std::isfinite(q)) continue;
            p.psF0Hz[n] = static_cast<float>(f0);
            p.psQ[n] = static_cast<float>(q);
            ++n;
        }
    }
    p.psCount = n;
    p.set(kFlagPhaseSmooth, truthy(ps->get("enabled")));
}

/**
 * A profil alkalmazása a paraméterekre (a fő láncon), ugyanúgy, mint a gui5 selectPreset():
 *  - delayLMs / delayRMs (ha valamelyik szerepel): csatornánkénti késleltetés 0–50 ms, és ha bármelyik > 0, a kimeneti
 *    fokozat bekapcsol;
 *  - IR-profil (kind "ir", ir.id): irId-ba kerül az azonosító (a hívó tölti be), a Konvolver BE, az EQ KI;
 *  - különben: sávok (legfeljebb 32 csatornánként), eqSplit csak bandsR tömbbel, preamp, EQ-mód, a mély sávok kezelése
 *    ("eqLowBands": 1 = végig lineáris; hiányzó mezőnél pontos); az EQ BE, ha van sáv, különben KI; a Konvolver mindkét esetben KI;
 *  - mindig: a közös fázissimítás a "phase_smooth" mezőből, hiányzó mezőnél KI (applyPhaseSmooth).
 * false: a bejegyzés nem objektum (semmi nem változik).
 */
inline bool applyPreset(const json::Value& preset, ParamData& p, std::string& irId) {
    irId.clear();
    if (preset.type != json::Value::Type::Object) return false;

    // Minden profilnál (IR-profilnál is): a fázissimítás a profilé, hiányzó mezőnél kikapcsol (applyPhaseSmooth)
    applyPhaseSmooth(preset.get("phase_smooth"), p);

    const json::Value* dLv = preset.get("delayLMs");
    const json::Value* dRv = preset.get("delayRMs");
    if (dLv || dRv) {
        auto delay = [](const json::Value* v) {
            const double n = v ? jsNumber(v) : std::numeric_limits<double>::quiet_NaN();
            return std::isfinite(n) ? std::max(0.0, std::min(50.0, n)) : 0.0;
        };
        const double dL = delay(dLv), dR = delay(dRv);
        if (dL > 0.0 || dR > 0.0) p.set(kFlagOutStage, true);
        p.chDelayMs[0] = static_cast<float>(dL);
        p.chDelayMs[1] = static_cast<float>(dR);
    }

    const json::Value* kind = preset.get("kind");
    const json::Value* ir = preset.get("ir");
    if (kind && kind->stringOr("") == "ir" && ir && ir->type == json::Value::Type::Object) {
        const json::Value* id = ir->get("id");
        if (id && id->type == json::Value::Type::String && !id->str.empty()) {
            irId = id->str;
            p.set(kFlagConvolver, true);
            p.set(kFlagEq, false);
            return true;
        }
    }

    auto readBands = [](const json::Value* arr, EqBandPod* outArr, uint32_t& count) {
        count = 0;
        if (!arr || arr->type != json::Value::Type::Array) return;
        for (const auto& b : arr->arr) {
            if (count >= kMaxEqBands) break;
            if (normBand(b, outArr[count])) ++count;
        }
    };
    const json::Value* bandsR = preset.get("bandsR");
    const bool split = truthy(preset.get("eqSplit")) && bandsR && bandsR->type == json::Value::Type::Array;
    readBands(preset.get("bands"), p.bands, p.numBands);
    if (split) readBands(bandsR, p.bandsR, p.numBandsR);
    p.eqSplit = split ? 1 : 0;

    const json::Value* pre = preset.get("preamp");
    p.preampDb = (pre && pre->type == json::Value::Type::Number && std::isfinite(pre->num)) ? static_cast<float>(pre->num) : 0.0f;
    p.eqMode = normEqMode(preset.get("eqMode"));
    p.set(kFlagEqLinearBass, truthy(preset.get("eqLowBands")));

    const bool eqOn = p.numBands > 0 || (split && p.numBandsR > 0);
    p.set(kFlagEq, eqOn);
    // Sáv nélkül is KI: különben az előző (IR-)profil impulzusválasza szólna tovább az új profil neve alatt
    p.set(kFlagConvolver, false);
    p.convCompare = 0;
    if (!eqOn) p.eqCompare = 0;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Teljes hanglánc a profilban ("chain" mező, 1-es változat)
// ---------------------------------------------------------------------------------------------------------------

constexpr double kChainVersion = 1.0;   // a "chain.v" egyetlen ismert értéke

/**
 * Szól-e a lánc végi dither: ugyanaz a szabály, mint a liveq::endDitherOn (a kimeneti fokozattal, vagy a Legjobb fokozatnál,
 * qualityTier 3 és ditherMode 2, magában). Itt külön van, mert a live_quality.hpp a DSP-könyvtárakat is behúzná; az egyezést a
 * test_core a9 tesztje ellenőrzi.
 */
inline bool endDitherOn(const ParamData& d) {
    return d.ditherMode != 0 &&
           (d.has(kFlagOutStage) || (d.qualityTier == 3 && d.ditherMode == 2 && !outstage::OutStage::neutral(d)));
}

/**
 * A chain egy részobjektumának olvasója. Csak véges szám (kapcsolónál logikai érték is) számít; hiányzó vagy hibás típusú
 * mezőnél a mostani érték marad. A túl nagy szám itt egy int32-ben és floatban is ábrázolható határra áll, a tényleges
 * tartományt a hívó sanitizeParams-a vágja.
 */
struct ChainSection {
    const json::Value* sec = nullptr;

    ChainSection(const json::Value& chain, const char* key) : sec(chain.get(key)) {
        if (sec && sec->type != json::Value::Type::Object) sec = nullptr;
    }
    const json::Value* number(const char* key) const {
        const json::Value* v = sec ? sec->get(key) : nullptr;
        return v && v->type == json::Value::Type::Number && std::isfinite(v->num) ? v : nullptr;
    }
    void real(const char* key, float& out) const {
        if (const json::Value* v = number(key)) out = static_cast<float>(std::clamp(v->num, -1e6, 1e6));
    }
    void integer(const char* key, int32_t& out) const {
        if (const json::Value* v = number(key)) out = static_cast<int32_t>(std::clamp(v->num, -1e6, 1e6));
    }
    /** -1: hiányzik vagy hibás; 0 / 1: a kapcsoló állása. */
    int state(const char* key) const {
        const json::Value* v = sec ? sec->get(key) : nullptr;
        if (v && v->type == json::Value::Type::Bool) return v->b ? 1 : 0;
        v = number(key);
        return v ? (v->num != 0.0 ? 1 : 0) : -1;
    }
    void toggle(const char* key, int32_t& out) const {
        if (const int s = state(key); s >= 0) out = s;
    }
};

/**
 * A profil "chain" mezője: a modulok kapcsolói és hangzásbeállításai, a state üzenet mezőneveivel. A hívó utána
 * sanitizeParams-ot futtat. before: a profil betöltése ELŐTTI paraméterek (a dither miatt).
 *
 * Szándékosan nem olvassa (közös marad): az EQ és a Konvolver kapcsolója (a profil fajtája dönti el), a hangminőségi fokozat
 * mezői (decramp, limiter "oversampling", loudness "mode", monoBass "mode" / "subMode"), a dither (limiter és outstage), az A/B
 * állása és a bass "listen".
 * false: nincs chain, nem objektum, vagy ismeretlen a változata (semmi nem változik).
 */
inline bool applyChain(const json::Value& preset, const ParamData& before, ParamData& p) {
    const json::Value* chain = preset.get("chain");
    if (!chain || chain->type != json::Value::Type::Object) return false;
    const json::Value* ver = chain->get("v");
    if (!ver || ver->type != json::Value::Type::Number || ver->num != kChainVersion) return false;

    const ChainSection autogain(*chain, "autogain");
    autogain.real("target", p.agcTargetLufs);
    autogain.real("maxGain", p.agcMaxGainDb);

    const ChainSection lim(*chain, "limiter");
    lim.integer("mode", p.limMode);
    lim.real("threshold", p.limThresholdDb);
    lim.real("lookahead", p.limLookaheadMs);
    lim.real("attack", p.limAttackMs);
    lim.real("release", p.limReleaseMs);
    lim.toggle("boost", p.limGainBoost);
    lim.real("stereoLink", p.limStereoLink);
    lim.toggle("alr", p.limAlr);
    lim.real("alrAttack", p.limAlrAttackMs);
    lim.real("alrRelease", p.limAlrReleaseMs);
    lim.real("alrKnee", p.limAlrKneeDb);
    lim.real("alrKneeSmooth", p.limAlrKneeSmoothDb);
    lim.real("inputGain", p.limInputGainDb);
    lim.real("outputGain", p.limOutputGainDb);

    const ChainSection loud(*chain, "loudness");
    loud.real("volume", p.loudVolumeDb);
    loud.real("inputGain", p.loudInputDb);
    loud.real("outputGain", p.loudOutputDb);
    loud.integer("std", p.loudStd);
    loud.toggle("hclip", p.loudHclip);
    loud.real("hclipRange", p.loudHclipRangeDb);
    loud.integer("approx", p.loudApprox);

    const ChainSection cross(*chain, "crossfeed");
    cross.real("fcut", p.crossfeedFcut);
    cross.real("feed", p.crossfeedFeedDb);
    cross.integer("preset", p.crossfeedPreset);

    const ChainSection bass(*chain, "bass");
    bass.real("amount", p.bassAmountDb);
    bass.real("harmonics", p.bassHarmonics);
    bass.real("scope", p.bassScopeHz);
    bass.real("floor", p.bassFloorHz);
    bass.real("blend", p.bassBlend);
    bass.toggle("floorActive", p.bassFloorActive);
    bass.real("inputGain", p.bassInputGainDb);
    bass.real("outputGain", p.bassOutputGainDb);

    const ChainSection st(*chain, "stereo");
    st.real("inputGain", p.stInputGainDb);
    st.real("outputGain", p.stOutputGainDb);
    st.real("balanceIn", p.stBalanceIn);
    st.real("balanceOut", p.stBalanceOut);
    st.toggle("softclip", p.stSoftclip);
    st.toggle("mutel", p.stMutel);
    st.toggle("muter", p.stMuter);
    st.toggle("phasel", p.stPhasel);
    st.toggle("phaser", p.stPhaser);
    st.integer("mode", p.stMode);
    st.real("slev", p.stSlevDb);
    st.real("sbal", p.stSbal);
    st.real("mlev", p.stMlevDb);
    st.real("mpan", p.stMpan);
    st.real("stereoBase", p.stStereoBase);
    st.real("delay", p.stDelayMs);
    st.real("scLevel", p.stScLevel);
    st.real("stereoPhase", p.stStereoPhase);
    st.real("dry", p.stDryDb);
    st.real("wet", p.stWetDb);

    const ChainSection mono(*chain, "monoBass");
    if (const json::Value* hz = mono.number("subsonicHz"))   // mint a set_mono: csak a 0 és a negatív érték kapcsol ki
        p.subsonicHz = hz->num > 0.0 ? static_cast<int32_t>(std::clamp(std::round(hz->num), static_cast<double>(kSubsonicMinHz),
                                                                       static_cast<double>(kSubsonicMaxHz)))
                                     : 0;
    mono.real("amount", p.monoAmount);
    mono.real("freqHz", p.monoFreqHz);

    const ChainSection magic(*chain, "magic");
    magic.real("amount", p.magicAmount);
    magic.integer("character", p.magicCharacter);
    magic.integer("content", p.magicContent);

    const ChainSection conv(*chain, "convolver");
    conv.integer("irWidth", p.convIrWidth);
    conv.toggle("autogain", p.convAutogain);
    conv.real("dry", p.convDryDb);
    conv.real("wet", p.convWetDb);
    conv.real("inputGain", p.convInputGainDb);
    conv.real("outputGain", p.convOutputGainDb);

    const ChainSection os(*chain, "outstage");
    os.real("delayL", p.chDelayMs[0]);
    os.real("delayR", p.chDelayMs[1]);
    os.real("gainL", p.chGainDb[0]);
    os.real("gainR", p.chGainDb[1]);
    os.toggle("invertL", p.chInvert[0]);
    os.toggle("invertR", p.chInvert[1]);

    // A kikapcsolt modul A/B-je is kikapcsol (mint a set_module_* üzenetnél; a Magic Touché ott a felület dolga)
    const ChainSection mods(*chain, "modules");
    const auto module = [&](const char* key, uint32_t flag, int32_t* compare) {
        const int on = mods.state(key);
        if (on < 0) return;
        p.set(flag, on == 1);
        if (on == 0 && compare) *compare = 0;
    };
    module("autogain", kFlagAutogain, nullptr);
    module("limiter", kFlagLimiter, nullptr);
    module("loudness", kFlagLoudness, &p.loudCompare);
    module("crossfeed", kFlagCrossfeed, nullptr);
    module("bass", kFlagBass, &p.bassCompare);
    if (!p.has(kFlagBass)) p.bassListen = 0;
    module("stereo", kFlagStereoTools, &p.stCompare);
    module("mono", kFlagMono, &p.monoCompare);
    module("magic", kFlagMagic, &p.magicCompare);
    module("outstage", kFlagOutStage, nullptr);
    // A Felharmonikusok és a Kompresszor újabb a láncos profilnál: ha a profil nem ismeri, a modul kikapcsol, így úgy szól,
    // ahogy mentették
    p.set(kFlagHarmonics, mods.state("harmonics") == 1);
    harm::applyChainSection(*chain, p);
    p.set(kFlagCompressor, mods.state("compressor") == 1);
    comp::applyChainSection(*chain, p);

    // A dither közös beállítás, de a kimeneti fokozat kapcsolóján fut. Ha eddig szólt, a profil nem kapcsolhatja ki: a fokozat
    // bekapcsolva marad, semleges csatornákkal. Ha eddig nem szólt (kikapcsolt fokozat mellett eltett dither-mód), a profil nem
    // kapcsolhatja be: a mód ilyenkor 0 lesz, mert a fokozat a késleltetés, a szint vagy a polaritás miatt kell.
    const bool dithered = endDitherOn(before);
    if (dithered && !endDitherOn(p)) {
        p.set(kFlagOutStage, true);
        for (int c = 0; c < 2; ++c) {
            p.chDelayMs[c] = 0.0f;
            p.chGainDb[c] = 0.0f;
            p.chInvert[c] = 0;
        }
    } else if (!dithered && endDitherOn(p)) {
        p.ditherMode = 0;
    }
    return true;
}

/** A teljes profil: a hangszín (applyPreset), és ha van érvényes "chain", a lánc is. chainApplied: az utóbbi megtörtént-e. */
inline bool applyProfile(const json::Value& preset, ParamData& p, std::string& irId, bool& chainApplied) {
    chainApplied = false;
    const ParamData before = p;
    if (!applyPreset(preset, p, irId)) return false;
    chainApplied = applyChain(preset, before, p);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// A profillal jött csatornakésleltetés visszavétele
// ---------------------------------------------------------------------------------------------------------------

/**
 * Mi volt a kimeneti fokozatban, mielőtt egy profil csatornakésleltetést hozott. Ugyanez a szabály a felületen:
 * gui5/src/dsp/profileDelay.ts. Csak addig érvényes, amíg a profil értéke szól: a kézzel állított késleltetés marad.
 */
struct ProfileDelay {
    bool valid = false;
    bool on = false;                       // be volt-e kapcsolva a kimeneti fokozat
    float before[2] = { 0.0f, 0.0f };
    float applied[2] = { 0.0f, 0.0f };     // amit a profil hozott
    float gain[2] = { 0.0f, 0.0f };
    int32_t invert[2] = { 0, 0 };
    int32_t dither = 0;
};

/** A profil (lánc nélküli) késleltetése; false: nincs, vagy 0. */
inline bool presetDelay(const json::Value& e, float (&d)[2]) {
    if (e.type != json::Value::Type::Object || e.get("chain")) return false;
    const char* const key[2] = { "delayLMs", "delayRMs" };
    for (int c = 0; c < 2; ++c) {
        const json::Value* v = e.get(key[c]);
        const double n = v ? jsNumber(v) : 0.0;
        d[c] = std::isfinite(n) ? static_cast<float>(std::clamp(n, 0.0, 50.0)) : 0.0f;
    }
    return d[0] > 0.0f || d[1] > 0.0f;
}

/** A profil értéke szól-e még (a felület kerekítésén belül). */
inline bool delayFromProfile(const ProfileDelay& m, const ParamData& p) {
    return m.valid && std::fabs(p.chDelayMs[0] - m.applied[0]) <= 0.011f && std::fabs(p.chDelayMs[1] - m.applied[1]) <= 0.011f;
}

/**
 * Profilváltás után (applyProfile): késleltetést hozó profilnál megjegyzi az előtte szólót; késleltetés nélkülinél visszaadja,
 * ha a mostani még a profilé. A kimeneti fokozat akkor kapcsol ki, ha a profil kapcsolta be, és más nem változott benne.
 * Láncos profilnál a kimeneti fokozat a láncé, ott nincs mit visszaadni. before: a váltás előtti paraméterek.
 */
inline void settleProfileDelay(const json::Value& entry, bool chain, const ParamData& before, ParamData& p, ProfileDelay& m) {
    const bool ours = delayFromProfile(m, before);
    float d[2];
    if (!chain && presetDelay(entry, d)) {
        if (!ours) {
            m.on = before.has(kFlagOutStage);
            m.dither = before.ditherMode;
            for (int c = 0; c < 2; ++c) {
                m.before[c] = before.chDelayMs[c];
                m.gain[c] = before.chGainDb[c];
                m.invert[c] = before.chInvert[c];
            }
        }
        m.applied[0] = d[0];
        m.applied[1] = d[1];
        m.valid = true;
        return;
    }
    if (!chain && ours) {
        bool same = p.ditherMode == m.dither;
        for (int c = 0; c < 2; ++c) {
            p.chDelayMs[c] = m.before[c];
            same = same && p.chGainDb[c] == m.gain[c] && p.chInvert[c] == m.invert[c];
        }
        if (!m.on && same) p.set(kFlagOutStage, false);
    }
    m = ProfileDelay{};
}

/** A felület új aktív profilt mentett (a paramétereket maga küldi utána): csak a megjegyzés frissül. */
inline void noteActiveChange(const std::string& oldDoc, const json::Value& next, const ParamData& now, ProfileDelay& m) {
    const auto active = [](const json::Value& root) {
        const json::Value* a = root.get("active");
        return a && a->type == json::Value::Type::String ? a->str : std::string();
    };
    json::Value old;
    if (!oldDoc.empty() && !json::parse(oldDoc, old)) return;
    const std::string name = active(next);
    if (old.type == json::Value::Type::Object && active(old) == name) return;
    const json::Value* presets = next.get("presets");
    const json::Value* entry = presets && !name.empty() ? presets->get(name) : nullptr;
    ParamData scratch = now;
    settleProfileDelay(entry ? *entry : json::Value{}, entry && entry->get("chain"), now, scratch, m);
}

// ---------------------------------------------------------------------------------------------------------------
// A nem mentett hangzás megőrzése automatikus váltáskor
// ---------------------------------------------------------------------------------------------------------------

/** A Convolverbe töltött szűrő adatai (id: tárbeli azonosító, üres: nincs a tárban). */
struct LiveIr {
    std::string id, name;
    uint32_t sr = 0, ch = 0;
    uint64_t frames = 0;
    bool empty() const { return frames == 0; }
};

enum class Unsaved { None, Ir, Eq };

/** Az EQ-sávok egyeznek-e, a profilba mentés kerekítésével (a felület bandsSignature-jének megfelelője). */
inline bool sameBands(const EqBandPod* a, uint32_t na, const EqBandPod* b, uint32_t nb) {
    if (na != nb) return false;
    const auto close = [](float x, float y, double unit) { return std::fabs(static_cast<double>(x) - y) <= 0.6 * unit; };
    for (uint32_t i = 0; i < na; ++i)
        if (a[i].type != b[i].type || a[i].mode != b[i].mode || a[i].slope != b[i].slope || !close(a[i].freq, b[i].freq, 0.01) ||
            !close(a[i].gainDb, b[i].gainDb, 0.01) || !close(a[i].q, b[i].q, 0.001) || !close(a[i].width, b[i].width, 0.001))
            return false;
    return true;
}

/**
 * Elveszne-e profilváltáskor, ami most szól: egyik profilban sincs meg. Ugyanaz a szabály, mint a felületen
 * (profileMatch.ts), azzal a szigorítással, hogy aktív profil nélkül is véd. A bekapcsolt EQ sávjai EQ-profilnál abba a
 * profilba mentődnek, így ott nincs mit félteni.
 */
inline Unsaved unsavedSound(const json::Value& root, const ParamData& p, const LiveIr& ir) {
    const json::Value* presets = root.get("presets");
    const json::Value* act = root.get("active");
    const json::Value* cur = presets && act && act->type == json::Value::Type::String ? presets->get(act->str) : nullptr;
    const auto isIr = [](const json::Value& e) { const json::Value* k = e.get("kind"); return k && k->stringOr("") == "ir"; };
    const bool eqOn = p.has(kFlagEq);
    if (cur && cur->type == json::Value::Type::Object && !isIr(*cur) && eqOn) return Unsaved::None;
    const auto any = [&](auto&& match) {
        if (!presets || presets->type != json::Value::Type::Object) return false;
        for (const auto& kv : presets->obj)
            if (kv.second.type == json::Value::Type::Object && match(kv.second)) return true;
        return false;
    };
    if (p.has(kFlagConvolver) && !ir.empty()) {
        const bool owned = any([&](const json::Value& e) {
            const json::Value* r = isIr(e) ? e.get("ir") : nullptr;
            if (!r || r->type != json::Value::Type::Object) return false;
            const auto text = [&](const char* k) { const json::Value* v = r->get(k); return v ? v->stringOr("") : std::string(); };
            const auto number = [&](const char* k, double def) { const json::Value* v = r->get(k); return v ? v->numberOr(def) : def; };
            if (!ir.id.empty()) return text("id") == ir.id;
            return text("name") == ir.name && number("sr", 0) == ir.sr && number("frames", 0) == static_cast<double>(ir.frames) &&
                   number("ch", ir.ch) == ir.ch;
        });
        return owned ? Unsaved::None : Unsaved::Ir;
    }
    if (!eqOn || (p.numBands == 0 && (!p.eqSplit || p.numBandsR == 0))) return Unsaved::None;
    const bool owned = any([&](const json::Value& e) {
        if (isIr(e)) return false;
        ParamData q = p;
        std::string id;
        if (!applyPreset(e, q, id)) return false;
        const EqBandPod *pr = p.eqSplit ? p.bandsR : p.bands, *qr = q.eqSplit ? q.bandsR : q.bands;
        return sameBands(p.bands, p.numBands, q.bands, q.numBands) &&
               sameBands(pr, p.eqSplit ? p.numBandsR : p.numBands, qr, q.eqSplit ? q.numBandsR : q.numBands);
    });
    return owned ? Unsaved::None : Unsaved::Eq;
}

/** Profilbejegyzés abból, ami szól (a felület savePresetNow / saveIrProfileAs alakjában); a hangláncot nem tartalmazza. */
inline json::Value entryFromLive(const ParamData& p, Unsaved what, const LiveIr& ir, const std::string& isoTime) {
    using T = json::Value::Type;
    const auto num = [](double v, int digits) {
        json::Value j; j.type = T::Number;
        const double u = std::pow(10.0, digits);
        j.num = std::round(v * u) / u;
        return j;
    };
    const auto str = [](std::string s) { json::Value j; j.type = T::String; j.str = std::move(s); return j; };
    const auto boolean = [](bool b) { json::Value j; j.type = T::Bool; j.b = b; return j; };
    const auto bands = [&](const EqBandPod* b, uint32_t n) {
        json::Value a; a.type = T::Array;
        for (uint32_t i = 0; i < n; ++i) {
            json::Value o; o.type = T::Object;
            o.obj["type"] = num(b[i].type, 0);
            o.obj["mode"] = num(b[i].mode, 0);
            o.obj["slope"] = num(b[i].slope, 0);
            o.obj["freq"] = num(b[i].freq, 2);
            o.obj["gain"] = num(b[i].gainDb, 2);
            o.obj["q"] = num(b[i].q, 3);
            o.obj["width"] = num(b[i].width, 3);
            a.arr.push_back(std::move(o));
        }
        return a;
    };
    const bool isIr = what == Unsaved::Ir;
    json::Value e; e.type = T::Object;
    e.obj["kind"] = str(isIr ? "ir" : "manual");
    e.obj["bands"] = bands(p.bands, isIr ? 0 : p.numBands);
    e.obj["preamp"] = num(isIr ? 0.0 : p.preampDb, 2);
    e.obj["eqMode"] = num(p.eqMode, 0);
    e.obj["eqLowBands"] = num(p.has(kFlagEqLinearBass) ? 1 : 0, 0);
    if (!isIr && p.eqSplit) {
        e.obj["eqSplit"] = boolean(true);
        e.obj["bandsR"] = bands(p.bandsR, p.numBandsR);
    }
    if (p.has(kFlagOutStage) && (p.chDelayMs[0] > 0.0f || p.chDelayMs[1] > 0.0f)) {
        e.obj["delayLMs"] = num(p.chDelayMs[0], 3);
        e.obj["delayRMs"] = num(p.chDelayMs[1], 3);
    }
    if (p.psCount > 0) {
        json::Value ps; ps.type = T::Object;
        json::Value secs; secs.type = T::Array;
        for (int i = 0; i < p.psCount && i < kPhaseSmoothMaxSections; ++i) {
            json::Value s; s.type = T::Object;
            s.obj["f0"] = num(p.psF0Hz[i], 3);
            s.obj["q"] = num(p.psQ[i], 4);
            secs.arr.push_back(std::move(s));
        }
        ps.obj["enabled"] = boolean(p.has(kFlagPhaseSmooth));
        ps.obj["sections"] = std::move(secs);
        e.obj["phase_smooth"] = std::move(ps);
    }
    if (isIr) {
        json::Value r; r.type = T::Object;
        r.obj["id"] = str(ir.id);
        r.obj["name"] = str(ir.name);
        r.obj["sr"] = num(ir.sr, 0);
        r.obj["ch"] = num(ir.ch, 0);
        r.obj["frames"] = num(static_cast<double>(ir.frames), 0);
        e.obj["ir"] = std::move(r);
    }
    e.obj["created"] = e.obj["updated"] = str(isoTime);
    return e;
}

/** A bejegyzés felvétele a profilok közé szabad néven („név”, „név (2)” …); az aktív profil nem változik. @return a név. */
inline std::string addEntry(json::Value& root, const std::string& wanted, json::Value entry) {
    json::Value& presets = root.obj["presets"];
    presets.type = json::Value::Type::Object;
    std::string base = wanted.substr(0, 100);
    while (!base.empty() && (static_cast<unsigned char>(base.back()) & 0xC0) == 0x80 && wanted.size() > 100) base.pop_back();   // ne maradjon fél UTF-8 betű
    if (wanted.size() > 100 && !base.empty() && static_cast<unsigned char>(base.back()) >= 0xC0) base.pop_back();
    if (base.empty()) base = "EQ";
    std::string name = base;
    for (int i = 2; presets.obj.count(name); ++i) name = base + " (" + std::to_string(i) + ")";
    presets.obj[name] = std::move(entry);
    return name;
}

/** A profil-dokumentum "active" mezője a megadott névre; üres: a dokumentum nem értelmezhető. */
inline std::string withActive(const std::string& doc, const std::string& name) {
    json::Value v;
    if (doc.empty() || !json::parse(doc, v) || v.type != json::Value::Type::Object) return {};
    json::Value a;
    a.type = json::Value::Type::String;
    a.str = name;
    v.obj["active"] = a;
    return toJsonText(v);
}

}  // namespace ee_analyzer::autoprofile
