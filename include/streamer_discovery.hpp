#pragma once
/**
 * @file streamer_discovery.hpp
 * @brief Streamer-felderítés: a helyi hálózat hálózati lejátszóinak felismerése és listája (1. fázis: csak
 *        felismerés; lejátszás nincs).
 *
 * Források (a protokollnevek itt csak technikai azonosítók, a felületre nem kerülnek ki):
 *  - SSDP (ssdp_search.hpp): UPnP MediaRenderer, OpenHome Product, HEOS (ACT-Denon), Sonos (ZonePlayer) a leíró-XML-lel;
 *  - mDNS (mdns_browser.hpp, streamerServices()): _raop, _airplay, _googlecast, _spotify-connect, _tidalconnect,
 *    _musc (BluOS), _sueS800Device (HEOS), _sonos;
 *  - LMS: UDP-szórás a 3483-as portra ('e' + NAME, JSON, VERS, UUID TLV, 0 hosszal), az 'E' válasz bontása, utána csak
 *    olvasó JSON-RPC (`players 0 100`) a válaszoló szerverre;
 *  - BluOS: GET http://ip:11000/SyncStatus (name, modelName).
 * Minden HTTP-kérés a ssdp_search.hpp szabálya szerint: csak http://, a cél magáncím és a válasz/hirdetés forráscíme,
 * átirányítás nincs, legfeljebb 64 KiB, 1,5 s.
 *
 * Összevonás IP szerint: egy IP több protokollja egy eszköz; az egy IP-n lévő, eltérő UDN-ű UPnP-eszközök külön sorok
 * (a többi protokoll az IP első sorához kerül). Névsorrend: UPnP friendlyName > Cast "fn" > BluOS SyncStatus név >
 * mDNS példánynév > LMS név; ha egyik sincs, az IP-cím. A saját gép UPnP-vevője (saját UDN) kimarad.
 * Tovább nem adott adatok: sorozatszám, MAC, LMS playerid. Az azonosító (id) az UDN, illetve az IP hash-e.
 *
 * NINCS MEGVALÓSÍTVA: Roon Ready (zárt protokoll); a _tidalconnect._tcp típusnév valódi eszközön ellenőrizendő.
 */
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "mdns_browser.hpp"
#include "mini_json.hpp"
#include "net_compat.hpp"
#include "radio_net.hpp"
#include "ssdp_search.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

