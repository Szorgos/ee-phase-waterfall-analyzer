#pragma once
/**
 * @file room_acoustics.hpp
 * @brief Teremakusztikai paraméterek a mért (hosszú) impulzusválaszból: EDT, T20, T30, C50, C80, D50, Ts,
 *        oktáv- vagy harmadoktáv-sávonként és szélessávban (R1).
 *
 * Források (a képletek a nyilvános szakirodalomból; szabványszöveget nem másolunk):
 *  - ISO 3382-1:2009 és ISO 3382-2:2008: a paraméterek definíciója; a kiértékelési tartományok (EDT 0…−10 dB,
 *    T20 −5…−25 dB, T30 −5…−35 dB, mindegyik 60 dB-re vetítve); a nemlinearitás ξ = 1000·(1 − r²) ‰ és a görbület
 *    C = 100·(T30/T20 − 1) %; a közvetlen hang érkezése az a pont, ahol a szélessávú IR először eléri a csúcsánál
 *    20 dB-lel kisebb szintet.
 *  - Schroeder, M. R. (1965): New Method of Measuring Reverberation Time, JASA 37 – visszafelé integrálás.
 *  - Lundeby, A. et al. (1995): Uncertainties of Measurements in Room Acoustics, Acustica 81 – a zajszint és a
 *    csonkítási pont iteratív becslése, a levágott farok energiájának pótlása.
 *  - IEC 61260-1:2014: sávközepek 10-es alappal (G = 10^(3/10), fm = 1000·G^(x/b)), sávhatárok fm·G^(∓1/(2b)).
 *  - Jacobsen, F. (1987): A note on acoustic decay measurements, JSV 115 – a sávszűrő saját lecsengése
 *    torzítja az eredményt, ha a sávszélesség és az utózengési idő szorzata B·T < 16.
 *
 * Saját döntések (nem szabványból):
 *  - Sávszűrés FFT-tartományban, nulla fázissal: |H(f)| egy 6. rendű Butterworth-sáváteresztő amplitúdója
 *    (harmadrendű aluláteresztő prototípus), a sávhatárokon −3 dB. Az IR nullákkal legalább kétszeres hosszra
 *    egészül ki, így a körkörös átfedés a levágott, negatív időbe esik.
 *  - Érvényesség: egy tartomány csak akkor ad számot, ha a csúcs–zaj arány (INR) legalább a tartomány
 *    dinamikája + 15 dB (EDT: 25 dB, T20: 35 dB, T30: 45 dB). A T20/T30 határ a tervből jön (ISO 3382 szerinti
 *    dinamikatartomány-feltétel), az EDT-é ugyanennek a mintának a folytatása.
 *  - INR: a Lundeby-féle első regressziós egyenes értéke a közvetlen hang érkezésénél, mínusz a zajszint.
 *
 * Szálkezelés: tisztán számoló függvények (foglalnak), csak háttérszálról hívandók – a valós idejű szálról soha.
 */

#include "deconv.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aqulify::room {

/** Egy oktáv- vagy harmadoktávsáv: névleges és pontos középfrekvencia, sávhatárok (Hz). */
struct AcousticBand {
    double nominal = 0.0;
    double fm = 0.0;
    double f1 = 0.0;
    double f2 = 0.0;
};

/** Sávkészlet: oktávban 63 Hz – 8 kHz (8 sáv), harmadoktávban 50 Hz – 10 kHz (24 sáv). */
inline std::vector<AcousticBand> acousticBands(bool third) {
    static const double kOct[] = { 63, 125, 250, 500, 1000, 2000, 4000, 8000 };
    static const double kThird[] = { 50,   63,   80,   100,  125,  160,  200,  250,  315,  400,  500,  630,
                                      800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000 };
    const double G = std::pow(10.0, 0.3);
    const int b = third ? 3 : 1;
    const int x0 = third ? -13 : -4;   // harmadoktávban x = −13…10, oktávban x = −4…3 (x/b oktávlépés)
    const size_t count = third ? 24 : 8;
    std::vector<AcousticBand> out;
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        AcousticBand bd;
        bd.nominal = third ? kThird[i] : kOct[i];
        bd.fm = 1000.0 * std::pow(G, static_cast<double>(x0 + static_cast<int>(i)) / b);
        bd.f1 = bd.fm * std::pow(G, -1.0 / (2.0 * b));
        bd.f2 = bd.fm * std::pow(G, 1.0 / (2.0 * b));
        out.push_back(bd);
    }
    return out;
}

