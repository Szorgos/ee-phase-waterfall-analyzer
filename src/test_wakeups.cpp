/**
 * @file test_wakeups.cpp
 * @brief A háttérszálak jelzésre ébrednek: egy jelzés sem vész el, álló láncnál nincs fölösleges kör, és a leállítás azonnali.
 *
 * A lánc próbái a háttérszál tartalék ütemét 60 s-ra állítják: ami így elkészül, azt biztosan a jelzés ébresztette. Ugyanezek a
 * próbák a jelzések elhagyásával is lefutnak, és akkor nem készülhetnek el.
 */
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "aether_chain.hpp"
#include "work_signal.hpp"

using namespace ee_analyzer;
using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;

static int g_ok = 0, g_fail = 0;
#define CHECK(cond, ...)                              \
    do {                                              \
        const bool ok_ = (cond);                      \
        std::printf(ok_ ? "  [OK]   " : "  [HIBA] "); \
        std::printf(__VA_ARGS__);                     \
        std::printf("\n");                            \
        ok_ ? ++g_ok : ++g_fail;                      \
    } while (0)

static double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static void testSignal() {
    std::printf("[WorkSignal] Jelzés, összevonás, időkorlát\n");
    WorkSignal s;
    CHECK(s.ok(), "a rendszer jelzője létrejött");
    auto t = Clock::now();
    const bool early = s.wait(60);
    CHECK(!early && msSince(t) >= 50.0, "jelzés nélkül letelik az idő (%.0f ms)", msSince(t));
    s.post();
    s.post();
    t = Clock::now();
    const bool first = s.wait(5000);
    s.begin();
    const bool second = s.wait(50);
    CHECK(first && !second, "két jelzés egy ébresztés, és a korábban jött jelzés is ébreszt");

    // Oda-vissza: minden lépés csak a másik szál jelzésére halad. Elveszett jelzésnél 20 s-ig állna
    WorkSignal a, b;
    std::atomic<int> to{ 0 }, back{ 0 };
    constexpr int kSteps = 20000;
    std::atomic<bool> stuck{ false };
    std::thread peer([&] {
        for (int seen = 0; seen < kSteps && !stuck;) {
            a.begin();
            if (const int v = to.load(std::memory_order_relaxed); v != seen) {
                seen = v;
                back.store(v, std::memory_order_relaxed);
                b.post();
            } else if (!a.wait(20000)) {
                stuck = true;
            }
        }
    });
    for (int i = 1; i <= kSteps && !stuck; ++i) {
        to.store(i, std::memory_order_relaxed);
        a.post();
        for (;;) {
            b.begin();
            if (back.load(std::memory_order_relaxed) == i || stuck) break;
            if (!b.wait(20000)) stuck = true;
        }
    }
    peer.join();
    CHECK(!stuck, "%d oda-vissza lépésből egy jelzés sem veszett el", kSteps);
}

/** Egy munkaforrás: mi változik, és miből látszik, hogy a háttérszál elvégezte. */
struct Source {
    const char* name;
    ParamData base;
    std::function<void(AetherChain&, ParamData&)> change;
    std::function<bool(const AetherChain&)> done;
};

struct Player {
    AetherChain c;
    std::vector<float> L = std::vector<float>(1024), R = std::vector<float>(1024);
    double phase = 0.0;
    size_t block = 256;
    void run() {
        for (size_t i = 0; i < block; ++i) {
            L[i] = 0.2f * static_cast<float>(std::sin(phase));
            R[i] = 0.7f * L[i];
            phase += 0.031;
        }
        c.process(L.data(), R.data(), block);
        std::this_thread::sleep_for(Ms(2));
    }
    bool until(const std::function<bool(const AetherChain&)>& f, double ms) {
        const auto t = Clock::now();
        bool ok = false;   // egyszer kérdezzük: a feltétel a saját előzményét is nézheti
        do {
            run();
            ok = f(c);
        } while (!ok && msSince(t) < ms);
        return ok;
    }
};

