#pragma once
/**
 * @file mic_cal_store.hpp
 * @brief Mikrofon-kalibrációtár a motorban (K2, 1. lépés): az igazság forrása a motor, nem a böngésző.
 *
 * Tár: `<config>/aqulify/mic-cal/`
 *  - rekordonként `<id>.json` (a normalizált pontok, a fájlnév, a szög, az érzékenység, a SERNO, a dátum) és, ha
 *    szövegként érkezett, az eredeti szöveg `<id>.txt`; az `<id>` a normalizált pontok SHA-256-ja (64 hex jegy);
 *  - `index.json`: a rekordok metaadatai, a mikrofon → kalibráció kötések, a felhasználói nevek és a `rev` számláló.
 *  - Az írás atomi: ideiglenes fájl + átnevezés. Sorrend: előbb a rekordfájlok, utána az index (törlésnél fordítva),
 *    így egy megszakadt írás legfeljebb árva rekordfájlt hagy, hibás indexet nem. (Lemezre-szinkronizálás, fsync
 *    nincs: áramkimaradásnál az utolsó írás elveszhet, de a korábbi állapot épen marad.)
 *  - Korlátok: legfeljebb 64 rekord, rekordonként 256 KB szöveg és 4096 pont.
 *  - Hibás (nem olvasható) index.json esetén a fájl `index.json.bad` néven megmarad, a tár üresen indul; a
 *    rekordfájlok nem törlődnek.
 *
 * Üzenetek (a részletes leírás: _eszkozok/ui5/ws-protokoll.md, "mic_cal_*"): mic_cal_list, mic_cal_put,
 * mic_cal_saved, mic_cal_get / mic_cal, mic_cal_bind, mic_cal_rename, mic_cal_delete, mic_cal_error.
 * Olvasni bárki párosított kliens olvashat; írni (put, bind, rename, delete) csak helyi vagy admin kliens
 * (a hívó adja át `canWrite`-ként; a kliens önbevallásából semmi nem következik).
 *
 * Szálak: a híd szála hívja (és a mérés indításakor ugyanaz); az audio-callbackhez nem nyúl. A belső zár védi az
 * állapotot, a fájlműveletek a zár alatt futnak (rekordonként legfeljebb 256 KB).
 *
 * Soha nem írunk felül: azonos tartalom `dup`, azonos név más tartalommal " (2)", " (3)"… utótagot kap.
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "mini_json.hpp"
#include "sha256.hpp"
#include "room/measurement_manager.hpp"
#include "room/mic_cal_parse.hpp"

namespace aqulify::room {

namespace fs = std::filesystem;

constexpr size_t kMicCalMaxRecords = 64;
constexpr size_t kMicCalMaxTextBytes = 256 * 1024;
constexpr size_t kMicCalMaxPoints = 4096;
constexpr size_t kMicCalMaxBindings = 256;    // kötések és nevek darabszáma külön-külön
constexpr size_t kMicCalMaxFileName = 200;    // bájt
constexpr size_t kMicCalMaxMicKey = 200;      // bájt
constexpr size_t kMicCalMaxDisplayName = 60;  // karakter (Unicode kódpont)
constexpr size_t kMicCalMaxListKeys = 64;     // a mic_cal_list "mic_keys" mezőjének legfeljebb ennyi eleme

/** Egy üzenetre adott válaszok: a kérőnek, és mindenkinek (a kérőt is beleértve). */
struct MicCalReplies {
    std::vector<std::string> toRequester;
    std::vector<std::string> toAll;
};

/** Egy kalibráció a mérés indításához. */
struct MicCalResolved {
    std::string id, fileName;
    int angle = -1;
    bool inherited = false;   // terméknév-kulcson át, nem a mikrofon saját kötéséből
    std::vector<FreqPoint> points;
};

/**
 * Terméknév-kulcs a hordozható kötéshez (PC ↔ telefon): kisbetű, az ASCII-betűk és számok megmaradnak, minden más
 * (szóköz, jel, nem ASCII bájt) egyetlen '-' lesz, a szélek levágva. Pl. "miniDSP UMIK-1 (USB)" → "minidsp-umik-1-usb".
 * A telefon és a gui5 ugyanezt a szabályt követi (ws-protokoll.md).
 */
inline std::string normalizeProductName(const std::string& name) {
    std::string out;
    bool dash = false;
    for (unsigned char c : name) {
        char o = 0;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) o = static_cast<char>(c);
        else if (c >= 'A' && c <= 'Z') o = static_cast<char>(c - 'A' + 'a');
        if (o == 0) { dash = true; continue; }
        if (dash && !out.empty()) out.push_back('-');
        dash = false;
        out.push_back(o);
    }
    return out;
}

