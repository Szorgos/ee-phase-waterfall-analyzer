#pragma once
/**
 * @file detailed_eq.hpp
 * @brief Részletes szobakorrekció: az egész sávban folyamatos korrekciós görbe, minimumfázisú impulzusválaszként.
 *
 * Nem valós idejű: munkaszálról hívandó (foglal, és több nagy FFT-t futtat), a hangszálhoz nem nyúl. A bemenet a
 * megtartott impulzusválaszú, korrekció nélküli „both” pontok (stored_point.hpp) másolata. A híd elemző munkaszála
 * hívja (analysis_request kind "detailed_correction", detailed_json.hpp).
 *
 * A számítás oldalanként:
 *  1. pontonként a megtartott IR 300 ms-os szelete (mint farinaDeconvolve), 1/48 oktávos sávok átlagos energiája,
 *     mikrofon-kalibráció, 300 Hz – 3 kHz között 0 dB. A teljes IR-ből számolt menet (complex_response.hpp) ide nem jó:
 *     abban a folyamatos zavar (hálózati brumm) a hosszabb idő miatt nagyobbnak látszik;
 *  2. a pontok egyszerű, egyenlő súlyú teljesítményátlaga. A pontok közti szórás a szűrőt nem befolyásolja, és a
 *     mikrofon helyét semmi nem becsüli;
 *  3. simítás: 300 Hz alatt 1/6, 1 kHz fölött 1/2 oktáv, közte átmenet;
 *  4. cél − mért, korlátokkal: emelés, vágás, kihagyott kioltások, a hangfal alsó határa, sávszélek, védett sávok;
 *  5. a két oldalra közös szinttartalék, majd minimumfázisú IR a valós kepsztrumból (phase_analysis.hpp).
 *
 * A meghallgatáshoz az Egyszerű javaslatból is IR készül. A kettő közül a hangosabb annyival halkabb, hogy becsülten
 * egyforma hangosak legyenek (detailedLevelDb); a becslés a zene színképétől függően néhány tized dB-t tévedhet.
 *
 * Az IR 192 kHz-en készül: egy 48 kHz-es IR-t a konvolver nagyobb mintavételre alakítva a 24 kHz fölötti részt levágná.
 *
 * Kihagyásos ellenőrzés: minden pontot egyszer kihagyva, a többiből számolt korrekció hatása a kihagyott ponton. Csak
 * ellenőrzés és ajánlás: a szűrőt nem hangolja. Az ajánlás küszöbei kiinduló értékek (számított szobák és egy valódi
 * szoba mérése alapján).
 */
#include "auto_eq.hpp"
#include "deconv.hpp"
#include "measurement_manager.hpp"
#include "phase_analysis.hpp"
#include "smoothing.hpp"
#include "stored_point.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace aqulify::room {

/** Ennyi mért ponttól van kihagyásos ellenőrzés, és ennyitől ajánlható a Részletes korrekció. */
constexpr size_t kDetailedMinPoints = 3;

/** A korrekciós görbe rácsa: 1/48 oktáv, 20 Hz-től. */
constexpr int kDetailedPpo = 48;
constexpr double kDetailedLoHz = 20.0;
constexpr double kDetailedHiHz = 20000.0;

/** Az elkészült IR mintavétele és hossza (0,68 s). */
constexpr uint32_t kDetailedIrRate = 192000;
constexpr size_t kDetailedIrFrames = 131072;

/** A pontok kiértékelésének szelete a csúcs után (ms), mint a mérés útján (measurement_manager.hpp). */
constexpr double kDetailedPostMs = 300.0;

struct DetailedLimits {
    double maxBoostDb = 3.0;         // legnagyobb emelés
    double maxCutDb = 12.0;          // legnagyobb vágás
    int smoothLow = 6;               // simítás 300 Hz alatt (1/n oktáv)
    int smoothHigh = 2;              // simítás 1 kHz fölött
    double dipDb = 10.0;             // az 1/12 oktávos menet ennyivel az 1 oktávos alatt: kioltás, nincs emelés
    double fadeLoHz = 30.0;          // a korrekció 30 és 20 Hz között elfogy
    double fullHiHz = 8000.0;        // eddig teljes
    double fadeHiHz = 14000.0;       // eddig elfogy
    double headroomExtraDb = 0.1;    // a legnagyobb emelésen felüli tartalék
};

/** Védett sáv (smoothing.hpp). Ami benne mérve van (hálózati brumm), a korrekciót nem befolyásolja. */
using DetailedGuard = GuardBand;

inline const std::vector<double>& detailedGrid() {
    static const std::vector<double> g = phase_detail::logGrid(kDetailedLoHz, kDetailedHiHz, kDetailedPpo, 192000);
    return g;
}

/** Egy pont egy oldala. */
struct DetailedChannel {
    std::vector<float> db;              // a detailedGrid() rácsán, kalibrálva, 300 Hz – 3 kHz között 0 dB; üres: nincs adat
    std::vector<FreqPoint> simpleRaw;   // a mérés 240 pontos görbéje: az Egyszerű (calculateAutoEq) ebből számol
    double bassSnrDb = NAN;             // jel és zaj aránya az IR-ben, 45–300 Hz (a sávok mediánja); NaN: nem mérhető
};

