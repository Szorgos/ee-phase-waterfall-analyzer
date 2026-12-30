/**
 * @file test_playback.cpp
 * @brief Részlet ismétlése (FilePlayer::setLoop), megállás a szám végén és időre (PlayQueue::setStopAfter), jelölések (marks.hpp), és
 *        ezek üzenetei (library_bridge.hpp: attachPlayback). A lejátszó kimenete memóriába megy, hang nem szól.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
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
#include "file_player.hpp"
#include "library_bridge.hpp"
#include "marks.hpp"
#include "mini_json.hpp"
#include "play_queue.hpp"
#include "test_tmpdir.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::player;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static const std::string kData = std::getenv("AQ_TEST_DATA_DIR") ? std::getenv("AQ_TEST_DATA_DIR") : AQ_TEST_DATA_DIR;
static fs::path root() { return aq_test::tempRoot("aq_playback"); }

static bool waitFor(const std::function<bool()>& cond, int maxMs = 10000) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    while (!cond()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

/** Kimenet, amelyből a teszt húzza ki a mintákat; run(true) után magától is fogy, kb. valós ütemben. */
class TestOutput : public PlayerOutput {
public:
    TestOutput() : th_([this] {
        std::vector<float> b(480 * 2);
        while (!quit_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (running_) pull(b.data(), 480);
        }
    }) {}
    ~TestOutput() override { quit_ = true; th_.join(); }
    bool open(uint32_t sr, RenderFn r, std::string*) override { std::lock_guard<std::mutex> l(m_); rate = sr; render_ = std::move(r); dop_ = nullptr; active_ = false; return true; }
    bool openDop(uint32_t sr, RenderDopFn r, std::string*) override { std::lock_guard<std::mutex> l(m_); rate = sr; dop_ = std::move(r); render_ = nullptr; active_ = false; return true; }
    void close() override { std::lock_guard<std::mutex> l(m_); render_ = nullptr; dop_ = nullptr; }
    void setActive(bool a) override { std::lock_guard<std::mutex> l(m_); active_ = a; }
    void lock() override { m_.lock(); }
    void unlock() override { m_.unlock(); }
    bool pull(float* s, size_t n) { std::lock_guard<std::mutex> l(m_); if (!active_ || !render_) return false; render_(s, n); return true; }
    bool pullDop(int32_t* s, size_t n) { std::lock_guard<std::mutex> l(m_); if (!active_ || !dop_) return false; dop_(s, n); return true; }
    void run(bool on) { running_ = on; }
    std::atomic<uint32_t> rate{0};

private:
    std::mutex m_;
    RenderFn render_;
    RenderDopFn dop_;
    bool active_ = false;
    std::atomic<bool> quit_{false}, running_{false};
    std::thread th_;
};

struct Rig {
    TestOutput* out = new TestOutput();
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    /** n keret, 256-os adagokban, a puffer feltöltését megvárva. */
    std::vector<float> take(size_t n) {
        std::vector<float> v(n * 2, 0.0f);
        for (size_t at = 0; at < n;) {
            const size_t k = std::min<size_t>(256, n - at);
            waitFor([&] { return p.bufferedFrames() >= k || p.decodeAtEnd(); });
            if (!out->pull(v.data() + at * 2, k)) { v.resize(at * 2); break; }
            at += k;
        }
        return v;
    }
};

static std::string writeWav(const char* name, uint32_t rate, const std::vector<float>& x) {
    const std::string path = (root() / name).string();
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 4);
    f.write("RIFF", 4); u32(36 + data); f.write("WAVEfmt ", 8); u32(16); u16(3); u16(2); u32(rate);
    u32(rate * 8); u16(8); u16(32); f.write("data", 4); u32(data);
    f.write(reinterpret_cast<const char*>(x.data()), data);
    return path;
}

/** Minden minta más, így a helye egyértelmű. */
static std::vector<float> numbered(size_t frames) {
    std::vector<float> x(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        x[2 * i] = static_cast<float>(i + 1) / 4194304.0f;
        x[2 * i + 1] = -x[2 * i];
    }
    return x;
}

