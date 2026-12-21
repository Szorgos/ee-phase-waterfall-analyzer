#pragma once
/**
 * @file excess_common.hpp
 * @brief B1: több mérési pont közös többletfázisának elemzése (FDW, minimálfázis, koherencia, völgymaszk,
 *        javítható sáv és leave-one-out ellenőrzés). Csak elemzés; a valós idejű szálhoz és a hangúthoz nem nyúl.
 *
 * Licenc: saját megvalósítás a meglévő deconv.hpp (fftRadix2), phase_analysis.hpp (minimumPhaseSpectrum,
 * sweepValidBand, fdwWeight) és smoothing.hpp (smoothSpectrum) kódbázisra építve. Külső kód nem került átvételre.
 *
 * Irodalmi hivatkozások:
 *  - Oppenheim, A. V. & Schafer, R. W.: Discrete-Time Signal Processing (kepsztrális minimálfázis).
 *  - Karjalainen, M. & Paatero, T. (2001): Frequency-dependent signal windowing (IEEE WASPAA).
 *  - Room Response Equalization – A Review (Applied Sciences 8(1), 2018): többpontos átlag és völgyek kezelése.
 */

#include "phase_analysis.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <vector>

namespace aqulify::room {

/** A közös többletfázis-elemzés alapértékei és határai (terv 3.1–3.3, 3.6; tulajdonosi döntés 2026-12-20). */
constexpr int kExcessPpo = 96;                      // sűrű log-rács: 96 pont/oktáv
constexpr double kExcessFMinHz = 10.0;
constexpr double kExcessFMaxHz = 20000.0;
constexpr double kExcessDefaultCycles = 6.0;        // tervezési FDW: 6 ciklus (a 15 a megjelenítésé)
constexpr double kExcessMinCycles = 1.0;
constexpr double kExcessMaxCycles = 200.0;
// A motor alapértéke (ha a kérés nem küld band_lo-t) 50 Hz marad; a gui5 20 Hz-et kér (tulajdonosi döntés 2026-12-21,
// terv-kozos-fazis-30hz). Így a régi kliensek és a B1-aranyértékek nem változnak.
constexpr double kExcessDefaultBandLoHz = 50.0;     // Közepes profil f_lo (terv 3.6; profilról még nincs döntés)
constexpr double kExcessDefaultBandHiHz = 500.0;    // alapértelmezett felső határ (terv 3.3)
constexpr double kExcessMinBandLoHz = 20.0;         // a mérőjel érvényes sávjának alsó széle
constexpr double kExcessMaxBandHiHz = 5000.0;       // felhasználói felső korlát (kísérleti)
// Rövid sweep védelme: ha bármelyik pont mérőjele ennél rövidebb, az alsó határ legalább kExcessShortSweepBandLoHz.
// Az álszobás próba (2026-12-21, lf_probe3) szerint a 2 s-os sweep 20–22 Hz-en 5 ms-ot is téved, a 3 s-os és a
// hosszabb kb. 1 ms-on belül marad. A ténylegesen használt határ a params.band_lo-ban megy vissza.
constexpr double kExcessShortSweepSec = 3.0;
constexpr double kExcessShortSweepBandLoHz = 30.0;
constexpr double kExcessCoherenceSplitHz = 500.0;   // efölött szigorúbb koherencia-küszöb kell
constexpr double kExcessCoherenceLo = 0.90;         // ≤ 500 Hz (tulajdonosi döntés: szigorú)
constexpr double kExcessCoherenceHi = 0.95;         // > 500 Hz
constexpr double kExcessDipSmoothOct = 1.0;         // völgymaszk referencia-simítás: 1 oktáv
constexpr double kExcessDipDepthDb = 6.0;           // ≥ 6 dB esés az 1 oktávra simított alatt
constexpr double kExcessDipMaskHalfOct = 1.0 / 6.0; // ±1/6 oktáv kimaszkolása
constexpr double kExcessMinGdMs = 0.2;              // többlet-csoportkésleltetés zajküszöbe (ms)
constexpr double kExcessMinSpanOct = 1.0 / 3.0;     // minimális összefüggő szakaszszélesség (oktáv)
constexpr double kExcessDelayFitLoHz = 2000.0;      // tiszta késés illesztési sávja (átlagos τ_ex = 0)
constexpr double kExcessDelayFitHiHz = 5000.0;
constexpr size_t kExcessMinPoints = 3;              // minimum megtartott IR-es pontszám
// B1c: a kihagyásos próba hiszterézise és tűrése. A teljes ponthalmaz a fenti szigorú küszöbökkel dönt. A kihagyott
// részhalmazon a koherencia-küszöb lazább (egy pont kihagyása a fázorátlagot a pontonkénti eltéréssel arányosan
// eltolja); a |τ| ≥ 0,2 ms zajküszöb viszont ugyanaz marad: a zajküszöböt nem lazítjuk. A lankás sávszél így is
// mozoghat néhány rácspontot (B3 álszoba: 200,1 → 190,3 Hz), ezt a tűrés kezeli: a sáv akkor stabil, ha minden
// kihagyásnál legalább 80%-a (oktávban) megmarad, és egyik széle sem mozdul 1/6 oktávnál többet. A javasolt értékek;
// a valódi szobás mérés után hangolandók.
constexpr double kExcessLooCoherenceLo = 0.85;      // ≤ 500 Hz, kihagyott részhalmazon
constexpr double kExcessLooCoherenceHi = 0.92;      // > 500 Hz, kihagyott részhalmazon
constexpr double kExcessLooMinGdMs = 0.2;           // |τ| zajküszöb kihagyott részhalmazon (ms), = kExcessMinGdMs
static_assert(kExcessLooMinGdMs == kExcessMinGdMs, "B1c: a zajküszöb a kihagyásos próbán sem lazul");
constexpr double kExcessLooMinKeep = 0.80;          // a nyers sáv legalább ennyi része (oktávban) maradjon meg
constexpr double kExcessLooMaxEdgeOct = 1.0 / 6.0;  // a sáv széle legfeljebb ennyit mozdulhat (oktáv)

/** Egy bemeneti mérési pont hosszú IR-je a közös többletfázis-elemzéshez. */
struct ExcessPointInput {
    int pointId = 0;
    std::vector<float> ir;
    double peak = 0.0;
    double sweepSec = 0.0;
};

/** A közös többletfázis-elemzés paraméterei. */
struct ExcessCommonParams {
    double cycles = kExcessDefaultCycles;
    double bandLoHz = kExcessDefaultBandLoHz;
    double bandHiHz = kExcessDefaultBandHiHz;
    int ppo = kExcessPpo;
    double fMinHz = kExcessFMinHz;
    double fMaxHz = kExcessFMaxHz;
};

/** Egy összefüggő frekvenciasáv [loHz, hiHz]. */
struct FreqBand {
    double loHz = 0.0;
    double hiHz = 0.0;
};

/** A többpontos közös többletfázis-elemzés eredménye. Érvénytelen rácspontnál NaN. */
struct ExcessCommonResult {
    bool ok = false;
    bool notEnoughPoints = false;
    std::vector<int> pointIds;
    std::vector<float> freq;
    std::vector<float> excessDeg;          // közös többletfázis (fok, kibontva)
    std::vector<float> excessGdMs;         // közös többlet-csoportkésleltetés (ms)
    std::vector<float> spreadDeg;          // körszórás √(−2 ln r) (fok)
    std::vector<float> coherence;          // r = |m(f)| ∈ [0, 1]
    std::vector<uint8_t> dipMask;          // 1: völgymaszk aktív
    std::vector<FreqBand> rawCorrectable;  // leave-one-out előtti javítható sávok (≥ 1/3 oktáv)
    std::vector<FreqBand> correctable;     // a teljes halmaz sávjainak és minden kihagyásnak a metszete (≥ 1/3 oktáv)
    // B1c: true, ha minden egyes pont kihagyásakor minden nyers sáv stabil marad: legalább 80%-a (oktávban)
    // megmarad, és a szélei legfeljebb 1/6 oktávot mozdulnak (a kihagyott részhalmaz lazább koherencia-küszöbbel dönt).
    // Üres nyers sávlistánál true. (B1-ben: pontos sávszél-egyezés kellett.)
    bool looOk = true;
    // B1b (csak bővítés): a felület pontos ok-megjelöléséhez
    std::vector<FreqBand> dipBands;        // a völgymaszk összefüggő szakaszai (szélességi alsó határ nélkül)
    std::vector<int> looFailIds;           // B1c: azok a pontok, amelyek kihagyásakor egy nyers sáv nem stabil
    double usedCycles = 0.0;               // a ténylegesen használt FDW-ciklusszám (vágás után)
    double usedBandLoHz = 0.0;             // a ténylegesen vizsgált sáv alsó széle (vágás után)
    double usedBandHiHz = 0.0;             // a ténylegesen vizsgált sáv felső széle (vágás után)
};

/** Komplex FDW eredmény sűrű log-frekvenciás rácson (a fő csúcshoz igazított fázissal). */
struct ComplexFdwResult {
    bool ok = false;
    std::vector<double> freq;
    std::vector<std::complex<double>> H;
};

/**
 * Komplex FDW (Karjalainen & Paatero 2001 elve, a computeFdw alapján): minden log-rácsponton a fő csúcs után
 * cycles/f hosszú Hann-félablak, előtte ugyanekkora felfutás (a rendelkezésre álló IR elejéig).
 */
inline ComplexFdwResult computeFdwComplex(const std::vector<float>& ir, double peakPos, uint32_t sr, double cycles,
                                          double fMin = kExcessFMinHz, double fMax = kExcessFMaxHz,
                                          int ppo = kExcessPpo) {
    ComplexFdwResult r;
    if (ir.size() < 2 || sr == 0 || !std::isfinite(peakPos) || peakPos < 0.0 ||
        peakPos >= static_cast<double>(ir.size()) || !std::isfinite(cycles) || cycles <= 0.0)
        return r;
    r.freq = phase_detail::logGrid(fMin, fMax, ppo, sr);
    if (r.freq.empty()) return r;
    const double avail = static_cast<double>(ir.size() - 1) - peakPos;
    if (avail <= 0.0) return r;
    const size_t cnt = r.freq.size();
    r.H.resize(cnt, std::complex<double>(0.0, 0.0));
    for (size_t i = 0; i < cnt; ++i) {
        const double f = r.freq[i];
        const double right = (std::min)(cycles * sr / f, avail);
        const double left = (std::min)(right, peakPos);
        const size_t n0 = static_cast<size_t>(std::ceil(peakPos - left));
        const size_t n1 = (std::min)(ir.size() - 1, static_cast<size_t>(std::floor(peakPos + right)));
        const double w = 2.0 * M_PI * f / sr;
        const std::complex<double> step = std::polar(1.0, -w);
        std::complex<double> e = std::polar(1.0, -w * (static_cast<double>(n0) - peakPos));
        std::complex<double> sum(0.0, 0.0);
        for (size_t nIdx = n0, c = 0; nIdx <= n1; ++nIdx, ++c) {
            if (c == 4096) {   // a forgató kerekítési hibájának korlátozása
                e = std::polar(1.0, -w * (static_cast<double>(nIdx) - peakPos));
                c = 0;
            }
            const double g = fdwWeight(static_cast<double>(nIdx) - peakPos, left, right);
            if (g > 0.0) sum += (g * static_cast<double>(ir[nIdx])) * e;
            e *= step;
        }
        r.H[i] = sum;
    }
    r.ok = true;
    return r;
}

/**
 * Log-frekvenciás rács → egyenletes FFT-binekre történő lineáris interpoláció (log2(f) mentén).
 * A rács szélein kívül a szélső értéket tartja; az eredmény hossza fftSize (Hermite-szimmetrikus valós amplitúdó).
 */
inline std::vector<std::complex<double>> interpLogMagToFftSpectrum(const std::vector<double>& grid,
                                                                   const std::vector<double>& magGrid,
                                                                   size_t fftSize, uint32_t sr) {
    std::vector<std::complex<double>> X;
    if (grid.size() < 2 || grid.size() != magGrid.size() || fftSize < 4 || (fftSize & (fftSize - 1)) != 0 || sr == 0)
        return X;
    const size_t half = fftSize / 2;
    const double binHz = static_cast<double>(sr) / static_cast<double>(fftSize);
    std::vector<double> logF(grid.size());
    for (size_t i = 0; i < grid.size(); ++i) logF[i] = std::log2(grid[i]);
    double peakMag = 0.0;
    for (double m : magGrid) peakMag = (std::max)(peakMag, m);
    if (!(peakMag > 0.0) || !std::isfinite(peakMag)) return X;
    const double floorMag = peakMag * kPhaseFloorRel;
    std::vector<double> logMag(grid.size());
    for (size_t i = 0; i < grid.size(); ++i) logMag[i] = std::log((std::max)(magGrid[i], floorMag));

    X.assign(fftSize, std::complex<double>(0.0, 0.0));
    size_t idx = 0;
    for (size_t k = 0; k <= half; ++k) {
        const double f = static_cast<double>(k) * binHz;
        double lm = logMag.front();
        if (f <= grid.front()) {
            lm = logMag.front();
        } else if (f >= grid.back()) {
            lm = logMag.back();
        } else {
            const double lf = std::log2(f);
            while (idx + 2 < grid.size() && grid[idx + 1] < f) ++idx;
            const double d = logF[idx + 1] - logF[idx];
            const double t = d > 1e-12 ? std::clamp((lf - logF[idx]) / d, 0.0, 1.0) : 0.0;
            lm = logMag[idx] + t * (logMag[idx + 1] - logMag[idx]);
        }
        const double m = std::exp(lm);
        X[k] = m;
        if (k > 0 && k < half) X[fftSize - k] = m;
    }
    return X;
}

namespace excess_detail {

/** Összefüggő igaz szakaszok kigyűjtése, amelyek szélessége legalább minSpanOct oktáv. */
inline std::vector<FreqBand> extractBands(const std::vector<double>& grid, const std::vector<uint8_t>& mask,
                                          double minSpanOct) {
    std::vector<FreqBand> out;
    const size_t n = grid.size();
    if (n == 0 || mask.size() != n) return out;
    size_t i = 0;
    while (i < n) {
        if (!mask[i]) { ++i; continue; }
        size_t j = i;
        while (j + 1 < n && mask[j + 1]) ++j;
        if (j > i && std::log2(grid[j] / grid[i]) >= minSpanOct)
            out.push_back({ grid[i], grid[j] });
        i = j + 1;
    }
    return out;
}

/** B1b: a maszk összes összefüggő igaz szakasza szélességi alsó határ nélkül (egyetlen rácspont is [f, f]). */
inline std::vector<FreqBand> maskRuns(const std::vector<double>& grid, const std::vector<uint8_t>& mask) {
    std::vector<FreqBand> out;
    const size_t n = grid.size();
    if (n == 0 || mask.size() != n) return out;
    size_t i = 0;
    while (i < n) {
        if (!mask[i]) { ++i; continue; }
        size_t j = i;
        while (j + 1 < n && mask[j + 1]) ++j;
        out.push_back({ grid[i], grid[j] });
        i = j + 1;
    }
    return out;
}

/** A rácsos fázisgörbe (radián) csoportkésleltetése (ms) középponti differenciával. */
inline std::vector<double> gridGroupDelayMsFromPhase(const std::vector<double>& grid,
                                                     const std::vector<double>& phaseRad) {
    const size_t n = grid.size();
    std::vector<double> gd(n, phase_detail::kNaN);
    if (n < 2) return gd;
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(phaseRad[i])) continue;
        const bool hasL = i > 0 && std::isfinite(phaseRad[i - 1]);
        const bool hasR = i + 1 < n && std::isfinite(phaseRad[i + 1]);
        double dPhi = 0.0, dF = 0.0;
        if (hasL && hasR) {
            dPhi = phaseRad[i + 1] - phaseRad[i - 1];
            dF = grid[i + 1] - grid[i - 1];
        } else if (hasR) {
            dPhi = phaseRad[i + 1] - phaseRad[i];
            dF = grid[i + 1] - grid[i];
        } else if (hasL) {
            dPhi = phaseRad[i] - phaseRad[i - 1];
            dF = grid[i] - grid[i - 1];
        } else {
            continue;
        }
        if (dF > 0.0) gd[i] = -(dPhi / (2.0 * M_PI * dF)) * 1000.0;
    }
    return gd;
}

