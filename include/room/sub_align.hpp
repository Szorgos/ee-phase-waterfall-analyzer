#pragma once
/**
 * @file sub_align.hpp
 * @brief 2.1 mélynyomó-illesztés, L1: a számoló motor (platformfüggetlen, felület és protokoll nélkül).
 *
 * Egy mikrofonhely, egy mélynyomó. Két felhasználói helyzetre számol:
 *   - A) Egy sztereó kimenet, a mélynyomó a saját gombjaival vág: a hangfalak és a mélynyomó két külön felvétel,
 *     ezért a köztük lévő fázis NEM ismert. Fázist nem számol és nem állít: a várható görbe sáv (legjobb eset:
 *     azonos fázis, A + B; legrosszabb eset: ellentétes fázis, |A − B|), a célfüggvény az energiaösszeggel
 *     (√(A² + B²)) dolgozik. A 0°/180° állásról külön függvény dönt két együtt mért szintgörbéből.
 *   - B) Külön kimenet (aktív keresztváltó): három komplex válaszból (bal, jobb, mélynyomó) közös időalapon, a motor
 *     meglévő Linkwitz–Riley szűrőivel (ee_analyzer::multiout::LinkwitzRiley, 12 / 24 / 48 dB/okt), szinttel,
 *     polaritással és késleltetéssel számolja a közös összeget.
 *
 * Tartalmazza továbbá:
 *   - a hangfal alsó határának becslését (−6 dB pont + meredekség-ellenőrzés a szobamódusok kiszűrésére; a
 *     torzításmérés / THD ebben a lépésben szándékosan nincs benne);
 *   - a némítás-ellenőrzést az A) úthoz (középsáv legalább 15 dB-lel halkuljon, mélynyomó-ottfelejtés 3 dB-en belül,
 *     jel-zaj viszony legalább 12 dB).
 *
 * Csak háttérszálon hívható (foglal). A valós idejű hangszálhoz nincs köze.
 */

#include "../multi_output.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aqulify::room {

// --- Állandók (a 2.1 illesztési terv 3–4. pontja szerint) ---

constexpr double kSubAlignDefaultMaxFcHz = 70.0;    // alapértelmezett felső vágási korlát (Hz)
constexpr double kSubAlignMinFcFloorHz = 35.0;      // a keresett vágási pont alsó határa (Hz)
constexpr double kSubAlignMaxBoostCapDb = 6.0;      // a mélynyomó emelésének abszolút felső korlátja (dB)
constexpr double kSubAlignMinGainDefaultDb = -12.0; // a keresett csillapítás alsó határa (dB)
constexpr double kSubAlignMaxDelayDefaultMs = 25.0; // késleltetés keresési határa (±ms)

constexpr double kSubAlignProtectWeight = 2.5;      // λ_kímél (dB): a hangfal alsó határa alatti vágás büntetése
constexpr double kSubAlignBoostWeight = 0.15;       // λ_szint: a pozitív szub-emelés büntetése
constexpr double kSubAlignValleyDepthDb = 10.0;     // közös szobakioltás mélysége az 1 oktávos átlaghoz képest (dB)
constexpr double kSubAlignValleyWeight = 0.1;       // v_k súly a közös szobakioltásoknál
constexpr double kSubAlignTransitionWeight = 2.0;   // w_k súly az átmeneti sávban (0,6·fc .. 1,6·fc)
constexpr double kSubAlignMaxWorseThanBaseDb = 0.1; // ennél többel rosszabb javaslatot nem ad a kiindulásnál (B út)
constexpr double kSubAlignMinImproveDb = 0.3;       // A út: egy javaslat csak akkor ajánlott, ha legalább ennyivel jobb a kiindulásnál

constexpr double kSubAlignMinSnrDb = 12.0;          // minimális jel-zaj viszony a némítás-ellenőrzéshez (dB)
constexpr double kSubAlignMainsMuteDropDb = 15.0;   // elvárt középsáv-csökkenés (300–3000 Hz) a szub-mérésnél (dB)
constexpr double kSubAlignForgotSubDiffDb = 3.0;    // 25–55 Hz eltérési határ ottfelejtett mélynyomóhoz (dB)
constexpr double kSubAlignPolarityMinDiffDb = 1.5;  // ennyi dB különbségtől biztos a 0°/180° döntés
constexpr double kSubAlignSteepSlopeDbPerOct = 12.0;// doboz-esés meredekségi küszöbe (dB/okt)
constexpr size_t kSubAlignMinPoints = 5;            // minimális frekvenciapont-szám

// --- Eredménystruktúrák ---

/** A hangfal alsó határának becslése (−6 dB pont és meredekség). */
struct SpeakerCutoffResult {
    bool ok = false;
    std::string error;           // "EMPTY_INPUT" | "SIZE_MISMATCH" | "TOO_FEW_POINTS" | "NON_FINITE" | "BAD_FREQ_GRID"
    double lowCutoffHz = 0.0;    // becsült alsó határ (Hz)
    double midRefDb = 0.0;       // 300–3000 Hz (vagy rendelkezésre álló felső sáv) referenciaszintje (dB)
    double slopeDbPerOct = 0.0;  // az alsó határ alatti esés meredeksége (dB/okt, pozitív = esik)
    bool steepRolloff = false;   // igaz, ha a meredekség legalább 12 dB/okt (valódi doboz-esés)
};

/** A némítás-ellenőrzés eredménykódja az A) úthoz. */
enum class IsolationStatus {
    Ok = 0,
    SubStillPlaying = 1,
    MainsStillPlaying = 2,
    TooNoisy = 3,
    BadInput = 4
};

inline const char* isolationStatusName(IsolationStatus s) {
    switch (s) {
        case IsolationStatus::Ok: return "ok";
        case IsolationStatus::SubStillPlaying: return "sub_still_playing";
        case IsolationStatus::MainsStillPlaying: return "mains_still_playing";
        case IsolationStatus::TooNoisy: return "too_noisy";
        case IsolationStatus::BadInput: return "bad_input";
    }
    return "bad_input";
}

struct IsolationCheckResult {
    bool ok = false;             // csak IsolationStatus::Ok esetén igaz
    IsolationStatus status = IsolationStatus::BadInput;
    std::string error;           // "OK" | "SUB_STILL_PLAYING" | "MAINS_STILL_PLAYING" | "TOO_NOISY" | "BAD_INPUT"
    double mainsMidDb = 0.0;     // hangfal-mérés 300–3000 Hz átlaga (dB)
    double subMidDb = 0.0;       // mélynyomó-mérés 300–3000 Hz átlaga (dB)
    double midDropDb = 0.0;      // mainsMidDb − subMidDb (dB)
    double mainsDeepBassDb = 0.0;// hangfal-mérés 25–55 Hz átlaga (dB)
    double subDeepBassDb = 0.0;  // mélynyomó-mérés 25–55 Hz átlaga (dB)
    double deepBassDiffDb = 0.0; // subDeepBassDb − mainsDeepBassDb (dB)
    double mainsSnrDb = 0.0;
    double subSnrDb = 0.0;
};

/** A 0°/180° polaritás-döntés eredménye két együtt mért görbéből (A út). */
enum class PolarityDecision {
    Indeterminate = 0,
    Deg0 = 1,
    Deg180 = 2,
    BadInput = 3
};

struct PolarityCheckResult {
    bool ok = false;             // true, ha a bemenet érvényes (Indeterminate esetén is true)
    PolarityDecision decision = PolarityDecision::BadInput;
    std::string error;           // "" | "EMPTY_INPUT" | "SIZE_MISMATCH" | "NON_FINITE" | "BAD_FREQ_GRID" | "BAD_PARAMS" | "NO_POINTS_IN_BAND"
    double mean0Db = 0.0;        // 0°-os görbe átlaga a vágás körüli sávban (dB)
    double mean180Db = 0.0;      // 180°-os görbe átlaga a vágás körüli sávban (dB)
    double diffDb = 0.0;         // mean0Db − mean180Db (pozitív: 0° erősebb)
    double minDiffDb = kSubAlignPolarityMinDiffDb;
};

/** Közös konfiguráció az A) és B) úthoz. */
struct SubAlignConfig {
    double sampleRate = 48000.0;
    double maxCrossoverHz = kSubAlignDefaultMaxFcHz;  // felső vágási korlát (Hz), a javaslat soha nem lépi át
    double speakerLowCutoffHz = 0.0;                  // f_alsó (Hz); <= 0 esetén nincs kímélő küszöb
    double minGainDb = kSubAlignMinGainDefaultDb;     // keresett mélynyomó-szint alsó határa (dB)
    double maxBoostDb = kSubAlignMaxBoostCapDb;       // felső határa (dB), belsőleg max +6 dB-re vágva
    double maxDelayMs = kSubAlignMaxDelayDefaultMs;   // B) út késleltetési határa (±ms)
    double subCurrentCutoffHz = 0.0;                  // A) út: a szub jelenlegi vágása (<= 0: becsüli)
    int subCurrentSlopeDbPerOct = 12;                 // A) út: a szub jelenlegi meredeksége (12 / 24 / 48)
    std::vector<int> subSlopesDbPerOct = { 12 };      // A) út: a szubon beállítható meredekségek (12 / 24 / 48)
    std::vector<double> targetDb;                     // célgörbe a freq rácson (üres: 0 dB sík)
};

