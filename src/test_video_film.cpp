/**
 * @file test_video_film.cpp
 * @brief A film vezérlése (video_film.cpp) és a hang láncának késése (video_link_win.hpp).
 *
 * A film: a valódi Film-osztály egy utánzott libmpv-vel (test_video_fake_mpv.hpp), a lap üzeneteivel. Azt ellenőrzi, mit
 * kap a libmpv és mit a lap; képet és hangot nem.
 * A késés: a számított érték a valódi lánc (AetherChain) saját jelentésével összevetve.
 */
#include <cstdio>
#include <fstream>
#include <functional>
#include <random>
#include <thread>

#include "aether_chain.hpp"
#include "test_video_fake_mpv.hpp"
#include "video_film.hpp"
#include "../windows/engine/video_link_win.hpp"

using namespace aq_video;
namespace fs = std::filesystem;
namespace json = ee_analyzer::json;

static int g_fail = 0;
#define CHECK(ok, ...) do { const bool r_ = (ok); std::printf("  [%s] ", r_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); \
                            std::printf("\n"); if (!r_) ++g_fail; } while (0)

static json::Value J(const std::string& s) {
    json::Value v;
    if (!json::parse(s, v)) { std::printf("  [HIBA] nem JSON: %s\n", s.c_str()); ++g_fail; }
    return v;
}
static std::string str(const json::Value& v, const char* k) { return v.get(k) ? v.get(k)->stringOr("") : ""; }
static double num(const json::Value& v, const char* k) { return v.get(k) ? v.get(k)->numberOr(-1) : -1; }

/** Az ablak helye: gyűjti az eseményeket, és a libmpv üzeneteit a saját szálán dolgozza fel. */
struct Window {
    fs::path dir;
    std::vector<std::string> events;
    std::string screen, device = "auto";
    bool outside = false, output = true;
    int finished = 0, changed = 0;
    std::vector<fs::path> shots;
    std::unique_ptr<Film> film;

    Window() {
        std::random_device rd;
        dir = fs::temp_directory_path() / ("aq-film-" + std::to_string(rd()));
        fs::create_directories(dir);
        make();
    }
    ~Window() { film.reset(); std::error_code ec; fs::remove_all(dir, ec); }
    void make() {
        Film::Host h;
        h.emit = [this](const std::string& s) { events.push_back(s); };
        h.wake = [] {};
        h.ensureOutput = [this] { return output; };
        h.setScreen = [this](const std::string& s) { screen = s; };
        h.onOtherScreen = [this] { return outside; };
        h.changed = [this] { ++changed; };
        h.finished = [this] { ++finished; };
        h.thumbs = [](uint64_t, const std::string&) {};
        h.audioDevice = [this](const std::string& d) { return d.empty() ? "auto" : "wasapi/" + d; };
        h.shotDir = [this] { return std::pair{ dir, true }; };
        h.shotSaved = [this](const fs::path& p) { shots.push_back(p); };
        film = std::make_unique<Film>(h, Film::Options{ { "ao", "wasapi" } }, dir / "video-fut");
        film->setApi(fake::api());
    }
    std::string file(const std::string& name) {
        const fs::path p = dir / u8Path(name);
        std::ofstream(p) << "proba";
        return u8Text(p);
    }
    void open(const std::string& path, int token = 1, const std::string& extra = "") {
        film->open(J("{\"token\":" + std::to_string(token) + ",\"path\":" + Film::quote(path) + ",\"start\":12.5,\"paused\":false,\"device\":\"\",\"aid\":0,\"sid\":0,\"screen\":\"\"" + extra + "}"));
    }
    void cmd(const std::string& body, int token = 1) { film->command(J("{\"token\":" + std::to_string(token) + "," + body + "}")); }
    /** Fut egy kicsit: időzítő és üzenetek. */
    void run(int ms = 0) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        do {
            film->drain();
            film->tick();
            film->drain();
            if (ms) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < end);
    }
    /** Az utolsó ilyen nevű esemény (üres: nincs). */
    json::Value lastEvent(const std::string& name) const {
        for (auto it = events.rbegin(); it != events.rend(); ++it)
            if (it->find("\"event\":\"" + name + "\"") != std::string::npos) return J(*it);
        return {};
    }
    int count(const std::string& name) const {
        int n = 0;
        for (const auto& e : events) n += e.find("\"event\":\"" + name + "\"") != std::string::npos;
        return n;
    }
};

