#pragma once
/**
 * @file loudness_iir.hpp
 * @brief A hangosságkompenzáció késleltetés nélküli (IIR) módjának szűrősora: kétszeres pontosság, összevont sávhatárok.
 *
 * Miért saját szűrősor: az LSP a biquad-együtthatókat float-ban tárolja. A Loudness sok, 10 Hz-ig érő, meredek polcot
 * fűz egymás után, és a kerekítés ezeket elrontja: 32 szűrővel 48 kHz-en 2,5 dB, 192 kHz-en 27 dB volt a hiba
 * (impulzusválasz + DFT a valódi feldolgozáson; test_loudness_precision). Itt az együttható és az állapot is double.
 *
 * A szűrő: az LSP loud_comp szomszédos sávjai ugyanarra a határfrekvenciára két polcot tesznek (az alsó sáv 1/g_i-vel, a
 * felső g_i+1-gyel). Ezek itt egyetlen felső polccá vonódnak össze (g_i+1 / g_i), így fele annyi a szakasz. Egy határ
 * két azonos, n szakaszos Butterworth-polc (Linkwitz–Riley, n = 2 · meredekség), a határ alatt 1, fölötte g_i+1 / g_i
 * erősítéssel; a legalsó sáv erősítése közös szorzó. A polc analóg alakja az LSP Filter.cpp-jének BWC HISHELF-je
 * (LGPL-3.0-or-later, third_party/README.md), bilineáris transzformációval, double-ban.
 *
 * Számítás:
 *  - Minden szakasz számlálója 1-gyel kezdődik (b0 = 1), a kiemelt b0-k szorzata a bemeneti szorzóba kerül. Így
 *    szakaszonként eggyel kevesebb a szorzás, és szintváltáskor nincs ugrás a közvetlen úton.
 *  - A két csatorna egy SIMD-regiszterben fut (x86: SSE2, 64 bites ARM: NEON, máshol két double).
 *  - Az egymást követő szakaszok csővezetékben dolgoznak (mint az EQ double kaszkádja, ee_dsp_lsp.cpp dblCascadeK).
 *
 * Hangerőváltás: csak az erősítések változnak, a határfrekvenciák és a polcok alakja nem, ezért egy lépéshez határonként
 * egy szorzás, szakaszonként egy osztás kell, szögfüggvény és exp nélkül. A váltás hossza időben kötött (kRampMs), a
 * blokkmérettől függetlenül: 32 mintánként új együtthatók, a bemeneti szorzó mintánként csúszik.
 *
 * A set(), a process() és a reset() valós idejű szálból hívható: nincs foglalás, zár, naplózás.
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define AQ_LOUD_SIMD_SSE2 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define AQ_LOUD_SIMD_NEON 1
#endif

namespace ee_analyzer::ee::loudiir {

/** Két double (bal, jobb csatorna) egy regiszterben. */
#if defined(AQ_LOUD_SIMD_SSE2)
struct V2 {
    __m128d v;
    static V2 set(double l, double r) { return { _mm_set_pd(r, l) }; }
    static V2 splat(double x) { return { _mm_set1_pd(x) }; }
    double l() const { return _mm_cvtsd_f64(v); }
    double r() const { return _mm_cvtsd_f64(_mm_unpackhi_pd(v, v)); }
    friend V2 operator+(V2 a, V2 b) { return { _mm_add_pd(a.v, b.v) }; }
    friend V2 operator-(V2 a, V2 b) { return { _mm_sub_pd(a.v, b.v) }; }
    friend V2 operator*(V2 a, V2 b) { return { _mm_mul_pd(a.v, b.v) }; }
    friend V2 operator/(V2 a, V2 b) { return { _mm_div_pd(a.v, b.v) }; }
};
#elif defined(AQ_LOUD_SIMD_NEON)
struct V2 {
    float64x2_t v;
    static V2 set(double l, double r) { return { vsetq_lane_f64(r, vdupq_n_f64(l), 1) }; }
    static V2 splat(double x) { return { vdupq_n_f64(x) }; }
    double l() const { return vgetq_lane_f64(v, 0); }
    double r() const { return vgetq_lane_f64(v, 1); }
    friend V2 operator+(V2 a, V2 b) { return { vaddq_f64(a.v, b.v) }; }
    friend V2 operator-(V2 a, V2 b) { return { vsubq_f64(a.v, b.v) }; }
    friend V2 operator*(V2 a, V2 b) { return { vmulq_f64(a.v, b.v) }; }
    friend V2 operator/(V2 a, V2 b) { return { vdivq_f64(a.v, b.v) }; }
};
#else
struct V2 {
    double a, b;
    static V2 set(double l, double r) { return { l, r }; }
    static V2 splat(double x) { return { x, x }; }
    double l() const { return a; }
    double r() const { return b; }
    friend V2 operator+(V2 p, V2 q) { return { p.a + q.a, p.b + q.b }; }
    friend V2 operator-(V2 p, V2 q) { return { p.a - q.a, p.b - q.b }; }
    friend V2 operator*(V2 p, V2 q) { return { p.a * q.a, p.b * q.b }; }
    friend V2 operator/(V2 p, V2 q) { return { p.a / q.a, p.b / q.b }; }
};
#endif