/** B) út (aktív keresztváltó) egy javaslata. */
struct SubAlignProposalB {
    std::string id;              // "recommended" | "steep" | "gentle"
    double crossoverHz = 0.0;
    int slopeDbPerOct = 24;      // 12 / 24 / 48
    double subGainDb = 0.0;      // mélynyomó erősítése (dB, legfeljebb +6 dB)
    double satDelayMs = 0.0;     // hangfalak késleltetése (ms, >= 0)
    double subDelayMs = 0.0;     // mélynyomó késleltetése (ms, >= 0)
    bool subInvert = false;      // true: fordított polaritás a mélynyomón (180°)
    double rmsDb = 0.0;          // súlyozott RMS-hiba a célgörbéhez (dB)
    double cost = 0.0;           // teljes célfüggvény (RMS + büntetések)
    double offsetDb = 0.0;       // g_0 illesztett szinteltolás (dB)
    std::vector<double> sumMagDb;// 1/6 oktávra simított közös görbe a teljes freq rácson (dB)
};

struct SubAlignResultB {
    bool ok = false;
    std::string error;
    bool noBetterFound = false;    // igaz, ha egyik jelölt sem marad a kiindulás + 0,1 dB határán belül
    bool cutoffAboveLimit = false; // igaz, ha f_alsó > maxCrossoverHz
    double speakerLowCutoffHz = 0.0;
    double evalLoHz = 0.0;
    double evalHiHz = 0.0;
    double baselineRmsDb = 0.0;
    std::vector<double> baselineSumDb;
    std::vector<SubAlignProposalB> proposals;
};

/** A) út (saját gombos mélynyomó) egy javaslata. */
struct SubAlignProposalA {
    std::string id;                   // "recommended" | "alt_low" | "alt_high"
    double crossoverHz = 0.0;
    int subSlopeDbPerOct = 12;        // a mélynyomó meredeksége ennél a javaslatnál (12 / 24 / 48 dB/okt)
    double subGainDeltaDb = 0.0;      // javasolt szintváltoztatás a jelenlegihez képest (dB, max +6 dB)
    double rmsDb = 0.0;               // energiaösszeg súlyozott RMS-hibája (dB)
    double baselineRmsDb = 0.0;       // a kiindulás RMS-hibája ugyanezzel a (crossoverHz körüli) súlyozással (dB)
    double cost = 0.0;                // teljes célfüggvény
    double offsetDb = 0.0;            // g_0 illesztett szinteltolás (dB)
    std::vector<double> energySumDb;  // 1/6 oktávra simított energiaösszeg (dB)
    std::vector<double> bandBestDb;   // 1/6 oktávra simított legjobb eset (azonos fázis, dB)
    std::vector<double> bandWorstDb;  // 1/6 oktávra simított legrosszabb eset (ellentétes fázis, dB)
    std::vector<double> bandBestRawDb;// simítatlan legjobb eset (dB)
    std::vector<double> bandWorstRawDb;// simítatlan legrosszabb eset (dB)
};

struct SubAlignResultA {
    bool ok = false;
    std::string error;
    bool noBetterFound = false;
    bool cutoffAboveLimit = false;
    double speakerLowCutoffHz = 0.0;
    double estimatedSubCutoffHz = 0.0;
    double evalLoHz = 0.0;
    double evalHiHz = 0.0;
    double baselineRmsDb = 0.0;
    double baselineOffsetDb = 0.0;            // a kiindulás illesztett szinteltolása a célhoz képest (dB)
    std::vector<double> satDb;                // a hangfalak mért görbéje, 1/6 oktávra simítva (dB)
    std::vector<double> subDb;                // a mélynyomó mért görbéje, 1/6 oktávra simítva (dB)
    std::vector<double> baselineEnergySumDb;
    std::vector<SubAlignProposalA> proposals;
};

// --- Belső segédfüggvények ---

namespace sub_align_detail {

constexpr double kTwoPi = 2.0 * M_PI;
constexpr double kPowerFloor = 1e-24;
constexpr double kAmpFloor = 1e-12;

inline bool isFiniteComplex(const std::complex<double>& z) {
    return std::isfinite(z.real()) && std::isfinite(z.imag());
}

inline std::string validateFreqGrid(const std::vector<double>& freq) {
    if (freq.empty()) return "EMPTY_INPUT";
    if (freq.size() < kSubAlignMinPoints) return "TOO_FEW_POINTS";
    for (size_t i = 0; i < freq.size(); ++i) {
        if (!std::isfinite(freq[i])) return "NON_FINITE";
        if (!(freq[i] > 0.0)) return "BAD_FREQ_GRID";
        if (i > 0 && !(freq[i] > freq[i - 1])) return "BAD_FREQ_GRID";
    }
    return {};
}

inline bool allFinite(const std::vector<double>& v) {
    for (double x : v) {
        if (!std::isfinite(x)) return false;
    }
    return true;
}

inline bool allFiniteComplex(const std::vector<std::complex<double>>& v) {
    for (const auto& z : v) {
        if (!isFiniteComplex(z)) return false;
    }
    return true;
}

/**
 * Előre kiszámolt sávos súlymátrix háromszög alakú log-frekvenciás energiasimításhoz (1/N oktáv).
 * Ugyanazt a háromszög-súlyozást használja, mint a smoothing.hpp smoothSpectrum függvénye.
 */
struct SmoothMatrix {
    size_t n = 0;
    std::vector<size_t> rowBegin;
    std::vector<size_t> rowEnd;
    std::vector<size_t> colIdx;
    std::vector<double> weight;

    void build(const std::vector<double>& freq, double octaveFraction) {
        n = freq.size();
        rowBegin.assign(n, 0);
        rowEnd.assign(n, 0);
        colIdx.clear();
        weight.clear();
        if (n == 0) return;

        std::vector<double> logF(n);
        for (size_t i = 0; i < n; ++i) logF[i] = std::log2(freq[i]);
        const double halfOct = (octaveFraction > 0.0) ? (0.5 / octaveFraction) : 0.0;

        for (size_t i = 0; i < n; ++i) {
            rowBegin[i] = colIdx.size();
            if (!(halfOct > 1e-12)) {
                colIdx.push_back(i);
                weight.push_back(1.0);
                rowEnd[i] = colIdx.size();
                continue;
            }
            const double lo = logF[i] - halfOct;
            const double hi = logF[i] + halfOct;
            double sumW = 0.0;
            const size_t start = colIdx.size();
            for (size_t k = 0; k < n; ++k) {
                if (logF[k] >= lo && logF[k] <= hi) {
                    const double w = std::max(0.0, 1.0 - std::fabs(logF[k] - logF[i]) / halfOct);
                    if (w > 0.0) {
                        colIdx.push_back(k);
                        weight.push_back(w);
                        sumW += w;
                    }
                }
            }
            if (sumW > 1e-12) {
                const double inv = 1.0 / sumW;
                for (size_t idx = start; idx < colIdx.size(); ++idx) weight[idx] *= inv;
            } else {
                colIdx.push_back(i);
                weight.push_back(1.0);
            }
            rowEnd[i] = colIdx.size();
        }
    }

    /** Lineáris energiatömbből simított dB-görbe (a teljes rácson). */
    void applyPowerToDb(const std::vector<double>& power, std::vector<double>& outDb) const {
        outDb.resize(n);
        for (size_t i = 0; i < n; ++i) {
            double acc = 0.0;
            for (size_t idx = rowBegin[i]; idx < rowEnd[i]; ++idx) {
                acc += weight[idx] * power[colIdx[idx]];
            }
            outDb[i] = 10.0 * std::log10(std::max(kPowerFloor, acc));
        }
    }

    /** Lineáris energiatömbből simított dB-görbe csak a [iLo, iHi] index-tartományban. */
    void applyPowerToDbRange(const std::vector<double>& power, size_t iLo, size_t iHi,
                             std::vector<double>& outDb) const {
        for (size_t i = iLo; i <= iHi; ++i) {
            double acc = 0.0;
            for (size_t idx = rowBegin[i]; idx < rowEnd[i]; ++idx) {
                acc += weight[idx] * power[colIdx[idx]];
            }
            outDb[i] = 10.0 * std::log10(std::max(kPowerFloor, acc));
        }
    }
};

/** Átlagszint dB-ben (energiák átlagából) a [fLo, fHi] frekvenciatartományban. */
inline bool bandPowerMeanDb(const std::vector<double>& freq, const std::vector<double>& magDb,
                            double fLo, double fHi, double& outDb) {
    double sumP = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < freq.size(); ++i) {
        if (freq[i] >= fLo && freq[i] <= fHi) {
            sumP += std::pow(10.0, magDb[i] / 10.0);
            ++cnt;
        }
    }
    if (cnt == 0) return false;
    outDb = 10.0 * std::log10(std::max(kPowerFloor, sumP / static_cast<double>(cnt)));
    return true;
}

