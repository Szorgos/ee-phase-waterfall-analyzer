#pragma once
/**
 * @file measurement_archive.hpp
 * @brief Mérések tára (M1): korábbi szobamérések megőrzése, listázása, megnyitása, átnevezése, törlése és
 *        összevető görbéje.
 *
 * Szerkezet: `<beállítások>/measurements/archive/<azonosító>/`
 *  - `session.json` + `p<id>-<csatorna>.ir`: a meglévő MeasurementStore formátuma (változatlan);
 *  - `meta.json`: `{"v":1,"id":"...","name":"...","saved_at":<unix_s>,"auto":<bool>}`.
 *
 * Írás közbeni leállás elleni védelem: új bejegyzés `.tmp-<id>` ideiglenes mappába íródik, a végén lemezre ürítve és
 * mappaátnevezéssel véglegesítve; a félbemaradt `.tmp*` mappákat a következő indulás törli. Sérült vagy újabb
 * formátumú bejegyzés a listában `"broken":true` jelzéssel látszik, a többit nem zavarja, és magától nem törlődik.
 *
 * Határok: legfeljebb 200 bejegyzés, összesen 1 GB, és legalább 100 MB szabad hely mindig maradjon. Ha betelt, régi
 * mérés magától soha nem törlődik (`ARCHIVE_FULL` / `LOW_SPACE`).
 *
 * Adatvédelem: a naplóba csak hibakód és darabszám kerül; név, mikrofon, útvonal és mért érték soha.
 */
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "../durable_file.hpp"
#include "../mini_json.hpp"
#include "../sha256.hpp"
#include "measurement_manager.hpp"
#include "measurement_store.hpp"
#include "room_acoustics.hpp"
#include "smoothing.hpp"

