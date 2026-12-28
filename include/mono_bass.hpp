#pragma once
/**
 * @file mono_bass.hpp
 * @brief Mélyvágás és Mono-keverés: két független rész, mindkettő IIR (minimumfázis) vagy FIR (lineáris fázis) módban.
 *        A mélyvágás a láncban a Preamp után, a Bass Enhancer előtt fut (processSubsonic), a Mono modultól függetlenül,
 *        ha subsonicHz > 0. A mono-keverés a Stereo Tools után, a Crossfeed előtt (processMix), csak bekapcsolt Mono
 *        modullal.
 *
 * Mindkét rész 24 dB/oktáves:
 *   - Mélyvágás (10–60 Hz, 1 Hz-es lépés; S2, 2026-12-21): 4. rendű Butterworth felüláteresztő (két RBJ-szakasz,
 *     Q = 0,5412 és 1,3066) a bal és a jobb csatornán, a teljes jelen. A beállított frekvencián −3 dB, egy oktávval
 *     alatta kb. −24 dB. A 2026-12-21 előtt LR4 volt (fc-n −6 dB): ugyanakkora védelemhez (fc/2 alatt) a hasznos sávban
 *     kevesebbet vesz el (terv: _eszkozok/terv-s2-melyvagas-2026-12-21.md, 1. pont).
 *   - Mono-keverés (0–100 %, a határfrekvencia alatt; 40–250 Hz, alapérték 100 Hz): Linkwitz–Riley 4. rendű (két
 *     azonos Butterworth 2. rendű szakasz). Az oldalsó jel (S = (L−R)/2) mély részét veszi el, fáziskoherens
 *     (komplementer) módon; a komplementer összegzés (HP + LP = mindenáteresztő) csak LR4-gyel teljesül, ezért ez LR4 marad.
 *
 * IIR mód (késleltetés nélkül):
 *   - mélyvágás: Butterworth-4 felüláteresztő;
 *   - keverés:  M_out = AP(M),   S_out = AP(S) − a·LP(S)
 *     ahol LP az LR4 aluláteresztő, AP pedig az LR4 felül- és aluláteresztő összege (HP + LP), ami pontosan egy
 *     másodrendű, Q = 1/√2 mindenáteresztő. A középső és az oldalsó jel így ugyanazt a fázisforgatást kapja, a szintjük
 *     nem változik (100 %-on S_out = HP(S)). Ára: bekapcsolt keverésnél a teljes jel egy enyhe, mindkét csatornán
 *     azonos fázisforgatást kap a határfrekvencia körül (csoportkésleltetés a határfrekvencián 2·√2/ω, 100 Hz-en kb.
 *     4,5 ms).
 *
 * FIR mód (lineáris fázis, minden frekvencia azonos késleltetést kap):
 *   - mélyvágás: a kernel nullfázisú, amplitúdója a digitális Butterworth-4 |H(e^jω)|-ja. Frekvenciamintavételes
 *     tervezés a háttérszálon (src_fft64 valós FFT, N ≥ 4·D kettőhatvány): LP = 1 − |H| inverz FFT-je, a kernel
 *     késl − LP. A |H| nem racionális négyzet (|H| = x⁴/√(1+x⁸)), ezért az alábbi autokorrelációs út itt nem járható.
 *     A félhossz képlet: D = ceil(kSubFirHalfPerHz · sr / fc). A mért −120 dB-es farok (kétoldali L1 < 1e-6) 10–60 Hz
 *     között és 44,1–384 kHz-en D·fc/sr ≈ 5,172; az 5,25 kb. 1,5 % tartalék (a teszt minden fc-re ellenőrzi). A
 *     képlet tiszta számítás, így a jelentett késleltetés (subLatency) szerkezetileg egyezik a kernelével, és bármely
 *     szálról (a valós idejűről is) foglalás nélkül számolható.
 *   - mono-keverés: a kernel a digitális IIR amplitúdómenetéből készül: a Butterworth-szakasz impulzusválaszának autokorrelációja
 *     pontosan az |LR4 LP(e^jω)| = |BW(e^jω)|² nullfázisú megfelelője (LP_lin). A Butterworth felül- és aluláteresztő
 *     teljesítmény-komplementer (|BW_LP|² + |BW_HP|² = 1, a bilineáris transzformáció ezt megtartja), ezért
 *     késl − LP_lin amplitúdója pontosan |LR4 HP|. Az IIR/FIR váltás így csak a fázist változtatja.
 *   - a kernel hossza 2D+1, ahol D a legkisebb olyan félhossz, amelyen túl a nullfázisú válasz kétoldali L1-farka
 *     kisebb, mint 1e-6 (−120 dB). D ∝ 1/fc (48 kHz-en 20 Hz: 7388, 40 Hz: 3694 minta; a teszt kiírja).
 *   - a konvolúciót zita-convolver végzi rögzített, kettőhatvány B blokkal (kb. 1,3–1,5 ms: 44,1/48 kHz 64 … 384 kHz
 *     512), saját FIFO-val, így a késleltetés a hoszt blokkméretétől független és állandó: D + B minta.
 *   - mélyvágás: HP_lin = késl − LP_lin (LP_lin a fenti FFT-s, Butterworth-4 szerinti), egy kétcsatornás
 *     zita-példányban; a késleltetés fc-függő (lásd lent: a mélyvágás váltásai).
 *   - keverés:  M_out = késl(M),   S_out = késl(S) − a·LP_lin(S); a késleltetés a 40 Hz-es legrosszabb esetre
 *     méretezett, a határfrekvenciától független. A határ változásakor az új kernel párhuzamosan bemelegszik (a teljes
 *     kernelhossznyi ideig fut a régi mellett), utána 20 ms-os áttűnés jön; csend nincs, a késleltetés nem változik.
 *     0 % keverésnél a kimenet a bemenet pontosan D + B mintával késleltetett, bitre azonos másolata.
 *
 * A FIR-példányt (kernel + zita) a lánc háttérszála készíti (serviceWorker), a valós idejű szál zár nélkül veszi át
 * (pending), a lecserélt példányt a háttérszál szabadítja fel (retired). Amíg az új példány nincs kész, illetve az üres
 * késleltető vonal ki nem telik, a rész kimenete néma, utána 5 ms alatt felúsztat. Ha a zita-példány nem indítható vagy
 * leállt állapotba kerül (failed()), a rész IIR-re vált (subModeActive / mixModeActive = 0), amíg a beállítása nem
 * változik. Megjegyzés: a mellékelt Ardour zita-convolver blokkoló kiolvasást (_done.wait) használ, ezért puszta
 * CPU-túlterhelésből nem áll le és nem vált IIR-re (túlterheléskor a hangszál vár, ami T3-ként jelentkezik).
 *
 * Kikapcsolt résznél (a láncban nem hívjuk) és IIR módban 0 % keverésnél a kimenet bit-pontosan a bemenet. A 0 % és a
 * bekapcsolt keverés között a váltás 20 ms-os áttűnéssel megy. A mérték változása és az áttűnések simán indulnak és érkeznek
 * (param_glide.hpp). IIR-ben új határfrekvenciánál a régi és az új szűrősor együtt fut 20 ms-ig; a két sor kimenetét a középső
 * és az oldalsó ág azonos súllyal keveri, ezért a két ág közti fázis közben sem tér el.
 *
 * A mélyvágás váltásai szóló hang közben: három forrás van (nyers jel, IIR, FIR), közülük egy szól, és a be- és kikapcsolás
 * meg a módváltás 20 ms alatt úszik át a másikra. IIR-ben a frekvencia hangmagasságban egyenletesen csúszik (20 ms). FIR-ben az
 * új példány a szóló forrás mellett telik meg (a kernel teljes hosszáig, 15 Hz-en 0,7 s), és utána úszik át; addig a régi
 * beállítás szól. A FIR késleltetése frekvenciafüggő, ezért az áttűnésnél a hang a két késleltetés különbségével odébb lép.
 */
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "ee_dsp.hpp"
#include "param_block.hpp"
#include "param_glide.hpp"
#include "rt_load_stats.hpp"
#include "src_fft64.hpp"

