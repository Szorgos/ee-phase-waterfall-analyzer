/**
 * @file test_video_audio.cpp
 * @brief A film hangja a lejátszó láncába (film_audio.hpp, film_audio_pipe.hpp), hangeszköz nélkül.
 *
 * A mag szimulált órával megy (tizenkét perc néhány másodperc alatt); a két csatorna egy lassú forgás szinusza és koszinusza,
 * így a kimeneten az erősítéstől függetlenül látszik, a film melyik pontja szól. A cső részei valódi szálakkal, a valódi lánccal (ChainPlayerDsp, SharedPlayerDsp)
 * futnak, a macos/engine/player_output_coreaudio.hpp visszahívását követő próba-kimeneten.
 *
 * Kézi mód, valódi libmpv-vel, némán: test_video_audio --elo <film> (a film hangja: érték = idő / 100).
 */
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <thread>

#include "chain_player_dsp.hpp"
#include "film_audio.hpp"
#include "shared_player_dsp.hpp"
#include "test_video_fake_mpv.hpp"
#include "video_film.hpp"
#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "film_audio_pipe.hpp"
#include "output_turns.hpp"
#endif

using namespace aq_video;
using namespace ee_analyzer;
using namespace ee_analyzer::player;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

// Foglalásszámláló: csak a megjelölt szálon, a megjelölt hívásban számol
static thread_local volatile bool g_track = false;
static std::atomic<uint64_t> g_allocs{ 0 };
void* operator new(std::size_t n) {
    if (g_track) g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static constexpr uint32_t kSr = 48000;
static constexpr size_t kBlock = 512, kBurst = 65536, kPiece = 1024;   // a libmpv 0.42 mért adagjai

static int64_t g_now = 1;                         // a szimulált óra
static int64_t simNow() { return g_now; }

/** Egy film és egy hangeszköz a szimulált órán. A libmpv a rendszer órája szerint ír, az eszköz a sajátja szerint olvas. */
struct Sim {
    FilmAudio a{ simNow };
    double ppm = 0;
    double written = 0, start = 0, device = 0;    // keret, s, s
    std::function<float(double)> signal, right;   // érték a film ideje (s) szerint; right: ha a jobb csatorna más
    std::vector<float> in, out;
    bool writing = true;
    uint32_t rate;

    explicit Sim(uint32_t sr = kSr) : out(2 * kBlock), rate(sr) { a.prepare(sr); }
    void play(double t) {
        a.arm();
        start = device = t;
        written = 0;
        writing = true;
        put(kBurst, t);
    }
    void put(size_t n, double when) {
        in.resize(2 * n);
        for (size_t i = 0; i < n; ++i) {
            const double t = (written + static_cast<double>(i)) / rate;
            in[2 * i] = signal(t);
            in[2 * i + 1] = right ? right(t) : in[2 * i];
        }
        g_now = static_cast<int64_t>(when * 1e9) + 1;
        a.write(in.data(), n);
        written += static_cast<double>(n);
    }
    /** Egy hangblokk; a visszaadott idő a blokk kezdete. */
    double block() {
        while (writing && start + written / rate <= device) put(kPiece, start + written / rate);   // két hangblokk között, a maga idejében
        g_now = static_cast<int64_t>(device * 1e9) + 1;
        const double at = device;
        g_track = true;
        a.render(out.data(), kBlock);
        g_track = false;
        device += static_cast<double>(kBlock) / rate / (1 + ppm * 1e-6);
        return at;
    }
};

static void testClock() {
    std::printf("1. Eltérő órajelek tizenkét percen át (szimulált óra)\n");
    struct Case { const char* what; double before, after; uint32_t rate; };
    for (const Case& c : { Case{ "egyező órák", 0, 0, kSr }, Case{ "az eszköz 300 ppm-mel gyorsabb", 300, 300, kSr },
                           Case{ "az eszköz 300 ppm-mel lassabb, 44,1 kHz", -300, -300, 44100 },
                           Case{ "a hatodik percben +200-ról -200 ppm-re vált", 200, -200, kSr } }) {
        Sim s(c.rate);
        constexpr double kTurn = 10;              // fordulat / s: ±50 ms-ig egyértelmű
        s.signal = [](double t) { return static_cast<float>(0.5 * std::sin(2 * M_PI * kTurn * t)); };
        s.right = [](double t) { return static_cast<float>(0.5 * std::cos(2 * M_PI * kTurn * t)); };
        g_allocs = 0;
        double worst = 0, last = 0, jump = 0;
        float prev = 0;
        s.play(5.0);
        while (s.device < 5 + 720) {
            s.ppm = s.device < 360 ? c.before : c.after;
            const double at = s.block();
            const double turns = std::atan2(s.out[0], s.out[1]) / (2 * M_PI), should = at - s.start - FilmAudio::kReserveSec;
            if (should > 1) {
                last = std::remainder(turns - should * kTurn, 1.0) / kTurn;
                worst = std::max(worst, std::abs(last));
                for (size_t i = 0; i < kBlock; ++i) jump = std::max(jump, std::abs(static_cast<double>(s.out[2 * i]) - prev)), prev = s.out[2 * i];
            } else {
                prev = s.out[2 * kBlock - 2];
            }
        }
        const double slope = 0.5 * 2 * M_PI * kTurn / c.rate;   // ennél meredekebb csak kattanás lehet
        // a végén maradó kb. 1 ms: ennyit csúszik az első három másodpercben, amíg a szabályozó a mércéjét megtanulja
        CHECK(worst < 0.007 && std::abs(last) < 0.0015 && !s.a.lost(), "%s: legnagyobb eltérés %.1f ms, a végén %+.2f ms, szabályozás %+.0f ppm", c.what, worst * 1000,
              last * 1000, s.a.driftPpm());
        CHECK(jump < 1.01 * slope && g_allocs == 0, "  a hang folytonos (a legnagyobb lépés a jel saját lépésének %.3f-szorosa), a hangszálon nincs foglalás (%llu)", jump / slope, static_cast<unsigned long long>(g_allocs.load()));
    }
}

static double toneDb(const std::vector<float>& x, double f) {
    std::complex<double> acc(0, 0);
    for (size_t i = 0; i < x.size(); ++i)
        acc += static_cast<double>(x[i]) * (0.5 - 0.5 * std::cos(2 * M_PI * static_cast<double>(i) / static_cast<double>(x.size() - 1))) *
               std::polar(1.0, -2 * M_PI * f * static_cast<double>(i) / kSr);
    return 20 * std::log10(4 * std::abs(acc) / static_cast<double>(x.size()));
}

static void testTone() {
    std::printf("2. Az átalakítás a magas hangokat sem ingadoztatja\n");
    {
        FineResampler r;
        std::mt19937 rnd(1);
        std::uniform_real_distribution<float> u(-1, 1);
        std::vector<float> x(2 * 5000), y;
        for (float& v : x) v = u(rnd);
        for (size_t i = 0; i < 5000; i += 1000) r.process(&x[2 * i], 1000, 1.0, y);
        CHECK(y.size() == x.size() - 2 * 24 && std::memcmp(y.data(), x.data(), y.size() * 4) == 0, "egyező óráknál a minták változatlanok");
    }
    for (const double f : { 1000.0, 15000.0, 18000.0 }) {
        Sim s;
        s.ppm = 150;
        s.signal = [f](double t) { return static_cast<float>(0.5 * std::sin(2 * M_PI * f * t)); };
        s.play(1);
        double lo = 1e9, hi = -1e9;
        std::vector<float> w;
        while (s.device < 121) {
            s.block();
            if (s.device < 61) continue;
            for (size_t i = 0; i < kBlock; ++i) w.push_back(s.out[2 * i]);
            if (w.size() < 4800) continue;
            const double db = toneDb(w, f / (1 + s.ppm * 1e-6)) + 6.0206;   // a gyorsabb eszköz óráján a hang ennyivel mélyebb
            lo = std::min(lo, db);
            hi = std::max(hi, db);
            w.clear();
        }
        CHECK(lo > -0.1 && hi < 0.1, "%.0f Hz: a szint %+.3f és %+.3f dB közt marad egy percen át", f, lo, hi);
    }
}

static void testLoudness() {
    std::printf("3. Hangerő: nincs ugrás és teljes hangerejű első blokk\n");
    Sim s;
    s.signal = [](double) { return 1.0f; };       // a lehető legrosszabb: azonnal teljes kivezérlés
    const auto steepest = [&](double seconds, float& peak, double& firstSound) {
        static float prev = 0;
        float step = 0;
        peak = 0;
        firstSound = -1;
        for (const double end = s.device + seconds; s.device < end;) {
            const double at = s.block();
            for (size_t i = 0; i < kBlock; ++i) {
                const float x = s.out[2 * i];
                step = std::max(step, std::abs(x - prev));
                peak = std::max(peak, std::abs(x));
                if (x != 0 && firstSound < 0) firstSound = at + static_cast<double>(i) / kSr;
                prev = x;
            }
        }
        return step;
    };
    const float limit = 1.02f / 480;
    float peak = 0;
    double first = 0;
    s.play(1);
    float step = steepest(1, peak, first);
    CHECK(step < limit && peak > 0.99f && std::abs(first - 1.2) < 0.0005, "indulás: 10 ms-os felúszás, az első hang %.1f ms múlva", (first - 1) * 1000);
    s.a.hold();
    step = steepest(0.1, peak, first);
    CHECK(step < limit && s.out[0] == 0 && s.a.silent(), "szünet: 10 ms alatt elhalkul");
    s.put(kPiece, s.device);
    step = steepest(0.5, peak, first);
    CHECK(peak == 0, "szünetben érkező hang elvész");
    s.signal = [](double) { return -1.0f; };
    s.play(s.device);
    step = steepest(1, peak, first);
    CHECK(step < limit && s.out[0] < -0.99f, "tekerés után: a régi (pozitív) hangból semmi, felúszással indul");
    s.writing = false;                            // a libmpv elakad (lassú lemez, hálózat)
    step = steepest(1, peak, first);
    CHECK(step < limit && s.out[0] == 0 && s.a.lost(), "elfogyó hang: elhalkul, és új összehangolást kér");
    s.writing = true;
    step = steepest(1, peak, first);
    CHECK(peak == 0, "utána magától nem szólal meg rossz helyről");
    s.play(s.device);
    step = steepest(0.5, peak, first);
    CHECK(step < limit && s.out[0] < -0.99f && !s.a.lost(), "az összehangolás után újra szól");

    Sim bad;
    bad.signal = [](double t) {
        const float v[] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1e30f, -1e30f, 0.1f };
        return v[static_cast<size_t>(t * kSr) % 5];
    };
    bad.play(1);
    bool fine = true;
    while (bad.device < 3) {
        bad.block();
        for (float x : bad.out) fine = fine && std::isfinite(x) && std::abs(x) < 20;
    }
    CHECK(fine, "hibás minták (nem szám, végtelen, óriási): a lánc csak véges, korlátos értéket kap");
}

