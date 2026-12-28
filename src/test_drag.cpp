/**
 * @file test_drag.cpp
 * @brief Csúszkák húzása szóló hang közben, a valódi láncon: nem kattanhat, és a hang nem maradhat ki.
 *
 * A mérő a bejáró próba mérőjének (tests/live/bejaro, mero.py Kattanas és kiesesek) C++-os megfelelője: ugyanazok a jelek,
 * ugyanaz a küszöb (a kattanás legfeljebb −66 dB a hanghoz képest). A felület helyett a teszt küldi az új értékeket, 25
 * ms-onként; a lánc a következő blokk elején veszi át őket, mint a motorban.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "aether_chain.hpp"
#include "src_fft64.hpp"

using namespace ee_analyzer;

static std::atomic<long> g_allocs{ 0 };
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t n) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static int g_ok = 0;
static int g_fail = 0;
#define CHECK(cond, ...)                                                                        \
    do {                                                                                        \
        const bool ok_ = (cond);                                                                \
        std::printf(ok_ ? "  [OK]   " : "  [HIBA] ");                                           \
        std::printf(__VA_ARGS__);                                                               \
        std::printf("\n");                                                                      \
        ok_ ? ++g_ok : ++g_fail;                                                                \
    } while (0)

using Vec = std::vector<float>;
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kSr = 48000;

static double toDb(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }

// ------------------------------------------------------------------ jelek (jel.py)

struct Jel {
    std::vector<double> l, r;   // a hangok frekvenciája csatornánként
    double csucs;
};
static const Jel kHuzo{ { 61, 163, 401, 1109, 2903, 6101, 9203 }, { 67, 173, 431, 1181, 3109, 6311, 9511 }, 0.16 };
static const Jel kMely{ { 110 }, { 331 }, 0.16 };
static const Jel kMelyHalk{ { 110 }, { 331 }, 0.02 };   // nagy erősítésnél se érje el a kimenet a ±1,0-t
static const Jel kKozep{ { 443 }, { 1259 }, 0.16 };
static const Jel kHangos{ { 421.875 }, { 1265.625 }, 0.5 };   // 1024 mintánként ismétlődik: lásd tobblet()

static Vec hang(const std::vector<double>& f, double csucs, size_t n) {
    constexpr size_t kIsm = 8 * kSr;   // ennyi mintánként minden jel (a nyolcad Hz-es frekvenciák is) pontosan ismétlődik
    const size_t len = std::min(n, kIsm);
    std::vector<double> p(len);
    for (size_t k = 0; k < f.size(); ++k)
        for (size_t i = 0; i < len; ++i) p[i] += std::sin(2.0 * kPi * f[k] * static_cast<double>(i) / static_cast<double>(kSr) + 2.4 * static_cast<double>(k * k + 1));
    double m = 0.0;
    for (double v : p) m = std::max(m, std::fabs(v));
    Vec x(n);
    for (size_t i = 0; i < n; ++i) x[i] = static_cast<float>(p[i % kIsm] * csucs / m);
    return x;
}

// ------------------------------------------------------------------ a kattanás mérője (mero.py)

struct Kattanas {
    double csucs = -240.0;   // a legerősebb rövid, szélessávú kilengés a hanghoz képest (dB); küszöb: −66
    double fenek = -240.0;   // a hézagok zajfenekének emelkedése (dB); küszöb: −72
    int kieses = 0;          // legalább 1 ms-os csendek száma
    double kiesesMs = 0.0;   // a leghosszabb
    std::vector<double> hezag;   // a hangok közti hézagokban szóló jel ablakonként (256 mintánként), dBFS
    double szint = -240.0;       // a hang szintje, dBFS
    bool jo() const { return csucs <= -66.0 && fenek <= -72.0 && kieses == 0; }
};

static Kattanas merj(const Vec& L, const Vec& R, size_t from, const Jel& jel) {
    constexpr size_t N = 2048, H = 256, kFel = 14;
    static const srcconv::fft64::RealFft fft(N);
    Kattanas k;
    std::vector<double> win(N);
    double ws = 0.0;
    for (size_t i = 0; i < N; ++i) ws += win[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(N - 1));
    std::vector<size_t> szabad;
    for (size_t b = 0; b <= N / 2; ++b) {
        const double f = static_cast<double>(b * kSr) / static_cast<double>(N);
        bool jo = f > 300.0 && f < 22500.0;
        for (const auto* v : { &jel.l, &jel.r })
            for (double h : *v) jo = jo && std::fabs(f - h) > std::max(330.0, 0.03 * h);
        if (jo) szabad.push_back(b);
    }
    const size_t B = szabad.size(), n = (L.size() - from - N) / H + 1;
    k.hezag.assign(n, -240.0);
    double szint = -240.0;
    for (const Vec* x : { &L, &R }) {
        double s = 0.0;
        for (size_t i = from; i < x->size(); ++i) s += static_cast<double>((*x)[i]) * (*x)[i];
        szint = std::max(szint, toDb(std::sqrt(s / static_cast<double>(x->size() - from))));
    }
    k.szint = szint;
    const double zaj = std::pow(10.0, (szint - 130.0) / 10.0);
    std::vector<double> buf(N), P(n * B), sor(B), kerul(2 * kFel + 1), fenek(n), q(n);
    std::vector<srcconv::fft64::ComplexT<double>> S(N / 2 + 1);
    for (const Vec* x : { &L, &R }) {
        for (size_t t = 0; t < n; ++t) {
            for (size_t i = 0; i < N; ++i) buf[i] = static_cast<double>((*x)[from + t * H + i]) * win[i];
            fft.forward(buf.data(), S.data());
            for (size_t b = 0; b < B; ++b) {
                const auto& c = S[szabad[b]];
                P[t * B + b] = (c.r * c.r + c.i * c.i) * 4.0 / (ws * ws);
            }
        }
        for (size_t t = 0; t < n; ++t) {
            double ossz = 0.0;
            for (size_t b = 0; b < B; ++b) ossz += P[t * B + b];
            k.hezag[t] = std::max(k.hezag[t], 10.0 * std::log10(std::max(ossz / 3.0, 1e-30)));
            double tobb = 0.0;
            size_t db = 0;
            for (size_t b = 0; b < B; ++b) {
                for (size_t j = 0; j <= 2 * kFel; ++j) {   // a felvétel szélein tükrözve
                    const long at = static_cast<long>(t + j) - static_cast<long>(kFel), last = static_cast<long>(n) - 1;
                    kerul[j] = P[static_cast<size_t>(at < 0 ? -at : at > last ? 2 * last - at : at) * B + b];
                }
                std::nth_element(kerul.begin(), kerul.begin() + kFel, kerul.end());
                const double m = kerul[kFel], p = P[t * B + b];
                if (p > 6.0 * (m + zaj)) { tobb += p - m; ++db; }
            }
            if (static_cast<double>(db) > 0.1 * static_cast<double>(B)) k.csucs = std::max(k.csucs, 10.0 * std::log10(std::max(tobb / 3.0, 1e-30)) - szint);
            std::copy(P.begin() + static_cast<long>(t * B), P.begin() + static_cast<long>((t + 1) * B), sor.begin());
            std::nth_element(sor.begin(), sor.begin() + static_cast<long>(B / 4), sor.end());
            fenek[t] = sor[B / 4];
        }
        const auto kozep = [&](size_t a, size_t b) {
            q.assign(fenek.begin() + static_cast<long>(a), fenek.begin() + static_cast<long>(b));
            std::nth_element(q.begin(), q.begin() + static_cast<long>(q.size() / 2), q.end());
            return q[q.size() / 2];
        };
        const size_t e = static_cast<size_t>(0.3 * kSr) / H;
        const double nyugodt = std::max(kozep(0, e), kozep(n - e, n));
        for (double f : fenek)
            if (f > 6.0 * (nyugodt + zaj / static_cast<double>(B))) k.fenek = std::max(k.fenek, 10.0 * std::log10(std::max(f * static_cast<double>(B) / 3.0, 1e-30)) - szint);
    }
    for (size_t i = from + 1, run = 0; i < L.size(); ++i) {
        run = L[i] == L[i - 1] && R[i] == R[i - 1] ? run + 1 : 0;
        if (run == kSr / 1000) ++k.kieses;
        if (run >= kSr / 1000) k.kiesesMs = std::max(k.kiesesMs, 1000.0 * static_cast<double>(run) / static_cast<double>(kSr));
    }
    return k;
}

// ------------------------------------------------------------------ húzások

using Allit = std::function<void(ParamData&, float)>;

struct Huzas {
    std::string nev;
    ParamData alap;
    Allit allit;      // a csúszka értéke -> beállítás
    float tol, ig;
    Jel jel = kHuzo;
    bool munkas = false;      // a lánc háttérszálával (lineáris fázisú EQ, Mono FIR)
    double utana = 0.6;
    double turesDb = -100.0;  // húzás után az álló beállítással indított lánchoz képest (0: nem vetjük össze)
    bool log = false;         // mértani skála
    bool allohoz = false;     // a Limiter szabályozása: a húzás legfeljebb annyit tehet a hang mellé, mint ugyanott az álló beállítás
};

static ParamData be(uint32_t flags) {
    ParamData d = transparentParams();
    d.flags = flags;
    return d;
}

struct Eredmeny {
    Kattanas k;
    double elter = -240.0;     // a húzás után az álló lánctól, dBFS
    double tullepes = -240.0;  // Limiter: a kimenet a mindenkori küszöb fölött (dB)
    long foglalas = 0;
};

static float ertek(const Huzas& h, double u) {
    if (h.log) return static_cast<float>(h.tol * std::pow(static_cast<double>(h.ig) / h.tol, u));
    return static_cast<float>(h.tol + (h.ig - h.tol) * u);
}

static Eredmeny huzz(const Huzas& h, size_t blokk) {
    constexpr size_t kElo = 72000, kNyug = 19200, kHuz = 57600, kLepes = 1200;
    const size_t t0 = kElo + kNyug, n = t0 + kHuz + static_cast<size_t>(h.utana * kSr) + 14400;
    Vec L = hang(h.jel.l, h.jel.csucs, n), R = hang(h.jel.r, h.jel.csucs, n), Ls = L, Rs = R;
    ParamData d = h.alap;
    h.allit(d, ertek(h, 0.0));
    auto c = std::make_unique<AetherChain>();
    c->setSampleRate(kSr);
    if (h.munkas) c->startWorker();
    c->applyParamsRT(d);
    Eredmeny e;
    double most = -1.0;
    std::vector<std::pair<size_t, float>> thr;   // a Limiter küszöbe, a változások helyével
    thr.reserve(1024);
    thr.push_back({ 0, d.limThresholdDb });
    for (size_t i = 0; i < n; i += blokk) {
        const long a0 = g_allocs.load();
        if (i >= t0) {
            const double u = std::min(1.0, static_cast<double>((i - t0) / kLepes * kLepes) / static_cast<double>(kHuz));
            if (u != most) {
                most = u;
                h.allit(d, ertek(h, u));
                c->applyParamsRT(d);
                thr.push_back({ i, d.limThresholdDb });
            }
        }
        if (!h.munkas) e.foglalas -= a0;
        c->process(&L[i], &R[i], std::min(blokk, n - i));
        if (!h.munkas) e.foglalas += g_allocs.load();
        if (h.munkas) c->waitIdle();
    }
    if (h.munkas) c->stopWorker();
    e.k = merj(L, R, kElo, h.jel);
    if (d.has(kFlagLimiter) && !d.limGainBoost) {
        for (size_t i = kElo, k = 0; i < n; ++i) {
            while (k + 1 < thr.size() && thr[k + 1].first + 2880 <= i) ++k;
            float t = -200.0f;
            for (size_t j = k; j < thr.size() && thr[j].first <= i; ++j) t = std::max(t, thr[j].second);
            e.tullepes = std::max(e.tullepes, toDb(std::max(std::fabs(L[i]), std::fabs(R[i]))) - t - d.limOutputGainDb);
        }
    }
    if (h.turesDb < 0.0) {
        auto s = std::make_unique<AetherChain>();
        s->setSampleRate(kSr);
        if (h.munkas) s->startWorker();
        s->applyParamsRT(d);
        if (h.munkas) s->waitIdle();
        for (size_t i = 0; i < n; i += blokk) s->process(&Ls[i], &Rs[i], std::min(blokk, n - i));
        double m = 0.0;
        for (size_t i = n - 9600; i < n; ++i) m = std::max(m, static_cast<double>(std::max(std::fabs(L[i] - Ls[i]), std::fabs(R[i] - Rs[i]))));
        e.elter = toDb(m);
    }
    return e;
}

/**
 * Az LSP limiter a csúcsokat hívásonként keresi, ezért az erősítése álló beállításnál is ingadozik (a blokk ritmusában, a hanghoz
 * képest akár −25 dB-lel), és ez a beállítással együtt változik. A húzás kattanása az, ami ezen felül van: ablakonként a hézagokban
 * szóló jel, a csúszka ugyanazon a pontján (±8 %) álló beállítással mérthez képest. @return a legnagyobb többlet dB-ben
 */