/** Átlagszint dB-ben (számtani átlag dB-ben) a [fLo, fHi] frekvenciatartományban. */
inline bool bandLinearMeanDb(const std::vector<double>& freq, const std::vector<double>& magDb,
                             double fLo, double fHi, double& outDb) {
    double sum = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < freq.size(); ++i) {
        if (freq[i] >= fLo && freq[i] <= fHi) {
            sum += magDb[i];
            ++cnt;
        }
    }
    if (cnt == 0) return false;
    outDb = sum / static_cast<double>(cnt);
    return true;
}

/**
 * Völgymaszk számítása: ahol mindkét külön mérés (hangfalak és mélynyomó) legalább 10 dB-lel a saját
 * 1 oktávos burkolója alatt van (nyersen vagy 1/6 oktávon), ott közös szobakioltásról van szó -> v_k = 0,1,
 * különben 1,0. A keskeny kioltásokat ±1/12 oktávra kiterjeszti, mert az 1/6 oktávos simítás ennyire szétkeni.
 */
inline std::vector<double> computeCommonValleyMask(const std::vector<double>& freq,
                                                   const std::vector<double>& satPower,
                                                   const std::vector<double>& subPower,
                                                   const SmoothMatrix& sm6) {
    const size_t n = freq.size();
    SmoothMatrix sm1;
    sm1.build(freq, 1.0);

    std::vector<double> sat6, sat1, sub6, sub1;
    sm6.applyPowerToDb(satPower, sat6);
    sm1.applyPowerToDb(satPower, sat1);
    sm6.applyPowerToDb(subPower, sub6);
    sm1.applyPowerToDb(subPower, sub1);

    std::vector<bool> coreDip(n, false);
    for (size_t i = 0; i < n; ++i) {
        const double satRaw = 10.0 * std::log10(std::max(kPowerFloor, satPower[i]));
        const double subRaw = 10.0 * std::log10(std::max(kPowerFloor, subPower[i]));
        const bool satDip = (sat1[i] - std::min(sat6[i], satRaw)) >= kSubAlignValleyDepthDb;
        const bool subDip = (sub1[i] - std::min(sub6[i], subRaw)) >= kSubAlignValleyDepthDb;
        if (satDip && subDip) coreDip[i] = true;
    }

    std::vector<double> mask(n, 1.0);
    const double coreSpread = std::pow(2.0, 1.0 / 12.0);
    const double skirtSpread = std::pow(2.0, 1.0 / 4.0);
    for (size_t i = 0; i < n; ++i) {
        if (!coreDip[i]) continue;
        const double cLo = freq[i] / coreSpread;
        const double cHi = freq[i] * coreSpread;
        const double sLo = freq[i] / skirtSpread;
        const double sHi = freq[i] * skirtSpread;
        for (size_t k = 0; k < n; ++k) {
            if (freq[k] >= cLo && freq[k] <= cHi) {
                mask[k] = kSubAlignValleyWeight;
            } else if (freq[k] >= sLo && freq[k] <= sHi) {
                // A közös szobakioltás szoknyáját is kimaszkoljuk, ha ott mindkét mérés legalább 3 dB-lel esik
                if ((sat1[k] - sat6[k]) >= 3.0 && (sub1[k] - sub6[k]) >= 3.0) {
                    mask[k] = kSubAlignValleyWeight;
                }
            }
        }
    }
    return mask;
}

/** A mélynyomó −6 dB-es alsó határának becslése az értékelési sáv aljához (20..45 Hz között). */
inline double estimateSubLowEdgeHz(const std::vector<double>& freq, const std::vector<double>& subPower,
                                   const SmoothMatrix& sm6) {
    std::vector<double> subDb;
    sm6.applyPowerToDb(subPower, subDb);
    double refDb = -120.0;
    if (!bandPowerMeanDb(freq, subDb, 30.0, 80.0, refDb)) {
        for (double v : subDb) refDb = std::max(refDb, v);
    }
    const double thresh = refDb - 6.0;
    double lowEdge = freq.front();
    for (size_t i = 0; i < freq.size(); ++i) {
        if (freq[i] > 80.0) break;
        if (subDb[i] >= thresh) {
            lowEdge = freq[i];
            break;
        }
    }
    return std::clamp(lowEdge, std::max(20.0, freq.front()), std::min(45.0, freq.back()));
}

/** A mélynyomó jelenlegi felső vágásának becslése az A) úthoz (a 30–70 Hz szintjéhez képest −3 dB pont). */
inline double estimateSubUpperCutoffHz(const std::vector<double>& freq, const std::vector<double>& subPower,
                                       const SmoothMatrix& sm6) {
    std::vector<double> subDb;
    sm6.applyPowerToDb(subPower, subDb);
    double refDb = -120.0;
    if (!bandPowerMeanDb(freq, subDb, 30.0, 70.0, refDb)) {
        if (!bandPowerMeanDb(freq, subDb, 20.0, 100.0, refDb)) return 120.0;
    }
    const double thresh = refDb - 3.0;
    // 45 Hz fölött keressük az első tartós esést −3 dB alá
    for (size_t i = 0; i < freq.size(); ++i) {
        if (freq[i] < 45.0) continue;
        if (subDb[i] <= thresh) {
            if (i > 0 && subDb[i - 1] > thresh) {
                const double t = (subDb[i - 1] - thresh) / std::max(1e-9, subDb[i - 1] - subDb[i]);
                const double logF = std::log2(freq[i - 1]) + t * (std::log2(freq[i]) - std::log2(freq[i - 1]));
                return std::clamp(std::pow(2.0, logF), 40.0, 250.0);
            }
            return std::clamp(freq[i], 40.0, 250.0);
        }
    }
    return std::clamp(freq.back(), 80.0, 250.0);
}

/**
 * Súlyozott RMS és szabad szinteltolás (g_0) számítása a [iLo, iHi] tartományban.
 * Átmeneti sáv (0,6·fc .. 1,6·fc): dupla súly (ha fc > 0).
 */
inline void computeWeightedRms(const std::vector<double>& freq, const std::vector<double>& curveDb,
                               const std::vector<double>& targetDb, const std::vector<double>& valleyMask,
                               size_t iLo, size_t iHi, double fc, double& outRmsDb, double& outOffsetDb) {
    const double transLo = 0.6 * fc;
    const double transHi = 1.6 * fc;
    double sumW = 0.0;
    double sumWDiff = 0.0;
    for (size_t i = iLo; i <= iHi; ++i) {
        const double wTrans = (fc > 0.0 && freq[i] >= transLo && freq[i] <= transHi) ? kSubAlignTransitionWeight : 1.0;
        // Közös szobakioltásnál a 2×-es átmeneti súly ne erősítse fel a völgyet
        const double w = (valleyMask[i] < 0.5) ? valleyMask[i] : wTrans;
        sumW += w;
        sumWDiff += w * (curveDb[i] - targetDb[i]);
    }
    if (!(sumW > 1e-12)) {
        outRmsDb = 0.0;
        outOffsetDb = 0.0;
        return;
    }
    const double g0 = sumWDiff / sumW;
    double sumWSq = 0.0;
    for (size_t i = iLo; i <= iHi; ++i) {
        const double wTrans = (fc > 0.0 && freq[i] >= transLo && freq[i] <= transHi) ? kSubAlignTransitionWeight : 1.0;
        const double w = (valleyMask[i] < 0.5) ? valleyMask[i] : wTrans;
        const double e = (curveDb[i] - targetDb[i]) - g0;
        sumWSq += w * e * e;
    }
    outOffsetDb = g0;
    outRmsDb = std::sqrt(sumWSq / sumW);
}

/** A terv 4.2 szerinti teljes célfüggvény: RMS + λ_kímél + λ_szint (+ LR2 kímélő eltérés, ha közel van az alsó határhoz). */
inline double computeTotalCost(double rmsDb, double fc, double speakerLowCutoffHz, double gainDb,
                               int slopeDbPerOct = 24) {
    double penProtect = 0.0;
    if (speakerLowCutoffHz > 0.0 && fc < speakerLowCutoffHz) {
        penProtect = kSubAlignProtectWeight * ((speakerLowCutoffHz - fc) / speakerLowCutoffHz);
    }
    // 12 dB/okt (LR2) kevésbé védi a hangfalat az alsó határa közelében, mint a 24/48 dB/okt:
    // azonos simaságnál a 24 dB/okt (LR4) élvez előnyt (terv 4.3).
    if (slopeDbPerOct == 12 && speakerLowCutoffHz > 0.0 && fc < 1.35 * speakerLowCutoffHz) {
        penProtect += 0.25;
    }
    const double penBoost = kSubAlignBoostWeight * std::max(0.0, gainDb);
    return rmsDb + penProtect + penBoost;
}

/** Analóg Butterworth aluláteresztő amplitúdómenete (csak nagyság); fc a −3 dB pont, a rend slopeDbPerOct / 6. */
inline double butterworthLpMag(double f, double fc, int slopeDbPerOct) {
    const double r = f / std::max(1e-6, fc);
    return 1.0 / std::sqrt(1.0 + std::pow(r, slopeDbPerOct / 3));   // 2 · rend = slope / 3
}

