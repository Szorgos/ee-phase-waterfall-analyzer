#pragma once
/**
 * @file remote_mic_capture.hpp
 * @brief Telefonos mérőmikrofon a motorban (K2, 2. lépés): a telefon pufferelten vesz fel, és a felvételt a lejátszás
 *        végén bináris AEMR keretekben tölti fel. A motor ezt egy MicCapture-ként (RemoteMicCapture) használja.
 *
 * Szereplők:
 *  - RemoteMicHub: a bejelentett telefonok és mikrofonjaik (remote_mic_announce), az útvonal-próbák eredménye a
 *    mic_key alatt, és az egyetlen futó felvételi munkamenet. Szálbiztos: a híd szála (üzenetek, AEMR) és a mérés
 *    háttérszála (RemoteMicCapture) is hívja. A telefonnak szóló üzeneteket nem maga küldi, hanem sorba teszi
 *    (takeOutbound), és a híd szála kézbesíti a kliens sorszáma alapján.
 *  - RemoteMicCapture: start() → remote_mic_prepare, majd legfeljebb 5 s-ig vár a remote_mic_ready-re; stop() →
 *    remote_mic_stop, majd legfeljebb 15 s-ig vár az AEMR EOF-ra. A minták a telefon rátáján jönnek vissza; az
 *    óraeltérés becslése és az átmintavételezés a remote_mic_align.hpp dolga (a mérés háttérszálán).
 *
 * A valós idejű (audió) szálat ez a fájl nem érinti: az AEMR a híd szálán, a feldolgozás a mérés háttérszálán fut.
 *
 * Biztonság (terv 7.5): a hívó (ws_bridge.hpp) csak Wi-Fi-s, párosított, admin telefontól adja ide az üzeneteket és
 * a kereteket. Itt: csak élesített (armed) telefont kérünk fel; egyszerre egy munkamenet; az AEMR csak a felkért
 * klienstől (sorszám) és a munkamenet azonosítójára fogadható el; méretkorlátok; a felvétel csak a memóriában él, és a
 * munkamenet végén felszabadul.
 *
 * AEMR keret (kis-endián, 36 bájtos fejléc):
 *   "AEMR" | u8 ver (1) | u8 flags | u8 fmt (1 = float32, 2 = int16) | u8 reserved (0) | u32 sr | u32 sessionIdLen |
 *   u64 offsetSamples | u64 totalSamples | u32 dataBytes | sessionId (ASCII) | adat (dataBytes)
 *   flags: 0x01 = EOF (az utolsó keret), 0x02 = overrun (a telefonon minta veszett el), 0x04 = a P-ellenőrzés a
 *   felvétel közben bukott: ilyenkor az adat nem PCM, hanem az ok szövege (UTF-8, legfeljebb 512 bájt), és a keret
 *   lezárja a felvételt.
 *   A keretek sorban jönnek (offsetSamples = az eddig átvett minták száma), a totalSamples az EOF-keretben a teljes
 *   mintaszám (a többiben 0 vagy ugyanez).
 */
#include "mic_capture.hpp"
#include "mini_json.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace aqulify::room {

