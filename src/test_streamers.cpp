// A streamer-felderítés tesztje (1.1): rögzített SSDP-, mDNS-, LMS-, XML- és JSON-csomagok a valódi bontókon át,
// a rossz esetek (csonka csomag, nyilvános és idegen hostú LOCATION, túl nagy XML, átirányítás, ismeretlen TXT),
// az összevonás szabályai, a valódi HTTP-lekérés egy helyi próbaszerverrel (loopback), és – ha a gépnek van
// magánhálózati címe – a teljes SSDP- és LMS-felderítés helyi ál-eszközökkel.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "mdns_browser.hpp"
#include "net_compat.hpp"
#include "ssdp_search.hpp"
#include "streamer_discovery.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::streamer;
using Clock = std::chrono::steady_clock;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); std::fflush(stdout); } while (0)

static bool contains(const std::string& s, const std::string& t) { return s.find(t) != std::string::npos; }
static uint32_t ipOf(const char* s) { uint32_t v = 0; upnp::parseV4(s, v); return v; }

// ------------------------------------------------------------------ rögzített csomagok

static const char* kRendererXml =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
    "<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><specVersion><major>1</major><minor>0</minor></specVersion>"
    "<device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
    "<friendlyName>Nappali &amp; Konyha</friendlyName><manufacturer>Példa Audio</manufacturer>"
    "<modelName>Streamer X1</modelName><modelNumber>X1</modelNumber><serialNumber>SN-998877</serialNumber>"
    "<macAddress>00:11:22:33:44:55</macAddress>"
    "<UDN>uuid:11111111-2222-3333-4444-555555555555</UDN>"
    "<serviceList><service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType></service>"
    "<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType></service></serviceList>"
    "<deviceList><device><deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType>"
    "<UDN>uuid:aaaaaaaa-0000-0000-0000-000000000001</UDN>"
    "<serviceList><service><serviceType>urn:av-openhome-org:service:Product:1</serviceType></service></serviceList>"
    "</device></deviceList></device></root>";

struct Rr { std::string name; uint16_t type; std::vector<uint8_t> rdata; };
static std::vector<uint8_t> nameBytes(const std::string& n) { std::vector<uint8_t> b; dns_packet::appendDnsName(b, n); return b; }
static Rr ptr(const std::string& type, const std::string& inst) { return { type, 12, nameBytes(inst) }; }
static Rr srv(const std::string& inst, uint16_t port, const std::string& host) {
    std::vector<uint8_t> r = { 0, 0, 0, 0 };
    dns_packet::appendU16(r, port);
    auto h = nameBytes(host);
    r.insert(r.end(), h.begin(), h.end());
    return { inst, 33, r };
}
static Rr txt(const std::string& inst, const std::vector<std::string>& kv) {
    std::vector<uint8_t> r;
    for (const auto& s : kv) { r.push_back(static_cast<uint8_t>(s.size())); r.insert(r.end(), s.begin(), s.end()); }
    return { inst, 16, r };
}
static Rr arec(const std::string& host, uint8_t a, uint8_t b, uint8_t c, uint8_t d) { return { host, 1, { a, b, c, d } }; }
static std::vector<uint8_t> dnsResponse(const std::vector<Rr>& rrs) {
    std::vector<uint8_t> p;
    dns_packet::appendU16(p, 0);
    dns_packet::appendU16(p, 0x8400);
    dns_packet::appendU16(p, 0);
    dns_packet::appendU16(p, static_cast<uint16_t>(rrs.size()));
    dns_packet::appendU16(p, 0);
    dns_packet::appendU16(p, 0);
    for (const auto& r : rrs) {
        dns_packet::appendDnsName(p, r.name);
        dns_packet::appendU16(p, r.type);
        dns_packet::appendU16(p, 1);
        dns_packet::appendU32(p, 120);
        dns_packet::appendU16(p, static_cast<uint16_t>(r.rdata.size()));
        p.insert(p.end(), r.rdata.begin(), r.rdata.end());
    }
    return p;
}
static const DiscoveredService* byKind(const std::vector<DiscoveredService>& v, const char* k) {
    for (const auto& s : v)
        if (s.kind == k) return &s;
    return nullptr;
}

// ------------------------------------------------------------------ 1. SSDP

static void testSsdp() {
    std::printf("[1] SSDP: M-SEARCH és a válasz bontása\n");
    const std::string m = buildMSearch("urn:schemas-upnp-org:device:MediaRenderer:1", 1);
    CHECK(m.rfind("M-SEARCH * HTTP/1.1\r\n", 0) == 0 && contains(m, "MAN: \"ssdp:discover\"\r\n") && contains(m, "MX: 1\r\n") &&
              contains(m, "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n") && contains(m, "HOST: 239.255.255.250:1900\r\n") &&
              m.size() > 4 && m.substr(m.size() - 4) == "\r\n\r\n",
          "M-SEARCH formája (UDA 1.3.2)");
    upnp::ssdp::Search back;
    CHECK(upnp::ssdp::parseSearch(m, back) && back.mx == 1 && back.st == "urn:schemas-upnp-org:device:MediaRenderer:1",
          "a saját SSDP-hirdetőnk bontója is keresésnek látja");
    CHECK(searchTargets().size() == 4 && searchTargets()[1] == "urn:av-openhome-org:service:Product:1" &&
              searchTargets()[2] == "urn:schemas-denon-com:device:ACT-Denon:1" && searchTargets()[3] == "urn:schemas-upnp-org:device:ZonePlayer:1",
          "a négy keresett ST");

    const std::string reply =
        "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\nLOCATION: http://192.168.1.50:49152/description.xml\r\n"
        "SERVER: Linux/4.9 UPnP/1.0 Valami/1.0\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
        "USN: uuid:11111111-2222-3333-4444-555555555555::urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
    SsdpReply r;
    CHECK(parseSsdpReply(reply, r) && r.location == "http://192.168.1.50:49152/description.xml" &&
              r.st == "urn:schemas-upnp-org:device:MediaRenderer:1",
          "rögzített válasz: LOCATION és ST");
    CHECK(udnFromUsn(r.usn) == "uuid:11111111-2222-3333-4444-555555555555", "UDN a USN-ből");
    // kisbetűs fejlécek, \n sorvég
    SsdpReply r2;
    CHECK(parseSsdpReply("HTTP/1.1 200 OK\nlocation: http://10.0.0.7/d.xml\nst: upnp:rootdevice\nusn: uuid:x\n\n", r2) &&
              r2.location == "http://10.0.0.7/d.xml",
          "kisbetűs fejléc, LF-sorvég elfogadva");

    // rossz esetek
    SsdpReply bad;
    int truncOk = 0;
    for (size_t len = 0; len + 1 < reply.size(); ++len) truncOk += parseSsdpReply(reply.substr(0, len), bad) ? 1 : 0;
    CHECK(truncOk == 0, "csonka válasz minden hosszon elutasítva");
    CHECK(!parseSsdpReply("NOTIFY * HTTP/1.1\r\nLOCATION: http://192.168.1.2/\r\nNT: x\r\n\r\n", bad), "NOTIFY nem válasz");
    CHECK(!parseSsdpReply("HTTP/1.1 404 Not Found\r\nLOCATION: http://192.168.1.2/\r\nST: x\r\n\r\n", bad), "404 elutasítva");
    CHECK(!parseSsdpReply("HTTP/1.1 200 OK\r\nST: x\r\nUSN: uuid:y\r\n\r\n", bad), "LOCATION nélkül elutasítva");
    CHECK(!parseSsdpReply("HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.2/\r\n\r\n", bad), "ST nélkül elutasítva");
    CHECK(!parseSsdpReply("HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.2/\r\nST: x\r\nX: " + std::string(9000, 'a') + "\r\n\r\n", bad),
          "8 KiB-nál nagyobb csomag elutasítva");
}

