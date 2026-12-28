#pragma once
/**
 * @file out_stage.hpp
 * @brief Kimeneti fokozat (a lánc végén): csatornánkénti késleltetés, szint és polaritás (a hangszórók távolságának
 *        és szintjének kiegyenlítése, ha a hallgató nem középen ül), valamint dither a hangkártya bitmélységére.
 *
 * - Késleltetés: egész mintányi (48 kHz-en 1 minta ≈ 7 mm), legfeljebb 50 ms csatornánként. Szóló hang közben a régi és az új
 *   késleltetésű jel között 20 ms-os átúsztatás van (param_glide.hpp), így húzás közben sincs szünet.
 * - Szint és polaritás: 20 ms alatt, simán áll be.
 * - Dither: TPDF (két egyenletes zaj különbsége, ±1 LSB), vagy zajformált (TPDF + elsőrendű hibavisszacsatolás: a
 *   kvantálási zaj a magas frekvenciák felé tolódik, a hallás legérzékenyebb sávjában halkabb). A kimenet a megadott
 *   bitmélység rácsára kerül, így a PipeWire / Core Audio egész számmá alakítása már nem kerekít tovább.
 *   A dither csak akkor fut, ha a lánc módosítja a jelet (process(..., modified)); érintetlen jelnél a kimenet bitpontos.
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "param_block.hpp"
#include "param_glide.hpp"

namespace ee_analyzer::outstage {

class OutStage {
public:
    static constexpr float kMaxDelayMs = 50.0f;

    void setSampleRate(uint32_t sr) {
        sr_ = sr > 0 ? sr : 48000;
        // A puffer a tényleges mintavételhez (legalább 192 kHz-hez): 352,8 / 384 kHz-en az 50 ms 19 200 minta
        const double maxSr = std::max(192000.0, static_cast<double>(sr_));
        const size_t need = static_cast<size_t>(std::ceil(kMaxDelayMs * 1e-3 * maxSr)) + 1;
        for (auto& b : buf_) if (b.size() < need) b.assign(need, 0.0f);
        fadeLen_ = glideSamples(sr_);
        for (Glide& g : gain_) g.setLength(fadeLen_);
        update(params_);
        settle();
        reset();
    }

    /** Üres késleltető vonal; a legutóbbi beállítás azonnal él. */
    void reset() {
        for (auto& b : buf_) std::fill(b.begin(), b.end(), 0.0f);
        pos_ = 0;
        err_[0] = err_[1] = 0.0f;
        settle();
    }

    /** A legutóbbi beállítás azonnal él, átúsztatás nélkül (néma pillanatban). */
    void settle() {
        for (int c = 0; c < 2; ++c) {
            gain_[c].snap();
            delay_[c] = next_[c] = want_[c];
            left_[c] = 0;
        }
        live_ = false;
    }

    /** Új beállítás (valós idejű szál, foglalás nélkül). */
    void update(const ParamData& d) {
        params_ = d;
        for (int c = 0; c < 2; ++c) {
            want_[c] = static_cast<size_t>(std::lround(std::clamp(d.chDelayMs[c], 0.0f, kMaxDelayMs) * 1e-3f * static_cast<float>(sr_)));
            float g = std::pow(10.0f, std::clamp(d.chGainDb[c], -24.0f, 6.0f) / 20.0f);
            if (d.chInvert[c]) g = -g;
            gain_[c].set(g);
        }
        if (!live_) settle();
        lsb_ = d.ditherBits == 16 ? 1.0f / 32768.0f : 1.0f / 8388608.0f;
    }

    /** A csatornák beállítása semleges-e (nincs késleltetés, 0 dB, nincs fordítás): ilyenkor a jel érintetlen. */
    static bool neutral(const ParamData& d) {
        return d.chDelayMs[0] <= 0.0f && d.chDelayMs[1] <= 0.0f && d.chGainDb[0] == 0.0f && d.chGainDb[1] == 0.0f &&
               d.chInvert[0] == 0 && d.chInvert[1] == 0;
    }

    /** A csatornakiegyenlítés (késleltetés, szint, polaritás). Semleges beállításnál a jel érintetlen, csak a vonal telik. */
    void processChannels(float* L, float* R, size_t n) {
        float* ch[2] = { L, R };
        const size_t len = buf_[0].size();
        live_ = true;
        for (int c = 0; c < 2; ++c) {
            float* x = ch[c];
            float* buf = buf_[c].data();
            size_t w = pos_, i = 0;
            while (i < n) {
                if (left_[c] == 0 && want_[c] != delay_[c]) {
                    next_[c] = want_[c];
                    left_[c] = fadeLen_;
                }
                // Egy szakasz: a gyűrű végéig, átúsztatás közben annak a végéig
                const size_t m = std::min({ n - i, len - w, left_[c] > 0 ? size_t{left_[c]} : n - i });
                size_t rd = (w + len - delay_[c]) % len;
                if (left_[c] > 0) {
                    size_t rn = (w + len - next_[c]) % len;
                    for (size_t k = 0; k < m; ++k) {
                        buf[w + k] = x[i + k];
                        const float g = static_cast<float>(glideShape(1.0 - static_cast<double>(--left_[c]) / static_cast<double>(fadeLen_)));
                        x[i + k] = buf[rd] + g * (buf[rn] - buf[rd]);
                        if (++rd == len) rd = 0;
                        if (++rn == len) rn = 0;
                    }
                    if (left_[c] == 0) delay_[c] = next_[c];
                } else {
                    std::memcpy(buf + w, x + i, m * sizeof(float));
                    if (delay_[c] > 0)
                        for (size_t k = 0; k < m; ++k) {
                            x[i + k] = buf[rd];
                            if (++rd == len) rd = 0;
                        }
                }
                i += m;
                if ((w += m) == len) w = 0;
            }
            i = 0;
            for (; i < n && !gain_[c].still(); ++i) x[i] *= gain_[c].next();
            if (const float g = gain_[c].value(); g != 1.0f)
                for (; i < n; ++i) x[i] *= g;
        }
        pos_ = (pos_ + n) % len;
    }
    /** Dither és kvantálás a beállított bitmélységre (a lánc legvégén). */
    void processDither(float* L, float* R, size_t n) {
        const int mode = params_.ditherMode;
        if (mode == 0) return;
        float* ch[2] = { L, R };
        const float lsb = lsb_, inv = 1.0f / lsb_;
        const float hi = 1.0f - lsb;
        for (int c = 0; c < 2; ++c) {
            float* x = ch[c];
            float e = err_[c];
            for (size_t i = 0; i < n; ++i) {
                const float tpdf = (uniform() - uniform()) * lsb;   // háromszög eloszlás, ±1 LSB
                const float v = mode == 2 ? x[i] - e : x[i];
                float y = std::nearbyint((v + tpdf) * inv) * lsb;
                y = std::clamp(y, -1.0f, hi);
                if (mode == 2) e = y - v;
                x[i] = y;
            }
            err_[c] = mode == 2 ? std::clamp(e, -4.0f * lsb, 4.0f * lsb) : 0.0f;
        }
    }

private:
    /** Egyenletes eloszlású szám [0, 1) között (xorshift32; valós idejű szálon is biztonságos). */
    float uniform() {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return static_cast<float>(rng_ >> 8) * (1.0f / 16777216.0f);
    }

    ParamData params_ = transparentParams();
    uint32_t sr_ = 48000;
    std::vector<float> buf_[2];
    size_t pos_ = 0;
    size_t delay_[2] = { 0, 0 }, next_[2] = { 0, 0 }, want_[2] = { 0, 0 };   // a futó, átúsztatás közben az új, és a beállított
    uint32_t fadeLen_ = 960, left_[2] = { 0, 0 };
    Glide gain_[2];
    bool live_ = false;   // szólt-e az indulás vagy a legutóbbi settle() óta
    float lsb_ = 1.0f / 8388608.0f;
    float err_[2] = { 0.0f, 0.0f };
    uint32_t rng_ = 0x2545F491u;
};

} // namespace ee_analyzer::outstage
