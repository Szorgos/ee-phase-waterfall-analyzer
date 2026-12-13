/**
 * @file test_rt_load_stats.cpp
 * @brief Egységtesztek a túlterhelés-érzékelés közös mérőszám-szerkezetéhez (include/rt_load_stats.hpp).
 */
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <thread>
#include <vector>

#include "ee_dsp.hpp"
#include "mono_bass.hpp"
#include "rt_load_stats.hpp"
#include "thread_cpu_clock.hpp"

namespace {

using namespace ee_analyzer::load;

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  [HIBA] %s\n", label);
    }
}

bool near(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

/** Determinisztikus, injektálható tesztóra (ns). */
struct FakeClock {
    uint64_t nowNs = 0;
    uint64_t operator()() const noexcept { return nowNs; }
    void advance(uint64_t deltaNs) noexcept { nowNs += deltaNs; }
};

void testCounterDeltaAndOverflow() {
    std::printf("[1] counterDelta: normál növekedés, túlcsordulás, csökkenő érték...\n");
    constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();

    check(counterDelta(0, 0) == 0, "0 -> 0 különbség 0");
    check(counterDelta(100, 100) == 0, "változatlan számláló különbsége 0");
    check(counterDelta(100, 275) == 175, "normál növekedés: 100 -> 275 = 175");
    check(counterDelta(0, kMax) == kMax, "teljes 64 bites növekedés: 0 -> UINT64_MAX");

    // 64 bites túlcsordulás (wrap-around): előjel nélküli kivonás pontos marad
    check(counterDelta(kMax, 0) == 1, "túlcsordulás: UINT64_MAX -> 0 = 1");
    check(counterDelta(kMax - 9, 5) == 15, "túlcsordulás: (UINT64_MAX - 9) -> 5 = 15");
    check(counterDelta(kMax - 1000, 2000) == 3001, "túlcsordulás: (UINT64_MAX - 1000) -> 2000 = 3001");

    // Csökkenő érték (pl. számlálócsere / újraindulás): 0-t ad vissza
    check(counterDelta(500, 10) == 0, "csökkenő érték: 500 -> 10 = 0");
    check(counterDelta(1, 0) == 0, "csökkenő érték: 1 -> 0 = 0");
    check(counterDelta(1'000'000ULL, 0) == 0, "nullázott / lecserélt számláló: 1e6 -> 0 = 0");
    check(counterDelta(uint64_t{1} << 62, 100) == 0, "alsó féltartományból csökkenés: 2^62 -> 100 = 0");
}

void testCumulativeSymptomCounters() {
    std::printf("[2] Halmozott tünetszámlálók (T1–T4): nem nullázódnak, különbségképzés helyes...\n");
    SymptomCounters c;

    // Első pillanatkép: minden 0
    const SymptomSnapshot s0 = c.snapshot();
    check(s0.playerUnderruns == 0 && s0.lagUnderrunFrames == 0 && s0.inputOverrunFrames == 0 &&
          s0.inFrames == 0 && s0.lateAudioPeriods == 0 && s0.helperStops == 0,
          "kezdeti számlálók 0-k");

    // Növelés több lépésben (RT oldali relaxed add)
    c.playerUnderruns.add(2);
    c.bridge.lagUnderrunFrames.add(48);
    c.bridge.lagUnderrunFrames.add(64);
    c.bridge.inputOverrunFrames.add(128);
    c.bridge.inFrames.add(48000);
    c.lateAudioPeriods.add();
    c.helperStops.add(1);

    const SymptomSnapshot s1 = c.snapshot();
    const SymptomSnapshot s1Again = c.snapshot(); // ismételt olvasás nem nulláz
    check(s1.playerUnderruns == 2 && s1Again.playerUnderruns == 2, "T1 olvasás után is megmarad");
    check(s1.lagUnderrunFrames == 112 && s1Again.lagUnderrunFrames == 112, "T2 lag halmozódik és nem nullázódik");
    check(s1.inputOverrunFrames == 128 && s1Again.inputOverrunFrames == 128, "T2 overrun nem nullázódik");
    check(s1.inFrames == 48000 && s1Again.inFrames == 48000, "T2 inFrames nem nullázódik");
    check(s1.lateAudioPeriods == 1 && s1Again.lateAudioPeriods == 1, "T3 nem nullázódik");
    check(s1.helperStops == 1 && s1Again.helperStops == 1, "T4 nem nullázódik");

    // Második szakasz: további növekedés halmozódik
    c.playerUnderruns.add(3);
    c.bridge.lagUnderrunFrames.add(96);
    c.bridge.inFrames.add(48000);
    c.lateAudioPeriods.add(4);

    const SymptomSnapshot s2 = c.snapshot();
    check(s2.playerUnderruns == 5, "T1 halmozott: 2 + 3 = 5");
    check(s2.lagUnderrunFrames == 208, "T2 lag halmozott: 112 + 96 = 208");
    check(s2.inFrames == 96000, "T2 inFrames halmozott: 48000 + 48000 = 96000");
    check(s2.lateAudioPeriods == 5, "T3 halmozott: 1 + 4 = 5");
    check(s2.helperStops == 1, "T4 változatlan: 1");

    const SymptomDelta d12 = diffSymptoms(s1, s2);
    check(d12.playerUnderruns == 3, "T1 delta: 3");
    check(d12.lagUnderrunFrames == 96, "T2 lag delta: 96");
    check(d12.inputOverrunFrames == 0, "T2 overrun delta: 0");
    check(d12.inFrames == 48000, "T2 inFrames delta: 48000");
    check(d12.lateAudioPeriods == 4, "T3 delta: 4");
    check(d12.helperStops == 0, "T4 delta: 0");

    // T2 küszöbellenőrzés (96 keret @ 48 kHz == pontosan 2,0 ms)
    check(near(d12.bridgeLagMs(48000), 2.0), "96 keret 48 kHz-en 2,0 ms");
    check(d12.hasT2(48000), "96 keret @ 48 kHz eléri a 2 ms küszöböt");
    check(!d12.hasT2(96000), "96 keret @ 96 kHz csak 1,0 ms -> nem T2");
    check(!d12.hasT2(0), "0 Hz-es rátán a lag nem válthat ki T2-t");

    // Túlcsordulás és csökkenés diffSymptoms-on keresztül
    SymptomSnapshot wrapPrev;
    wrapPrev.lagUnderrunFrames = std::numeric_limits<uint64_t>::max() - 10;
    wrapPrev.playerUnderruns = 50;
    SymptomSnapshot wrapCurr;
    wrapCurr.lagUnderrunFrames = 20;
    wrapCurr.playerUnderruns = 3; // pl. lecserélt lejátszó-példány
    const SymptomDelta dWrap = diffSymptoms(wrapPrev, wrapCurr);
    check(dWrap.lagUnderrunFrames == 31, "diffSymptoms túlcsordulás: (MAX-10) -> 20 = 31");
    check(dWrap.playerUnderruns == 0, "diffSymptoms csökkenő érték: 50 -> 3 = 0");
}

void testCpuMeterInjectedClock() {
    std::printf("[3] ThreadCpuMeter injektált órával (egy-olvasásos és szakasz-mód)...\n");

    // a) Egy-olvasásos mód prime() nélkül: az első markStep csak az alapot rögzíti
    ThreadCpuMeter<FakeClock> meter(FakeClock{ 500'000'000ULL });
    const uint64_t first = meter.markStep(10'000'000ULL);
    check(first == 0, "prime() nélküli első markStep 0-t ad, nem a szál korábbi 500 ms CPU-idejét");
    const ThreadCpuSnapshot a0 = meter.snapshot();
    check(a0.cpuTimeNs == 0 && a0.audioTimeNs == 0, "első markStep után a számlálók 0-k maradnak");

    // 10 db 100 ms-os hangblokk, blokkonként 35 ms CPU-idő -> hányad 0,35
    for (int i = 0; i < 10; ++i) {
        meter.clock().advance(35'000'000ULL);
        const uint64_t added = meter.markStep(100'000'000ULL);
        check(added == 35'000'000ULL, "minden lépés 35 ms CPU-időt könyvel");
    }
    const ThreadCpuSnapshot a1 = meter.snapshot();
    check(a1.cpuTimeNs == 350'000'000ULL, "halmozott CPU-idő: 350 ms");
    check(a1.audioTimeNs == 1'000'000'000ULL, "halmozott hangidő: 1000 ms");

    const ThreadLoadRatio r1 = computeCpuRatio(a0, a1);
    check(r1.valid, "r1 érvényes");
    check(near(r1.ratioSum, 0.35), "egy szál ratioSum == 0,35");
    check(near(r1.ratioMax, 0.35), "egy szál ratioMax == 0,35");
    check(near(r1.ratio(), 0.35), "egy szál ratio() == 0,35");
    check(near(r1.reserveSum(), 0.65), "tartalék (reserveSum) == 0,65");
    check(near(r1.reserve(), 0.65), "egy szál reserve() == 0,65");

    // b) prime() újrahívása (pl. szál újraindulás / szünet után) NEM nullázza a halmozott számlálókat
    meter.clock().advance(900'000'000ULL); // más munka / kihagyott idő
    meter.prime();
    meter.clock().advance(80'000'000ULL);
    meter.markStepFrames(4800, 48000); // 100 ms hang
    const ThreadCpuSnapshot a2 = meter.snapshot();
    const ThreadLoadRatio r2 = computeCpuRatio(a1, a2);
    check(r2.valid && r2.cpuTimeNs == 80'000'000ULL && r2.audioTimeNs == 100'000'000ULL,
          "prime() után a következő ablak pontos (80 ms / 100 ms), számláló halmozott maradt");
    check(near(r2.ratioSum, 0.80) && near(r2.ratio(), 0.80) && near(r2.reserve(), 0.20),
          "r2 hányad 0,80, tartalék 0,20 (ratio/reserve)");

    // c) Szakasz-mód (beginSpan / endSpan): két szakasz között eltelt idő nem számít bele
    ThreadCpuMeter<FakeClock> spanMeter(FakeClock{ 1'000'000ULL });
    const ThreadCpuSnapshot b0 = spanMeter.snapshot();
    const uint64_t t0 = spanMeter.beginSpan();
    spanMeter.clock().advance(25'000'000ULL);
    spanMeter.endSpanFrames(t0, 4800, 96000); // 50 ms hang
    spanMeter.clock().advance(200'000'000ULL); // szakaszon kívüli CPU-idő
    const uint64_t t1 = spanMeter.beginSpan();
    spanMeter.clock().advance(15'000'000ULL);
    spanMeter.endSpanFrames(t1, 4800, 96000); // 50 ms hang
    const ThreadCpuSnapshot b1 = spanMeter.snapshot();
    const ThreadLoadRatio rb = computeCpuRatio(b0, b1);
    check(rb.valid && rb.cpuTimeNs == 40'000'000ULL && rb.audioTimeNs == 100'000'000ULL,
          "szakasz-mód csak a beginSpan..endSpan közti CPU-időt számolja");
    check(near(rb.ratioSum, 0.40), "szakasz-mód hányad: 0,40");

    // d) Nulla hangidő -> valid == false, ratio() == 0,0, reserve() == 0,0
    const ThreadLoadRatio rEmpty = computeCpuRatio(b1, b1);
    check(!rEmpty.valid && near(rEmpty.ratioSum, 0.0) && near(rEmpty.ratio(), 0.0) &&
          near(rEmpty.reserveSum(), 0.0) && near(rEmpty.reserve(), 0.0),
          "változatlan pillanatképnél valid == false, ratio() == 0,0 és reserve() == 0,0");
}

void testDualThreadCpuRatioK8() {
    std::printf("[4] Két szálas CPU-hányad (K8): összeg és nagyobbik külön is helyes...\n");

    // Főszál + segédszál külön injektált órával; segédszál csak CPU-időt könyvel (markStepCpuOnly)
    ThreadCpuMeter<FakeClock> primaryMeter(FakeClock{ 10'000'000ULL });
    ThreadCpuMeter<FakeClock> workerMeter(FakeClock{ 20'000'000ULL });
    primaryMeter.prime();
    workerMeter.prime();

    const ThreadPairCpuSnapshot p0{ primaryMeter.snapshot(), workerMeter.snapshot() };

    // 1 s sztereó hang feldolgozása: főszál 450 ms, segédszál 350 ms CPU-időt használ
    primaryMeter.clock().advance(450'000'000ULL);
    primaryMeter.markStep(1'000'000'000ULL);
    workerMeter.clock().advance(350'000'000ULL);
    workerMeter.markStepCpuOnly();

    const ThreadPairCpuSnapshot p1{ primaryMeter.snapshot(), workerMeter.snapshot() };
    const ThreadLoadRatio r = computeCpuRatio(p0, p1);
    check(r.valid, "két szálas hányad érvényes");
    check(r.cpuTimeNs == 800'000'000ULL, "két szál összes CPU-ideje: 450 + 350 = 800 ms");
    check(r.maxThreadCpuNs == 450'000'000ULL, "nagyobbik szál CPU-ideje: 450 ms");
    check(r.audioTimeNs == 1'000'000'000ULL, "feldolgozott hangidő: 1000 ms");
    check(near(r.ratioSum, 0.80), "két szálas összeg-hányad (ratioSum) == 0,80");
    check(near(r.ratioMax, 0.45), "két szálas nagyobbik hányad (ratioMax) == 0,45");
    check(near(r.ratio(), 0.45), "két szálas döntési ratio() == ratioMax (0,45)");
    check(near(r.reserveSum(), 0.20), "összeg-tartalék == 0,20");
    check(near(r.reserveMax(), 0.55), "szűk-keresztmetszet tartalék == 0,55");
    check(near(r.reserve(), 0.55), "két szálas döntési reserve() == reserveMax (0,55)");

    // Eset, amikor a segédszál a nehezebb ÉS ő is könyveli a hangidőt (ne felezze meg a hányadot!)
    const ThreadPairCpuSnapshot q0{ { 100'000'000ULL, 1'000'000'000ULL }, { 50'000'000ULL, 1'000'000'000ULL } };
    const ThreadPairCpuSnapshot q1{ { 600'000'000ULL, 2'000'000'000ULL }, { 950'000'000ULL, 2'000'000'000ULL } };
    const ThreadLoadRatio rq = computeCpuRatio(q0, q1);
    check(rq.valid, "mindkét szálon könyvelt hangidővel is érvényes");
    check(rq.audioTimeNs == 1'000'000'000ULL, "a hangidő 1 s marad, nem 2 s");
    check(rq.cpuTimeNs == 1'400'000'000ULL, "összes CPU: 500 + 900 = 1400 ms");
    check(rq.maxThreadCpuNs == 900'000'000ULL, "nagyobbik szál a segédszál: 900 ms");
    check(near(rq.ratioSum, 1.40), "két magon ratioSum > 1,0 megengedett (1,40)");
    check(near(rq.ratioMax, 0.90), "ratioMax == 0,90");
    check(near(rq.ratio(), 0.90), "döntési ratio() == 0,90");
    check(near(rq.reserveSum(), 0.0), "ratioSum > 1,0 esetén reserveSum 0,0-ra korlátozva");
    check(near(rq.reserveMax(), 0.10), "reserveMax == 0,10");
    check(near(rq.reserve(), 0.10), "döntési reserve() == 0,10");

    // Két szálas, de 0 hangidő -> valid == false, ratio() == 0,0, reserve() == 0,0
    const ThreadLoadRatio rDualEmpty = computeCpuRatio(q1, q1);
    check(!rDualEmpty.valid && near(rDualEmpty.ratio(), 0.0) && near(rDualEmpty.reserve(), 0.0),
          "két szálas változatlan pillanatképnél valid == false, ratio() == 0,0, reserve() == 0,0");
}

void testBuildOverloadTickInputAndExclusions() {
    std::printf("[5] buildOverloadTickInput: pillanatkép, hangot adó másodperc, kizárások...\n");

    RtLoadRawSnapshot prev;
    prev.timeMs = 10'000;
    prev.symptoms = SymptomSnapshot{ 1, 100, 0, 48'000, 2, 0 };
    prev.decoderCpu = { { 200'000'000ULL, 1'000'000'000ULL }, { 100'000'000ULL, 0 } };
    prev.bridgeCpu = { { 50'000'000ULL, 1'000'000'000ULL }, { 0, 0 } };
    prev.dspCpu = { 30'000'000ULL, 1'000'000'000ULL };
    prev.helperCpu = { 10'000'000ULL, 1'000'000'000ULL };

    // a) Normál 1 s-os ütem, lejátszó Playing, híd is aktív, T1 + T2 lag + T3 + T4
    RtLoadRawSnapshot curr = prev;
    curr.timeMs = 11'000;
    curr.symptoms.playerUnderruns += 2;
    curr.symptoms.lagUnderrunFrames += 192; // 2,0 ms @ 96 kHz
    curr.symptoms.inFrames += 48'000;
    curr.symptoms.lateAudioPeriods += 1;
    curr.symptoms.helperStops += 1;
    curr.decoderCpu.primary.cpuTimeNs += 400'000'000ULL;
    curr.decoderCpu.primary.audioTimeNs += 1'000'000'000ULL;
    curr.decoderCpu.worker.cpuTimeNs += 350'000'000ULL;
    curr.bridgeCpu.primary.cpuTimeNs += 600'000'000ULL;
    curr.bridgeCpu.primary.audioTimeNs += 1'000'000'000ULL;
    curr.dspCpu.cpuTimeNs += 150'000'000ULL;
    curr.dspCpu.audioTimeNs += 1'000'000'000ULL;
    curr.helperCpu.cpuTimeNs += 50'000'000ULL;
    curr.helperCpu.audioTimeNs += 1'000'000'000ULL;

    TickContext ctx;
    ctx.playerPlaying = true;
    ctx.helperFallbackActive = true;
    ctx.bridgeOutRateHz = 96'000;

    const OverloadTickInput in = buildOverloadTickInput(prev, curr, ctx);
    check(in.tickTimeMs == 11'000 && in.dtMs == 1'000, "ütem ideje 11000 ms, dtMs 1000 ms");
    check(in.playerPlaying && in.bridgeActive && in.audibleSec, "mindkét út aktív -> audibleSec == true");
    check(in.symptoms.hasT1() && in.symptoms.playerUnderruns == 2, "T1 különbség 2");
    check(in.symptoms.hasT2(in.bridgeOutRateHz) && in.symptoms.lagUnderrunFrames == 192, "T2 lag 192 @ 96 kHz == 2,0 ms");
    check(in.symptoms.hasT3() && in.symptoms.lateAudioPeriods == 1, "T3 különbség 1");
    check(in.symptoms.hasT4() && in.symptoms.helperStops == 1 && in.helperFallbackActive, "T4 és reteszelt állapot");
    check(in.ratios.decoder.valid && near(in.ratios.decoder.ratioSum, 0.75) && near(in.ratios.decoder.ratioMax, 0.40),
          "decoder két szálas hányad: összeg 0,75, nagyobbik 0,40");
    check(in.ratios.bridge.valid && near(in.ratios.bridge.ratioSum, 0.60), "bridge hányad: 0,60");
    check(in.ratios.dsp.valid && near(in.ratios.dsp.ratioSum, 0.15), "dsp hányad: 0,15");
    check(in.ratios.helper.valid && near(in.ratios.helper.ratioSum, 0.05), "helper hányad: 0,05");
    check(!in.exclusions.anyHardExclusion(), "normál ütemnél nincs kizárás");

    // b) Szünet / nincs bemenet (K7): lejátszó áll és inFrames nem nőtt -> audibleSec == false
    RtLoadRawSnapshot paused = prev;
    paused.timeMs = 12'000;
    TickContext pauseCtx;
    pauseCtx.playerPlaying = false;
    pauseCtx.bridgeOutRateHz = 96'000;
    const OverloadTickInput inPaused = buildOverloadTickInput(prev, paused, pauseCtx);
    check(!inPaused.playerPlaying && !inPaused.bridgeActive && !inPaused.audibleSec,
          "szünetben és bemenet nélkül audibleSec == false");

    // c) Windowson csend miatt álló híd (E10): még ha inFrames nőtt is volna, bridgeSilentIdle kizárja bridgeActive-ot
    TickContext silentBridgeCtx;
    silentBridgeCtx.playerPlaying = false;
    silentBridgeCtx.exclusions.bridgeSilentIdle = true;
    const OverloadTickInput inSilent = buildOverloadTickInput(prev, curr, silentBridgeCtx);
    check(!inSilent.bridgeActive && !inSilent.audibleSec, "bridgeSilentIdle kizárja bridgeActive-ot");

    // d) Alvás / ütemkihagyás küszöb (J3: > 2500 ms)
    RtLoadRawSnapshot edge2500 = prev;
    edge2500.timeMs = prev.timeMs + 2500;
    const OverloadTickInput in2500 = buildOverloadTickInput(prev, edge2500, ctx);
    check(!in2500.exclusions.sleepOrTickGap && !in2500.exclusions.anyHardExclusion(),
          "pontosan 2500 ms még nem sleepOrTickGap");

    RtLoadRawSnapshot gap2501 = prev;
    gap2501.timeMs = prev.timeMs + 2501;
    const OverloadTickInput in2501 = buildOverloadTickInput(prev, gap2501, ctx);
    check(in2501.dtMs == 2501 && in2501.exclusions.sleepOrTickGap && in2501.exclusions.anyHardExclusion(),
          "2501 ms automatikusan sleepOrTickGap kizárást állít");

    // e) Beállás és idegen kimenet jelzői átmennek
    TickContext exclCtx;
    exclCtx.exclusions.settling = true;
    exclCtx.exclusions.outputNotOurs = true;
    const OverloadTickInput inExcl = buildOverloadTickInput(prev, curr, exclCtx);
    check(inExcl.exclusions.settling && inExcl.exclusions.outputNotOurs && inExcl.exclusions.anyHardExclusion(),
          "settling és outputNotOurs kizárásjelzők megőrződnek");
}

void testConversionsAndEdgeCases() {
    std::printf("[6] framesToNs, framesToMs, reserveFromRatio határesetek...\n");
    check(framesToNs(0, 48000) == 0 && framesToNs(48000, 0) == 0, "framesToNs 0 bemenetre 0");
    check(framesToNs(48000, 48000) == 1'000'000'000ULL, "48000 keret @ 48 kHz = 1 s");
    check(framesToNs(384, 384000) == 1'000'000ULL, "384 keret @ 384 kHz = 1 ms");
    check(framesToNs(768000, 768000) == 1'000'000'000ULL, "768000 keret @ 768 kHz = 1 s");

    // Nagy keretszám túlcsordulás nélkül (1000 s @ 384 kHz)
    check(framesToNs(384'000'000ULL, 384000) == 1'000'000'000'000ULL, "1000 s @ 384 kHz túlcsordulás nélkül");
    // Extrém keretszám: telít UINT64_MAX-ra, nem csordul túl
    check(framesToNs(std::numeric_limits<uint64_t>::max(), 1) == std::numeric_limits<uint64_t>::max(),
          "extrém framesToNs telít UINT64_MAX-ra");

    check(near(framesToMs(0, 48000), 0.0) && near(framesToMs(48, 0), 0.0), "framesToMs 0 bemenetre 0");
    check(near(framesToMs(96, 48000), 2.0), "96 keret @ 48 kHz = 2,0 ms");
    check(near(framesToMs(768, 384000), 2.0), "768 keret @ 384 kHz = 2,0 ms");

    check(near(reserveFromRatio(0.0), 1.0), "0,0 hányad -> 1,0 tartalék");
    check(near(reserveFromRatio(0.7), 0.3), "0,7 hányad -> 0,3 tartalék");
    check(near(reserveFromRatio(1.5), 0.0), "1,5 hányad -> 0,0 tartalék");
    check(near(reserveFromRatio(-0.2), 1.0), "negatív hányad -> 1,0 tartalék");
    check(near(reserveFromRatio(std::numeric_limits<double>::quiet_NaN()), 0.0), "NaN -> 0,0 tartalék");
    check(near(reserveFromRatio(std::numeric_limits<double>::infinity()), 0.0), "Inf -> 0,0 tartalék");
}

void testConcurrentAtomicReadWrite() {
    std::printf("[7] Párhuzamos termelő / figyelő hozzáférés atomi számlálókon...\n");
    SymptomCounters c;
    constexpr uint64_t kIters = 50'000;

    std::thread producer([&]() {
        for (uint64_t i = 0; i < kIters; ++i) {
            c.playerUnderruns.add(1);
            c.bridge.inFrames.add(4);
            c.lateAudioPeriods.add(1);
        }
    });

    uint64_t prevUnd = 0;
    bool monotonic = true;
    for (int i = 0; i < 200; ++i) {
        const SymptomSnapshot s = c.snapshot();
        if (s.playerUnderruns < prevUnd) monotonic = false;
        prevUnd = s.playerUnderruns;
        std::this_thread::yield();
    }
    producer.join();

    const SymptomSnapshot end = c.snapshot();
    check(monotonic, "a figyelő szál monoton növekvő értékeket lát");
    check(end.playerUnderruns == kIters, "összes T1 megérkezett");
    check(end.inFrames == kIters * 4, "összes inFrames megérkezett");
    check(end.lateAudioPeriods == kIters, "összes T3 megérkezett");
}

void testPlatformCpuMeterRealThreads() {
    std::printf("[8] Valódi szálon CPU-idő mérő: pörgő vs. alvó szál, két szálas segédszál...\n");
#if defined(_WIN32)
    PlatformThreadCpuMeter m;
    const auto s0 = m.snapshot();
    const uint64_t t0 = m.beginSpan();
    m.endSpan(t0, 50'000'000ULL);
    const auto s1 = m.snapshot();
    const auto r = computeCpuRatio(s0, s1);
    check(!PlatformThreadCpuClock::kSupported, "Windowson kSupported == false (1w lépés)");
    check(!r.valid && near(r.reserve(), 0.0), "Windowson a hányad valid == false (nincs hamis tartalék)");
#else
    check(PlatformThreadCpuClock::kSupported, "POSIX-on PlatformThreadCpuClock támogatott");

    // a) Pörgő szál: CPU-időben 30 ms munkát végez 30 ms hangidőre -> hányad közel 1,0 (terhelésfüggetlen!)
    PlatformThreadCpuMeter busyMeter;
    const auto b0 = busyMeter.snapshot();
    volatile double sink = 0.0;
    std::thread busyThread([&]() {
        const uint64_t targetCpuNs = 30'000'000ULL;
        const uint64_t start = busyMeter.beginSpan();
        double acc = 1.0;
        while (counterDelta(start, busyMeter.clock()()) < targetCpuNs) {
            for (int i = 0; i < 4000; ++i) acc = acc * 1.0000001 + 0.0000003;
        }
        sink = acc;
        busyMeter.endSpan(start, targetCpuNs);
    });
    busyThread.join();
    (void)sink;
    const auto b1 = busyMeter.snapshot();
    const auto rBusy = computeCpuRatio(b0, b1);
    check(rBusy.valid && rBusy.ratio() >= 0.70 && rBusy.ratio() <= 2.50,
          "pörgő valódi szál hányada nagy (CPU-idő alapon terhelés mellett is stabil)");

    // b) Alvó szál: 50 ms alvás 50 ms hangidőre -> szál-CPU-idő közel 0, hányad kicsi
    PlatformThreadCpuMeter sleepMeter;
    const auto sl0 = sleepMeter.snapshot();
    std::thread sleepThread([&]() {
        const uint64_t start = sleepMeter.beginSpan();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        sleepMeter.endSpan(start, 50'000'000ULL);
    });
    sleepThread.join();
    const auto sl1 = sleepMeter.snapshot();
    const auto rSleep = computeCpuRatio(sl0, sl1);
    check(rSleep.valid && rSleep.ratio() < 0.15, "alvó valódi szál hányada közel 0 (< 0,15)");

    // c) Két szál (főszál + segédszál): a segédszál CPU-ideje beleszámít az összegbe
    PlatformThreadCpuMeter primaryMeter;
    PlatformThreadCpuMeter workerMeter;
    const ThreadPairCpuSnapshot p0{ primaryMeter.snapshot(), workerMeter.snapshot() };
    volatile double sinkP = 0.0, sinkW = 0.0;
    std::thread tPrimary([&]() {
        const uint64_t start = primaryMeter.beginSpan();
        double acc = 1.0;
        while (counterDelta(start, primaryMeter.clock()()) < 25'000'000ULL) {
            for (int i = 0; i < 4000; ++i) acc = acc * 1.0000001 + 0.0000002;
        }
        sinkP = acc;
        primaryMeter.endSpan(start, 50'000'000ULL); // ~0,50 hányad
    });
    std::thread tWorker([&]() {
        const uint64_t start = workerMeter.beginSpan();
        double acc = 1.0;
        while (counterDelta(start, workerMeter.clock()()) < 15'000'000ULL) {
            for (int i = 0; i < 4000; ++i) acc = acc * 1.0000001 + 0.0000004;
        }
        sinkW = acc;
        workerMeter.endSpanCpuOnly(start); // ~0,30 hányad a közös 50 ms hangidőre
    });
    tPrimary.join();
    tWorker.join();
    (void)sinkP;
    (void)sinkW;
    const ThreadPairCpuSnapshot p1{ primaryMeter.snapshot(), workerMeter.snapshot() };
    const auto rDual = computeCpuRatio(p0, p1);
    check(rDual.valid && rDual.ratioMax >= 0.35 && rDual.ratioSum > rDual.ratioMax + 0.15 &&
          near(rDual.ratio(), rDual.ratioMax),
          "két valódi szálnál a segédszál ideje beleszámít (ratioSum > ratioMax, ratio() == ratioMax)");
#endif
}

void testT4HelperStopsTransitions() {
    std::printf("[9] T4 helperStops: konvolver és FIR leállás átmenetenként egyszer nő...\n");

    // a) Konvolver (ee::ZitaInstance): első hiba 0 -> 1, további blokkok nem növelik
    {
        AtomicCounter stops;
        ee_analyzer::ee::ZitaInstance zi;
        zi.setStopCounter(&stops);
        float l = 0.0f, r = 0.0f;
        check(!zi.failed() && stops.load() == 0, "ZitaInstance kezdetben ép, stops == 0");
        check(!zi.process(&l, &r, 0), "nem inicializált ZitaInstance process(0) leállást vált ki");
        check(zi.failed() && stops.load() == 1, "első átmenetnél helperStops 1 lett");
        for (int i = 0; i < 10; ++i) {
            check(!zi.process(&l, &r, 0), "további blokkok továbbra is false-t adnak");
        }
        check(stops.load() == 1, "további blokkok nem növelik újra a ZitaInstance helperStops számlálót");
    }

    // b) MonoBass FIR: ép működésnél helperStops == 0, és FirUnit valódi zita-hibánál failed() -> true
    {
        ee_analyzer::mono::MonoBass mb;
        mb.setSampleRate(48000);
        ee_analyzer::ParamData d = ee_analyzer::transparentParams();
        d.subsonicHz = 20;
        d.subsonicMode = ee_analyzer::mono::kModeFir;
        d.set(ee_analyzer::kFlagMono, true);
        d.monoMode = ee_analyzer::mono::kModeFir;
        mb.update(d);
        mb.serviceWorker(d, 48000, true);

        std::vector<float> L(256, 0.1f), R(256, -0.1f);
        for (int blk = 0; blk < 16; ++blk) {
            mb.process(L.data(), R.data(), L.size());
        }
        check(mb.helperStops() == 0 && !mb.helperFallbackActive(),
              "ép FIR futásnál MonoBass::helperStops == 0 és nincs tartalék-üzem");
        check(mb.subModeActive() == ee_analyzer::mono::kModeFir &&
              mb.mixModeActive() == ee_analyzer::mono::kModeFir,
              "ép futásnál mindkét MonoBass rész FIR módban marad");

        // Valódi FirUnit sikertelen zita-példánnyal (build() üres kernellel false -> zita nem ST_PROC -> failed())
        ee_analyzer::mono::FirUnit badUnit;
        check(!badUnit.build({}, 0, 20.0, 48000, 1), "üres kernelű FirUnit::build() false");
        check(!badUnit.failed(), "process előtt a FirUnit még nem failed");
        std::vector<float> x(128, 0.25f), y(128, 0.0f);
        badUnit.process(x.data(), nullptr, y.data(), nullptr, x.size());
        check(badUnit.failed(), "FirUnit valódi zita_.process() hibánál failed() == true");
    }
}

} // namespace

int main() {
    std::printf("test_rt_load_stats\n");
    testCounterDeltaAndOverflow();
    testCumulativeSymptomCounters();
    testCpuMeterInjectedClock();
    testDualThreadCpuRatioK8();
    testBuildOverloadTickInputAndExclusions();
    testConversionsAndEdgeCases();
    testConcurrentAtomicReadWrite();
    testPlatformCpuMeterRealThreads();
    testT4HelperStopsTransitions();
    std::printf("\n%s (%d OK, %d hiba)\n", g_fail == 0 ? "MINDEN TESZT SIKERES" : "SIKERTELEN", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
