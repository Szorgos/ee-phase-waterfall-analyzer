#pragma once
/**
 * @file bass_joint.hpp
 * @brief Basszus-összhang, L1: a két hangszóró basszusszűrőinek együttes optimalizálása egy hallgatóhely körüli
 *        pontokra (tiszta számoló modul; felület, protokoll és valós idejű kód nélkül).
 *
 * Bemenet: pontonként a bal és a jobb hangszóró komplex átvitele közös időalapon (BassPair, L0), a célgörbe és a lánc
 * mostani beállításai (mélyvágás, mono-keverés, mintavétel, EQ-mód). Kimenet: csatornánként paraméteres sávok (csúcs és
 * alsó polc, RLC BT, x1 – a motor EQ-jának saját szűrői), az előre jelzett görbék, a kihagyásos ellenőrzés és a
 * szükséges előerősítés.
 *
 * Keret (a terv 1.3 / 1.4a pontja és a tulajdonos döntései szerint): egy hallgatóhely; paraméteres IIR-szakaszok;
 * nincs mindentáteresztő szűrő, késleltetés-keresés, csatornák közti áthallás, szabad formájú FIR és több ülőhelyre
 * szóló cél.
 *
 * Jelmodell. Az m. pont nyomása az s. helyzetben (s = együtt / csak bal / csak jobb):
 *     P_{s,m}(f) = Σ_c H_{c,m}(f) · B_{s,c}(f) · E_c(f)
 *   - B: a mono-keverés (mono_bass.hpp) bemenet → hangszóró átvitele a motor valódi beállításával. IIR-ben
 *     „csak bal”: B_L = AP − a·LP/2, B_R = a·LP/2 (LP: LR4 aluláteresztő, AP: másodrendű mindenáteresztő a határon);
 *     „együtt”: B_L = B_R = AP. FIR-ben ugyanez a közös késés nélkül, AP = 1, LP = |LR4 LP|.
 *   - E_c a lejátszott szűrő:
 *       * minimálfázisú (EqMode::Iir): E_c = F_c, a szakaszok komplex átvitele, pontosan a motor szűrőivel (LSP RLC BT
 *         harang és alsó polc, bilineáris transzformáció a középfrekvenciára előtorzítva, decramp-rátán);
 *       * lineáris fázisú (EqMode::Fft): E_c = A_c, a motor kernelének valódi nagyságmenete: a |F_c| a 2^rang pontos
 *         rács binjein, nullfázisú IFFT, Blackman–Nuttall ablak (lsp Equalizer::reconfigure). A közös késés
 *         (1,5·N minta) mindkét csatornán azonos, az összeg nagyságán nem változtat, ezért kimarad.
 *   - A mélyvágás (S2) mindkét csatornán és minden helyzetben azonos szorzó; a célgörbéhez képest kiesik, ezért a
 *     modellben nincs benne. A mélyvágás alatt a szűrő nem emelhet (korlát).
 *
 * Célfüggvény (a terv 1.3 pontja):
 *     J = Σ_s α_s Σ_m w_m Σ_k v_k [L_{s,m,k} − T_k − g_s]²  +  β·R_emelés  +  γ·R_simaság
 *   - L = 20·log10|S(P)|, S: 1/6 oktávos komplex simítás (háromszög súly log f-ben, mint a smoothSpectrum);
 *   - g_s: szabad szinteltolás, zárt alakban (a súlyozott átlag); a Jacobi-mátrix ezt is figyelembe veszi
 *     (változóvetítés);
 *   - v_k völgymaszk (0,1, ahol a pont a saját 1 oktávos görbéje alatt ≥ 10 dB-lel van), w_m pontsúly (középső 2);
 *   - α = (1; 0,25; 0,25); 100 %-os, ≥ 80 Hz-es mono-keverésnél a határ alatt a „csak bal / csak jobb” súlya 0;
 *   - R_emelés: az eredő |F_c| túllépése a korláton (sűrű rácson), és a mélyvágás alatt minden emelés;
 *   - R_simaság: |F_c| dB-jének második differenciája a sávrácson (a fölösleges nagy Q ellen);
 *   - a szakaszszám büntetése (R_szám) a szakasz felvételének küszöbe: új szakasz csak ≥ 0,2 dB-es RMS-javulással.
 *
 * Megoldó: mohó kezdőpont (a legnagyobb súlyozott hibánál, a nagyobb gradiensű csatornán, rövid LM az új szakaszon),
 * együttes Levenberg–Marquardt analitikus Jacobi-mátrixszal, többes indítás rögzített maggal, a kis szakaszok
 * elhagyása, a korlátok kikényszerítése, majd kihagyásos ellenőrzés (szükség esetén kevesebb szakasz és kisebb Q-határ).
 *
 * A Q a motor saját Q-ja (EqBandPod::q, RLC BT). Ez a harangnál nem a szokásos (RBJ) Q: a sávszélesség az erősítéstől
 * is függ, és kis erősítésnél a szokásos Q kb. (1 + 2·Q) / (2·√2).
 *
 * NINCS MEGVALÓSÍTVA: a FIR és az SPM EQ-mód saját kernelmodellje (a FIR-mód a sávok csonkolt IIR-impulzusválaszából,
 * az SPM spektrális átfedéssel dolgozik). A lineáris fázisú modell az FFT-módé; a lineáris fázisú javaslat erre szól.
 *
 * Csak háttérszálon hívható (foglal, és másodpercekig is számolhat). A valós idejű úthoz nincs köze.
 */
#include "auto_eq.hpp"
#include "bass_pair.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aqulify::room {

enum class BassPlayMode { Auto = 0, MinPhase = 1, LinearPhase = 2 };

inline const char* bassPlayModeName(BassPlayMode m) {
    switch (m) {
        case BassPlayMode::Auto: return "auto";
        case BassPlayMode::MinPhase: return "min_phase";
        case BassPlayMode::LinearPhase: return "linear_phase";
    }
    return "";
}

/** A mono-keverés beállítása (ParamData: kFlagMono, monoAmount / 100, monoFreqHz, monoMode). */
struct BassMonoMix {
    bool on = false;
    double amount = 0.0;    // 0..1
    double freqHz = 100.0;  // 40..250
    bool fir = false;       // a keverés lineáris fázisú (FIR) módban fut
};

struct BassJointConfig {
    double fLo = 20.0;            // a célfüggvény sávja (Hz)
    double fHi = 250.0;
    int maxSections = 30;         // csatornánként legfeljebb ennyi sáv a lánc felé (a szintpolccal együtt), 1..30
    double maxBoostDb = 6.0;      // az eredő szűrő legnagyobb emelése, 0..9 dB
    double qMax = 10.0;           // a harang Q-jának felső határa (a motor Q-ja), 0,5..10
    double subsonicHz = 0.0;      // a mélyvágás határa (0: ki); alatta a szűrő nem emel
    double sampleRate = 48000.0;  // a feldolgozás mintavétele
    int decramp = 1;              // IIR-túlmintavételezés (ee::Equalizer::decrampFactor)
    int kernelRank = 0;           // a lineáris fázisú kernel rangja; 0: automatikus (bassFirRankFor)
    BassPlayMode mode = BassPlayMode::Auto;
    BassMonoMix mono;
    int centerPoint = 0;              // a középső pont (súlya 2), ha a pointWeights üres
    std::vector<double> pointWeights; // pontsúlyok (üres: középső 2, a többi 1)
    uint32_t seed = 20261221u;        // a többes indítás véletlen magja
    int starts = 8;                   // a mohó kezdőpont + 7 zavart indítás
    bool leaveOneOut = true;
    int maxIter = 200;
};

/** Egy csatorna javaslata. */
struct BassChannelPlan {
    double levelDb = 0.0;          // a csatorna basszusszintje (rögzített sarkú alsó polc, lásd kBassLevelShelf*)
    std::vector<AutoEqBand> bands; // a lánc felé: harang (1) és alsó polc (5), RLC BT, x1; a szintpolc az utolsó
    double maxBoostDb = 0.0;       // az eredő szűrő legnagyobb emelése (sűrű rácson, 10 Hz .. 2·fHi)
    double aboveBandMaxDb = 0.0;   // a legnagyobb |eltérés| a sáv fölött (fHi .. 2·fHi), ahol a szobakorrekció dolgozik
};

struct BassModelResult {
    bool ok = false;
    BassPlayMode mode = BassPlayMode::MinPhase;
    double rmsDb = 0.0;               // a súlyozott adattag négyzetes közepe, mindhárom helyzet (dB)
    double rmsBeforeDb = 0.0;         // ugyanez szűrő nélkül
    double rmsTogetherBeforeDb = 0.0; // az „együtt” helyzet súlyozott RMS-e szűrő nélkül és szűrővel
    double rmsTogetherAfterDb = 0.0;
    double cost = 0.0;                // a teljes célfüggvény (a büntetésekkel)
    BassChannelPlan ch[2];
    double preampDb = 0.0;            // a szükséges előerősítés (≤ 0)
    std::vector<std::vector<double>> beforeDb, afterDb; // „együtt”, pontonként, a sávrácson (simítva, abszolút dB)
    std::vector<double> looBeforeDb, looAfterDb;        // a kihagyott pont saját RMS-e szűrő nélkül / a többin tanítva
    double looMeanChangeDb = 0.0;     // átlagos változás a kihagyott pontokon (negatív: javul)
    double looWorstChangeDb = 0.0;    // a legrosszabb kihagyott pont változása
    bool looPassed = true;
    int looRestarts = 0;              // ennyiszer kellett szigorítani (kevesebb szakasz, kisebb Q-határ)
    double qMaxUsed = 0.0;            // a végül érvényes Q-határ
    int lmIterations = 0;
    double scenarioWeight[3] = {};    // a helyzetek (együtt, csak bal, csak jobb) normált összsúlya a célfüggvényben
    double singleWeightBelowMix = 0.0;// a „csak bal / csak jobb” súlya a mono-keverés határa alatt
};

