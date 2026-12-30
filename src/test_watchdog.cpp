// Beépített hibajelentés, 1. szakasz: őrszem (szívverés), helyi állapotfájl és jelentés, tisztítás, előző futás
// rendellenes vége. A 2026-11-19-i beragadás (a híd szála nem jön ki a hang lehúzásából) itt teszt.
//
// Használat: test_watchdog              (minden csoport)
//            test_watchdog --child <kill|abort|clean> <mappa> <napló>   (belső: a [4] gyermekfolyamata)
// Az AQ_CHECK_SEED környezeti változó (ha van) a tisztítás-teszt véletlen neveit és címeit adja.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "audio_options.hpp"
#include "error_report.hpp"
#include "health_monitor.hpp"
#include "input_permission.hpp"
#include "io_start_guard.hpp"
#include "mini_json.hpp"
#include "queue_watch.hpp"
#include "watchdog.hpp"
#include "ws_bridge.hpp"

// A hangeszköz alapformátumának szöveggé alakítója (1b, P3). A befagyasztott tesztcommitban még nincs meg: akkor a
// helyettesítő üres szöveget ad, és a [7] csoport elbukik.
#if __has_include("device_format.hpp")
#include "device_format.hpp"
#else
namespace aq::devfmt {
inline std::string describe(const uint8_t*, size_t) { return {}; }
}
#endif

#ifdef _WIN32
#include <windows.h>
#include "../windows/common/gui_window.hpp"
#include "../windows/engine/tray.hpp"
#else
#include <csignal>
#include <pwd.h>
#include <unistd.h>
#endif

using namespace ee_analyzer;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); std::printf("\n"); } else { std::printf("  [OK]   " __VA_ARGS__); std::printf("\n"); } std::fflush(stdout); } while (0)

static std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void appendLine(const fs::path& p, const std::string& line) {
    std::ofstream f(p, std::ios::binary | std::ios::app);
    f << line << "\n";
}