struct DetailedPoint {
    int id = 0;
    float snrDb = 0.0f;                 // a mérés jel-zaj viszonya (StoredPoint)
    bool phoneMic = false;
    std::array<DetailedChannel, 2> ch;  // bal, jobb
    bool complete() const { return !ch[0].db.empty() && !ch[1].db.empty() && !ch[0].simpleRaw.empty() && !ch[1].simpleRaw.empty(); }
};

/** Eltérés a céltól (RMS, dB), 1/6 oktávra simítva, azonos középszinten. */
struct DetailedError {
    double peaks = 0.0;   // 45–300 Hz, csak a cél fölötti rész
    double dips = 0.0;    // 45–300 Hz, csak a cél alatti rész
    double bass = 0.0;    // 45–300 Hz, a kettő együtt
    double mid = 0.0;     // 300 Hz – 8 kHz
};

struct DetailedCompare { DetailedError none, simple, detailed; };

/** Egy kihagyott pont eredménye. */
struct DetailedFold { int pointId = 0; DetailedCompare err; };

enum class DetailedAdvice { None, Simple, Detailed };

/** Miért ez az ajánlás (bitek; egyszerre több is lehet). */
enum DetailedReason : uint32_t {
    kDetailedNoData = 1u << 0,          // nincs olyan pont, amelyhez mindkét oldal impulzusválasza megvan
    kDetailedPhoneMic = 1u << 1,        // telefonos mikrofonnal mért pont van benne
    kDetailedNoisy = 1u << 2,           // zajos mérés
    kDetailedTooFewPoints = 1u << 3,    // kevesebb, mint kDetailedMinPoints pont: arrébb nem tudjuk, mennyit ér
    kDetailedAlreadyClose = 1u << 4,    // a mért görbe közel van a célhoz
    kDetailedNoGain = 1u << 5,          // a kihagyott pontokon nem javít eleget, vagy középen és magasan ront
    kDetailedPeaksRemain = 1u << 6,     // a zúgó csúcsokból jóval többet hagy meg, mint az Egyszerű
    kDetailedHasDips = 1u << 7,         // mély kioltás van a görbében: azt egyik korrekció sem javítja
    kDetailedNotBetter = 1u << 8,       // jó volna, de a kihagyott pontokon a mélyben nem ad többet az Egyszerűnél
};

/** Az ajánlás küszöbei. */
constexpr double kDetailedMinSnrDb = 12.0;          // a mérés jel-zaj viszonya (mint a mérés figyelmeztetése)
constexpr double kDetailedMinBassSnrDb = 15.0;      // az IR-ben, 45–300 Hz
constexpr double kDetailedCloseDb = 1.0;            // ennél kisebb korrekció mindenhol: nincs mit javítani
constexpr double kDetailedMinGainDb = 0.5;          // a mélyben legalább ennyi javulás a kihagyott pontokon
constexpr double kDetailedMaxMidLossDb = 0.1;       // középen és magasan legfeljebb ennyi romlás
constexpr double kDetailedMaxPeakExcessDb = 0.5;    // a csúcsokból legfeljebb ennyivel maradhat több, mint az Egyszerűnél
constexpr double kDetailedSimpleMinGainDb = 0.3;    // az Egyszerű legalább ennyit csökkentsen a csúcsokon
constexpr double kDetailedMinAdvantageDb = 0.2;     // a mélyben, a kihagyott pontokon ennyivel legyen jobb az Egyszerűnél

/** Egy oldal korrekciója a detailedGrid() rácsán. */
struct DetailedCurve {
    std::vector<double> db;             // szinttartalék nélkül
    std::vector<float> dipsHz;          // a kihagyott kioltások közepe
    double lowCutoffHz = kDetailedLoHz; // a hangfal −6 dB-es alsó pontja: alatta nincs emelés
};

struct DetailedResult {
    bool ok = false;                    // van szűrő (az ajánlástól függetlenül)
    size_t points = 0;
    std::array<DetailedCurve, 2> curve; // bal, jobb
    double preampDb = 0.0;              // közös szintcsökkentés (szinttartalék és szintigazítás); az IR már tartalmazza
    uint32_t irRate = kDetailedIrRate;
    std::array<std::vector<float>, 2> ir;
    std::array<std::vector<double>, 2> simple;   // az Egyszerű átvitele a rácson, szintcsökkentés nélkül
    double simplePreampDb = 0.0;                 // mint a preampDb
    std::array<std::vector<float>, 2> simpleIr;  // az Egyszerű minimumfázisú IR-je, a meghallgatáshoz
    double levelMatchDb = 0.0;          // szintigazítás nélkül a Részletes ennyivel hangosabb (negatív: halkabb) az Egyszerűnél
    DetailedCompare own;                // a számításban részt vett pontokon: ez túl szép, magában nem írható ki
    std::vector<DetailedFold> folds;    // kDetailedMinPoints alatt üres
    DetailedCompare heldOut;            // a folds átlaga
    double keptShare = NAN;             // a mélyhang-javulás mekkora része marad meg a kihagyott pontokon (0..1)
    DetailedAdvice advice = DetailedAdvice::None;
    uint32_t reasons = 0;               // DetailedReason bitek
};