struct BassJointResult {
    bool ok = false;
    std::string error;                // NO_POINTS | TOO_FEW_POINTS | BAD_POINT | GRID_MISMATCH | BAD_PARAMS | BAD_TARGET
    std::vector<double> freq;         // a sávrács (Hz)
    std::vector<double> targetDb;     // a célgörbe a sávrácson
    BassModelResult minPhase, linearPhase;  // a futtatott modellek (Auto: mindkettő)
    BassPlayMode chosen = BassPlayMode::MinPhase;
};

// A csatornaszint megvalósítása: rögzített sarkú alsó polc (2·fHi, Q 0,5). Tiszta, széles sávú szintállítás a 250 Hz
// fölötti hangképet (balanszot) is elmozdítaná; a polc a basszussávra hat, és a modell pontosan számol vele.
constexpr double kBassLevelShelfFactor = 2.0;
constexpr double kBassLevelShelfQ = 0.5;
constexpr double kBassLevelMinDb = -6.0, kBassLevelMaxDb = 3.0;
constexpr double kBassGainMinDb = -15.0, kBassGainMaxDb = 6.0;
constexpr double kBassQMin = 0.5;
constexpr double kBassShelfQMax = 2.0;
constexpr double kBassSubsonicTolDb = 0.1;    // a mélyvágás alatt ennyi „emelés” még nem számít emelésnek
constexpr double kBassAddMinRmsDb = 0.2;      // új szakasz csak ennyi RMS-javulással (R_szám)
constexpr double kBassPruneDb = 0.25;         // ennél kisebb erősítésű szakasz kimarad
constexpr double kBassLooMaxWorseDb = 1.5;    // a kihagyott pont legfeljebb ennyit romolhat
constexpr double kBassValleyDepthDb = 10.0;
constexpr double kBassValleyWeight = 0.1;
constexpr double kBassBoostWeight = 1.0;      // β (dB-nként, rácspontonként, a normált adattaghoz)
constexpr double kBassSmoothWeight = 0.01;    // γ (rácspontonként)
constexpr double kBassIirSafeWeight = 100.0;  // a motor IIR-pontossági korlátja (minimálfázis), neperenként
constexpr double kBassAboveWeight = 0.1;      // a sáv fölötti (fHi .. 2·fHi) eltérés súlya, rácspontonként

// A motor IIR-harangja (lsp, float együtthatók és állapot) nagyon mély frekvencián, a mintavételhez képest, pontatlan.
// Mérve (test_room L1, 2. pont, 2026-12-21; +6 dB-es harang, 3 s-os szinusz a motor ee::Equalizer-én át):
//   48 kHz: 15–60 Hz, Q 1/4/10 mind ±0,03 dB-en belül;
//   96 kHz: 15 Hz Q 10 → +4,3 dB; 192 kHz: 15 Hz Q 4 → +3,2 dB, Q 10 → −1,7 dB; 384 kHz: 15 Hz Q 4 → −6,3 dB,
//   20 Hz Q 1 → +6,7 dB, 30 Hz Q 10 → −1,7 dB.
// A pontos tartomány mérve: f/fs ≥ kb. 6,5e-5 · Q^0,4. A modell ezt 1,3-szoros tartalékkal korlátként kezeli
// (kBassIirSafeK): ennél mélyebb vagy keskenyebb minimálfázisú szakaszt nem ad. A görbe (ee::Equalizer::response) és a
// lineáris fázisú kernel (a görbéből számolt nagyságmenet) ettől nem szenved; ott nincs ilyen korlát.
constexpr double kBassIirSafeK = 8.5e-5;
constexpr double kBassIirSafeExp = 0.4;

/** A motor IIR-szakasza ezen a frekvencián, ezzel a Q-val és szűrő-mintavétellel (decramp-rátán) pontos-e. */
inline bool bassIirPrecise(double f, double q, double fs) {
    return f / fs >= kBassIirSafeK * std::pow(std::max(q, 1e-3), kBassIirSafeExp) * (1.0 - 1e-9);
}

/** A lineáris fázisú kernel rangja a mintavételhez (= ee::Equalizer::firRankFor; a teszt összeveti). */
inline int bassFirRankFor(double sampleRate) {
    if (sampleRate < 88200.0) return 12;
    if (sampleRate < 176400.0) return 13;
    if (sampleRate < 352800.0) return 14;
    return 15;
}

/**
 * Az EQ túlmintavételezési tényezője (decramp, ParamData.eqDecramp 0..3) a mintavételhez (= ee::Equalizer::decrampFactor;
 * a teszt összeveti). A híd az ee_dsp nélkül fordul, ezért itt van egy másolata.
 */
inline int bassDecrampFactor(int decramp, double sampleRate) {
    if (!(sampleRate > 0.0)) return 1;
    const float kf = 44100.0f / static_cast<float>(sampleRate);
    int e = 1;
    switch (decramp) {
        case 1: e = 2; break;
        case 2: e = 3; break;
        case 3: e = 4; break;
        case 4: e = 6; break;
        case 5: e = 8; break;
        default: e = 1; break;
    }
    e = static_cast<int>(std::ceil(static_cast<float>(e) * kf));
    switch (e) {
        case 0: case 1: return 1;
        case 2: case 3: case 4: case 6: case 8: return e;
        case 5: case 7: return e + 1;
        default: return 8;
    }
}

namespace bass_joint_detail {

constexpr double kPi = 3.14159265358979323846;
constexpr double kLn10Over20 = 2.30258509299404568402 / 20.0;
constexpr double kDbPerNeper = 20.0 / 2.30258509299404568402;

/** Egy szakasz (vagy szintpolc) a számoláshoz: típus, paraméterek, és a leképezés deriváltjai (u → paraméter). */
struct Sec {
    int type = 1;           // 1 harang, 5 alsó polc
    double f = 100.0, db = 0.0, q = 1.0;
    double dLnF = 0.0, dDb = 0.0, dLnQ = 0.0;   // d(ln f)/du, d(dB)/du, d(ln q)/du (0: nem szabad paraméter)
};

/**
 * Egy szakasz ln H-ja egy frekvencián, a motor szűrőivel (lsp Filter::calc_rlc_filter + bilinear_transform, x1), és a
 * deriváltjai ln f0, dB és ln Q szerint. fs: a szűrő mintavétele (decramp-rátán).
 */
inline std::complex<double> sectionLnH(const Sec& s, double fs, double f, std::complex<double>* dLnF0 = nullptr,
                                       std::complex<double>* dDb = nullptr, std::complex<double>* dLnQ = nullptr) {
    using C = std::complex<double>;
    const double f0 = std::min(s.f, 0.49 * fs);
    const double w0 = kPi * f0 / fs;
    const double fw = std::min(f, 0.499 * fs);
    const double om = std::tan(kPi * fw / fs) / std::tan(w0);
    const double lam = s.db * kLn10Over20;   // ln G (G lineáris erősítés)
    const double G = std::exp(lam);
    double t0, t1, t2, b0, b1, b2;          // H(p) = (t0 + t1 p + t2 p²) / (b0 + b1 p + b2 p²), p = jΩ
    double dt0l, dt1l, dt2l, db0l, db1l, db2l;   // d/dλ
    double dt1q, db1q;                      // d/d ln q
    if (s.type == 5) {
        const double k = 2.0 / (1.0 + s.q);
        const double g4 = std::exp(0.25 * lam), g2 = std::exp(0.5 * lam), g34 = std::exp(0.75 * lam);
        t0 = g34; t1 = k * g2; t2 = g4;
        b0 = 1.0 / g4; b1 = k; b2 = g4;
        dt0l = 0.75 * t0; dt1l = 0.5 * t1; dt2l = 0.25 * t2;
        db0l = -0.25 * b0; db1l = 0.0; db2l = 0.25 * b2;
        const double dkq = -2.0 * s.q / ((1.0 + s.q) * (1.0 + s.q));
        dt1q = dkq * g2; db1q = dkq;
    } else {
        const double g = G;
        const double den = 1.0 + 2.0 * s.q;
        const double k = 2.0 * (1.0 / g + g) / den;
        const double r = std::sqrt(1.0 + g * g);
        const double sn = g / r, cs = 1.0 / r;
        const double r3 = r * r * r;
        const double dkl = 2.0 * (g - 1.0 / g) / den;
        const double dsl = g / r3, dcl = -g * g / r3;
        t0 = 1.0; t1 = k * sn; t2 = 1.0;
        b0 = 1.0; b1 = k * cs; b2 = 1.0;
        dt0l = 0.0; dt2l = 0.0; db0l = 0.0; db2l = 0.0;
        dt1l = dkl * sn + k * dsl;
        db1l = dkl * cs + k * dcl;
        const double dkq = -4.0 * s.q * (1.0 / g + g) / (den * den);
        dt1q = dkq * sn; db1q = dkq * cs;
    }
    (void)G;
    const C N(t0 - t2 * om * om, t1 * om);
    const C D(b0 - b2 * om * om, b1 * om);
    const C lnH = std::log(N) - std::log(D);
    if (dLnF0) {
        const C dOm = C(-2.0 * t2 * om, t1) / N - C(-2.0 * b2 * om, b1) / D;
        const double dOmDlnF0 = -om * 2.0 * w0 / std::sin(2.0 * w0);
        *dLnF0 = dOm * dOmDlnF0;
    }
    if (dDb) {
        const C dl = C(dt0l - dt2l * om * om, dt1l * om) / N - C(db0l - db2l * om * om, db1l * om) / D;
        *dDb = dl * kLn10Over20;
    }
    if (dLnQ) *dLnQ = C(0.0, dt1q * om) / N - C(0.0, db1q * om) / D;
    return lnH;
}

/** Egyszerű, platformfüggetlen véletlen (splitmix64): azonos maggal bitre azonos sorozat. */
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform(double a, double b) { return a + (b - a) * (static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0)); }
};