static double tobblet(Huzas h, size_t blokk, const Kattanas& huzva) {
    constexpr int kPont = 24;
    constexpr size_t kHossz = 62400, kTol = 19200;
    double allo[kPont + 1];
    for (int p = 0; p <= kPont; ++p) {
        Vec L = hang(h.jel.l, h.jel.csucs, kHossz), R = hang(h.jel.r, h.jel.csucs, kHossz);
        ParamData d = h.alap;
        h.allit(d, ertek(h, static_cast<double>(p) / kPont));
        auto c = std::make_unique<AetherChain>();
        c->setSampleRate(kSr);
        c->applyParamsRT(d);
        for (size_t i = 0; i < kHossz; i += blokk) c->process(&L[i], &R[i], std::min(blokk, kHossz - i));
        const Kattanas k = merj(L, R, kTol, h.jel);
        allo[p] = *std::max_element(k.hezag.begin(), k.hezag.end());
    }
    double m = -240.0;
    for (size_t t = 0; t < huzva.hezag.size(); ++t) {
        const double u = std::clamp((static_cast<double>(t * 256 + 1024) - 19200.0) / 57600.0, 0.0, 1.0);
        double a = huzva.szint - 72.0;   // ennél halkabb nem számít
        for (int p = 0; p <= kPont; ++p)
            if (std::fabs(static_cast<double>(p) / kPont - u) <= 0.08) a = std::max(a, allo[p]);
        m = std::max(m, huzva.hezag[t] - a);
    }
    return m;
}

