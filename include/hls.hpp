#pragma once
/**
 * @file hls.hpp
 * @brief Szegmentált (HLS, .m3u8) rádióadás: a hálózat nélküli, tiszta (tesztelhető) segédek.
 *
 *  - parsePlaylist: fő- és médialista (RFC 8216); a nem ismert sorokat kihagyja. Titkosítást csak felismer, nem fejt.
 *  - pickVariants: a lejátszható változatok sorrendje (hangot adók, a legnagyobb sávszélességűtől).
 *  - segmentAudio: egy szegmens hangja folyamatos ADTS- vagy MP3-bájtfolyamként. Bemenet: MPEG-TS, ADTS / MP3 (az elején
 *    ID3-címkékkel), fMP4 / CMAF AAC (a nyers keretek elé ADTS-fejléc kerül). Így a rádió meglévő dekóderei kapják.
 *
 * Minden bemenet hálózatról jön: a hosszak és eltolások ellenőrzöttek, a darabszámok korlátosak.
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "radio_net.hpp"

namespace ee_analyzer::radio::hls {

constexpr size_t kMaxPlaylistBytes = 1u << 20;
constexpr size_t kMaxSegments = 4096;
constexpr size_t kMaxVariants = 32;
constexpr size_t kMaxSegmentBytes = 16u << 20;
constexpr size_t kMaxMapBytes = 256 * 1024;
constexpr size_t kMaxMp4Frames = 65536;   // egy fMP4-szegmens hangkeretei (48 kHz-en kb. 23 perc)

// ------------------------------------------------------------------ lista

struct Segment {
    uint64_t seq = 0;
    std::string uri;
    double duration = 0;
    bool discontinuity = false;   // előtte EXT-X-DISCONTINUITY: új dekóder kell
    bool gap = false;             // EXT-X-GAP: a szegmens nem érhető el
    bool encrypted = false;       // EXT-X-KEY, METHOD nem NONE
    bool byteRange = false;       // EXT-X-BYTERANGE (a szegmensé vagy az EXT-X-MAP-é): nem támogatott
    std::string map;              // az érvényes EXT-X-MAP címe (fMP4 fejléc); üres: nincs
    std::string title;            // "Előadó - Cím" az EXTINF title= / artist= mezőiből; üres: nincs
};

struct Variant {
    uint64_t bandwidth = 0;
    std::string uri, codecs, audioGroup;
    bool video = false;
};

struct AudioRendition {
    std::string group, uri;
    bool isDefault = false;
};

struct Playlist {
    bool master = false;
    bool end = false;             // EXT-X-ENDLIST: véges (nem élő) adás
    bool hasSequence = false;     // volt EXT-X-MEDIA-SEQUENCE
    double targetDuration = 0;
    std::deque<Segment> segments;
    std::vector<Variant> variants;
    std::vector<AudioRendition> audio;
};

/** Van-e a szövegben HLS-re utaló sor (a lista elején lévő megjegyzések mögött is). */
inline bool looksLikeHls(const std::string& body) {
    return body.find("#EXT-X-TARGETDURATION") != std::string::npos || body.find("#EXT-X-STREAM-INF") != std::string::npos ||
           body.find("#EXT-X-MEDIA-SEQUENCE") != std::string::npos;
}

/** Egy attribútum értéke a "KULCS=érték,KULCS="idézett, érték"" listából; found: van-e ilyen. */
inline std::string attribute(const std::string& list, const std::string& key, bool* found = nullptr) {
    if (found) *found = false;
    size_t p = 0;
    while (p < list.size()) {
        while (p < list.size() && (list[p] == ' ' || list[p] == ',')) ++p;
        const size_t eq = list.find('=', p);
        if (eq == std::string::npos) break;
        const std::string k = list.substr(p, eq - p);
        size_t v = eq + 1, e, next;
        if (v < list.size() && list[v] == '"') {
            ++v;
            e = list.find('"', v);
            if (e == std::string::npos) e = list.size();
            next = std::min(e + 1, list.size());
        } else {
            e = list.find(',', v);
            if (e == std::string::npos) e = list.size();
            next = e;
        }
        if (k == key) {
            if (found) *found = true;
            return list.substr(v, e - v);
        }
        p = next;
    }
    return {};
}