/** A kimenet egyezik-e a várttal: az ismétlés szerinti hely mintája, az átvezetések kivételével bitre. */
static size_t mismatches(const std::vector<float>& got, const std::vector<float>& src, size_t from, size_t in, size_t out, size_t fade, bool smooth = true) {
    size_t bad = 0, at = from;
    for (size_t i = 0; i < got.size() / 2; ++i) {
        const float want = src[2 * at];
        if (at + fade < out || at >= out) bad += std::memcmp(&got[2 * i], &want, 4) != 0;
        else if (smooth) {
            // az átvezetés a két anyag közt marad
            const size_t k = at - (out - fade);
            const float head = in + k >= fade ? src[2 * (in + k - fade)] : 0.0f;
            bad += got[2 * i] > std::max(want, head) + 1e-6f || got[2 * i] < std::min(want, head) - 1e-6f;
        }
        if (++at == out) at = in;
    }
    return bad;
}

static void testLoopPcm() {
    std::printf("[1] Részlet ismétlése: mintapontos ugrás, hely, bekapcsolás és kikapcsolás menet közben\n");
    constexpr size_t kRate = 48000, kFade = kRate / 200;
    const auto src = numbered(kRate * 6);
    const std::string wav = writeWav("szam.wav", kRate, src);
    Rig r;
    double a = 0, b = 0;
    CHECK(!r.p.setLoop(1.0, 2.0) && !r.p.loop(a, b), "szám nélkül nincs mit ismételni");
    r.p.open(wav);
    CHECK(!r.p.loop(a, b) && !r.p.setLoop(1.0, 1.2) && !r.p.setLoop(7.0, 8.0) && !r.p.setLoop(std::nan(""), 2.0) && !r.p.loop(a, b), "túl rövid vagy a számon kívüli részlet: elutasítva");
    CHECK(r.p.setLoop(1.0, -1.0) && r.p.loop(a, b) && a == 1.0 && b < 0, "csak az A pont: még nem ismétel");
    CHECK(r.p.setLoop(1.0, 1.75) && r.p.loop(a, b) && a == 1.0 && b == 1.75, "A és B");
    auto x = r.take(kRate * 5);
    CHECK(x.size() == kRate * 10 && mismatches(x, src, 0, kRate, kRate * 7 / 4, kFade) == 0, "öt másodpercen át minden minta a helyén, a varratok kivételével bitre (%zu eltérés)",
          mismatches(x, src, 0, kRate, kRate * 7 / 4, kFade));
    // 5,0 s kimenet: 1,75 s az első B-ig, utána 0,75 s-onként újra; 3,25 = 4 · 0,75 + 0,25
    CHECK(std::fabs(r.p.position() - 1.25) < 0.001, "a hallott hely a részleten belül van: %.3f s", r.p.position());
    // a pufferben (1 s) már ott a következő varrat
    CHECK(r.p.setLoop(-1.0, -1.0) && !r.p.loop(a, b), "kikapcsolva nincs ismétlés");
    x = r.take(kRate);
    CHECK(mismatches(x, src, kRate * 5 / 4, 0, src.size(), 0) == 0, "kikapcsolás után a szám a B-n túl megy tovább, több ugrás nélkül");
    CHECK(std::fabs(r.p.position() - 2.25) < 0.001, "a hely: %.3f s", r.p.position());
    CHECK(r.p.setLoop(0.5, 2.0), "B a hallott hely előtt");
    x = r.take(kRate);
    CHECK(mismatches(x, src, kRate / 2, kRate / 2, kRate * 2, kFade) == 0, "azonnal az A-ra ugrik");
    CHECK(r.p.setLoop(0.0, 1.8), "új B 0,3 s-mal a hallott hely után, amit a dekóder már rég elhagyott");
    x = r.take(kRate * 2);
    CHECK(mismatches(x, src, kRate * 3 / 2, 0, kRate * 9 / 5, kFade) == 0, "a B-nél ugrik, az A a szám eleje");
    r.p.pause();
    CHECK(r.p.setLoop(3.0, 60.0) && r.p.loop(a, b) && b == 6.0, "szünetben is állítható, a B legfeljebb a szám vége");
    r.p.seek(5.0);
    r.p.play();
    r.take(kRate / 100);   // a folytatás felúsztatása
    x = r.take(kRate * 5);
    CHECK(mismatches(x, src, kRate * 5 + kRate / 100, kRate * 3, kRate * 6, kFade) == 0 && r.p.isPlaying(), "a szám végéig tartó részletnél a szám nem ér véget");
    CHECK(r.p.reopenForSettings() && r.p.loop(a, b) && a == 3.0, "a kimenet újranyitása után is megmarad");
    r.p.open(wav);
    CHECK(!r.p.loop(a, b), "új megnyitás törli");
    r.p.openStream(openDecoder(wav), "Adó");
    CHECK(!r.p.setLoop(1.0, 2.0), "élő adásnál nincs");
}

