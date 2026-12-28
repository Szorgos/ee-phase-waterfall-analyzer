/**
 * @file ee_dsp_lsp.cpp
 * @brief Equalizer és Limiter az LSP (Linux Studio Plugins) DSP könyvtáraival.
 *
 * A beállítás -> DSP leképezés és a feldolgozási lépések az LSP pluginok forrásából származnak
 * (azokat tölti be az EasyEffects LV2 pluginként):
 *   - lsp-plugins-para-equalizer 1.0.40, src/main/plug/para_equalizer.cpp
 *     (decode_filter, adjust_gain, filter_has_width, calc_decramping, calc_oversampler_mode,
 *      update_settings, process_channel, process; "x32 stereo", inspect/solo/mute/analyzer nélkül)
 *   - lsp-plugins-limiter 1.0.37, src/main/plug/limiter.cpp
 *     (get_oversampling_mode, get_filtering, get_limiter_mode, get_dithering, update_settings,
 *      update_sample_rate, process; belső sidechain, premix nélkül, ahogy az EasyEffects használja)
 * Az LSP kód LGPL-3.0+ (third_party/lsp), az Aqulify GPL-3.0.
 */
#include "ee_dsp.hpp"
#include "eq_double_cascade.hpp"
#include "param_glide.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

#include <lsp-plug.in/common/alloc.h>
#include <lsp-plug.in/dsp/dsp.h>
#include <lsp-plug.in/dsp-units/units.h>
#include <lsp-plug.in/dsp-units/filters/Equalizer.h>
#include <lsp-plug.in/dsp-units/misc/windows.h>
#include <lsp-plug.in/dsp-units/util/Oversampler.h>
#include <lsp-plug.in/dsp-units/util/Dither.h>
#include <lsp-plug.in/dsp-units/dynamics/Limiter.h>

using namespace lsp;

namespace ee_analyzer::ee {

// ============================================================ közös
void initDsp() {
    static std::once_flag once;
    std::call_once(once, []() { dsp::init(); });
}

static_assert(sizeof(dsp::context_t) <= 64, "dsp::context_t méret");

DspScope::DspScope() { dsp::start(reinterpret_cast<dsp::context_t*>(ctx_)); }
DspScope::~DspScope() { dsp::finish(reinterpret_cast<dsp::context_t*>(ctx_)); }

// ============================================================ Equalizer (para_equalizer)
namespace {

constexpr size_t EQ_BUFFER_SIZE = 0x400U;
constexpr size_t EQ_RANK = 12;   // a FIR/FFT/SPM kernel rangja 88,2 kHz alatt (Equalizer::firRankFor)
constexpr size_t EQ_FILTERS = kMaxEqBands;

// meta::para_equalizer_metadata
enum { EQF_OFF, EQF_BELL, EQF_HIPASS, EQF_HISHELF, EQF_LOPASS, EQF_LOSHELF, EQF_NOTCH, EQF_RESONANCE, EQF_ALLPASS,
       EQF_BANDPASS, EQF_LADDERPASS, EQF_LADDERREJ };
enum { EFM_RLC_BT, EFM_RLC_MT, EFM_BWC_BT, EFM_BWC_MT, EFM_LRX_BT, EFM_LRX_MT, EFM_APO_DR };

void decode_filter(uint32_t* ftype, uint32_t* slope, size_t mode) {
#define EQS(k, t, ks) case EFM_##k: *ftype = dspu::t; *slope = ks * *slope; return;
#define EQDFL default: *ftype = dspu::FLT_NONE; *slope = 1; return;
    switch (*ftype) {
        case EQF_BELL:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_BELL, 1) EQS(RLC_MT, FLT_MT_RLC_BELL, 1) EQS(BWC_BT, FLT_BT_BWC_BELL, 1)
                EQS(BWC_MT, FLT_MT_BWC_BELL, 1) EQS(LRX_BT, FLT_BT_LRX_BELL, 1) EQS(LRX_MT, FLT_MT_LRX_BELL, 1)
                EQS(APO_DR, FLT_DR_APO_PEAKING, 1) EQDFL
            }
            break;
        case EQF_HIPASS:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_HIPASS, 2) EQS(RLC_MT, FLT_MT_RLC_HIPASS, 2) EQS(BWC_BT, FLT_BT_BWC_HIPASS, 2)
                EQS(BWC_MT, FLT_MT_BWC_HIPASS, 2) EQS(LRX_BT, FLT_BT_LRX_HIPASS, 1) EQS(LRX_MT, FLT_MT_LRX_HIPASS, 1)
                EQS(APO_DR, FLT_DR_APO_HIPASS, 1) EQDFL
            }
            break;
        case EQF_HISHELF:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_HISHELF, 1) EQS(RLC_MT, FLT_MT_RLC_HISHELF, 1) EQS(BWC_BT, FLT_BT_BWC_HISHELF, 1)
                EQS(BWC_MT, FLT_MT_BWC_HISHELF, 1) EQS(LRX_BT, FLT_BT_LRX_HISHELF, 1) EQS(LRX_MT, FLT_MT_LRX_HISHELF, 1)
                EQS(APO_DR, FLT_DR_APO_HISHELF, 1) EQDFL
            }
            break;
        case EQF_LOPASS:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_LOPASS, 2) EQS(RLC_MT, FLT_MT_RLC_LOPASS, 2) EQS(BWC_BT, FLT_BT_BWC_LOPASS, 2)
                EQS(BWC_MT, FLT_MT_BWC_LOPASS, 2) EQS(LRX_BT, FLT_BT_LRX_LOPASS, 1) EQS(LRX_MT, FLT_MT_LRX_LOPASS, 1)
                EQS(APO_DR, FLT_DR_APO_LOPASS, 1) EQDFL
            }
            break;
        case EQF_LOSHELF:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_LOSHELF, 1) EQS(RLC_MT, FLT_MT_RLC_LOSHELF, 1) EQS(BWC_BT, FLT_BT_BWC_LOSHELF, 1)
                EQS(BWC_MT, FLT_MT_BWC_LOSHELF, 1) EQS(LRX_BT, FLT_BT_LRX_LOSHELF, 1) EQS(LRX_MT, FLT_MT_LRX_LOSHELF, 1)
                EQS(APO_DR, FLT_DR_APO_LOSHELF, 1) EQDFL
            }
            break;
        case EQF_NOTCH:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_NOTCH, 1) EQS(RLC_MT, FLT_MT_RLC_NOTCH, 1) EQS(BWC_BT, FLT_BT_RLC_NOTCH, 1)
                EQS(BWC_MT, FLT_MT_RLC_NOTCH, 1) EQS(LRX_BT, FLT_BT_RLC_NOTCH, 1) EQS(LRX_MT, FLT_MT_RLC_NOTCH, 1)
                EQS(APO_DR, FLT_DR_APO_NOTCH, 1) EQDFL
            }
            break;
        case EQF_ALLPASS:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_ALLPASS, 1) EQS(RLC_MT, FLT_BT_RLC_ALLPASS, 1) EQS(BWC_BT, FLT_BT_BWC_ALLPASS, 2)
                EQS(BWC_MT, FLT_BT_BWC_ALLPASS, 2) EQS(LRX_BT, FLT_BT_LRX_ALLPASS, 1) EQS(LRX_MT, FLT_BT_LRX_ALLPASS, 1)
                EQS(APO_DR, FLT_DR_APO_ALLPASS, 1) EQDFL
            }
            break;
        case EQF_RESONANCE:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_RESONANCE, 1) EQS(RLC_MT, FLT_MT_RLC_RESONANCE, 1)
                EQS(BWC_BT, FLT_BT_RLC_RESONANCE, 1) EQS(BWC_MT, FLT_MT_RLC_RESONANCE, 1)
                EQS(LRX_BT, FLT_BT_RLC_RESONANCE, 1) EQS(LRX_MT, FLT_MT_RLC_RESONANCE, 1)
                EQS(APO_DR, FLT_DR_APO_PEAKING, 1) EQDFL
            }
            break;
        case EQF_BANDPASS:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_BANDPASS, 1) EQS(RLC_MT, FLT_MT_RLC_BANDPASS, 1)
                EQS(BWC_BT, FLT_BT_BWC_BANDPASS, 1) EQS(BWC_MT, FLT_MT_BWC_BANDPASS, 1)
                EQS(LRX_BT, FLT_BT_LRX_BANDPASS, 1) EQS(LRX_MT, FLT_MT_LRX_BANDPASS, 1)
                EQS(APO_DR, FLT_DR_APO_BANDPASS, 1) EQDFL
            }
            break;
        case EQF_LADDERPASS:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_LADDERPASS, 1) EQS(RLC_MT, FLT_MT_RLC_LADDERPASS, 1)
                EQS(BWC_BT, FLT_BT_BWC_LADDERPASS, 1) EQS(BWC_MT, FLT_MT_BWC_LADDERPASS, 1)
                EQS(LRX_BT, FLT_BT_LRX_LADDERPASS, 1) EQS(LRX_MT, FLT_MT_LRX_LADDERPASS, 1)
                EQS(APO_DR, FLT_DR_APO_LADDERPASS, 1) EQDFL
            }
            break;
        case EQF_LADDERREJ:
            switch (mode) {
                EQS(RLC_BT, FLT_BT_RLC_LADDERREJ, 1) EQS(RLC_MT, FLT_MT_RLC_LADDERREJ, 1)
                EQS(BWC_BT, FLT_BT_BWC_LADDERREJ, 1) EQS(BWC_MT, FLT_MT_BWC_LADDERREJ, 1)
                EQS(LRX_BT, FLT_BT_LRX_LADDERREJ, 1) EQS(LRX_MT, FLT_MT_LRX_LADDERREJ, 1)
                EQS(APO_DR, FLT_DR_APO_LADDERREJ, 1) EQDFL
            }
            break;
        case EQF_OFF:
        default:
            *ftype = dspu::FLT_NONE;
            *slope = 1;
            return;
    }
#undef EQDFL
#undef EQS
}

bool adjust_gain(size_t filter_type) {
    switch (filter_type) {
        case dspu::FLT_NONE:
        case dspu::FLT_BT_RLC_LOPASS: case dspu::FLT_MT_RLC_LOPASS:
        case dspu::FLT_BT_RLC_HIPASS: case dspu::FLT_MT_RLC_HIPASS:
        case dspu::FLT_BT_RLC_NOTCH: case dspu::FLT_MT_RLC_NOTCH:
        case dspu::FLT_BT_RLC_ALLPASS: case dspu::FLT_MT_RLC_ALLPASS:
        case dspu::FLT_BT_RLC_ALLPASS2: case dspu::FLT_MT_RLC_ALLPASS2:
        case dspu::FLT_BT_RLC_BANDPASS: case dspu::FLT_MT_RLC_BANDPASS:
        case dspu::FLT_BT_BWC_LOPASS: case dspu::FLT_MT_BWC_LOPASS:
        case dspu::FLT_BT_BWC_HIPASS: case dspu::FLT_MT_BWC_HIPASS:
        case dspu::FLT_BT_BWC_ALLPASS: case dspu::FLT_MT_BWC_ALLPASS:
        case dspu::FLT_BT_BWC_BANDPASS: case dspu::FLT_MT_BWC_BANDPASS:
        case dspu::FLT_BT_LRX_LOPASS: case dspu::FLT_MT_LRX_LOPASS:
        case dspu::FLT_BT_LRX_HIPASS: case dspu::FLT_MT_LRX_HIPASS:
        case dspu::FLT_BT_LRX_ALLPASS: case dspu::FLT_MT_LRX_ALLPASS:
        case dspu::FLT_BT_LRX_BANDPASS: case dspu::FLT_MT_LRX_BANDPASS:
        // Disable gain adjust for several APO filters, too
        case dspu::FLT_DR_APO_NOTCH:
        case dspu::FLT_DR_APO_LOPASS:
        case dspu::FLT_DR_APO_HIPASS:
        case dspu::FLT_DR_APO_ALLPASS:
        case dspu::FLT_DR_APO_ALLPASS2:
        case dspu::FLT_DR_APO_BANDPASS:
            return false;
        default:
            break;
    }
    return true;
}

bool filter_has_width(size_t type) {
    switch (type) {
        case dspu::FLT_BT_RLC_BANDPASS: case dspu::FLT_MT_RLC_BANDPASS:
        case dspu::FLT_BT_BWC_BANDPASS: case dspu::FLT_MT_BWC_BANDPASS:
        case dspu::FLT_BT_LRX_BANDPASS: case dspu::FLT_MT_LRX_BANDPASS:
        case dspu::FLT_BT_RLC_LADDERPASS: case dspu::FLT_MT_RLC_LADDERPASS:
        case dspu::FLT_BT_RLC_LADDERREJ: case dspu::FLT_MT_RLC_LADDERREJ:
        case dspu::FLT_BT_BWC_LADDERPASS: case dspu::FLT_MT_BWC_LADDERPASS:
        case dspu::FLT_BT_BWC_LADDERREJ: case dspu::FLT_MT_BWC_LADDERREJ:
        case dspu::FLT_BT_LRX_LADDERPASS: case dspu::FLT_MT_LRX_LADDERPASS:
        case dspu::FLT_BT_LRX_LADDERREJ: case dspu::FLT_MT_LRX_LADDERREJ:
        case dspu::FLT_DR_APO_LADDERPASS: case dspu::FLT_DR_APO_LADDERREJ:
            return true;
    }
    return false;
}

dspu::equalizer_mode_t get_eq_mode(int32_t mode) {
    switch (mode) {
        case 0: return dspu::EQM_IIR;
        case 1: return dspu::EQM_FIR;
        case 2: return dspu::EQM_FFT;
        case 3: return dspu::EQM_SPM;
        default: break;
    }
    return dspu::EQM_BYPASS;
}

dspu::over_mode_t calc_oversampler_mode(dspu::equalizer_mode_t eq_mode, size_t decramp) {
    if ((eq_mode != dspu::EQM_IIR) && (eq_mode != dspu::EQM_FIR))
        return dspu::over_mode_t::OM_NONE;
    switch (decramp) {
        case 2: return dspu::over_mode_t::OM_LANCZOS_2X16BIT;
        case 3: return dspu::over_mode_t::OM_LANCZOS_3X16BIT;
        case 4: return dspu::over_mode_t::OM_LANCZOS_4X16BIT;
        case 6: return dspu::over_mode_t::OM_LANCZOS_6X16BIT;
        case 8: return dspu::over_mode_t::OM_LANCZOS_8X16BIT;
        default: break;
    }
    return dspu::over_mode_t::OM_NONE;
}

/**
 * Az EQ késleltetése az eredeti mintavételen. A dspu::Equalizer a túlmintavételezett tartományban fut, így a
 * get_latency() ottani mintákban adja meg (FIR módban x4-nél 6144 belső minta = 1536 eredeti). A para_equalizer
 * plugin ezt osztás nélkül adja össze az oversampler késleltetésével; a mért valódi késleltetés az osztott érték
 * (T06 jelentés). IIR-nél 0, FFT / SPM módban nincs túlmintavételezés (1×), ott nem változik semmi.
 */
size_t eqLatencyBase(size_t eqLatency, size_t oversampling) {
    return oversampling > 1 ? eqLatency / oversampling : eqLatency;
}

/** Egy sáv LSP szűrőparaméterei (para_equalizer::update_settings, solo/mute/inspect nélkül). */
void band_params_channel(const ParamData& d, int channel, size_t j, dspu::filter_params_t* fp) {
    const bool useR = (channel == 1 && d.eqSplit != 0);
    const uint32_t nBands = useR ? d.numBandsR : d.numBands;
    const EqBandPod* bandArr = useR ? d.bandsR : d.bands;
    if (j >= std::min<size_t>(nBands, EQ_FILTERS)) {
        fp->nType = dspu::FLT_NONE;
        fp->nSlope = 1;
        fp->fFreq = fp->fFreq2 = 1000.0f;
        fp->fGain = 1.0f;
        fp->fQuality = 0.0f;
        return;
    }
    const EqBandPod& b = bandArr[j];
    fp->nType = static_cast<uint32_t>(b.type);
    fp->nSlope = static_cast<uint32_t>(b.slope) + 1;
    decode_filter(&fp->nType, &fp->nSlope, static_cast<size_t>(b.mode));

    const float pitch = 1.0f; // dspu::semitones_to_frequency_shift(0)
    if (filter_has_width(fp->nType)) {
        const float center = b.freq * pitch;
        const float k = powf(2, (b.width * 0.5f));
        fp->fFreq = center / k;
        fp->fFreq2 = center * k;
    } else {
        fp->fFreq = b.freq * pitch;
        fp->fFreq2 = fp->fFreq;
    }
    fp->fGain = (adjust_gain(fp->nType)) ? dspu::db_to_gain(b.gainDb) : 1.0f;
    fp->fQuality = b.q;
}

void band_params(const ParamData& d, size_t j, dspu::filter_params_t* fp) {
    band_params_channel(d, 0, j, fp);
}

bool isKernelMode(dspu::equalizer_mode_t m) {
    return m == dspu::EQM_FIR || m == dspu::EQM_FFT || m == dspu::EQM_SPM;
}

/** A dspu::Equalizer késleltetése a túlmintavételezett tartományban (Equalizer::reconfigure: FIR / FFT 1,5·N, SPM N). */
size_t kernelLatency(dspu::equalizer_mode_t m, size_t rank) {
    const size_t n = size_t{1} << rank;
    return m == dspu::EQM_SPM ? n : n + n / 2;
}

// ============================================================ double pontosságú IIR-kaszkád
//
// Az LSP a biquad-együtthatókat float-ban tárolja (dsp::biquad_x1_t), és float állapottal dolgozik. Kis f/fs aránynál
// (mély sáv, magas mintavétel) a pólusok az egységkörhöz tapadnak, és a float kerekítés elviszi őket. Mérve
// (_eszkozok/jelentes-eq-pontossag-2026-12-21.md: impulzusválasz + DFT a valódi feldolgozáson, RLC BT harang,
// Q 0,5–8, ±6/±12 dB, f0 ± 1 oktáv): 44,1/48 kHz-en legfeljebb 0,4 dB, 192 kHz-en 15 Hz-en 6 dB eltérés, 352,8 / 384 kHz-en
// 15 Hz alatt le nem csengő vagy instabil szűrő. Ezért az IIR mód (és a FIR mód kernele, ami az IIR-szűrők
// impulzusválaszából készül) a sávokat itt számolja: az LSP analóg prototípusából (Filter::vItems) double-ban végzett
// bilineáris / illesztett transzformációval, illetve az APO-képletekkel double-ban, és double állapotú, transzponált
// II. direkt alakú biquadokkal. A képletek az LSP Filter.cpp-jéből (bilinear_transform, matched_transform,
// calc_apo_filter; LGPL-3.0+, third_party/README.md) valók, csak double-ban. Az FFT és az SPM mód nem változik (azok
// a sávok analóg görbéjéből építenek).