/** Egy szakasz (b0 = 1): y = x + z1; z1 = b1·x − a1·y + z2; z2 = b2·x − a2·y. */
struct Section {
    double b1, b2, a1, a2;
};

/** Egy szakasz memóriája, a két csatornáé együtt. */
struct State {
    V2 z1, z2;
};

/**
 * 2·G egymást követő szakasz csővezetékben, helyben az x első m mintáján (m >= 2·G − 1). Minden együttható két egymást
 * követő szakaszé (a Linkwitz–Riley polc két azonos fele). Egy lépésben a szakaszok egymástól függetlenek: a j-edik a
 * t − j-edik mintán dolgozik, a bemenete az előző szakasz előző lépésbeli kimenete.
 */
template <size_t G>
inline void cascade(const Section* sec, State* state, V2* x, size_t m) {
    constexpr size_t K = 2 * G;
    V2 b1[G], b2[G], a1[G], a2[G], z1[K], z2[K], y[K];
    for (size_t g = 0; g < G; ++g) {
        b1[g] = V2::splat(sec[g].b1);
        b2[g] = V2::splat(sec[g].b2);
        a1[g] = V2::splat(sec[g].a1);
        a2[g] = V2::splat(sec[g].a2);
    }
    for (size_t j = 0; j < K; ++j) {
        z1[j] = state[j].z1;
        z2[j] = state[j].z2;
        y[j] = V2::splat(0.0);
    }
    auto step = [&](size_t j, V2 in) {
        const V2 out = in + z1[j];
        z1[j] = (b1[j / 2] * in + z2[j]) - a1[j / 2] * out;
        z2[j] = b2[j / 2] * in - a2[j / 2] * out;
        y[j] = out;
    };
    // Felfutás: a t-edik lépésben a 0 … t szakasz dolgozik
    for (size_t t = 0; t + 1 < K; ++t) {
        for (size_t j = t; j >= 1; --j) step(j, y[j - 1]);
        step(0, x[t]);
    }
    // Teljes lépések, kibontva; az utolsó szakasz a t − (K − 1)-edik mintát írja vissza
    for (size_t t = K - 1; t < m; ++t) {
        [&]<size_t... I>(std::index_sequence<I...>) { (step(K - 1 - I, y[K - 2 - I]), ...); }(std::make_index_sequence<K - 1>{});
        step(0, x[t]);
        x[t - (K - 1)] = y[K - 1];
    }
    // Lefutás: a 0 … e − 1 szakasz már végzett
    for (size_t e = 1; e < K; ++e) {
        for (size_t j = K - 1; j >= e; --j) step(j, y[j - 1]);
        x[m - K + e] = y[K - 1];
    }
    for (size_t j = 0; j < K; ++j) state[j] = { z1[j], z2[j] };
}

/** Egy szakasz sorosan (a csővezetéknél rövidebb blokkra). */
inline void single(const Section& sec, State& state, V2* x, size_t m) {
    const V2 b1 = V2::splat(sec.b1), b2 = V2::splat(sec.b2), a1 = V2::splat(sec.a1), a2 = V2::splat(sec.a2);
    V2 z1 = state.z1, z2 = state.z2;
    for (size_t i = 0; i < m; ++i) {
        const V2 in = x[i], out = in + z1;
        z1 = (b1 * in + z2) - a1 * out;
        z2 = b2 * in - a2 * out;
        x[i] = out;
    }
    state = { z1, z2 };
}

/** A teljes sztereó szűrősor. Foglalás nélküli: minden tömb a példányban van. */
class LoudnessIir {
public:
    static constexpr size_t kMaxBands = 64;                  // sávok (szűrők) száma
    static constexpr size_t kMaxEdges = kMaxBands - 1;       // sávhatárok
    static constexpr size_t kMaxOrder = 10;                  // egy polc szakaszai: 2 · meredekség
    static constexpr size_t kStep = 32;                      // szintváltáskor ennyi mintánként új együttható
    static constexpr double kRampMs = 20.0;                  // a szintváltás hossza

