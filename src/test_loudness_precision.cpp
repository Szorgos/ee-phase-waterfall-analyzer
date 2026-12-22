/**
 * @file test_loudness_precision.cpp
 * @brief A hangosságkompenzáció IIR módjának (ee::Loudness, loudMode = 0) pontossága, a valódi feldolgozáson mérve.
 *
 * Az elvárt görbét és az elvárt kimenetet kétszeres pontosságú számítás adja, nem a mért kód: a sávok erősítése a
 * vendorolt görbetáblákból jön, a sávhatárok (összevont Linkwitz–Riley polcok) analóg alakja itt, double-ban van újra
 * leírva. Az eltérés így csak a mért kód hibája; a sávos közelítés saját hullámzása nem számít bele.
 *
 *   [0] a referencia önellenőrzése: a double időtartományi kaszkád = a zárt alakú görbe; a görbe a táblát követi;
 *   [1] amplitúdómenet: impulzusválasz + DFT a double görbéhez képest, 10 Hz – 20 kHz; lecsengés; véges kimenet;
 *   [2] hosszú zaj, utána csend: nincs NaN/végtelen, nincs elúszás, a csend csend marad;
 *   [3] hangerőváltás: a váltás utáni jel az elvárt, a csúcs nem nagyobb, és a kattanás (4 kHz fölötti maradék) nem
 *       nagyobb, mint egy blokk alatti, 32 mintás lépcsőkkel, double-ban számolt váltásnál;
 *   [4] a kimenet független a blokkmérettől;
 *   [5] 176,4 kHz-től az IIR mód helyett az FFT 512 fut, a jelentett késleltetéssel együtt;
 *   [6] biztonsági őr: NaN, végtelen és túlcsordulás után a blokk csend, utána a szűrő újra pontos;
 *   [7] mód-, görbe-, szűrőszám- és rátaváltások zajjal: minden minta véges és korlátos.
 *
 * Futtatás:  test_loudness_precision               a fenti ellenőrzések (kilépési kód: hibák száma > 0 -> 1)
 *            test_loudness_precision --meres F.csv  teljes rács CSV-be, ítélet nélkül
 *            test_loudness_precision --valtas       a hangerőváltás teljes rácsa, ítélet nélkül
 *            test_loudness_precision --szinusz      szinuszos ellenőrző mérés (az impulzusos mérés igazolása)
 *            test_loudness_precision --cpu          CPU-igény és a hangerőváltás blokkideje (nem Windowson)
 */#include "ee_dsp.hpp"
#include "param_block.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <ctime>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include <generated/iso226/defs.h>
#include <generated/iso226/fletcher_munson.h>
#include <generated/iso226/iso226-2003.h>
#include <generated/iso226/iso226-2023.h>
#include <generated/iso226/robinson_dadson.h>

using namespace ee_analyzer;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static const double kPi = 3.14159265358979323846;
static constexpr double kLimitDb = 0.1;          // ennyi eltérés fogadható el
static constexpr size_t kStepLen = 32;           // szintváltáskor ennyi mintánként változik a referencia
static const int kFilters[5] = { 16, 24, 32, 48, 64 };
static const char* const kStdName[5] = { "Flat", "ISO 226:2003", "Fletcher-Munson", "Robinson-Dadson", "ISO 226:2023" };
static const char* const kApproxName[5] = { "16 szűrő", "24 szűrő", "32 szűrő", "48 szűrő", "64 szűrő" };

// ============================================================ kétszeres pontosságú referencia

static const lsp::freq_curve_t* curveOf(int std) {
    switch (std) {
        case 1: return &lsp::iso226_2003_curve;
        case 2: return &lsp::fletcher_munson_curve;
        case 3: return &lsp::robinson_dadson_curve;
        case 4: return &lsp::iso226_2023_curve;
        default: return nullptr;
    }
}

/** A sávok határfrekvenciái (n - 1 darab) és erősítései (n darab). */
struct Bands {
    std::vector<double> edge, gain;
};

static Bands bandsFor(int std, double volume, int approx, double fs) {
    const int n = kFilters[approx];
    Bands r;
    const lsp::freq_curve_t* c = curveOf(std);
    const double fmin = c ? c->fmin : 10.0, fmax = c ? c->fmax : 24000.0;
    const double kf = std::log(fmax / fmin) / (n - 1);
    for (int i = 0; i + 1 < n; ++i) r.edge.push_back(std::min(fmin * std::exp((i + 0.5) * kf), 0.49 * fs));
    if (!c) {
        r.gain.assign(n, std::pow(10.0, volume / 20.0));
        return r;
    }
    const double vol = std::clamp(volume + 83.0, double(c->amin), double(c->amax)) - c->amin;
    const double step = (double(c->amax) - c->amin) / (c->curves - 1);
    const int nc = std::min(int(vol / step), int(c->curves) - 2);
    const double frac = vol / step - nc;
    // A görbetábla indexe egész: a mért kód float-ban csonkol, ezért az index (és csak az) itt is float. Így egy
    // éppen egész indexnél nem egy tábla-lépésnyi (nem számábrázolási) eltérést mérnénk.
    const float rfminF = 1.0f / c->fmin, dfF = std::log(c->fmax * rfminF);
    const float kfF = dfF / static_cast<float>(n - 1), kdfF = static_cast<float>(c->hdots - 1) / dfF;
    for (int i = 0; i < n; ++i) {
        const float f = c->fmin * std::exp(static_cast<float>(i) * kfF);
        size_t idx = 0;
        if (f <= c->fmin) idx = 0;
        else if (f >= c->fmax) idx = c->hdots - 1;
        else idx = static_cast<size_t>(std::log(f * rfminF) * kdfF);
        const double db = ((1.0 - frac) * c->data[nc][idx] + frac * c->data[nc + 1][idx]) / 100.0;
        r.gain.push_back(std::pow(10.0, db / 20.0));
    }
    return r;
}