namespace miccal_store_detail {

namespace fs = std::filesystem;
namespace json = ee_analyzer::json;

inline fs::path pathFromUtf8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

inline bool validUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        size_t n;
        uint32_t cp;
        if (c >= 0xC2 && c <= 0xDF) { n = 1; cp = c & 0x1Fu; }
        else if (c >= 0xE0 && c <= 0xEF) { n = 2; cp = c & 0x0Fu; }
        else if (c >= 0xF0 && c <= 0xF4) { n = 3; cp = c & 0x07u; }
        else return false;
        if (i + n >= s.size()) return false;
        for (size_t k = 1; k <= n; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if ((n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += n + 1;
    }
    return true;
}

inline size_t codePoints(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}

inline bool hasControl(const std::string& s) {
    for (unsigned char c : s) if (c < 0x20 || c == 0x7f) return true;
    return false;
}

/** Fájlnév: nem üres, érvényes UTF-8, legfeljebb 200 bájt, nincs benne "..", elválasztó vagy vezérlőkarakter. */
inline bool validFileName(const std::string& s) {
    if (s.empty() || s.size() > kMicCalMaxFileName || !validUtf8(s) || hasControl(s)) return false;
    if (s.find("..") != std::string::npos || s.find('/') != std::string::npos || s.find('\\') != std::string::npos) return false;
    return true;
}

/** Mikrofonkulcs: pc:… | phone:… | product:… (ws-protokoll.md); érvényes UTF-8, vezérlőkarakter nélkül. */
inline bool validMicKey(const std::string& s) {
    if (s.size() > kMicCalMaxMicKey || !validUtf8(s) || hasControl(s)) return false;
    for (const char* prefix : { "pc:", "phone:", "product:" }) {
        const size_t n = std::char_traits<char>::length(prefix);
        if (s.size() > n && s.compare(0, n, prefix) == 0) return true;
    }
    return false;
}

inline bool validId(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

/** "phone:<deviceId>:usb:<név>" → "product:<név>"; "product:…" önmaga; más: üres. */
inline std::string productKeyOf(const std::string& micKey) {
    if (micKey.compare(0, 8, "product:") == 0) return micKey;
    if (micKey.compare(0, 6, "phone:") == 0) {
        const size_t p = micKey.find(":usb:");
        if (p != std::string::npos && p + 5 < micKey.size()) return "product:" + micKey.substr(p + 5);
    }
    return {};
}

inline std::string esc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 2);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20 || c == 0x7f) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o.push_back(static_cast<char>(c));
        }
    }
    return o;
}
inline std::string q(const std::string& s) { return "\"" + esc(s) + "\""; }

inline std::string num(double v, const char* fmt = "%.9g") {
    if (!std::isfinite(v)) return "0";
    char b[48];
    std::snprintf(b, sizeof(b), fmt, v + 0.0);   // a -0 is +0 lesz
    return b;
}

inline bool readFile(const fs::path& p, size_t maxBytes, std::string& out) {
    std::error_code ec;
    const auto sz = fs::file_size(p, ec);
    if (ec || sz > maxBytes) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

}  // namespace miccal_store_detail

class MicCalStore {
public:
    /** Teszt-illesztés: igaz visszatérésnél az átnevezés elmarad (az ideiglenes fájl törlődik), mintha megszakadt volna. */
    std::function<bool(const std::filesystem::path& target)> renameFault;

    explicit MicCalStore(std::string dirUtf8) : dir_(miccal_store_detail::pathFromUtf8(dirUtf8)) {
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
        loadIndex();
    }

    uint64_t rev() const {
        std::lock_guard<std::mutex> lk(mu_);
        return st_.rev;
    }
    size_t recordCount() const {
        std::lock_guard<std::mutex> lk(mu_);
        return st_.items.size();
    }

    /** A `mic_cal_*` üzenet feldolgozása. Ismeretlen típusra "invalid" hiba jön. */
    MicCalReplies handle(const std::string& type, const miccal_store_detail::json::Value& msg, bool canWrite) {
        std::lock_guard<std::mutex> lk(mu_);
        if (type == "mic_cal_list") return doList(msg);
        if (type == "mic_cal_get") return doGet(msg);
        if (type == "mic_cal_put") return doPut(msg, canWrite);
        if (type == "mic_cal_bind") return doBind(msg, canWrite);
        if (type == "mic_cal_rename") return doRename(msg, canWrite);
        if (type == "mic_cal_delete") return doDelete(msg, canWrite);
        MicCalReplies r;
        r.toRequester.push_back(errJson("", "invalid", "unknown_type"));
        return r;
    }

    enum class Lookup { None, Found, Error };

    /** A mikrofon kalibrációja: saját kötés, utána a terméknév-kulcs (productKey, vagy a micKey-ből származtatott). */
    Lookup resolve(const std::string& micKey, const std::string& productKey, MicCalResolved& out) {
        std::lock_guard<std::mutex> lk(mu_);
        return resolveLocked(micKey, productKey, out);
    }

    /** Egy rekord pontjai az azonosítója alapján (ismeretlen azonosító: Error). */
    Lookup load(const std::string& id, MicCalResolved& out) {
        std::lock_guard<std::mutex> lk(mu_);
        return loadLocked(id, out);
    }