namespace ee_analyzer {
namespace mono {

constexpr double kPi = 3.14159265358979323846;
constexpr double kButterworthQ = 0.70710678118654752440;   // 1 / sqrt(2)
constexpr double kMonoHz = 100.0;                          // a mono-keverés felső határának alapértéke
constexpr double kMixRampMs = 20.0;                        // a keverés változása és a FIR-áttűnés ennyi idő alatt simul
constexpr double kPrimeRampMs = 5.0;                       // a FIR-példány indulásakor (és IIR-re váltáskor) a felúsztatás
constexpr int32_t kModeIir = 0;
constexpr int32_t kModeFir = 1;                            // 2 (FFT): fenntartva, nincs megvalósítva
constexpr double kFirMonoDesignHz = 40.0;                  // a keverés FIR-késleltetése erre (a legrosszabb esetre) méretezve
constexpr double kFirTailL1 = 1e-6;                        // a nullfázisú válasz levágott farka (kétoldali L1): −120 dB
/** A 4. rendű Butterworth két szakaszának jósági tényezője: 1 / (2·cos(π/8)) és 1 / (2·cos(3π/8)). */
constexpr double kButterworth4Q[2] = { 0.54119610014619698440, 1.30656296487637652786 };
/** A mélyvágás FIR-félhosszának képlete: D = ceil(kSubFirHalfPerHz · sr / fc) (mért 5,172, lásd a fájl elejét). */
constexpr double kSubFirHalfPerHz = 5.25;

/** Másodrendű szakasz (RBJ-kialakítás, transzponált II. direkt alak), kétszeres pontosságú állapottal. */
class Biquad {
public:
    enum class Kind { HighPass, LowPass, AllPass };

    /** Az együtthatók: c = { b0, b1, b2, a1, a2 } (a0 = 1). q: a jósági tényező (alapból Butterworth, 1/√2). */
    static void coefficients(Kind kind, double fc, double sr, double c[5], double q = kButterworthQ) {
        const double w0 = 2.0 * kPi * fc / sr;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        switch (kind) {
        case Kind::HighPass:
            c[0] = (1.0 + cw) / (2.0 * a0); c[1] = -(1.0 + cw) / a0; c[2] = c[0];
            break;
        case Kind::LowPass:
            c[0] = (1.0 - cw) / (2.0 * a0); c[1] = (1.0 - cw) / a0; c[2] = c[0];
            break;
        case Kind::AllPass:
            c[0] = (1.0 - alpha) / a0; c[1] = -2.0 * cw / a0; c[2] = 1.0;
            break;
        }
        c[3] = -2.0 * cw / a0;
        c[4] = (1.0 - alpha) / a0;
    }

    void design(Kind kind, double fc, double sr, double q = kButterworthQ) {
        double c[5];
        coefficients(kind, fc, sr, c, q);
        b0_ = c[0]; b1_ = c[1]; b2_ = c[2]; a1_ = c[3]; a2_ = c[4];
    }

    /** o együtthatói, a saját állapottal. */
    void tuneAs(const Biquad& o) { b0_ = o.b0_; b1_ = o.b1_; b2_ = o.b2_; a1_ = o.a1_; a2_ = o.a2_; }

    double process(double x) {
        const double y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }

