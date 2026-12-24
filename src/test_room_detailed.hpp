#pragma once
/**
 * @file test_room_detailed.hpp
 * @brief A Részletes szobakorrekció (detailed_eq.hpp) tesztjei. A test_room.cpp része: annak segédeit használja,
 *        önállóan nem fordítható.
 */
#include "room/detailed_eq.hpp"

#include <future>
#include <random>

namespace detailed {

using Curve = std::function<double(double)>;   // Hz -> dB
constexpr uint32_t kSr = 48000;

static double oct(double f, double f0) { return std::log2(f / f0); }
/** Harang log-frekvencián; w: a fél szélesség (oktáv), ahol az érték a csúcs 37 %-a. */
static double bump(double f, double f0, double db, double w) { return db * std::exp(-std::pow(oct(f, f0) / w, 2)); }

static std::vector<FreqPoint> grid240(const Curve& c) {
    std::vector<FreqPoint> v(240);
    for (int i = 0; i < 240; ++i) {
        const double f = 20.0 * std::pow(1000.0, i / 239.0);
        v[static_cast<size_t>(i)] = { static_cast<float>(f), static_cast<float>(c(f)), 0.0f };
    }
    return v;
}

/** Pont közvetlenül megadott görbékből (impulzusválasz nélkül). */
static DetailedPoint curvePoint(int id, const Curve& l, const Curve& r) {
    DetailedPoint p;
    p.id = id;
    p.snrDb = 30.0f;
    for (size_t k = 0; k < 2; ++k) {
        const Curve& c = k == 0 ? l : r;
        std::vector<double> v;
        for (double f : detailedGrid()) v.push_back(c(f));
        detailed_detail::normalizeMid(v);
        p.ch[k].db.assign(v.begin(), v.end());
        p.ch[k].simpleRaw = grid240(c);
    }
    return p;
}

static DetailedCurve curveOf(const std::vector<DetailedPoint>& p, const std::vector<DetailedGuard>& guard = {}, const DetailedLimits& lim = {}) {
    std::vector<const std::vector<float>*> v;
    for (const auto& x : p) v.push_back(&x.ch[0].db);
    return detailedCurve(v, {}, guard, lim);   // a cél 0 dB
}

static double at(const std::vector<double>& v, double f) {
    const auto& g = detailedGrid();
    size_t i = 0;
    for (size_t k = 1; k < g.size(); ++k) if (std::abs(oct(g[k], f)) < std::abs(oct(g[i], f))) i = k;
    return v[i];
}

/** Az IR átvitele (dB) a megadott frekvenciákon és a legnagyobb értéke. */
struct IrResp {
    std::vector<std::complex<double>> H;
    double bin = 1.0;
    IrResp(const std::vector<float>& h, uint32_t sr, size_t minN = 1u << 19) {
        size_t n = minN;
        while (n < 2 * h.size()) n <<= 1;
        H.resize(n);
        for (size_t i = 0; i < h.size(); ++i) H[i] = h[i];
        fftRadix2(H, false);
        bin = static_cast<double>(sr) / static_cast<double>(n);
    }
    double db(double f) const {
        const double p = f / bin;
        const size_t k = static_cast<size_t>(p);
        const double a = std::abs(H[k]), b = std::abs(H[k + 1]);
        return 20.0 * std::log10(std::max(a + (p - static_cast<double>(k)) * (b - a), 1e-12));
    }
    double maxDb() const {
        double m = 0.0;
        for (size_t k = 0; k <= H.size() / 2; ++k) m = std::max(m, std::abs(H[k]));
        return 20.0 * std::log10(m);
    }
};

// ---------------------------------------------------------------- számított szoba

/** Téglalap alakú szoba, tükörforrásokkal (frekvenciafüggetlen elnyelés), a hangfal 2. rendű mélyvágásával. */
struct BoxRoom {
    std::array<double, 3> dim{};
    std::array<std::array<double, 3>, 2> spk{};
    std::vector<std::array<double, 3>> mic;   // 0..4: a mért pontok, 5..: ellenőrző helyek
    double beta = 0.85, f6 = 45.0;

    explicit BoxRoom(uint32_t seed) {
        std::mt19937 g(seed);
        const auto u = [&](double a, double b) { return a + (b - a) * (static_cast<double>(g()) / 4294967295.0); };
        dim = { u(3.4, 6.2), u(2.8, 4.8), u(2.4, 2.9) };
        const double y = u(0.2, 0.35) * dim[1], x = u(0.3, 0.7), z = u(0.8, 1.1);
        spk = { { { x, y, z }, { x + u(-0.1, 0.1), dim[1] - y, z } } };
        const std::array<double, 3> m0{ dim[0] * u(0.55, 0.75), dim[1] * 0.5 + u(-0.2, 0.2), u(1.0, 1.25) };
        for (const auto& o : std::vector<std::array<double, 3>>{ { 0, 0, 0 }, { 0, 0.3, 0 }, { 0, -0.3, 0 }, { 0.25, 0.1, 0.05 }, { -0.25, -0.1, 0 },
                                                                 { 0.1, -0.2, 0.1 }, { 0, 0.55, 0 }, { 0.35, 0.35, 0 } })
            mic.push_back({ m0[0] + o[0], m0[1] + o[1] + u(-0.03, 0.03), m0[2] + o[2] });
        beta = u(0.78, 0.9);
        f6 = u(35.0, 55.0);
    }