inline bool isSubSlope(int s) { return s == 12 || s == 24 || s == 48; }

/** Az értékelési sáv [iLo, iHi] indexeinek meghatározása. */
inline bool findEvalRange(const std::vector<double>& freq, double evalLoHz, double evalHiHz,
                          size_t& outLo, size_t& outHi) {
    bool found = false;
    outLo = 0;
    outHi = 0;
    for (size_t i = 0; i < freq.size(); ++i) {
        if (freq[i] >= evalLoHz && freq[i] <= evalHiHz) {
            if (!found) {
                outLo = i;
                found = true;
            }
            outHi = i;
        }
    }
    return found && (outHi > outLo);
}

/** Keresési [fMin, fMax] tartomány meghatározása (fMax-ot soha nem lépi túl). */
inline void computeFcBounds(const SubAlignConfig& cfg, double& outMin, double& outMax, bool& outAboveLimit) {
    outMax = cfg.maxCrossoverHz;
    outAboveLimit = (cfg.speakerLowCutoffHz > 0.0 && cfg.speakerLowCutoffHz > outMax);
    if (cfg.speakerLowCutoffHz > 0.0) {
        const double low = std::min(outMax, 0.85 * cfg.speakerLowCutoffHz);
        outMin = std::min(outMax, std::max(kSubAlignMinFcFloorHz, low));
    } else {
        outMin = std::min(outMax, kSubAlignMinFcFloorHz);
    }
}

/** Közös konfiguráció ellenőrzése. */
inline std::string validateConfig(const SubAlignConfig& cfg, size_t nFreq) {
    if (!std::isfinite(cfg.sampleRate) || !(cfg.sampleRate > 0.0)) return "BAD_PARAMS";
    if (!std::isfinite(cfg.maxCrossoverHz) || !(cfg.maxCrossoverHz >= 20.0) ||
        cfg.maxCrossoverHz >= 0.45 * cfg.sampleRate) {
        return "BAD_PARAMS";
    }
    if (!std::isfinite(cfg.speakerLowCutoffHz) || cfg.speakerLowCutoffHz < 0.0) return "BAD_PARAMS";
    if (!std::isfinite(cfg.minGainDb) || !std::isfinite(cfg.maxBoostDb)) return "BAD_PARAMS";
    const double effMaxBoost = std::min(cfg.maxBoostDb, kSubAlignMaxBoostCapDb);
    if (cfg.minGainDb > effMaxBoost) return "BAD_PARAMS";
    if (!std::isfinite(cfg.maxDelayMs) || cfg.maxDelayMs < 0.0 || cfg.maxDelayMs > 50.0) return "BAD_PARAMS";
    if (!std::isfinite(cfg.subCurrentCutoffHz) || cfg.subCurrentCutoffHz < 0.0) return "BAD_PARAMS";
    if (!cfg.targetDb.empty()) {
        if (cfg.targetDb.size() != nFreq) return "SIZE_MISMATCH";
        if (!allFinite(cfg.targetDb)) return "NON_FINITE";
    }
    return {};
}

} // namespace sub_align_detail

// ============================================================================
// 1. A hangfal alsó határa (−6 dB pont + meredekség-ellenőrzés, THD nélkül)
// ============================================================================

/**
 * A bal és jobb hangfal teljesítményátlagából (1/6 oktávra simítva) meghatározza a −6 dB-es alsó határt
 * a 300 Hz–3 kHz átlaghoz képest, és ellenőrzi az alatta lévő esés meredekségét (szobamódusok kiszűrése).
 * Ha a rács nem ér fel 300 Hz-ig, a 100–300 Hz (vagy a legfelső elérhető oktáv) átlagát használja referenciának.
 */
inline SpeakerCutoffResult estimateSpeakerLowCutoff(const std::vector<double>& freq,
                                                    const std::vector<double>& leftMagDb,
                                                    const std::vector<double>& rightMagDb) {
    SpeakerCutoffResult res;
    res.error = sub_align_detail::validateFreqGrid(freq);
    if (!res.error.empty()) return res;
    if (leftMagDb.size() != freq.size() || rightMagDb.size() != freq.size()) {
        res.error = "SIZE_MISMATCH";
        return res;
    }
    if (!sub_align_detail::allFinite(leftMagDb) || !sub_align_detail::allFinite(rightMagDb)) {
        res.error = "NON_FINITE";
        return res;
    }

    const size_t n = freq.size();
    std::vector<double> avgPower(n);
    for (size_t i = 0; i < n; ++i) {
        const double pL = std::pow(10.0, leftMagDb[i] / 10.0);
        const double pR = std::pow(10.0, rightMagDb[i] / 10.0);
        avgPower[i] = 0.5 * (pL + pR);
    }

    sub_align_detail::SmoothMatrix sm6, sm1;
    sm6.build(freq, 6.0);
    sm1.build(freq, 1.0);

    std::vector<double> db6, db1;
    sm6.applyPowerToDb(avgPower, db6);
    sm1.applyPowerToDb(avgPower, db1);

    // Referenciaszint: 300–3000 Hz átlag; ha nincs ott pont, 100–300 Hz; ha az sincs, a felső oktáv.
    double midRefDb = 0.0;
    if (!sub_align_detail::bandLinearMeanDb(freq, db6, 300.0, 3000.0, midRefDb)) {
        if (!sub_align_detail::bandLinearMeanDb(freq, db6, 100.0, 300.0, midRefDb)) {
            sub_align_detail::bandLinearMeanDb(freq, db6, freq.back() * 0.5, freq.back(), midRefDb);
        }
    }
    res.midRefDb = midRefDb;

    const double thresh = midRefDb - 6.0;
    // 100–300 Hz 1 oktávos burkoló referenciája a módus-ellenőrzéshez
    double envRefDb = midRefDb;
    sub_align_detail::bandLinearMeanDb(freq, db1, 100.0, 300.0, envRefDb);

    // A 300 Hz alatti tartomány felső indexe
    size_t maxIdx = 0;
    for (size_t i = 0; i < n; ++i) {
        if (freq[i] <= 300.0) maxIdx = i;
    }

    // Alulról felfelé keressük az első olyan pontot, ahol db6 >= thresh, ÉS nem izolált szobamódus
    // (egy izolált móduscsúcsnál a felette lévő 1/2 oktávban a szint visszazuhan thresh alá).
    size_t cutIdx = maxIdx;
    bool found = false;
    for (size_t i = 0; i <= maxIdx; ++i) {
        if (db6[i] < thresh) continue;
        // Ellenőrizzük a felette lévő [1,15·f .. 1,8·f] sávot (a 300 Hz határig)
        double aboveSum = 0.0;
        size_t aboveCnt = 0;
        const double fAboveMin = freq[i] * 1.15;
        const double fAboveMax = std::min(300.0, freq[i] * 1.8);
        for (size_t k = i + 1; k <= maxIdx && freq[k] <= fAboveMax; ++k) {
            if (freq[k] < fAboveMin) continue;
            aboveSum += db6[k];
            ++aboveCnt;
        }
        if (aboveCnt > 0) {
            const double aboveMean = aboveSum / static_cast<double>(aboveCnt);
            if (aboveMean < thresh - 1.5) continue;   // izolált móduscsúcs a doboz-esés alatt
        }
        cutIdx = i;
        found = true;
        break;
    }

    double lowCutoffHz = freq[maxIdx];
    if (found) {
        if (cutIdx > 0 && db6[cutIdx - 1] < thresh && db6[cutIdx] > db6[cutIdx - 1]) {
            const double t = (thresh - db6[cutIdx - 1]) / (db6[cutIdx] - db6[cutIdx - 1]);
            const double logF = std::log2(freq[cutIdx - 1]) + t * (std::log2(freq[cutIdx]) - std::log2(freq[cutIdx - 1]));
            lowCutoffHz = std::pow(2.0, logF);
        } else {
            lowCutoffHz = freq[cutIdx];
        }
    }

    // Meredekség mérése lowCutoffHz alatt (0,75·f6 és 0,35·f6 között, ahol a 2. rendű esés már kialakult)
    double slopeDbPerOct = 0.0;
    const double fHiTarget = lowCutoffHz * 0.75;
    const double fLoTarget = lowCutoffHz * 0.35;
    size_t hiIdx = cutIdx;
    for (size_t i = cutIdx; i > 0; --i) {
        if (freq[i] <= fHiTarget) {
            hiIdx = i;
            break;
        }
    }
    size_t loIdx = 0;
    for (size_t i = 0; i < hiIdx; ++i) {
        if (freq[i] >= fLoTarget) {
            loIdx = i;
            break;
        }
    }
    if (loIdx < hiIdx) {
        const double octSpan = std::log2(freq[hiIdx] / freq[loIdx]);
        if (octSpan >= 0.2) {
            slopeDbPerOct = (db6[hiIdx] - db6[loIdx]) / octSpan;
        }
    }

    res.lowCutoffHz = lowCutoffHz;
    res.slopeDbPerOct = slopeDbPerOct;
    // 2. rendű Butterworth zárt doboz a −6 dB pont alatt 0,75..0,35·f6-on ~11–12 dB/okt, 1. rendű ~5,5 dB/okt
    res.steepRolloff = (slopeDbPerOct >= kSubAlignSteepSlopeDbPerOct - 1.5);
    res.ok = true;
    return res;
}