static void probald(const std::vector<Huzas>& lista) {
    for (const Huzas& h : lista) {
        Eredmeny r[2];
        const size_t blokk[2] = { 256, 1024 };
        for (int b = 0; b < 2; ++b) r[b] = huzz(h, blokk[b]);
        if (h.allohoz) {
            const double t[2] = { tobblet(h, blokk[0], r[0].k), tobblet(h, blokk[1], r[1].k) };
            CHECK(t[0] < 3.5 && t[1] < 3.5 && r[0].k.kieses + r[1].k.kieses == 0 && r[0].foglalas + r[1].foglalas == 0 && std::max(r[0].tullepes, r[1].tullepes) < 0.05,
                  "%-34s az álló beállításhoz képest %+6.1f / %+6.1f dB (kattanás %7.1f / %7.1f dB), kiesés %d / %d, a küszöb fölött %.2f dB", h.nev.c_str(), t[0], t[1], r[0].k.csucs, r[1].k.csucs,
                  r[0].k.kieses, r[1].k.kieses, std::max({ 0.0, r[0].tullepes, r[1].tullepes }));
            continue;
        }
        const auto jo = [&](const Eredmeny& e) {
            return e.k.jo() && e.foglalas == 0 && (h.turesDb >= 0.0 || e.elter < h.turesDb) && e.tullepes < 0.05;
        };
        CHECK(jo(r[0]) && jo(r[1]),
              "%-34s kattanás %7.1f / %7.1f dB, zajfenék %7.1f / %7.1f dB, kiesés %d / %d (%.1f / %.1f ms), utána az álló lánctól %7.1f / %7.1f dBFS%s%s", h.nev.c_str(),
              r[0].k.csucs, r[1].k.csucs, r[0].k.fenek, r[1].k.fenek, r[0].k.kieses, r[1].k.kieses, r[0].k.kiesesMs, r[1].k.kiesesMs, r[0].elter, r[1].elter,
              r[0].foglalas + r[1].foglalas ? ", FOGLAL" : "", std::max(r[0].tullepes, r[1].tullepes) >= 0.05 ? ", TÚLLÉPI A KÜSZÖBÖT" : "");
    }
}
static ParamData eqAlap(int mode, float hz = 1000.0f, float db = 6.0f, float q = 2.0f) {
    ParamData d = be(kFlagEq);
    d.eqMode = mode;
    d.numBands = 3;
    d.bands[0].freq = 90.0f; d.bands[0].gainDb = 3.0f; d.bands[0].q = 1.0f;
    d.bands[1].freq = hz; d.bands[1].gainDb = db; d.bands[1].q = q;
    d.bands[2].freq = 8000.0f; d.bands[2].gainDb = -3.0f; d.bands[2].q = 1.5f;
    return d;
}

static std::vector<Huzas> eqLista() {
    std::vector<Huzas> v;
    static const char* mod[4] = { "IIR", "FIR", "FFT", "SPM" };
    for (int m = 0; m < 4; ++m)
        for (int w = 0; w < (m ? 2 : 1); ++w) {
            const std::string n = std::string("EQ ") + mod[m] + (w ? ", háttérszállal: " : ": ");
            const double t = m ? 1.0 : 0.6;
            // A lineáris fázisú kernel az átmenet után kerethatáron, más fázisban áll be: az álló lánccal az SPM nem vethető össze mintára
            const double e = m == 3 ? 0.0 : -90.0;
            v.push_back({ n + "erősítés", eqAlap(m), [](ParamData& d, float x) { d.bands[1].gainDb = x; }, -18.0f, 11.0f, kHuzo, w != 0, t, e });
            v.push_back({ n + "frekvencia", eqAlap(m), [](ParamData& d, float x) { d.bands[1].freq = x; }, 80.0f, 6000.0f, kHuzo, w != 0, t, e, true });
            v.push_back({ n + "Q", eqAlap(m), [](ParamData& d, float x) { d.bands[1].q = x; }, 0.5f, 12.0f, kHuzo, w != 0, t, e, true });
        }
    ParamData x4 = eqAlap(0);
    x4.eqDecramp = 3;
    v.push_back({ "EQ IIR, decramp x4: erősítés", x4, [](ParamData& d, float x) { d.bands[1].gainDb = x; }, -18.0f, 11.0f, kHuzo, false, 0.6, -90.0 });
    v.push_back({ "EQ preamp", eqAlap(0), [](ParamData& d, float x) { d.preampDb = x; }, -18.0f, 6.0f, kHuzo, false, 0.6, -90.0 });
    // A felület automatikus preampja: 0 dB fölötti erősítésnél a preamp a mínuszba megy, és vele együtt bekapcsol a Limiter
    v.push_back({ "EQ, auto preamp és Limiter be", eqAlap(0), [](ParamData& d, float x) {
        d.bands[1].gainDb = x;
        d.preampDb = -std::max(0.0f, x - 3.0f);
        d.set(kFlagLimiter, d.preampDb < 0.0f);
    }, -6.0f, 12.0f, kHuzo, false, 0.6, -90.0 });
    v.push_back({ "EQ, auto preamp és Limiter ki", eqAlap(0), [](ParamData& d, float x) {
        d.bands[1].gainDb = x;
        d.preampDb = -std::max(0.0f, x - 3.0f);
        d.set(kFlagLimiter, d.preampDb < 0.0f);
    }, 12.0f, -6.0f, kHuzo, false, 0.6, -90.0 });
    return v;
}