/** Egy másodfokú analóg szakasz; p = s / (f0 frekvenciára torzított körfrekvencia). */
struct Analog {
    double t[3], b[3], f0;
};

/**
 * Butterworth felső polc, n szakasz: nagy frekvencián G, nullán 1 (az LSP BWC HISHELF-je Q = 0 mellett). Az LRX
 * szűrő ennek kétszer egymás után, sqrt(G)-vel és kétszeres szakaszszámmal vett alakja.
 */
static void hiShelf(std::vector<Analog>& out, double G, double f0, int n, int j) {
    const double gain = std::sqrt(G), fg = std::exp(std::log(gain) / (2.0 * n));
    const double c2 = 2.0 * std::cos((2 * j + 1) * kPi / (4.0 * n));
    const double k = (j == 0) ? gain : 1.0;
    out.push_back({ { k / fg, k * c2, k * fg }, { fg, c2, 1.0 / fg }, f0 });
}

/**
 * A teljes lánc szakaszai. Két szomszédos sáv közös határán az LSP két polcot tesz (az alsó sáv 1/g_i-vel, a felső
 * g_i+1-gyel); a mért kódban ezek egyetlen felső polccá (g_i+1 / g_i) vannak összevonva. A legalsó sáv erősítése közös.
 */
static std::vector<Analog> design(const Bands& bd, int approx) {
    const int n = 2 * (approx + 1);
    std::vector<Analog> s;
    for (size_t i = 0; i + 1 < bd.gain.size(); ++i) {
        const double g = std::sqrt(bd.gain[i + 1] / bd.gain[i]);
        for (int rep = 0; rep < 2; ++rep) {
            for (int j = 0; j < n; ++j) {
                hiShelf(s, g, bd.edge[i], n, j);
                if (i == 0 && rep == 0 && j == 0) for (double& v : s.back().t) v *= bd.gain[0];
            }
        }
    }
    return s;
}
/** A lánc erősítése (dB) f-en, bilineáris frekvenciatorzítással, zárt alakban (nincs kioltásos művelet). */
static double refDb(const std::vector<Analog>& s, double f, double fs) {
    const double w = std::tan(kPi * f / fs);
    double db = 0.0;
    for (const Analog& a : s) {
        const double x = w / std::tan(kPi * a.f0 / fs);
        const std::complex<double> num(a.t[0] - a.t[2] * x * x, a.t[1] * x), den(a.b[0] - a.b[2] * x * x, a.b[1] * x);
        db += 10.0 * std::log10(std::norm(num) / std::norm(den));
    }
    return db;
}

/** Double együtthatós, double állapotú kaszkád (DF-II transzponált, mint az LSP-é): az elvárt kimenet. */
struct RefCascade {
    struct Sec { double b0, b1, b2, a1, a2, z1 = 0.0, z2 = 0.0; };
    std::vector<Sec> s;

    void set(const std::vector<Analog>& a, double fs) {
        s.resize(a.size());
        double lastF = -1.0, kf = 0.0;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].f0 != lastF) { lastF = a[i].f0; kf = 1.0 / std::tan(kPi * lastF / fs); }
            const double T0 = a[i].t[0], T1 = a[i].t[1] * kf, T2 = a[i].t[2] * kf * kf;
            const double B0 = a[i].b[0], B1 = a[i].b[1] * kf, B2 = a[i].b[2] * kf * kf, N = 1.0 / (B0 + B1 + B2);
            Sec& q = s[i];
            q.b0 = (T0 + T1 + T2) * N; q.b1 = 2.0 * (T0 - T2) * N; q.b2 = (T0 - T1 + T2) * N;
            q.a1 = 2.0 * (B2 - B0) * N; q.a2 = (B1 - B2 - B0) * N;
        }
    }
    void process(double* x, size_t n) {
        for (Sec& q : s) {
            double z1 = q.z1, z2 = q.z2;
            for (size_t i = 0; i < n; ++i) {
                const double in = x[i], y = q.b0 * in + z1;
                z1 = q.b1 * in + q.a1 * y + z2;
                z2 = q.b2 * in + q.a2 * y;
                x[i] = y;
            }
            q.z1 = std::fabs(z1) < 1e-200 ? 0.0 : z1;
            q.z2 = std::fabs(z2) < 1e-200 ? 0.0 : z2;
        }
    }
};

// ============================================================ a mért kód és a mérés

static ParamData loudParams(int std, float volume, int approx) {
    ParamData d = transparentParams();
    d.set(kFlagLoudness, true);
    d.loudMode = 0;
    d.loudStd = std;
    d.loudApprox = approx;
    d.loudVolumeDb = volume;
    d.loudHclip = 0;
    return d;
}

/** A mód- és hangerőváltás simítása lefut, az állapot nulla: a mérés tiszta kezdőállapotból indul. */
static void setup(ee::Loudness& l, uint32_t fs, const ParamData& d) {
    l.setSampleRate(fs);
    l.update(d);
    std::vector<float> z(2048, 0.0f), y(2048, 0.0f);
    l.process(z.data(), y.data(), z.size());
    l.reset();
}

