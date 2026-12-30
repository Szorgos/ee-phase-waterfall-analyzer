/**
 * @file test_video_film.cpp
 * @brief A film vezérlése (video_film.cpp).
 *
 * A film: a valódi Film-osztály egy utánzott libmpv-vel (test_video_fake_mpv.hpp), a lap üzeneteivel. Azt ellenőrzi, mit
 * kap a libmpv és mit a lap; képet és hangot nem.
 */
#include <cstdio>
#include <fstream>
#include <functional>
#include <random>
#include <thread>

#include "test_video_fake_mpv.hpp"
#include "video_film.hpp"
#include "video_gpu_pick.hpp"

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
    bool alive = false;                  // él-e a rajzoló eszköz
    double gpuLimit = 1e12;              // ennyi képpontot bír másodpercenként a videókártya dekódere
    std::vector<std::string> picks;      // milyen filmhez kért videókártyát
    int finished = 0, changed = 0, awake = 0;
    std::vector<std::string> logged, drawn;   // drawn: a két lap és a vonal, a színekkel, ahogy készültek
    bool canCrop = true, canGrab = true, canPick = true, grabOk = true, realFonts = false, canMini = true;
    aq_video::Mini opens = aq_video::Mini::OnTop;   // így nyílik a kisablak
    std::vector<bool> miniAsked;
    std::vector<uint64_t> cropAsked;
    std::vector<fs::path> shots;
    std::unique_ptr<Film> film;

    Window() {
        std::random_device rd;
        dir = fs::temp_directory_path() / ("aq-film-" + std::to_string(rd()));
        fs::create_directories(dir);
        make();
    }
    ~Window() { film.reset(); std::error_code ec; fs::remove_all(dir, ec); }
    bool cable = false, knowsCable = true;   // az alapértelmezett kimenet a híd kábele-e, és meg tudja-e ezt mondani az ablak
    void make() {
        Film::Host h;
        h.emit = [this](const std::string& s) { events.push_back(s); };
        h.wake = [] {};
        h.awake = [this] { ++awake; };
        h.ensureOutput = [this] { return alive = output; };
        h.outputAlive = [this] { return alive; };
        h.pickOutput = [this](const std::string& c, int x, int y) { picks.push_back(c + " " + std::to_string(x) + "x" + std::to_string(y)); return output; };
        h.gpu = [] { return std::string("Kártya"); };
        h.tooMuchForGpu = [this](double load) { return load > gpuLimit; };
        h.setScreen = [this](const std::string& s) { screen = s; };
        h.onOtherScreen = [this] { return outside; };
        h.changed = [this] { ++changed; };
        h.finished = [this] { ++finished; };
        h.thumbs = [](uint64_t, const std::string&) {};
        h.audioDevice = [this](const std::string& d) { return d.empty() ? "auto" : "wasapi/" + d; };
        if (knowsCable) h.defaultIsCable = [this] { return cable; };
        h.shotDir = [this] { return std::pair{ dir, true }; };
        h.shotSaved = [this](const fs::path& p) { shots.push_back(p); };
        h.audioFiles = canPick;
        if (realFonts) h.font = [](const std::string& g) { return g == "serif" ? "" : "Valódi " + g; };
        h.log = [this](const std::string& s) { logged.push_back(s); };
        if (canCrop) h.findCrop = [this](uint64_t t) { cropAsked.push_back(t); };
        if (canMini) h.setMini = [this](bool on) { miniAsked.push_back(on); outside = on && opens != aq_video::Mini::Off; return on ? opens : aq_video::Mini::Off; };
        if (canGrab) {
            h.grab = [this](int page) { drawn.push_back("lap" + std::to_string(page) + " fény=" + fake::last->get("brightness") + " gamma=" + fake::last->get("gamma")); return grabOk; };
            h.split = [this](double x) { drawn.push_back(x < 0 ? "film" : "vonal " + Film::num(x)); };
        }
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
    /** Addig fut, amíg a film ezt a helyet jelenti (a hely 250 ms-onként frissül; terhelt gépen később), legfeljebb 5 mp-ig. */
    void runToPosition(double pos) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        const auto seen = [&] {
            const json::Value v = lastEvent("position");
            const json::Value* at = v.get("position");
            return at && std::abs(at->numberOr(-1) - pos) < 0.5;
        };
        do run(10); while (!seen() && std::chrono::steady_clock::now() < end);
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
          m.options["hwdec"] == "auto-safe" && m.options["framedrop"] == "decoder+vo" && m.options["config"] == "no" && m.options["access-references"] == "no", "a libmpv beállításai");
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
    m.slowSeek = true;
    const size_t from = w.events.size();
    w.cmd("\"action\":\"seek\",\"position\":1015");
    w.run(600);
    bool old = false;
    for (size_t i = from; i < w.events.size(); ++i) old |= w.events[i].find("\"event\":\"position\"") != std::string::npos && num(J(w.events[i]), "position") != 1015;
    CHECK(!old && w.lastEvent("position").get("seeking"), "amíg a tekerés úton van, a kért hely megy ki, jelzéssel");
    m.slowSeek = false;
    w.cmd("\"action\":\"seek\",\"position\":1000");
    w.run(300);
    CHECK(num(w.lastEvent("position"), "position") == 1000, "megérkezés után megint a libmpv helye");
    CHECK(!w.lastEvent("position").get("seeking"), "és a tekerés jelzése eltűnik");
    Film::slowSeekMs = 30;
    const auto slow = [&](const std::string& to) {   // a tekerés 60 ms-ig tart
        m.slowSeek = true;
        w.cmd("\"action\":\"seek\",\"position\":" + to);
        w.run(60);
        { std::lock_guard<std::mutex> l(m.m); m.simple(aq_mpv::kPlaybackRestart); }
        w.run();
        m.slowSeek = false;
    };
    slow("1100");
    w.cmd("\"action\":\"seek\",\"position\":1110");
    w.run();
    CHECK(m.at("cmd seek 1110.000 absolute+exact") >= 0, "egyetlen lassú tekerés után a következő is pontos");
    slow("1120");
    slow("1130");
    w.cmd("\"action\":\"seek\",\"position\":1000");
    w.run(300);
    CHECK(m.at("cmd seek 1130.000 absolute+exact") >= 0 && m.at("cmd seek 1000.000 absolute+keyframes") >= 0, "két lassú után a kulcskockáig ugrik");
    Film::slowSeekMs = 3000;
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
    w.runToPosition(3599);
    m.change("eof-reached", "yes");
    w.run();
    CHECK(w.count("ended") == 1 && w.film->token() == 1, "a film vége, az utolsó kép marad");
    w.film->abandon();
    w.run();
    CHECK(w.film->token() == 0 && w.count("stopped") == 0 && !fs::exists(w.dir / "video-fut"), "a lap eltűnésekor csendben leáll");

    w.open(path, 2);
    w.run();
    m.change("time-pos", "100");
    w.runToPosition(100);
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

