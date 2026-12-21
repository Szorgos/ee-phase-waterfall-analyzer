#pragma once
/**
 * @file bass_pair.hpp
 * @brief Basszus-összhang, L0: egy pont bal és jobb hangszórójának komplex átvitele közös időalapon, a basszusban.
 *
 * A „both” mérés (measurement_session.hpp) a bal és a jobb sweepet egyetlen felvételben játssza le. Mindkét
 * csatornának megmarad a hosszú IR-je (StoredIr: az IR a saját fő csúcsa előtt deconvPreMs szerint – 3 s-os sweepnél
 * 100 ms-mal – kezdődik, a csúcs tört mintás helye `peak`), és a kettő érkezési különbsége (LrCompare::delayMs = a jobb érkezése − a bal érkezése,
 * mindkettő a saját sweepje kezdetéhez mérve). A két IR szintje összevethető: ugyanazzal az inverz szűrővel készül,
 * normalizálás nélkül (measurement_manager.hpp, analyzeRecording).
 *
 * Közös időalap: a 0. időpont a bal hangszóró fő csúcsa. Ehhez képest
 *     H_L(f) = Σ_n w_L[n] · irL[n] · e^{−jω(n − peakL)}
 *     H_R(f) = e^{−jω·Δ} · Σ_n w_R[n] · irR[n] · e^{−jω(n − peakR)},   Δ = lrDelayMs · sr / 1000 (minta),
 * ahol ω = 2πf/sr. Így H_L + H_R annak a hangnak az átvitele, ami a ponton szólna, ha a két hangszóró ugyanazt a jelet
 * egyszerre kapná (a közös, mindkét csatornára azonos rendszerkésés nélkül: az a pontonkénti összeg nagyságán nem
 * változtat).
 *
 * A polaritás az IR-ben van (a dekonvolúció nem fordítja meg), ezért az LrCompare::polarityDiffers itt NEM kerül
 * még egyszer alkalmazásra: az csak kijelzés.
 *
 * Ablak: csatornánként a saját csúcsától windowMs-ig (alapból 500 ms) tart, az utolsó 25 %-a fél-Hann lecsengés; a
 * csúcs előtti rész ablak nélkül, teljes hosszában bekerül: a dekonvolvált impulzus a sáv alján a csúcs előtt is
 * szétterül, ezért 10 ms-os elő-résznél 20–250 Hz-en kb. 0,5 dB-es hiba volt (L0b; azóta deconvPreMs). A DFT közvetlenül a log-rács frekvenciáin számol (nincs
 * FFT-felbontási korlát és simítás). A mikrofon-kalibráció (ha van) mindkét csatorna amplitúdóját ugyanúgy
 * módosítja, a fázist nem (mint a complex_response.hpp-ban).
 *
 * Csak háttérszálon hívható (foglal). A valós idejű úthoz nincs köze.
 */
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <string>
#include <vector>

