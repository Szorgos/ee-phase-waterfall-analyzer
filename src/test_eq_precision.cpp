/**
 * @file test_eq_precision.cpp
 * @brief Az EQ (ee::Equalizer) biztonsági őre és pontossága, a valódi feldolgozáson mérve.
 *
 * - Őr: NaN-os bemenet és float-túlcsordulás (végtelen kimenet) esetén a blokk csend, az EQ állapota nullázódik, és
 *   utána a szűrő újra helyesen szól; elszálló szűrőnél (384 kHz, 10 Hz, Q 2, −6 dB) a kimenet véges. Ép, nagyon hangos
 *   (+60 dB fölötti) kimenetnél az őr nem lép közbe.
 * - Pontosság (double kaszkád, IIR): RLC BT harang 6 rátán (44,1 … 384 kHz), 10 Hz – 1 kHz, Q 0,5–8, ±6/±12 dB; a mért
 *   impulzusválasz DFT-je és az RLC-modell (room::bassBandResponse) eltérése legfeljebb 0,05 dB, és a szűrő lecseng.
 * - Minden sávtípus × szűrőmód × meredekség 48 kHz-en a double úton fut, és egyezik az LSP float útjával (ott az pontos).
 * - FIR mód: a kernel a pontos impulzusválaszból készül (előjelhelyes, rátafüggetlen).
 * - A sztereó SIMD kaszkád (eq_double_cascade.hpp) minden úton bitre azonos a korábbi, csatornánkénti kaszkáddal: a
 *   kernel magában véletlen szakaszokkal, és a teljes EQ véletlen beállításokkal, 44,1–384 kHz-en, paraméterváltással.
 * - A decramp mintaritkító függvényei (LSP) minden utasításkészleten azonosak a skalár változattal, 0–300 mintán, és nem
 *   írnak a kimenet végén túl; a felfelé mintavételezők ugyanígy, kerekítésig; az EQ x3-as decrampje rövid blokkokkal, csúszkahúzás közben is.
 */
#include "aether_chain.hpp"
#include "ee_dsp.hpp"
#include "eq_double_cascade.hpp"
#include "param_block.hpp"
#include "room/bass_joint.hpp"

#include <lsp-plug.in/dsp/dsp.h>

#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

using namespace ee_analyzer;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static const double kPi = 3.14159265358979323846;

/** Egysávos EQ-beállítás. */
static ParamData oneBand(int type, int mode, int slope, float f0, float gainDb, float q, int eqMode = 0, int decramp = 0) {
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.numBands = 1;
    d.bands[0] = EqBandPod{};
    d.bands[0].type = type;
    d.bands[0].mode = mode;
    d.bands[0].slope = slope;
    d.bands[0].freq = f0;
    d.bands[0].gainDb = gainDb;
    d.bands[0].q = q;
    d.eqMode = eqMode;
    d.eqDecramp = decramp;
    return d;
}

/** Előkészített EQ (a második update() után már nem simít). */
static void setup(ee::Equalizer& eq, uint32_t fs, const ParamData& d) {
    eq.prepare(fs);
    eq.setSampleRate(fs);
    eq.update(d);
    eq.update(d);
    eq.reset();
}

static void processBlocks(ee::Equalizer& eq, std::vector<float>& L, std::vector<float>& R, size_t block = 1024) {
    for (size_t o = 0; o < L.size(); o += block) eq.process(L.data() + o, R.data() + o, std::min(block, L.size() - o));
}

/** Determinisztikus fehér zaj (xorshift32), ±amp. */
static void noise(std::vector<float>& x, float amp, uint32_t seed) {
    uint32_t s = seed;
    for (float& v : x) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        v = amp * (static_cast<float>(s) / 4294967295.0f * 2.0f - 1.0f);
    }
}

static bool allFinite(const std::vector<float>& x) {
    for (float v : x) if (!std::isfinite(v)) return false;
    return true;
}

/** Szinuszos mérés: a kimenet amplitúdója (dB) egy frekvencián, a bemenethez képest (a második fél másodpercben). */
static double toneGainDb(ee::Equalizer& eq, uint32_t fs, double f) {
    const size_t n = fs;   // 1 s
    std::vector<float> L(n), R(n);
    for (size_t i = 0; i < n; ++i) L[i] = R[i] = 0.25f * static_cast<float>(std::sin(2.0 * kPi * f * double(i) / fs));
    processBlocks(eq, L, R);
    std::complex<double> acc = 0.0;
    for (size_t i = n / 2; i < n; ++i) acc += double(L[i]) * std::polar(1.0, -2.0 * kPi * f * double(i) / fs);
    return 20.0 * std::log10(std::abs(acc) / (0.25 * double(n - n / 2) / 2.0));
}

// ============================================================ őr
static void testGuardRunaway() {
    std::printf("[1] Őr: 384 kHz, 10 Hz, Q 2, −6 dB harang (IIR), 2 s zaj + impulzus\n");
    const uint32_t fs = 384000;
    ee::Equalizer eq;
    setup(eq, fs, oneBand(1, 0, 0, 10.0f, -6.0f, 2.0f));
    std::vector<float> L(2 * fs), R(2 * fs);
    noise(L, 0.1f, 12345);
    noise(R, 0.1f, 54321);
    L[0] = R[0] = 1.0f;
    processBlocks(eq, L, R);
    // Az őr szabálya: NaN és végtelen nem jut tovább (az elszálló float szűrő is végtelenig nőne). A double úton itt
    // nincs is elszállás (őr-esetek: 0); a float úton (csak az őr, a double kaszkád nélkül) az őr nulláz.
    CHECK(allFinite(L) && allFinite(R), "a kimenet minden mintája véges (őr-esetek: %llu)",
          static_cast<unsigned long long>(eq.guardTrips()));
}

/**
 * Ép, nagyon hangos kimenet: az őr nem léphet közbe (eddig a limiter kezelte folyamatosan). Szinusz f0-n; a második
 * másodperc minden 1024-es blokkjának csúcsa a legnagyobb blokkcsúcs 90%-a fölött van (nincs néma blokk, nincs
 * újrafelfutás), a kimenet véges, és 1000 (+60 dBFS) fölé megy.
 */