static void noise(std::vector<float>& x, size_t n, float amp, uint32_t seed) {
    uint32_t s = seed;
    for (size_t i = 0; i < n; ++i) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        x[i] = amp * (static_cast<float>(s) / 4294967295.0f * 2.0f - 1.0f);
    }
}

static double dftDb(const std::vector<float>& y, double f, double fs) {
    const double w = 2.0 * kPi * f / fs, cr = std::cos(w), ci = -std::sin(w);
    double re = 0.0, im = 0.0;
    for (size_t n0 = 0; n0 < y.size(); n0 += 4096) {
        double pr = std::cos(w * double(n0)), pi = -std::sin(w * double(n0));
        const size_t n1 = std::min(y.size(), n0 + 4096);
        for (size_t n = n0; n < n1; ++n) {
            re += double(y[n]) * pr; im += double(y[n]) * pi;
            const double t = pr * cr - pi * ci;
            pi = pr * ci + pi * cr; pr = t;
        }
    }
    return 10.0 * std::log10(re * re + im * im + 1e-300);
}

static double peakOf(const std::vector<float>& y, size_t a, size_t b) {
    double p = 0.0;
    for (size_t i = a; i < std::min(b, y.size()); ++i) {
        if (!std::isfinite(y[i])) return std::numeric_limits<double>::infinity();
        p = std::max(p, double(std::fabs(y[i])));
    }
    return p;
}
static double rmsOf(const std::vector<float>& y, size_t a, size_t b) {
    double e = 0.0;
    for (size_t i = a; i < b; ++i) e += double(y[i]) * y[i];
    return std::sqrt(e / double(b - a));
}
static double dB(double x) { return 20.0 * std::log10(x + 1e-300); }

static std::vector<double> freqGrid(double fs) {
    std::vector<double> f;
    for (int k = 0; k <= 66; ++k) f.push_back(10.0 * std::pow(2.0, k / 6.0));   // 1/6 oktáv, 10 Hz – 20,5 kHz
    while (f.back() > 0.45 * fs) f.pop_back();
    return f;
}

struct Result {
    double maxErr = 0, errF = 0;            // legnagyobb |eltérés| és a helye
    double maxErrLow = 0, lowF = 0;         // ugyanez 60 Hz-ig
    double maxErrMid = 0, maxErrHigh = 0;   // 60 Hz – 1 kHz, 1 kHz fölött
    double tailDb = -999;                   // az impulzusválasz utolsó tizedének csúcsa a teljes csúcshoz
    double noisePeak = 0, noiseGrowDb = 0;  // zaj: kimeneti csúcs; az utolsó mp RMS-e a 2. mp-hez képest
    double silenceDb = -999;                // csend végén a kimenet csúcsa (dBFS)
    bool finite = true;
    std::vector<double> f, meas, ref;
};

/** Bal csatorna: impulzus; jobb csatorna: zaj (noiseSec), utána csend (a két csatorna szűrője független). */
static Result measure(uint32_t fs, int std, float vol, int approx, double noiseSec, double silenceSec) {
    ee::Loudness l;
    setup(l, fs, loudParams(std, vol, approx));
    const size_t nN = size_t(noiseSec * fs), n = nN + size_t(silenceSec * fs), nIr = std::min<size_t>(n, 4 * size_t(fs));
    std::vector<float> L(n, 0.0f), R(n, 0.0f);
    L[0] = 1.0f;
    noise(R, nN, 0.25f, 12345);
    for (size_t o = 0; o < n; o += 1024) l.process(L.data() + o, R.data() + o, std::min<size_t>(1024, n - o));

    Result r;
    r.finite = std::isfinite(peakOf(L, 0, n)) && std::isfinite(peakOf(R, 0, n));
    const double pk = peakOf(L, 0, nIr);
    r.tailDb = dB(peakOf(L, nIr - nIr / 10, nIr)) - dB(pk);
    r.noisePeak = peakOf(R, 0, nN);
    r.noiseGrowDb = dB(rmsOf(R, nN - fs, nN)) - dB(rmsOf(R, fs, 2 * size_t(fs)));
    r.silenceDb = dB(peakOf(R, n - fs / 2, n));

    const std::vector<Analog> a = design(bandsFor(std, vol, approx, fs), approx);
    std::vector<float> ir(L.begin(), L.begin() + nIr);
    for (double f : freqGrid(fs)) {
        const double m = dftDb(ir, f, fs), e = refDb(a, f, fs);
        double d = std::fabs(m - e);
        if (!std::isfinite(d)) d = 999.0;
        r.f.push_back(f); r.meas.push_back(m); r.ref.push_back(e);
        if (d > r.maxErr) { r.maxErr = d; r.errF = f; }
        if (f <= 60.0 && d > r.maxErrLow) { r.maxErrLow = d; r.lowF = f; }
        if (f > 60.0 && f <= 1000.0) r.maxErrMid = std::max(r.maxErrMid, d);
        if (f > 1000.0) r.maxErrHigh = std::max(r.maxErrHigh, d);
    }
    return r;
}