/**
 * A fázorátlagból számolt csoportkésleltetés (ms): a szomszédos fázorok szögeinek különbségével,
 * amely ugrásmentes és független a korábbi fáziskibontástól.
 */
inline std::vector<double> gridGroupDelayMsFromPhasor(const std::vector<double>& grid,
                                                      const std::vector<std::complex<double>>& phasor) {
    const size_t n = grid.size();
    std::vector<double> gd(n, phase_detail::kNaN);
    if (n < 2) return gd;
    auto ok = [](const std::complex<double>& z) {
        return std::isfinite(z.real()) && std::isfinite(z.imag()) && std::abs(z) > 1e-12;
    };
    for (size_t i = 0; i < n; ++i) {
        if (!ok(phasor[i])) continue;
        const bool hasL = i > 0 && ok(phasor[i - 1]);
        const bool hasR = i + 1 < n && ok(phasor[i + 1]);
        double dPhi = 0.0, dF = 0.0;
        if (hasL && hasR) {
            dPhi = std::arg(phasor[i + 1] * std::conj(phasor[i - 1]));
            dF = grid[i + 1] - grid[i - 1];
        } else if (hasR) {
            dPhi = std::arg(phasor[i + 1] * std::conj(phasor[i]));
            dF = grid[i + 1] - grid[i];
        } else if (hasL) {
            dPhi = std::arg(phasor[i] * std::conj(phasor[i - 1]));
            dF = grid[i] - grid[i - 1];
        } else {
            continue;
        }
        if (dF > 0.0) gd[i] = -(dPhi / (2.0 * M_PI * dF)) * 1000.0;
    }
    return gd;
}