static void testOpen() {
    std::printf("1. Megnyitás, adatok, leállítás\n");
    Window w;
    const std::string film = w.file("Próba – árvíztűrő.mkv");
    w.film->setChainDelay(0.128);
    w.open(film, 7);
    fake::Mpv& m = *fake::last;
    CHECK(m.initialized && m.options["vo"] == "libmpv" && m.options["ao"] == "wasapi" && m.options["audio-client-name"] == "Aqulify Video" &&
          m.options["hwdec"] == "auto-safe" && m.options["config"] == "no" && m.options["access-references"] == "no", "a libmpv beállításai");
    CHECK(fs::exists(w.dir / "video-fut"), "film közben megvan az összeomlás-jel");
    CHECK(m.at("set pause=yes") >= 0 && m.at("set pause=yes") < m.at("cmd loadfile"), "állva töltődik be, hang nem indul el előbb");
    CHECK(m.at("set audio-delay=-0.128") >= 0 && m.at("set audio-delay=-0.128") < m.at("cmd loadfile"), "a lánc késése már az induláskor él");
    CHECK(m.at("cmd loadfile " + film + " replace") >= 0 && m.get("start") == "12.500", "az ékezetes útvonal és a kezdőhely átmegy");
    w.run();
    const json::Value e = w.lastEvent("loaded");
    CHECK(num(e, "token") == 7 && num(e, "duration") == 3600 && num(e, "width") == 1920 && str(e, "vcodec") == "h264" && str(e, "acodec") == "ac3" &&
          num(e, "aid") == 1 && num(e, "sid") == 1, "a film adatai");
    CHECK(e.get("tracks") && e.get("tracks")->arr.size() == 4 && num(e.get("tracks")->arr[1], "channels") == 6 && e.get("chapters") &&
          str(e.get("chapters")->arr[1], "title") == "Közepe" && num(e, "bytes") == 5e9, "sávok, fejezetek, fájlméret (4 GB fölött)");
    CHECK(m.get("pause") == "no" && m.at("set pause=no") > m.at("horog kész"), "a lejátszás csak a betöltés után indul");
    CHECK(num(w.lastEvent("position"), "position") == 12.5, "a hely a kezdőpontról indul");
    w.cmd("\"action\":\"stop\"", 7);
    CHECK(w.film->token() == 0 && w.count("stopped") == 0, "a leállás visszajelzése nem előzi meg a libmpv-t");
    w.run();
    CHECK(num(w.lastEvent("stopped"), "token") == 7 && !fs::exists(w.dir / "video-fut") && w.finished == 1, "leállt, a jel törlődött");
    w.cmd("\"action\":\"stop\"", 9);
    CHECK(num(w.lastEvent("stopped"), "token") == 9, "ismeretlen tétel leállítása azonnal visszajelez");
}

