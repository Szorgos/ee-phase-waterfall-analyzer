/**
 * @file lyrics.cpp
 * @brief A dalszöveg értelmezése és betöltése (lásd lyrics.hpp).
 */
#include "lyrics.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>

#include "audio_decoder.hpp"

namespace fs = std::filesystem;

namespace ee_analyzer::lyrics {

namespace {

constexpr size_t kMaxDirEntries = 20000;   // ennél több fájlt nem nézünk végig a kis- és nagybetűs egyezéshez

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/**
 * Szigorú UTF-8-olvasás (túl hosszú kódolás, helyettesítő pár és U+10FFFF fölötti érték sem jó). A hibás bájtok helyén
 * U+FFFD áll; multi: a jó, több bájtos karakterek, bad: a hibás bájtok száma.
 */
std::string repairUtf8(const std::string& s, size_t& multi, size_t& bad) {
    std::string out;
    out.reserve(s.size());
    multi = bad = 0;
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<uint8_t>(s[i]);
        const size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        bool ok = len > 0 && i + len <= s.size();
        uint32_t cp = len <= 1 ? c : c & (0xFFu >> (len + 1));
        for (size_t k = 1; ok && k < len; ++k) {
            const auto n = static_cast<uint8_t>(s[i + k]);
            ok = (n & 0xC0) == 0x80;
            cp = (cp << 6) | (n & 0x3Fu);
        }
        static constexpr uint32_t kMin[5] = { 0, 0, 0x80, 0x800, 0x10000 };
        ok = ok && cp >= kMin[len] && cp <= 0x10FFFF && !(cp >= 0xD800 && cp < 0xE000);
        if (ok) {
            out.append(s, i, len);
            multi += len > 1;
            i += len;
        } else {
            appendUtf8(out, 0xFFFD);
            ++bad;
            ++i;
        }
    }
    return out;
}

std::string fromUtf16(const std::string& raw, bool bigEndian) {
    std::string out;
    auto unit = [&](size_t i) -> uint32_t {
        const auto a = static_cast<uint8_t>(raw[i]), b = static_cast<uint8_t>(raw[i + 1]);
        return bigEndian ? (uint32_t(a) << 8) | b : (uint32_t(b) << 8) | a;
    };
    for (size_t i = 2; i + 1 < raw.size(); i += 2) {
        uint32_t u = unit(i);
        if (u >= 0xD800 && u < 0xE000) {
            const uint32_t lo = u < 0xDC00 && i + 3 < raw.size() ? unit(i + 2) : 0;
            if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
            else u = 0xFFFD;   // pár nélküli fél
        }
        if (u != 0) appendUtf8(out, u);
    }
    return out;
}

/** Windows-1252, a 0x80–0x9F tartomány (0: nincs kiosztva). */
constexpr uint16_t kCp1252High[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178
};

bool oneOf(uint8_t c, const char* set) {
    for (; *set; ++set)
        if (static_cast<uint8_t>(*set) == c) return true;
    return false;
}

/** Magyar szöveg-e Windows-1250-ben: a nem ASCII betűk mind magyarok, és van köztük ő / ű (F5, FB, D5, DB). */
bool looksHungarian1250(const std::string& s) {
    bool longVowel = false;
    for (char ch : s) {
        const auto c = static_cast<uint8_t>(ch);
        if (c < 0x80) continue;
        if (oneOf(c, "\xF5\xFB\xD5\xDB")) longVowel = true;
        else if (!oneOf(c, "\xE1\xE9\xED\xF3\xF6\xFA\xFC\xC1\xC9\xCD\xD3\xD6\xDA\xDC"                      // á é í ó ö ú ü
                           "\x80\x82\x84\x85\x86\x87\x89\x8B\x91\x92\x93\x94\x95\x96\x97\x99\x9B"        // írásjelek
                           "\xA0\xA7\xA9\xAB\xAD\xAE\xB0\xB1\xB4\xB7\xBB")) return false;
    }
    return longVowel;
}

std::string fromSingleByte(const std::string& raw) {
    const bool hu = looksHungarian1250(raw);
    std::string out;
    out.reserve(raw.size() + raw.size() / 8);
    for (char ch : raw) {
        const auto c = static_cast<uint8_t>(ch);
        uint32_t cp = c;
        if (c >= 0x80 && c < 0xA0) cp = kCp1252High[c - 0x80] ? kCp1252High[c - 0x80] : 0xFFFD;
        // a két kódlap az itt előforduló betűk közül csak ebben a négyben tér el
        else if (hu && c == 0xF5) cp = 0x151;
        else if (hu && c == 0xFB) cp = 0x171;
        else if (hu && c == 0xD5) cp = 0x150;
        else if (hu && c == 0xDB) cp = 0x170;
        appendUtf8(out, cp);
    }
    return out;
}

bool digit(char c) { return c >= '0' && c <= '9'; }

/**
 * Időbélyeg a p helyen, a nyitó jel után, a záró jelig (']' vagy '>'): perc:mp, perc:mp.tört, perc:mp:század,
 * óra:perc:mp.tört. Siker esetén p a záró jel utáni hely.
 */
bool parseStamp(const std::string& s, size_t& p, char close, double& t) {
    size_t i = p;
    long part[3] = {};
    int parts = 0;
    size_t lastDigits = 0;
    auto skipSpaces = [&] { while (i < s.size() && s[i] == ' ') ++i; };
    skipSpaces();
    for (;;) {
        const size_t from = i;
        long v = 0;
        while (i < s.size() && digit(s[i]) && i - from < 4) v = v * 10 + (s[i++] - '0');
        if (i == from || parts == 3) return false;
        lastDigits = i - from;
        part[parts++] = v;
        if (i < s.size() && s[i] == ':') { ++i; continue; }
        break;
    }
    if (parts < 2) return false;
    double frac = 0.0;
    bool hasFrac = false;
    if (i < s.size() && (s[i] == '.' || s[i] == ',')) {
        ++i;
        double unit = 0.1;
        const size_t from = i;
        while (i < s.size() && digit(s[i])) { frac += (s[i++] - '0') * unit; unit *= 0.1; }
        hasFrac = i > from;
    }
    skipSpaces();
    if (i >= s.size() || s[i] != close) return false;
    if (parts == 3 && !hasFrac && lastDigits == 2) {                 // perc:mp:század
        if (part[1] > 59) return false;
        t = part[0] * 60.0 + part[1] + part[2] / 100.0;
    } else if (parts == 3) {                                         // óra:perc:mp(.tört)
        if (part[1] > 59 || part[2] > 59) return false;
        t = part[0] * 3600.0 + part[1] * 60.0 + part[2] + frac;
    } else {
        if (part[1] > 59) return false;
        t = part[0] * 60.0 + part[1] + frac;
    }
    p = i + 1;
    return true;
}

/** LRC-fejléc-e a sor ("[ar:…]"), és ha igen, a kulcs (kisbetűvel) és az érték. */
bool parseHeader(const std::string& s, std::string& key, std::string& value) {
    if (s.size() < 4 || s.front() != '[' || s.back() != ']') return false;
    const size_t colon = s.find(':');
    if (colon == std::string::npos || colon < 2) return false;
    key.clear();
    for (size_t i = 1; i < colon; ++i) key += static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    static const char* const kKeys[] = { "ar", "ti", "al", "au", "by", "offset", "length", "re", "ve", "tool", "lr",
                                         "la", "id", "kana", "encoding", "total", "hash", "sign", "qq", "#" };
    if (std::none_of(std::begin(kKeys), std::end(kKeys), [&](const char* k) { return key == k; })) return false;
    value = s.substr(colon + 1, s.size() - colon - 2);
    return true;
}

/** Szóközök rendezése, vezérlőkarakterek nélkül, legfeljebb kMaxLineChars karakter. */
std::string cleanText(const std::string& s) {
    std::string out;
    size_t chars = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<uint8_t>(s[i]);
        if ((c & 0xC0) != 0x80 && ++chars > kMaxLineChars) break;
        if (c <= 0x20 || c == 0x7F) {
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else out += static_cast<char>(c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

/** A szövegen belüli szavankénti idők ("<00:12.34>", illetve "[00:12.34]") kivétele. */
std::string stripWordStamps(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '<' || s[i] == '[') {
            size_t p = i + 1;
            double t = 0.0;
            if (parseStamp(s, p, s[i] == '<' ? '>' : ']', t)) { i = p; continue; }
        }
        out += s[i++];
    }
    return out;
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' || s[i] == '\n') {
            if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ++i;
            v.push_back(std::move(cur));
            cur.clear();
        } else cur += s[i];
    }
    if (!cur.empty()) v.push_back(std::move(cur));
    for (std::string& l : v) {
        size_t a = 0, b = l.size();
        while (a < b && static_cast<uint8_t>(l[a]) <= 0x20) ++a;
        while (b > a && static_cast<uint8_t>(l[b - 1]) <= 0x20) --b;
        l = l.substr(a, b - a);
    }
    return v;
}