namespace ee_analyzer::streamer {

// ------------------------------------------------------------------ kimenet

struct Protocol {
    std::string kind;          // upnp-renderer, openhome, heos, sonos, lms, bluos, raop, airplay, cast, spotify, tidal
    int port = 0;              // 0: nincs saját portja (pl. LMS-lejátszó, amit a szerver vezérel)
    bool controllable = false; // csak az upnp-renderer (a 2. fázisban ezt vezérelhetjük)
};

struct Device {
    std::string id, name, manufacturer, model;
    std::vector<std::string> addrs;
    std::vector<Protocol> protocols;
    // Csak a motoron belül (a "streamers" üzenetbe nem kerül): a UPnP-renderer vezérléséhez (streamer_bridge.hpp)
    uint32_t ip = 0;               // a sor címe
    std::string udn;               // a sor UDN-je (az újracsatlakozáskor ezzel keressük újra)
    std::string rendererLocation;  // a MediaRenderer leírásának címe (üres: nincs vezérelhető renderer)
};

// ------------------------------------------------------------------ mDNS

/** A streamer-felderítés mDNS-szolgáltatásai (típus -> kind). */
inline const MdnsServiceList& streamerServices() {
    static const MdnsServiceList k = {
        { "_raop._tcp.local", "raop" },
        { "_airplay._tcp.local", "airplay" },
        { "_googlecast._tcp.local", "cast" },
        { "_spotify-connect._tcp.local", "spotify" },
        { "_tidalconnect._tcp.local", "tidal" },        // ellenőrizendő: valódi eszközön még nem láttuk
        { "_musc._tcp.local", "bluos" },
        { "_sueS800Device._tcp.local", "heos" },
        { "_sonos._tcp.local", "sonos" },
    };
    return k;
}

/** A RAOP-példánynév "MAC@Név" alakú: a hexa előtag (és a @) nélkül. */
inline std::string stripRaopPrefix(const std::string& instance) {
    const size_t at = instance.find('@');
    if (at == std::string::npos || at == 0 || at > 17) return instance;
    for (size_t i = 0; i < at; ++i)
        if (!std::isxdigit(static_cast<unsigned char>(instance[i])) && instance[i] != ':' && instance[i] != '-') return instance;
    return instance.substr(at + 1);
}

inline std::string txtOf(const DiscoveredService& s, const char* k) {
    auto it = s.txt.find(k);
    return it == s.txt.end() ? std::string() : radio::cleanText(it->second, kMaxTextBytes);
}

// ------------------------------------------------------------------ LMS

constexpr uint16_t kLmsPort = 3483;

/** A felderítő csomag: 'e', utána a kért mezők címkéi 0 hosszal (NAME, JSON, VERS, UUID). */
inline std::vector<uint8_t> buildLmsDiscovery() {
    std::vector<uint8_t> p = { 'e' };
    for (const char* t : { "NAME", "JSON", "VERS", "UUID" }) {
        p.insert(p.end(), t, t + 4);
        p.push_back(0);
    }
    return p;
}

struct LmsServer {
    uint32_t ip = 0;
    std::string name, version, uuid;
    uint16_t jsonPort = 0;
};

/** Az 'E' válasz bontása (4 bájtos címke + 1 bájt hossz + érték). false: nem válasz, csonka, vagy nincs JSON-port. */
inline bool parseLmsReply(const uint8_t* p, size_t n, LmsServer& out) {
    if (!p || n < 1 || n > 1500 || p[0] != 'E') return false;
    LmsServer s;
    size_t off = 1;
    while (off < n) {
        if (off + 5 > n) return false;
        const std::string tag(reinterpret_cast<const char*>(p + off), 4);
        const size_t len = p[off + 4];
        off += 5;
        if (off + len > n) return false;
        const std::string val(reinterpret_cast<const char*>(p + off), len);
        off += len;
        if (tag == "NAME") s.name = radio::cleanText(val, kMaxTextBytes);
        else if (tag == "VERS") s.version = radio::cleanText(val, 32);
        else if (tag == "UUID") s.uuid = radio::cleanText(val, 64);
        else if (tag == "JSON") {
            if (val.empty() || val.size() > 5) return false;
            unsigned v = 0;
            for (char c : val) {
                if (c < '0' || c > '9') return false;
                v = v * 10 + static_cast<unsigned>(c - '0');
            }
            if (v == 0 || v > 65535) return false;
            s.jsonPort = static_cast<uint16_t>(v);
        }
        // ismeretlen címke: átlépjük
    }
    if (s.jsonPort == 0) return false;
    out = std::move(s);
    return true;
}

struct LmsPlayer {
    uint32_t ip = 0;      // a lejátszó címe (csak magáncím)
    std::string name, model;
};

/** A JSON-RPC kérés törzse (csak olvasó: a lejátszók listája). */
inline std::string lmsPlayersRequest() {
    return R"({"id":1,"method":"slim.request","params":["",["players","0","100"]]})";
}

/** A `players` válasz bontása: result.players_loop[] (name, modelname, ip). A playerid / MAC nem kerül tovább. */
inline bool parseLmsPlayers(const std::string& body, std::vector<LmsPlayer>& out) {
    json::Value v;
    if (body.size() > kMaxDescBytes || !json::parse(body, v)) return false;
    const json::Value* res = v.get("result");
    if (!res) return false;
    const json::Value* loop = res->get("players_loop");
    out.clear();
    if (!loop) return true;   // nincs lejátszó
    if (loop->type != json::Value::Type::Array) return false;
    for (const auto& pl : loop->arr) {
        if (out.size() >= 100) break;
        if (pl.type != json::Value::Type::Object) continue;
        LmsPlayer p;
        const json::Value* ip = pl.get("ip");
        const std::string ipText = ip ? ip->stringOr("") : "";
        uint32_t a = 0;
        if (!upnp::parseV4(ipText.substr(0, ipText.find(':')), a) || !upnp::isPrivateV4(a)) continue;
        p.ip = a;
        if (const json::Value* n = pl.get("name")) p.name = radio::cleanText(n->stringOr(""), kMaxTextBytes);
        if (const json::Value* m = pl.get("modelname")) p.model = radio::cleanText(m->stringOr(""), kMaxTextBytes);
        out.push_back(std::move(p));
    }
    return true;
}

/** LMS-szerverek keresése szórással minden magánhálózati interfészen (másodpercenként ismételve). */
inline std::vector<LmsServer> lmsSearch(const std::vector<Iface>& ifs, int timeoutMs, const std::atomic<bool>* cancel = nullptr) {
    std::vector<LmsServer> out;
    if (ifs.empty()) return out;
    net::socket_t s = net::openSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == net::kInvalidSocket) return out;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), sizeof(one));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) { net::closeSocket(s); return out; }
    const std::vector<uint8_t> q = buildLmsDiscovery();
    auto sendAll = [&]() {
        std::vector<uint32_t> dests = { 0xFFFFFFFFu };
        for (const auto& f : ifs) {
            const uint32_t b = f.ip | ~f.mask;
            if (std::find(dests.begin(), dests.end(), b) == dests.end()) dests.push_back(b);
        }
        for (uint32_t d : dests) {
            sockaddr_in to{};
            to.sin_family = AF_INET;
            to.sin_port = htons(kLmsPort);
            to.sin_addr.s_addr = htonl(d);
            ::sendto(s, reinterpret_cast<const char*>(q.data()), static_cast<int>(q.size()), 0,
                     reinterpret_cast<const sockaddr*>(&to), sizeof(to));
        }
    };
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto lastSend = start;
    sendAll();
    uint8_t buf[1501];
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
        const int n = ::recvfrom(s, reinterpret_cast<char*>(buf), static_cast<int>(sizeof(buf)), 0, reinterpret_cast<sockaddr*>(&from), &fl);
        if (n <= 0) continue;
        const uint32_t src = ntohl(from.sin_addr.s_addr);
        if (!upnp::isPrivateV4(src) || !upnp::ifaceFor(ifs, src)) continue;
        LmsServer srv;
        if (!parseLmsReply(buf, static_cast<size_t>(n), srv)) continue;
        srv.ip = src;
        bool dup = false;
        for (const auto& o : out)
            if (o.ip == srv.ip && o.jsonPort == srv.jsonPort) dup = true;
        if (!dup && out.size() < 16) out.push_back(std::move(srv));
    }
    net::closeSocket(s);
    return out;
}