static void testEnd() {
    std::printf("4. A film vége, és megtelő gyűrű\n");
    Sim s;
    s.signal = [](double) { return 0.5f; };
    s.play(1);
    size_t heard = 0;
    while (s.device < 5) { s.block(); for (size_t i = 0; i < kBlock; ++i) heard += s.out[2 * i] != 0; }
    s.writing = false;
    s.a.finish();
    CHECK(!s.a.drained(), "a libmpv kész, de még szól a gyűrűben lévő");
    for (int i = 0; i < 100; ++i) { s.block(); for (size_t k = 0; k < kBlock; ++k) heard += s.out[2 * k] != 0; }
    CHECK(s.a.drained() && !s.a.lost() && heard + 600 > s.written && heard <= s.written, "a végéig kiszólt (%zu / %.0f keret), és ez nem elakadás", heard, s.written);
    Sim mute;
    mute.a.arm();
    mute.a.finish();
    CHECK(mute.a.drained() && !mute.a.lost(), "hang nélküli film vége: nincs mire várni");
    Sim full;
    full.signal = [](double) { return 0.5f; };
    full.play(1);
    for (int i = 0; i < 10; ++i) full.put(kBurst, full.device);   // a hangeszköz áll, a libmpv tovább ír
    CHECK(full.a.lost(), "megtelt gyűrű: a többlet elvész, az írás nem vár, és új összehangolást kér");
}

