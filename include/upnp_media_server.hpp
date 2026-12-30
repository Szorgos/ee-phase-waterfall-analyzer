#pragma once
/**
 * @file upnp_media_server.hpp
 * @brief Streamer-lejátszás (2. fázis), 2. lépés: médiakiszolgáló. A kiválasztott UPnP-streamer innen tölti le a sor
 *        számát (A szakasz: az eredeti fájl, érintetlenül), a borítót, és ide küldi a GENA-eseményeit (NOTIFY).
 *
 * Mit csinál:
 *  - kis HTTP/1.1 kiszolgáló a TCP 47825-ös porton (kMediaPort; tesztben állítható). Ha a port foglalt, nem választ
 *    másikat: a start() "port" hibával tér vissza (a tűzfalszabály erre a fix portra szól);
 *  - csak egy saját magánhálózati címen figyel (bindIp: a streamer felé néző interfész), és csak a kiválasztott
 *    streamer címéről (peer) fogad kapcsolatot. Minden más kapcsolatot az elfogadás után azonnal bont, válasz
 *    nélkül, és naplózza (a naplóba token nem kerül);
 *  - az URL-ben nincs fájlútvonal: /m/<token>/<sorszám>.<kiterjesztés> (hang), /c/<token>/<sorszám>.<jpg|png>
 *    (borító), /e/<token>/<kulcs> (GENA-visszahívás, csak NOTIFY). A token 128 bites véletlen (std::random_device:
 *    /dev/urandom, arc4random, rand_s; ugyanaz a forrás, mint a párosításé a ws_bridge.hpp-ban), minden start()-nál
 *    új. A sorszám csak a publish()-sal közzétett fájlra mutat (a sor aktuális és következő száma; legfeljebb
 *    maxItems, a legrégebbi kiesik). Fájlnevet, útvonalat a kérésből soha nem olvasunk;
 *  - az útban csak [A-Za-z0-9/._-] lehet: a %-kódolás (pl. %2e%2e), a "..", a "//" és a "\" 400-as hiba. Rossz vagy
 *    hiányzó token, ismeretlen sorszám, eltérő kiterjesztés: 404;
 *  - GET és HEAD (a /m és a /c alatt), Range: bytes=a-b | a- | -n (RFC 7233): 206 + Content-Range; a nem
 *    teljesíthető tartomány 416 (a Content-Range a teljes méretet adja meg); a szintaktikailag hibás, az ismeretlen
 *    egységű és a több tartományos Range-et az RFC 7233 3.1, illetve 2.1 szerint figyelmen kívül hagyjuk (200, a teljes
 *    fájl);
 *    If-Range mellett is a teljes fájl megy (ETag-et nem adunk);
 *  - fejlécek: Content-Type, Content-Length, Accept-Ranges: bytes, transferMode.dlna.org (hang: Streaming, kép:
 *    Interactive), contentFeatures.dlna.org (hang: DLNA.ORG_OP=01, vagyis bájtalapú tekerés; kDlnaAudioFeatures);
 *  - a NOTIFY-t (legfeljebb 64 KiB törzs, Content-Length kötelező) a hívó kezelője kapja (setNotifyHandler; a 3.
 *    lépésben a cp::EventSubscriber::onNotify).
 *
 * Korlátok: a kérésfej legfeljebb 8 KiB és 64 sor (431), legfeljebb 8 egyidejű kapcsolat, kapcsolatonként legfeljebb
 * 200 kérés. Időkorlátok: a kérésfejnek az első bájttól headerTimeoutMs (10 s) alatt meg kell jönnie (lassú kliens
 * ellen); a következő kérésre idleMs (15 s) várunk; ha a streamer egyáltalán nem olvas, stallMs (300 s) után bontunk.
 * A hosszú stallMs azért kell, mert a streamer szünet közben a TCP-ablak lezárásával áll meg, és utána ugyanazon a
 * kapcsolaton olvas tovább. GET/HEAD törzzsel vagy Transfer-Encodinggal: 400.
 *
 * A „bájtra azonos” átvitelt az élő próba méri: a letöltött bájtok SHA-256-ja egyezik a fájléval
 * (tests/live/media_server_live.py; src/test_media_server.cpp: bájtonkénti összevetés, a Range-darabokra is). A streamer
 * saját dekódolásáról és kimenetéről ez semmit nem mond.
 *
 * Szálak: saját elfogadó szál és kapcsolatonként egy szál; hálózati vagy fájlművelet alatt nincs zár. Valós idejű
 * szálról, illetve a lejátszó vagy a sor zárja alatt nem hívható (a start()/stop() blokkolhat).
 *
 * NINCS MEGVALÓSÍTVA ebben a lépésben: a motorba kötés (mikor indul, melyik szám kerül ki, a NOTIFY továbbítása a
 * feliratkozónak: 3. lépés), és a B szakasz élő WAV-folyama (5. lépés).
 */
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "net_compat.hpp"
#include "upnp_control.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