/** A szerver lejátszói (csak olvasó JSON-RPC a válaszoló szerver címére). */
inline bool lmsFetchPlayers(const LmsServer& srv, std::vector<LmsPlayer>& out) {
    if (!upnp::isPrivateV4(srv.ip) || srv.jsonPort == 0) return false;
    std::string body;
    if (!httpRequest(srv.ip, srv.jsonPort, "POST", "/jsonrpc.js", lmsPlayersRequest(), "application/json", kMaxDescBytes,
                     kFetchTimeoutMs, body)
             .empty())
        return false;
    return parseLmsPlayers(body, out);
}

// ------------------------------------------------------------------ BluOS

struct BluosStatus {
    std::string name, model;
};

/** A SyncStatus válasz bontása: <SyncStatus name="…" modelName="…" …>. A többi attribútum (MAC stb.) nem kerül tovább. */
inline bool parseSyncStatus(const std::string& xmlText, BluosStatus& out) {
    if (xmlText.size() > kMaxDescBytes) return false;
    upnp::XmlNode root;
    if (!upnp::parseXml(xmlText, root) || root.name != "SyncStatus") return false;
    BluosStatus b;
    b.name = radio::cleanText(upnp::trim(root.attr("name")), kMaxTextBytes);
    b.model = radio::cleanText(upnp::trim(root.attr("modelName")), kMaxTextBytes);
    out = std::move(b);
    return true;
}