    /**
     * A start_measurement kalibrációja (K2): a `cal_points` az elsőbb (régi kliens, a hívó már feldolgozta, itt nem
     * nyúlunk hozzá); egyébként a `cal_id` (null: kifejezetten nincs kalibráció); ha egyik sincs, a bemenet kötése
     * (`pc:<input_device>`). Visszatérés: hamis és `err` (kész mondat), ha a kért kalibráció nem tölthető be; mérni
     * ilyenkor nem szabad (nem mérünk csendben kalibráció nélkül).
     */
    bool applyToMeasureConfig(const miccal_store_detail::json::Value& msg, const std::string& inputDevice,
                              MeasureConfig& cfg, std::string& err) {
        using miccal_store_detail::json::Value;
        cfg.calId.clear();
        cfg.calFile.clear();
        cfg.calAngle = -1;
        if (msg.get("cal_points")) return true;
        MicCalResolved r;
        if (const Value* idV = msg.get("cal_id")) {
            if (idV->type == Value::Type::Null) { cfg.micCal.clear(); return true; }
            if (idV->type != Value::Type::String) { err = "Érvénytelen kalibrációs azonosító."; return false; }
            if (load(idV->str, r) != Lookup::Found) { err = "Ismeretlen kalibrációs azonosító."; return false; }
        } else {
            if (inputDevice.empty()) return true;
            const Lookup l = resolve("pc:" + inputDevice, "", r);
            if (l == Lookup::None) return true;
            if (l == Lookup::Error) { err = "A bemenethez kötött kalibráció nem olvasható."; return false; }
        }
        cfg.micCal = std::move(r.points);
        cfg.calId = r.id;
        cfg.calFile = r.fileName;
        cfg.calAngle = r.angle;
        return true;
    }

private:
    using Value = miccal_store_detail::json::Value;
    using Pairs = std::vector<std::pair<std::string, std::string>>;

    struct Item {
        std::string id, fileName, serial, source;
        int angle = -1;
        bool hasSens = false;
        double sens = 0.0;
        size_t pointsN = 0;
        double minHz = 0.0, maxHz = 0.0;
        long long added = 0;
    };
    struct State {
        std::vector<Item> items;
        Pairs bindings;   // mic_key -> cal_id
        Pairs names;      // mic_key -> felhasználói név
        uint64_t rev = 0;
    };

    mutable std::mutex mu_;
    fs::path dir_;
    State st_;

    // ---------------------------------------------------------------- JSON-felépítés

    static std::string errJson(const std::string& op, const char* code, const std::string& detail = std::string()) {
        using namespace miccal_store_detail;
        std::string s = "{\"type\":\"mic_cal_error\",\"error\":\"";
        s += code;
        s += "\"";
        if (!op.empty()) s += ",\"op\":" + q(op);
        if (!detail.empty()) s += ",\"detail\":" + q(detail);
        return s + "}";
    }

    static std::string itemJson(const Item& it, bool withSource) {
        using namespace miccal_store_detail;
        std::string s = "{\"id\":" + q(it.id) + ",\"file_name\":" + q(it.fileName);
        s += ",\"angle\":" + (it.angle < 0 ? std::string("null") : std::to_string(it.angle));
        s += ",\"sensitivity_db\":" + (it.hasSens ? num(it.sens) : std::string("null"));
        s += ",\"serial\":" + (it.serial.empty() ? std::string("null") : q(it.serial));
        s += ",\"points_n\":" + std::to_string(it.pointsN) + ",\"min_hz\":" + num(it.minHz) + ",\"max_hz\":" + num(it.maxHz);
        s += ",\"added\":" + std::to_string(it.added);
        if (withSource) s += ",\"source\":" + q(it.source);
        return s + "}";
    }

    static const std::string* findPair(const Pairs& v, const std::string& key) {
        for (const auto& p : v) if (p.first == key) return &p.second;
        return nullptr;
    }

    static std::string stateJson(const State& st, const char* type, bool full) {
        using namespace miccal_store_detail;
        std::string s = std::string("{\"type\":\"") + type + "\",\"rev\":" + std::to_string(st.rev);
        if (full) s += ",\"v\":1";
        s += ",\"items\":[";
        for (size_t i = 0; i < st.items.size(); ++i) s += (i ? "," : "") + itemJson(st.items[i], full);
        s += "],\"bindings\":[";
        for (size_t i = 0; i < st.bindings.size(); ++i)
            s += std::string(i ? "," : "") + "{\"mic_key\":" + q(st.bindings[i].first) + ",\"cal_id\":" + q(st.bindings[i].second) +
                 (full ? "}" : ",\"inherited\":false}");
        s += "],\"names\":[";
        for (size_t i = 0; i < st.names.size(); ++i)
            s += std::string(i ? "," : "") + "{\"mic_key\":" + q(st.names[i].first) + ",\"name\":" + q(st.names[i].second) + "}";
        return s + "]}";
    }

