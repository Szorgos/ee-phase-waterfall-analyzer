/**
 * @file test_sub_align.cpp
 * @brief 2.1 mélynyomó-illesztés (L1) számoló motor tesztjei ismert, számított szobákon.
 */

#include "room/sub_align.hpp"

#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <string>
#include <vector>

#if defined(__linux__) || defined(__APPLE__)
#include <time.h>
#endif

namespace {

using namespace aqulify::room;

int gFail = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[HIBA] %s\n", msg);
        ++gFail;
    }
}

/** Folyamat CPU-ideje másodpercben (falióra helyett). */
double processCpuSec() {
#if defined(__linux__) || defined(__APPLE__)
    struct timespec ts {};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
    }
#endif
    return static_cast<double>(std::clock()) / static_cast<double>(CLOCKS_PER_SEC);
}

/** Determinisztikus álvéletlen (splitmix64). */
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform(double a, double b) {
        return a + (b - a) * (static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0));
    }
};

/** 1/24 oktávos log-frekvenciarács generálása [fLo, fHi] között. */
std::vector<double> makeLogGrid(double fLo, double fHi, int ppo = 24) {
    const int count = static_cast<int>(std::floor(std::log2(fHi / fLo) * ppo + 1e-9)) + 1;
    std::vector<double> f;
    f.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        f.push_back(fLo * std::pow(2.0, static_cast<double>(i) / ppo));
    }
    return f;
}

/** 2. rendű analóg Butterworth felüláteresztő komplex átvitele (f0: −3 dB pont; −6 dB pont kb. 0,786·f0). */
std::complex<double> analogHp2(double f, double f0, double q = 0.70710678118654752) {
    const std::complex<double> s(0.0, f / f0);
    return (s * s) / (s * s + s / q + 1.0);
}

/** 2. rendű analóg Butterworth aluláteresztő komplex átvitele. */
std::complex<double> analogLp2(double f, double f0, double q = 0.70710678118654752) {
    const std::complex<double> s(0.0, f / f0);
    return 1.0 / (s * s + s / q + 1.0);
}

/** 2. rendű Linkwitz–Riley (Q=0,5) felüláteresztő komplex átvitele: pontosan f0-nál −6 dB! */
std::complex<double> analogLr2Hp(double f, double f0) {
    return analogHp2(f, f0, 0.5);
}

/** Szobakioltás / módus szorzó (biquad-szerű analóg csúcs/völgy). */
std::complex<double> roomNotch(double f, double f0, double depthDb, double q) {
    const double A = std::pow(10.0, depthDb / 40.0);
    const std::complex<double> s(0.0, f / f0);
    return (s * s + s * (A / q) + 1.0) / (s * s + s / (A * q) + 1.0);
}

/**
 * Számított 2.1 asztali rendszer (terv 4.3):
 *   - 62 Hz-es, 2. rendű hangfal (L és R együtt: 0 dB a középsávban, −6 dB 62 Hz-en)
 *   - Mélynyomó: 25–150 Hz sáv, +3 dB-lel hangosabb, +4,2 ms-mal később érkezik
 */
struct Synthetic21 {
    std::vector<double> freq;
    std::vector<std::complex<double>> hL, hR, hSub;
};

Synthetic21 makeDesktop21(bool invertSub, bool withCommonNull) {
    Synthetic21 s;
    s.freq = makeLogGrid(15.0, 250.0, 24);
    const size_t n = s.freq.size();
    s.hL.resize(n);
    s.hR.resize(n);
    s.hSub.resize(n);

    const double subGainLin = std::pow(10.0, 3.0 / 20.0);   // +3,0 dB
    const double subDelayS = 4.2e-3;                        // +4,2 ms késés
    const double pol = invertSub ? -1.0 : 1.0;

    for (size_t i = 0; i < n; ++i) {
        const double f = s.freq[i];
        // 62 Hz-es, 2. rendű Butterworth hangfal (f0 = 62 Hz, 12 dB/okt esés); a vágásnál azonos
        // alapfázisú a mélynyomóval, így a két út közti tényleges fáziseltérés pontosan a +4,2 ms késés (+ polaritás).
        std::complex<double> sat(std::abs(analogHp2(f, 62.0)), 0.0);
        // Mélynyomó: 30–140 Hz-en sík +3,0 dB (16 Hz HPF + 160 Hz LPF), +4,2 ms késés
        const double subMag = subGainLin * std::abs(analogHp2(f, 16.0) * analogLp2(f, 160.0));
        std::complex<double> sub = pol * subMag * std::polar(1.0, -2.0 * M_PI * f * subDelayS);
        if (withCommonNull) {
            // Közös szobakioltás 50 Hz-en (−18 dB, Q=12 -> ~4,3 effektív Q-jú keskeny szobakioltás) mindkét mérésben
            const std::complex<double> dip = roomNotch(f, 50.0, -18.0, 12.0);
            sat *= dip;
            sub *= dip;
        }
        s.hL[i] = 0.5 * sat;
        s.hR[i] = 0.5 * sat;
        s.hSub[i] = sub;
    }
    return s;
}