inline bool bluosFetch(uint32_t ip, uint16_t port, BluosStatus& out) {
    if (!upnp::isPrivateV4(ip)) return false;
    std::string body;
    if (!httpRequest(ip, port ? port : 11000, "GET", "/SyncStatus", "", "", kMaxDescBytes, kFetchTimeoutMs, body).empty())
        return false;
    return parseSyncStatus(body, out);
}

// ------------------------------------------------------------------ összevonás (tiszta függvény)

/** Az mDNS-szolgáltatás címe: a hirdetés forráscíme, ha RFC 1918; 0: nincs használható cím. */
inline uint32_t mdnsSourceIp(const std::string& source) {
    uint32_t a = 0;
    if (!source.empty() && upnp::parseV4(source, a) && upnp::isPrivateV4(a)) return a;
    return 0;
}

struct MdnsFinding {
    DiscoveredService svc;
    uint32_t ip = 0;   // a hirdetés forráscíme (magáncím)
};

struct Findings {
    std::vector<SsdpFinding> ssdp;
    std::vector<MdnsFinding> mdns;
    std::map<uint32_t, BluosStatus> bluos;            // IP -> SyncStatus
    std::vector<LmsServer> lmsServers;
    std::vector<LmsPlayer> lmsPlayers;
};

inline std::string stableId(const std::string& key) {
    uint64_t h = 1469598103934665603ull;   // FNV-1a 64
    for (unsigned char c : key) {
        h ^= c;
        h *= 1099511628211ull;
    }
    char buf[24];
    std::snprintf(buf, sizeof(buf), "s%016llx", static_cast<unsigned long long>(h));
    return buf;
}

namespace detail {
struct Row {
    uint32_t ip = 0;
    std::string udn;
    Device dev;
    int nameRank = 99, modelRank = 99;
};
inline void setName(Row& r, const std::string& v, int rank) {
    if (!v.empty() && rank < r.nameRank) { r.dev.name = v; r.nameRank = rank; }
}
inline void setModel(Row& r, const std::string& v, int rank) {
    if (!v.empty() && rank < r.modelRank) { r.dev.model = v; r.modelRank = rank; }
}
inline void addProto(Row& r, const std::string& kind, int port) {
    for (const auto& p : r.dev.protocols)
        if (p.kind == kind && p.port == port) return;
    Protocol p;
    p.kind = kind;
    p.port = port;
    p.controllable = kind == "upnp-renderer";
    r.dev.protocols.push_back(p);
}
inline bool hasPrefix(const std::vector<std::string>& v, const char* pre) {
    for (const auto& s : v)
        if (s.rfind(pre, 0) == 0) return true;
    return false;
}
} // namespace detail