constexpr size_t kDblMaxSections = EQ_FILTERS * 32;   // a teljes kaszkád legfeljebb ennyi szakasz (a test_eq_precision ellenőrzi)

/** A dspu::Filter védett állapotának olvasása tagmutatóval (az LSP forrása változatlan). */
struct FilterPeek : dspu::Filter {
    enum Kind { kBypass, kBilinear, kMatched, kApo, kOther };
    static Kind kind(const dspu::Filter& f) {
        switch (f.*(&FilterPeek::nMode)) {
            case FM_BYPASS: return kBypass;
            case FM_BILINEAR: return kBilinear;
            case FM_MATCHED: return kMatched;
            case FM_APO: return kApo;
        }
        return kOther;
    }
    static size_t items(const dspu::Filter& f) { return f.*(&FilterPeek::nItems); }
    static const dsp::f_cascade_t* cascades(const dspu::Filter& f) { return f.*(&FilterPeek::vItems); }
    static const dspu::filter_params_t& params(const dspu::Filter& f) { return f.*(&FilterPeek::sParams); }
    static size_t sampleRate(const dspu::Filter& f) { return f.*(&FilterPeek::nSampleRate); }
};

/** Egy biquad-szakasz az LSP előjelével: y = b0·x + d0; d0 ← b1·x + a1·y + d1; d1 ← b2·x + a2·y. */
using DblSection = eqdbl::Section;

/** Filter::calc_apo_filter double-ban (az LSP a számolás után float-ba kerekít). */
bool apoSection(size_t type, double freq, double gain, double quality, double sr, DblSection& s) {
    constexpr double kPi = 3.14159265358979323846;
    const double omega = 2.0 * kPi * freq / sr;
    const double sn = std::sin(omega), cc = std::cos(omega);
    const double Q = quality > 0.1 ? quality : 0.1;   // MIN_APO_Q
    const double alpha = 0.5 * sn / Q;
    double a0, a1, a2, b0, b1, b2;   // LSP-elnevezés: a = számláló, b = nevező
    switch (type) {
        case dspu::FLT_DR_APO_LOPASS:
            a0 = gain * 0.5 * (1.0 - cc); a1 = gain * (1.0 - cc); a2 = a0;
            b0 = 1.0 + alpha; b1 = -2.0 * cc; b2 = 1.0 - alpha;
            break;
        case dspu::FLT_DR_APO_HIPASS:
            a0 = gain * 0.5 * (1.0 + cc); a1 = gain * (-1.0 - cc); a2 = a0;
            b0 = 1.0 + alpha; b1 = -2.0 * cc; b2 = 1.0 - alpha;
            break;
        case dspu::FLT_DR_APO_BANDPASS:
            a0 = gain * alpha; a1 = 0.0; a2 = gain * -alpha;
            b0 = 1.0 + alpha; b1 = -2.0 * cc; b2 = 1.0 - alpha;
            break;
        case dspu::FLT_DR_APO_NOTCH:
            a0 = gain; a1 = gain * -2.0 * cc; a2 = a0;
            b0 = 1.0 + alpha; b1 = -2.0 * cc; b2 = 1.0 - alpha;
            break;
        case dspu::FLT_DR_APO_ALLPASS:
            a0 = gain * (1.0 - alpha); a1 = gain * -2.0 * cc; a2 = gain * (1.0 + alpha);
            b0 = a2; b1 = a1; b2 = a0;
            break;
        case dspu::FLT_DR_APO_PEAKING: {
            const double A = std::sqrt(gain);
            a0 = 1.0 + alpha * A; a1 = -2.0 * cc; a2 = 1.0 - alpha * A;
            b0 = 1.0 + alpha / A; b1 = a1; b2 = 1.0 - alpha / A;
            break;
        }
        case dspu::FLT_DR_APO_LOSHELF: {
            const double A = std::sqrt(gain), beta = 2.0 * alpha * std::sqrt(A);
            a0 = A * ((A + 1.0) - (A - 1.0) * cc + beta);
            a1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cc);
            a2 = A * ((A + 1.0) - (A - 1.0) * cc - beta);
            b0 = (A + 1.0) + (A - 1.0) * cc + beta;
            b1 = -2.0 * ((A - 1.0) + (A + 1.0) * cc);
            b2 = (A + 1.0) + (A - 1.0) * cc - beta;
            break;
        }
        case dspu::FLT_DR_APO_HISHELF: {
            const double A = std::sqrt(gain), beta = 2.0 * alpha * std::sqrt(A);
            a0 = A * ((A + 1.0) + (A - 1.0) * cc + beta);
            a1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cc);
            a2 = A * ((A + 1.0) + (A - 1.0) * cc - beta);
            b0 = (A + 1.0) - (A - 1.0) * cc + beta;
            b1 = 2.0 * ((A - 1.0) - (A + 1.0) * cc);
            b2 = (A + 1.0) - (A - 1.0) * cc - beta;
            break;
        }
        default:
            return false;
    }
    const double rb0 = 1.0 / b0;
    s = DblSection{ a0 * rb0, a1 * rb0, a2 * rb0, -b1 * rb0, -b2 * rb0 };
    return true;
}

/**
 * Egy LSP-szűrő szakaszai double-ban. @return a szakaszok száma, vagy SIZE_MAX, ha a szűrőt nem tudja leképezni (más
 * módú szűrő, vagy nem fér el): ilyenkor a hívó az LSP float bankjával dolgozik (az eddigi út).
 */
size_t filterSections(const dspu::Filter& f, DblSection* out, size_t room) {
    constexpr double kPi = 3.14159265358979323846;
    const dspu::filter_params_t& p = FilterPeek::params(f);
    const double sr = static_cast<double>(FilterPeek::sampleRate(f));
    const FilterPeek::Kind kind = FilterPeek::kind(f);
    if (kind == FilterPeek::kBypass) return 0;
    if (!(sr > 0.0)) return SIZE_MAX;

    if (kind == FilterPeek::kApo) {
        // Filter::rebuild: egy szakasz, kivéve a két szakaszból álló APO-típusokat
        const double f1 = p.fFreq, f2 = p.fFreq2, g = p.fGain, q = p.fQuality;
        size_t n = 0;
        auto add = [&](size_t type, double fr, double gain) {
            if (n >= room || !apoSection(type, fr, gain, q, sr, out[n])) return false;
            ++n;
            return true;
        };
        bool ok;
        switch (p.nType) {
            case dspu::FLT_DR_APO_ALLPASS2:
                ok = add(dspu::FLT_DR_APO_ALLPASS, f1, g) && add(dspu::FLT_DR_APO_ALLPASS, f2, 1.0);
                break;
            case dspu::FLT_DR_APO_LADDERPASS:
                ok = add(dspu::FLT_DR_APO_HISHELF, f1, g) && add(dspu::FLT_DR_APO_HISHELF, f2, 1.0 / g);
                break;
            case dspu::FLT_DR_APO_LADDERREJ:
                ok = add(dspu::FLT_DR_APO_LOSHELF, f1, g) && add(dspu::FLT_DR_APO_HISHELF, f2, g);
                break;
            default:
                ok = add(p.nType, f1, g);
                break;
        }
        return ok && n == FilterPeek::items(f) ? n : SIZE_MAX;
    }

    const size_t items = std::min<size_t>(FilterPeek::items(f), FILTER_CHAINS_MAX);
    if (items > room || !(p.fFreq > 0.0f)) return SIZE_MAX;
    const dsp::f_cascade_t* c = FilterPeek::cascades(f);

    if (kind == FilterPeek::kBilinear) {
        // Filter::bilinear_transform, double kf-fel
        const double kf = 1.0 / std::tan(kPi * double(p.fFreq) / sr), kf2 = kf * kf;
        for (size_t i = 0; i < items; ++i) {
            const double T0 = c[i].t[0], T1 = c[i].t[1] * kf, T2 = c[i].t[2] * kf2;
            const double B0 = c[i].b[0], B1 = c[i].b[1] * kf, B2 = c[i].b[2] * kf2;
            const double N = 1.0 / (B0 + B1 + B2);
            out[i] = DblSection{ (T0 + T1 + T2) * N, 2.0 * (T0 - T2) * N, (T0 - T1 + T2) * N, 2.0 * (B2 - B0) * N,
                                 (B1 - B2 - B0) * N };
        }
        return items;
    }

    if (kind == FilterPeek::kMatched) {
        // Filter::matched_transform double-ban
        const double fr = p.fFreq, TD = 2.0 * kPi / sr;
        for (size_t i = 0; i < items; ++i) {
            double T[3], B[3], A[2], I[2];
            for (size_t k = 0; k < 2; ++k) {
                const float* q = k ? c[i].b : c[i].t;
                double* P = k ? B : T;
                const double p0 = q[0], p1 = q[1], p2 = q[2];
                if (q[2] == 0.0f) {
                    P[2] = 0.0;
                    if (q[1] == 0.0f) {
                        P[0] = p0;
                        P[1] = 0.0;
                    } else {
                        const double kk = p1 / fr, R = -p0 / kk;
                        P[0] = kk;
                        P[1] = -kk * std::exp(R * TD);
                    }
                } else {
                    const double kk = p2, a = 1.0 / (fr * fr), b = p1 / (fr * p2), cc = p0 / p2;
                    double D = b * b - 4.0 * a * cc;
                    if (D >= 0.0) {
                        D = std::sqrt(D);
                        const double R0 = (-b - D) / (2.0 * a), R1 = (-b + D) / (2.0 * a);
                        P[0] = kk;
                        P[1] = -kk * (std::exp(R0 * TD) + std::exp(R1 * TD));
                        P[2] = kk * std::exp((R0 + R1) * TD);
                    } else {
                        D = std::sqrt(-D);
                        const double R = -b / (2.0 * a), K = D / (2.0 * a);
                        P[0] = kk;
                        P[1] = -2.0 * kk * std::exp(R * TD) * std::cos(K * TD);
                        P[2] = kk * std::exp(2.0 * R * TD);
                    }
                }
                // Normálás az f/10 frekvencián (a digitális és az analóg átvitel aránya)
                double w = kPi * 0.2 * fr / sr;
                double re = P[0] * std::cos(2.0 * w) + P[1] * std::cos(w) + P[2];
                double im = P[0] * std::sin(2.0 * w) + P[1] * std::sin(w);
                A[k] = std::sqrt(re * re + im * im);
                w = 0.1;
                re = p0 - p2 * w * w;
                im = p1 * w;
                I[k] = std::sqrt(re * re + im * im);
            }
            const double AN = (A[1] * I[0]) / (A[0] * I[1]), N = 1.0 / B[0];
            out[i] = DblSection{ T[0] * N * AN, T[1] * N * AN, T[2] * N * AN, -B[1] * N, -B[2] * N };
        }
        return items;
    }
    return SIZE_MAX;   // súlyozó szűrő és más: az EQ nem használja
}

/**
 * Double állapotú biquad-kaszkád az EQ összes sávjával, egy csatornára. Foglalás nélküli (a tömbök a példányban
 * vannak), a feldolgozás valós idejű. A számolást az eq_double_cascade.hpp végzi: a két csatorna egy ciklusban, SIMD-del,
 * a soros kaszkáddal bitre azonos kimenettel.
 */
class DoubleIir {
public:
    /**
     * A szakaszok újraszámolása a szűrőkből (nem foglal). A szakaszok memóriája megmarad, ha a sávonkénti szakaszszám
     * nem változott, és clear == false (mint az LSP FilterBank-je). mask: csak ezek a sávok (bitenként) kerülnek bele.
     * @return false, ha valamelyik szűrő nem képezhető le.
     */
    bool build(const dspu::Filter* filters, size_t count, bool clear, uint32_t mask = ~0u) {
        size_t n = 0;
        bool sameLayout = count == nFilters_;
        for (size_t i = 0; i < count; ++i) {
            const size_t k = (mask >> i & 1u) ? filterSections(filters[i], &sec_[n], kDblMaxSections - n) : 0;
            if (k == SIZE_MAX) {
                ok_ = false;
                return false;
            }
            if (i < EQ_FILTERS) {
                sameLayout = sameLayout && layout_[i] == k;
                layout_[i] = static_cast<uint16_t>(k);
            }
            n += k;
        }
        nFilters_ = count;
        n_ = n;
        ok_ = true;
        if (clear || !sameLayout) reset();
        return true;
    }

    /** Valós idejű feldolgozás, egy csatorna (out == in megengedett). */
    void process(float* out, const float* in, size_t samples, eqdbl::Path path = eqdbl::Path::kAuto) {
        for (size_t o = 0; o < samples; o += eqdbl::kMaxBlock)
            eqdbl::process(channel(out + o, in + o), nullptr, buf_, std::min(samples - o, eqdbl::kMaxBlock), path);
    }

    /** Valós idejű feldolgozás: a két csatorna (`l`, `r`) együtt (out == in megengedett). */
    static void processStereo(DoubleIir& l, DoubleIir& r, float* outL, float* outR, const float* inL, const float* inR,
                              size_t samples, eqdbl::Path path) {
        for (size_t o = 0; o < samples; o += eqdbl::kMaxBlock) {
            const eqdbl::Channel cr = r.channel(outR + o, inR + o);
            eqdbl::process(l.channel(outL + o, inL + o), &cr, l.buf_, std::min(samples - o, eqdbl::kMaxBlock), path);
        }
    }
    /** A kaszkád impulzusválasza (a memória nullázásával, mint az LSP FilterBank::impulse_response). */
    void impulse(float* out, size_t samples) {
        reset();
        std::fill(out, out + samples, 0.0f);
        if (samples > 0) out[0] = 1.0f;
        process(out, out, samples);
        reset();
    }

    void reset() {
        std::fill(d0_, d0_ + kDblMaxSections, 0.0);
        std::fill(d1_, d1_ + kDblMaxSections, 0.0);
    }

    bool ok() const { return ok_; }
    size_t sections() const { return n_; }

    /** Az `o` szűrő és memóriájának másolata. */
    void copyFrom(const DoubleIir& o) {
        n_ = o.n_;
        nFilters_ = o.nFilters_;
        ok_ = o.ok_;
        std::memcpy(layout_, o.layout_, sizeof(layout_));
        std::copy(o.sec_, o.sec_ + n_, sec_);
        std::copy(o.d0_, o.d0_ + n_, d0_);
        std::copy(o.d1_, o.d1_ + n_, d1_);
    }

    /** Bitre ugyanez a szűrő-e (a memóriát nem nézi). */
    bool sameSections(const DoubleIir& o) const {
        return n_ == o.n_ && std::memcmp(sec_, o.sec_, n_ * sizeof(DblSection)) == 0;
    }
    /** Azonos felépítésnél (sávonként ugyanannyi szakasz) az `o` szűrő memóriájából indul (true), különben üresen. */
    bool startFrom(const DoubleIir& o) {
        reset();
        if (n_ != o.n_ || std::memcmp(layout_, o.layout_, sizeof(layout_)) != 0) return false;
        std::copy(o.d0_, o.d0_ + n_, d0_);
        std::copy(o.d1_, o.d1_ + n_, d1_);
        return true;
    }
    /** Ennyi minta alatt cseng le a leglassabb pólus az 1 %-ára (végtelen ideig csengő szűrőnél nagyon nagy szám). */
    double settleSamples() const {
        double r = 0.0;
        for (size_t i = 0; i < n_; ++i) {   // z² − a1·z − a2 = 0
            const double a1 = sec_[i].a1, a2 = sec_[i].a2, D = a1 * a1 + 4.0 * a2;
            r = std::max(r, D < 0.0 ? std::sqrt(-a2) : 0.5 * (std::fabs(a1) + std::sqrt(D)));
        }
        if (r <= 0.0) return 0.0;
        return r < 1.0 ? std::log(0.01) / std::log(r) : 1e12;
    }

private:
    eqdbl::Channel channel(float* out, const float* in) { return { sec_, d0_, d1_, n_, in, out }; }
    DblSection sec_[kDblMaxSections] = {};
    double d0_[kDblMaxSections] = {};
    double d1_[kDblMaxSections] = {};
    alignas(16) double buf_[2 * eqdbl::kMaxBlock] = {};   // munkaterület: [bal, jobb] mintapárok
    uint16_t layout_[EQ_FILTERS] = {};
    size_t nFilters_ = 0;
    size_t n_ = 0;
    bool ok_ = false;
};

// ============================================================ a kernel felbontása és a hibrid EQ (K18)
//
// A FIR / FFT / SPM kernel a görbét csak ráta / N lépésközű pontokban ismeri (automatikus hosszon kb. 11 Hz), a pontok
// között pedig a szomszédos pontok súlyozott átlaga szól. A súly az ablak Fourier-transzformáltja, x a távolság lépésközben:
//  - SPM: a keretek (N minta, N/2 lépés, sin²-es kimeneti ablak) időbeli átlagában a magnitúdó impulzusválaszára
//    1 − |u| + sin(2π|u|) / 2π ablak hat (u = eltolás / N, −1..1); ennek transzformáltja sin²(πx) / (π²·x²·(1 − x²));
//  - FFT: a kernel N hosszú Blackman–Nuttall-ablaka;
//  - FIR: ugyanez, de a pontok értéke is simított: a magnitúdó a sávok impulzusválaszának első N mintájából készül, egy
//    2N hosszú Blackman–Nuttall-ablak jobb felével szorozva (ezért itt a komplex átvitelt kell simítani, fele akkora x-szel).
// A képlet a valódi feldolgozáson mért átvitellel egyezik (test_dsp [15c]). Egy 40 Hz-es, Q 10-es, −9 dB-es vágásból a
// kernelben módtól, rátától és szűrőtípustól függően csak 1–3 dB marad.
//
// Az SPM ezen felül melléktónust is kelt: keretenként dolgozik, és a görbe finom részleteinek a kereten túlnyúló
// impulzusválasza a keretben körbefordul. Egy x lépésnél lévő hang mellett x ± 2, ± 4… lépésnél új hang jelenik meg,
// Σ H(k)·sinc(x − k)·w(x + 2j − k) szinttel (w(y) = sinc(y) / (1 − y²), a sin²-es kimeneti ablaké; j = 0 a hang maga). Sima
// görbénél ez nulla, 48 kHz-en, 4096-os kernellel egy ötsávos mély korrekciónál viszont −19 dBc volt.
//
// Hibrid EQ: azokat a sávokat, amelyeket a kernel nem tud követni (splitFor), a double pontosságú IIR-kaszkád számolja,
// a kernel előtt; a többi a kernelben marad, lineáris fázissal. Az IIR rész minimum fázisú, és nem késleltet, ezért az EQ
// késleltetése nem változik.
//
// A felhasználó ezt FIR és FFT módban kikapcsolhatja („Végig lineáris”, kFlagEqLinearBass): ekkor minden sáv a kernelben
// marad, a fázis mindenhol lineáris, de a keskeny, mély sávból csak egy rész szól. Az Equalizer::response() ezt a simított
// görbét adja. SPM módban nincs ilyen választás, mert ott a melléktónusok is visszajönnének.