    void reset() { z1_ = z2_ = 0.0; }

private:
    double b0_ = 0.0, b1_ = 0.0, b2_ = 0.0, a1_ = 0.0, a2_ = 0.0;
    double z1_ = 0.0, z2_ = 0.0;
};

/** 24 dB/oktáves (Linkwitz–Riley 4.) felül- vagy aluláteresztő: két azonos Butterworth-szakasz sorba kötve. */
class LinkwitzRiley4 {
public:
    void design(Biquad::Kind kind, double fc, double sr) { a_.design(kind, fc, sr); b_.design(kind, fc, sr); }
    double process(double x) { return b_.process(a_.process(x)); }
    void reset() { a_.reset(); b_.reset(); }

private:
    Biquad a_, b_;
};

/**
 * 24 dB/oktáves 4. rendű Butterworth felüláteresztő (a mélyvágás): két RBJ-szakasz azonos fc-vel, Q = 0,5412 és 1,3066.
 * A kisebb Q-jú szakasz fut elöl (a nagyobb Q-jú belső kiemelése így a már csillapított jelre jut).
 */
class Butterworth4Hp {
public:
    void design(double fc, double sr) {
        a_.design(Biquad::Kind::HighPass, fc, sr, kButterworth4Q[0]);
        b_.design(Biquad::Kind::HighPass, fc, sr, kButterworth4Q[1]);
    }
    /** o együtthatói, a saját állapottal. */
    void tuneAs(const Butterworth4Hp& o) { a_.tuneAs(o.a_); b_.tuneAs(o.b_); }
    double process(double x) { return b_.process(a_.process(x)); }
    void reset() { a_.reset(); b_.reset(); }

private:
    Biquad a_, b_;
};

/**
 * A mélyvágás (Butterworth4Hp) komplex átvitele f-en, ugyanazokkal az együtthatókkal, mint a modul IIR-ága. A FIR-kernel
 * tervezése, a tesztek és a mélyvágás-javaslat (S2b) ezt használja. Bármely szálról hívható (foglalás nélkül).
 */
inline std::complex<double> subsonicResponse(double fc, double sr, double f) {
    const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * f / sr), z2 = z1 * z1;
    std::complex<double> h(1.0, 0.0);
    for (double q : kButterworth4Q) {
        double c[5];
        Biquad::coefficients(Biquad::Kind::HighPass, fc, sr, c, q);
        h *= (c[0] + c[1] * z1 + c[2] * z2) / (1.0 + c[3] * z1 + c[4] * z2);
    }
    return h;
}

// ============================================================ FIR-kernel (háttérszálon)

/** A FIR-ág rögzített blokkmérete: kb. 1,3–1,5 ms, kettőhatvány (44,1 / 48 kHz: 64, 96: 128, 192: 256, 384 kHz: 512). */
inline uint32_t firBlock(double sr) {
    uint32_t b = 64;
    while (b < 512 && static_cast<double>(b) * 750.0 < sr) b <<= 1;
    return b;
}

/**
 * Az LR4 aluláteresztő nullfázisú megfelelője: a[n] = Σ_k h[k]·h[k+n] (n ≥ 0), ahol h a Butterworth-szakasz
 * impulzusválasza. Frekvenciamenete |BW_LP(e^jω)|² = |LR4 LP(e^jω)|, valós és nemnegatív. n ≥ 3-ra a[n] ugyanazt a
 * rekurziót követi, mint h (a bemeneti tagok elfogytak), így a sorozat kétszeres pontossággal, ablakozás és FFT nélkül
 * pontos. tailD: a legkisebb D, amelyen túl (|n| > D) a kétoldali L1-farok < kFirTailL1. Nem valós idejű.
 */
struct ZeroPhaseLp {
    std::vector<double> a;
    size_t tailD = 0;
};

inline ZeroPhaseLp zeroPhaseLr4Lp(double fc, double sr) {
    double c[5];
    Biquad::coefficients(Biquad::Kind::LowPass, fc, sr, c);
    // A Butterworth-szakasz impulzusválasza a teljes lecsengésig (|h| < 1e-30), legfeljebb 64·sr/fc mintáig
    const size_t cap = static_cast<size_t>(64.0 * sr / fc) + 64;
    std::vector<double> h;
    h.reserve(static_cast<size_t>(24.0 * sr / fc) + 64);
    double z1 = 0.0, z2 = 0.0;
    for (size_t n = 0; n < cap; ++n) {
        const double x = n == 0 ? 1.0 : 0.0;
        const double y = c[0] * x + z1;
        z1 = c[1] * x - c[3] * y + z2;
        z2 = c[2] * x - c[4] * y;
        h.push_back(y);
        if (n > 8 && std::fabs(y) < 1e-30 && std::fabs(h[n - 1]) < 1e-30) break;
    }
    const size_t N = h.size();
    ZeroPhaseLp z;
    z.a.assign(N, 0.0);
    for (size_t lag = 0; lag < 3 && lag < N; ++lag) {
        double s = 0.0;
        for (size_t k = 0; k + lag < N; ++k) s += h[k] * h[k + lag];
        z.a[lag] = s;
    }
    for (size_t n = 3; n < N; ++n) z.a[n] = -c[3] * z.a[n - 1] - c[4] * z.a[n - 2];
    // Kétoldali farok: 2·Σ_{n > D} |a[n]| < kFirTailL1
    double tail = 0.0;
    size_t D = N - 1;
    for (size_t k = N - 1; k > 0; --k) {
        tail += 2.0 * std::fabs(z.a[k]);
        if (tail >= kFirTailL1) { D = k; break; }
        D = k - 1;
    }
    z.tailD = D;
    return z;
}

/** A kernel félhossza (a FIR-ág késleltetése a B blokk nélkül) egy határfrekvenciára. Nem valós idejű. */
inline size_t firHalfLength(double fc, double sr) { return zeroPhaseLr4Lp(fc, sr).tailD; }

/**
 * Lineáris fázisú LR4 aluláteresztő: 2D+1 együttható, a középpont D, szimmetrikus (h[D+k] = h[D−k]). A széleken
 * D/32 hosszú koszinuszos lecsengés (az ott lévő együtthatók 1e-6 alatt vannak). Csak a mono keverés használja; a
 * mélyvágás (S2 óta Butterworth-4) kernele a subsonicKernel.
 */
inline std::vector<float> linearPhaseKernel(double fc, double sr, size_t D) {
    const ZeroPhaseLp z = zeroPhaseLr4Lp(fc, sr);
    const size_t T = std::max<size_t>(1, D / 32);
    std::vector<double> lp(2 * D + 1, 0.0);
    for (size_t k = 0; k <= D; ++k) {
        double v = k < z.a.size() ? z.a[k] : 0.0;
        if (k + T > D) v *= 0.5 * (1.0 + std::cos(kPi * static_cast<double>(k + T - D) / static_cast<double>(T)));
        lp[D + k] = v;
        lp[D - k] = v;
    }
    std::vector<float> out(2 * D + 1);
    for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<float>(lp[i]);
    return out;
}

/**
 * A mélyvágás FIR-ágának félhossza (a kernel középpontja, a B blokk nélkül): D = ceil(kSubFirHalfPerHz · sr / fc).
 * Tiszta számítás (foglalás, zár, I/O nélkül), bármely szálról, a valós idejűről is. 0: érvénytelen fc vagy sr.
 */
inline size_t subFirHalfLength(double fc, double sr) {
    if (!(fc > 0.0) || !(sr > 0.0)) return 0;
    return static_cast<size_t>(std::ceil(kSubFirHalfPerHz * sr / fc));
}

/** A mélyvágás FIR-ágának teljes késleltetése mintában (félhossz + blokk); 0: érvénytelen fc vagy sr. Bármely szálról. */
inline size_t subsonicFirLatency(double fc, double sr) {
    const size_t D = subFirHalfLength(fc, sr);
    return D == 0 ? 0 : D + firBlock(sr);
}

/**
 * A mélyvágás aluláteresztő kiegészítőjének nullfázisú impulzusválasza (lp[n], n = 0 … N/2; lp[−n] = lp[n]):
 * frekvenciamintavétel N pontban, LP(ω) = 1 − |H_BW4(e^jω)| (valós, 0 és 1 közötti), majd valós inverz FFT. N páros
 * (a kernelhez kettőhatvány, N ≥ 4·D: a periodikus átlapolódás a 3D-n túli farokból jön, ami −120 dB-nél jóval kisebb).
 * Nem valós idejű (a háttérszál és a tesztek hívják).
 */
inline std::vector<double> subsonicZeroPhaseLp(double fc, double sr, size_t N) {
    using srcconv::fft64::ComplexT;
    double c[2][5];
    for (int s = 0; s < 2; ++s) Biquad::coefficients(Biquad::Kind::HighPass, fc, sr, c[s], kButterworth4Q[s]);
    const size_t half = N / 2;
    std::vector<ComplexT<double>> spec(half + 1);
    for (size_t k = 0; k <= half; ++k) {
        const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * static_cast<double>(k) / static_cast<double>(N));
        const std::complex<double> z2 = z1 * z1;
        std::complex<double> h(1.0, 0.0);
        for (int s = 0; s < 2; ++s) h *= (c[s][0] + c[s][1] * z1 + c[s][2] * z2) / (1.0 + c[s][3] * z1 + c[s][4] * z2);
        spec[k] = { 1.0 - std::abs(h), 0.0 };
    }
    std::vector<double> lp(N);
    srcconv::fft64::RealFft fft(N);
    fft.inverse(spec.data(), lp.data());
    lp.resize(half + 1);
    return lp;
}

/**
 * Lineáris fázisú mélyvágás-kernel (Butterworth-4 amplitúdó): 2D+1 együttható, a középpont D, szimmetrikus. A széleken
 * D/32 hosszú koszinuszos lecsengés, mint a linearPhaseKernel-ben. |kernel(e^jω)| = |H_BW4(e^jω)| (a −120 dB-es
 * farkon belül), így az IIR/FIR váltás csak a fázist változtatja. Nem valós idejű.
 */
inline std::vector<float> subsonicKernel(double fc, double sr, size_t D) {
    size_t N = 4096;
    while (N < 4 * D + 4) N <<= 1;
    const std::vector<double> lp = subsonicZeroPhaseLp(fc, sr, N);
    const size_t T = std::max<size_t>(1, D / 32);
    std::vector<float> out(2 * D + 1);
    for (size_t k = 0; k <= D; ++k) {
        double v = lp[k];
        if (k + T > D) v *= 0.5 * (1.0 + std::cos(kPi * static_cast<double>(k + T - D) / static_cast<double>(T)));
        const float h = static_cast<float>((k == 0 ? 1.0 : 0.0) - v);
        out[D + k] = h;
        out[D - k] = h;
    }
    return out;
}

/**
 * Egy lineáris fázisú FIR-fokozat: zita-convolver rögzített B blokkal és saját FIFO-val, így bármekkora hívásnál a
 * kimenet a bemenethez képest pontosan B mintát késik (a kernel D-jén felül). A háttérszál építi (build), a valós idejű
 * szál használja (process), és a háttérszál szabadítja fel.
 */
class FirUnit {
public:
    /** Nem valós idejű. channels: 1 vagy 2 (azonos kernel). false: a példány nem használható. */
    bool build(const std::vector<float>& h, size_t center, double fc, uint32_t sr, uint32_t channels,
               load::HelperCpuCounters* helperCpu = nullptr) {
        sr_ = sr;
        fc_ = fc;
        center_ = center;
        channels_ = channels;
        block_ = firBlock(sr);
        for (uint32_t c = 0; c < channels_; ++c) {
            in_[c].assign(block_, 0.0f);
            ring_[c].assign(2 * static_cast<size_t>(block_), 0.0f);
        }
        inFill_ = 0;
        rHead_ = 0;
        rSize_ = block_;   // B minta csend: ennyivel késik a FIFO
        fed_ = 0;
        zita_.setHelperCpuCounters(helperCpu);
        return zita_.initFir(h, block_, channels_);
    }

