// A UPnP-vezérlőpont (streamer-lejátszás, 2. fázis, 1. lépés) tesztje, a valódi kódra (upnp_control.hpp):
//  - a SOAP-kérés (a renderer saját bontójával visszaolvasva) és a válasz / UPnPError bontása, hibás és rosszindulatú
//    XML (DOCTYPE, túl mély, túl nagy, rossz elem), az SCPD műveletlistája, a Sink protocolInfo és a formátumdöntés, a
//    LastChange olvasása (a renderer saját eseményírójának kimenetén), a DIDL-Lite írása (escape, HTML-töredék a
//    címben; a renderer parseDidl-jével visszaolvasva);
//  - a címszabály (SSRF): más hoszt, loopback, https, név, URLBase, a LOCATION forrása;
//  - a kliens és a GENA-feliratkozó egy szkriptelt helyi próbaszerver ellen (loopback): UPnPError, átirányítás,
//    túl nagy válasz, időtúllépés, a megújítás a TIMEOUT felénél, 412 utáni újra-feliratkozás, a NOTIFY ellenőrzése;
//  - önvezérlés: ha a gépnek van magánhálózati címe, a vezérlőpont a saját rendererünket (UpnpServer + Renderer egy
//    hamis lejátszóval, hang nélkül) egy folyamatban végigvezérli: leírás, SCPD, GetProtocolInfo, GENA, SetURI, Play,
//    Seek, SetNext + szünetmentes átlépés, hangerő, némítás, Pause, Stop, hibakódok, megújítás, leiratkozás.
//    AQ_CP_REQUIRE_SELF=1: ha az önvezérlés nem futhat (nincs magáncím, tűzfal), az hiba (a CI így futtatja).
//
// Élő mód (a futó, elszigetelt motor renderere ellen):
//   test_upnp_cp --live http://<magáncím>:<port>/description.xml
// A médiát a teszt saját próbaszervere adja (tests/data/player_stereo44.flac), a GENA-visszahívás is a tesztben fut.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "http_track_decoder.hpp"
#include "net_compat.hpp"
#include "ssdp_search.hpp"
#include "upnp_control.hpp"
#include "upnp_http.hpp"
#include "upnp_renderer.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::upnp;
namespace cp = ee_analyzer::upnp::cp;
using Clock = std::chrono::steady_clock;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); std::fflush(stdout); } while (0)

static const std::string kData = std::getenv("AQ_TEST_DATA_DIR") ? std::getenv("AQ_TEST_DATA_DIR") : AQ_TEST_DATA_DIR;

static std::string readFile(const std::string& p) {
#if defined(__cpp_char8_t)
    const std::filesystem::path fp(std::u8string(reinterpret_cast<const char8_t*>(p.data()), p.size()));
#else
    const std::filesystem::path fp = std::filesystem::u8path(p);
#endif
    std::ifstream f(fp, std::ios::binary);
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
static uint32_t ipOf(const char* s) { uint32_t v = 0; parseV4(s, v); return v; }
static radio::RadioUrl urlOf(const std::string& s) { radio::RadioUrl u; radio::parseRadioUrl(s, u, nullptr); return u; }

// ------------------------------------------------------------------------------------------------ próbaszerverek

/** Figyelő socket a megadott címen, véletlen porton; a port a visszaadott értékben. */
static net::socket_t listenOn(uint32_t ip, int& port) {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == net::kInvalidSocket) return s;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = 0;
    if (::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || ::listen(s, 16) != 0) {
        net::closeSocket(s);
        return net::kInvalidSocket;
    }
#ifdef _WIN32
    int l = sizeof(a);
#else
    socklen_t l = sizeof(a);
#endif
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &l);
    port = ntohs(a.sin_port);
    return s;
}

/** Egy HTTP-kérés beolvasása (a fejléc és a Content-Length szerinti törzs, legfeljebb 2 s). */
static std::string readRequest(net::socket_t c) {
    std::string h;
    char buf[4096];
    while (h.find("\r\n\r\n") == std::string::npos && waitReadable(c, 2000)) {
        const long long n = net::recvSome(c, buf, sizeof(buf));
        if (n <= 0) break;
        h.append(buf, static_cast<size_t>(n));
        if (h.size() > 256 * 1024) break;
    }
    const size_t he = h.find("\r\n\r\n");
    if (he == std::string::npos) return h;
    HttpRequest rq;
    size_t len = 0;
    if (parseRequestHead(h.substr(0, he), rq)) {
        const std::string cl = rq.get("content-length");
        if (!cl.empty() && cl.size() < 9 && cl.find_first_not_of("0123456789") == std::string::npos) len = std::stoul(cl);
    }
    while (h.size() < he + 4 + len && waitReadable(c, 2000)) {
        const long long n = net::recvSome(c, buf, sizeof(buf));
        if (n <= 0) break;
        h.append(buf, static_cast<size_t>(n));
    }
    return h;
}

static void sendAllRaw(net::socket_t c, const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        const long long n = net::sendSome(c, s.data() + off, s.size() - off);
        if (n <= 0) break;
        off += static_cast<size_t>(n);
    }
}

/**
 * Szkriptelt HTTP-szerver (egyszerre egy kapcsolat): a reply a kérés teljes szövegéből adja a nyers választ; ha üres,
 * a szerver nem válaszol (silentMs ideig tartja a kapcsolatot: az időtúllépés próbája). A kérések a log-ba kerülnek.
 */
class ScriptServer {
public:
    std::function<std::string(const std::string&)> reply;
    int silentMs = 2000;
    int port = 0;

    bool start(uint32_t ip) {
        s_ = listenOn(ip, port);
        if (s_ == net::kInvalidSocket) return false;
        run_ = true;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    ~ScriptServer() {
        run_ = false;
        if (th_.joinable()) th_.join();
        net::closeSocket(s_);
    }
    std::vector<std::string> log() {
        std::lock_guard<std::mutex> lk(m_);
        return log_;
    }
    size_t count() {
        std::lock_guard<std::mutex> lk(m_);
        return log_.size();
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port) + path; }

private:
    net::socket_t s_ = net::kInvalidSocket;
    std::atomic<bool> run_{ false };
    std::thread th_;
    std::mutex m_;
    std::vector<std::string> log_;

    void loop() {
        while (run_) {
            if (!waitReadable(s_, 50)) continue;
            net::socket_t c = ::accept(s_, nullptr, nullptr);
            if (c == net::kInvalidSocket) continue;
            const std::string rq = readRequest(c);
            {
                std::lock_guard<std::mutex> lk(m_);
                log_.push_back(rq);
            }
            const std::string resp = reply ? reply(rq) : std::string();
            if (resp.empty()) {
                const auto end = Clock::now() + std::chrono::milliseconds(silentMs);
                while (run_ && Clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            } else {
                sendAllRaw(c, resp);
            }
            net::closeSocket(c);
        }
    }
};

/** Egyetlen fájlt (minden útvonalon) kiszolgáló HTTP-szerver Range-dzsel (a renderer letöltőjének). */
class FileServer {
public:
    std::string body, ctype = "audio/flac";
    int port = 0;
    std::atomic<int> requests{ 0 };

    bool start(uint32_t ip) {
        s_ = listenOn(ip, port);
        if (s_ == net::kInvalidSocket) return false;
        run_ = true;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    ~FileServer() {
        run_ = false;
        if (th_.joinable()) th_.join();
        net::closeSocket(s_);
    }

private:
    net::socket_t s_ = net::kInvalidSocket;
    std::atomic<bool> run_{ false };
    std::thread th_;

    void loop() {
        while (run_) {
            if (!waitReadable(s_, 50)) continue;
            net::socket_t c = ::accept(s_, nullptr, nullptr);
            if (c == net::kInvalidSocket) continue;
            const std::string h = readRequest(c);
            ++requests;
            size_t from = 0;
            const size_t rp = h.find("Range: bytes=");
            if (rp != std::string::npos) from = static_cast<size_t>(std::strtoull(h.c_str() + rp + 13, nullptr, 10));
            std::string resp;
            if (rp != std::string::npos && from < body.size()) {
                resp = "HTTP/1.1 206 Partial Content\r\nContent-Type: " + ctype + "\r\nContent-Length: " + std::to_string(body.size() - from) +
                       "\r\nContent-Range: bytes " + std::to_string(from) + "-" + std::to_string(body.size() - 1) + "/" +
                       std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
            } else {
                from = 0;
                resp = "HTTP/1.1 200 OK\r\nContent-Type: " + ctype + "\r\nContent-Length: " + std::to_string(body.size()) +
                       "\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n";
            }
            if (h.rfind("HEAD ", 0) != 0) resp += body.substr(from);
            sendAllRaw(c, resp);
            net::closeSocket(c);
        }
    }
};

/**
 * A GENA-visszahívás végpontja a tesztben (a 2. lépésben ez a médiakiszolgáló /e/<token> útja lesz): a kérést a
 * renderer saját fejlécbontójával olvassa, és a valódi EventSubscriber::onNotify dönt a válaszról.
 */
class NotifyServer {
public:
    std::function<int(const cp::NotifyRequest&, uint32_t)> handler;
    int port = 0;
    std::atomic<int> received{ 0 };
    uint32_t ip = 0;