/**
 * Nulla fázisú sávszűrő-bank: az IR FFT-je egyszer készül, sávonként csak a szorzás és az inverz FFT fut.
 */
class AcousticFilterBank {
public:
    AcousticFilterBank(const std::vector<float>& ir, uint32_t sampleRate) : len_(ir.size()), sr_(sampleRate) {
        n_ = 1;
        while (n_ < 2 * std::max<size_t>(len_, 1)) n_ <<= 1;
        X_.assign(n_, {});
        for (size_t i = 0; i < len_; ++i) X_[i] = ir[i];
        fftRadix2(X_, false);
    }

    /** A sáv 6. rendű Butterworth-amplitúdója az f frekvencián (a sávközépen 1, a határokon 1/√2). */
    static double magnitude(const AcousticBand& b, double f) {
        if (f <= 0.0) return 0.0;
        const double qr = b.fm / (b.f2 - b.f1);
        const double w = qr * (f / b.fm - b.fm / f);
        return 1.0 / std::sqrt(1.0 + w * w * w * w * w * w);
    }

    /** A sávszűrt IR (az eredeti hosszban). */
    std::vector<double> filter(const AcousticBand& b) const {
        std::vector<std::complex<double>> Y(n_);
        const double binHz = static_cast<double>(sr_) / static_cast<double>(n_);
        for (size_t k = 1; k < n_ / 2; ++k) {
            const double g = magnitude(b, k * binHz);
            Y[k] = X_[k] * g;
            Y[n_ - k] = X_[n_ - k] * g;
        }
        Y[n_ / 2] = X_[n_ / 2] * magnitude(b, 0.5 * sr_);   // a DC-t (k = 0) a sáváteresztő kiszűri
        fftRadix2(Y, true);
        std::vector<double> out(len_);
        for (size_t i = 0; i < len_; ++i) out[i] = Y[i].real();
        return out;
    }

private:
    size_t len_ = 0;
    size_t n_ = 1;
    uint32_t sr_ = 48000;
    std::vector<std::complex<double>> X_;
};

/** A közvetlen hang érkezése: az első minta a csúcsig, ahol |h| ≥ a csúcs −20 dB-e (ISO 3382-1). */
inline size_t directSoundOnset(const std::vector<float>& ir) {
    float mx = 0.0f;
    size_t pk = 0;
    for (size_t i = 0; i < ir.size(); ++i)
        if (std::fabs(ir[i]) > mx) { mx = std::fabs(ir[i]); pk = i; }
    const float thr = mx * 0.1f;
    for (size_t i = 0; i <= pk; ++i)
        if (std::fabs(ir[i]) >= thr) return i;
    return pk;
}

/** y = a + b·t legkisebb négyzetes illesztése; r: korrelációs együttható. */
struct LineFit {
    bool ok = false;
    double a = 0.0, b = 0.0, r = 0.0;
};

inline LineFit fitLine(const std::vector<double>& t, const std::vector<double>& y, size_t i0, size_t i1) {
    LineFit f;
    if (i1 > t.size()) i1 = t.size();
    if (i1 < i0 + 2) return f;
    const double n = static_cast<double>(i1 - i0);
    double st = 0, sy = 0;
    for (size_t i = i0; i < i1; ++i) { st += t[i]; sy += y[i]; }
    const double mt = st / n, my = sy / n;
    double sxx = 0, sxy = 0, syy = 0;
    for (size_t i = i0; i < i1; ++i) {
        const double dt = t[i] - mt, dy = y[i] - my;
        sxx += dt * dt; sxy += dt * dy; syy += dy * dy;
    }
    if (sxx <= 0.0) return f;
    f.b = sxy / sxx;
    f.a = my - f.b * mt;
    f.r = syy > 0.0 ? sxy / std::sqrt(sxx * syy) : 0.0;
    f.ok = true;
    return f;
}