// ------------------------------------------------------------------ 2. LOCATION-szabály

static void testLocationRule() {
    std::printf("[2] A LOCATION szabálya (csak http, magáncím, a forráscím)\n");
    radio::RadioUrl u;
    const uint32_t src = ipOf("192.168.1.50");
    CHECK(checkLocation("http://192.168.1.50:49152/description.xml", src, u).empty() && u.effectivePort() == 49152 &&
              u.target == "/description.xml",
          "a forráscímmel egyező magáncím elfogadva");
    CHECK(checkLocation("http://192.168.1.51:49152/d.xml", src, u) == "mismatch", "idegen hostú LOCATION (másik magáncím): mismatch");
    CHECK(checkLocation("http://8.8.8.8/d.xml", ipOf("8.8.8.8"), u) == "private", "nyilvános LOCATION: private");
    CHECK(checkLocation("http://127.0.0.1:80/d.xml", ipOf("127.0.0.1"), u) == "private", "loopback LOCATION: private");
    CHECK(checkLocation("http://169.254.3.4/d.xml", ipOf("169.254.3.4"), u) == "private", "link-local LOCATION: private");
    CHECK(checkLocation("https://192.168.1.50/d.xml", src, u) == "scheme", "https: scheme");
    CHECK(checkLocation("ftp://192.168.1.50/d.xml", src, u) == "scheme", "ftp: scheme");
    CHECK(checkLocation("http://router.local/d.xml", src, u) == "host", "névvel megadott hoszt: host");
    CHECK(checkLocation("http://[fe80::1]/d.xml", src, u) == "host", "IPv6: host");
    CHECK(checkLocation("http://user@192.168.1.50/d.xml", src, u) == "url", "felhasználónév: url");
    CHECK(checkLocation("http://192.168.1.50.evil.example/d.xml", src, u) == "host", "címnek látszó név: host");
}

// ------------------------------------------------------------------ 3. HTTP-válasz bontása

static void testHttpParse() {
    std::printf("[3] HTTP-válasz bontása (méret, átirányítás, darabolás)\n");
    std::string body;
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello", 100, body).empty() && body == "hello", "Content-Length");
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n7;x=y\r\n világ\r\n0\r\n\r\n", 100, body).empty() &&
              body == "hello világ",
          "chunked (darab-kiterjesztéssel)");
    CHECK(parseHttpResponse("HTTP/1.1 302 Found\r\nLocation: http://8.8.8.8/\r\n\r\n", 100, body) == "redirect", "302: redirect");
    CHECK(parseHttpResponse("HTTP/1.1 301 Moved\r\nLocation: /x\r\nContent-Length: 0\r\n\r\n", 100, body) == "redirect", "301: redirect");
    CHECK(parseHttpResponse("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", 100, body) == "status", "404: status");
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 70000\r\n\r\n" + std::string(70000, 'x'), kMaxDescBytes, body) == "size",
          "Content-Length > 64 KiB: size");
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\n\r\n" + std::string(kMaxDescBytes + 1, 'x'), kMaxDescBytes, body) == "size",
          "hossz nélkül, > 64 KiB: size");
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n20000\r\n", kMaxDescBytes, body) == "size",
          "chunked, 128 KiB-os darab: size");
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc", 100, body) == "short", "rövidebb törzs: short");
    CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\nabc\r\n0\r\n\r\n", 100, body) == "chunk",
          "hibás darabméret: chunk");
    CHECK(parseHttpResponse("nem http", 100, body) == "head", "nem HTTP: head");
}

// ------------------------------------------------------------------ 4. leíró-XML