static void testGpu() {
    std::printf("6. Videókártya: melyik dekódol, és mi történik, ha megszűnik\n");
    // d: kijelző, t: takarékos, x: már kiesett, h: hardveresen dekódolja a filmet
    struct Case { const char* what; std::vector<const char*> cards; bool battery; size_t want; bool hardware; };
    const Case cases[] = {
        { "egy kártya, tudja", { "dth" }, false, 0, true },
        { "egy kártya, nem tudja: a processzor", { "dt" }, false, 0, false },
        { "mindkettő tudja, hálózatról: a kijelzőé", { "th", "dh" }, false, 1, true },
        { "mindkettő tudja, akkumulátorról: a takarékos", { "dh", "th" }, true, 1, true },
        { "AV1 csak a beépítetten", { "d", "th" }, false, 1, true },
        { "akkumulátorról, csak a nagy kártya tudja", { "dt", "h" }, true, 1, true },
        { "egyik sem tudja: a kijelzőé, a processzorral", { "t", "d" }, true, 1, false },
        { "a kijelzőé kiesett, a másik tudja", { "dhx", "th" }, false, 1, true },
        { "a kijelzőé kiesett, a másik nem tudja: ott, a processzorral", { "dhx", "t" }, false, 1, false },
        { "az egyetlen kiesett: újra megpróbálja", { "dhx" }, false, 0, true },
        { "nincs kártya", {}, false, 0, false },
    };
    for (const Case& c : cases) {
        std::vector<GpuCard> v;
        const auto has = [&](size_t i, char k) { return std::string(c.cards[i]).find(k) != std::string::npos; };
        for (size_t i = 0; i < c.cards.size(); ++i) v.push_back({ has(i, 'd'), has(i, 't'), has(i, 'x') });
        const GpuPick p = pickGpu(v, c.battery, [&](size_t i) { return has(i, 'h'); });
        CHECK(p.card == c.want && p.hardware == c.hardware, "%s", c.what);
    }
    int asked = 0;
    pickGpu({ { true, true, false }, { false, false, false } }, false, [&](size_t) { ++asked; return true; });
    CHECK(asked == 1, "ha a kijelzőé tudja, a másikat meg sem kérdezi");

    Window w;
    w.open(w.file("film.mkv"), 5);
    w.run();
    fake::Mpv& m = *fake::last;
    CHECK(w.picks.size() == 1 && w.picks[0].find(" 3840x2160") != std::string::npos, "a kártyát a film kodekjéhez és méretéhez kéri (%s)", w.picks.empty() ? "" : w.picks[0].c_str());
    { std::lock_guard<std::mutex> l(m.m); m.put("hwdec-current", "d3d11va"); }
    w.run();
    CHECK(str(w.lastEvent("loaded"), "gpu") == "Kártya", "a lap megkapja a dekódoló kártya nevét");
    { std::lock_guard<std::mutex> l(m.m); m.put("hwdec-current", "no"); }
    w.run();
    CHECK(!w.lastEvent("loaded").get("gpu"), "processzoros dekódolásnál nincs kártyanév");
    w.cmd("\"action\":\"seek\",\"position\":33", 5);
    w.cmd("\"action\":\"pause\"", 5);
    w.run();
    const int errors = w.count("error");
    CHECK(w.film->reopen(), "megszűnt eszköz: a film újranyílik");
    w.run(50);
    CHECK(w.film->token() == 5 && w.film->loaded() && m.props["pause"] == "yes" && Film::dbl(m.props["start"]) == 33 && w.count("error") == errors && w.picks.size() == 2,
          "ugyanonnan, szünetelve, hiba nélkül, és a kártyát újra választja");
    CHECK(w.film->reopen() && !w.film->reopen(), "harmadszorra már nem próbálja");
}

/** A rajzoló eszköz film közben megszűnik: a libmpv a filmet hibával zárja le, és ennek jelzése az újranyitás előtt és után is jöhet. */
static void testOutputLost() {
    std::printf("6b. Film közben megszűnő videókártya\n");
    Window w;
    const auto start = [&](int token, const char* name = "film.mkv") {
        w.events.clear();
        w.open(w.file(name), token);
        w.run();
        w.cmd("\"action\":\"seek\",\"position\":33", token);
        w.run();
    };
    const auto going = [&](int token) {
        return w.film->token() == static_cast<uint64_t>(token) && w.film->loaded() && w.count("error") == 0 && Film::dbl(fake::last->get("start")) == 33 && fake::last->get("pause") == "no";
    };
    const auto lose = [&] { w.alive = false; fake::last->outputGone(); };

    start(1);
    fake::Mpv& m = *fake::last;
    lose();
    w.run(50);
    CHECK(going(1) && m.count("cmd loadfile") == 2, "a film vége ér ide előbb: újranyílik, ugyanonnan megy tovább");
    lose();
    CHECK(w.film->reopen(), "az ablak veszi észre előbb");
    w.run(50);
    CHECK(going(1) && m.count("cmd loadfile") == 3, "a régi film késve érkező vége nem az újranyitotté");
    lose();
    w.run();
    CHECK(w.film->token() == 0 && str(w.lastEvent("error"), "code") == "failed" && m.count("cmd loadfile") == 3, "harmadszorra hibával leáll");

    start(2);
    lose();
    w.output = false;
    w.run();
    CHECK(w.film->token() == 0 && str(w.lastEvent("error"), "code") == "failed" && w.count("error") == 1, "nincs új eszköz: egyetlen hibajelzés");
    w.output = true;

    start(3, "elmozditott.mkv");
    lose();
    fs::remove(w.dir / "elmozditott.mkv");
    CHECK(w.film->reopen(), "újranyitás, de a fájl már nincs meg");
    w.run();
    CHECK(w.film->token() == 0 && str(w.lastEvent("error"), "code") == "not_found" && w.count("error") == 1, "az újranyitott film saját hibája nem vész el");

    start(4);
    fake::last->outputGone();   // az eszköz él: ez tényleg a film hibája
    w.run();
    CHECK(w.film->token() == 0 && str(w.lastEvent("error"), "code") == "failed", "élő eszköznél a hiba a filmé");

    start(5);
    fake::last->outputGone();
    w.events.clear();
    w.open(w.file("masik.mkv"), 6);
    w.run();
    CHECK(w.film->token() == 6 && w.film->loaded() && w.count("error") == 0, "az előző film késve érkező hibája az új filmet nem állítja le");

    // egy tekerés visszajelzése is késhet: az új film adatai (sávok, kép) ekkor még nem ismertek
    { std::lock_guard<std::mutex> l(m.m); m.simple(aq_mpv::kPlaybackRestart); }
    w.events.clear();
    w.open(w.file("harmadik.mkv"), 7);
    w.run();
    CHECK(w.film->token() == 7 && w.film->loaded() && w.count("error") == 0 && w.count("loaded") == 1, "az előző film késve érkező indulása nem az új filmé");
}

static std::string readFile(const std::string& p) {
    std::ifstream f(u8Path(p), std::ios::binary);
    return { std::istreambuf_iterator<char>(f), {} };
}

static void testPicture() {
    std::printf("7. Tükrözés, régi videókártya, késve rajzoló ablak\n");
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    CHECK(m.get("glsl-shaders").empty(), "alapból nincs szűrő a képen");
    w.cmd("\"action\":\"set\",\"key\":\"mirror\",\"value\":true");
    const std::string shader = m.get("glsl-shaders");
    CHECK(shader == u8Text(w.dir / "aqulify-tukor.glsl") && readFile(shader).find("//!HOOK OUTPUT") == 0 && m.get("vf").empty(),
          "a tükrözés a videókártyán készül: videókártyás dekódolásnál is hat");
    w.cmd("\"action\":\"set\",\"key\":\"mirror\",\"value\":true");
    CHECK(m.get("glsl-shaders") == shader, "kétszer bekapcsolva is egyszer tükröz");
    w.cmd("\"action\":\"set\",\"key\":\"mirror\",\"value\":false");
    CHECK(m.get("glsl-shaders").empty(), "kikapcsolva megszűnik");
    w.cmd("\"action\":\"set\",\"key\":\"mirror\",\"value\":true");
    w.open(w.file("masik.mkv"), 2);
    CHECK(m.get("glsl-shaders").empty(), "a következő film nem örökli");

    {   // a szűrő fájlja nem írható: ugyanazon a néven mappa van
        fs::remove(u8Path(shader));
        fs::create_directories(u8Path(shader));
        w.cmd("\"action\":\"set\",\"key\":\"mirror\",\"value\":true", 2);
        CHECK(m.get("glsl-shaders").empty() && m.get("vf") == "hflip" && w.logged.size() == 1 && w.logged[0].find(u8Text(w.dir)) == std::string::npos,
              "ha a szűrő nem írható ki: a libmpv saját tükrözése, naplóbejegyzéssel, útvonal nélkül");
        w.cmd("\"action\":\"set\",\"key\":\"mirror\",\"value\":false", 2);
        CHECK(m.get("vf").empty(), "az is kikapcsolható");
        fs::remove(u8Path(shader));
    }

    // a libmpv a set-et azonnal, a parancsot sorban hajtja végre: ha a kettő keveredne, a „be, majd ki” megfordulhatna
    CHECK(m.count("set glsl-shaders") == 0 && m.count("set vf") == 0 && m.count("cmd change-list glsl-shaders clr") >= 5, "a tükör be- és kikapcsolása, a film nyitásakor is, egy sorban megy");

    CHECK(!m.props.count("hwdec"), "amíg a kártya bírja, a dekódolás módjához nem nyúl");
    w.gpuLimit = 1e8;
    w.open(w.file("nagy.mkv"), 3);
    w.run();
    CHECK(m.get("hwdec") == "no" && m.at("set hwdec=no") < m.at("set pause=no", m.at("cmd loadfile " + u8Text(w.dir / "nagy.mkv"))), "a kártyának túl nagy film: a processzor, még az indulás előtt");
    w.gpuLimit = 1e12;
    w.open(w.file("kicsi.mkv"), 4);
    w.run();
    CHECK(m.get("hwdec") == "auto-safe", "a következőnél, amit bír, ismét a kártya");
    Window safe;
    std::ofstream(safe.dir / "video-fut") << "1";
    safe.make();
    safe.gpuLimit = 1e8;
    safe.open(safe.file("nagy.mkv"));
    safe.run();
    safe.gpuLimit = 1e12;
    safe.open(safe.file("kicsi.mkv"), 2);
    safe.run();
    CHECK(fake::last->get("hwdec") == "no", "összeomlás után akkor is gyorsítás nélkül");

    w.film->setDrawDelay(0.03);
    CHECK(m.get("audio-delay") == "0.030" && m.at("cmd set audio-delay 0.030") >= 0, "késve rajzoló ablak: a hang is később jön, a libmpv-re nem várva");
    w.cmd("\"action\":\"set\",\"key\":\"audioDelayMs\",\"value\":100", 4);
    w.film->setChainDelay(0.05);
    CHECK(m.get("audio-delay") == "0.080", "a felhasználó eltolása, a rajzolásé és a láncé összeadódik");
    w.open(w.file("film.mkv"), 5);
    CHECK(m.get("audio-delay") == "-0.020", "új filmnél a felhasználóé nem marad, a másik kettő igen");
}