/** Nem negatív egész; túlcsordulásnál vagy hibás szövegnél false. */
inline bool parseU64(const std::string& s, uint64_t& out) {
    uint64_t v = 0;
    size_t i = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i) {
        const uint64_t d = static_cast<uint64_t>(s[i] - '0');
        if (v > (UINT64_MAX - d) / 10) return false;
        v = v * 10 + d;
    }
    if (i == 0) return false;
    out = v;
    return true;
}

/** Nem negatív tizedes szám ponttal (a területi beállítástól függetlenül); hibásnál 0. */
inline double parseSeconds(const std::string& s) {
    double v = 0, scale = 0;
    for (char c : s) {
        if (c == '.' && scale == 0) { scale = 0.1; continue; }
        if (c < '0' || c > '9') break;
        if (scale == 0) v = v * 10 + (c - '0');
        else { v += (c - '0') * scale; scale *= 0.1; }
        if (v > 1e6) return 0;
    }
    return v;
}

/** A cím az EXTINF szövegéből: csak a title="…" / artist="…" alak (a sima szöveg gyakran nem cím). */
inline std::string extinfTitle(const std::string& text) {
    auto field = [&](const std::string& key) -> std::string {
        const std::string k = key + "=\"";
        for (size_t p = text.find(k); p != std::string::npos; p = text.find(k, p + 1)) {
            if (p != 0 && text[p - 1] != ',' && text[p - 1] != ' ') continue;
            const size_t s = p + k.size(), e = text.find('"', s);
            return e == std::string::npos ? std::string() : cleanText(text.substr(s, e - s));
        }
        return {};
    };
    const std::string t = field("title"), a = field("artist");
    if (t.empty()) return {};
    return a.empty() || a == "-" ? t : a + " - " + t;
}

/** false: nem használható lista (nem #EXTM3U, nincs benne szegmens / változat, vagy túl nagy). */
inline bool parsePlaylist(const std::string& body, Playlist& out) {
    if (body.size() > kMaxPlaylistBytes) return false;
    Playlist pl;
    size_t pos = body.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0;
    bool first = true, pendingVariant = false, inf = false, disc = false, gap = false, encrypted = false;
    bool segRange = false, mapRange = false;
    uint64_t seq = 0;
    std::string map, title;
    double dur = 0;
    Variant var;
    while (pos < body.size()) {
        size_t eol = body.find('\n', pos);
        if (eol == std::string::npos) eol = body.size();
        std::string line = body.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t b = 0;
        while (b < line.size() && (line[b] == ' ' || line[b] == '\t')) ++b;
        line.erase(0, b);
        if (line.empty()) continue;
        if (first) {
            if (line.rfind("#EXTM3U", 0) != 0) return false;
            first = false;
            continue;
        }
        std::string val;
        auto tag = [&](const char* name) {
            const size_t n = std::strlen(name);
            if (line.compare(0, n, name) != 0) return false;
            if (line.size() == n) { val.clear(); return true; }
            if (line[n] != ':') return false;
            val = line.substr(n + 1);
            return true;
        };
        if (line[0] == '#') {
            if (tag("#EXTINF")) {
                const size_t c = val.find(',');
                dur = parseSeconds(val.substr(0, c));
                title = c == std::string::npos ? std::string() : extinfTitle(val.substr(c + 1));
                inf = true;
            } else if (tag("#EXT-X-TARGETDURATION")) {
                pl.targetDuration = parseSeconds(val);
            } else if (tag("#EXT-X-MEDIA-SEQUENCE")) {
                if (!parseU64(val, seq) || seq > UINT64_MAX / 2) return false;
                pl.hasSequence = true;
                for (size_t i = 0; i < pl.segments.size(); ++i) pl.segments[i].seq = seq + i;   // a sor a szegmensek után is állhat
                seq += pl.segments.size();
            } else if (tag("#EXT-X-DISCONTINUITY")) {
                disc = true;
            } else if (tag("#EXT-X-GAP")) {
                gap = true;
            } else if (tag("#EXT-X-ENDLIST")) {
                pl.end = true;
            } else if (tag("#EXT-X-KEY")) {
                encrypted = attribute(val, "METHOD") != "NONE";
            } else if (tag("#EXT-X-MAP")) {
                map = attribute(val, "URI");
                attribute(val, "BYTERANGE", &mapRange);
            } else if (tag("#EXT-X-BYTERANGE")) {
                segRange = true;
            } else if (tag("#EXT-X-STREAM-INF")) {
                var = Variant();
                parseU64(attribute(val, "BANDWIDTH"), var.bandwidth);
                var.codecs = attribute(val, "CODECS");
                var.audioGroup = attribute(val, "AUDIO");
                bool res = false;
                attribute(val, "RESOLUTION", &res);
                var.video = res;
                pendingVariant = true;
                pl.master = true;
            } else if (tag("#EXT-X-MEDIA")) {
                if (attribute(val, "TYPE") == "AUDIO" && pl.audio.size() < kMaxVariants) {
                    AudioRendition r;
                    r.group = attribute(val, "GROUP-ID");
                    r.uri = attribute(val, "URI");
                    r.isDefault = attribute(val, "DEFAULT") == "YES";
                    if (!r.uri.empty()) pl.audio.push_back(std::move(r));
                }
            }
            continue;
        }
        if (pendingVariant) {
            pendingVariant = false;
            var.uri = line;
            if (pl.variants.size() < kMaxVariants) pl.variants.push_back(var);
            continue;
        }
        if (!inf || pl.master) continue;   // EXTINF nélküli cím: nem szegmens
        Segment s;
        s.seq = seq++;
        s.uri = line;
        s.duration = dur;
        s.discontinuity = disc;
        s.gap = gap;
        s.encrypted = encrypted;
        s.byteRange = segRange || mapRange;
        s.map = map;
        s.title = title;
        pl.segments.push_back(std::move(s));
        if (pl.segments.size() > kMaxSegments) pl.segments.pop_front();   // hosszú visszatekerhető lista: az eleje nem kell
        inf = disc = gap = segRange = false;
        dur = 0;
        title.clear();
    }
    if (first || (pl.master ? pl.variants.empty() : pl.segments.empty())) return false;
    out = std::move(pl);
    return true;
}

