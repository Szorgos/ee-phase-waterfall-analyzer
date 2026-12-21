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
 */
#include "ee_dsp.hpp"
#include "param_block.hpp"
#include "room/bass_joint.hpp"

#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <limits>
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
 */
static void testAllTypesMatchLsp() {
    std::printf("[4] Minden típus × mód × meredekség (48 kHz, 4 kHz, +6 dB, Q 1): double út = LSP float út\n");
    const uint32_t fs = 48000;
    const size_t n = 1 << 16;
    double worst = 0.0, worstStop = 0.0, wF = 0.0, wRef = 0.0;
    int combos = 0, notDouble = 0, wType = 0, wMode = 0, wSlope = 0;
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
                for (int i = 0; i <= 30; ++i) {
                    const double f = 20.0 * std::pow(1000.0, i / 30.0);
                    const double rb = dftDb(b, f, fs);
                    if (rb < -60.0) continue;   // a mély vágás alja nem összevethető (float zaj)
                    const double e = std::abs(dftDb(a, f, fs) - rb);
                    if (rb < -30.0) {           // zárótartomány: ott a float út kerekítése nagyobb
                        worstStop = std::max(worstStop, e);
                        continue;
                    }
                    if (e > worst) {
                        worst = e;
                        wType = type; wMode = mode; wSlope = slope; wF = f; wRef = rb;
                    }
                }
            }
    CHECK(notDouble == 0 && worst < 0.005 && worstStop < 0.2,
          "%d eset, mind a double úton (%d nem); −30 dB fölött a legnagyobb eltérés %.4f dB (határ 0,005; típus %d, mód %d, "
          "meredekség %d, %.0f Hz, ott %.2f dB), −60…−30 dB között %.4f dB (határ 0,2)", combos, notDouble, worst, wType, wMode,
          wSlope, wF, wRef, worstStop);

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
    std::printf("\n%s (%d hiba)\n", g_fail ? "HIBÁS" : "MINDEN RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