static std::vector<Huzas> stereoLista() {
    const ParamData d = be(kFlagStereoTools);
    ParamData sc = d;
    sc.stSoftclip = 1;
    return {
        { "Stereo: alap", d, [](ParamData& p, float x) { p.stStereoBase = x; }, -1, 1 },
        { "Stereo: fázis", d, [](ParamData& p, float x) { p.stStereoPhase = x; }, 0, 360 },
        { "Stereo: késleltetés", d, [](ParamData& p, float x) { p.stDelayMs = x; }, -20, 20 },
        { "Stereo: középső szint", d, [](ParamData& p, float x) { p.stMlevDb = x; }, -18, 11 },
        { "Stereo: középső panoráma", d, [](ParamData& p, float x) { p.stMpan = x; }, -1, 1 },
        { "Stereo: oldalsó szint", d, [](ParamData& p, float x) { p.stSlevDb = x; }, -18, 11 },
        { "Stereo: oldalsó balansz", d, [](ParamData& p, float x) { p.stSbal = x; }, -1, 1 },
        { "Stereo: bemeneti balansz", d, [](ParamData& p, float x) { p.stBalanceIn = x; }, -1, 1 },
        { "Stereo: kimeneti balansz", d, [](ParamData& p, float x) { p.stBalanceOut = x; }, -1, 1 },
        { "Stereo: dry", d, [](ParamData& p, float x) { p.stDryDb = x; }, -28, 2 },
        { "Stereo: wet", d, [](ParamData& p, float x) { p.stWetDb = x; }, -28, 2 },
        { "Stereo: bemeneti erősítés", d, [](ParamData& p, float x) { p.stInputGainDb = x; }, -18, 11 },
        { "Stereo: kimeneti erősítés", d, [](ParamData& p, float x) { p.stOutputGainDb = x; }, -18, 11 },
        { "Stereo: lágy vágás szintje", sc, [](ParamData& p, float x) { p.stScLevel = x; }, 1, 50, kKozep },
    };
}

