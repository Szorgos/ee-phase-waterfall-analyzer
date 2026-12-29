#pragma once
/**
 * @file measurement_store.hpp
 * @brief N8: a szobamérések megőrzése lemezen (tár) és a mentőszál.
 *
 * Tár: `<beállítások>/measurements/`
 *  - `session.json`: a lista – ez dönti el, mi számít érvényes adatnak (pontok, ellenőrző pontok és körök, a mérés
 *    beállítása a mikrofon-kalibrációval, az impulzusválaszok fájlneve, hossza és SHA-256-ja);
 *  - `p<azonosító>-<csatorna>.ir`: egy impulzusválasz: 16 bájtos fejléc ("AQIR", verzió, mintaszám, 0), utána 32 bites
 *    lebegőpontos minták, little-endian.
 *
 * Írás közbeni leállás elleni sorrend: előbb az új .ir fájlok (az azonosító soha nem ismétlődik, ezért meglévő fájl nem
 * íródik felül), utána a session.json cseréje (durable_file.hpp), végül a már nem hivatkozott fájlok törlése. Így
 * bárhol szakad meg, a régi vagy az új állapot ép; legfeljebb árva fájl marad, azt a következő indulás eltakarítja.
 *
 * Hibás session.json: `session.json.bad` néven megmarad (egy példány), a tár üresen indul. Újabb formátumú (visszaléptetett
 * program): `session-newer.json` néven félreteszi, és a benne megnevezett .ir fájlokat nem törli. Hiányzó vagy sérült
 * .ir: a pont és a görbéje megmarad, impulzusválasz nélkül.
 *
 * Határok: 100 pont, 64 MB, a session.json legfeljebb 8 MB, 100 MB szabad hely. Ami nem fér bele, a memóriában él tovább
 * (SaveState::Full / Failed); magától mérés nem törlődik.
 *
 * Szálak: a fájlműveletek a mentőszálon futnak (MeasurementPersister), a session.json beolvasása a híd indulásakor, az
 * első kliens előtt a hívó szálán. Az audio-callback ezekhez nem nyúl.
 *
 * Adatvédelem: a naplóba csak hibakód és darabszám kerül; mikrofonnév, fájlnév, útvonal és mért érték soha (a
 * hibajelentés a napló végét viszi magával).
 */
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "../durable_file.hpp"
#include "../mini_json.hpp"
#include "../sha256.hpp"
#include "measurement_manager.hpp"
#include "stored_point.hpp"

namespace aqulify::room {

static_assert(std::endian::native == std::endian::little, "az .ir fájl little-endian: más gépen átalakítás kellene");

/** A mérés teljes megőrzött állapota. */
struct MeasState {
    std::vector<StoredPoint> points, verifyPoints;
    std::vector<VerifySet> history;
    MeasAux aux;
    MeasureConfig cfg;
    bool hasCfg = false;
    int nextPointId = 1;
};

/** A mentés állapota (measurement_result "save_state"). */
enum class SaveState { None, Saved, Failed, Full, NewerVersion, Corrupt };

inline const char* saveStateName(SaveState s) {
    switch (s) {
        case SaveState::Saved: return "saved";
        case SaveState::Failed: return "failed";
        case SaveState::Full: return "full";
        case SaveState::NewerVersion: return "newer_version";
        case SaveState::Corrupt: return "corrupt";
        default: return "";
    }
}

struct MeasStoreOptions {
    size_t maxPoints = 100;                                   // a két pontlista együtt
    uint64_t maxTotalBytes = 64ull << 20;                     // a .ir fájlok és a session.json együtt
    size_t maxJsonBytes = 8u << 20;
    size_t maxIrSamples = 8u * 48000u;
    uint64_t minFreeBytes = 100ull << 20;
    int tuneDelayMs = 2000;                                   // a célgörbe és a simítás változásai ennyi időre összevonva
    std::string app;                                          // programverzió
    // Teszt-illesztések
    durable::FaultHook fault;                                 // a durable_file lépései; törlésnél "remove", IR olvasásakor "read"
    std::function<uint64_t(const std::filesystem::path&)> freeBytes;
};

namespace meas_store_detail {

namespace fs = std::filesystem;
using ee_analyzer::json::Value;

constexpr int kFormatVersion = 1;
constexpr uint32_t kIrVersion = 1;
constexpr size_t kIrHeader = 16;
constexpr uint32_t kIrRate = 48000;
constexpr size_t kMaxCurvePoints = 20000;
constexpr int kMaxPointId = 1000000000;
constexpr size_t kMaxNoiseLines = 200;   // az állandó zajok listája pontonként

inline fs::path pathFromUtf8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

/** Szöveg a tárba: érvényes UTF-8, vezérlőkarakter nélkül, legfeljebb maxBytes; különben üres. */
inline std::string cleanText(const std::string& s, size_t maxBytes) {
    if (s.size() > maxBytes) return {};
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c == 0x7f) return {};
        const size_t n = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
        if (n == 0 || i + n > s.size()) return {};
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return {};
        i += n;
    }
    return s;
}

inline std::string irFileName(int id, const std::string& channel) { return "p" + std::to_string(id) + "-" + channel + ".ir"; }

/** Csak a saját nevek: p<1..kMaxPointId>-<left|right|mono>.ir (vezető nulla nélkül). A 0: nem ilyen név. */
inline int irFileId(const std::string& name) {
    if (name.size() < 2 || name[0] != 'p') return 0;
    size_t i = 1;
    long long id = 0;
    while (i < name.size() && name[i] >= '0' && name[i] <= '9' && i < 11) id = id * 10 + (name[i++] - '0');
    if (id < 1 || id > kMaxPointId) return 0;
    for (const char* ch : { "left", "right", "mono" })
        if (name == irFileName(static_cast<int>(id), ch)) return static_cast<int>(id);
    return 0;
}

// ---------------------------------------------------------------- írás

inline void str(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
        else if (c < 0x20 || c == 0x7f) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
        else o += static_cast<char>(c);
    }
    o += '"';
}
/** 9, ill. 17 értékes jegy: visszaolvasva bitre ugyanaz. Nem véges érték: null (NaN lesz belőle). */
inline void num(std::string& o, float v) {
    if (!std::isfinite(v)) { o += "null"; return; }
    char b[32];
    std::snprintf(b, sizeof(b), "%.9g", static_cast<double>(v));
    o += b;
}
inline void num(std::string& o, double v) {
    if (!std::isfinite(v)) { o += "null"; return; }
    char b[40];
    std::snprintf(b, sizeof(b), "%.17g", v);
    o += b;
}
inline void num(std::string& o, long long v) { o += std::to_string(v); }
inline void num(std::string& o, int v) { o += std::to_string(v); }
inline void num(std::string& o, bool v) { o += v ? "true" : "false"; }
inline void key(std::string& o, const char* k) {
    if (!o.empty() && o.back() != '{' && o.back() != '[') o += ',';
    o += '"';
    o += k;
    o += "\":";
}
template <class T> void field(std::string& o, const char* k, const T& v) { key(o, k); num(o, v); }
inline void field(std::string& o, const char* k, const std::string& v) { key(o, k); str(o, v); }

inline void curve(std::string& o, const char* k, const std::vector<FreqPoint>& c) {
    if (c.empty()) return;
    key(o, k);
    o += "{\"f\":[";
    for (size_t i = 0; i < c.size(); ++i) { if (i) o += ','; num(o, c[i].freq); }
    o += "],\"db\":[";
    for (size_t i = 0; i < c.size(); ++i) { if (i) o += ','; num(o, c[i].magDb); }
    o += ']';
    const bool phase = std::any_of(c.begin(), c.end(), [](const FreqPoint& p) { return p.phaseDeg != 0.0f || std::signbit(p.phaseDeg); });
    if (phase) {
        o += ",\"ph\":[";
        for (size_t i = 0; i < c.size(); ++i) { if (i) o += ','; num(o, c[i].phaseDeg); }
        o += ']';
    }
    o += '}';
}