/** Szinuszos mérés: 2 s beállás után 2 s-on. @return a kimenet szintje a bemenethez képest (dB) */
static double sineDb(uint32_t fs, int std, float vol, int approx, double f, double* peak) {
    ee::Loudness l;
    setup(l, fs, loudParams(std, vol, approx));
    const size_t n = 6 * size_t(fs), n0 = 4 * size_t(fs);
    std::vector<float> L(n), R(n);
    for (size_t i = 0; i < n; ++i) L[i] = R[i] = 0.25f * static_cast<float>(std::sin(2.0 * kPi * f * double(i) / fs));
    for (size_t o = 0; o < n; o += 1024) l.process(L.data() + o, R.data() + o, std::min<size_t>(1024, n - o));
    std::vector<float> seg(L.begin() + n0, L.end());
    if (peak) *peak = peakOf(L, 0, n);
    // a 2 s-os ablakba egész periódus fér (egész Hz-es f)
    return dftDb(seg, f, fs) - 20.0 * std::log10(0.25 * double(seg.size()) / 2.0);
}

/** Hangerőváltás: a vols[k] a k. blokk hangereje. A referencia egy blokk alatt, 32 mintás lépcsőkkel vált, double-ban. */
struct SwitchResult { double outPeak, refPeak, afterErrDb, clickDb, refClickDb; bool finite; };

/** A 4 kHz fölötti maradék csúcsa (három elsőfokú felüláteresztő egymás után): a kattanás mértéke. */
template <class T>
static double clickPeak(const std::vector<T>& x, double fs, size_t from) {
    const double a = std::exp(-2.0 * kPi * 4000.0 / fs);
    double px[3] = {}, py[3] = {}, pk = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        double v = x[i];
        for (int k = 0; k < 3; ++k) { const double y = a * (py[k] + v - px[k]); px[k] = v; py[k] = y; v = y; }
        if (i >= from) pk = std::max(pk, std::fabs(v));
    }
    return pk;
}

static SwitchResult volumeSwitch(uint32_t fs, int approx, const std::vector<float>& vols, size_t block, int std = 1) {
    ee::Loudness l;
    setup(l, fs, loudParams(std, vols[0], approx));
    RefCascade ref;
    Bands cur = bandsFor(std, vols[0], approx, fs);
    ref.set(design(cur, approx), fs);
    const size_t n = vols.size() * block;
    std::vector<float> L(n), R(n, 0.0f);
    std::vector<double> E(n);
    for (size_t i = 0; i < n; ++i) {
        // Mély hangok, lágy indulással: a 4 kHz fölötti maradék így csak a váltásból jöhet
        const double t = double(i) / fs, g = std::min(1.0, 0.5 - 0.5 * std::cos(kPi * std::min(1.0, t / 0.2)));
        L[i] = static_cast<float>(g * (0.2 * std::sin(2.0 * kPi * 30.0 * t) + 0.1 * std::sin(2.0 * kPi * 100.0 * t) +
                                       0.1 * std::sin(2.0 * kPi * 300.0 * t)));
        E[i] = L[i];
    }
    float last = vols[0];
    for (size_t k = 0; k < vols.size(); ++k) {
        const size_t o = k * block;
        l.update(loudParams(std, vols[k], approx));
        l.process(L.data() + o, R.data() + o, block);
        if (vols[k] != last) {
            const Bands next = bandsFor(std, vols[k], approx, fs);
            for (size_t p = 0; p < block; p += kStepLen) {
                Bands mid = next;
                for (size_t j = 0; j < mid.gain.size(); ++j)
                    mid.gain[j] = cur.gain[j] * std::pow(next.gain[j] / cur.gain[j], double(p) / double(block));
                ref.set(design(mid, approx), fs);
                ref.process(E.data() + o + p, std::min<size_t>(kStepLen, block - p));
            }
            cur = next;
            ref.set(design(cur, approx), fs);
            last = vols[k];
        } else {
            ref.process(E.data() + o, block);
        }
    }
    SwitchResult r{};
    double rp = 0.0, errEnd = 0.0, rpEnd = 0.0;
    r.finite = std::isfinite(peakOf(L, 0, n));
    for (size_t i = 0; i < n; ++i) {
        rp = std::max(rp, std::fabs(E[i]));
        if (i >= n - n / 5) {
            errEnd = std::max(errEnd, std::fabs(double(L[i]) - E[i]));
            rpEnd = std::max(rpEnd, std::fabs(E[i]));
        }
    }
    r.outPeak = peakOf(L, 0, n); r.refPeak = rp;
    r.afterErrDb = r.finite ? dB(errEnd / rpEnd) : 999.0;
    r.clickDb = r.finite ? dB(clickPeak(L, fs, fs / 4) / rp) : 999.0;
    r.refClickDb = dB(clickPeak(E, fs, fs / 4) / rp);
    return r;
}
// ============================================================ tesztek