namespace ee_analyzer::upnp::ms {

constexpr int kMediaPort = 47825;                         // fix port (tűzfal: linux/aqulify-firewalld.xml, firewall.hpp)
constexpr size_t kMaxHeadBytes = 8 * 1024;                // a kérésfej legnagyobb mérete
constexpr size_t kMaxHeaderLines = 64;                    // a kérésfej legtöbb sora
constexpr size_t kMaxNotifyBody = 64 * 1024;              // a NOTIFY-törzs legnagyobb mérete
constexpr int kMaxConnections = 8;                        // egyidejű kapcsolat
constexpr int kMaxRequestsPerConnection = 200;
constexpr uint64_t kMaxFileBytes = 16ull << 30;           // 16 GiB (a DSD256 is bőven belefér)
constexpr size_t kMaxCoverBytes = 16u << 20;              // 16 MiB
constexpr size_t kChunk = 64 * 1024;
constexpr size_t kTokenHex = 32;                          // 128 bit
/** A hang contentFeatures-e: bájtalapú tekerés (OP=01), nem átkódolt (CI=0), DLNA 1.5 streaming / háttér / szünet. */
constexpr const char* kDlnaAudioFeatures = "DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000";
constexpr const char* kDlnaImageFeatures = "DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=00f00000000000000000000000000000";

// ------------------------------------------------------------------ segédek (tisztán, a tesztben közvetlenül hívva)

/** 128 bites véletlen token, 32 kisbetűs hexa jegy. */
inline std::string newToken() {
    static const char* hx = "0123456789abcdef";
    std::random_device rd;
    std::string s;
    s.reserve(kTokenHex);
    while (s.size() < kTokenHex) {
        uint32_t v = rd();
        for (int k = 0; k < 8 && s.size() < kTokenHex; ++k, v >>= 4) s += hx[v & 15];
    }
    return s;
}

/** Állandó idejű összevetés (a token hosszától eltekintve nem szivárogtat időzítést). */
inline bool tokenEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char d = 0;
    for (size_t i = 0; i < a.size(); ++i) d |= static_cast<unsigned char>(a[i] ^ b[i]);
    return d == 0;
}

/** A fájl kiterjesztése kisbetűvel, ha [a-z0-9]{1,5}; különben "". */
inline std::string extOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot + 1 >= path.size()) return {};
    std::string e = path.substr(dot + 1);
    if (e.size() > 5) return {};
    for (char& c : e) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!std::isalnum(static_cast<unsigned char>(c))) return {};
    }
    return e;
}

/** A kiterjesztés MIME-típusa (a streamerek által ismert nevek); "" ismeretlen. */
inline std::string mimeForExt(const std::string& ext) {
    static const std::pair<const char*, const char*> kMap[] = {
        { "flac", "audio/flac" }, { "wav", "audio/wav" }, { "aif", "audio/aiff" }, { "aiff", "audio/aiff" },
        { "aifc", "audio/aiff" }, { "mp3", "audio/mpeg" }, { "mp2", "audio/mpeg" }, { "m4a", "audio/mp4" }, { "mp4", "audio/mp4" },
        { "aac", "audio/aac" }, { "ogg", "audio/ogg" }, { "oga", "audio/ogg" }, { "opus", "audio/ogg" },
        { "wv", "audio/x-wavpack" }, { "caf", "audio/x-caf" }, { "dsf", "audio/x-dsf" }, { "dff", "audio/x-dff" },
        { "ape", "audio/x-ape" }, { "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" }, { "png", "image/png" },
    };
    for (const auto& e : kMap)
        if (ext == e.first) return e.second;
    return {};
}

/** Fejlécbe írható MIME-típus: legfeljebb 100 bájt, csak betű, szám és / . + - ; = szóköz. */
inline bool safeMime(const std::string& m) {
    if (m.empty() || m.size() > 100 || m.find('/') == std::string::npos) return false;
    for (char c : m) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '/' || c == '.' || c == '+' || c == '-' || c == ';' || c == '=' || c == ' ' || c == '_'))
            return false;
    }
    return true;
}

/** A Range fejléc értelmezése (RFC 7233). */
enum class RangeKind {
    Full,            // nincs Range, vagy figyelmen kívül hagyandó (ismeretlen egység, hibás szintaxis, több tartomány)
    Partial,         // 206: first..last (zárt)
    Unsatisfiable,   // 416
};
struct ByteRange { uint64_t first = 0, last = 0; };

namespace detail {
/** Csak számjegyek, legfeljebb 18 (nincs túlcsordulás); false: hibás. */
inline bool parseU64(const std::string& s, uint64_t& out) {
    if (s.empty() || s.size() > 18 || s.find_first_not_of("0123456789") != std::string::npos) return false;
    out = 0;
    for (char c : s) out = out * 10 + static_cast<uint64_t>(c - '0');
    return true;
}
} // namespace detail

