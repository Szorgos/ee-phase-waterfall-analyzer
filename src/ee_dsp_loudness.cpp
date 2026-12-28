/**
 * @file ee_dsp_loudness.cpp
 * @brief Loudness Compensator (ISO 226 egyenlő hangosságú görbék) az LSP könyvtárral.
 *
 * Az EasyEffects Loudness moduljával megegyező motor és beállítás-leképezés:
 *   - Motor: Linux Studio Plugins (lsp-plugins-loud-comp 1.0.36, loud_comp)
 *   - Szabványok: ISO 226:2003, ISO 226:2023, Fletcher-Munson, Robinson-Dadson
 *   - Üzemmódok:
 *       0: IIR mód (Zero Latency) - Linkwitz-Riley sávok (Fastest: 16, Low: 24, Normal: 32, High: 48, Best: 64 szűrő), 0 minta késleltetés.
 *          Saját, double pontosságú szűrősorral (loudness_iir.hpp) az LSP float bankja helyett. 176,4 kHz-től helyette a
 *          2-es (FFT 512) mód fut, kb. 11 ms késleltetéssel (Loudness::effectiveMode): ott a sok szakasz CPU-igénye túl nagy.
 *       1..7: FFT mód (Linear Phase) - SpectralProcessor (256, 512, 1024, 2048, 4096, 8192, 16384 méret 48 kHz-en).
 *             A méret a mintavétellel kettőhatványokban skálázódik (rank + round(log2(sr / 48000)), 8..16 között),
 *             így a frekvenciafelbontás és a ms-ban mért késleltetés mintavételtől független. Eltérés az LSP-től és az
 *             EasyEffectstől: ott a méret mintában rögzített (48 kHz-től eltérő mintavételen más a felbontás).
 *   - Bemeneti és kimeneti erősítés (-36 .. +36 dB)
 *   - Hard-clipping védelem dinamikus küszöbbel
 *
 * A beállítás-feldolgozás és a szűrőkonfigurálás az LSP loud_comp forrásából származik
 * (src/main/plug/loud_comp.cpp 437-713 és 815-912. sorok), a plugin-keretrendszer nélkül,
 * a meglévő src/ee_dsp_lsp.cpp mintájára.
 *
 * A process() függvény valós idejű szálból hívható (nem foglal memóriát, nem vár zárra).
 * Az LSP kód LGPL-3.0-or-later (third_party/lsp/lsp-plugins-loud-comp), az Aqulify GPL-3.0.
 */
#include "ee_dsp.hpp"
#include "loudness_iir.hpp"
#include "param_glide.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include <lsp-plug.in/dsp/dsp.h>
#include <lsp-plug.in/dsp-units/units.h>
#include <lsp-plug.in/dsp-units/util/SpectralProcessor.h>
#include <lsp-plug.in/stdlib/math.h>

#include <generated/iso226/defs.h>
#include <generated/iso226/iso226-2003.h>
#include <generated/iso226/iso226-2023.h>
#include <generated/iso226/fletcher_munson.h>
#include <generated/iso226/robinson_dadson.h>

using namespace lsp;

namespace ee_analyzer::ee {

namespace {

// Átvéve: lsp-plugins-loud-comp 1.0.36, include/private/meta/loud_comp.h 32-62. sorok
namespace meta {
    static constexpr float PHONS_MIN     = -83.0f;
    static constexpr float PHONS_MAX     = 7.0f;
    static constexpr float HCRANGE_MIN   = 0.0f;
    static constexpr float HCRANGE_MAX   = 24.0f;
    static constexpr float HCRANGE_DFL   = 6.0f;
    static constexpr float FREQ_MIN      = 10.0f;
    static constexpr float FREQ_MAX      = 24000.0f;
    static constexpr size_t FFT_RANK_MIN = 8;
    static constexpr size_t FFT_RANK_MAX = 14;
    static constexpr size_t FILTER_BANDS = 64;