/** Egy kernel felbontása: a mód, a feldolgozás rátája (FIR-nél a decramppal együtt) és a hossz. */
struct KernelShape {
    dspu::equalizer_mode_t mode = dspu::EQM_BYPASS;
    double rate = 0.0;
    size_t n = 0;
    double step() const { return rate / static_cast<double>(n); }
};

// Egy sáv a kernelben ekkora hibát okozhat; efölött az IIR-be kerül. A splitFor() a hibát ezekhez mérve számolja.
constexpr double kSplitLevelDb = 0.25;   // szinteltérés
constexpr double kSplitSide = 5.0e-4;    // SPM: melléktónus a hanghoz képest (−66 dBc)
constexpr double kSplitLeave = 0.6;      // a határ ekkora része alatt kerül vissza a kernelbe (hiszterézis)
constexpr double kSplitTotal = 1.4;      // a kernelben maradó sávok együtt a határ ennyiszereséig (0,35 dB, −63 dBc)
constexpr double kSplitMinHz = 20.0;     // ez alatt az eltérés nem számít
constexpr double kSplitFloor = 0.03;     // kb. −30 dB: ennél mélyebb pontokban (lyukszűrő, zárótartomány) sem

double spmWeight(double x) {
    x = std::fabs(x);
    if (x < 1e-6) return 1.0;
    if (std::fabs(x - 1.0) < 1e-6) return 0.0;
    constexpr double kPi = 3.14159265358979323846;
    const double s = std::sin(kPi * x) / (kPi * x);
    return s * s / (1.0 - x * x);
}

/** Az SPM melléktónusának súlya: a `k`. pont része az x-nél lévő hang x + 2j-nél megjelenő melléktónusában (fent). */
double spmSideWeight(double x, double k, int j) {
    constexpr double kPi = 3.14159265358979323846;
    const auto sinc = [](double v) { return std::fabs(v) < 1e-9 ? 1.0 : std::sin(kPi * v) / (kPi * v); };
    const double y = x + 2 * j - k, d = 1.0 - y * y;
    return sinc(x - k) * (std::fabs(d) < 1e-9 ? 0.5 : sinc(y) / d);
}

double blackmanNuttallWeight(double x) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double a[4] = { 0.3635819, 0.4891775, 0.1365995, 0.0106411 };   // dspu::windows::blackman_nuttall
    const auto sinc = [](double v) { return std::fabs(v) < 1e-9 ? 1.0 : std::sin(kPi * v) / (kPi * v); };
    double w = a[0] * sinc(x);
    for (int j = 1; j < 4; ++j) w += 0.5 * a[j] * (sinc(x - j) + sinc(x + j));
    return w;
}

/**
 * A dspu::Equalizer leszármazottja a kernel háttérszálas építéséhez (M2b): a kész kernelt két azonos rangú példány
 * között mutatócserével adja át, a kernel újraszámolása nélkül. Az IIR módot és a FIR kernelt a DoubleIir-rel
 * számolja (lásd fent): a set_params / set_mode / set_sample_rate / get_latency / process / reset itt el van fedve, így
 * minden hívás (a ChainPlayerDsp, a háttérszál, az LSP-úton építő tartalék) ugyanezt az utat járja.
 *
 * Hibrid EQ (K18, lásd fent): a kernelhez tartozik a kernel előtti IIR rész is (preCur_), a kettő együtt készül és együtt
 * cserélődik. Ha egy átvételnél az IIR rész is változik, a régi és az új út egy ideig párhuzamosan fut (trans_): az új
 * IIR a saját bemeneti pufferét (vInNext_) tölti, amíg az új kernel ablakát ki nem tölti, és be nem áll; utána a
 * keretek szokásos átúsztatása vált. IIR rész nélkül a feldolgozás a dspu::Equalizer-é, bitre.
 *
 * FIGYELEM: az LSP védett tagjaira támaszkodik (vConv, vNewConv, vFft, vInBuffer, vOutBuffer, nFlags, nMode, nLatency,
 * nBufSize, nFirSize, vTemp, reconfigure), a lsp-dsp-units 1.0.38 (third_party/lsp) Equalizer.cpp-je szerint:
 *   - FIR / FFT: a kernel a vConv-ban van (fastconv_parse, 4·N float), és csak a kerethatáron (N mintánként) kell;
 *     EF_SMOOTH mellett az új kernel a vNewConv-ba kerül, és az EF_XFADE jelzi, hogy a következő keret átúsztat rá
 *     (a process() ekkor a vNewConv-ot a vConv-ba másolja);
 *   - SPM: a magnitúdó a vConv-ban (2·N float), az ablak a vFft-ben van, és csak a kerethatáron (N/2 mintánként) kell;
 *   - a reconfigure() csak akkor számol, ha az EF_REBUILD vagy az EF_CLEAR áll.
 * Az LSP frissítésekor ezt újra ellenőrizni kell. A test_dsp [9h] pontja a háttérszál nélküli (az eredeti LSP-úton
 * építő) lánccal veti össze a kimenetet, így az eltérést jelzi.
 */
class AqEq : public dspu::Equalizer {
public:
    AqEq() = default;
    ~AqEq() {
        // a vInBuffer és a vInNext_ helyet cserélhetett: a saját foglalást kell felszabadítani, a másik a pData része
        if (vInNextData_) free_aligned(vInNextData_);
    }

    /** Nem valós idejű. */
    bool init(size_t filters, size_t rank) {
        if (!dspu::Equalizer::init(filters, rank)) return false;
        if (rank == 0) return true;   // csak IIR módban használt példány
        preCur_.reset(new (std::nothrow) DoubleIir());
        preNext_.reset(new (std::nothrow) DoubleIir());
        vInNext_ = alloc_aligned<float>(vInNextData_, size_t{2} << rank, 64);
        if (vInNext_) std::fill(vInNext_, vInNext_ + (size_t{2} << rank), 0.0f);
        return preCur_ && preNext_ && vInNext_;
    }

    /** A következő process() / get_latency() FIR / FFT / SPM kernelt építene-e a hívó szálán. */
    bool kernelDirty() const {
        return isKernelMode(nMode) && ((nFlags & EF_CLEAR) != 0 || ((nFlags & EF_REBUILD) != 0 && !trans_));
    }
    /** Még az átvett kernelre (és az IIR részére) vált-e át: amíg igaz, új kernel nem vehető át. */
    bool inTransition() const { return trans_; }

    /** A háttérszál építő példánya: a kernel (és az IIR rész) teljes megépítése, a feldolgozás állapota nélkül. */
    void buildDetached() {
        hasKernel_ = false;
        forceRebuild();
        aqReconfigure();
    }

    /** A következő reconfigure() mindenképp újraszámolja a kernelt (a késleltető vonal marad). */
    void forceRebuild() { nFlags |= EF_REBUILD; }

    /** Háttérszálas mód, a beállítások átküldése után: a kernelt nem ez a példány számolja (a régi kernel szól tovább). */
    void markClean() { nFlags &= ~static_cast<size_t>(EF_REBUILD | EF_CLEAR); }

    /**
     * Háttérszálas mód, szerkezetváltás (mód, ráta): üres késleltető vonal, mint a reconfigure() EF_CLEAR ága, kernel
     * nélkül. A kernel az első kerethatárig (graceRoom) ráér.
     */
    void restartEmpty() {
        dsp::fill_zero(vInBuffer, size_t{nFirSize} << 1);
        dsp::fill_zero(vOutBuffer, size_t{nFirSize} << 1);
        nBufSize = 0;
        nLatency = static_cast<uint32_t>(kernelLatency(nMode, nFirRank));
        nFlags &= ~static_cast<size_t>(EF_REBUILD | EF_CLEAR | EF_XFADE);
        dropHybrid();
    }

    /** Ennyi minta dolgozható még fel úgy, hogy a process() ne nyúljon a kernelhez (az első kerethatárig). */
    size_t graceRoom() const {
        const size_t limit = nMode == dspu::EQM_SPM ? (nFirSize >> 1) : nFirSize;
        return nBufSize < limit ? limit - nBufSize : 0;
    }

    /** A kernel megépítése a hívó szálán, keresztúsztatás nélkül, a késleltető vonal megtartásával (tartalék út). */
    void buildNow() {
        const size_t smooth = nFlags & EF_SMOOTH;
        nFlags = (nFlags & ~static_cast<size_t>(EF_SMOOTH | EF_CLEAR | EF_XFADE)) | EF_REBUILD;
        aqReconfigure();
        nFlags |= smooth;
    }

    // ---- A dspu::Equalizer hívásainak elfedése (double pontosságú IIR és FIR kernel)

    bool set_params(size_t id, const dspu::filter_params_t* params) {
        dblStale_ = true;
        return dspu::Equalizer::set_params(id, params);
    }
    void set_mode(dspu::equalizer_mode_t mode) {
        dblStale_ = true;
        dspu::Equalizer::set_mode(mode);
    }
    void set_sample_rate(size_t sr) {
        dblStale_ = true;
        dspu::Equalizer::set_sample_rate(sr);
    }
    void set_actual_sample_rate(size_t sr) {
        // A kernel a feldolgozás rátájához készül: más rátán a régiből nem lehet átúsztatni
        if (isKernelMode(nMode) && actual_sample_rate() != sr) nFlags |= EF_REBUILD | EF_CLEAR;
        dspu::Equalizer::set_actual_sample_rate(sr);
    }
    size_t get_latency() {
        aqReconfigure();
        return nLatency;
    }
    void reset() {
        if (trans_) finishTransition();                // üres pufferekkel nincs miből átúsztatni
        if (nFlags & EF_CLEAR) hasKernel_ = false;     // más szerkezet kernele: a következő építés azonnal éljen
        dspu::Equalizer::reset();
        dbl_.reset();
        if (preOn_) preCur_->reset();
    }
    /** Valós idejű. IIR: a double kaszkád (ha valamelyik sáv nem képezhető le: az LSP float bankja). */
    void process(float* out, const float* in, size_t samples) {
        aqReconfigure();
        if (nMode == dspu::EQM_IIR && dbl_.ok()) {
            dbl_.process(out, in, samples);
            return;
        }
        if (isKernelMode(nMode) && (preOn_ || trans_)) {
            processHybrid(out, in, samples);
            return;
        }
        dspu::Equalizer::process(out, in, samples);
    }

    /**
     * Az LSP reconfigure() helyett. IIR: a sávok újraépítése (az LSP-nél: analóg prototípus és float bank), majd a
     * double együtthatók. FIR / FFT / SPM: a sávok szétosztása, az IIR rész és a kernel (buildHybrid).
     * Valós idejű (nem foglal), ahogy az LSP reconfigure() is.
     */
    void aqReconfigure() {
        const bool dirty = (nFlags & (EF_REBUILD | EF_CLEAR)) != 0;
        if (nMode == dspu::EQM_IIR) {
            if (!dirty && !dblStale_) return;
            const bool clear = (nFlags & EF_CLEAR) != 0;
            if (holdIir_ && !clear) return;
            dspu::Equalizer::reconfigure();
            dbl_.build(vFilters, nFilters, clear);
            dblStale_ = false;
            dropHybrid();
            return;
        }
        if (isKernelMode(nMode)) {
            // Folyamatban lévő átállás közben a következő változás megvárja a végét (a háttérszálas úton is)
            if (dirty && (!trans_ || (nFlags & EF_CLEAR))) buildHybrid();
            return;
        }
        dspu::Equalizer::reconfigure();
    }

    /**
     * Valós idejű: a két csatorna együtt. IIR módban a double kaszkád egy ciklusban számolja őket; a többi módban (és ha
     * valamelyik sáv nem képezhető le) csatornánként a process(). A kimenet mindkét esetben a process()-ével azonos.
     */
    static void processStereo(AqEq& l, AqEq& r, float* outL, float* outR, const float* inL, const float* inR, size_t samples,
                              eqdbl::Path path) {
        l.aqReconfigure();
        r.aqReconfigure();
        if (l.nMode == dspu::EQM_IIR && r.nMode == dspu::EQM_IIR && l.dbl_.ok() && r.dbl_.ok()) {
            DoubleIir::processStereo(l.dbl_, r.dbl_, outL, outR, inL, inR, samples, path);
            return;
        }
        if (l.trans_ && r.trans_) l.warmNeed_ = r.warmNeed_ = std::max(l.warmNeed_, r.warmNeed_);   // együtt váltanak
        l.process(outL, inL, samples);
        r.process(outR, inR, samples);
    }

    /**
     * FIR / FFT: true = minden sáv a kernelben marad, a mély, keskeny is („Végig lineáris”, kFlagEqLinearBass). Váltásnál
     * a következő reconfigure() újraépít, a szokásos átállással. SPM és IIR módban nincs hatása.
     */
    void setAllLinear(bool on) {
        if (on == allLinear_) return;
        allLinear_ = on;
        if (nMode == dspu::EQM_FIR || nMode == dspu::EQM_FFT) nFlags |= EF_REBUILD;
    }
    bool allLinear() const { return allLinear_; }

    // ---- IIR, szóló hang közbeni sávállítás: az új szűrő a régi memóriájából indul, és a kimenet arra úszik át (Impl::stepIir)

    /** true: az új sávok nem lépnek maguktól életbe, csak a changeIir() hívásakor (mód- és rátaváltásnál mindig). */
    void holdIir(bool on) { holdIir_ = on; }
    /** Vár-e új beállítás a changeIir()-re. */
    bool iirStale() const { return nMode == dspu::EQM_IIR && (dblStale_ || (nFlags & (EF_REBUILD | EF_CLEAR)) != 0); }
    /** Valós idejű: az új sávok életbe lépnek; a régi szűrő a memóriájával együtt megmarad (oldIir_). true: más lett a szűrő. */
    bool changeIir() {
        oldIir().copyFrom(dbl_);
        holdIir_ = false;
        aqReconfigure();
        holdIir_ = true;
        return dbl_.ok() && oldIir().ok() && !dbl_.sameSections(oldIir());
    }
    /** Valós idejű: a két csatorna a changeIir() előtti szűrőkkel. */
    static void processStereoOld(AqEq& l, AqEq& r, float* outL, float* outR, const float* inL, const float* inR, size_t samples,
                                 eqdbl::Path path) {
        DoubleIir::processStereo(l.oldIir(), r.oldIir(), outL, outR, inL, inR, samples, path);
    }

    /** Teszthez, nem valós idejű: IIR módban a double kaszkád szakaszonként sorosan. */
    void processDoubleSequential(float* out, const float* in, size_t samples) {
        aqReconfigure();
        dbl_.process(out, in, samples, eqdbl::Path::kSequential);
    }
    /** A sávok double kaszkádja leképezhető-e (IIR módban a legutóbbi aqReconfigure() után). */
    bool doubleOk() const { return dbl_.ok(); }
    size_t doubleSections() const { return dbl_.sections(); }

    /** Valós idejű: az első kernel átvétele a `b` építőből (azonos mód, ráta, rang); a késleltető vonal marad. */
    void adoptFirst(AqEq& b) {
        std::swap(vConv, b.vConv);
        if (nMode == dspu::EQM_SPM) std::swap(vFft, b.vFft);
        nFlags &= ~static_cast<size_t>(EF_XFADE);
        std::swap(preNext_, b.preCur_);
        mask_ = b.mask_;
        startPre();
    }

    /**
     * Valós idejű, sávállítás: az azonos szerkezetű `b` építő kész kernelének átvétele. A késleltető vonal marad; az
     * átmenet az LSP-é. SPM: a következő kerettől az új magnitúdó, az átfedő ablak úsztat. FIR / FFT: a következő keret
     * átúsztat (EF_XFADE); hard = true (szűrőtípus vagy meredekség váltása): azonnali csere, ahogy háttérszál nélkül.
     * Ha a kernel előtti IIR rész is más, mindig a párhuzamos átállás (beginTransition).
     */
    void adoptBands(AqEq& b, bool hard) {
        mask_ = b.mask_;
        if (!preCur_->sameSections(*b.preCur_)) {
            std::swap(vNewConv, b.vConv);
            std::swap(preNext_, b.preCur_);
            beginTransition();
            return;
        }
        if (nMode == dspu::EQM_SPM) {
            std::swap(vConv, b.vConv);
            std::swap(vFft, b.vFft);
        } else if (hard) {
            std::swap(vConv, b.vConv);
            nFlags &= ~static_cast<size_t>(EF_XFADE);
        } else {
            std::swap(vNewConv, b.vConv);
            nFlags |= EF_XFADE;
        }
    }

    /**
     * A `k` kernellel ténylegesen megszólaló átvitel: a kernelben maradó sávok simított magnitúdója (kernelGain) és az
     * IIR-be kerülő sávok átvitele. A fázis csak az utóbbiaké (a kernel lineáris fázisú, a késleltetése külön mező).
     * Nem valós idejű (response()); a példány a sávokat már megkapta.
     */
    void hybridResponse(const KernelShape& k, double actualRate, const float* f, size_t count, float* magDb, float* phaseDeg) {
        const uint32_t pre = splitFor(k, actualRate, 0);
        for (size_t i = 0; i < count; ++i) {
            float re = 1.0f, im = 0.0f;
            chart(pre, &f[i], 1, &re, &im);
            // a feldolgozás a Nyquist-frekvenciáig tart; fölötte a görbe az utolsó értéket tartja
            const double m = std::hypot(re, im) * kernelGain(k, ~pre, std::min<double>(f[i], 0.5 * actualRate));
            magDb[i] = static_cast<float>(20.0 * std::log10(std::max(m, 1e-6)));
            phaseDeg[i] = std::atan2(im, re) * 57.29577951f;
        }
    }

