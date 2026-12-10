#pragma once
/**
 * @file ssdp_search.hpp
 * @brief Streamer-felderítés, 1. rész: SSDP-keresőkliens (M-SEARCH) és a leíró-XML biztonságos lekérése.
 *
 * Forrás: UPnP Device Architecture 1.1 (2008), 1.3.2 (M-SEARCH: HOST, MAN: "ssdp:discover", MX, ST) és 1.3.3 (a válasz:
 * HTTP/1.1 200 OK, LOCATION, ST, USN), 2.3 (az eszközleírás: friendlyName, manufacturer, modelName, UDN, serviceList,
 * deviceList).
 *
 * A keresés minden magánhálózati interfészen megy ki (upnp_ssdp.hpp privateIfaces(), IP_MULTICAST_IF), MX=1, a
 * várakozási idő alatt másodpercenként megismételve. Keresett típusok (technikai azonosítók):
 *   urn:schemas-upnp-org:device:MediaRenderer:1   (UPnP / DLNA lejátszó)
 *   urn:av-openhome-org:service:Product:1         (OpenHome)
 *   urn:schemas-denon-com:device:ACT-Denon:1      (HEOS)
 *   urn:schemas-upnp-org:device:ZonePlayer:1      (Sonos)
 *
 * A leíró-XML lekérésének szabályai (a terv „Hálózati biztonság” része):
 *  - csak http:// (https, IPv6, névvel megadott hoszt nem);
 *  - a LOCATION hostja RFC 1918 magáncím, és megegyezik a válaszcsomag forráscímével (más gépre nem küldhet minket);
 *  - átirányítást nem követünk (3xx: hiba);
 *  - legfeljebb 64 KiB törzs, 1,5 s a teljes kérésre, legfeljebb 32 lekérés párhuzamosan.
 * A leírásból csak a név, a gyártó, a modell, az UDN és a típusok kerülnek tovább; a sorozatszám, a MAC és a
 * többi mező nem.
 */
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "net_compat.hpp"
#include "radio_net.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