    // LSP loud_comp IIR közelítési fokozatok (0: Fastest, 1: Low, 2: Normal, 3: High, 4: Best)
    static constexpr size_t APPROX_FILTERS[5] = { 16, 24, 32, 48, 64 };
    static constexpr int APPROX_SLOPE[5]       = { 1, 2, 3, 4, 5 };
}

constexpr size_t NUM_CURVES = 4;
constexpr float CURVE_APPROX = 0.0005f * M_LN10;
constexpr size_t LOUD_FILTER_BANDS = meta::FILTER_BANDS; // 64 sáv
static_assert(loudiir::LoudnessIir::kMaxBands == LOUD_FILTER_BANDS);
// A legnagyobb tényleges méret: rank 16, 65536 minta (352,8-384 kHz-en a mód 6 és 7 is ennyi). A 17-es rank
// (131072) NEM használható: az LSP x86 AVX/SSE packed FFT-jének helyben futó bitfordító keverése (packed_scramble_self_*)
// uint16_t indexet használ, ezért 2^16 fölött hibás; a SpectralProcessor helyben futtatja az FFT-t. Mérés (test_dsp,
// 384 kHz, rank 17): a 30/100 Hz-es erősítés 24-27 dB-lel kisebb volt a vártnál, a keresztkorreláció 0,10.
constexpr size_t MAX_FFT_RANK = 16;
constexpr size_t MIN_FFT_RANK = meta::FFT_RANK_MIN;     // 8 -> 256 minta
constexpr size_t BIN_TABLE_SIZE = (size_t{1} << (MAX_FFT_RANK - 1)) + 1; // a MAX_FFT_RANK-es FFT bin-jei 0..N/2

static const freq_curve_t* const s_freqCurves[NUM_CURVES] = {
    &iso226_2003_curve,     // 1: ISO 226:2003
    &fletcher_munson_curve, // 2: Fletcher-Munson
    &robinson_dadson_curve, // 3: Robinson-Dadson
    &iso226_2023_curve      // 4: ISO 226:2023
};

inline const freq_curve_t* getCurve(int32_t stdIdx) {
    if (stdIdx >= 1 && stdIdx <= 4) {
        return s_freqCurves[stdIdx - 1];
    }
    return nullptr; // 0: Flat
}

inline size_t modeToRank(int32_t mode) {
    switch (mode) {
        case 1: return 8;  // 256
        case 2: return 9;  // 512
        case 3: return 10; // 1024
        case 4: return 11; // 2048
        case 5: return 12; // 4096 (EasyEffects alapérték)
        case 6: return 13; // 8192
        case 7: return 14; // 16384
        default: return 12;
    }
}

/** A mintavételhez tartozó rank-eltolás: round(log2(sr / 48000)). 44,1-48 kHz: 0; 88,2-96: +1; 352,8-384: +3. */
inline int rankShiftFor(uint32_t sr) {
    return static_cast<int>(std::lround(std::log2(static_cast<double>(sr) / 48000.0)));
}

/** A tényleges FFT-rank: a mód 48 kHz-es mérete a mintavételhez igazítva, 8..16 között. */
inline size_t effectiveRank(int32_t mode, int shift) {
    const int r = static_cast<int>(modeToRank(mode)) + shift;
    return static_cast<size_t>(std::clamp(r, static_cast<int>(MIN_FFT_RANK), static_cast<int>(MAX_FFT_RANK)));
}

} // namespace

struct Loudness::Impl {
    uint32_t sampleRate_ = 48000;
    loudiir::LoudnessIir iir_;
    dspu::SpectralProcessor proc_[2];

    // Előre lefoglalt pufferek (valós idejű szálban nincs allokáció)
    std::vector<float> freqApplyBuf_; // (2 << MAX_FFT_RANK) float
    std::vector<float> tmpBuf_;       // 2048 float
    float* vFreqApply_ = nullptr;
    float* vTmpBuf_ = nullptr;

    // Bin -> görbeindex táblák szabványonként (ISO 226:2003, Fletcher-Munson, Robinson-Dadson, ISO 226:2023), a
    // MAX_FFT_RANK-es FFT bin-jeire. Egy r rankú FFT i. bin-je a táblában az (i << (MAX_FFT_RANK - r)). elem (ugyanaz
    // a frekvencia). A konstruktor és a setSampleRate számolja (nem valós idejű szál): a hangszálon nincs log.
    std::vector<uint16_t> binIdx_[NUM_CURVES];
    int rankShift_ = 0;        // round(log2(sr / 48000))
    float fftMinGain_ = 1.0f;  // a vFreqApply_ legkisebb és legnagyobb eleme (a hclip-küszöbhöz)
    float fftMaxGain_ = 1.0f;

    float vGains_[LOUD_FILTER_BANDS];
    float freqs_[LOUD_FILTER_BANDS];

