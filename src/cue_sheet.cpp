/**
 * @file cue_sheet.cpp
 * @brief Egy fájlba mentett lemez (CUE) számai (lásd cue_sheet.hpp).
 */
#include "cue_sheet.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace ee_analyzer::cue {

namespace {

std::string utf8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path fromUtf8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string upper(std::string s) {
    for (char& c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

/** A név két része: a tő és a kisbetűs kiterjesztés (pont nélkül). */
void splitName(const std::string& name, std::string& stem, std::string& ext) {
    const size_t slash = name.find_last_of("/\\");
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        stem = name;
        ext.clear();
        return;
    }
    stem = name.substr(0, dot);
    ext = lower(name.substr(dot + 1));
}

std::string extOf(const std::string& name) {
    std::string s, e;
    splitName(name, s, e);
    return e;
}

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

bool validUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t len = c < 0x80 ? 1 : c >= 0xC2 && c <= 0xDF ? 2 : (c >> 4) == 14 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        if (len == 0 || i + len > s.size()) return false;
        for (size_t k = 1; k < len; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        // túlhosszú alak (E0, F0), helyettesítő kódpont (ED) és U+10FFFF fölötti érték (F4): a második bájt dönti el
        if (len > 2) {
            const unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if ((c == 0xE0 && c2 < 0xA0) || (c == 0xED && c2 > 0x9F) || (c == 0xF0 && c2 < 0x90) || (c == 0xF4 && c2 > 0x8F)) return false;
        }
        i += len;
    }
    return true;
}

/** A Windows-1252 0x80–0x9F tartománya (0: nincs kiosztva). */
constexpr uint16_t k1252[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };

/**
 * Magyar szöveg-e Windows-1250-ben: a betűtartományban (0xC0-tól) csak magyar ékezetes betű áll, és van köztük ő / ű.
 * E négy bájt a Windows-1252-ben õ, û, Õ, Û; a többi magyar betű a két kódlapban azonos.
 */
bool looksHungarian1250(const std::string& s) {
    bool own = false;
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0xC0) continue;
        switch (c) {
            case 0xD5: case 0xDB: case 0xF5: case 0xFB: own = true; break;
            case 0xC1: case 0xC9: case 0xCD: case 0xD3: case 0xD6: case 0xDA: case 0xDC:
            case 0xE1: case 0xE9: case 0xED: case 0xF3: case 0xF6: case 0xFA: case 0xFC: break;
            default: return false;
        }
    }
    return own;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

/** Az első szó levágása; rest: a maradék, szóközök nélkül az elején. */
std::string takeWord(const std::string& s, std::string& rest) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
    size_t b = a;
    while (b < s.size() && s[b] != ' ' && s[b] != '\t') ++b;
    const std::string w = s.substr(a, b - a);   // a rest lehet maga az s is
    rest = trim(s.substr(b));
    return w;
}

/** Idézőjeles vagy anélküli érték; after: ami az idézőjel után áll (idézőjel nélkül üres). */
std::string value(const std::string& s, std::string* after = nullptr) {
    if (after) after->clear();
    if (s.empty() || s.front() != '"') return s;
    const size_t end = s.rfind('"');
    if (end == 0) return trim(s.substr(1));   // lezáratlan idézőjel
    if (after) *after = trim(s.substr(end + 1));
    return trim(s.substr(1, end - 1));
}

/** Cím, előadó, műfaj: legfeljebb kMaxText bájt, egész UTF-8 betűnél vágva (a szöveg minden számnál külön példány). */
std::string text(const std::string& s) {
    std::string v = value(s);
    if (v.size() > kMaxText) {
        size_t n = kMaxText;
        while (n > 0 && (static_cast<unsigned char>(v[n]) & 0xC0) == 0x80) --n;
        v.resize(n);
    }
    return v;
}