struct Bounds {
    double lo = 0.0, hi = 1.0;
};
inline double mapU(double u, const Bounds& b, double& d) {
    const double t = std::tanh(u);
    const double h = 0.5 * (b.hi - b.lo);
    d = h * (1.0 - t * t);
    return 0.5 * (b.hi + b.lo) + h * t;
}
inline double unmapU(double x, const Bounds& b) {
    const double h = 0.5 * (b.hi - b.lo);
    if (!(h > 0.0)) return 0.0;
    double t = (x - 0.5 * (b.hi + b.lo)) / h;
    t = std::clamp(t, -0.999999, 0.999999);
    return std::atanh(t);
}

} // namespace bass_joint_detail

/** Egy sáv (harang / alsó polc, RLC BT, x1) komplex átvitele a motor szűrőivel. fs: a szűrő mintavétele. */
inline std::complex<double> bassBandResponse(const AutoEqBand& b, double fs, double f) {
    bass_joint_detail::Sec s;
    s.type = b.type == 5 ? 5 : 1;
    s.f = b.freq;
    s.db = b.gainDb;
    s.q = b.q;
    return std::exp(bass_joint_detail::sectionLnH(s, fs, f));
}

/**
 * A motor FFT-módú, lineáris fázisú kernelének nagyságmenet-modellje (lsp Equalizer::reconfigure, EQM_FFT):
 * a |F| a binek frekvenciáján (k·sr/N, k = 0..N/2), nullfázisú inverz FFT, N/2-re tolva, Blackman–Nuttall ablak.
 *     A(f) = (1/N) Σ_k |F_k| · W(ω − ω_k),   W(θ) = Σ_{m=−N/2}^{N/2−1} w[m + N/2] e^{−jθm}
 * (a közös N/2-es késés nélkül). Mivel Σ_k W(ω − ω_k)/N = w[N/2], a sík rész zárt alakú:
 *     A(f) = w[N/2] + Σ_{k ≤ K} C_k(f) · (|F_k| − 1),
 * és a K fölötti binek (ahol a basszusszűrő |F| ≈ 1, és az ablak oldalhurka −98 dB) elhagyhatók. A W(θ) az ablak
 * koszinuszos alakjából zárt alakú (Dirichlet-magok összege).
 */
class BassLinearKernel {
public:
    /** sr: mintavétel, rank: a kernel rangja (N = 2^rank), fMaxEval: a legmagasabb kiértékelt frekvencia. */
    void build(double sr, int rank, double fMaxEval) {
        sr_ = sr;
        n_ = static_cast<double>(size_t{1} << rank);
        binHz_ = sr / n_;
        const int half = static_cast<int>(n_ / 2.0);
        kMax_ = std::min(half, static_cast<int>(std::ceil(fMaxEval / binHz_)) + 16);
        // lsp windows::nuttall_general (Blackman–Nuttall): w[i] = a0 − a1 cos(iφ) + a2 cos(2iφ) − a3 cos(3iφ), φ = 2π/(N−1)
        a_[0] = 0.3635819; a_[1] = -0.4891775; a_[2] = 0.1365995; a_[3] = -0.0106411;
        phi_ = 2.0 * bass_joint_detail::kPi / (n_ - 1.0);
        w0_ = 0.0;
        for (int r = 0; r < 4; ++r) w0_ += a_[r] * std::cos(r * phi_ * (n_ / 2.0));
    }
    double binHz() const { return binHz_; }
    int bins() const { return kMax_ + 1; }   // a figyelembe vett binek: 0..kMax
    double flat() const { return w0_; }
    double sampleRate() const { return sr_; }
    /** A C_k(f) együtthatók (k = 0..kMax). */
    void coeffs(double f, std::vector<std::complex<double>>& c) const {
        c.assign(static_cast<size_t>(kMax_ + 1), {});
        const double w = 2.0 * bass_joint_detail::kPi * f / sr_;
        const int half = static_cast<int>(n_ / 2.0);
        for (int k = 0; k <= kMax_; ++k) {
            const double wk = 2.0 * bass_joint_detail::kPi * k / n_;
            std::complex<double> v = W(w - wk);
            if (k > 0 && k < half) v += W(w + wk);
            c[static_cast<size_t>(k)] = v / n_;
        }
    }
    /** A kernel A(f)-je egy sávlistára (a teszthez és az előrejelzéshez). fsDesign: a szűrők mintavétele. */
    std::complex<double> response(const std::vector<AutoEqBand>& bands, double f) const {
        std::vector<std::complex<double>> c;
        coeffs(f, c);
        std::complex<double> a(w0_, 0.0);
        for (int k = 0; k <= kMax_; ++k) {
            double mag = 1.0;
            for (const auto& b : bands) mag *= std::abs(bassBandResponse(b, sr_, k * binHz_));
            a += c[static_cast<size_t>(k)] * (mag - 1.0);
        }
        return a;
    }

private:
    /** Σ_{m=−N/2}^{N/2−1} e^{−jαm} = e^{jα/2} · sin(Nα/2) / sin(α/2). */
    std::complex<double> dirichlet(double alpha) const {
        const double s = std::sin(0.5 * alpha);
        // α ≈ 2πq (q egész): a sorozat minden tagja e^{−j2πqm} = 1, az összeg N
        if (std::fabs(s) < 1e-12) return { n_, 0.0 };
        const double v = std::sin(0.5 * n_ * alpha) / s;
        return { v * std::cos(0.5 * alpha), v * std::sin(0.5 * alpha) };
    }
    /** W(θ) = Σ_m w[m + N/2] e^{−jθm}, a koszinuszos tagok szerint. */
    std::complex<double> W(double theta) const {
        std::complex<double> acc = a_[0] * dirichlet(theta);
        for (int r = 1; r < 4; ++r) {
            const double rp = r * phi_;
            const std::complex<double> e = std::polar(1.0, rp * n_ / 2.0);
            acc += 0.5 * a_[r] * (e * dirichlet(theta - rp) + std::conj(e) * dirichlet(theta + rp));
        }
        return acc;
    }

    double sr_ = 48000.0, n_ = 4096.0, binHz_ = 11.71875, phi_ = 0.0, w0_ = 1.0;
    double a_[4] = {};
    int kMax_ = 0;
};

namespace bass_joint_detail {

/** A modell: a mért adatok, a súlyok, a lejátszási mód; θ → maradékvektor és Jacobi-mátrix. */
class Model {
public:
    // ---- beállítás
    int M = 0;                                   // pontok
    std::vector<double> grid;                    // a BassPair rácsa
    std::vector<int> band;                       // a sávrács indexei a grid-ben
    std::vector<std::vector<std::pair<int, double>>> smooth;   // sávsoronként: (grid-index, súly)
    std::vector<int> need;                       // a simításhoz szükséges grid-indexek (növekvő)
    std::vector<int> needPos;                    // grid-index → need-beli hely (−1: nem kell)
    // G[s][m][c][needPos]: H_{c,m} · B_{s,c}
    std::vector<std::complex<double>> G;
    std::vector<double> T;                       // a cél a sávrácson
    std::vector<double> W;                       // [s][m][k] a normált súly (0: nincs sor)
    double alpha[3] = { 1.0, 0.25, 0.25 };
    double fsDesign = 48000.0;
    bool linear = false;
    BassLinearKernel kernel;
    std::vector<std::vector<std::complex<double>>> kc;   // needPos → C_k
    std::vector<double> binF;                    // a binek frekvenciája
    std::vector<double> cgrid;                   // a korlátok sűrű rácsa
    double guardHz = 0.0;                        // ez alatt nincs emelés
    double maxBoostDb = 6.0;
    double levelShelfHz = 500.0;
    double fLo = 20.0, fHi = 250.0;

    // ---- a paraméterek elrendezése
    std::vector<int> types[2];                   // csatornánként a szakaszok típusa
    double qMax = 10.0;

    int nParams() const { return 2 + 3 * static_cast<int>(types[0].size() + types[1].size()); }
    int offset(int c) const { return c == 0 ? 0 : 1 + 3 * static_cast<int>(types[0].size()); }

    Bounds levelBounds() const { return { kBassLevelMinDb, std::min(kBassLevelMaxDb, maxBoostDb) }; }
    Bounds fBounds() const { return { std::log(fLo), std::log(fHi) }; }
    Bounds gBounds() const { return { kBassGainMinDb, std::min(kBassGainMaxDb, std::max(0.0, maxBoostDb)) }; }
    Bounds qBounds(int type) const {
        return { std::log(kBassQMin), std::log(type == 5 ? kBassShelfQMax : std::max(kBassQMin * 1.0001, qMax)) };
    }

    size_t idxG(int s, int m, int c, int p) const {
        return ((static_cast<size_t>(s) * M + m) * 2 + c) * need.size() + p;
    }
    size_t idxW(int s, int m, int k) const { return (static_cast<size_t>(s) * M + m) * band.size() + k; }

    /** θ → a szakaszok (a leképezés deriváltjaival). A szintpolc az utolsó. */
    void secs(const std::vector<double>& th, int c, std::vector<Sec>& out) const {
        out.clear();
        const int o = offset(c);
        for (size_t i = 0; i < types[c].size(); ++i) {
            Sec s;
            s.type = types[c][i];
            const double* u = &th[static_cast<size_t>(o) + 1 + 3 * i];
            s.f = std::exp(mapU(u[0], fBounds(), s.dLnF));
            s.db = mapU(u[1], gBounds(), s.dDb);
            s.q = std::exp(mapU(u[2], qBounds(s.type), s.dLnQ));
            out.push_back(s);
        }
        Sec lv;
        lv.type = 5;
        lv.f = levelShelfHz;
        lv.q = kBassLevelShelfQ;
        lv.db = mapU(th[static_cast<size_t>(o)], levelBounds(), lv.dDb);
        out.push_back(lv);
    }