static void testDescription() {
    std::printf("[4] Leíró-XML bontása (parseXml)\n");
    DeviceDescription d;
    CHECK(parseDescription(kRendererXml, d), "rögzített leírás bontva");
    CHECK(d.friendlyName == "Nappali & Konyha" && d.manufacturer == "Példa Audio" && d.modelName == "Streamer X1",
          "friendlyName / manufacturer / modelName: %s / %s / %s", d.friendlyName.c_str(), d.manufacturer.c_str(), d.modelName.c_str());
    CHECK(d.udns.size() == 2 && d.udns[0] == "uuid:11111111-2222-3333-4444-555555555555", "a gyökér és a beágyazott eszköz UDN-je");
    CHECK(std::find(d.serviceTypes.begin(), d.serviceTypes.end(), "urn:av-openhome-org:service:Product:1") != d.serviceTypes.end() &&
              std::find(d.serviceTypes.begin(), d.serviceTypes.end(), "urn:schemas-upnp-org:service:AVTransport:1") != d.serviceTypes.end(),
          "a beágyazott eszköz szolgáltatásai is");
    bool leak = false;
    for (const auto& v : { d.friendlyName, d.manufacturer, d.modelName })
        leak = leak || contains(v, "SN-998877") || contains(v, "00:11:22");
    for (const auto& vec : { d.udns, d.deviceTypes, d.serviceTypes })
        for (const auto& v : vec) leak = leak || contains(v, "SN-998877") || contains(v, "00:11:22");
    CHECK(!leak, "a sorozatszám és a MAC nem kerül a kimenetbe");

    DeviceDescription bad;
    CHECK(!parseDescription("<!DOCTYPE root [<!ENTITY x \"y\">]><root><device/></root>", bad), "DOCTYPE elutasítva");
    CHECK(!parseDescription("<root><device><friendlyName>x</friendlyName></device>", bad), "nem jól formált XML elutasítva");
    CHECK(!parseDescription("<other><device/></other>", bad), "nem root gyökérelem elutasítva");
    CHECK(!parseDescription("<root><specVersion/></root>", bad), "device nélkül elutasítva");
    std::string big = "<root><device><friendlyName>" + std::string(kMaxDescBytes, 'a') + "</friendlyName></device></root>";
    CHECK(!parseDescription(big, bad), "64 KiB-nál nagyobb XML elutasítva");
    DeviceDescription longName;
    CHECK(parseDescription("<root><device><friendlyName>" + std::string(500, 'b') + "</friendlyName></device></root>", longName) &&
              longName.friendlyName.size() == kMaxTextBytes,
          "a túl hosszú név levágva (%zu bájt)", longName.friendlyName.size());
}

// ------------------------------------------------------------------ 5. mDNS

static void testMdns() {
    std::printf("[5] mDNS: a szolgáltatáslista paraméter, nevek a TXT-ből\n");
    const auto& sv = streamerServices();
    CHECK(sv.size() == 8, "8 streamer-szolgáltatás a listában");

    const std::string cast = "Chromecast-Audio-0a1b2c._googlecast._tcp.local";
    auto pCast = dnsResponse({ ptr("_googlecast._tcp.local", cast), srv(cast, 8009, "0a1b2c.local"),
                               txt(cast, { "id=0a1b2c", "md=Audio Doboz", "fn=Hálószoba", "zz=ismeretlen", "rs=" }),
                               arec("0a1b2c.local", 192, 168, 1, 60) });
    auto list = MdnsBrowser::parsePacket(pCast.data(), pCast.size(), sv);
    const DiscoveredService* c = byKind(list, "cast");
    CHECK(c && c->port == 8009 && c->instance == "Chromecast-Audio-0a1b2c" && c->addrs.size() == 1 && c->addrs[0] == "192.168.1.60",
          "Cast: port, példánynév, A-rekord");
    CHECK(c && txtOf(*c, "fn") == "Hálószoba" && txtOf(*c, "md") == "Audio Doboz", "Cast TXT fn / md");
    CHECK(MdnsBrowser::parsePacket(pCast.data(), pCast.size()).empty(), "az alapértelmezett lista (discover) a Cast-ot nem látja");

    const std::string raop = "A1B2C3D4E5F6@Konyhai hangfal._raop._tcp.local";
    auto pRaop = dnsResponse({ ptr("_raop._tcp.local", raop), srv(raop, 7000, "konyha.local"), txt(raop, { "am=Hangfal 2", "tp=UDP" }) });
    list = MdnsBrowser::parsePacket(pRaop.data(), pRaop.size(), sv);
    const DiscoveredService* ra = byKind(list, "raop");
    CHECK(ra && ra->instance == "A1B2C3D4E5F6@Konyhai hangfal" && stripRaopPrefix(ra->instance) == "Konyhai hangfal" && ra->port == 7000,
          "RAOP: a MAC@ előtag levágható");
    CHECK(stripRaopPrefix("Név@valami") == "Név@valami" && stripRaopPrefix("@x") == "@x", "nem hexa előtag megmarad");

    // kis- és nagybetű: a HEOS típusneve vegyes; a válasz kisbetűs is lehet
    const std::string heos = "Erosito._sues800device._tcp.local";
    auto pHeos = dnsResponse({ ptr("_sues800device._tcp.local", heos), srv(heos, 10101, "erosito.local") });
    list = MdnsBrowser::parsePacket(pHeos.data(), pHeos.size(), sv);
    CHECK(byKind(list, "heos") && byKind(list, "heos")->instance == "Erosito", "HEOS (kisbetűs válasz) felismerve");

    const std::string blu = "Dolgozo._musc._tcp.local";
    auto pBlu = dnsResponse({ ptr("_musc._tcp.local", blu), srv(blu, 11000, "dolgozo.local") });
    list = MdnsBrowser::parsePacket(pBlu.data(), pBlu.size(), sv);
    CHECK(byKind(list, "bluos") && byKind(list, "bluos")->port == 11000, "BluOS (_musc) felismerve");

    const std::string ap = "Nappali._airplay._tcp.local";
    auto pAp = dnsResponse({ ptr("_airplay._tcp.local", ap), srv(ap, 7000, "nappali.local"), txt(ap, { "model=Hangszoro,1", "features=0x1" }) });
    list = MdnsBrowser::parsePacket(pAp.data(), pAp.size(), sv);
    CHECK(byKind(list, "airplay") && txtOf(*byKind(list, "airplay"), "model") == "Hangszoro,1", "AirPlay TXT model");

    // ismeretlen szolgáltatás: nem jelenik meg
    const std::string unk = "X._ipp._tcp.local";
    auto pUnk = dnsResponse({ ptr("_ipp._tcp.local", unk), srv(unk, 631, "x.local") });
    CHECK(MdnsBrowser::parsePacket(pUnk.data(), pUnk.size(), sv).empty(), "ismeretlen szolgáltatástípus kimarad");

    // csonka és sérült csomagok
    size_t found = 0;
    for (size_t len = 0; len < pCast.size(); ++len) found += MdnsBrowser::parsePacket(pCast.data(), len, sv).size() > 1 ? 1 : 0;
    CHECK(found == 0, "csonka csomag minden hosszon biztonságos (nincs túlolvasás, nincs kitalált eszköz)");
    std::vector<uint8_t> loopPkt = pCast;
    loopPkt[12] = 0xC0;
    loopPkt[13] = 12;
    (void)MdnsBrowser::parsePacket(loopPkt.data(), loopPkt.size(), sv);
    CHECK(true, "önmagára mutató névmutató nem okoz végtelen ciklust");
    CHECK(MdnsBrowser::kRecvBuffer == 9000, "fogadópuffer 9000 bájt");
}