    /**
     * Beállítás. freqs: a `bands` darab sáv felső határa (az utolsó nem számít), gains: a sávok erősítése (lineáris,
     * pozitív), slope: 1..5. smooth = true: csak az erősítések változtak, a mostani értékről kRampMs alatt csúszik át;
     * false: azonnal érvényes, és a szűrők memóriája üres.
     */
    void set(const float* freqs, const float* gains, size_t bands, int slope, double fs, bool smooth) {
        const size_t edges = std::clamp<size_t>(bands, 2, kMaxBands) - 1;
        const size_t order = 2 * static_cast<size_t>(std::clamp(slope, 1, static_cast<int>(kMaxOrder / 2)));
        if (edges != edges_ || order != order_) smooth = false;
        dcTarget_ = gains[0];
        for (size_t i = 0; i < edges; ++i)
            fgTarget_[i] = std::exp(std::log(static_cast<double>(gains[i + 1]) / gains[i]) / (8.0 * static_cast<double>(order)));

        if (smooth) {
            const double r = 1.0 / static_cast<double>(rampSteps_);
            dcStep_ = std::exp(std::log(dcTarget_ / dc_) * r);
            for (size_t i = 0; i < edges_; ++i) fgStep_[i] = std::exp(std::log(fgTarget_[i] / fg_[i]) * r);
            front_ += (frontNext_ - front_) * static_cast<double>(stepPos_) / static_cast<double>(kStep);   // egy lépés közben
            rampLeft_ = rampSteps_;
            stepPos_ = 0;
            return;
        }

        constexpr double kPi = 3.14159265358979323846;
        edges_ = edges;
        order_ = order;
        rampSteps_ = static_cast<size_t>(std::max(1.0, std::round(kRampMs * 0.001 * fs / static_cast<double>(kStep))));
        for (size_t j = 0; j < order; ++j)
            c2_[j] = 2.0 * std::cos((2.0 * static_cast<double>(j) + 1.0) * kPi / (4.0 * static_cast<double>(order)));
        // A Nyquist fölé eső határ (a Flat görbe 24 kHz-ig megy) közvetlenül a Nyquist alá kerül, mint az LSP-nél
        for (size_t i = 0; i < edges; ++i)
            kf_[i] = 1.0 / std::tan(kPi * std::min(static_cast<double>(freqs[i]) / fs, 0.49));
        reset();
    }

    /** A szűrők memóriája üres; a folyamatban lévő szintváltás azonnal befejeződik. */
    void reset() {
        clearState();
        rampLeft_ = 0;
        stepPos_ = 0;
        dc_ = dcTarget_;
        for (size_t i = 0; i < edges_; ++i) fg_[i] = fgTarget_[i];
        frontNext_ = computeSections();
        front_ = frontNext_;
    }

    /** Csak a szűrők memóriája lesz üres (a hibaőr hívja). */
    void clearState() {
        const State zero = { V2::splat(0.0), V2::splat(0.0) };
        std::fill(state_, state_ + kMaxSections, zero);
    }

    /** Tart-e még a szintváltás. */
    bool ramping() const { return rampLeft_ > 0; }

    /** Helyben végzett sztereó feldolgozás. */
    void process(float* L, float* R, size_t n) {
        while (n > 0) {
            size_t m = std::min(n, kBlock);
            if (rampLeft_ > 0) {
                if (stepPos_ == 0) nextStep();
                m = std::min(m, kStep - stepPos_);
                const double inc = (frontNext_ - front_) / static_cast<double>(kStep);
                for (size_t i = 0; i < m; ++i)
                    buf_[i] = V2::set(L[i], R[i]) * V2::splat(front_ + inc * static_cast<double>(stepPos_ + i + 1));
                stepPos_ += m;
                if (stepPos_ == kStep) {
                    stepPos_ = 0;
                    front_ = frontNext_;
                    --rampLeft_;
                }
            } else {
                const V2 g = V2::splat(front_);
                for (size_t i = 0; i < m; ++i) buf_[i] = V2::set(L[i], R[i]) * g;
            }
            run(m);
            for (size_t i = 0; i < m; ++i) {
                L[i] = static_cast<float>(buf_[i].l());
                R[i] = static_cast<float>(buf_[i].r());
            }
            L += m;
            R += m;
            n -= m;
        }
        flushDenormals();
    }

private:
    static constexpr size_t kMaxUnique = kMaxEdges * kMaxOrder;   // különböző szakaszok
    static constexpr size_t kMaxSections = 2 * kMaxUnique;        // a polcok két azonos felével együtt
    static constexpr size_t kBlock = 512;                         // egyszerre ennyi mintán megy végig a sor (8 KB)
    static constexpr size_t kGroup = 4;                           // a csővezeték szélessége: 4 különböző = 8 szakasz