    size_t nFilters_ = meta::APPROX_FILTERS[2]; // Alapértelmezett: 32 szűrő (Normal)
    int32_t wantedMode_ = 5;   // a beállított mód: 0: IIR, 1..7: FFT (alapérték: 5 = FFT 4096)
    int32_t currentMode_ = 5;  // a futó mód (effectiveMode: nagy mintavételen az IIR helyett FFT 512)
    size_t currentRank_ = 12;  // FFT rank
    int32_t currentStd_ = 1;   // Görbeszabvány (alapérték: 1 = ISO 226:2003)
    int32_t currentApprox_ = 2; // IIR fokozat (alapérték: 2 = Normal, 32 szűrő)
    float currentVolume_ = -999.0f; // Hangerőszint

    Glide inGain_, outGain_;     // húzás közben simulnak (param_glide.hpp)
    bool live_ = false;          // szólt-e az indulás vagy a legutóbbi settle() óta
    float curveMaxGain_ = 1.0f;
    bool hclip_ = false;
    float hclipRangeDb_ = 6.0f;
    float hclipLvl_ = 1.0f;
    float hclipRampLvl_ = 0.0f;   // IIR módban, szintváltás közben: a régi és az új küszöb közül a nagyobb
    std::atomic<bool> clipping_{false};
    std::atomic<uint64_t> guardTrips_{0};
    size_t latency_ = 0;

    Impl() {
        initDsp();

        freqApplyBuf_.assign(2 << MAX_FFT_RANK, 1.0f);
        tmpBuf_.assign(2048, 0.0f);
        vFreqApply_ = freqApplyBuf_.data();
        vTmpBuf_ = tmpBuf_.data();
        for (auto& t : binIdx_) t.assign(BIN_TABLE_SIZE, 0);
        rankShift_ = rankShiftFor(sampleRate_);
        buildBinTables();

        dsp::fill(vGains_, 1.0f, LOUD_FILTER_BANDS);
        dsp::fill(freqs_, 1000.0f, LOUD_FILTER_BANDS);

        for (int ch = 0; ch < 2; ++ch) {
            proc_[ch].init(MAX_FFT_RANK);
            proc_[ch].bind(processSpectrumCb, this, &proc_[ch]);
            proc_[ch].set_phase(0.5f * ch);
        }

        updateCurves(0.0f, currentStd_, wantedMode_, currentApprox_, true);
    }

    ~Impl() {
        for (int ch = 0; ch < 2; ++ch) {
            proc_[ch].unbind();
            proc_[ch].destroy();
        }
    }

    void setSampleRate(uint32_t sr) {
        sr = sr > 0 ? sr : 48000;
        if (sampleRate_ == sr) return;
        sampleRate_ = sr;
        inGain_.setLength(glideSamples(sr));
        outGain_.setLength(glideSamples(sr));
        rankShift_ = rankShiftFor(sampleRate_);
        buildBinTables();
        const float vol = (currentVolume_ < -500.0f) ? 0.0f : currentVolume_;
        currentVolume_ = -999.0f;
        updateCurves(vol, currentStd_, wantedMode_, currentApprox_, true);
    }

    /**
     * A bin -> görbeindex táblák a jelenlegi mintavételre (nem valós idejű szál). A képlet az LSP loud_comp
     * update_settings() FFT-ágáé; a frekvencia kf * i, ahol kf = sr / 2^MAX_FFT_RANK. Mivel a kettőhatvánnyal való
     * szorzás float-ban pontos, egy kisebb rankú FFT bin-jének frekvenciája bitre ugyanaz, mint a régi számításé.
     */
    void buildBinTables() {
        const float kf = static_cast<float>(sampleRate_) / static_cast<float>(size_t{1} << MAX_FFT_RANK);
        for (size_t s = 0; s < NUM_CURVES; ++s) {
            const freq_curve_t* c = s_freqCurves[s];
            const float rfmin = 1.0f / c->fmin;
            const float kdf = (c->hdots - 1) / std::log(c->fmax * rfmin);
            uint16_t* t = binIdx_[s].data();
            for (size_t i = 0; i < BIN_TABLE_SIZE; ++i) {
                const float f = kf * static_cast<float>(i);
                ssize_t idx = 0;
                if (f <= c->fmin) idx = 0;
                else if (f >= c->fmax) idx = c->hdots - 1;
                else idx = static_cast<ssize_t>(std::log(f * rfmin) * kdf);
                t[i] = static_cast<uint16_t>(idx);
            }
        }
    }