inline void bands(std::string& o, const char* k, const std::vector<ee_analyzer::EqBandPod>& bs) {
    key(o, k);
    o += '[';
    for (size_t i = 0; i < bs.size(); ++i) {
        const auto& [type, mode, slope, freq, gainDb, q, width, reserved] = bs[i];
        if (i) o += ',';
        o += '[';
        for (int v : { type, mode, slope }) { num(o, v); o += ','; }
        for (float v : { freq, gainDb, q, width }) { num(o, v); o += ','; }
        num(o, static_cast<int>(reserved));
        o += ']';
    }
    o += ']';
}

inline void chainEq(std::string& o, const char* k, const ChainEq& c) {
    const auto& [eqOn, split, bs, bsR] = c;
    key(o, k);
    o += '{';
    field(o, "eq_on", eqOn);
    field(o, "split", split);
    bands(o, "bands", bs);
    bands(o, "bands_r", bsR);
    o += '}';
}

inline std::string configJson(const MeasureConfig& c) {
    // Nem mentődik, mert nem a mérésé, hanem a program mostani alapértéke vagy a futó mérés pillanatnyi adata:
    // xoverBand, levelDb, startFreq, endFreq, maxBoostDb, maxCutDb, maxBands, eqLimits, noiseRms, humRms, remoteMic*
    const auto& [channel, xoverBand, levelDb, durationSec, startFreq, endFreq, smoothingFraction, maxBoostDb, maxCutDb, maxBands,
                 targetType, targetBassDb, targetTrebleDb, targetKneeHz, customTargetParams, eqLimits, micCal, calId, calFile,
                 calAngle, noiseRms, humRms, keepIr, tailSec, remoteMic, remoteMicDriftPpm, remoteMicPath, removeHum] = c;
    std::string o = "{";
    field(o, "channel", cleanText(channel, 32));
    field(o, "duration", durationSec);
    field(o, "tail_sec", tailSec);
    field(o, "keep_ir", keepIr);
    field(o, "remove_hum", removeHum);
    field(o, "smoothing", smoothingFraction);
    field(o, "target", cleanText(targetType, 64));
    field(o, "target_custom", customTargetParams);
    field(o, "target_bass_db", targetBassDb);
    field(o, "target_treble_db", targetTrebleDb);
    field(o, "target_knee_hz", targetKneeHz);
    field(o, "cal_id", cleanText(calId, 128));
    field(o, "cal_file", cleanText(calFile, 400));
    field(o, "cal_angle", calAngle);
    curve(o, "cal", micCal);
    return o + "}";
}

inline std::string auxJson(const MeasAux& a) {
    const auto& [raw, hum] = a;
    const auto& [state, hrRequest, hrRawInit, reported, fx] = raw;
    const auto& [fxState, eqApo, vendorApos] = fx;
    const auto& [hz, effectDb, removed, rejected] = hum;
    std::string o = "{";
    field(o, "raw_state", static_cast<int>(state));
    field(o, "raw_hr_request", static_cast<int>(hrRequest));
    field(o, "raw_hr_init", static_cast<int>(hrRawInit));
    field(o, "raw_reported", static_cast<int>(reported));
    field(o, "fx", static_cast<int>(fxState));
    field(o, "fx_eq_apo", eqApo);
    field(o, "fx_vendor_apos", vendorApos);
    field(o, "hum_hz", hz);
    field(o, "hum_effect_db", effectDb);
    field(o, "hum_removed", removed);
    field(o, "hum_rejected", rejected);
    return o + "}";
}

inline std::string verifySetJson(const VerifySet& s) {
    // A pts, ptsL, ptsR (helyenkénti görbék) nem mentődik: betöltés után csak a teljes körök vethetők össze (K23)
    const auto& [chain, hasChain, raw, rawL, rawR, pts, ptsL, ptsR] = s;
    std::string o = "{";
    if (hasChain) chainEq(o, "chain", chain);
    curve(o, "raw", raw);
    curve(o, "raw_l", rawL);
    curve(o, "raw_r", rawR);
    return o + "}";
}

/** Egy .ir fájl adatai a listában. */
struct IrFile { size_t samples = 0; std::string sha; };

inline std::string irJson(const std::string& file, const IrFile& f, const StoredIr& s) {
    const auto& [channel, ir, peak, sweepSec, pre] = s;
    std::string o = "{";
    field(o, "channel", channel);
    field(o, "file", file);
    field(o, "samples", static_cast<long long>(f.samples));
    field(o, "peak", peak);
    field(o, "pre", static_cast<long long>(pre));
    field(o, "sweep_sec", sweepSec);
    field(o, "sha256", f.sha);
    return o + "}";
}

/**
 * A mérőjel előtti csend elemzése. A frekvenciái a pont "raw" görbéjéi, ezért csak az értékek íródnak. A sigmaDb és a
 * reason nem mentődik (senki nem olvassa vissza); az inIr a zengéslista számításakor dől el.
 */
inline void noiseJson(std::string& o, const NoiseProfile& n) {
    const auto& [ok, reason, c, sigmaDb, windowMs, segments, resolutionHz, trustLowHz, uncertain, lines, linesChecked, floorHz,
                 floorPow] = n;
    (void)ok; (void)reason; (void)sigmaDb; (void)floorHz;
    key(o, "noise");
    o += '{';
    field(o, "window_ms", windowMs);
    field(o, "segments", segments);
    field(o, "resolution_hz", resolutionHz);
    field(o, "trust_low_hz", trustLowHz);
    field(o, "uncertain", uncertain);
    field(o, "lines_checked", linesChecked);
    key(o, "db");
    o += '[';
    for (size_t i = 0; i < c.size(); ++i) { if (i) o += ','; num(o, c[i].magDb); }
    o += ']';
    key(o, "floor");
    o += '[';
    for (size_t i = 0; i < floorPow.size(); ++i) { if (i) o += ','; num(o, static_cast<float>(floorPow[i])); }
    o += ']';
    key(o, "lines");
    o += '[';
    for (size_t i = 0; i < std::min(lines.size(), kMaxNoiseLines); ++i) {
        const auto& [hz, hzErr, lineDb, irAmp, mainsHz, harmonic, before, after, inIr, lineUncertain] = lines[i];
        (void)inIr;
        if (i) o += ',';
        o += '[';
        for (double v : { hz, hzErr, lineDb, irAmp }) { num(o, v); o += ','; }
        for (int v : { mainsHz, harmonic, static_cast<int>(before), static_cast<int>(after) }) { num(o, v); o += ','; }
        num(o, lineUncertain ? 1 : 0);
        o += ']';
    }
    o += "]}";
}

