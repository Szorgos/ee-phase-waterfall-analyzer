/**
 * @file test_video_queue.cpp
 * @brief Videó a lejátszási sorban, motoroldal: a valódi FilePlayer, PlayQueue, VideoController és VideoStore, utánzott
 *        felülettel (gazda) és hangkimenettel. A gazda saját szálon válaszol, mint a híd; a hangkimenet számolja, ha zene
 *        indulna, miközben a videó még szólhat.
 */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <thread>

#include "film_folder.hpp"
#include "film_series.hpp"
#include "library_bridge.hpp"
#include "live_source.hpp"
#include "play_queue.hpp"
#include "video_controller.hpp"
#include "video_types.hpp"

using namespace ee_analyzer;
using player::FilePlayer;
using player::PlayQueue;
using player::QueueItem;
using player::VideoController;
using player::VideoStore;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

static bool waitUntil(const std::function<bool()>& p, int ms = 5000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!p()) {
        if (std::chrono::steady_clock::now() > end) return p();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static json::Value J(const std::string& s) { json::Value v; json::parse(s, v); return v; }

/** Utánzott felület: üzenetet kap, és a saját szálán válaszol (mint a híd szála). */
struct Host {
    explicit Host(uint64_t id) : client(id) { th = std::thread([this] { loop(); }); }
    ~Host() { halt(); }
    void halt() { { std::lock_guard<std::mutex> l(m); quit = true; } cv.notify_all(); if (th.joinable()) th.join(); }
    void receive(const std::string& text) {
        { std::lock_guard<std::mutex> l(m); in.push_back(text); log.push_back(text); }
        cv.notify_all();
    }
    void post(const std::string& type, const std::string& body) {   // üzenet a motornak, a gazda szálán
        { std::lock_guard<std::mutex> l(m); out.push_back({ type, body }); }
        cv.notify_all();
    }
    void event(uint64_t token, const std::string& rest) { post("video_event", "{\"token\":" + std::to_string(token) + "," + rest + "}"); }
    void ready(const std::string& extra = "") {
        post("video_host", "{\"ready\":true,\"mpv\":\"0.41.0\",\"decoders\":[\"h264\"],\"screens\":[{\"id\":\"HDMI-1\",\"name\":\"Tévé\",\"width\":3840,"
                           "\"height\":2160,\"primary\":true,\"hdr\":true}]" + extra + "}");
    }
    int count(const std::string& what) { std::lock_guard<std::mutex> l(m); int n = 0; for (auto& s : log) n += s.find(what) != std::string::npos; return n; }
    std::string last(const std::string& what) {
        std::lock_guard<std::mutex> l(m);
        for (auto it = log.rbegin(); it != log.rend(); ++it) if (it->find(what) != std::string::npos) return *it;
        return "";
    }
    void loop() {
        std::unique_lock<std::mutex> l(m);
        while (!quit) {
            cv.wait(l, [&] { return quit || !in.empty() || !out.empty(); });
            while (!quit && (!in.empty() || !out.empty())) {
                if (!out.empty()) {
                    auto o = out.front(); out.pop_front();
                    l.unlock(); ctl->hostMessage(client, o.first, J(o.second)); l.lock();
                    continue;
                }
                const json::Value v = J(in.front()); in.pop_front();
                l.unlock(); handle(v); l.lock();
            }
        }
    }
    void handle(const json::Value& v) {
        if (!v.get("token")) return;   // pl. a filmek listája
        const uint64_t t = static_cast<uint64_t>(v.get("token")->num);
        if (v.get("type")->str == "video_open") {
            if (openDelayMs) sleepMs(openDelayMs);
            audible = false;   // az új megnyitás leváltja a régi filmet
            token = t;
            const std::string path = v.get("path")->str;
            if (path.find("rossz") != std::string::npos) return send(t, "\"event\":\"error\",\"code\":\"not_media\"");
            if (path.find("h265") != std::string::npos) return send(t, "\"event\":\"error\",\"code\":\"no_decoder\",\"codec\":\"hevc\"");
            audible = true;
            pos = v.get("start")->num;
            send(t, "\"event\":\"loaded\",\"duration\":600,\"width\":1920,\"height\":1080,\"fps\":24,\"vcodec\":\"h264\",\"chapters\":[{\"t\":0,\"title\":\"1\"},{\"t\":60,\"title\":\"2\"}]" + tracks);
            position(true);
            return;
        }
        const std::string a = v.get("action")->str;
        if (a == "stop") {
            if (deaf) return;
            if (stopDelayMs) sleepMs(stopDelayMs);
            if (t == token) { audible = false; }
            send(t, "\"event\":\"stopped\"");
        } else if (a == "pause") { if (pauseDelayMs) sleepMs(pauseDelayMs); audible = false; position(false); }
        else if (a == "play") { audible = true; if (v.get("position")) pos = v.get("position")->num; position(true); }
        else if (a == "seek") { pos = v.get("position")->num; position(true); }
    }
    void send(uint64_t t, const std::string& rest) { ctl->hostMessage(client, "video_event", J("{\"token\":" + std::to_string(t) + "," + rest + "}")); }
    void position(bool playing) { send(token, "\"event\":\"position\",\"position\":" + std::to_string(pos) + ",\"playing\":" + (playing ? "true" : "false")); }
    void end() { audible = false; event(token, "\"event\":\"ended\""); }

    VideoController* ctl = nullptr;
    uint64_t client;
    std::atomic<uint64_t> token{ 0 };
    std::atomic<bool> audible{ false }, deaf{ false };
    std::atomic<int> stopDelayMs{ 0 }, openDelayMs{ 0 }, pauseDelayMs{ 0 };
    double pos = 0;
    std::string tracks;              // a film sávjai a "loaded" eseményben
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::string> in;
    std::deque<std::pair<std::string, std::string>> out;
    std::vector<std::string> log;
    bool quit = false;
    std::thread th;
};

/** Hangkimenet saját szállal; számolja, ha zene szólna, miközben a gazda hangja is szólhat. */
struct Out final : player::PlayerOutput {
    std::function<bool()> videoAudible;
    std::atomic<int> overlaps{ 0 };
    std::atomic<bool> active{ false }, quit{ false };
    std::mutex m;
    RenderFn render;
    std::thread th{ [this] {
        std::vector<float> b(960);
        while (!quit) {
            { std::lock_guard<std::mutex> l(m); if (active && render) { render(b.data(), 480); if (videoAudible && videoAudible()) ++overlaps; } }
            sleepMs(1);
        }
    } };
    ~Out() override { quit = true; th.join(); }
    bool open(uint32_t, RenderFn r, std::string*) override { std::lock_guard<std::mutex> l(m); render = std::move(r); active = false; return true; }
    void close() override { std::lock_guard<std::mutex> l(m); render = nullptr; active = false; }
    void setActive(bool a) override { std::lock_guard<std::mutex> l(m); active = a; }
    void lock() override { m.lock(); }
    void unlock() override { m.unlock(); }
};

static fs::path g_dir;
static std::string file(const std::string& name) {
    const auto u = (g_dir / fs::path(std::u8string(name.begin(), name.end()))).make_preferred().u8string();
    return std::string(u.begin(), u.end());
}
static void wav(const std::string& name, double seconds) {
    const uint32_t rate = 48000, n = static_cast<uint32_t>(seconds * rate) * 4;
    std::ofstream f(g_dir / name, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f << "RIFF"; u32(36 + n); f << "WAVEfmt "; u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16); f << "data"; u32(n);
    f << std::string(n, '\1');
}

/** A motor összeállítása, mint a pipewire_plugin.cpp-ben. */
struct Rig {
    Out* out = new Out;
    FilePlayer fp{ std::unique_ptr<player::PlayerOutput>(out) };
    std::string videosDoc, queueDoc;
    std::mutex docM;   // a tárat a sor szála is írja
    std::atomic<int> saves{ 0 };
    bool saved(const std::string& part) { std::lock_guard<std::mutex> lk(docM); return videosDoc.find(part) != std::string::npos; }
    VideoStore store{ [this](const std::string& d) { { std::lock_guard<std::mutex> lk(docM); videosDoc = d; } ++saves; } };
    std::atomic<int> silenced{ 0 }, resolvedVideoAsMusic{ 0 };
    std::atomic<double> peak{ 0.0 };
    PlayQueue* qp = nullptr;
    static inline bool askDevice = false;   // a kimenet neve megnyitáskor derül ki (Windows)
    std::string device;
    Host a{ 1 }, b{ 2 };   // a ctl előtt: a listákat küldő szála a megszűnéséig írhat nekik
    VideoController ctl;
    PlayQueue q;
    Rig() : ctl(store, config()),
            q(fp, [this](const std::string& id, std::string& p) {
                if (VideoStore::isVideoId(id)) return store.resolve(id, p);
                p = file(id);
                return fs::exists(g_dir / id);
            }, [this](const std::string& d) { queueDoc = d; }) {
        a.ctl = b.ctl = &ctl;
        qp = &q;
        q.setVideoOutput(&ctl);
        out->videoAudible = [this] { return a.audible || b.audible; };
        fp.setBeforePlayCallback([this] { ctl.stopForOther(); });
        fp.setPlayGate([this] { return std::string(ctl.running() ? "stop_timeout" : ""); });
    }
    ~Rig() { fp.setPlayGate(nullptr); fp.setBeforePlayCallback(nullptr); a.halt(); b.halt(); q.setVideoOutput(nullptr); fp.stop(); }   // a híd előbb áll le, mint a sor
    VideoController::Config config() {
        VideoController::Config c;
        c.send = [this](uint64_t to, const std::string& t) { (to == 1 ? a : b).receive(t); };
        c.silenced = [this] { ++silenced; };
        c.inputPeak = [this] { return peak.load(); };
        if (askDevice) c.deviceNow = [this] { return device; };
        c.ended = [this](uint64_t t) { if (qp) qp->videoEnded(t); };
        c.failed = [this](uint64_t t, bool f) { if (qp) qp->videoFailed(t, f); };
        return c;
    }
    void host(const std::string& extra = "") { a.ready(extra); waitUntil([&] { return ctl.canOpen(nullptr); }); }
    QueueItem v(const std::string& name) {
        QueueItem it; std::string e;
        if (!store.add(file(name), it, &e)) std::printf("  (nem vehető fel: %s: %s)\n", name.c_str(), e.c_str());
        return it;
    }
    static QueueItem mu(const std::string& name) { QueueItem it; it.id = it.title = name; return it; }
    std::string status() { const json::Value v = J(ctl.stateJson()); return v.get("status")->str; }
    std::string error() { const json::Value v = J(ctl.stateJson()); return v.get("error") ? v.get("error")->str : ""; }
    bool videoPlays(int index) { return waitUntil([&] { return a.audible && ctl.info().playing && q.currentIndex() == index; }); }
    bool musicPlays(int index) { return waitUntil([&] { return fp.isPlaying() && q.currentIndex() == index && !ctl.running(); }); }
};

static void testMixed() {
    std::printf("[1] Zene, videó, zene egy sorban\n");
    Rig r; r.host();
    r.q.play({ Rig::mu("rovid.wav"), r.v("film.mkv"), Rig::mu("hosszu.wav") }, 0);
    CHECK(r.musicPlays(0), "az első szám szól");
    CHECK(r.videoPlays(1), "a szám vége után a videó magától indul");
    CHECK(!r.fp.hasTrack() && r.q.mediaInfo().video && r.q.mediaInfo().canNext && r.q.mediaInfo().canPrevious, "a zene leállt, a „most szól” a videóé");
    r.a.stopDelayMs = 200;
    r.a.end();
    CHECK(r.musicPlays(2), "a film végén a következő szám indul");
    CHECK(r.out->overlaps == 0, "zene és videó egyszer sem szólt együtt (%d átfedés)", r.out->overlaps.load());
    r.q.command("previous", 0);
    CHECK(r.videoPlays(1), "„előző”: vissza a videóra");
    const auto t0 = std::chrono::steady_clock::now();
    r.q.command("next", 0);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 100 && r.q.currentIndex() == 2, "„következő”: a hívó nem várja meg a videó leállását (%lld ms)", static_cast<long long>(ms));
    CHECK(r.musicPlays(2) && r.out->overlaps == 0, "a zene a visszajelzés után szól");
}