    /** A mic_cal_list válasza; a `micKeys` (opcionális kérésmező) kulcsaihoz a terméknéven át örökölt kötések is. */
    std::string listJson(const Value* micKeys) const {
        using namespace miccal_store_detail;
        const State& view = st_;
        std::vector<std::string> extras;
        if (micKeys && micKeys->type == Value::Type::Array) {
            size_t n = 0;
            for (const Value& e : micKeys->arr) {
                if (++n > kMicCalMaxListKeys) break;
                const Value* k = e.get("mic_key");
                if (!k || k->type != Value::Type::String || !validMicKey(k->str) || findPair(view.bindings, k->str)) continue;
                std::string pk = productKeyOf(k->str);
                if (const Value* p = e.get("product_key"); p && p->type == Value::Type::String && validMicKey(p->str)) pk = p->str;
                if (pk.empty() || pk == k->str) continue;
                if (const std::string* id = findPair(view.bindings, pk))
                    extras.push_back("{\"mic_key\":" + q(k->str) + ",\"cal_id\":" + q(*id) + ",\"inherited\":true}");
            }
        }
        std::string s = stateJson(view, "mic_cal_list", false);
        if (!extras.empty()) {
            std::string joined;
            for (size_t i = 0; i < extras.size(); ++i) joined += (i || !view.bindings.empty() ? "," : "") + extras[i];
            const size_t pos = s.find("],\"names\":[");   // a bindings tömb vége (a tartalmi idézőjelek escape-eltek)
            s.insert(pos, joined);
        }
        return s;
    }

    // ---------------------------------------------------------------- lemezkezelés