static void testGuardLoudValid() {
    std::printf("[2a] Őr: ép, nagyon hangos kimenet (az őr nem lép közbe)\n");
    struct Case { const char* name; ParamData d; float f; float amp; };
    ParamData two = oneBand(1, 0, 0, 100.0f, 36.0f, 1.0f);   // két azonos helyű +36 dB-es RLC BT harang
    two.numBands = 2;
    two.bands[1] = two.bands[0];
    ParamData lp = oneBand(4, 0, 3, 1000.0f, 0.0f, 12.0f);   // RLC BT aluláteresztő, x4, Q 12
    const Case cases[] = { { "két +36 dB-es harang, 100 Hz", two, 100.0f, 0.5f },
                           { "RLC BT aluláteresztő x4, Q 12, 1 kHz", lp, 1000.0f, 1.0f } };   // f0-n +65 dB
    const uint32_t fs = 48000;
    for (const Case& c : cases) {
        ee::Equalizer eq;
        setup(eq, fs, c.d);
        std::vector<float> L(2 * fs), R(2 * fs);
        for (size_t i = 0; i < L.size(); ++i)
            L[i] = R[i] = c.amp * static_cast<float>(std::sin(2.0 * kPi * c.f * double(i) / fs));
        processBlocks(eq, L, R);
        double peak = 0.0, minBlockPeak = 1e30;
        for (size_t o = fs; o + 1024 <= L.size(); o += 1024) {
            double bp = 0.0;
            for (size_t i = o; i < o + 1024; ++i) bp = std::max(bp, double(std::fabs(L[i])));
            peak = std::max(peak, bp);
            minBlockPeak = std::min(minBlockPeak, bp);
        }
        const double gainDb = 20.0 * std::log10(peak / c.amp);
        CHECK(allFinite(L) && allFinite(R) && peak > 1000.0 && minBlockPeak > 0.9 * peak && eq.guardTrips() == 0,
              "%s: csúcs %.0f (%.1f dB erősítés f0-n), a legkisebb blokkcsúcs a legnagyobb %.1f%%-a, őr-esetek: %llu", c.name,
              peak, gainDb, 100.0 * minBlockPeak / peak, static_cast<unsigned long long>(eq.guardTrips()));
    }
}

/**
 * Végtelen kimenet (float-túlcsordulás): a double kaszkád kimenete float-ra kerekítve végtelen. Az a blokk csend, az
 * őr egyszer lép közbe, és utána a szűrő helyesen szól.
 */
static void testGuardOverflow() {
    std::printf("[2b] Őr: végtelen kimenet float-túlcsordulásból (48 kHz, 1 kHz, +36 dB, Q 1)\n");
    const uint32_t fs = 48000;
    ee::Equalizer eq;
    setup(eq, fs, oneBand(1, 0, 0, 1000.0f, 36.0f, 1.0f));
    std::vector<float> L(1024), R(1024);
    for (size_t i = 0; i < L.size(); ++i) L[i] = R[i] = 1e37f * static_cast<float>(std::sin(2.0 * kPi * 1000.0 * double(i) / fs));
    const uint64_t trips0 = eq.guardTrips();
    eq.process(L.data(), R.data(), L.size());
    bool zero = true;
    for (size_t i = 0; i < L.size(); ++i) zero &= (L[i] == 0.0f && R[i] == 0.0f);
    CHECK(zero && eq.guardTrips() == trips0 + 1, "a túlcsorduló blokk csend lett, az őr egyszer lépett közbe (%llu)",
          static_cast<unsigned long long>(eq.guardTrips() - trips0));
    const double after = toneGainDb(eq, fs, 1000.0);
    CHECK(std::abs(after - 36.0) < 0.05 && eq.guardTrips() == trips0 + 1, "utána a szűrő újra helyesen szól: 1 kHz-en %.3f dB",
          after);
}

static void testGuardNaN() {
    std::printf("[2] Őr: NaN a bemeneten (48 kHz, 1 kHz, +6 dB, Q 1, IIR)\n");
    const uint32_t fs = 48000;
    ee::Equalizer eq;
    setup(eq, fs, oneBand(1, 0, 0, 1000.0f, 6.0f, 1.0f));
    const double before = toneGainDb(eq, fs, 1000.0);
    std::vector<float> L(1024, 0.1f), R(1024, 0.1f);
    L[100] = std::numeric_limits<float>::quiet_NaN();
    const uint64_t trips0 = eq.guardTrips();
    eq.process(L.data(), R.data(), L.size());
    bool zero = true;
    for (size_t i = 0; i < L.size(); ++i) zero &= (L[i] == 0.0f && R[i] == 0.0f);
    CHECK(zero && eq.guardTrips() == trips0 + 1, "a NaN-os blokk csend lett, az őr egyszer lépett közbe (%llu)",
          static_cast<unsigned long long>(eq.guardTrips() - trips0));
    const double after = toneGainDb(eq, fs, 1000.0);
    CHECK(std::abs(after - before) < 0.01 && std::abs(after - 6.0) < 0.05 && eq.guardTrips() == trips0 + 1,
          "utána a szűrő újra helyesen szól: 1 kHz-en %.3f dB (előtte %.3f dB)", after, before);
}

// ============================================================ pontosság (double kaszkád)

/** A DFT egy frekvencián (fázisvektor, 4096 mintánként pontosan újraszámolva), dB. */
static double dftDb(const std::vector<float>& y, double f, double fs) {
    const double w = 2.0 * kPi * f / fs;
    std::complex<double> acc = 0.0;
    const std::complex<double> step = std::polar(1.0, -w);
    for (size_t n0 = 0; n0 < y.size(); n0 += 4096) {
        std::complex<double> ph = std::polar(1.0, -w * double(n0));
        const size_t n1 = std::min(y.size(), n0 + 4096);
        for (size_t n = n0; n < n1; ++n) { acc += double(y[n]) * ph; ph *= step; }
    }
    return 20.0 * std::log10(std::abs(acc));
}

/** Az EQ impulzusválasza (bal csatorna). */
static std::vector<float> impulseResponse(uint32_t fs, const ParamData& d, size_t n, bool* doublePath = nullptr) {
    ee::Equalizer eq;
    setup(eq, fs, d);
    std::vector<float> L(n, 0.0f), R(n, 0.0f);
    L[0] = 1.0f;
    processBlocks(eq, L, R);
    if (doublePath) *doublePath = eq.doublePathActive();
    return L;
}