namespace aqulify::room {

/** A mérések tárának hibakódjai (`measurement_archive_error.error`). */
enum class ArchiveError {
    None,
    Unauthorized,
    NotFound,
    BadParams,
    Busy,
    ArchiveFull,
    LowSpace,
    Broken,
    NewerVersion,
    NoPoints,
    Failed
};

inline const char* archiveErrorName(ArchiveError e) {
    switch (e) {
        case ArchiveError::Unauthorized: return "UNAUTHORIZED";
        case ArchiveError::NotFound: return "NOT_FOUND";
        case ArchiveError::BadParams: return "BAD_PARAMS";
        case ArchiveError::Busy: return "BUSY";
        case ArchiveError::ArchiveFull: return "ARCHIVE_FULL";
        case ArchiveError::LowSpace: return "LOW_SPACE";
        case ArchiveError::Broken: return "BROKEN";
        case ArchiveError::NewerVersion: return "NEWER_VERSION";
        case ArchiveError::NoPoints: return "NO_POINTS";
        case ArchiveError::Failed: return "FAILED";
        default: return "";
    }
}

struct ArchiveOptions {
    size_t maxEntries = 200;
    uint64_t maxTotalBytes = 1024ull * 1024ull * 1024ull;   // 1 GB
    uint64_t minFreeBytes = 100ull << 20;                   // 100 MB
    std::string app;
    // Teszt-illesztések
    durable::FaultHook fault;   // durable_file lépései + "dir_rename"
    std::function<uint64_t(const std::filesystem::path&)> freeBytes;
    std::function<int64_t()> nowSec;
};

/** Egy bejegyzés összefoglalója a listához (`measurement_archive.items`). */
struct ArchiveEntry {
    std::string id;
    std::string name;
    bool isAuto = false;
    int64_t measuredAt = 0;
    int64_t savedAt = 0;
    size_t points = 0;
    size_t verifyPoints = 0;
    std::string channels;
    std::string outputName;
    std::string micName;
    bool cal = false;
    uint64_t bytes = 0;
    bool broken = false;
    bool newerVersion = false;
    std::string fingerprint;   // belső: a duplikátumok elkerüléséhez
};

namespace archive_detail {

namespace fs = std::filesystem;
using ee_analyzer::json::Value;

constexpr int kMetaVersion = 1;
constexpr size_t kMaxIdLen = 32;
constexpr size_t kMaxNameBytes = 80;
constexpr size_t kMaxMetaBytes = 16u << 10;

inline std::string utf8FromPath(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

/** Csak [0-9a-z-], 1..32 karakter: soha nem tartalmazhat elválasztót, pontot vagy rejtett előtagot. */
inline bool isValidArchiveId(const std::string& id) {
    if (id.empty() || id.size() > kMaxIdLen) return false;
    for (unsigned char c : id) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-';
        if (!ok) return false;
    }
    return true;
}

/** Legfeljebb 80 bájt érvényes UTF-8, vezérlőkarakter nélkül (az üres név érvényes). */
inline bool isValidArchiveName(const std::string& name) {
    return meas_store_detail::cleanText(name, kMaxNameBytes).size() == name.size();
}

inline int64_t defaultNowSec() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

inline std::string formatUtcPrefix(int64_t sec) {
    const std::time_t tt = static_cast<std::time_t>(sec);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

inline std::string metaJson(const std::string& id, const std::string& name, int64_t savedAt, bool isAuto) {
    using namespace meas_store_detail;
    std::string o = "{";
    field(o, "v", kMetaVersion);
    field(o, "id", id);
    field(o, "name", name);
    field(o, "saved_at", static_cast<long long>(savedAt));
    field(o, "auto", isAuto);
    o += "}\n";
    return o;
}

enum class MetaParse { Ok, Broken, Newer };

inline MetaParse parseMeta(const std::string& text, const std::string& expectedId,
                           std::string& name, int64_t& savedAt, bool& isAuto) {
    using namespace meas_store_detail;
    Value v;
    ee_analyzer::json::Parser p(text);
    int ver = 0;
    if (!p.parse(v) || v.type != Value::Type::Object || !getInt(v, "v", 1, 1e9, ver)) return MetaParse::Broken;
    if (ver > kMetaVersion) return MetaParse::Newer;
    std::string id;
    long long sa = 0;
    if (!getStr(v, "id", kMaxIdLen, id) || id != expectedId || !isValidArchiveId(id) ||
        !getStr(v, "name", kMaxNameBytes, name) || !getInt(v, "saved_at", 0, 1e12, sa) ||
        !getBool(v, "auto", isAuto))
        return MetaParse::Broken;
    savedAt = static_cast<int64_t>(sa);
    return MetaParse::Ok;
}

/** Reguláris fájlok összmérete egy mappában (nem rekurzív, szimbolikus linket nem követ). */
inline uint64_t dirFilesBytes(const fs::path& dir) {
    uint64_t total = 0;
    std::error_code ec;
    fs::directory_iterator it(dir, ec), end;
    while (!ec && it != end) {
        std::error_code sec;
        if (it->is_regular_file(sec) && !sec) {
            const auto sz = it->file_size(sec);
            if (!sec) total += static_cast<uint64_t>(sz);
        }
        it.increment(ec);
    }
    return total;
}

inline std::string irHeaderBytes(size_t samples) {
    const uint32_t w[3] = { meas_store_detail::kIrVersion, static_cast<uint32_t>(samples), 0u };
    std::string h = "AQIR";
    h.append(reinterpret_cast<const char*>(w), sizeof(w));
    return h;
}

inline std::string irSha256(const std::vector<float>& ir) {
    ee_analyzer::Sha256 s;
    const std::string h = irHeaderBytes(ir.size());
    s.update(h.data(), h.size());
    s.update(ir.data(), ir.size() * 4);
    return s.hexDigest();
}

/**
 * Determinisztikus tartalmi ujjlenyomat egy MeasState-ről (programverziótól független): a duplikátumok elkerüléséhez.
 * Ha egy StoredIr memóriabeli vektora üres, az irShas térképből veszi az SHA-256-ját (ha a lemezen már ott van).
 */
inline std::string stateFingerprint(const MeasState& st, const std::map<std::string, std::string>& irShas = {}) {
    using namespace meas_store_detail;
    ee_analyzer::Sha256 h;
    auto feed = [&](const std::string& s) {
        h.update(s.data(), s.size());
        const char sep = '\n';
        h.update(&sep, 1);
    };
    if (st.hasCfg) feed(configJson(st.cfg));
    feed(auxJson(st.aux));
    for (const auto& vs : st.history) feed(verifySetJson(vs));
    auto feedList = [&](const char* tag, const std::vector<StoredPoint>& list) {
        feed(tag);
        std::vector<const StoredPoint*> sorted;
        sorted.reserve(list.size());
        for (const auto& p : list) sorted.push_back(&p);
        std::sort(sorted.begin(), sorted.end(), [](const StoredPoint* a, const StoredPoint* b) { return a->id < b->id; });
        for (const StoredPoint* p : sorted) {
            std::string irList;
            for (const StoredIr& ir : p->irs) {
                const std::string name = irFileName(p->id, ir.channel);
                IrFile f;
                if (!ir.ir.empty()) {
                    f.samples = ir.ir.size();
                    f.sha = irSha256(ir.ir);
                } else if (const auto it = irShas.find(name); it != irShas.end()) {
                    f.sha = it->second;
                } else {
                    continue;
                }
                irList += (irList.empty() ? "" : ",") + irJson(name, f, ir);
            }
            feed(pointJson(*p, irList));
        }
    };
    feedList("P", st.points);
    feedList("V", st.verifyPoints);
    return h.hexDigest();
}

/** Előzetes méretbecslés a tárhatár gyors ellenőrzéséhez (IR-ek + becsült JSON). */
inline uint64_t estimateStateBytes(const MeasState& st) {
    uint64_t b = 4096;
    for (const auto* list : { &st.points, &st.verifyPoints }) {
        for (const auto& p : *list) {
            b += 16384;   // görbék + metaadatok becslése
            for (const auto& ir : p.irs) b += meas_store_detail::kIrHeader + ir.ir.size() * 4ull;
        }
    }
    return b;
}

/** Log-frekvenciás lineáris interpoláció dB-ben (a széleken az utolsó érték). */
inline float interpCurveDb(const std::vector<FreqPoint>& c, float f) {
    if (c.empty()) return 0.0f;
    if (f <= c.front().freq) return c.front().magDb;
    if (f >= c.back().freq) return c.back().magDb;
    const auto it = std::lower_bound(c.begin(), c.end(), f, [](const FreqPoint& p, float v) { return p.freq < v; });
    if (it->freq == f) return it->magDb;
    const auto lo = it - 1;
    const double t = (std::log(f) - std::log(lo->freq)) / (std::log(it->freq) - std::log(lo->freq));
    return static_cast<float>(lo->magDb + t * (it->magDb - lo->magDb));
}

/** Összefoglaló kitöltése egy sikeresen beolvasott MeasState-ből. */
inline void fillSummaryFromState(ArchiveEntry& e, const MeasState& st, const std::map<std::string, std::string>& irShas) {
    e.points = st.points.size();
    e.verifyPoints = st.verifyPoints.size();
    e.measuredAt = !st.points.empty() ? st.points.front().meta.measuredAt : 0;
    e.channels = (st.hasCfg && !st.cfg.channel.empty()) ? st.cfg.channel
                                                        : (!st.points.empty() ? st.points.front().channel : std::string());
    e.outputName = !st.points.empty() ? st.points.back().meta.outputName : std::string();
    e.micName.clear();
    e.cal = st.hasCfg && (!st.cfg.calId.empty() || !st.cfg.micCal.empty());
    for (const auto& p : st.points) {
        if (e.micName.empty() && !p.meta.micName.empty()) e.micName = p.meta.micName;
        if (!p.meta.calId.empty()) e.cal = true;
    }
    e.fingerprint = stateFingerprint(st, irShas);
}

/** A hiányzó memóriabeli IR-ek betöltése az aktív tárolóból, hogy az archívumba is kikerüljenek. */
inline MeasState materializeIrs(const MeasState& st, MeasurementStore* activeStore) {
    MeasState copy = st;
    if (!activeStore) return copy;
    for (auto* list : { &copy.points, &copy.verifyPoints }) {
        for (auto& p : *list) {
            for (auto& ir : p.irs) {
                if (ir.ir.empty()) {
                    const std::string fn = meas_store_detail::irFileName(p.id, ir.channel);
                    (void)activeStore->loadIr(fn, ir.ir);
                }
            }
        }
    }
    return copy;
}

} // namespace archive_detail

/**
 * A mérések tára (`<measurementsDir>/archive/`). Nem szálbiztos: a mentőszál birtokolja (vagy tesztben egy szál).
 */
class MeasurementArchive {
public:
    struct SaveResult {
        ArchiveError error = ArchiveError::None;
        std::string id;
        bool deduplicated = false;
        bool crashed = false;
    };