namespace ee_analyzer::streamer {

using upnp::Iface;

constexpr size_t kMaxDescBytes = 64 * 1024;     // a leíró-XML (és minden más lekért törzs) legnagyobb mérete
constexpr int kFetchTimeoutMs = 1500;           // egy lekérés teljes ideje
constexpr size_t kMaxParallelFetch = 32;        // egyszerre ennyi eszközt kérdezünk
constexpr size_t kMaxLocations = 128;           // ennél több különböző LOCATION-t nem kérünk le egy keresésben
constexpr size_t kMaxHttpHead = 8 * 1024;       // a válaszfejléc legnagyobb mérete
constexpr size_t kMaxTextBytes = 128;           // egy név / gyártó / modell legnagyobb hossza

/** A keresett SSDP-típusok (ST). */
inline const std::vector<std::string>& searchTargets() {
    static const std::vector<std::string> k = {
        "urn:schemas-upnp-org:device:MediaRenderer:1",
        "urn:av-openhome-org:service:Product:1",
        "urn:schemas-denon-com:device:ACT-Denon:1",
        "urn:schemas-upnp-org:device:ZonePlayer:1",
    };
    return k;
}

/** M-SEARCH kérés (UDA 1.1, 1.3.2). */
inline std::string buildMSearch(const std::string& st, int mx = 1) {
    return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: " + std::to_string(mx) +
           "\r\nST: " + st + "\r\nUSER-AGENT: " + upnp::ssdp::serverHeader() + "\r\n\r\n";
}

/** Egy keresési válasz lényeges mezői. */
struct SsdpReply {
    std::string st, usn, location;
};

/**
 * Keresési válasz bontása (UDA 1.1, 1.3.3): "HTTP/1.1 200 OK", LOCATION és ST kötelező. false: nem válasz, csonka
 * vagy túl nagy (> 8 KiB).
 */
inline bool parseSsdpReply(const std::string& pkt, SsdpReply& out) {
    if (pkt.size() < 16 || pkt.size() > kMaxHttpHead) return false;
    if (pkt.rfind("HTTP/1.", 0) != 0) return false;
    // a fejléc a záró üres sorig tart; csonka csomag (nincs záró sor) nem fogadható el
    if (pkt.find("\r\n\r\n") == std::string::npos && pkt.find("\n\n") == std::string::npos) return false;
    radio::HttpHead h;
    if (!radio::parseHttpHead(pkt, h) || h.status != 200) return false;
    SsdpReply r;
    r.location = upnp::trim(h.get("location"));
    r.st = upnp::trim(h.get("st"));
    r.usn = upnp::trim(h.get("usn"));
    if (r.location.empty() || r.st.empty() || r.location.size() > radio::kMaxUrlLength) return false;
    out = std::move(r);
    return true;
}

/** A USN eszközrésze ("uuid:…::urn:…" -> "uuid:…"). */
inline std::string udnFromUsn(const std::string& usn) {
    const size_t p = usn.find("::");
    return p == std::string::npos ? usn : usn.substr(0, p);
}

/**
 * A LOCATION (vagy más lekérendő cím) szabálya: csak http://, IPv4-cím literálként, RFC 1918 magáncím, és
 * egyezik a válaszcsomag forráscímével (srcIp, hoszt-bájtsorrendben). "" rendben (out: a felbontott cím),
 * különben a hiba kódja: "url", "scheme", "host", "private", "mismatch".
 */
inline std::string checkLocation(const std::string& location, uint32_t srcIp, radio::RadioUrl& out) {
    radio::RadioUrl u;
    std::string err;
    if (!radio::parseRadioUrl(location, u, &err)) return err == "scheme" ? "scheme" : "url";
    if (u.https) return "scheme";
    if (u.ipv6) return "host";
    uint32_t ip = 0;
    if (!upnp::parseV4(u.host, ip)) return "host";
    if (!upnp::isPrivateV4(ip)) return "private";
    if (ip != srcIp) return "mismatch";
    out = u;
    return "";
}

namespace http_detail {
/** A fejléc vége (a záró üres sor utáni első bájt); npos: nincs, vagy hosszabb kMaxHttpHead-nél. */
inline size_t headEnd(const std::string& raw, size_t& sep) {
    size_t e = raw.find("\r\n\r\n");
    sep = 4;
    if (e == std::string::npos) { e = raw.find("\n\n"); sep = 2; }
    if (e == std::string::npos || e > kMaxHttpHead) return std::string::npos;
    return e;
}

/** A törzs a fejléc szerint (darabolás, Content-Length vagy a kapcsolat zárásáig). "", "size", "short", "chunk", "head". */
inline std::string decodeBody(const std::string& rest, const radio::HttpHead& h, size_t maxBody, std::string& body) {
    std::string te = h.get("transfer-encoding");
    for (char& c : te) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (te.find("chunked") != std::string::npos) {
        std::string out;
        size_t p = 0;
        for (;;) {
            const size_t eol = rest.find("\r\n", p);
            if (eol == std::string::npos || eol - p > 16) return "chunk";
            size_t n = 0;
            bool any = false;
            for (size_t i = p; i < eol; ++i) {
                const char c = rest[i];
                if (c == ';') break;   // darab-kiterjesztés
                int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
                if (d < 0) return "chunk";
                n = n * 16 + static_cast<size_t>(d);
                any = true;
                if (n > maxBody) return "size";
            }
            if (!any) return "chunk";
            p = eol + 2;
            if (n == 0) break;
            if (out.size() + n > maxBody) return "size";
            if (p + n + 2 > rest.size()) return "short";
            out.append(rest, p, n);
            p += n + 2;
        }
        body = std::move(out);
        return "";
    }
    const std::string cl = h.get("content-length");
    if (!cl.empty()) {
        size_t n = 0;
        if (cl.size() > 12) return "size";
        for (char c : cl) {
            if (c < '0' || c > '9') return "head";
            n = n * 10 + static_cast<size_t>(c - '0');
        }
        if (n > maxBody) return "size";
        if (rest.size() < n) return "short";
        body = rest.substr(0, n);
        return "";
    }
    if (rest.size() > maxBody) return "size";
    body = rest;
    return "";
}
} // namespace http_detail

/**
 * HTTP-válasz bontása (a teljes, kapcsolatzárásig olvasott bájtsor). "" rendben (body: a törzs), különben:
 * "head" (nincs / túl nagy fejléc), "redirect" (3xx), "status" (nem 200), "size" (a törzs nagyobb maxBody-nál),
 * "short" (a Content-Length-nél rövidebb), "chunk" (hibás darabolás).
 */
inline std::string parseHttpResponse(const std::string& raw, size_t maxBody, std::string& body) {
    size_t sep = 0;
    const size_t he = http_detail::headEnd(raw, sep);
    if (he == std::string::npos) return "head";
    radio::HttpHead h;
    if (!radio::parseHttpHead(raw.substr(0, he + sep), h)) return "head";
    if (h.status >= 300 && h.status < 400) return "redirect";
    if (h.status != 200) return "status";
    return http_detail::decodeBody(raw.substr(he + sep), h, maxBody, body);
}

/** Egy teljes HTTP-válasz (bármely állapotkóddal): a vezérlőpontnak a SOAP-hiba (500) és a GENA-fejlécek kellenek. */
struct HttpMessage {
    radio::HttpHead head;   // head.status: az állapotkód; head.get("sid") stb. (kisbetűs kulcs)
    std::string body;
};

/**
 * HTTP-válasz bontása állapotszűrés nélkül. "" rendben, különben "head", "size", "short", "chunk". A 3xx-nél a törzs
 * nem érdekes (átirányítást nem követünk), ott csak a fejléc kerül vissza.
 */
inline std::string parseHttpMessage(const std::string& raw, size_t maxBody, HttpMessage& out) {
    size_t sep = 0;
    const size_t he = http_detail::headEnd(raw, sep);
    if (he == std::string::npos) return "head";
    HttpMessage m;
    if (!radio::parseHttpHead(raw.substr(0, he + sep), m.head)) return "head";
    if (!(m.head.status >= 300 && m.head.status < 400)) {
        const std::string e = http_detail::decodeBody(raw.substr(he + sep), m.head, maxBody, m.body);
        if (!e.empty()) return e;
    }
    out = std::move(m);
    return "";
}

/** Fejlécnév vagy -érték biztonságos-e (nincs benne sortörés vagy más vezérlőkarakter: fejléc-befecskendezés ellen). */
inline bool safeHeaderText(const std::string& s) {
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7F) return false;
    }
    return true;
}