namespace detailed_detail {

/** A g rács [lo, hi) részén vett teljesítményátlag (dB). */
inline double bandMeanDb(const std::vector<double>& v, double lo, double hi) {
    const auto& g = detailedGrid();
    double s = 0.0;
    int n = 0;
    for (size_t i = 0; i < g.size(); ++i)
        if (g[i] >= lo && g[i] <= hi) { s += std::pow(10.0, v[i] / 10.0); ++n; }
    return n > 0 && s > 0.0 ? 10.0 * std::log10(s / n) : 0.0;
}

inline void normalizeMid(std::vector<double>& v) {
    const double ref = bandMeanDb(v, 300.0, 3000.0);
    for (double& x : v) x -= ref;
}

/** Törtoktávos simítás teljesítményben, háromszög súllyal (mint smoothSpectrum, de duplapontosan, a saját rácson). */
inline std::vector<double> smooth(const std::vector<double>& v, int fraction, bool inPower = true) {
    const double half = 0.5 * kDetailedPpo / std::max(1, fraction);   // a félszélesség rácspontban
    const int r = static_cast<int>(std::ceil(half)) - 1, n = static_cast<int>(v.size());
    std::vector<double> p(v);
    if (inPower) for (double& x : p) x = std::pow(10.0, x / 10.0);
    std::vector<double> out(v.size());
    for (int i = 0; i < n; ++i) {
        double s = 0.0, w = 0.0;
        for (int k = std::max(0, i - r); k <= std::min(n - 1, i + r); ++k) {
            const double t = 1.0 - std::abs(k - i) / half;
            s += t * p[static_cast<size_t>(k)];
            w += t;
        }
        out[static_cast<size_t>(i)] = inPower ? 10.0 * std::log10(std::max(s / w, 1e-30)) : s / w;
    }
    return out;
}

/** Log-frekvencián lineáris interpoláció egy görbéből a saját rácsra (a széleken a szélső érték). */
inline std::vector<double> toGrid(const std::vector<FreqPoint>& c) {
    const auto& g = detailedGrid();
    std::vector<double> out(g.size(), 0.0);
    if (c.empty()) return out;
    size_t j = 0;
    for (size_t i = 0; i < g.size(); ++i) {
        while (j + 1 < c.size() && c[j + 1].freq <= g[i]) ++j;
        if (g[i] <= c.front().freq) out[i] = c.front().magDb;
        else if (j + 1 >= c.size()) out[i] = c.back().magDb;
        else {
            const double t = std::log(g[i] / c[j].freq) / std::log(static_cast<double>(c[j + 1].freq) / c[j].freq);
            out[i] = c[j].magDb + t * (static_cast<double>(c[j + 1].magDb) - c[j].magDb);
        }
    }
    return out;
}

inline bool guarded(double f, const std::vector<DetailedGuard>& guard) {
    return std::any_of(guard.begin(), guard.end(), [f](const DetailedGuard& z) { return f >= z.loHz && f <= z.hiHz; });
}

/** A rács egybefüggő védett szakaszai: [első, utolsó] index. */
inline std::vector<std::pair<size_t, size_t>> guardRuns(const std::vector<DetailedGuard>& guard) {
    const auto& g = detailedGrid();
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t i = 0; i < g.size(); ++i) {
        if (!guarded(g[i], guard)) continue;
        if (!out.empty() && out.back().second + 1 == i) out.back().second = i;
        else out.push_back({ i, i });
    }
    return out;
}

/** A védett szakaszok kitöltése a két szomszéd közti egyenessel: a benne mért érték semmit nem befolyásol. */
inline void bridge(std::vector<double>& v, const std::vector<std::pair<size_t, size_t>>& runs) {
    const size_t n = v.size();
    for (const auto& [a, b] : runs) {
        if (a == 0 && b + 1 == n) { std::fill(v.begin(), v.end(), 0.0); return; }
        const double l = a > 0 ? v[a - 1] : v[b + 1], r = b + 1 < n ? v[b + 1] : v[a - 1];
        for (size_t i = a; i <= b; ++i) v[i] = l + (r - l) * static_cast<double>(i - a + 1) / static_cast<double>(b - a + 2);
    }
}