static void testAccuracyGrid() {
    std::printf("[3] IIR pontosság: RLC BT harang, a mért válasz és az RLC-modell (bassBandResponse) eltérése, f0 ± 1 okt.\n");
    const uint32_t rates[] = { 44100, 48000, 96000, 192000, 352800, 384000 };
    const float freqs[] = { 10, 15, 20, 30, 46, 60, 200, 1000 };
    const float qs[] = { 0.5f, 1, 2, 4, 8 };
    const float gains[] = { -12, -6, 6, 12 };
    for (uint32_t fs : rates) {
        double worst = 0.0, worstTail = -400.0;
        bool allDouble = true;
        for (float f0 : freqs)
            for (float q : qs)
                for (float g : gains) {
                    // a leglassabb pólus időállandója kb. 2·(q+1)/ω0; 14 időállandó ≈ −120 dB
                    const double tau = 2.0 * (q + 1.0) / (2.0 * kPi * f0);
                    const size_t n = size_t(std::min(5.0, std::max(0.25, 14.0 * tau)) * fs);
                    bool dbl = false;
                    const std::vector<float> ir = impulseResponse(fs, oneBand(1, 0, 0, f0, g, q), n, &dbl);
                    allDouble = allDouble && dbl;
                    aqulify::room::AutoEqBand ab;
                    ab.type = 1; ab.freq = f0; ab.gainDb = g; ab.q = q;
                    for (int k = -2; k <= 2; ++k) {
                        const double f = f0 * std::pow(2.0, k * 0.5);
                        const double model = 20.0 * std::log10(std::abs(aqulify::room::bassBandResponse(ab, fs, f)));
                        worst = std::max(worst, std::abs(dftDb(ir, f, fs) - model));
                    }
                    // stabilitás: az utolsó 10% csúcsa a teljes csúcshoz képest
                    double pk = 0.0, tail = 0.0;
                    for (size_t i = 0; i < n; ++i) {
                        pk = std::max(pk, double(std::fabs(ir[i])));
                        if (i >= n - n / 10) tail = std::max(tail, double(std::fabs(ir[i])));
                    }
                    worstTail = std::max(worstTail, 20.0 * std::log10(std::max(tail, 1e-30) / pk));
                }
        CHECK(allDouble && worst <= 0.05 && worstTail < -80.0,
              "%6u Hz: legnagyobb eltérés %.4f dB (határ 0,05), lecsengés: az utolsó 10%% csúcsa %.0f dB (határ −80)%s", fs, worst,
              worstTail, allDouble ? "" : ", NEM a double úton");
    }
}

/**
 * Minden sávtípus × szűrőmód × meredekség, 48 kHz, 4 kHz: a double út egyezik az eredeti LSP float úttal. A sáv 4 kHz-en
 * van, mert ott a float út is pontos (mérve, LRX MT x4 létra-vágó: 250 Hz-en 0,05 dB, 1 kHz-en 0,02 dB, 4 kHz-en
 * 0,001 dB az eltérés, vagyis a float út kerekítése f0 csökkenésével nő).
 *
 * Kivétel: ahol a fordító összevonja a szorzást és az összeadást (FMA; Apple Silicon), ott az LSP float útja az LRX MT x4
 * sáváteresztőnél pontatlanabb. Mérve 1002 Hz-en: FMA nélkül 0,0011, Apple Siliconon 0,0054, x86-on FMA-val fordítva
 * 0,0092 dB, miközben a double út 0,00006 dB-t mozdul. A többi 307 eset FMA-val is legfeljebb 0,0007 dB. A kivételnél
 * ezért a float úttal csak 0,015 dB-en belül kell egyeznie, a double út saját értéke viszont ±0,0005 dB-re rögzített.
 */
static void testAllTypesMatchLsp() {
    std::printf("[4] Minden típus × mód × meredekség (48 kHz, 4 kHz, +6 dB, Q 1): double út = LSP float út\n");
    const uint32_t fs = 48000;
    const size_t n = 1 << 16;
    double worst = 0.0, worstStop = 0.0, wF = 0.0, wRef = 0.0;
    int combos = 0, notDouble = 0, wType = 0, wMode = 0, wSlope = 0;
    struct FloatLimited { const char* name; int type, mode, slope; double maxDiff; struct { int i; double db; } pinned[3]; double worst; };
    FloatLimited exceptions[] = {
        { "LRX MT x4 sáváteresztő", static_cast<int>(EqBandType::BandPass), 5, 3, 0.015,
          { { 17, -5.1688 }, { 23, 3.4567 }, { 26, 13.8995 } }, 0.0 },
    };
    const auto gridHz = [](int i) { return 20.0 * std::pow(1000.0, i / 30.0); };
    for (int type = 1; type <= 11; ++type)
        for (int mode = 0; mode <= 6; ++mode)
            for (int slope = 0; slope <= 3; ++slope) {
                ParamData d = oneBand(type, mode, slope, 4000.0f, 6.0f, 1.0f);
                bool dbl = false;
                const std::vector<float> a = impulseResponse(fs, d, n, &dbl);
                std::vector<float> b(n, 0.0f);
                b[0] = 1.0f;
                ee::Equalizer::lspReferenceIir(d, fs, b.data(), n);
                ++combos;
                if (!dbl) ++notDouble;
                FloatLimited* ex = nullptr;
                for (FloatLimited& x : exceptions) if (x.type == type && x.mode == mode && x.slope == slope) ex = &x;
                if (ex)
                    for (const auto& pin : ex->pinned) {
                        const double own = dftDb(a, gridHz(pin.i), fs);
                        CHECK(std::abs(own - pin.db) < 0.0005, "%s: a double út %.0f Hz-en %.6f dB (várt: %.4f ± 0,0005)",
                              ex->name, gridHz(pin.i), own, pin.db);
                    }
                for (int i = 0; i <= 30; ++i) {
                    const double f = gridHz(i);
                    const double rb = dftDb(b, f, fs);
                    if (rb < -60.0) continue;   // a mély vágás alja nem összevethető (float zaj)
                    const double e = std::abs(dftDb(a, f, fs) - rb);
                    if (rb < -30.0) {           // zárótartomány: ott a float út kerekítése nagyobb
                        worstStop = std::max(worstStop, e);
                        continue;
                    }
                    if (ex) {
                        ex->worst = std::max(ex->worst, e);
                    } else if (e > worst) {
                        worst = e;
                        wType = type; wMode = mode; wSlope = slope; wF = f; wRef = rb;
                    }
                }
            }
    CHECK(notDouble == 0 && worst < 0.005 && worstStop < 0.2,
          "%d eset, mind a double úton (%d nem); −30 dB fölött a legnagyobb eltérés %.4f dB (határ 0,005; típus %d, mód %d, "
          "meredekség %d, %.0f Hz, ott %.2f dB), −60…−30 dB között %.4f dB (határ 0,2)", combos, notDouble, worst, wType, wMode,
          wSlope, wF, wRef, worstStop);
    for (const FloatLimited& x : exceptions)
        CHECK(x.worst < x.maxDiff, "kivétel (float referencia): %s, legnagyobb eltérés az LSP float úttól %.4f dB (határ %.3f)", x.name,
              x.worst, x.maxDiff);

    // A legtöbb szakaszból álló sávból 32 darab is elfér a double kaszkádban
    ParamData d = oneBand(11, 4, 3, 1000.0f, 6.0f, 1.0f);   // létra-vágó, LRX (BT), x4
    d.numBands = kMaxEqBands;
    for (uint32_t j = 1; j < kMaxEqBands; ++j) d.bands[j] = d.bands[0];
    bool dbl = false;
    impulseResponse(fs, d, 4096, &dbl);
    CHECK(dbl, "32 sáv a legtöbb szakaszú típusból (LRX létra-vágó, x4): a double úton");
}