    /** ln F és a deriváltjai (u szerint) egy frekvencián; dl: csatornánkénti paraméterszám hosszú. */
    std::complex<double> lnF(const std::vector<Sec>& ss, double f, std::complex<double>* dl) const {
        std::complex<double> acc(0.0, 0.0);
        const size_t n = ss.size() - 1;
        for (size_t i = 0; i < ss.size(); ++i) {
            std::complex<double> a, b, c;
            acc += sectionLnH(ss[i], fsDesign, f, dl ? &a : nullptr, dl ? &b : nullptr, dl ? &c : nullptr);
            if (!dl) continue;
            if (i == n) {
                dl[0] = b * ss[i].dDb;
            } else {
                dl[1 + 3 * i] = a * ss[i].dLnF;
                dl[2 + 3 * i] = b * ss[i].dDb;
                dl[3 + 3 * i] = c * ss[i].dLnQ;
            }
        }
        return acc;
    }

    struct Eval {
        std::vector<double> r;      // maradékok
        std::vector<double> J;      // sorfolytonos Jacobi (r.size() × np)
        double cost = 0.0;          // Σ r²
        double dataMs = 0.0;        // a normált adattag (dB²)
        double togetherMs = 0.0, togetherW = 0.0;
        double g[3] = {};           // a szinteltolások
    };

    /**
     * A kiértékelés. wantJ: Jacobi-mátrix is. lOut (ha nem null): [s][m][k] a simított szint (dB).
     */
    void evaluate(const std::vector<double>& th, bool wantJ, Eval& ev, std::vector<double>* lOut = nullptr) const {
        using C = std::complex<double>;
        const int np = nParams();
        const size_t NP = need.size();
        const size_t K = band.size();
        // csatornánként: E_c a need-pontokon és dE_c/du
        std::vector<C> E[2];
        std::vector<C> dE[2];        // [p][needPos]
        std::vector<double> dbGrid[2];   // tervezett |F| dB a sávrácson
        std::vector<double> dDbGrid[2];  // [p][k]
        std::vector<double> dbC[2];      // a sűrű rácson
        std::vector<double> dDbC[2];
        int npc[2];
        std::vector<Sec> ss;
        std::vector<C> dl;
        for (int c = 0; c < 2; ++c) {
            secs(th, c, ss);
            npc[c] = 1 + 3 * static_cast<int>(types[c].size());
            const size_t P = static_cast<size_t>(npc[c]);
            dl.assign(P, C(0.0, 0.0));
            E[c].assign(NP, C(0.0, 0.0));
            if (wantJ) dE[c].assign(P * NP, C(0.0, 0.0));
            // tervezett |F| a sávrácson (simasághoz) és a need-pontokon (minimálfázis)
            std::vector<C> lnNeed(NP), dlNeed(wantJ ? P * NP : 0);
            for (size_t q = 0; q < NP; ++q) {
                lnNeed[q] = lnF(ss, grid[static_cast<size_t>(need[q])], wantJ ? dl.data() : nullptr);
                if (wantJ) for (size_t p = 0; p < P; ++p) dlNeed[p * NP + q] = dl[p];
            }
            dbGrid[c].assign(K, 0.0);
            if (wantJ) dDbGrid[c].assign(P * K, 0.0);
            for (size_t k = 0; k < K; ++k) {
                const int q = needPos[static_cast<size_t>(band[k])];
                dbGrid[c][k] = kDbPerNeper * lnNeed[static_cast<size_t>(q)].real();
                if (wantJ) for (size_t p = 0; p < P; ++p) dDbGrid[c][p * K + k] = kDbPerNeper * dlNeed[p * NP + q].real();
            }
            if (!linear) {
                for (size_t q = 0; q < NP; ++q) {
                    E[c][q] = std::exp(lnNeed[q]);
                    if (wantJ) for (size_t p = 0; p < P; ++p) dE[c][p * NP + q] = E[c][q] * dlNeed[p * NP + q];
                }
            } else {
                const size_t B = binF.size();
                std::vector<double> mag(B), dmag(wantJ ? P * B : 0);
                for (size_t b = 0; b < B; ++b) {
                    const C l = lnF(ss, binF[b], wantJ ? dl.data() : nullptr);
                    mag[b] = std::exp(l.real());
                    if (wantJ) for (size_t p = 0; p < P; ++p) dmag[p * B + b] = mag[b] * dl[p].real();
                }
                for (size_t q = 0; q < NP; ++q) {
                    const auto& cq = kc[q];
                    C a(kernel.flat(), 0.0);
                    for (size_t b = 0; b < B; ++b) a += cq[b] * (mag[b] - 1.0);
                    E[c][q] = a;
                    if (wantJ)
                        for (size_t p = 0; p < P; ++p) {
                            C d(0.0, 0.0);
                            const double* dm = &dmag[p * B];
                            for (size_t b = 0; b < B; ++b) d += cq[b] * dm[b];
                            dE[c][p * NP + q] = d;
                        }
                }
            }
            // a korlátok sűrű rácsa
            const size_t CG = cgrid.size();
            dbC[c].assign(CG, 0.0);
            if (wantJ) dDbC[c].assign(P * CG, 0.0);
            for (size_t i = 0; i < CG; ++i) {
                const C l = lnF(ss, cgrid[i], wantJ ? dl.data() : nullptr);
                dbC[c][i] = kDbPerNeper * l.real();
                if (wantJ) for (size_t p = 0; p < P; ++p) dDbC[c][p * CG + i] = kDbPerNeper * dl[p].real();
            }
        }

        // adatsorok: L és dL
        struct Row { int s, m, k; double w, L; };
        std::vector<Row> rows;
        rows.reserve(3 * static_cast<size_t>(M) * K);
        std::vector<double> dL;   // [row][np]
        if (lOut) lOut->assign(3 * static_cast<size_t>(M) * K, 0.0);
        std::vector<C> dPs(static_cast<size_t>(np));
        for (int s = 0; s < 3; ++s)
            for (int m = 0; m < M; ++m)
                for (size_t k = 0; k < K; ++k) {
                    const double w = W[idxW(s, m, static_cast<int>(k))];
                    if (!(w > 0.0) && !lOut) continue;
                    C Ps(0.0, 0.0);
                    if (wantJ && w > 0.0) std::fill(dPs.begin(), dPs.end(), C(0.0, 0.0));
                    for (const auto& [j, sw] : smooth[k]) {
                        const size_t q = static_cast<size_t>(needPos[static_cast<size_t>(j)]);
                        for (int c = 0; c < 2; ++c) {
                            const C g = G[idxG(s, m, c, static_cast<int>(q))] * sw;
                            Ps += g * E[c][q];
                            if (wantJ && w > 0.0) {
                                const int o = offset(c);
                                for (int p = 0; p < npc[c]; ++p) dPs[static_cast<size_t>(o + p)] += g * dE[c][static_cast<size_t>(p) * NP + q];
                            }
                        }
                    }
                    const double a2 = std::max(std::norm(Ps), 1e-30);
                    const double L = 10.0 * std::log10(a2);
                    if (lOut) (*lOut)[idxW(s, m, static_cast<int>(k))] = L;
                    if (!(w > 0.0)) continue;
                    rows.push_back({ s, m, static_cast<int>(k), w, L });
                    if (wantJ) {
                        const size_t base = dL.size();
                        dL.resize(base + static_cast<size_t>(np));
                        for (int p = 0; p < np; ++p)
                            dL[base + static_cast<size_t>(p)] = kDbPerNeper * (std::conj(Ps) * dPs[static_cast<size_t>(p)]).real() / a2;
                    }
                }
        // szinteltolás (zárt alak) és a deriváltja
        double sw[3] = {}, se[3] = {};
        std::vector<double> sd(wantJ ? 3 * static_cast<size_t>(np) : 0, 0.0);
        for (size_t i = 0; i < rows.size(); ++i) {
            const Row& rw = rows[i];
            sw[rw.s] += rw.w;
            se[rw.s] += rw.w * (rw.L - T[static_cast<size_t>(rw.k)]);
            if (wantJ)
                for (int p = 0; p < np; ++p) sd[static_cast<size_t>(rw.s) * np + p] += rw.w * dL[i * np + p];
        }
        for (int s = 0; s < 3; ++s) {
            ev.g[s] = sw[s] > 0.0 ? se[s] / sw[s] : 0.0;
            if (wantJ && sw[s] > 0.0)
                for (int p = 0; p < np; ++p) sd[static_cast<size_t>(s) * np + p] /= sw[s];
        }
        // a maradékok
        const size_t CG = cgrid.size();
        const size_t nSecRows = linear ? 0 : types[0].size() + types[1].size();
        size_t nAbove = 0;
        for (double f : cgrid) nAbove += f > fHi * (1.0 + 1e-9) ? 1 : 0;
        const size_t nRows = rows.size() + 2 * CG + 2 * (K >= 3 ? K - 2 : 0) + nSecRows + 2 * nAbove;
        ev.r.assign(nRows, 0.0);
        if (wantJ) ev.J.assign(nRows * static_cast<size_t>(np), 0.0);
        ev.dataMs = 0.0;
        ev.togetherMs = 0.0;
        ev.togetherW = 0.0;
        size_t ri = 0;
        for (size_t i = 0; i < rows.size(); ++i, ++ri) {
            const Row& rw = rows[i];
            const double e = rw.L - T[static_cast<size_t>(rw.k)] - ev.g[rw.s];
            const double sq = std::sqrt(rw.w);
            ev.r[ri] = sq * e;
            ev.dataMs += rw.w * e * e;
            if (rw.s == 0) { ev.togetherMs += rw.w * e * e; ev.togetherW += rw.w; }
            if (wantJ)
                for (int p = 0; p < np; ++p)
                    ev.J[ri * np + p] = sq * (dL[i * np + p] - sd[static_cast<size_t>(rw.s) * np + p]);
        }
        const double sb = std::sqrt(kBassBoostWeight);
        for (int c = 0; c < 2; ++c) {
            const int o = offset(c);
            for (size_t i = 0; i < CG; ++i, ++ri) {
                const double lim = cgrid[i] < guardHz ? kBassSubsonicTolDb * 0.5 : maxBoostDb - 0.05;
                const double ex = dbC[c][i] - lim;
                if (ex <= 0.0) continue;
                ev.r[ri] = sb * ex;
                if (wantJ)
                    for (int p = 0; p < npc[c]; ++p) ev.J[ri * np + o + p] = sb * dDbC[c][static_cast<size_t>(p) * CG + i];
            }
        }
        const double sg = std::sqrt(kBassSmoothWeight);
        for (int c = 0; c < 2; ++c) {
            const int o = offset(c);
            for (size_t k = 1; k + 1 < K; ++k, ++ri) {
                ev.r[ri] = sg * (dbGrid[c][k + 1] - 2.0 * dbGrid[c][k] + dbGrid[c][k - 1]);
                if (wantJ)
                    for (int p = 0; p < npc[c]; ++p) {
                        const double* d = &dDbGrid[c][static_cast<size_t>(p) * K];
                        ev.J[ri * np + o + p] = sg * (d[k + 1] - 2.0 * d[k] + d[k - 1]);
                    }
            }
        }
        // A sáv fölött (fHi .. 2·fHi) a szűrő ne térjen el 0 dB-től: ott a szobakorrekció másik része dolgozik
        const double sa = std::sqrt(kBassAboveWeight);
        for (int c = 0; c < 2; ++c) {
            const int o = offset(c);
            for (size_t i = 0; i < CG; ++i) {
                if (!(cgrid[i] > fHi * (1.0 + 1e-9))) continue;
                ev.r[ri] = sa * dbC[c][i];
                if (wantJ)
                    for (int p = 0; p < npc[c]; ++p) ev.J[ri * np + o + p] = sa * dDbC[c][static_cast<size_t>(p) * CG + i];
                ++ri;
            }
        }
        // Minimálfázisnál a motor IIR-jének pontos tartománya (bassIirPrecise): ln(K·fs·Q^0,4) − ln f ≤ 0
        if (!linear) {
            const double sp = std::sqrt(kBassIirSafeWeight);
            for (int c = 0; c < 2; ++c) {
                secs(th, c, ss);
                const int o = offset(c);
                for (size_t i = 0; i + 1 < ss.size(); ++i, ++ri) {
                    const double v = std::log(kBassIirSafeK * fsDesign) + kBassIirSafeExp * std::log(ss[i].q) - std::log(ss[i].f);
                    if (v <= 0.0) continue;
                    ev.r[ri] = sp * v;
                    if (wantJ) {
                        ev.J[ri * np + o + 1 + 3 * i] = -sp * ss[i].dLnF;
                        ev.J[ri * np + o + 3 + 3 * i] = sp * kBassIirSafeExp * ss[i].dLnQ;
                    }
                }
            }
        }
        ev.cost = 0.0;
        for (double v : ev.r) ev.cost += v * v;
    }
};

/** Cholesky-megoldás (A szimmetrikus, pozitív definit); false: nem az. */
inline bool cholSolve(std::vector<double>& A, std::vector<double>& b, int n) {
    for (int j = 0; j < n; ++j) {
        double d = A[static_cast<size_t>(j) * n + j];
        for (int k = 0; k < j; ++k) d -= A[static_cast<size_t>(j) * n + k] * A[static_cast<size_t>(j) * n + k];
        if (!(d > 0.0) || !std::isfinite(d)) return false;
        d = std::sqrt(d);
        A[static_cast<size_t>(j) * n + j] = d;
        for (int i = j + 1; i < n; ++i) {
            double v = A[static_cast<size_t>(i) * n + j];
            for (int k = 0; k < j; ++k) v -= A[static_cast<size_t>(i) * n + k] * A[static_cast<size_t>(j) * n + k];
            A[static_cast<size_t>(i) * n + j] = v / d;
        }
    }
    for (int i = 0; i < n; ++i) {
        double v = b[static_cast<size_t>(i)];
        for (int k = 0; k < i; ++k) v -= A[static_cast<size_t>(i) * n + k] * b[static_cast<size_t>(k)];
        b[static_cast<size_t>(i)] = v / A[static_cast<size_t>(i) * n + i];
    }
    for (int i = n - 1; i >= 0; --i) {
        double v = b[static_cast<size_t>(i)];
        for (int k = i + 1; k < n; ++k) v -= A[static_cast<size_t>(k) * n + i] * b[static_cast<size_t>(k)];
        b[static_cast<size_t>(i)] = v / A[static_cast<size_t>(i) * n + i];
    }
    return true;
}

/**
 * Levenberg–Marquardt a szabad paramétereken (free[p] != 0). Megáll, ha a relatív javulás 1e-4 alatt van, vagy
 * maxIter lépés után. Visszaadja a végső költséget; iters-be az elfogadott lépések számát adja hozzá.
 */
inline double runLm(const Model& md, std::vector<double>& th, const std::vector<char>& free, int maxIter, int& iters) {
    const int np = md.nParams();
    std::vector<int> fi;
    for (int p = 0; p < np; ++p)
        if (free[static_cast<size_t>(p)]) fi.push_back(p);
    const int nf = static_cast<int>(fi.size());
    Model::Eval ev;
    md.evaluate(th, true, ev);
    if (nf == 0) return ev.cost;
    double lambda = 1e-3;
    std::vector<double> A, g, step, cand;
    Model::Eval ev2;
    for (int it = 0; it < maxIter; ++it) {
        const size_t R = ev.r.size();
        A.assign(static_cast<size_t>(nf) * nf, 0.0);
        g.assign(static_cast<size_t>(nf), 0.0);
        for (size_t r = 0; r < R; ++r) {
            const double* row = &ev.J[r * static_cast<size_t>(np)];
            const double rv = ev.r[r];
            for (int a = 0; a < nf; ++a) {
                const double ja = row[fi[static_cast<size_t>(a)]];
                if (ja == 0.0) continue;
                g[static_cast<size_t>(a)] += ja * rv;
                double* Aa = &A[static_cast<size_t>(a) * nf];
                for (int b = 0; b <= a; ++b) Aa[b] += ja * row[fi[static_cast<size_t>(b)]];
            }
        }
        for (int a = 0; a < nf; ++a)
            for (int b = 0; b < a; ++b) A[static_cast<size_t>(b) * nf + a] = A[static_cast<size_t>(a) * nf + b];
        bool improved = false;
        while (lambda < 1e10) {
            std::vector<double> Al = A;
            for (int a = 0; a < nf; ++a) {
                const double d = A[static_cast<size_t>(a) * nf + a];
                Al[static_cast<size_t>(a) * nf + a] = d + lambda * std::max(d, 1e-9) + 1e-12;
            }
            step = g;
            if (!cholSolve(Al, step, nf)) { lambda *= 4.0; continue; }
            cand = th;
            for (int a = 0; a < nf; ++a) {
                double d = -step[static_cast<size_t>(a)];
                d = std::clamp(d, -2.0, 2.0);   // a tanh-tartományban egy lépés legfeljebb ennyi
                cand[static_cast<size_t>(fi[static_cast<size_t>(a)])] += d;
            }
            md.evaluate(cand, true, ev2);
            if (std::isfinite(ev2.cost) && ev2.cost < ev.cost) {
                const double rel = (ev.cost - ev2.cost) / std::max(ev.cost, 1e-30);
                th = cand;
                std::swap(ev, ev2);
                lambda = std::max(lambda / 3.0, 1e-9);
                improved = true;
                ++iters;
                if (rel < 1e-4) return ev.cost;
                break;
            }
            lambda *= 4.0;
        }
        if (!improved) break;
    }
    return ev.cost;
}

} // namespace bass_joint_detail

