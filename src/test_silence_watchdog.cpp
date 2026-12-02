/**
 * @file test_silence_watchdog.cpp
 * @brief Egységtesztek a közvetlen módú „beragadt csend” őrhöz (pw_silence_watchdog.hpp).
 */
#include <iostream>
#include <string>
#include <vector>

#include "pw_silence_watchdog.hpp"

namespace {

using namespace ee_analyzer::pw_silence_watchdog;

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "[HIBA] " << label << "\n";
    }
}

/** Egy 250 ms-os ütem: futó gráf (12 hívás), átmásolt pufferek száma megadható. */
Inputs tick(int64_t nowMs, uint32_t copied, bool direct = true, uint32_t calls = 12) {
    Inputs in;
    in.nowMs = nowMs;
    in.directMode = direct;
    in.captureCalls = calls;
    in.playbackCalls = calls;
    in.copied = copied;
    return in;
}

void testSchedule() {
    std::cout << "[1] Kísérletek ütemezése: 1, 3, 7, 15, 30, 45 s...\n";
    check(attemptDueMs(1) == 1000, "1. kísérlet 1 s-nál");
    check(attemptDueMs(2) == 3000, "2. kísérlet 3 s-nál");
    check(attemptDueMs(3) == 7000, "3. kísérlet 7 s-nál");
    check(attemptDueMs(4) == 15000, "4. kísérlet 15 s-nál");
    check(attemptDueMs(5) == 30000, "5. kísérlet 30 s-nál");
    check(attemptDueMs(6) == 45000, "6. kísérlet 45 s-nál");
}

void testNormalFlow() {
    std::cout << "[2] Normál lejátszás és álló gráf: nincs beavatkozás...\n";
    SilenceWatchdog wd;
    bool any = false;
    for (int i = 1; i <= 40; ++i) {
        const auto d = wd.update(tick(1000 + i * 250, 12));
        any = any || d.stuck || d.attempt || d.recovered;
    }
    for (int i = 41; i <= 80; ++i) {
        const auto d = wd.update(tick(1000 + i * 250, 0, true, 0));  // szünet: nem fut a gráf
        any = any || d.stuck || d.attempt || d.recovered;
    }
    check(!any, "átmásolt bemenetnél és álló gráfnál nincs jelzés");
}

void testStuckAndRecover() {
    std::cout << "[3] Beragadt csend: kísérletek, majd helyreállás...\n";
    SilenceWatchdog wd;
    std::vector<int64_t> attempts;
    int64_t t = 10000;
    for (int i = 0; i < 70; ++i, t += 250) {  // 17,5 s beragadás
        const auto d = wd.update(tick(t, 0));
        check(d.stuck, "fut a gráf, nincs átmásolás -> beragadt");
        if (d.attempt) attempts.push_back(d.stuckMs);
    }
    check(attempts.size() == 4, "17,5 s alatt 4 kísérlet (" + std::to_string(attempts.size()) + ")");
    if (attempts.size() == 4) {
        check(attempts[0] == 1000 && attempts[1] == 3000 && attempts[2] == 7000 && attempts[3] == 15000,
              "a kísérletek 1/3/7/15 s-nál");
    }
    const auto r = wd.update(tick(t, 12));
    check(r.recovered && !r.stuck && r.attemptNo == 4, "átmásolás után egyszeri helyreállás-jelzés (4. kísérlet)");
    const auto r2 = wd.update(tick(t + 250, 12));
    check(!r2.recovered, "a helyreállás csak egyszer jelez");
}

void testShortGlitch() {
    std::cout << "[4] Rövid (1 s alatti) csend: nincs kísérlet, nincs helyreállás-napló...\n";
    SilenceWatchdog wd;
    bool attempted = false;
    for (int i = 0; i < 3; ++i) attempted = attempted || wd.update(tick(5000 + i * 250, 0)).attempt;
    const auto d = wd.update(tick(5750, 12));
    check(!attempted && !d.recovered, "0,75 s csend után nincs beavatkozás és jelzés");
}

