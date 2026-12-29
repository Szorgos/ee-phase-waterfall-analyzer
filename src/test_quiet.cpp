/**
 * @file test_quiet.cpp
 * @brief Az „Audiofil úri huncutság” motorrésze (quiet_mode.hpp, page_lock.hpp): mikor hat, mit szüneteltet, és hogy minden visszaáll.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_decoder.hpp"
#include "audio_options.hpp"
#include "file_player.hpp"
#include "mini_json.hpp"
#include "music_library.hpp"
#include "page_lock.hpp"
#include "quiet_mode.hpp"
#include "test_tmpdir.hpp"
#include "version_check.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::player;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static fs::path root() { return aq_test::tempRoot("aq_quiet"); }

static bool waitFor(const std::function<bool()>& cond, int maxMs = 10000) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    while (!cond()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

static void put(const fs::path& f, const std::string& x) { std::ofstream o(f); o << x; }
static std::string get(const fs::path& f) { std::ifstream i(f); std::string s; std::getline(i, s); return s; }

/** Kimenet valós ütemben, saját szálon (mint egy hangkártya). */
class ClockedOutput : public PlayerOutput {
public:
    ClockedOutput() : th_([this] {
        std::vector<float> b(480 * 2);
        while (!quit_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            std::lock_guard<std::mutex> l(m_);
            if (render_ && active_) render_(b.data(), b.size() / 2);
        }
    }) {}
    ~ClockedOutput() override { quit_ = true; th_.join(); }
    bool open(uint32_t, RenderFn r, std::string*) override { std::lock_guard<std::mutex> l(m_); render_ = std::move(r); active_ = false; return true; }
    void close() override { std::lock_guard<std::mutex> l(m_); render_ = nullptr; }
    void setActive(bool a) override { std::lock_guard<std::mutex> l(m_); active_ = a; }
    void lock() override { m_.lock(); }
    void unlock() override { m_.unlock(); }

private:
    std::mutex m_;
    RenderFn render_;
    bool active_ = false;
    std::atomic<bool> quit_{false};
    std::thread th_;
};

static std::string makeWav(const char* name, double sec) {
    const std::string path = (root() / name).string();
    std::vector<float> x(static_cast<size_t>(48000 * sec) * 2);
    for (size_t i = 0; i < x.size(); ++i) x[i] = 0.1f * static_cast<float>(static_cast<int>(i % 97) - 48) / 48.0f;
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 4);
    f.write("RIFF", 4); u32(36 + data); f.write("WAVEfmt ", 8); u32(16); u16(3); u16(2); u32(48000);
    u32(48000 * 8); u16(8); u16(32); f.write("data", 4); u32(data);
    f.write(reinterpret_cast<const char*>(x.data()), data);
    return path;
}

struct Quiet {
    json::Value v;
    explicit Quiet(const QuietMode& q) { json::parse(q.json(), v); }
    std::string str(const char* k) const { const json::Value* x = v.get(k); return x && x->type == json::Value::Type::String ? x->str : std::string("-"); }
    double num(const char* k) const { const json::Value* x = v.get(k); return x && x->type == json::Value::Type::Number ? x->num : -1.0; }
    bool active() const { const json::Value* x = v.get("active"); return x && x->type == json::Value::Type::Bool && x->b; }
};

/** Egy hamis vezérlőcsoport-fa; a motor „saját szolgáltatása” vagy egy közös csoport. */
struct FakeCgroup {
    fs::path base, self, file;
    FakeCgroup(const char* name, const std::string& group) : base(root() / name) {
        fs::create_directories(base / group);
        self = base / "self";
        file = base / group / "memory.swap.max";
        put(self, "0::/" + group + "\n");
        put(file, "max\n");
    }
};