static void testReference() {
    std::printf("[0] A double referencia önellenőrzése\n");
    // Két független számítás: a zárt alakú analóg görbe és az időtartományi double kaszkád impulzusválaszának DFT-je.
    double worst = 0.0;
    for (uint32_t fs : { 48000u, 384000u }) {
        for (int ap : { 0, 2 }) {
            const std::vector<Analog> a = design(bandsFor(1, -20.0, ap, fs), ap);
            RefCascade c;
            c.set(a, fs);
            std::vector<double> x(4 * size_t(fs), 0.0);
            x[0] = 1.0;
            for (size_t o = 0; o < x.size(); o += 4096) c.process(x.data() + o, std::min<size_t>(4096, x.size() - o));
            for (double f : { 10.0, 20.0, 31.5, 63.0, 250.0, 1000.0, 8000.0 }) {
                double re = 0.0, im = 0.0;
                for (size_t i = 0; i < x.size(); ++i) {
                    const double p = 2.0 * kPi * std::fmod(f * double(i) / fs, 1.0);
                    re += x[i] * std::cos(p); im -= x[i] * std::sin(p);
                }
                worst = std::max(worst, std::fabs(10.0 * std::log10(re * re + im * im) - refDb(a, f, fs)));
            }
        }
    }
    CHECK(worst < 0.001, "a double kaszkád és a zárt alakú görbe eltérése legfeljebb %.6f dB (határ 0,001)", worst);

    // A görbe a szabvány tábláját követi (a sávos közelítés hullámzása a 32 szűrős fokozatnál 1,5 dB-en belül).
    double dev = 0.0;
    const lsp::freq_curve_t& c = lsp::iso226_2003_curve;
    const std::vector<Analog> a = design(bandsFor(1, -23.0, 2, 48000), 2);   // -23 dB: a 60 phonos görbe, nincs átkeverés
    for (size_t i = 0; i < c.hdots; i += 20) {
        const double f = c.fmin * std::exp(std::log(c.fmax / c.fmin) * double(i) / (c.hdots - 1));
        dev = std::max(dev, std::fabs(refDb(a, f, 48000) - c.data[6][i] / 100.0));
    }
    CHECK(dev < 1.5, "a referenciagörbe az ISO 226:2003 táblát követi: legfeljebb %.2f dB eltérés (32 szűrő)", dev);
}

static void checkResponse(uint32_t fs, int std, float vol, int ap, double noiseSec, double silenceSec) {
    const Result r = measure(fs, std, vol, ap, noiseSec, silenceSec);
    CHECK(r.finite && r.maxErr <= kLimitDb && r.tailDb < -60.0 && std::fabs(r.noiseGrowDb) < 1.0 && r.silenceDb < -100.0,
          "%5u Hz, %s, %s, %+3.0f dB: legnagyobb eltérés %.4f dB (%.0f Hz-en); lecsengés %.0f dB; zaj-elúszás %+.2f dB; "
          "csendben %.0f dBFS%s", fs, kStdName[std], kApproxName[ap], vol, r.maxErr, r.errF, r.tailDb, r.noiseGrowDb,
          r.silenceDb, r.finite ? "" : "; NaN/VÉGTELEN");
}

static void testResponse() {
    std::printf("[1]–[2] Amplitúdómenet, lecsengés, zaj és csend (határ %.1f dB, 10 Hz – 20 kHz)\n", kLimitDb);
    // Minden ráta és szűrőszám az alapgörbével; a hangerő a két szélső és egy szokásos érték között váltakozik
    const float vols[3] = { -20.0f, -83.0f, 7.0f };
    int k = 0;
    for (uint32_t fs : { 44100u, 48000u, 88200u, 96000u })
        for (int ap = 0; ap < 5; ++ap, ++k) checkResponse(fs, 1, vols[k % 3], ap, 2.0, 2.0);
    // A többi görbe a két szélső rátán, minden szűrőszámmal
    for (int std : { 0, 2, 3, 4 })
        for (int ap = 0; ap < 5; ++ap, ++k) checkResponse((k & 1) ? 44100u : 96000u, std, vols[k % 3], ap, 2.0, 1.0);
}
static std::vector<float> stepVols(float a, float b, size_t before, size_t after) {
    std::vector<float> v(before, a);
    v.insert(v.end(), after, b);
    return v;
}

static void testSwitch() {
    std::printf("[3] Hangerőváltás: csúcs, kattanás és a váltás utáni jel a double referenciához képest\n");
    for (uint32_t fs : { 48000u, 96000u }) {
        const size_t sec = fs / 1024;
        const struct { float a, b; } cases[] = { { -40.0f, 0.0f }, { 0.0f, -60.0f } };
        for (const auto& c : cases) {
            const SwitchResult r = volumeSwitch(fs, 2, stepVols(c.a, c.b, sec, 2 * sec), 1024);
            // A csúcsra 1 dB tartalék jut: a váltás hossza eltér a referenciáétól
            CHECK(r.finite && r.outPeak <= 1.12 * r.refPeak && r.afterErrDb < -80.0 && r.clickDb <= r.refClickDb,
                  "%5u Hz, 32 szűrő, %.0f -> %.0f dB: csúcs %.3f (elvárt %.3f); kattanás %.1f dB (lépcsős váltásnál %.1f dB); "
                  "utána az eltérés %.0f dB", fs, c.a, c.b, r.outPeak, r.refPeak, r.clickDb, r.refClickDb, r.afterErrDb);
        }
    }
}

/** A csővezeték széle: ugyanaz a jel egyben és szabálytalan darabokban, hangerőváltással közben. */
static void testBlocks() {
    std::printf("[4] A kimenet független a blokkmérettől\n");
    const uint32_t fs = 48000;
    for (int ap : { 0, 1, 4 }) {
        const size_t n = 3 * 4096;
        std::vector<float> aL, aR;
        aL.resize(n);
        aR.resize(n);
        noise(aL, n, 0.25f, 77);
        noise(aR, n, 0.25f, 78);
        std::vector<float> bL = aL, bR = aR;
        ee::Loudness a, b;
        setup(a, fs, loudParams(1, -40.0f, ap));
        setup(b, fs, loudParams(1, -40.0f, ap));
        static const size_t sizes[] = { 1, 2, 3, 5, 7, 8, 9, 31, 32, 33, 64, 480, 511, 513, 700 };
        for (size_t part = 0; part < 3; ++part) {
            const float v = part == 0 ? -40.0f : part == 1 ? -10.0f : -25.0f;
            a.update(loudParams(1, v, ap));
            b.update(loudParams(1, v, ap));
            a.process(&aL[part * 4096], &aR[part * 4096], 4096);
            size_t o = 0;
            for (size_t k = part; o < 4096; ++k) {
                const size_t m = std::min(sizes[k % (sizeof(sizes) / sizeof(sizes[0]))], size_t{4096} - o);
                // külön foglalt, pontos méretű puffer: a címellenőrző fordítás a túlolvasást is jelzi
                std::vector<float> l(&bL[part * 4096 + o], &bL[part * 4096 + o] + m), r(&bR[part * 4096 + o], &bR[part * 4096 + o] + m);
                b.process(l.data(), r.data(), m);
                std::copy(l.begin(), l.end(), &bL[part * 4096 + o]);
                std::copy(r.begin(), r.end(), &bR[part * 4096 + o]);
                o += m;
            }
        }
        double d = 0.0;
        for (size_t i = 0; i < n; ++i) d = std::max({ d, std::fabs(double(aL[i]) - bL[i]), std::fabs(double(aR[i]) - bR[i]) });
        CHECK(d < 1e-6 && peakOf(aL, 0, n) > 1e-3, "%s: egyben és 1–700 mintás darabokban az eltérés legfeljebb %.1e", kApproxName[ap], d);
    }
}