/** A sor eleji időbélyegek; rest: az utánuk álló szöveg. A hibás (számmal kezdődő) időbélyeg kimarad. */
std::vector<double> leadingStamps(const std::string& l, std::string& rest) {
    std::vector<double> times;
    size_t p = 0;
    while (p < l.size() && l[p] == '[') {
        size_t q = p + 1;
        double t = 0.0;
        if (parseStamp(l, q, ']', t)) times.push_back(t);
        else {
            const size_t close = l.find(']', p);
            const std::string inner = close == std::string::npos ? std::string() : l.substr(p + 1, close - p - 1);
            if (inner.empty() || !digit(inner[0]) || inner.find(':') == std::string::npos) break;
            q = close + 1;
        }
        while (q < l.size() && l[q] == ' ') ++q;
        p = q;
    }
    rest = l.substr(p);
    return times;
}

fs::path fromU8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string toU8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string asciiLower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool readText(const fs::path& p, std::string& out) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec) || ec) return false;
    const auto size = fs::file_size(p, ec);
    if (ec || size == 0 || size > kMaxBytes) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::string raw(static_cast<size_t>(size), '\0');
    f.read(raw.data(), static_cast<std::streamsize>(raw.size()));
    raw.resize(static_cast<size_t>(f.gcount()));
    return toUtf8(raw, out);
}