/** Egy pont; az irList a kész "irs" tömb tartalma (a fájlokat a tár ismeri). */
inline std::string pointJson(const StoredPoint& p, const std::string& irList) {
    const auto& [id, channel, rawResponse, rawLeft, rawRight, snrDb, peakLevelDbfs, lr, lrBass, irs, hasIr, chainPreampDb, chain, hasChain,
                 meta, added, phoneMic, hum, humBands, noise] = p;
    (void)phoneMic;   // K30: betöltéskor a mic_id-ből (isPhoneMicId)
    const auto& [lrValid, lrDelayMs, lrPolarityDiffers] = lr;
    const auto& [bassValid, bassJNormal, bassJInverted, bassLevel] = lrBass;
    const auto& [measuredAt, micId, micName, calId, outputName, algo, restored] = meta;
    std::string o = "{";
    field(o, "id", id);
    field(o, "channel", cleanText(channel, 32));
    curve(o, "raw", rawResponse);
    curve(o, "raw_l", rawLeft);
    curve(o, "raw_r", rawRight);
    field(o, "snr_db", snrDb);
    field(o, "peak_db", peakLevelDbfs);
    if (lrValid) {
        field(o, "lr_delay_ms", lrDelayMs);
        field(o, "lr_polarity_differs", lrPolarityDiffers);
    }
    if (bassValid) {
        field(o, "lr_bass_j_normal", bassJNormal);
        field(o, "lr_bass_j_inverted", bassJInverted);
        field(o, "lr_polarity_level", std::string(lrPolarityLevelName(bassLevel)));
    }
    field(o, "chain_preamp_db", chainPreampDb);
    if (hasChain) chainEq(o, "chain", chain);
    field(o, "measured_at", measuredAt);
    field(o, "mic_id", cleanText(micId, 400));
    field(o, "mic_name", cleanText(micName, 400));
    field(o, "cal_id", cleanText(calId, 128));
    field(o, "output_name", cleanText(outputName, 400));
    field(o, "algo", algo);
    if (added) field(o, "added", true);   // az első pontnál nincs: egypontos mérés fájlja bitre a régi. A régi program átugorja.
    if (hum.hz != 0) {   // csak brummos pontnál: nélküle a fájl bitre a régi. A régi program a mezőt átugorja.
        const auto& [hz, effectDb, removed, rejected] = hum;
        key(o, "hum");
        o += '{';
        field(o, "hz", hz);
        field(o, "effect_db", effectDb);
        field(o, "removed", removed);
        field(o, "rejected", rejected);
        key(o, "bands");
        o += '[';
        for (const auto& [lo, hi, line] : humBands) {
            if (o.back() != '[') o += ',';
            o += '[';
            num(o, lo); o += ',';
            num(o, hi); o += ',';
            num(o, line);
            o += ']';
        }
        o += "]}";
    }
    // Csak ha van zajelemzés (keepIr mérés): nélküle a fájl bitre a régi. A régi program a mezőt átugorja.
    if (noise.ok && noise.curve.size() == rawResponse.size() && noise.floorPow.size() == rawResponse.size()) noiseJson(o, noise);
    if (!irList.empty()) {
        key(o, "irs");
        o += '[' + irList + ']';
    }
    return o + "}";
}

// ---------------------------------------------------------------- olvasás: minden érték ellenőrzött

inline bool getNum(const Value& o, const char* k, double lo, double hi, double& out) {
    const Value* v = o.get(k);
    if (!v || v->type != Value::Type::Number || !std::isfinite(v->num) || v->num < lo || v->num > hi) return false;
    out = v->num;
    return true;
}
inline bool getFloat(const Value& o, const char* k, double lo, double hi, float& out) {
    double d;
    if (!getNum(o, k, lo, hi, d)) return false;
    out = static_cast<float>(d);
    return true;
}
/** Szám, vagy null (nem ismert: NaN). */
template <class T> bool getNumOrNan(const Value& o, const char* k, double lo, double hi, T& out) {
    const Value* v = o.get(k);
    if (v && v->type == Value::Type::Null) { out = static_cast<T>(NAN); return true; }
    double d;
    if (!getNum(o, k, lo, hi, d)) return false;
    out = static_cast<T>(d);
    return true;
}
template <class T> bool getInt(const Value& o, const char* k, double lo, double hi, T& out) {
    double d;
    if (!getNum(o, k, lo, hi, d) || d != std::floor(d)) return false;
    out = static_cast<T>(d);
    return true;
}
inline bool getBool(const Value& o, const char* k, bool& out) {
    const Value* v = o.get(k);
    if (!v || v->type != Value::Type::Bool) return false;
    out = v->b;
    return true;
}
inline bool getStr(const Value& o, const char* k, size_t maxBytes, std::string& out) {
    const Value* v = o.get(k);
    if (!v || v->type != Value::Type::String) return false;
    out = cleanText(v->str, maxBytes);
    return out.size() == v->str.size();
}

/** Hiányzó görbe: üres (érvényes). */
inline bool getCurve(const Value& o, const char* k, std::vector<FreqPoint>& out) {
    out.clear();
    const Value* c = o.get(k);
    if (!c) return true;
    const Value* f = c->get("f");
    const Value* d = c->get("db");
    const Value* ph = c->get("ph");
    auto arr = [](const Value* v) { return v && v->type == Value::Type::Array; };
    if (!arr(f) || !arr(d) || (ph && !arr(ph))) return false;
    const size_t n = f->arr.size();
    if (n == 0 || n > kMaxCurvePoints || d->arr.size() != n || (ph && ph->arr.size() != n)) return false;
    auto val = [](const Value& v, float& x) {
        if (v.type == Value::Type::Null) { x = NAN; return true; }
        if (v.type != Value::Type::Number || !std::isfinite(v.num) || std::fabs(v.num) > 1e9) return false;
        x = static_cast<float>(v.num);
        return true;
    };
    out.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (!val(f->arr[i], out[i].freq) || !(out[i].freq > 0.0f) || !val(d->arr[i], out[i].magDb)) return false;
        if (ph && !val(ph->arr[i], out[i].phaseDeg)) return false;
    }
    return true;
}

inline bool getBands(const Value& o, const char* k, std::vector<ee_analyzer::EqBandPod>& out) {
    const Value* a = o.get(k);
    if (!a || a->type != Value::Type::Array || a->arr.size() > ee_analyzer::kMaxEqBands) return false;
    for (const Value& b : a->arr) {
        if (b.type != Value::Type::Array || b.arr.size() != 8) return false;
        for (const Value& v : b.arr)
            if (v.type != Value::Type::Number || !std::isfinite(v.num) || std::fabs(v.num) > 1e6) return false;
        ee_analyzer::EqBandPod p;
        p.type = static_cast<int32_t>(b.arr[0].num);
        p.mode = static_cast<int32_t>(b.arr[1].num);
        p.slope = static_cast<int32_t>(b.arr[2].num);
        p.freq = static_cast<float>(b.arr[3].num);
        p.gainDb = static_cast<float>(b.arr[4].num);
        p.q = static_cast<float>(b.arr[5].num);
        p.width = static_cast<float>(b.arr[6].num);
        p.reserved = static_cast<int32_t>(b.arr[7].num);
        out.push_back(p);
    }
    return true;
}

inline bool getChain(const Value& o, const char* k, ChainEq& c, bool& has) {
    const Value* v = o.get(k);
    has = v != nullptr;
    if (!v) return true;
    return getBool(*v, "eq_on", c.eqOn) && getBool(*v, "split", c.split) && getBands(*v, "bands", c.bands) &&
           getBands(*v, "bands_r", c.bandsR);
}

inline bool readConfig(const Value& v, MeasureConfig& c) {
    return v.type == Value::Type::Object && getStr(v, "channel", 32, c.channel) && getFloat(v, "duration", 0.1, 60.0, c.durationSec) &&
           getFloat(v, "tail_sec", 0.0, 10.0, c.tailSec) && getBool(v, "keep_ir", c.keepIr) && getBool(v, "remove_hum", c.removeHum) &&
           getInt(v, "smoothing", -1, 96, c.smoothingFraction) && getStr(v, "target", 64, c.targetType) &&
           getBool(v, "target_custom", c.customTargetParams) && getFloat(v, "target_bass_db", -60, 60, c.targetBassDb) &&
           getFloat(v, "target_treble_db", -60, 60, c.targetTrebleDb) && getFloat(v, "target_knee_hz", 1, 20000, c.targetKneeHz) &&
           getStr(v, "cal_id", 128, c.calId) && getStr(v, "cal_file", 400, c.calFile) && getInt(v, "cal_angle", -1, 360, c.calAngle) &&
           getCurve(v, "cal", c.micCal);
}