/** A Lundeby-féle becslés eredménye (az idő a közvetlen hang érkezésétől, s; a szint abszolút dB-ben). */
struct LundebyResult {
    bool ok = false;
    double noiseDb = 0.0;      // a háttérzaj szintje (mintánkénti energia, dB)
    double inrDb = 0.0;        // a lecsengés kezdete és a zaj különbsége
    size_t cross = 0;          // a csonkítási pont (minta)
    double compensation = 0.0; // a csonkítás utáni, modellezett farok energiája (mintánkénti energiák összege)
    double lateSlope = 0.0;    // a késői lecsengés meredeksége (dB/s, negatív)
};

namespace detail {
/** Mintánkénti energia átlaga L mintás blokkokban, dB-ben; az idő a blokk közepe (s). */
inline void envelopeDb(const std::vector<double>& e, size_t L, uint32_t sr, std::vector<double>& t, std::vector<double>& db) {
    t.clear();
    db.clear();
    if (L == 0) L = 1;
    for (size_t s = 0; s + L <= e.size(); s += L) {
        double m = 0.0;
        for (size_t i = s; i < s + L; ++i) m += e[i];
        m /= static_cast<double>(L);
        t.push_back((static_cast<double>(s) + 0.5 * static_cast<double>(L)) / sr);
        db.push_back(10.0 * std::log10(std::max(m, 1e-300)));
    }
}

inline double meanDb(const std::vector<double>& e, size_t from) {
    if (from >= e.size()) from = e.size() > 0 ? e.size() - 1 : 0;
    double m = 0.0;
    for (size_t i = from; i < e.size(); ++i) m += e[i];
    m /= static_cast<double>(std::max<size_t>(1, e.size() - from));
    return 10.0 * std::log10(std::max(m, 1e-300));
}
}  // namespace detail

/**
 * A zajszint, a csonkítási pont és a farok-pótlás Lundeby iterációjával. e: mintánkénti energia (h²) a közvetlen
 * hang érkezésétől. Lépések: (1) 10 ms-os burkoló; (2) zaj az utolsó 10 %-ból; (3) regresszió a burkoló csúcsától
 * a zaj + 10 dB-ig; (4) metszéspont; (5–9) legfeljebb 5 iteráció: 10 dB-enként 5 blokkos burkoló, a zaj a
 * metszésponton túli 7,5 dB-es lecsengésnek megfelelő ponttól (legalább az utolsó 10 %), a regresszió a zaj fölött
 * 7,5 dB-től 20 dB-es tartományban, új metszéspont.
 */
inline LundebyResult lundeby(const std::vector<double>& e, uint32_t sr) {
    LundebyResult r;
    const size_t n = e.size();
    if (sr == 0 || n < static_cast<size_t>(0.05 * sr)) return r;
    const double lenSec = static_cast<double>(n) / sr;
    std::vector<double> t, db;
    detail::envelopeDb(e, std::max<size_t>(1, sr / 100), sr, t, db);
    if (db.size() < 3) return r;
    double noise = detail::meanDb(e, n - n / 10);
    const size_t iMax = static_cast<size_t>(std::max_element(db.begin(), db.end()) - db.begin());
    const double maxDb10 = db[iMax];
    size_t iEnd = iMax + 1;
    while (iEnd < db.size() && db[iEnd] > noise + 10.0) ++iEnd;
    LineFit first = fitLine(t, db, iMax, iEnd);
    if (!first.ok || first.b >= 0.0) return r;
    LineFit line = first;
    double tc = std::clamp((noise - line.a) / line.b, t[iMax], lenSec);
    for (int it = 0; it < 5; ++it) {
        const double blockSec = std::clamp(10.0 / -line.b / 5.0, 0.002, 0.1);
        const size_t L = std::max<size_t>(1, static_cast<size_t>(blockSec * sr));
        detail::envelopeDb(e, L, sr, t, db);
        if (db.size() < 3) break;
        double tn = tc + 7.5 / -line.b;
        tn = std::min(tn, 0.9 * lenSec);
        noise = detail::meanDb(e, static_cast<size_t>(tn * sr));
        const double lo = noise + 7.5, hi = lo + 20.0;
        const size_t jMax = static_cast<size_t>(std::max_element(db.begin(), db.end()) - db.begin());
        size_t j0 = jMax;
        while (j0 < db.size() && db[j0] > hi) ++j0;
        size_t j1 = j0;
        while (j1 < db.size() && db[j1] >= lo) ++j1;
        const LineFit f = fitLine(t, db, j0, j1);
        if (!f.ok || f.b >= 0.0) break;
        line = f;
        const double tcNew = std::clamp((noise - line.a) / line.b, 0.0, lenSec);
        const bool done = std::fabs(tcNew - tc) < blockSec;
        tc = tcNew;
        if (done) break;
    }
    r.ok = true;
    r.noiseDb = noise;
    r.inrDb = std::min(first.a, maxDb10) - noise;
    r.cross = std::min(n, static_cast<size_t>(std::llround(tc * sr)));
    r.lateSlope = line.b;
    // A metszésponton túli farok: e(t) = 10^((a + b·t)/10) mintánként, ∫_tc^∞ · sr = 10^((a+b·tc)/10)·sr·10/(−b·ln10)
    r.compensation = std::pow(10.0, (line.a + line.b * tc) / 10.0) * sr * 10.0 / (-line.b * std::log(10.0));
    return r;
}