/** Egy szelet (Hann-felfutás, 300 ms, az utolsó harmad lecseng) sávonkénti átlagos teljesítménye a saját rácson. */
inline std::vector<double> slicePower(const std::vector<float>& x, size_t peak, size_t pre, size_t post, uint32_t sr) {
    const auto& g = detailedGrid();
    const size_t begin = peak > pre ? peak - pre : 0, end = std::min(x.size(), peak + post);
    if (sr == 0 || end <= peak) return {};
    size_t n = 1;
    while (n < 5 * static_cast<size_t>(sr) || n < end - begin) n <<= 1;   // 0,2 Hz-es vagy finomabb binek
    std::vector<std::complex<double>> X(n);
    const size_t rise = peak - begin, len = end - begin, tail = (len - rise) / 3;
    for (size_t i = 0; i < len; ++i) {
        double w = 1.0;
        if (i < rise) w = 0.5 * (1.0 - std::cos(M_PI * static_cast<double>(i) / static_cast<double>(rise)));
        else if (i >= len - tail) w = 0.5 * (1.0 + std::cos(M_PI * static_cast<double>(i - (len - tail)) / static_cast<double>(tail)));
        X[i] = w * x[begin + i];
    }
    fftRadix2(X, false);
    const double bin = static_cast<double>(sr) / static_cast<double>(n), h = std::pow(2.0, 0.5 / kDetailedPpo);
    std::vector<double> out(g.size());
    for (size_t i = 0; i < g.size(); ++i) {
        size_t a = static_cast<size_t>(std::ceil(g[i] / h / bin)), b = static_cast<size_t>(std::floor(g[i] * h / bin));
        b = std::min(b, n / 2 - 1);
        if (a > b) a = b = std::min(n / 2 - 1, static_cast<size_t>(std::llround(g[i] / bin)));
        double s = 0.0;
        for (size_t k = a; k <= b; ++k) s += std::norm(X[k]);
        out[i] = s / static_cast<double>(b - a + 1);
    }
    return out;
}

inline double rms(const std::vector<double>& e, double lo, double hi, int sign) {
    const auto& g = detailedGrid();
    double s = 0.0;
    int n = 0;
    for (size_t i = 0; i < g.size(); ++i) {
        if (g[i] < lo || g[i] >= hi) continue;
        const double v = sign > 0 ? std::max(e[i], 0.0) : (sign < 0 ? std::min(e[i], 0.0) : e[i]);
        s += v * v;
        ++n;
    }
    return n ? std::sqrt(s / n) : 0.0;
}

inline void add(DetailedError& a, const DetailedError& b, double w) {
    a.peaks += w * b.peaks; a.dips += w * b.dips; a.bass += w * b.bass; a.mid += w * b.mid;
}
inline void add(DetailedCompare& a, const DetailedCompare& b, double w) {
    add(a.none, b.none, w); add(a.simple, b.simple, w); add(a.detailed, b.detailed, w);
}

} // namespace detailed_detail

/** Egy megtartott IR kiértékelése. raw: ugyanennek az oldalnak a 240 pontos görbéje (StoredPoint::rawLeft / rawRight). */
inline DetailedChannel detailedChannel(const StoredIr& s, uint32_t sr, const std::vector<FreqPoint>& micCal,
                                       const std::vector<FreqPoint>& raw) {
    namespace d = detailed_detail;
    DetailedChannel c;
    if (s.ir.size() < 2 || sr == 0 || !(s.peak > 0.0) || s.peak >= static_cast<double>(s.ir.size())) return c;
    const size_t peak = static_cast<size_t>(std::llround(s.peak));
    const size_t post = static_cast<size_t>(std::llround(kDetailedPostMs * 0.001 * sr));
    // A tárolt elő-rész a mérőjel hosszához van igazítva (deconvPreMs): a szelet is onnan indul
    const size_t pre = std::min(peak, s.pre > 0 ? s.pre : static_cast<size_t>(std::llround(kLongIrPreMs * 0.001 * sr)));
    const std::vector<double> p = d::slicePower(s.ir, peak, pre, post, sr);
    if (p.empty()) return c;

    const auto& g = detailedGrid();
    std::vector<FreqPoint> mag(g.size());
    for (size_t i = 0; i < g.size(); ++i)
        mag[i] = { static_cast<float>(g[i]), static_cast<float>(10.0 * std::log10(std::max(p[i], 1e-30))), 0.0f };
    applyMicCalibration(mag, micCal);
    std::vector<double> v(g.size());
    for (size_t i = 0; i < g.size(); ++i) v[i] = mag[i].magDb;
    d::normalizeMid(v);
    c.db.assign(v.begin(), v.end());
    c.simpleRaw = raw;

    // A zaj ugyanilyen szeletből, az IR végén, ahol a szoba hangja már lecsengett (legalább 0,5 s-mal a csúcs után)
    if (s.ir.size() >= peak + sr / 2 + pre + post) {
        const std::vector<double> q = d::slicePower(s.ir, s.ir.size() - post, pre, post, sr);
        std::vector<double> snr;
        for (size_t i = 0; i < g.size(); ++i)
            if (g[i] >= 45.0 && g[i] < 300.0) snr.push_back(10.0 * std::log10(std::max(p[i], 1e-30) / std::max(q[i], 1e-30)));
        std::nth_element(snr.begin(), snr.begin() + static_cast<std::ptrdiff_t>(snr.size() / 2), snr.end());
        c.bassSnrDb = snr[snr.size() / 2];
    }
    return c;
}