/** A források összevonása eszközlistává (lásd a fájl elején). selfUdns: a saját vevő(k) UDN-je ("uuid:…" alakban). */
inline std::vector<Device> mergeFindings(const Findings& in, const std::set<std::string>& selfUdns) {
    using detail::Row;
    std::vector<Row> rows;
    auto firstRowAt = [&](uint32_t ip) -> Row& {
        for (auto& r : rows)
            if (r.ip == ip) return r;
        Row r;
        r.ip = ip;
        rows.push_back(std::move(r));
        return rows.back();
    };

    // 1. SSDP / UPnP: IP + UDN szerint külön sorok
    std::vector<const SsdpFinding*> ss;
    for (const auto& f : in.ssdp) ss.push_back(&f);
    std::sort(ss.begin(), ss.end(), [](const SsdpFinding* a, const SsdpFinding* b) {
        const std::string ua = a->desc.udns.empty() ? std::string() : a->desc.udns[0];
        const std::string ub = b->desc.udns.empty() ? std::string() : b->desc.udns[0];
        return a->ip != b->ip ? a->ip < b->ip : ua < ub;
    });
    for (const SsdpFinding* f : ss) {
        if (!upnp::isPrivateV4(f->ip)) continue;
        bool self = false;
        for (const auto& u : f->desc.udns) self = self || selfUdns.count(u) > 0;
        for (const auto& u : f->usnUdns) self = self || selfUdns.count(u) > 0;
        if (self) continue;
        std::vector<std::string> types = f->sts;
        types.insert(types.end(), f->desc.deviceTypes.begin(), f->desc.deviceTypes.end());
        types.insert(types.end(), f->desc.serviceTypes.begin(), f->desc.serviceTypes.end());
        std::vector<std::string> kinds;
        if (detail::hasPrefix(types, "urn:schemas-upnp-org:device:MediaRenderer:")) kinds.push_back("upnp-renderer");
        if (detail::hasPrefix(types, "urn:av-openhome-org:service:Product:")) kinds.push_back("openhome");
        if (detail::hasPrefix(types, "urn:schemas-denon-com:device:ACT-Denon:")) kinds.push_back("heos");
        if (detail::hasPrefix(types, "urn:schemas-upnp-org:device:ZonePlayer:")) kinds.push_back("sonos");
        if (kinds.empty()) continue;
        const std::string udn = !f->desc.udns.empty() ? f->desc.udns[0] : (!f->usnUdns.empty() ? f->usnUdns[0] : std::string());
        Row* row = nullptr;
        for (auto& r : rows)
            if (r.ip == f->ip && r.udn == udn) row = &r;
        if (!row) {
            Row r;
            r.ip = f->ip;
            r.udn = udn;
            rows.push_back(std::move(r));
            row = &rows.back();
        }
        detail::setName(*row, f->desc.friendlyName, 0);
        detail::setModel(*row, f->desc.modelName, 0);
        if (row->dev.manufacturer.empty()) row->dev.manufacturer = f->desc.manufacturer;
        if (row->dev.rendererLocation.empty() && !f->location.empty() &&
            std::find(kinds.begin(), kinds.end(), "upnp-renderer") != kinds.end())
            row->dev.rendererLocation = f->location;
        for (const auto& k : kinds) detail::addProto(*row, k, f->port);
    }

    // 2. mDNS: az IP első sorához
    for (const auto& m : in.mdns) {
        if (!upnp::isPrivateV4(m.ip)) continue;
        const DiscoveredService& s = m.svc;
        if (s.kind.empty()) continue;
        Row& r = firstRowAt(m.ip);
        std::string inst = radio::cleanText(s.instance.empty() ? s.name : s.instance, kMaxTextBytes);
        if (s.kind == "raop") inst = stripRaopPrefix(inst);
        if (s.kind == "cast") {
            detail::setName(r, txtOf(s, "fn"), 1);
            detail::setModel(r, txtOf(s, "md"), 1);
        }
        if (s.kind == "airplay" || s.kind == "raop") {
            const std::string model = txtOf(s, "model");
            detail::setModel(r, model.empty() ? txtOf(s, "am") : model, 2);
        }
        detail::setName(r, inst, 3);
        detail::addProto(r, s.kind, s.port);
    }

    // 3. BluOS SyncStatus
    for (const auto& kv : in.bluos) {
        if (!upnp::isPrivateV4(kv.first)) continue;
        Row& r = firstRowAt(kv.first);
        detail::setName(r, kv.second.name, 2);
        detail::setModel(r, kv.second.model, 3);
    }

    // 4. LMS: a szerver és a lejátszói
    for (const auto& s : in.lmsServers) {
        if (!upnp::isPrivateV4(s.ip)) continue;
        Row& r = firstRowAt(s.ip);
        detail::setName(r, s.name, 4);
        detail::addProto(r, "lms", s.jsonPort);
    }
    for (const auto& p : in.lmsPlayers) {
        if (!upnp::isPrivateV4(p.ip)) continue;
        Row& r = firstRowAt(p.ip);
        detail::setName(r, p.name, 4);
        detail::setModel(r, p.model, 4);
        detail::addProto(r, "lms", 0);
    }

    std::vector<Device> out;
    for (auto& r : rows) {
        if (r.dev.protocols.empty()) continue;
        const std::string ip = upnp::v4Text(r.ip);
        r.dev.addrs = { ip };
        r.dev.ip = r.ip;
        r.dev.udn = r.udn;
        if (r.dev.name.empty()) r.dev.name = ip;
        r.dev.id = stableId(r.udn.empty() ? "ip:" + ip : "udn:" + r.udn + "@" + ip);
        out.push_back(std::move(r.dev));
    }
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::stable_sort(out.begin(), out.end(), [&](const Device& a, const Device& b) {
        const std::string la = lower(a.name), lb = lower(b.name);
        return la != lb ? la < lb : a.addrs[0] < b.addrs[0];
    });
    return out;
}