/** A többletfázis és koherencia egy pont-halmazból (kihagyott index: skipIdx, −1 = egyik sem). */
struct PhasorStats {
    std::vector<std::complex<double>> meanPhasor;
    std::vector<double> coherence;
    std::vector<double> gdMs;
    std::vector<uint8_t> localOk;
};

inline PhasorStats evalSubset(const std::vector<double>& grid,
                              const std::vector<std::vector<std::complex<double>>>& unitEx,
                              const std::vector<uint8_t>& dipMask, int skipIdx,
                              double bandLoHz, double bandHiHz,
                              double rLo = kExcessCoherenceLo, double rHi = kExcessCoherenceHi,
                              double minGdMs = kExcessMinGdMs) {
    const size_t cnt = grid.size();
    const size_t nPts = unitEx.size();
    PhasorStats st;
    st.meanPhasor.assign(cnt, std::complex<double>(phase_detail::kNaN, phase_detail::kNaN));
    st.coherence.assign(cnt, phase_detail::kNaN);
    for (size_t j = 0; j < cnt; ++j) {
        std::complex<double> sum(0.0, 0.0);
        size_t valid = 0;
        for (size_t p = 0; p < nPts; ++p) {
            if (static_cast<int>(p) == skipIdx) continue;
            const auto& u = unitEx[p][j];
            if (std::isfinite(u.real()) && std::isfinite(u.imag())) {
                sum += u;
                ++valid;
            }
        }
        if (valid == 0) continue;
        const std::complex<double> m = sum / static_cast<double>(valid);
        st.meanPhasor[j] = m;
        st.coherence[j] = std::clamp(std::abs(m), 0.0, 1.0);
    }
    st.gdMs = gridGroupDelayMsFromPhasor(grid, st.meanPhasor);
    st.localOk.assign(cnt, 0);
    for (size_t j = 0; j < cnt; ++j) {
        const double f = grid[j];
        if (f < bandLoHz || f > bandHiHz) continue;
        if (dipMask[j]) continue;
        const double r = st.coherence[j];
        const double gd = st.gdMs[j];
        if (!std::isfinite(r) || !std::isfinite(gd)) continue;
        const double rThr = f > kExcessCoherenceSplitHz ? rHi : rLo;
        if (r < rThr) continue;
        if (std::fabs(gd) < minGdMs) continue;
        st.localOk[j] = 1;
    }
    return st;
}