/** A FIR mód kimenetének erősítése f0-n (dB). A kernel a double kaszkád impulzusválaszából készül. */
static double firGainDb(uint32_t fs, float f0, float q, float g) {
    const uint32_t n = 1u << (ee::Equalizer::firRankFor(fs) + 2);   // a kernel és a késleltetés is belefér
    const std::vector<float> ir = impulseResponse(fs, oneBand(1, 0, 0, f0, g, q, 1), n);
    return dftDb(ir, f0, fs);
}

/**
 * FIR mód. A kernel hossza minden rátán ~85 ms (firRankFor), ezért a mély, keskeny sávot a FIR mód eleve csak csonkítva
 * adja vissza (ez a FIR mód korlátja, nem a kerekítésé). Az ellenőrzés: a kernel a pontos impulzusválaszból készül, így
 * az eredmény előjelhelyes, és az azonos hosszú (ms) kernel miatt rátafüggetlen. A float úton (régen) 384 kHz-en 10 Hz-en
 * a −6 dB-es vágásból +10,7 dB kiemelés lett, és a 15 Hz-es sáv 192 és 384 kHz-en 6 dB-lel eltért.
 */
static void testFirKernel() {
    std::printf("[5] FIR mód: a kernel a pontos impulzusválaszból (előjel, rátafüggetlenség)\n");
    const double cut = firGainDb(384000, 10.0f, 2.0f, -6.0f);
    CHECK(cut < -0.5 && cut > -6.1, "384 kHz, 10 Hz, Q 2, −6 dB: f0-n %.3f dB (vágás marad: −6,1 … −0,5 dB)", cut);
    const double a = firGainDb(192000, 15.0f, 4.0f, 6.0f), b = firGainDb(384000, 15.0f, 4.0f, 6.0f);
    CHECK(std::abs(a - b) < 0.05 && a > 0.0, "15 Hz, Q 4, +6 dB: 192 kHz-en %.3f dB, 384 kHz-en %.3f dB (eltérés < 0,05 dB)", a, b);
    const double m = firGainDb(48000, 200.0f, 2.0f, 6.0f);
    CHECK(std::abs(m - 6.0) < 0.35, "48 kHz, 200 Hz, Q 2, +6 dB: f0-n %.3f dB (a kernelhossz miatt legfeljebb 0,35 dB-lel kevesebb)", m);
}

/**
 * A csővezetékes double kaszkád (a valódi feldolgozás) és a soros double kaszkád (doubleSequentialIir) összevetése:
 * 1–9 harang (minden csővezeték-maradék), 32 sáv sok szakasszal, 48 és 384 kHz, zaj + impulzus, többféle blokkméret
 * (az 1–3 mintás blokk a csővezeték nélküli tartalék ágat is futtatja). A két út ugyanazokat a műveleteket végzi, x86-on
 * bitre egyezik; a határ a kerekítési szint: mintánként a csúcs 1e-6-szorosa (−120 dB, a float kimenet néhány
 * egysége), hogy egy FMA-összevonás (ARM) se bukjon, de egy rossz szakaszsorrend vagy késleltetés igen.
 */
static void testPipelineMatchesSequential() {
    std::printf("[6] Csővezetékes double kaszkád = soros double kaszkád (mintánként, határ a csúcs 1e-6-szorosa)\n");
    const double kRel = 1e-6;
    const uint32_t rates[] = { 48000, 384000 };
    const size_t blocks[] = { 1024, 1, 2, 3, 5, 333 };
    double worst = 0.0, worstPeak = 0.0;
    size_t differing = 0, total = 0;
    int cases = 0;
    char firstBad[160] = "";
    for (uint32_t fs : rates)
        for (int nb = 1; nb <= 10; ++nb) {
            ParamData d = transparentParams();
            d.set(kFlagEq, true);
            if (nb <= 9) {
                d.numBands = static_cast<uint32_t>(nb);
                for (int j = 0; j < nb; ++j) {
                    d.bands[j] = EqBandPod{};
                    d.bands[j].type = 1;
                    d.bands[j].freq = 12.0f * std::pow(1.9f, static_cast<float>(j));
                    d.bands[j].gainDb = (j & 1) ? -7.0f : 5.0f;
                    d.bands[j].q = 0.7f + 0.9f * static_cast<float>(j % 4);
                }
            } else {
                d = oneBand(11, 4, 3, 1000.0f, 6.0f, 1.0f);   // 32 × LRX létra-vágó x4: sok szakasz
                d.numBands = kMaxEqBands;
                // A létra-vágó egy sávja −6 dB-nél is +2 dB DC-erősítést ad (+6 dB-nél +14 dB-t): 32 sáv ±6 dB-lel a
                // kimenet 7e9-ig nőtt (ép, csak óriási erősítés). Itt −6 dB és 1e-4-es szintű bemenet, hogy a jel a
                // szokásos tartományban maradjon.
                for (uint32_t j = 0; j < kMaxEqBands; ++j) {
                    d.bands[j] = d.bands[0];
                    d.bands[j].freq = 20.0f * std::pow(1.2f, static_cast<float>(j));
                    d.bands[j].gainDb = -6.0f;
                }
            }
            const float amp = nb <= 9 ? 1.0f : 1e-4f;
            for (size_t block : blocks) {
                const size_t n = block < 16 ? 6000 : 48000;
                std::vector<float> L(n), R(n), ref(n);
                noise(L, 0.1f * amp, 777u + static_cast<uint32_t>(nb));
                L[0] = amp;
                R = L;
                ref = L;
                ee::Equalizer eq;
                setup(eq, fs, d);
                processBlocks(eq, L, R, block);
                ee::Equalizer::doubleSequentialIir(d, fs, ref.data(), n);
                double cw = 0.0, peak = 0.0;
                for (size_t i = 0; i < n; ++i) peak = std::max(peak, std::fabs(double(ref[i])));
                size_t first = n;
                for (size_t i = 0; i < n; ++i) {
                    const double e = std::fabs(double(L[i]) - double(ref[i])) / peak;
                    if (e > kRel && first == n) first = i;
                    cw = std::max(cw, e);
                    differing += L[i] != ref[i];
                }
                worst = std::max(worst, cw);
                worstPeak = std::max(worstPeak, peak / amp);
                if (cw > kRel && firstBad[0] == '\0')
                    std::snprintf(firstBad, sizeof firstBad, "; az első eltérő eset: %u Hz, %d sáv, %zu-s blokk, %zu. minta",
                                  fs, nb, block, first);
                total += n;
                ++cases;
            }
        }
    CHECK(worst <= kRel, "%d eset, %zu minta: legnagyobb eltérés a csúcs %.3g-szorosa, bitre eltérő minta %zu%s", cases,
          total, worst, differing, firstBad);
    CHECK(worstPeak < 1e4, "a referencia véges és korlátos (legnagyobb erősítés a bemenethez képest %.1f)", worstPeak);
}