// ------------------------------------------------------------------ 6. LMS és BluOS

static void testLmsBluos() {
    std::printf("[6] LMS (UDP 3483, JSON-RPC) és BluOS (SyncStatus)\n");
    const auto q = buildLmsDiscovery();
    const std::vector<uint8_t> want = { 'e', 'N', 'A', 'M', 'E', 0, 'J', 'S', 'O', 'N', 0, 'V', 'E', 'R', 'S', 0, 'U', 'U', 'I', 'D', 0 };
    CHECK(q == want, "a felderítő csomag bájtra pontos (21 bájt)");

    auto tlv = [](std::vector<uint8_t>& p, const char* tag, const std::string& v) {
        p.insert(p.end(), tag, tag + 4);
        p.push_back(static_cast<uint8_t>(v.size()));
        p.insert(p.end(), v.begin(), v.end());
    };
    std::vector<uint8_t> rep = { 'E' };
    tlv(rep, "NAME", "Zeneszerver");
    tlv(rep, "XXXX", "ismeretlen");
    tlv(rep, "JSON", "9000");
    tlv(rep, "VERS", "8.5.0");
    tlv(rep, "UUID", "abcd-1234");
    LmsServer s;
    CHECK(parseLmsReply(rep.data(), rep.size(), s) && s.name == "Zeneszerver" && s.jsonPort == 9000 && s.version == "8.5.0",
          "'E' válasz: név, JSON-port, verzió (ismeretlen címke átlépve)");
    int truncOk = 0;
    for (size_t len = 0; len < rep.size(); ++len) {
        LmsServer t;
        // 'E' (1) + NAME (16) + XXXX (15) + JSON (9) = 41: ennél rövidebben (a JSON-port előtt) sosem érvényes
        if (parseLmsReply(rep.data(), len, t) && len < 41) ++truncOk;
    }
    CHECK(truncOk == 0, "csonka 'E' válasz elutasítva");
    std::vector<uint8_t> noJson = { 'E' };
    tlv(noJson, "NAME", "x");
    LmsServer t;
    CHECK(!parseLmsReply(noJson.data(), noJson.size(), t), "JSON-port nélkül elutasítva");
    std::vector<uint8_t> badPort = { 'E' };
    tlv(badPort, "JSON", "70000");
    CHECK(!parseLmsReply(badPort.data(), badPort.size(), t), "hibás port elutasítva");
    CHECK(!parseLmsReply(q.data(), q.size(), t), "a kérés ('e') nem válasz");

    CHECK(contains(lmsPlayersRequest(), "\"players\",\"0\",\"100\"") && contains(lmsPlayersRequest(), "slim.request"),
          "JSON-RPC: players 0 100");
    std::vector<LmsPlayer> pl;
    const std::string js =
        R"({"id":1,"result":{"count":3,"players_loop":[)"
        R"({"playerid":"00:04:20:aa:bb:cc","name":"Konyha","modelname":"Squeezebox Radio","ip":"192.168.1.70:41234","connected":1},)"
        R"({"playerid":"b8:27:eb:00:00:01","name":"Távoli","modelname":"x","ip":"8.8.8.8:3483"},)"
        R"({"playerid":"zz","name":"Cím nélkül"}]}})";
    CHECK(parseLmsPlayers(js, pl) && pl.size() == 1 && pl[0].name == "Konyha" && pl[0].model == "Squeezebox Radio" &&
              pl[0].ip == ipOf("192.168.1.70"),
          "lejátszók: a nyilvános és a cím nélküli kimarad");
    CHECK(!parseLmsPlayers("{\"result\":", pl), "csonka JSON elutasítva");

    BluosStatus b;
    CHECK(parseSyncStatus("<?xml version=\"1.0\"?><SyncStatus icon=\"/x.png\" name=\"Dolgozószoba\" modelName=\"NODE\" "
                          "mac=\"90:56:82:00:00:01\" brand=\"Valami\" etag=\"1\"><a/></SyncStatus>",
                          b) &&
              b.name == "Dolgozószoba" && b.model == "NODE",
          "SyncStatus: name, modelName");
    CHECK(!parseSyncStatus("<Status/>", b) && !parseSyncStatus("<SyncStatus", b), "nem SyncStatus / csonka elutasítva");
}

// ------------------------------------------------------------------ 7. összevonás