    /** A sávok eredő átvitele, ahogy a double kaszkád szól (response(); nem valós idejű, a sávok a rebuild() után vannak). */
    void exactChart(const float* f, size_t count, float* re, float* im) const {
        for (size_t o = 0; o < count; o += kChartMax) chart(~0u, f + o, std::min(count - o, kChartMax), re + o, im + o);
    }

private:
    // ---- a sávok szétosztása a kernel és az IIR rész között

    /**
     * A `mask` sávjainak eredő átvitele (a sávok a rebuild() után vannak; count legfeljebb kChartMax). Az APO-sávok double
     * együtthatókkal, ahogy a double kaszkád számol: az LSP freq_chart() ezeket float-ban számolja, és magas rátán, mély
     * sávnál több dB-t téved (40 Hz, Q 10: 192 kHz-en 1,6 dB, 384 kHz-en 9 dB).
     */
    static constexpr size_t kChartMax = 32;
    void chart(uint32_t mask, const float* f, size_t count, float* re, float* im) const {
        float r[kChartMax], m[kChartMax];
        for (size_t k = 0; k < count; ++k) {
            re[k] = 1.0f;
            im[k] = 0.0f;
        }
        for (size_t i = 0; i < nFilters; ++i) {
            if (!(mask >> i & 1u) || vFilters[i].inactive()) continue;
            if (FilterPeek::kind(vFilters[i]) != FilterPeek::kApo || !sectionChart(vFilters[i], f, count, r, m))
                vFilters[i].freq_chart(r, m, f, count);
            for (size_t k = 0; k < count; ++k) {
                const float a = re[k] * r[k] - im[k] * m[k];
                im[k] = re[k] * m[k] + im[k] * r[k];
                re[k] = a;
            }
        }
    }

    /** Egy sáv átvitele a double szakaszaiból. false, ha a sáv nem képezhető le. */
    static bool sectionChart(const dspu::Filter& flt, const float* f, size_t count, float* re, float* im) {
        DblSection s[FILTER_CHAINS_MAX];
        const size_t n = filterSections(flt, s, FILTER_CHAINS_MAX);
        if (n == SIZE_MAX) return false;
        const double dw = 2.0 * 3.14159265358979323846 / static_cast<double>(FilterPeek::sampleRate(flt));
        for (size_t k = 0; k < count; ++k) {
            const std::complex<double> z1 = std::polar(1.0, -dw * f[k]), z2 = z1 * z1;
            std::complex<double> h(1.0, 0.0);
            for (size_t i = 0; i < n; ++i) h *= (s[i].b0 + s[i].b1 * z1 + s[i].b2 * z2) / (1.0 - s[i].a1 * z1 - s[i].a2 * z2);
            re[k] = static_cast<float>(h.real());
            im[k] = static_cast<float>(h.imag());
        }
        return true;
    }

    /** A `mask` sávjaiból épített kernel tényleges erősítése az `f` frekvencián (a képletek fent). */
    double kernelGain(const KernelShape& k, uint32_t mask, double f) const {
        constexpr int kInner = 10;   // FIR: a belső simítás ±5 lépése, felenként
        const double step = k.step(), x = f / step;
        const int half = k.mode == dspu::EQM_SPM ? 8 : 5;
        const double first = std::floor(x) - half + 1;
        float fr[kChartMax], re[kChartMax], im[kChartMax];
        // a [0, ráta/2] tartományba tükrözött frekvencia; true: a tükörképen az átvitel konjugált
        const auto fold = [&](double v, float& out) {
            const bool neg = v < 0.0;
            v = std::fabs(v);
            const bool over = v > 0.5 * k.rate;
            out = static_cast<float>(over ? k.rate - v : v);
            return neg != over;
        };
        double sum = 0.0, wsum = 0.0;
        if (k.mode != dspu::EQM_FIR) {
            for (int i = 0; i < 2 * half; ++i) fold((first + i) * step, fr[i]);
            chart(mask, fr, static_cast<size_t>(2 * half), re, im);
            for (int i = 0; i < 2 * half; ++i) {
                const double w = k.mode == dspu::EQM_SPM ? spmWeight(x - first - i) : blackmanNuttallWeight(x - first - i);
                sum += w * std::hypot(re[i], im[i]);
                wsum += w;
            }
            return std::fabs(sum / wsum);
        }
        for (int i = 0; i < 2 * half; ++i) {
            bool conj[kChartMax];
            for (int j = -kInner; j <= kInner; ++j) conj[j + kInner] = fold((first + i + 0.25 * j) * step, fr[j + kInner]);
            chart(mask, fr, 2 * kInner + 1, re, im);
            double sr = 0.0, si = 0.0, sw = 0.0;
            for (int j = -kInner; j <= kInner; ++j) {
                const double w = blackmanNuttallWeight(0.5 * j);
                sr += w * re[j + kInner];
                si += conj[j + kInner] ? -w * im[j + kInner] : w * im[j + kInner];
                sw += w;
            }
            const double w = blackmanNuttallWeight(x - first - i);
            sum += w * std::hypot(sr, si) / sw;
            wsum += w;
        }
        return std::fabs(sum / wsum);
    }

    /** A `mask` sávjaiból épített kernel eltérése a sávok görbéjétől az `f` frekvencián (dB, előjel nélkül). */
    double kernelErrorDb(const KernelShape& k, uint32_t mask, double f) const {
        float re, im;
        const float ff = static_cast<float>(f);
        chart(mask, &ff, 1, &re, &im);
        const double want = std::max<double>(std::hypot(re, im), kSplitFloor);
        return std::fabs(20.0 * std::log10(std::max(kernelGain(k, mask, f), kSplitFloor) / want));
    }

    /** SPM: a `mask` sávjaiból épített kernel legerősebb melléktónusa az `f` frekvenciájú hanghoz képest (arány). */
    double sideTone(const KernelShape& k, uint32_t mask, double f) const {
        constexpr int half = 10;
        const double step = k.step(), x = f / step, first = std::floor(x) - half + 1;
        float fr[kChartMax], re[kChartMax], im[kChartMax];
        for (int i = 0; i < 2 * half; ++i) fr[i] = static_cast<float>(std::min(std::fabs((first + i) * step), 0.5 * k.rate));
        fr[2 * half] = static_cast<float>(f);
        chart(mask, fr, 2 * half + 1, re, im);
        const double own = std::hypot(re[2 * half], im[2 * half]);
        double worst = 0.0;
        for (int j = -3; j <= 3; ++j) {
            if (j == 0) continue;
            double sum = 0.0;   // sima görbénél nulla: a hang saját szintjét kivonva a levágott tagok sem számítanak
            for (int i = 0; i < 2 * half; ++i) sum += (std::hypot(re[i], im[i]) - own) * spmSideWeight(x, first + i, j);
            worst = std::max(worst, std::fabs(sum));
        }
        return worst / std::max(own, kSplitFloor);
    }

    /** A `mask` sávjaiból épített kernel hibája az `f` frekvencián, a megengedetthez (kSplitLevelDb, kSplitSide) mérve. */
    double kernelDefect(const KernelShape& k, uint32_t mask, double f) const {
        const double level = kernelErrorDb(k, mask, f) / kSplitLevelDb;
        return k.mode == dspu::EQM_SPM ? std::max(level, sideTone(k, mask, f) / kSplitSide) : level;
    }

    /** Az `i`. sáv legnagyobb hibája (kernelDefect), ha egyedül volna a kernelben; at: ennek a frekvenciája. */
    double bandDefect(const KernelShape& k, size_t i, double& at) const {
        const dspu::filter_params_t& p = FilterPeek::params(vFilters[i]);
        const double top = std::min(20000.0, 0.45 * k.rate), step = k.step();
        double worst = 0.0;
        const auto test = [&](double f) {
            if (!(f >= kSplitMinHz) || f > top) return;
            const double e = kernelDefect(k, 1u << i, f);
            if (e > worst) {
                worst = e;
                at = f;
            }
        };
        const double q = std::max(0.5, static_cast<double>(p.fQuality));
        const float fc[2] = { p.fFreq, p.fFreq2 };
        // Sok lépésköznél szélesebb sávnál a hiba elhanyagolható: azt nem kell végigszámolni
        const double width = std::min(fc[0], fc[1]) / (std::max(1.0, q) * std::max<size_t>(1, p.nSlope));
        if (width > 60.0 * step) return 0.0;
        for (int c = 0; c < (fc[0] == fc[1] ? 1 : 2); ++c) {
            for (int j = -6; j <= 6; ++j) test(fc[c] * std::exp2(0.25 * j));
            for (double r : { -1.0, -0.5, 0.5, 1.0 }) test(fc[c] * (1.0 + r / q));
            // Két pont között a legnagyobb a hiba. A sáv körüli felezőpontok mindig benne vannak, így a döntés nem
            // függ attól, hogy a sáv közepe épp pontra esik-e.
            for (int j = -1; j <= 1; ++j) test((std::floor(fc[c] / step) + 0.5 + j) * step);
        }
        return worst;
    }

    /**
     * Mely sávokat számolja az IIR a `k` kernel mellett (bitenként). Az a sáv kerül át, amelyik a kernelben a
     * megengedettnél nagyobb hibát okozna (kernelDefect > 1); a `prev`-ben már átkerült sáv csak kSplitLeave alatt jön
     * vissza. Ha a kernelben maradó sávok hibája együtt még kSplitTotal fölött van, a legnagyobb hibájúak is átkerülnek.
     * A sávok a rebuild() után vannak. Foglalás nélküli. „Végig lineáris” beállításnál FIR és FFT módban egyik sem kerül át.
     */
    uint32_t splitFor(const KernelShape& k, double actualRate, uint32_t prev) const {
        if (allLinear_ && k.mode != dspu::EQM_SPM) return 0;
        double err[EQ_FILTERS] = {}, at[EQ_FILTERS] = {};
        uint32_t pre = 0, movable = 0, rest = 0;
        for (size_t i = 0; i < nFilters; ++i) {
            if (vFilters[i].inactive()) continue;
            rest |= 1u << i;
            err[i] = bandDefect(k, i, at[i]);
            if (!canPrefilter(k, actualRate, i)) continue;
            movable |= 1u << i;
            if (err[i] > ((prev >> i & 1u) ? kSplitLeave : 1.0)) pre |= 1u << i;
        }
        rest &= ~pre;
        while (rest & movable) {
            double sum = 0.0, worst = 0.0;
            for (size_t i = 0; i < nFilters; ++i)
                if (rest >> i & 1u) sum += err[i];
            if (sum <= kSplitTotal) break;   // együtt sem érhetik el a határt
            for (size_t i = 0; i < nFilters; ++i)
                if ((rest >> i & 1u) && at[i] > 0.0) worst = std::max(worst, kernelDefect(k, rest, at[i]));
            if (worst <= kSplitTotal) break;
            size_t big = EQ_FILTERS;
            for (size_t i = 0; i < nFilters; ++i)
                if ((rest & movable) >> i & 1u)
                    if (big == EQ_FILTERS || err[i] > err[big]) big = i;
            pre |= 1u << big;
            rest &= ~(1u << big);
        }
        return pre;
    }

    /**
     * Számolható-e a sáv IIR-rel a feldolgozás rátáján. FFT és SPM módban nincs túlmintavételezés, a görbe viszont a
     * decramppal növelt rátán készül: magas sávnál a kettő eltér, ezért ott a sáv a kernelben marad.
     */
    bool canPrefilter(const KernelShape& k, double actualRate, size_t i) const {
        const dspu::filter_params_t& p = FilterPeek::params(vFilters[i]);
        if (k.rate != static_cast<double>(nSampleRate) && std::max(p.fFreq, p.fFreq2) > actualRate / 16.0) return false;
        DblSection s[FILTER_CHAINS_MAX];
        return filterSections(vFilters[i], s, FILTER_CHAINS_MAX) != SIZE_MAX;
    }

    void rebuildFilters(bool clear) {
        sBank.begin();
        for (size_t i = 0; i < nFilters; ++i) vFilters[i].rebuild();
        sBank.end(clear);
    }

    /** Az IIR rész (preNext_) együtthatói a `mask` sávjaiból, a feldolgozás rátáján. */
    void buildPre(uint32_t mask, size_t rate) {
        if (mask != 0 && rate != nSampleRate) {
            for (int back = 0; back < 2; ++back) {
                for (size_t i = 0; i < nFilters; ++i) {
                    if (!(mask >> i & 1u)) continue;
                    const dspu::filter_params_t fp = FilterPeek::params(vFilters[i]);
                    vFilters[i].update(back ? nSampleRate : rate, &fp);
                }
                rebuildFilters(true);
                if (!back) preNext_->build(vFilters, nFilters, true, mask);
            }
            return;
        }
        preNext_->build(vFilters, nFilters, true, mask);
    }

    // ---- a kernel és az IIR rész együttes építése

    /**
     * Az LSP Equalizer::reconfigure() FIR / FFT / SPM ágai helyett: a sávok szétosztása, az IIR rész, és a kernel a
     * maradék sávokból. Ha a példánynak nincs érvényes kernele (vagy üres késleltető vonallal indul), az új azonnal él.
     * Különben az LSP átmenete (IIR-változás nélkül), vagy a párhuzamos átállás (beginTransition).
     */
    void buildHybrid() {
        const bool clear = (nFlags & EF_CLEAR) != 0;
        rebuildFilters(clear);
        KernelShape k;
        k.mode = nMode;
        k.rate = nMode == dspu::EQM_FIR ? double(nSampleRate) : double(actual_sample_rate());
        k.n = nFirSize;
        mask_ = splitFor(k, double(actual_sample_rate()), mask_);
        buildPre(mask_, static_cast<size_t>(k.rate));

        if (clear) {
            dsp::fill_zero(vInBuffer, size_t{nFirSize} << 1);
            dsp::fill_zero(vOutBuffer, size_t{nFirSize} << 1);
            nBufSize = 0;
        }
        if (clear || !hasKernel_) {
            nFlags &= ~static_cast<size_t>(EF_XFADE);
            buildKernel(vConv, vNewConv);
            startPre();
        } else if (preCur_->sameSections(*preNext_)) {
            if (nMode != dspu::EQM_SPM && (nFlags & EF_SMOOTH)) {
                buildKernel(vNewConv, vNewConv);
                nFlags |= EF_XFADE;
            } else {
                buildKernel(vConv, vNewConv);
            }
        } else {
            buildKernel(vNewConv, vInNext_);   // a futó kernel (vConv) még szól
            beginTransition();
        }
        nLatency = static_cast<uint32_t>(kernelLatency(nMode, nFirRank));
        nFlags &= ~static_cast<size_t>(EF_REBUILD | EF_CLEAR);
    }

    /**
     * A kernel a mask_-on kívüli sávokból a `dst`-be, az LSP Equalizer::reconfigure() (lsp-dsp-units 1.0.38) lépéseivel.
     * Három különbség: az IIR-be került sávok kimaradnak; a FIR kernel impulzusválasza a double kaszkádból jön (az
     * LSP-nél: sBank.impulse_response, float); az FFT és az SPM kernel mély pontjai az APO-sávoknál double-ban készülnek
     * (lowBins). scratch: legalább 2·N float munkaterület; lehet maga a `dst` is, ha az 4·N.
     */
    void buildKernel(float* dst, float* scratch) {
        const size_t half_size = nFirSize >> 1;
        if (nMode == dspu::EQM_FIR) {
            dspu::windows::blackman_nuttall(scratch, size_t{nFirSize} << 1);
            if (dbl_.build(vFilters, nFilters, true, ~mask_))
                dbl_.impulse(vTemp, nFirSize);
            else
                sBank.impulse_response(vTemp, nFirSize);   // ilyenkor nincs IIR rész (canPrefilter ugyanezt nézi)
            dblStale_ = true;   // a kaszkád memóriáját az impulzusválasz használta: IIR-re váltáskor újra kell építeni
            dsp::mul2(vTemp, &scratch[nFirSize], nFirSize);
            dsp::pcomplex_r2c(vFft, vTemp, nFirSize);
            dsp::packed_direct_fft(vFft, vFft, nFirRank);
            dsp::pcomplex_mod(vTemp, vFft, nFirSize);
        } else {
            const size_t freq_size = half_size + 1;
            size_t num_filters = 0;
            dsp::lin_inter_set(scratch, 0, 0.0f, int32_t(half_size), 0.5f * static_cast<uint32_t>(actual_sample_rate()), 0,
                               uint32_t(freq_size));
            for (size_t i = 0; i < nFilters; ++i) {
                if ((mask_ >> i & 1u) || vFilters[i].inactive()) continue;
                vFilters[i].freq_chart(vFft, scratch, freq_size);
                if (FilterPeek::kind(vFilters[i]) == FilterPeek::kApo) lowBins(vFilters[i], scratch, vFft);
                if (num_filters++ > 0) {
                    dsp::pcomplex_mod(vFft, vFft, freq_size);
                    dsp::mul2(vTemp, vFft, freq_size);
                } else {
                    dsp::pcomplex_mod(vTemp, vFft, freq_size);
                }
            }
            if (num_filters > 0)
                dsp::reverse2(&vTemp[freq_size], &vTemp[1], half_size - 1);
            else
                dsp::fill_one(vTemp, nFirSize);
        }
        if (nMode == dspu::EQM_SPM) {
            dsp::pcomplex_r2c(dst, vTemp, nFirSize);
            dspu::windows::sqr_cosine(vFft, nFirSize);
            return;
        }
        dsp::pcomplex_r2c(vFft, vTemp, nFirSize);
        dsp::packed_reverse_fft(vFft, vFft, nFirRank);
        dsp::pcomplex_c2r(&vTemp[half_size], vFft, nFirSize);
        dsp::copy(vTemp, &vTemp[nFirSize], half_size);
        dspu::windows::blackman_nuttall(scratch, nFirSize);
        dsp::mul2(vTemp, scratch, nFirSize);
        dsp::fastconv_parse(dst, vTemp, nFirRank + 1);
    }