// ============================================================ sztereó SIMD kaszkád = a korábbi kaszkád, bitre

/**
 * A referencia: a korábbi, csatornánkénti csővezetékes double kaszkád (cdae0c5c, ee_dsp_lsp.cpp: dblBiquad, dblCascadeK,
 * dblSection1, DoubleIir::run), változtatás nélkül. Ne igazítsd az új kódhoz: ez rögzíti, hogy a hang nem változott.
 */
namespace regi {
using DblSection = ee::eqdbl::Section;

inline double dblBiquad(const DblSection& c, double x, double& d0, double& d1) {
    const double y = c.b0 * x + d0;
    d0 = c.b1 * x + c.a1 * y + d1;
    d1 = c.b2 * x + c.a2 * y;
    return y;
}

template <size_t K>
inline void dblCascadeK(const DblSection* sec, double* D0, double* D1, double* buf, size_t m) {
    DblSection c[K];
    double s0[K], s1[K], y[K];
    for (size_t j = 0; j < K; ++j) {
        c[j] = sec[j];
        s0[j] = D0[j];
        s1[j] = D1[j];
        y[j] = 0.0;
    }
    for (size_t t = 0; t + 1 < K; ++t) {
        for (size_t j = t; j >= 1; --j) y[j] = dblBiquad(c[j], y[j - 1], s0[j], s1[j]);
        y[0] = dblBiquad(c[0], buf[t], s0[0], s1[0]);
    }
    for (size_t t = K - 1; t < m; ++t) {
        buf[t - (K - 1)] = dblBiquad(c[K - 1], y[K - 2], s0[K - 1], s1[K - 1]);
        for (size_t j = K - 2; j >= 1; --j) y[j] = dblBiquad(c[j], y[j - 1], s0[j], s1[j]);
        y[0] = dblBiquad(c[0], buf[t], s0[0], s1[0]);
    }
    for (size_t e = 1; e < K; ++e) {
        buf[m - K + e] = dblBiquad(c[K - 1], y[K - 2], s0[K - 1], s1[K - 1]);
        for (size_t j = K - 2; j >= e; --j) y[j] = dblBiquad(c[j], y[j - 1], s0[j], s1[j]);
    }
    for (size_t j = 0; j < K; ++j) {
        D0[j] = s0[j];
        D1[j] = s1[j];
    }
}

inline void dblSection1(const DblSection& c, double& D0, double& D1, double* buf, size_t m) {
    double d0 = D0, d1 = D1;
    for (size_t i = 0; i < m; ++i) buf[i] = dblBiquad(c, buf[i], d0, d1);
    D0 = d0;
    D1 = d1;
}

/** DoubleIir::run egy blokkja (m <= 1024). */
static void run(const DblSection* sec, double* d0, double* d1, size_t n, float* out, const float* in, size_t m) {
    static double buf[1024];
    for (size_t i = 0; i < m; ++i) buf[i] = in[i];
    size_t s = 0;
    if (m + 1 >= 4) {
        for (; s + 4 <= n; s += 4) dblCascadeK<4>(&sec[s], &d0[s], &d1[s], buf, m);
        const size_t rest = n - s;
        if (rest == 3) dblCascadeK<3>(&sec[s], &d0[s], &d1[s], buf, m);
        if (rest == 2) dblCascadeK<2>(&sec[s], &d0[s], &d1[s], buf, m);
        if (rest >= 2) s = n;
    }
    for (; s < n; ++s) dblSection1(sec[s], d0[s], d1[s], buf, m);
    for (size_t k = 0; k < n; ++k) {
        if (std::fabs(d0[k]) < 1e-30) d0[k] = 0.0;
        if (std::fabs(d1[k]) < 1e-30) d1[k] = 0.0;
    }
    for (size_t i = 0; i < m; ++i) out[i] = static_cast<float>(buf[i]);
}
} // namespace regi

using ee::eqdbl::Path;
static const struct { Path path; const char* name; } kPaths[] = { { Path::kSequential, "soros" },
                                                                 { Path::kScalar, "skalár" },
                                                                 { Path::kSimd2, "SIMD 2 (SSE2 / NEON)" },
                                                                 { Path::kSimd4, "SIMD 4 (AVX)" } };

/** Bitre eltérő értékek; két NaN egyezik (az előjele és a hasznos bitjei a műveletek operandussorrendjétől függnek). */
template <class T>
static size_t bitDiffs(const T* a, const T* b, size_t n) {
    size_t d = 0;
    for (size_t i = 0; i < n; ++i) d += std::memcmp(&a[i], &b[i], sizeof(T)) != 0 && !(std::isnan(a[i]) && std::isnan(b[i]));
    return d;
}

static uint64_t draw(std::mt19937_64& g, uint64_t n) { return g() % n; }                       // 0 … n − 1
static double uni(std::mt19937_64& g) { return static_cast<double>(g() >> 11) * 0x1p-53; }     // 0 … 1

/**
 * A kernel magában: véletlen, stabil (a pólus sugara legfeljebb 1 − 7e-6) szakaszok, a két csatornán külön
 * szakaszszámmal, egymás utáni véletlen hosszú blokkok. A kimenet és a szűrők memóriája minden blokk után bitre azonos a
 * korábbi kaszkáddal. A blokkok fele csend, így a denormal-küszöb (1e-30) alá lecsengő memória is sorra kerül; minden
 * ötödik esetben NaN és végtelen minta is van a bemeneten.
 */