/** Windowson a kimenet futás közben váltható: minden film a megnyitáskor érvényes eszközt kapja; különben a rögzítettet. */
static void testDevice() {
    std::printf("[1b] A hangkimenet neve\n");
    const auto sent = [](Rig& r) {
        std::lock_guard<std::mutex> l(r.a.m);
        for (auto it = r.a.log.rbegin(); it != r.a.log.rend(); ++it)
            if (const json::Value v = J(*it); v.get("type")->str == "video_open") return v.get("device")->str;
        return std::string("-");
    };
    {
        Rig r; r.host();
        r.q.play({ r.v("film.mkv") }, 0);
        CHECK(r.videoPlays(0) && sent(r) == "aqulify_sink", "alapból a rögzített név");
    }
    Rig::askDevice = true;
    {
        Rig r; r.host();
        r.device = "{0.0.0.00000000}.{aaaa}";
        r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
        CHECK(r.videoPlays(0) && sent(r) == "{0.0.0.00000000}.{aaaa}", "a megnyitáskor választott eszköz");
        r.device.clear();
        r.q.next();
        CHECK(r.videoPlays(1) && sent(r).empty(), "váltás után a következő film már az újat kapja (üres: az alapértelmezett)");
    }
    Rig::askDevice = false;
}

/** macOS: aktív keresztváltónál a film nem szólhat (teljes sávot adna minden hangszóróra). */
static void testRefuse() {
    std::printf("Tiltott film (keresztváltó)\n");
    std::vector<std::string> sent;
    std::string why;
    VideoStore store;
    VideoController::Config c;
    c.send = [&](uint64_t, const std::string& s) { sent.push_back(s); };
    c.refuse = [&] { return why; };
    VideoController ctl(store, c);
    json::Value host;
    json::parse(R"({"ready":true,"mpv":"0.42","decoders":[],"screens":[]})", host);
    ctl.hostMessage(1, "video_host", host);
    QueueItem item;
    item.kind = QueueItem::Kind::Video;
    item.id = "v_1";
    std::string e;
    why = "crossover";
    CHECK(!ctl.canOpen(&e) && e == "crossover" && !ctl.open("/film.mkv", item, 1, &e) && sent.empty(), "bekapcsolt keresztváltónál el sem indul, és megmondja az okát");
    why.clear();
    CHECK(ctl.open("/film.mkv", item, 1, &e) && ctl.running(), "kikapcsolva indul");
    ctl.queueTick();
    CHECK(ctl.hasTrack(), "és megy tovább");
    sent.clear();
    why = "crossover";
    ctl.queueTick();
    CHECK(!ctl.hasTrack() && sent.size() == 1 && sent[0].find("\"action\":\"stop\"") != std::string::npos && ctl.stateJson().find("\"crossover\"") != std::string::npos,
          "film közben bekapcsolva: a film leáll, az ok az állapotban van");
    why.clear();
    json::Value stopped;
    json::parse(R"({"token":1,"event":"stopped"})", stopped);
    ctl.hostMessage(1, "video_event", stopped);
    CHECK(ctl.open("/film.mkv", item, 2, &e), "a tiltás végén újra indul");
    why = "measuring";
    ctl.stopForOther();
    CHECK(!ctl.hasTrack() && ctl.stateJson().find("\"measuring\"") != std::string::npos, "ha a mérőjel megnyitása előzi meg, az ok akkor is látszik");
}

static void testEndPolicy() {
    std::printf("[2] Sor vége, ismétlés, keverés, utólag hozzáadott videó\n");
    Rig r; r.host();
    r.q.play({ Rig::mu("rovid.wav") }, 0);
    waitUntil([&] { return r.fp.state() == FilePlayer::State::Ended; });
    sleepMs(600);
    r.q.add({ r.v("film.mkv") }, false);
    sleepMs(700);
    CHECK(!r.a.audible && r.a.count("video_open") == 0, "véget ért sorhoz hozzáadott videó nem indul el magától");
    r.q.jump(1);
    CHECK(r.videoPlays(1), "kézzel elindítva megy");
    r.q.setRepeat(PlayQueue::Repeat::One);
    r.a.end();
    CHECK(waitUntil([&] { return r.a.count("video_open") == 2; }) && r.videoPlays(1), "egy tétel ismétlése: a film újraindul");
    r.q.setRepeat(PlayQueue::Repeat::All);
    r.a.end();
    CHECK(r.musicPlays(0), "az egész sor ismétlése: a film után az első szám");
    r.q.setRepeat(PlayQueue::Repeat::Off);
    CHECK(r.videoPlays(1), "utána ismét a videó");
    r.a.end();
    CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(500), r.a.count("video_open") == 3) && !r.fp.isPlaying(), "a sor végén megáll");
    r.q.setShuffle(true);
    r.q.play({ r.v("film.mkv"), Rig::mu("rovid.wav"), r.v("masik.mp4"), Rig::mu("rovid2.wav") }, 0);
    std::vector<int> seen;
    for (int i = 0; i < 4; ++i) {
        if (!waitUntil([&] { return r.q.currentIndex() == i && (r.fp.isPlaying() || r.ctl.info().playing); })) break;
        seen.push_back(i);
        if (r.a.audible) r.a.end();
    }
    CHECK(seen.size() == 4 && r.out->overlaps == 0, "keverve is végigmegy mind a négy tétel (%zu)", seen.size());
}

static void testErrors() {
    std::printf("[3] Hibák\n");
    {
        Rig r;
        std::string e;
        const bool only = r.q.play({ r.v("film.mkv") }, 0, &e);
        CHECK(!only && e == "no_host", "nyitott felület nélkül érthető hiba (%s)", e.c_str());
        r.q.play({ Rig::mu("hosszu.wav"), r.v("film.mkv") }, 0);
        r.musicPlays(0);
        r.q.jump(1, &e);
        CHECK(r.fp.isPlaying(), "ha a videó nem indulhat, a szóló zene nem áll le");
        CHECK(r.q.play({ r.v("film.mkv"), Rig::mu("hosszu.wav") }, 0) && r.musicPlays(1), "a videót átugorva a zene megy");
        r.a.post("video_host", "{\"ready\":false}");
        waitUntil([&] { std::string x; r.ctl.canOpen(&x); return x == "no_player"; });
        r.q.jump(0, &e);
        CHECK(!r.a.count("video_open"), "lejátszókönyvtár nélküli felület nem kap megnyitást");
    }
    Rig r; r.host();
    r.q.play({ r.v("rossz.mkv"), r.v("film.mkv") }, 0);
    CHECK(r.videoPlays(1), "hibás fájl után a következő indul");
    r.q.play({ r.v("rossz.mkv"), Rig::mu("hosszu.wav") }, 0);
    CHECK(r.musicPlays(1) && r.out->overlaps == 0, "hibás film után zene is");
    r.q.play({ r.v("h265.mkv"), Rig::mu("hosszu.wav") }, 0);
    CHECK(waitUntil([&] { return r.error() == "no_decoder"; }) && (sleepMs(400), !r.fp.isPlaying()) &&
          r.ctl.stateJson().find("\"codec\":\"hevc\"") != std::string::npos, "hiányzó dekódernél megáll, és megmondja, mi hiányzik");
    CHECK(r.q.jump(1) && r.musicPlays(1), "utána a zene elindítható");
    r.q.play({ r.v("rossz.mkv") }, 0);
    r.q.setRepeat(PlayQueue::Repeat::One);
    sleepMs(600);
    CHECK(r.a.count("rossz.mkv\",\"start") <= 6, "egyetlen hibás film ismétlésnél sem indul újra végtelenül");

    Rig m; m.host();   // film közben eltűnt meghajtó
    m.q.play({ m.v("film.mkv"), Rig::mu("hosszu.wav") }, 0);
    m.videoPlays(0);
    m.a.audible = false;
    m.a.event(m.a.token, "\"event\":\"error\",\"code\":\"read\",\"position\":123.5");
    CHECK(waitUntil([&] { return m.error() == "read"; }) && (sleepMs(400), !m.fp.isPlaying()), "eltűnt meghajtónál megáll, a sor nem lép tovább");
    CHECK(m.store.resumeAt(m.v("film.mkv").id) > 123, "a hely megmarad");
    CHECK(m.q.jump(0) && waitUntil([&] { return m.a.count("\"start\":123.5") == 1; }), "a Lejátszás onnan folytatja");
}

static void testTooLoud() {
    std::printf("[3b] Túlvezérelt lekevert hang\n");
    Rig r; r.host();
    const auto loud = [&] { return r.ctl.stateJson().find("\"tooLoud\":true") != std::string::npos; };
    const auto play = [&] { r.a.event(r.a.token, "\"event\":\"position\",\"position\":5,\"playing\":true"); };
    r.peak = 1.5;   // az előző hang csúcsa: az indulás utáni első másodpercben még nem számít
    r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
    r.videoPlays(0);
    play();
    sleepMs(300);
    CHECK(!loud(), "indulás után a régi hang csúcsa nem számít");
    r.peak = 1.0;
    sleepMs(VideoController::kPeakSettleMs);
    CHECK(!loud(), "pontosan teljes kivezérlésnél nincs jelzés");
    r.peak = 1.17;
    CHECK(waitUntil(loud, 2000), "1,0 fölötti csúcsnál jelez");
    r.peak = 0.4;
    sleepMs(200);
    CHECK(loud(), "a jelzés a filmnél megmarad");
    r.ctl.set(J("{\"key\":\"aid\",\"value\":2}"), false);
    CHECK(!loud(), "másik hangsávnál újra kell nézni");
    r.peak = 1.3;
    play();
    CHECK(waitUntil(loud, 3000), "az új sávnál is jelez");
    r.peak = 0.2;
    r.q.jump(1);
    CHECK(r.videoPlays(1) && !loud(), "a következő film tiszta lappal indul");
}

static void testStopTimeout() {
    std::printf("[4] A felület nem jelez vissza\n");
    Rig r; r.host();
    r.q.play({ r.v("film.mkv"), Rig::mu("hosszu.wav") }, 0);
    r.videoPlays(0);
    r.a.deaf = true;
    r.q.jump(1);
    CHECK(waitUntil([&] { return r.error() == "stop_timeout"; }, 4000) && !r.fp.isPlaying() && r.out->overlaps == 0, "a zene nem indul rá a videóra, a hiba látszik");
    r.a.audible = false;
    r.ctl.hostGone(1);
    CHECK(r.q.jump(1) && r.musicPlays(1), "a kapcsolat megszűnése után a zene megy");
}

static void testHostLoss() {
    std::printf("[5] A felület eltűnése és visszatérése\n");
    Rig r; r.host();
    r.q.play({ r.v("film.mkv") }, 0);
    r.videoPlays(0);
    const uint64_t t = r.a.token, item = r.ctl.currentToken();
    r.a.pos = 12.5; r.a.event(t, "\"event\":\"position\",\"position\":12.5,\"playing\":true");
    waitUntil([&] { return r.ctl.position() >= 12.5; });
    r.ctl.hostGone(1);
    sleepMs(300);
    r.a.ready(",\"token\":" + std::to_string(t));
    sleepMs(1800);
    CHECK(r.ctl.currentToken() == item && r.a.count("video_open") == 1, "rövid kimaradás után ugyanaz a tétel folytatódik");
    r.a.event(t, "\"event\":\"position\",\"position\":300,\"playing\":true,\"seeking\":true");
    waitUntil([&] { return r.ctl.position() >= 300; });
    sleepMs(400);
    CHECK(r.ctl.position() == 300 && r.ctl.info().playing, "tekerés közben a hely áll, a „lejátszás” jelzés megmarad (%.2f s)", r.ctl.position());
    r.a.event(t, "\"event\":\"position\",\"position\":300.1,\"playing\":true");
    CHECK(waitUntil([&] { return r.ctl.position() > 300.3; }), "megérkezés után megint halad");
    r.a.event(t, "\"event\":\"position\",\"position\":13,\"playing\":true");
    waitUntil([&] { return r.ctl.info().playing && r.ctl.position() < 20; });
    r.ctl.hostGone(1);
    CHECK(waitUntil([&] { return !r.ctl.hasTrack(); }, 3000) && r.error() == "host_lost", "tartós kimaradás: a videó leálltnak számít");
    r.a.ready(",\"token\":" + std::to_string(t));
    CHECK(waitUntil([&] { return r.a.count("\"action\":\"stop\"") == 1; }), "a későn visszatérő felület leállítást kap");
    r.q.command("play", 0);
    CHECK(r.videoPlays(0) && r.a.pos >= 13 && r.a.pos < 16, "a „lejátszás” onnan folytatja, ahol tartott (%.1f s)", r.a.pos);
}