namespace remote_mic {

constexpr size_t kHeaderBytes = 36;
constexpr uint8_t kVersion = 1;
constexpr uint8_t kFlagEof = 0x01;
constexpr uint8_t kFlagOverrun = 0x02;
constexpr uint8_t kFlagPlatformFail = 0x04;
constexpr uint8_t kFmtF32 = 1;
constexpr uint8_t kFmtI16 = 2;
constexpr size_t kMaxFrameData = 64 * 1024;          // egy keret adata (a telefon 64 KB-os darabokban küld)
constexpr size_t kMaxSessionIdLen = 64;
constexpr size_t kMaxReasonBytes = 512;
constexpr size_t kMaxRecordingBytes = 48u << 20;     // a teljes felvétel float32-ként a memóriában
constexpr double kMaxSeconds = 90.0;                 // a kérhető leghosszabb felvétel
constexpr double kSlackSeconds = 2.0;                // ennyivel hosszabb felvételt fogadunk el a kértnél
constexpr int kReadyTimeoutMs = 5000;                // a remote_mic_ready legfeljebb ennyi idő alatt jön (terv 8.)
constexpr int kEofTimeoutMs = 15000;                 // a feltöltés (EOF) legfeljebb ennyi idő alatt ér véget (terv 8.)
constexpr int kArmedValidSec = 600;                  // az élesítés a bejelentéstől 10 percig él (a telefon is lejártatja)
constexpr long long kPathValidSec = 7LL * 24 * 3600; // az útvonal-próba eredménye 7 napig érvényes (terv 4.3)
constexpr size_t kMaxMics = 16;                      // mikrofon telefononként
constexpr size_t kMaxPhones = 8;                     // egyszerre bejelentett telefon
constexpr size_t kMaxPathRecords = 256;              // tárolt útvonal-próba eredmény
constexpr size_t kMaxText = 120;                     // név (bájt)
constexpr size_t kMaxReason = 300;                   // platform_reason (bájt)
constexpr size_t kMaxKey = 200;                      // mic_key (bájt)
constexpr uint32_t kMinRate = 8000;
constexpr uint32_t kMaxRate = 192000;

inline uint32_t rdU32(const unsigned char* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t rdU64(const unsigned char* p) {
    return static_cast<uint64_t>(rdU32(p)) | (static_cast<uint64_t>(rdU32(p + 4)) << 32);
}
inline void wrU32(std::string& o, uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}
inline void wrU64(std::string& o, uint64_t v) {
    wrU32(o, static_cast<uint32_t>(v & 0xFFFFFFFFu));
    wrU32(o, static_cast<uint32_t>(v >> 32));
}

/** Egy AEMR keret, a fejléc és az adat. */
struct AemrFrame {
    uint8_t ver = 0, flags = 0, fmt = 0;
    uint32_t sr = 0;
    std::string sessionId;
    uint64_t offset = 0, total = 0;
    std::string data;
};

/**
 * Keret beolvasása. Hiba (false + err): "short" (rövid), "magic", "version", "format", "too_large" (a keret adata vagy
 * a munkamenet-azonosító túl hosszú), "length" (a fejléc szerinti hossz nem egyezik), "misaligned" (nem egész minta).
 */
inline bool parseAemr(const std::string& b, AemrFrame& f, std::string& err) {
    if (b.size() < kHeaderBytes) { err = "short"; return false; }
    const auto* p = reinterpret_cast<const unsigned char*>(b.data());
    if (std::memcmp(p, "AEMR", 4) != 0) { err = "magic"; return false; }
    f.ver = p[4];
    f.flags = p[5];
    f.fmt = p[6];
    if (f.ver != kVersion) { err = "version"; return false; }
    f.sr = rdU32(p + 8);
    const uint32_t idLen = rdU32(p + 12);
    f.offset = rdU64(p + 16);
    f.total = rdU64(p + 24);
    const uint32_t dataBytes = rdU32(p + 32);
    if (idLen == 0 || idLen > kMaxSessionIdLen) { err = "too_large"; return false; }
    const bool reason = (f.flags & kFlagPlatformFail) != 0;
    if (dataBytes > (reason ? kMaxReasonBytes : kMaxFrameData)) { err = "too_large"; return false; }
    if (b.size() != kHeaderBytes + idLen + static_cast<size_t>(dataBytes)) { err = "length"; return false; }
    if (!reason) {
        if (f.fmt != kFmtF32 && f.fmt != kFmtI16) { err = "format"; return false; }
        const size_t bps = f.fmt == kFmtF32 ? 4 : 2;
        if (dataBytes % bps != 0) { err = "misaligned"; return false; }
    }
    f.sessionId.assign(b.data() + kHeaderBytes, idLen);
    f.data.assign(b.data() + kHeaderBytes + idLen, dataBytes);
    return true;
}

/** Keret összeállítása (a tesztek és az ál-telefon ugyanezt a formát küldik). */
inline std::string encodeAemr(const AemrFrame& f) {
    std::string o = "AEMR";
    o.push_back(static_cast<char>(f.ver));
    o.push_back(static_cast<char>(f.flags));
    o.push_back(static_cast<char>(f.fmt));
    o.push_back(0);
    wrU32(o, f.sr);
    wrU32(o, static_cast<uint32_t>(f.sessionId.size()));
    wrU64(o, f.offset);
    wrU64(o, f.total);
    wrU32(o, static_cast<uint32_t>(f.data.size()));
    o += f.sessionId;
    o += f.data;
    return o;
}

/** JSON-szöveg idézőjelek közé (vezérlőkarakter \\u alakban). */
inline std::string q(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o += static_cast<char>(c);
        }
    }
    return o + "\"";
}

/** Érvényes UTF-8, vezérlőkarakter nélkül (a mikrofonnevek és a kulcsok). */
inline bool cleanText(const std::string& s, size_t maxBytes) {
    if (s.size() > maxBytes) return false;
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c == 0x7f) return false;
        if (c < 0x80) { ++i; continue; }
        size_t n;
        if (c >= 0xC2 && c <= 0xDF) n = 1;
        else if (c >= 0xE0 && c <= 0xEF) n = 2;
        else if (c >= 0xF0 && c <= 0xF4) n = 3;
        else return false;
        if (i + n >= s.size()) return false;
        for (size_t k = 1; k <= n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += n + 1;
    }
    return true;
}

/** A felvételi ráta a telefon natív rátáiból (terv 4.1 P7): 48 kHz, ha lehet; üres lista: tetszőleges (48 kHz). */
inline uint32_t chooseRate(const std::vector<uint32_t>& native) {
    if (native.empty()) return 48000;
    auto has = [&](uint32_t r) { return std::find(native.begin(), native.end(), r) != native.end(); };
    if (has(48000)) return 48000;
    if (has(44100)) return 44100;
    uint32_t best = 0;
    for (uint32_t r : native)
        if (r >= 44100 && r <= kMaxRate && (best == 0 || r < best)) best = r;
    return best;   // 0: nincs használható ráta
}

inline long long nowEpoch() { return static_cast<long long>(std::time(nullptr)); }

inline std::string randomSessionId() {
    std::random_device rd;
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < 16; ++i) {
        const unsigned v = rd() & 0xFFu;
        s.push_back(hex[v >> 4]);
        s.push_back(hex[v & 15]);
    }
    return s;
}

} // namespace remote_mic

/** Egy telefonos mikrofon a bejelentésből (terv 7.3, remote_mic_announce mics[]). */
struct RemoteMicEntry {
    std::string micKey, nameHu, nameEn, kind, location, platformReason;
    std::vector<uint32_t> nativeRates;
    bool platformOk = false;
};

/** Az útvonal-próba tárolt eredménye a mic_key alatt (terv 4.3). path: verified | verified_behavior | blocked. */
struct RemotePathRecord {
    std::string path, reason;
    long long date = 0;   // epoch másodperc
    uint32_t rate = 0;
};

class RemoteMicHub {
public:
    using Clock = std::chrono::steady_clock;
    using json = ee_analyzer::json::Value;

    /** Egy bejelentett mikrofon a munkamenet indításához. */
    struct MicRef {
        bool found = false;
        uint64_t serial = 0;
        bool armed = false;
        bool unprocessedProp = false;
        RemoteMicEntry mic;
    };

    // ------------------------------------------------------------------ tár (útvonal-próbák)