/** A kodeklista (CODECS) alapján: 0 nem tudjuk lejátszani, 1 van benne ismert hang, 2 nincs megadva. */
inline int audioCodecKnown(const std::string& codecs) {
    if (codecs.empty()) return 2;
    size_t p = 0;
    while (p <= codecs.size()) {
        size_t e = codecs.find(',', p);
        if (e == std::string::npos) e = codecs.size();
        std::string c = codecs.substr(p, e - p);
        p = e + 1;
        c.erase(0, c.find_first_not_of(' ') == std::string::npos ? c.size() : c.find_first_not_of(' '));
        while (!c.empty() && c.back() == ' ') c.pop_back();
        // AAC-LC, HE-AAC, HE-AACv2, MPEG-2 AAC és MP3; az xHE-AAC (mp4a.40.42) és az AC-3 (mp4a.a5) nem
        for (const char* k : { "mp4a.40.2", "mp4a.40.02", "mp4a.40.5", "mp4a.40.05", "mp4a.40.29", "mp4a.40.34", "mp4a.66", "mp4a.67",
                               "mp4a.68", "mp4a.69", "mp4a.6B", "mp4a.6b", "mp3" })
            if (c == k) return 1;
    }
    return 0;
}

inline bool hasVideoCodec(const std::string& codecs) {
    for (const char* k : { "avc1", "avc3", "hvc1", "hev1", "dvh1", "dvhe", "av01", "vp09", "vp8", "mp4v" })
        if (codecs.find(k) != std::string::npos) return true;
    return false;
}

/**
 * A lejátszható változatok címei a próbálás sorrendjében: a csak hangot adók a legnagyobb sávszélességtől lefelé, utána a
 * videósok külön hangsávjai, végül a videós változatok a legkisebbtől (azokból csak a hangot vesszük ki). Üres: egyiket sem.
 */
inline std::vector<std::string> pickVariants(const Playlist& pl) {
    std::vector<const Variant*> audio, video;
    for (const Variant& v : pl.variants) {
        if (audioCodecKnown(v.codecs) == 0) continue;
        (v.video || hasVideoCodec(v.codecs) ? video : audio).push_back(&v);
    }
    std::stable_sort(audio.begin(), audio.end(), [](const Variant* a, const Variant* b) { return a->bandwidth > b->bandwidth; });
    std::stable_sort(video.begin(), video.end(), [](const Variant* a, const Variant* b) { return a->bandwidth < b->bandwidth; });
    std::vector<std::string> out;
    auto add = [&](const std::string& u) { if (std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u); };
    for (const Variant* v : audio) add(v->uri);
    for (int def = 1; def >= 0; --def)
        for (const Variant* v : video)
            for (const AudioRendition& r : pl.audio)
                if (!v->audioGroup.empty() && r.group == v->audioGroup && r.isDefault == (def == 1)) add(r.uri);
    for (const Variant* v : video) add(v->uri);
    return out;
}