inline RangeKind parseRange(const std::string& value, uint64_t size, ByteRange& out) {
    std::string v = trim(value);
    if (v.empty()) return RangeKind::Full;
    const size_t eq = v.find('=');
    if (eq == std::string::npos) return RangeKind::Full;
    std::string unit = trim(v.substr(0, eq));
    for (char& c : unit) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (unit != "bytes") return RangeKind::Full;                    // ismeretlen egység: figyelmen kívül (RFC 7233 3.1)
    const std::string spec = trim(v.substr(eq + 1));
    if (spec.find(',') != std::string::npos) return RangeKind::Full;   // több tartomány: a teljes fájl megy
    const size_t dash = spec.find('-');
    if (dash == std::string::npos) return RangeKind::Full;
    const std::string a = trim(spec.substr(0, dash)), b = trim(spec.substr(dash + 1));
    if (a.empty()) {   // utolsó n bájt
        uint64_t n = 0;
        if (!detail::parseU64(b, n)) return RangeKind::Full;
        if (n == 0 || size == 0) return RangeKind::Unsatisfiable;
        out.first = n >= size ? 0 : size - n;
        out.last = size - 1;
        return RangeKind::Partial;
    }
    uint64_t first = 0, last = 0;
    if (!detail::parseU64(a, first)) return RangeKind::Full;
    if (b.empty()) last = UINT64_MAX;
    else if (!detail::parseU64(b, last) || last < first) return RangeKind::Full;   // szintaktikailag hibás: figyelmen kívül
    if (first >= size) return RangeKind::Unsatisfiable;
    out.first = first;
    out.last = std::min(last, size - 1);
    return RangeKind::Partial;
}

/** Egy kérés útjának bontása. */
struct Route {
    char kind = 0;          // 'm' hang, 'c' borító, 'e' esemény
    std::string token;
    int id = 0;             // 'm', 'c'
    std::string ext;        // 'm', 'c'
    std::string key;        // 'e'
};
/** 400: tiltott karakter vagy szerkezet (%, .., //, \); 404: ismeretlen út; 0: rendben (a token még nincs ellenőrizve). */
inline int parseRoute(const std::string& path, Route& r) {
    if (path.empty() || path[0] != '/' || path.size() > 256) return 400;
    for (char c : path) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '/' || c == '.' || c == '_' || c == '-')) return 400;   // %, \, szóköz, vezérlő…
    }
    if (path.find("..") != std::string::npos || path.find("//") != std::string::npos) return 400;
    // /k/<token>/<maradék>
    if (path.size() < 4 || path[2] != '/') return 404;
    const char k = path[1];
    if (k != 'm' && k != 'c' && k != 'e') return 404;
    const size_t s2 = path.find('/', 3);
    if (s2 == std::string::npos) return 404;
    const std::string tok = path.substr(3, s2 - 3), rest = path.substr(s2 + 1);
    if (tok.size() != kTokenHex || tok.find_first_not_of("0123456789abcdef") != std::string::npos) return 404;
    if (rest.empty() || rest.find('/') != std::string::npos) return 404;
    r = Route{};
    r.kind = k;
    r.token = tok;
    if (k == 'e') {
        if (rest.size() > 8 || rest.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos) return 404;
        r.key = rest;
        return 0;
    }
    const size_t dot = rest.find('.');
    if (dot == std::string::npos || dot == 0 || dot > 9) return 404;
    const std::string num = rest.substr(0, dot), ext = rest.substr(dot + 1);
    if (num.find_first_not_of("0123456789") != std::string::npos || num[0] == '0') return 404;
    if (ext.empty() || ext.size() > 5 || ext.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") != std::string::npos) return 404;
    r.id = std::stoi(num);
    r.ext = ext;
    return 0;
}

/** Egy beérkezett kérés (szigorú bontás). */
struct Request {
    std::string method, path, version;
    std::map<std::string, std::string> headers;   // kisbetűs kulcs
    std::string get(const char* k) const {
        auto it = headers.find(k);
        return it == headers.end() ? std::string() : it->second;
    }
};
/** A kérésfej bontása (a záró üres sor nélkül); 0: rendben, különben a HTTP-hibakód (400, 431, 505). */
inline int parseRequest(const std::string& head, Request& r) {
    size_t eol = head.find("\r\n");
    const std::string first = head.substr(0, eol);
    const size_t a = first.find(' '), b = first.rfind(' ');
    if (a == std::string::npos || b == a || a == 0) return 400;
    r.method = first.substr(0, a);
    std::string target = first.substr(a + 1, b - a - 1);
    r.version = first.substr(b + 1);
    if (r.version != "HTTP/1.1" && r.version != "HTTP/1.0") return r.version.rfind("HTTP/", 0) == 0 ? 505 : 400;
    for (char c : r.method)
        if (!std::isupper(static_cast<unsigned char>(c))) return 400;
    if (target.empty() || target.find(' ') != std::string::npos) return 400;
    if (target[0] != '/') {   // abszolút alak (http://ip:port/út): csak az út kell
        if (target.rfind("http://", 0) != 0) return 400;
        const size_t s = target.find('/', 7);
        target = s == std::string::npos ? "/" : target.substr(s);
    }
    const size_t q = target.find('?');   // a lekérdezés-részt nem használjuk
    if (q != std::string::npos) target.resize(q);
    r.path = target;
    size_t pos = eol == std::string::npos ? head.size() : eol + 2, lines = 0;
    while (pos < head.size()) {
        size_t e = head.find("\r\n", pos);
        if (e == std::string::npos) e = head.size();
        const std::string line = head.substr(pos, e - pos);
        pos = e + 2;
        if (++lines > kMaxHeaderLines) return 431;
        if (line.empty() || line[0] == ' ' || line[0] == '\t') return 400;   // obs-fold: nem fogadjuk
        const size_t c = line.find(':');
        if (c == std::string::npos || c == 0) return 400;
        std::string k = line.substr(0, c);
        for (char& ch : k) {
            const unsigned char u = static_cast<unsigned char>(ch);
            if (!(std::isalnum(u) || ch == '-' || ch == '_' || ch == '.')) return 400;
            ch = static_cast<char>(std::tolower(u));
        }
        const std::string v = trim(line.substr(c + 1));
        for (char ch : v)
            if (static_cast<unsigned char>(ch) < 0x20 && ch != '\t') return 400;
        if (r.headers.count(k) && (k == "content-length" || k == "range" || k == "transfer-encoding")) return 400;
        r.headers[k] = v;
    }
    return 0;
}

