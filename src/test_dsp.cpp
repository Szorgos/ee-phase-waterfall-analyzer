// DSP modulteszt: az EasyEffects-szel egyező modulok (LSP EQ és limiter, Calf Bass Enhancer, bs2b crossfeed,
// zita-convolver) és a teljes lánc a háttérszállal.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "aether_chain.hpp"
#include "ir_param_gate.hpp"
#include "chain_player_dsp.hpp"
#include "ebur128.h"
#include "pcm_convert.hpp"
#include <chrono>
#include <functional>
#include <bit>
#include <ctime>
#include <thread>
#include <tuple>

#include <generated/iso226/defs.h>
#include <generated/iso226/iso226-2003.h>
#include <generated/iso226/iso226-2023.h>
#include <generated/iso226/fletcher_munson.h>
#include <generated/iso226/robinson_dadson.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

using namespace ee_analyzer;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static constexpr double kPi = 3.14159265358979323846;

/**
 * A lánc a kupacon. Az AetherChain ~84 KB, a ChainPlayerDsp ~610 KB, és a fordító több tesztfüggvényt a main keretébe
 * épít be: a vermen a Windows 1 MB-os főszál-verme elfogyott (0xC00000FD). A keretek méretét a CMakeLists.txt korlátja őrzi.
 */
static std::unique_ptr<AetherChain> makeChain() { return std::make_unique<AetherChain>(); }
/** Goertzel: adott frekvencia amplitúdója a jelben (Hann ablakkal). */
static double toneAmp(const std::vector<float>& x, size_t from, double f, double sr) {
    const size_t n = x.size() - from;
    std::complex<double> acc(0, 0);
    for (size_t i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / (n - 1));
        acc += w * x[from + i] * std::polar(1.0, -2 * kPi * f * i / sr);
    }
    return 2.0 * std::abs(acc) / (n * 0.5);
}

static std::vector<float> sine(double f, double amp, size_t n, double sr) {
    std::vector<float> s(n);
    for (size_t i = 0; i < n; ++i) s[i] = static_cast<float>(amp * std::sin(2.0 * kPi * f * i / sr));
    return s;
}

/** Feldolgozás változó blokkokban (mint egy hoszt). */
template <class F>
static void runBlocks(F&& fn, std::vector<float>& L, std::vector<float>& R, size_t block) {
    for (size_t off = 0; off < L.size(); off += block) {
        const size_t m = std::min(block, L.size() - off);
        fn(L.data() + off, R.data() + off, m);
    }
}

static ParamData bellParams(int32_t mode, int32_t eqMode = 0, int32_t decramp = 0) {
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.numBands = 1;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].mode = mode;
    d.bands[0].freq = 1000.0f;
    d.bands[0].gainDb = 6.0f;
    d.bands[0].q = 1.0f;
    d.eqMode = eqMode;
    d.eqDecramp = decramp;
    return d;
}

static void testEqualizer() {
    std::printf("[1] Equalizer (LSP para_equalizer)\n");
    const double sr = 48000.0;
    // Decramp: a 44,1 kHz-es referenciához viszonyított túlmintavételezés (calc_decramping)
    CHECK(ee::Equalizer::decrampFactor(0, 48000) == 1 && ee::Equalizer::decrampFactor(1, 48000) == 2 &&
              ee::Equalizer::decrampFactor(3, 48000) == 4 && ee::Equalizer::decrampFactor(4, 48000) == 6 &&
              ee::Equalizer::decrampFactor(5, 48000) == 8 && ee::Equalizer::decrampFactor(3, 96000) == 2 &&
              ee::Equalizer::decrampFactor(2, 44100) == 3 && ee::Equalizer::decrampFactor(5, 192000) == 2,
          "decramp tényezők (48k: 1/2/4/6/8, 96k x4 -> 2, 44,1k x3 -> 3, 192k x8 -> 2)");

    // Az x6 / x8 megszűnt (a mély, keskeny sávokat rontotta, T06): a mentett 4 / 5 x4-ként töltődik be
    {
        ParamData d = transparentParams();
        d.eqDecramp = 5;
        sanitizeParams(d);
        ParamData d4 = transparentParams();
        d4.eqDecramp = 4;
        sanitizeParams(d4);
        CHECK(d.eqDecramp == 3 && d4.eqDecramp == 3 && transparentParams().eqDecramp == 0,
              "decramp: az alapérték Off, a régi x6 / x8 beállítás x4 lesz");
    }

    const char* modeNames[] = { "IIR", "FIR", "FFT", "SPM" };
    for (int eqMode = 0; eqMode < 4; ++eqMode) {
        for (int fm : { 0, 6 }) {
            ee::Equalizer eq;
            eq.setSampleRate(48000);
            eq.update(bellParams(fm, eqMode, eqMode <= 1 ? 3 : 0));
            std::vector<float> L = sine(1000.0, 0.1, 96000, sr), R = L;
            runBlocks([&](float* l, float* r, size_t m) { eq.process(l, r, m); }, L, R, 512);
            const double g = 20 * std::log10(toneAmp(L, 48000, 1000.0, sr) / 0.1);
            CHECK(std::abs(g - 6.0) < 0.25, "%s, %s: +6 dB harang 1 kHz-en mérve %.2f dB (késleltetés %zu minta)",
                  modeNames[eqMode], fm == 0 ? "RLC (BT)" : "APO (DR)", g, eq.latency());
        }
    }

    // Frekvenciamenet (a felület görbéje) = mért erősítés
    {
        ParamData d = bellParams(0);
        d.bands[0].type = static_cast<int32_t>(EqBandType::HiPass);
        d.bands[0].freq = 200.0f;
        d.bands[0].slope = 1; // x2
        float f[3] = { 50.0f, 1000.0f, 5000.0f }, mag[3], ph[3];
        ee::Equalizer::response(d, 48000, f, 3, mag, ph);
        ee::Equalizer eq;
        eq.setSampleRate(48000);
        eq.update(d);
        std::vector<float> L = sine(50.0, 0.1, 96000, sr), R = L;
        runBlocks([&](float* l, float* r, size_t m) { eq.process(l, r, m); }, L, R, 480);
        const double g = 20 * std::log10(toneAmp(L, 48000, 50.0, sr) / 0.1);
        CHECK(std::abs(mag[0] - g) < 0.5 && mag[0] < -30.0 && std::abs(mag[1]) < 0.5,
              "felüláteresztő 200 Hz x2: görbe 50 Hz-en %.1f dB, mérve %.1f dB, 1 kHz-en %.2f dB", mag[0], g, mag[1]);
    }

    // Sávszélességes típus (létra): a width paraméter adja a két sarokfrekvenciát (center / 2^(w/2), center * 2^(w/2));
    // a "Ladder-rej" a sávon kívül alkalmazza az erősítést
    {
        ParamData d = bellParams(0);
        d.bands[0].type = static_cast<int32_t>(EqBandType::LadderRej);
        d.bands[0].gainDb = -12.0f;
        d.bands[0].width = 2.0f; // 500 .. 2000 Hz
        float f[3] = { 100.0f, 1000.0f, 8000.0f }, mag[3], ph[3];
        ee::Equalizer::response(d, 48000, f, 3, mag, ph);
        CHECK(mag[0] < -10.0 && mag[2] < -10.0 && std::abs(mag[1]) < 2.0,
              "Ladder-rej 1 kHz ±1 oktáv, -12 dB: 100 Hz %.1f / 1 kHz %.1f / 8 kHz %.1f dB", mag[0], mag[1], mag[2]);
        d.bands[0].type = static_cast<int32_t>(EqBandType::LadderPass);
        ee::Equalizer::response(d, 48000, f, 3, mag, ph);
        CHECK(mag[1] < -10.0 && std::abs(mag[0]) < 2.0 && std::abs(mag[2]) < 2.0,
              "Ladder-pass ugyanígy: 100 Hz %.1f / 1 kHz %.1f / 8 kHz %.1f dB", mag[0], mag[1], mag[2]);
    }
    {
        // APO (DR) mély polc decramp x4 mellett: a grafikon görbéje és csoportkésleltetése mélyen is sima
        // (float számításnál a cos(w) lépcsőzetes volt: kb. 0,8 ms-os ugrások 10-30 Hz között)
        for (int decr : { 3 }) {
            ParamData d = bellParams(0);
            d.eqDecramp = decr;
            d.bands[0].type = static_cast<int32_t>(EqBandType::LoShelf);
            d.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
            d.bands[0].freq = 105.0f; d.bands[0].gainDb = 6.0f; d.bands[0].q = 0.7f;
            constexpr size_t N = 64;
            float f[N], mag[N], ph[N];
            for (size_t i = 0; i < N; ++i) f[i] = static_cast<float>(10.0 * std::pow(10.0, i / double(N - 1)));   // 10 .. 100 Hz
            ee::Equalizer::response(d, 48000, f, N, mag, ph);
            double gd[N] = {}, maxJump = 0.0;
            for (size_t i = 0; i + 1 < N; ++i) {
                double dp = ph[i + 1] - ph[i];
                while (dp > 180) dp -= 360;
                while (dp < -180) dp += 360;
                gd[i] = -(dp / 360.0) / (f[i + 1] - f[i]) * 1000.0;
                if (i >= 2) maxJump = std::max(maxJump, std::abs(gd[i] - 2.0 * gd[i - 1] + gd[i - 2]));   // görbület: zajra érzékeny
            }
            CHECK(maxJump < 0.05, "APO mély polc, decramp %s: a csoportkésleltetés sima 10-100 Hz között (legnagyobb törés %.3f ms)",
                  "x4", maxJump);
        }
    }

    // EQ-import meredekség-táblázata (import_parser.js passSlopeSpec): a „HP/LP N dB” sorból képzett sáv a motorban
    // valóban N dB/okt-val vág. APO (DR) módban a slope hatástalan (12 dB/okt), ezért 12 dB fölött BWC (BT) mód kell,
    // q = 0 (pontos Butterworth), slope = N/12 - 1.
    {
        struct Case { const char* name; EqBandType type; EqFilterMode mode; int32_t slope; float q; float fc;
                      float f1, f2; double want; };
        const Case cases[] = {
            { "HP 12 dB  -> APO, slope 0", EqBandType::HiPass, EqFilterMode::ApoDr, 0, 0.7071f, 100.0f, 25.0f, 12.5f, 12.0 },
            { "HP 24 dB  -> BWC, slope 1", EqBandType::HiPass, EqFilterMode::BwcBt, 1, 0.0f, 100.0f, 25.0f, 12.5f, 24.0 },
            { "HP 36 dB  -> BWC, slope 2", EqBandType::HiPass, EqFilterMode::BwcBt, 2, 0.0f, 100.0f, 50.0f, 25.0f, 36.0 },
            { "HP 48 dB  -> BWC, slope 3", EqBandType::HiPass, EqFilterMode::BwcBt, 3, 0.0f, 100.0f, 50.0f, 25.0f, 48.0 },
            // Aluláteresztő: a bilineáris transzformáció a Nyquisthez közel meredekít (500 Hz-nél 2–4 kHz között
            // 24,7), ezért mélyebben mérünk
            { "LP 24 dB  -> BWC, slope 1", EqBandType::LoPass, EqFilterMode::BwcBt, 1, 0.0f, 200.0f, 800.0f, 1600.0f, 24.0 },
            // A régi import ezt adta a „HP 24 dB”-re: APO módban a slope 3 is csak 12 dB/okt
            { "régi: APO, slope 3 (hatástalan)", EqBandType::HiPass, EqFilterMode::ApoDr, 3, 0.7071f, 100.0f, 25.0f, 12.5f, 12.0 },
        };
        for (const Case& c : cases) {
            ParamData d = bellParams(0);
            d.bands[0].type = static_cast<int32_t>(c.type);
            d.bands[0].mode = static_cast<int32_t>(c.mode);
            d.bands[0].slope = c.slope;
            d.bands[0].q = c.q;
            d.bands[0].freq = c.fc;
            d.bands[0].gainDb = 0.0f;
            float f[3] = { c.f1, c.f2, c.fc }, mag[3], ph[3];
            ee::Equalizer::response(d, 48000, f, 3, mag, ph);
            const double slope = std::abs(double(mag[1]) - double(mag[0]));
            const bool bwc = c.mode == EqFilterMode::BwcBt;
            CHECK(std::abs(slope - c.want) < 0.5 && (!bwc || std::abs(mag[2] + 3.01) < 0.2),
                  "import %s: %.1f dB/okt (várt %.0f), a sarokfrekvencián %.2f dB", c.name, slope, c.want, mag[2]);
        }
        // A görbe a valódi feldolgozással egyezik (HP 24 dB, 100 Hz, 25 Hz-es szinusz)
        ParamData d = bellParams(0);
        d.bands[0].type = static_cast<int32_t>(EqBandType::HiPass);
        d.bands[0].mode = static_cast<int32_t>(EqFilterMode::BwcBt);
        d.bands[0].slope = 1;
        d.bands[0].q = 0.0f;
        d.bands[0].freq = 100.0f;
        d.bands[0].gainDb = 0.0f;
        float f[1] = { 25.0f }, mag[1], ph[1];
        ee::Equalizer::response(d, 48000, f, 1, mag, ph);
        ee::Equalizer eq;
        eq.setSampleRate(48000);
        eq.update(d);
        std::vector<float> L = sine(25.0, 0.5, 192000, sr), R = L;
        runBlocks([&](float* l, float* r, size_t m) { eq.process(l, r, m); }, L, R, 480);
        const double g = 20 * std::log10(toneAmp(L, 96000, 25.0, sr) / 0.5);
        CHECK(std::abs(g - mag[0]) < 0.5 && std::abs(g + 48.2) < 1.0,
              "import HP 24 dB: 25 Hz-en a görbe %.1f dB, a feldolgozott jel %.1f dB (Butterworth: -48,2)", mag[0], g);
    }

    // APO-export oda-vissza (import_parser.js apoBandLines): a BWC módú, q = 0-s HP/LP (N = 2·(slope+1)-ed rendű
    // Butterworth) N/2 HPQ/LPQ-sorként megy ki, Q_k = 1/(2·cos((2k+1)·π/2N)), 6 tizedesre kerekítve. A visszaimport
    // ezekből N/2 APO (DR) sávot csinál. A motor válasza a kettőre azonos (mindkettő előtorzított bilineáris).
    {
        struct RT { EqBandType type; int32_t slope; float fc; };
        const RT rts[] = { { EqBandType::HiPass, 1, 80.0f }, { EqBandType::HiPass, 3, 80.0f },
                           { EqBandType::LoPass, 1, 6000.0f }, { EqBandType::LoPass, 3, 6000.0f },
                           { EqBandType::HiPass, 2, 40.0f } };
        for (int sr : { 48000, 96000 }) {
            for (const RT& r : rts) {
                ParamData a = bellParams(0);
                a.bands[0].type = static_cast<int32_t>(r.type);
                a.bands[0].mode = static_cast<int32_t>(EqFilterMode::BwcBt);
                a.bands[0].slope = r.slope;
                a.bands[0].q = 0.0f;
                a.bands[0].freq = r.fc;
                a.bands[0].gainDb = 0.0f;
                ParamData b = bellParams(0);
                const int order = 2 * (r.slope + 1);
                b.numBands = order / 2;
                for (int k = 0; k < order / 2; ++k) {
                    const double qk = 1.0 / (2.0 * std::cos((2 * k + 1) * std::acos(-1.0) / (2.0 * order)));
                    b.bands[k] = a.bands[0];
                    b.bands[k].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
                    b.bands[k].slope = 0;
                    b.bands[k].q = static_cast<float>(std::round(qk * 1e6) / 1e6);   // a kiírt 6 tizedes
                }
                constexpr size_t N = 48;
                float f[N], ma[N], mb[N], ph[N];
                for (size_t i = 0; i < N; ++i) f[i] = static_cast<float>(10.0 * std::pow(2000.0, i / double(N - 1)));
                ee::Equalizer::response(a, sr, f, N, ma, ph);
                ee::Equalizer::response(b, sr, f, N, mb, ph);
                // A pontos digitális Butterworth (előtorzított bilineáris): |H|² = t^2N / (1 + t^2N),
                // t = tan(πf/fs) / tan(πfc/fs) (HP), illetve ennek reciproka (LP)
                const double pi = std::acos(-1.0);
                // hi: −20 dB fölött (áteresztő- és átmeneti tartomány), lo: −20 … −100 dB (zárótartomány)
                double hiAB = 0.0, loAB = 0.0, worstA = 0.0;
                for (size_t i = 0; i < N; ++i) {
                    double t = std::tan(pi * f[i] / sr) / std::tan(pi * r.fc / sr);
                    if (r.type == EqBandType::LoPass) t = 1.0 / t;
                    const double t2n = std::pow(t, 2 * order);
                    const double ideal = 10.0 * std::log10(t2n / (1.0 + t2n));
                    if (ideal < -100.0) continue;
                    const double dd = std::abs(double(ma[i]) - double(mb[i]));
                    if (ideal > -20.0) hiAB = std::max(hiAB, dd);
                    else loAB = std::max(loAB, dd);
                    worstA = std::max(worstA, std::abs(double(ma[i]) - ideal));
                }
                // Az eredeti BWC-sáv maga a pontos Butterworth; a kiírt kaszkád −20 dB fölött legfeljebb 0,03 dB-re van
                // tőle (mérve legfeljebb 0,024 dB), alatta 0,1 dB-re (mérve 0,057). Az eltérés a motor APO-biquadjának float
                // együtthatóiból jön alacsony fc/fs-nél (bármely APO-felüláteresztőre ugyanígy hat). A Q 6 tizedessel megy ki:
                // 4 tizedessel a HP 36 dB, 40 Hz, 96 kHz −72 dB-en 0,17 dB-lel tért el.
                CHECK(worstA < 0.01 && hiAB < 0.03 && loAB < 0.1,
                      "export oda-vissza %s %d dB/okt, %d Hz, %d Hz-en: BWC vs %d HPQ/LPQ legfeljebb %.4f dB (-20 dB fölött), "
                      "%.4f dB (-20 ... -100 dB); a BWC a pontos Butterworth-tól %.4f dB",
                      r.type == EqBandType::HiPass ? "HP" : "LP", 6 * order, int(r.fc), sr, order / 2, hiAB, loAB, worstA);
            }
        }
    }

    // „LSC x dB” polc: a parser a cookbook-féle S = x/12 meredekségből Q-t számol (1/Q² = (A + 1/A)(1/S − 1) + 2).
    // A motor APO-polca ezzel a Q-val pontosan a cookbook S-alakú polcát adja (itt a cookbook képletéből számolva).
    {
        const double sr = 48000.0, fc = 300.0, gdb = 6.0, S = 0.5;   // „LSC 6 dB Fc 300 Hz Gain 6 dB”
        const double A = std::pow(10.0, gdb / 40.0);
        const double q = 1.0 / std::sqrt((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0);
        ParamData d = bellParams(0);
        d.bands[0].type = static_cast<int32_t>(EqBandType::LoShelf);
        d.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
        d.bands[0].freq = float(fc); d.bands[0].gainDb = float(gdb); d.bands[0].q = float(q);
        constexpr size_t N = 24;
        float f[N], mag[N], ph[N];
        for (size_t i = 0; i < N; ++i) f[i] = static_cast<float>(20.0 * std::pow(1000.0, i / double(N - 1)));
        ee::Equalizer::response(d, int(sr), f, N, mag, ph);
        // A cookbook alsó polca S-sel (alpha = sin(w0)/2 · sqrt((A + 1/A)(1/S − 1) + 2))
        const double w0 = 2.0 * std::acos(-1.0) * fc / sr, cw = std::cos(w0);
        const double alpha = std::sin(w0) / 2.0 * std::sqrt((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0);
        const double sa = 2.0 * std::sqrt(A) * alpha;
        const double b0 = A * ((A + 1) - (A - 1) * cw + sa), b1 = 2 * A * ((A - 1) - (A + 1) * cw);
        const double b2 = A * ((A + 1) - (A - 1) * cw - sa), a0 = (A + 1) + (A - 1) * cw + sa;
        const double a1 = -2 * ((A - 1) + (A + 1) * cw), a2 = (A + 1) + (A - 1) * cw - sa;
        double worst = 0.0;
        for (size_t i = 0; i < N; ++i) {
            const double w = 2.0 * std::acos(-1.0) * f[i] / sr;
            const std::complex<double> z1 = std::polar(1.0, -w), z2 = std::polar(1.0, -2.0 * w);
            const double ref = 20.0 * std::log10(std::abs((b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2)));
            worst = std::max(worst, std::abs(ref - double(mag[i])));
        }
        CHECK(worst < 0.02, "LSC 6 dB (S = 0,5) → Q %.4f: a motor polca a cookbook S-polcával egyezik (legnagyobb eltérés %.4f dB)",
              q, worst);
    }
}

static void testLimiter() {
    std::printf("[2] Limiter (LSP limiter_stereo)\n");
    const double sr = 48000.0;
    ee::Limiter lim;
    lim.setSampleRate(48000);
    ParamData d = transparentParams();
    d.limThresholdDb = -1.0f;
    d.limOversampling = 22; // True Peak / 24 bit
    lim.update(d);
    std::vector<float> L = sine(997.0, 2.0, 96000, sr), R = sine(997.0, 1.0, 96000, sr);
    runBlocks([&](float* l, float* r, size_t m) { lim.process(l, r, m); }, L, R, 480);
    float pk = 0;
    for (size_t i = 24000; i < L.size(); ++i) pk = std::max({ pk, std::abs(L[i]), std::abs(R[i]) });
    const double pkDb = 20 * std::log10(pk);
    CHECK(pkDb < -0.9 && pkDb > -1.6, "+6 dBFS szinusz -> csúcs %.2f dBFS (küszöb -1 dB)", pkDb);
    CHECK(lim.gainReductionDb() > 6.0, "erősítéscsökkentés %.1f dB", lim.gainReductionDb());
    // Stereo link 100%: a jobb csatorna ugyanannyit csillapodik
    const double rl = toneAmp(R, 48000, 997.0, sr) / toneAmp(L, 48000, 997.0, sr);
    CHECK(std::abs(20 * std::log10(rl) + 6.02) < 0.3, "100%%-os csatolás: R/L arány %.2f dB (várt -6,02)", 20 * std::log10(rl));
    CHECK(lim.latency() > 0, "késleltetés %zu minta (lookahead + túlmintavételezés)", lim.latency());

    // Gain boost: a küszöb 0 dBFS-re emelve
    d.limGainBoost = 1;
    lim.update(d);
    L = sine(997.0, 2.0, 96000, sr); R = L;
    runBlocks([&](float* l, float* r, size_t m) { lim.process(l, r, m); }, L, R, 480);
    pk = 0;
    for (size_t i = 24000; i < L.size(); ++i) pk = std::max(pk, std::abs(L[i]));
    CHECK(20 * std::log10(pk) > -0.6 && 20 * std::log10(pk) < 0.3, "gain boost: csúcs %.2f dBFS", 20 * std::log10(pk));

    // Csend alatt nincs csillapítás
    ee::Limiter lim2;
    lim2.setSampleRate(48000);
    d.limGainBoost = 0;
    lim2.update(d);
    std::vector<float> q = sine(440.0, 0.25, 48000, sr), q2 = q;
    std::vector<float> ql = q, qr = q;
    runBlocks([&](float* l, float* r, size_t m) { lim2.process(l, r, m); }, ql, qr, 256);
    const double g = 20 * std::log10(toneAmp(ql, 24000, 440.0, sr) / 0.25);
    CHECK(std::abs(g) < 0.05, "küszöb alatti jel érintetlen (%.3f dB)", g);
}

static void testCrossfeed() {
    std::printf("[3] Crossfeed (libbs2b)\n");
    const double sr = 48000.0;
    struct P { const char* name; float fcut, feed; };
    for (P p : { P{ "Bauer bs2b", 700.0f, 4.5f }, P{ "Jan Meier", 650.0f, 9.5f }, P{ "közeltéri stúdió", 600.0f, 3.5f } }) {
        ee::Crossfeed cf;
        cf.setSampleRate(48000);
        ParamData d = transparentParams();
        d.crossfeedFcut = p.fcut;
        d.crossfeedFeedDb = p.feed;
        cf.update(d);
        // Csak bal csatorna, 40 Hz: az áthallás szintje = feed
        std::vector<float> L = sine(40.0, 0.2, 96000, sr), R(96000, 0.0f);
        runBlocks([&](float* l, float* r, size_t m) { cf.process(l, r, m); }, L, R, 512);
        const double x = 20 * std::log10(toneAmp(R, 48000, 40.0, sr) / toneAmp(L, 48000, 40.0, sr));
        // Monó jel szintje mélyen változatlan
        cf.reset();
        std::vector<float> M = sine(40.0, 0.2, 96000, sr), M2 = M;
        runBlocks([&](float* l, float* r, size_t m) { cf.process(l, r, m); }, M, M2, 512);
        const double mono = 20 * std::log10(toneAmp(M, 48000, 40.0, sr) / 0.2);
        CHECK(std::abs(x + p.feed) < 0.6 && std::abs(mono) < 0.3,
              "%s (%.0f Hz / %.1f dB): áthallás 40 Hz-en %.2f dB, monó szint %.2f dB", p.name, p.fcut, p.feed, x, mono);
    }
}

static void testBass() {
    std::printf("[4] Bass Enhancer (Calf)\n");
    const double sr = 48000.0;
    ee::BassEnhancer be;
    be.setSampleRate(48000);
    ParamData d = transparentParams();
    d.bassAmountDb = 0.0f;   // EasyEffects alapértékek
    d.bassHarmonics = 8.5f;
    d.bassScopeHz = 100.0f;
    be.update(d);
    std::vector<float> L = sine(50.0, 0.3, 96000, sr), R = L;
    runBlocks([&](float* l, float* r, size_t m) { be.process(l, r, m); }, L, R, 512);
    const double h2 = toneAmp(L, 48000, 100.0, sr), h3 = toneAmp(L, 48000, 150.0, sr);
    CHECK(h2 > 1e-3 || h3 > 1e-3, "50 Hz -> felharmonikusok: 100 Hz %.1f dB, 150 Hz %.1f dB",
          20 * std::log10(h2 / 0.3 + 1e-12), 20 * std::log10(h3 / 0.3 + 1e-12));
    be.reset();
    std::vector<float> H = sine(3000.0, 0.3, 96000, sr), H2 = H;
    runBlocks([&](float* l, float* r, size_t m) { be.process(l, r, m); }, H, H2, 512);
    const double g = 20 * std::log10(toneAmp(H, 48000, 3000.0, sr) / 0.3);
    CHECK(std::abs(g) < 0.3, "3 kHz (a scope felett) szintje %.2f dB", g);
    // Listen: csak a generált felharmonikusok szólnak
    d.bassListen = 1;
    be.update(d);
    std::vector<float> Q = sine(3000.0, 0.3, 48000, sr), Q2 = Q;
    runBlocks([&](float* l, float* r, size_t m) { be.process(l, r, m); }, Q, Q2, 512);
    CHECK(toneAmp(Q, 24000, 3000.0, sr) < 0.01, "listen: a 3 kHz-es bemenet nem hallatszik");
}

static void testConvolver() {
    std::printf("[5] Convolver (zita-convolver)\n");
    std::mt19937 rng(7);
    std::normal_distribution<float> nd(0.0f, 0.3f);
    std::vector<float> hl(5000), hr(5000);
    for (size_t i = 0; i < hl.size(); ++i) hl[i] = nd(rng) * std::exp(-static_cast<float>(i) / 900.0f);
    for (size_t i = 0; i < hr.size(); ++i) hr[i] = nd(rng) * std::exp(-static_cast<float>(i) / 500.0f);

    // Kernel: 100%-os szélesség és autogain nélkül változatlan
    ee::ConvKernel k = ee::prepareConvKernel(hl, hr, 48000, 48000, 100, false);
    CHECK(k.valid() && k.left == hl && k.right == hr, "kernel 100%% szélességgel, autogain nélkül változatlan");
    ee::ConvKernel k0 = ee::prepareConvKernel(hl, hr, 48000, 48000, 0, false);
    CHECK(std::abs(k0.left[100] - (hl[100] + hr[100])) < 1e-6, "0%% szélesség: L = LL + RR (monó)");
    ee::ConvKernel ka = ee::prepareConvKernel(hl, hr, 48000, 48000, 100, true);
    double pl = 0, pr = 0;
    for (size_t i = 0; i < ka.left.size(); ++i) { pl += ka.left[i] * ka.left[i]; pr += ka.right[i] * ka.right[i]; }
    CHECK(std::abs(std::max(pl, pr) - 1.0) < 1e-3 || std::max(pl, pr) < 1.0, "autogain: legnagyobb energia %.3f", std::max(pl, pr));
    // Autogain: minimum fázisú basszusemelés (fejhallgató-korrekció jellegű IR) sem emelhet 0 dB fölé.
    // h = egységimpulzus + lassan lecsengő pozitív farok: időbeli csúcs 1, DC-erősítés ~ +16 dB.
    {
        std::vector<float> hb(20000, 0.0f);
        hb[0] = 1.0f;
        for (size_t i = 1; i < hb.size(); ++i) hb[i] = 0.003f * std::exp(-static_cast<float>(i) / 2000.0f);
        ee::ConvKernel kb = ee::prepareConvKernel(hb, hb, 48000, 48000, 100, true);
        double dc = 0;
        for (float v : kb.left) dc += v;
        CHECK(kb.valid() && dc <= 1.001 && dc > 0.98, "autogain: basszusemelő IR DC-erősítése %.4f (legfeljebb 0 dB)", dc);
        std::vector<float> d(512, 0.0f);
        d[0] = 1.0f;
        ee::ConvKernel kd = ee::prepareConvKernel(d, d, 48000, 48000, 100, true);
        CHECK(std::abs(kd.left[0] - 1.0f) < 1e-4f, "autogain: sima egységimpulzus nem halkul (%.4f)", kd.left[0]);
    }
    ee::ConvKernel kr = ee::prepareConvKernel(hl, {}, 44100, 48000, 100, false);
    CHECK(kr.rate == 48000 && kr.left.size() > 5300 && kr.left == kr.right, "44,1 -> 48 kHz (SpeexDSP), monó -> sztereó: %zu minta",
          kr.left.size());
    // Újramintavételezett IR: a frekvenciamenet (DC-erősítés = a minták összege) nem változhat. 0,5-ös impulzus
    // (−6 dB) 48 -> 192 kHz-en régen 2,0 lett (+6 dB), 44,1 -> 48 kHz-en +0,7 dB-lel hangosabb.
    {
        std::vector<float> d(256, 0.0f);
        d[0] = 0.5f;
        for (uint32_t to : { 44100u, 96000u, 192000u, 352800u }) {
            ee::ConvKernel kx = ee::prepareConvKernel(d, d, 48000, to, 100, false);
            double dc = 0;
            for (float v : kx.left) dc += v;
            CHECK(kx.rate == to && std::abs(dc - 0.5) < 0.01, "48 -> %u Hz: a 0,5-ös impulzus DC-erősítése %.4f (elvárt 0,5)", to, dc);
        }
    }
    // Késői impulzus (0,5 ms-mal az 50 ms-os IR vége előtt): a vég kiürítése miatt nem veszhet el,
    // a DC-erősítésnek ±2%-on belül meg kell maradnia, és a kimenet hosszabbnak kell lennie ceil(n * arány)-nál.
    {
        struct RatePair { uint32_t from, to; };
        for (const RatePair rp : { RatePair{44100u, 48000u}, RatePair{48000u, 96000u},
                                   RatePair{48000u, 192000u}, RatePair{44100u, 384000u} }) {
            const size_t n = static_cast<size_t>(std::llround(0.050 * rp.from));
            const size_t lateIdx = static_cast<size_t>(std::llround(0.0495 * rp.from));
            std::vector<float> imp(n, 0.0f);
            imp[lateIdx] = 1.0f;
            const ee::ConvKernel kx = ee::prepareConvKernel(imp, imp, rp.from, rp.to, 100, false);
            double dc = 0.0;
            for (float v : kx.left) dc += v;
            const size_t baseLen = static_cast<size_t>(std::ceil(static_cast<double>(n) * static_cast<double>(rp.to) /
                                                                 static_cast<double>(rp.from)));
            CHECK(kx.rate == rp.to && kx.left.size() > baseLen && std::abs(dc - 1.0) <= 0.02,
                  "%u -> %u Hz: késői impulzus (49,5 ms) DC=%.4f (elvárt 1,0 ±2%%), hossz=%zu (> %zu)",
                  rp.from, rp.to, dc, kx.left.size(), baseLen);
        }
    }

    const size_t N = 24000;
    std::vector<float> xl(N), xr(N);
    for (auto& v : xl) v = nd(rng);
    for (auto& v : xr) v = nd(rng);
    for (uint32_t q : { 256u, 480u }) {
        ee::ZitaInstance zi;
        const bool ok = zi.init(k, q);
        std::vector<float> yl = xl, yr = xr;
        if (ok) runBlocks([&](float* l, float* r, size_t m) { if (m == q) zi.process(l, r, m); else std::fill_n(l, m, 0.0f), std::fill_n(r, m, 0.0f); }, yl, yr, q);
        // Késleltetés keresése (kettőhatvány blokknál 0, különben a FIFO miatt több)
        size_t best = 0;
        double bestErr = 1e9;
        for (size_t lag = 0; lag <= 512; ++lag) {
            double err = 0;
            for (size_t n = 6000; n < 6200; ++n) {
                double rl = 0;
                for (size_t i = 0; i < hl.size() && i <= n - lag; ++i) rl += static_cast<double>(hl[i]) * xl[n - lag - i];
                err = std::max(err, std::abs(rl - yl[n]));
            }
            if (err < bestErr) { bestErr = err; best = lag; }
            if (err < 1e-4) break;
        }
        double maxErr = 0;
        for (size_t n = 8000; n < N - 1000; n += 13) {
            double rl = 0, rr = 0;
            for (size_t i = 0; i < hl.size() && i <= n - best; ++i) rl += static_cast<double>(hl[i]) * xl[n - best - i];
            for (size_t i = 0; i < hr.size() && i <= n - best; ++i) rr += static_cast<double>(hr[i]) * xr[n - best - i];
            maxErr = std::max({ maxErr, std::abs(rl - yl[n]), std::abs(rr - yr[n]) });
        }
        CHECK(ok && maxErr < 2e-4 && (q != 256 || best == 0),
              "blokk %u: eltérés a közvetlen konvolúciótól %.2e, késleltetés %zu minta", q, maxErr, best);
    }

    // 4 csatornás (true stereo) konvolúció és mono pár tesztje
    {
        std::vector<float> ll(256, 0.0f), rr(256, 0.0f), lr(256, 0.0f), rl(256, 0.0f);
        ll[0] = 1.0f;
        rr[0] = 1.0f;
        lr[20] = 0.3f;
        rl[20] = 0.3f;
        ee::ConvKernel k4 = ee::prepareConvKernel(ll, rr, 48000, 48000, 100, false, lr, rl);
        CHECK(k4.valid() && k4.isTrueStereo(), "4 csatornas true stereo kernel valid");

        ee::ZitaInstance zi4;
        const bool ok4 = zi4.init(k4, 256);
        CHECK(ok4, "ZitaInstance init 4 csatornas kernellel");
        if (ok4) {
            std::vector<float> inL(256, 0.0f), inR(256, 0.0f);
            inL[0] = 1.0f;
            zi4.process(inL.data(), inR.data(), 256);
            CHECK(std::abs(inL[0] - 1.0f) < 1e-4f, "True stereo bal->bal csucs @ 0: %.4f", inL[0]);
            CHECK(std::abs(inR[20] - 0.3f) < 1e-4f, "True stereo athallas bal->jobb csucs @ 20: %.4f", inR[20]);
        }

        IrData monoL, monoR;
        monoL.sampleRate = 48000;
        monoL.left.assign(128, 0.0f);
        monoL.left[0] = 1.0f;
        monoR.sampleRate = 48000;
        monoR.left.assign(128, 0.0f);
        monoR.left[24] = 0.8f;
        IrData paired = IrData::fromMonoPair(monoL, monoR, "sztereo_par");
        CHECK(paired.channels() == 2 && paired.left.size() == 128 && paired.right.size() == 128,
              "Mono par osszefuzese sztereova: 2 csatorna");
        CHECK(paired.left[0] == 1.0f && paired.right[24] == 0.8f, "Mono par csucsai a helyukon");
    }
}

static void testChain() {
    std::printf("[6] Teljes lánc (háttérszál, konvolver csere)\n");
    const double sr = 48000.0;
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(sr);
    chain.startWorker();

    // Alapállapot: bit-pontosan átlátszó
    std::mt19937 rng(3);
    std::uniform_real_distribution<float> u(-0.9f, 0.9f);
    std::vector<float> L(4800), R(4800);
    for (auto& v : L) v = u(rng);
    for (auto& v : R) v = u(rng);
    std::vector<float> L0 = L, R0 = R;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    CHECK(L == L0 && R == R0, "kikapcsolt modulok: bit-pontosan érintetlen");

    // EQ + preamp
    ParamData d = bellParams(0);
    d.preampDb = -6.0f;
    chain.applyParamsRT(d);
    std::vector<float> s = sine(1000.0, 0.1, 48000, sr), s2 = s;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, s, s2, 480);
    const double g = 20 * std::log10(toneAmp(s, 24000, 1000.0, sr) / 0.1);
    CHECK(std::abs(g) < 0.3, "-6 dB preamp + 6 dB harang: %.2f dB", g);

    // Konvolver: késleltetett, felezett impulzus
    IrData ir;
    ir.sampleRate = 48000;
    ir.name = "teszt";
    ir.left.assign(2000, 0.0f);
    ir.left[10] = 0.5f;
    chain.submitIr(ir);
    d = transparentParams();
    d.set(kFlagConvolver, true);
    d.convAutogain = 0;
    chain.applyParamsRT(d);
    std::vector<float> z(480, 0.0f), z2(480, 0.0f);
    chain.process(z.data(), z2.data(), z.size()); // a blokkméret átadása a háttérszálnak
    const bool idle = chain.waitIdle();
    for (int i = 0; i < 3; ++i) chain.process(z.data(), z2.data(), z.size()); // átvétel + keresztúsztatás
    std::vector<float> x(4800, 0.0f), x2(4800, 0.0f);
    x[1000] = 1.0f;
    x2[1000] = 1.0f;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, x, x2, 480);
    // 480 nem kettő hatványa: 256-os zita blokk + FIFO -> a válasz késhet
    size_t at = 0;
    for (size_t i = 0; i < x.size(); ++i) if (std::abs(x[i]) > 0.25f) { at = i; break; }
    CHECK(idle && chain.convolverActive() && std::abs(x[at] - 0.5f) < 1e-4 && std::abs(x2[at] - 0.5f) < 1e-4 && at >= 1010,
          "impulzus: 0,5 amplitúdó a %zu. mintán (IR késleltetés 10 + blokkillesztés %zu)", at, at - 1010);

    // Dry / wet keverés (EasyEffects: out = wet * konvolvált + dry * bemenet)
    d.convDryDb = 0.0f;
    d.convWetDb = -100.0f;
    chain.applyParamsRT(d);
    std::vector<float> w = sine(500.0, 0.2, 9600, sr), w2 = w;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, w, w2, 480);
    const double gd = 20 * std::log10(toneAmp(w, 4800, 500.0, sr) / 0.2);
    CHECK(std::abs(gd) < 0.05, "csak dry: %.3f dB", gd);

    // Kikapcsolás
    d.set(kFlagConvolver, false);
    chain.applyParamsRT(d);
    chain.waitIdle();
    for (int i = 0; i < 3; ++i) chain.process(z.data(), z2.data(), z.size());
    CHECK(!chain.convolverActive(), "konvolver kikapcsolva");

    // Limiter a láncban
    d = transparentParams();
    d.set(kFlagLimiter, true);
    chain.applyParamsRT(d);
    std::vector<float> h = sine(997.0, 1.5, 48000, sr), h2 = h;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, h, h2, 480);
    float pk = 0;
    for (size_t i = 24000; i < h.size(); ++i) pk = std::max(pk, std::abs(h[i]));
    CHECK(20 * std::log10(pk) < -0.9 && chain.gainReductionDb() < -3.0, "limiter: csúcs %.2f dBFS, GR %.1f dB",
          20 * std::log10(pk), chain.gainReductionDb());
    chain.stopWorker();
}

/** Legnagyobb második differencia (ugrás / kattanás mértéke) a jelben. */
static double maxJump(const std::vector<float>& x, size_t from, size_t to) {
    double mx = 0;
    for (size_t i = std::max<size_t>(from, 2); i < to; ++i) mx = std::max(mx, std::abs(double(x[i]) - 2.0 * x[i - 1] + x[i - 2]));
    return mx;
}

static void testDeclick(size_t kBlk) {
    std::printf("[7] Kattanásmentes váltások (%zu mintás blokkok), preamp csak bekapcsolt EQ-val\n", kBlk);
    const double sr = 48000.0;
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(sr);
    // 1 kHz, 0,5 amplitúdó: a szinusz második differenciája ~0,0086; egy ugrás ennél nagyságrenddel nagyobb
    const size_t seg = 12000;
    std::vector<float> L = sine(1000.0, 0.5, seg * 23, sr), R = L;
    ParamData d = transparentParams();
    size_t pos = 0;
    double worst = 0;
    const char* worstAt = "";
    auto run = [&](const char* what) {
        std::vector<float> l(L.begin() + pos, L.begin() + pos + seg), r(R.begin() + pos, R.begin() + pos + seg);
        chain.applyParamsRT(d);
        runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, l, r, kBlk);
        const double j = maxJump(l, 0, seg);
        if (j > worst) { worst = j; worstAt = what; }
        std::copy(l.begin(), l.end(), L.begin() + pos);
        pos += seg;
    };
    run("alap");
    d = bellParams(0, 0, 3); d.preampDb = -6.0f; run("EQ be (IIR, decramp x4)");
    d.eqMode = 1; run("FIR mód");
    d.eqMode = 2; run("FFT mód");
    d.eqMode = 3; run("SPM mód");
    d.eqMode = 2; run("SPM -> FFT");
    d.eqMode = 1; run("FFT -> FIR");
    d.eqMode = 3; run("FIR -> SPM");
    d.eqMode = 0; run("IIR mód");
    for (int dc : {0, 1, 2, 3}) { d.eqDecramp = dc; run("decramp váltás"); }
    d.eqMode = 1; d.eqDecramp = 0; run("FIR, decramp ki");
    d.eqDecramp = 3; run("FIR, decramp x4");
    d.eqMode = 0; d.eqDecramp = 3; run("IIR, decramp x4");
    d.set(kFlagLimiter, true); run("limiter be");
    d.limOversampling = 0; run("limiter túlmintavételezés ki");
    d.set(kFlagLimiter, false); d.set(kFlagBass, true); run("limiter ki, bass be");
    d.set(kFlagBass, false); d.set(kFlagEq, false); run("EQ ki");
    CHECK(worst < 0.03, "modul- és módváltások ugrás nélkül (legnagyobb második differencia %.4f, %s)", worst, worstAt);

    // FIR módú, változatlanul futó EQ mellett egy másik modul kapcsolása: nem kell kivárni az EQ
    // ~128 ms-os késleltetését, csak a le-fel úsztatás (és a blokk maradéka) néma
    {
        const auto c2Owner = makeChain();
        AetherChain& c2 = *c2Owner;
        c2.setSampleRate(sr);
        ParamData f = bellParams(0, 1, 3);
        f.preampDb = -6.0f;   // +6 dB harang: ne érje el a ±1,0 vágást
        std::vector<float> a = sine(1000.0, 0.5, 48000, sr), b = a;
        c2.applyParamsRT(f);
        runBlocks([&](float* x, float* y, size_t m) { c2.process(x, y, m); }, a, b, kBlk);
        f.set(kFlagBass, true);
        std::vector<float> a2 = sine(1000.0, 0.5, 24000, sr), b2 = a2;
        c2.applyParamsRT(f);
        runBlocks([&](float* x, float* y, size_t m) { c2.process(x, y, m); }, a2, b2, kBlk);
        size_t run = 0, longest = 0;
        for (float v : a2) { run = (v == 0.0f) ? run + 1 : 0; longest = std::max(longest, run); }
        CHECK(longest < kBlk + 64 && maxJump(a2, 0, a2.size()) < 0.03,
              "FIR EQ mellett bass be: néma szakasz %zu minta (blokk %zu), ugrás nélkül", longest, kBlk);
    }

    // Kikapcsolt EQ: a preamp sem hat (bypass = érintetlen jel)
    d = transparentParams();
    d.preampDb = -6.5f;
    std::vector<float> s = sine(1000.0, 0.1, 24000, sr), s2 = s;
    chain.applyParamsRT(d);
    runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, s, s2, 480);
    const double g = 20 * std::log10(toneAmp(s, 12000, 1000.0, sr) / 0.1);
    CHECK(std::abs(g) < 0.01, "EQ kikapcsolva, preamp -6,5 dB: %.3f dB (érintetlen)", g);
}

// ------------------------------------------------------------------ láncos profil betöltése (A9 / L2)

/**
 * A9 / L2: a teljes láncot hozó profil betöltése (markProfileLoad) a valódi láncon: kényszerített úsztatás, 1 s alatti felfutás,
 * utána bitpontos átengedés. Állandó (egyenáramú) bemenettel a kimenet maga az erősítés, így minden lépcső közvetlenül látszik.
 */
static void testProfileSoftStart() {
    std::printf("[A9/L2] Láncos profil betöltése: lépcső nélkül, kb. 1 s alatti felfutással\n");
    static constexpr size_t kBlk = 512;
    static constexpr float kIn = 0.5f;
    const auto stereo = [](float outDb) {
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stOutputGainDb = outDb;
        return d;
    };
    const auto loadOf = [](ParamData d, const ParamData& from) {   // d betöltése a from után: a számláló eggyel tovább lép
        d.flags = (d.flags & ~kProfileLoadMask) | (from.flags & kProfileLoadMask);
        markProfileLoad(d);
        return d;
    };
    struct Run {
        std::unique_ptr<AetherChain> c = makeChain();
        std::vector<float> out;
        bool rightSame = true;
        explicit Run(double sr) { c->setSampleRate(sr); }
        /** n minta (egész blokkokban) állandó bemenettel; a kimenet az out végére kerül. */
        void feed(size_t n, size_t blk = 512) {
            std::vector<float> l(blk), r(blk);
            for (size_t done = 0; done < n; done += blk) {
                std::fill(l.begin(), l.end(), kIn);
                std::fill(r.begin(), r.end(), kIn);
                c->process(l.data(), r.data(), blk);
                rightSame = rightSame && std::memcmp(l.data(), r.data(), blk * sizeof(float)) == 0;
                out.insert(out.end(), l.begin(), l.end());
            }
        }
        /** A legnagyobb emelkedés és esés két szomszédos minta között. */
        std::pair<double, double> steps(size_t from) const {
            double up = 0.0, down = 0.0;
            for (size_t i = std::max<size_t>(from, 1); i < out.size(); ++i) {
                const double x = double(out[i]) - out[i - 1];
                up = std::max(up, x);
                down = std::max(down, -x);
            }
            return { up, down };
        }
        size_t exactFrom(float v) const {   // innentől végig bitre v
            size_t i = out.size();
            while (i > 0 && out[i - 1] == v) --i;
            return i;
        }
    };

    // Az emelkedés felső határa: a felfutás első 5 ms-ában a szokásos úsztatás is szoroz (t * t / 5 ms), ott a meredekség az
    // egyenletes 1 s-osnak a kétszerese; a szint ekkor még legfeljebb 0,5 %
    static constexpr double kUp = 2.05 * kIn;

    // 1. 12 dB-es ugrás, halk film-lánc -> átlátszó zeneprofil: a felfutás alakja és hossza, utána bitpontos
    for (const double sr : { 44100.0, 96000.0, 384000.0 }) {
        Run run(sr);
        const ParamData film = stereo(-12.0f), music = loadOf(transparentParams(), film);
        run.c->applyParamsRT(film);
        run.feed(static_cast<size_t>(0.2 * sr));
        const float before = run.out.back();
        const size_t at = run.out.size();
        run.c->applyParamsRT(music);
        run.feed(static_cast<size_t>(1.3 * sr));
        const auto [up, down] = run.steps(at);
        size_t zero = at;   // a leúsztatás vége
        while (zero + 1 < run.out.size() && run.out[zero] != 0.0f) ++zero;
        double worstShape = 0.0;
        for (double s = 0.05; s < 1.0; s += 0.05) {
            const size_t i = std::min(run.out.size() - 1, zero + static_cast<size_t>(s * sr));
            worstShape = std::max(worstShape, std::abs(run.out[i] / kIn - s));
        }
        const double len = (static_cast<double>(run.exactFrom(kIn)) - static_cast<double>(zero)) / sr;
        const double toZero = static_cast<double>(zero - at) / sr, beforeDb = 20 * std::log10(before / kIn);
        CHECK(std::abs(beforeDb + 12.0) < 0.05 && toZero < 0.005 + 2.0 * kBlk / sr && worstShape < 0.002 && std::abs(len - 1.0) < 0.002,
              "%.1f kHz: %.1f dB-ről leúszik (%.1f ms), majd egyenesen fut fel, %.4f s alatt (legnagyobb eltérés az egyenestől %.4f)",
              sr / 1000.0, beforeDb, 1000.0 * toZero, len, worstShape);
        CHECK(up <= kUp / sr && down <= 1.05 * before / (0.005 * sr) && run.rightSame,
              "%.1f kHz: a legnagyobb emelkedés mintánként %.2e (egyenletes 1 s: %.2e), esés %.2e; a két csatorna azonos", sr / 1000.0, up,
              kIn / sr, down);
        std::vector<float> l = sine(997.0, 0.3, static_cast<size_t>(sr / 10), sr), ref = l, r = l;
        run.c->process(l.data(), r.data(), l.size());
        CHECK(run.c->passThroughRT() && !run.c->softStartRT() && std::memcmp(l.data(), ref.data(), l.size() * sizeof(float)) == 0 &&
                  std::memcmp(r.data(), ref.data(), l.size() * sizeof(float)) == 0,
              "%.1f kHz: a felfutás után a jel bitre érintetlen", sr / 1000.0);
    }

    // 2. Puszta szintváltozás (ugyanazok a modulok, -12 -> 0 dB): profilként 1 s alatti felfutás, kézi állításként 20 ms-os átúsztatás
    {
        const double sr = 48000.0;
        Run load(sr), manual(sr);
        const ParamData a = stereo(-12.0f);
        for (Run* x : { &load, &manual }) { x->c->applyParamsRT(a); x->feed(9600); }
        const size_t at = load.out.size();
        load.c->applyParamsRT(loadOf(stereo(0.0f), a));
        manual.c->applyParamsRT(stereo(0.0f));
        load.feed(62400);
        manual.feed(62400);
        const double up = load.steps(at).first, upManual = manual.steps(at).first;
        CHECK(up <= kUp / sr && upManual > 20.0 * up && upManual < 2.0 / (0.020 * sr),
              "puszta szintváltozás: betöltésnél legfeljebb %.2e mintánként; kézi állításnál (20 ms-os átúsztatás) %.2e", up, upManual);
    }

    // 3. Valódi Autogain: a hangos filmet halkítja, a zeneprofil kikapcsolja
    {
        const double sr = 44100.0;
        ParamData film = transparentParams();
        film.set(kFlagAutogain, true);
        film.agcTargetLufs = -30.0f;
        film.agcMaxGainDb = 12.0f;
        const auto owner = makeChain();
        AetherChain& c = *owner;
        c.setSampleRate(sr);
        c.applyParamsRT(film);
        const auto run = [&](size_t n) {
            std::vector<float> x = sine(1000.0, 0.5, n, sr), y = x;
            for (size_t i = 0; i < n; i += kBlk) c.process(x.data() + i, y.data() + i, std::min(kBlk, n - i));
            return x;
        };
        run(static_cast<size_t>(18 * sr));
        const double agc = c.autogainDb();
        c.applyParamsRT(loadOf(transparentParams(), film));
        const size_t n = static_cast<size_t>(1.4 * sr), tail = static_cast<size_t>(1.1 * sr);
        const std::vector<float> a = run(n), ref = sine(1000.0, 0.5, n, sr);
        const auto peak = [&](double from, double to) {
            float p = 1e-9f;
            for (size_t i = static_cast<size_t>(from * sr); i < static_cast<size_t>(to * sr); ++i) p = std::max(p, std::abs(a[i]));
            return 20.0 * std::log10(p / 0.5);
        };
        CHECK(agc < -11.5 && peak(0.1, 0.24) < -11.5 && peak(0.4, 0.5) < -5.5 && maxJump(a, 1, a.size()) < 0.02 &&
                  std::memcmp(a.data() + tail, ref.data() + tail, (n - tail) * sizeof(float)) == 0,
              "Autogain %.1f dB-ről ki: 0,24 s-ig %.1f dB, 0,5 s-ig %.1f dB, a végén bitre a bemenet", agc, peak(0.1, 0.24), peak(0.4, 0.5));
    }

    // 4. Gyors egymás utáni váltások, felfutás közben is
    for (const size_t gapMs : { size_t{0}, size_t{3}, size_t{100}, size_t{600} }) {
        const double sr = 48000.0;
        Run run(sr);
        const ParamData film = stereo(-12.0f), music = loadOf(transparentParams(), film), third = loadOf(stereo(-3.0f), music);
        run.c->applyParamsRT(film);
        run.feed(9600, 48);
        const size_t at = run.out.size();
        run.c->applyParamsRT(music);
        run.feed(gapMs * 48, 48);
        run.c->applyParamsRT(third);
        const size_t second = run.out.size();
        run.feed(4800, 48);
        const bool restarted = *std::max_element(run.out.begin() + static_cast<std::ptrdiff_t>(second + 600), run.out.end()) <= 0.11f * kIn;
        run.feed(52800, 48);
        const auto [up, down] = run.steps(at);
        const double end = 20 * std::log10(run.out.back() / kIn);
        CHECK(up <= kUp / sr && down <= 1.05 * kIn / (0.005 * sr) && restarted && std::abs(end + 3.0) < 0.05 && !run.c->softStartRT(),
              "két profil %d ms-on belül: nincs lépcső (fel %.2e, le %.2e), a felfutás elölről indul, a vége %.2f dB", static_cast<int>(gapMs), up,
              down, end);
    }

    // 5. Kézi állítás, némítás és ürítés (tekerés / szünet) a felfutás alatt
    {
        const double sr = 48000.0, fade = 1.05 * kIn / (0.005 * sr);
        Run run(sr);
        const ParamData film = stereo(-12.0f);
        ParamData music = loadOf(transparentParams(), film);
        run.c->applyParamsRT(film);
        run.feed(9600, 480);
        const size_t at = run.out.size();
        run.c->applyParamsRT(music);
        run.feed(14400, 480);
        music.set(kFlagStereoTools, true);   // modul bekapcsolása: szokásos 5 ms-os le-fel úsztatás, a szint folytatódik
        run.c->applyParamsRT(music);
        run.feed(4800, 480);
        const float toggled = run.out.back() / kIn;
        run.c->setOutputGain(0.0f);
        run.feed(4800, 480);
        const float muted = run.out.back();
        run.c->setOutputGain(1.0f);
        run.feed(4800, 480);
        const float unmuted = run.out.back() / kIn;
        const auto [up, down] = run.steps(at);
        CHECK(std::abs(toggled - 0.4f) < 0.02f && muted == 0.0f && std::abs(unmuted - 0.6f) < 0.02f && up <= fade && down <= fade,
              "közben modulkapcsolás és némítás: a felfutás a helyén folytatódik (%.2f, némítva %.0f, utána %.2f), csak a szokásos 5 ms-os úsztatással",
              toggled, muted, unmuted);
        run.c->requestFlush();
        run.feed(4800, 480);
        const float flushed = run.out.back() / kIn;
        run.feed(48000, 480);
        CHECK(std::abs(flushed - 0.7f) < 0.02f && std::abs(run.out.back() / kIn - 1.0f) < 1e-4f && !run.c->softStartRT(),
              "ürítés (tekerés, szünet) közben: folytatódik (%.2f), és végigér", flushed);
    }

    // 6. Mintavételezés-váltás a felfutás alatt, és átengedés 384 kHz fölött
    {
        Run run(48000.0);
        const ParamData film = stereo(-12.0f), music = loadOf(transparentParams(), film);
        run.c->applyParamsRT(film);
        run.feed(9600);
        run.c->applyParamsRT(music);
        run.feed(24000);
        const float g48 = run.out.back() / kIn;
        run.c->setSampleRate(192000.0);
        const size_t at = run.out.size();
        run.feed(static_cast<size_t>(0.7 * 192000));
        const float g192 = run.out[at] / kIn;
        const double rest = (static_cast<double>(run.exactFrom(kIn)) - static_cast<double>(at)) / 192000.0;
        CHECK(std::abs(g48 - 0.49f) < 0.02f && std::abs(g192 - g48) < 0.001f && std::abs(rest - (1.0 - g48)) < 0.005 && run.out.back() == kIn,
              "48 -> 192 kHz közben: %.3f-ról folytatódik (%.3f), és időben ugyanannyi van hátra (%.3f s)", g48, g192, rest);
        const ParamData again = loadOf(film, music);
        run.c->applyParamsRT(again);
        run.feed(kBlk);
        run.c->setSampleRate(768000.0);
        run.c->applyParamsRT(loadOf(transparentParams(), again));
        const size_t hi = run.out.size();
        run.feed(4 * kBlk);
        CHECK(run.exactFrom(kIn) <= hi && !run.c->softStartRT(), "768 kHz: a jel azonnal és végig bitre érintetlen, betöltéskor is");
        run.c->setSampleRate(48000.0);
        run.feed(4800);
        CHECK(run.out.back() == kIn, "vissza 48 kHz-re: nincs utólagos felfutás");
    }

    // 7. Ami nem profilbetöltés: a kimenet bitre ugyanaz, mint számláló nélkül
    {
        const auto play = [&](uint32_t first, uint32_t rest) {
            Run run(48000.0);
            ParamData d = stereo(-12.0f);
            const auto put = [&](uint32_t count) {
                d.flags = (d.flags & ~kProfileLoadMask) | (count << kProfileLoadShift);
                run.c->applyParamsRT(d);
                run.feed(9600);
            };
            put(first);
            d.set(kFlagLimiter, true); put(rest);
            d.stOutputGainDb = 0.0f; put(rest);
            d.set(kFlagStereoTools, false); put(rest);
            d.set(kFlagLimiter, false); put(rest);
            return run.out;
        };
        const std::vector<float> plain = play(0, 0);
        CHECK(play(5, 5) == plain && play(5, 0) == plain, "új lánc első beállítása, változatlan és nullázott számláló: bitre a szokásos kimenet");
        Run plugin(48000.0);    // a fájlból induló plugin ugyanazt a beállítást a motor számlálójával is megkapja
        const ParamData same = stereo(-12.0f);
        plugin.c->applyParamsRT(same);
        plugin.feed(9600);
        const size_t at = plugin.out.size();
        plugin.c->applyParamsRT(loadOf(same, same));
        plugin.feed(9600);
        CHECK(plugin.exactFrom(plugin.out.back()) < at, "csak a számláló más: nincs felfutás, a szint végig változatlan");
        Run through(48000.0);   // a Windows-plugin a rendszerhang-híd alatt: minden modul ki, de a számláló lép
        ParamData off = transparentParams();
        for (int i = 0; i < 4; ++i) { through.c->applyParamsRT(off); through.feed(2400); off = loadOf(off, off); }
        CHECK(through.exactFrom(kIn) == 0, "átlátszó láncról átlátszóra: a jel végig bitre érintetlen");
    }

    // 8. Szűrőprofil: amíg az új szűrő készül, a felfutás áll, ezért az sem szólalhat meg teljes szinten
    {
        const double sr = 48000.0;
        Run run(sr);
        ParamData conv = transparentParams();
        conv.set(kFlagConvolver, true);
        conv.convAutogain = 0;
        IrData ir;
        ir.sampleRate = 48000;
        ir.name = "halk";
        ir.left.assign(64, 0.0f);
        ir.left[0] = 0.1f;
        run.c->startWorker();
        run.c->submitIr(ir);
        run.c->applyParamsRT(conv);
        for (int i = 0; i < 60; ++i) { run.feed(kBlk); run.c->waitIdle(); }
        const float before = run.out.back() / kIn;
        ir.name = "hangos";
        ir.left.assign(200000, 0.0f);   // hosszú szűrő: a valós időnél gyorsabb feldolgozás közben készül
        ir.left[0] = 1.0f;
        const size_t at = run.out.size();
        run.c->applyParamsRT(loadOf(conv, conv));
        run.c->submitIr(ir);
        run.feed(static_cast<size_t>(1.2 * sr));
        const float early = run.out.back() / kIn;
        for (int i = 0; i < 200; ++i) { run.c->waitIdle(); run.feed(kBlk); }
        const double up = run.steps(at).first;
        run.c->stopWorker();
        CHECK(std::abs(before - 0.1f) < 0.001f && std::abs(run.out.back() / kIn - 1.0f) < 0.001f && up < 1e-4,
              "0,1-szeres -> 1-szeres szűrő: a legnagyobb emelkedés mintánként %.1e (1,2 s után %.3f), a vége %.3f", up, early, run.out.back() / kIn);
    }
}

// ------------------------------------------------------------------ Magic Touch

/** Rózsaszín zaj (Paul Kellet szűrője), determinisztikus. */
static std::vector<float> pinkNoise(size_t n, unsigned seed, double amp) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> g(0.0, 1.0);
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    std::vector<float> o(n);
    for (size_t i = 0; i < n; ++i) {
        const double w = g(rng);
        b0 = 0.99886 * b0 + w * 0.0555179; b1 = 0.99332 * b1 + w * 0.0750759; b2 = 0.96900 * b2 + w * 0.1538520;
        b3 = 0.86650 * b3 + w * 0.3104856; b4 = 0.55000 * b4 + w * 0.5329522; b5 = -0.7616 * b5 - w * 0.0168980;
        o[i] = static_cast<float>(amp * 0.11 * (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362));
        b6 = w * 0.115926;
    }
    return o;
}

struct MagicRun {
    magic::MagicDiag last;
    float maxCut = 0, maxAir = 0, maxDeess = 0, maxWidth = 0, maxMakeup = 0, maxMono = 0;
    float maxTrans = 0, maxTransNow = 0, maxUp = 0, maxExc = 0, maxWarm = 0, maxBody = 0, maxPres = 0, maxLevel = 0;
    float minAir = 0;
    double firstSpeechS = -1;   // mikor lett először beszéd a profil (s)
    float maxHum = 0, maxNr = 0;
};

/** Futtatás 480 mintás blokkokban; az elemzés kb. 30 ms-onként (mint a háttérszál). */
static MagicRun runMagic(magic::MagicTouch& mt, std::vector<float>& L, std::vector<float>& R) {
    MagicRun r;
    size_t blk = 0;
    runBlocks([&](float* a, float* b, size_t m) {
        mt.process(a, b, m);
        if (++blk % 3 == 0) {
            mt.analyze();
            magic::MagicDiag d;
            if (mt.diag(d)) {
                r.last = d;
                r.maxCut = std::max(r.maxCut, -d.lowMidCutDb);
                r.maxAir = std::max(r.maxAir, d.airGainDb);
                r.maxDeess = std::max(r.maxDeess, d.deessNowDb);
                r.maxWidth = std::max(r.maxWidth, d.widthGainDb);
                r.maxMakeup = std::max(r.maxMakeup, std::fabs(d.makeupDb));
                r.maxMono = std::max(r.maxMono, d.monoBass);
                r.maxTrans = std::max(r.maxTrans, d.transientDb);
                r.maxTransNow = std::max(r.maxTransNow, d.transientNowDb);
                r.maxUp = std::max(r.maxUp, std::max(d.upwardDb, d.upwardNowDb));
                r.maxExc = std::max(r.maxExc, d.exciterMix);
                r.maxWarm = std::max(r.maxWarm, d.warmthMix);
                r.maxBody = std::max(r.maxBody, d.bodyDb);
                r.maxPres = std::max(r.maxPres, d.presenceDb);
                r.maxLevel = std::max(r.maxLevel, std::fabs(d.levelDb));
                r.minAir = std::min(r.minAir, d.airGainDb);
                r.maxHum = std::max(r.maxHum, d.humCutDb);
                r.maxNr = std::max(r.maxNr, std::max(d.nrDb, d.nrNowDb));
                if (d.content == magic::kProfSpeech && r.firstSpeechS < 0) r.firstSpeechS = blk * 480.0 / 48000.0;
            }
        }
    }, L, R, 480);
    return r;
}

static double rmsDb(const std::vector<float>& x, size_t from) {
    double e = 0;
    for (size_t i = from; i < x.size(); ++i) e += static_cast<double>(x[i]) * x[i];
    return 10.0 * std::log10(e / static_cast<double>(x.size() - from) + 1e-30);
}

/** A korlátok ellenőrzése; B: a „Bátor” tartomány mértéke (0 = legfeljebb 100 %, 1 = 200 %), ahogy a decide() bővíti őket. */
static void checkLimits(const MagicRun& r, const char* what, float B = 0.0f) {
    const float k = 1.0f + B;
    CHECK(r.maxCut <= magic::kMaxLowMidCutDb * (1.0f + 0.67f * B) + 1e-3f && r.maxAir <= magic::kMaxAirDb * k + 1e-3f &&
          r.maxDeess <= magic::kMaxDeessDb * (1.0f + 0.5f * B) + 1e-3f && r.maxWidth <= magic::kMaxWidthDb * k + 1e-3f &&
          r.maxMakeup <= magic::kMaxMakeupDb * (1.0f + 0.5f * B) + 1e-3f && r.maxMono <= 1.0f &&
          r.maxTrans <= magic::kMaxTransientDb * k + 1e-3f && r.maxTransNow <= magic::kMaxTransientDb * k + 1e-3f &&
          r.maxUp <= magic::kMaxUpwardDb * k + 1e-3f && r.maxExc <= magic::kMaxExciterMix * (1.0f + 0.67f * B) + 1e-4f &&
          r.maxWarm <= magic::kMaxWarmthMix * k + 1e-4f && r.maxBody <= magic::kMaxBodyDb * k + 1e-3f &&
          r.maxPres <= magic::kMaxPresenceDb * k + 1e-3f && r.maxLevel <= magic::kMaxLevelDb + 1e-3f && r.minAir >= -3.0f * k &&
          r.maxHum <= magic::kMaxHumCutDb + 1e-3f && r.maxNr <= magic::kMaxNrDb + 1e-3f,
          "Magic Touch korlátok (%s): vágás %.2f, levegő %.2f, de-esser %.2f, tágítás %.2f, kiegyenlítés %.2f dB, "
          "tranziens %.2f dB, emelés %.2f dB, exciter %.0f %%, meleg %.0f %%, szintkiegyenlítés %.2f dB",
          what, r.maxCut, r.maxAir, r.maxDeess, r.maxWidth, r.maxMakeup, r.maxTransNow, r.maxUp, r.maxExc * 100.0f,
          r.maxWarm * 100.0f, r.maxLevel);
}

/**
 * Beszédszerű jel: zöngés szótagok (impulzussor, f0 100–160 Hz, három formáns), réshangok (zaj 4–8 kHz),
 * szótagok közötti rések és 3–6 szótagonként szünet (determinisztikus).
 */
static std::vector<float> synthSpeech(size_t n, unsigned seed, double sr, double amp) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    std::normal_distribution<double> g(0.0, 1.0);
    static const double formants[5][3] = { {700, 1220, 2600}, {530, 1840, 2480}, {270, 2290, 3010}, {570, 840, 2410}, {300, 870, 2240} };
    std::vector<float> o(n, 0.0f);
    magic::BiquadD fr[3], fric1, fric2;
    magic::designHighpass(fric1, sr, 4000.0, 0.7071);
    magic::designLowpass(fric2, sr, 8000.0, 0.7071);
    size_t pos = 0, sinceWord = 0, wordLen = 4;
    double phase = 0, glot = 0;
    while (pos < n) {
        const bool fricative = u(rng) < 0.25;
        const size_t len = static_cast<size_t>(sr * (fricative ? 0.06 + 0.06 * u(rng) : 0.12 + 0.14 * u(rng)));
        const int v = static_cast<int>(u(rng) * 5) % 5;
        // a formánsok sávszűrői (RBJ, állandó 0 dB-es csúcs)
        for (int k = 0; k < 3; ++k) {
            const double w = 2 * magic::kPi * formants[v][k] / sr, al = std::sin(w) / (2 * 6.0);
            fr[k].set(al, 0, -al, 1 + al, -2 * std::cos(w), 1 - al);
        }
        const double f0 = 100.0 + 60.0 * u(rng);
        for (size_t i = 0; i < len && pos < n; ++i, ++pos) {
            const double t = static_cast<double>(i) / static_cast<double>(len);
            const double env = std::sin(magic::kPi * t);   // szótag-burkoló
            double y;
            if (fricative) {
                y = 0.5 * fric2.process(fric1.process(g(rng)));
            } else {
                phase += (f0 * (1.0 - 0.15 * t)) / sr;
                const double pulse = phase >= 1.0 ? 1.0 : 0.0;
                if (phase >= 1.0) phase -= 1.0;
                glot = 0.97 * glot + pulse + 0.02 * g(rng);   // tompuló impulzussor
                y = fr[0].process(glot) + 0.5 * fr[1].process(glot) + 0.25 * fr[2].process(glot);
            }
            o[pos] = static_cast<float>(amp * env * y);
        }
        // rés a szótagok között, szünet a szavak (szócsoportok) után
        const bool wordEnd = ++sinceWord >= wordLen;
        if (wordEnd) { sinceWord = 0; wordLen = 3 + static_cast<size_t>(u(rng) * 4); }
        pos += static_cast<size_t>(sr * (wordEnd ? 0.2 + 0.25 * u(rng) : 0.03 + 0.05 * u(rng)));
    }
    return o;
}

/** K-súlyozás nélküli szint (dB) egy szakaszon, sztereó átlag. */
static double segDb(const std::vector<float>& L, const std::vector<float>& R, size_t a, size_t b) {
    double e = 0;
    for (size_t i = a; i < b; ++i) e += 0.5 * (static_cast<double>(L[i]) * L[i] + static_cast<double>(R[i]) * R[i]);
    return 10.0 * std::log10(e / static_cast<double>(b - a) + 1e-30);
}

/** Hangosság (ITU-R BS.1770 K-súlyozás, sztereó), LUFS, a `from` mintától. */
static double lufs(const std::vector<float>& L, const std::vector<float>& R, size_t from, double sr) {
    double e = 0;
    const std::vector<float>* ch[2] = { &L, &R };
    for (int c = 0; c < 2; ++c) {
        magic::BiquadD a, b;
        magic::designKShelf(a, sr);
        magic::designKHighpass(b, sr);
        for (size_t i = 0; i < ch[c]->size(); ++i) {
            const double y = b.process(a.process((*ch[c])[i]));
            if (i >= from) e += y * y;
        }
    }
    return -0.691 + 10.0 * std::log10(e / static_cast<double>(L.size() - from) + 1e-30);
}

/** Sávenergia (dB) egy tartományban: három-három másodrendű felül- és aluláteresztő szűrő (meredek sávszélek). */
static double bandDb(const std::vector<float>& x, size_t from, double sr, double lo, double hi) {
    magic::BiquadD h[3], l[3];
    for (auto& f : h) magic::designHighpass(f, sr, lo, 0.7071);
    for (auto& f : l) magic::designLowpass(f, sr, hi, 0.7071);
    double e = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        double y = x[i];
        for (int k = 0; k < 3; ++k) y = l[k].process(h[k].process(y));
        if (i >= from) e += y * y;
    }
    return 10.0 * std::log10(e + 1e-30);
}

static void testMagicTouch() {
    std::printf("\n[Magic Touch]\n");
    const double sr = 48000.0;
    const size_t n = static_cast<size_t>(sr * 24);
    const size_t tail = static_cast<size_t>(sr * 14);   // a beállás után vizsgált rész

    // 1. Rendben lévő jel (mono rózsaszín zaj): nincs mit javítani, a kimenet érintetlen
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 1, 0.25), R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        double maxDiff = 0;
        for (size_t i = tail; i < n; ++i) maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(L[i] - inL[i])));
        CHECK(r.last.valid && maxDiff < 1e-5, "rendben lévő jel érintetlen (eltérés %.2e; vágás %.2f, levegő %.2f dB)",
              maxDiff, r.last.lowMidCutDb, r.last.airGainDb);
        CHECK(r.last.content == magic::kProfMusic && r.last.speechScore < 0.4f && r.last.bandwidthHz > 18000.0f,
              "rendben lévő jel: zene (beszéd-jelleg %.2f), sávszélesség %.0f Hz", r.last.speechScore, r.last.bandwidthHz);
        checkLimits(r, "rendben lévő jel");
    }
    // 2. „Dobozhang”: +6 dB 200 Hz-en -> mély-közép vágás, hangerő-semlegesen
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 2, 0.2);
        magic::Biquad bump;
        magic::designPeaking(bump, sr, 200.0, 6.0, 1.0);
        for (float& v : L) v = bump.process(v);
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        magic::BiquadD bp1, bp2;
        magic::designHighpass(bp1, sr, 150.0, 0.7071);
        magic::designLowpass(bp2, sr, 280.0, 0.7071);
        auto band = [&](const std::vector<float>& x) {
            bp1.reset(); bp2.reset();
            double e = 0;
            for (size_t i = 0; i < x.size(); ++i) { const double y = bp2.process(bp1.process(x[i])); if (i >= tail) e += y * y; }
            return 10.0 * std::log10(e);
        };
        const double dBand = band(L) - band(inL), dAll = rmsDb(L, tail) - rmsDb(inL, tail);
        CHECK(r.last.lowMidCutDb < -1.0f && dBand - dAll < -0.5 && std::fabs(dAll) < 0.6,
              "dobozhang: vágás %.2f dB @ %.0f Hz, a 150-280 Hz sáv %.2f dB, teljes szint %.2f dB",
              r.last.lowMidCutDb, r.last.lowMidFreqHz, dBand, dAll);
        checkLimits(r, "dobozhang");
    }
    // 3. Ellenfázisú mély: fokozatos mono basszus (50 Hz-en az oldaljel erősen csökken)
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 3, 0.1), R = L;
        const std::vector<float> bass = sine(50.0, 0.25, n, sr), hi = sine(1000.0, 0.05, n, sr);
        for (size_t i = 0; i < n; ++i) { L[i] += bass[i] + hi[i]; R[i] += -bass[i] - hi[i]; }
        std::vector<float> inS(n), outS(n);
        for (size_t i = 0; i < n; ++i) inS[i] = 0.5f * (L[i] - R[i]);
        const MagicRun r = runMagic(*mt, L, R);
        for (size_t i = 0; i < n; ++i) outS[i] = 0.5f * (L[i] - R[i]);
        const double d50 = 20 * std::log10(toneAmp(outS, tail, 50.0, sr) / toneAmp(inS, tail, 50.0, sr));
        const double d1k = 20 * std::log10(toneAmp(outS, tail, 1000.0, sr) / toneAmp(inS, tail, 1000.0, sr));
        CHECK(r.last.lfCorr < 0.0f && r.last.monoBass > 0.9f && d50 < -12.0 && std::fabs(d1k) < 0.5,
              "ellenfázisú mély: korreláció %.2f, mono %.2f, oldaljel 50 Hz %.1f dB, 1 kHz %.2f dB",
              r.last.lfCorr, r.last.monoBass, d50, d1k);
        checkLimits(r, "ellenfázisú mély");
    }
    // 4. Keskeny keverés: tágítás 150 Hz felett; bekapcsolt Crossfeed mellett nincs tágítás
    for (int cf = 0; cf < 2; ++cf) {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, cf != 0);
        const std::vector<float> M = pinkNoise(n, 4, 0.2), S = pinkNoise(n, 5, 0.02);
        std::vector<float> L(n), R(n), inS(n), outS(n);
        for (size_t i = 0; i < n; ++i) { L[i] = M[i] + S[i]; R[i] = M[i] - S[i]; inS[i] = S[i]; }
        const MagicRun r = runMagic(*mt, L, R);
        for (size_t i = 0; i < n; ++i) outS[i] = 0.5f * (L[i] - R[i]);
        magic::BiquadD hp;
        magic::designHighpass(hp, sr, 1000.0, 0.7071);
        auto hpDb = [&](const std::vector<float>& x) {
            hp.reset();
            double e = 0;
            for (size_t i = 0; i < x.size(); ++i) { const double y = hp.process(x[i]); if (i >= tail) e += y * y; }
            return 10.0 * std::log10(e);
        };
        const double dS = hpDb(outS) - hpDb(inS);
        if (cf == 0)
            CHECK(r.last.widthGainDb > 0.5f && std::fabs(dS - r.last.widthGainDb) < 0.4,
                  "keskeny keverés (S/M %.1f dB): tágítás %.2f dB, oldaljel 1 kHz felett %.2f dB",
                  r.last.sideMidDb, r.last.widthGainDb, dS);
        else
            CHECK(r.maxWidth < 1e-3f && std::fabs(dS) < 0.05, "keskeny keverés Crossfeeddel: nincs tágítás (%.3f dB)", dS);
        checkLimits(r, "keskeny keverés");
    }
    // 5. Tompa, sziszegő felvétel: a levegő nem emel a zajra
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 6, 0.25);
        magic::Biquad dull;
        magic::designHighShelf(dull, sr, 5000.0, -12.0, 0.9);
        std::mt19937 rng(7);
        std::normal_distribution<double> g(0.0, 1.0);
        // Szakaszos zene (2 s jel, 0,5 s halk) és állandó sziszegés a halk részekben is
        for (size_t i = 0; i < n; ++i) {
            const bool loud = (i / static_cast<size_t>(sr * 0.5)) % 5 != 4;
            L[i] = dull.process(L[i]) * (loud ? 1.0f : 0.02f) + static_cast<float>(0.003 * g(rng));
        }
        std::vector<float> R = L;
        const MagicRun r = runMagic(*mt, L, R);
        CHECK(r.last.hiss > 0.5f && r.maxAir < 0.3f, "tompa + sziszegés: zaj %.2f, levegő legfeljebb %.2f dB", r.last.hiss, r.maxAir);
        checkLimits(r, "tompa + sziszegés");
    }
    // 6. A/B összehasonlítás: az eredeti jel szól
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n / 2, 8, 0.2);
        magic::Biquad bump;
        magic::designPeaking(bump, sr, 200.0, 6.0, 1.0);
        for (float& v : L) v = bump.process(v);
        std::vector<float> R = L;
        runMagic(*mt, L, R);
        mt->setControl(100.0f, true, false);
        std::vector<float> L2 = pinkNoise(static_cast<size_t>(sr), 9, 0.2), R2 = L2, in2 = L2;
        runMagic(*mt, L2, R2);
        double maxDiff = 0;
        for (size_t i = static_cast<size_t>(sr * 0.1); i < L2.size(); ++i)
            maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(L2[i] - in2[i])));
        CHECK(maxDiff < 1e-6, "A/B: az eredeti jel szól (eltérés %.2e)", maxDiff);
    }
    // 8. Archív felvétel (10 kHz felett letört, mono): automatikus felismerés, exciter; élességnek nem számít
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 11, 0.25);
        magic::Biquad lp[6];
        for (auto& f : lp) magic::designLowpass(f, sr, 10000.0, 0.7071);
        for (float& v : L) for (auto& f : lp) v = f.process(v);
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        const double dHi = bandDb(L, tail, sr, 13000.0, 20000.0) - bandDb(inL, tail, sr, 13000.0, 20000.0);
        const double dAll = lufs(L, R, tail, sr) - lufs(inL, inL, tail, sr);
        CHECK(r.last.content == magic::kProfArchive && r.last.bandwidthHz < 14500.0f && r.last.harshness < 0.3f &&
                  r.last.exciterMix > 0.05f && dHi > 3.0 && std::fabs(dAll) < 0.5,
              "archív: profil %u, sávszélesség %.0f Hz, élesség %.2f, exciter %.0f %%, 13-20 kHz %+.1f dB, hangosság %+.2f LU",
              r.last.content, r.last.bandwidthHz, r.last.harshness, r.last.exciterMix * 100.0f, dHi, dAll);
        checkLimits(r, "archív");
    }
    // 8b. „Bátor” tartomány (200 %): ugyanazokon a jeleken erősebb beavatkozás, a kibővített korlátokon belül; a
    // rendben lévő jelen (rózsaszín zaj) is van hatás, 100 %-on ott nincs
    {
        struct Case { const char* name; int kind; };
        for (const Case c : { Case{ "rendben lévő jel", 0 }, Case{ "keskeny keverés", 1 }, Case{ "archív", 2 } }) {
            auto make = [&](std::vector<float>& L, std::vector<float>& R) {
                if (c.kind == 0) { L = pinkNoise(n, 1, 0.25); R = L; }
                else if (c.kind == 1) {
                    const std::vector<float> M = pinkNoise(n, 4, 0.2), S = pinkNoise(n, 5, 0.02);
                    L.resize(n); R.resize(n);
                    for (size_t i = 0; i < n; ++i) { L[i] = M[i] + S[i]; R[i] = M[i] - S[i]; }
                } else {
                    L = pinkNoise(n, 11, 0.25);
                    magic::Biquad lp[6];
                    for (auto& f : lp) magic::designLowpass(f, sr, 10000.0, 0.7071);
                    for (float& v : L) for (auto& f : lp) v = f.process(v);
                    R = L;
                }
            };
            double diff[2] = { 0, 0 };
            MagicRun runs[2];
            for (int k = 0; k < 2; ++k) {
                auto mt = std::make_unique<magic::MagicTouch>();
                mt->setControl(k == 0 ? 100.0f : 200.0f, false, false);
                std::vector<float> L, R;
                make(L, R);
                const std::vector<float> inL = L;
                runs[k] = runMagic(*mt, L, R);
                double e = 0, ein = 0;
                for (size_t i = tail; i < n; ++i) { const double d = L[i] - inL[i]; e += d * d; ein += static_cast<double>(inL[i]) * inL[i]; }
                diff[k] = 10.0 * std::log10(e / ein + 1e-30);   // a változás energiája a jelhez képest (dB)
            }
            CHECK(diff[1] > diff[0] + 3.0 && (c.kind != 0 || diff[1] > -40.0),
                  "Bátor (200 %%), %s: a változás %.1f dB a jelhez képest (100 %%-on %.1f dB)", c.name, diff[1], diff[0]);
            checkLimits(runs[1], c.name, 1.0f);
        }
    }
    // 9. Beszéd: automatikus felismerés (legfeljebb kb. 15 s), mélyvágás, szintkiegyenlítés (a második fele 8 dB-lel halkabb)
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        const size_t ns = static_cast<size_t>(sr * 60);
        std::vector<float> L = synthSpeech(ns, 12, sr, 0.3);
        for (size_t i = ns / 2; i < ns; ++i) L[i] *= 0.398f;
        std::vector<float> R = L, inL = L, inR = R;
        const MagicRun r = runMagic(*mt, L, R);
        const size_t a0 = static_cast<size_t>(sr * 18), a1 = ns / 2, b0 = static_cast<size_t>(sr * 40), b1 = ns;
        const double stepIn = segDb(inL, inR, a0, a1) - segDb(inL, inR, b0, b1);
        const double stepOut = segDb(L, R, a0, a1) - segDb(L, R, b0, b1);
        const double dAll = lufs(L, R, a0, sr) - lufs(inL, inR, a0, sr);
        CHECK(r.last.content == magic::kProfSpeech && r.firstSpeechS > 0 && r.firstSpeechS < 16.0 && r.last.lowCut > 0.9f,
              "beszéd: felismerve %.1f s után (beszéd-jelleg %.2f), mélyvágás %.2f", r.firstSpeechS, r.last.speechScore, r.last.lowCut);
        CHECK(stepOut < stepIn - 3.0 && std::fabs(dAll) < 2.0,
              "beszéd szintkiegyenlítés: a szintugrás %.1f -> %.1f dB, hangosság %+.2f LU", stepIn, stepOut, dAll);
        checkLimits(r, "beszéd");
    }
    // 10. Kézi tartalom: Beszéd a zenére (azonnal beszéd profil), Zene a beszédre (nincs mélyvágás, szintkiegyenlítés)
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false, magic::kCharNatural, magic::kContentSpeech);
        std::vector<float> L = pinkNoise(n / 2, 13, 0.2), R = L;
        const MagicRun r = runMagic(*mt, L, R);
        auto mt2 = std::make_unique<magic::MagicTouch>();
        mt2->setControl(100.0f, false, false, magic::kCharNatural, magic::kContentMusic);
        std::vector<float> L2 = synthSpeech(n, 14, sr, 0.3), R2 = L2;
        const MagicRun r2 = runMagic(*mt2, L2, R2);
        CHECK(r.last.content == magic::kProfSpeech && r.last.contentAuto == 0 && r.last.lowCut > 0.9f &&
                  r2.last.content != magic::kProfSpeech && r2.firstSpeechS < 0 && r2.last.lowCut == 0.0f && r2.maxLevel == 0.0f,
              "kézi tartalom: Beszéd (profil %u, mélyvágás %.2f), Zene a beszédre (profil %u, beszéd-jelleg %.2f)",
              r.last.content, r.last.lowCut, r2.last.content, r2.last.speechScore);
    }
    // 11. Túltömörített jel ütésekkel: visszafogott tranziens-kiemelés, a csúcs nem nő −1 dBFS fölé, hangerő-semleges
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 15, 0.6);
        for (float& v : L) v = 0.5f * std::tanh(3.0f * v);   // „téglafal” master
        const std::vector<float> kick = sine(60.0, 1.0, n, sr);
        const size_t period = static_cast<size_t>(sr * 0.5);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i % period) / sr;
            L[i] += static_cast<float>(0.3 * std::exp(-t / 0.03) * kick[i]);
        }
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        float pkIn = 0, pkOut = 0;
        for (size_t i = tail; i < n; ++i) { pkIn = std::max(pkIn, std::fabs(inL[i])); pkOut = std::max(pkOut, std::fabs(L[i])); }
        const double dAll = lufs(L, R, tail, sr) - lufs(inL, inL, tail, sr);
        CHECK((r.last.content == magic::kProfMusicDense || r.last.content == magic::kProfMusic) && r.last.crestDb < 11.0f &&
                  r.maxTransNow > 0.2f && pkOut <= std::max(pkIn, magic::kPeakCeiling) + 1e-4f && std::fabs(dAll) < 0.5,
              "túltömörített: profil %u, csúcstényező %.1f dB, LRA %.1f, tranziens legfeljebb %.2f dB, csúcs %.3f -> %.3f, hangosság %+.2f LU",
              r.last.content, r.last.crestDb, r.last.lra, r.maxTransNow, pkIn, pkOut, dAll);
        checkLimits(r, "túltömörített");
    }
    // 12. Karakter: Meleg (több mély, kevesebb magas), Fényes (levegő), Tágas (a mérsékelten keskeny keverés is tágul)
    {
        auto runChar = [&](int32_t c, std::vector<float>& L, std::vector<float>& R) {
            auto mt = std::make_unique<magic::MagicTouch>();
            mt->setControl(100.0f, false, false, c, magic::kContentAuto);
            return runMagic(*mt, L, R);
        };
        std::vector<float> Lw = pinkNoise(n, 16, 0.2), Rw = Lw, in = Lw;
        const MagicRun rw = runChar(magic::kCharWarm, Lw, Rw);
        const double dLow = bandDb(Lw, tail, sr, 40.0, 140.0) - bandDb(in, tail, sr, 40.0, 140.0);
        const double dHigh = bandDb(Lw, tail, sr, 11000.0, 16000.0) - bandDb(in, tail, sr, 11000.0, 16000.0);
        const double dAll = lufs(Lw, Rw, tail, sr) - lufs(in, in, tail, sr);
        CHECK(rw.last.bodyDb > 1.0f && rw.last.warmthMix > 0.03f && rw.last.airGainDb < -0.5f && dLow - dHigh > 1.5 &&
                  std::fabs(dAll) < 0.5,
              "Meleg: mély polc %+.2f dB, meleg felharmonikusok %.0f %%, levegő %+.2f dB; mély %+.2f, magas %+.2f dB, hangosság %+.2f LU",
              rw.last.bodyDb, rw.last.warmthMix * 100.0f, rw.last.airGainDb, dLow, dHigh, dAll);
        checkLimits(rw, "Meleg");
        // Fényes: tipikus zenei spektrumon (a magas a rózsaszín zajnál tompább), a Természeteshez képest
        std::vector<float> dull = pinkNoise(n, 19, 0.2);
        magic::Biquad hs;
        magic::designHighShelf(hs, sr, 6000.0, -10.0, 0.9);
        for (float& v : dull) v = hs.process(v);
        std::vector<float> Ln = dull, Rn = dull, Lb = dull, Rb = dull;
        const MagicRun rn = runChar(magic::kCharNatural, Ln, Rn);
        const MagicRun rb = runChar(magic::kCharBright, Lb, Rb);
        const double dHiB = bandDb(Lb, tail, sr, 11000.0, 16000.0) - bandDb(Ln, tail, sr, 11000.0, 16000.0);
        CHECK(rb.last.airGainDb > rn.last.airGainDb + 1.0f && dHiB > 0.6,
              "Fényes: levegő %+.2f dB (Természetes: %+.2f dB), 11-16 kHz a Természeteshez képest %+.2f dB",
              rb.last.airGainDb, rn.last.airGainDb, dHiB);
        checkLimits(rb, "Fényes");
        float width[2] = { 0, 0 };
        for (int k = 0; k < 2; ++k) {
            const std::vector<float> M = pinkNoise(n, 17, 0.2), S = pinkNoise(n, 18, 0.056);   // S/M ≈ −11 dB
            std::vector<float> L(n), R(n);
            for (size_t i = 0; i < n; ++i) { L[i] = M[i] + S[i]; R[i] = M[i] - S[i]; }
            width[k] = runChar(k == 0 ? magic::kCharNatural : magic::kCharSpacious, L, R).last.widthGainDb;
        }
        CHECK(width[0] < 0.01f && width[1] > 0.5f, "Tágas: S/M −11 dB-nél tágítás %.2f dB (Természetes: %.2f dB)", width[1], width[0]);
    }
    // 13. De-hum: 50 Hz-es zümmögés és felharmonikusai szakaszos zenében (a halk részekben is szól)
    for (double base : { 50.0, 60.0 }) {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        // a zümmögés a halk részekben (1,5 s, 4,5 s-onként) jól hallható, a hangosakban a zene alatt van;
        // a felismeréshez a halk részek átlagspektruma kell (kb. 15 s), ezért hosszabb a jel
        const size_t nh = static_cast<size_t>(sr * 40), tailH = static_cast<size_t>(sr * 30);
        std::vector<float> L = pinkNoise(nh, 20, 0.2);
        for (size_t i = 0; i < nh; ++i) if ((i / static_cast<size_t>(sr * 1.5)) % 3 == 2) L[i] *= 0.05f;
        std::vector<float> clean = L;
        const double amps[4] = { 0.006, 0.004, 0.003, 0.002 };
        for (int h = 0; h < 4; ++h) {
            const std::vector<float> s = sine(base * (h + 1), amps[h], nh, sr);
            for (size_t i = 0; i < nh; ++i) L[i] += s[i];
        }
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        double worst = -1e9;
        for (int h = 0; h < 3; ++h) {
            const double f = base * (h + 1);
            const double hin = toneAmp(inL, tailH, f, sr), hcl = toneAmp(clean, tailH, f, sr), hout = toneAmp(L, tailH, f, sr);
            worst = std::max(worst, 20 * std::log10((hout + 1e-9) / (hin - hcl + 1e-9)));
        }
        const double d1k = bandDb(L, tailH, sr, 800.0, 1250.0) - bandDb(inL, tailH, sr, 800.0, 1250.0);
        CHECK(std::fabs(r.last.humHz - base) < 0.3f && r.last.humCount >= 3 && worst < -10.0 && std::fabs(d1k) < 0.2,
              "de-hum %.0f Hz: felismerve %.2f Hz, %u felharmonikus, legfeljebb %.1f dB vágás; a zümmögés legalább %.1f dB-lel halkabb, 1 kHz %+.2f dB",
              base, r.last.humHz, r.last.humCount, r.last.humCutDb, -worst, d1k);
        checkLimits(r, "de-hum");
    }
    // 14. Sziszegés (állandó magas zajpadló) szakaszos zenében: sávonkénti zajcsökkentés a halk részekben, a hangosakban nem
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> L = pinkNoise(n, 21, 0.25), hissOnly(n);
        std::mt19937 rng(22);
        std::normal_distribution<double> g(0.0, 1.0);
        magic::BiquadD hhp;
        magic::designHighpass(hhp, sr, 2000.0, 0.7071);
        std::vector<bool> quiet(n);
        for (size_t i = 0; i < n; ++i) {
            quiet[i] = (i / static_cast<size_t>(sr * 0.5)) % 5 == 4;
            hissOnly[i] = static_cast<float>(0.002 * hhp.process(g(rng)));
            L[i] = L[i] * (quiet[i] ? 0.0f : 1.0f) + hissOnly[i];
        }
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        double eqIn = 0, eqOut = 0, elIn = 0, elOut = 0;
        for (size_t i = n - static_cast<size_t>(sr * 6); i < n; ++i) {   // a beállás után (a zajpadlóhoz 5 s előzmény kell)
            const size_t ph = i % static_cast<size_t>(sr * 2.5);
            if (quiet[i] && ph > sr * 2.1 && ph < sr * 2.45) { eqIn += inL[i] * inL[i]; eqOut += L[i] * L[i]; }
            if (!quiet[i] && ph > sr * 0.2 && ph < sr * 1.8) { elIn += inL[i] * inL[i]; elOut += L[i] * L[i]; }
        }
        const double dq = 10 * std::log10(eqOut / eqIn), dl = 10 * std::log10(elOut / elIn);
        CHECK(r.last.nrMode == 1 && dq < -2.0 && dq > -magic::kMaxNrDb - 0.5 && std::fabs(dl) < 0.5,
              "sziszegés: sávonkénti zajcsökkentés legfeljebb %.1f dB; a halk részekben %+.1f dB, a hangosakban %+.2f dB",
              r.last.nrDb, dq, dl);
        checkLimits(r, "sziszegés");
    }
    // 15. Kattanások archív felvételen: javítás 2,7 ms késleltetéssel; az A/B eredeti jele is késleltetett
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false);
        std::vector<float> clean = pinkNoise(n, 23, 0.25);
        magic::Biquad lp[6];
        for (auto& f : lp) magic::designLowpass(f, sr, 10000.0, 0.7071);
        for (float& v : clean) for (auto& f : lp) v = f.process(v);
        std::vector<float> L = clean;
        std::mt19937 rng(24);
        std::uniform_real_distribution<double> u(0.0, 1.0);
        std::vector<size_t> pos;
        for (size_t t = static_cast<size_t>(sr); t + 10 < n; t += static_cast<size_t>(sr * (0.2 + 0.2 * u(rng)))) {
            const float A = static_cast<float>((u(rng) < 0.5 ? -1 : 1) * (0.1 + 0.3 * u(rng)));
            L[t] += A; L[t + 1] += 0.5f * A;
            pos.push_back(t);
        }
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        const size_t D = static_cast<size_t>(std::lround(r.last.latencyMs * sr / 1000.0));
        double eIn = 0, eOut = 0;
        for (size_t t : pos) {
            if (t < tail) continue;
            for (size_t k = t - 4; k < t + 6; ++k) {
                eIn += std::pow(inL[k] - clean[k], 2);
                if (k + D < n) eOut += std::pow(L[k + D] - clean[k], 2);
            }
        }
        const double dClick = 10 * std::log10(eOut / eIn);
        CHECK(r.last.latencyMs > 2.0f && r.last.latencyMs < 3.0f && r.last.clickRate > 1.0f && dClick < -10.0,
              "kattanások: %.1f/s felismerve, késleltetés %.1f ms, a kattanások energiája %.1f dB",
              r.last.clickRate, r.last.latencyMs, dClick);
        checkLimits(r, "kattanások");
        // A/B: az eredeti jel szól, a késleltetéssel együtt (nincs időbeli ugrás)
        mt->setControl(100.0f, true, false);
        std::vector<float> L2 = pinkNoise(static_cast<size_t>(sr), 25, 0.2), R2 = L2, in2 = L2;
        runMagic(*mt, L2, R2);
        double maxDiff = 0;
        for (size_t i = static_cast<size_t>(sr * 0.1); i < L2.size(); ++i)
            maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(L2[i] - in2[i - D])));
        CHECK(maxDiff < 1e-6, "A/B késleltetett helyreállítás mellett: az eredeti jel, %zu mintával késleltetve (eltérés %.2e)", D, maxDiff);
    }
    // 16. Zajos beszéd: RNNoise (ha beépült, 48 kHz), különben sávonkénti zajcsökkentés; a beszéd szintje marad
    {
        auto mt = std::make_unique<magic::MagicTouch>();
        mt->setControl(100.0f, false, false, magic::kCharNatural, magic::kContentSpeech);
        const size_t ns = static_cast<size_t>(sr * 40);
        const std::vector<float> sp = synthSpeech(ns, 26, sr, 0.3), noise = pinkNoise(ns, 27, 0.03);
        std::vector<float> L(ns);
        for (size_t i = 0; i < ns; ++i) L[i] = sp[i] + noise[i];
        std::vector<float> R = L, inL = L;
        const MagicRun r = runMagic(*mt, L, R);
        const size_t D = static_cast<size_t>(std::lround(r.last.latencyMs * sr / 1000.0));
        const size_t F = 960;
        double ep = 0, ip = 0, es = 0, is = 0;
        for (size_t k = static_cast<size_t>(sr * 20) / F; (k + 2) * F + D < ns; ++k) {
            double c = 0, x = 0, y = 0;
            for (size_t j = 0; j < F; ++j) {
                const size_t t = k * F + j;
                c += sp[t] * sp[t]; x += inL[t] * inL[t]; y += L[t + D] * L[t + D];
            }
            if (c < 1e-10) { ip += x; ep += y; } else if (c > 1e-3 * F) { is += x; es += y; }
        }
        const double dp = 10 * std::log10(ep / ip), ds = 10 * std::log10(es / is);
        const bool rnn = magic::RnnDenoiser::available();
        CHECK(r.last.nrMode == (rnn ? 2u : 1u) && dp < -2.0 && ds - dp > 1.5,
              "zajos beszéd (%s): késleltetés %.1f ms, a szünetekben %+.1f dB, a beszédben %+.1f dB",
              rnn ? "RNNoise" : "sávonkénti", r.last.latencyMs, dp, ds);
        checkLimits(r, "zajos beszéd");
    }
    // 7. A láncban: 0 %-on ki van kerülve (bitre érintetlen), és a ki-be kapcsolás kattanásmentes
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagMagic, true);
        d.magicAmount = 0.0f;
        chain.applyParamsRT(d);
        std::vector<float> L = pinkNoise(48000, 10, 0.2), R = L, in = L;
        runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 480);
        bool same = true;
        for (size_t i = 0; i < L.size(); ++i) same = same && L[i] == in[i];
        CHECK(same, "láncban 0 %%-on: bitre érintetlen");
        std::vector<float> s = sine(440.0, 0.3, 96000, sr), s2 = s;
        size_t blk = 0;
        runBlocks([&](float* a, float* b, size_t m) {
            if (blk == 50) { d.magicAmount = 60.0f; chain.applyParamsRT(d); }
            if (blk == 120) { d.set(kFlagMagic, false); chain.applyParamsRT(d); }
            chain.process(a, b, m);
            ++blk;
        }, s, s2, 480);
        float jump = 0;
        for (size_t i = 1; i < s.size(); ++i) jump = std::max(jump, std::fabs(s[i] - s[i - 1]));
        const float base = static_cast<float>(2.0 * kPi * 440.0 / sr * 0.3);
        CHECK(jump < base * 1.6f, "Magic Touch be- és kikapcsolása kattanásmentes (legnagyobb lépés %.4f, szinusz %.4f)", jump, base);
    }
}

/** A tiszta szinusz szintje a mélyvágás után (a lánc teljes útján, a belépő átúsztatás után). */
static double subsonicGainDb(double f, int32_t subHz, double sr, bool monoOn = true) {
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(sr);
    ParamData d = transparentParams();
    d.set(kFlagMono, monoOn);
    d.subsonicHz = subHz;
    chain.applyParamsRT(d);
    const size_t n = static_cast<size_t>(4.0 * sr);
    std::vector<float> L = sine(f, 0.5, n, sr), R = L;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    return 20.0 * std::log10(toneAmp(L, n - static_cast<size_t>(sr), f, sr) / 0.5);
}

/** Véletlen jel a lánc után, a kapcsolás átúsztatása utáni része megegyezik-e a bemenettel (bit-pontosan). */
static bool passesUnchanged(const ParamData& d) {
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(48000.0);
    chain.applyParamsRT(d);
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-0.9f, 0.9f);
    std::vector<float> L(24000), R(24000);
    for (auto& v : L) v = u(rng);
    for (auto& v : R) v = u(rng);
    const std::vector<float> L0 = L, R0 = R;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    const size_t from = 4800;   // az első 0,1 s az átúsztatás (5 ms le, 5 ms fel) miatt nem számít
    return std::equal(L.begin() + from, L.end(), L0.begin() + from) && std::equal(R.begin() + from, R.end(), R0.begin() + from);
}

/**
 * Mélyvágás a Bass Enhancer előtt: a hallható tartomány alatti zörejből (15 Hz) a Bass Enhancer ne keltsen hallható
 * felharmonikusokat. A felharmonikusok (45, 60, 75, 90 Hz) a 30 Hz-es mélyvágás fölé esnek, ezért ha a vágás csak a
 * Bass Enhancer után jönne, nem tudná eltávolítani őket. A mérés a lánc teljes útján, 15 Hz-es, −6 dBFS-es szinusszal.
 */
static void testSubsonicBeforeBass() {
    std::printf("[9b] Mélyvágás a Bass Enhancer előtt: 15 Hz-es zörejből nem keletkezik hallható felharmonikus\n");
    const double sr = 48000.0;
    auto harmonicsDb = [&](int32_t subHz, double& h45, double& h60, double& h90) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagBass, true);
        d.bassAmountDb = 12.0f;
        d.set(kFlagMono, true);
        d.subsonicHz = subHz;
        chain.applyParamsRT(d);
        const size_t n = static_cast<size_t>(6.0 * sr);
        std::vector<float> L = sine(15.0, 0.5, n, sr), R = L;
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
        const size_t from = n - static_cast<size_t>(4.0 * sr);
        auto db = [&](double f) { return 20.0 * std::log10(toneAmp(L, from, f, sr) + 1e-12); };
        h45 = db(45.0); h60 = db(60.0); h90 = db(90.0);
    };
    double o45, o60, o90, c45, c60, c90;
    harmonicsDb(0, o45, o60, o90);
    harmonicsDb(30, c45, c60, c90);
    std::printf("         vágás nélkül: 45 Hz %.1f dBFS, 60 Hz %.1f dBFS, 90 Hz %.1f dBFS\n", o45, o60, o90);
    std::printf("         30 Hz-es vágással: 45 Hz %.1f dBFS, 60 Hz %.1f dBFS, 90 Hz %.1f dBFS\n", c45, c60, c90);
    // A 24 dB/oktáves vágás a 15 Hz-et (egy oktávval a 30 Hz alatt) kb. 25 dB-lel csillapítja, a Bass Enhancer a
    // maradékot +12 dB-lel emeli: a 45 Hz-es felharmonikus ennél jobban nem csökkenhet. Ha a vágás a Bass Enhancer után
    // futna (a régi sorrend), a 45 Hz −15 dBFS körül maradna, és csak kb. 6 dB-lel csökkenne.
    const double worst = std::max({ c45, c60, c90 });
    CHECK(worst < -45.0, "30 Hz-es mélyvágással a legerősebb hallható felharmonikus %.1f dBFS (elvárt < −45)", worst);
    CHECK(std::max({ o45, o60, o90 }) - worst > 30.0,
          "a mélyvágás legalább 30 dB-lel csökkenti a felharmonikusokat (%.1f dB)", std::max({ o45, o60, o90 }) - worst);
}

static void testMonoBass() {
    std::printf("[9] Mélyvágás (10–60 Hz, 1 Hz-es lépés, 4. rendű Butterworth, 24 dB/oktáv) és a kikapcsolt modul\n");
    const double sr = 48000.0;
    // A lánc valódi útján mért szint, a 4. rendű Butterworth elvárt értékeivel: fc-n −3,01 dB, fc/2-n −24,1 dB,
    // 2·fc-n −0,017 dB. (A 2026-12-21 előtti LR4-nél fc-n −6 dB volt: a Q-pár elrontását az fc-s pont jelzi.)
    for (int32_t hz : { 10, 13, 20, 25, 33, 47, 60 }) {
        const double gc = subsonicGainDb(hz, hz, sr), gh = subsonicGainDb(0.5 * hz, hz, sr);
        const double g2c = subsonicGainDb(2.0 * hz, hz, sr), g4c = subsonicGainDb(4.0 * hz, hz, sr);
        CHECK(std::abs(gc + 3.01) < 0.1 && std::abs(gh + 24.1) < 0.3 && g2c > -0.1 && g2c <= 0.01 && std::abs(g4c) < 0.05,
              "%d Hz: fc-n %.2f dB (Butterworth-4: −3,01), fc/2-n %.2f dB (−24,1), 2·fc-n %.3f dB, 4·fc-n %.3f dB",
              hz, gc, gh, g2c, g4c);
    }
    const double g = subsonicGainDb(100.0, 30, sr);
    CHECK(std::abs(g) < 0.1, "30 Hz-es vágás mellett 100 Hz szintje %.3f dB (a hangzás érintetlen)", g);
    const double g35 = subsonicGainDb(140.0, 35, sr);
    CHECK(std::abs(g35) < 0.1, "35 Hz-es vágás mellett 140 Hz szintje %.3f dB (a hangzás érintetlen)", g35);

    // A javaslati szabály (≤ 0,3 dB veszteség a hangfal −6 dB-es pontján, terv 3. pont) példái a lánc valódi szűrőjével:
    // a javasolt vágás még belefér, az 1 Hz-cel magasabb már nem (55 Hz -> 39, 40 Hz -> 28, 30 Hz -> 21 Hz)
    for (const auto& ex : { std::array<int32_t, 2>{ 55, 39 }, std::array<int32_t, 2>{ 40, 28 }, std::array<int32_t, 2>{ 30, 21 } }) {
        const double at = subsonicGainDb(ex[0], ex[1], sr), above = subsonicGainDb(ex[0], ex[1] + 1, sr);
        CHECK(at >= -0.3 && at < -0.15 && above < -0.3,
              "0,3 dB-es szabály: %d Hz-es hangfal, %d Hz-es vágás: a hangfal pontján %.3f dB (≥ −0,3), %d Hz-cel %.3f dB (< −0,3)",
              ex[0], ex[1], at, ex[1] + 1, above);
    }

    for (int32_t v : { 10, 15, 25, 33, 35, 47, 60 }) {
        ParamData ok = transparentParams();
        ok.subsonicHz = v;
        sanitizeParams(ok);
        CHECK(ok.subsonicHz == v, "a %d Hz-es vágás érvényes (megmarad)", v);
    }
    // S2: a tartományon kívüli pozitív érték a szélre áll, csak a 0 és a 0 alatti kapcsol ki
    for (const auto& c : { std::array<int32_t, 2>{ 5, 10 }, { 9, 10 }, { 61, 60 }, { 100, 60 }, { 0, 0 }, { -10, 0 } }) {
        ParamData bad = transparentParams();
        bad.subsonicHz = c[0];
        sanitizeParams(bad);
        CHECK(bad.subsonicHz == c[1], "tartományon kívüli vágás: %d Hz -> %d (%d)", c[0], c[1], bad.subsonicHz);
    }

    ParamData on0 = transparentParams();
    on0.set(kFlagMono, true);
    CHECK(passesUnchanged(on0), "modul bekapcsolva, de vágás ki: bit-pontosan átlátszó");
    // A mélyvágás a v16 óta a Mono modultól független: kikapcsolt Mono mellett is vág, és a lánc nem átlátszó
    ParamData offHz = transparentParams();
    offHz.subsonicHz = 20;
    const double gOff = subsonicGainDb(20.0, 20, sr, false), gOff4 = subsonicGainDb(80.0, 20, sr, false);
    CHECK(std::abs(gOff + 3.01) < 0.1 && std::abs(gOff4) < 0.1 && AetherChain::modifiesSignal(offHz) && !passesUnchanged(offHz),
          "Mono kikapcsolva, vágás 20 Hz: a mélyvágás fut (20 Hz %.2f dB, 80 Hz %.3f dB), a lánc jelzi, hogy módosít", gOff, gOff4);
    CHECK(!AetherChain::modifiesSignal(transparentParams()) && passesUnchanged(transparentParams()),
          "Mono kikapcsolva, vágás ki: bit-pontosan átlátszó");

    // Mono-keverés: a bal csatornán csak szinusz szól, így M = S = a jel fele. A középső csatorna (M) nem változhat,
    // az oldalsó (S) 100 Hz alatt a HP4 szerint csökken (50 Hz: −24,6 dB, 100 Hz: −6 dB), 1 kHz-en nem.
    auto monoLevels = [&](double f, double amount, double& mDb, double& sDb) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagMono, true);
        d.monoAmount = static_cast<float>(amount);
        chain.applyParamsRT(d);
        const size_t n = static_cast<size_t>(4.0 * sr);
        std::vector<float> L = sine(f, 0.5, n, sr), R(n, 0.0f);
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
        std::vector<float> M(n), S(n);
        for (size_t i = 0; i < n; ++i) { M[i] = 0.5f * (L[i] + R[i]); S[i] = 0.5f * (L[i] - R[i]); }
        const size_t from = n - static_cast<size_t>(sr);
        mDb = 20.0 * std::log10(toneAmp(M, from, f, sr) / 0.25);
        sDb = 20.0 * std::log10(toneAmp(S, from, f, sr) / 0.25);
    };
    double m50, s50, m100, s100, m1k, s1k, m50h, s50h;
    monoLevels(50.0, 100.0, m50, s50);
    monoLevels(100.0, 100.0, m100, s100);
    monoLevels(1000.0, 100.0, m1k, s1k);
    monoLevels(50.0, 50.0, m50h, s50h);
    CHECK(std::abs(s50 + 24.6) < 0.5 && std::abs(s100 + 6.0) < 0.3 && std::abs(s1k) < 0.1,
          "mono 100%%: oldalsó szint 50 Hz %.2f dB, 100 Hz %.2f dB, 1 kHz %.2f dB (LR4, fc 100 Hz)", s50, s100, s1k);
    CHECK(std::abs(m50) < 0.05 && std::abs(m100) < 0.05 && std::abs(m1k) < 0.05,
          "mono 100%%: a középső csatorna szintje nem változik (50 Hz %.3f, 100 Hz %.3f, 1 kHz %.3f dB)", m50, m100, m1k);
    // Fáziskoherens keverés: S_out = AP(S) − a·LP(S), ahol AP = HP4 + LP4 (analóg prototípus, a bilineáris
    // transzformáció ezt az azonosságot megtartja). 50 %-on az eredő amplitúdó |HP4 + 0,5·LP4|.
    auto lr4 = [](double f, double fc, std::complex<double>& hp, std::complex<double>& lp) {
        const double x = f / fc;
        const std::complex<double> den(1.0 - x * x, std::sqrt(2.0) * x);
        hp = std::pow(-x * x / den, 2);
        lp = std::pow(1.0 / den, 2);
    };
    std::complex<double> hp50, lp50;
    lr4(50.0, 100.0, hp50, lp50);
    const double expect = 20.0 * std::log10(std::abs(hp50 + 0.5 * lp50));
    CHECK(std::abs(s50h - expect) < 0.1 && std::abs(m50h) < 0.05,
          "mono 50%%: 50 Hz-es oldalsó szint %.2f dB (várt %.2f dB, a fázissal együtt)", s50h, expect);

    // A régi képlet hibái a határfrekvencián (HP4 = −0,5): 67 %-on bevágás az oldalsó jelben, 100 %-on a csak bal oldali
    // basszus a jobb oldalon szólt hangosabban. Helyesen 67 %-on |−1 + ⅔·0,5| = ⅔ (−3,5 dB), 100 %-on a bal csatorna
    // 0,75, a jobb 0,25 (a bemenethez képest).
    double m100t, s100t;
    monoLevels(100.0, 100.0 * 2.0 / 3.0, m100t, s100t);
    CHECK(std::abs(s100t - 20.0 * std::log10(2.0 / 3.0)) < 0.2 && std::abs(m100t) < 0.05,
          "mono 67%%, 100 Hz (a határon): oldalsó szint %.2f dB (várt −3,52 dB, nincs bevágás), középső %.3f dB", s100t, m100t);
    auto lrLevels = [&](double f, double amount, double& lAmp, double& rAmp) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagMono, true);
        d.monoAmount = static_cast<float>(amount);
        chain.applyParamsRT(d);
        const size_t n = static_cast<size_t>(4.0 * sr);
        std::vector<float> L = sine(f, 0.5, n, sr), R(n, 0.0f);
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
        const size_t from = n - static_cast<size_t>(sr);
        lAmp = toneAmp(L, from, f, sr) / 0.5;
        rAmp = toneAmp(R, from, f, sr) / 0.5;
    };
    double lFc, rFc, l40, r40;
    lrLevels(100.0, 100.0, lFc, rFc);
    lrLevels(40.0, 100.0, l40, r40);
    CHECK(std::abs(lFc - 0.75) < 0.01 && std::abs(rFc - 0.25) < 0.01,
          "mono 100%%, csak bal oldali 100 Hz (a határon): bal %.3f, jobb %.3f (várt 0,75 / 0,25: nem fordul át)", lFc, rFc);
    std::complex<double> hp40, lp40;
    lr4(40.0, 100.0, hp40, lp40);
    // L = AP·M + HP·S = 0,5·(AP + HP), R = 0,5·(AP − HP); AP = HP + LP
    const double l40e = std::abs(0.5 * (2.0 * hp40 + lp40)), r40e = std::abs(0.5 * lp40);
    CHECK(std::abs(l40 - l40e) < 0.01 && std::abs(r40 - r40e) < 0.01 && l40 > r40,
          "mono 100%%, csak bal oldali 40 Hz: bal %.3f (várt %.3f), jobb %.3f (várt %.3f)", l40, l40e, r40, r40e);

    // Keverés vissza 0 %-ra: az áttűnés (20 + 20 ms) után a kimenet ismét bit-pontosan a bemenet
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagMono, true);
        d.monoAmount = 100.0f;
        chain.applyParamsRT(d);
        const size_t n = static_cast<size_t>(0.5 * sr);
        std::vector<float> L = sine(60.0, 0.5, n, sr), R = sine(90.0, 0.3, n, sr);
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
        d.monoAmount = 0.0f;
        chain.applyParamsRT(d);
        std::vector<float> L2 = sine(60.0, 0.5, n, sr), R2 = sine(90.0, 0.3, n, sr);
        const std::vector<float> L2in = L2, R2in = R2;
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L2, R2, 480);
        const size_t from = static_cast<size_t>(0.1 * sr);
        bool same = true;
        for (size_t i = from; i < n; ++i) same = same && L2[i] == L2in[i] && R2[i] == R2in[i];
        bool changedBefore = false;
        for (size_t i = 0; i < static_cast<size_t>(0.02 * sr); ++i) changedBefore = changedBefore || L2[i] != L2in[i];
        CHECK(same && changedBefore, "keverés 100 %% -> 0 %%: 100 ms után bit-pontosan átlátszó (az áttűnés alatt még feldolgozott)");
    }

    // Állítható határfrekvencia: 200 Hz-nél a 200 Hz-es oldalsó jel −6 dB (LR4 fc), a 100 Hz-es kb. −24,6 dB,
    // 50 Hz-nél a 100 Hz-es már csak kb. −0,5 dB (egy oktávval a határ fölött); a középső csatorna érintetlen
    auto monoAt = [&](double f, double fc, double& mDb, double& sDb) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagMono, true);
        d.monoAmount = 100.0f;
        d.monoFreqHz = static_cast<float>(fc);
        chain.applyParamsRT(d);
        const size_t n = static_cast<size_t>(4.0 * sr);
        std::vector<float> L = sine(f, 0.5, n, sr), R(n, 0.0f);
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
        std::vector<float> M(n), S(n);
        for (size_t i = 0; i < n; ++i) { M[i] = 0.5f * (L[i] + R[i]); S[i] = 0.5f * (L[i] - R[i]); }
        const size_t from = n - static_cast<size_t>(sr);
        mDb = 20.0 * std::log10(toneAmp(M, from, f, sr) / 0.25);
        sDb = 20.0 * std::log10(toneAmp(S, from, f, sr) / 0.25);
    };
    double m200, s200, m100f, s100f, m100l, s100l;
    monoAt(200.0, 200.0, m200, s200);
    monoAt(100.0, 200.0, m100f, s100f);
    monoAt(100.0, 50.0, m100l, s100l);
    const double x4 = 100.0 / 50.0;
    const std::complex<double> hp4 = std::pow(-x4 * x4 / std::complex<double>(1.0 - x4 * x4, std::sqrt(2.0) * x4), 2);
    const double s100Expect = 20.0 * std::log10(std::abs(hp4));
    CHECK(std::abs(s200 + 6.0) < 0.3 && std::abs(s100f + 24.6) < 0.5 && std::abs(s100l - s100Expect) < 0.1,
          "mono határ 200 Hz: oldalsó 200 Hz %.2f dB, 100 Hz %.2f dB; határ 50 Hz: 100 Hz %.2f dB (várt %.2f)",
          s200, s100f, s100l, s100Expect);
    CHECK(std::abs(m200) < 0.05 && std::abs(m100f) < 0.05 && std::abs(m100l) < 0.05,
          "állítható határnál is érintetlen a középső csatorna (%.3f / %.3f / %.3f dB)", m200, m100f, m100l);
    ParamData badHz = transparentParams();
    badHz.monoFreqHz = 1000.0f;
    sanitizeParams(badHz);
    ParamData nanHz = transparentParams();
    nanHz.monoFreqHz = std::nanf("");
    sanitizeParams(nanHz);
    CHECK(badHz.monoFreqHz == 250.0f && nanHz.monoFreqHz == 100.0f, "érvénytelen határfrekvencia: 1000 Hz -> 250 Hz, NaN -> 100 Hz");
}

/** Konvolver be- és kikapcsolása: kikapcsolva a jel az átúsztatás után azonnal érintetlen (mint az EQ-nál). */
static void testConvolverToggle() {
    std::printf("[10] Konvolver ki-bekapcsolása: átúsztatás, azonnali bypass\n");
    const double sr = 48000.0;
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(sr);
    chain.startWorker();
    IrData ir;
    ir.sampleRate = 48000;
    ir.name = "teszt";
    ir.left.assign(2000, 0.0f);
    ir.left[10] = 0.5f;
    chain.submitIr(ir);
    ParamData on = transparentParams();
    on.set(kFlagConvolver, true);
    on.convAutogain = 0;
    chain.applyParamsRT(on);
    std::vector<float> z(480, 0.0f), z2(480, 0.0f);
    chain.process(z.data(), z2.data(), z.size());
    const bool idle = chain.waitIdle();
    for (int i = 0; i < 3; ++i) chain.process(z.data(), z2.data(), z.size());
    CHECK(idle && chain.convolverActive(), "konvolver bekapcsolva, IR betöltve");

    ParamData off = transparentParams();
    chain.applyParamsRT(off);
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> u(-0.9f, 0.9f);
    std::vector<float> L(9600), R(9600);
    for (auto& v : L) v = u(rng);
    for (auto& v : R) v = u(rng);
    const std::vector<float> L0 = L, R0 = R;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    const size_t from = 4800;   // az átúsztatás (5 ms le, 5 ms fel) után
    CHECK(std::equal(L.begin() + from, L.end(), L0.begin() + from) && std::equal(R.begin() + from, R.end(), R0.begin() + from),
          "konvolver kikapcsolva: a jel azonnal, bit-pontosan érintetlen (nincs utánhangzás)");
}

/**
 * Hallásvédelem: szűrőváltás közben a kimenet soha nem hangosabb a váltás előtti és utáni szint nagyobbikánál. A régi
 * szűrő nem szólalhat meg az újhoz szánt erősítéssel, a nyers jel sem a szűrőhöz szánttal, és a közben elavult szűrő sem.
 */
static void testConvolverSwitchLevel() {
    std::printf("[10b] Konvolver: szűrőváltás közben nincs hangos átmenet (±20 dB-es szűrők, ellentétes erősítéssel)\n");
    const double sr = 48000.0;
    constexpr size_t kBlk = 480;
    const auto gainIr = [](float g, const char* name) {
        IrData ir;
        ir.sampleRate = 48000;
        ir.name = name;
        ir.left.assign(24000, 0.0f);   // fél másodperc: a példány elkészítése nem pillanatszerű
        ir.left[0] = g;
        return ir;
    };
    const auto params = [](bool on, float outDb, int autogain = 0) {
        ParamData d = transparentParams();
        d.set(kFlagConvolver, on);
        d.convAutogain = autogain;
        d.convOutputGainDb = outDb;
        return d;
    };
    double phase = 0.0, loudest = 0.0;
    // 1 kHz-es, −26 dBFS-es szinusz; a visszaadott érték a blokk csúcsa a bemenethez képest
    const auto block = [&](AetherChain& c) {
        std::vector<float> l(kBlk), r(kBlk);
        for (size_t i = 0; i < kBlk; ++i) {
            l[i] = r[i] = static_cast<float>(0.05 * std::sin(phase));
            phase = std::fmod(phase + 2 * kPi * 1000.0 / sr, 2 * kPi);
        }
        c.process(l.data(), r.data(), kBlk);
        float pk = 0.0f;
        for (size_t i = 0; i < kBlk; ++i) pk = std::max({ pk, std::fabs(l[i]), std::fabs(r[i]) });
        return static_cast<double>(pk) / 0.05;
    };
    struct Case {
        const char* name;
        std::function<void(AetherChain&)> before, change;
        double levelBefore, levelAfter;   // a bemenethez képest (dB)
    };
    const Case cases[] = {
        { "halk szűrő +20 dB-lel -> 0 dB-es szűrő", [&](AetherChain& c) { c.submitIr(gainIr(0.1f, "halk")); c.applyParamsRT(params(true, 20.0f)); },
          [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f)); }, 0.0, -3.1 },
        { "0 dB-es szűrő -> halk szűrő +20 dB-lel", [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f)); },
          [&](AetherChain& c) { c.submitIr(gainIr(0.1f, "halk")); c.applyParamsRT(params(true, 20.0f)); }, -3.1, 0.0 },
        { "hangos szűrő -20 dB-lel -> 0 dB-es szűrő", [&](AetherChain& c) { c.submitIr(gainIr(10.0f, "hangos")); c.applyParamsRT(params(true, -20.0f)); },
          [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f)); }, 0.0, -3.1 },
        { "hangos szűrő automatikus szinttel -> 0 dB-es szűrő nélküle", [&](AetherChain& c) { c.submitIr(gainIr(10.0f, "hangos")); c.applyParamsRT(params(true, 0.0f, 1)); },
          [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f, 0)); }, 0.0, -3.1 },
        { "bekapcsolás: halk szűrő +20 dB-lel", [&](AetherChain& c) { c.submitIr(gainIr(0.1f, "halk")); c.applyParamsRT(params(false, 20.0f)); },
          [&](AetherChain& c) { c.applyParamsRT(params(true, 20.0f)); }, 0.0, 0.0 },
        { "bekapcsolás: 20 dB-t halkító szűrő (a nyers jel sem szól közben)",
          [&](AetherChain& c) { ParamData d = params(false, 0.0f); d.set(kFlagEq, true); d.preampDb = -20.0f; c.submitIr(gainIr(0.1f, "halk")); c.applyParamsRT(d); },
          [&](AetherChain& c) { c.applyParamsRT(params(true, 0.0f)); }, -20.0, -20.0 },
        { "két gyors váltás: a közben elavult, hangos szűrő nem szólal meg", [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "elso")); c.applyParamsRT(params(true, 0.0f)); },
          [&](AetherChain& c) {
              c.submitIr(gainIr(10.0f, "hangos"));
              std::this_thread::sleep_for(std::chrono::milliseconds(1));
              c.submitIr(gainIr(0.5f, "utolso"));
          }, -3.1, -6.0 },
        // A motorban a szűrő közvetlenül érkezik, a beállítás a hangszálon át, egy blokkal később: a háttérszál közben a
        // régi beállítással is elkészítheti az új szűrőt
        { "a szűrő megelőzi a beállítását: hangos szűrő, utána az automatikus szintje", [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f)); },
          [&](AetherChain& c) {
              c.submitIr(gainIr(10.0f, "hangos"));
              c.waitIdle();
              c.applyParamsRT(params(true, 0.0f, 1));
          }, -3.1, 0.0 },
        { "ugyanez, amikor a hívó a beállítást még a szűrő előtt olvasta", [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f)); },
          [&](AetherChain& c) {
              c.submitIr(gainIr(10.0f, "hangos"));
              c.waitIdle();
              loudest = std::max(loudest, block(c));
              c.applyParamsRT(params(true, 0.0f, 1));
          }, -3.1, 0.0 },
        { "kikapcsolás és hangos szűrő visszatöltése egyszerre", [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f)); },
          [&](AetherChain& c) {
              c.submitIr(gainIr(10.0f, "hangos"));
              c.waitIdle();
              c.applyParamsRT(params(false, 0.0f));
          }, -3.1, 0.0 },
        { "oda-vissza állított automatikus szint a csere közben (a visszaadott példány helyett új készül)",
          [&](AetherChain& c) { c.submitIr(gainIr(0.7f, "uj")); c.applyParamsRT(params(true, 0.0f, 1)); },
          [&](AetherChain& c) {
              c.submitIr(gainIr(10.0f, "hangos"));
              c.waitIdle();
              c.applyParamsRT(params(true, -20.0f, 0));
              loudest = std::max(loudest, block(c));
              loudest = std::max(loudest, block(c));
              c.applyParamsRT(params(true, 0.0f, 1));
          }, 0.0, 0.0 },
    };
    const int rounds = 4;   // a háttérszál üteméhez képest máshol induljon a váltás
    for (const Case& cs : cases) {
        double worst = 0.0, levelBefore = 0.0, levelAfter = 0.0;
        for (int round = 0; round < rounds; ++round) {
            const auto owner = makeChain();
            AetherChain& c = *owner;
            c.setSampleRate(sr);
            c.startWorker();
            const auto settle = [&] {
                for (int i = 0; i < 400; ++i) {
                    block(c);
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                    if (i > 20 && c.waitIdle()) break;
                }
                double pk = 0.0;
                for (int i = 0; i < 30; ++i) pk = std::max(pk, block(c) * (i > 15 ? 1.0 : 0.0));
                return pk;
            };
            cs.before(c);
            levelBefore = settle();
            std::this_thread::sleep_for(std::chrono::milliseconds(3 * round));
            loudest = 0.0;
            cs.change(c);
            double pk = loudest;
            const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
            while (std::chrono::steady_clock::now() < end) {
                pk = std::max(pk, block(c));
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            levelAfter = settle();
            worst = std::max({ worst, pk, levelAfter });
        }
        const auto db = [](double v) { return 20.0 * std::log10(std::max(v, 1e-9)); };
        std::printf("   -> %s: előtte %.1f, váltás közben legfeljebb %.1f, utána %.1f dB\n", cs.name, db(levelBefore), db(worst), db(levelAfter));
        CHECK(std::abs(db(levelBefore) - cs.levelBefore) < 0.3 && std::abs(db(levelAfter) - cs.levelAfter) < 0.3,
              "%s: a váltás előtti és utáni szint a várt (%.1f és %.1f dB)", cs.name, db(levelBefore), db(levelAfter));
        CHECK(db(worst) <= std::max(db(levelBefore), db(levelAfter)) + 1.0, "%s: a váltás közbeni csúcs %.1f dB", cs.name, db(worst));
    }

    // Ha a szűrőből nem készül példány, a jel konvolver nélkül megy tovább, és a kimeneti erősítés csak halkíthat
    const auto owner = makeChain();
    AetherChain& c = *owner;
    c.setSampleRate(sr);
    c.startWorker();
    c.setConvolverBuildFailForTest(true);
    c.submitIr(gainIr(0.1f, "hibas"));
    c.applyParamsRT(params(true, 20.0f));
    std::vector<float> l(kBlk, 0.05f), r(kBlk, 0.05f);
    c.process(l.data(), r.data(), kBlk);
    c.waitIdle();
    float last = 0.0f;
    for (int i = 0; i < 20; ++i) {
        std::fill(l.begin(), l.end(), 0.05f);
        std::fill(r.begin(), r.end(), 0.05f);
        c.process(l.data(), r.data(), kBlk);
        last = l[kBlk - 1];
    }
    CHECK(std::abs(last - 0.05f) < 1e-6f, "el nem készült szűrőnél a nyers jel szól, erősítés nélkül (%.4f)", last);
    CHECK(c.convolverBuildFailed(), "az el nem készült szűrő hibája látszik");

    // Érvénytelen szűrő (nincs mintavétele): a várakozás véges, a nyers jel jön, erősítés nélkül, és a hiba látszik
    const auto runUntil = [&](AetherChain& ch, const std::function<bool()>& done) {
        for (int i = 0; i < 4000 && !done(); ++i) { block(ch); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        for (int i = 0; i < 30; ++i) block(ch);
        return block(ch);
    };
    for (const bool hadFilter : { false, true }) {
        const auto o = makeChain();
        AetherChain& v = *o;
        v.setSampleRate(sr);
        v.startWorker();
        v.applyParamsRT(params(true, 20.0f));
        if (hadFilter) {
            v.submitIr(gainIr(0.1f, "halk"));
            CHECK(std::abs(runUntil(v, [&] { return v.convolverActive(); }) - 1.0) < 0.02, "érvénytelen szűrő előtt: a halk szűrő szól");
        }
        IrData bad = gainIr(10.0f, "hibas");
        bad.sampleRate = 0;
        v.submitIr(bad);
        const double after = runUntil(v, [&] { return v.convolverBuildFailed() && !v.convolverActive(); });
        CHECK(v.convolverBuildFailed() && std::abs(after - 1.0) < 0.02, "érvénytelen szűrő (%s): nem néma, a nyers jel szól erősítés nélkül (%.3f), a hiba látszik",
              hadFilter ? "előtte másik szólt" : "ez az első", after);
        v.submitIr(gainIr(0.05f, "jo"));
        const double good = runUntil(v, [&] { return v.convolverActive() && !v.convolverBuildFailed(); });
        CHECK(!v.convolverBuildFailed() && std::abs(good - 0.5) < 0.02, "utána a jó szűrő megszólal, a hiba megszűnik (%.3f)", good);
    }

    // Ha csak a már szóló szűrő újraépítése nem sikerül, a régi példány szól tovább: az állapot ilyenkor nem jelez hibát
    {
        const auto o = makeChain();
        AetherChain& v = *o;
        v.setSampleRate(sr);
        v.startWorker();
        v.applyParamsRT(params(true, 0.0f));
        v.submitIr(gainIr(0.5f, "jo"));
        runUntil(v, [&] { return v.convolverActive(); });
        constexpr size_t kBig = 960;   // tartósan más blokkméret: a háttérszál erre új példányt épít
        const auto bigBlocks = [&](int count) {
            double pk = 0.0;
            std::vector<float> a(kBig), b(kBig);
            for (int k = 0; k < count; ++k) {
                for (size_t i = 0; i < kBig; ++i) {
                    a[i] = b[i] = static_cast<float>(0.05 * std::sin(phase));
                    phase = std::fmod(phase + 2 * kPi * 1000.0 / sr, 2 * kPi);
                }
                v.process(a.data(), b.data(), kBig);
                pk = 0.0;
                for (float x : a) pk = std::max(pk, static_cast<double>(std::fabs(x)) / 0.05);
            }
            return pk;
        };
        // A blokkok, a háttérszál (sikertelen) építése, majd az eredmény átvétele a hangszálon
        const auto rebuild = [&] { bigBlocks(40); const bool idle = v.waitIdle(); return idle ? bigBlocks(20) : -1.0; };
        v.setConvolverBuildFailForTest(true);
        double level = rebuild();
        CHECK(v.convolverActive() && std::abs(level - 0.5) < 0.02 && !v.convolverBuildFailed(),
              "blokkméret-váltás, sikertelen újraépítés: a régi példány szól (%.3f), és nincs hibajelzés", level);
        ParamData narrow = params(true, 0.0f);
        narrow.convIrWidth = 50;
        v.applyParamsRT(narrow);
        level = rebuild();
        CHECK(v.convolverActive() && std::abs(level - 0.5) < 0.02 && !v.convolverBuildFailed(),
              "szélesség váltása, sikertelen újraépítés: a régi példány szól (%.3f), és nincs hibajelzés", level);
        v.applyParamsRT(params(false, 0.0f));
        rebuild();
        CHECK(!v.convolverActive() && !v.convolverBuildFailed(), "utána kikapcsolva sincs hibajelzés: a szűrőnek nincs baja");
        v.setConvolverBuildFailForTest(false);
        v.applyParamsRT(params(true, 0.0f));
        level = runUntil(v, [&] { return v.convolverActive(); });
        CHECK(!v.convolverBuildFailed() && std::abs(level - 0.5) < 0.02, "visszakapcsolva a szűrő megszólal (%.3f)", level);
        v.setConvolverBuildFailForTest(true);
        v.submitIr(gainIr(0.25f, "uj"));
        level = runUntil(v, [&] { return v.convolverBuildFailed() && !v.convolverActive(); });
        CHECK(v.convolverBuildFailed() && std::abs(level - 1.0) < 0.02, "az új szűrő sikertelen első építése viszont hiba (%.3f)", level);
    }

    // Kattanás: a legnagyobb lépés két minta között. A szinusz magától legfeljebb `slope`-ot lép
    {
        const double slope = 0.05 * 2 * kPi * 1000.0 / sr;
        const auto o = makeChain();
        AetherChain& v = *o;
        v.setSampleRate(sr);
        v.startWorker();
        float prev = 0.0f;
        double worst = 0.0, ph = 0.0;
        const auto blk = [&] {
            std::vector<float> a(kBlk), b(kBlk);
            for (size_t i = 0; i < kBlk; ++i) {
                a[i] = b[i] = static_cast<float>(0.05 * std::sin(ph));
                ph = std::fmod(ph + 2 * kPi * 997.0 / sr, 2 * kPi);
            }
            v.process(a.data(), b.data(), kBlk);
            for (float x : a) { worst = std::max(worst, std::fabs(static_cast<double>(x) - prev)); prev = x; }
        };
        const auto loop = [&](const std::function<bool()>& done) {
            for (int i = 0; i < 4000 && !done(); ++i) { blk(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
            for (int i = 0; i < 40; ++i) blk();
        };
        v.applyParamsRT(params(true, 0.0f));
        loop([] { return true; });
        worst = 0.0;
        // Az első szűrő megszólalásáig mérünk: a nyers jel csendbe úszik. (Az üres példány indulása külön kérdés: a
        // késleltetése után a jel közepén kezd; ez minden szűrőcserénél így volt eddig is.)
        v.submitIr(gainIr(0.7f, "elso"));
        double toSilence = 0.0;
        float quietest = 1.0f;
        for (int i = 0; i < 4000 && !v.convolverActive(); ++i) {
            toSilence = worst;
            blk();
            quietest = std::min(quietest, std::fabs(prev));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(v.convolverActive() && quietest < 1e-3f && toSilence < 1.3 * slope,
              "bekapcsolt, üres konvolver: az első szűrő betöltésekor a nyers jel kattanás nélkül úszik csendbe (legnagyobb lépés: a szinuszé %.2f-szorosa)", toSilence / slope);
        for (int i = 0; i < 40; ++i) blk();
        worst = 0.0;
        for (const float g : { -36.0f, 0.0f, -20.0f, 0.0f }) { v.applyParamsRT(params(true, g)); loop([] { return true; }); }
        CHECK(worst < 1.3 * slope, "erősítés váltása: nincs kattanás (%.2f)", worst / slope);
    }

    // Windows-plugin: a beállítást a hangszál olvassa, a szűrőt a háttérszál, amely egy hosszú építés alatt nem néz rá.
    // Ugyanaz a lépés (IrParamGate::poll), mint a pluginban; a háttérszál elakadását itt a `taken` késleltetése adja.
    std::printf("[10c] Windows-plugin: a beállítás megvárja a szűrőjét (IrParamGate)\n");
    struct Shared {
        ParamBlock paramBlock;
        std::atomic<uint32_t> irSeq{0}, taken{0};
    };
    const auto pluginSwitch = [&](bool irArrives, bool ordered) {
        const auto sh = std::make_unique<Shared>();
        const auto o = makeChain();
        AetherChain& v = *o;
        v.setSampleRate(sr);
        v.startWorker();
        IrParamGate gate;
        ParamData cur = params(true, 0.0f);
        uint32_t applied = 0;
        v.applyParamsRT(cur);
        v.submitIr(gainIr(0.7f, "mienk"));
        sh->irSeq = 2;
        sh->taken = 2;
        const auto step = [&] {
            if (ordered) gate.poll(sh->paramBlock, sh->irSeq, sh->taken, cur, applied, kBlk, sr, [&](const ParamData& d) { v.applyParamsRT(d); });
            else if (sh->paramBlock.currentSeq() != applied && sh->paramBlock.tryRead(cur, applied)) v.applyParamsRT(cur);
            return block(v);
        };
        for (int i = 0; i < 4000 && !v.convolverActive(); ++i) { step(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        for (int i = 0; i < 30; ++i) step();
        // A felhasználó halk szűrője a közös blokkban, utána a +20 dB-es beállítása; a háttérszál még nem vette át
        sh->irSeq = 4;
        sh->paramBlock.write(params(true, 20.0f));
        double pk = 0.0;
        const int blocks = irArrives ? 40 : static_cast<int>(3.5 * sr / kBlk);   // 0,4 s, illetve a határidőn túl
        for (int i = 0; i < blocks; ++i) pk = std::max(pk, step());
        const double waiting = pk;
        v.submitIr(gainIr(0.1f, "felhasznaloe"));
        sh->taken = 4;
        double level = 0.0;
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
        while (std::chrono::steady_clock::now() < end) { level = step(); pk = std::max(pk, level); std::this_thread::sleep_for(std::chrono::microseconds(500)); }
        return std::array<double, 4>{ waiting, pk, level, static_cast<double>(cur.convOutputGainDb) };
    };
    auto r1 = pluginSwitch(true, true);
    CHECK(r1[0] < 0.72 && r1[1] < 1.05 && std::abs(r1[2] - 1.0) < 0.02 && r1[3] == 20.0,
          "a szűrőre váró beállítás nem szól a régi szűrővel (várakozás közben %.2f, legfeljebb %.2f, utána %.2f)", r1[0], r1[1], r1[2]);
    r1 = pluginSwitch(false, true);
    CHECK(r1[0] < 0.72 && r1[1] < 1.05 && std::abs(r1[2] - 1.0) < 0.02 && r1[3] == 20.0,
          "ha a szűrő 3 mp-ig sem jön, a beállítás erősítés nélkül lép életbe, a szűrő után teljesen (%.2f, %.2f, %.2f)", r1[0], r1[1], r1[2]);
    r1 = pluginSwitch(true, false);
    CHECK(r1[0] > 5.0, "ellenpróba: a sorrendőr nélkül a régi szűrő +20 dB-lel szólna (%.2f)", r1[0]);

    using A = IrParamGate::Action;
    IrParamGate g1;
    CHECK(g1.update(true, 0, 0, 480, sr) == A::Full && g1.update(false, 2, 2, 480, sr) == A::None, "függő szűrő nélkül a beállítás azonnal él");
    CHECK(g1.update(true, 3, 2, 480, sr) == A::Hold && g1.update(true, 4, 2, 480, sr) == A::Hold && g1.update(true, 4, 4, 480, sr) == A::Full,
          "íródó, majd kész szűrőre is vár; az átvétel után él");
    int held = 0;
    while (held < 1000 && g1.update(true, 5, 4, 480, sr) == A::Hold) ++held;   // félbeszakadt írás
    CHECK(held == 300 && g1.reduced(), "félbeszakadt írásnál a várakozás 3 mp (%d blokk)", held);
    CHECK(g1.update(true, 5, 4, 480, sr) == A::Safe && g1.update(true, 8, 4, 480, sr) == A::Hold && g1.update(false, 8, 8, 480, sr) == A::Full && !g1.reduced(),
          "utána csökkentve azonnal; új szűrőnél újra vár; az átvételkor a teljes beállítás jön");
}

namespace k17test {

/** Lecsengő zaj: a két csatornán más, hogy a felcserélt csatorna is kiderüljön. */
static IrData noiseIr(size_t n, uint32_t sr) {
    IrData ir;
    ir.sampleRate = sr;
    ir.name = "zaj";
    std::mt19937 g(5);
    std::normal_distribution<float> u(0.0f, 0.05f);
    for (size_t i = 0; i < n; ++i) {
        const float e = std::exp(-6.0f * static_cast<float>(i) / static_cast<float>(n));
        ir.left.push_back(e * u(g));
        ir.right.push_back(e * u(g));
    }
    return ir;
}

/** 45 Hz-es, −12 dB-es, Q 4-es vágás impulzusválasza (RBJ harang): 45 és 98 Hz között kb. 10 dB a különbség. */
static IrData notchIr(double seconds, uint32_t sr) {
    IrData ir;
    ir.sampleRate = sr;
    ir.name = "45 Hz";
    const double w = 2 * kPi * 45.0 / sr, A = std::pow(10.0, -12.0 / 40.0), al = std::sin(w) / 8.0, a0 = 1 + al / A;
    const double b0 = (1 + al * A) / a0, b1 = -2 * std::cos(w) / a0, b2 = (1 - al * A) / a0, a2 = (1 - al / A) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (size_t i = 0; i < size_t(seconds * sr); ++i) {
        const double x = i == 0 ? 1.0 : 0.0, y = b0 * x + b1 * x1 + b2 * x2 - b1 * y1 - a2 * y2;
        x2 = x1; x1 = x;
        y2 = y1; y1 = y;
        ir.left.push_back(static_cast<float>(y));
    }
    ir.right = ir.left;
    return ir;
}

struct Rig {
    static constexpr size_t kBlk = 1024;   // kettőhatvány: a konvolver nem késleltet
    explicit Rig(const IrData& i, double sr) : ir(i), owner(makeChain()), c(*owner) {
        c.setSampleRate(sr);
        c.startWorker();
        c.submitIr(ir);
        set(true);
    }
    void set(bool on) {
        ParamData d = transparentParams();
        d.set(kFlagConvolver, on);
        d.convAutogain = 0;
        c.applyParamsRT(d);
    }
    void block() {
        std::vector<float> l(kBlk), r(kBlk);
        for (size_t i = 0; i < kBlk; ++i) {
            if (toneSr > 0.0) l[i] = r[i] = static_cast<float>(0.15 * (std::sin(tone45) + std::sin(tone98)));
            else { l[i] = u(g); r[i] = u(g); }
            tone45 = std::fmod(tone45 + 2 * kPi * 45.0 / std::max(1.0, toneSr), 2 * kPi);
            tone98 = std::fmod(tone98 + 2 * kPi * 98.0 / std::max(1.0, toneSr), 2 * kPi);
        }
        xL.insert(xL.end(), l.begin(), l.end());
        xR.insert(xR.end(), r.begin(), r.end());
        c.process(l.data(), r.data(), kBlk);
        yL.insert(yL.end(), l.begin(), l.end());
        yR.insert(yR.end(), r.begin(), r.end());
    }
    void clear() { xL.clear(); xR.clear(); yL.clear(); yR.clear(); }
    bool silent(size_t b) const {
        for (size_t i = b * kBlk; i < (b + 1) * kBlk; ++i)
            if (yL[i] != 0.0f || yR[i] != 0.0f) return false;
        return true;
    }
    size_t blocks() const { return yL.size() / kBlk; }
    /** Állapotra vár: blokkonként, amíg a kimenet meg nem szólal (legfeljebb 10 s); utána még `more` blokk. */
    bool untilSound(size_t more) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < until) {
            block();
            if (!silent(blocks() - 1)) {
                for (size_t i = 0; i < more; ++i) block();
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    }
    /** Megvárja a futó konvolvert, aztán üríti a láncot: a mérés tiszta állapotból indul. */
    bool start(size_t more) {
        for (int k = 0; k < 400 && !(c.convolverActive() && !c.convolverRebuilding()); ++k) {
            c.waitIdle();
            block();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        for (int i = 0; i < 4; ++i) block();
        c.requestFlush();
        clear();
        return untilSound(more);
    }
    /**
     * A clear() óta: néma blokkok, aztán a bemenet konvolúciója az `sr` rátára készült kernellel, a megszólalás
     * blokkjától (az első blokk beúszik, az kimarad). @return az eltérés szintje a jelhez képest (dB); nincs hang: 0.
     */
    double errorDb(uint32_t sr, size_t& first) const {
        const ee::ConvKernel k = ee::prepareConvKernel(ir.left, ir.right, ir.sampleRate, sr, 100, false);
        first = 0;
        while (first < blocks() && silent(first)) ++first;
        const size_t s = first * kBlk;
        double e = 0.0, p = 0.0;
        for (int ch = 0; ch < 2; ++ch) {
            const auto& x = ch ? xR : xL;
            const auto& y = ch ? yR : yL;
            const auto& h = ch ? k.right : k.left;
            for (size_t n = s + kBlk; n < y.size(); ++n) {
                double v = 0.0;
                const size_t m = std::min(h.size(), n - s + 1);
                for (size_t j = 0; j < m; ++j) v += double(h[j]) * x[n - j];
                e += (y[n] - v) * (y[n] - v);
                p += v * v;
            }
        }
        return p > 0.0 ? 10.0 * std::log10(e / p + 1e-20) : 0.0;
    }
    /** A 98 és a 45 Hz-es hang szintkülönbsége (dB) egy 100 ms-os Hann-ablakban, a `b`. blokktól. */
    double toneRatioDb(size_t b) const {
        const size_t n = static_cast<size_t>(0.1 * toneSr);
        const auto level = [&](double f) {
            std::complex<double> a(0, 0);
            for (size_t i = 0; i < n; ++i)
                a += yL[b * kBlk + i] * (0.5 - 0.5 * std::cos(2 * kPi * double(i) / double(n))) * std::polar(1.0, -2 * kPi * f * double(i) / toneSr);
            return std::abs(a);
        };
        return 20.0 * std::log10(level(98.0) / level(45.0));
    }
    const IrData ir;
    const std::unique_ptr<AetherChain> owner;
    AetherChain& c;
    double toneSr = 0.0;   // > 0: a bemenet zaj helyett 45 + 98 Hz, ezen a rátán
    double tone45 = 0.0, tone98 = 0.0;
    std::mt19937 g{ 9 };
    std::uniform_real_distribution<float> u{ -0.25f, 0.25f };
    std::vector<float> xL, xR, yL, yR;
};

} // namespace k17test

/**
 * K17: rátaváltáskor a konvolver futó példánya a régi rátára készült. Amíg a háttérszál az újat el nem készíti, csend
 * szól, utána az új rátára való kernel; a régi kernel egy mintát sem dolgozhat fel az új rátán. Ha az új példány nem
 * épül fel, vagy a konvolvert közben kikapcsolják, a csend feloldódik.
 */
static void testConvolverRateChange() {
    using k17test::Rig;
    std::printf("[10b] Konvolver: rátaváltáskor a régi rátára készült kernel nem szól\n");
    const IrData ir = k17test::noiseIr(2400, 48000);
    const auto change = [](Rig& t, double sr, bool stopped) {
        if (stopped) {             // leállított feldolgozás: setSampleRate + reset
            t.c.setSampleRate(sr);
            t.c.reset();
        } else {                   // a PipeWire visszahívásából
            t.c.prepareSampleRate(sr);
            t.c.setSampleRateRT(sr);
        }
    };
    for (const bool stopped : { false, true }) {
        const char* how = stopped ? "leállított láncon" : "a feldolgozó szálon";
        Rig t(ir, 44100.0);
        bool ok = t.start(12);
        size_t first = 0;
        const double e0 = t.errorDb(44100, first);
        CHECK(ok && e0 < -60.0, "44,1 kHz: a kimenet a konvolúció (eltérés %.1f dB)", e0);
        for (const uint32_t sr : { 96000u, 44100u }) {
            t.clear();
            change(t, sr, stopped);
            for (int i = 0; i < 3; ++i) t.block();   // a háttérszálra nem várva
            ok = t.untilSound(12);
            const double e = t.errorDb(sr, first);
            CHECK(ok && e < -60.0, "%s -> %u Hz: %zu néma blokk, utána az új rátára való kernel (eltérés %.1f dB)", how, sr, first, e);
        }
        // Oda-vissza egy blokkon belül: a háttérszál a köztes rátát lehet, hogy nem is látja
        t.clear();
        change(t, 96000.0, stopped);
        t.block();
        change(t, 44100.0, stopped);
        t.block();
        ok = t.untilSound(12);
        const double e = t.errorDb(44100, first);
        CHECK(ok && e < -60.0, "%s, 96 kHz-re és vissza: megszólal, helyes kernellel (eltérés %.1f dB)", how, e);
    }
    // Két hang szintaránya: a régi kernel 96 kHz-en a 45 Hz-es vágást 98 Hz-re tolná (kb. −8 dB, a helyes +10 dB)
    for (const double seconds : { 0.4, 1.5 }) {
        const IrData notch = k17test::notchIr(seconds, 44100);
        for (const bool stopped : { false, true }) {
            Rig t(notch, 44100.0);
            t.toneSr = 44100.0;
            bool ok = t.start(static_cast<size_t>(seconds * 44100.0 / Rig::kBlk) + 20);
            t.clear();
            change(t, 96000.0, stopped);
            t.toneSr = 96000.0;
            for (int i = 0; i < 12; ++i) t.block();   // a háttérszálra nem várva: a régi kernel itt szólna
            ok = t.untilSound(static_cast<size_t>(seconds * 96000.0 / Rig::kBlk) + 20) && ok;
            const size_t win = static_cast<size_t>(0.1 * 96000.0) / Rig::kBlk + 1;
            double low = 1e9, last = 0.0;
            size_t windows = 0;
            for (size_t b = 0; b + win <= t.blocks(); ++b) {
                bool sound = true;
                for (size_t k = 0; k < win; ++k) sound = sound && !t.silent(b + k);
                if (!sound) continue;
                last = t.toneRatioDb(b);
                low = std::min(low, last);
                ++windows;
            }
            CHECK(ok && windows > 10 && low > -3.0 && last > 8.0,
                  "%.1f s-os IR, %s -> 96 kHz: a 98 / 45 Hz-es arány egyetlen ablakban sem a régi kernelé (legkisebb %.1f dB, a végén %.1f dB)",
                  seconds, stopped ? "leállított láncon" : "a feldolgozó szálon", low, last);
        }
    }
    {
        Rig t(ir, 44100.0);
        bool ok = t.start(2);
        change(t, 96000.0, false);
        t.block();
        t.set(false);   // kikapcsolás, amíg a konvolver az új példányra vár
        t.clear();
        for (int i = 0; i < 8; ++i) t.block();
        const size_t from = 4 * Rig::kBlk;
        const bool dry = std::equal(t.yL.begin() + from, t.yL.end(), t.xL.begin() + from) &&
                         std::equal(t.yR.begin() + from, t.yR.end(), t.xR.begin() + from);
        CHECK(ok && dry, "kikapcsolás a várakozás közben: a jel bitre érintetlenül megy át");
        t.set(true);
        ok = t.start(12);
        size_t first = 0;
        const double e = t.errorDb(96000, first);
        CHECK(ok && e < -60.0, "visszakapcsolás: az új rátára való kernel szól (eltérés %.1f dB)", e);
    }
    {
        // Hibaág: az új példány nem épül fel, rátaváltás, illetve ürítés után
        for (const bool flush : { false, true }) {
            Rig t(ir, 44100.0);
            bool ok = t.start(2);
            t.c.setConvolverBuildFailForTest(true);
            if (flush) t.c.requestFlush();
            else change(t, 96000.0, false);
            t.clear();
            t.block();
            ok = t.untilSound(4) && ok && !t.c.convolverActive();
            const size_t from = t.yL.size() - 3 * Rig::kBlk;
            CHECK(ok && std::equal(t.yL.begin() + from, t.yL.end(), t.xL.begin() + from),
                  "%s után az új példány nem épül fel: a lánc nem marad néma, a jel konvolver nélkül megy tovább",
                  flush ? "ürítés" : "rátaváltás");
        }
    }
}
/** Konvolver futtatása egy jelen (A/B-vel vagy anélkül); a háttérszál a blokkok előtt betölti az IR-t. */
static std::vector<float> convRunAb(bool compare, const std::vector<float>& x, size_t block) {
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(48000.0);
    chain.startWorker();
    IrData ir;
    ir.sampleRate = 48000;
    ir.name = "teszt";
    ir.left.assign(64, 0.0f);
    ir.left[0] = 0.5f;   // tiszta, felezett másolat: a kimenet a bemenet 0,5-szerese, zita-késleltetéssel
    chain.submitIr(ir);
    ParamData d = transparentParams();
    d.set(kFlagConvolver, true);
    d.convAutogain = 0;
    d.convCompare = compare ? 1 : 0;
    chain.applyParamsRT(d);
    std::vector<float> warm(block, 0.0f), warm2(block, 0.0f);
    for (int i = 0; i < 4; ++i) chain.process(warm.data(), warm2.data(), block);
    chain.waitIdle();
    for (int i = 0; i < 4; ++i) chain.process(warm.data(), warm2.data(), block);
    std::vector<float> L = x, R = x;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, block);
    return L;
}

/** A legnagyobb korrelációjú eltolás: b[i + lag] ~ a[i] (a és b azonos hosszú, a futó része számít). */
static long bestLag(const std::vector<float>& a, const std::vector<float>& b, size_t from, long maxLag) {
    long best = 0;
    double bestC = -1e30;
    for (long k = 0; k <= maxLag; ++k) {
        double c = 0;
        for (size_t i = from; i + k < b.size(); ++i) c += static_cast<double>(a[i]) * b[i + k];
        if (c > bestC) { bestC = c; best = k; }
    }
    return best;
}

/** A/B összehasonlítás: az eredeti hangerőre kiegyenlített, és időben illeszkedik a feldolgozotthoz. */
static void testAbCompare() {
    std::printf("[11] A/B összehasonlítás: hangerő-kiegyenlítés és időbeli illeszkedés\n");
    const double sr = 48000.0;
    std::mt19937 rng(21);
    std::uniform_real_distribution<float> u(-0.5f, 0.5f);
    std::vector<float> x(48000);
    for (auto& v : x) v = u(rng);

    // Konvolver: a feldolgozott (wet) jel és az A/B-ben szóló eredeti (dry, szintre igazítva)
    const size_t block = 480;
    const std::vector<float> wet = convRunAb(false, x, block);
    const std::vector<float> ab = convRunAb(true, x, block);
    const size_t from = 24000;
    const long lag = bestLag(x, wet, from, 2000);
    CHECK(lag == static_cast<long>(ee::ZitaInstance::latencyFor(static_cast<uint32_t>(block))),
          "konvolver: a feldolgozott jel késleltetése %ld minta (a blokkméret %zu: %zu)", lag, block,
          ee::ZitaInstance::latencyFor(static_cast<uint32_t>(block)));
    const std::vector<float> wet384 = convRunAb(false, x, 384);
    const long lag384 = bestLag(x, wet384, from, 2000);
    CHECK(lag384 == static_cast<long>(ee::ZitaInstance::latencyFor(384)) && lag384 == 128,
          "konvolver: 384-es blokknál a késleltetés %ld minta (várt 128)", lag384);
    double num = 0, den = 0;
    for (size_t i = from; i < x.size(); ++i) { num += (ab[i] - wet[i]) * (ab[i] - wet[i]); den += wet[i] * wet[i]; }
    CHECK(num / den < 0.02, "konvolver A/B: az eredeti az átlagos hangerőn a feldolgozottal egyezik (eltérés %.1f dB)",
          10.0 * std::log10(num / den));

    // EQ (IIR, nincs késleltetés): a kimenet a bemenet skálázott másolata, a feldolgozott hangerőn
    ParamData d = bellParams(0);
    d.eqCompare = 1;
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(sr);
    chain.applyParamsRT(d);
    std::vector<float> L = x, R = x;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, block);
    double xy = 0, xx = 0;
    for (size_t i = from; i < x.size(); ++i) { xy += static_cast<double>(L[i]) * x[i]; xx += static_cast<double>(x[i]) * x[i]; }
    const double c = xy / xx;   // a legjobb skálázás a bemenetre
    double res = 0, tot = 0;
    for (size_t i = from; i < x.size(); ++i) { res += (L[i] - c * x[i]) * (L[i] - c * x[i]); tot += L[i] * L[i]; }
    CHECK(res / tot < 1e-4, "EQ A/B: a kimenet a bemenet %.3f-szorosa (maradék %.1e)", c, res / tot);

    // A feldolgozott EQ-szint (A/B nélkül) és az A/B-ben szóló szint egyezik
    ParamData d0 = bellParams(0);
    const auto chain0Owner = makeChain();
    AetherChain& chain0 = *chain0Owner;
    chain0.setSampleRate(sr);
    chain0.applyParamsRT(d0);
    std::vector<float> P = x, P2 = x;
    runBlocks([&](float* l, float* r, size_t m) { chain0.process(l, r, m); }, P, P2, block);
    double ep = 0, ea = 0;
    for (size_t i = from; i < x.size(); ++i) { ep += static_cast<double>(P[i]) * P[i]; ea += static_cast<double>(L[i]) * L[i]; }
    CHECK(std::abs(10.0 * std::log10(ea / ep)) < 0.3, "EQ A/B: az eredeti hangereje a feldolgozotthoz képest %.2f dB",
          10.0 * std::log10(ea / ep));

    // Bass Enhancer és Mono: A/B-ben a kimenet a bemenet skálázott másolata (késleltetés nélkül), a feldolgozott hangerején
    auto abRun = [&](uint32_t flag, bool compare) {
        ParamData p = transparentParams();
        p.set(flag, true);
        if (flag == kFlagBass) { p.bassAmountDb = 12.0f; p.bassCompare = compare ? 1 : 0; }
        else { p.monoAmount = 100.0f; p.monoFreqHz = 150.0f; p.monoCompare = compare ? 1 : 0; }
        const auto chOwner = makeChain();
        AetherChain& ch = *chOwner;
        ch.setSampleRate(sr);
        ch.applyParamsRT(p);
        std::vector<float> A = x, B(x.size());
        for (size_t i = 0; i < x.size(); ++i) B[i] = 0.3f * x[(i + 4800) % x.size()];   // a jobb csatorna más: van oldalsó jel
        runBlocks([&](float* l, float* r, size_t m) { ch.process(l, r, m); }, A, B, block);
        return A;
    };
    for (uint32_t flag : { static_cast<uint32_t>(kFlagBass), static_cast<uint32_t>(kFlagMono) }) {
        const char* name = flag == kFlagBass ? "Bass Enhancer" : "Mono";
        const std::vector<float> proc = abRun(flag, false), orig = abRun(flag, true);
        double sxy = 0, sxx = 0;
        for (size_t i = from; i < x.size(); ++i) { sxy += static_cast<double>(orig[i]) * x[i]; sxx += static_cast<double>(x[i]) * x[i]; }
        const double k = sxy / sxx;
        double r2 = 0, t2 = 0, e1 = 0, e2 = 0;
        for (size_t i = from; i < x.size(); ++i) {
            r2 += (orig[i] - k * x[i]) * (orig[i] - k * x[i]);
            t2 += static_cast<double>(orig[i]) * orig[i];
            e1 += static_cast<double>(proc[i]) * proc[i];
            e2 += static_cast<double>(orig[i]) * orig[i];
        }
        double dp = 0;   // a feldolgozott jel valóban eltér a bemenettől (különben a teszt semmit nem mérne)
        for (size_t i = from; i < x.size(); ++i) dp += (proc[i] - x[i]) * (proc[i] - x[i]);
        // A szintkiegyenlítés lassan követ (300 ms), ezért a Bass Enhancernél a skálázás nem teljesen állandó: a maradék
        // így is két nagyságrenddel kisebb, mint a feldolgozott jel eltérése a bemenettől
        CHECK(r2 / t2 < 1e-3 && dp / sxx > 100.0 * r2 / t2 && std::abs(10.0 * std::log10(e2 / e1)) < 0.3,
              "%s A/B: a kimenet a bemenet %.3f-szorosa (maradék %.1e; a feldolgozotté %.1e), hangerő-eltérés a feldolgozotthoz %.2f dB",
              name, k, r2 / t2, dp / sxx, 10.0 * std::log10(e2 / e1));
    }
}

/** EQ késleltetés lineáris fázisú módban: a jelentett érték a valódi (az impulzusválasz csúcsa), Decramp mellett is. */
static void testEqLatency() {
    std::printf("[15] EQ késleltetés (FIR / FFT, Decramp mellett is) és az A/B időbeli illeszkedése\n");
    const uint32_t sr = 48000;
    const int32_t apo = static_cast<int32_t>(EqFilterMode::ApoDr);
    const char* decName[4] = { "Off", "x2", "x3", "x4" };
    auto peakOf = [&](const ParamData& d, size_t& lat) {
        ee::Equalizer eq;
        eq.setSampleRate(sr);
        eq.update(d);
        std::vector<float> z(480, 0.0f), z2(480, 0.0f);
        for (int i = 0; i < 100; ++i) eq.process(z.data(), z2.data(), 480);
        lat = eq.latency();
        const size_t n = 1u << 14;
        std::vector<float> L(n, 0.0f), R(n, 0.0f);
        L[0] = R[0] = 1.0f;
        runBlocks([&](float* l, float* r, size_t m) { eq.process(l, r, m); }, L, R, 480);
        size_t p = 0;
        for (size_t i = 1; i < n; ++i) if (std::abs(L[i]) > std::abs(L[p])) p = i;
        return p;
    };
    for (int dc = 0; dc < 4; ++dc) {
        size_t lat = 0;
        const size_t p = peakOf(bellParams(apo, 1, dc), lat);
        CHECK(lat == p, "FIR, Decramp %s: jelentett késleltetés %zu minta, az impulzusválasz csúcsa %zu", decName[dc], lat, p);
    }
    size_t latFft = 0;
    const size_t pFft = peakOf(bellParams(apo, 2, 0), latFft);
    CHECK(latFft == pFft, "FFT: jelentett késleltetés %zu minta, az impulzusválasz csúcsa %zu", latFft, pFft);

    // FIR + Decramp x4: az A/B-ben szóló eredeti jel ugyanannyit késik, mint a feldolgozott (nincs időugrás váltáskor)
    std::mt19937 rng(15);
    std::uniform_real_distribution<float> u(-0.5f, 0.5f);
    std::vector<float> x(2 * sr);
    for (auto& v : x) v = u(rng);
    auto run = [&](bool compare) {
        ParamData d = bellParams(apo, 1, 3);
        d.eqCompare = compare ? 1 : 0;
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.applyParamsRT(d);
        std::vector<float> L = x, R = x;
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
        return L;
    };
    const std::vector<float> proc = run(false), orig = run(true);
    const long ahead = bestLag(orig, proc, sr, 3000), behind = bestLag(proc, orig, sr, 3000);
    CHECK(ahead == 0 && behind == 0, "FIR x4 A/B: az eredeti és a feldolgozott jel között %ld / %ld minta eltolás (várt 0)",
          ahead, behind);
}

/** Egy próbafrekvencia amplitúdója 4 tagú Blackman–Harris ablakkal (Goertzel; a mélyfelbontás-mérés módszere). */
static double bhToneAmp(const std::vector<float>& y, size_t from, size_t len, double f, double fs) {
    double sw = 0;
    std::complex<double> acc(0, 0), ph(1, 0);
    const std::complex<double> rot = std::polar(1.0, -2 * kPi * f / fs);
    for (size_t i = 0; i < len; ++i) {
        const double t = 2 * kPi * double(i) / double(len - 1);
        const double w = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t);
        sw += w;
        acc += w * double(y[from + i]) * ph;
        ph *= rot;
        if ((i & 4095) == 4095) ph /= std::abs(ph);
    }
    return 2.0 * std::abs(acc) / sw;
}

/**
 * Az EQ FIR/FFT/SPM kernelének rangja a mintavétel szerint: a késleltetés ms-ben és a mély sávok pontossága minden
 * rátán a 48 kHz-es; a rangcsere előkészítéssel (prepare) valós időben foglalás nélkül megy, nélküle a régi rang marad.
 */
static void testEqRateRank() {
    std::printf("[15b] EQ: mintavételfüggő FIR-rang (késleltetés, mélyfelbontás, A/B, valós idejű csere)\n");
    const int32_t apo = static_cast<int32_t>(EqFilterMode::ApoDr);

    // Rangválasztás a határokon
    CHECK(ee::Equalizer::firRankFor(44100) == 12 && ee::Equalizer::firRankFor(88199) == 12 &&
              ee::Equalizer::firRankFor(88200) == 13 && ee::Equalizer::firRankFor(176399) == 13 &&
              ee::Equalizer::firRankFor(176400) == 14 && ee::Equalizer::firRankFor(352799) == 14 &&
              ee::Equalizer::firRankFor(352800) == 15 && ee::Equalizer::firRankFor(384000) == 15,
          "rangválasztás: < 88,2k: 12, < 176,4k: 13, < 352,8k: 14, fölötte 15");

    // 1. Rang és késleltetés rátánként (a valódi ee::Equalizer, prepare + setSampleRate)
    struct RateLat { uint32_t sr; size_t firFft, spm; };
    const RateLat rl[] = { { 44100, 6144, 4096 }, { 48000, 6144, 4096 }, { 96000, 12288, 8192 },
                           { 192000, 24576, 16384 }, { 384000, 49152, 32768 } };
    for (const RateLat& r : rl) {
        size_t lat[4] = {}, rank[4] = {};
        for (int mode = 1; mode <= 3; ++mode) {
            ee::Equalizer eq;
            eq.prepare(r.sr);
            eq.setSampleRate(r.sr);
            eq.update(bellParams(apo, mode, 0));
            std::vector<float> l(1024, 0.0f), rr(1024, 0.0f);
            eq.process(l.data(), rr.data(), l.size());
            lat[mode] = eq.latency();
            rank[mode] = eq.firRank();
        }
        CHECK(lat[1] == r.firFft && lat[2] == r.firFft && lat[3] == r.spm &&
                  rank[1] == ee::Equalizer::firRankFor(r.sr) && rank[3] == ee::Equalizer::firRankFor(r.sr),
              "%u Hz: rang %zu, késleltetés FIR %zu / FFT %zu / SPM %zu minta (várt %zu / %zu / %zu; %.1f ms)", r.sr,
              rank[1], lat[1], lat[2], lat[3], r.firFft, r.firFft, r.spm, 1000.0 * double(lat[1]) / r.sr);
    }
    // Ugyanez a lánc útján (AetherChain::setSampleRate = előkészítés + váltás), FIR módban
    for (const RateLat& r : rl) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(r.sr);
        chain.applyParamsRT(bellParams(apo, 1, 0));
        std::vector<float> l(4096, 0.0f), rr(4096, 0.0f);
        for (int i = 0; i < 4; ++i) chain.process(l.data(), rr.data(), l.size());
        CHECK(chain.eqLatencySamples() == r.firFft, "lánc, %u Hz, FIR: EQ-késleltetés %zu minta (várt %zu)", r.sr,
              chain.eqLatencySamples(), r.firFft);
    }

    // 2. Rátafüggetlenség: harang 60 Hz Q2 +6 dB (APO DR), a 63 Hz-es hiba (mért erősítés - IIR görbe)
    //    96/192/384 kHz-en legfeljebb 0,3 dB-re a 48 kHz-estől. 18 hangos jel (10 .. 1000 Hz, rögzített fázisok,
    //    hangonként 0,02), 1024-es blokkok, 2,5 s beállás után 4 s mérés.
    {
        static const double probes[] = { 10, 12.5, 16, 20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 1000 };
        constexpr double kAmp = 0.02;
        ParamData base = transparentParams();
        base.set(kFlagEq, true);
        base.numBands = 1;
        base.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
        base.bands[0].mode = apo;
        base.bands[0].freq = 60.0f;
        base.bands[0].gainDb = 6.0f;
        base.bands[0].q = 2.0f;
        const uint32_t rates[] = { 48000, 96000, 192000, 384000 };
        const char* modeNames[] = { "IIR", "FIR", "FFT", "SPM" };
        double err[4][4] = {};   // [ráta][mód]
        for (size_t ri = 0; ri < 4; ++ri) {
            const uint32_t fs = rates[ri];
            const size_t skip = size_t(2.5 * fs), len = size_t(4.0 * fs), total = skip + len;
            std::vector<float> x(total);
            std::mt19937 rng(1234);
            std::uniform_real_distribution<double> u(0, 2 * kPi);
            double phs[std::size(probes)];
            for (auto& p : phs) p = u(rng);
            for (size_t i = 0; i < total; ++i) {
                double v = 0;
                for (size_t k = 0; k < std::size(probes); ++k) v += kAmp * std::sin(2 * kPi * probes[k] * double(i) / fs + phs[k]);
                x[i] = float(v);
            }
            for (int mode = 1; mode <= 3; ++mode) {
                ParamData d = base;
                d.eqMode = mode;
                float f63 = 63.0f, mag = 0, ph = 0;
                ee::Equalizer::response(d, fs, &f63, 1, &mag, &ph);
                ee::Equalizer eq;
                eq.prepare(fs);
                eq.setSampleRate(fs);
                eq.update(d);
                std::vector<float> L = x, R = x;
                {
                    ee::DspScope scope;
                    for (size_t off = 0; off < total; off += 1024) eq.process(L.data() + off, R.data() + off, std::min<size_t>(1024, total - off));
                }
                const double amp = bhToneAmp(L, skip, len, 63.0, fs);
                err[ri][mode] = 20 * std::log10(std::max(amp, 1e-9) / kAmp) - mag;
            }
        }
        for (int mode = 1; mode <= 3; ++mode) {
            double worst = 0;
            for (size_t ri = 1; ri < 4; ++ri) worst = std::max(worst, std::abs(err[ri][mode] - err[0][mode]));
            CHECK(worst <= 0.3, "%s, harang 60 Hz Q2 +6 dB, hiba 63 Hz-en: 48k %+.2f / 96k %+.2f / 192k %+.2f / 384k %+.2f dB "
                                "(legnagyobb eltérés a 48 kHz-estől %.2f dB, határ 0,3)",
                  modeNames[mode], err[0][mode], err[1][mode], err[2][mode], err[3][mode], worst);
        }
    }

    // 3. A/B 384 kHz-en FIR módban: 0 dB-es sávnál a feldolgozott ág a bemenet késleltetett másolata, az A/B-ben
    //    szóló eredeti ugyanannyit késik (a 49 152 mintás késleltetés + blokk elfér a gyűrűben)
    {
        const uint32_t fs = 384000;
        std::mt19937 rng(384);
        std::uniform_real_distribution<float> u(-0.5f, 0.5f);
        std::vector<float> x(fs);
        for (auto& v : x) v = u(rng);
        auto run = [&](bool compare) {
            ParamData d = bellParams(apo, 1, 0);
            d.bands[0].gainDb = 0.0f;
            d.eqCompare = compare ? 1 : 0;
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(fs);
            chain.applyParamsRT(d);
            std::vector<float> L = x, R = x;
            runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 8192);
            return L;
        };
        const std::vector<float> proc = run(false), orig = run(true);
        const size_t from = fs / 2;
        const long ahead = bestLag(orig, proc, from, 1000), behind = bestLag(proc, orig, from, 1000);
        double num = 0, den = 0;
        for (size_t i = from; i < x.size(); ++i) {
            num += double(orig[i] - proc[i]) * double(orig[i] - proc[i]);
            den += double(proc[i]) * double(proc[i]);
        }
        CHECK(ahead == 0 && behind == 0 && den > 0 && num / den < 1e-3,
              "FIR 384 kHz A/B (0 dB-es sáv): eltolás %ld / %ld minta (várt 0), a két ág különbsége %.1f dB", ahead, behind,
              10.0 * std::log10(std::max(num, 1e-30) / std::max(den, 1e-30)));
    }

    // 4. Valós idejű váltás: előkészítés nélkül a régi rang marad (és fut tovább), prepareSampleRate után átvált
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;   // 48 kHz
        chain.applyParamsRT(bellParams(apo, 1, 0));
        std::vector<float> l(4096, 0.01f), r(4096, 0.01f);
        for (int i = 0; i < 4; ++i) chain.process(l.data(), r.data(), l.size());
        chain.setSampleRateRT(192000.0);
        for (int i = 0; i < 4; ++i) { std::fill(l.begin(), l.end(), 0.01f); std::fill(r.begin(), r.end(), 0.01f); chain.process(l.data(), r.data(), l.size()); }
        bool finite = true;
        for (float v : l) finite = finite && std::isfinite(v);
        const size_t rankNo = chain.eqFirRank(), latNo = chain.eqLatencySamples();
        chain.prepareSampleRate(192000.0);
        chain.setSampleRateRT(192000.0);
        for (int i = 0; i < 4; ++i) chain.process(l.data(), r.data(), l.size());
        CHECK(rankNo == 12 && latNo == 6144 && finite && chain.eqFirRank() == 14 && chain.eqLatencySamples() == 24576,
              "setSampleRateRT(192k) előkészítés nélkül: rang %zu, késleltetés %zu (a régi: 12 / 6144), a kimenet véges; "
              "prepareSampleRate után: rang %zu, késleltetés %zu (várt 14 / 24576)",
              rankNo, latNo, chain.eqFirRank(), chain.eqLatencySamples());
    }
    // A csere minden szűrőbeállítást átvisz: update() nélkül is a +6 dB-es harang szól az új rangon
    {
        const ParamData d = bellParams(apo, 1, 0);   // 1 kHz +6 dB, FIR
        ee::Equalizer eq;
        eq.setSampleRate(48000);
        eq.update(d);
        std::vector<float> z(1024, 0.0f), z2(1024, 0.0f);
        eq.process(z.data(), z2.data(), z.size());
        eq.prepare(96000);
        eq.setSampleRate(96000);   // update nélkül
        const double fs = 96000.0;
        std::vector<float> L = sine(1000.0, 0.1, 2 * 96000, fs), R = L;
        runBlocks([&](float* a, float* b, size_t m) { eq.process(a, b, m); }, L, R, 1024);
        const double g = 20 * std::log10(toneAmp(L, 96000, 1000.0, fs) / 0.1);
        CHECK(eq.firRank() == 13 && std::abs(g - 6.0) < 0.25 && eq.latency() == 12288,
              "csere update() nélkül (48k -> 96k): rang %zu, 1 kHz-es harang %.2f dB (várt +6), késleltetés %zu", eq.firRank(),
              g, eq.latency());
    }
}

/** Rövid távú (3 s-os) EBU R128 hangosság a jel végén: a libebur128 referencia-mérése. */
static double shortTermLufs(const std::vector<float>& L, const std::vector<float>& R, size_t from, double sr) {
    ebur128_state* st = ebur128_init(2, static_cast<unsigned long>(sr), EBUR128_MODE_S);
    const size_t frames = L.size() - from;
    std::vector<float> il(2 * frames);
    for (size_t i = 0; i < frames; ++i) { il[2 * i] = L[from + i]; il[2 * i + 1] = R[from + i]; }
    ebur128_add_frames_float(st, il.data(), frames);
    double out = 0.0;
    ebur128_loudness_shortterm(st, &out);
    ebur128_destroy(&st);
    return out;
}

/** Az Autogain-lánc futtatása; a gain nyomvonala blokkonként (480 minta). */
static void runAutogain(const std::vector<float>& in, double target, double maxDb, std::vector<float>& L,
                        std::vector<float>& R, std::vector<double>* trace) {
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(48000.0);
    ParamData d = transparentParams();
    d.set(kFlagAutogain, true);
    d.agcTargetLufs = static_cast<float>(target);
    d.agcMaxGainDb = static_cast<float>(maxDb);
    chain.applyParamsRT(d);
    L = in;
    R = in;
    for (size_t off = 0; off < L.size(); off += 480) {
        const size_t m = std::min<size_t>(480, L.size() - off);
        chain.process(L.data() + off, R.data() + off, m);
        if (trace) trace->push_back(chain.autogainDb());
    }
}

static void testAutogain() {
    std::printf("[14] Autogain (EBU R128 rövid távú hangosság, libebur128)\n");
    const double sr = 48000.0;
    // Referencia: 1 kHz-es szinusz, A = 0,1 (−20 dBFS), mindkét csatornán. BS.1770 szerint
    // L = −0,691 + 10·log10(2 · A²/2 · |H_K(1 kHz)|²), ahol H_K a K-súlyozás (két biquad, 48 kHz-es együtthatók).
    const std::complex<double> zi = std::polar(1.0, -2.0 * kPi * 1000.0 / 48000.0);   // z⁻¹ az 1 kHz-en
    auto biquad = [&](double b0, double b1, double b2, double a1, double a2) {
        return (b0 + b1 * zi + b2 * zi * zi) / (1.0 + a1 * zi + a2 * zi * zi);
    };
    const std::complex<double> kGain = biquad(1.53512485958697, -2.69169618940638, 1.19839281085285,
                                              -1.69065929318241, 0.73248077421585)     // 1. szakasz: magasárkád
                                     * biquad(1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621);   // 2. szakasz: RLB
    const double kDb = 20.0 * std::log10(std::abs(kGain));
    const double refLufs = -0.691 + 20.0 * std::log10(0.1) + kDb;
    const size_t n = static_cast<size_t>(12.0 * sr);
    const std::vector<float> tone = sine(1000.0, 0.1, n, sr);
    const double inLufs = shortTermLufs(tone, tone, n - static_cast<size_t>(3.0 * sr), sr);
    CHECK(std::abs(inLufs - refLufs) < 0.05, "libebur128 referencia: %.2f LUFS (BS.1770 számítás: %.2f LUFS, K-súlyozás 1 kHz-en %+.2f dB)",
          inLufs, refLufs, kDb);

    // Célra igazítás: a gain a cél és a bemenet különbsége, a kimenet hangossága a célszinten (−18 LUFS) áll.
    std::vector<float> L, R;
    std::vector<double> trace;
    runAutogain(tone, -18.0, 6.0, L, R, &trace);
    const double outLufs = shortTermLufs(L, R, n - static_cast<size_t>(3.0 * sr), sr);
    const double expGain = -18.0 - refLufs;
    CHECK(std::abs(outLufs + 18.0) < 0.2 && std::abs(trace.back() - expGain) < 0.1,
          "célszint: kimenet %.2f LUFS (cél −18), gain %.2f dB (várt %+.2f dB)", outLufs, trace.back(), expGain);

    // Halk jel (−40 dBFS): a gain a +6 dB-es határig nő, legfeljebb 1 dB/s sebességgel
    const std::vector<float> quiet = sine(1000.0, 0.01, n, sr);
    runAutogain(quiet, -18.0, 6.0, L, R, &trace);
    const double at5 = trace[499];   // t = 5,0 s (a mérés 3 s után indul, így kb. +2 dB)
    CHECK(std::abs(trace.back() - 6.0) < 0.05 && std::abs(at5 - 2.0) < 0.3,
          "halk jel: gain 5 s-nál %.2f dB (várt kb. +2), a végén %.2f dB (a határ +6 dB)", at5, trace.back());

    // Csend: amint a 3 s-os ablak teljesen néma, a gain megáll
    std::vector<float> gap = sine(1000.0, 0.1, static_cast<size_t>(5.0 * sr), sr);
    gap.resize(n, 0.0f);
    runAutogain(gap, -18.0, 6.0, L, R, &trace);
    const double at8 = trace[799], at10 = trace[999];
    CHECK(std::abs(at10 - at8) < 0.01, "csend után a gain nem változik (8 s: %.3f dB, 10 s: %.3f dB)", at8, at10);

    // A bekapcsolás utáni első 3 s-ban (mérés nélkül) a jel bit-pontosan átmegy
    std::vector<float> early;
    runAutogain(tone, -18.0, 6.0, early, R, nullptr);
    bool exact = true;
    for (size_t i = 2400; i < 2 * 48000 && exact; ++i) exact = early[i] == tone[i];
    CHECK(exact, "bekapcsolás után az első 2 s bit-pontosan átmegy (a mérés még nem indult)");

    ParamData bad = transparentParams();
    bad.agcTargetLufs = -50.0f;
    bad.agcMaxGainDb = 40.0f;
    sanitizeParams(bad);
    CHECK(bad.agcTargetLufs == -30.0f && bad.agcMaxGainDb == 12.0f, "érvénytelen célszint és határ a tartományba szorítva");

    // A v9 paraméterfájl (Autogain nélkül) betöltése: a modul kikapcsolva, az alapértékek érvényesek
    ParamData old9 = transparentParams();
    old9.agcTargetLufs = -23.0f;   // a v9-ben nincs mező: ez nem kerülhet a fájlba
    std::vector<char> bytes(sizeof(ParamData));
    std::memcpy(bytes.data(), &old9, sizeof(ParamData));
    ParamData loaded{};
    const bool ok = loadParamBytes(bytes.data(), kParamSizeV9, 9, static_cast<uint32_t>(kParamSizeV9), loaded);
    CHECK(ok && !loaded.has(kFlagAutogain) && loaded.agcTargetLufs == -18.0f && loaded.agcMaxGainDb == 6.0f,
          "v9 paraméterfájl betöltése: Autogain ki, célszint −18 LUFS, határ 6 dB");

    // A v10 paraméterfájl (a mono határfrekvencia és a Bass / Mono A/B nélkül): 100 Hz (mint addig), A/B ki
    ParamData old10 = transparentParams();
    old10.agcTargetLufs = -23.0f;   // ez már a v10 része
    old10.monoFreqHz = 200.0f;      // ez nem: a v10-ben nincs ilyen mező
    old10.bassCompare = 1;
    std::memcpy(bytes.data(), &old10, sizeof(ParamData));
    ParamData loaded10{};
    const bool ok10 = loadParamBytes(bytes.data(), kParamSizeV10, 10, static_cast<uint32_t>(kParamSizeV10), loaded10);
    CHECK(ok10 && loaded10.agcTargetLufs == -23.0f && loaded10.monoFreqHz == 100.0f && loaded10.bassCompare == 0 &&
          loaded10.monoCompare == 0, "v10 paraméterfájl betöltése: célszint megmarad, mono határ 100 Hz, Bass / Mono A/B ki");
}

namespace k18test {

static ParamData eqBands(int32_t mode, std::initializer_list<std::array<float, 3>> bands, int32_t filterMode) {
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.eqMode = mode;
    d.numBands = 0;
    for (const auto& b : bands) {
        auto& t = d.bands[d.numBands++];
        t.type = static_cast<int32_t>(EqBandType::Bell);
        t.mode = filterMode;
        t.freq = b[0];
        t.q = b[1];
        t.gainDb = b[2];
    }
    return d;
}

static const double kTones[] = { 20.3, 24.7, 29.6, 33.0, 37.7, 40.0, 43.1, 47.9, 55.3, 63.0, 71.9, 87.4, 102.6, 131.0, 187.0, 1000.0 };
static constexpr size_t kN = std::size(kTones);

/** A kTones hangok összege, hangonként `amp`. */
static std::vector<float> tones(size_t n, double sr, double amp) {
    std::vector<double> v(n, 0.0);
    for (size_t k = 0; k < kN; ++k) {
        const std::complex<double> w = std::polar(1.0, 2 * kPi * kTones[k] / sr);
        std::complex<double> z = std::polar(amp, 1.7 * double(k * k));
        for (size_t i = 0; i < n; ++i) { v[i] += z.imag(); z *= w; }
    }
    return { v.begin(), v.end() };
}

/** Egy hang komplex amplitúdója a [from, vége) szakaszon, Blackman–Harris-ablakkal (a közeli hangok nem szólnak át). */
static std::complex<double> phasor(const std::vector<float>& x, size_t from, double f, double sr) {
    const size_t n = x.size() - from;
    const std::complex<double> w = std::polar(1.0, -2 * kPi * f / sr), u = std::polar(1.0, 2 * kPi / double(n));
    std::complex<double> z(1, 0), a(1, 0), acc(0, 0);
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double c = a.real(), c2 = 2 * c * c - 1, c3 = c * (2 * c2 - 1);
        const double b = 0.35875 - 0.48829 * c + 0.14128 * c2 - 0.01168 * c3;
        acc += b * x[from + i] * z;
        sum += b;
        z *= w;
        a *= u;
    }
    return 2.0 * acc / sum;
}

static double amplitude(const std::vector<float>& x, size_t from, double f, double sr) { return std::abs(phasor(x, from, f, sr)); }

struct Case { const char* name; ParamData d; };

} // namespace k18test

/**
 * K18: ami lineáris fázisú módban ténylegesen szól, az ±0,5 dB-en belül a megjelenített görbe (ee::Equalizer::response),
 * és a sávok névleges görbéje is, 20 Hz-től, minden rátán. A késleltetés nem változik.
 */
static void testEqLinearPhaseLowBands() {
    using namespace k18test;
    std::printf("[15c] EQ, lineáris fázis: mért átvitel = görbe a mély, keskeny sávoknál is\n");
    const char* modeNames[] = { "IIR", "FIR", "FFT", "SPM" };
    const int32_t bt = 0, apo = static_cast<int32_t>(EqFilterMode::ApoDr);
    for (const uint32_t sr : { 44100u, 48000u, 96000u, 192000u, 384000u }) {
        const size_t skip = size_t(2.0 * sr), len = size_t(4.0 * sr);
        const std::vector<float> x = tones(skip + len, sr, 0.02);
        for (int32_t mode = 1; mode <= 3; ++mode) {
            ParamData shelf = eqBands(mode, { { 90.0f, 1.5f, -9.0f } }, apo);
            shelf.bands[0].type = static_cast<int32_t>(EqBandType::LoShelf);
            const Case cases[] = {
                { "90 Hz-es mély polc -9 dB", shelf },
                { "40 Hz Q10 -9 dB", eqBands(mode, { { 40.0f, 10.0f, -9.0f } }, apo) },
                { "30 Hz Q4,36 +6 dB", eqBands(mode, { { 30.0f, 4.36f, 6.0f } }, bt) },
                { "5 sávos szobakorrekció", eqBands(mode, { { 31.5f, 6.0f, -8.0f }, { 44.0f, 5.0f, 4.0f }, { 62.0f, 8.0f, -10.0f },
                                                            { 98.0f, 4.0f, -5.0f }, { 180.0f, 3.0f, -4.0f } }, apo) },
            };
            for (const Case& c : cases) {
                ee::Equalizer eq;
                eq.prepare(sr);
                eq.setSampleRate(sr);
                eq.update(c.d);
                std::vector<float> L = x, R = x;
                runBlocks([&](float* l, float* r, size_t m) { eq.process(l, r, m); }, L, R, 1024);
                float f[kN], shown[kN], ideal[kN], ph[kN];
                for (size_t k = 0; k < kN; ++k) f[k] = static_cast<float>(kTones[k]);
                ee::Equalizer::response(c.d, sr, f, kN, shown, ph);
                ParamData iir = c.d;
                iir.eqMode = 0;
                ee::Equalizer::response(iir, sr, f, kN, ideal, ph);
                double toShown = 0.0, toIdeal = 0.0, atShown = 0.0, atIdeal = 0.0;
                for (size_t k = 0; k < kN; ++k) {
                    const double g = 20 * std::log10(std::max(amplitude(L, skip, kTones[k], sr), amplitude(R, skip, kTones[k], sr)) / 0.02);
                    if (std::abs(g - shown[k]) > toShown) { toShown = std::abs(g - shown[k]); atShown = kTones[k]; }
                    if (std::abs(g - ideal[k]) > toIdeal) { toIdeal = std::abs(g - ideal[k]); atIdeal = kTones[k]; }
                }
                CHECK(toShown < 0.5, "%u Hz, %s, %s: mért - megjelenített görbe legfeljebb %.2f dB (%.1f Hz)", sr, modeNames[mode],
                      c.name, toShown, atShown);
                CHECK(toIdeal < 0.5, "%u Hz, %s, %s: mért - névleges görbe legfeljebb %.2f dB (%.1f Hz)", sr, modeNames[mode],
                      c.name, toIdeal, atIdeal);
                const size_t n = size_t{1} << ee::Equalizer::firRankFor(sr), want = mode == 3 ? n : n + n / 2;
                CHECK(eq.latency() == want, "%u Hz, %s, %s: a késleltetés a kernelé, %zu minta (várt %zu)", sr, modeNames[mode],
                      c.name, eq.latency(), want);
            }
        }
    }
}

/**
 * K18 B: az SPM mély, keskeny sávoknál sem kelt melléktónust. Egyetlen szinusz megy a láncon át; ami a kimeneten a hangon
 * felül marad, az legfeljebb −60 dBc, a hosszabb (a lejátszóban választható) szűrőkkel is.
 */
static void testEqSpmSideTones() {
    using namespace k18test;
    std::printf("[15e] EQ, SPM: nincs melléktónus a mély, keskeny sávoknál\n");
    const int32_t apo = static_cast<int32_t>(EqFilterMode::ApoDr);
    const Case cases[] = {
        { "40 Hz Q10 -9 dB", eqBands(3, { { 40.0f, 10.0f, -9.0f } }, apo) },
        { "40 Hz Q2 -9 dB", eqBands(3, { { 40.0f, 2.0f, -9.0f } }, apo) },
        { "5 sávos szobakorrekció", eqBands(3, { { 32.0f, 6.0f, -8.0f }, { 47.0f, 8.0f, -6.0f }, { 55.0f, 2.0f, 3.0f },
                                                 { 71.0f, 5.0f, -9.0f }, { 95.0f, 3.0f, -4.0f } }, apo) },
    };
    for (const auto& [sr, rank] : { std::pair<uint32_t, int>{ 44100, 0 }, { 48000, 0 }, { 48000, 13 }, { 48000, 14 }, { 48000, 16 }, { 192000, 0 } }) {
        for (const Case& c : cases) {
            double worst = -400.0, at = 0.0;
            size_t n = 0;
            for (const double f : { 40.0, 60.0 }) {
                const auto owner = makeChain();
                AetherChain& chain = *owner;
                chain.setSampleRate(sr);
                if (rank) chain.setPlayerEqRank(rank);
                chain.applyParamsRT(c.d);
                std::vector<float> warmL(size_t{4} << 16, 0.0f), warmR = warmL;   // a kért hosszú szűrő átvétele
                runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, warmL, warmR, 1024);
                n = size_t{1} << chain.eqFirRank();
                const size_t from = 3 * n + 2 * sr;   // 1 s mérés: mindkét hangnak egész számú periódusa
                std::vector<float> L(from + sr), R;
                for (size_t i = 0; i < L.size(); ++i) L[i] = float(0.1 * std::sin(2 * kPi * std::fmod(f * double(i) / sr, 1.0)));
                R = L;
                runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 1024);
                double a = 0.0, b = 0.0, rest = 0.0;
                for (size_t i = from; i < L.size(); ++i) {
                    const double p = 2 * kPi * std::fmod(f * double(i) / sr, 1.0);
                    a += 2.0 * L[i] * std::sin(p) / sr;
                    b += 2.0 * L[i] * std::cos(p) / sr;
                }
                for (size_t i = from; i < L.size(); ++i) {
                    const double p = 2 * kPi * std::fmod(f * double(i) / sr, 1.0), e = L[i] - a * std::sin(p) - b * std::cos(p);
                    rest += 2.0 * e * e / sr;
                }
                const double dbc = 10.0 * std::log10(rest / (a * a + b * b) + 1e-30);
                if (dbc > worst) { worst = dbc; at = f; }
            }
            CHECK(worst < -60.0, "%u Hz, %zu-es szűrő, %s: a hangon kívül legfeljebb %.1f dBc (%.0f Hz-es hangnál)", sr, n, c.name, worst, at);
        }
    }
}

/**
 * K18 B: egy mély sáv állítása lejátszás közben, háttérszállal. A sáv a kernel és a kernel előtti IIR rész között vált;
 * a váltás kattanásmentes, a hangszálon nem épül kernel, és a végén a beállított görbe szól.
 */
static void testEqHybridTransition() {
    using namespace k18test;
    std::printf("[15d] EQ, lineáris fázis: a sáv kattanás nélkül vált a kernel és az IIR rész között\n");
    const char* modeNames[] = { "IIR", "FIR", "FFT", "SPM" };
    const double sr = 48000.0, f0 = 63.0;
    const size_t blk = 512;
    for (int32_t mode = 1; mode <= 3; ++mode) {
        const auto owner = makeChain();
        AetherChain& c = *owner;
        c.setSampleRate(sr);
        c.startWorker();
        ParamData d = eqBands(mode, { { 40.0f, 2.0f, 0.1f }, { 1000.0f, 1.0f, 3.0f } }, static_cast<int32_t>(EqFilterMode::ApoDr));
        c.applyParamsRT(d);
        std::vector<float> y;
        bool reached = true;
        const auto run = [&](size_t blocks, bool wait) {
            for (size_t b = 0; b < blocks; ++b) {
                if (wait && !c.eqKernelCurrent()) reached = c.waitIdle() && reached;
                std::vector<float> l(blk), r(blk);
                for (size_t i = 0; i < blk; ++i) l[i] = r[i] = float(0.5 * std::sin(2 * kPi * f0 * double(y.size() + i) / sr));
                c.process(l.data(), r.data(), blk);
                y.insert(y.end(), l.begin(), l.end());
            }
        };
        const auto settle = [&]() {
            for (int k = 0; k < 400 && !c.eqKernelCurrent(); ++k) run(1, true);
            reached = reached && c.eqKernelCurrent();
            run(48, false);   // a váltás utolsó keretei
        };
        run(200, true);
        settle();
        const size_t from = y.size();
        // kernel -> IIR -> más Q -> más frekvencia -> kernel -> húzás oda-vissza, közben két blokkonként új értékkel
        for (const auto& s : { std::array<float, 3>{ 40.0f, 6.0f, -9.0f }, { 40.0f, 8.0f, -9.0f }, { 52.0f, 8.0f, 6.0f },
                               { 40.0f, 2.0f, 0.1f }, { 40.0f, 10.0f, -12.0f }, { 40.0f, 2.0f, 0.1f } }) {
            d.bands[0].freq = s[0];
            d.bands[0].q = s[1];
            d.bands[0].gainDb = s[2];
            c.applyParamsRT(d);
            settle();
        }
        for (int k = 0; k < 60; ++k) {
            d.bands[0].q = 6.0f;
            d.bands[0].gainDb = -9.0f * float(k < 30 ? k : 60 - k) / 30.0f;
            c.applyParamsRT(d);
            run(2, true);
        }
        d.bands[0].gainDb = -9.0f;
        c.applyParamsRT(d);
        settle();
        run(200, false);
        // A szinuszt kioltó háromtagú szűrő: állandó vagy lassan változó erősítésnél közel 0, ugrásnál az ugrás nagysága
        const double cw = 2 * std::cos(2 * kPi * f0 / sr);
        double jump = 0.0;
        for (size_t i = from; i < y.size(); ++i) jump = std::max(jump, std::abs(double(y[i]) - cw * y[i - 1] + y[i - 2]));
        const double db = 20 * std::log10(jump / 0.5);
        CHECK(reached && db < -60.0, "%s: a legnagyobb ugrás %.1f dB a jelhez képest", modeNames[mode], db);
        CHECK(c.eqRtKernelBuilds() == 0, "%s: a hangszálon nem épült kernel (%llu)", modeNames[mode],
              static_cast<unsigned long long>(c.eqRtKernelBuilds()));
        const float ff = float(f0);
        float shown, ph;
        ee::Equalizer::response(d, uint32_t(sr), &ff, 1, &shown, &ph);
        const double g = 20 * std::log10(toneAmp(y, y.size() - 48000, f0, sr) / 0.5);
        CHECK(std::abs(g - shown) < 0.5, "%s: a húzás után a beállított görbe szól (%.2f dB, várt %.2f dB)", modeNames[mode], g, shown);
        c.stopWorker();
    }
}

/**
 * K21: „Végig lineáris” mély sávok (kFlagEqLinearBass) FIR és FFT módban. A fázis minden hangnál lineáris (a kernel állandó
 * késleltetése), és a mért átvitel a megjelenített görbe. Alapértéknél (pontos) a keskeny, mély sáv fázisa nem lineáris.
 * IIR és SPM módban a jelzőbit semmit nem változtat: a kimenet bitre azonos.
 */
static void testEqAllLinearBass() {
    using namespace k18test;
    std::printf("[15f] EQ, „Végig lineáris” mély sávok: a fázis lineáris, a mért átvitel = görbe; IIR és SPM változatlan\n");
    const char* modeNames[] = { "IIR", "FIR", "FFT", "SPM" };
    CHECK(!transparentParams().has(kFlagEqLinearBass), "alapérték: pontos");
    const auto room = [](int32_t mode) {
        return eqBands(mode, { { 40.0f, 10.0f, -9.0f }, { 62.0f, 5.0f, -6.0f }, { 98.0f, 4.0f, 4.0f }, { 1000.0f, 1.0f, 3.0f } },
                       static_cast<int32_t>(EqFilterMode::ApoDr));
    };
    for (const uint32_t sr : { 44100u, 48000u, 96000u, 192000u, 384000u }) {
        const size_t lat = (size_t{3} << ee::Equalizer::firRankFor(sr)) / 2, skip = size_t(2.0 * sr) + lat, len = size_t(4.0 * sr);
        const std::vector<float> x = tones(skip + len, sr, 0.02);
        for (int32_t mode = 1; mode <= 2; ++mode) {
            for (const bool linear : { false, true }) {
                ParamData d = room(mode);
                d.set(kFlagEqLinearBass, linear);
                ee::Equalizer eq;
                eq.prepare(sr);
                eq.setSampleRate(sr);
                eq.update(d);
                std::vector<float> L = x, R = x;
                runBlocks([&](float* l, float* r, size_t m) { eq.process(l, r, m); }, L, R, 1024);
                float f[kN], shown[kN], ph[kN];
                for (size_t k = 0; k < kN; ++k) f[k] = static_cast<float>(kTones[k]);
                ee::Equalizer::response(d, sr, f, kN, shown, ph);
                // Ugyanaz a jelszakasz a bemeneten és (a késleltetéssel később) a kimeneten: a hányados fázisa az eltérés
                // a lineáris fázistól
                const std::vector<float> in(x.begin() + (skip - lat), x.end() - lat), out(L.begin() + skip, L.end());
                double off = 0.0, offAt = 0.0, toShown = 0.0, atShown = 0.0, phErr = 0.0;
                for (size_t k = 0; k < kN; ++k) {
                    const std::complex<double> h = phasor(out, 0, kTones[k], sr) / phasor(in, 0, kTones[k], sr);
                    const double deg = std::arg(h) * 180.0 / kPi, g = 20 * std::log10(std::abs(h));
                    if (std::abs(deg) > off) { off = std::abs(deg); offAt = kTones[k]; }
                    if (std::abs(g - shown[k]) > toShown) { toShown = std::abs(g - shown[k]); atShown = kTones[k]; }
                    phErr = std::max(phErr, std::abs(std::remainder(deg - ph[k], 360.0)));
                }
                CHECK(eq.latency() == lat && toShown < 0.3 && phErr < 2.0,
                      "%u Hz, %s, %s: mért - megjelenített görbe legfeljebb %.2f dB (%.1f Hz), %.2f fok; késleltetés %zu minta", sr,
                      modeNames[mode], linear ? "végig lineáris" : "pontos", toShown, atShown, phErr, eq.latency());
                if (linear) CHECK(off < 0.5, "%u Hz, %s, végig lineáris: eltérés a lineáris fázistól legfeljebb %.3f fok (%.1f Hz)", sr,
                                  modeNames[mode], off, offAt);
                else CHECK(off > 10.0, "%u Hz, %s, pontos: a mélyben a fázis nem lineáris (%.1f fok, %.1f Hz)", sr, modeNames[mode], off, offAt);
            }
        }
        for (const int32_t mode : { 0, 3 }) {
            std::vector<float> out[2];
            for (const bool linear : { false, true }) {
                ParamData d = room(mode);
                d.set(kFlagEqLinearBass, linear);
                const auto owner = makeChain();
                owner->setSampleRate(sr);
                owner->applyParamsRT(d);
                std::vector<float> L(x.begin(), x.begin() + std::min<size_t>(x.size(), size_t{6} << ee::Equalizer::firRankFor(sr))), R = L;
                runBlocks([&](float* l, float* r, size_t m) { owner->process(l, r, m); }, L, R, 1024);
                out[linear] = L;
                out[linear].insert(out[linear].end(), R.begin(), R.end());
            }
            CHECK(std::memcmp(out[0].data(), out[1].data(), out[0].size() * sizeof(float)) == 0 && toneAmp(out[0], out[0].size() / 4, 1000.0, sr) > 0.001,
                  "%u Hz, %s: a beállítás nem változtat a kimeneten (bitre azonos)", sr, modeNames[mode]);
        }
    }
}

/** K21: váltás a pontos és a végig lineáris mély sávok között lejátszás közben, háttérszállal: ugrás, hangszálon épült
 *  kernel és a két csatorna között eltérés nélkül; mindkét állásban a megjelenített görbe szól. */
static void testEqAllLinearSwitch() {
    using namespace k18test;
    std::printf("[15g] EQ: a mély sávok kezelésének váltása lejátszás közben\n");
    const char* modeNames[] = { "IIR", "FIR", "FFT", "SPM" };
    const double sr = 48000.0, f0 = 40.0;
    const size_t blk = 512;
    for (int32_t mode = 0; mode <= 3; ++mode) {
        const auto owner = makeChain();
        AetherChain& c = *owner;
        c.setSampleRate(sr);
        c.startWorker();
        ParamData d = eqBands(mode, { { 40.0f, 10.0f, -9.0f }, { 1000.0f, 1.0f, 3.0f } }, static_cast<int32_t>(EqFilterMode::ApoDr));
        c.applyParamsRT(d);
        std::vector<float> y;
        bool reached = true, same = true;
        const auto run = [&](size_t blocks, bool wait) {
            for (size_t b = 0; b < blocks; ++b) {
                if (wait && !c.eqKernelCurrent()) reached = c.waitIdle() && reached;
                std::vector<float> l(blk), r(blk);
                for (size_t i = 0; i < blk; ++i) l[i] = r[i] = float(0.5 * std::sin(2 * kPi * f0 * double(y.size() + i) / sr));
                c.process(l.data(), r.data(), blk);
                same = same && std::memcmp(l.data(), r.data(), blk * sizeof(float)) == 0;
                y.insert(y.end(), l.begin(), l.end());
            }
        };
        const auto level = [&]() { return 20 * std::log10(toneAmp(y, y.size() - 48000, f0, sr) / 0.5); };
        run(400, true);
        const size_t from = y.size();
        const uint64_t built = c.eqWorkerKernelBuilds();
        double worst = 0.0, seen[2] = { 0.0, 0.0 };
        for (const bool linear : { true, false, true, false }) {
            d.set(kFlagEqLinearBass, linear);
            c.applyParamsRT(d);
            for (int k = 0; k < 400 && !c.eqKernelCurrent(); ++k) run(1, true);
            reached = reached && c.eqKernelCurrent();
            run(250, false);   // a váltás és utána legalább 1 s állandósult hang
            const float ff = float(f0);
            float shown, ph;
            ee::Equalizer::response(d, uint32_t(sr), &ff, 1, &shown, &ph);
            worst = std::max(worst, std::abs(level() - shown));
            seen[linear] = level();
        }
        const uint64_t afterFour = c.eqWorkerKernelBuilds();
        for (int k = 0; k < 40; ++k) {   // gyors oda-vissza kapcsolgatás, a kernelt nem bevárva
            d.set(kFlagEqLinearBass, k % 2 == 0);
            c.applyParamsRT(d);
            run(1 + size_t(k % 3), false);
        }
        for (int k = 0; k < 400 && !c.eqKernelCurrent(); ++k) run(1, true);
        run(250, false);
        const double cw = 2 * std::cos(2 * kPi * f0 / sr);
        double jump = 0.0;
        for (size_t i = from; i < y.size(); ++i) jump = std::max(jump, std::abs(double(y[i]) - cw * y[i - 1] + y[i - 2]));
        const double db = 20 * std::log10(jump / 0.5 + 1e-30);
        CHECK(reached && db < -60.0 && c.eqRtKernelBuilds() == 0, "%s: a legnagyobb ugrás %.1f dB, a hangszálon épült kernel: %llu",
              modeNames[mode], db, static_cast<unsigned long long>(c.eqRtKernelBuilds()));
        CHECK(same, "%s: a két csatorna végig azonos (egyszerre vált)", modeNames[mode]);
        CHECK(worst < 0.3 && std::abs(level() - seen[0]) < 0.05, "%s: mindkét állásban a megjelenített görbe szól (legnagyobb eltérés %.2f dB)",
              modeNames[mode], worst);
        if (mode == 1 || mode == 2)
            CHECK(seen[1] - seen[0] > 2.0 && afterFour == built + 4, "%s: 40 Hz-en pontos %.2f dB, végig lineáris %.2f dB", modeNames[mode],
                  seen[0], seen[1]);
        else CHECK(std::abs(seen[1] - seen[0]) < 0.01 && c.eqWorkerKernelBuilds() == built, "%s: a kapcsolónak nincs hatása, kernel sem épül", modeNames[mode]);
        c.stopWorker();
    }
}


// IR-profilok: a tár fájlformátuma (ir.bin, 'AIRF') és a GUI "AEIS" üzenete
static void testIrLibraryFormat() {
    std::printf("\n[IR-tár] fájlformátum és mentési üzenet\n");
    constexpr uint32_t kMaxFrames = 262144;   // ws_bridge.hpp: kBridgeMaxIrFrames
    IrData ir;
    ir.sampleRate = 48000;
    ir.name = "Terem ő.wav";
    ir.left = { 1.0f, 0.5f, -0.25f, 0.0f };
    ir.right = { 0.9f, std::nanf(""), 0.1f, 0.0f };
    IrData back;
    const std::string bytes = encodeIrFile(ir);
    CHECK(decodeIrFile(bytes, back, kMaxFrames) && back.name == ir.name && back.sampleRate == 48000 &&
          back.channels() == 2 && back.frames() == 4 && back.left == ir.left && back.right[0] == 0.9f && back.right[1] == 0.0f,
          "AIRF oda-vissza: név, mintavétel, 2 csatorna, minták (NaN -> 0)");
    IrData mono = ir;
    mono.right.clear();
    CHECK(decodeIrFile(encodeIrFile(mono), back, kMaxFrames) && back.channels() == 1 && back.left == ir.left,
          "AIRF oda-vissza: mono");
    CHECK(!decodeIrFile(bytes.substr(0, bytes.size() - 1), back, kMaxFrames) && !decodeIrFile(bytes, back, 3) &&
          !decodeIrFile("", back, kMaxFrames),
          "csonka fájl, túl hosszú IR és üres fájl elutasítva");

    CHECK(isValidIrId("0123456789abcdef") && !isValidIrId("") && !isValidIrId("../x") && !isValidIrId("ABC") &&
          !isValidIrId(std::string(33, 'a')) && isValidIrId(std::string(32, 'a')),
          "azonosító: csak 0-9 és a-z, 1-32 karakter (fájlnévként biztonságos)");

    // "AEIS" | 1 | azonosítóhossz | azonosító | "AEIR" | 1 | sr | csatornák | frame-ek | névhossz | név | minták
    auto u32 = [](std::string& s, uint32_t v) { s.append(reinterpret_cast<const char*>(&v), 4); };
    auto storeMsg = [&](const std::string& id, uint32_t ver) {
        std::string aeir = "AEIR";
        u32(aeir, 1); u32(aeir, 44100); u32(aeir, 1); u32(aeir, 2); u32(aeir, 2);
        aeir += "ab";
        const float smp[2] = { 0.25f, -0.5f };
        aeir.append(reinterpret_cast<const char*>(smp), sizeof(smp));
        std::string m = "AEIS";
        u32(m, ver); u32(m, static_cast<uint32_t>(id.size()));
        return m + id + aeir;
    };
    std::string id;
    IrData got;
    CHECK(parseIrStoreMessage(storeMsg("a1b2", 1), id, got, kMaxFrames) && id == "a1b2" && got.name == "ab" &&
          got.sampleRate == 44100 && got.frames() == 2 && got.left[1] == -0.5f,
          "AEIS üzenet: azonosító és IR beolvasva");
    CHECK(!parseIrStoreMessage(storeMsg("../a", 1), id, got, kMaxFrames) &&
          !parseIrStoreMessage(storeMsg("a1b2", 2), id, got, kMaxFrames) &&
          !parseIrStoreMessage(storeMsg("a1b2", 1).substr(0, 30), id, got, kMaxFrames),
          "AEIS üzenet: rossz azonosító, ismeretlen verzió és csonka üzenet elutasítva");
}

/** Kimeneti fokozat: csatornánkénti késleltetés / szint / polaritás és dither; semleges beállításnál bitpontos. */
static void testOutStage() {
    std::printf("\n[Kimeneti fokozat]\n");
    const size_t n = 48000;
    auto run = [&](const ParamData& d, std::vector<float>& L, std::vector<float>& R) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(48000);
        chain.applyParamsRT(d);
        std::vector<float> zl(4800, 0.0f), zr(4800, 0.0f);
        for (int k = 0; k < 3; ++k) chain.process(zl.data(), zr.data(), zl.size());   // az úsztatott bekapcsolás lezajlik
        for (size_t off = 0; off < L.size(); off += 512) chain.process(L.data() + off, R.data() + off, std::min<size_t>(512, L.size() - off));
    };
    // 1. semleges csatornák + dither, más modul nélkül: a jel érintetlen (bitpontos)
    std::vector<float> L(n), R(n), L0, R0;
    for (size_t i = 0; i < n; ++i) { L[i] = 0.3f * std::sin(0.013f * i) + 1e-7f * (i % 7); R[i] = 0.2f * std::cos(0.021f * i); }
    L0 = L; R0 = R;
    ParamData d = transparentParams();
    d.set(kFlagOutStage, true);
    d.ditherMode = 1;
    d.ditherBits = 16;
    run(d, L, R);
    size_t firstDiff = n;
    for (size_t i = 0; i < n && firstDiff == n; ++i) if (L[i] != L0[i] || R[i] != R0[i]) firstDiff = i;
    CHECK(firstDiff == n, "semleges csatornák és dither: a kimenet bitpontosan azonos a bemenettel (első eltérés: %zu, %.9g / %.9g)",
          firstDiff, firstDiff < n ? L[firstDiff] : 0.0f, firstDiff < n ? L0[firstDiff] : 0.0f);
    // 2. késleltetés: 1 ms a bal csatornán -> az impulzus 48 mintával később
    std::vector<float> iL(n, 0.0f), iR(n, 0.0f);
    iL[1000] = 0.5f; iR[1000] = 0.5f;
    d = transparentParams();
    d.set(kFlagOutStage, true);
    d.chDelayMs[0] = 1.0f;
    d.chGainDb[1] = -6.0f;
    d.chInvert[1] = 1;
    run(d, iL, iR);
    const size_t pl = static_cast<size_t>(std::max_element(iL.begin(), iL.end(), [](float a, float b) { return std::abs(a) < std::abs(b); }) - iL.begin());
    const size_t pr = static_cast<size_t>(std::max_element(iR.begin(), iR.end(), [](float a, float b) { return std::abs(a) < std::abs(b); }) - iR.begin());
    CHECK(pl == 1048 && std::abs(iL[pl] - 0.5f) < 1e-6f, "bal csatorna 1 ms késleltetés: az impulzus a %zu. mintán (várt 1048)", pl);
    CHECK(pr == 1000 && std::abs(iR[pr] + 0.5f * 0.501187f) < 1e-4f, "jobb csatorna -6 dB, fordítva: %.4f (várt -0,2506)", iR[pr]);
    // 3. dither 16 bitre: módosított jelnél a minták a 16 bites rácson vannak, a zaj kicsi
    for (int mode = 1; mode <= 2; ++mode) {
        std::vector<float> a(n), b(n);
        for (size_t i = 0; i < n; ++i) { a[i] = 0.25f * std::sin(0.01f * i); b[i] = 0.0f; }
        d = transparentParams();
        d.set(kFlagOutStage, true);
        d.chGainDb[0] = d.chGainDb[1] = -1.0f;
        d.ditherMode = mode;
        d.ditherBits = 16;
        run(d, a, b);
        bool grid = true;
        double e2 = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double q = a[i] * 32768.0, qb = b[i] * 32768.0;
            if (std::abs(q - std::round(q)) > 1e-3 || std::abs(qb - std::round(qb)) > 1e-3) grid = false;
            e2 += qb * qb;
        }
        const double rmsLsb = std::sqrt(e2 / n);
        CHECK(grid && rmsLsb > 0.2 && rmsLsb < (mode == 1 ? 1.0 : 2.0),
              "%s dither 16 bit: a minták a 16 bites rácson, a csend zaja %.2f LSB (RMS)", mode == 1 ? "TPDF" : "zajformált", rmsLsb);
    }
    // 4. a régi (v11) paraméterfájl betöltése: a kimeneti fokozat alapértéken (ki)
    ParamData v = transparentParams();
    v.set(kFlagEq, true);
    v.chDelayMs[0] = 5.0f;   // a v11-es méretben ez a mező nincs benne
    ParamData out;
    const bool ok = loadParamBytes(reinterpret_cast<const char*>(&v), sizeof(v), 11, kParamSizeV11, out);
    CHECK(ok && out.has(kFlagEq) && !out.has(kFlagOutStage) && out.chDelayMs[0] == 0.0f && out.ditherBits == 24,
          "v11-es params.bin: betöltve, a kimeneti fokozat alapértéken");
}

/** Csatornánkénti (bal / jobb) EQ, késleltetés, szint és polaritás a láncon át (A feladat). */
static void testSplitChannelChain() {
    std::printf("\n--- Csatornánkénti EQ, késleltetés, szint és polaritás (A feladat) ---\n");
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(48000.0);
    const size_t n = 9600;

    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.set(kFlagOutStage, true);
    d.eqSplit = 1;

    // Bal csatorna: 1 sáv (Peaking 1000 Hz, +6 dB, Q 2.0), késleltetés 1 ms (48 minta), erősítés 0 dB, normál polaritás
    d.numBands = 1;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
    d.bands[0].freq = 1000.0f;
    d.bands[0].gainDb = 6.0f;
    d.bands[0].q = 2.0f;
    d.chDelayMs[0] = 1.0f;
    d.chGainDb[0] = 0.0f;
    d.chInvert[0] = 0;

    // Jobb csatorna: 1 sáv (Peaking 1000 Hz, -6 dB, Q 2.0), késleltetés 0 ms, erősítés -3 dB, fordított polaritás
    d.numBandsR = 1;
    d.bandsR[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bandsR[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
    d.bandsR[0].freq = 1000.0f;
    d.bandsR[0].gainDb = -6.0f;
    d.bandsR[0].q = 2.0f;
    d.chDelayMs[1] = 0.0f;
    d.chGainDb[1] = -3.0f;
    d.chInvert[1] = 1;

    chain.applyParamsRT(d);

    // Impulzus mindkét csatornán az 1000. mintán
    std::vector<float> L(n, 0.0f), R(n, 0.0f);
    L[1000] = 1.0f;
    R[1000] = 1.0f;

    // Átfuttatjuk a láncon
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);

    // 1. Késleltetés ellenőrzése: a bal csatorna csúcsa 1 ms (48 minta) késéssel érkezik: 1048. mintán
    const size_t peakL = static_cast<size_t>(std::max_element(L.begin(), L.end(), [](float a, float b) { return std::abs(a) < std::abs(b); }) - L.begin());
    const size_t peakR = static_cast<size_t>(std::max_element(R.begin(), R.end(), [](float a, float b) { return std::abs(a) < std::abs(b); }) - R.begin());
    CHECK(peakL == 1048, "Bal csatorna késleltetés: csúcs a 1048. mintán (mért %zu)", peakL);
    CHECK(peakR == 1000, "Jobb csatorna késleltetés: csúcs a 1000. mintán (mért %zu)", peakR);

    // 2. Polaritás és szint ellenőrzése a jobb csatornán: negatív csúcs (polaritásfordítás)
    CHECK(R[peakR] < 0.0f, "Jobb csatorna polaritás: negatív előjelű impulzus (érték %.4f)", R[peakR]);

    // 3. Eltérő frekvenciaátvitel a bal és jobb csatornán
    float freqs[1] = { 1000.0f };
    float magL[1], phL[1], magR[1], phR[1];
    ee::Equalizer::response(d, 48000, freqs, 1, magL, phL, nullptr, 0);
    ee::Equalizer::response(d, 48000, freqs, 1, magR, phR, nullptr, 1);
    CHECK(std::abs(magL[0] - 6.0f) < 0.2f, "Bal csatorna EQ átvitel 1 kHz: +6 dB (mért %.2f dB)", magL[0]);
    CHECK(std::abs(magR[0] - (-6.0f)) < 0.2f, "Jobb csatorna EQ átvitel 1 kHz: -6 dB (mért %.2f dB)", magR[0]);
}

/** A kimeneti hangerő (setOutputGain; a Windows-lejátszó kizárólagos módja): 1-nél bitpontos, különben pontos szorzó. */
static void testOutputGain() {
    std::printf("\n--- Kimeneti hangerő (kizárólagos mód, digitális hangerő) ---\n");
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> u(-0.9f, 0.9f);
    auto noise = [&](std::vector<float>& L, std::vector<float>& R) {
        for (auto& v : L) v = u(rng);
        for (auto& v : R) v = u(rng);
    };
    const auto chainOwner = makeChain();
    AetherChain& chain = *chainOwner;
    chain.setSampleRate(48000.0);
    chain.applyParamsRT(transparentParams());
    std::vector<float> L(9600), R(9600);
    noise(L, R);
    std::vector<float> L0 = L, R0 = R;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    CHECK(L == L0 && R == R0, "1-es hangerő: a kimenet bitpontosan a bemenet");

    chain.setOutputGain(0.5f);
    noise(L, R);
    L0 = L;
    R0 = R;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    bool half = true, ramp = std::abs(L[0]) > std::abs(0.5f * L0[0]) || L0[0] == 0.0f;
    for (size_t i = 480; i < L.size(); ++i)
        if (L[i] != 0.5f * L0[i] || R[i] != 0.5f * R0[i]) half = false;
    CHECK(half && ramp, "0,5-ös hangerő: az első blokkban úszik, utána pontosan fele");

    ParamData d = transparentParams();
    d.set(kFlagOutStage, true);
    d.ditherMode = 1;
    d.ditherBits = 16;
    chain.applyParamsRT(d);
    noise(L, R);
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    bool grid = true;
    for (size_t i = 4800; i < L.size(); ++i) {
        const double q = L[i] * 32768.0;
        if (std::abs(q - std::round(q)) > 1e-3) grid = false;
    }
    CHECK(grid, "csökkentett hangerő + dither 16 bit: a minták a 16 bites rácson (a lánc egyébként érintetlen)");

    chain.applyParamsRT(transparentParams());
    chain.setOutputGain(1.0f);
    noise(L, R);
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);   // úszás vissza 1-re
    noise(L, R);
    L0 = L;
    R0 = R;
    runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
    CHECK(L == L0 && R == R0, "vissza 1-re: ismét bitpontos");
}

/**
 * 384 kHz fölött a modulok nem futnak, de a kizárólagos kimenet digitális hangereje és a némítás ott is hat (hangerő-védelem):
 * a valódi lejátszóláncon (ChainPlayerDsp), új hangfolyamnál és menet közben is.
 */
static void testVolumeAboveDspRate() {
    std::printf("\n--- Digitális hangerő és némítás 384 kHz fölött ---\n");
    std::mt19937 rng(12);
    std::uniform_real_distribution<float> u(-0.9f, 0.9f);
    constexpr size_t kBlk = 512;
    for (const uint32_t rate : { 384000u, 705600u, 768000u }) {
        const auto owner = std::make_unique<player::ChainPlayerDsp>(transparentParams());
        player::ChainPlayerDsp& dsp = *owner;
        const auto run = [&](size_t blocks, std::vector<float>& in, std::vector<float>& out) {
            in.resize(blocks * kBlk * 2);
            for (auto& v : in) v = u(rng);
            out = in;
            for (size_t b = 0; b < blocks; ++b) dsp.process(out.data() + b * kBlk * 2, kBlk);
        };
        const auto scaled = [](const std::vector<float>& in, const std::vector<float>& out, size_t from, float g) {
            for (size_t i = from; i < in.size(); ++i)
                if (out[i] != in[i] * g) return false;
            return true;
        };
        const float g30 = std::pow(10.0f, (0.3f - 1.0f) * 50.0f / 20.0f);
        const size_t settle = 40 * kBlk * 2;   // az 5 ms-os úszás (és 384 kHz-en a láncürítés felúsztatása) után
        std::vector<float> in, out;

        dsp.setVolume(0.3, 0);
        dsp.prepare(rate, kBlk, 0);
        run(80, in, out);
        CHECK(scaled(in, out, settle, g30), "%u Hz, 30%%-on induló hangfolyam: a kimenet a beállított hangerőn", rate);
        if (rate > 384000) CHECK(scaled(in, out, 0, g30), "%u Hz: már az első minta is halk", rate);

        dsp.setVolume(-1.0, 1);
        run(80, in, out);
        CHECK(scaled(in, out, settle, 0.0f), "%u Hz: a némítás menet közben elnémít", rate);
        bool louder = false;
        for (size_t i = 0; i < in.size(); ++i) louder = louder || std::fabs(out[i]) > std::fabs(in[i]) * g30 * 1.0001f;
        CHECK(!louder, "%u Hz: a némítás úszása közben sem szól hangosabban", rate);

        dsp.setVolume(1.0, 0);
        run(80, in, out);
        run(20, in, out);
        CHECK(scaled(in, out, 0, 1.0f), "%u Hz, 100%%: a kimenet bitre a bemenet", rate);
    }
}

/**
 * float → egész PCM (pcm_convert.hpp; a Windows-lejátszó kizárólagos módja): bájtsorrend, a 24 bites minta helye a
 * 32 bites keretben, kerekítés, vágás, és hogy a rácson lévő minta (pl. dekódolt 16 bites fájl) bitpontosan megy át.
 */
static void testPcmConvert() {
    std::printf("\n--- float → egész PCM (kizárólagos mód kimenete) ---\n");
    auto rd16 = [](const uint8_t* b, size_t i) { int16_t s; std::memcpy(&s, b + i * 2, 2); return static_cast<long>(s); };
    auto rd24 = [](const uint8_t* b, size_t i) {
        int32_t s = b[i * 3] | (b[i * 3 + 1] << 8) | (b[i * 3 + 2] << 16);
        if (s & 0x800000) s -= 0x1000000;
        return static_cast<long>(s);
    };
    auto rd32 = [](const uint8_t* b, size_t i) { int32_t s; std::memcpy(&s, b + i * 4, 4); return static_cast<long long>(s); };

    // 1. ismert értékek, mind a négy formátumban
    const float x[] = { 0.0f, 0.5f, -0.5f, -1.0f, 1.0f, 1.0f / 32768.0f, -1.0f / 32768.0f };
    const size_t n = sizeof(x) / sizeof(x[0]);
    uint8_t b[4 * 16];
    bool ex = pcm::floatToInt(x, b, n, 16, 16);
    CHECK(rd16(b, 0) == 0 && rd16(b, 1) == 16384 && rd16(b, 2) == -16384 && rd16(b, 3) == -32768 && rd16(b, 4) == 32767 &&
          rd16(b, 5) == 1 && rd16(b, 6) == -1 && !ex,
          "16 bit: 0 / ±0,5 / -1 / +1 (vágva 32767-re) / ±1 LSB helyes, a vágás miatt nem bitpontos");
    ex = pcm::floatToInt(x, b, n, 24, 24);
    CHECK(rd24(b, 1) == 4194304 && rd24(b, 2) == -4194304 && rd24(b, 3) == -8388608 && rd24(b, 4) == 8388607 &&
          rd24(b, 5) == 256 && b[3] == 0x00 && b[4] == 0x00 && b[5] == 0x40 && !ex,
          "24 bit (3 bájt): értékek és kis-endián bájtsorrend (0,5 = 00 00 40)");
    ex = pcm::floatToInt(x, b, n, 32, 24);
    CHECK(rd32(b, 1) == 0x40000000LL && rd32(b, 3) == -2147483648LL && rd32(b, 4) == 0x7FFFFF00LL && rd32(b, 5) == 256LL * 256 &&
              (rd32(b, 5) & 0xFF) == 0 && !ex,
          "24 bit 32 bites keretben: a minta a felső 24 biten, az alsó bájt 0");
    ex = pcm::floatToInt(x, b, n, 32, 32);
    CHECK(rd32(b, 1) == 0x40000000LL && rd32(b, 3) == -2147483648LL && rd32(b, 4) == 2147483647LL && rd32(b, 5) == 65536 && !ex,
          "32 bit: ±0,5, -1, +1 (vágva), 1/32768 = 65536");

    // 2. kerekítés a legközelebbire, és a nem rácsra eső érték jelzése
    const float r[] = { 0.3f };
    ex = pcm::floatToInt(r, b, 1, 16, 16);
    CHECK(rd16(b, 0) == std::lround(0.3f * 32768.0) && !ex, "16 bit: 0,3 → %ld (legközelebbi), nem bitpontos", rd16(b, 0));

    // 3. dekódolt 16 és 24 bites hang: minden formátumban bitpontosan, a vágás határain is
    std::mt19937 rng(5);
    std::uniform_int_distribution<int> u16(-32768, 32767), u24(-8388608, 8388607);
    std::vector<float> s16(4096), s24(4096);
    for (size_t i = 0; i < s16.size(); ++i) {
        s16[i] = static_cast<float>(u16(rng)) / 32768.0f;
        s24[i] = static_cast<float>(u24(rng)) / 8388608.0f;
    }
    s16[0] = -1.0f;                       // -32768
    s16[1] = 32767.0f / 32768.0f;         // a legnagyobb pozitív kód
    s24[0] = -1.0f;
    s24[1] = 8388607.0f / 8388608.0f;
    std::vector<uint8_t> o(s16.size() * 4);
    bool ok16 = pcm::floatToInt(s16.data(), o.data(), s16.size(), 16, 16);
    for (size_t i = 0; i < s16.size(); ++i) ok16 = ok16 && rd16(o.data(), i) == std::lround(s16[i] * 32768.0);
    bool ok16in32 = pcm::floatToInt(s16.data(), o.data(), s16.size(), 32, 32);
    for (size_t i = 0; i < s16.size(); ++i) ok16in32 = ok16in32 && rd32(o.data(), i) == std::llround(s16[i] * 32768.0) * 65536;
    bool ok24 = pcm::floatToInt(s24.data(), o.data(), s24.size(), 24, 24);
    for (size_t i = 0; i < s24.size(); ++i) ok24 = ok24 && rd24(o.data(), i) == std::lround(s24[i] * 8388608.0);
    bool ok24in32 = pcm::floatToInt(s24.data(), o.data(), s24.size(), 32, 24);
    for (size_t i = 0; i < s24.size(); ++i) ok24in32 = ok24in32 && rd32(o.data(), i) == std::llround(s24[i] * 8388608.0) * 256;
    CHECK(ok16 && ok16in32, "16 bites hang → 16 és 32 bit: minden minta bitpontosan (a -32768 és 32767 határon is)");
    CHECK(ok24 && ok24in32, "24 bites hang → 24 és 24/32 bit: minden minta bitpontosan (a határokon is)");
    const bool lossy = pcm::floatToInt(s24.data(), o.data(), s24.size(), 16, 16);
    CHECK(!lossy, "24 bites hang → 16 bit: nem bitpontosként jelezve (a jelút ezt mutatja)");

    // 4. NaN, végtelen és óriási érték: csend, illetve a saját előjelű szélső kód; soha nem fordul át
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    const float odd[] = { nan, -nan, inf, -inf, 3e38f, -3e38f, 1e10f, -1e10f, 1.5f, -1.5f };
    struct Fmt { int bits, valid; };
    for (const Fmt f : { Fmt{ 16, 16 }, Fmt{ 24, 24 }, Fmt{ 32, 24 }, Fmt{ 32, 32 } }) {
        const auto code = [&](size_t i) -> long long { return f.bits == 16 ? rd16(b, i) : f.bits == 24 ? rd24(b, i) : rd32(b, i); };
        const long long unit = 1LL << (f.bits - f.valid), lowest = -(1LL << (f.bits - 1)), highest = ((1LL << (f.valid - 1)) - 1) * unit;
        const bool grid = pcm::floatToInt(odd, b, 10, f.bits, f.valid);
        bool ok = !grid && code(0) == 0 && code(1) == 0;
        for (size_t i = 2; i < 10; ++i) ok = ok && code(i) == (i % 2 ? lowest : highest);
        // Véges, a régi képlettel is ábrázolható minták: bitre a régi kód
        std::vector<float> many(200000);
        for (size_t i = 0; i < many.size(); ++i) {
            const uint32_t u = static_cast<uint32_t>(rng());
            std::memcpy(&many[i], &u, 4);
            if (!(std::fabs(many[i]) < 1e9f)) many[i] = static_cast<float>(static_cast<int32_t>(u)) / 2147483648.0f;
        }
        std::vector<uint8_t> out(many.size() * 4);
        pcm::floatToInt(many.data(), out.data(), many.size(), f.bits, f.valid);
        const long long hi = (1LL << (f.valid - 1)) - 1;
        size_t bad = 0;
        for (size_t i = 0; i < many.size(); ++i) {
            const long long want = std::clamp(std::llround(static_cast<double>(many[i]) * std::ldexp(1.0, f.valid - 1)), -hi - 1, hi) * unit;
            bad += want != (f.bits == 16 ? rd16(out.data(), i) : f.bits == 24 ? rd24(out.data(), i) : rd32(out.data(), i));
        }
        CHECK(ok && bad == 0, "%d/%d bit: a NaN csend, a végtelen a szélső kód; %zu véges minta bitre a régi (%zu eltérés)", f.valid, f.bits, many.size(), bad);
    }
}

static double computeVendorRefDb(const lsp::freq_curve_t& c, double volumeDb, double freqHz) {
    const double PHONS_MIN = -83.0;
    const double vol = std::clamp(volumeDb - PHONS_MIN, static_cast<double>(c.amin), static_cast<double>(c.amax)) - c.amin;
    const double range = c.amax - c.amin;
    const double step = range / (c.curves - 1);
    int nc = static_cast<int>(vol / step);
    if (nc >= static_cast<int>(c.curves - 1)) nc = static_cast<int>(c.curves - 2);
    const double frac = (vol / step - nc);

    const double rfmin = 1.0 / c.fmin;
    const double df = std::log(c.fmax * rfmin);
    const double kdf = (c.hdots - 1) / df;

    const int16_t* a = c.data[nc];
    const int16_t* b = c.data[nc + 1];

    if (freqHz <= c.fmin) {
        return ((1.0 - frac) * a[0] + frac * b[0]) / 100.0;
    }
    if (freqHz >= c.fmax) {
        return ((1.0 - frac) * a[c.hdots - 1] + frac * b[c.hdots - 1]) / 100.0;
    }

    const double fpos = std::log(freqHz * rfmin) * kdf;
    int idx = static_cast<int>(fpos);
    if (idx < 0) idx = 0;
    if (idx >= static_cast<int>(c.hdots - 1)) idx = static_cast<int>(c.hdots - 2);
    const double ffrac = fpos - idx;

    const double valA = (1.0 - frac) * a[idx] + frac * b[idx];
    const double valB = (1.0 - frac) * a[idx + 1] + frac * b[idx + 1];
    const double valCentibels = (1.0 - ffrac) * valA + ffrac * valB;
    return valCentibels / 100.0;
}

/**
 * Keresztkorreláció a [from, from + len) szakaszon: a legnagyobb c(k) = sum a[i] * b[i + k], 0 <= k <= maxLag.
 * Visszaadja a k-t, a *rho-ba a normált korrelációt.
 */
static long loudXcorrLag(const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t len, long maxLag,
                         double* rho) {
    long best = 0;
    double bestC = -1e300;
    double ea = 0.0;
    for (size_t i = from; i < from + len; ++i) ea += static_cast<double>(a[i]) * a[i];
    for (long k = 0; k <= maxLag; ++k) {
        double c = 0.0;
        const float* bb = b.data() + from + k;
        const float* aa = a.data() + from;
        for (size_t i = 0; i < len; ++i) c += static_cast<double>(aa[i]) * bb[i];
        if (c > bestC) { bestC = c; best = k; }
    }
    double eb = 0.0;
    for (size_t i = from; i < from + len; ++i) eb += static_cast<double>(b[i + best]) * b[i + best];
    if (rho) *rho = bestC / std::sqrt(ea * eb + 1e-300);
    return best;
}

static std::vector<float> loudNoise(size_t n, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-0.25f, 0.25f);
    std::vector<float> x(n);
    for (auto& v : x) v = u(rng);
    return x;
}

/**
 * Az FFT-méret a mintavételhez igazodik: a mód a 48 kHz-es méretet jelenti, a tényleges méret 2^round(log2(sr/48000))-szerese
 * (8..17-es rank). Így a frekvenciafelbontás és a ms-ban mért késleltetés mintavételtől független.
 */
static void testLoudnessSampleRateScaling() {
    std::printf("\n--- Loudness: a mintavételhez igazított FFT-méret ---\n");

    // 1. Késleltetés (latency) mintavételenként és módonként, a mintavétel-váltás ágán is (48 kHz-ről átállítva)
    {
        struct LatCase { uint32_t sr; int mode; size_t expected; };
        const LatCase cases[] = {
            { 32000, 1, 256 },     { 32000, 5, 2048 },    { 44100, 5, 4096 },    { 44100, 7, 16384 },
            { 48000, 5, 4096 },    { 48000, 7, 16384 },   { 88200, 5, 8192 },    { 96000, 5, 8192 },
            { 96000, 7, 32768 },   { 176400, 5, 16384 },  { 192000, 5, 16384 },  { 192000, 7, 65536 },
            { 352800, 7, 65536 },  { 384000, 1, 2048 },   { 384000, 5, 32768 },  { 384000, 6, 65536 },
            { 48000, 0, 0 },       { 96000, 0, 0 },       { 176400, 0, 2048 },   { 192000, 0, 2048 },
            { 352800, 0, 4096 },   { 384000, 0, 4096 },   // az IIR (0) helyett 176,4 kHz-től FFT 512 fut
            { 384000, 7, 65536 },  // felső határ: rank 16 (a 131072-es méret az LSP helyben futó FFT-jével hibás)
        };
        bool allOk = true;
        for (const auto& c : cases) {
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudMode = c.mode;
            ee::Loudness direct;            // közvetlenül a célmintavételen
            direct.setSampleRate(c.sr);
            direct.update(d);
            ee::Loudness switched;          // 48 kHz-en beállítva, utána mintavétel-váltás
            switched.setSampleRate(48000);
            switched.update(d);
            switched.setSampleRate(c.sr);
            if (direct.latency() != c.expected || switched.latency() != c.expected) {
                allOk = false;
                std::printf("    %u Hz, mód %d: várt %zu, közvetlen %zu, váltás után %zu\n", c.sr, c.mode, c.expected,
                            direct.latency(), switched.latency());
            }
        }
        CHECK(allOk, "latency() = 1 << (mód rankja + round(log2(sr/48000))), 8..16 között; a mintavétel-váltás ágán is "
                     "(32 / 44,1 / 48 / 88,2 / 96 / 176,4 / 192 / 352,8 / 384 kHz)");
    }

    // 2. A láncon keresztkorrelációval mért késleltetés = latency() (96 / 192 / 384 kHz, mód 5 és 7)
    for (uint32_t sr : { 96000u, 192000u, 384000u }) {
        for (int mode : { 5, 7 }) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudStd = 1;
            d.loudVolumeDb = -20.0f;
            d.loudMode = mode;
            chain.applyParamsRT(d);
            const size_t expected = std::min<size_t>((size_t{1} << (mode == 5 ? 12 : 14)) * (sr / 48000), 65536);
            const size_t from = expected + 16384, len = 2048;   // a be-úsztatás (néma várakozás + 5 ms) után
            const long maxLag = static_cast<long>(2 * expected + 4096);
            std::vector<float> in = loudNoise(from + len + maxLag + 1024, 7 + mode), L = in, R = in;
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 1024);
            const size_t lat = chain.loudnessLatencySamples();
            double rho = 0.0;
            const long lag = loudXcorrLag(in, L, from, len, maxLag, &rho);
            CHECK(lat == expected && lag == static_cast<long>(expected) && rho > 0.5,
                  "Lánc-késleltetés [%u Hz, mód %d]: latency() %zu, keresztkorrelációval mért %ld minta (várt %zu = %.1f ms; "
                  "korreláció %.3f)", sr, mode, lat, lag, expected, 1000.0 * static_cast<double>(expected) / sr, rho);
        }
    }

    // 3. A 30 és 100 Hz-es erősítés a 48 kHz-essel egyezik (±0,1 dB), a mintavétel-váltás ágán is
    {
        auto gainDb = [](uint32_t sr, int mode, double f, bool viaSwitch) {
            ee::Loudness loud;
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudStd = 1;
            d.loudVolumeDb = -30.0f;
            d.loudMode = mode;
            if (viaSwitch) {
                loud.setSampleRate(48000);
                loud.update(d);
                loud.setSampleRate(sr);
            } else {
                loud.setSampleRate(sr);
                loud.update(d);
            }
            std::vector<float> L = sine(f, 0.1, 2 * sr, sr), R = L;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 1024);
            return 20.0 * std::log10(toneAmp(L, sr, f, sr) / 0.1);
        };
        for (int mode : { 5, 7 }) {
            for (double f : { 30.0, 100.0 }) {
                const double ref = gainDb(48000, mode, f, false);
                for (uint32_t sr : { 96000u, 192000u, 384000u }) {
                    const double g = gainDb(sr, mode, f, sr == 384000u);
                    CHECK(std::abs(g - ref) <= 0.1,
                          "Erősítés [mód %d, %.0f Hz, %u Hz%s]: %+.3f dB, 48 kHz-en %+.3f dB (eltérés %.3f dB <= 0,1)",
                          mode, f, sr, sr == 384000u ? ", 48 kHz-ről váltva" : "", g, ref, std::abs(g - ref));
                }
            }
        }
    }

    // 4. A/B (loudCompare) 384 kHz-en, FFT 16384 (tényleges 65 536): az eredeti ág időben illeszkedik
    {
        const uint32_t sr = 384000;
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagLoudness, true);
        d.loudStd = 1;
        d.loudVolumeDb = -20.0f;
        d.loudMode = 7;
        d.loudCompare = 1;
        chain.applyParamsRT(d);
        const size_t from = 65536 + 32768, len = 2048;   // a be-úsztatás és az A/B áttűnés (20 ms) után
        const long maxLag = 140000;   // a 32768-as régi gyűrű 31 744-re vágta volna; a keresés ennél jóval tágabb
        std::vector<float> in = loudNoise(from + len + maxLag + 1024, 99), L = in, R = in;
        runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 1024);
        const size_t lat = chain.loudnessLatencySamples();
        double rho = 0.0;
        const long lag = loudXcorrLag(in, L, from, len, maxLag, &rho);
        CHECK(lat == 65536 && lag == 65536 && rho > 0.99,
              "A/B 384 kHz, mód 7: az eredeti ág késleltetése %ld minta (latency() %zu, várt 65536), korreláció %.4f > 0,99",
              lag, lat, rho);
    }

    // 5. CPU (5 s sztereó, 1024-es blokk) és a hangerőváltás ideje (update(), ami a hangszálon fut)
    {
        struct CpuCase { uint32_t sr; int mode; };
        for (const CpuCase c : { CpuCase{ 48000, 5 }, CpuCase{ 48000, 7 }, CpuCase{ 384000, 5 }, CpuCase{ 384000, 7 } }) {
            const size_t total = 5 * c.sr;
            ee::Loudness loud;
            loud.setSampleRate(c.sr);
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudStd = 1;
            d.loudVolumeDb = -20.0f;
            d.loudMode = c.mode;
            loud.update(d);
            const std::vector<float> orig = sine(440.0, 0.2, total, c.sr);
            std::vector<float> L = orig, R = orig;
            const auto t0 = std::chrono::steady_clock::now();
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 1024);
            const auto t1 = std::chrono::steady_clock::now();
            const double sec = std::chrono::duration<double>(t1 - t0).count();
            const double pct = 100.0 * sec / 5.0;
            CHECK(pct < 100.0, "CPU [%u Hz, mód %d, FFT %zu, blokk 1024, 5 s]: %.1f ms -> %.2f %% RT", c.sr, c.mode,
                  loud.latency(), sec * 1000.0, pct);

            // Hangerőváltás: update() új hangerővel (hclip ki és be), 200 ismétlés
            for (int hclip : { 0, 1 }) {
                d.loudHclip = hclip;
                double sumUs = 0.0, maxUs = 0.0;
                const int reps = 200;
                for (int k = 0; k < reps; ++k) {
                    d.loudVolumeDb = (k & 1) ? -20.0f : -21.0f;
                    const auto u0 = std::chrono::steady_clock::now();
                    loud.update(d);
                    const auto u1 = std::chrono::steady_clock::now();
                    const double us = std::chrono::duration<double, std::micro>(u1 - u0).count();
                    sumUs += us;
                    maxUs = std::max(maxUs, us);
                }
                const double blockUs = 1e6 * 1024.0 / c.sr;
                CHECK(sumUs / reps < blockUs,
                      "Hangerőváltás a hangszálon [%u Hz, mód %d, hclip %d]: átlag %.1f us, legfeljebb %.1f us "
                      "(egy 1024-es blokk %.0f us)", c.sr, c.mode, hclip, sumUs / reps, maxUs, blockUs);
            }
        }

        // A bin-táblák újraszámolása (setSampleRate, nem valós idejű szál): tájékoztató
        ee::Loudness loud;
        const auto s0 = std::chrono::steady_clock::now();
        loud.setSampleRate(384000);
        const auto s1 = std::chrono::steady_clock::now();
        std::printf("  [INFO] setSampleRate(384000) a bin-táblák újraszámolásával (4 x 32 769 log): %.2f ms\n",
                    std::chrono::duration<double, std::milli>(s1 - s0).count());
    }
}

static void testLoudness() {
    std::printf("\n--- Loudness Compensator (ISO 226, LSP loud_comp) ---\n");
    const double sr = 48000.0;

    // 1. Késleltetés ellenőrzése minden módban
    {
        ee::Loudness loud;
        loud.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagLoudness, true);

        // IIR mód: 0 minta késleltetés
        d.loudMode = 0;
        loud.update(d);
        CHECK(loud.latency() == 0, "IIR mód késleltetése pontosan 0 minta (Zero Latency)");

        // FFT módok (256, 512, 1024, 2048, 4096, 8192, 16384)
        const size_t expectedRanks[7] = { 256, 512, 1024, 2048, 4096, 8192, 16384 };
        for (int m = 1; m <= 7; ++m) {
            d.loudMode = m;
            loud.update(d);
            CHECK(loud.latency() == expectedRanks[m - 1],
                  "FFT mód %d (%zu minta) késleltetése pontosan %zu minta", m, expectedRanks[m - 1], loud.latency());
        }
    }

    // 2. Referencia-egyezés teszt: a várt érték ugyanazokból a vendorolt LSP-táblákból jön (include/generated/iso226/*.h)
    {
        struct StdRef {
            int stdIdx;
            const char* name;
            const lsp::freq_curve_t* curve;
        };
        const StdRef standards[4] = {
            { 1, "ISO 226:2003", &lsp::iso226_2003_curve },
            { 2, "Fletcher-Munson", &lsp::fletcher_munson_curve },
            { 3, "Robinson-Dadson", &lsp::robinson_dadson_curve },
            { 4, "ISO 226:2023", &lsp::iso226_2023_curve }
        };
        const double testFreqs[4] = { 50.0, 100.0, 1000.0, 10000.0 };
        const double testVols[2] = { -30.0, -10.0 };

        for (const auto& s : standards) {
            for (double vol : testVols) {
                for (double f : testFreqs) {
                    const double expectedDb = computeVendorRefDb(*s.curve, vol, f);

                    // A) FFT 4096 mód mérése (szigorú ±0.10 dB tűrés)
                    double fftMeasuredDb = 0.0;
                    {
                        ee::Loudness loudFft;
                        loudFft.setSampleRate(48000);
                        ParamData d = transparentParams();
                        d.set(kFlagLoudness, true);
                        d.loudStd = s.stdIdx;
                        d.loudMode = 7; // FFT 16384 (maximális felbontás a vendor referencia összevetéshez)
                        d.loudVolumeDb = static_cast<float>(vol);
                        loudFft.update(d);

                        std::vector<float> L = sine(f, 0.1, 96000, sr), R = L;
                        runBlocks([&](float* l, float* r, size_t m) { loudFft.process(l, r, m); }, L, R, 512);
                        fftMeasuredDb = 20.0 * std::log10(toneAmp(L, 48000, f, sr) / 0.1);
                    }
                    const double fftDiff = std::abs(fftMeasuredDb - expectedDb);
                    CHECK(fftDiff <= 0.10,
                          "Vendor ref FFT [%s, vol %.0f dB, %.0f Hz]: várt %+.2f dB, mért %+.2f dB (eltérés %.2f dB <= 0.10 dB)",
                          s.name, vol, f, expectedDb, fftMeasuredDb, fftDiff);

                    // B) IIR mód mérése (64 sávos Linkwitz-Riley átfedési ripple miatt indokolt ±1.50 dB tűrés)
                    double iirMeasuredDb = 0.0;
                    {
                        ee::Loudness loudIir;
                        loudIir.setSampleRate(48000);
                        ParamData d = transparentParams();
                        d.set(kFlagLoudness, true);
                        d.loudStd = s.stdIdx;
                        d.loudMode = 0; // IIR mód
                        d.loudApprox = 2; // Normal (32 szűrő, alapérték)
                        d.loudVolumeDb = static_cast<float>(vol);
                        loudIir.update(d);

                        std::vector<float> L = sine(f, 0.1, 96000, sr), R = L;
                        runBlocks([&](float* l, float* r, size_t m) { loudIir.process(l, r, m); }, L, R, 512);
                        iirMeasuredDb = 20.0 * std::log10(toneAmp(L, 48000, f, sr) / 0.1);
                    }
                    const double iirDiff = std::abs(iirMeasuredDb - expectedDb);
                    CHECK(iirDiff <= 1.00,
                          "Vendor ref IIR Normal [%s, vol %.0f dB, %.0f Hz]: várt %+.2f dB, mért %+.2f dB (eltérés %.2f dB <= 1.00 dB)",
                          s.name, vol, f, expectedDb, iirMeasuredDb, iirDiff);
                }
            }
        }

        // Flat szabvány (loudStd = 0): minden frekvencián a várt szint a beállított hangerő (volumeDb)
        for (double vol : { -30.0, -10.0 }) {
            for (double f : testFreqs) {
                ee::Loudness loudFlat;
                loudFlat.setSampleRate(48000);
                ParamData d = transparentParams();
                d.set(kFlagLoudness, true);
                d.loudStd = 0; // Flat
                d.loudMode = 5; // FFT 4096 (alapérték)
                d.loudVolumeDb = static_cast<float>(vol);
                loudFlat.update(d);

                std::vector<float> L = sine(f, 0.1, 96000, sr), R = L;
                runBlocks([&](float* l, float* r, size_t m) { loudFlat.process(l, r, m); }, L, R, 512);
                const double g = 20.0 * std::log10(toneAmp(L, 48000, f, sr) / 0.1);
                CHECK(std::abs(g - vol) <= 0.05,
                      "Flat szabvány [vol %.0f dB, %.0f Hz]: várt %+.2f dB, mért %+.2f dB (eltérés %.2f dB <= 0.05 dB)",
                      vol, f, vol, g, std::abs(g - vol));
            }
        }
    }

    // 3. Kattanásmentesség és késleltetésváltás időbeli illeszkedése
    {
        for (size_t blk : { 256, 480, 1024 }) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            const size_t seg = 12000;
            std::vector<float> L = sine(1000.0, 0.5, seg * 24, sr), R = L;
            ParamData d = transparentParams();
            size_t pos = 0;
            double worstJump = 0.0;
            const char* worstStep = "";

            auto step = [&](const char* name) {
                std::vector<float> l(L.begin() + pos, L.begin() + pos + seg);
                std::vector<float> r(R.begin() + pos, R.begin() + pos + seg);
                chain.applyParamsRT(d);
                runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, l, r, blk);
                const double j = maxJump(l, 0, seg);
                if (j > worstJump) { worstJump = j; worstStep = name; }
                std::copy(l.begin(), l.end(), L.begin() + pos);
                pos += seg;
            };

            step("Alap állapot");
            d.set(kFlagLoudness, true); d.loudVolumeDb = -20.0f; d.loudStd = 1; d.loudMode = 0; d.loudApprox = 2; step("Loudness be (IIR Normal)");
            d.loudStd = 4; step("Szabvány -> ISO 226:2023");
            d.loudStd = 2; step("Szabvány -> Fletcher-Munson");
            d.loudStd = 3; step("Szabvány -> Robinson-Dadson");
            d.loudStd = 0; step("Szabvány -> Flat");
            d.loudStd = 1; d.loudMode = 1; step("Mód -> FFT 256");
            d.loudMode = 2; step("Mód -> FFT 512");
            d.loudMode = 3; step("Mód -> FFT 1024");
            d.loudMode = 4; step("Mód -> FFT 2048");
            d.loudMode = 5; step("Mód -> FFT 4096");
            d.loudMode = 6; step("Mód -> FFT 8192");
            d.loudMode = 7; step("Mód -> FFT 16384");
            d.loudMode = 5; step("Mód -> FFT 4096");
            d.loudMode = 0; d.loudApprox = 0; step("Mód -> IIR Fastest");
            d.loudApprox = 4; step("IIR -> Best");
            d.set(kFlagLoudness, false); step("Loudness ki");

            CHECK(worstJump < 0.03,
                  "Kattanásmentesség (blokk %zu): modul- és módváltások ugrás nélkül (legnagyobb ugrás %.4f @ %s)",
                  blk, worstJump, worstStep);
        }

        // Késleltetésváltás időbeli illeszkedése (IIR [0] -> FFT 4096 [4096]):
        {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudVolumeDb = -10.0f;
            d.loudStd = 4;
            d.loudMode = 0; // IIR (0 latency)
            chain.applyParamsRT(d);

            std::vector<float> a = sine(1000.0, 0.5, 48000, sr), b = a;
            runBlocks([&](float* x, float* y, size_t m) { chain.process(x, y, m); }, a, b, 512);

            // Váltás FFT 4096-ra (késleltetés 4096 minta)
            d.loudMode = 5;
            chain.applyParamsRT(d);
            std::vector<float> a2 = sine(1000.0, 0.5, 48000, sr), b2 = a2;
            runBlocks([&](float* x, float* y, size_t m) { chain.process(x, y, m); }, a2, b2, 512);

            const double j = maxJump(a2, 0, a2.size());
            CHECK(j < 0.03, "Loudness késleltetésváltás (IIR -> FFT 4096) időben illeszkedik, ugrás nélkül (legnagyobb ugrás %.4f)", j);
        }
    }

    // 4. Szélsőértékek tesztelése (sanitizeParams, néma és túlvezérelt jel)
    {
        ParamData d{};
        d.loudVolumeDb = std::numeric_limits<float>::quiet_NaN();
        d.loudInputDb = std::numeric_limits<float>::infinity();
        d.loudOutputDb = -std::numeric_limits<float>::infinity();
        d.loudStd = 999;
        d.loudMode = -100;
        d.loudHclip = 42;
        d.loudHclipRangeDb = std::numeric_limits<float>::quiet_NaN();
        d.loudCompare = -5;
        d.loudApprox = 99;
        sanitizeParams(d);

        CHECK(d.loudVolumeDb == 0.0f, "sanitizeParams: NaN hangerő -> alapérték (0.0 dB)");
        CHECK(d.loudInputDb == 36.0f, "sanitizeParams: +Inf bemeneti szint -> plafon (+36.0 dB)");
        CHECK(d.loudOutputDb == -36.0f, "sanitizeParams: -Inf kimeneti szint -> padló (-36.0 dB)");
        CHECK(d.loudStd == 4, "sanitizeParams: túl nagy szabvány-index -> 4 (ISO 226:2023)");
        CHECK(d.loudMode == 0, "sanitizeParams: negatív mód-index -> 0 (IIR)");
        CHECK(d.loudHclip == 1, "sanitizeParams: 42 hclip -> 1");
        CHECK(d.loudHclipRangeDb == 6.0f, "sanitizeParams: NaN hclip range -> alapérték (6.0 dB)");
        CHECK(d.loudCompare == 0, "sanitizeParams: negatív compare -> 0");
        CHECK(d.loudApprox == 4, "sanitizeParams: túl nagy approx -> 4 (Best)");
        d.loudMode = 99; sanitizeParams(d);
        CHECK(d.loudMode == 7, "sanitizeParams: túl nagy mode -> 7 (FFT 16384)");

        // Néma jel feldolgozása: kimenet bit-pontosan 0
        {
            ee::Loudness loud;
            loud.setSampleRate(48000);
            ParamData p = transparentParams();
            p.set(kFlagLoudness, true);
            loud.update(p);

            std::vector<float> L(4800, 0.0f), R(4800, 0.0f);
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 256);
            bool allZero = true;
            for (float v : L) if (v != 0.0f) { allZero = false; break; }
            for (float v : R) if (v != 0.0f) { allZero = false; break; }
            CHECK(allZero, "Extrém teszt: néma bemenetre a kimenet bit-pontosan 0 marad");
        }

        // Túlvezérelt jel (amplitúdó = 10.0) clipping védelemmel
        {
            ee::Loudness loud;
            loud.setSampleRate(48000);
            ParamData p = transparentParams();
            p.set(kFlagLoudness, true);
            p.loudVolumeDb = 0.0f;
            p.loudHclip = 1;
            p.loudHclipRangeDb = 0.0f; // 0 dB térköz
            loud.update(p);

            std::vector<float> L = sine(200.0, 10.0, 9600, sr), R = L;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 256);
            float maxVal = 0.0f;
            bool finite = true;
            for (float v : L) {
                if (!std::isfinite(v)) finite = false;
                maxVal = std::max(maxVal, std::abs(v));
            }
            CHECK(finite && loud.isClipping() && maxVal <= 1.05f * loud.outputGain(),
                  "Extrém teszt: túlvezérelt jel (10.0) hard-clipping korlátban marad (csúcs %.2f <= %.2f)",
                  maxVal, loud.outputGain());
        }

        // 4b. Specifikus teszt A: Feldolgozási sorrend - hard-clipping az outGain ELŐTT (EasyEffects modell)
        {
            ee::Loudness loud;
            loud.setSampleRate(48000);
            ParamData p = transparentParams();
            p.set(kFlagLoudness, true);
            p.loudMode = 0;              // IIR mód (azonnali lecsengés)
            p.loudVolumeDb = 0.0f;       // Flat görbe (0 dB kompenzáció)
            p.loudHclip = 1;             // Hard-clipping aktív
            p.loudHclipRangeDb = 0.0f;   // 0 dB térköz -> küszöb = 1.0
            p.loudOutputDb = 6.0206f;    // +6 dB kimeneti erősítés (szorzó = 2.0)
            loud.update(p);

            // Bemenet: 10.0 amplitúdójú szinusz.
            // Helyes EasyEffects sorrend (DSP -> hclip -> outGain):
            // 1) DSP kimenet = 10.0
            // 2) Hard-clip levágja 1.0-ra
            // 3) outGain megszorozza 2.0-val -> kimeneti csúcs = 2.00!
            // Hibás korábbi sorrend (DSP -> outGain -> hclip):
            // outGain után 20.0, amit a hclip a végén 1.0-ra vágott volna -> csúcs = 1.00!
            std::vector<float> L = sine(1000.0, 10.0, 9600, sr), R = L;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 256);

            float maxVal = 0.0f;
            for (float v : L) maxVal = std::max(maxVal, std::abs(v));

            CHECK(std::abs(maxVal - 2.0f) <= 0.05f && loud.isClipping(),
                  "Specifikus teszt A [Sorrend]: mért csúcs %.2f ~= 2.00 (helyes: hclip -> outGain; javítás előtt 1.00 lett volna)",
                  maxVal);

            loud.reset(); // Kiüríti a szűrő puffereit és törli a latching flaget
            CHECK(!loud.isClipping(), "Specifikus teszt A [clearClipping]: reset() után inaktív");

            // Túlvezérlés újra egy rövid blokkal:
            std::vector<float> Lov = sine(1000.0, 5.0, 512, sr), Rov = Lov;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, Lov, Rov, 256);
            CHECK(loud.isClipping(), "Specifikus teszt A [clearClipping]: túlvezérlésre bekapcsol");
            loud.clearClipping();
            CHECK(!loud.isClipping(), "Specifikus teszt A [clearClipping]: clearClipping() törli a latching jelzést");

            std::vector<float> Lnorm = sine(1000.0, 0.2, 4800, sr), Rnorm = Lnorm;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, Lnorm, Rnorm, 256);
            CHECK(!loud.isClipping(), "Specifikus teszt A [clearClipping]: normál jelnél inaktív marad");
        }

        // 4c. Specifikus teszt B: Hard-clip küszöb FFT módban az LSP sqrt(min*max) képlete alapján
        {
            ee::Loudness loud;
            loud.setSampleRate(48000);
            ParamData p = transparentParams();
            p.set(kFlagLoudness, true);
            p.loudStd = 0;               // Flat mód (vFreqApply_ minden ponton = vol)
            p.loudMode = 5;              // FFT 4096
            p.loudVolumeDb = 6.0206f;    // +6 dB erősítés -> min = 2.0, max = 2.0, sqrt(min*max) = 2.0
            p.loudHclip = 1;             // Hard-clipping aktív
            p.loudHclipRangeDb = 0.0f;   // 0 dB térköz -> küszöb = 1.0 * sqrt(min*max) = 2.0
            p.loudInputDb = 0.0f;
            p.loudOutputDb = 0.0f;
            loud.update(p);

            // Bemenet: 10.0 amplitúdójú szinusz.
            // A kimenet le lesz vágva a küszöbre: 2.0!
            std::vector<float> L = sine(1000.0, 10.0, 19200, sr), R = L;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 256);

            float maxVal = 0.0f;
            for (size_t i = 8192; i < L.size(); ++i) maxVal = std::max(maxVal, std::abs(L[i]));

            CHECK(loud.isClipping() && std::abs(maxVal - 2.0f) <= 0.05f,
                  "Specifikus teszt B [FFT clip küszöb Flat]: mért csúcs %.2f levágva pontosan 2.00-ra",
                  maxVal);

            // ISO 226:2003 görbe -30 dB mellett:
            // -30 dB hangerőnél az erősítés 50 Hz-en -17.87 dB (~0.128), a minimum pedig ~0.042 (-27.5 dB).
            // Régi küszöb: maxVal ~ 0.128.
            // Új küszöb: sqrt(min * max) = sqrt(0.042 * 0.128) = 0.0733.
            p.loudStd = 1;               // ISO 226:2003
            p.loudVolumeDb = -30.0f;     // -30 dB
            p.loudHclip = 1;
            p.loudHclipRangeDb = 0.0f;   // 0 dB térköz -> küszöb = sqrt(min*max) = 0.0733
            loud.update(p);

            // Bemenet: 50 Hz-es szinusz 0.80 amplitúdóval.
            // 50 Hz-en a kompenzáció erősítése ~0.128 -> vágás nélkül a kimeneti csúcs: 0.80 * 0.128 = 0.102.
            // A régi kódnál (küszöb = max ~0.128): 0.102 < 0.128 -> NINCS vágás, kimenet csúcsa = 0.102, isClipping() = false!
            // Az új kódnál (küszöb = sqrt(min*max) = 0.0733): 0.102 > 0.0733 -> VAN vágás, kimenet csúcsa = 0.0733, isClipping() = true!
            std::vector<float> L2 = sine(50.0, 0.8, 38400, sr), R2 = L2;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L2, R2, 256);

            float maxVal2 = 0.0f;
            for (size_t i = 8192; i < L2.size(); ++i) maxVal2 = std::max(maxVal2, std::abs(L2[i]));

            CHECK(loud.isClipping() && maxVal2 <= 0.076f && maxVal2 >= 0.071f,
                  "Specifikus teszt B [FFT clip küszöb sqrt(min*max)]: mért csúcs %.4f levágva sqrt(min*max)=0.0733-ra (javítás előtt 0.102 maradt volna)",
                  maxVal2);
        }

        // 4d. Specifikus teszt C: Felső polc (HISHELF) tartományának válasza IIR módban (freqs_[n-2] felett, az fmax-on belül)
        {
            ee::Loudness loudIir;
            loudIir.setSampleRate(48000);
            ParamData p = transparentParams();
            p.set(kFlagLoudness, true);
            p.loudStd = 1;               // ISO 226:2003
            p.loudMode = 0;              // IIR mód
            p.loudApprox = 2;            // Normal (32 szűrő, alapérték: freqs_[30] ~ 11459 Hz, fmax = 12719 Hz)
            p.loudVolumeDb = -30.0f;
            loudIir.update(p);

            // A legfelső (HISHELF) szűrő sávja (12000 Hz: freqs_[30] ~ 11459 Hz felett, fmax = 12719 Hz alatt)
            const double exp12k = computeVendorRefDb(lsp::iso226_2003_curve, -30.0, 12000.0);
            std::vector<float> L = sine(12000.0, 0.1, 96000, sr), R = L;
            runBlocks([&](float* l, float* r, size_t m) { loudIir.process(l, r, m); }, L, R, 512);
            const double meas12k = 20.0 * std::log10(toneAmp(L, 48000, 12000.0, sr) / 0.1);
            const double diff12k = std::abs(meas12k - exp12k);

            CHECK(diff12k <= 1.00,
                  "Specifikus teszt C [Felső polc sáv, ISO 226:2003, 12 kHz]: várt %+.2f dB, mért %+.2f dB (eltérés %.2f dB <= 1.00 dB)",
                  exp12k, meas12k, diff12k);
        }
    }

    // 5. CPU-mérés: 48 kHz, 128 mintás blokk, minden IIR-fokozat és FFT-méret (10 másodperc sztereó hang).
    //    A mért érték gépfüggő (a megosztott CI-gépeken többszöröse az asztali gépének), ezért a teszt csak azt
    //    követeli meg, hogy a feldolgozás valós időnél gyorsabb legyen; a százalék tájékoztató.
    {
        const size_t totalSamples = 480000; // 10.0 másodperc
        const size_t blk = 128;
        const double durationSec = static_cast<double>(totalSamples) / sr;

        struct CpuCase {
            int mode;
            int approx;
            const char* name;
        };
        const CpuCase cases[] = {
            { 0, 0, "IIR Fastest (16 szűrő, slope 1)" },
            { 0, 1, "IIR Low (24 szűrő, slope 2)" },
            { 0, 2, "IIR Normal (32 szűrő, slope 3, alapérték)" },
            { 0, 3, "IIR High (48 szűrő, slope 4)" },
            { 0, 4, "IIR Best (64 szűrő, slope 5)" },
            { 1, 0, "FFT 256" },
            { 2, 0, "FFT 512" },
            { 3, 0, "FFT 1024" },
            { 4, 0, "FFT 2048" },
            { 5, 0, "FFT 4096 (EasyEffects alapérték)" },
            { 6, 0, "FFT 8192" },
            { 7, 0, "FFT 16384 (Maximális felbontás)" }
        };

        std::vector<float> origL = sine(440.0, 0.2, totalSamples, sr);
        std::vector<float> origR = origL;

        for (const auto& c : cases) {
            ee::Loudness loud;
            loud.setSampleRate(48000);
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudMode = c.mode;
            d.loudApprox = c.approx;
            d.loudStd = 1;
            d.loudVolumeDb = -20.0f;
            loud.update(d);

            std::vector<float> L = origL, R = origR;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, blk);

            L = origL; R = origR;
            const auto t0 = std::chrono::high_resolution_clock::now();
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, blk);
            const auto t1 = std::chrono::high_resolution_clock::now();

            const double elapsedUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
            const double elapsedSec = elapsedUs / 1e6;
            const double cpuPercent = (elapsedSec / durationSec) * 100.0;

            CHECK(cpuPercent < 100.0,
                  "CPU-mérés [48 kHz, blokk 128, %s]: %.2f ms / %.1f s -> %.2f %% RT (valós időnél gyorsabb)",
                  c.name, elapsedSec * 1000.0, durationSec, cpuPercent);
        }
    }

    // 6. Bemeneti és kimeneti hangerő kioltás
    {
        ee::Loudness loud;
        loud.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagLoudness, true);
        d.loudVolumeDb = 0.0f;
        d.loudInputDb = 3.0f;
        d.loudOutputDb = -3.0f;
        loud.update(d);

        std::vector<float> L = sine(1000.0, 0.2, 96000, sr), R = L;
        runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 512);
        const double g = 20.0 * std::log10(toneAmp(L, 48000, 1000.0, sr) / 0.2);
        CHECK(std::abs(g) < 0.2, "Input +3 dB és Output -3 dB kioltja egymást: eredő %.2f dB", g);
    }

    // 7. Mintavételi frekvenciák (44.1, 48, 88.2, 96, 192 kHz)
    {
        const uint32_t rates[5] = { 44100, 48000, 88200, 96000, 192000 };
        bool allOk = true;
        for (uint32_t testSr : rates) {
            ee::Loudness loud;
            loud.setSampleRate(testSr);
            ParamData d = transparentParams();
            d.set(kFlagLoudness, true);
            d.loudVolumeDb = -20.0f;
            loud.update(d);

            std::vector<float> L = sine(100.0, 0.2, testSr, static_cast<double>(testSr)), R = L;
            runBlocks([&](float* l, float* r, size_t m) { loud.process(l, r, m); }, L, R, 256);
            for (float v : L) {
                if (!std::isfinite(v)) { allOk = false; break; }
            }
        }
        CHECK(allOk, "Mintavételi frekvenciák (44.1 / 48 / 88.2 / 96 / 192 kHz) stabilak, véges kimenet");
    }

    // 8. Teljes lánc integráció: kikapcsolva bitpontos regresszió
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(48000);
        ParamData d = transparentParams();
        chain.applyParamsRT(d);

        std::vector<float> L = sine(440.0, 0.5, 96000, sr), R = L;
        std::vector<float> L0 = L, R0 = R;
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 512);
        CHECK(L == L0 && R == R0, "Loudness kikapcsolva: a teljes lánc bitpontosan érintetlen marad");
    }

    // 9. Teljes lánc A/B teszt késleltetés-illesztéssel
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagLoudness, true);
        d.loudMode = 7; // FFT 16384 mód
        d.loudVolumeDb = -20.0f;
        d.loudCompare = 1; // A/B összehasonlítás: az eredeti ág szól
        chain.applyParamsRT(d);

        std::vector<float> L = sine(1000.0, 0.3, 96000, sr), R = L;
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 512);

        const double g = 20.0 * std::log10(toneAmp(L, 48000, 1000.0, sr) / 0.3);
        CHECK(std::abs(g - (-20.0)) < 1.0, "Loudness A/B összehasonlítás: a feldolgozott szinthez (-20 dB) kiegyenlített eredeti jel szól (%.2f dB)", g);
    }

    // 10. Paraméterblokk v12 -> v13 visszafelé kompatibilitás (loadParamBytes)
    {
        std::vector<uint8_t> v12Bytes(kParamSizeV12, 0);
        ParamData v12Origin{};
        v12Origin.preampDb = 4.25f;
        v12Origin.set(kFlagEq, true);
        v12Origin.set(kFlagLimiter, true);
        v12Origin.limThresholdDb = -3.5f;
        v12Origin.ditherMode = 1;
        v12Origin.chDelayMs[0] = 1.2f;
        std::memcpy(v12Bytes.data(), &v12Origin, kParamSizeV12);

        ParamData loaded{};
        const bool ok = loadParamBytes(reinterpret_cast<const char*>(v12Bytes.data()), v12Bytes.size(), 12, kParamSizeV12, loaded);
        CHECK(ok, "loadParamBytes sikeresen betöltötte a valódi v12-es paraméterblokkot");
        CHECK(loaded.preampDb == 4.25f && loaded.has(kFlagEq) && loaded.has(kFlagLimiter) &&
              loaded.limThresholdDb == -3.5f && loaded.ditherMode == 1 && loaded.chDelayMs[0] == 1.2f,
              "v12 régi mezők épek és változatlanok maradtak a betöltés után");
        CHECK(!loaded.has(kFlagLoudness) && loaded.loudVolumeDb == 0.0f && loaded.loudInputDb == 0.0f &&
              loaded.loudOutputDb == 0.0f && loaded.loudStd == 1 && loaded.loudMode == 5 &&
              loaded.loudApprox == 2 &&
              loaded.loudHclip == 0 && loaded.loudHclipRangeDb == 6.0f && loaded.loudCompare == 0,
              "v12 betöltésekor az új Loudness mezők alapértéken vannak (Loudness kikapcsolva, std=1, mode=5, approx=2, hclipRange=6)");
    }

    testLoudnessSampleRateScaling();
}


static void testStereoTools() {
    std::printf("\n--- Stereo Tools (Calf stereo_audio_module, EasyEffects modell) ---\n");
    const double sr = 48000.0;

    // 1. Késleltetés ellenőrzése (Zero Latency)
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        st.update(d);
        st.settle();
        CHECK(st.latency() == 0, "Stereo Tools statikus késleltetése pontosan 0 minta (Zero Latency)");
    }

    // 2. Balansz tesztek: balance-in és balance-out (-1, -0.5, +0.5, +1)
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);

        // balance-in (-1, -0.5, +0.5, +1)
        // formula: L *= (1 - max(0, b_in)), R *= (1 + min(0, b_in))
        const float inVals[] = { -1.0f, -0.5f, 0.5f, 1.0f };
        const float expInL[] = {  1.0f,  1.0f, 0.5f, 0.0f };
        const float expInR[] = {  0.0f,  0.5f, 1.0f, 1.0f };
        for (int i = 0; i < 4; ++i) {
            d.stBalanceIn = inVals[i];
            d.stBalanceOut = 0.0f;
            st.update(d);
            st.settle();
            std::vector<float> L = { 1.0f }, R = { 1.0f };
            st.process(L.data(), R.data(), 1);
            CHECK(std::abs(L[0] - expInL[i]) < 1e-5f && std::abs(R[0] - expInR[i]) < 1e-5f,
                  "balance-in = %+.1f: L = %.2f, R = %.2f (várt %.2f, %.2f)",
                  inVals[i], L[0], R[0], expInL[i], expInR[i]);
        }

        // balance-out (-1, -0.5, +0.5, +1)
        // formula: L *= (1 - max(0, b_out)), R *= (1 + min(0, b_out))
        d.stBalanceIn = 0.0f;
        const float outVals[] = { -1.0f, -0.5f, 0.5f, 1.0f };
        const float expOutL[] = {  1.0f,  1.0f, 0.5f, 0.0f };
        const float expOutR[] = {  0.0f,  0.5f, 1.0f, 1.0f };
        for (int i = 0; i < 4; ++i) {
            d.stBalanceOut = outVals[i];
            st.update(d);
            st.settle();
            std::vector<float> L = { 1.0f }, R = { 1.0f };
            st.process(L.data(), R.data(), 1);
            CHECK(std::abs(L[0] - expOutL[i]) < 1e-5f && std::abs(R[0] - expOutR[i]) < 1e-5f,
                  "balance-out = %+.1f: L = %.2f, R = %.2f (várt %.2f, %.2f)",
                  outVals[i], L[0], R[0], expOutL[i], expOutR[i]);
        }
    }

    // 3. sbal és mpan tesztek (-1, -0.5, +0.5, +1)
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stMode = 0; // LR > LR

        // sbal vizsgálata tiszta Side jelen: L = 1.0, R = -1.0 -> m = 0, s = 1.0
        // formula: l = s * min(1, 2 - (1+sbal)), r = -s * min(1, 1+sbal)
        const float sbalVals[] = { -1.0f, -0.5f,  0.5f,  1.0f };
        const float expSbL[]   = {  1.0f,  1.0f,  0.5f,  0.0f };
        const float expSbR[]   = {  0.0f, -0.5f, -1.0f, -1.0f };
        for (int i = 0; i < 4; ++i) {
            d.stSbal = sbalVals[i];
            d.stMpan = 0.0f;
            st.update(d);
            st.settle();
            std::vector<float> L = { 1.0f }, R = { -1.0f };
            st.process(L.data(), R.data(), 1);
            CHECK(std::abs(L[0] - expSbL[i]) < 1e-5f && std::abs(R[0] - expSbR[i]) < 1e-5f,
                  "sbal = %+.1f (tiszta Side bemenet): L = %.2f, R = %.2f (várt %.2f, %.2f)",
                  sbalVals[i], L[0], R[0], expSbL[i], expSbR[i]);
        }

        // mpan vizsgálata tiszta Mid jelen: L = 1.0, R = 1.0 -> m = 1.0, s = 0
        // formula: l = m * min(1, 2 - (1+mpan)), r = m * min(1, 1+mpan)
        d.stSbal = 0.0f;
        const float mpanVals[] = { -1.0f, -0.5f, 0.5f, 1.0f };
        const float expMpL[]   = {  1.0f,  1.0f, 0.5f, 0.0f };
        const float expMpR[]   = {  0.0f,  0.5f, 1.0f, 1.0f };
        for (int i = 0; i < 4; ++i) {
            d.stMpan = mpanVals[i];
            st.update(d);
            st.settle();
            std::vector<float> L = { 1.0f }, R = { 1.0f };
            st.process(L.data(), R.data(), 1);
            CHECK(std::abs(L[0] - expMpL[i]) < 1e-5f && std::abs(R[0] - expMpR[i]) < 1e-5f,
                  "mpan = %+.1f (tiszta Mid bemenet): L = %.2f, R = %.2f (várt %.2f, %.2f)",
                  mpanVals[i], L[0], R[0], expMpL[i], expMpR[i]);
        }
    }

    // 4. slev és mlev tesztek (±6.02 dB -> x2.0 / x0.5)
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stMode = 0; // LR > LR

        // mlev +6 dB (x2.0) és -6 dB (x0.5) tiszta Mid jelen (L=1.0, R=1.0)
        d.stMlevDb = 6.0205999f;
        st.update(d);
        st.settle();
        std::vector<float> L = { 1.0f }, R = { 1.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 2.0f) < 1e-4f && std::abs(R[0] - 2.0f) < 1e-4f,
              "mlev = +6 dB: Mid szint megduplázva (L = %.2f, R = %.2f, várt 2.00)", L[0], R[0]);

        d.stMlevDb = -6.0205999f;
        st.update(d);
        st.settle();
        L = { 1.0f }; R = { 1.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.5f) < 1e-4f && std::abs(R[0] - 0.5f) < 1e-4f,
              "mlev = -6 dB: Mid szint felezve (L = %.2f, R = %.2f, várt 0.50)", L[0], R[0]);

        d.stMlevDb = 0.0f;

        // slev +6 dB (x2.0) és -6 dB (x0.5) tiszta Side jelen (L=1.0, R=-1.0)
        d.stSlevDb = 6.0205999f;
        st.update(d);
        st.settle();
        L = { 1.0f }; R = { -1.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 2.0f) < 1e-4f && std::abs(R[0] - (-2.0f)) < 1e-4f,
              "slev = +6 dB: Side szint megduplázva (L = %.2f, R = %.2f, várt 2.00, -2.00)", L[0], R[0]);

        d.stSlevDb = -6.0205999f;
        st.update(d);
        st.settle();
        L = { 1.0f }; R = { -1.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.5f) < 1e-4f && std::abs(R[0] - (-0.5f)) < 1e-4f,
              "slev = -6 dB: Side szint felezve (L = %.2f, R = %.2f, várt 0.50, -0.50)", L[0], R[0]);
    }

    // 5. Mind a 7 mód (0..6) ismert bemenetekkel és Calf-képlet szerinti várt értékekkel
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);

        // Bemenet minden módhoz: L = 0.80, R = 0.20
        const float inL = 0.80f, inR = 0.20f;

        // Mode 0: LR > LR -> m = 0.5, s = 0.3 -> l = m + s = 0.80, r = m - s = 0.20
        d.stMode = 0;
        st.update(d);
        st.settle();
        std::vector<float> L = { inL }, R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.80f) < 1e-5f && std::abs(R[0] - 0.20f) < 1e-5f,
              "Mode 0 (LR > LR): átmenő sztereó (L = 0.80, R = 0.20)");

        // Mode 1: LR > MS -> L' = (L+R)*0.5 = 0.50 (Mid), R' = (L-R)*0.5 = 0.30 (Side)
        d.stMode = 1;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.50f) < 1e-5f && std::abs(R[0] - 0.30f) < 1e-5f,
              "Mode 1 (LR > MS): Mid = 0.50, Side = 0.30 (várt 0.50, 0.30)");

        // Mode 2: MS > LR -> bemenet Mid = 0.50, Side = 0.30 -> L' = M+S = 0.80, R' = M-S = 0.20
        d.stMode = 2;
        st.update(d);
        st.settle();
        L = { 0.50f }; R = { 0.30f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.80f) < 1e-5f && std::abs(R[0] - 0.20f) < 1e-5f,
              "Mode 2 (MS > LR): visszaállítás L = 0.80, R = 0.20 (várt 0.80, 0.20)");

        // Mode 3: LR > LL -> mindkét kimeneten L (0.80, 0.80)
        d.stMode = 3;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.80f) < 1e-5f && std::abs(R[0] - 0.80f) < 1e-5f,
              "Mode 3 (LR > LL): mindkét kimeneten L (várt 0.80, 0.80)");

        // Mode 4: LR > RR -> mindkét kimeneten R (0.20, 0.20)
        d.stMode = 4;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.20f) < 1e-5f && std::abs(R[0] - 0.20f) < 1e-5f,
              "Mode 4 (LR > RR): mindkét kimeneten R (várt 0.20, 0.20)");

        // Mode 5: LR > L+R -> monó összeg L' = R' = (0.80 + 0.20)*0.5 = 0.50
        d.stMode = 5;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.50f) < 1e-5f && std::abs(R[0] - 0.50f) < 1e-5f,
              "Mode 5 (LR > L+R): monó összeg (várt 0.50, 0.50)");

        // Mode 6: LR > RL -> felcserélt csatornák: L' = 0.20, R' = 0.80
        d.stMode = 6;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.20f) < 1e-5f && std::abs(R[0] - 0.80f) < 1e-5f,
              "Mode 6 (LR > RL): csatornacsere (várt 0.20, 0.80)");

        // LR > MS majd MS > LR oda-vissza láncolás (tetszőleges aszimmetrikus jelekre)
        ee::StereoTools stEnc, stDec;
        stEnc.setSampleRate(48000);
        stDec.setSampleRate(48000);
        ParamData dEnc = transparentParams();
        dEnc.set(kFlagStereoTools, true);
        dEnc.stMode = 1; // LR > MS
        stEnc.update(dEnc);
        stEnc.settle();
        ParamData dDec = transparentParams();
        dDec.set(kFlagStereoTools, true);
        dDec.stMode = 2; // MS > LR
        stDec.update(dDec);
        stDec.settle();

        std::vector<float> origL = { 0.7314f, -0.4289f, 0.1234f, -0.9876f };
        std::vector<float> origR = { -0.1982f, 0.6543f, -0.5678f, 0.4321f };
        std::vector<float> chainL = origL, chainR = origR;
        stEnc.process(chainL.data(), chainR.data(), chainL.size());
        stDec.process(chainL.data(), chainR.data(), chainL.size());
        float maxErr = 0.0f;
        for (size_t i = 0; i < origL.size(); ++i) {
            maxErr = std::max(maxErr, std::abs(chainL[i] - origL[i]));
            maxErr = std::max(maxErr, std::abs(chainR[i] - origR[i]));
        }
        CHECK(maxErr < 1e-6f,
              "LR > MS -> MS > LR oda-vissza: bitre visszaadja az eredeti sztereó jelet (max hiba %e)", maxErr);
    }

    // 6. mutel, muter, phasel, phaser külön-külön vizsgálva
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);

        const float inL = 0.60f, inR = 0.80f;

        // mutel külön
        d.stMutel = 1; d.stMuter = 0; d.stPhasel = 0; d.stPhaser = 0;
        st.update(d);
        st.settle();
        std::vector<float> L = { inL }, R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(L[0] == 0.0f && std::abs(R[0] - inR) < 1e-5f, "mutel külön: L = 0.00, R = 0.80 változatlan");

        // muter külön
        d.stMutel = 0; d.stMuter = 1; d.stPhasel = 0; d.stPhaser = 0;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - inL) < 1e-5f && R[0] == 0.0f, "muter külön: L = 0.60 változatlan, R = 0.00");

        // phasel külön
        d.stMutel = 0; d.stMuter = 0; d.stPhasel = 1; d.stPhaser = 0;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - (-inL)) < 1e-5f && std::abs(R[0] - inR) < 1e-5f,
              "phasel külön: L = -0.60 fordított, R = +0.80 változatlan");

        // phaser külön
        d.stMutel = 0; d.stMuter = 0; d.stPhasel = 0; d.stPhaser = 1;
        st.update(d);
        st.settle();
        L = { inL }; R = { inR };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - inL) < 1e-5f && std::abs(R[0] - (-inR)) < 1e-5f,
              "phaser külön: L = +0.60 változatlan, R = -0.80 fordított");
    }

    // 7. Softclip: sc-level 1 és 10 mellett túlvezérelt jelre a Calf atan-képlet szerinti érték
    // Calf: _inv_atan_shape = 1.0f / std::atan(sc_level); out = _inv_atan_shape * std::atan(in * sc_level);
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stSoftclip = 1;

        const float testIn = 10.0f;

        // sc_level = 1.0f
        d.stScLevel = 1.0f;
        st.update(d);
        st.settle();
        const float exp1 = (1.0f / std::atan(1.0f)) * std::atan(testIn * 1.0f);
        std::vector<float> L = { testIn }, R = { testIn };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - exp1) < 1e-4f && std::abs(R[0] - exp1) < 1e-4f,
              "Softclip (sc-level = 1): in=%.1f -> várt %.4f, mért %.4f", testIn, exp1, L[0]);

        // sc_level = 10.0f
        d.stScLevel = 10.0f;
        st.update(d);
        st.settle();
        const float exp10 = (1.0f / std::atan(10.0f)) * std::atan(testIn * 10.0f);
        L = { testIn }; R = { testIn };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - exp10) < 1e-4f && std::abs(R[0] - exp10) < 1e-4f,
              "Softclip (sc-level = 10): in=%.1f -> várt %.4f, mért %.4f", testIn, exp10, L[0]);
    }

    // 8. Dry / Wet esetek: dry -100 dB -> pontosan 0; dry 0 dB + wet -100 dB -> eredeti; vegyes
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stMode = 6; // Flip: L és R felcserélése

        // A) dry <= -100 dB -> pontosan 0.0f dry ág, csak a wet szól
        d.stWetDb = 0.0f;
        d.stDryDb = -100.0f;
        st.update(d);
        st.settle();
        std::vector<float> L = { 1.0f }, R = { 0.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(L[0] == 0.0f && std::abs(R[0] - 1.0f) < 1e-5f,
              "Dry <= -100 dB: dry ág szigorúan 0.00, csak wet szól (mért L=%.2f, R=%.2f)", L[0], R[0]);

        // B) dry = 0 dB + wet <= -100 dB -> pontosan a bemeneti erősítés utáni eredeti jel
        d.stWetDb = -100.0f;
        d.stDryDb = 0.0f;
        d.stInputGainDb = 0.0f;
        st.update(d);
        st.settle();
        L = { 0.70f }; R = { 0.30f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.70f) < 1e-5f && std::abs(R[0] - 0.30f) < 1e-5f,
              "Dry 0 dB + Wet -100 dB: flip ellenére pontosan az eredeti jel jelenik meg (L=%.2f, R=%.2f)", L[0], R[0]);

        // B2) dry 0 dB + wet <= -100 dB bemeneti erősítéssel (+6.02 dB -> x2.0)
        d.stInputGainDb = 6.0205999f;
        st.update(d);
        st.settle();
        L = { 0.70f }; R = { 0.30f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 1.40f) < 1e-4f && std::abs(R[0] - 0.60f) < 1e-4f,
              "Dry 0 dB + Wet -100 dB + inGain (+6 dB): a dry ág megkapja az inGain-t (L=%.2f, R=%.2f, várt 1.40, 0.60)", L[0], R[0]);
        d.stInputGainDb = 0.0f;

        // C) Vegyes eset: dry = -6.02 dB (0.5), wet = -6.02 dB (0.5)
        d.stWetDb = -6.0205999f;
        d.stDryDb = -6.0205999f;
        st.update(d);
        st.settle();
        L = { 1.0f }; R = { 0.0f };
        st.process(L.data(), R.data(), 1);
        // L = wet*0 + dry*1 = 0.5, R = wet*1 + dry*0 = 0.5
        CHECK(std::abs(L[0] - 0.50f) < 1e-4f && std::abs(R[0] - 0.50f) < 1e-4f,
              "Vegyes Dry/Wet (50%% dry + 50%% wet): L = 0.50, R = 0.50 (mért %.2f, %.2f)", L[0], R[0]);
    }

    // 9. Erősítések sorrendje: input-gain hat a dry ágra, output-gain a keverés után
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stMode = 6; // Flip (L <-> R)
        d.stInputGainDb = 6.0205999f;   // inGain = 2.0
        d.stDryDb = -6.0205999f;        // dry = 0.5
        d.stWetDb = -6.0205999f;        // wet = 0.5
        d.stOutputGainDb = 9.542425f;   // outGain = 3.0 (20*log10(3) ~ 9.542425 dB)
        st.update(d);
        st.settle();

        // Bemenet: L = 1.0, R = 0.0
        // inGain után: L = 2.0, R = 0.0
        // Calf flip: L_wet = 0.0, R_wet = 2.0
        // Dry ág: L_dry = 2.0, R_dry = 0.0
        // Mix: L_mix = 0.5*0.0 + 0.5*2.0 = 1.0; R_mix = 0.5*2.0 + 0.5*0.0 = 1.0
        // outGain után: L_out = 1.0 * 3.0 = 3.0; R_out = 1.0 * 3.0 = 3.0
        std::vector<float> L = { 1.0f }, R = { 0.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 3.0f) < 1e-4f && std::abs(R[0] - 3.0f) < 1e-4f,
              "Erősítési sorrend (inGain x2 -> dry/wet 50/50 -> outGain x3): L = %.2f, R = %.2f (várt 3.00, 3.00)", L[0], R[0]);
    }

    // 10. Sztereó bázis (Stereo Base)
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);

        // stereo_base = +1.0: L' = L + sb*L - sb*R, R' = R + sb*R - sb*L
        // L=1, R=0 esetén: L' = 2.0, R' = -1.0
        d.stStereoBase = 1.0f;
        st.update(d);
        st.settle();
        std::vector<float> L = { 1.0f }, R = { 0.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 2.0f) < 1e-5f && std::abs(R[0] - (-1.0f)) < 1e-5f,
              "stereo-base = +1.0: szélesítés (L: 2.00, R: -1.00)");

        // stereo_base = -1.0: sb < 0 -> sb *= 0.5 (-0.5) -> L' = 0.5, R' = 0.5 (monó)
        d.stStereoBase = -1.0f;
        st.update(d);
        st.settle();
        L = { 1.0f }; R = { 0.0f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - 0.5f) < 1e-5f && std::abs(R[0] - 0.5f) < 1e-5f,
              "stereo-base = -1.0: monóba húzás (L = 0.50, R = 0.50)");
    }

    // 11. Sztereó fáziselforgatás (Stereo Phase) sin/cos forgatás
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);

        // 90 fok: cos(90) = 0, sin(90) = 1 -> L' = -R, R' = L
        d.stStereoPhase = 90.0f;
        st.update(d);
        st.settle();
        std::vector<float> L = { 0.6f }, R = { 0.4f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - (-0.4f)) < 1e-4f && std::abs(R[0] - 0.6f) < 1e-4f,
              "stereo-phase = 90 fok: L' = -R (-0.40), R' = L (+0.60)");

        // 180 fok: cos(180) = -1, sin(180) = 0 -> L' = -L, R' = -R
        d.stStereoPhase = 180.0f;
        st.update(d);
        st.settle();
        L = { 0.6f }; R = { 0.4f };
        st.process(L.data(), R.data(), 1);
        CHECK(std::abs(L[0] - (-0.6f)) < 1e-4f && std::abs(R[0] - (-0.4f)) < 1e-4f,
              "stereo-phase = 180 fok: mindkét csatorna megfordítva (L' = -0.60, R' = -0.40)");
    }

    // 12. NaN és ±Inf minden új mezőre a sanitizeParams-ban
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float pinf = std::numeric_limits<float>::infinity();
        const float ninf = -std::numeric_limits<float>::infinity();

        // Teszt A: NaN minden lebegőpontos mezőre -> visszaállnak az alapértékre
        {
            ParamData d{};
            d.stInputGainDb = qnan;
            d.stOutputGainDb = qnan;
            d.stBalanceIn = qnan;
            d.stBalanceOut = qnan;
            d.stSlevDb = qnan;
            d.stSbal = qnan;
            d.stMlevDb = qnan;
            d.stMpan = qnan;
            d.stStereoBase = qnan;
            d.stDelayMs = qnan;
            d.stScLevel = qnan;
            d.stStereoPhase = qnan;
            d.stDryDb = qnan;
            d.stWetDb = qnan;

            sanitizeParams(d);

            CHECK(d.stInputGainDb == 0.0f && d.stOutputGainDb == 0.0f &&
                  d.stBalanceIn == 0.0f && d.stBalanceOut == 0.0f &&
                  d.stSlevDb == 0.0f && d.stSbal == 0.0f &&
                  d.stMlevDb == 0.0f && d.stMpan == 0.0f &&
                  d.stStereoBase == 0.0f && d.stDelayMs == 0.0f &&
                  d.stScLevel == 1.0f && d.stStereoPhase == 0.0f &&
                  d.stDryDb == -100.0f && d.stWetDb == 0.0f,
                  "sanitizeParams: NaN minden új float mezőre -> pontos alapértékek");
        }

        // Teszt B: +Inf minden lebegőpontos mezőre -> felső korlátra zárulnak
        {
            ParamData d{};
            d.stInputGainDb = pinf;
            d.stOutputGainDb = pinf;
            d.stBalanceIn = pinf;
            d.stBalanceOut = pinf;
            d.stSlevDb = pinf;
            d.stSbal = pinf;
            d.stMlevDb = pinf;
            d.stMpan = pinf;
            d.stStereoBase = pinf;
            d.stDelayMs = pinf;
            d.stScLevel = pinf;
            d.stStereoPhase = pinf;
            d.stDryDb = pinf;
            d.stWetDb = pinf;

            sanitizeParams(d);

            CHECK(d.stInputGainDb == 36.0f && d.stOutputGainDb == 36.0f &&
                  d.stBalanceIn == 1.0f && d.stBalanceOut == 1.0f &&
                  d.stSlevDb == 36.0f && d.stSbal == 1.0f &&
                  d.stMlevDb == 36.0f && d.stMpan == 1.0f &&
                  d.stStereoBase == 1.0f && d.stDelayMs == 20.0f &&
                  d.stScLevel == 100.0f && d.stStereoPhase == 360.0f &&
                  d.stDryDb == 20.0f && d.stWetDb == 20.0f,
                  "sanitizeParams: +Inf minden új float mezőre -> felső határokra vágva");
        }

        // Teszt C: -Inf minden lebegőpontos mezőre -> alsó korlátra zárulnak
        {
            ParamData d{};
            d.stInputGainDb = ninf;
            d.stOutputGainDb = ninf;
            d.stBalanceIn = ninf;
            d.stBalanceOut = ninf;
            d.stSlevDb = ninf;
            d.stSbal = ninf;
            d.stMlevDb = ninf;
            d.stMpan = ninf;
            d.stStereoBase = ninf;
            d.stDelayMs = ninf;
            d.stScLevel = ninf;
            d.stStereoPhase = ninf;
            d.stDryDb = ninf;
            d.stWetDb = ninf;

            sanitizeParams(d);

            CHECK(d.stInputGainDb == -36.0f && d.stOutputGainDb == -36.0f &&
                  d.stBalanceIn == -1.0f && d.stBalanceOut == -1.0f &&
                  d.stSlevDb == -36.0f && d.stSbal == -1.0f &&
                  d.stMlevDb == -36.0f && d.stMpan == -1.0f &&
                  d.stStereoBase == -1.0f && d.stDelayMs == -20.0f &&
                  d.stScLevel == 1.0f && d.stStereoPhase == 0.0f &&
                  d.stDryDb == -100.0f && d.stWetDb == -100.0f,
                  "sanitizeParams: -Inf minden új float mezőre -> alsó határokra vágva");
        }

        // Teszt D: Egész típusú mezők (int32_t) határai: softclip, mute, phase, mode, compare
        {
            ParamData d{};
            d.stSoftclip = 42;
            d.stMutel = -5;
            d.stMuter = 10;
            d.stPhasel = -100;
            d.stPhaser = 99;
            d.stMode = 77;
            d.stCompare = 12;

            sanitizeParams(d);

            CHECK(d.stSoftclip == 1 && d.stMutel == 0 && d.stMuter == 1 &&
                  d.stPhasel == 0 && d.stPhaser == 1 && d.stMode == 6 && d.stCompare == 1,
                  "sanitizeParams: out-of-range int32 mezők helyesen [0, 1] és [0, 6] tartományra korlátozva");
        }
    }

    // 13. Mintavételi frekvenciák (44.1, 48, 88.2, 96, 192 kHz): véges kimenet ÉS Calf delay helyessége
    {
        const uint32_t rates[] = { 44100, 48000, 88200, 96000, 192000 };
        for (uint32_t r : rates) {
            ee::StereoTools st;
            st.setSampleRate(r);
            ParamData d = transparentParams();
            d.set(kFlagStereoTools, true);
            d.stDelayMs = 10.0f; // +10.0 ms delay a jobb csatornára
            st.update(d);
            st.settle();

            // Calf delay képlet:
            // nbuf = (int)(r * 0.010); nbuf -= nbuf % 2;
            // tényleges késleltetés a jobb csatornán: nbuf / 2 minta
            int nbuf = static_cast<int>(r * (10.0f / 1000.0f));
            nbuf -= nbuf % 2;
            const size_t expectedDelay = static_cast<size_t>(nbuf / 2);

            const size_t bufferLen = 2500;
            std::vector<float> L(bufferLen, 0.0f), R(bufferLen, 0.0f);
            L[0] = 1.0f;
            R[0] = 1.0f;
            st.process(L.data(), R.data(), bufferLen);

            bool allFinite = true;
            for (size_t i = 0; i < bufferLen; ++i) {
                if (!std::isfinite(L[i]) || !std::isfinite(R[i])) allFinite = false;
            }
            CHECK(allFinite, "Mintavételi frekvencia %u Hz: minden minta véges", r);

            // Bal csatorna azonnal kimegy a 0. mintán
            CHECK(std::abs(L[0] - 1.0f) < 1e-5f, "Mintavételi frekvencia %u Hz: bal csatorna L[0] = 1.00", r);

            // Jobb csatorna csúcsa pontosan expectedDelay indexnél van
            size_t rPeakIdx = 0;
            float rPeakVal = 0.0f;
            for (size_t i = 0; i < bufferLen; ++i) {
                if (R[i] > rPeakVal) {
                    rPeakVal = R[i];
                    rPeakIdx = i;
                }
            }
            CHECK(rPeakIdx == expectedDelay && std::abs(rPeakVal - 1.0f) < 1e-5f,
                  "Mintavételi frekvencia %u Hz: Calf delay várt %zu minta (mért %zu minta, érték %.2f)",
                  r, expectedDelay, rPeakIdx, rPeakVal);
        }
    }

    // 14. Kikapcsolva bitpontos átlátszóság és néma bemenetre csend
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.applyParamsRT(transparentParams());
        std::vector<float> L = sine(1000.0, 0.5, 4800, sr), R = L;
        std::vector<float> L0 = L, R0 = R;
        chain.process(L.data(), R.data(), L.size());
        CHECK(L == L0 && R == R0, "Stereo Tools kikapcsolva: a teljes lánc bitpontosan érintetlen marad");

        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        chain.applyParamsRT(d);
        std::vector<float> Lsilent(512, 0.0f), Rsilent(512, 0.0f);
        chain.process(Lsilent.data(), Rsilent.data(), 512);
        float maxSilent = 0.0f;
        for (size_t i = 0; i < 512; ++i) {
            maxSilent = std::max(maxSilent, std::max(std::abs(Lsilent[i]), std::abs(Rsilent[i])));
        }
        CHECK(maxSilent == 0.0f, "Stereo Tools bekapcsolva néma bemenetre a kimenet bit-pontosan 0 marad");
    }

    // 15. Túlvezérelt bemenet stabilitás
    {
        ee::StereoTools st;
        st.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        st.update(d);
        st.settle();
        std::vector<float> Lov = sine(100.0, 50.0, 4800, sr), Rov = Lov;
        st.process(Lov.data(), Rov.data(), Lov.size());
        bool allFinite = true;
        for (size_t i = 0; i < Lov.size(); ++i) {
            if (!std::isfinite(Lov[i]) || !std::isfinite(Rov[i])) allFinite = false;
        }
        CHECK(allFinite, "Túlvezérelt jelre (50.0) a kimenet véges és stabil marad");
    }

    // 16. Kattanásmentesség (256, 480 és 1024 blokkméretekkel)
    {
        for (size_t blk : { 256, 480, 1024 }) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            const size_t seg = 12000;
            std::vector<float> L = sine(1000.0, 0.5, seg * 12, sr), R = L;
            ParamData d = transparentParams();
            size_t pos = 0;
            double worstJump = 0.0;
            const char* worstStep = "";

            auto step = [&](const char* name) {
                std::vector<float> l(L.begin() + pos, L.begin() + pos + seg);
                std::vector<float> r(R.begin() + pos, R.begin() + pos + seg);
                chain.applyParamsRT(d);
                runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, l, r, blk);
                const double j = maxJump(l, 0, seg);
                if (j > worstJump) { worstJump = j; worstStep = name; }
                std::copy(l.begin(), l.end(), L.begin() + pos);
                pos += seg;
            };

            step("Alap állapot");
            d.set(kFlagStereoTools, true); d.stMode = 0; step("Stereo Tools be");
            d.stStereoBase = 0.8f; step("Stereo base -> 0.8");
            d.stBalanceIn = 0.5f; step("Balance-in -> 0.5");
            d.stMode = 6; step("Mode -> Flip");
            d.stDelayMs = 10.0f; step("Delay -> 10 ms");
            d.stDryDb = -6.0f; d.stWetDb = -6.0f; step("Dry/Wet -> 50/50");
            d.set(kFlagStereoTools, false); step("Stereo Tools ki");

            CHECK(worstJump < 0.03, "Kattanásmentesség (blokk %zu): modul- és módváltások ugrás nélkül (legnagyobb ugrás %.4f @ %s)", blk, worstJump, worstStep);
        }
    }

    // 17. A/B összehasonlítás (stCompare)
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        ParamData d = transparentParams();
        d.set(kFlagStereoTools, true);
        d.stMutel = 1; // Némítás beállítva
        d.stCompare = 1; // A/B aktív: az eredeti ág szól!
        chain.applyParamsRT(d);

        std::vector<float> L = sine(1000.0, 0.4, 4800, sr), R = L;
        chain.process(L.data(), R.data(), L.size());
        float maxL = 0.0f;
        for (float s : L) maxL = std::max(maxL, std::abs(s));
        CHECK(std::abs(maxL - 0.4f) < 0.01f,
              "Stereo Tools A/B összehasonlítás: stMutel mellett stCompare=1 esetén az eredeti jel szól (csúcs %.2f)", maxL);
    }

    // 18. v13 -> v14 paraméterblokk migráció (loadParamBytes)
    {
        std::vector<uint8_t> v13Bytes(kParamSizeV13, 0);
        ParamData v13Origin{};
        v13Origin.preampDb = 3.5f;
        v13Origin.set(kFlagEq, true);
        v13Origin.set(kFlagLoudness, true);
        v13Origin.loudVolumeDb = -18.0f;
        v13Origin.loudStd = 2; // Fletcher-Munson
        v13Origin.loudMode = 4; // FFT 2048
        std::memcpy(v13Bytes.data(), &v13Origin, kParamSizeV13);

        ParamData loaded{};
        const bool ok = loadParamBytes(reinterpret_cast<const char*>(v13Bytes.data()), v13Bytes.size(), 13, kParamSizeV13, loaded);
        CHECK(ok, "loadParamBytes sikeresen betöltötte a valódi v13-as paraméterblokkot");
        CHECK(loaded.preampDb == 3.5f && loaded.has(kFlagEq) && loaded.has(kFlagLoudness) &&
              loaded.loudVolumeDb == -18.0f && loaded.loudStd == 2 && loaded.loudMode == 4,
              "v13 régi mezők épek és változatlanok maradtak a betöltés után");
        CHECK(!loaded.has(kFlagStereoTools) && loaded.stInputGainDb == 0.0f && loaded.stOutputGainDb == 0.0f &&
              loaded.stBalanceIn == 0.0f && loaded.stBalanceOut == 0.0f && loaded.stSoftclip == 0 &&
              loaded.stMutel == 0 && loaded.stMuter == 0 && loaded.stPhasel == 0 && loaded.stPhaser == 0 &&
              loaded.stMode == 0 && loaded.stSlevDb == 0.0f && loaded.stSbal == 0.0f && loaded.stMlevDb == 0.0f &&
              loaded.stMpan == 0.0f && loaded.stStereoBase == 0.0f && loaded.stDelayMs == 0.0f &&
              loaded.stScLevel == 1.0f && loaded.stStereoPhase == 0.0f && loaded.stDryDb == -100.0f &&
              loaded.stWetDb == 0.0f && loaded.stCompare == 0,
              "v13 betöltésekor az új Stereo Tools mezők alapértéken vannak (Stereo Tools kikapcsolva, alap beállítások)");
    }
}

static uint64_t fnvFloatPair(const std::vector<float>& a, const std::vector<float>& b) {
    uint64_t h = 14695981039346656037ULL;
    auto feed = [&](const std::vector<float>& v) {
        for (float x : v) {
            uint32_t bits = 0;
            std::memcpy(&bits, &x, 4);
            h ^= static_cast<uint64_t>(bits);
            h *= 1099511628211ULL;
        }
    };
    feed(a);
    feed(b);
    return h;
}

// J4: a 44,1 -> 48 kHz-re újramintavételezett sztereó tesztkernel referenciája (Linux x86_64).
// A vég kiürítése (inLat = 40 bemeneti minta Q5-ön -> ceil(40 * 48000 / 44100) = 44 kimeneti minta)
// 279-ről 323-ra növelte a hosszt; a csúcs és az energia 9 értékes jegyig változatlan maradt.
constexpr size_t kJ4RsLen = 323;
constexpr double kJ4RsPeakL = 0.402128726, kJ4RsPeakR = 0.399332792;
constexpr double kJ4RsEnergyL = 0.363622515, kJ4RsEnergyR = 0.286259105;

static void testImportTrueStereoAndJ4() {
    std::printf("\n[Import / True Stereo] J3, J4, J5, J10: 4 csatornas IR, protokoll, AIRF tar es bitpontos mono/sztereo\n");
    constexpr uint32_t kMaxFrames = 262144; // ws_bridge.hpp: kBridgeMaxIrFrames
    auto appendU32 = [](std::string& s, uint32_t v) { s.append(reinterpret_cast<const char*>(&v), 4); };
    auto makeAeir = [&](uint32_t sr, uint32_t ch, uint32_t frames, const std::string& name, const std::vector<float>& interleaved) {
        std::string m = "AEIR";
        appendU32(m, 1u);
        appendU32(m, sr);
        appendU32(m, ch);
        appendU32(m, frames);
        appendU32(m, static_cast<uint32_t>(name.size()));
        m += name;
        m.append(reinterpret_cast<const char*>(interleaved.data()), interleaved.size() * sizeof(float));
        return m;
    };

    // 1. J3 + J10: 4 eltero kesleltetesu es amplitudoju egysegimpulzus (LL@0=1.0, LR@7=0.6, RL@13=0.4, RR@29=0.8)
    //    (M1 gyilkos: LR <-> RL felcserelese azonnal elbukik)
    {
        constexpr uint32_t N = 256;
        std::vector<float> inter(static_cast<size_t>(N) * 4u, 0.0f);
        inter[0u * 4u + 0u]  = 1.0f; // LL: 0. minta, 1.0
        inter[7u * 4u + 1u]  = 0.6f; // LR: 7. minta, 0.6 (bal bemenet -> jobb kimenet)
        inter[13u * 4u + 2u] = 0.4f; // RL: 13. minta, 0.4 (jobb bemenet -> bal kimenet)
        inter[29u * 4u + 3u] = 0.8f; // RR: 29. minta, 0.8

        const std::string aeir = makeAeir(48000u, 4u, N, "ts_4ch_j10.wav", inter);
        IrData ir;
        const bool okParse = parseIrMessage(aeir, ir, kMaxFrames);
        CHECK(okParse && ir.channels() == 4u && ir.isTrueStereo() && ir.frames() == N,
              "J3/J10: 4 csatornas AEIR uzenet beolvasva (ch=%u, trueStereo=%d, frames=%zu)",
              ir.channels(), ir.isTrueStereo() ? 1 : 0, ir.frames());
        CHECK(ir.left[0] == 1.0f && ir.lr[7] == 0.6f && ir.rl[13] == 0.4f && ir.right[29] == 0.8f,
              "J3/J10: LL/LR/RL/RR csatornasorrend pontosan a helyen");

        ee::ConvKernel k4 = ee::prepareConvKernel(ir.left, ir.right, ir.sampleRate, 48000u, 100, false, ir.lr, ir.rl);
        CHECK(k4.valid() && k4.isTrueStereo(), "J3/J10: true-stereo kernel ervenyes");

        // Teszt A: csak bal bemeneti impulzus (10. mintan) -> outL[10]=1.0, outR[17]=0.6, minden mas 0
        {
            ee::ZitaInstance zi;
            const bool okInit = zi.init(k4, 256u);
            std::vector<float> L(256u, 0.0f), R(256u, 0.0f);
            L[10] = 1.0f;
            const bool okProc = okInit && zi.process(L.data(), R.data(), 256u);
            double maxErrL = 0.0, maxErrR = 0.0;
            for (size_t i = 0; i < 256u; ++i) {
                const float expL = (i == 10u) ? 1.0f : 0.0f;
                const float expR = (i == 17u) ? 0.6f : 0.0f;
                maxErrL = std::max(maxErrL, static_cast<double>(std::fabs(L[i] - expL)));
                maxErrR = std::max(maxErrR, static_cast<double>(std::fabs(R[i] - expR)));
            }
            CHECK(okProc && maxErrL < 1e-4 && maxErrR < 1e-4,
                  "J10 bal impulzus: LL@10=%.4f (1.0), LR@17=%.4f (0.6), RL@23=%.4f (0.0), maxErr=(%.2e, %.2e)",
                  L[10], R[17], R[23], maxErrL, maxErrR);
        }

        // Teszt B: csak jobb bemeneti impulzus (10. mintan) -> outL[23]=0.4, outR[39]=0.8, minden mas 0
        {
            ee::ZitaInstance zi;
            const bool okInit = zi.init(k4, 256u);
            std::vector<float> L(256u, 0.0f), R(256u, 0.0f);
            R[10] = 1.0f;
            const bool okProc = okInit && zi.process(L.data(), R.data(), 256u);
            double maxErrL = 0.0, maxErrR = 0.0;
            for (size_t i = 0; i < 256u; ++i) {
                const float expL = (i == 23u) ? 0.4f : 0.0f;
                const float expR = (i == 39u) ? 0.8f : 0.0f;
                maxErrL = std::max(maxErrL, static_cast<double>(std::fabs(L[i] - expL)));
                maxErrR = std::max(maxErrR, static_cast<double>(std::fabs(R[i] - expR)));
            }
            CHECK(okProc && maxErrL < 1e-4 && maxErrR < 1e-4,
                  "J10 jobb impulzus: RL@23=%.4f (0.4), RR@39=%.4f (0.8), LR@17=%.4f (0.0), maxErr=(%.2e, %.2e)",
                  L[23], R[39], L[17], maxErrL, maxErrR);
        }

        // Teszt C: szuperpozicio (inL[10]=1.0, inR[10]=0.5)
        {
            ee::ZitaInstance zi;
            const bool okInit = zi.init(k4, 256u);
            std::vector<float> L(256u, 0.0f), R(256u, 0.0f);
            L[10] = 1.0f;
            R[10] = 0.5f;
            const bool okProc = okInit && zi.process(L.data(), R.data(), 256u);
            CHECK(okProc &&
                  std::fabs(L[10] - 1.0f) < 1e-4f && std::fabs(L[23] - 0.2f) < 1e-4f &&
                  std::fabs(R[17] - 0.6f) < 1e-4f && std::fabs(R[39] - 0.4f) < 1e-4f,
                  "J10 szuperpozicio: L[10]=%.4f L[23]=%.4f R[17]=%.4f R[39]=%.4f",
                  L[10], L[23], R[17], R[39]);
        }

        // Teszt D: teljes AetherChain true-stereo IR-rel (fo + kulon zona lanc)
        {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(48000.0);
            chain.startWorker();
            chain.submitIr(ir);
            ParamData d = transparentParams();
            d.set(kFlagConvolver, true);
            d.convAutogain = 0;
            chain.applyParamsRT(d);
            std::vector<float> zL(256u, 0.0f), zR(256u, 0.0f);
            chain.process(zL.data(), zR.data(), 256u);
            const bool idle = chain.waitIdle();
            for (int i = 0; i < 4; ++i) {
                std::fill(zL.begin(), zL.end(), 0.0f);
                std::fill(zR.begin(), zR.end(), 0.0f);
                chain.process(zL.data(), zR.data(), 256u);
            }
            std::vector<float> bL(256u, 0.0f), bR(256u, 0.0f);
            bL[10] = 1.0f;
            chain.process(bL.data(), bR.data(), 256u);
            std::vector<float> jL(256u, 0.0f), jR(256u, 0.0f);
            jR[10] = 1.0f;
            chain.process(jL.data(), jR.data(), 256u);
            CHECK(idle && chain.convolverActive() &&
                  std::fabs(bL[10] - 1.0f) < 1e-4f && std::fabs(bR[17] - 0.6f) < 1e-4f &&
                  std::fabs(jL[23] - 0.4f) < 1e-4f && std::fabs(jR[39] - 0.8f) < 1e-4f,
                  "J3/J10 AetherChain true-stereo: LL=%.4f LR=%.4f RL=%.4f RR=%.4f",
                  bL[10], bR[17], jL[23], jR[39]);
        }

        // Teszt E: AIRF (encodeIrFile / decodeIrFile) oda-vissza 4 csatornara + NaN szures lr/rl-en
        {
            IrData irNan = ir;
            irNan.lr[3] = std::nanf("");
            irNan.rl[4] = std::numeric_limits<float>::infinity();
            const std::string airf = encodeIrFile(irNan);
            IrData back;
            const bool okDec = decodeIrFile(airf, back, kMaxFrames);
            CHECK(okDec && back.channels() == 4u && back.isTrueStereo() && back.frames() == N &&
                  back.left[0] == 1.0f && back.lr[7] == 0.6f && back.rl[13] == 0.4f && back.right[29] == 0.8f &&
                  back.lr[3] == 0.0f && back.rl[4] == 0.0f,
                  "J3 AIRF tar 4 csatorna oda-vissza + NaN/Inf szures lr/rl csatornakon");

            std::vector<float> interNan = inter;
            interNan[5u * 4u + 1u] = std::nanf("");
            interNan[6u * 4u + 2u] = std::numeric_limits<float>::infinity();
            IrData parsedNan;
            const bool okP = parseIrMessage(makeAeir(48000u, 4u, N, "nan4.wav", interNan), parsedNan, kMaxFrames);
            CHECK(okP && parsedNan.lr[5] == 0.0f && parsedNan.rl[6] == 0.0f,
                  "J3 AEIR 4 csatorna: NaN/Inf szurve lr es rl csatornakon is");
        }
    }

    // 2. J5 (M6 gyilkos): 0, 3, 5, 6, 8 csatornas AEIR es AIRF uzenetek elutasitasa (nincs csendes csonkolas!)
    {
        for (uint32_t badCh : { 0u, 3u, 5u, 6u, 8u }) {
            std::vector<float> samples(static_cast<size_t>(std::max(1u, badCh)) * 64u, 0.0f);
            if (badCh > 0u) samples[0] = 1.0f;
            const std::string msg = makeAeir(48000u, badCh, 64u, "bad.wav", samples);
            IrData ir;
            CHECK(!parseIrMessage(msg, ir, kMaxFrames),
                  "J5 AEIR %u csatornas uzenet elutasitva (nincs csendes csonkolas)", badCh);
        }
        // 3 es 5 csatornas AIRF fajl elutasitasa
        for (uint32_t badCh : { 3u, 5u }) {
            const uint32_t hdr[6] = { kIrFileMagicAirf, 1u, 48000u, badCh, 16u, 1u };
            std::string b(sizeof(hdr) + 1u + 16u * 4u * badCh, '\0');
            std::memcpy(b.data(), hdr, sizeof(hdr));
            b[sizeof(hdr)] = 'x';
            IrData back;
            CHECK(!decodeIrFile(b, back, kMaxFrames), "J5 AIRF %u csatornas fajl elutasitva", badCh);
        }
    }

    // 3. J4: mono es sztereo IR viselkedese bitre valtozatlan (ellenorzoosszegek: 521590e, az ujramintavetelezett
    //    ag a mai masterbol)
    {
        auto runHash = [](const ee::ConvKernel& k, uint64_t& kernelHash, std::vector<float>& outL, std::vector<float>& outR) -> uint64_t {
            kernelHash = fnvFloatPair(k.left, k.right);
            std::mt19937 rng(20261119);
            std::uniform_real_distribution<float> dist(-0.5f, 0.5f);
            outL.resize(2048u);
            outR.resize(2048u);
            for (float& x : outL) x = dist(rng);
            for (float& x : outR) x = dist(rng);
            ee::ZitaInstance zi;
            if (!zi.init(k, 256u)) return 0ULL;
            for (size_t off = 0; off < outL.size(); off += 256u) {
                zi.process(outL.data() + off, outR.data() + off, 256u);
            }
            return fnvFloatPair(outL, outR);
        };

        std::vector<float> monoL(256u, 0.0f);
        monoL[0] = 0.75f; monoL[17] = -0.35f; monoL[63] = 0.2f;
        ee::ConvKernel kMono = ee::prepareConvKernel(monoL, {}, 48000u, 48000u, 100, false);
        uint64_t kh1 = 0; std::vector<float> oL1, oR1;
        const uint64_t oh1 = runHash(kMono, kh1, oL1, oR1);

        std::vector<float> stL(256u, 0.0f), stR(256u, 0.0f);
        stL[0] = 0.8f; stL[11] = -0.25f; stL[70] = 0.15f;
        stR[5] = 0.6f; stR[29] = 0.4f; stR[90] = -0.2f;
        ee::ConvKernel kSt = ee::prepareConvKernel(stL, stR, 48000u, 48000u, 100, false);
        uint64_t kh2 = 0; std::vector<float> oL2, oR2;
        const uint64_t oh2 = runHash(kSt, kh2, oL2, oR2);

        ee::ConvKernel kStRs = ee::prepareConvKernel(stL, stR, 44100u, 48000u, 80, true);
        uint64_t kh3 = 0; std::vector<float> oL3, oR3;
        const uint64_t oh3 = runHash(kStRs, kh3, oL3, oR3);

        CHECK(!kMono.isTrueStereo() && !kSt.isTrueStereo() && !kStRs.isTrueStereo(),
              "J4: mono es sztereo kernelek nem valtanak true-stereo agra");
        CHECK(kh1 == 0xa71e832e78cbf065ULL, "J4 mono kernel hash bitre azonos (0x%016llx)", (unsigned long long)kh1);
        CHECK(kh2 == 0x84ebfe9d53656f4eULL, "J4 sztereo kernel hash bitre azonos (0x%016llx)", (unsigned long long)kh2);
        // Az újramintavételezett kernel bitjei platformfüggők (az arm64 lebegőpontos kerekítése más, mint az
        // x86_64-é), ezért itt bitlenyomat helyett a hossz, a csúcs és az energia ellenőrzött, szűk relatív
        // tűréssel. A referencia a mai master (0e8891a) Linux x86_64-es értéke: a konvolver azóta két szándékos
        // javítást kapott (cc163ba, 6ff007e), a true-stereo bekötés a kernel-előkészítéshez nem nyúl.
        (void)kh3;
        {
            auto peakOf = [](const std::vector<float>& v) {
                double m = 0.0;
                for (float x : v) m = std::max(m, static_cast<double>(std::fabs(x)));
                return m;
            };
            auto energyOf = [](const std::vector<float>& v) {
                double e = 0.0;
                for (float x : v) e += static_cast<double>(x) * x;
                return e;
            };
            auto relOk = [](double got, double want) { return std::fabs(got - want) <= 1e-5 * std::fabs(want); };
            const double pL = peakOf(kStRs.left), pR = peakOf(kStRs.right);
            const double eL = energyOf(kStRs.left), eR = energyOf(kStRs.right);
            std::printf("    J4 resample kernel: len=%zu/%zu peak=%.9g/%.9g energy=%.9g/%.9g\n",
                        kStRs.left.size(), kStRs.right.size(), pL, pR, eL, eR);
            CHECK(kStRs.left.size() == kJ4RsLen && kStRs.right.size() == kJ4RsLen &&
                  relOk(pL, kJ4RsPeakL) && relOk(pR, kJ4RsPeakR) && relOk(eL, kJ4RsEnergyL) && relOk(eR, kJ4RsEnergyR),
                  "J4 sztereo resample+width+autogain kernel: hossz, csucs es energia (1e-5 relativ turessel)");
        }
        // A konvolúció KIMENETÉNEK bitjei a rendszer FFT-könyvtárától és fordítójától függnek (Arch, Fedora, Ubuntu
        // más-más lenyomatot ad), ezért a kimenetet minden platformon a közvetlen (időtartománybeli) konvolúcióhoz
        // mérjük: mono IR mindkét csatornán, sztereó IR csatornánként, áthallás nélkül.
        std::mt19937 rngRef(20261119);
        std::uniform_real_distribution<float> distRef(-0.5f, 0.5f);
        std::vector<float> inL(2048u), inR(2048u);
        for (float& x : inL) x = distRef(rngRef);
        for (float& x : inR) x = distRef(rngRef);
        auto refErr = [&](const std::vector<float>& irL, const std::vector<float>& irR,
                          const std::vector<float>& outL, const std::vector<float>& outR) {
            double maxErr = 0.0;
            for (size_t n = 0; n < inL.size() && n < outL.size() && n < outR.size(); ++n) {
                double rl = 0.0, rr = 0.0;
                for (size_t i = 0; i < irL.size() && i <= n; ++i) {
                    rl += static_cast<double>(irL[i]) * inL[n - i];
                    rr += static_cast<double>(irR[i]) * inR[n - i];
                }
                maxErr = std::max({ maxErr, std::abs(rl - outL[n]), std::abs(rr - outR[n]) });
            }
            return maxErr;
        };
        const double errMono = refErr(monoL, monoL, oL1, oR1);
        const double errSt = refErr(stL, stR, oL2, oR2);
        CHECK(oh1 != 0ULL && errMono < 1e-5, "J4 mono kimenet = kozvetlen konvolucio (max elteres %.2e)", errMono);
        CHECK(oh2 != 0ULL && errSt < 1e-5, "J4 sztereo kimenet = kozvetlen konvolucio (max elteres %.2e)", errSt);
        CHECK(oh3 != 0ULL, "J4 sztereo resample+width+autogain kimenet nem ures");
    }
}

// ============================================================ Mono / Mélyvágás FIR (lineáris fázis)

namespace firtest {

constexpr uint32_t kRates[] = { 44100, 48000, 96000, 192000, 384000 };

/** A digitális LR4 (két azonos Butterworth-szakasz) átvitele f-en, ugyanazokkal az együtthatókkal, mint a modul IIR-je. */
static std::complex<double> lr4(mono::Biquad::Kind kind, double fc, double sr, double f) {
    double c[5];
    mono::Biquad::coefficients(kind, fc, sr, c);
    const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * f / sr), z2 = z1 * z1;
    const std::complex<double> h = (c[0] + c[1] * z1 + c[2] * z2) / (1.0 + c[3] * z1 + c[4] * z2);
    return h * h;
}

/** A mért impulzusválasz átvitele f-en, a `delay` mintás késleltetés levonásával (lineáris fázisnál valós szám). */
static std::complex<double> dft(const std::vector<float>& h, double f, double sr, size_t delay) {
    const double w = 2.0 * kPi * f / sr;
    std::complex<double> acc(0.0, 0.0);
    for (size_t n0 = 0; n0 < h.size(); n0 += 4096) {
        std::complex<double> p = std::polar(1.0, -w * static_cast<double>(n0));
        const std::complex<double> rot = std::polar(1.0, -w);
        const size_t n1 = std::min(h.size(), n0 + 4096);
        for (size_t n = n0; n < n1; ++n) { acc += static_cast<double>(h[n]) * p; p *= rot; }
    }
    return acc * std::polar(1.0, w * static_cast<double>(delay));
}

/**
 * A modul FIR-ágának indítása a teszt szálán (a háttérszál dolgát, a serviceWorker-t is itt hívjuk), amíg a példány el
 * nem készül és a késleltető vonala ki nem telik; utána még 50 ms csend (a felúsztatás és a keverés áttűnése).
 */
static bool prime(mono::MonoBass& mb, const ParamData& d, uint32_t sr, bool sub) {
    const size_t blk = 1024;
    std::vector<float> L(blk), R(blk);
    auto run = [&]() {
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        if (sub) mb.processSubsonic(L.data(), R.data(), blk);
        else mb.processMix(L.data(), R.data(), blk);
    };
    for (int it = 0; it < 200000; ++it) {
        mb.serviceWorker(d, sr);
        run();
        if (sub ? mb.subFirReady() : mb.mixFirReady()) {
            for (size_t k = 0; k < sr / 20 / blk + 2; ++k) run();
            return true;
        }
    }
    return false;
}

/** Egy impulzus (bal: l0, jobb: r0) a modul egyik részén, len mintán, 1024-es blokkokban. */
static void impulse(mono::MonoBass& mb, bool sub, size_t len, float l0, float r0, std::vector<float>& L, std::vector<float>& R) {
    L.assign(len, 0.0f);
    R.assign(len, 0.0f);
    L[0] = l0;
    R[0] = r0;
    for (size_t off = 0; off < len; off += 1024) {
        const size_t m = std::min<size_t>(1024, len - off);
        if (sub) mb.processSubsonic(L.data() + off, R.data() + off, m);
        else mb.processMix(L.data() + off, R.data() + off, m);
    }
}

static size_t argmaxAbs(const std::vector<float>& x) {
    size_t k = 0;
    for (size_t i = 1; i < x.size(); ++i)
        if (std::fabs(x[i]) > std::fabs(x[k])) k = i;
    return k;
}

/** A lánc FIR-ágainak bemelegítése (a háttérszál fut): csend a kitelésig, utána még 100 ms. */
static bool chainPrime(AetherChain& chain, size_t blk, bool needSub, bool needMix) {
    std::vector<float> L(blk), R(blk);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < until) {
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        chain.process(L.data(), R.data(), blk);
        const auto& mb = chain.monoBass();
        if ((!needSub || mb.subFirReady()) && (!needMix || mb.mixFirReady())) {
            const size_t extra = static_cast<size_t>(0.1 * chain.sampleRate()) / blk + 2;
            for (size_t k = 0; k < extra; ++k) {
                std::fill(L.begin(), L.end(), 0.0f);
                std::fill(R.begin(), R.end(), 0.0f);
                chain.process(L.data(), R.data(), blk);
            }
            return true;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return false;
}

/** Az FIR-mérés egy részre: a legnagyobb eltérés dB-ben (ahol |H_IIR| ≥ −60 dB) és abszolút (alatta). */
struct RespErr {
    double db = 0.0, abs = 0.0, imag = 0.0;
};
static void compareResp(const std::vector<float>& h, size_t lat, double sr, double fc, mono::Biquad::Kind kind, double scale,
                        RespErr& e, bool subsonic = false) {
    const double fs[] = { 0.25 * fc, 0.5 * fc, 0.7071 * fc, fc, 1.4142 * fc, 2.0 * fc, 4.0 * fc, 1000.0, 10000.0, 0.45 * sr };
    for (double f : fs) {
        const std::complex<double> hf = scale * dft(h, f, sr, lat);
        // A mélyvágás IIR-ága 4. rendű Butterworth (a modul saját átviteli függvénye), a keverésé LR4
        const double hi = subsonic ? std::abs(mono::subsonicResponse(fc, sr, f)) : std::abs(lr4(kind, fc, sr, f));
        if (20.0 * std::log10(hi) >= -60.0) e.db = std::max(e.db, std::fabs(20.0 * std::log10(std::abs(hf) / hi)));
        else e.abs = std::max(e.abs, std::fabs(std::abs(hf) - hi));
        e.imag = std::max(e.imag, std::fabs(hf.imag()));   // lineáris fázis: a késleltetés levonása után valós
    }
}

/** A mért IR szimmetriája a késleltetés körül: max |h[lat+k] − h[lat−k]|, és a kernel előtti rész csendje. */
static double asym(const std::vector<float>& h, size_t lat, size_t half) {
    double a = 0.0;
    for (size_t k = 1; k <= half && k <= lat && lat + k < h.size(); ++k)
        a = std::max(a, static_cast<double>(std::fabs(h[lat + k] - h[lat - k])));
    for (size_t i = 0; i + half < lat; ++i) a = std::max(a, static_cast<double>(std::fabs(h[i])));
    return a;
}

} // namespace firtest

/**
 * FIR mód a modul valódi kódján: az amplitúdó az IIR-ével azonos (±0,05 dB, ahol |H| ≥ −60 dB; alatta abszolút 3e-6),
 * az impulzusválasz szimmetrikus (lineáris fázis: a késleltetés levonása után valós átvitel = állandó csoportkésleltetés),
 * és a jelentett késleltetés a mért (az IR csúcsa). Minden mélyvágás-értékre és a mono 40 / 100 / 250 Hz-re,
 * 44,1–384 kHz-en.
 */
static void testMonoFirResponse() {
    using namespace firtest;
    using K = mono::Biquad::Kind;
    std::printf("[9c] Mono / Mélyvágás FIR: lineáris fázis, az IIR-rel azonos amplitúdó, a jelentett késleltetés = a mért\n");
    // A késleltetések mintában (és ms-ben) a jelentéshez
    // A mélyvágásból a széleket és néhány köztes (1 Hz-es lépésű) értéket mérünk; a késleltetési képletet minden értékre
    // a [9c2] ellenőrzi
    static constexpr int32_t kSubHz[] = { 10, 13, 20, 33, 47, 60 };
    for (uint32_t sr : kRates) {
        mono::MonoBass mb;
        mb.setSampleRate(sr);
        std::printf("         %6.1f kHz: mélyvágás", sr / 1000.0);
        for (int32_t hz : kSubHz)
            std::printf(" %d Hz %zu (%.1f ms)", hz, mb.subFirLatency(hz), 1000.0 * mb.subFirLatency(hz) / sr);
        std::printf("; mono %zu (%.1f ms); blokk %u\n", mb.mixFirLatency(), 1000.0 * mb.mixFirLatency() / sr,
                    mono::firBlock(sr));
    }
    RespErr subE, mixE, lpE;
    double subAsym = 0.0, mixAsym = 0.0;
    bool latOk = true, primeOk = true, mOk = true, modeOk = true;
    int units = 0;
    for (uint32_t sr : kRates) {
        for (int32_t hz : kSubHz) {
            mono::MonoBass mb;
            mb.setSampleRate(sr);
            ParamData d = transparentParams();
            d.subsonicHz = hz;
            d.subsonicMode = 1;
            mb.update(d);
            if (!prime(mb, d, sr, true)) { primeOk = false; continue; }
            ++units;
            const size_t lat = mb.subLatency();
            std::vector<float> L, R;
            impulse(mb, true, 2 * lat + 1024, 1.0f, 1.0f, L, R);
            const size_t peak = argmaxAbs(L);
            latOk = latOk && lat == mb.subFirLatency(hz) && peak == lat && argmaxAbs(R) == lat;
            modeOk = modeOk && mb.subModeActive() == 1;
            compareResp(L, lat, sr, hz, K::HighPass, 1.0, subE, true);
            subAsym = std::max(subAsym, asym(L, lat, lat - mono::firBlock(sr)));
        }
        for (double fc : { 40.0, 100.0, 250.0 }) {
            mono::MonoBass mb;
            mb.setSampleRate(sr);
            ParamData d = transparentParams();
            d.set(kFlagMono, true);
            d.monoMode = 1;
            d.monoAmount = 100.0f;
            d.monoFreqHz = static_cast<float>(fc);
            mb.update(d);
            if (!prime(mb, d, sr, false)) { primeOk = false; continue; }
            ++units;
            const size_t lat = mb.mixLatency();
            std::vector<float> L, R;
            // Csak középső jel (L = R = δ), elsőként, a csak csenddel bemelegített példányon: a kimenet pontosan a
            // késleltetett impulzus. (Egy korábbi oldalsó jel után az FFT-konvolúció ~1e-9-es kerekítési maradéka a
            // kernelhosszon belül még megjelenne.)
            impulse(mb, false, 2 * lat + 1024, 1.0f, 1.0f, L, R);
            for (size_t i = 0; i < L.size(); ++i) mOk = mOk && L[i] == (i == lat ? 1.0f : 0.0f) && R[i] == L[i];
            // Csak oldalsó jel (L = δ, R = −δ): S_out = késl(S) − LP_lin(S), az IIR-ben AP − LP = HP
            impulse(mb, false, 2 * lat + 1024, 1.0f, -1.0f, L, R);
            latOk = latOk && lat == mb.mixFirLatency() && argmaxAbs(L) == lat;
            compareResp(L, lat, sr, fc, K::HighPass, 1.0, mixE);
            mixAsym = std::max(mixAsym, asym(L, lat, lat - mono::firBlock(sr)));
            // Csak bal oldali impulzus: R_out = LP_lin(δ/2) -> |2·R| = |LR4 LP|
            impulse(mb, false, 2 * lat + 1024, 1.0f, 0.0f, L, R);
            compareResp(R, lat, sr, fc, K::LowPass, 2.0, lpE);
            modeOk = modeOk && mb.mixModeActive() == 1;
        }
    }
    CHECK(primeOk && units == 5 * 9, "FIR-példány elkészült és kitelt mind a %d esetben (5 mintavétel × 6 mélyvágás + 3 mono)", units);
    CHECK(subE.db <= 0.05 && subE.abs <= 3e-6, "mélyvágás FIR |H| = IIR |H|: legnagyobb eltérés %.4f dB (−60 dB fölött), %.1e (alatta)",
          subE.db, subE.abs);
    CHECK(mixE.db <= 0.05 && mixE.abs <= 3e-6 && lpE.db <= 0.05 && lpE.abs <= 3e-6,
          "mono FIR, oldalsó jel |H| = IIR |AP − LP| = |HP|: %.4f dB / %.1e; az elvett rész |LP|: %.4f dB / %.1e",
          mixE.db, mixE.abs, lpE.db, lpE.abs);
    CHECK(subAsym < 2e-6 && mixAsym < 2e-6 && subE.imag < 2e-5 && mixE.imag < 2e-5 && lpE.imag < 2e-5,
          "lineáris fázis: az IR szimmetrikus (legnagyobb eltérés %.1e / %.1e), a késleltetés levonása után az átvitel "
          "valós (képzetes rész ≤ %.1e): a csoportkésleltetés minden frekvencián a késleltetés",
          subAsym, mixAsym, std::max({ subE.imag, mixE.imag, lpE.imag }));
    CHECK(latOk, "a jelentett késleltetés (subLatency / mixLatency) minden esetben az IR mért csúcsa");
    CHECK(mOk && modeOk, "mono FIR, csak középső jel: a kimenet bitre a késleltetett impulzus; a futó mód FIR");

    // Ugyanaz a mérés a valódi IIR-ággal (48 kHz, 20 Hz és mono 100 Hz): a két mód amplitúdója közvetlenül összevetve
    {
        const uint32_t sr = 48000;
        double worst = 0.0;
        for (int part = 0; part < 2; ++part) {
            const bool sub = part == 0;
            ParamData d = transparentParams();
            if (sub) { d.subsonicHz = 20; d.subsonicMode = 1; }
            else { d.set(kFlagMono, true); d.monoMode = 1; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f; }
            mono::MonoBass fir;
            fir.setSampleRate(sr);
            fir.update(d);
            const bool ok = prime(fir, d, sr, sub);
            const size_t lat = sub ? fir.subLatency() : fir.mixLatency();
            std::vector<float> Lf, Rf, Li, Ri;
            impulse(fir, sub, 2 * lat + 1024, 1.0f, -1.0f, Lf, Rf);
            ParamData di = d;
            di.subsonicMode = 0;
            di.monoMode = 0;
            mono::MonoBass iir;
            iir.setSampleRate(sr);
            iir.update(di);
            std::vector<float> zl(sr, 0.0f), zr(sr, 0.0f);   // 1 s csend: a keverés áttűnése
            if (sub) iir.processSubsonic(zl.data(), zr.data(), zl.size()); else iir.processMix(zl.data(), zr.data(), zl.size());
            impulse(iir, sub, size_t{1} << 17, 1.0f, -1.0f, Li, Ri);
            const double fc = sub ? 20.0 : 100.0;
            for (double f : { 0.5 * fc, 0.7071 * fc, fc, 1.4142 * fc, 2.0 * fc, 1000.0 }) {
                const double a = std::abs(dft(Lf, f, sr, lat)), b = std::abs(dft(Li, f, sr, 0));
                worst = std::max(worst, ok ? std::fabs(20.0 * std::log10(a / b)) : 99.0);
            }
        }
        CHECK(worst <= 0.05, "48 kHz, a két valódi ág impulzusválaszából: |FIR| és |IIR| eltérése legfeljebb %.4f dB "
              "(mélyvágás 20 Hz, mono 100 Hz oldalsó jel, fc/2 … 1 kHz)", worst);
    }
}

/**
 * [9c2] A mélyvágás FIR-félhosszának képlete (D = ceil(5,25 · sr / fc)) minden 1 Hz-es értékre: a modul valódi
 * kerneltervezőjének (subsonicZeroPhaseLp) nullfázisú válaszából, a kernelnél bővebb FFT-vel számolva, a D-n túli
 * kétoldali L1-farok < 1e-6 (−120 dB). A tartalék se legyen pazarló: a valóban szükséges félhossz a D legalább 95 %-a.
 * 48 kHz-en mind az 51 érték; 44,1 / 96 / 192 / 384 kHz-en a 10, 33 és 60 Hz.
 */
static void testSubsonicFirFormula() {
    std::printf("[9c2] Mélyvágás FIR: a késleltetési képlet (D = ceil(5,25·sr/fc)) farka minden értékre < 1e-6\n");
    double worstTail = 0.0, minUse = 1.0, maxUse = 0.0;
    int cases = 0;
    auto one = [&](double fc, double sr) {
        const size_t D = mono::subFirHalfLength(fc, sr);
        size_t N = 4096;
        while (N < 8 * D) N <<= 1;
        const std::vector<double> lp = mono::subsonicZeroPhaseLp(fc, sr, N);
        double tail = 0.0;   // a D-n túli kétoldali L1-farok
        for (size_t k = D + 1; k < lp.size(); ++k) tail += 2.0 * std::fabs(lp[k]);
        size_t need = lp.size() - 1;   // a legkisebb félhossz, amelyen túl a farok még < 1e-6
        double acc = 0.0;
        for (size_t k = lp.size() - 1; k > 0; --k) {
            acc += 2.0 * std::fabs(lp[k]);
            if (acc >= mono::kFirTailL1) { need = k; break; }
        }
        worstTail = std::max(worstTail, tail);
        const double use = static_cast<double>(need) / static_cast<double>(D);
        minUse = std::min(minUse, use);
        maxUse = std::max(maxUse, use);
        ++cases;
    };
    for (int32_t hz = kSubsonicMinHz; hz <= kSubsonicMaxHz; ++hz) one(hz, 48000.0);
    for (double sr : { 44100.0, 96000.0, 192000.0, 384000.0 })
        for (double fc : { 10.0, 33.0, 60.0 }) one(fc, sr);
    std::printf("         %d eset: a D-n túli farok legfeljebb %.2e; a szükséges félhossz a D %.1f–%.1f %%-a\n", cases, worstTail,
                100.0 * minUse, 100.0 * maxUse);
    CHECK(cases == 51 + 12 && worstTail < mono::kFirTailL1 && maxUse <= 1.0 && minUse >= 0.95,
          "a képlet minden értékre elég hosszú (farok %.2e < 1e-6) és nem pazarló (szükséges/D ≥ 95 %%: %.1f %%)", worstTail,
          100.0 * minUse);
    // A DC-n a mélyvágás nulla: a nullfázisú LP összege 1 (a kerneltervező FFT-skálázásának ellenőrzése)
    {
        const size_t D = mono::subFirHalfLength(20.0, 48000.0);
        const std::vector<float> k = mono::subsonicKernel(20.0, 48000.0, D);
        double sum = 0.0;
        for (float v : k) sum += v;
        CHECK(k.size() == 2 * D + 1 && std::fabs(sum) < 1e-5 && std::fabs(k[D] - (1.0f - static_cast<float>(
                  mono::subsonicZeroPhaseLp(20.0, 48000.0, 1u << 17)[0]))) < 1e-6f,
              "20 Hz-es kernel: 2D+1 = %zu együttható, DC-erősítés %.2e (≈ 0)", k.size(), sum);
    }
    {   // A legnagyobb késleltetés (10 Hz, 384 kHz) a 2^18-as A/B-gyűrűbe fér a 8192-es blokkal (az AetherChain
        // static_assert-je a 512-es FIR-blokk-korlátot feltételezi: ezt itt a valódi firBlock ellenőrzi)
        const size_t worst = mono::subsonicFirLatency(kSubsonicMinHz, audioopt::kMaxDspRate);
        CHECK(mono::firBlock(audioopt::kMaxDspRate) <= 512 && worst == 201600 + 512 && worst + 8192 <= (size_t{1} << 18),
              "legnagyobb mélyvágás-késleltetés: %zu minta + 8192-es blokk <= 2^18 (A/B-gyűrű)", worst);
    }
}

/**
 * FIR mód a teljes láncon (háttérszállal): a lánc jelentett késleltetése (dspLatencySamples) = a mért
 * (keresztkorreláció); 0 %-on a kimenet bitre a késleltetett bemenet (mutánssal); csak bal oldali basszusnál nincs
 * polaritásfordulás; az A/B eredeti ága időben illeszkedik; a mono határ változása csend és ugrás nélkül.
 */
static void testMonoFirChain() {
    using namespace firtest;
    std::printf("[9d] Mono / Mélyvágás FIR a láncban: késleltetés, bitpontos 0 %%, polaritás, A/B, határváltás\n");
    const double sr = 48000.0;
    std::mt19937 rng(77);
    std::uniform_real_distribution<float> u(-0.5f, 0.5f);

    // 1. A lánc jelentett késleltetése = a mért (mélyvágás 20 Hz FIR + mono 100 Hz FIR, 100 %), 333-as blokkokkal
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.startWorker();
        ParamData d = transparentParams();
        d.subsonicHz = 20; d.subsonicMode = 1;
        d.set(kFlagMono, true); d.monoMode = 1; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f;
        const bool before = chain.monoRuntime(d).known;
        chain.applyParamsRT(d);
        const bool ok = chainPrime(chain, 480, true, true);
        const MonoRuntime rt = chain.monoRuntime(d);
        ParamData other = d;
        other.monoMode = 0;
        CHECK(!before && rt.known && rt.modeActive == 1 && rt.subModeActive == 1 && rt.latencyMs > 76.0 &&
              rt.subLatencyMs > 153.0 && !chain.monoRuntime(other).known,
              "futásidejű mezők: átvétel előtt és eltérő kérésnél nincsenek, utána mono %.2f ms, mélyvágás %.2f ms",
              rt.latencyMs, rt.subLatencyMs);
        const size_t rep = chain.dspLatencySamples(333);
        const size_t parts = chain.monoBass().subLatency() + chain.monoBass().mixLatency();
        std::vector<float> x(65536);
        for (auto& v : x) v = u(rng);
        std::vector<float> L = x, R = x;
        for (size_t i = 0; i < R.size(); ++i) R[i] = 0.5f * x[(i + 1234) % x.size()];
        runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 333);
        const long lag = bestLag(x, L, 0, static_cast<long>(rep) + 2000);
        CHECK(ok && lag == static_cast<long>(rep) && rep == parts && rep == 12600 + 64 + 3694 + 64,   // S2: BW4 20 Hz: ceil(5,25·48000/20) = 12600
              "lánc: jelentett késleltetés %zu minta (mélyvágás %zu + mono %zu), mért (keresztkorreláció) %ld minta",
              rep, chain.monoBass().subLatency(), chain.monoBass().mixLatency(), lag);
        CHECK(chain.monoBass().subModeActive() == 1 && chain.monoBass().mixModeActive() == 1, "a futó mód mindkét részen FIR");
    }

    // 2. 0 % keverés FIR-ben: a kimenet a bemenet pontosan D + B mintával késleltetve, bitre azonosan (memcmp), 333-as
    //    blokkokkal; mutánsok: egy minta eltolás (±1) és egy megfordított legkisebb bit -> a vizsgálatnak buknia kell
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.startWorker();
        ParamData d = transparentParams();
        d.set(kFlagMono, true); d.monoMode = 1; d.monoAmount = 0.0f; d.monoFreqHz = 100.0f;
        chain.applyParamsRT(d);
        const bool ok = chainPrime(chain, 480, false, true);
        const size_t lat = chain.dspLatencySamples(333);
        std::vector<float> xl(48000), xr(48000);
        for (auto& v : xl) v = u(rng);
        for (auto& v : xr) v = u(rng);
        std::vector<float> L = xl, R = xr;
        runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 333);
        const size_t from = lat + 1, cnt = L.size() - from;
        // out[i] == in[i − lat − shift] bitre, i = from … vége (from = lat + 1, hogy a −1-es eltolás is a tömbben maradjon)
        auto same = [&](const std::vector<float>& out, const std::vector<float>& in, long shift) {
            const float* src = in.data() + (from - lat) - shift;
            return std::memcmp(out.data() + from, src, (cnt - 1) * sizeof(float)) == 0;
        };
        const bool exact = same(L, xl, 0) && same(R, xr, 0);
        const bool mutShift = !same(L, xl, 1) && !same(L, xl, -1);
        std::vector<float> Lm = L;
        Lm[from + cnt / 2] = std::bit_cast<float>(std::bit_cast<uint32_t>(Lm[from + cnt / 2]) ^ 1u);
        const bool mutBit = !same(Lm, xl, 0);
        CHECK(ok && lat == 3694 + 64 && exact, "0 %%, FIR: a kimenet bitre (memcmp) a bemenet %zu mintával késleltetve (%zu minta)",
              lat, cnt);
        CHECK(mutShift && mutBit, "mutánsok: egy minta eltolás (±1) és egy átbillentett bit a vizsgálaton megbukik");
    }

    // 3. Csak bal oldali basszus 100 %-on (FIR, határ 100 Hz): mindkét csatorna a bemenettel azonos polaritású,
    //    a szintek a lineáris fázisú képlet szerint: L = 1 − A/2, R = A/2, A = |LR4 LP(f)|
    {
        bool allOk = true;
        for (double f : { 40.0, 100.0 }) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            chain.startWorker();
            ParamData d = transparentParams();
            d.set(kFlagMono, true); d.monoMode = 1; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f;
            chain.applyParamsRT(d);
            const bool ok = chainPrime(chain, 480, false, true);
            const size_t lat = chain.dspLatencySamples(480);
            const size_t n = static_cast<size_t>(3.0 * sr);
            const std::vector<float> x = sine(f, 0.5, n, sr);
            std::vector<float> L = x, R(n, 0.0f);
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 480);
            const size_t from = n - static_cast<size_t>(sr);
            double cl = 0.0, cr = 0.0;
            for (size_t i = from; i < n; ++i) { cl += L[i] * x[i - lat]; cr += R[i] * x[i - lat]; }
            const double A = std::abs(lr4(mono::Biquad::Kind::LowPass, 100.0, sr, f));
            const double la = toneAmp(L, from, f, sr) / 0.5, ra = toneAmp(R, from, f, sr) / 0.5;
            const bool good = ok && cl > 0.0 && cr > 0.0 && std::fabs(la - (1.0 - A / 2.0)) < 0.01 && std::fabs(ra - A / 2.0) < 0.01;
            std::printf("         csak bal oldali %.0f Hz: bal %.3f (várt %.3f), jobb %.3f (várt %.3f), korreláció a késleltetett bemenettel %+.1f / %+.1f\n",
                        f, la, 1.0 - A / 2.0, ra, A / 2.0, cl, cr);
            allOk = allOk && good;
        }
        CHECK(allOk, "FIR 100 %%, csak bal oldali basszus (40 / 100 Hz): nincs polaritásfordulás, a szintek a képlet szerintiek");
    }

    // 4. A/B FIR-ben (mélyvágás 20 Hz + mono 150 Hz, 100 %): az eredeti ág a két rész késleltetésével illeszkedik
    {
        auto run = [&](bool compare, size_t& lat) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            chain.startWorker();
            ParamData d = transparentParams();
            d.subsonicHz = 20; d.subsonicMode = 1;
            d.set(kFlagMono, true); d.monoMode = 1; d.monoAmount = 100.0f; d.monoFreqHz = 150.0f;
            d.monoCompare = compare ? 1 : 0;
            chain.applyParamsRT(d);
            chainPrime(chain, 480, true, true);
            lat = chain.dspLatencySamples(480);
            std::mt19937 g(5);
            std::uniform_real_distribution<float> uu(-0.5f, 0.5f);
            std::vector<float> x(96000);
            for (auto& v : x) v = uu(g);
            std::vector<float> A = x, B(x.size());
            for (size_t i = 0; i < x.size(); ++i) B[i] = 0.3f * x[(i + 4800) % x.size()];
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, A, B, 480);
            return std::make_pair(x, A);
        };
        size_t lat = 0, lat2 = 0;
        const auto [x, orig] = run(true, lat);
        const auto proc = run(false, lat2).second;
        const size_t from = 48000;
        double sxy = 0, sxx = 0;
        for (size_t i = from; i < x.size(); ++i) { sxy += static_cast<double>(orig[i]) * x[i - lat]; sxx += static_cast<double>(x[i - lat]) * x[i - lat]; }
        const double k = sxy / sxx;
        double r2 = 0, t2 = 0, e1 = 0, e2 = 0;
        for (size_t i = from; i < x.size(); ++i) {
            const double e = orig[i] - k * x[i - lat];
            r2 += e * e; t2 += static_cast<double>(orig[i]) * orig[i];
            e1 += static_cast<double>(proc[i]) * proc[i]; e2 += static_cast<double>(orig[i]) * orig[i];
        }
        CHECK(lat == lat2 && r2 / t2 < 1e-3 && std::abs(10.0 * std::log10(e2 / e1)) < 0.3,
              "A/B FIR-ben: az eredeti a bemenet %zu mintával késleltetett, %.3f-szoros másolata (maradék %.1e), hangerő-eltérés %.2f dB",
              lat, k, r2 / t2, 10.0 * std::log10(e2 / e1));
    }

    // 5. A mono határ változása FIR-ben (100 -> 150 Hz, 150 Hz-es csak bal oldali jel): az új példány a háttérben
    //    bemelegszik, utána 20 ms-os áttűnés; nincs csend, nincs ugrás, a késleltetés nem változik, és a végén az új határ hat
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.startWorker();
        ParamData d = transparentParams();
        d.set(kFlagMono, true); d.monoMode = 1; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f;
        chain.applyParamsRT(d);
        const bool ok = chainPrime(chain, 480, false, true);
        const size_t lat0 = chain.dspLatencySamples(480);
        const size_t n = static_cast<size_t>(4.0 * sr), change = static_cast<size_t>(1.0 * sr);
        const std::vector<float> x = sine(150.0, 0.5, n, sr);
        std::vector<float> L = x, R(n, 0.0f);
        bool latSame = true;
        for (size_t off = 0; off < n; off += 480) {
            if (off == change) { d.monoFreqHz = 150.0f; chain.applyParamsRT(d); }
            chain.process(L.data() + off, R.data() + off, std::min<size_t>(480, n - off));
            latSame = latSame && chain.dspLatencySamples(480) == lat0;
            std::this_thread::sleep_for(std::chrono::microseconds(300));   // a háttérszál dolgozhasson
        }
        // Csend: 10 ms-os ablakokban a bal csatorna szintje a váltás után sehol nem esik a váltás előtti fele alá
        auto rms = [&](size_t a, size_t b) { double s = 0; for (size_t i = a; i < b; ++i) s += L[i] * L[i]; return std::sqrt(s / (b - a)); };
        const double before = rms(change - 4800, change);
        double minWin = 1e9;
        for (size_t a = change; a + 480 <= n; a += 480) minWin = std::min(minWin, rms(a, a + 480));
        // Ugrás: a legnagyobb mintaközi lépés a váltás után legfeljebb 10 %-kal nagyobb, mint a szinusz legnagyobb lépése
        double stepBefore = 0, stepAfter = 0;
        for (size_t i = change - 9600; i < change; ++i) stepBefore = std::max(stepBefore, static_cast<double>(std::fabs(L[i] - L[i - 1])));
        for (size_t i = change; i < n; ++i) stepAfter = std::max(stepAfter, static_cast<double>(std::fabs(L[i] - L[i - 1])));
        const double rEnd = toneAmp(R, n - static_cast<size_t>(sr / 2), 150.0, sr) / 0.5;
        const double A150 = std::abs(lr4(mono::Biquad::Kind::LowPass, 150.0, sr, 150.0));
        CHECK(ok && minWin > 0.5 * before && stepAfter < 1.1 * stepBefore && latSame && chain.monoBass().mixFirReady() &&
                  std::fabs(rEnd - A150 / 2.0) < 0.01,
              "határváltás FIR-ben: legkisebb 10 ms-os szint %.3f (előtte %.3f), legnagyobb lépés %.4f (előtte %.4f), "
              "késleltetés változatlan (%zu), a végén a jobb csatorna %.3f (az új 150 Hz-es határ szerint %.3f)",
              minWin, before, stepAfter, stepBefore, lat0, rEnd, A150 / 2.0);
    }

    // 6. Mélyvágás frekvenciaváltása FIR-ben (20 -> 30 Hz): az új példány a régi mellett telik meg, utána 20 ms-os áttűnés; nincs csend
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.startWorker();
        ParamData d = transparentParams();
        d.subsonicHz = 20; d.subsonicMode = 1;
        chain.applyParamsRT(d);
        const bool ok = chainPrime(chain, 480, true, false);
        // A váltás után addig fut, amíg az új (30 Hz-es) FIR-példány elkészül és kitelik (a háttérszál falidőben építi,
        // a teszt a valós időnél gyorsabban dolgozik: lassú gépen több minta telik el közben), utána még 1 s
        // (az új késleltető vonal, a felúsztatás és a mérési ablak). Falidő-határ: 30 s.
        const size_t change = static_cast<size_t>(1.0 * sr), tail = static_cast<size_t>(1.0 * sr);
        const size_t maxN = static_cast<size_t>(40.0 * sr) / 480 * 480;
        const std::vector<float> x = sine(200.0, 0.5, maxN, sr);
        std::vector<float> L = x, R = x;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        size_t n = 0, readyAt = 0;
        for (size_t off = 0; off < maxN; off += 480) {
            if (off == change) { d.subsonicHz = 30; chain.applyParamsRT(d); }
            chain.process(L.data() + off, R.data() + off, 480);
            n = off + 480;
            const auto& mb = chain.monoBass();
            if (off >= change && readyAt == 0 && mb.subFirReady() && mb.subLatency() == mb.subFirLatency(30)) readyAt = n;
            if (readyAt != 0 && n >= readyAt + tail) break;
            if (std::chrono::steady_clock::now() > until) break;
            std::this_thread::sleep_for(std::chrono::microseconds(300));
        }
        const bool ready = readyAt != 0 && n >= readyAt + tail;
        double stepBefore = 0, stepAfter = 0;
        for (size_t i = change - 9600; i < change; ++i) stepBefore = std::max(stepBefore, static_cast<double>(std::fabs(L[i] - L[i - 1])));
        for (size_t i = change; i < n; ++i) stepAfter = std::max(stepAfter, static_cast<double>(std::fabs(L[i] - L[i - 1])));
        size_t silent = 0;
        for (size_t i = change; i < n; ++i) silent += L[i] == 0.0f ? 1 : 0;
        const double endAmp = toneAmp(L, n - static_cast<size_t>(sr / 2), 200.0, sr) / 0.5;
        CHECK(ok && ready && stepAfter < 1.1 * stepBefore && 1000.0 * silent / sr < 1.0 && std::fabs(endAmp - 1.0) < 0.01 &&
                  chain.monoBass().subLatency() == chain.monoBass().subFirLatency(30),
              "mélyvágás 20 -> 30 Hz FIR-ben: legnagyobb lépés %.4f (előtte %.4f), néma rész %.1f ms, az új "
              "példány kész %.0f ms után, utána 200 Hz szintje %.3f, késleltetés %zu",
              stepAfter, stepBefore, 1000.0 * silent / sr, readyAt ? 1000.0 * (readyAt - change) / sr : -1.0, endAmp,
              chain.monoBass().subLatency());
    }
}

/**
 * Teljesítmény: a lánc feldolgozási ideje a valós időhöz képest (1024-es blokk, 5 s fehér zaj), 44,1–384 kHz-en:
 * IIR (mélyvágás 20 Hz + mono 100 Hz), „Lineáris fázis” (FIR, mélyvágás 20 Hz + mono 100 Hz) és a legrosszabb FIR
 * (mélyvágás 10 Hz + mono). Fal-idő: a hívó (valós idejű) szál ideje, CPU: a folyamat összes szála (zita-szálak is).
 */
static void testMonoFirBench() {
    using namespace firtest;
    std::printf("[9e] Mono / Mélyvágás teljesítmény (a valós idő %%-ában; fal-idő a hívó szálon / CPU az összes szálon)\n");
    bool rtOk = true;
    for (uint32_t sr : kRates) {
        std::printf("         %6.1f kHz:", sr / 1000.0);
        for (int cfg = 0; cfg < 3; ++cfg) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            chain.startWorker();
            ParamData d = transparentParams();
            d.subsonicHz = cfg == 2 ? 10 : 20;
            d.subsonicMode = cfg == 0 ? 0 : 1;
            d.set(kFlagMono, true); d.monoMode = cfg == 0 ? 0 : 1; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f;
            chain.applyParamsRT(d);
            const bool ok = cfg == 0 ? true : chainPrime(chain, 1024, true, true);
            std::mt19937 g(3);
            std::uniform_real_distribution<float> uu(-0.5f, 0.5f);
            const size_t n = static_cast<size_t>(5.0 * sr);
            std::vector<float> L(n), R(n);
            for (size_t i = 0; i < n; ++i) { L[i] = uu(g); R[i] = uu(g); }
            const std::clock_t c0 = std::clock();
            const auto t0 = std::chrono::steady_clock::now();
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 1024);
            const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            const double cpu = static_cast<double>(std::clock() - c0) / CLOCKS_PER_SEC;
            const char* name = cfg == 0 ? "IIR" : cfg == 1 ? "FIR 20 Hz + mono" : "FIR 10 Hz + mono";
            std::printf("  %s %.2f / %.2f %%%s", name, 100.0 * wall / 5.0, 100.0 * cpu / 5.0, ok ? "" : " (NEM KÉSZ)");
            rtOk = rtOk && ok && wall < 5.0;
        }
        std::printf("\n");
    }
    CHECK(rtOk, "minden beállítás a valós időnél gyorsabban fut ezen a gépen (44,1–384 kHz, 1024-es blokk)");
}

namespace mqtest {

/** A késleltető modulok (mélyvágás, EQ, Loudness, mono, limiter) a felhasználó módjaival (a fokozat írja át őket). */
static ParamData delayingParams() {
    ParamData d = transparentParams();
    d.subsonicHz = 20; d.subsonicMode = 0;
    d.set(kFlagMono, true); d.monoMode = 0; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f;
    d.set(kFlagEq, true);
    d.eqMode = 0;
    d.numBands = 1;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
    d.bands[0].freq = 1000.0f; d.bands[0].gainDb = 3.0f; d.bands[0].q = 1.0f;
    d.set(kFlagLoudness, true); d.loudMode = 5;
    d.set(kFlagLimiter, true); d.limOversampling = 0; d.limThresholdDb = 0.0f;
    return d;
}

/** A fokozat a késleltető modulokra írva (sanitize után, ahogy a híd is alkalmazza). */
static ParamData tierParams(int32_t tier) {
    ParamData d = delayingParams();
    liveq::applyTier(d, tier);
    sanitizeParams(d);
    return d;
}

/**
 * A lánc csenddel, amíg a futó beállítás FIR-ágai (mélyvágás, mono) elkészülnek, majd még `extraSec` (a váltás utáni
 * némítás és felúsztatás). Az élő láncon a FIR-ág léptetve IIR is lehet: ilyenkor nem vár rá.
 */
static bool settle(AetherChain& chain, size_t blk, double extraSec) {
    std::vector<float> L(blk), R(blk);
    auto silence = [&](double sec) {
        const size_t blocks = static_cast<size_t>(sec * chain.sampleRate()) / blk + 2;
        for (size_t k = 0; k < blocks; ++k) {
            std::fill(L.begin(), L.end(), 0.0f);
            std::fill(R.begin(), R.end(), 0.0f);
            chain.process(L.data(), R.data(), blk);
        }
    };
    silence(0.05);   // a le-fel úsztatott váltás vége: a params() már a futó beállítás
    const ParamData& p = chain.params();
    const bool needSub = p.subsonicHz > 0 && p.subsonicMode != 0;
    const bool needMix = p.has(kFlagMono) && p.monoMode != 0;
    if ((needSub || needMix) && !firtest::chainPrime(chain, blk, needSub, needMix)) return false;
    silence(extraSec);
    return true;
}

/** Késleltetés keresztkorrelációval: az x[s0 … s0+len) szakasz legjobb illeszkedése a kimenetben, 0 … maxLag között. */
static long xcorrLag(const std::vector<float>& x, const std::vector<float>& y, size_t s0, size_t len, long maxLag) {
    long best = 0;
    double bestC = -1e300;
    for (long k = 0; k <= maxLag; ++k) {
        double c = 0.0;
        const float* a = x.data() + s0;
        const float* b = y.data() + s0 + k;
        for (size_t i = 0; i < len; ++i) c += static_cast<double>(a[i]) * b[i];
        if (c > bestC) { bestC = c; best = k; }
    }
    return best;
}

struct Lag {
    bool ok = false;
    size_t rep = 0;   // a lánc által jelentett késleltetés (dspLatencySamples)
    long lag = -1;    // mért (keresztkorreláció)
};

/** A beállított lánc késleltetése: jelentett és mért (fehér zaj, 1024-es blokk). */
static Lag measureLag(AetherChain& chain, double sr) {
    Lag r;
    const size_t blk = 1024;
    bool ok = settle(chain, blk, 0.2);
    const size_t rep0 = chain.dspLatencySamples(blk);
    ok = ok && settle(chain, blk, static_cast<double>(rep0) / sr + 0.2);
    r.rep = chain.dspLatencySamples(blk);
    const size_t s0 = blk * 4, len = 8192;
    const size_t n = ((s0 + len + r.rep + 8192) / blk + 1) * blk;
    std::mt19937 g(21);
    std::uniform_real_distribution<float> uu(-0.1f, 0.1f);
    std::vector<float> x(n), xr(n);
    for (size_t i = 0; i < n; ++i) { x[i] = uu(g); xr[i] = uu(g); }
    std::vector<float> L = x, R = xr;
    runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, blk);
    r.lag = xcorrLag(x, L, s0, len, static_cast<long>(r.rep) + 4000);
    r.ok = ok && r.rep == rep0;
    return r;
}

} // namespace mqtest

/**
 * Hangminőség (live_quality.hpp): a fokozatok táblázata, az élő út késési korlátja (ParamData::liveCapMs) és a
 * lejátszó saját lánca. Minden fokozat élő és lejátszó oldali késése keresztkorrelációval mérve (48, 96, 192 kHz); az
 * élő út legfeljebb 30 ms; a becslő a jelentett modulkésés fölött és közel hozzá; korlát nélkül a futó beállítás bájtra
 * a felhasználóé; a v16-os beállítás bitre azonos kimenetet ad; CPU minden modullal.
 */
static void testLiveQuality() {
    using namespace mqtest;
    std::printf("[9f] Hangminőség: fokozatok, élő út késési korlátja (30 ms), becslő, mért késés, CPU\n");

    // 1. A fokozatok mezői és az élő út léptetése (a lánc szabálya, feldolgozás nélkül)
    {
        const ParamData low = tierParams(liveq::kTierLow), bal = tierParams(liveq::kTierBalanced),
                        best = tierParams(liveq::kTierBest);
        CHECK(liveq::matchTierParams(low) == liveq::kTierLow && liveq::matchTierParams(bal) == liveq::kTierBalanced &&
                  liveq::matchTierParams(best) == liveq::kTierBest && low.qualityTier == 1 && best.qualityTier == 3 &&
                  best.eqMode == 3 && best.playerEqRank == 16 && best.loudMode == 7 && best.limOversampling == 22 &&
                  bal.eqMode == 3 && bal.playerEqRank == 13 && bal.loudMode == 5 && low.eqMode == 0 && low.loudMode == 2,
              "a három fokozat mezői a táblázat szerint, és a fokozat felismerhető");
        ParamData custom = bal;
        custom.loudMode = 6;
        CHECK(liveq::matchTierParams(custom) == liveq::kTierNone, "eltérő mező: „Egyéni”");

        auto eff = [](const ParamData& d, double sr, bool live, bool lowPower, uint32_t* ov) {
            const auto cOwner = makeChain();
            AetherChain& c = *cOwner;
            c.setLiveCap(live, lowPower);
            c.setSampleRate(sr);
            return c.effectiveFor(d, ov);
        };
        uint32_t ov = 0;
        const ParamData l48 = eff(low, 48000.0, true, false, &ov);
        CHECK(std::memcmp(&l48, &low, sizeof(ParamData)) == 0 && ov == 0, "Kis gépigény: az élő út nem léptet (bájtra azonos)");
        const ParamData b48 = eff(bal, 48000.0, true, false, &ov);
        CHECK(b48.eqMode == 0 && b48.subsonicMode == 0 && b48.monoMode == 0 && b48.loudMode == 2 && b48.limOversampling == 22 &&
                  ov == (liveq::kOvEq | liveq::kOvSubsonic | liveq::kOvMono | liveq::kOvLoud),
              "Kiegyensúlyozott, 48 kHz élő: EQ / mélyvágás / mono IIR, Loudness 2, limiter 22 (léptetés 0x%02X)", ov);
        const ParamData e48 = eff(best, 48000.0, true, false, &ov);
        const ParamData e192 = eff(best, 192000.0, true, false, nullptr);
        const ParamData ePi = eff(best, 48000.0, true, true, nullptr);
        CHECK(e48.loudMode == 0 && e48.limOversampling == 22 && e192.loudMode == 2 && ePi.loudMode == 2 &&
                  e48.eqMode == 0 && e192.eqMode == 0,
              "Legjobb élő: 48 kHz-en Loudness IIR, 192 kHz-en és Pi-n 2-es mód (%d / %d / %d)", e48.loudMode, e192.loudMode,
              ePi.loudMode);
        // 176,4 kHz-től nincs késleltetés nélküli Loudness: a 0-s mód nem lépés lefelé, a léptetés jelzése is csak akkor
        // van, ha a mód tényleg változott
        {
            ParamData q = transparentParams();
            q.set(kFlagLoudness, true); q.loudMode = 0;
            q.set(kFlagLimiter, true); q.limOversampling = 22; q.limLookaheadMs = 8.0f; q.liveCapMs = 10;
            sanitizeParams(q);
            uint32_t o0 = 0, o1 = 0, o5 = 0;
            const ParamData r0 = eff(q, 192000.0, true, false, &o0);
            q.loudMode = 1;
            const ParamData r1 = eff(q, 192000.0, true, false, &o1);
            q.loudMode = 5;
            const ParamData r5 = eff(q, 192000.0, true, false, &o5);
            CHECK(r0.loudMode == 0 && o0 == liveq::kOvLimiter && r1.loudMode == 1 && o1 == liveq::kOvLimiter &&
                      r5.loudMode == 2 && o5 == (liveq::kOvLoud | liveq::kOvLimiter),
                  "192 kHz, 10 ms korlát: Loudness 0 -> %d (0x%02X), 1 -> %d (0x%02X), 5 -> %d (0x%02X)", r0.loudMode, o0,
                  r1.loudMode, o1, r5.loudMode, o5);
        }
        // Korlát nélkül (lejátszó lánca, vagy liveCapMs = 0): bájtra a felhasználóé
        ParamData noCap = best;
        noCap.liveCapMs = 0;
        uint32_t ov2 = 1, ov3 = 1;
        const ParamData p48 = eff(best, 48000.0, false, false, &ov2);
        const ParamData n48 = eff(noCap, 48000.0, true, false, &ov3);
        CHECK(std::memcmp(&p48, &best, sizeof(ParamData)) == 0 && std::memcmp(&n48, &noCap, sizeof(ParamData)) == 0 &&
                  ov2 == 0 && ov3 == 0,
              "korlát nélkül (lejátszó lánca, liveCapMs 0) a hatásos beállítás bájtra a felhasználóé");
        // A szintek, a görbék, a be/ki állapot nem változik: csak a módok
        ParamData back = e48;
        back.eqMode = best.eqMode; back.subsonicMode = best.subsonicMode; back.monoMode = best.monoMode;
        back.loudMode = best.loudMode; back.limOversampling = best.limOversampling;
        CHECK(std::memcmp(&back, &best, sizeof(ParamData)) == 0, "élő léptetés: a módokon kívül minden bájt azonos");
    }

    // 2. A becslő (liveq::chainLatency) a lánc jelentett modulkésése fölött, és legfeljebb a túlmintavételező
    //    becsült részével nagyobb (a Loudness, a mélyvágás és a mono pontos)
    {
        bool estOk = true;
        int cases = 0;
        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 }) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            chain.startWorker();
            const uint32_t rate = static_cast<uint32_t>(sr);
            const liveq::FirLatency fir = chain.firLatency();
            const liveq::FirLatency firRef = liveq::firLatencyFor(rate);
            bool firSame = std::memcmp(&fir, &firRef, sizeof(fir)) == 0;
            if (!firSame) { estOk = false; std::printf("    %.0f Hz: a lánc és a becslő FIR-késése eltér\n", sr); }
            struct Cfg { int32_t eq, dec, loud, lim; bool fir; };
            std::vector<Cfg> cfgs;
            for (int32_t eq = 0; eq <= 3; ++eq)
                for (int32_t dec = 0; dec <= 3; dec += 3) cfgs.push_back({ eq, dec, 0, 0, false });
            // loud: 0 = kikapcsolva, 1–7 = FFT, 8 = bekapcsolva IIR (0-s) módban (192 kHz-en helyette FFT 512 fut)
            for (int32_t loud = 1; loud <= 8; ++loud) cfgs.push_back({ 0, 0, loud, 0, false });
            cfgs.push_back({ 0, 0, 0, 22, false });
            if (sr == 48000.0 || sr == 192000.0) cfgs.push_back({ 0, 0, 0, 0, true });
            for (const Cfg& c : cfgs) {
                ParamData d = delayingParams();
                d.eqMode = c.eq; d.eqDecramp = c.dec;
                d.set(kFlagLoudness, c.loud != 0); d.loudMode = c.loud == 8 ? 0 : c.loud;
                d.limOversampling = c.lim;
                d.subsonicMode = c.fir ? 1 : 0; d.monoMode = c.fir ? 1 : 0;
                sanitizeParams(d);
                chain.applyParamsRT(d);
                if (!settle(chain, 1024, 0.02)) { estOk = false; std::printf("    %.0f Hz: a FIR-ágak nem készültek el\n", sr); continue; }
                const size_t eqR = chain.eqLatencySamples(), loudR = chain.loudnessLatencySamples(),
                             limR = chain.limiterLatencySamples(), subR = chain.subsonicLatencySamples(),
                             monoR = chain.monoLatencySamples();
                const ParamData& p = chain.params();
                const size_t eqE = liveq::eqLatency(p, rate), loudE = p.has(kFlagLoudness) ? liveq::loudnessLatency(p.loudMode, rate) : 0,
                             limE = liveq::limiterLatency(p, rate), subE = liveq::subsonicLatency(p, rate),
                             monoE = liveq::monoLatency(p, fir);
                const bool ok = eqE >= eqR && eqE - eqR <= liveq::kOversamplerMaxLatency && loudE == loudR &&
                                (c.loud != 8 || loudR == (rate >= 176400 ? size_t{2048} : size_t{0})) &&
                                limE >= limR && limE - limR <= 2 * liveq::kOversamplerMaxLatency + 2 && subE == subR && monoE == monoR;
                ++cases;
                if (!ok) {
                    estOk = false;
                    std::printf("    %.0f Hz eq %d dec %d loud %d lim %d fir %d: EQ %zu/%zu, Loud %zu/%zu, lim %zu/%zu, "
                                "sub %zu/%zu, mono %zu/%zu (becsült/jelentett)\n",
                                sr, c.eq, c.dec, c.loud, c.lim, c.fir ? 1 : 0, eqE, eqR, loudE, loudR, limE, limR, subE, subR,
                                monoE, monoR);
                }
            }
        }
        CHECK(estOk, "becslő: %d eset (44,1–192 kHz, EQ-mód × decramp, Loudness 0–7, limiter-túlmintavételezés, FIR-ágak): "
                     "becsült >= jelentett, a különbség legfeljebb a túlmintavételező", cases);
    }

    // 3. Minden fokozat élő és lejátszó oldali késése keresztkorrelációval (48, 96, 192 kHz); az élő út <= 30 ms
    {
        bool allOk = true, liveCapOk = true;
        for (double sr : { 48000.0, 96000.0, 192000.0 }) {
            for (int32_t tier = liveq::kTierLow; tier <= liveq::kTierBest; ++tier) {
                for (int live = 1; live >= 0; --live) {
                    const auto chainOwner = makeChain();
                    AetherChain& chain = *chainOwner;
                    chain.setLiveCap(live != 0);
                    chain.setSampleRate(sr);
                    chain.startWorker();
                    chain.applyParamsRT(tierParams(tier));
                    const Lag m = measureLag(chain, sr);
                    const uint32_t rate = static_cast<uint32_t>(sr);
                    const size_t est = liveq::chainLatency(chain.params(), rate, chain.firLatency());
                    const double ms = 1000.0 * static_cast<double>(m.lag) / sr;
                    const bool ok = m.ok && std::labs(m.lag - static_cast<long>(m.rep)) <= 2 && est >= m.rep;
                    allOk = allOk && ok;
                    if (live) liveCapOk = liveCapOk && m.lag >= 0 && ms <= 30.0;
                    std::printf("         %5.1f kHz %-16s %s: mért %6ld minta (%6.1f ms), jelentett %6zu, becsült %6zu; "
                                "EQ %d, Loudness %d, mélyvágás %d, mono %d, limiter %d%s\n",
                                sr / 1000.0, tier == 1 ? "Kis gépigény" : tier == 2 ? "Kiegyensúlyozott" : "Legjobb",
                                live ? "élő     " : "lejátszó", m.lag, ms, m.rep, est, chain.params().eqMode,
                                chain.params().loudMode, chain.params().subsonicMode, chain.params().monoMode,
                                chain.params().limOversampling, ok ? "" : "  <-- HIBA");
                }
            }
        }
        CHECK(allOk, "minden fokozat, élő és lejátszó: a mért késés = a jelentett (±2 minta), a becsült >= a jelentett");
        CHECK(liveCapOk, "az élő út minden fokozatban és rátán legfeljebb 30 ms (mérve)");
    }

    // 4. A korlát mintában rátafüggő: mintavétel-váltáskor a lánc a mentett beállításból újra léptet
    {
        ParamData d = transparentParams();
        d.set(kFlagLimiter, true); d.limOversampling = 22; d.limLookaheadMs = 8.0f;
        d.liveCapMs = 10;   // 8 ms + 126 minta: 48 kHz-en 10,6 ms (léptet), 192 kHz-en 8,7 ms (nem)
        sanitizeParams(d);
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setLiveCap(true);
        chain.setSampleRate(48000.0);
        chain.applyParamsRT(d);
        settle(chain, 480, 0.0);   // a le-fel úsztatott váltás végén lép életbe
        const bool at48 =chain.params().limOversampling == 0 && chain.activeLiveOverrides() == liveq::kOvLimiter;
        chain.setSampleRate(192000.0);
        const bool at192 = chain.params().limOversampling == 22 && chain.activeLiveOverrides() == 0;
        chain.setSampleRate(48000.0);
        const bool back48 = chain.params().limOversampling == 0 && chain.activeLiveOverrides() == liveq::kOvLimiter;
        CHECK(at48 && at192 && back48, "rátaváltás: 48 kHz-en a limiter túlmintavételezése lelép, 192 kHz-en visszaáll, "
                                       "48 kHz-en újra lelép");
    }

    // 4b. Futás közbeni átkapcsolás (M1b, a hangforrás szerinti döntés): setLiveCap egy másik szálról, a következő
    //     process() a mentett beállítást az új korláttal alkalmazza; a mért késés követi
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setLiveCap(true);
        chain.setSampleRate(48000.0);
        chain.startWorker();
        const ParamData best = tierParams(liveq::kTierBest);
        chain.applyParamsRT(best);
        const Lag capped = measureLag(chain, 48000.0);
        const bool cappedOk = chain.params().eqMode == 0 && chain.activeLiveOverrides() != 0;
        std::thread off([&] { chain.setLiveCap(false); });
        off.join();
        const Lag open = measureLag(chain, 48000.0);
        const bool openOk = chain.params().eqMode == 3 && chain.params().loudMode == 7 && chain.activeLiveOverrides() == 0 &&
                            std::memcmp(&chain.params(), &best, sizeof(ParamData)) == 0;
        chain.setLiveCap(true);
        const Lag again = measureLag(chain, 48000.0);
        const bool againOk = chain.params().eqMode == 0 && chain.activeLiveOverrides() != 0;
        CHECK(capped.ok && open.ok && again.ok && cappedOk && openOk && againOk &&
                  std::labs(capped.lag - static_cast<long>(capped.rep)) <= 2 && std::labs(open.lag - static_cast<long>(open.rep)) <= 2 &&
                  capped.rep * 1000.0 / 48000.0 <= 30.0 && open.rep * 1000.0 / 48000.0 > 100.0 && again.rep == capped.rep,
              "futás közben ki-be: korláttal %.1f ms (mért %ld), korlát nélkül %.1f ms (mért %ld, a mentett beállítás bájtra), "
              "vissza %.1f ms", capped.rep * 1000.0 / 48000.0, capped.lag, open.rep * 1000.0 / 48000.0, open.lag,
              again.rep * 1000.0 / 48000.0);
        chain.stopWorker();
    }

    // 4c. Előtte / utána, fokozatonként és mérve: a mentett lánc, és amit böngészőnél a plugin (motor) kap
    for (int32_t tier = liveq::kTierLow; tier <= liveq::kTierBest; ++tier) {
        const ParamData d = tierParams(tier);
        long lag[2] = { -1, -1 };
        for (const int k : { 0, 1 }) {
            const auto chainOwner = makeChain();
            chainOwner->setSampleRate(48000.0);
            chainOwner->startWorker();
            chainOwner->applyParamsRT(k ? liveq::pluginLiveParams(d, 48000, liveq::firLatencyFor(48000)) : d);
            const Lag m = measureLag(*chainOwner, 48000.0);
            if (m.ok) lag[k] = m.lag;
            chainOwner->stopWorker();
        }
        CHECK(lag[0] >= 0 && lag[1] >= 0 && lag[1] <= 30 * 48 && lag[1] <= lag[0], "%s: mért késés %.1f ms -> böngészőnél %.1f ms",
              liveq::tierName(tier), lag[0] / 48.0, lag[1] / 48.0);
    }

    // 4d. A váltás hallható része szóló hang mellett (böngésző indul): 1 kHz-es szinusz; mennyi ideig halk, és van-e ugrás.
    //     A pluginút (a motor léptetett beállítást küld) és a setLiveCap ugyanaz a váltás.
    for (const bool plugin : { false, true }) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(48000.0);
        chain.startWorker();
        const ParamData best = tierParams(liveq::kTierBest);
        chain.applyParamsRT(best);
        settle(chain, 480, 1.0);
        double phase = 0.0;
        auto play = [&](double sec) {
            std::vector<float> L(static_cast<size_t>(sec * 48000.0)), R;
            for (float& x : L) { x = 0.1f * static_cast<float>(std::sin(phase)); phase = std::fmod(phase + 2.0 * M_PI * 1000.0 / 48000.0, 2.0 * M_PI); }
            R = L;
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 480);
            return L;
        };
        play(4.0);
        const std::vector<float> steady = play(0.5);
        float peak = 0.0f, step = 0.0f;
        for (size_t i = 1; i < steady.size(); ++i) { peak = std::max(peak, std::fabs(steady[i])); step = std::max(step, std::fabs(steady[i] - steady[i - 1])); }
        if (plugin) chain.applyParamsRT(liveq::pluginLiveParams(best, 48000, liveq::firLatencyFor(48000)));
        else chain.setLiveCap(true);
        const std::vector<float> out = play(0.5);
        size_t first = out.size(), last = 0;
        float jump = 0.0f;
        for (size_t i = 48; i < out.size(); i += 48) {   // 1 ms-os ablak (a szinusz egy periódusa)
            float p = 0.0f;
            for (size_t k = i - 48; k < i; ++k) p = std::max(p, std::fabs(out[k]));
            if (p < 0.5f * peak) { first = std::min(first, i); last = i; }
        }
        for (size_t i = 1; i < out.size(); ++i) jump = std::max(jump, std::fabs(out[i] - out[i - 1]));
        const double gapMs = last >= first ? (last - first + 48) / 48.0 : 0.0;
        CHECK(peak > 0.02f && chain.params().eqMode == 0 && gapMs <= 40.0 && jump <= step * 1.5f,
              "rövidre váltás szóló hang mellett (%s): %.0f ms halkulás, a legnagyobb ugrás a szinusz lépésének %.2f-szorosa",
              plugin ? "plugin" : "setLiveCap", gapMs, step > 0.0f ? jump / step : 0.0f);
        chain.stopWorker();
    }

    // 5. Bitpontos összevetések: (a) a v16-os bájtokból betöltött beállítás az élő láncon bitre azonos kimenetet ad;
    //    (b) a Kis gépigény élő és lejátszó lánca bitre azonos (az élő út nem léptet)
    {
        auto run = [&](const ParamData& d, bool live) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setLiveCap(live);
            chain.setSampleRate(48000.0);
            chain.startWorker();
            chain.applyParamsRT(d);
            settle(chain, 480, 1.0);
            std::mt19937 g(11);
            std::uniform_real_distribution<float> uu(-0.3f, 0.3f);
            std::vector<float> L(96000), R(96000);
            for (size_t i = 0; i < L.size(); ++i) { L[i] = uu(g); R[i] = uu(g); }
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 480);
            L.insert(L.end(), R.begin(), R.end());
            return L;
        };
        ParamData u = tierParams(liveq::kTierBalanced);
        u.set(kFlagBass, true); u.set(kFlagCrossfeed, true); u.set(kFlagStereoTools, true);
        u.playerEqRank = 0; u.qualityTier = 0;   // a v16-os fájlban ezek nincsenek (alapérték)
        ParamData fromV16{};
        const bool loaded = loadParamBytes(reinterpret_cast<const char*>(&u), kParamSizeV16, 16,
                                           static_cast<uint32_t>(kParamSizeV16), fromV16);
        const std::vector<float> a = run(u, true), b = run(fromV16, true);
        CHECK(loaded && fromV16.liveCapMs == kLiveCapDefaultMs && a.size() == b.size() &&
                  std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0,
              "v16-os beállítás az élő láncon: a kimenet bitre azonos (%zu minta, memcmp)", a.size());
        const ParamData low = tierParams(liveq::kTierLow);
        const std::vector<float> c = run(low, true), e = run(low, false);
        CHECK(c.size() == e.size() && std::memcmp(c.data(), e.data(), c.size() * sizeof(float)) == 0,
              "Kis gépigény: az élő és a lejátszó lánc kimenete bitre azonos (%zu minta, memcmp)", c.size());
    }

    // 6. CPU: minden modul bekapcsolva (Magic Touch, EQ 5 sáv, Loudness, Bass, Stereo Tools, Mono + mélyvágás,
    //    Crossfeed, Convolver 0,5 s-os IR, Autogain, kimeneti fokozat + dither, limiter), Legjobb fokozat, élő és
    //    lejátszó lánc, 1024-es blokk
    std::printf("         CPU, minden modul, Legjobb fokozat (a valós idő %%-ában; fal-idő a hívó szálon / CPU az összes szálon):\n");
    bool rt48 = true;
    for (double sr : { 48000.0, 192000.0 }) {
        std::printf("         %6.1f kHz:", sr / 1000.0);
        for (int live = 1; live >= 0; --live) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setLiveCap(live != 0);
            chain.setSampleRate(sr);
            chain.startWorker();
            {
                IrData ir;
                ir.sampleRate = static_cast<uint32_t>(sr);
                std::mt19937 g(9);
                std::normal_distribution<float> nd(0.0f, 0.2f);
                ir.left.resize(static_cast<size_t>(0.5 * sr));
                ir.right.resize(ir.left.size());
                for (size_t i = 0; i < ir.left.size(); ++i) {
                    const float env = std::exp(-static_cast<float>(i) / static_cast<float>(0.05 * sr));
                    ir.left[i] = nd(g) * env;
                    ir.right[i] = nd(g) * env;
                }
                chain.submitIr(std::move(ir));
            }
            ParamData d = tierParams(liveq::kTierBest);
            d.set(kFlagMagic, true); d.magicAmount = 50.0f;
            d.numBands = 5;
            for (uint32_t k = 0; k < 5; ++k) {
                d.bands[k].type = static_cast<int32_t>(EqBandType::Bell);
                d.bands[k].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
                d.bands[k].freq = 60.0f * std::pow(4.0f, static_cast<float>(k));
                d.bands[k].gainDb = (k & 1) ? -2.0f : 2.0f;
                d.bands[k].q = 1.0f;
            }
            d.set(kFlagBass, true); d.set(kFlagStereoTools, true); d.set(kFlagCrossfeed, true);
            d.set(kFlagConvolver, true); d.set(kFlagAutogain, true);
            d.set(kFlagOutStage, true); d.chDelayMs[0] = 1.0f; d.ditherMode = 2; d.ditherBits = 24;
            d.limThresholdDb = -1.0f;
            chain.applyParamsRT(d);
            const size_t blk = 1024;
            bool ok = settle(chain, blk, 0.1);
            // A konvolver példánya a háttérszálon készül el a blokkmérethez
            std::vector<float> zl(blk), zr(blk);
            for (int it = 0; it < 20000 && !chain.convolverActive(); ++it) {
                std::fill(zl.begin(), zl.end(), 0.0f);
                std::fill(zr.begin(), zr.end(), 0.0f);
                chain.process(zl.data(), zr.data(), blk);
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            ok = ok && chain.convolverActive() && settle(chain, blk, static_cast<double>(chain.dspLatencySamples(blk)) / sr + 0.1);
            const double secs = 3.0;
            const size_t n = static_cast<size_t>(secs * sr);
            std::mt19937 g(3);
            std::uniform_real_distribution<float> uu(-0.3f, 0.3f);
            std::vector<float> L(n), R(n);
            for (size_t i = 0; i < n; ++i) { L[i] = uu(g); R[i] = uu(g); }
            const std::clock_t c0 = std::clock();
            const auto t0 = std::chrono::steady_clock::now();
            runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, blk);
            const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            const double cpu = static_cast<double>(std::clock() - c0) / CLOCKS_PER_SEC;
            std::printf("  %s: %.1f / %.1f %% (késleltetés %.0f ms)%s", live ? "élő" : "lejátszó", 100.0 * wall / secs,
                        100.0 * cpu / secs, 1000.0 * chain.dspLatencySamples(blk) / sr, ok ? "" : " (NEM KÉSZ)");
            if (sr == 48000.0) rt48 = rt48 && ok && wall < secs;
        }
        std::printf("\n");
    }
    CHECK(rt48, "48 kHz-en minden modullal, Legjobb fokozatban, élő és lejátszó láncon is a valós időnél gyorsabb (1024-es blokk)");
}

namespace m2test {
using player::ChainPlayerDsp;

/** A ChainPlayerDsp (a lejátszó valódi lánca) feldolgozása váltott soros (interleaved) blokkokban, mint a kimenet szála. */
static void runPlayer(ChainPlayerDsp& d, std::vector<float>& L, std::vector<float>& R, size_t blk) {
    std::vector<float> lr(blk * 2);
    for (size_t off = 0; off < L.size(); off += blk) {
        const size_t m = std::min(blk, L.size() - off);
        for (size_t i = 0; i < m; ++i) { lr[2 * i] = L[off + i]; lr[2 * i + 1] = R[off + i]; }
        d.process(lr.data(), m);
        for (size_t i = 0; i < m; ++i) { L[off + i] = lr[2 * i]; R[off + i] = lr[2 * i + 1]; }
    }
}

static void playerSilence(ChainPlayerDsp& d, double sec, double sr, size_t blk) {
    std::vector<float> L(static_cast<size_t>(sec * sr) / blk * blk + blk), R(L.size());
    runPlayer(d, L, R, blk);
}

/**
 * Keresztkorreláció egy ablakban: a legjobb késés [lo, hi] között, és a normált korreláció ott. Fehér zajnál az
 * ablakon kívüli valódi késés a normált értéken látszik (≈ 0), így a szűk ablak nem ad hamis egyezést.
 */
static long xcorrWin(const std::vector<float>& x, const std::vector<float>& y, size_t s0, size_t len, long lo, long hi,
                     double* norm) {
    long best = lo;
    double bestC = -1e300;
    for (long k = std::max(0L, lo); k <= hi; ++k) {
        if (s0 + k + len > y.size()) break;
        double c = 0.0;
        const float* a = x.data() + s0;
        const float* b = y.data() + s0 + k;
        for (size_t i = 0; i < len; ++i) c += static_cast<double>(a[i]) * b[i];
        if (c > bestC) { bestC = c; best = k; }
    }
    double ex = 0.0, ey = 0.0;
    for (size_t i = 0; i < len; ++i) {
        ex += static_cast<double>(x[s0 + i]) * x[s0 + i];
        ey += static_cast<double>(y[s0 + best + i]) * y[s0 + best + i];
    }
    if (norm) *norm = ex > 0 && ey > 0 ? bestC / std::sqrt(ex * ey) : 0.0;
    return best;
}

/** Fehér zaj a láncon (AetherChain vagy ChainPlayerDsp: `run`), a késés ablakos keresztkorrelációval a jelentett körül. */
template <class Run>
static long lagAround(Run&& run, size_t rep, size_t blk, long win, double* norm) {
    const size_t s0 = blk * 4, len = 8192;
    const size_t n = ((s0 + len + rep + static_cast<size_t>(win) + 8192) / blk + 1) * blk;
    std::mt19937 g(33);
    std::uniform_real_distribution<float> uu(-0.1f, 0.1f);
    std::vector<float> x(n), xr(n);
    for (size_t i = 0; i < n; ++i) { x[i] = uu(g); xr[i] = uu(g); }
    std::vector<float> L = x, R = xr;
    run(L, R);
    return xcorrWin(x, L, s0, len, static_cast<long>(rep) - win, static_cast<long>(rep) + win, norm);
}

/** Lejátszó-lánc beállítás: egy +3 dB-es harang 1 kHz-en a megadott EQ-módban, a lejátszó alaprangjával. */
/**
 * A lejátszó lánca a kupacon, mint a motorban (pipewire_plugin.cpp: make_unique; macOS: a kupacon lévő Core tagja). A
 * ChainPlayerDsp ~610 KB (a megjelenítő 512 KB-os gyűrűje is benne van): a vermen a Windows 1 MB-os főszál-vermét két
 * egymásba ágyazott keret túllépi (0xC00000FD, a windows-tests CI-ben így omlott össze a test_dsp).
 */
static std::unique_ptr<ChainPlayerDsp> makePlayer(const ParamData& d) { return std::make_unique<ChainPlayerDsp>(d); }

static ParamData eqOnly(int32_t eqMode, int32_t rankBase) {
    ParamData d = bellParams(static_cast<int32_t>(EqFilterMode::ApoDr), eqMode);
    d.bands[0].gainDb = 3.0f;
    d.playerEqRank = rankBase;
    sanitizeParams(d);
    return d;
}

} // namespace m2test

/**
 * Hangminőség M2: a lejátszó hosszú szűrői (ChainPlayerDsp). Az EQ-rang a lejátszó láncán ParamData::playerEqRank
 * szerint, felső határa minden rátán 16 (ee::Equalizer::kMaxRank; a 17-es és a 18-as rangon az LSP FFT-je hibás,
 * mérve); a késés keresztkorrelációval = a jelentett; a teljes lejátszói késés <= 5 s; az élő lánc automatikus rangon
 * marad; futás közbeni rangváltás; ürítés (tekerés / szünet / kézi váltás) után nincs régi hang, a konvolver
 * utózengése sem; a hangerő a láncon kívül, azonnal hat.
 */
static void testPlayerLongFilter() {
    using namespace mqtest;
    using namespace m2test;
    std::printf("[9g] Hangminőség M2: hosszú szűrők a lejátszón (EQ-rang 16-ig, Loudness 7, ürítés, hangerő)\n");
    const double rates[] = { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 };

    // 1. A rang: alaprangból a rátával nő, legfeljebb 16; 0 = automatikus (az élő láncoké)
    {
        bool ok = true;
        const uint32_t rs[] = { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
        for (uint32_t r : rs) {
            const uint32_t a = ee::Equalizer::firRankFor(r);
            ok = ok && ee::Equalizer::rankFor(r, 0) == a && ee::Equalizer::rankFor(r, 16) == 16 &&
                 ee::Equalizer::rankFor(r, 13) == std::min<uint32_t>(13 + (a - 12), 16) &&
                 ee::Equalizer::rankFor(r, 99) == 16 && ee::Equalizer::rankFor(r, 5) == a;
        }
        CHECK(ok && ee::Equalizer::kMaxRank == 16,
              "rang: 16-os alap minden rátán 16; 13-as alap a rátával nő (13/14/15/16), legfeljebb 16; 0 = automatikus");
    }

    // 2. Rang 16, EQ SPM és FIR módban, 44,1–384 kHz: a lejátszó lánca (ChainPlayerDsp) a 16-os rangon fut, a mért
    //    késés (keresztkorreláció) = a jelentett = a becsült (liveq::eqLatency, lejátszói rang)
    {
        bool allOk = true;
        const size_t blk = 1024;
        for (int32_t mode : { static_cast<int32_t>(EqMode::Spm), static_cast<int32_t>(EqMode::Fir) }) {
            for (double sr : rates) {
                const ParamData d = eqOnly(mode, 16);
                const auto owner = makePlayer(d);
                ChainPlayerDsp& dsp = *owner;
                dsp.prepare(static_cast<uint32_t>(sr), blk, 0);
                playerSilence(dsp, 0.1, sr, blk);
                const size_t rep0 = dsp.latencySamples();
                playerSilence(dsp, static_cast<double>(rep0) / sr + 0.2, sr, blk);
                const size_t rep = dsp.latencySamples();
                double norm = 0.0;
                const long lag = lagAround([&](std::vector<float>& L, std::vector<float>& R) { runPlayer(dsp, L, R, blk); },
                                           rep, blk, 3000, &norm);
                const size_t est = liveq::eqLatency(d, static_cast<uint32_t>(sr), true);
                const size_t n16 = size_t{1} << 16;
                const size_t want = mode == static_cast<int32_t>(EqMode::Spm) ? n16 : n16 + n16 / 2;
                const bool ok = dsp.eqRank() == 16 && rep == rep0 && std::labs(lag - static_cast<long>(rep)) <= 2 &&
                                norm > 0.8 && est >= rep && est - rep <= liveq::kOversamplerMaxLatency && rep >= want &&
                                rep - want <= liveq::kOversamplerMaxLatency;
                allOk = allOk && ok;
                std::printf("         %5.1f kHz EQ %s rang %zu: mért %6ld minta (%7.1f ms, korr. %.3f), jelentett %6zu, becsült %6zu%s\n",
                            sr / 1000.0, mode == static_cast<int32_t>(EqMode::Spm) ? "SPM" : "FIR", dsp.eqRank(), lag,
                            1000.0 * static_cast<double>(lag) / sr, norm, rep, est, ok ? "" : "  <-- HIBA");
            }
        }
        CHECK(allOk, "rang 16 (SPM: 65536, FIR: 98304 minta), 44,1–384 kHz: a mért késés = a jelentett (±2 minta) = a becsült");
    }

    // 3. A teljes lejátszói lánc (Legjobb fokozat: EQ SPM, Loudness 7, mélyvágás és mono FIR, limiter 22) alaprang
    //    szerint 12–16 és rátánként: mért = jelentett, és a felmintavételezéssel (libsoxr Referencia, legfeljebb 373 ms,
    //    mérve: terv-hangminoseg-ablak 1.4) együtt is <= 5 s. Az alaprang = ParamData::playerEqRank (a fokozat írja).
    {
        bool allOk = true;
        double worstMs = 0.0;
        std::printf("         Lejátszói lánc, Legjobb fokozat, ms (mért; a zárójelben a futó EQ-rang):\n");
        std::printf("         alaprang |  44,1 kHz  |   48 kHz   |   96 kHz   |  192 kHz   |  384 kHz\n");
        for (int32_t base = 12; base <= 16; ++base) {
            std::printf("            %2d    ", base);
            for (double sr : rates) {
                const auto chainOwner = makeChain();
                AetherChain& chain = *chainOwner;
                chain.setSampleRate(sr);
                chain.setPlayerEqRank(base);
                chain.setSampleRate(sr);
                chain.startWorker();
                ParamData d = tierParams(liveq::kTierBest);
                d.playerEqRank = base;
                chain.applyParamsRT(d);
                const size_t blk = 1024;
                bool ok = settle(chain, blk, 0.2);
                const size_t rep0 = chain.dspLatencySamples(blk);
                ok = ok && settle(chain, blk, static_cast<double>(rep0) / sr + 0.2);
                const size_t rep = chain.dspLatencySamples(blk);
                double norm = 0.0;
                const long lag = lagAround([&](std::vector<float>& L, std::vector<float>& R) {
                    runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, blk);
                }, rep, blk, 3000, &norm);
                const uint32_t rate = static_cast<uint32_t>(sr);
                const size_t est = liveq::chainLatency(chain.params(), rate, chain.firLatency(), true);
                ok = ok && rep == rep0 && std::labs(lag - static_cast<long>(rep)) <= 2 && norm > 0.5 && est >= rep &&
                     chain.eqFirRank() == ee::Equalizer::rankFor(rate, base) && chain.params().loudMode == 7;
                const double ms = 1000.0 * static_cast<double>(lag) / sr;
                worstMs = std::max(worstMs, ms);
                allOk = allOk && ok;
                std::printf("| %6.1f (%zu)%s", ms, chain.eqFirRank(), ok ? " " : "!");
                chain.stopWorker();
            }
            std::printf("\n");
        }
        CHECK(allOk, "Legjobb fokozat, alaprang 12–16, 44,1–384 kHz: mért = jelentett (±2 minta), a becslő nem kevesebb, a rang a rankFor szerint");
        CHECK(worstMs + 373.0 <= 5000.0, "a legnagyobb lejátszói lánckésés %.0f ms + felmintavételezés (Referencia) legfeljebb 373 ms = %.0f ms <= 5 s",
              worstMs, worstMs + 373.0);
    }

    // 4. Az élő lánc (setPlayerEqRank nélkül) a 16-os playerEqRank mellett is az automatikus rangon marad
    {
        bool ok = true;
        for (double sr : { 48000.0, 192000.0 }) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setLiveCap(false);   // korlát nélkül is: a rang csak a lejátszó láncán nő
            chain.setSampleRate(sr);
            chain.applyParamsRT(eqOnly(static_cast<int32_t>(EqMode::Spm), 16));
            settle(chain, 1024, 0.05);
            ok = ok && chain.eqFirRank() == ee::Equalizer::firRankFor(static_cast<uint32_t>(sr));
        }
        CHECK(ok, "az élő lánc (rendszerhang) a playerEqRank 16 mellett is az automatikus rangon fut (48 kHz: 13, 192 kHz: 15)");
    }

    // 5. Futás közbeni rangváltás (másik szálról, mint a motor setParams-a): a lánc le-fel úsztatással veszi át, a
    //    kimenet nem ugrik (a szinusz burkolója legfeljebb a bemeneté), utána a mért késés az új rangé
    {
        const double sr = 48000.0;
        const size_t blk = 512;
        const auto owner = makePlayer(eqOnly(static_cast<int32_t>(EqMode::Spm), 13));
        ChainPlayerDsp& dsp = *owner;
        dsp.prepare(static_cast<uint32_t>(sr), blk, 0);
        playerSilence(dsp, 0.5, sr, blk);
        const size_t r13 = dsp.eqRank(), lat13 = dsp.latencySamples();
        std::thread t([&] { dsp.setParams(eqOnly(static_cast<int32_t>(EqMode::Spm), 16)); });
        t.join();
        // szinusz a váltás alatt: a kimenet sehol nem lépi túl a bemenet 1,5-szeresét (a +3 dB-es harang 1 kHz-en
        // 1,41-szeres), és nincs ugrás
        std::vector<float> L = sine(1000.0, 0.5, static_cast<size_t>(4.0 * sr), sr), R = L;
        runPlayer(dsp, L, R, blk);
        float peak = 0.0f;
        for (float v : L) peak = std::max(peak, std::fabs(v));
        const size_t r16 = dsp.eqRank(), lat16 = dsp.latencySamples();
        playerSilence(dsp, static_cast<double>(lat16) / sr + 0.2, sr, blk);
        double norm = 0.0;
        const long lag = lagAround([&](std::vector<float>& a, std::vector<float>& b) { runPlayer(dsp, a, b, blk); }, lat16,
                                   blk, 3000, &norm);
        CHECK(r13 == 13 && lat13 >= (size_t{1} << 13) && lat13 < (size_t{1} << 14) && r16 == 16 &&
                  lat16 >= (size_t{1} << 16) && lat16 < (size_t{1} << 16) + 2048 && peak <= 0.5f * 1.5f &&
                  std::labs(lag - static_cast<long>(lat16)) <= 2 && norm > 0.8,
              "futás közben 13 -> 16: átvéve (rang %zu -> %zu, késés %zu -> %zu, mért %ld), a kimenet csúcsa %.3f (bemenet 0,5)",
              r13, r16, lat13, lat16, lag, peak);
    }

    // 6. Ürítés (tekerés, szünet, kézi váltás: ExclusiveDsp::flush): utána csak a csend kimenete csend, a konvolver
    //    utózengése sem szól; ugyanez ürítés nélkül hangot ad (a próba érzékeny). Utána a lánc újra helyesen szól.
    {
        const double sr = 48000.0;
        const size_t blk = 1024;
        auto build = [&](ChainPlayerDsp& dsp) {
            IrData ir;
            ir.sampleRate = static_cast<uint32_t>(sr);
            ir.left.assign(static_cast<size_t>(0.5 * sr), 0.0f);
            ir.right = ir.left;
            // közvetlen hang és három visszhang (0,1 / 0,3 / 0,45 s): az utózengés 0,45 s-ig tart, a szint mérsékelt
            ir.left[0] = 1.0f;
            ir.left[static_cast<size_t>(0.10 * sr)] = 0.5f;
            ir.left[static_cast<size_t>(0.30 * sr)] = 0.3f;
            ir.left[static_cast<size_t>(0.45 * sr)] = 0.2f;
            ir.right = ir.left;
            dsp.submitIr(std::move(ir));
            dsp.prepare(static_cast<uint32_t>(sr), blk, 0);
            for (int it = 0; it < 20000 && !dsp.convolverActive(); ++it) {   // a példány a háttérszálon készül
                playerSilence(dsp, 0.02, sr, blk);
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            playerSilence(dsp, 2.5, sr, blk);
            return dsp.convolverActive();
        };
        ParamData best = tierParams(liveq::kTierBest);
        best.subsonicMode = 0; best.monoMode = 0;   // IIR ágak: a próba nem vár a FIR-ágakra
        best.set(kFlagConvolver, true);
        sanitizeParams(best);
        ParamData convOnly = transparentParams();   // csak a konvolver: az utózengés ürítése önmagában
        convOnly.set(kFlagConvolver, true);
        sanitizeParams(convOnly);
        bool convOk = true;
        auto tailAfter = [&](const ParamData& d, bool flush, size_t* latOut) {
            const auto owner = makePlayer(d);
            ChainPlayerDsp& dsp = *owner;
            convOk = build(dsp) && convOk;
            const size_t lat0 = dsp.latencySamples();
            std::mt19937 g(5);
            std::uniform_real_distribution<float> uu(-0.3f, 0.3f);
            // zaj a lánc kiteléséig + 1 s (teljes blokkokban): a késleltető vonalak és az utózengés is tele vannak vele
            std::vector<float> L((lat0 + static_cast<size_t>(sr)) / blk * blk + blk), R(L.size());
            for (size_t i = 0; i < L.size(); ++i) { L[i] = uu(g); R[i] = uu(g); }
            runPlayer(dsp, L, R, blk);
            const size_t lat = dsp.latencySamples();
            if (latOut) *latOut = lat;
            const auto t0 = std::chrono::steady_clock::now();
            if (flush) dsp.flush();
            // csend a lánc késése + az IR hossza + 0,5 s-ig: ürítés után ennek a kimenete csak csend lehet
            std::vector<float> S(static_cast<size_t>(static_cast<double>(lat) + 1.0 * sr), 0.0f), SR(S.size(), 0.0f);
            runPlayer(dsp, S, SR, blk);
            float mx = 0.0f;
            for (size_t i = 0; i < S.size(); ++i) mx = std::max({ mx, std::fabs(S[i]), std::fabs(SR[i]) });
            // utána új zaj: a lánc a jelentett késéssel szól (a konvolver ürítés után épített új példányával)
            for (int it = 0; it < 20000 && dsp.convolverRebuilding(); ++it) {
                playerSilence(dsp, 0.005, sr, blk);
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
            if (flush)
                std::printf("         ürítés után a konvolver új példánya %.1f ms alatt készült el (0,5 s-os IR, 48 kHz; a "
                            "csend feldolgozásával együtt)\n",
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            convOk = dsp.convolverActive() && !dsp.convolverRebuilding() && convOk;
            playerSilence(dsp, 0.3, sr, blk);
            double norm = 0.0;
            const size_t rep = dsp.latencySamples();
            const long lag = lagAround([&](std::vector<float>& a, std::vector<float>& b) { runPlayer(dsp, a, b, blk); }, rep,
                                       blk, 3000, &norm);
            return std::make_tuple(mx, lag, rep, norm);
        };
        size_t lat = 0, latC = 0;
        const auto [mxFlush, lagF, repF, normF] = tailAfter(best, true, &lat);
        const auto [mxKeep, lagK, repK, normK] = tailAfter(best, false, nullptr);
        const auto [mxFlushC, lagFC, repFC, normFC] = tailAfter(convOnly, true, &latC);
        const auto [mxKeepC, lagKC, repKC, normKC] = tailAfter(convOnly, false, nullptr);
        (void)lagK; (void)repK; (void)normK; (void)lagKC; (void)repKC; (void)normKC;
        // A Legjobb fokozat (H3) aktív módosító láncnál (konvolver) 24 bites zajformált dithert is futtat:
        // ürítés után nincs utózengés, legfeljebb a dither zajszintje (<= 4 LSB₂₄ ≈ 4,8e-7) maradhat.
        const float maxDither24 = 4.0f / 8388608.0f;
        CHECK(convOk && mxFlush <= maxDither24 && mxKeep > 0.1f,
              "Legjobb fokozat + 0,5 s-os IR (lánckésés %.0f ms): ürítés után nincs utózengés, csak legfeljebb 24 bites dither (max %.3g; "
              "ürítés nélkül %.3f)", 1000.0 * lat / sr, mxFlush, mxKeep);
        CHECK(convOk && mxFlushC == 0.0f && mxKeepC > 0.1f,
              "csak konvolver (0,45 s-os visszhang, lánckésés %zu minta): ürítés után nincs utózengés (max %.3g; ürítés "
              "nélkül %.3f)", latC, mxFlushC, mxKeepC);
        CHECK(std::labs(lagF - static_cast<long>(repF)) <= 2 && normF > 0.5 && std::labs(lagFC - static_cast<long>(repFC)) <= 2 &&
                  normFC > 0.5,
              "ürítés után a lánc az új konvolver-példánnyal újra szól: mért késés %ld = jelentett %zu (korr. %.3f); csak "
              "konvolver: %ld = %zu (korr. %.3f)", lagF, repF, normF, lagFC, repFC, normFC);
    }

    // 7. A hangerő a láncon kívül hat: 2 s-nál hosszabb láncnál is legfeljebb 5 ms + egy blokk alatt áll be
    {
        const double sr = 48000.0;
        const size_t blk = 512;
        ParamData d = eqOnly(static_cast<int32_t>(EqMode::Fir), 16);
        d.set(kFlagLoudness, true); d.loudMode = 7;
        sanitizeParams(d);
        const auto owner = makePlayer(d);
        ChainPlayerDsp& dsp = *owner;
        dsp.prepare(static_cast<uint32_t>(sr), blk, 0);
        playerSilence(dsp, 0.1, sr, blk);
        const size_t lat = dsp.latencySamples();
        // állandó szinusz a lánc kiteléséig
        std::vector<float> L = sine(1000.0, 0.25, lat + static_cast<size_t>(0.5 * sr), sr), R = L;
        runPlayer(dsp, L, R, blk);
        const size_t tail = 4800;
        const double before = toneAmp(std::vector<float>(L.end() - tail, L.end()), 0, 1000.0, sr);
        dsp.setVolume(0.8, -1);   // (0,8 - 1) · 50 dB = -10 dB
        // a hangerő-váltás utáni első 10 ms (5 ms simítás + a blokk) után már a végső szint
        const size_t n2 = static_cast<size_t>(0.1 * sr);
        std::vector<float> L2(n2), R2(n2);
        for (size_t i = 0; i < n2; ++i) L2[i] = R2[i] = 0.25f * static_cast<float>(std::sin(2.0 * kPi * 1000.0 * (L.size() + i) / sr));
        runPlayer(dsp, L2, R2, blk);
        const size_t from = static_cast<size_t>(0.010 * sr) + blk;
        const double after = toneAmp(std::vector<float>(L2.begin() + static_cast<std::ptrdiff_t>(from), L2.end()), 0, 1000.0, sr);
        const double db = 20.0 * std::log10(after / before);
        CHECK(lat > static_cast<size_t>(1.5 * sr) && std::fabs(db + 10.0) < 0.1,
              "hangerő -10 dB a %.0f ms-os láncon: %.0f ms után már %.2f dB (nem a lánc késése után)", 1000.0 * lat / sr,
              1000.0 * static_cast<double>(from) / sr, db);
    }

    // 8. A rangváltás és a sávállítás ára a feldolgozó szálon: a 16-os rangú EQ kerneleinek újraszámolása (sávállítás
    //    után az első blokkban). Mérés, nem követelmény: a jelentés ezt a számot közli.
    {
        const double sr = 48000.0;
        const size_t blk = 1024;
        for (int32_t base : { 13, 16 }) {
            const auto owner = makePlayer(eqOnly(static_cast<int32_t>(EqMode::Spm), base));
            ChainPlayerDsp& dsp = *owner;
            dsp.prepare(static_cast<uint32_t>(sr), blk, 0);
            playerSilence(dsp, 0.5, sr, blk);
            double worst = 0.0;
            std::vector<float> lr(blk * 2, 0.0f);
            for (int k = 0; k < 10; ++k) {
                ParamData p = eqOnly(static_cast<int32_t>(EqMode::Spm), base);
                p.bands[0].gainDb = 1.0f + 0.5f * static_cast<float>(k);
                dsp.setParams(p);
                for (int b = 0; b < 4; ++b) {
                    std::fill(lr.begin(), lr.end(), 0.0f);
                    const auto t0 = std::chrono::steady_clock::now();
                    dsp.process(lr.data(), blk);
                    worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                }
            }
            std::printf("  [INFO] EQ sávállítás, rang %zu: a leglassabb blokk %.2f ms (a blokk ideje %.2f ms, 48 kHz, 1024)\n",
                        dsp.eqRank(), worst, 1000.0 * blk / sr);
        }
    }
}

namespace m2btest {
using player::ChainPlayerDsp;

// A blokkidő órája: a hívó szál CPU-ideje (más folyamatok terhelése így alig torzít). A blokkidő-határ csak Linuxon
// feltétel (kBlockTimeStrict), máshol tájékoztató:
//  - Windowson nincs elég finom szál-CPU-óra, ott falióra megy;
//  - macOS-en a szál-CPU-óra a CI-ben nem megbízható: Rosetta alatt a 16-os rangú blokkra 0,07–0,37 ms-ot adott (a
//    natív arm64 2,7–5,3 ms-a helyett), túlterhelt futtatón (terhelés 8) pedig SPM-nél, ahol az átvétel csak
//    mutatócsere, a nyugalmi blokk 1,8–4,5-szeresét.
// A hangszálon épülő kernelt a számlálója (eqRtKernelBuilds) minden platformon feltételként ellenőrzi.
#if defined(_WIN32)
static constexpr bool kThreadCpuClock = false;
static constexpr bool kBlockTimeStrict = false;
static double blockClockMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static double loadAvg() { return -1.0; }
#else
static constexpr bool kThreadCpuClock = true;
#if defined(__linux__)
static constexpr bool kBlockTimeStrict = true;
#else
static constexpr bool kBlockTimeStrict = false;
#endif
static double blockClockMs() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
}
static double loadAvg() {
    double la[1] = { -1.0 };
    return getloadavg(la, 1) == 1 ? la[0] : -1.0;
}
#endif

static const char* modeName(int32_t m) {
    return m == static_cast<int32_t>(EqMode::Fir) ? "FIR" : m == static_cast<int32_t>(EqMode::Fft) ? "FFT" : "SPM";
}

struct ScenarioResult {
    bool same = true;          // minden összevetett blokk bitre azonos a háttérszál nélküli lánccal
    bool reached = true;       // az állapotra várás időn belül teljesült, a rang a várt
    size_t firstDiff = 0;      // az első eltérő blokk kezdete (minta)
    const char* where = "";    // melyik lépésben
    uint64_t rtBuilds = 0, workerBuilds = 0;
};

/**
 * Két azonos AetherChain ugyanazzal a zajjal és ugyanazokkal a hívásokkal: az egyik háttérszállal (a kernelt az építi),
 * a másik anélkül (a kernel a hívó szálán épül, az eredeti LSP-úton: ez a referencia). Lépések: az EQ bekapcsolása,
 * 20 sávállítás lejátszás közben, módváltás oda-vissza, decramp, ki-be kapcsolás, rangváltás, rátaváltás (leállított
 * láncon és a feldolgozó szálon). paced: a háttérszálas lánc minden blokk előtt megvárja a kért kernelt (állapotra vár,
 * mint a valós idejű lejátszásnál, ahol a kernel az első keret vége előtt megérkezik); enélkül a teszt a valós időnél
 * gyorsabban fut, és a tartalék út (a hívó szálán építés) is sorra kerül.
 */
static ScenarioResult kernelScenario(int32_t mode, double sr, int32_t base, bool paced) {
    ScenarioResult r;
    const size_t blk = 1024;
    const auto aOwner = makeChain();
    AetherChain& a = *aOwner;
    const auto sOwner = makeChain();
    AetherChain& s = *sOwner;
    for (AetherChain* c : { &a, &s }) {
        c->setSampleRate(sr);
        c->setPlayerEqRank(base);
        c->setSampleRate(sr);
    }
    a.startWorker();
    std::mt19937 g(77);
    std::uniform_real_distribution<float> u(-0.1f, 0.1f);
    std::vector<float> La(blk), Ra(blk), Ls(blk), Rs(blk);
    size_t pos = 0;
    const char* phase = "";
    auto run = [&](size_t blocks, bool compare) {
        for (size_t b = 0; b < blocks; ++b) {
            for (size_t i = 0; i < blk; ++i) {
                La[i] = Ls[i] = u(g);
                Ra[i] = Rs[i] = u(g);
            }
            if (paced && !a.eqKernelCurrent() && !a.waitIdle(5000)) {
                r.reached = false;
                paced = false;
            }
            a.process(La.data(), Ra.data(), blk);
            s.process(Ls.data(), Rs.data(), blk);
            if (compare && r.same &&
                (std::memcmp(La.data(), Ls.data(), blk * sizeof(float)) != 0 ||
                 std::memcmp(Ra.data(), Rs.data(), blk * sizeof(float)) != 0)) {
                r.same = false;
                r.firstDiff = pos;
                r.where = phase;
            }
            pos += blk;
        }
    };
    auto apply = [&](const ParamData& p) {
        a.applyParamsRT(p);
        s.applyParamsRT(p);
    };
    // a váltás utáni némítás (legfeljebb 1,5·N) és még egy keret
    auto after = [&](uint32_t rank) { return (size_t{5} << rank) / 2 / blk + 8; };
    uint32_t rank = ee::Equalizer::rankFor(static_cast<uint32_t>(sr), base);

    ParamData p = m2test::eqOnly(mode, base);
    phase = "bekapcsolás";
    apply(p);
    run(after(rank), true);

    phase = "sávállítás";
    for (int k = 0; k < 20; ++k) {
        p.bands[0].gainDb = 1.0f + 0.25f * static_cast<float>(k);
        apply(p);
        run(2, false);
    }
    // állapotra várás: amíg a futó kernel a legutolsó beállításé; utána a keresztúsztató keret (legfeljebb 3·N)
    for (int k = 0; k < 400 && !a.eqKernelCurrent(); ++k) {
        a.waitIdle(5000);
        run(1, false);
    }
    r.reached = r.reached && a.eqKernelCurrent();
    run((size_t{4} << rank) / blk + 8, false);
    run(16, true);

    phase = "módváltás";
    const int32_t other = static_cast<int32_t>(mode == static_cast<int32_t>(EqMode::Spm) ? EqMode::Fir : EqMode::Spm);
    p.eqMode = other;
    apply(p);
    run(after(rank), true);
    p.eqMode = mode;
    apply(p);
    run(after(rank), true);

    phase = "decramp";
    p.eqDecramp = 1;
    apply(p);
    run(after(rank), true);
    p.eqDecramp = 0;
    apply(p);
    run(after(rank), true);

    phase = "ki-be kapcsolás";
    p.set(kFlagEq, false);
    apply(p);
    run(32, true);
    p.set(kFlagEq, true);
    apply(p);
    run(after(rank), true);

    phase = "rangváltás";
    const int32_t base2 = base >= 16 ? 13 : 14;
    for (AetherChain* c : { &a, &s }) c->setPlayerEqRank(base2);
    p.playerEqRank = base2;
    apply(p);
    rank = ee::Equalizer::rankFor(static_cast<uint32_t>(sr), base2);
    run(after(16), true);
    r.reached = r.reached && a.eqFirRank() == rank && s.eqFirRank() == rank;

    phase = "rátaváltás (leállított láncon)";
    const double sr2 = 96000.0;
    for (AetherChain* c : { &a, &s }) c->setSampleRate(sr2);
    rank = ee::Equalizer::rankFor(static_cast<uint32_t>(sr2), base2);
    run(after(rank), true);
    r.reached = r.reached && a.eqFirRank() == rank && s.eqFirRank() == rank;

    phase = "rátaváltás (a feldolgozó szálon)";
    const double sr3 = sr < 100000.0 ? 44100.0 : 384000.0;
    for (AetherChain* c : { &a, &s }) {
        c->prepareSampleRate(sr3);
        c->setSampleRateRT(sr3);
    }
    rank = ee::Equalizer::rankFor(static_cast<uint32_t>(sr3), base2);
    run(after(rank), true);
    r.reached = r.reached && a.eqFirRank() == rank && s.eqFirRank() == rank;

    r.rtBuilds = a.eqRtKernelBuilds();
    r.workerBuilds = a.eqWorkerKernelBuilds();
    a.stopWorker();
    return r;
}

/** A ChainPlayerDsp és a háttérszál nélküli referencialánc (AetherChain) ugyanazokkal a hívásokkal, szinusszal. */
struct SinePair {
    SinePair(const ParamData& p0, double rate, size_t block) : owner(m2test::makePlayer(p0)), dsp(*owner), sr(rate), blk(block), lr(block * 2), l(block), r(block) {
        dsp.prepare(static_cast<uint32_t>(sr), static_cast<uint32_t>(blk), 0);
        // ugyanaz a hívássor, mint a ChainPlayerDsp konstruktorában, prepare()-jében és process()-ében, háttérszál nélkül
        ref.setSampleRate(48000);
        ref.setPlayerEqRank(p0.playerEqRank);
        ref.setSampleRate(sr);
        ref.reset();
        ref.requestFlush();
        refParams = p0;
        refPending = true;
    }
    void setParams(const ParamData& p) {
        dsp.setParams(p);
        ref.setPlayerEqRank(p.playerEqRank);
        refParams = p;
        refPending = true;
    }
    /** Egy blokk; a kimenet a gyűjtőkbe (a háttérszálas lánc bal csatornája: y). waitState: előtte megvárja a kért kernelt. */
    void block(bool waitState, double* costMs = nullptr) {
        if (waitState && !dsp.eqKernelCurrent() && !dsp.waitWorkerIdle(5000)) timedOut = true;
        for (size_t i = 0; i < blk; ++i) {
            const float v = static_cast<float>(amp * std::sin(2.0 * kPi * freq * static_cast<double>(pos + i) / sr));
            lr[2 * i] = lr[2 * i + 1] = v;
            l[i] = r[i] = v;
        }
        const double t0 = costMs ? blockClockMs() : 0.0;
        dsp.process(lr.data(), blk);
        if (costMs) *costMs = blockClockMs() - t0;
        if (refPending) {
            ref.applyParamsRT(refParams);
            refPending = false;
        }
        ref.process(l.data(), r.data(), blk);
        bool eq = true;
        for (size_t i = 0; i < blk; ++i) {
            eq = eq && std::memcmp(&lr[2 * i], &l[i], sizeof(float)) == 0 && std::memcmp(&lr[2 * i + 1], &r[i], sizeof(float)) == 0;
            y.push_back(lr[2 * i]);
        }
        if (!eq) lastDiff = pos + blk;
        pos += blk;
    }
    std::unique_ptr<ChainPlayerDsp> owner;
    ChainPlayerDsp& dsp;
    const std::unique_ptr<AetherChain> refOwner = makeChain();
    AetherChain& ref = *refOwner;
    ParamData refParams;
    bool refPending = false;
    double sr;
    size_t blk;
    double freq = 1000.0, amp = 0.5;
    std::vector<float> lr, l, r, y;
    size_t pos = 0;
    size_t lastDiff = 0;       // az utolsó, a referenciától eltérő blokk vége (minta)
    bool timedOut = false;
};

} // namespace m2btest

/**
 * M2b: az EQ FIR / FFT / SPM kernele a lánc háttérszálán épül (ee::Equalizer::serviceWorker), a feldolgozó szál csak
 * átveszi. A referencia mindenhol egy háttérszál nélküli lánc, ahol a kernel az eredeti LSP-úton, a hívó szálán épül:
 * ez védi az AqEq (ee_dsp_lsp.cpp) LSP-belső feltevéseit is.
 */
static void testEqKernelBlockTime();

static void testEqKernelWorker() {
    using namespace m2btest;
    using m2test::eqOnly;
    std::printf("[9h] M2b: az EQ-kernel a háttérszálon épül (a feldolgozó szálon 0 építés, a kimenet a referenciáé)\n");

    // 1. FIR / FFT / SPM × 48 / 192 kHz × alaprang 12 / 16: bekapcsolás, 20 sávállítás lejátszás közben, mód-, decramp-,
    //    rang- és rátaváltás. A feldolgozó szálon egy kernel sem épül; a kimenet a szerkezetváltásokon végig, a
    //    sávállítások után a kitelést követően bitre a háttérszál nélküli láncé.
    {
        bool allOk = true;
        uint64_t worker = 0, rt = 0;
        for (int32_t mode : { static_cast<int32_t>(EqMode::Fir), static_cast<int32_t>(EqMode::Fft), static_cast<int32_t>(EqMode::Spm) }) {
            for (double sr : { 48000.0, 192000.0 }) {
                for (int32_t base : { 12, 16 }) {
                    const ScenarioResult r = kernelScenario(mode, sr, base, true);
                    const bool ok = r.same && r.reached && r.rtBuilds == 0 && r.workerBuilds >= 9;
                    allOk = allOk && ok;
                    worker += r.workerBuilds;
                    rt += r.rtBuilds;
                    if (!ok)
                        std::printf("         %s %.0f kHz alaprang %d: a feldolgozó szálon %llu építés, a háttérszálon %llu, %s%s%s (minta %zu)  <-- HIBA\n",
                                    modeName(mode), sr / 1000.0, base, static_cast<unsigned long long>(r.rtBuilds),
                                    static_cast<unsigned long long>(r.workerBuilds), r.reached ? "" : "az állapot nem állt be, ",
                                    r.same ? "a kimenet azonos" : "ELTÉRŐ kimenet: ", r.same ? "" : r.where, r.firstDiff);
                }
            }
        }
        CHECK(allOk && rt == 0,
              "FIR/FFT/SPM × 48/192 kHz × alaprang 12/16, 20 sávállítás + mód-, decramp-, ki-be, rang- és rátaváltás: a "
              "feldolgozó szálon %llu kernel épült (a háttérszálon %llu), a kimenet bitre a háttérszál nélküli láncé",
              static_cast<unsigned long long>(rt), static_cast<unsigned long long>(worker));
    }

    // 2. Tartalék út: a valós időnél gyorsabb feldolgozásnál (várakozás nélkül) a kernel nem mindig érkezik meg az első
    //    keret végéig; ilyenkor a feldolgozó szál építi meg. A kimenet ekkor is bitre a referenciáé.
    {
        bool allOk = true;
        uint64_t rt = 0, worker = 0;
        const std::tuple<int32_t, double, int32_t> cases[] = {
            { static_cast<int32_t>(EqMode::Spm), 48000.0, 16 },
            { static_cast<int32_t>(EqMode::Fir), 48000.0, 12 },
            { static_cast<int32_t>(EqMode::Fft), 192000.0, 16 },
        };
        for (const auto& [mode, sr, base] : cases) {
            const ScenarioResult r = kernelScenario(mode, sr, base, false);
            allOk = allOk && r.same && r.reached;
            rt += r.rtBuilds;
            worker += r.workerBuilds;
            if (!r.same) std::printf("         %s %.0f kHz alaprang %d: ELTÉRŐ kimenet: %s (minta %zu)  <-- HIBA\n", modeName(mode), sr / 1000.0, base, r.where, r.firstDiff);
        }
        CHECK(allOk, "várakozás nélkül (a valós időnél gyorsabban): a kimenet ekkor is bitre a referenciáé "
                     "(a feldolgozó szálon %llu, a háttérszálon %llu kernel épült)",
              static_cast<unsigned long long>(rt), static_cast<unsigned long long>(worker));
    }

    // 3. A háttérszál leállítása és újraindítása menet közben: ami függőben maradt, a hívó szálán épül meg
    {
        const double sr = 48000.0;
        const size_t blk = 1024;
        const auto aOwner = makeChain();
        AetherChain& a = *aOwner;
        const auto sOwner = makeChain();
        AetherChain& s = *sOwner;
        for (AetherChain* c : { &a, &s }) c->setSampleRate(sr);
        a.startWorker();
        std::mt19937 g(5);
        std::uniform_real_distribution<float> u(-0.1f, 0.1f);
        std::vector<float> La(blk), Ra(blk), Ls(blk), Rs(blk);
        bool same = true;
        auto run = [&](size_t blocks, bool compare) {
            for (size_t b = 0; b < blocks; ++b) {
                for (size_t i = 0; i < blk; ++i) { La[i] = Ls[i] = u(g); Ra[i] = Rs[i] = u(g); }
                a.process(La.data(), Ra.data(), blk);
                s.process(Ls.data(), Rs.data(), blk);
                if (compare) same = same && std::memcmp(La.data(), Ls.data(), blk * sizeof(float)) == 0 &&
                                    std::memcmp(Ra.data(), Rs.data(), blk * sizeof(float)) == 0;
            }
        };
        ParamData p = eqOnly(static_cast<int32_t>(EqMode::Fir), 0);
        a.applyParamsRT(p); s.applyParamsRT(p);
        run(1, true);              // a váltás megtörtént, a kernel még nincs meg
        a.stopWorker();            // a háttérszál leáll: a kernelt a feldolgozó szál építi meg az első keret végén
        run(40, true);
        p.bands[0].gainDb = 5.0f;  // háttérszál nélkül: mindkét lánc a hívó szálán épít
        a.applyParamsRT(p); s.applyParamsRT(p);
        run(40, true);
        a.startWorker();           // újra háttérszállal: sávállítás, állapotra várás, kitelés
        p.bands[0].gainDb = 2.0f;
        a.applyParamsRT(p); s.applyParamsRT(p);
        bool reached = false;
        for (int k = 0; k < 400 && !reached; ++k) {
            a.waitIdle(5000);
            run(1, false);
            reached = a.eqKernelCurrent();
        }
        run(24, false);            // 3·N (rang 12) + tartalék
        run(16, true);
        p.bands[0].gainDb = 4.0f;  // sávállítás függőben, és közben leáll a háttérszál
        a.applyParamsRT(p); s.applyParamsRT(p);
        a.stopWorker();
        run(24, false);
        run(16, true);
        CHECK(same && reached, "a háttérszál leállítása (kernel nélkül, és függő sávállítással) és újraindítása: a kimenet a referenciáé");
    }

    // 4. Kikapcsolt EQ-nál a jel érintetlen (kimenet == bemenet, bitre), miközben a háttérszál a kernelt építi
    {
        const double sr = 48000.0;
        const size_t blk = 1024;
        ParamData p = eqOnly(static_cast<int32_t>(EqMode::Spm), 16);
        p.set(kFlagEq, false);
        const auto owner = m2test::makePlayer(p);
        ChainPlayerDsp& dsp = *owner;
        dsp.prepare(static_cast<uint32_t>(sr), blk, 0);
        std::mt19937 g(9);
        std::uniform_real_distribution<float> u(-0.9f, 0.9f);
        std::vector<float> in(blk * 2), out(blk * 2);
        dsp.process(out.data(), blk);   // az indulás (ürítés) utáni 5 ms-os felúsztatás blokkja nem része az összevetésnek
        bool same = true;
        for (int k = 0; k < 6; ++k) {
            p.bands[0].gainDb = 1.0f + static_cast<float>(k);
            dsp.setParams(p);
            for (int b = 0; b < 8; ++b) {
                for (float& v : in) v = u(g);
                out = in;
                dsp.process(out.data(), blk);
                same = same && std::memcmp(in.data(), out.data(), in.size() * sizeof(float)) == 0;
                if (b == 1) dsp.waitWorkerIdle(5000);   // a kernel elkészül, a következő blokk átveszi
            }
        }
        CHECK(same && dsp.transparent() && dsp.eqWorkerKernelBuilds() >= 2 && dsp.eqRtKernelBuilds() == 0,
              "kikapcsolt EQ, futó háttérszál (%llu kernel épült közben): kimenet == bemenet, bitre",
              static_cast<unsigned long long>(dsp.eqWorkerKernelBuilds()));
    }

    // 5. Szinusz a lejátszó láncán, 30 sávállítás 30 ms-onként, majd egy utolsó: nincs szakadás, nincs szintesés, nincs
    //    ugrás; az utolsó állítás után (állapotra várva) a kimenet bitre a háttérszál nélküli referencialáncé.
    for (const auto& [mode, base] : { std::pair<int32_t, int32_t>{ static_cast<int32_t>(EqMode::Spm), 16 },
                                      std::pair<int32_t, int32_t>{ static_cast<int32_t>(EqMode::Fir), 13 } }) {
        const double sr = 48000.0;
        const size_t blk = 480;   // 10 ms
        ParamData p = eqOnly(mode, base);
        p.bands[0].gainDb = 1.0f;
        SinePair sp(p, sr, blk);
        const size_t n = size_t{1} << ee::Equalizer::rankFor(static_cast<uint32_t>(sr), base);
        // a lánc kitelése (a kernel megérkezését állapotra várva), utána 0,3 s állandó hang
        for (size_t k = 0; k < (2 * n + static_cast<size_t>(0.3 * sr)) / blk + 1; ++k) sp.block(true);
        const size_t i0 = sp.pos - static_cast<size_t>(0.2 * sr);
        const bool sameBefore = sp.lastDiff == 0;
        const uint64_t w0 = sp.dsp.eqWorkerKernelBuilds();
        for (int k = 1; k <= 30; ++k) {
            p.bands[0].gainDb = 1.0f + 0.1f * static_cast<float>(k);   // 1,1 … 4,0 dB
            sp.setParams(p);
            for (int b = 0; b < 3; ++b) {
                sp.block(false);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));   // csak az összefésülés kedvéért; a feltételek nem függnek tőle
            }
        }
        p.bands[0].gainDb = 2.5f;   // az utolsó
        sp.setParams(p);
        sp.block(false);
        bool reached = false;
        for (int k = 0; k < 500 && !reached; ++k) {   // állapotra várás: a futó kernel a legutolsó beállításé
            sp.dsp.waitWorkerIdle(5000);
            sp.block(false);
            reached = sp.dsp.eqKernelCurrent();
        }
        const uint64_t builds = sp.dsp.eqWorkerKernelBuilds() - w0;
        for (size_t k = 0; k < (4 * n) / blk + 1; ++k) sp.block(false);   // a keresztúsztató keret vége (legfeljebb 3·N)
        const size_t settled = sp.pos;
        for (size_t k = 0; k < static_cast<size_t>(0.2 * sr) / blk; ++k) sp.block(false);
        const bool sameAfter = sp.lastDiff <= settled;

        // a kimenet elemzése a kiteléstől a végéig
        const std::vector<float>& y = sp.y;
        size_t zeroRun = 0, worstZero = 0;
        double worstStep = 0.0, minRms = 1e9;
        for (size_t i = i0; i < y.size(); ++i) {
            zeroRun = y[i] == 0.0f ? zeroRun + 1 : 0;
            worstZero = std::max(worstZero, zeroRun);
            if (i > i0) worstStep = std::max(worstStep, static_cast<double>(std::fabs(y[i] - y[i - 1])));
        }
        const size_t win = static_cast<size_t>(0.010 * sr);
        for (size_t i = i0; i + win <= y.size(); i += win) {
            double e = 0.0;
            for (size_t k = 0; k < win; ++k) e += static_cast<double>(y[i + k]) * y[i + k];
            minRms = std::min(minRms, std::sqrt(e / static_cast<double>(win)));
        }
        const double lowAmp = 0.5 * std::pow(10.0, 1.0 / 20.0), highAmp = 0.5 * std::pow(10.0, 4.0 / 20.0);
        const double stepLimit = 1.2 * (2.0 * kPi * 1000.0 / sr) * highAmp;
        const double rmsLimit = 0.5 * lowAmp / std::sqrt(2.0);
        const uint64_t rt = sp.dsp.eqRtKernelBuilds();
        CHECK(reached && !sp.timedOut && worstZero <= 2 && minRms >= rmsLimit && worstStep <= stepLimit && rt == 0,
              "%s rang %zu, 1 kHz szinusz, 31 sávállítás: leghosszabb nullás szakasz %zu minta (<= 2), a 10 ms-os ablakok "
              "legkisebb RMS-e %.3f (>= %.3f), a legnagyobb mintalépés %.4f (<= %.4f); a kimenet szálán %llu építés",
              modeName(mode), sp.dsp.eqRank(), worstZero, minRms, rmsLimit, worstStep, stepLimit, static_cast<unsigned long long>(rt));
        CHECK(sameBefore && sameAfter && builds >= 1,
              "%s rang %zu: a sávállítások előtt és az utolsó után (állapotra várva, + 4·N minta) a kimenet bitre a "
              "háttérszál nélküli referencialáncé; a 31 állításra a háttérszálon %llu kernel épült",
              modeName(mode), sp.dsp.eqRank(), static_cast<unsigned long long>(builds));
    }

    // 6. Csak a legutolsó számít: 30 állítás egymás után, várakozás nélkül (blokkonként egy), 16-os rangon. Az 5 ms-on belüli
    //    kérések egy körbe esnek (AetherChain::kWorkerMergeMs), ezért az eltelt időhöz mérjük, hány kernel épülhetett: lassú
    //    gépen, ahol egy állítás maga is 5 ms, mind a 30 külön épülhet
    {
        const double sr = 48000.0;
        const size_t blk = 480;
        ParamData p = eqOnly(static_cast<int32_t>(EqMode::Spm), 16);
        SinePair sp(p, sr, blk);
        for (size_t k = 0; k < (size_t{2} << 16) / blk + 20; ++k) sp.block(true);
        const uint64_t w0 = sp.dsp.eqWorkerKernelBuilds();
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 1; k <= 30; ++k) {
            p.bands[0].gainDb = 3.0f - 0.05f * static_cast<float>(k);
            sp.setParams(p);
            sp.block(false);
        }
        const double setMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const uint64_t mostBuilds = std::min<uint64_t>(30, static_cast<uint64_t>(setMs / 5.0) + 2);
        bool reached = false;
        for (int k = 0; k < 500 && !reached; ++k) {
            sp.dsp.waitWorkerIdle(5000);
            sp.block(false);
            reached = sp.dsp.eqKernelCurrent();
        }
        const uint64_t builds = sp.dsp.eqWorkerKernelBuilds() - w0;
        for (size_t k = 0; k < (size_t{4} << 16) / blk + 1; ++k) sp.block(false);
        const size_t settled = sp.pos;
        for (int k = 0; k < 20; ++k) sp.block(false);
        CHECK(reached && builds >= 1 && builds <= mostBuilds && sp.lastDiff <= settled && sp.dsp.eqRtKernelBuilds() == 0,
              "30 gyors sávállítás (SPM, rang 16): %.0f ms alatt a háttérszálon %llu kernel épült (<= %llu), a futó a "
              "legutolsó beállításé, a kimenet a kitelés után a referenciáé",
              setMs, static_cast<unsigned long long>(builds), static_cast<unsigned long long>(mostBuilds));
    }

    testEqKernelBlockTime();
}

/**
 * [9h] 7. pontja. Blokkidő a lejátszó láncán, 16-os rangon (48 kHz, 1024-es blokk), a hívó szál CPU-idejével: a sávállítás
 * utáni blokkok (az átvétel és az utána jövő keretek) a nyugalmi blokkokhoz mérve. SPM: az átvétel mutatócsere. FIR /
 * FFT: az átvétel utáni keretben az LSP kétszer konvolvál (keresztúsztatás), ezért ott 3-szoros a határ.
 * Más folyamatok terhelése a szál CPU-idejét is megnyújthatja egy-egy blokknál, ezért a mérés legfeljebb háromszor fut,
 * és az első olyan számít, amelyik a határon belül van. A kimenet szálán épülő kernel (16-os rangon ~6–10 ms) mindhárom
 * mérést elrontaná, és a számlálója külön is ellenőrzi.
 */
static void testEqKernelBlockTime() {
    using namespace m2btest;
    using m2test::eqOnly;
    for (int32_t mode : { static_cast<int32_t>(EqMode::Spm), static_cast<int32_t>(EqMode::Fir), static_cast<int32_t>(EqMode::Fft) }) {
        const double sr = 48000.0;
        const size_t blk = 1024;
        ParamData p = eqOnly(mode, 16);
        SinePair sp(p, sr, blk);
        for (size_t k = 0; k < (size_t{2} << 16) / blk + 20; ++k) sp.block(true);
        const double factor = mode == static_cast<int32_t>(EqMode::Spm) ? 1.5 : 3.0;
        const uint64_t rt0 = sp.dsp.eqRtKernelBuilds();
        double idleMax = 0.0, postMax = 0.0, limit = 0.0, cost = 0.0;
        for (int attempt = 1; attempt <= 3; ++attempt) {
            idleMax = 0.0;
            postMax = 0.0;
            int postChange = 0, postBlock = 0;   // a leglassabb blokk helye: hányadik állítás, és az állítás utáni hányadik blokk
            for (int k = 0; k < 256; ++k) {
                sp.block(false, &cost);
                idleMax = std::max(idleMax, cost);
            }
            for (int k = 0; k < 6; ++k) {
                p.bands[0].gainDb = 1.0f + 0.5f * static_cast<float>(k) + 0.1f * static_cast<float>(attempt);
                sp.setParams(p);
                // az átvételig (a kernelre állapotra várva, a mért szakaszon kívül), utána 80 blokk (benne a következő keret)
                int sinceCurrent = -1;
                for (int b = 0; b < 600 && sinceCurrent < 80; ++b) {
                    sp.block(b > 0, &cost);
                    if (cost > postMax) {
                        postMax = cost;
                        postChange = k + 1;
                        postBlock = b;
                    }
                    if (sinceCurrent >= 0 || (b > 0 && sp.dsp.eqKernelCurrent())) ++sinceCurrent;
                }
            }
            limit = idleMax * factor + 0.5;
            std::printf("  [INFO] %s rang 16, blokk 1024 (%.2f ms), %d. mérés: nyugalmi leglassabb blokk %.3f ms, sávállítás után "
                        "%.3f ms (a %d. állítás utáni %d. blokk; határ %.3f ms; %s; terhelés: %.2f)\n",
                        modeName(mode), 1000.0 * blk / sr, attempt, idleMax, postMax, postChange, postBlock, limit,
                        kThreadCpuClock ? "szál-CPU-idő" : "falióra", loadAvg());
            if (!kBlockTimeStrict || postMax <= limit) break;
        }
        const uint64_t rtBuilt = sp.dsp.eqRtKernelBuilds() - rt0;
        CHECK(rtBuilt == 0, "%s rang 16: sávállításnál a kimenet szálán nem épült kernel (épült: %llu)", modeName(mode),
              static_cast<unsigned long long>(rtBuilt));
        if (kBlockTimeStrict) {
            CHECK(postMax <= limit, "%s rang 16: a sávállítás utáni leglassabb blokk %.3f ms <= a nyugalmi %.3f ms × %.1f + 0,5 ms",
                  modeName(mode), postMax, idleMax, factor);
        } else {
            std::printf("  [INFO] %s rang 16: a blokkidő-határ ezen a platformon csak tájékoztató (%s)\n", modeName(mode),
                        postMax <= limit ? "a határon belül" : "a határ fölött");
        }
    }
}

/**
 * Legjobb fokozat – dither (H3, H4/a, H4/b, H4/c, szigorú Legjobb-felismerés).
 */
static void testBestTierDither() {
    std::printf("[9g] Legjobb fokozat: dither (H3, H4/a, H4/b, H4/c) és szigorú felismerés\n");
    constexpr uint32_t kSr = 48000;
    constexpr size_t kBlk = 512;

    auto rmsOf = [](const std::vector<float>& v, size_t start = 0) {
        if (start >= v.size()) return 0.0;
        double sum = 0.0;
        const size_t n = v.size() - start;
        for (size_t i = start; i < v.size(); ++i) sum += static_cast<double>(v[i]) * static_cast<double>(v[i]);
        return std::sqrt(sum / static_cast<double>(n));
    };

    // 1. Legjobb, DSP nélkül: bitre azonos (AetherChain és ChainPlayerDsp 16 és 24 bites prepare()-rel)
    {
        ParamData d = transparentParams();
        liveq::applyTier(d, liveq::kTierBest);
        sanitizeParams(d);
        CHECK(d.has(kFlagOutStage) && d.ditherMode == 2,
              "H3: Legjobb bekapcsolja a kFlagOutStage-et és a 2-es dithert");
        CHECK(!AetherChain::modifiesSignal(d),
              "H3: önmagában a kFlagOutStage (semleges csatornákkal) nem számít módosításnak");

        std::vector<float> srcL(kBlk * 4), srcR(kBlk * 4);
        for (size_t i = 0; i < srcL.size(); ++i) {
            // Szub-LSB minták (1e-7f) is: ha dither vagy kerekítés futna, ezek megváltoznának
            const float base = (i % 7 == 0) ? 1e-7f : static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 997.0 * i / kSr) * 0.25);
            srcL[i] = base;
            srcR[i] = -base;
        }

        // AetherChain
        {
            const auto chOwner = makeChain();
            AetherChain& ch = *chOwner;
            ch.setSampleRate(kSr);
            ch.setOutputGain(1.0f);
            ch.setInputModified(false);
            ch.applyParamsRT(d);
            std::vector<float> L = srcL, R = srcR;
            for (size_t off = 0; off < L.size(); off += kBlk) ch.process(L.data() + off, R.data() + off, kBlk);
            CHECK(std::memcmp(L.data(), srcL.data(), L.size() * sizeof(float)) == 0 &&
                      std::memcmp(R.data(), srcR.data(), R.size() * sizeof(float)) == 0,
                  "H3 bitpontosság (AetherChain): Legjobb, DSP nélkül bitre azonos (szub-LSB is)");
        }

        // ChainPlayerDsp 16 és 24 bites prepare()-rel (a prepare() flushRT 5 ms-os felúsztatása után minden blokk bitre azonos)
        for (const int devBits : { 16, 24 }) {
            const auto dspOwner = std::make_unique<player::ChainPlayerDsp>(d);
            player::ChainPlayerDsp& dsp = *dspOwner;
            dsp.prepare(kSr, kBlk, devBits);
            dsp.setInputModified(false);
            std::vector<float> warm(kBlk * 2, 0.0f);
            dsp.process(warm.data(), kBlk);
            std::vector<float> interleaved(srcL.size() * 2), orig;
            for (size_t i = 0; i < srcL.size(); ++i) {
                interleaved[2 * i] = srcL[i];
                interleaved[2 * i + 1] = srcR[i];
            }
            orig = interleaved;
            for (size_t off = 0; off < srcL.size(); off += kBlk) dsp.process(interleaved.data() + off * 2, kBlk);
            CHECK(std::memcmp(interleaved.data(), orig.data(), orig.size() * sizeof(float)) == 0,
                  "H3 bitpontosság (ChainPlayerDsp, %d bit): Legjobb, DSP nélkül bitre azonos", devBits);
        }
    }

    // 2. Legjobb + EQ: 2-es mód (zajformált) spektruma vs 1-es mód (TPDF)
    {
        auto captureSilence = [&](int32_t ditherMode, int devBits, size_t nFrames) {
            ParamData d = transparentParams();
            d.set(kFlagEq, true);
            d.numBands = 1;
            d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            d.bands[0].freq = 1000.0f;
            d.bands[0].gainDb = 0.0f;
            d.bands[0].q = 1.0f;
            d.eqMode = static_cast<int32_t>(EqMode::Iir);
            d.set(kFlagOutStage, true);
            d.ditherMode = ditherMode;
            d.ditherBits = devBits;
            sanitizeParams(d);
            const auto chOwner = makeChain();
            AetherChain& ch = *chOwner;
            ch.setSampleRate(kSr);
            ch.setDeviceDitherBits(devBits);
            ch.applyParamsRT(d);
            std::vector<float> L(nFrames, 0.0f), R(nFrames, 0.0f);
            for (size_t off = 0; off < nFrames; off += kBlk) {
                const size_t m = std::min(kBlk, nFrames - off);
                ch.process(L.data() + off, R.data() + off, m);
            }
            return L;
        };

        // 16 bites rács és spektrum (DFT: kis fix mintaszám, gyors és külső FFT nélkül pontos)
        constexpr size_t kN = 1024;
        constexpr size_t kSkip = 512;
        const std::vector<float> tpdf = captureSilence(1, 16, kSkip + kN);
        const std::vector<float> shaped = captureSilence(2, 16, kSkip + kN);

        bool onGrid16 = true;
        for (size_t i = kSkip; i < kSkip + kN; ++i) {
            const double q = static_cast<double>(shaped[i]) * 32768.0;
            if (std::fabs(q - std::round(q)) > 1e-3) { onGrid16 = false; break; }
        }
        CHECK(onGrid16, "H3 zajformált dither: 16 bites rácson kvantál");

        auto bandPower = [&](const std::vector<float>& x, double fLo, double fHi) {
            double p = 0.0;
            const size_t kLo = std::max<size_t>(1, static_cast<size_t>(std::ceil(fLo * kN / kSr)));
            const size_t kHi = std::min<size_t>(kN / 2 - 1, static_cast<size_t>(std::floor(fHi * kN / kSr)));
            const double twoPiOverN = 2.0 * 3.14159265358979323846 / static_cast<double>(kN);
            for (size_t k = kLo; k <= kHi; ++k) {
                double re = 0.0, im = 0.0;
                for (size_t n = 0; n < kN; ++n) {
                    const double s = static_cast<double>(x[kSkip + n]);
                    const double a = twoPiOverN * static_cast<double>(k) * static_cast<double>(n);
                    re += s * std::cos(a);
                    im -= s * std::sin(a);
                }
                p += (re * re + im * im);
            }
            return p;
        };

        const double lowT = bandPower(tpdf, 100.0, 2000.0);
        const double lowS = bandPower(shaped, 100.0, 2000.0);
        const double hiT = bandPower(tpdf, 18000.0, 23000.0);
        const double hiS = bandPower(shaped, 18000.0, 23000.0);
        const double lowDiffDb = 10.0 * std::log10((lowS + 1e-30) / (lowT + 1e-30));
        const double hiDiffDb = 10.0 * std::log10((hiS + 1e-30) / (hiT + 1e-30));
        const double totT = rmsOf(tpdf, kSkip);
        const double totS = rmsOf(shaped, kSkip);
        const double ratioPow = (totS * totS) / std::max(totT * totT, 1e-30);
        CHECK(lowDiffDb <= -10.0 && hiDiffDb >= 3.5 && hiDiffDb <= 8.0 && ratioPow >= 1.5 && ratioPow <= 2.6,
              "H3 zajformálás spektruma: 100 Hz-2 kHz %.1f dB (<= -10), 18-23 kHz %+.1f dB (~+5..6), összteljesítmény %.2fx (~2.0x)",
              lowDiffDb, hiDiffDb, ratioPow);
    }

    // 3. H4/a: élő úton (deviceBits == 0) Legjobbnál 24 bit, 16 bites eszköznél 16 bit; a mentett érték változatlan
    {
        ParamData d = transparentParams();
        d.set(kFlagEq, true);
        d.ditherBits = 16;   // mentett érték: 16 bit
        liveq::applyTier(d, liveq::kTierBest);
        sanitizeParams(d);

        const auto chOwner = makeChain();
        AetherChain& ch = *chOwner;
        ch.setSampleRate(kSr);
        ch.setDeviceDitherBits(0);   // ismeretlen / lebegőpontos élő út
        ch.applyParamsRT(d);
        std::vector<float> L(kBlk * 4, 0.0f), R(kBlk * 4, 0.0f);
        for (size_t off = 0; off < L.size(); off += kBlk) ch.process(L.data() + off, R.data() + off, kBlk);
        const double rmsLive = rmsOf(L, kBlk * 2);
        CHECK(rmsLive > 1e-8 && rmsLive < 2e-6 && ch.params().ditherBits == 16,
              "H4/a élő út (deviceBits=0): mentett 16 bit mellett ténylegesen 24 bitre számol (RMS=%.2e, mentett=%d)",
              rmsLive, ch.params().ditherBits);

        ch.setDeviceDitherBits(16);  // 16 bites kizárólagos eszköz
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        for (size_t off = 0; off < L.size(); off += kBlk) ch.process(L.data() + off, R.data() + off, kBlk);
        const double rms16 = rmsOf(L, kBlk * 2);
        CHECK(rms16 > 1e-5,
              "H4/a 16 bites eszköz (deviceBits=16): Legjobbnál 16 bitre számol (RMS=%.2e)", rms16);

        // Más fokozatra váltva (Kiegyensúlyozott) a mentett 16 bit tér vissza ismeretlen eszköznél is
        ParamData bal = d;
        liveq::applyTier(bal, liveq::kTierBalanced);
        sanitizeParams(bal);
        ch.setDeviceDitherBits(0);
        ch.applyParamsRT(bal);
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        for (size_t off = 0; off < L.size(); off += kBlk) ch.process(L.data() + off, R.data() + off, kBlk);
        const double rmsBal = rmsOf(L, kBlk * 2);
        CHECK(rmsBal > 1e-5,
              "H4/a Kiegyensúlyozott (deviceBits=0): a mentett 16 bit megmaradt és érvényesül (RMS=%.2e)", rmsBal);
    }

    // 4. H4/b: setInputModified(true) átlátszó lánccal futtatja a dithert; false mellett bitpontos
    {
        ParamData d = transparentParams();
        liveq::applyTier(d, liveq::kTierBest);
        d.ditherBits = 16;
        sanitizeParams(d);

        const auto chOwner = makeChain();
        AetherChain& ch = *chOwner;
        ch.setSampleRate(kSr);
        ch.setDeviceDitherBits(16);
        ch.applyParamsRT(d);

        std::vector<float> L(kBlk * 2, 1e-7f), R(kBlk * 2, -1e-7f);
        ch.setInputModified(false);
        ch.process(L.data(), R.data(), kBlk);
        bool exactOff = true;
        for (size_t i = 0; i < kBlk; ++i)
            if (L[i] != 1e-7f || R[i] != -1e-7f) { exactOff = false; break; }
        CHECK(exactOff, "H4/b: inputModified=false mellett átlátszó lánc bitre azonos");

        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        ch.setInputModified(true);
        ch.process(L.data(), R.data(), kBlk);
        ch.process(L.data() + kBlk, R.data() + kBlk, kBlk);
        const double rmsMod = rmsOf(L, kBlk);
        CHECK(rmsMod > 0.2 / 32768.0,
              "H4/b: inputModified=true mellett átlátszó lánccal is fut a dither (RMS=%.2e)", rmsMod);
    }

    // 5. H4/c: Legjobb + limiter (16 bites limDither=6) + lánc végi 24 bites dither -> limDither ténylegesen 0
    {
        ParamData d = transparentParams();
        d.set(kFlagLimiter, true);
        d.limThresholdDb = 0.0f;
        d.limDither = 6;   // 16 bit
        d.ditherBits = 24;
        liveq::applyTier(d, liveq::kTierBest);
        sanitizeParams(d);

        const auto chOwner = makeChain();
        AetherChain& ch = *chOwner;
        ch.setSampleRate(kSr);
        ch.setDeviceDitherBits(0);   // élő út -> 24 bites lánc végi dither
        ch.applyParamsRT(d);
        ch.waitIdle(2000);
        std::vector<float> L(kBlk * 8, 0.0f), R(kBlk * 8, 0.0f);
        for (size_t off = 0; off < L.size(); off += kBlk) ch.process(L.data() + off, R.data() + off, kBlk);
        const double rmsBest = rmsOf(L, kBlk * 4);
        CHECK(rmsBest > 1e-8 && rmsBest < 2e-6 && ch.params().limDither == 6,
              "H4/c: Legjobbnál a limiter 16 bites dithere ténylegesen 0, a kimenet 24 bites zajú (RMS=%.2e, mentett limDither=%d)",
              rmsBest, ch.params().limDither);

        // Ha a lánc végi dither ki van kapcsolva (ditherMode=0), a mentett limDither=6 újra él
        ParamData offD = d;
        offD.ditherMode = 0;
        sanitizeParams(offD);
        ch.applyParamsRT(offD);
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        for (size_t off = 0; off < L.size(); off += kBlk) ch.process(L.data() + off, R.data() + off, kBlk);
        const double rmsNoEndDither = rmsOf(L, kBlk * 4);
        CHECK(rmsNoEndDither > 1e-5,
              "H4/c: kikapcsolt lánc végi dither mellett a mentett 16 bites limiter-dither él (RMS=%.2e)",
              rmsNoEndDither);
    }

    // 6. Szigorú Legjobb-felismerés és mellékhatások (live_quality.hpp:234 bestTier)
    {
        ParamData best = mqtest::tierParams(liveq::kTierBest);
        CHECK(liveq::matchTierParams(best) == liveq::kTierBest, "szigorú Legjobb: teljes beállítás -> Best");
        ParamData noDither = best;
        noDither.ditherMode = 0;
        CHECK(liveq::matchTierParams(noDither) == liveq::kTierNone, "szigorú Legjobb: ditherMode=0 -> Egyéni");
        ParamData noOutStage = best;
        noOutStage.set(kFlagOutStage, false);
        CHECK(liveq::matchTierParams(noOutStage) == liveq::kTierNone, "szigorú Legjobb: kFlagOutStage=false -> Egyéni");

        // Kis gépigény és Kiegyensúlyozott marad tűrő
        ParamData lowNoD = mqtest::tierParams(liveq::kTierLow);
        lowNoD.ditherMode = 0;
        ParamData balNoD = mqtest::tierParams(liveq::kTierBalanced);
        balNoD.ditherMode = 0;
        CHECK(liveq::matchTierParams(lowNoD) == liveq::kTierLow &&
                  liveq::matchTierParams(balNoD) == liveq::kTierBalanced,
              "Kis gépigény és Kiegyensúlyozott dither nélkül is felismerhető marad");

        // A live_quality.hpp bestTier szabálya: dither nélküli régi Legjobb 48 kHz-en NEM kapja a Legjobb-specifikus IIR Loudness ugrást
        const auto chOwner = makeChain();
        AetherChain& ch = *chOwner;
        ch.setLiveCap(true, false);
        ch.setSampleRate(48000.0);
        const ParamData effBest = ch.effectiveFor(best);
        const ParamData effOld = ch.effectiveFor(noDither);
        CHECK(effBest.loudMode == 0 && effOld.loudMode == 2,
              "bestTier élő korlát: valódi Legjobb -> Loudness 0, dither nélküli Egyéni -> Loudness 2 (%d / %d)",
              effBest.loudMode, effOld.loudMode);
    }
}

// ------------------------------------------------------------------ S10-M1: közös fázissimítás

/** Egy polinom (p0 + p1·z⁻¹ + p2·z⁻²) csoportkésése mintában az ω körfrekvencián: Re(Σ k·p_k·e^{−jωk} / Σ p_k·e^{−jωk}). */
static double polyGdSamples(const double p[3], double w) {
    std::complex<double> s(0, 0), sk(0, 0);
    for (int k = 0; k < 3; ++k) {
        const std::complex<double> e = std::polar(1.0, -w * k);
        s += p[k] * e;
        sk += static_cast<double>(k) * p[k] * e;
    }
    return (sk / s).real();
}

/** A szakaszok együtthatóiból (a feldolgozástól függetlenül) számolt csoportkésés ms-ban. */
static double analyticGdMs(const double* f0, const double* q, int n, double f, double sr) {
    const double w = 2.0 * kPi * f / sr;
    double gd = 0.0;
    for (int k = 0; k < n; ++k) {
        double c[5];
        phase::allpassCoefficients(f0[k], q[k], sr, c);
        const double num[3] = { c[0], c[1], c[2] }, den[3] = { 1.0, c[3], c[4] };
        gd += polyGdSamples(num, w) - polyGdSamples(den, w);
    }
    return gd / sr * 1e3;
}

/** Impulzusválaszból (DFT) az átvitel amplitúdója dB-ben és a csoportkésés ms-ban az f frekvencián. */
static void irResponse(const std::vector<float>& h, double f, double sr, double& magDb, double& gdMs) {
    const double w = 2.0 * kPi * f / sr;
    std::complex<double> s(0, 0), sn(0, 0);
    for (size_t n = 0; n < h.size(); ++n) {
        const std::complex<double> e = std::polar(1.0, -w * static_cast<double>(n));
        s += static_cast<double>(h[n]) * e;
        sn += static_cast<double>(n) * static_cast<double>(h[n]) * e;
    }
    magDb = 20.0 * std::log10(std::abs(s));
    gdMs = (sn / s).real() / sr * 1e3;
}

/** A hívó szál CPU-ideje másodpercben (Linuxon; máshol 0, és a mérés kimarad). */
static double threadCpuSec() {
#if defined(__linux__)
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) + 1e-9 * static_cast<double>(ts.tv_nsec);
#else
    return 0.0;
#endif
}

/**
 * K7: a Legjobb fokozat a dithert úgy kapcsolja be, hogy a kikapcsolt Kimeneti fokozatban eltett szint, polaritás és
 * késleltetés nem lép életbe; az értékek megmaradnak, és kézi bekapcsoláskor ugyanazok élnek.
 */
static void testTierKeepsOutStage() {
    std::printf("[24b] Legjobb fokozat: a kikapcsolt Kimeneti fokozat értékei nem lépnek életbe\n");
    constexpr double kSr = 48000.0;
    constexpr size_t kBlk = 512;
    constexpr float kLsb24 = 1.0f / 8388608.0f;
    ParamData saved = transparentParams();
    saved.chDelayMs[0] = 5.0f;
    saved.chGainDb[0] = 3.0f;
    saved.chInvert[1] = 1;
    sanitizeParams(saved);
    ParamData best = saved;
    audioopt::AudioOptions opts;
    liveq::applyTierWithUpsample(best, opts, liveq::kTierBest);   // a set_quality_tier és a terhelés-tanácsadó útja
    sanitizeParams(best);
    CHECK(!best.has(kFlagOutStage) && best.chDelayMs[0] == 5.0f && best.chGainDb[0] == 3.0f && best.chInvert[1] == 1,
          "a modul kikapcsolva marad, az eltett értékek megvannak");
    CHECK(liveq::matchTierParams(best) == liveq::kTierBest, "a beállítás a Legjobb fokozatként ismerhető fel");

    for (const bool live : { false, true }) {
        const auto owner = makeChain();
        AetherChain& c = *owner;
        if (live) c.setLiveCap(true, false);
        c.setSampleRate(kSr);
        std::vector<float> x[2], y[2];
        const auto run = [&](const ParamData& d, bool modified) {
            c.applyParamsRT(d);
            c.setInputModified(modified);
            for (auto* v : { x, y }) { v[0].clear(); v[1].clear(); }
            for (size_t b = 0; b < 40; ++b) {
                std::vector<float> l(kBlk), r(kBlk);
                for (size_t i = 0; i < kBlk; ++i) {
                    const double t = double(b * kBlk + i) / kSr;
                    l[i] = float(0.25 * std::sin(2 * kPi * 997.0 * t));
                    r[i] = float(0.2 * std::sin(2 * kPi * 313.0 * t + 0.4));
                }
                x[0].insert(x[0].end(), l.begin(), l.end());
                x[1].insert(x[1].end(), r.begin(), r.end());
                c.process(l.data(), r.data(), kBlk);
                y[0].insert(y[0].end(), l.begin(), l.end());
                y[1].insert(y[1].end(), r.begin(), r.end());
            }
        };
        const auto diff = [&]() {
            float m = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                for (size_t i = 0; i < x[ch].size(); ++i) m = std::max(m, std::fabs(x[ch][i] - y[ch][i]));
            return m;
        };
        const auto onGrid = [&]() {
            for (int ch = 0; ch < 2; ++ch)
                for (const float v : y[ch])
                    if (v / kLsb24 != std::nearbyint(v / kLsb24)) return false;
            return true;
        };
        const char* where = live ? "élő lánc" : "lejátszó lánca";
        run(saved, true);
        CHECK(diff() == 0.0f, "%s, a fokozat előtt: a jel bitre érintetlen", where);
        run(best, true);
        CHECK(diff() > 0.0f && diff() < 6.0f * kLsb24 && onGrid(),
              "%s, Legjobb: a szint, a polaritás és a késleltetés változatlan, csak a dither fut (legnagyobb eltérés %.1f LSB, 24 bit)",
              where, diff() / kLsb24);
        run(best, false);
        CHECK(diff() == 0.0f, "%s, Legjobb, érintetlen jelnél: a dither sem fut, bitre azonos", where);
        run(saved, true);
        CHECK(diff() == 0.0f, "%s, visszavonás után: bitre az eredeti", where);
    }
    // Kézi bekapcsolás: az eltett értékek élnek. Az eleve bekapcsolt modulon a fokozat nem változtat.
    ParamData on = saved;
    on.set(kFlagOutStage, true);
    ParamData onBest = on;
    liveq::applyTier(onBest, liveq::kTierBest);
    ParamData manual = best;
    manual.set(kFlagOutStage, true);
    for (const auto& [name, d] : { std::pair<const char*, ParamData>{ "bekapcsolt modul, utána Legjobb", onBest }, { "Legjobb, utána kézi bekapcsolás", manual } }) {
        const auto owner = makeChain();
        AetherChain& c = *owner;
        c.setSampleRate(kSr);
        c.applyParamsRT(d);
        std::vector<float> L(8192), R(8192);
        for (size_t i = 0; i < L.size(); ++i) L[i] = R[i] = float(0.25 * std::sin(2 * kPi * 997.0 * double(i) / kSr));
        const std::vector<float> in = L;
        for (size_t o = 0; o < L.size(); o += kBlk) c.process(L.data() + o, R.data() + o, kBlk);
        const float g = std::pow(10.0f, 3.0f / 20.0f);
        float worst = 0.0f;
        for (size_t i = 4096; i < L.size(); ++i)   // 5 ms = 240 minta
            worst = std::max({ worst, std::fabs(L[i] - g * in[i - 240]), std::fabs(R[i] + in[i]) });
        CHECK(d.has(kFlagOutStage) && worst < 8.0f * kLsb24, "%s: +3 dB, 5 ms és fordított polaritás (eltérés %.1f LSB)",
              name, worst / kLsb24);
    }
    // A limiter saját dithere ilyenkor is kikapcsol (a lánc végi fut)
    ParamData lim = saved;
    lim.set(kFlagLimiter, true);
    lim.limDither = 1;
    liveq::applyTier(lim, liveq::kTierBest);
    const auto owner = makeChain();
    owner->setSampleRate(kSr);
    CHECK(owner->effectiveFor(lim).limDither == 0, "a limiter saját dithere a lánc végi mellett nem fut");
}

static void testPhaseSmooth() {
    std::printf("[S10-M1] Közös fázissimítás: all-pass blokk (menet, csoportkésés, bitpontos kikapcsolás, csúszás, CPU)\n");
    const double sr = 48000.0;

    // (1) A modul impulzusválasza a valódi kódon (blokkos feldolgozás): az amplitúdó minden frekvencián 0 dB, a
    // csoportkésés a szakaszok együtthatóiból számolt értékkel egyezik
    {
        ParamData d = transparentParams();
        d.set(kFlagPhaseSmooth, true);
        d.psCount = 3;
        d.psF0Hz[0] = 45.0f; d.psQ[0] = 1.0f;
        d.psF0Hz[1] = 120.0f; d.psQ[1] = 2.0f;
        d.psF0Hz[2] = 300.0f; d.psQ[2] = 0.3f;
        phase::PhaseSmooth ps;
        ps.setSampleRate(48000);
        ps.update(d);
        std::vector<float> L(96000, 0.0f), R(96000, 0.0f);
        L[0] = 1.0f; R[0] = 1.0f;
        runBlocks([&](float* l, float* r, size_t m) { ps.process(l, r, m); }, L, R, 480);
        const double f0[3] = { 45.0, 120.0, 300.0 }, q[3] = { 1.0, 2.0, 0.3 };
        double worstMag = 0.0, worstGd = 0.0;
        for (double f : { 10.0, 20.0, 30.0, 45.0, 60.0, 90.0, 120.0, 160.0, 220.0, 300.0, 500.0, 1000.0, 5000.0, 15000.0 }) {
            double mag = 0.0, gd = 0.0;
            irResponse(L, f, sr, mag, gd);
            const double ref = analyticGdMs(f0, q, 3, f, sr);
            worstMag = std::max(worstMag, std::fabs(mag));
            worstGd = std::max(worstGd, std::fabs(gd - ref) / std::max(0.05, std::fabs(ref)));
        }
        CHECK(worstMag < 0.001 && worstGd < 0.002,
              "3 szakasz (45 Hz Q1, 120 Hz Q2, 300 Hz Q0,3): az amplitúdó legfeljebb %.1e dB-lel tér el 0-tól (10 Hz–15 kHz), "
              "a csoportkésés relatív eltérése a képlettől legfeljebb %.1e", worstMag, worstGd);
        CHECK(std::equal(L.begin(), L.end(), R.begin()), "a bal és a jobb csatorna ugyanazt a szűrőt kapja (bitre azonos IR)");
        // Az analóg közelítés f0-n: τ ≈ 2Q / (π·f0); egyetlen szakasszal
        ParamData d1 = d;
        d1.psCount = 1; d1.psF0Hz[0] = 50.0f; d1.psQ[0] = 1.0f;
        phase::PhaseSmooth p1;
        p1.setSampleRate(48000);
        p1.update(d1);
        std::vector<float> h(96000, 0.0f), hr(96000, 0.0f);
        h[0] = 1.0f;
        runBlocks([&](float* l, float* r, size_t m) { p1.process(l, r, m); }, h, hr, 256);
        double mag = 0.0, gd = 0.0;
        irResponse(h, 50.0, sr, mag, gd);
        const double analog = 2.0 * 1.0 / (kPi * 50.0) * 1e3;
        CHECK(std::fabs(gd - analog) / analog < 0.01, "50 Hz, Q 1: a csoportkésés f0-n %.3f ms (analóg közelítés: %.3f ms)",
              gd, analog);
    }

    // (2) Kikapcsolva a lánc bitre azonosan enged át (az elejétől), és a dither sem indul el miatta; a bekapcsolt jelző
    // 0 szakasszal és a beállított szakaszok jelző nélkül is átlátszó
    {
        auto fullyUnchanged = [&](const ParamData& d) {
            const auto chainOwner = makeChain();
            AetherChain& chain = *chainOwner;
            chain.setSampleRate(sr);
            chain.applyParamsRT(d);
            std::mt19937 rng(11);
            std::uniform_real_distribution<float> u(-0.9f, 0.9f);
            std::vector<float> L(48000), R(48000);
            for (auto& v : L) v = u(rng);
            for (auto& v : R) v = u(rng);
            const std::vector<float> L0 = L, R0 = R;
            runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, L, R, 480);
            return std::memcmp(L.data(), L0.data(), L.size() * sizeof(float)) == 0 &&
                   std::memcmp(R.data(), R0.data(), R.size() * sizeof(float)) == 0;
        };
        ParamData dither = transparentParams();
        dither.set(kFlagOutStage, true);
        dither.ditherMode = 1;   // TPDF: csak akkor fut, ha a lánc módosít
        ParamData flagNoCount = dither;
        flagNoCount.set(kFlagPhaseSmooth, true);
        flagNoCount.psCount = 0;
        ParamData countNoFlag = dither;
        countNoFlag.psCount = 2;
        CHECK(fullyUnchanged(dither) && fullyUnchanged(flagNoCount) && fullyUnchanged(countNoFlag) &&
                  !AetherChain::modifiesSignal(flagNoCount) && !AetherChain::modifiesSignal(countNoFlag),
              "kikapcsolt fázissimítás (jelző 0 szakasszal, illetve szakaszok jelző nélkül): bitre azonos kimenet, "
              "bekapcsolt dither mellett is (nem indul el)");
        ParamData on = flagNoCount;
        on.psCount = 1;
        CHECK(AetherChain::modifiesSignal(on) && !fullyUnchanged(on), "bekapcsolva (1 szakasz) a lánc jelzi, hogy módosít");
    }

    // (3) Átvétel: futó szinusz mellett az f0 és a Q változik (azonos szakaszszám). Nincs kattanás (a minták közti
    // lépés nem nagyobb a szinusz legnagyobb lépésének 1,5-szeresénél), nincs csend (az 5 ms-os RMS nem esik az
    // elvárt 90 %-a alá), és a csúszás véget ér a célértéken
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagPhaseSmooth, true);
        d.psCount = 2;
        d.psF0Hz[0] = 50.0f; d.psQ[0] = 1.0f;
        d.psF0Hz[1] = 90.0f; d.psQ[1] = 0.5f;
        chain.applyParamsRT(d);
        const double f = 60.0, amp = 0.5;
        const size_t total = 96000, change = 48000, block = 480;
        std::vector<float> L(total), R(total);
        for (size_t i = 0; i < total; ++i) L[i] = R[i] = static_cast<float>(amp * std::sin(2.0 * kPi * f * i / sr));
        for (size_t off = 0; off < total; off += block) {
            if (off == change) {
                ParamData d2 = d;
                d2.psF0Hz[0] = 200.0f; d2.psQ[0] = 2.5f;
                d2.psF0Hz[1] = 35.0f; d2.psQ[1] = 3.0f;
                chain.applyParamsRT(d2);
            }
            chain.process(L.data() + off, R.data() + off, block);
        }
        const double maxStep = amp * 2.0 * kPi * f / sr;
        double worstStep = 0.0, minRms = 1e9;
        const size_t win = 240;
        for (size_t i = change - 4800; i + 1 < total; ++i) worstStep = std::max(worstStep, std::fabs(double(L[i + 1]) - L[i]));
        for (size_t i = change - 4800; i + win <= total; i += win / 2) {
            double s = 0.0;
            for (size_t j = i; j < i + win; ++j) s += double(L[j]) * L[j];
            minRms = std::max(0.0, std::min(minRms, std::sqrt(s / win)));
        }
        // 5 ms-os ablakban a 60 Hz-es szinusz RMS-e a fázistól függ (a periódus 16,7 ms): az elvárt alsó korlát a
        // csúszás nélküli jel legkisebb 5 ms-os RMS-e
        double refMin = 1e9;
        for (size_t i = 0; i + win <= 4800; i += 1) {
            double s = 0.0;
            for (size_t j = i; j < i + win; ++j) {
                const double v = amp * std::sin(2.0 * kPi * f * j / sr);
                s += v * v;
            }
            refMin = std::min(refMin, std::sqrt(s / win));
        }
        CHECK(worstStep <= 1.5 * maxStep && minRms >= 0.9 * refMin,
              "f0/Q váltás futó jel mellett: a legnagyobb mintalépés %.5f (a szinuszé %.5f), a legkisebb 5 ms-os RMS %.4f "
              "(elvárt ≥ %.4f): nincs kattanás és csend", worstStep, maxStep, minRms, 0.9 * refMin);
    }
    {
        phase::PhaseSmooth ps;
        ps.setSampleRate(48000);
        ParamData d = transparentParams();
        d.set(kFlagPhaseSmooth, true);
        d.psCount = 1; d.psF0Hz[0] = 40.0f; d.psQ[0] = 0.7f;
        ps.update(d);
        d.psF0Hz[0] = 250.0f; d.psQ[0] = 2.0f;
        ps.update(d);
        std::vector<float> L(48000, 0.0f), R(48000, 0.0f);
        bool midway = false;
        for (size_t off = 0; off < L.size(); off += 480) {
            ps.process(L.data() + off, R.data() + off, 480);
            if (off == 960 && ps.currentF0(0) > 41.0 && ps.currentF0(0) < 249.0) midway = true;
        }
        CHECK(midway && !ps.gliding() && ps.currentF0(0) == 250.0 && ps.currentQ(0) == 2.0,
              "a csúszás fokozatos (30 ms-nál köztes f0), és 1 s alatt pontosan a célértéken áll meg (%.3f Hz, Q %.3f)",
              ps.currentF0(0), ps.currentQ(0));
    }

    // (4) CPU-idő (a szál CPU-ideje, Linuxon): 4 szakasz, 10 s zaj, majd 10 s csend (denormál-ellenőrzés), 48 kHz,
    // 480-as blokkok, a valódi láncon
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        ParamData d = transparentParams();
        d.set(kFlagPhaseSmooth, true);
        d.psCount = 4;
        for (int k = 0; k < 4; ++k) { d.psF0Hz[k] = 30.0f + 60.0f * k; d.psQ[k] = 3.0f; }
        chain.applyParamsRT(d);
        const auto bareOwner = makeChain();
        AetherChain& bare = *bareOwner;
        bare.setSampleRate(sr);
        bare.applyParamsRT(transparentParams());
        const size_t n = 480000, block = 480;
        std::mt19937 rng(5);
        std::uniform_real_distribution<float> u(-0.5f, 0.5f);
        std::vector<float> nL(n), nR(n), zL(n, 0.0f), zR(n, 0.0f), bL(n), bR(n);
        for (size_t i = 0; i < n; ++i) { nL[i] = u(rng); nR[i] = u(rng); }
        bL = nL; bR = nR;
        const double t0 = threadCpuSec();
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, nL, nR, block);
        const double t1 = threadCpuSec();
        runBlocks([&](float* l, float* r, size_t m) { chain.process(l, r, m); }, zL, zR, block);
        const double t2 = threadCpuSec();
        runBlocks([&](float* l, float* r, size_t m) { bare.process(l, r, m); }, bL, bR, block);
        const double t3 = threadCpuSec();
        const double audioSec = static_cast<double>(n) / sr;
        const double noise = t1 - t0, silence = t2 - t1, base = t3 - t2;
        // Az első 1 s-ban a zaj utózengése még szól (30 Hz, Q 3: időállandó 2Q/ω0 ≈ 32 ms); utána a kimenet csend
        const bool silent = std::all_of(zL.begin() + 48000, zL.end(), [](float v) { return std::fabs(v) < 1e-6f; });
        if (t0 > 0.0) {
            std::printf("    CPU-idő 10 s hangra: zaj %.1f ms, csend %.1f ms, üres lánc %.1f ms (a hangidő %.3f %%-a, "
                        "a blokk nélkül %.3f %%)\n", noise * 1e3, silence * 1e3, base * 1e3, 100.0 * noise / audioSec,
                        100.0 * base / audioSec);
            CHECK(silence <= 1.5 * noise + 0.005 && noise < 0.05 * audioSec && silent,
                  "4 szakasz: a csend nem lassabb a zajnál (denormál nincs), a CPU-idő a hangidő %.3f %%-a (< 5 %%)",
                  100.0 * noise / audioSec);
        } else {
            CHECK(silent, "csend után a kimenet csend (a CPU-idő mérése ezen a platformon kimarad)");
        }
    }
}

/**
 * A lánc bemeneti szűrője (AetherChain::zeroNonFinite, processChunk eleje): a NaN / végtelen minta helyére 0 kerül,
 * mielőtt a rekurzív modulok (fázissimítás, IIR mélyvágás és mono, A/B-szintmérő, EQ) állapotába jutna.
 */
static void testInputSanitize() {
    std::printf("[NaN-szűrő] Sérült bemeneti minták kiszűrése a lánc elején\n");

    // (1) A szűrőfüggvény mind a 2^32 bitmintán: a véges minta bitre érintetlen, a NaN és a végtelen helyére +0 kerül
    {
        std::vector<float> buf(1u << 16);
        uint64_t finiteChanged = 0, nonFiniteWrong = 0, replaced = 0, nonFinite = 0;
        for (uint64_t base = 0; base < (uint64_t{1} << 32); base += buf.size()) {
            for (size_t i = 0; i < buf.size(); ++i) {
                const uint32_t u = static_cast<uint32_t>(base + i);
                std::memcpy(&buf[i], &u, sizeof u);
            }
            replaced += AetherChain::zeroNonFinite(buf.data(), buf.size());
            for (size_t i = 0; i < buf.size(); ++i) {
                const uint32_t u = static_cast<uint32_t>(base + i);
                uint32_t v;
                std::memcpy(&v, &buf[i], sizeof v);
                if ((u & 0x7f800000u) == 0x7f800000u) { ++nonFinite; nonFiniteWrong += (v != 0u); }
                else finiteChanged += (v != u);
            }
        }
        CHECK(finiteChanged == 0 && nonFiniteWrong == 0 && replaced == nonFinite && nonFinite == (uint64_t{1} << 24),
              "mind a 2^32 bitminta: véges és bitre változott %llu, nem véges %llu (ebből nem +0 lett %llu), cserélve %llu",
              static_cast<unsigned long long>(finiteChanged), static_cast<unsigned long long>(nonFinite),
              static_cast<unsigned long long>(nonFiniteWrong), static_cast<unsigned long long>(replaced));
    }

    // (2) A valódi láncon: fázissimítás, IIR mélyvágás, IIR mono A/B-vel (nyers ág), EQ A/B-vel; zenei jel (rózsazaj),
    // 1,0 s-nál NaN a bal, 1,5 s-nál +végtelen a jobb csatornán
    const uint32_t sr = 48000;
    ParamData d = transparentParams();
    d.set(kFlagPhaseSmooth, true);
    d.psCount = 2;
    d.psF0Hz[0] = 45.0f; d.psQ[0] = 1.0f;
    d.psF0Hz[1] = 120.0f; d.psQ[1] = 2.0f;
    d.subsonicHz = 20; d.subsonicMode = 0;
    d.set(kFlagMono, true); d.monoMode = 0; d.monoAmount = 100.0f; d.monoFreqHz = 100.0f; d.monoCompare = 1;
    d.set(kFlagEq, true); d.numBands = 1;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].freq = 1000.0f; d.bands[0].gainDb = 3.0f; d.bands[0].q = 1.0f;
    d.eqCompare = 1;
    auto run = [&](std::vector<float>& L, std::vector<float>& R, uint64_t* replaced) {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.applyParamsRT(d);
        std::vector<float> zl(4800, 0.0f), zr(4800, 0.0f);
        for (int k = 0; k < 3; ++k) chain.process(zl.data(), zr.data(), zl.size());   // a bekapcsolás úsztatása lezajlik
        runBlocks([&](float* a, float* b, size_t m) { chain.process(a, b, m); }, L, R, 480);
        if (replaced) *replaced = chain.inputNonFiniteSamples();
    };
    const size_t n = 5 * sr;
    std::vector<float> cleanL = pinkNoise(n, 21, 0.2), cleanR = pinkNoise(n, 22, 0.2);
    std::vector<float> refL = cleanL, refR = cleanR, refL2 = cleanL, refR2 = cleanR;
    uint64_t refReplaced = 1;
    run(refL, refR, &refReplaced);
    run(refL2, refR2, nullptr);
    CHECK(refReplaced == 0 && refL == refL2 && refR == refR2,
          "ép jel: a szűrő semmit nem cserélt (%llu), és a kimenet két futásban bitre azonos",
          static_cast<unsigned long long>(refReplaced));
    std::vector<float> L = cleanL, R = cleanR;
    L[sr] = std::numeric_limits<float>::quiet_NaN();
    R[sr + sr / 2] = std::numeric_limits<float>::infinity();
    uint64_t replaced = 0;
    run(L, R, &replaced);
    bool finite = true;
    for (size_t i = 0; i < n; ++i) finite = finite && std::isfinite(L[i]) && std::isfinite(R[i]);
    // Eltérés; a NaN / végtelen végtelennek számít (az std::max a NaN-t elnyelné)
    auto dev = [](float a, float b) {
        const double e = std::fabs(double(a) - double(b));
        return e <= 1e30 ? e : std::numeric_limits<double>::infinity();
    };
    double peak = 0.0, diffTail = 0.0, diffAt = 0.0;
    for (size_t i = 0; i < n; ++i) peak = std::max(peak, double(std::fabs(refL[i])));
    for (size_t i = 3 * sr; i < n; ++i) diffTail = std::max(diffTail, std::max(dev(L[i], refL[i]), dev(R[i], refR[i])));
    for (size_t i = sr; i < sr + sr / 10; ++i) diffAt = std::max(diffAt, dev(L[i], refL[i]));
    CHECK(finite && replaced == 2, "NaN és végtelen a bemeneten: a kimenet végig véges, a szűrő %llu mintát cserélt",
          static_cast<unsigned long long>(replaced));
    CHECK(diffTail <= 1e-5 * peak && diffAt > 0.0,
          "a 3. másodperctől az ép jel kimenetével egyezik: legnagyobb eltérés %.2e (a csúcs %.2e-szerese; határ 1e-5); "
          "a hibás minta után még eltér (%.2e)", diffTail, diffTail / peak, diffAt);

    // (3) Kikapcsolt DSP mellett (bitpontos átmenet) a szűrő nem fut: a jel, a NaN is, érintetlen
    {
        const auto chainOwner = makeChain();
        AetherChain& chain = *chainOwner;
        chain.setSampleRate(sr);
        chain.applyParamsRT(transparentParams());
        std::vector<float> a = cleanL, b = cleanR;
        a[100] = std::numeric_limits<float>::quiet_NaN();
        const std::vector<float> a0 = a, b0 = b;
        runBlocks([&](float* x, float* y, size_t m) { chain.process(x, y, m); }, a, b, 480);
        bool same = std::isnan(a[100]) && chain.inputNonFiniteSamples() == 0;
        for (size_t i = 0; i < n; ++i) if (i != 100) same = same && std::memcmp(&a[i], &a0[i], 4) == 0;
        same = same && std::memcmp(b.data(), b0.data(), n * sizeof(float)) == 0;
        CHECK(same, "kikapcsolt DSP: a szűrő nem fut, a jel bitre érintetlen (a NaN is átmegy, mint eddig)");
    }
}

namespace k35test {

/** A várt kimenet közvetlen (időtartománybeli) konvolúcióval, késleltetés nélkül. */
static std::vector<float> direct(const std::vector<float>& a, const std::vector<float>& ha, const std::vector<float>* b = nullptr,
                                 const std::vector<float>* hb = nullptr) {
    std::vector<float> y(a.size());
    for (size_t i = 0; i < a.size(); ++i) {
        const size_t m = std::min(i + 1, ha.size());
        double s = 0.0;
        for (size_t k = 0; k < m; ++k) s += static_cast<double>(ha[k]) * a[i - k];
        if (b) for (size_t k = 0; k < m; ++k) s += static_cast<double>((*hb)[k]) * (*b)[i - k];
        y[i] = static_cast<float>(s);
    }
    return y;
}

/** Az y legnagyobb eltérése a `lag` mintával késő várt jeltől a [from, to) szakaszon. */
static double worst(const std::vector<float>& y, const std::vector<float>& ref, size_t lag, size_t from, size_t to) {
    double e = 0.0;
    for (size_t i = from; i < std::min(to, y.size()); ++i)
        e = std::max(e, std::fabs(static_cast<double>(y[i]) - (i >= lag ? ref[i - lag] : 0.0f)));
    return e;
}

static std::vector<float> noise(size_t n, unsigned seed, float amp) {
    std::mt19937 g(seed);
    std::uniform_real_distribution<float> u(-amp, amp);
    std::vector<float> v(n);
    for (auto& s : v) s = u(g);
    return v;
}

/** `built` méretre készült példány, a hívások mérete a `size(i)` szerint. */
template <class Size>
static void stream(const ee::ConvKernel& k, uint32_t built, const std::vector<float>& xL, const std::vector<float>& xR, Size&& size,
                   std::vector<float>& yL, std::vector<float>& yR) {
    ee::ZitaInstance z;
    yL = xL;
    yR = xR;
    if (!z.init(k, built)) { yL.assign(xL.size(), 99.0f); return; }
    size_t i = 0;
    for (size_t off = 0; off < yL.size(); ++i) {
        const size_t n = std::min<size_t>(size(i), yL.size() - off);
        z.process(yL.data() + off, yR.data() + off, n);
        off += n;
    }
}

/** A valódi lánc egyetlen konvolverrel, háttérszállal; a jel megállás nélkül megy át rajta. */
struct Rig {
    std::vector<float> xL, xR, yL, yR, refL, refR;
    size_t pos = 0;
    std::unique_ptr<AetherChain> owner = makeChain();
    AetherChain& c = *owner;
    Rig(size_t samples, size_t irLen) : xL(noise(samples, 1, 0.1f)), xR(noise(samples, 2, 0.1f)) {   // halk: a kimenet 1 alatt marad, a lánc nem vág
        const IrData ir = k17test::noiseIr(irLen, 48000);
        refL = direct(xL, ir.left);
        refR = direct(xR, ir.right);
        c.setSampleRate(48000);
        c.startWorker();
        c.submitIr(ir);
        set(true);
    }
    void set(bool on) {
        ParamData d = transparentParams();
        d.set(kFlagConvolver, on);
        d.convAutogain = 0;
        c.applyParamsRT(d);
    }
    /** Az első méret, és a példány elkészülte csend mellett (a kimenetbe nem számít bele). */
    void start(size_t n) {
        std::vector<float> z(n, 0.0f), z2(n, 0.0f);
        c.process(z.data(), z2.data(), n);
        for (int k = 0; k < 400 && !c.convolverActive(); ++k) {
            c.waitIdle();
            c.process(z.data(), z2.data(), n);
        }
        for (int k = 0; k < 40; ++k) c.process(z.data(), z2.data(), n);   // a bekapcsolás átúsztatása
    }
    void call(size_t n) {
        n = std::min(n, xL.size() - pos);
        if (!n) return;
        std::vector<float> l(xL.begin() + pos, xL.begin() + pos + n), r(xR.begin() + pos, xR.begin() + pos + n);
        c.process(l.data(), r.data(), n);
        yL.insert(yL.end(), l.begin(), l.end());
        yR.insert(yR.end(), r.begin(), r.end());
        pos += n;
    }
    /**
     * n méretű hívások, amíg az új példány átveszi a hangot (a háttérszálat ennyivel megvárva), legfeljebb `end`-ig. Ha a
     * késleltetés nem árulja el a cserét (want == a mostani), végig megy.
     */
    void callUntil(size_t n, size_t end, size_t want) {
        const bool visible = latency() != want;
        while (pos < end && !(visible && latency() == want)) {
            call(n);
            c.waitIdle();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    size_t latency() const { return c.dspLatencySamples(480); }   // csak a konvolver szól: ez az ő késleltetése
    double error(size_t lag, size_t from, size_t to) const {
        return std::max(worst(yL, refL, lag, from, to), worst(yR, refR, lag, from, to));
    }
};

} // namespace k35test

/**
 * K35: a konvolúció a hívások méretétől függetlenül folytonos. A várt kimenet közvetlen konvolúcióval készül; az eltérés
 * csak kerekítés lehet, a késleltetés pedig állandó.
 */
static void testConvolverCallSize() {
    using namespace k35test;
    std::printf("\n[K35] Konvolver: folytonos kimenet bármilyen és változó hívásméretnél\n");
    constexpr double kTol = 2e-6;
    // 1. A példány magában, 4 csatornás kernellel (áthallással)
    {
        const std::vector<float> xL = noise(24000, 11, 0.5f), xR = noise(24000, 12, 0.5f);
        ee::ConvKernel k;
        k.rate = 48000;
        k.left = noise(5000, 13, 0.02f);
        k.right = noise(5000, 14, 0.02f);
        k.lr = noise(5000, 15, 0.02f);
        k.rl = noise(5000, 16, 0.02f);
        const std::vector<float> refL = direct(xL, k.left, &xR, &k.rl), refR = direct(xR, k.right, &xL, &k.lr);
        std::vector<float> yL, yR;
        for (uint32_t q : { 480u, 512u, 1024u, 441u, 882u, 528u, 1056u, 160u, 144u, 100u }) {
            stream(k, q, xL, xR, [q](size_t) { return q; }, yL, yR);
            const size_t lag = ee::ZitaInstance::latencyFor(q);
            const double e = std::max(worst(yL, refL, lag, 0, yL.size()), worst(yR, refR, lag, 0, yR.size()));
            CHECK(e < kTol, "állandó %u-as hívás: az első mintától folytonos, %zu minta késéssel (eltérés %.1e)", q, lag, e);
        }
        for (uint32_t q : { 480u, 512u, 441u, 2048u }) {
            const size_t lag = ee::ZitaInstance::latencyFor(q);
            stream(k, q, xL, xR, [q](size_t i) { return i % 10 == 5 ? q / 2 : q; }, yL, yR);
            const double one = std::max(worst(yL, refL, lag, 0, yL.size()), worst(yR, refR, lag, 0, yR.size()));
            std::mt19937 g(q);
            std::uniform_int_distribution<int> d(1, 1500);
            stream(k, q, xL, xR, [&](size_t) { return static_cast<size_t>(d(g)); }, yL, yR);
            const double any = std::max(worst(yL, refL, lag, 0, yL.size()), worst(yR, refR, lag, 0, yR.size()));
            stream(k, q, xL, xR, [](size_t) { return size_t{20000}; }, yL, yR);
            const double big = std::max(worst(yL, refL, lag, 0, yL.size()), worst(yR, refR, lag, 0, yR.size()));
            CHECK(one < kTol && any < kTol && big < kTol,
                  "%u-ra készült példány: félméretű közbeszúrt, véletlen (1..1500) és 20000-es hívás is folytonos (%.1e / %.1e / %.1e)", q, one, any, big);
        }
    }
    // 2. A valódi lánc: egy-egy eltérő hívás
    {
        Rig r(72000, 6000);
        r.start(480);
        const size_t lag = r.latency();
        while (r.pos < r.xL.size()) {
            r.call(r.pos % 9600 == 4800 ? 240 : 480);
            if (r.pos % 9600 < 480) r.c.waitIdle();   // legyen ideje a háttérszálnak új példányt adni, ha akarna
        }
        CHECK(lag == 224 && r.error(lag, 0, r.xL.size()) < kTol && r.latency() == lag,
              "lánc: 480-as hívások közé szúrt 240-es: a jel végig a konvolvált (eltérés %.1e, késleltetés %zu)", r.error(lag, 0, r.xL.size()), lag);
    }
    {
        Rig r(48000, 6000);
        r.start(480);
        for (int i = 0; r.pos < r.xL.size(); ++i) r.call(i % 2 ? 479 : 480);
        r.c.waitIdle();
        CHECK(r.error(224, 0, r.xL.size()) < kTol, "lánc: 480 / 479 váltakozva: végig a konvolvált jel (eltérés %.1e)", r.error(224, 0, r.xL.size()));
    }
    // 3. Tartós váltás: az új méretre készült példány hallhatatlanul veszi át a hangot
    for (const auto& [from, to] : { std::pair<size_t, size_t>{ 1024, 256 }, { 480, 512 }, { 512, 441 } }) {
        Rig r(120000, 6000);
        r.start(from);
        const size_t lagA = r.latency(), lagB = ee::ZitaInstance::latencyFor(static_cast<uint32_t>(to));
        while (r.pos < 24000) r.call(from);
        r.callUntil(to, 80000, lagB);
        while (r.pos < r.xL.size()) r.call(to);
        // Minden minta a régi vagy az új késleltetésű konvolvált jel; más csak a 20 ms-os átúsztatásban lehet
        size_t other = 0, first = 0, last = 0;
        for (size_t i = 0; i < r.yL.size(); ++i) {
            auto at = [i](const std::vector<float>& ref, size_t lag) { return i >= lag ? ref[i - lag] : 0.0f; };
            if (std::fabs(r.yL[i] - at(r.refL, lagA)) < kTol || std::fabs(r.yL[i] - at(r.refL, lagB)) < kTol) continue;
            if (!other++) first = i;
            last = i;
        }
        CHECK(lagA == ee::ZitaInstance::latencyFor(static_cast<uint32_t>(from)) && r.latency() == lagB &&
                  r.error(lagB, 90000, r.xL.size()) < kTol,
              "lánc: tartós váltás %zu -> %zu: a végén az új méret késleltetése (%zu -> %zu minta)", from, to, lagA, r.latency());
        CHECK(other == 0 || last - first < 960, "lánc: %zu -> %zu: közben sem száraz jel, sem csend, csak a 20 ms-os átúsztatás (%zu minta)", from, to,
              other ? last - first + 1 : size_t{0});
    }
    // 4. A töltődő példány közben újabb méret, ki-be kapcsolás, új IR, ürítés és leállítás
    {
        Rig r(200000, 20000);
        r.start(1024);
        size_t sizes[] = { 256, 512, 480, 128, 960 };
        for (size_t n : sizes)
            for (int i = 0; i < 40; ++i) { r.call(n); if (i % 13 == 0) r.c.waitIdle(); }
        // Késleltetés közben változhat: elég, hogy a végén, állandó mérettel minden a helyén legyen
        r.callUntil(480, r.pos + 20000, 9999);   // negyed másodperc után ez a tartós méret; közben is épülhet új példány
        r.callUntil(480, 170000, 224);
        const size_t at = r.pos;
        while (r.pos < r.xL.size()) r.call(480);
        CHECK(r.latency() == 224 && r.error(224, at + 1000, r.xL.size()) < kTol, "lánc: sűrű méretváltások után a kimenet a konvolvált jel (eltérés %.1e)",
              r.error(224, at + 1000, r.xL.size()));
    }
    {
        Rig r(60000, 20000);
        r.start(1024);
        for (int i = 0; i < 60; ++i) { r.call(256); if (i > 50) r.c.waitIdle(); }   // elkészült az új példány, még töltődik
        IrData one;
        one.sampleRate = 48000;
        one.left.assign(300, 0.0f);
        one.left[0] = 0.5f;
        one.right = one.left;
        r.c.submitIr(one);
        for (int i = 0; i < 40; ++i) { r.call(256); r.c.waitIdle(); }
        const size_t at = r.pos;
        for (int i = 0; i < 40; ++i) r.call(256);
        double e = 0.0;
        for (size_t i = at; i < r.yL.size(); ++i) e = std::max(e, std::fabs(static_cast<double>(r.yL[i]) - 0.5 * r.xL[i]));
        CHECK(r.latency() == 0 && e < kTol, "lánc: töltődés közben új IR: azonnal az új szól, a félbemaradt példány nem (eltérés %.1e)", e);
        for (int i = 0; i < 60; ++i) { r.call(480); if (i > 50) r.c.waitIdle(); }
        r.c.requestFlush();
        r.call(480);   // leállítás egy töltődő példánnyal és függő cserével
    }
}

/** K35: a hívásméret változásainak számlálója (a plugin naplójához). */
static void testCallSizeCounter() {
    const auto owner = makeChain();
    AetherChain& c = *owner;
    std::vector<float> l(1024, 0.0f), r(1024, 0.0f);
    auto call = [&](size_t n) { c.process(l.data(), r.data(), n); };
    c.setSampleRate(48000);
    for (int i = 0; i < 10; ++i) call(480);
    const bool none = c.callSizeInfo().changes == 0;
    call(240);
    call(480);
    const AetherChain::CallSizeInfo a = c.callSizeInfo();
    c.setSampleRate(44100);
    for (int i = 0; i < 5; ++i) call(441);
    const AetherChain::CallSizeInfo b = c.callSizeInfo();
    CHECK(none && a.changes == 2 && a.from == 240 && a.to == 480, "hívásméret-számláló: 480 … 240, 480: két változás, legutóbb 240 -> 480 (%llu, %u -> %u)",
          static_cast<unsigned long long>(a.changes), a.from, a.to);
    CHECK(b.changes == 2, "a mintavétel váltásával járó új méret nem számít változásnak (%llu)", static_cast<unsigned long long>(b.changes));
}

#if defined(_WIN32)
/** A folyamat szálainak azonosítói. */
static std::vector<DWORD> processThreadIds() {
    std::vector<DWORD> ids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return ids;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
        if (te.th32OwnerProcessID == GetCurrentProcessId()) ids.push_back(te.th32ThreadID);
    CloseHandle(snap);
    return ids;
}

/** A `before` óta indult szálak prioritása (GetThreadPriority). */
static std::vector<int> newThreadPriorities(const std::vector<DWORD>& before) {
    std::vector<int> out;
    for (DWORD id : processThreadIds()) {
        if (std::find(before.begin(), before.end(), id) != before.end()) continue;
        if (HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, id)) {
            out.push_back(GetThreadPriority(h));
            CloseHandle(h);
        }
    }
    return out;
}

/**
 * K32 (Windows): a hangszál a zita segédszálait bevárja, ezért azok nem futhatnak a normál programok mögött.
 * 1. A konvolver és a Mono / Mélyvágás FIR minden segédszála TIME_CRITICAL. 2. Telített magoknál a process() nem áll
 * meg. A határ 100 ms (a hangmotor periódusa 10 ms): a javítás nélkül a várakozás másodperces nagyságrendű, egy
 * terhelt tesztgép ütemezési zaja viszont belefér. 3. A segédszálak FTZ | DAZ módban számolnak: nagyon halk jelnél
 * nem adnak denormális mintát, és a CPU-idejük nem nő meg.
 */
static void testConvolverHelperPriority() {
    std::printf("\n[K32] Konvolver-segédszálak prioritása (Windows)\n");
    ee::ConvKernel k;
    k.rate = 48000;
    k.left.resize(32768);
    for (size_t i = 0; i < k.left.size(); ++i)
        k.left[i] = 0.01f * std::exp(-static_cast<float>(i) / 8000.0f) * static_cast<float>(std::cos(0.37 * static_cast<double>(i)));
    k.right = k.left;

    auto check = [](const char* what, const std::vector<int>& pri, size_t atLeast) {
        size_t top = 0, below = 0;
        std::string list;
        for (int p : pri) {
            top += p == THREAD_PRIORITY_TIME_CRITICAL;
            below += p < THREAD_PRIORITY_NORMAL;
            list += " " + std::to_string(p);
        }
        CHECK(top >= atLeast && below == 0, "%s: legalább %zu segédszál, mind TIME_CRITICAL (15); mért:%s", what, atLeast, list.c_str());
    };
    {
        const std::vector<DWORD> before = processThreadIds();
        ee::ZitaInstance fir;
        CHECK(fir.initFir(std::vector<float>(k.left.begin(), k.left.begin() + 25201), 64, 2), "FIR-példány init (25201 együttható, 64-es blokk)");
        check("Mono / Mélyvágás FIR", newThreadPriorities(before), 3);
    }
    const std::vector<DWORD> before = processThreadIds();
    ee::ZitaInstance zi;
    CHECK(zi.init(k, 480), "konvolver init (32768 minta, 480-as hívás)");
    check("Convolver", newThreadPriorities(before), 2);

    // Denormálisok: az IR első 4096 mintája 0, így a kimenetet csak a segédszálak adják. A hívó szál itt nem FTZ módban
    // fut, ezért a segédszáltól jövő denormális minta eljut a kimenetig.
    {
        ee::ConvKernel tail = k;
        std::fill(tail.left.begin(), tail.left.begin() + 4096, 0.0f);
        tail.right = tail.left;
        const bool clock = load::calibrateThreadCpuClock();
        auto run = [&](float amp, size_t& denormal, size_t& nonzero) {
            load::HelperCpuCounters cpu;
            {
                ee::ZitaInstance z;
                z.setHelperCpuCounters(&cpu);
                CHECK(z.init(tail, 480), "konvolver init (%.0e csúcsú jel)", static_cast<double>(amp));
                std::mt19937 rng(32);
                std::uniform_real_distribution<float> u(-1.0f, 1.0f);
                std::vector<float> L(480), R(480);
                for (int b = 0; b < 400; ++b) {
                    for (size_t i = 0; i < L.size(); ++i) { L[i] = amp * u(rng); R[i] = amp * u(rng); }
                    z.process(L.data(), R.data(), 480);
                    for (float v : L) { denormal += std::fpclassify(v) == FP_SUBNORMAL; nonzero += v != 0.0f; }
                }
            }   // a példány törlése bevárja a segédszálakat: a számláló végleges
            double ms = 0.0;
            for (uint64_t ns : cpu.snapshot().levelCpuNs) ms += static_cast<double>(ns) * 1e-6;
            return ms;
        };
        size_t d0 = 0, n0 = 0, d1 = 0, n1 = 0, dx = 0, nx = 0;
        const double normalMs = run(0.25f, d0, n0);
        const double quietMs = std::max(run(1e-37f, dx, nx), run(1e-38f, d1, n1));   // 1e-38: már a bemenet is denormális
        CHECK(n0 > 100000 && d0 == 0, "rendes jelnél a segédszálak kimenete megvan (%zu nem nulla minta)", n0);
        CHECK(d1 == 0, "nagyon halk jelnél a segédszálak nem adnak denormális mintát (%zu db)", d1);
        CHECK(clock && normalMs > 0.0 && quietMs < 4.0 * normalMs, "a segédszálak CPU-ideje nagyon halk jelnél nem nő meg (%.1f ms, rendes jelnél %.1f ms)",
              quietMs, normalMs);
    }

    // Két magra szűkítve, négy normál prioritású terhelő szál mellett
    DWORD_PTR own = 0, sys = 0, two = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &own, &sys)) {
        int n = 0;
        for (int b = static_cast<int>(8 * sizeof(DWORD_PTR)) - 1; b >= 0 && n < 2; --b)
            if (own & (static_cast<DWORD_PTR>(1) << b)) { two |= static_cast<DWORD_PTR>(1) << b; ++n; }
    }
    const bool pinned = two != 0 && SetProcessAffinityMask(GetCurrentProcess(), two);
    CHECK(pinned, "a folyamat két magra szűkítve");
    std::atomic<bool> stop{false};
    std::vector<std::thread> load;
    for (int i = 0; i < 4; ++i)
        load.emplace_back([&stop] {
            volatile double x = 1.0;
            while (!stop.load(std::memory_order_relaxed)) x = x * 1.0000001 + 1e-9;
        });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    size_t calls = 0, late = 0, over = 0;
    double worst = 0.0;
    std::thread audio([&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        std::vector<float> L(480), R(480);
        for (; calls < 500 && over < 3; ++calls) {
            for (size_t i = 0; i < L.size(); ++i) L[i] = R[i] = 0.25f * static_cast<float>(std::sin(0.05 * static_cast<double>(calls * 480 + i)));
            const auto t0 = std::chrono::steady_clock::now();
            zi.process(L.data(), R.data(), 480);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            worst = std::max(worst, ms);
            late += ms > 10.0;
            over += ms > 100.0;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    audio.join();
    stop = true;
    for (auto& t : load) t.join();
    if (pinned) SetProcessAffinityMask(GetCurrentProcess(), own);
    std::printf("   -> %zu hívás telített magok mellett: a leghosszabb process() %.2f ms, 10 ms fölött %zu\n", calls, worst, late);
    CHECK(calls == 500 && over == 0 && !zi.failed(), "telített magoknál a hangszál nem áll meg (100 ms fölött %zu)", over);
}
#else
static void testConvolverHelperPriority() {}   // Linuxon és macOS-en a prioritás változatlan
#endif

/**
 * K42: négycsatornás szűrő, ha a fájl és a kimenet mintavétele eltér. Az átalakítás után az áthallás-ágak a régi hosszukkal
 * maradtak, a kernel érvénytelen lett, és a lánc a jelet szűrés nélkül engedte át. Itt a valódi lánc két impulzusválasza
 * (bal, majd jobb bemenet) adja a négy ágat; mindegyiknek a szűrő saját átvitelét kell adnia, közös késleltetéssel.
 */
static void testTrueStereoRates() {
    std::printf("\n[K42] Konvolver: négycsatornás szűrő eltérő mintavételű kimeneten\n");
    struct Tap { size_t at; float v; };
    const Tap taps[4][2] = { { { 100, 0.50f }, { 103, 0.20f } },     // LL
                             { { 140, 0.30f }, { 151, -0.10f } },    // LR (bal bemenet -> jobb kimenet)
                             { { 170, 0.25f }, { 171, 0.10f } },     // RL (jobb bemenet -> bal kimenet)
                             { { 120, 0.40f }, { 131, -0.20f } } };  // RR
    const char* names[4] = { "LL", "LR", "RL", "RR" };
    const double freqs[] = { 50.0, 1000.0, 5000.0, 12000.0, 16000.0 };
    constexpr size_t kBlk = 512;
    const auto spectrum = [](const std::vector<float>& x, double f, double sr) {
        std::complex<double> s = 0.0;
        for (size_t n = 0; n < x.size(); ++n)
            if (x[n] != 0.0f) s += double(x[n]) * std::polar(1.0, -2.0 * kPi * f * double(n) / sr);
        return s;
    };
    for (const uint32_t from : { 44100u, 48000u, 96000u, 192000u }) {
        IrData ir;
        ir.sampleRate = from;
        ir.name = "negy";
        std::vector<float>* branch[4] = { &ir.left, &ir.lr, &ir.rl, &ir.right };
        for (int b = 0; b < 4; ++b) {
            branch[b]->assign(2048, 0.0f);
            for (const Tap& t : taps[b]) (*branch[b])[t.at] = t.v;
        }
        double worst = 0.0;
        std::string bad;
        for (const uint32_t to : { 44100u, 48000u, 88200u, 96000u, 176400u, 192000u, 352800u, 384000u }) {
            // Ugyanez kétcsatornásan: az egyenes ágak bitre azonosak
            const ee::ConvKernel k2 = ee::prepareConvKernel(ir.left, ir.right, from, to, 100, false);
            const ee::ConvKernel k4 = ee::prepareConvKernel(ir.left, ir.right, from, to, 100, false, ir.lr, ir.rl);
            if (!(k4.valid() && k4.isTrueStereo() && k4.rate == to && k4.left == k2.left && k4.right == k2.right))
                bad += " kernel@" + std::to_string(to);

            const auto owner = makeChain();
            AetherChain& c = *owner;
            c.setSampleRate(to);
            c.startWorker();
            ParamData p = transparentParams();
            p.set(kFlagConvolver, true);
            p.convAutogain = 0;
            c.applyParamsRT(p);
            c.submitIr(ir);
            std::vector<float> L(kBlk), R(kBlk);
            const auto block = [&](float inL, float inR) {
                std::fill(L.begin(), L.end(), 0.0f);
                std::fill(R.begin(), R.end(), 0.0f);
                L[0] = inL;
                R[0] = inR;
                c.process(L.data(), R.data(), kBlk);
            };
            for (int i = 0; i < 300 && !(c.convolverActive() && !c.convolverRebuilding()); ++i) {
                c.waitIdle();
                block(0.0f, 0.0f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            for (size_t n = 0; n < to / 5; n += kBlk) block(0.0f, 0.0f);   // az úsztatások vége

            std::vector<float> out[4];
            const size_t len = static_cast<size_t>(2048.0 * to / from) + 4096;
            for (int side = 0; side < 2; ++side) {
                for (size_t n = 0; n < len; n += kBlk) {
                    const float x = n == 0 ? 0.5f : 0.0f;
                    block(side ? 0.0f : x, side ? x : 0.0f);
                    auto& toL = out[side ? 2 : 0];
                    auto& toR = out[side ? 3 : 1];
                    for (float v : L) toL.push_back(2.0f * v);
                    for (float v : R) toR.push_back(2.0f * v);
                }
            }
            c.stopWorker();
            for (const double f : freqs) {
                std::complex<double> common = 0.0;   // az LL ág aránya: csak a közös késleltetés forgatja
                for (int b = 0; b < 4; ++b) {
                    const std::complex<double> h = spectrum(*branch[b], f, from);
                    const std::complex<double> q = spectrum(out[b], f, to) / h;
                    if (b == 0) common = q;
                    const double e = std::max(std::abs(std::abs(q) - 1.0), std::abs(q - common));
                    worst = std::max(worst, e);
                    if (e > 0.005 && bad.find(std::to_string(to) + names[b]) == std::string::npos)
                        bad += " " + std::to_string(to) + names[b];
                }
            }
        }
        CHECK(bad.empty() && worst <= 0.005, "%u Hz-es fájl, 44,1–384 kHz-es kimenet: mind a négy ág helyes (legnagyobb eltérés %.5f)%s%s",
              from, worst, bad.empty() ? "" : "; hibás:", bad.c_str());
    }
    // Automatikus szint és áthallás együtt, átalakítva is: a négy ág egymáshoz mért aránya marad
    {
        std::vector<float> h[4];
        for (int b = 0; b < 4; ++b) {
            h[b].assign(2048, 0.0f);
            for (const Tap& t : taps[b]) h[b][t.at] = t.v;
        }
        const ee::ConvKernel raw = ee::prepareConvKernel(h[0], h[3], 48000, 96000, 100, false, h[1], h[2]);
        const ee::ConvKernel k = ee::prepareConvKernel(h[0], h[3], 48000, 96000, 100, true, h[1], h[2]);
        double worst = 1.0;
        if (raw.valid() && k.valid() && k.isTrueStereo()) {
            const double g = std::abs(spectrum(k.left, 1000.0, 96000) / spectrum(raw.left, 1000.0, 96000));
            worst = 0.0;
            for (const auto& [a, b] : { std::pair{ &k.lr, &raw.lr }, std::pair{ &k.rl, &raw.rl }, std::pair{ &k.right, &raw.right } })
                worst = std::max(worst, std::abs(std::abs(spectrum(*a, 1000.0, 96000) / spectrum(*b, 1000.0, 96000)) / g - 1.0));
        }
        CHECK(worst < 1e-4, "automatikus szint 48 -> 96 kHz: a négy ág aránya marad (eltérés %.1e)", worst);
    }
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "a9") == 0) {   // csak a láncos profil betöltésének átmenete (célzott futtatás)
        testProfileSoftStart();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k42") == 0) {   // csak a négycsatornás szűrő más rátán (célzott futtatás)
        testTrueStereoRates();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k35") == 0) {   // csak a konvolver változó hívásmérete (célzott futtatás)
        testConvolverCallSize();
        testCallSizeCounter();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k32") == 0) {   // csak a konvolver-segédszálak prioritása (Windows; célzott futtatás)
        testConvolverHelperPriority();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "nan") == 0) {   // csak a bemeneti NaN-szűrő tesztje (célzott futtatás)
        testInputSanitize();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "s10") == 0) {   // csak a közös fázissimítás tesztje (célzott futtatás)
        testPhaseSmooth();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "valtas") == 0) {   // csak a szűrőváltás szintjének tesztje (célzott futtatás)
        testConvolverSwitchLevel();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k17") == 0) {   // csak a konvolver rátaváltásának tesztje (célzott futtatás)
        testConvolverRateChange();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k7") == 0) {   // csak a Legjobb fokozat és a Kimeneti fokozat tesztje (célzott futtatás)
        testTierKeepsOutStage();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k18") == 0) {   // csak a lineáris fázisú EQ mély sávjainak tesztje (célzott futtatás)
        testEqLinearPhaseLowBands();
        testEqSpmSideTones();
        testEqHybridTransition();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "k21") == 0) {   // csak a „Végig lineáris” mély sávok tesztje (célzott futtatás)
        testEqAllLinearBass();
        testEqAllLinearSwitch();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    std::printf("========================================================\n");
    std::printf(" Aqulify DSP modulteszt (EasyEffects könyvtárak)\n");
    std::printf("========================================================\n");
    testEqualizer();
    testLimiter();
    testCrossfeed();
    testBass();
    testConvolver();
    testChain();
    testDeclick(480);
    testDeclick(1024);
    testDeclick(256);
    testProfileSoftStart();
    testMagicTouch();
    testMonoBass();
    testSubsonicBeforeBass();
    testConvolverToggle();
    testConvolverSwitchLevel();
    testConvolverRateChange();
    testTrueStereoRates();
    testConvolverHelperPriority();
    testConvolverCallSize();
    testCallSizeCounter();
    testAbCompare();
    testMonoFirResponse();
    testSubsonicFirFormula();
    testMonoFirChain();
    testMonoFirBench();
    testLiveQuality();
    testBestTierDither();
    testTierKeepsOutStage();
    testPlayerLongFilter();
    testEqKernelWorker();
    testAutogain();
    testEqLatency();
    testEqRateRank();
    testEqLinearPhaseLowBands();
    testEqSpmSideTones();
    testEqHybridTransition();
    testEqAllLinearBass();
    testEqAllLinearSwitch();
    testIrLibraryFormat();
    testOutStage();
    testSplitChannelChain();
    testOutputGain();
    testVolumeAboveDspRate();
    testPcmConvert();
    testLoudness();
    testStereoTools();
    testImportTrueStereoAndJ4();
    testPhaseSmooth();
    testInputSanitize();
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