    /** Az útvonal-próbák tartós tárolása (UTF-8 útvonal, pl. <config>/aqulify/mic-cal/remote-mic-path.json). */
    void setStorageFile(const std::string& path) {
        std::lock_guard<std::mutex> lk(mu_);
        storage_ = path;
        loadLocked();
    }

    /** Teszthez: az óra eltolása (másodperc), a 7 napos érvényesség ellenőrzéséhez. */
    void setClockOffsetForTest(long long sec) {
        std::lock_guard<std::mutex> lk(mu_);
        clockOffset_ = sec;
    }

    // ------------------------------------------------------------------ bejelentés

    /**
     * remote_mic_announce a `serial` sorszámú klienstől (a hívó már ellenőrizte: Wi-Fi, párosított, admin).
     * Visszatérés: üres = elfogadva; különben a hibakód ("invalid", "too_many"). Ugyanannak a kliensnek az előző
     * bejelentését cseréli; ha egy mic_key egy másik telefonnál is szerepelt, onnan kikerül (a legfrissebb érvényes).
     */
    std::string announce(uint64_t serial, const std::string& deviceId, const json& msg) {
        using T = ee_analyzer::json::Value::Type;
        Phone ph;
        ph.serial = serial;
        ph.deviceId = deviceId;
        const json* armed = msg.get("armed");
        if (!armed || armed->type != T::Bool) return "invalid";
        ph.armed = armed->b;
        if (const json* sdk = msg.get("sdk")) {
            if (sdk->type != T::Number || !(sdk->num >= 0 && sdk->num < 1000)) return "invalid";
            ph.sdk = static_cast<int>(sdk->num);
        }
        if (const json* up = msg.get("unprocessed_prop")) {
            if (up->type != T::Bool) return "invalid";
            ph.unprocessedProp = up->b;
        }
        const json* mics = msg.get("mics");
        if (!mics || mics->type != T::Array || mics->arr.size() > remote_mic::kMaxMics) return "invalid";
        for (const json& m : mics->arr) {
            if (m.type != T::Object) return "invalid";
            RemoteMicEntry e;
            auto str = [&](const char* k, std::string& out, size_t max, bool required) {
                const json* v = m.get(k);
                if (!v || v->type == T::Null) return !required;
                if (v->type != T::String || !remote_mic::cleanText(v->str, max)) return false;
                out = v->str;
                return !(required && out.empty());
            };
            if (!str("mic_key", e.micKey, remote_mic::kMaxKey, true) || e.micKey.rfind("phone:", 0) != 0 || e.micKey.size() <= 6)
                return "invalid";
            // A régebbi tervben szereplő product_key mezőt (terméknév szerinti kalibráció-öröklés) a motor nem olvassa:
            // ha egy telefon mégis küldi, csendben figyelmen kívül marad (a tulajdonos döntése, 2026-12-20).
            if (!str("name_hu", e.nameHu, remote_mic::kMaxText, true) || !str("name_en", e.nameEn, remote_mic::kMaxText, false))
                return "invalid";
            if (!str("kind", e.kind, 16, true)) return "invalid";
            if (e.kind != "builtin" && e.kind != "jack" && e.kind != "usb" && e.kind != "usb_adapter" && e.kind != "line")
                return "invalid";
            if (!str("location", e.location, 40, false)) return "invalid";
            if (!str("platform_reason", e.platformReason, remote_mic::kMaxReason, false)) return "invalid";
            const json* pok = m.get("platform_ok");
            if (!pok || pok->type != T::Bool) return "invalid";
            e.platformOk = pok->b;
            if (const json* rates = m.get("native_rates")) {
                if (rates->type != T::Array || rates->arr.size() > 32) return "invalid";
                for (const json& r : rates->arr) {
                    if (r.type != T::Number || r.num != std::floor(r.num) || r.num < remote_mic::kMinRate || r.num > 768000)
                        return "invalid";
                    e.nativeRates.push_back(static_cast<uint32_t>(r.num));
                }
            }
            for (const auto& prev : ph.mics)
                if (prev.micKey == e.micKey) return "invalid";   // kulcs kétszer ugyanabban a bejelentésben
            ph.mics.push_back(std::move(e));
        }
        ph.armedAt = Clock::now();
        std::lock_guard<std::mutex> lk(mu_);
        auto it = std::find_if(phones_.begin(), phones_.end(), [&](const Phone& p) { return p.serial == serial; });
        if (it == phones_.end() && phones_.size() >= remote_mic::kMaxPhones) return "too_many";
        // a kulcsok a legfrissebb bejelentéshez tartoznak
        for (auto& p : phones_) {
            if (p.serial == serial) continue;
            p.mics.erase(std::remove_if(p.mics.begin(), p.mics.end(), [&](const RemoteMicEntry& o) {
                for (const auto& e : ph.mics) if (e.micKey == o.micKey) return true;
                return false;
            }), p.mics.end());
        }
        if (it != phones_.end()) *it = std::move(ph);
        else phones_.push_back(std::move(ph));
        return {};
    }

    /** A kliens lecsatlakozott: a telefon kikerül; ha a futó munkamenet az övé, az "gone" hibával leáll. true: volt ilyen. */
    bool dropClient(uint64_t serial) {
        std::lock_guard<std::mutex> lk(mu_);
        const size_t before = phones_.size();
        phones_.erase(std::remove_if(phones_.begin(), phones_.end(), [&](const Phone& p) { return p.serial == serial; }),
                      phones_.end());
        if (sess_.active && sess_.serial == serial && sess_.state != St::Done) failLocked("gone");
        return phones_.size() != before;
    }

