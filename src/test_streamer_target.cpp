// A streamer-cél (streamer-lejátszás, 2. fázis, 3. lépés: streamer_bridge.hpp) tesztje, a valódi kódra:
//  - tiszta részek: a 96 kHz-es alap (ismeretlen ráta), a hibakódok, az állapotok, az azonosító;
//  - a kiválasztás szabályai: távoli kliens, "dsp" mód, hibás azonosító, ismeretlen eszköz ("not_found");
//  - önvezérlés: a valódi StreamerService a valódi PlayQueue-val a saját rendererünket (UpnpServer + Renderer egy hamis
//    lejátszóval, hang nélkül) vezérli a gép magánhálózati címén: a felderítés utáni formátum-lekérdezés ("sink"),
//    kiválasztás, a sor tétele a médiakiszolgálóról (a renderer bájtra azonosat tölt le), lejátszás, SetNext és
//    szünetmentes átlépés (a sor indexe követi), szünet / folytatás / tekerés / hangerő, következő, átvétel másik
//    vezérlőtől ("taken") és visszavétel, leállítás, a helyi lejátszás átvitele a streamerre, a streamer eltűnése
//    (újrapróba, majd "unreachable"), és az újra megjelenése új porton (UDN-keresés).
//    AQ_CP_REQUIRE_SELF=1: ha az önvezérlés nem futhat (nincs magáncím, tűzfal), az hiba (a CI így futtatja).
// A hibamódok többségét (nincs SetNext, nincs esemény, 714, lassú letöltés, 500, másik IP) az élő próba ellenőrzi
// egy külön folyamatban futó ál-rendererrel: tests/live/streamer_target_live.py.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "file_player.hpp"
#include "net_compat.hpp"
#include "play_queue.hpp"
#include "ssdp_search.hpp"
#include "streamer_bridge.hpp"
#include "upnp_http.hpp"
#include "upnp_renderer.hpp"
#include "upnp_ssdp.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::upnp;
namespace cp = ee_analyzer::upnp::cp;
namespace tg = ee_analyzer::upnp::target;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); std::fflush(stdout); } while (0)

static const std::string kData = std::getenv("AQ_TEST_DATA_DIR") ? std::getenv("AQ_TEST_DATA_DIR") : AQ_TEST_DATA_DIR;

/** UTF-8 útvonal (a renderer a DIDL címéből nevezi el a fájlt, pl. „Szám a.flac”; Windowson a sima fs::path(std::string)
 *  az ANSI-kódlapként értené, és más fájlt keresne). */
static fs::path u8(const std::string& p) {
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(p.data()), p.size()));
#else
    return fs::u8path(p);