static void testTwoHosts() {
    std::printf("[6] Két felület, régi jelű események, beállítások\n");
    Rig r; r.host();
    r.b.ready(); sleepMs(50);
    r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
    CHECK(waitUntil([&] { return r.b.audible.load(); }) && r.a.count("video_open") == 0, "a filmet csak az utoljára jelentkezett felület kapja meg");
    const uint64_t old = r.b.token;
    r.a.event(old, "\"event\":\"ended\"");
    sleepMs(50);
    CHECK(r.b.token == old && r.status() == "playing", "másik felület eseménye nem számít");
    r.q.jump(1);
    waitUntil([&] { return r.b.token != old && r.status() == "playing"; });
    r.b.event(old, "\"event\":\"ended\"");
    sleepMs(50);
    CHECK(r.status() == "playing", "a régi tétel eseménye kiesik");
    auto set = [&](const char* k, const char* v) { r.ctl.set(J(std::string("{\"key\":\"") + k + "\",\"value\":" + v + "}"), false); sleepMs(20); };
    set("sid", "2"); set("speed", "1.5"); set("chapter", "1"); set("rotate", "90"); set("aspect", "\"fill\""); set("screen", "\"HDMI-1\"");
    CHECK(r.b.count("\"action\":\"set\"") == 6, "az érvényes beállítások átmennek (%d)", r.b.count("\"action\":\"set\""));
    set("sid", "-7"); set("speed", "99"); set("chapter", "2"); set("rotate", "45"); set("aspect", "\"x\""); set("screen", "\"nincs\"");
    set("ismeretlen", "1"); set("speed", "\"1; quit\""); set("step", "1");
    CHECK(r.b.count("\"action\":\"set\"") == 6 && r.b.count("\"action\":\"step\"") == 0, "a hibás vagy ismeretlen értékek nem");
    set("resume", "false");
    r.ctl.set(J("{\"key\":\"resume\",\"value\":true}"), true);
    CHECK(!r.store.resume(), "a folytatás megjegyzése távolról nem kapcsolható");
    r.ctl.hostMessage(77, "video_event", J("{\"token\":" + std::to_string(r.b.token) + ",\"event\":\"ended\"}"));
    CHECK(r.status() == "playing", "be nem jelentkezett kapcsolat eseménye nem számít");
    const std::string all = r.ctl.stateJson() + r.q.json() + r.q.statusJson() + r.queueDoc + media::toJson(r.q.mediaInfo());
    CHECK(all.find("masik.mp4") == std::string::npos && all.find(g_dir.filename().string()) == std::string::npos, "útvonal egyik kifelé menő üzenetben sincs");
}

static void testRemoteNeeds() {
    std::printf("[6b] Filmek listája, teljes képernyő, ok nyitott ablak nélkül\n");
    Rig r;
    const QueueItem film = r.v("film.mkv"), last = r.v("masik.mp4");
    std::ofstream(g_dir / "torolt.mkv") << "x";
    r.v("torolt.mkv");
    fs::remove(g_dir / "torolt.mkv");
    r.store.remember(film.id, 100, 600);
    r.ctl.sendList(1);
    CHECK(waitUntil([&] { return r.a.count("video_list") == 1; }), "a lista megjön annak, aki kérte");
    const json::Value l = J(r.a.last("video_list"));
    const auto& it = l.get("items")->arr;
    CHECK(it.size() == 3 && it[0].get("title")->str == "torolt" && !it[0].get("available")->b && it[1].get("id")->str == last.id &&
          it[2].get("available")->b && it[2].get("position")->num == 100 && it[2].get("duration")->num == 600, "a legutóbbi elöl, hellyel, a törölt fájl jelölve");
    CHECK(r.a.last("video_list").find(".mkv") == std::string::npos && r.a.last("video_list").find(g_dir.filename().string()) == std::string::npos, "útvonal nincs benne");
    r.q.play({ film }, 0);
    CHECK(r.error() == "no_host", "nyitott ablak nélkül az állapotban is ott az ok (%s)", r.error().c_str());
    r.host();
    r.q.command("play", 0);
    CHECK(r.videoPlays(0) && r.error().empty(), "ablakkal elindul, a hiba eltűnik");
    r.ctl.set(J("{\"key\":\"fullscreen\",\"value\":true}"), true);
    CHECK(waitUntil([&] { return r.a.count("\"key\":\"fullscreen\",\"value\":true") == 1; }) && r.ctl.stateJson().find("\"fullscreen\":false") != std::string::npos,
          "a teljes képernyő kérése átmegy, de az állapot még a régi");
    const uint64_t ver = r.ctl.version();
    r.a.event(r.a.token, "\"event\":\"view\",\"fullscreen\":true,\"screen\":\"HDMI-1\"");
    CHECK(waitUntil([&] { return r.ctl.stateJson().find("\"fullscreen\":true,\"screen\":\"HDMI-1\"") != std::string::npos; }) && r.ctl.version() == ver + 1,
          "a felület jelzése után a tényleges állapot látszik");
    r.a.event(r.a.token, "\"event\":\"view\",\"fullscreen\":true,\"screen\":\"HDMI-1\"");
    for (int i = 0; i < 20; ++i) r.a.event(r.a.token, "\"event\":\"position\",\"position\":" + std::to_string(100 + i) + ",\"playing\":true");
    sleepMs(100);
    CHECK(r.ctl.version() == ver + 1, "változatlan jelzés és a hely haladása nem küld új állapotot");
    r.q.command("stop", 0);
    CHECK(r.ctl.stateJson().find("\"fullscreen\":false") != std::string::npos, "leállítva nincs teljes képernyő");
}

static void testPause() {
    std::printf("[7] Szünet, folytatás, más hang indítása\n");
    Rig r; r.host();
    r.q.play({ r.v("film.mkv") }, 0);
    r.videoPlays(0);
    r.a.pos = 40; r.a.event(r.a.token, "\"event\":\"position\",\"position\":40,\"playing\":true");
    waitUntil([&] { return r.ctl.position() >= 40; });
    r.a.pos = 41;
    r.q.command("toggle", 0);
    CHECK(waitUntil([&] { return r.status() == "paused"; }) && r.silenced == 1, "szünet: a lánc ürítése egyszer kérve (%d)", r.silenced.load());
    CHECK(r.videosDoc.find("\"position\":41.000") != std::string::npos, "a hely megjegyezve");
    r.ctl.set(J("{\"key\":\"step\",\"value\":-1}"), false);
    CHECK(waitUntil([&] { return r.a.count("\"action\":\"step\",\"value\":-1") == 1; }), "szünetben képkockát lép");
    r.q.command("toggle", 0);
    CHECK(waitUntil([&] { return r.status() == "playing"; }) && r.a.last("\"action\":\"play\"").find("\"position\":41.000") != std::string::npos,
          "folytatás pontosan a megállás helyéről");
    // a felület közben hallgatott (kSilentMs), azután jön a szünet: az állapotnak akkor is ki kell mennie
    CHECK(waitUntil([&] { return !r.ctl.info().playing; }, 4000), "hallgató felületnél a hely nem halad");
    r.q.command("pause", 0);
    uint64_t v0 = 0;
    CHECK(waitUntil([&] { return r.status() == "paused"; }), "a szünet ekkor is életbe lép");
    r.q.command("play", 0);
    waitUntil([&] { return r.status() == "playing" && r.ctl.info().playing; });
    waitUntil([&] { return !r.ctl.info().playing; }, 4000);
    {   // a parancs utáni első állapot még „playing”; a felület jelzése után újnak kell jönnie
        r.a.pauseDelayMs = 100;
        r.q.command("pause", 0);
        v0 = r.ctl.version();
    }
    CHECK(waitUntil([&] { return r.status() == "paused"; }) && r.ctl.version() > v0, "és új állapotüzenet is megy róla");
    r.q.command("play", 0);
    r.videoPlays(0);
    std::atomic<bool> ran{ false };
    CHECK(r.q.runAfterVideo([&] { ran = !r.a.audible; }) && waitUntil([&] { return ran.load(); }), "más fájl a videó leállása után indul");
    CHECK(!r.q.runAfterVideo([] {}), "videó nélkül a hívó azonnal indíthat");
    r.q.command("play", 0);
    r.videoPlays(0);
    std::string e;
    CHECK(r.fp.open(file("hosszu.wav"), &e) && !r.a.audible && r.out->overlaps == 0, "a lejátszó közvetlen indítása (rádió, UPnP) megvárja a videót");
    CHECK(!r.q.mediaInfo().video && r.q.mediaInfo().playing, "ilyenkor a „most szól” a lejátszóé");
}

static void testStress() {
    std::printf("[8] Gyors váltogatás\n");
    Rig r; r.host();
    r.a.stopDelayMs = 3; r.a.openDelayMs = 2;
    std::vector<QueueItem> items;
    for (int i = 0; i < 6; ++i) items.push_back(i % 2 ? r.v("film.mkv") : Rig::mu("hosszu.wav"));
    r.q.play(items, 0);
    std::mt19937 rng(5);
    for (int i = 0; i < 200; ++i) {
        switch (rng() % 6) {
        case 0: r.q.command("next", 0); break;
        case 1: r.q.command("previous", 0); break;
        case 2: r.q.command("toggle", 0); break;
        default: r.q.jump(rng() % items.size());
        }
        sleepMs(static_cast<int>(rng() % 12));
    }
    r.q.jump(3);
    CHECK(r.videoPlays(3) && !r.fp.isPlaying(), "a végén az utoljára kért videó megy");
    r.q.jump(4);
    CHECK(r.musicPlays(4) && !r.a.audible, "majd az utoljára kért zene");
    CHECK(r.out->overlaps == 0, "200 váltás alatt nem szólt együtt a kettő (%d átfedés)", r.out->overlaps.load());
}

/** Ugyanaz a film gyorsan újra: a korábbi leállítás visszajelzése nem számíthat az újabb leállításénak. */
static void testSameAgain() {
    std::printf("[8b] Ugyanaz a film kétszer, közben zene\n");
    Rig r; r.host();
    r.q.play({ r.v("film.mkv"), Rig::mu("hosszu.wav") }, 0);
    r.videoPlays(0);
    r.a.stopDelayMs = 60;
    r.q.jump(1);
    r.q.jump(0);
    r.q.jump(1);
    CHECK(r.musicPlays(1) && (sleepMs(300), r.fp.isPlaying()) && !r.a.audible, "a végén a zene szól");
    CHECK(r.out->overlaps == 0, "a zene a második leállítást is megvárta (%d átfedés)", r.out->overlaps.load());
    r.q.jump(0);
    r.videoPlays(0);
    r.q.jump(1);
    r.q.jump(0);
    r.q.jump(1);
    r.q.jump(0);
    sleepMs(500);
    CHECK(r.a.audible && r.ctl.running() && r.ctl.info().playing, "ha a végén a film megy, azt a motor is tudja");
}

static void testStore() {
    std::printf("[9] Folytatás, mentés, régi queue.json\n");
    std::string doc;
    VideoStore s([&](const std::string& d) { doc = d; });
    QueueItem it, x;
    std::string e;
    CHECK(s.add(file("árvíz.mkv"), it, &e) && it.title == "árvíz" && VideoStore::isVideoId(it.id), "ékezetes nevű film felvehető (%s)", it.id.c_str());
    CHECK(!s.add(file("rovid.wav"), x, &e) && e == "not_video" && !s.add(file("nincs.mkv"), x, &e) && e == "file" &&
          !s.add("film.mkv", x, &e) && !s.add(file("film.mkv") + "\xff.mkv", x, &e), "nem videó, nem létező, viszonylagos és hibás útvonal: elutasítva");
    s.remember(it.id, 10, 600); const double a = s.resumeAt(it.id);
    s.remember(it.id, 300, 600); const double b = s.resumeAt(it.id);
    VideoStore s2; s2.load(doc);
    const double c = s2.resumeAt(it.id);
    s.remember(it.id, 590, 600); const double d = s.resumeAt(it.id);
    CHECK(a == 0 && b == 300 && c == 300 && d == 0, "az elején és a stáblistánál nincs folytatás, közben van, és újraindítás után is");
    s.remember(it.id, 300, 600);
    s.setResume(false); s.remember(it.id, 200, 600);
    CHECK(s.resumeAt(it.id) == 0 && doc.find("300.000") == std::string::npos, "kikapcsolva a megjegyzett hely is törlődik");
    VideoStore s3;
    CHECK(!s3.load("nem json") && s3.resume(), "hibás videos.json: alapérték");

    // a kiadott változat által mentett, zenéből álló sor: bájtra ugyanaz marad
    const std::string old = "{\"version\":2,\"index\":1,\"repeat\":\"all\",\"shuffle\":false,\"items\":[{\"id\":\"a1\",\"title\":\"T\",\"artist\":\"E\",\"album\":\"L\",\"duration\":12.500},"
                            "{\"id\":\"p_9\",\"title\":\"U\",\"artist\":\"\",\"album\":\"\",\"duration\":0.000}]}";
    Rig r;
    CHECK(r.q.restore(old) && r.q.doc() == old && r.q.json().find("kind") == std::string::npos, "a régi queue.json változatlanul oda-vissza");
    r.q.add({ r.v("film.mkv") }, false);
    Rig r2;
    r2.v("film.mkv");
    CHECK(r2.q.restore(r.queueDoc) && r2.q.items().size() == 3 && r2.q.items()[2].kind == QueueItem::Kind::Video && r2.q.items()[0].kind == QueueItem::Kind::Music,
          "videós sor mentése és visszatöltése");
}

