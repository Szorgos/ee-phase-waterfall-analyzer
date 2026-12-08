#pragma once
/**
 * @file room_correction.hpp
 * @brief Saját szobamérő és akusztikai korrekciós mag C++-ban (tiszta szobás implementáció).
 */

#include "sweep.hpp"
#include "deconv.hpp"
#include "smoothing.hpp"
#include "auto_eq.hpp"

namespace aqulify::room {

/**
 * Szintetikus szobaszimulátor teszteléshez és ellenőrzéshez:
 * Ismert paraméterekkel rendelkező virtuális akusztikai teret valósít meg:
 * - Késleltetés (távolság a hangszórótól)
 * - Fő rezonanciák (room modes: pl. 45 Hz-en és 120 Hz-en peaking)
 * - Magasfrekvenciás elnyelés (Highshelf)
 * - Polaritás megfordítása
 * - Háttérzaj
 */
struct SyntheticRoom {
    float delayMs = 15.0f;
    bool invertPolarity = false;
    float noiseLevel = 0.001f; // -60 dBFS
    std::vector<AutoEqBand> acousticFilters = {
        { 1, 45.0f, 6.0f, 5.0f },    // +6 dB módus 45 Hz-en
        { 1, 120.0f, -5.0f, 3.0f },  // -5 dB kioltás 120 Hz-en
        { 3, 8000.0f, -3.0f, 0.71f } // -3 dB magaselnyelés
    };

    /**
     * Zengő farok (alapból nincs: a mai tesztek kimenete változatlan). Sávonként egy oktáv széles, sávszűrt
     * (rögzített magú) zaj, e^(−6,908·t/T60) amplitúdó-burkolóval: az energia T60 alatt 60 dB-t esik. A farok a
     * közvetlen hang után reverbPreDelayMs-mal indul; a sáv farkának teljes energiája a közvetlen hangéhoz képest
     * levelDb (0 dB: a farok ugyanannyi energiát hordoz, mint a közvetlen hang).
     */
    struct ReverbBand {
        float centerHz = 1000.0f;
        float rt60Sec = 0.5f;
        float levelDb = -20.0f;
    };
    std::vector<ReverbBand> reverbBands;
    float reverbPreDelayMs = 5.0f;

    /** Korai visszaverődések: a közvetlen hang (szűrt) másolatai ismert késéssel és erősítéssel. */
    struct Reflection {
        float delayMs = 0.0f;   // a közvetlen hanghoz képest
        float gain = 0.5f;
    };
    std::vector<Reflection> reflections;

    /** A zengő farok impulzusválasza (a farok kezdetétől), ugyanazzal a magsorozattal; üres, ha nincs zengés. */
    std::vector<float> reverbTail(uint32_t sampleRate) const {
        if (reverbBands.empty() || sampleRate == 0) return {};
        float maxT = 0.0f;
        for (const auto& b : reverbBands) maxT = std::max(maxT, b.rt60Sec);
        const size_t len = static_cast<size_t>(std::ceil(std::clamp(maxT, 0.05f, 10.0f) * 1.2 * sampleRate));
        std::vector<float> tail(len, 0.0f);
        uint32_t seed = 4242;
        for (const auto& b : reverbBands) {
            std::vector<float> noise(len);
            for (auto& v : noise) {
                seed = seed * 1664525u + 1013904223u;
                v = static_cast<float>(seed >> 8) / 8388608.0f - 1.0f;   // −1..1
            }
            // Oktávsáv: két kaszkád RBJ sávszűrő (Q = √2 → 1 oktáv), a sáv szintje ezzel nagyjából állandó
            const AutoEqBand bp{ 2, b.centerHz, 0.0f, 1.41421356f };
            applyBandpass(noise, bp, sampleRate);
            applyBandpass(noise, bp, sampleRate);
            const double k = 6.907755 / std::max(0.01f, b.rt60Sec) / sampleRate;   // ln(1000) / (T·fs)
            double e = 0.0;
            for (size_t i = 0; i < len; ++i) {
                noise[i] = static_cast<float>(noise[i] * std::exp(-k * static_cast<double>(i)));
                e += static_cast<double>(noise[i]) * noise[i];
            }
            // A sáv farkának teljes energiája a közvetlen hang (egységnyi Dirac) energiájához képest levelDb
            const double g = std::sqrt(std::pow(10.0, b.levelDb / 10.0) / std::max(e, 1e-30));
            for (size_t i = 0; i < len; ++i) tail[i] += static_cast<float>(noise[i] * g);
        }
        return tail;
    }