inline bool readAux(const Value& v, MeasAux& a) {
    int state, reported, fx;
    const bool ok = v.type == Value::Type::Object && getInt(v, "raw_state", 0, 3, state) &&
                    getInt(v, "raw_hr_request", INT32_MIN, INT32_MAX, a.raw.hrRequest) &&
                    getInt(v, "raw_hr_init", INT32_MIN, INT32_MAX, a.raw.hrRawInit) && getInt(v, "raw_reported", 0, 2, reported) &&
                    getInt(v, "fx", 0, 2, fx) && getBool(v, "fx_eq_apo", a.raw.fx.eqApo) &&
                    getInt(v, "fx_vendor_apos", 0, 1000, a.raw.fx.vendorApos) && getInt(v, "hum_hz", 0, 1000, a.hum.hz) &&
                    getNumOrNan(v, "hum_effect_db", -1e6, 1e6, a.hum.effectDb) && getBool(v, "hum_removed", a.hum.removed) &&
                    getBool(v, "hum_rejected", a.hum.rejected);
    if (!ok) return false;
    a.raw.state = static_cast<MicRawState>(state);
    a.raw.reported = static_cast<RawReported>(reported);
    a.raw.fx.fx = static_cast<MicFx>(fx);
    return true;
}

/** Az lrPolarityLevelName fordítottja; ismeretlen név: hibás adat. */
inline bool polarityLevelOf(const std::string& name, LrPolarityLevel& out) {
    for (LrPolarityLevel l : { LrPolarityLevel::None, LrPolarityLevel::BassOnly, LrPolarityLevel::BroadbandOnly, LrPolarityLevel::Both })
        if (name == lrPolarityLevelName(l)) { out = l; return true; }
    return false;
}

/** Egy pont brummja; hiányzó mező (brumm nélküli pont vagy régi mentés): érvényes, hz = 0. */
inline bool readPointHum(const Value& v, StoredPoint& p) {
    const Value* h = v.get("hum");
    if (!h) return true;
    if (h->type != Value::Type::Object || !getInt(*h, "hz", 1, 1000, p.hum.hz) || !getNumOrNan(*h, "effect_db", -1e6, 1e6, p.hum.effectDb) ||
        !getBool(*h, "removed", p.hum.removed) || !getBool(*h, "rejected", p.hum.rejected))
        return false;
    const Value* bs = h->get("bands");
    if (!bs || bs->type != Value::Type::Array || bs->arr.size() > 64) return false;
    for (const Value& b : bs->arr) {
        if (b.type != Value::Type::Array || b.arr.size() != 3) return false;
        for (const Value& x : b.arr)
            if (x.type != Value::Type::Number || !std::isfinite(x.num) || x.num <= 0.0 || x.num > 1e5) return false;
        if (b.arr[1].num < b.arr[0].num) return false;
        p.humBands.push_back({ static_cast<float>(b.arr[0].num), static_cast<float>(b.arr[1].num), static_cast<float>(b.arr[2].num) });
    }
    return true;
}

/**
 * A csend elemzése. Hiányzó mező (régi mentés, vagy keepIr nélküli mérés): ok = false. A hibás is kimarad: a pont a
 * görbéjével zajgörbe nélkül is ép, a mérés nem veszhet el miatta.
 */
inline NoiseProfile readNoise(const Value& v, const std::vector<FreqPoint>& raw) {
    const Value* o = v.get("noise");
    if (!o || o->type != Value::Type::Object) return {};
    NoiseProfile n;
    const Value* db = o->get("db");
    const Value* fl = o->get("floor");
    const Value* ls = o->get("lines");
    auto arr = [](const Value* a) { return a && a->type == Value::Type::Array; };
    if (!getNum(*o, "window_ms", 1.0, 1e5, n.windowMs) || !getInt(*o, "segments", 1, 1e6, n.segments) ||
        !getNum(*o, "resolution_hz", 0.0, 1e5, n.resolutionHz) || !getNum(*o, "trust_low_hz", 0.0, 1e5, n.trustLowHz) ||
        !getBool(*o, "uncertain", n.uncertain) || !getBool(*o, "lines_checked", n.linesChecked) || !arr(db) || !arr(fl) || !arr(ls) ||
        db->arr.size() != raw.size() || fl->arr.size() != raw.size() || ls->arr.size() > kMaxNoiseLines)
        return {};
    auto number = [](const Value& x, double lo, double hi) {
        return x.type == Value::Type::Number && std::isfinite(x.num) && x.num >= lo && x.num <= hi;
    };
    for (size_t i = 0; i < raw.size(); ++i) {
        if (!number(db->arr[i], -1e4, 1e4) || !number(fl->arr[i], 0.0, 1e30)) return {};
        n.curve.push_back({ raw[i].freq, static_cast<float>(db->arr[i].num), 0.0f });
        n.floorHz.push_back(raw[i].freq);
        n.floorPow.push_back(static_cast<float>(fl->arr[i].num));
    }
    for (const Value& l : ls->arr) {
        static constexpr double kHi[9] = { 1e5, 1e5, 1e4, 1e30, 60, 1e4, 2, 2, 1 };
        if (l.type != Value::Type::Array || l.arr.size() != 9) return {};
        for (size_t i = 0; i < 9; ++i)
            if (!number(l.arr[i], 0.0, kHi[i]) || (i >= 4 && l.arr[i].num != std::floor(l.arr[i].num))) return {};
        SteadyNoise s;
        s.hz = l.arr[0].num;
        s.hzErr = l.arr[1].num;
        s.lineDb = l.arr[2].num;
        s.irAmp = l.arr[3].num;
        s.mainsHz = static_cast<int>(l.arr[4].num);
        s.harmonic = static_cast<int>(l.arr[5].num);
        s.before = static_cast<Seen>(static_cast<int>(l.arr[6].num));
        s.after = static_cast<Seen>(static_cast<int>(l.arr[7].num));
        s.uncertain = l.arr[8].num != 0.0;
        n.lines.push_back(s);
    }
    n.ok = true;
    return n;
}

inline bool readPoint(const Value& v, StoredPoint& p) {
    if (v.type != Value::Type::Object || !getInt(v, "id", 1, kMaxPointId, p.id) || !getStr(v, "channel", 32, p.channel) ||
        !getCurve(v, "raw", p.rawResponse) || p.rawResponse.empty() || !getCurve(v, "raw_l", p.rawLeft) ||
        !getCurve(v, "raw_r", p.rawRight) || !getNumOrNan(v, "snr_db", -1e6, 1e6, p.snrDb) ||
        !getNumOrNan(v, "peak_db", -1e6, 1e6, p.peakLevelDbfs) || !getNumOrNan(v, "chain_preamp_db", -1e6, 1e6, p.chainPreampDb) ||
        !getChain(v, "chain", p.chain, p.hasChain))
        return false;
    if (v.get("lr_delay_ms")) {
        if (!getNumOrNan(v, "lr_delay_ms", -1e6, 1e6, p.lr.delayMs) || !getBool(v, "lr_polarity_differs", p.lr.polarityDiffers)) return false;
        p.lr.valid = true;
    }
    if (v.get("lr_bass_j_normal")) {
        std::string level;
        if (!getNum(v, "lr_bass_j_normal", 0.0, 1.0, p.lrBass.jNormal) ||
            !getNum(v, "lr_bass_j_inverted", 0.0, 1.0, p.lrBass.jInverted) || !getStr(v, "lr_polarity_level", 32, level) ||
            !polarityLevelOf(level, p.lrBass.level))
            return false;
        p.lrBass.valid = true;
    }
    p.meta.restored = true;
    if (!getInt(v, "measured_at", 0, 1e12, p.meta.measuredAt) || !getStr(v, "mic_id", 400, p.meta.micId) ||
        !getStr(v, "mic_name", 400, p.meta.micName) || !getStr(v, "cal_id", 128, p.meta.calId) ||
        !getStr(v, "output_name", 400, p.meta.outputName) || !getInt(v, "algo", 0, 1e6, p.meta.algo) || !readPointHum(v, p))
        return false;
    if (v.get("added") && !getBool(v, "added", p.added)) return false;
    p.phoneMic = isPhoneMicId(p.meta.micId);
    p.noise = readNoise(v, p.rawResponse);
    return true;
}