/** 176,4 kHz-től az IIR mód helyett az FFT 512. */
static void testHighRate() {
    std::printf("[5] Nagy mintavétel: az IIR mód helyett FFT 512\n");
    for (uint32_t fs : { 96000u, 176400u, 192000u, 352800u, 384000u }) {
        const bool high = fs >= 176400u;
        std::vector<float> aL, aR;
        aL.resize(fs / 2); aR.resize(fs / 2);
        noise(aL, aL.size(), 0.25f, 5);
        noise(aR, aR.size(), 0.25f, 6);
        std::vector<float> bL = aL, bR = aR;
        ee::Loudness a, b;
        ParamData d = loudParams(1, -20.0f, 2);
        a.setSampleRate(fs); b.setSampleRate(48000);
        a.update(d);
        b.update(d);                 // a rátaváltás ágán is: 48 kHz-en még IIR
        const size_t lat48 = b.latency();
        b.setSampleRate(fs);
        const size_t latSwitched = b.latency();
        d.loudMode = 2;
        b.update(d);
        b.reset(); a.reset();
        for (size_t o = 0; o < aL.size(); o += 1024) {
            const size_t m = std::min<size_t>(1024, aL.size() - o);
            a.process(&aL[o], &aR[o], m);
            b.process(&bL[o], &bR[o], m);
        }
        const bool same = std::memcmp(aL.data(), bL.data(), aL.size() * sizeof(float)) == 0 &&
                          std::memcmp(aR.data(), bR.data(), aR.size() * sizeof(float)) == 0;
        const size_t want = !high ? 0 : fs >= 352800u ? 4096 : 2048;
        CHECK(lat48 == 0 && a.latency() == want && latSwitched == want && same == high &&
                  ee::Loudness::effectiveMode(0, fs) == (high ? 2 : 0) && ee::Loudness::effectiveMode(5, fs) == 5,
              "%6u Hz: késleltetés %zu minta (%.1f ms), a kimenet %s az FFT 512 módéval", fs, a.latency(),
              1000.0 * double(a.latency()) / fs, same ? "bitre azonos" : "nem azonos");
    }
}

/** A NaN-őr: a sérült blokk csend, utána a szűrő emléke tiszta. */
static void testGuard() {
    std::printf("[6] Biztonsági őr\n");
    const float bad[] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() };
    for (int mode : { 0, 2 }) {
        for (int hclip : { 0, 1 }) {
            ee::Loudness l, ref;
            ParamData d = loudParams(1, -20.0f, 2);
            d.loudMode = mode;
            d.loudHclip = hclip;
            setup(l, 48000, d);
            setup(ref, 48000, d);
            bool silent = true, finite = true;
            std::vector<float> L(512), R(512), rl, rr;
            for (float b : bad) {
                noise(L, 512, 0.25f, 3);
                R = L;
                L[100] = b;
                l.process(L.data(), R.data(), 512);
                // Az FFT-módban a hibás minta csak a keret végén jut a kimenetre
                for (int k = 0; k < 4; ++k) {
                    if (mode == 0 && k == 0) silent = silent && peakOf(L, 0, 512) == 0.0 && peakOf(R, 0, 512) == 0.0;
                    finite = finite && std::isfinite(peakOf(L, 0, 512)) && std::isfinite(peakOf(R, 0, 512));
                    std::fill(L.begin(), L.end(), 0.0f);
                    std::fill(R.begin(), R.end(), 0.0f);
                    l.process(L.data(), R.data(), 512);
                }
            }
            const uint64_t trips = l.guardTrips();
            // Utána ugyanazt adja, mint egy érintetlen példány
            noise(L, 512, 0.25f, 9);
            R = L; rl = L; rr = L;
            l.reset(); ref.reset();
            l.process(L.data(), R.data(), 512);
            ref.process(rl.data(), rr.data(), 512);
            CHECK(silent && finite && trips == 2 && l.guardTrips() == 2 && L == rl && R == rr && ref.guardTrips() == 0,
                  "mód %d, vágás %s: NaN és végtelen bemenet után véges a kimenet, az őr %llu esetben lépett közbe", mode,
                  hclip ? "be" : "ki", static_cast<unsigned long long>(trips));
        }
    }
    // reset() nélkül is tisztul: a hibás blokk utáni szinusz szintje az ép példányéval egyezik
    ee::Loudness l, ref;
    setup(l, 48000, loudParams(1, -20.0f, 2));
    setup(ref, 48000, loudParams(1, -20.0f, 2));
    std::vector<float> L(48000), R, E, F;
    for (size_t i = 0; i < L.size(); ++i) L[i] = 0.25f * static_cast<float>(std::sin(2.0 * kPi * 100.0 * double(i) / 48000.0));
    E = R = F = L;
    L[10] = std::numeric_limits<float>::quiet_NaN();
    for (size_t o = 0; o < L.size(); o += 480) {
        l.process(&L[o], &R[o], 480);
        ref.process(&E[o], &F[o], 480);
    }
    double e = 0.0;
    for (size_t i = 38400; i < L.size(); ++i) e = std::max({ e, std::fabs(double(L[i]) - E[i]), std::fabs(double(R[i]) - F[i]) });
    CHECK(l.guardTrips() == 1 && e < 1e-5, "NaN után a hang magától helyreáll: 0,8 s múlva az eltérés legfeljebb %.1e", e);
    // Túlcsordulás a kimeneti erősítésen
    ParamData d = loudParams(0, 0.0f, 2);
    d.loudOutputDb = 36.0f;
    setup(l, 48000, d);
    std::vector<float> H(256, 1e38f), H2 = H;
    l.process(H.data(), H2.data(), 256);
    CHECK(peakOf(H, 0, 256) == 0.0 && l.guardTrips() == 2, "float-túlcsordulás a kimeneti erősítésen: a blokk csend");
}