// ------------------------------------------------------------------ ID3 (a szegmens elején vagy időzített metaadatként)

/** Az ID3v2-címke teljes mérete a p-nél; 0: nincs ott címke. */
inline size_t id3Size(const uint8_t* p, size_t n) {
    if (n < 10 || std::memcmp(p, "ID3", 3) != 0) return 0;
    if ((p[6] | p[7] | p[8] | p[9]) & 0x80) return 0;
    size_t s = 10 + ((size_t(p[6]) << 21) | (size_t(p[7]) << 14) | (size_t(p[8]) << 7) | p[9]);
    if (p[5] & 0x10) s += 10;   // lábléc
    return s;
}

// ------------------------------------------------------------------ fMP4 / CMAF

/** Az fMP4-hangsáv leírása az EXT-X-MAP fejlécéből. */
struct Mp4Track {
    bool valid = false;
    bool encrypted = false;       // "enca" bejegyzés (DRM)
    uint32_t id = 0;
    uint32_t defaultSize = 0;     // trex: alapértelmezett keretméret
    uint8_t profile = 0;          // ADTS: objektumtípus - 1
    uint8_t freqIndex = 0, channels = 0;
};

inline uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }

struct Box {
    uint32_t type = 0;
    size_t body = 0, end = 0;     // a tartalom kezdete és vége az adatban
};

/** A következő doboz [pos, end)-ben; false: nincs több ép doboz. pos a doboz utánra áll. */
inline bool nextBox(const uint8_t* d, size_t end, size_t& pos, Box& b) {
    if (pos > end || end - pos < 8) return false;
    uint64_t size = be32(d + pos);
    size_t head = 8;
    b.type = be32(d + pos + 4);
    if (size == 1) {
        if (end - pos < 16) return false;
        size = (uint64_t(be32(d + pos + 8)) << 32) | be32(d + pos + 12);
        head = 16;
    } else if (size == 0) {
        size = end - pos;
    }
    if (size < head || size > end - pos) return false;
    b.body = pos + head;
    b.end = pos + static_cast<size_t>(size);
    pos = b.end;
    return true;
}

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return (uint32_t(uint8_t(a)) << 24) | (uint32_t(uint8_t(b)) << 16) | (uint32_t(uint8_t(c)) << 8) | uint8_t(d);
}

/** AudioSpecificConfig -> ADTS-mezők; false: ADTS-ben nem kifejezhető (pl. xHE-AAC, egyedi mintavétel). */
inline bool ascToAdts(const uint8_t* p, size_t n, Mp4Track& t) {
    size_t bit = 0;
    bool ok = true;
    auto get = [&](int k) {
        uint32_t v = 0;
        for (int i = 0; i < k; ++i, ++bit) {
            if (bit / 8 >= n) { ok = false; return 0u; }
            v = (v << 1) | ((p[bit / 8] >> (7 - bit % 8)) & 1u);
        }
        return v;
    };
    auto objectType = [&] { uint32_t o = get(5); if (o == 31) o = 32 + get(6); return o; };
    static constexpr uint32_t kRates[13] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    auto rateIndex = [&] {
        const uint32_t i = get(4);
        if (i != 15) return i;
        const uint32_t hz = get(24);
        for (uint32_t k = 0; k < 13; ++k) if (kRates[k] == hz) return k;
        return 15u;
    };
    uint32_t aot = objectType();
    const uint32_t fi = rateIndex(), ch = get(4);
    if (aot == 5 || aot == 29) {   // kifejezetten jelzett SBR / PS: utána az alap (LC) típusa; a FAAD2 az SBR-t a keretből ismeri fel
        rateIndex();
        aot = objectType();
    }
    if (!ok || aot < 1 || aot > 4 || aot == 3 || fi > 12 || ch < 1 || ch > 7) return false;
    t.profile = static_cast<uint8_t>(aot - 1);
    t.freqIndex = static_cast<uint8_t>(fi);
    t.channels = static_cast<uint8_t>(ch);
    return true;
}

