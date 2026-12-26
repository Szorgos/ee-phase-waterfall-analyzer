#pragma once
/**
 * @file room_analysis.hpp
 * @brief Az R1 elemzések („analysis_request” → „analysis_result”) JSON-válasza a megtartott, mért IR-ből.
 *
 * kind: "acoustics" (EDT/T20/T30, C50/C80/D50/Ts sávonként és szélessávban), "etc", "step", "csd";
 * R3a (phase_analysis.hpp): "phase", "group_delay", "min_phase", "excess" (opcionális window_ms), "fdw" (cycles).
 * "resonances" (room_resonances.hpp): a szoba zengései és az állandó zajok; "spectrogram" (ir_spectrogram.hpp): idő–frekvencia kép.
 * A motor csak számot és kódot küld, kész mondatot nem (a felület fordít). Érvénytelen értéknél null.
 * Háttérszálon hívandó (ws_bridge: az elemző munkaszál); a valós idejű szálhoz nem nyúl.
 */

#include "excess_common.hpp"
#include "ir_spectrogram.hpp"
#include "ir_views.hpp"
#include "phase_analysis.hpp"
#include "room_acoustics.hpp"
#include "room_resonances.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace aqulify::room {

struct AnalysisRequest {
    std::string kind;          // "acoustics" | "etc" | "step" | "csd" | R3a: "phase" | "group_delay" | "min_phase" | "excess" | "fdw" | "resonances" | "spectrogram"
    bool third = false;        // acoustics: harmadoktáv (különben oktáv)
    double lenMs = 0.0;        // etc / step: az ablak hossza a fő csúcs után (0: alapérték)
    CsdParams csd;
    SpectrogramParams spec;    // spectrogram: a mezők nevei a csd-éi (range_ms, slices, points, f_min, f_max)
    double windowMs = 0.0;     // R3a fázisfajták: 0 = a teljes IR, különben kPhaseWindowMinMs..kPhaseWindowMaxMs
    double cycles = 15.0;      // fdw: az ablak hossza ciklusban (kFdwMinCycles..kFdwMaxCycles); excess_common: alap 6
    double excessBandLoHz = kExcessDefaultBandLoHz;   // excess_common: alsó sávhatár
    double excessBandHiHz = kExcessDefaultBandHiHz;   // excess_common: felső sávhatár
};

/** Az R3a határai (a híd ezekre vág). */
constexpr double kPhaseWindowMinMs = 5.0;
constexpr double kPhaseWindowMaxMs = 2000.0;
constexpr double kFdwDefaultCycles = 15.0;
constexpr double kFdwMinCycles = 1.0;
constexpr double kFdwMaxCycles = 200.0;

/** Az R3a fázisfajtái (a teljes IR-ből vagy rögzített ablakkal). */
inline bool isPhaseKind(const std::string& k) {
    return k == "phase" || k == "group_delay" || k == "min_phase" || k == "excess";
}

/** Az etc/step alapértékei és határai. */
constexpr double kEtcDefaultMs = 300.0;
constexpr double kStepDefaultMs = 50.0;
constexpr double kViewMinMs = 5.0;
constexpr double kViewMaxMs = 2000.0;
constexpr double kViewPreMs = 5.0;
constexpr size_t kViewMaxPoints = 3000;
// A vízesés mérete: alapból 30 × 200 (CsdParams), kérésre sűrűbb, legfeljebb annyi cella, mint a spektrogramé
constexpr int kCsdMaxSlices = 120;
constexpr int kCsdMaxPoints = 240;
static_assert(kCsdMaxSlices * kCsdMaxPoints <= kSpecMaxCells);