// ----------------------------------------------------------------------------
// 1. Teszt: hangfal alsó határa (−6 dB + meredekség + módus-szűrés)
// ----------------------------------------------------------------------------
void testSpeakerCutoff() {
    const auto freq = makeLogGrid(15.0, 4000.0, 24);
    std::vector<double> lDb(freq.size()), rDb(freq.size());
    // 2. rendű Butterworth zárt hangfal (Q=0,7071): f0 = 62 / 0,78615 -> −6 dB pont pontosan 62,0 Hz
    for (size_t i = 0; i < freq.size(); ++i) {
        const double mag = std::abs(analogHp2(freq[i], 62.0 / 0.78615));
        const double db = 20.0 * std::log10(std::max(1e-12, mag));
        lDb[i] = db;
        rDb[i] = db;
    }
    const auto res = estimateSpeakerLowCutoff(freq, lDb, rDb);
    std::printf("[T1] Hangfal also hatar: %.2f Hz, meredekseg: %.2f dB/okt, steep=%d\n",
                res.lowCutoffHz, res.slopeDbPerOct, res.steepRolloff ? 1 : 0);
    check(res.ok, "T1: estimateSpeakerLowCutoff ok");
    check(std::fabs(res.lowCutoffHz - 62.0) <= 2.5, "T1: 62 Hz-es hangfal also hatara ±2,5 Hz-en belul");
    check(res.steepRolloff, "T1: 2. rendu hangfal meredek esese felismerve (>= 12 dB/okt)");

    // Módus-teszt: 70 Hz-es doboz alatt 36 Hz-en egy erős (+12 dB, Q=8) szobamódus ne vigye le 36 Hz-re a határt
    std::vector<double> modeDb(freq.size());
    for (size_t i = 0; i < freq.size(); ++i) {
        const auto h = analogHp2(freq[i], 70.0 / 0.78615) * roomNotch(freq[i], 36.0, +12.0, 8.0);
        modeDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(h)));
    }
    const auto resMode = estimateSpeakerLowCutoff(freq, modeDb, modeDb);
    std::printf("[T1b] Modus-szures (70 Hz doboz + 36 Hz modus): %.2f Hz\n", resMode.lowCutoffHz);
    check(resMode.ok, "T1b: modus-teszt ok");
    check(resMode.lowCutoffHz >= 65.0 && resMode.lowCutoffHz <= 75.0,
          "T1b: 36 Hz-es modus nem teveszti meg a 70 Hz-es also hatart");
}

// ----------------------------------------------------------------------------
// 2. Teszt: evaluateSumB egyezése a motor MultiOutputEngine::computeWayResponse-szal
// ----------------------------------------------------------------------------
void testMatchesMotorCrossover() {
    const auto freq = makeLogGrid(20.0, 250.0, 24);
    const size_t n = freq.size();
    std::vector<std::complex<double>> hL(n, { 0.5, 0.0 }), hR(n, { 0.5, 0.0 }), hSub(n, { 1.0, 0.0 });
    const double sr = 48000.0;

    for (int slope : { 12, 24, 48 }) {
        const double fc = 65.0;
        const double gainDb = -3.0;
        // Pontos egész mintás késleltetés (4,0 ms = 192 minta 48 kHz-en), hogy kerekítés se okozzon eltérést
        const double satDelayMs = 4.0;
        const double subDelayMs = 0.0;
        const bool inv = true;

        const auto sumRef = evaluateSumB(freq, hL, hR, hSub, sr, fc, slope, gainDb, satDelayMs, subDelayMs, inv);

        ee_analyzer::multiout::MultiConfig mc{};
        mc.enabled = true;
        mc.mode = ee_analyzer::multiout::Mode::Crossover;
        mc.numOutputs = 2;
        mc.numCrossovers = 1;
        mc.crossoverHz[0] = static_cast<float>(fc);
        mc.slopeDbPerOct = slope;
        // 0. kimenet: mélynyomó (band = 0), 1. kimenet: hangfalak (band = 1)
        mc.outputs[0].enabled = true;
        mc.outputs[0].band = 0;
        mc.outputs[0].gainDb = static_cast<float>(gainDb);
        mc.outputs[0].delayMs = static_cast<float>(subDelayMs);
        mc.outputs[0].invert = inv;
        mc.outputs[1].enabled = true;
        mc.outputs[1].band = 1;
        mc.outputs[1].gainDb = 0.0f;
        mc.outputs[1].delayMs = static_cast<float>(satDelayMs);
        mc.outputs[1].invert = false;

        const auto motorSum = ee_analyzer::multiout::MultiOutputEngine::computeSumResponse(mc, sr, freq);
        double maxErr = 0.0;
        for (size_t i = 0; i < n; ++i) {
            maxErr = std::max(maxErr, std::abs(sumRef[i] - motorSum[i]));
        }
        std::printf("[T2] Motor LinkwitzRiley egyezes (slope=%d): maxErr=%.2e\n", slope, maxErr);
        check(maxErr < 1e-6, "T2: evaluateSumB egyezik a motor computeSumResponse-szal");
    }
}