    /** A szintváltás következő lépése: új polcerősítések és együtthatók. */
    void nextStep() {
        if (rampLeft_ == 1) {   // az utolsó lépés pontosan a célérték
            dc_ = dcTarget_;
            for (size_t i = 0; i < edges_; ++i) fg_[i] = fgTarget_[i];
        } else {
            dc_ *= dcStep_;
            for (size_t i = 0; i < edges_; ++i) fg_[i] *= fgStep_[i];
        }
        frontNext_ = computeSections();
    }

    /**
     * Az együtthatók a mostani fg_ értékekből. @return a bemeneti szorzó (a legalsó sáv erősítése és a kiemelt b0-k).
     *
     * Egy szakasz analóg alakja, ahol s a határfrekvenciára torzított (kf-fel osztott) változó:
     *   számláló: 1/fg + c2·s + fg·s²,  nevező: fg + c2·s + s²/fg,  szorozva fg²-tel (így a határ alatt 1).
     */
    double computeSections() {
        double front = dc_;
        Section* out = sec_;
        for (size_t i = 0; i < edges_; ++i) {
            const double fg = fg_[i], rfg = 1.0 / fg, kf = kf_[i], kf2 = kf * kf, fg2 = fg * fg;
            const V2 p0 = V2::set(rfg, fg), p2 = V2::set(fg * kf2, rfg * kf2);   // l: számláló, r: nevező
            const V2 sum = p0 + p2, dif = V2::splat(2.0) * (p0 - p2);
            double num = 1.0, den = 1.0;
            for (size_t j = 0; j < order_; ++j) {
                const V2 p1 = V2::splat(c2_[j] * kf), s = sum + p1, inv = V2::splat(1.0) / s;
                const V2 c1 = dif * inv, c2 = (sum - p1) * inv;
                *out++ = { c1.l(), c2.l(), c1.r(), c2.r() };
                num *= s.l() * fg2;
                den *= s.r();
            }
            const double b0 = num / den;   // egy polc; a határon kettő van egymás után
            front *= b0 * b0;
        }
        return front;
    }

    void run(size_t m) {
        const size_t unique = edges_ * order_;   // mindig páros
        size_t s = 0;
        if (m + 1 >= 2 * kGroup) {
            for (; s + kGroup <= unique; s += kGroup) cascade<kGroup>(&sec_[s], &state_[2 * s], buf_, m);
        }
        if (m + 1 >= 4) {
            for (; s + 2 <= unique; s += 2) cascade<2>(&sec_[s], &state_[2 * s], buf_, m);
        }
        for (; s < unique; ++s) {
            single(sec_[s], state_[2 * s], buf_, m);
            single(sec_[s], state_[2 * s + 1], buf_, m);
        }
    }

    /** A lecsengő memória 1e-30 alatt nulla (a DspScope FTZ/DAZ-ja mellett is, platformtól függetlenül). */
    void flushDenormals() {
        const auto tiny = [](V2 v) {
            const double l = v.l(), r = v.r();
            return V2::set(std::fabs(l) < 1e-30 ? 0.0 : l, std::fabs(r) < 1e-30 ? 0.0 : r);
        };
        for (size_t k = 0; k < 2 * edges_ * order_; ++k) state_[k] = { tiny(state_[k].z1), tiny(state_[k].z2) };
    }

    size_t edges_ = 0, order_ = 0;
    double c2_[kMaxOrder] = {};                              // 2·cos(…): a Butterworth-szakaszok csillapítása
    double kf_[kMaxEdges] = {};                              // 1 / tan(π·f / fs)
    double fg_[kMaxEdges] = {}, fgTarget_[kMaxEdges] = {}, fgStep_[kMaxEdges] = {};   // polcerősítés (g_i+1 / g_i)^(1 / 8n)
    double dc_ = 1.0, dcTarget_ = 1.0, dcStep_ = 1.0;        // a legalsó sáv erősítése
    double front_ = 1.0, frontNext_ = 1.0;                   // bemeneti szorzó: a mostani és a lépés végi
    size_t rampSteps_ = 1, rampLeft_ = 0, stepPos_ = 0;
    Section sec_[kMaxUnique] = {};
    State state_[kMaxSections] = {};
    V2 buf_[kBlock] = {};
};

} // namespace ee_analyzer::ee::loudiir