    MeasurementArchive(const std::string& archiveDirUtf8, ArchiveOptions opt = {})
        : dir_(meas_store_detail::pathFromUtf8(archiveDirUtf8)), opt_(std::move(opt)) {}

    const std::filesystem::path& dir() const { return dir_; }
    uint64_t totalBytes() const { return totalBytes_; }
    uint64_t maxBytes() const { return opt_.maxTotalBytes; }
    size_t maxEntries() const { return opt_.maxEntries; }

    /**
     * A tár beolvasása induláskor: a félbemaradt `.tmp*` mappák törlődnek, az érvényes nevű almappák indexelődnek.
     * Sérült vagy újabb formátumú bejegyzés `broken = true` jelzéssel marad a listában, és nem törlődik.
     */
    void scan() {
        using namespace archive_detail;
        entries_.clear();
        totalBytes_ = 0;
        std::error_code ec;
        if (!fs::exists(dir_, ec) || !fs::is_directory(dir_, ec)) return;

        fs::directory_iterator it(dir_, ec), end;
        std::vector<fs::path> tmps;
        std::vector<std::string> ids;
        while (!ec && it != end) {
            const std::u8string u = it->path().filename().u8string();
            const std::string name(reinterpret_cast<const char*>(u.data()), u.size());
            if (name.rfind(".tmp", 0) == 0) {
                tmps.push_back(it->path());
            } else if (isValidArchiveId(name)) {
                std::error_code dec;
                if (it->is_directory(dec) && !dec) ids.push_back(name);
            }
            it.increment(ec);
        }
        for (const auto& t : tmps) {
            std::error_code rec;
            fs::remove_all(t, rec);
        }
        for (const auto& id : ids) {
            ArchiveEntry e = inspectEntry(id);
            totalBytes_ += e.bytes;
            entries_.push_back(std::move(e));
        }
        sortEntries();
    }

    /** A bejegyzések rendezett listája (legfrissebb elöl). */
    const std::vector<ArchiveEntry>& entries() const { return entries_; }