    /** Valós idejű: n minta (y lehet azonos x-szel). Egycsatornás példánynál x1 és y1 nullptr. */
    void process(const float* x0, const float* x1, float* y0, float* y1, size_t n) {
        const size_t B = block_, mask = 2 * B - 1;
        const float* x[2] = { x0, x1 };
        float* y[2] = { y0, y1 };
        size_t i = 0;
        while (i < n) {
            const size_t c = std::min(n - i, B - inFill_);
            for (uint32_t ch = 0; ch < channels_; ++ch) std::memcpy(in_[ch].data() + inFill_, x[ch] + i, c * sizeof(float));
            inFill_ += c;
            if (inFill_ == B) {
                if (!failed_ && !zita_.process(in_[0].data(), channels_ > 1 ? in_[1].data() : nullptr, B)) failed_ = true;
                for (uint32_t ch = 0; ch < channels_; ++ch) {
                    if (failed_) std::fill(in_[ch].begin(), in_[ch].end(), 0.0f);
                    for (size_t k = 0; k < B; ++k) ring_[ch][(rHead_ + rSize_ + k) & mask] = in_[ch][k];
                }
                rSize_ += B;
                inFill_ = 0;
            }
            for (uint32_t ch = 0; ch < channels_; ++ch)
                for (size_t k = 0; k < c; ++k) y[ch][i + k] = ring_[ch][(rHead_ + k) & mask];
            rHead_ = (rHead_ + c) & mask;
            rSize_ -= c;
            i += c;
        }
        fed_ = fed_ > std::numeric_limits<size_t>::max() - n ? fed_ : fed_ + n;
    }

    uint32_t sampleRate() const { return sr_; }
    double fc() const { return fc_; }
    /** A teljes késleltetés (kernel-középpont + blokk). */
    size_t latency() const { return center_ + block_; }
    /** Ennyi bemeneti minta után teljes a kimenet (a kernel minden együtthatója valódi bemenetre esik). */
    size_t settleSamples() const { return 2 * center_ + block_ + 1; }
    size_t fed() const { return fed_; }
    bool failed() const { return failed_ || zita_.failed(); }

private:
    ee::ZitaInstance zita_;
    uint32_t sr_ = 0, block_ = 64, channels_ = 1;
    double fc_ = 0.0;
    size_t center_ = 0;
    std::vector<float> in_[2], ring_[2];
    size_t inFill_ = 0, rHead_ = 0, rSize_ = 0, fed_ = 0;
    bool failed_ = false;
};

// ============================================================ a modul

class MonoBass {
public:
    MonoBass() { setSampleRate(48000); }
    ~MonoBass() { dropAll(); }
    MonoBass(const MonoBass&) = delete;
    MonoBass& operator=(const MonoBass&) = delete;

    // ------------------------------------------------------------ nem valós idejű

    /**
     * Szintenkénti segédszál CPU-számlálók beállítása (nem valós idejű, serviceWorker indulása előtt), részenként
     * külön (U5): a mélyvágás és a mono-keverés FIR-je más számlálóba ír. A mutatott objektumoknak tovább kell
     * élniük, mint a MonoBass (a destruktor leállítja a zita szálakat).
     */
    void setHelperCpuCounters(load::HelperCpuCounters* sub, load::HelperCpuCounters* mix) noexcept {
        subHelperCpu_ = sub;
        mixHelperCpu_ = mix;
    }

    /** Mintavételi frekvencia (leállított feldolgozás mellett): az IIR-szűrők és a FIR-késleltetések újraszámolása. */
    void setSampleRate(uint32_t sr) {
        sr_ = sr > 0 ? static_cast<double>(sr) : 48000.0;
        srU_ = static_cast<uint32_t>(std::lround(sr_));
        mix_.design(monoHz_, sr_);
        mix_.reset();
        fadeLeft_ = 0;
        fadeLen_ = glideSamples(sr_, kMixRampMs);
        a_.setLength(fadeLen_);
        g_.setLength(fadeLen_);
        aStep_ = 1.0 / (kMixRampMs * 0.001 * sr_);
        primeStep_ = 1.0 / (kPrimeRampMs * 0.001 * sr_);
        subF_.setLength(fadeLen_);

        // FIR: a keverés késleltetése (a háttérszál ugyanezzel a számítással tervezi a kernelt) és a késleltető vonalak.
        // A mélyvágásé képletből jön (subsonicFirLatency), táblázat nem kell.
        block_ = firBlock(sr_);
        mixD_ = firHalfLength(kFirMonoDesignHz, sr_);
        size_t ring = 1;
        while (ring < mixD_ + block_ + 1) ring <<= 1;
        dlL_.assign(ring, 0.0f);
        dlR_.assign(ring, 0.0f);
        dlMask_ = ring - 1;
        dlPos_ = 0;
        sBuf_.assign(kWork, 0.0f);
        lpBuf_.assign(kWork, 0.0f);
        lpWarm_.assign(kWork, 0.0f);
        for (auto& b : subTmp_) b.assign(kWork, 0.0f);
        // A régi mintavételhez épült futó példányok eldobása (a feldolgozás áll). A várakozót (pending) a háttérszál
        // olvashatja, ezért itt nem töröljük: a valós idejű szál a mintavétel alapján utasítja vissza
        dropHeld();
        subFailed_.store(false);
        mixFailed_.store(false);
        subPrime_ = mixPrime_ = 1.0;
        xf_ = 0.0;
        resetSub();
    }

    /**
     * A háttérszál minden körében: a lecserélt példányok felszabadítása, és ha a kért beállításhoz (d) FIR-példány
     * kell, de sem a futó, sem a várakozó nem az, egy új elkészítése (kernel-tervezés, zita-példány). build = false:
     * a lánc nem dolgozik (384 kHz fölött), csak felszabadít.
     */
    void serviceWorker(const ParamData& d, uint32_t sr, bool build = true) {
        for (auto& r : retired_)
            if (FirUnit* u = r.exchange(nullptr, std::memory_order_acq_rel)) delete u;
        const bool subWant = build && d.subsonicHz > 0 && d.subsonicMode == kModeFir && !subFailed_.load();
        serviceOne(subPending_, subWant, sr, static_cast<double>(d.subsonicHz), true,
                   activeSubKey_.load(std::memory_order_acquire), warmSubKey_.load(std::memory_order_acquire));
        const bool mixWant = build && d.has(kFlagMono) && d.monoMode >= kModeFir && !mixFailed_.load();
        serviceOne(mixPending_, mixWant, sr, mixHzOf(d), false, activeMixKey_.load(std::memory_order_acquire),
                   warmMixKey_.load(std::memory_order_acquire));
    }

    // ------------------------------------------------------------ valós idejű szál

    /** A beállítás életbe lépésekor (valós idejű szálból, foglalás nélkül). */
    void update(const ParamData& d) {
        a_.set(std::clamp(static_cast<double>(d.monoAmount) / 100.0, 0.0, 1.0));

        // Mélyvágás: szóló hang közben a processSubsonic úszik át az új beállításra, különben azonnal az él
        const int32_t subMode = d.subsonicMode >= kModeFir ? kModeFir : kModeIir, hz0 = std::max(0, d.subsonicHz);
        if (hz0 != subHz_ || subMode != subMode_) subFailed_.store(false, std::memory_order_relaxed);   // a FIR újra próbálható
        subMode_ = subMode;
        subHz_ = hz0;
        if (subHz_ > 0) subFc_ = static_cast<double>(subHz_);
        subF_.set(std::log2(subFc_));
        const auto elavult = [this](const FirUnit* u) { return !subFirWanted() || u->fc() != static_cast<double>(subHz_); };
        if (subWarm_ && subLeft_ == 0 && elavult(subWarm_)) { retire(subWarm_); subWarm_ = nullptr; }
        // Az induláskor még ki sem telt példány nem szólt: ha elavult, az új rögtön a helyére jöhet
        if (subActive_ && subLeft_ == 0 && subActive_->fed() < subActive_->latency() && elavult(subActive_)) { retire(subActive_); subActive_ = nullptr; }
        if (!subLive_) settleSub(false);

        // Mono-keverés
        const bool on = d.has(kFlagMono);
        const int32_t mixMode = d.monoMode >= kModeFir ? kModeFir : kModeIir;
        const double hz = mixHzOf(d);
        if (on != mixOn_ || mixMode != mixMode_) {
            mixFailed_.store(false, std::memory_order_relaxed);
            if (mixMode != mixMode_) { mix_.reset(); fadeLeft_ = 0; }
        } else if (hz != monoHz_) {
            mixFailed_.store(false, std::memory_order_relaxed);
        }
        mixOn_ = on;
        mixMode_ = mixMode;
        // Új határfrekvencia: IIR-ben az új szűrősor a régi állapotából indul, és áttűnéssel veszi át (processMixIir); FIR-ben az
        // új példány a háttérben készül, és ugyanígy áttűnik (processMix)
        monoHz_ = hz;
        if (!mixLive_) settle();
        if (!mixFirWanted()) dropMixUnits();
        refreshStatus();
    }

