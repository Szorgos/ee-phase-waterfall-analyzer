#pragma once
/**
 * @file mic_path_test.hpp
 * @brief Telefonos mikrofon útvonal-próbája (K2 terv 4.2, J-próbák): a lépcsős próbajel és a kiértékelés.
 *
 * A motor játssza le a jelet, a telefon veszi, a motor értékeli a teljes feltöltött felvételből. A felvétel a
 * pilotokkal már a mérőjel-fájl időskálájára igazított (remote_mic_align.hpp), így a szakaszhatárok ismertek: nincs
 * kezdetkeresés (a telefonos micprobe-ban van, mert ott a lejátszás késése ismeretlen).
 *
 * Egy blokk (9,0 s, a telefonos StepSignal-lal azonos szerkezet):
 *   | csend 2,0 s | rózsaszín zaj L 2,0 s | L−6 dB 2,0 s | L 1,0 s | csend 2,0 s |
 * A próbajel két blokk: L és L−10 dB (JG: rögzített-e az erősítés). A rózsaszín zaj 150 Hz-es felüláteresztővel
 * (a hangszóró és a telefon úgysem visz lejjebb, és a legmélyebb oktávok a rövid ablakok szintjét ingatnák), a
 * csúcsa a kért szinten (mint a szintpróbánál), a lépcsők 20 ms-os koszinuszos rámpával.
 *
 * A küszöbök a telefonos SignalChecks.kt kezdő értékei (a terv 4.2 táblázata).
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace aqulify::room::path_test {

constexpr uint32_t kRate = 48000;
constexpr double kPre = 2.0, kL1 = 2.0, kL6 = 2.0, kL2 = 1.0, kPost = 2.0;
constexpr double kBlockSec = kPre + kL1 + kL6 + kL2 + kPost;   // 9,0 s
constexpr double kRampSec = 0.02;
constexpr double kStepDb = 6.0;
constexpr double kLevel2Db = 10.0;     // a második blokk ennyivel halkabb (JG)
constexpr double kHpHz = 150.0;
constexpr uint32_t kSeed = 20261220u;

constexpr double kWinSec = 0.05;
constexpr double kGuardSec = 0.3;
constexpr double kJ1TolDb = 1.0;
constexpr double kJ2MaxDb = 0.75;
constexpr double kJ3TolDb = 1.0;
constexpr double kJ4MinDb = 20.0;
constexpr double kJ5MaxZero = 0.001;   // a digitális csend (≥ 10 ms-os nullasorozatok: digitalSilenceRatio) aránya
constexpr double kJ5MinNoiseDb = -120.0;
constexpr double kJ6MaxDipDb = 20.0;
constexpr double kJ7TolDb = 3.0;
constexpr double kJ8MaxPpm = 500.0;
constexpr double kJGTolDb = 1.0;
constexpr double kClipDb = -0.1;

inline double rms(const std::vector<float>& x, size_t a, size_t b) {
    b = std::min(b, x.size());
    if (b <= a) return 0.0;
    double s = 0.0;
    for (size_t i = a; i < b; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(b - a));
}
inline double db(double v) { return v <= 0.0 ? -400.0 : 20.0 * std::log10(v); }
inline double rmsDb(const std::vector<float>& x, size_t a, size_t b) { return db(rms(x, a, b)); }
inline size_t sec(double s) { return static_cast<size_t>(std::llround(s * kRate)); }

/** Rózsaszín zaj (Paul Kellet), 150 Hz-es másodrendű felüláteresztővel (RBJ, Q = 0,707), a csúcs = 1. */
inline std::vector<float> pinkHp(size_t n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(-1.0, 1.0);
    std::vector<double> y(n);
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    for (size_t i = 0; i < n; ++i) {
        const double w = u(rng);
        b0 = 0.99886 * b0 + w * 0.0555179; b1 = 0.99332 * b1 + w * 0.0750759;
        b2 = 0.96900 * b2 + w * 0.1538520; b3 = 0.86650 * b3 + w * 0.3104856;
        b4 = 0.55000 * b4 + w * 0.5329522; b5 = -0.7616 * b5 - w * 0.0168980;
        y[i] = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
        b6 = w * 0.115926;
    }
    const double w0 = 2.0 * M_PI * kHpHz / kRate, alpha = std::sin(w0) / (2.0 * 0.7071), c = std::cos(w0), a0 = 1.0 + alpha;
    const double nb0 = (1.0 + c) / 2.0 / a0, nb1 = -(1.0 + c) / a0, nb2 = nb0, na1 = -2.0 * c / a0, na2 = (1.0 - alpha) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0, pk = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double x0 = y[i];
        double o = nb0 * x0 + nb1 * x1 + nb2 * x2 - na1 * y1 - na2 * y2;
        if (std::fabs(o) < 1e-30) o = 0.0;   // denormal ellen
        x2 = x1; x1 = x0; y2 = y1; y1 = o;
        y[i] = o;
        pk = std::max(pk, std::fabs(o));
    }
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = pk > 0.0 ? static_cast<float>(y[i] / pk) : 0.0f;
    return out;
}

