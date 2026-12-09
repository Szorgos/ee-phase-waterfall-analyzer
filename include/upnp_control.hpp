#pragma once
/**
 * @file upnp_control.hpp
 * @brief Streamer-lejátszás (2. fázis), 1. lépés: a UPnP-vezérlőpont magja, felület és médiakiszolgáló nélkül.
 *
 * Tartalom:
 *  - a renderer leírásából a három szolgáltatás (AVTransport, RenderingControl, ConnectionManager) címei
 *    (SCPDURL, controlURL, eventSubURL, a régi URLBase-szel), a címszabállyal (lent);
 *  - SOAP-kliens (a kérés összerakása, a válasz és a UPnPError bontása) és a műveletek: SetAVTransportURI,
 *    SetNextAVTransportURI, Play, Pause, Stop, Seek, GetTransportInfo, GetPositionInfo, GetMediaInfo, Get/SetVolume,
 *    Get/SetMute, GetProtocolInfo;
 *  - az SCPD műveletlistája (van-e Seek, SetNextAVTransportURI, SetVolume…), a Sink protocolInfo bontása és a
 *    formátumdöntés; a Sink-listából formátumonként a legnagyobb ráta, bitmélység és csatornaszám (a streamer által
 *    kimondott MIME- vagy rate=/bits= paraméterből, illetve a DLNA-profil szabványos határából; ami nincs benne, az
 *    ismeretlen), és ennek JSON-alakja a protokollhoz (sinkCapsJson);
 *  - a GENA-esemény (propertyset, LastChange) olvasása és a DIDL-Lite írása;
 *  - GENA-feliratkozó: feliratkozás, megújítás a TIMEOUT felénél, újra-feliratkozás 412 után, leiratkozás, a
 *    NOTIFY-kérés ellenőrzése (forráscím, SID, NT, NTS, SEQ, méret) és bontása.
 *
 * Források (csak a szabványok; ugyanazok, amelyekből a saját renderer készült):
 *  - UPnP Device Architecture 1.1 (2008): 2.3 (URLBase, SCPDURL, controlURL, eventSubURL; a relatív cím a leírás
 *    címéhez képest), 2.5 (SCPD: actionList), 3.2.1 (POST, SOAPACTION, CONTENT-TYPE: text/xml; charset="utf-8"),
 *    3.2.2 (a válasz: <u:{művelet}Response>; a hiba: HTTP 500, s:Fault / detail / UPnPError / errorCode),
 *    4.1.2 (SUBSCRIBE: CALLBACK, NT: upnp:event, TIMEOUT: Second-N; megújítás SID-del; UNSUBSCRIBE), 4.2.1 (NOTIFY:
 *    NT: upnp:event, NTS: upnp:propchange, SID, SEQ; 400 hiányzó fejlécnél, 412 rossz SID / NT / NTS esetén);
 *  - AVTransport:1, RenderingControl:1, ConnectionManager:1 Service Template 1.01 (a műveletek argumentumai, a
 *    LastChange alakja, a Seek REL_TIME célja H+:MM:SS);
 *  - ContentDirectory:1 Service Template 1.01, DIDL-Lite (dc:title, dc:creator, upnp:artist, upnp:album,
 *    upnp:albumArtURI, upnp:class, res@protocolInfo, res@duration, res@size).
 *
 * Címszabály (a terv 5. pontja, SSRF ellen): a leírásból kapott minden cím (URLBase, SCPDURL, controlURL, eventSubURL)
 * a feloldás után csak http://, IPv4-literál, RFC 1918 magáncím, és ugyanaz az IP, ahonnan a leírás jött (a port
 * eltérhet). Más hostra, loopbackra, névre vagy https-re mutató címet nem hívunk meg. Átirányítást nem követünk.
 * A kérések és a válaszok mérete korlátos (a SOAP-törzs és az SCPD 64 KiB), a kérés teljes ideje legfeljebb 3 s.
 *
 * Szálak: minden művelet blokkoló hálózati hívás a hívó saját háttérszálán; hálózati hívás alatt egyik osztály sem
 * tart zárat. Valós idejű szálról, illetve a lejátszó vagy a sor zárja alatt nem hívható.
 *
 * A NOTIFY-t fogadó HTTP-végpont a médiakiszolgálón van (upnp_media_server.hpp, /e/<token>/<kulcs>); ez a fájl csak a
 * kérés ellenőrzését és bontását adja (EventSubscriber::onNotify).
 *
 * Ha a streamer nem mondja meg a legnagyobb rátát: 96 kHz az alap, streamerenként átállítható. Rátapróba nincs (a
 * tulajdonos döntése, 2026-12-09; a terv 13/6. pontja).
 *
 * A cél-állapotgép (kiválasztás, a sor, események + lekérdezés, hibák, újracsatlakozás) és a motorba kötés:
 * streamer_bridge.hpp.
 */
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "radio_net.hpp"
#include "ssdp_search.hpp"
#include "upnp_soap.hpp"
#include "upnp_ssdp.hpp"

namespace ee_analyzer::upnp::cp {

using Args = std::vector<std::pair<std::string, std::string>>;
using Clock = std::chrono::steady_clock;

constexpr int kRequestTimeoutMs = 3000;          // egy SOAP- / GENA- / leíráskérés teljes ideje
constexpr size_t kMaxScpdBytes = 64 * 1024;      // az SCPD legnagyobb mérete
constexpr size_t kMaxActions = 128;              // ennyi műveletnevet olvasunk ki egy SCPD-ből
constexpr size_t kMaxSinkEntries = 256;          // ennyi protocolInfo-bejegyzést olvasunk ki
constexpr size_t kMaxOutArgs = 32;               // egy SOAP-válasz kimenő argumentumainak legnagyobb száma
constexpr size_t kMaxNotifyBody = 64 * 1024;     // a NOTIFY-törzs legnagyobb mérete
constexpr size_t kMaxEventVars = 64;             // ennyi változót olvasunk ki egy eseményből
constexpr size_t kMaxSidBytes = 128;             // a SID legnagyobb hossza

/** A szolgáltatások sorszáma (RendererInfo::svc indexe). */
enum Svc : int { kAvt = 0, kRcs = 1, kCm = 2 };

/** Egy művelet eredménye. */
struct Result {
    /** "" siker; "upnp": a renderer UPnPError-t adott (upnp); "unsupported": nincs ilyen szolgáltatás vagy a renderer
     *  SCPD-je szerint ilyen művelet; "value": hibás érték a válaszban; a többi a hálózat ("timeout", "connect",
     *  "send", "cancel", "size", "redirect") vagy a bontás ("xml", "envelope", "fault", "response", "status", "args")
     *  kódja. A GENA-kérés "status" hibájánál az upnp mező a HTTP-állapot. */
    std::string err;
    int upnp = 0;
    bool ok() const { return err.empty(); }
};

// ------------------------------------------------------------------ nevek és szöveg

/** XML-elemnév (művelet, argumentum): betűvel vagy _-sal kezdődik, utána betű, szám, _ - . (legfeljebb 64 bájt). */
inline bool isXmlName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    const unsigned char f = static_cast<unsigned char>(s[0]);
    if (!(std::isalpha(f) || f == '_')) return false;
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}

/** Szolgáltatástípus (urn:…:service:AVTransport:1): a SOAPACTION fejlécbe kerül, ezért csak betű, szám és : . - _ */
inline bool isServiceType(const std::string& s) {
    if (s.empty() || s.size() > 256) return false;
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == ':' || c == '.' || c == '-' || c == '_')) return false;
    }
    return true;
}

/** Az XML 1.0-ban nem megengedett vezérlőkarakterek (a tab, LF, CR kivételével) nélkül, utána escape. */
inline std::string xmlText(const std::string& s) {
    std::string t;
    t.reserve(s.size());
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 && c != '\t' && c != '\n' && c != '\r') continue;
        if (u == 0x7F) continue;
        t += c;
    }
    return xmlEscape(t);
}