bool parseNumber(const std::string& s, uint32_t& out, size_t maxDigits) {
    if (s.empty() || s.size() > maxDigits) return false;
    uint32_t v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10u + static_cast<uint32_t>(c - '0');
    }
    out = v;
    return true;
}

/** "mm:ss:ff" -> CUE-kocka. */
bool parseTime(const std::string& s, uint64_t& out) {
    const size_t a = s.find(':');
    const size_t b = a == std::string::npos ? a : s.find(':', a + 1);
    if (b == std::string::npos) return false;
    uint32_t mm = 0, ss = 0, ff = 0;
    if (!parseNumber(s.substr(0, a), mm, 5) || !parseNumber(s.substr(a + 1, b - a - 1), ss, 2) ||
        !parseNumber(s.substr(b + 1), ff, 2) || ss > 59 || ff > 74)
        return false;
    out = (static_cast<uint64_t>(mm) * 60 + ss) * kFramesPerSecond + ff;
    return true;
}

/** Évszám: az első négyjegyű szám ("1999", "1999-05-01", "05/1999"); 0: nincs. */
int yearOf(const std::string& s) {
    int run = 0, v = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            v = run < 5 ? v * 10 + (s[i] - '0') : v;
            ++run;
        } else {
            if (run == 4 && v > 0) return v;
            run = v = 0;
        }
    }
    return 0;
}

bool isAudioName(const std::string& name) {
    return extOf(name) != "iso" && player::isSupportedFile(name);
}

/** Azonos nevű, eltérő kiterjesztésű fájlok közül a veszteségmentes nyer. */
int extRank(const std::string& ext) {
    static const char* const order[] = { "flac", "wv", "wav", "aiff", "aif", "aifc", "alac", "caf", "m4a", "dsf", "dff" };
    int i = 0;
    for (const char* e : order) {
        if (ext == e) return i;
        ++i;
    }
    return i;
}

std::vector<DirEntry> listDir(const fs::path& dir, DirCache* cache) {
    if (cache)
        if (auto it = cache->find(utf8(dir)); it != cache->end()) return it->second;
    std::vector<DirEntry> out;
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
    while (!ec && it != end) {
        std::error_code st;
        const std::string name = utf8(it->path().filename());
        if (!name.empty() && name[0] != '.') {
            if (it->is_directory(st) && !st) out.push_back({ name, true });
            else if (isAudioName(name) && it->is_regular_file(st) && !st) out.push_back({ name, false });
        }
        it.increment(ec);
    }
    std::sort(out.begin(), out.end(), [](const DirEntry& a, const DirEntry& b) { return a.name < b.name; });
    if (cache) (*cache)[utf8(dir)] = out;
    return out;
}

/** A name fájl a listában; üres: nincs. */
std::string findName(const std::vector<DirEntry>& list, const std::string& name, Match& match) {
    match = Match::None;
    if (name.empty()) return {};
    if (isAudioName(name)) {
        for (const auto& e : list) if (!e.dir && e.name == name) { match = Match::Exact; return e.name; }
        const std::string l = lower(name);
        for (const auto& e : list) if (!e.dir && lower(e.name) == l) { match = Match::Case; return e.name; }
    }
    std::string stem, ext, best;
    splitName(name, stem, ext);
    stem = lower(stem);
    int rank = 1000;
    for (const auto& e : list) {
        std::string es, ee;
        if (e.dir) continue;
        splitName(e.name, es, ee);
        if (lower(es) == stem && extRank(ee) < rank) { rank = extRank(ee); best = e.name; }
    }
    if (!best.empty()) match = Match::Extension;
    return best;
}