namespace http_detail {
/**
 * Egyetlen HTTP/1.1 kérés egy IPv4-címre (Connection: close), a teljes időkorláttal; a válasz nyers bájtjai a
 * kapcsolat zárásáig (vagy a Content-Length szerinti végéig). Átirányítást nem követ. "" rendben, különben "target",
 * "header", "socket", "connect", "send", "timeout", "size", "cancel".
 */
inline std::string exchangeRaw(uint32_t ip, uint16_t port, const std::string& method, const std::string& target,
                               const std::vector<std::pair<std::string, std::string>>& headers, const std::string& reqBody,
                               size_t maxBody, int timeoutMs, std::string& raw, const std::atomic<bool>* cancel = nullptr) {
    using Clock = std::chrono::steady_clock;
    if (method.empty() || target.empty() || target[0] != '/' || target.size() > radio::kMaxUrlLength ||
        target.find(' ') != std::string::npos || !safeHeaderText(method) || !safeHeaderText(target))
        return "target";
    for (const auto& h : headers)
        if (h.first.empty() || !safeHeaderText(h.first) || !safeHeaderText(h.second) || h.first.find(':') != std::string::npos)
            return "header";
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    auto left = [&]() -> int {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        return ms > 0 ? static_cast<int>(ms) : 0;
    };
    net::socket_t s = net::openSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == net::kInvalidSocket) return "socket";
    net::setNonBlocking(s, true);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(ip);
    ::connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof(a));
    {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        const int ms = left();
        timeval tv{ ms / 1000, (ms % 1000) * 1000 };
#ifdef _WIN32
        const int r = ::select(0, nullptr, &w, nullptr, &tv);
#else
        const int r = ::select(s + 1, nullptr, &w, nullptr, &tv);
#endif
        int soErr = 0;
#ifdef _WIN32
        int el = sizeof(soErr);
#else
        socklen_t el = sizeof(soErr);
#endif
        if (r <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &el) != 0 || soErr != 0) {
            net::closeSocket(s);
            return r == 0 ? "timeout" : "connect";
        }
    }
    std::string req = method + " " + target + " HTTP/1.1\r\nHost: " + upnp::v4Text(ip) + ":" + std::to_string(port) +
                      "\r\nUser-Agent: " + upnp::ssdp::serverHeader() + "\r\nConnection: close\r\n";
    for (const auto& h : headers) req += h.first + ": " + h.second + "\r\n";
    if (!reqBody.empty() || method == "POST") req += "Content-Length: " + std::to_string(reqBody.size()) + "\r\n";
    req += "\r\n" + reqBody;
    size_t off = 0;
    while (off < req.size()) {
        const long long n = net::sendSome(s, req.data() + off, req.size() - off);
        if (n > 0) { off += static_cast<size_t>(n); continue; }
        if (n < 0 && net::wouldBlock() && left() > 0) {
            fd_set w;
            FD_ZERO(&w);
            FD_SET(s, &w);
            timeval tv{ 0, 20 * 1000 };
#ifdef _WIN32
            ::select(0, nullptr, &w, nullptr, &tv);
#else
            ::select(s + 1, nullptr, &w, nullptr, &tv);
#endif
            continue;
        }
        net::closeSocket(s);
        return left() > 0 ? "send" : "timeout";
    }
    // olvasás a kapcsolat zárásáig; a fejléc + a törzs + a darabolás többlete fölött megszakítjuk
    const size_t cap = kMaxHttpHead + maxBody + maxBody / 8 + 1024;
    raw.clear();
    char buf[4096];
    bool closed = false;
    while (left() > 0) {
        if (cancel && cancel->load()) { net::closeSocket(s); return "cancel"; }
        if (!upnp::waitReadable(s, std::min(left(), 100))) continue;
        const long long n = net::recvSome(s, buf, sizeof(buf));
        if (n == 0) { closed = true; break; }
        if (n < 0) {
            if (net::wouldBlock()) continue;
            closed = true;   // kapcsolat bontva: ami megjött, azt értékeljük
            break;
        }
        raw.append(buf, static_cast<size_t>(n));
        if (raw.size() > cap) { net::closeSocket(s); return "size"; }
        // ha a fejlécben pontos hossz van és megérkezett, nem kell a zárásra várni
        const size_t he = raw.find("\r\n\r\n");
        if (he != std::string::npos) {
            radio::HttpHead h;
            if (radio::parseHttpHead(raw.substr(0, he + 4), h)) {
                if (h.status >= 300 && h.status < 400) { closed = true; break; }
                const std::string cl = h.get("content-length");
                if (!cl.empty() && cl.size() <= 12 && cl.find_first_not_of("0123456789") == std::string::npos) {
                    const size_t want = static_cast<size_t>(std::stoull(cl));
                    if (want > maxBody) { net::closeSocket(s); return "size"; }
                    if (raw.size() - (he + 4) >= want) { closed = true; break; }
                }
            }
        }
    }
    net::closeSocket(s);
    if (!closed) return "timeout";
    return "";
}
} // namespace http_detail