/** Egy 9 s-os blokk (48 kHz), a zaj csúcsa amp. */
inline std::vector<float> stepBlock(float amp, uint32_t seed = kSeed) {
    const size_t total = sec(kBlockSec), start = sec(kPre), len = sec(kL1 + kL6 + kL2);
    std::vector<float> out(total, 0.0f);
    const std::vector<float> noise = pinkHp(len, seed);
    const double low = std::pow(10.0, -kStepDb / 20.0);
    auto ramp = [](double t, double t0, double from, double to) {
        const double u = std::clamp((t - t0) / kRampSec, 0.0, 1.0);
        return from + (to - from) * (1.0 - std::cos(M_PI * u)) / 2.0;
    };
    const double e1 = kL1, e2 = kL1 + kL6, e3 = kL1 + kL6 + kL2;
    for (size_t i = 0; i < len; ++i) {
        const double t = static_cast<double>(i) / kRate;
        double g;
        if (t < kRampSec) g = ramp(t, 0.0, 0.0, 1.0);
        else if (t < e1) g = 1.0;
        else if (t < e2) g = ramp(t, e1, 1.0, low);
        else if (t < e3 - kRampSec) g = ramp(t, e2, low, 1.0);
        else g = ramp(t, e3 - kRampSec, 1.0, 0.0);
        out[start + i] = static_cast<float>(noise[i] * g * amp);
    }
    return out;
}

/** Egy blokk kiértékelése az igazított felvételen (start: a blokk eleje, a csend kezdete, fájlmintában). */
struct BlockEval {
    bool covered = false;    // a felvétel lefedi a blokkot
    double pre = -400, l1 = -400, l6 = -400, l2 = -400;
    double snr = NAN, drop = NAN, drift = NAN, back = NAN, dip = NAN, j7 = NAN;
};

inline BlockEval evalBlock(const std::vector<float>& x, size_t start) {
    BlockEval e;
    const size_t g = sec(kGuardSec), win = sec(kWinSec), half = sec(0.5);
    const size_t s0 = start + sec(kPre);
    auto at = [&](double t) { return s0 + sec(t); };
    const size_t preA = start + g, preB = s0 - g;
    const size_t l1a = at(0.0) + g, l1b = at(kL1) - g;
    const size_t l6a = at(kL1) + g, l6b = at(kL1 + kL6) - g;
    const size_t l2a = at(kL1 + kL6 + 0.06), l2b = l2a + sec(0.3);
    const size_t post = at(kL1 + kL6 + kL2);
    const size_t p1a = post + sec(0.2), p1b = post + sec(0.7), p2a = post + sec(1.2), p2b = post + sec(2.0);
    if (p2b > x.size()) return e;
    e.covered = true;
    e.pre = rmsDb(x, preA, preB);
    e.l1 = rmsDb(x, l1a, l1b);
    e.l6 = rmsDb(x, l6a, l6b);
    e.l2 = rmsDb(x, l2a, l2b);
    e.snr = e.l1 - e.pre;
    e.drop = e.l1 - e.l6;
    e.drift = std::fabs(rmsDb(x, l6b - half, l6b) - rmsDb(x, l6a, l6a + half));
    e.back = e.l2 - e.l1;
    std::vector<double> w;
    for (size_t i = preA; i + win <= preB; i += win) w.push_back(rmsDb(x, i, i + win));
    if (w.size() >= 4) {
        std::vector<double> s = w;
        std::sort(s.begin(), s.end());
        const double med = s.size() % 2 ? s[s.size() / 2] : 0.5 * (s[s.size() / 2 - 1] + s[s.size() / 2]);
        e.dip = med - s.front();
    }
    const double pa = rmsDb(x, p1a, p1b), pb = rmsDb(x, p2a, p2b);
    e.j7 = std::max({ std::fabs(pa - pb), std::fabs(pa - e.pre), std::fabs(pb - e.pre) });
    return e;
}

/** Egy ellenőrzés: ok = 1 / 0, vagy −1 (ismeretlen: a JSON-ban null). */
struct Check {
    std::string id;
    double value = NAN;
    int ok = -1;
};

/** Az ítélet: path = verified | verified_behavior | blocked | inconclusive; reason a mic_path_result-hoz. */
struct Verdict {
    std::string path, reason;
    std::vector<Check> checks;
};