inline bool readVerifySet(const Value& v, VerifySet& s) {
    return v.type == Value::Type::Object && getChain(v, "chain", s.chain, s.hasChain) && getCurve(v, "raw", s.raw) &&
           !s.raw.empty() && getCurve(v, "raw_l", s.rawL) && getCurve(v, "raw_r", s.rawR);
}

inline bool readText(const fs::path& p, uint64_t maxBytes, std::string& out) {
    std::error_code ec;
    const auto sz = fs::file_size(p, ec);
    if (ec || sz > maxBytes) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.resize(static_cast<size_t>(sz));
    f.read(out.data(), static_cast<std::streamsize>(out.size()));
    return f.gcount() == static_cast<std::streamsize>(out.size());
}

} // namespace meas_store_detail

/** A lemezes tár. Nem szálbiztos: a mentőszálé (a betöltés előtte, a hívó szálán fut). */
class MeasurementStore {
public:
    struct SaveResult { SaveState state = SaveState::None; bool crashed = false; };

    MeasurementStore(const std::string& dirUtf8, MeasStoreOptions opt)
        : dir_(meas_store_detail::pathFromUtf8(dirUtf8)), opt_(std::move(opt)) {}

    bool isSaved(const std::string& irFile) const { return irs_.count(irFile) != 0; }
    std::set<std::string> savedIrs() const {
        std::set<std::string> s;
        for (const auto& [name, f] : irs_) s.insert(name);
        return s;
    }

    /**
     * A session.json beolvasása. A pontok impulzusválaszai adat nélkül (üres ir) kerülnek az out-ba; a loadIr tölti be őket.
     * None: nincs mentett mérés; Saved: beolvasva; Corrupt / NewerVersion: félretéve, az out üres. Az out.nextPointId a
     * mappában lévő fájlnevek azonosítóinál is nagyobb, így félretett mérés fájlja sem íródhat felül.
     */
    SaveState load(MeasState& out) { return loadImpl(out, true); }

    /**
     * Csak olvasó beolvasás (pl. a mérések tárához): hibás vagy újabb formátumnál nem nevez át és nem módosít semmit
     * a mappában, és nem tiltja le a tárat.
     */
    SaveState loadReadOnly(MeasState& out) { return loadImpl(out, false); }

    const std::filesystem::path& dir() const { return dir_; }
    const std::string& lastJsonSha() const { return lastJson_; }
    std::map<std::string, std::string> irShaMap() const {
        std::map<std::string, std::string> m;
        for (const auto& [name, f] : irs_) m[name] = f.sha;
        return m;
    }

    /** Egy impulzusválasz a lemezről; false: hiányzik vagy sérült (a listából is kikerül). */
    bool loadIr(const std::string& name, std::vector<float>& out) {
        using namespace meas_store_detail;
        const auto it = irs_.find(name);
        if (it == irs_.end()) return false;
        const size_t n = it->second.samples;
        if (opt_.fault) (void)opt_.fault("read", dir_ / name);
        std::string b;
        bool ok = readText(dir_ / name, kIrHeader + n * 4, b) && b.size() == kIrHeader + n * 4 &&
                  b.compare(0, kIrHeader, irHeader(n)) == 0 && ee_analyzer::Sha256::hex(b.data(), b.size()) == it->second.sha;
        if (ok) {
            out.resize(n);
            std::memcpy(out.data(), b.data() + kIrHeader, n * 4);
            ok = std::all_of(out.begin(), out.end(), [](float v) { return std::isfinite(v); });
        }
        if (!ok) {
            out.clear();
            irs_.erase(it);
        }
        return ok;
    }

    /**
     * Mentés. Az adat nélküli (üres ir) impulzusválasz a már lemezen lévő fájlra hivatkozik. Üres állapotnál (minden mérés
     * törölve) a sérült, félretett lista is törlődik.
     */
    SaveResult save(const MeasState& st) {
        using namespace meas_store_detail;
        if (blocked_) return { SaveState::Failed, false };
        const bool empty = st.points.empty();
        std::error_code ec;
        if (empty && !fs::exists(dir_ / "session.json", ec) && irs_.empty()) {
            fs::remove(dir_ / "session.json.bad", ec);
            return { SaveState::Saved, false };
        }
        if (!prepareDir()) return failed("dir", st);

        // Az új impulzusválaszok ellenőrzőösszege és a pontok kiválasztása a határokig, a régebbiek elsőbbségével
        struct Sel { const StoredPoint* p; bool verify; std::string json; };
        std::vector<Sel> all;
        for (const auto& p : st.points) all.push_back({ &p, false, {} });
        if (!empty) for (const auto& p : st.verifyPoints) all.push_back({ &p, true, {} });
        std::sort(all.begin(), all.end(), [](const Sel& a, const Sel& b) { return a.p->id < b.p->id; });

        std::string head = "{\"v\":" + std::to_string(kFormatVersion) + ",\"kind\":\"room\"";
        field(head, "app", cleanText(opt_.app, 64));
        field(head, "algo", kMeasureAlgo);
        field(head, "rate", static_cast<int>(kIrRate));
        field(head, "next_point_id", st.nextPointId);
        if (!empty) {
            if (st.hasCfg) { key(head, "config"); head += configJson(st.cfg); }
            key(head, "aux");
            head += auxJson(st.aux);
            key(head, "verify_history");
            head += '[';
            for (size_t i = 0; i < st.history.size(); ++i) head += (i ? "," : "") + verifySetJson(st.history[i]);
            head += ']';
        }
        if (head.size() + 64 > opt_.maxJsonBytes) return { SaveState::Full, false };

        std::map<std::string, IrFile> next;                       // a listában megnevezett fájlok
        std::vector<std::pair<std::string, const StoredIr*>> fresh;   // ezek közül a most kiírandók
        std::set<std::string> known;                              // a memóriában élő pontok fájljai: nem törölhetők
        uint64_t jsonBytes = head.size() + 64, irBytes = 0, freshBytes = 0;
        size_t count = 0;
        bool full = false;
        for (Sel& s : all) {
            std::string list;
            std::map<std::string, IrFile> mine;
            std::vector<std::pair<std::string, const StoredIr*>> mineFresh;
            uint64_t bytes = 0, newBytes = 0;
            bool fits = count < opt_.maxPoints;
            for (const StoredIr& ir : s.p->irs) {
                const std::string name = irFileName(s.p->id, ir.channel);
                if (irFileId(name) == 0) continue;
                known.insert(name);
                IrFile f;
                if (const auto it = irs_.find(name); it != irs_.end()) f = it->second;
                else if (ir.ir.empty()) continue;                 // sem a memóriában, sem a lemezen: nincs mit hivatkozni
                else {
                    if (ir.ir.size() > opt_.maxIrSamples) { fits = false; break; }
                    f.samples = ir.ir.size();
                    newBytes += kIrHeader + f.samples * 4;
                }
                bytes += kIrHeader + f.samples * 4;
                if (f.sha.empty()) {
                    f.sha = irSha(ir.ir);
                    mineFresh.emplace_back(name, &ir);
                }
                list += (list.empty() ? "" : ",") + irJson(name, f, ir);
                mine[name] = f;
            }
            if (fits) {
                s.json = pointJson(*s.p, list);
                fits = jsonBytes + s.json.size() + 1 <= opt_.maxJsonBytes && irBytes + bytes + jsonBytes + s.json.size() + 1 <= opt_.maxTotalBytes;
            }
            if (!fits) {
                s.json.clear();
                full = true;
                continue;
            }
            ++count;
            jsonBytes += s.json.size() + 1;
            irBytes += bytes;
            freshBytes += newBytes;
            next.merge(mine);
            fresh.insert(fresh.end(), mineFresh.begin(), mineFresh.end());
        }

        std::string json = head;
        for (const bool verify : { false, true }) {
            key(json, verify ? "verify_points" : "points");
            json += '[';
            bool first = true;
            for (const Sel& s : all) {
                if (s.verify != verify || s.json.empty()) continue;
                if (!first) json += ',';
                first = false;
                json += s.json;
            }
            json += ']';
        }
        json += "}\n";

        // Kevés szabad helynél új adat nem íródik; a törlés (új impulzusválasz nélkül) ilyenkor is mehet
        if (freshBytes > 0 && freeBytes() < opt_.minFreeBytes) return failed("low_space", st);

        for (const auto& [name, ir] : fresh) {
            std::string b = irHeader(ir->ir.size());
            b.append(reinterpret_cast<const char*>(ir->ir.data()), ir->ir.size() * 4);
            const durable::Status w = durable::writeFile(dir_ / name, b.data(), b.size(), opt_.fault);
            if (w == durable::Status::Crashed) return { SaveState::Failed, true };
            if (w != durable::Status::Ok) return failed("ir", st);
            irs_[name] = next[name];
        }
        const std::string sum = ee_analyzer::Sha256::hex(json.data(), json.size());
        if (sum != lastJson_) {
            if (!fresh.empty()) durable::syncDir(dir_);
            durable::Status w = durable::writeFile(dir_ / "session.json", json.data(), json.size(), opt_.fault);
            if (w == durable::Status::Crashed) return { SaveState::Failed, true };
            // Az összes törlése tele lemezen is törölje a listát
            if (w != durable::Status::Ok && empty && fs::remove(dir_ / "session.json", ec)) w = durable::Status::Ok;
            if (w != durable::Status::Ok) return failed("list", st);
            lastJson_ = sum;
            durable::syncDir(dir_);
        }
        if (empty) fs::remove(dir_ / "session.json.bad", ec);
        if (!cleanup(known)) return { SaveState::Failed, true };
        return { full ? SaveState::Full : SaveState::Saved, false };
    }