// ------------------------------------------------------------------ címszabály

/**
 * A leírásban kapott cím (URLBase, SCPDURL, controlURL, eventSubURL) feloldása a leírás címéhez (base) képest, és a
 * címszabály: csak http://, IPv4-literál, magáncím, és az IP egyezik a leírás forrásával (deviceIp). "" rendben
 * (out: a feloldott cím), különben: "empty", "url", "scheme", "host", "private", "mismatch".
 */
inline std::string resolveServiceUrl(const radio::RadioUrl& base, const std::string& ref, uint32_t deviceIp,
                                     radio::RadioUrl& out) {
    const std::string r = trim(ref);
    if (r.empty()) return "empty";
    radio::RadioUrl u;
    std::string e;
    if (!radio::resolveLocation(base, r, u, &e)) return e == "scheme" ? "scheme" : "url";
    return streamer::checkLocation(u.str(), deviceIp, out);
}

/** Egy szolgáltatás feloldott címei. */
struct ServiceUrls {
    std::string type;                 // a leírásban szereplő típus (pl. …:AVTransport:1): a SOAPACTION-be ez kerül
    radio::RadioUrl control, event, scpd;
    bool present = false;             // van ilyen szolgáltatás, és a controlURL megfelel a címszabálynak
    bool hasEvent = false, hasScpd = false;
};

/** A vezérelt renderer: az IP (a leírás forrása), az UDN, a név és a három szolgáltatás. */
struct RendererInfo {
    uint32_t ip = 0;
    std::string udn, friendlyName;
    ServiceUrls svc[3];                    // kAvt, kRcs, kCm
    std::vector<std::string> warnings;     // pl. "rcs:mismatch", "avt-event:private": az a cím nem használható
};

/**
 * A leírásból a MediaRenderer eszköz (gyökér vagy beágyazott; az első, amelynek van AVTransport-ja) szolgáltatásai.
 * descUrl: ahonnan a leírás jött (a relatív címek alapja, ha nincs URLBase); ip: a leírás forrása. "" rendben,
 * különben: "notrenderer" (nincs MediaRenderer AVTransport-tal), "urlbase:<kód>", "avt:<kód>" (az AVTransport
 * controlURL-je nem felel meg), "avt:type". A RenderingControl és a ConnectionManager hibája nem végzetes: a
 * szolgáltatás kimarad (warnings).
 */
inline std::string rendererFromDescription(const streamer::DeviceDescription& d, const radio::RadioUrl& descUrl, uint32_t ip,
                                           RendererInfo& out) {
    static const char* kPrefix[3] = { "urn:schemas-upnp-org:service:AVTransport:", "urn:schemas-upnp-org:service:RenderingControl:",
                                      "urn:schemas-upnp-org:service:ConnectionManager:" };
    static const char* kKey[3] = { "avt", "rcs", "cm" };
    // a MediaRenderer eszköz kiválasztása (deviceType + UDN pár), amelynek van AVTransport-ja
    const std::string rendPrefix = "urn:schemas-upnp-org:device:MediaRenderer:";
    std::string devType, devUdn;
    bool found = false;
    for (const auto& s : d.services) {
        if (s.deviceType.rfind(rendPrefix, 0) != 0) continue;
        if (s.serviceType.rfind(kPrefix[kAvt], 0) != 0) continue;
        devType = s.deviceType;
        devUdn = s.udn;
        found = true;
        break;
    }
    if (!found) return "notrenderer";
    radio::RadioUrl base = descUrl;
    if (!d.urlBase.empty()) {
        radio::RadioUrl b;
        const std::string e = resolveServiceUrl(descUrl, d.urlBase, ip, b);
        if (!e.empty()) return "urlbase:" + e;
        base = b;
    }
    RendererInfo r;
    r.ip = ip;
    r.udn = devUdn;
    r.friendlyName = d.friendlyName;
    for (const auto& s : d.services) {
        if (s.deviceType != devType || s.udn != devUdn) continue;
        for (int k = 0; k < 3; ++k) {
            if (s.serviceType.rfind(kPrefix[k], 0) != 0 || r.svc[k].present) continue;
            if (!isServiceType(s.serviceType)) {
                if (k == kAvt) return "avt:type";
                r.warnings.push_back(std::string(kKey[k]) + ":type");
                continue;
            }
            ServiceUrls u;
            u.type = s.serviceType;
            const std::string ec = resolveServiceUrl(base, s.controlUrl, ip, u.control);
            if (!ec.empty()) {
                if (k == kAvt) return "avt:" + ec;
                r.warnings.push_back(std::string(kKey[k]) + ":" + ec);
                continue;
            }
            u.present = true;
            const std::string ee = resolveServiceUrl(base, s.eventSubUrl, ip, u.event);
            u.hasEvent = ee.empty();
            if (!ee.empty() && ee != "empty") r.warnings.push_back(std::string(kKey[k]) + "-event:" + ee);
            const std::string es = resolveServiceUrl(base, s.scpdUrl, ip, u.scpd);
            u.hasScpd = es.empty();
            if (!es.empty() && es != "empty") r.warnings.push_back(std::string(kKey[k]) + "-scpd:" + es);
            r.svc[k] = u;
        }
    }
    if (!r.svc[kAvt].present) return "notrenderer";
    out = std::move(r);
    return "";
}

// ------------------------------------------------------------------ SOAP (UDA 1.1, 3.2)

/** A kérés borítéka (UDA 1.1, 3.2.1). A nevek ellenőrzése (isXmlName, isServiceType) a hívóé; az értékek escape-elve. */
inline std::string soapEnvelope(const std::string& serviceType, const std::string& action, const Args& args) {
    std::string s = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
                    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" +
                    action + " xmlns:u=\"" + xmlEscape(serviceType) + "\">";
    for (const auto& a : args) s += "<" + a.first + ">" + xmlText(a.second) + "</" + a.first + ">";
    s += "</u:" + action + "></s:Body></s:Envelope>\r\n";
    return s;
}

/** A SOAP-válasz bontva. */
struct SoapReply {
    int upnpError = 0;              // 0: sikeres válasz; különben a UPnPError errorCode-ja
    std::string errorDescription;   // a hiba leírása (tisztítva, legfeljebb 256 bájt)
    Args out;                       // a kimenő argumentumok a válasz sorrendjében
    std::string get(const char* n) const {
        for (const auto& a : out)
            if (a.first == n) return a.second;
        return {};
    }
    bool has(const char* n) const {
        for (const auto& a : out)
            if (a.first == n) return true;
        return false;
    }
};

/**
 * A válasz bontása (UDA 1.1, 3.2.2). httpStatus: a HTTP-állapot. "" rendben (out.upnpError != 0: UPnPError), különben
 * "size" (64 KiB fölött, túl nagy argumentum), "xml" (nem jól formált, DOCTYPE, túl mély), "envelope", "fault" (Fault
 * errorCode nélkül), "response" (nem a művelet válasza), "args" (túl sok argumentum), "status" (nem 200 és nem hiba).
 */
inline std::string parseSoapReply(int httpStatus, const std::string& body, const std::string& action, SoapReply& out) {
    if (body.size() > kMaxSoapBody) return "size";
    XmlNode root;
    if (!parseXml(body, root)) return "xml";
    if (root.name != "Envelope") return "envelope";
    const XmlNode* b = root.child("Body");
    if (!b || b->children.empty()) return "envelope";
    const XmlNode& first = b->children.front();
    SoapReply r;
    if (first.name == "Fault") {
        const XmlNode* ue = first.find("UPnPError");
        const std::string code = ue ? trim(ue->childText("errorCode")) : std::string();
        if (code.empty() || code.size() > 6 || code.find_first_not_of("0123456789") != std::string::npos) return "fault";
        r.upnpError = std::stoi(code);
        if (r.upnpError <= 0) return "fault";
        r.errorDescription = radio::cleanText(trim(ue->childText("errorDescription")), 256);
        out = std::move(r);
        return "";
    }
    if (httpStatus != 200) return "status";
    if (first.name != action + "Response") return "response";
    if (first.children.size() > kMaxOutArgs) return "args";
    for (const auto& c : first.children) {
        if (c.text.size() > kMaxArgBytes) return "size";
        r.out.emplace_back(c.name, c.text);
    }
    out = std::move(r);
    return "";
}

