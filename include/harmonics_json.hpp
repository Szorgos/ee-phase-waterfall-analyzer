#pragma once
/**
 * @file harmonics_json.hpp
 * @brief A Felharmonikusok üzenetei (caps "harmonics"): state.harmonics, set_harmonics, a profil "chain" része, az élő
 *        H2–H5 (spectrum.hx) és a futó jelleggörbe (harmonics_model). Nem valós idejű szálról hívandó.
 */
#include <string>

#include "harmonics.hpp"
#include "module_json.hpp"
#include "param_block.hpp"

namespace ee_analyzer::harm {

/** A hangzásbeállítások; az A/B és az önálló sáv külön kezelendő (nem profiladat). */
inline void readSettings(const modjson::Reader& r, ParamData& p) {
    r.integer("mode", p.harmMode);
    r.real("amount", p.harmAmount);
    r.integer("bands", p.harmBands);
    r.reals("xover", p.harmXoverHz, kHarmMaxBands - 1);
    r.bits("on", p.harmBandOn, kHarmMaxBands);
    r.table("pct", p.harmPct, kHarmMaxBands);
    r.integer("dynamics", p.harmDynamics);
    r.toggle("match", p.harmMatch);
    const modjson::Reader t = r.section("tube");
    t.integer("topology", p.harmTubeTopology);
    t.real("drive", p.harmTubeDrive);
    t.integer("mismatch", p.harmTubeMismatch);
    t.integer("load", p.harmTubeLoad);
}

/** set_harmonics: üres válasz = rendben; különben a hibás mező neve, és p nem változik. */
inline std::string applyMessage(const json::Value& msg, ParamData& p) {
    std::string bad;
    ParamData d = p;
    const modjson::Reader r(&msg, bad);
    readSettings(r, d);
    r.integer("solo", d.harmSolo);
    r.toggle("compare", d.harmCompare);
    if (bad.empty()) p = d;
    return bad;
}

/** A profil teljes hanglánca: a hibás vagy hiányzó mező marad, az A/B és az önálló sáv mindig megszűnik. */
inline void applyChainSection(const json::Value& chain, ParamData& p) {
    const json::Value* sec = chain.get("harmonics");
    std::string ignored;
    readSettings(modjson::Reader(sec && sec->type == json::Value::Type::Object ? sec : nullptr, ignored), p);
    p.harmCompare = 0;
    p.harmSolo = 0;
}

inline std::string stateJson(const ParamData& p) {
    modjson::Writer t;
    t.integer("topology", p.harmTubeTopology).real("drive", p.harmTubeDrive).integer("mismatch", p.harmTubeMismatch).integer("load", p.harmTubeLoad);
    modjson::Writer w;
    w.integer("mode", p.harmMode).real("amount", p.harmAmount).integer("bands", p.harmBands);
    w.reals("xover", p.harmXoverHz, kHarmMaxBands - 1, 1).bits("on", p.harmBandOn, kHarmMaxBands).table("pct", p.harmPct, kHarmMaxBands);
    w.integer("dynamics", p.harmDynamics).integer("match", p.harmMatch).integer("solo", p.harmSolo).integer("compare", p.harmCompare);
    return w.raw("tube", t.done()).done();
}

/**
 * spectrum.hx: in = a modul bemenő csúcsa a névleges kivezérléshez képest; db = a futó görbe 2.–5. felharmonikusa egy ekkora
 * csúcsú szinuszon, az alaphanghoz képest. Számított érték, nem a zene mért torzítása. -120 dB alatt null.
 */
inline std::string liveJson(const ParamData& p, double in) {
    double h[4];
    curveHarmonics(curveIndex(p), in, h);
    std::string db = "[";
    for (int k = 0; k < 4; ++k) {
        if (k) db += ',';
        db += h[k] < -120.0 ? "null" : modjson::Writer::number(h[k], 1);
    }
    return modjson::Writer().real("in", in, 3).raw("db", db + ']').done();
}

/** harmonics_model: a futó jelleggörbe a digitális bemenet (-1 … 1) szerint, és a visszahatás átvitele. */
inline std::string modelJson(const ParamData& p, double seq) {
    constexpr int kPts = 65, kFreqs = 64;
    double x[kPts], y[kPts], f[kFreqs], db[kFreqs];
    const double k = p.harmTubeDrive / kTubeRealistic;
    const auto* seg = tables().seg[curveIndex(p)];
    for (int i = 0; i < kPts; ++i) {
        x[i] = 2.0 * i / (kPts - 1) - 1.0;
        y[i] = x[i] + (k > 1e-6 ? Tables::eval(seg, x[i] * k) / k : 0.0);
    }
    std::string load = "null";
    if (p.harmTubeLoad > 0) {
        for (int i = 0; i < kFreqs; ++i) {
            f[i] = 20.0 * std::pow(1000.0, static_cast<double>(i) / (kFreqs - 1));
            db[i] = loadDb(p.harmTubeLoad, f[i]);
        }
        load = modjson::Writer().reals("freq", f, kFreqs, 1).reals("db", db, kFreqs, 3).done();
    }
    modjson::Writer w;
    w.raw("type", "\"harmonics_model\"");
    if (seq >= 0.0) w.real("seq", seq, 0);
    return w.integer("topology", p.harmTubeTopology).real("drive", p.harmTubeDrive).integer("mismatch", p.harmTubeMismatch)
        .reals("x", x, kPts, 4).reals("y", y, kPts, 5).raw("load", load).done();
}

} // namespace ee_analyzer::harm
