/**
 * @file ee_dsp_misc.cpp
 * @brief Bass Enhancer (Calf) és Crossfeed (libbs2b), az EasyEffects beállítás-leképezésével.
 *
 * EasyEffects (src/bass_enhancer.cpp, src/crossfeed.cpp, src/plugin_base.cpp):
 *   - minden modul: bemeneti erősítés -> plugin -> kimeneti erősítés
 *   - Bass Enhancer: "amount" dB -> lineáris, "drive" = harmonics, "freq" = scope, "floor", "blend",
 *     "floor_active", "listen"; a Calf saját level_in / level_out portja 1
 *   - Crossfeed: bs2b fcut (Hz) és feed (dB * 10)
 * Szóló hang közben az új beállítás átúsztatva lép életbe (param_glide.hpp, UnitFade).
 */
#include "ee_dsp.hpp"
#include "param_glide.hpp"

#include <algorithm>
#include <cmath>

#include "calf_bass_enhancer.h"
extern "C" {
#include "bs2b.h"
}

namespace ee_analyzer::ee {

// ============================================================ Bass Enhancer (Calf)
namespace {

struct BassParams {
    float amount = 1.0f, drive = 8.5f, freq = 100.0f, floor = 20.0f, blend = 0.0f, floorActive = 0.0f, listen = 0.0f;
    float inGain = 1.0f, outGain = 1.0f;
    bool operator==(const BassParams&) const = default;
};

/** A Calf-példány a be- és kimeneti erősítésével együtt. */
struct BassUnit {
    calf_plugins::calf_bass_enhancer calf;
    float inGain = 1.0f, outGain = 1.0f;

    void set(const BassParams& b) {
        auto& c = calf.p;
        c.amount = b.amount;
        c.drive = b.drive;
        c.freq = b.freq;
        c.floor = b.floor;
        c.blend = b.blend;
        c.floor_active = b.floorActive;
        c.listen = b.listen;
        calf.params_changed();
        inGain = b.inGain;
        outGain = b.outGain;
    }

    void process(float* L, float* R, size_t n) {
        if (inGain != 1.0f)
            for (size_t i = 0; i < n; ++i) { L[i] *= inGain; R[i] *= inGain; }
        calf.process(L, R, L, R, static_cast<uint32_t>(n));
        if (outGain != 1.0f)
            for (size_t i = 0; i < n; ++i) { L[i] *= outGain; R[i] *= outGain; }
    }
};

} // namespace

struct BassEnhancer::Impl {
    UnitFade<BassUnit, BassParams> fade;
    uint32_t sr = 0;
};

BassEnhancer::BassEnhancer() : p_(std::make_unique<Impl>()) {}
BassEnhancer::~BassEnhancer() = default;

void BassEnhancer::setSampleRate(uint32_t sr) {
    if (sr == p_->sr) return;
    // Az LV2 hoszt új mintavételnél új példányt hoz létre (instantiate -> set_sample_rate -> activate)
    BassUnit u;
    p_->sr = sr;
    u.calf.set_sample_rate(sr);
    u.calf.activate();
    p_->fade.init(u, sr);
}

void BassEnhancer::update(const ParamData& d) {
    BassParams b;
    b.amount = static_cast<float>(std::pow(10.0, d.bassAmountDb / 20.0)); // BIND_LV2_PORT_DB("amount", ..., false)
    b.drive = d.bassHarmonics;
    b.freq = d.bassScopeHz;
    b.floor = d.bassFloorHz;
    b.blend = d.bassBlend;
    b.floorActive = d.bassFloorActive ? 1.0f : 0.0f;
    b.listen = d.bassListen ? 1.0f : 0.0f;
    b.inGain = dbToGain(d.bassInputGainDb);
    b.outGain = dbToGain(d.bassOutputGainDb);
    p_->fade.update(b);
}

void BassEnhancer::process(float* L, float* R, size_t n) {
    if (p_->sr == 0) return;
    p_->fade.process(L, R, n);
    const float h = p_->fade.unit().calf.harmonics_level();
    harmonicsDb_.store(h > 1e-5f ? 20.0f * std::log10(h) : -100.0f, std::memory_order_relaxed);
}

void BassEnhancer::settle() { p_->fade.settle(); }

void BassEnhancer::reset() {
    p_->fade.settle();
    p_->fade.unit().calf.reset();
}

// ============================================================ Crossfeed (libbs2b)
namespace {

struct CrossfeedParams {
    int fcut = 0, feed = 0;
    bool operator==(const CrossfeedParams&) const = default;
};

struct CrossfeedUnit {
    t_bs2bd bs2b{};

    void set(const CrossfeedParams& c) {
        if (c.fcut != 0) bs2b_set_level(&bs2b, static_cast<uint32_t>(c.fcut) | (static_cast<uint32_t>(c.feed) << 16));
    }

    void process(float* L, float* R, size_t n) {
        constexpr size_t kChunk = 512;
        float data[2 * kChunk];
        for (size_t done = 0; done < n; done += kChunk) {
            const size_t m = std::min(n - done, kChunk);
            for (size_t i = 0; i < m; ++i) { data[2 * i] = L[done + i]; data[2 * i + 1] = R[done + i]; }
            bs2b_cross_feed_f(&bs2b, data, static_cast<int>(m));
            for (size_t i = 0; i < m; ++i) { L[done + i] = data[2 * i]; R[done + i] = data[2 * i + 1]; }
        }
    }
};

} // namespace

struct Crossfeed::Impl {
    UnitFade<CrossfeedUnit, CrossfeedParams> fade;
    uint32_t sr = 0;
};

Crossfeed::Crossfeed() : p_(std::make_unique<Impl>()) {
    if (t_bs2bdp b = bs2b_open()) {   // a könyvtár kezdőértékei
        CrossfeedUnit u;
        u.bs2b = *b;
        p_->sr = bs2b_get_srate(b);
        p_->fade.init(u, p_->sr);
        bs2b_close(b);
    }
}
Crossfeed::~Crossfeed() = default;

void Crossfeed::setSampleRate(uint32_t sr) {
    if (p_->sr == 0 || p_->sr == sr) return;
    CrossfeedUnit u = p_->fade.unit();
    bs2b_set_srate(&u.bs2b, sr);
    p_->sr = sr;
    p_->fade.init(u, sr);
}

void Crossfeed::update(const ParamData& d) {
    // bs2b: fcut Hz-ben, feed tized dB-ben. (Az EasyEffects 8.x a feed-et egész dB-re vágja, és az fcut
    // változását tévesen a feed-re küldi; itt a könyvtár mindkét értéket a beállított pontossággal kapja,
    // így a 4,5 dB-es Bauer és a 9,5 dB-es Jan Meier szint pontosan érvényesül.)
    CrossfeedParams c;
    c.fcut = static_cast<int>(std::lround(d.crossfeedFcut));
    c.feed = static_cast<int>(std::lround(d.crossfeedFeedDb * 10.0f));
    p_->fade.update(c);
}

void Crossfeed::process(float* L, float* R, size_t n) {
    if (p_->sr != 0) p_->fade.process(L, R, n);
}

void Crossfeed::settle() { p_->fade.settle(); }

void Crossfeed::reset() {
    p_->fade.settle();
    bs2b_clear(&p_->fade.unit().bs2b);
}
} // namespace ee_analyzer::ee
