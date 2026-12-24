#pragma once
/**
 * @file detailed_json.hpp
 * @brief Részletes korrekció: az "analysis_request" kind "detailed_correction" számítása és "analysis_result" JSON-ja.
 *
 * A híd szála csak a kérést ellenőrzi és a pontokat másolja ki (MeasurementSession::detailedInput); a számítás az elemző
 * munkaszálon fut (runDetailedJob). A valós idejű szálhoz nincs köze.
 *
 * Az eredmény a "detailed" objektumban:
 *  - freqs (Hz), filter_left_dbs / filter_right_dbs: a Részletes görbéje; simple_left_dbs / simple_right_dbs: az
 *    Egyszerűé ugyanazon a rácson. Mindkettő szintcsökkentés nélkül (0 dB: nem változtat);
 *  - loo_points: kihagyásos ellenőrzés, kihagyott pontonként {point_id, none, simple, detailed}. A három érték négy szám,
 *    a céltól mért eltérés (RMS, dB): [zúgó csúcsok, gödrök, mély együtt (45–300 Hz), 300 Hz – 8 kHz]. A point_id 0 a
 *    számításban részt vett összes pont együtt: ez túl szép, csak a megmaradó haszon arányához kell.
 *    kDetailedMinPoints-nál kevesebb pontnál üres;
 *  - guard_zones: a védett sávok, {lo_hz, hi_hz, line_hz}; skipped_dips: a kihagyott kioltások (Hz);
 *  - gain_cost_db: ennyivel halkabb a "detailed" szűrőfájl; level_match_db: szintigazítás nélkül a Részletes ennyivel
 *    lenne hangosabb az Egyszerűnél (negatív: halkabb);
 *  - verdict: az első elem az ajánlás (none | simple | detailed), a többi az oka (detailedReasonNames).
 * Ha nincs szűrő (telefonos mérés), a görbék üresek, a két szint null.
 */
#include "detailed_eq.hpp"
#include "measurement_session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace aqulify::room {

/** A legutóbbi számítás két szűrője, sztereóban, a "measurement_ir_save" "detailed" és "simple" változatához. */
struct DetailedIrs {
    uint32_t rate = kDetailedIrRate;
    std::array<std::vector<float>, 2> detailed, simple;
    bool enoughPoints = false;   // kDetailedMinPoints alatt a Részletes nem választható
};

inline const char* detailedAdviceName(DetailedAdvice a) {
    return a == DetailedAdvice::Detailed ? "detailed" : a == DetailedAdvice::Simple ? "simple" : "none";
}

inline const std::vector<std::pair<uint32_t, const char*>>& detailedReasonNames() {
    static const std::vector<std::pair<uint32_t, const char*>> n{
        { kDetailedPhoneMic, "phone_mic" },       { kDetailedNoisy, "noisy" },   { kDetailedTooFewPoints, "too_few_points" },
        { kDetailedAlreadyClose, "already_close" }, { kDetailedNoGain, "no_gain" }, { kDetailedPeaksRemain, "peaks_remain" },
        { kDetailedHasDips, "has_dips" },
    };
    return n;
}