/** Egy tárolt „both” pont kiértékelése. Hiányzó IR vagy egycsatornás mérés: complete() = false. */
inline DetailedPoint detailedPoint(const StoredPoint& p, uint32_t sr, const std::vector<FreqPoint>& micCal) {
    DetailedPoint o;
    o.id = p.id;
    o.snrDb = p.snrDb;
    o.phoneMic = p.phoneMic;
    for (const StoredIr& s : p.irs) {
        if (s.channel == "left") o.ch[0] = detailedChannel(s, sr, micCal, p.rawLeft);
        else if (s.channel == "right") o.ch[1] = detailedChannel(s, sr, micCal, p.rawRight);
    }
    return o;
}

/**
 * Egy oldal korrekciós görbéje a pontok menetéből.
 * @param pts    a pontok menete (DetailedChannel::db)
 * @param target a célgörbe (buildTargetCurve), bármilyen növekvő rácson; üres: 0 dB
 * @param guard  védett sávok: a bennük mért érték nem számít, a korrekció ott a két szél közül a 0 dB-hez közelebbi
 */
inline DetailedCurve detailedCurve(const std::vector<const std::vector<float>*>& pts, const std::vector<FreqPoint>& target,
                                   const std::vector<DetailedGuard>& guard = {}, const DetailedLimits& lim = {}) {
    namespace d = detailed_detail;
    const auto& g = detailedGrid();
    const size_t n = g.size();
    DetailedCurve r;
    r.db.assign(n, 0.0);
    if (pts.empty()) return r;
    const auto runs = d::guardRuns(guard);

    // Egyenlő súlyú teljesítményátlag, pontonként azonos középszinten
    std::vector<double> avg(n, 0.0);
    for (const auto* p : pts) {
        if (!p || p->size() != n) return r;
        std::vector<double> v(p->begin(), p->end());
        d::bridge(v, runs);
        d::normalizeMid(v);
        for (size_t i = 0; i < n; ++i) avg[i] += std::pow(10.0, v[i] / 10.0);
    }
    for (double& x : avg) x = 10.0 * std::log10(std::max(x / static_cast<double>(pts.size()), 1e-30));
    d::normalizeMid(avg);

    const std::vector<double> sl = d::smooth(avg, lim.smoothLow), sh = d::smooth(avg, lim.smoothHigh);
    std::vector<double> a(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = std::clamp(std::log2(g[i] / 300.0) / std::log2(1000.0 / 300.0), 0.0, 1.0);
        a[i] = (1.0 - t) * sl[i] + t * sh[i];
    }
    d::normalizeMid(a);

    // A hangfal alsó határa: −6 dB a közép átlagához képest (mint calculateAutoEq)
    double mid = 0.0;
    int midN = 0;
    for (size_t i = 0; i < n; ++i)
        if (g[i] >= 300.0 && g[i] <= 3000.0) { mid += a[i]; ++midN; }
    mid /= std::max(1, midN);
    r.lowCutoffHz = 300.0;
    for (size_t i = 0; i < n && g[i] <= 300.0; ++i)
        if (a[i] >= mid - 6.0) { r.lowCutoffHz = g[i]; break; }

    // Kioltás: keskeny, mély völgy az átlagban; a két szélén 3-3 rácsponttal (1/16 oktáv) szélesítve
    const std::vector<double> fine = d::smooth(avg, 12), wide = d::smooth(avg, 1);
    std::vector<bool> dip(n, false);
    for (size_t i = 0; i < n;) {
        if (!(fine[i] < wide[i] - lim.dipDb)) { ++i; continue; }
        size_t e = i, lowest = i;
        for (; e < n && fine[e] < wide[e] - lim.dipDb; ++e)
            if (fine[e] < fine[lowest]) lowest = e;
        for (size_t k = i > 3 ? i - 3 : 0; k < std::min(n, e + 3); ++k) dip[k] = true;
        if (g[lowest] >= r.lowCutoffHz && g[lowest] <= lim.fullHiHz) r.dipsHz.push_back(static_cast<float>(g[lowest]));
        i = e;
    }

    const std::vector<double> tgt = d::toGrid(target);
    std::vector<double> c(n);
    for (size_t i = 0; i < n; ++i) {
        double v = std::clamp(tgt[i] - a[i], -lim.maxCutDb, lim.maxBoostDb);
        if (v > 0.0) v = dip[i] ? 0.0 : v * std::clamp(std::log2(g[i] / r.lowCutoffHz) * 3.0, 0.0, 1.0);
        v *= std::clamp(std::log2(g[i] / kDetailedLoHz) / std::log2(lim.fadeLoHz / kDetailedLoHz), 0.0, 1.0);
        v *= 1.0 - std::clamp(std::log2(g[i] / lim.fullHiHz) / std::log2(lim.fadeHiHz / lim.fullHiHz), 0.0, 1.0);
        c[i] = v;
    }
    // Védett sáv: a két szél közül a 0 dB-hez közelebbi; ellentétes előjelnél 0
    for (const auto& [s, e] : runs) {
        const double l = s > 0 ? c[s - 1] : 0.0, h = e + 1 < n ? c[e + 1] : 0.0;
        const double v = l * h <= 0.0 ? 0.0 : (std::abs(l) < std::abs(h) ? l : h);
        for (size_t i = s; i <= e; ++i) c[i] = v;
    }
    r.db = d::smooth(c, 12, false);   // a korlátok törései: a súlyozott átlag egyik korlátot sem lépi túl
    return r;
}