    static bool isRemoteInput(const std::string& dev) { return dev.size() > 7 && dev.compare(0, 7, "remote:") == 0; }
    static std::string micKeyOf(const std::string& dev) { return isRemoteInput(dev) ? dev.substr(7) : std::string(); }

    MicRef find(const std::string& micKey) const {
        std::lock_guard<std::mutex> lk(mu_);
        return findLocked(micKey);
    }

    // ------------------------------------------------------------------ útvonal-próba eredménye

    void setPathResult(const std::string& micKey, const RemotePathRecord& r) {
        std::lock_guard<std::mutex> lk(mu_);
        RemotePathRecord rec = r;
        if (rec.date == 0) rec.date = nowLocked();
        auto it = std::find_if(paths_.begin(), paths_.end(), [&](const auto& p) { return p.first == micKey; });
        if (it != paths_.end()) paths_.erase(it);
        paths_.emplace_back(micKey, rec);
        while (paths_.size() > remote_mic::kMaxPathRecords) paths_.erase(paths_.begin());
        saveLocked();
    }

    /** Az érvényes eredmény (7 napnál régebbi, vagy nincs: path "untested"). */
    RemotePathRecord pathOf(const std::string& micKey) const {
        std::lock_guard<std::mutex> lk(mu_);
        return pathOfLocked(micKey);
    }

    /** Mérhet-e ezzel a mikrofonnal (igazolt út, nem lejárt). */
    static bool pathVerified(const RemotePathRecord& r) { return r.path == "verified" || r.path == "verified_behavior"; }