/** A zenetár filmje: megnyitás nélkül is indul, de a listába csak akkor kerül, amikor tényleg elindult. */
static void testLibraryVideo() {
    std::printf("[9b] Film a zenetárból\n");
    Rig r;
    std::ofstream(g_dir / "polcrol.mkv") << "x";
    const std::string path = file("polcrol.mkv"), id = "v_" + media::hashId(path);
    r.store.setLibrary([&](const std::string& i, std::string& p) { if (i != id) return false; p = path; return true; });
    QueueItem it, none;
    CHECK(r.store.item(id, it) && it.title == "polcrol" && it.kind == QueueItem::Kind::Video && !r.store.item("v_nincs", none), "azonosítóval kérhető; az ismeretlen nem");
    CHECK(r.store.doc().find("polcrol") == std::string::npos, "a kéréstől még nem kerül a megnyitottak közé");
    r.q.play({ it }, 0);
    CHECK(r.error() == "no_host" && r.store.doc().find("polcrol") == std::string::npos, "nyitott ablak nélkül nem indul, és a listába sem kerül");
    r.host();
    r.q.command("play", 0);
    CHECK(r.videoPlays(0) && r.a.last("video_open").find("polcrol.mkv") != std::string::npos, "ablakkal elindul");
    CHECK(waitUntil([&] { return r.store.doc().find("polcrol") != std::string::npos; }), "elindulás után ott van a megnyitottak között");
    r.store.remember(id, 300, 600);
    CHECK(r.store.resumeAt(id) == 300, "a helye is megjegyezhető");
    r.q.command("stop", 0);
    waitUntil([&] { return !r.ctl.running(); });
    r.store.remember(id, 300, 600);
    r.store.startOver(id);
    int opens = r.a.count("video_open");
    r.q.play({ it }, 0);
    CHECK(waitUntil([&] { return r.a.count("video_open") > opens; }) && J(r.a.last("video_open")).get("start")->num == 0, "elölről kérve a megjegyzett hely nem számít");
    r.videoPlays(0);
    r.a.end();
    CHECK(waitUntil([&] { return r.store.states()[id].watched != 0; }), "a végigment film megnézett lesz");
}

/** Két fájlnév ugyanannak a sorozatnak egymás utáni része-e. */
static void testSeries() {
    std::printf("[9d] Sorozat felismerése a fájlnévből\n");
    const auto all = [](bool want, std::initializer_list<std::pair<const char*, const char*>> l) {
        std::string bad;
        for (const auto& [a, b] : l) if (player::seriesFollows(a, b) != want) bad += std::string(" [") + a + " > " + b + "]";
        return bad;
    };
    std::string bad = all(true, {
        { "Kikötő S01E02", "Kikötő S01E03" }, { "kikoto.s01e09.A.moló.1080p.WEB.x264-ABC", "Kikoto.S01E10.720p.HDTV" }, { "Kikötő - S1 E2 - Köd", "Kikötő - S1 E3 - Haza" },
        { "KIKÖTŐ S01E02", "kikötő s01e03" }, { "Kikötő (2019) - S01E02", "Kikötő (2019) - S01E03" },
        { "Kikötő S01E01E02", "Kikötő S01E03" }, { "Kikötő 1x09", "Kikötő 1x10" }, { "Kikötő S01E10", "Kikötő S02E01" }, { "Kikötő 1x12", "Kikötő 2x01" } });
    CHECK(bad.empty(), "S01E02, 1x02, dupla rész, évadváltás:%s", bad.c_str());
    bad = all(true, {
        { "Kikötő 1. rész", "Kikötő 2. rész" }, { "9. rész - Köd", "10. rész - Haza" }, { "Kikötő 1. évad 2. rész", "Kikötő 1. évad 3. rész" }, { "Kikötő 1. évad 8. rész", "Kikötő 2. évad 1. rész" },
        { "Harbour Part 1", "Harbour Part 2" }, { "Harbour Season 1 Episode 9", "Harbour Season 1 Episode 10" }, { "Harbour Ep01", "Harbour Ep02" }, { "Hafen Folge 3", "Hafen Folge 4" },
        { "Harbour cd1", "Harbour cd2" }, { "2. RÉSZ", "3. rész" } });
    CHECK(bad.empty(), "rész, évad, part, episode:%s", bad.c_str());
    bad = all(true, {
        { "Kikötő 01", "Kikötő 02" }, { "Kikötő_09_1080p", "Kikötő_10_720p" }, { "01 - A móló", "02 - Köd a vízen" }, { "01 A móló", "02 Köd" }, { "9. Köd", "10. Haza" },
        { "3 – Köd", "4 – Haza" }, { "1", "2" }, { "Kikötő 12 (2020)", "Kikötő 13 (2020)" } });
    CHECK(bad.empty(), "sorszám a végén és az elején:%s", bad.c_str());
    bad = all(false, {
        { "Kikötő S01E02", "Kikötő S01E02" }, { "Kikötő S01E02", "Kikötő S01E04" }, { "Kikötő S01E02", "Világítótorony S01E03" }, { "Kikötő S01E02", "Kikötő S02E02" }, { "Kikötő S01E10", "Kikötő S03E01" },
        { "Kikötő S01E03", "Kikötő S01E02" }, { "Kikötő S01E02", "Kikötő 3. rész" } });
    CHECK(bad.empty(), "ismétlődő, kimaradt, visszafelé lépő vagy más sorozatbeli rész nem folytatás:%s", bad.c_str());
    bad = all(false, {
        { "Nyár (2019)", "Nyár (2020)" }, { "Nyár 2019", "Nyár 2020" }, { "Nyár 720p", "Nyár 1080p" }, { "Nyár 1920x1080", "Nyár 1921x1080" }, { "Torony (1981)", "Torony 2 (1984)" }, { "Torony 2 (1984)", "Torony 3 (1988)" },
        { "12 hajós", "13 kapitány" }, { "Az erdő", "A folyó" }, { "", "" }, { "Nyár", "Nyár" }, { "S", "1x" }, { "2049", "2050" }, { "99999999999999999999", "x99999999999999999999" } });
    CHECK(bad.empty(), "évszám, felbontás, külön film, furcsa név nem folytatás:%s", bad.c_str());

    CHECK(player::seriesFollows("09 Köd", "10 Haza") && !player::seriesFollows("10 Haza", "11 Szél") && player::seriesFollows("10 Haza", "11 Szél", true) && !player::seriesFollows("10 Haza", "12 Szél", true),
          "„09 Cím” után „10 Cím”; onnan tovább ott, ahol a mappában vezető nullás sorszám van");
    const auto part = [](const char* n) {
        player::Episode e;
        return player::parseEpisode(n, e) ? e.name + "|" + e.series + "|" + std::to_string(e.season) + "|" + std::to_string(e.first) + "|" + std::to_string(e.last) + (e.bare ? "|csak szám" : "") : std::string("nem rész");
    };
    CHECK(part("Kikötő (2019) - S01E02E03 - Köd") == "Kikötő (2019)|kikötő 2019|1|2|3" && part("A.Nagy.KIKOTO.s02e10.1080p") == "A Nagy KIKOTO|a nagy kikoto|2|10|10" &&
          part("Kikötő – 1. évad 2. rész") == "Kikötő|kikötő|1|2|2" && part("Kikötő_07") == "Kikötő|kikötő|-1|7|7|csak szám" && part("01 - Köd") == "||-1|1|1|csak szám" && part("Nyár (2019)") == "nem rész",
          "a rész adatai, a sorozat neve eredeti írásmóddal (%s; %s)", part("Kikötő (2019) - S01E02E03 - Köd").c_str(), part("Kikötő – 1. évad 2. rész").c_str());

    // a sorban: a sorozat megy tovább, a mellette lévő film nem
    const fs::path dir = g_dir / "evad";
    fs::create_directories(dir);
    std::vector<QueueItem> items;
    Rig r; r.host();
    for (const char* n : { "Kikötő S01E01.mkv", "Kikötő S01E02 rossz.mkv", "Kikötő S01E03.mkv", "Nyári film.mkv" }) {
        const std::string s = n;
        std::ofstream(dir / fs::path(std::u8string(s.begin(), s.end()))) << "x";
        items.push_back(r.v("evad/" + s));
        items.back().beside = items.size() > 1;
    }
    r.q.play(items, 0);
    r.videoPlays(0);
    r.a.end();
    CHECK(r.videoPlays(2) && r.a.count("video_open") == 3, "a következő rész magától indul, a hibás részt átlépi");
    r.q.setStopAfter(PlayQueue::StopAfter::Item);
    r.q.jump(0);
    r.videoPlays(0);
    r.a.end();
    CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(400), r.a.count("video_open") == 4), "„megállás a film végén”: a sorozat sem megy tovább");
    r.q.jump(2);
    r.videoPlays(2);
    r.a.end();
    CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(400), r.a.count("video_open") == 5) && r.q.mediaInfo().canNext, "az utolsó rész után a mappa másik filmje nem indul");
    r.q.command("next", 0);
    CHECK(r.videoPlays(3), "a gombbal az is");
    r.q.setRepeat(PlayQueue::Repeat::All);
    r.q.jump(2);
    r.videoPlays(2);
    r.a.end();
    CHECK(r.videoPlays(0), "az egész sor ismétlésénél a sorozat a saját részein megy körbe, az elsőtől");
    r.q.setRepeat(PlayQueue::Repeat::Off);
    r.q.command("stop", 0);

    // a „Következő rész” kártya: csak akkor van mit mutatni, ha magától indulna; a Mégse csak erre az indításra szól
    const auto card = [&] { const json::Value s = J(r.q.statusJson()); return s.get("nextEpisode") ? static_cast<int>(s.get("nextEpisode")->num) : -1; };
    r.q.remove(1);   // a hibás rész nélkül: E01, E03, film
    r.q.play({ items[0], items[2], items[3] }, 0);
    r.videoPlays(0);
    CHECK(card() == -1, "kimaradt rész után nincs kártya");
    QueueItem two = (std::ofstream(dir / fs::path(u8"Kikötő S01E02.mkv")) << "x", r.v("evad/Kikötő S01E02.mkv"));
    items[1] = two;
    items[1].beside = true;
    r.q.play(items, 0);
    r.videoPlays(0);
    CHECK(card() == 1 && r.q.statusJson().find("Kik") == std::string::npos, "a következő rész sorszáma, cím nélkül");
    r.q.setStopAfter(PlayQueue::StopAfter::Item);
    const int item = card();
    r.q.setStopAfter(PlayQueue::StopAfter::Time, 30);
    const int timed = card();
    r.q.setStopAfter(PlayQueue::StopAfter::Off);
    r.q.setRepeat(PlayQueue::Repeat::One);
    const int one = card();
    r.q.setRepeat(PlayQueue::Repeat::Off);
    CHECK(item == -1 && timed == -1 && one == -1 && card() == 1, "megállásnál, időzítőnél és egy film ismétlésénél nincs");
    const int before = r.a.count("video_open");
    r.q.stayAfterCurrent();
    CHECK(card() == -1 && r.q.stopAfterJson().empty(), "Mégse: a kártya eltűnik, a beállítások közt nem látszik");
    r.a.end();
    CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(400), r.a.count("video_open") == before), "és a film végén nem indul a következő");
    r.q.command("next", 0);
    CHECK(r.videoPlays(1) && card() == 2, "a következő résznél megint van kártya");
    r.q.stayAfterCurrent();
    r.q.jump(1);
    CHECK(waitUntil([&] { return r.a.count("video_open") == before + 2; }) && r.videoPlays(1) && card() == 2, "újraindítva a Mégse már nem él");
    r.q.jump(2);
    r.videoPlays(2);
    CHECK(card() == -1, "az utolsó résznél nincs");
    r.q.command("stop", 0);

    // vezető nullás sorszámok: a „10”, „11” kezdetű is rész
    Rig z; z.host();
    std::vector<QueueItem> v;
    for (const char* n : { "09 Köd.mkv", "10 Haza.mkv", "11 Szél.mkv", "Nyár.mkv" }) {
        const std::string name = n;
        std::ofstream(dir / fs::path(std::u8string(name.begin(), name.end()))) << "x";
        v.push_back(z.v("evad/" + name));
        v.back().beside = v.size() != 2;
    }
    z.q.play(v, 1);
    z.videoPlays(1);
    z.a.end();
    CHECK(z.videoPlays(2), "„10” után a „11” magától");
    z.a.end();
    CHECK(waitUntil([&] { return z.status() == "ended"; }) && (sleepMs(400), z.a.count("video_open") == 2), "az utolsó után megáll");
}