// ------------------------------------------------------------------ SCPD (UDA 1.1, 2.5)

/** Az SCPD műveletnevei (scpd / actionList / action / name); false: nem SCPD vagy nem jól formált. */
inline bool parseScpdActions(const std::string& xmlText, std::set<std::string>& out) {
    if (xmlText.size() > kMaxScpdBytes) return false;
    XmlNode root;
    if (!parseXml(xmlText, root) || root.name != "scpd") return false;
    std::set<std::string> acts;
    if (const XmlNode* al = root.child("actionList"))
        for (const auto& a : al->children) {
            if (a.name != "action" || acts.size() >= kMaxActions) continue;
            const std::string n = trim(a.childText("name"));
            if (isXmlName(n)) acts.insert(n);
        }
    out = std::move(acts);
    return true;
}

// ------------------------------------------------------------------ protocolInfo (ConnectionManager:1, 2.5.2)

/**
 * Honnan ismert egy képesség: a streamer kimondta (MIME-paraméter, pl. audio/L16;rate=192000, vagy a 4. mező
 * rate= / bits= jellegű adata), csak a DLNA-profil szabványos határa adja (pl. DLNA.ORG_PN=LPCM: 44,1/48 kHz,
 * 16 bit, legfeljebb 2 csatorna), vagy ismeretlen. Értéket nem találunk ki: ami nincs a listában, az 0 / None.
 */
enum class CapBasis { None, Profile, Stated };

inline const char* capBasisName(CapBasis b) {
    return b == CapBasis::Stated ? "stated" : b == CapBasis::Profile ? "profile" : "none";
}

/** Egy formátum (egységes MIME-név szerint összevonva) képességei a Sink-listából. */
struct FormatCaps {
    std::string mime;                     // egységes név: audio/flac, audio/wav, audio/aiff, audio/l16, audio/mpeg …
    uint32_t maxRate = 0;                 // Hz; 0: ismeretlen
    CapBasis rateBasis = CapBasis::None;
    bool rateOpen = false;                // volt ráta nélküli bejegyzés is: a valódi határ ennél magasabb is lehet
    unsigned maxBits = 0;                 // 0: ismeretlen
    unsigned maxChannels = 0;             // 0: ismeretlen
    std::vector<std::string> profiles;    // a DLNA.ORG_PN értékei (legfeljebb 8)
};

/** A renderer által fogadott formátumok (GetProtocolInfo Sink). */
struct SinkInfo {
    bool known = false;                // sikerült lekérdezni
    bool any = false;                  // üres lista, "*" vagy http-get:*:*:*: bármit megpróbálhatunk
    std::vector<std::string> mimes;    // a http-get bejegyzések MIME-típusai (kisbetűvel, paraméter nélkül)
    std::vector<FormatCaps> formats;   // formátumonkénti képességek
    // A veszteségmentes PCM-formátumok (L8–L32, WAV, FLAC, AIFF) legnagyobb kimondott vagy profilból adódó rátája és
    // bitmélysége: ezt használhatja a B szakasz. 0: ismeretlen (a terv 13/6. pontja szerint ekkor a 96 kHz az alap).
    uint32_t maxPcmRate = 0;
    CapBasis maxPcmRateBasis = CapBasis::None;
    unsigned maxPcmBits = 0;
};

namespace caps_detail {
constexpr uint32_t kMinRate = 1000;            // ennél kisebb „ráta” hibás adat
constexpr uint32_t kMaxRate = 49152000;        // DSD1024 (48k-alapú) fölött nincs értelmes érték
constexpr size_t kMaxFormats = 64;
constexpr size_t kMaxProfiles = 8;

/** Csak számjegyekből álló, korlátos szám; különben 0. */
inline uint32_t parseUnsigned(const std::string& s, uint32_t lo, uint32_t hi) {
    const std::string t = trim(s);
    if (t.empty() || t.size() > 9) return 0;
    uint32_t v = 0;
    for (char c : t) {
        if (c < '0' || c > '9') return 0;
        v = v * 10 + static_cast<uint32_t>(c - '0');
    }
    return (v >= lo && v <= hi) ? v : 0;
}

inline std::string lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

/** Ugyanaz a formátum egy néven (audio/x-flac = audio/flac stb.); az ismeretlen marad, ahogy jött. */
inline std::string canonicalMime(const std::string& m) {
    const std::string ext = extForMime(m);
    if (ext == "flac") return "audio/flac";
    if (ext == "wav") return "audio/wav";
    if (ext == "aiff") return "audio/aiff";
    if (ext == "mp3") return "audio/mpeg";
    if (ext == "dsf") return "audio/dsf";
    if (ext == "dff") return "audio/dff";
    return m;
}

/** audio/L<n> (RFC 3190 / 3551): a bitmélység a névből; 0, ha nem ilyen. */
inline unsigned lpcmBits(const std::string& mime) {
    if (mime.size() < 8 || mime.compare(0, 7, "audio/l") != 0) return 0;
    return parseUnsigned(mime.substr(7), 8, 32);
}

inline bool isLosslessPcm(const std::string& canon) {
    return lpcmBits(canon) != 0 || canon == "audio/wav" || canon == "audio/flac" || canon == "audio/aiff";
}

/** A „kulcs=érték;…” lista egy bejegyzésének értelmezése (a kulcs kisbetűvel). */
struct EntryCaps {
    uint32_t rate = 0;
    unsigned bits = 0, channels = 0;
    std::string profile;
};

inline void readParams(const std::string& list, EntryCaps& ec, bool allowProfile) {
    size_t p = 0;
    for (int guard = 0; p <= list.size() && guard < 32; ++guard) {
        size_t e = list.find(';', p);
        if (e == std::string::npos) e = list.size();
        const std::string kv = trim(list.substr(p, e - p));
        p = e + 1;
        const size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = lower(trim(kv.substr(0, eq)));
        const std::string v = trim(kv.substr(eq + 1));
        if (k == "rate" || k == "samplerate" || k == "sample-rate" || k == "samplingrate" || k == "sample_rate") {
            if (const uint32_t r = parseUnsigned(v, kMinRate, kMaxRate)) ec.rate = std::max(ec.rate, r);
        } else if (k == "bits" || k == "bitspersample" || k == "bits-per-sample" || k == "bitdepth" || k == "bit-depth") {
            if (const uint32_t b = parseUnsigned(v, 1, 64)) ec.bits = std::max<unsigned>(ec.bits, b);
        } else if (k == "channels" || k == "nrchannels" || k == "nchannels") {
            if (const uint32_t c = parseUnsigned(v, 1, 64)) ec.channels = std::max<unsigned>(ec.channels, c);
        } else if (allowProfile && k == "dlna.org_pn" && ec.profile.empty() && v.size() <= 64) {
            bool ok = !v.empty();
            for (char c : v) ok = ok && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-');
            if (ok) ec.profile = v;
        }
    }
}

/** DLNA-profilok szabványos határa (csak amit biztosan tudunk): LPCM = 16 bit, 44,1/48 kHz, 1–2 csatorna. */
struct ProfileCaps {
    const char* name;
    uint32_t maxRate;
    unsigned bits, channels;
};
inline const ProfileCaps* profileCaps(const std::string& pn) {
    static const ProfileCaps kProfiles[] = { { "LPCM", 48000, 16, 2 } };
    for (const auto& p : kProfiles)
        if (pn == p.name) return &p;
    return nullptr;
}

/** Egy http-get bejegyzés hozzáadása a formátumokhoz (third: a 3. mező paraméterekkel, fourth: a 4. mező). */
inline void addEntry(std::vector<FormatCaps>& fmts, const std::string& canon, const std::string& third,
                     const std::string& fourth) {
    EntryCaps ec;
    const size_t semi = third.find(';');
    if (semi != std::string::npos) readParams(third.substr(semi + 1), ec, false);
    readParams(fourth, ec, true);
    CapBasis rb = ec.rate ? CapBasis::Stated : CapBasis::None;
    uint32_t rate = ec.rate;
    unsigned bits = ec.bits ? ec.bits : lpcmBits(canon);
    unsigned ch = ec.channels;
    if (const ProfileCaps* pc = ec.profile.empty() ? nullptr : profileCaps(ec.profile)) {
        if (!rate) {
            rate = pc->maxRate;
            rb = CapBasis::Profile;
        }
        if (!bits) bits = pc->bits;
        if (!ch) ch = pc->channels;
    }
    FormatCaps* f = nullptr;
    for (auto& x : fmts)
        if (x.mime == canon) f = &x;
    if (!f) {
        if (fmts.size() >= kMaxFormats) return;
        fmts.push_back(FormatCaps{});
        f = &fmts.back();
        f->mime = canon;
    }
    if (!rate) f->rateOpen = true;
    else if (rate > f->maxRate || (rate == f->maxRate && rb == CapBasis::Stated)) {
        f->maxRate = rate;
        f->rateBasis = rb;
    }
    f->maxBits = std::max(f->maxBits, bits);
    f->maxChannels = std::max(f->maxChannels, ch);
    if (!ec.profile.empty() && f->profiles.size() < kMaxProfiles &&
        std::find(f->profiles.begin(), f->profiles.end(), ec.profile) == f->profiles.end())
        f->profiles.push_back(ec.profile);
}
}  // namespace caps_detail