    double monoHz() const { return monoHz_; }

    /** Mindkét rész egymás után (mélyvágás, majd mono-keverés). */
    void process(float* L, float* R, size_t n) {
        processSubsonic(L, R, n);
        processMix(L, R, n);
    }

    /**
     * A mélyvágás: a láncban a Preamp után, a Bass Enhancer előtt fut, hogy a hallható tartomány alatti zörejből a Bass
     * Enhancer ne keltsen hallható felharmonikusokat. Vágás nélkül nem nyúl a jelhez.
     */
    void processSubsonic(float* L, float* R, size_t n) {
        subLive_ = true;
        while (n > 0) {
            stepSub();
            if (subLeft_ == 0 && !subWarm_) {   // egy forrás szól
                if (runSub(L, R, n)) return;
                failSub(L, R, n);
                return;
            }
            // Egy új FIR-példány telik, vagy áttűnés: a másik forrás a bemenet másolatán fut
            const size_t c = std::min({ n, kWork, subLeft_ > 0 ? static_cast<size_t>(subLeft_) : n });
            float *l = subTmp_[0].data(), *r = subTmp_[1].data();
            std::memcpy(l, L, c * sizeof(float));
            std::memcpy(r, R, c * sizeof(float));
            const bool jo = runSub(L, R, c);
            if (subWarm_) subWarm_->process(l, r, l, r, c);
            else if (subNext_ == Sub::Iir) runSubIir(l, r, c);
            if (!jo) {
                failSub(L, R, c);
            } else if (subWarm_ && subWarm_->failed()) {   // az új példány leállt: a szóló forrás marad, és innen úszik át IIR-re
                retire(subWarm_);
                subWarm_ = nullptr;
                subLeft_ = 0;
                noteSubFail();
            } else if (subLeft_ > 0) {
                for (size_t i = 0; i < c; ++i) {
                    if (--subLeft_ == 0) {   // az utolsó minta már az új forrásé
                        L[i] = l[i];
                        R[i] = r[i];
                        break;
                    }
                    const float w = static_cast<float>(glideShape(1.0 - static_cast<double>(subLeft_) / static_cast<double>(fadeLen_)));
                    L[i] += w * (l[i] - L[i]);
                    R[i] += w * (r[i] - R[i]);
                }
                if (subLeft_ == 0) switchSub(subNext_, true);
            }
            L += c;
            R += c;
            n -= c;
        }
    }

    /** Kell-e hívni a processSubsonic-ot: van vágás, vagy még kiúszik. Ha nem, a subIdle jelzi, hogy a nyers jel szól. */
    bool subRunning() const { return sub_ != Sub::Dry || subLeft_ > 0 || subTarget() != Sub::Dry; }
    void subIdle() { subLive_ = true; }

    /**
     * A mono-keverés: a láncban a Stereo Tools után, a Crossfeed előtt. A szűrők a modul teljes ideje alatt futnak, így a
     * keverés be- és kikapcsolása nem indít tranzienst. g: a nyers és a feldolgozott ág közti áttűnés (0 = nyers).
     */
    void processMix(float* L, float* R, size_t n) {
        mixLive_ = true;
        if (!mixFirWanted()) { processMixIir(L, R, n); return; }
        for (size_t off = 0; off < n;) {
            const size_t c = std::min(kWork, n - off);
            if (!processMixFir(L + off, R + off, c)) {   // a FIR-példány leállt: a hátralévő rész IIR-ben
                processMixIir(L + off, R + off, n - off);
                return;
            }
            off += c;
        }
    }

    /** A modul újraindítása (üres szűrőállapot és késleltető vonal; a FIR-példányt a háttérszál frissen készíti). */
    void reset() {
        resetSub();
        resetMix();
    }
    void resetSub() {
        subL_.reset();
        subR_.reset();
        if (subActive_) { retire(subActive_); subActive_ = nullptr; }
        if (subWarm_) { retire(subWarm_); subWarm_ = nullptr; }
        subLeft_ = 0;
        subWait_ = false;
        settleSub(true);
        refreshStatus();
    }
    void resetMix() {
        settle();
        mix_.reset();
        dropMixUnits();
        refreshStatus();
    }

    /**
     * Néma pillanatban a mélyvágás azonnal a beállított. Ha FIR kell, és nincs kész: amíg elkészül, csend (mint induláskor), de ami már
     * szól, miközben az új telik, az szól tovább. restart: akkor is csend, ha most más szól.
     */
    void settleSub(bool restart) {
        const Sub t = subTarget();
        if (subLeft_ > 0) {
            subLeft_ = 0;
            switchSub(subNext_, true);
        }
        if (t == Sub::Fir) {
            if (!subSatisfied() && (restart || (sub_ != Sub::Fir && !subWait_))) {
                FirUnit* w = subWarm_;
                subWarm_ = nullptr;
                switchSub(Sub::Fir);
                subActive_ = w;   // ha már telik, onnan folytatja
                subPrime_ = 0.0;
                refreshStatus();
            }
        } else {
            if (sub_ != t) switchSub(t);
            snapSubHz();
        }
        subLive_ = false;
    }

    /** A keverés mértéke és (IIR-ben) a határfrekvenciája azonnal a beállított, áttűnés nélkül (néma pillanatban). */
    void settle() {
        a_.snap();
        g_.snap(a_.value() > 0.0 ? 1.0 : 0.0);
        mix_.design(monoHz_, sr_);
        fadeLeft_ = 0;
        mixLive_ = false;
    }

    int32_t subsonicHz() const { return subHz_; }
    /** A most szóló mélyvágás késleltetése (valós idejű szál): az áttűnésig a régié. A subLatency a beállításé. */
    size_t subPlayingLatency() const { return sub_ != Sub::Fir ? 0 : subActive_ ? subActive_->latency() : subLatency(); }

    // ------------------------------------------------------------ bármely szálról

    /** A mélyvágás késleltetése mintában a mostani beállítással (IIR-ben és vágás nélkül 0). */
    size_t subLatency() const { return subLat_.load(std::memory_order_relaxed); }
    /** A mono-keverés késleltetése mintában a mostani beállítással (IIR-ben 0). */
    size_t mixLatency() const { return mixLat_.load(std::memory_order_relaxed); }
    /** A ténylegesen futó mód (0 IIR, 1 FIR): FIR-példány hibája / leállása után IIR, ha a beállított FIR. */
    int32_t subModeActive() const { return subModeActive_.load(std::memory_order_relaxed); }
    int32_t mixModeActive() const { return mixModeActive_.load(std::memory_order_relaxed); }
    /** T4: FIR-segédszál leállások halmozott száma (ép -> leállt átmenetenként egyszer nő; nem nullázódik). */
    uint64_t helperStops() const noexcept { return helperStops_.load(); }
    /** T4 reteszelt állapot (J4): jelenleg is IIR-tartalékon fut-e bármelyik FIR-rész. */
    bool helperFallbackActive() const noexcept {
        return subFailed_.load(std::memory_order_relaxed) || mixFailed_.load(std::memory_order_relaxed);
    }
    /**
     * A FIR késleltetése egy mélyvágás-értékre és a mono-keverésre a mostani mintavételen (a tesztnek és a felületnek).
     * A mélyvágásé képlet (subsonicFirLatency): foglalás nélkül, bármely értékre; hz ≤ 0: 0.
     */
    size_t subFirLatency(int32_t hz) const { return hz > 0 ? subsonicFirLatency(static_cast<double>(hz), sr_) : 0; }
    size_t mixFirLatency() const { return mixD_ + block_; }