/** Váltások egymás után, zajjal, változó blokkmérettel. */
static void testChanges() {
    std::printf("[7] Mód-, görbe-, szűrőszám-, hangerő- és rátaváltások\n");
    ee::Loudness l;
    uint32_t s = 2463534242u;
    auto rnd = [&](uint32_t n) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s % n; };
    static const uint32_t rates[] = { 44100, 48000, 88200, 96000, 192000 };
    bool finite = true;
    double worst = 0.0;
    for (int k = 0; k < 1500; ++k) {
        if (rnd(40) == 0) { l.setSampleRate(rates[rnd(5)]); l.reset(); }
        ParamData d = loudParams(static_cast<int>(rnd(5)), -83.0f + 0.1f * static_cast<float>(rnd(900)), static_cast<int>(rnd(5)));
        if (rnd(4) == 0) d.loudMode = static_cast<int>(rnd(8));
        if (rnd(3) != 0) l.update(d);
        const size_t n = 1 + rnd(1024);
        std::vector<float> L(n), R(n);
        noise(L, n, 0.25f, 1 + rnd(100000));
        noise(R, n, 0.25f, 1 + rnd(100000));
        l.process(L.data(), R.data(), n);
        const double p = std::max(peakOf(L, 0, n), peakOf(R, 0, n));
        finite = finite && std::isfinite(p);
        worst = std::max(worst, p);
    }
    // 0,25-ös zaj, legfeljebb +7 dB: a csúcs 0,56; a szűrők fázisa miatt négyszeres tartalék
    CHECK(finite && worst < 2.3 && l.guardTrips() == 0, "1500 véletlen váltás: minden minta véges, a csúcs %.2f", worst);
}
// ============================================================ teljes rács (jelentéshez)

static void fullGrid(const char* path) {
    std::FILE* out = std::fopen(path, "w");
    if (!out) { std::printf("nem írható: %s\n", path); g_fail = 1; return; }
    std::fprintf(out, "fs,std,vol,szurok,f,elvart_db,mert_db\n");
    std::printf("fs std vol szurok | maxElt f | <=60Hz f | 60-1k | >1k | lecsenges | zajcsucs | elusz | csend | veges\n");
    struct Set { int std; std::vector<float> vols; };
    const Set sets[] = { { 1, { -83.0f, -60.0f, -40.0f, -20.0f, 0.0f, 7.0f } }, { 4, { -83.0f, -20.0f } }, { 0, { -20.0f } },
                         { 2, { -83.0f, -20.0f } }, { 3, { -83.0f, -20.0f } } };
    for (uint32_t fs : { 44100u, 48000u, 88200u, 96000u }) {   // fölötte FFT 512 fut
        for (const Set& s : sets) for (float v : s.vols) for (int ap = 0; ap < 5; ++ap) {
            const Result r = measure(fs, s.std, v, ap, 10.0, 4.0);
            for (size_t i = 0; i < r.f.size(); ++i)
                std::fprintf(out, "%u,%d,%.0f,%d,%.3f,%.5f,%.5f\n", fs, s.std, v, kFilters[ap], r.f[i], r.ref[i], r.meas[i]);
            std::printf("%u %d %.0f %d | %.3f %.0f | %.3f %.0f | %.3f | %.3f | %.0f | %.4g | %+.2f | %.0f | %s\n", fs, s.std, v,
                        kFilters[ap], r.maxErr, r.errF, r.maxErrLow, r.lowF, r.maxErrMid, r.maxErrHigh, r.tailDb, r.noisePeak,
                        r.noiseGrowDb, r.silenceDb, r.finite ? "igen" : "NEM");
            std::fflush(stdout);
        }
    }
    std::fclose(out);
}