static void testErrors() {
    std::printf("2. Hibás filmek\n");
    const auto error = [](const std::string& name, const char* code, const char* codec, const char* what) {
        Window w;
        w.open(w.file(name));
        w.run(name.find("csakhang") != std::string::npos ? 600 : 0);
        const json::Value e = w.lastEvent("error");
        CHECK(str(e, "code") == code && str(e, "codec") == codec && w.film->token() == 0 && w.count("loaded") == 0 && !fs::exists(w.dir / "video-fut"),
              "%s: %s", what, str(e, "code").c_str());
        CHECK(fake::last->at("set pause=no") < 0, "%s: a hang sem szólalt meg", what);
    };
    error("ismeretlen.mkv", "not_media", "", "nem médiafájl");
    error("nincsdekoder.mkv", "no_decoder", "vvc", "nincs dekóder a képhez");
    error("csakhang.mkv", "not_media", "", "nincs benne kép");
    {
        Window w;
        w.open(u8Text(w.dir / "nincs.mkv"));
        w.run();
        CHECK(str(w.lastEvent("error"), "code") == "not_found", "hiányzó fájl");
        w.open("relativ.mkv", 2);
        CHECK(str(w.lastEvent("error"), "code") == "not_found" && fake::last->count("cmd loadfile relativ") == 0, "relatív útvonal nem nyílik meg");
        w.open("file:///etc/passwd", 3);
        CHECK(fake::last->count("cmd loadfile file:") == 0 && str(w.lastEvent("error"), "code") == "not_found", "más protokoll nem nyílik meg");
        w.open("https://pelda.invalid/film.mkv", 4);
        CHECK(fake::last->count("cmd loadfile https://") == 1 && fake::last->get("access-references") == "yes" &&
              fake::last->get("demuxer-lavf-o").find("https") != std::string::npos, "hálózati cím csak hálózati protokollokkal");
        w.open(w.file("film.mkv"), 5);
        CHECK(fake::last->get("access-references") == "no" && fake::last->get("demuxer-lavf-o").empty(), "utána a helyi film semmire nem hivatkozhat");
    }
    {
        Window w;
        w.output = false;
        w.open(w.file("film.mkv"));
        CHECK(str(w.lastEvent("error"), "code") == "no_player" && fake::last->count("cmd loadfile") == 0, "kép nélkül a film el sem indul");
    }
    {
        Window w;
        w.open(w.file("ketsav.mkv"));
        w.run();
        const json::Value e = w.lastEvent("loaded");
        CHECK(num(e, "aid") == 2 && e.get("tracks")->arr[1].get("playable") && !e.get("tracks")->arr[1].get("playable")->b, "a lejátszható hangsáv szól, a másik jelölve van");
    }
}

static void testCommands() {
    std::printf("3. Parancsok, felirat, vége\n");
    Window w;
    const std::string path = w.file("film.mkv");
    w.open(path);
    w.run();
    fake::Mpv& m = *fake::last;
    w.cmd("\"action\":\"pause\"");
    w.run();
    CHECK(m.get("pause") == "yes" && w.lastEvent("position").get("playing") && !w.lastEvent("position").get("playing")->b, "szünet, és a lap is látja");
    w.cmd("\"action\":\"play\",\"position\":40.25");
    w.run();
    CHECK(m.at("cmd seek 40.250 absolute+exact") >= 0 && m.get("pause") == "no", "folytatás a motor által mondott helyről");
    w.cmd("\"action\":\"seek\",\"position\":1000");
    w.run();
    CHECK(num(w.lastEvent("position"), "position") == 1000, "tekerés");
    w.cmd("\"action\":\"seek\",\"position\":5", 99);
    CHECK(m.count("cmd seek 5.000") == 0, "más tétel parancsa hatástalan");
    m.change("sub-text", "Első \"sor\"\nmásodik");
    w.run();
    CHECK(str(w.lastEvent("subtitle"), "text") == "Első \"sor\"\nmásodik" && m.get("sub-visibility") == "no", "a sima feliratot a lap rajzolja");
    w.cmd("\"action\":\"set\",\"key\":\"sid\",\"value\":2");
    w.run();
    CHECK(num(w.lastEvent("loaded"), "sid") == 2 && m.get("sub-visibility") == "yes" && str(w.lastEvent("subtitle"), "text").empty(), "a formázottat a libmpv");
    w.cmd("\"action\":\"set\",\"key\":\"sid\",\"value\":1");
    w.run();
    w.outside = true;
    w.film->screenChanged();
    CHECK(m.get("sub-visibility") == "yes", "másik kijelzőn a sima feliratot is a libmpv rajzolja");
    w.outside = false;
    w.film->screenChanged();
    w.film->setLift(108, 1080);
    CHECK(m.get("sub-pos") == "90.000", "a felirat a gombok fölé kerül");
    w.cmd("\"action\":\"set\",\"key\":\"centerDb\",\"value\":6");
    CHECK(m.get("af").find("pan=5.1(side)") != std::string::npos && m.get("af").find("1.995*c2") != std::string::npos, "beszédkiemelés 5.1-nél");
    w.cmd("\"action\":\"set\",\"key\":\"centerDb\",\"value\":0");
    CHECK(m.get("af").empty(), "visszaállítva nincs szűrő");
    w.cmd("\"action\":\"snapshot\"");
    w.run();
    w.cmd("\"action\":\"snapshot\"");
    w.run();
    CHECK(w.shots.size() == 2 && w.shots[0] != w.shots[1] && fs::exists(w.shots[0]) && fs::exists(w.shots[1]) && w.lastEvent("snapshot").get("ok")->b,
          "két pillanatkép ugyanott: két külön fájl");
    m.change("time-pos", "3599");
    w.run(300);
    m.change("eof-reached", "yes");
    w.run();
    CHECK(w.count("ended") == 1 && w.film->token() == 1, "a film vége, az utolsó kép marad");
    w.film->abandon();
    w.run();
    CHECK(w.film->token() == 0 && w.count("stopped") == 0 && !fs::exists(w.dir / "video-fut"), "a lap eltűnésekor csendben leáll");

    w.open(path, 2);
    w.run();
    m.change("time-pos", "100");
    w.run(300);
    fs::remove(u8Path(path));
    m.change("eof-reached", "yes");
    w.run();
    CHECK(str(w.lastEvent("error"), "code") == "read" && num(w.lastEvent("error"), "position") == 100, "eltűnt fájl: olvasási hiba a helyével, nem vége");
}