    /** Tartalmi ujjlenyomat alapján keres meglévő, nem sérült bejegyzést; üres, ha nincs. */
    std::string findByFingerprint(const std::string& fp) const {
        if (fp.empty()) return {};
        for (const auto& e : entries_) {
            if (!e.broken && !e.newerVersion && e.fingerprint == fp) return e.id;
        }
        return {};
    }

    /** Létezik-e ilyen azonosítójú (nem sérült) bejegyzés. */
    const ArchiveEntry* find(const std::string& id) const {
        for (const auto& e : entries_) if (e.id == id) return &e;
        return nullptr;
    }

    /** `{"type":"measurement_archive","items":[...],"total_bytes":n,"max_bytes":n,"current_id":"..."|null}` */
    std::string listJson(const std::string& currentId) const {
        using namespace meas_store_detail;
        std::string o = "{\"type\":\"measurement_archive\",\"items\":[";
        for (size_t i = 0; i < entries_.size(); ++i) {
            const ArchiveEntry& e = entries_[i];
            if (i) o += ',';
            o += '{';
            field(o, "id", e.id);
            field(o, "name", e.name);
            field(o, "auto", e.isAuto);
            field(o, "measured_at", static_cast<long long>(e.measuredAt));
            field(o, "saved_at", static_cast<long long>(e.savedAt));
            field(o, "points", static_cast<long long>(e.points));
            field(o, "verify_points", static_cast<long long>(e.verifyPoints));
            field(o, "channels", e.channels);
            field(o, "output_name", e.outputName);
            field(o, "mic_name", e.micName);
            field(o, "cal", e.cal);
            field(o, "bytes", static_cast<long long>(e.bytes));
            field(o, "broken", e.broken);
            o += '}';
        }
        o += ']';
        field(o, "total_bytes", static_cast<long long>(totalBytes_));
        field(o, "max_bytes", static_cast<long long>(opt_.maxTotalBytes));
        key(o, "current_id");
        if (currentId.empty()) o += "null";
        else str(o, currentId);
        o += '}';
        return o;
    }

    /** `{"type":"measurement_archive_error","op":"...","id":"...","error":"..."}` */
    static std::string errorJson(const char* op, const std::string& id, ArchiveError err) {
        using namespace meas_store_detail;
        std::string o = "{\"type\":\"measurement_archive_error\"";
        field(o, "op", std::string(op ? op : ""));
        field(o, "id", id);
        field(o, "error", std::string(archiveErrorName(err)));
        o += '}';
        return o;
    }

    /**
     * Mentés a tárba. Ha a tartalom azonos egy meglévő bejegyzéssel, nem dupláz: legfeljebb a nevét / auto jelzőjét
     * frissíti (ha felhasználói mentés). Új bejegyzés ideiglenes mappába íródik, majd átnevezéssel véglegesül.
     */
    SaveResult save(const MeasState& st, const std::string& name, bool isAuto, MeasurementStore* activeStore = nullptr) {
        using namespace archive_detail;
        SaveResult res;
        if (st.points.empty()) { res.error = ArchiveError::NoPoints; return res; }
        if (!isValidArchiveName(name)) { res.error = ArchiveError::BadParams; return res; }

        const MeasState mat = materializeIrs(st, activeStore);
        const std::string fp = stateFingerprint(mat);
        if (const std::string existingId = findByFingerprint(fp); !existingId.empty()) {
            res.id = existingId;
            res.deduplicated = true;
            // Felhasználói mentésnél az automatikus bejegyzést véglegesítjük és (ha adott nevet) elnevezzük
            if (!isAuto) {
                for (auto& e : entries_) {
                    if (e.id != existingId) continue;
                    const std::string newName = name.empty() ? e.name : name;
                    if (e.isAuto || newName != e.name) {
                        const int64_t ts = nowSec();
                        const std::string mj = metaJson(e.id, newName, ts, false);
                        const fs::path entryDir = dir_ / e.id;
                        const durable::Status w = durable::writeFile(entryDir / "meta.json", mj.data(), mj.size(), opt_.fault);
                        if (w == durable::Status::Crashed) { res.error = ArchiveError::Failed; res.crashed = true; return res; }
                        if (w != durable::Status::Ok) { res.error = ArchiveError::Failed; logErr("save", res.error); return res; }
                        durable::syncDir(entryDir);
                        const uint64_t oldB = e.bytes;
                        e.name = newName;
                        e.isAuto = false;
                        e.savedAt = ts;
                        e.bytes = dirFilesBytes(entryDir);
                        totalBytes_ = totalBytes_ - oldB + e.bytes;
                        sortEntries();
                    }
                    break;
                }
            }
            return res;
        }

        // Határok ellenőrzése új bejegyzés előtt
        if (freeBytes() < opt_.minFreeBytes) {
            res.error = ArchiveError::LowSpace;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }
        if (entries_.size() >= opt_.maxEntries) {
            res.error = ArchiveError::ArchiveFull;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }
        const uint64_t est = estimateStateBytes(mat);
        if (totalBytes_ + est > opt_.maxTotalBytes) {
            res.error = ArchiveError::ArchiveFull;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }
        if (!prepareArchiveDir()) {
            res.error = ArchiveError::Failed;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }

        const int64_t ts = nowSec();
        const std::string id = generateId(ts);
        const fs::path tmpDir = dir_ / (".tmp-" + id);
        const fs::path finalDir = dir_ / id;
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir, ec);
        if (ec || !fs::is_directory(tmpDir, ec)) {
            res.error = ArchiveError::Failed;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }
#ifndef _WIN32
        fs::permissions(tmpDir, fs::perms::owner_all, ec);
#endif