/**
 * Az Egyszerű korrekció (calculateAutoEq, a program mai javaslata) átvitele a saját rácson, oldalanként, mint a mérésnél
 * (MeasurementManager::finalize). guard: a mérésvezénylő védett sávjai (növekvő, egymást nem átfedő).
 */
inline std::vector<double> detailedSimpleCurve(const std::vector<const std::vector<FreqPoint>*>& raws,
                                               const std::vector<FreqPoint>& target, const MeasureConfig& cfg,
                                               const std::vector<DetailedGuard>& guard = {}) {
    const auto& g = detailedGrid();
    std::vector<double> out(g.size(), 0.0);
    std::vector<std::vector<FreqPoint>> raw, sm;
    for (const auto* r : raws) {
        raw.push_back(*r);
        sm.push_back(smoothSpectrum(*r, cfg.smoothingFraction));
    }
    std::vector<FreqPoint> a = powerAveragePositions(sm), ar = powerAveragePositions(raw);
    const float ref = midbandMeanDb(a);
    for (auto& p : a) p.magDb -= ref;
    for (auto& p : ar) p.magDb -= ref;
    const AutoEqResult eq = calculateAutoEq(a, target, static_cast<uint32_t>(std::max(0, cfg.maxBands)), cfg.maxBoostDb,
                                            cfg.maxCutDb, cfg.eqLimits, ar, guard);
    for (const AutoEqBand& b : eq.bands)
        for (size_t i = 0; i < g.size(); ++i) out[i] += evalFilterDb(b, static_cast<float>(g[i]));
    return out;
}

/** Egy pont egy oldalának eltérése a céltól a corr korrekcióval (szinttartalék nélkül is ugyanaz: a középszint igazított). */
inline DetailedError detailedError(const std::vector<float>& db, const std::vector<double>& corr, const std::vector<FreqPoint>& target,
                                   const std::vector<DetailedGuard>& guard = {}) {
    namespace d = detailed_detail;
    std::vector<double> v(db.begin(), db.end());
    if (v.size() != detailedGrid().size() || corr.size() != v.size()) return {};
    d::bridge(v, d::guardRuns(guard));
    for (size_t i = 0; i < v.size(); ++i) v[i] += corr[i];
    v = d::smooth(v, 6);
    d::normalizeMid(v);
    const std::vector<double> t = d::toGrid(target);
    for (size_t i = 0; i < v.size(); ++i) v[i] -= t[i];
    return { d::rms(v, 45.0, 300.0, 1), d::rms(v, 45.0, 300.0, -1), d::rms(v, 45.0, 300.0, 0), d::rms(v, 300.0, 8000.0, 0) };
}

/** Minimumfázisú IR a rácson megadott görbéből, preampDb-vel eltolva. Üres, ha a számítás nem véges. */
inline std::vector<float> detailedIr(const std::vector<double>& curveDb, double preampDb, uint32_t sr = kDetailedIrRate,
                                     size_t frames = kDetailedIrFrames) {
    const auto& g = detailedGrid();
    if (curveDb.size() != g.size() || sr == 0 || frames < 16) return {};
    size_t n = 1;
    while (n < 4 * frames) n <<= 1;   // négyszeres hossz a kepsztrum átlapolása ellen
    std::vector<std::complex<double>> X(n);
    const double bin = static_cast<double>(sr) / static_cast<double>(n);
    for (size_t k = 0; k <= n / 2; ++k) {
        // A rács a 20 Hz-től egyenletes log-frekvencián; a két végén a szélső érték
        const double pos = k == 0 ? 0.0 : std::clamp(std::log2(static_cast<double>(k) * bin / g.front()) * kDetailedPpo, 0.0,
                                                     static_cast<double>(g.size() - 1));
        const size_t i = std::min(static_cast<size_t>(pos), g.size() - 2);
        const double db = curveDb[i] + (pos - static_cast<double>(i)) * (curveDb[i + 1] - curveDb[i]);
        X[k] = std::pow(10.0, (db + preampDb) / 20.0);
        if (k > 0 && k < n / 2) X[n - k] = X[k];
    }
    MinPhaseSpectrum mp = minimumPhaseSpectrum(X);
    if (mp.H.empty()) return {};
    fftRadix2(mp.H, true);
    std::vector<float> h(frames);
    const size_t tail = frames / 4;
    for (size_t i = 0; i < frames; ++i) {
        double v = mp.H[i].real();
        if (i >= frames - tail) v *= 0.5 * (1.0 + std::cos(M_PI * static_cast<double>(i - (frames - tail) + 1) / static_cast<double>(tail)));
        if (!std::isfinite(v)) return {};
        h[i] = static_cast<float>(v);
    }
    return h;
}