    /**
     * Egy APO-sáv átvitele (packed complex, dst) a kernel mély pontjain, a ráta 1/128-áig, double együtthatókkal. Az LSP float
     * együtthatóinak hibája itt nagy (chart()): 384 kHz-en egy 25–90 Hz-es mély polc 2 dB-t is tévedett. Följebb elhanyagolható.
     */
    void lowBins(const dspu::Filter& flt, const float* f, float* dst) const {
        float re[kChartMax], im[kChartMax];
        for (size_t o = 0; o < nFirSize / 128; o += kChartMax) {
            if (!sectionChart(flt, f + o, kChartMax, re, im)) return;
            for (size_t k = 0; k < kChartMax; ++k) {
                dst[2 * (o + k)] = re[k];
                dst[2 * (o + k) + 1] = im[k];
            }
        }
    }

    // ---- az IIR rész és az átállás (valós idejű, foglalás nélkül)

    size_t frameLimit() const { return nMode == dspu::EQM_SPM ? (nFirSize >> 1) : nFirSize; }
    /** Az új minták helye a bemeneti pufferben (az LSP process() szerint). */
    size_t inOffset() const { return nMode == dspu::EQM_SPM ? (nFirSize >> 1) : 0; }

    /** Nincs kernel, és nincs IIR rész sem. */
    void dropHybrid() {
        trans_ = preOn_ = hasKernel_ = false;
        mask_ = 0;
    }

    /**
     * Az első kernel (vConv) IIR része, a preNext_, azonnal él. A kernel megérkezéséig gyűjtött mintákon itt, utólag megy
     * végig, így a kimenet ugyanaz, mintha a kernel az első mintánál már kész lett volna.
     */
    void startPre() {
        std::swap(preCur_, preNext_);
        preCur_->reset();
        preOn_ = preCur_->sections() > 0;
        trans_ = false;
        hasKernel_ = true;
        if (preOn_ && nBufSize > 0) preCur_->process(&vInBuffer[inOffset()], &vInBuffer[inOffset()], nBufSize);
    }

    /** A kész új kernel (vNewConv) és IIR rész (preNext_) párhuzamos felfuttatása; a váltás kerethatáron (switchDue). */
    void beginTransition() {
        // Azonos felépítésnél az új IIR a régi állapotából megy tovább (mint IIR módban), csak a kernel ablakát kell
        // kitöltenie. Különben üresen indul: a mély, keskeny sávok beállását is megvárja (legfeljebb fél másodpercig).
        const bool warm = preNext_->startFrom(*preCur_);
        const double rate = static_cast<double>(nMode == dspu::EQM_FIR ? nSampleRate : actual_sample_rate());
        const double settle = warm ? 0.0 : std::min(preNext_->settleSamples(), 0.5 * rate);
        warmNeed_ = std::max<size_t>(nFirSize, static_cast<size_t>(settle));
        warmed_ = 0;
        trans_ = true;
        nFlags &= ~static_cast<size_t>(EF_XFADE);
    }
    bool switchDue() const { return trans_ && warmed_ >= warmNeed_; }

    /** Az új út veszi át a régi helyét (mutatócserék). */
    void finishTransition() {
        std::swap(vConv, vNewConv);
        std::swap(vInBuffer, vInNext_);
        std::swap(preCur_, preNext_);
        preOn_ = preCur_->sections() > 0;
        trans_ = false;
    }

    static void prefilter(DoubleIir& iir, float* out, const float* in, size_t n) {
        if (iir.sections() > 0) iir.process(out, in, n);
        else dsp::copy(out, in, n);
    }

    /** Az LSP Equalizer::process() FIR / FFT / SPM ága, a kernel előtti IIR résszel és a párhuzamos átállással. */
    void processHybrid(float* out, const float* in, size_t samples) {
        const size_t limit = frameLimit(), offs = inOffset();
        while (samples > 0) {
            if (nBufSize >= limit) {
                if (nMode == dspu::EQM_SPM) frameSpm();
                else frameConv();
                nBufSize = 0;
            }
            const size_t n = std::min(samples, limit - nBufSize);
            if (trans_) {
                prefilter(*preNext_, &vInNext_[offs + nBufSize], in, n);
                warmed_ += n;
            }
            prefilter(*preCur_, &vInBuffer[offs + nBufSize], in, n);
            dsp::copy(out, &vOutBuffer[nBufSize], n);
            nBufSize += n;
            out += n;
            in += n;
            samples -= n;
        }
    }

    void frameSpm() {
        const size_t half_len = nFirSize >> 1;
        // Innentől az új út keretei jönnek; a régi utolsó keretével a sin²-es ablak úsztatja át őket
        if (switchDue()) finishTransition();
        dsp::move(vOutBuffer, &vOutBuffer[half_len], half_len);
        dsp::fill_zero(&vOutBuffer[half_len], half_len);
        dsp::pcomplex_r2c(vTemp, vInBuffer, nFirSize);
        dsp::packed_direct_fft(vTemp, vTemp, nFirRank);
        dsp::pcomplex_mul2(vTemp, vConv, nFirSize);
        dsp::packed_reverse_fft(vTemp, vTemp, nFirRank);
        dsp::pcomplex_c2r(vTemp, vTemp, nFirSize);
        dsp::fmadd3(vOutBuffer, vTemp, vFft, nFirSize);
        dsp::move(vInBuffer, &vInBuffer[half_len], half_len);
        if (trans_) dsp::move(vInNext_, &vInNext_[half_len], half_len);
    }

    void frameConv() {
        const size_t conv_rank = nFirRank + 1, half = nFirSize >> 1;
        const bool sw = switchDue(), fade = sw || (nFlags & EF_XFADE);
        dsp::move(vOutBuffer, &vOutBuffer[nFirSize], nFirSize);
        dsp::fill_zero(&vOutBuffer[nFirSize], nFirSize);
        dsp::fastconv_parse_apply(vOutBuffer, vTemp, vConv, vInBuffer, conv_rank);
        if (!fade) return;
        // Ugyanaz a keret az új kernellel is, átállásnál az új IIR rész kimenetéből
        if (sw) finishTransition();
        else dsp::copy(vConv, vNewConv, size_t{nFirSize} * 4);
        dsp::fill_zero(vFft, size_t{nFirSize} * 2);
        dsp::fastconv_parse_apply(vFft, vTemp, vConv, vInBuffer, conv_rank);
        dsp::lramp1(&vOutBuffer[half], 1.0f, 0.0f, nFirSize);
        dsp::lramp_add2(&vOutBuffer[half], &vFft[half], 0.0f, 1.0f, nFirSize);
        dsp::copy(&vOutBuffer[nFirSize + half], &vFft[nFirSize + half], half);
        nFlags &= ~static_cast<size_t>(EF_XFADE);
    }

    /** IIR módban a kernel előtti rész következő példánya szabad: az tartja a régi szűrőt. (A kernelépítés mindig újraírja.) */
    DoubleIir& oldIir() { return *preNext_; }

    DoubleIir dbl_;
    bool holdIir_ = false;   // holdIir()
    bool dblStale_ = true;   // a double kaszkád együtthatói nem a mostani beállításé
    // A kernel előtti IIR rész: a futó, és a következő (építéskor és átállásnál). Foglalás csak az init()-ben.
    std::unique_ptr<DoubleIir> preCur_, preNext_;
    float* vInNext_ = nullptr;          // az új út bemeneti puffere átállásnál (2·N float, mint a vInBuffer)
    uint8_t* vInNextData_ = nullptr;
    uint32_t mask_ = 0;                 // a legutóbb átvett vagy épített szétosztás: ezek a sávok az IIR részben vannak
    bool allLinear_ = false;            // FIR / FFT: minden sáv a kernelben marad (setAllLinear)
    bool hasKernel_ = false;            // a vConv a mostani szerkezethez tartozó, érvényes kernel
    bool preOn_ = false;                // van futó IIR rész (preCur_)
    bool trans_ = false;                // az új út még párhuzamosan fut (vNewConv, preNext_, vInNext_)
    size_t warmed_ = 0, warmNeed_ = 0;  // az új út eddigi és szükséges mintái a váltásig
};
inline bool bitEq(float a, float b) { return std::memcmp(&a, &b, sizeof(float)) == 0; }

/** Egy kernel teljes leírása: ebből (és csak ebből) számolódik. A háttérszál és a feldolgozó szál ezt veti össze. */
struct EqSpec {
    uint32_t sr = 0;          // a feldolgozás mintavétele
    uint32_t decramp = 0;     // a decramp szorzója (a dspu::Equalizer rátája sr · decramp)
    uint32_t rank = 0;        // a kernel rangja
    int mode = -1;            // dspu::equalizer_mode_t
    uint32_t allLinear = 0;   // FIR / FFT: minden sáv a kernelben marad (más módban 0); sávállításként cserélhető
    dspu::filter_params_t fp[2][EQ_FILTERS] = {};   // a sávok, csatornánként (limit_params előtt)

    /** A késleltetést és a puffereket meghatározó rész: ha ez egyezik, a kernel sávállításként cserélhető. */
    bool sameStructure(const EqSpec& o) const {
        return sr == o.sr && decramp == o.decramp && rank == o.rank && mode == o.mode;
    }
    bool operator==(const EqSpec& o) const {
        if (!sameStructure(o) || allLinear != o.allLinear) return false;
        for (size_t c = 0; c < 2; ++c)
            for (size_t j = 0; j < EQ_FILTERS; ++j) {
                const dspu::filter_params_t& a = fp[c][j];
                const dspu::filter_params_t& b = o.fp[c][j];
                if (a.nType != b.nType || a.nSlope != b.nSlope || !bitEq(a.fFreq, b.fFreq) || !bitEq(a.fFreq2, b.fFreq2) ||
                    !bitEq(a.fGain, b.fGain) || !bitEq(a.fQuality, b.fQuality))
                    return false;
            }
        return true;
    }
};

// A kész kernel helyének állapota (EqPair::kstate)
enum : int {
    kKernelIdle = 0,      // az építő a háttérszálé (nincs közzétett kernel)
    kKernelReady = 1,     // közzétett kernel az építőben: a feldolgozó szál átveheti, a háttérszál visszaveheti
    kKernelAdopting = 2,  // a feldolgozó szál épp nézi vagy átveszi (a háttérszál nem nyúl hozzá)
};

} // namespace

uint32_t Equalizer::decrampFactor(int32_t decramp, uint32_t sampleRate) {
    // para_equalizer::calc_decramping
    if (sampleRate == 0) return 1;
    const float kf = 44100.0f / static_cast<float>(sampleRate);
    uint32_t exp = 1;
    switch (decramp) {
        case 0: exp = 1; break;
        case 1: exp = 2; break;
        case 2: exp = 3; break;
        case 3: exp = 4; break;
        case 4: exp = 6; break;
        case 5: exp = 8; break;
        default: exp = 1; break;
    }
    exp = static_cast<uint32_t>(ceilf(exp * kf));
    switch (exp) {
        case 0:
        case 1: return 1;
        case 2: case 3: case 4: case 6: case 8: return exp;
        case 5: case 7: return exp + 1;
        default: break;
    }
    return 8;
}

uint32_t Equalizer::firRankFor(uint32_t sampleRate) {
    // A kernel hossza a mintavétellel együtt nő, így a frekvenciafelbontás (Hz) és a késleltetés (ms) a 44,1/48 kHz-es
    // értéken marad. A decramp nem számít bele (a ráta a kimeneti, feldolgozási mintavétel).
    if (sampleRate < 88200) return EQ_RANK;
    if (sampleRate < 176400) return EQ_RANK + 1;
    if (sampleRate < 352800) return EQ_RANK + 2;
    return EQ_RANK + 3;
}

uint32_t Equalizer::rankFor(uint32_t sampleRate, int32_t base) {
    const uint32_t autoRank = firRankFor(sampleRate);
    if (base <= 0) return autoRank;
    const uint32_t b = std::clamp<uint32_t>(static_cast<uint32_t>(base), static_cast<uint32_t>(EQ_RANK), kMaxRank);
    return std::min<uint32_t>(b + (autoRank - static_cast<uint32_t>(EQ_RANK)), kMaxRank);
}

struct Equalizer::Impl {
    struct Filter {
        dspu::filter_params_t sFP{};
        dspu::filter_params_t sOldFP{};
    };
    struct Channel {
        AqEq* pEq = nullptr;   // a futó rangú példány (EqPair), csak a feldolgozó szál cseréli
        dspu::Oversampler sOversampler;
        Filter vFilters[EQ_FILTERS];
        float vOutBuffer[EQ_BUFFER_SIZE];
    };
    /**
     * Egy adott rangú dspu::Equalizer csatornánként (eq), és a háttérszálas kernelépítés „építő” példányai (bld). A
     * foglalás (init) nem valós idejű szálon történik: a futó példányoké a konstruktorban, az építőké az első építés
     * előtt (initBuilder). A két példány kernelpufferei az átvételkor helyet cserélnek; együtt szűnnek meg.
     */
    struct EqPair {
        explicit EqPair(size_t r) : rank(r) {
            for (auto& e : eq) {
                ok = ok && e.init(EQ_FILTERS, r);
                e.set_smooth(true);
            }
        }
        /** Nem valós idejű (prepMu alatt): az építő példányok lefoglalása. false: nem sikerült. */
        bool initBuilder() {
            if (bldTried) return bldOk;
            bldTried = true;
            bldOk = true;
            for (auto& b : bld) bldOk = bldOk && b.init(EQ_FILTERS, rank);
            return bldOk;
        }
        size_t rank;
        bool ok = true;
        AqEq eq[2];
        AqEq bld[2];
        bool bldTried = false, bldOk = false;    // prepMu alatt
        std::atomic<int> kstate{kKernelIdle};    // a bld-ben lévő kernel állapota (kKernel*)
        EqSpec built;   // a közzétett kernel leírása: a háttérszál írja (kKernelIdle), a feldolgozó szál olvassa (kKernelAdopting)
    };
    Channel ch[2];
    float vBuffer[2][EQ_BUFFER_SIZE];          // a túlmintavételezett blokk, csatornánként
    float vFadeBuf[2][EQ_BUFFER_SIZE];         // IIR-átúsztatás: a régi szűrő kimenete, csatornánként
    eqdbl::Path iirPath = eqdbl::Path::kAuto;  // a double kaszkád útja (Equalizer::setIirPathForTest)
    // IIR mód: szóló hang közben az új sávok kGlideMs alatt, átúsztatva lépnek életbe (stepIir)
    bool iirLive = false;                      // szólt-e az IIR-szűrő a legutóbbi settleIir() óta
    uint32_t iirFade = 0;                      // az átúsztatásból hátralévő minták (az eredeti rátán)
    uint32_t fSampleRate = 0;
    uint32_t nDecramp = 1;
    size_t latency = 0;

    // Rangcsere. A prepare() (nem valós idejű) tesz a `spare` helyre egy kész példánypárt; a setSampleRate()
    // (valós idejű is lehet) zár és foglalás nélkül átveszi, a lecseréltet a `retired` helyre teszi, és azt a
    // következő prepare() vagy a destruktor szabadítja fel. A `swapping` jelzi, hogy a feldolgozó szál épp a
    // tartalékot nézi: a prepare() ilyenkor megvárja, mielőtt a visszavett tartalékot felszabadítaná, vagy a futó
    // rangot olvasná (a cserét magát nem várja, az foglalás nélküli, rövid szakasz).
    EqPair* active = nullptr;
    std::atomic<EqPair*> spare{nullptr};
    std::atomic<EqPair*> retired{nullptr};
    std::atomic<bool> swapping{false};
    std::atomic<size_t> activeRank{EQ_RANK};
    std::atomic<int32_t> rankBase{0};   // Equalizer::setRankBase (0 = automatikus)
    std::mutex prepMu;                  // a prepare() és a serviceWorker() hívói (nem valós idejű szálak) egymás után

    // ---- Háttérszálas kernelépítés (M2b; a leírás az ee_dsp.hpp-ban)
    //
    // A feldolgozó szál az update()-ben közzéteszi a kért kernel leírását (wantShared, seqlock). A serviceWorker()
    // (prepMu alatt) a futó pár építő példányaiban megépíti, a leírását a pár `built` mezőjébe írja, és a `kstate`-et
    // kKernelReady-re állítja. A feldolgozó szál (tryAdopt) a kstate-et kKernelAdopting-ra váltva veszi át: a
    // kernelpufferek mutatóit cseréli a futó és az építő példány között. Az építőhöz a háttérszál csak kKernelIdle
    // állapotban nyúl, a feldolgozó szál csak kKernelAdopting állapotban. A párokat csak a prepare() és a destruktor
    // szabadítja fel, a prepMu alatt, ezért a serviceWorker() alatt a futó pár biztosan él.
    std::atomic<bool> asyncOn{false};
    std::atomic<EqPair*> activeShared{nullptr};   // az `active` másolata a háttérszálnak
    std::atomic<uint32_t> wantSeq{0};             // a wantShared seqlockja (páratlan: írás folyamatban)
    EqSpec wantShared;
    uint32_t wantBuild = 0;                       // a wantShared-hez kell-e háttérszálas építés (a seqlock védi)
    std::atomic<uint32_t> needGen{0};             // nő, amikor a futó példány kernel nélkül marad (szerkezetváltás)
    std::atomic<uint64_t> rtBuilds{0};
    std::atomic<uint64_t> workerBuilds{0};
    std::atomic<uint64_t> guardTrips{0};          // a biztonsági őr (guard) ennyiszer nullázott
    // csak a feldolgozó szál
    EqSpec want;               // a legutóbbi update() leírása
    EqSpec run;                // a futó kernel leírása (ha haveKernel)
    EqSpec scratch;
    bool physValid = false;    // a futó példányok FIR / FFT / SPM módban, a `want` szerkezetében állnak
    bool haveKernel = false;   // és van hozzá kernelük
    bool asyncRegime = false;  // a legutóbbi update() a háttérszálas úton ment
    // csak a serviceWorker() (prepMu alatt)
    EqPair* wPair = nullptr;
    EqSpec wSpec;              // a legutóbb közzétett kernel leírása
    EqSpec wWant;
    bool wValid = false;
    uint32_t wNeedGen = 0;
    std::atomic<uint32_t> wSeenSeq{0};   // az eddig feldolgozott kérés (wantSeq) és needGen
    std::atomic<uint32_t> wSeenGen{0};