// ----------------------------------------------------------------------------
// 3. Teszt: B) út – 62 Hz-es hangfal + 4,2 ms késő, +3 dB-es szub (rendes & fordított)
// ----------------------------------------------------------------------------
void testActiveDesktop21() {
    for (bool invertSub : { false, true }) {
        const auto sys = makeDesktop21(invertSub, false);
        SubAlignConfig cfg;
        cfg.sampleRate = 48000.0;
        cfg.maxCrossoverHz = 70.0;
        cfg.speakerLowCutoffHz = 62.0;

        const double t0 = processCpuSec();
        const auto res = alignSubActive(sys.freq, sys.hL, sys.hR, sys.hSub, cfg);
        const double cpuMs = (processCpuSec() - t0) * 1000.0;

        check(res.ok, "T3: alignSubActive ok");
        check(!res.noBetterFound, "T3: talalt jobb beallitast");
        check(res.proposals.size() >= 2 && res.proposals.size() <= 3, "T3: 2-3 javaslat keszult");
        check(cpuMs < 1000.0, "T3: CPU-ido < 1000 ms");

        if (!res.proposals.empty()) {
            for (const auto& pr : res.proposals) {
                std::printf("  [T3 inv=%d] id=%s fc=%.1f slope=%d gain=%.2f satD=%.2f subD=%.2f inv=%d rms=%.2f cost=%.2f\n",
                            invertSub ? 1 : 0, pr.id.c_str(), pr.crossoverHz, pr.slopeDbPerOct, pr.subGainDb,
                            pr.satDelayMs, pr.subDelayMs, pr.subInvert ? 1 : 0, pr.rmsDb, pr.cost);
            }
            const auto& best = res.proposals[0];
            std::printf("[T3 inv=%d] best: fc=%.1f Hz, slope=%d, gain=%.2f dB, satDelay=%.2f ms, subDelay=%.2f ms, "
                        "invert=%d, rms=%.2f dB (base=%.2f dB), cpu=%.1f ms\n",
                        invertSub ? 1 : 0, best.crossoverHz, best.slopeDbPerOct, best.subGainDb,
                        best.satDelayMs, best.subDelayMs, best.subInvert ? 1 : 0,
                        best.rmsDb, res.baselineRmsDb, cpuMs);
            check(best.crossoverHz >= 60.0 && best.crossoverHz <= 70.0, "T3: vagas 60-70 Hz kozott");
            check(std::fabs(best.satDelayMs - 4.2) <= 0.3 && best.subDelayMs < 1e-6,
                  "T3: kesleltetes 4,2 ± 0,3 ms");
            check(std::fabs(best.subGainDb - (-3.0)) <= 0.5, "T3: szint -3,0 ± 0,5 dB");
            check(best.subInvert == invertSub, "T3: polaritas helyes");
            check(best.rmsDb < res.baselineRmsDb, "T3: RMS javult a kiindulashoz kepest");
        }
    }
}

// ----------------------------------------------------------------------------
// 4. Teszt: közös szobakioltás – a kereső nem próbálja betömni
// ----------------------------------------------------------------------------
void testRoomNullProtection() {
    const auto sys = makeDesktop21(false, true);
    SubAlignConfig cfg;
    cfg.sampleRate = 48000.0;
    cfg.maxCrossoverHz = 70.0;
    cfg.speakerLowCutoffHz = 62.0;

    const auto res = alignSubActive(sys.freq, sys.hL, sys.hR, sys.hSub, cfg);
    check(res.ok && !res.proposals.empty(), "T4: szobakioltasos futas ok");
    if (!res.proposals.empty()) {
        const auto& best = res.proposals[0];
        std::printf("[T4 kioltas] best: fc=%.1f Hz, slope=%d, gain=%.2f dB, satDelay=%.2f ms, invert=%d, rms=%.2f dB\n",
                    best.crossoverHz, best.slopeDbPerOct, best.subGainDb, best.satDelayMs,
                    best.subInvert ? 1 : 0, best.rmsDb);
        check(best.crossoverHz >= 60.0 && best.crossoverHz <= 70.0, "T4: vagas 60-70 Hz");
        check(std::fabs(best.satDelayMs - 4.2) <= 0.3, "T4: kesleltetes stabil a kioltas mellett is (4,2 ± 0,3 ms)");
        check(best.subGainDb <= -1.0 && best.subGainDb >= -3.6,
              "T4: nem emel bele a szobakioltasba (csillapit, -3,6 .. -1,0 dB)");
        check(!best.subInvert, "T4: polaritas helyes kioltas mellett is");
    }
}