bool readBytes(const std::string& path, std::string& out) {
    std::ifstream f(fromUtf8(path), std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    if (size <= 0 || static_cast<uint64_t>(size) > kMaxBytes) return false;
    f.seekg(0);
    out.resize(static_cast<size_t>(size));
    return static_cast<bool>(f.read(out.data(), size));
}

/** A megnyitott lemez: egy CUE egy hangfájlja és a közös dekóder. A szomszédos számok ezt adják tovább egymásnak. */
struct Disc {
    std::string base;                                // a virtuális útvonal alapja
    std::string audioPath;
    Sheet sheet;
    std::vector<Piece> list;
    std::unique_ptr<player::AudioDecoder> dec;
    uint64_t pos = 0;                                // a dekóder helye (kToEnd: nem ismert)
};

/** A virtuális útvonalhoz a CUE, a hangfájl és a számok; index: a kért szám helye a listában. */
bool locate(const std::string& path, Disc& d, size_t& index, std::string* error) {
    const auto fail = [&](const char* why) { if (error) *error = why; return false; };
    uint32_t n = 0;
    if (!splitPath(path, d.base, n)) return fail("Hibás CUE-útvonal.");
    const auto pick = [&](size_t file) {
        d.list = pieces(d.sheet, file);
        for (size_t i = 0; i < d.list.size(); ++i)
            if (d.list[i].n == n) { index = i; return true; }
        return false;
    };
    if (!isCueFileName(d.base)) {
        // Ágyazott CUESHEET: a hangfájl maga az alap, a FILE sor neve nem számít
        auto dec = player::openDecoder(d.base, error, true);
        if (!dec) return false;
        if (!parse(dec->tags().cueSheet, d.sheet) || d.sheet.files.size() > 1 || !pick(0)) return fail("A CUESHEET címke hibás.");
        d.audioPath = d.base;
        return true;
    }
    if (!readSheet(d.base, d.sheet)) return fail("A CUE fájl nem olvasható vagy hibás.");
    for (size_t f = 0; f < d.sheet.files.size(); ++f) {
        if (!pick(f)) continue;
        Match m = Match::None;
        d.audioPath = findAudio(d.base, d.sheet.files[f], d.sheet.files.size() == 1, m);
        return d.audioPath.empty() ? fail("A CUE hangfájlja nem található.") : true;
    }
    return fail("Nincs ilyen szám a CUE-ban.");
}

/** A lemez egyik száma: a közös dekóder [start, start + len) szakasza. */
class TrackDecoder final : public player::AudioDecoder {
public:
    TrackDecoder(std::shared_ptr<Disc> disc, size_t index) : disc_(std::move(disc)), index_(index) {
        const Piece& p = disc_->list[index_];
        const uint32_t rate = disc_->dec->sampleRate();
        const uint64_t total = disc_->dec->totalFrames();
        start_ = toAudioFrame(p.start, rate);
        uint64_t end = p.end == kToEnd ? kToEnd : toAudioFrame(p.end, rate);
        if (total > 0) end = std::min(end, total);
        len_ = end == kToEnd ? kToEnd : end > start_ ? end - start_ : 0;
        makeTags(p);
    }

    uint32_t sampleRate() const override { return disc_->dec->sampleRate(); }
    uint32_t channels() const override { return disc_->dec->channels(); }
    uint64_t totalFrames() const override { return len_ == kToEnd ? 0 : len_; }
    uint32_t bitsPerSample() const override { return disc_->dec->bitsPerSample(); }
    uint32_t dsdSampleRate() const override { return disc_->dec->dsdSampleRate(); }

    size_t read(float* out, size_t frames) override {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(frames, len_ - pos_));
        // A közös dekódert közben a következő szám is vihette (előretöltés); ha nem itt áll, vissza kell állítani
        if (want == 0 || !align()) return 0;
        const size_t got = disc_->dec->read(out, want);
        pos_ += got;
        disc_->pos += got;
        return got;
    }

    bool seek(uint64_t frame) override {
        // A kerekítés miatt a lejátszó a szám végén egy kerettel túl is kérhet (átalakított mintavétel): az a szám vége
        frame = std::min(frame, len_);
        pos_ = frame;
        return frame == len_ || align();
    }

    std::unique_ptr<player::AudioDecoder> openNext(const std::string& path) override {
        std::string base;
        uint32_t n = 0;
        if (index_ + 1 >= disc_->list.size() || !splitPath(path, base, n) || base != disc_->base ||
            disc_->list[index_ + 1].n != n || disc_->list[index_ + 1].start != disc_->list[index_].end)
            return nullptr;
        return std::make_unique<TrackDecoder>(disc_, index_ + 1);
    }

private:
    bool align() {
        const uint64_t want = start_ + pos_;
        if (disc_->pos == want) return true;
        disc_->pos = disc_->dec->seek(want) ? want : kToEnd;
        return disc_->pos == want;
    }

    void makeTags(const Piece& p) {
        const Sheet& s = disc_->sheet;
        tags_ = disc_->dec->tags();
        const std::string fileArtist = tags_.artist;
        const float fileGain = std::isnan(tags_.rgAlbumGain) ? tags_.rgTrackGain : tags_.rgAlbumGain;
        const float filePeak = std::isnan(tags_.rgAlbumPeak) ? tags_.rgTrackPeak : tags_.rgAlbumPeak;
        tags_.cueSheet.clear();
        tags_.title = p.title;
        tags_.artist = !p.performer.empty() ? p.performer : !s.performer.empty() ? s.performer : fileArtist;
        if (!s.performer.empty()) tags_.albumArtist = s.performer;
        if (!s.title.empty()) tags_.album = s.title;
        if (s.year) tags_.year = s.year;
        if (s.disc) tags_.disc = s.disc;
        if (!s.genre.empty()) tags_.genre = s.genre;
        tags_.track = p.number;
        // A nagy fájl saját értéke az egész lemezé, ezért albumértékként érvényes, a számé csak a CUE-ból jöhet
        tags_.rgTrackGain = p.rgGain;
        // Csúcs nélkül megadott erősítésnél a nagyobb egység csúcsa érvényes: annál a szám sem lehet hangosabb
        tags_.rgAlbumGain = std::isnan(s.rgGain) ? fileGain : s.rgGain;
        tags_.rgAlbumPeak = std::isnan(s.rgPeak) ? filePeak : s.rgPeak;
        tags_.rgTrackPeak = std::isnan(p.rgPeak) ? tags_.rgAlbumPeak : p.rgPeak;
    }

    std::shared_ptr<Disc> disc_;
    size_t index_;
    uint64_t start_ = 0, len_ = 0, pos_ = 0;
};