        MeasStoreOptions sopt = storeOptions();
        MeasurementStore tmpStore(utf8FromPath(tmpDir), sopt);
        const MeasurementStore::SaveResult sr = tmpStore.save(mat);
        if (sr.crashed) { res.error = ArchiveError::Failed; res.crashed = true; return res; }
        if (sr.state != SaveState::Saved) {
            fs::remove_all(tmpDir, ec);
            if (sr.state == SaveState::Full) res.error = ArchiveError::ArchiveFull;
            else if (freeBytes() < opt_.minFreeBytes) res.error = ArchiveError::LowSpace;
            else res.error = ArchiveError::Failed;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }

        const std::string mj = metaJson(id, name, ts, isAuto);
        const durable::Status mw = durable::writeFile(tmpDir / "meta.json", mj.data(), mj.size(), opt_.fault);
        if (mw == durable::Status::Crashed) { res.error = ArchiveError::Failed; res.crashed = true; return res; }
        if (mw != durable::Status::Ok) {
            fs::remove_all(tmpDir, ec);
            res.error = ArchiveError::Failed;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }

        const uint64_t actualBytes = dirFilesBytes(tmpDir);
        if (totalBytes_ + actualBytes > opt_.maxTotalBytes) {
            fs::remove_all(tmpDir, ec);
            res.error = ArchiveError::ArchiveFull;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }

        durable::syncDir(tmpDir);
        if (opt_.fault) {
            const durable::Status ds = opt_.fault("dir_rename", finalDir);
            if (ds == durable::Status::Crashed) { res.error = ArchiveError::Failed; res.crashed = true; return res; }
            if (ds != durable::Status::Ok) {
                fs::remove_all(tmpDir, ec);
                res.error = ArchiveError::Failed;
                logErr(isAuto ? "auto_save" : "save", res.error);
                return res;
            }
        }
        fs::rename(tmpDir, finalDir, ec);
        if (ec) {
            fs::remove_all(tmpDir, ec);
            res.error = ArchiveError::Failed;
            logErr(isAuto ? "auto_save" : "save", res.error);
            return res;
        }
        durable::syncDir(dir_);

        ArchiveEntry entry;
        entry.id = id;
        entry.name = name;
        entry.isAuto = isAuto;
        entry.savedAt = ts;
        entry.bytes = actualBytes;
        fillSummaryFromState(entry, mat, tmpStore.irShaMap());
        totalBytes_ += entry.bytes;
        entries_.push_back(std::move(entry));
        sortEntries();

        res.id = id;
        res.error = ArchiveError::None;
        return res;
    }

    /**
     * Meglévő, megnyitott bejegyzés tartalmának frissítése (új pont / törölt pont esetén).
     */
    SaveResult update(const std::string& id, const MeasState& st, MeasurementStore* activeStore = nullptr) {
        using namespace archive_detail;
        SaveResult res;
        res.id = id;
        if (!isValidArchiveId(id)) { res.error = ArchiveError::BadParams; return res; }
        if (st.points.empty()) { res.error = ArchiveError::NoPoints; return res; }

        ArchiveEntry* target = findMut(id);
        if (!target) { res.error = ArchiveError::NotFound; return res; }
        if (target->newerVersion) { res.error = ArchiveError::NewerVersion; return res; }
        if (target->broken) { res.error = ArchiveError::Broken; return res; }

        const MeasState mat = materializeIrs(st, activeStore);
        const std::string fp = stateFingerprint(mat);
        if (fp == target->fingerprint) return res;   // nincs változás

        if (freeBytes() < opt_.minFreeBytes) {
            res.error = ArchiveError::LowSpace;
            logErr("update", res.error);
            return res;
        }
        const uint64_t est = estimateStateBytes(mat);
        const uint64_t withoutOld = totalBytes_ >= target->bytes ? totalBytes_ - target->bytes : 0;
        if (withoutOld + est > opt_.maxTotalBytes) {
            res.error = ArchiveError::ArchiveFull;
            logErr("update", res.error);
            return res;
        }

        const fs::path entryDir = dir_ / id;
        MeasurementStore entryStore(utf8FromPath(entryDir), storeOptions());
        MeasState prev;
        (void)entryStore.loadReadOnly(prev);
        const MeasurementStore::SaveResult sr = entryStore.save(mat);
        if (sr.crashed) { res.error = ArchiveError::Failed; res.crashed = true; return res; }
        if (sr.state != SaveState::Saved) {
            res.error = sr.state == SaveState::Full ? ArchiveError::ArchiveFull : ArchiveError::Failed;
            logErr("update", res.error);
            return res;
        }

        const int64_t ts = nowSec();
        const std::string mj = metaJson(target->id, target->name, ts, target->isAuto);
        const durable::Status mw = durable::writeFile(entryDir / "meta.json", mj.data(), mj.size(), opt_.fault);
        if (mw == durable::Status::Crashed) { res.error = ArchiveError::Failed; res.crashed = true; return res; }
        if (mw != durable::Status::Ok) {
            res.error = ArchiveError::Failed;
            logErr("update", res.error);
            return res;
        }
        durable::syncDir(entryDir);

        const uint64_t newBytes = dirFilesBytes(entryDir);
        totalBytes_ = withoutOld + newBytes;
        target->bytes = newBytes;
        target->savedAt = ts;
        fillSummaryFromState(*target, mat, entryStore.irShaMap());
        sortEntries();
        return res;
    }