static void testLoopFormats() {
    std::printf("[2] Részlet ismétlése a valódi dekóderekkel\n");
    for (const char* f : { "player_stereo44.flac", "player_stereo44.ogg", "player_stereo44.mp3", "player_stereo44.m4a", "player_stereo48.opus", "player_stereo44.wv" }) {
        const std::string path = kData + "/" + f;
        auto d = openDecoder(path);
        if (!d) { CHECK(false, "%s nem nyílik", f); continue; }
        std::vector<float> src, buf(4096 * 2);
        for (size_t got; (got = d->read(buf.data(), 4096)) > 0;) src.insert(src.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(got * 2));
        const double rate = d->sampleRate();
        const size_t in = static_cast<size_t>(std::llround(0.2 * rate)), out = static_cast<size_t>(std::llround(0.8 * rate)), fade = static_cast<size_t>(rate) / 200;
        Rig r;
        r.p.open(path);
        const bool set = r.p.setLoop(0.2, 0.8);
        const auto x = r.take(static_cast<size_t>(rate * 2.5));
        double worst = 0;
        size_t at = 0, since = SIZE_MAX, worstSince = 0;   // since: az utolsó varrat óta eltelt keretek
        const bool exact = d->bitsPerSample() > 0;         // veszteségmentes: bitre; a többinél a dekóder a tekerés után legfeljebb 0,1 s alatt beáll
        for (size_t i = 0; i < x.size() / 2; ++i, since += since != SIZE_MAX) {
            const double diff = std::fabs(x[2 * i] - src[2 * at]);
            if (at + fade < out && (exact || since > 4800) && diff > worst) { worst = diff; worstSince = since; }
            if (++at == out) { at = in; since = 0; }
        }
        CHECK(set && x.size() / 2 == static_cast<size_t>(rate * 2.5) && worst <= (exact ? 0.0 : 0.02), "%s: a részlet a helyén ismétlődik (legnagyobb eltérés %.5f, a varrat után %zu kerettel)", f, worst, worstSince);
    }
}

static void testLoopUpsampled() {
    std::printf("[3] Részlet ismétlése felmintavételezéssel\n");
    constexpr uint32_t kRate = 44100;
    std::vector<float> src(kRate * 5 * 2);
    for (size_t i = 0; i < src.size() / 2; ++i) src[2 * i] = src[2 * i + 1] = 0.25f * static_cast<float>(std::sin(2 * 3.141592653589793 * 441.0 * static_cast<double>(i) / kRate));
    const std::string wav = writeWav("szinusz.wav", kRate, src);
    Rig r;
    audioopt::AudioOptions o;
    o.upsampleRule = audioopt::UpsampleRule::Double;
    r.p.setUpsampleOptions(o);
    r.p.open(wav);
    CHECK(r.p.isUpsampleActive() && r.out->rate == 88200, "a kimenet %u Hz", r.out->rate.load());
    CHECK(r.p.setLoop(1.0, 2.0), "egy másodperces részlet, a szinusz egész számú periódusa");
    const auto x = r.take(88200 * 5);
    double worst = 0;
    // a részlet egész periódusokból áll, és az átvezetés azonos fázisú jelek közt megy: a kimenet végig ugyanaz a szinusz
    for (size_t i = 88200; i + 200 < x.size() / 2; ++i) worst = std::max(worst, static_cast<double>(std::fabs(x[2 * i] - x[2 * (i + 200)])));
    CHECK(x.size() / 2 == 88200 * 5 && worst < 1e-3, "a varratoknál sincs törés (legnagyobb eltérés %.6f)", worst);
    // 5,0 s kimenet: 2,0 s az első B-ig, utána 1 s-onként: 5,0 → a részlet eleje; a szűrő késleltetése miatt a vége is lehet
    const double pos = r.p.position();
    CHECK(std::fabs(pos - 1.0) < 0.01 || std::fabs(pos - 2.0) < 0.01, "a hallott hely a szűrő késleltetésével együtt is jó: %.3f s", pos);
}