static void testSwapGuard() {
    std::printf("[1] Lapozástiltás: csak a motor saját szolgáltatásában, visszaállítással\n");
#if defined(__linux__)
    FakeCgroup own("cg1", "user.slice/app.slice/aqulify.service"), other("cg2", "user.slice/app-terminal.scope");
    {
        pagelock::SwapGuard g(own.self.string(), own.base.string());
        CHECK(g.engage() && get(own.file) == "0", "saját szolgáltatás: a tiltás érvényes");
        put(own.file, "max\n");   // pl. a rendszer beállításainak újratöltése
        CHECK(g.engage() && get(own.file) == "0", "ha a rendszer felülírja, a következő kör pótolja");
        g.release();
        CHECK(get(own.file) == "max", "feloldva az eredeti érték áll vissza (%s)", get(own.file).c_str());
        g.engage();
    }
    CHECK(get(own.file) == "max", "a megszűnés is visszaállítja");
    pagelock::SwapGuard h(other.self.string(), other.base.string());
    CHECK(!h.engage() && get(other.file) == "max", "más programokkal közös csoporthoz nem nyúl");
    // Összeomlott előző futás: a tiltás bent maradt, és senki nem tartja
    std::string asked, answer = "infinity";
    const auto ask = [&](const std::string& unit) { asked = unit; return answer; };
    put(own.file, "0\n");
    pagelock::SwapGuard r(own.self.string(), own.base.string());
    r.recover(ask);
    CHECK(asked == "aqulify.service" && get(own.file) == "max", "induláskor a bent maradt tiltás feloldódik (%s)", get(own.file).c_str());
    answer = "1048576";
    put(own.file, "0\n");
    r.recover(ask);
    CHECK(get(own.file) == "1048576", "a szolgáltatáshoz beállított korlátra áll vissza");
    answer = "0";
    put(own.file, "0\n");
    r.recover(ask);
    CHECK(get(own.file) == "0", "ha a felhasználó állította 0-ra, úgy marad");
    asked.clear();
    put(own.file, "max\n");
    put(other.file, "0\n");
    r.recover(ask);
    pagelock::SwapGuard(other.self.string(), other.base.string()).recover(ask);
    CHECK(asked.empty() && get(other.file) == "0", "rendes induláskor nem kérdez semmit, idegen csoporthoz nem nyúl");
#else
    pagelock::SwapGuard g;
    CHECK(!g.engage(), "ezen a rendszeren nincs ilyen: nem is állítja");
#endif
}

static void testMode() {
    std::printf("[2] Mikor hat, és mi áll vissza\n");
    const std::string wav = makeWav("szam.wav", 12.0);
    const std::string group = "app.slice/aqulify.service";
    FakeCgroup cg("cg3", group);
    std::atomic<int> holds{0}, releases{0};
    FilePlayer p{ std::make_unique<ClockedOutput>() };
    p.setPreload(true);
    {
        QuietMode q(p, [&](bool on) { ++(on ? holds : releases); }, std::chrono::milliseconds(1500), cg.self.string(), cg.base.string());
        CHECK(Quiet(q).str("reason") == "off" && !Quiet(q).active(), "alapból kikapcsolva: %s", q.json().c_str());
        q.setEnabled(true);
        CHECK(waitFor([&] { return Quiet(q).str("reason") == "idle"; }) && holds == 0, "bekapcsolva, szám nélkül nem hat: idle");
        q.setOtherPlaying(true);
        CHECK(waitFor([&] { return Quiet(q).str("reason") == "other_source"; }), "más program szól: other_source");
        q.setOtherPlaying(false);
        CHECK(p.open(wav), "a szám szól");
        CHECK(waitFor([&] { return Quiet(q).active() && Quiet(q).str("reason").empty(); }) && holds == 1, "szóló számnál hat, a háttérmunka szünetel");
#if defined(__linux__)
        CHECK(Quiet(q).str("memory") == "full" && Quiet(q).str("lockBy") == "noswap" && Quiet(q).num("lockedMb") < 0 && get(cg.file) == "0",
              "saját szolgáltatásban lapozástiltás, MB-szám nélkül: %s", q.json().c_str());
        CHECK(waitFor([&] { return Quiet(q).str("rt") == "normal"; }) && Quiet(q).num("rtPrio") < 0, "a hangszál visszaolvasott ütemezése: %s", q.json().c_str());
#endif
        q.setMeasuring(true);
        CHECK(waitFor([&] { return Quiet(q).str("reason") == "measuring"; }, 500) && releases == 1 && get(cg.file) == "max", "szobamérésnél azonnal visszaáll");
        q.setMeasuring(false);
        CHECK(waitFor([&] { return Quiet(q).active(); }) && holds == 2, "a mérés után újra hat");
        p.pause();
        const auto t = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(Quiet(q).active(), "rövid szünetben még hat");
        CHECK(waitFor([&] { return Quiet(q).str("reason") == "idle"; }) && releases == 2 && get(cg.file) == "max" &&
                  std::chrono::steady_clock::now() - t >= std::chrono::milliseconds(1400), "hosszabb szünet után minden visszaáll");
        p.play();
        CHECK(waitFor([&] { return Quiet(q).active(); }), "folytatva újra hat");
        q.setEnabled(false);
        CHECK(waitFor([&] { return Quiet(q).str("reason") == "off" && !Quiet(q).active(); }, 500) && releases == 3 && get(cg.file) == "max", "kikapcsolva azonnal visszaáll");
        q.setEnabled(true);
        CHECK(waitFor([&] { return Quiet(q).active(); }), "újra bekapcsolva hat");
        CHECK(p.openStream(openDecoder(wav), "Adó") && waitFor([&] { return Quiet(q).str("reason") == "live"; }) && !Quiet(q).active(), "élő folyamnál nem hat: live");
        CHECK(p.open(wav) && waitFor([&] { return Quiet(q).active(); }), "utána a szám újra szól");
    }
    CHECK(holds == releases && get(cg.file) == "max", "a megszűnés is mindent visszaállít (%d / %d)", holds.load(), releases.load());
}