static void testRemembered() {
    std::printf("8. A film megjegyzett beállításai\n");
    Window w;
    const std::string shader = u8Text(w.dir / "aqulify-tukor.glsl");
    const auto open = [&](int token, int aid, int sid, const char* settings) {
        w.film->open(J("{\"token\":" + std::to_string(token) + ",\"path\":" + Film::quote(w.file("film.mkv")) + ",\"start\":0,\"device\":\"\",\"aid\":" + std::to_string(aid) +
                       ",\"sid\":" + std::to_string(sid) + ",\"screen\":\"\",\"settings\":" + settings + "}"));
        w.run();
    };
    open(1, 1, 2, "{\"aid\":1,\"sid\":2,\"aspect\":\"fill\",\"rotate\":90,\"mirror\":true,\"audioDelayMs\":-250,\"subDelayMs\":1500,\"centerDb\":6.000}");
    fake::Mpv& m = *fake::last;
    const int load = m.at("cmd loadfile");
    CHECK(m.get("panscan") == "1" && m.get("video-rotate") == "90" && m.get("glsl-shaders") == shader && m.at("cmd change-list") < load && m.at("set video-rotate=90") < load,
          "arány, forgatás, tükrözés: már az első kocka előtt");
    CHECK(m.get("audio-delay") == "-0.250" && m.get("sub-delay") == "1.500" && m.get("af").find("1.995*c2") != std::string::npos, "igazítások és a beszéd szintje");
    CHECK(m.at("cmd seek 0 relative+exact") > m.at("set af=lavfi", load) && m.at("set pause=no") > m.at("cmd seek 0 relative+exact") && m.count("set pause=no") == 1, "a beszéd szintje már az első hangtól él");
    CHECK(w.lastEvent("position").get("playing")->b, "és a lap szerint is megy");
    CHECK(num(w.lastEvent("loaded"), "sid") == 2 && num(w.lastEvent("loaded"), "aid") == 1, "a legutóbbi hangsáv és felirat");
    open(2, 9, 9, "{\"aid\":9,\"sid\":9}");
    CHECK(num(w.lastEvent("loaded"), "aid") == 1 && num(w.lastEvent("loaded"), "sid") == 1, "már nem létező sáv: a libmpv választ, a film nem marad néma");
    CHECK(m.get("panscan") == "0" && m.get("video-rotate") == "0" && m.get("glsl-shaders").empty() && m.get("audio-delay") == "0.000", "az előző filmé nem öröklődik");
    {   // a felhasználó azóta mást választott, és a rajzoló eszköz megszűnt
        w.cmd("\"action\":\"set\",\"key\":\"aid\",\"value\":-1", 2);
        w.cmd("\"action\":\"set\",\"key\":\"sid\",\"value\":2", 2);
        w.run();
        CHECK(w.film->reopen(), "újranyitás ugyanott");
        w.run(50);
        CHECK(m.get("aid") == "no" && m.get("sid") == "2", "a felhasználó választása marad, nem a megnyitáskori");
    }
    open(3, 0, -1, "{\"sid\":-1}");
    CHECK(num(w.lastEvent("loaded"), "sid") == 0 && num(w.lastEvent("loaded"), "aid") == 1, "kikapcsolt felirat kikapcsolva marad");
}

/** Sorozat: a másik részen választott nyelv sávja, akkor is, ha a sorszáma más. */
static void testLike() {
    std::printf("8b. A sorozat nyelve\n");
    Window w;
    std::ofstream(w.dir / "nyelvek.mkv") << "x";
    int token = 0;
    const auto open = [&](int aid, int sid, const std::string& like) {
        w.film->open(J("{\"token\":" + std::to_string(++token) + ",\"path\":" + Film::quote(w.file("nyelvek.mkv")) + ",\"start\":0,\"device\":\"\",\"aid\":" + std::to_string(aid) +
                       ",\"sid\":" + std::to_string(sid) + ",\"screen\":\"\"" + like + "}"));
        w.run();
        return std::pair{ static_cast<int>(num(w.lastEvent("loaded"), "aid")), static_cast<int>(num(w.lastEvent("loaded"), "sid")) };
    };
    using P = std::pair<int, int>;
    const std::string hu = ",\"likeAudio\":{\"lang\":\"hu\",\"title\":\"\"},\"likeSub\":{\"lang\":\"hun\",\"title\":\"Teljes\"}";
    CHECK(open(0, 0, "") == P(1, 1), "alapból a libmpv választ");
    CHECK(open(0, 0, hu) == P(2, 2), "magyar hang és felirat (hu és hun ugyanaz)");
    fake::Mpv& m = *fake::last;
    const int second = m.at("cmd loadfile", m.at("cmd loadfile") + 1), chosen = m.at("set aid=2", second);
    CHECK(second > 0 && chosen > second && chosen < m.at("set pause=no", second), "a hangsáv már az első hang előtt");
    CHECK(open(0, 0, ",\"likeAudio\":{\"lang\":\"hun\",\"title\":\"Narrátor\"}") == P(3, 1), "két magyar közül az azonos nevű");
    CHECK(open(0, 0, ",\"likeAudio\":{\"lang\":\"\",\"title\":\"Narrátor\"}") == P(3, 1), "nyelv nélkül a neve dönt");
    CHECK(open(0, 0, ",\"likeAudio\":{\"lang\":\"deu\",\"title\":\"\"},\"likeSub\":{\"lang\":\"deu\",\"title\":\"\"}") == P(1, 1), "ilyen nyelv nincs: a libmpv választ");
    CHECK(open(0, 0, "") == P(1, 1), "a következő filmre nem marad ott");
    open(0, 0, hu);
    w.cmd("\"action\":\"set\",\"key\":\"aid\",\"value\":1", token);
    w.cmd("\"action\":\"set\",\"key\":\"sid\",\"value\":1", token);
    w.run();
    w.film->reopen();
    w.run(50);
    CHECK(m.get("aid") == "1" && m.get("sid") == "1", "újranyitásnál a felhasználó azóta tett választása marad");
}