static void testLoopDop() {
    std::printf("[4] Részlet ismétlése DoP-pal: a DSD-bájtok érintetlenek, a jelölő folytonos\n");
    constexpr uint32_t kDsd = 2822400, kBlock = 4096;
    const uint32_t blocks = kDsd * 3 / 8 / kBlock;
    const std::string path = (root() / "szam.dsf").string();
    std::vector<uint8_t> ch(blocks * kBlock);
    for (size_t i = 0; i < ch.size(); ++i) ch[i] = static_cast<uint8_t>((i * 2654435761u) >> 13);
    {
        std::ofstream f(path, std::ios::binary);
        auto put = [&](uint64_t v, int n) { f.write(reinterpret_cast<const char*>(&v), n); };
        const uint64_t data = 2ull * ch.size();
        f.write("DSD ", 4); put(28, 8); put(92 + data, 8); put(0, 8);
        f.write("fmt ", 4); put(52, 8); put(1, 4); put(0, 4); put(2, 4); put(2, 4); put(kDsd, 4); put(1, 4); put(8ull * ch.size(), 8); put(kBlock, 4); put(0, 4);
        f.write("data", 4); put(12 + data, 8);
        for (uint32_t b = 0; b < blocks; ++b)
            for (int c = 0; c < 2; ++c) f.write(reinterpret_cast<const char*>(ch.data() + size_t(b) * kBlock), kBlock);
    }
    Rig r;
    r.p.setDsdDop(true);
    r.p.open(path);
    CHECK(r.p.isDopActive() && r.p.setLoop(0.5, 1.25), "DoP szól, a részlet beállítva");
    std::vector<int32_t> x(176400 * 3 * 2);
    size_t have = 0;
    for (const size_t n = x.size() / 2; have < n;) {
        const size_t k = std::min<size_t>(256, n - have);
        waitFor([&] { return r.p.bufferedFrames() >= k; });
        if (!r.out->pullDop(x.data() + have * 2, k)) break;
        have += k;
    }
    const auto rev = [](uint8_t v) { uint8_t o = 0; for (int i = 0; i < 8; ++i) o = static_cast<uint8_t>(o | (((v >> i) & 1) << (7 - i))); return o; };
    size_t at = 0, bad = 0, marker = 0;
    for (size_t i = 0; i < have; ++i) {
        const uint32_t w = static_cast<uint32_t>(x[2 * i]);
        bad += ((w >> 8) & 0xFF) != rev(ch[2 * at]) || (w & 0xFF) != rev(ch[2 * at + 1]);
        if (i) marker += ((w >> 16) & 0xFF) == ((static_cast<uint32_t>(x[2 * i - 2]) >> 16) & 0xFF);
        if (++at == 176400 * 5 / 4) at = 176400 / 2;
    }
    CHECK(have == 176400 * 3 && bad == 0 && marker == 0, "3 másodperc, négy varrat: %zu hibás keret, %zu jelölőhiba", bad, marker);
}

/** A film helyett: csak a sor felé viselkedik kimenetként. */
class FakeVideo : public QueueOutput {
public:
    bool open(const std::string&, const QueueItem&, uint64_t token, std::string*) override { token_ = token; playing_ = true; ++opens; return true; }
    void stop() override { token_ = 0; }
    void seek(double) override {}
    void command(const std::string& a, double) override { if (a == "pause") { ++pauses; playing_ = false; } }
    uint64_t currentToken() const override { return token_; }
    bool hasTrack() const override { return token_ != 0; }
    double position() const override { return 0; }
    media::Info info() const override { media::Info m; m.playing = token_ != 0 && playing_; return m; }
    void dropPrefetched() override {}
    std::atomic<uint64_t> token_{0};
    std::atomic<bool> playing_{false};
    std::atomic<int> opens{0}, pauses{0};
};