#if defined(__linux__)
static long lockedKb() {
    std::ifstream f("/proc/self/status");
    std::string k;
    long v = 0;
    while (f >> k) {
        if (k == "VmLck:") { f >> v; return v; }
        f.ignore(1000, '\n');
    }
    return -1;
}
#endif

static void testPageLock() {
    std::printf("[3] Rögzítés, ha a motor nem a saját szolgáltatásaként fut\n");
    const std::string wav = makeWav("rovid.wav", 6.0);   // 2,2 MB: a gyári 8 MB-os Linuxos korlátba is belefér
    FakeCgroup cg("cg4", "app-terminal.scope");
    FilePlayer p{ std::make_unique<ClockedOutput>() };
    p.setPreload(true);
    QuietMode q(p, [](bool) {}, std::chrono::milliseconds(200), cg.self.string(), cg.base.string());
    q.setEnabled(true);
    p.open(wav);
    const bool full = waitFor([&] { return Quiet(q).str("memory") == "full"; }, 5000);
    CHECK(full && Quiet(q).str("lockBy") == pagelock::callName() && Quiet(q).num("lockedMb") >= 2, "a hangpuffer és a szám rögzítve: %s", q.json().c_str());
#if defined(__linux__)
    CHECK(lockedKb() >= 2500, "a rendszer szerint is (VmLck %ld kB)", lockedKb());
    p.stop();
    p.open(wav);
    CHECK(waitFor([&] { return Quiet(q).str("memory") == "full"; }), "új hangfolyam: az új puffer is rögzítve");
    q.setEnabled(false);
    CHECK(waitFor([&] { return lockedKb() == 0; }), "kikapcsolva semmi nem marad rögzítve (VmLck %ld kB)", lockedKb());
#endif
    CHECK(!pagelock::lock(nullptr, 100), "érvénytelen terület nem rögzíthető");
}

static void testHolds() {
    std::printf("[4] Háttérmunkák: a magától induló vár, a kézi fut\n");
    const fs::path dir = root() / "zene";
    fs::create_directories(dir);
    for (int i = 0; i < 3; ++i) fs::copy_file(makeWav("rovid.wav", 0.2), dir / ("s" + std::to_string(i) + ".wav"), fs::copy_options::overwrite_existing);
    library::MusicLibrary lib;
    lib.setHold(true);
    lib.setRoots({ dir.string() });
    CHECK(!lib.waitIdle(300) && lib.snapshot()->tracks.empty(), "az induláskori bejárás vár");
    lib.setHold(false);
    CHECK(lib.waitIdle(10000) && lib.snapshot()->tracks.size() == 3, "feloldva végigmegy (%zu szám)", lib.snapshot()->tracks.size());
    lib.setHold(true);
    fs::copy_file(dir / "s0.wav", dir / "s3.wav");
    lib.rescan();
    CHECK(lib.waitIdle(10000) && lib.snapshot()->tracks.size() == 4, "a kézi keresés szüneteltetés alatt is lefut (%zu szám)", lib.snapshot()->tracks.size());
    lib.setRoots({ dir.string() });
    CHECK(lib.waitIdle(10000) && lib.snapshot()->tracks.size() == 4, "a mappák módosítása utáni bejárás is");
    {
        library::MusicLibrary held;
        held.setHold(true);
        held.setRoots({ dir.string() });
    }
    CHECK(true, "a szüneteltetett zenetár leállítása nem akad be");

    std::atomic<int> fetches{0};
    vercheck::Checker c;
    c.setHold(true);
    c.start([&](const std::string&) { ++fetches; return std::string(); }, "1.0.0", std::chrono::hours(6), std::chrono::seconds(0));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));   // nemleges állítás: ennyi idő alatt kérdezne
    CHECK(fetches == 0, "a frissítéskeresés vár");
    c.setHold(false);
    CHECK(waitFor([&] { return fetches == 1; }), "feloldva lefut");
    c.stop();
    vercheck::Checker d;
    d.setHold(true);
    d.start([&](const std::string&) { ++fetches; return std::string(); }, "1.0.0", std::chrono::hours(6), std::chrono::seconds(0));
    d.stop();
    CHECK(fetches == 1, "várakozás közben leállítható");
}

static void testOptions() {
    std::printf("[5] A beállítás mentése\n");
    audioopt::AudioOptions o;
    CHECK(!o.quietPlayback, "alapból ki");
    o.quietPlayback = true;
    json::Value v;
    CHECK(json::parse(audioopt::toJson(o), v) && audioopt::fromJson(v).quietPlayback && !(audioopt::fromJson(v) == audioopt::AudioOptions{}), "mentve és visszaolvasva is be");
    json::Value old;
    CHECK(json::parse("{\"preload\":true}", old) && !audioopt::fromJson(old).quietPlayback, "régi mentésben nincs benne: ki");
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    testSwapGuard();
    testMode();
    testPageLock();
    testHolds();
    testOptions();
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