/** A gép magánhálózati címe, amelynek alhálózatában a streamer van; 0: nincs ilyen. */
inline uint32_t localIpToward(uint32_t peer) {
    const auto ifs = privateIfaces();
    const Iface* f = ifaceFor(ifs, peer);
    return f ? f->ip : 0;
}

// ------------------------------------------------------------------ a kiszolgáló

class MediaServer {
public:
    /** Egy közzétett fájl. A path a motor sorából jön; az URL-ben nem szerepel. */
    struct Item {
        std::string path;        // a hangfájl (UTF-8)
        std::string mime;        // üres: a kiterjesztésből
        std::string coverPath;   // borítófájl (opc.)
        std::string coverData;   // vagy a beágyazott borító bájtjai (opc.)
        std::string coverMime;   // image/jpeg | image/png (üres: a kiterjesztésből / a bájtokból)
    };
    struct Config {
        uint32_t bindIp = 0;              // saját magáncím (a streamer felé néző interfész: localIpToward)
        uint32_t peer = 0;                // a kiválasztott streamer címe
        int port = kMediaPort;            // 0: a rendszer választ (csak tesztben)
        size_t maxItems = 4;
        int headerTimeoutMs = 10000;
        int idleMs = 15000;
        int stallMs = 300000;
        std::function<void(const std::string&)> log;   // elutasított kapcsolatok, hibás kérések (token nélkül)
    };
    struct Stats {
        uint64_t rejectedPeer = 0, overLimit = 0, badRequest = 0, notFound = 0, served = 0, bytes = 0, notify = 0, timeouts = 0;
        uint64_t audio = 0;   // ebből a hangfájlra érkezett (GET / HEAD) kérések: a streamer-cél ebből látja, hogy letölt-e
    };
    /** A NOTIFY kezelője: a válasz HTTP-állapota (200, 400, 412 …). key: az /e/<token>/<key> utolsó része. */
    using NotifyFn = std::function<int(const std::string& key, const cp::NotifyRequest& rq, uint32_t peer)>;

    MediaServer() = default;
    ~MediaServer() { stop(); }
    MediaServer(const MediaServer&) = delete;
    MediaServer& operator=(const MediaServer&) = delete;

    /** Indítás új tokennel. err: "config" (hiányzó / nem magánhálózati cím), "socket", "port" (foglalt). */
    bool start(const Config& c, std::string& err) {
        stop();
        if (!isPrivateV4(c.bindIp) || !isPrivateV4(c.peer) || c.port < 0 || c.port > 65535 || c.maxItems == 0) {
            err = "config";
            return false;
        }
        if (!net::startup()) { err = "socket"; return false; }
        cfg_ = c;
        peer_ = c.peer;
        token_ = newToken();
        for (auto* a : { &rejected_, &overLimit_, &bad_, &notFound_, &served_, &bytes_, &notifies_, &timeouts_, &audio_ }) *a = 0;
        logged_ = 0;
        listener_ = openListener(c.bindIp, c.port, port_);
        if (listener_ == net::kInvalidSocket) { err = "port"; net::cleanup(); return false; }
        {
            std::lock_guard<std::mutex> lk(itemsM_);
            items_.clear();
        }
        running_ = true;
        acceptTh_ = std::thread([this] { acceptLoop(); });
        return true;
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (acceptTh_.joinable()) acceptTh_.join();
        {
            std::lock_guard<std::mutex> lk(connM_);
            for (auto s : open_) ::shutdown(s, 2);
        }
        for (;;) {
            std::list<std::thread> ths;
            {
                std::lock_guard<std::mutex> lk(connM_);
                ths.swap(threads_);
                done_.clear();
            }
            if (ths.empty()) break;
            for (auto& t : ths)
                if (t.joinable()) t.join();
        }
        net::closeSocket(listener_);
        listener_ = net::kInvalidSocket;
        {
            std::lock_guard<std::mutex> lk(itemsM_);
            items_.clear();
        }
        token_.clear();
        net::cleanup();
    }

    bool running() const { return running_.load(); }
    int port() const { return port_; }
    uint32_t bindIp() const { return cfg_.bindIp; }
    /** A streamer új címe (pl. DHCP után); a régi címről nyitott kapcsolat a következő kérésnél bomlik. */
    void setPeer(uint32_t ip) { peer_ = isPrivateV4(ip) ? ip : 0; }
    uint32_t peer() const { return peer_.load(); }
    /** A NOTIFY kezelője; start() előtt állítandó (a kezelőnek a stop()-ig élnie kell). */
    void setNotifyHandler(NotifyFn f) { notify_ = std::move(f); }