static void testColors() {
    std::printf("9. Színek, csíkok, forgatás álló képen\n");
    Window w;
    CHECK(w.film->featuresJson() == "[\"remember\",\"channels\",\"loop\",\"substyle\",\"sub2\",\"substext\",\"picture\",\"crop\",\"compare\",\"audiofile\",\"mini\"]", "a képességek");
    { Window o; o.canCrop = o.canGrab = o.canPick = o.canMini = false; o.make(); CHECK(o.film->featuresJson() == "[\"remember\",\"channels\",\"loop\",\"substyle\",\"sub2\",\"substext\",\"picture\"]", "ami az ablakból hiányzik, az a listából is"); }
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    const auto set = [&](const std::string& k, const std::string& v, int token = 1) { w.cmd("\"action\":\"set\",\"key\":\"" + k + "\",\"value\":" + v, token); };
    set("brightness", "-12"); set("contrast", "20"); set("saturation", "50"); set("gamma", "2");
    CHECK(m.get("brightness") == "-12" && m.get("contrast") == "20" && m.get("saturation") == "50" && m.get("gamma") == "33.333", "a négy szín, a gamma a libmpv skáláján (%s)", m.get("gamma").c_str());
    set("gamma", "0.5");
    CHECK(m.get("gamma") == "-33.333", "a fele ugyanannyi lefelé");
    CHECK(w.cropAsked.empty(), "kérés nélkül nem keres csíkot");
    set("crop", "\"auto\"");
    CHECK(w.cropAsked == std::vector<uint64_t>{ 1 } && m.get("video-crop").empty(), "a keresés elindul, a kép addig marad");
    w.film->cropFound(9, { 0, 100, 1920, 880 });
    CHECK(m.get("video-crop").empty() && !w.count("crop"), "másik film eredménye nem számít");
    w.film->cropFound(1, { 0, 140, 1920, 800 });
    CHECK(m.get("video-crop") == "1920x800+0+140" && num(w.lastEvent("crop"), "y") == 140 && num(w.lastEvent("crop"), "h") == 800, "levágva, és a lap is megtudja");
    m.geometry(false);   // a következő kocka már levágva
    CHECK(m.count("cmd seek") == 0, "lejátszás közben nem ugrik");
    w.cmd("\"action\":\"pause\"");
    w.run();
    m.staleFrames = 2;   // a libmpv előbb a már kész, régi kockát adja vissza
    set("crop", "\"off\"");
    w.run();
    CHECK(m.get("video-crop").empty() && m.count("cmd seek 0 relative+exact") == 4 && m.get("pause") == "yes", "álló képnél addig kéri újra a kockát, amíg a változás látszik (%d)", m.count("cmd seek"));
    set("crop", "\"auto\"");
    w.run();
    CHECK(m.get("video-crop") == "1920x800+0+140" && w.cropAsked.size() == 1, "visszakapcsolva nem keres újra");
    const int before = m.count("cmd seek");
    m.staleFrames = 1;
    set("rotate", "90");
    w.run();
    CHECK(m.get("video-rotate") == "90" && m.count("cmd seek") == before + 3 && m.get("video-out-params/rotate") == "90", "a forgatás is látszik álló képen");
    m.staleFrames = 1000;
    set("rotate", "180");
    w.run();
    CHECK(m.count("cmd seek") - before <= 10, "de nem kéri a végtelenségig (%d)", m.count("cmd seek") - before);
    m.staleFrames = 0;
    w.open(w.file("masik.mkv"), 2);
    w.run();
    CHECK(m.get("brightness") == "0" && m.get("gamma") == "0.000" && m.get("video-crop").empty() && m.get("video-rotate") == "0" && w.cropAsked.size() == 1, "a következő film semmit nem örököl");
    set("crop", "\"auto\"", 2);
    w.film->cropFound(2, {});
    CHECK(m.get("video-crop").empty() && num(w.lastEvent("crop"), "w") == 0, "nincs mit levágni: a kép marad, a lap megtudja");
    w.film->open(J("{\"token\":3,\"path\":" + Film::quote(w.file("film.mkv")) + ",\"start\":0,\"settings\":{\"crop\":\"auto\",\"brightness\":7}}"));
    CHECK(w.cropAsked.size() == 2, "megjegyzett csíklevágás: betöltés közben még nem keres");
    w.run();
    CHECK(w.cropAsked.size() == 3 && w.cropAsked.back() == 3 && m.get("brightness") == "7", "csak ha a film már megy");
}

static void testCompare() {
    std::printf("10. Előtte / Utána\n");
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    const auto set = [&](const std::string& k, const std::string& v) { w.cmd("\"action\":\"set\",\"key\":\"" + k + "\",\"value\":" + v); };
    const auto on = [&] { return w.lastEvent("compare").get("on") && w.lastEvent("compare").get("on")->b; };
    set("brightness", "10"); set("gamma", "2");
    w.film->compare(true, 0.5);
    CHECK(w.count("compare") == 1 && !on() && w.drawn.empty(), "mozgó filmnél nem indul, és ezt meg is mondja");
    w.cmd("\"action\":\"pause\"");
    w.run();
    w.film->compare(true, 0.5);
    CHECK(on() && w.drawn == (std::vector<std::string>{ "lap0 fény=0 gamma=0.000", "lap1 fény=10 gamma=33.333", "vonal 0.500" }), "az első lap a film eredeti színeivel, a második a beállítottal");
    CHECK(fake::last->get("brightness") == "10" && fake::last->get("gamma") == "33.333", "utána a beállított színek maradnak");
    w.drawn.clear();
    w.film->compare(true, 0.25);
    w.film->compare(true, 7);
    CHECK(w.drawn == (std::vector<std::string>{ "vonal 0.250", "vonal 1.000" }) && w.count("compare") == 2, "a vonal mozgatásához nem kell új kép, és nem mehet ki a képből");
    w.drawn.clear();
    for (int i = 0; i < 5; ++i) set("brightness", std::to_string(i));
    CHECK(w.drawn.empty(), "a gyors csúszkamozgást összevárja");
    w.run(60);
    CHECK(w.drawn == (std::vector<std::string>{ "lap1 fény=4 gamma=33.333", "vonal 1.000" }), "csak az Utána kép készül újra");
    w.drawn.clear();
    w.film->pictureMoved();
    w.run(300);
    CHECK(w.drawn.size() == 3 && w.drawn[0].rfind("lap0 fény=0", 0) == 0, "átméretezve mindkettő");
    w.cmd("\"action\":\"seek\",\"position\":77");
    w.drawn.clear();
    w.run(300);
    CHECK(w.drawn.size() == 3 && on(), "tekerés után az új kockával");
    w.drawn.clear();
    w.cmd("\"action\":\"play\"");
    w.run();
    CHECK(!on() && w.drawn == std::vector<std::string>{ "film" }, "az indítás bezárja");
    w.run(300);
    CHECK(w.drawn.size() == 1, "és utána nem készül több lap");
    w.cmd("\"action\":\"pause\"");
    w.run();
    w.grabOk = false;
    w.film->compare(true, 0.5);
    CHECK(!on() && fake::last->get("brightness") == "4", "ha a lap nem rajzolható meg, a vonal nem jelenik meg, a színek maradnak");
    w.grabOk = true;
    w.film->compare(true, 0.5);
    w.cmd("\"action\":\"step\",\"value\":1");
    CHECK(!on(), "a léptetés is bezárja");
    w.film->compare(true, 0.5);
    w.drawn.clear();
    w.cmd("\"action\":\"stop\"");
    w.run();
    CHECK(!on() && w.drawn == std::vector<std::string>{ "film" }, "a film bezárása is");
    w.film->compare(true, 0.5);
    CHECK(w.drawn.size() == 1, "film nélkül nem csinál semmit");
}

static void testMini() {
    std::printf("13. Kisablak\n");
    using aq_video::Mini;
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    const auto on = [&] { return w.lastEvent("mini").get("on") && w.lastEvent("mini").get("on")->b; };
    const auto top = [&] { return w.lastEvent("mini").get("top") && w.lastEvent("mini").get("top")->b; };
    CHECK(w.count("mini") == 0 && w.film->miniNow() == Mini::Off, "alapból nincs");
    const int seeks = m.count("cmd seek"), pauses = m.count("set pause=yes"), vids = m.count("set vid");
    w.cmd("\"action\":\"set\",\"key\":\"mini\",\"value\":true");
    w.run();
    CHECK(on() && top() && w.miniAsked == std::vector<bool>{ true } && m.get("sub-visibility") != "no", "megnyílik, és a feliratot innentől a libmpv rajzolja");
    CHECK(m.count("cmd seek") == seeks && m.count("set pause=yes") == pauses && m.count("set vid") == vids, "közben a film nem áll meg, nem ugrik");
    w.cmd("\"action\":\"pause\"");
    w.run();
    w.film->compare(true, 0.5);
    CHECK(w.drawn.empty(), "a kisablakban nincs Előtte / Utána vonal");
    w.open(w.file("masik.mkv"), 2);
    w.run();
    CHECK(on() && num(w.lastEvent("mini"), "token") == 2 && w.miniAsked.size() == 1, "a következő film is ott megy, és ezt az új filmhez is jelzi");
    w.film->mini(false);
    CHECK(!on() && w.miniAsked.size() == 2 && !w.miniAsked.back() && w.film->miniNow() == Mini::Off, "a „Vissza” bezárja");
    w.opens = Mini::Plain;
    w.cmd("\"action\":\"set\",\"key\":\"mini\",\"value\":true", 2);
    CHECK(on() && !top(), "ha nem maradhat felül, azt megmondja");
    w.cmd("\"action\":\"set\",\"key\":\"screen\",\"value\":\"1:X\"", 2);
    CHECK(!on() && w.screen == "1:X" && !w.miniAsked.back(), "másik kijelzőre váltva bezárul");
    w.cmd("\"action\":\"set\",\"key\":\"screen\",\"value\":\"\"", 2);
    w.opens = Mini::Off;
    w.cmd("\"action\":\"set\",\"key\":\"mini\",\"value\":true", 2);
    CHECK(!on() && w.film->miniNow() == Mini::Off, "ha nem nyitható meg, nem állítja, hogy megnyílt");
    { std::lock_guard<std::mutex> l(m.m); m.props["video-params/w"] = "1440"; m.props["video-params/h"] = "1080"; m.props["video-params/dw"] = "1920"; m.props["video-params/dh"] = "1080"; m.props["video-out-params/rotate"] = "0"; }
    CHECK(std::abs(w.film->pictureRatio() - 16.0 / 9) < 1e-6, "az arány a képpontok alakjával");
    { std::lock_guard<std::mutex> l(m.m); m.props["video-out-params/rotate"] = "90"; }
    CHECK(std::abs(w.film->pictureRatio() - 9.0 / 16) < 1e-6, "elforgatva álló");
}

