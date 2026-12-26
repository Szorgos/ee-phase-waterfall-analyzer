#pragma once
/**
 * @file sub_align_json.hpp
 * @brief 2.1 mélynyomó-illesztés L2 (A út): az "analysis_request" kind "sub_align" és "sub_align_polarity"
 *        számítása és "analysis_result" JSON-ja.
 *
 * A híd szála csak a kérést ellenőrzi és a 2.1 felvételek pillanatképét másolja ki (MeasurementSession::subAlignSnapshot);
 * az elemzés az elemző munkaszálon fut (runSubAlignJob / runSubAlignPolarityJob), a valós idejű szálhoz nincs köze.
 * A célgörbe a szobakorrekcióé (buildTargetCurve, a legutóbbi mérési vagy kérésbeli beállítással).
 */

#include "measurement_session.hpp"
#include "sub_align.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace aqulify::room {

constexpr double kSubAlignReqMinMaxHz = 40.0;
constexpr double kSubAlignReqMaxMaxHz = 120.0;
constexpr double kSubAlignGridLoHz = 20.0;
constexpr double kSubAlignGridHiHz = 250.0;
constexpr int kSubAlignGridPpo = 24;

/** Egy "sub_align" kérés a munkaszálnak (minden adat kimásolva). */
struct SubAlignJob {
    MeasurementSession::SubAlignSnapshot snap;
    MeasureConfig targetCfg;
    double maxHz = kSubAlignDefaultMaxFcHz;
    double currentCutoffHz = 0.0;
    int currentSlopeDbPerOct = 12;
    std::vector<int> subSlopes = { 12 };   // a mélynyomón beállítható meredekségek
    double sampleRate = 48000.0;
};

/** Egy "sub_align_polarity" kérés a munkaszálnak (0° / 180° döntés két együtt mért felvételből). */
struct SubAlignPolarityJob {
    MeasurementSession::SubAlignSnapshot snap;
    double crossoverHz = kSubAlignDefaultMaxFcHz;
};

namespace sub_align_json_detail {

inline void num(std::ostringstream& o, double v, int prec) {
    if (!std::isfinite(v)) { o << "null"; return; }
    char b[48];
    std::snprintf(b, sizeof(b), "%.*f", prec, v);
    o << b;
}

inline void arr(std::ostringstream& o, const std::vector<double>& v, int prec) {
    o << '[';
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) o << ',';
        num(o, v[i], prec);
    }
    o << ']';
}

/** Log-frekvenciás lineáris interpoláció double vektorpáron. */
inline double interpLogDb(const std::vector<double>& freq, const std::vector<double>& db, double f) {
    if (freq.empty() || db.empty()) return -120.0;
    if (f <= freq.front()) return db.front();
    if (f >= freq.back()) return db.back();
    const auto it = std::lower_bound(freq.begin(), freq.end(), f);
    const size_t hi = static_cast<size_t>(it - freq.begin());
    if (hi == 0) return db[0];
    if (freq[hi] == f) return db[hi];
    const size_t lo = hi - 1;
    const double t = (std::log(f) - std::log(freq[lo])) / std::max(1e-12, std::log(freq[hi]) - std::log(freq[lo]));
    return db[lo] + t * (db[hi] - db[lo]);
}

/** 1/24 oktávos rács [20, 250] Hz-en (terv 4.2). */
inline std::vector<double> makeBassGrid() {
    const int count = static_cast<int>(std::floor(std::log2(kSubAlignGridHiHz / kSubAlignGridLoHz) * kSubAlignGridPpo + 1e-9)) + 1;
    std::vector<double> f;
    f.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        f.push_back(kSubAlignGridLoHz * std::pow(2.0, static_cast<double>(i) / kSubAlignGridPpo));
    }
    return f;
}

inline const char* polarityDecisionName(PolarityDecision d) {
    switch (d) {
        case PolarityDecision::Deg0: return "deg0";
        case PolarityDecision::Deg180: return "deg180";
        case PolarityDecision::Indeterminate: return "undecided";
        case PolarityDecision::BadInput: return "undecided";
    }
    return "undecided";
}

}  // namespace sub_align_json_detail

/**
 * A "sub_align" (A út) számítása a munkaszálon.
 * Siker: "analysis_result" JSON; hiba: üres szöveg, errCode = NO_POINTS | ENV_CHANGED | BAD_PARAMS | ANALYSIS_FAILED.
 */
