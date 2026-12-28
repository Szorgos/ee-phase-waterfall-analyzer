#include "ee_dsp.hpp"
#include "calf_stereo_tools.h"
#include "param_glide.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ee_analyzer::ee {

static inline float dbToLinear(float db) {
    return std::pow(10.0f, db / 20.0f);
}

namespace {

struct StereoParams {
    calf_plugins::calf_stereo_tools_params calf;
    float inGain = 1.0f, outGain = 1.0f, dry = 0.0f, wet = 1.0f;
    bool operator==(const StereoParams& o) const {
        static_assert(sizeof(StereoParams) == 20 * sizeof(float), "csak 4 bájtos mezők, kitöltés nélkül");
        return std::memcmp(this, &o, sizeof *this) == 0;
    }
};

/** A Calf-példány a be- és kimeneti erősítésével és a dry / wet keveréssel együtt. */
struct StereoUnit {
    calf_plugins::calf_stereo_tools calf;
    float inGain = 1.0f;
    float outGain = 1.0f;
    float dry = 0.0f;
    float wet = 1.0f;

    void set(const StereoParams& s) {
        calf.p = s.calf;
        calf.params_changed();
        inGain = s.inGain;
        outGain = s.outGain;
        dry = s.dry;
        wet = s.wet;
    }

    void process(float* L, float* R, size_t n) {
        // 1. Input gain (a plugin előtt)
        if (inGain != 1.0f) {
            for (size_t i = 0; i < n; ++i) {
                L[i] *= inGain;
                R[i] *= inGain;
            }
        }

        // 2. Calf stereo_audio_module futtatása és dry/wet keverés
        if (dry == 0.0f && wet == 1.0f) {
            calf.process(L, R, L, R, static_cast<uint32_t>(n));
        } else {
            constexpr size_t kStackChunk = 512;
            float origL[kStackChunk], origR[kStackChunk];
            size_t processed = 0;
            while (processed < n) {
                const size_t chunk = std::min(n - processed, kStackChunk);
                for (size_t i = 0; i < chunk; ++i) {
                    origL[i] = L[processed + i];
                    origR[i] = R[processed + i];
                }
                calf.process(&L[processed], &R[processed], &L[processed], &R[processed], static_cast<uint32_t>(chunk));
                for (size_t i = 0; i < chunk; ++i) {
                    L[processed + i] = wet * L[processed + i] + dry * origL[i];
                    R[processed + i] = wet * R[processed + i] + dry * origR[i];
                }
                processed += chunk;
            }
        }

        // 3. Output gain (a keverés után)
        if (outGain != 1.0f) {
            for (size_t i = 0; i < n; ++i) {
                L[i] *= outGain;
                R[i] *= outGain;
            }
        }
    }
};

} // namespace

/** Szóló hang közben az új beállítás átúsztatva lép életbe (param_glide.hpp, UnitFade). */
struct StereoTools::Impl {
    UnitFade<StereoUnit, StereoParams> fade;
    uint32_t sr = 0;
};

StereoTools::StereoTools() : p_(std::make_unique<Impl>()) {}
StereoTools::~StereoTools() = default;

void StereoTools::setSampleRate(uint32_t sr) {
    if (sr == p_->sr) return;
    StereoUnit u;
    p_->sr = sr;
    u.calf.set_sample_rate(sr);
    p_->fade.init(u, sr);
}

void StereoTools::update(const ParamData& d) {
    StereoParams s;
    auto& c = s.calf;
    c.balance_in = d.stBalanceIn;
    c.balance_out = d.stBalanceOut;
    c.softclip = d.stSoftclip ? 1.0f : 0.0f;
    c.mutel = d.stMutel ? 1.0f : 0.0f;
    c.muter = d.stMuter ? 1.0f : 0.0f;
    c.phasel = d.stPhasel ? 1.0f : 0.0f;
    c.phaser = d.stPhaser ? 1.0f : 0.0f;
    c.mode = std::clamp(d.stMode, 0, 6);
    c.slev = dbToLinear(d.stSlevDb);
    c.sbal = d.stSbal;
    c.mlev = dbToLinear(d.stMlevDb);
    c.mpan = d.stMpan;
    c.stereo_base = d.stStereoBase;
    c.delay = d.stDelayMs;
    c.sc_level = d.stScLevel;
    c.stereo_phase = d.stStereoPhase;

    s.inGain = dbToLinear(d.stInputGainDb);
    s.outGain = dbToLinear(d.stOutputGainDb);

    // EasyEffects: util::minimum_db_d_level = -100.0 dB alatt 0.0F
    s.dry = (d.stDryDb <= -100.0f) ? 0.0f : dbToLinear(d.stDryDb);
    s.wet = (d.stWetDb <= -100.0f) ? 0.0f : dbToLinear(d.stWetDb);
    p_->fade.update(s);
}

void StereoTools::process(float* L, float* R, size_t n) {
    if (p_->sr == 0 || n == 0) return;
    p_->fade.process(L, R, n);
    phaseCorrelation_.store(p_->fade.unit().calf.phase_correlation(), std::memory_order_relaxed);
}

void StereoTools::settle() { p_->fade.settle(); }

void StereoTools::reset() {
    p_->fade.settle();
    p_->fade.unit().calf.reset();
}
} // namespace ee_analyzer::ee