static void testDelay() {
    std::printf("4. A kép a hang láncához igazodik\n");
    Window w;
    w.open(w.file("film.mkv"));
    fake::Mpv& m = *fake::last;
    CHECK(m.get("audio-delay") == "0.000", "ismeretlen késés: nincs eltolás");
    w.run();
    w.film->setChainDelay(0.02);
    CHECK(m.get("audio-delay") == "-0.020" && m.count("cmd seek") == 0, "kis változás: csak az eltolás módosul");
    w.film->setChainDelay(1.5);
    CHECK(m.get("audio-delay") == "-1.500" && m.count("cmd seek 0 relative+exact") == 1, "láncváltás film közben: a mostani helyre újra összehangol");
    w.film->setChainDelay(1.5);
    CHECK(m.count("cmd seek") == 1, "ugyanaz az érték nem csinál semmit");
    w.cmd("\"action\":\"set\",\"key\":\"audioDelayMs\",\"value\":100");
    CHECK(m.get("audio-delay") == "-1.400", "a felhasználó eltolása hozzáadódik");
    w.run();
    w.cmd("\"action\":\"pause\"");
    w.run();
    w.film->setChainDelay(0.3);
    CHECK(m.get("audio-delay") == "-0.200" && m.count("cmd seek") == 1, "szünetben nem ugrik: a folytatás úgyis tekeréssel indul");
    w.open(w.file("masik.mkv"), 2);
    CHECK(m.get("audio-delay") == "-0.300", "új film: a felhasználó eltolása nem öröklődik, a lánc késése megmarad");
    w.film->setChainDelay(-3);
    CHECK(m.get("audio-delay") == "0.000", "negatív érték nem lehet");
    w.film->setChainDelay(std::nan(""));
    CHECK(m.get("audio-delay") == "0.000", "hibás érték nem számít");
}

static void testCrash() {
    std::printf("5. Összeomlás után\n");
    Window w;
    std::ofstream(w.dir / "video-fut") << "1";
    w.make();
    CHECK(w.film->safeMode(), "a jelből tudja, hogy film közben állt le");
    w.open(w.file("film.mkv"));
    CHECK(fake::last->options["hwdec"] == "no", "gyorsítás nélkül indul");
    w.run();
    w.film->outputLost();
    w.run();
    CHECK(str(w.lastEvent("error"), "code") == "failed" && w.film->token() == 0, "megszűnt videókártya-eszköz: hiba, a film leáll");
}