static void testMerge() {
    std::printf("[7] Összevonás IP szerint, névsorrend, saját UDN\n");
    Findings f;
    SsdpFinding a;
    a.ip = ipOf("192.168.1.50");
    a.port = 49152;
    a.sts = { "urn:schemas-upnp-org:device:MediaRenderer:1" };
    parseDescription(kRendererXml, a.desc);
    f.ssdp.push_back(a);
    SsdpFinding a2;   // ugyanazon az IP-n egy másik UDN-ű eszköz
    a2.ip = a.ip;
    a2.port = 8080;
    a2.sts = { "urn:schemas-denon-com:device:ACT-Denon:1" };
    a2.desc.friendlyName = "Második";
    a2.desc.udns = { "uuid:bbbbbbbb-0000-0000-0000-000000000002" };
    f.ssdp.push_back(a2);
    SsdpFinding self;
    self.ip = ipOf("192.168.1.10");
    self.port = 47830;
    self.sts = { "urn:schemas-upnp-org:device:MediaRenderer:1" };
    self.desc.friendlyName = "Saját gép";
    self.desc.udns = { "uuid:5e1f0000-0000-5000-8000-000000000000" };
    f.ssdp.push_back(self);
    SsdpFinding pub;
    pub.ip = ipOf("8.8.8.8");
    pub.sts = { "urn:schemas-upnp-org:device:MediaRenderer:1" };
    pub.desc.friendlyName = "Nyilvános";
    f.ssdp.push_back(pub);

    auto mdns = [&](const char* kind, const char* ip, const std::string& inst, int port, std::map<std::string, std::string> tx = {}) {
        MdnsFinding m;
        m.ip = ipOf(ip);
        m.svc.kind = kind;
        m.svc.instance = inst;
        m.svc.name = inst;
        m.svc.port = port;
        m.svc.txt = std::move(tx);
        f.mdns.push_back(m);
    };
    mdns("cast", "192.168.1.50", "Chromecast-x", 8009, { { "fn", "Cast-név" }, { "md", "Cast-modell" } });
    mdns("raop", "192.168.1.50", "AABBCCDDEEFF@Raop-név", 7000);
    mdns("cast", "192.168.1.60", "Chromecast-y", 8009, { { "fn", "Hálószoba" }, { "md", "Audio" }, { "xx", "?" } });
    mdns("raop", "192.168.1.61", "112233445566@Konyha", 7000, { { "am", "Hangfal" } });
    mdns("spotify", "192.168.1.61", "Konyha-spotify", 4070);
    mdns("bluos", "192.168.1.62", "Node-1234", 11000);
    mdns("cast", "8.8.4.4", "Kint", 8009, { { "fn", "Nyilvános cast" } });
    f.bluos[ipOf("192.168.1.62")] = { "Dolgozószoba", "NODE" };
    LmsServer srvr;
    srvr.ip = ipOf("192.168.1.5");
    srvr.name = "Zeneszerver";
    srvr.jsonPort = 9000;
    f.lmsServers.push_back(srvr);
    LmsPlayer pp;
    pp.ip = ipOf("192.168.1.70");
    pp.name = "Konyhai rádió";
    pp.model = "Squeezebox Radio";
    f.lmsPlayers.push_back(pp);

    const auto out = mergeFindings(f, { "uuid:5e1f0000-0000-5000-8000-000000000000" });
    auto find = [&](const std::string& name) -> const Device* {
        for (const auto& d : out)
            if (d.name == name) return &d;
        return nullptr;
    };
    CHECK(out.size() == 7, "7 sor (két UDN egy IP-n külön; saját és nyilvános kimarad): %zu", out.size());
    const Device* d1 = find("Nappali & Konyha");
    CHECK(d1 && d1->manufacturer == "Példa Audio" && d1->model == "Streamer X1" && d1->addrs.size() == 1 && d1->addrs[0] == "192.168.1.50",
          "UPnP friendlyName nyer a Cast fn és a példánynév előtt; gyártó, modell, cím");
    bool hasR = false, hasOh = false, hasCast = false, hasRaop = false, ctrlOk = true;
    if (d1)
        for (const auto& p : d1->protocols) {
            hasR = hasR || (p.kind == "upnp-renderer" && p.port == 49152 && p.controllable);
            hasOh = hasOh || (p.kind == "openhome" && !p.controllable);
            hasCast = hasCast || (p.kind == "cast" && p.port == 8009);
            hasRaop = hasRaop || p.kind == "raop";
        }
    for (const auto& d : out)
        for (const auto& p : d.protocols) ctrlOk = ctrlOk && (p.controllable == (p.kind == "upnp-renderer"));
    CHECK(hasR && hasOh && hasCast && hasRaop, "egy IP több protokollja egy sorban (renderer, openhome, cast, raop)");
    CHECK(ctrlOk, "controllable csak az upnp-renderernél igaz");
    const Device* d2 = find("Második");
    CHECK(d2 && d2->protocols.size() == 1 && d2->protocols[0].kind == "heos" && d2->id != (d1 ? d1->id : ""),
          "eltérő UDN egy IP-n: külön sor, külön id");
    CHECK(!find("Saját gép"), "a saját UDN-ű vevő kimarad");
    CHECK(!find("Nyilvános") && !find("Nyilvános cast"), "nyilvános című találat kimarad");
    const Device* c = find("Hálószoba");
    CHECK(c && c->model == "Audio", "Cast fn / md (ismeretlen TXT figyelmen kívül)");
    const Device* k = find("Konyha");
    CHECK(k && k->model == "Hangfal" && k->protocols.size() == 2, "RAOP: MAC@ nélküli név, am-modell, + spotify ugyanazon az IP-n");
    const Device* b = find("Dolgozószoba");
    CHECK(b && b->model == "NODE", "BluOS: a SyncStatus neve a példánynév előtt");
    const Device* l = find("Zeneszerver");
    CHECK(l && l->protocols.size() == 1 && l->protocols[0].kind == "lms" && l->protocols[0].port == 9000, "LMS-szerver a JSON-porttal");
    const Device* lp = find("Konyhai rádió");
    CHECK(lp && lp->model == "Squeezebox Radio" && lp->protocols[0].kind == "lms" && lp->protocols[0].port == 0, "LMS-lejátszó");
    bool idLeak = false;
    std::set<std::string> ids;
    for (const auto& d : out) {
        idLeak = idLeak || contains(d.id, "uuid") || contains(d.id, "AABBCC") || contains(d.id, "192.168");
        ids.insert(d.id);
    }
    CHECK(!idLeak && ids.size() == out.size(), "az id egyedi, és nem tartalmaz UDN-t, MAC-et, címet");
    bool sorted = true;
    for (size_t i = 1; i < out.size(); ++i) {
        std::string x = out[i - 1].name, y = out[i].name;
        for (char& ch : x) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        for (char& ch : y) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        sorted = sorted && x <= y;
    }
    CHECK(sorted, "név szerint rendezve");
    const auto again = mergeFindings(f, { "uuid:5e1f0000-0000-5000-8000-000000000000" });
    CHECK(again.size() == out.size() && again[0].id == out[0].id, "az id és a sorrend állandó");
}