    /** Közzététel; a sorszám (>0), vagy 0 hibánál (err: "file", "size", "ext", "mime", "cover", "stopped"). */
    int publish(const Item& it, std::string* err = nullptr) {
        auto fail = [&](const char* e) { if (err) *err = e; return 0; };
        if (!running_.load()) return fail("stopped");
        Entry e;
        e.path = it.path;
        std::error_code ec;
        const auto p = u8Path(it.path);
        if (!std::filesystem::is_regular_file(p, ec)) return fail("file");
        const uint64_t size = std::filesystem::file_size(p, ec);
        if (ec || size > kMaxFileBytes) return fail("size");
        e.ext = extOf(it.path);
        if (e.ext.empty()) return fail("ext");
        e.mime = it.mime.empty() ? mimeForExt(e.ext) : it.mime;
        if (!safeMime(e.mime)) return fail("mime");
        if (!it.coverData.empty() || !it.coverPath.empty()) {
            if (!it.coverData.empty()) {
                if (it.coverData.size() > kMaxCoverBytes) return fail("cover");
                e.coverData = std::make_shared<const std::string>(it.coverData);
            } else {
                const auto cpath = u8Path(it.coverPath);
                if (!std::filesystem::is_regular_file(cpath, ec) || std::filesystem::file_size(cpath, ec) > kMaxCoverBytes || ec)
                    return fail("cover");
                e.coverPath = it.coverPath;
            }
            std::string cm = it.coverMime;
            if (cm.empty() && !e.coverPath.empty()) cm = mimeForExt(extOf(e.coverPath));
            if (cm.empty() && e.coverData) {
                const std::string& d = *e.coverData;
                cm = d.size() >= 8 && d.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0 ? "image/png" : "image/jpeg";
            }
            if (cm == "image/jpeg") e.coverExt = "jpg";
            else if (cm == "image/png") e.coverExt = "png";
            else return fail("cover");
            e.coverMime = cm;
        }
        std::lock_guard<std::mutex> lk(itemsM_);
        e.id = ++nextId_;
        items_[e.id] = std::move(e);
        while (items_.size() > cfg_.maxItems) items_.erase(items_.begin());   // a legrégebbi kiesik
        return nextId_;
    }
    void unpublish(int id) { std::lock_guard<std::mutex> lk(itemsM_); items_.erase(id); }
    void clear() { std::lock_guard<std::mutex> lk(itemsM_); items_.clear(); }
    size_t published() const { std::lock_guard<std::mutex> lk(itemsM_); return items_.size(); }

    /** A streamernek átadandó címek ("" ha nincs ilyen). */
    std::string mediaUrl(int id) const {
        std::lock_guard<std::mutex> lk(itemsM_);
        auto it = items_.find(id);
        return it == items_.end() ? std::string() : base() + "/m/" + token_ + "/" + std::to_string(id) + "." + it->second.ext;
    }
    std::string coverUrl(int id) const {
        std::lock_guard<std::mutex> lk(itemsM_);
        auto it = items_.find(id);
        if (it == items_.end() || it->second.coverExt.empty()) return {};
        return base() + "/c/" + token_ + "/" + std::to_string(id) + "." + it->second.coverExt;
    }
    std::string mimeOf(int id) const {
        std::lock_guard<std::mutex> lk(itemsM_);
        auto it = items_.find(id);
        return it == items_.end() ? std::string() : it->second.mime;
    }
    /** A GENA-visszahívás címe (key: [a-z]{1,8}, pl. "avt", "rcs"). */
    std::string eventUrl(const std::string& key) const { return running_.load() ? base() + "/e/" + token_ + "/" + key : std::string(); }

    Stats stats() const {
        Stats s;
        s.rejectedPeer = rejected_.load();
        s.overLimit = overLimit_.load();
        s.badRequest = bad_.load();
        s.notFound = notFound_.load();
        s.served = served_.load();
        s.bytes = bytes_.load();
        s.notify = notifies_.load();
        s.timeouts = timeouts_.load();
        s.audio = audio_.load();
        return s;
    }
    int openConnections() const { std::lock_guard<std::mutex> lk(connM_); return static_cast<int>(open_.size()); }

private:
    struct Entry {
        int id = 0;
        std::string path, ext, mime;
        std::string coverPath, coverExt, coverMime;
        std::shared_ptr<const std::string> coverData;
    };
    /** Amit egy válasz kiszolgál: fájl (path) vagy memória (data). */
    struct Source {
        std::string path;
        std::shared_ptr<const std::string> data;
        std::string mime;
        bool audio = true;
    };

    static std::filesystem::path u8Path(const std::string& s) {
#if defined(__cpp_char8_t)
        return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
#else
        return std::filesystem::u8path(s);
#endif
    }

    std::string base() const { return "http://" + v4Text(cfg_.bindIp) + ":" + std::to_string(port_); }

    static net::socket_t openListener(uint32_t ip, int port, int& bound) {
        net::socket_t s = net::openSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == net::kInvalidSocket) return s;
#ifndef _WIN32
        int opt = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));   // TIME_WAIT után azonnal újra (nem közös használat)