/**
 * A Sink protocolInfo-lista bontása: csak a http-get bejegyzések (az rtsp, internal stb. nem a mi utunk). A
 * bejegyzésekből formátumonként a legnagyobb ráta, bitmélység és csatornaszám is kijön (lásd CapBasis).
 */
inline SinkInfo parseSinkProtocolInfo(const std::string& csv) {
    SinkInfo s;
    s.known = true;
    const std::string all = trim(csv);
    if (all.empty() || all == "*") {
        s.any = true;
        return s;
    }
    size_t p = 0, entries = 0;
    while (p <= all.size() && entries < kMaxSinkEntries) {
        size_t e = all.find(',', p);
        if (e == std::string::npos) e = all.size();
        const std::string item = trim(all.substr(p, e - p));
        p = e + 1;
        ++entries;
        const size_t c = item.find(':');
        if (c == std::string::npos) continue;
        std::string proto = item.substr(0, c);
        for (char& ch : proto) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (proto != "http-get" && proto != "*") continue;
        const std::string mime = protocolMime(item);
        if (mime.empty()) continue;
        if (mime == "*" || mime == "*/*") {
            s.any = true;
            continue;
        }
        if (mime.size() > 128) continue;
        if (std::find(s.mimes.begin(), s.mimes.end(), mime) == s.mimes.end()) s.mimes.push_back(mime);
        // A 3. mező (MIME a paramétereivel) és a 4. (a protocolMime már ellenőrizte, hogy mindkettő megvan).
        const size_t b = item.find(':', c + 1);
        const size_t d = item.find(':', b + 1);
        caps_detail::addEntry(s.formats, caps_detail::canonicalMime(mime), item.substr(b + 1, d - b - 1),
                              item.substr(d + 1));
    }
    for (const auto& f : s.formats) {
        if (!caps_detail::isLosslessPcm(f.mime)) continue;
        s.maxPcmBits = std::max(s.maxPcmBits, f.maxBits);
        if (f.maxRate > s.maxPcmRate || (f.maxRate && f.maxRate == s.maxPcmRate && f.rateBasis == CapBasis::Stated)) {
            s.maxPcmRate = f.maxRate;
            s.maxPcmRateBasis = f.rateBasis;
        }
    }
    return s;
}

/**
 * A képességek a protokoll alakjában (ws-protokoll.md, 5.3: a streamers lista upnp-renderer protokolljának „sink”
 * mezője). Ismeretlen érték: 0 és "none".
 */
inline std::string sinkCapsJson(const SinkInfo& s) {
    auto str = [](const std::string& v) {
        std::string o = "\"";
        for (char c : v) {
            if (c == '"' || c == '\\') o += '\\';
            if (static_cast<unsigned char>(c) >= 0x20) o += c;
        }
        return o + "\"";
    };
    std::string j = "{\"known\":" + std::string(s.known ? "true" : "false") + ",\"any\":" + (s.any ? "true" : "false") +
                    ",\"maxRate\":" + std::to_string(s.maxPcmRate) + ",\"rateBasis\":\"" +
                    capBasisName(s.maxPcmRateBasis) + "\",\"maxBits\":" + std::to_string(s.maxPcmBits) + ",\"formats\":[";
    for (size_t i = 0; i < s.formats.size(); ++i) {
        const FormatCaps& f = s.formats[i];
        j += (i ? ",{" : "{");
        j += "\"mime\":" + str(f.mime) + ",\"maxRate\":" + std::to_string(f.maxRate) + ",\"rateBasis\":\"" +
             capBasisName(f.rateBasis) + "\",\"rateOpen\":" + (f.rateOpen ? "true" : "false") +
             ",\"bits\":" + std::to_string(f.maxBits) + ",\"channels\":" + std::to_string(f.maxChannels) + ",\"profiles\":[";
        for (size_t k = 0; k < f.profiles.size(); ++k) j += (k ? "," : "") + str(f.profiles[k]);
        j += "]}";
    }
    return j + "]}";
}

/**
 * Fogadja-e a renderer ezt a MIME-típust: ha a lista ismeretlen vagy „bármi”, megpróbáljuk (a 714-es hibát a hívó
 * kezeli); különben pontos egyezés, „audio/” + csillag alak, vagy ugyanaz a formátum más néven (audio/x-flac = audio/flac).
 */
inline bool sinkAccepts(const SinkInfo& s, const std::string& mimeIn) {
    if (!s.known || s.any) return true;
    std::string mime = trim(mimeIn.substr(0, mimeIn.find(';')));
    for (char& ch : mime) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (mime.empty()) return false;
    const std::string type = mime.substr(0, mime.find('/'));
    const std::string ext = extForMime(mime);
    for (const auto& m : s.mimes) {
        if (m == mime) return true;
        if (m == type + "/*") return true;
        if (!ext.empty() && ext != "-" && extForMime(m) == ext) return true;
    }
    return false;
}

// ------------------------------------------------------------------ események (UDA 1.1, 4.3; AVT / RCS LastChange)

/** A NOTIFY törzse (e:propertyset): a változók és az értékeik (feloldva); false: nem propertyset. */
inline bool parsePropertySet(const std::string& body, Args& out) {
    if (body.size() > kMaxNotifyBody) return false;
    XmlNode root;
    if (!parseXml(body, root) || root.name != "propertyset") return false;
    Args v;
    for (const auto& p : root.children) {
        if (p.name != "property") continue;
        for (const auto& c : p.children)
            if (v.size() < kMaxEventVars) v.emplace_back(c.name, c.text);
    }
    out = std::move(v);
    return true;
}

/**
 * A LastChange értéke (<Event><InstanceID val="0"><Név val="…"/>…</InstanceID></Event>): az InstanceID 0 változói. A
 * channel attribútumú változókból (Volume, Mute) csak a Master csatornáé. false: nem jól formált vagy nem Event.
 */
