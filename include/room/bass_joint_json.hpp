#pragma once
/**
 * @file bass_joint_json.hpp
 * @brief Basszus-összhang L2: az "analysis_request" kind "bass_joint" számítása és "analysis_result" JSON-ja.
 *
 * A híd szála csak a kérést ellenőrzi és a pontok nyers IR-párosát másolja ki (MeasurementSession::bassPairInputs);
 * a páros-számítás (L0) és az optimalizálás (L1) az elemző munkaszálon fut (runBassJointJob). A valós idejű szálhoz
 * nincs köze. A javasolt sávok a meglévő EQ-sávok alakjában jönnek ("type", "mode", "slope", "freq", "gain", "q"), így
 * a felület a meglévő külön bal / jobb EQ-üzenettel írhatja be őket; új beállító üzenet nincs.
 *
 * A mono-keverés, a mélyvágás, a mintavétel és az EQ túlmintavételezése nem kérésmező: a motor a futó beállításból veszi.
 * A célgörbe a szobakorrekcióé (buildTargetCurve, a legutóbbi mérési beállítással).
 *
 * A "linear_phase" mód a motor FFT EQ-módját jelenti (eqMode = 2), „Végig lineáris” mély sávokkal (eqLowBands = 1). A FIR és az SPM mód saját modellje NINCS MEGVALÓSÍTVA;
 * a válasz "fir_spm_modelled": false mezője ezt jelzi.
 */