/** AudioSpecificConfig az esds dobozból (a 4 bájtos változat / jelzők után MPEG-4 leírók). */
inline bool esdsToAdts(const uint8_t* p, size_t n, Mp4Track& t) {
    size_t pos = 4;
    auto header = [&](uint8_t& tag, size_t& len) {
        if (pos >= n) return false;
        tag = p[pos++];
        len = 0;
        for (int i = 0; i < 4; ++i) {
            if (pos >= n) return false;
            const uint8_t b = p[pos++];
            len = (len << 7) | (b & 0x7F);
            if (!(b & 0x80)) break;
        }
        return len <= n - pos;
    };
    uint8_t tag;
    size_t len;
    if (!header(tag, len)) return false;
    if (tag == 0x03) {   // ES_Descriptor: azonosító, jelzők, a jelzők szerinti mezők
        if (len < 3) return false;
        const uint8_t fl = p[pos + 2];
        pos += 3;
        if (fl & 0x80) pos += 2;
        if (fl & 0x40) { if (pos >= n) return false; pos += 1 + size_t(p[pos]); }
        if (fl & 0x20) pos += 2;
        if (!header(tag, len)) return false;
    }
    if (tag != 0x04 || len < 13) return false;   // DecoderConfigDescriptor
    const uint8_t object = p[pos];
    if (object != 0x40 && (object < 0x66 || object > 0x68)) return false;
    pos += 13;
    if (!header(tag, len) || tag != 0x05 || len < 2) return false;
    return ascToAdts(p + pos, len, t);
}

/** Az fMP4 fejléce (moov): az első AAC-hangsáv. */
inline Mp4Track parseMp4Init(const uint8_t* d, size_t n) {
    Mp4Track found;
    std::vector<std::pair<uint32_t, uint32_t>> trex;   // (sáv, alapértelmezett keretméret)
    bool encrypted = false;
    size_t p = 0;
    Box moov;
    while (nextBox(d, n, p, moov)) {
        if (moov.type != fourcc('m', 'o', 'o', 'v')) continue;
        size_t q = moov.body;
        Box b;
        while (nextBox(d, moov.end, q, b)) {
            if (b.type == fourcc('m', 'v', 'e', 'x')) {
                size_t r = b.body;
                Box x;
                while (nextBox(d, b.end, r, x))
                    if (x.type == fourcc('t', 'r', 'e', 'x') && x.end - x.body >= 24 && trex.size() < 64)
                        trex.emplace_back(be32(d + x.body + 4), be32(d + x.body + 16));
            }
            if (b.type != fourcc('t', 'r', 'a', 'k') || found.valid) continue;
            Mp4Track t;
            size_t start = b.body, end = b.end;
            Box x;
            for (size_t r = start; nextBox(d, end, r, x);)
                if (x.type == fourcc('t', 'k', 'h', 'd') && x.end - x.body >= 24)
                    t.id = d[x.body] == 1 ? be32(d + x.body + 20) : be32(d + x.body + 12);
            bool path = true;
            for (uint32_t type : { fourcc('m', 'd', 'i', 'a'), fourcc('m', 'i', 'n', 'f'), fourcc('s', 't', 'b', 'l'), fourcc('s', 't', 's', 'd') }) {
                bool hit = false;
                for (size_t r = start; nextBox(d, end, r, x);)
                    if (x.type == type) { start = x.body; end = x.end; hit = true; break; }
                if (!hit) { path = false; break; }
            }
            if (!path || end - start < 8) continue;
            size_t r = start + 8;   // stsd: változat, jelzők, darabszám
            while (nextBox(d, end, r, x)) {
                if (x.type == fourcc('e', 'n', 'c', 'a')) { encrypted = true; continue; }
                if (x.type != fourcc('m', 'p', '4', 'a') || x.end - x.body < 28) continue;
                size_t c = x.body + 28;   // a hangbejegyzés rögzített része
                Box e;
                while (nextBox(d, x.end, c, e))
                    if (e.type == fourcc('e', 's', 'd', 's') && esdsToAdts(d + e.body, e.end - e.body, t)) t.valid = t.id != 0;
                if (t.valid) { found = t; break; }
            }
        }
    }
    for (const auto& x : trex) if (x.first == found.id) found.defaultSize = x.second;
    found.encrypted = encrypted && !found.valid;
    return found;
}