/** A nyers DSD-forrás egyik száma (bájtban, csatornánként). */
class RawTrack final : public dsd::DsdRawSource {
public:
    RawTrack(std::unique_ptr<dsd::DsdRawSource> src, const Piece& p) : src_(std::move(src)), info_(src_->info()) {
        const uint32_t byteRate = info_.dsdSampleRate / 8;
        // páros bájthatár: egy DoP-keret csatornánként két DSD-bájt
        start_ = toAudioFrame(p.start, byteRate) & ~uint64_t(1);
        const uint64_t total = src_->totalChannelBytes();
        const uint64_t end = p.end == kToEnd ? total : std::min(total, toAudioFrame(p.end, byteRate) & ~uint64_t(1));
        len_ = end > start_ ? end - start_ : 0;
        info_.sampleCount = len_ * 8;
    }
    bool begin() { return seekByte(0); }
    const dsd::DsdFileInfo& info() const override { return info_; }
    uint64_t totalChannelBytes() const override { return len_; }
    size_t read(uint8_t* dst, size_t channelBytes) override {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(channelBytes, len_ - pos_));
        const size_t got = want ? src_->read(dst, want) : 0;
        pos_ += got;
        return got;
    }
    bool seekByte(uint64_t offset) override {
        offset = std::min(offset, len_);
        if (!src_->seekByte(start_ + offset)) return false;
        pos_ = offset;
        return true;
    }

private:
    std::unique_ptr<dsd::DsdRawSource> src_;
    dsd::DsdFileInfo info_;
    uint64_t start_ = 0, len_ = 0, pos_ = 0;
};

} // namespace

