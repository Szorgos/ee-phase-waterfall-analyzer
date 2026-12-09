#pragma once
/**
 * @file room_analysis.hpp
 * @brief Az R1 elemzések („analysis_request” → „analysis_result”) JSON-válasza a megtartott, mért IR-ből.
 *
 * kind: "acoustics" (EDT/T20/T30, C50/C80/D50/Ts sávonként és szélessávban), "etc", "step", "csd".
 * A motor csak számot és kódot küld, kész mondatot nem (a felület fordít). Érvénytelen értéknél null.
 * Háttérszálon hívandó (ws_bridge: az elemző munkaszál); a valós idejű szálhoz nem nyúl.
 */

#include "ir_views.hpp"
#include "room_acoustics.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace aqulify::room {

struct AnalysisRequest {
    std::string kind;          // "acoustics" | "etc" | "step" | "csd"
    bool third = false;        // acoustics: harmadoktáv (különben oktáv)
    double lenMs = 0.0;        // etc / step: az ablak hossza a fő csúcs után (0: alapérték)
    CsdParams csd;
};

/** Az etc/step alapértékei és határai. */
constexpr double kEtcDefaultMs = 300.0;
constexpr double kStepDefaultMs = 50.0;
constexpr double kViewMinMs = 5.0;
constexpr double kViewMaxMs = 2000.0;
constexpr double kViewPreMs = 5.0;
constexpr size_t kViewMaxPoints = 3000;
constexpr int kCsdMaxSlices = 30;
constexpr int kCsdMaxPoints = 200;

inline bool isAnalysisKind(const std::string& k) {
    return k == "acoustics" || k == "etc" || k == "step" || k == "csd";
}

namespace detail {
inline void num(std::ostringstream& o, double v, int prec) {
    if (!std::isfinite(v)) { o << "null"; return; }
    char b[48];
    std::snprintf(b, sizeof(b), "%.*f", prec, v);
    o << b;
}

inline void floats(std::ostringstream& o, const std::vector<float>& v, int prec) {
    o << '[';
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) o << ',';
        num(o, v[i], prec);
    }
    o << ']';
}

inline void decayJson(std::ostringstream& o, const char* key, const DecayParam& p) {
    o << ",\"" << key << "\":{\"status\":\"" << p.status << "\",\"s\":";
    if (p.status == "ok") {
        num(o, p.sec, 4);
        o << ",\"r\":";
        num(o, p.r, 5);
        o << ",\"xi\":";
        num(o, p.xi, 2);
    } else {
        o << "null,\"r\":null,\"xi\":null";
    }
    o << '}';
}

inline void bandJson(std::ostringstream& o, const BandAcoustics& b, bool withBand) {
    o << '{';
    if (withBand) {
        o << "\"fc\":";
        num(o, b.nominal, 0);
        o << ",\"bw_hz\":";
        num(o, b.bandwidthHz, 1);
    } else {
        o << "\"fc\":null,\"bw_hz\":null";
    }
    decayJson(o, "edt", b.edt);
    decayJson(o, "t20", b.t20);
    decayJson(o, "t30", b.t30);
    o << ",\"curvature_pct\":";
    if (b.hasCurvature) num(o, b.curvaturePct, 1); else o << "null";
    o << ",\"inr_db\":";
    if (b.lundebyOk) num(o, b.inrDb, 1); else o << "null";
    o << ",\"crosspoint_ms\":";
    num(o, b.crossMs, 1);
    const char* keys[] = { "c50", "c80", "d50", "ts_ms" };
    const double vals[] = { b.c50, b.c80, b.d50, b.tsMs };
    const int precs[] = { 2, 2, 4, 2 };
    for (int i = 0; i < 4; ++i) {
        o << ",\"" << keys[i] << "\":";
        if (b.energyOk) num(o, vals[i], precs[i]); else o << "null";
    }
    o << ",\"filter_limited\":" << (b.filterLimited ? "true" : "false") << '}';
}
}  // namespace detail

/**
 * Az "analysis_result" JSON-ja, vagy üres szöveg, ha az elemzés nem készülhetett el (ANALYSIS_FAILED).
 * req: a kérés saját azonosítója (a hívó tisztítja; üres: nem kerül bele).
 */
inline std::string analysisResultJson(const AnalysisRequest& rq, int pointId, const std::string& channel,
                                      const std::string& req, const std::vector<float>& ir, double peak, uint32_t sr,
                                      const std::vector<FreqPoint>& micCal = {}) {
    if (!isAnalysisKind(rq.kind) || ir.empty() || sr == 0) return {};
    std::ostringstream o;
    o << "{\"type\":\"analysis_result\",\"kind\":\"" << rq.kind << "\",\"point_id\":" << pointId << ",\"channel\":\""
      << channel << '"';
    if (!req.empty()) o << ",\"req\":\"" << req << '"';
    o << ",\"sr\":" << sr;

    if (rq.kind == "acoustics") {
        const AcousticsResult a = computeAcoustics(ir, peak, sr, rq.third);
        if (!a.ok) return {};
        o << ",\"bands\":\"" << (rq.third ? "third" : "octave") << "\",\"onset_ms\":";
        detail::num(o, a.onsetMs, 3);
        o << ",\"broadband\":";
        detail::bandJson(o, a.broadband, false);
        o << ",\"items\":[";
        for (size_t i = 0; i < a.bands.size(); ++i) {
            if (i) o << ',';
            detail::bandJson(o, a.bands[i], true);
        }
        o << "]}";
        return o.str();
    }
    if (rq.kind == "etc" || rq.kind == "step") {
        const bool etc = rq.kind == "etc";
        const double len = std::clamp(rq.lenMs > 0.0 ? rq.lenMs : (etc ? kEtcDefaultMs : kStepDefaultMs), kViewMinMs,
                                      kViewMaxMs);
        EtcView ev;
        TimeCurve tc;
        if (etc) {
            ev = computeEtc(ir, peak, sr, kViewPreMs, len, kViewMaxPoints);
            tc = ev.curve;
        } else {
            tc = computeStep(ir, peak, sr, kViewPreMs, len, kViewMaxPoints);
        }
        if (!tc.ok) return {};
        o << ",\"t0_ms\":";
        detail::num(o, tc.t0Ms, 4);
        o << ",\"dt_ms\":";
        detail::num(o, tc.dtMs, 5);
        o << (etc ? ",\"db\":" : ",\"v\":");
        detail::floats(o, tc.v, etc ? 2 : 5);
        if (etc) {
            o << ",\"peaks\":[";
            for (size_t i = 0; i < ev.peaks.size(); ++i) {
                o << (i ? ",{\"t_ms\":" : "{\"t_ms\":");
                detail::num(o, ev.peaks[i].tMs, 4);
                o << ",\"db\":";
                detail::num(o, ev.peaks[i].db, 2);
                o << '}';
            }
            o << ']';
        }
        o << '}';
        return o.str();
    }
    // csd
    const CsdView c = computeCsd(ir, peak, sr, rq.csd, micCal);
    if (!c.ok) return {};
    o << ",\"window_ms\":";
    detail::num(o, c.windowMs, 2);
    o << ",\"t_ms\":";
    detail::floats(o, c.tMs, 3);
    o << ",\"f\":";
    detail::floats(o, c.freq, 2);
    o << ",\"db\":[";
    for (size_t s = 0; s < c.db.size(); ++s) {
        if (s) o << ',';
        detail::floats(o, c.db[s], 2);
    }
    o << "]}";
    return o.str();
}

}  // namespace aqulify::room