// ============================================================================
// 2. Némítás-ellenőrzés az A) úthoz
// ============================================================================

/**
 * Ellenőrzi, hogy a 2. lépésben (csak hangfalak) valóban el volt-e némítva a mélynyomó, és a 3. lépésben
 * (csak mélynyomó) valóban el voltak-e némítva a hangfalak.
 */
inline IsolationCheckResult checkIsolation(const std::vector<double>& freq,
                                           const std::vector<double>& mainsMagDb,
                                           double mainsSnrDb,
                                           const std::vector<double>& subMagDb,
                                           double subSnrDb) {
    IsolationCheckResult res;
    if (!sub_align_detail::validateFreqGrid(freq).empty() ||
        mainsMagDb.size() != freq.size() || subMagDb.size() != freq.size() ||
        !sub_align_detail::allFinite(mainsMagDb) || !sub_align_detail::allFinite(subMagDb) ||
        !std::isfinite(mainsSnrDb) || !std::isfinite(subSnrDb)) {
        res.status = IsolationStatus::BadInput;
        res.error = "BAD_INPUT";
        return res;
    }

    res.mainsSnrDb = mainsSnrDb;
    res.subSnrDb = subSnrDb;

    double mainsMid = 0.0, subMid = 0.0, mainsDeep = 0.0, subDeep = 0.0;
    const bool okMidM = sub_align_detail::bandPowerMeanDb(freq, mainsMagDb, 300.0, 3000.0, mainsMid);
    const bool okMidS = sub_align_detail::bandPowerMeanDb(freq, subMagDb, 300.0, 3000.0, subMid);
    const bool okDeepM = sub_align_detail::bandPowerMeanDb(freq, mainsMagDb, 25.0, 55.0, mainsDeep);
    const bool okDeepS = sub_align_detail::bandPowerMeanDb(freq, subMagDb, 25.0, 55.0, subDeep);
    if (!okMidM || !okMidS || !okDeepM || !okDeepS) {
        res.status = IsolationStatus::BadInput;
        res.error = "BAD_INPUT";
        return res;
    }

    res.mainsMidDb = mainsMid;
    res.subMidDb = subMid;
    res.midDropDb = mainsMid - subMid;
    res.mainsDeepBassDb = mainsDeep;
    res.subDeepBassDb = subDeep;
    res.deepBassDiffDb = subDeep - mainsDeep;

    if (mainsSnrDb < kSubAlignMinSnrDb || subSnrDb < kSubAlignMinSnrDb) {
        res.status = IsolationStatus::TooNoisy;
        res.error = "TOO_NOISY";
        return res;
    }
    if (res.midDropDb < kSubAlignMainsMuteDropDb) {
        res.status = IsolationStatus::MainsStillPlaying;
        res.error = "MAINS_STILL_PLAYING";
        return res;
    }
    if (res.deepBassDiffDb <= kSubAlignForgotSubDiffDb) {
        res.status = IsolationStatus::SubStillPlaying;
        res.error = "SUB_STILL_PLAYING";
        return res;
    }

    res.status = IsolationStatus::Ok;
    res.error = "OK";
    res.ok = true;
    return res;
}

// ============================================================================
// 3. Polaritás-döntés (0° / 180°) két együtt mért görbéből (A út)
// ============================================================================

/**
 * Két együtt mért amplitúdógörbéből (0° és 180° kapcsolóállás) eldönti, melyik ad magasabb átlagos szintet
 * a vágási frekvencia körüli átmeneti sávban (0,6·fc .. 1,6·fc).
 */
inline PolarityCheckResult decidePolarityFromTogether(const std::vector<double>& freq,
                                                      const std::vector<double>& mag0DegDb,
                                                      const std::vector<double>& mag180DegDb,
                                                      double crossoverHz,
                                                      double minDiffDb = kSubAlignPolarityMinDiffDb) {
    PolarityCheckResult res;
    res.minDiffDb = minDiffDb;
    res.error = sub_align_detail::validateFreqGrid(freq);
    if (!res.error.empty()) return res;
    if (mag0DegDb.size() != freq.size() || mag180DegDb.size() != freq.size()) {
        res.error = "SIZE_MISMATCH";
        return res;
    }
    if (!sub_align_detail::allFinite(mag0DegDb) || !sub_align_detail::allFinite(mag180DegDb)) {
        res.error = "NON_FINITE";
        return res;
    }
    if (!std::isfinite(crossoverHz) || !(crossoverHz > 0.0) || !std::isfinite(minDiffDb) || !(minDiffDb > 0.0)) {
        res.error = "BAD_PARAMS";
        return res;
    }

    const double fLo = 0.6 * crossoverHz;
    const double fHi = 1.6 * crossoverHz;
    double mean0 = 0.0, mean180 = 0.0;
    if (!sub_align_detail::bandPowerMeanDb(freq, mag0DegDb, fLo, fHi, mean0) ||
        !sub_align_detail::bandPowerMeanDb(freq, mag180DegDb, fLo, fHi, mean180)) {
        res.error = "NO_POINTS_IN_BAND";
        return res;
    }

    res.mean0Db = mean0;
    res.mean180Db = mean180;
    res.diffDb = mean0 - mean180;
    res.ok = true;
    if (res.diffDb >= minDiffDb) {
        res.decision = PolarityDecision::Deg0;
    } else if (res.diffDb <= -minDiffDb) {
        res.decision = PolarityDecision::Deg180;
    } else {
        res.decision = PolarityDecision::Indeterminate;
    }
    return res;
}

// ============================================================================
// 4. B) út: közös összeg a motor meglévő Linkwitz–Riley szűrőivel + kereső
// ============================================================================

/**
 * Egy adott aktív keresztváltó-beállítás komplex összegének kiszámítása a motor meglévő LinkwitzRiley
 * szűrőivel (ee_analyzer::multiout::LinkwitzRiley). A 12 dB/okt (LR2) felüláteresztő ágán a motor
 * polaritásfordítását pontosan követi (multi_output.hpp:449).
 */
inline std::vector<std::complex<double>> evaluateSumB(const std::vector<double>& freq,
                                                      const std::vector<std::complex<double>>& hL,
                                                      const std::vector<std::complex<double>>& hR,
                                                      const std::vector<std::complex<double>>& hSub,
                                                      double sampleRate,
                                                      double crossoverHz,
                                                      int slopeDbPerOct,
                                                      double subGainDb,
                                                      double satDelayMs,
                                                      double subDelayMs,
                                                      bool subInvert) {
    const size_t n = freq.size();
    std::vector<std::complex<double>> out(n, { 0.0, 0.0 });
    if (hL.size() != n || hR.size() != n || hSub.size() != n || !(sampleRate > 0.0)) return out;

    ee_analyzer::multiout::LinkwitzRiley hp, lp;
    hp.design(true, crossoverHz, sampleRate, slopeDbPerOct);
    lp.design(false, crossoverHz, sampleRate, slopeDbPerOct);
    const double hpSign = (slopeDbPerOct == 12) ? -1.0 : 1.0;
    const double subGainLin = std::pow(10.0, subGainDb / 20.0) * (subInvert ? -1.0 : 1.0);
    const double satDelayS = std::max(0.0, satDelayMs) * 0.001;
    const double subDelayS = std::max(0.0, subDelayMs) * 0.001;

    for (size_t i = 0; i < n; ++i) {
        const double f = freq[i];
        const std::complex<double> hSat = hL[i] + hR[i];
        const std::complex<double> fHp = hpSign * hp.eval(f, sampleRate);
        const std::complex<double> fLp = lp.eval(f, sampleRate);
        const std::complex<double> dSat = (satDelayS > 0.0) ? std::polar(1.0, -sub_align_detail::kTwoPi * f * satDelayS)
                                                            : std::complex<double>(1.0, 0.0);
        const std::complex<double> dSub = (subDelayS > 0.0) ? std::polar(1.0, -sub_align_detail::kTwoPi * f * subDelayS)
                                                            : std::complex<double>(1.0, 0.0);
        out[i] = hSat * fHp * dSat + (subGainLin * hSub[i] * fLp * dSub);
    }
    return out;
}

/**
 * B) út optimalizálója: 2–3 aktív keresztváltó-javaslat (12 / 24 / 48 dB/okt) keresése három komplex válaszból
 * közös időalapon. A javasolt vágás soha nem lépheti át cfg.maxCrossoverHz-et, a mélynyomó emelése legfeljebb
 * +6 dB, és egyik visszaadott javaslat RMS-e sem lehet rosszabb a kiindulásnál 0,1 dB-nél többel.
 */