inline bool parseLastChange(const std::string& xmlText, std::map<std::string, std::string>& out) {
    if (xmlText.size() > kMaxNotifyBody) return false;
    XmlNode root;
    if (!parseXml(xmlText, root) || root.name != "Event") return false;
    std::map<std::string, std::string> vars;
    for (const auto& inst : root.children) {
        if (inst.name != "InstanceID" || trim(inst.attr("val")) != "0") continue;
        for (const auto& v : inst.children) {
            const std::string ch = v.attr("channel");
            if (!ch.empty() && ch != "Master") continue;
            if (vars.size() >= kMaxEventVars) break;
            vars[v.name] = v.attr("val");
        }
    }
    out = std::move(vars);
    return true;
}

// ------------------------------------------------------------------ DIDL-Lite írása (ContentDirectory:1)

/** Egy szám metaadata a SetAVTransportURI-hoz. */
struct DidlTrack {
    std::string id = "aq-0";
    std::string title, artist, album, artUri;
    std::string upnpClass = "object.item.audioItem.musicTrack";
    std::string url;              // a res címe (a médiakiszolgálón)
    std::string protocolInfo;     // pl. http-get:*:audio/flac:*
    double duration = 0.0;        // másodperc (0: ismeretlen, kimarad)
    uint64_t size = 0;            // bájt (0: ismeretlen, kimarad)
    uint32_t sampleRate = 0;      // Hz (0: kimarad)
    unsigned channels = 0, bitsPerSample = 0;
};

/** A protocolInfo egy http-get bejegyzése: http-get:*:<mime>:<további> (a 4. mező alapból "*"). */
inline std::string protocolInfoFor(const std::string& mime, const std::string& extra = "*") {
    return "http-get:*:" + mime + ":" + (extra.empty() ? std::string("*") : extra);
}

/** Másodperc -> "H:MM:SS.mmm" (a DIDL res@duration alakja; a negatív és a NaN 0:00:00.000). */
inline std::string formatDidlDuration(double sec) {
    if (!(sec > 0.0)) sec = 0.0;
    if (sec > 3600.0 * 999999) sec = 3600.0 * 999999;
    const uint64_t ms = static_cast<uint64_t>(std::llround(sec * 1000.0));
    const uint64_t t = ms / 1000;
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%llu:%02u:%02u.%03u", static_cast<unsigned long long>(t / 3600),
                  static_cast<unsigned>((t / 60) % 60), static_cast<unsigned>(t % 60), static_cast<unsigned>(ms % 1000));
    return buf;
}

/**
 * A DIDL-Lite dokumentum egy itemmel. A szövegek tisztítva (UTF-8, vezérlőkarakter nélkül, mezőnként legfeljebb 256
 * bájt) és escape-elve, így a címben lévő HTML-töredék vagy idézőjel nem törheti el az XML-t. A kimenet a renderer
 * parseDidl-jével visszaolvasható (a teszt ezt ellenőrzi).
 */
inline std::string buildDidl(const DidlTrack& t) {
    auto txt = [](const std::string& s) { return xmlText(radio::cleanText(s, 256)); };
    std::string s = "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
                    "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
                    "<item id=\"" + txt(t.id) + "\" parentID=\"-1\" restricted=\"1\">";
    s += "<dc:title>" + txt(t.title.empty() ? std::string("Aqulify") : t.title) + "</dc:title>";
    if (!t.artist.empty()) s += "<dc:creator>" + txt(t.artist) + "</dc:creator><upnp:artist>" + txt(t.artist) + "</upnp:artist>";
    if (!t.album.empty()) s += "<upnp:album>" + txt(t.album) + "</upnp:album>";
    if (!t.artUri.empty()) s += "<upnp:albumArtURI>" + xmlText(t.artUri) + "</upnp:albumArtURI>";
    s += "<upnp:class>" + txt(t.upnpClass.empty() ? std::string("object.item.audioItem.musicTrack") : t.upnpClass) + "</upnp:class>";
    s += "<res protocolInfo=\"" + xmlText(t.protocolInfo) + "\"";
    if (t.duration > 0.0) s += " duration=\"" + formatDidlDuration(t.duration) + "\"";
    if (t.size > 0) s += " size=\"" + std::to_string(t.size) + "\"";
    if (t.sampleRate > 0) s += " sampleFrequency=\"" + std::to_string(t.sampleRate) + "\"";
    if (t.channels > 0) s += " nrAudioChannels=\"" + std::to_string(t.channels) + "\"";
    if (t.bitsPerSample > 0) s += " bitsPerSample=\"" + std::to_string(t.bitsPerSample) + "\"";
    s += ">" + xmlText(t.url) + "</res></item></DIDL-Lite>";
    return s;
}

// ------------------------------------------------------------------ a renderer vezérlése

/** GetTransportInfo. */
struct TransportInfo {
    std::string state, status, speed;   // pl. PLAYING / OK / 1
};

/** GetPositionInfo (az ismeretlen idő -1). */
struct PositionInfo {
    unsigned track = 0;
    double durSec = -1, relSec = -1;
    std::string uri, metaData;
};

/** GetMediaInfo (az ismeretlen idő -1). */
struct MediaInfo {
    unsigned nrTracks = 0;
    double durSec = -1;
    std::string currentUri, currentMeta, nextUri;
};

/** Mit tud a renderer (az SCPD szerint; ha az SCPD nem olvasható, a szabványos műveleteket megpróbáljuk). */
struct Caps {
    bool avtKnown = false, rcsKnown = false;   // sikerült-e beolvasni az SCPD műveletlistáját
    bool seek = false, next = false, pause = false;
    bool volume = false, mute = false;
};

class RendererClient {
public:
    explicit RendererClient(RendererInfo info, int timeoutMs = kRequestTimeoutMs) : info_(std::move(info)), timeoutMs_(timeoutMs) {}
    RendererClient(const RendererClient&) = delete;
    RendererClient& operator=(const RendererClient&) = delete;

    const RendererInfo& info() const { return info_; }

    /** A folyamatban lévő kérés megszakítása (pl. leállításkor); a következő hívások is azonnal "cancel"-lel térnek vissza. */
    void cancel() { cancel_ = true; }

    /**
     * Az AVTransport és a RenderingControl SCPD-jének beolvasása (a műveletlista). A hiányzó vagy hibás SCPD nem hiba:
     * akkor a műveleteket megpróbáljuk, és a 401 / 602 hibát a hívó kezeli.
     */
    void loadScpd() {
        for (int k : { kAvt, kRcs }) {
            const ServiceUrls& s = info_.svc[k];
            if (!s.present || !s.hasScpd || cancel_.load()) continue;
            std::string body;
            if (!streamer::httpRequest(info_.ip, s.scpd.effectivePort(), "GET", s.scpd.target, "", "", kMaxScpdBytes,
                                       timeoutMs_, body).empty())
                continue;
            std::set<std::string> acts;
            if (!parseScpdActions(body, acts)) continue;
            std::lock_guard<std::mutex> lk(m_);
            actions_[k] = std::move(acts);
            known_[k] = true;
        }
    }

    /** Van-e ilyen szolgáltatás, és az SCPD szerint ilyen művelet (ismeretlen SCPD-nél: igen). */
    bool supports(int svc, const std::string& action) const {
        if (svc < 0 || svc > 2 || !info_.svc[svc].present) return false;
        std::lock_guard<std::mutex> lk(m_);
        return !known_[svc] || actions_[svc].count(action) != 0;
    }

    Caps caps() const {
        Caps c;
        {
            std::lock_guard<std::mutex> lk(m_);
            c.avtKnown = known_[kAvt];
            c.rcsKnown = known_[kRcs];
        }
        c.seek = supports(kAvt, "Seek");
        c.next = supports(kAvt, "SetNextAVTransportURI");
        c.pause = supports(kAvt, "Pause");
        c.volume = supports(kRcs, "SetVolume") && supports(kRcs, "GetVolume");
        c.mute = supports(kRcs, "SetMute") && supports(kRcs, "GetMute");
        return c;
    }

