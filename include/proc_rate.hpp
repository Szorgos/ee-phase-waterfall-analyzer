#pragma once
/**
 * @file proc_rate.hpp
 * @brief A feldolgozás (DSP-lánc) mintavétele a kimenettől függetlenül: a ráta választása és a visszaalakító decimátor.
 *
 * Jelút: forrás →(felhasználói szűrő, nem valós idejű szálon)→ P →(lánc „A”)→ ÷k decimátor → O →(lánc „B”: limiter,
 * hangerő, dither)→ DAC. O a kimenet rátája (a felmintavételezési szabályok szerint), P = O·2ⁿ: mindig egész arány, a
 * kimenet családjában (44,1 → 88,2 / 176,4; 48 → 96 / 192). Ha O már eléri a választott szintet, k = 1: nincs külön
 * lépcső, a lánc O-n fut, mint a feldolgozási ráta nélkül.
 *
 * A decimátor ÷2 lépcsők kaszkádja, lineáris fázisú Kaiser-sinc FIR szűrőkkel (dupla pontossággal). A sík sáv
 * 0,95·Nyquist(O)-ig tart, Nyquist(O)-nál legalább ~150 dB a csillapítás, és a késleltetés egész számú kimeneti minta.
 * Az init() foglal; a process() nem foglal és nem zárol (a valós idejű szálon fut).
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "audio_options.hpp"

namespace ee_analyzer::procrate {

/** A beállítás (audio.json „procRateLevel”): 0 = ki, 1 = 88,2–96 kHz, 2 = 176,4–192 kHz. */
constexpr int kLevelOff = 0;
constexpr int kLevelMid = 1;
constexpr int kLevelHigh = 2;

/** A feldolgozás legnagyobb mintavétele (a Pi és a gyengébb gépek terhelése miatt) és a legnagyobb arány. */
constexpr uint32_t kMaxProcRate = 192000;
constexpr uint32_t kMaxRatio = 8;
constexpr double kPi = 3.14159265358979323846;

/** A szint alsó határa: a feldolgozás legalább ekkora mintavételen fut (a 48-as családban ez 96 / 192 kHz-et ad). */
inline uint32_t levelThreshold(int level) { return level >= kLevelHigh ? 176400u : level >= kLevelMid ? 88200u : 0u; }

struct ProcRate {
    uint32_t rate = 0;    // P: a lánc „A” mintavétele
    uint32_t ratio = 1;   // k = P / O (1, 2, 4 vagy 8)
};

/**
 * P = O·2ⁿ, a legkisebb n ≥ 0, amelyre P eléri a szint határát. Felső korlát: kMaxProcRate, maxRate (a
 * terhelés-tanácsadó felső korlátja, 0 = nincs) és audioopt::kMaxDspRate. Ha a korlát a határ alatt van, a legnagyobb
 * még megengedett O·2ⁿ. reasonOut: "" (aktív), "off", "out_rate" (O már eléri a szintet), "max_rate" (a korlát miatt
 * nincs lépcső).
 */
inline ProcRate procRateFor(uint32_t outRate, int level, uint32_t maxRate = 0, std::string* reasonOut = nullptr) {
    auto reason = [&](const char* r) { if (reasonOut) *reasonOut = r; };
    ProcRate r{outRate, 1};
    const uint32_t threshold = levelThreshold(level);
    if (outRate == 0 || threshold == 0) { reason("off"); return r; }
    if (outRate >= threshold) { reason("out_rate"); return r; }
    uint64_t cap = kMaxProcRate;
    if (maxRate > 0) cap = std::min<uint64_t>(cap, maxRate);
    cap = std::min<uint64_t>(cap, audioopt::kMaxDspRate);
    uint32_t k = 1;
    while (static_cast<uint64_t>(outRate) * k < threshold && k < kMaxRatio &&
           static_cast<uint64_t>(outRate) * k * 2 <= cap) {
        k *= 2;
    }
    r.rate = outRate * k;
    r.ratio = k;
    reason(k > 1 ? "" : "max_rate");
    return r;
}