    /**
     * Szoba átvitele egy adott sweep jelre.
     */
    std::vector<float> simulateResponse(const std::vector<float>& inputSweep, uint32_t sampleRate) const {
        if (inputSweep.empty() || sampleRate == 0) return {};
        const size_t delaySamples = static_cast<size_t>(std::round(delayMs * 0.001 * sampleRate));
        const std::vector<float> tail = reverbTail(sampleRate);
        const size_t preDelay = static_cast<size_t>(std::round(reverbPreDelayMs * 0.001 * sampleRate));
        const size_t extra = tail.empty() ? sampleRate : std::max<size_t>(sampleRate, tail.size() + preDelay);
        const size_t outLen = inputSweep.size() + delaySamples + extra; // +1 mp (zengésnél a farok) lecsengés
        std::vector<float> output(outLen, 0.0f);

        // Késleltetés és polaritás
        const float sign = invertPolarity ? -1.0f : 1.0f;
        for (size_t i = 0; i < inputSweep.size(); ++i) {
            output[i + delaySamples] = sign * inputSweep[i];
        }

        // Akusztikai szűrők alkalmazása másodfokú IIR formájában
        for (const auto& f : acousticFilters) {
            applyBiquadFilter(output, f, sampleRate);
        }

        // Korai visszaverődések: a szűrt közvetlen hang késleltetett másolatai
        if (!reflections.empty()) {
            const std::vector<float> direct = output;
            for (const auto& rf : reflections) {
                const size_t d = static_cast<size_t>(std::round(rf.delayMs * 0.001 * sampleRate));
                for (size_t i = 0; i + d < output.size(); ++i) output[i + d] += rf.gain * direct[i];
            }
        }

        // Zengő farok: a bemenet és a farok-IR konvolúciója (FFT), a közvetlen hang után preDelay-jel
        if (!tail.empty()) {
            const size_t total = inputSweep.size() + tail.size() - 1;
            size_t n = 1;
            while (n < total) n <<= 1;
            std::vector<std::complex<double>> X(n), T(n);
            for (size_t i = 0; i < inputSweep.size(); ++i) X[i] = sign * inputSweep[i];
            for (size_t i = 0; i < tail.size(); ++i) T[i] = tail[i];
            fftRadix2(X, false);
            fftRadix2(T, false);
            for (size_t i = 0; i < n; ++i) X[i] *= T[i];
            fftRadix2(X, true);
            const size_t off = delaySamples + preDelay;
            for (size_t i = 0; i < total && i + off < output.size(); ++i) output[i + off] += static_cast<float>(X[i].real());
        }

        // Statikus zaj hozzáadása
        if (noiseLevel > 0.0f) {
            uint32_t seed = 12345;
            for (auto& v : output) {
                seed = seed * 1664525u + 1013904223u;
                const float r = (static_cast<float>(seed & 0xFFFF) / 32768.0f - 1.0f) * noiseLevel;
                v += r;
            }
        }

        return output;
    }

private:
    /** RBJ sávszűrő (állandó, 0 dB csúcserősítés), helyben. */
    static void applyBandpass(std::vector<float>& data, const AutoEqBand& band, uint32_t sr) {
        const double w0 = 2.0 * M_PI * band.freq / sr;
        const double alpha = std::sin(w0) / (2.0 * std::max(0.1f, band.q));
        const double a0 = 1.0 + alpha;
        const double b0 = alpha / a0, b2 = -alpha / a0, a1 = -2.0 * std::cos(w0) / a0, a2 = (1.0 - alpha) / a0;
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        for (auto& s : data) {
            const double in = s;
            const double out = b0 * in + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = in;
            y2 = y1; y1 = out;
            s = static_cast<float>(out);
        }
    }

    static void applyBiquadFilter(std::vector<float>& data, const AutoEqBand& band, uint32_t sr) {
        if (band.type == 0 || band.gainDb == 0.0f) return;
        const double w0 = 2.0 * M_PI * band.freq / sr;
        const double alpha = std::sin(w0) / (2.0 * std::max(0.1f, band.q));
        const double A = std::pow(10.0, band.gainDb / 40.0);
        const double cosw0 = std::cos(w0);

        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a0 = 1.0, a1 = 0.0, a2 = 0.0;
        if (band.type == 1) { // Peaking EQ
            b0 = 1.0 + alpha * A;
            b1 = -2.0 * cosw0;
            b2 = 1.0 - alpha * A;
            a0 = 1.0 + alpha / A;
            a1 = -2.0 * cosw0;
            a2 = 1.0 - alpha / A;
        } else if (band.type == 3) { // Highshelf
            const double sqrtA = std::sqrt(A);
            b0 = A * ((A + 1.0) + (A - 1.0) * cosw0 + 2.0 * sqrtA * alpha);
            b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw0);
            b2 = A * ((A + 1.0) + (A - 1.0) * cosw0 - 2.0 * sqrtA * alpha);
            a0 = (A + 1.0) - (A - 1.0) * cosw0 + 2.0 * sqrtA * alpha;
            a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw0);
            a2 = (A + 1.0) - (A - 1.0) * cosw0 - 2.0 * sqrtA * alpha;
        }

        // Normalizálás a0-val
        b0 /= a0; b1 /= a0; b2 /= a0;
        a1 /= a0; a2 /= a0;

        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        for (auto& s : data) {
            const double in = s;
            const double out = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = in;
            y2 = y1; y1 = out;
            s = static_cast<float>(out);
        }
    }
};

} // namespace aqulify::room