    /**
     * Van-e dolga a háttérszálnak (serviceWorker), a valós idejű szál szerint: felszabadítandó példány, vagy olyan FIR-szűrő kell,
     * amely se nem fut, se nem telik, se nem vár átvételre. build = false: a lánc átenged, szűrő nem készül.
     */
    bool workerNeededRT(bool build) const {
        for (const auto& r : retired_)
            if (r.load(std::memory_order_relaxed) != nullptr) return true;
        if (!build) return false;
        const auto kell = [](const FirUnit* fut, const FirUnit* telik, const std::atomic<FirUnit*>& var, double fc) {
            return !(fut && fut->fc() == fc) && !(telik && telik->fc() == fc) && var.load(std::memory_order_relaxed) == nullptr;
        };
        return (subFirWanted() && kell(subActive_, subWarm_, subPending_, static_cast<double>(subHz_))) ||
               (mixFirWanted() && kell(mixActive_, mixWarm_, mixPending_, monoHz_));
    }

    // ------------------------------------------------------------ teszt (a valós idejű szál állapota)

    /** A FIR-ág kész és kitelt-e (a kimenet már valódi jel). */
    bool subFirReady() const { return subActive_ && subSatisfied() && subActive_->fed() >= subActive_->latency(); }
    bool mixFirReady() const { return mixActive_ && mixActive_->fed() >= mixActive_->latency() && !mixWarm_; }
    /** Van-e aktív FIR-példány (csak a valós idejű szálról olvasd; a hangidő-könyveléshez). */
    bool hasActiveSubFir() const noexcept { return subActive_ != nullptr || subWarm_ != nullptr; }
    bool hasActiveMixFir() const noexcept { return mixActive_ != nullptr || mixWarm_ != nullptr; }
    /**
     * Csak egységteszthez (H2): egy készített FirUnit példány behelyezése a pending helyre, hogy a valós idejű
     * processSubsonic() / processMix() valódi failSub() / failMix() ága is ellenőrizhető legyen (tulajdonjog átadás).
     */
    void injectSubPendingForTest(FirUnit* u) noexcept {
        if (FirUnit* old = subPending_.exchange(u, std::memory_order_acq_rel)) delete old;
    }
    void injectMixPendingForTest(FirUnit* u) noexcept {
        if (FirUnit* old = mixPending_.exchange(u, std::memory_order_acq_rel)) delete old;
    }

private:
    static constexpr size_t kWork = 1024;       // a FIR-keverés belső egysége (a segédpufferek mérete)
    static constexpr size_t kRetired = 16;      // a felszabadításra váró példányok helye
    static constexpr size_t kTakeFree = 8;      // ennyi szabad hely kell az új példány átvételéhez

    static double mixHzOf(const ParamData& d) { return std::clamp(static_cast<double>(d.monoFreqHz), 40.0, 250.0); }
    static uint64_t key(uint32_t sr, double fc) {
        const float f = static_cast<float>(fc);
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        return (static_cast<uint64_t>(sr) << 32) | bits;
    }

    bool subFirWanted() const { return subHz_ > 0 && subMode_ == kModeFir && !subFailed_.load(std::memory_order_relaxed); }
    bool mixFirWanted() const { return mixOn_ && mixMode_ == kModeFir && !mixFailed_.load(std::memory_order_relaxed); }

    // ---- mélyvágás

