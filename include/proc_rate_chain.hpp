#pragma once
/**
 * @file proc_rate_chain.hpp
 * @brief A DSP-lánc a feldolgozási rátán (proc_rate.hpp): „A” lánc P-n → ÷k decimátor → „B” lánc O-n.
 *
 * k = 1-nél ez pontosan a mai egyetlen AetherChain (a teljes lánc O-n, a „B” lánc nem fut). k > 1-nél:
 *  - „A” (P = O·k rátán): minden modul a limiter és a dither nélkül, a végén nincs ±1,0-s vágás;
 *  - decimátor P → O (lineáris fázis, egész késleltetés);
 *  - „B” (O rátán): limiter, kimeneti hangerő, dither (a csatornabeállítások semlegesek: azok az „A”-ban futnak).
 * A limiter így a DAC-ra menő jelet védi (a true-peak túlmintavételezése ugyanaz, mint feldolgozási ráta nélkül), a
 * decimátor nem emelheti a csúcsokat utána. A valós idejű rész nem foglal memóriát (a pufferek a prepare()-ben).
 */
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

#include "aether_chain.hpp"
#include "proc_rate.hpp"

namespace ee_analyzer {

/** Az „A” lánc beállítása: a limiter és a dither nélkül (azok a „B” láncban, O rátán futnak). */
inline ParamData procStageParams(const ParamData& d) {
    ParamData a = d;
    a.flags &= ~static_cast<uint32_t>(kFlagLimiter);
    a.ditherMode = 0;
    return a;
}

/** A „B” lánc beállítása: csak a limiter és a dither; a csatornák késleltetése, szintje, polaritása semleges. */
inline ParamData postStageParams(const ParamData& d) {
    ParamData b = d;
    uint32_t f = d.flags & (static_cast<uint32_t>(kFlagLimiter) | static_cast<uint32_t>(kFlagInitialized));
    if (d.has(kFlagOutStage) && d.ditherMode != 0) f |= kFlagOutStage;
    b.flags = f;
    for (int c = 0; c < 2; ++c) {
        b.chDelayMs[c] = 0.0f;
        b.chGainDb[c] = 0.0f;
        b.chInvert[c] = 0;
    }
    return b;
}

class ProcRateChain {
public:
    ProcRateChain() {
        main_.setSampleRate(48000);
        post_.setSampleRate(48000);
    }
    ~ProcRateChain() { stopWorker(); }
    ProcRateChain(const ProcRateChain&) = delete;
    ProcRateChain& operator=(const ProcRateChain&) = delete;

    void startWorker(std::function<void()> tick = {}) {
        main_.startWorker(std::move(tick));
        post_.startWorker();
    }
    void stopWorker() {
        main_.stopWorker();
        post_.stopWorker();
    }

    /** A következő prepare()-től érvényes arány (1, 2, 4 vagy 8; más érték: false). Nem valós idejű. */
    bool setRatio(uint32_t k) {
        if (k == 0 || k > procrate::kMaxRatio || (k & (k - 1)) != 0) return false;
        pendingRatio_.store(k, std::memory_order_relaxed);
        return true;
    }
    uint32_t pendingRatio() const { return pendingRatio_.load(std::memory_order_relaxed); }
    /** Az érvényes (a legutóbbi prepare() óta használt) arány. */
    uint32_t ratio() const { return ratio_.load(std::memory_order_relaxed); }