inline SubAlignResultB alignSubActive(const std::vector<double>& freq,
                                      const std::vector<std::complex<double>>& hL,
                                      const std::vector<std::complex<double>>& hR,
                                      const std::vector<std::complex<double>>& hSub,
                                      const SubAlignConfig& cfg = SubAlignConfig{}) {
    SubAlignResultB res;
    res.error = sub_align_detail::validateFreqGrid(freq);
    if (!res.error.empty()) return res;
    const size_t n = freq.size();
    if (hL.size() != n || hR.size() != n || hSub.size() != n) {
        res.error = "SIZE_MISMATCH";
        return res;
    }
    if (!sub_align_detail::allFiniteComplex(hL) || !sub_align_detail::allFiniteComplex(hR) ||
        !sub_align_detail::allFiniteComplex(hSub)) {
        res.error = "NON_FINITE";
        return res;
    }
    res.error = sub_align_detail::validateConfig(cfg, n);
    if (!res.error.empty()) return res;

    const double maxBoostDb = std::min(cfg.maxBoostDb, kSubAlignMaxBoostCapDb);
    const double minGainDb = cfg.minGainDb;
    const std::vector<double> targetDb = cfg.targetDb.empty() ? std::vector<double>(n, 0.0) : cfg.targetDb;

    std::vector<std::complex<double>> hSat(n);
    std::vector<double> satPower(n), subPower(n), basePower(n);
    for (size_t i = 0; i < n; ++i) {
        hSat[i] = hL[i] + hR[i];
        satPower[i] = std::norm(hSat[i]);
        subPower[i] = std::norm(hSub[i]);
        basePower[i] = std::norm(hSat[i] + hSub[i]);
    }

    sub_align_detail::SmoothMatrix sm6;
    sm6.build(freq, 6.0);

    const std::vector<double> valleyMask = sub_align_detail::computeCommonValleyMask(freq, satPower, subPower, sm6);
    const double evalLoHz = sub_align_detail::estimateSubLowEdgeHz(freq, subPower, sm6);
    const double evalHiHz = std::min(freq.back(), 2.5 * cfg.maxCrossoverHz);
    size_t iLo = 0, iHi = 0;
    if (!sub_align_detail::findEvalRange(freq, evalLoHz, evalHiHz, iLo, iHi)) {
        res.error = "TOO_FEW_POINTS";
        return res;
    }

    res.speakerLowCutoffHz = cfg.speakerLowCutoffHz;
    res.evalLoHz = evalLoHz;
    res.evalHiHz = evalHiHz;

    double fMin = 0.0, fMax = 0.0;
    sub_align_detail::computeFcBounds(cfg, fMin, fMax, res.cutoffAboveLimit);

    // Kiindulási (illesztés nélküli) közös görbe és RMS
    sm6.applyPowerToDb(basePower, res.baselineSumDb);
    double baseOff = 0.0;
    sub_align_detail::computeWeightedRms(freq, res.baselineSumDb, targetDb, valleyMask, iLo, iHi, 0.0,
                                         res.baselineRmsDb, baseOff);

    // Durva frekvencia-rács [fMin, fMax]-on (5 Hz lépés, végek mindig benne)
    std::vector<double> fcCoarse;
    for (double f = fMin; f < fMax - 0.5; f += 5.0) fcCoarse.push_back(f);
    fcCoarse.push_back(fMax);

    // Durva késleltetés-rács [-maxDelayMs, +maxDelayMs], 1,0 ms lépés; fázorok előszámítva
    std::vector<double> tauCoarse;
    const int maxTauStep = static_cast<int>(std::floor(cfg.maxDelayMs + 1e-9));
    for (int t = -maxTauStep; t <= maxTauStep; ++t) tauCoarse.push_back(static_cast<double>(t));
    if (tauCoarse.empty()) tauCoarse.push_back(0.0);

    const size_t nTau = tauCoarse.size();
    std::vector<std::vector<std::complex<double>>> tauPhasor(nTau, std::vector<std::complex<double>>(n));
    for (size_t ti = 0; ti < nTau; ++ti) {
        const double tauS = tauCoarse[ti] * 0.001;
        for (size_t i = 0; i < n; ++i) {
            tauPhasor[ti][i] = std::polar(1.0, -sub_align_detail::kTwoPi * freq[i] * tauS);
        }
    }

    // Durva erősítés-rács [minGainDb, maxBoostDb], 1,5 dB lépés
    std::vector<double> gainCoarse;
    for (double g = minGainDb; g < maxBoostDb - 0.05; g += 1.5) gainCoarse.push_back(g);
    gainCoarse.push_back(maxBoostDb);
    std::vector<double> gainCoarseLin(gainCoarse.size());
    for (size_t gi = 0; gi < gainCoarse.size(); ++gi) gainCoarseLin[gi] = std::pow(10.0, gainCoarse[gi] / 20.0);

    // Belső segéd: egy adott (fc, slope, tau, gainDb, invert) kiértékelése előre kiszámolt A, B tömbökkel
    std::vector<double> tmpPower(n), tmpDb(n);
    auto evalCandidate = [&](const std::vector<std::complex<double>>& aVec,
                             const std::vector<std::complex<double>>& bVec,
                             double fc, int slope, double tauMs, double gainLin, double gainDb, bool inv,
                             const std::vector<std::complex<double>>* prePhasor,
                             double& outRms, double& outCost, double& outOff) {
        const double signedG = inv ? -gainLin : gainLin;
        if (prePhasor != nullptr) {
            const auto& ph = *prePhasor;
            for (size_t i = 0; i < n; ++i) {
                const std::complex<double> s = aVec[i] + signedG * bVec[i] * ph[i];
                tmpPower[i] = std::norm(s);
            }
        } else {
            const double tauS = tauMs * 0.001;
            for (size_t i = 0; i < n; ++i) {
                const std::complex<double> ph = std::polar(1.0, -sub_align_detail::kTwoPi * freq[i] * tauS);
                const std::complex<double> s = aVec[i] + signedG * bVec[i] * ph;
                tmpPower[i] = std::norm(s);
            }
        }
        sm6.applyPowerToDbRange(tmpPower, iLo, iHi, tmpDb);
        sub_align_detail::computeWeightedRms(freq, tmpDb, targetDb, valleyMask, iLo, iHi, fc, outRms, outOff);
        outCost = sub_align_detail::computeTotalCost(outRms, fc, cfg.speakerLowCutoffHz, gainDb, slope);
    };

    struct Cand {
        double fc = 0.0;
        int slope = 24;
        double tauMs = 0.0;
        double gainDb = 0.0;
        bool invert = false;
        double rmsDb = std::numeric_limits<double>::infinity();
        double cost = std::numeric_limits<double>::infinity();
        double offsetDb = 0.0;
    };

    const std::array<int, 3> slopes = { 24, 48, 12 };
    std::vector<Cand> slopeWinners;
    std::vector<std::complex<double>> aVec(n), bVec(n);

    auto precomputeAB = [&](double fc, int slope) {
        ee_analyzer::multiout::LinkwitzRiley hp, lp;
        hp.design(true, fc, cfg.sampleRate, slope);
        lp.design(false, fc, cfg.sampleRate, slope);
        const double hpSign = (slope == 12) ? -1.0 : 1.0;
        for (size_t i = 0; i < n; ++i) {
            aVec[i] = hSat[i] * (hpSign * hp.eval(freq[i], cfg.sampleRate));
            bVec[i] = hSub[i] * lp.eval(freq[i], cfg.sampleRate);
        }
    };

    for (int slope : slopes) {
        Cand bestCost;
        Cand bestRms;
        bestCost.slope = slope;
        bestRms.slope = slope;

        // 1. Durva rács-keresés
        for (double fc : fcCoarse) {
            precomputeAB(fc, slope);
            for (size_t ti = 0; ti < nTau; ++ti) {
                for (int invInt = 0; invInt < 2; ++invInt) {
                    const bool inv = (invInt != 0);
                    for (size_t gi = 0; gi < gainCoarse.size(); ++gi) {
                        double rms = 0.0, cost = 0.0, off = 0.0;
                        evalCandidate(aVec, bVec, fc, slope, tauCoarse[ti], gainCoarseLin[gi], gainCoarse[gi], inv,
                                      &tauPhasor[ti], rms, cost, off);
                        if (cost < bestCost.cost) {
                            bestCost = { fc, slope, tauCoarse[ti], gainCoarse[gi], inv, rms, cost, off };
                        }
                        if (rms < bestRms.rmsDb) {
                            bestRms = { fc, slope, tauCoarse[ti], gainCoarse[gi], inv, rms, cost, off };
                        }
                    }
                }
            }
        }

        // 2. Finomítás a legjobb jelölt körül (fc: 1 Hz, tau: 0,1 ms, gain: 0,1 dB)
        auto refine = [&](Cand c, bool optimizeRmsOnly) -> Cand {
            // Finom fc (±4 Hz, 1 Hz lépés, szigorúan [fMin, fMax]-ban)
            const double fcStart = std::max(fMin, std::floor(c.fc - 4.0));
            const double fcEnd = std::min(fMax, std::ceil(c.fc + 4.0));
            Cand cur = c;
            for (double fc = fcStart; fc <= fcEnd + 1e-9; fc += 1.0) {
                const double fcClamped = std::clamp(fc, fMin, fMax);
                precomputeAB(fcClamped, cur.slope);
                const double gLin = std::pow(10.0, cur.gainDb / 20.0);
                double rms = 0.0, cost = 0.0, off = 0.0;
                evalCandidate(aVec, bVec, fcClamped, cur.slope, cur.tauMs, gLin, cur.gainDb, cur.invert, nullptr, rms, cost, off);
                const bool better = optimizeRmsOnly ? (rms < cur.rmsDb) : (cost < cur.cost);
                if (better) {
                    cur.fc = fcClamped;
                    cur.rmsDb = rms;
                    cur.cost = cost;
                    cur.offsetDb = off;
                }
            }

            // Két körös koordináta-finomítás tau-ra és gain-re
            precomputeAB(cur.fc, cur.slope);
            for (int pass = 0; pass < 2; ++pass) {
                const double tauStep = (pass == 0) ? 0.25 : 0.05;
                const double tauSpan = (pass == 0) ? 1.5 : 0.35;
                const double tLo = std::max(-cfg.maxDelayMs, cur.tauMs - tauSpan);
                const double tHi = std::min(cfg.maxDelayMs, cur.tauMs + tauSpan);
                const double gLin = std::pow(10.0, cur.gainDb / 20.0);
                for (double t = tLo; t <= tHi + 1e-9; t += tauStep) {
                    const double tc = std::clamp(t, -cfg.maxDelayMs, cfg.maxDelayMs);
                    double rms = 0.0, cost = 0.0, off = 0.0;
                    evalCandidate(aVec, bVec, cur.fc, cur.slope, tc, gLin, cur.gainDb, cur.invert, nullptr, rms, cost, off);
                    const bool better = optimizeRmsOnly ? (rms < cur.rmsDb) : (cost < cur.cost);
                    if (better) {
                        cur.tauMs = tc;
                        cur.rmsDb = rms;
                        cur.cost = cost;
                        cur.offsetDb = off;
                    }
                }

                const double gStep = (pass == 0) ? 0.3 : 0.1;
                const double gSpan = (pass == 0) ? 1.8 : 0.4;
                const double gLo = std::max(minGainDb, cur.gainDb - gSpan);
                const double gHi = std::min(maxBoostDb, cur.gainDb + gSpan);
                for (double g = gLo; g <= gHi + 1e-9; g += gStep) {
                    const double gc = std::clamp(g, minGainDb, maxBoostDb);
                    const double gl = std::pow(10.0, gc / 20.0);
                    double rms = 0.0, cost = 0.0, off = 0.0;
                    evalCandidate(aVec, bVec, cur.fc, cur.slope, cur.tauMs, gl, gc, cur.invert, nullptr, rms, cost, off);
                    const bool better = optimizeRmsOnly ? (rms < cur.rmsDb) : (cost < cur.cost);
                    if (better) {
                        cur.gainDb = gc;
                        cur.rmsDb = rms;
                        cur.cost = cost;
                        cur.offsetDb = off;
                    }
                }
            }
            return cur;
        };

        Cand refined = refine(bestCost, false);
        if (refined.rmsDb > res.baselineRmsDb + kSubAlignMaxWorseThanBaseDb) {
            Cand fallback = refine(bestRms, true);
            if (fallback.rmsDb <= res.baselineRmsDb + kSubAlignMaxWorseThanBaseDb) {
                refined = fallback;
            }
        }
        if (refined.rmsDb <= res.baselineRmsDb + kSubAlignMaxWorseThanBaseDb) {
            slopeWinners.push_back(refined);
        }
    }

    std::sort(slopeWinners.begin(), slopeWinners.end(),
              [](const Cand& a, const Cand& b) { return a.cost < b.cost; });

    for (size_t idx = 0; idx < slopeWinners.size(); ++idx) {
        const auto& c = slopeWinners[idx];
        SubAlignProposalB p;
        if (idx == 0) p.id = "recommended";
        else if (c.slope == 48) p.id = "steep";
        else if (c.slope == 12) p.id = "gentle";
        else p.id = "balanced";

        p.crossoverHz = std::min(c.fc, fMax);
        p.slopeDbPerOct = c.slope;
        p.subGainDb = std::clamp(c.gainDb, minGainDb, maxBoostDb);
        p.satDelayMs = (c.tauMs < 0.0) ? -c.tauMs : 0.0;
        p.subDelayMs = (c.tauMs > 0.0) ? c.tauMs : 0.0;
        p.subInvert = c.invert;

        // Teljes görbe kiértékelése a motor LinkwitzRiley szűrőivel
        const auto sumC = evaluateSumB(freq, hL, hR, hSub, cfg.sampleRate,
                                       p.crossoverHz, p.slopeDbPerOct, p.subGainDb,
                                       p.satDelayMs, p.subDelayMs, p.subInvert);
        for (size_t i = 0; i < n; ++i) tmpPower[i] = std::norm(sumC[i]);
        sm6.applyPowerToDb(tmpPower, p.sumMagDb);
        sub_align_detail::computeWeightedRms(freq, p.sumMagDb, targetDb, valleyMask, iLo, iHi,
                                             p.crossoverHz, p.rmsDb, p.offsetDb);
        p.cost = sub_align_detail::computeTotalCost(p.rmsDb, p.crossoverHz, cfg.speakerLowCutoffHz, p.subGainDb,
                                                    p.slopeDbPerOct);

        if (p.rmsDb <= res.baselineRmsDb + kSubAlignMaxWorseThanBaseDb) {
            res.proposals.push_back(std::move(p));
        }
    }

    res.noBetterFound = res.proposals.empty();
    res.ok = true;
    return res;
}