/**
 * Egyetlen HTTP/1.1 kérés egy IPv4-címre (Connection: close), a teljes időkorláttal és mérethatárral. Átirányítást
 * nem követ. "" rendben, különben a hiba kódja ("socket", "connect", "send", "timeout", "size" és a
 * parseHttpResponse kódjai).
 */
inline std::string httpRequest(uint32_t ip, uint16_t port, const std::string& method, const std::string& target,
                               const std::string& reqBody, const std::string& contentType, size_t maxBody, int timeoutMs,
                               std::string& outBody) {
    std::vector<std::pair<std::string, std::string>> hs = { { "Accept", "*/*" } };
    if (!reqBody.empty() || method == "POST") hs.emplace_back("Content-Type", contentType);
    std::string raw;
    const std::string e = http_detail::exchangeRaw(ip, port, method, target, hs, reqBody, maxBody, timeoutMs, raw);
    if (!e.empty()) return e;
    return parseHttpResponse(raw, maxBody, outBody);
}

/**
 * Egy HTTP/1.1 kérés tetszőleges fejlécekkel (pl. SOAPACTION, CALLBACK, SID), a válasz bármely állapotkóddal
 * (out.head.status). A fejlécnevekben és -értékekben vezérlőkarakter nem lehet ("header"). Átirányítást nem követ.
 * "" rendben, különben a hiba kódja ("target", "header", "socket", "connect", "send", "timeout", "size", "cancel" és
 * a parseHttpMessage kódjai).
 */