// ------------------------------------------------------------------ a film vezérlése csövön menő hanggal

static void testFilm() {
    std::printf("5. Vezérlés: a hang útja minden ugrásnál álló filmmel ürül\n");
    const fs::path dir = fs::temp_directory_path() / ("aq-filmhang-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    const std::string path = u8Text(dir / "film.mkv");
    std::ofstream(u8Path(path)) << "proba";
    std::vector<std::string> events;
    bool done = false, lost = false;
    const auto note = [](const char* s) { std::lock_guard<std::mutex> l(fake::last->m); fake::last->log.push_back(s); };
    Film::Host h;
    h.emit = [&](const std::string& s) { events.push_back(s); };
    h.wake = [] {};
    h.ensureOutput = [] { return true; };
    h.setScreen = [](const std::string&) {};
    h.onOtherScreen = [] { return false; };
    h.changed = h.finished = [] {};
    h.thumbs = [](uint64_t, const std::string&) {};
    h.audioDevice = [](const std::string&) { return "auto"; };
    h.audio.hold = [&] { if (fake::last) note("hang: csend"); };
    h.audio.arm = [&] { note("hang: indul"); };
    h.audio.finish = [&] { note("hang: vége"); };
    h.audio.done = [&] { return done; };
    h.audio.lost = [&] { return lost; };
    Film film(h, {}, dir / "jel");
    film.setApi(fake::api());
    const auto J = [](const std::string& s) { json::Value v; json::parse(s, v); return v; };
    const auto run = [&] { film.drain(); film.tick(); film.drain(); };
    const auto cmd = [&](const std::string& s) { film.command(J("{\"token\":1," + s + "}")); };
    /** A log a legutóbbi törlés óta, a mérőkérdések nélkül. */
    const auto log = [&] {
        std::lock_guard<std::mutex> l(fake::last->m);
        std::string s;
        for (const auto& x : fake::last->log)
            if (x.rfind("hang", 0) == 0 || x.rfind("set pause", 0) == 0 || x.rfind("cmd", 0) == 0) s += (s.empty() ? "" : " | ") + x;
        fake::last->log.clear();
        return s;
    };
    const auto has = [&](const char* e) { for (const auto& x : events) if (x.find(std::string("\"event\":\"") + e + "\"") != std::string::npos) return true; return false; };
    const auto want = [&](const char* expect, const char* what) { const std::string got = log(); CHECK(got == expect, "%s%s%s", what, got == expect ? "" : ": ", got == expect ? "" : got.c_str()); };

    film.ensure();
    film.open(J("{\"token\":1,\"path\":" + Film::quote(path) + ",\"start\":10,\"paused\":false,\"device\":\"\",\"aid\":0,\"sid\":0,\"screen\":\"\"}"));
    log();
    run();
    want("hang: indul | set pause=no", "a hang útja előbb kész, mint ahogy a film elindul");
    cmd("\"action\":\"pause\"");
    run();
    want("set pause=yes | hang: csend", "szünet");
    cmd("\"action\":\"play\"");
    want("set pause=yes | hang: csend | cmd seek 0.000 relative+exact", "folytatás: a kiürült hang helyére a mostani helyről");
    run();
    want("hang: indul | set pause=no", "  és csak az ugrás után indul");
    events.clear();
    cmd("\"action\":\"seek\",\"position\":100");
    cmd("\"action\":\"seek\",\"position\":200");
    cmd("\"action\":\"seek\",\"position\":300");
    want("set pause=yes | hang: csend | cmd seek 100.000 absolute+exact", "három gyors tekerés: egy megy el");
    run();
    want("set pause=yes | hang: csend | cmd seek 300.000 absolute+exact | hang: indul | set pause=no", "  utána rögtön az utolsó, közben nem szólal meg");
    CHECK(events.empty() || events.back().find("\"playing\":false") == std::string::npos, "a lap közben nem lát szünetet");
    cmd("\"action\":\"pause\"");
    run();
    log();
    cmd("\"action\":\"seek\",\"position\":50");
    run();
    want("set pause=yes | hang: csend | cmd seek 50.000 absolute+exact", "tekerés szünetben: állva marad");
    cmd("\"action\":\"play\",\"position\":40");
    cmd("\"action\":\"pause\"");
    run();
    CHECK(log().find("set pause=no") == std::string::npos, "indítás, majd rögtön szünet: nem szólal meg");
    cmd("\"action\":\"play\"");
    run();
    log();
    lost = true;
    run();
    want("set pause=yes | hang: csend | cmd seek 0 relative+exact | hang: indul | set pause=no", "elfogyott hang: a mostani helyről újra összehangol");
    run();
    want("", "  de nem egymás után újra és újra");
    lost = false;
    cmd("\"action\":\"set\",\"key\":\"aid\",\"value\":1");
    run();
    want("set pause=yes | hang: csend | cmd seek 0 relative+exact | hang: indul | set pause=no", "hangsávváltás: a régi sáv maradéka nem szól");
    cmd("\"action\":\"set\",\"key\":\"chapter\",\"value\":1");
    run();
    want("set pause=yes | hang: csend | cmd seek 600.500 absolute+exact | hang: indul | set pause=no", "fejezetugrás: ugyanúgy, mint a tekerés");
    {   // álló képnél a forgatás és a levágás ugyanazt a kockát kéri újra: ez is a csövet ürítő úton megy, és állva marad
        cmd("\"action\":\"pause\"");
        run();
        log();
        cmd("\"action\":\"set\",\"key\":\"rotate\",\"value\":90");
        run();
        const std::string l = log();
        CHECK(l.rfind("set pause=yes | hang: csend | cmd seek 0 relative+exact", 0) == 0 && l.find("hang: indul") == std::string::npos && l.find("set pause=no") == std::string::npos &&
              fake::last->get("video-out-params/rotate") == "90", "forgatás álló képen: a hang útja ürül, a film állva marad");
        cmd("\"action\":\"play\"");
        run();
        CHECK(log().find("hang: indul | set pause=no") != std::string::npos, "  utána rendben indul");
        cmd("\"action\":\"set\",\"key\":\"rotate\",\"value\":0");
        run();
        want("", "  lejátszás közben nincs ugrás");
    }
    // részlet ismétlése: a libmpv sajátja nem használható, mert a cső nem ürülne
    cmd("\"action\":\"loop\",\"a\":700,\"b\":800");
    run();
    want("", "részlet ismétlése: a B előtt nincs teendő");
    fake::last->change("time-pos", "800.02");
    run();
    want("set pause=yes | hang: csend | cmd seek 700.000 absolute+exact | hang: indul | set pause=no", "  a B-nél ugrás az A-ra, a hang útja közben ürül");
    run();
    want("", "  és az A-tól megy tovább");
    CHECK(fake::last->get("ab-loop-a").empty() && fake::last->get("ab-loop-b").empty(), "  a libmpv saját ismétlése nincs bekapcsolva");
    cmd("\"action\":\"seek\",\"position\":900");
    run();
    log();
    fake::last->change("time-pos", "905");
    run();
    want("", "  a B mögé tekerve nem ismétel");
    cmd("\"action\":\"seek\",\"position\":750");
    run();
    log();
    cmd("\"action\":\"pause\"");
    run();
    log();
    cmd("\"action\":\"loop\",\"a\":600,\"b\":750");
    run();
    want("set pause=yes | hang: csend | cmd seek 600.000 absolute+exact", "  szünetben, a B-n: az A-ra ugrik, és állva marad");
    cmd("\"action\":\"play\"");
    cmd("\"action\":\"loop\",\"a\":3500,\"b\":3600");
    run();
    log();
    fake::last->change("time-pos", "3599.99");
    fake::last->change("eof-reached", "yes");
    run();
    CHECK(!has("ended") && log().find("hang: csend | cmd seek 3500.000 absolute+exact | hang: indul") != std::string::npos, "  a film végéig tartó részletnél a film nem ér véget");
    cmd("\"action\":\"loop\",\"a\":-1");
    fake::last->change("time-pos", "3599");
    run();
    want("", "  kikapcsolva nem ugrik");
    film.setChainDelay(0.5);
    run();
    CHECK(fake::last->get("audio-delay") == "-0.500" && log().find("hang: csend | cmd seek 0 relative+exact | hang: indul") != std::string::npos, "láncváltás: új összehangolás");
    fake::last->change("time-pos", "3599.9");
    fake::last->change("eof-reached", "yes");
    run();
    CHECK(film.ticking(), "amíg a lánc szól, az óra is jár");
    CHECK(!has("ended") && log().find("hang: vége") != std::string::npos, "a film végén megvárja, amíg a lánc is kiszól");
    done = true;
    run();
    CHECK(has("ended"), "  és csak utána jelzi a végét");
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4); film.ticking() && std::chrono::steady_clock::now() < end;) run();
    CHECK(!film.ticking() && film.busy(), "  és onnan az óra sem jár");
    cmd("\"action\":\"seek\",\"position\":20");
    CHECK(film.ticking(), "  tekerésre felébred");
    run();
    log();
    film.command(J("{\"token\":1,\"action\":\"stop\"}"));
    CHECK(!has("stopped"), "leállás: előbb csend");
    run();
    want("hang: csend | cmd stop | hang: csend", "  a visszajelzéskor már biztosan nem szól");
    CHECK(has("stopped"), "  és a sor megkapja a visszajelzést");
    film.open(J("{\"token\":2,\"path\":" + Film::quote(path) + ",\"start\":10,\"paused\":false,\"device\":\"\",\"aid\":0,\"sid\":0,\"screen\":\"\",\"settings\":{\"centerDb\":6}}"));
    log();
    run();
    want("set pause=yes | hang: csend | cmd seek 0 relative+exact | hang: indul | set pause=no", "megjegyzett hangszűrővel: az előre betöltött, szűretlen hang nem jut a csőbe");
    const std::string other = u8Text(dir / "kulon.flac");
    std::ofstream(u8Path(other)) << "proba";
    film.addAudioFile(other);
    run();
    {
        const std::string got = log();
        const size_t at = got.find("cmd audio-add"), quiet = got.find("hang: csend", at), go = got.find("hang: indul", quiet);
        CHECK(at != std::string::npos && quiet != std::string::npos && got.find("cmd seek 0 relative+exact", quiet) < go && go != std::string::npos, "külön hangfájl: a film hangjának maradéka nem szól, és újra összehangol");
    }
    film.shutdown();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