#include "bass_joint.hpp"
#include "measurement_session.hpp"

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace aqulify::room {

constexpr int kBassJointEqModeFft = 2;   // EqMode::Fft (ee_dsp.hpp; a híd az ee_dsp nélkül fordul)

/** Egy "bass_joint" kérés a munkaszálnak: minden, ami a számításhoz kell, kimásolva. */
struct BassJointJob {
    std::vector<MeasurementSession::BassPairRaw> raws;  // a kért (vagy az összes) pont nyers IR-párosa
    std::vector<int> requestedIds;                      // a kérés point_ids mezője (üres: minden „both” pont)
    std::vector<FreqPoint> micCal;
    MeasureConfig targetCfg;                            // a célgörbe beállítása (a legutóbbi mérésé)
    std::vector<FreqPoint> preserveRef;                 // S1: a "room_preserve" cél alapgörbéje (más célnál üres)
    BassJointConfig cfg;                                // sáv, sávszám, emelés, mód + a futó beállításból vett értékek
    int currentEqMode = 0;                              // a futó EQ-mód (tájékoztatásul visszamegy)
};

namespace bass_joint_json_detail {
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
}  // namespace bass_joint_json_detail

/** Egy modell (min_phase / linear_phase) eredménye JSON-objektumként. */
inline void bassModelJson(std::ostringstream& o, const BassModelResult& m, const std::vector<int>& ids) {
    using namespace bass_joint_json_detail;
    o << "{\"rms_before_db\":";
    num(o, m.rmsBeforeDb, 3);
    o << ",\"rms_after_db\":";
    num(o, m.rmsDb, 3);
    o << ",\"rms_together_before_db\":";
    num(o, m.rmsTogetherBeforeDb, 3);
    o << ",\"rms_together_after_db\":";
    num(o, m.rmsTogetherAfterDb, 3);
    o << ",\"preamp_db\":";
    num(o, m.preampDb, 2);
    o << ",\"q_max_used\":";
    num(o, m.qMaxUsed, 2);
    for (int c = 0; c < 2; ++c) {
        const BassChannelPlan& p = m.ch[c];
        o << (c == 0 ? ",\"left\":" : ",\"right\":") << "{\"level_db\":";
        num(o, p.levelDb, 2);
        o << ",\"max_boost_db\":";
        num(o, p.maxBoostDb, 2);
        o << ",\"above_band_max_db\":";
        num(o, p.aboveBandMaxDb, 2);
        o << ",\"bands\":[";
        for (size_t i = 0; i < p.bands.size(); ++i) {
            const AutoEqBand& b = p.bands[i];
            if (i) o << ',';
            // a meglévő EQ-sáv alakja (set_eq "bands" / "bandsR"): mode 0 = RLC BT, slope 0 = x1
            o << "{\"type\":" << b.type << ",\"mode\":0,\"slope\":0,\"freq\":";
            num(o, b.freq, 2);
            o << ",\"gain\":";
            num(o, b.gainDb, 2);
            o << ",\"q\":";
            num(o, b.q, 3);
            o << '}';
        }
        o << "]}";
    }
    o << ",\"points\":[";
    for (size_t i = 0; i < m.beforeDb.size() && i < ids.size(); ++i) {
        if (i) o << ',';
        o << "{\"point_id\":" << ids[i] << ",\"before_db\":";
        arr(o, m.beforeDb[i], 2);
        o << ",\"after_db\":";
        arr(o, i < m.afterDb.size() ? m.afterDb[i] : std::vector<double>{}, 2);
        o << '}';
    }
    o << "],\"loo\":{\"before_db\":";
    arr(o, m.looBeforeDb, 3);
    o << ",\"after_db\":";
    arr(o, m.looAfterDb, 3);
    o << ",\"mean_change_db\":";
    num(o, m.looMeanChangeDb, 3);
    o << ",\"worst_change_db\":";
    num(o, m.looWorstChangeDb, 3);
    o << ",\"passed\":" << (m.looPassed ? "true" : "false") << ",\"restarts\":" << m.looRestarts << '}';
    o << '}';
}

/**
 * A "bass_joint" számítás (a munkaszálon). Siker: az "analysis_result" JSON; hiba: üres szöveg, errCode a kód
 * (NO_POINTS | TOO_FEW_POINTS | BAD_POINT | GRID_MISMATCH | BAD_PARAMS | BAD_TARGET), badPointId a hibás pont (0: nincs).
 */
inline std::string runBassJointJob(const BassJointJob& job, int pointId, const std::string& channel, const std::string& req,
                                   std::string& errCode, int& badPointId) {
    using namespace bass_joint_json_detail;
    errCode.clear();
    badPointId = 0;
    // A kért pontok mind megvannak-e
    for (int id : job.requestedIds) {
        bool found = false;
        for (const auto& w : job.raws) found = found || w.id == id;
        if (!found) { errCode = "BAD_POINT"; badPointId = id; return {}; }
    }
    const std::vector<MeasurementSession::BassPairItem> items = MeasurementSession::computeBassPairs(job.raws, job.micCal);
    std::vector<BassPair> pts;
    std::vector<int> ids;
    for (const auto& it : items) {
        if (!it.pair.ok) {
            // kifejezetten kért pont nem használható: hiba; különben (minden pont) a nem „both” pont kimarad
            if (!job.requestedIds.empty()) { errCode = "BAD_POINT"; badPointId = it.pointId; return {}; }
            continue;
        }
        pts.push_back(it.pair);
        ids.push_back(it.pointId);
    }
    // A célgörbe a szobakorrekcióé, a sávrácson
    std::vector<double> target;
    if (!pts.empty()) {
        if (isPreserveTarget(job.targetCfg) && !job.preserveRef.empty()) {
            // S1: a cél a mérés teljes sávú görbéjéből készül, onnan kerül a sávrácsra
            const std::vector<FreqPoint> full = buildTargetCurve(job.preserveRef, job.targetCfg);
            for (double f : pts[0].freq) target.push_back(MeasurementSession::interpDb(full, static_cast<float>(f)));
        } else {
            std::vector<FreqPoint> ref;
            for (double f : pts[0].freq) ref.push_back({ static_cast<float>(f), 0.0f, 0.0f });
            for (const auto& fp : buildTargetCurve(ref, job.targetCfg)) target.push_back(fp.magDb);
        }
    }
    const BassJointResult r = optimizeBassJoint(pts, target, job.cfg);
    if (!r.ok) { errCode = r.error.empty() ? "BAD_PARAMS" : r.error; return {}; }

    const double sr = job.cfg.sampleRate;
    const int rank = job.cfg.kernelRank > 0 ? job.cfg.kernelRank : bassFirRankFor(sr);
    const double latency = 1.5 * static_cast<double>(1u << rank);   // az FFT-mód késése: 1,5·N minta

    std::ostringstream o;
    o << "{\"type\":\"analysis_result\",\"kind\":\"bass_joint\",\"point_id\":" << pointId << ",\"channel\":" << jsonStr(channel);
    if (!req.empty()) o << ",\"req\":" << jsonStr(req);
    o << ",\"mode\":\"" << bassPlayModeName(job.cfg.mode) << "\",\"chosen\":\"" << bassPlayModeName(r.chosen) << '"';
    o << ",\"sr\":";
    num(o, sr, 0);
    o << ",\"f_lo\":";
    num(o, job.cfg.fLo, 1);
    o << ",\"f_hi\":";
    num(o, job.cfg.fHi, 1);
    o << ",\"max_bands\":" << job.cfg.maxSections << ",\"max_boost_db\":";
    num(o, job.cfg.maxBoostDb, 2);
    // a futó beállításból vett értékek (tájékoztatás)
    o << ",\"subsonic_hz\":";
    num(o, job.cfg.subsonicHz, 0);
    o << ",\"mono_amount\":";
    num(o, job.cfg.mono.on ? job.cfg.mono.amount * 100.0 : 0.0, 1);
    o << ",\"mono_freq_hz\":";
    num(o, job.cfg.mono.freqHz, 1);
    o << ",\"decramp\":" << job.cfg.decramp << ",\"current_eq_mode\":" << job.currentEqMode;
    // a lineáris fázis: csak az FFT EQ-mód; a FIR / SPM modellje nincs megvalósítva
    o << ",\"linear_eq_mode\":" << kBassJointEqModeFft << ",\"fir_spm_modelled\":false,\"linear_kernel_rank\":" << rank
      << ",\"linear_latency_samples\":";
    num(o, latency, 0);
    o << ",\"linear_latency_ms\":";
    num(o, latency * 1000.0 / sr, 2);
    o << ",\"point_ids\":[";
    for (size_t i = 0; i < ids.size(); ++i) o << (i ? "," : "") << ids[i];
    o << "],\"freq\":";
    arr(o, r.freq, 3);
    o << ",\"target_db\":";
    arr(o, r.targetDb, 2);
    o << ",\"min_phase\":";
    if (r.minPhase.ok) bassModelJson(o, r.minPhase, ids);
    else o << "null";
    o << ",\"linear_phase\":";
    if (r.linearPhase.ok) bassModelJson(o, r.linearPhase, ids);
    else o << "null";
    o << ",\"preamp_db\":";
    num(o, (r.chosen == BassPlayMode::LinearPhase ? r.linearPhase : r.minPhase).preampDb, 2);
    o << '}';
    return o.str();
}

}  // namespace aqulify::room