// ----------------------------------------------------------------------------
// 5. Teszt: felső korlát (50, 70, 120 Hz) és +6 dB emelési plafon
// ----------------------------------------------------------------------------
void testUpperLimits() {
    const auto sys = makeDesktop21(false, false);
    std::vector<double> satDb(sys.freq.size()), subDb(sys.freq.size());
    for (size_t i = 0; i < sys.freq.size(); ++i) {
        satDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sys.hL[i] + sys.hR[i])));
        subDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sys.hSub[i])));
    }

    for (double capHz : { 50.0, 70.0, 120.0 }) {
        SubAlignConfig cfg;
        cfg.sampleRate = 48000.0;
        cfg.maxCrossoverHz = capHz;
        cfg.speakerLowCutoffHz = 62.0;

        const auto resB = alignSubActive(sys.freq, sys.hL, sys.hR, sys.hSub, cfg);
        check(resB.ok, "T5 B: ok");
        check(resB.cutoffAboveLimit == (62.0 > capHz), "T5 B: cutoffAboveLimit jelzes helyes");
        for (const auto& p : resB.proposals) {
            check(p.crossoverHz <= capHz + 1e-9, "T5 B: fc <= maxCrossoverHz");
            check(p.subGainDb <= 6.0 + 1e-9, "T5 B: subGainDb <= +6 dB");
        }

        const auto resA = alignSubManual(sys.freq, satDb, subDb, cfg);
        check(resA.ok, "T5 A: ok");
        check(resA.cutoffAboveLimit == (62.0 > capHz), "T5 A: cutoffAboveLimit jelzes helyes");
        for (const auto& p : resA.proposals) {
            check(p.crossoverHz <= capHz + 1e-9, "T5 A: fc <= maxCrossoverHz");
            check(p.subGainDeltaDb <= 6.0 + 1e-9, "T5 A: subGainDeltaDb <= +6 dB");
        }
        std::printf("[T5 cap=%.0f Hz] B javaslatok=%zu (maxFc=%.1f), A javaslatok=%zu (maxFc=%.1f)\n",
                    capHz,
                    resB.proposals.size(), resB.proposals.empty() ? 0.0 : resB.proposals[0].crossoverHz,
                    resA.proposals.size(), resA.proposals.empty() ? 0.0 : resA.proposals[0].crossoverHz);
    }

    // +6 dB plafon teszt: nagyon halk (-15 dB) szubnál sem emel +6 dB fölé
    std::vector<std::complex<double>> quietSub(sys.freq.size());
    for (size_t i = 0; i < sys.freq.size(); ++i) quietSub[i] = sys.hSub[i] * std::pow(10.0, -18.0 / 20.0);
    SubAlignConfig cfgBoost;
    cfgBoost.maxCrossoverHz = 70.0;
    cfgBoost.speakerLowCutoffHz = 62.0;
    cfgBoost.maxBoostDb = 12.0;   // a hívó 12-t kérne, a motor belsőleg 6 dB-re korlátozza
    const auto resBoost = alignSubActive(sys.freq, sys.hL, sys.hR, quietSub, cfgBoost);
    check(resBoost.ok, "T5 boost cap: ok");
    for (const auto& p : resBoost.proposals) {
        check(p.subGainDb <= 6.0 + 1e-9, "T5 boost cap: sosem lepi at a +6 dB-t");
    }
}

// ----------------------------------------------------------------------------
// 6. Teszt: némítás-ellenőrzés (14 dB hiba, 16 dB rendben, ottfelejtett szub, zaj)
// ----------------------------------------------------------------------------
void testIsolationCheck() {
    const auto freq = makeLogGrid(20.0, 4000.0, 24);
    const size_t n = freq.size();

    auto makeMains = [&](bool withForgotSub) {
        std::vector<double> db(n);
        for (size_t i = 0; i < n; ++i) {
            const double sat = std::abs(analogLr2Hp(freq[i], 65.0));
            const double sub = withForgotSub ? (1.2 * std::abs(analogHp2(freq[i], 24.0) * analogLp2(freq[i], 100.0))) : 0.0;
            db[i] = 20.0 * std::log10(std::max(1e-12, std::sqrt(sat * sat + sub * sub)));
        }
        return db;
    };

    auto makeSub = [&](double midLeakDropDb) {
        std::vector<double> db(n);
        const double leakLin = std::pow(10.0, -midLeakDropDb / 20.0);
        for (size_t i = 0; i < n; ++i) {
            const double sub = 1.2 * std::abs(analogHp2(freq[i], 24.0) * analogLp2(freq[i], 100.0));
            const double leak = leakLin * std::abs(analogLr2Hp(freq[i], 65.0));
            db[i] = 20.0 * std::log10(std::max(1e-12, std::sqrt(sub * sub + leak * leak)));
        }
        return db;
    };

    const auto mainsClean = makeMains(false);
    const auto mainsForgotSub = makeMains(true);

    // 14 dB esés -> MainsStillPlaying
    const auto r14 = checkIsolation(freq, mainsClean, 25.0, makeSub(14.0), 25.0);
    std::printf("[T6 14dB] status=%s midDrop=%.2f dB\n", isolationStatusName(r14.status), r14.midDropDb);
    check(!r14.ok && r14.status == IsolationStatus::MainsStillPlaying, "T6: 14 dB-nel MainsStillPlaying hiba");

    // 16 dB esés -> Ok
    const auto r16 = checkIsolation(freq, mainsClean, 25.0, makeSub(16.0), 25.0);
    std::printf("[T6 16dB] status=%s midDrop=%.2f dB deepDiff=%.2f dB\n",
                isolationStatusName(r16.status), r16.midDropDb, r16.deepBassDiffDb);
    check(r16.ok && r16.status == IsolationStatus::Ok, "T6: 16 dB-nel Ok");

    // Ottfelejtett mélynyomó -> SubStillPlaying
    const auto rForgot = checkIsolation(freq, mainsForgotSub, 25.0, makeSub(25.0), 25.0);
    std::printf("[T6 forgotSub] status=%s midDrop=%.2f dB deepDiff=%.2f dB\n",
                isolationStatusName(rForgot.status), rForgot.midDropDb, rForgot.deepBassDiffDb);
    check(!rForgot.ok && rForgot.status == IsolationStatus::SubStillPlaying,
          "T6: ottfelejtett melynyomo felismerve (SubStillPlaying)");

    // Túl zajos -> TooNoisy
    const auto rNoisy = checkIsolation(freq, mainsClean, 10.0, makeSub(25.0), 25.0);
    check(!rNoisy.ok && rNoisy.status == IsolationStatus::TooNoisy, "T6: alacsony SNR-nel TooNoisy");
}

