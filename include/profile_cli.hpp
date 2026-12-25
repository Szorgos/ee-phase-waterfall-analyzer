#pragma once
/**
 * @file profile_cli.hpp
 * @brief Profilváltás parancsból (A9 / L5): `Aqulify.exe --profile "Film"` (Windows), `aqulify-engine --profile "Film"` (Linux).
 *
 * A parancs a gépen már futó motorhoz kapcsolódik, ugyanúgy, mint a `--pair` (paircli::LocalClient: csak 127.0.0.1), és egyetlen
 * `load_profile` kérést küld. Motort és felületet nem indít. A profil neve: előbb pontos egyezés, utána a kis- és nagybetűtől
 * független, ha az egyértelmű. A kilépési kódot a hívó (.bat, parancssor) olvashatja.
 */
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "aq_i18n.hpp"
#include "mini_json.hpp"
#include "pair_cli.hpp"

namespace ee_analyzer::profilecli {

/** A parancs kilépési kódjai (a súgó „profil-mentese” cikke is ezeket írja: változtatni nem szabad). */
enum Code : int {
    kOk = 0,
    kNotRunning = 1,    // nem fut a motor ezen a gépen
    kMissing = 2,       // nincs ilyen nevű profil
    kMeasuring = 3,     // szobamérés fut
    kIrMissing = 4,     // nincs meg a profil szűrőfájlja
    kOldEngine = 5,     // a futó motor nem ismeri a parancsot
    kNoReply = 6,       // a motor nem igazolta vissza
    kAmbiguous = 7,     // több profil neve csak a kis- és nagybetűkben tér el
    kUsage = 64         // hiányzó név
};

struct Result {
    int code = kNoReply;
    std::string name;                 // a betöltött (vagy keresett) profil
    bool chain = false;               // a teljes hanglánc is betöltődött
    std::vector<std::string> names;   // kAmbiguous: a szóba jövő profilok
};

/** A `--profile <név>` vagy `--profile=<név>` kapcsoló. asked: szerepel; a name üres, ha a név hiányzik. */
struct Request {
    bool asked = false;
    std::string name;
};

inline Request parseArgs(const std::vector<std::string>& args) {
    Request r;
    const std::string opt = "--profile";
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == opt) {
            r.asked = true;
            if (i + 1 < args.size()) r.name = args[i + 1];
            return r;
        }
        if (args[i].rfind(opt + "=", 0) == 0) {
            r.asked = true;
            r.name = args[i].substr(opt.size() + 1);
            return r;
        }
    }
    return r;
}

/** Egy kódpont kisbetűs alakja: latin (ékezetes is), görög és cirill betűk. Más írásnál nincs mit tenni. */
inline uint32_t lowerCodepoint(uint32_t c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    if (c == 0x130) return 'i';
    if (c == 0x178) return 0xFF;
    // Latin Extended-A: páros-páratlan párok, két szakaszban eltolva (ő: 0x150/0x151, ű: 0x170/0x171)
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c | 1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1u) ? c + 1 : c;
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) return c + 32;
    if (c == 0x3C2) return 0x3C3;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x490 && c <= 0x4BF) return c | 1u;
    return c;
}

/** Összehasonlításhoz: kisbetűs szöveg. A hibás UTF-8 bájt változatlan marad. */
inline std::string foldCase(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        const size_t n = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : 1;
        uint32_t c = n == 1 ? b : n == 2 ? (b & 0x1Fu) : (b & 0x0Fu);
        bool ok = i + n <= s.size() && (b < 0x80 || n > 1);
        for (size_t k = 1; ok && k < n; ++k) {
            const unsigned char x = static_cast<unsigned char>(s[i + k]);
            ok = (x & 0xC0) == 0x80;
            c = (c << 6) | (x & 0x3Fu);
        }
        const uint32_t l = ok ? lowerCodepoint(c) : 0;
        if (!ok || n == 3 || l == c) {
            const size_t m = ok ? n : 1;
            out.append(s, i, m);
            i += m;
            continue;
        }
        if (l < 0x80) out += static_cast<char>(l);
        else { out += static_cast<char>(0xC0 | (l >> 6)); out += static_cast<char>(0x80 | (l & 0x3F)); }
        i += n;
    }
    return out;
}

/** A keresett profil: kOk (name: a tárolt név), kMissing vagy kAmbiguous (names). */
inline Result findProfile(const std::vector<std::string>& profiles, const std::string& wanted) {
    Result r;
    r.name = wanted;
    for (const auto& p : profiles)
        if (p == wanted) { r.code = kOk; return r; }
    const std::string key = foldCase(wanted);
    for (const auto& p : profiles)
        if (foldCase(p) == key) r.names.push_back(p);
    r.code = r.names.empty() ? kMissing : r.names.size() == 1 ? kOk : kAmbiguous;
    if (r.code == kOk) r.name = r.names[0];
    return r;
}

