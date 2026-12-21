// Referenciaadat a felület (gui5) közös többletfázis-levezetéséhez (B2a): a motor valódi computeExcessCommon és
// excessCommonResultJson kimenete a B1 szintetikus szobáin (src/test_room.cpp, testB1ExcessCommon: B1.3a, B1.3b, B1.4,
// B1.5; a b13c a B1.3 szobája 50–200 Hz-en, a b13c20 20–500 Hz-en; a b15hi a B1.5 mintája 500 Hz fölött). A gui5 tesztje (tests/fazis-b2a.test.ts) így a motor tényleges válaszán vezeti le a feliratokat, nem kézzel
// összerakott adaton.
//
// Fordítás és futtatás (WSL, a tároló gyökeréből):
//   g++ -std=c++20 -O2 -I include gui5/tests/fixtures/gen_excess_common.cpp -o /tmp/gen_excess_common
//   /tmp/gen_excess_common > gui5/tests/fixtures/excess-common-b1.json
//
// Megjegyzés (2026-12-21): a b13a–b15hi kulcsok a B1c (kihagyásos tűrés) előtti motorral készültek, és a B2-tesztek
// ezekre épülnek; a mai motor a b13a/b13b/b14 loo-mezőit másként adná. A b13c20-at ezért csak hozzáfűztük a fájlhoz.
//
// A szobák a test_room.cpp-vel azonosak (ugyanazok a cookbook-szűrők, ugyanaz a rögzített magú LCG és ugyanaz a
// hívási sorrend). Ha ott változnak, itt is át kell vezetni, és a fixtúrát újra kell generálni.
#include "room/excess_common.hpp"
#include "room/room_analysis.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace aqulify::room;

namespace {

struct Bq {
    double b[3];
    double a[3];
};

Bq cookbookPeaking(double f0, double gainDb, double q, double fs) {
    const double w0 = 2.0 * M_PI * f0 / fs, alpha = std::sin(w0) / (2.0 * q), A = std::pow(10.0, gainDb / 40.0);
    return { { 1 + alpha * A, -2 * std::cos(w0), 1 - alpha * A }, { 1 + alpha / A, -2 * std::cos(w0), 1 - alpha / A } };
}

Bq cookbookAllpass(double f0, double q, double fs) {
    const double w0 = 2.0 * M_PI * f0 / fs, alpha = std::sin(w0) / (2.0 * q);
    return { { 1 - alpha, -2 * std::cos(w0), 1 + alpha }, { 1 + alpha, -2 * std::cos(w0), 1 - alpha } };
}

void biquadRun(std::vector<double>& s, const Bq& q) {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (double& v : s) {
        const double x = v;
        const double y = (q.b[0] * x + q.b[1] * x1 + q.b[2] * x2 - q.a[1] * y1 - q.a[2] * y2) / q.a[0];
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        v = y;
    }
}

std::vector<float> chainIr(const std::vector<Bq>& chain, size_t len, size_t at) {
    std::vector<double> s(len, 0.0);
    s[at] = 1.0;
    for (const auto& q : chain) biquadRun(s, q);
    return std::vector<float>(s.begin(), s.end());
}

constexpr uint32_t kSr = 48000;
constexpr size_t kIrLen = 24000;   // 500 ms
constexpr size_t kPeakAt = 480;    // 10 ms

std::string run(const std::vector<ExcessPointInput>& pts, double bandLo, double bandHi, const char* req) {
    ExcessCommonParams p;
    p.bandLoHz = bandLo;
    p.bandHiHz = bandHi;
    const ExcessCommonResult r = computeExcessCommon(pts, kSr, p);
    if (!r.ok) {
        std::fprintf(stderr, "HIBA: az elemzés nem sikerült (%s)\n", req);
        std::exit(1);
    }
    return excessCommonResultJson(r, 0, "left", req, kSr);
}

}  // namespace