// ----------------------------------------------------------------------------
// 7. Teszt: A) út – 200 véletlen fázis a sávon belül + 0°/180° polaritás-döntés
// ----------------------------------------------------------------------------
void testManualBandAndPolarity() {
    const auto sys = makeDesktop21(false, false);
    const size_t n = sys.freq.size();
    std::vector<double> satDb(n), subDb(n);
    for (size_t i = 0; i < n; ++i) {
        satDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sys.hL[i] + sys.hR[i])));
        subDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sys.hSub[i])));
    }

    SubAlignConfig cfg;
    cfg.maxCrossoverHz = 70.0;
    cfg.speakerLowCutoffHz = 62.0;

    const double t0 = processCpuSec();
    const auto resA = alignSubManual(sys.freq, satDb, subDb, cfg);
    const double cpuMs = (processCpuSec() - t0) * 1000.0;

    check(resA.ok && !resA.proposals.empty(), "T7: alignSubManual ok");
    std::printf("[T7 A-ut] javaslatok=%zu, best fc=%.1f Hz, dGain=%.2f dB, rms=%.2f dB (base=%.2f dB), cpu=%.1f ms\n",
                resA.proposals.size(),
                resA.proposals.empty() ? 0.0 : resA.proposals[0].crossoverHz,
                resA.proposals.empty() ? 0.0 : resA.proposals[0].subGainDeltaDb,
                resA.proposals.empty() ? 0.0 : resA.proposals[0].rmsDb,
                resA.baselineRmsDb, cpuMs);

    if (!resA.proposals.empty()) {
        const auto& prop = resA.proposals[0];
        sub_align_detail::SmoothMatrix sm6;
        sm6.build(sys.freq, 6.0);

        // Előszámítjuk a javaslat A és B amplitúdóit
        std::vector<double> ampA(n), ampB(n);
        const double gLin = std::pow(10.0, prop.subGainDeltaDb / 20.0);
        for (size_t i = 0; i < n; ++i) {
            ampA[i] = std::pow(10.0, satDb[i] / 20.0);
            const double num = sub_align_detail::butterworthLpMag(sys.freq[i], prop.crossoverHz, 12);
            const double den = std::max(1e-6, sub_align_detail::butterworthLpMag(sys.freq[i], resA.estimatedSubCutoffHz, 12));
            const double r = std::min(4.0, num / den);
            ampB[i] = gLin * std::pow(10.0, subDb[i] / 20.0) * r;
        }

        Rng rng(20261225u);
        int outOfBandRaw = 0;
        int outOfBandSmooth = 0;
        std::vector<double> powVec(n), smDb(n);

        for (int trial = 0; trial < 200; ++trial) {
            // Véletlen késleltetés + véletlen kezdőfázis + pontonkénti zajos fázis
            const double delayS = rng.uniform(-0.025, 0.025);
            const double phi0 = rng.uniform(0.0, 2.0 * M_PI);
            for (size_t i = 0; i < n; ++i) {
                const double phi = phi0 - 2.0 * M_PI * sys.freq[i] * delayS + rng.uniform(-0.5, 0.5);
                const std::complex<double> sum = ampA[i] + ampB[i] * std::polar(1.0, phi);
                const double pwr = std::norm(sum);
                powVec[i] = pwr;
                const double rawDb = 10.0 * std::log10(std::max(1e-24, pwr));
                if (rawDb < prop.bandWorstRawDb[i] - 1e-4 || rawDb > prop.bandBestRawDb[i] + 1e-4) {
                    ++outOfBandRaw;
                }
            }
            sm6.applyPowerToDb(powVec, smDb);
            for (size_t i = 0; i < n; ++i) {
                if (smDb[i] < prop.bandWorstDb[i] - 1e-4 || smDb[i] > prop.bandBestDb[i] + 1e-4) {
                    ++outOfBandSmooth;
                }
            }
        }
        std::printf("[T7 200 fazis] outOfBandRaw=%d, outOfBandSmooth=%d\n", outOfBandRaw, outOfBandSmooth);
        check(outOfBandRaw == 0, "T7: 200 veletlen fazis mindig a nyers savon belul");
        check(outOfBandSmooth == 0, "T7: 200 veletlen fazis mindig a simitott savon belul");
    }

    // Polaritás-döntés két együtt mért görbéből (0°-nál azonos fázisúak a vágásnál, 180°-nál ellentétesek)
    const double fc = 65.0;
    std::vector<double> g0(n), g180(n), gUncertain0(n), gUncertain180(n);
    for (size_t i = 0; i < n; ++i) {
        const double f = sys.freq[i];
        const std::complex<double> sat(std::abs(analogHp2(f, 62.0 / 0.78615)), 0.0);
        const std::complex<double> subInPhase = std::abs(analogLp2(f, 65.0)) * std::polar(1.0, -2.0 * M_PI * f * 0.0005);
        g0[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sat + subInPhase)));
        g180[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sat - subInPhase)));
        // Bizonytalan: közel 90°-os fáziseltérésnél 0° és 180° majdnem egyforma
        gUncertain0[i] = g0[i];
        gUncertain180[i] = g0[i] - 0.4;
    }

    const auto p0 = decidePolarityFromTogether(sys.freq, g0, g180, fc);
    const auto p180 = decidePolarityFromTogether(sys.freq, g180, g0, fc);
    const auto pInd = decidePolarityFromTogether(sys.freq, gUncertain0, gUncertain180, fc);
    std::printf("[T7 polaritas] p0=%d (diff=%.2f dB), p180=%d (diff=%.2f dB), pInd=%d (diff=%.2f dB)\n",
                static_cast<int>(p0.decision), p0.diffDb,
                static_cast<int>(p180.decision), p180.diffDb,
                static_cast<int>(pInd.decision), pInd.diffDb);
    check(p0.ok && p0.decision == PolarityDecision::Deg0, "T7: 0 fok helyesen felismerve");
    check(p180.ok && p180.decision == PolarityDecision::Deg180, "T7: 180 fok helyesen felismerve");
    check(pInd.ok && pInd.decision == PolarityDecision::Indeterminate, "T7: bizonytalan eset -> Indeterminate");
}