    Impl() {
        initDsp();
        active = new EqPair(EQ_RANK);
        activeShared.store(active);
        for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
            Channel& c = ch[c_idx];
            c.sOversampler.init();
            c.sOversampler.set_filtering(false);
            c.pEq = &active->eq[c_idx];
            for (Filter& f : c.vFilters) {
                f.sOldFP.nType = dspu::FLT_NONE; f.sOldFP.fFreq = 0.0f; f.sOldFP.fFreq2 = 0.0f;
                f.sOldFP.fGain = 1.0f; f.sOldFP.nSlope = 0; f.sOldFP.fQuality = 0.0f;
                f.sFP = f.sOldFP;
            }
        }
        std::memset(vBuffer, 0, sizeof(vBuffer));
        std::memset(vFadeBuf, 0, sizeof(vFadeBuf));
    }

    ~Impl() {
        delete spare.exchange(nullptr);
        delete retired.exchange(nullptr);
        delete active;
    }

    /** Nem valós idejű: a `rank` rangú tartalékpár elkészítése. false, ha a foglalás nem sikerült (a régi rang marad). */
    bool prepare(size_t rank) {
        std::lock_guard<std::mutex> lk(prepMu);  // több nem valós idejű hívó (motor, kimenet szála) ne fusson egyszerre
        wPair = nullptr;                         // a serviceWorker() ne hivatkozzon itt felszabadított párra
        wValid = false;
        EqPair* old = spare.exchange(nullptr);   // a feldolgozó szál ezt már nem veheti át
        while (swapping.load()) std::this_thread::yield();
        delete retired.exchange(nullptr);
        if (activeRank.load() == rank) {
            delete old;
            return true;
        }
        if (old && old->rank == rank) {
            spare.store(old);
            return true;
        }
        delete old;
        auto* n = new EqPair(rank);
        if (!n->ok) {
            delete n;
            return false;
        }
        spare.store(n);
        return true;
    }

    /** Valós idejű: ha kész a `rank` rangú tartalék, átveszi (mutatócsere), és minden beállítást újraküld neki. */
    void adoptSpare(size_t rank) {
        if (active->rank == rank || spare.load(std::memory_order_relaxed) == nullptr ||
            retired.load() != nullptr)
            return;   // nincs kész tartalék (vagy a régi még nincs felszabadítva): a régi rang marad
        swapping.store(true);
        EqPair* s = spare.load();
        if (s && s->rank == rank && spare.compare_exchange_strong(s, nullptr)) {
            for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
                AqEq& n = s->eq[c_idx];
                n.set_mode(active->eq[c_idx].mode());
                n.set_sample_rate(fSampleRate * nDecramp);
                n.set_actual_sample_rate(fSampleRate);
                n.setAllLinear(active->eq[c_idx].allLinear());
                for (size_t j = 0; j < EQ_FILTERS; ++j) n.set_params(j, &ch[c_idx].vFilters[j].sFP);
                ch[c_idx].pEq = &n;
            }
            EqPair* old = active;
            active = s;
            activeShared.store(s);
            activeRank.store(rank);
            retired.store(old);
            iirLive = false;
            iirFade = 0;
            physValid = false;    // az új példányoknak még nincs kernelük: a következő update() rendezi
            haveKernel = false;
        }
        swapping.store(false);
    }

    // ---------------------------------------------------------- háttérszálas kernelépítés

    /** Valós idejű: a kért kernel leírásának közzététele a háttérszálnak (seqlock, mint a ParamBlock). */
    void publishWant(const EqSpec& s, bool build) {
        const uint32_t q = wantSeq.load(std::memory_order_relaxed);
        wantSeq.store(q + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(static_cast<void*>(&wantShared), &s, sizeof(EqSpec));
        wantBuild = build ? 1u : 0u;
        std::atomic_thread_fence(std::memory_order_release);
        wantSeq.store(q + 2, std::memory_order_release);
    }

    bool readWant(EqSpec& out, bool& build, uint32_t& seq) const {
        const uint32_t s1 = wantSeq.load(std::memory_order_acquire);
        if (s1 & 1u) return false;
        std::memcpy(static_cast<void*>(&out), static_cast<const void*>(&wantShared), sizeof(EqSpec));
        const uint32_t b = wantBuild;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (wantSeq.load(std::memory_order_relaxed) != s1) return false;
        build = b != 0;
        seq = s1;
        return true;
    }

    /** Nem valós idejű: a legutóbb kért kernel megépítése a futó pár építő példányaiban (Equalizer::serviceWorker). */
    bool serviceWorker() {
        if (!asyncOn.load(std::memory_order_relaxed)) return true;
        // Gyors út: nincs új kérés, és a futó példány sem maradt kernel nélkül
        if (wantSeq.load(std::memory_order_acquire) == wSeenSeq.load(std::memory_order_relaxed) &&
            needGen.load(std::memory_order_acquire) == wSeenGen.load(std::memory_order_relaxed))
            return true;

        std::lock_guard<std::mutex> lk(prepMu);
        const uint32_t g = needGen.load(std::memory_order_acquire);   // a kérés olvasása előtt
        EqSpec& w = wWant;
        bool build = false;
        uint32_t seq = 0;
        if (!readWant(w, build, seq)) return false;   // épp írás zajlik
        const auto done = [&]() {
            wSeenSeq.store(seq, std::memory_order_relaxed);
            wSeenGen.store(g, std::memory_order_relaxed);
            return true;
        };
        const auto mode = static_cast<dspu::equalizer_mode_t>(w.mode);
        if (!build || !isKernelMode(mode)) return done();

        EqPair* p = activeShared.load(std::memory_order_acquire);
        if (!p || p->rank != w.rank) return false;   // rangcsere közben: a feldolgozó szál mindjárt új kérést tesz közzé
        if (wPair != p) {
            wPair = p;
            wValid = false;
        }
        int st = p->kstate.load(std::memory_order_acquire);
        if (st == kKernelAdopting) return false;
        if (wValid && wSpec == w) {
            // Ez a kernel már elkészült. Ha még a helyén van, a feldolgozó szál át fogja venni. Ha már elvitte, csak
            // akkor kell újra, ha a futó példány azóta kernel nélkül maradt (needGen).
            if (st == kKernelReady) {
                wNeedGen = g;
                return done();
            }
            if (g == wNeedGen) return done();
        }
        // Az elavult, még át nem vett kernel visszavétele (ha a feldolgozó szál épp most kezdte nézni: később újra)
        if (st == kKernelReady && !p->kstate.compare_exchange_strong(st, kKernelIdle, std::memory_order_acq_rel)) return false;
        wValid = false;
        if (!p->initBuilder()) {
            asyncOn.store(false);   // nincs memória az építőnek: vissza a hívó szálán építéshez (a feldolgozó szál átvált)
            return done();
        }
        {
            DspScope scope;
            for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
                AqEq& b = p->bld[c_idx];
                b.set_mode(mode);
                b.set_sample_rate(size_t{w.sr} * w.decramp);
                b.set_actual_sample_rate(w.sr);
                b.setAllLinear(w.allLinear != 0);
                for (size_t j = 0; j < EQ_FILTERS; ++j) {
                    dspu::filter_params_t fp = w.fp[c_idx][j];
                    b.limit_params(j, &fp);
                    b.set_params(j, &fp);
                }
                b.buildDetached();   // a pufferei az átvételkor cserélődhettek: mindig teljes számolás (a vConv-ba)
            }
        }
        p->built = w;
        wSpec = w;
        wValid = true;
        wNeedGen = g;
        workerBuilds.fetch_add(1, std::memory_order_relaxed);
        p->kstate.store(kKernelReady, std::memory_order_release);
        return done();
    }

    static bool typesDiffer(const EqSpec& a, const EqSpec& b) {
        for (size_t c = 0; c < 2; ++c)
            for (size_t j = 0; j < EQ_FILTERS; ++j)
                if (a.fp[c][j].nType != b.fp[c][j].nType || a.fp[c][j].nSlope != b.fp[c][j].nSlope) return true;
        return false;
    }

    /** Valós idejű: a közzétett kernel átvétele, ha a futó szerkezethez készült (mutatócsere, foglalás és zár nélkül). */
    void tryAdopt() {
        if (!asyncRegime || !physValid) return;
        EqPair* p = active;
        if (p->kstate.load(std::memory_order_acquire) != kKernelReady) return;
        // A hibrid EQ előző átállása még tart: a kész kernel megvárja (közben a háttérszál frissebbre cserélheti)
        if (haveKernel && inTransition()) return;
        int exp = kKernelReady;
        if (!p->kstate.compare_exchange_strong(exp, kKernelAdopting, std::memory_order_acq_rel)) return;
        const EqSpec& b = p->built;
        int next = kKernelReady;   // más szerkezethez készült: marad, a háttérszál veszi vissza, amikor az új kérést látja
        if (b.sameStructure(want)) {
            next = kKernelIdle;
            if (!haveKernel) {
                for (size_t c = 0; c < 2; ++c) p->eq[c].adoptFirst(p->bld[c]);
                haveKernel = true;
                run = b;
            } else if (!(b == run) && !(run == want)) {
                // Sávállítás. (Ha a futó kernel már a kért, a közzétett pedig más, akkor az elavult: eldobjuk.)
                const bool hard = typesDiffer(run, b);
                for (size_t c = 0; c < 2; ++c) p->eq[c].adoptBands(p->bld[c], hard);
                run = b;
            }
        }
        p->kstate.store(next, std::memory_order_release);
    }

    bool inTransition() const { return ch[0].pEq->inTransition() || ch[1].pEq->inTransition(); }

    /** Tartalék út: a kernel megépítése a hívó (feldolgozó) szálon, a késleltető vonal megtartásával. */
    void buildOnCaller() {
        for (Channel& c : ch) c.pEq->buildNow();
        rtBuilds.fetch_add(2, std::memory_order_relaxed);
        haveKernel = true;
        run = want;
    }

    /** Valós idejű: a háttérszál leállt (setAsync(false)): ami függőben maradt, az a hívó szálán épül meg. */
    void leaveAsync() {
        if (physValid) {
            if (!haveKernel) {
                buildOnCaller();
            } else if (!(run == want)) {
                for (Channel& c : ch) c.pEq->forceRebuild();   // a process() építi meg, az LSP keresztúsztatásával
                run = want;
            }
        }
        asyncRegime = false;
    }

    // ---------------------------------------------------------- beállítás és feldolgozás

    void update(const ParamData& d) {
        if (fSampleRate == 0) return;
        const dspu::equalizer_mode_t eq_mode = get_eq_mode(d.eqMode);
        const bool kernelMode = isKernelMode(eq_mode);
        const bool useAsync = kernelMode && asyncOn.load(std::memory_order_relaxed);
        bool mode_changed = false;
        bool decramp_changed = false;
        const uint32_t decramp = Equalizer::decrampFactor(d.eqDecramp, fSampleRate);
        const dspu::over_mode_t over_mode = calc_oversampler_mode(eq_mode, decramp);
        if (decramp != nDecramp) {
            nDecramp = decramp;
            decramp_changed = true;
        }
        // A kernel leírása (a sávok a limit_params előtti értékkel: az építő példány ugyanúgy korlátoz)
        EqSpec& s = scratch;
        s.sr = fSampleRate;
        s.decramp = decramp;
        s.rank = static_cast<uint32_t>(active->rank);
        s.mode = static_cast<int>(eq_mode);
        s.allLinear = (eq_mode == dspu::EQM_FIR || eq_mode == dspu::EQM_FFT) && d.has(kFlagEqLinearBass) ? 1u : 0u;
        for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
            Channel& c = ch[c_idx];
            c.sOversampler.set_sample_rate(fSampleRate);
            c.sOversampler.set_mode(over_mode);
            if (c.sOversampler.modified()) {
                c.sOversampler.update_settings();
                decramp_changed = true;
            }
            if (c.pEq->mode() != eq_mode) {
                c.pEq->set_mode(eq_mode);
                mode_changed = true;
            }
            if (mode_changed || decramp_changed) settleIir();   // más szerkezet: a lánc néma pillanatban küldi
            c.pEq->set_sample_rate(fSampleRate * nDecramp);
            c.pEq->set_actual_sample_rate(fSampleRate);
            c.pEq->setAllLinear(s.allLinear != 0);

            for (size_t j = 0; j < EQ_FILTERS; ++j) {
                Filter& f = c.vFilters[j];
                f.sOldFP = f.sFP;
                dspu::filter_params_t* fp = &f.sFP;
                dspu::filter_params_t* op = &f.sOldFP;
                band_params_channel(d, static_cast<int>(c_idx), j, fp);
                s.fp[c_idx][j] = *fp;
                c.pEq->limit_params(j, fp);
                const bool type_changed = (fp->nType != op->nType) || (fp->nSlope != op->nSlope);
                const bool param_changed = (fp->fGain != op->fGain) || (fp->fFreq != op->fFreq) ||
                                           (fp->fFreq2 != op->fFreq2) || (fp->fQuality != op->fQuality);
                if (type_changed || param_changed || decramp_changed) {
                    c.pEq->set_params(j, fp);
                    if (type_changed) mode_changed = true;
                }
            }
        }

        if (useAsync) {
            // Háttérszálas út: itt nem épül kernel. Sávállításnál a régi kernel szól tovább, amíg az új meg nem érkezik;
            // szerkezetváltásnál (mód, decramp, ráta, rang) a késleltető vonal üresen indul, és a kernel az első
            // kerethatárig ráér (process()).
            const bool structChanged = !physValid || !s.sameStructure(want);
            size_t lat = 0;
            for (Channel& c : ch) {
                if (structChanged) c.pEq->restartEmpty();
                else c.pEq->markClean();
                lat = std::max(lat, c.sOversampler.latency() +
                                        eqLatencyBase(kernelLatency(eq_mode, active->rank), c.sOversampler.get_oversampling()));
            }
            if (structChanged) {
                physValid = true;
                haveKernel = false;
                needGen.fetch_add(1, std::memory_order_release);
            }
            asyncRegime = true;
            want = s;
            publishWant(s, true);
            latency = lat;
            tryAdopt();   // ha a kernel már kész (pl. leállított feldolgozásnál a hívó építtette meg)
            return;
        }

        // A hívó szálán építő út (háttérszál nélkül, és IIR módban mindig).
        // Szerkezetváltásnál (mód, decramp, ráta, rang) a késleltető vonal üresen indul, ezért az új kernel közvetlenül
        // lép életbe, ahogy a háttérszálas úton is: nincs miből átúsztatni (a régi kernel más rátára készült, a most
        // átvett rangú példányé pedig üres).
        bool direct = mode_changed || (kernelMode && (!physValid || !s.sameStructure(want)));
        if (asyncRegime && kernelMode && physValid) {
            // A háttérszálas útról vissza (leállt a háttérszál): ami ott függőben maradt, itt épül meg
            if (!haveKernel) {
                for (Channel& c : ch) c.pEq->forceRebuild();
                direct = true;
            } else if (!(run == s)) {
                for (Channel& c : ch) c.pEq->forceRebuild();
            }
        }
        asyncRegime = false;
        size_t lat = 0;
        for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
            Channel& c = ch[c_idx];
            const size_t ovs_lat = c.sOversampler.latency();
            if (c.pEq->kernelDirty()) rtBuilds.fetch_add(1, std::memory_order_relaxed);
            // Módváltáskor az új FIR/FFT kernel közvetlenül lép életbe (get_latency() itt építi fel).
            // Simítással az LSP az első blokkban még a régi kernellel számolna és abból úsztatna át, de SPM után
            // ott nem FIR kernel van (hanem SPM magnitúdó) -> kattanás. A váltást a lánc úgyis le-fel úsztatja.
            if (direct) c.pEq->set_smooth(false);
            const size_t eq_lat = c.pEq->get_latency();
            if (direct) c.pEq->set_smooth(true);
            lat = std::max(lat, ovs_lat + eqLatencyBase(eq_lat, c.sOversampler.get_oversampling()));
        }
        latency = lat;
        physValid = kernelMode;
        haveKernel = kernelMode;
        if (kernelMode) run = s;
        want = s;
        publishWant(s, false);
    }

    /** IIR: a legutóbbi sávok azonnal élnek, a szűrők memóriája marad (néma pillanatban, és mód- vagy rátaváltáskor). */
    void settleIir() {
        iirLive = false;
        iirFade = 0;
        for (Channel& c : ch) {
            c.pEq->holdIir(false);
            if (c.pEq->mode() == dspu::EQM_IIR) c.pEq->aqReconfigure();
        }
    }

    /**
     * IIR, szóló hang közben: ha új beállítás vár, és nincs átúsztatás folyamatban, most lép életbe, és a két szűrősor kimenete
     * között átúsztatás indul. Átúsztatás közben az újabb beállítás megvárja a végét. Az eredmény a hívások méretétől független.
     */
    void stepIir() {
        AqEq &l = *ch[0].pEq, &r = *ch[1].pEq;
        if (!iirLive) {
            iirLive = true;
            l.aqReconfigure();
            r.aqReconfigure();
            l.holdIir(true);
            r.holdIir(true);
            return;
        }
        if (iirFade > 0 || !(l.iirStale() || r.iirStale())) return;
        const bool cl = l.changeIir(), cr = r.changeIir();
        if ((cl || cr) && l.doubleOk() && r.doubleOk()) iirFade = glideSamples(fSampleRate);
    }

    /** Egy blokk mindkét csatornán, a vOutBuffer-ekbe. */
    void process_block(const float* inL, const float* inR, size_t samples) {
        const bool iir = ch[0].pEq->mode() == dspu::EQM_IIR;
        for (size_t offset = 0; offset < samples;) {
            size_t count = samples - offset;
            if (iir) {
                stepIir();
                if (iirFade > 0) count = std::min<size_t>(count, iirFade);
            }
            process_filters(inL, inR, offset, count);
            if (iirFade > 0) iirFade -= static_cast<uint32_t>(count);
            offset += count;
        }
    }

    /** A szűrők az [offset, offset + samples) mintákon, a decramp túlmintavételezésével együtt. */
    void process_filters(const float* inL, const float* inR, size_t offset, size_t samples) {
        Channel &l = ch[0], &r = ch[1];
        const size_t oversampling = l.sOversampler.get_oversampling();   // a két csatornáé azonos (update())
        if (oversampling <= 1) {
            filterStep(&l.vOutBuffer[offset], &r.vOutBuffer[offset], &inL[offset], &inR[offset], samples, 0, 1);
            return;
        }
        const size_t ovs_count = EQ_BUFFER_SIZE / oversampling;
        for (size_t j = 0; j < samples;) {
            const size_t to_do = std::min(samples - j, ovs_count);
            l.sOversampler.upsample(vBuffer[0], &inL[offset + j], to_do);
            r.sOversampler.upsample(vBuffer[1], &inR[offset + j], to_do);
            filterStep(vBuffer[0], vBuffer[1], vBuffer[0], vBuffer[1], to_do * oversampling, j, oversampling);
            l.sOversampler.downsample(&l.vOutBuffer[offset + j], vBuffer[0], to_do);
            r.sOversampler.downsample(&r.vOutBuffer[offset + j], vBuffer[1], to_do);
            j += to_do;
        }
    }

    /** A két csatorna szűrői; IIR-átúsztatás közben a régi szűrősorral együtt. `at`: a szakasz eleje az eredeti rátán. */
    void filterStep(float* outL, float* outR, const float* inL, const float* inR, size_t n, size_t at, size_t oversampling) {
        AqEq &l = *ch[0].pEq, &r = *ch[1].pEq;
        if (iirFade > 0) AqEq::processStereoOld(l, r, vFadeBuf[0], vFadeBuf[1], inL, inR, n, iirPath);
        AqEq::processStereo(l, r, outL, outR, inL, inR, n, iirPath);
        if (iirFade == 0) return;
        const uint32_t len = glideSamples(fSampleRate);
        const double step = 1.0 / static_cast<double>(size_t{len} * oversampling);
        const size_t from = (len - iirFade + at) * oversampling;
        for (size_t i = 0; i < n; ++i) {
            const float w = static_cast<float>(glideShape(static_cast<double>(from + i) * step));
            outL[i] = vFadeBuf[0][i] + w * (outL[i] - vFadeBuf[0][i]);
            outR[i] = vFadeBuf[1][i] + w * (outR[i] - vFadeBuf[1][i]);
        }
    }

    void process(float* L, float* R, size_t samples) {
        if (asyncRegime) {
            if (!asyncOn.load(std::memory_order_relaxed)) {
                leaveAsync();
            } else if (physValid && !haveKernel) {
                // Szerkezetváltás után, kernel nélkül: az első kerethatárig a dspu::Equalizer csak gyűjti a bemenetet
                // (a kimenete az üres késleltető vonal). Ha ez a blokk átlépné a határt, most kell a kernel: ha a
                // háttérszál addig sem készült el vele, a tartalék út építi meg, itt.
                const size_t room = std::min(ch[0].pEq->graceRoom(), ch[1].pEq->graceRoom());
                if (samples * ch[0].sOversampler.get_oversampling() > room) {
                    tryAdopt();
                    if (!haveKernel) buildOnCaller();
                }
            }
        }
        for (Channel& c : ch)
            if (c.pEq->kernelDirty()) rtBuilds.fetch_add(1, std::memory_order_relaxed);   // a process() itt építene

        for (size_t offset = 0; offset < samples;) {
            const size_t to_process = std::min(samples - offset, EQ_BUFFER_SIZE);
            process_block(L + offset, R + offset, to_process);
            std::memcpy(L + offset, ch[0].vOutBuffer, to_process * sizeof(float));
            std::memcpy(R + offset, ch[1].vOutBuffer, to_process * sizeof(float));
            offset += to_process;
        }
        guard(L, R, samples);
    }

    /**
     * Biztonsági őr (valós idejű: foglalás, zár, naplózás nélkül). Ha a blokkban NaN vagy végtelen minta van (sérült
     * bemenet, float-túlcsordulás), a blokk mindkét csatornája csend lesz, és az EQ állapota (a szűrők memóriája, a
     * FIR / FFT / SPM pufferek) nullázódik, hogy a hiba ne maradjon benne. A véges, akár nagyon nagy minta érintetlenül
     * megy tovább: a sávok (±36 dB, Q 100-ig) és az előerősítés (±36 dB) együtt ép jellel is +60 dB fölé vihetik a
     * kimenetet, azt a lánc limitere kezeli. A guardTrips() számolja; a naplózás a hívó dolga, nem valós idejű szálon.
     */
    void guard(float* L, float* R, size_t samples) {
        if (allFinite(L, samples) && allFinite(R, samples)) return;
        std::memset(L, 0, samples * sizeof(float));
        std::memset(R, 0, samples * sizeof(float));
        for (Channel& c : ch) c.pEq->reset();
        iirFade = 0;
        guardTrips.fetch_add(1, std::memory_order_relaxed);
    }

    static bool allFinite(const float* x, size_t n) {
        // Bitvizsgálat (a kitevő csupa 1: végtelen vagy NaN); fordítói kapcsolótól (fast-math) függetlenül működik
        uint32_t bad = 0;
        for (size_t i = 0; i < n; ++i) {
            uint32_t u;
            std::memcpy(&u, &x[i], sizeof u);
            bad |= static_cast<uint32_t>((u & 0x7f800000u) == 0x7f800000u);
        }
        return bad == 0;
    }
};