inline std::string httpExchange(uint32_t ip, uint16_t port, const std::string& method, const std::string& target,
                                const std::vector<std::pair<std::string, std::string>>& headers, const std::string& reqBody,
                                size_t maxBody, int timeoutMs, HttpMessage& out, const std::atomic<bool>* cancel = nullptr) {
    std::string raw;
    const std::string e = http_detail::exchangeRaw(ip, port, method, target, headers, reqBody, maxBody, timeoutMs, raw, cancel);
    if (!e.empty()) return e;
    return parseHttpMessage(raw, maxBody, out);
}

/** Egy szolgáltatás a leírás serviceList-jéből (UDA 1.1, 2.3), a címek még feloldás nélkül. */
struct ServiceEntry {
    std::string serviceType, serviceId;
    std::string scpdUrl, controlUrl, eventSubUrl;   // a leírás szövege (relatív vagy abszolút); a feloldás és a címszabály: upnp_control.hpp
    std::string deviceType, udn;                    // az eszköz (gyökér vagy beágyazott), amelyhez tartozik
};

/** A leíró-XML-ből továbbadott adatok (sorozatszám, MAC és más mező nélkül). */
struct DeviceDescription {
    std::string friendlyName, manufacturer, modelName;
    std::vector<std::string> udns;           // a gyökér- és a beágyazott eszközök UDN-jei ("uuid:…"), az első a gyökéré
    std::vector<std::string> deviceTypes;    // a gyökér- és a beágyazott eszközök típusai
    std::vector<std::string> serviceTypes;   // az összes serviceList/service/serviceType
    std::vector<ServiceEntry> services;      // a szolgáltatások címekkel (legfeljebb 64), a vezérlőpontnak
    std::string urlBase;                     // a régi (UDA 1.0) URLBase, ha van; a címszabály erre is vonatkozik
};