static std::vector<Huzas> limiterLista() {
    const ParamData d = be(kFlagLimiter);
    ParamData k = d, a = d, b = d;
    k.limThresholdDb = a.limThresholdDb = -12.0f;
    a.limAlr = 1;
    b.limGainBoost = 1;
    // A Limiter erősítése a blokkok csúcsaiból áll össze, ezért a húzás utáni kimenet csak a túl nem vezérelt jelen vethető össze
    return {
        { "Limiter: küszöb", d, [](ParamData& p, float x) { p.limThresholdDb = x; }, -28.8f, 0, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: küszöb, vissza", d, [](ParamData& p, float x) { p.limThresholdDb = x; }, 0, -28.8f, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: küszöb, Gain Boost", b, [](ParamData& p, float x) { p.limThresholdDb = x; }, -1, -24, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: felfutás", k, [](ParamData& p, float x) { p.limAttackMs = x; }, 0.25f, 20, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: lecsengés", k, [](ParamData& p, float x) { p.limReleaseMs = x; }, 0.25f, 20, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: sztereó csatolás", k, [](ParamData& p, float x) { p.limStereoLink = x; }, 0, 100, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: bemeneti erősítés", d, [](ParamData& p, float x) { p.limInputGainDb = x; }, -18, 11 },
        { "Limiter: kimeneti erősítés", d, [](ParamData& p, float x) { p.limOutputGainDb = x; }, -18, 11 },
        { "Limiter: ALR felfutás", a, [](ParamData& p, float x) { p.limAlrAttackMs = x; }, 0.1f, 200, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: ALR lecsengés", a, [](ParamData& p, float x) { p.limAlrReleaseMs = x; }, 10, 1000, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: ALR knee", a, [](ParamData& p, float x) { p.limAlrKneeDb = x; }, -12, 12, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: ALR knee simítás", a, [](ParamData& p, float x) { p.limAlrKneeSmoothDb = x; }, -48, 0, kHangos, false, 0.6, 0.0, false, true },
        { "Limiter: előretekintés", d, [](ParamData& p, float x) { p.limLookaheadMs = x; }, 2, 16 },
        { "Limiter: előretekintés, vissza", d, [](ParamData& p, float x) { p.limLookaheadMs = x; }, 16, 2 },
    };
}

static std::vector<Huzas> tobbiLista() {
    ParamData b = be(kFlagBass), bf, bg = b, lo = be(kFlagLoudness), fft, cf = be(kFlagCrossfeed), mo = be(kFlagMono), mf, os = be(kFlagOutStage);
    b.bassAmountDb = 6.0f;
    bf = b;
    bf.bassFloorActive = 1;
    lo.loudVolumeDb = -20.0f;
    lo.loudMode = 0;
    fft = lo;
    fft.loudMode = 5;
    mo.monoAmount = 100.0f;
    mf = mo;
    mf.monoMode = 1;
    return {
        { "Bass: mérték", b, [](ParamData& p, float x) { p.bassAmountDb = x; }, 0, 25, kMelyHalk },
        { "Bass: felharmonikusok", b, [](ParamData& p, float x) { p.bassHarmonics = x; }, 0.1f, 10, kMely },
        { "Bass: hatókör", b, [](ParamData& p, float x) { p.bassScopeHz = x; }, 10, 250, kMely },
        { "Bass: hatókör, vissza", b, [](ParamData& p, float x) { p.bassScopeHz = x; }, 250, 10, kMely },
        { "Bass: keverés", b, [](ParamData& p, float x) { p.bassBlend = x; }, -10, 10, kMely },
        { "Bass: alsó határ", bf, [](ParamData& p, float x) { p.bassFloorHz = x; }, 10, 120, kMely },
        { "Bass: bemeneti erősítés", bg, [](ParamData& p, float x) { p.bassInputGainDb = x; }, -18, 11 },
        { "Bass: kimeneti erősítés", bg, [](ParamData& p, float x) { p.bassOutputGainDb = x; }, -18, 11 },
        { "Loudness IIR: bemeneti erősítés", lo, [](ParamData& p, float x) { p.loudInputDb = x; }, -18, 11 },
        { "Loudness IIR: kimeneti erősítés", lo, [](ParamData& p, float x) { p.loudOutputDb = x; }, -18, 11 },
        { "Loudness FFT: bemeneti erősítés", fft, [](ParamData& p, float x) { p.loudInputDb = x; }, -18, 11 },
        { "Loudness FFT: kimeneti erősítés", fft, [](ParamData& p, float x) { p.loudOutputDb = x; }, -18, 11 },
        { "Csatornák: késleltetés, bal", os, [](ParamData& p, float x) { p.chDelayMs[0] = x; }, 0, 20 },
        { "Csatornák: késleltetés, jobb", os, [](ParamData& p, float x) { p.chDelayMs[1] = x; }, 20, 0 },
        { "Csatornák: szint, jobb", os, [](ParamData& p, float x) { p.chGainDb[1] = x; }, -21, 6 },
        { "Crossfeed: átvágás", cf, [](ParamData& p, float x) { p.crossfeedFcut = x; }, 300, 2000 },
        { "Crossfeed: áthallás", cf, [](ParamData& p, float x) { p.crossfeedFeedDb = x; }, 1, 15 },
        { "Mono: mérték", mo, [](ParamData& p, float x) { p.monoAmount = x; }, 0, 100, kMely },
        { "Mono: mérték, vissza", mo, [](ParamData& p, float x) { p.monoAmount = x; }, 100, 0, kMely },
        { "Mono: határfrekvencia", mo, [](ParamData& p, float x) { p.monoFreqHz = x; }, 40, 250, kMely },
        { "Mono FIR: mérték", mf, [](ParamData& p, float x) { p.monoAmount = x; }, 0, 100, kMely, true },
        { "Mono FIR: határfrekvencia", mf, [](ParamData& p, float x) { p.monoFreqHz = x; }, 40, 250, kMely, true, 1.0 },
    };
}

/** Mélyvágás IIR-ben és FIR-ben: húzás, egyetlen ugrás (a felület a csúszka elengedésekor is küld értéket), be- és kikapcsolás, módváltás. */
static std::vector<Huzas> melyLista() {
    std::vector<Huzas> v;
    for (int m = 0; m < 2; ++m) {
        const std::string n = m ? "Mélyvágás FIR: " : "Mélyvágás IIR: ";
        const double t = m ? 1.8 : 0.6;   // FIR-ben az új példány 15 Hz-en 0,7 s alatt telik meg
        ParamData d = be(0);
        d.subsonicMode = m;
        const Allit huz = [](ParamData& p, float x) { p.subsonicHz = static_cast<int32_t>(std::lround(x)); };
        const auto lepcso = [](int a, int b) { return [a, b](ParamData& p, float x) { p.subsonicHz = x < 0.5f ? a : b; }; };
        v.push_back({ n + "húzás", d, huz, 15, 55, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "húzás, vissza", d, huz, 55, 15, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "elengedés, 15-55 Hz", d, lepcso(15, 55), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "elengedés, 55-15 Hz", d, lepcso(55, 15), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "be", d, lepcso(0, 40), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "ki", d, lepcso(40, 0), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "20 Hz be", d, lepcso(0, 20), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "20 Hz ki", d, lepcso(20, 0), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "20-25 Hz", d, lepcso(20, 25), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "25-20 Hz", d, lepcso(25, 20), 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "ki és be", d, [](ParamData& p, float x) { p.subsonicHz = x > 0.1f && x < 0.6f ? 0 : 40; }, 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ n + "gyors ki-be", d, [](ParamData& p, float x) { p.subsonicHz = static_cast<int>(x * 48.0f + 0.5f) % 2 ? 0 : 40; }, 0, 1, kMely, m != 0, t, -90.0 });
        v.push_back({ m ? "Mélyvágás: FIR-ből IIR-be" : "Mélyvágás: IIR-ből FIR-be", d,
                      [m](ParamData& p, float x) { p.subsonicHz = 30; p.subsonicMode = x < 0.5f ? m : 1 - m; }, 0, 1, kMely, true, 1.8, -90.0 });
        if (m == 0) {   // a Mono A/B-je a mélyvágásra is hat: közben az eredeti jel szól
            ParamData ab = be(kFlagMono);
            ab.monoCompare = 1;
            v.push_back({ n + "húzás, A/B", ab, huz, 15, 55, kMely, false, 0.6, 0.0 });
        }
    }
    return v;
}

// ------------------------------------------------------------------ Magic Touch

/**
 * Hosszabb előzmény után, ötször egymás után: sokhangú jel 100 %-on (a beavatkozások kialakulnak), utána 0 %, és onnan húzás
 * 200 %-ra. A modul burkolói ilyenkor üresen indulnak, miközben a beavatkozások már a teljes mértékükön állnak.
 */
static void testMagicIndulas() {
    constexpr size_t kBlk = 1024;
    std::vector<double> fl, fr;
    for (int k = 0; k < 40; ++k) {
        fl.push_back(std::round(20.0 * std::pow(1000.0, k / 39.5)));
        fr.push_back(std::round(20.0 * std::pow(1000.0, (k + 0.5) / 39.5)));
    }
    const size_t elso = 6 * kSr / kBlk * kBlk, sok = 3 * kSr / kBlk * kBlk, huzo = kBlk * 164;   // 0 %: 1,6 s, húzás: 1,2 s, utána 0,7 s
    const Vec tl = hang(fl, 0.16, elso), tr = hang(fr, 0.16, elso), hl = hang(kHuzo.l, kHuzo.csucs, huzo), hr = hang(kHuzo.r, kHuzo.csucs, huzo);
    ParamData d = be(kFlagMagic);
    auto c = std::make_unique<AetherChain>();
    c->setSampleRate(kSr);
    c->startWorker();
    double csucs = -240.0, fenek = -240.0;
    int kieses = 0;
    for (int kor = 0; kor < 5; ++kor) {
        Vec L(tl.begin(), tl.begin() + static_cast<long>(kor ? sok : elso)), R(tr.begin(), tr.begin() + static_cast<long>(kor ? sok : elso));
        d.magicAmount = 100.0f;
        const auto blokk = [&](size_t i) {
            c->applyParamsRT(d);
            c->process(&L[i], &R[i], kBlk);
            std::this_thread::sleep_for(std::chrono::milliseconds(6));
        };
        for (size_t i = 0; i < L.size(); i += kBlk) blokk(i);
        L = hl;
        R = hr;
        for (size_t i = 0; i < huzo; i += kBlk) {
            d.magicAmount = static_cast<float>(std::round(200.0 * std::clamp((static_cast<double>(i) - 76800.0) / 57600.0, 0.0, 1.0)));
            blokk(i);
        }
        const Kattanas k = merj(L, R, 57600, kHuzo);
        csucs = std::max(csucs, k.csucs);
        fenek = std::max(fenek, k.fenek);
        kieses += k.kieses;
    }
    c->stopWorker();
    // Szigorúbb határ: bemelegítés nélkül itt −71 dB, az élő motoron ugyanez −52 dB volt
    CHECK(csucs <= -90.0 && fenek <= -72.0 && kieses == 0, "%-34s kattanás %7.1f dB, zajfenék %7.1f dB, kiesés %d", "Magic Touch: 0-200 %, öt kör", csucs, fenek, kieses);
}
/** A Magic Touch a jelhez igazodik: előbb 5 s-ig 100 %-on szól (a háttérszál elemez), utána jön a húzás 0 %-ra és vissza. */
static void testMagic() {
    std::printf("[Magic Touch] Mérték: 0 %%-ra és onnan vissza\n");
    constexpr size_t kBlk = 1024;
    static const char* nevek[4] = { "Magic Touch: 100-0-100 %", "Magic Touch: ki és be", "Magic Touch, Meleg: 100-0-100 %", "Magic Touch, Fényes: 100-0-100 %" };
    const size_t t0 = 5 * kSr, le = t0 + 72000, t1 = le + 48000, fel = t1 + 57600, n = fel + 48000;
    for (int w = 0; w < 4; ++w) {   // 0: húzva, 1: a modul kapcsolójával; 2, 3: húzva, Meleg és Fényes karakterrel
        Vec L = hang(kHuzo.l, kHuzo.csucs, n), R = hang(kHuzo.r, kHuzo.csucs, n);
        const Vec inL = L, inR = R;
        ParamData d = be(kFlagMagic);
        d.magicAmount = 100.0f;
        d.magicCharacter = w > 1 ? w - 1 : 0;
        auto c = std::make_unique<AetherChain>();
        c->setSampleRate(kSr);
        c->startWorker();
        c->applyParamsRT(d);
        for (size_t i = 0; i < n; i += kBlk) {
            const double a = std::clamp((static_cast<double>(i) - static_cast<double>(t0)) / 57600.0, 0.0, 1.0),
                         b = std::clamp((static_cast<double>(i) - static_cast<double>(t1)) / 57600.0, 0.0, 1.0);
            if (w == 1) d.set(kFlagMagic, a <= 0.0 || b > 0.0);
            else d.magicAmount = static_cast<float>(std::round(100.0 * (1.0 - a + b)));
            c->applyParamsRT(d);
            c->process(&L[i], &R[i], std::min(kBlk, n - i));
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        c->stopWorker();
        const Kattanas k = merj(L, R, t0 - 24000, kHuzo);
        double hat = 0.0;
        for (size_t i = t0 - 24000; i < t0; ++i) hat = std::max(hat, static_cast<double>(std::fabs(L[i] - inL[i])));
        const bool erintetlen = std::equal(L.begin() + static_cast<long>(le), L.begin() + static_cast<long>(t1), inL.begin() + static_cast<long>(le)) &&
                                std::equal(R.begin() + static_cast<long>(le), R.begin() + static_cast<long>(t1), inR.begin() + static_cast<long>(le));
        CHECK(k.jo() && erintetlen, "%-34s kattanás %7.1f dB, zajfenék %7.1f dB, kiesés %d (%.1f ms); a hatása előtte %.1f dBFS; 0 %%-on a jel %s", nevek[w],
              k.csucs, k.fenek, k.kieses, k.kiesesMs, toDb(hat), erintetlen ? "bitre érintetlen" : "NEM érintetlen");
    }
}

/**
 * A felület az EQ-t és a Limitert külön üzenetben kapcsolja. Ha a Limiter az EQ kapcsolásának felúsztatása közben (3–6 blokkal
 * később) jön, a kimenet nem némulhat el újra. (A leúsztatás alatt érkező Limiter a váltással együtt, a késleltetése kiteltével szól.)
 */
static void testEgymasUtan() {
    std::printf("[Kapcsolás] EQ be, és közben a Limiter is be\n");
    double leghosszabb = 0.0;
    for (size_t kes = 3; kes <= 6; ++kes) {
        constexpr size_t kBlk = 128, n = kBlk * 400;
        Vec L = hang(kHuzo.l, kHuzo.csucs, n), R = hang(kHuzo.r, kHuzo.csucs, n);
        auto c = std::make_unique<AetherChain>();
        c->setSampleRate(kSr);
        ParamData d = be(0);
        c->applyParamsRT(d);
        for (size_t b = 0; b < 400; ++b) {
            if (b == 100) { d = eqAlap(0); c->applyParamsRT(d); }
            if (b == 100 + kes) { d.set(kFlagLimiter, true); c->applyParamsRT(d); }
            c->process(&L[b * kBlk], &R[b * kBlk], kBlk);
        }
        for (size_t i = 1, run = 0; i < n; ++i) {
            run = L[i] == L[i - 1] && R[i] == R[i - 1] ? run + 1 : 0;
            leghosszabb = std::max(leghosszabb, 1000.0 * static_cast<double>(run) / static_cast<double>(kSr));
        }
    }
    CHECK(leghosszabb < 1.0, "a leghosszabb csend %.2f ms", leghosszabb);
}

// ------------------------------------------------------------------ blokkméret-függetlenség

/** Ugyanazok a beállítások ugyanazoknál a mintáknál, más blokkmérettel: a kimenet azonos (−100 dBFS-en belül). (A Limiter erősítése eleve blokkonként
 *  keresi a csúcsokat, és az A/B szintkiegyenlítése is blokkonként számol, ezért ezek kimaradnak.) */
static void testBlokkok(const std::vector<Huzas>& lista) {
    std::printf("[Blokkméret] Húzás 2048 mintánként, 2048-as, 64-es és vegyes blokkokkal\n");
    static const std::vector<size_t> vagas[3] = { { 2048 }, { 64 }, { 480, 1, 543, 1024 } };
    std::string rossz;
    double legn = 0.0;
    size_t db = 0;
    for (const Huzas& h : lista) {
        if (h.munkas || h.alap.monoCompare != 0 || h.alap.has(kFlagLimiter) || h.nev.find("Limiter") != std::string::npos) continue;
        const size_t n = 2048 * 40;
        Vec ki[3];
        for (int v = 0; v < 3; ++v) {
            Vec L = hang(h.jel.l, h.jel.csucs, n), R = hang(h.jel.r, h.jel.csucs, n);
            ParamData d = h.alap;
            auto c = std::make_unique<AetherChain>();
            c->setSampleRate(kSr);
            for (size_t i = 0; i < n; i += 2048) {
                h.allit(d, ertek(h, std::clamp((static_cast<double>(i / 2048) - 8.0) / 20.0, 0.0, 1.0)));
                c->applyParamsRT(d);
                const auto& vg = vagas[i < 2048 * 4 ? 0 : v];   // a bekapcsolás úsztatása a blokk végéhez igazodik: az elején azonos blokkok
                for (size_t at = i, k = 0; at < i + 2048; at += vg[k++ % vg.size()]) c->process(&L[at], &R[at], vg[k % vg.size()]);
            }
            L.insert(L.end(), R.begin(), R.end());
            ki[v] = std::move(L);
        }
        double m = 0.0;
        for (size_t i = 0; i < ki[0].size(); ++i) m = std::max({ m, std::fabs(static_cast<double>(ki[0][i]) - ki[1][i]), std::fabs(static_cast<double>(ki[0][i]) - ki[2][i]) });
        ++db;
        if (m > 1e-5) rossz += "\n           " + h.nev + ": " + std::to_string(toDb(m)) + " dBFS";
        legn = std::max(legn, m);
    }
    CHECK(rossz.empty(), "%zu húzás: a legnagyobb eltérés %.1f dBFS%s", db, toDb(legn), rossz.c_str());
}

// ------------------------------------------------------------------ álló beállítás: a kimenet ujjlenyomata

/**
 * Álló beállítások kimenetének ujjlenyomata: a módosítás előtti és utáni változatot ugyanazon a gépen futtatva a sorok
 * összevethetők. (Az érték processzorfüggő, ezért a teszt nem hasonlítja rögzített számhoz.)
 */
static void ujjlenyomat() {
    std::printf("[Álló beállítás] A kimenet ujjlenyomata (FNV-1a), 480-as blokkokkal\n");
    std::vector<std::pair<std::string, ParamData>> v;
    v.push_back({ "minden modul ki", be(0) });
    for (int m = 0; m < 4; ++m) v.push_back({ "EQ mód " + std::to_string(m), eqAlap(m) });
    { ParamData d = eqAlap(0); d.preampDb = -4.5f; d.eqDecramp = 3; v.push_back({ "EQ IIR, preamp, x4", d }); }
    { ParamData d = be(kFlagStereoTools); d.stInputGainDb = -2; d.stOutputGainDb = 1.5f; d.stMlevDb = 2; d.stSlevDb = -3; d.stMpan = 0.2f; d.stSbal = -0.3f; d.stBalanceIn = 0.1f;
      d.stBalanceOut = -0.2f; d.stStereoBase = 0.4f; d.stStereoPhase = 33; d.stDelayMs = 3.3f; d.stSoftclip = 1; d.stScLevel = 4; d.stDryDb = -9; d.stWetDb = -1; v.push_back({ "Stereo Tools", d }); }
    { ParamData d = be(kFlagStereoTools); d.stMode = 2; d.stPhasel = 1; d.stDelayMs = -7; v.push_back({ "Stereo Tools, MS", d }); }
    for (int o : { 0, 2, 6, 10, 12, 16, 20, 21, 22 }) {
        ParamData d = be(kFlagLimiter);
        d.limOversampling = o;
        d.limThresholdDb = -12;
        d.limMode = o % 12;
        v.push_back({ "Limiter, túlmintavételezés " + std::to_string(o), d });
        d.limAlr = 1; d.limAlrKneeDb = 3; d.limStereoLink = 60; d.limInputGainDb = 2.5f; d.limOutputGainDb = -1.5f; d.limAttackMs = 2; d.limLookaheadMs = 7;
        v.push_back({ "Limiter, ALR, túlmintavételezés " + std::to_string(o), d });
        d.limGainBoost = 1;
        v.push_back({ "Limiter, ALR, boost, túlmintavételezés " + std::to_string(o), d });
    }
    { ParamData d = be(kFlagBass); d.bassAmountDb = 7; d.bassScopeHz = 140; d.bassBlend = 2; d.bassFloorActive = 1; d.bassFloorHz = 33; d.bassInputGainDb = 1; d.bassOutputGainDb = -2; v.push_back({ "Bass Enhancer", d }); }
    for (int m : { 0, 5 }) { ParamData d = be(kFlagLoudness); d.loudVolumeDb = -22; d.loudMode = m; d.loudInputDb = 3; d.loudOutputDb = -5; d.loudHclip = 1; v.push_back({ "Loudness mód " + std::to_string(m), d }); }
    { ParamData d = be(kFlagCrossfeed); d.crossfeedFeedDb = 7; v.push_back({ "Crossfeed", d }); }
    { ParamData d = be(kFlagMono); d.monoAmount = 65; d.monoFreqHz = 130; v.push_back({ "Mono IIR", d }); }
    { ParamData d = be(kFlagMono); d.monoAmount = 0; v.push_back({ "Mono 0 %", d }); }
    { ParamData d = be(kFlagOutStage); d.chDelayMs[0] = 1.7f; d.chGainDb[1] = -3; d.chInvert[1] = 1; v.push_back({ "Csatornák", d }); }
    { ParamData d = be(kFlagOutStage); d.chGainDb[0] = 2; d.ditherMode = 1; d.ditherBits = 16; v.push_back({ "Csatornák, dither", d }); }
    { ParamData d = be(kFlagMagic); v.push_back({ "Magic Touch", d }); }
    for (int m = 0; m < 2; ++m)
        for (int hz : { 20, 33, 60 }) {
            ParamData d = be(0);
            d.subsonicHz = hz;
            d.subsonicMode = m;
            v.push_back({ std::string("Mélyvágás ") + (m ? "FIR " : "IIR ") + std::to_string(hz) + " Hz", d });
        }
    { ParamData d = eqAlap(0); d.set(kFlagLimiter | kFlagBass | kFlagStereoTools | kFlagCrossfeed | kFlagMono | kFlagLoudness | kFlagOutStage, true); d.bassAmountDb = 5; d.monoAmount = 80; d.stSlevDb = 2;
      d.loudVolumeDb = -15; d.chDelayMs[1] = 0.8f; d.preampDb = -6; v.push_back({ "minden modul be", d }); }
    for (size_t sr : { size_t{48000}, size_t{192000} })
        for (const auto& [nev, d] : v) {
            // A FIR-példány a háttérszálon készül, és akkor kezd töltődni, amikor a lánc átveszi. A csend és a blokk ezért a zita
            // legnagyobb egységéhez (8192) igazodik: így mindegy, hogy az első vagy a második hívásban veszi-e át
            const bool fir = d.subsonicHz > 0 && d.subsonicMode != 0;
            const size_t blk = fir ? 8192 : 480, csend = fir ? 8192 * (sr / 6000) : sr / 4, n = fir ? 2 * csend : csend + sr / 2;
            std::mt19937 rng(5);
            Vec L(n, 0.0f), R(n, 0.0f);
            for (size_t i = csend; i < n; ++i) {
                const double t = static_cast<double>(i) / static_cast<double>(sr), b = 0.35 + 0.35 * std::sin(2.0 * kPi * 3.0 * t);
                L[i] = static_cast<float>(b * std::sin(2.0 * kPi * 97.0 * t) + 0.2 * std::sin(2.0 * kPi * 2310.0 * t) + 0.05 * (static_cast<double>(rng()) / 4294967296.0 - 0.5));
                R[i] = static_cast<float>(b * std::sin(2.0 * kPi * 131.0 * t) + 0.2 * std::sin(2.0 * kPi * 5170.0 * t) + 0.05 * (static_cast<double>(rng()) / 4294967296.0 - 0.5));
            }
            auto c = std::make_unique<AetherChain>();
            c->setSampleRate(static_cast<double>(sr));
            if (fir) c->startWorker();
            c->applyParamsRT(d);
            if (fir) c->waitIdle();
            for (size_t i = 0; i < n; i += blk) c->process(&L[i], &R[i], std::min(blk, n - i));
            uint64_t h = 1469598103934665603ull;
            for (const Vec* x : { &L, &R })
                for (size_t i = csend; i < n; ++i) {
                    uint32_t u;
                    std::memcpy(&u, &(*x)[i], 4);
                    if (u == 0x80000000u) u = 0;
                    for (int s = 0; s < 32; s += 8) h = (h ^ ((u >> s) & 255u)) * 1099511628211ull;
                }
            std::printf("  BIT %6zu %016llx %s\n", sr, static_cast<unsigned long long>(h), nev.c_str());
        }
}

// ------------------------------------------------------------------ CPU-idő

#if defined(CLOCK_THREAD_CPUTIME_ID) && !defined(_WIN32)
static double szalIdo() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) + 1e-9 * static_cast<double>(ts.tv_nsec);
}

