/**
 * @file test_pw_latency.cpp
 * @brief Egységtesztek a lánc késésének jelzéséhez (pw_latency_policy.hpp): összegzés, változásfigyelés, a híd átlaga.
 */
#include <iostream>
#include <string>

#include "ir_data.hpp"
#include "pw_latency_policy.hpp"

namespace {

using namespace ee_analyzer::pw_latency;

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

Own ms(double v, float q = 0.0f) { return Own{ q, static_cast<int64_t>(v * 1e6) }; }

void testOwn() {
    std::cout << "[1] A saját késés összegzése\n";
    Inputs in;
    in.dspRate = 48000;
    check(ownLatency(in).ns == 0 && ownLatency(in).quantum == 0.0f, "kikapcsolt lánc: 0");
    in.dspSamples = 4800;
    check(ownLatency(in).ns == 100'000'000, "4800 minta 48 kHz-en: 100 ms");
    in.dspRate = 96000;
    check(ownLatency(in).ns == 50'000'000, "ugyanannyi minta 96 kHz-en: 50 ms");
    in.outputDelayMs = 7.5;
    in.bridgeMs = 90.0;
    in.irMs = 2000.0;
    check(ownLatency(in).ns == 2'147'500'000, "a kimenet késleltetése, a híd és az impulzusválasz késése hozzáadódik (32 bitnél nagyobb érték)");
    in.crossover = true;
    check(ownLatency(in).quantum == 1.0f && ownLatency(in).ns == 2'147'500'000, "keresztváltó: még egy ütem");
    in = Inputs{};
    in.dspSamples = 1000;
    check(ownLatency(in).ns == 0, "ismeretlen mintavétel: nincs osztás nullával");
}

void testCombine() {
    std::cout << "[2] A hangkártya és a lánc késése együtt\n";
    const Latency down{ 0.5f, 1.0f, 100, 200, 5'000'000, 6'000'000 };
    const Latency d = combine(down, ms(100, 1.0f), false, 1024, 48000);
    check(d == Latency{ 1.5f, 2.0f, 100, 200, 105'000'000, 106'000'000 }, "közvetlen mód: a hangkártya ütemben és mintában megadott része marad");
    // 1,5 ütem x 960 minta + 480 minta 96 kHz-en = 20 ms; 2 x 960 + 960 = 30 ms
    const Latency u = combine(Latency{ 0.5f, 1.0f, 480, 960, 0, 0 }, ms(100, 1.0f), true, 960, 96000);
    check(u == Latency{ 0.0f, 0.0f, 0, 0, 120'000'000, 130'000'000 }, "szétválasztott mód: minden ns-ban, a kimenet ütemével számolva");
    check(combine(Latency{ 1.0f, 1.0f, 480, 480, 0, 0 }, ms(1), true, 0, 0).maxNs == 1'000'000, "ismeretlen kimeneti ráta: nincs osztás nullával");
}

void testFilter() {
    std::cout << "[3] Változásfigyelő: csak a beállt, valódi változás megy ki\n";
    ChangeFilter f;
    int sent = 0;
    for (int i = 0; i < 20; ++i) sent += f.update(ms(0), kToleranceNs);
    check(sent == 0, "változatlan 0: nincs küldés");
    check(!f.update(ms(135), kToleranceNs), "az első eltérő ütem még nem megy ki");
    check(f.update(ms(135), kToleranceNs) && f.published().ns == 135'000'000, "a második azonos ütem kiküldi");
    for (int i = 0; i < 20; ++i) sent += f.update(ms(135.0 + 0.3 * (i % 2)), kToleranceNs);
    check(sent == 0, "a tűrésen belüli ingadozás nem küld újra");
    for (int i = 0; i < 20; ++i) sent += f.update(ms(10 + 5 * i), kToleranceNs);
    check(sent == 0 && f.published().ns == 135'000'000, "folyamatosan változó érték (húzott csúszka) nem megy ki");
    check(!f.update(ms(400), kToleranceNs) && !f.update(ms(135), kToleranceNs) && !f.update(ms(400), kToleranceNs),
          "egy-egy ütemnyi kilengés nem megy ki");
    check(f.update(ms(400), kToleranceNs), "a beállt új érték kimegy");
    check(!f.update(ms(400, 1.0f), kToleranceNs) && f.update(ms(400, 1.0f), kToleranceNs) && f.published().quantum == 1.0f,
          "a keresztváltó többletüteme is változás");
    check(!f.update(ms(0), kToleranceNs) && f.update(ms(0), kToleranceNs) && f.published().ns == 0, "kikapcsolás: visszaáll 0-ra");
}

void testBridge() {
    std::cout << "[4] A híd átlagolt késése\n";
    BridgeAverage a;
    for (int i = 0; i + 1 < BridgeAverage::kMin; ++i) a.add(100, 0);
    check(a.ms() == 0.0, "kevés leolvasásnál ismeretlen (0)");
    a.add(100, 0);
    check(a.ms() == 100.0, "elég leolvasásnál az átlag");
    // 700 ms-os fűrészfog 1000 és 1600 ms között, 50 ms-os leolvasással: 10 s után nem küldünk újra
    a.reset();
    ChangeFilter f;
    int late = 0;
    for (int i = 0; i < 20 * 60 * 20; ++i) {
        a.add(1000.0 + 600.0 * ((i * 50) % 713) / 713.0, 0);
        const bool sent = f.update(ms(a.ms()), kBridgeToleranceNs);
        late += sent && i > 10 * 20;
    }
    check(late == 0, "fűrészfog alakú töltöttség: beállás után 20 percig nincs újraküldés (" + std::to_string(late) + ")");
    check(std::abs(static_cast<double>(f.published().ns) / 1e6 - 1300.0) < 20.0, "a jelzett érték a fűrészfog közepe");
    a.add(1700, 1);
    check(a.ms() > 1200.0 && a.ms() < 1400.0, "kicsordulás után az új átlagig az előző érték marad");
    for (int i = 0; i < BridgeAverage::kMin; ++i) a.add(1700, 1);
    check(a.ms() == 1700.0, "kicsordulás után új átlag, a régi értékek nélkül");
    a.reset();
    check(a.ms() == 0.0, "új munkamenet: elölről");
}

void testIrDelay() {
    std::cout << "[5] Az impulzusválasz saját késése\n";
    ee_analyzer::IrData ir;
    check(ir.mainDelaySeconds() == 0.0, "üres IR: 0");
    ir.sampleRate = 48000;
    ir.left.assign(48000, 0.0f);
    ir.left[0] = 1.0f;
    check(ir.mainDelaySeconds() == 0.0, "minimumfázisú IR (csúcs az elején): 0");
    ir.left[0] = 0.1f;
    ir.left[24000] = -0.9f;
    ir.right.assign(48000, 0.0f);
    ir.right[12000] = 0.5f;
    check(ir.mainDelaySeconds() == 0.5, "lineáris fázisú IR: a nagyobb csúcs helye, előjeltől függetlenül");
}

} // namespace

int main() {
    testOwn();
    testCombine();
    testFilter();
    testBridge();
    testIrDelay();
    std::cout << "\n" << (g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES") << " (" << g_pass << " ok, " << g_fail
              << " hiba)\n";
    return g_fail ? 1 : 0;
}