    /**
     * Bejegyzés teljes betöltése (pontok, ellenőrző pontok, körök, beállítás, és az összes IR a lemezről).
     */
    bool open(const std::string& id, MeasState& out, ArchiveError& err) const {
        using namespace archive_detail;
        out = MeasState{};
        err = ArchiveError::None;
        if (!isValidArchiveId(id)) { err = ArchiveError::BadParams; return false; }
        const ArchiveEntry* e = find(id);
        if (!e) { err = ArchiveError::NotFound; return false; }
        if (e->newerVersion) { err = ArchiveError::NewerVersion; return false; }
        if (e->broken) { err = ArchiveError::Broken; return false; }

        const fs::path entryDir = dir_ / id;
        MeasurementStore store(utf8FromPath(entryDir), storeOptions());
        const SaveState st = store.loadReadOnly(out);
        if (st == SaveState::NewerVersion) { err = ArchiveError::NewerVersion; return false; }
        if (st != SaveState::Saved || out.points.empty()) { err = ArchiveError::Broken; return false; }

        // Az összes hivatkozott impulzusválasz betöltése; sérült IR esetén a pont a görbéjével megmarad
        size_t badIrs = 0;
        for (auto* list : { &out.points, &out.verifyPoints }) {
            for (auto& p : *list) {
                for (auto it = p.irs.begin(); it != p.irs.end();) {
                    const std::string fn = meas_store_detail::irFileName(p.id, it->channel);
                    if (store.loadIr(fn, it->ir)) {
                        ++it;
                    } else {
                        ++badIrs;
                        it = p.irs.erase(it);
                    }
                }
            }
        }
        if (badIrs > 0) std::cerr << "[Mérések tára] Nem olvasható impulzusválasz megnyitáskor: " << badIrs << " db.\n";
        return true;
    }

    /** Bejegyzés átnevezése (csak a meta.json cserélődik). */
    bool rename(const std::string& id, const std::string& name, ArchiveError& err) {
        using namespace archive_detail;
        err = ArchiveError::None;
        if (!isValidArchiveId(id) || !isValidArchiveName(name)) { err = ArchiveError::BadParams; return false; }
        ArchiveEntry* e = findMut(id);
        if (!e) { err = ArchiveError::NotFound; return false; }
        if (e->newerVersion) { err = ArchiveError::NewerVersion; return false; }
        if (e->broken) { err = ArchiveError::Broken; return false; }

        const fs::path entryDir = dir_ / id;
        const std::string mj = metaJson(e->id, name, e->savedAt, e->isAuto);
        const durable::Status w = durable::writeFile(entryDir / "meta.json", mj.data(), mj.size(), opt_.fault);
        if (w != durable::Status::Ok) { err = ArchiveError::Failed; logErr("rename", err); return false; }
        durable::syncDir(entryDir);
        const uint64_t oldB = e->bytes;
        e->name = name;
        e->bytes = dirFilesBytes(entryDir);
        totalBytes_ = (totalBytes_ >= oldB ? totalBytes_ - oldB : 0) + e->bytes;
        return true;
    }

    /** Bejegyzés végleges törlése a tárból (sérült és újabb formátumú bejegyzés is törölhető). */
    bool remove(const std::string& id, ArchiveError& err) {
        using namespace archive_detail;
        err = ArchiveError::None;
        if (!isValidArchiveId(id)) { err = ArchiveError::BadParams; return false; }
        auto it = std::find_if(entries_.begin(), entries_.end(), [&](const ArchiveEntry& e) { return e.id == id; });
        if (it == entries_.end()) { err = ArchiveError::NotFound; return false; }

        const fs::path entryDir = dir_ / id;
        std::error_code ec;
        fs::remove_all(entryDir, ec);
        if (ec && fs::exists(entryDir, ec)) {
            err = ArchiveError::Failed;
            logErr("delete", err);
            return false;
        }
        durable::syncDir(dir_);
        totalBytes_ = totalBytes_ >= it->bytes ? totalBytes_ - it->bytes : 0;
        entries_.erase(it);
        return true;
    }