/** Sorozat: az egyik részen választott nyelv a többi résznek is szól, ha ahhoz nincs saját; a program újraindítása után is. */
static void testSeriesVoice() {
    std::printf("[9e] A sorozat nyelve\n");
    const auto name = [](const char* n) { std::ofstream(g_dir / fs::path(std::u8string(n, n + std::strlen(n)))) << "x"; return std::string(n); };
    const std::string e1 = name("Sziget S01E01.mkv"), e2 = name("Sziget S01E02.mkv"), e3 = name("Sziget S02E01.mkv"), other = name("Hegyek S01E01.mkv");
    std::string saved;
    const auto run = [&](const std::function<void(Rig&, const std::function<void(const std::string&)>&, const std::function<json::Value(const std::string&)>&)>& body) {
        Rig r; r.host(",\"features\":[\"remember\"]");
        if (!saved.empty()) r.store.load(saved);
        r.a.tracks = ",\"aid\":1,\"sid\":1,\"tracks\":[{\"id\":1,\"kind\":\"audio\",\"lang\":\"eng\"},{\"id\":2,\"kind\":\"audio\",\"lang\":\"hun\",\"title\":\"Szinkron\"},{\"id\":1,\"kind\":\"sub\",\"lang\":\"hun\"}]";
        body(r, [&](const std::string& s) { r.ctl.set(J("{" + s + "}"), false); },
             [&](const std::string& n) { r.q.clear(); waitUntil([&] { return r.status() == "idle"; }); r.q.play({ r.v(n) }, 0); r.videoPlays(0); return J(r.a.last("video_open")); });
        r.q.clear();
        waitUntil([&] { return r.status() == "idle"; });
        saved = r.store.doc();
    };
    const auto lang = [](const json::Value& o, const char* k) { return o.get(k) ? o.get(k)->get("lang")->str + "/" + o.get(k)->get("title")->str : std::string(); };
    run([&](Rig&, const auto& set, const auto& open) {
        CHECK(lang(open(e1), "likeAudio").empty(), "amíg nincs választás, nincs mit átvinni");
        set("\"key\":\"aid\",\"value\":2");
        set("\"key\":\"sid\",\"value\":-1");
        const json::Value o = open(e2);
        CHECK(lang(o, "likeAudio") == "hun/Szinkron" && !o.get("likeSub") && o.get("aid")->num == 0 && o.get("sid")->num == -1, "a következő rész megkapja a hang nyelvét és nevét, és a felirat kikapcsolva marad");
        CHECK(lang(open(other), "likeAudio").empty() && open(other).get("sid")->num == 0 && lang(open("film.mkv"), "likeAudio").empty(), "más sorozat és külön film nem");
    });
    run([&](Rig& r, const auto& set, const auto& open) {
        CHECK(lang(open(e3), "likeAudio") == "hun/Szinkron", "újraindítás után, a következő évadnál is él");
        CHECK(r.store.settings(r.v(e3).id).empty(), "az átvett nyelv nem lesz a rész saját beállítása");
        set("\"key\":\"sid\",\"value\":1");
        CHECK(lang(open(e2), "likeSub") == "hun/", "a legutóbbi választás számít");
        const json::Value own = open(e1);
        CHECK(own.get("aid")->num == 2 && own.get("sid")->num == -1 && lang(own, "likeAudio").empty() && !own.get("likeSub"), "akinek saját választása van, az azt kapja");
        set("\"key\":\"aid\",\"value\":0");
        CHECK(lang(open(e2), "likeAudio").empty(), "automatikusra állítva nincs mit átvinni");
        fs::create_directories(g_dir / "egyik");
        fs::create_directories(g_dir / "masik");
        const std::string a1 = name("egyik/01 Köd.mkv"), a12 = name("egyik/12 Haza.mkv"), b2 = name("masik/02 Szél.mkv");
        open(a1);
        set("\"key\":\"aid\",\"value\":2");
        CHECK(lang(open(a12), "likeAudio") == "hun/Szinkron" && lang(open(b2), "likeAudio").empty(), "ha a névben csak sorszám van, a mappa jelenti a sorozatot");
        QueueItem net;
        std::string e;
        r.store.addUrl("https://pelda.hu/Titkos%20S01E01.mkv", net, &e);
        r.q.clear();
        waitUntil([&] { return r.status() == "idle"; });
        r.q.play({ net }, 0);
        r.videoPlays(0);
        set("\"key\":\"aid\",\"value\":2");
        CHECK(r.ctl.stateJson().find("\"aid\":2") != std::string::npos && r.store.doc().find("Titkos") == std::string::npos, "hálózati film neve nem kerül a lemezre");
    });
    VideoStore bad;
    CHECK(bad.load("{\"items\":[],\"series\":[{\"title\":5},[],{\"title\":\"A S01E01\",\"audio\":{\"lang\":7}},3]}") && bad.doc().find("\"lang\":\"\"") != std::string::npos, "elrontott mentés: nem számít");
}

/** Egyetlen film indítása: a mappájának többi filmje is a sorba kerül, és léptetni lehet köztük. Külön filmek: magától egyik sem indul. */
static void testBeside() {
    std::printf("[9c] A film mappája a sorban\n");
    using player::windowAround;
    const auto window = [](size_t count, size_t at, size_t max, size_t first, size_t last) { return windowAround(count, at, max) == std::pair{ first, last }; };
    CHECK(window(5, 4, 200, 0, 5) && window(1500, 0, 1000, 0, 1000) && window(1500, 1400, 1000, 500, 1500) && window(5000, 2000, 1000, 1750, 2750),
          "nagy mappából a film körüli rész kell, a film mindig benne van");
    const fs::path dir = g_dir / "sorozat";
    fs::create_directories(dir / "extra");
    for (const char* n : { "Film 10.mkv", "Film 2-es.mkv", "Film 1.mkv", "Film 3-as.MKV", ".rejtett.mkv", "Film 3-as.srt", "extra/bonusz.mkv" }) {
        const std::string s = n;
        std::ofstream(dir / fs::path(std::u8string(s.begin(), s.end()))) << "x";
    }
    fs::create_directories(g_dir / "egyedul");
    std::ofstream(g_dir / "egyedul" / "film.mkv") << "x";
    const auto ask = [](const std::string& source, const std::string& key, const std::string& value) { return J("{\"source\":\"" + source + "\",\"" + key + "\":[\"" + media::jsonEscape(value) + "\"]}"); };
    const auto titles = [](PlayQueue& q) { std::string s; for (const auto& it : q.items()) s += (s.empty() ? "" : "|") + it.title; return s; };
    const std::string all = "Film 1|Film 2-es|Film 3-as|Film 10", second = file("sorozat/Film 2-es.mkv");

    library::MusicLibrary lib;
    player::PlaylistStore lists([](const std::string&) {});
    player::PlayStats stats;
    std::string videosDoc, queueDoc;
    {
        Rig r; r.host();
        BridgeCallbacks cb;
        library::attachLibrary(cb, lib, r.q, lists, stats, [](const std::string&) {}, nullptr, &r.store);
        r.q.setShuffle(true);
        const std::string reply = cb.queueRequest("queue_play", ask("files", "paths", second), false);
        CHECK(reply.find("\"items\":[") != std::string::npos && waitUntil([&] {
            const auto items = r.q.items();   // a mappa filmjei közben is megjöhetnek: a sorszáma változhat, az azonosítója nem
            const int i = r.q.currentIndex();
            return r.a.audible && r.ctl.info().playing && i >= 0 && static_cast<size_t>(i) < items.size() && items[static_cast<size_t>(i)].id == "v_" + media::hashId(second);
        }), "a kért film azonnal indul");
        CHECK(waitUntil([&] { return r.q.size() == 4; }) && titles(r.q) == all && r.q.currentIndex() == 1 && !r.q.shuffle(),
              "a mappa filmjei számsorrendben köré kerülnek, keverés nélkül (%s)", titles(r.q).c_str());
        CHECK(r.a.audible && r.a.count("video_open") == 1 && r.q.mediaInfo().canNext, "a film közben megy tovább, és van következő");
        CHECK(!r.saved("\"path\":\"" + media::jsonEscape(file("sorozat/Film 3-as.MKV"))), "a meg nem nézett részek nem kerülnek a megnyitottak közé");
        r.a.end();
        CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(400), r.a.count("video_open") == 1), "a végén magától nem indul a mappa következő filmje");
        r.q.command("next", 0);
        CHECK(r.videoPlays(2) && waitUntil([&] { return r.saved("\"path\":\"" + media::jsonEscape(file("sorozat/Film 3-as.MKV"))); }), "a Következő gombra igen, és onnantól megnyitott film");
        r.q.command("previous", 0);
        CHECK(r.videoPlays(1), "az Előző visszalép");
        r.q.jump(3);
        CHECK(r.videoPlays(3), "a sorból kattintva is indul");
        r.q.setRepeat(PlayQueue::Repeat::All);
        r.q.jump(1);
        r.videoPlays(1);
        const int opens = r.a.count("video_open");
        r.a.end();
        CHECK(waitUntil([&] { return r.a.count("video_open") == opens + 1; }) && r.videoPlays(1), "az egész sor ismétlésénél az egyedül kért film ismétlődik, a mappa idegen filmje nem indul");
        QueueItem asked = r.v("film.mkv");
        r.q.add({ asked }, false);
        r.a.end();
        CHECK(r.videoPlays(4), "a sor végére kért film sorra kerül, a mappa filmjei kimaradnak");
        r.a.end();
        CHECK(r.videoPlays(1), "és ismétlésnél vissza az első kért filmre");
        r.q.remove(4);
        r.q.setRepeat(PlayQueue::Repeat::Off);
        std::string list;
        lists.create("Sorból", r.q.items(), list);
        player::Playlist saved;
        CHECK(lists.get(list, saved) && saved.items.size() == 4 && std::none_of(saved.items.begin(), saved.items.end(), [](const QueueItem& i) { return i.beside; }),
              "a sorból mentett lista minden filmje kért tétel");
        r.videoPlays(1);
        { std::lock_guard<std::mutex> lk(r.docM); videosDoc = r.videosDoc; }
        queueDoc = r.queueDoc;

        cb.queueRequest("queue_play", ask("files", "paths", file("egyedul/film.mkv")), false);
        sleepMs(300);
        CHECK(r.q.size() == 1 && r.videoPlays(0), "egyedül álló filmnél a sor egy film marad");
        cb.queueRequest("queue_play", J("{\"source\":\"files\",\"paths\":[\"" + media::jsonEscape(second) + "\",\"" + media::jsonEscape(file("film.mkv")) + "\"]}"), false);
        sleepMs(300);
        CHECK(r.q.size() == 2 && r.videoPlays(0), "több kért film: csak azok");
        r.a.end();
        CHECK(r.videoPlays(1), "és azok ma is egymás után mennek");
    }
    {   // újraindítás után: a még nem nézett rész is megvan, és továbbra sem indul magától
        Rig r; r.host();
        CHECK(r.store.load(videosDoc) && r.q.restore(queueDoc) && titles(r.q) == all && r.q.doc() == queueDoc, "a sor újraindítás után ugyanaz");
        r.q.command("play", 0);
        CHECK(r.videoPlays(1), "onnan indul, ahol tartott");
        r.a.end();
        CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(400), r.a.count("video_open") == 1), "a végén most sem lép magától");
        r.q.command("next", 0);
        CHECK(r.videoPlays(2), "a következő rész útvonala is ismert");
        r.q.command("stop", 0);
    }
    {   // lassú meghajtó: a film nem vár rá, és ha közben mást indítottak, nem keveredik bele
        Rig r; r.host();
        struct Gate { std::atomic<bool> open{ false }; std::atomic<int> reads{ 0 }; };
        const auto gate = std::make_shared<Gate>();   // a mappa addig „lassú”, amíg a próba ki nem nyitja
        const auto slow = [gate](const std::atomic<bool>& cancel) {
            while (!gate->open && !cancel) sleepMs(2);
            ++gate->reads;
            return player::FilmFolder{ { "/a.mkv", "/b.mkv" }, 0 };
        };
        const auto use = [&](const player::FilmFolder&) { PlayQueue::Beside b; b.after.push_back(r.v("masik.mp4")); return b; };
        r.q.play({ r.v("film.mkv") }, 0);
        r.q.addBeside(slow, use);
        CHECK(r.videoPlays(0) && gate->reads == 0, "a lassú mappa nem tartja fel a filmet");
        r.q.play({ r.v("árvíz.mkv") }, 0);
        gate->open = true;
        CHECK(waitUntil([&] { return gate->reads == 1; }) && (sleepMs(100), r.q.size() == 1), "közben indított másik filmhez nem kerül hozzá");
        r.q.addBeside(slow, use);
        CHECK(waitUntil([&] { return r.q.size() == 2; }), "a saját filmjéhez igen");
    }
    {   // elakadt meghajtó: a sor megszűnése nem várja meg, és a később visszatérő olvasás már nem nyúl hozzá
        const auto stuck = std::make_shared<std::atomic<int>>(0);
        const auto drive = std::make_shared<std::atomic<bool>>(false);   // igaz: a meghajtó végre válaszol
        const auto used = std::make_shared<std::atomic<int>>(0);
        std::chrono::steady_clock::time_point t0;
        {
            FilePlayer fp{ std::unique_ptr<player::PlayerOutput>(new Out) };
            PlayQueue q(fp, [](const std::string&, std::string&) { return false; });
            QueueItem it;
            it.id = "v_1";
            q.play({ it }, 0);
            q.addBeside([stuck, drive](const std::atomic<bool>& cancel) { *stuck = 1; while (!*drive) sleepMs(2); *stuck = cancel ? 3 : 2; return player::FilmFolder{ { "/a.mkv", "/b.mkv" }, 0 }; },
                        [used](const player::FilmFolder&) { ++*used; return PlayQueue::Beside{}; });
            waitUntil([&] { return *stuck == 1; });
            t0 = std::chrono::steady_clock::now();
        }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        CHECK(*stuck == 1, "elakadt mappánál a kilépés nem várja meg (%lld ms)", static_cast<long long>(ms));
        *drive = true;
        CHECK(waitUntil([&] { return *stuck > 1; }) && (sleepMs(100), *stuck == 3 && *used == 0), "a szál később magától véget ér, jelzést kapott");
        std::atomic<bool> cancel{ true };
        CHECK(player::filmFolder(second, 200, cancel).paths.empty(), "a leállítási jelzésre a mappa olvasása abbamarad");
    }
    {   // a zenetárból: azonnal, a lemez olvasása nélkül
        lib.setRoots({ file("sorozat") });
        CHECK(lib.waitIdle(20000), "a zenetár készen van");
        Rig r; r.host();
        BridgeCallbacks cb;
        library::attachLibrary(cb, lib, r.q, lists, stats, [](const std::string&) {}, nullptr, &r.store);
        const std::string id = "v_" + media::hashId(second);
        const json::Value reply = J(cb.queueRequest("queue_play", ask("videos", "ids", id), false));
        CHECK(reply.get("items") && reply.get("items")->arr.size() == 4 && titles(r.q) == all && r.videoPlays(1), "már a válaszban ott az egész mappa");
        fs::remove(dir / fs::path(u8"Film 2-es.mkv"));
        r.q.command("stop", 0);
        const int opened = r.a.count("video_open");
        lib.setRoots({});
        const std::string gone = cb.queueRequest("queue_play", ask("videos", "ids", "v_" + media::hashId(file("nincs.mkv"))), false);
        CHECK(gone.find("\"error\"") != std::string::npos && (sleepMs(200), r.a.count("video_open") == opened), "ismeretlen film helyett nem indul másik");
    }
    {   // a kért film nem nyitható: a szomszédja akkor sem indul el helyette
        Rig r; r.host();
        std::vector<QueueItem> items = { r.v("rossz.mkv"), r.v("film.mkv") };
        items[1].beside = true;
        r.q.play(items, 0);
        CHECK(waitUntil([&] { return r.status() == "error"; }) && (sleepMs(400), r.a.count("video_open") == 1), "hibás film után sem lép magától");
        items[0].id = "v_nincs";
        CHECK(!r.q.play(items, 0) && (sleepMs(200), r.a.count("video_open") == 1), "eltűnt fájl helyett sem indul másik");
    }
    {   // a sorozat következő része időközben eltűnt: a mappa idegen filmje nem indul, a rákövetkező rész viszont igen
        Rig r; r.host();
        const auto named = [&](const char* title, bool gone = false) { QueueItem it = r.v("film.mkv"); it.title = title; it.beside = true; if (gone) it.id = "v_nincs"; return it; };
        std::vector<QueueItem> items = { named("Rév S01E01"), named("Rév S01E02", true), named("Másik film") };
        items[0].beside = false;
        r.q.play(items, 0);
        CHECK(r.videoPlays(0), "az első rész megy");
        r.a.end();
        CHECK(waitUntil([&] { return r.status() == "ended"; }) && (sleepMs(400), r.a.count("video_open") == 1), "eltűnt rész után nem indul a mappa idegen filmje");
        items[2] = named("Rév S01E03");
        r.q.play(items, 0);
        r.videoPlays(0);
        r.a.end();
        CHECK(r.videoPlays(2), "eltűnt rész után a sorozat következő meglévő része indul");
    }
    {   // két kért szám között a mappa nem kért filmje: a zene megy tovább, és a film sorszáma sem indítja el
        Rig r; r.host();
        QueueItem between = r.v("film.mkv");
        between.beside = true;
        r.q.play({ Rig::mu("rovid.wav"), between, Rig::mu("hosszu.wav") }, 0);
        CHECK(r.musicPlays(0) && r.musicPlays(2) && r.a.count("video_open") == 0, "a nem kért film nem állítja meg a zenét");
        QueueItem song = Rig::mu("rovid.wav");
        song.title = "01 Dal";
        between.title = "02 Film";
        r.q.play({ song, between }, 0);
        CHECK(r.musicPlays(0) && waitUntil([&] { return !r.fp.isPlaying(); }) && (sleepMs(400), r.a.count("video_open") == 0), "sorszámozott szám után sem indul a mappa filmje");
    }
}