static void testKernelBitExact() {
    std::printf("[7] A sztereó kaszkád kernelje = a korábbi csatornánkénti kaszkád, bitre\n");
    constexpr size_t kMax = 64;
    static float in[2][1024], out[2][1024], ref[2][1024];
    alignas(16) static double work[2 * 1024];
    for (const auto& p : kPaths) {
        if (!ee::eqdbl::pathSupported(p.path)) {
            std::printf("  [--]   %s: ez a processzor (vagy fordítás) nem tudja, kimarad\n", p.name);
            continue;
        }
        std::mt19937_64 g(20261222);
        size_t outDiff = 0, stDiff = 0, samples = 0, flushed = 0;
        for (int cs = 0; cs < 1500; ++cs) {
            ee::eqdbl::Section sec[2][kMax];
            double d0[2][kMax] = {}, d1[2][kMax] = {}, r0[2][kMax] = {}, r1[2][kMax] = {};
            size_t n[2];
            for (size_t c = 0; c < 2; ++c) {
                n[c] = c == 1 && draw(g, 2) ? n[0] : draw(g, cs % 10 == 0 ? kMax + 1 : 20);
                for (size_t s = 0; s < n[c]; ++s) {
                    const double rad = 1.0 - std::pow(10.0, -5.0 * uni(g)) * 0.7, th = kPi * std::pow(uni(g), 3.0);
                    const double zr = uni(g), zt = kPi * uni(g), b0 = 0.5 + 0.7 * uni(g);
                    sec[c][s] = { b0, -2.0 * b0 * zr * std::cos(zt), b0 * zr * zr, 2.0 * rad * std::cos(th), -rad * rad };
                }
            }
            const bool mono = cs % 7 == 0;
            for (int blk = 0; blk < 8; ++blk) {
                const size_t m = 1 + draw(g, draw(g, 2) ? 40 : ee::eqdbl::kMaxBlock);
                for (auto& ch : in)
                    for (size_t i = 0; i < m; ++i) ch[i] = blk % 2 ? 0.0f : static_cast<float>(2.0 * uni(g) - 1.0);
                if (cs % 5 == 0 && blk == 4) {
                    in[0][draw(g, m)] = std::numeric_limits<float>::quiet_NaN();
                    in[1][draw(g, m)] = -std::numeric_limits<float>::infinity();
                }
                std::memcpy(out, in, sizeof out);   // helyben, ahogy az EQ túlmintavételezett útja
                const ee::eqdbl::Channel L{ sec[0], d0[0], d1[0], n[0], out[0], out[0] };
                const ee::eqdbl::Channel R{ sec[1], d0[1], d1[1], n[1], out[1], out[1] };
                ee::eqdbl::process(L, mono ? nullptr : &R, work, m, p.path);
                for (size_t c = 0; c < (mono ? 1u : 2u); ++c) {
                    regi::run(sec[c], r0[c], r1[c], n[c], ref[c], in[c], m);
                    outDiff += bitDiffs(out[c], ref[c], m);
                    stDiff += bitDiffs(d0[c], r0[c], n[c]) + bitDiffs(d1[c], r1[c], n[c]);
                    samples += m;
                    for (size_t s = 0; s < n[c]; ++s) flushed += blk > 0 && r0[c][s] == 0.0;
                }
            }
        }
        CHECK(outDiff == 0 && stDiff == 0 && flushed > 100,
              "%s: 1500 eset, %zu minta; eltérő kimenet %zu, eltérő memória %zu (denormal-küszöb alatt nullázva %zu-szor)", p.name,
              samples, outDiff, stDiff, flushed);
    }
}

/** Véletlen EQ-beállítás: 0–32 sáv, bármely típus, mód és meredekség; néha külön jobb csatorna és decramp. */
static ParamData randomEq(std::mt19937_64& g, float fMax) {
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    const auto fill = [&](EqBandPod* b, uint32_t n) {
        for (uint32_t j = 0; j < n; ++j) {
            b[j] = EqBandPod{};
            b[j].type = static_cast<int32_t>(draw(g, 3) ? 1 : draw(g, 12));
            b[j].mode = static_cast<int32_t>(draw(g, 7));
            b[j].slope = static_cast<int32_t>(draw(g, 4));
            b[j].freq = static_cast<float>(10.0 * std::pow(double(fMax) / 10.0, uni(g)));
            b[j].gainDb = static_cast<float>(12.0 * uni(g) - 6.0);
            b[j].q = static_cast<float>(0.3 + 5.0 * uni(g));
            b[j].width = static_cast<float>(0.5 + 4.0 * uni(g));
        }
    };
    d.numBands = static_cast<uint32_t>(draw(g, draw(g, 2) ? 12 : kMaxEqBands + 1));
    fill(d.bands, d.numBands);
    if (draw(g, 3) == 0) {
        d.eqSplit = 1;
        d.numBandsR = static_cast<uint32_t>(draw(g, 16));
        fill(d.bandsR, d.numBandsR);
    }
    d.eqDecramp = draw(g, 4) ? 0 : static_cast<int32_t>(draw(g, 6));
    return d;
}

/**
 * A teljes EQ (ee::Equalizer, IIR): minden út bitre azonos a sorossal, amelyet a [7] a korábbi kaszkádhoz köt. Nyolc
 * rátán, véletlen beállításokkal; menet közben sávállítás (32 mintánként új együtthatók), teljes beállításváltás, reset
 * és NaN / végtelen bemenet, a lánc bemeneti szűrőjével (AetherChain::zeroNonFinite) és nélküle (akkor az őr nulláz).
 */