    /**
     * Összevető görbe (megnyitás nélkül): 20 Hz–20 kHz, 1/24 oktávos rács, 1/6 oktávos simítás, a pontok átlaga,
     * a 300 Hz – 3 kHz sáv 0 dB-re igazítva, csatornánként, mint a `measurement_result` görbéje: így két mérés a
     * hangerőtől függetlenül összevethető. Ha van impulzusválasz, a 6 oktávsáv T20 átlaga is belekerül (`decay`).
     */
    bool curveJson(const std::string& id, const std::string& req, std::string& outJson, ArchiveError& err) const {
        using namespace archive_detail;
        outJson.clear();
        err = ArchiveError::None;
        if (!isValidArchiveId(id)) { err = ArchiveError::BadParams; return false; }
        const ArchiveEntry* e = find(id);
        if (!e) { err = ArchiveError::NotFound; return false; }
        if (e->newerVersion) { err = ArchiveError::NewerVersion; return false; }
        if (e->broken) { err = ArchiveError::Broken; return false; }

        const fs::path entryDir = dir_ / id;
        MeasurementStore store(utf8FromPath(entryDir), storeOptions());
        MeasState st;
        const SaveState ss = store.loadReadOnly(st);
        if (ss == SaveState::NewerVersion) { err = ArchiveError::NewerVersion; return false; }
        if (ss != SaveState::Saved || st.points.empty()) { err = ArchiveError::Broken; return false; }

        std::vector<std::vector<FreqPoint>> smAll, smL, smR;
        smAll.reserve(st.points.size());
        for (const auto& p : st.points) {
            smAll.push_back(smoothSpectrum(p.rawResponse, 6));
            if (!p.rawLeft.empty() && !p.rawRight.empty()) {
                smL.push_back(smoothSpectrum(p.rawLeft, 6));
                smR.push_back(smoothSpectrum(p.rawRight, 6));
            }
        }
        const auto leveled = [](const std::vector<std::vector<FreqPoint>>& curves) {
            std::vector<FreqPoint> a = powerAveragePositions(curves);
            const float ref = midbandMeanDb(a);
            for (auto& p : a) p.magDb -= ref;
            return a;
        };
        const bool hasLr = smL.size() == st.points.size() && smR.size() == st.points.size();
        const std::vector<FreqPoint> leftCurve = hasLr ? leveled(smL) : std::vector<FreqPoint>();
        const std::vector<FreqPoint> rightCurve = hasLr ? leveled(smR) : std::vector<FreqPoint>();
        const std::vector<FreqPoint> avgCurve = hasLr ? powerAveragePositions({ leftCurve, rightCurve }) : leveled(smAll);

        // 20 Hz – 20 kHz, 1/24 oktávos rács
        std::vector<float> grid;
        grid.reserve(240);
        for (int k = 0;; ++k) {
            const double f = 20.0 * std::pow(2.0, static_cast<double>(k) / 24.0);
            if (f > 20000.001) break;
            grid.push_back(static_cast<float>(f));
        }

        // Lecsengés (T20, 6 oktávsáv) az impulzusválaszokból, ha van legalább egy betölthető IR
        static constexpr std::array<int, 6> kBands = { 125, 250, 500, 1000, 2000, 4000 };
        std::array<double, 6> tSum{};
        std::array<int, 6> tCnt{};
        bool anyIr = false;
        for (const auto& p : st.points) {
            for (const auto& s : p.irs) {
                std::vector<float> ir;
                const std::string fn = meas_store_detail::irFileName(p.id, s.channel);
                if (!store.loadIr(fn, ir)) continue;
                anyIr = true;
                const AcousticsResult ac = computeAcoustics(ir, s.peak, meas_store_detail::kIrRate, false);
                if (!ac.ok) continue;
                for (size_t bi = 0; bi < kBands.size(); ++bi) {
                    for (const auto& ba : ac.bands) {
                        if (std::fabs(ba.nominal - static_cast<double>(kBands[bi])) < 1.0) {
                            if (ba.t20.status == "ok" && std::isfinite(ba.t20.sec)) {
                                tSum[bi] += ba.t20.sec;
                                ++tCnt[bi];
                            }
                            break;
                        }
                    }
                }
            }
        }

        std::ostringstream o;
        o.setf(std::ios::fixed);
        o.precision(2);
        o << "{\"type\":\"measurement_archive_curve\",\"id\":";
        {
            std::string tmp;
            meas_store_detail::str(tmp, id);
            o << tmp;
        }
        o << ",\"req\":";
        {
            std::string tmp;
            meas_store_detail::str(tmp, req);
            o << tmp;
        }
        o << ",\"freq\":[";
        for (size_t i = 0; i < grid.size(); ++i) o << (i ? "," : "") << grid[i];
        o << ']';
        if (hasLr) {
            o << ",\"left_db\":[";
            for (size_t i = 0; i < grid.size(); ++i) o << (i ? "," : "") << interpCurveDb(leftCurve, grid[i]);
            o << "],\"right_db\":[";
            for (size_t i = 0; i < grid.size(); ++i) o << (i ? "," : "") << interpCurveDb(rightCurve, grid[i]);
            o << ']';
        } else {
            o << ",\"left_db\":null,\"right_db\":null";
        }
        o << ",\"avg_db\":[";
        for (size_t i = 0; i < grid.size(); ++i) o << (i ? "," : "") << interpCurveDb(avgCurve, grid[i]);
        o << ']';
        if (anyIr) {
            o.precision(3);
            o << ",\"decay\":{\"bands_hz\":[125,250,500,1000,2000,4000],\"t_s\":[";
            for (size_t i = 0; i < kBands.size(); ++i) {
                if (i) o << ',';
                if (tCnt[i] > 0) o << (tSum[i] / static_cast<double>(tCnt[i]));
                else o << "null";
            }
            o << "]}";
        }
        o << '}';
        outJson = o.str();
        return true;
    }

private:
    std::filesystem::path dir_;
    ArchiveOptions opt_;
    std::vector<ArchiveEntry> entries_;
    uint64_t totalBytes_ = 0;