    /**
     * Az audio_devices "inputs" tömbjének telefonos elemei, vesszővel kezdve (üres, ha nincs). calIdOf: a mikrofon
     * kalibrációs kötése (csak a mic_key saját kötése) → cal_id vagy üres.
     */
    std::string inputsJson(const std::function<std::string(const std::string&)>& calIdOf) const {
        std::vector<std::pair<RemoteMicEntry, bool>> all;   // a mikrofon, és hogy a telefon bejelentette-e a P2-t
        std::vector<RemotePathRecord> recs;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (const auto& p : phones_)
                for (const auto& m : p.mics) {
                    all.emplace_back(m, p.unprocessedProp);
                    recs.push_back(pathOfLocked(m.micKey));
                }
        }
        std::vector<std::string> cals;
        for (const auto& e : all) cals.push_back(calIdOf ? calIdOf(e.first.micKey) : std::string());
        const int rec = recommendedIndex(all, recs, cals);
        std::ostringstream o;
        for (size_t i = 0; i < all.size(); ++i) {
            const RemoteMicEntry& m = all[i].first;
            const RemotePathRecord& r = recs[i];
            const uint32_t rate = remote_mic::chooseRate(m.nativeRates);
            std::string path = r.path;
            std::string reason = r.reason;
            if (!m.platformOk) {   // a telefon maga jelentette, hogy ezen az úton nem mérhet (pl. P1)
                path = "blocked";
                reason = m.platformReason.empty() ? "platform" : "platform: " + m.platformReason;
            }
            o << ",{\"id\":" << remote_mic::q("remote:" + m.micKey) << ",\"name\":" << remote_mic::q(m.nameHu)
              << ",\"default\":false,\"remote\":true,\"mic_key\":" << remote_mic::q(m.micKey)
              << ",\"name_en\":" << remote_mic::q(m.nameEn.empty() ? m.nameHu : m.nameEn) << ",\"kind\":" << remote_mic::q(m.kind)
              << ",\"path\":" << remote_mic::q(path);
            if (!reason.empty()) o << ",\"path_reason\":" << remote_mic::q(reason);
            if (r.date > 0 && path != "untested") o << ",\"path_date\":" << r.date;
            if (rate > 0) o << ",\"rate\":" << rate;
            o << ",\"recommended\":" << (static_cast<int>(i) == rec ? "true" : "false");
            if (!cals[i].empty()) o << ",\"cal_id\":" << remote_mic::q(cals[i]);
            o << '}';
        }
        return o.str();
    }

    /** Az ajánlási sorrend első igazolt mikrofonja (terv 3.3), a kihagyott kulcs nélkül; üres, ha nincs. */
    std::string suggestInput(const std::string& exceptKey,
                             const std::function<std::string(const std::string&)>& calIdOf) const {
        std::vector<std::pair<RemoteMicEntry, bool>> all;
        std::vector<RemotePathRecord> recs;
        {
            std::lock_guard<std::mutex> lk(mu_);
            for (const auto& p : phones_)
                for (const auto& m : p.mics) {
                    if (m.micKey == exceptKey) continue;
                    all.emplace_back(m, p.unprocessedProp);
                    recs.push_back(pathOfLocked(m.micKey));
                }
        }
        std::vector<std::string> cals;
        for (const auto& e : all) cals.push_back(calIdOf ? calIdOf(e.first.micKey) : std::string());
        const int i = firstVerified(all, recs, cals);
        return i < 0 ? std::string() : "remote:" + all[static_cast<size_t>(i)].first.micKey;
    }

    // ------------------------------------------------------------------ munkamenet (a mérés háttérszálán)

    /**
     * Munkamenet indítása: remote_mic_prepare a telefonnak. false + error: "no_device" (nincs ilyen mikrofon vagy
     * telefon), "not_armed", "busy" (már fut egy), "platform" (a telefon szerint ezen az úton nem mérhet), "format"
     * (nincs használható ráta), "too_large" (a kért hossz túl nagy).
     */
    bool beginSession(const std::string& micKey, double maxSec, const std::string& purpose, std::string& error) {
        std::lock_guard<std::mutex> lk(mu_);
        if (sess_.active) { error = "busy"; return false; }
        const MicRef ref = findLocked(micKey);
        if (!ref.found) { error = "no_device"; return false; }
        if (!ref.armed) { error = "not_armed"; return false; }
        if (!ref.mic.platformOk) { error = "platform"; return false; }
        const uint32_t rate = remote_mic::chooseRate(ref.mic.nativeRates);
        if (rate == 0) { error = "format"; return false; }
        if (!(maxSec > 0.0) || maxSec > remote_mic::kMaxSeconds) { error = "too_large"; return false; }
        const uint64_t maxFrames = static_cast<uint64_t>(std::ceil((maxSec + remote_mic::kSlackSeconds) * rate));
        if (maxFrames * 4 > remote_mic::kMaxRecordingBytes) { error = "too_large"; return false; }
        sess_ = Session{};
        lastPlatformReason_.clear();
        sess_.active = true;
        sess_.id = remote_mic::randomSessionId();
        sess_.serial = ref.serial;
        sess_.micKey = micKey;
        sess_.rate = rate;
        sess_.maxSec = maxSec;
        sess_.state = St::Preparing;
        std::ostringstream o;
        o.setf(std::ios::fixed);
        o.precision(2);
        o << "{\"type\":\"remote_mic_prepare\",\"session_id\":" << remote_mic::q(sess_.id) << ",\"mic_key\":"
          << remote_mic::q(micKey) << ",\"rate\":" << rate << ",\"max_sec\":" << maxSec << ",\"purpose\":"
          << remote_mic::q(purpose) << '}';
        out_.emplace_back(sess_.serial, o.str());
        return true;
    }

    /**
     * Vár a remote_mic_ready-re (legfeljebb timeoutMs). false + error: a telefon hibakódja ("permission", "busy",
     * "gone", "platform", "not_armed"), "timeout", vagy "gone" (lecsatlakozott). Hibánál a munkamenet lezárul
     * (remote_mic_done a telefonnak, ha még elérhető).
     */
    bool waitReady(int timeoutMs, uint32_t& actualRate, std::string& error) {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return sess_.state != St::Preparing; });
        if (sess_.state == St::Recording) {
            actualRate = sess_.actualRate;
            return true;
        }
        error = sess_.state == St::Preparing ? "timeout" : (sess_.error.empty() ? "backend" : sess_.error);
        endLocked(false, NAN, error);
        return false;
    }

    /** A futó munkamenet megszakítása (a mérés leállítása): a várakozások (ready, EOF) azonnal véget érnek. */
    void cancel() {
        std::lock_guard<std::mutex> lk(mu_);
        if (sess_.active) failLocked("cancelled");
    }

    /** remote_mic_stop a telefonnak (discard: a felvételt nem kell feltölteni). */
    void requestStop(bool discard) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!sess_.active || sess_.stopSent) return;
        sess_.stopSent = true;
        if (sess_.state == St::Recording) sess_.state = St::Stopping;
        out_.emplace_back(sess_.serial, "{\"type\":\"remote_mic_stop\",\"session_id\":" + remote_mic::q(sess_.id) +
                                           ",\"discard\":" + (discard ? "true" : "false") + "}");
    }

    /**
     * Vár a feltöltés végére (EOF, legfeljebb timeoutMs). Siker: a minták (a telefon rátáján, ±1,0 = 0 dBFS) és a
     * ráta. false + error: "timeout", "overrun", "too_large", "invalid", "gone", "platform" (0x04: platformReason()).
     */
    bool waitEof(int timeoutMs, std::vector<float>& out, uint32_t& rate, std::string& error) {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return sess_.state == St::Done || sess_.state == St::Failed; });
        if (sess_.state == St::Done) {
            out = std::move(sess_.buf);
            sess_.buf = std::vector<float>();
            rate = sess_.actualRate;
            return true;
        }
        if (sess_.state != St::Failed) failLocked("timeout");
        error = sess_.error;
        return false;
    }

    /** A munkamenet lezárása: remote_mic_done a telefonnak (drift_ppm csak ha véges), a puffer felszabadul. */
    void endSession(bool ok, double driftPpm, const std::string& error) {
        std::lock_guard<std::mutex> lk(mu_);
        endLocked(ok, driftPpm, error);
    }

    /** Fut-e a felvétel (felkérve, kész, és a telefon nem esett ki). */
    bool recording() const {
        std::lock_guard<std::mutex> lk(mu_);
        return sess_.active && (sess_.state == St::Recording || sess_.state == St::Stopping);
    }
    bool sessionActive() const {
        std::lock_guard<std::mutex> lk(mu_);
        return sess_.active;
    }
    float takePeak() {
        std::lock_guard<std::mutex> lk(mu_);
        const float p = sess_.peak;
        sess_.peak = 0.0f;
        return p;
    }
    size_t levelFrames() const {
        std::lock_guard<std::mutex> lk(mu_);
        return sess_.levelFrames;
    }
    /** A legutóbbi munkamenet platformhibájának oka (a munkamenet lezárása után is olvasható). */
    std::string platformReason() const {
        std::lock_guard<std::mutex> lk(mu_);
        return lastPlatformReason_;
    }
    /** A futó munkamenet azonosítója (teszthez). */
    std::string sessionId() const {
        std::lock_guard<std::mutex> lk(mu_);
        return sess_.active ? sess_.id : std::string();
    }

    // ------------------------------------------------------------------ a telefontól (a híd szálán)

    /** remote_mic_ready. Más klienstől vagy más munkamenetre: válasz a küldőnek (remote_mic_done invalid_session). */
    std::string onReady(uint64_t serial, const json& msg) {
        using T = ee_analyzer::json::Value::Type;
        std::lock_guard<std::mutex> lk(mu_);
        const std::string sid = msg.get("session_id") ? msg.get("session_id")->stringOr("") : "";
        if (!ownsLocked(serial, sid) || sess_.state != St::Preparing) return invalidSession(sid);
        const json* ok = msg.get("ok");
        if (!ok || ok->type != T::Bool) { failLocked("invalid"); return {}; }
        if (!ok->b) {
            std::string e = msg.get("error") ? msg.get("error")->stringOr("") : "";
            if (e != "permission" && e != "busy" && e != "gone" && e != "platform" && e != "not_armed") e = "backend";
            if (e == "platform") {
                const std::string why = msg.get("platform_reason") ? msg.get("platform_reason")->stringOr("") : "";
                lastPlatformReason_ = remote_mic::cleanText(why, remote_mic::kMaxReason) ? why : std::string();
            }
            failLocked(e);
            return {};
        }
        const json* ar = msg.get("actual_rate");
        const double r = ar && ar->type == T::Number ? ar->num : 0.0;
        if (!(r >= remote_mic::kMinRate && r <= remote_mic::kMaxRate) || r != std::floor(r)) { failLocked("format"); return {}; }
        sess_.actualRate = static_cast<uint32_t>(r);
        const uint64_t maxFrames = static_cast<uint64_t>(std::ceil((sess_.maxSec + remote_mic::kSlackSeconds) * sess_.actualRate));
        if (maxFrames * 4 > remote_mic::kMaxRecordingBytes) { failLocked("too_large"); return {}; }
        sess_.maxFrames = maxFrames;
        sess_.state = St::Recording;
        cv_.notify_all();
        return {};
    }

    /** remote_mic_level (kb. 5/s): a szintjelző csúcsa és a felvett minták száma. */
    std::string onLevel(uint64_t serial, const json& msg) {
        std::lock_guard<std::mutex> lk(mu_);
        const std::string sid = msg.get("session_id") ? msg.get("session_id")->stringOr("") : "";
        if (!ownsLocked(serial, sid) || (sess_.state != St::Recording && sess_.state != St::Stopping)) return invalidSession(sid);
        const double db = msg.get("peak_db") ? msg.get("peak_db")->numberOr(-120.0) : -120.0;
        if (std::isfinite(db)) {
            const float lin = static_cast<float>(std::pow(10.0, std::clamp(db, -120.0, 6.0) / 20.0));
            sess_.peak = std::max(sess_.peak, lin);
        }
        const double fr = msg.get("frames") ? msg.get("frames")->numberOr(0.0) : 0.0;
        if (fr >= 0.0 && fr < 1e12) sess_.levelFrames = static_cast<size_t>(fr);
        return {};
    }

    /**
     * AEMR keret. Csak a felkért klienstől és a munkamenet azonosítójára (más: válasz a küldőnek, a munkamenet
     * érintetlen). A felkért klienstől érkező hibás keret (méret, sorrend, ráta) a munkamenetet hibával zárja.
     */
    std::string onBinary(uint64_t serial, const std::string& data) {
        remote_mic::AemrFrame f;
        std::string perr;
        const bool parsed = remote_mic::parseAemr(data, f, perr);
        std::lock_guard<std::mutex> lk(mu_);
        if (!sess_.active || sess_.serial != serial) return invalidSession(parsed ? f.sessionId : std::string());
        if (!parsed) {
            // a felkért klienstől: hibás keret → a felvétel érvénytelen
            if (sess_.state == St::Recording || sess_.state == St::Stopping) failLocked(perr == "too_large" ? "too_large" : "invalid");
            return {};
        }
        if (f.sessionId != sess_.id) return invalidSession(f.sessionId);
        if (sess_.state != St::Recording && sess_.state != St::Stopping) return invalidSession(f.sessionId);
        if (f.flags & remote_mic::kFlagPlatformFail) {
            lastPlatformReason_ = remote_mic::cleanText(f.data, remote_mic::kMaxReasonBytes) ? f.data : std::string();
            failLocked("platform");
            return {};
        }
        if (f.flags & remote_mic::kFlagOverrun) { failLocked("overrun"); return {}; }
        if (f.sr != sess_.actualRate || f.offset != sess_.buf.size()) { failLocked("invalid"); return {}; }
        const size_t bps = f.fmt == remote_mic::kFmtF32 ? 4 : 2;
        const size_t n = f.data.size() / bps;
        if (sess_.buf.size() + n > sess_.maxFrames) { failLocked("too_large"); return {}; }
        const auto* p = reinterpret_cast<const unsigned char*>(f.data.data());
        sess_.buf.reserve(sess_.buf.size() + n);
        for (size_t i = 0; i < n; ++i) {
            float v;
            if (bps == 4) {
                const uint32_t u = remote_mic::rdU32(p + 4 * i);
                std::memcpy(&v, &u, 4);
                if (!std::isfinite(v)) v = 0.0f;
            } else {
                const int16_t s = static_cast<int16_t>(static_cast<uint16_t>(p[2 * i]) | (static_cast<uint16_t>(p[2 * i + 1]) << 8));
                v = static_cast<float>(s) / 32768.0f;
            }
            sess_.buf.push_back(v);
        }
        if (f.flags & remote_mic::kFlagEof) {
            if (f.total != sess_.buf.size()) { failLocked("invalid"); return {}; }
            sess_.state = St::Done;
            cv_.notify_all();
        }
        return {};
    }

    /** A telefonoknak szóló üzenetek (kliens sorszám, szöveg); a híd szála kézbesíti. */
    std::vector<std::pair<uint64_t, std::string>> takeOutbound() {
        std::lock_guard<std::mutex> lk(mu_);
        std::vector<std::pair<uint64_t, std::string>> o;
        o.swap(out_);
        return o;
    }