    /** IR: 100 ms elő-rész, összesen 1,2 s; noise: a csúcshoz képest ekkora (RMS) fehér zaj, barnás súllyal a mélyben. */
    StoredIr ir(size_t side, size_t m, double noise, uint32_t noiseSeed) const {
        constexpr double c = 343.0, tMax = 0.30;
        const double rMax = c * tMax;
        std::vector<double> x(static_cast<size_t>(1.2 * kSr), 0.0);
        const size_t pre = kSr / 10;
        const auto& s = spk[side];
        const auto& q = mic[m];
        const double d0 = std::sqrt(std::pow(s[0] - q[0], 2) + std::pow(s[1] - q[1], 2) + std::pow(s[2] - q[2], 2));
        std::array<int, 3> n{};
        for (size_t a = 0; a < 3; ++a) n[a] = static_cast<int>(std::ceil(rMax / (2.0 * dim[a])));
        std::vector<double> pw(400);
        for (size_t i = 0; i < pw.size(); ++i) pw[i] = std::pow(beta, static_cast<double>(i));
        for (int i = -n[0]; i <= n[0]; ++i) for (int u = 0; u < 2; ++u) {
            const double dx = (1 - 2 * u) * s[0] + 2.0 * i * dim[0] - q[0];
            for (int j = -n[1]; j <= n[1]; ++j) for (int v = 0; v < 2; ++v) {
                const double dy = (1 - 2 * v) * s[1] + 2.0 * j * dim[1] - q[1], dxy = dx * dx + dy * dy;
                if (dxy > rMax * rMax) continue;
                for (int k = -n[2]; k <= n[2]; ++k) for (int w = 0; w < 2; ++w) {
                    const double dz = (1 - 2 * w) * s[2] + 2.0 * k * dim[2] - q[2], r = std::sqrt(dxy + dz * dz);
                    if (r > rMax) continue;
                    const size_t refl = static_cast<size_t>(std::abs(i - u) + std::abs(i) + std::abs(j - v) + std::abs(j) + std::abs(k - w) + std::abs(k));
                    const double t = (r - d0) / c * kSr + static_cast<double>(pre), a = d0 / r * pw[std::min(refl, pw.size() - 1)];
                    const size_t t0 = static_cast<size_t>(t);
                    x[t0] += a * (1.0 - (t - static_cast<double>(t0)));
                    x[t0 + 1] += a * (t - static_cast<double>(t0));
                }
            }
        }
        // 2. rendű felüláteresztő (a hangfal)
        const double w0 = 2.0 * M_PI * f6 / kSr, al = std::sin(w0) / std::sqrt(2.0), cs = std::cos(w0), a0 = 1.0 + al;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (double& v : x) {
            const double y = ((1.0 + cs) / 2.0 * (v + x2) - (1.0 + cs) * x1 + 2.0 * cs * y1 - (1.0 - al) * y2) / a0;
            x2 = x1; x1 = v; y2 = y1; y1 = y; v = y;
        }
        if (noise > 0.0) {
            std::mt19937 g(noiseSeed);
            double low = 0.0;
            for (double& v : x) {
                const double e = static_cast<double>(g()) / 4294967295.0 - 0.5;
                low = 0.97 * low + e;
                v += noise * low;
            }
        }
        StoredIr o;
        o.channel = side == 0 ? "left" : "right";
        o.ir.assign(x.begin(), x.end());
        o.peak = static_cast<double>(pre);
        o.pre = pre;
        o.sweepSec = 3.0;
        return o;
    }