namespace bass_joint_detail {

/** Az LR4 aluláteresztő és a másodrendű mindenáteresztő (mono_bass.hpp Biquad, RBJ Butterworth) átvitele. */
inline void monoFilters(double fc, double sr, double f, std::complex<double>& lp4, std::complex<double>& ap) {
    const double w0 = 2.0 * kPi * fc / sr;
    const double cw = std::cos(w0);
    const double al = std::sin(w0) / (2.0 * 0.70710678118654752440);
    const double a0 = 1.0 + al;
    const double a1 = -2.0 * cw / a0, a2 = (1.0 - al) / a0;
    const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * f / sr), z2 = z1 * z1;
    const std::complex<double> den = 1.0 + a1 * z1 + a2 * z2;
    const double lb0 = (1.0 - cw) / (2.0 * a0), lb1 = (1.0 - cw) / a0;
    const std::complex<double> lp = (lb0 + lb1 * z1 + lb0 * z2) / den;
    lp4 = lp * lp;
    ap = (a2 + a1 * z1 + 1.0 * z2) / den;   // b0 = (1 − α)/a0 = a2, b1 = a1, b2 = 1
}

struct Plan {
    std::vector<int> types[2];
    std::vector<double> th;
    double qMax = 10.0;
};

} // namespace bass_joint_detail

/**
 * A fő függvény. points: a pontok BassPair-jei (azonos rácson); targetDb: a cél a BassPair rácsán (üres: 0 dB).
 */