    /** Egy SOAP-művelet (POST a controlURL-re, 3 s). out: a kimenő argumentumok. */
    Result call(int svc, const std::string& action, const Args& in, Args* out = nullptr) {
        if (cancel_.load()) return { "cancel", 0 };
        if (!supports(svc, action)) return { "unsupported", 0 };
        if (!isXmlName(action)) return { "args", 0 };
        for (const auto& a : in)
            if (!isXmlName(a.first)) return { "args", 0 };
        const ServiceUrls& s = info_.svc[svc];
        const std::string body = soapEnvelope(s.type, action, in);
        if (body.size() > kMaxSoapBody) return { "size", 0 };
        streamer::HttpMessage m;
        std::string e = streamer::httpExchange(info_.ip, s.control.effectivePort(), "POST", s.control.target,
                                               { { "Content-Type", "text/xml; charset=\"utf-8\"" },
                                                 { "SOAPACTION", "\"" + s.type + "#" + action + "\"" } },
                                               body, kMaxSoapBody, timeoutMs_, m, &cancel_);
        if (!e.empty()) return { e, 0 };
        if (m.head.status >= 300 && m.head.status < 400) return { "redirect", 0 };
        SoapReply rep;
        e = parseSoapReply(m.head.status, m.body, action, rep);
        if (!e.empty()) return { e, 0 };
        if (rep.upnpError) return { "upnp", rep.upnpError };
        if (out) *out = std::move(rep.out);
        return {};
    }

    // ---- ConnectionManager

    /** GetProtocolInfo: a Sink lista (a fogadott formátumok). */
    Result getProtocolInfo(SinkInfo& sink) {
        Args o;
        Result r = call(kCm, "GetProtocolInfo", {}, &o);
        if (!r.ok()) return r;
        sink = parseSinkProtocolInfo(get(o, "Sink"));
        return r;
    }

    // ---- AVTransport (InstanceID 0)

    Result setAVTransportURI(const std::string& uri, const std::string& meta) {
        return call(kAvt, "SetAVTransportURI", { { "InstanceID", "0" }, { "CurrentURI", uri }, { "CurrentURIMetaData", meta } });
    }
    Result setNextAVTransportURI(const std::string& uri, const std::string& meta) {
        return call(kAvt, "SetNextAVTransportURI", { { "InstanceID", "0" }, { "NextURI", uri }, { "NextURIMetaData", meta } });
    }
    Result play() { return call(kAvt, "Play", { { "InstanceID", "0" }, { "Speed", "1" } }); }
    Result pause() { return call(kAvt, "Pause", { { "InstanceID", "0" } }); }
    Result stop() { return call(kAvt, "Stop", { { "InstanceID", "0" } }); }
    /** Seek REL_TIME (a szám elejétől, egész másodpercre: H:MM:SS). */
    Result seek(double sec) {
        return call(kAvt, "Seek", { { "InstanceID", "0" }, { "Unit", "REL_TIME" }, { "Target", formatTime(sec) } });
    }

    Result getTransportInfo(TransportInfo& ti) {
        Args o;
        Result r = call(kAvt, "GetTransportInfo", { { "InstanceID", "0" } }, &o);
        if (!r.ok()) return r;
        TransportInfo t;
        t.state = radio::cleanText(trim(get(o, "CurrentTransportState")), 64);
        t.status = radio::cleanText(trim(get(o, "CurrentTransportStatus")), 64);
        t.speed = radio::cleanText(trim(get(o, "CurrentSpeed")), 16);
        if (t.state.empty()) return { "value", 0 };
        ti = t;
        return r;
    }

    Result getPositionInfo(PositionInfo& pi) {
        Args o;
        Result r = call(kAvt, "GetPositionInfo", { { "InstanceID", "0" } }, &o);
        if (!r.ok()) return r;
        PositionInfo p;
        p.track = toUnsigned(get(o, "Track"));
        double v = 0;
        if (parseTime(get(o, "TrackDuration"), v)) p.durSec = v;
        if (parseTime(get(o, "RelTime"), v)) p.relSec = v;
        p.uri = trim(get(o, "TrackURI"));
        p.metaData = get(o, "TrackMetaData");
        pi = std::move(p);
        return r;
    }

    Result getMediaInfo(MediaInfo& mi) {
        Args o;
        Result r = call(kAvt, "GetMediaInfo", { { "InstanceID", "0" } }, &o);
        if (!r.ok()) return r;
        MediaInfo m;
        m.nrTracks = toUnsigned(get(o, "NrTracks"));
        double v = 0;
        if (parseTime(get(o, "MediaDuration"), v)) m.durSec = v;
        m.currentUri = trim(get(o, "CurrentURI"));
        m.currentMeta = get(o, "CurrentURIMetaData");
        m.nextUri = trim(get(o, "NextURI"));
        mi = std::move(m);
        return r;
    }

    // ---- RenderingControl (InstanceID 0, Channel Master)

    Result getVolume(int& vol) {
        Args o;
        Result r = call(kRcs, "GetVolume", { { "InstanceID", "0" }, { "Channel", "Master" } }, &o);
        if (!r.ok()) return r;
        const std::string s = trim(get(o, "CurrentVolume"));
        if (s.empty() || s.size() > 5 || s.find_first_not_of("0123456789") != std::string::npos) return { "value", 0 };
        vol = std::stoi(s);
        return r;
    }
    Result setVolume(int vol) {
        return call(kRcs, "SetVolume",
                    { { "InstanceID", "0" }, { "Channel", "Master" }, { "DesiredVolume", std::to_string(std::clamp(vol, 0, 100)) } });
    }
    Result getMute(bool& muted) {
        Args o;
        Result r = call(kRcs, "GetMute", { { "InstanceID", "0" }, { "Channel", "Master" } }, &o);
        if (!r.ok()) return r;
        std::string s = trim(get(o, "CurrentMute"));
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (s == "1" || s == "true" || s == "yes") muted = true;
        else if (s == "0" || s == "false" || s == "no") muted = false;
        else return { "value", 0 };
        return r;
    }
    Result setMute(bool muted) {
        return call(kRcs, "SetMute", { { "InstanceID", "0" }, { "Channel", "Master" }, { "DesiredMute", muted ? "1" : "0" } });
    }

private:
    static std::string get(const Args& a, const char* n) {
        for (const auto& x : a)
            if (x.first == n) return x.second;
        return {};
    }
    static unsigned toUnsigned(const std::string& in) {
        const std::string s = trim(in);
        if (s.empty() || s.size() > 9 || s.find_first_not_of("0123456789") != std::string::npos) return 0;
        return static_cast<unsigned>(std::stoul(s));
    }

    RendererInfo info_;
    int timeoutMs_;
    std::atomic<bool> cancel_{ false };
    mutable std::mutex m_;
    std::set<std::string> actions_[3];
    bool known_[3] = { false, false, false };
};

/**
 * Kapcsolódás: csak a leírás lekérése a LOCATION-ről (ssdp_search.hpp checkLocation: http://, magáncím, egyezik a
 * forráscímmel; átirányítás nélkül, 64 KiB) és a renderer szolgáltatásai a címszabállyal; az SCPD-ket és a
 * GetProtocolInfo-t nem kéri le (a streamer-cél ezeket háttérszálon kéri, hogy a kiválasztást ne tartsák fel).
 * "" rendben, különben "location:<kód>", "fetch:<kód>", "desc" vagy a rendererFromDescription kódja.
 */