inline bool isAnalysisKind(const std::string& k) {
    return k == "acoustics" || k == "etc" || k == "step" || k == "csd" || isPhaseKind(k) || k == "fdw" ||
           k == "resonances" || k == "spectrogram" ||
           k == "excess_common" || k == "bass_joint" ||   // bass_joint: Basszus-összhang L2 (bass_joint_json.hpp)
           k == "detailed_correction" ||                  // Részletes korrekció (detailed_json.hpp)
           k == "sub_align" || k == "sub_align_polarity"; // 2.1 mélynyomó-illesztés L2 (sub_align_json.hpp)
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

/** A "resonances" válasz mezői: a zengések (items) és az állandó zajok (noises), frekvencia szerint. */
inline void resonancesJson(std::ostringstream& o, const ResonanceResult& r) {
    auto field = [&o](const char* key, double v, int prec) {
        o << ",\"" << key << "\":";
        num(o, v, prec);
    };
    auto seen = [](Seen s) { return s == Seen::Yes ? "yes" : (s == Seen::No ? "no" : "unknown"); };
    field("window_ms", r.windowMs, 1);
    field("pre_ms", r.preMs, 1);
    field("pre_min_hz", r.preMinHz, 1);   // ez alatt a hang előtti részből nem dönthető el, volt-e ott zaj
    o << ",\"items\":[";
    for (size_t i = 0; i < r.items.size(); ++i) {
        const Resonance& x = r.items[i];
        o << (i ? ",{\"hz\":" : "{\"hz\":");
        num(o, x.hz, 2);
        field("hz_err", x.hzErr, 2);
        field("level_db", x.levelDb, 1);
        field("t60_s", x.t60Sec, 3);        // null: a lecsengési ideje nem határozható meg
        field("t60_err_s", x.t60ErrSec, 3);
        field("snr_db", x.snrDb, 1);
        o << ",\"reliable\":" << (x.reliable ? "true" : "false") << ",\"flags\":[";
        const auto names = resonanceFlagNames(x.flags);
        for (size_t k = 0; k < names.size(); ++k) o << (k ? ",\"" : "\"") << names[k] << '"';
        o << "]}";
    }
    o << "],\"noises\":[";
    for (size_t i = 0; i < r.noises.size(); ++i) {
        const SteadyNoise& x = r.noises[i];
        o << (i ? ",{\"hz\":" : "{\"hz\":");
        num(o, x.hz, 2);
        field("hz_err", x.hzErr, 2);
        // Hálózati eredetnél 50 vagy 60 és a felharmonikus sorszáma (1: az alap); másnál null
        if (x.mainsHz > 0) o << ",\"mains_hz\":" << x.mainsHz << ",\"harmonic\":" << x.harmonic;
        else o << ",\"mains_hz\":null,\"harmonic\":null";
        o << ",\"before\":\"" << seen(x.before) << "\",\"after\":\"" << seen(x.after) << "\",\"uncertain\":"
          << (x.uncertain ? "true" : "false") << '}';
    }
    o << ']';
}
}  // namespace detail

/**
 * Az "analysis_result" JSON-ja, vagy üres szöveg, ha az elemzés nem készülhetett el (ANALYSIS_FAILED).
 * req: a kérés saját azonosítója (a hívó tisztítja; üres: nem kerül bele).
 * sweepSec: a pont mérőjelének hossza (R3a: a minimálfázis érvényes sávjához; 0: a teljes sweep-sáv).
 * noise: a pont mérés előtti csendjének elemzése ("resonances", "spectrogram"); nélküle az állandó zaj csak az IR-ből ismerhető fel.
 * stop: "csd": szeletenként megkérdezett megszakítás (true: üres válasz).
 */