/** A számított késés a valódi lánc jelentésével összevetve, ugyanolyan blokkmérettel, ahogy a Windows hívja. */
static void testChainDelay() {
    std::printf("6. A pluginban futó lánc késése\n");
    using namespace ee_analyzer;
    struct Case { const char* name; std::function<void(ParamData&)> set; bool ir; };
    const Case cases[] = {
        { "üres lánc", [](ParamData&) {}, false },
        { "EQ, FFT", [](ParamData& d) { d.flags |= kFlagEq; d.eqMode = static_cast<int32_t>(EqMode::Fft); }, false },
        { "EQ, FIR", [](ParamData& d) { d.flags |= kFlagEq; d.eqMode = static_cast<int32_t>(EqMode::Fir); }, false },
        { "Loudness, legpontosabb", [](ParamData& d) { d.flags |= kFlagLoudness; d.loudMode = 7; }, false },
        { "Mono FIR és mélyvágás FIR", [](ParamData& d) { d.flags |= kFlagMono; d.monoMode = 1; d.subsonicHz = 20; d.subsonicMode = 1; }, false },
        { "Limiter", [](ParamData& d) { d.flags |= kFlagLimiter; d.limLookaheadMs = 5; d.limOversampling = 0; }, false },
        { "konvolver", [](ParamData& d) { d.flags |= kFlagConvolver; d.convWetDb = 0; d.convDryDb = -100; }, true },
        { "minden együtt", [](ParamData& d) {
              d.flags |= kFlagEq | kFlagLoudness | kFlagLimiter | kFlagConvolver;
              d.eqMode = static_cast<int32_t>(EqMode::Fft); d.loudMode = 4; d.limLookaheadMs = 5; d.convWetDb = 0; d.convDryDb = -100;
          }, true },
    };
    for (const uint32_t rate : { 44100u, 48000u, 96000u }) {
        for (const Case& c : cases) {
            const auto chain = std::make_unique<AetherChain>();
            chain->setSampleRate(rate);
            chain->startWorker();
            double irMs = 0;
            if (c.ir) {   // lineáris fázisú szűrő: a fő csúcs 2000 mintánál
                std::vector<float> h(4096, 0.0f);
                h[2000] = 1.0f;
                chain->submitIr(IrData::fromInterleaved(h.data(), 4096, 1, rate, "proba"));
            }
            ParamData d = transparentParams();
            d.flags |= kFlagInitialized;
            c.set(d);
            sanitizeParams(d);
            chain->applyParamsRT(d);
            const size_t block = win::apoBlock(rate);
            std::vector<float> l(block), r(block);
            for (int i = 0; i < 150; ++i) {
                chain->process(l.data(), r.data(), block);
                if (i % 10 == 0) chain->waitIdle();
            }
            irMs = 1000.0 * chain->irDelaySeconds(d);
            const double real = 1000.0 * static_cast<double>(chain->dspLatencySamples(static_cast<uint32_t>(block))) / rate + irMs;
            const double mine = win::pluginChainDelayMs(d, rate, liveq::firLatencyFor(rate), c.ir, chain->irDelaySeconds(d));
            CHECK(std::abs(real - mine) < 3.0 && (c.ir ? irMs > 40 * 44100.0 / rate * 0.4 : true), "%u Hz, %s: a lánc %.2f ms, a számítás %.2f ms", rate, c.name, real, mine);
        }
    }
    ParamData d = transparentParams();
    d.flags |= kFlagEq | kFlagConvolver;
    d.eqMode = static_cast<int32_t>(EqMode::Fft);
    d.convWetDb = 0;
    const auto fir = liveq::firLatencyFor(48000);
    CHECK(win::pluginChainDelayMs(d, 768000, fir, true, 0.1) == 0.0 && win::pluginChainDelayMs(d, 0, fir, true, 0.1) == 0.0, "384 kHz fölött és ismeretlen rátán: 0");
    CHECK(win::pluginChainDelayMs(d, 48000, fir, false, 0.1) < win::pluginChainDelayMs(d, 48000, fir, true, 0.1) - 99, "impulzusválasz nélkül a konvolver nem számít");

    win::BridgeDelay b;
    for (int i = 0; i < 7; ++i) b.sample(100, 0);
    CHECK(!b.known(), "a híd késése néhány leolvasásból még nem ismert");
    for (int i = 0; i < 200; ++i) b.sample(i % 2 ? 60 : 140, 0);   // a blokkos töltés fűrészfoga
    CHECK(b.known() && std::abs(b.ms(20, 10) - 130) < 2, "a híd: a fűrészfog közepe, a lánc és a kimenet együtt (%.1f ms)", b.ms(20, 10));
}

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
    testOpen();
    testErrors();
    testCommands();
    testDelay();
    testCrash();
    testChainDelay();
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