/** Hálózati cím: csak http(s); a tárolóba (lemezre) és a listába nem kerül, a cím kulcsa a címben sem látszik. */
static void testUrl() {
    std::printf("[8b] Hálózati cím\n");
    for (const char* bad : { "", "http://", "https:///x", "file:///etc/passwd", "/etc/passwd", "ftp://a/b.mkv", "http:/a", "concat:/etc/passwd", "http://a b/c",
                             "http://a/\nfile:///etc/passwd", "HTTPS:// x", "smb://a/b", "http://?x", "javascript:alert(1)", "httpx://a/b" })
        CHECK(!player::isVideoUrl(bad), "elutasítva: %s", bad);
    CHECK(player::isVideoUrl("http://a/b.mkv") && player::isVideoUrl("HTTPS://pelda.hu:8443/x?y=1#z"), "http és https cím megy");
    std::string saved;
    VideoStore st([&](const std::string& d) { saved = d; });
    QueueItem it;
    std::string e;
    CHECK(!st.addUrl("file:///etc/passwd", it, &e) && e == "bad_url", "helyi fájl címként sem (%s)", e.c_str());
    CHECK(st.addUrl("https://nev:jelszo@pelda.hu/filmek/Hajnali%20vonat.mkv?kulcs=TITOK", it, &e) && it.title == "Hajnali vonat" && it.kind == QueueItem::Kind::Video,
          "a film címe a fájlnév: %s", it.title.c_str());
    QueueItem it2;
    st.addUrl("https://nev:jelszo@pelda.hu/", it2, &e);
    CHECK(it2.title == "pelda.hu", "fájlnév nélkül a kiszolgáló neve: %s", it2.title.c_str());
    std::string path;
    CHECK(st.resolve(it.id, path) && path.find("TITOK") != std::string::npos, "a lejátszó a teljes címet kapja");
    CHECK(st.listJson().find("TITOK") == std::string::npos && st.listJson().find("jelszo") == std::string::npos, "a listában nincs benne a cím");
    st.remember(it.id, 100, 1000);
    CHECK(st.resumeAt(it.id) == 100, "a hely a program futása alatt megmarad");
    CHECK(st.doc().find("pelda") == std::string::npos && saved.find("pelda") == std::string::npos, "a lemezre nem kerül");
}

static void testLiveCap() {
    std::printf("[10] A lánc rövidítése a saját videónkra nem vonatkozik\n");
    using namespace livesrc;
    Decider d;
    const std::map<std::string, int> none, marked{ { "aqulify-gui", 2 }, { "aqulify video", 2 } };
    const Source own{ "aqulify-gui", kOwnVideoName, true }, vlc{ "vlc", "VLC", true };
    CHECK(!d.update(0, Mode::Auto, true, { own }, none).cap && !d.update(1, Mode::Auto, true, { own }, marked).cap, "a saját videó nem kap korlátot, videónak jelölve sem");
    CHECK(d.update(2, Mode::Auto, true, { vlc }, none).cap && !d.update(3, Mode::Auto, true, { own }, none).cap, "egy másik lejátszó korlátja sem marad rajta");
    CHECK(d.update(4, Mode::Auto, true, { own, vlc }, none).cap && d.update(5, Mode::Short, true, { own }, none).cap, "más videó és a „Mindig rövid” változatlanul korlátoz");
}