#endif
}
static std::string readFile(const std::string& p) {
    std::ifstream f(u8(p), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
/** A fájl bájtra azonos-e a várttal; ha nem, why: a két méret és az első eltérő bájt helye (üres / csonka / eltérő). */
static bool sameFile(const std::string& path, const std::string& want, std::string* why) {
    std::ifstream f(u8(path), std::ios::binary);
    if (path.empty() || !f) {
        if (why) *why = path.empty() ? "nincs megnyitott fájl" : "a fájl nem nyitható meg: " + path;
        return false;
    }
    const std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (got == want) return true;
    if (why) {
        size_t i = 0;
        while (i < got.size() && i < want.size() && got[i] == want[i]) ++i;
        const char* kind = got.empty() ? "üres" : (i == got.size() ? "csonka" : (i == want.size() ? "hosszabb" : "eltérő tartalom"));
        char b[200];
        std::snprintf(b, sizeof(b), "%s: kapott %zu bájt, várt %zu bájt, első eltérés a(z) %zu. bájtnál", kind, got.size(), want.size(), i);
        *why = b;
    }
    return false;
}
static bool writeFile(const std::string& p, const std::string& d) {
    std::ofstream f(u8(p), std::ios::binary);
    f.write(d.data(), static_cast<std::streamsize>(d.size()));
    return static_cast<bool>(f);
}
static bool contains(const std::string& s, const std::string& t) { return s.find(t) != std::string::npos; }
/** Állapotra vár (fix alvás helyett), bő határral: terhelt gépen is stabil. */
static bool waitFor(const std::function<bool()>& f, int ms) {
    const auto end = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < end) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return f();
}
/** Bájtra egyezésre vár (a renderer a fájlt a háttérben tölti le; a tartalmat utólag olvassuk, mint a test_upnp_cp);
 *  bő határ, terhelt gépen is. why: "bájtra egyezik", vagy az utolsó eltérés leírása. */
static bool waitSame(const std::function<std::string()>& pathOf, const std::string& want, std::string& why) {
    std::string w;
    const bool ok = waitFor([&] { return sameFile(pathOf(), want, &w); }, 20000);
    why = ok ? "bájtra egyezik" : w;
    return ok;
}

// ------------------------------------------------------------------------------------------------ hamisítványok

/** A helyi lejátszó kimenete: a hangot senki nem húzza le (néma), a lejátszó állapota viszont valódi. */
class SilentOutput final : public player::PlayerOutput {
public:
    bool open(uint32_t, RenderFn, std::string*) override { return true; }
    void close() override {}
    void setActive(bool) override {}
    void lock() override { m_.lock(); }
    void unlock() override { m_.unlock(); }

private:
    std::mutex m_;
};

/** A renderer mögötti hamis lejátszó (mint a test_upnp_cp-ben): a renderer a letöltött fájlt adja át. */
class FakePlayer final : public PlayerPort {
public:
    mutable std::mutex m;
    std::string openedPath;
    std::vector<std::string> opened;   // a megnyitott fájlok útvonala, sorban (a tartalmat a teszt utólag olvassa)
    uint64_t token = 0;
    St st = St::Idle;
    double pos = 0, dur = 0, lastSeek = -1;
    int vol = 50, mute = 0, drops = 0;

    bool openFile(const std::string& path, uint64_t t, std::string&) override {
        std::lock_guard<std::mutex> lk(m);
        openedPath = path; token = t; st = St::Playing; pos = 0; dur = 600.0;
        opened.push_back(path);
        return true;
    }
    bool openLive(const std::string&, const radio::NetOptions&, const std::string&, uint64_t t, std::string&,
                  const std::atomic<bool>*) override {
        std::lock_guard<std::mutex> lk(m);
        token = t; st = St::Playing;
        return true;
    }
    void play() override { std::lock_guard<std::mutex> lk(m); if (st == St::Paused) st = St::Playing; }
    void pause() override { std::lock_guard<std::mutex> lk(m); if (st == St::Playing) st = St::Paused; }
    void stop() override { std::lock_guard<std::mutex> lk(m); st = St::Idle; token = 0; }
    void seek(double s) override { std::lock_guard<std::mutex> lk(m); lastSeek = s; pos = s; }
    St state() const override { std::lock_guard<std::mutex> lk(m); return st; }
    uint64_t currentToken() const override { std::lock_guard<std::mutex> lk(m); return st == St::Idle ? 0 : token; }
    double position() const override { std::lock_guard<std::mutex> lk(m); return pos; }
    double duration() const override { std::lock_guard<std::mutex> lk(m); return dur; }
    void dropPrefetched() override { std::lock_guard<std::mutex> lk(m); ++drops; }
    void setVolume(int p, int mu) override { std::lock_guard<std::mutex> lk(m); if (p >= 0) vol = p; if (mu >= 0) mute = mu; }
    bool getVolume(int& p, bool& mu) const override { std::lock_guard<std::mutex> lk(m); p = vol; mu = mute != 0; return true; }

    size_t openedCount() const { std::lock_guard<std::mutex> lk(m); return opened.size(); }
    std::string lastOpenedPath() const { std::lock_guard<std::mutex> lk(m); return opened.empty() ? std::string() : opened.back(); }
};

// ------------------------------------------------------------------------------------------------ tiszta részek

static void testPure() {
    std::printf("Tiszta részek\n");
    cp::SinkInfo s;
    CHECK(tg::effectiveMaxRate(s) == 96000, "ismeretlen Sink: a felső ráta 96 kHz (13/6)");
    s.known = true;
    CHECK(tg::effectiveMaxRate(s) == 96000, "ismert Sink ráta nélkül: 96 kHz");
    s.maxPcmRate = 192000;
    CHECK(tg::effectiveMaxRate(s) == 192000, "kimondott ráta: az számít");
    s.known = false;
    CHECK(tg::effectiveMaxRate(s) == 96000, "sikertelen lekérdezés: 96 kHz");
    CHECK(tg::errorForUpnp(714) == "format" && tg::errorForUpnp(716) == "resource" && tg::errorForUpnp(701) == "transition" &&
              tg::errorForUpnp(718) == "instance" && tg::errorForUpnp(401) == "action" && tg::errorForUpnp(602) == "action" &&
              tg::errorForUpnp(501) == "renderer",
          "UPnPError -> gépi hibakód");
    CHECK(tg::isNetworkError("timeout") && tg::isNetworkError("connect") && !tg::isNetworkError("upnp") && !tg::isNetworkError(""),
          "hálózati hiba: csak a kapcsolat hibái");
    CHECK(tg::statusForTransport("PLAYING") == "playing" && tg::statusForTransport("PAUSED_PLAYBACK") == "paused" &&
              tg::statusForTransport("STOPPED") == "stopped" && tg::statusForTransport("NO_MEDIA_PRESENT") == "idle" &&
              tg::statusForTransport("TRANSITIONING") == "connecting" && tg::statusForTransport("x").empty(),
          "TransportState -> állapot");
    const std::string id = tg::deviceIdFor("uuid:abc", 0xC0A80105u);
    CHECK(id == streamer::stableId("udn:uuid:abc@192.168.1.5") && tg::validDeviceId(id) && !tg::validDeviceId("s12") &&
              !tg::validDeviceId("x0123456789abcdef") && !tg::validDeviceId("s0123456789ABCDEF"),
          "az azonosító a \"streamers\" lista szabálya szerint (%s)", id.c_str());
}

// ------------------------------------------------------------------------------------------------ a kiválasztás szabályai

struct Rig {
    std::map<std::string, std::string> paths;   // tétel -> fájl
    player::FilePlayer local{ std::make_unique<SilentOutput>() };
    player::PlayQueue queue{ local, [this](const std::string& id, std::string& p) {
                                auto it = paths.find(id);
                                if (it == paths.end()) return false;
                                p = it->second;
                                return true;
                            } };
    std::vector<player::QueueItem> items(std::initializer_list<const char*> ids) {
        std::vector<player::QueueItem> v;
        for (const char* i : ids) {
            player::QueueItem it;
            it.id = i;
            it.title = std::string("Szám ") + i;
            it.artist = "Előadó";
            it.duration = 600.0;
            v.push_back(it);
        }
        return v;
    }
};

static tg::StreamerService::Config fastConfig(const std::vector<Iface>& ifs) {
    tg::StreamerService::Config c;
    c.mediaPort = 28780;          // fix, mint a motorban (ott 47825, az a motoré): az újraindulás után is ugyanaz a cím
    c.pollMs = 200;
    c.idlePollMs = 400;
    c.retries = 2;
    c.retryBaseMs = 150;
    c.reconnectWindowMs = 6000;
    c.searchMs = 2500;
    c.fetchTimeoutMs = 8000;
    c.customIfaces = true;
    c.ifaces = ifs;
    c.log = [](const std::string& s) { std::printf("    (streamer) %s\n", s.c_str()); };
    return c;
}

static void testSelectRules() {
    std::printf("A kiválasztás szabályai\n");
    Rig rig;
    tg::StreamerService svc(rig.queue, rig.local, fastConfig({}));
    const std::string id = tg::deviceIdFor("uuid:nincs-ilyen", 0xC0A80163u);
    CHECK(!svc.select(id, "", true), "távoli kliens: elutasítva");
    CHECK(!svc.select(id, "dsp", false), "\"dsp\" mód (B szakasz): elutasítva");
    CHECK(!svc.select("s12", "", false) && !svc.select("../x", "", false), "hibás azonosító: elutasítva");
    CHECK(!svc.active() && svc.targetId().empty() && contains(svc.targetJson(), "\"id\":\"\"") &&
              contains(svc.targetJson(), "\"status\":\"idle\"") && !contains(svc.targetJson(), "\"muted\""),
          "elutasítás után a cél változatlan: ez a gép");
    streamer::Device lms;
    lms.id = tg::deviceIdFor("", 0xC0A80164u);
    lms.name = "Csak LMS";
    svc.devicesFound({ lms });
    CHECK(!svc.select(lms.id, "file", false), "nem vezérelhető eszköz (nincs MediaRenderer): elutasítva");
    const uint64_t v0 = svc.version();
    CHECK(svc.select(id, "file", false) && svc.active() && rig.queue.redirected(), "ismeretlen, de érvényes azonosító: elfogadva");
    // interfész nélkül a munkaszál azonnal végez: a "connecting" már "error" lehet
    const std::string st0 = svc.status();
    CHECK(svc.version() != v0 && (st0 == "connecting" || st0 == "error"), "azonnal: connecting (a változásszámláló nő) (%s)", st0.c_str());
    CHECK(waitFor([&] { return svc.status() == "error"; }, 5000) && svc.error() == "not_found", "nem található: error / not_found");
    CHECK(svc.select("", "", false) && !svc.active() && !rig.queue.redirected(), "vissza a helyi gépre");
}

// ------------------------------------------------------------------------------------------------ önvezérlés

static bool selfReachable(uint32_t ip, int port) {
    std::string body;
    const std::string e = streamer::httpRequest(ip, static_cast<uint16_t>(port), "GET", "/description.xml", "", "", 1 << 20, 2000, body);
    return e.empty() || e == "status";
}

static void testSelfControl(const Iface& ifc, bool require) {
    std::printf("Önvezérlés: a streamer-cél a saját rendererünket vezérli (%s)\n", v4Text(ifc.ip).c_str());
    const std::string flac = readFile(kData + "/player_stereo44.flac");
    if (flac.empty()) { CHECK(false, "a tesztfájl hiányzik"); return; }
    // három különböző tartalmú tétel (a renderer letöltését bájtra ellenőrizzük)
    const fs::path dir = fs::temp_directory_path() / ("aq-streamer-target-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(dir, ec);
    Rig rig;
    std::map<std::string, std::string> bodies;
    for (const char* n : { "a", "b", "c" }) {
        std::string body = flac;
        body += std::string("AQTESZT-") + n;   // a FLAC vége utáni bájtok: a fájl más, a dekóder nem olvassa
        const std::string p = (dir / (std::string(n) + ".flac")).string();
        writeFile(p, body);
        rig.paths[n] = p;
        bodies[n] = body;
    }

    FakePlayer fp;
    Renderer rend(fp);
    UpnpServer server(rend);
    UpnpServer::Config sc;
    sc.name = "Streamer-cél teszt";
    sc.uuid = stableUuid("streamer-target-teszt");
    sc.port = 28740;   // az ideiglenes porttartományok alatt (lásd test_upnp)
    // A helyi háló valódi vezérlői az SSDP-hirdetésből felfedezik a teszt rendererét és feliratkoznak rá:
    // a renderer csak a saját címünket engedi be, így a feliratkozók száma a mieinké.
    sc.allow = { ifc.ip };
    std::string err;
    if (!server.start(sc, err)) { CHECK(false, "a renderer nem indul (%s)", err.c_str()); return; }
    if (!selfReachable(ifc.ip, server.port())) {
        std::printf("  (a teszt nem tud kapcsolódni a saját címére – a gép tűzfala? –, az önvezérlés kimarad)\n");
        CHECK(!require, "AQ_CP_REQUIRE_SELF=1: az önvezérlésnek futnia kell");
        return;
    }
    const std::string location = "http://" + v4Text(ifc.ip) + ":" + std::to_string(server.port()) + "/description.xml";

    streamer::Device dev;
    dev.udn = "uuid:" + sc.uuid;
    dev.ip = ifc.ip;
    dev.id = tg::deviceIdFor(dev.udn, ifc.ip);
    dev.name = sc.name;
    dev.rendererLocation = location;
    dev.addrs = { v4Text(ifc.ip) };
    dev.protocols = { { "upnp-renderer", server.port(), true } };

    tg::StreamerService svc(rig.queue, rig.local, fastConfig({ ifc }));

    // felderítés után: a formátumok (5.3) a kiválasztás előtt
    svc.devicesFound({ dev });
    const std::string sink = svc.sinkJson(dev.id);
    CHECK(contains(sink, "\"known\":true") && contains(sink, "audio/flac"), "felderítés után a \"sink\" ismert (GetProtocolInfo): %.80s", sink.c_str());

    // kiválasztás: azonnal visszatér, a kapcsolódás a háttérben
    const auto t0 = Clock::now();
    CHECK(svc.select(dev.id, "", false), "kiválasztás");
    const double selMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    CHECK(selMs < 200.0, "a kiválasztás nem vár a hálózatra (%.1f ms)", selMs);
    CHECK(waitFor([&] { return svc.status() == "idle"; }, 10000), "kapcsolódva: idle (%s %s)", svc.status().c_str(), svc.error().c_str());
    CHECK(waitFor([&] { return svc.capsReady(); }, 10000) && svc.sink().known, "a képességek a háttérből megjöttek");
    CHECK(svc.mediaServer().running() && svc.mediaServer().bindIp() == ifc.ip, "a médiakiszolgáló fut a streamer felé néző címen");
    CHECK(waitFor([&] { return server.subscriptions() == 2; }, 5000), "GENA-feliratkozás: AVTransport + RenderingControl");

    // a sor a streameren
    CHECK(rig.queue.play(rig.items({ "a", "b", "c" }), 0), "sor lejátszása (a, b, c)");
    const auto lastPath = [&] { return fp.lastOpenedPath(); };
    std::string why;
    CHECK(waitFor([&] { return fp.openedCount() >= 1; }, 15000) && waitSame(lastPath, bodies["a"], why),
          "a renderer a médiakiszolgálóról töltötte le az első tételt (%s)", why.c_str());
    CHECK(waitFor([&] { return svc.status() == "playing"; }, 10000), "állapot: playing");
    CHECK(svc.mediaServer().stats().audio >= 1, "a médiakiszolgáló hangfájlt szolgált ki (%llu)",
          static_cast<unsigned long long>(svc.mediaServer().stats().audio));
    CHECK(!rig.local.hasTrack() && rig.queue.currentIndex() == 0, "a helyi lejátszó nem szól; a sor indexe 0");
    media::Info mi = rig.queue.mediaInfo();
    CHECK(mi.available && mi.app == "Aqulify" && mi.title == "Szám a" && mi.playing && mi.canNext, "„most szól”: a sor tétele a streameren");
    const std::string tj = svc.targetJson();
    CHECK(contains(tj, "\"type\":\"streamer_target\"") && contains(tj, "\"id\":\"" + dev.id + "\"") && contains(tj, "\"name\":\"Streamer-cél teszt\"") &&
              contains(tj, "\"mode\":\"file\"") && contains(tj, "\"status\":\"playing\"") && contains(tj, "\"canSeek\":true") &&
              contains(tj, "\"gapless\":true") && contains(tj, "\"fixedVolume\":false") && contains(tj, "\"volume\":0.50") &&
              contains(tj, "\"posSec\":") && contains(tj, "\"durSec\":"),
          "streamer_target: %s", tj.c_str());

    // SetNext és szünetmentes átlépés
    uint64_t firstToken = fp.currentToken();
    std::string np;
    uint64_t nt = 0;
    why = "a renderer nem adta át a következőt";
    CHECK(waitFor([&] { return rend.nextFor(firstToken, np, nt); }, 15000) && waitSame([&] { return np; }, bodies["b"], why),
          "SetNextAVTransportURI: a renderer előre letöltötte a következőt (b: %s)", why.c_str());
    {
        std::lock_guard<std::mutex> lk(fp.m);
        fp.token = nt;   // a lejátszó szünetmentesen átlépett
        fp.pos = 0;
    }
    CHECK(waitFor([&] { return rig.queue.currentIndex() == 1; }, 10000), "az átlépés után a sor indexe 1 (eseményből)");
    CHECK(waitFor([&] { return rig.queue.mediaInfo().title == "Szám b"; }, 3000), "„most szól”: b");

    // szünet, folytatás, tekerés, hangerő
    rig.queue.command("pause", 0);
    CHECK(waitFor([&] { return fp.state() == PlayerPort::St::Paused && svc.status() == "paused"; }, 5000), "szünet: a renderer áll, állapot paused");
    rig.queue.command("toggle", 0);
    CHECK(waitFor([&] { return fp.state() == PlayerPort::St::Playing && svc.status() == "playing"; }, 5000), "folytatás (toggle)");
    rig.queue.command("seek", 3.0);
    CHECK(waitFor([&] { std::lock_guard<std::mutex> lk(fp.m); return fp.lastSeek == 3.0; }, 5000), "tekerés: Seek 3 s");
    CHECK(svc.setVolume(0.3, -1), "hangerő: a streamerre megy");
    CHECK(waitFor([&] { std::lock_guard<std::mutex> lk(fp.m); return fp.vol == 30; }, 5000) && contains(svc.targetJson(), "\"volume\":0.30"),
          "SetVolume 30, streamer_target volume 0.30");
    CHECK(contains(svc.targetJson(), "\"muted\":false"), "streamer_target.muted: a streamertől olvasott állapot (nincs némítva)");
    CHECK(svc.setVolume(-1, 1) && waitFor([&] { std::lock_guard<std::mutex> lk(fp.m); return fp.mute == 1; }, 5000), "némítás");
    CHECK(waitFor([&] { return contains(svc.targetJson(), "\"muted\":true"); }, 5000), "streamer_target.muted a nyugta után true");
    CHECK(svc.setVolume(-1, 0) && waitFor([&] { return contains(svc.targetJson(), "\"muted\":false"); }, 5000), "némítás ki: muted false");
    CHECK(svc.mediaCommand("next", 0), "\"media\" next: a sor lép");
    why = "a sor indexe nem lett 2";
    CHECK(waitFor([&] { return rig.queue.currentIndex() == 2; }, 15000) && waitSame(lastPath, bodies["c"], why),
          "következő: c a streameren, index 2 (%s)", why.c_str());

    // átvétel: másik vezérlő küld zenét
    std::unique_ptr<cp::RendererClient> other;
    CHECK(cp::connectRenderer(location, ifc.ip, other).empty() && other, "másik vezérlő kapcsolódik");
    if (other) {
        // a streamer saját oldalán (itt: másik vezérlőből) állított némítás eseményből látszik
        CHECK(other->setMute(true).ok() && waitFor([&] { return contains(svc.targetJson(), "\"muted\":true"); }, 5000),
              "másik vezérlő némít: streamer_target.muted true");
        CHECK(other->setMute(false).ok() && waitFor([&] { return contains(svc.targetJson(), "\"muted\":false"); }, 5000),
              "és vissza: muted false");
        cp::DidlTrack t;
        t.title = "Idegen";
        t.url = "http://" + v4Text(ifc.ip) + ":" + std::to_string(server.port()) + "/idegen.flac";
        t.protocolInfo = cp::protocolInfoFor("audio/flac");
        const cp::Result r = other->setAVTransportURI(t.url, cp::buildDidl(t));
        CHECK(r.ok(), "a másik vezérlő SetAVTransportURI-t küld (%s %d)", r.err.c_str(), r.upnp);
        CHECK(waitFor([&] { return svc.status() == "taken"; }, 5000), "állapot: taken");
        CHECK(!svc.hasTrack() && !rig.queue.mediaInfo().playing, "a sor nem szól a streameren");
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        cp::MediaInfo m2;
        CHECK(other->getMediaInfo(m2).ok() && m2.currentUri == t.url, "a motor nem harcol: a streamer címe 1 s múlva is az idegené");
    }
    rig.queue.command("play", 0);   // a felhasználó visszaveszi
    why = "nem szól újra / nem nyitott új fájlt";
    CHECK(waitFor([&] { return svc.status() == "playing" && fp.openedCount() >= 3; }, 15000) && waitSame(lastPath, bodies["c"], why),
          "a lejátszás gomb visszaveszi: a sor tétele újra a streameren (c: %s)", why.c_str());
    rig.queue.command("stop", 0);
    CHECK(waitFor([&] { return fp.state() == PlayerPort::St::Idle && svc.status() == "stopped"; }, 5000), "leállítás: a renderer áll, stopped");

    // vissza a helyi gépre, majd a helyi lejátszás átvitele a streamerre
    CHECK(svc.select("", "", false) && !rig.queue.redirected(), "vissza a helyi gépre");
    CHECK(waitFor([&] { return !svc.mediaServer().running(); }, 5000) && waitFor([&] { return server.subscriptions() == 0; }, 5000),
          "a médiakiszolgáló leállt, a feliratkozások megszűntek");
    CHECK(!rig.local.hasTrack(), "a helyi lejátszás magától nem indult el");
    CHECK(rig.queue.play(rig.items({ "a", "b", "c" }), 1) && waitFor([&] { return rig.local.isPlaying(); }, 5000), "helyi lejátszás (b)");
    const size_t opened0 = fp.openedCount();
    CHECK(svc.select(dev.id, "", false), "kiválasztás szólás közben");
    why = "a streamer nem nyitott új fájlt";
    CHECK(waitFor([&] { return fp.openedCount() > opened0; }, 15000) && waitSame(lastPath, bodies["b"], why) && !rig.local.hasTrack(),
          "a szóló tétel (b) a streameren folytatódik, a helyi lejátszó leállt (%s)", why.c_str());
    CHECK(waitFor([&] { return svc.status() == "playing" && rig.queue.currentIndex() == 1; }, 10000), "playing, index 1");

    // a streamer eltűnik: újrapróba, majd "unreachable"
    server.stop();
    CHECK(waitFor([&] { return svc.status() == "connecting"; }, 5000), "a streamer nem válaszol: connecting (újrapróba)");
    CHECK(waitFor([&] { return svc.status() == "error"; }, 15000) && svc.error() == "unreachable", "az idő után: error / unreachable (%s)",
          svc.error().c_str());
    CHECK(!svc.mediaServer().running() && !rig.local.hasTrack() && rig.queue.size() == 3, "a sor megmaradt, a helyi lejátszás nem indult el");

    // újra megjelenik, új porton (ugyanaz az UDN): a felhasználó újra kiválasztja -> SSDP-keresés
    UpnpServer::Config sc2 = sc;
    sc2.port = 28760;
    sc2.allow = { ifc.ip };
    CHECK(server.start(sc2, err) && server.port() != 0, "a renderer újra elindul a %d porton", server.port());
    streamer::Findings f;
    std::vector<std::string> sts = { dev.udn };
    // a válasz MX = 1 miatt legfeljebb 1 s-ot késhet, és az újraindult hirdető is most csatlakozik a csoporthoz
    std::map<std::string, streamer::SsdpLocation> locs;
    for (int i = 0; i < 3 && locs.empty(); ++i) locs = streamer::ssdpSearch({ ifc }, 2500, nullptr, &sts);
    f.ssdp = streamer::fetchDescriptions(locs);
    const size_t merged = streamer::mergeFindings(f, {}).size();
    std::printf("  (UDN-keresés: %zu válaszcím, %zu leírás, %zu eszköz)\n", locs.size(), f.ssdp.size(), merged);
    const bool ssdpWorks = merged > 0;
    if (!ssdpWorks) {
        std::printf("  (ebben a környezetben a saját SSDP-válasz nem érkezik meg – multicast –, az UDN-keresés ellenőrzése kimarad)\n");
    } else {
        CHECK(svc.select(dev.id, "", false), "újra kiválasztva (ugyanaz az azonosító: új próba)");
        CHECK(waitFor([&] { return svc.status() == "idle" || svc.status() == "playing"; }, 15000),
              "az UDN-keresés megtalálta az új porton (%s %s)", svc.status().c_str(), svc.error().c_str());
        rig.queue.command("play", 0);
        CHECK(waitFor([&] { return svc.status() == "playing"; }, 15000), "a sor tétele újra szól");
    }
    CHECK(svc.select("", "", false), "vissza a helyi gépre");
    server.stop();
    fs::remove_all(dir, ec);
}

// ------------------------------------------------------------------------------------------------ "no_fetch"

/**
 * A renderer "szól"-t mond, de a motor fájlját nem kéri: a renderer letöltését egy másik kiszolgálóra irányítjuk,
 * így PLAYING lesz, a streamer-cél médiakiszolgálójára pedig nem jön kérés. A "no_fetch" hibának meg kell maradnia.
 */
static void testNoFetch(const Iface& ifc) {
    std::printf("Fájlkérés nélkül „szól”: a \"no_fetch\" hiba megmarad\n");
    const std::string src = kData + "/player_stereo44.flac";
    if (readFile(src).empty()) { CHECK(false, "a tesztfájl hiányzik"); return; }
    Rig rig;
    rig.paths["a"] = src;
    rig.paths["b"] = src;

    ms::MediaServer decoy;
    ms::MediaServer::Config dc;
    dc.bindIp = ifc.ip;
    dc.peer = ifc.ip;
    dc.port = 0;
    std::string err;
    if (!decoy.start(dc, err)) { CHECK(false, "a másik kiszolgáló nem indul (%s)", err.c_str()); return; }
    ms::MediaServer::Item item;
    item.path = src;
    const int decoyId = decoy.publish(item, &err);
    if (!decoyId) { CHECK(false, "a másik kiszolgáló nem teszi közzé a fájlt (%s)", err.c_str()); return; }

    std::atomic<bool> redirect{ true };
    std::mutex cfgM;
    HttpTrack::Config original;   // az utolsó átirányított kérés: a streamer-cél kiszolgálójának címe
    FakePlayer fp;
    Renderer rend(fp, [&](const HttpTrack::Config& c) {
        HttpTrack::Config x = c;
        if (redirect.load()) {
            std::lock_guard<std::mutex> lk(cfgM);
            original = c;
            x.url = decoy.mediaUrl(decoyId);
        }
        return HttpTrack::start(x);
    });
    UpnpServer server(rend);
    UpnpServer::Config sc;
    sc.name = "Nem tölt le";
    sc.uuid = stableUuid("streamer-nofetch-teszt");
    sc.port = 28720;
    sc.allow = { ifc.ip };
    if (!server.start(sc, err)) { CHECK(false, "a renderer nem indul (%s)", err.c_str()); return; }
    if (!selfReachable(ifc.ip, server.port())) {
        std::printf("  (a teszt nem tud kapcsolódni a saját címére, a \"no_fetch\" teszt kimarad)\n");
        return;
    }

    streamer::Device dev;
    dev.udn = "uuid:" + sc.uuid;
    dev.ip = ifc.ip;
    dev.id = tg::deviceIdFor(dev.udn, ifc.ip);
    dev.name = sc.name;
    dev.rendererLocation = "http://" + v4Text(ifc.ip) + ":" + std::to_string(server.port()) + "/description.xml";
    dev.addrs = { v4Text(ifc.ip) };
    dev.protocols = { { "upnp-renderer", server.port(), true } };

    tg::StreamerService::Config cfg = fastConfig({ ifc });
    cfg.mediaPort = 28790;
    cfg.fetchTimeoutMs = 2000;
    tg::StreamerService svc(rig.queue, rig.local, cfg);
    svc.devicesFound({ dev });
    CHECK(svc.select(dev.id, "", false) && waitFor([&] { return svc.status() == "idle"; }, 10000), "kiválasztva: idle (%s)",
          svc.status().c_str());
    CHECK(rig.queue.play(rig.items({ "a", "b" }), 0), "sor lejátszása (a, b)");
    CHECK(waitFor([&] { return fp.state() == PlayerPort::St::Playing; }, 10000), "a renderer „szól” (a másik címről töltött)");
    CHECK(waitFor([&] { return svc.error() == "no_fetch"; }, 10000), "hiba: no_fetch (%s %s)", svc.status().c_str(),
          svc.error().c_str());

    // a renderer tovább is PLAYING-et mond (esemény és lekérdezés): a hiba nem tűnhet el
    const auto stays = [&](int ms) {
        const auto end = Clock::now() + std::chrono::milliseconds(ms);
        while (Clock::now() < end) {
            if (svc.status() != "error" || svc.error() != "no_fetch") return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return true;
    };
    CHECK(stays(2000), "2 s múlva is error / no_fetch (%s %s)", svc.status().c_str(), svc.error().c_str());
    CHECK(fp.state() == PlayerPort::St::Playing && contains(svc.targetJson(), "\"error\":\"no_fetch\""), "streamer_target: no_fetch");

    // a renderer később mégis kéri a fájlt (pl. kinyílt a tűzfal): a hiba megszűnik
    HttpTrack::Config c;
    {
        std::lock_guard<std::mutex> lk(cfgM);
        c = original;
    }
    auto late = HttpTrack::start(c);
    CHECK(late->wait(10000) && late->state() == HttpTrack::State::Ready, "késői letöltés a streamer-cél kiszolgálójáról");
    CHECK(waitFor([&] { return svc.status() == "playing" && svc.error().empty(); }, 10000), "utána: playing (%s %s)",
          svc.status().c_str(), svc.error().c_str());

    // új tétel, amelyet rendesen kér: nincs hiba
    redirect = false;
    CHECK(svc.mediaCommand("next", 0), "következő tétel");
    CHECK(waitFor([&] { return rig.queue.currentIndex() == 1 && svc.status() == "playing"; }, 15000), "b szól (%s %s)",
          svc.status().c_str(), svc.error().c_str());
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    CHECK(svc.status() == "playing" && svc.error().empty(), "a letöltés-időkorlát után is playing (%s %s)", svc.status().c_str(),
          svc.error().c_str());

    CHECK(svc.select("", "", false), "vissza a helyi gépre");
    server.stop();
    decoy.stop();
}

// ------------------------------------------------------------------------------------------------ újraválasztás, átugrás

/** A streamer_target "skipped" mezőjének egy száma (seq, count); -1: nincs ilyen mező. */
static int skippedNum(const std::string& tj, const char* key) {
    const size_t s = tj.find("\"skipped\":{");
    if (s == std::string::npos) return -1;
    const std::string k = std::string("\"") + key + "\":";
    const size_t p = tj.find(k, s);
    return p == std::string::npos ? -1 : std::atoi(tj.c_str() + p + k.size());
}

/**
 * Két korábbi hiba:
 *  - hiba után ugyanannak a streamernek az újraválasztása "connecting"-ben ragadt (a betöltött tétel nem indult újra);
 *  - a nem fogadott tételt a motor jelzés nélkül ugrotta át: most a "skipped" mező nevezi meg.
 */
static void testRetryAndSkip(const Iface& ifc) {
    std::printf("Újraválasztás hiba után; az átugrott tétel jelzése (\"skipped\")\n");
    const std::string src = kData + "/player_stereo44.flac";
    const std::string flac = readFile(src);
    if (flac.empty()) { CHECK(false, "a tesztfájl hiányzik"); return; }
    const fs::path dir = fs::temp_directory_path() / ("aq-streamer-skip-" + std::to_string(Clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(dir, ec);
    Rig rig;
    rig.paths["a"] = rig.paths["b"] = src;
    for (const char* n : { "x", "y" }) {   // a renderer Sink-listájában nincs audio/x-ape
        const std::string p = (dir / (std::string(n) + ".ape")).string();
        writeFile(p, flac);
        rig.paths[n] = p;
    }

    ms::MediaServer decoy;   // ide irányítjuk a renderer letöltését, hogy "no_fetch" legyen (mint fent)
    ms::MediaServer::Config dc;
    dc.bindIp = ifc.ip;
    dc.peer = ifc.ip;
    dc.port = 0;
    std::string err;
    if (!decoy.start(dc, err)) { CHECK(false, "a másik kiszolgáló nem indul (%s)", err.c_str()); return; }
    ms::MediaServer::Item item;
    item.path = src;
    const int decoyId = decoy.publish(item, &err);
    std::atomic<bool> redirect{ true };
    FakePlayer fp;
    Renderer rend(fp, [&](const HttpTrack::Config& c) {
        HttpTrack::Config x = c;
        if (redirect.load()) x.url = decoy.mediaUrl(decoyId);
        return HttpTrack::start(x);
    });
    UpnpServer server(rend);
    UpnpServer::Config sc;
    sc.name = "Újra és átugrás";
    sc.uuid = stableUuid("streamer-skip-teszt");
    sc.port = 28700;
    sc.allow = { ifc.ip };
    if (!server.start(sc, err)) { CHECK(false, "a renderer nem indul (%s)", err.c_str()); return; }
    if (!selfReachable(ifc.ip, server.port())) {
        std::printf("  (a teszt nem tud kapcsolódni a saját címére, ez a teszt kimarad)\n");
        return;
    }
    streamer::Device dev;
    dev.udn = "uuid:" + sc.uuid;
    dev.ip = ifc.ip;
    dev.id = tg::deviceIdFor(dev.udn, ifc.ip);
    dev.name = sc.name;
    dev.rendererLocation = "http://" + v4Text(ifc.ip) + ":" + std::to_string(server.port()) + "/description.xml";
    dev.addrs = { v4Text(ifc.ip) };
    dev.protocols = { { "upnp-renderer", server.port(), true } };

    tg::StreamerService::Config cfg = fastConfig({ ifc });
    cfg.mediaPort = 28800;
    cfg.fetchTimeoutMs = 2000;
    tg::StreamerService svc(rig.queue, rig.local, cfg);
    svc.devicesFound({ dev });
    CHECK(svc.select(dev.id, "", false) && waitFor([&] { return svc.status() == "idle" && svc.capsReady(); }, 10000),
          "kiválasztva: idle (%s)", svc.status().c_str());

    // 1. hiba után ugyanaz a streamer újra
    CHECK(rig.queue.play(rig.items({ "a", "b" }), 0) && waitFor([&] { return svc.error() == "no_fetch"; }, 15000),
          "hiba betöltött tétellel: no_fetch (%s %s)", svc.status().c_str(), svc.error().c_str());
    redirect = false;   // most már kérné a fájlt
    const size_t opened0 = fp.openedCount();
    CHECK(svc.select(dev.id, "file", false), "ugyanaz a streamer újra kiválasztva");
    CHECK(waitFor([&] { return svc.status() == "playing" && svc.error().empty(); }, 15000),
          "nem ragad \"connecting\"-ben: a betöltött tétel újraindul (%s %s)", svc.status().c_str(), svc.error().c_str());
    CHECK(waitFor([&] { return svc.mediaServer().stats().audio > 0 && fp.openedCount() > opened0; }, 10000) && rig.queue.currentIndex() == 0,
          "a renderer a mi címünkről töltötte le, a sor indexe 0");
    CHECK(skippedNum(svc.targetJson(), "seq") == -1, "átugrás nélkül nincs \"skipped\" mező");

    // 2. a sorból indított, nem fogadott tételek (x, y): a következő (a) szól
    CHECK(rig.queue.play(rig.items({ "x", "y", "a", "x", "b", "nincs", "y" }), 0) &&
              waitFor([&] { return svc.status() == "playing" && rig.queue.currentIndex() == 2; }, 15000),
          "a nem fogadott x és y után az a szól (%s)", svc.status().c_str());
    std::string tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 2 && skippedNum(tj, "count") == 2 && contains(tj, "\"reason\":\"format\"") &&
              contains(tj, "\"title\":\"Szám y\""),
          "skipped: 2 tétel, az utolsó címe y (%s)", tj.c_str());

    // 3. a szám végén a következő (x) nem fogadott: b szól
    const auto endTrack = [&] {
        // a Play utáni 4 s-ban a STOPPED még nem a szám vége (streamer_bridge.hpp, quietUntil)
        std::this_thread::sleep_for(std::chrono::milliseconds(4200));
        { std::lock_guard<std::mutex> lk(fp.m); fp.pos = 599.0; }
        waitFor([&] { return svc.position() > 598.0; }, 5000);
        std::lock_guard<std::mutex> lk(fp.m);
        fp.st = PlayerPort::St::Idle;
        fp.token = 0;
    };
    endTrack();
    CHECK(waitFor([&] { return svc.status() == "playing" && rig.queue.currentIndex() == 4; }, 15000), "a vége után x kimarad, b szól (%d)",
          rig.queue.currentIndex());
    tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 3 && skippedNum(tj, "count") == 1 && contains(tj, "\"title\":\"Szám x\""), "skipped: x, új sorozat (%s)",
          tj.c_str());

    // 4. a sor végén csak nem indítható tétel maradt: leáll, és ezt is jelzi
    endTrack();
    CHECK(waitFor([&] { return svc.status() == "stopped"; }, 10000) && !svc.hasTrack(), "nincs több lejátszható: stopped (%s)",
          svc.status().c_str());
    tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 5 && skippedNum(tj, "count") == 2 && contains(tj, "\"title\":\"Szám y\""), "skipped: az utolsó kettő (%s)",
          tj.c_str());

    // 5. nem található fájl: "file"; a cím idézőjellel is érvényes JSON
    auto its = rig.items({ "nincs", "a" });
    its[0].title = "Egy \"idézett\" cím";
    CHECK(rig.queue.play(its, 0) && waitFor([&] { return svc.status() == "playing"; }, 15000), "a nem található után az a szól");
    tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 6 && contains(tj, "\"reason\":\"file\"") && contains(tj, "\"title\":\"Egy \\\"idézett\\\" cím\""),
          "skipped: file (%s)", tj.c_str());

    // 6. két gyors indítás egymás után: a count az utolsó indításé, akkor is, ha az első meg sem szólalt
    CHECK(rig.queue.play(rig.items({ "x", "y", "a" }), 0) && rig.queue.play(rig.items({ "x", "a" }), 0), "két gyors indítás");
    tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 9 && skippedNum(tj, "count") == 1, "skipped: a második indítás egy tétele (%s)", tj.c_str());

    // 7. egy fájlba mentett lemez (CUE) számai: saját okkal maradnak ki, akkor is, ha semmi nem indítható
    rig.paths["c1"] = (dir / "l.cue").string() + "#1";
    rig.paths["c2"] = (dir / "l.flac").string() + "#2";
    CHECK(rig.queue.play(rig.items({ "c1", "a" }), 0), "a CUE-szám után az a szól");
    tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 10 && skippedNum(tj, "count") == 1 && contains(tj, "\"reason\":\"cue\"") && contains(tj, "\"title\":\"Szám c1\""),
          "skipped: cue (%s)", tj.c_str());
    CHECK(!rig.queue.play(rig.items({ "c1", "c2" }), 0), "csupa CUE-szám: nem indul semmi");
    tj = svc.targetJson();
    CHECK(skippedNum(tj, "seq") == 11 && skippedNum(tj, "count") == 2 && contains(tj, "\"reason\":\"cue\""), "az ok ekkor is látszik (%s)", tj.c_str());

    CHECK(svc.select("", "", false) && skippedNum(svc.targetJson(), "seq") == -1, "ezen a gépen nincs \"skipped\" mező");
    server.stop();
    decoy.stop();
    fs::remove_all(dir, ec);
}

