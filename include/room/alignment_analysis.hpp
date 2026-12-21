#pragma once
/**
 * @file alignment_analysis.hpp
 * @brief S5-1: polaritás- és késésellenőrzés két hangszóró közös időalapú komplex átviteléből (tiszta függvények).
 *
 * Bemenet: két komplex átvitel ugyanazon a log-frekvenciás rácson, közös időalapon. Ilyet ad a bass_pair.hpp
 * computeBassPair-je a „both” mérésből (H_L, H_R: a mért polaritással és a mért érkezési különbséggel együtt).
 *
 * 1. Sáv-konstruktivitás (bandConstructivity):
 *        J(p, δ) = Σ_k |A_k + p·B_k·e^{−j2πf_kδ}|² / Σ_k (|A_k| + |B_k|)²,   p ∈ {+1, −1},
 *    a [fLo, fHi] sávba eső rácspontokon, egyenlő súllyal (a rács logaritmikus, így oktávonként azonos súly).
 *    J ∈ [0, 1] (a háromszög-egyenlőtlenség miatt): 1 = a két hang minden ponton fázisban adódik össze, 0 = minden ponton
 *    kioltja egymást. δ (ms) a B ág többletkésése; az S5-ben 0 (a mért állapot), az S6-ban a keresett késés.
 *
 * 2. Bal–jobb polaritás-ellenőrzés (checkLrPolarity), a zsűri B döntése szerint 40–160 Hz-en, +0,25-ös küszöbbel:
 *    - basszus-tanú: J(−1) > J(+1) + margin, vagyis a sávban az egyik csatorna megfordítása erősebb összeget adna;
 *    - szélessávú tanú: a két IR fő csúcsának előjele eltér (a mérés LrCompare::polarityDiffers mezője, kívülről jön).
 *    A kettőből háromszintű jelzés lesz (lrPolarityLevelName). A basszus-tanú önmagában nem bizonyít bekötési hibát:
 *    a sávban a szoba (pl. a szélességi irányú módus) helyes bekötésnél is adhat ellenfázisú összeget.
 *    Ez diagnosztika: a függvény nem keres és nem javasol késést vagy polaritást az összeg maximumára (a terv
 *    szabadalmi korlátja, terv-s5-s6-2026-12-21.md 3. fejezet). A döntés egyetlen pont (a hallgatóhely) adatából
 *    készül; több pont összevonása (átlag, szórás, szavazás) itt nincs.
 *
 * 3. Sávos késésbecslés (estimateBandDelayMs): a kibontott fázis amplitúdó-négyzettel súlyozott lineáris illesztése a
 *    sávban, τ = −(dφ/df)/(2π). Ez a sáv átlagos csoportkésése: a hangszóró (és a szűrői) saját csoportkésését is
 *    tartalmazza, ezért sávkorlátos útnál (mélyláda) nem azonos a fő csúcs helyével. Kijelzésre és az S6
 *    kezdőértékéhez való; a beállítás alapja nem ez, hanem a teljes összeg-modell.
 *
 * Csak háttérszálon hívható (a valós idejű úthoz nincs köze): az estimateBandDelayMs munkavektorokat foglal.
 */

#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