namespace detail {
inline void collectDevice(const upnp::XmlNode& dev, DeviceDescription& d, int depth) {
    if (depth > 4) return;
    auto add = [](std::vector<std::string>& v, const std::string& s) {
        const std::string t = radio::cleanText(upnp::trim(s), 256);
        if (!t.empty() && v.size() < 64 && std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
    };
    // a címek szövege változatlanul: a hibás alakot (vezérlőkarakter, túl hosszú, más séma) a feloldás utasítja el
    auto url = [](const std::string& s) { return upnp::trim(s); };
    add(d.udns, dev.childText("UDN"));
    add(d.deviceTypes, dev.childText("deviceType"));
    const std::string devType = radio::cleanText(upnp::trim(dev.childText("deviceType")), 256);
    const std::string devUdn = radio::cleanText(upnp::trim(dev.childText("UDN")), 256);
    if (const upnp::XmlNode* sl = dev.child("serviceList"))
        for (const auto& sv : sl->children) {
            if (sv.name != "service") continue;
            add(d.serviceTypes, sv.childText("serviceType"));
            if (d.services.size() >= 64) continue;
            ServiceEntry e;
            e.serviceType = radio::cleanText(upnp::trim(sv.childText("serviceType")), 256);
            e.serviceId = radio::cleanText(upnp::trim(sv.childText("serviceId")), 256);
            e.scpdUrl = url(sv.childText("SCPDURL"));
            e.controlUrl = url(sv.childText("controlURL"));
            e.eventSubUrl = url(sv.childText("eventSubURL"));
            e.deviceType = devType;
            e.udn = devUdn;
            if (!e.serviceType.empty()) d.services.push_back(std::move(e));
        }
    if (const upnp::XmlNode* dl = dev.child("deviceList"))
        for (const auto& c : dl->children)
            if (c.name == "device") collectDevice(c, d, depth + 1);
}
} // namespace detail

/** Az eszközleírás bontása (UDA 1.1, 2.3); false: nem jól formált, nincs root/device, vagy túl nagy. */
inline bool parseDescription(const std::string& xmlText, DeviceDescription& out) {
    if (xmlText.size() > kMaxDescBytes) return false;
    upnp::XmlNode root;
    if (!upnp::parseXml(xmlText, root) || root.name != "root") return false;
    const upnp::XmlNode* dev = root.child("device");
    if (!dev) return false;
    DeviceDescription d;
    d.friendlyName = radio::cleanText(upnp::trim(dev->childText("friendlyName")), kMaxTextBytes);
    d.manufacturer = radio::cleanText(upnp::trim(dev->childText("manufacturer")), kMaxTextBytes);
    d.modelName = radio::cleanText(upnp::trim(dev->childText("modelName")), kMaxTextBytes);
    d.urlBase = upnp::trim(root.childText("URLBase"));   // a hibás alakot a feloldás utasítja el (a leírás legfeljebb 64 KiB)
    detail::collectDevice(*dev, d, 0);
    out = std::move(d);
    return true;
}

/** Egy SSDP-n talált, leírással együtt lekért eszköz. */
struct SsdpFinding {
    uint32_t ip = 0;                         // a válasz forráscíme (= a LOCATION hostja)
    uint16_t port = 0;                       // a LOCATION portja
    std::string location;                    // a LOCATION (a checkLocation szabálya szerint ellenőrizve)
    std::vector<std::string> sts;            // a válaszok ST-i
    std::vector<std::string> usnUdns;        // a válaszok USN-jéből kiolvasott UDN-ek
    DeviceDescription desc;
};

/** Egy keresés nyers eredménye: LOCATION -> forráscím és a hozzá érkezett ST-k / USN-ek. */
struct SsdpLocation {
    uint32_t ip = 0;
    std::vector<std::string> sts, udns;
};

/**
 * Az M-SEARCH kiküldése minden magánhálózati interfészen, másodpercenként ismételve, és a válaszok gyűjtése
 * timeoutMs ideig. A válasz forráscíme magáncím kell legyen, és valamelyik interfész alhálózatában; a LOCATION a
 * checkLocation szabálya szerint (más címre mutató LOCATION-t eldobunk). targets: a keresett ST-k (nullptr: a
 * searchTargets() listája; a streamer-cél újracsatlakozásakor pl. "uuid:…", UDA 1.1, 1.3.2).
 */
inline std::map<std::string, SsdpLocation> ssdpSearch(const std::vector<Iface>& ifs, int timeoutMs,
                                                      const std::atomic<bool>* cancel = nullptr,
                                                      const std::vector<std::string>* targets = nullptr) {
    std::map<std::string, SsdpLocation> found;
    if (ifs.empty()) return found;
    net::socket_t s = net::openSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == net::kInvalidSocket) return found;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = 0;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) { net::closeSocket(s); return found; }
    unsigned char ttl = 2;   // UDA 1.1, 1.1.2
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof(ttl));
    unsigned char loop = 1;  // a gépen futó lejátszók is válaszolhassanak (a saját vevőnket az UDN szűri ki)
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, reinterpret_cast<const char*>(&loop), sizeof(loop));
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(upnp::ssdp::kPort);
    inet_pton(AF_INET, upnp::ssdp::kGroup, &group.sin_addr);

    auto sendAll = [&]() {
        for (const auto& f : ifs) {
            in_addr ia{};
            ia.s_addr = htonl(f.ip);
            setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*>(&ia), sizeof(ia));
            for (const auto& st : targets ? *targets : searchTargets()) {
                if (!safeHeaderText(st) || st.size() > 256) continue;
                const std::string m = buildMSearch(st, 1);
                ::sendto(s, m.data(), static_cast<int>(m.size()), 0, reinterpret_cast<const sockaddr*>(&group), sizeof(group));
            }
        }
    };
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto lastSend = start;
    sendAll();
    char buf[kMaxHttpHead + 1];
    while (Clock::now() - start < std::chrono::milliseconds(timeoutMs)) {
        if (cancel && cancel->load()) break;
        const auto now = Clock::now();
        if (now - lastSend >= std::chrono::seconds(1)) {
            sendAll();
            lastSend = now;
        }
        if (!upnp::waitReadable(s, 50)) continue;
        sockaddr_in from{};
#ifdef _WIN32
        int fl = sizeof(from);
#else
        socklen_t fl = sizeof(from);
#endif
        const int n = ::recvfrom(s, buf, static_cast<int>(sizeof(buf)), 0, reinterpret_cast<sockaddr*>(&from), &fl);
        if (n <= 0 || static_cast<size_t>(n) > kMaxHttpHead) continue;
        const uint32_t src = ntohl(from.sin_addr.s_addr);
        if (!upnp::isPrivateV4(src) || !upnp::ifaceFor(ifs, src)) continue;
        SsdpReply r;
        if (!parseSsdpReply(std::string(buf, static_cast<size_t>(n)), r)) continue;
        radio::RadioUrl u;
        if (!checkLocation(r.location, src, u).empty()) continue;
        const std::string key = u.str();
        auto it = found.find(key);
        if (it == found.end()) {
            if (found.size() >= kMaxLocations) continue;
            it = found.emplace(key, SsdpLocation{}).first;
            it->second.ip = src;
        }
        auto& loc = it->second;
        if (std::find(loc.sts.begin(), loc.sts.end(), r.st) == loc.sts.end() && loc.sts.size() < 16) loc.sts.push_back(r.st);
        const std::string udn = udnFromUsn(r.usn);
        if (!udn.empty() && std::find(loc.udns.begin(), loc.udns.end(), udn) == loc.udns.end() && loc.udns.size() < 16)
            loc.udns.push_back(udn);
    }
    net::closeSocket(s);
    return found;
}