    static void processSpectrumCb(void* object, void* /*subject*/, float* buf, size_t rank) {
        auto* self = static_cast<Impl*>(object);
        self->processSpectrum(buf, rank);
    }

    void processSpectrum(float* buf, size_t rank) {
        const size_t count = 2 << rank;
        dsp::mul2(buf, vFreqApply_, count);
    }

    void updateCurves(float volume, int32_t stdIdx, int32_t wantedMode, int32_t approx, bool force) {
        wantedMode_ = wantedMode;
        const int32_t mode = Loudness::effectiveMode(wantedMode, sampleRate_);
        const size_t rank = effectiveRank(mode, rankShift_);
        const bool modeChanged = (mode != currentMode_);
        const bool stdChanged = (stdIdx != currentStd_);
        const bool approxChanged = (approx != currentApprox_);
        const bool volChanged = (std::abs(volume - currentVolume_) > 1e-4f);
        // A mintavétel váltásakor ugyanabban a módban is változhat a tényleges méret
        const bool rankChanged = (mode != 0 && rank != currentRank_);

        if (!force && !modeChanged && !stdChanged && !approxChanged && !volChanged) return;

        if (modeChanged || rankChanged) {
            for (int ch = 0; ch < 2; ++ch) {
                proc_[ch].reset();
            }
        }

        const freq_curve_t* c = getCurve(stdIdx);

        if (mode == 0) {
            // IIR mód
            const bool smooth = !force && !modeChanged && !stdChanged && !approxChanged;
            currentMode_ = mode;
            currentStd_ = stdIdx;
            currentApprox_ = approx;
            currentVolume_ = volume;
            latency_ = 0;

            updateIirCurve(c, volume, approx, smooth);
        } else {
            // FFT mód
            currentMode_ = mode;
            currentRank_ = rank;
            currentStd_ = stdIdx;
            currentApprox_ = approx;
            currentVolume_ = volume;
            latency_ = 1 << rank;

            for (int ch = 0; ch < 2; ++ch) {
                proc_[ch].set_rank(rank);
            }

            updateFftCurve(c, stdIdx, volume, rank);
        }
    }

    /** smooth: csak a hangerő változott, a szűrősor átcsúszik az új erősítésekre; különben üres memóriával indul. */
    void updateIirCurve(const freq_curve_t* c, float volume, int32_t approx, bool smooth) {
        approx = std::clamp(approx, 0, 4);
        nFilters_ = meta::APPROX_FILTERS[approx];
        const int slope = meta::APPROX_SLOPE[approx];
        if (c != nullptr) {
            const float rfmin = 1.0f / c->fmin;
            const float df = std::log(c->fmax * rfmin);
            const float kf = df / (nFilters_ - 1);

            for (size_t i = 0; i < nFilters_; ++i) {
                freqs_[i] = c->fmin * std::exp((static_cast<float>(i) + 0.5f) * kf);
            }

            const float vol = std::clamp(volume - meta::PHONS_MIN, c->amin, c->amax) - c->amin;
            const float range = c->amax - c->amin;
            const float step = range / (c->curves - 1);
            ssize_t nc = static_cast<ssize_t>(vol / step);
            if (nc >= static_cast<ssize_t>(c->curves - 1)) nc = c->curves - 2;
            const float k2 = CURVE_APPROX * (vol / step - static_cast<float>(nc));
            const float k1 = CURVE_APPROX - k2;

            const int16_t* a = c->data[nc];
            const int16_t* b = c->data[nc + 1];
            const float kdf = (c->hdots - 1) / df;

            for (size_t i = 0; i < nFilters_; ++i) {
                const float f = c->fmin * std::exp(static_cast<float>(i) * kf);
                ssize_t idx = 0;
                if (f <= c->fmin) idx = 0;
                else if (f >= c->fmax) idx = c->hdots - 1;
                else idx = static_cast<ssize_t>(std::log(f * rfmin) * kdf);

                vGains_[i] = std::exp(a[idx] * k1 + b[idx] * k2);
            }
        } else {
            // Flat mód (c == nullptr): tiszta frekvenciafüggetlen szint
            const float df = std::log(meta::FREQ_MAX / meta::FREQ_MIN);
            const float kf = df / (nFilters_ - 1);
            for (size_t i = 0; i < nFilters_; ++i) {
                freqs_[i] = meta::FREQ_MIN * std::exp((static_cast<float>(i) + 0.5f) * kf);
            }
            const float vol = dspu::db_to_gain(volume);
            dsp::fill(vGains_, vol, nFilters_);
        }

        curveMaxGain_ = dsp::max(vGains_, nFilters_);

        iir_.set(freqs_, vGains_, nFilters_, slope, sampleRate_, smooth);
    }

