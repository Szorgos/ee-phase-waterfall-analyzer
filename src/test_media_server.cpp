// A streamer-médiakiszolgáló (streamer-lejátszás, 2. fázis, 2. lépés) tesztje, a valódi kódra (upnp_media_server.hpp):
//  - a tiszta részek: Range (RFC 7233: érvényes, túlnyúló, nem teljesíthető, hibás = figyelmen kívül), az út bontása
//    (token, sorszám, kiterjesztés; %2e%2e, .., //, \ = 400), a kérésfej szigorú bontása, MIME, token;
//  - a kiszolgáló valódi socketen, a gép magánhálózati címén: GET / HEAD, a fájl bájtonként egyezik (Range-darabokban
//    is), DLNA-fejlécek, borító, keep-alive; rossz és hiányzó token, ismeretlen sorszám, %2e%2e, túl hosszú fejléc,
//    túl sok fejlécsor, hibás Range, törzs GET-ben, tiltott metódus, NOTIFY-végpont; idegen cím (nem a kiválasztott
//    streamer): bontás válasz nélkül, naplózva, token nélkül; kapcsolatkorlát, lassú fejléc, nem olvasó kliens,
//    leállítás letöltés közben, foglalt port.
//    AQ_CP_REQUIRE_SELF=1: ha a gépnek nincs magáncíme (vagy a tűzfal tiltja), az hiba (a CI így futtatja).
//
// Kiszolgáló mód az élő próbához (tests/live/media_server_live.py):
//   test_media_server --serve <fájl> [--peer self|other|<ip>] [--port N] [--cover <kép>]
// Kiírja a címeket egy JSON-sorban, a szabványos bemenet lezárásáig szolgál ki, a végén a számlálókat (JSON).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "net_compat.hpp"
#include "upnp_control.hpp"
#include "upnp_media_server.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::upnp;
namespace ms = ee_analyzer::upnp::ms;
using Clock = std::chrono::steady_clock;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); std::fflush(stdout); } while (0)

static const std::string kData = std::getenv("AQ_TEST_DATA_DIR") ? std::getenv("AQ_TEST_DATA_DIR") : AQ_TEST_DATA_DIR;

static std::filesystem::path u8p(const std::string& p) {
#if defined(__cpp_char8_t)
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(p.data()), p.size()));
#else
    return std::filesystem::u8path(p);
