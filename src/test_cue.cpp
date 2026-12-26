// Egy fájlba mentett lemez (CUE) tesztje: a CUE értelmezése (kódolások, hibás fájlok), a zenetár (album, Mappák nézet,
// régi azonosító, több FILE, átnevezett hangfájl, gyorsítótár), és a lejátszás: a kimenet mintái a számhatárokon át bitre
// azonosak a nagy fájléval. A hangfájlokat (WAV, FLAC, DSF) a teszt maga állítja elő.
//   test_cue meres <fájlok száma> <mappa>   a bejárás idejének mérése CUESHEET-kereséssel és anélkül (kézi)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_decoder.hpp"
#include "cue_sheet.hpp"
#include "file_player.hpp"
#include "library_bridge.hpp"
#include "music_library.hpp"
#include "phone_cache.hpp"
#include "play_queue.hpp"
#include "smart_lists.hpp"
#include "test_tmpdir.hpp"

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace ee_analyzer;
using namespace ee_analyzer::player;
namespace fs = std::filesystem;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

// ---------------------------------------------------------------- hangfájlok

static std::string u8s(const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }

static void writeText(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary);
    f.write(s.data(), static_cast<std::streamsize>(s.size()));
}

/** 16 bites sztereó zaj: minden minta más, így egyetlen elcsúszott vagy ismételt keret is látszik. */
static std::vector<int16_t> noise16(size_t frames, uint32_t seed) {
    std::vector<int16_t> x(frames * 2);
    uint32_t s = seed * 2654435761u + 1u;
    for (auto& v : x) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        v = static_cast<int16_t>(static_cast<int32_t>(s >> 16) - 32768) / 2;
    }
    return x;
}