// ------------------------------------------------------------------ élő felderítés

struct Options {
    int timeoutMs = 3000;                 // a keresések ideje (SSDP, mDNS, LMS párhuzamosan)
    std::set<std::string> selfUdns;       // a saját UPnP-vevő UDN-je(i), "uuid:…"
    bool ssdp = true, mdns = true, lms = true;
    bool customIfaces = false;            // igaz: az ifaces lista, különben upnp::privateIfaces()
    std::vector<Iface> ifaces;
    const std::atomic<bool>* cancel = nullptr;
};

/**
 * A teljes felderítés: a három keresés párhuzamosan (timeoutMs), utána a leírások / SyncStatus / LMS-lejátszók
 * lekérése (egyenként legfeljebb 1,5 s), végül az összevonás. Blokkol: háttérszálról hívandó.
 */
inline std::vector<Device> discoverStreamers(const Options& o) {
    const std::vector<Iface> ifs = o.customIfaces ? o.ifaces : upnp::privateIfaces();
    Findings f;
    std::thread tSsdp, tMdns, tLms;
    if (o.ssdp)
        tSsdp = std::thread([&] { f.ssdp = fetchDescriptions(ssdpSearch(ifs, o.timeoutMs, o.cancel)); });
    std::vector<MdnsFinding> mdns;
    std::map<uint32_t, BluosStatus> bluos;
    if (o.mdns)
        tMdns = std::thread([&] {
            for (auto& s : MdnsBrowser::browseServices(std::chrono::milliseconds(o.timeoutMs), streamerServices())) {
                MdnsFinding m;
                m.ip = mdnsSourceIp(s.source);
                if (!m.ip || !upnp::ifaceFor(ifs, m.ip)) continue;
                m.svc = std::move(s);
                mdns.push_back(std::move(m));
            }
            std::vector<std::pair<uint32_t, uint16_t>> blu;
            for (const auto& m : mdns)
                if (m.svc.kind == "bluos" && blu.size() < kMaxParallelFetch) {
                    bool dup = false;
                    for (const auto& b : blu) dup = dup || b.first == m.ip;
                    if (!dup) blu.emplace_back(m.ip, static_cast<uint16_t>(m.svc.port > 0 && m.svc.port < 65536 ? m.svc.port : 11000));
                }
            std::vector<BluosStatus> res(blu.size());
            std::vector<char> ok(blu.size(), 0);
            std::vector<std::thread> th;
            for (size_t i = 0; i < blu.size(); ++i)
                th.emplace_back([&, i] { ok[i] = bluosFetch(blu[i].first, blu[i].second, res[i]) ? 1 : 0; });
            for (auto& t : th) t.join();
            for (size_t i = 0; i < blu.size(); ++i)
                if (ok[i]) bluos[blu[i].first] = res[i];
        });
    std::vector<LmsServer> servers;
    std::vector<LmsPlayer> players;
    if (o.lms)
        tLms = std::thread([&] {
            servers = lmsSearch(ifs, o.timeoutMs, o.cancel);
            for (const auto& s : servers) {
                std::vector<LmsPlayer> pl;
                if (lmsFetchPlayers(s, pl))
                    for (auto& p : pl)
                        if (upnp::ifaceFor(ifs, p.ip) && players.size() < 256) players.push_back(std::move(p));
            }
        });
    if (tSsdp.joinable()) tSsdp.join();
    if (tMdns.joinable()) tMdns.join();
    if (tLms.joinable()) tLms.join();
    f.mdns = std::move(mdns);
    f.bluos = std::move(bluos);
    f.lmsServers = std::move(servers);
    f.lmsPlayers = std::move(players);
    return mergeFindings(f, o.selfUdns);
}

} // namespace ee_analyzer::streamer