bool toUtf8(const std::string& raw, std::string& out) {
    out.clear();
    const auto at = [&](size_t i) { return static_cast<unsigned char>(raw[i]); };
    if (raw.size() >= 2 && ((at(0) == 0xFF && at(1) == 0xFE) || (at(0) == 0xFE && at(1) == 0xFF))) {
        const bool big = at(0) == 0xFE;
        const auto unit = [&](size_t i) -> uint32_t {
            return big ? (uint32_t(at(i)) << 8 | at(i + 1)) : (uint32_t(at(i + 1)) << 8 | at(i));
        };
        for (size_t i = 2; i + 1 < raw.size(); i += 2) {
            uint32_t u = unit(i);
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < raw.size()) {
                const uint32_t lo = unit(i + 2);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
            }
            appendUtf8(out, u >= 0xD800 && u < 0xE000 ? 0xFFFDu : u);
        }
    } else {
        const bool bom = raw.size() >= 3 && at(0) == 0xEF && at(1) == 0xBB && at(2) == 0xBF;
        const std::string body = bom ? raw.substr(3) : raw;
        if (validUtf8(body)) {
            out = body;
        } else {
            const bool hu = looksHungarian1250(body);
            for (const char ch : body) {
                const unsigned char c = static_cast<unsigned char>(ch);
                uint32_t cp = c >= 0x80 && c < 0xA0 ? k1252[c - 0x80] : c;
                if (c >= 0x80 && cp == 0) cp = 0xFFFD;
                if (hu) cp = c == 0xD5 ? 0x150 : c == 0xDB ? 0x170 : c == 0xF5 ? 0x151 : c == 0xFB ? 0x171 : cp;
                appendUtf8(out, cp);
            }
        }
    }
    return !out.empty() && out.find('\0') == std::string::npos;
}

bool parse(const std::string& raw, Sheet& s) {
    s = Sheet{};
    std::string body;
    if (raw.empty() || raw.size() > kMaxBytes || !toUtf8(raw, body)) return false;
    size_t curFile = 0;
    bool haveFile = false;
    for (size_t pos = 0; pos < body.size();) {
        size_t eol = body.find_first_of("\r\n", pos);
        if (eol == std::string::npos) eol = body.size();
        std::string rest;
        const std::string cmd = upper(takeWord(body.substr(pos, eol - pos), rest));
        pos = eol + 1;
        SheetTrack* t = s.tracks.empty() ? nullptr : &s.tracks.back();
        if (cmd == "FILE") {
            if (s.files.size() >= kMaxTracks) return false;
            std::string name = value(rest);
            if (!rest.empty() && rest.front() != '"') {   // idézőjel nélkül az utolsó szó a típus (WAVE, MP3…)
                const size_t sp = name.find_last_of(" \t");
                if (sp != std::string::npos) name = trim(name.substr(0, sp));
            }
            s.files.push_back(name);
            curFile = s.files.size() - 1;
            haveFile = true;
        } else if (cmd == "TRACK") {
            std::string type;
            SheetTrack n;
            uint32_t num = 0;
            if (s.tracks.size() >= kMaxTracks || !parseNumber(takeWord(rest, type), num, 3)) return false;
            n.number = static_cast<int>(num);
            n.audio = type.empty() || upper(type) == "AUDIO";
            s.tracks.push_back(std::move(n));
        } else if (cmd == "INDEX") {
            std::string when;
            uint32_t idx = 0;
            uint64_t at = 0;
            if (!t || !parseNumber(takeWord(rest, when), idx, 2) || !parseTime(when, at)) return false;
            if (idx == 1) {
                if (t->start != kToEnd) return false;
                if (!haveFile) { s.files.emplace_back(); haveFile = true; }   // FILE sor nélkül: a fájl neve nem ismert
                t->start = at;
                t->file = curFile;
            }
        } else if (cmd == "TITLE") {
            (t ? t->title : s.title) = text(rest);
        } else if (cmd == "PERFORMER") {
            (t ? t->performer : s.performer) = text(rest);
        } else if (cmd == "REM") {
            std::string arg;
            const std::string key = upper(takeWord(rest, arg));
            const std::string v = text(arg);
            player::TrackTags rg;
            if (key == "DATE" || key == "YEAR") { if (!t || !s.year) s.year = yearOf(v); }
            else if (key == "GENRE") { if (s.genre.empty()) s.genre = player::detail::normalizeGenre(v); }
            else if (key == "DISCNUMBER") { if (!s.disc) s.disc = player::detail::leadingNumber(v); }
            else if (key.rfind("REPLAYGAIN_", 0) == 0 && player::detail::applyReplayGain(key, v, rg)) {
                if (!std::isnan(rg.rgAlbumGain)) s.rgGain = rg.rgAlbumGain;
                if (!std::isnan(rg.rgAlbumPeak)) s.rgPeak = rg.rgAlbumPeak;
                if (t && !std::isnan(rg.rgTrackGain)) t->rgGain = rg.rgTrackGain;
                if (t && !std::isnan(rg.rgTrackPeak)) t->rgPeak = rg.rgTrackPeak;
            }
        }
    }
    if (s.tracks.empty()) return false;
    for (const auto& t : s.tracks) if (t.start == kToEnd) return false;   // INDEX 01 nélküli szám
    return true;
}