static void testEqualizerBitExact() {
    std::printf("[8] A teljes EQ minden úton bitre azonos a soros double kaszkáddal (véletlen beállítások, váltás közben is)\n");
    const uint32_t rates[] = { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
    for (const auto& p : kPaths) {
        if (p.path == Path::kSequential || !ee::eqdbl::pathSupported(p.path)) continue;
        std::mt19937_64 g(530);
        size_t diff = 0, samples = 0, changes = 0;
        uint64_t trips = 0, tripsRef = 0, replaced = 0;
        double peak = 0.0;
        bool dbl = true;
        for (uint32_t fs : rates)
            for (int cs = 0; cs < 12; ++cs) {
                const float fMax = std::min(20000.0f, 0.45f * static_cast<float>(fs));
                ee::Equalizer a, b;
                a.setIirPathForTest(static_cast<int>(p.path));
                b.setIirPathForTest(static_cast<int>(Path::kSequential));
                ParamData d = randomEq(g, fMax);
                for (ee::Equalizer* e : { &a, &b }) {
                    e->prepare(fs);
                    e->setSampleRate(fs);
                    e->update(d);
                }
                for (int blk = 0; blk < 24; ++blk) {
                    if (blk % 3 == 1) {
                        if (draw(g, 4) == 0) {
                            d = randomEq(g, fMax);   // teljes váltás
                        } else if (d.numBands > 0) {
                            EqBandPod& e = d.bands[draw(g, d.numBands)];   // csúszkahúzás
                            e.gainDb = std::clamp(e.gainDb + static_cast<float>(4.0 * uni(g) - 2.0), -6.0f, 6.0f);
                            e.freq = std::clamp(e.freq * static_cast<float>(0.8 + 0.45 * uni(g)), 10.0f, fMax);
                            e.q = std::clamp(e.q * static_cast<float>(0.8 + 0.45 * uni(g)), 0.3f, 6.0f);
                        }
                        a.update(d);
                        b.update(d);
                        ++changes;
                    }
                    if (blk == 17) {
                        a.reset();
                        b.reset();
                    }
                    const size_t n = 1 + draw(g, blk % 2 ? 2500 : 600);
                    std::vector<float> L(n), R(n);
                    noise(L, 0.01f, static_cast<uint32_t>(g()) | 1u);
                    noise(R, 0.01f, static_cast<uint32_t>(g()) | 1u);
                    if (blk == 8 || blk == 14) {
                        L[draw(g, n)] = std::numeric_limits<float>::quiet_NaN();
                        R[draw(g, n)] = std::numeric_limits<float>::infinity();
                        if (blk == 8) replaced += AetherChain::zeroNonFinite(L.data(), n) + AetherChain::zeroNonFinite(R.data(), n);
                    }
                    std::vector<float> Lb = L, Rb = R;
                    a.process(L.data(), R.data(), n);
                    b.process(Lb.data(), Rb.data(), n);
                    diff += bitDiffs(L.data(), Lb.data(), n) + bitDiffs(R.data(), Rb.data(), n);
                    for (float v : Lb) peak = std::max(peak, double(std::fabs(v)));
                    samples += 2 * n;
                }
                dbl = dbl && a.doublePathActive();
                trips += a.guardTrips();
                tripsRef += b.guardTrips();
            }
        CHECK(diff == 0 && trips == tripsRef && trips >= 96 && replaced == 192 && dbl && peak > 0.0,
              "%s: 8 ráta, 96 eset, %zu beállításváltás, %zu minta; eltérő minta %zu (őr-esetek %llu / %llu, a bemeneti szűrő "
              "cseréi %llu, csúcs %.3g)", p.name, changes, samples, diff, static_cast<unsigned long long>(trips),
              static_cast<unsigned long long>(tripsRef), static_cast<unsigned long long>(replaced), peak);
    }
}

// Az LSP utasításkészletenkénti változatai (third_party/lsp/lsp-dsp-lib): a dsp::init() a processzor szerint választ
// közülük, ezért a gép saját útján túl a többi csak közvetlen hívással próbálható.
#define AQ_RESAMPLERS(ns) \
    namespace lsp::ns { \
    void downsample_2x(float*, const float*, size_t); void downsample_3x(float*, const float*, size_t); \
    void downsample_4x(float*, const float*, size_t); void downsample_6x(float*, const float*, size_t); \
    void downsample_8x(float*, const float*, size_t); \
    void lanczos_resample_2x2(float*, const float*, size_t); void lanczos_resample_2x3(float*, const float*, size_t); \
    void lanczos_resample_2x4(float*, const float*, size_t); void lanczos_resample_3x2(float*, const float*, size_t); \
    void lanczos_resample_3x3(float*, const float*, size_t); void lanczos_resample_3x4(float*, const float*, size_t); \
    void lanczos_resample_4x2(float*, const float*, size_t); void lanczos_resample_4x3(float*, const float*, size_t); \
    void lanczos_resample_4x4(float*, const float*, size_t); void lanczos_resample_6x2(float*, const float*, size_t); \
    void lanczos_resample_6x3(float*, const float*, size_t); void lanczos_resample_6x4(float*, const float*, size_t); \
    void lanczos_resample_8x2(float*, const float*, size_t); void lanczos_resample_8x3(float*, const float*, size_t); \
    void lanczos_resample_8x4(float*, const float*, size_t); }
AQ_RESAMPLERS(generic)
#if defined(__x86_64__) || defined(__i386__)
AQ_RESAMPLERS(sse)
AQ_RESAMPLERS(avx)
#define AQ_TEST_X86 1
#elif defined(__aarch64__)
AQ_RESAMPLERS(asimd)
#endif
#undef AQ_RESAMPLERS

using ResampleFn = void (*)(float*, const float*, size_t);

/**
 * Az LSP mintaritkítói (a decramp és a limiter túlmintavételezése hívja őket): minden mintaszámnál a skalár változat
 * kimenete, és a kimenet utáni őrminták érintetlenek. A hibás SSE-s downsample_3x 16–31 mintánál nem állt le, és a
 * folyamat memóriahibával esett el (macOS x86_64, 2026-12-23), ezért a sor eleje a hívás előtt kiíródik.
 */
static void testDownsamplers() {
    std::printf("[9] Mintaritkítás (LSP downsample) utasításkészletenként = skalár, 0–300 minta\n");
    const size_t ratio[5] = { 2, 3, 4, 6, 8 };
#define AQ_SET(ns) { lsp::ns::downsample_2x, lsp::ns::downsample_3x, lsp::ns::downsample_4x, lsp::ns::downsample_6x, lsp::ns::downsample_8x }
    const ResampleFn ref[5] = AQ_SET(generic);
    struct Set { const char* name; bool runs; ResampleFn fn[5]; };
    const Set sets[] = {
#ifdef AQ_TEST_X86
        { "SSE", true, AQ_SET(sse) },
        { "AVX", __builtin_cpu_supports("avx") != 0, AQ_SET(avx) },
#elif defined(__aarch64__)
        { "NEON", true, AQ_SET(asimd) },
#endif
        { "a gép saját útja", true, AQ_SET(dsp) },
    };
#undef AQ_SET
    constexpr size_t kMaxCount = 300, kGuard = 64;
    const float mark = -7.0f;
    std::vector<float> src(kMaxCount * 8 + kGuard);
    for (size_t i = 0; i < src.size(); ++i) src[i] = static_cast<float>(i + 1);
    for (const Set& s : sets) {
        if (!s.runs) { std::printf("  [--]   %s: ez a processzor nem tudja, kimarad\n", s.name); continue; }
        for (int k = 0; k < 5; ++k) {
            std::printf("  ...    %s, %zux\n", s.name, ratio[k]);
            std::fflush(stdout);
            size_t bad = 0, firstBad = 0;
            for (size_t n = 0; n <= kMaxCount; ++n) {
                std::vector<float> want(n + kGuard, mark), got(n + kGuard, mark);
                ref[k](want.data(), src.data(), n);
                s.fn[k](got.data(), src.data(), n);
                bool ok = std::memcmp(want.data(), got.data(), want.size() * sizeof(float)) == 0;
                for (size_t i = 0; i < n; ++i) ok = ok && got[i] == src[i * ratio[k]];
                if (!ok && ++bad == 1) firstBad = n;
            }
            CHECK(bad == 0, "%s, %zux: hibás mintaszám %zu (az első: %zu)", s.name, ratio[k], bad, firstBad);
        }
    }
}

/**
 * Az LSP felfelé mintavételezői (Lanczos, a kimenethez hozzáadnak): 0–300 mintán a skalár változat kimenete (a kerekítés
 * eltérhet), a kimenet utáni őrminták érintetlenek, és a bemenet végén túli (itt NaN) minta nem kerül a kimenetbe. A
 * termék 16 és 24 bites módjait minden gépen a skalár változat adja, ezért ott nincs mit összevetni.
 */
static void testUpsamplers() {
    std::printf("[11] Felfelé mintavételezés (LSP lanczos_resample) utasításkészletenként = skalár, 0–300 minta\n");
    const char* names[15] = { "2x2", "2x3", "2x4", "3x2", "3x3", "3x4", "4x2", "4x3", "4x4", "6x2", "6x3", "6x4", "8x2", "8x3", "8x4" };
    const size_t ratio[5] = { 2, 3, 4, 6, 8 };
#define AQ_SET(ns) { lsp::ns::lanczos_resample_2x2, lsp::ns::lanczos_resample_2x3, lsp::ns::lanczos_resample_2x4, \
                     lsp::ns::lanczos_resample_3x2, lsp::ns::lanczos_resample_3x3, lsp::ns::lanczos_resample_3x4, \
                     lsp::ns::lanczos_resample_4x2, lsp::ns::lanczos_resample_4x3, lsp::ns::lanczos_resample_4x4, \
                     lsp::ns::lanczos_resample_6x2, lsp::ns::lanczos_resample_6x3, lsp::ns::lanczos_resample_6x4, \
                     lsp::ns::lanczos_resample_8x2, lsp::ns::lanczos_resample_8x3, lsp::ns::lanczos_resample_8x4 }
    const ResampleFn ref[15] = AQ_SET(generic);
    struct Set { const char* name; bool runs; ResampleFn fn[15]; };
    const Set sets[] = {
#ifdef AQ_TEST_X86
        { "SSE", true, AQ_SET(sse) },
        { "AVX", __builtin_cpu_supports("avx") != 0, AQ_SET(avx) },
#elif defined(__aarch64__)
        { "NEON", true, AQ_SET(asimd) },
#endif
        { "a gép saját útja", true, AQ_SET(dsp) },
    };
#undef AQ_SET
    constexpr size_t kMaxCount = 300, kGuard = 64;
    std::vector<float> x(kMaxCount);
    noise(x, 1.0f, 21);
    for (const Set& s : sets) {
        if (!s.runs) { std::printf("  [--]   %s: ez a processzor nem tudja, kimarad\n", s.name); continue; }
        size_t bad = 0, firstBad = 0;
        const char* firstName = "–";
        double worst = 0.0;
        for (int k = 0; k < 15; ++k) {
            std::printf("  ...    %s, %s\n", s.name, names[k]);
            std::fflush(stdout);
            for (size_t n = 0; n <= kMaxCount; ++n) {
                std::vector<float> src(x.begin(), x.begin() + n);
                src.resize(n + 16, std::numeric_limits<float>::quiet_NaN());
                const size_t len = n * ratio[k / 3] + LSP_DSP_RESAMPLING_RSV_SAMPLES;
                std::vector<float> want(len + kGuard, 0.0f), got;
                std::fill(want.begin() + len, want.end(), -7.0f);
                got = want;
                ref[k](want.data(), src.data(), n);
                s.fn[k](got.data(), src.data(), n);
                bool ok = std::memcmp(&want[len], &got[len], kGuard * sizeof(float)) == 0;
                for (size_t i = 0; i < len; ++i) {
                    const double e = std::fabs(double(got[i]) - want[i]);
                    ok = ok && e < 1e-6;   // NaN-ra is hamis
                    worst = std::max(worst, e);
                }
                if (!ok && ++bad == 1) { firstBad = n; firstName = names[k]; }
            }
        }
        CHECK(bad == 0, "%s, 2x2 … 8x4: hibás eset %zu (az első: %s, %zu minta), legnagyobb eltérés a skalártól %.2g", s.name, bad,
              firstName, firstBad, worst);
    }
}