static void cpu(const std::vector<Huzas>& lista) {
    if (FILE* f = std::fopen("/proc/loadavg", "r")) {
        char b[128] = {};
        if (std::fgets(b, sizeof b, f)) std::printf("[CPU] egy mag %%-ában, szál CPU-idő, 1024-es blokk, 4 mérés legkisebbje; a gép terhelése: %s", b);
        std::fclose(f);
    }
    for (const Huzas& h : lista) {
        if (h.munkas) continue;
        double mp[2] = { 1e9, 1e9 }, blokk[2] = { 1e9, 1e9 };
        const size_t n = 1024 * 192;
        for (int k = 0; k < 8; ++k) {   // felváltva áll és húzva
            const int huz = k & 1;
            Vec L = hang(h.jel.l, h.jel.csucs, n), R = hang(h.jel.r, h.jel.csucs, n);
            ParamData d = h.alap;
            h.allit(d, ertek(h, 0.5));
            auto c = std::make_unique<AetherChain>();
            c->setSampleRate(kSr);
            c->applyParamsRT(d);
            for (size_t i = 0; i < n / 4; i += 1024) c->process(&L[i], &R[i], 1024);
            double ossz = 0.0, legn = 0.0;
            for (size_t i = n / 4; i < n; i += 1024) {
                const double t0 = szalIdo();
                if (huz) {
                    h.allit(d, ertek(h, 0.5 + 0.5 * std::sin(static_cast<double>(i) * 2e-5)));
                    c->applyParamsRT(d);
                }
                c->process(&L[i], &R[i], 1024);
                const double t = szalIdo() - t0;
                ossz += t;
                legn = std::max(legn, t);
            }
            mp[huz] = std::min(mp[huz], ossz);
            blokk[huz] = std::min(blokk[huz], legn);
        }
        const double hang_mp = static_cast<double>(n) * 0.75 / static_cast<double>(kSr);
        std::printf("  CPU %-34s áll %6.3f %%, húzva %6.3f %%; a leghosszabb blokk %5.0f / %5.0f us (a valós idő 21333 us)\n", h.nev.c_str(), 100.0 * mp[0] / hang_mp, 100.0 * mp[1] / hang_mp,
                    1e6 * blokk[0], 1e6 * blokk[1]);
    }
}
#else
static void cpu(const std::vector<Huzas>&) {}
#endif

int main(int argc, char** argv) {
    std::printf("=== Csúszkák húzása szóló hang közben (256-os / 1024-es blokk, 25 ms-onként új érték) ===\n");
    const auto eq = eqLista(), st = stereoLista(), li = limiterLista(), t = tobbiLista(), me = melyLista();
    std::vector<Huzas> mind;
    for (const auto* v : { &eq, &st, &li, &t, &me }) mind.insert(mind.end(), v->begin(), v->end());
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) {
        cpu(mind);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "--mely") == 0) {   // csak a mélyvágás
        probald(me);
        testBlokkok(me);
        ujjlenyomat();
        std::printf("=== Összesen: %d OK, %d HIBA ===\n", g_ok, g_fail);
        return g_fail == 0 ? 0 : 1;
    }
    probald(mind);
    testMagic();
    testMagicIndulas();
    testEgymasUtan();
    testBlokkok(mind);
    ujjlenyomat();
    std::printf("=== Összesen: %d OK, %d HIBA ===\n", g_ok, g_fail);
    return g_fail == 0 ? 0 : 1;
}