/**
 * B1c: a nyers sávok stabilak-e egy kisebb sávlistához képest. Egy nyers sáv stabil, ha a vele átfedő sávok együtt
 * legalább kExcessLooMinKeep részét (oktávban) lefedik, és a legalsó / legfelső átfedő sáv széle legfeljebb
 * kExcessLooMaxEdgeOct oktávval van beljebb a nyers sáv szélénél.
 */
inline bool bandsStable(const std::vector<FreqBand>& raw, const std::vector<FreqBand>& got) {
    constexpr double kEps = 1e-9;
    for (const auto& r : raw) {
        const double width = std::log2(r.hiHz / r.loHz);
        if (!(width > 0.0)) continue;
        double covered = 0.0;
        double lo = std::numeric_limits<double>::infinity();
        double hi = 0.0;
        for (const auto& g : got) {
            const double a = (std::max)(g.loHz, r.loHz);
            const double b = (std::min)(g.hiHz, r.hiHz);
            if (!(b > a)) continue;
            covered += std::log2(b / a);
            lo = (std::min)(lo, a);
            hi = (std::max)(hi, b);
        }
        if (!(covered > 0.0)) return false;
        if (covered / width < kExcessLooMinKeep - kEps) return false;
        if (std::log2(lo / r.loHz) > kExcessLooMaxEdgeOct + kEps) return false;
        if (std::log2(r.hiHz / hi) > kExcessLooMaxEdgeOct + kEps) return false;
    }
    return true;
}

}  // namespace excess_detail