std::vector<Piece> pieces(const Sheet& s, size_t file) {
    std::vector<Piece> out;
    size_t audio = 0;
    uint64_t prev = 0;
    bool any = false, open = false;   // open: a lista utolsó számának még nincs vége
    for (size_t i = 0; i < s.tracks.size(); ++i) {
        const SheetTrack& t = s.tracks[i];
        if (t.file != file) continue;
        if (any && t.start <= prev) return {};   // nem növekvő időpont: hibás CUE
        if (open) out.back().end = t.start;
        open = t.audio;
        if (t.audio) {
            Piece p;
            p.n = static_cast<uint32_t>(i + 1);
            p.number = t.number;
            p.title = t.title;
            p.performer = t.performer;
            p.start = t.start;
            p.rgGain = t.rgGain;
            p.rgPeak = t.rgPeak;
            if (!any && t.start > 0) {
                // A fájl eleje az első szám előtt: rövid rész az első számé; hosszú (rejtett szám) a lemez elején külön tétel
                if (i == 0 && t.start > kPregapFrames) {
                    Piece g;
                    g.title = "Pregap";
                    g.end = t.start;
                    out.push_back(std::move(g));
                } else {
                    p.start = 0;
                }
            }
            out.push_back(std::move(p));
            ++audio;
        }
        any = true;
        prev = t.start;
    }
    if (audio < 2) return {};
    return out;
}

bool fits(const std::vector<Piece>& p, uint32_t rate, uint64_t totalFrames) {
    if (rate == 0 || p.empty()) return false;
    return totalFrames == 0 || toAudioFrame(p.back().start, rate) < totalFrames;
}

bool splitPath(const std::string& path, std::string& base, uint32_t& n) {
    const size_t hash = path.rfind('#');
    uint32_t v = 0;
    if (hash == std::string::npos || !parseNumber(path.substr(hash + 1), v, 3) || v > kMaxTracks) return false;
    const std::string b = path.substr(0, hash);
    if (!isCueFileName(b) && !mayEmbedSheet(b)) return false;
    base = b;
    n = v;
    return true;
}

bool mayEmbedSheet(const std::string& path) {
    const std::string e = extOf(path);
    return e == "flac" || e == "wv" || e == "ogg" || e == "oga" || e == "opus";
}

bool isCueFileName(const std::string& name) { return extOf(name) == "cue"; }