#ifndef _WIN32
// ------------------------------------------------------------------ cső, valódi szálak, valódi lánc

/** A Core Audio megosztott kimenet próbamása, saját hangszállal; ami kiment, megmarad. */
class Speaker : public PlayerOutput {
public:
    explicit Speaker(const ParamData& pd) : dsp(std::make_unique<ChainPlayerDsp>(pd)) {
        gate.publish(EngineFeed::Tap, 1, 0);
        shared.attach(dsp.get(), &gate);
    }
    ~Speaker() override { close(); }
    bool open(uint32_t sr, RenderFn r, std::string*) override {
        close();
        render_ = std::move(r);
        shared.open(sr, 4096);
        rate_ = sr;
        run_ = true;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    void close() override {
        run_ = false;
        if (th_.joinable()) th_.join();
        shared.close();
        render_ = nullptr;
    }
    void setActive(bool a) override { active_ = a; }
    void lock() override { m_.lock(); }
    void unlock() override { m_.unlock(); }
    void flush() override { shared.flush(); }
    uint64_t dspLatencyFrames() const override { return shared.latencyFrames(); }
    bool startDspPauseFade(uint32_t sr) override { return active_ && shared.startPauseFade(sr); }
    bool dspPauseFadeDone() const override { return !active_ || shared.pauseFadeDone(); }
    void clearDspPauseFade() override { shared.clearPauseFade(); }

    /** Az eddig kiadott hang (egy csatorna), és ürítés. */
    std::vector<float> take() { std::lock_guard<std::mutex> l(m_); return std::exchange(heard_, {}); }
    bool running() const { return run_; }
    std::function<void(float first)> onBlock;     // a hangszálon, a kiadott blokk első mintájával
    std::unique_ptr<ChainPlayerDsp> dsp;
    PlayerChainGate gate;
    SharedPlayerDsp shared;

private:
    void loop() {
        std::vector<float> b(2 * kBlock);
        auto next = std::chrono::steady_clock::now();
        while (run_) {
            next += std::chrono::nanoseconds(1000000000ll * static_cast<int64_t>(kBlock) / rate_);
            std::this_thread::sleep_until(next);
            std::lock_guard<std::mutex> l(m_);
            if (active_ && render_) {
                g_track = true;
                shared.render(b.data(), kBlock, render_);
                g_track = false;
            } else {
                shared.renderIdle(b.data(), kBlock);
            }
            for (size_t i = 0; i < kBlock; ++i) heard_.push_back(b[2 * i]);
            if (onBlock) onBlock(b[0]);
        }
    }
    std::mutex m_;
    RenderFn render_;
    std::vector<float> heard_;
    std::atomic<bool> active_{ false }, run_{ false };
    uint32_t rate_ = kSr;
    std::thread th_;
};

static ParamData longChain() {                    // hosszú, lineáris fázisú EQ: a láncban sok régi hang marad
    ParamData pd = transparentParams();
    pd.set(kFlagEq, true);
    pd.eqMode = 3;
    pd.numBands = 1;
    pd.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    pd.bands[0].freq = 1000.0f;
    pd.bands[0].gainDb = -1.0f;
    pd.bands[0].q = 1.0f;
    sanitizeParams(pd);
    return pd;
}

/** A libmpv helye: a megadott értéket írja a csőbe, várakozó írással, valós időben. */
struct Writer {
    std::atomic<float> value{ 0 };
    std::atomic<bool> run{ true }, paused{ true };
    std::atomic<int> bursts{ 0 };
    std::atomic<double> slowest{ 0 };
    std::thread th;
    explicit Writer(const std::string& path) {
        th = std::thread([this, path] {
            const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
#if defined(AQ_TEST_FIFO_NO_WAKE) && defined(F_SETPIPE_SZ)
            ::fcntl(fd, F_SETPIPE_SZ, 16384);   // macOS-en ennyi fér bele
#endif
            std::vector<float> b;
            auto next = std::chrono::steady_clock::now();
            while (run) {
                if (paused) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue; }
                const bool burst = bursts.exchange(0) > 0;
                b.assign(2 * (burst ? kBurst : kPiece), value.load());
                const auto t = std::chrono::steady_clock::now();
                if (burst) next = t + std::chrono::nanoseconds(1000000000ll * static_cast<int64_t>(kBurst) / kSr);
                const char* p = reinterpret_cast<const char*>(b.data());
                for (size_t left = b.size() * 4; left > 0;) {
                    const ssize_t n = ::write(fd, p, left);
                    if (n <= 0) break;
                    p += n;
                    left -= static_cast<size_t>(n);
                }
                slowest = std::max(slowest.load(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
                if (!burst) next += std::chrono::nanoseconds(1000000000ll * static_cast<int64_t>(kPiece) / kSr);
                while (run && !paused && std::chrono::steady_clock::now() < next) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            ::close(fd);
        });
    }
    void start(float v) { value = v; bursts = 1; paused = false; }
    ~Writer() { run = false; paused = false; th.join(); }
};

static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static float steepest(const std::vector<float>& x) {
    float s = 0;
    for (size_t i = 1; i < x.size(); ++i) s = std::max(s, std::abs(x[i] - x[i - 1]));
    return s;
}
static float peakOf(const std::vector<float>& x, size_t from = 0) {
    float p = 0;
    for (size_t i = from; i < x.size(); ++i) p = std::max(p, std::abs(x[i]));
    return p;
}

/** A film végén a kimenet lezárul, visszatekeréskor újranyílik; és ha a zene közben elveszi, a film nem szól bele. */
static void testRest() {
    std::printf("7. A film vége, és a kimenet átvétele\n");
    auto own = std::make_unique<Speaker>(longChain());
    Speaker& sp = *own;
    OutputTurns turns;
    MusicOutput music(std::move(own), turns);
    FilmOutput film(sp, turns);
    FilmAudioPipe pipe(film);
    std::string err;
    CHECK(pipe.open(kSr, err), "megnyílt %s", err.c_str());
    const std::string path = pipe.mpvOptions()[1].second;
    Writer w(path);
    pipe.arm();
    w.start(0.6f);
    sleepMs(700);
    const double chain = pipe.latencySeconds();
    w.paused = true;
    pipe.rest();
    pipe.rest();
    CHECK(!sp.running() && pipe.isOpen() && fs::exists(path), "a végén a kimenet zárva, a cső megvan");
    sp.take();
    pipe.arm();
    w.start(-0.4f);
    sleepMs(900);
    const auto again = sp.take();
    CHECK(sp.running() && peakOf(again) > 0.3f && *std::max_element(again.begin(), again.end()) < 0.05f && steepest(again) < 0.4f / 150,
          "visszatekerés: újranyílik, felúszással, a régi hang nélkül");
    CHECK(std::abs(pipe.latencySeconds() - chain) < 0.001, "a lánc késése ugyanaz (%.1f ms)", pipe.latencySeconds() * 1000);
    CHECK(music.open(kSr, [](float* o, size_t n) { std::fill(o, o + 2 * n, 0.2f); }, &err) && film.taken(), "a zene elveszi");
    sp.take();
    music.setActive(true);
    pipe.arm();
    pipe.hold();
    pipe.rest();
    pipe.arm();
    sleepMs(500);
    const auto m = sp.take();
    CHECK(sp.running() && !m.empty() && *std::min_element(m.begin(), m.end()) > -0.001f && peakOf(m, m.size() / 2) > 0.15f, "a film kései parancsai alatt is csak a zene szól");
    pipe.close();
    CHECK(sp.running(), "a film útjának lezárása a zenét nem zárja le");
    w.paused = true;
    music.close();
    CHECK(!sp.running(), "a zene vége");
}

static void testPipe() {
    std::printf("6. Cső, valódi szálak, valódi lánc\n");
    for (const bool longOne : { false, true }) {
        const char* what = longOne ? "hosszú lánc" : "átlátszó lánc";
        Speaker sp(longOne ? longChain() : transparentParams());
        // előtte zene szólt ugyanazon a láncon, teljes hangerőn
        std::string err;
        sp.open(kSr, [](float* o, size_t n) { std::fill(o, o + 2 * n, 0.9f); }, &err);
        sp.setActive(true);
        sleepMs(400);
        sp.dsp->waitWorkerIdle();
        sp.close();
        sp.take();

        FilmAudioPipe pipe(sp);
        CHECK(pipe.open(kSr, err), "%s: megnyílt %s", what, err.c_str());
        const auto opts = pipe.mpvOptions();
        const std::string path = opts[1].second;
        struct stat st{}, sd{};
        ::stat(path.c_str(), &st);
        ::stat(fs::path(path).parent_path().c_str(), &sd);
        CHECK(S_ISFIFO(st.st_mode) && (st.st_mode & 0777) == 0600 && (sd.st_mode & 0777) == 0700, "%s: a cső csak a felhasználóé", what);
        const double chain = pipe.latencySeconds() - FilmAudio::kReserveSec;
        CHECK(longOne ? chain > 0.01 : chain < 0.01, "%s: a késése az indulás előtt ismert (%.1f ms)", what, chain * 1000);
        CHECK(peakOf(sp.take()) == 0, "%s: a zene maradéka nem szólal meg a film előtt", what);
        {
            Writer w(path);
            pipe.arm();
            w.start(0.8f);
            sleepMs(1500);
            const auto on = sp.take();
            // a film 10 ms-os és a lánc saját, 5 ms-os felúszása összeszorzódik
            CHECK(peakOf(on) > 0.6f && steepest(on) < 0.8f / 120, "%s: felúszással indul (legnagyobb lépés %.4f)", what, steepest(on));
            w.paused = true;
            sleepMs(30);
            const auto t = std::chrono::steady_clock::now();
            pipe.hold();
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
            sleepMs(40);                          // az elhallgatás utáni csend is benne legyen: a levágott hang itt ugrana
            const auto off = sp.take();
            sleepMs(300);
            CHECK(took < 0.15 && steepest(off) < 0.8f / 200 && peakOf(sp.take()) == 0, "%s: szünetnél %.0f ms alatt elhallgat, és a láncból sem szól utána semmi", what, took * 1000);
            w.paused = false;                     // egy adag a rossz pillanatban: ez az új indulásba nem kerülhet bele
            sleepMs(50);
            w.paused = true;
            sleepMs(30);
            pipe.arm();
            w.start(-0.4f);
            sleepMs(900);
            const auto again = sp.take();
            const float top = again.empty() ? 1 : *std::max_element(again.begin(), again.end());
            CHECK(top < 0.05f && peakOf(again) > 0.3f && steepest(again) < 0.4f / 150, "%s: tekerés után csak az új hang szól, felúszással (régi: %.3f)", what, top);
            CHECK(w.slowest < 0.25, "%s: a libmpv írása sosem akad meg (a legnagyobb, 1,4 s-os adag %.0f ms)", what, w.slowest * 1000);
            pipe.finish();
            w.paused = true;
            CHECK(!pipe.done(), "%s: a film végén még szól a maradék", what);
            sleepMs(static_cast<int>(1000 * pipe.latencySeconds()) + 1500);
            CHECK(pipe.done() && !pipe.lost(), "%s: utána kész", what);
        }
        // régi hang még a csőben, épp az indulás pillanatában
        {
            const int fd = ::open(path.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
            const std::vector<float> old(2 * 2048, 0.9f);
            int through = 0;
            for (int i = 0; i < 200; ++i) {
                pipe.hold();
                const bool put = ::write(fd, old.data(), old.size() * 4) > 0;
                pipe.arm();
                sleepMs(2);
                through += put && pipe.takePeak() > 0;
            }
            ::close(fd);
            CHECK(through == 0, "%s: a csőben maradt régi hang nem kerül az új indulásba (200-ból %d)", what, through);
        }
        // a videófolyamat írás közben hirtelen megszűnik, egy keret közepén
        {
            sp.take();
            pipe.arm();
            const pid_t child = ::fork();
            if (child == 0) {                     // csak jelzésbiztos hívások: a szülőnek több szála van
                const int fd = ::open(path.c_str(), O_WRONLY);
                static float b[2 * 1024];
                for (float& x : b) x = 0.8f;
                for (int i = 0; i < 64; ++i) (void)!::write(fd, b, sizeof b);
                for (int i = 0; i < 25; ++i) { ::usleep(20000); (void)!::write(fd, b, sizeof b); }
                (void)!::write(fd, b, 6);         // másfél minta, és vége
                ::kill(::getpid(), SIGKILL);
            }
            int status = 0;
            ::waitpid(child, &status, 0);
            sleepMs(1800);
            const auto x = sp.take();
            CHECK(WIFSIGNALED(status) && peakOf(x) > 0.6f && peakOf(x) < 0.85f && steepest(x) < 0.8f / 120 && !x.empty() && x.back() == 0 && pipe.lost(),
                  "%s: a videófolyamat halálakor a hang elhalkul, nem pattan (legnagyobb lépés %.4f)", what, steepest(x));
            pipe.arm();
            Writer w(path);                       // az új folyamat: a fél minta nem csúsztathatja el a kereteket
            w.start(0.3f);
            sleepMs(800);
            const auto y = sp.take();
            CHECK(peakOf(y) > 0.2f && peakOf(y) < 0.32f && steepest(y) < 0.3f / 120, "%s: az új folyamat hangja ép (csúcs %.3f)", what, peakOf(y));
            pipe.hold();
        }
        // a hangeszköz nem hív vissza (beragadt Core Audio): az író akkor sem állhat meg
        {
            pipe.arm();
            sp.lock();
            Writer w(path);
            for (int i = 0; i < 5; ++i) { w.start(0.1f); sleepMs(60); }
            sp.unlock();
            CHECK(w.slowest < 0.3, "%s: álló hangeszköznél sem akad meg (%.0f ms)", what, w.slowest * 1000);
        }
        pipe.close();
        // film után zene ugyanazon a láncon
        sp.take();
        sp.open(kSr, [](float* o, size_t n) { std::fill(o, o + 2 * n, -0.5f); }, &err);
        sp.setActive(true);
        sleepMs(400);
        sp.close();
        const auto music = sp.take();
        CHECK(steepest(music) < 0.5f / 100 && !music.empty() && *std::max_element(music.begin(), music.end()) < 0.05f && peakOf(music) > 0.4f,
              "%s: film után a zene felúszással indul, a filmből semmi nem szól bele", what);
        CHECK(!fs::exists(path) && !fs::exists(fs::path(path).parent_path()), "%s: a cső és a mappája eltűnt", what);
        CHECK(g_allocs == 0, "%s: a hangszálon nincs foglalás a lánccal együtt sem (%llu)", what, static_cast<unsigned long long>(g_allocs.load()));
        g_allocs = 0;
    }
}

/** Valódi libmpv, valódi film (a hang értéke: idő / 100), rajzolás és hangeszköz nélkül. */
static int live(const char* film) {
    aq_mpv::Api api;
    std::string err;
    if (!api.load(err)) { std::printf("nincs libmpv: %s\n", err.c_str()); return 2; }
    Speaker sp(transparentParams());
    std::atomic<double> heard{ -1 }, heardAt{ 0 };
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    sp.onBlock = [&](float x) { if (x > 1e-5f) { heardAt = now(); heard = x * 100.0; } };
    FilmAudioPipe pipe(sp);
    if (!pipe.open(kSr, err)) { std::printf("cső: %s\n", err.c_str()); return 2; }
    const fs::path dir = fs::temp_directory_path() / ("aq-filmelo-" + std::to_string(::getpid()));
    fs::create_directories(dir);
    std::vector<std::string> events;
    Film::Host h;
    h.emit = [&](const std::string& s) { events.push_back(s); };
    h.wake = [] {};
    h.ensureOutput = [] { return true; };
    h.setScreen = [](const std::string&) {};
    h.onOtherScreen = [] { return false; };
    h.changed = h.finished = [] {};
    h.thumbs = [](uint64_t, const std::string&) {};
    h.audioDevice = [](const std::string&) { return "auto"; };
    h.audio = { [&] { pipe.hold(); }, [&] { pipe.arm(); }, [&] { pipe.finish(); }, [&] { return pipe.done(); }, [&] { return pipe.lost(); } };
    auto o = pipe.mpvOptions();
    o.push_back({ "vo", "null" });
    {
        Film f(h, o, dir / "jel");
        f.setApi(api);
        f.setChainDelay(pipe.latencySeconds());
        const auto J = [](const std::string& s) { json::Value v; json::parse(s, v); return v; };
        const auto run = [&](double s) { for (const double end = now() + s; now() < end;) { f.drain(); f.tick(); sleepMs(5); } };
        /** A kép és a kiadott hang eltérése (ms), 25 mérés mediánja. */
        const auto off = [&] {
            std::vector<double> d;
            for (int i = 0; i < 25; ++i) { d.push_back((f.timePos() - (heard + now() - heardAt)) * 1000); run(0.017); }
            std::sort(d.begin(), d.end());
            return d[12];
        };
        const auto near = [&](const char* what, double where) {
            const double d = off(), at = f.timePos();
            CHECK(std::abs(d) < 25 && std::abs(at - where) < 0.8, "%s: kép %.2f s, kép – hang %+.1f ms, szabályozás %+.0f ppm", what, at, d, pipe.driftPpm());
        };
        const auto cmd = [&](const std::string& s) { f.command(J("{\"token\":1," + s + "}")); };
        f.open(J("{\"token\":1,\"path\":" + Film::quote(film) + ",\"start\":2,\"paused\":false,\"device\":\"\",\"aid\":0,\"sid\":0,\"screen\":\"\"}"));
        for (int i = 0; i < 100 && !f.loaded(); ++i) run(0.05);
        CHECK(f.loaded(), "a film betöltődött");
        run(1.5);
        near("indulás után", 3.6);
        run(8);
        near("nyolc másodperc múlva", 12);
        cmd("\"action\":\"pause\"");
        run(1);
        sp.take();
        run(0.5);
        CHECK(peakOf(sp.take()) == 0, "szünetben csend");
        const double at = f.timePos();
        cmd("\"action\":\"play\"");
        run(1.5);
        near("folytatás után", at + 1.5);
        for (int to : { 30, 8, 40 }) { cmd("\"action\":\"seek\",\"position\":" + std::to_string(to)); run(0.03); }
        run(1.6);
        near("három gyors tekerés után", 41.6);
        const double t2 = f.timePos();
        f.setChainDelay(pipe.latencySeconds() + 0.3);   // mintha a lánc 300 ms-mal hosszabb lenne: a képnek ennyivel kell lemaradnia
        run(1.8);
        const double d = off();
        CHECK(std::abs(d + 300) < 25 && f.timePos() > t2, "hosszabb lánc: a kép %+.1f ms-mal igazodik", d);
        f.setChainDelay(pipe.latencySeconds());
        run(1);
        cmd("\"action\":\"seek\",\"position\":57");
        run(1);
        const auto ended = [&] { for (const auto& e : events) if (e.find("\"event\":\"ended\"") != std::string::npos) return true; return false; };
        for (int i = 0; i < 100 && !ended(); ++i) run(0.05);
        CHECK(ended() && heard > 59.7, "a vége: az utolsó kiadott hang %.2f s-nál volt", heard.load());
        cmd("\"action\":\"stop\"");
        run(0.3);
        CHECK(events.back().find("stopped") != std::string::npos, "leállt");
        f.shutdown();
    }
    pipe.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
#endif

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
#ifndef _WIN32
    if (argc == 3 && std::string(argv[1]) == "--elo") return live(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "--cso") {   // csak a valódi szálak (terheléses ismétléshez)
        testPipe();
        std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
        return g_fail ? 1 : 0;
    }
#else
    (void)argc, (void)argv;
#endif
    testClock();
    testTone();
    testLoudness();
    testEnd();
    testFilm();
#ifndef _WIN32
    testPipe();
    testRest();
#endif
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