inline BassJointResult optimizeBassJoint(const std::vector<BassPair>& points, const std::vector<double>& targetDb,
                                         const BassJointConfig& cfg) {
    using namespace bass_joint_detail;
    using C = std::complex<double>;
    BassJointResult res;
    if (points.empty()) { res.error = "NO_POINTS"; return res; }
    if (points.size() < 2) { res.error = "TOO_FEW_POINTS"; return res; }
    for (const auto& p : points) {
        if (!p.ok || p.freq.empty() || p.hL.size() != p.freq.size() || p.hR.size() != p.freq.size()) {
            res.error = "BAD_POINT";
            return res;
        }
        for (size_t i = 0; i < p.freq.size(); ++i)
            if (!std::isfinite(p.hL[i].real()) || !std::isfinite(p.hL[i].imag()) || !std::isfinite(p.hR[i].real()) ||
                !std::isfinite(p.hR[i].imag()) || !(p.freq[i] > 0.0)) {
                res.error = "BAD_POINT";
                return res;
            }
    }
    const std::vector<double>& grid = points[0].freq;
    for (const auto& p : points) {
        if (p.freq.size() != grid.size()) { res.error = "GRID_MISMATCH"; return res; }
        for (size_t i = 0; i < grid.size(); ++i)
            if (std::fabs(p.freq[i] - grid[i]) > 1e-9 * grid[i]) { res.error = "GRID_MISMATCH"; return res; }
    }
    const int M = static_cast<int>(points.size());
    const double sr = cfg.sampleRate;
    if (!(sr >= 8000.0 && sr <= 768000.0) || !(cfg.fLo >= 10.0) || !(cfg.fHi > cfg.fLo * 1.5) || cfg.fHi > 0.45 * sr ||
        !(cfg.maxBoostDb >= 0.0 && cfg.maxBoostDb <= 9.0) || cfg.maxSections < 1 || cfg.maxSections > 30 ||
        !(cfg.qMax >= kBassQMin && cfg.qMax <= 10.0) || !(cfg.subsonicHz >= 0.0 && cfg.subsonicHz < cfg.fHi) ||
        cfg.decramp < 1 || cfg.decramp > 8 || cfg.kernelRank < 0 || cfg.kernelRank > 16 || cfg.starts < 1 ||
        cfg.starts > 64 || cfg.maxIter < 1 || cfg.centerPoint < 0 || cfg.centerPoint >= M ||
        (!cfg.pointWeights.empty() && cfg.pointWeights.size() != points.size()) ||
        !(cfg.mono.amount >= 0.0 && cfg.mono.amount <= 1.0) || !(cfg.mono.freqHz >= 40.0 && cfg.mono.freqHz <= 250.0) ||
        (cfg.fLo < 20.0 && !(cfg.subsonicHz > 0.0 && cfg.subsonicHz <= cfg.fLo))) {
        res.error = "BAD_PARAMS";
        return res;
    }
    for (double w : cfg.pointWeights)
        if (!(w >= 0.0) || !std::isfinite(w)) { res.error = "BAD_PARAMS"; return res; }
    if (!targetDb.empty() && targetDb.size() != grid.size()) { res.error = "BAD_TARGET"; return res; }
    for (double t : targetDb)
        if (!std::isfinite(t)) { res.error = "BAD_TARGET"; return res; }

    // ---- a modell váza
    Model base;
    base.M = M;
    base.grid = grid;
    base.fLo = cfg.fLo;
    base.fHi = cfg.fHi;
    base.maxBoostDb = cfg.maxBoostDb;
    base.fsDesign = sr * cfg.decramp;
    base.levelShelfHz = kBassLevelShelfFactor * cfg.fHi;
    base.guardHz = std::max(cfg.subsonicHz, cfg.fLo);
    base.qMax = cfg.qMax;
    for (size_t i = 0; i < grid.size(); ++i)
        if (grid[i] >= cfg.fLo * (1.0 - 1e-9) && grid[i] <= cfg.fHi * (1.0 + 1e-9)) base.band.push_back(static_cast<int>(i));
    if (base.band.size() < 8) { res.error = "BAD_PARAMS"; return res; }
    const size_t K = base.band.size();
    // 1/6 oktávos simítás: háromszög súly, ±1/12 oktáv (mint a smoothSpectrum)
    base.needPos.assign(grid.size(), -1);
    base.smooth.resize(K);
    const double maxDist = 1.0 / 12.0;
    for (size_t k = 0; k < K; ++k) {
        const double f0 = grid[static_cast<size_t>(base.band[k])];
        double sum = 0.0;
        for (size_t j = 0; j < grid.size(); ++j) {
            const double d = std::fabs(std::log2(grid[j] / f0));
            if (d > maxDist) continue;
            const double w = std::max(0.0, 1.0 - d / maxDist);
            if (!(w > 0.0)) continue;
            base.smooth[k].push_back({ static_cast<int>(j), w });
            sum += w;
            base.needPos[j] = 0;
        }
        for (auto& e : base.smooth[k]) e.second /= sum;
    }
    for (size_t j = 0; j < grid.size(); ++j)
        if (base.needPos[j] == 0) {
            base.needPos[j] = static_cast<int>(base.need.size());
            base.need.push_back(static_cast<int>(j));
        }
    // a cél a sávrácson
    for (size_t k = 0; k < K; ++k) {
        const size_t j = static_cast<size_t>(base.band[k]);
        base.T.push_back(targetDb.empty() ? 0.0 : targetDb[j]);
        res.freq.push_back(grid[j]);
    }
    res.targetDb = base.T;
    // a korlátok sűrű rácsa: 1/48 oktáv, 10 Hz (vagy a sáv alja) .. 2·fHi
    {
        const double lo = std::min(10.0, cfg.fLo), hi = std::min(2.0 * cfg.fHi, 0.45 * sr);
        for (double f = lo; f <= hi * (1.0 + 1e-9); f *= std::pow(2.0, 1.0 / 48.0)) base.cgrid.push_back(f);
    }
    // G = H · B (a mono-keverés a motor beállításával)
    const size_t NP = base.need.size();
    base.G.assign(3 * static_cast<size_t>(M) * 2 * NP, C(0.0, 0.0));
    const bool mixOn = cfg.mono.on && cfg.mono.amount > 0.0;
    for (size_t q = 0; q < NP; ++q) {
        const double f = grid[static_cast<size_t>(base.need[q])];
        C lp4(0.0, 0.0), ap(1.0, 0.0);
        if (mixOn) {
            monoFilters(cfg.mono.freqHz, sr, f, lp4, ap);
            if (cfg.mono.fir) { lp4 = C(std::abs(lp4), 0.0); ap = C(1.0, 0.0); }
        }
        const double a = mixOn ? cfg.mono.amount : 0.0;
        // B[s][c]: s = 0 együtt, 1 csak bal, 2 csak jobb
        const C B[3][2] = { { ap, ap }, { ap - 0.5 * a * lp4, 0.5 * a * lp4 }, { 0.5 * a * lp4, ap - 0.5 * a * lp4 } };
        for (int s = 0; s < 3; ++s)
            for (int m = 0; m < M; ++m) {
                const auto& pt = points[static_cast<size_t>(m)];
                const size_t j = static_cast<size_t>(base.need[q]);
                base.G[base.idxG(s, m, 0, static_cast<int>(q))] = pt.hL[j] * B[s][0];
                base.G[base.idxG(s, m, 1, static_cast<int>(q))] = pt.hR[j] * B[s][1];
            }
    }
    // súlyok: pontsúly, völgymaszk (a szűrő nélküli saját görbéből), helyzetsúly; normálva
    std::vector<double> wPt(static_cast<size_t>(M), 1.0);
    if (!cfg.pointWeights.empty()) wPt = cfg.pointWeights;
    else wPt[static_cast<size_t>(cfg.centerPoint)] = 2.0;
    base.W.assign(3 * static_cast<size_t>(M) * K, 0.0);
    {
        // a szűrő nélküli simított szintek
        Model probe = base;
        probe.W.assign(probe.W.size(), 1.0);
        std::vector<double> th0(2, 0.0);   // nincs szakasz, szint 0
        th0[0] = unmapU(0.0, probe.levelBounds());
        th0[1] = unmapU(0.0, probe.levelBounds());
        Model::Eval ev;
        std::vector<double> L0;
        probe.evaluate(th0, false, ev, &L0);
        const bool mixFull = mixOn && cfg.mono.amount >= 0.999 && cfg.mono.freqHz >= 80.0;
        for (int s = 0; s < 3; ++s)
            for (int m = 0; m < M; ++m) {
                std::vector<FreqPoint> fp(K);
                for (size_t k = 0; k < K; ++k)
                    fp[k] = { static_cast<float>(res.freq[k]), static_cast<float>(L0[base.idxW(s, m, static_cast<int>(k))]), 0.0f };
                const std::vector<FreqPoint> oct = smoothSpectrum(fp, 1);
                for (size_t k = 0; k < K; ++k) {
                    double v = (fp[k].magDb <= oct[k].magDb - kBassValleyDepthDb) ? kBassValleyWeight : 1.0;
                    if (s > 0 && mixFull && res.freq[k] < cfg.mono.freqHz) v = 0.0;
                    base.W[base.idxW(s, m, static_cast<int>(k))] = base.alpha[s] * wPt[static_cast<size_t>(m)] * v;
                }
            }
        double z = 0.0;
        for (double w : base.W) z += w;
        if (!(z > 0.0)) { res.error = "BAD_PARAMS"; return res; }
        for (double& w : base.W) w /= z;
    }

    // ---- egy modell (min. / lin. fázis) teljes futása
    auto runModel = [&](bool linear) -> BassModelResult {
        BassModelResult out;
        out.mode = linear ? BassPlayMode::LinearPhase : BassPlayMode::MinPhase;
        Model md = base;
        md.linear = linear;
        if (linear) {
            const int rank = cfg.kernelRank > 0 ? cfg.kernelRank : bassFirRankFor(sr);
            md.kernel.build(sr, rank, cfg.fHi * 1.2);
            md.fsDesign = sr;   // FFT-módban nincs túlmintavételezés
            md.binF.clear();
            for (int b = 0; b < md.kernel.bins(); ++b) md.binF.push_back(b * md.kernel.binHz());
            md.kc.resize(NP);
            for (size_t q = 0; q < NP; ++q) md.kernel.coeffs(grid[static_cast<size_t>(md.need[q])], md.kc[q]);
        }
        int iters = 0;
        auto emptyPlan = [&](Model& m) {
            m.types[0].clear();
            m.types[1].clear();
            std::vector<double> th(2, 0.0);
            th[0] = th[1] = unmapU(0.0, m.levelBounds());
            return th;
        };
        auto insertSection = [&](Model& m, std::vector<double>& th, int c, int type, double f, double db, double q) {
            const int o = m.offset(c) + 1 + 3 * static_cast<int>(m.types[c].size());
            m.types[c].push_back(type);
            const double u[3] = { unmapU(std::log(f), m.fBounds()), unmapU(db, m.gBounds()), unmapU(std::log(q), m.qBounds(type)) };
            th.insert(th.begin() + o, u, u + 3);
            return o;
        };
        auto removeSection = [&](Model& m, std::vector<double>& th, int c, size_t i) {
            const int o = m.offset(c) + 1 + 3 * static_cast<int>(i);
            th.erase(th.begin() + o, th.begin() + o + 3);
            m.types[c].erase(m.types[c].begin() + static_cast<long>(i));
        };
        auto allFree = [&](const Model& m) { return std::vector<char>(static_cast<size_t>(m.nParams()), 1); };

        // Mohó kezdőpont + LM + többes indítás + elhagyás + korlátok egy adott (szakaszszám, Q-határ) mellett
        auto solve = [&](Model& m, int maxSec) -> std::vector<double> {
            std::vector<double> th = emptyPlan(m);
            runLm(m, th, allFree(m), cfg.maxIter, iters);   // csak a szintek
            Model::Eval ev;
            m.evaluate(th, false, ev);
            std::vector<char> masked(K, 0);
            int rejects = 0, accepted = 0;
            const int secCap = std::max(0, maxSec - 1);   // a szintpolc is egy sáv
            for (int attempt = 0; attempt < 3 * 30 && rejects < 4; ++attempt) {
                if (static_cast<int>(m.types[0].size()) >= secCap && static_cast<int>(m.types[1].size()) >= secCap) break;
                // a súlyozott hiba frekvenciánként
                std::vector<double> L;
                m.evaluate(th, false, ev, &L);
                std::vector<double> E(K, 0.0), WK(K, 0.0);
                for (int s = 0; s < 3; ++s)
                    for (int mm = 0; mm < M; ++mm)
                        for (size_t k = 0; k < K; ++k) {
                            const double w = m.W[m.idxW(s, mm, static_cast<int>(k))];
                            if (!(w > 0.0)) continue;
                            E[k] += w * (L[m.idxW(s, mm, static_cast<int>(k))] - m.T[k] - ev.g[s]);
                            WK[k] += w;
                        }
                int kb = -1;
                double best = 0.0;
                for (size_t k = 0; k < K; ++k) {
                    if (masked[k] || !(WK[k] > 0.0)) continue;
                    E[k] /= WK[k];
                    if (std::fabs(E[k]) > best) { best = std::fabs(E[k]); kb = static_cast<int>(k); }
                }
                if (kb < 0 || best < 0.25) break;
                const double fk = res.freq[static_cast<size_t>(kb)];
                // félérték-szélesség → kezdő Q (a szokásos Q-ból a motor Q-jára: Q ≈ (2√2·Q_rbj − 1) / 2)
                const double half = 0.5 * E[static_cast<size_t>(kb)];
                size_t lo = static_cast<size_t>(kb), hi = static_cast<size_t>(kb);
                while (lo > 0 && (half > 0 ? E[lo - 1] > half : E[lo - 1] < half)) --lo;
                while (hi + 1 < K && (half > 0 ? E[hi + 1] > half : E[hi + 1] < half)) ++hi;
                const double bw = std::max(1.0 / 24.0, std::log2(res.freq[hi] / res.freq[lo]));
                const double qr = std::sqrt(std::pow(2.0, bw)) / (std::pow(2.0, bw) - 1.0);
                const double q0 = std::clamp((2.0 * std::sqrt(2.0) * qr - 1.0) / 2.0, kBassQMin, m.qMax);
                const bool shelf = lo == 0 && kb <= static_cast<int>(K / 6);
                const int type = shelf ? 5 : 1;
                const double fSec = shelf ? std::max(res.freq[hi], cfg.fLo * 1.2) : fk;
                // a csatorna: amelyiknél a hiba gradiense nagyobb (0 dB-es próbaszakasz erősítése szerint)
                double gradAbs[2] = { -1.0, -1.0 }, grad[2] = { 0.0, 0.0 };
                for (int c = 0; c < 2; ++c) {
                    if (static_cast<int>(m.types[c].size()) >= secCap) continue;
                    Model mt = m;
                    std::vector<double> tt = th;
                    const int o = insertSection(mt, tt, c, type, fSec, 0.0, shelf ? 0.7 : q0);
                    Model::Eval e2;
                    mt.evaluate(tt, true, e2);
                    const int np = mt.nParams();
                    double gsum = 0.0;
                    for (size_t r = 0; r < e2.r.size(); ++r) gsum += e2.r[r] * e2.J[r * np + o + 1];
                    grad[c] = gsum;
                    gradAbs[c] = std::fabs(gsum);
                }
                const int c = gradAbs[1] > gradAbs[0] ? 1 : 0;
                if (gradAbs[c] < 0.0 || grad[c] == 0.0) { masked[static_cast<size_t>(kb)] = 1; ++rejects; continue; }
                // a kezdő erősítés: a gradiens ellen, a hiba nagyságáig
                const double g0 = std::clamp(-(grad[c] > 0 ? 1.0 : -1.0) * std::min(best, 6.0), kBassGainMinDb * 0.9,
                                             std::max(0.1, std::min(kBassGainMaxDb, cfg.maxBoostDb) * 0.9));
                Model mt = m;
                std::vector<double> tt = th;
                const int o = insertSection(mt, tt, c, type, fSec, g0, shelf ? 0.7 : q0);
                std::vector<char> fr(static_cast<size_t>(mt.nParams()), 0);
                fr[static_cast<size_t>(o)] = fr[static_cast<size_t>(o + 1)] = fr[static_cast<size_t>(o + 2)] = 1;
                const double before = ev.cost;
                const double after = runLm(mt, tt, fr, 40, iters);
                if (std::sqrt(before) - std::sqrt(after) >= kBassAddMinRmsDb) {
                    m = mt;
                    th = tt;
                    rejects = 0;
                    if (++accepted % 3 == 0) runLm(m, th, allFree(m), cfg.maxIter, iters);
                    m.evaluate(th, false, ev);
                } else {
                    // ±1/6 oktáv lemaszkolva
                    for (size_t k = 0; k < K; ++k)
                        if (std::fabs(std::log2(res.freq[k] / fk)) <= 1.0 / 6.0) masked[k] = 1;
                    ++rejects;
                }
            }
            runLm(m, th, allFree(m), cfg.maxIter, iters);
            // többes indítás: a mohó megoldás + zavart változatai (±1/6 oktáv, ±2 dB, Q × 0,7..1,4)
            Model::Eval eb;
            m.evaluate(th, false, eb);
            std::vector<double> bestTh = th;
            double bestCost = eb.cost;
            Rng rng(cfg.seed);
            for (int st = 1; st < cfg.starts; ++st) {
                std::vector<double> tp = th;
                for (int c = 0; c < 2; ++c) {
                    std::vector<Sec> ss;
                    m.secs(th, c, ss);
                    const int o = m.offset(c);
                    for (size_t i = 0; i + 1 < ss.size(); ++i) {
                        const double f = ss[i].f * std::pow(2.0, rng.uniform(-1.0 / 6.0, 1.0 / 6.0));
                        const double g = ss[i].db + rng.uniform(-2.0, 2.0);
                        const double q = ss[i].q * std::exp(rng.uniform(std::log(0.7), std::log(1.4)));
                        const Bounds fb = m.fBounds(), gb = m.gBounds(), qb = m.qBounds(ss[i].type);
                        double* u = &tp[static_cast<size_t>(o) + 1 + 3 * i];
                        u[0] = unmapU(std::clamp(std::log(f), fb.lo, fb.hi), fb);
                        u[1] = unmapU(std::clamp(g, gb.lo, gb.hi), gb);
                        u[2] = unmapU(std::clamp(std::log(q), qb.lo, qb.hi), qb);
                    }
                }
                const double cst = runLm(m, tp, allFree(m), cfg.maxIter, iters);
                if (cst < bestCost) { bestCost = cst; bestTh = tp; }
            }
            th = bestTh;
            // a kis szakaszok elhagyása (Occam), utána újra LM
            bool pruned = false;
            for (int c = 0; c < 2; ++c) {
                std::vector<Sec> ss;
                m.secs(th, c, ss);
                for (size_t i = ss.size() - 1; i-- > 0;)
                    if (std::fabs(ss[i].db) < kBassPruneDb) { removeSection(m, th, c, i); pruned = true; }
            }
            if (pruned) runLm(m, th, allFree(m), cfg.maxIter, iters);
            return th;
        };

        // A korlátok kikényszerítése: ha az eredő emelés (vagy a mélyvágás alatti emelés) túllépi a határt, a pozitív
        // erősítéseket közös szorzóval csökkentjük (felezéses keresés).
        auto enforce = [&](const Model& m, std::vector<double>& th) {
            // a motor IIR-jének pontos tartománya (minimálfázis): ha kell, kisebb Q, végső esetben magasabb frekvencia
            if (!m.linear)
                for (int c = 0; c < 2; ++c) {
                    std::vector<Sec> ss;
                    m.secs(th, c, ss);
                    const int o = m.offset(c);
                    for (size_t i = 0; i + 1 < ss.size(); ++i) {
                        if (bassIirPrecise(ss[i].f, ss[i].q, m.fsDesign)) continue;
                        double f = ss[i].f;
                        double q = std::pow(f / m.fsDesign / kBassIirSafeK, 1.0 / kBassIirSafeExp) * (1.0 - 1e-5);
                        if (q < kBassQMin) {
                            q = kBassQMin;
                            f = kBassIirSafeK * std::pow(q, kBassIirSafeExp) * m.fsDesign * (1.0 + 1e-5);
                        }
                        const Bounds fb = m.fBounds(), qb = m.qBounds(ss[i].type);
                        th[static_cast<size_t>(o) + 1 + 3 * i] = unmapU(std::clamp(std::log(f), fb.lo, fb.hi), fb);
                        th[static_cast<size_t>(o) + 3 + 3 * i] = unmapU(std::clamp(std::log(q), qb.lo, qb.hi), qb);
                    }
                }
            auto worst = [&](const std::vector<double>& t) {
                double over = -1e9;
                for (int c = 0; c < 2; ++c) {
                    std::vector<Sec> ss;
                    m.secs(t, c, ss);
                    for (double f : m.cgrid) {
                        const double db = kDbPerNeper * m.lnF(ss, f, nullptr).real();
                        const double lim = f < m.guardHz ? kBassSubsonicTolDb : m.maxBoostDb;
                        over = std::max(over, db - lim);
                    }
                }
                return over;
            };
            if (worst(th) <= 0.0) return;
            auto scaled = [&](double sc) {
                std::vector<double> t = th;
                for (int c = 0; c < 2; ++c) {
                    std::vector<Sec> ss;
                    m.secs(th, c, ss);
                    const int o = m.offset(c);
                    for (size_t i = 0; i + 1 < ss.size(); ++i)
                        if (ss[i].db > 0.0) t[static_cast<size_t>(o) + 2 + 3 * i] = unmapU(ss[i].db * sc, m.gBounds());
                    const double lv = ss.back().db;
                    if (lv > 0.0) t[static_cast<size_t>(o)] = unmapU(lv * sc, m.levelBounds());
                }
                return t;
            };
            double lo = 0.0, hi = 1.0;
            for (int it = 0; it < 30; ++it) {
                const double mid = 0.5 * (lo + hi);
                if (worst(scaled(mid)) <= 0.0) lo = mid;
                else hi = mid;
            }
            th = scaled(lo);
        };

        // Egy pont saját RMS-e (a saját szinteltolásával, a völgymaszkkal) az „együtt” helyzetben.
        auto pointRms = [&](const std::vector<double>& L, int mm) {
            double sw = 0.0, se = 0.0;
            for (size_t k = 0; k < K; ++k) {
                const double w = base.W[base.idxW(0, mm, static_cast<int>(k))] > 0.0 ? (base.W[base.idxW(0, mm, static_cast<int>(k))]) : 0.0;
                sw += w;
                se += w * (L[base.idxW(0, mm, static_cast<int>(k))] - base.T[k]);
            }
            if (!(sw > 0.0)) return 0.0;
            const double g = se / sw;
            double ss = 0.0;
            for (size_t k = 0; k < K; ++k) {
                const double w = base.W[base.idxW(0, mm, static_cast<int>(k))];
                const double e = L[base.idxW(0, mm, static_cast<int>(k))] - base.T[k] - g;
                ss += w * e * e;
            }
            return std::sqrt(ss / sw);
        };

        Model m = md;
        int maxSec = cfg.maxSections;
        std::vector<double> th;
        for (int round = 0;; ++round) {
            m = md;
            th = solve(m, maxSec);
            enforce(m, th);
            out.looRestarts = round;
            out.qMaxUsed = m.qMax;
            if (!cfg.leaveOneOut) break;
            // kihagyásos ellenőrzés: minden pont egyszer kimarad, a többin (a mostani megoldásból indulva) LM
            std::vector<double> L0;
            {
                Model mm0 = m;
                std::vector<double> t0 = emptyPlan(mm0);
                Model::Eval e0;
                mm0.evaluate(t0, false, e0, &L0);
            }
            out.looBeforeDb.assign(static_cast<size_t>(M), 0.0);
            out.looAfterDb.assign(static_cast<size_t>(M), 0.0);
            double sumChange = 0.0, worstChange = -1e9;
            for (int h = 0; h < M; ++h) {
                Model ml = m;
                double z = 0.0;
                for (int s = 0; s < 3; ++s)
                    for (size_t k = 0; k < K; ++k) ml.W[ml.idxW(s, h, static_cast<int>(k))] = 0.0;
                for (double w : ml.W) z += w;
                if (!(z > 0.0)) continue;
                for (double& w : ml.W) w /= z;
                std::vector<double> tl = th;
                runLm(ml, tl, allFree(ml), 60, iters);
                enforce(ml, tl);
                Model::Eval el;
                std::vector<double> L1;
                m.evaluate(tl, false, el, &L1);
                out.looBeforeDb[static_cast<size_t>(h)] = pointRms(L0, h);
                out.looAfterDb[static_cast<size_t>(h)] = pointRms(L1, h);
                const double ch = out.looAfterDb[static_cast<size_t>(h)] - out.looBeforeDb[static_cast<size_t>(h)];
                sumChange += ch;
                worstChange = std::max(worstChange, ch);
            }
            out.looMeanChangeDb = sumChange / M;
            out.looWorstChangeDb = worstChange;
            out.looPassed = out.looMeanChangeDb <= 0.0 && out.looWorstChangeDb <= kBassLooMaxWorseDb;
            if (out.looPassed || round >= 2) break;
            // szigorítás: kevesebb szakasz, kisebb Q-határ, újraindítás
            const int used = static_cast<int>(std::max(m.types[0].size(), m.types[1].size())) + 1;
            maxSec = std::max(2, static_cast<int>(std::lround(0.6 * used)));
            md.qMax = std::max(1.0, md.qMax * 0.7);
        }

        // ---- eredmény: a sávok float-ra kerekítve, és minden előrejelzés ezekből (ami a láncba kerül, azt számoljuk)
        for (int c = 0; c < 2; ++c) {
            std::vector<Sec> ss;
            m.secs(th, c, ss);
            auto& ch = out.ch[c];
            for (size_t i = 0; i + 1 < ss.size(); ++i)
                ch.bands.push_back({ ss[i].type, static_cast<float>(ss[i].f), static_cast<float>(ss[i].db), static_cast<float>(ss[i].q) });
            ch.levelDb = static_cast<float>(ss.back().db);
            if (std::fabs(ch.levelDb) >= 0.05)
                ch.bands.push_back({ 5, static_cast<float>(m.levelShelfHz), static_cast<float>(ch.levelDb), static_cast<float>(kBassLevelShelfQ) });
            else
                ch.levelDb = 0.0;
        }
        // a kerekített sávok θ-ja (a szintpolc külön paraméter, a többi sorrendben)
        Model mf = m;
        std::vector<double> tf = emptyPlan(mf);
        for (int c = 0; c < 2; ++c) {
            for (const auto& b : out.ch[c].bands) {
                if (b.type == 5 && std::fabs(b.freq - static_cast<float>(m.levelShelfHz)) < 1e-3f &&
                    std::fabs(b.q - static_cast<float>(kBassLevelShelfQ)) < 1e-6f)
                    continue;
                insertSection(mf, tf, c, b.type, b.freq, b.gainDb, b.q);
            }
            tf[static_cast<size_t>(mf.offset(c))] = unmapU(out.ch[c].levelDb, mf.levelBounds());
        }
        // A végső kiértékelés a kerekített sávokból visszaszámolt θ-val megy. A határon (pl. Q = qMax) a leképezés
        // legfeljebb 1e-6-os relatív eltéréssel invertálható; ez a görbéken elhanyagolható.
        Model::Eval ef, e0;
        std::vector<double> Lf, L0;
        mf.evaluate(tf, false, ef, &Lf);
        {
            Model m0 = md;
            std::vector<double> t0 = emptyPlan(m0);
            m0.evaluate(t0, false, e0, &L0);
        }
        out.cost = ef.cost;
        out.rmsDb = std::sqrt(std::max(0.0, ef.dataMs));
        out.rmsBeforeDb = std::sqrt(std::max(0.0, e0.dataMs));
        out.rmsTogetherAfterDb = ef.togetherW > 0.0 ? std::sqrt(ef.togetherMs / ef.togetherW) : 0.0;
        out.rmsTogetherBeforeDb = e0.togetherW > 0.0 ? std::sqrt(e0.togetherMs / e0.togetherW) : 0.0;
        out.beforeDb.assign(static_cast<size_t>(M), std::vector<double>(K, 0.0));
        out.afterDb.assign(static_cast<size_t>(M), std::vector<double>(K, 0.0));
        for (int mm = 0; mm < M; ++mm)
            for (size_t k = 0; k < K; ++k) {
                out.beforeDb[static_cast<size_t>(mm)][k] = L0[base.idxW(0, mm, static_cast<int>(k))];
                out.afterDb[static_cast<size_t>(mm)][k] = Lf[base.idxW(0, mm, static_cast<int>(k))];
            }
        // a legnagyobb emelés (sűrű rácson) és az előerősítés
        double maxAll = 0.0;
        for (int c = 0; c < 2; ++c) {
            double mx = -1e9, ab = 0.0;
            for (double f : base.cgrid) {
                double db = 0.0;
                for (const auto& b : out.ch[c].bands) db += 20.0 * std::log10(std::abs(bassBandResponse(b, mf.fsDesign, f)));
                mx = std::max(mx, db);
                if (f > cfg.fHi * (1.0 + 1e-9)) ab = std::max(ab, std::fabs(db));
            }
            out.ch[c].maxBoostDb = mx;
            out.ch[c].aboveBandMaxDb = ab;
            maxAll = std::max(maxAll, mx);
        }
        for (int s = 0; s < 3; ++s)
            for (int mm = 0; mm < M; ++mm)
                for (size_t k = 0; k < K; ++k) {
                    const double w = base.W[base.idxW(s, mm, static_cast<int>(k))];
                    out.scenarioWeight[s] += w;
                    if (s > 0 && mixOn && res.freq[k] < cfg.mono.freqHz) out.singleWeightBelowMix += w;
                }
        out.preampDb = maxAll > 0.0 ? -maxAll : 0.0;
        out.lmIterations = iters;
        out.ok = true;
        return out;
    };

    const bool doMin = cfg.mode != BassPlayMode::LinearPhase;
    const bool doLin = cfg.mode != BassPlayMode::MinPhase;
    if (doMin) res.minPhase = runModel(false);
    if (doLin) res.linearPhase = runModel(true);
    if (cfg.mode == BassPlayMode::Auto)
        res.chosen = res.linearPhase.rmsDb < res.minPhase.rmsDb ? BassPlayMode::LinearPhase : BassPlayMode::MinPhase;
    else
        res.chosen = cfg.mode;
    res.ok = true;
    return res;
}

} // namespace aqulify::room