static void testRemembered() {
    std::printf("[11] A film megjegyzett beállításai\n");
    const char* const kCan = ",\"features\":[\"remember\",\"channels\",\"valami\"]";
    Rig r; r.host(kCan);
    const auto set = [&](const std::string& body) { r.ctl.set(J("{" + body + "}"), false); };
    const auto settings = [&] { const json::Value v = J(r.ctl.stateJson()); return v.get("settings") ? *v.get("settings") : json::Value{}; };
    const auto opened = [&] { return J(r.a.last("video_open")); };
    CHECK(waitUntil([&] { return r.ctl.stateJson().find("\"features\":[\"remember\",\"channels\",\"valami\"]") != std::string::npos; }), "az állapotban látszik, mit tud az ablak");
    r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
    CHECK(r.videoPlays(0) && !opened().get("settings") && opened().get("aid")->num == 0, "első megnyitás: nincs mit átadni");
    set("\"key\":\"rotate\",\"value\":90"); set("\"key\":\"mirror\",\"value\":true"); set("\"key\":\"sid\",\"value\":2"); set("\"key\":\"audioDelayMs\",\"value\":-150");
    set("\"key\":\"speed\",\"value\":1.5"); set("\"key\":\"subScale\",\"value\":2"); set("\"key\":\"aspect\",\"value\":\"original\"");
    r.q.command("next", 0);
    CHECK(r.videoPlays(1) && settings().obj.empty() && !opened().get("settings"), "a másik film nem örökli");
    r.q.command("previous", 0);
    CHECK(r.videoPlays(0), "vissza az elsőre");
    const json::Value o = opened(), *s = o.get("settings");
    CHECK(s && s->get("rotate") && s->get("rotate")->num == 90 && s->get("mirror") && s->get("mirror")->b && s->get("audioDelayMs") && s->get("audioDelayMs")->num == -150 && o.get("sid")->num == 2,
          "a megnyitás viszi a megjegyzetteket");
    CHECK(s && s->obj.size() == 4 && settings().obj.size() == 4, "a sebesség, a felirat mérete és az alapérték nincs köztük; a lap is ezt látja");
    {   // ugyanaz a film nyílik meg újra, miközben megy: az utolsó pillanat beállítása és helye sem veszhet el
        r.q.command("seek", 200);
        set("\"key\":\"subDelayMs\",\"value\":700");
        const int opens = r.a.count("video_open");
        r.q.jump(0);
        CHECK(waitUntil([&] { return r.a.count("video_open") == opens + 1; }) && r.videoPlays(0) && opened().get("settings") && opened().get("settings")->get("subDelayMs") &&
              opened().get("settings")->get("subDelayMs")->num == 700 && opened().get("start")->num >= 200, "újranyitva, menet közben: a legfrissebb beállítás és hely (%.1f)", opened().get("start")->num);
        set("\"key\":\"subDelayMs\",\"value\":0");
    }
    set("\"key\":\"mirror\",\"value\":false"); set("\"key\":\"rotate\",\"value\":0"); set("\"key\":\"sid\",\"value\":0");
    r.q.clear();
    CHECK(waitUntil([&] { return r.status() == "idle"; }) && r.videosDoc.find("mirror") == std::string::npos && r.videosDoc.find("\"settings\":{\"audioDelayMs\":-150}") != std::string::npos,
          "a visszaállított érték törlődik a fájlból");
    CHECK(r.ctl.stateJson().find("audioDelayMs") == std::string::npos, "álló állapotban nincs beállítás");

    VideoStore back;
    CHECK(back.load(r.videosDoc) && back.settings(r.v("film.mkv").id).size() == 1 && back.settings(r.v("masik.mp4").id).empty(), "újraindítás után is megvan");
    std::string bad = r.videosDoc;
    bad.replace(bad.find("-150"), 4, "\"x\",\"rotate\":45,\"aid\":2,\"idegen\":1");
    const VideoStore::Settings good{ { "aid", "2" } };
    CHECK(back.load(bad) && back.settings(r.v("film.mkv").id) == good, "kézzel elrontott fájl: a hibás és az ismeretlen kiesik");
    CHECK(back.load("{\"version\":1,\"items\":[{\"path\":\"/a.mkv\",\"duration\":10,\"position\":0}]}") && back.settings("v_" + media::hashId("/a.mkv")).empty(), "a régi fájl beolvasható");
    CHECK(back.load("{\"version\":1,\"items\":[{\"path\":\"/a.mkv\",\"settings\":[1]}]}"), "nem objektum: nem számít");
    {   // csatornamód: öt érték, filmenként megjegyezve
        r.q.play({ r.v("masik.mp4") }, 0);
        r.videoPlays(0);
        for (const char* v : { "\"bal\"", "1", "true", "\"\"" }) set(std::string("\"key\":\"channels\",\"value\":") + v);
        CHECK(!settings().get("channels"), "ismeretlen csatornamód hatástalan");
        for (const char* v : { "mono", "swap", "left", "right" }) {
            set(std::string("\"key\":\"channels\",\"value\":\"") + v + "\"");
            CHECK(settings().get("channels") && settings().get("channels")->str == v && J(r.a.last("video_cmd")).get("value")->str == v, "csatornamód: %s", v);
        }
        r.q.clear();
        waitUntil([&] { return r.status() == "idle"; });
        CHECK(r.store.settings(r.v("masik.mp4").id) == VideoStore::Settings({ { "channels", "\"right\"" } }), "a film megjegyzi");
        r.q.play({ r.v("masik.mp4") }, 0);
        CHECK(r.videoPlays(0) && opened().get("settings") && opened().get("settings")->get("channels") && opened().get("settings")->get("channels")->str == "right", "a következő megnyitás viszi");
        set("\"key\":\"channels\",\"value\":\"stereo\"");
        r.q.clear();
        waitUntil([&] { return r.status() == "idle"; });
        CHECK(r.store.settings(r.v("masik.mp4").id).empty(), "az alapállás nem marad a fájlban");
    }
    {   // külön hangfájl: az útvonala csak a gazdáé és a mentésé, a neve csak a helyi felületé
        Rig x; x.host(",\"features\":[\"remember\",\"audiofile\"]");
        const std::string own = file("Rendezői hang.flac"), mine = "\"" + media::jsonEscape(own) + "\"";
        const auto audio = [&](bool remote = false) { const json::Value v = J(x.ctl.stateJson(remote)); return v.get("audioFile") ? *v.get("audioFile") : json::Value{}; };
        const auto asked = [&] { const json::Value v = J(x.a.last("video_open")); return v.get("audioFile") ? v.get("audioFile")->str : std::string(); };
        const auto event = [&](const std::string& rest) { x.ctl.hostMessage(1, "video_event", J("{\"token\":" + std::to_string(static_cast<int>(J(x.a.last("video_open")).get("token")->num)) + ",\"event\":\"audiotrack\"," + rest + "}")); };
        const auto again = [&] { x.q.clear(); waitUntil([&] { return x.status() == "idle"; }); x.q.play({ x.v("masik.mp4") }, 0); return x.videoPlays(0); };
        x.q.play({ x.v("masik.mp4") }, 0);
        CHECK(x.videoPlays(0) && asked().empty() && audio().obj.empty(), "alapból nincs külön hangfájl");
        event("\"path\":\"relativ.flac\"");
        CHECK(audio().obj.empty(), "hibás útvonal nem számít");
        x.peak = 1.3;
        const auto loud = [&] { return x.ctl.stateJson().find("\"tooLoud\":true") != std::string::npos; };
        CHECK(waitUntil(loud), "a film hangja túl hangos");
        x.peak = 0.5;
        event("\"path\":" + mine);
        CHECK(!loud(), "az új hangsávnál a „túl hangos” figyelés újraindul");
        CHECK(audio().get("name") && audio().get("name")->str == "Rendezői hang.flac" && !audio().get("missing")->b, "az állapotban a fájl neve áll");
        CHECK(audio(true).obj.empty() && x.ctl.stateJson().find(g_dir.filename().string()) == std::string::npos, "távoli eszköz a nevét sem kapja meg, útvonal sehol nincs");
        CHECK(again() && asked() == own, "a következő megnyitás viszi");
        event("\"missing\":true");
        CHECK(audio().get("missing") && audio().get("missing")->b && x.store.audioFile(x.v("masik.mp4").id) == own, "eltűnt fájl: jelzi, de nem felejti el");
        VideoStore b2;
        CHECK(b2.load(x.videosDoc) && b2.audioFile(x.v("masik.mp4").id) == own && b2.audioFile(x.v("film.mkv").id).empty(), "újraindítás után is megvan");
        event("\"path\":" + mine);
        x.ctl.set(J("{\"key\":\"aid\",\"value\":1}"), true);
        CHECK(audio().obj.empty() && again() && asked().empty(), "a film egyik sávját választva elfelejti");
        event("\"path\":" + mine); event("\"path\":\"\"");
        CHECK(audio().obj.empty() && x.videosDoc.find("audioFile") == std::string::npos, "visszaváltva sem marad meg");
    }
    {   // az ablak film közben eltűnik
        r.q.play({ r.v("film.mkv") }, 0);
        r.videoPlays(0);
        set("\"key\":\"rotate\",\"value\":180");
        r.ctl.hostGone(1);
        CHECK(r.store.settings(r.v("film.mkv").id).count("rotate") == 1, "bezárt ablak: a beállítás megmarad");
    }
    {   // régi ablak: nem küld "features" mezőt
        Rig old; old.store.load(r.videosDoc); old.host();
        old.q.play({ old.v("film.mkv") }, 0);
        CHECK(old.videoPlays(0) && !J(old.a.last("video_open")).get("settings") && J(old.a.last("video_open")).get("sid")->num == 0 &&
              J(old.ctl.stateJson()).get("settings")->obj.empty() && !J(old.ctl.stateJson()).get("features"), "régi ablak: nem kap megjegyzettet, és a lap sem mutatja");
        old.ctl.set(J("{\"key\":\"rotate\",\"value\":270}"), false);
        old.q.clear();
        waitUntil([&] { return old.status() == "idle"; });
        CHECK(old.store.settings(old.v("film.mkv").id).count("audioDelayMs") == 1, "és nem is törli, amit a mostani ablak megjegyzett");
    }
}

static void testMini() {
    std::printf("[14] Kisablak\n");
    const auto want = [](Rig& r, const char* v) { r.ctl.set(J(std::string("{\"key\":\"mini\",\"value\":") + v + "}"), false); };
    {
        Rig old; old.host(",\"features\":[\"remember\"]");
        old.q.play({ old.v("film.mkv") }, 0);
        old.videoPlays(0);
        want(old, "true");
        CHECK(!old.a.count("\"key\":\"mini\"") && !J(old.ctl.stateJson()).get("mini"), "amelyik ablak nem tudja, attól nem kérjük, és az állapotban sincs");
    }
    Rig r; r.host(",\"features\":[\"mini\"]");
    const auto state = [&] { return J(r.ctl.stateJson()); };
    want(r, "true");
    CHECK(!r.a.count("\"key\":\"mini\"") && !state().get("mini"), "film nélkül nincs");
    r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
    r.videoPlays(0);
    want(r, "1"); want(r, "true");
    CHECK(r.a.count("\"key\":\"mini\"") == 1 && state().get("mini") && !state().get("mini")->b, "a kérés átmegy, de az állapot csak a tényleges nyitás után változik");
    r.a.event(r.a.token, "\"event\":\"mini\",\"on\":true,\"top\":false");
    CHECK(waitUntil([&] { return state().get("mini")->b; }) && state().get("miniTop") && !state().get("miniTop")->b, "nyitva, de nem maradhat felül");
    r.a.event(r.a.token, "\"event\":\"mini\",\"on\":true,\"top\":true");
    CHECK(waitUntil([&] { return !state().get("miniTop"); }) && state().get("mini")->b, "nyitva, felül");
    r.a.end();
    CHECK(waitUntil([&] { return r.videoPlays(1); }) && !state().get("mini")->b, "új filmnél az ablak jelzi újra");
    CHECK(r.videosDoc.find("mini") == std::string::npos, "a filmhez nem jegyezzük meg");
    {   // másik kijelzőről kisablakba: csak a tényleges nyitás felejti el a kijelzőt
        Rig x; x.host(",\"features\":[\"mini\"]");
        const auto asked = [&] { return J(x.a.last("video_open")).get("screen")->str; };
        x.q.play({ x.v("film.mkv"), x.v("masik.mp4"), x.v("film.mkv") }, 0);
        x.videoPlays(0);
        x.ctl.set(J("{\"key\":\"screen\",\"value\":\"HDMI-1\"}"), false);
        want(x, "true");
        x.a.end();
        CHECK(waitUntil([&] { return x.videoPlays(1); }) && asked() == "HDMI-1", "ha a kisablak nem nyílt meg, a következő film is a választott kijelzőn megy");
        x.a.event(x.a.token, "\"event\":\"mini\",\"on\":false,\"top\":false");
        want(x, "true");
        x.a.event(x.a.token, "\"event\":\"mini\",\"on\":true,\"top\":true");
        CHECK(waitUntil([&] { return J(x.ctl.stateJson()).get("mini")->b; }), "a kisablak megnyílt");
        x.a.end();
        CHECK(waitUntil([&] { return x.videoPlays(2); }) && asked().empty(), "a következő film nem ugrik vissza a másik kijelzőre");
    }
}

static void testPicture() {
    std::printf("[13] Színek és csíklevágás\n");
    Rig r; r.host(",\"features\":[\"remember\",\"picture\",\"crop\"]");
    const auto set = [&](const std::string& k, const std::string& v) { r.ctl.set(J("{\"key\":\"" + k + "\",\"value\":" + v + "}"), false); };
    const auto state = [&] { return J(r.ctl.stateJson()); };
    const auto saved = [&] { return r.store.settings(r.v("film.mkv").id); };
    const auto reopen = [&] { r.q.clear(); waitUntil([&] { return r.status() == "idle"; }); r.q.play({ r.v("film.mkv") }, 0); return r.videoPlays(0); };
    r.q.play({ r.v("film.mkv") }, 0);
    r.videoPlays(0);
    set("brightness", "12"); set("gamma", "1.25"); set("saturation", "51"); set("contrast", "1.5"); set("gamma", "0"); set("brightness", "\"x\"");
    const json::Value s = *state().get("settings");
    CHECK(s.obj.size() == 2 && s.get("brightness")->num == 12 && s.get("gamma")->num == 1.25 && r.a.count("\"key\":\"gamma\"") == 1, "a jó értékek átmennek, a határon túliak nem");
    CHECK(reopen() && state().get("settings")->obj.empty(), "a színek maguktól nem maradnak meg");
    set("brightness", "12"); set("keepPicture", "true");
    CHECK(reopen() && state().get("settings")->get("brightness") && J(r.a.last("video_open")).get("settings")->get("brightness")->num == 12, "kérésre igen");
    set("keepPicture", "false");
    CHECK(reopen() && state().get("settings")->obj.empty() && saved().empty(), "a kérés visszavonása a színeket is elfelejti");

    set("crop", "\"valami\"");
    CHECK(!state().get("settings")->get("crop"), "ismeretlen érték kiesik");
    set("crop", "\"auto\"");
    CHECK(state().get("settings")->get("crop")->str == "auto" && !state().get("crop"), "amíg keres, nincs eredmény");
    r.a.event(r.a.token, "\"event\":\"crop\",\"x\":0,\"y\":140,\"w\":1920,\"h\":800");
    CHECK(waitUntil([&] { return state().get("crop") != nullptr; }) && state().get("crop")->get("h")->num == 800, "az eredmény az állapotban");
    set("crop", "\"off\"");
    CHECK(!state().get("crop"), "kikapcsolva nincs ott");
    set("crop", "\"auto\"");
    CHECK(!state().get("crop") && reopen() && state().get("settings")->get("crop")->str == "auto" && !state().get("crop"), "a levágás megmarad, az eredményt minden megnyitás újra kéri");

    Rig old; old.host(",\"features\":[\"remember\"]");
    old.q.play({ old.v("film.mkv") }, 0);
    old.videoPlays(0);
    for (const char* k : { "brightness", "crop", "keepPicture" }) old.ctl.set(J(std::string("{\"key\":\"") + k + "\",\"value\":" + (k[0] == 'b' ? "5" : k[0] == 'c' ? "\"auto\"" : "true") + "}"), false);
    CHECK(J(old.ctl.stateJson()).get("settings")->obj.empty() && !old.a.count("\"action\":\"set\""), "amit az ablak nem tud, azt az állapot sem mutatja");
}