namespace aqulify::room {

constexpr double kLrPolarityFLoHz = 40.0;     // a zsűri B döntése (2026-12-21)
constexpr double kLrPolarityFHiHz = 160.0;
constexpr double kLrPolarityMargin = 0.25;
constexpr int kAlignMinBandPoints = 4;         // ennél kevesebb rácspont a sávban: BAND_TOO_NARROW

struct BandConstructivity {
    bool ok = false;
    std::string error;   // "BAD_PARAMS" | "BAND_TOO_NARROW" | "NO_SIGNAL"
    double j = 0.0;      // [0, 1]
    int points = 0;      // a sávba eső rácspontok száma
};

namespace align_detail {

inline bool finiteC(const std::complex<double>& c) { return std::isfinite(c.real()) && std::isfinite(c.imag()); }

/** A közös bemenet-ellenőrzés; hiba esetén a kódot adja, különben üres szöveget. */
inline std::string checkInputs(const std::vector<double>& freq, const std::vector<std::complex<double>>& a,
                               const std::vector<std::complex<double>>* b, double fLo, double fHi) {
    if (!std::isfinite(fLo) || !std::isfinite(fHi) || !(fLo > 0.0) || !(fHi > fLo)) return "BAD_PARAMS";
    if (freq.empty() || a.size() != freq.size() || (b && b->size() != freq.size())) return "BAD_PARAMS";
    for (size_t i = 0; i < freq.size(); ++i) {
        if (!std::isfinite(freq[i]) || !(freq[i] > 0.0) || (i > 0 && !(freq[i] > freq[i - 1]))) return "BAD_PARAMS";
        if (!finiteC(a[i]) || (b && !finiteC((*b)[i]))) return "BAD_PARAMS";
    }
    return {};
}

} // namespace align_detail

/**
 * J(p, δ) a [fLo, fHi] sávban (lásd a fájl elején). p: +1 vagy −1 (más érték: BAD_PARAMS); delayMs: a B ág
 * többletkésése ms-ban (véges szám).
 */
inline BandConstructivity bandConstructivity(const std::vector<double>& freq, const std::vector<std::complex<double>>& a,
                                             const std::vector<std::complex<double>>& b, double fLo, double fHi,
                                             int p = 1, double delayMs = 0.0) {
    BandConstructivity r;
    r.error = align_detail::checkInputs(freq, a, &b, fLo, fHi);
    if (r.error.empty() && ((p != 1 && p != -1) || !std::isfinite(delayMs))) r.error = "BAD_PARAMS";
    if (!r.error.empty()) return r;
    double num = 0.0, den = 0.0;
    int n = 0;
    for (size_t i = 0; i < freq.size(); ++i) {
        const double f = freq[i];
        if (f < fLo || f > fHi) continue;
        const std::complex<double> rot = std::polar(1.0, -2.0 * M_PI * f * delayMs * 0.001);
        const std::complex<double> s = a[i] + static_cast<double>(p) * b[i] * rot;
        const double m = std::abs(a[i]) + std::abs(b[i]);
        num += std::norm(s);
        den += m * m;
        ++n;
    }
    r.points = n;
    if (n < kAlignMinBandPoints) { r.error = "BAND_TOO_NARROW"; return r; }
    if (!(den > 0.0)) { r.error = "NO_SIGNAL"; return r; }
    r.j = std::min(1.0, std::max(0.0, num / den));
    r.ok = true;
    return r;
}

/** A bal–jobb polaritás-ellenőrzés szintje (a felület szövegét ez választja ki). */
enum class LrPolarityLevel {
    None,            // egyik tanú sem jelez
    BassOnly,        // csak a basszus-tanú: a sávban az összeg ellenfázisú; lehet a szoba hatása is
    BroadbandOnly,   // csak a szélessávú csúcs-előjel tér el
    Both,            // mindkét tanú: valószínű fordított bekötés
};

inline const char* lrPolarityLevelName(LrPolarityLevel l) {
    switch (l) {
        case LrPolarityLevel::BassOnly: return "bass_only";
        case LrPolarityLevel::BroadbandOnly: return "broadband_only";
        case LrPolarityLevel::Both: return "both";
        default: return "none";
    }
}

struct LrPolarityCheck {
    bool ok = false;
    std::string error;          // a bandConstructivity kódjai
    double jNormal = 0.0;       // J(+1): így szól most
    double jInverted = 0.0;     // J(−1): így szólna, ha az egyik csatorna fordítva lenne bekötve
    bool bassWitness = false;   // jInverted > jNormal + margin
    bool broadbandWitness = false;
    LrPolarityLevel level = LrPolarityLevel::None;
};

/**
 * Bal–jobb polaritás-ellenőrzés egy pont közös időalapú párosából (hL, hR a mért állapotban). broadbandDiffers: a
 * mérés szélessávú csúcs-előjel összevetése (LrCompare::polarityDiffers). Hibánál ok = false és level = None; a
 * szélessávú tanú ekkor is kitöltődik, hogy a hívó a régi jelzést megtarthassa.
 */
inline LrPolarityCheck checkLrPolarity(const std::vector<double>& freq, const std::vector<std::complex<double>>& hL,
                                       const std::vector<std::complex<double>>& hR, bool broadbandDiffers,
                                       double fLo = kLrPolarityFLoHz, double fHi = kLrPolarityFHiHz,
                                       double margin = kLrPolarityMargin) {
    LrPolarityCheck r;
    r.broadbandWitness = broadbandDiffers;
    if (!std::isfinite(margin) || margin < 0.0 || margin >= 1.0) { r.error = "BAD_PARAMS"; return r; }
    const BandConstructivity jn = bandConstructivity(freq, hL, hR, fLo, fHi, 1, 0.0);
    if (!jn.ok) { r.error = jn.error; return r; }
    const BandConstructivity ji = bandConstructivity(freq, hL, hR, fLo, fHi, -1, 0.0);
    if (!ji.ok) { r.error = ji.error; return r; }
    r.jNormal = jn.j;
    r.jInverted = ji.j;
    r.bassWitness = r.jInverted > r.jNormal + margin;
    if (r.bassWitness && r.broadbandWitness) r.level = LrPolarityLevel::Both;
    else if (r.bassWitness) r.level = LrPolarityLevel::BassOnly;
    else if (r.broadbandWitness) r.level = LrPolarityLevel::BroadbandOnly;
    r.ok = true;
    return r;
}

struct BandDelay {
    bool ok = false;
    std::string error;      // "BAD_PARAMS" | "BAND_TOO_NARROW" | "NO_SIGNAL"
    double delayMs = 0.0;   // a sáv átlagos csoportkésése, a bemenet időalapjához képest
    int points = 0;
};

/**
 * A sáv átlagos csoportkésése a kibontott fázis |H|²-tel súlyozott lineáris illesztéséből: τ = −meredekség/(2π).
 * A kibontás a sáv rácspontjain, a szomszédos pontok közti ugrások 2π-s kiegyenlítésével történik; ehhez a rácsnak
 * elég sűrűnek kell lennie (szomszédos pontok közt |Δφ| < π, 1/24 oktávos rácson 160 Hz-en kb. 100 ms-ig teljesül).
 */
inline BandDelay estimateBandDelayMs(const std::vector<double>& freq, const std::vector<std::complex<double>>& h,
                                     double fLo, double fHi) {
    BandDelay r;
    r.error = align_detail::checkInputs(freq, h, nullptr, fLo, fHi);
    if (!r.error.empty()) return r;
    std::vector<double> fs, ph, w;
    double prevWrapped = 0.0, offset = 0.0;
    for (size_t i = 0; i < freq.size(); ++i) {
        if (freq[i] < fLo || freq[i] > fHi) continue;
        const double wr = std::arg(h[i]);
        if (!fs.empty()) {
            double d = wr - prevWrapped;
            while (d > M_PI) { d -= 2.0 * M_PI; offset -= 2.0 * M_PI; }
            while (d < -M_PI) { d += 2.0 * M_PI; offset += 2.0 * M_PI; }
        }
        prevWrapped = wr;
        fs.push_back(freq[i]);
        ph.push_back(wr + offset);
        w.push_back(std::norm(h[i]));
    }
    r.points = static_cast<int>(fs.size());
    if (r.points < kAlignMinBandPoints) { r.error = "BAND_TOO_NARROW"; return r; }
    double sw = 0.0, sf = 0.0, sp = 0.0;
    for (size_t k = 0; k < fs.size(); ++k) { sw += w[k]; sf += w[k] * fs[k]; sp += w[k] * ph[k]; }
    if (!(sw > 0.0)) { r.error = "NO_SIGNAL"; return r; }
    const double fm = sf / sw, pm = sp / sw;
    double sxy = 0.0, sxx = 0.0;
    for (size_t k = 0; k < fs.size(); ++k) {
        sxy += w[k] * (fs[k] - fm) * (ph[k] - pm);
        sxx += w[k] * (fs[k] - fm) * (fs[k] - fm);
    }
    if (!(sxx > 0.0)) { r.error = "NO_SIGNAL"; return r; }
    r.delayMs = -(sxy / sxx) / (2.0 * M_PI) * 1000.0;
    r.ok = true;
    return r;
}

} // namespace aqulify::room