    /** Indulás után: a megszakadt mentés maradékai (a listában nem szereplő saját fájlok). */
    void removeLeftovers() {
        std::set<std::string> known;
        for (const auto& [name, f] : irs_) known.insert(name);
        (void)cleanup(known);
    }

private:
    enum class Parsed { Ok, Bad, Newer };

    std::filesystem::path dir_;
    MeasStoreOptions opt_;
    std::map<std::string, meas_store_detail::IrFile> irs_;   // a lemezen lévő, a listában szereplő impulzusválaszok
    std::string lastJson_;                                   // a lemezen lévő session.json SHA-256-ja
    bool blocked_ = false;

    SaveState loadImpl(MeasState& out, bool mutateOnError) {
        using namespace meas_store_detail;
        out = MeasState{};
        irs_.clear();
        SaveState st = SaveState::None;
        const fs::path file = dir_ / "session.json";
        std::error_code ec;
        if (fs::exists(file, ec)) {
            std::string text;
            Parsed p = Parsed::Bad;
            try {
                if (readText(file, opt_.maxJsonBytes, text)) p = parse(text, out);
            } catch (const std::exception&) {
                p = Parsed::Bad;
            }
            if (p == Parsed::Ok) {
                st = SaveState::Saved;
                lastJson_ = ee_analyzer::Sha256::hex(text.data(), text.size());
            } else {
                out = MeasState{};
                irs_.clear();
                st = p == Parsed::Newer ? SaveState::NewerVersion : SaveState::Corrupt;
                if (mutateOnError) {
                    const fs::path aside = p == Parsed::Newer ? freeNewerName() : dir_ / "session.json.bad";
                    fs::rename(file, aside, ec);
                    if (ec) blocked_ = true;   // nem tehető félre: felülírni sem szabad
                    std::cerr << "[Mérés] A mentett mérés nem tölthető be (kód: " << saveStateName(st) << (ec ? ", rename" : "") << ").\n";
                }
            }
        }
        for (const auto& name : listNames()) out.nextPointId = std::max(out.nextPointId, irFileId(name) + 1);
        return st;
    }

    SaveResult failed(const char* code, const MeasState& st) const {
        std::cerr << "[Mérés] A mentés nem sikerült (kód: " << code << ", pontok: " << st.points.size() + st.verifyPoints.size() << ").\n";
        return { SaveState::Failed, false };
    }

    bool prepareDir() const {
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
        if (!std::filesystem::is_directory(dir_, ec)) return false;
#ifndef _WIN32
        std::filesystem::permissions(dir_, std::filesystem::perms::owner_all, ec);
#endif
        return true;
    }

    uint64_t freeBytes() const {
        if (opt_.freeBytes) return opt_.freeBytes(dir_);
        std::error_code ec;
        const auto s = std::filesystem::space(dir_, ec);
        return ec ? UINT64_MAX : static_cast<uint64_t>(s.available);
    }

    static std::string irHeader(size_t samples) {
        const uint32_t w[3] = { meas_store_detail::kIrVersion, static_cast<uint32_t>(samples), 0u };
        std::string h = "AQIR";
        h.append(reinterpret_cast<const char*>(w), sizeof(w));
        return h;
    }
    static std::string irSha(const std::vector<float>& ir) {
        ee_analyzer::Sha256 s;
        const std::string h = irHeader(ir.size());
        s.update(h.data(), h.size());
        s.update(ir.data(), ir.size() * 4);
        return s.hexDigest();
    }

    std::vector<std::string> listNames() const {
        std::vector<std::string> out;
        std::error_code ec;
        std::filesystem::directory_iterator it(dir_, ec), end;
        while (!ec && it != end) {
            const std::u8string n = it->path().filename().u8string();
            out.emplace_back(reinterpret_cast<const char*>(n.data()), n.size());
            it.increment(ec);
        }
        return out;
    }

    static bool isNewerName(const std::string& n) {
        return n.rfind("session-newer", 0) == 0 && n.size() >= 5 && n.compare(n.size() - 5, 5, ".json") == 0;
    }
    std::filesystem::path freeNewerName() const {
        std::error_code ec;
        std::filesystem::path p = dir_ / "session-newer.json";
        for (int i = 2; std::filesystem::exists(p, ec) && i < 1000; ++i) p = dir_ / ("session-newer-" + std::to_string(i) + ".json");
        return p;
    }

    /** A known-ban nem szereplő saját fájlok törlése. Hamis: csak teszt, a megadott lépésnél „megállt a program”. */
    bool cleanup(const std::set<std::string>& known) {
        using namespace meas_store_detail;
        const std::vector<std::string> names = listNames();
        std::string newer;
        bool newerUnreadable = false;
        for (const auto& n : names) {
            if (!isNewerName(n)) continue;
            std::string t;
            if (readText(dir_ / n, 64u << 20, t)) newer += t;
            else newerUnreadable = true;
        }
        std::error_code ec;
        for (const auto& n : names) {
            const bool tmp = n.size() > 4 && n.compare(n.size() - 4, 4, ".tmp") == 0;
            const std::string base = tmp ? n.substr(0, n.size() - 4) : n;
            const bool ours = irFileId(base) != 0;
            if (!ours && !(tmp && base == "session.json")) continue;
            if (!tmp) {
                if (known.count(n) || newerUnreadable || newer.find('"' + n + '"') != std::string::npos) continue;
            }
            if (opt_.fault && opt_.fault("remove", dir_ / n) == durable::Status::Crashed) return false;
            if (std::filesystem::remove(dir_ / n, ec) || !ec) irs_.erase(n);
        }
        return true;
    }

