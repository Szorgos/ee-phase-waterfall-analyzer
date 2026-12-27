#pragma once
/**
 * @file compressor_json.hpp
 * @brief A Kompresszor üzenetei (caps "compressor"): state.compressor, set_compressor, a profil "chain" része, és az élő
 *        értékek (spectrum.cx). Nem valós idejű szálról hívandó. A minta a harmonics_json.hpp.
 */
#include <string>

#include "compressor.hpp"
#include "module_json.hpp"
#include "param_block.hpp"

namespace ee_analyzer::comp {

/** A hangzásbeállítások; az A/B külön kezelendő (nem profiladat). */
inline void readSettings(const modjson::Reader& r, ParamData& p) {
    r.real("amount", p.compAmount);
    r.integer("bands", p.compBands);
    r.reals("xover", p.compXoverHz, kCompMaxBands - 1);
    r.bits("on", p.compBandOn, kCompMaxBands);
    r.reals("pct", p.compBandAmount, kCompMaxBands);
    r.real("attack", p.compAttackMs);
    r.real("release", p.compReleaseMs);
    r.real("maxUp", p.compMaxUpDb);
    r.real("maxDown", p.compMaxDownDb);
    r.real("floor", p.compNoiseFloorDb);
    r.real("sidechain", p.compSidechainHz);
    r.toggle("match", p.compMatch);
}

/** set_compressor: üres válasz = rendben; különben a hibás mező neve, és p nem változik. */
inline std::string applyMessage(const json::Value& msg, ParamData& p) {
    std::string bad;
    ParamData d = p;
    const modjson::Reader r(&msg, bad);
    readSettings(r, d);
    r.toggle("compare", d.compCompare);
    if (bad.empty()) p = d;
    return bad;
}

/** A profil teljes hanglánca: a hibás vagy hiányzó mező marad, az A/B mindig megszűnik. */
inline void applyChainSection(const json::Value& chain, ParamData& p) {
    const json::Value* sec = chain.get("compressor");
    std::string ignored;
    readSettings(modjson::Reader(sec && sec->type == json::Value::Type::Object ? sec : nullptr, ignored), p);
    p.compCompare = 0;
}

inline std::string stateJson(const ParamData& p) {
    modjson::Writer w;
    w.real("amount", p.compAmount).integer("bands", p.compBands).reals("xover", p.compXoverHz, kCompMaxBands - 1, 1);
    w.bits("on", p.compBandOn, kCompMaxBands).reals("pct", p.compBandAmount, kCompMaxBands);
    w.real("attack", p.compAttackMs).real("release", p.compReleaseMs).real("maxUp", p.compMaxUpDb).real("maxDown", p.compMaxDownDb);
    w.real("floor", p.compNoiseFloorDb).real("sidechain", p.compSidechainHz);
    return w.integer("match", p.compMatch).integer("compare", p.compCompare).done();
}

/**
 * spectrum.cx: in / out = a be- és a kimenő szint (20 ms-os RMS, dBFS), ref = a felvétel átlaga ugyanígy, gain = sávonként a
 * pillanatnyi változtatás (dB; + emel, - visszavesz), level = a sávok bemenő szintje. Üres, ha a modul nem fut.
 */
inline std::string liveJson(const CompressorLive& v) {
    if (v.bands <= 0) return {};
    const size_t n = static_cast<size_t>(std::min(v.bands, kCompMaxBands));
    return modjson::Writer().real("in", v.in, 1).real("out", v.out, 1).real("ref", v.ref, 1).reals("gain", v.gain, n, 1)
        .reals("level", v.level, n, 1).done();
}

} // namespace ee_analyzer::comp