    bool writeAtomic(const fs::path& target, const std::string& data) {
        fs::path tmp = target;
        tmp += ".tmp";
        std::error_code ec;
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f.write(data.data(), static_cast<std::streamsize>(data.size()));
            f.flush();
            if (!f) { f.close(); fs::remove(tmp, ec); return false; }
        }
        if (renameFault && renameFault(target)) { fs::remove(tmp, ec); return false; }
        fs::rename(tmp, target, ec);
        if (ec) { std::error_code ec2; fs::remove(tmp, ec2); return false; }
        return true;
    }

    static std::string recordJson(const Item& it, const std::vector<MicCalPoint>& pts) {
        using namespace miccal_store_detail;
        std::string s = "{\"v\":1,\"id\":" + q(it.id) + ",\"file_name\":" + q(it.fileName);
        s += ",\"angle\":" + (it.angle < 0 ? std::string("null") : std::to_string(it.angle));
        s += ",\"sensitivity_db\":" + (it.hasSens ? num(it.sens, "%.17g") : std::string("null"));
        s += ",\"serial\":" + (it.serial.empty() ? std::string("null") : q(it.serial));
        s += ",\"added\":" + std::to_string(it.added) + ",\"source\":" + q(it.source) + ",\"points\":[";
        for (size_t i = 0; i < pts.size(); ++i)
            s += std::string(i ? "," : "") + "{\"freq\":" + num(pts[i].freq, "%.17g") + ",\"db\":" + num(pts[i].db, "%.17g") +
                 ",\"phase\":" + num(pts[i].phase, "%.17g") + "}";
        return s + "]}";
    }

    static bool itemFromJson(const Value& v, Item& it) {
        if (v.type != Value::Type::Object) return false;
        const Value* id = v.get("id");
        const Value* fn = v.get("file_name");
        if (!id || id->type != Value::Type::String || !miccal_store_detail::validId(id->str)) return false;
        if (!fn || fn->type != Value::Type::String || fn->str.empty()) return false;
        it.id = id->str;
        it.fileName = fn->str;
        if (const Value* a = v.get("angle"); a && a->type == Value::Type::Number) it.angle = (a->num == 90.0) ? 90 : (a->num == 0.0 ? 0 : -1);
        if (const Value* s = v.get("sensitivity_db"); s && s->type == Value::Type::Number) { it.hasSens = true; it.sens = s->num; }
        if (const Value* s = v.get("serial"); s && s->type == Value::Type::String) it.serial = s->str;
        if (const Value* s = v.get("source"); s && s->type == Value::Type::String) it.source = s->str;
        if (const Value* n = v.get("points_n")) it.pointsN = static_cast<size_t>(std::max(0.0, n->numberOr(0.0)));
        if (const Value* n = v.get("min_hz")) it.minHz = n->numberOr(0.0);
        if (const Value* n = v.get("max_hz")) it.maxHz = n->numberOr(0.0);
        if (const Value* n = v.get("added")) it.added = static_cast<long long>(n->numberOr(0.0));
        return true;
    }

    static bool pairsFromJson(const Value* arr, const char* k1, const char* k2, Pairs& out) {
        if (!arr) return true;
        if (arr->type != Value::Type::Array) return false;
        for (const Value& e : arr->arr) {
            const Value* a = e.get(k1);
            const Value* b = e.get(k2);
            if (!a || !b || a->type != Value::Type::String || b->type != Value::Type::String) continue;
            if (!miccal_store_detail::validMicKey(a->str) || out.size() >= kMicCalMaxBindings) continue;
            out.emplace_back(a->str, b->str);
        }
        return true;
    }

    void loadIndex() {
        using namespace miccal_store_detail;
        std::error_code ec;
        const fs::path ip = dir_ / "index.json";
        if (!fs::exists(ip, ec)) return;
        std::string txt;
        Value v;
        State s;
        bool ok = readFile(ip, 8u << 20, txt);
        if (ok) {
            json::Parser p(txt);
            ok = p.parse(v) && v.type == Value::Type::Object;
        }
        if (ok) {
            s.rev = static_cast<uint64_t>(std::max(0.0, v.get("rev") ? v.get("rev")->numberOr(0.0) : 0.0));
            if (const Value* items = v.get("items"); items && items->type == Value::Type::Array) {
                for (const Value& e : items->arr) {
                    Item it;
                    if (itemFromJson(e, it) && s.items.size() < kMicCalMaxRecords) s.items.push_back(std::move(it));
                }
            }
            ok = pairsFromJson(v.get("bindings"), "mic_key", "cal_id", s.bindings) &&
                 pairsFromJson(v.get("names"), "mic_key", "name", s.names);
            // kötés csak létező rekordra
            s.bindings.erase(std::remove_if(s.bindings.begin(), s.bindings.end(), [&](const auto& b) {
                                 return std::none_of(s.items.begin(), s.items.end(), [&](const Item& i) { return i.id == b.second; });
                             }), s.bindings.end());
        }
        if (!ok) {
            std::cerr << "[Kalibráció] Az index.json nem olvasható; index.json.bad néven megmarad, a tár üresen indul.\n";
            fs::rename(ip, dir_ / "index.json.bad", ec);
            return;
        }
        st_ = std::move(s);
    }

    bool persistIndex() { return writeAtomic(dir_ / "index.json", stateJson(st_, "index", true)); }

    struct Record {
        Item meta;
        std::vector<MicCalPoint> points;
    };

    bool readRecord(const std::string& id, Record& out) const {
        using namespace miccal_store_detail;
        std::string txt;
        if (!validId(id) || !readFile(dir_ / (id + ".json"), 4u << 20, txt)) return false;
        json::Parser p(txt);
        Value v;
        if (!p.parse(v) || !itemFromJson(v, out.meta)) return false;
        const Value* pts = v.get("points");
        if (!pts || pts->type != Value::Type::Array || pts->arr.size() > kMicCalMaxPoints) return false;
        for (const Value& e : pts->arr) {
            if (e.type != Value::Type::Object) return false;
            out.points.push_back({ e.get("freq") ? e.get("freq")->numberOr(0.0) : 0.0, e.get("db") ? e.get("db")->numberOr(0.0) : 0.0,
                                   e.get("phase") ? e.get("phase")->numberOr(0.0) : 0.0 });
        }
        return out.points.size() >= 3;
    }

    // ---------------------------------------------------------------- feloldás a mérésnek

    Lookup loadLocked(const std::string& id, MicCalResolved& out) const {
        const Item* item = findItem(id);
        if (!item) return Lookup::Error;
        Record rec;
        if (!readRecord(id, rec)) return Lookup::Error;
        out.id = id;
        out.fileName = item->fileName;
        out.angle = item->angle;
        out.points.clear();
        out.points.reserve(rec.points.size());
        for (const auto& p : rec.points)
            out.points.push_back({ static_cast<float>(p.freq), static_cast<float>(p.db), static_cast<float>(p.phase) });
        return Lookup::Found;
    }

    Lookup resolveLocked(const std::string& micKey, const std::string& productKey, MicCalResolved& out) const {
        using namespace miccal_store_detail;
        const std::string* id = findPair(st_.bindings, micKey);
        bool inherited = false;
        if (!id) {
            std::string pk = (!productKey.empty() && validMicKey(productKey)) ? productKey : productKeyOf(micKey);
            if (!pk.empty() && pk != micKey) id = findPair(st_.bindings, pk);
            inherited = id != nullptr;
        }
        if (!id) return Lookup::None;
        const Lookup l = loadLocked(*id, out);
        out.inherited = inherited;
        return l;
    }

    const Item* findItem(const std::string& id) const {
        for (const auto& it : st_.items) if (it.id == id) return &it;
        return nullptr;
    }

    // ---------------------------------------------------------------- üzenetek

    static bool readBaseRev(const Value& msg, uint64_t& out) {
        const Value* v = msg.get("base_rev");
        if (!v || v->type != Value::Type::Number || !(v->num >= 0.0) || v->num != std::floor(v->num) || v->num > 9e15) return false;
        out = static_cast<uint64_t>(v->num);
        return true;
    }

    MicCalReplies conflict(const std::string& op) const {
        MicCalReplies r;
        r.toRequester.push_back(errJson(op, "conflict"));
        r.toRequester.push_back(listJson(nullptr));
        return r;
    }
    static MicCalReplies fail(const std::string& op, const char* code, const std::string& detail = std::string()) {
        MicCalReplies r;
        r.toRequester.push_back(errJson(op, code, detail));
        return r;
    }

    /** Beállítja vagy törli (calId üres) a kötést. Igaz, ha változott. Hamis és `full`: betelt a kötéstábla. */
    bool setBinding(const std::string& micKey, const std::string& calId, bool& full) {
        full = false;
        for (size_t i = 0; i < st_.bindings.size(); ++i) {
            if (st_.bindings[i].first != micKey) continue;
            if (calId.empty()) { st_.bindings.erase(st_.bindings.begin() + static_cast<std::ptrdiff_t>(i)); return true; }
            if (st_.bindings[i].second == calId) return false;
            st_.bindings[i].second = calId;
            return true;
        }
        if (calId.empty()) return false;
        if (st_.bindings.size() >= kMicCalMaxBindings) { full = true; return false; }
        st_.bindings.emplace_back(micKey, calId);
        return true;
    }

    bool nameTaken(const std::string& n) const {
        return std::any_of(st_.items.begin(), st_.items.end(), [&](const Item& i) { return i.fileName == n; });
    }
    std::string uniqueName(const std::string& base) const {
        if (!nameTaken(base)) return base;
        for (int n = 2; n < 1000; ++n) {
            const std::string c = base + " (" + std::to_string(n) + ")";
            if (!nameTaken(c)) return c;
        }
        return base + " (" + std::to_string(st_.items.size() + 1) + ")";
    }

    MicCalReplies doList(const Value& msg) const {
        MicCalReplies r;
        r.toRequester.push_back(listJson(msg.get("mic_keys")));
        return r;
    }

    MicCalReplies doGet(const Value& msg) const {
        using namespace miccal_store_detail;
        const Value* idV = msg.get("id");
        if (!idV || idV->type != Value::Type::String || !validId(idV->str)) return fail("mic_cal_get", "invalid", "id");
        const Item* item = findItem(idV->str);
        if (!item) return fail("mic_cal_get", "unknown");
        Record rec;
        if (!readRecord(idV->str, rec)) return fail("mic_cal_get", "io");
        std::string s = "{\"type\":\"mic_cal\",\"id\":" + q(item->id) + ",\"file_name\":" + q(item->fileName);
        s += ",\"angle\":" + (item->angle < 0 ? std::string("null") : std::to_string(item->angle));
        s += ",\"sensitivity_db\":" + (item->hasSens ? num(item->sens) : std::string("null"));
        s += ",\"serial\":" + (item->serial.empty() ? std::string("null") : q(item->serial));
        s += ",\"added\":" + std::to_string(item->added) + ",\"points\":[";
        for (size_t i = 0; i < rec.points.size(); ++i)
            s += std::string(i ? "," : "") + "{\"freq\":" + num(rec.points[i].freq) + ",\"db\":" + num(rec.points[i].db) +
                 ",\"phase\":" + num(rec.points[i].phase) + "}";
        s += "]}";
        MicCalReplies r;
        r.toRequester.push_back(s);
        return r;
    }

    MicCalReplies doPut(const Value& msg, bool canWrite) {
        using namespace miccal_store_detail;
        const std::string op = "mic_cal_put";
        if (!canWrite) return fail(op, "unauthorized");

        const Value* fnV = msg.get("file_name");
        if (!fnV || fnV->type != Value::Type::String || !validFileName(fnV->str)) return fail(op, "invalid", "file_name");
        const std::string fileName = fnV->str;

        const Value* textV = msg.get("text");
        const Value* ptsV = msg.get("points");
        const bool hasText = textV && textV->type != Value::Type::Null;
        const bool hasPts = ptsV && ptsV->type != Value::Type::Null;
        if (hasText == hasPts) return fail(op, "invalid", "text_or_points");
        if (hasText && textV->type != Value::Type::String) return fail(op, "invalid", "text");
        if (hasPts && ptsV->type != Value::Type::Array) return fail(op, "invalid", "points");

        int explicitAngle = -1;
        if (const Value* a = msg.get("angle"); a && a->type != Value::Type::Null) {
            if (a->type != Value::Type::Number || (a->num != 0.0 && a->num != 90.0)) return fail(op, "invalid", "angle");
            explicitAngle = static_cast<int>(a->num);
        }
        std::string bindKey;
        uint64_t baseRev = 0;
        if (const Value* b = msg.get("bind_mic_key"); b && b->type != Value::Type::Null) {
            if (b->type != Value::Type::String || !validMicKey(b->str)) return fail(op, "invalid", "bind_mic_key");
            if (!readBaseRev(msg, baseRev)) return fail(op, "invalid", "base_rev");
            bindKey = b->str;
            if (baseRev != st_.rev) return conflict(op);   // semmi nem íródik
        }
        std::string micSerial;
        if (const Value* s = msg.get("mic_serial"); s && s->type == Value::Type::String) micSerial = s->str;
        if (micSerial.size() > 64 || !validUtf8(micSerial) || hasControl(micSerial)) return fail(op, "invalid", "mic_serial");
        const bool migrated = msg.get("source") && msg.get("source")->stringOr("") == "migrated";

        // Tartalom: korlátok a feldolgozás előtt, utána a JS-olvasó szabályai szerint
        MicCalParsed parsed;
        if (hasText) {
            if (textV->str.size() > kMicCalMaxTextBytes) return fail(op, "too_large");
            parsed = parseMicCalibration(textV->str, fileName);
        } else {
            if (ptsV->arr.size() > kMicCalMaxPoints) return fail(op, "too_large");
            std::vector<miccal_detail::RawPoint> raw;
            raw.reserve(ptsV->arr.size());
            size_t row = 0;
            for (const Value& e : ptsV->arr) {
                ++row;
                const Value* f = e.get("freq");
                const Value* d = e.get("db");
                if (e.type != Value::Type::Object || !f || !d || f->type != Value::Type::Number || d->type != Value::Type::Number)
                    return fail(op, "invalid", "point_" + std::to_string(row));
                const Value* ph = e.get("phase");
                const double phase = (ph && ph->type == Value::Type::Number && std::isfinite(ph->num)) ? ph->num : 0.0;
                if (!std::isfinite(f->num) || !std::isfinite(d->num)) return fail(op, "invalid", "point_" + std::to_string(row));
                raw.push_back({ f->num, d->num, phase, row });
            }
            MicCalParsed meta;
            if (const Value* s = msg.get("sensitivity_db"); s && s->type == Value::Type::Number && std::isfinite(s->num)) {
                meta.hasSensitivity = true;
                meta.sensitivity = s->num;
            }
            meta.calAngle = detectMicCalAngle(fileName);
            parsed = finishMicCalPoints(std::move(raw), std::move(meta));
        }
        if (!parsed.ok) return fail(op, "invalid", parsed.error + (parsed.errorDetail.empty() ? "" : ": " + parsed.errorDetail));
        if (parsed.points.size() > kMicCalMaxPoints) return fail(op, "too_large");
        if (explicitAngle >= 0) parsed.calAngle = explicitAngle;

        // Az azonosító a normalizált pontok SHA-256-ja
        std::string canon;
        for (const auto& p : parsed.points) canon += num(p.freq) + "," + num(p.db) + "," + num(p.phase) + "\n";
        const std::string id = ee_analyzer::Sha256::hex(canon.data(), canon.size());

        const State backup = st_;
        std::vector<fs::path> created;
        bool changed = false;
        bool dup = false;
        std::string savedName;
        std::string savedSerial;
        if (const Item* ex = findItem(id)) {
            dup = true;
            savedName = ex->fileName;
            savedSerial = ex->serial;
        } else {
            if (st_.items.size() >= kMicCalMaxRecords) return fail(op, "too_many");
            Item it;
            it.id = id;
            it.fileName = uniqueName(fileName);
            it.angle = parsed.calAngle;
            it.hasSens = parsed.hasSensitivity;
            it.sens = parsed.sensitivity;
            it.serial = parsed.serial;
            it.source = migrated ? "migrated" : "file";
            it.pointsN = parsed.points.size();
            it.minHz = parsed.minFreq;
            it.maxHz = parsed.maxFreq;
            it.added = static_cast<long long>(std::time(nullptr));
            // előbb a rekordfájlok, utána az index
            const fs::path rec = dir_ / (id + ".json");
            const fs::path txt = dir_ / (id + ".txt");
            bool ok = writeAtomic(rec, recordJson(it, parsed.points));
            if (ok) created.push_back(rec);
            if (ok && hasText) {
                ok = writeAtomic(txt, textV->str);
                if (ok) created.push_back(txt);
            }
            if (!ok) {
                std::error_code ec;
                for (const auto& p : created) fs::remove(p, ec);
                return fail(op, "io");
            }
            savedName = it.fileName;
            savedSerial = it.serial;
            st_.items.push_back(std::move(it));
            changed = true;
        }
        if (!bindKey.empty()) {
            bool full = false;
            if (setBinding(bindKey, id, full)) changed = true;
            if (full) { st_ = backup; removeAll(created); return fail(op, "too_many"); }
        }
        if (changed) {
            ++st_.rev;
            if (!persistIndex()) {
                st_ = backup;
                removeAll(created);
                return fail(op, "io");
            }
        }
        std::vector<std::string> warnings;
        if (!bindKey.empty() && !savedSerial.empty() && !micSerial.empty() && !equalsCi(savedSerial, micSerial))
            warnings.push_back("serial_mismatch");
        std::string s = "{\"type\":\"mic_cal_saved\",\"id\":" + q(id) + ",\"dup\":" + (dup ? "true" : "false") +
                        ",\"rev\":" + std::to_string(st_.rev) + ",\"file_name\":" + q(savedName) +
                        ",\"serial\":" + (savedSerial.empty() ? std::string("null") : q(savedSerial)) + ",\"warnings\":[";
        for (size_t i = 0; i < warnings.size(); ++i) s += (i ? "," : "") + q(warnings[i]);
        s += "]}";
        MicCalReplies r;
        r.toRequester.push_back(s);
        if (changed) r.toAll.push_back(listJson(nullptr));
        return r;
    }

    static bool equalsCi(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) if (miccal_detail::lower(a[i]) != miccal_detail::lower(b[i])) return false;
        return true;
    }
    void removeAll(const std::vector<fs::path>& paths) const {
        std::error_code ec;
        for (const auto& p : paths) fs::remove(p, ec);
    }

    /** A közös keret a bind, rename és delete üzenethez: jogosultság, mic_key (ha kell), base_rev. */
    bool preamble(const Value& msg, const std::string& op, bool canWrite, bool needMicKey, std::string& micKey,
                  MicCalReplies& out) const {
        using namespace miccal_store_detail;
        if (!canWrite) { out = fail(op, "unauthorized"); return false; }
        if (needMicKey) {
            const Value* k = msg.get("mic_key");
            if (!k || k->type != Value::Type::String || !validMicKey(k->str)) { out = fail(op, "invalid", "mic_key"); return false; }
            micKey = k->str;
        }
        uint64_t baseRev = 0;
        if (!readBaseRev(msg, baseRev)) { out = fail(op, "invalid", "base_rev"); return false; }
        if (baseRev != st_.rev) { out = conflict(op); return false; }
        return true;
    }

    MicCalReplies finish(bool changed, const State& backup) {
        MicCalReplies r;
        if (!changed) {
            r.toRequester.push_back(listJson(nullptr));
            return r;
        }
        ++st_.rev;
        if (!persistIndex()) {
            st_ = backup;
            return fail("", "io");
        }
        r.toAll.push_back(listJson(nullptr));
        return r;
    }

    MicCalReplies doBind(const Value& msg, bool canWrite) {
        const std::string op = "mic_cal_bind";
        std::string micKey;
        MicCalReplies pre;
        if (!preamble(msg, op, canWrite, true, micKey, pre)) return pre;
        const Value* c = msg.get("cal_id");
        std::string calId;
        if (c && c->type == Value::Type::String) {
            if (!miccal_store_detail::validId(c->str)) return fail(op, "invalid", "cal_id");
            if (!findItem(c->str)) return fail(op, "unknown");
            calId = c->str;
        } else if (!c || c->type != Value::Type::Null) {
            return fail(op, "invalid", "cal_id");
        }
        const State backup = st_;
        bool full = false;
        const bool changed = setBinding(micKey, calId, full);
        if (full) { st_ = backup; return fail(op, "too_many"); }
        return finish(changed, backup);
    }

    MicCalReplies doRename(const Value& msg, bool canWrite) {
        using namespace miccal_store_detail;
        const std::string op = "mic_cal_rename";
        std::string micKey;
        MicCalReplies pre;
        if (!preamble(msg, op, canWrite, true, micKey, pre)) return pre;
        const Value* n = msg.get("name");
        std::string name;
        if (n && n->type == Value::Type::String) {
            name = n->str;
            const bool blank = name.find_first_not_of(" \t") == std::string::npos;
            if (blank || !validUtf8(name) || hasControl(name) || codePoints(name) > kMicCalMaxDisplayName) return fail(op, "invalid", "name");
        } else if (!n || n->type != Value::Type::Null) {
            return fail(op, "invalid", "name");
        }
        const State backup = st_;
        bool changed = false;
        for (size_t i = 0; i < st_.names.size(); ++i) {
            if (st_.names[i].first != micKey) continue;
            if (name.empty()) { st_.names.erase(st_.names.begin() + static_cast<std::ptrdiff_t>(i)); changed = true; }
            else if (st_.names[i].second != name) { st_.names[i].second = name; changed = true; }
            return finish(changed, backup);
        }
        if (!name.empty()) {
            if (st_.names.size() >= kMicCalMaxBindings) return fail(op, "too_many");
            st_.names.emplace_back(micKey, name);
            changed = true;
        }
        return finish(changed, backup);
    }

    MicCalReplies doDelete(const Value& msg, bool canWrite) {
        const std::string op = "mic_cal_delete";
        std::string unused;
        MicCalReplies pre;
        if (!preamble(msg, op, canWrite, false, unused, pre)) return pre;
        const Value* idV = msg.get("id");
        if (!idV || idV->type != Value::Type::String || !miccal_store_detail::validId(idV->str)) return fail(op, "invalid", "id");
        const std::string id = idV->str;
        if (!findItem(id)) return fail(op, "unknown");
        const State backup = st_;
        st_.items.erase(std::remove_if(st_.items.begin(), st_.items.end(), [&](const Item& i) { return i.id == id; }), st_.items.end());
        st_.bindings.erase(std::remove_if(st_.bindings.begin(), st_.bindings.end(), [&](const auto& b) { return b.second == id; }),
                           st_.bindings.end());
        MicCalReplies r = finish(true, backup);
        if (!r.toAll.empty()) {   // az index már nem hivatkozik rá: a rekordfájlok mehetnek
            std::error_code ec;
            fs::remove(dir_ / (id + ".json"), ec);
            fs::remove(dir_ / (id + ".txt"), ec);
        } else {
            r = fail(op, "io");
        }
        return r;
    }
};

}  // namespace aqulify::room