    Parsed parse(const std::string& text, MeasState& out) {
        using namespace meas_store_detail;
        Value v;
        ee_analyzer::json::Parser parser(text);
        int version = 0, rate = 0;
        if (!parser.parse(v) || !getInt(v, "v", 1, 1e9, version)) return Parsed::Bad;
        if (version > kFormatVersion) return Parsed::Newer;
        const Value* kind = v.get("kind");
        if (!kind || kind->stringOr("") != "room" || !getInt(v, "rate", 8000, 768000, rate) ||
            !getInt(v, "next_point_id", 1, kMaxPointId, out.nextPointId))
            return Parsed::Bad;
        const Value* pts = v.get("points");
        const Value* vpts = v.get("verify_points");
        if (!pts || pts->type != Value::Type::Array || !vpts || vpts->type != Value::Type::Array ||
            pts->arr.size() + vpts->arr.size() > opt_.maxPoints)
            return Parsed::Bad;
        std::set<int> ids;
        uint64_t bytes = 0;
        for (const Value* list : { pts, vpts }) {
            for (const Value& e : list->arr) {
                StoredPoint p;
                if (!readPoint(e, p) || !ids.insert(p.id).second) return Parsed::Bad;
                out.nextPointId = std::max(out.nextPointId, p.id + 1);
                if (rate == static_cast<int>(kIrRate)) readIrs(e, p, bytes);
                (list == pts ? out.points : out.verifyPoints).push_back(std::move(p));
            }
        }
        if (out.points.empty()) {
            out.verifyPoints.clear();   // korrekció nélküli pont nélkül nincs mihez viszonyítani
            irs_.clear();
            return Parsed::Ok;
        }
        if (const Value* c = v.get("config")) {
            // Hibás beállítással nem tölthető be: a kalibráció csendben kimaradna
            if (!readConfig(*c, out.cfg)) return Parsed::Bad;
            out.hasCfg = true;
        }
        const Value* aux = v.get("aux");
        if (!aux || !readAux(*aux, out.aux)) return Parsed::Bad;
        const Value* hist = v.get("verify_history");
        if (!hist || hist->type != Value::Type::Array) return Parsed::Bad;
        for (const Value& e : hist->arr) {
            VerifySet s;
            if (!readVerifySet(e, s)) return Parsed::Bad;
            out.history.push_back(std::move(s));
        }
        return Parsed::Ok;
    }

    /** Egy pont impulzusválaszainak adatai. Ami nem a várt nevű vagy hibás, kimarad (a pont a görbéjével megmarad). */
    void readIrs(const meas_store_detail::Value& point, StoredPoint& p, uint64_t& bytes) {
        using namespace meas_store_detail;
        const Value* irs = point.get("irs");
        if (!irs || irs->type != Value::Type::Array) return;
        for (const Value& e : irs->arr) {
            StoredIr s;
            IrFile f;
            std::string file;
            double samples = 0;
            if (e.type != Value::Type::Object || !getStr(e, "channel", 16, s.channel) || !getStr(e, "file", 64, file) ||
                file != irFileName(p.id, s.channel) || irFileId(file) == 0 || irs_.count(file) ||
                !getInt(e, "samples", 1, static_cast<double>(opt_.maxIrSamples), samples) || !getNum(e, "peak", 0, samples, s.peak) ||
                !getInt(e, "pre", 0, samples, s.pre) || !getNum(e, "sweep_sec", 0, 120, s.sweepSec) || !getStr(e, "sha256", 64, f.sha) ||
                f.sha.size() != 64)
                continue;
            f.samples = static_cast<size_t>(samples);
            const uint64_t size = kIrHeader + f.samples * 4;
            if (bytes + size > opt_.maxTotalBytes) continue;
            bytes += size;
            irs_[file] = f;
            p.irs.push_back(std::move(s));
        }
    }
};

/**
 * A mentőszál. A mérésvezénylő másolatot ad át (submit), a lemezművelet itt fut. Leálláskor a függő írást időkorláttal
 * megvárja; ha a lemez ennél lassabb, a szál a maga (megosztott) adatán fejezi be, a mérésvezénylőhöz már nem nyúl.
 */
class MeasurementPersister {
public:
    struct LoadedIr { int pointId = 0; std::string channel; std::vector<float> ir; bool ok = false; };
    /** A mentőszálról hívódnak; a shutdown() után soha. */
    struct Callbacks {
        std::function<bool(std::vector<LoadedIr>)> irsLoaded;   // igaz: ment már ki eredmény nélkülük, újat kell küldeni
        std::function<bool()> busy;                             // fut mérés: az eredmény újraküldése várjon
        std::function<void()> repost;
    };

    MeasurementPersister(const std::string& dirUtf8, MeasStoreOptions opt) : c_(std::make_shared<Core>(dirUtf8, std::move(opt))) {}
    ~MeasurementPersister() { shutdown(0); }
    MeasurementPersister(const MeasurementPersister&) = delete;
    MeasurementPersister& operator=(const MeasurementPersister&) = delete;

    /** A mentett mérés listája (a hívó szálán); az impulzusválaszok a start() után, a háttérben töltődnek. */
    void load(MeasState& out) {
        c_->state = c_->store.load(out);
        c_->desired = out;
        c_->savedIrs = c_->store.savedIrs();
    }
    void start(Callbacks cb) {
        c_->cb = std::move(cb);
        thread_ = std::thread(run, c_);
    }

    /** Ez az impulzusválasz a lemezen van: a másolatba az adata nem kell. */
    bool isSaved(int pointId, const std::string& channel) const {
        std::lock_guard<std::mutex> lk(c_->mu);
        return c_->savedIrs.count(meas_store_detail::irFileName(pointId, channel)) != 0;
    }

    /** A pontok változni fognak (submit következik): addig a mentés állapota nem ismert. */
    void announce() {
        std::lock_guard<std::mutex> lk(c_->mu);
        c_->announced = true;
    }
    /** Megváltozott pontok: azonnali mentés. */
    void submit(MeasState s) {
        std::lock_guard<std::mutex> lk(c_->mu);
        c_->desired = std::move(s);
        c_->pointsDirty = true;
        c_->announced = false;
        c_->cv.notify_all();
    }
    /** Megváltozott célgörbe vagy simítás: összevont mentés, csak a lista íródik. A korábban sikertelen mentést is újrapróbálja. */
    void submitConfig(const MeasureConfig& cfg) {
        std::lock_guard<std::mutex> lk(c_->mu);
        const bool same = c_->desired.hasCfg && meas_store_detail::configJson(c_->desired.cfg) == meas_store_detail::configJson(cfg);
        if (same && c_->state != SaveState::Failed && c_->state != SaveState::Full) return;
        c_->desired.cfg = cfg;
        c_->desired.hasCfg = true;
        if (!c_->tuneDirty) c_->tuneDue = Clock::now() + std::chrono::milliseconds(c_->opt.tuneDelayMs);
        c_->tuneDirty = true;
        c_->cv.notify_all();
    }

    /** A mentés állapota; None: nincs mentett mérés, vagy a mostani pontok mentése még nem ért véget. */
    SaveState state() const {
        std::lock_guard<std::mutex> lk(c_->mu);
        return c_->announced || c_->pointsDirty || c_->savingPoints ? SaveState::None : c_->state;
    }

