/**
 * @file test_av_delay.cpp
 * @brief A késés átadása a böngészőbővítménynek: az összegzés, a fájl alakja, az írás szabályai (av_delay_export.hpp), és
 *        ugyanaz a szám a valódi láncból (AetherChain::audibleDelayMs), mérve.
 */
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "aether_chain.hpp"
#include "av_delay_export.hpp"

using namespace ee_analyzer;
using namespace std::chrono_literals;

static int g_fail = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (!ok_) ++g_fail; std::printf(ok_ ? "  [OK]   " : "  [HIBA] "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

/** A lánc késése egy valódi impulzuson mérve, és a mellé jelentett szám. */
static void chainCase(const char* name, const ParamData& p, double minMs) {
    AetherChain chain;
    chain.setSampleRate(48000);
    chain.startWorker();
    chain.applyParamsRT(p);
    constexpr size_t kN = 480;
    std::vector<float> l(kN), r(kN);
    auto run = [&](float x) {
        std::fill(l.begin(), l.end(), 0.0f);
        l[0] = x;
        r = l;
        chain.process(l.data(), r.data(), kN);
    };
    // A szűrőt háttérszál készíti: addig fut csendben, amíg a jelentett szám 1 s-ig nem változik
    double rep = -1.0;
    for (int same = 0, i = 0; same < 100 && i < 3000; ++i) {
        run(0.0f);
        const double now = chain.audibleDelayMs(kN);
        same = std::fabs(now - rep) < 1e-9 ? same + 1 : 0;
        rep = now;
        std::this_thread::sleep_for(2ms);
    }
    size_t at = 0, pos = 0;
    float best = 0.0f;
    for (int b = 0; b < 200; ++b) {
        run(b == 0 ? 0.5f : 0.0f);
        for (size_t i = 0; i < kN; ++i, ++pos)
            if (std::fabs(l[i]) > best) { best = std::fabs(l[i]); at = pos; }
    }
    chain.stopWorker();
    const double meas = 1000.0 * static_cast<double>(at) / 48000.0;
    CHECK(std::fabs(meas - rep) < 1.0 && rep >= minMs, "%s: jelentett %.2f ms, mért %.2f ms", name, rep, meas);
}

int main() {
    using avdelay::Path;
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    std::printf("Összegzés\n");
    CHECK(avdelay::totalMs({ 478.2, 0, 0 }) == 478, "csak a lánc: 478");
    CHECK(avdelay::totalMs({ 400, 60.4, 21.3 }) == 482, "lánc + híd + puffer: 482");
    CHECK(avdelay::totalMs({ 0, 0, 0 }) == 0 && avdelay::totalMs({ 10, 0, 19.9 }) == 0, "30 ms alatt 0");
    CHECK(avdelay::totalMs({ 30, 0, 0 }) == 30, "30 ms-tól számít");
    CHECK(avdelay::totalMs({ 1e9, 0, 0 }) == 8000, "legfeljebb 8000");
    CHECK(avdelay::totalMs({ nan, 0, 0 }) == 0 && avdelay::totalMs({ 0, inf, 0 }) == 0 && avdelay::totalMs({ 500, -1, 0 }) == 0, "hibás részérték: 0");

    std::printf("A fájl alakja\n");
    bool round = true;
    for (int v = 0; v <= avdelay::kMaxMs; ++v) round = round && avdelay::parse(avdelay::serialize(v)) == v && avdelay::serialize(v).size() <= avdelay::kMaxFileBytes;
    CHECK(round, "0–8000: ami kiíródik, az olvasható vissza");
    CHECK(avdelay::parse("478") == 478 && avdelay::parse("478\r\n") == 478, "sorvége nélkül és CRLF-fel is jó");
    bool bad = true;
    for (const std::string& s : { std::string(), std::string("\n"), std::string("-1\n"), std::string("+5"), std::string("4 78"), std::string(" 478"),
                                 std::string("478\n\n"), std::string("0x10"), std::string("1e3"), std::string("8001"), std::string("99999"),
                                 std::string("478,\"x\":1"), std::string("47\0" "8", 4), std::string(5000, '1'), std::string("\xEF\xBB\xBF" "478") })
        if (avdelay::parse(s)) { bad = false; std::printf("    elfogadta: %s\n", s.substr(0, 20).c_str()); }
    CHECK(bad, "minden mást elutasít");

    std::printf("Mikor ír\n");
    std::vector<std::string> out;
    bool canWrite = true;
    avdelay::Publisher pub([&](const std::string& s) { if (canWrite) out.push_back(s); return canWrite; });
    auto t = avdelay::Publisher::Clock::time_point{} + 1h;
    auto feed = [&](std::optional<int> ms, int times) { for (int i = 0; i < times; ++i) { t += 250ms; pub.update(ms, t); } };
    pub.reset();
    CHECK(out == std::vector<std::string>{ "0\n" }, "induláskor 0");
    feed(478, 4);
    CHECK(out.size() == 1, "0,75 s-ig nem ír");
    feed(478, 1);
    CHECK(out.size() == 2 && out.back() == "478\n", "1 s után kiírja: 478");
    feed(478, 100); feed(484, 100); feed(471, 100);
    CHECK(out.size() == 2, "ugyanaz és a kis ingadozás: nem ír újra");
    for (int v = 100; v < 900; v += 10) feed(v, 1);
    CHECK(out.size() == 2, "húzás közben nem ír");
    feed(890, 8);
    CHECK(out.size() == 3 && out.back() == "890\n", "a húzás végén egyszer: 890");
    feed(std::nullopt, 50);
    CHECK(out.size() == 3, "nem mérhető: marad");
    feed(0, 6);
    CHECK(out.size() == 4 && out.back() == "0\n", "kikapcsolt lánc: 0");
    canWrite = false;
    feed(600, 40);
    canWrite = true;
    feed(600, 6);
    CHECK(out.size() == 5 && out.back() == "600\n", "sikertelen írás után újrapróbálja");
    canWrite = false;
    pub.reset();
    canWrite = true;
    feed(600, 6);
    CHECK(out.size() == 6, "sikertelen 0 után a következő érték biztosan kiíródik");
    pub.reset();
    CHECK(out.back() == "0\n", "leálláskor 0");

    std::printf("A valódi lánc\n");
    chainCase("üres lánc", transparentParams(), 0.0);
    ParamData p = transparentParams();
    p.subsonicHz = 20;
    p.subsonicMode = mono::kModeFir;
    chainCase("mélyvágás 20 Hz, FIR", p, 250.0);
    p.flags |= kFlagMono;
    p.monoMode = mono::kModeFir;
    chainCase("mélyvágás és mono, FIR", p, 300.0);
    p = transparentParams();
    p.flags |= kFlagOutStage;
    p.chDelayMs[0] = p.chDelayMs[1] = 20.0f;
    chainCase("mindkét csatorna 20 ms", p, 19.9);

    std::printf(g_fail ? "%d HIBA\n" : "MINDEN OK\n", g_fail);
    return g_fail ? 1 : 0;
}