static IrData impulse(float g) {
    IrData ir;
    ir.name = "teszt";
    ir.sampleRate = 48000;
    ir.left.assign(4800, 0.0f);
    ir.left[0] = g;
    ir.left[100] = 0.1f;
    return ir;
}

static std::vector<Source> sources() {
    std::vector<Source> v;
    ParamData eq = transparentParams();
    eq.set(kFlagEq, true);
    eq.eqMode = 1;
    eq.numBands = 1;
    eq.bands[0].freq = 200.0f; eq.bands[0].gainDb = 3.0f; eq.bands[0].q = 1.0f;
    static uint64_t builds = 0;
    const auto newKernel = [](const AetherChain& c) { return c.eqKernelCurrent() && c.eqWorkerKernelBuilds() > builds; };
    v.push_back({ "EQ FIR: új sávérték", eq, [](AetherChain& c, ParamData& d) { builds = c.eqWorkerKernelBuilds(); d.bands[0].gainDb = 5.0f; }, newKernel });
    v.push_back({ "EQ: FIR-ből FFT-be", eq, [](AetherChain& c, ParamData& d) { builds = c.eqWorkerKernelBuilds(); d.eqMode = 2; }, newKernel });
    ParamData sub = transparentParams();
    sub.subsonicMode = 1;
    sub.subsonicHz = 50;
    v.push_back({ "Mélyvágás FIR: új frekvencia", sub, [](AetherChain&, ParamData& d) { d.subsonicHz = 60; }, [](const AetherChain& c) { return c.monoBass().subFirReady(); } });
    ParamData mono = transparentParams();
    mono.set(kFlagMono, true);
    mono.monoMode = 1;
    mono.monoFreqHz = 100.0f;
    static bool warmed = false;   // a régi szűrő is „kész”: előbb látni kell, hogy az új telik
    v.push_back({ "Mono FIR: új határfrekvencia", mono, [](AetherChain&, ParamData& d) { warmed = false; d.monoFreqHz = 200.0f; },
                  [](const AetherChain& c) { warmed = warmed || !c.monoBass().mixFirReady(); return warmed && c.monoBass().mixFirReady(); } });
    ParamData conv = transparentParams();
    v.push_back({ "Convolver be", conv, [](AetherChain& c, ParamData& d) { c.submitIr(impulse(1.0f)); d.set(kFlagConvolver, true); }, [](const AetherChain& c) { return c.convolverActive(); } });
    ParamData convOn = conv;
    convOn.set(kFlagConvolver, true);
    v.push_back({ "Convolver ürítése (tekerés)", convOn, [](AetherChain& c, ParamData&) { c.requestFlush(); },
                  [](const AetherChain& c) { static bool held = false; held = held || c.convolverRebuilding(); const bool ok = held && !c.convolverRebuilding(); if (ok) held = false; return ok; } });
    v.push_back({ "Convolver ki", convOn, [](AetherChain&, ParamData& d) { d.set(kFlagConvolver, false); }, [](const AetherChain& c) { return !c.convolverActive(); } });
    ParamData magic = transparentParams();
    v.push_back({ "Magic Touch elemzése", magic, [](AetherChain&, ParamData& d) { d.set(kFlagMagic, true); d.magicAmount = 100.0f; },
                  [](const AetherChain& c) { magic::MagicDiag m; return c.magicDiag(m); } });
    return v;
}