static void testLoop() {
    std::printf("[12] Részlet ismétlése filmnél\n");
    double a = 0, b = 0;
    {
        Rig old; old.host(",\"features\":[\"remember\"]");
        old.q.play({ old.v("film.mkv") }, 0);
        CHECK(old.videoPlays(0) && !old.q.setLoop(10, 20) && old.q.loopJson().empty() && old.a.count("\"loop\"") == 0, "az ablak nem tudja: nincs parancs, és az állapot sem állítja");
    }
    Rig r; r.host(",\"features\":[\"loop\"]");
    CHECK(!r.ctl.setLoop(1, 2) && !r.ctl.loopPoints(a, b), "film nélkül nincs");
    r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
    CHECK(r.videoPlays(0) && r.q.setLoop(100, -1) && r.q.loopJson() == "{\"a\":100.000}", "csak az A pont: %s", r.q.loopJson().c_str());
    CHECK(r.q.setLoop(100, 700) && r.q.loopJson() == "{\"a\":100.000,\"b\":600.000}", "a B legfeljebb a film vége (600 s)");
    CHECK(waitUntil([&] { return r.a.count("\"action\":\"loop\"") == 2; }) && r.a.last("\"loop\"").find("\"a\":100.000,\"b\":600.000}") != std::string::npos, "a parancs: %s", r.a.last("\"loop\"").c_str());
    CHECK(!r.q.setLoop(5, 5.2) && !r.q.setLoop(700, 800) && r.ctl.loopPoints(a, b) && a == 100 && b == 600, "túl rövid vagy a filmen kívüli: semmi nem változik");
    CHECK(r.q.setLoop(-1, -1) && r.q.loopJson().empty() && waitUntil([&] { return r.a.last("\"loop\"").find("\"a\":-1}") != std::string::npos; }), "vége: %s", r.a.last("\"loop\"").c_str());
    r.q.setLoop(10, 20);
    r.a.end();
    CHECK(waitUntil([&] { return r.videoPlays(1); }) && r.q.loopJson().empty(), "a következő film nem örökli");
    r.q.setRepeat(PlayQueue::Repeat::Off);
    r.a.end();
    CHECK(waitUntil([&] { return r.status() == "ended"; }) && r.q.setLoop(10, 20) && r.status() == "playing", "a végén álló film az A-tól újra megy");
    r.q.clear();
    CHECK(waitUntil([&] { return r.status() == "idle"; }) && r.q.loopJson().empty() && r.videosDoc.find("loop") == std::string::npos, "leállítva megszűnik, a filmhez nem jegyezzük meg");
}

static void testSubtitles() {
    std::printf("[14] A feliratok kinézete és a második felirat\n");
    const auto prefs = [](Rig& r) { const json::Value v = J(r.ctl.stateJson()); return v.get("prefs") ? *v.get("prefs") : json::Value{}; };
    const auto text = [](const json::Value& v, const char* k) { return v.get(k) ? v.get(k)->stringOr("?") : std::string("-"); };
    const auto set = [](Rig& r, const std::string& k, const std::string& v) { r.ctl.set(J("{\"key\":\"" + k + "\",\"value\":" + v + "}"), false); };
    std::string doc;
    {
        Rig r;
        r.a.tracks = ",\"tracks\":[{\"id\":1,\"kind\":\"sub\",\"codec\":\"subrip\"},{\"id\":2,\"kind\":\"sub\",\"codec\":\"hdmv_pgs_subtitle\"},{\"id\":3,\"kind\":\"sub\",\"codec\":\"ass\"},{\"id\":4,\"kind\":\"audio\",\"codec\":\"aac\"}]";
        r.host(",\"features\":[\"remember\",\"substyle\",\"sub2\"]");
        const json::Value p = prefs(r);
        CHECK(text(p, "subStyle") == "box" && text(p, "subFont") == "sans" && text(p, "subColor") == "#FFFFFF" && text(p, "subOutline") == "none" && text(p, "subBox") == "solid", "film nélkül is látszik, mindig teljes");
        const uint64_t before = r.ctl.version();
        set(r, "subStyle", "\"custom\""); set(r, "subColor", "\"#7cb0ff\"");
        CHECK(text(prefs(r), "subStyle") == "custom" && text(prefs(r), "subColor") == "#7CB0FF" && r.ctl.version() > before, "film nélkül is állítható; a szín egységes alakban");
        for (const auto& [k, v] : { std::pair{ "subStyle", "\"szivárvány\"" }, { "subStyle", "3" }, { "subColor", "\"piros\"" }, { "subColor", "\"#12345G\"" }, { "subFont", "\"\"" }, { "subBox", "true" } }) set(r, k, v);
        CHECK(text(prefs(r), "subStyle") == "custom" && text(prefs(r), "subColor") == "#7CB0FF" && text(prefs(r), "subFont") == "sans" && text(prefs(r), "subBox") == "solid", "hibás érték hatástalan");
        r.q.play({ r.v("film.mkv"), r.v("masik.mp4") }, 0);
        const json::Value o = r.videoPlays(0) ? J(r.a.last("video_open")) : json::Value{};
        CHECK(o.get("prefs") && text(*o.get("prefs"), "subStyle") == "custom" && text(*o.get("prefs"), "subBox") == "solid", "a megnyitás viszi, mind az ötöt");
        set(r, "subFont", "\"mono\"");
        CHECK(waitUntil([&] { return r.a.count("\"key\":\"subFont\",\"value\":\"mono\"") == 1; }), "film közben az ablak azonnal megkapja");
        set(r, "sid2", "2"); set(r, "sid2", "4"); set(r, "sid2", "9"); set(r, "sid2", "0");
        CHECK(r.a.count("\"sid2\"") == 0 && !J(r.ctl.stateJson()).get("settings")->get("sid2"), "képes, hang- vagy nem létező sáv: elutasítva");
        set(r, "sid2", "3");
        CHECK(waitUntil([&] { return r.a.count("\"key\":\"sid2\",\"value\":3") == 1; }) && J(r.ctl.stateJson()).get("settings")->get("sid2")->num == 3, "szöveges sáv: rendben");
        r.q.jump(1);
        CHECK(r.videoPlays(1) && !J(r.ctl.stateJson()).get("settings")->get("sid2") && text(prefs(r), "subFont") == "mono", "a másik film a kinézetet megkapja, a második feliratot nem");
        r.q.jump(0);
        CHECK(r.videoPlays(0) && J(r.a.last("video_open")).get("settings") && J(r.a.last("video_open")).get("settings")->get("sid2")->num == 3, "az elsőnél megjegyezve");
        set(r, "sid2", "-1"); set(r, "subColor", "\"#FFFFFF\"");
        r.q.clear();
        CHECK(waitUntil([&] { return r.status() == "idle"; }) && r.videosDoc.find("sid2") == std::string::npos && r.videosDoc.find("\"subtitles\":{\"subFont\":\"mono\",\"subStyle\":\"custom\"}") != std::string::npos, "a fájlba csak az alaptól eltérő kerül");
        doc = r.videosDoc;
    }
    VideoStore s;
    CHECK(s.load(doc) && s.subtitleStyle().at("subFont") == "\"mono\"" && s.subtitleStyle().size() == 5, "újraindítás után is megvan");
    CHECK(s.load("{\"subtitles\":{\"subStyle\":7,\"subBox\":\"half\",\"idegen\":1},\"items\":[]}") && s.subtitleStyle().at("subStyle") == "\"box\"" && s.subtitleStyle().at("subBox") == "\"half\"" && s.subtitleStyle().size() == 5, "kézzel elrontott fájl: a hibás kiesik");
    CHECK(s.load("{\"items\":[]}") && s.subtitleStyle().at("subBox") == "\"solid\"", "régi fájl: alapértékek");
    Rig old; old.host();
    old.q.play({ old.v("film.mkv") }, 0);
    set(old, "subStyle", "\"yellow\""); set(old, "sid2", "1");
    CHECK(old.videoPlays(0) && !J(old.ctl.stateJson()).get("prefs") && !J(old.a.last("video_open")).get("prefs") && old.a.count("subStyle") == 0 && old.a.count("sid2") == 0, "régi ablak: nem kap és nem mutat ilyet");
}

static void testOtherSoundWaits() {
    std::printf("[15] Rádió, UPnP és mérőjel nem indul a még szóló filmre\n");
    Rig r; r.host();
    r.q.play({ r.v("film.mkv") }, 0);
    CHECK(r.videoPlays(0), "a film szól");
    r.a.deaf = true;   // az ablak nem jelez vissza
    std::string e;
    CHECK(!r.fp.open(file("hosszu.wav"), &e, 0, true) && e == "stop_timeout" && !r.fp.isPlaying(), "a mérőjel hibát kap (%s)", e.c_str());
    e.clear();
    CHECK(!r.fp.openStream(player::openDecoder(file("hosszu.wav")), "Adó", &e) && e == "stop_timeout" && !r.fp.hasTrack() && r.out->overlaps == 0, "a rádió is, és semmi nem szólt a film alatt");
    r.a.deaf = false;
    r.a.event(r.a.token, "\"event\":\"stopped\"");
    CHECK(waitUntil([&] { return !r.ctl.running(); }) && r.fp.open(file("hosszu.wav"), &e) && r.fp.isPlaying(), "a visszajelzés után már indul");
}

static void testPausedSettings() {
    std::printf("[16] Szünetben állított beállítás is megmarad\n");
    Rig r; r.host(",\"features\":[\"remember\"]");
    const auto set = [&](const std::string& k, const std::string& v) { r.ctl.set(J("{\"key\":\"" + k + "\",\"value\":" + v + "}"), false); };
    r.q.play({ r.v("film.mkv") }, 0);
    r.videoPlays(0);
    r.q.command("pause", 0);
    CHECK(waitUntil([&] { return r.status() == "paused"; }), "szünet");
    sleepMs(300);
    const int before = r.saves;
    for (int i = 1; i <= 40; ++i) { set("subDelayMs", std::to_string(i * 50)); sleepMs(10); }
    CHECK(r.saves == before, "húzott csúszka: lépésenként nincs fájlírás (%d)", r.saves - before);
    CHECK(waitUntil([&] { return r.saved("\"subDelayMs\":2000"); }, 3000) && r.saves == before + 1, "a végén egyszer mentődik, a film elindítása nélkül");
    set("rotate", "90");
    r.a.event(r.a.token, "\"event\":\"error\",\"code\":\"failed\"");
    CHECK(waitUntil([&] { return r.saved("\"rotate\":90"); }), "hibával végződő filmnél sem vész el");
}

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    // A zenetár a mappák valódi útvonalával dolgozik; a macOS (/var) és a Windows (RUNNER~1) ideiglenes mappájának két neve van
    g_dir = fs::canonical(fs::temp_directory_path()) / ("aq_video_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(g_dir);
    wav("rovid.wav", 0.6); wav("rovid2.wav", 0.6); wav("hosszu.wav", 240);
    for (const char* n : { "film.mkv", "masik.mp4", "rossz.mkv", "h265.mkv" }) std::ofstream(g_dir / n) << "x";
    std::ofstream(g_dir / fs::path(u8"árvíz.mkv")) << "x";
    testMixed();
    testDevice();
    testEndPolicy();
    testRefuse();
    testErrors();
    testTooLoud();
    testStopTimeout();
    testHostLoss();
    testTwoHosts();
    testRemoteNeeds();
    testPause();
    testStress();
    testSameAgain();
    testStore();
    testLibraryVideo();
    testBeside();
    testSeries();
    testSeriesVoice();
    testUrl();
    testLiveCap();
    testRemembered();
    testLoop();
    testPicture();
    testSubtitles();
    testOtherSoundWaits();
    testPausedSettings();
    testMini();
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