int main() {
    // B1.3: a fő szintetikus szoba, 4 pont (két módus, 95 Hz-es völgy, közös AP 60 Hz-en és 2,5 kHz-en, kései
    // visszaverődések, a 4. ponton egy 3 kHz-es AP)
    uint32_t rng = 0xB1052026u;
    auto nextRand = [&rng]() -> double {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<double>(rng & 0xFFFFFFu) / static_cast<double>(0x1000000u);
    };
    auto addReflections = [&](std::vector<float>& ir, int count, double maxAmp) {
        for (int k = 0; k < count; ++k) {
            const double ms = 3.0 + nextRand() * 12.0;
            const size_t idx = kPeakAt + static_cast<size_t>(std::llround(ms * 1e-3 * kSr));
            const double sign = nextRand() < 0.5 ? -1.0 : 1.0;
            const double amp = sign * (0.04 + nextRand() * maxAmp);
            if (idx < ir.size()) ir[idx] += static_cast<float>(amp);
        }
    };
    const Bq ap60 = cookbookAllpass(60.0, 0.7, kSr);
    const Bq ap2500 = cookbookAllpass(2500.0, 1.5, kSr);
    const Bq ap3000 = cookbookAllpass(3000.0, 10.0, kSr);
    const std::vector<Bq> commonChain = {
        cookbookPeaking(55.0, 8.0, 4.0, kSr),   cookbookPeaking(130.0, 5.0, 3.5, kSr),
        cookbookPeaking(95.0, -18.0, 4.0, kSr), ap60,
        ap2500,                                 ap2500,
    };
    std::vector<ExcessPointInput> room;
    for (int p = 0; p < 4; ++p) {
        std::vector<Bq> chain = commonChain;
        if (p == 3) chain.push_back(ap3000);
        std::vector<float> ir = chainIr(chain, kIrLen, kPeakAt);
        addReflections(ir, 5, 0.04);
        room.push_back({ p + 1, std::move(ir), static_cast<double>(kPeakAt), 0.0 });
    }

    // B1.4: leave-one-out aleset (a 4. pont 250 Hz körül eltér)
    const Bq ap250 = cookbookAllpass(250.0, 0.7, kSr);
    const Bq ap250Shift = cookbookAllpass(380.0, 0.7, kSr);
    std::vector<ExcessPointInput> loo;
    for (int p = 0; p < 4; ++p) {
        loo.push_back({ p + 1, chainIr({ ap60, (p == 3) ? ap250Shift : ap250 }, kIrLen, kPeakAt),
                        static_cast<double>(kPeakAt), 0.0 });
    }

    // B1.5: koherencia aleset (2–2 pont két különböző AP-vel; 250 Hz-en r ≈ 0,8)
    const Bq apA = cookbookAllpass(220.0, 0.7, kSr);
    const Bq apB = cookbookAllpass(340.0, 0.7, kSr);
    std::vector<ExcessPointInput> coh;
    for (int p = 0; p < 4; ++p) {
        coh.push_back({ p + 1, chainIr({ (p < 2) ? apA : apB }, kIrLen, kPeakAt), static_cast<double>(kPeakAt), 0.0 });
    }

    // B2a-kiegészítés a B1.5 mintájára, 500 Hz fölött: 2–2 pont 1 kHz-es, illetve 1,4 kHz-es AP-vel. Itt van olyan
    // sáv, ahol 0,90 ≤ r < 0,95: a 0,95-ös (500 Hz fölötti) küszöb kihagyását csak ez fogja meg.
    const Bq apC = cookbookAllpass(1000.0, 0.7, kSr);
    const Bq apD = cookbookAllpass(1400.0, 0.7, kSr);
    std::vector<ExcessPointInput> cohHi;
    for (int p = 0; p < 4; ++p) {
        cohHi.push_back({ p + 1, chainIr({ (p < 2) ? apC : apD }, kIrLen, kPeakAt), static_cast<double>(kPeakAt), 0.0 });
    }

    std::printf("{\n");
    std::printf("  \"source\": \"include/room/excess_common.hpp computeExcessCommon + room_analysis.hpp "
                "excessCommonResultJson, a test_room.cpp B1 szobáin\",\n");
    std::printf("  \"b13a\": %s,\n", run(room, 50.0, 500.0, "b13a").c_str());
    std::printf("  \"b13b\": %s,\n", run(room, 50.0, 5000.0, "b13b").c_str());
    // Ugyanez a szoba 50–200 Hz-en: itt a kihagyás nem vesz el sávot (loo_ok: true), a 95 Hz-es völgy a sávban van.
    // A B1b nélküli „völgy közelében” felirat ezen próbálható ki.
    std::printf("  \"b13c\": %s,\n", run(room, 50.0, 200.0, "b13c").c_str());
    std::printf("  \"b14\": %s,\n", run(loo, 120.0, 500.0, "b14").c_str());
    std::printf("  \"b15\": %s,\n", run(coh, 120.0, 500.0, "b15").c_str());
    std::printf("  \"b15hi\": %s,\n", run(cohHi, 500.0, 5000.0, "b15hi").c_str());
    // A B1.3 szobája a gui5 20 Hz-es alsó határával (2026-12-21, test_room B1.3c20): a közös 60 Hz-es AP 50 Hz alatti
    // része is javítható.
    std::printf("  \"b13c20\": %s\n", run(room, 20.0, 500.0, "b13c20").c_str());
    std::printf("}\n");
    return 0;
}