    enum class Sub { Dry, Iir, Fir };   // ami szól: a nyers jel, az IIR-szűrő vagy a FIR-példány
    Sub subTarget() const { return subHz_ <= 0 ? Sub::Dry : subFirWanted() ? Sub::Fir : Sub::Iir; }
    /** A beállított forrás szól-e (FIR-ben a beállított frekvenciával, vagy induláskor még a példányra várva). Az IIR frekvenciája magától csúszik. */
    bool subSatisfied() const {
        return subLeft_ == 0 && sub_ == subTarget() && (sub_ != Sub::Fir || !subActive_ || subActive_->fc() == static_cast<double>(subHz_));
    }
    void designSub(double hz) {
        subL_.design(hz, sr_);
        subR_.tuneAs(subL_);
    }
    void snapSubHz() {
        subF_.snap();
        designSub(subFc_);
    }
    /** Mostantól s szól; a FIR a bemelegedett példánnyal, az IIR üres állapotból (szurtEddig: az áttűnés alatt már futott). */
    void switchSub(Sub s, bool szurtEddig = false) {
        if (subActive_) { retire(subActive_); subActive_ = nullptr; }
        if (s == Sub::Fir) {
            subActive_ = subWarm_;
            subWarm_ = nullptr;
        } else if (s == Sub::Iir && !szurtEddig) {
            subL_.reset();
            subR_.reset();
        }
        sub_ = s;
        subPrime_ = 1.0;
        subWait_ = false;
        refreshStatus();
    }
    /** Hívásonként, illetve a segédpuffer egységeként: a példány átvétele, és ha a beállítás más, mint ami szól, az áttűnés indítása. */
    void stepSub() {
        if (subLeft_ > 0) return;
        const Sub t = subTarget();
        if (subSatisfied()) {
            if (subWarm_) { retire(subWarm_); subWarm_ = nullptr; refreshStatus(); }
            if (sub_ == Sub::Fir && !subActive_) takeSubPending(subActive_);
            return;
        }
        subWait_ = true;
        if (t != Sub::Fir && subWarm_) { retire(subWarm_); subWarm_ = nullptr; refreshStatus(); }
        if (t == Sub::Fir) {
            if (!subWarm_) takeSubPending(subWarm_);
            if (!subWarm_ || subWarm_->fed() < subWarm_->settleSamples()) return;   // addig a régi szól
        } else if (t == Sub::Iir) {
            subL_.reset();
            subR_.reset();
            snapSubHz();
        }
        subNext_ = t;
        subLeft_ = fadeLen_;
    }
    void runSubIir(float* L, float* R, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            if (!subF_.still()) {
                const double f = subF_.next();
                designSub(subF_.still() ? subFc_ : std::exp2(f));
            }
            L[i] = static_cast<float>(subL_.process(L[i]));
            R[i] = static_cast<float>(subR_.process(R[i]));
        }
    }
    /** A szóló forrás, helyben. false: a FIR-példány leállt (a bemenet elveszett). */
    bool runSub(float* L, float* R, size_t n) {
        if (sub_ == Sub::Dry) return true;
        if (sub_ == Sub::Iir) {
            runSubIir(L, R, n);
            applyPrime(subPrime_, L, R, 0, n);
            return true;
        }
        if (!subActive_) {   // induláskor, amíg a példány készül: csend
            std::fill_n(L, n, 0.0f);
            std::fill_n(R, n, 0.0f);
            return true;
        }
        const size_t fedBefore = subActive_->fed();
        subActive_->process(L, R, L, R, n);
        if (subActive_->failed()) return false;
        const size_t lat = subActive_->latency();
        const size_t silent = fedBefore >= lat ? 0 : std::min(n, lat - fedBefore);
        std::fill_n(L, silent, 0.0f);
        std::fill_n(R, silent, 0.0f);
        applyPrime(subPrime_, L, R, silent, n);
        return true;
    }

    /** A mono-keverés IIR-szűrői egy határfrekvencián. */
    struct MixFilters {
        Biquad apM, apS;         // LR4 felül- + aluláteresztő összege = másodrendű mindenáteresztő (M és S azonosan)
        LinkwitzRiley4 lpS;      // az oldalsó jel mély része, ezt vesszük el a keveréssel
        double hz = 0.0;
        /** Csak az együtthatók cserélődnek, az állapot marad. */
        void design(double fc, double sr) {
            hz = fc;
            apM.design(Biquad::Kind::AllPass, fc, sr);
            apS.design(Biquad::Kind::AllPass, fc, sr);
            lpS.design(Biquad::Kind::LowPass, fc, sr);
        }
        void reset() {
            apM.reset();
            apS.reset();
            lpS.reset();
        }
    };

    /** A keverés és a nyers / feldolgozott áttűnés következő értéke. Az utóbbi a keveréssel együtt indul, és csak akkor tér
     *  vissza a nyers jelre, ha a keverés már 0. */
    void stepAmount(double& a, double& g) {
        a = a_.next();
        g_.set(a_.target() > 0.0 || a > 0.0 ? 1.0 : 0.0);
        g = g_.next();
    }

    /** A késleltetések és a futó mód közzététele (más szálaknak). */
    void refreshStatus() {
        const bool subFir = subHz_ > 0 && subMode_ == kModeFir && !subFailed_.load(std::memory_order_relaxed);
        subLat_.store(subFir ? subsonicFirLatency(static_cast<double>(subHz_), sr_) : 0, std::memory_order_relaxed);
        subModeActive_.store(subFir ? kModeFir : kModeIir, std::memory_order_relaxed);
        const bool mixFir = mixMode_ == kModeFir && !mixFailed_.load(std::memory_order_relaxed);
        mixLat_.store(mixFir ? mixD_ + block_ : 0, std::memory_order_relaxed);
        mixModeActive_.store(mixFir ? kModeFir : kModeIir, std::memory_order_relaxed);
        activeSubKey_.store(subActive_ ? key(subActive_->sampleRate(), subActive_->fc()) : 0, std::memory_order_release);
        activeMixKey_.store(mixActive_ ? key(mixActive_->sampleRate(), mixActive_->fc()) : 0, std::memory_order_release);
        warmSubKey_.store(subWarm_ ? key(subWarm_->sampleRate(), subWarm_->fc()) : 0, std::memory_order_release);
        warmMixKey_.store(mixWarm_ ? key(mixWarm_->sampleRate(), mixWarm_->fc()) : 0, std::memory_order_release);
    }

    /** Felúsztatás (a FIR-példány indulása, illetve FIR-hiba miatti IIR-re váltás után); 1-nél nem nyúl a jelhez. */
    void applyPrime(double& g, float* L, float* R, size_t from, size_t n) const {
        for (size_t i = from; i < n && g < 1.0; ++i) {
            g = std::min(1.0, g + primeStep_);
            L[i] = static_cast<float>(L[i] * g);
            R[i] = static_cast<float>(R[i] * g);
        }
    }

    // ---- példányok átvétele és leadása (valós idejű szál, zár nélkül)

    size_t freeRetired() const {
        size_t f = 0;
        for (const auto& r : retired_) f += r.load(std::memory_order_acquire) == nullptr ? 1 : 0;
        return f;
    }

    /** A háttérszálnak adja a lecserélt példányt. A kTakeFree feltétel miatt mindig van hely (legfeljebb 4 példány fut). */
    void retire(FirUnit* u) {
        if (!u) return;
        for (auto& r : retired_) {
            FirUnit* expected = nullptr;
            if (r.compare_exchange_strong(expected, u, std::memory_order_acq_rel)) return;
        }
        // Nem fordulhat elő (átvétel csak kTakeFree szabad helynél): a példány nem szabadul fel, de a szál nem vár
    }

    void dropMixUnits() {
        if (mixActive_) { retire(mixActive_); mixActive_ = nullptr; }
        if (mixWarm_) { retire(mixWarm_); mixWarm_ = nullptr; }
        xf_ = 0.0;
    }

    void takeSubPending(FirUnit*& hely) {
        if (freeRetired() < kTakeFree) return;
        FirUnit* p = subPending_.exchange(nullptr, std::memory_order_acq_rel);
        if (!p) return;
        if (p->sampleRate() != srU_ || p->fc() != static_cast<double>(subHz_)) { retire(p); return; }
        hely = p;
        if (&hely == &subActive_) subPrime_ = 0.0;
        refreshStatus();
    }

    void takeMixPending() {
        // Kell-e új példány: nincs futó, vagy a futó más határfrekvenciájú (és nincs folyamatban áttűnés)
        const bool need = !mixActive_ || (mixActive_->fc() != monoHz_ && xf_ == 0.0 && (!mixWarm_ || mixWarm_->fc() != monoHz_));
        if (!need || freeRetired() < kTakeFree) return;
        FirUnit* p = mixPending_.exchange(nullptr, std::memory_order_acq_rel);
        if (!p) return;
        if (p->sampleRate() != srU_ || p->fc() != monoHz_) { retire(p); return; }
        if (!mixActive_) {
            mixActive_ = p;
            mixPrime_ = 0.0;
        } else {
            if (mixWarm_) retire(mixWarm_);
            mixWarm_ = p;   // párhuzamosan bemelegszik, utána áttűnés
            xf_ = 0.0;
        }
        refreshStatus();
    }

    /** A szóló FIR-példány leállt: a blokk elveszett (a bemenet helyben felülíródott), innen IIR, felúsztatással. */
    void failSub(float* L, float* R, size_t n) {
        std::fill_n(L, n, 0.0f);
        std::fill_n(R, n, 0.0f);
        if (subWarm_) { retire(subWarm_); subWarm_ = nullptr; }
        subLeft_ = 0;
        switchSub(Sub::Iir);
        snapSubHz();
        subPrime_ = 0.0;
        noteSubFail();
    }
    void noteSubFail() {
        if (!subFailed_.exchange(true, std::memory_order_relaxed)) helperStops_.add(1);
        refreshStatus();
    }

    void failMix() {
        dropMixUnits();
        if (!mixFailed_.exchange(true, std::memory_order_relaxed)) {
            helperStops_.add(1);
        }
        settle();
        mix_.reset();
        mixPrime_ = 0.0;
        refreshStatus();
    }

    void processMixIir(float* L, float* R, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const double l = L[i], r = R[i];
            const double m = 0.5 * (l + r);
            const double s = 0.5 * (l - r);
            if (fadeLeft_ == 0 && mix_.hz != monoHz_) {
                old_ = mix_;
                mix_.design(monoHz_, sr_);
                fadeLeft_ = fadeLen_;
            }
            double mAp = mix_.apM.process(m);
            double sAp = mix_.apS.process(s);
            double sLp = mix_.lpS.process(s);
            if (fadeLeft_ > 0) {
                const double w = glideShape(1.0 - static_cast<double>(--fadeLeft_) / static_cast<double>(fadeLen_));
                const double m0 = old_.apM.process(m), s0 = old_.apS.process(s), l0 = old_.lpS.process(s);
                mAp = m0 + w * (mAp - m0);
                sAp = s0 + w * (sAp - s0);
                sLp = l0 + w * (sLp - l0);
            }
            double a, g;
            stepAmount(a, g);
            if (g <= 0.0) continue;   // 0 %: a jel érintetlen (bit-pontos)
            const double sOut = sAp - a * sLp;
            double lo = mAp + sOut, ro = mAp - sOut;
            if (g < 1.0) { lo = l + g * (lo - l); ro = r + g * (ro - r); }
            L[i] = static_cast<float>(lo);
            R[i] = static_cast<float>(ro);
        }
        applyPrime(mixPrime_, L, R, 0, n);
    }

    /** A FIR-keverés legfeljebb kWork mintára. false: a példány leállt (failed(), a blokk érintetlen). */
    bool processMixFir(float* L, float* R, size_t n) {
        takeMixPending();
        if (!mixActive_) {   // a példány még készül: csend
            std::fill_n(L, n, 0.0f);
            std::fill_n(R, n, 0.0f);
            return true;
        }
        for (size_t i = 0; i < n; ++i) sBuf_[i] = static_cast<float>(0.5 * (static_cast<double>(L[i]) - R[i]));
        const size_t fedBefore = mixActive_->fed();
        mixActive_->process(sBuf_.data(), nullptr, lpBuf_.data(), nullptr, n);
        // A bemelegedő példány a teljes kernelhossz után ad hibátlan kimenetet: az áttűnés a következő blokkban indul
        const bool xfading = mixWarm_ && mixWarm_->fed() >= mixWarm_->settleSamples();
        if (mixWarm_) mixWarm_->process(sBuf_.data(), nullptr, lpWarm_.data(), nullptr, n);
        if (mixActive_->failed() || (mixWarm_ && mixWarm_->failed())) {
            failMix();
            return false;
        }
        const size_t lat = mixActive_->latency();
        const size_t silent = fedBefore >= lat ? 0 : std::min(n, lat - fedBefore);
        for (size_t i = 0; i < n; ++i) {
            // A nyers jel a FIR-rel azonos késleltetéssel (lat = D + B)
            dlL_[dlPos_] = L[i];
            dlR_[dlPos_] = R[i];
            const size_t rd = (dlPos_ + dlL_.size() - lat) & dlMask_;
            dlPos_ = (dlPos_ + 1) & dlMask_;
            const float ld = dlL_[rd], rdv = dlR_[rd];
            double lp = lpBuf_[i];
            if (xfading) {
                lp += glideShape(xf_) * (static_cast<double>(lpWarm_[i]) - lp);
                xf_ = std::min(1.0, xf_ + aStep_);
            }
            double a, g;
            stepAmount(a, g);
            if (g <= 0.0) {   // 0 %: a késleltetett bemenet, bitre azonosan
                L[i] = ld;
                R[i] = rdv;
                continue;
            }
            // L = M + S_out = késl(L) − a·LP(S),  R = M − S_out = késl(R) + a·LP(S)
            double lo = ld - a * lp, ro = rdv + a * lp;
            if (g < 1.0) { lo = ld + g * (lo - ld); ro = rdv + g * (ro - rdv); }
            L[i] = static_cast<float>(lo);
            R[i] = static_cast<float>(ro);
        }
        std::fill_n(L, silent, 0.0f);
        std::fill_n(R, silent, 0.0f);
        applyPrime(mixPrime_, L, R, silent, n);
        if (xfading && xf_ >= 1.0) {   // az áttűnés kész: a bemelegedett példány veszi át a helyet
            retire(mixActive_);
            mixActive_ = mixWarm_;
            mixWarm_ = nullptr;
            xf_ = 0.0;
            refreshStatus();
        }
        return true;
    }

    // ---- háttérszál

    /** Egy rész (mélyvágás / keverés) példányának elkészítése, ha kell. A pending-et csak ez a szál törli. */
    void serviceOne(std::atomic<FirUnit*>& pending, bool want, uint32_t sr, double fc, bool highPass, uint64_t activeKey,
                    uint64_t warmKey) {
        FirUnit* p = pending.load(std::memory_order_acquire);
        auto drop = [&]() {
            if (FirUnit* q = pending.exchange(nullptr, std::memory_order_acq_rel)) delete q;
        };
        if (!want) { if (p) drop(); return; }
        const uint64_t k = key(sr, fc);
        if (p && key(p->sampleRate(), p->fc()) == k) return;     // már vár az átvételre
        if (activeKey == k || warmKey == k) { if (p) drop(); return; }   // a valós idejű szálnál már fut
        const double sr_d = static_cast<double>(sr);
        // Mélyvágás: Butterworth-4 (FFT-s tervezés, képletes félhossz); keverés: LR4 (autokorreláció, a 40 Hz-es esetre)
        const size_t D = highPass ? subFirHalfLength(fc, sr_d) : firHalfLength(kFirMonoDesignHz, sr_d);
        const std::vector<float> h = highPass ? subsonicKernel(fc, sr_d, D) : linearPhaseKernel(fc, sr_d, D);
        auto* u = new FirUnit();
        if (!u->build(h, D, fc, sr, highPass ? 2u : 1u, highPass ? subHelperCpu_ : mixHelperCpu_)) {
            delete u;
            // A példány nem indítható: a rész IIR-ben fut (látható), amíg a beállítása nem változik
            (highPass ? subFailed_ : mixFailed_).store(true);
            drop();
            return;
        }
        if (FirUnit* old = pending.exchange(u, std::memory_order_acq_rel)) delete old;   // a valós idejű szál nem vette át
    }

    /** A valós idejű szál példányainak eldobása (nem valós idejű, leállított feldolgozás mellett). */
    void dropHeld() {
        delete subActive_; subActive_ = nullptr;
        delete subWarm_; subWarm_ = nullptr;
        delete mixActive_; mixActive_ = nullptr;
        delete mixWarm_; mixWarm_ = nullptr;
        xf_ = 0.0;
    }

    /** Minden példány eldobása (a destruktorban, a háttérszál már áll). */
    void dropAll() {
        dropHeld();
        if (FirUnit* p = subPending_.exchange(nullptr)) delete p;
        if (FirUnit* p = mixPending_.exchange(nullptr)) delete p;
        for (auto& r : retired_)
            if (FirUnit* u = r.exchange(nullptr)) delete u;
    }

    // IIR és közös állapot (valós idejű szál)
    double sr_ = 48000.0;
    uint32_t srU_ = 48000;
    double monoHz_ = kMonoHz;
    int32_t subHz_ = 0;
    int32_t subMode_ = kModeIir, mixMode_ = kModeIir;
    bool mixOn_ = false;
    Butterworth4Hp subL_, subR_;    // a mélyvágás (S2 óta Butterworth-4; a keverés LR4 marad)
    Sub sub_ = Sub::Dry, subNext_ = Sub::Dry;   // a mélyvágás szóló forrása, és amire átúszik (subLeft_ > 0)
    uint32_t subLeft_ = 0;
    double subFc_ = 20.0;           // az utolsó beállított frekvencia (kikapcsolva is: addig ezen úszik ki)
    GlideT<double> subF_{ 0.0 };    // az IIR frekvenciájának kettes alapú logaritmusa
    bool subLive_ = false;          // szólt-e a lánc az indulás vagy a legutóbbi settleSub() óta
    bool subWait_ = false;          // a beállított FIR-példányra várva más szól
    MixFilters mix_, old_;      // a futó szűrősor, és áttűnés közben a régi határfrekvenciájú
    uint32_t fadeLen_ = 960, fadeLeft_ = 0;
    GlideT<double> a_{ 0.0 }, g_{ 0.0 };   // a keverés mértéke (0..1), és a nyers (0) / feldolgozott (1) ág
    bool mixLive_ = false;      // szólt-e a keverés az indulás vagy a legutóbbi settle() óta
    double aStep_ = 0.0;        // a FIR-példányok áttűnésének lépése (kMixRampMs)
    double primeStep_ = 0.0, subPrime_ = 1.0, mixPrime_ = 1.0;

    // FIR (valós idejű szál)
    uint32_t block_ = 64;
    size_t mixD_ = 0;
    FirUnit* subActive_ = nullptr;
    FirUnit* subWarm_ = nullptr;    // a beállítás változásakor telő új példány
    FirUnit* mixActive_ = nullptr;
    FirUnit* mixWarm_ = nullptr;    // a határfrekvencia változásakor bemelegedő új példány
    double xf_ = 0.0;               // áttűnés a futóról a bemelegedettre (0..1)
    std::vector<float> dlL_, dlR_;  // a keverés nyers ága (késleltető vonal)
    size_t dlMask_ = 0, dlPos_ = 0;
    std::vector<float> sBuf_, lpBuf_, lpWarm_, subTmp_[2];

    // a szálak között
    std::atomic<FirUnit*> subPending_{nullptr}, mixPending_{nullptr};
    std::atomic<FirUnit*> retired_[kRetired]{};
    std::atomic<bool> subFailed_{false}, mixFailed_{false};
    load::AtomicCounter helperStops_;   // T4: írja: hangszál (failSub/failMix átmenetkor); olvassa: figyelő szál / hibajelentés
    load::HelperCpuCounters* subHelperCpu_ = nullptr; // mélyvágás FIR (U5); írja: létrehozó szál; olvassa: serviceWorker (háttérszál)
    load::HelperCpuCounters* mixHelperCpu_ = nullptr; // mono-keverés FIR (U5); írja: létrehozó szál; olvassa: serviceWorker (háttérszál)
    std::atomic<uint64_t> activeSubKey_{0}, activeMixKey_{0}, warmSubKey_{0}, warmMixKey_{0};
    std::atomic<size_t> subLat_{0}, mixLat_{0};
    std::atomic<int32_t> subModeActive_{kModeIir}, mixModeActive_{kModeIir};
};

} // namespace mono
} // namespace ee_analyzer