    int64_t nowSec() const { return opt_.nowSec ? opt_.nowSec() : archive_detail::defaultNowSec(); }

    uint64_t freeBytes() const {
        if (opt_.freeBytes) return opt_.freeBytes(dir_);
        std::error_code ec;
        std::filesystem::path probe = dir_;
        while (!probe.empty() && !std::filesystem::exists(probe, ec)) probe = probe.parent_path();
        if (probe.empty()) return UINT64_MAX;
        const auto s = std::filesystem::space(probe, ec);
        return ec ? UINT64_MAX : static_cast<uint64_t>(s.available);
    }

    bool prepareArchiveDir() const {
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
        if (!std::filesystem::is_directory(dir_, ec)) return false;
#ifndef _WIN32
        std::filesystem::permissions(dir_, std::filesystem::perms::owner_all, ec);
#endif
        return true;
    }

    MeasStoreOptions storeOptions() const {
        MeasStoreOptions sopt;
        sopt.app = opt_.app;
        sopt.minFreeBytes = opt_.minFreeBytes;
        sopt.fault = opt_.fault;
        sopt.freeBytes = opt_.freeBytes;
        return sopt;
    }

    void logErr(const char* op, ArchiveError err) const {
        std::cerr << "[Mérések tára] Hiba (op: " << (op ? op : "") << ", kód: " << archiveErrorName(err)
                  << ", bejegyzések: " << entries_.size() << ").\n";
    }

    ArchiveEntry* findMut(const std::string& id) {
        for (auto& e : entries_) if (e.id == id) return &e;
        return nullptr;
    }

    void sortEntries() {
        std::sort(entries_.begin(), entries_.end(), [](const ArchiveEntry& a, const ArchiveEntry& b) {
            if (a.savedAt != b.savedAt) return a.savedAt > b.savedAt;
            return a.id > b.id;
        });
    }

    std::string generateId(int64_t ts) const {
        const std::string prefix = archive_detail::formatUtcPrefix(ts);
        std::random_device rd;
        std::mt19937 rng(rd());
        std::uniform_int_distribution<uint32_t> dist(0, 0xFFFFu);
        std::error_code ec;
        for (int attempt = 0; attempt < 256; ++attempt) {
            char suffix[8];
            std::snprintf(suffix, sizeof(suffix), "%04x", dist(rng));
            const std::string cand = prefix + "-" + suffix;
            if (!find(cand) && !std::filesystem::exists(dir_ / cand, ec)) return cand;
        }
        for (int i = 1; i < 10000; ++i) {
            const std::string cand = prefix + "-" + std::to_string(i);
            if (!find(cand) && !std::filesystem::exists(dir_ / cand, ec)) return cand;
        }
        return prefix + "-0000";
    }

    ArchiveEntry inspectEntry(const std::string& id) const {
        using namespace archive_detail;
        ArchiveEntry e;
        e.id = id;
        const fs::path entryDir = dir_ / id;
        e.bytes = dirFilesBytes(entryDir);

        std::string metaText;
        if (!meas_store_detail::readText(entryDir / "meta.json", kMaxMetaBytes, metaText)) {
            e.broken = true;
            return e;
        }
        const MetaParse mp = parseMeta(metaText, id, e.name, e.savedAt, e.isAuto);
        if (mp == MetaParse::Newer) {
            e.broken = true;
            e.newerVersion = true;
            return e;
        }
        if (mp != MetaParse::Ok) {
            e.broken = true;
            return e;
        }

        MeasurementStore store(utf8FromPath(entryDir), storeOptions());
        MeasState st;
        const SaveState ss = store.loadReadOnly(st);
        if (ss == SaveState::NewerVersion) {
            e.broken = true;
            e.newerVersion = true;
            return e;
        }
        if (ss != SaveState::Saved || st.points.empty()) {
            e.broken = true;
            return e;
        }
        fillSummaryFromState(e, st, store.irShaMap());
        return e;
    }
};

} // namespace aqulify::room