inline std::string analysisResultJson(const AnalysisRequest& rq, int pointId, const std::string& channel,
                                      const std::string& req, const std::vector<float>& ir, double peak, uint32_t sr,
                                      const std::vector<FreqPoint>& micCal = {}, double sweepSec = 0.0,
                                      const NoiseProfile* noise = nullptr, const std::function<bool()>& stop = {}) {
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
    if (rq.kind == "resonances") {
        ResonanceParams p;
        p.micCal = micCal;
        const ResonanceResult r = computeResonances(ir, peak, sr, noise && noise->ok ? noise : nullptr, p);
        if (!r.ok) return {};
        detail::resonancesJson(o, r);
        o << '}';
        return o.str();
    }
    if (rq.kind == "spectrogram") {
        const SpectrogramView v = computeSpectrogram(ir, peak, sr, rq.spec, noise && noise->ok ? noise : nullptr, micCal);
        if (!v.ok) return {};
        o << ",\"pre_ms\":";
        detail::num(o, v.preMs, 1);
        o << ",\"pre_min_hz\":";
        detail::num(o, v.preMinHz, 1);
        o << ",\"t_ms\":";
        detail::floats(o, v.tMs, 2);
        o << ",\"f\":";
        detail::floats(o, v.freq, 2);
        o << ",\"win_ms\":";
        detail::floats(o, v.winMs, 1);
        o << ",\"db\":[";
        for (size_t s = 0; s < v.db.size(); ++s) {
            if (s) o << ',';
            detail::floats(o, v.db[s], 1);
        }
        o << ']';
        if (!v.noiseDb.empty()) {   // csak ha a mérés előtti csend elemzése megvan
            o << ",\"noise_db\":";
            detail::floats(o, v.noiseDb, 1);
        }
        o << '}';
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
    if (isPhaseKind(rq.kind)) {
        // R3a: a fázis és a csoportkésleltetés a fő csúcshoz képest; window_ms 0 = a teljes IR
        const double win = rq.windowMs > 0.0 ? std::clamp(rq.windowMs, kPhaseWindowMinMs, kPhaseWindowMaxMs) : 0.0;
        const PhaseAnalysis p =
            computePhaseAnalysis(ir, peak, sr, win, micCal, 10.0, 20000.0, 48, sweepValidBand(sweepSec));
        if (!p.ok) return {};
        o << ",\"window_ms\":";
        detail::num(o, p.windowMs, 1);
        o << ",\"f\":";
        detail::floats(o, p.freq, 3);
        if (rq.kind == "phase") {
            o << ",\"db\":";
            detail::floats(o, p.magDb, 2);
            o << ",\"ph\":";
            detail::floats(o, p.phaseDeg, 2);
            o << ",\"ph_unwrap\":";
            detail::floats(o, p.phaseUnwrappedDeg, 2);
        } else if (rq.kind == "group_delay") {
            o << ",\"gd_ms\":";
            detail::floats(o, p.gdMs, 4);
        } else if (rq.kind == "min_phase") {
            o << ",\"ph\":";
            detail::floats(o, p.minPhaseDeg, 2);
            o << ",\"gd_ms\":";
            detail::floats(o, p.minGdMs, 4);
        } else {   // excess
            o << ",\"ph\":";
            detail::floats(o, p.excessPhaseDeg, 2);
            o << ",\"gd_ms\":";
            detail::floats(o, p.excessGdMs, 4);
        }
        o << '}';
        return o.str();
    }
    if (rq.kind == "fdw") {
        const double cyc = std::clamp(rq.cycles, kFdwMinCycles, kFdwMaxCycles);
        const FdwResult fr = computeFdw(ir, peak, sr, cyc, micCal);
        if (!fr.ok) return {};
        o << ",\"cycles\":";
        detail::num(o, fr.cycles, 2);
        o << ",\"f\":";
        detail::floats(o, fr.freq, 3);
        o << ",\"db\":";
        detail::floats(o, fr.magDb, 2);
        o << ",\"ph\":";
        detail::floats(o, fr.phaseDeg, 2);
        o << ",\"ph_unwrap\":";
        detail::floats(o, fr.phaseUnwrappedDeg, 2);
        o << ",\"win_ms\":";
        detail::floats(o, fr.winMs, 3);
        o << '}';
        return o.str();
    }
    // csd
    const CsdView c = computeCsd(ir, peak, sr, rq.csd, micCal, stop);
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

/**
 * B1: a többpontos közös többletfázis-elemzés ("excess_common") "analysis_result" JSON-válasza.
 * Mezők (terv 7. fejezet): freq, excess_deg, excess_gd_ms, spread_deg, coherence, correctable, point_ids, loo_ok.
 * B1b (opcionális bővítés): dip_bands, raw_correctable, loo_fail_ids, params {band_lo, band_hi, cycles, coh_lo,
 * coh_hi, coh_split_hz, min_gd_ms, min_span_oct} – a ténylegesen használt (vágott) értékek és a motor küszöbei.
 * B1c: a loo_ok jelentése: minden egyes pont kihagyásakor minden raw_correctable sáv stabil (legalább 80%-a megmarad,
 * a szélei legfeljebb 1/6 oktávot mozdulnak; a kihagyott részhalmaz lazább koherencia-küszöbbel dönt, a |τ| ≥ 0,2 ms
 * zajküszöb ott is ugyanaz). A loo_fail_ids azok a
 * pontok, amelyek kihagyásakor ez nem teljesül; üres ⇔ loo_ok. A correctable a teljes halmaz és minden kihagyás
 * metszete. A params továbbra is a teljes halmaz (szigorú) küszöbeit adja.
 * Üres, ha az elemzés nem sikerült.
 */
inline std::string excessCommonResultJson(const ExcessCommonResult& r, int pointId, const std::string& channel,
                                          const std::string& req, uint32_t sr) {
    if (!r.ok || sr == 0) return {};
    std::ostringstream o;
    o << "{\"type\":\"analysis_result\",\"kind\":\"excess_common\",\"point_id\":" << pointId << ",\"channel\":\""
      << channel << '"';
    if (!req.empty()) o << ",\"req\":\"" << req << '"';
    o << ",\"sr\":" << sr;
    o << ",\"freq\":";
    detail::floats(o, r.freq, 3);
    o << ",\"excess_deg\":";
    detail::floats(o, r.excessDeg, 2);
    o << ",\"excess_gd_ms\":";
    detail::floats(o, r.excessGdMs, 4);
    o << ",\"spread_deg\":";
    detail::floats(o, r.spreadDeg, 2);
    o << ",\"coherence\":";
    detail::floats(o, r.coherence, 4);
    o << ",\"correctable\":[";
    for (size_t i = 0; i < r.correctable.size(); ++i) {
        if (i) o << ',';
        o << '[';
        detail::num(o, r.correctable[i].loHz, 2);
        o << ',';
        detail::num(o, r.correctable[i].hiHz, 2);
        o << ']';
    }
    o << "],\"point_ids\":[";
    for (size_t i = 0; i < r.pointIds.size(); ++i) {
        if (i) o << ',';
        o << r.pointIds[i];
    }
    o << "],\"loo_ok\":" << (r.looOk ? "true" : "false");
    // B1b: opcionális, csak bővítő mezők (a régi kliens figyelmen kívül hagyja őket)
    auto bands = [&o](const char* key, const std::vector<FreqBand>& v) {
        o << ",\"" << key << "\":[";
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) o << ',';
            o << '[';
            detail::num(o, v[i].loHz, 2);
            o << ',';
            detail::num(o, v[i].hiHz, 2);
            o << ']';
        }
        o << ']';
    };
    bands("dip_bands", r.dipBands);
    bands("raw_correctable", r.rawCorrectable);
    o << ",\"loo_fail_ids\":[";
    for (size_t i = 0; i < r.looFailIds.size(); ++i) {
        if (i) o << ',';
        o << r.looFailIds[i];
    }
    o << "],\"params\":{\"band_lo\":";
    detail::num(o, r.usedBandLoHz, 2);
    o << ",\"band_hi\":";
    detail::num(o, r.usedBandHiHz, 2);
    o << ",\"cycles\":";
    detail::num(o, r.usedCycles, 2);
    o << ",\"coh_lo\":";
    detail::num(o, kExcessCoherenceLo, 4);
    o << ",\"coh_hi\":";
    detail::num(o, kExcessCoherenceHi, 4);
    o << ",\"coh_split_hz\":";
    detail::num(o, kExcessCoherenceSplitHz, 2);
    o << ",\"min_gd_ms\":";
    detail::num(o, kExcessMinGdMs, 4);
    o << ",\"min_span_oct\":";
    detail::num(o, kExcessMinSpanOct, 6);
    o << "}}";
    return o.str();
}

}  // namespace aqulify::room
