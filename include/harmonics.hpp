#pragma once
/**
 * @file harmonics.hpp
 * @brief Felharmonikusok: finom kísérőhangok hozzáadása, két módban (terv: felharmonikus-2026-12-27, csoves-modell-2026-12-27).
 *
 * Szerkezet (párhuzamos): kimenet = (száraz jel egész mintányi késleltetéssel + hozzáadott rész) · állandó szorzó.
 * A hozzáadott rész útja: túlmintavételezés (4× / 2× / 1×, lineáris fázisú FIR) -> 16 kHz-es, 8. rendű Butterworth
 * aluláteresztő (a 20 kHz fölötti tartalomból ne legyen hallható különbséghang) -> alakító -> 12 Hz-es
 * egyenáram-szűrő -> visszamintavételezés. A száraz jel szűrőn nem megy át.
 *
 *  - Hangulatok (harmMode = 0): 3–5 sáv (LR4, mindentáteresztővel kiegyenlítve), sávonként 2.–5. felharmonikus. A sáv
 *    burkolójával normalizált, alaphang és egyenáram nélküli Csebisev-polinomok. A normalizálás csatornánként saját
 *    burkolót kap, a „Hangerővel erősödő” mód szorzója közöset, így a sztereó kép nem húzódik el.
 *  - Számított végfok-modell (harmMode = 1): EGY szélessávú, pillanatnyi jelleggörbe, sávbontás és burkoló nélkül.
 *    A görbéket a tools/tube_curve_gen.py számolja csőegyenletekből (harmonics_curves.hpp). Egyvégű vagy ellenütemű
 *    kapcsolás (triódák), az utóbbinál 0 / 5 / 10 % csőpár-eltéréssel. Az ellenütemű munkapontja csatornánként lassan
 *    követi a csövek átlagáramát (katódellenállás és kondenzátor), ezért tartós hangos jelnél összenyom. Visszacsatolást, meghajtót, kimenő transzformátort és
 *    tápegységet NEM modellez. A mellékág aluláteresztőjének késését a száraz ág egész mintákkal követi, hogy a görbe
 *    a jel és ne egy eltolt mása szerint hasson.
 *  - A hangszóró visszahatása (harmTubeLoad, alapból ki): a kimeneti ellenállás hatása egy tipikus kétutas hangsugárzó
 *    impedanciáján. Lineáris szűrő, késleltetés nélkül; csak a végfok-modell módban hat.
 *
 * Csúcsszint (Hangulatok): ha a hozzáadott rész a modul kimenetét 0 dBFS fölé vinné, a Retreat rövid időre visszavesz belőle. A
 * száraz jelhez nem nyúl, és ahol nincs túllépés, ott semmit nem változtat.
 *
 * Valós idejű szabályok: a process(), az update(), a reset() és a setSampleRate() nem foglal, nem zárol, nem ír naplót és
 * nem dob kivételt. A mértékek, a sávhatárok, a kivezérlés és a szorzó simítva állnak át; a szerkezeti váltást (mód,
 * sávszám, kapcsolás, csőpár-eltérés, visszahatás) a lánc le-fel úsztatja (needsFade, aether_chain.hpp).
 *
 * Kikapcsolva és 0 %-os hatásnál (active() hamis) a jel érintetlen, a késés 0. A kettő között (0 % -> érték és vissza) a
 * száraz jel késése és a hozzáadott rész kGlideMs alatt simán áll be, a hang közben végig szól; ezért kikapcsolás után a
 * lánc még addig hívja, amíg a running() igaz. A lánc le-fel úsztatása itt kattanásként hallatszott.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "harmonics_curves.hpp"
#include "param_block.hpp"

namespace ee_analyzer::harm {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSideLpHz = 16000.0;      // a hozzáadott rész bemenetének felső határa
constexpr double kDcHz = 12.0;
constexpr double kEnvSlowMs = 40.0, kEnvFastMs = 10.0;
// Az alakító bemenetét a sáv friss csúcsa osztja, nem az átlagos szintje: sok együtt szóló hangnál és hangindításkor a csúcs az
// átlag többszöröse, és a levágása folyamatos sercegésként hallatszott (hallgatási próba, 2026-12-27). Az osztó kLookMs-mal előre lát:
// mire egy nagyobb csúcs az alakítóhoz ér, már ahhoz igazodott. Enélkül új hangnál a jel 1,4-szeresen túllőtt, és a 4.–5.
// felharmonikus zörejt adott. A száraz jel ugyanennyivel késik, hogy a hozzáadott rész ugyanabban a fázisban találkozzon vele.
constexpr double kPeakHoldMs = 60.0;       // legalább ennyi idő legnagyobb csúcsa számít (20 Hz-en is több fél hullám)
constexpr double kLookMs = 2.0;            // előretekintés; az osztó ennyi idő alatt, lépcső és törés nélkül emelkedik
constexpr double kPeakFallMs = 150.0;      // az osztó csökkenése
constexpr double kOutRiseMs = 40.0, kOutLimit = 2.0;       // a hozzáadott rész szintje lassan nő, és legfeljebb ennyiszerese az átlagosnak
constexpr double kShapeKnee = 1.2, kShapeSpan = 0.2;       // |u| eddig egyenes, onnan lágy korlát (legfeljebb 1,4); rendes jelnél |u| nem több 1-nél
constexpr double kEnvFloor = 0.007943282347242816;   // -42 dBFS: ez alatt a hatás lágyan elhal
constexpr double kDynRef = 0.251188643150958;        // -12 dBFS: a „Hangerővel erősödő” mód viszonyítási szintje
constexpr double kDynCap = 1.25;
constexpr double kGuardKnee = 1.2, kGuardSpan = 0.3;   // a hozzáadott rész végső, lágy korlátja: ±1,5; a hangulatok 0 dBFS-es jelen sem érik el (a csúcsot a Retreat tartja)
constexpr double kSmoothMs = 5.0;          // a mértékek és a szorzó simítása
constexpr double kGlideOctPerSec = 2.0;    // a sávhatárok csúszása: ilyen lassan a burkoló követni tudja
constexpr double kGlideMs = 400.0, kGlideTubeMs = 120.0;   // 0 % és a működő állapot között ennyi idő alatt ér a helyére a késés és a hatás
constexpr double kWarmMs = 30.0;           // egy most megszólaló sáv burkolója eddig csak mér, a hang utána úszik be
constexpr double kTubeRealistic = 200.0 / 3.0;   // a „Kivezérlés” itt adja a névleges teljes kivezérlést (x = 1); egyvégűnél eddig valósághű
constexpr double kTubeLimitPushPull = 59.0;      // ellenüteműnél eddig valósághű: itt éri el a torzítás teljes szinusznál az adatlap legnagyobb értékét (1,8 %)
constexpr size_t kBiasStride = 4;          // a munkapont ennyi belső mintánként lép: 44,1 kHz-en vagy sűrűbben
constexpr size_t kCtl = 32;                // a burkoló és a szorzók lépésköze a belső rátán
constexpr double kDenormFloor = 1e-25;

// ------------------------------------------------------------------ mikor hat, mennyit késik

/** Szól-e a b. sáv (0-tól) a beállítás szerint: be van kapcsolva, és nem némítja el egy másik sáv önálló hallgatása. */
inline bool bandAudible(const ParamData& d, int32_t b) {
    return b < d.harmBands && (d.harmBandOn >> b & 1) != 0 && (d.harmSolo == 0 || d.harmSolo == b + 1);
}

/** Hat-e a modul: bekapcsolva, és van mit hozzáadnia. */
inline bool active(const ParamData& d) {
    if (!d.has(kFlagHarmonics)) return false;
    if (d.harmMode != 0) return d.harmTubeDrive > 0.0f || d.harmTubeLoad != 0;
    if (!(d.harmAmount > 0.0f)) return false;
    for (int32_t b = 0; b < d.harmBands; ++b) {
        if (!bandAudible(d, b)) continue;
        for (int k = 0; k < 4; ++k) if (d.harmPct[b][k] > 0.0f) return true;
    }
    return false;
}

/** Olyan váltás-e két bekapcsolt beállítás között, amit a láncnak le-fel kell úsztatnia. */
inline bool structureDiffers(const ParamData& a, const ParamData& b) {
    if ((a.harmMode != 0) != (b.harmMode != 0)) return true;
    if (b.harmMode == 0) return a.harmBands != b.harmBands;
    return a.harmTubeTopology != b.harmTubeTopology || a.harmTubeLoad != b.harmTubeLoad ||
           (b.harmTubeTopology != 0 && a.harmTubeMismatch != b.harmTubeMismatch);
}