namespace aqulify::room {

constexpr double kBassPairFMinHz = 10.0;
constexpr double kBassPairFMaxHz = 250.0;
constexpr int kBassPairPpo = 24;              // 1/24 oktávos rács (10–250 Hz: 112 pont)
constexpr double kBassPairWindowMs = 500.0;   // a csúcs utáni ablak hossza
constexpr double kBassPairFadeFrac = 0.25;    // az ablak végének ekkora része fél-Hann lecsengés

struct BassPair {
    bool ok = false;
    std::string error;                          // "BAD_PARAMS" | "NO_IR"
    std::vector<double> freq;                   // Hz, log-rács
    std::vector<std::complex<double>> hL, hR;   // közös időalap (a bal csúcs a 0. időpont)
};

namespace bass_pair_detail {

/** Egy IR közvetlen DFT-je az f frekvencián, a peak helyére vonatkoztatva, ablakkal. */
inline std::complex<double> dftAt(const std::vector<float>& ir, double peak, uint32_t sr, double f, double windowMs) {
    const size_t pk = static_cast<size_t>(std::max(0.0, std::floor(peak)));
    const size_t winLen = static_cast<size_t>(std::llround(windowMs * 0.001 * sr));
    const size_t end = std::min(ir.size(), pk + winLen);
    const size_t fadeLen = static_cast<size_t>(std::llround(kBassPairFadeFrac * static_cast<double>(winLen)));
    const size_t fadeStart = pk + winLen - std::min(fadeLen, winLen);
    const double w = 2.0 * M_PI * f / static_cast<double>(sr);
    // e^{−jω(n − peak)} rekurzióval (kettős pontosság; 2^15 lépésnél a hiba ~1e-12)
    const std::complex<double> step(std::cos(w), -std::sin(w));
    std::complex<double> ph = std::polar(1.0, w * peak);   // n = 0-nál: e^{+jω·peak}
    std::complex<double> acc(0.0, 0.0);
    for (size_t n = 0; n < end; ++n) {
        double g = 1.0;
        if (n >= fadeStart && fadeLen > 0) {
            const double x = static_cast<double>(n - fadeStart) / static_cast<double>(fadeLen);   // 0..1
            g = 0.5 * (1.0 + std::cos(M_PI * std::min(1.0, x)));
        }
        acc += (g * static_cast<double>(ir[n])) * ph;
        ph *= step;
        if ((n & 4095u) == 4095u) ph /= std::abs(ph);   // a kerekítési hiba összegyűlése ellen
    }
    return acc;
}

} // namespace bass_pair_detail

/**
 * Egy pont bal–jobb párosa. lrDelayMs: a jobb érkezése − a bal érkezése (LrCompare::delayMs).
 * Hibás bemenetre ok = false és megnevezett hiba (nincs csendes siker).
 */
inline BassPair computeBassPair(const std::vector<float>& irL, double peakL, const std::vector<float>& irR, double peakR,
                                double lrDelayMs, uint32_t sampleRate, const std::vector<FreqPoint>& micCal = {},
                                double fMin = kBassPairFMinHz, double fMax = kBassPairFMaxHz, int ppo = kBassPairPpo,
                                double windowMs = kBassPairWindowMs) {
    BassPair r;
    if (sampleRate == 0 || ppo <= 0 || !(fMin > 0.0) || !(fMax > fMin) || fMax >= 0.5 * sampleRate ||
        !(windowMs > 0.0) || !std::isfinite(lrDelayMs) || std::fabs(lrDelayMs) > 1000.0 || !std::isfinite(peakL) ||
        !std::isfinite(peakR) || peakL < 0.0 || peakR < 0.0) {
        r.error = "BAD_PARAMS";
        return r;
    }
    if (irL.empty() || irR.empty() || peakL >= static_cast<double>(irL.size()) || peakR >= static_cast<double>(irR.size())) {
        r.error = "NO_IR";
        return r;
    }
    const int count = static_cast<int>(std::floor(std::log2(fMax / fMin) * ppo + 1e-9)) + 1;
    r.freq.reserve(count);
    r.hL.reserve(count);
    r.hR.reserve(count);
    const double delta = lrDelayMs * 0.001 * static_cast<double>(sampleRate);
    std::vector<FreqPoint> cal;
    cal.reserve(count);
    for (int i = 0; i < count; ++i) {
        const double f = fMin * std::pow(2.0, static_cast<double>(i) / ppo);
        const double w = 2.0 * M_PI * f / static_cast<double>(sampleRate);
        r.freq.push_back(f);
        r.hL.push_back(bass_pair_detail::dftAt(irL, peakL, sampleRate, f, windowMs));
        r.hR.push_back(std::polar(1.0, -w * delta) * bass_pair_detail::dftAt(irR, peakR, sampleRate, f, windowMs));
        cal.push_back({ static_cast<float>(f), 0.0f, 0.0f });
    }
    if (!micCal.empty()) {
        applyMicCalibration(cal, micCal);   // cal[i].magDb = −(a kalibráció dB-je) ezen a frekvencián
        for (int i = 0; i < count; ++i) {
            const double g = std::pow(10.0, static_cast<double>(cal[i].magDb) / 20.0);
            r.hL[i] *= g;
            r.hR[i] *= g;
        }
    }
    r.ok = true;
    return r;
}

} // namespace aqulify::room
