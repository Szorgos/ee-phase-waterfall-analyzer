#pragma once
/**
 * @file multi_output_config.hpp
 * @brief A több kimenet beállításai (a DSP-lánc nélkül is használható: híd, platformrész, tesztek).
 * A feldolgozás: multi_output.hpp.
 */
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "param_block.hpp"

namespace ee_analyzer {
namespace multiout {

constexpr int kMaxOutputs = 4;
constexpr int kMaxCrossovers = kMaxOutputs - 1;
constexpr double kMaxDelayMs = 50.0;          // legfeljebb ~17 m távolságkülönbség
constexpr int kMaxWayBands = 10;              // útonkénti EQ legfeljebb 10 sáv (3.2)

enum class Mode : int32_t { Zones = 0, Crossover = 1 };

/** Egy kimenet beállításai. */
/** Útonkénti EQ (kizárólag aktív keresztváltóban hat; a zónák láncától teljesen független). */
struct WayEq {
    bool on = false;
    int32_t numBands = 0;
    std::array<EqBandPod, kMaxWayBands> bands{};   // típus: csak Bell / LoShelf / HiShelf
};

struct OutputConfig {
    bool enabled = true;
    int32_t band = -1;          // keresztváltóban: 0 = legalsó sáv … (vágási pontok száma) = legfelső; -1 = teljes jel
    float gainDb = 0.0f;        // -24 … +12 dB
    float delayMs = 0.0f;       // 0 … 50 ms
    bool invert = false;        // polaritásfordítás (pl. fordítva bekötött hangszóró)
    ParamData chain = transparentParams();   // független zónában a kimenet saját lánca; keresztváltóban csak az 1.-é él
    WayEq way{};                             // az út saját EQ-ja keresztváltó módban
};

struct MultiConfig {
    bool enabled = false;                            // a motor használja: kikapcsolva csak az 1. kimenet szól (a régi út)
    Mode mode = Mode::Zones;
    int32_t numOutputs = 2;                          // 2–4
    int32_t numCrossovers = 1;                       // keresztváltóban 1–3 vágási pont (2–4 sáv)
    std::array<float, kMaxCrossovers> crossoverHz{ { 80.0f, 2500.0f, 8000.0f } };
    int32_t slopeDbPerOct = 24;                      // 12 / 24 / 48
    std::array<OutputConfig, kMaxOutputs> outputs{};
};

/** Érvényes tartományba igazítás (a felületről vagy fájlból érkező beállításra). */
/** Egy út EQ-jának érvényes tartományba igazítása (K12: legfeljebb 10 sáv, +6 dB plafon). */
inline void sanitizeWayEq(WayEq& w) {
    w.numBands = std::clamp(w.numBands, 0, kMaxWayBands);
    for (auto& b : w.bands) {
        if (b.type != static_cast<int32_t>(EqBandType::Bell) &&
            b.type != static_cast<int32_t>(EqBandType::LoShelf) &&
            b.type != static_cast<int32_t>(EqBandType::HiShelf)) {
            b.type = static_cast<int32_t>(EqBandType::Bell);
        }
        if (!std::isfinite(b.freq)) b.freq = 1000.0f;
        if (!std::isfinite(b.gainDb)) b.gainDb = 0.0f;
        if (!std::isfinite(b.q)) b.q = 1.0f;
        b.freq = std::clamp(b.freq, 20.0f, 20000.0f);
        b.gainDb = std::clamp(b.gainDb, -18.0f, 6.0f);
        b.q = std::clamp(b.q, 0.3f, 10.0f);
    }
}

inline void sanitize(MultiConfig& c) {
    c.mode = c.mode == Mode::Crossover ? Mode::Crossover : Mode::Zones;
    c.numOutputs = std::clamp(c.numOutputs, 2, kMaxOutputs);
    c.numCrossovers = std::clamp(c.numCrossovers, 1, kMaxCrossovers);
    if (c.slopeDbPerOct != 12 && c.slopeDbPerOct != 48) c.slopeDbPerOct = 24;
    for (auto& f : c.crossoverHz) if (!std::isfinite(f)) f = 1000.0f;
    for (auto& f : c.crossoverHz) f = std::clamp(f, 20.0f, 20000.0f);
    std::sort(c.crossoverHz.begin(), c.crossoverHz.begin() + c.numCrossovers);
    for (int k = 0; k < kMaxOutputs; ++k) {
        auto& o = c.outputs[k];
        if (!std::isfinite(o.gainDb)) o.gainDb = 0.0f;
        if (!std::isfinite(o.delayMs)) o.delayMs = 0.0f;
        o.gainDb = std::clamp(o.gainDb, -24.0f, 12.0f);
        o.delayMs = std::clamp(o.delayMs, 0.0f, static_cast<float>(kMaxDelayMs));
        o.band = std::clamp(o.band, -1, c.numCrossovers);
        sanitizeParams(o.chain);
        o.chain.flags &= ~kProfileLoadMask;   // profil csak a fő láncra töltődik
        // Zár (S10, terv 4.3, US11800309 (iii)): kimenetenként eltérő all-pass szűrő nem lehet. A közös fázissimítás
        // csak a fő láncban él; keresztváltóban az a vágás előtt minden utat egyformán ér. A zónák saját lánca ezért
        // mindig kikapcsolt blokkot kap, bárhonnan jön a beállítás (WS, fájl, motor). Kivétel csak a keresztváltó
        // közös lánca (az 1. kimeneté), amikor nincs külső fő lánc: az is a vágás előtt fut.
        if (k > 0 || c.mode == Mode::Zones) {
            o.chain.set(kFlagPhaseSmooth, false);
            o.chain.psCount = 0;
        }
        sanitizeWayEq(o.way);
    }
}

/**
 * Változtat-e a több kimenet a jelen (a „Bitpontos” jelzéshez). Keresztváltóban mindig; független zónákban, ha bármelyik
 * bekapcsolt kimenet szintje, késleltetése vagy polaritása nem alapállás, vagy a 2–4. kimenet saját lánca módosít. Az 1.
 * kimenet lánca a fő lánc, azt a hívó nézi. chainModifies: ParamData -> bool.
 */
template <class F>
inline bool altersSignal(const MultiConfig& c, F&& chainModifies) {
    if (!c.enabled) return false;
    if (c.mode == Mode::Crossover) return true;
    if (!c.outputs[0].enabled) return true;
    for (int k = 0; k < std::clamp(c.numOutputs, 1, kMaxOutputs); ++k) {
        const OutputConfig& o = c.outputs[k];
        if (!o.enabled) continue;
        if (o.gainDb != 0.0f || o.delayMs != 0.0f || o.invert || (k > 0 && chainModifies(o.chain))) return true;
    }
    return false;
}

} // namespace multiout
} // namespace ee_analyzer
