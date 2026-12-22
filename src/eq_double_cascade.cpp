/**
 * @file eq_double_cascade.cpp
 * @brief Az EQ kétszeres pontosságú, sztereó SIMD biquad-kaszkádja (leírás: eq_double_cascade.hpp).
 *
 * Külön fordítási egység, mert -ffp-contract=off kell hozzá (CMakeLists.txt): FMA-összevonással a kerekítés, és így a
 * kimenet utasításkészletenként más lenne.
 */
#include "eq_double_cascade.hpp"

#include "loudness_iir.hpp"   // V2: két double egy regiszterben (SSE2 / NEON / két double)

#include <algorithm>
#include <cmath>
#include <type_traits>

// AVX futásidejű választással: x86-64, GCC vagy clang. A MinGW GCC kimarad (a 32 bájtos veremigazítása Windowson hibás).
#if defined(__x86_64__) && (defined(__clang__) || (defined(__GNUC__) && !defined(__MINGW32__)))
#include <immintrin.h>
#define AQ_EQ_AVX 1
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define AQ_EQ_INLINE __forceinline
#define AQ_EQ_NOINLINE __declspec(noinline)
#else
#define AQ_EQ_INLINE inline __attribute__((always_inline))
#define AQ_EQ_NOINLINE __attribute__((noinline))
#endif