#endif
}
static std::string u8s(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}
static std::string readFile(const std::string& p) {
    std::ifstream f(u8p(p), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static bool contains(const std::string& s, const std::string& t) { return s.find(t) != std::string::npos; }
static bool waitFor(const std::function<bool()>& f, int ms) {
    const auto end = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < end) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return f();
}

// ------------------------------------------------------------------------------------------------ tiszta részek

static void testRange() {
    std::printf("Range (RFC 7233)\n");
    ms::ByteRange b;
    using K = ms::RangeKind;
    CHECK(ms::parseRange("", 1000, b) == K::Full, "nincs Range: teljes");
    CHECK(ms::parseRange("bytes=0-99", 1000, b) == K::Partial && b.first == 0 && b.last == 99, "0-99");
    CHECK(ms::parseRange("bytes=100-", 1000, b) == K::Partial && b.first == 100 && b.last == 999, "100-");
    CHECK(ms::parseRange("bytes=-100", 1000, b) == K::Partial && b.first == 900 && b.last == 999, "-100 (utolsó 100)");
    CHECK(ms::parseRange("bytes=-5000", 1000, b) == K::Partial && b.first == 0 && b.last == 999, "-5000: az egész");
    CHECK(ms::parseRange("bytes=990-5000", 1000, b) == K::Partial && b.first == 990 && b.last == 999, "túlnyúló vég levágva");
    CHECK(ms::parseRange("bytes=999-999", 1000, b) == K::Partial && b.first == 999 && b.last == 999, "utolsó bájt");
    CHECK(ms::parseRange(" Bytes = 5 - 9 ", 1000, b) == K::Partial && b.first == 5 && b.last == 9, "szóközök, nagybetűs egység");
    CHECK(ms::parseRange("bytes=1000-", 1000, b) == K::Unsatisfiable, "a méretnél kezdődő: 416");
    CHECK(ms::parseRange("bytes=5000-6000", 1000, b) == K::Unsatisfiable, "a méret után: 416");
    CHECK(ms::parseRange("bytes=-0", 1000, b) == K::Unsatisfiable, "-0: 416");
    CHECK(ms::parseRange("bytes=0-", 0, b) == K::Unsatisfiable, "üres fájl: 416");
    // szintaktikailag hibás vagy nem támogatott: figyelmen kívül (teljes fájl)
    CHECK(ms::parseRange("bytes=abc", 1000, b) == K::Full, "bytes=abc: figyelmen kívül");
    CHECK(ms::parseRange("bytes=5-3", 1000, b) == K::Full, "fordított (5-3): figyelmen kívül");
    CHECK(ms::parseRange("bytes=-", 1000, b) == K::Full, "bytes=-: figyelmen kívül");
    CHECK(ms::parseRange("bytes=0-1,5-6", 1000, b) == K::Full, "több tartomány: teljes");
    CHECK(ms::parseRange("items=0-5", 1000, b) == K::Full, "ismeretlen egység: teljes");
    CHECK(ms::parseRange("bytes 0-5", 1000, b) == K::Full, "= nélkül: teljes");
    CHECK(ms::parseRange("bytes=+5-9", 1000, b) == K::Full && ms::parseRange("bytes=0x1-9", 1000, b) == K::Full, "előjel, hexa: figyelmen kívül");
    CHECK(ms::parseRange("bytes=99999999999999999999-", 1000, b) == K::Full, "túlcsorduló szám: figyelmen kívül");
    CHECK(ms::parseRange("bytes=0-18446744073709551615", 1000, b) == K::Full, "20 jegyű vég: figyelmen kívül (nincs túlcsordulás)");
    CHECK(ms::parseRange("bytes=0-999999999999999999", 1000, b) == K::Partial && b.last == 999, "18 jegyű vég: levágva");
}

static void testRoute() {
    std::printf("Az út bontása\n");
    const std::string tok = "0123456789abcdef0123456789abcdef";
    ms::Route r;
    CHECK(ms::parseRoute("/m/" + tok + "/12.flac", r) == 0 && r.kind == 'm' && r.token == tok && r.id == 12 && r.ext == "flac", "hang");
    CHECK(ms::parseRoute("/c/" + tok + "/3.jpg", r) == 0 && r.kind == 'c' && r.id == 3 && r.ext == "jpg", "borító");
    CHECK(ms::parseRoute("/e/" + tok + "/avt", r) == 0 && r.kind == 'e' && r.key == "avt", "esemény");
    // tiltott karakter vagy szerkezet: 400
    const std::vector<std::string> bad = { "/m/" + tok + "/%2e%2e/%2e%2e/etc/passwd", "/m/" + tok + "/..%2f1.flac", "/m/%2e%2e/1.flac",
                                           "/m/" + tok + "/../1.flac", "/m/" + tok + "/1..flac", "/m/" + tok + "\\1.flac",
                                           "//m/" + tok + "/1.flac", "/m/" + tok + "/1.fl ac", "/m/" + tok + "/1.flac\x01",
                                           "/m/" + tok + "/%31.flac", "m/" + tok + "/1.flac", std::string("/") + std::string(300, 'a') };
    for (const auto& p : bad) CHECK(ms::parseRoute(p, r) == 400, "400: %.60s", p.c_str());
    // ismeretlen út: 404
    const std::vector<std::string> unknown = { "/", "/m/1.flac", "/m/" + tok, "/m/" + tok + "/", "/m/0123/1.flac",
                                               "/m/0123456789ABCDEF0123456789ABCDEF/1.flac", "/m/" + tok + "0/1.flac",
                                               "/x/" + tok + "/1.flac", "/m/" + tok + "/a/1.flac", "/m/" + tok + "/1",
                                               "/m/" + tok + "/01.flac", "/m/" + tok + "/x.flac", "/m/" + tok + "/1.flacxx",
                                               "/m/" + tok + "/1234567890.flac", "/m/" + tok + "/.flac", "/e/" + tok + "/AVT",
                                               "/e/" + tok + "/toolongkey", "/description.xml" };
    for (const auto& p : unknown) CHECK(ms::parseRoute(p, r) == 404, "404: %.60s", p.c_str());
}

static void testRequestParse() {
    std::printf("A kérésfej bontása\n");
    ms::Request q;
    CHECK(ms::parseRequest("GET /m/x HTTP/1.1\r\nHost: a\r\nRange: bytes=0-1", q) == 0 && q.method == "GET" && q.path == "/m/x" &&
              q.get("range") == "bytes=0-1" && q.get("host") == "a",
          "rendes kérés");
    CHECK(ms::parseRequest("GET http://1.2.3.4:5/m/y?x=1 HTTP/1.0", q) == 0 && q.path == "/m/y" && q.version == "HTTP/1.0", "abszolút alak, lekérdezés le");
    CHECK(ms::parseRequest("GET /a HTTP/2.0", q) == 505, "HTTP/2.0: 505");
    CHECK(ms::parseRequest("GARBAGE", q) == 400 && ms::parseRequest("get /a HTTP/1.1", q) == 400 && ms::parseRequest("GET a HTTP/1.1", q) == 400,
          "hibás kérésfej: 400");
    CHECK(ms::parseRequest("GET /a HTTP/1.1\r\n folded", q) == 400, "obs-fold: 400");
    CHECK(ms::parseRequest("GET /a HTTP/1.1\r\nNoColon", q) == 400 && ms::parseRequest("GET /a HTTP/1.1\r\nBad Name: x", q) == 400,
          "hibás fejlécsor: 400");
    CHECK(ms::parseRequest("GET /a HTTP/1.1\r\nRange: bytes=0-1\r\nRange: bytes=5-6", q) == 400 &&
              ms::parseRequest("GET /a HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2", q) == 400,
          "kettőzött Range / Content-Length: 400");
    CHECK(ms::parseRequest("GET /a HTTP/1.1\r\nX: a\x01" "b", q) == 400, "vezérlőkarakter az értékben: 400");
    std::string many = "GET /a HTTP/1.1";
    for (int i = 0; i < 70; ++i) many += "\r\nX" + std::to_string(i) + ": y";
    CHECK(ms::parseRequest(many, q) == 431, "70 fejlécsor: 431");
}

static void testMisc() {
    std::printf("MIME, kiterjesztés, token\n");
    CHECK(ms::extOf("/a/b/Track 01.FLAC") == "flac" && ms::extOf("C:\\x\\y.dsf") == "dsf" && ms::extOf("/a.b/c") == "" &&
              ms::extOf("/a/b.") == "" && ms::extOf("/a/b.toolong") == "" && ms::extOf("/a/b.f-c") == "",
          "kiterjesztés");
    CHECK(ms::mimeForExt("flac") == "audio/flac" && ms::mimeForExt("dsf") == "audio/x-dsf" && ms::mimeForExt("m4a") == "audio/mp4" &&
              ms::mimeForExt("png") == "image/png" && ms::mimeForExt("exe").empty(),
          "MIME a kiterjesztésből");
    CHECK(ms::safeMime("audio/L16;rate=44100;channels=2") && !ms::safeMime("audio/flac\r\nX: y") && !ms::safeMime("flac") &&
              !ms::safeMime(""),
          "fejlécbe írható MIME");
    const std::string a = ms::newToken(), b = ms::newToken();
    CHECK(a.size() == 32 && a.find_first_not_of("0123456789abcdef") == std::string::npos && a != b, "token: 32 hexa jegy, két token eltér");
    CHECK(ms::tokenEquals(a, a) && !ms::tokenEquals(a, b) && !ms::tokenEquals(a, a.substr(1)), "token-összevetés");
}

// ------------------------------------------------------------------------------------------------ kliens

struct Resp {
    int status = -1;   // -1: válasz nélkül bontva
    std::map<std::string, std::string> h;
    std::string body;
    std::string get(const char* k) const { auto it = h.find(k); return it == h.end() ? std::string() : it->second; }
};

class Conn {
public:
    ~Conn() { close(); }
    bool open(uint32_t ip, int port) {
        close();
        s_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s_ == net::kInvalidSocket) return false;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(ip);
        a.sin_port = htons(static_cast<uint16_t>(port));
        if (::connect(s_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { close(); return false; }
        buf_.clear();
        return true;
    }
    void close() { net::closeSocket(s_); s_ = net::kInvalidSocket; }
    bool send(const std::string& d) {
        size_t off = 0;
        while (off < d.size()) {
            const long long n = net::sendSome(s_, d.data() + off, d.size() - off);
            if (n <= 0) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }
    /** Egy válasz (fej + Content-Length szerinti törzs; HEAD-nél törzs nélkül). */
    Resp read(bool head = false, int ms = 5000) {
        Resp r;
        size_t he;
        while ((he = buf_.find("\r\n\r\n")) == std::string::npos)
            if (!fill(ms)) return r;
        const std::string hd = buf_.substr(0, he);
        buf_.erase(0, he + 4);
        if (hd.compare(0, 9, "HTTP/1.1 ") != 0 || hd.size() < 12) return r;
        r.status = std::atoi(hd.c_str() + 9);
        size_t pos = hd.find("\r\n");
        while (pos != std::string::npos && pos + 2 < hd.size()) {
            size_t e = hd.find("\r\n", pos + 2);
            const std::string line = hd.substr(pos + 2, e == std::string::npos ? std::string::npos : e - pos - 2);
            pos = e;
            const size_t c = line.find(':');
            if (c == std::string::npos) continue;
            std::string k = line.substr(0, c);
            for (char& ch : k) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            r.h[k] = trim(line.substr(c + 1));
        }
        const size_t len = head ? 0 : static_cast<size_t>(std::strtoull(r.get("content-length").c_str(), nullptr, 10));
        while (buf_.size() < len)
            if (!fill(ms)) break;
        r.body = buf_.substr(0, len);
        buf_.erase(0, std::min(len, buf_.size()));
        return r;
    }
    /** A szerver bontotta-e a kapcsolatot (ms-on belül), anélkül hogy bármit küldött volna. */
    bool closedSilently(int ms = 3000) {
        const auto end = Clock::now() + std::chrono::milliseconds(ms);
        while (Clock::now() < end) {
            if (!waitReadable(s_, 50)) continue;
            char tmp[256];
            const long long n = net::recvSome(s_, tmp, sizeof(tmp));
            if (n <= 0) return buf_.empty();
            buf_.append(tmp, static_cast<size_t>(n));
        }
        return false;
    }
    net::socket_t sock() const { return s_; }

private:
    bool fill(int ms) {
        if (!waitReadable(s_, ms)) return false;
        char tmp[16384];
        const long long n = net::recvSome(s_, tmp, sizeof(tmp));
        if (n <= 0) return false;
        buf_.append(tmp, static_cast<size_t>(n));
        return true;
    }
    net::socket_t s_ = net::kInvalidSocket;
    std::string buf_;
};

static std::string pathOf(const std::string& url) {
    const size_t p = url.find('/', 7);
    return p == std::string::npos ? "/" : url.substr(p);
}
static std::string get(const std::string& path, const std::string& extra = "", const char* method = "GET") {
    return std::string(method) + " " + path + " HTTP/1.1\r\nHost: x\r\n" + extra + "\r\n";
}
/** A bontott kapcsolat a kiszolgálón még egy rövid ideig helyet foglal (a szál lezárásáig). Terhelt gépen ezek
 *  felgyűlhetnek a kapcsolatkorlátig, és a következő kapcsolatot a kiszolgáló jogosan elutasítaná: megvárjuk, amíg
 *  legfeljebb `most` marad nyitva. */
static void freeSlots(const ms::MediaServer& s, int most = ms::kMaxConnections / 2) {
    waitFor([&] { return s.openConnections() <= most; }, 5000);
}
static const ms::MediaServer* g_srv = nullptr;   // a once() ennek a kiszolgálónak a szabad helyeire vár

/** Egy kérés egy új kapcsolaton. */
static Resp once(uint32_t ip, int port, const std::string& req, bool head = false) {
    if (g_srv) freeSlots(*g_srv);
    Conn c;
    if (!c.open(ip, port) || !c.send(req)) return {};
    return c.read(head);
}

/** Nagy, determinisztikus tartalmú ideiglenes fájl (a lassú kliens és a leállítás próbájához). */
static std::string bigFile(size_t bytes) {
    const auto p = std::filesystem::temp_directory_path() / ("aq_ms_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    std::ofstream f(p, std::ios::binary);
    std::vector<char> chunk(1 << 20);
    uint32_t x = 12345;
    for (size_t done = 0; done < bytes; done += chunk.size()) {
        for (auto& c : chunk) { x = x * 1664525u + 1013904223u; c = static_cast<char>(x >> 24); }
        f.write(chunk.data(), static_cast<std::streamsize>(std::min(chunk.size(), bytes - done)));
    }
    return u8s(p);
}

// ------------------------------------------------------------------------------------------------ a kiszolgáló

static void testServer(const Iface& ifc) {
    const uint32_t me = ifc.ip;
    uint32_t other = me ^ 1u;   // egy másik cím ugyanabban az alhálózatban: „idegen” (nem a kiválasztott streamer)
    for (const auto& f : privateIfaces())
        if (f.ip == other) other = me ^ 2u;
    std::printf("Kiszolgáló a %s címen (idegennek vett cím: %s)\n", v4Text(me).c_str(), v4Text(other).c_str());

    const std::string flacPath = kData + "/player_stereo44.flac";
    const std::string flac = readFile(flacPath);
    if (flac.size() < 2000) { CHECK(false, "a tesztfájl hiányzik"); return; }
    const uint64_t size = flac.size();

    // beállítási hibák
    {
        ms::MediaServer s;
        std::string err;
        ms::MediaServer::Config c;
        c.bindIp = me;
        c.peer = 0x08080808;   // nyilvános cím
        CHECK(!s.start(c, err) && err == "config", "nyilvános streamercím: elutasítva (%s)", err.c_str());
        c.peer = me;
        c.bindIp = 0;
        CHECK(!s.start(c, err) && err == "config", "hiányzó saját cím: elutasítva");
    }

    std::mutex logM;
    std::vector<std::string> logs;
    std::vector<std::tuple<std::string, std::string, uint32_t>> notes;
    ms::MediaServer srv;
    ms::MediaServer::Config cfg;
    cfg.bindIp = me;
    cfg.peer = me;
    cfg.port = 0;   // tesztben a rendszer választ (a 47825 a telepített motoré lehet)
    cfg.maxItems = 3;
    cfg.headerTimeoutMs = 3000;
    cfg.idleMs = 3000;
    cfg.log = [&](const std::string& l) { std::lock_guard<std::mutex> lk(logM); logs.push_back(l); };
    srv.setNotifyHandler([&](const std::string& key, const cp::NotifyRequest& rq, uint32_t peer) {
        std::lock_guard<std::mutex> lk(logM);
        notes.emplace_back(key, rq.body, peer);
        return key == "avt" ? 200 : 412;
    });
    std::string err;
    if (!srv.start(cfg, err)) { CHECK(false, "a kiszolgáló nem indul (%s)", err.c_str()); return; }
    const int port = srv.port();
    CHECK(port > 0 && srv.running(), "elindult (port %d)", port);
    g_srv = &srv;

    // közzététel
    std::string perr;
    std::string png = std::string("\x89PNG\r\n\x1a\n", 8) + std::string(1000, '\x42');
    ms::MediaServer::Item it;
    it.path = flacPath;
    it.coverData = png;
    const int id = srv.publish(it, &perr);
    CHECK(id > 0, "közzétéve (#%d)", id);
    const std::string url = srv.mediaUrl(id), curl = srv.coverUrl(id);
    const std::string base = "http://" + v4Text(me) + ":" + std::to_string(port) + "/m/";
    CHECK(url.rfind(base, 0) == 0 && url.size() == base.size() + 32 + 1 + std::to_string(id).size() + 5 &&
              url.substr(url.size() - 5) == ".flac" && !contains(url, "player_stereo44"),
          "a cím: /m/<32 hexa>/<sorszám>.flac, fájlnév nélkül");
    CHECK(!curl.empty() && curl.substr(curl.size() - 4) == ".png" && srv.mimeOf(id) == "audio/flac", "borító címe, MIME");
    const std::string mp = pathOf(url), cpth = pathOf(curl);
    const std::string tok = mp.substr(3, 32);
    CHECK(contains(srv.eventUrl("avt"), "/e/" + tok + "/avt"), "eseménycím");

    // közzétételi hibák
    {
        ms::MediaServer::Item b;
        b.path = kData + "/nincs_ilyen.flac";
        CHECK(srv.publish(b, &perr) == 0 && perr == "file", "nem létező fájl: elutasítva");
        b.path = kData;
        CHECK(srv.publish(b, &perr) == 0 && perr == "file", "mappa: elutasítva");
        b.path = flacPath;
        b.mime = "audio/flac\r\nSet-Cookie: x";
        CHECK(srv.publish(b, &perr) == 0 && perr == "mime", "fejléc-befecskendezés a MIME-ben: elutasítva");
        b.mime.clear();
        b.coverData = std::string(ms::kMaxCoverBytes + 1, 'x');
        CHECK(srv.publish(b, &perr) == 0 && perr == "cover", "túl nagy borító: elutasítva");
        CHECK(srv.published() == 1, "a hibás közzététel nem foglal helyet");
    }

    // GET, HEAD, keep-alive
    {
        Resp r = once(me, port, get(mp));
        CHECK(r.status == 200 && r.body == flac, "GET: 200, a törzs bájtra egyezik a fájllal (%zu bájt)", r.body.size());
        CHECK(r.get("content-type") == "audio/flac" && r.get("content-length") == std::to_string(size) && r.get("accept-ranges") == "bytes",
              "Content-Type, Content-Length, Accept-Ranges");
        CHECK(r.get("transfermode.dlna.org") == "Streaming" && contains(r.get("contentfeatures.dlna.org"), "DLNA.ORG_OP=01"),
              "DLNA-fejlécek (Streaming, OP=01)");
        Conn c;
        CHECK(c.open(me, port) && c.send(get(mp, "", "HEAD")), "HEAD elküldve");
        Resp h = c.read(true);
        CHECK(h.status == 200 && h.get("content-length") == std::to_string(size) && h.body.empty(), "HEAD: 200, hossz, törzs nélkül");
        CHECK(c.send(get(mp, "Range: bytes=100-199\r\n")), "ugyanazon a kapcsolaton");
        Resp p = c.read();
        CHECK(p.status == 206 && p.body == flac.substr(100, 100) && p.get("content-range") == "bytes 100-199/" + std::to_string(size),
              "keep-alive: a második kérés is (206, 100-199)");
    }
    // Range
    {
        Resp r = once(me, port, get(mp, "Range: bytes=-50\r\n"));
        CHECK(r.status == 206 && r.body == flac.substr(size - 50), "Range -50: az utolsó 50 bájt");
        const uint64_t half = size / 2;
        Resp a = once(me, port, get(mp, "Range: bytes=0-" + std::to_string(half - 1) + "\r\n"));
        Resp b = once(me, port, get(mp, "Range: bytes=" + std::to_string(half) + "-\r\n"));
        CHECK(a.status == 206 && b.status == 206 && a.body + b.body == flac, "két darabban (folytatás) összerakva bájtra egyezik");
        r = once(me, port, get(mp, "Range: bytes=10-99999999999\r\n"));
        CHECK(r.status == 206 && r.body == flac.substr(10) && r.get("content-range") == "bytes 10-" + std::to_string(size - 1) + "/" + std::to_string(size),
              "túlnyúló vég: levágva");
        r = once(me, port, get(mp, "Range: bytes=" + std::to_string(size) + "-\r\n"));
        CHECK(r.status == 416 && r.get("content-range") == "bytes */" + std::to_string(size) && r.body.empty(), "a méretnél kezdődő: 416");
        r = once(me, port, get(mp, "Range: bytes=-0\r\n"));
        CHECK(r.status == 416, "-0: 416");
        for (const char* bad : { "bytes=abc", "bytes=5-3", "bytes=0-1,5-6", "items=0-5", "bytes=--5" }) {
            r = once(me, port, get(mp, std::string("Range: ") + bad + "\r\n"));
            CHECK(r.status == 200 && r.body == flac, "hibás Range (%s): figyelmen kívül, a teljes fájl", bad);
        }
        r = once(me, port, get(mp, "Range: bytes=0-9\r\nIf-Range: \"x\"\r\n"));
        CHECK(r.status == 200 && r.body.size() == size, "If-Range mellett a teljes fájl");
        r = once(me, port, get(mp, "Range: bytes=0-1\r\nRange: bytes=5-6\r\n"));
        CHECK(r.status == 400, "kettőzött Range: 400");
    }
    // borító
    {
        Resp r = once(me, port, get(cpth));
        CHECK(r.status == 200 && r.body == png && r.get("content-type") == "image/png" && r.get("transfermode.dlna.org") == "Interactive",
              "borító: 200, image/png, Interactive, bájtra egyezik");
    }
    // rossz token, ismeretlen út: 404
    {
        std::string wrong = mp;
        wrong[3] = wrong[3] == 'a' ? 'b' : 'a';
        std::string upper = mp;
        for (size_t i = 3; i < 35; ++i) upper[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(upper[i])));
        const std::string idS = std::to_string(id);
        for (const std::string& p : { wrong, upper, "/m/" + idS + ".flac", "/m/" + tok + "/" + std::to_string(id + 100) + ".flac",
                                     "/m/" + tok + "/" + idS + ".mp3", "/c/" + tok + "/" + idS + ".jpg", "/c/" + tok + "/" + idS + ".flac",
                                     std::string("/"), std::string("/description.xml") }) {
            Resp r = once(me, port, get(p));
            CHECK(r.status == 404 && r.body.empty(), "404: %.60s", p.c_str());
        }
        CHECK(!contains(once(me, port, get(wrong)).body, "fLaC"), "rossz tokennel a fájlból semmi nem jön");
    }
    // tiltott út: 400 és bontás
    for (const std::string& p : { "/m/" + tok + "/%2e%2e/%2e%2e/etc/passwd", "/m/%2e%2e/%2e%2e/" + std::to_string(id) + ".flac",
                                 "/m/" + tok + "/../" + std::to_string(id) + ".flac", "/m/" + tok + "/%31.flac", "//m/" + tok + "/1.flac" }) {
        freeSlots(srv);
        Conn c;
        c.open(me, port);
        c.send(get(p));
        Resp r = c.read();
        CHECK(r.status == 400 && c.closedSilently(), "400 és bontás: %.60s", p.c_str());
    }
    {
        Resp r = once(me, port, "GET /m/" + tok + "\\1.flac HTTP/1.1\r\n\r\n");
        CHECK(r.status == 400, "visszaper az útban: 400");
        r = once(me, port, "GET http://evil/" + mp.substr(1) + " HTTP/1.1\r\n\r\n");
        CHECK(r.status == 200 && r.body == flac, "abszolút alak: csak az út számít (a hoszt nem)");
    }
    // kérésfej-korlátok, hibás kérések
    {
        Conn c;
        c.open(me, port);
        c.send("GET " + mp + " HTTP/1.1\r\nX-Long: " + std::string(9000, 'a') + "\r\n\r\n");
        Resp r = c.read();
        CHECK(r.status == 431 && c.closedSilently(), "8 KiB fölötti fejléc: 431 és bontás");
        std::string many;
        for (int i = 0; i < 70; ++i) many += "X" + std::to_string(i) + ": y\r\n";
        r = once(me, port, get(mp, many));
        CHECK(r.status == 431, "70 fejlécsor: 431");
        c.open(me, port);
        c.send("GET " + mp + " HTTP/1.1\r\nX-Long: " + std::string(20000, 'a'));   // vég nélkül
        r = c.read();
        CHECK(r.status == 431, "vég nélküli, túl hosszú fejléc: 431");
        CHECK(once(me, port, "GARBAGE\r\n\r\n").status == 400, "hibás kéréssor: 400");
        CHECK(once(me, port, "GET " + mp + " HTTP/2.0\r\n\r\n").status == 505, "HTTP/2.0: 505");
        CHECK(once(me, port, get(mp, "Content-Length: 5\r\n") + "abcde").status == 400, "GET törzzsel: 400");
        CHECK(once(me, port, get(mp, "Transfer-Encoding: chunked\r\n")).status == 400, "GET Transfer-Encodinggal: 400");
        CHECK(once(me, port, get(mp, "Content-Length: -1\r\n")).status == 400, "negatív Content-Length: 400");
        for (const char* m : { "POST", "PUT", "DELETE", "OPTIONS", "SUBSCRIBE" }) {
            r = once(me, port, get(mp, "", m));
            CHECK(r.status == 405, "%s: 405", m);
        }
    }
    // NOTIFY-végpont
    {
        const std::string ep = pathOf(srv.eventUrl("avt"));
        const std::string body = "<e:propertyset/>";
        Resp r = once(me, port, "NOTIFY " + ep + " HTTP/1.1\r\nNT: upnp:event\r\nNTS: upnp:propchange\r\nSID: uuid:1\r\nSEQ: 0\r\nContent-Length: " +
                                     std::to_string(body.size()) + "\r\n\r\n" + body);
        size_t n = 0;
        std::string gotKey, gotBody;
        uint32_t gotPeer = 0;
        {
            std::lock_guard<std::mutex> lk(logM);
            n = notes.size();
            if (n) std::tie(gotKey, gotBody, gotPeer) = notes.back();
        }
        CHECK(r.status == 200 && n == 1 && gotKey == "avt" && gotBody == body && gotPeer == me, "NOTIFY: a kezelő megkapta (kulcs, törzs, cím)");
        r = once(me, port, "NOTIFY " + pathOf(srv.eventUrl("rcs")) + " HTTP/1.1\r\nContent-Length: 0\r\n\r\n");
        CHECK(r.status == 412, "a kezelő válaszkódja megy vissza (412)");
        std::string wrongEp = ep;
        wrongEp[3] = wrongEp[3] == 'a' ? 'b' : 'a';
        CHECK(once(me, port, "NOTIFY " + wrongEp + " HTTP/1.1\r\nContent-Length: 0\r\n\r\n").status == 404, "NOTIFY rossz tokennel: 404");
        CHECK(once(me, port, "NOTIFY " + mp + " HTTP/1.1\r\nContent-Length: 0\r\n\r\n").status == 404, "NOTIFY a médiacímre: 404");
        CHECK(once(me, port, "NOTIFY " + ep + " HTTP/1.1\r\n\r\n").status == 411, "NOTIFY Content-Length nélkül: 411");
        CHECK(once(me, port, "NOTIFY " + ep + " HTTP/1.1\r\nContent-Length: 70000\r\n\r\n").status == 413, "NOTIFY 64 KiB fölött: 413");
        CHECK(once(me, port, get(ep)).status == 405, "GET az eseménycímre: 405");
        std::lock_guard<std::mutex> lk(logM);
        CHECK(notes.size() == 2, "a hibás NOTIFY-ok nem jutottak a kezelőhöz");
    }
    // visszavonás, a legrégebbi kiesése (maxItems 3)
    {
        ms::MediaServer::Item x;
        x.path = kData + "/player_stereo44.mp3";
        const int a = srv.publish(x), b = srv.publish(x);
        CHECK(a > 0 && b > 0 && once(me, port, get(mp)).status == 200, "még elérhető");
        const int c3 = srv.publish(x);
        CHECK(c3 > 0 && srv.published() == 3 && once(me, port, get(mp)).status == 404, "a negyedik közzétételnél a legrégebbi kiesett: 404");
        Resp r = once(me, port, get(pathOf(srv.mediaUrl(c3))));
        CHECK(r.status == 200 && r.get("content-type") == "audio/mpeg" && r.body == readFile(x.path), "a legújabb elérhető (audio/mpeg)");
        srv.unpublish(c3);
        CHECK(once(me, port, get(pathOf(url.substr(0, url.rfind('/') + 1) + std::to_string(c3) + ".mp3"))).status == 404, "visszavonva: 404");
    }
    // idegen cím: bontás válasz nélkül, naplózva
    {
        const auto before = srv.stats().rejectedPeer;
        const std::string kp = pathOf(srv.mediaUrl(srv.publish(it)));
        Conn keep;
        CHECK(keep.open(me, port) && keep.send(get(kp, "Range: bytes=0-9\r\n")) && keep.read().status == 206,
              "keep-alive kapcsolat a kiválasztott címről");
        srv.setPeer(other);
        keep.send(get(kp));
        CHECK(keep.closedSilently(), "a nyitott kapcsolat a címváltás után a következő kérésnél bomlik, válasz nélkül");
        Conn c;
        CHECK(c.open(me, port) && c.send(get(kp)), "kapcsolódás, miközben a kiválasztott streamer címe más");
        CHECK(c.closedSilently(), "idegen cím: bontás, válasz nélkül");
        CHECK(waitFor([&] { return srv.stats().rejectedPeer > before; }, 2000), "számolva (%llu)", static_cast<unsigned long long>(srv.stats().rejectedPeer));
        bool logged = false, leak = false;
        {
            std::lock_guard<std::mutex> lk(logM);
            for (const auto& l : logs) {
                if (contains(l, v4Text(me)) && contains(l, "elutasított")) logged = true;
                if (contains(l, tok)) leak = true;
            }
        }
        CHECK(logged && !leak, "naplózva, a token nem került a naplóba");
        srv.setPeer(me);
        CHECK(once(me, port, get(kp)).status == 200, "visszaállítva: újra kiszolgál");
    }
    // kapcsolatkorlát
    {
        freeSlots(srv, 0);   // az előző szakaszok kapcsolatai már ne foglaljanak helyet
        std::vector<std::unique_ptr<Conn>> idle;
        for (int i = 0; i < ms::kMaxConnections; ++i) {
            idle.push_back(std::make_unique<Conn>());
            idle.back()->open(me, port);
        }
        CHECK(waitFor([&] { return srv.openConnections() == ms::kMaxConnections; }, 3000), "%d nyitott kapcsolat", ms::kMaxConnections);
        Conn extra;
        CHECK(extra.open(me, port) && extra.closedSilently(), "a %d. kapcsolat azonnal bontva", ms::kMaxConnections + 1);
        CHECK(waitFor([&] { return srv.stats().overLimit >= 1; }, 2000), "számolva");
        idle.clear();
        CHECK(waitFor([&] { return srv.openConnections() == 0; }, 5000), "a kapcsolatok felszabadultak");
    }
    // foglalt port
    {
        ms::MediaServer s2;
        ms::MediaServer::Config c2 = cfg;
        c2.port = port;
        CHECK(!s2.start(c2, err) && err == "port", "foglalt port: nem választ másikat (%s)", err.c_str());
    }
    srv.stop();
    CHECK(!srv.running() && once(me, port, get(mp)).status == -1, "leállítva: nem fogad kapcsolatot");
    CHECK(srv.publish(it, &perr) == 0 && perr == "stopped" && srv.eventUrl("avt").empty(), "leállítva: nincs közzététel");
    // új indítás: új token, a régi cím nem él
    {
        cfg.log = nullptr;
        CHECK(srv.start(cfg, err), "újraindítás");
        const int id2 = srv.publish(it);
        const std::string mp2 = pathOf(srv.mediaUrl(id2));
        CHECK(mp2.substr(3, 32) != tok, "új token");
        CHECK(once(me, srv.port(), get("/m/" + tok + "/" + std::to_string(id2) + ".flac")).status == 404, "a régi token nem érvényes");
        srv.stop();
    }
    g_srv = nullptr;
}

/** Időkorlátok: lassú fejléc, nem olvasó kliens, leállítás letöltés közben. */
static void testTimeouts(const Iface& ifc) {
    std::printf("Időkorlátok\n");
    const uint32_t me = ifc.ip;
    const std::string big = bigFile(48u << 20);
    ms::MediaServer srv;
    ms::MediaServer::Config cfg;
    cfg.bindIp = me;
    cfg.peer = me;
    cfg.port = 0;
    cfg.headerTimeoutMs = 600;
    cfg.idleMs = 600;
    cfg.stallMs = 800;
    std::string err;
    if (!srv.start(cfg, err)) { CHECK(false, "a kiszolgáló nem indul (%s)", err.c_str()); std::filesystem::remove(big); return; }
    ms::MediaServer::Item it;
    it.path = big;
    it.mime = "application/octet-stream";   // a .bin kiterjesztésből nincs MIME
    std::string perr;
    const int id = srv.publish(it, &perr);
    CHECK(id > 0, "48 MiB-os próbafájl közzétéve (%s)", perr.c_str());
    const std::string mp = pathOf(srv.mediaUrl(id));
    {
        Conn c;
        c.open(me, srv.port());
        c.send("GET " + mp + " HTTP/1.1\r\nHo");   // a fej soha nem ér véget
        CHECK(c.closedSilently(8000), "lassú fejléc: a kiszolgáló bontja");
        CHECK(waitFor([&] { return srv.stats().timeouts >= 1; }, 2000), "időtúllépésként számolva");
        Conn idle;
        idle.open(me, srv.port());
        CHECK(idle.closedSilently(8000), "semmit nem küldő kliens: bontva");
    }
    {
        Conn c;
        c.open(me, srv.port());
        c.send(get(mp));   // a választ nem olvassuk
        const bool ok = waitFor([&] { return srv.stats().timeouts >= 2 && srv.openConnections() == 0; }, 20000);
        const auto st = srv.stats();
        CHECK(ok && st.bytes > 0 && st.bytes < (48u << 20),
              "nem olvasó kliens: a kiszolgáló a stallMs után bontja (időtúllépés: %llu, nyitott: %d, kiküldve a bontásig: %llu bájt)",
              static_cast<unsigned long long>(st.timeouts), srv.openConnections(), static_cast<unsigned long long>(st.bytes));
    }
    srv.stop();
    // leállítás letöltés közben (hosszú stallMs mellett is gyorsan)
    cfg.stallMs = 300000;
    CHECK(srv.start(cfg, err), "újraindítás");
    const int id2 = srv.publish(it);
    Conn c;
    c.open(me, srv.port());
    c.send(get(pathOf(srv.mediaUrl(id2))));
    CHECK(waitFor([&] { return srv.openConnections() == 1 && srv.stats().bytes > 0; }, 3000), "letöltés folyamatban");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto t0 = Clock::now();
    srv.stop();
    const double sec = std::chrono::duration<double>(Clock::now() - t0).count();
    CHECK(sec < 5.0, "leállítás letöltés közben: %.2f s", sec);
    c.close();
    std::error_code ec;
    std::filesystem::remove(big, ec);
}

// ------------------------------------------------------------------------------------------------ kiszolgáló mód

static int runServe(int argc, char** argv) {
    std::string file, cover, peerArg = "self";
    int port = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--serve" && i + 1 < argc) file = argv[++i];
        else if (a == "--peer" && i + 1 < argc) peerArg = argv[++i];
        else if (a == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--cover" && i + 1 < argc) cover = argv[++i];
    }
    if (file.empty()) file = argv[2];
    const auto ifs = privateIfaces();
    if (ifs.empty()) { std::fprintf(stderr, "nincs magánhálózati cím\n"); return 2; }
    const uint32_t me = ifs.front().ip;
    uint32_t peer = me;
    if (peerArg == "other") {
        peer = me ^ 1u;
        for (const auto& f : ifs)
            if (f.ip == peer) peer = me ^ 2u;
    } else if (peerArg != "self" && !parseV4(peerArg, peer)) {
        std::fprintf(stderr, "hibás --peer\n");
        return 2;
    }
    ms::MediaServer srv;
    ms::MediaServer::Config cfg;
    cfg.bindIp = me;
    cfg.peer = peer;
    cfg.port = port;
    cfg.log = [](const std::string& l) { std::fprintf(stderr, "%s\n", l.c_str()); };
    std::string err;
    if (!srv.start(cfg, err)) { std::fprintf(stderr, "a kiszolgáló nem indul: %s\n", err.c_str()); return 3; }
    ms::MediaServer::Item it;
    it.path = file;
    it.coverPath = cover;
    const int id = srv.publish(it, &err);
    if (!id) { std::fprintf(stderr, "a közzététel nem sikerült: %s\n", err.c_str()); return 4; }
    std::printf("{\"url\":\"%s\",\"cover\":\"%s\",\"ip\":\"%s\",\"port\":%d,\"peer\":\"%s\",\"mime\":\"%s\"}\n", srv.mediaUrl(id).c_str(),
                srv.coverUrl(id).c_str(), v4Text(me).c_str(), srv.port(), v4Text(peer).c_str(), srv.mimeOf(id).c_str());
    std::fflush(stdout);
    std::string line;
    while (std::getline(std::cin, line)) {}   // a hívó a bemenet lezárásával állítja le
    const auto s = srv.stats();
    srv.stop();
    std::printf("{\"rejectedPeer\":%llu,\"overLimit\":%llu,\"badRequest\":%llu,\"notFound\":%llu,\"served\":%llu,\"bytes\":%llu,\"timeouts\":%llu}\n",
                static_cast<unsigned long long>(s.rejectedPeer), static_cast<unsigned long long>(s.overLimit),
                static_cast<unsigned long long>(s.badRequest), static_cast<unsigned long long>(s.notFound),
                static_cast<unsigned long long>(s.served), static_cast<unsigned long long>(s.bytes),
                static_cast<unsigned long long>(s.timeouts));
    return 0;
}

int main(int argc, char** argv) {
    net::startup();
    if (argc >= 3 && std::string(argv[1]) == "--serve") {
        const int rc = runServe(argc, argv);
        net::cleanup();
        return rc;
    }
    const bool require = std::getenv("AQ_CP_REQUIRE_SELF") && std::string(std::getenv("AQ_CP_REQUIRE_SELF")) == "1";
    testRange();
    testRoute();
    testRequestParse();
    testMisc();
    const auto ifs = privateIfaces();
    if (ifs.empty()) {
        std::printf("(nincs magánhálózati cím: a kiszolgáló próbája kimarad)\n");
        CHECK(!require, "AQ_CP_REQUIRE_SELF=1: a kiszolgáló próbájának futnia kell");
    } else {
        testServer(ifs.front());
        testTimeouts(ifs.front());
    }
    net::cleanup();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nMINDEN TESZT SIKERES\n", g_fail);
    return g_fail ? 1 : 0;
}