static void testLoop() {
    std::printf("12. Részlet ismétlése\n");
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    const auto seeks = [&] { return m.count("cmd seek"); };
    const auto pair = [&] { return m.get("ab-loop-a") + "-" + m.get("ab-loop-b"); };
    CHECK(pair() == "no-no" && w.film->featuresJson().find("\"loop\"") != std::string::npos, "alapból nincs; az ablak jelzi, hogy tudja");
    w.cmd("\"action\":\"loop\",\"a\":60");
    CHECK(pair() == "no-no", "csak az A pont: még nem ismétel");
    w.cmd("\"action\":\"loop\",\"a\":60,\"b\":90.5");
    CHECK(pair() == "60.000-90.500" && seeks() == 0, "a libmpv ismétel, a hely (12,5) a B előtt van: nincs ugrás");
    const int from = m.at("set ab-loop-a=60.000");
    CHECK(from > 0 && m.at("set ab-loop-b=90.500", from) > from && m.at("set ab-loop-b=no", from - 1) == from - 1, "sorrend: régi B ki, új A, új B");
    w.cmd("\"action\":\"loop\",\"a\":2,\"b\":12.52");
    w.run();
    CHECK(seeks() == 1 && m.at("cmd seek 2.000 absolute+exact") > 0 && m.get("pause") == "no", "a B a mostani helyen: azonnal az A-ra");
    w.cmd("\"action\":\"pause\"");
    m.change("time-pos", "300");
    w.cmd("\"action\":\"loop\",\"a\":100,\"b\":200");
    w.run();
    CHECK(m.at("cmd seek 100.000 absolute+exact") > 0 && m.get("pause") == "yes", "szünetben is ugrik, és szünetben marad");
    w.cmd("\"action\":\"loop\",\"a\":-1");
    CHECK(pair() == "no-no" && seeks() == 2, "vége: ugrás nélkül");
    w.cmd("\"action\":\"loop\",\"a\":10,\"b\":20");
    CHECK(w.film->reopen(), "a rajzoló eszköz megszűnt");
    w.run(50);
    CHECK(pair() == "10.000-20.000", "ugyanannál a filmnél megmarad");
    w.open(w.file("masik.mkv"), 2);
    w.run();
    CHECK(pair() == "no-no", "az új film nem örökli");
    w.cmd("\"action\":\"loop\",\"a\":10,\"b\":20", 1);
    CHECK(pair() == "no-no", "az előző filmnek szóló parancs hatástalan");
}

static void testChannels() {
    std::printf("11. Csatornamód\n");
    Window w;
    w.open(w.file("sztereo.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    const auto set = [&](const char* v, int token = 1) { w.cmd(std::string("\"action\":\"set\",\"key\":\"channels\",\"value\":\"") + v + "\"", token); return m.get("af"); };
    CHECK(m.count("set af=lavfi") == 0 && m.get("af").empty(), "alapállásban nincs szűrő a hang útjában");
    CHECK(set("mono").find("pan=stereo|c0=0.5*c0+0.5*c1|c1=0.5*c0+0.5*c1") != std::string::npos && set("swap").find("|c0=c1|c1=c0") != std::string::npos &&
          set("left").find("|c0=c0|c1=c0") != std::string::npos && set("right").find("|c0=c1|c1=c1") != std::string::npos, "mono, csere, csak bal, csak jobb");
    { std::lock_guard<std::mutex> l(m.m); m.props["audio-params/channel-count"] = "6"; m.put("audio-params/channels", "5.1"); }
    w.run();
    CHECK(m.get("af").empty(), "5.1-es hangsávra váltva nem hat");
    { std::lock_guard<std::mutex> l(m.m); m.props["audio-params/channel-count"] = "1"; m.put("audio-params/channels", "mono"); }
    w.run();
    CHECK(m.get("af").empty(), "egycsatornásnál sem: ott nincs miből választani");
    { std::lock_guard<std::mutex> l(m.m); m.props["audio-params/channel-count"] = "2"; m.put("audio-params/channels", "stereo"); }
    w.run();
    CHECK(m.get("af").find("|c0=c1|c1=c1") != std::string::npos, "visszaváltva ismét a választott oldal szól");
    CHECK(set("stereo").empty(), "visszaállítva nincs szűrő");
    set("mono");
    w.open(w.file("film.mkv"), 2);
    w.run();
    CHECK(m.get("af").empty(), "a következő film nem örökli");
    w.open(w.file("sztereo.mkv"), 3, ",\"settings\":{\"channels\":\"left\"}");
    w.run();
    const int load = m.at("cmd loadfile " + u8Text(w.dir / "sztereo.mkv"), m.at("cmd loadfile " + u8Text(w.dir / "film.mkv")));
    CHECK(m.get("af").find("|c0=c0|c1=c0") != std::string::npos && m.at("set af=lavfi", load) > load && m.at("set af=lavfi", load) < m.at("cmd seek 0 relative+exact", load) && m.at("cmd seek 0 relative+exact", load) < m.at("set pause=no", load),
          "a megjegyzett csatornamód már az első hang előtt él");
}

static void testAudioFile() {
    std::printf("11. Külön hangfájl\n");
    Window w;
    const std::string path = w.file("film.mkv"), a = w.file("Rendezői: hang;1.flac"), b = w.file("masik.mka");
    w.open(path);
    w.run();
    fake::Mpv& m = *fake::last;
    const auto last = [&](const char* k) { return w.lastEvent(k); };
    const auto aid = [&] { return num(last("loaded"), "aid"); };
    CHECK(w.count("audiotrack") == 0 && w.film->audioFolder() == w.dir, "külön hangfájl nélkül nincs róla jelzés; a párbeszéd a film mellett nyílik");
    w.film->addAudioFile(a);
    w.run();
    CHECK(last("audiofile").get("ok")->b && str(last("audiotrack"), "path") == a && aid() == 2 && m.get("audio-files") == a, "hozzáadva: szól, és a motor megkapja az útvonalat");
    CHECK(last("loaded").get("tracks")->arr.size() == 4, "a film sávjai között nem szerepel");
    w.film->addAudioFile(b);
    w.run();
    CHECK(aid() == 3 && m.count("cmd audio-remove 2") == 1 && m.get("audio-files") == b, "másik fájl: a régi sávja megszűnik");
    for (const char* bad : { "nemhang.txt", "nemjatszhato.dts" }) {
        w.film->addAudioFile(w.file(bad));
        w.run();
        CHECK(!last("audiofile").get("ok")->b && aid() == 3 && m.get("audio-files") == b && str(last("audiotrack"), "path") == b, "nem játszható fájl (%s): az eddigi szól tovább", bad);
    }
    CHECK(w.film->reopen(), "újranyitás");
    w.run(50);
    CHECK(aid() == 2 && !last("audiotrack").get("missing")->b, "újranyitás után is a külön hangfájl szól");
    w.film->clearAudioFile();
    w.run();
    CHECK(aid() == 1 && str(last("audiotrack"), "path").empty() && last("audiofile").get("ok")->b && m.get("audio-files").empty(), "vissza a film saját hangjára");
    w.film->addAudioFile(a);
    w.run();
    w.cmd("\"action\":\"set\",\"key\":\"aid\",\"value\":1");
    w.run();
    CHECK(aid() == 1 && m.get("audio-files").empty(), "a film sávját választva is");

    w.open(path, 2, ",\"audioFile\":" + Film::quote(a));
    const int load = m.at("cmd loadfile", m.at("cmd change-list audio-files append"));
    w.run();
    CHECK(load > 0 && aid() == 2 && m.at("set aid=2", load) < m.at("set pause=no", load) && !last("audiotrack").get("missing")->b && !last("audiotrack").get("path"), "megjegyezve: már az első hangtól ez szól");
    w.open(path, 3);
    w.run();
    CHECK(aid() == 1 && m.get("audio-files").empty(), "a következő film nem örökli");
    const int seen = w.count("audiotrack");
    fs::remove(u8Path(a));
    w.open(path, 4, ",\"audioFile\":" + Film::quote(a));
    w.run();
    CHECK(aid() == 1 && w.count("audiotrack") == seen + 1 && last("audiotrack").get("missing")->b && num(last("audiotrack"), "token") == 4, "eltűnt fájl: a film a saját hangjával megy, és jelzi");
    w.open(path, 5, ",\"audioFile\":\"relativ.flac\"");
    CHECK(m.get("audio-files").empty(), "relatív útvonal nem nyílik meg");
    w.film->addAudioFile(b);   // még nincs betöltve
    w.run();
    CHECK(m.get("audio-files").empty(), "betöltés közben nem adható hozzá");
    w.film->addAudioFile(b);
    w.open(path, 6);
    w.run();
    CHECK(aid() == 1 && str(last("audiotrack"), "path") != b, "közben másik film nyílt: a késve érkező válasz nem számít");

    const auto saved = [&](int token, const std::string& own) {   // a filmhez egy saját sávja is meg van jegyezve
        w.film->open(J("{\"token\":" + std::to_string(token) + ",\"path\":" + Film::quote(w.file("ketsav.mkv")) + ",\"start\":0,\"device\":\"\",\"aid\":2,\"sid\":0,\"screen\":\"\",\"settings\":{\"aid\":2},\"audioFile\":" + Film::quote(own) + "}"));
        w.run();
    };
    saved(7, b);
    CHECK(aid() == 3 && !last("audiotrack").get("missing")->b, "megjegyzett saját sáv mellett is a külön hangfájl szól");
    saved(8, u8Text(w.dir / "nincs-meg.flac"));
    CHECK(aid() == 2 && last("audiotrack").get("missing")->b, "ha a hangfájl eltűnt, a megjegyzett saját sáv szól");
}