/**
 * Bemenetek: a két blokk kiértékelése; a J5 (digitalSilenceRatio) a két előcsendben (a telefon eredeti mintáin);
 * az óraeltérés (ppm, NaN: ismeretlen); a felvétel csúcsa (dBFS); a telefon bejelentette-e a P2-t.
 *
 * Ítélet:
 *  - nem eldönthető ("inconclusive"): vágás (csúcs ≥ −0,1 dBFS, reason "clipping") vagy túl halk (J4 < 20 dB
 *    bármelyik blokkban, reason "too_quiet"), vagy a felvétel nem fedi le a jelet ("incomplete");
 *  - tiltás ("blocked"): a J1, J2, J3, J5, J6, J7, J8, JG közül bármelyik bukik (reason: a bukott azonosítók,
 *    vesszővel);
 *  - különben igazolt: "verified", ha a telefon a P2-t bejelentette, egyébként "verified_behavior" (a tulajdonos
 *    P2-döntése, 2026-12-20). A JG mindig kell (a motor mindig két szinten mér).
 */
inline Verdict judge(const BlockEval& a, const BlockEval& b, double zeroRunA, double zeroRunB, double driftPpm,
                     double peakDb, bool unprocessedProp) {
    Verdict v;
    auto add = [&](const char* id, double value, int ok) { v.checks.push_back({ id, value, ok }); };
    if (!a.covered || !b.covered) {
        for (const char* id : { "J1", "J2", "J3", "J4", "J5", "J6", "J7" }) add(id, NAN, -1);
        add("J8", driftPpm, std::isfinite(driftPpm) ? (std::fabs(driftPpm) <= kJ8MaxPpm ? 1 : 0) : -1);
        add("JG", NAN, -1);
        v.path = "inconclusive";
        v.reason = "incomplete";
        return v;
    }
    // A két blokk közül a rosszabb értéke megy ki (a hiba nagysága szerint)
    auto worse = [](double x, double y, double ref) { return std::fabs(x - ref) >= std::fabs(y - ref) ? x : y; };
    const double j1 = worse(a.drop, b.drop, kStepDb);
    const double j2 = std::max(a.drift, b.drift);
    const double j3 = worse(a.back, b.back, 0.0);
    const double j4 = std::min(a.snr, b.snr);
    const double j5 = std::max(zeroRunA, zeroRunB) * 100.0;   // százalék
    const bool j5ok = std::max(zeroRunA, zeroRunB) < kJ5MaxZero && a.pre > kJ5MinNoiseDb && b.pre > kJ5MinNoiseDb;
    const bool dipKnown = std::isfinite(a.dip) && std::isfinite(b.dip);
    const double j6 = dipKnown ? std::max(a.dip, b.dip) : NAN;
    const double j7 = std::max(a.j7, b.j7);
    const double jg = a.l1 - b.l1;
    add("J1", j1, std::fabs(j1 - kStepDb) <= kJ1TolDb ? 1 : 0);
    add("J2", j2, j2 <= kJ2MaxDb ? 1 : 0);
    add("J3", j3, std::fabs(j3) <= kJ3TolDb ? 1 : 0);
    add("J4", j4, j4 >= kJ4MinDb ? 1 : 0);
    add("J5", j5, j5ok ? 1 : 0);
    add("J6", j6, dipKnown ? (j6 <= kJ6MaxDipDb ? 1 : 0) : -1);
    add("J7", j7, j7 <= kJ7TolDb ? 1 : 0);
    add("J8", driftPpm, std::isfinite(driftPpm) ? (std::fabs(driftPpm) <= kJ8MaxPpm ? 1 : 0) : -1);
    add("JG", jg, std::fabs(jg - kLevel2Db) <= kJGTolDb ? 1 : 0);

    if (peakDb >= kClipDb) { v.path = "inconclusive"; v.reason = "clipping"; return v; }
    if (j4 < kJ4MinDb) { v.path = "inconclusive"; v.reason = "too_quiet"; return v; }
    std::string failed;
    for (const auto& c : v.checks) {
        if (c.id == "J4") continue;
        if (c.ok != 1) failed += (failed.empty() ? "" : ",") + c.id;   // a bukott és az ismeretlen is tilt
    }
    if (!failed.empty()) { v.path = "blocked"; v.reason = failed; return v; }
    v.path = unprocessedProp ? "verified" : "verified_behavior";
    v.reason = v.path;
    return v;
}

/** A checks objektum JSON-ja: {"J1":{"value":5.98,"ok":true},…}; ismeretlen: null. */
inline std::string checksJson(const std::vector<Check>& cs) {
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(3);
    o << '{';
    for (size_t i = 0; i < cs.size(); ++i) {
        o << (i ? "," : "") << '"' << cs[i].id << "\":{\"value\":";
        if (std::isfinite(cs[i].value)) o << cs[i].value; else o << "null";
        o << ",\"ok\":" << (cs[i].ok < 0 ? "null" : (cs[i].ok ? "true" : "false")) << '}';
    }
    o << '}';
    return o.str();
}

} // namespace aqulify::room::path_test