/** Az "analysis_result" JSON. req: a kérés azonosítója (a hívó tisztítja; üres: nem kerül bele). */
inline std::string detailedResultJson(const DetailedResult& r, const std::vector<DetailedGuard>& guard, int pointId,
                                      const std::string& channel, const std::string& req) {
    std::string o = "{\"type\":\"analysis_result\",\"kind\":\"detailed_correction\",\"point_id\":" + std::to_string(pointId) +
                    ",\"channel\":" + jsonStr(channel);
    if (!req.empty()) o += ",\"req\":" + jsonStr(req);
    const auto num = [&o](double v, int prec) {
        char b[48];
        if (std::fabs(v) < 0.5 * std::pow(10.0, -prec)) v = 0.0;   // ne legyen „-0.00”
        if (std::isfinite(v)) std::snprintf(b, sizeof(b), "%.*f", prec, v);
        else std::snprintf(b, sizeof(b), "null");
        o += b;
    };
    const auto arr = [&](const char* key, const std::vector<double>& v, int prec) {
        o += std::string("\"") + key + "\":[";
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) o += ',';
            num(v[i], prec);
        }
        o += ']';
    };
    const std::vector<double> none;
    o += ",\"detailed\":{";
    arr("freqs", r.ok ? detailedGrid() : none, 2);
    o += ',';
    arr("filter_left_dbs", r.ok ? r.curve[0].db : none, 2);
    o += ',';
    arr("filter_right_dbs", r.ok ? r.curve[1].db : none, 2);
    o += ',';
    arr("simple_left_dbs", r.ok ? r.simple[0] : none, 2);
    o += ',';
    arr("simple_right_dbs", r.ok ? r.simple[1] : none, 2);

    o += ",\"loo_points\":[";
    const auto fold = [&](int id, const DetailedCompare& c) {
        o += (id ? ",{\"point_id\":" : "{\"point_id\":") + std::to_string(id);
        for (const auto& [key, e] : { std::pair("none", &c.none), std::pair("simple", &c.simple), std::pair("detailed", &c.detailed) }) {
            o += ',';
            arr(key, { e->peaks, e->dips, e->bass, e->mid }, 2);
        }
        o += '}';
    };
    if (r.ok && !r.folds.empty()) {
        fold(0, r.own);
        for (const DetailedFold& f : r.folds) fold(f.pointId, f.err);
    }
    o += "],\"guard_zones\":[";
    for (size_t i = 0; i < guard.size(); ++i) {
        o += i ? ",{\"lo_hz\":" : "{\"lo_hz\":";
        num(guard[i].loHz, 1);
        o += ",\"hi_hz\":";
        num(guard[i].hiHz, 1);
        o += ",\"line_hz\":";
        num(guard[i].lineHz, 0);
        o += '}';
    }
    o += "],";
    // A két oldal kioltásai együtt; ami 1/6 oktávon belül van, az a kiírásban egy
    std::vector<double> dips;
    for (const auto& c : r.curve)
        for (float f : c.dipsHz)
            if (std::none_of(dips.begin(), dips.end(), [f](double e) { return std::abs(std::log2(f / e)) < 1.0 / 6.0; })) dips.push_back(f);
    std::sort(dips.begin(), dips.end());
    arr("skipped_dips", r.ok ? dips : none, 1);
    o += ",\"gain_cost_db\":";
    num(r.ok ? -r.preampDb : NAN, 2);
    o += ",\"level_match_db\":";
    num(r.ok ? r.levelMatchDb : NAN, 2);
    o += std::string(",\"verdict\":[\"") + detailedAdviceName(r.advice) + '"';
    for (const auto& [bit, name] : detailedReasonNames())
        if (r.reasons & bit) o += std::string(",\"") + name + '"';
    return o + "]}}";
}

/**
 * A "detailed_correction" számítás (a munkaszálon). Siker: az "analysis_result" JSON, és ha van szűrő, irs a két IR;
 * hiba vagy megszakítás (stop): üres szöveg. Telefonos mérésnél az eredmény ajánlás nélküli, szűrő nincs (K30).
 */
inline std::string runDetailedJob(const MeasurementSession::DetailedInput& in, int pointId, const std::string& channel,
                                  const std::string& req, const std::function<bool()>& stop, DetailedIrs& irs) {
    std::vector<DetailedPoint> pts;
    for (const StoredPoint& p : in.pts) {
        if (stop && stop()) return {};
        pts.push_back(in.phoneMic ? DetailedPoint{} : detailedPoint(p, MeasurementSession::kRate, in.cfg.micCal));
        pts.back().phoneMic = in.phoneMic;
    }
    DetailedResult r = computeDetailedCorrection(pts, in.target, in.cfg, in.guard, stop);
    if (!r.ok && !in.phoneMic) return {};
    std::string out = detailedResultJson(r, in.guard, pointId, channel, req);
    if (r.ok) irs = { r.irRate, std::move(r.ir), std::move(r.simpleIr), !r.folds.empty() };
    return out;
}

} // namespace aqulify::room