    /**
     * Új hangfolyam (a kimenet hívja a feldolgozás előtt): a kimenet rátája és legnagyobb blokkja. A lánc(ok)
     * mintavétele, a decimátor és a pufferek itt állnak be; a beállításokat utána az applyParamsRT újra alkalmazza.
     */
    void prepare(uint32_t outRate, size_t maxOutBlock) {
        uint32_t k = pendingRatio_.load(std::memory_order_relaxed);
        if (outRate == 0 || static_cast<uint64_t>(outRate) * k > audioopt::kMaxDspRate || !dec_.init(outRate * k, outRate)) k = 1;
        if (k == 1) dec_.init(outRate, outRate);
        outRate_ = outRate;
        ratio_.store(k, std::memory_order_relaxed);
        main_.setSampleRate(static_cast<double>(outRate) * k);
        main_.reset();
        main_.setClipOutput(k == 1);
        if (k > 1) {
            post_.setSampleRate(outRate);
            post_.reset();
        }
        dec_.reset();
        const size_t inMax = std::max<size_t>(1, maxOutBlock) * k;
        for (auto* v : { &inL_, &inR_ }) v->assign(inMax, 0.0f);
        for (auto* v : { &outL_, &outR_ }) v->assign(std::max<size_t>(1, maxOutBlock), 0.0f);
        inter_.assign(inMax * 2, 0.0f);
        applyGainToActive();
    }

    /** Új beállítás (a valós idejű szálról, foglalás nélkül). */
    void applyParamsRT(const ParamData& d) {
        transparent_.store(!AetherChain::modifiesSignal(d), std::memory_order_relaxed);
        if (ratio_.load(std::memory_order_relaxed) == 1) {
            main_.applyParamsRT(d);
            return;
        }
        main_.applyParamsRT(procStageParams(d));
        post_.setDitherForce(true);   // az átalakítás miatt a jel mindig módosul
        post_.applyParamsRT(postStageParams(d));
    }

    /**
     * Síkbeli feldolgozás. k = 1: helyben (in = out, nIn keret). k > 1: inL / inR nIn = k·n keret P rátán (a puffer
     * tartalma felülíródik) → outL / outR n keret O rátán.
     */
    void process(float* inL, float* inR, size_t nIn, float* outL, float* outR) {
        const uint32_t k = ratio_.load(std::memory_order_relaxed);
        if (k == 1) {
            main_.process(inL, inR, nIn);
            if (outL != inL) std::copy(inL, inL + nIn, outL);
            if (outR != inR) std::copy(inR, inR + nIn, outR);
            return;
        }
        const size_t n = nIn / k;
        // A konvolver kvantuma állandó maradjon: egy hívás, vagy k egyenlő darab (n keret)
        if (nIn <= AetherChain::kChunk) {
            main_.process(inL, inR, nIn);
        } else {
            for (uint32_t p = 0; p < k; ++p) main_.process(inL + p * n, inR + p * n, n);
        }
        dec_.process(inL, inR, n * k, outL, outR);
        post_.process(outL, outR, n);
    }

    /** Sztereó (váltakozó) blokk helyben, k = 1 (a régi process út). Az eredmény a lastOutL / lastOutR-ben is. */
    void processInterleaved(float* lr, size_t n) {
        ensure(n, 1);
        for (size_t i = 0; i < n; ++i) { outL_[i] = lr[2 * i]; outR_[i] = lr[2 * i + 1]; }
        main_.process(outL_.data(), outR_.data(), n);
        for (size_t i = 0; i < n; ++i) { lr[2 * i] = outL_[i]; lr[2 * i + 1] = outR_[i]; }
        lastN_ = n;
    }

    /**
     * Húzó mód (k > 1): a forrásból k·n keret P rátán, feldolgozás, visszaalakítás, n keret a kimenetre (sztereó).
     * Az eredmény a lastOutL / lastOutR-ben is (a vízesés és a mérők lehallgatójához).
     */
    template <class Source>
    void pull(const Source& source, float* lr, size_t n) {
        const uint32_t k = ratio_.load(std::memory_order_relaxed);
        if (k == 1) {
            source(lr, n);
            processInterleaved(lr, n);
            return;
        }
        const size_t nIn = n * k;
        ensure(n, k);
        source(inter_.data(), nIn);
        for (size_t i = 0; i < nIn; ++i) { inL_[i] = inter_[2 * i]; inR_[i] = inter_[2 * i + 1]; }
        process(inL_.data(), inR_.data(), nIn, outL_.data(), outR_.data());
        for (size_t i = 0; i < n; ++i) { lr[2 * i] = outL_[i]; lr[2 * i + 1] = outR_[i]; }
        lastN_ = n;
    }