void testSuspendGapKeepsSchedule() {
    std::cout << "[5] Saját Suspend miatti álló ütem nem indítja elölről az ütemezést...\n";
    SilenceWatchdog wd;
    int64_t t = 20000;
    int n = 0;
    for (int i = 0; i < 5; ++i, t += 250) n += wd.update(tick(t, 0)).attempt ? 1 : 0;   // 1 s-nál 1. kísérlet
    for (int i = 0; i < 2; ++i, t += 250) wd.update(tick(t, 0, true, 0));                // felfüggesztés: nincs hívás
    for (int i = 0; i < 2; ++i, t += 250) n += wd.update(tick(t, 0)).attempt ? 1 : 0;   // még 2 s alatt
    check(n == 1, "a felfüggesztés után nincs azonnali új kísérlet (" + std::to_string(n) + ")");
    for (int i = 0; i < 4; ++i, t += 250) n += wd.update(tick(t, 0)).attempt ? 1 : 0;   // 3 s-nál 2.
    check(n == 2, "a 2. kísérlet az eredeti ütemezés szerint jön");
}

void testDecoupledMode() {
    std::cout << "[6] Szétválasztott (felmintavételezett) módban nincs őrzés...\n";
    SilenceWatchdog wd;
    bool any = false;
    for (int i = 0; i < 20; ++i) {
        const auto d = wd.update(tick(1000 + i * 250, 0, /*direct=*/false));
        any = any || d.stuck || d.attempt;
    }
    check(!any, "nem közvetlen módban nincs jelzés");
}

void testZeroFed() {
    std::cout << "[7] Futó forrás, de pontosan nulla bemenet...\n";
    SilenceWatchdog wd;
    auto zt = [](int64_t now, bool feeder) {
        Inputs in = tick(now, 12);
        in.zeroInput = 12;
        in.feederRunning = feeder;
        return in;
    };
    std::vector<int64_t> attempts;
    int64_t t = 30000;
    for (int i = 0; i < 16; ++i, t += 250) {  // 3,75 s
        const auto d = wd.update(zt(t, true));
        check(d.stuck, "RUNNING forrás + csupa nulla bemenet -> beragadt");
        if (d.attempt) attempts.push_back(d.stuckMs);
    }
    check(attempts.size() == 2 && attempts[0] == 1000 && attempts[1] == 3000, "a kísérletek 1 s és 3 s-nál");
    Inputs live = tick(t, 12);
    live.zeroInput = 3;
    live.feederRunning = true;
    check(wd.update(live).recovered, "valódi jel érkezésekor helyreállás");

    SilenceWatchdog wd2;
    bool any = false;
    for (int i = 0; i < 40; ++i) {
        const auto d = wd2.update(zt(50000 + i * 250, false));  // szünet: a forrás nem RUNNING, a gráf nullát kap
        any = any || d.stuck || d.attempt;
    }
    check(!any, "nem futó forrásnál a nulla bemenet normális (nincs jelzés)");

    SilenceWatchdog wd3;
    for (int i = 0; i < 8; ++i) wd3.update(zt(70000 + i * 250, true));  // beragadt, 1 kísérlet
    const auto stop = wd3.update(zt(72000, false));                    // a forrás leállt, a gráf nullát kap
    check(!stop.stuck && !stop.recovered, "leálló forrásnál nincs hamis helyreállás-jelzés");
}

} // namespace

int main() {
    testSchedule();
    testNormalFlow();
    testStuckAndRecover();
    testShortGlitch();
    testSuspendGapKeepsSchedule();
    testDecoupledMode();
    testZeroFed();
    std::cout << "\n" << (g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES") << " (" << g_pass << " ok, " << g_fail
              << " hiba)\n";
    return g_fail ? 1 : 0;
}