// ----------------------------------------------------------------------------
// 8. Teszt: 50 véletlen rendszer (soha nem rosszabb a kiindulásnál > 0,1 dB-lel)
// ----------------------------------------------------------------------------
void test50RandomSystems() {
    const auto freq = makeLogGrid(15.0, 250.0, 24);
    const size_t n = freq.size();
    Rng rng(20261226u);

    int worseB = 0, worseA = 0;
    int noBetterB = 0, noBetterA = 0;
    double maxCpuBMs = 0.0;

    for (int idx = 0; idx < 50; ++idx) {
        const double satFc = rng.uniform(42.0, 95.0);
        const double subLo = rng.uniform(20.0, 35.0);
        const double subHi = rng.uniform(80.0, 180.0);
        const double subGainDb = rng.uniform(-9.0, 9.0);
        const double subGainLin = std::pow(10.0, subGainDb / 20.0);
        const double delayS = rng.uniform(-0.015, 0.015);
        const double pol = (rng.next() & 1u) ? -1.0 : 1.0;
        const double modeF = rng.uniform(35.0, 110.0);
        const double modeDb = rng.uniform(-14.0, 8.0);
        const double maxFc = rng.uniform(50.0, 100.0);

        std::vector<std::complex<double>> hL(n), hR(n), hSub(n);
        std::vector<double> satDb(n), subDb(n);
        for (size_t i = 0; i < n; ++i) {
            const double f = freq[i];
            const auto room = roomNotch(f, modeF, modeDb, 4.0);
            const auto sat = analogLr2Hp(f, satFc) * room;
            const auto sub = pol * subGainLin * analogHp2(f, subLo) * analogLp2(f, subHi) *
                             std::polar(1.0, -2.0 * M_PI * f * delayS) * room;
            hL[i] = 0.5 * sat;
            hR[i] = 0.5 * sat;
            hSub[i] = sub;
            satDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sat)));
            subDb[i] = 20.0 * std::log10(std::max(1e-12, std::abs(sub)));
        }

        SubAlignConfig cfg;
        cfg.sampleRate = 48000.0;
        cfg.maxCrossoverHz = maxFc;
        cfg.speakerLowCutoffHz = satFc;

        const double t0 = processCpuSec();
        const auto resB = alignSubActive(freq, hL, hR, hSub, cfg);
        const double cpuBMs = (processCpuSec() - t0) * 1000.0;
        maxCpuBMs = std::max(maxCpuBMs, cpuBMs);

        check(resB.ok, "T8 B: ok");
        if (resB.noBetterFound) {
            ++noBetterB;
        } else {
            for (const auto& p : resB.proposals) {
                if (p.rmsDb > resB.baselineRmsDb + 0.1 + 1e-9) ++worseB;
                check(p.crossoverHz <= maxFc + 1e-9, "T8 B: fc <= maxFc");
                check(p.subGainDb <= 6.0 + 1e-9, "T8 B: gain <= +6 dB");
            }
        }

        const auto resA = alignSubManual(freq, satDb, subDb, cfg);
        check(resA.ok, "T8 A: ok");
        if (resA.noBetterFound) {
            ++noBetterA;
        } else {
            for (const auto& p : resA.proposals) {
                if (p.rmsDb > p.baselineRmsDb - kSubAlignMinImproveDb + 1e-9) ++worseA;
                check(p.crossoverHz <= maxFc + 1e-9, "T8 A: fc <= maxFc");
                check(p.subGainDeltaDb <= 6.0 + 1e-9, "T8 A: dGain <= +6 dB");
            }
        }
    }

    // Kifejezetten olyan eset, ahol a kiindulás tökéletesen sík, a szub viszont nagyon halk és túl alacsony a korlát:
    // nem tud jobbat adni -> noBetterFound == true
    std::vector<std::complex<double>> flatL(n, { 0.5, 0.0 }), flatR(n, { 0.5, 0.0 }), tinySub(n, { 1e-4, 0.0 });
    SubAlignConfig cfgFlat;
    cfgFlat.maxCrossoverHz = 70.0;
    cfgFlat.speakerLowCutoffHz = 20.0;
    const auto resFlat = alignSubActive(freq, flatL, flatR, tinySub, cfgFlat);
    check(resFlat.ok && resFlat.noBetterFound && resFlat.proposals.empty(),
          "T8 noBetter: tokeletes sik kiindulasnal noBetterFound == true");

    // A) út 0,3 dB-es javulási küszöb teszt: már eleve jól illesztett (65 Hz, 0 dB) szubnál noBetterFound == true
    std::vector<double> goodSatDb(n), goodSubDb(n);
    for (size_t i = 0; i < n; ++i) {
        const double f = freq[i];
        const double sat = std::abs(analogHp2(f, 65.0));
        const double sub = std::abs(analogLp2(f, 65.0));
        goodSatDb[i] = 20.0 * std::log10(std::max(1e-12, sat));
        goodSubDb[i] = 20.0 * std::log10(std::max(1e-12, sub));
    }
    SubAlignConfig cfgGood;
    cfgGood.maxCrossoverHz = 70.0;
    cfgGood.speakerLowCutoffHz = 65.0;
    cfgGood.subCurrentCutoffHz = 65.0;
    const auto resGoodA = alignSubManual(freq, goodSatDb, goodSubDb, cfgGood);
    check(resGoodA.ok && resGoodA.noBetterFound && resGoodA.proposals.empty(),
          "T8 A noBetter: mar jol illesztett rendszernel (< 0,3 dB javulas) noBetterFound == true");

    std::printf("[T8 50 veletlen] worseB=%d (noBetterB=%d, maxCpuB=%.1f ms), worseA=%d (noBetterA=%d)\n",
                worseB, noBetterB, maxCpuBMs, worseA, noBetterA);
    check(worseB == 0, "T8 B: egyik veletlen rendszernel sem rosszabb > 0,1 dB-lel");
    check(worseA == 0, "T8 A: egyik veletlen rendszernel sem rosszabb > 0,1 dB-lel");
    check(maxCpuBMs < 1000.0, "T8 B: minden veletlen rendszer < 1000 ms CPU-ido");
}