    const float* lastOutL() const { return outL_.data(); }
    const float* lastOutR() const { return outR_.data(); }
    size_t lastFrames() const { return lastN_; }

    // ------------------------------------------------------------ a lánc felé (a valós idejű szálról is)
    void submitIr(IrData ir) { main_.submitIr(std::move(ir)); }
    void setOutputGain(float g) {
        gain_.store(std::clamp(g, 0.0f, 1.0f), std::memory_order_relaxed);
        applyGainToActive();
    }
    float outputGain() const { return gain_.load(std::memory_order_relaxed); }

    /** Az „A” lánc (k = 1-nél a teljes lánc): tesztekhez és a Magic Touch / Autogain adataihoz. */
    AetherChain& main() { return main_; }
    const AetherChain& main() const { return main_; }
    const AetherChain& post() const { return post_; }

    double gainReductionDb() const { return ratio() > 1 ? post_.gainReductionDb() : main_.gainReductionDb(); }
    double bassHarmonicsDb() const { return main_.bassHarmonicsDb(); }
    bool convolverActive() const { return main_.convolverActive(); }
    bool transparent() const { return transparent_.load(std::memory_order_relaxed); }

    uint32_t outRate() const { return outRate_; }
    /** A lánc „A” tényleges mintavétele (P; k = 1-nél a kimenet rátája). */
    uint32_t procRate() const { return outRate_ * ratio(); }
    size_t decimatorDelayFrames() const { return ratio() > 1 ? dec_.delayFrames() : 0; }

    /**
     * A teljes késleltetés a kimenet mintáiban. outBlock: a kimenet blokkmérete (a konvolver kvantumához). A P rátán
     * keletkező késleltetés k-val osztva (felfelé kerekítve) számít.
     */
    size_t latencyOutFrames(size_t outBlock) const {
        const uint32_t k = ratio();
        const size_t quantum = (k > 1 && outBlock * k > AetherChain::kChunk) ? outBlock : outBlock * k;
        size_t a = main_.eqLatencySamples() + main_.limiterLatencySamples();
        if (main_.params().has(kFlagConvolver) && main_.convolverActive())
            a += ee::ZitaInstance::latencyFor(static_cast<uint32_t>(quantum));
        if (k == 1) return a;
        return (a + k - 1) / k + dec_.delayFrames() + post_.limiterLatencySamples();
    }

private:
    void ensure(size_t n, uint32_t k) {
        // Nem várt (a prepare-nél nagyobb) blokk: nem fordulhat elő, de ne írjunk túl a pufferen
        if (outL_.size() < n) { outL_.resize(n); outR_.resize(n); }
        if (k > 1 && inL_.size() < n * k) {
            inL_.resize(n * k);
            inR_.resize(n * k);
            inter_.resize(n * k * 2);
        }
    }

    void applyGainToActive() {
        const float g = gain_.load(std::memory_order_relaxed);
        if (ratio() > 1) {
            main_.setOutputGain(1.0f);
            post_.setOutputGain(g);
        } else {
            main_.setOutputGain(g);
            post_.setOutputGain(1.0f);
        }
    }

    AetherChain main_;
    AetherChain post_;
    procrate::StereoDecimator dec_;
    std::vector<float> inL_, inR_, outL_, outR_, inter_;
    size_t lastN_ = 0;
    uint32_t outRate_ = 48000;
    std::atomic<uint32_t> ratio_{1};
    std::atomic<uint32_t> pendingRatio_{1};
    std::atomic<float> gain_{1.0f};
    std::atomic<bool> transparent_{true};
};

} // namespace ee_analyzer