/**
 * A leírások lekérése (legfeljebb kMaxParallelFetch párhuzamosan, egyenként 1,5 s, 64 KiB, átirányítás nélkül) és
 * bontása. A sikertelen lekérés / bontás kimarad.
 */
inline std::vector<SsdpFinding> fetchDescriptions(const std::map<std::string, SsdpLocation>& locs) {
    struct Job {
        std::string url;
        SsdpLocation loc;
        bool ok = false;
        SsdpFinding f;
    };
    std::vector<Job> jobs;
    for (const auto& kv : locs) jobs.push_back({ kv.first, kv.second, false, {} });
    for (size_t b = 0; b < jobs.size(); b += kMaxParallelFetch) {
        std::vector<std::thread> th;
        const size_t e = std::min(jobs.size(), b + kMaxParallelFetch);
        for (size_t i = b; i < e; ++i) {
            th.emplace_back([&j = jobs[i]] {
                radio::RadioUrl u;
                if (!checkLocation(j.url, j.loc.ip, u).empty()) return;   // ugyanaz a szabály a lekérés előtt is
                std::string body;
                if (!httpRequest(j.loc.ip, u.effectivePort(), "GET", u.target, "", "", kMaxDescBytes, kFetchTimeoutMs, body).empty())
                    return;
                DeviceDescription d;
                if (!parseDescription(body, d)) return;
                j.f.ip = j.loc.ip;
                j.f.port = u.effectivePort();
                j.f.location = u.str();
                j.f.sts = j.loc.sts;
                j.f.usnUdns = j.loc.udns;
                j.f.desc = std::move(d);
                j.ok = true;
            });
        }
        for (auto& t : th) t.join();
    }
    std::vector<SsdpFinding> out;
    for (auto& j : jobs)
        if (j.ok) out.push_back(std::move(j.f));
    return out;
}

} // namespace ee_analyzer::streamer