/**
 * Az állapot JSON mezői (vesszővel kezdve, a lejátszó "upsample" objektumába): a lánc mintavétele, az arány, a döntés
 * oka, a decimátor késleltetése és az EQ Decramp tényleges szorzója (a feldolgozási rátán, ee::Equalizer::decrampFactor).
 * A reason csak a procRateFor / FilePlayer::procReason ismert, betű-aláhúzás kódja lehet (nincs benne idézőjel).
 */
inline std::string statusJsonFields(uint32_t procRateHz, uint32_t ratio, const std::string& reason, double decimatorDelayMs,
                                    uint32_t decrampFactor) {
    std::string r;
    for (char c : reason) if ((c >= 'a' && c <= 'z') || c == '_') r += c;
    char b[256];
    std::snprintf(b, sizeof(b),
                  ",\"procRate\":%u,\"procRatio\":%u,\"procReason\":\"%s\",\"decimatorDelayMs\":%.2f,\"decrampFactor\":%u",
                  procRateHz, ratio, r.c_str(), decimatorDelayMs, decrampFactor);
    return b;
}

/** Módosított I0 Bessel-függvény (Kaiser-ablak). */
inline double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    const double y = 0.25 * x * x;
    for (int k = 1; k < 500; ++k) {
        term *= y / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < sum * 1e-18) break;
    }
    return sum;
}

/**
 * Egy ÷2 lépcső: lineáris fázisú Kaiser-sinc aluláteresztő, utána minden második minta. A szűrő hossza N = 2·D·M + 1
 * (M = a lépcső bemeneti rátája / a végső kimeneti ráta), így a késleltetés pontosan D végső kimeneti minta.
 */
class HalfStage {
public:
    /**
     * inRate: a lépcső bemeneti rátája; finalRate: a kaszkád végső kimeneti rátája (O). A sík sáv 0,95·O/2-ig tart; a
     * záró sáv ott kezdődik, ahonnan a lépcső tükörképei a végső 0..O/2 sávba esnének (inRate/2 − O/2).
     */
    void design(uint32_t inRate, uint32_t finalRate, double attenDb) {
        const double fin = static_cast<double>(inRate);
        const double o = static_cast<double>(finalRate);
        const double fp = 0.475 * o;                 // 0,95 · O/2
        const double fs = 0.5 * fin - 0.5 * o;       // a lépcső kimenetének Nyquistja − O/2
        const double delta = (fs - fp) / fin;        // átmeneti sáv (ciklus / minta)
        const double a = attenDb;
        const double beta = a > 50.0 ? 0.1102 * (a - 8.7) : 0.5842 * std::pow(a - 21.0, 0.4) + 0.07886 * (a - 21.0);
        const double nEst = (a - 7.95) / (2.285 * 2.0 * kPi * delta) + 1.0;
        const uint32_t m = std::max<uint32_t>(2, inRate / finalRate);
        const size_t d = static_cast<size_t>(std::ceil((nEst - 1.0) / (2.0 * m)));
        n_ = 2 * std::max<size_t>(1, d) * m + 1;
        c_ = (n_ - 1) / 2;
        delayFinal_ = std::max<size_t>(1, d);
        const double fc = 0.5 * (fp + fs) / fin;     // vágási frekvencia (ciklus / minta)
        std::vector<double> h(n_);
        const double i0b = besselI0(beta);
        double sum = 0.0;
        for (size_t i = 0; i < n_; ++i) {
            const double t = static_cast<double>(i) - static_cast<double>(c_);
            const double x = 2.0 * fc * t;
            const double sinc = (t == 0.0) ? 1.0 : std::sin(kPi * x) / (kPi * x);
            const double r = t / static_cast<double>(c_);
            const double w = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
            h[i] = 2.0 * fc * sinc * w;
            sum += h[i];
        }
        half_.assign(c_ + 1, 0.0);
        for (size_t i = 0; i <= c_; ++i) half_[i] = h[i] / sum;   // egységnyi egyenáramú erősítés
        bufL_.assign(2 * n_, 0.0);
        bufR_.assign(2 * n_, 0.0);
        reset();
    }

    void reset() {
        std::fill(bufL_.begin(), bufL_.end(), 0.0);
        std::fill(bufR_.begin(), bufR_.end(), 0.0);
        pos_ = 0;
        phase_ = 0;
    }