private:
    enum class St { Preparing, Recording, Stopping, Done, Failed };
    struct Phone {
        uint64_t serial = 0;
        std::string deviceId;
        bool armed = false;
        Clock::time_point armedAt{};
        int sdk = 0;
        bool unprocessedProp = false;
        std::vector<RemoteMicEntry> mics;
    };
    struct Session {
        bool active = false;
        std::string id, micKey, error;
        uint64_t serial = 0;
        uint32_t rate = 0, actualRate = 0;
        double maxSec = 0.0;
        uint64_t maxFrames = 0;
        St state = St::Preparing;
        bool stopSent = false;
        float peak = 0.0f;
        size_t levelFrames = 0;
        std::vector<float> buf;
    };
    std::string lastPlatformReason_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::vector<Phone> phones_;
    std::vector<std::pair<std::string, RemotePathRecord>> paths_;
    Session sess_;
    std::vector<std::pair<uint64_t, std::string>> out_;
    std::string storage_;
    long long clockOffset_ = 0;

    long long nowLocked() const { return remote_mic::nowEpoch() + clockOffset_; }

    MicRef findLocked(const std::string& micKey) const {
        MicRef r;
        for (const auto& p : phones_)
            for (const auto& m : p.mics)
                if (m.micKey == micKey) {
                    r.found = true;
                    r.serial = p.serial;
                    r.armed = p.armed && Clock::now() - p.armedAt < std::chrono::seconds(remote_mic::kArmedValidSec);
                    r.unprocessedProp = p.unprocessedProp;
                    r.mic = m;
                    return r;
                }
        return r;
    }

    RemotePathRecord pathOfLocked(const std::string& micKey) const {
        for (const auto& p : paths_)
            if (p.first == micKey) {
                if (nowLocked() - p.second.date > remote_mic::kPathValidSec || p.second.date > nowLocked() + 86400) break;
                return p.second;
            }
        RemotePathRecord u;
        u.path = "untested";
        return u;
    }

    bool ownsLocked(uint64_t serial, const std::string& sid) const {
        return sess_.active && sess_.serial == serial && !sid.empty() && sid == sess_.id;
    }

    static std::string invalidSession(const std::string& sid) {
        std::string o = "{\"type\":\"remote_mic_done\"";
        if (!sid.empty() && remote_mic::cleanText(sid, remote_mic::kMaxSessionIdLen)) o += ",\"session_id\":" + remote_mic::q(sid);
        return o + ",\"ok\":false,\"error\":\"invalid_session\"}";
    }

    void failLocked(const std::string& e) {
        if (sess_.state == St::Failed || sess_.state == St::Done) return;
        sess_.state = St::Failed;
        sess_.error = e;
        sess_.buf = std::vector<float>();
        cv_.notify_all();
    }

    void endLocked(bool ok, double driftPpm, const std::string& error) {
        if (!sess_.active) return;
        std::ostringstream o;
        o.setf(std::ios::fixed);
        o.precision(2);
        o << "{\"type\":\"remote_mic_done\",\"session_id\":" << remote_mic::q(sess_.id) << ",\"ok\":" << (ok ? "true" : "false");
        if (std::isfinite(driftPpm)) o << ",\"drift_ppm\":" << driftPpm;
        if (!ok && !error.empty()) o << ",\"error\":" << remote_mic::q(error);
        o << '}';
        out_.emplace_back(sess_.serial, o.str());
        if (sess_.state != St::Done && sess_.state != St::Failed) failLocked(error.empty() ? "cancelled" : error);
        sess_ = Session{};   // a felvétel a memóriából is kikerül
        cv_.notify_all();
    }

    /** Az ajánlási sorrend (terv 3.3): igazolt + kalibrált USB/jack, igazolt USB/jack, igazolt beépített (az alsó előbb). */
    static int rankOf(const RemoteMicEntry& m, const RemotePathRecord& r, bool hasCal) {
        if (!pathVerified(r) || !m.platformOk) return -1;
        const bool ext = m.kind == "usb" || m.kind == "usb_adapter" || m.kind == "jack";
        if (ext && hasCal) return 0;
        if (ext) return 1;
        if (m.kind == "builtin") return m.location == "bottom" ? 2 : 3;
        return 4;   // vonalbemenet
    }
    static int firstVerified(const std::vector<std::pair<RemoteMicEntry, bool>>& all, const std::vector<RemotePathRecord>& recs,
                             const std::vector<std::string>& cals) {
        int best = -1, bestRank = 99;
        for (size_t i = 0; i < all.size(); ++i) {
            const int rk = rankOf(all[i].first, recs[i], !cals[i].empty());
            if (rk >= 0 && rk < bestRank) { best = static_cast<int>(i); bestRank = rk; }
        }
        return best;
    }
    /** „Ajánlott mérésre” (terv 3.3): csak igazolt, kalibrált, nem beépített mikrofon; -1: nincs. */
    static int recommendedIndex(const std::vector<std::pair<RemoteMicEntry, bool>>& all, const std::vector<RemotePathRecord>& recs,
                                const std::vector<std::string>& cals) {
        const int i = firstVerified(all, recs, cals);
        if (i < 0) return -1;
        return rankOf(all[static_cast<size_t>(i)].first, recs[static_cast<size_t>(i)], !cals[static_cast<size_t>(i)].empty()) == 0 ? i : -1;
    }

    // ------------------------------------------------------------------ tár
    void loadLocked() {
        paths_.clear();
        if (storage_.empty()) return;
        std::ifstream f(std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(storage_.data()), storage_.size())),
                        std::ios::binary);
        if (!f) return;
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        json v;
        if (!ee_analyzer::json::parse(text, v)) return;
        const json* items = v.get("items");
        if (!items || items->type != ee_analyzer::json::Value::Type::Array) return;
        for (const json& it : items->arr) {
            const std::string key = it.get("mic_key") ? it.get("mic_key")->stringOr("") : "";
            RemotePathRecord r;
            r.path = it.get("path") ? it.get("path")->stringOr("") : "";
            r.reason = it.get("reason") ? it.get("reason")->stringOr("") : "";
            r.date = it.get("date") ? static_cast<long long>(it.get("date")->numberOr(0.0)) : 0;
            r.rate = it.get("rate") ? static_cast<uint32_t>(it.get("rate")->numberOr(0.0)) : 0;
            if (key.rfind("phone:", 0) != 0 || !remote_mic::cleanText(key, remote_mic::kMaxKey)) continue;
            if (r.path != "verified" && r.path != "verified_behavior" && r.path != "blocked") continue;
            if (!remote_mic::cleanText(r.reason, remote_mic::kMaxReasonBytes)) r.reason.clear();
            paths_.emplace_back(key, r);
            if (paths_.size() >= remote_mic::kMaxPathRecords) break;
        }
    }

    /** Atomi írás: ideiglenes fájl, majd átnevezés. Hiba esetén a memóriában marad (a mérés nem függ tőle). */
    void saveLocked() const {
        if (storage_.empty()) return;
        namespace fs = std::filesystem;
        const fs::path p(std::u8string(reinterpret_cast<const char8_t*>(storage_.data()), storage_.size()));
        std::ostringstream o;
        o << "{\"v\":1,\"items\":[";
        for (size_t i = 0; i < paths_.size(); ++i) {
            const auto& r = paths_[i].second;
            o << (i ? "," : "") << "{\"mic_key\":" << remote_mic::q(paths_[i].first) << ",\"path\":" << remote_mic::q(r.path)
              << ",\"reason\":" << remote_mic::q(r.reason) << ",\"date\":" << r.date << ",\"rate\":" << r.rate << '}';
        }
        o << "]}";
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
        fs::path tmp = p;
        tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return;
            const std::string s = o.str();
            f.write(s.data(), static_cast<std::streamsize>(s.size()));
            if (!f) { f.close(); fs::remove(tmp, ec); return; }
        }
        fs::rename(tmp, p, ec);
        if (ec) fs::remove(tmp, ec);
    }
};

