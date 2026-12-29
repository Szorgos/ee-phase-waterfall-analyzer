/**
 * @file test_night.cpp
 * @brief Éjszakai mód a filmekhez (night_mode.hpp): a valódi lánc, a motorok paraméterkapuja (ParamGate) és a VideoController együtt,
 *        ahogy a motorok bekötik. Hangerővédelem kikapcsolt Limiterrel, bitre azonos hang és beállítás a film után, foglalás nélkül.
 */
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <new>
#include <random>
#include <vector>

#include "aether_chain.hpp"
#include "room/measure_bypass.hpp"
#include "video_controller.hpp"

using namespace ee_analyzer;
using aqulify::room::MeasureBypass;
using aqulify::room::ParamGate;
using player::QueueItem;
using player::VideoController;
using player::VideoStore;

static thread_local bool t_count = false;
static std::atomic<long> g_allocs{ 0 };
void* operator new(std::size_t n) {
    if (t_count) g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { if (t_count && p) g_allocs.fetch_add(1, std::memory_order_relaxed); std::free(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

static constexpr double kPi = 3.14159265358979323846;
static json::Value J(const std::string& s) { json::Value v; json::parse(s, v); return v; }
static long tokenOf(const VideoController& c) { return static_cast<long>(J(c.stateJson()).get("token")->num); }
static bool same(const ParamData& a, const ParamData& b) { return std::memcmp(&a, &b, sizeof(ParamData)) == 0; }

/** A motor hangútja: a kapu a paraméterblokkba ír, a hangszál onnan veszi át. */
struct Engine {
    std::mutex mu;
    ParamData user;
    ParamBlock block;
    uint32_t seen = 0;
    std::unique_ptr<AetherChain> chain = std::make_unique<AetherChain>();
    ParamGate gate{ mu, user, [this](const ParamData& p) { block.write(p); } };
    explicit Engine(const ParamData& u, uint32_t sr = 48000) : user(u) {
        block.write(u);
        chain->setSampleRate(sr);
        chain->applyParamsRT(u);
        chain->startWorker();
    }
    void run(std::vector<float>& L, std::vector<float>& R, size_t from, size_t to, size_t block_ = 480) {
        t_count = true;
        for (size_t i = from; i < to; i += block_) {
            ParamData p;
            uint32_t seq = 0;
            if (block.currentSeq() != seen && block.tryRead(p, seq)) { seen = seq; chain->applyParamsRT(p); }
            chain->process(L.data() + i, R.data() + i, std::min(block_, to - i));
        }
        t_count = false;
    }
};

/** Film, 6 s-os körökben: rendes hang, suttogás (ezt a mód emeli), majd egyetlen mintán belül induló, teljes kivezérlésű robbanás. */
static std::vector<float> film(double seconds, uint32_t sr, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    std::vector<float> v(static_cast<size_t>(seconds * sr));
    for (size_t i = 0; i < v.size(); ++i) {
        const double t = static_cast<double>(i) / sr, in = std::fmod(t, 6.0);
        const float voice = static_cast<float>(std::sin(2 * kPi * 220.0 * t)) + 0.2f * u(rng);
        if (in < 5.5) v[i] = (in < 3.0 ? 0.25f : 0.012f) * voice;
        else v[i] = std::fmod(t, 12.0) < 6.0 ? (u(rng) > 0 ? 1.0f : -1.0f) : (std::sin(2 * kPi * 55.0 * t) > 0 ? 1.0f : -1.0f);   // zaj, illetve mély négyszög
    }
    return v;
}
static float peak(const std::vector<float>& v, size_t from, size_t to) {
    float m = 0;
    for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(v[i]));
    return m;
}

/** A felhasználó kikapcsolt Limitere, amelynek a mentett értékei hangosítanának. */
static ParamData quietUser() {
    ParamData p = transparentParams();
    p.set(kFlagInitialized, true);
    p.limThresholdDb = 0.0f;
    p.limOutputGainDb = 12.0f;
    p.limInputGainDb = 6.0f;
    p.limGainBoost = 1;
    p.compAmount = 20.0f;
    p.compBands = 3;
    p.compMaxUpDb = 3.0f;
    return p;
}

static void testPeak() {
    std::printf("[1] Hangerővédelem: hirtelen, teljes kivezérlésű jel, kikapcsolt Limiterrel indulva\n");
    for (const uint32_t sr : { 44100u, 48000u, 96000u })
        for (const int os : { 22, 0 }) {   // 0: a takarékos fokozat (nincs túlmintavételezés)
            ParamData u = quietUser();
            u.limOversampling = os;
            Engine e(u, sr);
            e.gate.setNight(true);
            const size_t blk = sr == 44100 ? 1024 : 480;
            std::vector<float> L = film(12.0, sr, 1), R = film(12.0, sr, 2);
            e.run(L, R, 0, L.size(), blk);
            const float m = std::max(peak(L, 0, L.size()), peak(R, 0, R.size()));
            // ugyanaz a jel a Limiter nélkül: a próba csak akkor ér valamit, ha a mód magában túlmenne
            ParamData bare = night::apply(u);
            bare.set(kFlagLimiter, false);
            Engine b(bare, sr);
            std::vector<float> bl = film(12.0, sr, 1), br = film(12.0, sr, 2);
            b.run(bl, br, 0, bl.size(), blk);
            const size_t q0 = static_cast<size_t>(4.6 * sr), q1 = static_cast<size_t>(5.4 * sr);   // a suttogás vége, közvetlenül a robbanás előtt
            const float quiet = peak(L, q0, q1), was = peak(film(12.0, sr, 1), q0, q1);
            CHECK(m < 1.0f && peak(bl, 0, bl.size()) >= 1.0f && quiet > 2.0f * was, "%u Hz, túlmintavételezés %d: csúcs %.4f (Limiter nélkül %.2f), a suttogás %+.1f dB",
                  sr, os, m, peak(bl, 0, bl.size()), 20 * std::log10(quiet / was));
        }
    // Bekapcsolás szóló film közben, a robbanás minden pontján
    float worst = 0, after = 0;
    for (int k = 0; k < 20; ++k) {
        Engine e(quietUser());
        std::vector<float> L = film(7.5, 48000, 3), R = film(7.5, 48000, 4);
        const size_t at = 262800 + static_cast<size_t>(k) * 480;   // 5,475 .. 5,665 s; a robbanás 5,5 s-nál kezdődik
        e.run(L, R, 0, at);
        e.gate.setNight(true);
        e.run(L, R, at, L.size());
        worst = std::max(worst, std::max(peak(L, 0, L.size()), peak(R, 0, R.size())));
        after = std::max(after, std::max(peak(L, at + 4800, L.size()), peak(R, at + 4800, R.size())));
    }
    CHECK(worst <= 1.0f && after < 1.0f, "robbanás közben bekapcsolva: az átúszás alatt %.4f (a film maga 1,0), utána %.4f", worst, after);
}

static void testBitExact() {
    std::printf("[2] A film után bitre a régi hang\n");
    struct Case { const char* name; ParamData p; };
    std::vector<Case> cases{ { "minden kikapcsolva", quietUser() } };
    ParamData eq = quietUser();
    eq.set(kFlagEq, true);
    eq.numBands = 2;
    eq.bands[0].freq = 80.0f; eq.bands[0].gainDb = -4.0f; eq.bands[0].q = 1.2f;
    eq.bands[1].freq = 3000.0f; eq.bands[1].gainDb = 3.0f; eq.bands[1].q = 2.0f;
    eq.preampDb = -4.0f;
    cases.push_back({ "EQ", eq });
    for (const Case& c : cases)
        for (const bool flush : { true, false }) {   // a szünet és a leállítás üríti a láncot; a film vége nem mindig
            Engine e(c.p), ref(c.p);
            std::vector<float> L = film(9.0, 48000, 5), R = film(9.0, 48000, 6), l0 = L, r0 = R;
            const size_t end = 6 * 48000, from = end + 48000;
            for (std::vector<float>* v : { &L, &R, &l0, &r0 }) std::fill(v->begin() + static_cast<long>(end), v->begin() + static_cast<long>(from), 0.0f);
            const std::vector<float> in = L;
            e.gate.setNight(true);
            e.run(L, R, 0, end);
            ref.run(l0, r0, 0, end);
            const bool changed = L != l0;
            e.gate.setNight(false);
            if (flush) { e.chain->requestFlush(); ref.chain->requestFlush(); }
            e.run(L, R, end, L.size());
            ref.run(l0, r0, end, l0.size());
            const size_t bytes = (L.size() - from) * sizeof(float);
            const bool eqL = std::memcmp(&L[from], &l0[from], bytes) == 0 && std::memcmp(&R[from], &r0[from], bytes) == 0;
            const bool raw = c.p.has(kFlagEq) || std::memcmp(&L[from], &in[from], bytes) == 0;
            CHECK(changed && eqL && raw && same(e.user, c.p), "%s, %s: a film alatt más, utána minden minta azonos, a beállítás is", c.name, flush ? "ürítéssel" : "ürítés nélkül");
        }
    // A felhasználó saját, bekapcsolt Kompresszora: az állapota (a felvétel átlaga) a filmből tanul, ezért itt a beállítás a mérce
    ParamData own = quietUser();
    own.set(kFlagCompressor, true);
    own.set(kFlagLimiter, true);
    own.limThresholdDb = -3.0f;
    own.limOutputGainDb = 0.0f;
    own.limInputGainDb = 0.0f;
    own.limGainBoost = 0;
    own.compCompare = 1;
    Engine e(own);
    std::vector<ParamData> sent;
    ParamGate g(e.mu, e.user, [&](const ParamData& p) { sent.push_back(p); });
    g.setNight(true);
    const ParamData n = sent.back();
    CHECK(n.compAmount == 65.0f && n.compBands == 1 && n.compCompare == 0 && n.limThresholdDb == -3.0f && !g.nightLimiter() && n.flags == own.flags,
          "saját Kompresszor és Limiter: a mód a Kompresszort az „Esti film”-re cseréli, a Limiterhez nem nyúl");
    g.setNight(false);
    CHECK(sent.size() == 2 && same(sent.back(), own) && same(e.user, own), "a mód végén bitre a saját beállítás megy ki");
}

static void testNoAlloc() {
    std::printf("[3] A hangszál nem foglal\n");
    Engine e(quietUser());
    std::vector<float> L = film(6.0, 48000, 7), R = film(6.0, 48000, 8);
    e.run(L, R, 0, 48000);
    const long before = g_allocs.load();
    for (int k = 1; k < 6; ++k) {
        e.gate.setNight(k % 2 != 0);
        e.run(L, R, static_cast<size_t>(k) * 48000, static_cast<size_t>(k + 1) * 48000);
    }
    CHECK(g_allocs.load() == before, "be- és kikapcsolva, végig szóló hanggal: %ld foglalás vagy felszabadítás", g_allocs.load() - before);
}

static void testGate() {
    std::printf("[4] A kapu: állítás és mérés a mód alatt\n");
    std::mutex mu;
    ParamData user = quietUser();
    std::vector<ParamData> out;
    ParamGate g(mu, user, [&](const ParamData& p) { out.push_back(p); });
    g.setNight(true);
    g.setNight(true);
    CHECK(out.size() == 1 && g.nightLimiter() && out[0].has(kFlagLimiter) && out[0].limOutputGainDb == 0.0f && out[0].limThresholdDb == -1.0f, "a kikapcsolt Limitert gyári értékekkel kapcsolja be; ismételt kérés nem küld újra");
    g.update([](ParamData& u) { u.preampDb = -5.0f; });
    CHECK(out.back().preampDb == -5.0f && out.back().has(kFlagCompressor) && !user.has(kFlagCompressor) && !user.has(kFlagLimiter), "más beállítás a film alatt: a mód marad, a mentendő beállításba nem kerül");
    CHECK(AetherChain::modifiesSignal(g.effective()) && !AetherChain::modifiesSignal(user), "a jelút állapota tudja, hogy a lánc módosít");
    g.setMode(MeasureBypass::Full);
    CHECK(!out.back().has(kFlagCompressor), "mérés alatt a mérési lánc szól");
    const size_t n = out.size();
    g.setNight(false);
    CHECK(out.size() == n, "mérés közben a mód váltása nem nyúl a lánchoz");
    g.setMode(MeasureBypass::Off);
    CHECK(same(out.back(), user), "a mérés végén a felhasználóé szól");
    g.setNight(true);
    g.updateAndEndMeasure([](ParamData& u) { u = transparentParams(); });
    CHECK(same(out.back(), transparentParams()) && !g.night(), "leállításkor az alaplánc megy ki, a mód nem marad a pluginban");
}

static void testController() {
    std::printf("[5] A film és a kapcsoló\n");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aqulify-night-test";
    fs::create_directories(dir);
    std::ofstream(dir / "film.mkv") << "x";
    const auto u = (dir / "film.mkv").u8string();
    const std::string path(u.begin(), u.end());

    const ParamData mine = quietUser();
    Engine e(mine);
    std::string doc;
    VideoStore store([&](const std::string& d) { doc = d; });
    std::vector<std::string> log;
    VideoController::Config c;
    c.send = [&](uint64_t, const std::string& t) { log.push_back(J(t).get("type")->str); };
    c.silenced = [&] { log.push_back("silenced"); };
    c.night = [&](bool on) { e.gate.setNight(on); log.push_back(on ? "night" : "day"); };
    c.nightLimiter = [&] { return e.gate.nightLimiter(); };
    VideoController ctl(store, c);
    const auto set = [&](const std::string& body, bool remote = false) { ctl.set(J(body), remote); };
    const auto event = [&](const std::string& rest) { ctl.hostMessage(1, "video_event", J("{\"token\":" + std::to_string(tokenOf(ctl)) + "," + rest + "}")); };
    const auto pref = [&] { return J(ctl.stateJson()).get("prefs")->get("night")->b; };
    const auto lim = [&] { const json::Value v = J(ctl.stateJson()); return v.get("nightLimiter") && v.get("nightLimiter")->b; };

    CHECK(ctl.stateJson().find("\"features\":[\"night\"]") != std::string::npos && !pref(), "a felület látja a képességet; alapból ki van kapcsolva");
    set("{\"key\":\"night\",\"value\":1}");
    CHECK(!pref(), "hibás érték hatástalan");
    const uint64_t v0 = ctl.version();
    set("{\"key\":\"night\",\"value\":true}", true);
    CHECK(pref() && ctl.version() != v0 && !e.gate.night() && doc.find("\"night\":true") != std::string::npos, "film nélkül is bekapcsolható és megmarad, de a lánchoz nem nyúl");
    VideoStore again;
    again.load(doc);
    CHECK(again.night(), "újraindítás után is bekapcsolva");
    again.load("{\"version\":1,\"resume\":true,\"items\":[]}");
    CHECK(!again.night(), "régi videos.json: kikapcsolva");

    // a képességek egyetlen listában: az ablakéi, a végén a "night"; az utolsó gazda régi ablak (nem küld listát)
    ctl.hostMessage(1, "video_host", J("{\"ready\":true,\"decoders\":[],\"screens\":[],\"features\":[\"remember\",\"valami\"]}"));
    const std::string st = ctl.stateJson();
    CHECK(st.find("\"features\":[\"remember\",\"valami\",\"night\"]") != std::string::npos && st.find("\"features\"") == st.rfind("\"features\""), "az ablak képességei után áll");
    ctl.hostMessage(1, "video_host", J("{\"ready\":true,\"mpv\":\"0.41\",\"decoders\":[],\"screens\":[]}"));
    CHECK(ctl.stateJson().find("\"features\":[\"night\"]") != std::string::npos, "régi ablaknál csak ez van a listában");
    QueueItem it;
    std::string err;
    CHECK(store.add(path, it, &err), "a film felvehető");
    log.clear();
    ctl.open(path, it, 7, &err);
    CHECK(log.size() == 2 && log[0] == "night" && log[1] == "video_open" && e.gate.night() && lim(), "megnyitáskor a mód előbb él, mint ahogy a film hangja indul; jelzi, hogy a Limitert ő kapcsolta be");
    event("\"event\":\"loaded\",\"duration\":600");
    event("\"event\":\"position\",\"position\":5,\"playing\":true");
    e.gate.update([](ParamData& p) { p.set(kFlagLimiter, true); });
    ctl.queueTick();
    CHECK(!lim(), "a felhasználó bekapcsolta a Limitert: a jelzés eltűnik");
    e.gate.update([&](ParamData& p) { p = mine; });
    ctl.command("pause", 0);
    event("\"event\":\"position\",\"position\":6,\"playing\":false");
    CHECK(e.gate.night(), "szünetben marad");
    ctl.compressorTouched();
    CHECK(!pref() && !e.gate.night() && !lim() && doc.find("\"night\"") == std::string::npos, "a Kompresszorhoz nyúlva kikapcsol, a kapcsoló is");
    set("{\"key\":\"night\",\"value\":true}");
    CHECK(e.gate.night(), "film közben azonnal bekapcsol");
    log.clear();
    ctl.stop();
    CHECK(e.gate.night(), "a leállás visszajelzéséig marad, mert a film addig szólhat");
    ctl.hostMessage(1, "video_event", J("{\"token\":1,\"event\":\"stopped\"}"));
    CHECK(log == std::vector<std::string>({ "video_cmd", "day", "silenced" }) && same(e.user, mine) && pref(), "utána a felhasználó lánca szól, és csak ezután ürül; a kapcsoló a következő filmre is szól");
    ctl.compressorTouched();
    CHECK(pref(), "film nélkül a Kompresszor állítása a kapcsolóhoz nem nyúl");

    ctl.open(path, it, 8, &err);
    event("\"event\":\"loaded\",\"duration\":600");
    CHECK(e.gate.night(), "a következő filmnél magától él");
    event("\"event\":\"ended\"");
    CHECK(!e.gate.night(), "a film végén kikapcsol");
    log.clear();
    ctl.stop();
    CHECK(!e.gate.night() && log == std::vector<std::string>({ "video_cmd" }), "a végigment film leállítása (a sor zenére vált) nem kapcsolja vissza");
    ctl.hostMessage(1, "video_event", J("{\"token\":2,\"event\":\"stopped\"}"));
    ctl.open(path, it, 10, &err);
    event("\"event\":\"loaded\",\"duration\":600");
    event("\"event\":\"ended\"");
    ctl.seek(10);
    CHECK(e.gate.night(), "a végéről visszatekerve újra él");
    event("\"event\":\"error\",\"code\":\"failed\"");
    CHECK(!e.gate.night() && same(e.user, mine), "hibánál kikapcsol");
    ctl.open(path, it, 9, &err);
    ctl.stop();
    CHECK(e.gate.night(), "leállítás, a visszajelzés még nincs meg");
    ctl.hostGone(1);
    ctl.queueTick();
    CHECK(!e.gate.night(), "a felület eltűnt: a következő ütemben kikapcsol");

    VideoController bare(store, VideoController::Config{});
    CHECK(bare.stateJson().find("features") == std::string::npos && bare.stateJson().find("prefs") == std::string::npos, "ahol a motor nem köti be, ott nem látszik");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

int main() {
    std::printf("=== Éjszakai mód ===\n");
    testPeak();
    testBitExact();
    testNoAlloc();
    testGate();
    testController();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nMinden rendben.\n", g_fail);
    return g_fail ? 1 : 0;
}