/** A hangfájl melletti "<alap><ext>": előbb a pontos név, utána a kis- és nagybetű megkülönböztetése nélkül. */
bool readSidecar(const std::string& stem, const char* ext, std::string& out) {
    const fs::path exact = fromU8(stem + ext);
    std::error_code ec;
    if (fs::exists(exact, ec) && !ec) return readText(exact, out);
    const std::string want = asciiLower(toU8(exact.filename()));
    fs::directory_iterator it(exact.parent_path(), fs::directory_options::skip_permission_denied, ec), end;
    for (size_t n = 0; !ec && it != end && n < kMaxDirEntries; ++n) {
        if (asciiLower(toU8(it->path().filename())) == want) return readText(it->path(), out);
        it.increment(ec);
    }
    return false;
}

} // namespace

bool toUtf8(const std::string& raw, std::string& out) {
    out.clear();
    if (raw.size() >= 2) {
        const auto a = static_cast<uint8_t>(raw[0]), b = static_cast<uint8_t>(raw[1]);
        if ((a == 0xFF && b == 0xFE) || (a == 0xFE && b == 0xFF)) {
            out = fromUtf16(raw, a == 0xFE);
            return true;
        }
    }
    if (raw.find('\0') != std::string::npos) return false;
    const std::string body = raw.rfind("\xEF\xBB\xBF", 0) == 0 ? raw.substr(3) : raw;
    // Egy-egy sérült bájt miatt egy UTF-8 szöveg nem lesz egybájtos: az dönt, amelyikből több van
    size_t multi = 0, bad = 0;
    std::string repaired = repairUtf8(body, multi, bad);
    out = bad == 0 || multi > bad ? std::move(repaired) : fromSingleByte(body);
    return true;
}