namespace ee_analyzer::ee::eqdbl {
namespace {

/** Egy csatorna szakaszai a kernelnek; sec == nullptr: a csatorna itt nem dolgozik. */
struct Lane {
    const Section* sec = nullptr;
    double* d0 = nullptr;
    double* d1 = nullptr;
};

// ------------------------------------------------------------ utak az alap utasításkészleten

/** Két double, SIMD-típus nélkül. */
struct Pair {
    double a, b;
    friend Pair operator+(Pair p, Pair q) { return { p.a + q.a, p.b + q.b }; }
    friend Pair operator*(Pair p, Pair q) { return { p.a * q.a, p.b * q.b }; }
};

struct ScalarPath {
    using V = Pair;
    static constexpr size_t kSections = 1;
    static V zero() { return { 0.0, 0.0 }; }
    static V coef(const Section* const* c, double Section::*f) { return { c[0]->*f, c[1]->*f }; }
    static V gather(const double* const* p) { return { *p[0], *p[1] }; }
    static void scatter(V v, double* const* p) { *p[0] = v.a; *p[1] = v.b; }
    static V first(const double* x, V) { return { x[0], x[1] }; }
    static V shift(V prev, V) { return prev; }
    static V select(V old, V neu, bool on, bool) { return on ? neu : old; }
    template <size_t> static void store(double* x, V v) { x[0] = v.a; x[1] = v.b; }
};

struct Simd2Path {
    using V = loudiir::V2;
    static constexpr size_t kSections = 1;
    static V zero() { return V::splat(0.0); }
    static V coef(const Section* const* c, double Section::*f) { return V::set(c[0]->*f, c[1]->*f); }
    static V gather(const double* const* p) { return V::set(*p[0], *p[1]); }
    static void scatter(V v, double* const* p) { *p[0] = v.l(); *p[1] = v.r(); }
    static V shift(V prev, V) { return prev; }
    static V select(V old, V neu, bool on, bool) { return on ? neu : old; }
#if defined(AQ_LOUD_SIMD_SSE2)
    static V first(const double* x, V) { return { _mm_loadu_pd(x) }; }
    template <size_t> static void store(double* x, V v) { _mm_storeu_pd(x, v.v); }
#elif defined(AQ_LOUD_SIMD_NEON)
    static V first(const double* x, V) { return { vld1q_f64(x) }; }
    template <size_t> static void store(double* x, V v) { vst1q_f64(x, v.v); }
#else
    static V first(const double* x, V) { return V::set(x[0], x[1]); }
    template <size_t> static void store(double* x, V v) { x[0] = v.l(); x[1] = v.r(); }
#endif
};

namespace base {
#define AQ_EQ_TARGET
#include "eq_double_cascade_kernel.inl"
#undef AQ_EQ_TARGET
} // namespace base

// ------------------------------------------------------------ AVX: egy regiszterben két szakasz, mindkét csatornán

#if defined(AQ_EQ_AVX)
namespace avx {
#define AQ_EQ_TARGET __attribute__((target("avx")))   // FMA nélkül: az összevonás eleve lehetetlen

struct V4 {
    __m256d v;
    AQ_EQ_TARGET AQ_EQ_INLINE friend V4 operator+(V4 a, V4 b) { return { _mm256_add_pd(a.v, b.v) }; }
    AQ_EQ_TARGET AQ_EQ_INLINE friend V4 operator*(V4 a, V4 b) { return { _mm256_mul_pd(a.v, b.v) }; }
};

struct Simd4Path {
    using V = V4;
    static constexpr size_t kSections = 2;
    AQ_EQ_TARGET AQ_EQ_INLINE static V zero() { return { _mm256_setzero_pd() }; }
    AQ_EQ_TARGET AQ_EQ_INLINE static V coef(const Section* const* c, double Section::*f) {
        return { _mm256_setr_pd(c[0]->*f, c[1]->*f, c[2]->*f, c[3]->*f) };
    }
    AQ_EQ_TARGET AQ_EQ_INLINE static V gather(const double* const* p) { return { _mm256_setr_pd(*p[0], *p[1], *p[2], *p[3]) }; }
    AQ_EQ_TARGET AQ_EQ_INLINE static void scatter(V v, double* const* p) {
        const __m128d lo = _mm256_castpd256_pd128(v.v), hi = _mm256_extractf128_pd(v.v, 1);
        _mm_storel_pd(p[0], lo);
        _mm_storeh_pd(p[1], lo);
        _mm_storel_pd(p[2], hi);
        _mm_storeh_pd(p[3], hi);
    }
    /** Az első regiszter bemenete: a minta és a saját első szakaszának előző kimenete. */
    AQ_EQ_TARGET AQ_EQ_INLINE static V first(const double* x, V cur) {
        return { _mm256_insertf128_pd(_mm256_castpd128_pd256(_mm_loadu_pd(x)), _mm256_castpd256_pd128(cur.v), 1) };
    }
    /** Az előző regiszter második és a saját első szakaszának előző kimenete. */
    AQ_EQ_TARGET AQ_EQ_INLINE static V shift(V prev, V cur) { return { _mm256_permute2f128_pd(prev.v, cur.v, 0x21) }; }
    AQ_EQ_TARGET AQ_EQ_INLINE static V select(V old, V neu, bool a, bool b) {
        if (a && b) return neu;
        if (a) return { _mm256_blend_pd(neu.v, old.v, 0xC) };
        if (b) return { _mm256_blend_pd(old.v, neu.v, 0xC) };
        return old;
    }
    /** A regiszter Which-edik szakaszának kimenete. */
    template <size_t Which>
    AQ_EQ_TARGET AQ_EQ_INLINE static void store(double* x, V v) {
        if constexpr (Which == 0) _mm_storeu_pd(x, _mm256_castpd256_pd128(v.v));
        else _mm_storeu_pd(x, _mm256_extractf128_pd(v.v, 1));
    }
};

#include "eq_double_cascade_kernel.inl"
#undef AQ_EQ_TARGET
} // namespace avx
#endif

Path detect() {
#if defined(AQ_EQ_AVX)
    __builtin_cpu_init();
    if (__builtin_cpu_supports("avx")) return Path::kSimd4;
#endif
    return Path::kSimd2;
}

// A program indulásakor dől el, hogy a valós idejű szálon ne kelljen vizsgálni. Addig 0 (kAuto): a process() ezt SSE2 /
// NEON útként kezeli.
const Path g_best = detect();

void range(Path path, const Lane& l, const Lane& r, size_t s, size_t e, double* x, size_t m) {
#if defined(AQ_EQ_AVX)
    if (path == Path::kSimd4) return avx::range<avx::Simd4Path>(l, r, s, e, x, m);
#endif
    if (path == Path::kScalar) return base::range<ScalarPath>(l, r, s, e, x, m);
    base::range<Simd2Path>(l, r, s, e, x, m);
}

/** Egy csatorna szakaszonként sorosan. */
void sequential(const Channel& c, double* x, size_t m) {
    for (size_t i = 0; i < m; ++i) x[i] = c.in[i];
    for (size_t s = 0; s < c.n; ++s) {
        const Section q = c.sec[s];
        double d0 = c.d0[s], d1 = c.d1[s];
        for (size_t i = 0; i < m; ++i) {
            const double in = x[i], y = q.b0 * in + d0;
            d0 = q.b1 * in + q.a1 * y + d1;
            d1 = q.b2 * in + q.a2 * y;
            x[i] = y;
        }
        c.d0[s] = d0;
        c.d1[s] = d1;
    }
    for (size_t i = 0; i < m; ++i) c.out[i] = static_cast<float>(x[i]);
}

void flushDenormals(const Channel& c) {
    for (size_t k = 0; k < c.n; ++k) {
        if (std::fabs(c.d0[k]) < 1e-30) c.d0[k] = 0.0;
        if (std::fabs(c.d1[k]) < 1e-30) c.d1[k] = 0.0;
    }
}

} // namespace

bool pathSupported(Path p) { return p != Path::kSimd4 || g_best == Path::kSimd4; }
Path bestPath() { return g_best; }

void process(const Channel& l, const Channel* r, double* work, size_t m, Path path) {
    if (m == 0) return;
    if (path == Path::kAuto || !pathSupported(path)) path = g_best;
    if (path == Path::kSequential) {
        sequential(l, work, m);
        flushDenormals(l);
        if (r) {
            sequential(*r, work, m);
            flushDenormals(*r);
        }
        return;
    }

    const auto store = [&](const Channel& c, size_t lane) {
        for (size_t i = 0; i < m; ++i) c.out[i] = static_cast<float>(work[2 * i + lane]);
    };
    const Lane none, laneL{ l.sec, l.d0, l.d1 };
    if (!r) {
        for (size_t i = 0; i < m; ++i) {
            work[2 * i] = l.in[i];
            work[2 * i + 1] = 0.0;
        }
        range(path, laneL, none, 0, l.n, work, m);
        store(l, 0);
        flushDenormals(l);
        return;
    }

    for (size_t i = 0; i < m; ++i) {
        work[2 * i] = l.in[i];
        work[2 * i + 1] = r->in[i];
    }
    const Lane laneR{ r->sec, r->d0, r->d1 };
    const size_t both = std::min(l.n, r->n);
    range(path, laneL, laneR, 0, both, work, m);
    // A kevesebb szakaszú csatorna itt kész: a kimenete azonnal kiíródik, a hosszabbik egyedül megy tovább
    if (l.n <= both) store(l, 0);
    if (r->n <= both) store(*r, 1);
    if (l.n > both) {
        range(path, laneL, none, both, l.n, work, m);
        store(l, 0);
    } else if (r->n > both) {
        range(path, none, laneR, both, r->n, work, m);
        store(*r, 1);
    }
    flushDenormals(l);
    flushDenormals(*r);
}

} // namespace ee_analyzer::ee::eqdbl