#else
        BOOL excl = TRUE;
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&excl), sizeof(excl));
#endif
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(ip);   // csak a streamer felé néző saját címen
        a.sin_port = htons(static_cast<uint16_t>(port));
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
        bound = ntohs(a.sin_port);
        return s;
    }

    void logLine(const std::string& msg) {
        // legfeljebb 32 sor munkamenetenként (a számlálók tovább nőnek)
        if (cfg_.log && logged_.fetch_add(1) < 32) cfg_.log("[streamer-média] " + msg);
    }

    void acceptLoop() {
        while (running_.load()) {
            if (!waitReadable(listener_, 200)) {
                reap();
                continue;
            }
            sockaddr_in peer{};
#ifdef _WIN32
            int pl = sizeof(peer);
#else
            socklen_t pl = sizeof(peer);
#endif
            net::socket_t c = net::acceptSocket(listener_, reinterpret_cast<sockaddr*>(&peer), &pl);
            if (c == net::kInvalidSocket) continue;
            sockaddr_in local{};
#ifdef _WIN32
            int ll = sizeof(local);
#else
            socklen_t ll = sizeof(local);
#endif
            getsockname(c, reinterpret_cast<sockaddr*>(&local), &ll);
            const uint32_t lip = ntohl(local.sin_addr.s_addr), pip = ntohl(peer.sin_addr.s_addr);
            const uint32_t want = peer_.load();
            if (want == 0 || pip != want || lip != cfg_.bindIp) {
                // számolás és naplózás a bontás ELŐTT: aki a bontást látja, annak már látszania kell
                ++rejected_;
                logLine("elutasított kapcsolat: " + v4Text(pip) + " (nem a kiválasztott streamer)");
                net::closeSocket(c);   // idegen cím: azonnali bontás, válasz nélkül
                continue;
            }
            std::lock_guard<std::mutex> lk(connM_);
            if (static_cast<int>(open_.size()) >= kMaxConnections) {
                ++overLimit_;
                net::closeSocket(c);
                continue;
            }
            // nem blokkoló: a send() soha nem áll meg egy darab közepén (így a stallMs és a leállítás mindig hat)
            net::setNonBlocking(c, true);
            open_.insert(c);
            auto done = std::make_shared<std::atomic<bool>>(false);
            done_.push_back(done);
            threads_.emplace_back([this, c, pip, done] {
                serve(c, pip);
                lingerClose(c);
                {
                    std::lock_guard<std::mutex> lk2(connM_);
                    open_.erase(c);
                }
                net::closeSocket(c);
                *done = true;
            });
        }
    }

    /**
     * Rendezett zárás: előbb csak a küldési irányt zárjuk, és a még beérkező bájtokat (legfeljebb 256 KiB, 300 ms)
     * eldobjuk. Különben a ki nem olvasott kérésadat miatt a rendszer RST-t küldhet, és a kliens az előtte elküldött
     * hibaválaszt (400, 431…) sem kapná meg.
     */
    static void lingerClose(net::socket_t c) {
        ::shutdown(c, 1);   // SHUT_WR / SD_SEND
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
        size_t total = 0;
        char tmp[4096];
        while (total < 256 * 1024 && std::chrono::steady_clock::now() < end) {
            if (!waitReadable(c, 50)) continue;
            const long long n = recvNb(c, tmp, sizeof(tmp));
            if (n == kAgain) continue;
            if (n <= 0) break;
            total += static_cast<size_t>(n);
        }
    }

    static constexpr long long kAgain = -2;
    /** recv a nem blokkoló socketen: >0 adat, 0 a partner zárt, -1 hiba, kAgain: most nincs adat. */
    static long long recvNb(net::socket_t c, char* buf, size_t len) {
        const long long n = net::recvSome(c, buf, len);
        if (n < 0 && net::wouldBlock()) return kAgain;
        return n;
    }

    void reap() {
        std::lock_guard<std::mutex> lk(connM_);
        auto t = threads_.begin();
        auto d = done_.begin();
        while (t != threads_.end()) {
            if (**d) {
                if (t->joinable()) t->join();
                t = threads_.erase(t);
                d = done_.erase(d);
            } else {
                ++t;
                ++d;
            }
        }
    }

    static bool waitWritable(net::socket_t s, int ms) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        timeval tv{ ms / 1000, (ms % 1000) * 1000 };
#ifdef _WIN32
        return ::select(0, nullptr, &w, nullptr, &tv) > 0;
#else
        return ::select(s + 1, nullptr, &w, nullptr, &tv) > 0;