Document parse(const std::string& utf8) {
    Document d;
    std::vector<Line> timed;
    std::vector<std::string> plain;
    double offset = 0.0;
    size_t extra = 0;   // a sorhoz csatolt, időbélyeg nélküli sorok (a korláthoz)
    size_t group = 0;   // a legutóbbi szövegsor példányai (több időbélyeg: több példány)
    size_t bytes = 0;   // a kibontott szöveg: egy ismételt sor minden időbélyeggel újra számít
    for (const std::string& l : splitLines(utf8)) {
        if (plain.size() >= kMaxLines || timed.size() + extra >= kMaxLines) break;
        std::string key, value;
        if (parseHeader(l, key, value)) {
            if (key == "offset") {
                char* end = nullptr;
                const double ms = std::strtod(value.c_str(), &end);
                if (end != value.c_str() && ms > -600000.0 && ms < 600000.0) offset = ms / 1000.0;
            }
            continue;
        }
        std::string rest;
        const std::vector<double> times = leadingStamps(l, rest);
        const std::string text = cleanText(stripWordStamps(rest));
        plain.push_back(text);
        if (!times.empty()) {
            group = std::min(times.size(), kMaxLines - timed.size());
            bytes += text.size() * group;
            if (bytes > kMaxExpandedBytes) return {};
            for (size_t i = 0; i < group; ++i) timed.push_back({ times[i], text });
        } else if (!text.empty()) {
            // időbélyeg nélküli sor egy időzített szövegben: az előző sorhoz tartozik (pl. fordítás vagy tördelés), annak
            // minden példányához
            if (timed.empty()) {
                timed.push_back({ 0.0, text });
                group = 1;
                bytes += text.size();
            } else {
                bytes += (text.size() + 1) * group;
                if (bytes > kMaxExpandedBytes) return {};
                for (size_t i = timed.size() - group; i < timed.size(); ++i)
                    timed[i].text += (timed[i].text.empty() ? "" : "\n") + text;
                extra += group;
            }
        }
    }
    if (isTimed(utf8)) {
        d.synced = true;
        std::stable_sort(timed.begin(), timed.end(), [](const Line& a, const Line& b) { return a.t < b.t; });
        for (Line& l : timed) {
            if (!d.lines.empty() && l.t - d.lines.back().t < 0.0005) {   // azonos idő: egy egység (eredeti + fordítás)
                Line& prev = d.lines.back();
                if (l.text.empty() || l.text == prev.text) continue;
                prev.text += (prev.text.empty() ? "" : "\n") + l.text;
            } else d.lines.push_back(std::move(l));
        }
        // [offset:+x]: a szöveg x ms-mal korábban jelenik meg
        for (Line& l : d.lines) l.t = std::max(0.0, l.t - offset);
        // csupa üres sor nem szöveg
        if (std::all_of(d.lines.begin(), d.lines.end(), [](const Line& l) { return l.text.empty(); })) d.lines.clear();
        return d;
    }
    while (!plain.empty() && plain.back().empty()) plain.pop_back();
    size_t first = 0;
    while (first < plain.size() && plain[first].empty()) ++first;
    size_t plainBytes = 0;
    for (size_t i = first; i < plain.size(); ++i) plainBytes += plain[i].size();
    if (plainBytes > kMaxExpandedBytes) return {};
    for (size_t i = first; i < plain.size(); ++i) d.lines.push_back({ 0.0, std::move(plain[i]) });
    return d;
}

bool isTimed(const std::string& utf8) {
    bool have = false;
    double first = 0.0;
    for (const std::string& l : splitLines(utf8)) {
        std::string rest;
        for (double t : leadingStamps(l, rest)) {
            if (!have) { have = true; first = t; }
            else if (t != first) return true;
        }
    }
    return false;
}

std::string sidecarStem(const std::string& audioPath) {
    // Virtuális szám ("<iso>#3", "<cue>#3"): a nagy fájl szövege az egész lemezé lenne. Ide jöhet később a számonkénti
    // névminta; a többi részt nem kell módosítani.
    const size_t hash = audioPath.rfind('#');
    if (hash != std::string::npos && hash + 1 < audioPath.size() &&
        std::all_of(audioPath.begin() + static_cast<std::ptrdiff_t>(hash) + 1, audioPath.end(), digit)) return {};
    const size_t slash = audioPath.find_last_of("/\\");
    const size_t dot = audioPath.find_last_of('.');
    if (dot == std::string::npos || dot == 0 || (slash != std::string::npos && dot <= slash + 1)) return {};
    return audioPath.substr(0, dot);
}