inline std::string runSubAlignJob(const SubAlignJob& job, int pointId, const std::string& channel, const std::string& req,
                                  std::string& errCode) {
    using namespace sub_align_json_detail;
    errCode.clear();

    const auto& mains = job.snap.mains;
    const auto& sub = job.snap.sub;
    if (!mains.valid || !sub.valid) {
        errCode = "NO_POINTS";
        return {};
    }
    if (!mains.env.sameAs(sub.env)) {
        errCode = "ENV_CHANGED";
        return {};
    }

    // 1. A hangfal alsó határa a teljes sávú hangfal-felvételből (300–3000 Hz referencia)
    const SpeakerCutoffResult cut = estimateSpeakerLowCutoff(mains.freq, mains.leftMagDb, mains.rightMagDb);
    if (!cut.ok) {
        errCode = cut.error.empty() ? "ANALYSIS_FAILED" : cut.error;
        return {};
    }

    // 2. 1/24 oktávos rács [20, 250] Hz-en és a két görbe közös abszolút dB skálán
    const std::vector<double> grid = makeBassGrid();
    std::vector<double> satDb(grid.size()), subDb(grid.size());
    for (size_t i = 0; i < grid.size(); ++i) {
        satDb[i] = interpLogDb(mains.freq, mains.magDb, grid[i]);
        subDb[i] = interpLogDb(sub.freq, sub.magDb, grid[i]);
    }

    // 3. Célgörbe a mai úton (buildTargetCurve)
    std::vector<FreqPoint> refPts;
    refPts.reserve(grid.size());
    for (double f : grid) refPts.push_back({ static_cast<float>(f), 0.0f, 0.0f });
    MeasureConfig tcfg = job.targetCfg;
    if (isPreserveTarget(tcfg)) {
        // A preserve cél teljes sávú görbét vár; a mains görbéből építjük, majd áttesszük a 20–250 Hz rácsra
        std::vector<FreqPoint> fullRef;
        fullRef.reserve(mains.freq.size());
        for (size_t i = 0; i < mains.freq.size(); ++i) {
            fullRef.push_back({ static_cast<float>(mains.freq[i]), static_cast<float>(mains.magDb[i] - cut.midRefDb), 0.0f });
        }
        const std::vector<FreqPoint> fullTgt = buildTargetCurve(fullRef, tcfg);
        refPts.clear();
        for (double f : grid) {
            refPts.push_back({ static_cast<float>(f), MeasurementSession::interpDb(fullTgt, static_cast<float>(f)), 0.0f });
        }
    } else {
        refPts = buildTargetCurve(refPts, tcfg);
    }

    SubAlignConfig cfg;
    cfg.sampleRate = job.sampleRate > 0.0 ? job.sampleRate : 48000.0;
    cfg.maxCrossoverHz = job.maxHz;
    cfg.speakerLowCutoffHz = cut.lowCutoffHz;
    cfg.subCurrentCutoffHz = job.currentCutoffHz;
    cfg.subCurrentSlopeDbPerOct = job.currentSlopeDbPerOct;
    cfg.subSlopesDbPerOct = job.subSlopes;
    cfg.targetDb.reserve(refPts.size());
    for (const auto& p : refPts) cfg.targetDb.push_back(static_cast<double>(p.magDb));

    const SubAlignResultA r = alignSubManual(grid, satDb, subDb, cfg);
    if (!r.ok) {
        errCode = r.error.empty() ? "ANALYSIS_FAILED" : r.error;
        return {};
    }

    std::ostringstream o;
    o << "{\"type\":\"analysis_result\",\"kind\":\"sub_align\",\"point_id\":" << pointId
      << ",\"channel\":" << jsonStr(channel);
    if (!req.empty()) o << ",\"req\":" << jsonStr(req);
    o << ",\"max_hz\":"; num(o, job.maxHz, 1);
    o << ",\"speaker_low_cutoff_hz\":"; num(o, cut.lowCutoffHz, 1);
    o << ",\"speaker_slope_db_per_oct\":"; num(o, cut.slopeDbPerOct, 2);
    o << ",\"speaker_steep_rolloff\":" << (cut.steepRolloff ? "true" : "false");
    o << ",\"estimated_sub_cutoff_hz\":"; num(o, r.estimatedSubCutoffHz, 1);
    o << ",\"eval_lo_hz\":"; num(o, r.evalLoHz, 1);
    o << ",\"eval_hi_hz\":"; num(o, r.evalHiHz, 1);
    o << ",\"baseline_rms_db\":"; num(o, r.baselineRmsDb, 3);
    o << ",\"no_better\":" << (r.noBetterFound ? "true" : "false");
    o << ",\"cutoff_above_limit\":" << (r.cutoffAboveLimit ? "true" : "false");
    o << ",\"freq\":"; arr(o, grid, 2);
    o << ",\"target_db\":"; arr(o, cfg.targetDb, 2);
    // A mért görbék abszolút (a felvételre jellemző) szinten vannak; a célhoz az "offset_db" igazítja őket
    o << ",\"baseline_offset_db\":"; num(o, r.baselineOffsetDb, 2);
    o << ",\"sat_db\":"; arr(o, r.satDb, 2);
    o << ",\"sub_db\":"; arr(o, r.subDb, 2);
    o << ",\"baseline_energy_sum_db\":"; arr(o, r.baselineEnergySumDb, 2);
    o << ",\"proposals\":[";
    for (size_t i = 0; i < r.proposals.size(); ++i) {
        const auto& p = r.proposals[i];
        if (i) o << ',';
        o << "{\"id\":" << jsonStr(p.id);
        o << ",\"crossover_hz\":"; num(o, p.crossoverHz, 1);
        o << ",\"sub_slope_db_per_oct\":" << p.subSlopeDbPerOct;
        o << ",\"sub_gain_delta_db\":"; num(o, p.subGainDeltaDb, 2);
        o << ",\"rms_db\":"; num(o, p.rmsDb, 3);
        o << ",\"baseline_rms_db\":"; num(o, p.baselineRmsDb, 3);
        o << ",\"cost\":"; num(o, p.cost, 3);
        o << ",\"offset_db\":"; num(o, p.offsetDb, 2);
        o << ",\"energy_sum_db\":"; arr(o, p.energySumDb, 2);
        o << ",\"band_worst_db\":"; arr(o, p.bandWorstDb, 2);
        o << ",\"band_best_db\":"; arr(o, p.bandBestDb, 2);
        o << '}';
    }
    o << "]}";
    return o.str();
}