static fs::path makeTempDir(const std::string& tag) {
    std::mt19937_64 rng(static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path p = fs::temp_directory_path() / ("aq_wd_" + tag + "_" + std::to_string(rng() % 1000000000ULL));
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

static bool contains(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

static double secondsSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

/** Az állapotfájl beolvasása. A motor átnevezéssel cseréli, és Windowson a csere pillanatában az olvasás üres lehet
 *  (helyben kb. 0,1–0,2%), ezért legfeljebb 1 s-ig újrapróbál. false: ennyi idő alatt sem volt érvényes JSON. */
static bool readState(const fs::path& dir, json::Value& out) {
    const auto t0 = std::chrono::steady_clock::now();
    for (;;) {
        const std::string doc = readFile(dir / "state.json");
        json::Value v;
        if (!doc.empty() && json::parse(doc, v)) { out = std::move(v); return true; }
        if (secondsSince(t0) >= 1.0) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

/** Az állapotfájl „stalls” listája. Ha nem olvasható, az hiba: üres listaként a „nem jelez” ellenőrzések átmennének. */
static bool readStalls(const fs::path& dir, std::vector<json::Value>& out) {
    json::Value v;
    const json::Value* st = readState(dir, v) ? v.get("stalls") : nullptr;
    if (!st || st->type != json::Value::Type::Array) {
        CHECK(false, "az állapotfájl „stalls” listája nem olvasható");
        return false;
    }
    out = st->arr;
    return true;
}

/** Az állapotfájl „stalls” listájában szerepel-e a szál (a fájlból, a motortól függetlenül). */
static bool stateHasStall(const fs::path& dir, const std::string& thread, std::string* labelOut = nullptr) {
    std::vector<json::Value> stalls;
    if (!readStalls(dir, stalls)) return false;
    for (const auto& s : stalls) {
        const json::Value* t = s.get("thread");
        if (t && t->type == json::Value::Type::String && t->str == thread) {
            if (labelOut) {
                const json::Value* l = s.get("label");
                *labelOut = (l && l->type == json::Value::Type::String) ? l->str : std::string();
            }
            return true;
        }
    }
    return false;
}

static std::vector<std::string> stallThreads(const fs::path& dir) {
    std::vector<std::string> out;
    std::vector<json::Value> stalls;
    if (!readStalls(dir, stalls)) return out;
    for (const auto& s : stalls)
        if (const json::Value* t = s.get("thread"); t && t->type == json::Value::Type::String) out.push_back(t->str);
    return out;
}

// ------------------------------------------------------------------------------------------------ [1]
static void testWatchdogBasic() {
    std::printf("[1] Őrszem: a megálló szál jelez (küszöb + 1 s-on belül), a többi nem\n");
    const fs::path dir = makeTempDir("basic");
    const fs::path log = dir / "engine.log";
    aq::wd::Registry reg;
    std::atomic<bool> notExpected{ false };
    std::atomic<bool> stop{ false };

    aq::health::Config c;
    c.dir = dir.string();
    c.logPath = log.string();
    c.version = "0.0.0-test";
    c.platform = "test";
    c.package = "test";
    c.thresholdSec = 1.0;
    c.writeIntervalMs = 200;
    c.registry = &reg;
    aq::health::Monitor mon;
    CHECK(mon.start(c), "az őrszem elindul (saját regiszter, küszöb 1 s)");

    std::chrono::steady_clock::time_point lastBeat{};
    std::atomic<bool> stopped{ false };
    std::thread tStop([&] {
        aq::wd::Heartbeat hb("t-stop", nullptr, &reg);
        for (int i = 0; i < 20; ++i) { hb.beat("teszt: dolgozik"); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        hb.beat("teszt: megallas");
        lastBeat = std::chrono::steady_clock::now();
        stopped = true;
        while (!stop) std::this_thread::sleep_for(std::chrono::milliseconds(10));   // nem ad több szívverést
    });
    std::thread tOk([&] {
        aq::wd::Heartbeat hb("t-ok", nullptr, &reg);
        while (!stop) { hb.beat("teszt: rendben"); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    });
    std::thread tIdle([&] {
        // regisztrált, de most nem várunk tőle szívverést (pl. a kimenet, amíg nem szól): nem jelezhet
        aq::wd::Heartbeat hb("t-idle", &notExpected, &reg);
        hb.beat("teszt: nem kell");
        while (!stop) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });
    while (!stopped) std::this_thread::sleep_for(std::chrono::milliseconds(5));

    double detected = -1.0;
    std::string label;
    while (secondsSince(lastBeat) < 4.0) {
        if (stateHasStall(dir, "t-stop", &label)) { detected = secondsSince(lastBeat); break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("K_METRIC:{\"test\":\"test_watchdog\",\"group\":1,\"detect_s\":%.3f}\n", detected);
    CHECK(detected >= 0.9 && detected <= 2.0, "a megálló szál %.2f s után jelzett (elvárt: 1,0–2,0 s)", detected);
    CHECK(label == "teszt: megallas", "az állapotfájlban az utolsó címke: \"%s\"", label.c_str());
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    const std::vector<std::string> th = stallThreads(dir);
    CHECK(std::count(th.begin(), th.end(), "t-stop") == 1, "a megálló szál egyszer szerepel a listában");
    CHECK(std::count(th.begin(), th.end(), "t-ok") == 0, "a rendesen jelző szál nem jelez");
    CHECK(std::count(th.begin(), th.end(), "t-idle") == 0, "a most nem várt szál nem jelez");
    const std::string logText = readFile(log);
    CHECK(contains(logText, "t-stop") && contains(logText, "teszt: megallas"), "a naplóban: a szál neve és az utolsó címke");

    const aq::report::Report rep = aq::report::build(dir.string(), log.string(), aq::report::ScrubContext{}, "manual", "freeze");
    CHECK(contains(rep.json, "t-stop") && contains(rep.json, "teszt: megallas"), "a jelentés (JSON) tartalmazza a szál nevét és címkéjét");
    CHECK(contains(rep.preview, "t-stop") && contains(rep.preview, "teszt: megallas"), "az előnézet is");
    json::Value rv;
    CHECK(json::parse(rep.json, rv), "a jelentés érvényes JSON");

    // állapotfájl: a kötelező mezők
    json::Value sv;
    const bool parsed = readState(dir, sv);
    CHECK(parsed, "az állapotfájl érvényes JSON");
    if (parsed) {
        CHECK(sv.get("version") && sv.get("platform") && sv.get("package"), "verzió, platform, csomagtípus");
        const json::Value* hb = sv.get("heartbeats");
        CHECK(hb && hb->type == json::Value::Type::Array && hb->arr.size() >= 3, "szívverések listája (3 szál)");
        const json::Value* pr = sv.get("process");
        CHECK(pr && pr->get("cpu_pct") && pr->get("rss_kb"), "CPU- és memóriahasználat");
        const json::Value* ce = sv.get("clean_exit");
        CHECK(ce && ce->type == json::Value::Type::Bool && !ce->b, "futás közben clean_exit = false");
    }
    stop = true;
    tStop.join();
    tOk.join();
    tIdle.join();
    mon.stopClean();
    json::Value sv2;
    CHECK(readState(dir, sv2) && sv2.get("clean_exit") && sv2.get("clean_exit")->b,
          "rendes leállás után clean_exit = true");
    CHECK(!fs::exists(dir / "running"), "rendes leállás után a „fut” jel törölve");
    std::error_code ec;
    fs::remove_all(dir, ec);

    // Korai jelölés: a leállás elején kiírt jel (markClean) után a stopClean már nem ír felül semmit, és kétszer is hívható
    {
        const fs::path dir2 = makeTempDir("clean");
        aq::wd::Registry reg2;
        aq::health::Monitor m2;
        auto c2 = c;
        c2.dir = dir2.string();
        c2.logPath = (dir2 / "engine.log").string();
        c2.registry = &reg2;
        const bool started2 = m2.start(c2);
        CHECK(started2, "a második őrszem elindul");
        if (started2) {
            m2.markClean();
            json::Value s3;
            CHECK(readState(dir2, s3) &&s3.get("clean_exit") && s3.get("clean_exit")->b,
                  "markClean után azonnal clean_exit = true");
            CHECK(!fs::exists(dir2 / "running"), "markClean után a „fut” jel törölve");
            m2.stopClean();
            m2.stopClean();
            json::Value s4;
            CHECK(readState(dir2, s4) &&s4.get("clean_exit") && s4.get("clean_exit")->b,
                  "stopClean után is clean_exit = true");
        }
        fs::remove_all(dir2, ec);
    }

    // Lemezírás csak változáskor (hibajelentés 2026-12-04: 2 s-onkénti írás a háttérben): ugyanaz a részadat újra
    // beküldve nem írja ki az állapotfájlt, a megváltozott azonnal (a rendszeres írás itt 60 s, nem szól közbe)
    {
        const fs::path dir3 = makeTempDir("nochange");
        aq::wd::Registry reg3;
        aq::health::Monitor m3;
        auto c3 = c;
        c3.dir = dir3.string();
        c3.logPath = (dir3 / "engine.log").string();
        c3.registry = &reg3;
        c3.writeIntervalMs = 60000;
        const bool started3 = m3.start(c3);
        CHECK(started3, "a harmadik őrszem elindul");
        if (started3) {
            m3.setSection("engine", "{\"path\":\"PCM 44100\"}");
            m3.setSoundCards("render: teszt");
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            CHECK(contains(readFile(dir3 / "state.json"), "PCM 44100"), "az új részadat azonnal kiíródik");
            fs::remove(dir3 / "state.json", ec);
            m3.setSection("engine", "{\"path\":\"PCM 44100\"}");
            m3.setSoundCards("render: teszt");
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            CHECK(!fs::exists(dir3 / "state.json"), "változatlan részadat: nincs lemezírás");
            m3.setSection("engine", "{\"path\":\"PCM 96000\"}");
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            CHECK(contains(readFile(dir3 / "state.json"), "PCM 96000"), "megváltozott részadat: azonnal kiíródik");
            m3.stopClean();
        }
        fs::remove_all(dir3, ec);
    }
    CHECK(aq::health::Config{}.writeIntervalMs >= 10000, "a rendszeres állapotírás legfeljebb 10 s-onként");
}

// ------------------------------------------------------------------------------------------------ [2]
static void testBridgeStall() {
    std::printf("[2] A 2026-11-19-i hiba mint teszt: a híd szála nem jön ki a hang lehúzásából\n");
    const fs::path dir = makeTempDir("bridge");
    const fs::path log = dir / "engine.log";
    aq::health::Config c;
    c.dir = dir.string();
    c.logPath = log.string();
    c.version = "0.0.0-test";
    c.platform = "test";
    c.package = "test";
    // alapértelmezett küszöb (5 s), a motor globális regisztere (a híd ide jelez)
    aq::health::Monitor mon;
    CHECK(mon.start(c), "az őrszem elindul (alapértelmezett küszöb, globális regiszter)");
    mon.setSection("engine", "{\"path\":\"natív DSD, DSD256, kizárólagos ALSA\",\"device\":\"FiiO BTR7\"}");

    // A hamis hangforrás: élesítés után örökké adatot ad, a hívásból nem tér vissza (a híd ciklusa nem lép ki).
    // A feloldás csak a teszt végén, hogy a híd rendben leállítható legyen.
    std::atomic<bool> armed{ false }, release{ false };
    std::atomic<uint64_t> produced{ 0 };
    BridgeCallbacks cb;
    cb.pullAudio = [&](float* lr, size_t maxFrames) -> size_t {
        if (!armed) return 0;
        while (!release) {
            std::fill_n(lr, maxFrames * 2, 0.0f);
            produced += maxFrames;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return 0;
    };
    cb.sampleRate = [] { return 352800.0; };
    cb.getParams = [] { return transparentParams(); };
    cb.setParams = [](const ParamData&) {};
    WebSocketBridge bridge(27898);   // a kimenő kapcsolatok ideiglenes porttartománya (Linux: 32768–60999) alatt
    const bool started = bridge.start(cb);
    CHECK(started, "a híd elindul (127.0.0.1:27898)");
    if (!started) { mon.stopClean(); return; }
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    CHECK(!stateHasStall(dir, "bridge"), "élesítés előtt a híd nem jelez");

    const auto t0 = std::chrono::steady_clock::now();
    armed = true;
    double detected = -1.0;
    std::string label;
    while (secondsSince(t0) < 12.0) {
        if (stateHasStall(dir, "bridge", &label)) { detected = secondsSince(t0); break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::printf("K_METRIC:{\"test\":\"test_watchdog\",\"group\":2,\"detect_s\":%.3f}\n", detected);
    CHECK(detected >= 4.5 && detected <= 10.0, "az őrszem %.2f s után jelezte a hidat (elvárt: 5–10 s)", detected);
    CHECK(label == "bridge: pullAudio", "az utolsó címke: \"%s\" (elvárt: bridge: pullAudio)", label.c_str());
    CHECK(produced.load() > 0, "a hamis forrás közben folyamatosan adatot adott");

    // A jelentés a beragadt híd mellett, fájlból készül
    const aq::report::Report rep = aq::report::build(dir.string(), log.string(), aq::report::ScrubContext{}, "manual", "freeze");
    CHECK(contains(rep.json, "\"bridge\"") && contains(rep.json, "bridge: pullAudio"), "a jelentésben a szál és a címke");
    CHECK(contains(rep.json, "DSD256") && contains(rep.json, "FiiO BTR7"), "a jelentésben a lejátszási út és a DAC típusa");
    CHECK(contains(rep.json, "\"symptom\":\"freeze\""), "a jelentésben a tünet");
    CHECK(contains(rep.preview, "bridge: pullAudio") && contains(rep.preview, "DSD256"), "az előnézetben is");
    CHECK(contains(readFile(log), "bridge: pullAudio"), "a motor naplójában is");
    const std::vector<std::string> th = stallThreads(dir);
    CHECK(th.size() == 1 && th[0] == "bridge", "csak a híd jelez (%zu bejegyzés)", th.size());

    release = true;
    const auto ts = std::chrono::steady_clock::now();
    bridge.stop();
    CHECK(secondsSince(ts) < 3.0, "feloldás után a híd leáll");
    mon.stopClean();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ------------------------------------------------------------------------------------------------ [3]
static std::string randomWord(std::mt19937& rng, int minLen, int maxLen) {
    std::uniform_int_distribution<int> len(minLen, maxLen), ch(0, 25);
    std::string s;
    const int n = len(rng);
    for (int i = 0; i < n; ++i) s += static_cast<char>('a' + ch(rng));
    return s;
}

static void testScrub(uint32_t seed) {
    std::printf("[3] Tisztítás: felhasználónév, gépnév, otthoni mappa, IPv4/IPv6, MAC, eszköznév (seed %u)\n", seed);
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> b(1, 254), hx(0, 255);
    const std::string user = "u" + randomWord(rng, 6, 9);
    std::string host = "PC-" + randomWord(rng, 5, 8);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    const std::string phone = "Telefon " + randomWord(rng, 4, 7);
    const std::string ip4a = "192.168." + std::to_string(b(rng)) + "." + std::to_string(b(rng));
    const std::string ip4b = "10." + std::to_string(b(rng)) + "." + std::to_string(b(rng)) + "." + std::to_string(b(rng));
    char mac[32], ip6a[64];
    std::snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x", hx(rng), hx(rng), hx(rng), hx(rng), hx(rng), hx(rng));
    std::snprintf(ip6a, sizeof(ip6a), "fe80::%x:%xff:fe%02x:%x", 0x1000 + hx(rng), hx(rng), hx(rng), 0x100 + hx(rng));
    const std::string ip6b = "2001:db8:85a3::8a2e:370:" + std::to_string(1000 + hx(rng));
    std::string macDash = mac;
    std::replace(macDash.begin(), macDash.end(), ':', '-');
    std::transform(macDash.begin(), macDash.end(), macDash.begin(), [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    std::string macBluez = macDash;
    std::replace(macBluez.begin(), macBluez.end(), '-', '_');

    aq::report::ScrubContext ctx;
    ctx.users = { user };
    ctx.hosts = { host };
    ctx.homes = { "/home/" + user, "C:\\Users\\" + user };
    ctx.names = { phone };

    const std::string text =
        "[Lejátszó] Szól: /home/" + user + "/Zene/Album (2020)/01 dal.flac\n"
        "[Zenetár] mappa: ~/Zene/klasszikus\n"
        "[Windows] C:\\Users\\" + user + "\\Music\\a.flac megnyitva\n"
        "[Hálózat] kliens " + ip4a + " és " + ip4b + ":47820, helyi 127.0.0.1\n"
        "[Hálózat] IPv6 " + ip6a + " és [" + ip6b + "]:47820\n"
        "[Bluetooth] eszköz " + mac + " / " + macDash + ", nyelő bluez_output." + macBluez + ".1\n"
        "[Párosítás] párosítva: " + phone + "\n"
        "[mDNS] Aqulify on " + host + ".local, felhasználó: " + user + "\n"
        "12:34:56 DAC: FiiO BTR7, DSD256, natív DSD; verzió 2.6.1; bridge: pullAudio\n";
    const std::string out = aq::report::scrub(text, ctx);
    std::printf("%s", out.c_str());
    CHECK(!contains(out, user), "a felhasználónév nincs a kimenetben");
    std::string lowerOut = out, lowerHost = host;
    std::transform(lowerOut.begin(), lowerOut.end(), lowerOut.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    std::transform(lowerHost.begin(), lowerHost.end(), lowerHost.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    CHECK(!contains(lowerOut, lowerHost), "a gépnév nincs a kimenetben (kis- és nagybetűtől függetlenül)");
    CHECK(!contains(out, "/home/") && !contains(out, "C:\\Users") && !contains(out, "~/Zene") && !contains(out, "01 dal.flac"),
          "az otthoni mappa és a fájlútvonalak nincsenek a kimenetben");
    CHECK(contains(out, "<path>"), "az útvonalak helyén <path>");
    CHECK(!contains(out, ip4a) && !contains(out, ip4b), "az IPv4-címek nincsenek a kimenetben");
    CHECK(!contains(out, ip6a) && !contains(out, ip6b) && !contains(out, "fe80:") && !contains(out, "2001:db8"),
          "az IPv6-címek nincsenek a kimenetben");
    std::string macUpper = mac;
    std::transform(macUpper.begin(), macUpper.end(), macUpper.begin(), [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    CHECK(!contains(out, mac) && !contains(out, macDash) && !contains(out, macBluez) && !contains(out, macUpper),
          "a MAC-címek (: - _ elválasztással) nincsenek a kimenetben");
    CHECK(!contains(out, phone), "a felhasználó által adott eszköznév nincs a kimenetben");
    CHECK(contains(out, "FiiO BTR7") && contains(out, "DSD256") && contains(out, "bridge: pullAudio"),
          "a DAC gyári típusneve, a formátum és a szál címkéje megmarad");
    CHECK(contains(out, "12:34:56") && contains(out, "2.6.1") && contains(out, "127.0.0.1"),
          "az időbélyeg, a verziószám és a helyi visszacsatolási cím megmarad");

    // A tisztítás az előállított jelentés szövegén fut: a naplósorban és az állapotban lévő adat is eltűnik
    const fs::path dir = makeTempDir("scrub");
    const fs::path log = dir / "engine.log";
    appendLine(log, "===== Aqulify motor indul: 2026-11-19 10:00:00 =====");
    appendLine(log, "[Lejátszó] Szól: /home/" + user + "/Zene/a.dsf");
    appendLine(log, "[Hálózat] kliens " + ip4a + " (" + mac + ")");
    {
        std::ofstream f(dir / "state.json", std::ios::binary);
        f << "{\"format\":1,\"version\":\"2.6.1\",\"platform\":\"linux\",\"package\":\"deb\",\"clean_exit\":false,"
             "\"heartbeats\":[],\"stalls\":[],\"process\":{\"cpu_pct\":1.0,\"rss_kb\":1000},"
             "\"sections\":{\"engine\":{\"path\":\"natív DSD, DSD256\",\"host\":\"" + host + "\",\"ip\":\"" + ip6b +
             "\",\"lib\":\"/home/" + user + "/Zene\",\"win\":\"C:\\\\Users\\\\" + user + "\\\\Music\",\"device\":\"FiiO BTR7\"}}}";
    }
    const aq::report::Report rep = aq::report::build(dir.string(), log.string(), ctx, "manual", "noSound");
    for (const std::string* s : { &rep.json, &rep.preview }) {
        CHECK(!contains(*s, user) && !contains(*s, ip4a) && !contains(*s, ip6b) && !contains(*s, mac) && !contains(*s, host),
              "jelentés (%s): nincs benne név, cím, útvonal", s == &rep.json ? "JSON" : "előnézet");
        CHECK(contains(*s, "FiiO BTR7") && contains(*s, "DSD256"), "jelentés (%s): a DAC típusa és a formátum megmarad",
              s == &rep.json ? "JSON" : "előnézet");
    }
    json::Value rv;
    CHECK(json::parse(rep.json, rv), "a tisztított jelentés érvényes JSON");

    // A valódi felhasználónév, gépnév és otthoni mappa (a rendszerből) is eltűnik
    const aq::report::ScrubContext sys = aq::report::systemScrubContext();
    std::string real;
    for (const auto& u : sys.users) real += "user " + u + " ";
    for (const auto& h : sys.hosts) real += "host " + h + " ";
    for (const auto& h : sys.homes) real += "home " + h + "/x.txt ";
    const std::string realOut = aq::report::scrub(real, sys);
    bool anyLeft = false;
    for (const auto& u : sys.users) if (u.size() >= 3 && contains(realOut, u)) anyLeft = true;
    for (const auto& h : sys.hosts) if (h.size() >= 3 && contains(realOut, h)) anyLeft = true;
    for (const auto& h : sys.homes) if (contains(realOut, h)) anyLeft = true;
    // A program szándékosan csak a legalább 3 karakteres felhasználóneveket gyűjti; rövid (1–2 betűs) névnél a users
    // üres marad, de az otthoni mappa ismert. Hosszabb névnél mindkettő kötelező.
    bool hasLongUser = false;
    for (const char* e : { "USER", "LOGNAME", "USERNAME" })
        if (const char* v = std::getenv(e); v && std::strlen(v) >= 3) hasLongUser = true;
#ifndef _WIN32
    if (const passwd* pw = getpwuid(getuid())) {
        if (pw->pw_name && std::strlen(pw->pw_name) >= 3) hasLongUser = true;
        if (pw->pw_gecos && *pw->pw_gecos) {
            std::string full = pw->pw_gecos;
            full = full.substr(0, full.find(','));
            if (full.size() >= 3) hasLongUser = true;
        }
    }
#endif
    if (hasLongUser) {
        CHECK(!sys.users.empty() && !sys.homes.empty(), "a rendszer felhasználóneve és otthoni mappája ismert (%zu / %zu)",
              sys.users.size(), sys.homes.size());
    } else {
        CHECK(sys.users.empty() && !sys.homes.empty(),
              "rövid felhasználónév szándékosan kimarad, az otthoni mappa ismert (%zu / %zu)",
              sys.users.size(), sys.homes.size());
    }
    CHECK(!anyLeft, "a valódi felhasználónév, gépnév és otthoni mappa nincs a kimenetben");

    // A párosított eszközök neve a remote.json-ból
    const std::vector<std::string> names = aq::report::namesFromJson(
        "{\"enabled\":true,\"devices\":[{\"id\":\"1\",\"name\":\"" + phone + "\",\"hash\":\"x\"},{\"id\":\"2\",\"name\":\"Tablet\"}]}");
    CHECK(std::find(names.begin(), names.end(), phone) != names.end() && names.size() == 2, "a párosított eszközök nevei (%zu)", names.size());
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ------------------------------------------------------------------------------------------------ [4]
#ifdef _WIN32
// Valódi összeomlások a gyermekfolyamatban (a [15] csoport); a rekurzió és az írás szándékos
template <int Depth>
__attribute__((noinline)) static int overflowStack(volatile char* prev) {
    volatile char frame[600];
    frame[0] = prev ? prev[0] : 1;
    const int r = overflowStack<Depth>(frame);
    return r + frame[0];
}

__attribute__((noinline)) static void writeBadAddress() {
    *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(8)) = 1;
}

/** Felülírt mutató utánzata: a címben szöveg áll ("Kovacs"), oda nem mutat memória. A kezelő nem írhatja ki. */
__attribute__((noinline)) static int readTextAddress() {
    return *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(0x0000736361766F4BULL));
}

/** Lefoglalt, de tiltott memória olvasása: a cím itt kiírható. */
__attribute__((noinline)) static int readForbiddenPage(const std::string& log) {
    void* p = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    char b[64];
    std::snprintf(b, sizeof(b), "[Gyermek] lap 0x%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(p)));
    appendLine(log, b);
    return *static_cast<volatile int*>(p);
}

/** Idegen kezelő utánzata: betelt veremnél 12 KB vermet használ el, mielőtt a miénk sorra kerül. */
static LONG WINAPI stackHungryHandler(EXCEPTION_POINTERS* ep) {
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW) {
        volatile char used[12 * 1024];
        asm volatile("" : : "r"(used) : "memory");   // a cím kikerül: a fordító nem zsugoríthatja a tömböt
        for (int i = static_cast<int>(sizeof(used)) - 1; i >= 0; i -= 256) used[i] = 1;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/** A betöltött modul címtartománya a naplóba: a szülő ehhez méri a crash.txt címét. */
static void logModuleRange(const std::string& log, const wchar_t* name) {
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(name));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    char b[96];
    std::snprintf(b, sizeof(b), "[Gyermek] modul %llx %llx", static_cast<unsigned long long>(base),
                  static_cast<unsigned long long>(base + nt->OptionalHeader.SizeOfImage));
    appendLine(log, b);
}

static void crashNow(const std::string& mode, const std::string& log) {
    logModuleRange(log, mode == "crash-heap" ? L"ntdll.dll" : nullptr);
    if (mode == "crash-av") {
        writeBadAddress();
    } else if (mode == "crash-av-thread") {
        std::thread([] {
            aq::wd::Heartbeat hb("t-writer");
            hb.beat("t-writer: loop");
            writeBadAddress();
        }).join();
    } else if (mode == "crash-av-text") {
        appendLine(log, std::to_string(readTextAddress()));
    } else if (mode == "crash-av-page") {
        appendLine(log, std::to_string(readForbiddenPage(log)));
    } else if (mode == "crash-wild") {
        void (*volatile nowhere)() = reinterpret_cast<void (*)()>(static_cast<uintptr_t>(0x10));
        nowhere();
    } else if (mode == "crash-stack-main") {
        overflowStack<0>(nullptr);
    } else if (mode == "crash-stack-thread" || mode == "crash-stack-tight") {
        if (mode == "crash-stack-tight") AddVectoredExceptionHandler(1, &stackHungryHandler);
        std::thread([] {
            aq::wd::Heartbeat hb("t-overflow");   // ahogy a motor szálai: ettől van tartalék verem
            hb.beat("t-overflow: loop");
            overflowStack<1>(nullptr);
        }).join();
    } else if (mode == "crash-heap") {
        const HANDLE heap = GetProcessHeap();
        auto* p = static_cast<volatile char*>(HeapAlloc(heap, 0, 5000));
        for (int i = 1; i <= 16; ++i) p[-i] = static_cast<char>(0xCC);   // a blokk fejléce felülírva
        HeapFree(heap, 0, const_cast<char*>(p));
    } else if (mode == "crash-failfast") {
        __fastfail(7);   // FAST_FAIL_FATAL_APP_EXIT
    }
}
#endif

static int runChild(const std::string& mode, const std::string& dir, const std::string& log) {
#ifdef _WIN32
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    appendLine(log, "===== Aqulify motor indul: gyermek =====");
    aq::health::Config c;
    c.dir = dir;
    c.logPath = log;
    c.version = "0.0.0-test";
    c.platform = "test";
    c.package = "test";
    c.crashHandlers = (mode == "abort" || mode == "segv" || mode.rfind("crash-", 0) == 0);
    aq::health::Monitor mon;
    if (!mon.start(c)) return 3;
    // Egy soha nem jelző (lastNs == 0) és egy aktív szál a crash.txt age_ms=-1 ellenőrzéséhez
    std::atomic<bool> idleExpected{ false };
    aq::wd::Heartbeat hbNever("never-beat", &idleExpected);
    hbNever.setLabel("never-beat: init");
    mon.setSection("engine", "{\"path\":\"PCM 44100\"}");
    appendLine(log, "[Gyermek] utolsó sor a leállás előtt (" + mode + ")");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if (mode == "kill") {
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 137);
#else
        kill(getpid(), SIGKILL);
#endif
    } else if (mode == "abort") {
        std::abort();
    } else if (mode == "clean") {
        mon.stopClean();
        return 0;
    }
#ifndef _WIN32
    else if (mode == "segv") {
        std::thread([] {
            aq::wd::Heartbeat hb("t-writer");
            hb.beat("t-writer: loop");
            *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(8)) = 1;
        }).join();
    }
#endif
#ifdef _WIN32
    crashNow(mode, log);
#endif
    return 4;
}

static int spawnChild(const std::string& self, const std::string& mode, const fs::path& dir, const fs::path& log) {
    std::string cmd = "\"" + self + "\" --child " + mode + " \"" + dir.string() + "\" \"" + log.string() + "\"";
#ifdef _WIN32
    cmd = "\"" + cmd + "\"";   // cmd /c: a teljes parancssor idézőjelben
#else
    cmd += " >/dev/null 2>&1";
#endif
    return std::system(cmd.c_str());
}

static void startNext(const fs::path& dir, const fs::path& log, bool enabled, bool& abnormal, std::string& report) {
    appendLine(log, "===== Aqulify motor indul: következő =====");
    appendLine(log, "[Következő] ez már az új futás sora");
    aq::health::Config c;
    c.dir = dir.string();
    c.logPath = log.string();
    c.version = "0.0.0-test";
    c.platform = "test";
    c.package = "test";
    c.enabled = enabled;
    aq::health::Monitor mon;
    mon.start(c);
    abnormal = mon.previousRunAbnormal();
    report = readFile(mon.previousReportPath());
    mon.stopClean();
}

static void testAbnormalEnd(const std::string& self) {
    std::printf("[4] Előző futás rendellenes vége: SIGKILL / abort() után jelentés, rendes leállás után nem\n");
    const fs::path dir = makeTempDir("abnormal");
    const fs::path log = dir / "engine.log";
    bool abnormal = false;
    std::string rep;

    spawnChild(self, "kill", dir, log);
    CHECK(fs::exists(dir / "running"), "a megölt gyermek után a „fut” jel megmaradt");
    startNext(dir, log, false, abnormal, rep);
    CHECK(abnormal, "a következő indítás rendellenes előző futást lát (kill)");
    CHECK(contains(rep, "previous_abnormal") && contains(rep, "utolsó sor a leállás előtt (kill)"),
          "a jelentésben: rendellenes vég és a napló utolsó sora");
    CHECK(!contains(rep, "ez már az új futás sora"), "a jelentésben nincs az új futás naplója");
    CHECK(contains(rep, "PCM 44100"), "a jelentésben az előző futás állapota");
    CHECK(fs::exists(dir / "previous-run.txt"), "olvasható előnézet is készült (previous-run.txt)");

    // Kikapcsolt beállítás: a következő rendes indításkor törlődik
    startNext(dir, log, false, abnormal, rep);
    CHECK(!abnormal, "rendes leállás után a következő indítás nem lát rendellenes futást");
    CHECK(!fs::exists(dir / "previous-run.json") && !fs::exists(dir / "previous-run.txt"),
          "kikapcsolt beállításnál a jelentés a következő rendes indításkor törlődik");

    spawnChild(self, "abort", dir, log);
    startNext(dir, log, true, abnormal, rep);
    CHECK(abnormal, "a következő indítás rendellenes előző futást lát (abort)");
    CHECK(contains(rep, "AQ_CRASH") && contains(rep, "SIGABRT"), "a jelentésben az összeomlás jele (SIGABRT, a kezelő írta)");
    CHECK(contains(rep, "thread=never-beat label=never-beat: init age_ms=-1"),
          "soha nem jelző szál (lastNs==0) age_ms=-1 értékkel jelenik meg a crash.txt-ben (nem age_ms=0)");
    CHECK(contains(rep, "utolsó sor a leállás előtt (abort)"), "és a napló utolsó sora");
#ifndef _WIN32
    spawnChild(self, "segv", dir, log);
    startNext(dir, log, true, abnormal, rep);
    CHECK(contains(rep, "AQ_CRASH signal=11 (SIGSEGV) at=0x8 crashed=t-writer"), "a jelben a hibás cím és az összeomlott szál neve");
#endif
    // Bekapcsolt beállítás: a jelentés megmarad (a küldés a 3. szakasz)
    startNext(dir, log, true, abnormal, rep);
    CHECK(!abnormal && fs::exists(dir / "previous-run.json"), "bekapcsolt beállításnál a jelentés megmarad a küldésig");

    const int rc = spawnChild(self, "clean", dir, log);
    CHECK(rc == 0, "a gyermek rendben leállt (kód: %d)", rc);
    CHECK(!fs::exists(dir / "running"), "rendes leállás után nincs „fut” jel");
    startNext(dir, log, false, abnormal, rep);
    CHECK(!abnormal, "rendes leállás után nincs „előző rendellenes futás” jelentés");
    CHECK(!fs::exists(dir / "previous-run.json"), "és a régi jelentés (kikapcsolt beállítás) törlődött");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ------------------------------------------------------------------------------------------------ [5]
static void testSetting() {
    std::printf("[5] A beállítás (errorReports) alapból ki, JSON-ban oda-vissza\n");
    audioopt::AudioOptions o;
    CHECK(!o.errorReports, "alapértéke: ki");
    const std::string j = audioopt::toJson(o);
    CHECK(contains(j, "\"errorReports\":false"), "a JSON-ban: \"errorReports\":false");
    json::Value v;
    json::parse("{\"errorReports\":true}", v);
    const audioopt::AudioOptions on = audioopt::fromJson(v, o);
    CHECK(on.errorReports && !(on == o), "bekapcsolva beolvasható, és az összehasonlítás látja");
    json::Value bad;
    json::parse("{\"errorReports\":\"igen\"}", bad);
    CHECK(!audioopt::fromJson(bad, o).errorReports, "nem logikai érték: marad ki");
}

// ------------------------------------------------------------------------------------------------ [6]
static void testScrubKernelVersion() {
    std::printf("[6] Tisztítás: a négyrészes kernelverzió nem IP-cím, a valódi címek továbbra is eltűnnek\n");
    const aq::report::ScrubContext ctx;
    const std::string text =
        "[Rendszer] Linux 6.6.87.2-microsoft-standard-WSL2 x86_64\n"
        "[Hálózat] kliens 192.168.1.23 csatlakozott\n"
        "[Hálózat] távoli cél 10.0.0.5:47820\n"
        "[Hálózat] utolsó kliens: 192.168.1.23.\n"
        "[Hálózat] a 192.168.1.23-hoz csatlakozik\n"
        "[Híd] felület: ws://127.0.0.1:47899\n";
    const std::string out = aq::report::scrub(text, ctx);
    std::printf("%s", out.c_str());
    CHECK(contains(out, "6.6.87.2-microsoft-standard-WSL2"), "a kernelverzió (6.6.87.2-microsoft-standard-WSL2) megmarad");
    CHECK(!contains(out, "192.168.1.23"), "a 192.168.1.23 eltűnik (mondat közben, mondatvégi ponttal és -hoz raggal is)");
    CHECK(!contains(out, "10.0.0.5"), "a 10.0.0.5:47820 címe eltűnik");
    CHECK(contains(out, "<ip>:47820") && contains(out, "<ip>.") && contains(out, "<ip>-hoz"),
          "a helyükön <ip> (a port, a mondatvégi pont és a rag megmarad)");
    CHECK(contains(out, "ws://127.0.0.1:47899"), "a helyi visszacsatolási cím (ws://127.0.0.1:47899) megmarad");
    const std::string remote = aq::report::scrub("[Híd] távoli: ws://192.168.1.23:47820/ws\n", ctx);
    CHECK(!contains(remote, "192.168.1.23"), "nem helyi ws:// cím eltűnik (%s)", remote.c_str());
}

// ------------------------------------------------------------------------------------------------ [7]
static std::vector<uint8_t> hexBytes(const char* hex) {
    std::vector<uint8_t> out;
    std::istringstream in(hex);
    std::string tok;
    while (in >> tok) out.push_back(static_cast<uint8_t>(std::strtoul(tok.c_str(), nullptr, 16)));
    return out;
}

static void testDeviceFormat() {
    std::printf("[7] A hangeszköz alapformátuma (WAVEFORMATEX / WAVEFORMATEXTENSIBLE bájtsor) szövegként\n");
    struct Case { const char* name; const char* hex; const char* want; };
    // Az első négy minta a Windows regisztrációs adatbázisából (MMDevices\Audio\Render\{…}\Properties,
    // {f19f064d-082c-4e27-bc73-6882a1bb8e4c},0): 8 bájtos fejléc (VT_BLOB) + WAVEFORMATEXTENSIBLE.
    const Case cases[] = {
        { "48 kHz, 24 bit 32 bites tárolóban, sztereó, PCM (fejléccel)",
          "41 00 00 00 01 00 00 00 fe ff 02 00 80 bb 00 00 00 dc 05 00 08 00 20 00 16 00 18 00 03 00 00 00 "
          "01 00 00 00 00 00 10 00 80 00 00 aa 00 38 9b 71",
          "48000 Hz, 24 bit (32-bit container), 2 ch, PCM" },
        { "44,1 kHz, 16 bit, sztereó, PCM (fejléccel)",
          "41 00 00 00 01 00 00 00 fe ff 02 00 44 ac 00 00 10 b1 02 00 04 00 10 00 16 00 10 00 03 00 00 00 "
          "01 00 00 00 00 00 10 00 80 00 00 aa 00 38 9b 71",
          "44100 Hz, 16 bit, 2 ch, PCM" },
        { "48 kHz, 24 bit 24 bites tárolóban (fejléccel)",
          "41 00 00 00 01 00 00 00 fe ff 02 00 80 bb 00 00 00 65 04 00 06 00 18 00 16 00 18 00 03 00 00 00 "
          "01 00 00 00 00 00 10 00 80 00 00 aa 00 38 9b 71",
          "48000 Hz, 24 bit, 2 ch, PCM" },
        { "8 kHz, 16 bit, monó (fejléccel)",
          "41 00 00 00 01 00 00 00 fe ff 01 00 40 1f 00 00 80 3e 00 00 02 00 10 00 16 00 10 00 04 00 00 00 "
          "01 00 00 00 00 00 10 00 80 00 00 aa 00 38 9b 71",
          "8000 Hz, 16 bit, 1 ch, PCM" },
        { "192 kHz, 32 bit lebegőpontos, WAVEFORMATEXTENSIBLE fejléc nélkül",
          "fe ff 02 00 00 ee 02 00 00 70 17 00 08 00 20 00 16 00 20 00 03 00 00 00 "
          "03 00 00 00 00 00 10 00 80 00 00 aa 00 38 9b 71",
          "192000 Hz, 32 bit, 2 ch, float" },
        { "96 kHz, 32 bit lebegőpontos, egyszerű WAVEFORMATEX (18 bájt)",
          "03 00 02 00 00 77 01 00 00 b8 0b 00 08 00 20 00 00 00",
          "96000 Hz, 32 bit, 2 ch, float" },
        { "csonka bájtsor (a fejléc után 12 bájt)",
          "41 00 00 00 01 00 00 00 fe ff 02 00 80 bb 00 00 00 dc 05 00",
          "" },
        { "csonka WAVEFORMATEXTENSIBLE (a kiterjesztés hiányzik)",
          "41 00 00 00 01 00 00 00 fe ff 02 00 80 bb 00 00 00 dc 05 00 08 00 20 00 16 00 18 00",
          "" },
        { "0 csatorna: érvénytelen",
          "01 00 00 00 80 bb 00 00 00 00 00 00 04 00 10 00 00 00",
          "" },
    };
    for (const Case& c : cases) {
        const std::vector<uint8_t> b = hexBytes(c.hex);
        const std::string got = aq::devfmt::describe(b.data(), b.size());
        CHECK(got == c.want, "%s: \"%s\" (elvárt: \"%s\")", c.name, got.c_str(), c.want);
    }
    CHECK(aq::devfmt::describe(nullptr, 0).empty(), "üres bemenet: üres szöveg");
}

// ------------------------------------------------------------------------------------------------ [8]
static void testCleanExitPaths() {
    std::printf("[8] Tiszta leállási utak: párhuzamos markClean() és Windows tálca/munkamenet-vége üzenetek\n");
    std::error_code ec;

    // 8a. Több szálról egyidejűleg hívott markClean() + stopClean() (pl. konzol-vezérlő / WS-híd + fő szál)
    {
        const fs::path dir = makeTempDir("clean_mt");
        aq::wd::Registry reg;
        aq::health::Monitor mon;
        aq::health::Config c;
        c.dir = dir.string();
        c.logPath = (dir / "engine.log").string();
        c.version = "0.0.0-test";
        c.platform = "test";
        c.package = "test";
        c.registry = &reg;
        CHECK(mon.start(c), "párhuzamos teszt: őrszem elindul");
        std::vector<std::thread> ths;
        for (int i = 0; i < 4; ++i) {
            ths.emplace_back([&, i] {
                if (i % 2 == 0) mon.markClean();
                else mon.stopClean();
            });
        }
        for (auto& t : ths) t.join();
        mon.stopClean();
        json::Value sv;
        CHECK(readState(dir, sv) && sv.get("clean_exit") && sv.get("clean_exit")->b,
              "párhuzamos markClean/stopClean után clean_exit = true");
        CHECK(!fs::exists(dir / "running"), "párhuzamos markClean/stopClean után a „fut” jel törölve");
        bool abnormal = true;
        std::string rep;
        startNext(dir, dir / "engine.log", false, abnormal, rep);
        CHECK(!abnormal, "párhuzamos markClean után a következő indítás nem lát rendellenes véget");
        fs::remove_all(dir, ec);
    }

#ifdef _WIN32
    // 8b. Valódi Win32 TrayApp: WM_QUERYENDSESSION + WM_ENDSESSION, WM_CLOSE és kCmdExit
    int trayExits = 0;   // a felület bezárása: csak a „Kilépés” menüpontra
    auto runTrayCase = [&](const char* tag, const wchar_t* cls, auto sendExit) {
        const fs::path dir = makeTempDir(tag);
        aq::wd::Registry reg;
        aq::health::Monitor mon;
        aq::health::Config c;
        c.dir = dir.string();
        c.logPath = (dir / "engine.log").string();
        c.version = "0.0.0-test";
        c.platform = "windows";
        c.package = "setup";
        c.registry = &reg;
        CHECK(mon.start(c), "%s: őrszem elindul", tag);
        int endSessions = 0;
        int quits = 0;
        int queries = 0;
        int cancels = 0;
        trayExits = 0;
        ee_analyzer::win::TrayApp::Callbacks tcb;
        tcb.onTrayExit = [&] { trayExits += quits == 1 ? 1 : 100; };   // a „rendben leállt” jel után
        tcb.onQuit = [&] { ++quits; mon.markClean(); };
        tcb.onQueryEndSession = [&] { ++queries; mon.markShutdownPending(); };
        tcb.onCancelEndSession = [&] { ++cancels; mon.cancelShutdownPending(); };
        tcb.onEndSession = [&] { ++endSessions; mon.markClean(); };
        ee_analyzer::win::TrayApp tray(tcb);
        CHECK(tray.create(GetModuleHandleW(nullptr), cls, false), "%s: rejtett tálcaablak létrejön", tag);
        if (tray.hwnd()) {
            sendExit(tray.hwnd(), dir, queries, cancels, endSessions, quits);
            // Ürítjük a WM_QUIT-et a szál üzenetsorából, hogy a következő eset tiszta lappal induljon
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
        }
        json::Value sv;
        CHECK(readState(dir, sv) && sv.get("clean_exit") && sv.get("clean_exit")->b,
              "%s: azonnal clean_exit = true (a Windows/telepítő kilövése előtt)", tag);
        CHECK(!fs::exists(dir / "running"), "%s: a „fut” jel azonnal törölve", tag);
        mon.stop();   // szándékosan NEM stopClean(): a már kiírt állapot önmagában is tiszta kell legyen
        if (tray.hwnd() && IsWindow(tray.hwnd())) {
            DestroyWindow(tray.hwnd());
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
        }
        bool abnormal = true;
        std::string rep;
        startNext(dir, dir / "engine.log", false, abnormal, rep);
        CHECK(!abnormal, "%s: a következő indítás nem lát rendellenes véget", tag);
        fs::remove_all(dir, ec);
    };

    runTrayCase("win_endsession", L"AqulifyTestTrayEndSession",
                [&](HWND h, const fs::path& dir, int& queries, int& cancels, int& endSessions, int& quits) {
        const LRESULT q = SendMessageW(h, WM_QUERYENDSESSION, 0, 0);
        CHECK(q == TRUE && queries == 1, "WM_QUERYENDSESSION válasza TRUE és hívja az onQueryEndSession-t (%d)", queries);
        json::Value svq;
        CHECK(readState(dir, svq) &&svq.get("clean_exit") && svq.get("clean_exit")->b &&
                  !fs::exists(dir / "running"),
              "WM_QUERYENDSESSION után már azonnal clean_exit = true és a „fut” jel törölve");
        // Megszakított leállítás (wParam = FALSE): ne zárja be, és állítsa vissza a futás-jelet
        SendMessageW(h, WM_ENDSESSION, FALSE, 0);
        json::Value svc;
        CHECK(cancels == 1 && endSessions == 0 && quits == 0 && IsWindow(h),
              "WM_ENDSESSION(FALSE) megszakítja a leállást és nem zárja be az ablakot (%d)", cancels);
        CHECK(fs::exists(dir / "running") && readState(dir, svc) &&
                  svc.get("clean_exit") && !svc.get("clean_exit")->b,
              "WM_ENDSESSION(FALSE) után a „fut” jel és clean_exit = false visszaáll");
        // Valódi leállítás / kijelentkezés (wParam = TRUE)
        SendMessageW(h, WM_QUERYENDSESSION, 0, 0);
        SendMessageW(h, WM_ENDSESSION, TRUE, 0);
        CHECK(endSessions == 1, "WM_ENDSESSION(TRUE) pontosan egyszer hívja az onEndSession-t (%d)", endSessions);
        CHECK(!IsWindow(h), "WM_ENDSESSION(TRUE) bezárja az ablakot");
        CHECK(trayExits == 0, "a Windows leállítása nem kéri a felület bezárását (%d)", trayExits);
    });

    runTrayCase("win_query_only", L"AqulifyTestTrayQueryOnly",
                [&](HWND h, const fs::path&, int& queries, int& cancels, int& endSessions, int& quits) {
        // Csak WM_QUERYENDSESSION érkezik, majd a Windows WM_ENDSESSION nélkül kilövi a folyamatot
        const LRESULT q = SendMessageW(h, WM_QUERYENDSESSION, 0, 0);
        CHECK(q == TRUE && queries == 1 && cancels == 0 && endSessions == 0 && quits == 0,
              "csak WM_QUERYENDSESSION esetén is lefut a korai mentés");
    });

    runTrayCase("win_wmclose", L"AqulifyTestTrayClose",
                [&](HWND h, const fs::path&, int&, int&, int&, int& quits) {
        SendMessageW(h, WM_CLOSE, 0, 0);
        CHECK(quits == 1, "WM_CLOSE pontosan egyszer hívja az onQuit-et (%d)", quits);
        CHECK(!IsWindow(h), "WM_CLOSE bezárja az ablakot");
        CHECK(trayExits == 0, "WM_CLOSE (telepítő, frissítő, felület) nem kéri a felület bezárását (%d)", trayExits);
    });

    runTrayCase("win_cmdexit", L"AqulifyTestTrayExit",
                [&](HWND h, const fs::path&, int&, int&, int&, int& quits) {
        SendMessageW(h, WM_COMMAND, ee_analyzer::win::TrayApp::kCmdExit, 0);
        CHECK(quits == 1, "tálca Kilépés (kCmdExit) pontosan egyszer hívja az onQuit-et (%d)", quits);
        CHECK(!IsWindow(h), "tálca Kilépés bezárja az ablakot");
        CHECK(trayExits == 1, "tálca Kilépés egyszer kéri a felület bezárását, a tiszta leállás jele után (%d)", trayExits);
    });

    // 8b/2. A felület bezárása kilépéskor, valódi ablakokkal, saját ablakosztállyal (a telepített Aqulify ablakát nem érinti)
    {
        namespace w = ee_analyzer::win;
        static std::atomic<int> asked{ 0 };
        static std::atomic<bool> obeys{ true };
        std::atomic<HWND> gui{ nullptr }, other{ nullptr };
        std::atomic<bool> ready{ false };
        const wchar_t* cls = L"AqulifyTestGuiWnd";
        std::thread t([&] {
            WNDCLASSW wc{};
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = cls;
            wc.lpfnWndProc = [](HWND h, UINT m, WPARAM wp, LPARAM lp) -> LRESULT {
                if (m == w::guiExitMessage()) {
                    ++asked;
                    if (obeys) SetTimer(h, 1, 50, nullptr);   // a lap mentése
                    return 0;
                }
                if (m == WM_TIMER) { DestroyWindow(h); return 0; }
                return DefWindowProcW(h, m, wp, lp);
            };
            RegisterClassW(&wc);
            gui = CreateWindowW(cls, L"Aqulify 9.9.9", WS_OVERLAPPEDWINDOW, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
            other = CreateWindowW(cls, L"Másik program", WS_OVERLAPPEDWINDOW, 0, 0, 10, 10, nullptr, nullptr, wc.hInstance, nullptr);
            ready = true;
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
            if (IsWindow(gui)) DestroyWindow(gui);
            DestroyWindow(other);
        });
        while (!ready) Sleep(5);
        obeys = false;
        ULONGLONG t0 = GetTickCount64();
        int n = w::closeGuiForExit(300, cls);
        ULONGLONG ms = GetTickCount64() - t0;
        CHECK(n == 1 && asked == 1 && IsWindow(gui), "csak az Aqulify című ablak kap üzenetet (%d, %d)", n, asked.load());
        CHECK(ms >= 280 && ms < 5000, "a nem záruló ablakra csak a határidőig vár (%llu ms)", static_cast<unsigned long long>(ms));
        obeys = true;
        t0 = GetTickCount64();
        n = w::closeGuiForExit(20000, cls);
        ms = GetTickCount64() - t0;
        CHECK(n == 1 && !IsWindow(gui) && ms < 15000, "megvárja, hogy az ablak mentsen és bezáruljon (%llu ms)", static_cast<unsigned long long>(ms));
        CHECK(IsWindow(other) && w::closeGuiForExit(20000, cls) == 0, "nyitott felület nélkül nem vár, a másik ablak marad");
        PostThreadMessageW(GetThreadId(t.native_handle()), WM_QUIT, 0, 0);
        t.join();
    }

    // 8c. Alvás / ébredés üzenetek a valódi TrayApp ablakon: alvásonként egy leállítás és egy újraindítás
    {
        int suspends = 0;
        int resumes = 0;
        ee_analyzer::win::TrayApp::Callbacks tcb;
        tcb.onSuspend = [&] { ++suspends; };
        tcb.onResume = [&] { ++resumes; };
        ee_analyzer::win::TrayApp tray(tcb);
        CHECK(tray.create(GetModuleHandleW(nullptr), L"AqulifyTestTrayPower", false), "alvás-próba: rejtett tálcaablak");
        if (HWND h = tray.hwnd()) {
            SendMessageW(h, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
            CHECK(suspends == 0 && resumes == 0, "ébredés-jelzés alvás nélkül nem indít újra semmit (%d)", resumes);
            const LRESULT r = SendMessageW(h, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
            SendMessageW(h, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
            CHECK(r == TRUE && suspends == 1 && resumes == 0, "ismételt alvás-jelzés: egy leállítás (%d)", suspends);
            SendMessageW(h, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
            SendMessageW(h, WM_POWERBROADCAST, PBT_APMRESUMESUSPEND, 0);
            CHECK(suspends == 1 && resumes == 1, "a két ébredés-jelzés együtt egy újraindítás (%d)", resumes);
            SendMessageW(h, WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
            SendMessageW(h, WM_POWERBROADCAST, PBT_APMRESUMESUSPEND, 0);
            CHECK(suspends == 2 && resumes == 2, "a következő alvás ugyanígy lefut (%d, %d)", suspends, resumes);
            DestroyWindow(h);
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
        }
    }
#endif
}

// ------------------------------------------------------------------------------------------------ [9]
static void testPrivacyBridgeDmiUsb() {
    std::printf("[9] Adatvédelem: [WS Bridge] eszköznevek, DMI-lánc, USB-útvonal és negatív esetek\n");
    const aq::report::ScrubContext ctx;

    // 8a. [WS Bridge] eszköznevek (mintaalapon, üres ctx.names mellett is, sima és JSON módban)
    const std::string bridgeText =
        "[WS Bridge] Új eszköz párosítva: Teszttelefon\n"
        "[WS Bridge] Távoli eszköz csatlakozott: Teszttelefon\n"
        "[WS Bridge] Távoli eszköz csatlakozott Bluetoothon: PX12345AB\n"
        "[WS Bridge] Távoli eszköz jóváhagyva és csatlakozott: PX12345AB\n"
        "[WS Bridge] Távoli eszköz lecsatlakozott: Teszttelefon (close keret).\n"
        "[WS Bridge] Párosítási kérelem: PX12345AB (192.168.1.23, req_12345678)\n"
        "[WS Bridge] 2 korábbi párosítás lecserélve: Teszttelefon\n";
    const std::string bridgeOut = aq::report::scrub(bridgeText, ctx, false);
    CHECK(!contains(bridgeOut, "Teszttelefon") && !contains(bridgeOut, "PX12345AB") && !contains(bridgeOut, "192.168.1.23"),
          "[WS Bridge] eszköznevek és IP eltűnnek (sima szöveg)");
    CHECK(contains(bridgeOut, "[WS Bridge] Új eszköz párosítva: <name>") &&
          contains(bridgeOut, "[WS Bridge] Távoli eszköz csatlakozott: <name>") &&
          contains(bridgeOut, "[WS Bridge] Távoli eszköz csatlakozott Bluetoothon: <name>") &&
          contains(bridgeOut, "[WS Bridge] Távoli eszköz jóváhagyva és csatlakozott: <name>") &&
          contains(bridgeOut, "[WS Bridge] Távoli eszköz lecsatlakozott: <name> (close keret).") &&
          contains(bridgeOut, "[WS Bridge] Párosítási kérelem: <name> (<ip>, req_12345678)") &&
          contains(bridgeOut, "[WS Bridge] 2 korábbi párosítás lecserélve: <name>"),
          "[WS Bridge] mind a 7 naplóminta pontosan <name>-re cserélődik");

    const std::string bridgeJson = "{\"log\":[\"[WS Bridge] Távoli eszköz csatlakozott: Teszttelefon\",\"[WS Bridge] Távoli eszköz lecsatlakozott: PX12345AB (kapcsolat bontva).\"]}";
    const std::string bridgeJsonOut = aq::report::scrub(bridgeJson, ctx, true);
    json::Value parsed;
    CHECK(json::parse(bridgeJsonOut, parsed), "JSON módban tisztított [WS Bridge] napló érvényes JSON");
    CHECK(!contains(bridgeJsonOut, "Teszttelefon") && !contains(bridgeJsonOut, "PX12345AB"),
          "JSON módban is eltűnnek az eszköznevek");
    CHECK(contains(bridgeJsonOut, "[WS Bridge] Távoli eszköz csatlakozott: <name>") &&
          contains(bridgeJsonOut, "[WS Bridge] Távoli eszköz lecsatlakozott: <name> (kapcsolat bontva)."),
          "JSON módban a zárójel és az idézőjel sértetlen marad");

    // 8b. DMI-lánc és USB-útvonal
    const std::string cardsText =
        " 0 [Audio          ]: USB-Audio - USB Audio\n"
        "                      Generic USB Audio at usb-0000:00:14.0-4.4, high speed\n"
        " 1 [DSD            ]: USB-Audio - HIFI DSD\n"
        "                      XMOS HIFI DSD at usb-0000:00:14.0-4.1.2.3, full speed\n"
        " 2 [sofhdadsp      ]: sof-hda-dsp - sof-hda-dsp\n"
        "                      ACMECOMPUTERLIMITED-NOTEBOOK1234-99887766554-ABCD1E2\n";
    const std::string cardsOut = aq::report::scrub(cardsText, ctx, false);
    CHECK(!contains(cardsOut, "ACMECOMPUTERLIMITED") && !contains(cardsOut, "99887766554"),
          "SOF/DMI sorozatszám-szerű lánc eltűnik");
    CHECK(contains(cardsOut, "<dmi>"), "a DMI-lánc helyén <dmi>");
    CHECK(contains(cardsOut, "usb-0000:00:14.0-4.1.2.3") && !contains(cardsOut, "usb-0000:00:14.0-<ip>"),
          "a 4-részes USB-útvonal (usb-0000:00:14.0-4.1.2.3) nem válik <ip>-vé");

    // 8b/2. 3 tagú SOF longname (GYARTO-TERMEKKOD-TermekNevVerzio; kitalált példák)
    const std::string cards3 =
        " 2 [sofhdadsp      ]: sof-hda-dsp - sof-hda-dsp\n"
        "                      ACME-12B34567XY-ExampleBookPro9Gen2i\n"
        " 3 [BTR7           ]: USB-Audio - FiiO BTR7\n"
        "                      FAKEVENDOR-99A12345BC-DemoStationUltra3rdGenX\n";
    const std::string cards3Out = aq::report::scrub(cards3, ctx, false);
    CHECK(!contains(cards3Out, "ACME-") && !contains(cards3Out, "12B34567XY") && !contains(cards3Out, "ExampleBookPro9Gen2i") &&
          !contains(cards3Out, "FAKEVENDOR") && !contains(cards3Out, "DemoStation"),
          "3 tagú SOF/DMI gépazonosító eltűnik");
    CHECK(contains(cards3Out, "                      <dmi>\n") && contains(cards3Out, "sof-hda-dsp - sof-hda-dsp") &&
          contains(cards3Out, "USB-Audio - FiiO BTR7"),
          "a 3 tagú azonosító helyén <dmi>, a kártyanevek épek");

    // 8c. Negatív esetek (nem szabad átírni) + valódi IPv4
    const char* keepList[] = {
        "TOPPING USB DAC",
        "XMOS HIFI DSD",
        "AMR HD+ USB Audio",
        "FiiO K series",
        "Realtek(R) Audio",
        "HDA Intel HDMI at 0xf7d10000 irq 36",
        "Generic USB Audio at usb-0000:00:14.0-4.4",
        "6.6.87.2-microsoft-standard-WSL2",
        // a 3 tagú DMI-szabály közelében lévő, de nem gépazonosító szövegek
        "USB-Audio",
        "USB-Audio - FiiO FiiO BTR7",
        "sof-hda-dsp",
        "HDA-Intel",
        "AUDIO-DEVICE-GenericPlayback",     // nincs 6 számjegyes tag
        "ACME-12345-ExampleBookPro9Gen2i",  // csak 5 számjegy a 2. tagban
        "ACME-12B34567XY-short",            // a 3. tag rövid
        "ACME-12B34567XY-lowercasesuffix",  // a 3. tagban nincs nagybetű
        "AB-12B34567XY-ExampleBookPro9Gen2i",   // az első tag túl rövid
    };
    for (const char* s : keepList) {
        const std::string got = aq::report::scrub(s, ctx, false);
        CHECK(got == s, "negatív eset változatlan: \"%s\" (kapott: \"%s\")", s, got.c_str());
    }
    CHECK(aq::report::scrub("192.168.1.23", ctx, false) == "<ip>", "valódi IPv4 (192.168.1.23) -> <ip>");
}

// ------------------------------------------------------------------------------------------------ [10]
static void testShutdownSessionAndStateRecovery() {
    std::printf("[10] Munkamenet-váltás (fals pozitív szűrés) és sérült state.json tartalék-olvasás\n");
    std::error_code ec;

    auto writeRaw = [](const fs::path& p, const std::string& s) {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(s.data(), static_cast<std::streamsize>(s.size()));
    };

    // 10a. Sérült / 0 bájtos state.json + ép state.json.tmp → tartalékból helyreáll (nem state: null)
    {
        const fs::path dir = makeTempDir("state_rec");
        const fs::path log = dir / "engine.log";
        appendLine(log, "===== Aqulify motor indul: teszt =====");
        writeRaw(dir / "state.json", std::string(64, '\0')); // csupa null-bájt (áramtalanítás után)
        writeRaw(dir / "state.json.tmp",
                 "{\"format\":1,\"version\":\"4.0.2\",\"platform\":\"windows\",\"package\":\"setup\","
                 "\"clean_exit\":false,\"uptime_s\":123.4,\"heartbeats\":[],\"stalls\":[]}");
        const aq::report::Report r1 = aq::report::build(dir, log, aq::report::ScrubContext{}, "previous_abnormal", "");
        json::Value v1;
        CHECK(r1.hasState && json::parse(r1.json, v1) && v1.get("state") &&
                  v1.get("state")->type == json::Value::Type::Object && contains(r1.json, "\"4.0.2\""),
              "sérült state.json esetén az ép state.json.tmp tartalékból helyreáll");

        // Mindkettő sérült → state: null, de a jelentés érvényes JSON
        writeRaw(dir / "state.json.tmp", "{\"broken\":");
        const aq::report::Report r2 = aq::report::build(dir, log, aq::report::ScrubContext{}, "previous_abnormal", "");
        json::Value v2;
        CHECK(!r2.hasState && json::parse(r2.json, v2) && v2.get("state") &&
                  v2.get("state")->type == json::Value::Type::Null,
              "ha state.json és .tmp is sérült, érvényes JSON készül state=null értékkel");
        fs::remove_all(dir, ec);
    }

    auto makeCfg = [](const fs::path& dir, aq::wd::Registry& reg, const std::string& sess) {
        aq::health::Config c;
        c.dir = dir;
        c.logPath = dir / "engine.log";
        c.version = "4.0.2";
        c.platform = "windows";
        c.package = "setup";
        c.registry = &reg;
        c.sessionIdOverride = sess;
        return c;
    };

    // 10b. Munkamenet-váltás (gépleállítás / Fast Startup / kijelentkezés) akadás és összeomlás nélkül → nincs jelentés
    {
        const fs::path dir = makeTempDir("sess_reboot");
        aq::wd::Registry reg;
        {
            aq::health::Monitor m1;
            CHECK(m1.start(makeCfg(dir, reg, "00000000:00010001:133000000000000001")), "első futás elindul (sess-A)");
            m1.stop(); // nem stopClean(): a running fájl megmarad (mintha WM_ENDSESSION nélkül állt volna le a gép)
        }
        CHECK(fs::exists(dir / "running"), "szimulált külső leállás után a running fájl megmaradt");
        {
            aq::health::Monitor m2;
            CHECK(m2.start(makeCfg(dir, reg, "00000000:00020002:133000009999999999")), "második futás elindul (sess-B)");
            CHECK(!m2.previousRunAbnormal() && m2.previousRunSessionEnded(),
                  "új munkamenet (akadás és crash nélkül): nem rendellenes, munkamenet-váltásként felismerve");
            CHECK(!fs::exists(dir / "previous-run.json"), "új munkamenetnél nem készül fals previous-run.json");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

    // 10c. Ugyanaz a munkamenet + megmaradt running (pl. Feladatkezelő / csendes kilépés) → Továbbra is rendellenes!
    {
        const fs::path dir = makeTempDir("sess_same");
        aq::wd::Registry reg;
        {
            aq::health::Monitor m1;
            m1.start(makeCfg(dir, reg, "00000000:00010001:133000000000000001"));
            m1.stop();
        }
        {
            aq::health::Monitor m2;
            m2.start(makeCfg(dir, reg, "00000000:00010001:133000000000000001"));
            CHECK(m2.previousRunAbnormal() && !m2.previousRunSessionEnded() && fs::exists(dir / "previous-run.json"),
                  "ugyanabban a munkamenetben a megmaradt running továbbra is rendellenes");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

    // 10d. Új munkamenet, DE valódi crash.txt volt → Mindig rendellenes!
    {
        const fs::path dir = makeTempDir("sess_crash");
        aq::wd::Registry reg;
        {
            aq::health::Monitor m1;
            m1.start(makeCfg(dir, reg, "sess-A"));
            m1.stop();
        }
        writeRaw(dir / "crash.txt", "AQ_CRASH signal=SIGSEGV\n");
        {
            aq::health::Monitor m2;
            m2.start(makeCfg(dir, reg, "sess-B"));
            CHECK(m2.previousRunAbnormal() && contains(readFile(dir / "previous-run.json"), "SIGSEGV"),
                  "új munkamenetnél is megmarad a valódi crash.txt jelentése");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

    // 10e. Új munkamenet, DE valódi akadás (stalls) volt a state.json-ban → Mindig rendellenes!
    {
        const fs::path dir = makeTempDir("sess_stall");
        aq::wd::Registry reg;
        {
            aq::health::Monitor m1;
            m1.start(makeCfg(dir, reg, "sess-A"));
            m1.stop();
        }
        writeRaw(dir / "state.json",
                 "{\"format\":1,\"version\":\"4.0.2\",\"platform\":\"windows\",\"package\":\"setup\","
                 "\"clean_exit\":false,\"heartbeats\":[],\"stalls\":[{\"thread\":\"bridge\",\"label\":\"bridge: pullAudio\",\"seconds\":6.2,\"ongoing\":true}]}");
        {
            aq::health::Monitor m2;
            m2.start(makeCfg(dir, reg, "sess-B"));
            CHECK(m2.previousRunAbnormal() && contains(readFile(dir / "previous-run.json"), "bridge: pullAudio"),
                  "új munkamenetnél is megmarad a valódi beragadás (stalls) jelentése");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

    // 10f. Új munkamenet + sérült/üres state.json (#80 minta), crash nélkül → nincs fals pozitív state:null
    {
        const fs::path dir = makeTempDir("sess_corrupt");
        aq::wd::Registry reg;
        {
            aq::health::Monitor m1;
            m1.start(makeCfg(dir, reg, "sess-A"));
            m1.stop();
        }
        writeRaw(dir / "state.json", "");
        {
            aq::health::Monitor m2;
            m2.start(makeCfg(dir, reg, "sess-B"));
            CHECK(!m2.previousRunAbnormal() && m2.previousRunSessionEnded() && !fs::exists(dir / "previous-run.json"),
                  "új munkamenetnél üres state.json (crash nélkül) nem küld fals pozitív state:null jelentést");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

    // 10g. Törölt running, de nem üres crash.txt (pl. leállás közbeni összeomlás) → rendellenes;
    //      megmaradt running, de clean_exit=true és nincs crash.txt → tiszta
    {
        const fs::path dir = makeTempDir("sess_edge");
        aq::wd::Registry reg;
        writeRaw(dir / "crash.txt", "AQ_CRASH signal=SIGABRT\n");
        {
            aq::health::Monitor m1;
            m1.start(makeCfg(dir, reg, "sess-A"));
            CHECK(m1.previousRunAbnormal() && contains(readFile(dir / "previous-run.json"), "SIGABRT"),
                  "leállás közbeni crash.txt running fájl nélkül is jelentve van");
            m1.stopClean();
        }
        writeRaw(dir / "running", "1234\nsession=sess-A\n");
        writeRaw(dir / "state.json", "{\"format\":1,\"clean_exit\":true,\"stalls\":[]}");
        {
            aq::health::Monitor m2;
            m2.start(makeCfg(dir, reg, "sess-A"));
            CHECK(!m2.previousRunAbnormal(), "clean_exit=true állapotfájl megmaradt running mellett is tiszta");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

#ifdef _WIN32
    // 10h. Valódi Windows Logon Session azonosító és boot-idő stabilitása
    const std::string s1 = aq::health::Monitor::currentSessionId();
    const std::string s2 = aq::health::Monitor::currentSessionId();
    CHECK(!s1.empty() && s1 == s2 && contains(s1, ":"),
          "Windows Logon Session azonosító lekérdezhető és stabil (%s)", s1.c_str());
    const long long b1 = aq::health::Monitor::currentBootUnix();
    const long long b2 = aq::health::Monitor::currentBootUnix();
    CHECK(b1 > 1700000000LL && std::llabs(b1 - b2) <= 2,
          "Windows rendszerindítási idő (BootTime) lekérdezhető és stabil (%lld)", b1);
#endif
}

// ------------------------------------------------------------------------------------------------ [11]
static void testProcessSuspendProtection() {
    std::printf("[11] Folyamatfagyás-védelem (Modern Standby / S3 / DAM): nincs hamis stall, valódi szálkiesés megmarad\n");
    std::error_code ec;
    constexpr int64_t kSec = 1000000000LL;

    // 11a. Injektált óra: 77 s folyamatfagyás (watchdog + minden szál áll) -> nincs stall;
    //      utána egyetlen szál áll le 6 s-ra -> valódi stall jelzés (~6 s, nem ~83 s)
    {
        const fs::path dir = makeTempDir("suspend_gap");
        const fs::path log = dir / "engine.log";
        aq::wd::Registry reg;
        std::atomic<int64_t> fakeNow{ 100 * kSec };
        std::atomic<int> clockCalls{ 0 };

        aq::wd::Heartbeat hbOk("t-ok", nullptr, &reg);
        aq::wd::Heartbeat hbStuck("t-stuck", nullptr, &reg);
        hbOk.beatAt(fakeNow.load(), "ok: fut");
        hbStuck.beatAt(fakeNow.load(), "stuck: fut");

        aq::health::Config c;
        c.dir = dir;
        c.logPath = log;
        c.version = "4.0.2";
        c.platform = "windows";
        c.package = "setup";
        c.thresholdSec = 5.0;
        c.checkIntervalMs = 20;
        c.writeIntervalMs = 50;
        c.suspendGapExtraSec = 3.0;
        c.registry = &reg;
        c.sessionIdOverride = "sess-A";
        c.clockFn = [&] {
            clockCalls.fetch_add(1, std::memory_order_relaxed);
            return fakeNow.load(std::memory_order_acquire);
        };

        auto advanceAndWait = [&](int64_t nextNs) {
            fakeNow.store(nextNs, std::memory_order_release);
            const int before = clockCalls.load(std::memory_order_relaxed);
            const auto t0 = std::chrono::steady_clock::now();
            while (clockCalls.load(std::memory_order_relaxed) < before + 4 && secondsSince(t0) < 3.0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        };

        aq::health::Monitor mon;
        CHECK(mon.start(c), "injektált órás őrszem elindul");
        // Kis normál lépés
        hbOk.beatAt(100 * kSec + 200000000LL, "ok: fut");
        hbStuck.beatAt(100 * kSec + 200000000LL, "stuck: fut");
        advanceAndWait(100 * kSec + 200000000LL);
        CHECK(stallThreads(dir).empty(), "fagyás előtt nincs beragadás");

        // Szimulált 77 s folyamatfagyás (Modern Standby / DAM): sem a szálak, sem az őrszál nem futott közben
        advanceAndWait(177 * kSec + 200000000LL);
        CHECK(stallThreads(dir).empty(), "77 s folyamatfagyás után nincs hamis beragadás");
        const std::string logAfterSuspend = readFile(log);
        CHECK(contains(logAfterSuspend, "fel volt függesztve") && !contains(logAfterSuspend, "óta nem jelez"),
              "a naplóban szerepel a felfüggesztés infó sor, és nincs hamis stall-sor");
        {
            json::Value sv;
            const bool parsed = readState(dir, sv);
            bool agesReset = false;
            if (parsed) {
                if (const auto* hbs = sv.get("heartbeats"); hbs && hbs->type == json::Value::Type::Array && hbs->arr.size() >= 2) {
                    agesReset = true;
                    for (const auto& h : hbs->arr) {
                        const auto* a = h.get("age_ms");
                        if (!a || a->numberOr(99999.0) > 1000.0) agesReset = false;
                    }
                }
            }
            CHECK(agesReset, "ébredés után a heartbeats életkora az ébredéstől indul (nem 77 000 ms)");
        }

        // Ébredés után: t-ok jelez, t-stuck egyszer sem jelez -> 6 s múlva valódi stall (6 s, nem 83 s)
        for (int s = 1; s <= 6; ++s) {
            const int64_t t = 177 * kSec + 200000000LL + static_cast<int64_t>(s) * kSec;
            hbOk.beatAt(t, "ok: ebredt");
            advanceAndWait(t);
        }
        CHECK(stateHasStall(dir, "t-stuck") && !stateHasStall(dir, "t-ok"),
              "ébredés utáni valódi egy-szálas kiesést (t-stuck) jelzi, a működő szálat (t-ok) nem");
        {
            json::Value sv;
            double sec = -1.0;
            if (readState(dir, sv)) {
                if (const auto* st = sv.get("stalls"); st && st->type == json::Value::Type::Array && !st->arr.empty()) {
                    if (const auto* sc = st->arr[0].get("seconds")) sec = sc->numberOr(-1.0);
                }
            }
            CHECK(sec >= 5.0 && sec <= 10.0, "a valódi stall ideje az ébredéstől számít (%.1f s, nem ~83 s)", sec);
        }
        mon.stopClean();
        fs::remove_all(dir, ec);
    }

    // 11b. AQ-88 forgatókönyv end-to-end: 77 s készenléti fagyás + kemény kikapcsolás (running megmarad) + új boot
    {
        const fs::path dir = makeTempDir("suspend_aq88");
        const fs::path log = dir / "engine.log";
        aq::wd::Registry reg;
        std::atomic<int64_t> fakeNow{ 100 * kSec };
        std::atomic<int> clockCalls{ 0 };
        {
            aq::wd::Heartbeat hbLive("live-wasapi", nullptr, &reg);
            hbLive.beatAt(fakeNow.load(), "live: loop");
            aq::health::Config c;
            c.dir = dir;
            c.logPath = log;
            c.version = "4.0.2";
            c.platform = "windows";
            c.package = "setup";
            c.thresholdSec = 5.0;
            c.checkIntervalMs = 20;
            c.writeIntervalMs = 50;
            c.suspendGapExtraSec = 3.0;
            c.registry = &reg;
            c.sessionIdOverride = "sess-A";
            c.clockFn = [&] {
                clockCalls.fetch_add(1, std::memory_order_relaxed);
                return fakeNow.load(std::memory_order_acquire);
            };
            aq::health::Monitor m1;
            m1.start(c);
            // 77 s modern készenlét, majd ébredés és kemény kikapcsolás (m1.stop(): running megmarad)
            fakeNow.store(177 * kSec, std::memory_order_release);
            const int before = clockCalls.load(std::memory_order_relaxed);
            const auto t0 = std::chrono::steady_clock::now();
            while (clockCalls.load(std::memory_order_relaxed) < before + 4 && secondsSince(t0) < 3.0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            m1.stop();
        }
        CHECK(fs::exists(dir / "running") && stallThreads(dir).empty(),
              "AQ-88 reprodukció: kemény kikapcsolás után running megmaradt, de nincs hamis stall");
        {
            aq::health::Config c2;
            c2.dir = dir;
            c2.logPath = log;
            c2.version = "4.0.2";
            c2.platform = "windows";
            c2.package = "setup";
            c2.registry = &reg;
            c2.sessionIdOverride = "sess-B";
            aq::health::Monitor m2;
            m2.start(c2);
            CHECK(!m2.previousRunAbnormal() && m2.previousRunSessionEnded() && !fs::exists(dir / "previous-run.json"),
                  "AQ-88 reprodukció: új boot után nincs fals previous_abnormal jelentés");
            m2.stopClean();
        }
        fs::remove_all(dir, ec);
    }

    // 11c. Kiegészítő power suspend/resume jelzés: alvás közben nem jelez, ébredés után alaphelyzetből figyel
    {
        const fs::path dir = makeTempDir("suspend_pwr");
        const fs::path log = dir / "engine.log";
        aq::wd::Registry reg;
        std::atomic<int64_t> fakeNow{ 100 * kSec };
        std::atomic<int> clockCalls{ 0 };
        aq::wd::Heartbeat hb("t-pwr", nullptr, &reg);
        hb.beatAt(fakeNow.load(), "pwr: fut");

        aq::health::Config c;
        c.dir = dir;
        c.logPath = log;
        c.version = "4.0.2";
        c.platform = "windows";
        c.package = "setup";
        c.thresholdSec = 5.0;
        c.checkIntervalMs = 20;
        c.writeIntervalMs = 50;
        c.suspendGapExtraSec = 3.0;
        c.registry = &reg;
        c.sessionIdOverride = "sess-A";
        c.clockFn = [&] {
            clockCalls.fetch_add(1, std::memory_order_relaxed);
            return fakeNow.load(std::memory_order_acquire);
        };
        auto step = [&](int64_t nextNs) {
            fakeNow.store(nextNs, std::memory_order_release);
            const int before = clockCalls.load(std::memory_order_relaxed);
            const auto t0 = std::chrono::steady_clock::now();
            while (clockCalls.load(std::memory_order_relaxed) < before + 4 && secondsSince(t0) < 3.0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        };
        aq::health::Monitor mon;
        mon.start(c);
        mon.notifyPowerSuspend();
        for (int s = 1; s <= 8; ++s) step(100 * kSec + static_cast<int64_t>(s) * kSec);
        CHECK(stallThreads(dir).empty(), "power suspend alatt 8 s szívverés nélkül sem rögzít stall-t");
        mon.notifyPowerResume();
        step(109 * kSec);
        CHECK(stallThreads(dir).empty(), "power resume pillanatában újraindul az alapérték (nincs hamis stall)");
        for (int s = 1; s <= 6; ++s) step(109 * kSec + static_cast<int64_t>(s) * kSec);
        CHECK(stateHasStall(dir, "t-pwr"), "power resume utáni 6 s valódi némaságot jelzi");
        mon.stopClean();
        fs::remove_all(dir, ec);
    }
}

// ------------------------------------------------------------------------------------------------ [12]
/** A futó őrszem folyamatosan cseréli az állapotfájlt, közben a termék olvasója (kézi hibajelentés:
 *  report::readStateJson) folyamatosan olvassa. Windowson a csere pillanatában az olvasás korábban üres lehetett
 *  (mérve ~0,5%); az olvasónak minden alkalommal érvényes állapotot kell kapnia, és az író sem akadhat el. */
static void testConcurrentStateRead() {
    std::printf("[12] Állapotfájl: folyamatos csere közben a hibajelentés olvasója mindig érvényes állapotot kap\n");
    const fs::path dir = makeTempDir("concurrent");
    aq::wd::Registry reg;
    aq::health::Config c;
    c.dir = dir.string();
    c.logPath = (dir / "engine.log").string();
    c.version = "0.0.0-test";
    c.platform = "test";
    c.package = "test";
    c.thresholdSec = 60.0;
    c.checkIntervalMs = 2;
    c.writeIntervalMs = 1;    // minden ellenőrzéskor új állapotfájl (átmeneti fájl + csere)
    c.registry = &reg;
    aq::health::Monitor mon;
    CHECK(mon.start(c), "az őrszem elindul (2 ms-onkénti csere)");
    long reads = 0, bad = 0;
    std::vector<std::string> seen;
    const auto t0 = std::chrono::steady_clock::now();
    while (secondsSince(t0) < 3.0) {
        std::string txt;
        json::Value v;
        if (!aq::report::readStateJson(dir, txt, v)) {
            ++bad;
        } else if (const json::Value* u = v.get("uptime_s"); u && u->type == json::Value::Type::Number) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.1f", u->num);
            if (seen.empty() || seen.back() != buf) seen.push_back(buf);
        }
        ++reads;
    }
    mon.stopClean();
    std::printf("    olvasás %ld, érvénytelen %ld, látott állapotváltozás %zu\n", reads, bad, seen.size());
    CHECK(reads > 1000 && bad == 0, "3 s folyamatos olvasás alatt 0 érvénytelen állapot (%ld / %ld)", bad, reads);
    CHECK(seen.size() >= 10, "közben az író is haladt: legalább 10 különböző állapot (%zu)", seen.size());
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ------------------------------------------------------------------------------------------------ [13]
static void testIoStartGuard() {
    std::printf("[13] Indítás-felügyelet (io_start_guard.hpp, hibajelentés #116): el nem induló IOProc\n");
    using aq::iostart::Guard;
    using aq::iostart::Verdict;
    const int64_t s = 1000000000LL;

    Guard g(3 * s, 1);
    CHECK(g.check(0, 0) == Verdict::Idle && g.last() == Verdict::Idle, "felügyelt indítás nélkül: Idle");

    // A #116 esete: a számláló nem nő. Türelmi időn belül vár, utána egy újraépítés, majd feladás.
    g.arm(10, 0);
    CHECK(g.check(10, 1 * s) == Verdict::Wait && g.armed(), "1 s után, hívás nélkül: még vár");
    CHECK(g.check(10, 3 * s + 1) == Verdict::Retry && !g.armed() && g.retries() == 1,
          "a türelmi idő után, hívás nélkül: újraépítés (1. újrapróba)");
    g.arm(10, 4 * s);
    CHECK(g.check(10, 7 * s + 1) == Verdict::GiveUp && !g.armed(), "az újraépítés után sem fut: feladás");
    g.disarm();
    CHECK(g.last() == Verdict::GiveUp, "a feladás a következő indításig megmarad (állapotfájl: failed)");
    CHECK(std::string(aq::iostart::stateName(g.last())) == "failed", "a feladás neve: failed");

    // A felhasználó vagy a rendszer kérte újraépítés (pl. kimenetváltás) újra kap próbát
    g.resetRetries();
    g.arm(10, 10 * s);
    CHECK(g.check(10, 13 * s + 1) == Verdict::Retry, "új (nem a felügyelet kérte) indítás után ismét van újrapróba");

    // Fut: már egy hívás elég, a türelmi időn belül is, és az újrapróbák száma nullázódik
    g.arm(10, 14 * s);
    CHECK(g.check(11, 14 * s + s / 2) == Verdict::Running && !g.armed() && g.retries() == 0,
          "az újrapróba után fut: Running, az újrapróbák száma 0");
    CHECK(g.check(500, 20 * s) == Verdict::Idle, "Running után nincs további döntés");
    g.arm(500, 21 * s);
    CHECK(g.check(500, 24 * s + 1) == Verdict::Retry, "egy későbbi, el nem induló felépítés újra kap egy próbát");

    // A türelmi idő határa: pontosan a határon még vár
    Guard h(3 * s, 0);
    h.arm(0, 0);
    CHECK(h.check(0, 3 * s - 1) == Verdict::Wait, "a határ előtt 1 ns-mal még vár");
    CHECK(h.check(0, 3 * s) == Verdict::GiveUp, "0 újrapróbával a határon azonnal feladja");
    h.arm(0, 0);
    h.disarm();
    CHECK(h.last() == Verdict::Idle && h.check(0, 10 * s) == Verdict::Idle, "disarm után nincs döntés (leállítás)");

    // Mikor rendben való, hogy a visszahívás áll: csak ha tapnél biztosan nincs mit elkapni
    using aq::iostart::SourceFacts;
    using aq::iostart::silenceIsNormal;
    CHECK(silenceIsNormal(SourceFacts{ true, true, false, false, 0 }), "tap, engedéllyel, más program nem szól: rendben");
    CHECK(!silenceIsNormal(SourceFacts{ true, true, false, false, 1 }), "más program szól: nincs rendben");
    CHECK(!silenceIsNormal(SourceFacts{ true, true, false, false, -1 }), "nem kérdezhető le: nincs rendben (mint eddig)");
    CHECK(!silenceIsNormal(SourceFacts{ true, false, false, false, 0 }), "nincs engedély: csendben is kiderül");
    CHECK(!silenceIsNormal(SourceFacts{ true, true, true, false, 0 }), "más foglalja a kimenetet: csendben is kiderül");
    CHECK(!silenceIsNormal(SourceFacts{ true, true, false, false, 0, true }), "kihúzott kimenet: csendben is kiderül");
    CHECK(silenceIsNormal(SourceFacts{ true, true, false, true, 1 }), "a saját kizárólagos lejátszás alatt: rendben");
    CHECK(!silenceIsNormal(SourceFacts{ false, true, false, false, 0 }), "BlackHole: ott csendben is futnia kell");

    // Csendes indítás tapnél: percekig sem hiba; ha megszólal valami, és fut: rendben
    Guard t(3 * s, 1);
    t.arm(0, 0, true);
    bool silent = true;
    for (int k = 1; k <= 600; ++k) silent = silent && t.check(0, k * s, true) == Verdict::Silent;
    CHECK(silent && t.armed() && t.retries() == 0, "10 perc csend: végig vár, nincs újraépítés és hiba");
    CHECK(std::string(aq::iostart::stateName(t.last())) == "silent", "a várakozás neve: silent");
    CHECK(t.check(0, 601 * s) == Verdict::Wait, "hang szólalt meg, a visszahívás még nem fut: türelmi idő, nem azonnali hiba");
    CHECK(t.check(5, 602 * s) == Verdict::Running && t.armed(), "elindult: Running, és tapnél a felügyelet folytatódik");
    CHECK(t.check(900, 604 * s) == Verdict::Running, "tovább fut");
    CHECK(t.check(900, 606 * s, true) == Verdict::Silent && t.check(900, 4000 * s, true) == Verdict::Silent,
          "utána hosszú csend: nem hiba");
    CHECK(t.check(950, 4001 * s) == Verdict::Running, "és megint elindul");

    // Valódi hiba tapnél: szól valami, de a visszahívás nem indul: újraépítés, majd feladás
    t.arm(950, 5000 * s, true);
    CHECK(t.check(950, 5001 * s, true) == Verdict::Silent && t.check(950, 5002 * s) == Verdict::Wait &&
          t.check(950, 5004 * s) == Verdict::Wait, "csend után hang: 3 s türelem a hang észlelésétől");
    CHECK(t.check(950, 5005 * s) == Verdict::Retry && !t.armed(), "3 s hang mellett sem fut: újraépítés");
    t.arm(950, 5006 * s, true);
    CHECK(t.check(950, 5007 * s) == Verdict::Wait && t.check(950, 5010 * s) == Verdict::GiveUp, "az újraépítés után sem: feladás");
    t.disarm();
    CHECK(t.last() == Verdict::GiveUp, "a feladás megmarad");

    // Futás közbeni leállás (pl. ébredés után), miközben szól valami: egy újraépítés
    t.resetRetries();
    t.arm(1000, 6000 * s, true);
    CHECK(t.check(1001, 6001 * s) == Verdict::Running && t.check(1001, 6003 * s) == Verdict::Wait &&
          t.check(1001, 6006 * s) == Verdict::Retry, "futás közben állt le, pedig hang szól: újraépítés");

    // Alvás a türelmi idő közben: az alvás hossza nem számít bele
    t.arm(1001, 7000 * s, true);
    CHECK(t.check(1001, 7001 * s) == Verdict::Wait && t.check(1001, 9000 * s) == Verdict::Wait,
          "33 perc alvás után a türelmi idő újraindul");
    CHECK(t.check(1002, 9001 * s) == Verdict::Running, "és rendben elindul");
    t.arm(1002, 9100 * s, true);
    t.check(1002, 9101 * s, true);
    t.disarm();
    CHECK(t.last() == Verdict::Idle && t.check(1002, 9200 * s) == Verdict::Idle, "leállítás csend közben: nincs döntés");

    // A diagnosztikai mezők: érvényes JSON-töredék, escape-eléssel
    aq::iostart::OutputDiag d;
    d.ioCalls = 0;
    d.ioStart = Verdict::GiveUp;
    d.tcc = "unknown";
    d.tapOwnExcluded = 1;
    d.hogPid = -1;
    d.runningSomewhere = 1;
    d.aggRunning = 0;
    d.otherPlaying = 1;
    d.osVersion = "Version 15.1 (Build 24B83)";
    d.defaultOutput = "Mac mini \"Lautsprecher\"\\x";
    d.engineOutput = "ADI-2 Pro\n(1)";
    d.playerOutput = "system_default";
    const std::string doc = "{\"path\":\"x\"" + aq::iostart::toJsonFields(d) + "}";
    json::Value v;
    const bool ok = json::parse(doc, v);
    CHECK(ok, "a mezőkkel kiegészített objektum érvényes JSON");
    if (ok) {
        auto num = [&](const char* k) { const json::Value* x = v.get(k); return x && x->type == json::Value::Type::Number ? x->num : -99.0; };
        auto str = [&](const char* k) { const json::Value* x = v.get(k); return x && x->type == json::Value::Type::String ? x->str : std::string("?"); };
        CHECK(num("io_calls") == 0 && str("io_start") == "failed", "io_calls = 0, io_start = failed");
        CHECK(str("tcc") == "unknown" && num("tap_own_excluded") == 1 && num("out_hog_pid") == -1,
              "tcc, tap_own_excluded, out_hog_pid");
        CHECK(num("out_running_somewhere") == 1 && num("agg_running") == 0 && num("other_playing") == 1,
              "out_running_somewhere, agg_running, other_playing");
        CHECK(str("os") == "Version 15.1 (Build 24B83)" && str("player_output") == "system_default", "os, player_output");
        CHECK(str("default_output") == "Mac mini \"Lautsprecher\"\\x", "az idézőjel és a fordított perjel sértetlen");
        CHECK(str("engine_output") == "ADI-2 Pro (1)", "a vezérlőkarakter szóközzé válik");
    }
}

// ------------------------------------------------------------------------------------------------ [14]
static bool waitFor(double maxSec, const std::function<bool()>& cond) {
    const auto t0 = std::chrono::steady_clock::now();
    while (secondsSince(t0) < maxSec) {
        if (cond()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return cond();
}

static void testStallEndKinds() {
    std::printf("[14] Őrszem: a leállás nem „ismét jelez” (hibajelentés #116), a valódi helyreállás igen\n");
    using aq::wd::Event;
    const int64_t s = 1000000000LL;

    // A döntés injektált idővel (a Watchdog szintjén)
    {
        aq::wd::Registry reg;
        std::atomic<bool> expect{ true };
        aq::wd::Heartbeat hb("t-out", &expect, &reg);
        aq::wd::Watchdog wd(reg, 5.0);
        hb.beatAt(100 * s, "t-out: felépítés");
        std::vector<Event> e1 = wd.check(106 * s);
        CHECK(e1.size() == 1 && !e1[0].recovered && e1[0].label == "t-out: felépítés", "6 s jelzés nélkül: beragadás");
        expect = false;   // a kimenet leáll (teardown), a szívverés nem jött meg
        std::vector<Event> e2 = wd.check(107 * s);
        CHECK(e2.size() == 1 && e2[0].recovered && e2[0].stopped, "a leállás „stopped” fajtájú lezárás, nem szívverés");
        CHECK(e2.size() == 1 && e2[0].seconds > 6.9 && e2[0].seconds < 7.1, "a kiesés hossza 7 s (%.2f)",
              e2.empty() ? -1.0 : e2[0].seconds);
        CHECK(wd.check(120 * s).empty(), "nem várt szálnál nincs újabb esemény");

        expect = true;
        hb.beatAt(130 * s, "t-out: felépítés");
        CHECK(wd.check(136 * s).size() == 1, "új epizód: ismét beragadás");
        hb.beatAt(137 * s, "t-out: IOProc");
        std::vector<Event> e3 = wd.check(137 * s + s / 10);
        CHECK(e3.size() == 1 && e3[0].recovered && !e3[0].stopped && e3[0].label == "t-out: IOProc",
              "valódi szívverés: helyreállás (nem stopped), a címkével");
    }

    // A naplósor és az állapotfájl (a Monitor szintjén, valódi idővel)
    const fs::path dir = makeTempDir("endkinds");
    const fs::path log = dir / "engine.log";
    aq::wd::Registry reg;
    aq::health::Config c;
    c.dir = dir.string();
    c.logPath = log.string();
    c.version = "0.0.0-test";
    c.platform = "test";
    c.package = "test";
    c.thresholdSec = 0.5;
    c.writeIntervalMs = 100;
    c.checkIntervalMs = 20;
    c.registry = &reg;
    aq::health::Monitor mon;
    CHECK(mon.start(c), "az őrszem elindul (küszöb 0,5 s)");
    std::atomic<bool> expStop{ true }, expBeat{ true };
    aq::wd::Heartbeat hbStop("t-stop2", &expStop, &reg);
    aq::wd::Heartbeat hbBeat("t-beat2", &expBeat, &reg);
    hbStop.beat("t-stop2: felépítés (még nem futott)");
    hbBeat.beat("t-beat2: felépítés (még nem futott)");
    CHECK(waitFor(5.0, [&] { return stateHasStall(dir, "t-stop2") && stateHasStall(dir, "t-beat2"); }),
          "mindkét szál beragadása az állapotfájlban");
    expStop = false;   // leáll
    hbBeat.beat("t-beat2: IOProc");   // valóban újra jelez
    CHECK(waitFor(5.0, [&] {
              const std::string t = readFile(log);
              return contains(t, "\"t-stop2\" szál") && contains(t, "leállt (már nem várunk rá)") &&
                     contains(t, "\"t-beat2\" szál ismét jelez");
          }),
          "a naplóban: a leállt szál „leállt”, a jelző szál „ismét jelez”");
    const std::string logText = readFile(log);
    CHECK(!contains(logText, "\"t-stop2\" szál ismét jelez"), "a leállt szál nem „ismét jelez”");
    CHECK(contains(logText, "ismét jelez") && contains(logText, "t-beat2: IOProc"), "a helyreállás sorában az utolsó címke");
    auto endedOf = [&](const char* thread) {
        std::vector<json::Value> st;
        if (!readStalls(dir, st)) return std::string("?");
        for (const auto& x : st) {
            const json::Value* t = x.get("thread");
            const json::Value* e = x.get("ended");
            if (t && t->str == thread) return e && e->type == json::Value::Type::String ? e->str : std::string("-");
        }
        return std::string("nincs");
    };
    CHECK(waitFor(3.0, [&] { return endedOf("t-stop2") == "stopped" && endedOf("t-beat2") == "beat"; }),
          "az állapotfájlban: ended = stopped (%s) és beat (%s)", endedOf("t-stop2").c_str(), endedOf("t-beat2").c_str());
    mon.stopClean();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

#ifdef _WIN32
// ------------------------------------------------------------------------------------------------ [15]
/** A tools/crash_symbol.py kimenete egy bejegyzésre, a teszt saját térképfájljával. */
static std::string lookUpSymbol(const std::string& self, const std::string& line) {
    const char* env = std::getenv("AQ_CRASH_SYMBOL_PY");
    const std::string script = env && *env ? env : AQ_CRASH_SYMBOL_PY;
    const std::string map = fs::path(self).replace_extension(".map").string();
    std::FILE* p = _popen(("\"python \"" + script + "\" \"" + map + "\" \"" + line + "\"\"").c_str(), "r");
    if (!p) return {};
    std::string out;
    char b[256];
    while (std::fgets(b, sizeof(b), p)) out += b;
    _pclose(p);
    return out;
}

static void testWindowsCrashKinds(const std::string& self) {
    std::printf("[15] Windows: hozzáférési hiba, betelt verem, sérült memória a crash.txt-ben és a jelentésben\n");
    // place: a bejegyzés modulja; function: amit a visszakeresésnek adnia kell (üres: a főprogramon kívül van)
    struct Case { const char* mode; const char* what; DWORD code; bool recorded; const char* place; const char* function; };
    const Case cases[] = {
        { "crash-av", "hozzáférési hiba", 0xC0000005, true, "exe+0x", "writeBadAddress" },
        { "crash-av-thread", "hozzáférési hiba egy figyelt szálon", 0xC0000005, true, "exe+0x", "writeBadAddress" },
        { "crash-av-text", "felülírt mutató (szöveg a címben)", 0xC0000005, true, "exe+0x", "readTextAddress" },
        { "crash-av-page", "tiltott lap olvasása", 0xC0000005, true, "exe+0x", "readForbiddenPage" },
        { "crash-wild", "ugrás érvénytelen címre", 0xC0000005, true, "?", "" },
        { "crash-stack-main", "betelt verem, fő szál", 0xC00000FD, true, "exe+0x", "overflowStack" },
        { "crash-stack-thread", "betelt verem, másik szál", 0xC00000FD, true, "exe+0x", "overflowStack" },
        { "crash-stack-tight", "betelt verem, idegen kezelő 12 KB vermet használ", 0xC00000FD, true, "exe+0x", "overflowStack" },
        { "crash-heap", "sérült memória", 0xC0000374, true, "ntdll.dll+0x", "" },
        // A fail-fast folyamaton belül nem rögzíthető: csak a rendellenes vég látszik
        { "crash-failfast", "fail-fast", 0xC0000409, false, "", "" },
    };
    // A CI-ben kötelező; máshol Python nélkül a visszakeresés kimarad
    const bool haveLookup = std::getenv("GITHUB_ACTIONS") || std::system("python --version >nul 2>&1") == 0;
    if (!haveLookup) std::printf("  [KIHAGYVA] nincs Python: a függvénynév visszakeresése nem futott\n");
    for (const Case& c : cases) {
        const fs::path dir = makeTempDir(c.mode);
        const fs::path log = dir / "engine.log";
        const int rc = spawnChild(self, c.mode, dir, log);
        CHECK(static_cast<DWORD>(rc) == c.code, "%s: a gyermek kilépési kódja 0x%08lx", c.what, static_cast<unsigned long>(rc));
        const std::string crash = readFile(dir / "crash.txt");
        const std::string logText = readFile(log);
        char head[48];
        std::snprintf(head, sizeof(head), "AQ_CRASH exception=0x%08lx address=0x", static_cast<unsigned long>(c.code));
        if (c.recorded) {
            const size_t at = crash.find(head);
            CHECK(at == 0 && crash.find("AQ_CRASH", 1) == std::string::npos, "%s: egy bejegyzés, a kóddal (%s)", c.what,
                  crash.substr(0, crash.find('\n')).c_str());
            const unsigned long long addr = at == 0 ? std::strtoull(crash.c_str() + std::strlen(head), nullptr, 16) : 0;
            unsigned long long lo = 0, hi = 0;
            const size_t m = logText.find("[Gyermek] modul ");
            if (m != std::string::npos) std::sscanf(logText.c_str() + m, "[Gyermek] modul %llx %llx", &lo, &hi);
            const std::string line = crash.substr(0, crash.find("\n"));
            char tail[96];
            if (std::strcmp(c.place, "?") == 0) {
                std::snprintf(tail, sizeof(tail), " module=? base=0x");
                CHECK(addr == 0x10 && contains(line, tail), "%s: modulon kívüli cím", c.what);
            } else {
                std::snprintf(tail, sizeof(tail), " module=%s%llx base=0x", c.place, addr - lo);
                CHECK(lo < hi && addr >= lo && addr < hi, "%s: a cím a hibázó modulban van", c.what);
                CHECK(contains(line, tail), "%s: a modul és az eltolás (%s)", c.what, tail);
            }
            const size_t bp = line.rfind(" base=0x");
            const unsigned long long base = bp == std::string::npos ? 0 : std::strtoull(line.c_str() + bp + 8, nullptr, 16);
            CHECK(base != 0 && (base & 0xFFFF) == 0 && (*c.function == 0 || base == lo), "%s: a főprogram betöltési címe", c.what);
            if (haveLookup) {
                const std::string found = lookUpSymbol(self, line);
                CHECK(*c.function ? contains(found, c.function) : (contains(found, "nem a főprogram") || contains(found, "nem esik betöltött")),
                      "%s: visszakeresés → %s", c.what, found.substr(0, found.find_first_of("\r\n")).c_str());
            }
            CHECK(contains(crash, "thread=never-beat"), "%s: a szálak listája is kiíródott", c.what);
            // A művelet, a hibás cím és az összeomlott szál a sor végén
            const std::string mode = c.mode;
            std::string page = "?";
            if (const size_t q = logText.find("[Gyermek] lap "); q != std::string::npos) page = logText.substr(q + 14, logText.find_first_of("\r\n", q) - q - 14);
            const std::string end = mode == "crash-av" ? " access=write at=0x8 crashed=?" : mode == "crash-av-thread" ? " access=write at=0x8 crashed=t-writer"
                                  : mode == "crash-av-text" ? " access=read at=unmapped crashed=?" : mode == "crash-av-page" ? " access=read at=" + page + " crashed=?"
                                  : mode == "crash-wild" ? " access=execute at=0x10 crashed=?" : mode == "crash-stack-thread" || mode == "crash-stack-tight" ? " crashed=t-overflow" : " crashed=?";
            const std::string got = line.substr(0, line.find_last_not_of("\r") + 1);
            CHECK(got.size() > end.size() && got.compare(got.size() - end.size(), end.size(), end) == 0 &&
                      (c.code == 0xC0000005 || !contains(got, "access=")), "%s: a sor vége „%s”", c.what, end.c_str());
        } else {
            CHECK(crash.empty(), "%s: nincs bejegyzés (a rendszer nem hív kezelőt)", c.what);
        }

        // A következő indítás jelentése: a meglévő crash mezőben, személyes adat nélkül
        bool abnormal = false;
        std::string rep;
        startNext(dir, log, true, abnormal, rep);
        CHECK(abnormal, "%s: a következő indítás rendellenes véget lát", c.what);
        json::Value v;
        const json::Value* field = json::parse(rep, v) ? v.get("crash") : nullptr;
        const std::string sent = field ? field->str : std::string("?");
        CHECK(c.recorded ? sent == crash && !sent.empty() : sent.empty(), "%s: a jelentés crash mezője a crash.txt szövege", c.what);
        const aq::report::ScrubContext sys = aq::report::systemScrubContext();
        bool personal = contains(sent, "\\") || contains(sent, dir.filename().string());
        for (const auto* list : { &sys.users, &sys.hosts, &sys.homes })
            for (const auto& s : *list) if (s.size() >= 3 && contains(sent, s)) personal = true;
        CHECK(!personal, "%s: a crash mezőben nincs útvonal, felhasználónév, gépnév", c.what);
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
}
#endif

// [16] A macOS-motor sorának figyelése (queue_watch.hpp): csak az egyetlen, túl hosszú lépés beragadás
static int64_t g_awake = 0;   // az alvás idejét nem számoló óra (mint a CLOCK_UPTIME_RAW)

static void testQueueWatch() {
    std::printf("\n[16] A motor sorának beragadása és a téves riasztások\n");
    constexpr int64_t kSec = 1'000'000'000LL;
    using aq::wd::QueueWatch;
    aq::wd::Registry reg;
    aq::wd::Watchdog wd(reg, 5.0);
    g_awake = 100 * kSec;
    QueueWatch q("t-queue", [] { return g_awake; }, &reg);
    // A szívverés a valódi órát írja, ezért az őrszem ideje ehhez képest telik
    int64_t base = aq::wd::nowNs();
    CHECK(wd.check(base + 3600 * kSec).empty() && !q.stuck(10.0), "a tétlen sor egy óra múlva sem beragadt");
    {
        QueueWatch::Task t(q, "lassú eszköz, 1. lépés");
        bool alarm = false;
        for (int i = 0; i < 8; ++i) {   // 8 lépés, egyenként 4 s: a teljes felépítés 32 s
            base = aq::wd::nowNs();
            g_awake += 4 * kSec;
            alarm = alarm || !wd.check(base + 4 * kSec).empty() || q.stuck(10.0);
            q.step("lassú eszköz, következő lépés");
        }
        CHECK(!alarm, "lassú eszköz: 32 s-os felépítés 4 s-os lépésekkel nem riaszt");
    }
    {
        QueueWatch::Task t(q, "indulás");
        q.step("mac-engine: AudioDeviceStart");
        base = aq::wd::nowNs();
        g_awake += 6 * kSec;
        const auto e = wd.check(base + 6 * kSec);
        CHECK(e.size() == 1 && !e[0].recovered && e[0].label == "mac-engine: AudioDeviceStart", "6 s egy hívásban: naplósor, a hívás nevével");
        CHECK(!q.stuck(10.0), "6 s-nál a felület még nem jelez hibát (kizárólagos megnyitás, lassú eszköz)");
        CHECK(wd.check(base + 7 * kSec).empty(), "ugyanarról a beragadásról nincs második naplósor");
        g_awake += 5 * kSec;
        CHECK(q.stuck(10.0), "11 s-nál a felület is jelez");
    }
    CHECK(!q.stuck(10.0), "ha a lépés mégis lefut, a jelzés magától megszűnik");
    {
        const auto e = wd.check(aq::wd::nowNs());
        CHECK(e.size() == 1 && e[0].recovered && !e[0].stopped, "a napló: ismét jelez");
    }
    {
        // Alvás egy lépés közben: az őrszem az ébredéstől számol, a felület órája alvás közben áll
        QueueWatch::Task t(q, "alvás előtt");
        base = aq::wd::nowNs();
        g_awake += 2 * kSec;
        const int64_t wake = base + 2 * 3600 * kSec;
        wd.resetAfterSuspend(wake);
        CHECK(wd.check(wake + 3 * kSec).empty() && !q.stuck(10.0), "két óra alvás után 3 s-mal nincs riasztás");
        CHECK(wd.check(wake + 6 * kSec).size() == 1, "ha az ébredés után sem halad, 5 s után riaszt");
    }
}

// ------------------------------------------------------------------------------------------------ [16]
static void testInputPermission() {
    std::printf("[16] Mikrofonengedély a kimenet megnyitása előtt (input_permission.hpp)\n");
    using aq::inperm::Access;
    using aq::inperm::Client;
    using aq::inperm::Gate;
    using aq::inperm::Step;
    const Client E = Client::Engine, P = Client::Player;
    {
        Gate g;
        CHECK(g.next(E, false, false, Access::Undecided) == Step::Open, "bemenet nélküli kimenet: nincs kérdés");
        CHECK(g.next(E, true, false, Access::Granted) == Step::Open, "megadott engedély: nyitható");
        CHECK(g.next(E, true, false, Access::Denied) == Step::Open, "elutasítva is nyitható");
        CHECK(g.next(E, true, false, Access::Unavailable) == Step::Open && !g.asking(), "nem lekérdezhető: úgy nyit, mint eddig");
    }
    {
        Gate g;
        CHECK(g.next(E, true, false, Access::Undecided) == Step::Ask, "nincs döntés: kérni kell, az eszköz zárva marad");
        CHECK(g.next(E, true, false, Access::Undecided) == Step::Wait, "újraépítés közben nincs második kérdés");
        CHECK(!g.takeReady(E) && g.waiting(E), "válasz nélkül a motor nem indul");
        CHECK(g.answered(Access::Denied) && g.takeReady(E) && !g.waiting(E), "a válasz után a motor indul");
        CHECK(!g.takeReady(E), "egy válasz egyszer indít");
        CHECK(g.next(E, true, false, Access::Undecided) == Step::Open, "elavult lekérdezésnél is a válasz számít");
        CHECK(!g.answered(Access::Granted), "a második válasz (lekérdezés és kérés együtt) nem számít");
    }
    {
        Gate g;   // a motor és a lejátszó közös kapuja
        CHECK(g.next(E, true, false, Access::Undecided) == Step::Ask && g.next(P, true, false, Access::Undecided) == Step::Wait,
              "a motor kérése közben a lejátszó nem kérdez újra");
        CHECK(g.next(P, false, false, Access::Undecided) == Step::Open && g.waiting(E) && !g.waiting(P),
              "a lejátszó bemenet nélküli kimenete szól, a motor tovább vár");
        g.next(P, true, false, Access::Undecided);
        CHECK(g.answered(Access::Granted) && g.takeReady(E) && !g.waiting(P), "egy válasz mindkettőnek szól");
        CHECK(g.next(P, true, false, Access::Undecided) == Step::Open, "a lejátszó a válasz után nyithat");
    }
    {
        Gate g;
        g.next(E, true, false, Access::Undecided);
        g.next(P, true, false, Access::Undecided);
        g.stopWaiting(P);
        CHECK(!g.waiting(P) && g.waiting(E) && g.asking(), "kimenetváltás után a lejátszó már nem vár, a motor és a kérés marad");
        CHECK(g.next(P, true, false, Access::Undecided) == Step::Wait && g.waiting(P), "visszaváltva újra vár, második kérdés nélkül");
    }
    {
        Gate g;
        g.next(E, true, false, Access::Undecided);
        CHECK(g.next(E, false, false, Access::Undecided) == Step::Open, "várakozás közben bemenet nélküli kimenetre váltva szól");
        CHECK(g.answered(Access::Granted) && !g.takeReady(E), "a kései válasz nem szakítja meg a már szóló kimenetet");
        CHECK(g.next(E, true, false, Access::Undecided) == Step::Open, "visszaváltva a válasz érvényes");
    }
    {
        Gate g;
        g.next(E, true, false, Access::Undecided);
        g.answered(Access::Granted);
        CHECK(g.next(E, true, false, Access::Granted) == Step::Open && !g.takeReady(E), "ha a motor közben magától nyitott, nincs második indítás");
    }
    {
        Gate g;
        CHECK(g.next(P, true, false, Access::Undecided) == Step::Ask && g.answered(Access::Unavailable), "a kérés nem indítható");
        CHECK(g.next(P, true, false, Access::Undecided) == Step::Open, "nem kérhető engedély: nincs végtelen várakozás");
    }
    {
        Gate g;   // BlackHole: a hang maga is bemenetről jön
        CHECK(g.next(E, false, true, Access::Undecided) == Step::Ask, "bemeneti forrás: a kimenettől függetlenül kérdez");
        CHECK(g.answered(Access::Denied) && g.next(E, false, true, Access::Denied) == Step::Refuse, "elutasított forrást nem nyit meg");
        CHECK(g.next(E, false, true, Access::Granted) == Step::Open, "a később megadott engedély érvényes");
    }
}

int main(int argc, char** argv) {
    if (argc >= 5 && std::strcmp(argv[1], "--child") == 0) return runChild(argv[2], argv[3], argv[4]);
    uint32_t seed = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    if (const char* s = std::getenv("AQ_CHECK_SEED"); s && *s) seed = static_cast<uint32_t>(std::strtoul(s, nullptr, 10));
    std::printf("test_watchdog (AQ_CHECK_SEED=%u)\n", seed);
    testWatchdogBasic();
    testBridgeStall();
    testScrub(seed);
    testAbnormalEnd(argv[0]);
    testSetting();
    testScrubKernelVersion();
    testDeviceFormat();
    testCleanExitPaths();
    testPrivacyBridgeDmiUsb();
    testShutdownSessionAndStateRecovery();
    testProcessSuspendProtection();
    testConcurrentStateRead();
    testIoStartGuard();
    testStallEndKinds();
#ifdef _WIN32
    testWindowsCrashKinds(argv[0]);
#endif
    testQueueWatch();
    testInputPermission();
    std::printf("\n%s (%d hiba)\n", g_fail == 0 ? "MINDEN TESZT SIKERES" : "SIKERTELEN", g_fail);
    return g_fail == 0 ? 0 : 1;
}