    bool start(uint32_t addr) {
        ip = addr;
        s_ = listenOn(addr, port);
        if (s_ == net::kInvalidSocket) return false;
        run_ = true;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    ~NotifyServer() {
        run_ = false;
        if (th_.joinable()) th_.join();
        net::closeSocket(s_);
    }
    std::string url(const std::string& path) const { return "http://" + v4Text(ip) + ":" + std::to_string(port) + path; }

private:
    net::socket_t s_ = net::kInvalidSocket;
    std::atomic<bool> run_{ false };
    std::thread th_;

    void loop() {
        while (run_) {
            if (!waitReadable(s_, 50)) continue;
            sockaddr_in peer{};
#ifdef _WIN32
            int pl = sizeof(peer);
#else
            socklen_t pl = sizeof(peer);
#endif
            net::socket_t c = ::accept(s_, reinterpret_cast<sockaddr*>(&peer), &pl);
            if (c == net::kInvalidSocket) continue;
            const std::string raw = readRequest(c);
            const size_t he = raw.find("\r\n\r\n");
            int code = 400;
            HttpRequest rq;
            if (he != std::string::npos && parseRequestHead(raw.substr(0, he), rq)) {
                cp::NotifyRequest n;
                n.method = rq.method;
                n.headers = rq.headers;
                n.body = raw.substr(he + 4);
                code = handler ? handler(n, ntohl(peer.sin_addr.s_addr)) : 500;
            }
            ++received;
            sendAllRaw(c, "HTTP/1.1 " + std::to_string(code) + " X\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            net::closeSocket(c);
        }
    }
};

/** A beérkezett események (a feliratkozó visszahívásából). */
struct EventLog {
    std::mutex m;
    std::vector<std::tuple<int, std::map<std::string, std::string>, bool>> ev;
    void add(int svc, const std::map<std::string, std::string>& v, bool resync) {
        std::lock_guard<std::mutex> lk(m);
        ev.emplace_back(svc, v, resync);
    }
    /** Volt-e ilyen érték a from-adik eseménytől kezdve (a mark() értékétől: csak az azóta jöttek). */
    bool seen(int svc, const std::string& k, const std::string& val, size_t from = 0) {
        std::lock_guard<std::mutex> lk(m);
        for (size_t i = from; i < ev.size(); ++i) {
            const auto& e = ev[i];
            if (std::get<0>(e) != svc) continue;
            auto it = std::get<1>(e).find(k);
            if (it != std::get<1>(e).end() && it->second == val) return true;
        }
        return false;
    }
    size_t size() {
        std::lock_guard<std::mutex> lk(m);
        return ev.size();
    }
    size_t mark() { return size(); }
};

// ------------------------------------------------------------------------------------------------ hamis lejátszó

class FakePlayer final : public PlayerPort {
public:
    mutable std::mutex m;
    std::string openedPath;
    uint64_t token = 0;
    St st = St::Idle;
    double pos = 0, dur = 0, lastSeek = -1;
    int vol = 50, mute = 0, drops = 0;

    bool openFile(const std::string& path, uint64_t t, std::string&) override {
        std::lock_guard<std::mutex> lk(m);
        openedPath = path; token = t; st = St::Playing; pos = 0; dur = 10.0;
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
};

// ------------------------------------------------------------------------------------------------ tiszta részek

static void testSoap() {
    std::printf("SOAP-kérés és -válasz\n");
    CHECK(cp::isXmlName("SetAVTransportURI") && cp::isXmlName("_x.y-z") && !cp::isXmlName("Play Now") && !cp::isXmlName("<x>") &&
              !cp::isXmlName("") && !cp::isXmlName("1abc") && !cp::isXmlName(std::string(65, 'a')),
          "elemnevek ellenőrzése");
    CHECK(cp::isServiceType(kAvtType) && !cp::isServiceType("urn:x\"#Play") && !cp::isServiceType("a\r\nX: y"),
          "szolgáltatástípus: idézőjel és sortörés nem lehet benne");
    // a kérést a renderer saját (szerveroldali) bontója olvassa vissza
    const std::string meta = "<DIDL-Lite><item><dc:title>A & B <i>\"x\"</i></dc:title></item></DIDL-Lite>";
    const std::string body = cp::soapEnvelope(kAvtType, "SetAVTransportURI",
                                              { { "InstanceID", "0" }, { "CurrentURI", "http://192.168.1.5:47825/m/t/1.flac?a=1&b=2" },
                                                { "CurrentURIMetaData", meta + std::string("\x01\x02", 2) } });
    SoapRequest sr;
    std::string err;
    CHECK(parseSoapRequest(body, std::string("\"") + kAvtType + "#SetAVTransportURI\"", sr, &err) && sr.action == "SetAVTransportURI" &&
              sr.arg("CurrentURI") == "http://192.168.1.5:47825/m/t/1.flac?a=1&b=2" && sr.arg("CurrentURIMetaData") == meta,
          "a boríték a renderer bontójával visszaolvasva (escape, vezérlőkarakter nélkül) (%s)", err.c_str());

    cp::SoapReply rep;
    const std::string ok = soapResponse(kAvtType, "GetTransportInfo",
                                        { { "CurrentTransportState", "PLAYING" }, { "CurrentTransportStatus", "OK" }, { "CurrentSpeed", "1" } });
    CHECK(cp::parseSoapReply(200, ok, "GetTransportInfo", rep).empty() && rep.upnpError == 0 && rep.get("CurrentTransportState") == "PLAYING" &&
              rep.out.size() == 3,
          "sikeres válasz (a renderer soapResponse-a)");
    CHECK(cp::parseSoapReply(500, soapFault(714), "SetAVTransportURI", rep).empty() && rep.upnpError == 714 &&
              rep.errorDescription == "Illegal MIME-type",
          "UPnPError 714 (a renderer soapFault-ja)");
    CHECK(cp::parseSoapReply(200, soapFault(701), "Play", rep).empty() && rep.upnpError == 701, "Fault 200-as állapottal is hiba");
    CHECK(cp::parseSoapReply(200, ok, "Play", rep) == "response", "nem a kért művelet válasza: response");
    CHECK(cp::parseSoapReply(500, ok, "GetTransportInfo", rep) == "status", "500 Fault nélkül: status");
    const std::string noCode = "<s:Envelope xmlns:s=\"x\"><s:Body><s:Fault><faultcode>s:Client</faultcode><detail><UPnPError>"
                               "<errorDescription>x</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    CHECK(cp::parseSoapReply(500, noCode, "Play", rep) == "fault", "Fault errorCode nélkül: fault");
    std::string badCode = noCode;
    badCode.replace(badCode.find("<errorDescription>"), 0, "<errorCode>7x1</errorCode>");
    CHECK(cp::parseSoapReply(500, badCode, "Play", rep) == "fault", "nem szám errorCode: fault");
    // rosszindulatú / hibás XML
    const std::string bomb = "<?xml version=\"1.0\"?><!DOCTYPE lolz [<!ENTITY lol \"lol\"><!ENTITY lol2 \"&lol;&lol;&lol;\">]>"
                             "<s:Envelope xmlns:s=\"x\"><s:Body><u:PlayResponse>&lol2;</u:PlayResponse></s:Body></s:Envelope>";
    CHECK(cp::parseSoapReply(200, bomb, "Play", rep) == "xml", "DOCTYPE / entitás-bomba: xml");
    std::string deep = "<s:Envelope xmlns:s=\"x\"><s:Body><u:PlayResponse>";
    for (int i = 0; i < 40; ++i) deep += "<a>";
    for (int i = 0; i < 40; ++i) deep += "</a>";
    deep += "</u:PlayResponse></s:Body></s:Envelope>";
    CHECK(cp::parseSoapReply(200, deep, "Play", rep) == "xml", "túl mély XML: xml");
    CHECK(cp::parseSoapReply(200, "<s:Envelope><s:Body><u:PlayResponse></s:Body></s:Envelope>", "Play", rep) == "xml", "nem jól formált: xml");
    CHECK(cp::parseSoapReply(200, "<html><body>Play</body></html>", "Play", rep) == "envelope", "nem SOAP: envelope");
    CHECK(cp::parseSoapReply(200, "<s:Envelope xmlns:s=\"x\"><s:Header/></s:Envelope>", "Play", rep) == "envelope", "Body nélkül: envelope");
    CHECK(cp::parseSoapReply(200, std::string(kMaxSoapBody + 1, ' '), "Play", rep) == "size", "64 KiB fölött: size");
    std::string many = "<s:Envelope xmlns:s=\"x\"><s:Body><u:PlayResponse>";
    for (int i = 0; i < 40; ++i) many += "<A" + std::to_string(i) + ">1</A" + std::to_string(i) + ">";
    many += "</u:PlayResponse></s:Body></s:Envelope>";
    CHECK(cp::parseSoapReply(200, many, "Play", rep) == "args", "túl sok kimenő argumentum: args");
    const std::string bigArg = "<s:Envelope xmlns:s=\"x\"><s:Body><u:PlayResponse><A>" + std::string(kMaxArgBytes + 1, 'x') +
                               "</A></u:PlayResponse></s:Body></s:Envelope>";
    CHECK(cp::parseSoapReply(200, bigArg, "Play", rep) == "size", "túl nagy argumentum: size");
}

static void testScpdAndSink() {
    std::printf("SCPD és protocolInfo\n");
    std::set<std::string> acts;
    CHECK(cp::parseScpdActions(scpdAvTransport(), acts) && acts.count("Seek") && acts.count("SetNextAVTransportURI") && acts.count("Pause") &&
              !acts.count("Record"),
          "a renderer AVTransport SCPD-je: Seek, SetNext, Pause (%zu művelet)", acts.size());
    CHECK(cp::parseScpdActions(scpdRenderingControl(), acts) && acts.count("SetVolume") && acts.count("GetMute"), "RenderingControl SCPD");
    CHECK(cp::parseScpdActions("<scpd><actionList><action><name>Play</name></action><action><name>Bad Name</name></action>"
                               "<action><name>&lt;x&gt;</name></action></actionList></scpd>",
                               acts) &&
              acts.size() == 1 && acts.count("Play"),
          "hibás műveletnevek kimaradnak");
    CHECK(!cp::parseScpdActions("<!DOCTYPE scpd><scpd/>", acts) && !cp::parseScpdActions("<root/>", acts) &&
              !cp::parseScpdActions("<scpd><actionList>", acts),
          "nem SCPD / DOCTYPE / csonka: elutasítva");

    const cp::SinkInfo own = cp::parseSinkProtocolInfo(sinkProtocolInfo());
    CHECK(own.known && !own.any && cp::sinkAccepts(own, "audio/flac") && cp::sinkAccepts(own, "audio/x-flac") &&
              cp::sinkAccepts(own, "audio/wav") && cp::sinkAccepts(own, "AUDIO/FLAC; charset=x") && !cp::sinkAccepts(own, "video/mp4") &&
              !cp::sinkAccepts(own, "audio/l16"),
          "a saját renderer Sink-listája (%zu típus)", own.mimes.size());
    const cp::SinkInfo alias = cp::parseSinkProtocolInfo("http-get:*:audio/x-wav:*, http-get:*:audio/mpeg:DLNA.ORG_PN=MP3");
    CHECK(cp::sinkAccepts(alias, "audio/wav") && cp::sinkAccepts(alias, "audio/mp3") && !cp::sinkAccepts(alias, "audio/flac"),
          "ugyanaz a formátum más néven (audio/x-wav = audio/wav)");
    CHECK(cp::parseSinkProtocolInfo("").any && cp::parseSinkProtocolInfo(" * ").any && cp::parseSinkProtocolInfo("http-get:*:*:*").any &&
              cp::sinkAccepts(cp::SinkInfo{}, "audio/dsf"),
          "üres, * és ismeretlen lista: megpróbáljuk");
    const cp::SinkInfo rtsp = cp::parseSinkProtocolInfo("rtsp-rtp-udp:*:audio/flac:*,internal:*:audio/wav:*");
    CHECK(!rtsp.any && rtsp.mimes.empty() && !cp::sinkAccepts(rtsp, "audio/flac"), "csak http-get számít");
    CHECK(cp::sinkAccepts(cp::parseSinkProtocolInfo("http-get:*:audio/*:*"), "audio/ogg"), "audio/* alak");
    const cp::SinkInfo junk = cp::parseSinkProtocolInfo(",,,x,http-get,http-get:*,::::,http-get:*:audio/flac:*,");
    CHECK(junk.mimes.size() == 1 && cp::sinkAccepts(junk, "audio/flac"), "szemét bejegyzések kimaradnak");
    std::string huge;
    for (int i = 0; i < 1000; ++i) huge += "http-get:*:audio/x-t" + std::to_string(i) + ":*,";
    CHECK(cp::parseSinkProtocolInfo(huge).mimes.size() <= cp::kMaxSinkEntries, "legfeljebb 256 bejegyzés");
}

static const cp::FormatCaps* fmt(const cp::SinkInfo& s, const std::string& mime) {
    for (const auto& f : s.formats)
        if (f.mime == mime) return &f;
    return nullptr;
}

/** Max ráta / bitmélység / csatornaszám a Sink-listából (valós formájú listák; ami nincs benne: ismeretlen). */
static void testSinkCaps() {
    std::printf("Streamer-képességek a Sink-listából (max ráta, bitmélység)\n");
    using cp::CapBasis;

    // Rátákkal (a gyakori nyílt forrású rendererek alakja: L16/L24 rátánként, FLAC ráta nélkül, MP3 profillal).
    // A lista SOAP-válaszon át jön (a renderer saját soapResponse-a írja, a vezérlőpont bontója olvassa).
    const std::string rated =
        "http-get:*:audio/L16;rate=44100;channels=2:DLNA.ORG_PN=LPCM,http-get:*:audio/L16;rate=48000;channels=2:DLNA.ORG_PN=LPCM,"
        "http-get:*:audio/L16;rate=96000;channels=2:*,http-get:*:audio/L16;rate=192000;channels=2:*,"
        "http-get:*:audio/L24;rate=192000;channels=2:*,http-get:*:audio/L24;rate=384000;channels=2:*,"
        "http-get:*:audio/flac:*,http-get:*:audio/x-flac:*,http-get:*:audio/mpeg:DLNA.ORG_PN=MP3,"
        "http-get:*:audio/dsf;rate=11289600:*";
    cp::SoapReply rep;
    CHECK(cp::parseSoapReply(200, soapResponse(kCmType, "GetProtocolInfo", { { "Source", "" }, { "Sink", rated } }), "GetProtocolInfo", rep)
              .empty(),
          "GetProtocolInfo-válasz bontva");
    const cp::SinkInfo s = cp::parseSinkProtocolInfo(rep.get("Sink"));
    const cp::FormatCaps* l16 = fmt(s, "audio/l16");
    const cp::FormatCaps* l24 = fmt(s, "audio/l24");
    const cp::FormatCaps* flac = fmt(s, "audio/flac");
    CHECK(l16 && l16->maxRate == 192000 && l16->rateBasis == CapBasis::Stated && l16->maxBits == 16 && l16->maxChannels == 2 &&
              !l16->rateOpen && l16->profiles == std::vector<std::string>{ "LPCM" },
          "L16: 192 kHz (kimondva), 16 bit, 2 csatorna, LPCM-profil");
    CHECK(l24 && l24->maxRate == 384000 && l24->maxBits == 24, "L24: 384 kHz, 24 bit (a bitmélység a MIME-névből)");
    CHECK(flac && flac->maxRate == 0 && flac->rateBasis == CapBasis::None && flac->rateOpen && flac->maxBits == 0,
          "FLAC: a ráta ismeretlen (a lista nem mondja meg), és az x-flac ugyanaz a formátum");
    const cp::FormatCaps* dsf = fmt(s, "audio/dsf");
    CHECK(dsf && dsf->maxRate == 11289600, "DSF: a kimondott DSD-ráta megmarad a formátumnál");
    CHECK(s.maxPcmRate == 384000 && s.maxPcmRateBasis == CapBasis::Stated && s.maxPcmBits == 24,
          "a PCM legnagyobb rátája 384 kHz / 24 bit (a DSD és az MP3 nem számít bele)");
    const cp::FormatCaps* mp3 = fmt(s, "audio/mpeg");
    CHECK(mp3 && mp3->maxRate == 0 && mp3->profiles == std::vector<std::string>{ "MP3" }, "MP3-profil: rátát nem találunk ki hozzá");

    // Ráta nélkül: csak MIME-típusok (a saját rendererünk és sok streamer így válaszol).
    const cp::SinkInfo none = cp::parseSinkProtocolInfo("http-get:*:audio/flac:*,http-get:*:audio/wav:*,http-get:*:audio/x-aiff:*");
    CHECK(none.known && none.maxPcmRate == 0 && none.maxPcmRateBasis == CapBasis::None && none.maxPcmBits == 0 && none.formats.size() == 3 &&
              fmt(none, "audio/aiff"),
          "ráta nélküli lista: ismeretlen (0, none)");
    const cp::SinkInfo own = cp::parseSinkProtocolInfo(sinkProtocolInfo());
    CHECK(own.maxPcmRate == 0 && own.maxPcmRateBasis == CapBasis::None, "a saját renderer listája: a ráta ismeretlen");

    // Csak DLNA-profil: a szabványos határ (LPCM = 48 kHz, 16 bit, 2 csatorna), „profile” jelöléssel.
    const cp::SinkInfo prof = cp::parseSinkProtocolInfo("http-get:*:audio/L16:DLNA.ORG_PN=LPCM;DLNA.ORG_FLAGS=01700000000000000000000000000000");
    CHECK(prof.maxPcmRate == 48000 && prof.maxPcmRateBasis == CapBasis::Profile && prof.maxPcmBits == 16 &&
              fmt(prof, "audio/l16")->maxChannels == 2,
          "csak LPCM-profil: 48 kHz / 16 bit, profilból");
    const cp::SinkInfo both = cp::parseSinkProtocolInfo("http-get:*:audio/L16:DLNA.ORG_PN=LPCM,http-get:*:audio/L16;rate=48000:*");
    CHECK(both.maxPcmRate == 48000 && both.maxPcmRateBasis == CapBasis::Stated, "azonos értéknél a kimondott ráta az erősebb");

    // A 4. mezőben és más kulcsnévvel megadott adatok; kis- és nagybetű.
    const cp::SinkInfo fourth =
        cp::parseSinkProtocolInfo("http-get:*:audio/flac:rate=352800;bits=24;channels=2,HTTP-GET:*:Audio/WAV;SampleRate=768000;BitsPerSample=32:*");
    CHECK(fmt(fourth, "audio/flac") && fmt(fourth, "audio/flac")->maxRate == 352800 && fmt(fourth, "audio/flac")->maxBits == 24 &&
              fmt(fourth, "audio/wav") && fmt(fourth, "audio/wav")->maxRate == 768000 && fourth.maxPcmRate == 768000 && fourth.maxPcmBits == 32,
          "rate= / bits= a 4. mezőben, SampleRate / BitsPerSample más írásmóddal");
    const cp::SinkInfo open = cp::parseSinkProtocolInfo("http-get:*:audio/L16;rate=96000:*,http-get:*:audio/L16:*");
    CHECK(open.maxPcmRate == 96000 && fmt(open, "audio/l16")->rateOpen, "ráta nélküli bejegyzés mellett: rateOpen (a határ magasabb is lehet)");

    // Hibás vagy hiányos adatok: semmi nem kerül be belőlük, a lista többi része megmarad.
    const cp::SinkInfo bad = cp::parseSinkProtocolInfo(
        "http-get:*:audio/L16;rate=abc:*,http-get:*:audio/L16;rate=-1:*,http-get:*:audio/L16;rate=99999999999:*,"
        "http-get:*:audio/L16;rate=100:*,http-get:*:audio/L16;rate=44100x:*,http-get:*:audio/L16;rate=:*,http-get:*:audio/L16;rate:*,"
        "http-get:*:audio/flac;bits=0;channels=999:*,http-get:*:audio/L99:*,http-get:*:audio/flac:DLNA.ORG_PN=<x>,"
        "rtsp-rtp-udp:*:audio/L16;rate=768000:*,http-get:*:audio/L16;rate=88200;channels=2");
    CHECK(bad.maxPcmRate == 0 && fmt(bad, "audio/l16") && fmt(bad, "audio/l16")->rateOpen && fmt(bad, "audio/l16")->maxBits == 16,
          "hibás, negatív, túl nagy / kicsi ráta, rtsp és csonka (3 mezős) bejegyzés: nem kerül be ráta");
    CHECK(fmt(bad, "audio/flac") && fmt(bad, "audio/flac")->maxBits == 0 && fmt(bad, "audio/flac")->maxChannels == 0 &&
              fmt(bad, "audio/flac")->profiles.empty(),
          "hibás bits / channels / profilnév kimarad");
    CHECK(fmt(bad, "audio/l99") && fmt(bad, "audio/l99")->maxBits == 0 && bad.maxPcmBits == 16, "audio/L99: nem PCM-bitmélység");
    CHECK(cp::parseSinkProtocolInfo("*").maxPcmRate == 0 && cp::parseSinkProtocolInfo("http-get:*:*:*").formats.empty(),
          "„bármi” lista: a ráta ismeretlen");
    std::string many;
    for (int i = 0; i < 300; ++i) many += "http-get:*:audio/x-f" + std::to_string(i) + ";rate=48000:*,";
    CHECK(cp::parseSinkProtocolInfo(many).formats.size() <= 64, "a formátumok száma korlátos");

    // A protokoll alakja (ws-protokoll.md 5.3).
    const std::string j = cp::sinkCapsJson(s);
    CHECK(j.find("\"maxRate\":384000,\"rateBasis\":\"stated\",\"maxBits\":24") != std::string::npos &&
              j.find("{\"mime\":\"audio/flac\",\"maxRate\":0,\"rateBasis\":\"none\",\"rateOpen\":true,\"bits\":0,\"channels\":0,\"profiles\":[]}") !=
                  std::string::npos &&
              j.find("\"profiles\":[\"LPCM\"]") != std::string::npos,
          "sinkCapsJson: összesítő és formátumonkénti mezők");
    CHECK(cp::sinkCapsJson(cp::SinkInfo{}) == "{\"known\":false,\"any\":false,\"maxRate\":0,\"rateBasis\":\"none\",\"maxBits\":0,\"formats\":[]}",
          "sinkCapsJson: le nem kérdezett lista");
}

static void testEvents() {
    std::printf("Események (propertyset, LastChange)\n");
    // a renderer saját eseményírója állítja elő
    const std::string avt = lastChangeXml(kAvtEventNs, { { "TransportState", "PLAYING", "" },
                                                         { "AVTransportURI", "http://192.168.1.5/m/t/1.flac?a=1&b=2", "" },
                                                         { "CurrentTrackMetaData", "<DIDL-Lite><item/></DIDL-Lite>", "" } });
    cp::Args props;
    std::map<std::string, std::string> vars;
    CHECK(cp::parsePropertySet(propertySet({ { "LastChange", avt } }), props) && props.size() == 1 && props[0].first == "LastChange" &&
              cp::parseLastChange(props[0].second, vars) && vars["TransportState"] == "PLAYING" &&
              vars["AVTransportURI"] == "http://192.168.1.5/m/t/1.flac?a=1&b=2" && vars["CurrentTrackMetaData"] == "<DIDL-Lite><item/></DIDL-Lite>",
          "AVT LastChange (kétszeres escape-pel) visszaolvasva");
    const std::string rcs = lastChangeXml(kRcsEventNs, { { "Volume", "10", "LF" }, { "Volume", "30", "Master" }, { "Mute", "1", "Master" } });
    CHECK(cp::parseLastChange(rcs, vars) && vars["Volume"] == "30" && vars["Mute"] == "1", "RCS: csak a Master csatorna");
    CHECK(cp::parseLastChange("<Event xmlns=\"x\"><InstanceID val=\"1\"><TransportState val=\"STOPPED\"/></InstanceID>"
                              "<InstanceID val=\"0\"><TransportState val=\"PAUSED_PLAYBACK\"/></InstanceID></Event>",
                              vars) &&
              vars.size() == 1 && vars["TransportState"] == "PAUSED_PLAYBACK",
          "csak az InstanceID 0");
    CHECK(!cp::parseLastChange("<Event><InstanceID val=\"0\">", vars) && !cp::parseLastChange("<!DOCTYPE x><Event/>", vars) &&
              !cp::parseLastChange("<Other/>", vars),
          "hibás LastChange: elutasítva");
    CHECK(!cp::parsePropertySet("<propertyset><property>", props) && !cp::parsePropertySet("<x/>", props) &&
              !cp::parsePropertySet(std::string(cp::kMaxNotifyBody + 1, ' '), props),
          "hibás / túl nagy propertyset: elutasítva");
}

static void testDidl() {
    std::printf("DIDL-Lite írása\n");
    cp::DidlTrack t;
    t.title = "<b>Cím & \"idéző\" 'x'</b>\x01";
    t.artist = "Előadó </dc:creator><evil/>";
    t.album = "Album]]>";
    t.url = "http://192.168.1.5:47825/m/tok/1.flac?x=1&y=2";
    t.artUri = "http://192.168.1.5:47825/m/tok/1.jpg";
    t.protocolInfo = cp::protocolInfoFor("audio/flac", "DLNA.ORG_OP=01");
    t.duration = 205.5;
    t.size = 1234;
    t.sampleRate = 96000;
    t.channels = 2;
    t.bitsPerSample = 24;
    const std::string x = cp::buildDidl(t);
    XmlNode root;
    CHECK(parseXml(x, root) && root.name == "DIDL-Lite", "jól formált XML");
    CHECK(!contains(x, "<b>") && !contains(x, "<evil/>") && !contains(x, "\x01") && contains(x, "&lt;b&gt;"), "a HTML-töredék és a vezérlőkarakter nem tör");
    DidlItem d;
    CHECK(parseDidl(x, d) && d.title == "<b>Cím & \"idéző\" 'x'</b>" && d.artist == "Előadó </dc:creator><evil/>" && d.album == "Album]]>",
          "a renderer parseDidl-je ugyanazt olvassa vissza (%s)", d.title.c_str());
    const DidlRes* r = didlResFor(d, t.url);
    CHECK(r && r->url == t.url && r->protocolInfo == "http-get:*:audio/flac:DLNA.ORG_OP=01" && r->duration == 205.5 && r->size == 1234,
          "res: cím, protocolInfo, hossz, méret");
    CHECK(d.artUri == t.artUri && d.upnpClass == "object.item.audioItem.musicTrack", "borító és osztály");
    CHECK(cp::formatDidlDuration(3725.25) == "1:02:05.250" && cp::formatDidlDuration(-3) == "0:00:00.000" &&
              cp::formatDidlDuration(0.9996) == "0:00:01.000",
          "időtartam H:MM:SS.mmm");
    cp::DidlTrack big;
    big.title = std::string(1000, 'a');
    big.url = "http://192.168.1.5/x";
    CHECK(parseDidl(cp::buildDidl(big), d) && d.title.size() <= 256, "túl hosszú cím levágva (%zu)", d.title.size());
    CHECK(cp::buildDidl(big).size() < kMaxArgBytes, "a DIDL a renderer 32 KiB-os korlátja alatt");
}

// ------------------------------------------------------------------------------------------------ címszabály

static std::string descXml(const std::string& avtCtl, const std::string& rcsCtl = "/ctl/rcs", const std::string& urlBase = "",
                           const std::string& avtEvt = "/evt/avt", bool embedded = false) {
    const std::string svcs =
        "<serviceList><service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><serviceId>urn:upnp-org:serviceId:AVTransport</serviceId>"
        "<SCPDURL>/AVTransport.xml</SCPDURL><controlURL>" + avtCtl + "</controlURL><eventSubURL>" + avtEvt + "</eventSubURL></service>"
        "<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><serviceId>urn:upnp-org:serviceId:RenderingControl</serviceId>"
        "<SCPDURL>/RenderingControl.xml</SCPDURL><controlURL>" + rcsCtl + "</controlURL><eventSubURL>/evt/rcs</eventSubURL></service>"
        "<service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><serviceId>urn:upnp-org:serviceId:ConnectionManager</serviceId>"
        "<SCPDURL>/ConnectionManager.xml</SCPDURL><controlURL>/ctl/cm</controlURL><eventSubURL>/evt/cm</eventSubURL></service></serviceList>";
    const std::string rend = "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType><friendlyName>Nappali</friendlyName>"
                             "<UDN>uuid:rend-1</UDN>" + svcs;
    std::string s = "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\">";
    if (!urlBase.empty()) s += "<URLBase>" + urlBase + "</URLBase>";
    if (embedded)
        s += "<device><deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType><friendlyName>Doboz</friendlyName><UDN>uuid:root</UDN>"
             "<serviceList><service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>/srv/avt</controlURL></service></serviceList>"
             "<deviceList><device>" + rend + "</device></deviceList></device>";
    else
        s += "<device>" + rend + "</device>";
    return s + "</root>";
}

static std::string rendererErr(const std::string& xml, cp::RendererInfo* out = nullptr) {
    streamer::DeviceDescription d;
    if (!streamer::parseDescription(xml, d)) return "parse";
    cp::RendererInfo r;
    const std::string e = cp::rendererFromDescription(d, urlOf("http://192.168.1.50:8080/dir/desc.xml"), ipOf("192.168.1.50"), r);
    if (out) *out = r;
    return e;
}

static void testUrlRule() {
    std::printf("Címszabály (SSRF)\n");
    streamer::DeviceDescription d;
    CHECK(streamer::parseDescription(descXml("/ctl/avt"), d) && d.services.size() == 3 && d.services[0].controlUrl == "/ctl/avt" &&
              d.services[0].eventSubUrl == "/evt/avt" && d.services[0].scpdUrl == "/AVTransport.xml" &&
              d.services[0].deviceType == "urn:schemas-upnp-org:device:MediaRenderer:1" && d.services[0].udn == "uuid:rend-1",
          "a leírás bővítése: SCPDURL, controlURL, eventSubURL, eszköz");
    cp::RendererInfo r;
    CHECK(rendererErr(descXml("/ctl/avt"), &r).empty() && r.svc[cp::kAvt].control.port == 8080 && r.svc[cp::kAvt].control.target == "/ctl/avt" &&
              r.svc[cp::kRcs].present && r.svc[cp::kCm].present && r.svc[cp::kAvt].hasEvent && r.svc[cp::kAvt].hasScpd && r.udn == "uuid:rend-1" &&
              r.friendlyName == "Nappali",
          "abszolút út: rendben");
    CHECK(rendererErr(descXml("ctl/avt"), &r).empty() && r.svc[cp::kAvt].control.target == "/dir/ctl/avt", "relatív út a leírás mappájához");
    CHECK(rendererErr(descXml("http://192.168.1.50:9000/x"), &r).empty() && r.svc[cp::kAvt].control.port == 9000, "ugyanaz a hoszt, más port: rendben");
    CHECK(rendererErr(descXml("http://192.168.1.51/ctl")) == "avt:mismatch", "más magáncím: avt:mismatch");
    CHECK(rendererErr(descXml("//192.168.1.99/ctl")) == "avt:mismatch", "séma nélküli más hoszt: avt:mismatch");
    CHECK(rendererErr(descXml("http://127.0.0.1:8080/ctl")) == "avt:private", "loopback: avt:private");
    CHECK(rendererErr(descXml("http://169.254.1.1/ctl")) == "avt:private", "link-local: avt:private");
    CHECK(rendererErr(descXml("http://8.8.8.8/ctl")) == "avt:private", "nyilvános cím: avt:private");
    CHECK(rendererErr(descXml("https://192.168.1.50/ctl")) == "avt:scheme", "https: avt:scheme");
    CHECK(rendererErr(descXml("file:///etc/passwd")) == "avt:scheme", "file: avt:scheme");
    CHECK(rendererErr(descXml("http://router.local/ctl")) == "avt:host", "név: avt:host");
    CHECK(rendererErr(descXml("http://192.168.1.50@8.8.8.8/ctl")) == "avt:url", "felhasználónév a címben: avt:url");
    CHECK(rendererErr(descXml("http://[::1]/ctl")) == "avt:host", "IPv6: avt:host");
    CHECK(rendererErr(descXml("http://3232235826/ctl")) == "avt:host", "decimális IP-alak: avt:host");
    CHECK(rendererErr(descXml("")) == "avt:empty", "üres controlURL: avt:empty");
    CHECK(rendererErr(descXml("/ctl/avt", "/ctl/rcs", "http://10.0.0.1/")) == "urlbase:mismatch", "URLBase más hosztra: elutasítva");
    CHECK(rendererErr(descXml("ctl", "/ctl/rcs", "http://192.168.1.50:7000/base/"), &r).empty() && r.svc[cp::kAvt].control.port == 7000 &&
              r.svc[cp::kAvt].control.target == "/base/ctl",
          "URLBase ugyanarra a hosztra: alapcím");
    CHECK(rendererErr(descXml("/ctl/avt", "http://192.168.1.77/rcs"), &r).empty() && !r.svc[cp::kRcs].present &&
              std::find(r.warnings.begin(), r.warnings.end(), "rcs:mismatch") != r.warnings.end(),
          "rossz RenderingControl-cím: a szolgáltatás kimarad, az AVT használható");
    CHECK(rendererErr(descXml("/ctl/avt", "/ctl/rcs", "", "http://127.0.0.1/evt"), &r).empty() && !r.svc[cp::kAvt].hasEvent &&
              std::find(r.warnings.begin(), r.warnings.end(), "avt-event:private") != r.warnings.end(),
          "rossz eventSubURL: nincs esemény (lekérdezés marad)");
    CHECK(rendererErr(descXml("/ctl/avt", "/ctl/rcs", "", "/evt/avt", true), &r).empty() && r.udn == "uuid:rend-1" &&
              r.svc[cp::kAvt].control.target == "/ctl/avt",
          "beágyazott MediaRenderer: a saját szolgáltatásai (nem a gyökéreszközé)");
    CHECK(rendererErr("<root><device><deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType></device></root>") == "notrenderer",
          "nem renderer: notrenderer");
    std::unique_ptr<cp::RendererClient> c;
    CHECK(cp::prepareRenderer("http://192.168.1.50:8080/desc.xml", ipOf("192.168.1.51"), c) == "location:mismatch" && !c,
          "a LOCATION nem a válasz forrása: hálózat nélkül elutasítva");
    CHECK(cp::prepareRenderer("http://127.0.0.1:8080/desc.xml", ipOf("127.0.0.1"), c) == "location:private", "loopback LOCATION: elutasítva");
    streamer::HttpMessage m;
    CHECK(streamer::httpExchange(ipOf("127.0.0.1"), 1, "SUBSCRIBE", "/x", { { "SID", "uuid:a\r\nX-Evil: 1" } }, "", 100, 100, m) == "header" &&
              streamer::httpExchange(ipOf("127.0.0.1"), 1, "GET", "/a b", {}, "", 100, 100, m) == "target" &&
              streamer::httpExchange(ipOf("127.0.0.1"), 1, "GET", "/x\r\nHost: y", {}, "", 100, 100, m) == "target",
          "fejléc-befecskendezés: elutasítva a kapcsolódás előtt");
}

// ------------------------------------------------------------------------------------------------ szkriptelt szerver

static std::string httpResp(int code, const std::string& body, const std::string& extra = "") {
    return "HTTP/1.1 " + std::to_string(code) + " X\r\nContent-Type: text/xml\r\nContent-Length: " + std::to_string(body.size()) + "\r\n" +
           extra + "Connection: close\r\n\r\n" + body;
}

static cp::RendererInfo loopInfo(int port) {
    cp::RendererInfo info;
    info.ip = ipOf("127.0.0.1");
    const std::string b = "http://127.0.0.1:" + std::to_string(port);
    for (int k = 0; k < 3; ++k) {
        static const char* kT[3] = { kAvtType, kRcsType, kCmType };
        static const char* kK[3] = { "avt", "rcs", "cm" };
        info.svc[k].type = kT[k];
        info.svc[k].present = info.svc[k].hasEvent = info.svc[k].hasScpd = true;
        info.svc[k].control = urlOf(b + "/ctl/" + kK[k]);
        info.svc[k].event = urlOf(b + "/evt/" + kK[k]);
        info.svc[k].scpd = urlOf(b + "/scpd/" + kK[k]);
    }
    return info;
}

static void testClientScript() {
    std::printf("Kliens egy szkriptelt szerver ellen (loopback)\n");
    ScriptServer srv;
    if (!srv.start(ipOf("127.0.0.1"))) { CHECK(false, "a próbaszerver nem indul"); return; }
    std::mutex sm;
    std::string next;   // a következő válasz (üres: hallgat)
    srv.reply = [&](const std::string&) { std::lock_guard<std::mutex> lk(sm); return next; };
    auto respond = [&](const std::string& r) { std::lock_guard<std::mutex> lk(sm); next = r; };
    cp::RendererClient c(loopInfo(srv.port), 600);

    respond(httpResp(500, soapFault(718)));
    cp::Result r = c.play();
    CHECK(r.err == "upnp" && r.upnp == 718, "UPnPError 718 a hálózaton át (%s %d)", r.err.c_str(), r.upnp);
    {
        const auto lg = srv.log();
        const std::string& rq = lg.back();
        const size_t he = rq.find("\r\n\r\n");
        HttpRequest h;
        SoapRequest sr;
        CHECK(he != std::string::npos && parseRequestHead(rq.substr(0, he), h) && h.method == "POST" && h.path == "/ctl/avt" &&
                  h.get("soapaction") == std::string("\"") + kAvtType + "#Play\"" && contains(h.get("content-type"), "text/xml") &&
                  parseSoapRequest(rq.substr(he + 4), h.get("soapaction"), sr) && sr.arg("InstanceID") == "0" && sr.arg("Speed") == "1",
              "a kérés: POST a controlURL-re, SOAPACTION, InstanceID 0, Speed 1");
    }
    respond(httpResp(200, soapResponse(kAvtType, "GetPositionInfo",
                                       { { "Track", "1" }, { "TrackDuration", "NOT_IMPLEMENTED" }, { "TrackMetaData", "" },
                                         { "TrackURI", "http://x/1.flac" }, { "RelTime", "0:01:02.500" }, { "AbsTime", "NOT_IMPLEMENTED" } })));
    cp::PositionInfo pi;
    CHECK(c.getPositionInfo(pi).ok() && pi.track == 1 && pi.durSec < 0 && pi.relSec == 62.5 && pi.uri == "http://x/1.flac",
          "GetPositionInfo: NOT_IMPLEMENTED hossz -1, RelTime 62,5 s");
    respond(httpResp(200, soapResponse(kRcsType, "GetVolume", { { "CurrentVolume", "abc" } })));
    int vol = -1;
    CHECK(c.getVolume(vol).err == "value" && vol == -1, "hibás hangerőérték: value");
    respond(httpResp(200, "<?xml version=\"1.0\"?><!DOCTYPE x [<!ENTITY a \"b\">]><s:Envelope/>"));
    CHECK(c.stop().err == "xml", "DOCTYPE a válaszban: xml");
    respond("HTTP/1.1 302 Found\r\nLocation: http://8.8.8.8/\r\nContent-Length: 0\r\n\r\n");
    CHECK(c.stop().err == "redirect", "átirányítás: nem követi");
    respond("HTTP/1.1 200 OK\r\nContent-Length: 999999\r\n\r\n");
    CHECK(c.stop().err == "size", "túl nagy válasz: size");
    respond(httpResp(200, soapResponse(kAvtType, "Pause", {})));
    CHECK(c.stop().err == "response", "más művelet válasza: response");
    respond("");
    srv.silentMs = 2000;
    const auto t0 = Clock::now();
    r = c.pause();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    CHECK(r.err == "timeout" && ms < 1500, "időtúllépés (%s, %lld ms; korlát 600 ms)", r.err.c_str(), static_cast<long long>(ms));
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));   // a szerver elengedi a hallgató kapcsolatot
    // SCPD: Seek és SetNext nélkül → a kliens nem is küldi
    respond(httpResp(200, "<scpd><actionList><action><name>Play</name></action><action><name>Stop</name></action>"
                          "<action><name>SetAVTransportURI</name></action></actionList></scpd>"));
    c.loadScpd();
    const cp::Caps caps = c.caps();
    const size_t before = srv.count();
    CHECK(caps.avtKnown && !caps.seek && !caps.next && !caps.pause && c.seek(10).err == "unsupported" &&
              c.setNextAVTransportURI("http://x", "").err == "unsupported" && srv.count() == before,
          "az SCPD-ben nem szereplő műveletet nem küldi (unsupported)");
    c.cancel();
    CHECK(c.play().err == "cancel", "megszakítás után: cancel");
}

static void testSubscriberScript() {
    std::printf("GENA-feliratkozó (szkriptelt szerver)\n");
    ScriptServer srv;
    if (!srv.start(ipOf("127.0.0.1"))) { CHECK(false, "a próbaszerver nem indul"); return; }
    std::mutex sm;
    int renewReply = 200;
    int subs = 0;
    srv.reply = [&](const std::string& rq) -> std::string {
        std::lock_guard<std::mutex> lk(sm);
        if (rq.rfind("UNSUBSCRIBE", 0) == 0) return httpResp(200, "");
        if (rq.rfind("SUBSCRIBE", 0) != 0) return httpResp(404, "");
        const bool isRenew = contains(rq, "\r\nSID: ");
        if (isRenew && renewReply != 200) return httpResp(renewReply, "");
        // csak az első feliratkozás kap rövid (2 s) időt: annak megújítása magától jön; utána 300 s, hogy a háttérbeli
        // megújítás ne zavarja a kézi lépéseket
        if (isRenew) {
            const size_t p = rq.find("\r\nSID: ") + 7;
            return httpResp(200, "", "SID: " + rq.substr(p, rq.find("\r\n", p) - p) + "\r\nTIMEOUT: Second-300\r\n");
        }
        ++subs;
        return httpResp(200, "", "SID: uuid:sub-" + std::to_string(subs) + "\r\nTIMEOUT: Second-" + (subs == 1 ? "2" : "300") + "\r\n");
    };
    EventLog log;
    cp::EventSubscriber::Options o;
    o.timeoutMs = 800;
    o.requestSec = 300;
    auto sub = std::make_unique<cp::EventSubscriber>(loopInfo(srv.port), [&](int s, const std::map<std::string, std::string>& v, bool rs) { log.add(s, v, rs); }, o);
    CHECK(sub->subscribe(cp::kAvt, "ftp://127.0.0.1/x").err == "callback" && sub->subscribe(cp::kAvt, "http://[::1]/x").err == "callback",
          "rossz visszahívási cím: callback");
    cp::Result r = sub->subscribe(cp::kAvt, "http://127.0.0.1:5555/e/tok");
    CHECK(r.ok() && sub->sid(cp::kAvt) == "uuid:sub-1" && sub->timeoutSec(cp::kAvt) == 2 && sub->state(cp::kAvt) == cp::EventSubscriber::State::Active,
          "SUBSCRIBE: SID és TIMEOUT a válaszból (%s)", r.err.c_str());
    {
        const auto lg = srv.log();
        CHECK(!lg.empty() && lg.back().rfind("SUBSCRIBE /evt/avt HTTP/1.1", 0) == 0 && contains(lg.back(), "CALLBACK: <http://127.0.0.1:5555/e/tok>") &&
                  contains(lg.back(), "NT: upnp:event") && contains(lg.back(), "TIMEOUT: Second-300") && !contains(lg.back(), "\r\nSID:"),
              "a kérés: CALLBACK, NT, TIMEOUT (SID nélkül)");
    }
    CHECK(waitFor([&] { return sub->renewals(cp::kAvt) >= 1; }, 3000), "megújítás magától a TIMEOUT felénél (2 s → ~1 s)");
    {
        const auto lg = srv.log();
        bool renewOk = false;
        for (const auto& q : lg)
            if (q.rfind("SUBSCRIBE /evt/avt", 0) == 0 && contains(q, "SID: uuid:sub-1") && !contains(q, "CALLBACK") && !contains(q, "\r\nNT:"))
                renewOk = true;
        CHECK(renewOk && sub->sid(cp::kAvt) == "uuid:sub-1", "a megújítás: SID-del, CALLBACK és NT nélkül; a SID marad");
    }
    // NOTIFY ellenőrzése
    const uint32_t lo = ipOf("127.0.0.1");
    auto notify = [&](const std::string& sid, const std::string& seq, const std::string& body, const char* method = "NOTIFY",
                      const char* nt = "upnp:event", const char* nts = "upnp:propchange") {
        cp::NotifyRequest n;
        n.method = method;
        if (nt) n.headers["nt"] = nt;
        if (nts) n.headers["nts"] = nts;
        if (!sid.empty()) n.headers["sid"] = sid;
        if (!seq.empty()) n.headers["seq"] = seq;
        n.body = body;
        return n;
    };
    const std::string ev = propertySet({ { "LastChange", lastChangeXml(kAvtEventNs, { { "TransportState", "PLAYING", "" } }) } });
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", ev), ipOf("192.168.1.66")) == 403, "más címről: 403");
    CHECK(sub->onNotify(notify("uuid:nincs", "0", ev), lo) == 412, "ismeretlen SID: 412");
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", ev, "NOTIFY", "upnp:other"), lo) == 412, "rossz NT: 412");
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", ev, "NOTIFY", "upnp:event", "ssdp:alive"), lo) == 412, "rossz NTS: 412");
    CHECK(sub->onNotify(notify("uuid:sub-1", "", ev), lo) == 400 && sub->onNotify(notify("uuid:sub-1", "0", ev, "NOTIFY", nullptr), lo) == 400,
          "hiányzó SEQ / NT: 400");
    CHECK(sub->onNotify(notify("uuid:sub-1", "-1", ev), lo) == 400 && sub->onNotify(notify("uuid:sub-1", "99999999999", ev), lo) == 400,
          "hibás SEQ: 400");
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", ev, "GET"), lo) == 405, "nem NOTIFY: 405");
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", std::string(cp::kMaxNotifyBody + 1, 'x')), lo) == 413, "64 KiB fölött: 413");
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", "<!DOCTYPE x><propertyset/>"), lo) == 400, "rosszindulatú törzs: 400");
    CHECK(log.size() == 0, "elutasított NOTIFY-ból nincs esemény");
    CHECK(sub->onNotify(notify("uuid:sub-1", "0", ev), lo) == 200 && log.seen(cp::kAvt, "TransportState", "PLAYING"), "érvényes NOTIFY: esemény");
    bool resync = false;
    CHECK(sub->onNotify(notify("uuid:sub-1", "5", ev), lo) == 200, "SEQ-ugrás (1 helyett 5): elfogadva");
    {
        std::lock_guard<std::mutex> lk(log.m);
        resync = std::get<2>(log.ev.back());
    }
    CHECK(resync, "SEQ-ugrásnál resync jelzés (a hívó lekérdez)");
    // 412 a megújításra: új feliratkozás ugyanarra a címre
    {
        std::lock_guard<std::mutex> lk(sm);
        renewReply = 412;
    }
    r = sub->renewNow(cp::kAvt);
    CHECK(r.ok() && sub->sid(cp::kAvt) == "uuid:sub-2" && sub->state(cp::kAvt) == cp::EventSubscriber::State::Active,
          "412 a megújításra: újra-feliratkozás, új SID (%s)", sub->sid(cp::kAvt).c_str());
    CHECK(sub->onNotify(notify("uuid:sub-1", "6", ev), lo) == 412, "a régi SID ezután 412");
    // a megújítás tartósan hibás: Failed (a hívó lekérdezésre vált)
    {
        std::lock_guard<std::mutex> lk(sm);
        renewReply = 500;
    }
    for (int i = 0; i < 3; ++i) sub->renewNow(cp::kAvt);
    CHECK(sub->state(cp::kAvt) == cp::EventSubscriber::State::Failed, "többszöri sikertelen megújítás: Failed");
    {
        std::lock_guard<std::mutex> lk(sm);
        renewReply = 200;
    }
    CHECK(sub->subscribe(cp::kRcs, "http://127.0.0.1:5555/e/rcs").ok(), "RenderingControl-feliratkozás");
    sub->stop();
    {
        const auto lg = srv.log();
        bool unsub = false;
        for (const auto& q : lg)
            if (q.rfind("UNSUBSCRIBE /evt/rcs", 0) == 0 && contains(q, "SID: uuid:sub-")) unsub = true;
        CHECK(unsub && sub->state(cp::kRcs) == cp::EventSubscriber::State::None, "leállításkor UNSUBSCRIBE a SID-del");
    }
    // hibás válaszok
    srv.reply = [&](const std::string&) { return httpResp(200, ""); };   // SID nélkül
    cp::EventSubscriber s2(loopInfo(srv.port), nullptr, o);
    CHECK(s2.subscribe(cp::kAvt, "http://127.0.0.1:5555/e").err == "sid", "SID nélküli válasz: sid");
    srv.reply = [&](const std::string&) { return httpResp(200, "", "SID: uuid:a\x01b\r\n"); };
    CHECK(s2.subscribe(cp::kAvt, "http://127.0.0.1:5555/e").err == "sid", "vezérlőkarakter a SID-ben: sid");
    srv.reply = [&](const std::string&) { return httpResp(503, ""); };
    r = s2.subscribe(cp::kAvt, "http://127.0.0.1:5555/e");
    CHECK(r.err == "status" && r.upnp == 503, "503: status");
    CHECK(cp::parseTimeoutHeader("Second-1800") == 1800 && cp::parseTimeoutHeader("second-5") == 5 && cp::parseTimeoutHeader("infinite") == 1800 &&
              cp::parseTimeoutHeader("Second-0") == -1 && cp::parseTimeoutHeader("Second-x") == -1 && cp::parseTimeoutHeader("") == -1 &&
              cp::parseTimeoutHeader("Second-99999999") == 86400,
          "TIMEOUT-fejléc");
}

// ------------------------------------------------------------------------------------------------ önvezérlés

/** Elérhető-e a saját cím a teszt saját socketjeiről (alkalmazásonkénti tűzfal ezt tilthatja). */
static bool selfReachable(uint32_t ip, int port) {
    std::string body;
    const std::string e = streamer::httpRequest(ip, static_cast<uint16_t>(port), "GET", "/probe", "", "", 1 << 20, 2000, body);
    return e.empty() || e == "status";
}

static void testSelfControl(const Iface& ifc, bool require) {
    std::printf("Önvezérlés: a vezérlőpont a saját rendererünket vezérli (%s)\n", v4Text(ifc.ip).c_str());
    const std::string flac = readFile(kData + "/player_stereo44.flac");
    if (flac.empty()) { CHECK(false, "a tesztfájl hiányzik"); return; }
    FileServer files;
    files.body = flac;
    if (!files.start(ifc.ip)) { CHECK(false, "a fájlszerver nem indul"); return; }
    if (!selfReachable(ifc.ip, files.port)) {
        std::printf("  (a teszt nem tud kapcsolódni a saját címére – a gép tűzfala? –, az önvezérlés kimarad)\n");
        CHECK(!require, "AQ_CP_REQUIRE_SELF=1: az önvezérlésnek futnia kell");
        return;
    }
    const std::string media = "http://" + v4Text(ifc.ip) + ":" + std::to_string(files.port);

    FakePlayer fp;
    Renderer rend(fp);
    UpnpServer server(rend);
    UpnpServer::Config sc;
    sc.name = "Önvezérlés teszt";
    sc.uuid = stableUuid("cp-teszt");
    sc.port = 28720;   // az ideiglenes porttartományok alatt (lásd test_upnp)
    // A helyi háló valódi vezérlői az SSDP-hirdetésből felfedezik a teszt rendererét és feliratkoznak rá:
    // a renderer csak a saját címünket engedi be, így a feliratkozók száma a mieinké.
    sc.allow = { ifc.ip };
    std::string err;
    if (!server.start(sc, err)) { CHECK(false, "a renderer nem indul (%s)", err.c_str()); return; }
    const std::string location = "http://" + v4Text(ifc.ip) + ":" + std::to_string(server.port()) + "/description.xml";

    // előkészítés: leírás, SCPD, GetProtocolInfo
    std::unique_ptr<cp::RendererClient> c;
    cp::SinkInfo sink;
    err = cp::prepareRenderer(location, ifc.ip, c, &sink);
    CHECK(err.empty() && c, "előkészítés: leírás + SCPD + GetProtocolInfo (%s)", err.c_str());
    if (!c) return;
    const cp::Caps caps = c->caps();
    CHECK(c->info().udn == "uuid:" + sc.uuid && c->info().friendlyName == "Önvezérlés teszt" && c->info().warnings.empty(),
          "az UDN és a név a leírásból");
    CHECK(caps.avtKnown && caps.rcsKnown && caps.seek && caps.next && caps.pause && caps.volume && caps.mute,
          "képességek az SCPD-ből: Seek, SetNext, Pause, hangerő, némítás");
    CHECK(sink.known && cp::sinkAccepts(sink, "audio/flac") && !cp::sinkAccepts(sink, "video/mp4"), "Sink: flac igen, videó nem");
    CHECK(sink.maxPcmRate == 0 && sink.maxPcmRateBasis == cp::CapBasis::None && !sink.formats.empty(),
          "Sink (GetProtocolInfo a hálózaton): a ráta ismeretlen, mert a renderer nem mondja meg");

    // GENA (a visszahívási szerver a feliratkozó előtt áll le: a deklaráció sorrendje miatt)
    EventLog log;
    cp::EventSubscriber sub(c->info(), [&](int s, const std::map<std::string, std::string>& v, bool rs) { log.add(s, v, rs); });
    NotifyServer ns;
    ns.handler = [&](const cp::NotifyRequest& rq, uint32_t peer) { return sub.onNotify(rq, peer); };
    if (!ns.start(ifc.ip)) { CHECK(false, "a visszahívási szerver nem indul"); return; }
    cp::Result r = sub.subscribe(cp::kAvt, ns.url("/e/avt"));
    CHECK(r.ok() && !sub.sid(cp::kAvt).empty() && sub.timeoutSec(cp::kAvt) == 1800, "AVTransport-feliratkozás (%s)", r.err.c_str());
    r = sub.subscribe(cp::kRcs, ns.url("/e/rcs"));
    CHECK(r.ok() && server.subscriptions() == 2, "RenderingControl-feliratkozás (%s)", r.err.c_str());
    CHECK(waitFor([&] { return log.seen(cp::kAvt, "TransportState", "NO_MEDIA_PRESENT"); }, 5000), "kezdő esemény: NO_MEDIA_PRESENT");
    CHECK(waitFor([&] { return log.seen(cp::kRcs, "Volume", "50"); }, 5000), "kezdő esemény: hangerő 50");
    cp::TransportInfo ti;
    CHECK(c->getTransportInfo(ti).ok() && ti.state == "NO_MEDIA_PRESENT" && ti.status == "OK", "GetTransportInfo");

    // SetAVTransportURI + Play
    cp::DidlTrack t1;
    t1.title = "Első <b>&</b> \"szám\"";
    t1.artist = "Előadó";
    t1.album = "Album";
    t1.url = media + "/1.flac";
    t1.protocolInfo = cp::protocolInfoFor("audio/flac");
    t1.duration = 10.0;
    t1.size = flac.size();
    r = c->setAVTransportURI(t1.url, cp::buildDidl(t1));
    CHECK(r.ok(), "SetAVTransportURI (%s %d)", r.err.c_str(), r.upnp);
    cp::MediaInfo mi;
    DidlItem back;
    CHECK(c->getMediaInfo(mi).ok() && mi.currentUri == t1.url && mi.nrTracks == 1 && parseDidl(mi.currentMeta, back) && back.title == t1.title,
          "GetMediaInfo: a cím és a DIDL (HTML-töredékkel) visszaolvasva");
    size_t mk = log.mark();
    r = c->play();
    CHECK(r.ok(), "Play (%s %d)", r.err.c_str(), r.upnp);
    CHECK(waitFor([&] { return log.seen(cp::kAvt, "TransportState", "PLAYING", mk); }, 10000), "esemény: PLAYING");
    {
        std::lock_guard<std::mutex> lk(fp.m);
        CHECK(readFile(fp.openedPath) == flac, "a renderer a mi címünkről töltötte le a fájlt, bájtra egyezik");
    }
    CHECK(waitFor([&] { return log.seen(cp::kAvt, "AVTransportURI", t1.url); }, 3000), "esemény: AVTransportURI");
    cp::PositionInfo pi;
    CHECK(c->getPositionInfo(pi).ok() && pi.track == 1 && pi.uri == t1.url && pi.durSec == 10.0, "GetPositionInfo");
    r = c->seek(3.0);
    CHECK(r.ok() && fp.lastSeek == 3.0, "Seek 0:00:03 (%s %d)", r.err.c_str(), r.upnp);
    CHECK(c->seek(3600).upnp == 711, "Seek a szám végén túl: 711");

    // SetNext + szünetmentes átlépés
    const uint64_t firstToken = fp.currentToken();
    int drops0;
    {
        std::lock_guard<std::mutex> lk(fp.m);
        drops0 = fp.drops;
    }
    cp::DidlTrack t2 = t1;
    t2.title = "Második";
    t2.url = media + "/2.flac";
    r = c->setNextAVTransportURI(t2.url, cp::buildDidl(t2));
    CHECK(r.ok(), "SetNextAVTransportURI (%s %d)", r.err.c_str(), r.upnp);
    CHECK(waitFor([&] { std::lock_guard<std::mutex> lk(fp.m); return fp.drops >= drops0 + 2; }, 10000), "a következő szám letöltve (a lejátszó újra kérdez)");
    std::string np;
    uint64_t nt = 0;
    CHECK(rend.nextFor(firstToken, np, nt) && readFile(np) == flac, "a lejátszó megkapja a következő fájlt");
    {
        std::lock_guard<std::mutex> lk(fp.m);
        fp.token = nt;   // a lejátszó szünetmentesen átlépett
    }
    CHECK(waitFor([&] { cp::MediaInfo m2; return c->getMediaInfo(m2).ok() && m2.currentUri == t2.url && m2.nextUri.empty(); }, 5000),
          "átlépés után: CurrentURI a második, NextURI üres");
    CHECK(waitFor([&] { return log.seen(cp::kAvt, "AVTransportURI", t2.url); }, 5000), "esemény: az új AVTransportURI");

    // hangerő, némítás
    mk = log.mark();
    r = c->setVolume(30);
    int vol = -1;
    CHECK(r.ok() && fp.vol == 30 && c->getVolume(vol).ok() && vol == 30, "SetVolume / GetVolume 30");
    CHECK(waitFor([&] { return log.seen(cp::kRcs, "Volume", "30", mk); }, 5000), "esemény: hangerő 30");
    bool mu = false;
    CHECK(c->setMute(true).ok() && fp.mute == 1 && c->getMute(mu).ok() && mu, "SetMute / GetMute");
    CHECK(c->setMute(false).ok() && fp.mute == 0, "némítás vissza");

    // Pause, Play, Stop
    mk = log.mark();
    CHECK(c->pause().ok() && waitFor([&] { return log.seen(cp::kAvt, "TransportState", "PAUSED_PLAYBACK", mk); }, 5000), "Pause: esemény PAUSED_PLAYBACK");
    CHECK(c->getTransportInfo(ti).ok() && ti.state == "PAUSED_PLAYBACK", "GetTransportInfo: PAUSED_PLAYBACK");
    mk = log.mark();
    CHECK(c->play().ok() && fp.state() == PlayerPort::St::Playing && waitFor([&] { return log.seen(cp::kAvt, "TransportState", "PLAYING", mk); }, 5000),
          "folytatás: esemény PLAYING");
    mk = log.mark();
    CHECK(c->stop().ok() && waitFor([&] { return log.seen(cp::kAvt, "TransportState", "STOPPED", mk); }, 5000) && fp.state() == PlayerPort::St::Idle,
          "Stop: esemény STOPPED, a lejátszó áll");

    // hibakódok a renderertől
    r = c->setAVTransportURI("http://127.0.0.1/x.flac", "");
    CHECK(r.err == "upnp" && r.upnp == 716, "tiltott médiacím: 716 (%s %d)", r.err.c_str(), r.upnp);
    cp::DidlTrack v = t1;
    v.url = media + "/v.mp4";
    v.protocolInfo = cp::protocolInfoFor("video/mp4");
    r = c->setAVTransportURI(v.url, cp::buildDidl(v));
    CHECK(r.err == "upnp" && r.upnp == 714, "videó MIME: 714");

    // megújítás és leiratkozás
    const std::string sid = sub.sid(cp::kAvt);
    r = sub.renewNow(cp::kAvt);
    CHECK(r.ok() && sub.sid(cp::kAvt) == sid && sub.renewals(cp::kAvt) == 1, "megújítás a valódi renderernél (a SID marad)");
    sub.stop();
    CHECK(waitFor([&] { return server.subscriptions() == 0; }, 3000), "leiratkozás: a renderernél nincs feliratkozó");
    server.stop();
    std::printf("  (fájlkérések: %d, NOTIFY: %d)\n", files.requests.load(), ns.received.load());
}

// ------------------------------------------------------------------------------------------------ élő mód

/** A futó (elszigetelt) motor renderere ellen: --live http://<magáncím>:<port>/description.xml */
static int runLive(const std::string& location) {
    std::printf("Élő próba: %s\n", location.c_str());
    radio::RadioUrl u;
    uint32_t ip = 0;
    if (!radio::parseRadioUrl(location, u, nullptr) || !parseV4(u.host, ip)) { CHECK(false, "hibás cím"); return 1; }
    const Iface* ifc = nullptr;
    const auto ifs = privateIfaces();
    for (const auto& f : ifs)
        if (f.contains(ip)) ifc = &f;
    if (!ifc) { CHECK(false, "a cím nincs egyik magánhálózati interfész alhálózatában sem"); return 1; }
    const std::string flac = readFile(kData + "/player_stereo44.flac");
    FileServer files;
    files.body = flac;
    if (flac.empty() || !files.start(ifc->ip)) { CHECK(false, "a fájlszerver nem indul"); return 1; }
    std::unique_ptr<cp::RendererClient> c;
    cp::SinkInfo sink;
    const std::string err = cp::prepareRenderer(location, ip, c, &sink);
    CHECK(err.empty() && c, "előkészítés (%s)", err.c_str());
    if (!c) return 1;
    const cp::Caps caps = c->caps();
    std::printf("  renderer: %s (%s), seek=%d next=%d volume=%d, Sink: %zu típus\n", c->info().friendlyName.c_str(), c->info().udn.c_str(),
                caps.seek, caps.next, caps.volume, sink.mimes.size());
    CHECK(sink.known && cp::sinkAccepts(sink, "audio/flac"), "Sink: flac");
    const std::string capsJson = cp::sinkCapsJson(sink);
    std::printf("  képességek: %.300s%s\n", capsJson.c_str(), capsJson.size() > 300 ? "…" : "");
    std::printf("  max PCM-ráta: %s\n", sink.maxPcmRate ? (std::to_string(sink.maxPcmRate) + " Hz (" + cp::capBasisName(sink.maxPcmRateBasis) + ")").c_str()
                                                        : "ismeretlen (a streamer nem mondja meg)");
    EventLog log;
    cp::EventSubscriber sub(c->info(), [&](int s, const std::map<std::string, std::string>& v, bool rs) { log.add(s, v, rs); });
    NotifyServer ns;
    ns.handler = [&](const cp::NotifyRequest& rq, uint32_t peer) { return sub.onNotify(rq, peer); };
    CHECK(ns.start(ifc->ip), "visszahívási szerver");
    CHECK(sub.subscribe(cp::kAvt, ns.url("/e/avt")).ok() && sub.subscribe(cp::kRcs, ns.url("/e/rcs")).ok(), "feliratkozás (AVT, RCS)");
    CHECK(waitFor([&] { return log.size() >= 2; }, 5000), "kezdő események megjöttek");
    int vol0 = -1;
    CHECK(c->getVolume(vol0).ok(), "GetVolume (%d)", vol0);
    cp::DidlTrack t;
    t.title = "Élő próba <b>&</b>";
    t.artist = "Aqulify teszt";
    t.url = "http://" + v4Text(ifc->ip) + ":" + std::to_string(files.port) + "/live.flac";
    t.protocolInfo = cp::protocolInfoFor("audio/flac");
    t.size = flac.size();
    cp::Result r = c->setAVTransportURI(t.url, cp::buildDidl(t));
    CHECK(r.ok(), "SetAVTransportURI (%s %d)", r.err.c_str(), r.upnp);
    size_t mk = log.mark();
    r = c->play();
    CHECK(r.ok(), "Play (%s %d)", r.err.c_str(), r.upnp);
    CHECK(waitFor([&] { return log.seen(cp::kAvt, "TransportState", "PLAYING", mk); }, 15000), "esemény: PLAYING (a motor lejátssza)");
    CHECK(files.requests.load() >= 1, "a motor a mi címünkről töltött le (%d kérés)", files.requests.load());
    cp::PositionInfo pi;
    CHECK(c->getPositionInfo(pi).ok() && pi.uri == t.url, "GetPositionInfo (rel %.2f s, hossz %.2f s)", pi.relSec, pi.durSec);
    mk = log.mark();
    CHECK(c->setVolume(20).ok() && waitFor([&] { return log.seen(cp::kRcs, "Volume", "20", mk); }, 5000), "SetVolume 20: esemény");
    mk = log.mark();
    CHECK(c->pause().ok() && waitFor([&] { return log.seen(cp::kAvt, "TransportState", "PAUSED_PLAYBACK", mk); }, 5000), "Pause: esemény");
    mk = log.mark();
    CHECK(c->stop().ok() && waitFor([&] { return log.seen(cp::kAvt, "TransportState", "STOPPED", mk); }, 5000), "Stop: esemény");
    if (vol0 >= 0) c->setVolume(vol0);
    CHECK(sub.renewNow(cp::kAvt).ok(), "megújítás");
    sub.stop();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nAZ ÉLŐ PRÓBA SIKERES\n", g_fail);
    return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
    net::startup();
    if (argc == 3 && std::string(argv[1]) == "--live") {
        const int rc = runLive(argv[2]);
        net::cleanup();
        return rc;
    }
    const bool require = std::getenv("AQ_CP_REQUIRE_SELF") && std::string(std::getenv("AQ_CP_REQUIRE_SELF")) == "1";
    testSoap();
    testScpdAndSink();
    testSinkCaps();
    testEvents();
    testDidl();
    testUrlRule();
    testClientScript();
    testSubscriberScript();
    const auto ifs = privateIfaces();
    if (ifs.empty()) {
        std::printf("(nincs magánhálózati cím: az önvezérlés kimarad)\n");
        CHECK(!require, "AQ_CP_REQUIRE_SELF=1: az önvezérlésnek futnia kell");
    } else {
        testSelfControl(ifs.front(), require);
    }
    net::cleanup();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nMINDEN TESZT SIKERES\n", g_fail);
    return g_fail ? 1 : 0;
}