// ----------------------------------------------------------------------------
// 9. Teszt: hibás bemenetek (üres, eltérő hossz, NaN, túl kevés pont, rossz rács)
// ----------------------------------------------------------------------------
void testInvalidInputs() {
    const double nanV = std::numeric_limits<double>::quiet_NaN();
    const double infV = std::numeric_limits<double>::infinity();
    const auto goodF = makeLogGrid(20.0, 250.0, 24);
    const std::vector<double> goodDb(goodF.size(), 0.0);
    const std::vector<std::complex<double>> goodC(goodF.size(), { 1.0, 0.0 });

    // Üres
    check(!estimateSpeakerLowCutoff({}, {}, {}).ok, "T9: cutoff ures -> hiba");
    check(!checkIsolation({}, {}, 20.0, {}, 20.0).ok, "T9: isolation ures -> hiba");
    check(!decidePolarityFromTogether({}, {}, {}, 65.0).ok, "T9: polarity ures -> hiba");
    check(!alignSubActive({}, {}, {}, {}).ok, "T9: active ures -> hiba");
    check(!alignSubManual({}, {}, {}).ok, "T9: manual ures -> hiba");

    // Eltérő hossz
    std::vector<double> shortDb(goodF.size() - 1, 0.0);
    std::vector<std::complex<double>> shortC(goodF.size() - 1, { 1.0, 0.0 });
    check(estimateSpeakerLowCutoff(goodF, goodDb, shortDb).error == "SIZE_MISMATCH", "T9: cutoff SIZE_MISMATCH");
    check(alignSubActive(goodF, goodC, goodC, shortC).error == "SIZE_MISMATCH", "T9: active SIZE_MISMATCH");
    check(alignSubManual(goodF, goodDb, shortDb).error == "SIZE_MISMATCH", "T9: manual SIZE_MISMATCH");
    check(decidePolarityFromTogether(goodF, goodDb, shortDb, 65.0).error == "SIZE_MISMATCH",
          "T9: polarity SIZE_MISMATCH");

    // NaN / Inf
    auto nanDb = goodDb;
    nanDb[5] = nanV;
    auto nanC = goodC;
    nanC[3] = { infV, 0.0 };
    check(estimateSpeakerLowCutoff(goodF, nanDb, goodDb).error == "NON_FINITE", "T9: cutoff NON_FINITE");
    check(alignSubActive(goodF, nanC, goodC, goodC).error == "NON_FINITE", "T9: active NON_FINITE");
    check(alignSubManual(goodF, nanDb, goodDb).error == "NON_FINITE", "T9: manual NON_FINITE");
    check(checkIsolation(goodF, nanDb, 20.0, goodDb, 20.0).status == IsolationStatus::BadInput,
          "T9: isolation NaN -> BadInput");
    check(decidePolarityFromTogether(goodF, nanDb, goodDb, 65.0).error == "NON_FINITE", "T9: polarity NON_FINITE");

    // Túl kevés pont (3 pont)
    std::vector<double> f3 = { 30.0, 60.0, 120.0 };
    std::vector<double> d3 = { 0.0, 0.0, 0.0 };
    std::vector<std::complex<double>> c3(3, { 1.0, 0.0 });
    check(estimateSpeakerLowCutoff(f3, d3, d3).error == "TOO_FEW_POINTS", "T9: cutoff TOO_FEW_POINTS");
    check(alignSubActive(f3, c3, c3, c3).error == "TOO_FEW_POINTS", "T9: active TOO_FEW_POINTS");
    check(alignSubManual(f3, d3, d3).error == "TOO_FEW_POINTS", "T9: manual TOO_FEW_POINTS");

    // Nem növekvő frekvenciarács
    auto badGrid = goodF;
    badGrid[10] = badGrid[9];
    check(alignSubActive(badGrid, goodC, goodC, goodC).error == "BAD_FREQ_GRID", "T9: active BAD_FREQ_GRID");

    // Hibás konfiguráció
    SubAlignConfig badCfg;
    badCfg.sampleRate = 0.0;
    check(alignSubActive(goodF, goodC, goodC, goodC, badCfg).error == "BAD_PARAMS", "T9: active BAD_PARAMS sr=0");
    SubAlignConfig badCfg2;
    badCfg2.minGainDb = 8.0;   // nagyobb, mint a +6 dB plafon
    check(alignSubManual(goodF, goodDb, goodDb, badCfg2).error == "BAD_PARAMS", "T9: manual BAD_PARAMS gain");

    std::printf("[T9 hibas bemenetek] kesz\n");
}