static void testSubtitles() {
    std::printf("13. A feliratok kinézete és a második felirat\n");
    Window w;
    const auto open = [&](int token, const std::string& extra) {
        w.film->open(J("{\"token\":" + std::to_string(token) + ",\"path\":" + Film::quote(w.file("feliratok.mkv")) + ",\"start\":0,\"device\":\"\",\"aid\":0,\"sid\":1,\"screen\":\"\"" + extra + "}"));
        w.run();
    };
    const auto key = [&](const std::string& k, const std::string& v, int token) { w.cmd("\"action\":\"set\",\"key\":\"" + k + "\",\"value\":" + v, token); w.run(); };
    const char* const plain = ",\"prefs\":{\"subStyle\":\"box\",\"subFont\":\"serif\",\"subColor\":\"#7CB0FF\",\"subOutline\":\"thin\",\"subBox\":\"half\"}";
    open(1, plain);
    fake::Mpv& m = *fake::last;
    const std::string f = w.film->featuresJson();
    CHECK(f.find("\"substyle\"") != std::string::npos && f.find("\"sub2\"") != std::string::npos, "az ablak jelzi, hogy tudja");
    CHECK(m.count("set sub-color") == 0 && m.count("set sub-border-style") == 0, "doboz: a négy részlet hatástalan, minden a mai marad");
    key("subStyle", "\"yellow\"", 1);
    CHECK(m.get("sub-color") == "#FFC44D" && m.get("sub-border-style") == "outline-and-shadow" && m.get("sub-border-size") == "4.000" && m.get("sub-font") == "sans-serif", "sárga: vastag körvonal, doboz nélkül");
    key("subStyle", "\"custom\"", 1);
    CHECK(m.get("sub-color") == "#7CB0FF" && m.get("sub-border-style") == "background-box" && m.get("sub-back-color") == "#800C0B0A" && m.get("sub-border-size") == "2.000" && m.get("sub-font") != "sans-serif", "saját: betű, szín, vékony körvonal, félig áttetsző háttér");
    key("subBox", "\"none\"", 1); key("subOutline", "\"none\"", 1); key("subFont", "\"sans\"", 1);
    CHECK(m.get("sub-border-style") == "outline-and-shadow" && m.get("sub-border-size") == "0.000" && m.get("sub-font") == "sans-serif", "saját, háttér és körvonal nélkül");
    open(2, ",\"prefs\":{\"subStyle\":\"outline\"}");
    CHECK(m.get("sub-color") == "#FFFFFF" && m.at("set sub-color=#FFFFFF") < m.at("cmd loadfile", m.at("cmd loadfile") + 1), "új film: a kinézet már a betöltés előtt él");
    key("subStyle", "\"box\"", 2);
    CHECK(m.get("sub-border-size") == "1.65" && m.get("sub-back-color") == "#DB0C0B0A" && m.get("sub-border-style") == "background-box", "vissza dobozra: a mai kinézet");

    {   // az ablak tudja a rendszer valódi betűkészletét
        Window o; o.realFonts = true; o.make(); o.open(o.file("feliratok.mkv")); o.run();
        fake::Mpv& x = *fake::last;
        const auto font = [&](const char* v) { o.cmd(std::string("\"action\":\"set\",\"key\":\"subFont\",\"value\":\"") + v + "\""); o.run(); return x.get("sub-font"); };
        const std::string plainFont = x.get("sub-font");
        o.cmd("\"action\":\"set\",\"key\":\"subStyle\",\"value\":\"custom\""); o.run();
        CHECK(plainFont == "Valódi sans-serif" && font("mono").rfind("Valódi ", 0) == 0 && font("sans") == "Valódi sans-serif" && !font("serif").empty(), "a libmpv a készlet valódi nevét kapja; ami nem derült ki, annak az általánosat");
    }

    m.change("sub-text", "Az első komp");
    m.change("secondary-sub-text", "The first ferry");
    w.run();
    CHECK(!w.lastEvent("subtitle").get("text2") && m.get("secondary-sid") == "no", "második felirat nélkül nincs text2");
    key("sid2", "3", 2);
    CHECK(m.get("secondary-sid") == "3" && m.get("secondary-sub-visibility") == "no" && str(w.lastEvent("subtitle"), "text") == "Az első komp" && str(w.lastEvent("subtitle"), "text2") == "The first ferry", "a kettőt együtt a lap írja ki");
    m.change("secondary-sub-text", "Every morning");
    w.run();
    CHECK(str(w.lastEvent("subtitle"), "text2") == "Every morning" && str(w.lastEvent("subtitle"), "text") == "Az első komp", "csak a második változott: az első is a helyén marad");
    key("sid", "2", 2);
    CHECK(m.get("secondary-sid") == "3" && m.get("sub-visibility") == "yes" && str(w.lastEvent("subtitle"), "text").empty() && str(w.lastEvent("subtitle"), "text2") == "Every morning", "formázott első: azt a libmpv, a másodikat a lap");
    key("sid", "3", 2);
    CHECK(m.get("secondary-sid") == "no" && !w.lastEvent("subtitle").get("text2"), "az első ugyanaz lett: a második szünetel");
    key("sid", "1", 2);
    CHECK(m.get("secondary-sid") == "3", "  és visszajön");
    w.outside = true;
    w.film->screenChanged();
    CHECK(m.get("secondary-sub-visibility") == "yes" && m.get("sub-visibility") == "yes" && !w.lastEvent("subtitle").get("text2"), "másik kijelzőn mindkettőt a libmpv rajzolja");
    key("subPos", "8", 2);
    CHECK(m.get("sub-pos") == "8.000" && m.get("secondary-sub-pos") == "100", "  ha az első felül van, a második alulra kerül");
    key("subPos", "100", 2);
    CHECK(m.get("secondary-sub-pos") == "0", "  különben felülre");
    w.outside = false;
    w.film->screenChanged();
    key("sid", "-1", 2);
    CHECK(m.get("secondary-sid") == "no", "kikapcsolt felirat mellett nincs második");
    key("sid", "1", 2); key("sid2", "4", 2);
    CHECK(m.get("secondary-sid") == "no", "képes felirat nem lehet második");
    key("sid2", "99", 2);
    CHECK(m.get("secondary-sid") == "no", "nem létező sem");
    key("subDelayMs", "1500", 2);
    CHECK(m.get("sub-delay") == "1.500" && m.get("secondary-sub-delay") == "1.500", "az időigazítás mindkettőre hat");
    open(3, ",\"settings\":{\"sid2\":3}");
    CHECK(m.get("secondary-sid") == "3" && m.get("secondary-sub-delay") == "0", "megjegyzett második felirat: a megnyitás után él");
    open(4, "");
    CHECK(m.get("secondary-sid") == "no", "a következő film nem örökli");
}