static bool serve(const Source& s, bool drop, double limitMs, double& ms) {
    auto p = std::make_unique<Player>();
    p->c.setSampleRate(48000);
    if (s.base.has(kFlagConvolver)) p->c.submitIr(impulse(1.0f));
    ParamData d = s.base;
    p->c.startWorker();   // az alaphelyzet a rendes ütemben áll be
    p->c.applyParamsRT(d);
    p->until([&](const AetherChain& c) {
        return c.eqKernelCurrent() && (d.subsonicHz == 0 || c.monoBass().subFirReady()) && (!d.has(kFlagMono) || c.monoBass().mixFirReady()) &&
               c.convolverActive() == d.has(kFlagConvolver);
    }, 20000.0);
    for (int i = 0; i < 40; ++i) p->run();
    p->c.stopWorker();
    p->c.setWorkerSignalForTest(60000, drop);
    p->c.startWorker();
    p->c.waitIdle();   // az induló kör lefutott, a szál alszik
    std::this_thread::sleep_for(Ms(30));
    for (int i = 0; i < 5; ++i) p->run();
    s.change(p->c, d);
    const auto t = Clock::now();
    p->c.applyParamsRT(d);
    const bool ok = p->until(s.done, limitMs);
    ms = msSince(t);
    p->c.stopWorker();
    return ok;
}

static void testSources() {
    std::printf("[Lánc] Minden munkaforrás ébreszt (a tartalék ütem 60 s)\n");
    for (const Source& s : sources()) {
        double ms = 0.0, without = 0.0;
        const bool ok = serve(s, false, 15000.0, ms);
        const bool dropped = serve(s, true, std::max(400.0, 3.0 * ms), without);
        CHECK(ok && !dropped, "%-32s jelzéssel %s (%.0f ms), a jelzések nélkül %s", s.name, ok ? "elkészül" : "NEM készül el", ms, dropped ? "IS elkészül" : "nem");
    }
}

static void testIdle() {
    std::printf("[Lánc] Álló láncnál nincs fölösleges kör\n");
    auto p = std::make_unique<Player>();
    p->c.setSampleRate(48000);
    p->c.startWorker();
    std::this_thread::sleep_for(Ms(200));
    uint64_t r0 = p->c.workerRounds();
    std::this_thread::sleep_for(Ms(2000));
    const uint64_t idle = p->c.workerRounds() - r0;
    CHECK(idle <= 6, "2 s alatt, hang nélkül: %llu kör", static_cast<unsigned long long>(idle));
    ParamData d = transparentParams();
    d.set(kFlagEq | kFlagLimiter | kFlagMono, true);
    d.eqMode = 1; d.numBands = 1; d.bands[0].gainDb = 4.0f; d.monoMode = 1; d.subsonicHz = 40; d.subsonicMode = 1;
    p->c.applyParamsRT(d);
    p->until([](const AetherChain& c) { return c.eqKernelCurrent() && c.monoBass().subFirReady() && c.monoBass().mixFirReady(); }, 20000.0);
    for (int i = 0; i < 200; ++i) p->run();
    r0 = p->c.workerRounds();
    const auto t = Clock::now();
    for (int i = 0; i < 400; ++i) p->run();
    const double s = msSince(t) / 1000.0;
    const uint64_t playing = p->c.workerRounds() - r0;
    CHECK(static_cast<double>(playing) <= 4.0 + 3.0 * s, "szóló hangnál, álló beállítással: %llu kör %.1f s alatt (400 blokk)", static_cast<unsigned long long>(playing), s);
    p->c.stopWorker();
}

static void testStop() {
    std::printf("[Lánc] Leállítás alvó háttérszállal\n");
    double worst = 0.0;
    for (int i = 0; i < 20; ++i) {
        auto c = std::make_unique<AetherChain>();
        c->setSampleRate(48000);
        c->setWorkerSignalForTest(60000, false);
        c->startWorker();
        if (i & 1) std::this_thread::sleep_for(Ms(20));   // alvás közben, illetve az indulással versenyezve
        const auto t = Clock::now();
        c->stopWorker();
        worst = std::max(worst, msSince(t));
    }
    CHECK(worst < 2000.0, "20 leállítás, a leglassabb %.1f ms (a tartalék ütem 60 s)", worst);
}

int main() {
    std::printf("=== A háttérszálak ébresztése ===\n");
    testSignal();
    testSources();
    testIdle();
    testStop();
    std::printf("=== Összesen: %d OK, %d HIBA ===\n", g_ok, g_fail);
    return g_fail == 0 ? 0 : 1;
}