/**
 * A telefonos mikrofon felvevője (MicCapture). Egy példány egy munkamenet. A minták a telefon rátáján jönnek vissza
 * (rate()); a 48 kHz-re állítás és az időigazítás a hívó dolga (remote_mic_align.hpp).
 */
class RemoteMicCapture : public MicCapture {
public:
    /** purpose: "measure" | "path_test" (a remote_mic_prepare-ben); discard: a felvétel nem kell (szintpróba). */
    RemoteMicCapture(std::shared_ptr<RemoteMicHub> hub, std::string purpose, bool discard)
        : hub_(std::move(hub)), purpose_(std::move(purpose)), discard_(discard) {}
    ~RemoteMicCapture() override {
        if (started_ && !finished_) hub_->endSession(false, NAN, error_.empty() ? "cancelled" : error_);
    }

    std::vector<InputDevice> listInputs(bool) override { return {}; }

    bool start(const std::string& deviceId, uint32_t, double maxSeconds, std::string& error) override {
        if (!hub_ || started_) { error = "backend"; return false; }
        const std::string key = RemoteMicHub::micKeyOf(deviceId);
        if (key.empty()) { error = error_ = "no_device"; return false; }
        if (!hub_->beginSession(key, maxSeconds, purpose_, error)) { error_ = error; return false; }
        if (!hub_->waitReady(remote_mic::kReadyTimeoutMs, rate_, error)) {
            if (error == "platform") platformReason_ = hub_->platformReason();
            error_ = error;
            finished_ = true;   // a waitReady lezárta a munkamenetet
            started_ = true;
            return false;
        }
        started_ = true;
        return true;
    }