    /** Egy bemeneti minta; true, ha kimeneti minta keletkezett (a páros indexű bemeneteknél). */
    bool push(double l, double r, double& outL, double& outR) {
        bufL_[pos_] = l;
        bufL_[pos_ + n_] = l;
        bufR_[pos_] = r;
        bufR_[pos_ + n_] = r;
        pos_ = (pos_ + 1 == n_) ? 0 : pos_ + 1;
        const bool emit = (phase_ == 0);
        phase_ ^= 1u;
        if (!emit) return false;
        // Az utolsó N minta időrendben: buf[pos .. pos + N − 1]; a szűrő szimmetrikus, ezért hajtogatva számolunk
        const double* wl = bufL_.data() + pos_;
        const double* wr = bufR_.data() + pos_;
        const double* h = half_.data();
        double al = h[c_] * wl[c_], ar = h[c_] * wr[c_];
        for (size_t j = 0; j < c_; ++j) {
            al += h[j] * (wl[j] + wl[n_ - 1 - j]);
            ar += h[j] * (wr[j] + wr[n_ - 1 - j]);
        }
        outL = al;
        outR = ar;
        return true;
    }

    size_t taps() const { return n_; }
    /** A lépcső késleltetése a végső kimeneti rátán (egész szám). */
    size_t delayFinalFrames() const { return delayFinal_; }

private:
    std::vector<double> half_;   // h[0..c] (a szűrő szimmetrikus)
    std::vector<double> bufL_, bufR_;
    size_t n_ = 1, c_ = 0, pos_ = 0, delayFinal_ = 0;
    unsigned phase_ = 0;
};

/** Sztereó decimátor: P → O, k = P / O ∈ {2, 4, 8} (÷2 lépcsők kaszkádja). k = 1: nem aktív (átengedés). */
class StereoDecimator {
public:
    /** Foglal (nem valós idejű). false: érvénytelen arány (a decimátor nem aktív). */
    bool init(uint32_t inRate, uint32_t outRate, double attenDb = 150.0) {
        stages_.clear();
        ratio_ = 1;
        if (outRate == 0 || inRate <= outRate || inRate % outRate != 0) return inRate == outRate;
        const uint32_t k = inRate / outRate;
        if ((k & (k - 1)) != 0 || k > kMaxRatio) return false;
        for (uint32_t r = inRate; r > outRate; r /= 2) {
            stages_.emplace_back();
            stages_.back().design(r, outRate, attenDb);
        }
        ratio_ = k;
        return true;
    }

    uint32_t ratio() const { return ratio_; }
    bool active() const { return ratio_ > 1; }

    void reset() {
        for (auto& s : stages_) s.reset();
    }

    /** A teljes késleltetés a kimeneti rátán (keret). */
    size_t delayFrames() const {
        size_t d = 0;
        for (const auto& s : stages_) d += s.delayFinalFrames();
        return d;
    }

    size_t totalTaps() const {
        size_t t = 0;
        for (const auto& s : stages_) t += s.taps();
        return t;
    }

    /**
     * nIn bemeneti keret (síkbeli bal / jobb), nIn a k többszöröse; a kimenet nIn / k keret. A bemenet és a kimenet
     * lehet ugyanaz a puffer (a kimenet sosem előzi meg az olvasást). Nem foglal.
     */
    void process(const float* inL, const float* inR, size_t nIn, float* outL, float* outR) {
        size_t w = 0;
        const size_t ns = stages_.size();
        for (size_t i = 0; i < nIn; ++i) {
            double l = inL[i], r = inR[i];
            size_t s = 0;
            for (; s < ns; ++s) {
                double ol, orr;
                if (!stages_[s].push(l, r, ol, orr)) break;
                l = ol;
                r = orr;
            }
            if (s == ns) {
                outL[w] = static_cast<float>(l);
                outR[w] = static_cast<float>(r);
                ++w;
            }
        }
    }

private:
    std::vector<HalfStage> stages_;
    uint32_t ratio_ = 1;
};

} // namespace ee_analyzer::procrate