Equalizer::Equalizer() : p_(std::make_unique<Impl>()) {}
Equalizer::~Equalizer() = default;

bool Equalizer::prepare(uint32_t sr) { return p_->prepare(rankFor(sr, p_->rankBase.load())); }
void Equalizer::setSampleRate(uint32_t sr) {
    p_->settleIir();
    p_->fSampleRate = sr;
    for (auto& c : p_->ch) c.sOversampler.set_sample_rate(sr);
    p_->adoptSpare(rankFor(sr, p_->rankBase.load()));
}
size_t Equalizer::firRank() const { return p_->active->rank; }
void Equalizer::setRankBase(int32_t base) { p_->rankBase.store(base <= 0 ? 0 : base); }
int32_t Equalizer::rankBase() const { return p_->rankBase.load(); }
size_t Equalizer::wantedRank() const {
    return rankFor(p_->fSampleRate ? p_->fSampleRate : 48000u, p_->rankBase.load());
}
bool Equalizer::spareReady() const {
    // Mint az adoptSpare: a `swapping` alatt olvas, így egy párhuzamos prepare() nem szabadítja fel közben a tartalékot
    if (p_->retired.load() != nullptr) return false;
    const size_t want = wantedRank();
    p_->swapping.store(true);
    const auto* s = p_->spare.load();
    const bool ok = s && s->rank == want;
    p_->swapping.store(false);
    return ok;
}
bool Equalizer::adoptWantedRank() {
    const size_t before = p_->active->rank;
    p_->adoptSpare(wantedRank());
    return p_->active->rank != before;
}
void Equalizer::update(const ParamData& d) { p_->update(d); }

void Equalizer::setAsync(bool on) { p_->asyncOn.store(on); }
bool Equalizer::async() const { return p_->asyncOn.load(); }
bool Equalizer::serviceWorker() { return p_->serviceWorker(); }
bool Equalizer::workerIdle() const {
    if (!p_->asyncOn.load()) return true;
    const uint32_t q = p_->wantSeq.load();
    return (q & 1u) == 0 && q == p_->wSeenSeq.load() && p_->needGen.load() == p_->wSeenGen.load();
}
void Equalizer::pollKernel() { p_->tryAdopt(); }
bool Equalizer::kernelCurrent() const {
    return !p_->asyncRegime || (p_->haveKernel && p_->run == p_->want && !p_->inTransition());
}
uint64_t Equalizer::rtKernelBuilds() const { return p_->rtBuilds.load(); }
uint64_t Equalizer::workerKernelBuilds() const { return p_->workerBuilds.load(); }
uint64_t Equalizer::guardTrips() const { return p_->guardTrips.load(std::memory_order_relaxed); }
bool Equalizer::doublePathActive() const {
    for (const auto& c : p_->ch)
        if (c.pEq->mode() != dspu::EQM_IIR || !c.pEq->doubleOk()) return false;
    return true;
}

void Equalizer::setIirPathForTest(int path) { p_->iirPath = static_cast<eqdbl::Path>(path); }

void Equalizer::lspReferenceIir(const ParamData& d, uint32_t sampleRate, float* buf, size_t n, int channel) {
    initDsp();
    DspScope scope;
    dspu::Equalizer eq;
    eq.init(EQ_FILTERS, 0);
    eq.set_mode(dspu::EQM_IIR);
    eq.set_sample_rate(sampleRate);
    eq.set_actual_sample_rate(sampleRate);
    for (size_t j = 0; j < EQ_FILTERS; ++j) {
        dspu::filter_params_t fp{};
        band_params_channel(d, channel, j, &fp);
        eq.limit_params(j, &fp);
        eq.set_params(j, &fp);
    }
    for (size_t o = 0; o < n; o += EQ_BUFFER_SIZE) eq.process(buf + o, buf + o, std::min(n - o, EQ_BUFFER_SIZE));
}

void Equalizer::doubleSequentialIir(const ParamData& d, uint32_t sampleRate, float* buf, size_t n, int channel) {
    initDsp();
    DspScope scope;
    std::unique_ptr<AqEq> eq(new AqEq());
    eq->init(EQ_FILTERS, 0);
    eq->set_mode(dspu::EQM_IIR);
    eq->set_sample_rate(sampleRate);
    eq->set_actual_sample_rate(sampleRate);
    for (size_t j = 0; j < EQ_FILTERS; ++j) {
        dspu::filter_params_t fp{};
        band_params_channel(d, channel, j, &fp);
        eq->limit_params(j, &fp);
        eq->set_params(j, &fp);
    }
    for (size_t o = 0; o < n; o += EQ_BUFFER_SIZE) eq->processDoubleSequential(buf + o, buf + o, std::min(n - o, EQ_BUFFER_SIZE));
}

void Equalizer::process(float* L, float* R, size_t n) {
    p_->process(L, R, n);
    // A FIR/FFT/SPM átkonfigurálás a feldolgozáskor történik; a késleltetés utána érvényes
    size_t lat = 0;
    for (auto& c : p_->ch)
        lat = std::max(lat, c.sOversampler.latency() + eqLatencyBase(c.pEq->get_latency(), c.sOversampler.get_oversampling()));
    p_->latency = lat;
}
size_t Equalizer::latency() const { return p_->latency; }
void Equalizer::settle() { p_->settleIir(); }
void Equalizer::reset() {
    p_->settleIir();
    for (auto& c : p_->ch) c.pEq->reset();
}

void Equalizer::response(const ParamData& d, uint32_t sampleRate, const float* freqs, size_t count, float* magDb,
                         float* phaseDeg, size_t* latencySamples, int channel) {
    initDsp();
    const std::unique_ptr<AqEq> eqp(new AqEq());   // nagy példány: ne a hívó szál vermén legyen
    AqEq& eq = *eqp;
    eq.init(EQ_FILTERS, 0);
    const uint32_t decramp = decrampFactor(d.eqDecramp, sampleRate);
    eq.set_mode(dspu::EQM_IIR);
    eq.set_sample_rate(sampleRate * decramp);
    eq.set_actual_sample_rate(sampleRate);
    eq.setAllLinear(d.has(kFlagEqLinearBass));
    for (size_t j = 0; j < EQ_FILTERS; ++j) {
        dspu::filter_params_t fp{};
        band_params_channel(d, channel, j, &fp);
        eq.limit_params(j, &fp);
        eq.set_params(j, &fp);
    }
    std::vector<float> re(count), im(count);
    eq.aqReconfigure();   // a sávok felépítése
    eq.exactChart(freqs, count, re.data(), im.data());
    for (size_t i = 0; i < count; ++i) {
        const float m = std::hypot(re[i], im[i]);
        magDb[i] = 20.0f * std::log10(std::max(m, 1e-6f));
        phaseDeg[i] = std::atan2(im[i], re[i]) * 57.29577951f;
    }
    if (const dspu::equalizer_mode_t mode = get_eq_mode(d.eqMode); isKernelMode(mode) && sampleRate > 0) {
        // Lineáris fázisú mód: ami ténylegesen szól, az élő út kernelhosszával
        KernelShape k;
        k.mode = mode;
        k.rate = double(sampleRate) * (mode == dspu::EQM_FIR ? decramp : 1u);
        k.n = size_t{1} << firRankFor(sampleRate);
        eq.hybridResponse(k, sampleRate, freqs, count, magDb, phaseDeg);
    }
    if (latencySamples) {
        // A feldolgozás késleltetése ugyanígy beállított példányon (EQ mód + decramp túlmintavételezés)
        // (a mintavételhez tartozó FIR-ranggal: prepare + setSampleRate; ez a függvény nem valós idejű)
        Equalizer probe;
        probe.prepare(sampleRate);
        probe.setSampleRate(sampleRate);
        probe.update(d);
        float l[16] = {}, r[16] = {};
        probe.process(l, r, 16);
        *latencySamples = probe.latency();
    }
}

// ============================================================ Limiter (limiter_stereo)
namespace {

constexpr size_t LIMIT_BUFSIZE = 8192;
constexpr size_t LIMIT_BUFMULTIPLE = 16;
constexpr size_t MAX_SAMPLE_RATE = 384000;      // lsp-plugin-fw
constexpr size_t OVERSAMPLING_MAX = 8;          // meta::limiter_metadata
constexpr float LOOKAHEAD_MAX = 20.0f;

enum { OVS_NONE,
       OVS_HALF_2X16BIT, OVS_HALF_2X24BIT, OVS_HALF_3X16BIT, OVS_HALF_3X24BIT, OVS_HALF_4X16BIT, OVS_HALF_4X24BIT,
       OVS_HALF_6X16BIT, OVS_HALF_6X24BIT, OVS_HALF_8X16BIT, OVS_HALF_8X24BIT,
       OVS_FULL_2X16BIT, OVS_FULL_2X24BIT, OVS_FULL_3X16BIT, OVS_FULL_3X24BIT, OVS_FULL_4X16BIT, OVS_FULL_4X24BIT,
       OVS_FULL_6X16BIT, OVS_FULL_6X24BIT, OVS_FULL_8X16BIT, OVS_FULL_8X24BIT,
       OVS_TRUE_PEAK_16BIT, OVS_TRUE_PEAK_24BIT };

struct true_peak_mode_t {
    uint32_t frequency;
    dspu::over_mode_t modes[2];
};
const true_peak_mode_t true_peak_modes[] = {
    { 0,      { dspu::OM_LANCZOS_8X16BIT, dspu::OM_LANCZOS_8X24BIT } },
    { 22050,  { dspu::OM_LANCZOS_8X16BIT, dspu::OM_LANCZOS_8X24BIT } },
    { 29400,  { dspu::OM_LANCZOS_6X16BIT, dspu::OM_LANCZOS_6X24BIT } },
    { 44100,  { dspu::OM_LANCZOS_4X16BIT, dspu::OM_LANCZOS_4X24BIT } },
    { 58800,  { dspu::OM_LANCZOS_3X16BIT, dspu::OM_LANCZOS_3X24BIT } },
    { 88200,  { dspu::OM_LANCZOS_2X16BIT, dspu::OM_LANCZOS_2X24BIT } },
    { 176400, { dspu::OM_NONE, dspu::OM_NONE } },
};

dspu::over_mode_t get_oversampling_mode(size_t mode, uint32_t srate) {
#define L_KEY(x) case OVS_HALF_##x: case OVS_FULL_##x: return dspu::OM_LANCZOS_##x;
    switch (mode) {
        L_KEY(2X16BIT) L_KEY(2X24BIT) L_KEY(3X16BIT) L_KEY(3X24BIT) L_KEY(4X16BIT)
        L_KEY(4X24BIT) L_KEY(6X16BIT) L_KEY(6X24BIT) L_KEY(8X16BIT) L_KEY(8X24BIT)
        case OVS_TRUE_PEAK_16BIT:
        case OVS_TRUE_PEAK_24BIT: {
            const size_t index = (mode == OVS_TRUE_PEAK_24BIT) ? 1 : 0;
            size_t best = 0;
            for (size_t i = 1; i < sizeof(true_peak_modes) / sizeof(true_peak_mode_t); ++i)
                if (true_peak_modes[i].frequency <= srate) best = i;
            return true_peak_modes[best].modes[index];
        }
        case OVS_NONE:
        default:
            return dspu::OM_NONE;
    }
#undef L_KEY
}

bool get_filtering(size_t mode) { return (mode >= OVS_FULL_2X16BIT) && (mode <= OVS_FULL_8X24BIT); }

dspu::limiter_mode_t get_limiter_mode(size_t mode) {
    switch (mode) {
        case 0: return dspu::LM_HERM_THIN;
        case 1: return dspu::LM_HERM_WIDE;
        case 2: return dspu::LM_HERM_TAIL;
        case 3: return dspu::LM_HERM_DUCK;
        case 4: return dspu::LM_EXP_THIN;
        case 5: return dspu::LM_EXP_WIDE;
        case 6: return dspu::LM_EXP_TAIL;
        case 7: return dspu::LM_EXP_DUCK;
        case 8: return dspu::LM_LINE_THIN;
        case 9: return dspu::LM_LINE_WIDE;
        case 10: return dspu::LM_LINE_TAIL;
        case 11: return dspu::LM_LINE_DUCK;
        default: break;
    }
    return dspu::LM_HERM_THIN;
}

size_t get_dithering(size_t mode) {
    static const size_t bits[] = { 0, 7, 8, 11, 12, 15, 16, 23, 24 };
    return mode < sizeof(bits) / sizeof(bits[0]) ? bits[mode] : 0;
}

} // namespace

/**
 * Szóló hang közben az LSP limiter új beállítása egy másik példányban lép életbe, amely az előző erősítésmenetéből indul
 * (continueFrom). A változása az előretekintés idejével később ér a kimenetre, ezért addig csak bemelegszik; utána a kimenet
 * kGlideMs alatt átúszik rá. Mindkettő a saját küszöbe alatt tartja a
 * csúcsokat, a kettő súlyozott átlaga ezért a nagyobb küszöb alatt marad.
 *
 * FIGYELEM: az LSP védett tagjaira támaszkodik (lsp-dsp-units 1.0.38, dynamics/Limiter.cpp): az erősítésmenet a vGainBuf-ban
 * van, a feldolgozás helye nHead + nMaxLookahead, a már kiszámolt erősítés legfeljebb a lecsengés hosszával (2 · előretekintés)
 * nyúlik elé. Az LSP frissítésekor ezt újra ellenőrizni kell.
 */