/**
 * Több mérési pont közös többletfázisának elemzése egy csatornán.
 * A pontonkénti eredmény: komplex FDW (6 ciklus, 96 pont/oktáv) → minimálfázis az FDW-amplitúdóból →
 * kibontott többletfázis a 2–5 kHz-es átlagos többlet-csoportkésleltetés (tiszta késés) levonásával →
 * völgymaszk → fázorátlag, koherencia, körszórás → javítható sáv és leave-one-out ellenőrzés.
 */
inline ExcessCommonResult computeExcessCommon(const std::vector<ExcessPointInput>& points, uint32_t sr,
                                              const ExcessCommonParams& params = {}) {
    using phase_detail::kNaN;
    ExcessCommonResult res;
    if (sr == 0 || params.ppo <= 0) return res;

    // Érvényes (nem üres IR-es) pontok összegyűjtése
    std::vector<const ExcessPointInput*> validPts;
    validPts.reserve(points.size());
    size_t maxIrLen = 0;
    for (const auto& pt : points) {
        if (pt.ir.size() < 2 || !std::isfinite(pt.peak) || pt.peak < 0.0 ||
            pt.peak >= static_cast<double>(pt.ir.size()))
            continue;
        validPts.push_back(&pt);
        maxIrLen = (std::max)(maxIrLen, pt.ir.size());
        res.pointIds.push_back(pt.pointId);
    }
    if (validPts.size() < kExcessMinPoints) {
        res.notEnoughPoints = true;
        return res;
    }

    const double cycles = std::isfinite(params.cycles)
                              ? std::clamp(params.cycles, kExcessMinCycles, kExcessMaxCycles)
                              : kExcessDefaultCycles;
    double bandLo = std::isfinite(params.bandLoHz)
                        ? std::clamp(params.bandLoHz, kExcessMinBandLoHz, kExcessMaxBandHiHz)
                        : kExcessDefaultBandLoHz;
    // Rövid sweep: a sweep 10 Hz-es széle 30 Hz alatt elrontja a csoportkésést. Az ismeretlen hosszt (0) nem emeljük.
    // A 0,01 s-os tűrés a tárolt float hossz kerekítése miatt kell (a gui5 pontosan 3 s-ot küld).
    for (const ExcessPointInput* pt : validPts) {
        if (pt->sweepSec > 0.0 && pt->sweepSec < kExcessShortSweepSec - 0.01) {
            bandLo = (std::max)(bandLo, kExcessShortSweepBandLoHz);
            break;
        }
    }
    const double bandHi = std::isfinite(params.bandHiHz)
                              ? std::clamp(params.bandHiHz, kExcessMinBandLoHz, kExcessMaxBandHiHz)
                              : kExcessDefaultBandHiHz;
    if (!(bandHi > bandLo)) return res;
    res.usedCycles = cycles;
    res.usedBandLoHz = bandLo;
    res.usedBandHiHz = bandHi;

    const std::vector<double> grid = phase_detail::logGrid(params.fMinHz, params.fMaxHz, params.ppo, sr);
    if (grid.size() < 4) return res;
    const size_t cnt = grid.size();
    const size_t nPts = validPts.size();
    const size_t fftSize = phaseFftSize(maxIrLen);
    const size_t halfFft = fftSize / 2;
    const double binHz = static_cast<double>(sr) / static_cast<double>(fftSize);

    // 1. Pontonkénti komplex FDW, minimálfázis, kibontott többletfázis és tiszta késés levonása
    std::vector<std::vector<double>> magNorm(nPts, std::vector<double>(cnt, 0.0));
    std::vector<std::vector<std::complex<double>>> unitEx(
        nPts, std::vector<std::complex<double>>(cnt, std::complex<double>(kNaN, kNaN)));

    for (size_t p = 0; p < nPts; ++p) {
        const ExcessPointInput& pt = *validPts[p];
        const ComplexFdwResult fdw = computeFdwComplex(pt.ir, pt.peak, sr, cycles, params.fMinHz, params.fMaxHz,
                                                       params.ppo);
        if (!fdw.ok || fdw.H.size() != cnt) return res;

        std::vector<double> mag(cnt);
        double maxMag = 0.0;
        for (size_t j = 0; j < cnt; ++j) {
            mag[j] = std::abs(fdw.H[j]);
            maxMag = (std::max)(maxMag, mag[j]);
        }
        if (!(maxMag > 0.0) || !std::isfinite(maxMag)) return res;

        // Középsávra normált amplitúdó a többpontos völgymaszk átlagolásához
        double refPow = 0.0;
        size_t refN = 0;
        for (size_t j = 0; j < cnt; ++j) {
            if (grid[j] >= 300.0 && grid[j] <= 3000.0 && mag[j] > 0.0) {
                refPow += mag[j] * mag[j];
                ++refN;
            }
        }
        const double refScale = (refN > 0 && refPow > 0.0) ? std::sqrt(refPow / static_cast<double>(refN)) : maxMag;
        for (size_t j = 0; j < cnt; ++j) magNorm[p][j] = mag[j] / refScale;

        // Minimálfázis az FDW-amplitúdóból (log-rács → FFT-binek → meglévő kepsztrum)
        const std::vector<std::complex<double>> X = interpLogMagToFftSpectrum(grid, mag, fftSize, sr);
        if (X.empty()) return res;
        const PhaseBand validBand = pt.sweepSec > 0.0 ? sweepValidBand(pt.sweepSec) : PhaseBand{};
        const MinPhaseSpectrum mp = minimumPhaseSpectrum(X, sr, validBand.lo, validBand.hi);
        if (mp.phase.empty()) return res;

        // Többletfázis kibontása (radián)
        std::vector<double> phiEx(cnt, kNaN);
        const double minMag = maxMag * std::sqrt(kPhaseNullRel);
        double offset = 0.0, prev = kNaN;
        for (size_t j = 0; j < cnt; ++j) {
            if (!(mag[j] > minMag)) continue;
            // A minimálfázis lineáris interpolációja az FFT-binekből
            const double binPos = std::clamp(grid[j] / binHz, 0.0, static_cast<double>(halfFft));
            const size_t k0 = static_cast<size_t>(std::floor(binPos));
            const size_t k1 = (std::min)(halfFft, k0 + 1);
            const double t = binPos - static_cast<double>(k0);
            const double phiMin = mp.phase[k0] + t * (mp.phase[k1] - mp.phase[k0]);
            const double wrapped = std::arg(fdw.H[j] * std::polar(1.0, -phiMin));
            if (std::isfinite(prev)) {
                const double d = wrapped - prev;
                if (d > M_PI) offset -= 2.0 * M_PI * std::ceil((d - M_PI) / (2.0 * M_PI));
                else if (d < -M_PI) offset += 2.0 * M_PI * std::ceil((-d - M_PI) / (2.0 * M_PI));
            }
            prev = wrapped;
            phiEx[j] = wrapped + offset;
        }

        // Tiszta késés levonása: a többlet-csoportkésleltetés átlaga 2–5 kHz között 0 legyen
        const std::vector<double> gdPtMs = excess_detail::gridGroupDelayMsFromPhase(grid, phiEx);
        double gdSumSec = 0.0;
        size_t gdCount = 0;
        for (size_t j = 0; j < cnt; ++j) {
            if (grid[j] >= kExcessDelayFitLoHz && grid[j] <= kExcessDelayFitHiHz && std::isfinite(gdPtMs[j])) {
                gdSumSec += gdPtMs[j] * 1e-3;
                ++gdCount;
            }
        }
        const double delayFitSec = gdCount > 0 ? gdSumSec / static_cast<double>(gdCount) : 0.0;
        for (size_t j = 0; j < cnt; ++j) {
            if (!std::isfinite(phiEx[j])) continue;
            const double corrected = phiEx[j] + 2.0 * M_PI * grid[j] * delayFitSec;
            unitEx[p][j] = std::polar(1.0, corrected);
        }
    }

    // 2. Völgymaszk: az átlagos amplitúdó ≥ 6 dB-lel az 1 oktávra simított alatt → ±1/6 oktáv kimaszkolva
    std::vector<FreqPoint> avgSpec(cnt);
    for (size_t j = 0; j < cnt; ++j) {
        double pSum = 0.0;
        for (size_t p = 0; p < nPts; ++p) pSum += magNorm[p][j] * magNorm[p][j];
        const double pAvg = pSum / static_cast<double>(nPts);
        avgSpec[j] = { static_cast<float>(grid[j]), static_cast<float>(10.0 * std::log10((std::max)(pAvg, 1e-24))), 0.0f };
    }
    const std::vector<FreqPoint> smoothed = smoothSpectrum(avgSpec, static_cast<int>(kExcessDipSmoothOct));
    res.dipMask.assign(cnt, 0);
    for (size_t j = 0; j < cnt; ++j) {
        if (static_cast<double>(avgSpec[j].magDb) - static_cast<double>(smoothed[j].magDb) <= -kExcessDipDepthDb) {
            const double lf0 = std::log2(grid[j]);
            for (size_t k = 0; k < cnt; ++k) {
                if (std::fabs(std::log2(grid[k]) - lf0) <= kExcessDipMaskHalfOct) res.dipMask[k] = 1;
            }
        }
    }

    // 3. Közös rész (összes pont)
    const excess_detail::PhasorStats full =
        excess_detail::evalSubset(grid, unitEx, res.dipMask, -1, bandLo, bandHi);

    res.freq.resize(cnt);
    res.excessDeg.assign(cnt, std::numeric_limits<float>::quiet_NaN());
    res.excessGdMs.assign(cnt, std::numeric_limits<float>::quiet_NaN());
    res.spreadDeg.assign(cnt, std::numeric_limits<float>::quiet_NaN());
    res.coherence.assign(cnt, std::numeric_limits<float>::quiet_NaN());

    std::vector<float> wrappedDeg(cnt, std::numeric_limits<float>::quiet_NaN());
    const double toDeg = 180.0 / M_PI;
    for (size_t j = 0; j < cnt; ++j) {
        res.freq[j] = static_cast<float>(grid[j]);
        const double r = full.coherence[j];
        if (std::isfinite(r)) {
            res.coherence[j] = static_cast<float>(r);
            const double spreadRad = r >= 1.0 ? 0.0 : (r <= 1e-12 ? M_PI : std::sqrt(-2.0 * std::log(r)));
            res.spreadDeg[j] = static_cast<float>(spreadRad * toDeg);
            wrappedDeg[j] = static_cast<float>(std::arg(full.meanPhasor[j]) * toDeg);
        }
        if (std::isfinite(full.gdMs[j])) res.excessGdMs[j] = static_cast<float>(full.gdMs[j]);
    }
    res.excessDeg = phase_detail::unwrapGridDeg(wrappedDeg);

    // 4. Leave-one-out (B1c): a teljes halmaz szigorú küszöbökkel dönt (nyers sávok); minden pont egyszeri
    //    kihagyásakor a maradék lazább küszöbökkel (hiszterézis). A correctable a teljes halmaz és minden kihagyás
    //    metszete; a loo_ok azt mondja, hogy minden kihagyásnál minden nyers sáv tűrésen belül megmaradt.
    res.rawCorrectable = excess_detail::extractBands(grid, full.localOk, kExcessMinSpanOct);
    std::vector<uint8_t> looMask = full.localOk;
    std::vector<uint8_t> subMask(cnt, 0);
    for (size_t skip = 0; skip < nPts; ++skip) {
        const excess_detail::PhasorStats sub =
            excess_detail::evalSubset(grid, unitEx, res.dipMask, static_cast<int>(skip), bandLo, bandHi,
                                      kExcessLooCoherenceLo, kExcessLooCoherenceHi, kExcessLooMinGdMs);
        for (size_t j = 0; j < cnt; ++j) {
            subMask[j] = (full.localOk[j] && sub.localOk[j]) ? 1 : 0;
            if (!sub.localOk[j]) looMask[j] = 0;
        }
        const std::vector<FreqBand> subBands = excess_detail::extractBands(grid, subMask, kExcessMinSpanOct);
        if (!excess_detail::bandsStable(res.rawCorrectable, subBands))
            res.looFailIds.push_back(validPts[skip]->pointId);
    }
    res.dipBands = excess_detail::maskRuns(grid, res.dipMask);
    res.correctable = excess_detail::extractBands(grid, looMask, kExcessMinSpanOct);
    res.looOk = res.looFailIds.empty();

    res.ok = true;
    return res;
}

}  // namespace aqulify::room