/**
 * A korrekció utáni hang becsült hangossága (dB, csak összevetésre): rózsaszín zaj a szobában, az ITU-R BS.1770
 * K-súlyozásának analóg alakjával, a két oldal együtt. room: a pontok átlagos teljesítménye oldalanként, a rácson.
 */
inline double detailedLevelDb(const std::array<std::vector<double>, 2>& room, const std::array<std::vector<double>, 2>& corr) {
    const auto& g = detailedGrid();
    const double vh = std::pow(10.0, 3.99984385397 / 20.0), vb = std::pow(vh, 0.499666774155);
    double sum = 0.0;
    for (size_t i = 0; i < g.size(); ++i) {   // a rács log-frekvencián egyenletes: egyenlő súly = rózsaszín zaj
        const std::complex<double> h(0.0, g[i] / 38.1354709), s(0.0, g[i] / 1681.97445);
        const std::complex<double> hp = h * h / (h * h + h / 0.500327037 + 1.0);
        const std::complex<double> shelf = (vh * s * s + vb * s / 0.707175237 + 1.0) / (s * s + s / 0.707175237 + 1.0);
        for (size_t k = 0; k < 2; ++k) sum += std::norm(hp * shelf) * room[k][i] * std::pow(10.0, corr[k][i] / 10.0);
    }
    return 10.0 * std::log10(std::max(sum / static_cast<double>(g.size()), 1e-30));
}

/** Az ajánlás a kész számokból. A bemenet az r mezői; a kizáró okokat (nincs adat, telefon, zaj) az r.reasons már tartalmazza. */
inline void detailedAdvise(DetailedResult& r) {
    r.advice = DetailedAdvice::None;
    if (r.reasons & (kDetailedNoData | kDetailedPhoneMic | kDetailedNoisy | kDetailedAlreadyClose)) return;
    if (r.folds.empty()) {
        // Arrébb nem ellenőrizhető: a Részletes nem ajánlható, az Egyszerű csak akkor, ha a mért helyen csökkenti a csúcsokat
        r.reasons |= kDetailedTooFewPoints;
        if (r.own.none.peaks - r.own.simple.peaks >= kDetailedSimpleMinGainDb) r.advice = DetailedAdvice::Simple;
        return;
    }
    const DetailedCompare& h = r.heldOut;
    if (h.none.bass - h.detailed.bass < kDetailedMinGainDb || h.detailed.mid - h.none.mid > kDetailedMaxMidLossDb) r.reasons |= kDetailedNoGain;
    if (h.detailed.peaks - h.simple.peaks > kDetailedMaxPeakExcessDb) r.reasons |= kDetailedPeaksRemain;
    if (!(r.reasons & (kDetailedNoGain | kDetailedPeaksRemain))) {
        // Ha a kettő arrébb ülve egyforma (vagy az Egyszerű a jobb), az egyszerűbb megoldás az ajánlott. A tűrés: a határon
        // álló, pontosan 0,2 dB-es előny ne a lebegőpontos kerekítésen múljon
        if (h.simple.bass - h.detailed.bass >= kDetailedMinAdvantageDb - 1e-9) r.advice = DetailedAdvice::Detailed;
        else {
            r.reasons |= kDetailedNotBetter;
            r.advice = DetailedAdvice::Simple;
        }
    } else if (h.none.peaks - h.simple.peaks >= kDetailedSimpleMinGainDb) r.advice = DetailedAdvice::Simple;
}

/**
 * A teljes számítás: korrekció, IR, kihagyásos ellenőrzés, ajánlás. Másolatokon dolgozik, zárat nem tart.
 * @param pts    a korrekció nélküli pontok (detailedPoint); a hiányos pontok kimaradnak
 * @param target a célgörbe (buildTargetCurve)
 * @param cfg    a mérés beállítása: az Egyszerű ugyanezzel számol, mint a mérésvezénylő
 * @param guard  védett sávok, növekvő és egymást nem átfedő (mergeGuards): az Egyszerű is ezt kapja
 * @param stop   ha true-t ad, a számítás megáll, és az eredmény ok = false
 */