inline std::string connectRenderer(const std::string& location, uint32_t srcIp, std::unique_ptr<RendererClient>& out,
                                   int timeoutMs = kRequestTimeoutMs, const std::atomic<bool>* cancel = nullptr) {
    radio::RadioUrl u;
    std::string e = streamer::checkLocation(location, srcIp, u);
    if (!e.empty()) return "location:" + e;
    streamer::HttpMessage m;
    e = streamer::httpExchange(srcIp, u.effectivePort(), "GET", u.target, { { "Accept", "*/*" } }, "", streamer::kMaxDescBytes,
                               timeoutMs, m, cancel);
    if (!e.empty()) return "fetch:" + e;
    if (m.head.status >= 300 && m.head.status < 400) return "fetch:redirect";   // átirányítást nem követünk
    if (m.head.status != 200) return "fetch:status";
    const std::string& body = m.body;
    streamer::DeviceDescription d;
    if (!streamer::parseDescription(body, d)) return "desc";
    RendererInfo info;
    e = rendererFromDescription(d, u, srcIp, info);
    if (!e.empty()) return e;
    out = std::make_unique<RendererClient>(std::move(info), timeoutMs);
    return "";
}

/**
 * Előkészítés egyben (connectRenderer, utána az SCPD-k, és ha sink nem null, a GetProtocolInfo; sikertelenségnél
 * sink->known hamis). "" rendben, különben a connectRenderer kódja. Blokkol (rossz esetben kérésenként 3 s):
 * háttérszálról hívandó.
 */
inline std::string prepareRenderer(const std::string& location, uint32_t srcIp, std::unique_ptr<RendererClient>& out,
                                   SinkInfo* sink = nullptr, int timeoutMs = kRequestTimeoutMs) {
    std::unique_ptr<RendererClient> c;
    const std::string e = connectRenderer(location, srcIp, c, timeoutMs);
    if (!e.empty()) return e;
    c->loadScpd();
    if (sink) {
        *sink = SinkInfo{};
        SinkInfo si;
        if (c->getProtocolInfo(si).ok()) *sink = si;
    }
    out = std::move(c);
    return "";
}

// ------------------------------------------------------------------ GENA-feliratkozó (UDA 1.1, 4.1–4.2)

/** "Second-N" -> N (1..86400); "infinite" -> 1800 (akkor is megújítunk); -1: hiányzik vagy hibás. */
inline int parseTimeoutHeader(const std::string& v) {
    std::string s = trim(v);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s == "infinite") return 1800;
    if (s.rfind("second-", 0) != 0) return -1;
    const std::string n = s.substr(7);
    if (n.empty() || n.size() > 9 || n.find_first_not_of("0123456789") != std::string::npos) return -1;
    const long t = std::stol(n);
    return t < 1 ? -1 : static_cast<int>(std::min<long>(t, 86400));
}

/** Egy beérkezett NOTIFY-kérés (a hívó HTTP-kiszolgálójától): a metódus, a kisbetűs fejlécek és a törzs. */
struct NotifyRequest {
    std::string method;
    std::map<std::string, std::string> headers;   // kisbetűs kulcs
    std::string body;
    std::string get(const char* k) const {
        auto it = headers.find(k);
        return it == headers.end() ? std::string() : it->second;
    }
};

/**
 * Feliratkozás az AVTransport és a RenderingControl eseményeire, megújítás a kapott TIMEOUT felénél (saját szálon),
 * újra-feliratkozás, ha a renderer a megújítást 412-vel elutasítja (pl. újraindult), és leiratkozás. Ha a megújítás
 * többször egymás után nem sikerül, az állapot Failed: a hívó ilyenkor lekérdezéssel olvassa az állapotot (3. lépés).
 */
class EventSubscriber {
public:
    /** svc: kAvt / kRcs; vars: a LastChange változói (InstanceID 0; Volume / Mute csak a Master); resync: kimaradt
     *  esemény (SEQ-ugrás): a hívó kérdezze le a teljes állapotot. A hívás a NOTIFY-t kezelő szálon, zár nélkül fut. */
    using OnEvent = std::function<void(int svc, const std::map<std::string, std::string>& vars, bool resync)>;
    enum class State { None, Active, Failed };
    struct Options {
        int requestSec = 1800;      // a kért TIMEOUT
        int timeoutMs = kRequestTimeoutMs;
        int retryMs = 5000;         // sikertelen megújítás után ennyivel később újra
        int maxFailures = 3;        // ennyi sikertelen megújítás után Failed
    };

    EventSubscriber(const RendererInfo& info, OnEvent cb) : EventSubscriber(info, std::move(cb), Options{}) {}
    EventSubscriber(const RendererInfo& info, OnEvent cb, Options o) : info_(info), cb_(std::move(cb)), opt_(o) {
        th_ = std::thread([this] { loop(); });
    }
    ~EventSubscriber() { stop(); }
    EventSubscriber(const EventSubscriber&) = delete;
    EventSubscriber& operator=(const EventSubscriber&) = delete;

    /**
     * Feliratkozás (UDA 1.1, 4.1.2). callbackUrl: a saját NOTIFY-végpont (http://<IPv4>:<port>/<út>). A kezdő esemény
     * (SEQ 0) a válasz után érkezik; ha előbb, az onNotify megvárja a feliratkozás végét.
     */
    Result subscribe(int svc, const std::string& callbackUrl) {
        if (svc != kAvt && svc != kRcs) return { "unsupported", 0 };
        const ServiceUrls& s = info_.svc[svc];
        if (!s.present || !s.hasEvent) return { "unsupported", 0 };
        radio::RadioUrl cb;
        uint32_t cbIp = 0;
        if (!radio::parseRadioUrl(callbackUrl, cb, nullptr) || cb.https || cb.ipv6 || !parseV4(cb.host, cbIp))
            return { "callback", 0 };
        {
            std::lock_guard<std::mutex> lk(m_);
            if (quit_) return { "cancel", 0 };
            ++pending_;
        }
        std::string sid;
        int timeout = 0;
        const Result r = doSubscribe(s, cb.str(), sid, timeout);
        {
            std::lock_guard<std::mutex> lk(m_);
            --pending_;
            if (r.ok()) {
                Sub& u = subs_[svc];
                u.st = State::Active;
                u.sid = sid;
                u.callback = cb.str();
                u.timeout = timeout;
                u.renewAt = Clock::now() + renewDelay(timeout);
                u.nextSeq = 0;
                u.failures = 0;
                ++u.gen;
            }
        }
        cv_.notify_all();
        return r;
    }

    /** Azonnali megújítás (újracsatlakozáskor, és a tesztben). */
    Result renewNow(int svc) { return renew(svc); }

