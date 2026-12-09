#pragma once
/**
 * @file complex_response.hpp
 * @brief Komplex (amplitúdó + fázis) frekvenciamenet a mért hosszú impulzusválaszból.
 *
 * Módszer (Oppenheim & Schafer: Discrete-Time Signal Processing, DFT és fáziskibontás):
 *  1. az IR FFT-je (nullákkal kettő hatványára kiegészítve);
 *  2. késés-eltávolítás: a fő csúcs (tört mintás) helyével, H(k) · e^{+j·2π·k·τ/N};
 *  3. log-frekvenciás rács (alapból 1/48 oktáv, 10 Hz – 20 kHz): pontonként a ±1/96 oktávos sávba eső binek
 *     átlagos energiája adja az amplitúdót, a komplex összegük a fázist (egyetlen bin, ha a sáv keskenyebb a
 *     felbontásnál);
 *  4. a burkolt fázis −180..+180°, a kibontott fázis a szomszédos pontok közti ugrások 360°-os kiegyenlítésével.
 * Az amplitúdóra a mikrofon-kalibráció hat (ha van), a fázisra nem. Az amplitúdó a 300 Hz – 3 kHz átlagához van
 * igazítva (0 dB), mint a mérés többi görbéje.
 */

#include "deconv.hpp"
#include "smoothing.hpp"

#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace aqulify::room {

struct ComplexResponse {
    bool ok = false;
    double delaySamples = 0.0;          // a levont késés a hosszú IR elejéhez képest (mintában)
    std::vector<float> freq;
    std::vector<float> magDb;
    std::vector<float> phaseDeg;        // −180..+180
    std::vector<float> phaseUnwrappedDeg;
};

inline ComplexResponse computeComplexResponse(const std::vector<float>& ir, double peakPos, uint32_t sampleRate,
                                              const std::vector<FreqPoint>& micCal = {}, double fMin = 10.0,
                                              double fMax = 20000.0, int pointsPerOctave = 48) {
    ComplexResponse r;
    if (ir.size() < 2 || sampleRate == 0 || pointsPerOctave <= 0 || fMin <= 0.0 || fMax <= fMin) return r;
    size_t n = 1;
    while (n < ir.size()) n <<= 1;
    std::vector<std::complex<double>> H(n);
    for (size_t i = 0; i < ir.size(); ++i) H[i] = ir[i];
    fftRadix2(H, false);

    const double nyq = 0.5 * sampleRate;
    fMax = std::min(fMax, nyq * 0.999);
    const double binHz = static_cast<double>(sampleRate) / static_cast<double>(n);
    const double half = std::pow(2.0, 0.5 / pointsPerOctave);   // ±1/(2·ppo) oktáv
    const int count = static_cast<int>(std::floor(std::log2(fMax / fMin) * pointsPerOctave)) + 1;
    r.delaySamples = peakPos;
    r.freq.reserve(count);
    std::vector<FreqPoint> mag;
    mag.reserve(count);
    // A késés-eltávolítás forgatása binenként (k szerint lineáris fázis)
    auto binValue = [&](size_t k) {
        const double ang = 2.0 * M_PI * static_cast<double>(k) * peakPos / static_cast<double>(n);
        return H[k] * std::complex<double>(std::cos(ang), std::sin(ang));
    };
    for (int i = 0; i < count; ++i) {
        const double f = fMin * std::pow(2.0, static_cast<double>(i) / pointsPerOctave);
        size_t k0 = static_cast<size_t>(std::ceil(f / half / binHz));
        size_t k1 = static_cast<size_t>(std::floor(f * half / binHz));
        if (k1 >= n / 2) k1 = n / 2 - 1;
        if (k0 > k1) k0 = k1 = std::min(n / 2 - 1, static_cast<size_t>(std::llround(f / binHz)));
        double pow = 0.0;
        std::complex<double> sum(0.0, 0.0);
        for (size_t k = k0; k <= k1; ++k) {
            const std::complex<double> v = binValue(k);
            pow += std::norm(v);
            sum += v;
        }
        pow /= static_cast<double>(k1 - k0 + 1);
        r.freq.push_back(static_cast<float>(f));
        mag.push_back({ static_cast<float>(f), static_cast<float>(10.0 * std::log10(std::max(pow, 1e-30))), 0.0f });
        r.phaseDeg.push_back(static_cast<float>(std::arg(sum) * 180.0 / M_PI));
    }
    applyMicCalibration(mag, micCal);
    double ref = 0.0;
    int refN = 0;
    for (const auto& p : mag)
        if (p.freq >= 300.0f && p.freq <= 3000.0f) { ref += p.magDb; ++refN; }
    ref = refN > 0 ? ref / refN : 0.0;
    r.magDb.reserve(mag.size());
    for (const auto& p : mag) r.magDb.push_back(static_cast<float>(p.magDb - ref));

    // Kibontás: a szomszédos pontok közti különbség ±180°-on belülre
    r.phaseUnwrappedDeg.resize(r.phaseDeg.size());
    double offset = 0.0;
    for (size_t i = 0; i < r.phaseDeg.size(); ++i) {
        if (i > 0) {
            const double d = static_cast<double>(r.phaseDeg[i]) - static_cast<double>(r.phaseDeg[i - 1]);
            if (d > 180.0) offset -= 360.0 * std::ceil((d - 180.0) / 360.0);
            else if (d < -180.0) offset += 360.0 * std::ceil((-d - 180.0) / 360.0);
        }
        r.phaseUnwrappedDeg[i] = static_cast<float>(r.phaseDeg[i] + offset);
    }
    r.ok = true;
    return r;
}

} // namespace aqulify::room