/**
 * A "sub_align_polarity" (0° / 180° döntés két együtt mért felvételből) számítása a munkaszálon.
 * Siker: "analysis_result" JSON; hiba: üres szöveg, errCode = NO_POINTS | ENV_CHANGED | BAD_PARAMS | ANALYSIS_FAILED.
 */
inline std::string runSubAlignPolarityJob(const SubAlignPolarityJob& job, int pointId, const std::string& channel,
                                          const std::string& req, std::string& errCode) {
    using namespace sub_align_json_detail;
    errCode.clear();

    const auto& t0 = job.snap.together0;
    const auto& t180 = job.snap.together180;
    if (!t0.valid || !t180.valid) {
        errCode = "NO_POINTS";
        return {};
    }
    if (!t0.env.sameAs(t180.env)) {
        errCode = "ENV_CHANGED";
        return {};
    }

    const std::vector<double> grid = makeBassGrid();
    std::vector<double> mag0(grid.size()), mag180(grid.size());
    for (size_t i = 0; i < grid.size(); ++i) {
        mag0[i] = interpLogDb(t0.freq, t0.magDb, grid[i]);
        mag180[i] = interpLogDb(t180.freq, t180.magDb, grid[i]);
    }

    const PolarityCheckResult pr = decidePolarityFromTogether(grid, mag0, mag180, job.crossoverHz);
    if (!pr.ok) {
        errCode = pr.error.empty() ? "ANALYSIS_FAILED" : pr.error;
        return {};
    }

    std::ostringstream o;
    o << "{\"type\":\"analysis_result\",\"kind\":\"sub_align_polarity\",\"point_id\":" << pointId
      << ",\"channel\":" << jsonStr(channel);
    if (!req.empty()) o << ",\"req\":" << jsonStr(req);
    o << ",\"crossover_hz\":"; num(o, job.crossoverHz, 1);
    o << ",\"decision\":\"" << polarityDecisionName(pr.decision) << '"';
    o << ",\"diff_db\":"; num(o, pr.diffDb, 2);
    o << ",\"mean_0_db\":"; num(o, pr.mean0Db, 2);
    o << ",\"mean_180_db\":"; num(o, pr.mean180Db, 2);
    o << ",\"min_diff_db\":"; num(o, pr.minDiffDb, 2);
    // Az együtt mért két görbe, 1/6 oktávra simítva, a "sub_align" görbéivel közös szinten
    sub_align_detail::SmoothMatrix sm6;
    sm6.build(grid, 6.0);
    auto smooth = [&](const std::vector<double>& db) {
        std::vector<double> power(db.size()), out;
        for (size_t i = 0; i < db.size(); ++i) power[i] = std::pow(10.0, db[i] / 10.0);
        sm6.applyPowerToDb(power, out);
        return out;
    };
    o << ",\"freq\":"; arr(o, grid, 2);
    o << ",\"together_0_db\":"; arr(o, smooth(mag0), 2);
    o << ",\"together_180_db\":"; arr(o, smooth(mag180), 2);
    o << '}';
    return o.str();
}

}  // namespace aqulify::room