    /**
     * Az FFT-szorzó a hangerőhöz (valós idejű szálból is hívódik): a görbe exp-táblája (hdots elem) és bin-enként egy
     * kikeresés az előre számolt bin -> görbeindex táblából. Közben a legkisebb és legnagyobb erősítés is megvan (a
     * hclip-küszöbhöz), így nem kell utána a teljes (2 << rank) puffert végigolvasni.
     */
    void updateFftCurve(const freq_curve_t* c, int32_t stdIdx, float volume, size_t rank) {
        const size_t fft_size = 1 << rank;
        const size_t fft_csize = (fft_size >> 1) + 1;

        if (c != nullptr) {
            const float vol = std::clamp(volume - meta::PHONS_MIN, c->amin, c->amax) - c->amin;
            const float range = c->amax - c->amin;
            const float step = range / (c->curves - 1);
            ssize_t nc = static_cast<ssize_t>(vol / step);
            if (nc >= static_cast<ssize_t>(c->curves - 1)) nc = c->curves - 2;
            const float k2 = CURVE_APPROX * (vol / step - static_cast<float>(nc));
            const float k1 = CURVE_APPROX - k2;

            const int16_t* a = c->data[nc];
            const int16_t* b = c->data[nc + 1];
            for (size_t i = 0; i < c->hdots; ++i) {
                vTmpBuf_[i] = a[i] * k1 + b[i] * k2;
            }
            dsp::exp1(vTmpBuf_, c->hdots);

            float* v = vFreqApply_;
            const uint16_t* tbl = binIdx_[stdIdx - 1].data();
            const size_t stride = size_t{1} << (MAX_FFT_RANK - rank);
            float gmin = vTmpBuf_[tbl[0]], gmax = gmin;

            for (size_t i = 0; i < fft_csize; ++i, v += 2) {
                const float gain = vTmpBuf_[tbl[i * stride]];
                v[0] = gain;
                v[1] = gain;
                gmin = std::min(gmin, gain);
                gmax = std::max(gmax, gain);
            }

            dsp::reverse2(&vFreqApply_[fft_size + 2], &vFreqApply_[2], fft_size - 2);
            curveMaxGain_ = dsp::max(vFreqApply_, fft_csize);
            fftMinGain_ = gmin;   // az exp() kimenete pozitív: ez egyezik az abs_minmax eredményével
            fftMaxGain_ = gmax;
        } else {
            // Flat mód (c == nullptr)
            const float vol = dspu::db_to_gain(volume);
            dsp::fill(vFreqApply_, vol, fft_size * 2);
            curveMaxGain_ = vol;
            fftMinGain_ = fftMaxGain_ = std::abs(vol);
        }
    }

    void update(const ParamData& d) {
        inGain_.set(dbToGain(d.loudInputDb));
        outGain_.set(dbToGain(d.loudOutputDb));
        if (!live_) settle();
        hclip_ = (d.loudHclip != 0);
        hclipRangeDb_ = d.loudHclipRangeDb;

        const float oldLvl = iir_.ramping() ? std::max(hclipLvl_, hclipRampLvl_) : hclipLvl_;
        updateCurves(d.loudVolumeDb, d.loudStd, d.loudMode, d.loudApprox, false);
        hclipRampLvl_ = oldLvl;

        if (hclip_) {
            const float range = dbToGain(hclipRangeDb_);
            if (currentMode_ == 0) {
                hclipLvl_ = range * curveMaxGain_;
            } else {
                // LSP: abs_minmax(vFreqApply, 2 << rank); az updateFftCurve ugyanezt a két értéket adja a kitöltés közben
                hclipLvl_ = range * std::sqrt(fftMinGain_ * fftMaxGain_);
            }
        } else {
            hclipLvl_ = 1.0f;
        }
    }