#endif
    }

    /** Küldés; ha a partner stallMs-ig egy bájtot sem vesz át, vagy a kiszolgáló leáll: false. */
    bool sendAll(net::socket_t c, const char* p, size_t n) {
        size_t off = 0;
        int stalled = 0;
        while (off < n) {
            if (!running_.load()) return false;
            if (!waitWritable(c, 250)) {
                if ((stalled += 250) >= cfg_.stallMs) { ++timeouts_; return false; }
                continue;
            }
            const long long k = net::sendSome(c, p + off, std::min(n - off, kChunk));
            if (k <= 0) {
                if (net::wouldBlock()) continue;
                return false;
            }
            off += static_cast<size_t>(k);
            stalled = 0;
        }
        return true;
    }
    bool sendStr(net::socket_t c, const std::string& s) { return sendAll(c, s.data(), s.size()); }

    static const char* reason(int code) {
        switch (code) {
        case 200: return "OK";
        case 206: return "Partial Content";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 411: return "Length Required";
        case 412: return "Precondition Failed";
        case 413: return "Payload Too Large";
        case 416: return "Range Not Satisfiable";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 505: return "HTTP Version Not Supported";
        default: return "Error";
        }
    }
    static std::string head(int code, uint64_t len, const std::string& extra, bool keep) {
        return "HTTP/1.1 " + std::to_string(code) + " " + reason(code) + "\r\nDate: " + ssdp::httpDate() + "\r\nServer: " +
               ssdp::serverHeader() + "\r\nContent-Length: " + std::to_string(len) + "\r\n" + extra +
               (keep ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n");
    }
    /** Törzs nélküli hibaválasz. */
    bool sendError(net::socket_t c, int code, bool keep, const std::string& extra = "") {
        if (code == 400 || code == 405 || code == 411 || code == 413 || code == 431 || code == 505) ++bad_;
        else if (code == 404) ++notFound_;
        return sendStr(c, head(code, 0, extra, keep));
    }

    /** Egy kérésfej beolvasása a buf-ba; 0: megjött (he: a vége), -1: bontás, különben a hibakód (431). */
    int readHead(net::socket_t c, std::string& buf, size_t& he, bool firstRequest) {
        auto start = std::chrono::steady_clock::now();
        bool gotByte = !buf.empty();
        const int waitFirst = firstRequest ? cfg_.headerTimeoutMs : cfg_.idleMs;
        while ((he = buf.find("\r\n\r\n")) == std::string::npos) {
            if (buf.size() > kMaxHeadBytes) return 431;
            if (!running_.load()) return -1;
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            if (ms >= (gotByte ? cfg_.headerTimeoutMs : waitFirst)) {
                if (gotByte) ++timeouts_;
                return -1;
            }
            if (!waitReadable(c, 100)) continue;
            char tmp[4096];
            const long long n = recvNb(c, tmp, sizeof(tmp));
            if (n == kAgain) continue;
            if (n <= 0) return -1;
            if (!gotByte) {
                gotByte = true;
                start = std::chrono::steady_clock::now();   // innen számít a fejléc ideje
            }
            buf.append(tmp, static_cast<size_t>(n));
        }
        return he + 4 > kMaxHeadBytes ? 431 : 0;
    }

    /** A törzs (len bájt) beolvasása; false: bontás vagy időtúllépés. */
    bool readBody(net::socket_t c, std::string& buf, size_t len) {
        const auto start = std::chrono::steady_clock::now();
        while (buf.size() < len) {
            if (!running_.load()) return false;
            if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(cfg_.headerTimeoutMs)) { ++timeouts_; return false; }
            if (!waitReadable(c, 100)) continue;
            char tmp[4096];
            const long long n = recvNb(c, tmp, sizeof(tmp));
            if (n == kAgain) continue;
            if (n <= 0) return false;
            buf.append(tmp, static_cast<size_t>(n));
        }
        return true;
    }

    void serve(net::socket_t c, uint32_t pip) {
        std::string buf;
        for (int served = 0; served < kMaxRequestsPerConnection && running_.load(); ++served) {
            size_t he = 0;
            const int hr = readHead(c, buf, he, served == 0);
            if (hr < 0) return;
            if (hr > 0) { sendError(c, hr, false); logLine("hibás kérés (" + std::to_string(hr) + ")"); return; }
            if (peer_.load() != pip) return;   // a streamer címe közben megváltozott
            Request rq;
            const int pr = parseRequest(buf.substr(0, he), rq);
            buf.erase(0, he + 4);
            if (pr) { sendError(c, pr, false); logLine("hibás kérés (" + std::to_string(pr) + ")"); return; }
            std::string conn = rq.get("connection");
            for (char& ch : conn) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            bool keep = rq.version == "HTTP/1.1" ? conn.find("close") == std::string::npos : conn.find("keep-alive") != std::string::npos;
            // a törzs: csak a NOTIFY-nak lehet
            const std::string cl = rq.get("content-length");
            uint64_t len = 0;
            if (!cl.empty() && !detail::parseU64(cl, len)) { sendError(c, 400, false); return; }
            if (!rq.get("transfer-encoding").empty()) { sendError(c, rq.method == "NOTIFY" ? 411 : 400, false); return; }
            Route rt;
            const int rr = parseRoute(rq.path, rt);
            if (rr == 400) { sendError(c, 400, false); logLine("tiltott út elutasítva"); return; }
            const bool routeOk = rr == 0 && tokenEquals(rt.token, token_);   // rossz token: mintha az út nem létezne
            if (rq.method == "NOTIFY") {
                if (!routeOk || rt.kind != 'e') { sendError(c, 404, false); return; }   // a törzset nem olvassuk: bontás
                if (cl.empty()) { sendError(c, 411, false); return; }
                if (len > kMaxNotifyBody) { sendError(c, 413, false); return; }
                if (!readBody(c, buf, static_cast<size_t>(len))) return;
                cp::NotifyRequest nr;
                nr.method = rq.method;
                nr.headers = rq.headers;
                nr.body = buf.substr(0, static_cast<size_t>(len));
                buf.erase(0, static_cast<size_t>(len));
                ++notifies_;
                const int code = notify_ ? notify_(rt.key, nr, pip) : 412;
                if (!sendStr(c, head(code >= 200 && code < 600 ? code : 500, 0, "", keep))) return;
                if (!keep) return;
                continue;
            }
            if (routeOk && rt.kind == 'e') { sendError(c, 405, false, "Allow: NOTIFY\r\n"); return; }
            if (len > 0) { sendError(c, 400, false); return; }   // GET/HEAD törzzsel: nem fogadjuk
            const bool isHead = rq.method == "HEAD";
            if (rq.method != "GET" && !isHead) { sendError(c, 405, false, "Allow: GET, HEAD\r\n"); return; }
            if (!routeOk) {
                if (!sendError(c, 404, keep) || !keep) return;
                continue;
            }
            Source src;
            if (!lookup(rt, src)) {
                if (!sendError(c, 404, keep) || !keep) return;
                continue;
            }
            if (!serveSource(c, rq, src, isHead, keep) || !keep) return;
        }
    }

    bool lookup(const Route& rt, Source& src) const {
        std::lock_guard<std::mutex> lk(itemsM_);
        auto it = items_.find(rt.id);
        if (it == items_.end()) return false;
        const Entry& e = it->second;
        if (rt.kind == 'm') {
            if (rt.ext != e.ext) return false;
            src.path = e.path;
            src.mime = e.mime;
            src.audio = true;
            return true;
        }
        if (e.coverExt.empty() || rt.ext != e.coverExt) return false;
        src.path = e.coverPath;
        src.data = e.coverData;
        src.mime = e.coverMime;
        src.audio = false;
        return true;
    }

    /** A válasz a fájlból vagy a memóriából; false: a kapcsolatot bontani kell. */
    bool serveSource(net::socket_t c, const Request& rq, const Source& src, bool isHead, bool keep) {
        std::ifstream f;
        uint64_t size = 0;
        if (src.data) {
            size = src.data->size();
        } else {
            std::error_code ec;
            const auto p = u8Path(src.path);
            if (!std::filesystem::is_regular_file(p, ec)) return sendError(c, 404, keep);   // közben eltűnt
            size = std::filesystem::file_size(p, ec);
            if (ec || size > kMaxFileBytes) return sendError(c, 404, keep);
            if (!isHead) {
                f.open(p, std::ios::binary);
                if (!f) return sendError(c, 404, keep);
            }
        }
        ByteRange br;
        RangeKind rk = rq.get("if-range").empty() ? parseRange(rq.get("range"), size, br) : RangeKind::Full;
        const std::string dlna = std::string("transferMode.dlna.org: ") + (src.audio ? "Streaming" : "Interactive") +
                                 "\r\ncontentFeatures.dlna.org: " + (src.audio ? kDlnaAudioFeatures : kDlnaImageFeatures) + "\r\n";
        const std::string common = "Content-Type: " + src.mime + "\r\nAccept-Ranges: bytes\r\n" + dlna;
        if (rk == RangeKind::Unsatisfiable)
            return sendError(c, 416, keep, "Content-Range: bytes */" + std::to_string(size) + "\r\n" + common);
        uint64_t first = 0, last = size ? size - 1 : 0, len = size;
        std::string h;
        if (rk == RangeKind::Partial) {
            first = br.first;
            last = br.last;
            len = last - first + 1;
            h = head(206, len, common + "Content-Range: bytes " + std::to_string(first) + "-" + std::to_string(last) + "/" +
                                   std::to_string(size) + "\r\n", keep);
        } else {
            h = head(200, len, common, keep);
        }
        ++served_;   // a válasz ELŐTT, hogy aki a fejlécet megkapta, a számlálóban már lássa
        if (src.audio) ++audio_;
        if (!sendStr(c, h)) return false;
        if (isHead || len == 0) return true;
        if (src.data) {
            if (!sendAll(c, src.data->data() + first, static_cast<size_t>(len))) return false;
            bytes_ += len;
            return true;
        }
        f.seekg(static_cast<std::streamoff>(first));
        std::vector<char> chunk(kChunk);
        uint64_t left = len;
        while (left > 0) {
            const size_t want = static_cast<size_t>(std::min<uint64_t>(left, kChunk));
            f.read(chunk.data(), static_cast<std::streamsize>(want));
            const size_t got = static_cast<size_t>(f.gcount());
            if (got == 0) return false;   // a fájl közben rövidebb lett: a Content-Length nem tartható, bontás
            if (!sendAll(c, chunk.data(), got)) return false;
            bytes_ += got;
            left -= got;
        }
        return true;
    }

    Config cfg_;
    std::atomic<uint32_t> peer_{ 0 };
    std::string token_;
    NotifyFn notify_;
    std::atomic<bool> running_{ false };
    net::socket_t listener_ = net::kInvalidSocket;
    int port_ = 0;
    std::thread acceptTh_;
    mutable std::mutex connM_;
    std::set<net::socket_t> open_;
    std::list<std::thread> threads_;
    std::list<std::shared_ptr<std::atomic<bool>>> done_;
    mutable std::mutex itemsM_;
    std::map<int, Entry> items_;
    int nextId_ = 0;
    std::atomic<uint64_t> rejected_{ 0 }, overLimit_{ 0 }, bad_{ 0 }, notFound_{ 0 }, served_{ 0 }, bytes_{ 0 }, notifies_{ 0 },
        timeouts_{ 0 }, audio_{ 0 };
    std::atomic<int> logged_{ 0 };
};

} // namespace ee_analyzer::upnp::ms