    std::vector<float> stop() override {
        if (!started_ || finished_ || stopped_) return {};
        stopped_ = true;
        hub_->requestStop(discard_);
        if (discard_) return {};
        std::vector<float> out;
        uint32_t r = 0;
        if (!hub_->waitEof(remote_mic::kEofTimeoutMs, out, r, error_)) {
            if (error_ == "platform") platformReason_ = hub_->platformReason();
            return {};
        }
        rate_ = r;
        return out;
    }

    bool running() const override { return started_ && !finished_ && !stopped_ && hub_->recording(); }
    float takePeak() override { return hub_->takePeak(); }
    size_t recordedFrames() const override { return hub_->levelFrames(); }

    /** A telefon tényleges rátája (a remote_mic_ready actual_rate-je). */
    uint32_t rate() const { return rate_; }
    /** A stop() hibája ("timeout", "overrun", "too_large", "invalid", "gone", "platform"); üres: rendben. */
    const std::string& error() const { return error_; }
    /** A 0x04 keret (vagy a ready platform hibája) szöveges oka. */
    const std::string& platformReason() const { return platformReason_; }

    /** A munkamenet lezárása: remote_mic_done a telefonnak (a kiértékelés után, az óraeltéréssel). */
    void finish(bool ok, double driftPpm, const std::string& error) {
        if (!started_ || finished_) return;
        finished_ = true;
        hub_->endSession(ok, driftPpm, error);
    }

    /** Megszakítás (leállítás, lejátszási hiba): remote_mic_stop eldobással, majd remote_mic_done ok:false. */
    void abort(const std::string& error) {
        if (!started_ || finished_) return;
        hub_->requestStop(true);
        finish(false, NAN, error);
    }

private:
    std::shared_ptr<RemoteMicHub> hub_;
    std::string purpose_;
    bool discard_ = false;
    bool started_ = false, stopped_ = false, finished_ = false;
    uint32_t rate_ = 0;
    std::string error_, platformReason_;
};

} // namespace aqulify::room