/**
 * Az EQ x3-as decrampje, miközben egy sáv erősítése folyamatosan változik: az EQ ilyenkor 32 mintánként számol új
 * szűrőt, a blokk maradéka pedig rövid darab (441 mintából 25). Minden utasításkészleten a skalár mintaritkítóval
 * azonos kimenet kell.
 */
static void testDecrampShortBlocks() {
    std::printf("[10] EQ decramp x3, csúszkahúzás közben, rövid maradékú blokkokkal (44,1 kHz)\n");
    const auto run = [](ResampleFn fn, size_t block) {
        const ResampleFn old = lsp::dsp::downsample_3x;
        ee::Equalizer eq;
        lsp::dsp::downsample_3x = fn;
        ParamData d = oneBand(1, 0, 0, 1000.0f, 6.0f, 1.0f, 0, 2);
        setup(eq, 44100, d);
        std::vector<float> L(block * 60), R(L.size());
        noise(L, 0.5f, 11);
        noise(R, 0.5f, 12);
        for (size_t o = 0, b = 0; o < L.size(); o += block, ++b) {
            d.bands[0].gainDb = 6.0f - 0.1f * static_cast<float>(b);
            eq.update(d);
            eq.process(L.data() + o, R.data() + o, block);
        }
        lsp::dsp::downsample_3x = old;
        L.insert(L.end(), R.begin(), R.end());
        return L;
    };
    const ResampleFn own = lsp::dsp::downsample_3x;
    for (size_t block : { 441, 480, 144, 16, 31 }) {
        const std::vector<float> want = run(lsp::generic::downsample_3x, block);
        bool ok = allFinite(want) && run(own, block) == want;
#ifdef AQ_TEST_X86
        ok = run(lsp::sse::downsample_3x, block) == want && ok;
#endif
        CHECK(ok, "%zu mintás blokk: a kimenet minden úton bitre a skalár mintaritkítóé", block);
    }
}

int main() {
    ee::initDsp();
    ee::DspScope scope;
    testGuardRunaway();
    testGuardNaN();
    testGuardLoudValid();
    testGuardOverflow();
    testAccuracyGrid();
    testAllTypesMatchLsp();
    testFirKernel();
    testPipelineMatchesSequential();
    testKernelBitExact();
    testEqualizerBitExact();
    testDownsamplers();
    testDecrampShortBlocks();
    testUpsamplers();
    std::printf("\n%s (%d hiba)\n", g_fail ? "HIBÁS" : "MINDEN RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