inline DetailedResult computeDetailedCorrection(const std::vector<DetailedPoint>& pts, const std::vector<FreqPoint>& target,
                                                const MeasureConfig& cfg, const std::vector<DetailedGuard>& guard = {},
                                                const std::function<bool()>& stop = nullptr, const DetailedLimits& lim = {}) {
    namespace d = detailed_detail;
    DetailedResult r;
    std::vector<const DetailedPoint*> use;
    for (const auto& p : pts) {
        if (p.phoneMic) r.reasons |= kDetailedPhoneMic;
        if (!p.complete()) continue;
        use.push_back(&p);
        const auto low = [](const DetailedChannel& c) { return std::isfinite(c.bassSnrDb) && c.bassSnrDb < kDetailedMinBassSnrDb; };
        if (p.snrDb < kDetailedMinSnrDb || low(p.ch[0]) || low(p.ch[1])) r.reasons |= kDetailedNoisy;
    }
    r.points = use.size();
    if (use.empty()) { r.reasons |= kDetailedNoData; return r; }
    if (r.reasons & kDetailedPhoneMic) return r;   // telefonos mérésből nincs korrekció (K30)

    // A skip-edik pont nélküli korrekció (npos: mind)
    const auto dense = [&](size_t side, size_t skip) {
        std::vector<const std::vector<float>*> v;
        for (size_t i = 0; i < use.size(); ++i) if (i != skip) v.push_back(&use[i]->ch[side].db);
        return detailedCurve(v, target, guard, lim);
    };
    const auto simple = [&](size_t side, size_t skip) {
        std::vector<const std::vector<FreqPoint>*> v;
        for (size_t i = 0; i < use.size(); ++i) if (i != skip) v.push_back(&use[i]->ch[side].simpleRaw);
        return detailedSimpleCurve(v, target, cfg, guard);
    };
    const std::vector<double> zero(detailedGrid().size(), 0.0);
    const auto compare = [&](const DetailedPoint& p, const std::array<std::vector<double>, 2>& s, const std::array<std::vector<double>, 2>& f) {
        DetailedCompare c;
        for (size_t k = 0; k < 2; ++k) {
            d::add(c.none, detailedError(p.ch[k].db, zero, target, guard), 0.5);
            d::add(c.simple, detailedError(p.ch[k].db, s[k], target, guard), 0.5);
            d::add(c.detailed, detailedError(p.ch[k].db, f[k], target, guard), 0.5);
        }
        return c;
    };

    constexpr size_t kAll = std::numeric_limits<size_t>::max();
    std::array<std::vector<double>, 2>& sAll = r.simple;
    std::array<std::vector<double>, 2> fAll;
    double top = 0.0, simpleTop = 0.0, largest = 0.0;
    for (size_t k = 0; k < 2; ++k) {
        r.curve[k] = dense(k, kAll);
        fAll[k] = r.curve[k].db;
        sAll[k] = simple(k, kAll);
        for (double v : fAll[k]) { top = std::max(top, v); largest = std::max(largest, std::abs(v)); }
        for (double v : sAll[k]) simpleTop = std::max(simpleTop, v);
        if (!r.curve[k].dipsHz.empty()) r.reasons |= kDetailedHasDips;
    }
    if (largest < kDetailedCloseDb) r.reasons |= kDetailedAlreadyClose;
    const double w = 1.0 / static_cast<double>(use.size());
    for (const auto* p : use) d::add(r.own, compare(*p, sAll, fAll), w);

    if (use.size() >= kDetailedMinPoints) {
        for (size_t i = 0; i < use.size(); ++i) {
            if (stop && stop()) return r;
            DetailedFold f;
            f.pointId = use[i]->id;
            f.err = compare(*use[i], { simple(0, i), simple(1, i) }, { dense(0, i).db, dense(1, i).db });
            d::add(r.heldOut, f.err, w);
            r.folds.push_back(std::move(f));
        }
        const double own = r.own.none.bass - r.own.detailed.bass, held = r.heldOut.none.bass - r.heldOut.detailed.bass;
        if (own > 0.1) r.keptShare = std::clamp(held / own, 0.0, 1.0);
    }
    detailedAdvise(r);

    if (stop && stop()) return r;
    std::array<std::vector<double>, 2> room;
    for (size_t k = 0; k < 2; ++k) {
        room[k].assign(detailedGrid().size(), 0.0);
        for (const auto* p : use) {
            std::vector<double> v(p->ch[k].db.begin(), p->ch[k].db.end());
            d::bridge(v, d::guardRuns(guard));
            for (size_t i = 0; i < v.size(); ++i) room[k][i] += w * std::pow(10.0, v[i] / 10.0);
        }
    }
    r.preampDb = -(top + lim.headroomExtraDb);
    r.simplePreampDb = -(simpleTop + lim.headroomExtraDb);
    r.levelMatchDb = (detailedLevelDb(room, fAll) + r.preampDb) - (detailedLevelDb(room, sAll) + r.simplePreampDb);
    (r.levelMatchDb > 0.0 ? r.preampDb : r.simplePreampDb) -= std::abs(r.levelMatchDb);
    for (size_t k = 0; k < 2; ++k) {
        r.ir[k] = detailedIr(fAll[k], r.preampDb);
        r.simpleIr[k] = detailedIr(sAll[k], r.simplePreampDb);
        if (r.ir[k].empty() || r.simpleIr[k].empty() || (stop && stop())) { r.ir = r.simpleIr = {}; return r; }
    }
    r.ok = true;
    return r;
}

} // namespace aqulify::room