    /** A pont úgy, ahogy a mérésvezénylő eltárolja: a két oldal IR-je és 240 pontos görbéje. */
    StoredPoint point(size_t m, double noise = 0.0) const {
        StoredPoint p;
        p.id = static_cast<int>(m) + 1;
        p.channel = "both";
        p.snrDb = 30.0f;
        for (size_t k = 0; k < 2; ++k) {
            StoredIr s = ir(k, m, noise, static_cast<uint32_t>(100 * m + k + 1));
            std::vector<float> cut(s.ir.begin(), s.ir.begin() + static_cast<std::ptrdiff_t>(s.pre + kSr * 3 / 10));
            (k == 0 ? p.rawLeft : p.rawRight) = calculateFrequencyResponse(cut, kSr, 240);
            p.irs.push_back(std::move(s));
        }
        return p;
    }
};

static std::vector<DetailedPoint> measure(const BoxRoom& r, size_t from, size_t to, double noise = 0.0) {
    std::vector<std::future<DetailedPoint>> f;
    for (size_t m = from; m < to; ++m)
        f.push_back(std::async(std::launch::async, [&r, m, noise] { return detailedPoint(r.point(m, noise), kSr, {}); }));
    std::vector<DetailedPoint> out;
    for (auto& x : f) out.push_back(x.get());
    return out;
}

static std::vector<FreqPoint> roomTarget(const MeasureConfig& cfg) { return buildTargetCurve(grid240([](double) { return 0.0; }), cfg); }

// ---------------------------------------------------------------- tesztek

static void limits() {
    std::printf("[D1] Részletes korrekció: a korlátok\n");
    const Curve flat = [](double) { return 0.0; };
    const auto& g = detailedGrid();

    // Emelés: széles, 8 dB-es völgy, sík cél. A korlát 3 dB, és el is éri
    const auto dip = curveOf({ curvePoint(1, [](double f) { return bump(f, 110.0, -8.0, 0.9); }, flat) });
    const double hi = *std::max_element(dip.db.begin(), dip.db.end());
    CHECK(hi <= 3.0 + 1e-9 && hi > 2.95, "az emelés legfeljebb 3 dB, és egy 8 dB-es széles völgynél el is éri: %.3f", hi);
    CHECK(dip.dipsHz.empty(), "a széles völgy nem kioltás");
    // Vágás: 20 dB-es széles púp
    const auto cut = curveOf({ curvePoint(1, [](double f) { return bump(f, 90.0, 20.0, 0.6); }, flat) });
    const double lo = *std::min_element(cut.db.begin(), cut.db.end());
    CHECK(lo >= -12.0 - 1e-9 && lo < -11.9, "a vágás legfeljebb 12 dB: %.3f", lo);

    // A hangfal alsó határa: 50 Hz alatt 24 dB/oktáv esés. Alatta nincs emelés, akkor sem, ha a cél messze van
    const auto roll = curveOf({ curvePoint(1, [](double f) { return f < 50.0 ? 24.0 * oct(f, 50.0) : 0.0; }, flat) });
    CHECK(roll.lowCutoffHz > 40.0 && roll.lowCutoffHz < 46.0, "a hangfal alsó pontja: %.1f Hz (várt: kb. 42)", roll.lowCutoffHz);
    for (size_t i = 0; i < g.size(); ++i)
        if (g[i] < roll.lowCutoffHz * 0.98) CHECK(roll.db[i] <= 1e-9, "%.1f Hz-en, a hangfal alsó pontja alatt nincs emelés (%.3f dB)", g[i], roll.db[i]);

    // Simítás a mélyben: a keskeny csúcsból annyi vágás, amennyi 1/6 oktávra simítva látszik (a meglévő smoothSpectrum szerint)
    const Curve peak = [](double f) { return bump(f, 100.0, 10.0, 1.0 / 24.0); };
    const auto narrow = curveOf({ curvePoint(1, peak, flat) });
    std::vector<FreqPoint> fp;
    for (double f : g) fp.push_back({ static_cast<float>(f), static_cast<float>(peak(f)), 0.0f });
    double sm = 0.0;
    for (const auto& p : smoothSpectrum(fp, 6)) sm = std::max(sm, static_cast<double>(p.magDb));
    CHECK(-at(narrow.db, 100.0) <= sm + 0.05 && -at(narrow.db, 100.0) > 0.85 * sm, "10 dB-es, keskeny csúcs: %.2f dB vágás (1/6 oktávra simítva %.2f dB)",
          -at(narrow.db, 100.0), sm);

    // Simítás fent: az 1/6 oktávos fésű 100–200 Hz-en javítandó, 2–6 kHz-en a mikrofon helyétől függő részlet
    const Curve comb = [](double f) { return (f < 220.0 || f > 1500.0) ? 5.0 * std::sin(2.0 * M_PI * 3.0 * std::log2(f / 100.0)) : 0.0; };
    const auto c = curveOf({ curvePoint(1, comb, flat) });
    const auto swing = [&](double a, double b) {
        double mn = 1e9, mx = -1e9;
        for (size_t i = 0; i < g.size(); ++i) if (g[i] >= a && g[i] <= b) { mn = std::min(mn, c.db[i]); mx = std::max(mx, c.db[i]); }
        return mx - mn;
    };
    CHECK(swing(100.0, 200.0) > 5.0 && swing(2000.0, 6000.0) < 2.0, "1/3 oktávos hullám követése: 100–200 Hz-en %.1f dB, 2–6 kHz-en %.1f dB",
          swing(100.0, 200.0), swing(2000.0, 6000.0));

    // Sávszélek
    const auto tilt = curveOf({ curvePoint(1, [](double f) { return f > 5000.0 ? 8.0 : (f < 60.0 ? 8.0 : 0.0); }, flat) });
    CHECK(at(tilt.db, 7000.0) < -5.0 && std::abs(at(tilt.db, 15500.0)) < 1e-9 && std::abs(tilt.db.front()) < 0.5,
          "7 kHz-en javít (%.1f dB), 14 kHz fölött és 20 Hz-en nem (%.2f, %.2f dB)", at(tilt.db, 7000.0), at(tilt.db, 15500.0), tilt.db.front());
    std::printf("   -> legnagyobb emelés %.2f dB, legnagyobb vágás %.2f dB, alsó pont %.1f Hz\n", hi, lo, roll.lowCutoffHz);
}

static void dips() {
    std::printf("[D2] Részletes korrekció: a mély kioltás kihagyása\n");
    const Curve flat = [](double) { return 0.0; };
    const Curve notch = [](double f) { return bump(f, 120.0, -24.0, 0.09); };
    const auto r = curveOf({ curvePoint(1, notch, flat) });
    CHECK(r.dipsHz.size() == 1 && std::abs(oct(r.dipsHz[0], 120.0)) < 0.05, "a kioltás megvan (%zu db, %.0f Hz)", r.dipsHz.size(),
          r.dipsHz.empty() ? 0.0 : static_cast<double>(r.dipsHz[0]));
    CHECK(at(r.db, 120.0) < 0.05, "a kioltásban nincs emelés (%.2f dB)", at(r.db, 120.0));
    DetailedLimits off;
    off.dipDb = 99.0;
    const auto ctrl = curveOf({ curvePoint(1, notch, flat) }, {}, off);
    CHECK(at(ctrl.db, 120.0) > 2.5 && ctrl.dipsHz.empty(), "ellenpróba: kihagyás nélkül emelne (%.2f dB)", at(ctrl.db, 120.0));

    // Csak kioltás van: nincs mit ajánlani, és az ok ki van mondva
    std::vector<DetailedPoint> p;
    for (int i = 0; i < 3; ++i) p.push_back(curvePoint(i + 1, notch, notch));
    const auto d = computeDetailedCorrection(p, {}, MeasureConfig{});
    CHECK(d.ok && d.advice == DetailedAdvice::None && (d.reasons & kDetailedHasDips), "csak mély kioltás: nincs ajánlás, az ok jelölve (0x%x)", d.reasons);
}

static void guards() {
    std::printf("[D3] Részletes korrekció: a védett sávban mért érték nem számít\n");
    const Curve flat = [](double) { return 0.0; };
    const auto room = [](double f) { return bump(f, 60.0, 6.0, 0.8); };
    const auto hum = [&](double f) { return room(f) + bump(f, 50.0, 15.0, 0.06); };
    const std::vector<DetailedGuard> z{ { 46.0f, 54.5f } };
    const auto a = curveOf({ curvePoint(1, room, flat) }, z), b = curveOf({ curvePoint(1, hum, flat) }, z);
    const auto open = curveOf({ curvePoint(1, hum, flat) }), clean = curveOf({ curvePoint(1, room, flat) });
    // A pontok a teljes görbéből igazodnak a középhez; a brumm 300 Hz alatt van, ezért a két bemenet a sávon kívül azonos
    for (size_t i = 0; i < a.db.size(); ++i) {
        const double f = detailedGrid()[i], leak = bump(f, 50.0, 15.0, 0.06);
        if (f < 46.0 || f > 54.5) CHECK(leak < 3.5, "a teszt brummja a sávon kívül kicsi (%.2f dB)", leak);
    }
    double inside = 0.0;
    for (size_t i = 0; i < a.db.size(); ++i) if (detailedGrid()[i] >= 46.0 && detailedGrid()[i] <= 54.5) inside = std::max(inside, std::abs(a.db[i] - b.db[i]));
    CHECK(std::abs(at(open.db, 50.0) - at(clean.db, 50.0)) > 3.0, "ellenpróba: védelem nélkül a brumm %.1f dB-lel mélyebb vágást ad",
          at(clean.db, 50.0) - at(open.db, 50.0));

    // Bitre ugyanaz, bármi áll a sávban
    DetailedPoint x = curvePoint(1, room, flat), y = x;
    std::mt19937 g(7);
    for (size_t i = 0; i < y.ch[0].db.size(); ++i)
        if (detailedGrid()[i] >= 46.0 && detailedGrid()[i] <= 54.5) y.ch[0].db[i] += static_cast<float>(static_cast<int>(g() % 60) - 20);
    const auto cx = curveOf({ x }, z), cy = curveOf({ y }, z);
    CHECK(cx.db == cy.db && cx.lowCutoffHz == cy.lowCutoffHz && cx.dipsHz == cy.dipsHz, "a védett sáv tartalma bitre semmit nem változtat");
    const DetailedError ex = detailedError(x.ch[0].db, cx.db, {}, z), ey = detailedError(y.ch[0].db, cx.db, {}, z);
    CHECK(ex.bass == ey.bass && ex.peaks == ey.peaks, "a kihagyásos ellenőrzés számai sem");
    // A sávon belül a két szél közül a 0 dB-hez közelebbi
    const double l = at(cx.db, 45.0), h = at(cx.db, 56.0), m = at(cx.db, 50.0);
    CHECK(m < 0.0 && std::abs(m) <= std::min(std::abs(l), std::abs(h)) + 0.6, "a sávban a kisebbik szomszédos vágás marad: %.2f (szélek: %.2f és %.2f dB)", m, l, h);
    // Két, átfedő és fordított sorrendű sáv; a teljes rácsot lefedő sáv: nincs korrekció
    const auto two = curveOf({ x }, { { 50.0f, 54.5f }, { 46.0f, 51.0f } });
    CHECK(two.db == cx.db, "átfedő sávok: ugyanaz, mint az egyesített");
    const auto all = curveOf({ x }, { { 1.0f, 30000.0f } });
    CHECK(std::all_of(all.db.begin(), all.db.end(), [](double v) { return v == 0.0; }), "ha minden védett, nincs korrekció");
    std::printf("   -> 15 dB-es brumm 50 Hz-en: a vágás védelem nélkül %.1f, védelemmel %.1f dB (brumm nélkül %.1f)\n", at(open.db, 50.0), at(b.db, 50.0), at(clean.db, 50.0));
}

static void plainAverage() {
    std::printf("[D4] Részletes korrekció: egyenlő súlyú teljesítményátlag, a szórás nem számít\n");
    const Curve flat = [](double) { return 0.0; };
    // Két pontsor ugyanazzal a teljesítményátlaggal: az egyikben egyformák a pontok, a másikban 80 Hz körül erősen szórnak
    const auto shape = [](double f) { return bump(f, 80.0, 1.0, 0.4); };
    const auto avgDb = [&](double f) { const double d = 8.0 * shape(f); return 10.0 * std::log10(0.5 * (std::pow(10.0, d / 10.0) + std::pow(10.0, -d / 10.0))); };
    const std::vector<DetailedPoint> same{ curvePoint(1, avgDb, flat), curvePoint(2, avgDb, flat) };
    const std::vector<DetailedPoint> spread{ curvePoint(1, [&](double f) { return 8.0 * shape(f); }, flat), curvePoint(2, [&](double f) { return -8.0 * shape(f); }, flat) };
    const auto a = curveOf(same), b = curveOf(spread), c = curveOf({ spread[1], spread[0] });
    double d = 0.0, o = 0.0, big = 0.0;
    for (size_t i = 0; i < a.db.size(); ++i) {
        d = std::max(d, std::abs(a.db[i] - b.db[i]));
        o = std::max(o, std::abs(c.db[i] - b.db[i]));
        big = std::max(big, std::abs(a.db[i]));
    }
    CHECK(big > 3.0 && d < 1e-4 && o < 1e-9, "azonos átlag: azonos korrekció (eltérés %.2g dB), a sorrend sem számít (%.2g dB)", d, o);
    // Egy pont háromszor: ugyanaz, mint egyszer
    const auto one = curveOf({ spread[0] }), three = curveOf({ spread[0], spread[0], spread[0] });
    for (size_t i = 0; i < one.db.size(); ++i) CHECK(std::abs(one.db[i] - three.db[i]) < 1e-9, "háromszor ugyanaz a pont: ugyanaz a korrekció");
}

/** Szokásos, változatos korrekciós görbe a pontossági mérésekhez: +3 dB-es emelés, mély vágások, széles középsáv. */
static DetailedResult sampleResult() {
    const auto mk = [](double s) {
        return [s](double f) {
            return bump(f, 42.0 * s, 9.0, 0.12) + bump(f, 95.0, -7.0, 0.3) + bump(f, 140.0 * s, 11.0, 0.1) + bump(f, 280.0, 5.0, 0.15) +
                   bump(f, 1500.0, -3.0, 0.7) + bump(f, 5000.0, 3.0, 0.8) + (f < 35.0 ? 24.0 * oct(f, 35.0) : 0.0);
        };
    };
    std::vector<DetailedPoint> p;
    for (int i = 0; i < 3; ++i) p.push_back(curvePoint(i + 1, mk(1.0 + 0.004 * i), mk(1.08 + 0.004 * i)));
    return computeDetailedCorrection(p, {}, MeasureConfig{});
}

static void irAccuracy() {
    std::printf("[D5] Részletes korrekció: a minimumfázisú impulzusválasz pontossága és szinttartaléka\n");
    const DetailedResult r = sampleResult();
    CHECK(r.ok && r.irRate == 192000 && r.ir[0].size() == 131072 && r.ir[1].size() == 131072, "192 kHz, 131 072 minta, két oldal");
    double top = 0.0;
    for (const auto& c : r.curve) for (double v : c.db) top = std::max(top, v);
    CHECK(std::abs(r.preampDb + top + 0.1 + std::max(r.levelMatchDb, 0.0)) < 1e-9 && top > 2.5,
          "a szinttartalék a legnagyobb emelés + 0,1 dB, és a szintigazítás: %.2f dB", r.preampDb);
    for (size_t k = 0; k < 2; ++k) {
        const IrResp h(r.ir[k], r.irRate, 1u << 20);
        std::array<double, 4> e{};
        double at0 = 0.0;
        for (size_t i = 0; i < detailedGrid().size(); ++i) {
            const double f = detailedGrid()[i], d = std::abs(h.db(f) - r.preampDb - r.curve[k].db[i]);
            const size_t b = f < 30.0 ? 0 : (f < 60.0 ? 1 : (f < 300.0 ? 2 : 3));
            if (d > e[b]) { e[b] = d; if (d >= *std::max_element(e.begin(), e.end())) at0 = f; }
        }
        std::printf("   -> %s: legnagyobb eltérés a görbétől 20–30 Hz %.3f, 30–60 Hz %.3f, 60–300 Hz %.3f, 300 Hz – 20 kHz %.3f dB (%.0f Hz-nél); csúcs %.3f dB\n",
                    k == 0 ? "bal" : "jobb", e[0], e[1], e[2], e[3], at0, h.maxDb());
        CHECK(*std::max_element(e.begin(), e.end()) < 0.1, "az IR átvitele 0,1 dB-en belül a görbe");
        CHECK(h.maxDb() <= 0.0, "az IR sehol nem emel 0 dB fölé (%.3f dB)", h.maxDb());
        // A két oldal közös tartaléka: ahol nincs korrekció, a szint ugyanaz
        CHECK(std::abs(h.db(16000.0) - r.preampDb) < 0.01, "16 kHz-en a szint a közös tartalék: %.3f dB", h.db(16000.0));
        // Minimumfázisú: a saját amplitúdójából számolt minimumfázisú IR önmaga
        const std::vector<float> mp = minimumPhaseIr(r.ir[k]);
        double num = 0.0, den = 0.0;
        for (size_t i = 0; i < mp.size(); ++i) { num += std::pow(static_cast<double>(mp[i]) - r.ir[k][i], 2); den += std::pow(static_cast<double>(r.ir[k][i]), 2); }
        const double resid = 10.0 * std::log10(num / den + 1e-30);
        const size_t pk = static_cast<size_t>(std::max_element(r.ir[k].begin(), r.ir[k].end(), [](float a, float b) { return std::fabs(a) < std::fabs(b); }) - r.ir[k].begin());
        std::printf("      csúcs a %zu. mintán, eltérés a saját minimumfázisú alakjától %.0f dB\n", pk, resid);
        CHECK(pk == 0 && resid < -60.0, "minimumfázisú: a csúcs az elején van, és a fázisa az amplitúdójából következik");
    }
    // Rövidebb hossz: mennyivel pontatlanabb (tájékoztató; a 0,34 s-os hossz gyenge gépre lehet jó)
    for (size_t n : { size_t{ 32768 }, size_t{ 65536 }, size_t{ 131072 } }) {
        const IrResp h(detailedIr(r.curve[0].db, r.preampDb, kDetailedIrRate, n), kDetailedIrRate, 1u << 20);
        double e = 0.0;
        for (size_t i = 0; i < detailedGrid().size(); ++i) e = std::max(e, std::abs(h.db(detailedGrid()[i]) - r.preampDb - r.curve[0].db[i]));
        std::printf("      hossz %.2f s: legnagyobb eltérés %.3f dB\n", static_cast<double>(n) / kDetailedIrRate, e);
    }
}

/** A meghallgatás két szűrőfájlja: az Egyszerű IR-je a javaslat görbéje, egyik sem emel 0 dB fölé, és a szintjük közel azonos. */
static void listeningPair() {
    std::printf("[D10] Részletes korrekció: az Egyszerű szűrőfájlja és a szintigazítás\n");
    const std::array<std::vector<double>, 2> one{ std::vector<double>(detailedGrid().size(), 1.0), std::vector<double>(detailedGrid().size(), 1.0) };
    const auto flatDb = [](double v) { return std::array<std::vector<double>, 2>{ std::vector<double>(detailedGrid().size(), v), std::vector<double>(detailedGrid().size(), v) }; };
    CHECK(std::abs(detailedLevelDb(one, flatDb(-3.0)) - detailedLevelDb(one, flatDb(0.0)) + 3.0) < 1e-9, "3 dB-lel halkabb szűrő: 3 dB-lel kisebb szint");
    MeasureConfig cfg;
    cfg.smoothingFraction = -1;
    const auto tgt = roomTarget(cfg);
    bool louder = false, quieter = false;
    for (uint32_t seed = 11; seed < 15; ++seed) {
        const BoxRoom room(seed);
        const auto pts = measure(room, 0, 3);
        const DetailedResult r = computeDetailedCorrection(pts, tgt, cfg);
        CHECK(r.ok, "a számítás kész");
        double pw[2][2] = {};   // [Részletes / Egyszerű][súlyozatlan / 200 Hz alatt −6 dB-lel kevesebb mély]
        std::array<std::vector<double>, 2> in2, fd, fs;   // a szoba és a két szűrőfájl mért átvitele
        for (size_t k = 0; k < 2; ++k) {
            const IrResp d(r.ir[k], r.irRate), s(r.simpleIr[k], r.irRate);
            double e = 0.0;
            for (size_t i = 0; i < detailedGrid().size(); ++i) {
                const double f = detailedGrid()[i];
                e = std::max(e, std::abs(s.db(f) - r.simplePreampDb - r.simple[k][i]));
                double in = 0.0;
                for (const auto& q : pts) in += std::pow(10.0, q.ch[k].db[i] / 10.0);
                in2[k].push_back(in);
                fd[k].push_back(d.db(f));
                fs[k].push_back(s.db(f));
                if (f < 40.0 || f > 16000.0) continue;
                for (int j = 0; j < 2; ++j) {
                    const double w = in * (j && f < 200.0 ? 0.25 : 1.0);
                    pw[0][j] += w * std::pow(10.0, d.db(f) / 10.0);
                    pw[1][j] += w * std::pow(10.0, s.db(f) / 10.0);
                }
            }
            CHECK(e < 0.1 && s.maxDb() <= 0.0 && d.maxDb() <= 0.0, "az Egyszerű IR-je a javaslat görbéje (%.3f dB), és egyik sem emel 0 dB fölé", e);
        }
        const double a = 10.0 * std::log10(pw[0][0] / pw[1][0]), b = 10.0 * std::log10(pw[0][1] / pw[1][1]);
        std::printf("   -> %u. szoba: igazítás %+.2f dB; utána a Részletes rózsaszín zajon %+.2f, kevesebb mélynél %+.2f dB-lel tér el\n", seed, r.levelMatchDb, a, b);
        // A szabványos hangosság-súlyozással egyforma; más színképnél az eltérés elkerülhetetlen, de kicsi
        const double kDiff = detailedLevelDb(in2, fd) - detailedLevelDb(in2, fs);
        CHECK(std::abs(kDiff) < 0.05, "a két szűrőfájl becsült hangossága egyforma (%.3f dB)", kDiff);
        CHECK(std::abs(a) < 1.0 && std::abs(b) < 0.5, "más színképnél is közel egyforma a szintjük");
        louder = louder || r.levelMatchDb > 0.1;
        quieter = quieter || r.levelMatchDb < -0.1;
        double top = 0.0, simpleTop = 0.0;
        for (size_t k = 0; k < 2; ++k) {
            for (double v : r.curve[k].db) top = std::max(top, v);
            for (double v : r.simple[k]) simpleTop = std::max(simpleTop, v);
        }
        // Mindig a hangosabb lesz halkabb: a másiknak csak a szinttartaléka van
        CHECK(std::abs(std::max(r.preampDb + top, r.simplePreampDb + simpleTop) + 0.1) < 1e-9, "csak az egyik szűrő halkul (%.2f és %.2f dB)", r.preampDb, r.simplePreampDb);
    }
    CHECK(louder || quieter, "a szintigazításnak van dolga");
}

static void irRates() {
    std::printf("[D6] Részletes korrekció: a konvolver valódi előkészítésével 44,1–384 kHz-en\n");
    const DetailedResult r = sampleResult();
    for (uint32_t sr : { 44100u, 48000u, 96000u, 192000u, 384000u }) {
        const auto k = ee_analyzer::ee::prepareConvKernel(r.ir[0], r.ir[1], r.irRate, sr, 100, false, {}, {});
        CHECK(k.valid(), "a kernel elkészült %u Hz-en", sr);
        const IrResp h(k.left, sr, 1u << 20);
        double e = 0.0;
        for (size_t i = 0; i < detailedGrid().size(); ++i)
            if (detailedGrid()[i] <= 18000.0) e = std::max(e, std::abs(h.db(detailedGrid()[i]) - r.preampDb - r.curve[0].db[i]));
        // 24 kHz fölött, a mintavétel 41 %-áig: fölötte az átmintavételező (Speex) saját felső vágása kezdődik, mint 44,1 kHz-en
        // 18 kHz fölött; 384 kHz-en az IR saját sávjáig
        double up = 0.0;
        const double top = std::min(0.41 * sr, 80000.0);
        for (double f = 24000.0; f < top; f *= 1.05) up = std::max(up, std::abs(h.db(f) - r.preampDb));
        std::printf("   -> %6u Hz: 20 Hz – 18 kHz eltérés %.3f dB, csúcs %.3f dB", sr, e, h.maxDb());
        if (sr >= 96000) std::printf(", 24–%.0f kHz eltérés %.3f dB, a sáv szélén (%.0f kHz) %+.1f dB", top / 1000.0, up, 0.45 * sr / 1000.0, h.db(0.45 * sr) - r.preampDb);
        else std::printf(", 20 kHz-en %+.1f dB", h.db(20000.0) - r.preampDb);
        std::printf("\n");
        CHECK(e < 0.15, "%u Hz: 18 kHz-ig 0,15 dB-en belül", sr);
        CHECK(up < 0.1, "%u Hz: a 24 kHz fölötti rész megmarad (eltérés %.2f dB)", sr, up);
        CHECK(h.maxDb() <= 0.02, "%u Hz: nem emel 0 dB fölé (%.3f dB)", sr, h.maxDb());
    }
    // Ellenpróba: ugyanez 48 kHz-en készült IR-rel 96 kHz-en levágja a 24 kHz fölötti részt
    const auto low = detailedIr(r.curve[0].db, r.preampDb, 48000, 32768);
    const auto k = ee_analyzer::ee::prepareConvKernel(low, low, 48000, 96000, 100, false, {}, {});
    const double v = IrResp(k.left, 96000).db(30000.0);
    CHECK(v < -60.0, "ellenpróba: a 48 kHz-es IR 30 kHz-en %.0f dB", v);
    std::printf("   -> ellenpróba: 48 kHz-es IR 96 kHz-re alakítva 30 kHz-en %.0f dB\n", v);
}

static void leaveOneOut() {
    std::printf("[D7] Részletes korrekció: kihagyásos ellenőrzés számított szobákban\n");
    MeasureConfig cfg;
    cfg.smoothingFraction = -1;
    const auto tgt = roomTarget(cfg);
    const std::vector<double> zero(detailedGrid().size(), 0.0);
    double own = 0.0, held = 0.0, real = 0.0, realMid = 0.0;
    int better = 0;
    constexpr int kRooms = 6;
    for (int n = 0; n < kRooms; ++n) {
        const BoxRoom room(static_cast<uint32_t>(11 + n));
        const auto pts = measure(room, 0, 5), unseen = measure(room, 5, 8);
        const DetailedResult r = computeDetailedCorrection(pts, tgt, cfg);
        CHECK(r.ok && r.folds.size() == 5 && r.points == 5, "5 pontból 5 ellenőrzés");
        if (n == 0) {
            // A kihagyott pont valóban nem vesz részt: az eredmény a többi négyből külön számolva ugyanaz
            for (size_t h = 0; h < 5; ++h) {
                DetailedError e;
                for (size_t k = 0; k < 2; ++k) {
                    std::vector<const std::vector<float>*> v;
                    for (size_t i = 0; i < 5; ++i) if (i != h) v.push_back(&pts[i].ch[k].db);
                    const DetailedError x = detailedError(pts[h].ch[k].db, detailedCurve(v, tgt).db, tgt);
                    e.bass += 0.5 * x.bass;
                    e.mid += 0.5 * x.mid;
                }
                CHECK(r.folds[h].pointId == pts[h].id && std::abs(r.folds[h].err.detailed.bass - e.bass) < 1e-12 && std::abs(r.folds[h].err.detailed.mid - e.mid) < 1e-12,
                      "a(z) %zu. kihagyott pont a többi négyből számolva", h + 1);
            }
        }
        DetailedError a, b;
        for (const auto& p : unseen)
            for (size_t k = 0; k < 2; ++k) {
                const double w = 0.5 / static_cast<double>(unseen.size());
                detailed_detail::add(a, detailedError(p.ch[k].db, zero, tgt), w);
                detailed_detail::add(b, detailedError(p.ch[k].db, r.curve[k].db, tgt), w);
            }
        const double o = r.own.none.bass - r.own.detailed.bass, hh = r.heldOut.none.bass - r.heldOut.detailed.bass, t = a.bass - b.bass;
        std::printf("   -> %d. szoba: a mélyhang-javulás a saját pontokon %.2f, kihagyásosan %.2f, nem látott helyen %.2f dB; ajánlás %d (okok 0x%x), megmarad %.0f%%\n", n + 1, o, hh, t,
                    static_cast<int>(r.advice), r.reasons, 100.0 * r.keptShare);
        CHECK(std::isfinite(r.keptShare) && r.keptShare >= 0.0 && r.keptShare <= 1.0, "a megmaradó hányad 0 és 1 között");
        own += o / kRooms; held += hh / kRooms; real += t / kRooms; realMid += (a.mid - b.mid) / kRooms;
        better += t > 0.0;
    }
    std::printf("   -> átlag: saját pontokon %.2f, kihagyásosan %.2f, nem látott helyen %.2f dB (300 Hz fölött %.2f dB)\n", own, held, real, realMid);
    CHECK(real > 0.3 && better >= kRooms - 1, "a korrekció nem látott helyen is javít (átlag %.2f dB, %d/%d szoba)", real, better, kRooms);
    CHECK(std::abs(held - real) < std::abs(own - real), "a kihagyásos szám közelebb van a valódihoz, mint a saját pontoké");
}

static void adviceRules() {
    std::printf("[D8] Részletes korrekció: mikor nem ajánlható\n");
    // A szabálytábla kézzel megadott számokon
    const auto rule = [](DetailedError none, DetailedError simple, DetailedError det, uint32_t pre = 0) {
        DetailedResult r;
        r.reasons = pre;
        r.heldOut = { none, simple, det };
        r.folds.resize(3);
        detailedAdvise(r);
        return std::pair(r.advice, r.reasons);
    };
    const DetailedError n{ 3.0, 3.0, 4.2, 2.5 }, s{ 1.5, 3.5, 3.8, 2.5 };
    CHECK(rule(n, s, { 1.6, 2.5, 3.0, 2.2 }) == std::pair(DetailedAdvice::Detailed, 0u), "mindkét sávban javít: Részletes");
    CHECK(rule(n, s, { 1.6, 3.6, 3.9, 2.2 }) == std::pair(DetailedAdvice::Simple, uint32_t{ kDetailedNoGain }), "0,3 dB javulás kevés: Egyszerű");
    CHECK(rule(n, s, { 1.6, 2.5, 3.0, 2.7 }) == std::pair(DetailedAdvice::Simple, uint32_t{ kDetailedNoGain }), "középen ront: Egyszerű");
    CHECK(rule(n, s, { 2.2, 2.0, 3.0, 2.2 }) == std::pair(DetailedAdvice::Simple, uint32_t{ kDetailedPeaksRemain }), "a zúgó csúcsok nagy része megmaradna: Egyszerű");
    // Csak akkor a Részletes, ha arrébb ülve az Egyszerűnél is jobb (a mélyben, legalább 0,2 dB-lel). A 2,6 → 0,7 és 0,7 dB
    // az élő próba szimulált szobája: a kettő egyforma, tehát Egyszerű
    const auto bass = [&](double simple, double det) { return rule({ 2.4, 1.0, 2.6, 1.0 }, { 0.6, 0.4, simple, 1.0 }, { 0.6, 0.4, det, 0.9 }); };
    CHECK(bass(0.7, 0.7) == std::pair(DetailedAdvice::Simple, uint32_t{ kDetailedNotBetter }), "arrébb ülve egyforma: Egyszerű");
    CHECK(bass(0.7, 0.51) == std::pair(DetailedAdvice::Simple, uint32_t{ kDetailedNotBetter }), "0,19 dB előny: Egyszerű");
    CHECK(bass(0.7, 0.5) == std::pair(DetailedAdvice::Detailed, 0u) && bass(0.7, 0.49) == std::pair(DetailedAdvice::Detailed, 0u), "0,20 és 0,21 dB előny: Részletes");
    CHECK(bass(0.5, 0.9) == std::pair(DetailedAdvice::Simple, uint32_t{ kDetailedNotBetter }), "az Egyszerű a jobb: Egyszerű");
    CHECK(rule(n, n, n) == std::pair(DetailedAdvice::None, uint32_t{ kDetailedNoGain }), "egyik sem javít: nincs ajánlás");
    for (uint32_t why : { kDetailedNoData, kDetailedPhoneMic, kDetailedNoisy, kDetailedAlreadyClose })
        CHECK(rule(n, s, { 1.6, 2.5, 3.0, 2.2 }, why) == std::pair(DetailedAdvice::None, why), "kizáró ok (0x%x): nincs ajánlás", why);

    // Végig a számításon, számított szobával
    MeasureConfig cfg;
    cfg.smoothingFraction = -1;
    const auto tgt = roomTarget(cfg);
    const BoxRoom room(11);
    auto pts = measure(room, 0, 3);
    const auto run = [&](std::vector<DetailedPoint> p) { return computeDetailedCorrection(p, tgt, cfg); };
    CHECK(kDetailedMinPoints == 3, "a ponthatár 3 (a lenti esetek ehhez vannak írva)");
    for (size_t k = 1; k <= 2; ++k) {
        const auto r = run({ pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(k) });
        CHECK(r.ok && r.folds.empty() && std::isnan(r.keptShare) && (r.reasons & kDetailedTooFewPoints) && r.advice != DetailedAdvice::Detailed,
              "%zu pont: van szűrő, de nincs „arrébb” szám, és a Részletes nem ajánlott", k);
    }
    const auto three = run(pts);
    CHECK(three.ok && three.folds.size() == 3 && !(three.reasons & (kDetailedTooFewPoints | kDetailedNoisy)), "3 tiszta pont: kihagyásos ellenőrzés, zaj nélkül (0x%x)", three.reasons);

    auto noisy = pts;
    noisy[1].snrDb = 11.0f;
    CHECK(run(noisy).advice == DetailedAdvice::None && (run(noisy).reasons & kDetailedNoisy), "12 dB alatti jel-zaj viszony: nincs ajánlás");
    double lastSnr = 1e9, worst = 0.0;
    for (double level : { 0.0001, 0.0002, 0.0003, 0.0005, 0.001, 0.002, 0.02 }) {
        const auto np = measure(room, 0, 3, level);
        const auto r = run(np);
        double e = 0.0;
        for (size_t i = 0; i < detailedGrid().size(); ++i)
            if (detailedGrid()[i] >= 45.0 && detailedGrid()[i] < 300.0) e = std::max(e, std::abs(r.curve[0].db[i] - three.curve[0].db[i]));
        std::printf("   -> zaj %.4f: jel-zaj viszony a mélyben %.0f dB, a szűrő legnagyobb hibája %.1f dB, zajos: %s\n", level, np[0].ch[0].bassSnrDb, e,
                    (r.reasons & kDetailedNoisy) ? "igen" : "nem");
        CHECK(np[0].ch[0].bassSnrDb < lastSnr, "nagyobb zaj, kisebb jel-zaj viszony");
        lastSnr = np[0].ch[0].bassSnrDb;
        // Ahol a zaj a szűrőt 1 dB-nél jobban elrontaná, ott nincs ajánlás; tiszta mérésnél nincs téves riasztás
        if (e > 1.0) CHECK((r.reasons & kDetailedNoisy) && r.advice == DetailedAdvice::None, "zajos mérés (%.1f dB hiba): nincs ajánlás", e);
        if (e < 0.05) CHECK(!(r.reasons & kDetailedNoisy), "alig zajos mérés: nem riaszt");
        worst = std::max(worst, e);
    }

    CHECK(worst > 5.0, "a sor legzajosabb mérése valóban használhatatlan (%.1f dB hiba)", worst);

    auto phone = pts;
    phone[2].phoneMic = true;
    const auto rp = run(phone);
    CHECK(!rp.ok && rp.ir[0].empty() && rp.advice == DetailedAdvice::None && (rp.reasons & kDetailedPhoneMic), "telefonos ponttal nincs korrekció");
    CHECK(!run({}).ok && (run({}).reasons & kDetailedNoData), "pont nélkül nincs adat");
    StoredPoint noIr = room.point(0);
    noIr.irs.pop_back();
    CHECK(!detailedPoint(noIr, kSr, {}).complete(), "hiányzó jobb oldali IR: a pont nem használható");
    auto mixed = pts;
    mixed.push_back(detailedPoint(noIr, kSr, {}));
    CHECK(run(mixed).points == 3 && run(mixed).curve[0].db == three.curve[0].db, "a hiányos pont kimarad, a többit nem befolyásolja");

    // A cél közelében lévő szoba: nincs mit javítani
    std::vector<DetailedPoint> flat;
    for (int i = 0; i < 3; ++i) flat.push_back(curvePoint(i + 1, [](double f) { return 0.6 * std::sin(std::log2(f)); }, [](double f) { return 0.5 * std::cos(std::log2(f)); }));
    const auto rf = computeDetailedCorrection(flat, {}, MeasureConfig{});
    CHECK(rf.advice == DetailedAdvice::None && (rf.reasons & kDetailedAlreadyClose), "a cél közelében nincs ajánlás (0x%x)", rf.reasons);
    // Megszakítás
    int calls = 0;
    CHECK(!computeDetailedCorrection(pts, tgt, cfg, {}, [&] { return ++calls > 1; }).ok && calls == 2, "a megszakítás leállítja a számítást");
}

/** A mérés valódi útja: sweep, szintetikus szoba, a mérésvezénylő kiértékelése megtartott IR-rel, majd a számítás munkaszálon. */
static void fromMeasurement() {
    std::printf("[D9] Részletes korrekció: a mérés valódi kiértékeléséből, munkaszálon\n");
    MeasureConfig cfg;
    cfg.keepIr = true;
    cfg.smoothingFraction = -1;
    cfg.targetType = "flat";
    cfg.micCal = { { 20.0f, 0.0f, 0.0f }, { 1000.0f, 0.0f, 0.0f }, { 4000.0f, 2.0f, 0.0f }, { 20000.0f, 2.0f, 0.0f } };
    std::vector<StoredPoint> stored;
    std::array<SyntheticRoom, 2> sides;
    sides[0].acousticFilters = { { 1, 60.0f, 7.0f, 4.0f }, { 1, 150.0f, -4.0f, 1.0f } };
    sides[1].acousticFilters = { { 1, 75.0f, 8.0f, 4.0f }, { 1, 400.0f, 3.0f, 1.0f } };
    for (int id = 1; id <= 3; ++id) {
        StoredPoint p;
        p.id = id;
        p.channel = "both";
        p.snrDb = 40.0f;
        for (size_t k = 0; k < 2; ++k) {
            sides[k].noiseLevel = 0.0002f;
            MeasurementManager mgr;
            const MeasureResult r = mgr.analyzeRecording(cfg, kSr, r0Recording(cfg, kSr, sides[k]));
            CHECK(r.success && !r.longIr.empty(), "a mérés kiértékelése sikeres, az IR megvan");
            (k == 0 ? p.rawLeft : p.rawRight) = r.rawResponse;
            p.irs.push_back({ k == 0 ? "left" : "right", r.longIr, r.longIrPeak, cfg.durationSec, r.longIrPre });
        }
        stored.push_back(std::move(p));
    }
    const auto t0 = std::chrono::steady_clock::now();
    const DetailedResult r = std::async(std::launch::async, [&] {
        std::vector<DetailedPoint> pts;
        for (const auto& p : stored) pts.push_back(detailedPoint(p, kSr, cfg.micCal));
        return computeDetailedCorrection(pts, buildTargetCurve(stored[0].rawLeft, cfg), cfg);
    }).get();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.ok && r.points == 3, "a számítás kész");
    for (size_t k = 0; k < 2; ++k) {
        // A várt korrekció a szoba ismert szűrőinek ellentettje (a mikrofon kalibrációs görbéje levonva), a közép szintjéhez igazítva
        double mid = 0.0;
        int n = 0;
        const auto known = [&](double f) {
            double v = 0.0;
            for (const auto& b : sides[k].acousticFilters) v += roomFilterDb(b, static_cast<float>(f));
            return v - std::clamp(2.0 * oct(f, 1000.0) / 2.0, 0.0, 2.0);
        };
        for (double f : detailedGrid()) if (f >= 300.0 && f <= 3000.0) { mid += known(f); ++n; }
        mid /= n;
        for (double f : { 60.0, 75.0, 110.0, 250.0, 700.0, 2000.0, 6000.0 }) {
            const double want = std::clamp(mid - known(f), -12.0, 3.0), got = at(r.curve[k].db, f);
            CHECK(std::abs(want - got) < 0.8, "%s, %.0f Hz: %.2f dB (várt kb. %.2f)", k == 0 ? "bal" : "jobb", f, got, want);
        }
    }
    // Az ajánlás a kihagyásos számokból, a két korrekció különbsége szerint
    const bool better = r.heldOut.simple.bass - r.heldOut.detailed.bass >= kDetailedMinAdvantageDb;
    CHECK(r.advice == (better ? DetailedAdvice::Detailed : DetailedAdvice::Simple) && r.heldOut.detailed.bass < 0.6 && r.heldOut.none.bass > 1.5,
          "három egyforma hely: mindkettő javít (%.2f → Egyszerű %.2f, Részletes %.2f dB)", r.heldOut.none.bass, r.heldOut.simple.bass, r.heldOut.detailed.bass);
    std::printf("   -> a mélyben %.2f → %.2f dB; a teljes számítás 3 pontból %.0f ms\n", r.heldOut.none.bass, r.heldOut.detailed.bass, ms);
}

static void all() {
    limits();
    dips();
    guards();
    plainAverage();
    irAccuracy();
    listeningPair();
    irRates();
    leaveOneOut();
    adviceRules();
    fromMeasurement();
}

} // namespace detailed