/** Egy kiértékelési tartomány eredménye. status: "ok" | "low_inr" | "no_range" | "no_decay". */
struct DecayParam {
    std::string status = "no_decay";
    double sec = 0.0;   // 60 dB-re vetített idő
    double r = 0.0;     // korrelációs együttható (lecsengésnél negatív)
    double xi = 0.0;    // nemlinearitás, ‰
};

/** Egy sáv (vagy a szélessáv) teremakusztikai paraméterei. */
struct BandAcoustics {
    double nominal = 0.0;       // 0: szélessáv
    double bandwidthHz = 0.0;   // 0: szélessáv
    DecayParam edt, t20, t30;
    bool hasCurvature = false;
    double curvaturePct = 0.0;
    bool lundebyOk = false;
    double inrDb = 0.0;
    double crossMs = 0.0;
    double c50 = 0.0, c80 = 0.0, d50 = 0.0, tsMs = 0.0;
    bool energyOk = false;
    bool filterLimited = false;
};

/** Az EDT/T20/T30 érvényességi küszöbe (INR, dB): a tartomány dinamikája + 15 dB. */
constexpr double kInrEdtDb = 25.0;
constexpr double kInrT20Db = 35.0;
constexpr double kInrT30Db = 45.0;

namespace detail {
inline DecayParam decayRange(const std::vector<double>& edcDb, uint32_t sr, double hi, double lo, double minInr,
                             const LundebyResult& lb) {
    DecayParam p;
    if (!lb.ok) return p;
    if (lb.inrDb < minInr) { p.status = "low_inr"; return p; }
    size_t i0 = 0;
    while (i0 < edcDb.size() && edcDb[i0] > hi) ++i0;
    size_t i1 = i0;
    while (i1 < edcDb.size() && edcDb[i1] > lo) ++i1;
    if (i1 >= edcDb.size()) { p.status = "no_range"; return p; }
    std::vector<double> tt(i1 + 1);
    for (size_t i = 0; i <= i1; ++i) tt[i] = static_cast<double>(i) / sr;
    const LineFit f = fitLine(tt, edcDb, i0, i1 + 1);
    if (!f.ok || f.b >= 0.0) { p.status = "no_range"; return p; }
    p.status = "ok";
    p.sec = -60.0 / f.b;
    p.r = f.r;
    p.xi = 1000.0 * (1.0 - f.r * f.r);
    return p;
}
}  // namespace detail

/**
 * Paraméterek egy sávszűrt (vagy szélessávú) IR-ből. h: az IR mintái, onset: a közvetlen hang érkezése (minta).
 */