std::string findAudio(const std::string& cuePath, const std::string& fileRef, bool only, Match& match, DirCache* cache) {
    match = Match::None;
    const fs::path cue = fromUtf8(cuePath);
    const fs::path dir = cue.parent_path();
    const std::vector<DirEntry> list = listDir(dir, cache);
    std::string ref = fileRef;
    std::replace(ref.begin(), ref.end(), '\\', '/');
    const size_t slash = ref.rfind('/');
    const std::string name = slash == std::string::npos ? ref : ref.substr(slash + 1);

    // Almappára mutató FILE ("CD1/a.wav"): csak a CUE mappáján belül, elemenként a valódi mappaneveken át
    const bool absolute = ref.find(':') != std::string::npos || (!ref.empty() && ref[0] == '/');
    if (slash != std::string::npos && !absolute) {
        fs::path at = dir;
        std::vector<DirEntry> here = list;
        bool ok = true;
        for (size_t a = 0; ok && a <= slash;) {
            const size_t b = std::min(ref.find('/', a), slash);
            const std::string part = ref.substr(a, b - a);
            a = b + 1;
            if (part.empty() || part == ".") continue;
            const auto it = std::find_if(here.begin(), here.end(), [&](const DirEntry& e) { return e.dir && lower(e.name) == lower(part); });
            ok = part != ".." && it != here.end();
            if (ok) {
                at /= fromUtf8(it->name);
                here = listDir(at, cache);
            }
        }
        if (ok) {
            const std::string f = findName(here, name, match);
            if (!f.empty()) return utf8(at / fromUtf8(f));
        }
    }

    std::string f = findName(list, name, match);
    if (f.empty() && only) {
        // A FILE sor elavult: a CUE nevével egyező hangfájl ("lemez.cue" vagy "lemez.flac.cue"), végül a mappa egyetlen fájlja
        const std::string stem = utf8(cue.stem());
        f = findName(list, stem, match);
        if (f.empty()) f = findName(list, stem + ".flac", match);
        if (!f.empty()) {
            match = Match::CueName;
        } else {
            size_t count = 0;
            for (const auto& e : list) if (!e.dir) { ++count; f = e.name; }
            if (count == 1) match = Match::OnlyFile;
            else f.clear();
        }
    }
    if (f.empty()) {
        match = Match::None;
        return {};
    }
    return utf8(dir / fromUtf8(f));
}

bool readSheet(const std::string& cuePath, Sheet& out) {
    std::string raw;
    return readBytes(cuePath, raw) && parse(raw, out);
}

std::unique_ptr<player::AudioDecoder> openTrack(const std::string& path, std::string* error, bool probe) {
    auto d = std::make_shared<Disc>();
    size_t index = 0;
    if (!locate(path, *d, index, error)) return nullptr;
    d->dec = player::openDecoder(d->audioPath, error, probe);
    if (!d->dec) return nullptr;
    if (!fits(d->list, d->dec->sampleRate(), d->dec->totalFrames())) {
        if (error) *error = "A CUE időpontjai nem férnek bele a hangfájlba.";
        return nullptr;
    }
    for (auto& p : d->list) if (p.title.empty()) p.title = utf8(fromUtf8(d->audioPath).stem()) + " " + std::to_string(p.number);
    auto t = std::make_unique<TrackDecoder>(std::move(d), index);
    if (!probe && !t->seek(0)) {
        if (error) *error = "A szám eleje nem található meg a hangfájlban.";
        return nullptr;
    }
    return t;
}

std::unique_ptr<dsd::DsdRawSource> openRawTrack(const std::string& path, std::string* error) {
    Disc d;
    size_t index = 0;
    if (!locate(path, d, index, error)) return nullptr;
    auto src = dsd::openDsdRawFile(d.audioPath, error);
    if (!src) return nullptr;
    auto t = std::make_unique<RawTrack>(std::move(src), d.list[index]);
    if (t->totalChannelBytes() == 0 || !t->begin()) {
        if (error) *error = "A szám eleje nem található meg a DSD-fájlban.";
        return nullptr;
    }
    return t;
}

} // namespace ee_analyzer::cue