    /**
     * Biztonsági őr (valós idejű: foglalás, zár, naplózás nélkül), az EQ-éval azonos szabállyal: ha a blokkban NaN vagy
     * végtelen minta van, a blokk csend lesz, és a szűrők, illetve az FFT-pufferek állapota nullázódik, hogy a hiba ne
     * maradjon bennük. A véges minta érintetlen. @return true: ép a blokk
     */
    bool guard(float* L, float* R, size_t n) {
        if (allFinite(L, n) && allFinite(R, n)) return true;
        std::memset(L, 0, n * sizeof(float));
        std::memset(R, 0, n * sizeof(float));
        iir_.clearState();
        for (int ch = 0; ch < 2; ++ch) proc_[ch].reset();
        guardTrips_.fetch_add(1, std::memory_order_relaxed);
        return false;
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

    /** A be- és a kimeneti erősítés azonnal a beállított értéken. */
    void settle() {
        inGain_.snap();
        outGain_.snap();
        live_ = false;
    }

    void process(float* L, float* R, size_t n) {
        DspScope scope;
        if (n == 0) return;
        live_ = true;

        // 1. Bemeneti erősítés
        if (!inGain_.still()) {
            inGain_.apply(L, R, n);
        } else if (const float g = inGain_.value(); g != 1.0f) {
            dsp::mul_k2(L, g, n);
            dsp::mul_k2(R, g, n);
        }

        // 2. Loudness kompenzáció (IIR vagy FFT)
        float lvl = hclipLvl_;
        if (currentMode_ == 0) {
            // Szintváltás közben a jel még a régi szinten is lehet: a védelem addig ne az új, kisebb küszöbre vágjon
            if (iir_.ramping()) lvl = std::max(lvl, hclipRampLvl_);
            iir_.process(L, R, n);
        } else {
            proc_[0].process(L, L, n);
            proc_[1].process(R, R, n);
        }

        // 3. Biztonsági őr: a vágás ELŐTT, mert a vágás a NaN-t véges értékre cserélhetné, és a hiba az állapotban maradna
        if (!guard(L, R, n)) return;

        // 4. Hard-clipping védelem (az EasyEffects szerint a plugin kimenetén, a kimeneti erősítés ELŐTT)
        if (hclip_) {
            const float maxL = dsp::abs_max(L, n);
            const float maxR = dsp::abs_max(R, n);
            if (maxL > lvl || maxR > lvl) {
                clipping_.store(true, std::memory_order_relaxed);
                if (maxL > lvl) dsp::limit1(L, -lvl, lvl, n);
                if (maxR > lvl) dsp::limit1(R, -lvl, lvl, n);
            }
        }

        // 5. Kimeneti erősítés (float-túlcsordulás itt is lehet)
        if (!outGain_.still()) {
            outGain_.apply(L, R, n);
            guard(L, R, n);
        } else if (const float g = outGain_.value(); g != 1.0f) {
            dsp::mul_k2(L, g, n);
            dsp::mul_k2(R, g, n);
            guard(L, R, n);
        }
    }

    void clearClipping() {
        clipping_.store(false, std::memory_order_relaxed);
    }

    void reset() {
        settle();
        iir_.reset();
        for (int ch = 0; ch < 2; ++ch) proc_[ch].reset();
        clipping_.store(false, std::memory_order_relaxed);
    }
};

Loudness::Loudness() : p_(std::make_unique<Impl>()) {}
Loudness::~Loudness() = default;

void Loudness::setSampleRate(uint32_t sr) {
    p_->setSampleRate(sr);
}

void Loudness::update(const ParamData& d) {
    p_->update(d);
}

void Loudness::process(float* L, float* R, size_t n) {
    p_->process(L, R, n);
}

int32_t Loudness::effectiveMode(int32_t mode, uint32_t sampleRate) {
    return mode == 0 && sampleRate >= kIirRateLimit ? 2 : mode;
}

uint64_t Loudness::guardTrips() const {
    return p_->guardTrips_.load(std::memory_order_relaxed);
}

size_t Loudness::latency() const {
    return p_->latency_;
}

void Loudness::reset() {
    p_->reset();
}

void Loudness::settle() {
    p_->settle();
}

float Loudness::outputGain() const {
    return p_->curveMaxGain_;
}

bool Loudness::isClipping() const {
    return p_->clipping_.load(std::memory_order_relaxed);
}

void Loudness::clearClipping() {
    p_->clearClipping();
}

} // namespace ee_analyzer::ee