/** A motor teljes állapotából: ismeri-e a parancsot, és milyen profilok vannak. false: más üzenet. */
inline bool parseState(const std::string& text, bool& known, std::vector<std::string>& profiles) {
    json::Value v;
    if (text.find("\"state\"") == std::string::npos || !json::parse(text, v)) return false;
    const json::Value* t = v.get("type");
    const json::Value* reason = v.get("reason");
    if (!t || t->stringOr("") != "state" || !reason || reason->stringOr("") != "full") return false;
    known = false;
    profiles.clear();
    if (const json::Value* caps = v.get("caps"); caps && caps->type == json::Value::Type::Array)
        for (const auto& c : caps->arr) known = known || c.stringOr("") == "profile_chain";
    const json::Value* doc = v.get("presets");
    const json::Value* list = doc ? doc->get("presets") : nullptr;
    if (list && list->type == json::Value::Type::Object)
        for (const auto& kv : list->obj) profiles.push_back(kv.first);
    return true;
}

/** A `profile_loaded` válasz; false: más üzenet. */
inline bool parseReply(const std::string& text, Result& r) {
    json::Value v;
    if (text.find("\"profile_loaded\"") == std::string::npos || !json::parse(text, v)) return false;
    const json::Value* t = v.get("type");
    const json::Value* name = v.get("name");
    if (!t || t->stringOr("") != "profile_loaded" || !name || name->stringOr("") != r.name) return false;
    const json::Value* ok = v.get("ok");
    const json::Value* chain = v.get("chain");
    const json::Value* err = v.get("error");
    if (ok && ok->numberOr(0.0) != 0.0) {
        r.code = kOk;
        r.chain = chain && chain->numberOr(0.0) != 0.0;
        return true;
    }
    const std::string e = err ? err->stringOr("") : "";
    r.code = e == "missing" ? kMissing : e == "measuring" ? kMeasuring : e == "ir_missing" ? kIrMissing : kNoReply;
    return true;
}

inline std::string loadMessage(const std::string& name) {
    std::string s = "{\"type\":\"load_profile\",\"name\":\"";
    for (const char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') { s += '\\'; s += ch; }
        else if (c < 0x20) { static const char* hex = "0123456789abcdef"; s += "\\u00"; s += hex[c >> 4]; s += hex[c & 15]; }
        else s += ch;
    }
    return s + "\"}";
}

/** A parancs: a futó motor megkeresése, a név feloldása, egyetlen load_profile, és a válasz. */
inline Result run(const std::vector<int>& ports, const std::string& wanted) {
    Result r;
    r.name = wanted;
    if (wanted.empty()) { r.code = kUsage; return r; }
    r.code = kNotRunning;
    if (!net::startup()) return r;
    struct Cleanup { ~Cleanup() { net::cleanup(); } } cleanup;
    paircli::LocalClient c;   // a cleanup előtt szűnik meg
    bool connected = false;
    for (const int p : ports) if ((connected = c.connect(p))) break;
    if (!connected) return r;
    const auto in = [](int sec) { return std::chrono::steady_clock::now() + std::chrono::seconds(sec); };

    c.sendText("{\"type\":\"subscribe\",\"spectrum\":0}");
    c.sendText("{\"type\":\"get_state\"}");
    std::string msg;
    std::vector<std::string> profiles;
    bool known = false, got = false;
    for (const auto until = in(5); !got && c.readText(msg, until);) got = parseState(msg, known, profiles);
    if (!got) { r.code = kNoReply; return r; }
    if (!known) { r.code = kOldEngine; return r; }
    r = findProfile(profiles, wanted);
    if (r.code != kOk) return r;

    r.code = kNoReply;
    if (!c.sendText(loadMessage(r.name))) return r;
    for (const auto until = in(15); c.readText(msg, until);)   // a hosszú szűrőfájl beolvasása is beleférjen
        if (parseReply(msg, r)) break;
    return r;
}

/** Az eredmény egy mondatban, a program nyelvén. */
inline std::string message(const Result& r) {
    using aq_i18n::Msg;
    std::string names;
    for (const auto& n : r.names) names += (names.empty() ? "" : ", ") + n;
    switch (r.code) {
        case kOk: return aq_i18n::fmt(r.chain ? Msg::cli_profileLoaded : Msg::cli_profileLoadedTone, { { "name", r.name } });
        case kNotRunning: return aq_i18n::tr(Msg::cli_notRunning);
        case kMissing: return aq_i18n::fmt(Msg::cli_profileMissing, { { "name", r.name } });
        case kMeasuring: return aq_i18n::fmt(Msg::cli_profileMeasuring, { { "name", r.name } });
        case kIrMissing: return aq_i18n::fmt(Msg::cli_profileIrMissing, { { "name", r.name } });
        case kOldEngine: return aq_i18n::tr(Msg::cli_oldEngine);
        case kAmbiguous: return aq_i18n::fmt(Msg::cli_profileAmbiguous, { { "names", names } });
        case kUsage: return aq_i18n::tr(Msg::cli_profileUsage);
        default: return aq_i18n::fmt(Msg::cli_noReply, { { "name", r.name } });
    }
}

} // namespace ee_analyzer::profilecli