inline uint32_t oversampling(uint32_t sr) { return sr <= 50000 ? 4u : sr <= 100000 ? 2u : 1u; }
/** Az előretekintés a Hangulatok módban, kCtl hosszú lépésben a belső rátán (egész alap rátájú minta). */
inline size_t lookSteps(uint32_t sr) {
    return static_cast<size_t>(std::max(2L, std::lround(kLookMs * 1e-3 * static_cast<double>(sr) * oversampling(sr) / static_cast<double>(kCtl))));
}
/** A csúcsszint-visszavétel (Retreat) szakaszhossza és késése alap rátájú mintában (kb. 1,1 ms). */
constexpr size_t kRetreatSegs = 12;        // az átmenet hossza szakaszban
constexpr double kRetreatBackMs = 40.0;    // a visszaengedés időállandója
inline size_t retreatSeg(uint32_t sr) { return sr <= 50000 ? 4 : sr <= 100000 ? 8 : sr <= 200000 ? 16 : 32; }
inline size_t retreatDelay(uint32_t sr) { return (kRetreatSegs + 1) * retreatSeg(sr); }
inline double sideLpHz(double fsInt) { return std::min(kSideLpHz, 0.45 * fsInt); }

/** A mellékági aluláteresztő kisfrekvenciás késésének kiegyenlítése a végfok-modellhez. */
struct Align { size_t base = 0, internal = 0; };   // a száraz ág többlete (alap ráta), a mellékág többlete (belső ráta)
inline Align tubeAlign(uint32_t sr) {
    const uint32_t os = oversampling(sr);
    const double fsInt = static_cast<double>(sr) * os;
    // Σ 1/Q a 8. rendű Butterworth négy tagjára = 5,12583; a bilineáris leképezéssel együtt
    const double gd = 5.125830895483 / (2.0 * std::tan(kPi * sideLpHz(fsInt) / fsInt));   // belső mintában
    Align a;
    if (os == 1) {
        a.base = static_cast<size_t>(std::lround(gd));
    } else {
        a.base = static_cast<size_t>(std::ceil(gd / os));
        a.internal = static_cast<size_t>(std::max(0L, std::lround(static_cast<double>(a.base * os) - gd)));
    }
    return a;
}

/** A modul késleltetése mintában a d beállítással (kikapcsolva és 0 %-nál 0). Bármely szálról. */
inline size_t latencyFor(const ParamData& d, uint32_t sr) {
    if (sr == 0 || !active(d)) return 0;
    const uint32_t os = oversampling(sr);
    return (os == 4 ? 55u : os == 2 ? 47u : 0u) + (d.harmMode != 0 ? tubeAlign(sr).base : lookSteps(sr) * kCtl / os + retreatDelay(sr));
}

// ------------------------------------------------------------------ szűrők

/** Másodrendű tag két csatornára, kétszeres pontossággal. */
struct Bq {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1[2] = { 0, 0 }, z2[2] = { 0, 0 };