inline BandAcoustics analyzeDecay(const std::vector<double>& h, size_t onset, uint32_t sr) {
    BandAcoustics a;
    if (sr == 0 || onset >= h.size()) return a;
    std::vector<double> e(h.size() - onset);
    double total = 0.0;
    for (size_t i = 0; i < e.size(); ++i) { e[i] = h[onset + i] * h[onset + i]; total += e[i]; }
    if (!(total > 0.0)) return a;

    const LundebyResult lb = lundeby(e, sr);
    const size_t cross = lb.ok && lb.cross > 0 ? lb.cross : e.size();
    const double comp = lb.ok ? lb.compensation : 0.0;
    a.lundebyOk = lb.ok;
    a.inrDb = lb.inrDb;
    a.crossMs = 1000.0 * static_cast<double>(cross) / sr;

    // Schroeder-görbe a csonkítási pontig, a modellezett farokkal kiegészítve
    std::vector<double> edc(cross);
    double acc = comp;
    for (size_t i = cross; i-- > 0;) { acc += e[i]; edc[i] = acc; }
    const double e0 = edc.empty() ? 0.0 : edc[0];
    if (e0 > 0.0) {
        std::vector<double> edcDb(cross);
        for (size_t i = 0; i < cross; ++i) edcDb[i] = 10.0 * std::log10(std::max(edc[i] / e0, 1e-300));
        a.edt = detail::decayRange(edcDb, sr, 0.0, -10.0, kInrEdtDb, lb);
        a.t20 = detail::decayRange(edcDb, sr, -5.0, -25.0, kInrT20Db, lb);
        a.t30 = detail::decayRange(edcDb, sr, -5.0, -35.0, kInrT30Db, lb);
    }
    if (a.t20.status == "ok" && a.t30.status == "ok") {
        a.hasCurvature = true;
        a.curvaturePct = 100.0 * (a.t30.sec / a.t20.sec - 1.0);
    }

    // C50, C80, D50, Ts: a közvetlen hang érkezésétől; a késői energia a csonkításig + a modellezett farok
    const size_t n50 = std::min(cross, static_cast<size_t>(std::llround(0.050 * sr)));
    const size_t n80 = std::min(cross, static_cast<size_t>(std::llround(0.080 * sr)));
    double e50 = 0.0, e80 = 0.0, all = comp, moment = 0.0;
    for (size_t i = 0; i < cross; ++i) {
        if (i < n50) e50 += e[i];
        if (i < n80) e80 += e[i];
        all += e[i];
        moment += e[i] * static_cast<double>(i) / sr;
    }
    // A modellezett farok első momentuma: C·(tc + 1/k), k = −b·ln10/10 (1/s)
    if (lb.ok && comp > 0.0 && lb.lateSlope < 0.0)
        moment += comp * (static_cast<double>(cross) / sr + 10.0 / (-lb.lateSlope * std::log(10.0)));
    if (all > 0.0 && all > e50 && all > e80) {
        a.energyOk = true;
        a.c50 = 10.0 * std::log10(std::max(e50, 1e-300) / (all - e50));
        a.c80 = 10.0 * std::log10(std::max(e80, 1e-300) / (all - e80));
        a.d50 = e50 / all;
        a.tsMs = 1000.0 * moment / all;
    }
    return a;
}

/** A teljes elemzés: szélessáv + sávok. */
struct AcousticsResult {
    bool ok = false;
    double onsetMs = 0.0;   // a közvetlen hang érkezése a csúcshoz képest (ms, ≤ 0)
    BandAcoustics broadband;
    std::vector<BandAcoustics> bands;
};

/**
 * ir: a hosszú IR (R0), peakPos: a fő csúcs helye benne (tört minta). third: harmadoktáv (különben oktáv).
 * A sáv „filterLimited” jelzést kap, ha B·T < 16 (T: az első érvényes a T20, T30, EDT sorrendben).
 */
inline AcousticsResult computeAcoustics(const std::vector<float>& ir, double peakPos, uint32_t sr, bool third) {
    AcousticsResult res;
    if (ir.size() < static_cast<size_t>(0.1 * sr) || sr == 0) return res;
    const size_t onset = directSoundOnset(ir);
    res.onsetMs = 1000.0 * (static_cast<double>(onset) - peakPos) / sr;
    std::vector<double> h(ir.begin(), ir.end());
    res.broadband = analyzeDecay(h, onset, sr);
    const AcousticFilterBank bank(ir, sr);
    for (const auto& b : acousticBands(third)) {
        if (b.f2 >= 0.5 * sr) continue;
        BandAcoustics ba = analyzeDecay(bank.filter(b), onset, sr);
        ba.nominal = b.nominal;
        ba.bandwidthHz = b.f2 - b.f1;
        const DecayParam* best = ba.t20.status == "ok" ? &ba.t20 : ba.t30.status == "ok" ? &ba.t30
                               : ba.edt.status == "ok" ? &ba.edt : nullptr;
        ba.filterLimited = best && ba.bandwidthHz * best->sec < 16.0;
        res.bands.push_back(ba);
    }
    res.ok = true;
    return res;
}

}  // namespace aqulify::room