/** A libmpv álló képen elveszíthet egy színváltozást, a HDR-film csúcskeresése pedig megjegyzi az állított képet. */
static void testColorsSettle() {
    std::printf("9b. Színek álló képen, HDR-film, HDR-kimenet\n");
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    const auto set = [&](const std::string& k, const std::string& v) { w.cmd("\"action\":\"set\",\"key\":\"" + k + "\",\"value\":" + v); };
    CHECK(m.at("set hdr-compute-peak") < 0, "alapállásban a csúcskereséshez nem nyúl");
    set("brightness", "20");
    w.run(250);
    CHECK(m.count("cmd seek") == 0 && m.get("hdr-compute-peak") == "no", "menő filmnél nem ugrik; a csúcskeresés kikapcsol");
    set("brightness", "0");
    CHECK(m.get("hdr-compute-peak") == "auto", "minden szín alapértéken: visszakapcsol");
    w.cmd("\"action\":\"pause\"");
    w.run();
    for (int i = 1; i <= 5; ++i) set("gamma", "1." + std::to_string(i));
    w.run();
    CHECK(m.count("cmd seek") == 0, "álló képen a gyors állítást kivárja");
    w.run(250);
    CHECK(m.count("cmd seek 0 relative+exact") == 1 && m.get("pause") == "yes", "utána egyszer újrakéri a kockát (%d)", m.count("cmd seek"));
    set("contrast", "5");
    w.cmd("\"action\":\"play\"");
    w.run(250);
    CHECK(m.count("cmd seek 0 relative+exact") == 1, "ha közben elindul, már nem kéri");
    w.cmd("\"action\":\"pause\"");
    w.run();
    for (const char* k : { "contrast", "gamma" }) set(k, *k == 'g' ? "1" : "0");
    w.run(250);
    w.film->compare(true, 0.5);
    CHECK(m.get("hdr-compute-peak") == "no" && w.lastEvent("compare").get("on")->b, "a vonal alatt is ki van kapcsolva");
    w.film->compare(false, 0);
    CHECK(m.get("hdr-compute-peak") == "auto", "a vonal után vissza");
    w.grabOk = false;
    w.film->compare(true, 0.5);
    CHECK(m.get("hdr-compute-peak") == "auto" && !w.lastEvent("compare").get("on")->b, "nem indult vonal után is vissza");
    w.grabOk = true;

    set("brightness", "30");
    w.film->compare(true, 0.5);
    w.film->setColorsUsable(false);
    CHECK(!w.lastEvent("compare").get("on")->b && m.get("brightness") == "0" && m.get("hdr-compute-peak") == "auto", "HDR-kimeneten a vonal bezárul, a színek nem hatnak");
    const std::string f = w.film->featuresJson();
    CHECK(f.find("\"picture\"") == std::string::npos && f.find("\"compare\"") == std::string::npos && f.find("\"crop\"") != std::string::npos, "a képességekből is eltűnnek, a csíklevágás marad");
    w.film->compare(true, 0.5);
    set("contrast", "10");
    CHECK(!w.lastEvent("compare").get("on")->b && m.get("contrast") == "0", "ott sem a vonal, sem egy késve érkező beállítás nem hat");
    w.film->setColorsUsable(true);
    CHECK(m.get("brightness") == "30" && m.get("contrast") == "10" && w.film->featuresJson().find("\"picture\"") != std::string::npos, "sima kimeneten a beállítások visszatérnek");
    w.film->setColorsUsable(false);
    w.film->open(J("{\"token\":2,\"path\":" + Film::quote(w.file("film.mkv")) + ",\"start\":0,\"settings\":{\"brightness\":7}}"));
    w.run();
    CHECK(m.get("brightness") == "0", "a filmhez megjegyzett szín sem");
    w.film->setColorsUsable(true);
    CHECK(m.get("brightness") == "7", "de nem vész el");
}

static void testTicking() {
    std::printf("14. Álló filmnél az ablak időzítője is leállhat\n");
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;
    const auto quiet = [&] {   // az utolsó művelet után kb. 1 s-mal áll le
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        while (w.film->ticking() && std::chrono::steady_clock::now() < end) w.run(20);
        return !w.film->ticking();
    };
    const auto wakes = [&](auto&& act) { const int was = w.awake; act(); return w.awake > was && w.film->ticking(); };
    w.run(1200);
    CHECK(w.film->ticking() && w.awake > 0, "lejátszás közben jár");
    w.cmd("\"action\":\"pause\"");
    CHECK(quiet() && w.film->busy(), "szünetben leáll; a film közben megnyitva marad");
    const int events = w.count("position");
    w.run(600);
    CHECK(num(w.lastEvent("position"), "position") >= 0 && w.lastEvent("position").get("playing") && !w.lastEvent("position").get("playing")->b && events > 0, "az utolsó jelentés már szünetet mutat");
    CHECK(wakes([&] { w.cmd("\"action\":\"seek\",\"position\":100"); }) && quiet(), "tekerés: elindul, majd leáll");
    CHECK(wakes([&] { w.cmd("\"action\":\"step\",\"value\":1"); }) && quiet(), "léptetés");
    CHECK(wakes([&] { w.cmd("\"action\":\"set\",\"key\":\"brightness\",\"value\":10"); }) && quiet(), "képbeállítás");
    w.film->compare(true, 0.5);
    quiet();
    CHECK(wakes([&] { w.film->pictureMoved(); }), "az Előtte / Utána kép későbbi elkészítése is elindítja");
    w.run(400);
    CHECK(quiet(), "  és utána leáll");
    const auto redraws = [&] { return m.count("cmd seek 0 relative+exact"); };
    int was = redraws();
    CHECK(wakes([&] { w.film->compare(false, 0); }) && quiet() && redraws() == was + 1, "a vonal kikapcsolása után a kocka újrarajzolása is megtörténik");
    was = redraws();
    CHECK(wakes([&] { w.film->setColorsUsable(false); }) && quiet() && redraws() == was + 1, "HDR-kimenetre váltva is");
    w.film->setColorsUsable(true);
    quiet();
    CHECK(wakes([&] { w.cmd("\"action\":\"play\""); w.run(); }), "indítás");
    w.run(1200);
    CHECK(w.film->ticking(), "  és jár tovább");
    m.change("time-pos", "3599.9");
    m.change("eof-reached", "yes");
    w.run();
    CHECK(w.count("ended") == 1 && quiet(), "a film végén leáll");
    CHECK(wakes([&] { w.cmd("\"action\":\"seek\",\"position\":5"); w.run(); }), "a végéről visszatekerve újra jár");
    w.cmd("\"action\":\"pause\"");
    quiet();
    CHECK(wakes([&] { w.film->reopen(); }), "a rajzoló eszköz megszűnt: az újranyitás elindítja");
}