    void clear() { z1[0] = z1[1] = z2[0] = z2[1] = 0.0; }
    void floorState() {
        for (int c = 0; c < 2; ++c) {
            if (std::fabs(z1[c]) < kDenormFloor) z1[c] = 0.0;
            if (std::fabs(z2[c]) < kDenormFloor) z2[c] = 0.0;
        }
    }
    void set(double B0, double B1, double B2, double A0, double A1, double A2) {
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
    void lowpass(double f, double fs, double q) {
        const double w = 2 * kPi * f / fs, c = std::cos(w), al = std::sin(w) / (2 * q);
        set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void highpass(double f, double fs, double q) {
        const double w = 2 * kPi * f / fs, c = std::cos(w), al = std::sin(w) / (2 * q);
        set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    /** Az LR4 keresztváltó összegével azonos fázisú mindentáteresztő. */
    void allpass(double f, double fs) {
        const double w = 2 * kPi * f / fs, c = std::cos(w), al = std::sin(w) / std::sqrt(2.0);
        set(1 - al, -2 * c, 1 + al, 1 + al, -2 * c, 1 - al);
    }
    /**
     * Analóg tag { s², s, 1 } együtthatókkal, a pólusok és a zérusok pontos helyre képezésével (z = e^(sT)). Egymáshoz közeli
     * pólusnál és zérusnál a magas frekvenciás hiba kiesik; az erősítést a hívó állítja be.
     */
    void matched(const double n[3], const double d[3], double fs) {
        const auto map = [fs](const double p[3], double q[3]) {
            q[0] = 1.0;
            if (p[0] == 0.0) { q[1] = -std::exp(-p[2] / p[1] / fs); q[2] = 0.0; return; }
            const double h = 0.5 * p[1] / fs, disc = p[2] / (fs * fs) - h * h;
            q[1] = -2.0 * std::exp(-h) * (disc >= 0.0 ? std::cos(std::sqrt(disc)) : std::cosh(std::sqrt(-disc)));
            q[2] = std::exp(-2.0 * h);
        };
        double num[3], den[3];
        map(n, num);
        map(d, den);
        set(num[0], num[1], num[2], den[0], den[1], den[2]);
    }
    inline double step(int c, double x) {
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }
    void run(double* L, double* R, size_t n) {
        double l1 = z1[0], l2 = z2[0], r1 = z1[1], r2 = z2[1];
        for (size_t i = 0; i < n; ++i) {
            const double xl = L[i], xr = R[i];
            const double yl = b0 * xl + l1, yr = b0 * xr + r1;
            l1 = b1 * xl - a1 * yl + l2;  r1 = b1 * xr - a1 * yr + r2;
            l2 = b2 * xl - a2 * yl;       r2 = b2 * xr - a2 * yr;
            L[i] = yl;                    R[i] = yr;
        }
        z1[0] = l1; z2[0] = l2; z1[1] = r1; z2[1] = r2;
    }
    /** Két sorba kötött tag egy ciklusban: a külön futtatással bitre azonos, de a processzor átlapolva számolja. */
    static void runPair(Bq& p, Bq& q, double* L, double* R, size_t n) {
        const double b0 = p.b0, b1 = p.b1, b2 = p.b2, a1 = p.a1, a2 = p.a2;
        const double d0 = q.b0, d1 = q.b1, d2 = q.b2, c1 = q.a1, c2 = q.a2;
        double p1[2] = { p.z1[0], p.z1[1] }, p2[2] = { p.z2[0], p.z2[1] }, q1[2] = { q.z1[0], q.z1[1] }, q2[2] = { q.z2[0], q.z2[1] };
        for (size_t i = 0; i < n; ++i) {
            const double x[2] = { L[i], R[i] };
            double y[2], w[2];
            for (int c = 0; c < 2; ++c) y[c] = b0 * x[c] + p1[c];
            for (int c = 0; c < 2; ++c) p1[c] = b1 * x[c] - a1 * y[c] + p2[c];
            for (int c = 0; c < 2; ++c) p2[c] = b2 * x[c] - a2 * y[c];
            for (int c = 0; c < 2; ++c) w[c] = d0 * y[c] + q1[c];
            for (int c = 0; c < 2; ++c) q1[c] = d1 * y[c] - c1 * w[c] + q2[c];
            for (int c = 0; c < 2; ++c) q2[c] = d2 * y[c] - c2 * w[c];
            L[i] = w[0];
            R[i] = w[1];
        }
        for (int c = 0; c < 2; ++c) { p.z1[c] = p1[c]; p.z2[c] = p2[c]; q.z1[c] = q1[c]; q.z2[c] = q2[c]; }
    }
    double magSq(double f, double fs) const {
        const double w = 2 * kPi * f / fs, c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = b1 * s1 + b2 * s2;
        const double dr = 1 + a1 * c1 + a2 * c2, di = a1 * s1 + a2 * s2;
        return (nr * nr + ni * ni) / (dr * dr + di * di);
    }
};

// ------------------------------------------------------------------ előre számolt állandók (egyszer, nem valós időben)

/** A túlmintavételező FIR-ek, a görbék köbös szakaszai és a K-súlyozott rózsazaj összegfüggvénye. */
struct Tables {
    // 1. fokozat: 95 együtthatós fél-sávos (páros indexű rész: 48, a közepe a 47.), 2. fokozat: 33 (páratlan rész: 16)
    std::array<double, 24> h1{};
    std::array<double, 8> h2{};
    double c1 = 0.0, c2 = 0.0;
    static constexpr int kSeg = curves::kPoints - 1;
    double seg[curves::kCurves][kSeg][4];
    double bias[curves::kShifts][kSeg][4];   // ide húzná a munkapontot a csövek átlagárama (V)
    static constexpr int kW = 512;
    std::array<double, kW + 1> cum{};   // 20 Hz – 20 kHz, logaritmikus lépésben

    static double bessel0(double x) {
        double s = 1.0, t = 1.0;
        for (int k = 1; k < 64; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; }
        return s;
    }
    static void halfband(int n, double beta, double* h) {
        const double m = 0.5 * (n - 1);
        double sum = 0.0;
        for (int i = 0; i < n; ++i) {
            const int k = i - (n - 1) / 2;
            const double r = k / m, w = bessel0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel0(beta);
            h[i] = k == 0 ? 0.5 : k % 2 == 0 ? 0.0 : std::sin(0.5 * kPi * k) / (kPi * k) * w;
            sum += h[i];
        }
        for (int i = 0; i < n; ++i) h[i] /= sum;
    }
    Tables() {
        double a[95], b[33];
        halfband(95, 11.0, a);
        halfband(33, 11.5, b);
        for (int j = 0; j < 24; ++j) h1[j] = a[2 * j];
        for (int j = 0; j < 8; ++j) h2[j] = b[2 * j + 1];
        c1 = a[47];
        c2 = b[16];

        for (int c = 0; c < curves::kCurves + curves::kShifts; ++c) {
            const double* y = c < curves::kCurves ? curves::kDelta[c] : curves::kBias[c - curves::kCurves];
            double(*to)[4] = c < curves::kCurves ? seg[c] : bias[c - curves::kCurves];
            const int last = curves::kPoints - 1;
            const auto slope = [&](int i) {
                if (i >= 2 && i <= last - 2) return (y[i - 2] - 8 * y[i - 1] + 8 * y[i + 1] - y[i + 2]) / 12.0;
                if (i == 0) return y[1] - y[0];
                if (i == last) return y[last] - y[last - 1];
                return 0.5 * (y[i + 1] - y[i - 1]);
            };
            for (int i = 0; i < kSeg; ++i) {
                const double m0 = slope(i), m1 = slope(i + 1), dy = y[i + 1] - y[i];
                to[i][0] = y[i];
                to[i][1] = m0;
                to[i][2] = 3 * dy - 2 * m0 - m1;
                to[i][3] = m0 + m1 - 2 * dy;
            }
        }

        // ITU-R BS.1770 K-súlyozás 48 kHz-en; a rózsazaj log-frekvencián egyenletes
        Bq shelf, hp;
        {
            const double f0 = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
            const double k = std::tan(kPi * f0 / 48000.0), vh = std::pow(10.0, g / 20.0), vb = std::pow(vh, 0.4996667741545416);
            shelf.set(vh + vb * k / q + k * k, 2 * (k * k - vh), vh - vb * k / q + k * k, 1 + k / q + k * k, 2 * (k * k - 1),
                      1 - k / q + k * k);
        }
        {
            const double f0 = 38.13547087602444, q = 0.5003270373238773, k = std::tan(kPi * f0 / 48000.0);
            const double a0 = 1 + k / q + k * k;
            hp.set(1, -2, 1, a0, 2 * (k * k - 1), 1 - k / q + k * k);
            hp.b0 *= a0; hp.b1 *= a0; hp.b2 *= a0;   // a szabvány számlálója nincs normálva
        }
        for (int i = 0; i < kW; ++i) {
            const double f = 20.0 * std::pow(1000.0, (i + 0.5) / kW);
            cum[i + 1] = cum[i] + shelf.magSq(f, 48000.0) * hp.magSq(f, 48000.0);
        }
        for (double& v : cum) v /= cum[kW];
    }
    /** A K-súlyozott rózsazaj 20 Hz és f közötti része (0..1). */
    double weightBelow(double f) const {
        const double p = std::clamp(std::log(std::max(f, 20.0) / 20.0) / std::log(1000.0), 0.0, 1.0) * kW;
        const int i = std::min(static_cast<int>(p), kW - 1);
        return cum[i] + (p - i) * (cum[i + 1] - cum[i]);
    }
    /** A c. jelleggörbe eltérése az egyenestől x-nél (x = 1: névleges kivezérlés); a táblázaton túl egyenes folytatás. */
    static inline double eval(const double (*s)[4], double x) {
        const double v = (x + curves::kRange) * (kSeg / (2.0 * curves::kRange));
        const double p = std::max(0.0, std::min(static_cast<double>(kSeg), v));   // NaN -> a szélére
        const int i = std::min(static_cast<int>(p), kSeg - 1);
        const double t = p - i;
        const double y = s[i][0] + t * (s[i][1] + t * (s[i][2] + t * s[i][3]));
        const double over = v - p;
        return over == 0.0 ? y : y + over * (over > 0.0 ? s[kSeg - 1][1] : s[0][1]);
    }
};

/** Az első hívás számol (nem valós idejű: a Harmonics konstruktora hívja). */
inline const Tables& tables() {
    static const Tables t;
    return t;
}

/** A beállításhoz tartozó jelleggörbe sorszáma a nyugalmi munkapontban; ellenüteműnél utána az eltolódottak állnak. */
inline int curveIndex(const ParamData& d) {
    return d.harmTubeTopology == 0 ? 0 : 1 + curves::kShifts * std::clamp(d.harmTubeMismatch, 0, 2);
}

/** Az eltolódás két szomszédos táblázata és a felső súlya. */
struct ShiftAt {
    int i = 0;
    double w = 0.0;
    explicit ShiftAt(double volts) {
        while (i < curves::kShifts - 2 && volts > curves::kShiftV[i + 1]) ++i;
        w = (volts - curves::kShiftV[i]) / (curves::kShiftV[i + 1] - curves::kShiftV[i]);
    }
};
constexpr double kMaxShift = curves::kShiftV[curves::kShifts - 1];

/** A görbe eltérése az egyenestől x-nél, `shift` V eltolódásnál (egyvégűnél nincs hatása). */
inline double curveDelta(int curve, double x, double shift) {
    const Tables& t = tables();
    const double a = Tables::eval(t.seg[curve], x);
    if (curve == 0 || !(shift > 0.0)) return a;
    const ShiftAt s(std::min(shift, kMaxShift));
    return (1.0 - s.w) * Tables::eval(t.seg[curve + s.i], x) + s.w * Tables::eval(t.seg[curve + s.i + 1], x);
}

/** Állandósult eltolódás (V) egy `peak` csúcsú szinusznál: ott, ahol a csövek átlagárama épp ennyit ejt. Nem foglal. */
inline double settledShift(double peak) {
    const Tables& t = tables();
    double lo = 0.0, hi = kMaxShift;
    for (int k = 0; k < 14; ++k) {
        const double mid = 0.5 * (lo + hi);
        const ShiftAt s(mid);
        double sum = 0.0;
        for (int i = 0; i < 16; ++i) {   // a függvény páros: elég egy negyed periódus
            const double x = peak * std::sin(0.5 * kPi * (i + 0.5) / 16.0);
            sum += (1.0 - s.w) * Tables::eval(t.bias[s.i], x) + s.w * Tables::eval(t.bias[s.i + 1], x);
        }
        (sum / 16.0 > mid ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

/** A görbe 2.–5. felharmonikusa (dB az alaphanghoz) egy `peak` csúcsú szinuszon (1 = névleges kivezérlés). Nem valós idejű. */
inline void curveHarmonics(int curve, double peak, double out[4], double shift = 0.0) {
    constexpr int n = 256;
    double re[6] = {}, im[6] = {};
    peak = std::clamp(peak, 0.0, curves::kRange);
    for (int i = 0; i < n; ++i) {
        const double a = 2.0 * kPi * i / n, x = peak * std::sin(a), y = x + curveDelta(curve, x, shift);
        for (int k = 1; k < 6; ++k) { re[k] += y * std::cos(k * a); im[k] += y * std::sin(k * a); }
    }
    const double f = std::hypot(re[1], im[1]);
    for (int k = 0; k < 4; ++k) out[k] = f > 1e-9 ? 20.0 * std::log10(std::max(std::hypot(re[k + 2], im[k + 2]) / f, 1e-15)) : -300.0;
}

/** A visszahatás analóg átvitele f-en, dB, 1 kHz-en 0 (load: 1 .. kLoads). */
inline double loadDb(int load, double f) {
    const auto mag = [load](double hz) {
        const double w = 2.0 * kPi * hz;
        double m = 1.0;
        for (int s = 0; s < curves::kLoadSections; ++s) {
            const double *n = curves::kLoadNum[load - 1][s], *d = curves::kLoadDen[load - 1][s];
            m *= std::hypot(n[2] - n[0] * w * w, n[1] * w) / std::hypot(d[2] - d[0] * w * w, d[1] * w);
        }
        return m;
    };
    return 20.0 * std::log10(mag(f) / mag(1000.0));
}

// ------------------------------------------------------------------ csúcsszint

/**
 * A hozzáadott rész szorzója (0..1, a két csatornán közös), hogy a kimenet ne lépje túl a 0 dBFS-t. Szakaszonként a legszigorúbb
 * igényt nézi, ezt a túllépés előtt simán eléri, utána lassan enged vissza. Ahol a száraz jel maga is 0 dBFS fölött van, ott a
 * hozzáadott rész csak nem növeli tovább. Túllépés nélkül a szorzó pontosan 1.
 */
class Retreat {
public:
    void setSampleRate(uint32_t sr) {
        seg_ = retreatSeg(sr);
        back_ = 1.0 - std::exp(-static_cast<double>(seg_) / (kRetreatBackMs * 1e-3 * sr));
        double sum = 0.0;
        for (size_t k = 0; k < kRetreatSegs; ++k) sum += static_cast<double>(std::min(k + 1, kRetreatSegs - k));
        for (size_t k = 0; k < kRetreatSegs; ++k) w_[k] = static_cast<double>(std::min(k + 1, kRetreatSegs - k)) / sum;
        clear();
    }
    void clear() {
        std::fill(need_, need_ + kSlots, 1.0);
        std::fill(hold_, hold_ + kSlots, 1.0);
        for (auto& a : add_) std::fill(a, a + kRing, 0.0);
        cur_ = 1.0;
        g0_ = g1_ = 1.0;
        slot_ = at_ = pos_ = 0;
    }
    /** Egy minta: dry a hozzáadott résszel egyidejű száraz jel, add a hozzáadott rész, g a kimenő szorzó. Kimenet: a késleltetett, szorzott rész. */
    void step(const double dry[2], double add[2], double g) {
        for (int c = 0; c < 2; ++c) {
            const double d = dry[c] * g, a = add[c] * g, y = d + a, top = std::max(1.0, std::fabs(d));
            if (std::fabs(y) > top) {   // ilyenkor a és y előjele azonos, |a| > 0
                const double r = (top - std::copysign(1.0, y) * d) / std::fabs(a);
                cur_ = std::min(cur_, r > 0.0 ? r : 0.0);
            }
        }
        const size_t from = (pos_ + kRing - (kRetreatSegs + 1) * seg_) & (kRing - 1);
        const double r = g0_ == 1.0 && g1_ == 1.0 ? 1.0 : g0_ + (g1_ - g0_) * static_cast<double>(at_) / static_cast<double>(seg_);
        for (int c = 0; c < 2; ++c) {
            add_[c][pos_] = add[c];
            add[c] = r == 1.0 ? add_[c][from] : r * add_[c][from];
        }
        pos_ = (pos_ + 1) & (kRing - 1);
        if (++at_ >= seg_) next();
    }
    /** Hány szakaszban kellett visszavenni (teszteknek). */
    uint32_t segments() const { return hits_; }

private:
    static constexpr size_t kRing = 512;    // > (kRetreatSegs + 1) · 32
    static constexpr size_t kSlots = 32;    // > kRetreatSegs

    void next() {
        at_ = 0;
        const double before = hold_[slot_];
        slot_ = (slot_ + 1) & (kSlots - 1);
        if (cur_ < 1.0) ++hits_;
        need_[slot_] = cur_;
        cur_ = 1.0;
        double low = 1.0;
        for (size_t k = 0; k <= kRetreatSegs; ++k) low = std::min(low, need_[(slot_ + kSlots - k) & (kSlots - 1)]);
        double h = before >= 1.0 ? 1.0 : before + back_ * (1.0 - before);
        if (h > 1.0 - 1e-6) h = 1.0;
        hold_[slot_] = std::min(low, h);
        double g = 0.0;
        bool one = true;
        for (size_t k = 0; k < kRetreatSegs; ++k) {
            const double v = hold_[(slot_ + kSlots - k) & (kSlots - 1)];
            one = one && v == 1.0;
            g += w_[k] * v;
        }
        g0_ = g1_;
        g1_ = one ? 1.0 : std::min(g, 1.0);
    }

    size_t seg_ = 4, slot_ = 0, at_ = 0, pos_ = 0;
    double back_ = 0.0, cur_ = 1.0, g0_ = 1.0, g1_ = 1.0;
    double w_[kRetreatSegs] = {}, need_[kSlots], hold_[kSlots], add_[2][kRing];
    uint32_t hits_ = 0;
};

// ------------------------------------------------------------------ a modul

class Harmonics {
public:
    Harmonics() : t_(tables()) { setSampleRate(48000); }

    /** Mintavétel; nem foglal. Az állapot kiürül. */
    void setSampleRate(uint32_t sr) {
        sr_ = sr > 0 ? sr : 48000;
        os_ = oversampling(sr_);
        fsInt_ = static_cast<double>(sr_) * os_;
        for (int k = 0; k < 4; ++k)
            lp_[k].lowpass(sideLpHz(fsInt_), fsInt_, 1.0 / (2.0 * std::cos(kPi * (2 * k + 1) / 16.0)));
        const auto coef = [this](double ms) { return 1.0 - std::exp(-static_cast<double>(kCtl) / (ms * 1e-3 * fsInt_)); };
        kSlow_ = coef(kEnvSlowMs);
        kFast_ = coef(kEnvFastMs);
        kSmooth_ = coef(kSmoothMs);
        kFall_ = coef(kPeakFallMs);
        kRise_ = coef(kOutRiseMs);
        holdLen_ = static_cast<uint32_t>(std::ceil(kPeakHoldMs * 1e-3 * fsInt_ / kCtl / (kHold - 1)));
        kGlide_ = kGlideOctPerSec * std::log(2.0) * kCtl / fsInt_;
        warm_ = static_cast<uint32_t>(std::ceil(kWarmMs * 1e-3 * fsInt_ / kCtl));
        dcR_ = std::exp(-2.0 * kPi * kDcHz / fsInt_);
        kBias_ = kBiasStride / (curves::kBiasTau * fsInt_);
        rampLen_ = std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(kSmoothMs * 1e-3 * sr_)));
        look_ = std::min(lookSteps(sr_), kLookSlots - 1);
        for (size_t j = 0; j < look_; ++j) lookW_[j] = static_cast<double>(std::min(j + 1, look_ - j));
        double sum = 0.0;
        for (size_t j = 0; j < look_; ++j) sum += lookW_[j];
        for (size_t j = 0; j < look_; ++j) lookW_[j] /= sum;
        align_ = tubeAlign(sr_);
        retreat_.setSampleRate(sr_);
        designLoad();
        setLatency();
        reset();
    }

    /** Fut-e: hat, vagy kikapcsolás után még a helyére áll. Ha hamis, a process() a jelhez nem nyúl. */
    bool running() const { return on_ || glide_ > 0.0; }

    /** Le-fel kell-e úsztatni a d-re váltást: a most futó szerkezet más, vagy a visszahatás szűrője kerül be vagy ki. */
    bool needsFade(const ParamData& d) const {
        const int load = d.harmMode != 0 ? std::clamp(d.harmTubeLoad, 0, curves::kLoads) : 0;
        if (!active(d)) return on_ && mode_ && load_ != 0;
        if (!running()) return load != 0;
        if ((d.harmMode != 0) != (mode_ != 0)) return true;
        return mode_ ? curveIndex(d) != curve_ || load != load_ : std::clamp(d.harmBands, 3, kHarmMaxBands) != nb_;
    }

    /**
     * Új beállítás (a feldolgozó szálon is). A szerkezeti váltást a hívó úsztatja, és reset()-et hív utána. Ha a d nem hat,
     * a modul az utolsó beállítással úszik ki.
     */
    void update(const ParamData& d) {
        const bool idle = !running();
        on_ = active(d);
        if (!on_) { primed_ = true; return; }
        mode_ = d.harmMode != 0 ? 1 : 0;
        const int32_t nb = std::clamp(d.harmBands, 3, kHarmMaxBands);
        const int curve = curveIndex(d);
        const int load = std::clamp(d.harmTubeLoad, 0, curves::kLoads);
        if (load != load_) { load_ = load; designLoad(); }
        nb_ = nb;
        curve_ = curve;
        const double amount = std::clamp(static_cast<double>(d.harmAmount), 0.0, 100.0) * 0.01;
        for (int b = 0; b < kHarmMaxBands; ++b)
            for (int k = 0; k < 4; ++k)
                hT_[b][k] = bandAudible(d, b) ? amount * 0.01 * static_cast<double>(d.harmPct[b][k]) : 0.0;
        for (int i = 0; i < kHarmMaxBands - 1; ++i) fT_[i] = std::min(static_cast<double>(d.harmXoverHz[i]), 0.45 * fsInt_);
        dynT_ = d.harmDynamics != 0 ? 1.0 : 0.0;
        driveT_ = std::clamp(static_cast<double>(d.harmTubeDrive), 0.0, 100.0) / kTubeRealistic;
        setLatency();
        const double g = d.harmMatch != 0 ? matchGain() : 1.0;
        if (g != gT_) {
            gT_ = g;
            gLeft_ = rampLen_;
            gStep_ = (g - g_) / rampLen_;
        }
        if (!primed_) { primed_ = true; glide_ = 1.0; snap(); }
        else if (idle) clear();
    }

    /** Üres állapot, a simított értékek a célon, a be- vagy kiúszás befejezve. */
    void reset() {
        clear();
        glide_ = on_ ? 1.0 : 0.0;
    }

    /** Feldolgozás helyben (valós idejű). A hívás méretétől független, bitre azonos eredmény. */
    void process(float* L, float* R, size_t n) {
        if (!running()) return;
        while (n > 0) {
            const size_t m = std::min(n, kBase - pos_ % kBase);
            chunk(L, R, m);
            if (pos_ % kBase == 0) floorState();   // rögzített mintahelyen, így a hívás mérete nem számít
            L += m;
            R += m;
            n -= m;
        }
    }

    /** A futó mód késleltetése mintában (a latencyFor-ral azonos, ha a modul hat). */
    size_t latency() const { return latency_; }
    /** A végfok-modell bemenő csúcsa a névleges kivezérléshez képest, kb. 0,15 s-os lecsengéssel (bármely szálról). */
    double inputPeak() const { return inPeak_.load(std::memory_order_relaxed); }
    /** Az ellenütemű modell munkapontjának eltolódása, a két csatorna közül a nagyobb (V; bármely szálról). */
    double biasShift() const { return inShift_.load(std::memory_order_relaxed); }
    HarmonicsLive live() const { return { inPeak_.load(std::memory_order_relaxed), inShift_.load(std::memory_order_relaxed) }; }
    /** Az állandó hangerő-kiegyenlítés célértéke (teszteknek). */
    double matchGainTarget() const { return gT_; }
    /** Hányszor kellett a hozzáadott részt nem véges érték miatt eldobni (teszteknek). */
    uint32_t guardTrips() const { return trips_; }
    /** Hány szakaszban kellett a hozzáadott részből visszavenni (teszteknek). */
    uint32_t retreats() const { return retreat_.segments(); }

private:
    static constexpr size_t kBase = 64;             // alap rátájú minta egy menetben
    static constexpr size_t kMaxInt = kBase * 4;
    static constexpr size_t kDry = 2048;            // 2 hatványa, > a legnagyobb késés + kBase
    static constexpr size_t kLookSlots = 32;        // 2 hatványa, > a legnagyobb előretekintés lépésben (384 kHz: 24)

    static constexpr int kHold = 8;                 // ennyi szakaszból áll a csúcstartás ablaka

    struct Band {
        Bq lp[2], ap[kHarmMaxBands - 2];
        double h[4] = { 0, 0, 0, 0 };               // a pillanatnyi mérték
        double acc[2] = { 0, 0 }, e1[2] = { 0, 0 }, e2[2] = { 0, 0 };
        double now[2] = { 0, 0 }, held[2][kHold] = {};             // a lépés csúcsa, és az utolsó kPeakHoldMs csúcsai szakaszonként
        double top[2][kLookSlots];                  // a követett csúcs az utolsó lépésekben; ezek súlyozott átlaga az osztó
        float ahead[2][kLookSlots][kCtl];           // a sáv jele, amíg az előretekintés tart
        double norm[2] = { kEnvFloor, kEnvFloor }, out[2] = { kEnvFloor, kEnvFloor };   // az alakító osztója és a kimenő szint
        // A lépés elején és végén érvényes értékek: a kimenő szint, 1/osztó, α² csatornánként, és a négy szorzó
        double s0[2], s1[2], i0[2], i1[2], a0[2], a1[2], c0[4], c1[4];
        bool on = false;
        uint32_t age = 0;                           // ennyi lépés óta szól (a burkoló bemelegedése)
        void clear() {
            for (Bq& q : lp) q.clear();
            for (Bq& q : ap) q.clear();
            for (int c = 0; c < 2; ++c) {
                acc[c] = e1[c] = e2[c] = a0[c] = a1[c] = now[c] = 0.0;
                std::fill(held[c], held[c] + kHold, 0.0);
                std::fill(top[c], top[c] + kLookSlots, kEnvFloor);
                norm[c] = out[c] = kEnvFloor;
                s0[c] = s1[c] = kEnvFloor;
                i0[c] = i1[c] = 1.0 / kEnvFloor;
            }
            std::memset(ahead, 0, sizeof ahead);
            for (int k = 0; k < 4; ++k) c0[k] = c1[k] = 0.0;
            on = false;
            age = 0;
        }
        void floorState() {
            for (Bq& q : lp) q.floorState();
            for (Bq& q : ap) q.floorState();
            for (int c = 0; c < 2; ++c) {
                if (e1[c] < kDenormFloor) e1[c] = 0.0;
                if (e2[c] < kDenormFloor) e2[c] = 0.0;
            }
        }
    };

    /** A nagyon kicsi szűrőállapot nulla (denormál ellen, a hívó FTZ-beállításától függetlenül). */
    void floorState() {
        for (Bq& q : lp_) q.floorState();
        for (Bq& q : loadBq_) q.floorState();
        for (auto& p : hp_) for (Bq& q : p) q.floorState();
        for (Band& b : band_) b.floorState();
        for (int c = 0; c < 2; ++c) if (std::fabs(dcY_[c]) < kDenormFloor) dcY_[c] = 0.0;
    }

    /** Üres állapot, a simított értékek a célon; a be- és kiúszás helye marad. */
    void clear() {
        for (Bq& q : lp_) q.clear();
        for (Band& b : band_) b.clear();
        for (auto& p : hp_) for (Bq& q : p) q.clear();
        for (Bq& q : loadBq_) q.clear();
        std::memset(in1_, 0, sizeof in1_); std::memset(in2_, 0, sizeof in2_);
        std::memset(dnE1_, 0, sizeof dnE1_); std::memset(dnO1_, 0, sizeof dnO1_);
        std::memset(dnE2_, 0, sizeof dnE2_); std::memset(dnO2_, 0, sizeof dnO2_);
        std::memset(dry_, 0, sizeof dry_);
        std::memset(sideTail_, 0, sizeof sideTail_);
        dcX_[0] = dcX_[1] = dcY_[0] = dcY_[1] = 0.0;
        shift_[0] = shift_[1] = 0.0;
        inShift_.store(0.0f, std::memory_order_relaxed);
        pos_ = 0;
        ctl_ = 0;
        holdPos_ = 0;
        hold_ = 0;
        lookPos_ = 0;
        retreat_.clear();
        peak_ = 0.0;
        inPeak_.store(0.0f, std::memory_order_relaxed);
        snap();
    }

    void setLatency() {
        latency_ = (os_ == 4 ? 55u : os_ == 2 ? 47u : 0u) + (mode_ ? align_.base : look_ * kCtl / os_ + retreatDelay(sr_));
        glideStep_ = 1.0 / std::ceil((mode_ ? kGlideTubeMs : kGlideMs) * 1e-3 * sr_);
    }

    /** A simított értékek a célra állnak. */
    void snap() {
        for (int b = 0; b < kHarmMaxBands; ++b) std::copy(hT_[b], hT_[b] + 4, band_[b].h);
        std::copy(fT_, fT_ + kHarmMaxBands - 1, f_);
        dyn_ = dynT_;
        drive_ = drive0_ = drive1_ = driveT_;
        g_ = gT_;
        gLeft_ = 0;
        designSplit();
    }

    void designSplit() {
        const double q = std::sqrt(0.5);
        for (int i = 0; i < nb_ - 1; ++i) {
            for (Bq& b : band_[i].lp) b.lowpass(f_[i], fsInt_, q);
            for (Bq& b : hp_[i]) b.highpass(f_[i], fsInt_, q);
            for (int j = i + 1; j < nb_ - 1; ++j) band_[i].ap[j - i - 1].allpass(f_[j], fsInt_);
        }
    }

    /** A visszahatás szűrője: 1 kHz-en 0 dB. */
    void designLoad() {
        if (load_ == 0) return;
        double m = 1.0;
        for (int s = 0; s < curves::kLoadSections; ++s) {
            loadBq_[s].matched(curves::kLoadNum[load_ - 1][s], curves::kLoadDen[load_ - 1][s], sr_);
            m *= loadBq_[s].magSq(1000.0, sr_);
        }
        const double g = 1.0 / std::sqrt(m);
        loadBq_[0].b0 *= g; loadBq_[0].b1 *= g; loadBq_[0].b2 *= g;
    }

    /** Állandó hangerő-kiegyenlítés a beállításból (a zenét nem követi). */
    double matchGain() const {
        if (mode_) {
            // A görbe hatása -12 dBFS-es szinuszon (egyenáram nélkül), és a visszahatásé K-súlyozott rózsazajon
            double g = load_ ? std::pow(10.0, curves::kLoadMatchDb[load_ - 1] / 20.0) : 1.0;
            if (driveT_ > 0.0) {
                double sum = 0.0, sq = 0.0, ref = 0.0;
                const double shift = curve_ ? settledShift(kDynRef * driveT_) : 0.0;
                for (int i = 0; i < 64; ++i) {
                    const double x = kDynRef * std::sin(2.0 * kPi * (i + 0.5) / 64.0);
                    const double y = x + curveDelta(curve_, x * driveT_, shift) / driveT_;
                    sum += y; sq += y * y; ref += x * x;
                }
                g *= std::sqrt(ref / (sq - sum * sum / 64.0));
            }
            return g;
        }
        double p = 0.0, lo = 0.0;
        for (int b = 0; b < nb_; ++b) {
            const double hi = b == nb_ - 1 ? 1.0 : t_.weightBelow(fT_[b]);
            double h = 0.0;
            for (int k = 0; k < 4; ++k) h += hT_[b][k] * hT_[b][k];
            p += (hi - lo) * h;
            lo = hi;
        }
        return 1.0 / std::sqrt(1.0 + p);
    }

    /** out[i] = Σ h[j]·(x[i-j] + x[i-(2H-1)+j]); az x előtt 2H-1 korábbi minta van. */
    template <size_t H>
    static void firSym(const std::array<double, H>& h, const double* x, double* out, size_t n) {
        for (size_t i = 0; i < n; ++i) out[i] = 0.0;
        for (size_t j = 0; j < H; ++j) {
            const double c = h[j];
            const double* a = x - j;
            const double* b = x - (2 * H - 1) + j;
            for (size_t i = 0; i < n; ++i) out[i] += c * (a[i] + b[i]);
        }
    }

    /** Kétszerezés: páros kimenet a páros indexű együtthatókból (1. fokozat), a másik ág tiszta késleltetés. */
    void upsample(int c, size_t m) {
        double* x = in1_[c] + kH1;
        double t[kMaxInt / 2];
        if (os_ == 1) { std::memcpy(side_[c], x, m * sizeof(double)); return; }
        firSym(t_.h1, x, t, m);
        double* y = os_ == 2 ? side_[c] : in2_[c] + kH2;
        for (size_t i = 0; i < m; ++i) {
            y[2 * i] = 2.0 * t[i];
            y[2 * i + 1] = 2.0 * t_.c1 * x[static_cast<ptrdiff_t>(i) - 23];
        }
        std::memmove(in1_[c], in1_[c] + m, kH1 * sizeof(double));
        if (os_ == 2) return;
        const size_t m2 = 2 * m;
        firSym(t_.h2, y, t, m2);
        for (size_t i = 0; i < m2; ++i) {
            side_[c][2 * i] = 2.0 * t_.c2 * y[static_cast<ptrdiff_t>(i) - 8];
            side_[c][2 * i + 1] = 2.0 * t[i];
        }
        std::memmove(in2_[c], in2_[c] + m2, kH2 * sizeof(double));
    }

    void downsample(int c, size_t m, double* out) {
        const double* y = delta_[c];
        if (os_ == 1) { std::memcpy(out, y, m * sizeof(double)); return; }
        double t[kMaxInt / 2], half[kMaxInt / 2];
        if (os_ == 4) {
            const size_t m2 = 2 * m;
            double *e = dnE2_[c] + kH3, *o = dnO2_[c] + kH3;
            for (size_t i = 0; i < m2; ++i) { e[i] = y[2 * i]; o[i] = y[2 * i + 1]; }
            firSym(t_.h2, o - 1, t, m2);
            for (size_t i = 0; i < m2; ++i) half[i] = t_.c2 * e[static_cast<ptrdiff_t>(i) - 8] + t[i];
            std::memmove(dnE2_[c], dnE2_[c] + m2, kH3 * sizeof(double));
            std::memmove(dnO2_[c], dnO2_[c] + m2, kH3 * sizeof(double));
            y = half;
        }
        double *e = dnE1_[c] + kH1, *o = dnO1_[c] + kH1;
        for (size_t i = 0; i < m; ++i) { e[i] = y[2 * i]; o[i] = y[2 * i + 1]; }
        firSym(t_.h1, e, t, m);
        for (size_t i = 0; i < m; ++i) out[i] = t_.c1 * o[static_cast<ptrdiff_t>(i) - 24] + t[i];
        std::memmove(dnE1_[c], dnE1_[c] + m, kH1 * sizeof(double));
        std::memmove(dnO1_[c], dnO1_[c] + m, kH1 * sizeof(double));
    }

    /** kCtl mintánként: simítás, csúszás, burkoló és szorzók a következő szakaszra. */
    void moodStep() {
        bool moved = false;
        for (int i = 0; i < nb_ - 1; ++i) {
            if (f_[i] == fT_[i]) continue;
            const double r = std::log(fT_[i] / f_[i]);
            f_[i] = std::fabs(r) <= kGlide_ ? fT_[i] : f_[i] * std::exp(std::copysign(kGlide_, r));
            moved = true;
        }
        if (moved) designSplit();
        // Csúszás közben a burkoló gyorsabban követi a sávból sávba átkerülő hangot
        if (moved) for (Band& s : band_) s.age = std::min(s.age, warm_);
        const size_t was = lookPos_;
        lookPos_ = (lookPos_ + 1) & (kLookSlots - 1);
        const bool turn = ++holdPos_ >= holdLen_;   // új szakasz: a legrégebbi csúcsai kiesnek
        if (turn) { holdPos_ = 0; hold_ = (hold_ + 1) % kHold; }
        dyn_ = std::fabs(dynT_ - dyn_) < 1e-6 ? dynT_ : dyn_ + kSmooth_ * (dynT_ - dyn_);
        for (int b = 0; b < nb_; ++b) {
            Band& s = band_[b];
            bool on = false;
            for (int k = 0; k < 4; ++k) on = on || s.h[k] != 0.0 || hT_[b][k] != 0.0 || s.c1[k] != 0.0;
            if (!on) { s.on = false; continue; }
            if (!s.on) {
                s.clear();
                std::fill(s.h, s.h + 4, 0.0);
                s.on = true;
            }
            const bool warming = s.age < warm_;
            if (!warming)
                for (int k = 0; k < 4; ++k)
                    s.h[k] = std::fabs(hT_[b][k] - s.h[k]) < 1e-7 ? hT_[b][k] : s.h[k] + kSmooth_ * (hT_[b][k] - s.h[k]);
            // Az első lépésekben futó átlag, hogy a burkoló azonnal a jel szintjén legyen, ne nulláról kússzon fel
            const double first = s.age > 0 ? 1.0 / s.age : 0.0, k1 = std::max(kSlow_, first), k2 = std::max(kFast_, first);
            if (s.age < 1u << 30) ++s.age;
            double e2[2];
            for (int c = 0; c < 2; ++c) {
                s.e1[c] += k1 * (s.acc[c] / kCtl - s.e1[c]);
                s.e2[c] += k2 * (s.e1[c] - s.e2[c]);
                s.acc[c] = 0.0;
                e2[c] = 2.0 * s.e2[c];
                if (turn) s.held[c][hold_] = 0.0;
                s.held[c][hold_] = std::max(s.held[c][hold_], s.now[c]);
                s.now[c] = 0.0;
                double top = 0.0;
                for (const double h : s.held[c]) top = std::max(top, h);
                const double want = std::sqrt(top * top + kEnvFloor * kEnvFloor), last = s.top[c][was];
                s.top[c][lookPos_] = want > last ? want : last + kFall_ * (want - last);
                double norm = 0.0;
                for (size_t j = 0; j < look_; ++j) norm += lookW_[j] * s.top[c][(lookPos_ + kLookSlots - j) & (kLookSlots - 1)];
                s.norm[c] = norm;
                s.out[c] = std::min({ s.norm[c], kOutLimit * std::sqrt(e2[c]) + kEnvFloor, s.out[c] + kRise_ * (s.norm[c] - s.out[c]) });
                const double v = s.norm[c];
                s.s0[c] = s.s1[c]; s.i0[c] = s.i1[c]; s.a0[c] = s.a1[c];
                s.s1[c] = s.out[c]; s.i1[c] = 1.0 / v; s.a1[c] = e2[c] / (v * v);
            }
            double g[4] = { 1, 1, 1, 1 };
            if (dyn_ > 0.0) {
                const double r = std::sqrt(0.5 * (e2[0] + e2[1])) / kDynRef, q = std::sqrt(r);
                const double p[4] = { q, r, r * q, r * r };
                for (int k = 0; k < 4; ++k) g[k] += dyn_ * (kDynCap * std::tanh(p[k] / kDynCap) - 1.0);
            }
            for (int k = 0; k < 4; ++k) { s.c0[k] = s.c1[k]; s.c1[k] = warming ? 0.0 : s.h[k] * g[k]; }
        }
    }

    /** Egy sáv kísérőhangjai egy csatornára, hozzáadva a delta-hoz: az in szintjét most méri, az alakítóba look_ lépés múlva kerül. */
    void shape(Band& s, int c, const double* in, double* y, size_t from, size_t n) const {
        double acc = s.acc[c], top = s.now[c];
        for (size_t i = 0; i < n; ++i) acc += in[i] * in[i];
        for (size_t i = 0; i < n; ++i) top = std::max(top, std::fabs(in[i]));
        float* const now = s.ahead[c][lookPos_] + from;
        for (size_t i = 0; i < n; ++i) now[i] = static_cast<float>(in[i]);
        const float* const x = s.ahead[c][(lookPos_ + kLookSlots - look_) & (kLookSlots - 1)] + from;
        s.acc[c] = acc;
        s.now[c] = top;
        constexpr double inv = 1.0 / kCtl;
        const double s0 = s.s0[c], ds = (s.s1[c] - s0) * inv, i0 = s.i0[c], di = (s.i1[c] - i0) * inv;
        const double a0 = s.a0[c], da = (s.a1[c] - a0) * inv;
        const double p2 = s.c0[0], d2 = (s.c1[0] - p2) * inv, p3 = s.c0[1], d3 = (s.c1[1] - p3) * inv;
        const double p4 = s.c0[2], d4 = (s.c1[2] - p4) * inv, p5 = s.c0[3], d5 = (s.c1[3] - p5) * inv;
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(static_cast<int>(from + i + 1));
            const double a = a0 + da * t, a2 = a * a;
            const double r = static_cast<double>(x[i]) * (i0 + di * t), m = std::fabs(r);
            const double ov = (1.0 / kShapeSpan) * std::max(m - kShapeKnee, 0.0);   // lágy korlát egy hang legelső hullámaira
            const double u = std::copysign(std::min(m, kShapeKnee) + kShapeSpan * ov / std::sqrt(1.0 + ov * ov), r), q = u * u;
            const double even = (p2 + d2 * t) * (2 * q - a) + (p4 + d4 * t) * (8 * q * (q - a) + a2);
            const double odd = u * ((p3 + d3 * t) * (4 * q - 3 * a) + (p5 + d5 * t) * (16 * q * q - 20 * a * q + 5 * a2));
            y[i] += (s0 + ds * t) * (even + odd);
        }
    }

    void moods(size_t n) {
        for (size_t at = 0; at < n;) {
            if (ctl_ == 0) moodStep();
            const size_t r = std::min(n - at, kCtl - ctl_);
            double *L = side_[0] + at, *R = side_[1] + at;   // a felső sávok maradéka
            for (int c = 0; c < 2; ++c) std::fill(delta_[c] + at, delta_[c] + at + r, 0.0);
            for (int b = 0; b < nb_; ++b) {
                Band& s = band_[b];
                double *x = L, *y = R;
                double bl[kCtl], br[kCtl];
                if (b < nb_ - 1) {
                    if (s.on) {
                        std::copy(L, L + r, bl);
                        std::copy(R, R + r, br);
                        Bq::runPair(s.lp[0], s.lp[1], bl, br, r);
                        const int aps = nb_ - 2 - b;
                        if (aps >= 2) Bq::runPair(s.ap[0], s.ap[1], bl, br, r);
                        if (aps % 2) s.ap[aps - 1].run(bl, br, r);
                        x = bl;
                        y = br;
                    }
                    Bq::runPair(hp_[b][0], hp_[b][1], L, R, r);
                }
                if (!s.on) continue;
                shape(s, 0, x, delta_[0] + at, ctl_, r);
                shape(s, 1, y, delta_[1] + at, ctl_, r);
            }
            ctl_ = (ctl_ + r) % kCtl;
            at += r;
        }
    }

    /**
     * Az ellenütemű kapcsolás egy csatornán. A munkapontot a katódkondenzátor feszültsége adja, amely a csövek átlagárama felé
     * tart (C·dVk/dt = Ik - Vk/Rk). Az áram maga is függ Vk-tól, ezért a valódi időállandó az Rk·C kb. ötöde. A két
     * szomszédos munkapont görbéje között egyenesen vált; a szakaszt kCtl mintánként választja.
     */
    void pushPull(int c, const double* x, double* y, size_t n, double dk) {
        double s = shift_[c];
        const ShiftAt a(s);
        const double base = curves::kShiftV[a.i], inv = 1.0 / (curves::kShiftV[a.i + 1] - base);
        const double(*lo)[4] = t_.seg[curve_ + a.i];
        const double(*hi)[4] = t_.seg[curve_ + a.i + 1];
        double w = a.w;
        for (size_t i = 0; i < n; ++i) {
            const double k = drive0_ + dk * static_cast<double>(static_cast<int>(ctl_ + i + 1)), v = x[i] * k;
            if ((ctl_ + i) % kBiasStride == 0) {
                const double to = (1.0 - w) * Tables::eval(t_.bias[a.i], v) + w * Tables::eval(t_.bias[a.i + 1], v);
                s += kBias_ * (to - s);
                s = s > 1e-9 ? std::min(s, kMaxShift) : 0.0;   // NaN -> 0
                w = (s - base) * inv;
            }
            y[i] = k > 1e-6 ? ((1.0 - w) * Tables::eval(lo, v) + w * Tables::eval(hi, v)) / k : 0.0;
        }
        shift_[c] = s;
    }

    void tube(size_t n) {
        const double (*seg)[4] = t_.seg[curve_];
        for (size_t at = 0; at < n;) {
            if (ctl_ == 0) {
                drive_ = std::fabs(driveT_ - drive_) < 1e-7 ? driveT_ : drive_ + kSmooth_ * (driveT_ - drive_);
                drive0_ = drive1_;
                drive1_ = drive_;
            }
            const size_t r = std::min(n - at, kCtl - ctl_);
            const double dk = (drive1_ - drive0_) / kCtl;
            for (int c = 0; c < 2; ++c) {
                const double* x = side_[c] + at;
                double* y = delta_[c] + at;
                if (curve_) { pushPull(c, x, y, r, dk); continue; }
                for (size_t i = 0; i < r; ++i) {
                    const double k = drive0_ + dk * static_cast<double>(static_cast<int>(ctl_ + i + 1));
                    y[i] = k > 1e-6 ? Tables::eval(seg, x[i] * k) / k : 0.0;
                }
            }
            ctl_ = (ctl_ + r) % kCtl;
            at += r;
        }
        inShift_.store(static_cast<float>(std::max(shift_[0], shift_[1])), std::memory_order_relaxed);
    }

    void chunk(float* L, float* R, size_t m) {
        float* const io[2] = { L, R };
        const size_t mi = m * os_;
        for (int c = 0; c < 2; ++c) {
            double* x = in1_[c] + kH1;
            for (size_t i = 0; i < m; ++i) x[i] = io[c][i];
            upsample(c, m);
        }
        Bq::runPair(lp_[0], lp_[1], side_[0], side_[1], mi);
        Bq::runPair(lp_[2], lp_[3], side_[0], side_[1], mi);
        if (mode_) {
            delaySide(mi);
            double pk = 0.0;
            for (int c = 0; c < 2; ++c) for (size_t i = 0; i < mi; ++i) pk = std::max(pk, std::fabs(side_[c][i]));
            peak_ = std::max(pk * drive1_, peak_ * (1.0 - std::min(1.0, static_cast<double>(m) / (0.15 * sr_))));
            inPeak_.store(static_cast<float>(peak_), std::memory_order_relaxed);
            tube(mi);
        } else {
            moods(mi);
        }
        double add[2][kBase];
        bool finite = true;
        for (int c = 0; c < 2; ++c) {
            // Egyenáram-szűrő, majd a Hangulatok módban a hozzáadott rész lágy korlátja (küszöb alatt érintetlen)
            double px = dcX_[c], py = dcY_[c];
            const double g = 0.5 * (1.0 + dcR_), rr = dcR_;
            double* y = delta_[c];
            for (size_t i = 0; i < mi; ++i) {
                const double v = y[i];
                py = g * (v - px) + rr * py;
                px = v;
                y[i] = py;
            }
            dcX_[c] = px;
            dcY_[c] = py;
            finite = finite && std::isfinite(py);
            if (!mode_)
                for (size_t i = 0; i < mi; ++i)
                    if (const double a = std::fabs(y[i]); a > kGuardKnee)
                        y[i] = std::copysign(kGuardKnee + kGuardSpan * std::tanh((a - kGuardKnee) / kGuardSpan), y[i]);
            downsample(c, m, add[c]);
        }
        if (!finite) {   // sérült jel a lánc korábbi részéből: a hozzáadott rész kimarad, az állapota nullázva
            ++trips_;
            const Snapshot keep(*this);
            clear();
            keep.restore(*this);
            std::memset(add, 0, sizeof add);
        }
        if (!mode_) {   // a hozzáadott rész ezután retreatDelay mintával később szól, a száraz jel késése ezt már tartalmazza
            const size_t ahead = latency_ - retreatDelay(sr_);
            const double g = std::max(g_, gT_);
            for (size_t i = 0; i < m; ++i) {
                double dry[2], a[2] = { add[0][i], add[1][i] };
                for (int c = 0; c < 2; ++c) dry[c] = i >= ahead ? static_cast<double>(io[c][i - ahead]) : static_cast<double>(dry_[c][(pos_ + i + kDry - ahead) & (kDry - 1)]);
                retreat_.step(dry, a, g);
                add[0][i] = a[0];
                add[1][i] = a[1];
            }
        }
        if (!on_ || glide_ < 1.0) { glideOut(L, R, m, add); return; }
        for (size_t i = 0; i < m; ++i) {
            const size_t w = (pos_ + i) & (kDry - 1), r = (pos_ + i + kDry - latency_) & (kDry - 1);
            dry_[0][w] = L[i];
            dry_[1][w] = R[i];
            out_[0][i] = static_cast<double>(dry_[0][r]) + add[0][i];
            out_[1][i] = static_cast<double>(dry_[1][r]) + add[1][i];
        }
        pos_ = (pos_ + m) & (kDry - 1);
        if (mode_ && load_)
            for (Bq& q : loadBq_) q.run(out_[0], out_[1], m);
        for (size_t i = 0; i < m; ++i) {
            if (gLeft_ > 0) g_ = --gLeft_ == 0 ? gT_ : g_ + gStep_;
            L[i] = static_cast<float>(out_[0][i] * g_);
            R[i] = static_cast<float>(out_[1][i] * g_);
        }
    }

    /**
     * Átmenet a 0 % (érintetlen jel, 0 késés) és a működő állapot között: a száraz jel késése, a hozzáadott rész és a szorzó
     * együtt, simán úszik. A tört késést 6 pontos Lagrange-interpoláció adja; a két végponton a minta pontos.
     */
    void glideOut(float* L, float* R, size_t m, const double (&add)[2][kBase]) {
        static constexpr double den[6] = { -120, 24, -12, 12, -24, 120 };
        for (size_t i = 0; i < m; ++i) {
            const size_t w = (pos_ + i) & (kDry - 1);
            dry_[0][w] = L[i];
            dry_[1][w] = R[i];
            glide_ = on_ ? std::min(1.0, glide_ + glideStep_) : std::max(0.0, glide_ - glideStep_);
            if (gLeft_ > 0) g_ = --gLeft_ == 0 ? gT_ : g_ + gStep_;
            const double s = glide_ >= 1.0 ? 1.0 : glide_ * glide_ * glide_ * (glide_ * (glide_ * 6.0 - 15.0) + 10.0);
            const double at = s * static_cast<double>(latency_);
            const int whole = static_cast<int>(at), k = std::max(0, whole - 2);
            double v[2];
            if (at == whole) {
                for (int c = 0; c < 2; ++c) v[c] = dry_[c][(w + kDry - static_cast<size_t>(whole)) & (kDry - 1)];
            } else {
                v[0] = v[1] = 0.0;
                for (int j = 0; j < 6; ++j) {
                    double h = 1.0 / den[j];
                    for (int q = 0; q < 6; ++q) if (q != j) h *= at - k - q;
                    for (int c = 0; c < 2; ++c) v[c] += h * dry_[c][(w + kDry - static_cast<size_t>(k + j)) & (kDry - 1)];
                }
            }
            const double g = 1.0 + (g_ - 1.0) * s;
            L[i] = static_cast<float>((v[0] + s * add[0][i]) * g);
            R[i] = static_cast<float>((v[1] + s * add[1][i]) * g);
        }
        pos_ = (pos_ + m) & (kDry - 1);
    }

    /** A mellékág belső rátájú késleltetése a száraz ág egész mintájához (legfeljebb 4 minta). */
    void delaySide(size_t n) {
        const size_t d = align_.internal;
        if (d == 0) return;
        for (int c = 0; c < 2; ++c) {
            double tail[4];
            for (size_t i = 0; i < d; ++i) tail[i] = side_[c][n - d + i];   // n >= os_ >= d
            std::memmove(side_[c] + d, side_[c], (n - d) * sizeof(double));
            std::copy(sideTail_[c], sideTail_[c] + d, side_[c]);
            std::copy(tail, tail + d, sideTail_[c]);
        }
    }

    /** A száraz ág az állapot nullázásakor is folytatódik. */
    struct Snapshot {
        float dry[2][kDry];
        size_t pos;
        explicit Snapshot(const Harmonics& h) : pos(h.pos_) { std::memcpy(dry, h.dry_, sizeof dry); }
        void restore(Harmonics& h) const { std::memcpy(h.dry_, dry, sizeof dry); h.pos_ = pos; }
    };

    static constexpr size_t kH1 = 47, kH2 = 15, kH3 = 16;   // a FIR-ek előzménye

    const Tables& t_;
    Retreat retreat_;
    uint32_t sr_ = 48000, os_ = 4;
    double fsInt_ = 192000.0;
    size_t latency_ = 55;
    Align align_;
    int mode_ = 0, nb_ = 4, curve_ = 0, load_ = 0;
    bool primed_ = false, on_ = false;       // on_: a beállítás hat
    double glide_ = 0.0, glideStep_ = 0.0;   // 0: érintetlen jel, 1: működik

    double hT_[kHarmMaxBands][4] = {};
    double fT_[kHarmMaxBands - 1] = { 150.0, 1000.0, 5000.0, 10000.0 }, f_[kHarmMaxBands - 1] = { 150.0, 1000.0, 5000.0, 10000.0 };
    double dynT_ = 0.0, dyn_ = 0.0, driveT_ = 0.0, drive_ = 0.0, drive0_ = 0.0, drive1_ = 0.0;
    double gT_ = 1.0, g_ = 1.0, gStep_ = 0.0;
    uint32_t gLeft_ = 0, rampLen_ = 240, warm_ = 60, holdLen_ = 52, holdPos_ = 0;
    int hold_ = 0;
    size_t look_ = 12, lookPos_ = 0;   // az előretekintés lépésben, és a mostani lépés helye
    double lookW_[kLookSlots] = {};
    double kSlow_ = 0, kFast_ = 0, kSmooth_ = 0, kFall_ = 0, kRise_ = 0, kGlide_ = 0, dcR_ = 0, kBias_ = 0;

    Bq lp_[4], hp_[kHarmMaxBands - 1][2], loadBq_[curves::kLoadSections];
    Band band_[kHarmMaxBands];
    double in1_[2][kH1 + kBase], in2_[2][kH2 + 2 * kBase];
    double dnE1_[2][kH1 + kBase], dnO1_[2][kH1 + kBase], dnE2_[2][kH3 + 2 * kBase], dnO2_[2][kH3 + 2 * kBase];
    double side_[2][kMaxInt], delta_[2][kMaxInt], out_[2][kBase];
    double sideTail_[2][4];
    double dcX_[2], dcY_[2];
    double shift_[2] = {};   // az ellenütemű munkapont eltolódása (V)
    float dry_[2][kDry];
    size_t pos_ = 0, ctl_ = 0;
    uint32_t trips_ = 0;
    double peak_ = 0.0;
    std::atomic<float> inPeak_{0.0f}, inShift_{0.0f};   // írja: a hangszál; olvassa: a híd
};

} // namespace ee_analyzer::harm