inline void appendAdts(const Mp4Track& t, const uint8_t* frame, size_t n, std::vector<uint8_t>& out) {
    const size_t len = n + 7;
    if (n == 0 || len > 8191) return;
    const uint8_t h[7] = { 0xFF, 0xF1,
                           static_cast<uint8_t>((t.profile << 6) | (t.freqIndex << 2) | (t.channels >> 2)),
                           static_cast<uint8_t>(((t.channels & 3) << 6) | (len >> 11)),
                           static_cast<uint8_t>(len >> 3),
                           static_cast<uint8_t>(((len & 7) << 5) | 0x1F), 0xFC };
    out.insert(out.end(), h, h + 7);
    out.insert(out.end(), frame, frame + n);
}

/** Egy fMP4-szegmens (moof + mdat, akár több) hangkeretei ADTS-ként az out végére. */
inline void mp4SegmentToAdts(const uint8_t* d, size_t n, const Mp4Track& t, std::vector<uint8_t>& out) {
    size_t p = 0, moofStart = 0, seen = 0;
    Box moof;
    while (moofStart = p, nextBox(d, n, p, moof)) {
        if (moof.type != fourcc('m', 'o', 'o', 'f')) continue;
        size_t q = moof.body;
        Box traf;
        while (nextBox(d, moof.end, q, traf)) {
            if (traf.type != fourcc('t', 'r', 'a', 'f')) continue;
            uint32_t defSize = t.defaultSize;
            uint64_t dataPos = moof.end + 8;   // eltolás nélkül: a moof utáni mdat tartalma
            bool ours = false;
            size_t r = traf.body;
            Box x;
            while (nextBox(d, traf.end, r, x)) {
                const uint8_t* b = d + x.body;
                const size_t len = x.end - x.body;
                if (len < 8) continue;
                const uint32_t flags = be32(b) & 0xFFFFFF;
                if (x.type == fourcc('t', 'f', 'h', 'd')) {
                    ours = be32(b + 4) == t.id;
                    size_t o = 8;
                    if (flags & 0x01) o += 8;   // base-data-offset: a szegmens külön fájl, ezért a moof elejétől számolunk
                    if (flags & 0x02) o += 4;
                    if (flags & 0x08) o += 4;
                    if ((flags & 0x10) && o + 4 <= len) defSize = be32(b + o);
                } else if (x.type == fourcc('t', 'r', 'u', 'n') && ours) {
                    const uint32_t count = be32(b + 4);
                    size_t o = 8;
                    if (flags & 0x01) {
                        if (o + 4 > len) break;
                        const int64_t off = static_cast<int64_t>(moofStart) + static_cast<int32_t>(be32(b + o));
                        if (off < 0) break;
                        dataPos = static_cast<uint64_t>(off);
                        o += 4;
                    }
                    if (flags & 0x04) o += 4;
                    const size_t step = ((flags & 0x100) ? 4 : 0) + ((flags & 0x200) ? 4 : 0) + ((flags & 0x400) ? 4 : 0) + ((flags & 0x800) ? 4 : 0);
                    const size_t sizeAt = (flags & 0x100) ? 4 : 0;
                    for (uint32_t i = 0; i < count; ++i) {
                        uint32_t size = defSize;
                        if (step) {
                            if (o + step > len) break;
                            if (flags & 0x200) size = be32(b + o + sizeAt);
                            o += step;
                        }
                        if (size == 0 || dataPos > n || size > n - dataPos) break;   // a 0 méret a darabszámmal végtelen kört is adna
                        // egymásra mutató keretek ellen: a kimenet és a (kimenetet nem adó, túl nagy) keretek száma is korlátos
                        if (out.size() > kMaxSegmentBytes || ++seen > kMaxMp4Frames) return;
                        appendAdts(t, d + dataPos, size, out);
                        dataPos += size;
                    }
                }
            }
        }
    }
}

// ------------------------------------------------------------------ MPEG-TS

/**
 * MPEG-TS szétválasztása: az első program első AAC (ADTS) vagy MPEG-hangsávja, és az időzített ID3-metaadat. Az állapot
 * (a sáv azonosítója, a félbemaradt PES) szegmensről szegmensre megmarad; megszakadásnál reset().
 */
class TsDemux {
public:
    void reset() { *this = TsDemux(); }
    bool unsupported() const { return other_ && audioPid_ < 0; }   // van hang, de nem ismert fajta (pl. AC-3, LATM)
    bool encrypted() const { return encrypted_; }
    StreamFormat format() const { return audioPid_ < 0 ? StreamFormat::Unknown : mpeg_ ? StreamFormat::Mp3 : StreamFormat::Aac; }