class AqLimiter : public dspu::Limiter {
public:
    /** newLook: az új beállítás előretekintése mintában. Ez a példány korábbi menetét felülírja. */
    void continueFrom(const AqLimiter& o, size_t newLook) {
        const size_t maxLook = std::max({ newLook, nLookahead, o.nLookahead });
        const size_t back = std::min(maxLook + 16, nMaxLookahead), ahead = std::min(2 * maxLook + 32, 3 * nMaxLookahead);
        std::memcpy(&vGainBuf[nHead + nMaxLookahead - back], &o.vGainBuf[o.nHead + nMaxLookahead - back], (back + ahead) * sizeof(float));
        sALR.fEnvelope = o.sALR.fEnvelope;
        fThreshold = o.fThreshold;
        fReqThreshold = o.fReqThreshold;
        nUpdate |= UP_ALR | UP_OTHER;   // a küszöb átvétele miatt a görbéket újra kell számolni
    }
};

/** Késleltető vonal, amelyből egyszerre több késleltetés is olvasható. */
class TapDelay {
public:
    void init(size_t n) { buf_.assign(n, 0.0f); }   // nem valós idejű
    void clear() { std::fill(buf_.begin(), buf_.end(), 0.0f); }
    void write(const float* x, size_t n) {
        const size_t a = std::min(n, buf_.size() - head_);
        std::memcpy(&buf_[head_], x, a * sizeof(float));
        std::memcpy(buf_.data(), x + a, (n - a) * sizeof(float));
        head_ = (head_ + n) % buf_.size();
    }
    /** A legutóbb beírt n minta, `delay` mintával késleltetve (n + delay legfeljebb a méret). */
    void read(float* y, size_t delay, size_t n) const {
        const size_t from = (head_ + 2 * buf_.size() - n - delay) % buf_.size(), a = std::min(n, buf_.size() - from);
        std::memcpy(y, &buf_[from], a * sizeof(float));
        std::memcpy(y + a, buf_.data(), (n - a) * sizeof(float));
    }

private:
    std::vector<float> buf_;
    size_t head_ = 0;
};

struct Limiter::Impl {
    /** Ami szóló hang közben átúsztatva válthat. */
    struct Setting {
        float thresh = 1.0f, look = 5.0f, attack = 5.0f, release = 5.0f, knee = 1.0f, kneeSmooth = 1.0f, alrAttack = 5.0f, alrRelease = 50.0f, link = 1.0f;
        bool alr = false, boost = false;
        int32_t mode = 0;
        bool operator==(const Setting&) const = default;
    };
    struct Channel {
        dspu::Oversampler sOver;
        dspu::Oversampler sScOver;
        AqLimiter sLimit[2];       // a futó (cur) és átmenet közben az új beállítású
        TapDelay sDataDelay;
        float vDataBuf[LIMIT_BUFSIZE];
        float vNextBuf[LIMIT_BUFSIZE];       // átmenet közben: a jel az új előretekintéssel
        float vGainBuf[2][LIMIT_BUFSIZE];
        float vOutBuf[LIMIT_BUFSIZE];
    };
    static constexpr size_t kDryChunk = 256;

    Channel ch[2];
    dspu::Dither sDither;
    uint32_t fSampleRate = 0;
    Glide inGain, outGain; // EasyEffects bemeneti / kimeneti erősítés
    size_t latency = 0;
    Setting want, now, next;   // a kért, a futó, és átmenet közben az új példányé
    size_t wantOvs = 0;        // a túlmintavételezés módja (a váltása azonnali: a lánc néma pillanatban küldi)
    int cur = 0;
    uint32_t fadeLen = 960, fadeLeft = 0;   // az átmenetből hátralévő minták; fadeLen fölött az új példány még bemelegszik
    bool live = false;         // szólt-e az indulás vagy a legutóbbi settle() óta
    // Be- és kikapcsolás szóló hang közben: 0 = a bemenet szól (±1,0-ra vágva), 1 = a limiter
    Glide mix{ 1.0f };
    size_t warm = 0;           // bekapcsoláskor ennyi minta alatt telik meg a késleltető vonal; addig a bemenet szól
    float dry[2][kDryChunk] = {};

    Impl() {
        initDsp();
        const float lk_latency = int(dspu::samples_to_millis(MAX_SAMPLE_RATE, OVERSAMPLING_MAX)) + LOOKAHEAD_MAX + 1.0f;
        for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
            Channel& c = ch[c_idx];
            c.sOver.init();
            c.sScOver.init();
            for (AqLimiter& l : c.sLimit) l.init(MAX_SAMPLE_RATE * OVERSAMPLING_MAX, lk_latency);
            c.sDataDelay.init(dspu::millis_to_samples(MAX_SAMPLE_RATE * OVERSAMPLING_MAX, lk_latency) + LIMIT_BUFSIZE + 1);
            std::memset(c.vDataBuf, 0, sizeof(c.vDataBuf));
            std::memset(c.vNextBuf, 0, sizeof(c.vNextBuf));
            std::memset(c.vGainBuf, 0, sizeof(c.vGainBuf));
            std::memset(c.vOutBuf, 0, sizeof(c.vOutBuf));
        }
        sDither.init();
    }

    void update_sample_rate(uint32_t sr) {
        fSampleRate = sr;
        fadeLen = glideSamples(sr);
        fadeLeft = 0;
        live = false;
        for (Glide* g : { &inGain, &outGain, &mix }) g->setLength(fadeLen);
        for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
            Channel& c = ch[c_idx];
            c.sOver.set_sample_rate(sr);
            c.sScOver.set_sample_rate(sr);
            const size_t real_sample_rate = c.sOver.get_oversampling() * sr;
            c.sLimit[cur].set_mode(dspu::LM_HERM_THIN);
            c.sLimit[cur].set_sample_rate(real_sample_rate);
        }
    }

    size_t realRate() const { return ch[0].sOver.get_oversampling() * fSampleRate; }
    /** Az előretekintés az LSP-nek: a túlmintavételezés késleltetésével együtt. */
    float lookFor(const Setting& s) const { return s.look + dspu::samples_to_millis(fSampleRate, ch[0].sScOver.latency()); }

    /** Egy LSP-példány beállítása. */
    void configure(AqLimiter& l, const Setting& s) {
        l.set_mode(get_limiter_mode(static_cast<size_t>(s.mode)));
        l.set_sample_rate(realRate());
        l.set_lookahead(lookFor(s));
        l.set_threshold(s.thresh, !s.boost);
        l.set_attack(s.attack);
        l.set_release(s.release);
        l.set_knee(s.knee);
        l.set_alr_knee(s.kneeSmooth);
        l.set_alr(s.alr);
        l.set_alr_attack(s.alrAttack);
        l.set_alr_release(s.alrRelease);
        l.update_settings();
    }

    void update(const ParamData& d) {
        if (fSampleRate == 0) return;
        want.thresh = dspu::db_to_gain(d.limThresholdDb);      // EasyEffects: BIND_LV2_PORT_DB("th")
        want.look = d.limLookaheadMs;
        want.attack = d.limAttackMs;
        want.release = d.limReleaseMs;
        want.knee = dspu::db_to_gain(d.limAlrKneeDb);          // "knee" (dB -> lineáris)
        want.kneeSmooth = dspu::db_to_gain(d.limAlrKneeSmoothDb);
        want.alr = d.limAlr != 0;
        want.alrAttack = d.limAlrAttackMs;
        want.alrRelease = d.limAlrReleaseMs;
        want.link = d.limStereoLink * 0.01f;
        want.boost = d.limGainBoost != 0;
        want.mode = d.limMode;
        inGain.set(dbToGain(d.limInputGainDb));
        outGain.set(dbToGain(d.limOutputGainDb));
        sDither.set_bits(get_dithering(static_cast<size_t>(d.limDither)));

        const size_t ovs = static_cast<size_t>(d.limOversampling);
        const bool rebuild = ovs != wantOvs || get_oversampling_mode(ovs, fSampleRate) != ch[0].sOver.mode();
        wantOvs = ovs;
        if (rebuild || !live) settle();
        // sync_latency()
        latency = static_cast<size_t>(dspu::millis_to_samples(realRate(), lookFor(want))) / ch[0].sScOver.get_oversampling() + ch[0].sScOver.latency();
    }

    /** A legutóbbi beállítás azonnal él: néma pillanatban, vagy amíg a limiter még nem szólt. */
    void settle() {
        if (fSampleRate == 0) return;
        inGain.snap();
        outGain.snap();
        fadeLeft = 0;
        live = false;
        const dspu::over_mode_t mode = get_oversampling_mode(wantOvs, fSampleRate);
        const bool filtering = get_filtering(wantOvs);
        for (size_t c_idx = 0; c_idx < 2; ++c_idx) {
            Channel& c = ch[c_idx];
            c.sOver.set_mode(mode);
            c.sOver.set_filtering(filtering);
            if (c.sOver.modified()) c.sOver.update_settings();
            c.sScOver.set_mode(mode);
            c.sScOver.set_filtering(false);
            if (c.sScOver.modified()) c.sScOver.update_settings();
            // Cleanup the data delay if limiter's sample rate is going to change
            if (c.sLimit[cur].sample_rate() != realRate()) c.sDataDelay.clear();
            configure(c.sLimit[cur], want);
        }
        now = want;
    }

    /** Az új beállítás példánya a futó állapotából indul. */
    void beginFade() {
        const size_t look = static_cast<size_t>(dspu::millis_to_samples(realRate(), lookFor(want)));
        for (Channel& c : ch) {
            AqLimiter& n = c.sLimit[cur ^ 1];
            n.set_sample_rate(realRate());
            if (n.modified()) n.update_settings();   // új rátánál az erősítésmenete egységre töltődik
            n.continueFrom(c.sLimit[cur], look);
            configure(n, want);
        }
        next = want;
        const size_t times = ch[0].sOver.get_oversampling();
        fadeLeft = fadeLen + static_cast<uint32_t>(std::max(ch[0].sLimit[0].get_latency(), ch[0].sLimit[1].get_latency()) / times + 1);
    }

    static void link(float* cl, float* cr, float amount, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const float gl = cl[i];
            const float gr = cr[i];
            if (gl < gr) cr[i] = gr + (gl - gr) * amount;
            else cl[i] = gl + (gr - gl) * amount;
        }
    }
    /** A plugin "g_out" portja (EasyEffects: 1), Gain Boost mellett a küszöbbel osztva. */
    static float outFactor(const Setting& s) { return s.boost ? 1.0f / s.thresh : 1.0f; }

    float process(float* L, float* R, size_t samples) {
        live = true;
        float* io[2] = { L, R };
        inGain.apply(L, R, samples);

        const size_t times = ch[0].sOver.get_oversampling();
        const size_t buf_size = (LIMIT_BUFSIZE / times) & (~(LIMIT_BUFMULTIPLE - 1));
        float minGain = 1.0f;
        size_t done = 0;
        for (size_t nsamples = samples; nsamples > 0;) {
            if (fadeLeft == 0 && !(want == now)) beginFade();
            const bool fade = fadeLeft > 0;
            // Az átmenet a szakaszhatárokat nem mozdítja el: az LSP a csúcsokat szakaszonként keresi, és a szokatlan felosztás is hallatszana
            const size_t to_do = std::min(buf_size, nsamples);
            const size_t to_doxn = to_do * times;
            const bool mixing = fade && fadeLeft < fadeLen + to_do;
            for (size_t i = 0; i < 2; ++i) {
                Channel& c = ch[i];
                c.sOver.upsample(c.vDataBuf, io[i] + done, to_do);
                // Internal sidechain (fPreamp == 1)
                c.sLimit[cur].process(c.vGainBuf[cur], c.vDataBuf, to_doxn);
                if (fade) c.sLimit[cur ^ 1].process(c.vGainBuf[cur ^ 1], c.vDataBuf, to_doxn);
                c.sDataDelay.write(c.vDataBuf, to_doxn);
                c.sDataDelay.read(c.vDataBuf, c.sLimit[cur].get_latency(), to_doxn);
                if (mixing) c.sDataDelay.read(c.vNextBuf, c.sLimit[cur ^ 1].get_latency(), to_doxn);
            }
            // Perform stereo linking
            link(ch[0].vGainBuf[cur], ch[1].vGainBuf[cur], now.link, to_doxn);
            if (mixing) link(ch[0].vGainBuf[cur ^ 1], ch[1].vGainBuf[cur ^ 1], next.link, to_doxn);
            for (size_t i = 0; i < 2; ++i) {
                Channel& c = ch[i];
                dsp::fmmul_k3(c.vDataBuf, c.vGainBuf[cur], outFactor(now), to_doxn);
                minGain = std::min(minGain, dsp::min(c.vGainBuf[cur], to_doxn));
                if (mixing) {
                    dsp::fmmul_k3(c.vNextBuf, c.vGainBuf[cur ^ 1], outFactor(next), to_doxn);
                    minGain = std::min(minGain, dsp::min(c.vGainBuf[cur ^ 1], to_doxn));
                    const double step = 1.0 / static_cast<double>(size_t{fadeLen} * times);
                    const double at = (static_cast<double>(fadeLen) - static_cast<double>(fadeLeft)) * static_cast<double>(times);
                    for (size_t k = 0; k < to_doxn; ++k) {
                        const double x = std::clamp((at + static_cast<double>(k)) * step, 0.0, 1.0);
                        c.vDataBuf[k] += static_cast<float>(glideShape(x)) * (c.vNextBuf[k] - c.vDataBuf[k]);
                    }
                }
                c.sOver.downsample(c.vOutBuf, c.vDataBuf, to_do);
                sDither.process(c.vOutBuf, c.vOutBuf, to_do);
                std::memcpy(io[i] + done, c.vOutBuf, to_do * sizeof(float));
            }
            if (fade && (fadeLeft -= static_cast<uint32_t>(std::min<size_t>(to_do, fadeLeft))) == 0) {
                cur ^= 1;
                now = next;
            }
            done += to_do;
            nsamples -= to_do;
        }
        outGain.apply(L, R, samples);
        return minGain;
    }

    // ---- be- és kikapcsolás

    bool running() const { return !(mix.still() && mix.value() == 0.0f); }

    void setOn(bool on, bool snap) {
        if (snap) {
            mix.snap(on ? 1.0f : 0.0f);
            warm = 0;
            return;
        }
        if (on && !running()) {   // üres késleltető vonallal indul; amíg megtelik, a bemenet szól tovább
            settle();
            for (Channel& c : ch) c.sDataDelay.clear();
            warm = latency;
        }
        if (!on && warm > 0) {    // még a bemenet szólt
            mix.snap(0.0f);
            warm = 0;
            return;
        }
        mix.set(on ? 1.0f : 0.0f);
    }

    /** A bemenet és a limiter közti átúsztatás; a végén a jel a limiteré, illetve a (±1,0-ra vágott) bemenet. */
    float processMixed(float* L, float* R, size_t n) {
        float minGain = 1.0f;
        for (size_t off = 0; off < n;) {
            if (warm == 0 && mix.still()) {
                if (mix.value() == 1.0f) return std::min(minGain, process(L + off, R + off, n - off));
                for (size_t i = off; i < n; ++i) { L[i] = std::clamp(L[i], -1.0f, 1.0f); R[i] = std::clamp(R[i], -1.0f, 1.0f); }
                return minGain;
            }
            const size_t m = std::min({ n - off, kDryChunk, warm > 0 ? warm : kDryChunk });
            float *l = L + off, *r = R + off;
            for (size_t i = 0; i < m; ++i) { dry[0][i] = std::clamp(l[i], -1.0f, 1.0f); dry[1][i] = std::clamp(r[i], -1.0f, 1.0f); }
            const float g = process(l, r, m);
            if (warm > 0) {
                warm -= m;
                std::memcpy(l, dry[0], m * sizeof(float));
                std::memcpy(r, dry[1], m * sizeof(float));
            } else {
                minGain = std::min(minGain, g);
                for (size_t i = 0; i < m; ++i) {
                    const float w = mix.next();
                    if (w == 1.0f) continue;
                    l[i] = dry[0][i] + w * (l[i] - dry[0][i]);
                    r[i] = dry[1][i] + w * (r[i] - dry[1][i]);
                }
            }
            off += m;
        }
        return minGain;
    }
};

Limiter::Limiter() : p_(std::make_unique<Impl>()) {}
Limiter::~Limiter() = default;
void Limiter::setSampleRate(uint32_t sr) { p_->update_sample_rate(sr); }
void Limiter::update(const ParamData& d) { p_->update(d); }
void Limiter::process(float* L, float* R, size_t n) {
    const float g = p_->processMixed(L, R, n);
    grDb_.store(g < 1.0f ? -20.0f * std::log10(std::max(g, 1e-6f)) : 0.0f, std::memory_order_relaxed);
}
size_t Limiter::latency() const { return p_->latency; }
void Limiter::setOn(bool on, bool snap) { p_->setOn(on, snap); }
bool Limiter::running() const { return p_->running(); }
void Limiter::settle() { p_->settle(); }
void Limiter::reset() {
    p_->settle();
    for (auto& c : p_->ch) c.sDataDelay.clear();
}
void Limiter::clearState() {
    if (p_->fSampleRate == 0) return;
    p_->settle();
    for (auto& c : p_->ch) {
        // Az LSP-nek nincs ürítő hívása: a mintavétel oda-vissza állítása törli a túlmintavételező pufferét, illetve
        // egységre tölti a limiter erősítését (UP_SAMPLE_RATE, UP_SR); az ALR burkolóját a kikapcsolása nullázza
        for (dspu::Oversampler* o : { &c.sOver, &c.sScOver }) {
            o->set_sample_rate(p_->fSampleRate + 1);
            o->set_sample_rate(p_->fSampleRate);
            o->update_settings();
        }
        AqLimiter& l = c.sLimit[p_->cur];
        const size_t sr = l.sample_rate();
        l.set_sample_rate(sr + 1);
        l.set_sample_rate(sr);
        const bool alr = l.set_alr(false);
        l.set_alr(alr);
        l.update_settings();
        c.sDataDelay.clear();
    }
    grDb_.store(0.0f, std::memory_order_relaxed);
}
} // namespace ee_analyzer::ee