static void testLostSound() {
    std::printf("15b. Film közben elvett hangkimenet: a hang magától visszajön\n");
    Window w;
    w.open(w.file("ketsav.mkv"));   // a megszólaló sáv a 2-es
    fake::Mpv& m = *fake::last;
    w.run(300);
    const auto sound = [&] { return m.get("current-tracks/audio/id"); };
    const auto tries = [&] { return m.count("cmd set aid 2"); };
    CHECK(sound() == "2" && tries() == 0 && w.logged.empty(), "zavartalan filmnél nem nyúl a hanghoz");
    w.cmd("\"action\":\"seek\",\"position\":100");
    w.cmd("\"action\":\"set\",\"key\":\"aid\",\"value\":2");
    w.run(400);
    CHECK(sound() == "2" && tries() == 0, "tekerés és sávválasztás: ez sem elveszett hang");

    // a „Minden hang” híd elvette a DAC-ot; az alapértelmezett eszköz már a kábel
    w.film->set("audio-device", "wasapi/dac");
    m.loseSound({ "wasapi/dac" });
    w.run(50);
    CHECK(sound().empty() && tries() == 0, "a hang elveszett, a kép megy");
    w.run(400);
    CHECK(sound() == "2" && tries() == 1 && m.get("audio-device") == "auto" && w.logged.size() == 1, "ugyanaz a sáv szól az alapértelmezett eszközön");
    w.run(2700);
    CHECK(tries() == 1, "ha szól, nem próbálkozik tovább");

    // sehol nem nyílik meg: véges számú próba, felváltva a két eszközön; a felhasználó tekerése újraindítja
    m.loseSound({ "auto" });
    w.run(3200);
    CHECK(tries() == 3 && sound().empty(), "sikertelen próba után újra (%d)", tries() - 1);
    m.taken = { };
    w.run(2600);
    CHECK(sound() == "2" && tries() == 4, "amint az eszköz szabad, a hang visszajön");
    w.cmd("\"action\":\"set\",\"key\":\"aid\",\"value\":-1");
    w.run(600);
    CHECK(sound().empty() && tries() == 4, "a felhasználó által kikapcsolt hangot nem hozza vissza");

    // a kimenet már a megnyitáskor foglalt: a libmpv a sávot be sem jelenti
    w.open(w.file("masodik.mkv"), 2);
    m.taken = { "auto" };
    w.run(50);
    CHECK(sound().empty(), "a film hang nélkül indul");
    m.taken = {};
    w.run(400);
    CHECK(sound() == "1", "amint a kimenet szabad, a hang megszólal");

    // A kért eszközt elvették: a film csak a híd kábelére térhet át, másik hangszóróra magától soha
    int tok = 10;
    const auto opened = [&](Window& x, const std::string& dev, std::vector<std::string> taken) {
        fake::last->taken = std::move(taken);
        x.film->open(J("{\"token\":" + std::to_string(++tok) + ",\"path\":" + Film::quote(x.file("harmadik.mkv")) + ",\"start\":0,\"paused\":false,\"device\":\"" + dev +
                       "\",\"aid\":0,\"sid\":0,\"screen\":\"\"}"));
        x.run(100);
    };
    struct Case { const char* what; std::string dev; bool cable; std::string goes; };
    for (const Case& c : { Case{ "foglalt eszköz, az alapértelmezett a kábel: ott szól tovább", "{aaaa-1111}", true, "auto" },
                           Case{ "foglalt eszköz, az alapértelmezett másik hangszóró: nem vált át", "{aaaa-1111}", false, "" },
                           Case{ "kihúzott eszköz: a kábelre sem vált át", "{kihuzva}", true, "" } }) {
        const std::string name = "wasapi/" + c.dev;
        w.cable = c.cable;
        opened(w, c.dev, {});
        const bool before = m.get("audio-device") == name && sound() == "1";
        m.loseSound({ name });
        w.run(400);
        CHECK(before && m.get("audio-device") == (c.goes.empty() ? name : c.goes) && sound() == (c.goes.empty() ? "" : "1"), "%s", c.what);
        opened(w, c.dev, { name });
        const bool dead = sound().empty();
        w.run(400);
        CHECK(dead && m.get("audio-device") == (c.goes.empty() ? name : c.goes) && sound() == (c.goes.empty() ? "" : "1"), "  ugyanígy, ha már a megnyitáskor foglalt");
        m.taken = {};
        w.run(2700);
        CHECK(sound() == "1", "  amint a kért eszköz szabad, szól");
    }
    {   // ahol az ablak nem tudja megmondani (Linux): a kért eszközön marad
        Window x;
        x.knowsCable = false;
        x.cable = true;
        x.make();
        x.open(x.file("elso.mkv"));
        opened(x, "{aaaa-1111}", {});
        fake::last->loseSound({ "wasapi/{aaaa-1111}" });
        x.run(400);
        CHECK(fake::last->get("audio-device") == "wasapi/{aaaa-1111}" && fake::last->get("current-tracks/audio/id").empty(), "bizonytalan alapértelmezett eszköznél nem vált");
    }
}

static void testSnapshotFull() {
    std::printf("15. A pillanatkép soha nem ír felül meglévő fájlt\n");
    Window w;
    w.open(w.file("film.mkv"));
    w.run();
    fake::last->change("time-pos", "0");
    for (int i = 1; i < 1000; ++i) std::ofstream(w.dir / ("film 0-00-00" + (i > 1 ? " (" + std::to_string(i) + ")" : "") + ".png")) << "regi";
    w.cmd("\"action\":\"snapshot\"");
    w.run();
    std::string content;
    std::ifstream(w.dir / "film 0-00-00 (999).png") >> content;
    CHECK(content == "regi" && w.lastEvent("snapshot").get("ok") && !w.lastEvent("snapshot").get("ok")->b && w.shots.empty(), "ha minden név foglalt: hiba, a régi kép marad");
    fs::remove(w.dir / "film 0-00-00 (7).png");
    w.cmd("\"action\":\"snapshot\"");
    w.run();
    CHECK(w.lastEvent("snapshot").get("ok")->b && w.shots.size() == 1 && u8Text(w.shots[0].filename()) == "film 0-00-00 (7).png", "a szabad névre ment");
}

static void testEndPause() {
    std::printf("16. Szünet a film utolsó pillanatában (endWaits_)\n");
    Window w;
    bool done = false;
    int finishes = 0, arms = 0;
    Film::Host h;
    h.emit = [&](const std::string& s) { w.events.push_back(s); };
    h.wake = [] {};
    h.awake = [&] { ++w.awake; };
    h.ensureOutput = [] { return true; };
    h.setScreen = [](const std::string&) {};
    h.onOtherScreen = [] { return false; };
    h.changed = h.finished = [] {};
    h.thumbs = [](uint64_t, const std::string&) {};
    h.audioDevice = [](const std::string&) { return "auto"; };
    h.shotDir = [&] { return std::pair{ w.dir, true }; };
    h.shotSaved = [](const fs::path&) {};
    h.audio.hold = [] {};
    h.audio.arm = [&] { ++arms; };
    h.audio.finish = [&] { ++finishes; };
    h.audio.done = [&] { return done; };
    h.audio.lost = [] { return false; };
    w.film = std::make_unique<Film>(h, Film::Options{}, w.dir / "video-fut");
    w.film->setApi(fake::api());
    w.open(w.file("film.mkv"));
    w.run();
    fake::Mpv& m = *fake::last;

    // A film eléri a végét, de a maradék hang még úton van (endWaits_)
    m.change("time-pos", "3599.9");
    m.change("eof-reached", "yes");
    w.run();
    CHECK(w.count("ended") == 0 && finishes == 1, "végén vár a láncra, még nincs ended");

    // Szünet a várakozás alatt: akkor sincs ended, ha a hang közben leállt és az időkorlát lejárna
    w.cmd("\"action\":\"pause\"");
    done = true;
    w.run(1200);
    CHECK(w.count("ended") == 0 && m.get("pause") == "yes", "szünetben nincs ended az időkorlát után sem");

    // Folytatás: a maradék hang újra lejátszódik, az időkorlát újraindul, és utána pontosan egy ended jön
    done = false;
    const int armsBefore = arms;
    w.cmd("\"action\":\"play\"");
    w.run();
    CHECK(arms > armsBefore && m.get("pause") == "no" && w.count("ended") == 0, "folytatáskor elindul a maradék hang");
    m.change("time-pos", "3599.95");
    m.change("eof-reached", "yes");
    w.run(200);
    CHECK(w.count("ended") == 0, "az időkorlát újraindult, done=false alatt még nincs ended");
    done = true;
    w.run();
    w.run(200);
    CHECK(w.count("ended") == 1, "a maradék hang végén pontosan egy ended jön (%d)", w.count("ended"));

    // Menet közben visszatekerve a végéről: a film megy tovább, és nem jelez véget
    w.events.clear();
    done = false;
    w.cmd("\"action\":\"seek\",\"position\":3590");
    w.run();
    m.change("time-pos", "3599.9");
    m.change("eof-reached", "yes");
    w.run();
    w.cmd("\"action\":\"seek\",\"position\":50");
    done = true;
    w.run(1300);
    CHECK(w.count("ended") == 0 && m.get("pause") == "no", "menet közben visszatekerve megy tovább, vége-jelzés nélkül");

    // Egy ugrás után a libmpv nem mindig szól újra a végről: az állapotát is nézzük
    w.cmd("\"action\":\"seek\",\"position\":3599");
    w.run();
    { std::lock_guard<std::mutex> l(m.m); m.props["eof-reached"] = "yes"; }   // üzenet nélkül
    w.run(200);
    CHECK(w.count("ended") == 1, "a vége üzenet nélkül is kiderül (%d)", w.count("ended"));

    // Tekerés visszafelé szünetben a várakozás alatt: nincs ended, és szünetben marad
    w.events.clear();
    done = false;
    w.cmd("\"action\":\"seek\",\"position\":3590");
    w.run();
    m.change("time-pos", "3599.9");
    m.change("eof-reached", "yes");
    w.run();
    w.cmd("\"action\":\"pause\"");
    w.run();
    w.cmd("\"action\":\"seek\",\"position\":100");
    done = true;
    w.run(1200);
    CHECK(w.count("ended") == 0 && m.get("pause") == "yes", "tekerés visszafelé szünetben: nincs ended, állva marad");
}

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
    testOpen();
    testErrors();
    testCommands();
    testDelay();
    testCrash();
    testGpu();
    testOutputLost();
    testPicture();
    testRemembered();
    testLike();
    testColors();
    testColorsSettle();
    testCompare();
    testChannels();
    testLoop();
    testAudioFile();
    testSubtitles();
    testTicking();
    testSnapshotFull();
    testLostSound();
    testMini();
    testEndPause();
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