// ------------------------------------------------------------------ helyi próbaszerver

/** Egyszerű HTTP-szerver: minden kérésre a handler adja a nyers választ (és a késleltetést). */
class FakeHttp {
public:
    struct Reply { std::string raw; int delayMs = 0; };
    using Handler = std::function<Reply(const std::string& request)>;

    bool start(uint32_t ip, Handler h) {
        handler_ = std::move(h);
        s_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s_ == net::kInvalidSocket) return false;
        int one = 1;
        setsockopt(s_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(ip);
        a.sin_port = 0;
        if (::bind(s_, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0 || ::listen(s_, 16) != 0) return false;
#ifdef _WIN32
        int al = sizeof(a);
#else
        socklen_t al = sizeof(a);
#endif
        getsockname(s_, reinterpret_cast<sockaddr*>(&a), &al);
        port_ = ntohs(a.sin_port);
        run_ = true;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    ~FakeHttp() {
        run_ = false;
        if (th_.joinable()) th_.join();
        net::closeSocket(s_);
    }
    uint16_t port() const { return port_; }
    std::vector<std::string> requests() { std::lock_guard<std::mutex> g(m_); return reqs_; }

private:
    void loop() {
        while (run_) {
            if (!upnp::waitReadable(s_, 50)) continue;
            net::socket_t c = ::accept(s_, nullptr, nullptr);
            if (c == net::kInvalidSocket) continue;
            std::string req;
            char buf[4096];
            const auto end = Clock::now() + std::chrono::seconds(2);
            while (Clock::now() < end) {
                if (!upnp::waitReadable(c, 50)) continue;
                const long long n = net::recvSome(c, buf, sizeof(buf));
                if (n <= 0) break;
                req.append(buf, static_cast<size_t>(n));
                const size_t he = req.find("\r\n\r\n");
                if (he == std::string::npos) continue;
                size_t cl = 0;
                std::string lower = req.substr(0, he);
                for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                const size_t p = lower.find("content-length:");
                if (p != std::string::npos) cl = static_cast<size_t>(std::atoi(lower.c_str() + p + 15));
                if (req.size() >= he + 4 + cl) break;
            }
            { std::lock_guard<std::mutex> g(m_); reqs_.push_back(req); }
            const Reply r = handler_(req);
            if (r.delayMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(r.delayMs));
            size_t off = 0;
            while (off < r.raw.size()) {
                const long long n = net::sendSome(c, r.raw.data() + off, r.raw.size() - off);
                if (n <= 0) break;
                off += static_cast<size_t>(n);
            }
            net::closeSocket(c);
        }
    }
    net::socket_t s_ = net::kInvalidSocket;
    uint16_t port_ = 0;
    std::atomic<bool> run_{ false };
    std::thread th_;
    Handler handler_;
    std::mutex m_;
    std::vector<std::string> reqs_;
};

static std::string ok200(const std::string& body, const char* type = "text/xml") {
    return "HTTP/1.1 200 OK\r\nContent-Type: " + std::string(type) + "\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
}
static std::string pathOf(const std::string& req) {
    const size_t a = req.find(' '), b = req.find(' ', a + 1);
    return a == std::string::npos || b == std::string::npos ? std::string() : req.substr(a + 1, b - a - 1);
}

// ------------------------------------------------------------------ 8. élő HTTP (loopback)

static void testLiveHttp() {
    std::printf("[8] Élő HTTP-lekérés helyi próbaszerverrel (127.0.0.1)\n");
    FakeHttp srv;
    const uint32_t lo = ipOf("127.0.0.1");
    const bool up = srv.start(lo, [](const std::string& req) -> FakeHttp::Reply {
        const std::string p = pathOf(req);
        if (p == "/description.xml") return { ok200(kRendererXml), 0 };
        if (p == "/redirect") return { "HTTP/1.1 302 Found\r\nLocation: http://8.8.8.8/x\r\nContent-Length: 0\r\n\r\n", 0 };
        if (p == "/big") return { "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" + std::string(200 * 1024, 'x'), 0 };
        if (p == "/biglen") return { "HTTP/1.1 200 OK\r\nContent-Length: 999999\r\n\r\nabc", 0 };
        if (p == "/slow") return { ok200("<root/>"), 1800 };
        if (p == "/chunked")
            return { "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n6\r\n<root>\r\n7\r\n</root>\r\n0\r\n\r\n", 0 };
        return { "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", 0 };
    });
    CHECK(up, "próbaszerver elindult (port %u)", srv.port());
    if (!up) return;
    std::string body;
    CHECK(httpRequest(lo, srv.port(), "GET", "/description.xml", "", "", kMaxDescBytes, kFetchTimeoutMs, body).empty(), "leírás letöltve");
    DeviceDescription d;
    CHECK(parseDescription(body, d) && d.friendlyName == "Nappali & Konyha", "a letöltött leírás bontva");
    CHECK(httpRequest(lo, srv.port(), "GET", "/redirect", "", "", kMaxDescBytes, kFetchTimeoutMs, body) == "redirect",
          "átirányítás: nem követjük");
    std::string e = httpRequest(lo, srv.port(), "GET", "/big", "", "", kMaxDescBytes, kFetchTimeoutMs, body);
    CHECK(e == "size", "200 KiB hossz nélkül: size (%s)", e.c_str());
    CHECK(httpRequest(lo, srv.port(), "GET", "/biglen", "", "", kMaxDescBytes, kFetchTimeoutMs, body) == "size",
          "Content-Length > 64 KiB: size");
    const auto t0 = Clock::now();
    e = httpRequest(lo, srv.port(), "GET", "/slow", "", "", kMaxDescBytes, kFetchTimeoutMs, body);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    CHECK(e == "timeout" && ms >= 1400 && ms < 2200, "lassú szerver: timeout 1,5 s után (%lld ms)", static_cast<long long>(ms));
    CHECK(httpRequest(lo, srv.port(), "GET", "/chunked", "", "", kMaxDescBytes, kFetchTimeoutMs, body).empty() && body == "<root></root>",
          "chunked válasz");
    CHECK(httpRequest(lo, srv.port(), "GET", "/nincs", "", "", kMaxDescBytes, kFetchTimeoutMs, body) == "status", "404: status");
    CHECK(httpRequest(lo, 1, "GET", "/", "", "", kMaxDescBytes, kFetchTimeoutMs, body) != "", "zárt port: hiba");
    // LMS JSON-RPC: POST a törzzel
    httpRequest(lo, srv.port(), "POST", "/jsonrpc.js", lmsPlayersRequest(), "application/json", kMaxDescBytes, kFetchTimeoutMs, body);
    const auto reqs = srv.requests();
    CHECK(!reqs.empty() && reqs.back().rfind("POST /jsonrpc.js HTTP/1.1\r\n", 0) == 0 && contains(reqs.back(), lmsPlayersRequest()) &&
              contains(reqs.back(), "Content-Type: application/json"),
          "POST kérés a JSON-törzzel");
    bool hostOk = true;
    for (const auto& r : reqs) hostOk = hostOk && contains(r, "Host: 127.0.0.1:" + std::to_string(srv.port()));
    CHECK(hostOk, "Host fejléc a cél címe");
}

// ------------------------------------------------------------------ 9-10. élő felderítés ál-eszközökkel

/** Ál-SSDP-eszköz: a csoportban figyel, a MediaRenderer-keresésre két választ küld (egy jót és egy idegen hostút). */
class FakeSsdp {
public:
    bool start(uint32_t ifIp, const std::string& goodLoc, const std::string& badLoc) {
        s_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s_ == net::kInvalidSocket) return false;
        int one = 1;
        setsockopt(s_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
#ifdef SO_REUSEPORT
        setsockopt(s_, SOL_SOCKET, SO_REUSEPORT, reinterpret_cast<const char*>(&one), sizeof(one));
#endif
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(upnp::ssdp::kPort);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (::bind(s_, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0) return false;
        ip_mreq m{};
        inet_pton(AF_INET, upnp::ssdp::kGroup, &m.imr_multiaddr);
        m.imr_interface.s_addr = htonl(ifIp);
        if (setsockopt(s_, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&m), sizeof(m)) != 0) return false;
        good_ = goodLoc;
        bad_ = badLoc;
        run_ = true;
        th_ = std::thread([this] {
            char buf[2048];
            while (run_) {
                if (!upnp::waitReadable(s_, 50)) continue;
                sockaddr_in from{};
#ifdef _WIN32
                int fl = sizeof(from);
#else
                socklen_t fl = sizeof(from);
#endif
                const int n = ::recvfrom(s_, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fl);
                upnp::ssdp::Search q;
                if (n <= 0 || !upnp::ssdp::parseSearch(std::string(buf, static_cast<size_t>(n)), q)) continue;
                ++searches_;
                if (q.st != "urn:schemas-upnp-org:device:MediaRenderer:1") continue;
                for (const std::string* loc : { &bad_, &good_ }) {
                    const std::string r = "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\nLOCATION: " + *loc +
                                          "\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\nUSN: uuid:11111111-2222-3333-4444-555555555555"
                                          "::urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
                    ::sendto(s_, r.data(), static_cast<int>(r.size()), 0, reinterpret_cast<const sockaddr*>(&from), sizeof(from));
                }
            }
        });
        return true;
    }
    ~FakeSsdp() {
        run_ = false;
        if (th_.joinable()) th_.join();
        net::closeSocket(s_);
    }
    int searches() const { return searches_.load(); }

private:
    net::socket_t s_ = net::kInvalidSocket;
    std::string good_, bad_;
    std::atomic<bool> run_{ false };
    std::atomic<int> searches_{ 0 };
    std::thread th_;
};

static void testLiveSsdp(const upnp::Iface& lan) {
    std::printf("[9] Élő SSDP-felderítés ál-eszközzel a(z) %s interfészen\n", upnp::v4Text(lan.ip).c_str());
    FakeHttp http;
    if (!http.start(lan.ip, [](const std::string& req) -> FakeHttp::Reply {
            return pathOf(req) == "/description.xml" ? FakeHttp::Reply{ ok200(kRendererXml), 0 }
                                                     : FakeHttp::Reply{ "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", 0 };
        })) {
        CHECK(false, "próbaszerver a helyi címen");
        return;
    }
    const std::string base = "http://" + upnp::v4Text(lan.ip) + ":" + std::to_string(http.port());
    // idegen hostú LOCATION: a szomszéd cím (ugyanabban az alhálózatban), amit nem szabad lekérni
    const uint32_t other = (lan.ip & lan.mask) | ((lan.ip + 1) & ~lan.mask);
    const std::string bad = "http://" + upnp::v4Text(other == lan.ip ? lan.ip - 1 : other) + ":" + std::to_string(http.port()) + "/evil.xml";
    FakeSsdp dev;
    if (!dev.start(lan.ip, base + "/description.xml", bad)) {
        std::printf("  [KIHAGYVA] az 1900-as UDP-port vagy a csoporttagság nem érhető el\n");
        return;
    }
    Options o;
    o.timeoutMs = 1500;
    o.mdns = false;
    o.lms = false;
    o.customIfaces = true;
    o.ifaces = { lan };
    const auto t0 = Clock::now();
    const auto out = discoverStreamers(o);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    if (dev.searches() == 0) {
        std::printf("  [KIHAGYVA] a csoportos (multicast) csomag nem ért vissza ezen a gépen (WSL-hálózat?)\n");
        return;
    }
    CHECK(dev.searches() >= 4, "az ál-eszköz megkapta az M-SEARCH-eket (%d db, ismétléssel)", dev.searches());
    const Device* d = nullptr;
    for (const auto& x : out)
        if (x.name == "Nappali & Konyha") d = &x;
    CHECK(d != nullptr, "a felderítés megtalálta az ál-eszközt (%zu eszköz, %lld ms)", out.size(), static_cast<long long>(ms));
    if (d) {
        bool r = false;
        for (const auto& p : d->protocols) r = r || (p.kind == "upnp-renderer" && p.port == http.port() && p.controllable);
        CHECK(r && d->addrs[0] == upnp::v4Text(lan.ip) && d->manufacturer == "Példa Audio", "protokoll, port, cím, gyártó");
    }
    bool evil = false;
    for (const auto& rq : http.requests()) evil = evil || contains(rq, "/evil.xml");
    CHECK(!evil, "az idegen hostú LOCATION-t nem kértük le");
    Options o2 = o;
    o2.selfUdns = { "uuid:11111111-2222-3333-4444-555555555555" };
    bool selfSeen = false;
    for (const auto& x : discoverStreamers(o2)) selfSeen = selfSeen || x.name == "Nappali & Konyha";
    CHECK(!selfSeen, "a saját UDN-nel ugyanez az eszköz kimarad");
}

/** Ál-LMS: a 3483-as UDP-porton figyel, az 'e' kérésre 'E' választ küld a JSON-porttal. */
static void testLiveLms(const upnp::Iface& lan) {
    std::printf("[10] Élő LMS-felderítés ál-szerverrel a(z) %s interfészen\n", upnp::v4Text(lan.ip).c_str());
    const uint32_t playerIp = (lan.ip & lan.mask) | ((lan.ip + 1) & ~lan.mask);
    FakeHttp http;
    const std::string players = R"({"id":1,"result":{"players_loop":[{"playerid":"00:04:20:aa:bb:cc","name":"Ál-lejátszó","modelname":"Próba","ip":")" +
                                upnp::v4Text(playerIp) + R"(:40000"}]}})";
    if (!http.start(lan.ip, [&](const std::string& req) -> FakeHttp::Reply {
            return pathOf(req) == "/jsonrpc.js" ? FakeHttp::Reply{ ok200(players, "application/json"), 0 }
                                                : FakeHttp::Reply{ "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", 0 };
        })) {
        CHECK(false, "próbaszerver a helyi címen");
        return;
    }
    net::socket_t s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(kLmsPort);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (s == net::kInvalidSocket || ::bind(s, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) != 0) {
        net::closeSocket(s);
        std::printf("  [KIHAGYVA] a 3483-as UDP-port foglalt\n");
        return;
    }
    std::atomic<bool> run{ true };
    std::atomic<int> got{ 0 };
    const uint16_t jp = http.port();
    std::thread th([&] {
        uint8_t buf[512];
        while (run) {
            if (!upnp::waitReadable(s, 50)) continue;
            sockaddr_in from{};
#ifdef _WIN32
            int fl = sizeof(from);
#else
            socklen_t fl = sizeof(from);
#endif
            const int n = ::recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fl);
            if (n < 1 || buf[0] != 'e') continue;
            ++got;
            std::vector<uint8_t> r = { 'E' };
            auto tlv = [&](const char* t, const std::string& v) { r.insert(r.end(), t, t + 4); r.push_back(static_cast<uint8_t>(v.size())); r.insert(r.end(), v.begin(), v.end()); };
            tlv("NAME", "Ál-szerver");
            tlv("JSON", std::to_string(jp));
            // a válasz a helyi interfész címéről menjen (ez a „forráscím” szabály)
            net::socket_t rs = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            sockaddr_in la{};
            la.sin_family = AF_INET;
            la.sin_addr.s_addr = htonl(lan.ip);
            ::bind(rs, reinterpret_cast<const sockaddr*>(&la), sizeof(la));
            ::sendto(rs, reinterpret_cast<const char*>(r.data()), static_cast<int>(r.size()), 0, reinterpret_cast<const sockaddr*>(&from), sizeof(from));
            net::closeSocket(rs);
        }
    });
    Options o;
    o.timeoutMs = 1200;
    o.ssdp = false;
    o.mdns = false;
    o.customIfaces = true;
    o.ifaces = { lan };
    const auto out = discoverStreamers(o);
    run = false;
    th.join();
    net::closeSocket(s);
    if (got.load() == 0) {
        std::printf("  [KIHAGYVA] a szórásos csomag nem ért vissza ezen a gépen\n");
        return;
    }
    const Device* srvD = nullptr;
    const Device* plD = nullptr;
    for (const auto& d : out) {
        if (d.name == "Ál-szerver") srvD = &d;
        if (d.name == "Ál-lejátszó") plD = &d;
    }
    CHECK(srvD && srvD->protocols.size() == 1 && srvD->protocols[0].kind == "lms" && srvD->protocols[0].port == jp,
          "az ál-szerver megtalálva a JSON-porttal (%d kérés)", got.load());
    CHECK(plD && plD->model == "Próba" && plD->addrs[0] == upnp::v4Text(playerIp), "a JSON-RPC-ből a lejátszó is");
    bool readOnly = true;
    for (const auto& rq : http.requests()) readOnly = readOnly && contains(rq, lmsPlayersRequest()) && pathOf(rq) == "/jsonrpc.js";
    CHECK(readOnly && !http.requests().empty(), "csak a players lekérdezést küldtük");
    bool leak = false;
    for (const auto& d : out) leak = leak || contains(d.id, "00:04:20") || contains(d.name, "00:04:20");
    CHECK(!leak, "a playerid / MAC nem került ki");
}

int main() {
    net::startup();
    std::printf("=== Streamer-felderítés (1.1) ===\n");
    testSsdp();
    testLocationRule();
    testHttpParse();
    testDescription();
    testMdns();
    testLmsBluos();
    testMerge();
    testLiveHttp();
    const auto ifs = upnp::privateIfaces();
    if (ifs.empty()) {
        std::printf("[9-10] [KIHAGYVA] a gépnek nincs magánhálózati IPv4-címe\n");
    } else {
        testLiveSsdp(ifs[0]);
        testLiveLms(ifs[0]);
    }
    net::cleanup();
    std::printf("\n%s (%d hiba)\n", g_fail == 0 ? "MINDEN TESZT ZÖLD" : "VAN HIBA", g_fail);
    return g_fail == 0 ? 0 : 1;
}