    void feed(const uint8_t* d, size_t n, std::vector<uint8_t>& audio, std::vector<std::vector<uint8_t>>& id3) {
        size_t p = 0;
        const uint8_t* lastAudio = nullptr;
        while (n - p >= 188) {
            if (d[p] != 0x47 || (n - p > 188 && d[p + 188] != 0x47)) { ++p; continue; }   // szinkron keresése
            packet(d + p, audio, id3, lastAudio);
            p += 188;
        }
        flushId3(id3);
    }

private:
    void packet(const uint8_t* k, std::vector<uint8_t>& audio, std::vector<std::vector<uint8_t>>& id3, const uint8_t*& lastAudio) {
        if (k[1] & 0x80) return;   // átviteli hiba
        const int pid = ((k[1] & 0x1F) << 8) | k[2];
        const bool start = (k[1] & 0x40) != 0;
        const int scramble = k[3] >> 6, af = (k[3] >> 4) & 3;
        if (!(af & 1)) return;     // nincs tartalom
        size_t o = 4;
        if (af & 2) o += 1 + size_t(k[4]);
        if (o >= 188) return;
        const uint8_t* b = k + o;
        const size_t len = 188 - o;
        if (pid == 0) { section(pat_, b, len, start); return; }
        if (pid == pmtPid_) { section(pmt_, b, len, start); return; }
        if (pid == audioPid_) {
            if (scramble) { encrypted_ = true; return; }
            if (lastAudio && std::memcmp(lastAudio, k, 188) == 0) return;   // a szabvány szerint megismételt csomag
            lastAudio = k;
            payload(aPes_, b, len, start, audio);
        } else if (pid == metaPid_ && !scramble) {
            if (start) flushId3(id3);
            if (meta_.size() < 64 * 1024) payload(mPes_, b, len, start, meta_);
        }
    }
    struct Pes {
        bool active = false;
        size_t need = 0;             // a fejlécből még átugrandó bájtok
        std::vector<uint8_t> head;   // a fejléc eleje (9 bájt), ha a csomag végén kettévágva jön
    };
    static void payload(Pes& s, const uint8_t* b, size_t n, bool start, std::vector<uint8_t>& out) {
        if (start) { s.active = true; s.head.clear(); s.need = 0; }
        if (!s.active) return;       // a PES közepén kapcsolódtunk be
        while (n > 0 && s.head.size() < 9) {
            s.head.push_back(*b++);
            --n;
            if (s.head.size() == 9) {
                if (s.head[0] != 0 || s.head[1] != 0 || s.head[2] != 1) { s.active = false; return; }
                s.need = s.head[8];
            }
        }
        const size_t skip = std::min(n, s.need);
        s.need -= skip;
        out.insert(out.end(), b + skip, b + n);
    }
    void flushId3(std::vector<std::vector<uint8_t>>& id3) {
        if (!meta_.empty() && id3.size() < 16) id3.push_back(meta_);
        meta_.clear();
    }
    /** Táblaszakasz összerakása több csomagból; kész szakasznál feldolgozás. */
    void section(std::vector<uint8_t>& buf, const uint8_t* b, size_t n, bool start) {
        if (start) {
            const size_t ptr = b[0];
            if (1 + ptr >= n) { buf.clear(); return; }
            buf.assign(b + 1 + ptr, b + n);
        } else {
            if (buf.empty() || buf.size() > 4096) return;
            buf.insert(buf.end(), b, b + n);
        }
        if (buf.size() < 3) return;
        const size_t total = 3 + (((buf[1] & 0x0F) << 8) | buf[2]);
        if (buf.size() < total) return;
        if (&buf == &pat_) programs(total);
        else streams(total);
        buf.clear();
    }
    void programs(size_t total) {
        if (pat_[0] != 0x00 || total < 12) return;
        for (size_t i = 8; i + 4 <= total - 4; i += 4) {
            const int number = (pat_[i] << 8) | pat_[i + 1];
            if (number == 0) continue;
            const int pid = ((pat_[i + 2] & 0x1F) << 8) | pat_[i + 3];
            if (pid != pmtPid_) { pmtPid_ = pid; pmt_.clear(); }
            return;
        }
    }
    void streams(size_t total) {
        if (pmt_[0] != 0x02 || total < 16) return;
        int aac = -1, mpeg = -1, meta = -1;
        bool other = false;
        size_t i = 12 + (size_t((pmt_[10] & 0x0F) << 8) | pmt_[11]);
        while (i + 5 <= total - 4) {
            const int type = pmt_[i], pid = ((pmt_[i + 1] & 0x1F) << 8) | pmt_[i + 2];
            if (type == 0x0F && aac < 0) aac = pid;
            else if ((type == 0x03 || type == 0x04) && mpeg < 0) mpeg = pid;
            else if (type == 0x15 && meta < 0) meta = pid;
            else if (type == 0xCF) encrypted_ = true;                              // SAMPLE-AES AAC
            else if (type == 0x11 || type == 0x81 || type == 0x87 || type == 0x06) other = true;
            i += 5 + (size_t((pmt_[i + 3] & 0x0F) << 8) | pmt_[i + 4]);
        }
        const int pid = aac >= 0 ? aac : mpeg;
        if (pid != audioPid_) { audioPid_ = pid; aPes_ = Pes(); }
        mpeg_ = aac < 0;
        metaPid_ = meta;
        other_ = other;
    }
    int pmtPid_ = -1, audioPid_ = -1, metaPid_ = -1;
    bool mpeg_ = false, other_ = false, encrypted_ = false;
    std::vector<uint8_t> pat_, pmt_, meta_;
    Pes aPes_, mPes_;
};