static void fullSwitch() {
    std::printf("fs szurok eset | kattanas (dB) | lepcsos valtasnal | utana | csucs | elvart csucs | veges\n");
    for (uint32_t fs : { 44100u, 48000u, 96000u }) for (int ap = 0; ap < 5; ++ap) {
        const size_t sec = fs / 1024;
        std::vector<float> drag(sec / 2, -60.0f);                 // húzás: 1 s alatt −60 -> 0, blokkonként új érték
        for (size_t k = 0; k <= sec; ++k) drag.push_back(-60.0f + 60.0f * float(k) / float(sec));
        drag.insert(drag.end(), 2 * sec, 0.0f);
        const struct { const char* n; std::vector<float> v; } cases[] = {
            { "-40->0", stepVols(-40.0f, 0.0f, sec, 2 * sec) }, { "0->-60", stepVols(0.0f, -60.0f, sec, 2 * sec) }, { "huzas", drag } };
        for (const auto& c : cases) {
            const SwitchResult r = volumeSwitch(fs, ap, c.v, 1024);
            std::printf("%u %d %s | %.1f | %.1f | %.1f | %.4g | %.4g | %s\n", fs, kFilters[ap], c.n, r.clickDb, r.refClickDb, r.afterErrDb, r.outPeak,
                        r.refPeak, r.finite ? "igen" : "NEM");
            std::fflush(stdout);
        }
    }
}

static void sineCheck() {
    std::printf("fs szurok f | szinusz | elvart | elteres | csucs\n");
    for (uint32_t fs : { 48000u, 96000u }) for (int ap : { 0, 2, 4 }) {
        const std::vector<Analog> a = design(bandsFor(1, -20.0, ap, fs), ap);
        for (double f : { 20.0, 30.0, 50.0, 100.0, 1000.0 }) {
            double pk = 0.0;
            const double m = sineDb(fs, 1, -20.0f, ap, f, &pk), e = refDb(a, f, fs);
            std::printf("%u %d %.0f | %.3f | %.3f | %+.3f | %.4g\n", fs, kFilters[ap], f, m, e, m - e, pk);
            std::fflush(stdout);
        }
    }
}

#if !defined(_WIN32)
static double cpuNow() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return double(t.tv_sec) + 1e-9 * double(t.tv_nsec); }

/** CPU-igény (a szál saját CPU-ideje, a legjobb futás) és a hangerőváltás blokkideje. */
static void cpuReport() {
    std::printf("fs szurok | allando szint, egy mag %%-a | hangerovaltas kozben %%\n");
    for (uint32_t fs : { 48000u, 96000u }) for (int ap = 0; ap < 5; ++ap) {
        ee::Loudness l;
        setup(l, fs, loudParams(1, -20.0f, ap));
        const size_t blocks = fs / 1024 / 2;
        std::vector<float> N, L(1024), R(1024);
        N.resize(blocks * 1024);
        noise(N, N.size(), 0.1f, 7);
        double best[2] = { 1e9, 1e9 };
        for (int rep = 0; rep < 30; ++rep) for (int sw = 0; sw < 2; ++sw) {
            const double t = cpuNow();
            for (size_t b = 0; b < blocks; ++b) {
                if (sw) l.update(loudParams(1, (b & 1) ? -20.0f : -21.0f, ap));
                std::copy_n(&N[b * 1024], 1024, L.begin());
                R = L;
                l.process(L.data(), R.data(), 1024);
            }
            best[sw] = std::min(best[sw], cpuNow() - t);
        }
        const double sec = double(blocks) * 1024 / fs;
        std::printf("%u %d | %.2f | %.2f\n", fs, kFilters[ap], 100 * best[0] / sec, 100 * best[1] / sec);
    }
    std::printf("\nHangerovaltas egy blokkja: fs szurok blokk | update+process us, a blokk idejenek %%-a | valtas nelkul %%\n");
    for (uint32_t fs : { 48000u, 96000u }) for (int ap = 0; ap < 5; ++ap) for (size_t bl : { 32, 128, 256, 1024 }) {
        ee::Loudness l;
        setup(l, fs, loudParams(1, -20.0f, ap));
        std::vector<float> L(bl), R(bl);
        double best = 1e9, plain = 1e9;
        for (int rep = 0; rep < 300; ++rep) {
            noise(L, bl, 0.1f, uint32_t(rep + 1));
            R = L;
            double t = cpuNow();
            l.update(loudParams(1, (rep & 1) ? -20.0f : -21.0f, ap));
            l.process(L.data(), R.data(), bl);
            best = std::min(best, cpuNow() - t);
        }
        l.reset();
        for (int rep = 0; rep < 300; ++rep) {
            noise(L, bl, 0.1f, uint32_t(rep + 1));
            R = L;
            const double t = cpuNow();
            l.process(L.data(), R.data(), bl);
            plain = std::min(plain, cpuNow() - t);
        }
        std::printf("%u %d %zu | %.1f | %.1f%% | %.1f%%\n", fs, kFilters[ap], bl, best * 1e6, 100 * best * fs / double(bl), 100 * plain * fs / double(bl));
    }
}
#endif

int main(int argc, char** argv) {
    ee::initDsp();
    ee::DspScope scope;                 // mint a motorban: a denormális számok nullázva
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "--meres" && argc > 2) { fullGrid(argv[2]); return g_fail ? 1 : 0; }
    if (mode == "--valtas") { fullSwitch(); return 0; }
    if (mode == "--szinusz") { sineCheck(); return 0; }
#if !defined(_WIN32)
    if (mode == "--cpu") { cpuReport(); return 0; }
#endif
    testReference();
    testResponse();
    testSwitch();
    testBlocks();
    testHighRate();
    testGuard();
    testChanges();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nMinden hangosság-pontossági teszt sikeres (%d hiba)\n", g_fail);
    return g_fail ? 1 : 0;
}