static void testStopAfter() {
    std::printf("[5] Megállás a szám végén, elalvásidőzítő\n");
    using Stop = PlayQueue::StopAfter;
    const std::string wav = writeWav("rovid.wav", 48000, numbered(48000));
    Rig r;
    FakeVideo video;
    PlayQueue q(r.p, [&](const std::string& id, std::string& path) {
        if (id == "lassu") std::this_thread::sleep_for(std::chrono::seconds(3));   // felpörgő lemez
        path = wav;
        return true;
    });
    q.setVideoOutput(&video);
    const auto items = [](std::vector<std::string> ids) { std::vector<QueueItem> v; for (auto& id : ids) { QueueItem it; it.id = id; v.push_back(it); } return v; };
    CHECK(q.stopAfterJson().empty(), "alapból nincs beállítva");
    q.play(items({ "a", "b", "c" }), 0);
    waitFor([&] { return r.p.decodeAtEnd() || r.p.bufferedFrames() > 47000; });   // a második szám már a pufferben van
    q.setStopAfter(Stop::Item);
    CHECK(q.stopAfterJson() == "{\"mode\":\"item\"}", "az állapot: %s", q.stopAfterJson().c_str());
    r.out->run(true);
    CHECK(waitFor([&] { return r.p.state() == FilePlayer::State::Ended; }) && q.currentIndex() == 0, "a szám végigszól, a már betöltött következő nem indul");
    CHECK(waitFor([&] { return q.stopAfterJson().empty(); }), "egyszer hat");
    std::this_thread::sleep_for(std::chrono::milliseconds(600));   // nemleges állítás: két kör alatt indulna
    CHECK(q.currentIndex() == 0 && !r.p.isPlaying(), "később sem indul magától");
    q.play(items({ "a", "b" }), 0);
    CHECK(waitFor([&] { return q.currentIndex() == 1; }), "beállítás nélkül a következő szól");
    q.setStopAfter(Stop::Item);
    q.setStopAfter(Stop::Off);
    q.play(items({ "a", "v_film", "b" }), 0);
    q.setStopAfter(Stop::Item);
    CHECK(waitFor([&] { return q.stopAfterJson().empty(); }) && video.opens == 0, "zene után a film sem indul");
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    CHECK(video.opens == 0, "később sem");
    q.jump(1);
    CHECK(video.opens == 1, "a film kézzel indul");
    q.setStopAfter(Stop::Item);
    q.videoEnded(video.token_);
    CHECK(waitFor([&] { return q.stopAfterJson().empty(); }) && !r.p.isPlaying(), "a film végén is megáll");
    q.setStopAfter(Stop::Time, 0.005);
    const std::string left = q.stopAfterJson();
    CHECK(left == "{\"mode\":\"time\",\"left\":1}", "hátralévő idő: %s", left.c_str());
    CHECK(waitFor([&] { return q.stopAfterJson().empty(); }, 1500) && video.pauses == 1, "lejártakor a film szünetet kap");
    video.stop();
    q.play(items({ "a", "b", "c" }), 0);
    q.setStopAfter(Stop::Time, 0.005);
    CHECK(waitFor([&] { return r.p.state() == FilePlayer::State::Paused; }, 2000), "a zene lágyan megáll, a helye megmarad");
    r.p.stop();
    q.setStopAfter(Stop::Time, 0.005);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    CHECK(q.stopAfterJson() == "{\"mode\":\"time\",\"left\":0}", "két tétel között járt le: még él (%s)", q.stopAfterJson().c_str());
    q.play(items({ "a", "b", "c" }), 0);
    CHECK(waitFor([&] { return r.p.state() == FilePlayer::State::Paused; }, 1500) && waitFor([&] { return q.stopAfterJson().empty(); }, 1000), "a következő tétel megáll, utána kikapcsol");
    r.p.stop();
    q.setStopAfter(Stop::Time, 0.005);
    q.play(items({ "lassu", "b", "c" }), 0);
    CHECK(waitFor([&] { return r.p.state() == FilePlayer::State::Paused; }, 1500), "a lassan (3 s alatt) nyíló tétel is megáll");
    r.p.stop();
    q.setStopAfter(Stop::Time, 0.005);
    CHECK(waitFor([&] { return q.stopAfterJson().empty(); }, 5000), "ha nem szól semmi, magától kikapcsol");
    q.play(items({ "a", "b" }), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    CHECK(r.p.isPlaying(), "utána a következő indítás szól");
    r.p.openStream(openDecoder(wav), "Adó");
    q.setStopAfter(Stop::Time, 0.005);
    CHECK(waitFor([&] { return r.p.state() == FilePlayer::State::Paused; }, 2000), "a rádió is");
    r.p.stop();
    q.setStopAfter(Stop::Item);
    CHECK(waitFor([&] { return q.stopAfterJson().empty(); }, 5000), "leállított lejátszásnál a szám végi megállás nem marad ott a következő indításra");
    q.setVideoOutput(nullptr);
}

static void testMarks() {
    std::printf("[6] Jelölések és üzenetek\n");
    std::string saved;
    int saves = 0;
    MarkStore m([&](const std::string& d) { saved = d; ++saves; });
    CHECK(m.add("t_1", 30.5, "Refrén").empty() && m.add("t_1", 10.0, "").empty() && m.add("v_2", 5.0, "Jelenet").empty(), "felvétel");
    CHECK(m.json("t_1") == "{\"type\":\"marks\",\"id\":\"t_1\",\"items\":[{\"n\":2,\"t\":10.000,\"title\":\"\"},{\"n\":1,\"t\":30.500,\"title\":\"Refrén\"}]}", "hely szerint: %s", m.json("t_1").c_str());
    CHECK(m.rename("t_1", 2, "Eleje \"idézve\"").empty() && m.remove("t_1", 1).empty() && m.rename("t_1", 1, "x") == "unknown" && m.remove("nincs", 1) == "unknown", "átnevezés, törlés, ismeretlen");
    m.add("t_1", 40.0, "Új");
    CHECK(m.json("t_1").find("\"n\":3") != std::string::npos, "a törölt sorszáma nem kerül máshoz");
    const int before = saves;
    CHECK(m.add("v_url", 1.0, "Titok", false).empty() && saves == before && m.doc().find("v_url") == std::string::npos && m.json("v_url").find("Titok") != std::string::npos, "hálózati film: csak a memóriában");
    std::string big(300, 'a');
    big.replace(199, 2, "é");
    m.add("t_3", 1.0, big);
    CHECK(m.add("t_1", -1.0, "") == "bad" && m.add("", 1.0, "") == "bad" && m.add("t_1", 1.0, "\xff") == "bad" && validUtf8(m.doc()) && m.json("t_3").find("é") == std::string::npos, "hibás hely, azonosító, cím; a hosszú cím egész karakternél vágódik");
    MarkStore n;
    CHECK(n.load(saved) && n.json("v_2").find("Jelenet") != std::string::npos && n.json("t_1").find("idézve") != std::string::npos && !n.load("{") && !n.load(""), "a mentés visszaolvasható, a hibás fájl nem töröl semmit");
    for (size_t i = 0; i < MarkStore::kMaxPerId; ++i) n.add("t_4", 1.0, "");
    CHECK(n.add("t_4", 1.0, "") == "full", "egy számnál legfeljebb %zu", MarkStore::kMaxPerId);

    // az üzenetek, a valódi zenetárral és filmlistával
    const fs::path dir = root() / "zene";
    fs::create_directories(dir);
    const std::string wav = writeWav("zene/dal.wav", 48000, numbered(96000));
    std::ofstream(dir / "film.mkv") << "x";
    library::MusicLibrary lib;
    lib.setRoots({ dir.string() });
    lib.waitIdle(10000);
    if (lib.snapshot()->tracks.size() != 1) { CHECK(false, "a próba zenetára üres"); return; }
    const std::string track = lib.snapshot()->tracks[0].id;
    VideoStore videos;
    QueueItem film, url;
    CHECK(videos.add((dir / "film.mkv").string(), film, nullptr) && videos.addUrl("https://pelda.hu/film.mkv?kulcs=titok", url, nullptr), "film és hálózati film");
    Rig r;
    PlayQueue q(r.p, [&](const std::string& id, std::string& path) { return lib.trackPath(id, path); });
    BridgeCallbacks cb;
    library::attachPlayback(cb, lib, q, m, &videos);
    const auto ask = [&](const std::string& type, const std::string& body, bool guest = false) {
        json::Value v;
        json::parse("{" + body + "}", v);
        return cb.playbackRequest(type, v, guest);
    };
    const auto has = [](const std::string& s, const char* part) { return s.find(part) != std::string::npos; };
    CHECK(cb.playbackStatus().empty(), "alapból nincs új mező az állapotban");
    std::string e;
    q.play({ [&] { QueueItem it; it.id = track; return it; }() }, 0, &e);
    CHECK(ask("loop_set", "\"a\":0.5,\"b\":1.5").empty() && cb.playbackStatus() == ",\"loop\":{\"a\":0.500,\"b\":1.500}", "loop_set: %s", cb.playbackStatus().c_str());
    ask("loop_set", "\"a\":0.25");
    CHECK(cb.playbackStatus() == ",\"loop\":{\"a\":0.250}", "csak az A pont: %s", cb.playbackStatus().c_str());
    ask("loop_set", "\"a\":-1");
    ask("stop_after", "\"mode\":\"time\",\"minutes\":15");
    CHECK(cb.playbackStatus() == ",\"stopAfter\":{\"mode\":\"time\",\"left\":900}", "stop_after: %s", cb.playbackStatus().c_str());
    ask("stop_after", "\"mode\":\"time\",\"minutes\":-3");
    ask("stop_after", "\"mode\":\"valami\"");
    ask("stop_after", "\"mode\":\"item\",\"only\":true");
    CHECK(has(cb.playbackStatus(), "\"left\":900"), "hibás érték nem változtat");
    ask("stop_after", "\"mode\":\"off\"");
    CHECK(cb.playbackStatus().empty(), "kikapcsolva eltűnik");
    CHECK(has(ask("mark_add", "\"id\":\"" + track + "\",\"t\":1.5,\"title\":\"Szóló\"", true), "\"title\":\"Szóló\""), "zene jelölése vendégtől is");
    CHECK(has(ask("mark_add", "\"id\":\"t_nincs\",\"t\":1"), "\"error\":\"unknown\"") && !has(m.doc(), "t_nincs"), "ismeretlen azonosítóhoz nem");
    CHECK(has(ask("mark_add", "\"id\":\"" + film.id + "\",\"t\":60,\"title\":\"Üldözés\""), "Üldözés"), "film jelölése");
    for (const char* t : { "marks_get", "mark_add", "mark_rename", "mark_remove" }) {
        const std::string a = ask(t, "\"id\":\"" + film.id + "\",\"t\":1,\"n\":1,\"title\":\"x\"", true);
        CHECK(has(a, "\"error\":\"remote\"") && !has(a, "Üldözés"), "%s: vendég a filmekét nem látja és nem módosítja", t);
    }
    CHECK(has(ask("marks_get", "\"id\":\"" + film.id + "\""), "Üldözés"), "a saját gép és a rendszergazda igen");
    ask("mark_add", "\"id\":\"" + url.id + "\",\"t\":2,\"title\":\"Hálózati\"");
    CHECK(has(ask("marks_get", "\"id\":\"" + url.id + "\""), "Hálózati") && !has(m.doc(), "Hálózati") && !has(m.doc(), "pelda.hu"), "hálózati film jelölése nem kerül a fájlba");
}

/** Egy valódi FLAC fájl másolata megnövelt STREAMINFO keretszámmal: a dekóder ennyit jelent, de hamarabb elfogy. */
static std::string writeInflatedFlac(const char* name, uint64_t claimedFrames) {
    std::ifstream in(kData + "/player_stereo44.flac", std::ios::binary | std::ios::ate);
    std::vector<unsigned char> buf(static_cast<size_t>(std::max<std::streamoff>(0, in.tellg())));
    in.seekg(0);
    if (!buf.empty()) in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    // FLAC STREAMINFO: a 21. bájt alsó 4 bitje + 22..25. bájt a 36 bites totalSamples (big-endian)
    if (buf.size() >= 26) {
        buf[21] = static_cast<unsigned char>((buf[21] & 0xF0u) | ((claimedFrames >> 32) & 0x0Fu));
        buf[22] = static_cast<unsigned char>((claimedFrames >> 24) & 0xFFu);
        buf[23] = static_cast<unsigned char>((claimedFrames >> 16) & 0xFFu);
        buf[24] = static_cast<unsigned char>((claimedFrames >> 8) & 0xFFu);
        buf[25] = static_cast<unsigned char>(claimedFrames & 0xFFu);
    }
    const std::string path = (root() / name).string();
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return path;
}

static void testLoopShortHeader() {
    std::printf("[1b] Pontatlan hosszúságú fájl ismétlése a végéig\n");
    constexpr size_t kRate = 44100;
    auto refDec = openDecoder(kData + "/player_stereo44.flac");
    std::vector<float> src, tmp(4096 * 2);
    for (size_t g; refDec && (g = refDec->read(tmp.data(), 4096)) > 0;)
        src.insert(src.end(), tmp.begin(), tmp.begin() + static_cast<std::ptrdiff_t>(g * 2));
    const size_t actualFrames = src.size() / 2;   // 1,0 s valódi adat; a fejléc 6,0 s-ot mond
    const std::string flac = writeInflatedFlac("pontatlan_hossz.flac", kRate * 6);
    Rig r;
    CHECK(r.p.open(flac) && r.p.setLoop(0.2, 6.0), "pontatlan fejlécű fájl megnyitva, ismétlés 0,2–6,0 s");
    const size_t in = static_cast<size_t>(std::llround(0.2 * kRate));
    // 4,0 s: 0..1,0 s + 3 teljes kör (0,2..1,0 s = 2,4 s) + 0,6 s (0,2..0,8 s). Az első kör végén derül ki a valódi hossz, ott a váltás
    // még éles; onnantól az az utolsó pont, és a szokásos 5 ms-os átvezetés szól.
    const auto x = r.take(kRate * 4);
    const size_t first = actualFrames, round = actualFrames - in, fade = kRate / 200;
    const std::vector<float> one(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(std::min(x.size(), first * 2)));
    const std::vector<float> rest(x.begin() + static_cast<std::ptrdiff_t>(std::min(x.size(), first * 2)), x.end());
    const size_t bad = mismatches(one, src, 0, in, actualFrames, 0, false) + mismatches(rest, src, in, in, actualFrames, fade, false);
    CHECK(x.size() == kRate * 8 && bad == 0 && r.p.isPlaying(), "legalább három kör, a minták a helyükön, a szám nem ér véget (%zu eltérés)", bad);
    const auto step = [&](size_t frame) { double m = 0; for (size_t k = frame - fade; k < frame + fade; ++k) m = std::max(m, static_cast<double>(std::fabs(x[2 * k] - x[2 * k - 2]))); return m; };
    double usual = 0;
    for (size_t k = 1; k < first - fade; ++k) usual = std::max(usual, static_cast<double>(std::fabs(x[2 * k] - x[2 * k - 2])));
    CHECK(step(first + round) <= usual * 1.5 && step(first + 2 * round) <= usual * 1.5, "a második körtől nincs kattanás a varratnál (%.4f, %.4f; máshol legfeljebb %.4f)", step(first + round), step(first + 2 * round), usual);
    CHECK(std::fabs(r.p.position() - 0.8) < 0.02, "a hallott hely a részleten belül: %.3f s", r.p.position());

    // A valódi vég előtt 50 ms-mal kezdődő részlet: egyetlen dekódolási adagnál (4096 keret) rövidebb, és így sem szakad meg
    Rig r3;
    CHECK(r3.p.open(flac) && r3.p.setLoop(0.95, 6.0), "rövid valódi részlet: ismétlés 0,95–6,0 s");
    const size_t in3 = static_cast<size_t>(std::llround(0.95 * kRate));
    const auto y = r3.take(kRate * 3 / 2);
    const std::vector<float> one3(y.begin(), y.begin() + static_cast<std::ptrdiff_t>(std::min(y.size(), first * 2)));
    const std::vector<float> rest3(y.begin() + static_cast<std::ptrdiff_t>(std::min(y.size(), first * 2)), y.end());
    const size_t bad3 = mismatches(one3, src, 0, in3, actualFrames, 0, false) + mismatches(rest3, src, in3, in3, actualFrames, fade, false);
    CHECK(y.size() == kRate * 3 && bad3 == 0 && r3.p.isPlaying(), "tíz kör után is szól, a minták a helyükön (%zu eltérés)", bad3);

    // Egyetlen minta sem jön a visszaugrás után (A pont a valós adaton túl): végtelen ciklus nélkül lezárul
    Rig r2;
    CHECK(r2.p.open(flac), "pontatlan fejlécű fájl megnyitva az üres visszaugráshoz");
    r2.p.pause();
    CHECK(r2.p.setLoop(2.0, 6.0), "A pont a valós adaton túl (2 s)");
    r2.p.play();
    r2.take(kRate * 2);
    CHECK(waitFor([&] { return r2.p.decodeAtEnd(); }, 2000), "ha visszaugrás után sem jön minta, a szám lezárul");
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    testLoopPcm();
    testLoopShortHeader();
    testLoopFormats();
    testLoopUpsampled();
    testLoopDop();
    testStopAfter();
    testMarks();
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