// ------------------------------------------------------------------ szegmens

struct SegmentAudio {
    StreamFormat format = StreamFormat::Unknown;   // Aac (ADTS) vagy Mp3; Unknown: nincs lejátszható hang
    std::vector<uint8_t> bytes;
    std::vector<std::vector<uint8_t>> id3;         // teljes ID3v2-címkék (a „most szól” ezekből is jöhet)
    bool encrypted = false;
    bool unsupported = false;                      // felismert, de nem támogatott hangfajta
};

/** Egy letöltött szegmens hangja. ts: a TS-állapot, track: az fMP4 fejléce (ha van). */
inline SegmentAudio segmentAudio(const std::vector<uint8_t>& seg, TsDemux& ts, const Mp4Track& track) {
    SegmentAudio r;
    size_t p = 0;
    while (const size_t s = id3Size(seg.data() + p, seg.size() - p)) {   // több címke is állhat egymás után
        if (s > seg.size() - p) return r;
        if (r.id3.size() < 16) r.id3.emplace_back(seg.begin() + static_cast<std::ptrdiff_t>(p), seg.begin() + static_cast<std::ptrdiff_t>(p + s));
        p += s;
    }
    const uint8_t* d = seg.data() + p;
    const size_t n = seg.size() - p;
    if (n < 8) return r;
    const uint32_t box = be32(d + 4);
    if (d[0] == 0x47 && (n < 189 || d[188] == 0x47)) {
        ts.feed(d, n, r.bytes, r.id3);
        r.encrypted = ts.encrypted();
        r.unsupported = ts.unsupported();
        if (!r.bytes.empty()) r.format = ts.format();
    } else if (box == fourcc('f', 't', 'y', 'p') || box == fourcc('s', 't', 'y', 'p') || box == fourcc('m', 'o', 'o', 'f') ||
               box == fourcc('s', 'i', 'd', 'x') || box == fourcc('p', 'r', 'f', 't') || box == fourcc('e', 'm', 's', 'g')) {
        const Mp4Track own = track.valid || track.encrypted ? track : parseMp4Init(d, n);   // önmagát leíró szegmens
        r.encrypted = own.encrypted;
        r.unsupported = !own.valid && !own.encrypted;
        if (own.valid) mp4SegmentToAdts(d, n, own, r.bytes);
        if (!r.bytes.empty()) r.format = StreamFormat::Aac;
        return r;
    } else if (d[0] == 0xFF && (d[1] & 0xE0) == 0xE0) {
        if ((d[1] & 0xF6) == 0xF0) r.format = StreamFormat::Aac;                                      // ADTS: layer = 00
        else if (((d[1] >> 1) & 3) != 0 && ((d[1] >> 3) & 3) != 1) r.format = StreamFormat::Mp3;
        if (r.format != StreamFormat::Unknown) r.bytes.assign(d, d + n);
    } else if (d[0] == 0x0B && d[1] == 0x77) {   // AC-3
        r.unsupported = true;
    }
    return r;
}

} // namespace ee_analyzer::radio::hls