// ============================================================================
// 5. A) út: saját gombos mélynyomó (fázis ismeretlen -> sáv + energiaösszeg)
// ============================================================================

/**
 * A) út optimalizálója: 2–3 javaslat a hangfalak és a mélynyomó külön mért amplitúdógörbéiből.
 * Fázist nem számol és nem állít: minden javaslat megadja az energiaösszeget (célfüggvény alapja) és
 * a teljes várható sávot (legjobb eset: A + B, legrosszabb eset: |A − B|).
 */
inline SubAlignResultA alignSubManual(const std::vector<double>& freq,
                                      const std::vector<double>& satMagDb,
                                      const std::vector<double>& subMagDb,
                                      const SubAlignConfig& cfg = SubAlignConfig{}) {
    SubAlignResultA res;
    res.error = sub_align_detail::validateFreqGrid(freq);
    if (!res.error.empty()) return res;
    const size_t n = freq.size();
    if (satMagDb.size() != n || subMagDb.size() != n) {
        res.error = "SIZE_MISMATCH";
        return res;
    }
    if (!sub_align_detail::allFinite(satMagDb) || !sub_align_detail::allFinite(subMagDb)) {
        res.error = "NON_FINITE";
        return res;
    }
    res.error = sub_align_detail::validateConfig(cfg, n);
    if (!res.error.empty()) return res;

    if (cfg.subSlopesDbPerOct.empty() || !sub_align_detail::isSubSlope(cfg.subCurrentSlopeDbPerOct) ||
        !std::all_of(cfg.subSlopesDbPerOct.begin(), cfg.subSlopesDbPerOct.end(), sub_align_detail::isSubSlope)) {
        res.error = "BAD_PARAMS";
        return res;
    }

    const double maxBoostDb = std::min(cfg.maxBoostDb, kSubAlignMaxBoostCapDb);
    const double minGainDb = cfg.minGainDb;
    const std::vector<double> targetDb = cfg.targetDb.empty() ? std::vector<double>(n, 0.0) : cfg.targetDb;

    std::vector<double> satAmp(n), subAmp0(n), satPower(n), subPower0(n), basePower(n);
    for (size_t i = 0; i < n; ++i) {
        satAmp[i] = std::pow(10.0, satMagDb[i] / 20.0);
        subAmp0[i] = std::pow(10.0, subMagDb[i] / 20.0);
        satPower[i] = satAmp[i] * satAmp[i];
        subPower0[i] = subAmp0[i] * subAmp0[i];
        basePower[i] = satPower[i] + subPower0[i];
    }

    sub_align_detail::SmoothMatrix sm6;
    sm6.build(freq, 6.0);

    const std::vector<double> valleyMask = sub_align_detail::computeCommonValleyMask(freq, satPower, subPower0, sm6);
    const double evalLoHz = sub_align_detail::estimateSubLowEdgeHz(freq, subPower0, sm6);
    const double evalHiHz = std::min(freq.back(), 2.5 * cfg.maxCrossoverHz);
    size_t iLo = 0, iHi = 0;
    if (!sub_align_detail::findEvalRange(freq, evalLoHz, evalHiHz, iLo, iHi)) {
        res.error = "TOO_FEW_POINTS";
        return res;
    }

    const double subFc0 = (cfg.subCurrentCutoffHz > 0.0)
                              ? cfg.subCurrentCutoffHz
                              : sub_align_detail::estimateSubUpperCutoffHz(freq, subPower0, sm6);

    res.speakerLowCutoffHz = cfg.speakerLowCutoffHz;
    res.estimatedSubCutoffHz = subFc0;
    res.evalLoHz = evalLoHz;
    res.evalHiHz = evalHiHz;

    double fMin = 0.0, fMax = 0.0;
    sub_align_detail::computeFcBounds(cfg, fMin, fMax, res.cutoffAboveLimit);

    // Kiindulási energiaösszeg és RMS
    sm6.applyPowerToDb(basePower, res.baselineEnergySumDb);
    double baseOff = 0.0;
    sub_align_detail::computeWeightedRms(freq, res.baselineEnergySumDb, targetDb, valleyMask, iLo, iHi, 0.0,
                                         res.baselineRmsDb, baseOff);
    res.baselineOffsetDb = baseOff;
    sm6.applyPowerToDb(satPower, res.satDb);
    sm6.applyPowerToDb(subPower0, res.subDb);

    // Frekvencia-jelöltek [fMin, fMax]-ban (1 Hz lépésköz, kis tartomány, nagyon gyors)
    std::vector<double> fcList;
    for (double f = std::ceil(fMin); f <= std::floor(fMax); f += 1.0) fcList.push_back(f);
    if (fcList.empty() || std::fabs(fcList.front() - fMin) > 0.2) fcList.insert(fcList.begin(), fMin);
    if (std::fabs(fcList.back() - fMax) > 0.2) fcList.push_back(fMax);

    // Az aluláteresztő áthelyezési aránya (csak nagyság, fázis nélkül)
    std::vector<double> ratioSq(n), tmpPower(n), tmpDb(n);
    auto ampRatio = [&](double f, double fc, int slope) {
        const double num = sub_align_detail::butterworthLpMag(f, fc, slope);
        const double den = std::max(1e-6, sub_align_detail::butterworthLpMag(f, subFc0, cfg.subCurrentSlopeDbPerOct));
        return std::min(4.0, num / den);   // legfeljebb +12 dB a zaj-felerősítés ellen
    };
    auto computeRatioSq = [&](double fc, int slope) {
        for (size_t i = 0; i < n; ++i) {
            const double r = ampRatio(freq[i], fc, slope);
            ratioSq[i] = r * r;
        }
    };

    struct CandA {
        double fc = 0.0;
        int slope = 12;
        double gainDb = 0.0;
        double rmsDb = std::numeric_limits<double>::infinity();
        double baseRmsDb = 0.0;
        double cost = std::numeric_limits<double>::infinity();
        double offsetDb = 0.0;
    };

    // Az A úton a hangfalak minden mélyet megkapnak, a vágás nem kíméli őket: a kímélő büntetés itt nem számít (0 Hz).
    auto bestGainForFc = [&](double fc, int slope, double baseRmsAtFc, bool optimizeRmsOnly) -> CandA {
        computeRatioSq(fc, slope);
        CandA best;
        best.fc = fc;
        best.slope = slope;
        best.baseRmsDb = baseRmsAtFc;
        // Durva: 1,0 dB lépés
        for (double g = minGainDb; g <= maxBoostDb + 1e-9; g += 1.0) {
            const double gc = std::clamp(g, minGainDb, maxBoostDb);
            const double gPow = std::pow(10.0, gc / 10.0);
            for (size_t i = 0; i < n; ++i) tmpPower[i] = satPower[i] + gPow * subPower0[i] * ratioSq[i];
            sm6.applyPowerToDbRange(tmpPower, iLo, iHi, tmpDb);
            double rms = 0.0, off = 0.0;
            sub_align_detail::computeWeightedRms(freq, tmpDb, targetDb, valleyMask, iLo, iHi, fc, rms, off);
            const double cost = sub_align_detail::computeTotalCost(rms, fc, 0.0, gc);
            const bool better = optimizeRmsOnly ? (rms < best.rmsDb) : (cost < best.cost);
            if (better) best = { fc, slope, gc, rms, baseRmsAtFc, cost, off };
        }
        // Finom: 0,1 dB lépés ±1,0 dB-en belül
        const double gLo = std::max(minGainDb, best.gainDb - 1.0);
        const double gHi = std::min(maxBoostDb, best.gainDb + 1.0);
        for (double g = gLo; g <= gHi + 1e-9; g += 0.1) {
            const double gc = std::clamp(g, minGainDb, maxBoostDb);
            const double gPow = std::pow(10.0, gc / 10.0);
            for (size_t i = 0; i < n; ++i) tmpPower[i] = satPower[i] + gPow * subPower0[i] * ratioSq[i];
            sm6.applyPowerToDbRange(tmpPower, iLo, iHi, tmpDb);
            double rms = 0.0, off = 0.0;
            sub_align_detail::computeWeightedRms(freq, tmpDb, targetDb, valleyMask, iLo, iHi, fc, rms, off);
            const double cost = sub_align_detail::computeTotalCost(rms, fc, 0.0, gc);
            const bool better = optimizeRmsOnly ? (rms < best.rmsDb) : (cost < best.cost);
            if (better) best = { fc, slope, gc, rms, baseRmsAtFc, cost, off };
        }
        return best;
    };

    // L1 átnézés: a kiindulást és a javaslatot ugyanazzal a (javaslat vágása körüli dupla) súlyozással hasonlítjuk
    // össze, és csak az a javaslat ajánlott, amelynek hibája legalább kSubAlignMinImproveDb (0,3 dB)-lel kisebb.
    std::vector<CandA> allCands;
    allCands.reserve(fcList.size());
    for (double fc : fcList) {
        double baseRmsAtFc = 0.0, baseOffAtFc = 0.0;
        sub_align_detail::computeWeightedRms(freq, res.baselineEnergySumDb, targetDb, valleyMask, iLo, iHi, fc,
                                             baseRmsAtFc, baseOffAtFc);
        const double maxAllowedRms = baseRmsAtFc - kSubAlignMinImproveDb;
        for (int slope : cfg.subSlopesDbPerOct) {
            CandA c = bestGainForFc(fc, slope, baseRmsAtFc, false);
            if (c.rmsDb > maxAllowedRms) {
                CandA fallback = bestGainForFc(fc, slope, baseRmsAtFc, true);
                if (fallback.rmsDb <= maxAllowedRms) c = fallback;
            }
            if (c.rmsDb <= maxAllowedRms) allCands.push_back(c);
        }
    }

    std::sort(allCands.begin(), allCands.end(),
              [](const CandA& a, const CandA& b) { return a.cost < b.cost; });

    // Legfeljebb 3, legalább 5 Hz-cel elkülönülő javaslat kiválasztása
    std::vector<CandA> picked;
    for (const auto& c : allCands) {
        bool farEnough = true;
        for (const auto& p : picked) {
            if (std::fabs(c.fc - p.fc) < 5.0) {
                farEnough = false;
                break;
            }
        }
        if (farEnough) {
            picked.push_back(c);
            if (picked.size() == 3) break;
        }
    }

    // Ha csak 1 fért be (pl. nagyon szűk [fMin, fMax] tartomány), de van legalább 2 Hz-re lévő másik érvényes jelölt,
    // vegyünk fel egy másodikat is.
    if (picked.size() == 1) {
        for (const auto& c : allCands) {
            if (std::fabs(c.fc - picked[0].fc) >= 2.0) {
                picked.push_back(c);
                break;
            }
        }
    }

    std::vector<double> bestPow(n), worstPow(n);
    for (size_t idx = 0; idx < picked.size(); ++idx) {
        const auto& c = picked[idx];
        SubAlignProposalA p;
        if (idx == 0) p.id = "recommended";
        else if (c.fc < picked[0].fc) p.id = "alt_low";
        else p.id = "alt_high";

        p.crossoverHz = std::min(c.fc, fMax);
        p.subSlopeDbPerOct = c.slope;
        p.subGainDeltaDb = std::clamp(c.gainDb, minGainDb, maxBoostDb);
        p.rmsDb = c.rmsDb;
        p.baselineRmsDb = c.baseRmsDb;
        p.cost = c.cost;
        p.offsetDb = c.offsetDb;

        const double gLin = std::pow(10.0, p.subGainDeltaDb / 20.0);
        p.bandBestRawDb.resize(n);
        p.bandWorstRawDb.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const double r = ampRatio(freq[i], p.crossoverHz, c.slope);
            const double a = satAmp[i];
            const double b = gLin * subAmp0[i] * r;
            const double ampBest = a + b;
            const double ampWorst = std::fabs(a - b);

            tmpPower[i] = a * a + b * b;
            bestPow[i] = ampBest * ampBest;
            worstPow[i] = ampWorst * ampWorst;

            p.bandBestRawDb[i] = 20.0 * std::log10(std::max(sub_align_detail::kAmpFloor, ampBest));
            p.bandWorstRawDb[i] = 20.0 * std::log10(std::max(sub_align_detail::kAmpFloor, ampWorst));
        }

        sm6.applyPowerToDb(tmpPower, p.energySumDb);
        sm6.applyPowerToDb(bestPow, p.bandBestDb);
        sm6.applyPowerToDb(worstPow, p.bandWorstDb);
        res.proposals.push_back(std::move(p));
    }

    res.noBetterFound = res.proposals.empty();
    // Ha van ajánlott javaslat, a fő baselineRmsDb is annak a vágása szerinti súlyozással számolt kiindulás
    if (!res.proposals.empty()) {
        res.baselineRmsDb = res.proposals[0].baselineRmsDb;
    }
    res.ok = true;
    return res;
}

} // namespace aqulify::room