static void writeWav16(const fs::path& path, uint32_t rate, const std::vector<int16_t>& x) {
    std::string o;
    auto u32 = [&](uint32_t v) { o.append(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { o.append(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 2);
    o += "RIFF"; u32(36 + data); o += "WAVEfmt "; u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    o += "data"; u32(data);
    o.append(reinterpret_cast<const char*>(x.data()), data);
    writeText(path, o);
}

/** Tömörítetlen („verbatim”) 16 bites sztereó FLAC a megadott Vorbis-megjegyzésekkel. */
static void writeFlac16(const fs::path& path, uint32_t rate, const std::vector<int16_t>& x, const std::vector<std::string>& comments) {
    std::string o = "fLaC";
    const size_t frames = x.size() / 2;
    constexpr size_t kBlock = 4096;
    auto be = [&](uint64_t v, int bytes) { for (int i = bytes - 1; i >= 0; --i) o += static_cast<char>((v >> (8 * i)) & 0xFF); };
    auto le32 = [](std::string& s, uint32_t v) { for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF); };
    std::string vc;
    le32(vc, 4); vc += "teszt";
    vc.resize(8);
    le32(vc, static_cast<uint32_t>(comments.size()));
    for (const auto& c : comments) { le32(vc, static_cast<uint32_t>(c.size())); vc += c; }
    be(0, 1); be(34, 3);                                          // STREAMINFO
    be(kBlock, 2); be(kBlock, 2); be(0, 3); be(0, 3);
    be((static_cast<uint64_t>(rate) << 44) | (1ull << 41) | (15ull << 36) | frames, 8);
    o.append(16, '\0');                                           // MD5: nincs megadva
    be(0x84, 1); be(vc.size(), 3); o += vc;                       // VORBIS_COMMENT, az utolsó blokk
    static uint8_t t8[256];
    static uint16_t t16[256];
    static bool ready = false;
    if (!ready) {
        for (int i = 0; i < 256; ++i) {
            uint8_t a = static_cast<uint8_t>(i);
            uint16_t b = static_cast<uint16_t>(i << 8);
            for (int k = 0; k < 8; ++k) {
                a = static_cast<uint8_t>((a << 1) ^ (a & 0x80 ? 0x07 : 0));
                b = static_cast<uint16_t>((b << 1) ^ (b & 0x8000 ? 0x8005 : 0));
            }
            t8[i] = a;
            t16[i] = b;
        }
        ready = true;
    }
    for (size_t at = 0, no = 0; at < frames; at += kBlock, ++no) {
        const size_t n = std::min(kBlock, frames - at), begin = o.size();
        be(0xFFF8, 2);
        be(0x70, 1);                                              // blokkméret 16 biten, mintavétel a STREAMINFO-ból
        be(0x18, 1);                                              // 2 csatorna, 16 bit
        if (no < 0x80) be(no, 1);
        else if (no < 0x800) { be(0xC0 | (no >> 6), 1); be(0x80 | (no & 0x3F), 1); }
        else { be(0xE0 | (no >> 12), 1); be(0x80 | ((no >> 6) & 0x3F), 1); be(0x80 | (no & 0x3F), 1); }
        be(n - 1, 2);
        uint8_t c8 = 0;
        for (size_t i = begin; i < o.size(); ++i) c8 = t8[c8 ^ static_cast<uint8_t>(o[i])];
        be(c8, 1);
        for (int ch = 0; ch < 2; ++ch) {
            be(0x02, 1);                                          // verbatim alkeret
            for (size_t i = 0; i < n; ++i) be(static_cast<uint16_t>(x[(at + i) * 2 + static_cast<size_t>(ch)]), 2);
        }
        uint16_t c16 = 0;
        for (size_t i = begin; i < o.size(); ++i) c16 = static_cast<uint16_t>((c16 << 8) ^ t16[(c16 >> 8) ^ static_cast<uint8_t>(o[i])]);
        be(c16, 2);
    }
    writeText(path, o);
}

static void writeDsf(const fs::path& path, uint32_t dsdRate, const std::vector<std::vector<uint8_t>>& msb) {
    constexpr uint32_t kBlock = 4096;
    const size_t raw = msb[0].size(), blocks = (raw + kBlock - 1) / kBlock;
    std::string o;
    auto le = [&](uint64_t v, int bytes) { for (int i = 0; i < bytes; ++i) o += static_cast<char>((v >> (8 * i)) & 0xFF); };
    const uint64_t data = 12 + static_cast<uint64_t>(blocks) * kBlock * 2;
    o += "DSD "; le(28, 8); le(28 + 52 + data, 8); le(0, 8);
    o += "fmt "; le(52, 8); le(1, 4); le(0, 4); le(2, 4); le(2, 4); le(dsdRate, 4); le(1, 4); le(raw * 8, 8); le(kBlock, 4); le(0, 4);
    o += "data"; le(data, 8);
    for (size_t b = 0; b < blocks; ++b)
        for (int c = 0; c < 2; ++c)
            for (size_t i = 0; i < kBlock; ++i) {
                const size_t k = b * kBlock + i;
                o += static_cast<char>(k < raw ? dsd::reverseBits8(msb[static_cast<size_t>(c)][k]) : 0);
            }
    writeText(path, o);
}

static std::string readBytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

/**
 * Egy Vorbis- vagy Opus-megjegyzés hozzáadása egy Ogg-fájlhoz: a fejléccsomagokat új lapokra írja, a hang lapjait csak
 * újraszámozza. headers: a fejléccsomagok száma (Vorbis: 3, Opus: 2).
 */
static bool addOggComment(const fs::path& src, const fs::path& dst, size_t headers, const std::string& comment) {
    const std::string in = readBytes(src);
    const auto u8 = [&](size_t i) { return static_cast<uint8_t>(in[i]); };
    std::vector<std::string> packets(1);
    std::string serial, out;
    size_t at = 0;
    while (packets.size() <= headers && at + 27 <= in.size()) {
        if (in.compare(at, 4, "OggS") != 0) return false;
        serial = in.substr(at + 14, 4);
        const size_t segs = u8(at + 26);
        size_t body = at + 27 + segs;
        for (size_t k = 0; k < segs; ++k) {
            const size_t len = u8(at + 27 + k);
            packets.back() += in.substr(body, len);
            body += len;
            if (len < 255) packets.emplace_back();
        }
        at = body;
    }
    packets.pop_back();
    if (packets.size() != headers) return false;
    std::string& c = packets[1];
    const auto le32At = [&](size_t i) { uint32_t v = 0; std::memcpy(&v, c.data() + i, 4); return v; };
    const auto le32 = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    const size_t head = headers == 3 ? 7 : 8, countAt = head + 4 + le32At(head);
    const uint32_t count = le32At(countAt);
    size_t end = countAt + 4;
    for (uint32_t k = 0; k < count; ++k) end += 4 + le32At(end);
    c = c.substr(0, countAt) + le32(count + 1) + c.substr(countAt + 4, end - countAt - 4) + le32(static_cast<uint32_t>(comment.size())) + comment + c.substr(end);
    uint32_t seq = 0;
    const auto page = [&](std::string p) {
        const std::string n = le32(seq++);
        for (int k = 0; k < 4; ++k) { p[18 + static_cast<size_t>(k)] = n[static_cast<size_t>(k)]; p[22 + static_cast<size_t>(k)] = 0; }
        uint32_t crc = 0;
        for (const char ch : p) {
            crc ^= static_cast<uint32_t>(static_cast<uint8_t>(ch)) << 24;
            for (int b = 0; b < 8; ++b) crc = (crc << 1) ^ (crc & 0x80000000u ? 0x04C11DB7u : 0u);
        }
        const std::string s = le32(crc);
        for (size_t k = 0; k < 4; ++k) p[22 + k] = s[k];
        out += p;
    };
    const auto write = [&](const std::vector<std::string>& ps, char first) {
        std::string lace, body;
        for (const auto& p : ps) { lace += std::string(p.size() / 255, '\xFF') + static_cast<char>(p.size() % 255); body += p; }
        size_t b = 0;
        bool cont = false;
        for (size_t l = 0; l < lace.size(); l += 255) {
            const std::string part = lace.substr(l, 255);
            size_t len = 0;
            bool ends = false;
            for (const char ch : part) { len += static_cast<uint8_t>(ch); ends = ends || static_cast<uint8_t>(ch) < 255; }
            std::string p = "OggS";
            p += '\0';
            p += static_cast<char>(first | (cont ? 1 : 0));
            p += std::string(8, ends ? '\0' : '\xFF') + serial + std::string(8, '\0') + static_cast<char>(part.size()) + part + body.substr(b, len);
            page(p);
            b += len;
            cont = static_cast<uint8_t>(part.back()) == 255;
            first = 0;
        }
    };
    write({ packets[0] }, 2);
    write({ packets.begin() + 1, packets.end() }, 0);
    while (at + 27 <= in.size()) {
        const size_t segs = u8(at + 26);
        size_t len = 27 + segs;
        for (size_t k = 0; k < segs; ++k) len += u8(at + 27 + k);
        page(in.substr(at, len));
        at += len;
    }
    writeText(dst, out);
    return true;
}

/** WavPack-fájl új APEv2 címkével (a régi helyett). */
static void setApeTag(const fs::path& src, const fs::path& dst, const std::vector<std::pair<std::string, std::string>>& items) {
    std::string in = readBytes(src), body;
    const auto le32 = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    if (in.size() > 32 && in.compare(in.size() - 32, 8, "APETAGEX") == 0) {
        uint32_t size = 0, flags = 0;
        std::memcpy(&size, in.data() + in.size() - 20, 4);
        std::memcpy(&flags, in.data() + in.size() - 12, 4);
        in.resize(in.size() - size - (flags & 0x80000000u ? 32 : 0));
    }
    for (const auto& [k, v] : items) body += le32(static_cast<uint32_t>(v.size())) + le32(0) + k + std::string(1, '\0') + v;
    writeText(dst, in + body + "APETAGEX" + le32(2000) + le32(static_cast<uint32_t>(body.size() + 32)) + le32(static_cast<uint32_t>(items.size())) +
                       le32(0) + std::string(8, '\0'));
}

static std::vector<float> decodeAll(AudioDecoder& d) {
    std::vector<float> out, buf(3000 * d.channels());
    while (const size_t got = d.read(buf.data(), 3000)) out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(got * d.channels()));
    return out;
}

// ---------------------------------------------------------------- próbakimenet

class FakeOutput : public PlayerOutput {
public:
    bool open(uint32_t sr, RenderFn r, std::string*) override {
        std::lock_guard<std::mutex> l(m);
        rate = sr; render = std::move(r); dop = nullptr; ++opens;
        return true;
    }
    bool openDop(uint32_t sr, RenderDopFn r, std::string* err) override {
        if (!allowDop) { if (err) *err = "format"; return false; }
        std::lock_guard<std::mutex> l(m);
        rate = sr; dop = std::move(r); render = nullptr; ++opens;
        return true;
    }
    void close() override { std::lock_guard<std::mutex> l(m); render = nullptr; dop = nullptr; active = false; }
    void setActive(bool a) override { std::lock_guard<std::mutex> l(m); active = a; }
    void lock() override { m.lock(); }
    void unlock() override { m.unlock(); }
    std::vector<uint32_t> supportedRates() const override { return rates; }
    bool pull(float* s, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (!active || !render) return false;
        render(s, n);
        return true;
    }
    bool pullDop(int32_t* s, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (!active || !dop) return false;
        dop(s, n);
        return true;
    }
    std::mutex m;
    std::atomic<int> opens{ 0 };
    uint32_t rate = 0;
    bool active = false, allowDop = false;
    std::vector<uint32_t> rates{ 44100, 48000, 88200, 96000, 176400, 192000 };
    RenderFn render;
    RenderDopFn dop;
};

static void waitBuffered(const FilePlayer& p, size_t n) {
    for (int i = 0; i < 20000 && p.bufferedFrames() < n && !p.decodeAtEnd(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

/** Legfeljebb n keret a kimenetről (a lejátszás végén kevesebb). onFrame: minden blokk után az eddigi keretek száma. */
static std::vector<float> pull(FilePlayer& p, FakeOutput& o, size_t n, const std::function<void(size_t)>& onFrame = nullptr) {
    std::vector<float> out, blk(441 * 2);
    while (out.size() < n * 2) {
        const size_t k = std::min<size_t>(441, n - out.size() / 2);
        waitBuffered(p, k);
        const size_t have = std::min(k, p.bufferedFrames());
        if (have == 0 || !o.pull(blk.data(), have)) break;
        out.insert(out.end(), blk.begin(), blk.begin() + static_cast<std::ptrdiff_t>(have * 2));
        if (onFrame) onFrame(out.size() / 2);
    }
    return out;
}

/** Bitre azonos-e a got a want megadott keretétől; különben az első eltérő keret (a got-ban). */
static bool same(const std::vector<float>& got, const std::vector<float>& want, size_t fromFrame, size_t& firstDiff) {
    firstDiff = 0;
    if (fromFrame * 2 + got.size() > want.size()) { firstDiff = got.size(); return false; }
    for (size_t i = 0; i < got.size(); ++i)
        if (std::memcmp(&got[i], &want[fromFrame * 2 + i], 4) != 0) { firstDiff = i / 2; return false; }
    return true;
}

// ---------------------------------------------------------------- [1] a CUE értelmezése

static const char* const kAlbumCue =
    "REM GENRE Rock\r\nREM DATE 1999\r\nREM DISCNUMBER 2\r\nREM REPLAYGAIN_ALBUM_GAIN -6.00 dB\r\nREM REPLAYGAIN_ALBUM_PEAK 0.900000\r\n"
    "PERFORMER \"Az Együttes\"\r\nTITLE \"A \"\"Nagy\"\" Lemez\"\r\nFILE \"lemez.wav\" WAVE\r\n"
    "  TRACK 01 AUDIO\r\n    TITLE \"Első\"\r\n    REM REPLAYGAIN_TRACK_GAIN -3.00 dB\r\n    REM REPLAYGAIN_TRACK_PEAK 0.500000\r\n    INDEX 01 00:00:00\r\n"
    "  TRACK 02 AUDIO\r\n    TITLE \"Második\"\r\n    PERFORMER \"Vendég\"\r\n    ISRC HUA000000001\r\n    INDEX 00 00:01:70\r\n    INDEX 01 00:02:01\r\n"
    "  TRACK 03 AUDIO\r\n    TITLE \"Harmadik\"\r\n    PREGAP 00:02:00\r\n    INDEX 01 00:03:37\r\n";

static void testParse() {
    std::printf("[1] A CUE értelmezése\n");
    cue::Sheet s;
    CHECK(cue::parse(kAlbumCue, s) && s.performer == "Az Együttes" && s.title == "A \"\"Nagy\"\" Lemez" && s.genre == "Rock" && s.year == 1999 &&
          s.disc == 2 && s.files.size() == 1 && s.files[0] == "lemez.wav" && s.tracks.size() == 3 && std::abs(s.rgGain + 6.0f) < 1e-6 &&
          std::abs(s.rgPeak - 0.9f) < 1e-6, "a lemez adatai: %s / %s, %d, %d. lemez", s.performer.c_str(), s.title.c_str(), s.year, s.disc);
    CHECK(s.tracks[0].title == "Első" && s.tracks[1].performer == "Vendég" && s.tracks[1].start == 2 * 75 + 1 && s.tracks[2].start == 3 * 75 + 37 &&
          std::abs(s.tracks[0].rgGain + 3.0f) < 1e-6 && std::isnan(s.tracks[1].rgGain), "a számok adatai és időpontjai");
    auto p = cue::pieces(s, 0);
    CHECK(p.size() == 3 && p[0].start == 0 && p[0].end == p[1].start && p[1].end == p[2].start && p[2].end == cue::kToEnd &&
          p[1].start == 151, "egymáshoz érő szakaszok; az INDEX 00 az előző szám végéhez tartozik, a PREGAP nem számít");
    CHECK(cue::toAudioFrame(151, 44100) == 151 * 588 && cue::toAudioFrame(151, 96000) == 151 * 1280 && cue::toAudioFrame(1, 32000) == 426,
          "CUE-kocka -> keret (44,1 kHz: 588, 96 kHz: 1280 kocka)");

    // kódolások: ugyanaz a szöveg mindegyikben
    const std::string utf = "TITLE \"Tűzkő – őz, Űr, Ősz\"\nFILE \"a.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n";
    const std::string cp1250 = "TITLE \"T\xFBzk\xF5 \x96 \xF5z, \xDBr, \xD5sz\"\nFILE \"a.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n";
    std::string le16 = "\xFF\xFE", be16 = "\xFE\xFF";
    for (size_t i = 0; i < utf.size();) {
        const unsigned char c = static_cast<unsigned char>(utf[i]);
        uint32_t u = c;
        size_t n = 1;
        if (c >= 0xE0) { u = (c & 15u) << 12 | (static_cast<unsigned char>(utf[i + 1]) & 63u) << 6 | (static_cast<unsigned char>(utf[i + 2]) & 63u); n = 3; }
        else if (c >= 0xC0) { u = (c & 31u) << 6 | (static_cast<unsigned char>(utf[i + 1]) & 63u); n = 2; }
        le16 += static_cast<char>(u & 255); le16 += static_cast<char>(u >> 8);
        be16 += static_cast<char>(u >> 8); be16 += static_cast<char>(u & 255);
        i += n;
    }
    const std::string want = "Tűzkő – őz, Űr, Ősz";
    struct { const char* name; std::string raw; } enc[] = {
        { "UTF-8", utf }, { "UTF-8 BOM", "\xEF\xBB\xBF" + utf }, { "UTF-16 LE", le16 }, { "UTF-16 BE", be16 }, { "Windows-1250", cp1250 } };
    for (const auto& e : enc) CHECK(cue::parse(e.raw, s) && s.title == want, "%s: %s", e.name, s.title.c_str());
    CHECK(cue::parse("TITLE \"D\xE9j\xE0 vu, Ma\xF1" "ana, Bj\xF6rk\"\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n", s) && s.title == "Déjà vu, Mañana, Björk",
          "Windows-1252: %s", s.title.c_str());

    // tűrés és hibák
    CHECK(cue::parse("file a b.wav WAVE\rtrack 1 audio\rtitle Cím idézőjel nélkül\rindex 1 0:0:0\r", s) && s.files[0] == "a b.wav" &&
          s.tracks[0].title == "Cím idézőjel nélkül", "kisbetűs parancsok, idézőjel nélkül, CR sorvéggel");
    struct { const char* name; std::string raw; } bad[] = {
        { "üres", "" }, { "nem szöveg", std::string("FILE\0\0\0", 7) }, { "szám nélkül", "TITLE \"x\"\n" },
        { "INDEX 01 nélkül", "FILE \"a\" WAVE\nTRACK 01 AUDIO\nINDEX 00 00:00:00\n" },
        { "INDEX a TRACK előtt", "FILE \"a\" WAVE\nINDEX 01 00:00:00\nTRACK 01 AUDIO\n" },
        { "75. kocka", "TRACK 01 AUDIO\nINDEX 01 00:00:75\n" }, { "60. másodperc", "TRACK 01 AUDIO\nINDEX 01 00:60:00\n" },
        { "csonka idő", "TRACK 01 AUDIO\nINDEX 01 00:0" }, { "nem szám", "TRACK 01 AUDIO\nINDEX 01 aa:00:00\n" },
        { "túl nagy", std::string(cue::kMaxBytes + 1, 'a') } };
    for (const auto& b : bad) CHECK(!cue::parse(b.raw, s), "hibás CUE elutasítva: %s", b.name);
    // minden csonkolás: nem omlik össze, és ha elfogadja, a szakaszok érvényesek
    bool sane = true;
    const std::string full = kAlbumCue;
    for (size_t n = 0; n <= full.size(); ++n) {
        if (!cue::parse(full.substr(0, n), s)) continue;
        const auto q = cue::pieces(s, 0);
        for (size_t i = 0; i + 1 < q.size(); ++i) sane = sane && q[i].end == q[i + 1].start && q[i].start < q[i].end;
    }
    CHECK(sane, "a CUE minden csonkolt változata kezelve");

    // felbontás
    CHECK(cue::parse("FILE \"a\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:05:00\nTRACK 02 AUDIO\nINDEX 01 00:03:00\n", s) && cue::pieces(s, 0).empty(),
          "nem növekvő időpont: nincs felbontás");
    CHECK(cue::parse("FILE \"a\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nFILE \"b\" WAVE\nTRACK 02 AUDIO\nINDEX 01 00:00:00\n", s) &&
          cue::pieces(s, 0).empty() && cue::pieces(s, 1).empty(), "számonként külön fájl: nincs felbontás");
    cue::parse("FILE \"a\" WAVE\nTRACK 01 AUDIO\nINDEX 00 00:00:00\nINDEX 01 00:05:00\nTRACK 02 AUDIO\nINDEX 01 00:09:00\n", s);
    p = cue::pieces(s, 0);
    CHECK(p.size() == 2 && p[0].start == 0 && p[0].n == 1, "5 s-os eleji rész: az első számé");
    cue::parse("FILE \"a\" WAVE\nTRACK 01 AUDIO\nINDEX 00 00:00:00\nINDEX 01 00:05:01\nTRACK 02 AUDIO\nINDEX 01 00:09:00\n", s);
    p = cue::pieces(s, 0);
    CHECK(p.size() == 3 && p[0].n == 0 && p[0].number == 0 && p[0].title == "Pregap" && p[0].end == 376 && p[1].start == 376 && p[1].n == 1,
          "5 s-nál hosszabb eleji rész: külön „Pregap” tétel");
    cue::parse("FILE \"a\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:02:00\nTRACK 03 MODE1/2352\nINDEX 01 00:04:00\n", s);
    p = cue::pieces(s, 0);
    CHECK(p.size() == 2 && p[1].end == 300, "az adatsáv kimarad, és lezárja az előtte lévő számot");
    std::string b;
    uint32_t n = 9;
    CHECK(cue::splitPath("/z/a.cue#3", b, n) && b == "/z/a.cue" && n == 3 && cue::splitPath("/z/a#1.FLAC#0", b, n) && b == "/z/a#1.FLAC" && n == 0 &&
          !cue::splitPath("/z/a.cue", b, n) && !cue::splitPath("/z/a.cue#", b, n) && !cue::splitPath("/z/a.cue#1x", b, n) &&
          !cue::splitPath("/z/a.cue#256", b, n) && !cue::splitPath("/z/a.iso#1", b, n) && !cue::splitPath("/z/a.mp3#1", b, n),
          "virtuális útvonal szétbontása");
}

// ---------------------------------------------------------------- [2] zenetár

static bool scanDir(library::MusicLibrary& lib, const fs::path& root) {
    lib.setRoots({ u8s(root) });
    return lib.waitIdle(30000);
}

static const library::Track* byTitle(const library::Index& i, const std::string& t) {
    for (const auto& x : i.tracks) if (x.title == t && !x.whole) return &x;
    return nullptr;
}

static size_t visible(const library::Index& i) { return i.tracks.size() - i.wholeFiles; }

static void testLibrary() {
    std::printf("[2] Zenetár: album, Mappák nézet, azonosítók\n");
    // A zenetár valódi útvonalakkal dolgozik; macOS-en az átmeneti mappa hivatkozáson át érhető el (/var -> /private/var)
    const fs::path root = fs::canonical(aq_test::tempRoot("aq_cue_lib")) / "zene";
    fs::create_directories(root / u8"Lemez ű");
    const fs::path dir = root / u8"Lemez ű";
    writeWav16(dir / "lemez.wav", 44100, noise16(44100 * 5, 1));
    const std::string wholeId = [&] {
        library::MusicLibrary before;   // CUE nélkül: a nagy fájl azonosítója, ahogy a listákban ma szerepel
        scanDir(before, root);
        const auto i = before.snapshot();
        return i->tracks.size() == 1 ? i->tracks[0].id : std::string();
    }();
    writeText(dir / "lemez.cue", kAlbumCue);

    library::MusicLibrary lib;
    std::string cache;
    lib.setCacheStorage([&] { return cache; }, [&](const std::string& d) { cache = d; });
    CHECK(scanDir(lib, root), "bejárás");
    auto i = lib.snapshot();
    CHECK(i->tracks.size() == 4 && i->wholeFiles == 1 && i->albums.size() == 1 && i->albums[0].tracks.size() == 3, "3 szám, 1 album, a nagy fájl külön (%zu, %zu)",
          i->tracks.size(), i->albums.size());
    if (i->albums.size() != 1 || i->albums[0].tracks.size() != 3) return;
    const library::Album& al = i->albums[0];
    const library::Track &t1 = i->tracks[al.tracks[0]], &t2 = i->tracks[al.tracks[1]], &t3 = i->tracks[al.tracks[2]];
    CHECK(al.title == "A \"\"Nagy\"\" Lemez" && al.artist == "Az Együttes" && al.year == 1999 && std::abs(al.duration - 5.0) < 1e-3 && !al.various,
          "album: %s / %s, %d, %.3f s", al.artist.c_str(), al.title.c_str(), al.year, al.duration);
    CHECK(t1.title == "Első" && t2.title == "Második" && t3.title == "Harmadik" && t1.track == 1 && t3.track == 3 && t1.disc == 2 &&
          t2.artist == "Vendég" && t1.artist == "Az Együttes" && t1.genre == "Rock", "számcímek, sorszám, lemez, előadó, műfaj");
    CHECK(std::abs(t1.duration - 151.0 / 75) < 1e-6 && std::abs(t2.duration - (262.0 - 151) / 75) < 1e-6 && std::abs(t3.duration - (5 - 262.0 / 75)) < 1e-3,
          "hosszak: %.4f, %.4f, %.4f", t1.duration, t2.duration, t3.duration);
    CHECK(lib.statusJson().find("\"tracks\":3,") != std::string::npos && lib.infoJson(false).find("\"tracks\":3,") != std::string::npos, "a számláló a nagy fájlt nem számolja");
    const std::string id1 = t1.id, id2 = t2.id, folderId = t1.folderId;
    const std::string fj = lib.folderJson(folderId);
    CHECK(fj.find(wholeId) != std::string::npos && fj.find(id1) != std::string::npos && fj.find(t3.id) != std::string::npos, "a Mappák nézetben a nagy fájl és a számai is ott vannak");
    std::string path;
    CHECK(!wholeId.empty() && lib.trackPath(wholeId, path) && path == u8s(dir / "lemez.wav"), "a nagy fájl régi azonosítója él");
    CHECK(lib.trackPath(id2, path) && path == u8s(dir / "lemez.cue") + "#2", "a szám útvonala: %s", path.c_str());

    size_t start = 9;
    auto items = library::queueSource(*i, "folder", folderId, {}, "", start);
    CHECK(items.size() == 3 && items[0].id == id1, "mappa lejátszása: a 3 szám, a nagy fájl nélkül");
    items = library::queueSource(*i, "folder", folderId, {}, wholeId, start);
    CHECK(items.size() == 1 && items[0].id == wholeId && start == 0, "a nagy fájl indítása a mappából: egyben, a számai nélkül");
    items = library::queueSource(*i, "folder", folderId, {}, id2, start);
    CHECK(items.size() == 3 && start == 1, "egy szám indítása a mappából");
    items = library::queueSource(*i, "tracks", "", { wholeId }, "", start);
    CHECK(items.size() == 1, "a nagy fájl listából is feloldható");
    CHECK(library::evaluateSmart({}, *i, {}, 0).size() == 3, "okos lista: a számok, a nagy fájl nélkül");
    std::string match;
    CHECK(lib.matchLocalTrack("Második", "Vendég", t2.duration, match) && match == id2, "telefonos szám párosítása a CUE számával");
    {
        PhoneCache pc(u8s(aq_test::tempRoot("aq_cue_phone")));
        std::string out;
        pc.setAlias("p_1", u8s(dir / "lemez.cue") + "#2");
        pc.setAlias("p_2", u8s(dir / "nincs.cue") + "#2");
        CHECK(pc.resolve("p_1", out) && out == path && !pc.resolve("p_2", out), "a párosított telefonos szám feloldása");
    }

    // gyorsítótárból induló állapot (a bejárás előtt): ugyanaz
    {
        library::MusicLibrary cached;
        cached.setCacheStorage([&] { return cache; }, nullptr);
        cached.setScanStartDelay(std::chrono::hours(1));
        cached.setRoots({ u8s(root) });
        const auto c = cached.snapshot();
        CHECK(cached.cached() && c->tracks.size() == 4 && c->wholeFiles == 1 && c->albums.size() == 1 && c->albums[0].id == al.id &&
              c->trackById.count(id1) && c->trackById.count(wholeId) && cached.folderJson(folderId) == fj, "a gyorsítótárból ugyanaz a zenetár jön vissza");
        CHECK(cached.trackPath(id2, path), "a gyorsítótárból is lejátszható");
        cached.rescan();   // a gyorsítótárazott nagy fájlból újra előállnak a számok
        cached.waitIdle(30000);
        CHECK(cached.snapshot()->tracks.size() == 4 && !cached.cached() && cached.snapshot()->albums.size() == 1 && cached.snapshot()->albums[0].tracks.size() == 3,
              "bejárás a gyorsítótár fölött: nincs kettőzés");
    }

    // újrabejárás; a CUE módosítása; hibás CUE; a CUE törlése
    const auto rescan = [&] { lib.rescan(); lib.waitIdle(30000); return lib.snapshot(); };
    i = rescan();
    CHECK(i->tracks.size() == 4 && i->trackById.count(id1) && i->trackById.count(id2), "újrabejárás: azonosítók változatlanok");
    std::string changed = kAlbumCue;
    changed.replace(changed.find("Második"), std::strlen("Második"), "Kettő, javítva");
    writeText(dir / "lemez.cue", changed);
    i = rescan();
    CHECK(byTitle(*i, "Kettő, javítva") && byTitle(*i, "Kettő, javítva")->id == id2, "a cím javítása után ugyanaz az azonosító");
    writeText(dir / "lemez.cue", "FILE \"lemez.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:04:00\nTRACK 02 AUDIO\nINDEX 01 00:01:00\n");
    i = rescan();
    CHECK(i->tracks.size() == 1 && i->wholeFiles == 0 && i->tracks[0].id == wholeId && i->skipped == 0, "hibás CUE: a nagy fájl rendes számként marad");
    writeText(dir / "lemez.cue", "FILE \"lemez.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:05:00\n");
    i = rescan();
    CHECK(i->tracks.size() == 1 && i->wholeFiles == 0, "a fájl végén kezdődő szám: a CUE nem ehhez a fájlhoz való");
    writeText(dir / "lemez.cue", kAlbumCue);
    i = rescan();
    CHECK(visible(*i) == 3, "a megjavított CUE újra érvényes");
    fs::remove(dir / "lemez.cue");
    i = rescan();
    CHECK(i->tracks.size() == 1 && i->tracks[0].id == wholeId && !i->tracks[0].whole, "a CUE törlése után a nagy fájl marad");
}

static std::string simpleCue(const std::string& title, const std::string& file, int tracks = 2) {
    std::string s = "PERFORMER \"P\"\nTITLE \"" + title + "\"\nFILE \"" + file + "\" WAVE\n";
    for (int i = 0; i < tracks; ++i)
        s += "TRACK 0" + std::to_string(i + 1) + " AUDIO\nTITLE \"" + title + " " + std::to_string(i + 1) + "\"\nINDEX 01 00:0" + std::to_string(i) + ":00\n";
    return s;
}

static void testLibraryFiles() {
    std::printf("[3] Zenetár: a hangfájl megkeresése, több FILE, beágyazott CUESHEET\n");
    const fs::path base = aq_test::tempRoot("aq_cue_files");
    const auto audio = noise16(44100 * 3, 3);
    struct Case { const char* name; std::function<void(const fs::path&)> make; size_t visible, whole; const char* title; };
    const Case cases[] = {
        { "wav helyett flac", [&](const fs::path& d) { writeFlac16(d / "a.flac", 44100, audio, {}); writeText(d / "x.cue", simpleCue("A", "a.wav")); }, 2, 1, "A 2" },
        { "kis- és nagybetű", [&](const fs::path& d) { writeWav16(d / "Album.WAV", 44100, audio); writeText(d / "x.CUE", simpleCue("A", "ALBUM.wav")); }, 2, 1, "A 2" },
        { "abszolút út: csak a fájlnév számít", [&](const fs::path& d) { writeWav16(d / "a.wav", 44100, audio); writeText(d / "x.cue", simpleCue("A", "C:\\Rip\\a.wav")); }, 2, 1, "A 2" },
        { "a CUE nevével egyező fájl", [&](const fs::path& d) { writeWav16(d / "uj.wav", 44100, audio); writeWav16(d / "mas.wav", 44100, audio); writeText(d / "uj.cue", simpleCue("A", "regi.wav")); }, 3, 1, "A 2" },
        { "lemez.flac.cue", [&](const fs::path& d) { writeFlac16(d / "uj.flac", 44100, audio, {}); writeWav16(d / "mas.wav", 44100, audio); writeText(d / "uj.flac.cue", simpleCue("A", "regi.wav")); }, 3, 1, "A 2" },
        { "a mappa egyetlen hangfájlja", [&](const fs::path& d) { writeWav16(d / "atnevezett.wav", 44100, audio); writeText(d / "x.cue", simpleCue("A", "regi.wav")); }, 2, 1, "A 2" },
        { "hiányzó hangfájl, két másik fájl", [&](const fs::path& d) { writeWav16(d / "b.wav", 44100, audio); writeWav16(d / "c.wav", 44100, audio); writeText(d / "x.cue", simpleCue("A", "a.wav")); }, 2, 0, nullptr },
        { "számonként külön fájl", [&](const fs::path& d) {
            writeWav16(d / "1.wav", 44100, audio); writeWav16(d / "2.wav", 44100, audio);
            writeText(d / "x.cue", "TITLE \"A\"\nFILE \"1.wav\" WAVE\nTRACK 01 AUDIO\nTITLE \"nem ez\"\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 00 00:02:00\nFILE \"2.wav\" WAVE\nINDEX 01 00:00:00\n"); }, 2, 0, "1" },
        { "két FILE, mindkettőben több szám", [&](const fs::path& d) {
            writeWav16(d / "1.wav", 44100, audio); writeWav16(d / "2.wav", 44100, audio);
            writeText(d / "x.cue", "TITLE \"A\"\nFILE \"1.wav\" WAVE\nTRACK 01 AUDIO\nTITLE \"a\"\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nTITLE \"b\"\nINDEX 01 00:01:00\n"
                                   "FILE \"2.wav\" WAVE\nTRACK 03 AUDIO\nTITLE \"c\"\nINDEX 01 00:00:00\nTRACK 04 AUDIO\nTITLE \"d\"\nINDEX 01 00:01:00\n"); }, 4, 2, "d" },
        { "almappában lévő hangfájl", [&](const fs::path& d) { fs::create_directories(d / "Kep"); writeWav16(d / "Kep" / "a.wav", 44100, audio); writeText(d / "x.cue", simpleCue("A", "kep\\a.wav")); }, 2, 1, "A 2" },
        { "két CUE: a pontosan rá mutató nyer", [&](const fs::path& d) { writeFlac16(d / "a.flac", 44100, audio, {}); writeText(d / "a (1).cue", simpleCue("Rossz", "a.wav")); writeText(d / "a (2).cue", simpleCue("Jó", "a.flac")); }, 2, 1, "Jó 2" },
        { "beágyazott CUESHEET", [&](const fs::path& d) { writeFlac16(d / "a.flac", 44100, audio, { "ALBUM=X", "CUESHEET=" + simpleCue("Benne", "akarmi.wav") }); }, 2, 1, "Benne 2" },
        { "a külső CUE erősebb a beágyazottnál", [&](const fs::path& d) { writeFlac16(d / "a.flac", 44100, audio, { "CUESHEET=" + simpleCue("Benne", "a.flac") }); writeText(d / "a.cue", simpleCue("Kint", "a.flac")); }, 2, 1, "Kint 2" },
        { "hibás külső CUE mellett a beágyazott él", [&](const fs::path& d) { writeFlac16(d / "a.flac", 44100, audio, { "CUESHEET=" + simpleCue("Benne", "a.flac") }); writeText(d / "a.cue", "FILE \"a.flac\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:99:00\n"); }, 2, 1, "Benne 2" },
        { "hibás beágyazott CUESHEET", [&](const fs::path& d) { writeFlac16(d / "a.flac", 44100, audio, { "TITLE=Nagy", "CUESHEET=TRACK 01 AUDIO" }); }, 1, 0, "Nagy" },
        { "cím nélküli számok és lemez", [&](const fs::path& d) { writeWav16(d / "lemez.wav", 44100, audio); writeText(d / "x.cue", "FILE \"lemez.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:01:00\n"); }, 2, 1, "lemez 2" },
        { "a szülő mappára mutató FILE nem követhető", [&](const fs::path& d) { fs::create_directories(d / "b"); writeWav16(d / "a.wav", 44100, audio); writeText(d / "b" / "x.cue", simpleCue("A", "..\\a.wav")); }, 1, 0, "a" },
    };
    int no = 0;
    for (const Case& c : cases) {
        const fs::path d = base / ("e" + std::to_string(++no));
        fs::create_directories(d);
        c.make(d);
        library::MusicLibrary lib;
        scanDir(lib, d);
        const auto i = lib.snapshot();
        bool plays = true;
        for (const auto& t : i->tracks) {
            std::string p, e;
            auto dec = lib.trackPath(t.id, p) ? openDecoder(p, &e) : nullptr;
            const double len = dec ? static_cast<double>(decodeAll(*dec).size() / 2) / dec->sampleRate() : -1.0;
            if (std::abs(len - t.duration) > 1e-3 || (dec && dec->tags().title != t.title && !dec->tags().title.empty())) plays = false;
        }
        CHECK(visible(*i) == c.visible && i->wholeFiles == c.whole && (!c.title || byTitle(*i, c.title)) && plays,
              "%s: %zu szám, %zu nagy fájl; mind megnyitható, a hossz és a cím egyezik", c.name, visible(*i), i->wholeFiles);
        lib.rescan();   // a megjegyzett CUE-kkal ugyanaz
        lib.waitIdle(30000);
        if (lib.snapshot()->tracks.size() != i->tracks.size()) CHECK(false, "%s: az újrabejárás mást ad", c.name);
    }

    // két lemez azonos címmel, lemezszám nélkül: a fájlnévből (CD1, CD2)
    const fs::path d = base / "cd";
    fs::create_directories(d);
    for (const char* n : { "CD1", "CD2" }) {
        writeWav16(d / (std::string(n) + ".wav"), 44100, audio);
        writeText(d / (std::string(n) + ".cue"), simpleCue("Dupla", std::string(n) + ".wav"));
    }
    library::MusicLibrary lib;
    scanDir(lib, d);
    const auto i = lib.snapshot();
    bool order = i->albums.size() == 1 && i->albums[0].tracks.size() == 4;
    for (size_t k = 0; order && k < 4; ++k) {
        const auto& t = i->tracks[i->albums[0].tracks[k]];
        order = t.disc == static_cast<int>(k / 2 + 1) && t.track == static_cast<int>(k % 2 + 1);
    }
    CHECK(order, "CD1 + CD2: egy album, lemezenként egymás után");

    // régi gyorsítótár (a „sheet” mező nélkül): a FLAC-ot egyszer újra megnézi, és megtalálja a CUESHEET címkét
    const fs::path f = base / "regi";
    fs::create_directories(f);
    writeFlac16(f / "a.flac", 44100, audio, { "TITLE=Nagy", "CUESHEET=" + simpleCue("Benne", "a.flac") });
    std::string cache;
    {
        library::MusicLibrary l;
        l.setCacheStorage(nullptr, [&](const std::string& s) { cache = s; });
        scanDir(l, f);
        auto t = l.snapshot()->tracks[0];
        t.sheet = -1;
        t.whole = false;
        cache = library::serializeCache(*library::buildIndexFromTracks({ u8s(f) }, { t }), { u8s(f) });
    }
    library::MusicLibrary l;
    l.setCacheStorage([&] { return cache; }, nullptr);
    CHECK(cache.find("sheet") == std::string::npos && scanDir(l, f) && visible(*l.snapshot()) == 2, "régi gyorsítótárból indulva is felbontja");
}

// ---------------------------------------------------------------- [4] lejátszás

/** Lemez zenetárral, sorral és lejátszóval; a full a nagy fájl mintái. */
struct Rig {
    explicit Rig(const fs::path& root, bool dop = false) {
        scanDir(lib, root);
        out = new FakeOutput;
        out->allowDop = dop;
        p = std::make_unique<FilePlayer>(std::unique_ptr<PlayerOutput>(out));
        q = std::make_unique<PlayQueue>(*p, [this](const std::string& id, std::string& path) { return lib.trackPath(id, path); });
        const auto i = lib.snapshot();
        for (size_t t : i->albums.at(0).tracks) items.push_back(library::queueItem(i->tracks[t]));
    }
    ~Rig() { q.reset(); p.reset(); }
    library::MusicLibrary lib;
    FakeOutput* out = nullptr;
    std::unique_ptr<FilePlayer> p;
    std::unique_ptr<PlayQueue> q;
    std::vector<QueueItem> items;
};

static const uint64_t kStarts[] = { 0, 151, 262, 263, 400 };   // CUE-kocka; a 3. szám egyetlen kocka hosszú

static std::string playCue(const std::string& file) {
    std::string s = "TITLE \"L\"\nPERFORMER \"P\"\nFILE \"" + file + "\" WAVE\n";
    for (size_t i = 0; i < std::size(kStarts); ++i) {
        char b[96];
        std::snprintf(b, sizeof(b), "TRACK %02zu AUDIO\nTITLE \"t%zu\"\nINDEX 01 %02u:%02u:%02u\n", i + 1, i + 1, 0u,
                      static_cast<unsigned>(kStarts[i] / 75), static_cast<unsigned>(kStarts[i] % 75));
        s += b;
    }
    return s;
}

static void testPlayback() {
    std::printf("[4] Lejátszás: mintapontos, szünetmentes számhatárok\n");
    const fs::path base = aq_test::tempRoot("aq_cue_play");
    struct Kind { const char* name; uint32_t rate; bool flac, embedded; };
    const Kind kinds[] = { { "WAV 44,1 kHz", 44100, false, false }, { "FLAC 96 kHz", 96000, true, false },
                           { "FLAC 44,1 kHz, beágyazott", 44100, true, true }, { "WAV 32 kHz", 32000, false, false } };
    for (const Kind& k : kinds) {
        const fs::path d = base / (std::to_string(k.rate) + (k.flac ? "f" : "w") + (k.embedded ? "e" : ""));
        fs::create_directories(d);
        const size_t frames = k.rate * 7 + 123;
        const auto pcm = noise16(frames, k.rate);
        const fs::path file = d / (k.flac ? "l.flac" : "l.wav");
        if (k.flac) writeFlac16(file, k.rate, pcm, k.embedded ? std::vector<std::string>{ "CUESHEET=" + playCue("l.flac") } : std::vector<std::string>{});
        else writeWav16(file, k.rate, pcm);
        if (!k.embedded) writeText(d / "l.cue", playCue(u8s(file.filename())));
        std::vector<float> want(pcm.size());
        for (size_t i = 0; i < pcm.size(); ++i) want[i] = static_cast<float>(pcm[i]) / 32768.0f;

        Rig r(d);
        if (r.items.size() != 5) { CHECK(false, "%s: 5 szám (%zu)", k.name, r.items.size()); continue; }
        r.out->rates.push_back(32000);
        std::vector<size_t> starts;
        for (uint64_t c : kStarts) starts.push_back(static_cast<size_t>(c * k.rate / 75));

        // az egész lemez az első számtól: a kimenet bitre azonos, egyszer nyílik meg; a „most szól” a határon vált
        std::string err;
        CHECK(r.q->play(r.items, 0, &err), "%s: indul (%s)", k.name, err.c_str());
        bool titles = true;
        const auto got = pull(*r.p, *r.out, frames + 1000, [&](size_t n) {
            size_t t = 0;
            while (t + 1 < starts.size() && n >= starts[t + 1]) ++t;
            if (n < frames && r.p->info().title != "t" + std::to_string(t + 1)) titles = false;
        });
        size_t diff = 0;
        CHECK(got.size() == want.size() && same(got, want, 0, diff), "%s: az egész lemez bitre azonos a nagy fájllal (%zu / %zu keret, eltérés: %zu)", k.name,
              got.size() / 2, frames, diff);
        CHECK(r.out->opens == 1 && r.p->underruns() == 0, "%s: a kimenet egyszer nyílt meg (%d)", k.name, r.out->opens.load());
        CHECK(titles, "%s: a hallott szám a határon vált", k.name);

        // bármelyik szám indítható, a saját első mintájától
        bool each = true, lens = true;
        for (size_t t = 0; t < starts.size(); ++t) {
            r.q->play(r.items, t);
            const auto g = pull(*r.p, *r.out, 3000);
            if (g.size() != 6000 || !same(g, want, starts[t], diff)) each = false;
            const size_t end = t + 1 < starts.size() ? starts[t + 1] : frames;
            r.q->play(r.items, t);
            if (std::abs(r.p->duration() - static_cast<double>(end - starts[t]) / k.rate) > 1e-9) lens = false;
        }
        CHECK(each, "%s: mind az 5 szám a saját első mintájától indul, és folyamatosan megy tovább", k.name);
        CHECK(lens, "%s: a hossz a számé", k.name);

        // tekerés a számon belül, majd át a határon; a szám végére és a végén túlra
        r.q->play(r.items, 1);
        pull(*r.p, *r.out, 1000);
        const size_t inside = static_cast<size_t>(k.rate / 2);
        r.q->command("seek", 0.5);
        CHECK(std::abs(r.p->position() - 0.5) < 1e-6 && r.p->info().title == "t2", "%s: a pozíció a számon belüli (%.4f)", k.name, r.p->position());
        auto g = pull(*r.p, *r.out, k.rate * 2);
        CHECK(g.size() == k.rate * 4u && same(g, want, starts[1] + inside, diff), "%s: tekerés után a határon át is bitre azonos (%zu)", k.name, diff);
        r.q->play(r.items, 0);
        r.q->command("seek", 999.0);
        g = pull(*r.p, *r.out, 4000);
        CHECK(g.size() == 8000 && same(g, want, starts[1], diff), "%s: a szám végére tekerve a következő szám eleje jön (%zu)", k.name, diff);

        // a következő szám már előre be van töltve: tekerés vissza, illetve a sor szerkesztése a határ előtt
        r.q->play(r.items, 0);
        const size_t before = starts[1] - 5000;
        r.q->command("seek", static_cast<double>(before) / k.rate);
        pull(*r.p, *r.out, 100);
        waitBuffered(*r.p, k.rate / 2);
        const size_t back = static_cast<size_t>(k.rate / 10);
        r.q->command("seek", 0.1);
        g = pull(*r.p, *r.out, starts[1] + 2000 - back);
        CHECK(same(g, want, back, diff) && g.size() / 2 == starts[1] + 2000 - back, "%s: visszatekerés az előretöltött következő szám mellől (%zu)", k.name, diff);
        r.q->play(r.items, 0);
        r.q->command("seek", static_cast<double>(before) / k.rate);
        pull(*r.p, *r.out, 100);
        waitBuffered(*r.p, k.rate / 2);
        r.q->add({ r.items[4] }, false);   // ugyanaz következik: a szétdobott előretöltés után is folytonos
        g = pull(*r.p, *r.out, 9000);
        CHECK(g.size() == 18000 && same(g, want, before + 100, diff), "%s: a sor bővítése a határ előtt: folytonos (%zu)", k.name, diff);
        r.q->play(r.items, 0);
        r.q->command("seek", static_cast<double>(before) / k.rate);
        pull(*r.p, *r.out, 100);
        waitBuffered(*r.p, k.rate / 2);
        r.q->remove(1);                    // a 2. szám kiesik: az 1. után a 3. eleje jön
        g = pull(*r.p, *r.out, 4900 + 100);
        std::vector<float> a(g.begin(), g.begin() + std::min<std::ptrdiff_t>(4900 * 2, static_cast<std::ptrdiff_t>(g.size())));
        std::vector<float> b(g.begin() + static_cast<std::ptrdiff_t>(a.size()), g.end());
        size_t d2 = 0;
        CHECK(b.size() == 200 && same(a, want, before + 100, diff) && same(b, want, starts[2], d2), "%s: törölt szomszéd: a határ után a 3. szám eleje (%zu, %zu)", k.name, diff, d2);

#ifndef _WIN32
        // a lejátszó ezt tényleg használja: a hangfájl neve az indulás után eltűnik, a lemez mégis végigszól
        if (r.out->rate == 44100) {
            r.q->play(r.items, 0);
            fs::rename(file, d / "elvitt");
            g = pull(*r.p, *r.out, frames);
            fs::rename(d / "elvitt", file);
            CHECK(g.size() == want.size() && same(g, want, 0, diff), "%s: a számok a már megnyitott fájlból folytatódnak (%zu / %zu)", k.name, g.size() / 2, frames);
        }
#endif

        // egy szám ismétlése: a vége után a saját eleje
        r.q->setRepeat(PlayQueue::Repeat::One);
        r.q->play(r.items, 2);
        const size_t one = starts[3] - starts[2];
        g = pull(*r.p, *r.out, one * 3);
        bool rep = g.size() == one * 6;
        for (size_t n = 0; rep && n < 3; ++n) rep = same({ g.begin() + static_cast<std::ptrdiff_t>(n * one * 2), g.begin() + static_cast<std::ptrdiff_t>((n + 1) * one * 2) }, want, starts[2], diff);
        CHECK(rep, "%s: egyetlen kocka hosszú szám ismétlése (%zu keret)", k.name, one);
    }

    // felmintavételezéssel: a számokra bontott lemez kimenete ugyanaz, mint a nagy fájlé (a szűrő folytonos)
    {
        const fs::path d = base / "44100w";
        audioopt::AudioOptions o;
        o.upsampleRule = audioopt::UpsampleRule::Double;
        const auto run = [&](bool whole) {
            Rig r(d);
            r.p->setUpsampleOptions(o);
            if (whole) r.p->open(u8s(d / "l.wav"));
            else r.q->play(r.items, 0);
            auto g = pull(*r.p, *r.out, 88200 * 8);
            CHECK(r.p->upsampleTargetRate() == 88200 && r.out->opens == 1, "felmintavételezés 88,2 kHz-re (%s)", whole ? "nagy fájl" : "számok");
            return g;
        };
        const auto x = run(true), y = run(false);
        size_t diff = 0;
        CHECK(x.size() == y.size() && !x.empty() && same(y, x, 0, diff), "felmintavételezve is bitre azonos a nagy fájléval (%zu / %zu, %zu)", y.size() / 2, x.size() / 2, diff);
    }

    // ReplayGain: a CUE számonkénti értéke; előre másolás: kimarad, a kiírt ok „cue”
    {
        const fs::path d = base / "rg";
        fs::create_directories(d);
        writeWav16(d / "lemez.wav", 44100, noise16(44100 * 5, 9));
        writeText(d / "lemez.cue", kAlbumCue);
        Rig r(d);
        r.p->setReplayGain(1, 0.0f, false);
        r.p->setPreload(true);
        r.q->play(r.items, 0);
        const float g1 = r.p->currentGainDb();
        r.q->play(r.items, 1);
        const float g2 = r.p->currentGainDb();
        CHECK(std::abs(g1 + 3.0f) < 1e-3 && std::abs(g2 + 6.0f) < 1e-3, "ReplayGain: a szám értéke (%.2f dB), ennek híján az albumé (%.2f dB)", g1, g2);
        CHECK(r.p->preloadJson().find("\"skipped\",\"reason\":\"cue\"") != std::string::npos && !r.p->audibleIsPlainFile(), "előre másolás: %s", r.p->preloadJson().c_str());
        CHECK(r.q->mediaInfo().artist == "Vendég" && r.q->mediaInfo().album == "A \"\"Nagy\"\" Lemez", "a „most szól” előadója és albuma a CUE-ból");
    }

    // hiányzó hangfájl indításkor: érthető hiba, és a lejátszó nem ragad be
    {
        std::string err;
        CHECK(!openDecoder(u8s(base / "44100w" / "nincs.cue") + "#1", &err) && !err.empty(), "hiányzó CUE: %s", err.c_str());
        CHECK(!openDecoder(u8s(base / "44100w" / "l.cue") + "#77", &err) && !err.empty(), "nem létező szám: %s", err.c_str());
    }
}

static void testLossy() {
    std::printf("[5] MP3: számról számra ugyanaz a dekódolás, mint egyben\n");
    const char* dirEnv = std::getenv("AQ_TEST_DATA_DIR");
    const fs::path src = fs::path(dirEnv ? dirEnv : AQ_TEST_DATA_DIR) / "player_stereo44.mp3";
    const fs::path d = aq_test::tempRoot("aq_cue_mp3") / "z";
    fs::create_directories(d);
    fs::copy_file(src, d / "l.mp3", fs::copy_options::overwrite_existing);
    writeText(d / "l.cue", "TITLE \"L\"\nFILE \"l.mp3\" MP3\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:00:25\nTRACK 03 AUDIO\nINDEX 01 00:00:50\n");
    auto full = openDecoder(u8s(d / "l.mp3"));
    const auto want = decodeAll(*full);
    {
        // a következő szám ugyanazt a megnyitott dekódert viszi tovább; más szám és más lemez nem
        const std::string cue = u8s(d / "l.cue");
        auto one = openDecoder(cue + "#1");
        auto two = one ? one->openNext(cue + "#2") : nullptr;
        CHECK(two && !one->openNext(cue + "#3") && !one->openNext(cue + "#1") && !one->openNext(u8s(d / "l.mp3")) && !full->openNext(cue + "#2"),
              "csak a közvetlen folytatás nyílik a közös dekóderrel");
        // a két szám felváltva olvasva is a saját mintáit adja
        std::vector<float> a(200 * 2), b(200 * 2);
        bool ok = two != nullptr;
        for (size_t k = 0; ok && k < 5; ++k) {
            ok = one->read(a.data(), 200) == 200 && two->read(b.data(), 200) == 200;
            size_t da = 0;
            std::vector<float> pa(200 * 2);
            auto ref = openDecoder(cue + "#1");
            ref->seek(k * 200);
            ref->read(pa.data(), 200);
            ok = ok && same(a, pa, 0, da);
        }
        CHECK(ok, "felváltva olvasva mindkét szám a saját helyén marad");
    }
    Rig r(d);
    CHECK(r.items.size() == 3 && r.q->play(r.items, 0), "3 szám, indul");
    const auto got = pull(*r.p, *r.out, want.size());
    size_t diff = 0;
    CHECK(got.size() == want.size() && same(got, want, 0, diff), "az egész bitre azonos (%zu / %zu keret, %zu)", got.size() / 2, want.size() / 2, diff);
}

/** Beágyazott CUESHEET a FLAC-on kívüli formátumokban: a számok láthatók, indíthatók, és együtt a nagy fájlt adják. */
static void testEmbeddedFormats() {
    std::printf("[5b] Beágyazott CUESHEET: Ogg Vorbis, Opus, WavPack\n");
    const char* dirEnv = std::getenv("AQ_TEST_DATA_DIR");
    const fs::path data = dirEnv ? dirEnv : AQ_TEST_DATA_DIR, base = aq_test::tempRoot("aq_cue_embed");
    std::string sheet = "PERFORMER \"P\"\nTITLE \"Benne\"\nFILE \"x\" WAVE\n";
    for (int i = 0; i < 3; ++i) sheet += "TRACK 0" + std::to_string(i + 1) + " AUDIO\nTITLE \"b" + std::to_string(i + 1) + "\"\nINDEX 01 00:00:" + (i ? std::to_string(i * 25) : "00") + "\n";
    sheet += "REM " + std::string(70000, 'x') + "\n";   // a megjegyzéscsomag több lapra kerül, és a WavPack-címke is hosszú
    struct { const char* name; const char* src; const char* file; } files[] = {
        { "Ogg Vorbis", "player_stereo44.ogg", "a.ogg" }, { "Ogg Vorbis (.oga)", "player_stereo44.ogg", "a.oga" },
        { "Opus", "player_stereo48.opus", "a.opus" }, { "WavPack", "player_stereo44.wv", "a.wv" } };
    for (const auto& f : files) {
        const fs::path d = base / f.file;
        fs::create_directories(d);
        const fs::path file = d / f.file;
        bool made = true;
        if (std::string(f.file) == "a.wv") setApeTag(data / f.src, file, { { "Title", "Nagy" }, { "Cuesheet", sheet } });
        else made = addOggComment(data / f.src, file, std::string(f.file) == "a.opus" ? 2 : 3, "CUESHEET=" + sheet);
        auto full = openDecoder(u8s(file));
        if (!made || !full || full->tags().cueSheet != sheet) { CHECK(false, "%s: a tesztfájl nem készült el", f.name); continue; }
        const auto want = decodeAll(*full);
        Rig r(d);
        const auto i = r.lib.snapshot();
        CHECK(visible(*i) == 3 && i->wholeFiles == 1 && i->albums.size() == 1 && i->albums[0].title == "Benne", "%s: 3 szám egy albumban (%zu)", f.name, visible(*i));
        bool each = r.items.size() == 3;
        for (const auto& it : r.items) {
            std::string p, e;
            auto dec = r.lib.trackPath(it.id, p) ? openDecoder(p, &e) : nullptr;
            each = each && dec && dec->tags().title == it.title && !decodeAll(*dec).empty();
        }
        CHECK(each, "%s: mind a 3 szám megnyitható", f.name);
        const bool ok = r.q->play(r.items, 0);
        const auto got = pull(*r.p, *r.out, want.size());
        size_t diff = 0;
        CHECK(ok && got.size() == want.size() && same(got, want, 0, diff), "%s: a lemez bitre azonos a nagy fájllal (%zu / %zu, %zu)", f.name, got.size() / 2, want.size() / 2, diff);
    }
}

/** Az átnézés pontjai: túlvezérlés elleni védelem, tekerés a végére lefelé alakításnál, gyökérként is megadott almappa. */
static void testReview() {
    std::printf("[5c] ReplayGain-védelem, tekerés a szám végére, almappa gyökérként, hosszkorlátok\n");
    const fs::path base = aq_test::tempRoot("aq_cue_review");
    const auto audio = noise16(44100 * 3, 4);
    const auto lin = [](float db) { return std::pow(10.0f, db / 20.0f); };
    const auto gainOf = [&](const std::string& path, int mode) {
        auto* o = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(o) };
        p.setReplayGain(mode, 0.0f, /*preventClip=*/true);
        return p.open(path) ? lin(p.currentGainDb()) : -1.0f;
    };
    {
        const fs::path d = base / "rg";
        fs::create_directories(d);
        const std::string body = simpleCue("A", "a.flac");
        writeFlac16(d / "a.flac", 44100, audio, { "REPLAYGAIN_TRACK_GAIN=+2.00 dB", "REPLAYGAIN_TRACK_PEAK=0.950000" });
        writeText(d / "a.cue", "REM REPLAYGAIN_ALBUM_GAIN +4.00 dB\nREM REPLAYGAIN_ALBUM_PEAK 0.900000\n" + body);
        float g = gainOf(u8s(d / "a.cue") + "#1", 1);
        CHECK(std::abs(g - 1.0f / 0.9f) < 1e-3, "szám mód, csak albumérték: az album csúcsa véd (%.3f, várt 1,111)", g);
        writeText(d / "a.cue", "REM REPLAYGAIN_ALBUM_GAIN +4.00 dB\n" + body);
        g = gainOf(u8s(d / "a.cue") + "#1", 2);
        CHECK(std::abs(g - 1.0f / 0.95f) < 1e-3, "a CUE csak erősítést ad: a fájl csúcsa marad érvényben (%.3f, várt 1,053)", g);
        writeText(d / "a.cue", body.substr(0, body.find("INDEX")) + "REM REPLAYGAIN_TRACK_GAIN +4.00 dB\n" + body.substr(body.find("INDEX")));
        g = gainOf(u8s(d / "a.cue") + "#1", 1);
        CHECK(std::abs(g - 1.0f / 0.95f) < 1e-3, "a szám erősítése csúcs nélkül: a fájl csúcsa véd (%.3f, várt 1,053)", g);
        writeFlac16(d / "b.flac", 44100, audio, { "REPLAYGAIN_ALBUM_GAIN=+4.00 dB", "REPLAYGAIN_ALBUM_PEAK=0.900000" });
        g = gainOf(u8s(d / "b.flac"), 1);
        CHECK(std::abs(g - 1.0f / 0.9f) < 1e-3, "sima fájl, szám mód, csak albumérték: az album csúcsa véd (%.3f, várt 1,111)", g);
    }
    {
        // 96 kHz-es fájl páratlan hosszal egy 48 kHz-es kimeneten: a szám vége felfelé kerekítve a fájlon túl esik
        const fs::path d = base / "le";
        fs::create_directories(d);
        writeWav16(d / "a.wav", 96000, noise16(96000 * 3 + 1, 6));
        writeText(d / "a.cue", simpleCue("A", "a.wav"));
        auto dec = openDecoder(u8s(d / "a.cue") + "#2");
        float x[4];
        CHECK(dec && dec->seek(dec->totalFrames() + 1) && dec->read(x, 2) == 0, "a szám végén túlra tekerve a végén áll");
        Rig r(d);
        r.out->rates = { 44100, 48000 };
        audioopt::AudioOptions o;
        o.upsampleRule = audioopt::UpsampleRule::Off;
        o.downsampleEngine = 0;
        r.p->setUpsampleOptions(o);
        r.q->play(r.items, 1);
        pull(*r.p, *r.out, 1000);
        r.q->command("seek", 999.0);
        CHECK(r.p->streamRate() == 48000 && r.p->position() > r.p->duration() - 0.01, "lefelé alakításnál a szám végére tekerve nem indul elölről (%.3f / %.3f, %u Hz)",
              r.p->position(), r.p->duration(), r.p->streamRate());
    }
    for (const bool childFirst : { false, true }) {
        const fs::path d = base / (childFirst ? "gyoker1" : "gyoker2");
        fs::create_directories(d / "Kep");
        writeWav16(d / "Kep" / "a.wav", 44100, audio);
        writeText(d / "x.cue", simpleCue("A", "Kep/a.wav"));
        library::MusicLibrary lib;
        lib.setRoots(childFirst ? std::vector<std::string>{ u8s(d / "Kep"), u8s(d) } : std::vector<std::string>{ u8s(d), u8s(d / "Kep") });
        lib.waitIdle(30000);
        const auto i = lib.snapshot();
        size_t total = 0;
        for (size_t f : i->roots) total = std::max(total, i->folders[f].totalTracks);
        CHECK(visible(*i) == 2 && i->wholeFiles == 1 && total == 2, "az almappa is gyökér, %s: a CUE érvényes (%zu szám, a mappa száma %zu)",
              childFirst ? "a szülője előtt" : "a szülője után", visible(*i), total);
    }
    {
        // hosszú szövegek és sok FILE: a CUE mérete nem sokszorozódik a számokban
        std::string longTitle;
        while (longTitle.size() < 300000) longTitle += "ő";
        cue::Sheet s;
        const bool ok = cue::parse("TITLE \"" + longTitle + "\"\nPERFORMER \"" + longTitle + "\"\nFILE \"a\" WAVE\nTRACK 01 AUDIO\nTITLE \"x" + longTitle + "\"\nINDEX 01 00:00:00\n", s);
        const auto whole = [](const std::string& t) { return t.size() <= 1024 && t.size() > 1000 && (static_cast<uint8_t>(t.back()) & 0xC0) == 0x80 && static_cast<uint8_t>(t[t.size() - 2]) == 0xC5; };
        CHECK(ok && whole(s.title) && whole(s.performer) && whole(s.tracks[0].title), "a szövegek legfeljebb 1024 bájtosak, egész betűnél vágva (%zu, %zu)", s.title.size(), s.tracks[0].title.size());
        std::string many;
        for (int i = 0; i < 300; ++i) many += "FILE \"a\" WAVE\n";
        CHECK(!cue::parse(many + "TRACK 01 AUDIO\nINDEX 01 00:00:00\n", s), "255-nél több FILE: elutasítva");
        // érvénytelen UTF-8: helyettesítő kódpont, túlhosszú alak, a tartományon túl; a kimenet mindig érvényes UTF-8
        std::string out;
        for (const char* bad : { "\xED\xA0\x80", "\xE0\x80\xAF", "\xF0\x80\x80\xAF", "\xF4\x90\x80\x80", "\xC0\xAF" })
            CHECK(cue::toUtf8(std::string("a") + bad, out) && out.find(bad) == std::string::npos, "érvénytelen UTF-8 nem megy át változatlanul (%zu bájt)", std::strlen(bad));
        CHECK(cue::toUtf8("\xED\x9F\xBF\xEE\x80\x80\xF0\x90\x80\x80", out) && out == "\xED\x9F\xBF\xEE\x80\x80\xF0\x90\x80\x80", "az érvényes szélső kódpontok változatlanok");
    }
    {
        const fs::path d = base / "szoveg";
        fs::create_directories(d);
        writeFlac16(d / "a.flac", 44100, audio, { "LYRICS=[00:01.00]egy\n[00:02.00]két", "SYNCEDLYRICS=[00:01.00]egy" });
        writeText(d / "a.cue", simpleCue("A", "a.flac"));
        auto whole = openDecoder(u8s(d / "a.flac")), part = openDecoder(u8s(d / "a.cue") + "#1");
        CHECK(whole && part && !whole->tags().lyrics.empty() && part->tags().lyrics.empty() && part->tags().lyricsSynced.empty(),
              "a CUE-szám nem örökli az egész lemez dalszövegét");
    }
    {
        PhoneCache pc(u8s(aq_test::tempRoot("aq_cue_phone2")));
        writeWav16(base / "szam", 44100, audio);
        writeWav16(base / "x.mp3", 44100, audio);
        std::string out;
        pc.setAlias("p_1", u8s(base / "szam") + "#2");
        pc.setAlias("p_2", u8s(base / "x.mp3") + "#2");
        pc.setAlias("p_3", u8s(base / "rg" / "a.cue") + "#2");
        CHECK(!pc.resolve("p_1", out) && !pc.resolve("p_2", out) && pc.resolve("p_3", out), "telefonos szám: a '#' csak valódi virtuális útvonalnál választja el a fájlt");
    }
}

static void testDsd() {
    std::printf("[6] DSD + CUE: DoP és PCM\n");
    const fs::path d = aq_test::tempRoot("aq_cue_dsd") / "z";
    fs::create_directories(d);
    constexpr uint32_t kRate = 2822400;
    const size_t bytes = kRate / 8 * 2;   // 2 s
    std::vector<std::vector<uint8_t>> raw(2, std::vector<uint8_t>(bytes));
    uint32_t s = 77;
    for (auto& ch : raw) for (auto& b : ch) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; b = static_cast<uint8_t>(s >> 11); }
    writeDsf(d / "l.dsf", kRate, raw);
    writeText(d / "l.cue", "TITLE \"L\"\nFILE \"l.dsf\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:00:31\nTRACK 03 AUDIO\nINDEX 01 00:01:10\n");
    {
        Rig r(d, true);
        r.p->setDsdDop(true);
        CHECK(r.items.size() == 3 && r.q->play(r.items, 1) && r.p->isDopActive() && r.p->dopDsdRate() == kRate, "a 2. szám DoP-ban indul");
        CHECK(std::abs(r.p->duration() - (85.0 - 31) / 75) < 1e-6, "a hossz a számé (%.4f)", r.p->duration());
        const size_t start = 31 * 2352, want = bytes / 2 - start;   // DoP-keret: 2 bájt csatornánként
        std::vector<int32_t> got, blk(480 * 2);
        while (got.size() / 2 < want) {
            waitBuffered(*r.p, 480);
            const size_t n = std::min<size_t>(480, r.p->bufferedFrames());
            if (n == 0 || !r.out->pullDop(blk.data(), n)) break;
            got.insert(got.end(), blk.begin(), blk.begin() + static_cast<std::ptrdiff_t>(n * 2));
        }
        bool ok = got.size() / 2 == want, marker = true;
        for (size_t i = 0; ok && i < want; ++i)
            for (size_t c = 0; c < 2; ++c) {
                const uint32_t w = static_cast<uint32_t>(got[i * 2 + c]);
                if ((w & 0xFFFFu) != (uint32_t(raw[c][(start + i) * 2]) << 8 | raw[c][(start + i) * 2 + 1])) ok = false;
                if (((w >> 16) & 0xFFu) != (i % 2 ? 0xFAu : 0x05u)) marker = false;
            }
        CHECK(ok && marker && r.out->opens == 1, "DoP: a 2. és a 3. szám minden DSD-bitje a helyén, a határon is (%zu / %zu keret)", got.size() / 2, want);
        r.p->setDsdDop(false);
        CHECK(!r.p->isDopActive() && r.p->hasTrack(), "a DoP kikapcsolása a szóló CUE-számon is hat");
    }
    auto full = openDecoder(u8s(d / "l.dsf"));
    const auto want = decodeAll(*full);
    Rig r(d);
    r.q->play(r.items, 0);
    const auto got = pull(*r.p, *r.out, want.size());
    size_t diff = 0;
    CHECK(got.size() == want.size() && same(got, want, 0, diff), "PCM-re alakítva is bitre azonos (%zu / %zu, %zu)", got.size() / 2, want.size() / 2, diff);
}

/**
 * Kézi mérés: n FLAC-fájl bejárása. „Régi gyorsítótár”: az 5.5.0 utáni első bejárás (minden FLAC újranyitása a CUESHEET
 * miatt); „friss gyorsítótár”: a további bejárások (ahogy eddig is). „Lemezről” (Linux): a fájlok tartalma előtte kikerül a
 * rendszer memóriájából, így a megnyitás valóban a lemezről olvas.
 */
static void dropFromMemory(const fs::path& root) {
#ifdef __linux__
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        if (!e.is_regular_file()) continue;
        const int fd = ::open(e.path().c_str(), O_RDONLY);
        if (fd < 0) continue;
        ::fdatasync(fd);
        ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
        ::close(fd);
    }
#else
    (void)root;
#endif
}

static int measure(size_t n, const fs::path& root) {
    std::vector<std::string> tags{ "ARTIST=E", "ALBUM=A" };
    const auto pcm = noise16(44100 / 5, 5);
    std::error_code ec;
    for (size_t i = 0; i < n; ++i) {
        const fs::path d = root / ("album" + std::to_string(i / 12));
        if (i % 12 == 0) fs::create_directories(d, ec);
        const fs::path f = d / ("szam" + std::to_string(i % 12) + ".flac");
        if (!fs::exists(f, ec)) writeFlac16(f, 44100, pcm, tags);
    }
    std::string cache;
    const auto run = [&](const char* name, bool load) {
        library::MusicLibrary lib;
        const std::string doc = cache;
        lib.setCacheStorage([&] { return load ? doc : std::string(); }, [&](const std::string& s) { cache = s; });
        lib.setScanStartDelay(std::chrono::milliseconds(0));
        const auto t0 = std::chrono::steady_clock::now();
        scanDir(lib, root);
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%-36s %6zu szám  %.3f s\n", name, lib.snapshot()->tracks.size(), sec);
    };
    run("gyorsítótár nélkül", false);
    for (int k = 0; k < 3; ++k) run("friss gyorsítótár", true);
    for (int k = 0; k < 3; ++k) {
        for (size_t p = cache.find(",\"sheet\":false"); p != std::string::npos; p = cache.find(",\"sheet\":false", p)) cache.erase(p, 14);
        run("régi gyorsítótár (a frissítés után)", true);
    }
    run("friss gyorsítótár", true);
    for (int k = 0; k < 2; ++k) {
        dropFromMemory(root);
        run("friss gyorsítótár, lemezről", true);
        for (size_t p = cache.find(",\"sheet\":false"); p != std::string::npos; p = cache.find(",\"sheet\":false", p)) cache.erase(p, 14);
        dropFromMemory(root);
        run("régi gyorsítótár, lemezről", true);
    }
    // sok CUE egyetlen mappában: a bejárás a mappát egyszer listázza
    const fs::path flat = root / "egy-mappa";
    fs::create_directories(flat, ec);
    for (size_t i = 0; i < 1000; ++i) {
        const std::string name = "lemez" + std::to_string(i);
        writeWav16(flat / (name + ".wav"), 44100, noise16(44100 * 2 + 10, 5));
        writeText(flat / (name + ".cue"), "TITLE \"" + name + "\"\nFILE \"" + name + ".wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:01:00\n");
    }
    run("+ 1000 CUE egy mappában, először", true);
    run("+ 1000 CUE egy mappában, másodszor", true);
    return 0;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 2 && std::strcmp(argv[1], "nyitas") == 0) {   // kézi mérés: egy szám megnyitása és első mintái
        for (int k = 0; k < 3; ++k) {
            const auto t0 = std::chrono::steady_clock::now();
            std::string err;
            auto d = openDecoder(argv[2], &err);
            std::vector<float> x(4096 * 8);
            const size_t n = d ? d->read(x.data(), 4096) : 0;
            std::printf("megnyitás és az első %zu keret: %.3f s, hossz %.1f s %s\n", n, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(),
                        d ? static_cast<double>(d->totalFrames()) / d->sampleRate() : 0.0, err.c_str());
        }
        return 0;
    }
    if (argc > 3 && std::strcmp(argv[1], "meres") == 0) return measure(static_cast<size_t>(std::atoi(argv[2])), argv[3]);
    std::printf("Egy fájlba mentett lemez (CUE)\n");
    testParse();
    testLibrary();
    testLibraryFiles();
    testPlayback();
    testLossy();
    testEmbeddedFormats();
    testReview();
    testDsd();
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
