#pragma once
/**
 * @file compressor.hpp
 * @brief A Kompresszor (dynamics.hpp) a lánc beállításaival: a ParamData comp… mezőinek átadása, és mikor hat a modul.
 *
 * Hely a láncban: a Felharmonikusok után, a Stereo Tools előtt, vagyis a szobakorrekció előtt: a zenére figyel, nem a szobára.
 * Kikapcsolva, 0 %-on vagy csupa kikapcsolt sávval a lánc nem hívja, a jel érintetlen. Késése mindig 0.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>

#include "dynamics.hpp"
#include "param_block.hpp"

namespace ee_analyzer::comp {

static_assert(static_cast<size_t>(kCompMaxBands) == dynamics::kMaxBands, "a ParamData és a dynamics.hpp sávszáma eltér");

inline dynamics::Params toParams(const ParamData& d) {
    dynamics::Params p;
    p.enabled = d.has(kFlagCompressor);
    p.amountPct = d.compAmount;
    p.bands = d.compBands;
    std::copy(d.compXoverHz, d.compXoverHz + p.xoverHz.size(), p.xoverHz.begin());
    for (size_t b = 0; b < dynamics::kMaxBands; ++b) p.bandEnabled[b] = (d.compBandOn >> b & 1) != 0;
    std::copy(d.compBandAmount, d.compBandAmount + dynamics::kMaxBands, p.bandAmountPct.begin());
    p.attackMs = d.compAttackMs;
    p.releaseMs = d.compReleaseMs;
    p.maxUpDb = d.compMaxUpDb;
    p.maxDownDb = d.compMaxDownDb;
    p.noiseFloorDb = d.compNoiseFloorDb;
    p.sidechainHpHz = d.compSidechainHz;
    return p;
}

/** Hat-e a modul: bekapcsolva, és van sáv, amit mozgathat. */
inline bool active(const ParamData& d) { return d.has(kFlagCompressor) && dynamics::isActive(toParams(d)); }

/** A futó modul élő értékei a felületnek (bármely szálról). */
inline CompressorLive live(const dynamics::MeterData& m) {
    CompressorLive o;
    o.bands = m.bands;
    o.in = m.inputDb;
    o.out = m.outputDb;
    o.ref = m.refDb;
    std::copy(m.bandGainDb.begin(), m.bandGainDb.end(), o.gain);
    std::copy(m.bandInputDb.begin(), m.bandInputDb.end(), o.level);
    return o;
}

/** A közös memóriába (shared_state.hpp, compressorLive) és vissza; mezőnként atomi, a mérőhöz ennyi elég. */
using Shared = std::array<std::atomic<float>, 4 + 2 * static_cast<size_t>(kCompMaxBands)>;
inline void store(Shared& s, const CompressorLive& v) {
    const float head[4] = { static_cast<float>(v.bands), v.in, v.out, v.ref };
    for (size_t i = 0; i < 4; ++i) s[i].store(head[i], std::memory_order_relaxed);
    for (size_t b = 0; b < static_cast<size_t>(kCompMaxBands); ++b) {
        s[4 + b].store(v.gain[b], std::memory_order_relaxed);
        s[4 + kCompMaxBands + b].store(v.level[b], std::memory_order_relaxed);
    }
}
inline CompressorLive load(const Shared& s) {
    CompressorLive v;
    v.bands = static_cast<int32_t>(s[0].load(std::memory_order_relaxed));
    v.in = s[1].load(std::memory_order_relaxed);
    v.out = s[2].load(std::memory_order_relaxed);
    v.ref = s[3].load(std::memory_order_relaxed);
    for (size_t b = 0; b < static_cast<size_t>(kCompMaxBands); ++b) {
        v.gain[b] = s[4 + b].load(std::memory_order_relaxed);
        v.level[b] = s[4 + kCompMaxBands + b].load(std::memory_order_relaxed);
    }
    return v;
}

} // namespace ee_analyzer::comp