    /** Leiratkozás mindkét szolgáltatásról (1 s-os időkorláttal, a válasz nem számít) és a szál leállítása. */
    void stop() {
        {
            std::lock_guard<std::mutex> lk(m_);
            if (quit_ && !th_.joinable()) return;
            quit_ = true;
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
        for (int k : { kAvt, kRcs }) {
            std::string sid;
            {
                std::lock_guard<std::mutex> lk(m_);
                if (subs_[k].st != State::Active) continue;
                sid = subs_[k].sid;
                subs_[k] = Sub{};
            }
            const ServiceUrls& s = info_.svc[k];
            streamer::HttpMessage m;
            streamer::httpExchange(info_.ip, s.event.effectivePort(), "UNSUBSCRIBE", s.event.target, { { "SID", sid } }, "",
                                   4096, std::min(opt_.timeoutMs, 1000), m);
        }
    }

    State state(int svc) const {
        std::lock_guard<std::mutex> lk(m_);
        return (svc == kAvt || svc == kRcs) ? subs_[svc].st : State::None;
    }
    std::string sid(int svc) const {
        std::lock_guard<std::mutex> lk(m_);
        return (svc == kAvt || svc == kRcs) ? subs_[svc].sid : std::string();
    }
    int timeoutSec(int svc) const {
        std::lock_guard<std::mutex> lk(m_);
        return (svc == kAvt || svc == kRcs) ? subs_[svc].timeout : 0;
    }
    /** Hányszor sikerült a megújítás (a teszthez). */
    int renewals(int svc) const {
        std::lock_guard<std::mutex> lk(m_);
        return (svc == kAvt || svc == kRcs) ? subs_[svc].renewals : 0;
    }

    /**
     * Egy NOTIFY ellenőrzése és feldolgozása (UDA 1.1, 4.2.1). peerIp: a kapcsolat forráscíme (hoszt-bájtsorrendben).
     * A válasz HTTP-állapota: 200 (feldolgozva), 400 (hiányzó NT / NTS / SID / SEQ, hibás törzs), 403 (nem a renderer
     * címéről jött), 405 (nem NOTIFY), 412 (ismeretlen SID, rossz NT / NTS), 413 (64 KiB fölötti törzs).
     */
    int onNotify(const NotifyRequest& rq, uint32_t peerIp) {
        if (rq.method != "NOTIFY") return 405;
        if (peerIp != info_.ip) return 403;
        if (rq.body.size() > kMaxNotifyBody) return 413;
        const std::string nt = trim(rq.get("nt")), nts = trim(rq.get("nts")), sid = trim(rq.get("sid")), seqS = trim(rq.get("seq"));
        if (nt.empty() || nts.empty() || sid.empty() || seqS.empty()) return 400;
        if (nt != "upnp:event" || nts != "upnp:propchange") return 412;
        if (seqS.size() > 10 || seqS.find_first_not_of("0123456789") != std::string::npos) return 400;
        const unsigned long long seqL = std::stoull(seqS);
        if (seqL > 0xFFFFFFFFull) return 400;
        const uint32_t seq = static_cast<uint32_t>(seqL);
        // a törzs bontása a SEQ léptetése előtt (a hibás törzs nem számít esemény-sorszámnak)
        Args props;
        if (!parsePropertySet(rq.body, props)) return 400;
        std::map<std::string, std::string> vars;
        bool any = false;
        for (const auto& p : props) {
            if (p.first != "LastChange") continue;
            std::map<std::string, std::string> v;
            if (!parseLastChange(p.second, v)) return 400;
            for (auto& kv : v) vars[kv.first] = kv.second;
            any = true;
        }
        if (!any)   // LastChange nélküli esemény (pl. ConnectionManager): a változók közvetlenül
            for (const auto& p : props) vars[p.first] = p.second;
        int svc = -1;
        bool resync = false;
        {
            std::unique_lock<std::mutex> lk(m_);
            auto findSvc = [&] {
                for (int k : { kAvt, kRcs })
                    if (subs_[k].st == State::Active && subs_[k].sid == sid) return k;
                return -1;
            };
            svc = findSvc();
            if (svc < 0 && pending_ > 0) {
                // a kezdő esemény megelőzheti a feliratkozás válaszának feldolgozását
                cv_.wait_for(lk, std::chrono::milliseconds(opt_.timeoutMs), [&] { return quit_ || pending_ == 0 || findSvc() >= 0; });
                svc = findSvc();
            }
            if (svc < 0) return 412;
            Sub& u = subs_[svc];
            resync = seq != u.nextSeq;
            u.nextSeq = seq == 0xFFFFFFFFu ? 1 : seq + 1;   // a SEQ 4294967295 után 1 (a 0 csak a kezdő eseményé)
        }
        if (cb_) cb_(svc, vars, resync);
        return 200;
    }

private:
    struct Sub {
        State st = State::None;
        std::string sid, callback;
        int timeout = 0;
        Clock::time_point renewAt{};
        uint32_t nextSeq = 0;
        int failures = 0;
        int renewals = 0;
        uint64_t gen = 0;
    };

    static Clock::duration renewDelay(int timeoutSec) {
        // a TIMEOUT felénél (legalább 1 s múlva)
        return std::chrono::milliseconds(std::max(1000, timeoutSec * 500));
    }

    /** SUBSCRIBE (új feliratkozás); sid, timeout: a válaszból. */
    Result doSubscribe(const ServiceUrls& s, const std::string& callback, std::string& sid, int& timeout) {
        streamer::HttpMessage m;
        const std::string e = streamer::httpExchange(
            info_.ip, s.event.effectivePort(), "SUBSCRIBE", s.event.target,
            { { "CALLBACK", "<" + callback + ">" }, { "NT", "upnp:event" }, { "TIMEOUT", "Second-" + std::to_string(opt_.requestSec) } },
            "", 4096, opt_.timeoutMs, m);
        if (!e.empty()) return { e, 0 };
        if (m.head.status != 200) return { "status", m.head.status };
        return readSidTimeout(m, sid, timeout);
    }

    Result readSidTimeout(const streamer::HttpMessage& m, std::string& sid, int& timeout) const {
        const std::string s = trim(m.head.get("sid"));
        if (s.empty() || s.size() > kMaxSidBytes || !streamer::safeHeaderText(s)) return { "sid", 0 };
        const int t = parseTimeoutHeader(m.head.get("timeout"));
        sid = s;
        timeout = t > 0 ? t : opt_.requestSec;
        return {};
    }

    /** Megújítás (SID + TIMEOUT); 412-nél újra-feliratkozás ugyanarra a visszahívási címre. */
    Result renew(int svc) {
        if (svc != kAvt && svc != kRcs) return { "unsupported", 0 };
        std::string sid, callback;
        uint64_t gen = 0;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (subs_[svc].st == State::None) return { "unsupported", 0 };
            sid = subs_[svc].sid;
            callback = subs_[svc].callback;
            gen = subs_[svc].gen;
            ++pending_;
        }
        const ServiceUrls& s = info_.svc[svc];
        streamer::HttpMessage m;
        std::string newSid;
        int timeout = 0;
        Result r;
        bool fresh = false;
        const std::string e = streamer::httpExchange(info_.ip, s.event.effectivePort(), "SUBSCRIBE", s.event.target,
                                                     { { "SID", sid }, { "TIMEOUT", "Second-" + std::to_string(opt_.requestSec) } },
                                                     "", 4096, opt_.timeoutMs, m);
        if (!e.empty()) r = { e, 0 };
        else if (m.head.status == 200) {
            r = readSidTimeout(m, newSid, timeout);
            if (r.ok() && newSid != sid) r = { "sid", 0 };   // a megújítás nem adhat új SID-et
        } else if (m.head.status == 412) {
            r = doSubscribe(s, callback, newSid, timeout);   // a renderer nem ismeri a SID-et: új feliratkozás
            fresh = true;
        } else {
            r = { "status", m.head.status };
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            --pending_;
            Sub& u = subs_[svc];
            if (u.gen == gen && u.st != State::None) {
                if (r.ok()) {
                    u.st = State::Active;
                    u.sid = newSid;
                    u.timeout = timeout;
                    u.renewAt = Clock::now() + renewDelay(timeout);
                    u.failures = 0;
                    ++u.renewals;
                    if (fresh) {
                        u.nextSeq = 0;
                        ++u.gen;
                    }
                } else if (++u.failures >= opt_.maxFailures) {
                    u.st = State::Failed;
                } else {
                    u.renewAt = Clock::now() + std::chrono::milliseconds(opt_.retryMs);
                }
            }
        }
        cv_.notify_all();
        return r;
    }

    void loop() {
        std::unique_lock<std::mutex> lk(m_);
        while (!quit_) {
            int due = -1;
            Clock::time_point when = Clock::time_point::max();
            for (int k : { kAvt, kRcs })
                if (subs_[k].st == State::Active && subs_[k].renewAt < when) {
                    when = subs_[k].renewAt;
                    due = k;
                }
            if (due < 0) {
                cv_.wait_for(lk, std::chrono::seconds(5));
                continue;
            }
            if (Clock::now() < when) {
                cv_.wait_until(lk, when);
                continue;
            }
            lk.unlock();
            renew(due);
            lk.lock();
        }
    }

    const RendererInfo info_;
    OnEvent cb_;
    Options opt_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread th_;
    bool quit_ = false;
    int pending_ = 0;
    Sub subs_[2];
};

} // namespace ee_analyzer::upnp::cp