/**
 * A szám végén a renderer pozíciója már 0, amikor a "leállt" esemény még úton van (kb. 200 ms-os ablak): a lekérdezés
 * ekkor is a szám végét lássa, ne leállítást. A szándékos leállítás viszont nem léptet.
 */
static void testEndRace(const Iface& ifc) {
    std::printf("A szám vége, ha a pozíció a leállás előtt visszaugrik; szándékos leállítás\n");
    const std::string src = kData + "/player_stereo44.flac";
    Rig rig;
    rig.paths["a"] = rig.paths["b"] = rig.paths["c"] = src;
    FakePlayer fp;
    Renderer rend(fp, [&](const HttpTrack::Config& c) { return HttpTrack::start(c); });
    UpnpServer server(rend);
    UpnpServer::Config sc;
    sc.name = "Szám vége";
    sc.uuid = stableUuid("streamer-end-teszt");
    sc.port = 28720;
    sc.allow = { ifc.ip };
    std::string err;
    if (!server.start(sc, err)) { CHECK(false, "a renderer nem indul (%s)", err.c_str()); return; }
    if (!selfReachable(ifc.ip, server.port())) {
        std::printf("  (a teszt nem tud kapcsolódni a saját címére, ez a teszt kimarad)\n");
        return;
    }
    streamer::Device dev;
    dev.udn = "uuid:" + sc.uuid;
    dev.ip = ifc.ip;
    dev.id = tg::deviceIdFor(dev.udn, ifc.ip);
    dev.name = sc.name;
    dev.rendererLocation = "http://" + v4Text(ifc.ip) + ":" + std::to_string(server.port()) + "/description.xml";
    dev.addrs = { v4Text(ifc.ip) };
    dev.protocols = { { "upnp-renderer", server.port(), true } };
    tg::StreamerService::Config cfg = fastConfig({ ifc });
    cfg.mediaPort = 28820;
    tg::StreamerService svc(rig.queue, rig.local, cfg);
    svc.devicesFound({ dev });
    CHECK(svc.select(dev.id, "", false) && waitFor([&] { return svc.status() == "idle" && svc.capsReady(); }, 10000),
          "kiválasztva: idle (%s)", svc.status().c_str());

    const auto playAt = [&](int index) {
        return rig.queue.play(rig.items({ "a", "b", "c" }), index) &&
               waitFor([&] { return svc.status() == "playing" && rig.queue.currentIndex() == index; }, 15000);
    };
    // a Play utáni 4 s-ban a STOPPED még nem a szám vége (quietUntil)
    const auto position = [&](double sec) {
        { std::lock_guard<std::mutex> lk(fp.m); fp.pos = sec; }
        return waitFor([&] { return std::fabs(svc.position() - sec) < 1.5; }, 5000);
    };
    const auto rendererStops = [&] {
        std::lock_guard<std::mutex> lk(fp.m);
        fp.st = PlayerPort::St::Idle;
        fp.token = 0;
    };

    // 1. 599 s -> 0 s (a renderer még PLAYING) -> STOPPED: a következő szám szól
    CHECK(playAt(0), "az a szól");
    std::this_thread::sleep_for(std::chrono::milliseconds(4200));
    CHECK(position(599.0) && position(0.0) && svc.status() == "playing", "a pozíció 599-ről 0-ra ugrik, még szól");
    rendererStops();
    CHECK(waitFor([&] { return svc.status() == "playing" && rig.queue.currentIndex() == 1; }, 10000), "a szám vége: b szól (%d, %s)",
          rig.queue.currentIndex(), svc.status().c_str());

    const auto staysStopped = [&](int index) {
        const bool stopped = waitFor([&] { return svc.status() == "stopped"; }, 5000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        return stopped && svc.status() == "stopped" && rig.queue.currentIndex() == index;
    };
    // 2. a renderer leállítása a szám közepén: nem lép tovább
    CHECK(playAt(0), "az a szól");
    std::this_thread::sleep_for(std::chrono::milliseconds(4200));
    CHECK(position(300.0), "300 s-nál");
    rendererStops();
    CHECK(staysStopped(0), "leállítás a szám közepén: nem lép tovább (%d, %s)", rig.queue.currentIndex(), svc.status().c_str());

    // 3. az elejére tekerés a szám közepéről, majd leállítás a rendereren: nem lép tovább
    CHECK(playAt(0), "az a szól");
    std::this_thread::sleep_for(std::chrono::milliseconds(4200));
    CHECK(position(300.0) && position(0.0), "300 s-ról az elejére");
    rendererStops();
    CHECK(staysStopped(0), "az elejére tekerés után leállítva: nem lép tovább (%d, %s)", rig.queue.currentIndex(), svc.status().c_str());

    // 4. saját Leállítás a szám végén, a visszaugrott pozíció után: nem lép tovább
    CHECK(playAt(0), "az a szól");
    std::this_thread::sleep_for(std::chrono::milliseconds(4200));
    CHECK(position(599.0) && position(0.0), "a pozíció 599-ről 0-ra ugrik");
    svc.command("stop", 0.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    CHECK(svc.status() != "playing" && svc.status() != "connecting" && rig.queue.currentIndex() == 0,
          "saját Leállítás a szám végén: nem lép tovább (%d, %s)", rig.queue.currentIndex(), svc.status().c_str());

    CHECK(svc.select("", "", false), "vissza a helyi gépre");
    server.stop();
}

int main() {
    net::startup();
    const bool require = std::getenv("AQ_CP_REQUIRE_SELF") && std::string(std::getenv("AQ_CP_REQUIRE_SELF")) == "1";
    testPure();
    testSelectRules();
    const auto ifs = privateIfaces();
    if (ifs.empty()) {
        std::printf("(nincs magánhálózati cím: az önvezérlés kimarad)\n");
        CHECK(!require, "AQ_CP_REQUIRE_SELF=1: az önvezérlésnek futnia kell");
    } else {
        testSelfControl(ifs.front(), require);
        testNoFetch(ifs.front());
        testRetryAndSkip(ifs.front());
        testEndRace(ifs.front());
    }
    net::cleanup();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nMINDEN TESZT SIKERES\n", g_fail);
    return g_fail ? 1 : 0;
}