Document load(const std::string& audioPath) {
    const std::string stem = sidecarStem(audioPath);
    if (stem.empty()) return {};
    auto make = [](const std::string& text, const char* source) {
        Document d = parse(text);
        if (!d.empty()) d.source = source;
        return d;
    };
    std::string text;
    Document lrc;
    if (readSidecar(stem, ".lrc", text)) {
        lrc = make(text, "lrc");
        if (lrc.synced && !lrc.empty()) return lrc;
    }
    Document tag;
    if (auto dec = player::openDecoder(audioPath, nullptr, /*probe=*/true)) {
        for (const std::string* raw : { &dec->tags().lyricsSynced, &dec->tags().lyrics }) {
            if (raw->empty() || raw->size() > kMaxBytes || !toUtf8(*raw, text)) continue;
            Document d = make(text, "tag");
            if (d.empty()) continue;
            if (d.synced) return d;
            if (tag.empty()) tag = std::move(d);
        }
    }
    if (!lrc.empty()) return lrc;
    if (!tag.empty()) return tag;
    if (readSidecar(stem, ".txt", text)) return make(text, "txt");
    return {};
}

std::string toJson(const std::string& id, const Document& d) {
    std::string s = "{\"type\":\"media_lyrics\",\"id\":\"" + media::jsonEscape(id) + "\",\"source\":\"" + d.source +
                    "\",\"synced\":" + (d.synced ? "true" : "false") + ",\"lines\":[";
    for (size_t i = 0; i < d.lines.size(); ++i) {
        s += i ? ",{" : "{";
        if (d.synced) {
            char b[40];
            std::snprintf(b, sizeof(b), "\"t\":%.3f,", d.lines[i].t);
            s += b;
        }
        s += "\"text\":\"" + media::jsonEscape(d.lines[i].text) + "\"}";
    }
    return s + "]}";
}

// ---------------------------------------------------------------- LyricsService

LyricsService::LyricsService(Loader loader) : s_(std::make_shared<State>()) {
    std::thread([s = s_, load = std::move(loader)] { run(*s, load); }).detach();
}

LyricsService::~LyricsService() {
    std::unique_lock<std::mutex> lk(s_->m);
    s_->quit = true;
    s_->cv.notify_all();
    // Rendes esetben a szál azonnal végez. Ha épp egy nem válaszoló hálózati meghajtóra vár, a kilépés nem várja meg:
    // a szál csak a közös állapotot használja, amelyet a saját hivatkozása tart életben.
    s_->cv.wait_for(lk, kQuitWait, [this] { return s_->ended; });
}

void LyricsService::annotate(media::Info& m) {
    m.lyricsId.clear();
    if (!m.available || m.live || m.path.empty()) return;
    std::lock_guard<std::mutex> lk(s_->m);
    const bool restarted = m.path == s_->path && m.position + 2.0 < s_->pos && m.position < 2.0;
    s_->pos = m.position;
    if (m.path != s_->path) {
        s_->path = m.path;
        s_->curId.clear();
        s_->pending = true;
        s_->cv.notify_all();
    } else if (restarted) {       // a régi szöveg az új betöltéséig megmarad (nem villan)
        s_->pending = true;
        s_->cv.notify_all();
    }
    m.lyricsId = s_->curId;
}

std::string LyricsService::reply(const std::string& id) const {
    std::lock_guard<std::mutex> lk(s_->m);
    for (const Entry& e : s_->done)
        if (!id.empty() && e.id == id) return e.json;
    return "{\"type\":\"media_lyrics\",\"id\":\"" + media::jsonEscape(id) + "\"}";
}

void LyricsService::run(State& s, const Loader& load) {
    std::unique_lock<std::mutex> lk(s.m);
    while (!s.quit) {
        s.cv.wait(lk, [&s] { return s.quit || s.pending; });
        if (s.quit) break;
        s.pending = false;
        const std::string path = s.path;
        lk.unlock();
        std::string id, json;
        try {
            const Document d = load(path);
            if (!d.empty()) {
                id = media::hashId(path + '\n' + toJson({}, d));   // más tartalom: más azonosító, a felület újra lekéri
                json = toJson(id, d);
            }
        } catch (const std::exception&) {   // pl. nem ábrázolható fájlnév, elfogyott memória: nincs szöveg
            id.clear();
        }
        lk.lock();
        if (path != s.path) continue;       // közben más szám szól; annak a kérése már be van jegyezve
        s.curId = id;
        if (!id.empty() && std::none_of(s.done.begin(), s.done.end(), [&](const Entry& e) { return e.id == id; })) {
            s.done.push_front({ id, std::move(json) });
            if (s.done.size() > 3) s.done.pop_back();
        }
    }
    s.ended = true;
    s.cv.notify_all();
}
} // namespace ee_analyzer::lyrics