    /**
     * Egyéb lemezművelet (pl. a mérések tára) ütemezése a mentőszálra, a tárolóval sorban. `keep`: leálláskor is le kell
     * futnia (írás); a csak olvasó feladat (lista, görbe) leálláskor elmarad.
     */
    void enqueue(std::function<void(MeasurementStore&)> task, bool keep = true) {
        std::lock_guard<std::mutex> lk(c_->mu);
        if (c_->quit) return;
        c_->tasks.push_back({ std::move(task), keep });
        c_->cv.notify_all();
    }

    /** Szálbiztos visszahívás a mentőszálról: a shutdown() megvárja a futót, utána nem fut le. */
    template <class Fn>
    bool withCallbackLock(Fn&& fn) {
        std::lock_guard<std::mutex> lk(c_->cbMu);
        if (c_->cbStopped) return false;
        fn();
        return true;
    }

    /** Megvárja, hogy ne legyen függő betöltés, mentés, tár-feladat és újraküldés (teszt és időmérés). Hamis: lejárt az idő. */
    bool waitIdle(int ms) {
        std::unique_lock<std::mutex> lk(c_->mu);
        return c_->idle.wait_for(lk, std::chrono::milliseconds(ms), [&] {
            return c_->done || (c_->loaded && !c_->pointsDirty && !c_->tuneDirty && !c_->saving && !c_->runningTask &&
                                c_->tasks.empty() && !c_->needRepost);
        });
    }

    void shutdown(int ms) {
        if (!thread_.joinable()) return;
        {
            std::lock_guard<std::mutex> lk(c_->cbMu);   // egy futó visszahívást megvár
            c_->cbStopped = true;
            c_->cb = Callbacks{};
        }
        bool done;
        {
            std::unique_lock<std::mutex> lk(c_->mu);
            c_->quit = true;
            std::erase_if(c_->tasks, [](const Core::Task& t) { return !t.keep; });
            c_->cv.notify_all();
            done = c_->idle.wait_for(lk, std::chrono::milliseconds(ms), [&] { return c_->done; });
            // A tár feladatai a hívó objektumait is használják: amíg ilyen fut vagy vár, a szál nem engedhető el
            if (!done && (c_->runningTask || !c_->tasks.empty())) {
                c_->idle.wait(lk, [&] { return c_->done || (!c_->runningTask && c_->tasks.empty()); });
                done = c_->done;
            }
        }
        if (done) thread_.join();
        else thread_.detach();
    }

private:
    using Clock = std::chrono::steady_clock;

    struct Core {
        Core(const std::string& dir, MeasStoreOptions o) : opt(o), store(dir, std::move(o)) {}
        const MeasStoreOptions opt;
        MeasurementStore store;       // csak a mentőszálé (a load() a start() előtt fut)
        std::mutex mu;
        std::condition_variable cv, idle;
        MeasState desired;            // amit a lemezen látni szeretnénk; impulzusválasz-adat csak a még nem mentettnél
        std::set<std::string> savedIrs;
        SaveState state = SaveState::None;
        bool announced = false, pointsDirty = false, tuneDirty = false, saving = false, savingPoints = false;
        bool runningTask = false, needRepost = false, loaded = false, quit = false, done = false;
        struct Task {
            std::function<void(MeasurementStore&)> run;
            bool keep = true;
        };
        std::deque<Task> tasks;
        Clock::time_point tuneDue{};
        std::mutex cbMu;
        bool cbStopped = false;
        Callbacks cb;
    };

    std::shared_ptr<Core> c_;
    std::thread thread_;

    static void loadIrs(Core& c) {
        std::vector<LoadedIr> got;
        {
            std::lock_guard<std::mutex> lk(c.mu);
            for (const auto* list : { &c.desired.points, &c.desired.verifyPoints })
                for (const auto& p : *list)
                    for (const auto& ir : p.irs)
                        if (ir.ir.empty()) got.push_back({ p.id, ir.channel, {}, false });
        }
        for (auto& g : got) {
            {
                std::lock_guard<std::mutex> lk(c.mu);
                if (c.quit) return;
            }
            try {
                g.ok = c.store.loadIr(meas_store_detail::irFileName(g.pointId, g.channel), g.ir);
            } catch (const std::exception&) {
                g.ok = false;
                g.ir.clear();
            }
        }
        const auto bad = std::count_if(got.begin(), got.end(), [](const LoadedIr& g) { return !g.ok; });
        if (bad > 0) std::cerr << "[Mérés] Nem olvasható impulzusválasz: " << bad << " db (a pont megmarad).\n";
        {
            std::lock_guard<std::mutex> lk(c.mu);
            c.savedIrs = c.store.savedIrs();
        }
        bool repost = false;
        if (!got.empty()) {
            std::lock_guard<std::mutex> lk(c.cbMu);
            if (c.cb.irsLoaded) repost = c.cb.irsLoaded(std::move(got));
        }
        if (repost) {
            std::lock_guard<std::mutex> lk(c.mu);
            c.needRepost = true;
        }
    }

    static void run(std::shared_ptr<Core> cp) {
        Core& c = *cp;
        loadIrs(c);
        // Sérült listánál az impulzusválaszok a következő sikeres mentésig megmaradnak
        if (c.state != SaveState::Corrupt) c.store.removeLeftovers();
        std::unique_lock<std::mutex> lk(c.mu);
        c.loaded = true;
        for (;;) {
            c.idle.notify_all();
            if (!c.tasks.empty()) {
                auto task = std::move(c.tasks.front().run);
                c.tasks.pop_front();
                c.runningTask = true;
                lk.unlock();
                try {
                    if (task) task(c.store);
                } catch (const std::exception&) {
                    std::cerr << "[Mérés] A tár-feladat nem sikerült (kód: exception).\n";
                }
                lk.lock();
                c.runningTask = false;
                continue;
            }
            const auto now = Clock::now();
            if (c.pointsDirty || (c.tuneDirty && (c.quit || now >= c.tuneDue))) {
                const bool points = c.pointsDirty;
                c.pointsDirty = c.tuneDirty = false;
                c.saving = true;
                c.savingPoints = points;
                const MeasState job = c.desired;
                lk.unlock();
                MeasurementStore::SaveResult r;
                try {
                    r = c.store.save(job);
                } catch (const std::exception&) {
                    std::cerr << "[Mérés] A mentés nem sikerült (kód: exception).\n";
                    r = { SaveState::Failed, false };
                }
                lk.lock();
                c.saving = c.savingPoints = false;
                if (r.crashed) break;   // csak teszt: a „megállt” program többet nem ír
                c.savedIrs = c.store.savedIrs();
                for (auto* list : { &c.desired.points, &c.desired.verifyPoints })
                    for (auto& p : *list)
                        for (auto& ir : p.irs)
                            if (c.savedIrs.count(meas_store_detail::irFileName(p.id, ir.channel))) std::vector<float>().swap(ir.ir);
                // Az eredmény a mentés előtt ment ki: a sikertelenséget egy második eredmény mondja meg. Újrapróbált
                // mentésnél (tune) csak akkor kell új, ha a korábban kiírt állapot megváltozott.
                if (points ? r.state != SaveState::Saved : r.state != c.state) c.needRepost = true;
                c.state = r.state;
                continue;
            }
            if (c.quit) break;
            if (c.needRepost) {
                lk.unlock();
                bool sent = false;
                {
                    std::lock_guard<std::mutex> cl(c.cbMu);
                    if (!c.cb.busy || !c.cb.busy()) {
                        if (c.cb.repost) c.cb.repost();
                        sent = true;
                    }
                }
                lk.lock();
                if (sent) c.needRepost = false;
                else c.cv.wait_for(lk, std::chrono::milliseconds(200));
                continue;
            }
            if (c.tuneDirty) c.cv.wait_until(lk, c.tuneDue);
            else c.cv.wait(lk);
        }
        c.done = true;
        c.idle.notify_all();
    }
};

} // namespace aqulify::room