// ----------------------------------------------------------------------------
// 10. Teszt: a mélynyomó meredekség-kapcsolója (A út). A Butterworth felül- és aluláteresztő azonos renddel és
//     vágással teljesítményben pontosan sík, ezért a jó válasz előre ismert.
// ----------------------------------------------------------------------------
void testSubSlopes() {
    const auto freq = makeLogGrid(20.0, 250.0, 24);
    for (int slope : { 12, 24, 48 }) {
        const double e = slope / 3.0;
        std::vector<double> sat, sub;
        for (double f : freq) {
            const double r = std::pow(f / 62.0, e);
            sat.push_back(10.0 * std::log10(r / (1.0 + r)));
            sub.push_back(-10.0 * std::log10(1.0 + std::pow(f / 150.0, 4.0)) + 3.0);   // most 150 Hz, 12 dB/okt, 3 dB-lel hangosabb
        }
        SubAlignConfig cfg;
        cfg.maxCrossoverHz = 80.0;
        cfg.speakerLowCutoffHz = 62.0;
        cfg.subCurrentCutoffHz = 150.0;
        cfg.subSlopesDbPerOct = { 12, 24, 48 };
        const auto res = alignSubManual(freq, sat, sub, cfg);
        check(res.ok && !res.proposals.empty(), "T10: ok");
        if (res.proposals.empty()) continue;
        const auto& p = res.proposals[0];
        std::printf("[T10 %d dB/okt] javaslat: %d dB/okt, %.1f Hz, %.1f dB, hiba %.2f dB (kiindulas %.2f)\n", slope,
                    p.subSlopeDbPerOct, p.crossoverHz, p.subGainDeltaDb, p.rmsDb, p.baselineRmsDb);
        check(p.subSlopeDbPerOct == slope, "T10: a rendszerhez illo meredekseget javasolja");
        check(std::fabs(p.crossoverHz - 62.0) <= 3.0, "T10: vagas 62 +- 3 Hz");
        check(std::fabs(p.subGainDeltaDb + 3.0) <= 0.6, "T10: szint -3 +- 0,6 dB");
        check(p.rmsDb < 0.3, "T10: hiba < 0,3 dB");
        cfg.subSlopesDbPerOct = { 12 };
        for (const auto& q : alignSubManual(freq, sat, sub, cfg).proposals)
            check(q.subSlopeDbPerOct == 12, "T10: csak a megadott meredekseget javasolja");
        cfg.subSlopesDbPerOct = { 18 };
        check(alignSubManual(freq, sat, sub, cfg).error == "BAD_PARAMS", "T10: 18 dB/okt -> BAD_PARAMS");
        cfg.subSlopesDbPerOct.clear();
        check(alignSubManual(freq, sat, sub, cfg).error == "BAD_PARAMS", "T10: ures lista -> BAD_PARAMS");
    }
}

} // namespace

int main() {
    testSpeakerCutoff();
    testMatchesMotorCrossover();
    testActiveDesktop21();
    testRoomNullProtection();
    testUpperLimits();
    testIsolationCheck();
    testManualBandAndPolarity();
    test50RandomSystems();
    testInvalidInputs();
    testSubSlopes();

    if (gFail > 0) {
        std::fprintf(stderr, "OSSZESEN %d hiba!\n", gFail);
        return 1;
    }
    std::printf("MINDEN TESZT SIKERES (test_sub_align)\n");
    return 0;
}
