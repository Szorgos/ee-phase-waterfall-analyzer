// A 2.x beépített lejátszójának tesztje: dekóderek (FLAC, WAV, MP3, Ogg Vorbis), címkék és borító, tekerés,
// a lejátszó viselkedése (bitpontos kimenet, tekerés, szünet, a szám vége, újraindítás), lekeverés, zenetár,
// lejátszási sor (szünetmentes váltás, eltérő mintavétel, következő / előző, mentés), hibás fájl.
// A tesztfájlok: tests/data/player_* (tools/make_player_test_data.py); a WAV-okat a teszt maga állítja elő.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "audio_decoder.hpp"
#include "chain_player_dsp.hpp"
#include "file_player.hpp"
#include "library_bridge.hpp"
#include "music_library.hpp"
#include "play_queue.hpp"
#include "play_stats.hpp"
#include "preload_copy.hpp"
#include "playlists.hpp"
#include "smart_lists.hpp"
#include "test_flac32.hpp"
#include "test_tmpdir.hpp"
#include "volume_store.hpp"
#include "wavpack.h"
#include "xaac_frames.hpp"
#ifdef _WIN32
#include "../windows/engine/player_output_wasapi.hpp"
#else
#include <csignal>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace ee_analyzer;
using namespace ee_analyzer::player;
namespace fs = std::filesystem;

static int g_fail = 0;
static int g_skip = 0;   // a gép miatt nem mérhető részek: nem hiba, de nem is siker
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)
thread_local volatile bool g_rtTrackAlloc = false;
std::atomic<uint64_t> g_rtAllocCount{0};

void* operator new(std::size_t size) {
    if (g_rtTrackAlloc) g_rtAllocCount.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

static constexpr double kPi = 3.14159265358979323846;
// A tesztfájlok mappája: a fordításkor megadott, vagy az AQ_TEST_DATA_DIR környezeti változó (pl. ha a Windows-os
// tesztprogram más gépen fut, mint ahol fordult)
static const std::string kData = std::getenv("AQ_TEST_DATA_DIR") ? std::getenv("AQ_TEST_DATA_DIR") : AQ_TEST_DATA_DIR;

/** Goertzel Hann-ablakkal: az f frekvencia amplitúdója egy csatornán (ch / chans) a [from, from+n) szakaszon. */
static double toneAmp(const std::vector<float>& x, size_t chans, size_t ch, size_t from, size_t n, double f, double sr) {
    std::complex<double> acc(0, 0);
    for (size_t i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / (n - 1));
        acc += w * x[(from + i) * chans + ch] * std::polar(1.0, -2 * kPi * f * i / sr);
    }
    return 2.0 * std::abs(acc) / (n * 0.5);
}

static std::vector<float> decodeAll(AudioDecoder& d) {
    std::vector<float> out, buf(4096 * d.channels());
    for (;;) {
        const size_t got = d.read(buf.data(), 4096);
        if (!got) break;
        out.insert(out.end(), buf.begin(), buf.begin() + got * d.channels());
    }
    return out;
}

/** 32 bites lebegőpontos WAV írása (interleaved). */
static void writeWavFloat(const std::string& path, uint32_t rate, uint16_t ch, const std::vector<float>& x) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 4);
    f.write("RIFF", 4); u32(36 + data); f.write("WAVEfmt ", 8); u32(16); u16(3); u16(ch); u32(rate);
    u32(rate * ch * 4); u16(static_cast<uint16_t>(ch * 4)); u16(32); f.write("data", 4); u32(data);
    f.write(reinterpret_cast<const char*>(x.data()), data);
}

static std::vector<uint8_t> readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static std::string tmpPath(const char* name) { return (aq_test::tempRoot("aq_player") / name).string(); }

/** Próba-kimenet: a render csak a pull() hívására fut, a zár alatt (mint a PipeWire hurok szálán). */
class FakeOutput : public PlayerOutput {
public:
    bool open(uint32_t sr, RenderFn r, std::string*) override {
        std::lock_guard<std::mutex> l(m);
        rate = sr; render = std::move(r); renderDop = nullptr; dopMode = false; opened = true; active = false; ++opens;
        return true;
    }
    bool openDop(uint32_t sr, RenderDopFn r, std::string* err) override {
        if (!allowDop) {
            if (err) *err = dopFailReason;
            return false;
        }
        std::lock_guard<std::mutex> l(m);
        rate = sr; render = nullptr; renderDop = std::move(r); dopMode = true; opened = true; active = false; ++opens;
        return true;
    }
    std::atomic<int> opens{0};   // hányszor nyílt új hangfolyam (szünetmentes váltásnál nem nő)
    void close() override { std::lock_guard<std::mutex> l(m); render = nullptr; renderDop = nullptr; dopMode = false; opened = false; active = false; }
    void setActive(bool a) override { std::lock_guard<std::mutex> l(m); active = a; }
    void lock() override { m.lock(); }
    void unlock() override { m.unlock(); }
    void flush() override { ++flushes; }
    uint64_t consumedFrames() const override { return consumed.load(); }
    /** Kizárólagos módot játszik el (a lejátszó mintavétel-váltáskor csenddel kezd). */
    bool settle = false;
    bool settlesOnRateChange() const override { return settle; }
    bool allowDop = false;
    std::string dopFailReason = "format";
    bool dopMode = false;
    /** A „hangeszköz” által már megszólaltatott keretek (UINT64_MAX: nem ismert, mint a PipeWire-nél). */
    std::atomic<uint64_t> consumed{UINT64_MAX};
    int flushes = 0;
    /** false: a hangfolyam nem fut (szünet / leállítva), ilyenkor a render nem hívódik. */
    bool pull(float* s, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (!opened || !active || dopMode || !render) return false;
        render(s, n);
        return true;
    }
    bool pullDop(int32_t* s, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (!opened || !active || !dopMode || !renderDop) return false;
        renderDop(s, n);
        return true;
    }
    std::mutex m;
    uint32_t rate = 0;
    bool opened = false, active = false;
    RenderFn render;
    RenderDopFn renderDop;
};

/** Megvárja, amíg legalább n keret van a pufferben (vagy a fájl végét). */
static void waitBuffered(const FilePlayer& p, size_t n) {
    for (int i = 0; i < 2000 && p.bufferedFrames() < n && !p.decodeAtEnd(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

static bool waitState(const FilePlayer& p, FilePlayer::State s) {
    for (int i = 0; i < 1000 && p.state() != s; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return p.state() == s;
}

/** n keret kivétele 512-es blokkokban (sztereó). */
static std::vector<float> pullFrames(FilePlayer& p, FakeOutput& o, size_t n) {
    std::vector<float> out;
    std::vector<float> blk(512 * 2);
    while (out.size() < n * 2) {
        const size_t k = std::min<size_t>(512, n - out.size() / 2);
        waitBuffered(p, k);
        if (!o.pull(blk.data(), k)) break;
        out.insert(out.end(), blk.begin(), blk.begin() + k * 2);
    }
    return out;
}

/** n DoP-keret kivétele 512-es blokkokban (sztereó 24 bites szavak). */
static std::vector<int32_t> pullDopFrames(FilePlayer& p, FakeOutput& o, size_t n) {
    std::vector<int32_t> out;
    std::vector<int32_t> blk(512 * 2);
    while (out.size() < n * 2) {
        const size_t k = std::min<size_t>(512, n - out.size() / 2);
        waitBuffered(p, k);
        if (!o.pullDop(blk.data(), k)) break;
        out.insert(out.end(), blk.begin(), blk.begin() + k * 2);
    }
    return out;
}

static void testDecoders() {
    std::printf("[1] Dekóderek: szint, frekvencia, hossz, címkék (bal: 440 Hz 0,5; jobb: 1000 Hz 0,25)\n");
    struct Case { const char* file; uint32_t rate, ch; uint64_t frames; uint64_t frameTol; double tolDb; const char* title; };
    const Case cases[] = {
        { "player_stereo44.flac", 44100, 2, 44100, 0, 0.01, "Sztereó FLAC" },
        { "player_mono48.flac", 48000, 1, 24000, 0, 0.01, "Monó FLAC 24 bit" },
        { "player_stereo44.ogg", 44100, 2, 44100, 0, 0.3, "Sztereó Ogg" },
        { "player_stereo44.mp3", 44100, 2, 44100, 1152, 0.3, "Sztereó MP3" },
        { "player_stereo44.m4a", 44100, 2, 44100, 0, 0.01, "Sztereó ALAC" },
        { "player_stereo48.opus", 48000, 2, 48000, 384, 0.5, "Sztereó Opus" },
        { "player_stereo44.wv", 44100, 2, 44100, 0, 0.01, "Sztereó WavPack" },
    };
    for (const Case& c : cases) {
        std::string err;
        auto d = openDecoder(kData + "/" + c.file, &err);
        if (!d) { CHECK(false, "%s: nem nyitható (%s)", c.file, err.c_str()); continue; }
        const std::vector<float> x = decodeAll(*d);
        const uint64_t got = x.size() / c.ch;
        const auto diff = [](uint64_t a, uint64_t b) { return a > b ? a - b : b - a; };
        CHECK(d->sampleRate() == c.rate && d->channels() == c.ch && diff(d->totalFrames(), c.frames) <= c.frameTol &&
              diff(got, d->totalFrames()) <= c.frameTol,
              "%s: %u Hz, %u csatorna, hossz %llu keret (jelzett %llu, várt %llu)", c.file, d->sampleRate(), d->channels(),
              static_cast<unsigned long long>(got), static_cast<unsigned long long>(d->totalFrames()),
              static_cast<unsigned long long>(c.frames));
        const size_t from = static_cast<size_t>(c.rate / 4), n = static_cast<size_t>(c.rate / 4);
        const double l440 = 20 * std::log10(toneAmp(x, c.ch, 0, from, n, 440, c.rate) / 0.5);
        const double lLeak = 20 * std::log10(toneAmp(x, c.ch, 0, from, n, 1000, c.rate) / 0.5 + 1e-12);
        if (c.ch == 2) {
            const double r1k = 20 * std::log10(toneAmp(x, c.ch, 1, from, n, 1000, c.rate) / 0.25);
            const double rLeak = 20 * std::log10(toneAmp(x, c.ch, 1, from, n, 440, c.rate) / 0.25 + 1e-12);
            CHECK(std::abs(l440) < c.tolDb && std::abs(r1k) < c.tolDb && lLeak < -40 && rLeak < -40,
                  "%s: bal 440 Hz %+.3f dB, jobb 1 kHz %+.3f dB, áthallás %.0f / %.0f dB", c.file, l440, r1k, lLeak, rLeak);
        } else {
            CHECK(std::abs(l440) < c.tolDb, "%s: 440 Hz %+.3f dB", c.file, l440);
        }
        const TrackTags& t = d->tags();
        CHECK(t.title == c.title && t.artist == "Aqulify Teszt" && t.album == "Szinuszok",
              "%s: címkék: \"%s\" / \"%s\" / \"%s\"", c.file, t.title.c_str(), t.artist.c_str(), t.album.c_str());
    }
}

static void testSeek() {
    std::printf("[2] Tekerés: a megadott keretnél folytatódik (a teljes dekódolással összevetve)\n");
    const char* files[] = { "player_stereo44.flac", "player_stereo44.ogg", "player_stereo44.mp3", "player_stereo44.m4a", "player_stereo48.opus", "player_stereo44.wv" };
    for (const char* f : files) {
        auto full = openDecoder(kData + "/" + f);
        auto d = openDecoder(kData + "/" + f);
        if (!full || !d) { CHECK(false, "%s: nem nyitható", f); continue; }
        const std::vector<float> all = decodeAll(*full);
        const uint64_t at = (std::string(f).find("48") != std::string::npos) ? 24000 : 22050;
        std::vector<float> part(2048 * 2);
        const bool ok = d->seek(at);
        const size_t got = ok ? d->read(part.data(), 2048) : 0;
        double maxDiff = 0;
        for (size_t i = 0; i < got * 2 && at * 2 + i < all.size(); ++i)
            maxDiff = std::max(maxDiff, static_cast<double>(std::abs(part[i] - all[at * 2 + i])));
        const double tol = (std::string(f).find("opus") != std::string::npos) ? 0.15 : 1e-4;
        CHECK(ok && got == 2048 && maxDiff < tol, "%s: tekerés a %llu. keretre, legnagyobb eltérés %.2e (tűrés %.2e)", f,
              static_cast<unsigned long long>(at), maxDiff, tol);
    }
}

// ---------------------------------------------------------------- szintetikus címkék

static void be32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 3; i >= 0; --i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }

static std::vector<uint8_t> id3Frame23(const char* id, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> f(id, id + 4);
    be32(f, static_cast<uint32_t>(body.size()));
    f.push_back(0); f.push_back(0);
    f.insert(f.end(), body.begin(), body.end());
    return f;
}

static std::vector<uint8_t> id3Tag23(const std::vector<std::vector<uint8_t>>& frames) {
    std::vector<uint8_t> body;
    for (const auto& f : frames) body.insert(body.end(), f.begin(), f.end());
    std::vector<uint8_t> tag = { 'I', 'D', '3', 3, 0, 0 };
    const uint32_t n = static_cast<uint32_t>(body.size());
    tag.push_back((n >> 21) & 0x7f); tag.push_back((n >> 14) & 0x7f); tag.push_back((n >> 7) & 0x7f); tag.push_back(n & 0x7f);
    tag.insert(tag.end(), body.begin(), body.end());
    return tag;
}

static std::vector<uint8_t> apic(uint8_t type, const std::string& data) {
    std::vector<uint8_t> b = { 0 };                                   // Latin-1
    const std::string mime = "image/jpeg";
    b.insert(b.end(), mime.begin(), mime.end()); b.push_back(0);
    b.push_back(type);
    b.push_back('x'); b.push_back(0);                                  // leírás
    b.insert(b.end(), data.begin(), data.end());
    return b;
}

static void testTags() {
    std::printf("[3] Címkék és borító: ID3v2 (UTF-16, Latin-1, előlap), FLAC PICTURE, Vorbis METADATA_BLOCK_PICTURE\n");
    // TIT2: UTF-16 BOM-mal „Árvíztűrő”; TPE1: Latin-1 „Teszt é”; két kép: előbb egy „egyéb” (0), aztán az előlap (3)
    std::vector<uint8_t> title = { 1, 0xFF, 0xFE };
    for (char16_t c : std::u16string(u"Árvíztűrő")) { title.push_back(c & 0xff); title.push_back(c >> 8); }
    const std::vector<uint8_t> artist = { 0, 'T', 'e', 's', 'z', 't', ' ', 0xE9 };
    const std::string otherPic = "\xFF\xD8\xFF" "egyeb", frontPic = "\xFF\xD8\xFF" "eloap-kep";
    const std::vector<uint8_t> tag = id3Tag23({ id3Frame23("TIT2", title), id3Frame23("TPE1", artist),
                                                id3Frame23("APIC", apic(0, otherPic)), id3Frame23("APIC", apic(3, frontPic)) });
    TrackTags t;
    detail::parseId3v2(tag.data(), tag.size(), t);
    CHECK(t.title == "Árvíztűrő" && t.artist == "Teszt é" && t.artMime == "image/jpeg" && t.art == frontPic,
          "ID3v2.3: cím \"%s\", előadó \"%s\", borító %zu bájt (%s, az előlap)", t.title.c_str(), t.artist.c_str(),
          t.art.size(), t.artMime.c_str());

    // Az MP3 elé illesztett címke: a dekóder is ezt látja, a lejátszó a borítót azonosítóval adja
    std::vector<uint8_t> mp3 = readFile(kData + "/player_stereo44.mp3");
    // a fájl saját (libsndfile) ID3v2 címkéje helyett a fenti
    if (mp3.size() > 10 && std::memcmp(mp3.data(), "ID3", 3) == 0) {
        const size_t old = 10 + ((size_t(mp3[6]) << 21) | (size_t(mp3[7]) << 14) | (size_t(mp3[8]) << 7) | mp3[9]);
        mp3.erase(mp3.begin(), mp3.begin() + static_cast<long>(std::min(old, mp3.size())));
    }
    mp3.insert(mp3.begin(), tag.begin(), tag.end());
    const std::string path = tmpPath("aq_player_tag.mp3");
    { std::ofstream f(path, std::ios::binary); f.write(reinterpret_cast<const char*>(mp3.data()), static_cast<long>(mp3.size())); }
    auto d = openDecoder(path);
    CHECK(d && d->tags().title == "Árvíztűrő" && d->tags().art == frontPic && d->totalFrames() > 40000,
          "MP3 a címkével: cím és borító a dekóderből, a hang ettől függetlenül dekódolható");
    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    p.open(path);
    const media::Info mi = p.info();
    std::string mime, bytes;
    CHECK(mi.available && mi.app == "Aqulify" && mi.title == "Árvíztűrő" && !mi.artId.empty() &&
          p.art(mi.artId, mime, bytes) && bytes == frontPic && !p.art("mas", mime, bytes),
          "lejátszó: „most szól” Aqulify, a borító az azonosítójával kérhető (%s)", mi.artId.c_str());
    p.stop();
    d.reset();                 // Windowson a nyitott fájl nem törölhető
    std::error_code ec;
    fs::remove(path, ec);

    // FLAC PICTURE blokk és ugyanez base64-ben Vorbis-megjegyzésként (Ogg / Opus borító)
    std::vector<uint8_t> pic;
    be32(pic, 3); be32(pic, 9); for (char c : std::string("image/png")) pic.push_back(static_cast<uint8_t>(c));
    be32(pic, 0); be32(pic, 1); be32(pic, 1); be32(pic, 24); be32(pic, 0); be32(pic, 4);
    for (char c : std::string("\x89PNG")) pic.push_back(static_cast<uint8_t>(c));
    std::string m2, b2;
    uint32_t type = 0;
    CHECK(detail::parseFlacPicture(pic.data(), pic.size(), m2, b2, type) && m2 == "image/png" && b2 == "\x89PNG" && type == 3,
          "FLAC PICTURE: %s, %zu bájt, típus %u", m2.c_str(), b2.size(), type);
    static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string enc;
    for (size_t i = 0; i < pic.size(); i += 3) {
        const uint32_t v = (uint32_t(pic[i]) << 16) | (i + 1 < pic.size() ? uint32_t(pic[i + 1]) << 8 : 0) | (i + 2 < pic.size() ? pic[i + 2] : 0);
        enc += b64[(v >> 18) & 63]; enc += b64[(v >> 12) & 63];
        enc += i + 1 < pic.size() ? b64[(v >> 6) & 63] : '='; enc += i + 2 < pic.size() ? b64[v & 63] : '=';
    }
    TrackTags vt;
    const std::string c1 = "title=Kis betűs kulcs", c2 = "METADATA_BLOCK_PICTURE=" + enc, c3 = "ALBUMARTIST=Album Előadó";
    detail::applyVorbisComment(c1.data(), c1.size(), vt);
    detail::applyVorbisComment(c2.data(), c2.size(), vt);
    detail::applyVorbisComment(c3.data(), c3.size(), vt);
    const std::string c4 = "TRACKNUMBER=3/12", c5 = "DISCNUMBER=2", c6 = "DATE=1999-05-01";
    detail::applyVorbisComment(c4.data(), c4.size(), vt);
    detail::applyVorbisComment(c5.data(), c5.size(), vt);
    detail::applyVorbisComment(c6.data(), c6.size(), vt);
    detail::finalizeTags(vt);
    CHECK(vt.title == "Kis betűs kulcs" && vt.albumArtist == "Album Előadó" && vt.artist == "Album Előadó" &&
          vt.art == "\x89PNG" && vt.artMime == "image/png" && vt.track == 3 && vt.disc == 2 && vt.year == 1999,
          "Vorbis-megjegyzés: kis betűs kulcs, ALBUMARTIST (előadó nélkül az előadó helyén), sorszám 3/12 -> %d, "
          "lemez %d, év %d, base64 borító", vt.track, vt.disc, vt.year);

    auto dm4a = openDecoder(kData + "/player_stereo44.m4a");
    CHECK(dm4a && dm4a->tags().title == "Sztereó ALAC" && dm4a->tags().artist == "Aqulify Teszt" &&
          dm4a->tags().album == "Szinuszok" && dm4a->tags().year == 2026 && dm4a->tags().track == 1 &&
          dm4a->tags().genre == "Acoustic",
          "ALAC / M4A címkék: \"%s\" / \"%s\" / \"%s\" (2026, %s, #%d)",
          dm4a ? dm4a->tags().title.c_str() : "", dm4a ? dm4a->tags().artist.c_str() : "",
          dm4a ? dm4a->tags().album.c_str() : "", dm4a ? dm4a->tags().genre.c_str() : "",
          dm4a ? dm4a->tags().track : 0);
}

static void testPlayer() {
    std::printf("[4] Lejátszó: bitpontos kimenet, pozíció, tekerés, szünet, a szám vége, újraindítás\n");
    const uint32_t sr = 48000;
    const size_t n = 2 * sr;
    std::vector<float> src(n * 2);
    for (size_t i = 0; i < n; ++i) {
        src[2 * i] = static_cast<float>(0.5 * std::sin(2 * kPi * 440 * i / sr));
        src[2 * i + 1] = static_cast<float>(0.25 * std::sin(2 * kPi * 1000 * i / sr));
    }
    const std::string path = tmpPath("aq_player_test.wav");
    writeWavFloat(path, sr, 2, src);

    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    std::string err;
    CHECK(p.open(path, &err) && out->rate == sr && out->active && p.state() == FilePlayer::State::Playing,
          "megnyitás: a kimenet %u Hz-en, lejátszás", out->rate);
    {
        // A „most szól” a forrás formátumát is közli (kijelzéshez): 32 bites lebegőpontos WAV, a fájl saját mintavételén
        const media::Info fi = p.info();
        const std::string fj = media::toJson(fi);
        CHECK(fi.fmtBits == 32 && fi.fmtRate == sr && fi.fmtDsd == 0 &&
                  fj.find("\"fmt\":{\"bits\":32,\"rate\":" + std::to_string(sr) + ",\"dsd\":0}") != std::string::npos,
              "a most szól üzenet a forrás formátumát tartalmazza (bits %u, rate %u)", fi.fmtBits, fi.fmtRate);
        CHECK(p.isPlaying() && p.hasTrack(), "lejátszás közben isPlaying() igaz");
    }
    {
        // „Most szól” forrásválasztás: a szüneteltetett / véget ért helyi szám nem takarhatja el a szóló TIDAL-t
        media::SourcePicker sp;
        CHECK(!sp.usePlayer(false, false, true, true) && !sp.usePlayer(false, false, false, false),
              "forrásválasztás: üres beépített lejátszónál a másik lejátszó látszik");
        CHECK(sp.usePlayer(true, true, true, true), "forrásválasztás: a szóló beépített lejátszó van elöl, akkor is, ha más is szól");
        CHECK(sp.usePlayer(true, false, true, false), "forrásválasztás: szünetel a helyi, más sem szól -> marad a helyi");
        CHECK(!sp.usePlayer(true, false, true, true), "forrásválasztás: szünetel a helyi, a TIDAL szól -> a TIDAL látszik");
        CHECK(!sp.usePlayer(true, false, true, false), "forrásválasztás: a TIDAL-t szüneteltetve is a TIDAL marad elöl");
        CHECK(sp.usePlayer(true, false, false, false), "forrásválasztás: ha a TIDAL bezárul, a helyi szám látszik újra");
        CHECK(!sp.usePlayer(true, false, true, true) && sp.usePlayer(true, true, true, false) && sp.usePlayer(true, false, true, false),
              "forrásválasztás: a helyi lejátszás újraindítása visszaveszi az elsőbbséget");
    }

    // fél másodperc: bitpontosan a forrás
    std::vector<float> a = pullFrames(p, *out, sr / 2);
    bool exact = a.size() == sr;
    for (size_t i = 0; exact && i < a.size(); ++i) exact = a[i] == src[i];
    CHECK(exact && std::abs(p.position() - 0.5) < 1e-9, "az első 0,5 s bitpontosan a fájl tartalma, pozíció %.3f s", p.position());

    // tekerés 1,5 s-ra lejátszás közben: a következő minta pontosan onnan jön
    p.seek(1.5);
    std::vector<float> b = pullFrames(p, *out, 1024);
    exact = b.size() == 2048;
    for (size_t i = 0; exact && i < b.size(); ++i) exact = b[i] == src[static_cast<size_t>(1.5 * sr) * 2 + i];
    CHECK(exact, "tekerés 1,5 s-ra: a kimenet a 72000. kerettől folytatódik, bitpontosan");

    // szünet: a hangfolyam áll, a pozíció nem változik
    const double before = p.position();
    p.pause();
    float tmp[64];
    const bool pulled = out->pull(tmp, 32);
    const media::Info paused = p.info();
    CHECK(!pulled && !paused.playing && paused.canPlay && std::abs(p.position() - before) < 1e-9,
          "szünet: a hangfolyam inaktív, a pozíció %.3f s marad", p.position());
    p.play();

    // a vége: a maradék, utána csend, majd vége-állapot; a pozíció a hossz. A vége után a lejátszó bármikor
    // leállíthatja a hangfolyamot (lassú gépen már a 600 keret csend előtt), ezért csak a maradék hossza kötelező.
    const size_t rest = n - static_cast<size_t>(p.position() * sr + 0.5);
    std::vector<float> c = pullFrames(p, *out, rest + 600);
    bool tailSilent = c.size() >= rest * 2;
    for (size_t i = rest * 2; tailSilent && i < c.size(); ++i) tailSilent = c[i] == 0.0f;
    const bool ended = waitState(p, FilePlayer::State::Ended);
    const media::Info e = p.info();
    CHECK(tailSilent && ended && !out->active && !e.playing && std::abs(e.position - 2.0) < 1e-9 && e.duration == 2.0,
          "a fájl végén csend, majd vége-állapot (a hangfolyam leáll), pozíció %.3f / %.3f s", e.position, e.duration);

    // lejátszás a vége után: elölről
    p.play();
    std::vector<float> d = pullFrames(p, *out, 256);
    exact = d.size() == 512;
    for (size_t i = 0; exact && i < d.size(); ++i) exact = d[i] == src[i];
    CHECK(exact && p.state() == FilePlayer::State::Playing, "lejátszás a vége után: elölről indul");

    p.stop();
    CHECK(!p.hasTrack() && !out->opened && !p.info().available, "leállítás: nincs betöltött szám, a hangfolyam bezárult");

    // A „stop” médiaparancs (a külön Stop gomb) ugyanezt teszi, és a kimenetet elengedi (szünet közben is)
    CHECK(media::validAction("stop"), "a stop érvényes médiaművelet");
    CHECK(p.open(path) && p.state() == FilePlayer::State::Playing, "újranyitás a stop próbájához");
    p.command("pause", 0.0);
    CHECK(p.state() == FilePlayer::State::Paused && out->opened, "szünet: a szám betöltve, a kimenet még nyitva");
    p.command("stop", 0.0);
    CHECK(!p.hasTrack() && !out->opened && !p.info().available, "stop parancs szünet után: a kimenet elengedve, nincs betöltött szám");
    CHECK(p.open(path), "stop után újra lehet indítani");
    p.command("stop", 0.0);
    CHECK(!p.hasTrack() && !out->opened, "stop parancs lejátszás közben: a kimenet elengedve");
    std::error_code ec;
    fs::remove(path, ec);
}

static void testDownmix() {
    std::printf("[5] Csatornák: monó -> két azonos csatorna, 5.1 -> sztereó lekeverés (elülső + 0,707 · középső / hátsó)\n");
    const uint32_t sr = 44100;
    const std::string mono = tmpPath("aq_player_mono.wav"), surround = tmpPath("aq_player_51.wav");
    std::vector<float> m(sr / 10);
    for (size_t i = 0; i < m.size(); ++i) m[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 300 * i / sr));
    writeWavFloat(mono, sr, 1, m);
    std::vector<float> s;
    for (size_t i = 0; i < sr / 10; ++i) { const float fr[6] = { 0.1f, 0.2f, 0.3f, 0.9f, 0.05f, 0.07f }; s.insert(s.end(), fr, fr + 6); }
    writeWavFloat(surround, sr, 6, s);

    auto* o1 = new FakeOutput;
    FilePlayer p1{ std::unique_ptr<PlayerOutput>(o1) };
    p1.open(mono);
    const std::vector<float> a = pullFrames(p1, *o1, 1000);
    bool same = a.size() == 2000;
    for (size_t i = 0; same && i < 1000; ++i) same = a[2 * i] == m[i] && a[2 * i + 1] == m[i];
    CHECK(same, "monó: a bal és a jobb csatorna a forrással azonos");

    auto* o2 = new FakeOutput;
    FilePlayer p2{ std::unique_ptr<PlayerOutput>(o2) };
    p2.open(surround);
    const std::vector<float> b = pullFrames(p2, *o2, 100);
    const float k = 0.70710678f;
    const float wantL = 0.1f + k * 0.3f + k * 0.05f, wantR = 0.2f + k * 0.3f + k * 0.07f;
    CHECK(b.size() == 200 && std::abs(b[0] - wantL) < 1e-6f && std::abs(b[1] - wantR) < 1e-6f,
          "5.1 WAV: bal %.4f (várt %.4f), jobb %.4f (várt %.4f), bitre a régi kimenet, az LFE kimarad", b[0], wantL, b[1], wantR);
    p1.stop();
    p2.stop();

    // 3, 4 (Quad), 5 és 7 (6.1) csatornás WAV lekeverés (3/5/6 ch bitre a régi, 4 ch Quad normalizált, 7 ch BC középen)
    const auto checkWavMix = [&](const char* tag, uint16_t ch, const std::vector<float>& frame, float expL, float expR) {
        const std::string path = tmpPath((std::string("aq_player_mix_") + tag + ".wav").c_str());
        std::vector<float> buf;
        for (size_t i = 0; i < sr / 20; ++i) buf.insert(buf.end(), frame.begin(), frame.end());
        writeWavFloat(path, sr, ch, buf);
        auto* o = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(o) };
        p.open(path);
        const std::vector<float> got = pullFrames(p, *o, 64);
        p.stop();
        std::error_code ec2;
        fs::remove(path, ec2);
        CHECK(got.size() == 128 && std::abs(got[0] - expL) < 1e-6f && std::abs(got[1] - expR) < 1e-6f,
              "%s (%uch WAV): bal %.4f (várt %.4f), jobb %.4f (várt %.4f)", tag, ch, got.empty() ? 0.0f : got[0], expL,
              got.size() < 2 ? 0.0f : got[1], expR);
    };
    checkWavMix("3ch", 3, { 0.1f, 0.2f, 0.3f }, 0.1f + k * 0.3f, 0.2f + k * 0.3f);
    checkWavMix("4ch_quad", 4, { 0.1f, 0.2f, 0.3f, 0.4f }, (0.1f + k * 0.3f) / (1.0f + k), (0.2f + k * 0.4f) / (1.0f + k));
    checkWavMix("5ch", 5, { 0.1f, 0.2f, 0.3f, 0.05f, 0.07f }, 0.1f + k * 0.3f + k * 0.05f, 0.2f + k * 0.3f + k * 0.07f);
    // 6.1 (L, R, C, LFE, BC, SL, SR): BC mindkét oldalra 0,5-tel, SL balra, SR jobbra, LFE kimarad
    checkWavMix("7ch_61", 7, { 0.1f, 0.2f, 0.3f, 0.9f, 0.4f, 0.05f, 0.07f },
                0.1f + k * 0.3f + 0.5f * 0.4f + k * 0.05f,
                0.2f + k * 0.3f + 0.5f * 0.4f + k * 0.07f);

    std::error_code ec;
    fs::remove(mono, ec);
    fs::remove(surround, ec);
}

static void testOutputLatency() {
    std::printf("[7] Kimeneti puffer: a pozíció a hallott helyet mutatja, a vége csak az utolsó minta után jön\n");
    const uint32_t sr = 48000;
    std::vector<float> src(sr / 5 * 2, 0.1f);                 // 0,2 s
    const std::string path = tmpPath("aq_player_latency.wav");
    writeWavFloat(path, sr, 2, src);
    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    p.open(path);
    out->consumed = 0;                                         // az eszköz még semmit nem szólaltatott meg
    pullFrames(p, *out, sr / 5 + 1024);                        // minden adat a kimenetnél, utána csend
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool stillPlaying = p.state() == FilePlayer::State::Playing;
    const double posWaiting = p.position();
    out->consumed = sr / 10;                                   // a fele elszólt
    const double posHalf = p.position();
    out->consumed = sr / 5;                                    // az utolsó minta is elszólt
    const bool ended = waitState(p, FilePlayer::State::Ended);
    CHECK(stillPlaying && posWaiting == 0.0 && std::abs(posHalf - 0.1) < 1e-9 && ended && std::abs(p.position() - 0.2) < 1e-9,
          "a kimenet pufferében várakozó résznél a lejátszás tart (pozíció %.3f, majd %.3f s), az utolsó minta után vége",
          posWaiting, posHalf);
    p.play();                                                  // elölről: tekerés 0-ra, a kimenet pufferét üríti
    CHECK(out->flushes >= 1 && std::abs(p.position()) < 1e-9, "újraindításkor a kimenet puffere ürül (%d), pozíció 0", out->flushes);
    p.stop();
    std::error_code ec;
    fs::remove(path, ec);
}

/** Késleltető DSP-láncot jelentő próba-kimenet (mint a közvetlen kimenet a lejátszó hosszú szűrőjével). */
class LatencyOutput : public FakeOutput {
public:
    std::atomic<uint64_t> dspLat{0};
    uint64_t dspLatencyFrames() const override { return dspLat.load(); }
};

static void testDspLatencyPosition() {
    std::printf("[7b] Késleltető DSP-lánc a kimeneten (M2): a pozíció és a szám vége a lánc késésével, szünet a hallott helyen\n");
    const uint32_t sr = 48000;
    {
        std::vector<float> src(sr / 5 * 2, 0.1f);   // 0,2 s
        const std::string path = tmpPath("aq_player_dsplat.wav");
        writeWavFloat(path, sr, 2, src);
        auto* out = new LatencyOutput;
        out->dspLat = sr / 10;                      // a lánc 0,1 s-ot késleltet
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.open(path);
        out->consumed = 0;
        pullFrames(p, *out, sr / 5 + sr / 10 + 1024);   // minden adat a kimenetnél, utána csend (a lánc kiürül)
        out->consumed = sr / 10;                        // csak a lánc üres késleltető vonala szólt
        const double posLat = p.position();
        out->consumed = sr / 10 + sr / 20;
        const double posHalf = p.position();
        out->consumed = sr / 5;                         // a szám 0,1 s-a szólt: még nincs vége
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const bool notYet = p.state() == FilePlayer::State::Playing;
        out->consumed = sr / 5 + sr / 10;               // a szám utolsó mintája is kijött a láncból
        const bool ended = waitState(p, FilePlayer::State::Ended);
        CHECK(posLat == 0.0 && std::abs(posHalf - 0.05) < 1e-9 && notYet && ended && std::abs(p.position() - 0.2) < 1e-9,
              "0,1 s-os lánc: a pozíció %.3f, majd %.3f s; 0,1 s elszólás után még szól, a vége a lánc késése után jön",
              posLat, posHalf);
        p.stop();
        std::error_code ec;
        fs::remove(path, ec);
    }
    {
        const size_t n = 2 * sr;
        std::vector<float> src(n * 2);
        for (size_t i = 0; i < n; ++i) src[2 * i] = src[2 * i + 1] = static_cast<float>(0.5 * std::sin(2 * kPi * 440 * i / sr));
        const std::string path = tmpPath("aq_player_dsplat_pause.wav");
        writeWavFloat(path, sr, 2, src);
        auto* out = new LatencyOutput;
        out->dspLat = sr / 2;                          // 0,5 s-os lánc
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.open(path);
        out->consumed = 0;
        pullFrames(p, *out, sr);                       // 1 s átadva a kimenetnek
        out->consumed = sr;                            // 1 s szólt: ebből 0,5 s a lánc késése, a hallott hely 0,5 s
        const int fl0 = out->flushes;
        const double before = p.position();
        p.pause();
        out->consumed = 0;                             // a valódi kimenet ürítéskor nullázza a számlálót
        const double after = p.position();
        p.play();
        const uint32_t fadeIn = FilePlayer::resumeFadeInFrames(sr);
        const std::vector<float> c = pullFrames(p, *out, fadeIn + 256);
        bool exact = c.size() == (fadeIn + 256) * 2;
        for (size_t f = 0; exact && f < fadeIn; ++f) {
            const float g = static_cast<float>(f + 1) / static_cast<float>(fadeIn);
            exact = std::abs(c[2 * f] - src[(sr / 2 + f) * 2] * g) < 1e-6f &&
                    std::abs(c[2 * f + 1] - src[(sr / 2 + f) * 2 + 1] * g) < 1e-6f;
        }
        for (size_t i = fadeIn * 2; exact && i < c.size(); ++i) exact = c[i] == src[sr / 2 * 2 + i];
        CHECK(out->flushes == fl0 + 1 && std::abs(before - 0.5) < 1e-9 && std::abs(after - 0.5) < 1e-9 && exact,
              "szünet 0,5 s-os lánccal: a kimenet és a lánc ürül (%d), a pozíció %.3f s marad, folytatáskor a hallott "
              "helytől 5 ms alatt felúszik, majd bitpontosan szól (a láncban várakozó rész nem vész el)",
              out->flushes - fl0, after);
        // a lánc nélkül (késés 0) a szünet nem ürít: a hangfolyam a régi módon áll meg és indul
        out->dspLat = 0;
        const int fl1 = out->flushes;
        p.pause();
        p.play();
        CHECK(out->flushes == fl1, "késés nélküli kimeneten a szünet nem ürít (a régi viselkedés)");
        p.stop();
        std::error_code ec;
        fs::remove(path, ec);
    }
    {
        // szünetmentes váltás késleltető lánccal: nincs ürítés; kézi váltás (open): van
        const std::string pa = tmpPath("aq_player_dsplat_a.wav"), pb = tmpPath("aq_player_dsplat_b.wav");
        writeWavFloat(pa, sr, 2, std::vector<float>(sr / 10 * 2, 0.1f));
        writeWavFloat(pb, sr, 2, std::vector<float>(sr / 2 * 2, -0.1f));
        auto* out = new LatencyOutput;
        out->dspLat = sr / 10;
        out->settle = true;                            // kizárólagos kimenet (a közvetlen kimenet, ahol a lánc fut)
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        int nextCalls = 0;
        p.setNextProvider([&](uint64_t, std::string& path, uint64_t& tok) {
            if (++nextCalls > 1) return false;
            path = pb;
            tok = 2;
            return true;
        });
        p.open(pa);
        out->consumed = 0;
        const int fl0 = out->flushes;
        const size_t lead = sr * FilePlayer::kRateSettleMs / 1000;   // indításkor a DAC átállásának csendje
        const std::vector<float> c = pullFrames(p, *out, lead + sr / 10 + sr / 10);
        bool joined = c.size() == (lead + sr / 5) * 2;
        for (size_t i = 0; joined && i < c.size(); ++i)
            joined = c[i] == (i < lead * 2 ? 0.0f : i < (lead + sr / 10) * 2 ? 0.1f : -0.1f);
        out->consumed = lead + sr / 10 + sr / 10 + sr / 20;   // a lánc késése után a B 0,05 s-a szólt
        const bool inB = p.currentToken() == 2 && std::abs(p.position() - 0.05) < 1e-9;
        CHECK(joined && inB && out->flushes == fl0 && out->opens == 1,
              "szünetmentes váltás 0,1 s-os lánccal: egy hangfolyam, mintapontos illesztés, nincs ürítés, a B-ben 0,05 s");
        p.open(pa);
        CHECK(out->flushes == fl0 + 1, "kézi váltás (új szám megnyitása): a kimenet és a lánc ürül");
        p.stop();
        std::error_code ec;
        fs::remove(pa, ec);
        fs::remove(pb, ec);
    }
}

static void testLibrary() {
    std::printf("[8] Zenetár: mappák és almappák, albumok, borító, azonosítók, a híd üzenetei\n");
    const fs::path root = aq_test::tempRoot("aq_player") / "aq_library_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    // root/Szinuszok/{01 sztereó.flac, cover.jpg}, root/Szinuszok/CD2/{a.ogg, b.mp3}, root/Más/Mélyebb/monó.flac,
    // root/Mappa album/címke nélkül.wav, root/Üres/, root/.rejtett/x.flac, root/jegyzet.txt
    fs::create_directories(root / u8"Szinuszok" / "CD2");
    fs::create_directories(root / u8"Más" / u8"Mélyebb");
    fs::create_directories(root / u8"Mappa album");
    fs::create_directories(root / u8"Üres");
    fs::create_directories(root / ".rejtett");
    fs::copy_file(kData + "/player_stereo44.flac", root / u8"Szinuszok" / u8"01 sztereó.flac");
    fs::copy_file(kData + "/player_stereo44.ogg", root / u8"Szinuszok" / "CD2" / "a.ogg");
    fs::copy_file(kData + "/player_stereo44.mp3", root / u8"Szinuszok" / "CD2" / "b.mp3");
    fs::copy_file(kData + "/player_mono48.flac", root / u8"Más" / u8"Mélyebb" / u8"monó.flac");
    fs::copy_file(kData + "/player_mono48.flac", root / ".rejtett" / "x.flac");
    { std::ofstream f(root / u8"Szinuszok" / "cover.jpg", std::ios::binary); f << "\xFF\xD8\xFF" "borito"; }
    { std::ofstream f(root / "jegyzet.txt"); f << "nem zene"; }
    writeWavFloat((root / u8"Mappa album" / u8"címke nélkül.wav").string(), 44100, 2, std::vector<float>(44100 * 2, 0.0f));
    const auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };

    library::MusicLibrary lib;
    lib.setRoots({ u8s(root) });
    const bool done = lib.waitIdle(20000);
    auto idx = lib.snapshot();
    size_t emptyShown = 0, hiddenShown = 0;
    for (const auto& f : idx->folders) {
        if (f.name == u8s(fs::path(u8"Üres")) && !f.tracks.size()) {
            for (const auto& p : idx->folders)
                for (size_t c : p.folders) if (idx->folders[c].id == f.id) ++emptyShown;
        }
        if (f.name == ".rejtett") ++hiddenShown;
    }
    CHECK(done && idx->tracks.size() == 5 && idx->roots.size() == 1 && emptyShown == 0 && hiddenShown == 0,
          "bejárás: %zu szám (várt 5: a rejtett mappa, a szöveges fájl kimarad), az üres mappa nem látszik", idx->tracks.size());

    // albumok: a négy címkés szám egy album („Szinuszok”, mappától függetlenül), a címke nélküli WAV a mappájáé
    const library::Album* tagged = nullptr;
    const library::Album* byFolder = nullptr;
    for (const auto& a : idx->albums) {
        if (a.title == "Szinuszok") tagged = &a;
        if (a.title == u8s(fs::path(u8"Mappa album"))) byFolder = &a;
    }
    CHECK(idx->albums.size() == 2 && tagged && tagged->tracks.size() == 4 && tagged->artist == "Aqulify Teszt" && byFolder &&
          byFolder->tracks.size() == 1, "albumok: %zu (a címkés négy szám egy album, a címke nélküli a mappáé)", idx->albums.size());
    std::string mp3Dur;
    for (const auto& t : idx->tracks) if (t.file == "b.mp3") { char b[32]; std::snprintf(b, sizeof(b), "%.3f", t.duration); mp3Dur = b; }
    bool durOk = true;
    for (const auto& t : idx->tracks)
        durOk = durOk && std::abs(t.duration - (t.rate == 48000 ? 0.5 : 1.0)) < 1e-6;
    CHECK(durOk, "hosszak a fejlécekből, a fájlok végigolvasása nélkül (MP3: %s s a Xing / Info fejlécből, a kódoló "
          "elő- és utótöltése nélkül)", mp3Dur.c_str());

    // borító: az albumhoz a mappa cover.jpg-je; ismeretlen azonosítóhoz nincs
    std::string mime, bytes;
    const bool albumArt = tagged && lib.art(tagged->id, mime, bytes) && bytes == "\xFF\xD8\xFF" "borito" && mime == "image/jpeg";
    std::string m2, b2;
    CHECK(albumArt && !lib.art("a0000", m2, b2), "albumborító a mappa képéből (%zu bájt, %s)", bytes.size(), mime.c_str());

    // azonosítók: újrabejárás után ugyanazok; a szám útvonala csak indexelt számhoz
    const std::string firstId = idx->tracks.front().id;
    lib.rescan();
    lib.waitIdle(20000);
    std::string path, nope;
    CHECK(lib.snapshot()->trackById.count(firstId) == 1 && lib.trackPath(firstId, path) && !path.empty() &&
          !lib.trackPath("t0123456789abcdef", nope), "az azonosítók újrabejárás után is ugyanazok; ismeretlen azonosítóhoz nincs útvonal");

    // mappanézet: a gyökér a beállított mappa, benne a nem üres almappák névsorrendben
    const std::string rootJson = lib.folderJson("");
    const std::string firstFolder = lib.folderJson(idx->folders[idx->roots[0]].id);
    CHECK(rootJson.find("\"library_folder\"") != std::string::npos && firstFolder.find(u8s(fs::path(u8"Szinuszok"))) != std::string::npos &&
          firstFolder.find(u8s(fs::path(u8"Üres"))) == std::string::npos, "mappanézet: a gyökér és az almappák (az üres nélkül)");

    // filmek: a számok, az albumok és a mai mappaválaszok bájtra ugyanazok maradnak
    {
        const auto answers = [&] {
            std::string s = lib.albumsJson(0, 500) + lib.folderJson("");
            const auto now = lib.snapshot();
            for (const auto& f : now->folders) if (f.totalTracks) s += lib.folderJson(f.id);
            return s;
        };
        const std::string before = answers();
        fs::create_directories(root / "Csak film" / "Resz");
        const auto touch = [&](const fs::path& p) { std::ofstream f(p, std::ios::binary); f << "film"; };
        touch(root / u8"Szinuszok" / u8"Árvíz 10.MKV");
        touch(root / u8"Szinuszok" / u8"Árvíz 2.mp4");
        touch(root / "Csak film" / "Resz" / "utolso.webm");
        touch(root / ".rejtett" / "titok.mkv");
        lib.rescan();
        const bool again = lib.waitIdle(20000);
        const auto now = lib.snapshot();
        const library::Folder *mixed = nullptr, *only = nullptr;
        for (const auto& f : now->folders) { if (f.name == "Szinuszok") mixed = &f; if (f.name == "Csak film") only = &f; }
        const library::Folder& top = now->folders[now->roots[0]];
        CHECK(again && now->videos.size() == 3 && now->tracks.size() == 5 && top.totalVideos == 3 && top.totalTracks == 5, "filmek: 3 film, a számok száma változatlan");
        CHECK(mixed && mixed->videos.size() == 2 && now->videos[mixed->videos[0]].title == u8s(fs::path(u8"Árvíz 2")) && only && only->totalVideos == 1 && only->totalTracks == 0 &&
              std::count_if(top.folders.begin(), top.folders.end(), [&](size_t i) { return &now->folders[i] == only; }) == 1, "név szerint, számként rendezve; a csak filmes almappa is megvan");
        CHECK(answers() == before, "a mai kérések válasza bájtra ugyanaz, a csak filmes almappa nem jelenik meg");
        const std::string shown = lib.folderJson(top.id, true, {}), inside = lib.folderJson(mixed ? mixed->id : "", true, [](const std::string&, double& d, double& p) { d = 600; p = 90; });
        CHECK(shown.find("\"name\":\"Csak film\",\"tracks\":0,\"art\":false,\"videos\":1,\"videoIds\":[\"v_") != std::string::npos && shown.find("\"videos\":[]") != std::string::npos &&
              inside.find("\"duration\":600") != std::string::npos && inside.find("\"position\":90") != std::string::npos && inside.find(".mp4") == std::string::npos &&
              lib.infoJson(true, true).find("\"videos\":3") != std::string::npos && lib.infoJson(true).find("videos") == std::string::npos, "külön kérésre: filmszám, filmlista hosszal és hellyel, fájlnév nélkül");
        std::string vp;
        const library::Video& v = now->videos[mixed ? mixed->videos[1] : 0];
        CHECK(lib.videoPath(v.id, vp) && vp == v.path && v.id == "v_" + media::hashId(v.path) && !lib.videoPath("v_0", vp), "azonosítóból útvonal; ismeretlenhez nincs");
        const auto cached = library::parseCache(library::serializeCache(*now, lib.roots()), lib.roots());
        CHECK(cached && cached->videos.size() == 3 && cached->tracks.size() == 5 && cached->folders[cached->roots[0]].totalVideos == 3 && cached->videoById.count(v.id) == 1, "a gyorsítótár a filmeket is visszaadja");
        std::string old = library::serializeCache(*now, lib.roots());
        old.replace(old.rfind(",\"videos\":"), std::string::npos, "}");
        const auto oldIdx = library::parseCache(old, lib.roots());
        CHECK(oldIdx && oldIdx->videos.empty() && oldIdx->tracks.size() == 5, "a régi, filmek nélküli gyorsítótár olvasható");
        fs::remove_all(root / "Csak film", ec);
        fs::remove(root / u8"Szinuszok" / u8"Árvíz 10.MKV", ec);
        fs::remove(root / u8"Szinuszok" / u8"Árvíz 2.mp4", ec);
        lib.rescan();
        CHECK(lib.waitIdle(20000) && lib.snapshot()->videos.empty(), "a törölt filmek kikerülnek");
    }

    // a híd üzenetei: a hálózatról a mappák nem állíthatók, a lejátszás azonosítóval megy
    auto* out = new FakeOutput;
    player::FilePlayer fp{ std::unique_ptr<PlayerOutput>(out) };
    player::PlayQueue pq(fp, [&](const std::string& id, std::string& p) { return lib.trackPath(id, p); });
    std::string savedLists;
    player::PlaylistStore pls([&](const std::string& doc) { savedLists = doc; });
    player::PlayStats pstats;
    BridgeCallbacks cb;
    std::string saved;
    library::attachLibrary(cb, lib, pq, pls, pstats, [&](const std::string& doc) { saved = doc; });
    json::Value m;
    json::parse("{\"type\":\"library_set_roots\",\"roots\":[\"/etc\"]}", m);
    const std::string remoteSet = cb.libraryRequest("library_set_roots", m, true);
    const std::string remoteInfo = cb.libraryRequest("library_info", m, true);
    json::Value playMsg;
    json::parse("{\"type\":\"library_play\",\"id\":\"" + firstId + "\"}", playMsg);
    const std::string playRes = cb.libraryRequest("library_play", playMsg, true);
    CHECK(remoteSet.find("\"remote\"") != std::string::npos && saved.empty() && remoteInfo.find("\"roots\"") == std::string::npos &&
          playRes.find("\"ok\":true") != std::string::npos && fp.hasTrack(),
          "híd: a hálózatról mappa nem állítható és a mappák listája nem látszik; lejátszás azonosítóval (a telefonról is)");
    fp.stop();
    const std::string localInfo = cb.libraryRequest("library_info", m, false);
    CHECK(localInfo.find("\"roots\"") != std::string::npos && cb.libraryRequest("library_album", playMsg, false).find("library_error") != std::string::npos,
          "híd: helyi kliensnek a mappák listája is; ismeretlen albumazonosítónál library_error");

    // lejátszási sor a hídon: az album a második számától, a hálózatról is (csak azonosítók utaznak)
    if (tagged && tagged->tracks.size() == 4) {
        const std::string second = idx->tracks[tagged->tracks[1]].id;
        json::Value qm;
        json::parse("{\"type\":\"queue_play\",\"source\":\"album\",\"id\":\"" + tagged->id + "\",\"start\":\"" + second + "\"}", qm);
        const std::string qr = cb.queueRequest("queue_play", qm, true);
        const std::string st = cb.queueStatus();
        json::Value bad;
        json::parse("{\"type\":\"queue_play\",\"source\":\"album\",\"id\":\"a0000\"}", bad);
        const std::string badR = cb.queueRequest("queue_play", bad, true);
        CHECK(qr.find("\"type\":\"queue\"") != std::string::npos && qr.find("\"index\":1") != std::string::npos &&
              pq.size() == 4 && st.find("\"count\":4") != std::string::npos && fp.hasTrack() &&
              badR.find("\"ok\":false") != std::string::npos,
              "híd: queue_play az album második számától (4 tétel, index 1), ismeretlen albumnál hiba");
        fp.stop();
        json::Value qLoad;
        json::parse("{\"type\":\"queue_load\",\"source\":\"album\",\"id\":\"" + tagged->id + "\"}", qLoad);
        const std::string qLoadRes = cb.queueRequest("queue_load", qLoad, true);
        CHECK(qLoadRes.find("\"type\":\"queue\"") != std::string::npos && !fp.hasTrack() && pq.size() == 4,
              "híd: queue_load beállítja a sort, de nem indít lejátszást");

        // listák a hídon: létrehozás az albumból, hozzáadás az elejére, hiányzó szám jelzése, lejátszás listából
        auto req = [&](const std::string& j) {
            json::Value v;
            json::parse(j, v);
            return cb.queueRequest(v.get("type")->stringOr(""), v, true);
        };
        const std::string created = req("{\"type\":\"playlist_create\",\"name\":\"  Kedvencek  \",\"source\":\"album\",\"id\":\"" + tagged->id + "\"}");
        json::Value cv;
        json::parse(created, cv);
        const std::string plId = cv.get("id") ? cv.get("id")->stringOr("") : "";
        const std::string added = req("{\"type\":\"playlist_add\",\"id\":\"" + plId + "\",\"source\":\"tracks\",\"ids\":[\"" + second + "\"],\"position\":0}");
        pls.add(plId, { player::QueueItem{ "t0000000000000000", "Hiányzó", "", "", 1.0 } });
        const std::string got = req("{\"type\":\"playlist_get\",\"id\":\"" + plId + "\"}");
        const std::string listAll = req("{\"type\":\"playlist_list\"}");
        const std::string playL = req("{\"type\":\"queue_play\",\"source\":\"playlist\",\"id\":\"" + plId + "\",\"start\":\"" + second + "\"}");
        const std::string badName = req("{\"type\":\"playlist_create\",\"name\":\"   \"}");
        const std::string unknown = req("{\"type\":\"playlist_rename\",\"id\":\"pnincs\",\"name\":\"x\"}");
        CHECK(created.find("\"name\":\"Kedvencek\"") != std::string::npos && created.find("\"available\":true") != std::string::npos &&
              added.find("\"items\":[{\"id\":\"" + second + "\"") != std::string::npos &&
              got.find("\"available\":false") != std::string::npos && listAll.find("\"count\":6") != std::string::npos &&
              playL.find("\"index\":0") != std::string::npos && pq.size() == 6 && fp.hasTrack() &&
              badName.find("\"error\":\"name\"") != std::string::npos && unknown.find("\"error\":\"unknown\"") != std::string::npos &&
              savedLists.find("Kedvencek") != std::string::npos,
              "híd: lista az albumból (név tisztítva), hozzáadás az elejére, hiányzó szám jelölve, lejátszás listából, hibák");
        const std::string del = req("{\"type\":\"playlist_delete\",\"id\":\"" + plId + "\"}");
        CHECK(del.find("\"type\":\"playlists\"") != std::string::npos && pls.count() == 0, "híd: lista törlése");
        fp.stop();

        // okos lista a hídon: az album szerint (kisbetűvel is), a tartalom lekéréskor számolódik; kézzel nem bővíthető
        const std::string smart = req("{\"type\":\"playlist_create\",\"name\":\"Szinuszok mind\",\"rules\":{\"conditions\":"
                                      "[{\"field\":\"album\",\"op\":\"is\",\"value\":\"szinuszok\"}],\"sort\":\"title\"}}");
        json::Value sv;
        json::parse(smart, sv);
        const std::string sId = sv.get("id") ? sv.get("id")->stringOr("") : "";
        const size_t smartCount = sv.get("items") ? sv.get("items")->arr.size() : 0;
        const std::string smartAdd = req("{\"type\":\"playlist_add\",\"id\":\"" + sId + "\",\"source\":\"tracks\",\"ids\":[\"" + firstId + "\"]}");
        const std::string upd = req("{\"type\":\"playlist_update\",\"id\":\"" + sId + "\",\"rules\":{\"conditions\":"
                                    "[{\"field\":\"album\",\"op\":\"is\",\"value\":\"szinuszok\"}],\"sort\":\"title\",\"limit\":1}}");
        json::Value uv;
        json::parse(upd, uv);
        const std::string badRules = req("{\"type\":\"playlist_create\",\"name\":\"x\",\"rules\":{\"conditions\":[{\"field\":\"added\",\"op\":\"never\"}]}}");
        std::string plain;
        pls.create("Sima", {}, plain);
        const std::string notSmart = req("{\"type\":\"playlist_update\",\"id\":\"" + plain + "\",\"rules\":{}}");
        const std::string playSmart = req("{\"type\":\"queue_play\",\"source\":\"playlist\",\"id\":\"" + sId + "\"}");
        const std::string lists = req("{\"type\":\"playlist_list\"}");
        CHECK(smartCount == 4 && smart.find("\"smart\":true") != std::string::npos && smart.find("\"rules\":{\"match\":\"all\"") != std::string::npos &&
              smartAdd.find("\"error\":\"smart\"") != std::string::npos && uv.get("items") && uv.get("items")->arr.size() == 1 &&
              badRules.find("\"error\":\"rules:condition\"") != std::string::npos && notSmart.find("\"error\":\"notSmart\"") != std::string::npos &&
              playSmart.find("\"type\":\"queue\"") != std::string::npos && pq.size() == 1 &&
              lists.find("\"smart\":true,\"count\":1") != std::string::npos,
              "híd: okos lista (album szerint, 4 szám), kézzel nem bővíthető, a szabály módosítása (1 szám), hibás szabály, "
              "lejátszás okos listából");
        fp.stop();
    } else {
        CHECK(false, "híd: queue_play (az album nem található)");
    }

    // nem létező mappa: üres index, nem hiba
    library::MusicLibrary empty;
    empty.setRoots({ u8s(root / "nincs-ilyen") });
    empty.waitIdle(5000);
    CHECK(empty.snapshot()->tracks.empty() && empty.folderJson("").find("\"folders\":[]") != std::string::npos,
          "nem létező mappa: üres zenetár");
    fs::remove_all(root, ec);
}


static void testLibraryBrowse() {
    std::printf("[8b] Zenetár tallózás (library_browse): mappák, fájlok és szimlinkek szűrése, path traversal védelem\n");
    const fs::path root = aq_test::tempRoot("aq_player") / "aq_browse_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "Mappa1" / "Almappa1");
    fs::create_directories(root / "Mappa2");
    fs::create_directories(root / "Live... 1999");
    fs::create_directories(root / ".rejtett_mappa");
    { std::ofstream f(root / "zene.flac"); f << "test"; }
    { std::ofstream f(root / "Mappa1" / "teszt.mp3"); f << "test"; }
    bool symlinkCreated = false;
    try {
        fs::create_directory_symlink(root / "Mappa2", root / "SzimlinkMappa", ec);
        if (!ec) symlinkCreated = true;
    } catch (...) {}

    library::MusicLibrary lib;
    player::FilePlayer fp{ std::unique_ptr<PlayerOutput>(new FakeOutput) };
    player::PlayQueue pq(fp, [&](const std::string&, std::string&) { return false; });
    player::PlaylistStore pls([](const std::string&) {});
    player::PlayStats pstats;
    BridgeCallbacks cb;
    library::attachLibrary(cb, lib, pq, pls, pstats, [](const std::string&) {});

    const auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };

    // 1. Üres útvonal (gyökér listázása)
    json::Value reqEmpty;
    json::parse("{\"type\":\"library_browse\",\"path\":\"\"}", reqEmpty);
    std::string resEmpty = cb.libraryRequest("library_browse", reqEmpty, false);
    CHECK(resEmpty.find("\"type\":\"library_browse\"") != std::string::npos &&
          resEmpty.find("\"folders\":[") != std::string::npos,
          "library_browse üres útvonalra visszaadja a gyökér elérési pontokat");

    // 2. Távoli (nem admin) kliens: err("remote")
    std::string resRemote = cb.libraryRequest("library_browse", reqEmpty, true);
    CHECK(resRemote.find("\"error\":\"remote\"") != std::string::npos,
          "library_browse távoli (nem admin) klienstől elutasítva");

    // 3. Valódi mappa tallózása
    json::Value reqRoot;
    json::parse("{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(u8s(root)) + "\"}", reqRoot);
    std::string resRoot = cb.libraryRequest("library_browse", reqRoot, false);
    CHECK(resRoot.find("\"name\":\"Mappa1\"") != std::string::npos &&
          resRoot.find("\"name\":\"Mappa2\"") != std::string::npos &&
          resRoot.find("\"name\":\"Live... 1999\"") != std::string::npos &&
          resRoot.find("zene.flac") == std::string::npos &&
          resRoot.find(".rejtett_mappa") == std::string::npos &&
          resRoot.find("Almappa1") == std::string::npos,
          "library_browse: csak közvetlen mappák jelennek meg, fájlok és rejtett mappa kiszűrve, mélyebb almappa nem szerepel");
    if (symlinkCreated) {
        CHECK(resRoot.find("SzimlinkMappa") == std::string::npos,
              "library_browse: a szimlink mappa kiszűrve");
    }

    // 4. Path traversal: '..' és '%2e' elutasítva, de a 'Live... 1999' engedélyezve
    json::Value reqLive;
    json::parse("{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(u8s(root / "Live... 1999")) + "\"}", reqLive);
    std::string resLive = cb.libraryRequest("library_browse", reqLive, false);
    CHECK(resLive.find("\"error\":\"denied\"") == std::string::npos && resLive.find("\"type\":\"library_browse\"") != std::string::npos,
          "library_browse: 'Live... 1999' név nem traversal, megnyitható (nem denied)");

    json::Value reqDotDot;
    json::parse("{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(u8s(root / "Mappa1" / "..")) + "\"}", reqDotDot);
    std::string resDotDot = cb.libraryRequest("library_browse", reqDotDot, false);
    CHECK(resDotDot.find("\"error\":\"denied\"") != std::string::npos,
          "library_browse: '..' útvonal elutasítva (denied)");

    json::Value reqUrlDot;
    json::parse("{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(u8s(root / "Mappa1") + "/%2e%2e/Mappa2") + "\"}", reqUrlDot);
    std::string resUrlDot = cb.libraryRequest("library_browse", reqUrlDot, false);
    CHECK(resUrlDot.find("\"error\":\"denied\"") != std::string::npos,
          "library_browse: '%%2e' útvonal elutasítva (denied)");

    // 5. Nem létező mappa
    json::Value reqNotFound;
    json::parse("{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(u8s(root / "nemletezo")) + "\"}", reqNotFound);
    std::string resNotFound = cb.libraryRequest("library_browse", reqNotFound, false);
    CHECK(resNotFound.find("\"error\":\"notfound\"") != std::string::npos,
          "library_browse: nem létező útvonal hiba (notfound)");

    fs::remove_all(root, ec);
}

static bool waitUntil(const std::function<bool()>& pred, int ms = 2000) {
    for (int i = 0; i < ms && !pred(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return pred();
}

/** A sor tesztfájljai: id -> útvonal (az "tx" ismeretlen, a sor átugorja). */
struct QueueFiles {
    std::map<std::string, std::string> path;
    std::map<std::string, std::vector<float>> stereo;   // a várt kimenet (sztereó, a monó két azonos csatornával)
    player::PlayQueue::Resolve resolve() {
        return [this](const std::string& id, std::string& p) {
            auto it = path.find(id);
            if (it == path.end()) return false;
            p = it->second;
            return true;
        };
    }
    void add(const std::string& id, uint32_t rate, uint16_t ch, size_t frames, float seed) {
        std::vector<float> x(frames * ch), st(frames * 2);
        for (size_t i = 0; i < frames; ++i) {
            for (uint16_t c = 0; c < ch; ++c) x[i * ch + c] = static_cast<float>((i * 7 + c * 3) % 1000) / 1000.0f * seed - 0.25f;
            st[2 * i] = x[i * ch];
            st[2 * i + 1] = x[i * ch + (ch > 1 ? 1 : 0)];
        }
        const std::string p = tmpPath(("aq_queue_" + id + ".wav").c_str());
        writeWavFloat(p, rate, ch, x);
        path[id] = p;
        stereo[id] = std::move(st);
    }
    std::vector<player::QueueItem> items(std::initializer_list<const char*> ids) {
        std::vector<player::QueueItem> v;
        for (const char* id : ids) { player::QueueItem it; it.id = id; it.title = id; v.push_back(it); }
        return v;
    }
    ~QueueFiles() {
        std::error_code ec;
        for (auto& [id, p] : path) fs::remove(p, ec);
    }
};

static void testQueue() {
    std::printf("[9] Lejátszási sor: szünetmentes váltás, eltérő mintavétel, következő / előző, átugrás, mentés\n");
    QueueFiles f;
    f.add("ta", 48000, 2, 24000, 0.5f);    // 0,5 s sztereó
    f.add("tb", 48000, 1, 14400, 0.4f);    // 0,3 s monó, ugyanazon a mintavételen
    f.add("tc", 44100, 2, 8820, 0.3f);     // 0,2 s, más mintavétel
    f.add("td", 48000, 2, 9600, 0.6f);     // 0,2 s
    f.add("te", 48000, 2, 4 * 48000, 0.2f);   // 4 s (az „előző” 3 másodperces szabályához)
    const size_t nA = 24000, nB = 14400, nC = 8820, nD = 9600;

    {   // szünetmentes váltás: A után B ugyanabban a hangfolyamban, mintapontosan
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        const bool started = q.play(f.items({ "ta", "tb" }), 0);
        std::vector<float> got = pullFrames(p, *out, nA + 1000);
        const media::Info mid = q.mediaInfo();
        const int midIdx = q.currentIndex();
        const std::vector<float> rest = pullFrames(p, *out, nB - 1000);
        got.insert(got.end(), rest.begin(), rest.end());
        std::vector<float> want = f.stereo["ta"];
        want.insert(want.end(), f.stereo["tb"].begin(), f.stereo["tb"].end());
        bool exact = got.size() == want.size();
        size_t firstDiff = 0;
        for (size_t i = 0; exact && i < got.size(); ++i) if (got[i] != want[i]) { exact = false; firstDiff = i / 2; }
        CHECK(started && exact && out->opens == 1, "A -> B szünetmentesen: %zu keret bitpontosan a két fájl egymás után%s, "
              "egy hangfolyam (%d megnyitás)", got.size() / 2, exact ? "" : (" (eltérés: " + std::to_string(firstDiff) + ")").c_str(),
              out->opens.load());
        CHECK(midIdx == 1 && mid.title == "aq_queue_tb" && std::abs(mid.position - 1000.0 / 48000) < 1e-9 && !mid.canNext &&
              mid.canPrevious, "a váltás a hallott ponton: 1000 kerettel a vége után a B szól (index %d, „%s”, %.4f s)",
              midIdx, mid.title.c_str(), mid.position);
        float tmp[1024];
        out->pull(tmp, 512);
        const bool ended = waitState(p, FilePlayer::State::Ended);
        CHECK(ended && q.currentIndex() == 1 && !q.mediaInfo().canNext, "a sor végén vége-állapot, az utolsó tételnél marad");
    }

    {   // eltérő mintavétel: D (48 kHz) után C (44,1 kHz) új hangfolyamon, a C bitpontosan
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "td", "tc" }), 0);
        pullFrames(p, *out, nD);
        float tmp[1024];
        out->pull(tmp, 512);                                  // a D vége után: a lejátszó új hangfolyamot nyit
        const bool reopened = waitUntil([&] { return out->rate == 44100 && out->active && q.currentIndex() == 1; });
        const std::vector<float> c = pullFrames(p, *out, nC);
        CHECK(reopened && out->opens == 2 && c == f.stereo["tc"] && p.info().title == "aq_queue_tc",
              "D (48 kHz) -> C (44,1 kHz): új hangfolyam %u Hz-en (%d megnyitás), a C bitpontosan", out->rate, out->opens.load());
    }

    {   // kattanásmentes váltás kizárólagos módban: a hangfolyam elején csend, amíg a DAC az új órajelre áll
        auto* out = new FakeOutput;
        out->settle = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "td", "tc" }), 0);
        const size_t leadD = 48000u * FilePlayer::kRateSettleMs / 1000, leadC = 44100u * FilePlayer::kRateSettleMs / 1000;
        const double posInLead = p.position();
        const std::vector<float> first = pullFrames(p, *out, leadD + nD);
        const bool zerosD = first.size() == (leadD + nD) * 2 &&
                            std::all_of(first.begin(), first.begin() + leadD * 2, [](float v) { return v == 0.0f; });
        const bool exactD = zerosD && std::equal(first.begin() + leadD * 2, first.end(), f.stereo["td"].begin());
        CHECK(zerosD && exactD && posInLead == 0.0,
              "kizárólagos mód, első hangfolyam: %zu keret (%u ms) csend, utána a D bitpontosan; a pozíció a csend alatt 0",
              leadD, FilePlayer::kRateSettleMs);
        float tmp[1024];
        out->pull(tmp, 512);
        const bool reopened = waitUntil([&] { return out->rate == 44100 && out->active && q.currentIndex() == 1; });
        const uint64_t leadLeft = p.leadInFrames();
        const std::vector<float> second = pullFrames(p, *out, leadC + nC);
        const bool zerosC = second.size() == (leadC + nC) * 2 &&
                            std::all_of(second.begin(), second.begin() + leadC * 2, [](float v) { return v == 0.0f; });
        const bool exactC = zerosC && std::equal(second.begin() + leadC * 2, second.end(), f.stereo["tc"].begin());
        CHECK(reopened && leadLeft == leadC && zerosC && exactC,
              "eltérő mintavétel (48 -> 44,1 kHz): az új hangfolyam %zu keret csenddel kezd, utána a C bitpontosan", leadC);
    }
    {   // azonos mintavétel kizárólagos módban: a szünetmentes váltásnál nincs csend (csak a legelső indításkor)
        auto* out = new FakeOutput;
        out->settle = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "ta", "tb" }), 0);
        const size_t lead = 48000u * FilePlayer::kRateSettleMs / 1000;
        const std::vector<float> got = pullFrames(p, *out, lead + nA + nB);
        std::vector<float> want(lead * 2, 0.0f);
        want.insert(want.end(), f.stereo["ta"].begin(), f.stereo["ta"].end());
        want.insert(want.end(), f.stereo["tb"].begin(), f.stereo["tb"].end());
        CHECK(got == want && out->opens == 1, "azonos mintavétel: csak az indításkor csend, A -> B között nincs (egy hangfolyam)");
    }
    {   // kizárólagos mód, kézi számváltás azonos mintavételen: a hangfolyam marad (nincs újranyitás)
        auto* out = new FakeOutput;
        out->settle = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        const size_t lead = 48000u * FilePlayer::kRateSettleMs / 1000;
        p.open(f.path["ta"]);
        pullFrames(p, *out, lead + 1000);                     // az indítási csend és a szám eleje elszól
        p.open(f.path["td"]);                                // szóló zene közben: azonnal, csend nélkül
        const uint64_t leadPlaying = p.leadInFrames();
        const std::vector<float> d = pullFrames(p, *out, nD);
        CHECK(out->opens == 1 && leadPlaying == 0 && d == f.stereo["td"],
              "szóló zene közbeni számváltás azonos mintavételen: ugyanaz a hangfolyam (%d megnyitás), csend nélkül, a D "
              "bitpontosan", out->opens.load());
        float tmp[1024];
        out->pull(tmp, 512);
        const bool ended = waitState(p, FilePlayer::State::Ended);
        p.open(f.path["tb"]);                                // a leállt kimenet újraindul: csenddel
        const uint64_t leadAfterEnd = p.leadInFrames();
        const std::vector<float> b = pullFrames(p, *out, lead + nB);
        const bool zeros = b.size() == (lead + nB) * 2 &&
                           std::all_of(b.begin(), b.begin() + lead * 2, [](float v) { return v == 0.0f; });
        CHECK(ended && out->opens == 1 && leadAfterEnd == lead && zeros &&
              std::equal(b.begin() + lead * 2, b.end(), f.stereo["tb"].begin()),
              "a szám vége után új szám azonos mintavételen: a hangfolyam marad, az újrainduláskor %zu keret csend", lead);
        p.open(f.path["tc"]);                                // eltérő mintavétel: új hangfolyam, csenddel
        CHECK(out->opens == 2 && out->rate == 44100 && p.leadInFrames() == 44100u * FilePlayer::kRateSettleMs / 1000,
              "eltérő mintavételű kézi váltás: új hangfolyam (%d megnyitás), csenddel", out->opens.load());
    }
    {   // megosztott mód (nem kizárólagos): soha nincs csend
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "td" }), 0);
        CHECK(p.leadInFrames() == 0, "megosztott módban nincs eleji csend");
    }

    std::string savedDoc;
    {   // következő / előző, az „előző” 3 másodperces szabálya
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve(), [&](const std::string& d) { savedDoc = d; });
        q.play(f.items({ "ta", "te", "td" }), 0);
        const bool n1 = q.next() && q.currentIndex() == 1;
        p.seek(3.5);
        const bool restart = q.previous() && q.currentIndex() == 1 && p.position() < 0.01;
        const bool back = q.previous() && q.currentIndex() == 0;
        const bool first = q.previous() && q.currentIndex() == 0 && p.position() < 0.01;
        q.jump(2);
        const media::Info last = q.mediaInfo();
        const bool noNext = !q.next() && q.currentIndex() == 2;
        q.jump(1);
        CHECK(n1 && restart && back && first && !last.canNext && last.canPrevious && noNext,
              "következő; az „előző” 3 s után a szám elejére, előtte az előző számra, az elsőnél az elejére; az utolsónál "
              "nincs következő");
    }

    {   // a mentett sor visszaáll: a tételek és a sorszám, lejátszás nélkül; utána onnan indítható
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        const bool ok = q.restore(savedDoc);
        const bool idle = !p.hasTrack() && !out->opened;
        const int idx = q.currentIndex();
        const bool resumed = q.jump(static_cast<size_t>(idx)) && p.info().title == "aq_queue_te";
        CHECK(ok && idle && q.size() == 3 && idx == 1 && resumed && q.json().find("\"id\":\"td\"") != std::string::npos,
              "mentés: a sor (3 tétel) és a sorszám (%d) visszaáll, a lejátszó nem nyílik meg; onnan indítható", idx);
        CHECK(!q.restore("") && !q.restore("{\"items\":[]}") && q.size() == 3, "hibás vagy üres mentés: a sor nem változik");
    }

    {   // borító nélküli fájl: a „most szól” a mappa képét mutatja (cover.png); kép nélküli mappában nincs borító
        const fs::path dir = aq_test::tempRoot("aq_player") / "aq_cover_test";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "kep");
        fs::create_directories(dir / "ures");
        writeWavFloat((dir / "kep" / "a.wav").string(), 48000, 2, std::vector<float>(9600, 0.0f));
        writeWavFloat((dir / "ures" / "b.wav").string(), 48000, 2, std::vector<float>(9600, 0.0f));
        { std::ofstream c(dir / "kep" / "Cover.PNG", std::ios::binary); c << "\x89PNG-borito"; }
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.open((dir / "kep" / "a.wav").string());
        const media::Info withCover = p.info();
        std::string mime, bytes;
        const bool got = !withCover.artId.empty() && p.art(withCover.artId, mime, bytes);
        p.open((dir / "ures" / "b.wav").string());
        const media::Info noCover = p.info();
        p.stop();
        CHECK(got && bytes == "\x89PNG-borito" && mime == "image/png" && noCover.artId.empty(),
              "borító: beágyazott kép nélkül a mappa képe (Cover.PNG, %s, %zu bájt); kép nélküli mappában nincs", mime.c_str(), bytes.size());
        fs::remove_all(dir, ec);
    }

    {   // a sorban ismeretlen tétel: a szünetmentes lánc átugorja
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "ta", "tx", "tb" }), 0);
        pullFrames(p, *out, nA + 500);
        CHECK(q.currentIndex() == 2 && out->opens == 1 && p.info().title == "aq_queue_tb",
              "ismeretlen tétel a sorban: átugorja, a következő szünetmentesen szól (index %d)", q.currentIndex());
    }
}

static void testQueueEdits() {
    std::printf("[10] Sor szerkesztése és listák: beszúrás / törlés / átrendezés előre betöltött következő számmal, "
                "ismétlés, keverés, mentés\n");
    QueueFiles f;
    f.add("ta", 48000, 2, 24000, 0.5f);
    f.add("tb", 48000, 1, 14400, 0.4f);
    f.add("td", 48000, 2, 9600, 0.6f);
    f.add("te", 48000, 2, 4800, 0.2f);
    auto cat = [&](std::initializer_list<const char*> ids) {
        std::vector<float> v;
        for (const char* id : ids) v.insert(v.end(), f.stereo[id].begin(), f.stereo[id].end());
        return v;
    };
    auto frames = [&](std::initializer_list<const char*> ids) {
        size_t n = 0;
        for (const char* id : ids) n += f.stereo[id].size() / 2;
        return n;
    };
    // A sor elindul, a lejátszó 1000 keretet kiad (a rövid A után a következő szám már a pufferben van), utána
    // a szerkesztés; a kimenet a szerkesztett sor szerint, bitpontosan
    auto run = [&](std::initializer_list<const char*> start, const std::function<void(PlayQueue&)>& edit,
                   std::initializer_list<const char*> expect, int& opens) {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items(start), 0);
        std::vector<float> got = pullFrames(p, *out, 1000);
        // a következő szám is előre betöltődött (vagy a dekóder a sor végéig ért)
        waitUntil([&] { return p.decodeAtEnd() || p.bufferedFrames() > 30000; });
        edit(q);
        const std::vector<float> rest = pullFrames(p, *out, frames(expect) - 1000);
        got.insert(got.end(), rest.begin(), rest.end());
        opens = out->opens.load();
        return got == cat(expect);
    };
    int o1 = 0, o2 = 0, o3 = 0;
    const bool insNext = run({ "ta", "tb" }, [&](PlayQueue& q) { q.add(f.items({ "td" }), true); }, { "ta", "td", "tb" }, o1);
    const bool remNext = run({ "ta", "tb", "td" }, [&](PlayQueue& q) { q.remove(1); }, { "ta", "td" }, o2);
    const bool moved = run({ "ta", "tb", "td" }, [&](PlayQueue& q) { q.move(2, 1); }, { "ta", "td", "tb" }, o3);
    CHECK(insNext && remNext && moved && o1 == 1 && o2 == 1 && o3 == 1,
          "az előre betöltött következő szám után: „következőként” beszúrás, a következő törlése, átrendezés – a "
          "kimenet a szerkesztett sor szerint, bitpontosan, egy hangfolyamon");

    {   // a hallott tétel törlése: a helyére lépő szól; az ürítés leállítja a lejátszást
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "ta", "tb" }), 0);
        q.remove(0);
        const bool nowB = q.currentIndex() == 0 && p.info().title == "aq_queue_tb" && q.size() == 1;
        q.clear();
        CHECK(nowB && !p.hasTrack() && q.size() == 0, "a hallott tétel törlése: a következő szól; ürítés: a lejátszás leáll");
    }

    {   // ismétlés: egy szám (szünetmentesen újra), az egész sor (az utolsó után az első)
        int oOne = 0, oAll = 0;
        const bool one = run({ "td" }, [&](PlayQueue& q) { q.setRepeat(PlayQueue::Repeat::One); }, { "td", "td", "td" }, oOne);
        const bool all = run({ "td", "te" }, [&](PlayQueue& q) { q.setRepeat(PlayQueue::Repeat::All); }, { "td", "te", "td", "te" }, oAll);
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.play(f.items({ "td", "te" }), 1);
        const bool lastNoNext = !q.mediaInfo().canNext;
        q.setRepeat(PlayQueue::Repeat::All);
        const bool wraps = q.mediaInfo().canNext && q.next() && q.currentIndex() == 0;
        CHECK(one && all && oOne == 1 && oAll == 1 && lastNoNext && wraps,
              "ismétlés: egy szám háromszor egymás után, az egész sor körbe, szünet nélkül; az utolsónál a „következő” az első");
    }

    {   // keverés: a hallott tétel a helyén, a többi ugyanaz más sorrendben; kikapcsoláskor az eredeti sorrend,
        // a keverés közben hozzáadott a végén; mentés és visszaállítás az ismétléssel együtt
        std::vector<player::QueueItem> many;
        for (int i = 0; i < 40; ++i) { player::QueueItem it; it.id = "ta"; it.title = "t" + std::to_string(i); many.push_back(it); }
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        std::string saved;
        PlayQueue q(p, f.resolve(), [&](const std::string& d) { saved = d; });
        q.play(many, 0);
        q.setShuffle(true);
        auto titles = [&](const std::vector<player::QueueItem>& v) { std::vector<std::string> t; for (auto& i : v) t.push_back(i.title); return t; };
        const auto shuffled = titles(q.items());
        auto sorted = shuffled;
        std::sort(sorted.begin(), sorted.end());
        auto want = titles(many);
        std::sort(want.begin(), want.end());
        const bool sameSet = sorted == want && shuffled[0] == "t0" && shuffled != titles(many);
        player::QueueItem extra; extra.id = "tb"; extra.title = "uj";
        q.add({ extra }, false);
        q.setRepeat(PlayQueue::Repeat::All);
        // mentés keverve: visszaállítás után ugyanaz a sorrend, az ismétlés és a keverés megmarad
        auto* out2 = new FakeOutput;
        FilePlayer p2{ std::unique_ptr<PlayerOutput>(out2) };
        PlayQueue r(p2, f.resolve());
        const bool restored = r.restore(saved) && titles(r.items()) == titles(q.items()) && r.shuffle() &&
                              r.repeat() == PlayQueue::Repeat::All;
        r.setShuffle(false);
        q.setShuffle(false);
        auto back = titles(many);
        back.push_back("uj");
        CHECK(sameSet && titles(q.items()) == back && restored && titles(r.items()) == back,
              "keverés: a hallott tétel elöl, a többi más sorrendben; kikapcsolva az eredeti sorrend (a közben "
              "hozzáadott a végén); mentés és visszaállítás keverve, ismétléssel");
    }

    {   // a listák tárolója: műveletek, hibák, mentés és visszatöltés, a név tisztítása
        std::string saved;
        player::PlaylistStore s([&](const std::string& d) { saved = d; });
        std::string a, b;
        const bool c1 = s.create("Első", f.items({ "ta", "tb" }), a).empty() && s.create("Második", {}, b).empty() && a != b;
        const bool errs = s.create(" \t ", {}, b) == "name" && s.rename("pnincs", "x") == "unknown" &&
                          s.add(a, {}, -1) == "empty" && s.move(a, 0, 5) == "index" && s.removeItems(a, { 9 }) == "index";
        s.add(a, f.items({ "td" }), 1);                           // ta, td, tb
        s.move(a, 2, 0);                                          // tb, ta, td
        s.removeItems(a, { 1, 1, 7 });                            // tb, td
        s.rename(b, "Átnevezett");
        player::Playlist pa;
        s.get(a, pa);
        const bool ops = pa.items.size() == 2 && pa.items[0].id == "tb" && pa.items[1].id == "td";
        player::PlaylistStore t;
        const bool loaded = t.load(saved) && t.count() == 2 && t.doc() == s.doc() && !t.load("{\"x\":1}") && t.count() == 2;
        std::string longName;
        for (int i = 0; i < 150; ++i) longName += "\xC3\xA9";        // „é” UTF-8-ban, összesen 300 bájt
        const std::string cut = player::PlaylistStore::cleanName(longName);
        CHECK(c1 && errs && ops && loaded && cut.size() == 200 && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80 &&
              player::PlaylistStore::cleanName("  a\tb  ") == "a b",
              "listák: létrehozás, hozzáadás, átrendezés, törlés, átnevezés, hibakódok, mentés és visszatöltés, a név "
              "tisztítása (200 bájt, karakterhatáron)");
    }
}

static void testSmart() {
    std::printf("[11] Okos listák: műfaj, kisbetűsítés, hallgatásmérő, napló, szabályok, kiértékelés\n");
    using player::detail::normalizeGenre;
    TrackTags tg;
    player::detail::applyVorbisComment("GENRE=Klasszikus", 16, tg);
    TrackTags t3;
    std::vector<uint8_t> tcon = { 0 };
    for (char c : std::string("(32)")) tcon.push_back(static_cast<uint8_t>(c));
    const auto tag = id3Tag23({ id3Frame23("TCON", tcon) });
    player::detail::parseId3v2(tag.data(), tag.size(), t3);
    CHECK(normalizeGenre("(17)") == "Rock" && normalizeGenre("17") == "Rock" && normalizeGenre("(17)Saját") == "Saját" &&
          normalizeGenre("(RX)") == "Remix" && normalizeGenre(" Jazz ") == "Jazz" && normalizeGenre("(200)").empty() &&
          tg.genre == "Klasszikus" && t3.genre == "Classical",
          "műfaj: ID3 számkód és szöveg, Vorbis GENRE, ID3v2 TCON (\"%s\", \"%s\")", tg.genre.c_str(), t3.genre.c_str());
    CHECK(library::foldCase("\xC5\x90R\xC3\x9CLT \xC3\x89nek ABC") == "\xC5\x91r\xC3\xBClt \xC3\xA9nek abc" &&
          library::foldCase("\xC3\x81\xC3\x89\xC3\x8D\xC3\x93\xC3\x96\xC3\x9A\xC5\xB0") == "\xC3\xA1\xC3\xA9\xC3\xAD\xC3\xB3\xC3\xB6\xC3\xBA\xC5\xB1",
          "kisbetűsítés: „ŐRÜLT Ének” -> „őrült ének”, ÁÉÍÓÖÚŰ -> áéíóöúű");

    {   // hallgatásmérő: 30 s hallott idő (rövid számnál a hossz fele), az előre tekerés nem számít, újrakezdés új lejátszás
        player::ListenTracker t;
        int counted = 0;
        double pos = 0;
        t.update(7, 0, 200, true, 0.25);
        for (int i = 0; i < 200; ++i) { pos += 0.25; counted += t.update(7, pos, 200, true, 0.25); }   // 50 s
        const bool once = counted == 1;
        player::ListenTracker s;
        int seekCount = 0;
        s.update(8, 0, 200, true, 0.25);
        seekCount += s.update(8, 100, 200, true, 0.25);          // tekerés 100 s-ra: nem hallott idő
        for (int i = 0; i < 40; ++i) seekCount += s.update(8, 100 + 0.25 * (i + 1), 200, true, 0.25);   // 10 s
        const bool seekNot = seekCount == 0;
        int again = 0;
        pos = 0;
        s.update(9, 0, 20, true, 0.25);                            // új tétel: 20 s-os szám (a fele: 10 s)
        for (int i = 0; i < 44; ++i) { pos += 0.25; again += s.update(9, pos, 20, true, 0.25); }    // 11 s
        for (int i = 0; i < 44; ++i) again += s.update(9, 0.25 * (i + 1), 20, true, 0.25);          // újrakezdés, 11 s
        int paused = 0;
        player::ListenTracker p;
        p.update(10, 0, 200, false, 0.25);
        for (int i = 0; i < 200; ++i) paused += p.update(10, 0, 200, false, 0.25);
        CHECK(once && seekNot && again == 2 && paused == 0,
              "hallgatásmérő: 30 s után egyszer; az előre tekerés nem számít; rövid számnál a fele; újrakezdés új "
              "lejátszás; szünetben nem számol");
    }

    {   // napló: feljegyzés, mentés és visszatöltés
        std::string saved;
        player::PlayStats st([&](const std::string& d) { saved = d; });
        st.record("t1", 1000);
        st.record("t1", 2000);
        st.record("t2", 1500);
        player::PlayStats back;
        const bool ok = back.load(saved) && back.get("t1").plays == 2 && back.get("t1").last == 2000 &&
                        back.get("t2").plays == 1 && back.get("tx").plays == 0 && !back.load("[1]");
        CHECK(ok && st.rev() == 3, "napló: lejátszásszám és utolsó lejátszás, mentés és visszatöltés");
    }

    // szabályok: ellenőrzés és egységes alak
    auto parse = [](const std::string& j, library::SmartRules& r, std::string& e) {
        json::Value v;
        return json::parse(j, v) && library::parseSmartRules(v, r, e);
    };
    library::SmartRules r;
    std::string e;
    const bool bad = !parse("{\"conditions\":[{\"field\":\"color\",\"op\":\"is\",\"value\":\"x\"}]}", r, e) &&
                     !parse("{\"conditions\":[{\"field\":\"year\",\"op\":\"contains\",\"value\":1}]}", r, e) &&
                     !parse("{\"conditions\":[{\"field\":\"added\",\"op\":\"never\"}]}", r, e) &&
                     !parse("{\"conditions\":[{\"field\":\"artist\",\"op\":\"is\"}]}", r, e) &&
                     !parse("{\"limit\":20000}", r, e) && !parse("{\"sort\":\"color\"}", r, e) &&
                     !parse("{\"match\":\"some\"}", r, e) && !parse("[]", r, e);
    library::SmartRules r2;
    const bool canon = parse("{\"match\":\"any\",\"conditions\":[{\"field\":\"genre\",\"op\":\"is\",\"value\":\"Jazz\"},"
                             "{\"field\":\"lastPlayed\",\"op\":\"never\"}],\"sort\":\"title\",\"limit\":5}", r, e) &&
                       parse(library::smartRulesJson(r), r2, e) && library::smartRulesJson(r) == library::smartRulesJson(r2) &&
                       r.any && !r.desc && r.limit == 5;
    bool defaultsOk = true;
    for (const auto& [name, rules] : library::defaultSmartLists(true)) defaultsOk = defaultsOk && parse(rules, r2, e) && !name.empty();
    CHECK(bad && canon && defaultsOk && library::defaultSmartLists(true)[0].first == "Legutóbb hozzáadott" &&
          library::defaultSmartLists(false)[0].first == "Recently added",
          "szabályok: hibás mező, művelet, érték, korlát, rendezés elutasítva; egységes alak oda-vissza; a négy alaplista "
          "érvényes (magyar és angol névvel)");

    {   // alaplisták nyelve: átnevezés mindkét irányba, a felhasználó listái maradnak, ismételve nem ment
        std::string saved;
        int saves = 0;
        player::PlaylistStore s([&](const std::string& d) { saved = d; ++saves; });
        s.seedOnce(library::defaultSmartLists(false));
        const auto en = library::defaultSmartLists(false), hu = library::defaultSmartLists(true);
        const auto names = [&] {
            std::vector<std::string> v;
            for (const auto& l : s.all()) v.push_back(l.name);
            return v;
        };
        const auto before = s.all();
        const uint64_t rev0 = s.rev();
        const bool toHu = library::relocalizeDefaultSmartLists(s, true) && s.rev() == rev0 + 1 && saves == 2 &&
                          names() == std::vector<std::string>{ hu[0].first, hu[1].first, hu[2].first, hu[3].first } &&
                          saved.find("Legutóbb hozzáadott") != std::string::npos && saved.find("Recently added") == std::string::npos;
        bool updatedKept = true;
        for (size_t i = 0; i < before.size(); ++i) updatedKept = updatedKept && s.all()[i].updated == before[i].updated;
        const uint64_t rev1 = s.rev();
        const bool again = !library::relocalizeDefaultSmartLists(s, true) && s.rev() == rev1 && saves == 2;
        const bool toEn = library::relocalizeDefaultSmartLists(s, false) &&
                          names() == std::vector<std::string>{ en[0].first, en[1].first, en[2].first, en[3].first };
        const std::string renamedId = s.all()[0].id, ruledId = s.all()[1].id;
        s.rename(renamedId, "Saját kedvenceim");                                 // a felhasználó átnevezte
        s.setRules(ruledId, "{\"match\":\"all\",\"conditions\":[],\"sort\":\"title\",\"desc\":false,\"limit\":3}");
        std::string manual, ownSmart;
        s.create("Never played", {}, manual);                                    // kézi (nem okos) lista alapnévvel
        s.createSmart("Recently played", "{\"match\":\"any\",\"conditions\":[],\"sort\":\"added\",\"desc\":true,\"limit\":0}", ownSmart);
        library::relocalizeDefaultSmartLists(s, true);
        const std::vector<std::string> after = names();
        const bool kept = after.size() == 6 && after[0] == "Saját kedvenceim" && after[1] == en[1].first &&
                          after[2] == hu[2].first && after[3] == hu[3].first && after[4] == "Never played" &&
                          after[5] == "Recently played";
        std::string clean;
        int cleanSaves = 0;
        player::PlaylistStore fresh([&](const std::string&) { ++cleanSaves; });
        fresh.seedOnce(hu);
        const bool noWrite = !library::relocalizeDefaultSmartLists(fresh, true) && cleanSaves == 1;   // csak a magolás mentett
        // 23 nyelvű alaplisták: németről görögre váltás, átnevezett lista változatlan marad
        player::PlaylistStore multi;
        multi.seedOnce(library::defaultSmartLists(std::string("de")));
        const auto de = library::defaultSmartLists(std::string("de"));
        const auto el = library::defaultSmartLists(std::string("el"));
        multi.rename(multi.all()[0].id, "Saját név");
        const bool deToEl = library::relocalizeDefaultSmartLists(multi, std::string("el")) &&
                            multi.all()[0].name == "Saját név" && multi.all()[1].name == el[1].first &&
                            multi.all()[2].name == el[2].first && multi.all()[3].name == el[3].first &&
                            de[0].first != en[0].first && el[0].first != en[0].first;
        CHECK(toHu && updatedKept && again && toEn && kept && noWrite && deToEl,
              "alaplisták nyelve: átnevezés minden nyelvre, az átnevezett, átszabott és kézi lista marad, "
              "ismételve és egyező nyelven nem ment");
    }

    // kiértékelés egy ismert zenetáron
    library::Index idx;
    const int64_t now = 2000000000;
    auto add = [&](const char* id, const char* title, const char* artist, const char* genre, int year, double dur, int64_t addedDaysAgo) {
        library::Track t;
        t.id = id; t.title = title; t.artist = artist; t.album = "A"; t.genre = genre; t.year = year; t.duration = dur;
        t.added = now - addedDaysAgo * 86400;
        idx.trackById[id] = idx.tracks.size();
        idx.tracks.push_back(t);
    };
    add("t1", "Egy", "\xC5\x90rült Banda", "Rock", 1965, 180, 2);
    add("t2", "Kettő", "Jazz Trió", "Jazz", 2005, 300, 10);
    add("t3", "Három", "Rock Kör", "rock", 2010, 150, 40);
    add("t4", "Négy", "Más", "Pop", 1999, 210, 400);
    library::Album al;
    al.title = "A";
    for (size_t i = 0; i < idx.tracks.size(); ++i) al.tracks.push_back(i);
    idx.albums.push_back(al);
    std::unordered_map<std::string, player::TrackStats> st = { { "t1", { 5, now - 3600 } }, { "t2", { 1, now - 20 * 86400 } },
                                                               { "t3", { 3, now - 2 * 86400 } } };
    auto ids = [&](const std::string& rules) {
        library::SmartRules rr;
        std::string err;
        std::string out;
        if (!parse(rules, rr, err)) return std::string("HIBA:") + err;
        for (const auto& it : library::evaluateSmart(rr, idx, st, now)) out += (out.empty() ? "" : ",") + it.id;
        return out;
    };
    const std::string genre = ids("{\"conditions\":[{\"field\":\"genre\",\"op\":\"is\",\"value\":\"ROCK\"}],\"sort\":\"title\"}");
    const std::string fold = ids("{\"conditions\":[{\"field\":\"artist\",\"op\":\"contains\",\"value\":\"\xC5\x91r\xC3\xBClt\"}]}");
    const std::string all = ids("{\"conditions\":[{\"field\":\"year\",\"op\":\"ge\",\"value\":2000},{\"field\":\"duration\",\"op\":\"lt\",\"value\":200}]}");
    const std::string any = ids("{\"match\":\"any\",\"conditions\":[{\"field\":\"genre\",\"op\":\"is\",\"value\":\"jazz\"},{\"field\":\"year\",\"op\":\"lt\",\"value\":1970}],\"sort\":\"year\",\"desc\":false}");
    const std::string recent = ids("{\"conditions\":[{\"field\":\"added\",\"op\":\"inLast\",\"value\":30}]}");
    const std::string old = ids("{\"conditions\":[{\"field\":\"added\",\"op\":\"notInLast\",\"value\":30}],\"sort\":\"added\",\"desc\":false}");
    const std::string most = ids("{\"conditions\":[{\"field\":\"plays\",\"op\":\"gt\",\"value\":0}],\"sort\":\"plays\",\"limit\":2}");
    const std::string never = ids("{\"conditions\":[{\"field\":\"lastPlayed\",\"op\":\"never\"}]}");
    const std::string week = ids("{\"conditions\":[{\"field\":\"lastPlayed\",\"op\":\"inLast\",\"value\":7}],\"sort\":\"lastPlayed\"}");
    const std::string notWeek = ids("{\"conditions\":[{\"field\":\"lastPlayed\",\"op\":\"notInLast\",\"value\":7}],\"sort\":\"title\"}");
    const std::string everything = ids("{\"sort\":\"title\",\"limit\":0}");
    CHECK(genre == "t1,t3" && fold == "t1" && all == "t3" && any == "t1,t2" && recent == "t1,t2" && old == "t4,t3" &&
          most == "t1,t3" && never == "t4" && week == "t1,t3" && notWeek == "t2,t4" && everything == "t1,t3,t2,t4",
          "kiértékelés: műfaj (kis- és nagybetű), ékezetes előadó, „mind” és „bármelyik”, felkerülés, lejátszásszám, "
          "soha / nemrég / régen játszott, rendezés és korlát (%s | %s | %s | %s | %s)",
          genre.c_str(), any.c_str(), old.c_str(), most.c_str(), notWeek.c_str());

    {   // a lejátszó és a sor mérője: valós idejű lejátszásnál a napló feljegyzi a számot (a fele, 2 s után)
        QueueFiles f;
        f.add("te", 48000, 2, 4 * 48000, 0.2f);
        player::PlayStats stats;
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, f.resolve());
        q.setPlayedCallback([&](const std::string& id) { stats.record(id); });
        q.play(f.items({ "te" }), 0);
        for (int i = 0; i < 12 && stats.get("te").plays == 0; ++i) {   // 0,25 s-onként 0,25 s hang, legfeljebb 3 s
            pullFrames(p, *out, 12000);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        const uint32_t plays = stats.get("te").plays;
        std::this_thread::sleep_for(std::chrono::milliseconds(600));   // ugyanaz a lejátszás nem számít újra
        CHECK(plays == 1 && stats.get("te").plays == 1, "a sor mérője: valós idejű lejátszásnál egy feljegyzés a napló számára");
    }
}

static void testLibraryCache() {
    std::printf("[12] Zenetár gyorsítótár és változásfigyelés (5.2)\n");
    const fs::path root = aq_test::tempRoot("aq_player") / "aq_library_cache_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / u8"Mappa1");
    fs::create_directories(root / u8"Mappa2");
    fs::copy_file(kData + "/player_stereo44.flac", root / u8"Mappa1" / "song1.flac");
    fs::copy_file(kData + "/player_stereo44.ogg", root / u8"Mappa1" / "song2.ogg");
    fs::copy_file(kData + "/player_mono48.flac", root / u8"Mappa2" / "song3.flac");

    const auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };
    std::string cacheStore;
    auto loadFn = [&cacheStore] { return cacheStore; };
    auto saveFn = [&cacheStore](const std::string& doc) { cacheStore = doc; };

    // 1. Első bejárás gyorsítótár nélkül: lefut, és elmenti a gyorsítótárat
    {
        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        lib.setRoots({ u8s(root) });
        CHECK(lib.waitIdle(10000), "első bejárás lefut");
        CHECK(!lib.cached(), "bejárás után nem a gyorsítótárból van");
        CHECK(!cacheStore.empty(), "gyorsítótár elmentve a memóriába (library-cache.json)");
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 3, "3 szám beindexelve");
    }

    // 2. Második indítás: azonnal a gyorsítótárból van az index!
    std::string id1, id2, id3;
    {
        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        // A háttérbejárás csak a kézi indításra induljon (különben a 3 apró fájlt a 20 ms-os várakozás után gyorsan
        // végigjárja, és terhelt gépen a cached jelzés az ellenőrzések között már hamis lehet: versenyhelyzet)
        lib.setScanStartDelay(std::chrono::minutes(5));
        lib.setRoots({ u8s(root) });
        // Azonnal a setRoots után ellenőrizzük: azonnal betöltődött a gyorsítótárból!
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 3, "azonnali indulás: a gyorsítótárból 3 szám azonnal elérhető");
        CHECK(lib.cached(), "indikáció: cached = true az induláskor");
        CHECK(lib.infoJson(false).find("\"cached\":true") != std::string::npos, "infoJson-ban cached: true");
        id1 = snap->tracks[0].id;
        id2 = snap->tracks[1].id;
        id3 = snap->tracks[2].id;

        // A háttérellenőrzés indítása (a várakozást a rescan megszakítja), majd megvárjuk
        lib.rescan();
        CHECK(lib.waitIdle(10000), "háttérellenőrzés lefut");
        CHECK(!lib.cached(), "háttérellenőrzés után cached = false");
        auto snap2 = lib.snapshot();
        CHECK(snap2->tracks.size() == 3, "a friss indexben is 3 szám van");
        CHECK(snap2->tracks[0].id == id1 && snap2->tracks[1].id == id2 && snap2->tracks[2].id == id3,
              "az azonosítók (t...) a gyorsítótárból és a lemezről bájtra megegyeznek");
    }

    // 3. Fájl módosítása: újranyitás és gyorsítótár frissül
    {
        fs::copy_file(kData + "/player_mono48.flac", root / u8"Mappa1" / "song1.flac", fs::copy_options::overwrite_existing);

        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        lib.setRoots({ u8s(root) });
        CHECK(lib.waitIdle(10000), "módosítás utáni bejárás lefut");
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 3, "módosítás után is 3 szám");
        bool foundMono = false;
        for (const auto& t : snap->tracks) {
            if (t.file == "song1.flac" && t.title == "Monó FLAC 24 bit") foundMono = true;
        }
        CHECK(foundMono, "módosult fájl felismerve és újracímkézve");
    }

    // 4. Fájl törlése: kiesik az indexből és a mentett gyorsítótárból
    {
        fs::remove(root / u8"Mappa1" / "song1.flac", ec);

        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        lib.setRoots({ u8s(root) });
        CHECK(lib.waitIdle(10000), "törlés utáni bejárás lefut");
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 2, "törölt fájl kiesett az indexből (maradt 2)");
    }

    // 5. Sérült gyorsítótár: eldobja, nem omlik össze, friss bejárást végez
    {
        cacheStore = "{ nem érvényes json ...";
        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        lib.setRoots({ u8s(root) });
        CHECK(!lib.cached(), "sérült gyorsítótár esetén nem cached állapot");
        CHECK(lib.waitIdle(10000), "sérült gyorsítótár esetén tiszta bejárás lefut");
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 2, "tiszta bejárás megtalálta a 2 meglévő fájlt");
        CHECK(cacheStore.rfind("{\"version\":1", 0) == 0, "új, érvényes gyorsítótár kiírva");
    }

    // 6. Eltérő verziószámú gyorsítótár: eldobja
    {
        cacheStore = "{\"version\":999,\"roots\":[\"" + u8s(root) + "\"],\"tracks\":[]}";
        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        lib.setRoots({ u8s(root) });
        CHECK(!lib.cached(), "eltérő verziójú gyorsítótár eldobva");
        CHECK(lib.waitIdle(10000), "bejárás lefut");
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 2, "index felépült");
    }

    // 7. Kézi rescan kérés
    {
        library::MusicLibrary lib;
        lib.setCacheStorage(loadFn, saveFn);
        lib.setRoots({ u8s(root) });
        CHECK(lib.waitIdle(10000), "indítás befejezve");
        fs::copy_file(kData + "/player_stereo44.flac", root / u8"Mappa1" / "song_uj.flac");
        lib.rescan();
        CHECK(lib.waitIdle(10000), "kézi rescan befejezve");
        auto snap = lib.snapshot();
        CHECK(snap->tracks.size() == 3, "kézi rescan megtalálta az új fájlt (összesen 3)");
    }

    fs::remove_all(root, ec);
}

static void testPhoneStream() {
    std::printf("[13] Telefonos zeneátvitel (4b)\n");
    std::error_code ec;
    const fs::path cacheDir = player::fromUtf8Path(tmpPath("aq_phone_cache"));
    fs::remove_all(cacheDir, ec);

    player::PhoneCache cache(player::toUtf8Path(cacheDir));

    // 1. Azonosító és kiterjesztés ellenőrzése
    CHECK(player::PhoneCache::sanitizeId("p_1234abcd") && player::PhoneCache::sanitizeId("track-99_OK") &&
          !player::PhoneCache::sanitizeId("") && !player::PhoneCache::sanitizeId("../evil") &&
          !player::PhoneCache::sanitizeId("id with spaces") && !player::PhoneCache::sanitizeId(std::string(70, 'a')),
          "PhoneCache: érvényes és érvénytelen azonosítók szűrése");
    CHECK(player::PhoneCache::sanitizeExt("flac") && player::PhoneCache::sanitizeExt("mp3") &&
          player::PhoneCache::sanitizeExt("wav") && player::PhoneCache::sanitizeExt("wv") && !player::PhoneCache::sanitizeExt("exe") &&
          !player::PhoneCache::sanitizeExt("sh"), "PhoneCache: engedélyezett kiterjesztések (flac, wav, mp3, ogg, m4a, aac, opus, wv)");

    // 2. AEPF keret csomagolása és olvasása
    {
        const std::string dummy = "AQULIFY_AUDIO_RAW_DATA_TEST_1234567890";
        const std::string frame = player::buildAepfFrame(0x01, "p_test_01", "flac", 100, 200, dummy.data(), dummy.size());
        player::AepfHeader hdr;
        CHECK(player::parseAepfFrame(frame, hdr), "AEPF keret sikeresen kibontva");
        CHECK(hdr.version == 1 && hdr.flags == 0x01 && hdr.eof() && hdr.id == "p_test_01" && hdr.ext == "flac" &&
              hdr.offset == 100 && hdr.totalSize == 200 && hdr.dataLen == dummy.size() &&
              std::memcmp(hdr.data, dummy.data(), dummy.size()) == 0,
              "AEPF mezők pontos egyezése (verzió, flagek, offset, totalSize, azonosító, adat)");

        // Hibás keret
        player::AepfHeader badHdr;
        std::string badFrame = frame;
        badFrame[0] = 'X';
        CHECK(!player::parseAepfFrame(badFrame, badHdr), "hibás magic elutasítva");
        CHECK(!player::parseAepfFrame("rövid", badHdr), "túl rövid keret elutasítva");
    }

    // 3. Darabolt írás a gyorsítótárba
    {
        // 1. darab: 10 bájt
        const std::string part1 = "1234567890";
        auto res1 = cache.writeChunk("p_track1", "flac", 0, 25, part1.data(), part1.size(), false);
        CHECK(res1.ok && !res1.completed, "1. darab sikeresen kiírva, még nincs kész");
        CHECK(!cache.hasTrack("p_track1", "flac", 25), "még nem létezik a végleges fájl");

        // 2. darab: 15 bájt, EOF
        const std::string part2 = "ABCDEFGHIJKLMNO";
        auto res2 = cache.writeChunk("p_track1", "flac", 10, 25, part2.data(), part2.size(), true);
        CHECK(res2.ok && res2.completed && !res2.finalPath.empty(), "2. darab kiírva, EOF -> végleges fájl elkészült");
        CHECK(cache.hasTrack("p_track1", "flac", 25), "hasTrack megtalálja az elkészült fájlt");

        std::string resolved;
        CHECK(cache.resolve("p_track1", resolved) && resolved == res2.finalPath, "resolve megtalálja a számot");

        // Tartalom ellenőrzése
        std::ifstream in(res2.finalPath, std::ios::binary);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(content == "1234567890ABCDEFGHIJKLMNO", "a végleges fájl tartalma pontosan megegyezik a darabokkal");
    }

    // 4. Okos párosítás és híd integráció
    {
        library::MusicLibrary lib;
        const std::string root = tmpPath("aq_phone_lib_root");
        fs::create_directories(player::fromUtf8Path(root), ec);
        fs::copy_file(kData + "/player_stereo44.flac", player::fromUtf8Path(root) / "local_song.flac", fs::copy_options::overwrite_existing, ec);
        lib.setRoots({ root });
        CHECK(lib.waitIdle(10000), "helyi könyvtár bejárva");

        auto snap = lib.snapshot();
        CHECK(!snap->tracks.empty(), "helyi szám beindexelve");
        const auto& localTr = snap->tracks[0];

        // Okos párosítás teszt
        std::string matchedId;
        CHECK(lib.matchLocalTrack(localTr.title, localTr.artist, localTr.duration, matchedId) && matchedId == localTr.id,
              "matchLocalTrack megtalálta a helyi számot cím, előadó és időtartam alapján");
        std::string noMatchId;
        CHECK(!lib.matchLocalTrack("Ismeretlen szám 999", "Bárki", 100.0, noMatchId),
              "matchLocalTrack helyesen nem talál ismeretlen számot");

        // Híd bekötése
        auto* out = new FakeOutput;
        player::FilePlayer fp{ std::unique_ptr<PlayerOutput>(out) };
        player::PlayQueue pq(fp, [&](const std::string& id, std::string& p) {
            if (id.rfind("p_", 0) == 0) return cache.resolve(id, p);
            return lib.trackPath(id, p);
        });
        player::PlaylistStore pls([](const std::string&) {});
        player::PlayStats pstats;
        BridgeCallbacks cb;
        library::attachLibrary(cb, lib, pq, pls, pstats, [](const std::string&) {}, &cache);

        // a) phone_track_offer egyező helyi számmal -> phone_track_have
        json::Value offerMatch;
        json::parse("{\"type\":\"phone_track_offer\",\"id\":\"p_local\",\"title\":\"" + localTr.title +
                   "\",\"artist\":\"" + localTr.artist + "\",\"duration\":" + std::to_string(localTr.duration) +
                   ",\"size\":50000,\"ext\":\"flac\"}", offerMatch);
        const std::string replyMatch = cb.phoneTrackRequest("phone_track_offer", offerMatch, true);
        CHECK(replyMatch.find("\"type\":\"phone_track_have\"") != std::string::npos &&
              replyMatch.find("\"local_id\":\"" + localTr.id + "\"") != std::string::npos,
              "híd: helyben meglévő számra phone_track_have válasz érkezik a helyi azonosítóval");

        // c) Bináris átvitel: a valódi FLAC tesztfájl átküldése AEPF keretben
        std::ifstream realFlac(kData + "/player_stereo44.flac", std::ios::binary);
        std::string flacBytes((std::istreambuf_iterator<char>(realFlac)), std::istreambuf_iterator<char>());
        CHECK(!flacBytes.empty(), "teszt FLAC beolvasva");

        // b) phone_track_offer új számmal -> phone_track_send
        json::Value offerNew;
        json::parse("{\"type\":\"phone_track_offer\",\"id\":\"p_stream_flac\",\"title\":\"Új telefonos szám\","
                    "\"artist\":\"Előadó\",\"duration\":1.5,\"size\":" + std::to_string(flacBytes.size()) + ",\"ext\":\"flac\"}", offerNew);
        const std::string replySend = cb.phoneTrackRequest("phone_track_offer", offerNew, true);
        CHECK(replySend.find("\"type\":\"phone_track_send\"") != std::string::npos &&
              replySend.find("\"offset\":0") != std::string::npos,
              "híd: hiányzó számra phone_track_send válasz jön darabkéréssel");

        const std::string aepfData = player::buildAepfFrame(0x01, "p_stream_flac", "flac", 0, flacBytes.size(),
                                                            flacBytes.data(), flacBytes.size());
        const std::string binReply = cb.phoneTrackBinary(aepfData);
        CHECK(binReply.find("\"type\":\"phone_track_ready\"") != std::string::npos &&
              binReply.find("\"status\":\"ready\"") != std::string::npos,
              "híd: AEPF keret fogadása után phone_track_ready érkezik");

        // d) Újbóli offer már cached állapotot jelez
        const std::string replyCached = cb.phoneTrackRequest("phone_track_offer", offerNew, true);
        CHECK(replyCached.find("\"type\":\"phone_track_ready\"") != std::string::npos &&
              replyCached.find("\"status\":\"cached\"") != std::string::npos,
              "híd: meglévő számra azonnali cached válasz");

        // e) Lejátszás indítása a telefonos számmal (library_play)
        json::Value playPhone;
        json::parse("{\"type\":\"library_play\",\"id\":\"p_stream_flac\",\"title\":\"Új telefonos szám\"}", playPhone);
        const std::string playRes = cb.libraryRequest("library_play", playPhone, true);
        CHECK(playRes.find("\"ok\":true") != std::string::npos && fp.hasTrack(),
              "híd: library_play p_ azonosítóval elindítja a lejátszást a gyorsítótárazott fájlból");
        fp.stop();

        // f) Borító kinyerése címkézett MP3-ból
        const std::string taggedPath = tmpPath("aq_player_tag.mp3");
        std::ifstream tagIn(taggedPath, std::ios::binary);
        if (tagIn.is_open()) {
            std::string tagBytes((std::istreambuf_iterator<char>(tagIn)), std::istreambuf_iterator<char>());
            const std::string aepfTag = player::buildAepfFrame(0x01, "p_stream_mp3", "mp3", 0, tagBytes.size(),
                                                               tagBytes.data(), tagBytes.size());
            cb.phoneTrackBinary(aepfTag);
            std::string mime, artBytes;
            CHECK(cb.libraryArt("p_stream_mp3", mime, artBytes) && !mime.empty() && !artBytes.empty(),
                  "híd: beágyazott borító sikeresen kinyerve a telefonról streamelt számból");
        } else {
            CHECK(true, "címkézett mp3 nem elérhető, átugorva");
        }

        // g) 4c: Másolás a PC zenei könyvtárába (phone_track_import)
        json::Value importReq;
        json::parse("{\"type\":\"phone_track_import\",\"id\":\"p_stream_flac\",\"ext\":\"flac\","
                    "\"title\":\"Mentett Szám\",\"artist\":\"Telefon Előadó\",\"album\":\"Telefon Album\"}", importReq);
        const std::string importRes = cb.phoneTrackRequest("phone_track_import", importReq, true);
        CHECK(importRes.find("\"type\":\"phone_track_imported\"") != std::string::npos &&
              importRes.find("\"ok\":true") != std::string::npos &&
              importRes.find("Aqulify a telefon") != std::string::npos,
              "híd: phone_track_import átmásolja a számot a PC zenei könyvtárába (Aqulify a telefonról)");

        CHECK(lib.waitIdle(10000), "importálás utáni bejárás lefut");
        auto snapAfter = lib.snapshot();
        bool foundImported = false;
        for (const auto& tr : snapAfter->tracks) {
            if (tr.path.find("Aqulify a telefon") != std::string::npos) foundImported = true;
        }
        CHECK(foundImported, "az importált szám bekerült a PC állandó zenetárába és indexébe");

        // h) 4d: Eszközök közötti listák (cross-device playlists)
        // 1. Alias és waitForTrack teszt PhoneCache-ben
        cache.setAlias("p_alias_test", kData + "/player_stereo44.flac");
        std::string aliasResolved;
        CHECK(cache.resolve("p_alias_test", aliasResolved) && aliasResolved == kData + "/player_stereo44.flac",
              "PhoneCache: setAlias és resolve feloldja az aliast a helyi fájlra");

        std::string waitResolved;
        CHECK(cache.waitForTrack("p_alias_test", std::chrono::milliseconds(50), waitResolved),
              "PhoneCache: waitForTrack azonnal sikeres meglévő aliasnál");
        CHECK(!cache.waitForTrack("p_nonexistent", std::chrono::milliseconds(50), waitResolved),
              "PhoneCache: waitForTrack időtúllépéssel elutasítja a nem létező számot");

        // 2. Telefonos szám hozzáadása lejátszási listához (playlist_create source: phone_track)
        json::Value plCreateReq;
        json::parse("{\"type\":\"playlist_create\",\"name\":\"Telefon Listám\","
                    "\"source\":\"phone_track\",\"id\":\"p_match_track\",\"title\":\"" + localTr.title +
                    "\",\"artist\":\"" + localTr.artist + "\",\"duration\":" + std::to_string(localTr.duration) + "}", plCreateReq);
        const std::string plCreateRes = cb.queueRequest("playlist_create", plCreateReq, true);
        CHECK(plCreateRes.find("\"type\":\"playlist\"") != std::string::npos &&
              plCreateRes.find("Telefon List") != std::string::npos,
              "híd: playlist_create sikeresen létrehozza a listát telefonos számmal");

        json::Value plCreatedVal;
        json::parse(plCreateRes, plCreatedVal);
        const std::string plId = plCreatedVal.get("id") ? plCreatedVal.get("id")->stringOr("") : "";
        CHECK(!plId.empty(), "létrejött lista azonosító érvényes");

        // 3. Több telefonos szám hozzáadása (source: phone_tracks)
        json::Value plAddReq;
        json::parse("{\"type\":\"playlist_add\",\"id\":\"" + plId + "\",\"source\":\"phone_tracks\",\"items\":["
                    "{\"id\":\"p_cached_track\",\"title\":\"Mentett Szám\",\"duration\":1.5},"
                    "{\"id\":\"p_missing_track\",\"title\":\"Hiányzó Szám\",\"duration\":3.0}"
                    "]}", plAddReq);
        const std::string plAddRes = cb.queueRequest("playlist_add", plAddReq, true);
        CHECK(plAddRes.find("\"type\":\"playlist\"") != std::string::npos,
              "híd: playlist_add (phone_tracks) több számot sikeresen hozzáad a listához");

        // 4. Lista lekérése (playlist_get): elérhetőség és forrásjelölések ellenőrzése
        json::Value plGetReq;
        json::parse("{\"type\":\"playlist_get\",\"id\":\"" + plId + "\"}", plGetReq);
        const std::string plGetRes = cb.queueRequest("playlist_get", plGetReq, true);
        CHECK(plGetRes.find("\"source\":\"phone\"") != std::string::npos, "a tételeknél megjelenik a source: phone");
        CHECK(plGetRes.find("\"id\":\"p_match_track\"") != std::string::npos &&
              plGetRes.find("\"matched\":true") != std::string::npos,
              "okos egyeztetés a listában: a PC-n meglévő telefonos szám matched: true és available: true");
        CHECK(plGetRes.find("\"id\":\"p_missing_track\"") != std::string::npos &&
              plGetRes.find("\"available\":false") != std::string::npos,
              "hiányzó telefonos számnál kapcsolat nélkül available: false");

        // 5. Lista lejátszása (queue_play): az egyeztetett szám lefut a sorban a helyi fájlból
        json::Value qPlayReq;
        json::parse("{\"type\":\"queue_play\",\"source\":\"playlist\",\"id\":\"" + plId + "\",\"start\":\"p_match_track\"}", qPlayReq);
        const std::string qPlayRes = cb.queueRequest("queue_play", qPlayReq, true);
        CHECK(qPlayRes.find("\"type\":\"queue\"") != std::string::npos && fp.hasTrack(),
              "híd: queue_play elindítja a lejátszást a listából az okosan egyeztetett helyi másolatból");
        fp.stop();

        fs::remove_all(player::fromUtf8Path(root), ec);
    }

    fs::remove_all(cacheDir, ec);
}

static void testErrors() {
    std::printf("[6] Hibás és nem támogatott fájl\n");
    const std::string bad = tmpPath("aq_player_bad.flac");
    { std::ofstream f(bad); f << "nem hangfájl"; }
    std::string err1, err2, err3;
    const bool badOpen = openDecoder(bad, &err1) == nullptr;
    const bool wmaOpen = openDecoder("valami.wma", &err2) == nullptr;
    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    const bool playerFails = !p.open(bad, &err3);
    CHECK(badOpen && !err1.empty() && wmaOpen && !err2.empty() && playerFails && !p.hasTrack() && !out->opened,
          "hibás FLAC: \"%s\"; .wma: \"%s\"; a lejátszó nem nyit hangfolyamot", err1.c_str(), err2.c_str());
    CHECK(isSupportedFile("a/B.FLAC") && isSupportedFile("x.Mp3") && isSupportedFile("y.ogg") &&
          isSupportedFile("m.M4A") && isSupportedFile("z.aac") && isSupportedFile("Z.AAC") &&
          isSupportedFile("a.alac") && isSupportedFile("c.CAF") &&
          isSupportedFile("s.opus") && isSupportedFile("T.OPUS") &&
          isSupportedFile("song.wv") && isSupportedFile("TRACK.WV") &&
          !isSupportedFile("z.wma") &&
          !isSupportedFile("mappa.flac/fajl"), "kiterjesztés-felismerés (kis- és nagybetű, AAC/M4A is, mappanév nem számít)");
    std::error_code ec;
    fs::remove(bad, ec);
}

/** ALAC: a csomag hosszát a fájl írja elő; a dekóder ennél többet nem írhat a saját puffereibe. */
static void testAlacFrameLength() {
    std::printf("[6b] ALAC: a szokásostól eltérő és hibás csomaghossz\n");
    std::ifstream in(kData + "/player_stereo44.m4a", std::ios::binary);
    std::vector<char> src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const unsigned char mark[] = { 0, 0, 0x10, 0, 0, 16 };   // frameLength = 4096, compatibleVersion = 0, bitDepth = 16
    const auto at = std::search(src.begin(), src.end(), std::begin(mark), std::end(mark),
                                [](char a, unsigned char b) { return static_cast<unsigned char>(a) == b; });
    CHECK(at != src.end(), "az ALAC-beállítás megvan a tesztfájlban");
    if (at == src.end()) return;
    const size_t pos = static_cast<size_t>(at - src.begin());
    const std::string path = tmpPath("aq_player_alac_hossz.m4a");
    const auto openWith = [&](uint32_t frames) {
        std::vector<char> b = src;
        for (int i = 0; i < 4; ++i) b[pos + static_cast<size_t>(i)] = static_cast<char>((frames >> (24 - 8 * i)) & 0xFFu);
        { std::ofstream f(path, std::ios::binary); f.write(b.data(), static_cast<std::streamsize>(b.size())); }
        return openDecoder(path);
    };
    std::vector<float> buf(4096 * 2);
    for (const uint32_t frames : { 1u, 352u, 1152u }) {
        auto d = openWith(frames);
        size_t got = 0, most = 0;
        for (size_t g; d && got < 200000 && (g = d->read(buf.data(), 4096)) > 0;) { got += g; most = std::max(most, g); }
        CHECK(most <= 4096, "%u keretes csomag: nincs memórián kívüli írás (%zu keret)", frames, got);
    }
    CHECK(!openWith(0) && !openWith(0xFFFFFFFFu), "a nulla és a képtelen csomaghosszt visszautasítja");
    auto good = openWith(4096);
    size_t total = 0;
    for (size_t g; good && (g = good->read(buf.data(), 4096)) > 0;) total += g;
    CHECK(good && total == good->totalFrames(), "a szokásos csomaghossz változatlanul szól (%zu keret)", total);
    good.reset();
    std::error_code ec;
    fs::remove(path, ec);
}

/** TXXX keret (Latin-1): leírás + érték. */
static std::vector<uint8_t> txxx(const std::string& desc, const std::string& value) {
    std::vector<uint8_t> b = { 0 };
    b.insert(b.end(), desc.begin(), desc.end()); b.push_back(0);
    b.insert(b.end(), value.begin(), value.end());
    return b;
}

static void testReplayGain() {
    std::printf("[RG] ReplayGain: címkék (Vorbis, Opus R128, ID3 TXXX), erősítés a lejátszóban\n");
    TrackTags t;
    const std::string c1 = "REPLAYGAIN_TRACK_GAIN=-6.50 dB", c2 = "replaygain_album_peak=0.988", c3 = "R128_ALBUM_GAIN=-2560";
    detail::applyVorbisComment(c1.data(), c1.size(), t);
    detail::applyVorbisComment(c2.data(), c2.size(), t);
    detail::applyVorbisComment(c3.data(), c3.size(), t);
    CHECK(std::abs(t.rgTrackGain + 6.5f) < 1e-4f && std::abs(t.rgAlbumPeak - 0.988f) < 1e-4f && std::abs(t.rgAlbumGain + 5.0f) < 1e-4f,
          "Vorbis: szám %.2f dB, album csúcs %.3f, R128 album -2560 -> %.2f dB (a -18 LUFS-os referenciához)",
          t.rgTrackGain, t.rgAlbumPeak, t.rgAlbumGain);
    const std::vector<uint8_t> tag = id3Tag23({ id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_GAIN", "-6.02 dB")),
                                                id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_PEAK", "0.400000")) });
    TrackTags t2;
    detail::parseId3v2(tag.data(), tag.size(), t2);
    CHECK(std::abs(t2.rgTrackGain + 6.02f) < 1e-4f && std::abs(t2.rgTrackPeak - 0.4f) < 1e-4f, "ID3 TXXX: %.2f dB, csúcs %.3f",
          t2.rgTrackGain, t2.rgTrackPeak);

    // MP3 a fenti ID3 címkével: -6 dB szám szerint, a csúcs-korlát (1 / 0,4) nem szól bele
    std::vector<uint8_t> mp3 = readFile(kData + "/player_stereo44.mp3");
    std::vector<uint8_t> tagged = tag;
    tagged.insert(tagged.end(), mp3.begin(), mp3.end());
    const std::string path = tmpPath("aq_rg_test.mp3");
    { std::ofstream f(path, std::ios::binary); f.write(reinterpret_cast<const char*>(tagged.data()), static_cast<std::streamsize>(tagged.size())); }
    auto rms = [](const std::vector<float>& x) { double e = 0; for (float v : x) e += double(v) * v; return std::sqrt(e / std::max<size_t>(1, x.size())); };
    double level[3] = {};
    for (int mode = 0; mode < 3; ++mode) {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setReplayGain(mode == 0 ? 0 : 1, mode == 2 ? 3.0f : 0.0f, true);
        std::string err;
        if (!p.open(path, &err)) { CHECK(false, "a címkézett MP3 nem nyitható: %s", err.c_str()); return; }
        level[mode] = rms(pullFrames(p, *out, 22050));
    }
    const double dB = 20 * std::log10(level[1] / level[0]), dBpre = 20 * std::log10(level[2] / level[0]);
    CHECK(std::abs(dB + 6.02) < 0.05, "szám szerinti ReplayGain: %.2f dB (várt -6,02)", dB);
    CHECK(std::abs(dBpre + 3.02) < 0.05, "+3 dB előerősítéssel: %.2f dB (várt -3,02)", dBpre);

    // címke nélküli fájl ReplayGainnel: érintetlen
    const uint32_t sr = 48000;
    std::vector<float> src(sr * 2);
    for (size_t i = 0; i < sr; ++i) { src[2 * i] = static_cast<float>(0.3 * std::sin(0.01 * i)); src[2 * i + 1] = -src[2 * i]; }
    const std::string wav = tmpPath("aq_rg_plain.wav");
    writeWavFloat(wav, sr, 2, src);
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setReplayGain(2, 6.0f, true);
        std::string err;
        CHECK(p.open(wav, &err), "címke nélküli fájl megnyitva");
        const std::vector<float> a = pullFrames(p, *out, sr / 2);
        CHECK(a.size() == sr && std::equal(a.begin(), a.end(), src.begin()), "címke nélkül: bitpontos");
        p.stop();
    }
    std::error_code ec;
    fs::remove(path, ec);
    fs::remove(wav, ec);
}

/** Sony DSF v1.01 fájl összeállítása MSB-first csatornánkénti bájtokból + opcionális ID3v2 címkével. */
static void writeDsfTestFile(const std::string& path, uint32_t dsdRate, uint32_t channels,
                             const std::vector<std::vector<uint8_t>>& chBytesMsb,
                             const std::vector<uint8_t>& id3Tag) {
    constexpr uint32_t kBlockSize = 4096;
    const size_t rawPerCh = chBytesMsb[0].size();
    const uint64_t sampleCount = static_cast<uint64_t>(rawPerCh) * 8ULL;
    const size_t numBlocks = (rawPerCh + kBlockSize - 1) / kBlockSize;
    const uint64_t dataPayloadBytes = static_cast<uint64_t>(numBlocks) * kBlockSize * channels;
    const uint64_t dataChunkSize = 12ULL + dataPayloadBytes;
    const uint64_t metaOffset = id3Tag.empty() ? 0ULL : (28ULL + 52ULL + dataChunkSize);
    const uint64_t totalFileSize = 28ULL + 52ULL + dataChunkSize + id3Tag.size();

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(totalFileSize));
    auto w4 = [&](const char* id4) { out.insert(out.end(), id4, id4 + 4); };
    auto le32 = [&](uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    auto le64 = [&](uint64_t v) {
        le32(static_cast<uint32_t>(v & 0xFFFFFFFFULL));
        le32(static_cast<uint32_t>(v >> 32));
    };
    w4("DSD "); le64(28); le64(totalFileSize); le64(metaOffset);
    w4("fmt "); le64(52); le32(1); le32(0); le32(channels == 1 ? 1u : 2u); le32(channels);
    le32(dsdRate); le32(1); le64(sampleCount); le32(kBlockSize); le32(0);
    w4("data"); le64(dataChunkSize);
    for (size_t blk = 0; blk < numBlocks; ++blk) {
        for (uint32_t c = 0; c < channels; ++c) {
            for (uint32_t i = 0; i < kBlockSize; ++i) {
                const size_t idx = blk * kBlockSize + i;
                const uint8_t b = (idx < rawPerCh) ? dsd::reverseBits8(chBytesMsb[c][idx]) : 0x00u;
                out.push_back(b);
            }
        }
    }
    out.insert(out.end(), id3Tag.begin(), id3Tag.end());
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

static void testDsdDop() {
    std::printf("[DoP] Natív DSD-lejátszás (DoP 1.1): 24 bites szavak, marker, bájtsorrend, csend a váltáskor, ReplayGain kimarad, PCM visszalépés\n");
    constexpr uint32_t kDsd64Rate = 2822400;
    constexpr uint32_t kDopRate = 176400;
    constexpr size_t kDopFrames = 4096;
    constexpr size_t kBytesPerCh = kDopFrames * 2;

    std::vector<uint8_t> leftMsb(kBytesPerCh), rightMsb(kBytesPerCh);
    for (size_t i = 0; i < kBytesPerCh; ++i) {
        leftMsb[i] = static_cast<uint8_t>((i * 37u + 0x12u) & 0xFFu);
        rightMsb[i] = static_cast<uint8_t>((i * 73u + 0xA5u) & 0xFFu);
    }
    const std::vector<uint8_t> rgTag = id3Tag23({
        id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_GAIN", "-9.50 dB")),
        id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_PEAK", "0.950000"))
    });
    const std::string dsfPath = tmpPath("aq_dop_test.dsf");
    writeDsfTestFile(dsfPath, kDsd64Rate, 2, { leftMsb, rightMsb }, rgTag);

    const std::string wavPath = tmpPath("aq_dop_pcm48.wav");
    std::vector<float> wavSrc(4800 * 2, 0.25f);
    writeWavFloat(wavPath, 48000, 2, wavSrc);

    // 1. DoP engedélyezve, kizárólagos kimenet (settle = true, allowDop = true), ReplayGain bekapcsolva (-9,5 dB + -6 dB előerősítés):
    //    a kimenetre pontosan a várt 24 bites DoP-szavak jutnak, a ReplayGain nem módosít rajtuk, a váltási csend 0xAA (nem 0).
    {
        auto* out = new FakeOutput;
        out->settle = true;
        out->allowDop = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setDsdDop(true);
        p.setReplayGain(1, -6.0f, true);

        std::string err;
        const bool opened = p.open(dsfPath, &err);
        CHECK(opened && p.isDopActive() && out->dopMode && out->rate == kDopRate &&
              p.dopDsdRate() == kDsd64Rate && p.currentGainDb() == 0.0f && p.dopFallbackReason().empty(),
              "DoP megnyitás: %u Hz DoP (DSD %u Hz), ReplayGain erősítés %.1f dB (kimarad)",
              out->rate, p.dopDsdRate(), p.currentGainDb());

        const size_t lead = static_cast<size_t>(p.leadInFrames());
        const size_t expectedLead = ((kDopRate * FilePlayer::kRateSettleMs / 1000) + 1u) & ~uint64_t{1};
        CHECK(lead == expectedLead && (lead % 2) == 0,
              "DoP indítási csend: %zu keret (%u ms, páros keretszám a markerfázishoz)", lead, FilePlayer::kRateSettleMs);

        const std::vector<int32_t> all = pullDopFrames(p, *out, lead + kDopFrames);
        CHECK(all.size() == (lead + kDopFrames) * 2, "DoP keretek hiánytalanul kiolvasva (%zu minta)", all.size());

        bool silenceOk = all.size() >= lead * 2;
        bool nonZeroSilence = true;
        for (size_t f = 0; silenceOk && f < lead; ++f) {
            const uint8_t wantMarker = (f % 2 == 0) ? 0x05u : 0xFAu;
            const int32_t wantWord = dsd::packDopSample(dsd::kDsdSilenceByte, dsd::kDsdSilenceByte, wantMarker);
            const int32_t wl = all[f * 2], wr = all[f * 2 + 1];
            if (wl == 0 || wr == 0) nonZeroSilence = false;
            if (wl != wantWord || wr != wantWord) silenceOk = false;
        }
        CHECK(silenceOk && nonZeroSilence,
              "DoP indítási csend: minden keret csomagolt 0x%02X (0x05AAAA / 0xFAAAAA), soha nem nulla PCM",
              dsd::kDsdSilenceByte);

        bool payloadOk = all.size() == (lead + kDopFrames) * 2;
        for (size_t f = 0; payloadOk && f < kDopFrames; ++f) {
            const size_t idx = (lead + f) * 2;
            const int32_t wl = all[idx], wr = all[idx + 1];
            const uint8_t wantMarker = ((lead + f) % 2 == 0) ? 0x05u : 0xFAu;
            uint8_t l0 = 0, l1 = 0, r0 = 0, r1 = 0, ml = 0, mr = 0;
            dsd::unpackDopSample(wl, ml, l0, l1);
            dsd::unpackDopSample(wr, mr, r0, r1);
            if (ml != wantMarker || mr != wantMarker ||
                l0 != leftMsb[f * 2] || l1 != leftMsb[f * 2 + 1] ||
                r0 != rightMsb[f * 2] || r1 != rightMsb[f * 2 + 1]) {
                payloadOk = false;
            }
        }
        CHECK(payloadOk, "DoP szavak: váltakozó 0x05/0xFA marker mindkét csatornán, pontos MSB-first bájtsorrend, ReplayGain nem változtat rajtuk");

        // Tekerés DoP módban az 1024. DoP-keretre (2048. DSD-bájtra)
        p.seek(1024.0 / static_cast<double>(kDopRate));
        const std::vector<int32_t> afterSeek = pullDopFrames(p, *out, 256);
        bool seekOk = afterSeek.size() == 256 * 2;
        uint8_t prevMarker = 0;
        for (size_t f = 0; seekOk && f < 256; ++f) {
            uint8_t l0 = 0, l1 = 0, r0 = 0, r1 = 0, ml = 0, mr = 0;
            dsd::unpackDopSample(afterSeek[f * 2], ml, l0, l1);
            dsd::unpackDopSample(afterSeek[f * 2 + 1], mr, r0, r1);
            if ((ml != 0x05u && ml != 0xFAu) || ml != mr || (f > 0 && ml == prevMarker)) seekOk = false;
            prevMarker = ml;
            const size_t bIdx = (1024 + f) * 2;
            if (l0 != leftMsb[bIdx] || l1 != leftMsb[bIdx + 1] ||
                r0 != rightMsb[bIdx] || r1 != rightMsb[bIdx + 1]) {
                seekOk = false;
            }
        }
        CHECK(seekOk, "DoP tekerés az 1024. keretre: a 2048. DSD-bájttól folytatódik bitpontosan, folyamatos markerrel");

        // Páratlan számú csendkeret a hangfolyamban (mint egy alulcsordulásnál): utána is folytonos a jelölő-váltakozás,
        // különben a DAC egy pillanatra kiesne a DoP-módból (hallható reccsenés)
        p.pause();
        std::vector<int32_t> gap(3 * 2);
        {
            std::lock_guard<std::mutex> l(out->m);
            out->renderDop(gap.data(), 3);
        }
        p.play();
        const std::vector<int32_t> afterGap = pullDopFrames(p, *out, 64);
        bool gapOk = afterGap.size() == 64 * 2;
        uint8_t prev = static_cast<uint8_t>((static_cast<uint32_t>(gap[4]) >> 16) & 0xFFu);
        for (size_t f = 0; gapOk && f < 64; ++f) {
            uint8_t l0 = 0, l1 = 0, r0 = 0, r1 = 0, ml = 0, mr = 0;
            dsd::unpackDopSample(afterGap[f * 2], ml, l0, l1);
            dsd::unpackDopSample(afterGap[f * 2 + 1], mr, r0, r1);
            if ((ml != 0x05u && ml != 0xFAu) || ml != mr || ml == prev) gapOk = false;
            prev = ml;
            const size_t bIdx = (1024 + 256 + f) * 2;
            if (l0 != leftMsb[bIdx] || l1 != leftMsb[bIdx + 1] || r0 != rightMsb[bIdx] || r1 != rightMsb[bIdx + 1])
                gapOk = false;
        }
        CHECK(gapOk, "DoP: 3 csendkeret (alulcsordulás) után is folytonos a 0x05/0xFA váltakozás, az adat bitpontos");

        // DoP -> PCM váltás: új PCM hangfolyam nyílik csenddel
        CHECK(p.open(wavPath, &err) && !p.isDopActive() && !out->dopMode && out->rate == 48000,
              "DoP -> PCM váltás: 48 kHz-es PCM kimenetre vált");
        const size_t pcmLead = static_cast<size_t>(p.leadInFrames());
        const std::vector<float> pcmGot = pullFrames(p, *out, pcmLead + 256);
        const bool pcmZeros = pcmGot.size() == (pcmLead + 256) * 2 &&
                              std::all_of(pcmGot.begin(), pcmGot.begin() + pcmLead * 2, [](float v) { return v == 0.0f; });
        const bool pcmExact = pcmZeros && std::all_of(pcmGot.begin() + pcmLead * 2, pcmGot.end(), [](float v) { return v == 0.25f; });
        CHECK(pcmLead == 48000u * FilePlayer::kRateSettleMs / 1000 && pcmExact,
              "DoP -> PCM váltás: %zu keret PCM-csend, utána a PCM minta", pcmLead);

        // PCM -> DoP váltás: újra DoP-csenddel (0xAA) indul
        CHECK(p.open(dsfPath, &err) && p.isDopActive() && out->dopMode && out->rate == kDopRate && p.leadInFrames() == expectedLead,
              "PCM -> DoP váltás: újra %u Hz DoP kimenet %zu keret DoP-csenddel", out->rate, expectedLead);
        p.stop();
    }

    // 2. Visszalépés PCM-re, ha a kimenet nem fogadja el a DoP-ot (allowDop = false):
    {
        auto* out = new FakeOutput;
        out->settle = true;
        out->allowDop = false;
        out->dopFailReason = "format";
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setDsdDop(true);

        std::string err;
        const bool opened = p.open(dsfPath, &err);
        CHECK(opened && !p.isDopActive() && !out->dopMode && out->rate == 88200 && p.dopFallbackReason() == "format",
              "DoP elutasítva (\"%s\"): automatikus visszalépés %u Hz PCM-re", p.dopFallbackReason().c_str(), out->rate);
        const size_t pcmLead = static_cast<size_t>(p.leadInFrames());
        const std::vector<float> pcmFallback = pullFrames(p, *out, pcmLead + 512);
        CHECK(pcmFallback.size() == (pcmLead + 512) * 2,
              "PCM visszalépés: %zu csendkeret + 512 dekódolt PCM-keret", pcmLead);
        p.stop();
    }

    // 2b. DSD->DSD váltás: azonos DSD-fokozat (DSD64 -> DSD64) újranyitás nélkül, töretlen DoP-jelölővel
    //     és rövid DSD-csenddel (kDsdSwitchSilenceMs); eltérő DSD-fokozat (DSD64 -> DSD128) újranyitással + kRateSettleMs csenddel.
    {
        std::vector<uint8_t> left2(kBytesPerCh, 0x3Cu), right2(kBytesPerCh, 0xC3u);
        const std::string dsfPath2 = tmpPath("aq_dop_test2.dsf");
        writeDsfTestFile(dsfPath2, kDsd64Rate, 2, { left2, right2 }, {});

        const std::string dsf128Path = tmpPath("aq_dop_test128.dsf");
        writeDsfTestFile(dsf128Path, kDsd64Rate * 2, 2, { left2, right2 }, {});

        auto* out = new FakeOutput;
        out->settle = true;
        out->allowDop = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setDsdDop(true);

        std::string err;
        CHECK(p.open(dsfPath, &err) && out->opens == 1, "DSD->DSD: első DSD64 megnyitva (opens=%d)", out->opens.load());
        const size_t initLead = static_cast<size_t>(p.leadInFrames());
        // Páratlan keretszámot (initLead + 513) húzunk ki, hogy a DoP-fázis folytonossága szigorúan tesztelődjön
        const std::vector<int32_t> part1 = pullDopFrames(p, *out, initLead + 513);
        const uint8_t lastMarker1 = static_cast<uint8_t>((static_cast<uint32_t>(part1[(initLead + 512) * 2]) >> 16) & 0xFFu);

        // Azonos DSD-fokozatú második fájl: NEM nyitja újra a kimenetet, rövid DSD-csenddel vált
        CHECK(p.open(dsfPath2, &err) && out->opens == 1 && out->rate == kDopRate,
              "DSD64->DSD64 váltás: kimenet újranyitás nélkül (opens=%d, rate=%u)", out->opens.load(), out->rate);
        const size_t swLead = static_cast<size_t>(p.leadInFrames());
        const size_t expectedSwLead = (kDopRate * FilePlayer::kDsdSwitchSilenceMs / 1000) & ~uint64_t{1};
        CHECK(swLead == expectedSwLead && swLead > 0 && (swLead % 2) == 0,
              "DSD64->DSD64 váltás: rövid, páros DSD-csend (%zu keret, várt %zu)", swLead, expectedSwLead);

        const std::vector<int32_t> part2 = pullDopFrames(p, *out, swLead + 256);
        bool markersOk = true, silenceOk = true, payload2Ok = true;
        uint8_t prevMarker = lastMarker1;
        for (size_t i = 0; i < swLead + 256; ++i) {
            const uint32_t wL = static_cast<uint32_t>(part2[2 * i]);
            const uint32_t wR = static_cast<uint32_t>(part2[2 * i + 1]);
            const uint8_t mL = static_cast<uint8_t>((wL >> 16) & 0xFFu);
            const uint8_t mR = static_cast<uint8_t>((wR >> 16) & 0xFFu);
            const uint8_t expectedM = (prevMarker == 0x05u) ? 0xFAu : 0x05u;
            if (mL != expectedM || mR != expectedM) markersOk = false;
            prevMarker = mL;
            if (i < swLead) {
                if ((wL & 0xFFFFu) != 0xAAAAu || (wR & 0xFFFFu) != 0xAAAAu) silenceOk = false;
            } else {
                if ((wL & 0xFFFFu) != 0x3C3Cu || (wR & 0xFFFFu) != 0xC3C3u) payload2Ok = false;
            }
        }
        CHECK(markersOk && silenceOk && payload2Ok,
              "DSD64->DSD64: töretlen 0x05/0xFA jelölő=%d, 0xAAAA DSD-csend=%d, 2. szám adatai=%d",
              markersOk ? 1 : 0, silenceOk ? 1 : 0, payload2Ok ? 1 : 0);

        // Eltérő DSD-fokozat (DSD64 -> DSD128): újranyitás + teljes kRateSettleMs csend
        CHECK(p.open(dsf128Path, &err) && out->opens == 2 && out->rate == kDopRate * 2 &&
              p.leadInFrames() == (((kDopRate * 2) * FilePlayer::kRateSettleMs / 1000) & ~uint64_t{1}),
              "DSD64->DSD128 váltás: újranyitás (opens=%d, rate=%u, lead=%llu)",
              out->opens.load(), out->rate, static_cast<unsigned long long>(p.leadInFrames()));
        p.stop();

        std::error_code ec2;
        fs::remove(dsfPath2, ec2);
        fs::remove(dsf128Path, ec2);
    }

#ifdef _WIN32
    // 3. WASAPI 24-in-32 (WAVEFORMATEXTENSIBLE wBitsPerSample=32, wValidBitsPerSample=24) és 24/24 bitpontos átadás:
    {
        const int32_t dopWords[2] = { 0x0005A1B2, 0x00FAA3B4 };
        uint8_t buf32[8] = {};
        const WasapiFormat fmt24in32{ 32, 24, false, 0, "24/32 bit DoP" };
        WasapiPlayerOutput::convertDop(dopWords, buf32, 2, fmt24in32);
        uint32_t w0 = 0, w1 = 0;
        std::memcpy(&w0, buf32, 4);
        std::memcpy(&w1, buf32 + 4, 4);
        CHECK(w0 == 0x05A1B200u && w1 == 0xFAA3B400u && buf32[0] == 0x00 && buf32[3] == 0x05 && buf32[7] == 0xFA,
              "WASAPI 24/32 bit DoP: MSB-igazított (<< 8) 32 bites keret (0x%08X, 0x%08X)", w0, w1);

        uint8_t buf24[6] = {};
        const WasapiFormat fmt24{ 24, 24, false, 0, "24 bit DoP" };
        WasapiPlayerOutput::convertDop(dopWords, buf24, 2, fmt24);
        CHECK(buf24[0] == 0xB2 && buf24[1] == 0xA1 && buf24[2] == 0x05 &&
              buf24[3] == 0xB4 && buf24[4] == 0xA3 && buf24[5] == 0xFA,
              "WASAPI 24 bit DoP: 3 bájtos kis-endián csomagolás");
    }
#endif

    std::error_code ec;
    fs::remove(dsfPath, ec);
    fs::remove(wavPath, ec);
}

static void testDsd580Quality() {
    std::printf("\n[DSD-580] Zárósáv (~140+ dB), double LUT pontosság, 0 késés, fájlszéli csendminták és részleges DSF-blokk\n");

    // 1. Zárósáv-csillapítás (>= 135 dB) és 20 kHz-es áteresztő sáv síkság (< 0,02 dB)
    {
        dsd::DsdToPcmConverter conv;
        CHECK(conv.init(2822400, 88200, 1), "DSD64->88200 szűrő inicializálása sikeres");
        const auto& h = conv.coeffs();
        auto magDb = [&](double fHz) {
            double re = 0.0, im = 0.0;
            const double w = 2.0 * kPi * fHz / 2822400.0;
            for (size_t n = 0; n < h.size(); ++n) {
                re += h[n] * std::cos(w * static_cast<double>(n));
                im -= h[n] * std::sin(w * static_cast<double>(n));
            }
            return 20.0 * std::log10(std::max(std::hypot(re, im), 1e-15));
        };
        const double h20k = magDb(20000.0);
        const double h42k = magDb(42000.0);
        const double h65k = magDb(65300.0);
        const double h68k = magDb(68200.0);
        CHECK(std::abs(h20k) < 0.02, "DSD FIR 20 kHz síkság: %.5f dB (< 0,02 dB)", h20k);
        CHECK(h42k < -135.0 && h65k < -138.0 && h68k < -140.0,
              "DSD FIR zárósáv: 42k=%.1f dB, 65.3k=%.1f dB, 68.2k=%.1f dB (cél < -135/-138/-140 dB)",
              h42k, h65k, h68k);
    }

    // 2. double LUT pontosság: 1 kHz SDM DSD64 összevetése közvetlen double konvolúcióval
    {
        dsd::DsdToPcmConverter conv;
        conv.init(2822400, 88200, 1);
        const size_t step = conv.bytesPerPcmFrame();
        const size_t fBytes = conv.filterBytes();
        const size_t nFrames = 512;
        const size_t totalBytes = fBytes + nFrames * step;

        // Egyszerű 1. rendű SDM 1 kHz-es szinusz (determinisztikus, gyors)
        std::vector<uint8_t> dsdBytes(totalBytes, 0);
        double integ = 0.0;
        const double phStep = 2.0 * kPi * 1000.0 / 2822400.0;
        double ph = 0.0;
        for (size_t b = 0; b < totalBytes; ++b) {
            uint8_t acc = 0;
            for (int bit = 0; bit < 8; ++bit) {
                const double x = 0.4 * std::sin(ph);
                ph += phStep;
                const uint8_t v = (integ >= 0.0) ? 1u : 0u;
                integ += x - (v ? 1.0 : -1.0);
                acc = static_cast<uint8_t>((acc << 1) | v);
            }
            dsdBytes[b] = acc;
        }

        conv.reset();
        conv.pushBytesOnly(dsdBytes.data(), fBytes - step);
        std::vector<float> got(nFrames, 0.0f);
        conv.process(dsdBytes.data() + (fBytes - step), nFrames, got.data());

        // Közvetlen double referencia-konvolúció ugyanazzal a coeffs() vektorral
        const auto& h = conv.coeffs();
        double sumSqErr = 0.0;
        double maxErr = 0.0;
        for (size_t f = 0; f < nFrames; ++f) {
            const size_t winBase = f * step;
            double ref = 0.0;
            for (size_t b = 0; b < fBytes; ++b) {
                const uint8_t byteVal = dsdBytes[winBase + b];
                for (int bit = 0; bit < 8; ++bit) {
                    const bool one = ((byteVal >> (7 - bit)) & 1) != 0;
                    ref += one ? h[b * 8 + bit] : -h[b * 8 + bit];
                }
            }
            ref *= dsd::DsdToPcmConverter::kOutputGain;
            const double err = static_cast<double>(got[f]) - ref;
            sumSqErr += err * err;
            maxErr = std::max(maxErr, std::abs(err));
        }
        const double rmsDb = 10.0 * std::log10(std::max(sumSqErr / static_cast<double>(nFrames) / 0.5, 1e-30));
        CHECK(rmsDb < -150.0 && maxErr < 1.5e-7,
              "DSD double LUT pontosság: ref-eltérés RMS=%.1f dBFS (< -150), max=%.2e (< 1.5e-7)",
              rmsDb, maxErr);
    }

    // 3. Nulla késés (0,000 minta eltolás) DSD64 (egyfokozatú) és DSD512 (kétfokozatú) DSF fájlon
    auto checkZeroDelay = [&](uint32_t dsdRate, const char* label) {
        const uint32_t step = (dsdRate / 88200u) / 8u;
        const size_t nFrames = 256;
        const size_t centerFrame = 128;
        std::vector<uint8_t> ch0(nFrames * step, 0x55u);
        // Egyetlen +1 bit (+2.0 Dirac-impulzus a 0.0 DC 0x55 háttéren) pontosan a centerFrame 0. DSD bitjénél
        ch0[centerFrame * step] = 0xD5u;
        const std::string p = tmpPath((std::string("aq_dsd_delay_") + label + ".dsf").c_str());
        writeDsfTestFile(p, dsdRate, 1, { ch0 }, {});
        std::string err;
        auto dec = openDecoder(p, &err, false);
        CHECK(dec != nullptr, "DSD %s késés-teszt megnyitva: %s", label, err.c_str());
        if (dec) {
            const auto pcm = decodeAll(*dec);
            CHECK(pcm.size() == nFrames, "DSD %s késés-teszt hossz: %zu == %zu", label, pcm.size(), nFrames);
            if (pcm.size() == nFrames) {
                // Baseline = -kOutputGain (-2.0); a csúcs pontosan centerFrame-nél, és szimmetrikus!
                size_t peakIdx = 0;
                float peakVal = pcm[0];
                for (size_t i = 1; i < nFrames; ++i) {
                    if (pcm[i] > peakVal) { peakVal = pcm[i]; peakIdx = i; }
                }
                const double sym1 = std::abs(static_cast<double>(pcm[centerFrame - 1]) - static_cast<double>(pcm[centerFrame + 1]));
                const double sym2 = std::abs(static_cast<double>(pcm[centerFrame - 2]) - static_cast<double>(pcm[centerFrame + 2]));
                CHECK(peakIdx == centerFrame && sym1 < 1e-5 && sym2 < 1e-5,
                      "DSD %s 0 késés: csúcs=%zu (várt %zu), szimmetria d1=%.2e d2=%.2e",
                      label, peakIdx, centerFrame, sym1, sym2);
            }
        }
        std::error_code ec;
        fs::remove(p, ec);
    };
    checkZeroDelay(2822400u, "dsd64");
    checkZeroDelay(22579200u, "dsd512");

    // 4. Fájl eleje/vége csendminta (0x69, 0x55) és részleges DSF blokk (nem 4096 többszöröse) -> nincs kattanás
    for (uint8_t pat : { uint8_t{0x69u}, uint8_t{0x55u} }) {
        // 1500 PCM keret = 6000 bájt (1 teljes 4096-os DSF blokk + 1904 bájt részleges blokk, 0x00 paddinggel a végén)
        const size_t nBytes = 6000;
        std::vector<uint8_t> chL(nBytes, pat), chR(nBytes, static_cast<uint8_t>(~pat));
        const std::string p = tmpPath(pat == 0x69u ? "aq_dsd_edge_69.dsf" : "aq_dsd_edge_55.dsf");
        writeDsfTestFile(p, 2822400u, 2, { chL, chR }, {});
        std::string err;
        auto dec = openDecoder(p, &err, false);
        CHECK(dec != nullptr, "DSD szél-teszt (0x%02X) megnyitva", pat);
        if (dec) {
            const auto pcm = decodeAll(*dec);
            double maxAbs = 0.0;
            for (float v : pcm) maxAbs = std::max(maxAbs, std::abs(static_cast<double>(v)));
            const double maxDb = 20.0 * std::log10(std::max(maxAbs, 1e-12));
            CHECK(maxAbs < 1e-5,
                  "DSD szél-teszt (0x%02X, részleges DSF blokk): max=%.2e (%.1f dBFS, cél < -100 dBFS)",
                  pat, maxAbs, maxDb);
        }
        std::error_code ec;
        fs::remove(p, ec);
    }
}

static void testAac580Fixes() {
    std::printf("\n[AAC-580] elst/iTunSMPB, valódi 5.1 + hangerő-védelem, <=24 kHz LC vs HE-AAC ADTS, sérült csomag, töredezett MP4\n");

    // Minimális legális AAC-LC raw_data_block (1ch mono csend: ID_SCE + ics_info(pred=0) + pulse/tns/gain=0 + ID_END = 4 bájt)
    const std::vector<uint8_t> kSilentMono = { 0x00u, 0x00u, 0x00u, 0x07u };
    // Minimális legális 5.1 AAC-LC raw_data_block (ID_SCE + ID_CPE + ID_CPE + ID_LFE + ID_END)
    std::vector<uint8_t> silent51;
    {
        uint32_t acc = 0;
        int bits = 0;
        auto put = [&](uint32_t v, int n) {
            for (int i = n - 1; i >= 0; --i) {
                acc = (acc << 1) | ((v >> i) & 1u);
                if (++bits == 8) { silent51.push_back(static_cast<uint8_t>(acc & 0xFFu)); bits = 0; }
            }
        };
        auto putIcs0 = [&]() { put(0, 8); put(0, 1); put(0, 2); put(0, 1); put(0, 6); put(0, 1); put(0, 1); put(0, 1); put(0, 1); };
        put(0, 3); put(0, 4); putIcs0();
        put(1, 3); put(0, 4); put(0, 1); putIcs0(); putIcs0();
        put(1, 3); put(1, 4); put(0, 1); putIcs0(); putIcs0();
        put(3, 3); put(0, 4); putIcs0();
        put(7, 3);
        if (bits > 0) silent51.push_back(static_cast<uint8_t>((acc << (8 - bits)) & 0xFFu));
    }

    auto makeAdtsFrame = [](uint8_t srIdx, uint8_t chCfg, const std::vector<uint8_t>& payload) {
        const uint32_t flen = static_cast<uint32_t>(7u + payload.size());
        std::vector<uint8_t> out(flen);
        out[0] = 0xFFu;
        out[1] = 0xF1u;
        out[2] = static_cast<uint8_t>((1u << 6) | ((srIdx & 0x0Fu) << 2) | ((chCfg >> 2) & 0x01u));
        out[3] = static_cast<uint8_t>(((chCfg & 0x03u) << 6) | ((flen >> 11) & 0x03u));
        out[4] = static_cast<uint8_t>((flen >> 3) & 0xFFu);
        out[5] = static_cast<uint8_t>(((flen & 0x07u) << 5) | 0x1Fu);
        out[6] = 0xFCu;
        std::memcpy(out.data() + 7, payload.data(), payload.size());
        return out;
    };

    // 1. Alacsony mintavétel (16 kHz AAC-LC ADTS): NEM duplázódhat 32 kHz-re!
    {
        const std::string p = tmpPath("aq_aac_16k_lc.aac");
        std::vector<uint8_t> adts;
        const auto fr = makeAdtsFrame(8u /* 16000 Hz */, 1u, kSilentMono);
        for (int i = 0; i < 10; ++i) adts.insert(adts.end(), fr.begin(), fr.end());
        { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(adts.data()), static_cast<std::streamsize>(adts.size())); }
        std::string err;
        auto d = openDecoder(p, &err);
        CHECK(d && d->sampleRate() == 16000u && d->channels() == 1u,
              "ADTS 16 kHz AAC-LC: nem duplázódik (%u Hz, várt 16000 Hz)", d ? d->sampleRate() : 0u);
        std::error_code ec; fs::remove(p, ec);
    }

    // 2. Valódi 5.1 AAC (downMatrix = 0 -> 6 csatorna)
    {
        const std::string p = tmpPath("aq_aac_51.aac");
        std::vector<uint8_t> adts;
        const auto fr = makeAdtsFrame(4u /* 44100 Hz */, 6u /* 5.1 */, silent51);
        for (int i = 0; i < 10; ++i) adts.insert(adts.end(), fr.begin(), fr.end());
        { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(adts.data()), static_cast<std::streamsize>(adts.size())); }
        std::string err;
        auto d = openDecoder(p, &err);
        CHECK(d && d->channels() == 6u && d->sampleRate() == 44100u &&
              std::abs(d->downmixGain() - 0.32037724f) < 1e-6f,
              "ADTS 5.1 AAC: valódi 6 csatorna (kapott: %u ch, %u Hz, dmGain=%.6f)",
              d ? d->channels() : 0u, d ? d->sampleRate() : 0u, d ? d->downmixGain() : 0.0f);
        std::error_code ec; fs::remove(p, ec);
    }

    // 2b. 4.0 AAC (L, R, C, Cs): fourChannelIsLrcCs() == true, a FilePlayer-ben szimmetrikus C/Cs keverés túlvezérlés nélkül
    {
        std::vector<uint8_t> silent40;
        {
            uint32_t acc = 0; int bits = 0;
            auto put = [&](uint32_t v, int n) {
                for (int i = n - 1; i >= 0; --i) {
                    acc = (acc << 1) | ((v >> i) & 1u);
                    if (++bits == 8) { silent40.push_back(static_cast<uint8_t>(acc & 0xFFu)); bits = 0; }
                }
            };
            auto putIcs0 = [&]() { put(0, 8); put(0, 1); put(0, 2); put(0, 1); put(0, 6); put(0, 1); put(0, 1); put(0, 1); put(0, 1); };
            put(0, 3); put(0, 4); putIcs0();                 // ID_SCE (C)
            put(1, 3); put(0, 4); put(0, 1); putIcs0(); putIcs0(); // ID_CPE (L, R)
            put(0, 3); put(1, 4); putIcs0();                 // ID_SCE (Cs)
            put(7, 3);
            if (bits > 0) silent40.push_back(static_cast<uint8_t>((acc << (8 - bits)) & 0xFFu));
        }
        const std::string p = tmpPath("aq_aac_40.aac");
        std::vector<uint8_t> adts;
        const auto fr = makeAdtsFrame(4u, 4u /* 4.0: C, L, R, Cs */, silent40);
        for (int i = 0; i < 10; ++i) adts.insert(adts.end(), fr.begin(), fr.end());
        { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(adts.data()), static_cast<std::streamsize>(adts.size())); }
        std::string err;
        auto d = openDecoder(p, &err);
        CHECK(d && d->channels() == 4u && d->fourChannelIsLrcCs() && d->downmixGain() == 1.0f,
              "ADTS 4.0 AAC (L,R,C,Cs): 4 ch, fourChannelIsLrcCs=%d", d ? (d->fourChannelIsLrcCs() ? 1 : 0) : 0);
        std::error_code ec; fs::remove(p, ec);
    }

    // 3. Implicit SBR HE-AAC ADTS (22050 Hz core + ID_FIL EXT_SBR_DATA -> 44100 Hz, magas hangok megmaradnak!)
    {
        std::vector<uint8_t> sbrPayload;
        {
            uint32_t acc = 0; int bits = 0;
            auto put = [&](uint32_t v, int n) {
                for (int i = n - 1; i >= 0; --i) {
                    acc = (acc << 1) | ((v >> i) & 1u);
                    if (++bits == 8) { sbrPayload.push_back(static_cast<uint8_t>(acc & 0xFFu)); bits = 0; }
                }
            };
            put(0, 3); put(0, 4); put(0, 8); put(0, 1); put(0, 2); put(0, 1); put(0, 6); put(0, 1); put(0, 1); put(0, 1); put(0, 1);
            put(6, 3); put(6, 4); // ID_FIL, count=6
            put(0xDu, 4);         // EXT_SBR_DATA
            put(1u, 1);           // bs_header_flag = 1
            put(1u, 1); put(5u, 4); put(0u, 4); put(0u, 3); put(0u, 2); put(0u, 1); put(0u, 1);
            put(0u, 1);           // reserved
            put(0u, 2); put(0u, 2); put(0u, 1); // FIXFIX, 1 env, freq_res=0
            put(0u, 2); put(0u, 2); put(0u, 7); put(0u, 5); put(0u, 5);
            put(7, 3);            // ID_END
            if (bits > 0) sbrPayload.push_back(static_cast<uint8_t>((acc << (8 - bits)) & 0xFFu));
        }
        const std::string p = tmpPath("aq_aac_implicit_sbr.aac");
        std::vector<uint8_t> adts;
        const auto fr = makeAdtsFrame(7u /* 22050 Hz core */, 1u, sbrPayload);
        for (int i = 0; i < 10; ++i) adts.insert(adts.end(), fr.begin(), fr.end());
        { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(adts.data()), static_cast<std::streamsize>(adts.size())); }
        std::string err;
        auto d = openDecoder(p, &err);
        CHECK(d && d->sampleRate() == 44100u,
              "ADTS implicit SBR HE-AAC (22050 Hz core): SBR felismerve, 44100 Hz kimenet (kapott: %u Hz)",
              d ? d->sampleRate() : 0u);
        std::error_code ec; fs::remove(p, ec);
    }

    auto box = [](const char* fourcc, const std::vector<uint8_t>& body) {
        std::vector<uint8_t> b;
        be32(b, static_cast<uint32_t>(8 + body.size()));
        b.insert(b.end(), fourcc, fourcc + 4);
        b.insert(b.end(), body.begin(), body.end());
        return b;
    };
    auto concat = [](std::initializer_list<std::vector<uint8_t>> parts) {
        std::vector<uint8_t> r;
        for (const auto& x : parts) r.insert(r.end(), x.begin(), x.end());
        return r;
    };
    const std::vector<uint8_t> esdsBody = {
        0,0,0,0, 0x03, 22, 0,1, 0, 0x04, 17, 0x40, 0x15, 0,0,0, 0,0,0,0, 0,0,0,0, 0x05, 2, 0x12, 0x08
    };
    std::vector<uint8_t> mp4aBody(28, 0);
    mp4aBody[17] = 1;
    mp4aBody[24] = 0xAC; mp4aBody[25] = 0x44;
    {
        auto esds = box("esds", esdsBody);
        mp4aBody.insert(mp4aBody.end(), esds.begin(), esds.end());
    }
    auto stsdBox = box("stsd", concat({ {0,0,0,0, 0,0,0,1}, box("mp4a", mp4aBody) }));
    std::vector<uint8_t> mvhdBody(96, 0);
    mvhdBody[12] = 0; mvhdBody[13] = 0; mvhdBody[14] = 0xAC; mvhdBody[15] = 0x44;
    std::vector<uint8_t> tkhdBody(84, 0);
    tkhdBody[15] = 1;
    std::vector<uint8_t> mdhdBody(24, 0);
    mdhdBody[12] = 0; mdhdBody[13] = 0; mdhdBody[14] = 0xAC; mdhdBody[15] = 0x44;

    // 4. MP4 elst (üres kezdő edit + elst elsőbbsége iTunSMPB-vel szemben) + 0-bájtos sérült csomag
    {
        const int nPkts = 12;
        std::vector<uint8_t> mdatData;
        std::vector<uint8_t> stszBody = { 0,0,0,0, 0,0,0,0 };
        be32(stszBody, nPkts);
        for (int i = 0; i < nPkts; ++i) {
            if (i == 5) {
                be32(stszBody, 0);
            } else {
                be32(stszBody, static_cast<uint32_t>(kSilentMono.size()));
                mdatData.insert(mdatData.end(), kSilentMono.begin(), kSilentMono.end());
            }
        }
        std::vector<uint8_t> sttsBody = { 0,0,0,0, 0,0,0,1 };
        be32(sttsBody, nPkts); be32(sttsBody, 1024);
        std::vector<uint8_t> stscBody = { 0,0,0,0, 0,0,0,1, 0,0,0,1 };
        be32(stscBody, nPkts); be32(stscBody, 1);

        std::vector<uint8_t> elstBody = { 0,0,0,0, 0,0,0,2 };
        be32(elstBody, 1000); be32(elstBody, 0xFFFFFFFFu); be32(elstBody, 0x00010000u);
        be32(elstBody, 5000); be32(elstBody, 2048);        be32(elstBody, 0x00010000u);

        const std::string smpb = " 00000000 00000800 00000000 0000000000000BB8 00000000 00000000 00000000 00000000";
        std::vector<uint8_t> nameBox = box("name", concat({ {0,0,0,0}, std::vector<uint8_t>{'i','T','u','n','S','M','P','B'} }));
        std::vector<uint8_t> dataBox = box("data", concat({ {0,0,0,1, 0,0,0,0}, std::vector<uint8_t>(smpb.begin(), smpb.end()) }));
        auto ilstBox = box("ilst", box("----", concat({ nameBox, dataBox })));
        auto udtaBox = box("udta", box("meta", concat({ {0,0,0,0}, ilstBox })));

        auto buildMp4 = [&](uint32_t dataOff) {
            std::vector<uint8_t> stcoBody = { 0,0,0,0, 0,0,0,1 };
            be32(stcoBody, dataOff);
            auto stbl = box("stbl", concat({ stsdBox, box("stts", sttsBody), box("stsc", stscBody), box("stsz", stszBody), box("stco", stcoBody) }));
            auto mdia = box("mdia", concat({ box("mdhd", mdhdBody), box("minf", stbl) }));
            auto trak = box("trak", concat({ box("tkhd", tkhdBody), box("edts", box("elst", elstBody)), mdia }));
            auto moov = box("moov", concat({ box("mvhd", mvhdBody), trak, udtaBox }));
            return concat({ box("ftyp", { 'M','4','A',' ', 0,0,0,0 }), moov, box("mdat", mdatData) });
        };
        auto pass1 = buildMp4(0);
        const uint32_t realOff = static_cast<uint32_t>(pass1.size() - mdatData.size());
        auto mp4 = buildMp4(realOff);

        const std::string p = tmpPath("aq_aac_elst_dmg.m4a");
        { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(mp4.data()), static_cast<std::streamsize>(mp4.size())); }
        std::string err;
        auto d = openDecoder(p, &err);
        const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        bool leadZero = pcm.size() >= 1000 && std::all_of(pcm.begin(), pcm.begin() + 1000, [](float v) { return v == 0.0f; });
        CHECK(d && d->totalFrames() == 6000u && pcm.size() == 6000u && leadZero,
              "MP4 elst (elsőbbség iTunSMPB előtt) + üres edit + 0-bájtos sérült csomag: %zu == 6000 keret, csend=%d",
              pcm.size(), leadZero ? 1 : 0);
        std::error_code ec; fs::remove(p, ec);
    }

    // 5. Töredezett MP4 (moof / traf / tfhd / trun)
    {
        const int nPkts = 8;
        std::vector<uint8_t> mdatData;
        for (int i = 0; i < nPkts; ++i) mdatData.insert(mdatData.end(), kSilentMono.begin(), kSilentMono.end());
        auto emptyStbl = box("stbl", concat({
            stsdBox,
            box("stts", {0,0,0,0, 0,0,0,0}),
            box("stsc", {0,0,0,0, 0,0,0,0}),
            box("stsz", {0,0,0,0, 0,0,0,0, 0,0,0,0}),
            box("stco", {0,0,0,0, 0,0,0,0})
        }));
        std::vector<uint8_t> trexBody(24, 0);
        trexBody[7] = 1;
        trexBody[14] = 0x04; trexBody[15] = 0x00;
        trexBody[19] = static_cast<uint8_t>(kSilentMono.size());
        auto moov = box("moov", concat({
            box("mvhd", mvhdBody),
            box("trak", concat({ box("tkhd", tkhdBody), box("mdia", concat({ box("mdhd", mdhdBody), box("minf", emptyStbl) })) })),
            box("mvex", box("trex", trexBody))
        }));
        auto buildMoof = [&](int32_t dataOff) {
            std::vector<uint8_t> tfhdBody = { 0, 0x02, 0x00, 0x00, 0,0,0,1 };
            std::vector<uint8_t> trunBody = { 0, 0x00, 0x00, 0x01 };
            be32(trunBody, nPkts);
            be32(trunBody, static_cast<uint32_t>(dataOff));
            return box("moof", box("traf", concat({ box("tfhd", tfhdBody), box("trun", trunBody) })));
        };
        auto moof0 = buildMoof(0);
        auto moofReal = buildMoof(static_cast<int32_t>(moof0.size() + 8));
        auto fmp4 = concat({ box("ftyp", { 'i','s','o','m', 0,0,0,0 }), moov, moofReal, box("mdat", mdatData) });

        const std::string p = tmpPath("aq_aac_frag.m4a");
        { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(fmp4.data()), static_cast<std::streamsize>(fmp4.size())); }
        std::string err;
        auto d = openDecoder(p, &err);
        const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(d && d->sampleRate() == 44100u && pcm.size() == (nPkts - 1) * 1024u,
              "Töredezett MP4 (moof/traf/trun): megnyitva, %zu keret dekódolva", pcm.size());
        std::error_code ec; fs::remove(p, ec);
    }

    // 6. Több médiabejegyzéses elst (nem vágja le a végét), durva mvhd időalap (1000 vs 44100),
    //    valamint sérült óriási stts és óriási segment_duration (memóriavédelem)
    {
        auto buildCustomMp4 = [&](uint32_t mvhdTs, const std::vector<std::pair<uint32_t, uint32_t>>& elstEntries,
                                  const std::string& smpbStr, uint32_t sttsDelta, bool zeroPkt5) {
            const int nPkts = 12;
            std::vector<uint8_t> mdatData;
            std::vector<uint8_t> stszBody = { 0,0,0,0, 0,0,0,0 };
            be32(stszBody, nPkts);
            for (int i = 0; i < nPkts; ++i) {
                if (zeroPkt5 && i == 5) {
                    be32(stszBody, 0);
                } else {
                    be32(stszBody, static_cast<uint32_t>(kSilentMono.size()));
                    mdatData.insert(mdatData.end(), kSilentMono.begin(), kSilentMono.end());
                }
            }
            std::vector<uint8_t> sttsBody = { 0,0,0,0, 0,0,0,1 };
            be32(sttsBody, nPkts); be32(sttsBody, sttsDelta);
            std::vector<uint8_t> stscBody = { 0,0,0,0, 0,0,0,1, 0,0,0,1 };
            be32(stscBody, nPkts); be32(stscBody, 1);

            std::vector<uint8_t> elstBody = { 0,0,0,0 };
            be32(elstBody, static_cast<uint32_t>(elstEntries.size()));
            for (const auto& [dur, mt] : elstEntries) {
                be32(elstBody, dur); be32(elstBody, mt); be32(elstBody, 0x00010000u);
            }
            std::vector<uint8_t> mv(96, 0);
            mv[12] = static_cast<uint8_t>((mvhdTs >> 24) & 0xFFu);
            mv[13] = static_cast<uint8_t>((mvhdTs >> 16) & 0xFFu);
            mv[14] = static_cast<uint8_t>((mvhdTs >> 8) & 0xFFu);
            mv[15] = static_cast<uint8_t>(mvhdTs & 0xFFu);

            std::vector<uint8_t> udtaBox;
            if (!smpbStr.empty()) {
                auto nameBox = box("name", concat({ {0,0,0,0}, std::vector<uint8_t>{'i','T','u','n','S','M','P','B'} }));
                auto dataBox = box("data", concat({ {0,0,0,1, 0,0,0,0}, std::vector<uint8_t>(smpbStr.begin(), smpbStr.end()) }));
                udtaBox = box("udta", box("meta", concat({ {0,0,0,0}, box("ilst", box("----", concat({ nameBox, dataBox }))) })));
            }
            auto make = [&](uint32_t dataOff) {
                std::vector<uint8_t> stcoBody = { 0,0,0,0, 0,0,0,1 };
                be32(stcoBody, dataOff);
                auto stbl = box("stbl", concat({ stsdBox, box("stts", sttsBody), box("stsc", stscBody), box("stsz", stszBody), box("stco", stcoBody) }));
                auto mdia = box("mdia", concat({ box("mdhd", mdhdBody), box("minf", stbl) }));
                auto trak = box("trak", concat({ box("tkhd", tkhdBody), box("edts", box("elst", elstBody)), mdia }));
                auto moov = box("moov", concat({ box("mvhd", mv), trak, udtaBox }));
                return concat({ box("ftyp", { 'M','4','A',' ', 0,0,0,0 }), moov, box("mdat", mdatData) });
            };
            auto p1 = make(0);
            return make(static_cast<uint32_t>(p1.size() - mdatData.size()));
        };

        // 6a. Két médiabejegyzéses elst -> az elst nem vágja le a végét (teljes sáv = 11 * 1024 = 11264 keret)
        {
            const std::string p = tmpPath("aq_aac_elst_2media.m4a");
            auto mp4 = buildCustomMp4(44100, { { 2000, 1024 }, { 3000, 3024 } }, "", 1024, false);
            { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(mp4.data()), static_cast<std::streamsize>(mp4.size())); }
            auto d = openDecoder(p);
            const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
            CHECK(d && d->totalFrames() == 11264u && pcm.size() == 11264u,
                  "MP4 két médiabejegyzéses elst: teljes sáv szól (%zu == 11264 keret)", pcm.size());
            std::error_code ec; fs::remove(p, ec);
        }

        // 6b. Durva mvhd időalap (1000 Hz: dur=136 -> ~5998 minta) vs pontos 44100 Hz (dur=6000) + iTunSMPB(6000):
        //     mindkettő pontosan 6000 keretet ad!
        {
            const std::string smpb6000 = " 00000000 00000800 00000000 0000000000001770 00000000 00000000 00000000 00000000";
            const std::string p1000 = tmpPath("aq_aac_elst_ts1000.m4a");
            const std::string p44100 = tmpPath("aq_aac_elst_ts44100.m4a");
            auto m1 = buildCustomMp4(1000,  { { 136,  2048 } }, smpb6000, 1024, false);
            auto m2 = buildCustomMp4(44100, { { 6000, 2048 } }, smpb6000, 1024, false);
            { std::ofstream f(p1000, std::ios::binary); f.write(reinterpret_cast<const char*>(m1.data()), static_cast<std::streamsize>(m1.size())); }
            { std::ofstream f(p44100, std::ios::binary); f.write(reinterpret_cast<const char*>(m2.data()), static_cast<std::streamsize>(m2.size())); }
            auto d1 = openDecoder(p1000);
            auto d2 = openDecoder(p44100);
            CHECK(d1 && d2 && d1->totalFrames() == 6000u && d2->totalFrames() == 6000u,
                  "MP4 durva mvhd=1000 (%llu) == pontos mvhd=44100 (%llu) == 6000 keret",
                  d1 ? static_cast<unsigned long long>(d1->totalFrames()) : 0ULL,
                  d2 ? static_cast<unsigned long long>(d2->totalFrames()) : 0ULL);
            std::error_code ec; fs::remove(p1000, ec); fs::remove(p44100, ec);
        }

        // 6c. Óriási stts-különbség (0x7FFFFFFF) sérült 0-bájtos csomaggal + óriási segment_duration (0xFFFFFFFF):
        //     nem foglal korlátlan memóriát, biztonságosan dekódol.
        {
            const std::string p = tmpPath("aq_aac_huge_stts_elst.m4a");
            auto mp4 = buildCustomMp4(1000, { { 0xFFFFFFFFu, 0xFFFFFFFFu }, { 0xFFFFFFFFu, 0 } }, "", 0x7FFFFFFFu, true);
            { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char*>(mp4.data()), static_cast<std::streamsize>(mp4.size())); }
            auto d = openDecoder(p);
            std::vector<float> buf(4096);
            size_t got = 0;
            if (d) {
                for (int k = 0; k < 20; ++k) {
                    const size_t n = d->read(buf.data(), 4096);
                    if (n == 0) break;
                    got += n;
                }
            }
            CHECK(d != nullptr && got > 0 && got <= 20 * 4096,
                  "MP4 óriási stts + óriási elst + sérült csomag: nincs OOM, biztonságos olvasás (%zu keret)", got);
            std::error_code ec; fs::remove(p, ec);
        }
    }
}

// =========================================================================
// Felmintavételezés (libsoxr) tesztek: K1, K6, K7, K8, K16
// =========================================================================

template <class P = FilePlayer>
concept HasUpsamplePlayer = requires(P& p) {
    p.setUpsample(true);
};

static uint64_t fnv1a64(const float* data, size_t count) {
    uint64_t h = 14695981039346656037ull;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(data);
    const size_t bytes = count * sizeof(float);
    for (size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void writeWavPcm16(const std::string& path, uint32_t rate, uint16_t ch, const std::vector<int16_t>& x) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 2);
    f.write("RIFF", 4); u32(36 + data); f.write("WAVEfmt ", 8); u32(16);
    u16(1); u16(ch); u32(rate); u32(rate * ch * 2);
    u16(static_cast<uint16_t>(ch * 2)); u16(16);
    f.write("data", 4); u32(data);
    f.write(reinterpret_cast<const char*>(x.data()), data);
}

static void writeWavPcm24(const std::string& path, uint32_t rate, uint16_t ch, const std::vector<int32_t>& x) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 3);
    f.write("RIFF", 4); u32(36 + data); f.write("WAVEfmt ", 8); u32(16);
    u16(1); u16(ch); u32(rate); u32(rate * ch * 3);
    u16(static_cast<uint16_t>(ch * 3)); u16(24);
    f.write("data", 4); u32(data);
    for (int32_t s : x) {
        uint32_t u = static_cast<uint32_t>(s);
        uint8_t b[3] = { static_cast<uint8_t>(u & 0xFF),
                         static_cast<uint8_t>((u >> 8) & 0xFF),
                         static_cast<uint8_t>((u >> 16) & 0xFF) };
        f.write(reinterpret_cast<const char*>(b), 3);
    }
}

static void testUpsamplePlayerK1K6K7K8K16() {
    std::printf("\n========================================================\n");
    std::printf(" Felmintavételezés lejátszó tesztek: K1, K6, K7, K8, K16\n");
    std::printf("========================================================\n");

    // K1: Kikapcsolt felmintavételezésnél a lejátszó kimenete bitre azonos a funkció előtti referenciával
    std::printf("[K1] Bitre azonos lejátszási kimenet kikapcsolt felmintavételezésnél (WAV 16/24 bit, FLAC)\n");
    const std::map<uint32_t, std::pair<uint64_t, uint64_t>> refHashes = {
        { 44100,  { 0xC8C58243735BA5B5ull, 0x59F5BC6EC5538975ull } },
        { 48000,  { 0xD28851B0CBBC0A45ull, 0x655344004C5B4FE5ull } },
        { 88200,  { 0xE2C952DDBC789FE5ull, 0x16191E34344414A5ull } },
        { 96000,  { 0x8EF2BE5784FE5DC5ull, 0x8B335B2A33F86025ull } },
        { 176400, { 0xF5B0D5D6618E68A5ull, 0xB1EC017DD9479BE5ull } },
        { 192000, { 0x7E8E6348C3F39705ull, 0x7C9D9CF3B7FA6DE5ull } }
    };

    for (const auto& [r, hashes] : refHashes) {
        const size_t frames = r / 10; // 100 ms
        // 16 bit
        std::vector<int16_t> pcm16(frames * 2);
        for (size_t i = 0; i < frames; ++i) {
            float l = std::sin(2.0 * kPi * 440.0 * i / r) * 0.7071f;
            float right = std::sin(2.0 * kPi * 1000.0 * i / r) * 0.7071f;
            pcm16[2 * i] = static_cast<int16_t>(std::clamp(std::round(l * 32767.0f), -32768.0f, 32767.0f));
            pcm16[2 * i + 1] = static_cast<int16_t>(std::clamp(std::round(right * 32767.0f), -32768.0f, 32767.0f));
        }
        const std::string path16 = tmpPath(("aq_k1_" + std::to_string(r) + "_16.wav").c_str());
        writeWavPcm16(path16, r, 2, pcm16);

        auto* out16 = new FakeOutput;
        FilePlayer p16{ std::unique_ptr<PlayerOutput>(out16) };
        std::string err;
        p16.open(path16, &err);
        const std::vector<float> pulled16 = pullFrames(p16, *out16, frames);
        p16.stop();
        const uint64_t h16 = fnv1a64(pulled16.data(), pulled16.size());
        std::error_code ec;
        fs::remove(path16, ec);
        CHECK(h16 == hashes.first, "K1 WAV 16 bit %u Hz: bitpontos referencia egyezik (0x%016llX)", r, (unsigned long long)h16);

        // 24 bit
        std::vector<int32_t> pcm24(frames * 2);
        for (size_t i = 0; i < frames; ++i) {
            float l = std::sin(2.0 * kPi * 440.0 * i / r) * 0.7071f;
            float right = std::sin(2.0 * kPi * 1000.0 * i / r) * 0.7071f;
            pcm24[2 * i] = static_cast<int32_t>(std::clamp(std::round(l * 8388607.0f), -8388608.0f, 8388607.0f));
            pcm24[2 * i + 1] = static_cast<int32_t>(std::clamp(std::round(right * 8388607.0f), -8388608.0f, 8388607.0f));
        }
        const std::string path24 = tmpPath(("aq_k1_" + std::to_string(r) + "_24.wav").c_str());
        writeWavPcm24(path24, r, 2, pcm24);

        auto* out24 = new FakeOutput;
        FilePlayer p24{ std::unique_ptr<PlayerOutput>(out24) };
        p24.open(path24, &err);
        const std::vector<float> pulled24 = pullFrames(p24, *out24, frames);
        p24.stop();
        const uint64_t h24 = fnv1a64(pulled24.data(), pulled24.size());
        fs::remove(path24, ec);
        CHECK(h24 == hashes.second, "K1 WAV 24 bit %u Hz: bitpontos referencia egyezik (0x%016llX)", r, (unsigned long long)h24);
    }

    // FLAC 44.1 kHz 16 bit
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        std::string err;
        p.open(kData + "/player_stereo44.flac", &err);
        const std::vector<float> pulled = pullFrames(p, *out, 44100);
        p.stop();
        const uint64_t h = fnv1a64(pulled.data(), pulled.size());
        CHECK(h == 0x6661B47F2AA13415ull, "K1 FLAC 16 bit 44,1 kHz: bitpontos referencia egyezik (0x%016llX)", (unsigned long long)h);
    }

    // FLAC 48 kHz 24 bit
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        std::string err;
        p.open(kData + "/player_mono48.flac", &err);
        const std::vector<float> pulled = pullFrames(p, *out, 24000);
        p.stop();
        const uint64_t h = fnv1a64(pulled.data(), pulled.size());
        CHECK(h == 0x9EB8E6E762841965ull, "K1 FLAC 24 bit 48 kHz: bitpontos referencia egyezik (0x%016llX)", (unsigned long long)h);
    }

    if constexpr (HasUpsamplePlayer<FilePlayer>) {
        std::printf("[K6/K7/K8/K16] Upsample player tesztek futtatása...\n");

        // K6: Késleltetés és pozíció (±1 ms pontosság)
        {
            const uint32_t sr = 44100;
            const size_t n = 2 * sr;
            std::vector<float> src(n * 2);
            for (size_t i = 0; i < n; ++i) {
                src[2 * i] = static_cast<float>(0.5 * std::sin(2 * kPi * 440 * i / sr));
                src[2 * i + 1] = static_cast<float>(0.25 * std::sin(2 * kPi * 1000 * i / sr));
            }
            const std::string path = tmpPath("aq_k6_pos.wav");
            writeWavFloat(path, sr, 2, src);

            auto* out = new FakeOutput;
            FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
            audioopt::AudioOptions opts;
            opts.upsampleRule = audioopt::UpsampleRule::Double;
            p.setUpsampleOptions(opts);
            p.setUpsample(true);
            std::string err;
            CHECK(p.open(path, &err) && out->rate == 88200 && out->active, "K6: megnyitás 44.1k -> 88.2k sikeres");

            // 0.5 s lejátszása (44100 kimeneti keret 88.2 kHz-en)
            std::vector<float> pulled = pullFrames(p, *out, sr);
            CHECK(pulled.size() == sr * 2, "K6: 0.5 s kimenet lehúzva (%zu minta)", pulled.size());
            CHECK(std::abs(p.position() - 0.5) <= 0.001, "K6: pozíció 0.5 s-nél %.4f s (hiba <= 1 ms)", p.position());

            // Tekerés 1.2 s-ra
            p.seek(1.2);
            CHECK(std::abs(p.position() - 1.2) <= 0.001, "K6: tekerés 1.2 s-ra: pozíció %.4f s (hiba <= 1 ms)", p.position());
            std::vector<float> afterSeek = pullFrames(p, *out, 8820);
            CHECK(std::abs(p.position() - 1.3) <= 0.001, "K6: tekerés utáni lejátszás: pozíció %.4f s (hiba <= 1 ms)", p.position());
            p.stop();
        }

        // K7: Szünetmentes folytonosság (azonos forrásmintavételű két szám vágásánál d2 <= 2x referencia)
        {
            QueueFiles qf;
            const uint32_t sr = 44100;
            const size_t nA = 22050; // 0.5s
            const size_t nB = 22050; // 0.5s
            std::vector<float> xA(nA * 2), xB(nB * 2), full((nA + nB) * 2);
            for (size_t i = 0; i < nA; ++i) {
                float v = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * i / sr));
                xA[2 * i] = xA[2 * i + 1] = v;
                full[2 * i] = full[2 * i + 1] = v;
            }
            for (size_t i = 0; i < nB; ++i) {
                float v = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * (nA + i) / sr));
                xB[2 * i] = xB[2 * i + 1] = v;
                full[2 * (nA + i)] = full[2 * (nA + i) + 1] = v;
            }
            const std::string pathA = tmpPath("aq_k7_a.wav");
            const std::string pathB = tmpPath("aq_k7_b.wav");
            writeWavFloat(pathA, sr, 2, xA);
            writeWavFloat(pathB, sr, 2, xB);
            qf.path["k7a"] = pathA;
            qf.path["k7b"] = pathB;

            // Referencia folyamatos szinusz felmintavételezve
            UpsampleEngine refEngine;
            audioopt::AudioOptions defaultOpts;
            defaultOpts.upsampleRule = audioopt::UpsampleRule::Double;
            refEngine.initWithOptions(sr, sr * 2, 2, defaultOpts);
            std::vector<float> refOut((nA + nB) * 4 + 2048);
            size_t refOutFrames = 0;
            refEngine.process(full.data(), nA + nB, refOut.data(), refOut.size() / 2, refOutFrames);
            size_t flFrames = 0;
            refEngine.flush(refOut.data() + refOutFrames * 2, (refOut.size() - refOutFrames * 2) / 2, flFrames);
            refOutFrames += flFrames;

            float maxD2Ref = 0.0f;
            const size_t refStart = std::min<size_t>(4000, refOutFrames);
            const size_t refEnd = refOutFrames > 4000 ? refOutFrames - 4000 : refOutFrames;
            for (size_t f = refStart; f < refEnd; ++f) {
                float d2 = std::abs(refOut[2 * f] - 2.0f * refOut[2 * (f - 1)] + refOut[2 * (f - 2)]);
                if (d2 > maxD2Ref) maxD2Ref = d2;
            }

            auto* out = new FakeOutput;
            FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
            p.setUpsampleOptions(defaultOpts);
            p.setUpsample(true);
            PlayQueue q(p, qf.resolve());
            const bool started = q.play(qf.items({ "k7a", "k7b" }), 0);
            CHECK(started && out->rate == 88200, "K7: lejátszás elindult 88200 Hz-en");

            // K6 (szűrő-késleltetés a számhatáron): 0.6 s lehúzása (0.5 s A + 0.1 s B) -> B pozíciója 0.100 s ±1 ms
            const size_t part1Frames = nA * 2 + 8820; // 0.5 s + 0.1 s = 0.6 s
            std::vector<float> gotOut = pullFrames(p, *out, part1Frames);
            const double posInB = p.position();
            CHECK(std::abs(posInB - 0.1) <= 0.001,
                  "K6: szünetmentes váltás utáni pozíció a B számban %.4f s (várt 0.1000 s, hiba <= 1 ms)", posInB);
            const size_t totalOutFrames = (nA + nB) * 2;
            std::vector<float> restOut = pullFrames(p, *out, totalOutFrames - part1Frames);
            gotOut.insert(gotOut.end(), restOut.begin(), restOut.end());
            p.stop();

            CHECK(out->opens == 1, "K7: szünetmentes váltás, 1etlen hangfolyam nyílt a két számhoz");

            // A teljes középső szakaszon vizsgáljuk a második differenciát (a szűrő késleltetése előtti és
            // utáni határon is, hogy a szűrőállapot nullázása miatti kattanás biztosan lebukjon - K7 / U11)
            float maxD2Cut = 0.0f;
            const size_t totalFrames = gotOut.size() / 2;
            const size_t checkStart = std::min<size_t>(4000, totalFrames);
            const size_t checkEnd = totalFrames > 4000 ? totalFrames - 4000 : totalFrames;
            for (size_t f = checkStart; f < checkEnd; ++f) {
                float d2 = std::abs(gotOut[2 * f] - 2.0f * gotOut[2 * (f - 1)] + gotOut[2 * (f - 2)]);
                if (d2 > maxD2Cut) maxD2Cut = d2;
            }
            CHECK(maxD2Cut <= 2.0f * maxD2Ref,
                  "K7 szünetmentes folytonosság: vágásnál max d2 = %.6f <= 2x referencia (%.6f)",
                  maxD2Cut, 2.0f * maxD2Ref);
        }

        // K8: Valós idejű foglalásmentesség a render szálon
        {
            auto* out = new FakeOutput;
            FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
            audioopt::AudioOptions defaultOpts;
            defaultOpts.upsampleRule = audioopt::UpsampleRule::Double;
            p.setUpsampleOptions(defaultOpts);
            p.setUpsample(true);
            std::string err;
            const uint32_t k8Sr = 44100;
            std::vector<float> k8Src(k8Sr * 2);
            for (size_t i = 0; i < k8Sr; ++i) {
                float v = static_cast<float>(0.4 * std::sin(2.0 * kPi * 1000.0 * i / k8Sr));
                k8Src[2 * i] = k8Src[2 * i + 1] = v;
            }
            const std::string k8Path = tmpPath("aq_k8_rt.wav");
            writeWavFloat(k8Path, k8Sr, 2, k8Src);
            const bool opened = p.open(k8Path, &err);
            CHECK(opened && out->rate == 88200 && out->active,
                  "K8: valós idejű foglalásmentesség tesztfájl megnyitva (88200 Hz)");
            const auto warmup = pullFrames(p, *out, 1024);
            CHECK(warmup.size() == 1024 * 2, "K8: bemelegítő render lefutott (%zu minta)", warmup.size());

            g_rtAllocCount.store(0, std::memory_order_seq_cst);
            g_rtTrackAlloc = true;
            int pullOk = 0;
            for (int i = 0; i < 20; ++i) {
                float buf[512 * 2];
                if (out->pull(buf, 512)) ++pullOk;
            }
            g_rtTrackAlloc = false;
            p.stop();
            std::error_code ec;
            fs::remove(k8Path, ec);
            CHECK(pullOk == 20, "K8: mind a 20 render hívás ténylegesen lefutott (%d/20)", pullOk);

            CHECK(g_rtAllocCount.load(std::memory_order_seq_cst) == 0, "K8: valós idejű foglalásmentesség (render hívások alatt 0 újrafoglalás, mért: %llu)",
                  (unsigned long long)g_rtAllocCount.load());
        }

        // K16: DSD/DoP és > 192 kHz kihagyása
        {
            // 1. > 192 kHz forrás (pl. 352.8 kHz)
            const uint32_t highRate = 352800;
            std::vector<float> highPcm(highRate / 10 * 2, 0.1f);
            const std::string highPath = tmpPath("aq_k16_352k.wav");
            writeWavFloat(highPath, highRate, 2, highPcm);

            auto* out1 = new FakeOutput;
            FilePlayer p1{ std::unique_ptr<PlayerOutput>(out1) };
            audioopt::AudioOptions opts;
            opts.upsampleRule = audioopt::UpsampleRule::Double;
            p1.setUpsampleOptions(opts);
            p1.setUpsample(true);
            std::string err;
            CHECK(p1.open(highPath, &err), "K16: 352.8 kHz fájl megnyitva");
            CHECK(out1->rate == highRate, "K16: kimeneti frekvencia maradt 352.8 kHz (nem duplázódott)");
            CHECK(p1.upsampleReason() == "source_rate", "K16: indoklás 'source_rate' (%s)", p1.upsampleReason().c_str());
            p1.stop();

            // Választott lefelé alakító motorral (FFT64): a kimenet legfeljebb 192 kHz-et tud, így az azonos családú
            // 176,4 kHz-re alakul, nem a rendszer keverője
            auto* out1d = new FakeOutput;
            FilePlayer p1d{ std::unique_ptr<PlayerOutput>(out1d) };
            audioopt::AudioOptions downOpts = opts;
            downOpts.downsampleEngine = 1;
            p1d.setUpsampleOptions(downOpts);
            p1d.setUpsample(true);
            CHECK(p1d.open(highPath, &err) && out1d->rate == 176400, "K16: lefelé alakító motorral 352.8 -> 176.4 kHz (%u)", out1d->rate);
            p1d.stop();

            // 2. DoP / DSD esetén
            auto* out2 = new FakeOutput;
            FilePlayer p2{ std::unique_ptr<PlayerOutput>(out2) };
            p2.setUpsampleOptions(opts);
            p2.setUpsample(true);
            CHECK(p2.decideTargetRate(176400, false, true) == 176400, "K16: DoP / DSD esetén decideTargetRate változatlan");
            CHECK(p2.upsampleReason() == "dsd", "K16: DoP / DSD esetén indoklás 'dsd'");
            // K15 egység-ellenőrzés: bypassUpsample=true megkerüli a felmintavételezőt
            CHECK(p2.decideTargetRate(44100, true, false) == 44100 && p2.upsampleReason() == "bypass",
                  "K15: bypassUpsample esetén nincs átalakítás (ok: bypass)");
        }
    } else {
        CHECK(false, "K6/K7/K8/K16: FilePlayer felmintavételezés nincs megvalósítva");
    }
}

// =========================================================================
// Szűrő a DAC rátáján: a DAC csak 44,1 / 48 kHz-et tud, a felmintavételezés be van kapcsolva
// =========================================================================

/** Csak 44,1 és 48 kHz-et tudó „DAC” (pl. 16 bites, 2× rátát nem fogadó eszköz). */
class LowRateOutput : public FakeOutput {
public:
    std::vector<uint32_t> supportedRates() const override { return { 44100, 48000 }; }
};

/** Az összes előállított keret kivétele (a fájl végéig, a szűrő kiürítésével együtt; csend nélkül). */
static std::vector<float> pullAllProduced(FilePlayer& p, FakeOutput& o) {
    std::vector<float> out;
    std::vector<float> blk(512 * 2);
    for (int guard = 0; guard < 100000; ++guard) {
        waitBuffered(p, 512);
        const size_t k = std::min<size_t>(512, p.bufferedFrames());
        if (k == 0) {
            if (p.decodeAtEnd()) break;
            continue;
        }
        if (!o.pull(blk.data(), k)) break;
        out.insert(out.end(), blk.begin(), blk.begin() + k * 2);
    }
    return out;
}

static double toneAmpStereo(const std::vector<float>& x, int ch, size_t start, size_t n, double f, double sr) {
    double s = 0.0, c = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double v = x[2 * (start + i) + ch];
        const double ph = 2.0 * kPi * f * static_cast<double>(start + i) / sr;
        s += v * std::sin(ph);
        c += v * std::cos(ph);
    }
    return 2.0 * std::sqrt(s * s + c * c) / static_cast<double>(n);
}

static void testFilterOnlyPlayer() {
    std::printf("\n========================================================\n");
    std::printf(" Szűrő a DAC rátáján (lejátszó): DAC = {44,1; 48} kHz, ×2 szabály\n");
    std::printf("========================================================\n");
    const uint32_t sr = 44100;
    const size_t n = 2 * sr;
    std::vector<float> src(n * 2);
    for (size_t i = 0; i < n; ++i) {
        src[2 * i] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * i / sr));
        src[2 * i + 1] = static_cast<float>(0.5 * std::sin(2.0 * kPi * 21000.0 * i / sr));
    }
    const std::string path = tmpPath("aq_szuro_dac.wav");
    writeWavFloat(path, sr, 2, src);
    audioopt::AudioOptions opts;
    opts.upsampleRule = audioopt::UpsampleRule::Double;
    opts.upsamplePassbandEnd = 0.90;
    std::string err;

    // 1. Bekapcsolt felmintavételezés: két lépés, a kimenet 44,1 kHz, állapot „filter_only”
    {
        auto* out = new LowRateOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setUpsampleOptions(opts);
        CHECK(p.open(path, &err) && out->rate == sr && out->active, "SZ: megnyitás, a DAC rátája marad 44100 Hz (%u)", out->rate);
        CHECK(p.isUpsampleActive() && p.isUpsampleFilterOnly() && p.upsampleReason() == "filter_only" &&
              p.upsampleSrcRate() == sr && p.upsampleTargetRate() == sr,
              "SZ: állapot: aktív, ok '%s', %u -> %u", p.upsampleReason().c_str(), p.upsampleSrcRate(), p.upsampleTargetRate());
        CHECK(p.upsampleDelayMs() > 0.0, "SZ: a késleltetés (a két lépésé) %.2f ms", p.upsampleDelayMs());
        CHECK(std::abs(p.duration() - 2.0) < 1e-6, "SZ: a szám hossza változatlan (%.4f s)", p.duration());
        const std::vector<float> y = pullAllProduced(p, *out);
        const size_t got = y.size() / 2;
        CHECK(got + 2 >= n && got <= n + 2, "SZ: kimeneti keretszám = bemeneti (%zu ~ %zu)", got, n);
        CHECK(p.upsampleProcessedFrames() == got, "SZ: processedFrames = a DAC-ra adott keretek (%llu)",
              (unsigned long long)p.upsampleProcessedFrames());
        const double g = std::pow(10.0, opts.upsampleHeadroomDb / 20.0);
        const double d1k = 20.0 * std::log10(toneAmpStereo(y, 0, sr / 2, sr, 1000.0, sr) / (0.5 * g));
        const double d21k = 20.0 * std::log10(toneAmpStereo(y, 1, sr / 2, sr, 21000.0, sr) / (0.5 * g));
        CHECK(std::abs(d1k) <= 0.1, "SZ: 1 kHz egységnyi a fejtérrel: eltérés %.4f dB", d1k);
        CHECK(d21k < -3.0, "SZ: 21 kHz a felhasználói szűrő (áteresztő sáv 90 %%) szerint csillapítva: %.2f dB", d21k);
        CHECK(p.upsampleClippedSamples() == 0, "SZ: nincs túlvezérelt minta");
        p.stop();
    }

    // 2. Tekerés: pozíció ±1 ms
    {
        auto* out = new LowRateOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setUpsampleOptions(opts);
        p.open(path, &err);
        pullFrames(p, *out, 4410);
        p.seek(1.0);
        CHECK(std::abs(p.position() - 1.0) <= 0.001, "SZ: tekerés 1,0 s-ra: %.4f s", p.position());
        pullFrames(p, *out, 4410);
        CHECK(std::abs(p.position() - 1.1) <= 0.001, "SZ: tekerés után 0,1 s: %.4f s", p.position());
        p.stop();
    }

    // 3. Szünetmentes váltás azonos mintavételnél: egy hangfolyam, a számhatár a két lépés késleltetésével
    {
        QueueFiles qf;
        const size_t nA = sr / 2;
        std::vector<float> xA(src.begin(), src.begin() + nA * 2), xB(src.begin() + nA * 2, src.begin() + nA * 4);
        const std::string pathA = tmpPath("aq_szuro_a.wav"), pathB = tmpPath("aq_szuro_b.wav");
        writeWavFloat(pathA, sr, 2, xA);
        writeWavFloat(pathB, sr, 2, xB);
        qf.path["sza"] = pathA;
        qf.path["szb"] = pathB;
        auto* out = new LowRateOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setUpsampleOptions(opts);
        PlayQueue q(p, qf.resolve());
        CHECK(q.play(qf.items({ "sza", "szb" }), 0) && out->rate == sr, "SZ: sor lejátszása 44100 Hz-en");
        pullFrames(p, *out, nA + 4410);
        CHECK(std::abs(p.position() - 0.1) <= 0.001, "SZ: a B számban 0,1 s (%.4f s; a számhatár a két lépés késleltetésével)", p.position());
        CHECK(out->opens == 1, "SZ: szünetmentes váltás, egy hangfolyam (%d)", out->opens.load());
        p.stop();
        std::error_code ec;
        fs::remove(pathA, ec);
        fs::remove(pathB, ec);
    }

    // 4. Kikapcsolt felmintavételezés és megkerülés: nincs átalakítás, bitpontos
    auto bitExact = [&](const std::vector<float>& y) {
        if (y.size() != src.size()) return false;
        return std::memcmp(y.data(), src.data(), y.size() * sizeof(float)) == 0;
    };
    {
        auto* out = new LowRateOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        audioopt::AudioOptions off = opts;
        off.upsampleRule = audioopt::UpsampleRule::Off;
        p.setUpsampleOptions(off);
        p.open(path, &err);
        CHECK(!p.isUpsampleActive() && !p.isUpsampleFilterOnly() && p.upsampleReason() == "off", "SZ: kikapcsolva nincs átalakítás (ok '%s')", p.upsampleReason().c_str());
        CHECK(bitExact(pullAllProduced(p, *out)), "SZ: kikapcsolva a kimenet bitre azonos a forrással");
        p.stop();
    }
    {
        auto* out = new LowRateOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setUpsampleOptions(opts);
        p.open(path, &err, 0, /*bypassUpsample=*/true);
        CHECK(!p.isUpsampleActive() && p.upsampleReason() == "bypass", "SZ: megkerülésnél nincs átalakítás (ok '%s')", p.upsampleReason().c_str());
        CHECK(bitExact(pullAllProduced(p, *out)), "SZ: megkerülésnél a kimenet bitre azonos a forrással");
        p.stop();
    }

    // 5. Döntés: DSD, a forrást sem tudó DAC, a terhelés-tanácsadó korlátja, rendes ×2 – nincs „szűrő a DAC rátáján”
    {
        auto* out = new LowRateOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setUpsampleOptions(opts);
        bool fo = true;
        CHECK(p.decideTargetRate(44100, false, true, &fo) == 44100 && !fo && p.upsampleReason() == "dsd", "SZ: DSD: nincs");
        fo = true;
        CHECK(p.decideTargetRate(96000, false, false, &fo) == 96000 && !fo, "SZ: a DAC a forrást sem tudja (96 kHz): nincs (a keverő alakít)");
        fo = false;
        CHECK(p.decideTargetRate(48000, false, false, &fo) == 48000 && fo, "SZ: 48 kHz-es forrás: van");
        audioopt::AudioOptions capped = opts;
        capped.upsampleMaxRate = 48000;
        p.setUpsampleOptions(capped);
        fo = true;
        CHECK(p.decideTargetRate(44100, false, false, &fo) == 44100 && !fo, "SZ: a felső korlát (48 kHz) a köztes 88,2 kHz-et nem engedi: nincs");

        auto* out2 = new FakeOutput;   // 192 kHz-ig tudó DAC: rendes ×2, nem két lépés
        FilePlayer p2{ std::unique_ptr<PlayerOutput>(out2) };
        p2.setUpsampleOptions(opts);
        fo = true;
        CHECK(p2.decideTargetRate(44100, false, false, &fo) == 88200 && !fo, "SZ: ha a DAC tudja a 88,2 kHz-et, rendes ×2");
    }
    std::error_code ec;
    fs::remove(path, ec);
}

static std::vector<uint8_t> mp4Box(const char type[4], const std::vector<uint8_t>& body) {
    std::vector<uint8_t> b;
    be32(b, static_cast<uint32_t>(8 + body.size()));
    b.insert(b.end(), type, type + 4);
    b.insert(b.end(), body.begin(), body.end());
    return b;
}

static std::vector<uint8_t> mp4IlstText(const char tag[4], const std::string& text) {
    std::vector<uint8_t> dataBody;
    be32(dataBody, 1);   // UTF-8 szöveg
    be32(dataBody, 0);
    dataBody.insert(dataBody.end(), text.begin(), text.end());
    return mp4Box(tag, mp4Box("data", dataBody));
}

/** Valódi MP4 (.m4a) fájl összeállítása ADTS AAC keretekből (opcionálisan QuickTime v1+wave és 2. fejezet-trak). */
static bool writeAacM4aFromAdts(const std::string& adtsPath, const std::string& outM4aPath, bool qtWaveV1) {
    std::ifstream in(adtsPath, std::ios::binary);
    if (!in) return false;
    std::vector<uint8_t> adts((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::vector<uint8_t>> rawPackets;
    size_t pos = 0;
    while (pos + 7 <= adts.size()) {
        if (adts[pos] != 0xFF || (adts[pos + 1] & 0xF6u) != 0xF0u) break;
        const size_t hdrLen = (adts[pos + 1] & 0x01u) ? 7u : 9u;
        const size_t flen = ((adts[pos + 3] & 0x03u) << 11) | (adts[pos + 4] << 3) | ((adts[pos + 5] & 0xE0u) >> 5);
        if (flen <= hdrLen || pos + flen > adts.size()) break;
        rawPackets.emplace_back(adts.begin() + pos + hdrLen, adts.begin() + pos + flen);
        pos += flen;
    }
    if (rawPackets.empty()) return false;

    // ftyp
    std::vector<uint8_t> ftypBody = { 'M', '4', 'A', ' ', 0, 0, 0, 0, 'M', '4', 'A', ' ', 'i', 's', 'o', 'm' };
    auto ftyp = mp4Box("ftyp", ftypBody);

    // mdat adat összeállítása
    std::vector<uint8_t> mdatData;
    for (const auto& pkt : rawPackets) mdatData.insert(mdatData.end(), pkt.begin(), pkt.end());
    const uint32_t mdatOffset = static_cast<uint32_t>(ftyp.size() + 8);
    auto mdat = mp4Box("mdat", mdatData);

    // esds: ES_Descr(0x03) -> DecoderConfig(0x04, objType=0x40) -> DecSpecificInfo(0x05, ASC = 0x12 0x10: AAC-LC 44.1kHz stereo)
    std::vector<uint8_t> esdsBody = {
        0, 0, 0, 0,             // FullBox version/flags
        0x03, 0x19,             // ES_DescrTag, len=25
        0x00, 0x01, 0x00,       // ES_ID=1, flags=0
        0x04, 0x11,             // DecoderConfigDescrTag, len=17
        0x40, 0x15,             // objectTypeIndication=0x40 (MPEG-4 Audio), streamType=audio
        0x00, 0x00, 0x00,       // bufferSizeDB
        0x00, 0x01, 0xF4, 0x00, // maxBitrate
        0x00, 0x01, 0xF4, 0x00, // avgBitrate
        0x05, 0x02, 0x12, 0x10, // DecSpecificInfoTag, len=2, AudioSpecificConfig (AAC-LC 44100 Hz 2ch)
        0x06, 0x01, 0x02        // SLConfigDescrTag
    };
    auto esds = mp4Box("esds", esdsBody);
    auto childBox = qtWaveV1 ? mp4Box("wave", esds) : esds;

    // mp4a sample entry (version 0: 28 bájt fejléc a box 8 bájtja után; version 1: 44 bájt)
    std::vector<uint8_t> mp4aBody(qtWaveV1 ? 44 : 28, 0);
    mp4aBody[7] = 1;                             // data_ref_index = 1
    if (qtWaveV1) mp4aBody[9] = 1;               // version = 1
    mp4aBody[17] = 2;                            // channelcount = 2
    mp4aBody[19] = 16;                           // samplesize = 16
    mp4aBody[24] = static_cast<uint8_t>((44100 >> 8) & 0xFF);
    mp4aBody[25] = static_cast<uint8_t>(44100 & 0xFF);
    mp4aBody.insert(mp4aBody.end(), childBox.begin(), childBox.end());
    auto mp4a = mp4Box("mp4a", mp4aBody);

    std::vector<uint8_t> stsdBody = { 0, 0, 0, 0, 0, 0, 0, 1 };
    stsdBody.insert(stsdBody.end(), mp4a.begin(), mp4a.end());
    auto stsd = mp4Box("stsd", stsdBody);

    std::vector<uint8_t> sttsBody = { 0, 0, 0, 0, 0, 0, 0, 1 };
    be32(sttsBody, static_cast<uint32_t>(rawPackets.size()));
    be32(sttsBody, 1024);
    auto stts = mp4Box("stts", sttsBody);

    std::vector<uint8_t> stscBody = { 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1 };
    be32(stscBody, static_cast<uint32_t>(rawPackets.size()));
    be32(stscBody, 1);
    auto stsc = mp4Box("stsc", stscBody);

    std::vector<uint8_t> stszBody = { 0, 0, 0, 0, 0, 0, 0, 0 };
    be32(stszBody, static_cast<uint32_t>(rawPackets.size()));
    for (const auto& pkt : rawPackets) be32(stszBody, static_cast<uint32_t>(pkt.size()));
    auto stsz = mp4Box("stsz", stszBody);

    std::vector<uint8_t> stcoBody = { 0, 0, 0, 0, 0, 0, 0, 1 };
    be32(stcoBody, mdatOffset);
    auto stco = mp4Box("stco", stcoBody);

    std::vector<uint8_t> stblBody;
    for (const auto& x : { stsd, stts, stsc, stsz, stco }) stblBody.insert(stblBody.end(), x.begin(), x.end());
    auto stbl = mp4Box("stbl", stblBody);
    auto minf = mp4Box("minf", stbl);

    std::vector<uint8_t> mdhdBody(24, 0);
    be32(mdhdBody, 0);   // extra helyet nem használunk, 12..15. bájtra írjuk a timescale-t
    mdhdBody.resize(24);
    mdhdBody[12] = (44100 >> 24) & 0xFF;
    mdhdBody[13] = (44100 >> 16) & 0xFF;
    mdhdBody[14] = (44100 >> 8) & 0xFF;
    mdhdBody[15] = 44100 & 0xFF;
    auto mdhd = mp4Box("mdhd", mdhdBody);

    std::vector<uint8_t> mdiaBody = mdhd;
    mdiaBody.insert(mdiaBody.end(), minf.begin(), minf.end());
    auto audioTrak = mp4Box("trak", mp4Box("mdia", mdiaBody));

    // Második (nem audio) fejezet-trak: ellenőrizzük, hogy nem keveredik bele a hang csomagtáblájába!
    std::vector<uint8_t> fakeStsdBody = { 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 16, 't', 'e', 'x', 't', 0, 0, 0, 0, 0, 0, 0, 1 };
    std::vector<uint8_t> fakeStszBody = { 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 2 };
    std::vector<uint8_t> fakeStcoBody = { 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 16 };
    std::vector<uint8_t> fakeStblBody;
    for (const auto& x : { mp4Box("stsd", fakeStsdBody), mp4Box("stsz", fakeStszBody), mp4Box("stco", fakeStcoBody) })
        fakeStblBody.insert(fakeStblBody.end(), x.begin(), x.end());
    auto chapTrak = mp4Box("trak", mp4Box("mdia", mp4Box("minf", mp4Box("stbl", fakeStblBody))));

    // ilst címkék + PNG borító
    std::vector<uint8_t> ilstBody;
    const char namTag[4] = { '\xa9', 'n', 'a', 'm' };
    const char artTag[4] = { '\xa9', 'A', 'R', 'T' };
    const char albTag[4] = { '\xa9', 'a', 'l', 'b' };
    const char dayTag[4] = { '\xa9', 'd', 'a', 'y' };
    const char genTag[4] = { '\xa9', 'g', 'e', 'n' };
    auto append = [&](const std::vector<uint8_t>& x) { ilstBody.insert(ilstBody.end(), x.begin(), x.end()); };
    append(mp4IlstText(namTag, "Sztereó AAC M4A"));
    append(mp4IlstText(artTag, "Aqulify Teszt"));
    append(mp4IlstText(albTag, "Szinuszok AAC"));
    append(mp4IlstText(dayTag, "2026"));
    append(mp4IlstText(genTag, "Jazz"));
    {
        std::vector<uint8_t> trkData = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 10, 0, 0 };
        append(mp4Box("trkn", mp4Box("data", trkData)));
    }
    {
        std::vector<uint8_t> covrData = { 0, 0, 0, 14, 0, 0, 0, 0, 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 1, 2, 3 };
        append(mp4Box("covr", mp4Box("data", covrData)));
    }
    std::vector<uint8_t> metaBody = { 0, 0, 0, 0 };
    auto ilst = mp4Box("ilst", ilstBody);
    metaBody.insert(metaBody.end(), ilst.begin(), ilst.end());
    auto udta = mp4Box("udta", mp4Box("meta", metaBody));

    std::vector<uint8_t> moovBody;
    for (const auto& x : { chapTrak, audioTrak, udta }) moovBody.insert(moovBody.end(), x.begin(), x.end());
    auto moov = mp4Box("moov", moovBody);

    std::ofstream out(outM4aPath, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(ftyp.data()), static_cast<std::streamsize>(ftyp.size()));
    out.write(reinterpret_cast<const char*>(mdat.data()), static_cast<std::streamsize>(mdat.size()));
    out.write(reinterpret_cast<const char*>(moov.data()), static_cast<std::streamsize>(moov.size()));
    return static_cast<bool>(out);
}

static void testAacLocalDecoders() {
    std::printf("[1b] Helyi AAC (.aac ADTS és .m4a MP4-AAC) dekódolás, tekerés, címkék, több-sávos MP4, indexelés\n");
    const std::string adtsFile = kData + "/player_stereo44.aac";
    const fs::path tmpDir = aq_test::tempRoot("aq_player") / "aq_aac_local_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);
    const auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };

    // 1. Nyers ADTS .aac (bal 440 Hz, jobb 880 Hz, -6 dBFS = 0.5)
    {
        std::string err;
        auto probe = openDecoder(adtsFile, &err, true);
        auto full = openDecoder(adtsFile, &err, false);
        CHECK(probe && full && probe->sampleRate() == 44100 && probe->channels() == 2 &&
              full->sampleRate() == 44100 && full->channels() == 2 && full->bitsPerSample() == 0 &&
              full->totalFrames() >= 40000,
              "ADTS .aac megnyitás és probe: %u Hz, %u ch, %llu keret (%s)",
              full ? full->sampleRate() : 0, full ? full->channels() : 0,
              full ? static_cast<unsigned long long>(full->totalFrames()) : 0ull, err.c_str());
        if (full) {
            const auto pcm = decodeAll(*full);
            const size_t from = 11025, n = 11025;
            const double l440 = 20 * std::log10(toneAmp(pcm, 2, 0, from, n, 440, 44100) / 0.5 + 1e-12);
            const double r880 = 20 * std::log10(toneAmp(pcm, 2, 1, from, n, 880, 44100) / 0.5 + 1e-12);
            const double lLeak = 20 * std::log10(toneAmp(pcm, 2, 0, from, n, 880, 44100) / 0.5 + 1e-12);
            const double rLeak = 20 * std::log10(toneAmp(pcm, 2, 1, from, n, 440, 44100) / 0.5 + 1e-12);
            CHECK(std::abs(l440) < 1.0 && std::abs(r880) < 1.0 && lLeak < -30 && rLeak < -30,
                  "ADTS .aac szinuszjel: bal 440 Hz %+.2f dB, jobb 880 Hz %+.2f dB, áthallás %.0f / %.0f dB",
                  l440, r880, lLeak, rLeak);

            auto seeker = openDecoder(adtsFile, &err, false);
            std::vector<float> part(2048 * 2);
            const uint64_t at = 22050;
            const bool sok = seeker && seeker->seek(at);
            const size_t got = sok ? seeker->read(part.data(), 2048) : 0;
            double maxDiff = 0;
            for (size_t i = 0; i < got * 2 && at * 2 + i < pcm.size(); ++i)
                maxDiff = std::max(maxDiff, static_cast<double>(std::abs(part[i] - pcm[at * 2 + i])));
            CHECK(sok && got == 2048 && maxDiff < 0.05, "ADTS .aac tekerés (%llu): legnagyobb eltérés %.2e",
                  static_cast<unsigned long long>(at), maxDiff);
        }
    }

    // 2. ID3v2 címkés ADTS .aac
    {
        const std::string taggedAac = u8s(tmpDir / "tagged.aac");
        std::vector<uint8_t> tTit = { 3 };
        const std::string tStr = "ADTS Címke";
        tTit.insert(tTit.end(), tStr.begin(), tStr.end());
        auto id3 = id3Tag23({ id3Frame23("TIT2", tTit), id3Frame23("APIC", apic(3, "borito-aac")) });
        std::ifstream src(adtsFile, std::ios::binary);
        std::vector<uint8_t> body((std::istreambuf_iterator<char>(src)), std::istreambuf_iterator<char>());
        std::ofstream dst(taggedAac, std::ios::binary);
        dst.write(reinterpret_cast<const char*>(id3.data()), static_cast<std::streamsize>(id3.size()));
        dst.write(reinterpret_cast<const char*>(body.data()), static_cast<std::streamsize>(body.size()));
        dst.close();
        auto d = openDecoder(taggedAac, nullptr, true);
        CHECK(d && d->tags().title == "ADTS Címke" && d->tags().art == "borito-aac",
              "ADTS .aac ID3v2 címke és borító olvasása");
    }

    // 3. MP4 AAC .m4a (szabványos ISO esds + QuickTime v1 wave/esds, 2. fejezet-trakkal együtt)
    const std::string isoM4a = u8s(tmpDir / "aac_iso.m4a");
    const std::string qtM4a = u8s(tmpDir / "aac_qt.m4a");
    CHECK(writeAacM4aFromAdts(adtsFile, isoM4a, false) && writeAacM4aFromAdts(adtsFile, qtM4a, true),
          "AAC .m4a tesztfájlok előállítása (ISO és QuickTime wave v1)");

    for (const auto& pair : std::vector<std::pair<const char*, std::string>>{ { "ISO", isoM4a }, { "QT-v1-wave", qtM4a } }) {
        std::string err;
        auto probe = openDecoder(pair.second, &err, true);
        auto full = openDecoder(pair.second, &err, false);
        CHECK(probe && full && probe->sampleRate() == 44100 && probe->channels() == 2 &&
              full->sampleRate() == 44100 && full->channels() == 2 && full->bitsPerSample() == 0 &&
              full->totalFrames() >= 40000,
              "MP4 AAC .m4a (%s): %u Hz, %u ch, %llu keret (%s)", pair.first,
              full ? full->sampleRate() : 0, full ? full->channels() : 0,
              full ? static_cast<unsigned long long>(full->totalFrames()) : 0ull, err.c_str());
        if (full) {
            const auto pcm = decodeAll(*full);
            const size_t from = 11025, n = 11025;
            const double l440 = 20 * std::log10(toneAmp(pcm, 2, 0, from, n, 440, 44100) / 0.5 + 1e-12);
            const double r880 = 20 * std::log10(toneAmp(pcm, 2, 1, from, n, 880, 44100) / 0.5 + 1e-12);
            const double lLeak = 20 * std::log10(toneAmp(pcm, 2, 0, from, n, 880, 44100) / 0.5 + 1e-12);
            const double rLeak = 20 * std::log10(toneAmp(pcm, 2, 1, from, n, 440, 44100) / 0.5 + 1e-12);
            CHECK(std::abs(l440) < 1.0 && std::abs(r880) < 1.0 && lLeak < -30 && rLeak < -30,
                  "MP4 AAC .m4a (%s) szinuszjel: bal 440 Hz %+.2f dB, jobb 880 Hz %+.2f dB", pair.first, l440, r880);

            auto seeker = openDecoder(pair.second, &err, false);
            std::vector<float> part(2048 * 2);
            const uint64_t at = 16000;
            const bool sok = seeker && seeker->seek(at);
            const size_t got = sok ? seeker->read(part.data(), 2048) : 0;
            double maxDiff = 0;
            for (size_t i = 0; i < got * 2 && at * 2 + i < pcm.size(); ++i)
                maxDiff = std::max(maxDiff, static_cast<double>(std::abs(part[i] - pcm[at * 2 + i])));
            CHECK(sok && got == 2048 && maxDiff < 0.05, "MP4 AAC .m4a (%s) tekerés (%llu): max eltérés %.2e",
                  pair.first, static_cast<unsigned long long>(at), maxDiff);

            const auto& tg = full->tags();
            CHECK(tg.title == "Sztereó AAC M4A" && tg.artist == "Aqulify Teszt" && tg.album == "Szinuszok AAC" &&
                  tg.year == 2026 && tg.track == 3 && tg.genre == "Jazz" && tg.artMime == "image/png" && !tg.art.empty(),
                  "MP4 AAC .m4a (%s) ilst címkék és PNG borító", pair.first);
        }
    }

    // 4. Zenetár-indexelés vegyesen ALAC .m4a + AAC .m4a + .aac fájlokkal
    fs::copy_file(kData + "/player_stereo44.m4a", tmpDir / "alac.m4a", fs::copy_options::overwrite_existing, ec);
    library::MusicLibrary lib;
    lib.setRoots({ u8s(tmpDir) });
    const bool done = lib.waitIdle(15000);
    auto snap = lib.snapshot();
    CHECK(done && snap->tracks.size() == 4,
          "Zenetár indexeli az ALAC .m4a + ISO AAC .m4a + QT AAC .m4a + ADTS .aac fájlokat (talált: %zu, várt: 4)",
          snap->tracks.size());

    fs::remove_all(tmpDir, ec);
}

static void testLibraryHardening() {
    std::printf("[8c] Zenetár hibatűrés: ~ kibontás, escapelt útvonal, hibaállapotok, szimlinkek, hurokvédelem, jogosultság\n");
    const auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };
    const fs::path base = aq_test::tempRoot("aq_player") / "aq_lib_harden_test";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);

    // 0. Induló mappalista: az üresre törölt (mentett) lista üres marad, alapértelmezett csak mentés nélkül
    {
        CHECK(library::startupRoots("", "/def").size() == 1 && library::startupRoots("", "/def")[0] == "/def",
              "startupRoots: nincs mentett lista -> alapértelmezett zenei mappa");
        CHECK(library::startupRoots("nem json", "/def").size() == 1, "startupRoots: hibás fájl -> alapértelmezett");
        CHECK(library::startupRoots(library::rootsDoc({}), "/def").empty(),
              "startupRoots: üresre törölt, mentett lista -> nincs alapértelmezett mappa");
        CHECK(library::startupRoots(library::rootsDoc({ "/a", "/b" }), "/def") == std::vector<std::string>({ "/a", "/b" }),
              "startupRoots: a mentett lista változatlan");
    }

    // 1.Útvonal-normalizálás: idézőjel, záró perjel, file:/// URI, ~, POSIX escapelt szóköz
    {
        CHECK(library::MusicLibrary::normalizeRootPath("  \"/tmp/a/b/\"  ") == "/tmp/a/b",
              "normalizeRootPath: külső idézőjelek és záró perjel levágása");
        CHECK(library::MusicLibrary::normalizeRootPath("file:///tmp/my%20music/") == "/tmp/my music",
              "normalizeRootPath: file:/// URI százalék-dekódolása");
        const std::string tilde = library::MusicLibrary::normalizeRootPath("~/Zene/");
        CHECK(!tilde.empty() && tilde[0] != '~' && tilde.find("Zene") != std::string::npos,
              "normalizeRootPath: ~ kibontása (%s)", tilde.c_str());
#ifndef _WIN32
        CHECK(library::MusicLibrary::normalizeRootPath("/nonexistent/My\\ Music\\ (2026)/") == "/nonexistent/My Music (2026)",
              "normalizeRootPath: POSIX escapelt szóközök és zárójelek feloldása");
#endif
    }

    // 2. Nem létező gyökérmappa és fájl gyökérként: explicit hibaállapot + útvonal-adatvédelem távoli kliensnél
    {
        const fs::path missing = base / "nem-letezo-mappa";
        const fs::path regularFile = base / "csak_fajl.txt";
        { std::ofstream f(regularFile); f << "x"; }

        library::MusicLibrary lib;
        lib.setRoots({ u8s(missing), u8s(regularFile) });
        const bool ok = lib.waitIdle(5000);
        const std::string localInfo = lib.infoJson(true);
        const std::string remoteInfo = lib.infoJson(false);
        const std::string st = lib.statusJson();
        CHECK(ok && lib.rev() >= 2 &&
              localInfo.find("\"errorCount\":2") != std::string::npos &&
              localInfo.find("\"error\":\"not_found\"") != std::string::npos &&
              localInfo.find("\"error\":\"not_directory\"") != std::string::npos &&
              remoteInfo.find("\"errorCount\":2") != std::string::npos &&
              remoteInfo.find("\"errors\"") == std::string::npos &&
              remoteInfo.find("nem-letezo-mappa") == std::string::npos &&
              st.find("\"errorCount\":2") != std::string::npos &&
              st.find("nem-letezo-mappa") == std::string::npos,
              "not_found és not_directory explicit hibaállapot, távoli/status JSON útvonalszivárgás nélkül");
    }

    // 3. Szimlinkelt almappa, szimlinkelt fájl, törött szimlink, körkörös hurok + cache köztes mappa
    {
        const fs::path root = base / "sym_root";
        const fs::path extDir = base / "ext_music";
        fs::create_directories(root / "SubDir", ec);
        fs::create_directories(root / "Koztes" / "Mely", ec);
        fs::create_directories(extDir, ec);
        fs::copy_file(kData + "/player_stereo44.flac", root / "SubDir" / "inner.flac", fs::copy_options::overwrite_existing, ec);
        fs::copy_file(kData + "/player_mono48.flac", root / "Koztes" / "Mely" / "deep.flac", fs::copy_options::overwrite_existing, ec);
        fs::copy_file(kData + "/player_stereo44.ogg", extDir / "ext_song.ogg", fs::copy_options::overwrite_existing, ec);

        bool symDirOk = false, symFileOk = false, brokenOk = false;
        fs::create_directory_symlink(extDir, root / "LinkSub", ec);
        if (!ec) symDirOk = true;
        ec.clear();
        fs::create_symlink(extDir / "ext_song.ogg", root / "LinkTrack.ogg", ec);
        if (!ec) symFileOk = true;
        ec.clear();
        fs::create_symlink(root / "nem_letezik.flac", root / "Broken.flac", ec);
        if (!ec) brokenOk = true;
        ec.clear();
        fs::create_directory_symlink(root, root / "LoopSelf", ec);
        ec.clear();
        fs::create_directory_symlink(root, root / "SubDir" / "LoopParent", ec);
        ec.clear();

        std::string savedCache;
        library::MusicLibrary lib;
        lib.setCacheStorage([] { return std::string(); }, [&](const std::string& d) { savedCache = d; });
        lib.setRoots({ u8s(root) });
        const bool ok = lib.waitIdle(15000);
        auto snap = lib.snapshot();
        const size_t expected = 2 + (symDirOk ? 1 : 0) + (symFileOk ? 1 : 0);
        CHECK(ok && snap->tracks.size() == expected,
              "szimlinkek + körkörös hurokvédelem: %zu szám (várt %zu, symDir=%d, symFile=%d)",
              snap->tracks.size(), expected, symDirOk ? 1 : 0, symFileOk ? 1 : 0);
        if (brokenOk) {
            CHECK(snap->skipped >= 1, "törött szimlink nem állítja le a bejárást (skipped=%zu)", snap->skipped);
        }
        if (symDirOk) {
            std::string linkSubId, linkSubPath;
            for (const auto& tr : snap->tracks) {
                if (tr.path.find("LinkSub") != std::string::npos) { linkSubId = tr.id; break; }
            }
            CHECK(!linkSubId.empty() && lib.trackPath(linkSubId, linkSubPath) && !linkSubPath.empty(),
                  "szimlinkelt almappa (LinkSub) alatti számra a trackPath true-t ad");
        }
        if (symFileOk) {
            std::string linkFileId, linkFilePath;
            for (const auto& tr : snap->tracks) {
                if (tr.file == "LinkTrack.ogg") { linkFileId = tr.id; break; }
            }
            CHECK(!linkFileId.empty() && lib.trackPath(linkFileId, linkFilePath) && !linkFilePath.empty(),
                  "szimlinkelt fájlra (LinkTrack.ogg) a trackPath true-t ad");
        }

        const uint64_t revBefore = lib.rev();
        lib.rescan();
        lib.waitIdle(15000);
        CHECK(lib.rev() > revBefore, "rescan után a rev számláló növekszik (%llu -> %llu)",
              static_cast<unsigned long long>(revBefore), static_cast<unsigned long long>(lib.rev()));

        // Gyorsítótár-visszatöltésnél a köztes, közvetlen szám nélküli 'Koztes' mappa nem veszhet el
        auto restored = library::parseCache(savedCache, { u8s(root) });
        bool hasKoztes = false;
        if (restored && !restored->roots.empty()) {
            const auto& rf = restored->folders[restored->roots[0]];
            for (size_t ci : rf.folders) {
                if (restored->folders[ci].name == "Koztes" && restored->folders[ci].totalTracks == 1) hasKoztes = true;
            }
        }
        CHECK(restored && hasKoztes, "gyorsítótár-visszatöltés: köztes almappa ('Koztes') megmarad a mappafában");
    }

#ifndef _WIN32
    // 4. POSIX ~ tényleges bejárás és library_browse (ideiglenes HOME-mal, visszaállítva)
    {
        const fs::path fakeHome = base / "fake_home";
        fs::create_directories(fakeHome / "Zene" / "Album1", ec);
        fs::copy_file(kData + "/player_stereo44.flac", fakeHome / "Zene" / "Album1" / "t.flac", fs::copy_options::overwrite_existing, ec);
        const char* origHome = std::getenv("HOME");
        const std::string savedHome = origHome ? origHome : "";
        setenv("HOME", u8s(fakeHome).c_str(), 1);

        library::MusicLibrary lib;
        lib.setRoots({ "~/Zene" });
        const bool ok = lib.waitIdle(10000);
        auto snap = lib.snapshot();

        player::FilePlayer fp{ std::unique_ptr<PlayerOutput>(new FakeOutput) };
        player::PlayQueue pq(fp, [&](const std::string&, std::string&) { return false; });
        player::PlaylistStore pls([](const std::string&) {});
        player::PlayStats pstats;
        BridgeCallbacks cb;
        library::attachLibrary(cb, lib, pq, pls, pstats, [](const std::string&) {});
        json::Value reqTilde, reqTrav;
        json::parse("{\"type\":\"library_browse\",\"path\":\"~/Zene\"}", reqTilde);
        json::parse("{\"type\":\"library_browse\",\"path\":\"~/../etc\"}", reqTrav);
        const std::string resTilde = cb.libraryRequest("library_browse", reqTilde, false);
        const std::string resTrav = cb.libraryRequest("library_browse", reqTrav, false);

        if (origHome) setenv("HOME", savedHome.c_str(), 1);
        else unsetenv("HOME");

        CHECK(ok && snap->tracks.size() == 1 && resTilde.find("\"name\":\"Album1\"") != std::string::npos &&
              resTrav.find("\"error\":\"denied\"") != std::string::npos,
              "~ kibontás élő bejárásban és library_browse-ban (~ /../etc továbbra is denied)");
    }

    // 5. Tiltott / olvashatatlan mappa (chmod 0000; root felhasználónál a kernel megkerüli a jogokat)
    if (geteuid() != 0) {
        const fs::path lockedRoot = base / "locked_root";
        const fs::path mixedRoot = base / "mixed_root";
        const fs::path lockedSub = mixedRoot / "LockedSub";
        const fs::path okSub = mixedRoot / "OkSub";
        fs::create_directories(lockedRoot, ec);
        fs::create_directories(lockedSub, ec);
        fs::create_directories(okSub, ec);
        fs::copy_file(kData + "/player_stereo44.flac", okSub / "ok.flac", fs::copy_options::overwrite_existing, ec);

        chmod(u8s(lockedRoot).c_str(), 0000);
        chmod(u8s(lockedSub).c_str(), 0000);

        library::MusicLibrary libLocked;
        libLocked.setRoots({ u8s(lockedRoot) });
        const bool okL = libLocked.waitIdle(10000);
        const std::string infoL = libLocked.infoJson(true);

        player::FilePlayer fp{ std::unique_ptr<PlayerOutput>(new FakeOutput) };
        player::PlayQueue pq(fp, [&](const std::string&, std::string&) { return false; });
        player::PlaylistStore pls([](const std::string&) {});
        player::PlayStats pstats;
        BridgeCallbacks cb;
        library::attachLibrary(cb, libLocked, pq, pls, pstats, [](const std::string&) {});
        json::Value reqLocked;
        json::parse("{\"type\":\"library_browse\",\"path\":\"" + media::jsonEscape(u8s(lockedRoot)) + "\"}", reqLocked);
        const std::string resLocked = cb.libraryRequest("library_browse", reqLocked, false);

        library::MusicLibrary libMixed;
        libMixed.setRoots({ u8s(mixedRoot) });
        const bool okM = libMixed.waitIdle(10000);
        auto snapM = libMixed.snapshot();

        chmod(u8s(lockedRoot).c_str(), 0755);
        chmod(u8s(lockedSub).c_str(), 0755);

        CHECK(okL && infoL.find("\"error\":\"permission_denied\"") != std::string::npos,
              "olvashatatlan gyökérmappa: nincs kivétel, explicit permission_denied hibaállapot");
        CHECK(resLocked.find("\"type\":\"library_error\"") != std::string::npos &&
              resLocked.find("\"op\":\"library_browse\"") != std::string::npos &&
              resLocked.find("\"error\":\"denied\"") != std::string::npos,
              "library_browse olvashatatlan mappára: op=library_browse, error=denied");
        CHECK(okM && snapM->tracks.size() == 1 && snapM->skipped >= 1,
              "olvashatatlan almappa mellett a többi almappa indexelődik (tracks=%zu, skipped=%zu)",
              snapM->tracks.size(), snapM->skipped);
    }
#endif

    fs::remove_all(base, ec);
}

static void testBeforePlayCallback() {
    std::printf("[20] Külső lejátszók szüneteltetése (setBeforePlayCallback): indítás, sorrend, szünetmentes váltás\n");
    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };

    std::atomic<int> cbCalls{0};
    std::atomic<int> opensAtLastCb{-1};
    p.setBeforePlayCallback([&]() {
        opensAtLastCb.store(out->opens.load());
        cbCalls.fetch_add(1);
    });

    // 1. Hibás / nem létező fájl: NEM hívhatja a visszahívást (ne állítsa le a szóló külső lejátszót hiba esetén)
    std::string err;
    CHECK(!p.open(kData + "/nem_letezo_hangfajl.flac", &err) && cbCalls.load() == 0,
          "nem létező fájl megnyitása nem hívja a beforePlay visszahívást");

    // 2. Érvényes fájl megnyitása: a visszahívás a hangfolyam megnyitása ELŐTT fut le (opens == 0 volt híváskor)
    CHECK(p.open(kData + "/player_stereo44.flac", &err) && cbCalls.load() == 1 && opensAtLastCb.load() == 0 &&
          out->opens.load() == 1,
          "open() sikeres dekódolás után, de még a kimenet megnyitása előtt hívja a beforePlay-t");

    // 3. Már Playing állapotban lévő play() nem hívja újra
    p.play();
    CHECK(cbCalls.load() == 1, "már szóló lejátszónál a play() nem hívja újra a beforePlay-t");

    // 4. Szüneteltetett szám újranyitása (reopenOutput) NEM hívja; szünetből folytatás (play) IGEN
    p.pause();
    p.reopenOutput();
    CHECK(cbCalls.load() == 1 && p.state() == FilePlayer::State::Paused,
          "szüneteltetett szám reopenOutput() hívása nem hívja a beforePlay-t");
    p.play();
    CHECK(cbCalls.load() == 2 && p.state() == FilePlayer::State::Playing,
          "szünetből való play() folytatás meghívja a beforePlay-t");

    // 5. Szünetmentes (gapless) következő szám a dekódoló szálról NEM hívja újra a beforePlay-t
    int nextCalls = 0;
    p.setNextProvider([&](uint64_t, std::string& path, uint64_t& tok) {
        if (++nextCalls == 1) {
            path = kData + "/player_stereo44.flac";
            tok = 2;
            return true;
        }
        return false;
    });
    std::vector<float> tmp(4096 * 2);
    for (int i = 0; i < 60 && p.currentToken() != 2; ++i) {
        out->pull(tmp.data(), 4096);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(p.currentToken() == 2 && cbCalls.load() == 2,
          "szünetmentes számléptetésnél a beforePlay nem fut le feleslegesen");

    p.stop();

    // 6. Élő folyam (openStream) érvényes dekóderrel meghívja, érvénytelennel nem
    CHECK(!p.openStream(nullptr, "ures", &err) && cbCalls.load() == 2,
          "érvénytelen openStream nem hívja a beforePlay-t");
    auto dec = openDecoder(kData + "/player_stereo44.flac", &err);
    CHECK(dec && p.openStream(std::move(dec), "teszt folyam", &err) && cbCalls.load() == 3,
          "érvényes openStream meghívja a beforePlay-t");
    p.stop();
}

static void testReleaseOutput() {
    std::printf("[21] A kimenet elengedése szünetelő / véget ért számnál (releaseOutput) és a folytatás\n");
    // Rámpa: az i. keret értéke i / 2^17 (pontosan ábrázolható), így a folytatás helye a mintából olvasható
    const uint32_t sr = 48000;
    const size_t n = sr;   // 1 s
    std::vector<float> ramp(n * 2);
    for (size_t i = 0; i < n; ++i) ramp[2 * i] = ramp[2 * i + 1] = static_cast<float>(i) / 131072.0f;
    const std::string path = tmpPath("aq_release_ramp.wav");
    writeWavFloat(path, sr, 2, ramp);

    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    CHECK(p.releaseOutput() && !p.outputReleased(), "üres lejátszó: a DAC szabad, nincs mit elengedni");

    std::string err;
    CHECK(p.open(path, &err), "a rámpa megnyílt");
    pullFrames(p, *out, 12000);
    CHECK(!p.releaseOutput() && out->opened && !p.outputReleased(), "szóló számnál nem engedi el a kimenetet");

    p.pause();
    const double posBefore = p.position();
    const int opensBefore = out->opens.load();
    CHECK(p.releaseOutput() && !out->opened && p.outputReleased(), "szünetelő számnál a kimenet bezárul");
    CHECK(p.state() == FilePlayer::State::Paused && p.hasTrack() && !p.isPlaying(), "a szám betöltve marad, szünetel");
    CHECK(std::fabs(p.position() - posBefore) < 1e-3, "a hely megmarad (%.4f s → %.4f s)", posBefore, p.position());
    CHECK(p.releaseOutput() && out->opens.load() == opensBefore, "ismételt hívás: nincs újabb művelet");

    p.play();
    CHECK(p.isPlaying() && out->opened && out->active && !p.outputReleased() && out->opens.load() == opensBefore + 1,
          "a folytatás újranyitja a kimenetet (egyszer)");
    const uint32_t fadeInRel = FilePlayer::resumeFadeInFrames(sr);
    const std::vector<float> resumedRel = pullFrames(p, *out, fadeInRel + 1);
    const float wantFirstRel = (12000.0f / 131072.0f) * (1.0f / static_cast<float>(fadeInRel));
    const float wantAfterRel = static_cast<float>(12000 + fadeInRel) / 131072.0f;
    CHECK(resumedRel.size() == (fadeInRel + 1) * 2 &&
              std::fabs(resumedRel[0] - wantFirstRel) < 1e-7f &&
              std::fabs(resumedRel[fadeInRel * 2] - wantAfterRel) < 1e-7f,
          "ugyanonnan szól tovább 5 ms-os felúsztatással (első minta: %.7f, felúsztatás után: %.7f, várt: %.7f)",
          resumedRel.empty() ? -1.0f : resumedRel[0],
          resumedRel.size() > fadeInRel * 2 ? resumedRel[fadeInRel * 2] : -1.0f, wantAfterRel);
    std::vector<float> blk(2);

    // Kizárólagos mód (a DAC órajelre áll): a folytatás rövid csenddel kezd (kattanásmentes)
    out->settle = true;
    p.pause();
    CHECK(p.releaseOutput(), "kizárólagos módban is elengedi");
    p.play();
    CHECK(p.leadInFrames() == static_cast<uint64_t>(sr) * FilePlayer::kRateSettleMs / 1000,
          "kizárólagos folytatás: %u ms csend az elején (%llu keret)", FilePlayer::kRateSettleMs,
          static_cast<unsigned long long>(p.leadInFrames()));
    out->settle = false;

    // A szám vége után: elengedi, a play() elölről, újranyitott kimeneten indítja
    for (int i = 0; i < 400 && p.state() != FilePlayer::State::Ended; ++i) {
        std::vector<float> tmp(4096 * 2);
        out->pull(tmp.data(), 4096);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(p.state() == FilePlayer::State::Ended && p.releaseOutput() && !out->opened, "véget ért számnál is elengedi");
    p.play();
    waitBuffered(p, 1);
    CHECK(p.isPlaying() && out->opened && out->pull(blk.data(), 1) && blk[0] == 0.0f, "a vége után elölről szól");

    // Elengedett kimenetnél a kimenet-újranyitás (pl. WASAPI ↔ ASIO váltás) nem foglalja le a DAC-ot
    p.pause();
    p.releaseOutput();
    const int opensReleased = out->opens.load();
    p.reopenOutput();
    CHECK(!out->opened && out->opens.load() == opensReleased && p.outputReleased(),
          "elengedett kimenetnél a reopenOutput() nem nyit (a play() nyit majd)");
    p.stop();
    CHECK(!p.outputReleased() && !p.hasTrack(), "leállítás után nincs elengedett állapot");
    std::error_code ec;
    fs::remove(path, ec);
}

static void testReopenForSettings() {
    std::printf("[23] Újranyitás beállításváltás után (reopenForSettings): hely, eleji csend rátaváltásnál, helyi fájl jelzése\n");
    // Rámpa: az i. forráskeret értéke i / 2^18, így a folytatás helye a mintából olvasható (felmintavételezve is egyenes).
    const uint32_t sr = 48000;
    const size_t n = sr * 3; // 3 s
    std::vector<float> ramp(n * 2);
    for (size_t i = 0; i < n; ++i) ramp[2 * i] = ramp[2 * i + 1] = static_cast<float>(i) / 262144.0f;
    const std::string path = tmpPath("aq_reopen_settings_ramp.wav");
    writeWavFloat(path, sr, 2, ramp);
    const auto leadOf = [](uint32_t rate) { return static_cast<uint64_t>(rate) * FilePlayer::kRateSettleMs / 1000; };
    const auto rampAt = [&](double sec) { return static_cast<float>(sec * sr / 262144.0); };

    auto* out = new FakeOutput;
    out->settle = true; // kizárólagos mód: a DAC rátaváltáskor az új órajelre áll
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };

    audioopt::AudioOptions o;
    o.upsampleRule = audioopt::UpsampleRule::PowerOfTwo;
    o.upsampleMaxRate = 192000;
    o.upsampleEngine = 0; // libsoxr
    o.upsamplePrecision = 32;
    o.upsampleThreads = 1;
    p.setUpsampleOptions(o);

    CHECK(!p.audibleIsPlainFile(), "nyitás előtt nincs helyi fájl a lejátszóban");
    CHECK(!p.reopenForSettings() && out->opens == 0, "üres lejátszónál nincs mit újranyitni (hamis, nem nyit hangfolyamot)");

    std::string err;
    CHECK(p.open(path, &err) && out->rate == 192000 && p.leadInFrames() == leadOf(192000),
          "a rámpa megnyílt 192 kHz-en, az indítás eleji csendjével (%llu keret)",
          static_cast<unsigned long long>(p.leadInFrames()));
    // Az audibleIsPlainFile() szándékosan try_to_lock-kal olvas: foglalt zárnál a legutóbb látott
    // értéket adja. Ezért állapotra várunk (legfeljebb kb. 1 s), nem egyszeri kérdés.
    bool plainSeen = p.audibleIsPlainFile();
    for (int i = 0; !plainSeen && i < 200; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        plainSeen = p.audibleIsPlainFile();
    }
    CHECK(plainSeen, "megnyitott helyi fájl: audibleIsPlainFile() igaz");
    pullFrames(p, *out, static_cast<size_t>(leadOf(192000)) + 96000); // a csend és 0,5 s zene elszól
    const double pos0 = p.position();
    CHECK(std::fabs(pos0 - 0.5) < 0.02 && p.leadInFrames() == 0, "0,5 s-nál tart, a csend elfogyott (%.4f s)", pos0);

    // 1. Beállításváltás, ami a kimenet mintavételét is váltja (192 -> 96 kHz): új hangfolyam, a hely megmarad, és
    //    az eleji csend a tekerés után is megvan (terv 9.4 b).
    o.upsampleMaxRate = 96000;
    p.setUpsampleOptions(o);
    const int opens1 = out->opens.load();
    CHECK(p.reopenForSettings(), "rátaváltó újranyitás: sikeres");
    CHECK(out->opens.load() == opens1 + 1 && out->rate == 96000 && p.targetRateInUse() == 96000 && p.isPlaying(),
          "új hangfolyam 96 kHz-en, tovább játszik (megnyitások: %d)", out->opens.load());
    CHECK(p.leadInFrames() == leadOf(96000), "rátaváltás után az eleji csend megmarad: %llu keret (várt: %llu)",
          static_cast<unsigned long long>(p.leadInFrames()), static_cast<unsigned long long>(leadOf(96000)));
    CHECK(std::fabs(p.position() - pos0) < 0.02, "a hely megmarad (%.4f s -> %.4f s)", pos0, p.position());
    {
        const size_t lead = static_cast<size_t>(leadOf(96000));
        const size_t after = 4000;
        const std::vector<float> got = pullFrames(p, *out, lead + after);
        const bool zeros = got.size() == (lead + after) * 2 &&
                           std::all_of(got.begin(), got.begin() + static_cast<std::ptrdiff_t>(lead * 2), [](float v) { return v == 0.0f; });

        // Referencia: egy második lejátszó ugyanezt a régi reopenOutput() úton teszi meg (csend nélkül). A csend
        // utáni zenének mintára ugyanannak kell lennie: a csend csak elé kerül, a folytatás helyét nem tolja el.
        auto* out2 = new FakeOutput;
        out2->settle = true;
        FilePlayer p2{ std::unique_ptr<PlayerOutput>(out2) };
        audioopt::AudioOptions o2 = o;
        o2.upsampleMaxRate = 192000;
        p2.setUpsampleOptions(o2);
        const bool opened2 = p2.open(path, &err);
        pullFrames(p2, *out2, static_cast<size_t>(leadOf(192000)) + 96000);
        p2.setUpsampleOptions(o);
        p2.reopenOutput();
        const bool refNoLead = opened2 && out2->rate == 96000 && p2.leadInFrames() == 0;
        const std::vector<float> ref = pullFrames(p2, *out2, after);
        float maxDiff = 1.0f;
        if (zeros && ref.size() == after * 2) {
            maxDiff = 0.0f;
            for (size_t i = 0; i < ref.size(); ++i) maxDiff = std::max(maxDiff, std::fabs(got[lead * 2 + i] - ref[i]));
        }
        // A folytatás tényleg a régi hely környéke (a felmintavételező szűrő késésével), nem a fájl eleje
        const float last = ref.size() == after * 2 ? ref[(after - 1) * 2] : -1.0f;
        const bool nearOldPlace = last > rampAt(pos0 - 0.15) && last < rampAt(pos0 + 0.10);
        CHECK(refNoLead, "referencia (reopenOutput): 96 kHz, eleji csend nélkül");
        CHECK(zeros && maxDiff < 1e-6f,
              "a csend %zu kerete néma, utána a zene mintára az, ami csend nélkül szólna (legnagyobb eltérés: %.2e)", lead,
              static_cast<double>(maxDiff));
        CHECK(nearOldPlace, "a folytatás a régi hely környékén van (minta: %.5f; 0,5 s-nál a rámpa: %.5f)", last, rampAt(pos0));
    }

    // 2. A régi reopenOutput() viselkedése változatlan: rátaváltásnál is a tekerés eldobja a csendet.
    const double pos1 = p.position();
    o.upsampleMaxRate = 192000;
    p.setUpsampleOptions(o);
    p.reopenOutput();
    CHECK(out->rate == 192000 && p.leadInFrames() == 0 && std::fabs(p.position() - pos1) < 0.02,
          "reopenOutput(): 192 kHz, eleji csend nélkül (változatlan), a hely megmarad");

    // 3. Azonos mintavételen (csak a motor vált): új hangfolyam, de nincs csend (a DAC órajele nem változik).
    pullFrames(p, *out, 19200);
    o.upsampleEngine = 1; // FFT64
    p.setUpsampleOptions(o);
    const int opens3 = out->opens.load();
    CHECK(p.reopenForSettings() && out->opens.load() == opens3 + 1 && out->rate == 192000 && p.engineInUse() == 1,
          "motorváltás azonos mintavételen: új hangfolyam az új motorral");
    CHECK(p.leadInFrames() == 0, "azonos mintavételnél nincs eleji csend");

    // 4. Szünetelő számnál: szünetben marad, a rátaváltás csendje megvan (a folytatáskor szól el).
    p.pause();
    const double pos3 = p.position();
    o.upsampleMaxRate = 96000;
    p.setUpsampleOptions(o);
    CHECK(p.reopenForSettings() && p.state() == FilePlayer::State::Paused && out->rate == 96000,
          "szünetelő számnál: újranyitva, szünetben marad");
    CHECK(p.leadInFrames() == leadOf(96000) && std::fabs(p.position() - pos3) < 0.02,
          "szünetben is megmarad a hely és a csend");

    // 5. Megosztott módban (a kimenet nem áll át órajelre) rátaváltásnál sincs csend.
    out->settle = false;
    p.play();
    o.upsampleMaxRate = 192000;
    p.setUpsampleOptions(o);
    CHECK(p.reopenForSettings() && out->rate == 192000 && p.leadInFrames() == 0, "megosztott mód: rátaváltásnál sincs csend");
    out->settle = true;

    // 6. Elengedett kimenetnél nem nyit (a play() nyit majd), és hamisat ad.
    p.pause();
    p.releaseOutput();
    const int opensRel = out->opens.load();
    CHECK(!p.reopenForSettings() && out->opens.load() == opensRel && p.outputReleased(),
          "elengedett kimenetnél a reopenForSettings() nem nyit, hamisat ad");

    p.stop();
    CHECK(!p.audibleIsPlainFile() && !p.reopenForSettings(), "leállítás után nincs helyi fájl, nincs mit újranyitni");
    std::error_code ec;
    fs::remove(path, ec);
}

static void testRunningSettingsInUseAndLoadStats() {
    std::printf("[22] Futó adatfolyam beállításai (…InUse) újranyitás előtt/után és dekódoló CPU-mérő (K1)\n");
    const uint32_t sr = 48000;
    const size_t n = sr * 4; // 4 s, hogy a gyűrű többször is újratöltődjön a decodeLoop()-ból
    std::vector<float> tone(n * 2);
    for (size_t i = 0; i < n; ++i) {
        const float v = 0.25f * std::sin(2.0f * static_cast<float>(kPi) * 1000.0f * static_cast<float>(i) / sr);
        tone[2 * i] = v;
        tone[2 * i + 1] = -v;
    }
    const std::string path = tmpPath("aq_inuse_tone.wav");
    writeWavFloat(path, sr, 2, tone);

    auto* out = new FakeOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };

    audioopt::AudioOptions o1;
    o1.upsampleRule = audioopt::UpsampleRule::PowerOfTwo;
    o1.upsampleMaxRate = 192000;
    o1.upsampleEngine = 0;      // libsoxr
    o1.upsamplePrecision = 32;
    o1.upsampleThreads = 1;
    p.setUpsampleOptions(o1);

    CHECK(p.engineInUse() == -1 && p.precisionInUse() == 0 && p.targetRateInUse() == 0,
          "nyitás előtt a …InUse értékek üresek");

    std::string err;
    CHECK(p.open(path, &err), "tesztfájl megnyitva");
    CHECK(p.engineInUse() == 0 && p.precisionInUse() == 32 && p.targetRateInUse() == 192000 &&
          p.upsampleThreadsInUse() == 1,
          "induláskor …InUse az 1. beállítást mutatja (engine=%d, prec=%d, rate=%u, thr=%d)",
          p.engineInUse(), p.precisionInUse(), p.targetRateInUse(), p.upsampleThreadsInUse());

    // Beállítás módosítása újranyitás NÉLKÜL -> a futó adatfolyam …InUse értékei a RÉGIEK maradnak!
    audioopt::AudioOptions o2 = o1;
    o2.upsampleEngine = 1;      // FFT64
    o2.upsamplePrecision = 24;
    o2.upsampleMaxRate = 96000;
    o2.upsampleThreads = 2;
    p.setUpsampleOptions(o2);
    CHECK(p.engineInUse() == 0 && p.precisionInUse() == 32 && p.targetRateInUse() == 192000 &&
          p.upsampleThreadsInUse() == 1,
          "setUpsampleOptions() önmagában nem írja át a futó …InUse értékeket");

    // Újranyitás után a futó adatfolyam már az ÚJ beállítást mutatja (K1)
    const auto cpu0 = p.decoderPairCpuSnapshot();
    p.reopenOutput();
    CHECK(p.engineInUse() == 1 && p.precisionInUse() == 24 && p.targetRateInUse() == 96000,
          "reopenOutput() után a …InUse értékek az újak (engine=%d, prec=%d, rate=%u)",
          p.engineInUse(), p.precisionInUse(), p.targetRateInUse());

    // Annyi keretet húzunk ki (1,5 s @ 96 kHz), hogy a dekódoló szál biztosan újratöltse a gyűrűt
    pullFrames(p, *out, 144000);
    for (int i = 0; i < 200; ++i) {
        if (p.decoderCpuSnapshot().audioTimeNs > cpu0.primary.audioTimeNs) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const auto cpu1 = p.decoderPairCpuSnapshot();
    const auto decRatio = ee_analyzer::load::computeCpuRatio(cpu0, cpu1);
#if defined(_WIN32)
    // Ez a teszt nem kalibrálja a Windows szál-CPU-óráját (azt a motor a main()-ben teszi), ezért itt nincs mérés.
    CHECK(!decRatio.valid, "Windowson kalibráció nélkül a dekódoló szál-CPU-órája nem mér -> valid == false");
#else
    CHECK(decRatio.valid && decRatio.audioTimeNs > 0 && decRatio.cpuTimeNs > 0,
          "dekódoló szál CPU-mérője valós feldolgozásnál mér (audioNs=%llu, cpuNs=%llu)",
          static_cast<unsigned long long>(decRatio.audioTimeNs),
          static_cast<unsigned long long>(decRatio.cpuTimeNs));
#endif

    // Stop után visszaáll üresre
    p.stop();
    CHECK(p.engineInUse() == -1 && p.precisionInUse() == 0 && p.targetRateInUse() == 0,
          "stop() után a …InUse értékek visszaállnak üresre");

    // A1 + U2: a dekódoló mérője a teljes fájlt pontosan egyszer könyveli. Az előtöltés (a megnyitáskor, a vezérlő
    // szálon) is mért, a felmintavételezés drain-ága (a szűrő kiürítése a fájl végén) pedig csak CPU-időt ad hozzá.
    // Elvárás: a mért hangidő = a fájl hossza (a darabonkénti ns-kerekítés miatt legfeljebb 1 ms eltéréssel). A régi
    // drain-sor (a kiürített kimeneti kereteket is könyvelte) az 1j átnézésekor mérve 258 ms-mal többet adott, az
    // előtöltés kihagyása pedig a gyűrű első feltöltésével (a gyűrű mérete, kb. 1 s) kevesebbet.
    {
        const uint32_t dSr = 44100;
        const size_t dFrames = static_cast<size_t>(dSr) * 3 / 2; // 1,5 s -> előtöltés + decodeLoop + draining_
        std::vector<float> dTone(dFrames * 2, 0.1f);
        const std::string dPath = tmpPath("aq_drain_a1.wav");
        writeWavFloat(dPath, dSr, 2, dTone);

        audioopt::AudioOptions od;
        od.upsampleRule = audioopt::UpsampleRule::PowerOfTwo;
        od.upsampleMaxRate = 176400;
        od.upsampleEngine = 0; // libsoxr
        od.upsamplePrecision = 32;
        od.upsamplePassbandEnd = 0.99;
        od.upsamplePhase = 50.0;
        od.upsampleThreads = 1;
        p.setUpsampleOptions(od);

        const auto d0 = p.decoderCpuSnapshot();
        CHECK(p.open(dPath, &err) && p.isUpsampleActive(), "A1: drain tesztfájl megnyitva felmintavételezéssel");
        // Kihúzzuk a fájl teljes végét, hogy a draining_ ág biztosan lefusson az EOF-ig
        std::vector<float> drainSink(4096 * 2);
        for (int i = 0; i < 400 && p.state() != FilePlayer::State::Ended; ++i) {
            out->pull(drainSink.data(), 4096);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const auto d1 = p.decoderCpuSnapshot();
        const uint64_t dAudioNs = ee_analyzer::load::counterDelta(d0.audioTimeNs, d1.audioTimeNs);
        const uint64_t fileDurationNs = ee_analyzer::load::framesToNs(dFrames, dSr);
#if defined(_WIN32)
        CHECK(dAudioNs == 0, "A1 (Windows): kalibrálatlan óránál dAudioNs == 0");
#else
        const uint64_t diffNs = dAudioNs > fileDurationNs ? dAudioNs - fileDurationNs : fileDurationNs - dAudioNs;
        CHECK(p.decodeAtEnd() && diffNs <= 1'000'000ULL,
              "A1 + U2: a mért hangidő a fájl hossza (mért=%llu ns, fájl=%llu ns, eltérés=%llu ns <= 1 ms)",
              static_cast<unsigned long long>(dAudioNs),
              static_cast<unsigned long long>(fileDurationNs),
              static_cast<unsigned long long>(diffNs));
#endif
        p.stop();
        std::error_code ecD;
        fs::remove(dPath, ecD);
    }

    std::error_code ec;
    fs::remove(path, ec);
}

/**
 * Lassított forrás a túlterhelt dekódoló utánzásához: rámpát ad (a k. keret értéke k / 2^18, k = 1-től), egy read()
 * legfeljebb 240 keretet (5 ms hang), és előtte `sleepMs` ideig alszik. 6 ms-os alvással a dekódolás lassabb a valós
 * időnél. Az `end` a forrás végét jelzi: a teszt őre ezzel akkor is véget vet a töltésnek, ha a lejátszó zárja beragadna.
 *
 * A lejátszó a read()-et a zárja alatt hívja, ezért a forrás méri, meddig tart a zár: az egymás után, elengedés nélkül
 * kért adagok számában. Egy szeletben az adagok közt csak másolás van (mikroszekundumok), a zár elengedésekor legalább
 * 1 ms (kFillYieldMs) telik el, így a szünet új szeletet jelent. A mérték a gép terhelésétől nem nő: terhelve egy adag
 * tovább tart, és a szeletbe kevesebb fér.
 */
class SlowRampDecoder : public AudioDecoder {
public:
    struct Ctl {
        std::atomic<bool> end{false};
        std::atomic<int> sleepMs{0};
        std::atomic<uint64_t> reads{0};
        std::atomic<uint64_t> slices{0};     // ennyi szelet kezdődött (ennyiszer szabadult fel közben a zár)
        std::atomic<uint64_t> maxInSlice{0}; // a legtöbb adag egy szeletben (a teszt nullázza)
    };
    explicit SlowRampDecoder(std::shared_ptr<Ctl> c) : c_(std::move(c)) {}
    uint32_t sampleRate() const override { return 48000; }
    uint32_t channels() const override { return 2; }
    uint64_t totalFrames() const override { return 0; }
    size_t read(float* il, size_t frames) override {
        if (c_->end.load()) return 0;
        if (inSlice_ == 0 || std::chrono::steady_clock::now() - lastEnd_ >= std::chrono::microseconds(900)) {
            inSlice_ = 0;
            c_->slices.fetch_add(1);
        }
        ++inSlice_;
        if (inSlice_ > c_->maxInSlice.load()) c_->maxInSlice = inSlice_;
        if (const int ms = c_->sleepMs.load(); ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        const size_t n = std::min<size_t>(frames, 240);
        for (size_t i = 0; i < n; ++i) il[2 * i] = il[2 * i + 1] = static_cast<float>(++pos_) / 262144.0f;
        c_->reads.fetch_add(1, std::memory_order_relaxed);
        lastEnd_ = std::chrono::steady_clock::now();
        return n;
    }
    bool seek(uint64_t) override { return false; }

private:
    std::shared_ptr<Ctl> c_;
    uint64_t pos_ = 0;
    uint64_t inSlice_ = 0;                                // a mostani szelet adagjai
    std::chrono::steady_clock::time_point lastEnd_{};     // az előző read() vége
};

static void testOverloadedDecoderKeepsControl() {
    std::printf("[24] Túlterhelt dekódoló (a valós időnél lassabb forrás): az állapot, a vezérlés, a számváltás és a megnyitás nem akad meg\n");
    using sclock = std::chrono::steady_clock;
    const auto msSince = [](sclock::time_point t0) {
        return std::chrono::duration<double, std::milli>(sclock::now() - t0).count();
    };
    // A zár tartása adagban: egy adag legalább 6 ms, ezért a 40 ms-os szeletben (kFillSliceMs) legfeljebb 7 indul el.
    constexpr uint64_t kMaxReadsPerSlice = 8;
    // Egy hívás ennyi zárelengedést késhet le (0: az elsőnél hozzájut). A zár a szeletek közt csak 1 ms-ra szabad, ezért
    // a várakozó szál terhelt gépen, vagy ahol a zár nem sorban szolgál ki, egyet-egyet lekéshet; a jellemző érték
    // (medián) ettől kicsi marad.
    constexpr uint64_t kMaxMissedMedian = 2, kMaxMissedWorst = 10;
    // Az előtöltés korlátja 500 ms (kPrefillMaxMs): legfeljebb 84 adag. Korlát nélkül a megnyitás a teljes puffer, 200
    // adag, a futó hangfolyamon a számváltás pedig soha nem ér véget. A visszatérés után a dekódoló szál tölt tovább.
    constexpr uint64_t kMaxPrefillReads = 150;

    auto ctl = std::make_shared<SlowRampDecoder::Ctl>();    // 1. szám: gyorsan nyílik, utána lassú
    auto ctl2 = std::make_shared<SlowRampDecoder::Ctl>();   // 2. szám: végig lassú, a futó hangfolyamra vált
    auto ctl3 = std::make_shared<SlowRampDecoder::Ctl>();   // 3. szám: végig lassú, új hangfolyamot nyit
    ctl2->sleepMs = 6;
    ctl3->sleepMs = 6;
    auto* out = new FakeOutput;
    out->settle = true;   // kizárólagos mód: azonos mintavételű új szám a futó hangfolyamon folytat (replaceTrackLocked)
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };

    // Őr: ha a zár mégis beragadna (a javítás nélkül ez történik), a források véget érnek, a töltés leáll, a várakozó
    // hívások visszatérnek, és a teszt hibával, de véget ér. A határ szakaszonként 20 s (stage), nem a gép sebességéről szól.
    std::atomic<bool> finished{false};
    std::atomic<bool> stuck{false};
    std::atomic<int> stageMs{0};
    const auto stage = [&] { stageMs = 0; };
    std::thread guard([&] {
        while (!finished.load() && stageMs.fetch_add(10) < 20000) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        stuck = !finished.load();
        ctl->end = true;
        ctl2->end = true;
        ctl3->end = true;
    });

    std::string err;
    CHECK(p.openStream(std::make_unique<SlowRampDecoder>(ctl), "lassú forrás", &err) && p.isPlaying() && out->rate == 48000,
          "a lassított forrás megnyílt (az előtöltés még gyors forrással fut)");
    CHECK(p.bufferedFrames() >= 42000, "gyors forrásnál az előtöltés a puffer megteltéig tart, mint eddig (%zu keret)",
          p.bufferedFrames());
    ctl->sleepMs = 6;   // innentől 5 ms hang dekódolása legalább 6 ms: lassabb a valós időnél

    // Gyorsan fogyasztó kimenet: a puffer kiürül és soha nem telik meg, a dekódoló szál folyamatosan tölt.
    std::atomic<bool> stopPull{false};
    std::atomic<bool> collect{true};
    std::vector<float> heard;
    heard.reserve(1 << 21);
    std::thread consumer([&] {
        std::vector<float> blk(512 * 2);
        while (!stopPull.load()) {
            if (out->pull(blk.data(), 512) && collect.load())
                for (size_t i = 0; i < 512; ++i) heard.push_back(blk[2 * i]);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
    {
        while (p.bufferedFrames() > 2048 && !stuck.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(p.bufferedFrames() <= 2048, "a puffer kiürült: a dekódoló nem tart lépést (pufferben: %zu keret)",
              p.bufferedFrames());
    }

    // Megvárja, hogy n új szelet kezdődjön (a zár ennyiszer szabaduljon fel).
    const auto waitSlices = [&](SlowRampDecoder::Ctl& c, uint64_t n) {
        const uint64_t s0 = c.slices.load();
        while (c.slices.load() < s0 + n && !stuck.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };
    // Mérés: a zárat kérő lekérdezések (hely, feldolgozott keretek, késleltetés) egyenként hány zárelengedést késnek le.
    // Legalább 30 lekérdezés, és amíg 20 adag dekódolása le nem zajlik.
    const auto measure = [&](std::vector<uint64_t>& waits, uint64_t& readsDone, size_t& maxBuffered) {
        maxBuffered = 0;
        const uint64_t reads0 = ctl->reads.load();
        while (!stuck.load() && (waits.size() < 30 || ctl->reads.load() < reads0 + 20)) {
            const uint64_t s0 = ctl->slices.load();
            switch (waits.size() % 3) {
                case 0: (void)p.position(); break;
                case 1: (void)p.upsampleProcessedFrames(); break;
                default: (void)p.upsampleDelayMs(); break;
            }
            waits.push_back(ctl->slices.load() - s0);
            maxBuffered = std::max(maxBuffered, p.bufferedFrames());
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        readsDone = ctl->reads.load() - reads0;
    };
    for (const bool spin : { false, true }) {
        stage();
        p.setFillYieldSpin(spin);
        waitSlices(*ctl, 2);   // a futó szelet még a régi móddal ér véget
        ctl->maxInSlice = 0;
        std::vector<uint64_t> waits;
        uint64_t readsDone = 0;
        size_t maxBuffered = 0;
        const auto t0 = sclock::now();
        measure(waits, readsDone, maxBuffered);
        const double took = msSince(t0);
        std::sort(waits.begin(), waits.end());
        const uint64_t median = waits.empty() ? 0 : waits[waits.size() / 2], worst = waits.empty() ? 0 : waits.back();
        const char* mode = spin ? "futási jog átadásával" : "alvással";
        CHECK(!stuck.load() && ctl->maxInSlice.load() >= 1 && ctl->maxInSlice.load() <= kMaxReadsPerSlice,
              "zárelengedés %s: a zár egyszerre legfeljebb %llu adagig foglalt (határ: %llu)", mode,
              static_cast<unsigned long long>(ctl->maxInSlice.load()), static_cast<unsigned long long>(kMaxReadsPerSlice));
        CHECK(!stuck.load() && median <= kMaxMissedMedian && worst <= kMaxMissedWorst,
              "zárelengedés %s: egy lekérdezés jellemzően %llu, legfeljebb %llu elengedést késik le (határ: %llu és %llu); %zu lekérdezés %.0f ms alatt",
              mode, static_cast<unsigned long long>(median), static_cast<unsigned long long>(worst),
              static_cast<unsigned long long>(kMaxMissedMedian), static_cast<unsigned long long>(kMaxMissedWorst), waits.size(), took);
        CHECK(readsDone >= 20 && maxBuffered < 24000,
              "zárelengedés %s: közben a dekódolás megy (%llu adag), és a puffer végig a fele alatt volt (legfeljebb %zu keret)",
              mode, static_cast<unsigned long long>(readsDone), maxBuffered);
    }
    p.setFillYieldSpin(false);

    // Számváltás túlterhelés közben, a futó hangfolyamon (a kimenet közben fogyaszt): az előtöltés a puffer megteltére
    // várna, ami lassú forrásnál soha nem jön el. Az időkorlát után a hívás visszatér, a dekódoló szál tölt tovább.
    stage();
    collect = false;   // innentől a 2. szám rámpája szól, a hézagmentességet az 1. számon nézzük
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    {
        const int opens0 = out->opens.load();
        const auto t0 = sclock::now();
        const bool ok = p.openStream(std::make_unique<SlowRampDecoder>(ctl2), "második lassú forrás", &err);
        const uint64_t reads0 = ctl2->reads.load();
        const double took = msSince(t0);
        CHECK(ok && !stuck.load() && reads0 <= kMaxPrefillReads && p.isPlaying() && out->opens.load() == opens0,
              "számváltás túlterhelés közben a futó hangfolyamon: %llu adag után visszatér (határ: %llu; %.0f ms)",
              static_cast<unsigned long long>(reads0), static_cast<unsigned long long>(kMaxPrefillReads), took);
        const uint64_t s0 = ctl2->slices.load();
        (void)p.position();
        const uint64_t waited = ctl2->slices.load() - s0;
        while (ctl2->reads.load() <= reads0 + 20 && !stuck.load()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        CHECK(!stuck.load() && waited <= kMaxMissedWorst && ctl2->reads.load() > reads0 + 20,
              "a számváltás után a lekérdezés %llu zárelengedést késik le, és a dekódoló szál tölt tovább (%llu adag)",
              static_cast<unsigned long long>(waited), static_cast<unsigned long long>(ctl2->reads.load() - reads0));
    }

    // Vezérlés túlterhelés közben: a szünet nem vár a puffer megteltére. A szünet a zárra kétszer vár, és közte
    // legfeljebb 60 ms-ig (kPauseFadeTimeoutMs) a halkításra, ezért itt is a lekésett elengedések száma dönt;
    // az 1 s-os időhatár csak a más okból beragadó szünetet fogja meg.
    {
        stage();
        const uint64_t s0 = ctl2->slices.load();
        const auto t0 = sclock::now();
        p.pause();
        const double took = msSince(t0);
        const uint64_t waited = ctl2->slices.load() - s0;
        CHECK(!stuck.load() && waited <= kMaxMissedWorst && took < 1000.0 && p.state() == FilePlayer::State::Paused,
              "szünet túlterhelés közben: megáll, közben %llu új szelet indult (határ: %llu; %.1f ms)", static_cast<unsigned long long>(waited),
              static_cast<unsigned long long>(kMaxMissedWorst), took);
    }
    stopPull = true;
    consumer.join();

    // A szeletelés nem veszít és nem ismétel mintát: ami megszólalt (a kiesések csendje nélkül), az hézagmentes rámpa.
    {
        size_t k = 0, bad = 0;
        for (const float v : heard) {
            if (v == 0.0f) continue;   // puffer-kiürülés (a kiéheztetett kimenet csendet kap)
            ++k;
            if (v != static_cast<float>(k) / 262144.0f) ++bad;
        }
        CHECK(k >= 48000 && bad == 0, "a megszólalt %zu keret hézagmentes rámpa (eltérő minta: %zu)", k, bad);
    }

    {
        const auto t0 = sclock::now();
        p.stop();
        const double took = msSince(t0);
        CHECK(took < 1000.0 && p.state() == FilePlayer::State::Idle, "leállítás: %.1f ms", took);
    }

    // Megnyitás végig lassú forrásból (új hangfolyam, a kimenet még áll): korlát nélkül a teljes puffer megtöltése
    // legalább 1,2 s lenne a zár alatt; a korláttal a megnyitás visszatér, a puffer részben telt.
    {
        stage();
        const auto t0 = sclock::now();
        const bool ok = p.openStream(std::make_unique<SlowRampDecoder>(ctl3), "harmadik lassú forrás", &err);
        const uint64_t reads = ctl3->reads.load();
        const double took = msSince(t0);
        const size_t buffered = p.bufferedFrames();
        CHECK(ok && !stuck.load() && reads <= kMaxPrefillReads && p.isPlaying() && buffered > 0 && buffered < 40000,
              "megnyitás lassú forrásból: %llu adag után visszatér (határ: %llu; %.0f ms), a pufferben %zu keret",
              static_cast<unsigned long long>(reads), static_cast<unsigned long long>(kMaxPrefillReads), took, buffered);
        p.stop();
    }
    finished = true;
    guard.join();
}

/** Valódi ExclusiveDsp-t (ChainPlayerDsp) meghajtó próba-kimenet a késleltetett láncú halkítás ellenőrzéséhez. */
class DspChainOutput : public FakeOutput {
public:
    explicit DspChainOutput(ExclusiveDsp& d, uint32_t blockFrames = 256) : dsp_(d), block_(blockFrames) {
        consumed = 0;
    }
    bool open(uint32_t sr, RenderFn r, std::string* err) override {
        const bool ok = FakeOutput::open(sr, std::move(r), err);
        if (ok) {
            consumed = 0;
            running_.store(false, std::memory_order_release);
            dsp_.prepare(sr, block_, 0);
        }
        return ok;
    }
    void close() override {
        running_.store(false, std::memory_order_release);
        FakeOutput::close();
    }
    void setActive(bool a) override {
        FakeOutput::setActive(a);
        running_.store(a && opened && !dopMode, std::memory_order_release);
    }
    void flush() override {
        FakeOutput::flush();
        consumed = 0;
        dsp_.flush();
    }
    uint64_t dspLatencyFrames() const override { return !dopMode ? dsp_.latencySamples() : 0; }
    bool startDspPauseFade(uint32_t sr) override {
        if (!running_.load(std::memory_order_acquire)) return false;
        dsp_.startPauseFade(sr);
        return true;
    }
    bool dspPauseFadeDone() const override {
        return !running_.load(std::memory_order_acquire) || dsp_.pauseFadeDone();
    }
    void clearDspPauseFade() override { dsp_.clearPauseFade(); }
    bool pullDsp(float* s, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (!opened || !active || dopMode || !render) return false;
        render(s, n);
        dsp_.process(s, n);
        consumed.fetch_add(n, std::memory_order_relaxed);
        return true;
    }

private:
    ExclusiveDsp& dsp_;
    uint32_t block_ = 256;
    std::atomic<bool> running_{false};
};

/** Élő (nem tekerhető, internetrádió-szerű) kvadratúra szinuszforrás: bármely pillanatban max(|L|, |R|) >= 0,565. */
class LiveQuadratureDecoder : public AudioDecoder {
public:
    explicit LiveQuadratureDecoder(uint32_t sr = 48000) : sr_(sr) {}
    uint32_t sampleRate() const override { return sr_; }
    uint32_t channels() const override { return 2; }
    uint64_t totalFrames() const override { return 0; }
    bool isLive() const override { return true; }
    size_t read(float* il, size_t frames) override {
        if (stop_.load(std::memory_order_relaxed)) return 0;
        for (size_t i = 0; i < frames; ++i) {
            const double ph = 2.0 * kPi * 500.0 * static_cast<double>(pos_++) / static_cast<double>(sr_);
            il[2 * i] = static_cast<float>(0.80 * std::sin(ph));
            il[2 * i + 1] = static_cast<float>(0.80 * std::cos(ph));
        }
        return frames;
    }
    bool seek(uint64_t) override { return false; }
    void stopSource() { stop_.store(true, std::memory_order_relaxed); }

private:
    uint32_t sr_ = 48000;
    uint64_t pos_ = 0;
    std::atomic<bool> stop_{false};
};

static float maxStereoStepJump(const std::vector<float>& stereo, size_t fromFrame, size_t toFrame) {
    if (toFrame <= fromFrame + 1 || stereo.size() < toFrame * 2) return 0.0f;
    float worst = 0.0f;
    for (size_t f = fromFrame + 1; f < toFrame; ++f) {
        worst = std::max(worst, std::fabs(stereo[2 * f] - stereo[2 * (f - 1)]));
        worst = std::max(worst, std::fabs(stereo[2 * f + 1] - stereo[2 * (f - 1) + 1]));
    }
    return worst;
}

/**
 * Kb. 1 ms két adag között. A lejátszó legfeljebb 60 ms-ig (kPauseFadeTimeoutMs) vár a négy adagnyi halkításra; a sleep_for(1 ms)
 * Windowson 15,6 ms is lehet, és akkor a négy adag nem fér bele.
 */
static void blockPause() {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
    while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
}
static void testPauseResumeDeclick() {
    std::printf("[25] Kattanásmentes szünet (10 ms leúsztatás) és folytatás (5 ms felúsztatás), késleltetett DSP-lánc, rádió, DoP\n");
    const uint32_t sr = 48000;
    const uint32_t fadeOutLen = FilePlayer::pauseFadeOutFrames(sr);
    const uint32_t fadeInLen = FilePlayer::resumeFadeInFrames(sr);
    CHECK(fadeOutLen == 480 && fadeInLen == 240 &&
              FilePlayer::pauseFadeOutFrames(4000) == 64 && FilePlayer::pauseFadeOutFrames(1536000) == 8192 &&
              FilePlayer::resumeFadeInFrames(4000) == 32 && FilePlayer::resumeFadeInFrames(1536000) == 4096,
          "rámpahosszak előre korlátozva: 48 kHz -> %u / %u keret (10 / 5 ms)", fadeOutLen, fadeInLen);

    // Kvadratúra sztereó tesztjel (L = 0,8·sin, R = 0,8·cos): soha nincs közös nullátmenet, halkítás nélkül bármely
    // fázisban >= 0,565 ugrás keletkezik; halkítással a legnagyobb lépés ~0,056 (< 0,11).
    const size_t totalFrames = sr * 4;
    std::vector<float> quadSrc(totalFrames * 2);
    for (size_t i = 0; i < totalFrames; ++i) {
        const double ph = 2.0 * kPi * 500.0 * static_cast<double>(i) / static_cast<double>(sr);
        quadSrc[2 * i] = static_cast<float>(0.80 * std::sin(ph));
        quadSrc[2 * i + 1] = static_cast<float>(0.80 * std::cos(ph));
    }
    const std::string wavPath = tmpPath("aq_pause_declick_quad.wav");
    writeWavFloat(wavPath, sr, 2, quadSrc);

    // 1. Megosztott / 0 késésű út: szüneti ugrás, folytatási ugrás, bitpontosság, valós idejű foglalásmentesség
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        std::string err;
        CHECK(p.open(wavPath, &err) && p.isPlaying(), "1. próba: kvadratúra WAV megnyitva (%s)", err.c_str());

        std::mutex capMu;
        std::vector<float> streamOut;          // a „hangkártyára” kikerülő folyamatos minták (szünet alatt csenddel)
        std::vector<float> prePauseActive;     // az aktív pull()-ok mintái a szünetig
        std::vector<float> postResumeActive;   // az aktív pull()-ok mintái a folytatás után
        streamOut.reserve(sr * 3 * 2);
        prePauseActive.reserve(sr * 2);
        postResumeActive.reserve(sr * 2);

        std::atomic<bool> stopConsumer{false};
        std::atomic<int> phase{0};   // 0: szünet előtt, 1: szünet csendje, 2: folytatás után
        std::atomic<size_t> activeFramesPhase0{0}, silentBlocksInPause{0}, activeFramesPhase2{0};

        g_rtAllocCount.store(0, std::memory_order_seq_cst);
        std::thread consumer([&] {
            float blk[128 * 2];
            while (!stopConsumer.load(std::memory_order_acquire)) {
                g_rtTrackAlloc = true;
                const bool ok = out->pull(blk, 128);
                g_rtTrackAlloc = false;
                {
                    std::lock_guard<std::mutex> lk(capMu);
                    if (ok) {
                        streamOut.insert(streamOut.end(), blk, blk + 128 * 2);
                        if (phase.load(std::memory_order_acquire) == 0) {
                            prePauseActive.insert(prePauseActive.end(), blk, blk + 128 * 2);
                            activeFramesPhase0.fetch_add(128, std::memory_order_release);
                        } else {
                            postResumeActive.insert(postResumeActive.end(), blk, blk + 128 * 2);
                            activeFramesPhase2.fetch_add(128, std::memory_order_release);
                        }
                    } else {
                        // A lekapcsolt folyam után a keverő / hangeszköz 0,0 csendet ad: ha az utolsó aktív minta nem
                        // csökkent le 0-ra, itt jelenik meg a hallható pattanás (lépcső).
                        streamOut.insert(streamOut.end(), 128 * 2, 0.0f);
                        if (phase.load(std::memory_order_acquire) == 1) {
                            silentBlocksInPause.fetch_add(1, std::memory_order_release);
                        }
                    }
                }
                blockPause();
            }
        });

        CHECK(waitUntil([&] { return activeFramesPhase0.load(std::memory_order_acquire) >= 4800; }, 5000),
              "lejátszás bemelegedett (>= 100 ms hang)");
        p.pause();
        phase.store(1, std::memory_order_release);
        CHECK(p.state() == FilePlayer::State::Paused && !out->active, "pause() után az állapot Paused, a kimenet inaktív");
        CHECK(waitUntil([&] { return silentBlocksInPause.load(std::memory_order_acquire) >= 4; }, 3000),
              "a szünet csendje rögzítve a kimeneten");

        size_t resumeStreamIdx = 0;
        {
            std::lock_guard<std::mutex> lk(capMu);
            resumeStreamIdx = streamOut.size() / 2;
        }
        phase.store(2, std::memory_order_release);
        p.play();
        CHECK(p.state() == FilePlayer::State::Playing && out->active, "play() után a lejátszás folytatódik");
        CHECK(waitUntil([&] { return activeFramesPhase2.load(std::memory_order_acquire) >= 4800; }, 5000),
              "folytatás után >= 100 ms hang rögzítve");

        stopConsumer.store(true, std::memory_order_release);
        consumer.join();
        const uint64_t rtAllocs = g_rtAllocCount.load(std::memory_order_seq_cst);
        p.stop();

        const size_t totalStreamFrames = streamOut.size() / 2;
        const float maxPauseJump = maxStereoStepJump(streamOut, 0, resumeStreamIdx);
        const float maxResumeJump = maxStereoStepJump(streamOut, resumeStreamIdx > 2 ? resumeStreamIdx - 2 : 0, totalStreamFrames);
        const size_t preFrames = prePauseActive.size() / 2;
        const float endAbs = preFrames > 0
            ? std::max(std::fabs(prePauseActive[(preFrames - 1) * 2]), std::fabs(prePauseActive[(preFrames - 1) * 2 + 1]))
            : 1.0f;
        const float firstResumeAbs = postResumeActive.size() >= 2
            ? std::max(std::fabs(postResumeActive[0]), std::fabs(postResumeActive[1]))
            : 1.0f;
        float postPeak = 0.0f;
        for (size_t i = fadeInLen * 2; i < postResumeActive.size(); ++i) {
            postPeak = std::max(postPeak, std::fabs(postResumeActive[i]));
        }

        CHECK(maxPauseJump < 0.11f && endAbs == 0.0f,
              "szünet leúsztatás: max szomszédos ugrás %.4f (< 0,11; halkítás nélkül >= 0,56), utolsó minta %.4f",
              maxPauseJump, endAbs);
        CHECK(maxResumeJump < 0.11f && firstResumeAbs < 0.01f && postPeak > 0.78f,
              "folytatás felúsztatás: max ugrás %.4f (< 0,11), első minta %.5f (< 0,01), csúcs utána %.3f",
              maxResumeJump, firstResumeAbs, postPeak);
        CHECK(rtAllocs == 0, "valós idejű foglalásmentesség render/halkítás közben: 0 foglalás (mért: %llu)",
              static_cast<unsigned long long>(rtAllocs));

        // Bitpontosság: a halkítás kezdete előtti (pl. első 2400 keret) és a folytatás 5 ms-os felúsztatása utáni
        // minták bitre (memcmp) megegyeznek a forrással.
        const bool preBitExact = preFrames >= 2400 + fadeOutLen &&
            std::memcmp(prePauseActive.data(), quadSrc.data(), 2400 * 2 * sizeof(float)) == 0;
        // Meghatározzuk, hány nem-nulla (ténylegesen kiolvasott) keret ment ki a szünet előtt:
        // a leúsztatás utolsó kereténél g == 0, utána a blokk végéig töltő 0-k nem léptetik az rd_-t.
        // A folytatás (postResumeActive) pontosan a következő forráskerettől indul!
        bool postBitExact = false;
        size_t matchedResumeFrame = 0;
        if (postResumeActive.size() >= (fadeInLen + 2048) * 2) {
            for (size_t cand = 2400; cand + fadeInLen + 2048 < totalFrames; ++cand) {
                if (std::memcmp(postResumeActive.data() + fadeInLen * 2,
                                quadSrc.data() + (cand + fadeInLen) * 2,
                                2048 * 2 * sizeof(float)) == 0) {
                    postBitExact = true;
                    matchedResumeFrame = cand;
                    break;
                }
            }
        }
        CHECK(preBitExact && postBitExact,
              "bitpontosság: lejátszás közben és az 5 ms-os felúsztatás után bitre azonos a forrással (folytatás: %zu. keret)",
              matchedResumeFrame);
    }

    // 2. Időkorlát: ha a kimenet nem fogyaszt (álló hangszál), a pause() korlátos időn belül visszatér, nem akad el
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        CHECK(p.open(wavPath), "2. próba: megnyitás nem fogyasztó kimeneten");
        const auto t0 = std::chrono::steady_clock::now();
        p.pause();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(p.state() == FilePlayer::State::Paused && !out->active && ms >= 35.0 && ms < 1500.0,
              "nem fogyasztó kimenetnél a pause() időkorláttal visszatér (%.1f ms, állapot: Paused)", ms);
        p.stop();
    }

    // 3. Késleltetett saját DSP-lánc (ChainPlayerDsp, SPM EQ 16-os rang, >= 65536 keret késés): halkítás a lánc végén
    {
        ParamData pd = transparentParams();
        pd.set(kFlagEq, true);
        pd.numBands = 1;
        pd.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
        pd.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
        pd.bands[0].freq = 1000.0f;
        pd.bands[0].gainDb = 0.5f;
        pd.bands[0].q = 1.0f;
        pd.eqMode = static_cast<int32_t>(EqMode::Spm);
        pd.playerEqRank = 16;
        sanitizeParams(pd);

        auto chain = std::make_unique<ChainPlayerDsp>(pd);
        auto* out = new DspChainOutput(*chain, 256);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        CHECK(p.open(wavPath), "3. próba: megnyitás valódi késleltető ChainPlayerDsp-vel");
        chain->waitWorkerIdle(5000);

        // Előretekerjük a láncot, amíg a késleltetés beáll és a szűrt hang teljes jelszinttel megérkezik a kimenetre
        std::vector<float> blk(256 * 2);
        bool soundEmerged = false;
        for (int b = 0; b < 600; ++b) {
            waitBuffered(p, 256);
            if (!out->pullDsp(blk.data(), 256)) break;
            if (b == 2) chain->waitWorkerIdle(5000);
            float pk = 0.0f;
            for (float v : blk) pk = std::max(pk, std::fabs(v));
            if (out->dspLatencyFrames() >= 65536 && pk > 0.65f) {
                soundEmerged = true;
                break;
            }
        }
        CHECK(soundEmerged && out->dspLatencyFrames() >= 65536,
              "késleltetett lánc kimenetén megszólalt a jel (dspLatencyFrames=%llu)",
              static_cast<unsigned long long>(out->dspLatencyFrames()));

        std::mutex capMu;
        std::vector<float> dspStream;
        dspStream.reserve(sr * 2);
        std::atomic<bool> stopDspPull{false};
        std::atomic<size_t> dspBlocks{0}, silentAfterPause{0};
        const int flushesBefore = out->flushes;

        std::thread consumer([&] {
            float cb[256 * 2];
            while (!stopDspPull.load(std::memory_order_acquire)) {
                const bool ok = out->pullDsp(cb, 256);
                {
                    std::lock_guard<std::mutex> lk(capMu);
                    if (ok) {
                        dspStream.insert(dspStream.end(), cb, cb + 256 * 2);
                        dspBlocks.fetch_add(1, std::memory_order_release);
                    } else {
                        dspStream.insert(dspStream.end(), 256 * 2, 0.0f);
                        silentAfterPause.fetch_add(1, std::memory_order_release);
                    }
                }
                blockPause();
            }
        });

        CHECK(waitUntil([&] { return dspBlocks.load(std::memory_order_acquire) >= 12; }, 5000),
              "késleltetett lánc folyamatosan adja a hangot szünet előtt");
        p.pause();
        CHECK(waitUntil([&] { return silentAfterPause.load(std::memory_order_acquire) >= 3; }, 3000),
              "késleltetett lánc szünet után leállt");
        stopDspPull.store(true, std::memory_order_release);
        consumer.join();

        const float maxDspJump = maxStereoStepJump(dspStream, 0, dspStream.size() / 2);
        CHECK(p.state() == FilePlayer::State::Paused && out->flushes == flushesBefore + 1 && maxDspJump < 0.12f,
              "késleltetett DSP-lánc szünete: max kimeneti ugrás %.4f (< 0,12; láncvégi halkítás nélkül >= 0,56), ürítések +%d",
              maxDspJump, out->flushes - flushesBefore);
        p.stop();
    }

    // 4. Élő folyam (internetrádió-út, isLive() == true) késleltetett láncon: halkul és ürít
    {
        ParamData pd = transparentParams();
        pd.set(kFlagEq, true);
        pd.numBands = 1;
        pd.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
        pd.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
        pd.bands[0].freq = 1000.0f;
        pd.bands[0].gainDb = 0.5f;
        pd.bands[0].q = 1.0f;
        pd.eqMode = static_cast<int32_t>(EqMode::Spm);
        pd.playerEqRank = 16;
        sanitizeParams(pd);

        auto chain = std::make_unique<ChainPlayerDsp>(pd);
        auto* out = new DspChainOutput(*chain, 256);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        auto* rawLive = new LiveQuadratureDecoder(sr);
        CHECK(p.openStream(std::unique_ptr<AudioDecoder>(rawLive), "Teszt Rádió") && p.info().live,
              "4. próba: élő rádiófolyam megnyitva");
        chain->waitWorkerIdle(5000);

        std::vector<float> blk(256 * 2);
        bool liveSound = false;
        for (int b = 0; b < 600; ++b) {
            waitBuffered(p, 256);
            if (!out->pullDsp(blk.data(), 256)) break;
            if (b == 2) chain->waitWorkerIdle(5000);
            float pk = 0.0f;
            for (float v : blk) pk = std::max(pk, std::fabs(v));
            if (out->dspLatencyFrames() >= 65536 && pk > 0.65f) { liveSound = true; break; }
        }
        CHECK(liveSound, "élő rádiófolyam hangja megérkezett a késleltetett DSP-lánc végére");

        std::mutex capMu;
        std::vector<float> radioStream;
        std::atomic<bool> stopRadioPull{false};
        std::atomic<size_t> radioBlocks{0}, radioSilent{0};
        const int fl0 = out->flushes;
        std::thread consumer([&] {
            float cb[256 * 2];
            while (!stopRadioPull.load(std::memory_order_acquire)) {
                const bool ok = out->pullDsp(cb, 256);
                {
                    std::lock_guard<std::mutex> lk(capMu);
                    if (ok) {
                        radioStream.insert(radioStream.end(), cb, cb + 256 * 2);
                        radioBlocks.fetch_add(1, std::memory_order_release);
                    } else {
                        radioStream.insert(radioStream.end(), 256 * 2, 0.0f);
                        radioSilent.fetch_add(1, std::memory_order_release);
                    }
                }
                blockPause();
            }
        });
        CHECK(waitUntil([&] { return radioBlocks.load(std::memory_order_acquire) >= 10; }, 5000),
              "rádiófolyam folyamatosan szól a szünet előtt");
        p.pause();
        CHECK(waitUntil([&] { return radioSilent.load(std::memory_order_acquire) >= 3; }, 3000),
              "rádiófolyam szünet után néma");
        stopRadioPull.store(true, std::memory_order_release);
        consumer.join();

        const float radioJump = maxStereoStepJump(radioStream, 0, radioStream.size() / 2);
        CHECK(p.state() == FilePlayer::State::Paused && out->flushes == fl0 + 1 && radioJump < 0.12f,
              "élő rádiófolyam szünete: max ugrás %.4f (< 0,12), lánc ürítve (+%d)", radioJump, out->flushes - fl0);
        rawLive->stopSource();
        p.stop();
    }

    // 5. DoP-út: szünet és folytatás közben sosincs amplitúdó-szorzás, minden szó érvényes DoP-szó marad
    {
        constexpr uint32_t kDsd64 = 2822400;
        constexpr size_t kDopN = 8192;
        std::vector<uint8_t> leftDsd(kDopN * 2, 0x69u), rightDsd(kDopN * 2, 0x96u);
        const std::string dsfPath = tmpPath("aq_pause_dop_intact.dsf");
        writeDsfTestFile(dsfPath, kDsd64, 2, { leftDsd, rightDsd }, {});

        auto* out = new FakeOutput;
        out->settle = true;
        out->allowDop = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setDsdDop(true);
        CHECK(p.open(dsfPath) && p.isDopActive(), "5. próba: DoP fájl megnyitva");
        const size_t lead = static_cast<size_t>(p.leadInFrames());
        pullDopFrames(p, *out, lead + 256);   // az indítási csenden túl, az adatkeretekben vagyunk

        std::mutex dopMu;
        std::vector<int32_t> dopWords;
        std::atomic<bool> stopDop{false};
        std::atomic<size_t> dopPulled{0}, dopAfterResume{0};
        std::atomic<int> dopStage{0};
        std::thread consumer([&] {
            int32_t db[64 * 2];
            while (!stopDop.load(std::memory_order_acquire)) {
                if (out->pullDop(db, 64)) {
                    std::lock_guard<std::mutex> lk(dopMu);
                    dopWords.insert(dopWords.end(), db, db + 64 * 2);
                    if (dopStage.load(std::memory_order_acquire) == 0) dopPulled.fetch_add(64, std::memory_order_release);
                    else dopAfterResume.fetch_add(64, std::memory_order_release);
                }
                blockPause();
            }
        });

        CHECK(waitUntil([&] { return dopPulled.load(std::memory_order_acquire) >= 256; }, 3000),
              "DoP keretek folynak a szünet előtt");
        p.pause();
        CHECK(p.state() == FilePlayer::State::Paused, "DoP szüneteltetve");
        dopStage.store(1, std::memory_order_release);
        p.play();
        CHECK(waitUntil([&] { return dopAfterResume.load(std::memory_order_acquire) >= 256; }, 3000),
              "DoP keretek folynak a folytatás után");
        stopDop.store(true, std::memory_order_release);
        consumer.join();
        p.stop();

        bool allValidDop = !dopWords.empty();
        uint8_t prevM = 0;
        for (size_t f = 0; allValidDop && f < dopWords.size() / 2; ++f) {
            uint8_t ml = 0, mr = 0, l0 = 0, l1 = 0, r0 = 0, r1 = 0;
            dsd::unpackDopSample(dopWords[2 * f], ml, l0, l1);
            dsd::unpackDopSample(dopWords[2 * f + 1], mr, r0, r1);
            const bool markerOk = (ml == 0x05u || ml == 0xFAu) && ml == mr && (f == 0 || ml != prevM);
            const bool dataL = (l0 == 0x69u && l1 == 0x69u) || (l0 == dsd::kDsdSilenceByte && l1 == dsd::kDsdSilenceByte);
            const bool dataR = (r0 == 0x96u && r1 == 0x96u) || (r0 == dsd::kDsdSilenceByte && r1 == dsd::kDsdSilenceByte);
            if (!markerOk || !dataL || !dataR) allValidDop = false;
            prevM = ml;
        }
        CHECK(allValidDop, "DoP szünet/folytatás: minden keret érintetlen DoP szó (0x05/0xFA jelölő + eredeti DSD vagy 0xAA)");
        std::error_code ecDop;
        fs::remove(dsfPath, ecDop);
    }

    std::error_code ec;
    fs::remove(wavPath, ec);
}

/**
 * H4/b: a lánc előtti módosítás jelzője (felmintavételezés, ReplayGain, mono, és gapless szegmensváltás)
 * valódi FilePlayer + ChainPlayerDsp úton.
 */
static void testPreDspInputModified() {
    std::printf("[H4/b] Lejátszó: lánc előtti módosítás jelzője és gapless szegmenskövetés\n");
    constexpr uint32_t kSr = 44100;
    constexpr size_t kFrames = 2048;   // szegmensenként több mint 4 blokk (512 keretes blokkoknál)
    constexpr size_t kBlk = 512;

    std::vector<float> stereoSrc(kFrames * 2, 0.0f), monoSrc(kFrames, 0.0f);
    for (size_t i = 0; i < kFrames; ++i) {
        const float v = (i % 9 == 0) ? 1e-7f : static_cast<float>(0.25 * std::sin(2.0 * 3.14159265358979323846 * 440.0 * i / kSr));
        stereoSrc[2 * i] = v;
        stereoSrc[2 * i + 1] = -v;
        monoSrc[i] = v;
    }
    const std::string wavStereoA = tmpPath("aq_h4b_stereo_a.wav");
    const std::string wavStereoB = tmpPath("aq_h4b_stereo_b.wav");
    const std::string wavMono = tmpPath("aq_h4b_mono.wav");
    const std::string mp3Rg = tmpPath("aq_h4b_rg.mp3");
    writeWavFloat(wavStereoA, kSr, 2, stereoSrc);
    writeWavFloat(wavStereoB, kSr, 2, stereoSrc);
    writeWavFloat(wavMono, kSr, 1, monoSrc);
    {
        const std::vector<uint8_t> tag = id3Tag23({ id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_GAIN", "-6.00 dB")),
                                                    id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_PEAK", "0.500000")) });
        std::vector<uint8_t> mp3 = readFile(kData + "/player_stereo44.mp3");
        std::vector<uint8_t> tagged = tag;
        tagged.insert(tagged.end(), mp3.begin(), mp3.end());
        std::ofstream f(mp3Rg, std::ios::binary);
        f.write(reinterpret_cast<const char*>(tagged.data()), static_cast<std::streamsize>(tagged.size()));
    }

    auto makeBestTransparent = []() {
        ParamData pd = transparentParams();
        liveq::applyTier(pd, liveq::kTierBest);
        pd.ditherBits = 16;
        sanitizeParams(pd);
        return pd;
    };

    // 1. Érintetlen 44,1 kHz sztereó WAV + átlátszó Legjobb lánc -> inputModified=false, bitpontos
    {
        const ParamData pd = makeBestTransparent();
        auto dsp = std::make_unique<ChainPlayerDsp>(pd);
        auto* out = new DspChainOutput(*dsp, kBlk);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setInputModifiedSink(
            [](void* ctx, bool m) noexcept { static_cast<ChainPlayerDsp*>(ctx)->setInputModified(m); },
            dsp.get());
        std::string err;
        CHECK(p.open(wavStereoA, &err), "H4/b érintetlen WAV megnyitva");
        waitBuffered(p, kBlk * 2);
        std::vector<float> buf(kBlk * 2);
        // Az 1. blokkban lefut a ChainPlayerDsp::prepare() 5 ms-os (221 mintás) flushRT felúsztatása;
        // a 2. blokktól az érintetlen sztereó WAV bitre azonos (szub-LSB mintákkal együtt).
        CHECK(out->pullDsp(buf.data(), kBlk), "H4/b érintetlen bemelegítő blokk kiolvasva");
        CHECK(out->pullDsp(buf.data(), kBlk), "H4/b érintetlen blokk kiolvasva");
        CHECK(!p.isInputModifiedBeforeDsp(), "H4/b érintetlen sztereó WAV: isInputModifiedBeforeDsp == false");
        CHECK(std::memcmp(buf.data(), stereoSrc.data() + kBlk * 2, kBlk * 2 * sizeof(float)) == 0,
              "H4/b érintetlen sztereó WAV + Legjobb átlátszó lánc: bitre azonos (szub-LSB is)");
        p.stop();
    }

    // 2. Felmintavételezés (44,1 -> 88,2 kHz) + átlátszó Legjobb lánc (16 bites dither) -> true és dither fut
    {
        const std::string wavSil = tmpPath("aq_h4b_sil.wav");
        writeWavFloat(wavSil, kSr, 2, std::vector<float>(kFrames * 2, 0.0f));
        const ParamData pd = makeBestTransparent();
        auto dsp = std::make_unique<ChainPlayerDsp>(pd);
        auto* out = new DspChainOutput(*dsp, kBlk);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setInputModifiedSink(
            [](void* ctx, bool m) noexcept { static_cast<ChainPlayerDsp*>(ctx)->setInputModified(m); },
            dsp.get());
        audioopt::AudioOptions opts;
        opts.upsampleRule = audioopt::UpsampleRule::Double;
        p.setUpsampleOptions(opts);
        // 16 bites eszköz a kimeneten, hogy a dither RMS-e tisztán látszódjon
        std::string err;
        CHECK(p.open(wavSil, &err) && p.isUpsampleActive() && out->rate == 88200,
              "H4/b felmintavételezés aktív (44,1 -> 88,2 kHz)");
        dsp->prepare(88200, kBlk, 16);
        std::vector<float> buf(kBlk * 2);
        bool sawMod = false;
        double maxRms = 0.0;
        for (int b = 0; b < 6; ++b) {
            waitBuffered(p, kBlk);
            if (!out->pullDsp(buf.data(), kBlk)) break;
            if (p.isInputModifiedBeforeDsp()) sawMod = true;
            double e = 0.0;
            for (float v : buf) e += double(v) * v;
            maxRms = std::max(maxRms, std::sqrt(e / buf.size()));
        }
        CHECK(sawMod && maxRms > 0.2 / 32768.0,
              "H4/b felmintavételezés + átlátszó lánc: jelző true és dither fut (maxRMS=%.2e)", maxRms);
        p.stop();
        std::error_code ec;
        fs::remove(wavSil, ec);
    }

    // 3. ReplayGain != 0 dB -> true
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setReplayGain(1, 0.0f, true);
        std::string err;
        CHECK(p.open(mp3Rg, &err), "H4/b ReplayGain MP3 megnyitva");
        waitBuffered(p, kBlk);
        std::vector<float> buf(kBlk * 2);
        out->pull(buf.data(), kBlk);
        CHECK(p.isInputModifiedBeforeDsp(), "H4/b ReplayGain != 0 dB: isInputModifiedBeforeDsp == true");
        p.stop();
    }

    // 4. Mono WAV -> true
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        std::string err;
        CHECK(p.open(wavMono, &err), "H4/b mono WAV megnyitva");
        waitBuffered(p, kBlk);
        std::vector<float> buf(kBlk * 2);
        out->pull(buf.data(), kBlk);
        CHECK(p.isInputModifiedBeforeDsp(), "H4/b mono WAV: isInputModifiedBeforeDsp == true");
        p.stop();
    }

    // 5. Gapless: átlátszó sztereó (A) -> mono -> átlátszó sztereó (B) ugyanazon a hangfolyamon
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setNextProvider([&](uint64_t afterToken, std::string& path, uint64_t& token) -> bool {
            if (afterToken == 1) { path = wavMono; token = 2; return true; }
            if (afterToken == 2) { path = wavStereoB; token = 3; return true; }
            return false;
        });
        std::string err;
        CHECK(p.open(wavStereoA, &err, 1), "H4/b gapless indítva (A -> mono -> B)");
        std::vector<bool> flags;
        std::vector<float> buf(kBlk * 2);
        for (int b = 0; b < 14; ++b) {
            waitBuffered(p, kBlk);
            out->pull(buf.data(), kBlk);
            if (b < 12) flags.push_back(p.isInputModifiedBeforeDsp());
        }
        // A: 0..2047 keret (blokk 0..3 -> false); mono: 2048..4095 (blokk 4..7 -> true); B: 4096..6143 (blokk 8..11 -> false)
        const bool segA = flags.size() >= 12 && !flags[0] && !flags[1] && !flags[2] && !flags[3];
        const bool segM = flags.size() >= 12 && flags[4] && flags[5] && flags[6] && flags[7];
        const bool segB = flags.size() >= 12 && !flags[8] && !flags[9] && !flags[10] && !flags[11];
        CHECK(segA && segM && segB,
              "H4/b gapless szegmenskövetés: A=%d%d%d%d mono=%d%d%d%d B=%d%d%d%d",
              (int)flags[0], (int)flags[1], (int)flags[2], (int)flags[3],
              (int)flags[4], (int)flags[5], (int)flags[6], (int)flags[7],
              (int)flags[8], (int)flags[9], (int)flags[10], (int)flags[11]);
        p.stop();
    }

    // 6. Új szám jelzése (Kompresszor): megnyitáskor és folyamatos továbblépéskor a szám első blokkjában, tekeréskor nem
    for (const bool up : { false, true }) {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        if (up) {
            audioopt::AudioOptions opts;
            opts.upsampleRule = audioopt::UpsampleRule::Double;
            p.setUpsampleOptions(opts);
        }
        std::atomic<int> starts{0};
        p.setTrackStartSink([](void* c) noexcept { static_cast<std::atomic<int>*>(c)->fetch_add(1); }, &starts);
        p.setNextProvider([&](uint64_t afterToken, std::string& path, uint64_t& token) -> bool {
            if (afterToken != 1) return false;
            path = wavStereoB;
            token = 2;
            return true;
        });
        std::string err;
        CHECK(p.open(wavStereoA, &err, 1) && starts == 0, "Új szám jelzése (%s): megnyitva, lejátszás előtt nincs jelzés", up ? "felmintavételezve" : "eredeti rátán");
        const size_t blocks = up ? 16 : 8;   // két szám, számonként 2048 forráskeret
        std::string seen;
        std::vector<float> buf(kBlk * 2);
        for (size_t b = 0; b < blocks; ++b) {
            waitBuffered(p, kBlk);
            const int was = starts;
            out->pull(buf.data(), kBlk);
            seen += starts > was ? '1' : '0';
        }
        // A 2. szám a szűrő késleltetésével odébb kezdődik: felmintavételezve legfeljebb a rákövetkező blokkokban
        const size_t second = seen.find('1', 1);
        CHECK(starts == 2 && seen[0] == '1' && (up ? second >= 8 && second <= 15 : second == 4), "Új szám jelzése: %s", seen.c_str());
        p.seek(0.0);
        waitBuffered(p, kBlk);
        out->pull(buf.data(), kBlk);
        CHECK(starts == 2, "Új szám jelzése: a tekerés nem új szám");
        CHECK(p.open(wavStereoB, &err, 3), "Új szám jelzése: kézi váltás");
        waitBuffered(p, kBlk);
        out->pull(buf.data(), kBlk);
        CHECK(starts == 3, "Új szám jelzése: a kézi váltás az első blokkban jelez");
        p.stop();
    }

    std::error_code ec;
    fs::remove(wavStereoA, ec);
    fs::remove(wavStereoB, ec);
    fs::remove(wavMono, ec);
    fs::remove(mp3Rg, ec);
}

// T4 (lejátszó): a szám vége nem vész el 30000 és 256 tapnál, 44,1 -> 88,2 / 352,8 / 96 kHz, seek() után is
static void testUpsampleTapsDraining() {
    std::printf("\n[T4-PLAYER] Szűrőhossz (upsampleTaps) lejátszó draining + seek teszt\n");
    const uint32_t srcRate = 44100;
    const size_t totalInFrames = srcRate * 2; // 2,0 s folyamatos 1 kHz szinusz
    std::vector<int16_t> pcm16(totalInFrames * 2);
    for (size_t i = 0; i < totalInFrames; ++i) {
        const float v = static_cast<float>(0.5 * std::sin(2.0 * kPi * 1000.0 * i / srcRate));
        const int16_t s = static_cast<int16_t>(std::clamp(std::round(v * 32767.0f), -32768.0f, 32767.0f));
        pcm16[2 * i] = pcm16[2 * i + 1] = s;
    }
    const std::string wavPath = tmpPath("aq_taps_drain_44k.wav");
    writeWavPcm16(wavPath, srcRate, 2, pcm16);

    auto measureTailRms = [](const std::vector<float>& audio, uint32_t dstRate) {
        const size_t frames = audio.size() / 2;
        // Az utolsó nem-nulla minta megkeresése (a lejátszó vége utáni csendes olvasások figyelmen kívül hagyása)
        size_t endFrame = frames;
        while (endFrame > 0 && std::abs(audio[2 * (endFrame - 1)]) < 1e-4f) --endFrame;
        const size_t tail = dstRate / 20; // 50 ms
        if (endFrame < tail) return std::pair<size_t, double>{ endFrame, 0.0 };
        double acc = 0.0;
        for (size_t i = endFrame - tail; i < endFrame; ++i) {
            acc += static_cast<double>(audio[2 * i]) * audio[2 * i];
        }
        return std::pair<size_t, double>{ endFrame, std::sqrt(acc / static_cast<double>(tail)) };
    };

    struct HiRateFakeOutput : FakeOutput {
        std::vector<uint32_t> supportedRates() const override {
            return { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
        }
    };

    const uint32_t dstRates[3] = { 88200, 352800, 96000 };
    for (uint32_t dstRate : dstRates) {
        for (int taps : { 256, 30000 }) {
            for (bool doSeek : { false, true }) {
                auto* out = new HiRateFakeOutput;
                FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };

                audioopt::AudioOptions opts;
                opts.upsampleRule = audioopt::UpsampleRule::Custom;
                opts.upsampleCustom[srcRate] = dstRate;
                opts.upsampleEngine = 1; // FFT64
                opts.upsamplePrecision = 28;
                opts.upsamplePhase = 25.0;
                opts.upsamplePassbandEnd = 0.95;
                opts.upsampleHeadroomDb = 0.0f;
                opts.upsampleTaps = taps;
                audioopt::sanitize(opts);
                p.setUpsampleOptions(opts);
                p.setUpsample(true);

                std::string err;
                const bool opened = p.open(wavPath, &err);
                CHECK(opened && out->rate == dstRate,
                      "T4-P (44,1->%u, taps=%d, seek=%d): megnyitva %u Hz-en",
                      dstRate, taps, doSeek ? 1 : 0, out->rate);
                if (!opened) continue;

                if (doSeek) {
                    p.seek(1.0); // ugrás a felére (1,0 s marad)
                }

                // Kiolvasás a lejátszás végéig (waitBuffered + pull 512-es blokkokban)
                std::vector<float> all;
                const double expectedSec = doSeek ? 1.0 : 2.0;
                const size_t maxPullFrames = static_cast<size_t>(dstRate * (expectedSec + 1.0));
                std::vector<float> blk(512 * 2);
                auto t0 = std::chrono::steady_clock::now();
                while (all.size() / 2 < maxPullFrames) {
                    waitBuffered(p, 512);
                    if (!out->pull(blk.data(), 512)) break;
                    all.insert(all.end(), blk.begin(), blk.end());
                    if (p.decodeAtEnd() && p.bufferedFrames() == 0) {
                        // Még néhány blokk a csatorna-ürítéshez / EOF észleléshez
                        for (int k = 0; k < 4; ++k) {
                            if (!out->pull(blk.data(), 512)) break;
                            all.insert(all.end(), blk.begin(), blk.end());
                        }
                        break;
                    }
                    if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(10)) break;
                }
                p.stop();

                const auto [endFrame, tailRms] = measureTailRms(all, dstRate);
                const size_t expFrames = static_cast<size_t>(std::llround(expectedSec * dstRate));
                const bool lenOk = endFrame + dstRate / 10 >= expFrames && endFrame <= expFrames + dstRate / 10;
                CHECK(lenOk && tailRms > 0.20,
                      "T4-P (44,1->%u, taps=%d, seek=%d): hang vége=%zu (~%zu), utolsó 50 ms RMS=%.3f (>0,20)",
                      dstRate, taps, doSeek ? 1 : 0, endFrame, expFrames, tailRms);
            }
        }
    }

    std::error_code ec;
    fs::remove(wavPath, ec);
}

// ---------------------------------------------------------------- a következő szám átmásolása előre

/** Saját XDG_RUNTIME_DIR a tesztnek: a másolatok ne a gép valódi mappájába kerüljenek (párhuzamos futások, élő motor). */
struct ScopedXdgRuntime {
    bool hadOrig = false;
    std::string orig;
    static void set(const std::string& v, bool on) {
#ifdef _WIN32
        _putenv_s("XDG_RUNTIME_DIR", on ? v.c_str() : "");
#else
        if (on) setenv("XDG_RUNTIME_DIR", v.c_str(), 1);
        else unsetenv("XDG_RUNTIME_DIR");
#endif
    }
    explicit ScopedXdgRuntime(const fs::path& dir) {
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (const char* cur = std::getenv("XDG_RUNTIME_DIR")) { hadOrig = true; orig = cur; }
        set(dir.string(), true);
    }
    ~ScopedXdgRuntime() { set(orig, hadOrig); }
};

/** Állapotra vár (nem fix ideig). */
template <class F>
static bool waitFor(F cond, int maxMs = 10000) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxMs);
    while (!cond()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

/** Valós idejű kimenet: 10 ms-onként 10 ms hang, saját szálon (mint egy hangkártya). */
class RealtimePull {
public:
    RealtimePull(FakeOutput& o, uint32_t sr) : th_([this, &o, sr] {
        std::vector<float> blk(sr / 100 * 2);
        auto next = std::chrono::steady_clock::now();
        while (!quit_.load()) {
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
            if (o.pull(blk.data(), blk.size() / 2)) audio.insert(audio.end(), blk.begin(), blk.end());
        }
    }) {}
    ~RealtimePull() { join(); }
    void join() { quit_ = true; if (th_.joinable()) th_.join(); }
    std::vector<float> audio;   // join() után olvasható

private:
    std::atomic<bool> quit_{false};
    std::thread th_;
};

static std::vector<float> noiseTrack(uint32_t sr, double sec, uint32_t seed) {
    std::vector<float> x(static_cast<size_t>(sr * sec) * 2);
    uint32_t s = seed * 2654435761u + 1u;
    for (float& v : x) { s = s * 1664525u + 1013904223u; v = static_cast<float>(static_cast<int32_t>(s)) / 4294967296.0f; }
    return x;
}

/** A memóriába töltés próbái közben a tényleges fájlolvasások: lassított vagy felpörgő forrás, és számlálás. */
struct SourceSim {
    double bytesPerSec = 0.0;               // 0: nincs lassítás
    std::string sleepy;                     // ennek a fájlnak az első olvasása előtt a „lemez” felpörög
    int spinUpMs = 0;
    std::atomic<bool> spun{false};
    std::atomic<uint64_t> bytes{0};         // az összes ténylegesen olvasott bájt
    std::atomic<int> reads{0};

    /** A ténylegesen elért sebesség (bájt / s), a várakozásokból mérve; a lejátszó munkája nem számít bele. */
    double achieved() {
        std::lock_guard<std::mutex> l(m_);
        return spent_ > 0.0 ? static_cast<double>(paced_) / spent_ : 0.0;
    }

    preload::Options options() {
        preload::Options o;
        // A gép pillanatnyi memóriája a próbát nem befolyásolhatja
        o.memory = [] { return preload::MemoryInfo{ 16ull << 30, 12ull << 30 }; };
        o.onFileRead = [this](const std::string& path, uint64_t, size_t n) {
            ++reads;
            bytes += n;
            if (!sleepy.empty() && path == sleepy && !spun.exchange(true)) std::this_thread::sleep_for(std::chrono::milliseconds(spinUpMs));
            if (bytesPerSec > 0.0) pace(n);
        };
        return o;
    }

private:
    /**
     * A lassú forrás várakozása. Egy virtuális gépen (GitHub, macOS) az alvás rendre több tíz ms-mal túlnyúlik, és olvasásonként
     * összeadva a forrás a valós idejűnél is lassabb lenne; ezért a túlalvást a következő olvasások várakozása ledolgozza.
     */
    void pace(size_t n) {
        double wait = static_cast<double>(n) / bytesPerSec;
        {
            std::lock_guard<std::mutex> l(m_);
            const double back = std::min(wait, late_);
            wait -= back;
            late_ -= back;
        }
        const auto t = std::chrono::steady_clock::now();
        if (wait > 0.0) std::this_thread::sleep_for(std::chrono::duration<double>(wait));
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        std::lock_guard<std::mutex> l(m_);
        late_ += std::max(0.0, took - wait);
        spent_ += took;
        paced_ += n;
    }
    std::mutex m_;
    double late_ = 0.0, spent_ = 0.0;   // s: a még le nem dolgozott túlalvás, és az összes várakozás
    uint64_t paced_ = 0;
};

static double msSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

static bool plHas(const FilePlayer& p, const char* state, const char* reason) {
    const std::string j = p.preloadJson();
    return j.find(std::string("\"state\":\"") + state + "\"") != std::string::npos &&
           j.find(std::string("\"reason\":\"") + reason + "\"") != std::string::npos;
}

/** Egymás utáni fájlok a lejátszónak (jel: 1, 2, …); a sor futás közben átírható. */
struct Chain {
    std::mutex m;
    std::vector<std::string> files;
    bool next(uint64_t after, std::string& path) {
        std::lock_guard<std::mutex> l(m);
        if (after == 0 || after >= files.size()) return false;
        path = files[after];
        return true;
    }
    void set(size_t i, const std::string& f) { std::lock_guard<std::mutex> l(m); files[i] = f; }
    void attach(FilePlayer& p) {
        p.setNextProvider([this](uint64_t after, std::string& path, uint64_t& token) { token = after + 1; return next(after, path); });
        p.setPreloadProvider([this](uint64_t after, std::string& path) { return next(after, path); });
    }
};

static void testPreloadSlowSource() {
    std::printf("[PL1] Lassú forrás (800 kB/s): kihagyás, vezérlés, indulás a betöltés közben\n");
    const uint32_t sr = 48000;
    const std::vector<float> a = noiseTrack(sr, 3.0, 1), b = noiseTrack(sr, 2.0, 2);
    const std::string pa = tmpPath("aq_pl_a.wav"), pb = tmpPath("aq_pl_b.wav");
    writeWavFloat(pa, sr, 2, a);
    writeWavFloat(pb, sr, 2, b);
    for (int run = 0; run < 2; ++run) {   // 0: végighallgatva; 1: szünet a betöltés közben
        SourceSim src;
        src.bytesPerSec = 800e3;
        Chain q;
        q.files = { pa, pb };
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(src.options());
        p.setPreload(true);
        q.attach(p);
        const auto tOpen = std::chrono::steady_clock::now();
        CHECK(p.open(pa, nullptr, 1), "az első szám megnyílt");
        const double openMs = msSince(tOpen);
        CHECK(plHas(p, "loading", ""), "indulás után még töltődik: %s", p.preloadJson().c_str());
        double worstPoll = 0.0, pauseMs = 0.0;
        RealtimePull rt(*out, sr);
        const auto t0 = std::chrono::steady_clock::now();
        bool paused = false;
        const bool ended = waitFor([&] {
            const auto t = std::chrono::steady_clock::now();
            (void)p.position();                    // az állapotüzenet is ezt a zárat veszi
            (void)p.preloadJson();
            worstPoll = std::max(worstPoll, msSince(t));
            if (run == 1 && !paused && msSince(t0) >= 1500.0) {
                const auto tp = std::chrono::steady_clock::now();
                p.pause();
                pauseMs = msSince(tp);
                paused = true;
                p.play();
            }
            return p.state() == FilePlayer::State::Ended;
        }, 20000);
        rt.join();
        const uint64_t und = p.underruns();
        const double rate = src.achieved(), minRate = 1.5 * sr * 8;   // a hang 384 kB/s-ot kér
        std::printf("  [mérés] %s: megnyitás %.0f ms, kihagyott blokk %llu (10 ms-os), leghosszabb állapotlekérdezés %.0f ms, szünet %.0f ms, a forrás elért sebessége %.0f kB/s\n",
                    run ? "szünettel" : "végig", openMs, static_cast<unsigned long long>(und), worstPoll, pauseMs, rate / 1000.0);
        CHECK(ended, "a két szám végigment");
        if (rate < minRate) {   // a forrást a gép lassította le, a kihagyás itt nem a lejátszóról szólna
            ++g_skip;
            std::printf("  [KIMARAD] a gép túl lassú: a forrás %.0f kB/s, a méréshez legalább %.0f kB/s kell\n", rate / 1000.0, minRate / 1000.0);
            return;
        }
        CHECK(und == 0, "a számváltás alatt nincs kihagyás (%llu)", static_cast<unsigned long long>(und));
        if (run == 0) {
            std::vector<float> want = a;
            want.insert(want.end(), b.begin(), b.end());
            CHECK(rt.audio.size() >= want.size() && std::equal(want.begin(), want.end(), rt.audio.begin()),
                  "a két szám bitre pontosan, hézag nélkül szólt egymás után");
        } else {
            CHECK(paused && pauseMs < 700.0 && worstPoll < 700.0, "a betöltés közben a szünet és az állapot is válaszol");
        }
        // A dekóder és a betöltő szál osztozik a beolvasott részeken. Kivétel az induló szám eleje (a gyűrű első 1 s-a): azt a dekóder még
        // közvetlenül olvassa, hogy az indítás ne várjon a memória lefoglalására
        CHECK(src.bytes.load() < fs::file_size(pa) + fs::file_size(pb) + sr * 8 * 2, "az induló szám elején kívül minden rész egyszer jött a lemezről (%llu bájt)",
              static_cast<unsigned long long>(src.bytes.load()));
    }
}

/** A lemez a mostani szám alatt leállt, és a következő szám első olvasása előtt 2,5 s-ig pörög fel. */
static void testPreloadSpinUp() {
    std::printf("[PL7] Felpörgő lemez a számváltáskor: az idejében betöltött következő szám nem hagy ki\n");
    const uint32_t sr = 96000;
    const std::vector<float> a = noiseTrack(sr, 5.0, 71), b = noiseTrack(sr, 24.0, 72);   // b: 17,6 MB, a fejnél (16 MB) nagyobb
    const std::string pa = tmpPath("aq_pl7_a.wav"), pb = tmpPath("aq_pl7_b.wav");
    writeWavFloat(pa, sr, 2, a);
    writeWavFloat(pb, sr, 2, b);
    const char* names[] = { "betöltés nélkül", "az egész befér", "csak az eleje fér be" };
    for (int run = 0; run < 3; ++run) {
        SourceSim src;
        src.sleepy = pb;
        src.spinUpMs = 2500;
        preload::Options o = src.options();
        if (run == 2) o.maxBytes = 10u << 20;      // a.wav (3,7 MB) befér, b.wav nem
        Chain q;
        q.files = { pa, pb };
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(o);
        p.setPreload(run > 0);
        q.attach(p);
        if (run == 0) {   // a mai út: a dekóder maga nyitja meg a fájlt a váltás előtt kb. 1 s-mal, és vár a lemezre
            p.setNextProvider([&](uint64_t after, std::string& path, uint64_t& token) {
                if (after != 1) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(2500));
                path = pb;
                token = 2;
                return true;
            });
        }
        CHECK(p.open(pa, nullptr, 1), "%s: megnyílt", names[run]);
        RealtimePull rt(*out, sr);
        const bool inB = waitFor([&] { return p.currentToken() == 2 && p.position() > 1.0; }, 20000);
        const std::string j = p.preloadJson();
        rt.join();
        const uint64_t und = p.underruns();
        std::printf("  [mérés] %s: kihagyott blokk %llu, állapot %s\n", names[run], static_cast<unsigned long long>(und), j.c_str());
        if (run == 0) {
            CHECK(inB && und > 0, "%s: a felpörgés kihagyást okoz (a próba valóban ezt méri)", names[run]);
            continue;
        }
        CHECK(inB && und == 0, "%s: nincs kihagyás (%llu)", names[run], static_cast<unsigned long long>(und));
        CHECK(run == 1 ? j.find("\"memory\"") != std::string::npos : j.find("\"skipped\",\"reason\":\"too_big\"") != std::string::npos,
              "%s: az állapot igaz (%s)", names[run], j.c_str());
        std::vector<float> want = a;
        want.insert(want.end(), b.begin(), b.begin() + sr);
        CHECK(rt.audio.size() >= want.size() && std::equal(want.begin(), want.end(), rt.audio.begin()), "%s: bitre pontos, hézag nélkül", names[run]);
        p.stop();
    }
}

/** Betöltés és felmintavételezés közben az állapotüzenet összeállítása a lejátszó zárjára vár. */
static void testPreloadUpsampleStatus() {
    std::printf("[PL6] Betöltés és felmintavételezés (44,1 -> 352,8 kHz, Referencia), hosszú következő szám: az állapot válaszideje\n");
    const uint32_t sr = 44100;
    const std::string pa = tmpPath("aq_pl6_a.wav"), pb = tmpPath("aq_pl6_b.wav");
    writeWavFloat(pa, sr, 2, noiseTrack(sr, 5.0, 61));
    writeWavFloat(pb, sr, 2, noiseTrack(sr, 60.0, 62));
    struct Out352 : FakeOutput {
        std::vector<uint32_t> supportedRates() const override { return { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 }; }
    };
    auto* out = new Out352;
    SourceSim src;
    src.bytesPerSec = 5e6;
    Chain q;
    q.files = { pa, pb };
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    audioopt::AudioOptions o;
    o.upsampleRule = audioopt::UpsampleRule::PowerOfTwo;
    o.upsamplePreset = audioopt::kUpsamplePresetReference;
    p.setUpsampleOptions(o);
    p.setPreloadOptions(src.options());
    p.setPreload(true);
    q.attach(p);
    CHECK(p.open(pa, nullptr, 1) && out->rate == 352800, "az első szám felmintavételezve szól (%u Hz)", out->rate);
    RealtimePull rt(*out, out->rate);
    double worst = 0.0;
    const bool inB = waitFor([&] {   // a status ugyanezeket kérdezi: mindegyik a lejátszó zárját veszi
        const auto t = std::chrono::steady_clock::now();
        const double pos = p.position();
        (void)p.info(); (void)p.streamRate(); (void)p.upsampleReason(); (void)p.upsampleDelayMs(); (void)p.preloadJson();
        worst = std::max(worst, msSince(t));
        return p.currentToken() == 2 && pos > 3.0;
    }, 30000);
    rt.join();
    std::printf("  [mérés] a leghosszabb állapotlekérdezés %.0f ms, kihagyott blokk %llu\n", worst, static_cast<unsigned long long>(p.underruns()));
    CHECK(inB, "a hosszú második szám szól");
    CHECK(worst < 1000.0, "az állapot a betöltés és a számváltás alatt is válaszol (%.0f ms)", worst);
    p.stop();
}

/** Minden dekóder: ugyanaz a kimenet a fájlból, töltődő és teljesen betöltött memóriából; tekerés is. */
static void testPreloadDecoders() {
    std::printf("[PL8] Dekóderek a memóriából: bitre ugyanaz, mint a fájlból (folyamatos olvasás és tekerés)\n");
    std::vector<std::string> files;
    for (const char* f : { "player_stereo44.flac", "player_mono48.flac", "player_stereo44.ogg", "player_stereo44.mp3", "player_stereo44.m4a",
                           "player_stereo44.aac", "player_stereo48.opus", "player_stereo44.wv" })
        files.push_back(kData + "/" + f);
    files.push_back(tmpPath("aq_pl8.wav"));
    writeWavFloat(files.back(), 48000, 2, noiseTrack(48000, 1.0, 81));
    std::vector<std::vector<uint8_t>> ch(2, std::vector<uint8_t>(4096 * 60));
    for (size_t i = 0; i < ch[0].size(); ++i) { ch[0][i] = static_cast<uint8_t>(i * 37u + 11u); ch[1][i] = static_cast<uint8_t>(i * 73u + 5u); }
    files.push_back(tmpPath("aq_pl8.dsf"));
    writeDsfTestFile(files.back(), 2822400, 2, ch, {});
    for (const std::string& f : files) {
        const std::string name = f.substr(f.find_last_of("/\\") + 1);
        auto ref = openDecoder(f);
        if (!ref) { CHECK(false, "%s: nem nyitható", name.c_str()); continue; }
        const std::vector<float> want = decodeAll(*ref);
        for (int full = 0; full < 2; ++full) {   // 0: a dekóder maga kéri a blokkokat; 1: előbb minden bent van
            SourceSim src;
            auto mem = std::make_shared<preload::TrackMemory>(f, fs::file_size(f), std::make_shared<preload::Budget>(), src.options());
            CHECK(mem->grant(), "%s: van hely", name.c_str());
            if (full) mem->load({});
            const int before = src.reads.load();
            auto d = openDecoder(f, nullptr, false, mem);
            if (!d) { CHECK(false, "%s: a memóriából nem nyitható (%d)", name.c_str(), full); continue; }
            const std::vector<float> got = decodeAll(*d);
            bool same = got == want && d->tags().title == ref->tags().title && d->tags().art == ref->tags().art && d->totalFrames() == ref->totalFrames();
            const uint64_t at = d->totalFrames() / 3;
            std::vector<float> x(2048 * d->channels()), y(x.size());
            const size_t nx = d->seek(at) ? d->read(x.data(), 2048) : 0, ny = ref->seek(at) ? ref->read(y.data(), 2048) : 0;
            same = same && nx == ny && nx > 0 && x == y;
            CHECK(same && !want.empty(), "%s (%s): azonos kimenet és tekerés, %zu minta", name.c_str(), full ? "betöltve" : "töltődve", got.size());
            if (full) CHECK(mem->complete() && src.reads.load() == before, "%s: betöltve a fájlt többé nem olvassa", name.c_str());
        }
    }
}

static void testPreloadBitExact() {
    std::printf("[PL2] A memóriából és anélkül bitre azonos kimenet (PCM hézagmentesen, DoP, tekerés); a fájl betöltés után nem kell\n");
    const uint32_t sr = 48000;
    std::vector<std::string> files;
    std::vector<float> want;
    for (uint32_t k = 0; k < 3; ++k) {
        const std::vector<float> x = noiseTrack(sr, 1.5, 10 + k);
        files.push_back(tmpPath(("aq_pl_seq" + std::to_string(k) + ".wav").c_str()));
        writeWavFloat(files.back(), sr, 2, x);
        want.insert(want.end(), x.begin(), x.end());
    }
    std::vector<float> got[2];
    for (int on = 0; on < 2; ++on) {
        SourceSim src;
        Chain c;
        c.files = files;
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(src.options());
        p.setPreload(on == 1);
        c.attach(p);
        p.open(files[0], nullptr, 1);
        if (on) CHECK(waitFor([&] { return plHas(p, "memory", ""); }), "az elsőként indított szám is a memóriába kerül");
        size_t inMemory = 0;
        for (size_t k = 0; k < 3; ++k) {
            const bool ready = on && k < 2 ? waitFor([&] { return p.preloadReady(files[k + 1]); }) : true;
            CHECK(ready, "%s: a %zu. szám alatt a következő betöltődött", on ? "be" : "ki", k + 1);
            if (on && k < 2) fs::rename(files[k + 1], files[k + 1] + ".el");   // a betöltött szám fájlja eltűnik (lehúzott lemez, NAS)
            for (int half = 0; half < 2; ++half) {
                const std::vector<float> x = pullFrames(p, *out, static_cast<size_t>(sr * 0.75));
                got[on].insert(got[on].end(), x.begin(), x.end());
                if (half == 0 && plHas(p, "memory", "")) ++inMemory;
            }
        }
        CHECK(inMemory == (on ? 3u : 0u) && out->opens.load() == 1 && plHas(p, on ? "memory" : "off", ""), "%s: %zu szám szólt a memóriából, egyetlen hangfolyamon",
              on ? "be" : "ki", inMemory);
        if (on) {
            p.seek(0.25);   // tekerés a memóriából szóló számban (a fájlja már nincs meg)
            const std::vector<float> x = pullFrames(p, *out, 4096);
            const size_t at = (static_cast<size_t>(sr * 1.5) * 2 + sr / 4) * 2;
            CHECK(x.size() == 8192 && std::equal(x.begin(), x.end(), want.begin() + static_cast<std::ptrdiff_t>(at)),
                  "tekerés a memóriából szóló számban: bitre pontos");
            for (size_t k = 1; k < 3; ++k) fs::rename(files[k] + ".el", files[k]);
        }
        p.stop();
    }
    CHECK(got[0] == want && got[1] == want, "PCM: a kimenet be- és kikapcsolva is bitre a három fájl, hézag nélkül");

    // DoP: két DSF egymás után
    constexpr uint32_t kDsd64 = 2822400;
    std::vector<std::string> dsf;
    for (uint32_t k = 0; k < 2; ++k) {
        std::vector<std::vector<uint8_t>> ch(2, std::vector<uint8_t>(4096 * 172));
        for (size_t i = 0; i < ch[0].size(); ++i) {
            ch[0][i] = static_cast<uint8_t>(i * (37u + k) + 11u);
            ch[1][i] = static_cast<uint8_t>(i * (73u + k) + 5u);
        }
        dsf.push_back(tmpPath(("aq_pl_dop" + std::to_string(k) + ".dsf").c_str()));
        writeDsfTestFile(dsf.back(), kDsd64, 2, ch, {});
    }
    std::vector<int32_t> dop[2];
    for (int on = 0; on < 2; ++on) {
        SourceSim src;
        Chain c;
        c.files = dsf;
        auto* out = new FakeOutput;
        out->allowDop = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setDsdDop(true);
        p.setPreloadOptions(src.options());
        p.setPreload(on == 1);
        c.attach(p);
        p.open(dsf[0], nullptr, 1);
        const size_t per = 4096 * 86;   // DoP-keret számonként (2 s, a gyűrű 1 s)
        if (on) CHECK(waitFor([&] { return p.preloadReady(dsf[1]); }), "DoP: a következő szám betöltődött");
        dop[on] = pullDopFrames(p, *out, per + per / 2);
        CHECK(p.isDopActive() && plHas(p, on ? "memory" : "off", ""), "DoP %s: a második szám állapota %s", on ? "be" : "ki", p.preloadJson().c_str());
        const std::vector<int32_t> rest = pullDopFrames(p, *out, per / 2);
        dop[on].insert(dop[on].end(), rest.begin(), rest.end());
    }
    CHECK(dop[0].size() == 4096u * 86 * 2 * 2 && dop[0] == dop[1], "DoP: a kimenet be- és kikapcsolva bitre azonos (%zu szó)", dop[0].size());
}

static void testPreloadInterrupt() {
    std::printf("[PL3] Sormódosítás, tekerés, leállítás és kilépés betöltés közben\n");
    const uint32_t sr = 48000;
    const std::vector<float> a = noiseTrack(sr, 3.0, 21), b = noiseTrack(sr, 2.0, 22), c = noiseTrack(sr, 2.0, 23);
    const std::string pa = tmpPath("aq_pl_i_a.wav"), pb = tmpPath("aq_pl_i_b.wav"), pc = tmpPath("aq_pl_i_c.wav");
    writeWavFloat(pa, sr, 2, a);
    writeWavFloat(pb, sr, 2, b);
    writeWavFloat(pc, sr, 2, c);
    /** Az adagok közt megállítható betöltés: a teljes méret szerint megkülönböztetve csak a következő számot fogja. */
    struct Gate {
        std::atomic<bool> open{false};
        std::atomic<int> chunks{0};
        uint64_t onlySize;
        preload::Options options(SourceSim& src) {
            preload::Options o = src.options();
            o.onChunk = [this](uint64_t, uint64_t total) {
                if (total != onlySize) return;
                ++chunks;
                while (!open.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            };
            return o;
        }
    };
    {
        SourceSim src;
        Gate g;
        g.onlySize = fs::file_size(pb);
        Chain q;
        q.files = { pa, pb };
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(g.options(src));
        p.setPreload(true);
        q.attach(p);
        p.open(pa, nullptr, 1);
        CHECK(waitFor([&] { return g.chunks.load() == 1; }), "a következő szám betöltése elindult");
        p.seek(1.0);
        const std::vector<float> x = pullFrames(p, *out, 4096);
        CHECK(x.size() == 8192 && std::equal(x.begin(), x.end(), a.begin() + static_cast<std::ptrdiff_t>(sr * 2)),
              "tekerés betöltés közben: azonnal hat, bitre pontos");
        q.set(1, pc);
        p.dropPrefetched();          // a sor változott: más szám következik
        waitFor([&] { return false; }, 60);   // a kérés a 20 ms-os körben ér a betöltő szálhoz
        g.open = true;
        CHECK(waitFor([&] { return p.preloadReady(pc) && plHas(p, "memory", ""); }), "a régi betöltése megszakadt, az új és a mostani szám is bent van");
        const uint64_t before = src.bytes.load();
        p.dropPrefetched();          // a sor úgy változott, hogy ugyanaz a szám következik
        p.seek(1.5);
        const std::vector<float> y = pullFrames(p, *out, static_cast<size_t>(sr * 2.5));
        CHECK(y.size() == static_cast<size_t>(sr * 5) && std::equal(y.begin(), y.begin() + sr * 3, a.begin() + sr * 3) &&
                  std::equal(y.begin() + sr * 3, y.end(), c.begin()) && plHas(p, "memory", ""),
              "a módosított sor száma szól, a memóriából, hézag nélkül");
        CHECK(src.bytes.load() == before, "változatlan következő számnál nincs új olvasás");
    }
    {
        SourceSim src;
        Gate g;
        g.onlySize = fs::file_size(pb);
        Chain q;
        q.files = { pa, pb };
        auto* out = new FakeOutput;
        auto p = std::make_unique<FilePlayer>(std::unique_ptr<PlayerOutput>(out));
        p->setPreloadOptions(g.options(src));
        p->setPreload(true);
        q.attach(*p);
        p->open(pa, nullptr, 1);
        waitFor([&] { return g.chunks.load() == 1; });
        const auto t = std::chrono::steady_clock::now();
        p->stop();
        const double ms = msSince(t);
        CHECK(ms < 700.0 && plHas(*p, "off", ""), "leállítás betöltés közben: %.0f ms", ms);
        std::thread opener([&] { std::this_thread::sleep_for(std::chrono::milliseconds(60)); g.open = true; });
        waitFor([&] { return g.open.load(); });
        opener.join();
        waitFor([&] { return false; }, 50);   // nemleges állítás: ennyi idő alatt töltene tovább
        CHECK(g.chunks.load() == 1, "a leállítás után nem tölt tovább (%d adag)", g.chunks.load());
        g.open = false;
        p->open(pa, nullptr, 1);
        CHECK(waitFor([&] { return g.chunks.load() == 2; }), "újraindítás után újra tölt");
        std::thread opener2([&] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); g.open = true; });
        p.reset();
        opener2.join();
    }
    {   // a sorral: ismétlés, telefonos szám
        std::map<std::string, std::string> paths = { { "a", pa }, { "b", pb } };
        std::atomic<int> phoneAsks{0};
        SourceSim src;
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(src.options());
        p.setPreload(true);
        PlayQueue q(p, [&](const std::string& id, std::string& path) {
            if (id.rfind("p_", 0) == 0) { ++phoneAsks; return false; }
            const auto it = paths.find(id);
            if (it == paths.end()) return false;
            path = it->second;
            return true;
        }, nullptr);
        auto item = [](const char* id) { QueueItem it; it.id = id; it.title = id; return it; };
        q.play({ item("a"), item("b"), item("p_x") }, 0);
        CHECK(waitFor([&] { return p.preloadReady(pb); }), "sor: a következő tétel betöltődött");
        CHECK(q.next() && plHas(p, "memory", ""), "sor: kézi továbblépés a betöltött számra (%s)", p.preloadJson().c_str());
        q.setRepeat(PlayQueue::Repeat::All);
        q.move(2, 0);                // a, b sorrend: p_x, a, b -> b után a telefonos szám jön
        std::this_thread::sleep_for(std::chrono::milliseconds(100));   // nemleges állítás: ennyi idő alatt kérdezné
        CHECK(phoneAsks.load() == 0, "a telefonos számot a betöltés nem kéri el (%d kérés)", phoneAsks.load());
        const uint64_t before = src.bytes.load();
        q.setRepeat(PlayQueue::Repeat::One);
        CHECK(waitFor([&] { return p.preloadReady(pb); }) && src.bytes.load() == before, "egy szám ismétlése: ugyanaz a memória, új olvasás nélkül");
    }
}

static void testPreloadSkipReasons() {
    std::printf("[PL4] A kimaradás oka; a szám ilyenkor az eredetiről szól, bitre pontosan\n");
    const uint32_t sr = 48000;
    const std::vector<float> a = noiseTrack(sr, 1.5, 31), b = noiseTrack(sr, 1.5, 32);
    const std::string pa = tmpPath("aq_pl_s_a.wav"), pb = tmpPath("aq_pl_s_b.wav");
    writeWavFloat(pa, sr, 2, a);
    writeWavFloat(pb, sr, 2, b);
    const uint64_t size = fs::file_size(pb);
    enum Case { Big, Space };
    const char* reasons[] = { "too_big", "no_space" };
    for (int k = Big; k <= Space; ++k) {
        SourceSim src;
        preload::Options opt = src.options();
        if (k == Big) opt.maxBytes = size - 1;
        if (k == Space) opt.reserveBytes = UINT64_MAX / 2;
        Chain q;
        q.files = { pa, pb };
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(opt);
        p.setPreload(true);
        q.attach(p);
        p.open(pa, nullptr, 1);
        CHECK(waitFor([&] { return p.preloadReady(pb, /*failed=*/true); }) && plHas(p, "skipped", reasons[k]), "%s: eldőlt, az első szám is az eredetiről szól: %s",
              reasons[k], p.preloadJson().c_str());
        pullFrames(p, *out, a.size() / 2);
        const std::vector<float> x = pullFrames(p, *out, sr);
        CHECK(waitFor([&] { return plHas(p, "skipped", reasons[k]); }) && p.preloadJson().find("\"mb\":0.5") != std::string::npos,
              "%s: %s", reasons[k], p.preloadJson().c_str());
        CHECK(x.size() == sr * 2 && std::equal(x.begin(), x.end(), b.begin()), "%s: a szám az eredetiről bitre pontos", reasons[k]);
    }
    {   // a fájl a betöltés közben megrövidül: a betöltés leáll, a meglévő rész hibátlanul szól
        SourceSim src;
        const std::vector<uint8_t> raw = readFile(pb);
        fs::resize_file(pb, size / 2);
        auto mem = std::make_shared<preload::TrackMemory>(pb, size, std::make_shared<preload::Budget>(), src.options());
        CHECK(mem->grant() && mem->load({}) == preload::TrackMemory::Load::Failed && !mem->complete(), "megrövidült fájl: a betöltés hibát jelez");
        std::vector<uint8_t> x(raw.size());
        const size_t got = mem->readAt(0, x.data(), x.size());
        CHECK(got == size / 2 && std::equal(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(got), raw.begin()), "a fájlban lévő rész teljes és pontos (%zu bájt)", got);
        std::ofstream f(pb, std::ios::binary);
        f.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }
    {   // élő folyam; kikapcsolás a memóriából szóló szám alatt
        SourceSim src;
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(src.options());
        p.setPreload(true);
        CHECK(p.openStream(openDecoder(pa), "Adó") && plHas(p, "skipped", "live"), "folyam: %s", p.preloadJson().c_str());
        p.open(pb, nullptr, 2);
        CHECK(waitFor([&] { return plHas(p, "memory", ""); }), "a szám betöltődött");
        p.setPreload(false);
        CHECK(plHas(p, "memory", ""), "a kapcsoló kikapcsolása után a szóló szám állapota igaz marad: %s", p.preloadJson().c_str());
        p.stop();
        CHECK(plHas(p, "off", ""), "leállítva: %s", p.preloadJson().c_str());
    }
}

/** Kevés memória lejátszás közben, és a korlát, amelybe két szám együtt nem fér be. */
static void testPreloadPressure() {
    std::printf("[PL9] Elfogyó memória: előbb a következő, aztán a szóló szám szabadul fel; a hang bitre azonos\n");
    const uint32_t sr = 48000;
    const std::vector<float> a = noiseTrack(sr, 12.0, 91), b = noiseTrack(sr, 2.0, 92);
    const std::string pa = tmpPath("aq_pl9_a.wav"), pb = tmpPath("aq_pl9_b.wav");
    writeWavFloat(pa, sr, 2, a);
    writeWavFloat(pb, sr, 2, b);
    {
        std::atomic<uint64_t> avail{ 12ull << 30 };
        preload::Options o;
        o.memory = [&] { return preload::MemoryInfo{ 16ull << 30, avail.load() }; };
        Chain q;
        q.files = { pa, pb };
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(o);
        p.setPreload(true);
        q.attach(p);
        p.open(pa, nullptr, 1);
        CHECK(waitFor([&] { return p.preloadReady(pb); }), "mindkét szám bent van");
        std::vector<float> got = pullFrames(p, *out, sr);
        avail = 1ull << 30;
        CHECK(waitFor([&] { return p.preloadReady(pb, /*failed=*/true); }) && plHas(p, "memory", ""), "először a következő szám szabadul fel: %s", p.preloadJson().c_str());
        CHECK(waitFor([&] { return plHas(p, "skipped", "no_space"); }), "utána a szóló is, és ez látszik: %s", p.preloadJson().c_str());
        const std::vector<float> rest = pullFrames(p, *out, static_cast<size_t>(sr * 13));
        got.insert(got.end(), rest.begin(), rest.end());
        std::vector<float> want = a;
        want.insert(want.end(), b.begin(), b.end());
        CHECK(got == want, "a felszabadítás közben is bitre pontos, hézag nélkül (%zu minta)", got.size());
    }
    {   // A korlát alatt egyenként befér, együtt nem: a váltás után a következő is teljesen a memóriába kerül
        const std::vector<float> c = noiseTrack(sr, 60.0, 93);   // 22 MB
        const std::string p1 = tmpPath("aq_pl9_c.wav"), p2 = tmpPath("aq_pl9_d.wav");
        writeWavFloat(p1, sr, 2, c);
        writeWavFloat(p2, sr, 2, c);
        SourceSim src;
        preload::Options o = src.options();
        o.maxBytes = 30u << 20;
        Chain q;
        q.files = { p1, p2 };
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setPreloadOptions(o);
        p.setPreload(true);
        q.attach(p);
        p.open(p1, nullptr, 1);
        CHECK(waitFor([&] { return p.preloadReady(p2, /*failed=*/true); }) && plHas(p, "memory", ""), "az első bent van, a második mellé nem fér be");
        const uint64_t one = src.bytes.load();
        pullFrames(p, *out, static_cast<size_t>(sr * 35));
        CHECK(waitFor([&] { return src.bytes.load() >= one + preload::kHeadBytes; }), "a váltás előtt a második eleje betöltődik");
        const std::vector<float> x = pullFrames(p, *out, static_cast<size_t>(sr * 27));
        CHECK(waitFor([&] { return p.currentToken() == 2 && plHas(p, "memory", ""); }), "a váltás után a második is teljesen a memóriában van: %s", p.preloadJson().c_str());
        const std::vector<float> y = pullFrames(p, *out, static_cast<size_t>(sr * 30));
        CHECK(x.size() == static_cast<size_t>(sr * 54) && std::equal(x.begin() + sr * 50, x.end(), c.begin()) &&
                  std::equal(y.begin(), y.end(), c.begin() + sr * 4), "a bővítés közben is bitre pontos");
        CHECK(src.bytes.load() < (fs::file_size(p1) + fs::file_size(p2)) * 102 / 100, "a betöltött részt a bővítés nem olvassa újra");
    }
    CHECK(preload::resolveLimits({}, { 8ull << 30, 0 }).maxBytes == 1ull << 30 && preload::resolveLimits({}, { 64ull << 30, 0 }).maxBytes == 2ull << 30 &&
              preload::resolveLimits({}, { 1ull << 28, 0 }).maxBytes == 64ull << 20 && preload::resolveLimits({}, { 2ull << 30, 0 }).reserveBytes == 256ull << 20 &&
              preload::resolveLimits({}, { 8ull << 30, 0 }).reserveBytes == 2ull << 30, "korlátok: a RAM nyolcada, 64 MB és 2 GB között; a RAM negyede marad szabadon");
#if defined(__linux__)
    {   // korlátozott vezérlőcsoport: a legszűkebb szülő számít, a fájlgyorsítótár régi része szabadnak
        const fs::path root = aq_test::tempRoot("aq_player") / "cg";
        fs::create_directories(root / "a" / "b");
        const auto put = [](const fs::path& f, const std::string& x) { std::ofstream o(f); o << x; };
        put(root / "self", "0::/a/b\n");
        put(root / "a" / "memory.max", "1000000\n");
        put(root / "a" / "memory.current", "700000\n");
        put(root / "a" / "memory.stat", "anon 5\ninactive_file 200000\nactive_file 9\n");
        put(root / "a" / "b" / "memory.max", "max\n");
        put(root / "a" / "b" / "memory.current", "700000\n");
        const preload::MemoryInfo c = preload::cgroupMemory((root / "self").string(), root.string());
        CHECK(c.total == 1000000 && c.available == 500000, "vezérlőcsoport: a korlát %llu, szabad %llu", static_cast<unsigned long long>(c.total),
              static_cast<unsigned long long>(c.available));
        CHECK(preload::cgroupMemory((root / "nincs").string(), root.string()).total == UINT64_MAX, "vezérlőcsoport nélkül nincs korlát");
    }
#endif
    const preload::MemoryInfo m = preload::systemMemory();
    CHECK(m.total > (256ull << 20) && m.available > 0 && m.available <= m.total, "a gép memóriája lekérdezhető (%llu / %llu MB szabad)",
          static_cast<unsigned long long>(m.available >> 20), static_cast<unsigned long long>(m.total >> 20));
}

static void testPreloadStaleCleanup() {
    std::printf("[PL5] Ott maradt másolatok törlése induláskor\n");
    ScopedXdgRuntime xdg(aq_test::tempRoot("aq_player") / "xdg_pl5");
    const fs::path dir = preload::directory();
    CHECK(preload::removeStale() == 0, "nem létező mappa: nincs teendő");
    auto put = [&](const fs::path& f) { std::ofstream o(f, std::ios::binary); o << "x"; };
    auto live = preload::Owner::create(dir);
    CHECK(live != nullptr, "a gazda zárfájlja elkészült");
    if (!live) return;
    const fs::path liveCopy = live->nextPath(".flac");
    put(liveCopy);
    const std::string dead = "0123456789abcdef";
    put(dir / ("aq-" + dead + ".lock"));                 // egy összeomlott futás zárfájlja: senki nem tartja
    put(dir / ("aq-" + dead + "-0.flac"));
    put(dir / ("aq-" + dead + "-1.wav"));
    put(dir / "aq-fedcba9876543210-0.flac");             // zárfájl nélküli: a gazdája nem ismert
    put(dir / "p0.flac");                                // régi verzió másolata
    put(dir / "idegen.txt");
    const fs::path outside = aq_test::tempRoot("aq_player") / "kulso.flac";
    put(outside);
#ifndef _WIN32
    fs::create_symlink(outside, dir / ("aq-" + dead + "-2.flac"));
    fs::create_symlink(outside, dir / "aq-00000000000000aa.lock");
#endif
    const size_t n = preload::removeStale();
    CHECK(n == 2 && !fs::exists(dir / ("aq-" + dead + "-0.flac")) && !fs::exists(dir / ("aq-" + dead + "-1.wav")) &&
              !fs::exists(dir / ("aq-" + dead + ".lock")), "az összeomlott futás másolatai és zárfájlja törlődtek (%zu)", n);
    CHECK(fs::exists(liveCopy), "az élő gazda másolata megmaradt");
    CHECK(fs::exists(dir / "aq-fedcba9876543210-0.flac") && fs::exists(dir / "p0.flac") && fs::exists(dir / "idegen.txt"),
          "ismeretlen gazdájú és idegen fájl megmaradt");
    CHECK(fs::exists(outside), "a hivatkozás célja érintetlen");
#ifndef _WIN32
    // Másik folyamat: amíg fut, a másolata marad; ha megölik (összeomlás), a takarítás törli
    int fds[2];
    if (::pipe(fds) != 0) { CHECK(false, "pipe"); return; }
    const pid_t pid = ::fork();
    if (pid == 0) {
        auto o = preload::Owner::create(dir);
        const fs::path f = o ? o->nextPath(".flac") : fs::path();
        if (o) { std::ofstream c(f); c << "y"; }
        const std::string s = f.string();
        if (::write(fds[1], s.data(), s.size()) < 0) ::_exit(1);
        ::close(fds[1]);
        for (;;) ::pause();
    }
    ::close(fds[1]);
    std::string child;
    char buf[512];
    for (ssize_t r; (r = ::read(fds[0], buf, sizeof(buf))) > 0;) child.append(buf, static_cast<size_t>(r));
    ::close(fds[0]);
    CHECK(!child.empty() && preload::removeStale() == 0 && fs::exists(child), "futó másik folyamat másolata megmarad");
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
    CHECK(preload::removeStale() == 1 && !fs::exists(child), "a megölt folyamat másolata törlődik");
    const fs::path link = aq_test::tempRoot("aq_player") / "link";
    fs::create_directory_symlink(dir, link);
    put(dir / ("aq-" + dead + ".lock"));
    CHECK(preload::removeStale(link) == 0 && fs::exists(dir / ("aq-" + dead + ".lock")), "hivatkozásként megadott mappát nem takarít");
#endif
}

// A megnyitási horgok beállítása (openOptions): egy megnyitáson belül egységes és változatlan, utána a legutóbbi látszik
static void testOpenOptionsSnapshot() {
    std::printf("\n[26] A megnyitási horgok beállítása (openOptions): egységes másolat, zár nélkül\n");
    struct HookOutput : FakeOutput {
        FilePlayer* p = nullptr;
        int mixed = 0, changed = 0;
        bool open(uint32_t sr, RenderFn r, std::string* e) override {
            const auto a = p->openOptions();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));   // közben a másik szál élesítene
            const auto b = p->openOptions();
            const bool fixed = a.mode() == audioopt::RateMode::Fixed;
            if (a.fixedRate != (fixed ? 44100u : 96000u) || a.keepAwake != (fixed ? 0 : 1)) ++mixed;
            if (a.rateMode != b.rateMode || a.fixedRate != b.fixedRate || a.keepAwake != b.keepAwake) ++changed;
            return FakeOutput::open(sr, std::move(r), e);
        }
    };
    const std::string path = tmpPath("aq_open_options.wav");
    writeWavFloat(path, 48000, 2, std::vector<float>(48000 * 2, 0.0f));
    auto* out = new HookOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    out->p = &p;
    audioopt::AudioOptions fixed, follow;
    fixed.rateMode = audioopt::RateMode::Fixed; fixed.fixedRate = 44100; fixed.keepAwake = false;
    follow.rateMode = audioopt::RateMode::Follow; follow.fixedRate = 96000; follow.keepAwake = true;
    p.setUpsampleOptions(fixed);
    std::atomic<bool> quit{false};
    std::thread t([&] { for (int i = 0; !quit; ++i) p.setUpsampleOptions(i % 2 ? fixed : follow); });
    bool ok = true;
    for (int i = 0; i < 100; ++i) { p.stop(); ok = p.open(path) && ok; }
    quit = true;
    t.join();
    CHECK(ok && out->opens == 100, "100 megnyitás folyamatos élesítés közben (%d)", out->opens.load());
    CHECK(out->mixed == 0 && out->changed == 0, "megnyitás közben nem keveredik (%d) és nem változik (%d)", out->mixed, out->changed);
    p.setUpsampleOptions(follow);
    const auto last = p.openOptions();
    CHECK(last.mode() == audioopt::RateMode::Follow && last.fixedRate == 96000 && last.keepAwake, "a legutóbb élesített beállítás látszik");
    p.stop();
    std::error_code ec;
    fs::remove(path, ec);
}

/** A záró sor és a visszatérési érték; a kimaradt rész a CI összefoglalójában is látszik. */
static int finish() {
    std::printf("\n%s (%d hiba, %d kimaradt rész)\n", g_fail ? "SIKERTELEN" : g_skip ? "NINCS HIBA, DE NEM MINDEN RÉSZ FUTOTT LE" : "MINDEN TESZT SIKERES", g_fail, g_skip);
    if (g_skip && std::getenv("GITHUB_ACTIONS")) std::printf("::warning::test_player: %d rész kimaradt, mert a gép túl lassú\n", g_skip);
    return g_fail ? 1 : 0;
}

/**
 * [26] Kiürített szűrő után új bemenet (hibajelentés #161). A szám végén a lejátszó kiüríti a felmintavételező szűrőt; a
 * libsoxr ezután csak alaphelyzetbe állítva fogad bemenetet, különben NULL címre ír. A várt kimenet minden útnál a
 * külön, friss lejátszóval felvett A és B szám: így a régi szám maradéka és a hangerő-eltérés is kiderül. Tűrés: 1e-9
 * (a libsoxr belső adagolásától a dupla pontosságú kerekítés eltérhet, mérve 3,5e-16; a 24 bites lépcső 1,2e-7).
 * eset: 0 = mind; különben csak az adott sorszámú (a hibás kód összeomlik, így a többi út külön futtatható).
 */
static void testFlushedFilterNewInput(int only = 0) {
    std::printf("\n[26] Kiürített felmintavételező szűrő után új szám, sorbővítés, ismétlés (#161)\n");
    struct Cfg { const char* name; uint32_t src, dst; int engine, threads; };
    const Cfg cfgs[] = {
        { "libsoxr, 1 szál", 44100, 176400, 0, 1 }, { "libsoxr, 2 szál", 44100, 176400, 0, 2 },
        { "FFT64", 44100, 176400, 1, 1 },           { "FFT-DD", 44100, 176400, 2, 1 },
        { "szűrő a DAC rátáján", 44100, 44100, 0, 1 }, { "lefelé alakítás", 96000, 48000, 0, 1 },
    };
    struct RateOutput : FakeOutput {
        std::vector<uint32_t> rates;
        std::vector<uint32_t> supportedRates() const override { return rates; }
    };
    int id = 0;
    for (const Cfg& c : cfgs) {
        audioopt::AudioOptions opts;
        audioopt::applyUpsamplePreset(opts, 4);
        opts.upsampleRule = audioopt::UpsampleRule::PowerOfTwo;
        opts.upsamplePrecision = 32;
        opts.upsampleEngine = c.engine;
        opts.upsampleThreads = c.threads;
        opts.downsampleEngine = 0;
        const auto tone = [&](const char* name, double sec, double f, float amp) {
            std::vector<float> x(static_cast<size_t>(sec * c.src) * 2);
            for (size_t i = 0; i < x.size() / 2; ++i) x[2 * i] = x[2 * i + 1] = amp * static_cast<float>(std::sin(2 * kPi * f * i / c.src));
            const std::string path = tmpPath(name);
            writeWavFloat(path, c.src, 2, x);
            return path;
        };
        // A: rövid (végig a pufferbe fér); H: a puffernél hosszabb, a kiürítése félbemarad; B: halk második szám
        const std::string a = tone("aq_kiur_a.wav", 0.6, 440, 0.5f), h = tone("aq_kiur_h.wav", 1.05, 440, 0.5f),
                          l = tone("aq_kiur_l.wav", 4.0, 440, 0.5f), b = tone("aq_kiur_b.wav", 2.0, 1000, 0.1f);
        const auto make = [&](RateOutput*& out, bool settle) {
            out = new RateOutput;
            out->settle = settle;
            out->rates = c.dst == 176400 ? std::vector<uint32_t>{ 44100, 48000, 88200, 96000, 176400, 192000 } : std::vector<uint32_t>{ 44100, 48000 };
            auto p = std::make_unique<FilePlayer>(std::unique_ptr<PlayerOutput>(out));
            p->setUpsampleOptions(opts);
            return p;
        };
        /** A hangfolyam eleji csend nélkül n keret. */
        const auto take = [&](FilePlayer& p, RateOutput& o, size_t n) {
            const size_t lead = static_cast<size_t>(p.leadInFrames());
            std::vector<float> x = pullFrames(p, o, lead + n);
            x.erase(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(std::min(x.size(), lead * 2)));
            return x;
        };
        const auto whole = [&](const std::string& path) {   // a teljes szám egyedül, friss szűrővel
            RateOutput* o = nullptr;
            auto p = make(o, false);
            p->open(path);
            std::vector<float> x;
            while (p->state() == FilePlayer::State::Playing && x.size() < c.dst * 20u) {
                const std::vector<float> k = pullFrames(*p, *o, 512);
                x.insert(x.end(), k.begin(), k.end());
                if (p->decodeAtEnd() && p->bufferedFrames() == 0) break;
            }
            x.resize(std::min<size_t>(x.size(), static_cast<size_t>(p->upsampleProcessedFrames()) * 2));
            return x;
        };
        const std::vector<float> A = whole(a), B = whole(b);
        const size_t nB = c.dst / 2;
        const auto same = [](const std::vector<float>& got, std::vector<float> want, size_t frames) {
            want.resize(std::min(want.size(), frames * 2));
            if (got.size() != want.size() || got.empty()) return false;
            for (size_t i = 0; i < got.size(); ++i) if (!(std::fabs(static_cast<double>(got[i]) - want[i]) <= 1e-9)) return false;
            return true;
        };
        const auto peak = [](const std::vector<float>& x) { float m = 0; for (float v : x) m = std::max(m, std::fabs(v)); return m; };
        const auto atEnd = [](FilePlayer& p) { for (int i = 0; i < 3000 && !p.decodeAtEnd(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1)); return p.decodeAtEnd(); };
        const auto readWavFloat = [](const std::string& path) {   // a writeWavFloat() 44 bájtos fejléce után a minták
            const std::vector<uint8_t> raw = readFile(path);
            std::vector<float> x((raw.size() - 44) / 4);
            std::memcpy(x.data(), raw.data() + 44, x.size() * 4);
            return x;
        };
        const auto cat = [](std::vector<float> x, const std::vector<float>& y) { x.insert(x.end(), y.begin(), y.end()); return x; };

        if (++id; only == 0 || only == id) {   // szám közbeni kézi váltás: a régi szám szűrőben maradt vége nem szól át
            std::printf("  (%d) %s: szám közbeni váltás\n", id, c.name);
            RateOutput* o = nullptr;
            auto p = make(o, true);
            p->open(l);
            take(*p, *o, 4096);
            p->open(b);
            const std::vector<float> got = take(*p, *o, nB);
            CHECK(o->opens == 1 && same(got, B, nB), "%s: szám közbeni váltás: az új szám kimenete a sajátja (csúcs %.4f, várt %.4f)", c.name, peak(got), peak(B));
        }
        if (++id; only == 0 || only == id) {   // a szám vége után új szám ugyanazon a hangfolyamon
            std::printf("  (%d) %s: a szám vége után új szám\n", id, c.name);
            RateOutput* o = nullptr;
            auto p = make(o, true);
            p->open(a);
            const bool drained = atEnd(*p);
            take(*p, *o, A.size() / 2 + 512);
            const bool ended = waitState(*p, FilePlayer::State::Ended);
            p->open(b);
            const std::vector<float> got = take(*p, *o, nB);
            CHECK(drained && ended && o->opens == 1 && same(got, B, nB), "%s: a szám vége után az új szám kimenete a sajátja (csúcs %.4f, várt %.4f)", c.name, peak(got), peak(B));
        }
        if (++id; only == 0 || only == id) {   // „egy szám ismétlése” a szám végén bekapcsolva: a sor eldobja az előre töltött részt
            std::printf("  (%d) %s: ismétlés bekapcsolása a szám végén\n", id, c.name);
            QueueFiles qf;
            qf.path["ka"] = tone("aq_kiur_ism.wav", 0.6, 440, 0.5f);   // saját másolat: a QueueFiles a végén törli
            RateOutput* o = nullptr;
            auto p = make(o, false);
            PlayQueue q(*p, qf.resolve());
            q.play(qf.items({ "ka" }), 0);
            const bool drained = atEnd(*p);
            q.setRepeat(PlayQueue::Repeat::One);
            const size_t n = A.size() / 2 + A.size() / 4;
            const std::vector<float> got = take(*p, *o, n);
            CHECK(drained && o->opens == 1 && same(got, cat(A, A), n), "%s: a végén bekapcsolt ismétlés: a szám újra, szünet és maradék nélkül", c.name);
            p->stop();
        }
        if (++id; only == 0 || only == id) {   // a sor bővül, miközben a szűrő kiürítése a teli puffer miatt félbemaradt
            std::printf("  (%d) %s: sorbővítés félbemaradt kiürítés közben\n", id, c.name);
            // Ha a kiürítés már elkezdődött: H vége, utána B friss szűrővel. Ha még nem (FFT: a puffer előbb betelt): a két
            // szám szünetmentesen, folytonos szűrővel követi egymást, mint egyetlen fájl.
            std::vector<float> hb = readWavFloat(h), bx = readWavFloat(b);
            hb.insert(hb.end(), bx.begin(), bx.end());
            const std::string joined = tmpPath("aq_kiur_hb.wav");
            writeWavFloat(joined, c.src, 2, hb);
            const std::vector<float> H = whole(h), HB = whole(joined);
            RateOutput* o = nullptr;
            auto p = make(o, false);
            std::atomic<bool> offer{ false };
            p->setNextProvider([&](uint64_t, std::string& path, uint64_t& token) { if (!offer) return false; path = b; token = 2; return true; });
            p->open(h, nullptr, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            offer = true;
            p->dropPrefetched();
            const size_t n = H.size() / 2 + nB;
            const std::vector<float> got = take(*p, *o, n);
            const bool cut = same(got, cat(H, B), n), joinedOk = same(got, HB, n);
            CHECK(cut || joinedOk, "%s: félbemaradt kiürítés: az első szám vége teljes, utána a második a sajátja (%s)", c.name, cut ? "új szűrővel" : "folytonos szűrővel");
            p->stop();
        }
        if (++id; only == 0 || only == id) {   // részletismétlés a végig dekódolt számon
            std::printf("  (%d) %s: részletismétlés a szám végén\n", id, c.name);
            RateOutput* o = nullptr;
            auto p = make(o, false);
            p->open(a);
            const bool drained = atEnd(*p);
            take(*p, *o, c.dst / 10);
            const bool set = p->setLoop(0.05, 0.58);
            take(*p, *o, c.dst * 2);
            CHECK(drained && set && p->state() == FilePlayer::State::Playing && p->position() <= 0.59, "%s: részletismétlés a szám végén beállítva: 2 s múlva is a részletben (%.3f s)", c.name, p->position());
            p->stop();
        }
    }
}

/**
 * [27] Hangerő-védelem a lejátszóban (PlayerOutput::heldBack): ha a kimenet csak hangosabb úton nyílhatna, a szám betöltve
 * szünetel, a sor nem ugrik, magától nincs újabb próba, a play() újrapróbálja. Más nyitási hibánál a régi viselkedés marad.
 */
static void testOutputHeldBack() {
    std::printf("\n[27] A kért kimenet nem nyílik meg: szünet a helyén (hangerő-védelem)\n");
    struct GuardedOutput : FakeOutput {
        std::atomic<bool> refuse{ false }, guard{ true };
        std::atomic<int> attempts{ 0 };
        bool open(uint32_t sr, RenderFn r, std::string* err) override {
            ++attempts;
            if (refuse) { if (err) *err = "no_driver"; return false; }
            return FakeOutput::open(sr, std::move(r), err);
        }
        bool heldBack() const override { return refuse && guard; }
    };
    QueueFiles f;
    f.add("va", 48000, 2, 48000, 0.4f);
    f.add("vb", 48000, 2, 48000, 0.3f);
    f.add("vc", 44100, 2, 44100, 0.2f);
    auto* out = new GuardedOutput;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    PlayQueue q(p, f.resolve());

    out->refuse = true;
    std::string err;
    const bool started = q.play(f.items({ "va", "vb", "vc" }), 0, &err);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(started && q.currentIndex() == 0 && p.state() == FilePlayer::State::Paused && p.outputHeld() && out->attempts == 1 && p.position() == 0.0,
          "indításkor: az első szám betöltve, szünetel, a sor nem ugrik, egyetlen próba (%d)", out->attempts.load());
    p.play();
    CHECK(p.state() == FilePlayer::State::Paused && out->attempts == 2, "play(): egy újabb próba, és szünetel");
    out->refuse = false;
    p.play();
    const std::vector<float> first = pullFrames(p, *out, 24000);
    const std::vector<float>& a = f.stereo["va"];
    // folytatáskor 5 ms felúsztatás van, utána a minták pontosan a számé
    CHECK(p.isPlaying() && !p.outputHeld() && first.size() == 48000 && std::equal(first.begin() + 4000, first.end(), a.begin() + 4000),
          "a kimenet megnyílt: a szám az elejétől, bitpontosan szól");
    out->refuse = true;
    p.pause();
    p.releaseOutput();
    const double pos = p.position();
    p.play();
    CHECK(p.state() == FilePlayer::State::Paused && p.outputHeld() && std::abs(p.position() - pos) < 1e-3 && std::abs(pos - 0.5) < 1e-3, "elengedés után nem nyílik: a hely megmarad (%.3f s)", p.position());
    p.seek(0.2);
    CHECK(std::abs(p.position() - 0.2) < 1e-3 && p.outputHeld(), "szünetelve tekerhető");
    out->refuse = false;
    p.play();
    pullFrames(p, *out, 4800);
    CHECK(p.isPlaying() && std::abs(p.position() - 0.3) < 1e-3, "az új helyről folytatja (%.3f s)", p.position());
    p.stop();

    out->refuse = true;                 // közönséges nyitási hiba (nincs eszköz): a régi viselkedés
    out->guard = false;
    const bool ok = p.open(f.path["va"], &err);
    CHECK(!ok && p.state() == FilePlayer::State::Idle && !p.outputHeld(), "más nyitási hibánál változatlan: hibát ad, nincs betöltött szám");
}

/** [28] A digitális hangerő túléli az újraindítást, és az első minta is ezen a szinten megy ki. */
static void testVolumeStore() {
    std::printf("\n[28] A digitális hangerő megőrzése két indítás között\n");
    using Store = player::VolumeStore;
    using namespace std::chrono_literals;
    const auto t0 = Store::Clock::now();
    const std::string file = tmpPath("aq_player_volume.json");
    int writes = 0;
    const auto save = [&](const std::string& d) { ++writes; std::ofstream f(file, std::ios::binary); f << d; return f.good(); };
    const auto text = [&] { const auto b = readFile(file); return std::string(b.begin(), b.end()); };
    {
        Store s(save);
        CHECK(!s.load(""), "nincs mentett érték: marad az alapértelmezett");
        for (int i = 0; i <= 60; ++i) { s.changed(1.0 - i * 0.01, false, t0 + i * 10ms); s.poll(false, t0 + i * 10ms); }   // húzás
        CHECK(writes == 0, "a csúszka húzása közben nincs írás");
        s.poll(false, t0 + 600ms + 599ms);
        const int early = writes;
        s.poll(false, t0 + 600ms + 601ms);
        s.poll(false, t0 + 5000ms);
        CHECK(early == 0 && writes == 1 && text() == "{\"level\":0.4000,\"muted\":false}", "az utolsó érték 0,6 s nyugalom után egyszer íródik ki (%s)", text().c_str());
        s.changed(0.4, true, t0 + 6000ms);
        s.poll(true, t0 + 6000ms);
        CHECK(writes == 2 && text() == "{\"level\":0.4000,\"muted\":true}", "leálláskor azonnal (némítással)");
        s.changed(0.4, false, t0 + 7000ms);
        s.poll(true, t0 + 7000ms);
    }
    const auto firstPeak = [](const std::optional<Store::Value>& v) {   // „újraindított motor”: új lánc, visszaállítás, első blokk
        auto dsp = std::make_unique<ChainPlayerDsp>(transparentParams());
        if (v) dsp->setVolume(v->level, v->muted ? 1 : 0);
        dsp->prepare(44100, 64, 0);
        std::vector<float> x(128, 0.5f);
        float first = 0, all = 0;
        for (int b = 0; b < 20; ++b) {
            std::fill(x.begin(), x.end(), 0.5f);
            dsp->process(x.data(), 64);
            for (size_t i = 0; i < x.size(); ++i) { all = std::max(all, std::fabs(x[i])); if (b == 0 && i < 2) first = std::max(first, std::fabs(x[i])); }
        }
        return std::pair<float, float>{ first, all };
    };
    Store again(save);
    const auto v = again.load(text());
    const auto [first, all] = firstPeak(v);
    const float want = 0.5f * std::pow(10.0f, -30.0f / 20.0f);
    CHECK(v && std::abs(v->level - 0.4) < 1e-9 && !v->muted && first <= want * 1.0001f && all <= want * 1.0001f && all >= want * 0.999f,
          "újraindítás után egyetlen minta sem hangosabb a mentett -30 dB-nél: az első %.6f, a legnagyobb %.6f (határ %.6f)", first, all, want);
    const auto muted = firstPeak(Store::Value{ 0.4, true });
    CHECK(muted.second == 0.0f, "mentett némításnál az első mintától csend");
    const int before = writes;
    again.poll(true, t0 + 9000ms);
    CHECK(writes == before, "a visszaállított értéket nem írja ki újra");
    bool bad = true;
    for (const char* d : { "", "{", "[]", "{}", "{\"level\":\"0.4\"}", "{\"level\":-0.1}", "{\"level\":1.5}", "{\"level\":1e999}", "{\"level\":0.4,\"muted\":3}" }) bad = bad && !Store::parse(d);
    CHECK(bad && firstPeak(std::nullopt).second == 0.5f, "hibás vagy tartományon kívüli tartalom: nincs érték, a mai viselkedés marad");
    CHECK(Store::format({ 0.0, false }) == "{\"level\":0.0000,\"muted\":false}" && Store::format({ 1.0, false }) == "{\"level\":1.0000,\"muted\":false}" &&
              Store::format({ 0.055, false }) == "{\"level\":0.0550,\"muted\":false}", "a kiírt alak pontos");
    std::error_code ec;
    fs::remove(file, ec);
}

/** [29] A DSD natívan csak akkor szólhat, ha a kimenet engedi (dopAllowed); azonos mintavételű számok között sincs kivétel. */
static void testDopAllowed() {
    std::printf("\n[29] DSD és a hangerő-védelem: a tiltás a következő számtól PCM-re vált, nyitva maradó hangfolyamnál is\n");
    struct DopOutput : FakeOutput {
        std::atomic<bool> allowed{ true };
        bool dopAllowed() const override { return allowed; }
    };
    constexpr uint32_t kRate = 2822400;
    std::vector<uint8_t> bits(kRate / 8 / 2, 0x69);   // 0,5 s
    QueueFiles f;
    for (const char* id : { "da", "db", "dc" }) {
        f.path[id] = tmpPath((std::string("aq_dop_allowed_") + id + ".dsf").c_str());
        writeDsfTestFile(f.path[id], kRate, 2, { bits, bits }, {});
    }
    auto* out = new DopOutput;
    out->allowDop = out->settle = true;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
    p.setDsdDop(true);
    PlayQueue q(p, f.resolve());
    q.play(f.items({ "da", "db", "dc" }), 0);
    const bool native = p.isDopActive();
    q.next();
    CHECK(native && p.isDopActive() && out->opens == 1, "engedve: a kézi következő DSD-szám natívan, ugyanazon a hangfolyamon");
    out->allowed = false;
    q.previous();
    CHECK(!p.isDopActive() && !out->dopMode && p.dopFallbackReason() == "volume" && p.isPlaying() && q.currentIndex() == 0, "tiltva: a kézi számváltás PCM-ben nyit");
    out->allowed = true;
    q.play(f.items({ "da", "db" }), 0);
    const bool again = p.isDopActive();
    out->allowed = false;
    q.setRepeat(PlayQueue::Repeat::Off);   // a sor módosítása az előre töltött következő számot eldobja, mint a kézi szerkesztés
    p.dropPrefetched();
    for (int i = 0; i < 4000 && q.currentIndex() == 0; ++i) { std::vector<int32_t> b(1024 * 2); out->pullDop(b.data(), 1024); std::this_thread::sleep_for(std::chrono::microseconds(500)); }
    CHECK(again && q.currentIndex() == 1 && !p.isDopActive() && !out->dopMode && p.isPlaying(), "tiltva: a sor következő DSD-száma sem folytatódik natívan");
    p.stop();
}

/** [30] Az 5.7.1 dekóderjavításai, saját előállítású és a tárolóban lévő adatokkal. */
static void testDecoder571Fixes() {
    std::printf("\n[30] Dekóderjavítások (csatornasorrend, stb.)\n");
    // 1. Csatornasorrend (3..8 ch Vorbis/Opus és ALAC -> WAV; 1..2 ch változatlan)
    {
        auto checkOrder = [](detail::ChannelOrder ord, uint32_t ch, const std::vector<float>& expected) {
            std::vector<float> buf(ch * 2);
            for (uint32_t c = 0; c < ch; ++c) {
                buf[c] = static_cast<float>(c + 1);
                buf[ch + c] = static_cast<float>(c + 11);
            }
            detail::reorderChannelsToWav(buf.data(), 2, ch, ord);
            bool ok = true;
            for (uint32_t c = 0; c < ch; ++c) {
                if (buf[c] != expected[c] || buf[ch + c] != expected[c] + 10.0f) ok = false;
            }
            CHECK(ok, "Csatornasorrend (%s, %u ch) WAV-sorrendbe rendezve",
                  ord == detail::ChannelOrder::Vorbis ? "Vorbis/Opus" : "ALAC", ch);
        };
        checkOrder(detail::ChannelOrder::Vorbis, 1, { 1 });
        checkOrder(detail::ChannelOrder::Vorbis, 2, { 1, 2 });
        checkOrder(detail::ChannelOrder::Vorbis, 3, { 1, 3, 2 });
        checkOrder(detail::ChannelOrder::Vorbis, 4, { 1, 2, 3, 4 });
        checkOrder(detail::ChannelOrder::Vorbis, 5, { 1, 3, 2, 4, 5 });
        checkOrder(detail::ChannelOrder::Vorbis, 6, { 1, 3, 2, 6, 4, 5 });
        checkOrder(detail::ChannelOrder::Vorbis, 7, { 1, 3, 2, 7, 6, 4, 5 });
        checkOrder(detail::ChannelOrder::Vorbis, 8, { 1, 3, 2, 8, 6, 7, 4, 5 });

        checkOrder(detail::ChannelOrder::Alac, 1, { 1 });
        checkOrder(detail::ChannelOrder::Alac, 2, { 1, 2 });
        checkOrder(detail::ChannelOrder::Alac, 3, { 2, 3, 1 });
        checkOrder(detail::ChannelOrder::Alac, 4, { 2, 3, 1, 4 });
        checkOrder(detail::ChannelOrder::Alac, 5, { 2, 3, 1, 4, 5 });
        checkOrder(detail::ChannelOrder::Alac, 6, { 2, 3, 1, 6, 4, 5 });
        checkOrder(detail::ChannelOrder::Alac, 7, { 2, 3, 1, 7, 6, 4, 5 });
        checkOrder(detail::ChannelOrder::Alac, 8, { 4, 5, 1, 8, 6, 7, 2, 3 });
    }

    const fs::path tmpDir = aq_test::tempRoot("aq_player") / "aq_571_fixes";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);
    const auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };

    // Egyszerű memóriás ByteSource a tesztekhez
    struct VecByteSource final : ByteSource {
        std::vector<uint8_t> data;
        explicit VecByteSource(std::vector<uint8_t> d) : data(std::move(d)) {}
        uint64_t size() const override { return data.size(); }
        size_t readAt(uint64_t offset, void* dst, size_t n) override {
            if (offset >= data.size()) return 0;
            const size_t avail = static_cast<size_t>(std::min<uint64_t>(n, data.size() - offset));
            std::memcpy(dst, data.data() + offset, avail);
            return avail;
        }
        const uint8_t* contiguous() override { return data.data(); }
    };

    // 2. Ogg Vorbis: sztereó dekódolás véges és túlvezérlésmentes
    {
        auto d = openDecoder(kData + "/player_stereo44.ogg");
        CHECK(d && d->channels() == 2 && d->sampleRate() == 44100, "Vorbis sztereó megnyílik");
        if (d) {
            const auto pcm = decodeAll(*d);
            float peak = 0.0f;
            bool finite = true;
            for (float v : pcm) {
                if (!std::isfinite(v)) finite = false;
                peak = std::max(peak, std::abs(v));
            }
            CHECK(finite && !pcm.empty() && peak <= 1.05f, "Vorbis sztereó véges és túlvezérlésmentes (csúcs %.3f)", peak);
        }
    }

    // 3. 8 bites WAV és AIFF csend = 0,0 + AIFF-C G.711 (alaw, ulaw)
    {
        auto writeWavRaw = [](const std::string& p, uint16_t fmtTag, uint16_t ch, uint32_t sr, uint16_t bits, const std::vector<uint8_t>& payload) {
            std::ofstream f(p, std::ios::binary);
            auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
            auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
            const uint32_t sz = static_cast<uint32_t>(payload.size());
            const uint16_t ba = static_cast<uint16_t>(ch * (bits / 8));
            f.write("RIFF", 4); u32(36 + sz + (sz & 1)); f.write("WAVEfmt ", 8); u32(16);
            u16(fmtTag); u16(ch); u32(sr); u32(sr * ba); u16(ba); u16(bits);
            f.write("data", 4); u32(sz);
            f.write(reinterpret_cast<const char*>(payload.data()), sz);
            if (sz & 1) { char z = 0; f.write(&z, 1); }
        };
        auto writeAiffRaw = [](const std::string& p, const char* comp4, uint16_t ch, uint32_t frames, uint16_t bits, const std::vector<uint8_t>& payload) {
            std::vector<uint8_t> comm;
            auto b16 = [&](std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); };
            auto b32 = [&](std::vector<uint8_t>& v, uint32_t x) { for (int i = 24; i >= 0; i -= 8) v.push_back(uint8_t(x >> i)); };
            b16(comm, ch); b32(comm, frames); b16(comm, bits);
            // 8000 Hz 80-bit IEEE extended: 0x400B FA00 0000 0000 0000
            const uint8_t sr8k[10] = { 0x40, 0x0B, 0xFA, 0x00, 0, 0, 0, 0, 0, 0 };
            comm.insert(comm.end(), sr8k, sr8k + 10);
            if (comp4) {
                comm.insert(comm.end(), comp4, comp4 + 4);
                comm.push_back(0); comm.push_back(0); // üres Pascal-sztring + pad
            }
            std::vector<uint8_t> ssnd(8, 0);
            ssnd.insert(ssnd.end(), payload.begin(), payload.end());
            if (ssnd.size() & 1) ssnd.push_back(0);
            std::vector<uint8_t> out;
            out.insert(out.end(), {'F','O','R','M', 0,0,0,0});
            const char* formType = comp4 ? "AIFC" : "AIFF";
            out.insert(out.end(), formType, formType + 4);
            out.insert(out.end(), {'C','O','M','M'}); b32(out, static_cast<uint32_t>(comm.size()));
            out.insert(out.end(), comm.begin(), comm.end());
            out.insert(out.end(), {'S','S','N','D'}); b32(out, static_cast<uint32_t>(8 + payload.size()));
            out.insert(out.end(), ssnd.begin(), ssnd.end());
            const uint32_t formSize = static_cast<uint32_t>(out.size() - 8);
            for (int i = 0; i < 4; ++i) out[4 + i] = static_cast<uint8_t>(formSize >> (24 - 8 * i));
            std::ofstream f(p, std::ios::binary);
            f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        };

        // 8 bites WAV (0x80 = csend -> 0.0f)
        const std::string wav8 = u8s(tmpDir / "pcm8.wav");
        writeWavRaw(wav8, 1, 1, 8000, 8, { 0x80, 0x80, 0x00, 0xFF });
        auto dw8 = openDecoder(wav8);
        const auto pw8 = dw8 ? decodeAll(*dw8) : std::vector<float>{};
        CHECK(pw8.size() == 4 && pw8[0] == 0.0f && pw8[1] == 0.0f && pw8[2] == -1.0f,
              "8 bites WAV: a 128-as csend pontosan 0,0f (mért: %.6f, %.6f)", pw8.size() > 0 ? pw8[0] : -9.f, pw8.size() > 2 ? pw8[2] : -9.f);

        // 8 bites AIFF (0x00 = csend -> 0.0f)
        const std::string aif8 = u8s(tmpDir / "pcm8.aif");
        writeAiffRaw(aif8, nullptr, 1, 4, 8, { 0x00, 0x00, 0x80, 0x7F });
        auto da8 = openDecoder(aif8);
        const auto pa8 = da8 ? decodeAll(*da8) : std::vector<float>{};
        CHECK(pa8.size() == 4 && pa8[0] == 0.0f && pa8[1] == 0.0f && pa8[2] == -1.0f,
              "8 bites AIFF: a 0 csend pontosan 0,0f (mért: %.6f, %.6f)", pa8.size() > 0 ? pa8[0] : -9.f, pa8.size() > 2 ? pa8[2] : -9.f);

        // AIFF-C G.711 (alaw, ulaw) == WAV G.711 (azonos polaritás és mintaértékek)
        const std::vector<uint8_t> g711 = { 0x55, 0xD5, 0x2A, 0xAA, 0x00, 0x80, 0x7F, 0xFF };
        for (const auto& [tag, fourcc, name] : std::vector<std::tuple<uint16_t, const char*, const char*>>{
                 { 6, "alaw", "A-law" }, { 7, "ulaw", "mu-law" } }) {
            const std::string wp = u8s(tmpDir / (std::string("g711_") + fourcc + ".wav"));
            const std::string ap = u8s(tmpDir / (std::string("g711_") + fourcc + ".aifc"));
            writeWavRaw(wp, tag, 1, 8000, 8, g711);
            writeAiffRaw(ap, fourcc, 1, static_cast<uint32_t>(g711.size()), 16, g711);
            auto dw = openDecoder(wp), da = openDecoder(ap);
            const auto pw = dw ? decodeAll(*dw) : std::vector<float>{};
            const auto pa = da ? decodeAll(*da) : std::vector<float>{};
            float maxDiff = 9.0f, peak = 0.0f;
            if (pw.size() == g711.size() && pa.size() == g711.size()) {
                maxDiff = 0.0f;
                for (size_t i = 0; i < pw.size(); ++i) {
                    maxDiff = std::max(maxDiff, std::abs(pw[i] - pa[i]));
                    peak = std::max(peak, std::abs(pa[i]));
                }
            }
            CHECK(maxDiff < 1e-6f && peak > 0.1f, "AIFF-C G.711 %s egyezik a WAV dekódolásával (eltérés %.2e, csúcs %.3f)",
                  name, maxDiff, peak);
        }
    }

    // 4. WavPack: fájlból és ByteSource-ból (mellette lévő .wvc jelenlétében is)
    {
        const std::string wvSrc = kData + "/player_stereo44.wv";
        const std::string wvCopy = u8s(tmpDir / "test_wvc.wv");
        const std::string wvcFake = u8s(tmpDir / "test_wvc.wvc");
        fs::copy_file(wvSrc, wvCopy, fs::copy_options::overwrite_existing, ec);
        auto origWv = openDecoder(wvCopy);
        const auto origPcm = origWv ? decodeAll(*origWv) : std::vector<float>{};
        auto memSrc = std::make_shared<VecByteSource>(readFile(wvCopy));
        auto memWv = openDecoder(wvCopy, nullptr, false, memSrc);
        const auto memPcm = memWv ? decodeAll(*memWv) : std::vector<float>{};
        CHECK(!origPcm.empty() && origPcm == memPcm, "WavPack: ByteSource és fájlból dekódolás bitre azonos");
        // Ha létezik mellette .wvc, ByteSource esetén is fájlból nyílik és hibátlanul szól
        { std::ofstream f(wvcFake, std::ios::binary); }
        auto memWithWvc = openDecoder(wvCopy, nullptr, false, memSrc);
        const auto wvcPcm = memWithWvc ? decodeAll(*memWithWvc) : std::vector<float>{};
        CHECK(memWithWvc && wvcPcm == origPcm, "WavPack: mellette lévő .wvc esetén ByteSource mellett is megnyílik");
    }

    // 5. FLAC ID3v2-címkével az elején: megnyitás, bitpontos PCM, tekerés, borító (fájlból és ByteSource-ból)
    {
        const std::string origFlacPath = kData + "/player_stereo44.flac";
        auto origDec = openDecoder(origFlacPath);
        const auto origPcm = origDec ? decodeAll(*origDec) : std::vector<float>{};

        std::vector<uint8_t> tit = { 3 };
        const std::string titStr = "FLAC ID3v2";
        tit.insert(tit.end(), titStr.begin(), titStr.end());
        auto id3 = id3Tag23({ id3Frame23("TIT2", tit), id3Frame23("APIC", apic(3, "flac-id3-borito")) });
        auto flacBytes = readFile(origFlacPath);
        std::vector<uint8_t> tagged = id3;
        tagged.insert(tagged.end(), flacBytes.begin(), flacBytes.end());
        const std::string taggedFlac = u8s(tmpDir / "id3_prefix.flac");
        { std::ofstream f(taggedFlac, std::ios::binary); f.write(reinterpret_cast<const char*>(tagged.data()), static_cast<std::streamsize>(tagged.size())); }

        for (int viaMem = 0; viaMem < 2; ++viaMem) {
            std::shared_ptr<ByteSource> src = viaMem ? std::make_shared<VecByteSource>(tagged) : nullptr;
            auto d = openDecoder(taggedFlac, nullptr, false, src);
            const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
            const bool pcmOk = d && !origPcm.empty() && pcm == origPcm;
            bool seekOk = false;
            if (d && origPcm.size() >= (22050 + 1024) * 2 && d->seek(22050)) {
                std::vector<float> seg(1024 * 2);
                const size_t got = d->read(seg.data(), 1024);
                seekOk = got == 1024 && std::equal(seg.begin(), seg.end(), origPcm.begin() + 22050 * 2);
            }
            const bool artOk = d && !d->tags().art.empty();
            CHECK(pcmOk && seekOk && artOk,
                  "FLAC ID3v2 előtaggal (%s): PCM=%d, tekerés=%d, borító=%d",
                  viaMem ? "ByteSource" : "fájl", pcmOk, seekOk, artOk);
        }
    }

    // 6. ALAC sérült csomag: csend a hibás csomag helyén + folytatás, és 50 egymást követő hibánál megállás
    {
        const std::string origM4a = kData + "/player_stereo44.m4a";
        auto origDec = openDecoder(origM4a);
        const auto origPcm = origDec ? decodeAll(*origDec) : std::vector<float>{};
        auto raw = readFile(origM4a);
        // Keressük meg az mdat dobozt, és rontsuk el a közepén lévő egyetlen csomagot
        size_t mdatOff = 0, mdatSize = 0;
        for (size_t pos = 0; pos + 8 <= raw.size();) {
            const uint32_t sz = (uint32_t(raw[pos]) << 24) | (uint32_t(raw[pos + 1]) << 16) | (uint32_t(raw[pos + 2]) << 8) | raw[pos + 3];
            if (sz < 8 || pos + sz > raw.size()) break;
            if (std::memcmp(raw.data() + pos + 4, "mdat", 4) == 0) { mdatOff = pos + 8; mdatSize = sz - 8; break; }
            pos += sz;
        }
        CHECK(mdatOff > 0 && mdatSize > 1000, "ALAC tesztfájl mdat doboza megvan");
        if (mdatOff > 0 && mdatSize > 1000 && origDec) {
            auto dmg = raw;
            // A közepén 32 bájtot elrontunk (egyetlen ALAC-csomagot érint)
            const size_t mid = mdatOff + mdatSize / 2;
            for (size_t i = 0; i < 32 && mid + i < dmg.size(); ++i) dmg[mid + i] ^= 0xFFu;
            const std::string dmgPath = u8s(tmpDir / "alac_dmg1.m4a");
            { std::ofstream f(dmgPath, std::ios::binary); f.write(reinterpret_cast<const char*>(dmg.data()), static_cast<std::streamsize>(dmg.size())); }
            auto d = openDecoder(dmgPath);
            const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
            const bool fullLen = d && pcm.size() == origPcm.size();
            // A fájl eleje és vége ép marad (a sérült csomag után folytatódik a dekódolás!)
            const bool headOk = fullLen && std::equal(pcm.begin(), pcm.begin() + 4096 * 2, origPcm.begin());
            const bool tailOk = fullLen && std::equal(pcm.end() - 4096 * 2, pcm.end(), origPcm.end() - 4096 * 2);
            CHECK(fullLen && headOk && tailOk, "ALAC sérült csomag: teljes hossz (%zu == %zu), eleje=%d, vége=%d",
                  pcm.size() / 2, origPcm.size() / 2, headOk, tailOk);

            // 50 egymást követő hibás csomag korlát: ha az 1. csomag után minden adat 0xFF, nem fut vég nélkül
            auto dmgMany = raw;
            // A 0. csomag után (kb. 12 KB-tól) az mdat maradékát 0xFF-re írjuk
            const size_t afterFirst = std::min(mdatOff + 16384, mdatOff + mdatSize);
            std::fill(dmgMany.begin() + afterFirst, dmgMany.begin() + mdatOff + mdatSize, static_cast<uint8_t>(0xFF));
            const std::string dmgManyPath = u8s(tmpDir / "alac_dmg_many.m4a");
            { std::ofstream f(dmgManyPath, std::ios::binary); f.write(reinterpret_cast<const char*>(dmgMany.data()), static_cast<std::streamsize>(dmgMany.size())); }
            auto dm = openDecoder(dmgManyPath);
            const auto pcmMany = dm ? decodeAll(*dm) : std::vector<float>{};
            CHECK(dm && pcmMany.size() <= origPcm.size(), "ALAC sorozatos sérült csomag: véges és biztonságosan leáll (%zu keret)", pcmMany.size() / 2);
        }
    }

    fs::remove_all(tmpDir, ec);
}

static void testWaveAiff580Fixes() {
    std::printf("[5.8-WA] WAVE és AIFF javítások, ima4 és korlát-ellenőrzések\n");
    const fs::path tmpDir = aq_test::tempRoot("aq_player") / "aq_wa_580_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir);

    auto u8s = [](const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };
    auto writeBin = [&](const std::string& name, const std::vector<uint8_t>& bytes) -> std::string {
        const std::string p = u8s(tmpDir / name);
        std::ofstream f(p, std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return p;
    };
    auto decodeAll = [](AudioDecoder& d) -> std::vector<float> {
        std::vector<float> out, buf(512 * std::max(1u, d.channels()));
        while (true) {
            const size_t n = d.read(buf.data(), 512);
            if (n == 0) break;
            out.insert(out.end(), buf.begin(), buf.begin() + n * d.channels());
            if (out.size() > 1000000) break;
        }
        return out;
    };
    auto pushU16LE = [](std::vector<uint8_t>& v, uint16_t x) {
        v.push_back(uint8_t(x & 0xFF)); v.push_back(uint8_t((x >> 8) & 0xFF));
    };
    auto pushU32LE = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(uint8_t(x & 0xFF)); v.push_back(uint8_t((x >> 8) & 0xFF));
        v.push_back(uint8_t((x >> 16) & 0xFF)); v.push_back(uint8_t((x >> 24) & 0xFF));
    };
    auto pushU64LE = [&](std::vector<uint8_t>& v, uint64_t x) {
        pushU32LE(v, uint32_t(x & 0xFFFFFFFFu)); pushU32LE(v, uint32_t(x >> 32));
    };
    auto pushU16BE = [](std::vector<uint8_t>& v, uint16_t x) {
        v.push_back(uint8_t((x >> 8) & 0xFF)); v.push_back(uint8_t(x & 0xFF));
    };
    auto pushU32BE = [](std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(uint8_t((x >> 24) & 0xFF)); v.push_back(uint8_t((x >> 16) & 0xFF));
        v.push_back(uint8_t((x >> 8) & 0xFF)); v.push_back(uint8_t(x & 0xFF));
    };
    auto pushFourCC = [](std::vector<uint8_t>& v, const char s[4]) {
        v.insert(v.end(), s, s + 4);
    };
    // 44100 Hz IEEE 754 80-bit extended (big-endian)
    static constexpr uint8_t kExt44100[10] = { 0x40, 0x0E, 0xAC, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

    // 1. BW64 + ds64 a fmt után + 24-bites PCM
    {
        std::vector<uint8_t> b;
        pushFourCC(b, "BW64"); pushU32LE(b, 0xFFFFFFFFu); pushFourCC(b, "WAVE");
        pushFourCC(b, "fmt "); pushU32LE(b, 16);
        pushU16LE(b, 1); pushU16LE(b, 2); pushU32LE(b, 44100);
        pushU32LE(b, 44100 * 6); pushU16LE(b, 6); pushU16LE(b, 24);
        pushFourCC(b, "ds64"); pushU32LE(b, 28);
        pushU64LE(b, 100); pushU64LE(b, 24); pushU64LE(b, 4); pushU32LE(b, 0);
        pushFourCC(b, "data"); pushU32LE(b, 0xFFFFFFFFu);
        for (int i = 0; i < 4 * 2; ++i) { b.push_back(0x00); b.push_back(0x00); b.push_back(0x40); } // +0.5
        auto d = openDecoder(writeBin("bw64_ds64_after_fmt.wav", b));
        const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(d && d->channels() == 2 && d->bitsPerSample() == 24 && pcm.size() == 8 && std::fabs(pcm[0] - 0.5f) < 1e-4f,
              "BW64 + ds64 a fmt után: 2ch 24-bit, 4 keret (+0.5)");
    }

    // 2. RF64 hiányzó ds64 chunkkal (adatméret fájlméretből)
    {
        std::vector<uint8_t> b;
        pushFourCC(b, "RF64"); pushU32LE(b, 0xFFFFFFFFu); pushFourCC(b, "WAVE");
        pushFourCC(b, "fmt "); pushU32LE(b, 16);
        pushU16LE(b, 1); pushU16LE(b, 1); pushU32LE(b, 48000);
        pushU32LE(b, 96000); pushU16LE(b, 2); pushU16LE(b, 16);
        pushFourCC(b, "data"); pushU32LE(b, 0xFFFFFFFFu);
        for (int i = 0; i < 8; ++i) pushU16LE(b, 0x4000u);
        auto d = openDecoder(writeBin("rf64_no_ds64.wav", b));
        const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(d && pcm.size() == 8 && std::fabs(pcm[0] - 0.5f) < 1e-4f,
              "RF64 ds64 nélkül: fájlméretből dekódolható (%zu minta)", pcm.size());
    }

    // 3. 48 bájtos WAVE_FORMAT_EXTENSIBLE fmt + 0 méretű data + duplikált fmt (első nyer)
    {
        std::vector<uint8_t> b;
        pushFourCC(b, "RIFF"); pushU32LE(b, 0); pushFourCC(b, "WAVE");
        pushFourCC(b, "fmt "); pushU32LE(b, 48);
        pushU16LE(b, 0xFFFEu); pushU16LE(b, 2); pushU32LE(b, 44100);
        pushU32LE(b, 44100 * 4); pushU16LE(b, 4); pushU16LE(b, 16);
        pushU16LE(b, 30); // cbSize = 30 (22 szabványos + 8 extra)
        pushU16LE(b, 16); pushU32LE(b, 3);
        static constexpr uint8_t kPcmGuid[16] = { 1,0,0,0, 0,0, 16,0, 0x80,0, 0,0xAA,0,0x38,0x9B,0x71 };
        b.insert(b.end(), kPcmGuid, kPcmGuid + 16);
        for (int i = 0; i < 8; ++i) b.push_back(0);
        // Második, hibás 1 csatornás fmt chunk (el kell dobni)
        pushFourCC(b, "fmt "); pushU32LE(b, 16);
        pushU16LE(b, 1); pushU16LE(b, 1); pushU32LE(b, 8000);
        pushU32LE(b, 16000); pushU16LE(b, 2); pushU16LE(b, 16);
        // 0 méretű data chunk, utána 6 sztereó minta
        pushFourCC(b, "data"); pushU32LE(b, 0);
        for (int i = 0; i < 6 * 2; ++i) pushU16LE(b, 0x2000u);
        auto d = openDecoder(writeBin("ext48_zero_twofmt.wav", b));
        const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(d && d->channels() == 2 && d->sampleRate() == 44100 && pcm.size() == 12 && std::fabs(pcm[0] - 0.25f) < 1e-4f,
              "48B extensible fmt + 0 data + duplikált fmt: 2ch 44.1kHz, 6 keret");
    }

    // 4. Érvénytelen PCM bitmélységek elutasítása (WAV 40-bit, AIFF 33/40/64-bit PCM, AIFC fl32 16-bit)
    {
        auto makeBadWav = [&](uint16_t bits) {
            std::vector<uint8_t> b;
            pushFourCC(b, "RIFF"); pushU32LE(b, 60); pushFourCC(b, "WAVE");
            pushFourCC(b, "fmt "); pushU32LE(b, 16);
            pushU16LE(b, 1); pushU16LE(b, 1); pushU32LE(b, 44100);
            pushU32LE(b, 44100 * (bits / 8)); pushU16LE(b, uint16_t(bits / 8)); pushU16LE(b, bits);
            pushFourCC(b, "data"); pushU32LE(b, 16);
            b.resize(b.size() + 16, 0x55);
            return writeBin("bad_wav_" + std::to_string(bits) + ".wav", b);
        };
        auto makeBadAiff = [&](const char* form, uint16_t bits, const char* comp) {
            std::vector<uint8_t> b;
            const uint32_t commSz = comp ? 24u : 18u;
            pushFourCC(b, "FORM"); pushU32BE(b, 4 + 8 + commSz + 8 + 24); pushFourCC(b, form);
            pushFourCC(b, "COMM"); pushU32BE(b, commSz);
            pushU16BE(b, 1); pushU32BE(b, 2); pushU16BE(b, bits);
            b.insert(b.end(), kExt44100, kExt44100 + 10);
            if (comp) { pushFourCC(b, comp); b.push_back(0); b.push_back(0); }
            pushFourCC(b, "SSND"); pushU32BE(b, 24); pushU32BE(b, 0); pushU32BE(b, 0);
            b.resize(b.size() + 16, 0x55);
            return writeBin(std::string("bad_aiff_") + form + "_" + std::to_string(bits) + ".aif", b);
        };
        CHECK(!openDecoder(makeBadWav(40)), "WAV 40-bit PCM elutasítva");
        CHECK(!openDecoder(makeBadAiff("AIFF", 33, nullptr)), "AIFF 33-bit PCM elutasítva");
        CHECK(!openDecoder(makeBadAiff("AIFF", 40, nullptr)), "AIFF 40-bit PCM elutasítva");
        CHECK(!openDecoder(makeBadAiff("AIFF", 64, nullptr)), "AIFF 64-bit PCM elutasítva");
        CHECK(!openDecoder(makeBadAiff("AIFC", 16, "fl32")), "AIFC fl32, hibás mintaméret és nem kijövő adathossz: elutasítva (zaj szólna)");
    }

    // 4b. Ami eddig szólt, az ezután is szóljon: 64 bites egész WAV, túl nagy validBitsPerSample, fl32 rossz mintaméret-mezővel
    {
        std::vector<uint8_t> b;
        pushFourCC(b, "RIFF"); pushU32LE(b, 36 + 32); pushFourCC(b, "WAVE");
        pushFourCC(b, "fmt "); pushU32LE(b, 16);
        pushU16LE(b, 1); pushU16LE(b, 2); pushU32LE(b, 44100); pushU32LE(b, 44100 * 16); pushU16LE(b, 16); pushU16LE(b, 64);
        pushFourCC(b, "data"); pushU32LE(b, 32);
        for (int i = 0; i < 2; ++i) { pushU64LE(b, 0x4000000000000000ull); pushU64LE(b, 0xC000000000000000ull); }
        auto d = openDecoder(writeBin("pcm64.wav", b));
        auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(pcm.size() == 4 && pcm[0] == 0.5f && pcm[1] == -0.5f, "WAV 64 bites egész PCM szól (%zu minta)", pcm.size());

        std::vector<uint8_t> e;
        static constexpr uint8_t kPcmGuid[16] = { 1,0,0,0, 0,0, 16,0, 0x80,0, 0,0xAA,0,0x38,0x9B,0x71 };
        pushFourCC(e, "RIFF"); pushU32LE(e, 60 + 8); pushFourCC(e, "WAVE");
        pushFourCC(e, "fmt "); pushU32LE(e, 40);
        pushU16LE(e, 0xFFFEu); pushU16LE(e, 1); pushU32LE(e, 44100); pushU32LE(e, 88200); pushU16LE(e, 2); pushU16LE(e, 16);
        pushU16LE(e, 22); pushU16LE(e, 24); pushU32LE(e, 4); e.insert(e.end(), kPcmGuid, kPcmGuid + 16);
        pushFourCC(e, "data"); pushU32LE(e, 8);
        for (int i = 0; i < 4; ++i) pushU16LE(e, 0x4000u);
        d = openDecoder(writeBin("validbits.wav", e));
        pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(pcm.size() == 4 && pcm[0] == 0.5f, "WAV: a tárolónál nagyobb validBitsPerSample nem hiba");

        std::vector<uint8_t> f;
        pushFourCC(f, "FORM"); pushU32BE(f, 4 + 8 + 24 + 8 + 16); pushFourCC(f, "AIFC");
        pushFourCC(f, "COMM"); pushU32BE(f, 24); pushU16BE(f, 1); pushU32BE(f, 2); pushU16BE(f, 16);
        f.insert(f.end(), kExt44100, kExt44100 + 10); pushFourCC(f, "fl32"); f.push_back(0); f.push_back(0);
        pushFourCC(f, "SSND"); pushU32BE(f, 16); pushU32BE(f, 0); pushU32BE(f, 0);
        pushU32BE(f, 0x3F000000u); pushU32BE(f, 0xBF000000u);
        d = openDecoder(writeBin("fl32_16.aifc", f));
        pcm = d ? decodeAll(*d) : std::vector<float>{};
        CHECK(pcm.size() == 2 && pcm[0] == 0.5f && pcm[1] == -0.5f, "AIFC fl32 hibás mintaméret-mezővel, kijövő adathosszal szól");
    }

    // 4c. Üres data után metaadat: nem szólal meg zajként; lezáratlan (csak a hang kezdetéig tartó) fejlécnél a hang szól
    {
        auto wav = [&](const char* name, uint32_t riff, bool list) {
            std::vector<uint8_t> b;
            pushFourCC(b, "RIFF"); pushU32LE(b, riff); pushFourCC(b, "WAVE");
            pushFourCC(b, "fmt "); pushU32LE(b, 16);
            pushU16LE(b, 1); pushU16LE(b, 1); pushU32LE(b, 44100); pushU32LE(b, 88200); pushU16LE(b, 2); pushU16LE(b, 16);
            pushFourCC(b, "data"); pushU32LE(b, 0);
            if (list) { pushFourCC(b, "LIST"); pushU32LE(b, 16); b.resize(b.size() + 16, 0x55); b.resize(b.size() + 32, 0x7F); }
            else for (int i = 0; i < 8; ++i) pushU16LE(b, 0x4000u);
            auto d = openDecoder(writeBin(name, b));
            return d ? decodeAll(*d).size() : size_t{ 0 };
        };
        CHECK(wav("ures_list.wav", 60, true) == 0, "üres data + LIST + idegen adat a végén: nincs hang");
        CHECK(wav("ures_list0.wav", 0, true) == 0, "üres data + LIST, 0-s fejlécmérettel: nincs hang");
        CHECK(wav("lezaratlan.wav", 36, false) == 8, "lezáratlan fejléc (36): a hang a fájl végéig szól");
    }

    // 5. AIFF-C QuickTime kódok (none, twos, in24, 42n1), rövid/nem-kipárnázott COMM, duplikált COMM/SSND
    {
        auto makeAifc = [&](const std::string& name, const char* form, const char* comp, uint16_t bits,
                            const std::vector<uint8_t>& ssndPayload, bool omitNameByte = false, bool unpaddedName = false,
                            bool dupCommSsnd = false) {
            std::vector<uint8_t> b;
            std::vector<uint8_t> comm;
            pushU16BE(comm, 1); pushU32BE(comm, 2); pushU16BE(comm, bits);
            comm.insert(comm.end(), kExt44100, kExt44100 + 10);
            if (comp) {
                pushFourCC(comm, comp);
                if (!omitNameByte) {
                    if (unpaddedName) { comm.push_back(4); comm.insert(comm.end(), { 't','e','s','t' }); } // 27 bájt (páratlan, pad nélkül!)
                    else { comm.push_back(0); comm.push_back(0); }
                }
            }
            pushFourCC(b, "FORM"); pushU32BE(b, 0); pushFourCC(b, form);
            pushFourCC(b, "COMM"); pushU32BE(b, uint32_t(comm.size()));
            b.insert(b.end(), comm.begin(), comm.end());
            // unpaddedName esetén szándékosan nem teszünk 0x00 pad bájtot!
            if (dupCommSsnd) {
                pushFourCC(b, "COMM"); pushU32BE(b, 18);
                pushU16BE(b, 2); pushU32BE(b, 1); pushU16BE(b, 16);
                b.insert(b.end(), kExt44100, kExt44100 + 10);
            }
            pushFourCC(b, "SSND"); pushU32BE(b, uint32_t(8 + ssndPayload.size()));
            pushU32BE(b, 0); pushU32BE(b, 0);
            b.insert(b.end(), ssndPayload.begin(), ssndPayload.end());
            if (ssndPayload.size() & 1u) b.push_back(0);
            if (dupCommSsnd) {
                pushFourCC(b, "SSND"); pushU32BE(b, 12); pushU32BE(b, 0); pushU32BE(b, 0);
                b.insert(b.end(), { 0x7F, 0xFF, 0x7F, 0xFF });
            }
            const uint32_t fsz = uint32_t(b.size() - 8);
            b[4] = uint8_t(fsz >> 24); b[5] = uint8_t(fsz >> 16); b[6] = uint8_t(fsz >> 8); b[7] = uint8_t(fsz);
            return writeBin(name, b);
        };
        const std::vector<uint8_t> pcm16be = { 0x40, 0x00, 0xC0, 0x00 }; // +0.5, -0.5
        const std::vector<uint8_t> pcm24be = { 0x40, 0x00, 0x00, 0xC0, 0x00, 0x00 };
        const std::vector<uint8_t> pcm24le = { 0x00, 0x00, 0x40, 0x00, 0x00, 0xC0 };

        auto checkTwo = [&](const std::string& path, const char* label) {
            auto d = openDecoder(path);
            const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
            CHECK(d && d->channels() == 1 && pcm.size() == 2 &&
                  std::fabs(pcm[0] - 0.5f) < 1e-4f && std::fabs(pcm[1] + 0.5f) < 1e-4f, "%s", label);
        };
        checkTwo(makeAifc("qt_none.aifc", "AIFC", "none", 16, pcm16be), "AIFC kisbetűs 'none' 16-bit");
        checkTwo(makeAifc("qt_twos.aifc", "AIFC", "twos", 16, pcm16be), "AIFC QuickTime 'twos' 16-bit");
        checkTwo(makeAifc("qt_in24.aifc", "AIFC", "in24", 16, pcm24be), "AIFC QuickTime 'in24' 24-bit BE");
        checkTwo(makeAifc("qt_42n1.aifc", "AIFC", "42n1", 24, pcm24le), "AIFC QuickTime '42n1' 24-bit LE");
        checkTwo(makeAifc("dmg_no_name.aifc", "AIFC", "NONE", 16, pcm16be, true, false, false), "AIFC COMM név-bájt nélkül");
        checkTwo(makeAifc("dmg_unpadded.aifc", "AIFC", "NONE", 16, pcm16be, false, true, false), "AIFC COMM nem kipárnázott névvel");
        checkTwo(makeAifc("dmg_short.aifc", "AIFC", nullptr, 16, pcm16be), "AIFC 18 bájtos rövid COMM");
        checkTwo(makeAifc("dmg_aiff_sowt.aif", "AIFF", "sowt", 16, pcm16be), "AIFF AIFC-stílusú COMM-mal (BE PCM marad)");
        checkTwo(makeAifc("dmg_dup.aifc", "AIFC", "NONE", 16, pcm16be, false, false, true), "AIFC duplikált COMM és SSND (első nyer)");
    }

    // 6. Apple QuickTime AIFF-C 'ima4' dekódolás + seek
    {
        std::vector<uint8_t> b;
        pushFourCC(b, "FORM"); pushU32BE(b, 0); pushFourCC(b, "AIFC");
        pushFourCC(b, "COMM"); pushU32BE(b, 24);
        pushU16BE(b, 2); pushU32BE(b, 2); pushU16BE(b, 16); // 2 csatorna, 2 csomag = 128 keret
        b.insert(b.end(), kExt44100, kExt44100 + 10);
        pushFourCC(b, "ima4"); b.push_back(0); b.push_back(0);
        pushFourCC(b, "SSND"); pushU32BE(b, 8 + 2 * 2 * 34); pushU32BE(b, 0); pushU32BE(b, 0);
        // 2 csomag × 2 csatorna × 34 bájt: ch0 predictor=+0x2000 (stepIdx=0), ch1 predictor=-0x2000 (stepIdx=0), 0 nibble-ök
        for (int pkt = 0; pkt < 2; ++pkt) {
            b.push_back(0x20); b.push_back(0x00); b.insert(b.end(), 32, 0x00); // ch0
            b.push_back(0xE0); b.push_back(0x00); b.insert(b.end(), 32, 0x00); // ch1
        }
        const uint32_t fsz = uint32_t(b.size() - 8);
        b[4] = uint8_t(fsz >> 24); b[5] = uint8_t(fsz >> 16); b[6] = uint8_t(fsz >> 8); b[7] = uint8_t(fsz);
        auto d = openDecoder(writeBin("qt_ima4_2ch.aifc", b));
        const auto pcm = d ? decodeAll(*d) : std::vector<float>{};
        bool seekOk = false;
        if (d && pcm.size() == 128 * 2) {
            std::vector<float> sbuf(16 * 2);
            seekOk = d->seek(70) && d->read(sbuf.data(), 16) == 16 &&
                     std::fabs(sbuf[0] - pcm[70 * 2]) < 1e-6f && std::fabs(sbuf[1] - pcm[70 * 2 + 1]) < 1e-6f;
        }
        CHECK(d && d->channels() == 2 && d->totalFrames() == 128 && d->bitsPerSample() == 0 && pcm.size() == 256 &&
              pcm[0] > 0.2f && pcm[1] < -0.2f && seekOk,
              "AIFC QuickTime 'ima4' 2ch dekódolás (128 keret) és seek");
    }

    // 7. Korlát-ellenőrzések (rosszindulatúan nagy / alulcsorduló hosszok és darabszámok)
    {
        // 7a. fmt cbSize > chunkSize - 18 (alulcsordulás / túlolvasás védelem)
        std::vector<uint8_t> b1;
        pushFourCC(b1, "RIFF"); pushU32LE(b1, 44); pushFourCC(b1, "WAVE");
        pushFourCC(b1, "fmt "); pushU32LE(b1, 20);
        pushU16LE(b1, 0xFFFEu); pushU16LE(b1, 2); pushU32LE(b1, 44100);
        pushU32LE(b1, 176400); pushU16LE(b1, 4); pushU16LE(b1, 16);
        pushU16LE(b1, 60000); // cbSize >> 20-18!
        pushFourCC(b1, "data"); pushU32LE(b1, 4); pushU32LE(b1, 0);
        CHECK(!openDecoder(writeBin("bounds_fmt_cbsize.wav", b1)), "Korlát: túl nagy fmt cbSize elutasítva");

        // 7b. Túl rövid ds64 (< 24 bájt)
        std::vector<uint8_t> b2;
        pushFourCC(b2, "RF64"); pushU32LE(b2, 0xFFFFFFFFu); pushFourCC(b2, "WAVE");
        pushFourCC(b2, "ds64"); pushU32LE(b2, 8); pushU64LE(b2, 0);
        pushFourCC(b2, "fmt "); pushU32LE(b2, 16);
        pushU16LE(b2, 1); pushU16LE(b2, 1); pushU32LE(b2, 44100);
        pushU32LE(b2, 88200); pushU16LE(b2, 2); pushU16LE(b2, 16);
        pushFourCC(b2, "data"); pushU32LE(b2, 4); pushU32LE(b2, 0);
        CHECK(!openDecoder(writeBin("bounds_short_ds64.wav", b2)), "Korlát: 24 bájtnál rövidebb ds64 elutasítva");

        // 7c. AIFC ima4 túl sok csatorna (>16) elutasítva, és hatalmas commPackets (0xFFFFFFFF) SSND-hez vágva
        std::vector<uint8_t> b3;
        pushFourCC(b3, "FORM"); pushU32BE(b3, 60); pushFourCC(b3, "AIFC");
        pushFourCC(b3, "COMM"); pushU32BE(b3, 24);
        pushU16BE(b3, 65); pushU32BE(b3, 1); pushU16BE(b3, 16);
        b3.insert(b3.end(), kExt44100, kExt44100 + 10);
        pushFourCC(b3, "ima4"); b3.push_back(0); b3.push_back(0);
        pushFourCC(b3, "SSND"); pushU32BE(b3, 16); pushU32BE(b3, 0); pushU32BE(b3, 0);
        b3.resize(b3.size() + 8, 0);
        CHECK(!openDecoder(writeBin("bounds_ima4_65ch.aifc", b3)), "Korlát: ima4 65 csatorna elutasítva");

        std::vector<uint8_t> b4;
        pushFourCC(b4, "FORM"); pushU32BE(b4, 86); pushFourCC(b4, "AIFC");
        pushFourCC(b4, "COMM"); pushU32BE(b4, 24);
        pushU16BE(b4, 1); pushU32BE(b4, 0xFFFFFFFFu); pushU16BE(b4, 16);
        b4.insert(b4.end(), kExt44100, kExt44100 + 10);
        pushFourCC(b4, "ima4"); b4.push_back(0); b4.push_back(0);
        pushFourCC(b4, "SSND"); pushU32BE(b4, 8 + 34); pushU32BE(b4, 0); pushU32BE(b4, 0);
        b4.resize(b4.size() + 34, 0);
        auto d4 = openDecoder(writeBin("bounds_ima4_huge_pkts.aifc", b4));
        CHECK(d4 && d4->totalFrames() == 64, "Korlát: ima4 0xFFFFFFFF csomagszám a tényleges SSND-hez vágva (%llu)",
              static_cast<unsigned long long>(d4 ? d4->totalFrames() : 0));

        // 7d. 70000 üres JUNK chunk: nem fut vég nélkül, elutasítva a 65536-os chunk-korláttal
        std::vector<uint8_t> b5;
        b5.reserve(12 + 70000 * 8);
        pushFourCC(b5, "RIFF"); pushU32LE(b5, 4 + 70000 * 8); pushFourCC(b5, "WAVE");
        for (int i = 0; i < 70000; ++i) { pushFourCC(b5, "JUNK"); pushU32LE(b5, 0); }
        CHECK(!openDecoder(writeBin("bounds_many_chunks.wav", b5)), "Korlát: >65536 chunk elutasítva");
    }

    fs::remove_all(tmpDir, ec);
}

// Sztereó: [from, to) csend, a széleken legfeljebb 5 ms-os, a csend felé csak halkuló átmenet, minden más minta bitre az eredeti
static std::string softGap(const std::vector<float>& x, const std::vector<float>& ref, size_t from, size_t to, uint32_t rate) {
    if (x.size() != ref.size()) return "más hossz: " + std::to_string(x.size() / 2) + " / " + std::to_string(ref.size() / 2);
    const size_t total = ref.size() / 2, fade = rate / 200;
    for (size_t i = from * 2; i < to * 2; ++i) if (x[i] != 0.0f) return "nem csend: " + std::to_string(i / 2);
    const size_t a = from > fade ? from - fade : 0, b = std::min(total, to + fade);
    for (size_t i = 0; i < x.size(); ++i)
        if ((i < a * 2 || i >= b * 2) && x[i] != ref[i]) return "az ép rész változott: " + std::to_string(i / 2);
    for (int side = 0; side < 2; ++side) {
        const size_t n = side ? b - to : from - a;
        double lowest = 1.0;
        for (size_t k = 0; k < n * 2; ++k) {                       // a széltől a csend felé haladva
            const size_t i = side ? b * 2 - 1 - k : a * 2 + k;
            if (std::fabs(ref[i]) < 0.05f) continue;
            const double g = x[i] / static_cast<double>(ref[i]);
            if (g > lowest + 1e-4 || g < 0.0) return "nem egyenletes átmenet: " + std::to_string(i / 2);
            lowest = std::min(lowest, g);
        }
        if (n > 0 && lowest > 0.01) return "kemény vágás a(z) " + std::string(side ? "végén" : "elején") + " (" + std::to_string(lowest) + ")";
    }
    return {};
}

/**
 * 5.8.0, 4. lépés: a sérült részek helye és lágy széle (ALAC, WavPack), hosszú ALAC-csomag, hibás mérettábla, .mp2 és RIFF-be
 * csomagolt MPEG hang. Az adat a tests/data saját fájljaiból és itt összerakott bájtokból készül.
 */
static void testDamage580Fixes() {
    std::printf("[5.8-S] Sérült részek lágy szélei, ALAC-csomaghossz, .mp2 és RIFF-be csomagolt MPEG hang\n");
    using Bytes = std::vector<uint8_t>;
    const fs::path tmpDir = aq_test::tempRoot("aq_player") / "aq_serult_580";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);
    const auto write = [&](const char* name, const Bytes& b) {
        const auto s = (tmpDir / name).u8string();
        const std::string path(s.begin(), s.end());
        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        return path;
    };
    // A teljes fájl, a megadott adagokban olvasva
    const auto readAll = [](AudioDecoder* d, size_t chunk = 1000) {
        std::vector<float> out;
        if (!d) return out;
        std::vector<float> buf(chunk * d->channels());
        for (size_t n; out.size() < 4000000 && (n = d->read(buf.data(), chunk)) > 0;) out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n * d->channels()));
        return out;
    };

    // --- 1. ALAC. A tesztfájl 11 csomagja (10 × 4096 + 3140 keret) egymás után áll az mdat-ban.
    const Bytes m4a = readFile(kData + "/player_stereo44.m4a");
    const auto boxAt = [&](const char* name) { return static_cast<size_t>(std::search(m4a.begin(), m4a.end(), name, name + 4) - m4a.begin()); };
    const size_t stsz = boxAt("stsz"), stco = boxAt("stco"), stsc = boxAt("stsc");
    const auto u32At = [&](size_t p) { return (uint32_t(m4a[p]) << 24) | (uint32_t(m4a[p + 1]) << 16) | (uint32_t(m4a[p + 2]) << 8) | m4a[p + 3]; };
    const auto alacRef = readAll(openDecoder(kData + "/player_stereo44.m4a").get());
    if (stsz + 60 < m4a.size() && stco + 60 < m4a.size() && stsc + 20 < m4a.size() && u32At(stsz + 12) == 11 && alacRef.size() == 44100 * 2) {
        const auto pktOff = [&](size_t i) { return static_cast<size_t>(u32At(stco + 12 + 4 * i)); };
        for (const size_t pkt : { size_t(4), size_t(0), size_t(10) }) {
            Bytes b = m4a;
            b[pktOff(pkt)] = 0x21;          // sztereó elem, de a fenntartott bitjei nem nullák
            b[pktOff(pkt) + 1] = 0xFF;
            const std::string f = write("alac_serult.m4a", b);
            const size_t from = pkt * 4096, to = std::min<size_t>(44100, from + 4096);
            auto d = openDecoder(f);
            const auto x = readAll(d.get());
            const std::string why = d ? softGap(x, alacRef, from, to, 44100) : "nem nyílik meg";
            CHECK(why.empty(), "ALAC, %zu. csomag sérült: a hely megmarad, a szélek lágyak %s", pkt + 1, why.c_str());
            // Tekerés a sérült csomag közepére: onnan ugyanaz szól, mint folyamatos olvasásnál
            const size_t at = from + 1000;
            const bool sought = d && d->seek(at);
            const auto y = readAll(sought ? d.get() : nullptr, 777);
            CHECK(sought && x.size() == y.size() + at * 2 && std::equal(y.begin(), y.end(), x.begin() + static_cast<std::ptrdiff_t>(at * 2)),
                  "ALAC: tekerés a sérült %zu. csomagba", pkt + 1);
        }
        {
            // Záró jellel kezdődő csomag: eddig az előző csomag hangja szólt meg újra
            Bytes b = m4a;
            b[pktOff(5)] = b[pktOff(5) + 1] = 0xE0;
            const std::string f = write("alac_ures.m4a", b);
            const auto x = readAll(openDecoder(f).get());
            const std::string why = softGap(x, alacRef, 5 * 4096, 6 * 4096, 44100);
            CHECK(why.empty(), "ALAC: hang nélküli csomag helyén csend, nem a régi hang %s", why.c_str());
        }
        {
            // Egy darabban (chunk) mind a 11 csomag, és a táblában a 4. csomag 10 bájttal rövidebb: a többi is elcsúszna
            Bytes b = m4a;
            b[stsc + 19] = 11;
            b[stco + 11] = 1;
            const auto whole = readAll(openDecoder(write("alac_egy_darab.m4a", b)).get());
            const uint32_t sz = u32At(stsz + 16 + 3 * 4) - 10;
            b[stsz + 16 + 3 * 4 + 2] = static_cast<uint8_t>(sz >> 8);
            b[stsz + 16 + 3 * 4 + 3] = static_cast<uint8_t>(sz);
            const auto x = readAll(openDecoder(write("alac_rovid_meret.m4a", b)).get());
            CHECK(whole == alacRef && x == alacRef, "ALAC: hibás méret a táblában, a hang mégis hiánytalan (%zu / %zu keret)", x.size() / 2, alacRef.size() / 2);
        }
        {
            Bytes b = m4a;
            for (size_t i = 0; i < 11; ++i) { b[pktOff(i)] = 0x21; b[pktOff(i) + 1] = 0xFF; }
            CHECK(!openDecoder(write("alac_mind_rossz.m4a", b)), "ALAC: ha egyetlen ép csomag sincs, nem nyílik meg");
        }
    } else {
        CHECK(false, "az ALAC-tesztfájl szerkezete nem a várt");
    }

    // 70 000 keretes ALAC-csomag (CAF, tömörítetlen elem): a hossz a szabvány szerint nem korlátozott 65 536-ra
    for (const uint32_t frames : { 70000u, 300000u }) {
        Bytes pkt;
        uint32_t acc = 0; int nb = 0;
        const auto put = [&](uint32_t v, int bits) {
            for (int i = bits - 1; i >= 0; --i) { acc = (acc << 1) | ((v >> i) & 1u); if (++nb == 8) { pkt.push_back(static_cast<uint8_t>(acc)); acc = 0; nb = 0; } }
        };
        const auto sample = [](uint32_t i, int c) { return static_cast<int16_t>((i * (c ? 37u : 91u)) & 0x3FFFu); };
        put(1, 3); put(0, 4); put(0, 12); put(0, 1); put(0, 2); put(1, 1);   // CPE, teljes hossz, eltolás nélkül, tömörítetlen
        for (uint32_t i = 0; i < frames; ++i) for (int c = 0; c < 2; ++c) put(static_cast<uint16_t>(sample(i, c)), 16);
        put(7, 3);
        while (nb) put(0, 1);
        Bytes b, desc, kuki, pakt;
        const auto id = [](Bytes& v, const char* s) { v.insert(v.end(), s, s + 4); };
        const auto chunk = [&](const char* name, const Bytes& body) { id(b, name); be32(b, 0); be32(b, static_cast<uint32_t>(body.size())); b.insert(b.end(), body.begin(), body.end()); };
        id(b, "caff"); be32(b, 0x00010000);
        desc = { 0x40, 0xE5, 0x88, 0x80, 0, 0, 0, 0 };                        // 44100,0
        id(desc, "alac"); be32(desc, 1); be32(desc, 0); be32(desc, frames); be32(desc, 2); be32(desc, 0);
        be32(kuki, frames); kuki.insert(kuki.end(), { 0, 16, 40, 10, 14, 2, 0, 255 }); be32(kuki, 0); be32(kuki, 0); be32(kuki, 44100);
        be32(pakt, 0); be32(pakt, 1); be32(pakt, 0); be32(pakt, frames); be32(pakt, 0); be32(pakt, 0);
        const uint32_t n = static_cast<uint32_t>(pkt.size());
        for (int s = 21; s >= 0; s -= 7) pakt.push_back(static_cast<uint8_t>(((n >> s) & 0x7Fu) | (s ? 0x80u : 0u)));
        chunk("desc", desc); chunk("kuki", kuki); chunk("pakt", pakt);
        pkt.insert(pkt.begin(), 4, 0);                                        // a „data” elején 4 bájt szerkesztésszámláló
        chunk("data", pkt);
        auto d = openDecoder(write("alac_hosszu.caf", b));
        if (frames > 262144) { CHECK(!d, "ALAC: a %u keretes csomag a korlát fölött van", frames); continue; }
        const auto x = readAll(d.get());
        bool same = x.size() == static_cast<size_t>(frames) * 2;
        for (uint32_t i = 0; same && i < frames; ++i) same = x[i * 2] == sample(i, 0) / 32768.0f && x[i * 2 + 1] == sample(i, 1) / 32768.0f;
        CHECK(same, "ALAC: %u keretes csomag hibátlanul (%zu keret)", frames, x.size() / 2);
    }

    // --- 2. WavPack. A tesztfájl 4 blokk, egyenként 11 025 keret.
    const Bytes wv = readFile(kData + "/player_stereo44.wv");
    const auto le32 = [](const Bytes& v, size_t p) { return v[p] | (uint32_t(v[p + 1]) << 8) | (uint32_t(v[p + 2]) << 16) | (uint32_t(v[p + 3]) << 24); };
    std::vector<size_t> blk;
    for (size_t p = 0; p + 32 <= wv.size() && std::memcmp(wv.data() + p, "wvpk", 4) == 0; p += 8 + le32(wv, p + 4)) blk.push_back(p);
    const auto wvRef = readAll(openDecoder(kData + "/player_stereo44.wv").get());
    {
        // Ép fájl: bitre a könyvtár közvetlen kimenete
        char err[80] = {};
        WavpackContext* w = WavpackOpenFileInput((kData + "/player_stereo44.wv").c_str(), err, 0, 0);
        std::vector<int32_t> raw(44100 * 2);
        const uint32_t n = w ? WavpackUnpackSamples(w, raw.data(), 44100) : 0;
        bool same = n == 44100 && wvRef.size() == raw.size();
        for (size_t i = 0; same && i < raw.size(); ++i) same = wvRef[i] == static_cast<float>(raw[i]) / 32768.0f;
        if (w) WavpackCloseFile(w);
        CHECK(same, "WavPack: az ép fájl bitre a könyvtár kimenete (%zu keret)", wvRef.size() / 2);
    }
    if (blk.size() == 4 && wvRef.size() == 44100 * 2) {
        enum { Flip, FlipValidSum, CutOut };
        const auto damage = [&](size_t i, int how) {
            Bytes b = wv;
            const size_t len = 8 + le32(wv, blk[i] + 4);
            if (how == CutOut) { b.erase(b.begin() + static_cast<std::ptrdiff_t>(blk[i]), b.begin() + static_cast<std::ptrdiff_t>(blk[i] + len)); return b; }
            b[blk[i] + len / 2] ^= 0x08;
            if (how == FlipValidSum) {      // a blokk összege jó, csak a kibontott hangé nem: ez a 4-es változat fájljainál szokásos
                uint32_t sum = 0xFFFFFFFFu;
                const size_t at = blk[i] + len - 4;
                for (size_t p = blk[i]; p < at - 2; p += 2) sum = sum * 3 + b[p] + (uint32_t(b[p + 1]) << 8);
                for (int k = 0; k < 4; ++k) b[at + static_cast<size_t>(k)] = static_cast<uint8_t>(sum >> (8 * k));
            }
            return b;
        };
        const char* const what[] = { "bithiba", "bithiba jó blokkösszeggel", "hiányzó blokk" };
        for (const auto& [i, how] : std::vector<std::pair<size_t, int>>{ { 1, Flip }, { 0, Flip }, { 3, Flip }, { 2, FlipValidSum }, { 2, CutOut }, { 3, CutOut } }) {
            const std::string f = write("wv_serult.wv", damage(i, how));
            const size_t from = i * 11025, to = from + 11025;
            auto d = openDecoder(f);
            const auto x = readAll(d.get(), 1000);
            std::string why = d ? softGap(x, wvRef, from, to, 44100) : "nem nyílik meg";
            if (d && d->totalFrames() != 44100) why += " (kiírt hossz: " + std::to_string(d->totalFrames()) + ")";
            CHECK(why.empty(), "WavPack, %zu. blokk, %s: a hely megmarad, a szélek lágyak %s", i + 1, what[how], why.c_str());
            auto small = openDecoder(f);
            CHECK(readAll(small.get(), 37) == x, "WavPack: az olvasás adagjától nem függ (%zu. blokk)", i + 1);
            for (const size_t at : { from + 5000, from == 0 ? size_t(0) : from - 3000 }) {
                const bool sought = d && d->seek(at);
                const auto y = readAll(sought ? d.get() : nullptr, 777);
                CHECK(sought && x.size() == y.size() + at * 2 && std::equal(y.begin(), y.end(), x.begin() + static_cast<std::ptrdiff_t>(at * 2)),
                      "WavPack: tekerés a(z) %zu. keretre (%zu. blokk, %s)", at, i + 1, what[how]);
            }
        }
        // Félbevágott fájl: a vége nincs csenddel pótolva
        Bytes cut(wv.begin(), wv.begin() + static_cast<std::ptrdiff_t>(blk[2] + 4000));
        const auto x = readAll(openDecoder(write("wv_vagott.wv", cut)).get());
        CHECK(x.size() == 22050 * 2 && std::equal(x.begin(), x.end(), wvRef.begin()), "WavPack: félbevágott fájl az ép blokkok végéig szól (%zu keret)", x.size() / 2);
    } else {
        CHECK(false, "a WavPack-tesztfájl szerkezete nem a várt (%zu blokk)", blk.size());
    }

    // --- 3. MPEG Layer II és RIFF-be csomagolt MPEG hang
    const auto riff = [&](uint16_t tag, const Bytes& body, uint32_t dataLen) {
        Bytes b;
        const auto id = [&](const char* s) { b.insert(b.end(), s, s + 4); };
        const auto n = [&](uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); };
        id("RIFF"); n(static_cast<uint32_t>(4 + 8 + 30 + 8 + body.size() + 12), 4); id("WAVE");
        id("fmt "); n(30, 4); n(tag, 2); n(2, 2); n(44100, 4); n(16000, 4); n(1, 2); n(0, 2); n(12, 2); n(0, 4); n(0, 4); n(0, 4);
        id("data"); n(dataLen, 4); b.insert(b.end(), body.begin(), body.end());
        if (body.size() & 1) b.push_back(0);
        id("LIST"); n(4, 4); id("INFO");
        return b;
    };
    {
        // Saját Layer II folyam: 48 kHz, sztereó, 192 kbit/s, 576 bájtos keretek; csak a legalsó sáv szól (15 szint, 4 bit)
        Bytes mp2;
        constexpr int kFrames = 20;
        for (int f = 0; f < kFrames; ++f) {
            Bytes fr;
            uint32_t acc = 0; int nb = 0;
            const auto put = [&](uint32_t v, int bits) {
                for (int i = bits - 1; i >= 0; --i) { acc = (acc << 1) | ((v >> i) & 1u); if (++nb == 8) { fr.push_back(static_cast<uint8_t>(acc)); acc = 0; nb = 0; } }
            };
            put(0xFFFDA400u, 32);
            for (int sb = 0; sb < 27; ++sb) for (int c = 0; c < 2; ++c) put(sb == 0 ? 3 : 0, sb < 11 ? 4 : sb < 23 ? 3 : 2);
            for (int c = 0; c < 2; ++c) put(2, 2);     // egy léptékszorzó a teljes keretre
            for (int c = 0; c < 2; ++c) put(9, 6);
            for (int s = 0; s < 36; s += 3) for (int c = 0; c < 2; ++c) for (int k = 0; k < 3; ++k) put(((s + k) / 6) & 1 ? 12 : 2, 4);
            while (nb) put(0, 1);
            fr.resize(576, 0);
            mp2.insert(mp2.end(), fr.begin(), fr.end());
        }
        const auto level = [](const std::vector<float>& v) { double e = 0; float p = 0; for (float s : v) { e += double(s) * s; p = std::max(p, std::fabs(s)); } return std::make_pair(v.empty() ? 0.0 : std::sqrt(e / static_cast<double>(v.size())), p); };
        const std::string f = write("layer2.mp2", mp2);
        auto d = openDecoder(f);
        const auto x = readAll(d.get());
        const auto [rms, peak] = level(x);
        CHECK(isSupportedFile(f) && isSupportedFile("A.MP2") && d && d->sampleRate() == 48000 && d->channels() == 2 && d->totalFrames() == kFrames * 1152u &&
              x.size() == kFrames * 1152u * 2 && rms > 0.02 && peak < 1.0f,
              ".mp2 (Layer II): %zu keret, effektív %.3f, csúcs %.3f", x.size() / 2, rms, peak);
        const auto y = readAll(openDecoder(write("layer2.wav", riff(0x0050, mp2, static_cast<uint32_t>(mp2.size())))).get());
        CHECK(!x.empty() && x == y, "RIFF-be csomagolt Layer II (0x0050): ugyanaz a hang (%zu keret)", y.size() / 2);
    }
    {
        const Bytes mp3 = readFile(kData + "/player_stereo44.mp3");
        auto ref = openDecoder(kData + "/player_stereo44.mp3");
        const auto x = readAll(ref.get());
        for (const uint32_t len : { static_cast<uint32_t>(mp3.size()), 0xFFFFFFFFu }) {
            const std::string f = write("mp3.wav", riff(0x0055, mp3, len));
            auto d = openDecoder(f), quick = openDecoder(f, nullptr, true);
            const auto y = readAll(d.get());
            const bool head = d && quick && ref && d->sampleRate() == 44100 && d->channels() == 2 && d->bitsPerSample() == 0 && d->totalFrames() == ref->totalFrames();
            // Hibás (túl nagy) hosszal a hang utáni LIST-blokk is a folyamban marad: nem szólalhat meg
            const bool same = !x.empty() && y == x;
            bool sought = d && d->seek(20000);
            const auto z = readAll(sought ? d.get() : nullptr);
            sought = sought && z.size() + 40000 == y.size() && std::equal(z.begin(), z.end(), y.begin() + 40000);
            CHECK(head && same && sought, "RIFF-be csomagolt MP3 (0x0055, data: %u): fejléc=%d, hang=%d, tekerés=%d", len, head, same, sought);
        }
        Bytes junk(4000, 0x11);
        CHECK(!openDecoder(write("szemet.wav", riff(0x0055, junk, 4000))) && !openDecoder(write("mas.wav", riff(0x0161, mp3, static_cast<uint32_t>(mp3.size())))),
              "RIFF: MP3-nak jelölt szemét és más kódolás nem nyílik meg");
    }
    fs::remove_all(tmpDir, ec);
}

/**
 * 5.8.0: Monkey's Audio. A tests/data „ape_*.ape” fájljai a hivatalos kódoló magjával készültek (13.74); a várt hang a
 * player_stereo44 felvétel eleje, illetve az itt is kiszámolt jel. A keretek a tesztben rövidek (4096 minta).
 */
static void testApe580() {
    std::printf("[5.8-A] Monkey's Audio (.ape)\n");
    using Bytes = std::vector<uint8_t>;
    const fs::path tmpDir = aq_test::tempRoot("aq_player") / "aq_ape_580";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);
    const auto write = [&](const char* name, const Bytes& b) {
        const std::string path = (tmpDir / name).string();
        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        return path;
    };
    const auto readAll = [](AudioDecoder* d, size_t chunk = 1000) {
        std::vector<float> out;
        if (!d) return out;
        std::vector<float> buf(chunk * d->channels());
        for (size_t n; out.size() < 4000000 && (n = d->read(buf.data(), chunk)) > 0;) out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n * d->channels()));
        return out;
    };
    const auto le32 = [](const Bytes& v, size_t p) { return v[p] | (uint32_t(v[p + 1]) << 8) | (uint32_t(v[p + 2]) << 16) | (uint32_t(v[p + 3]) << 24); };
    const auto put = [](Bytes& v, size_t p, uint32_t x, int n) { for (int i = 0; i < n; ++i) v[p + static_cast<size_t>(i)] = static_cast<uint8_t>(x >> (8 * i)); };
    const auto app = [](Bytes& v, uint32_t x, int n) { for (int i = 0; i < n; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); };

    const std::string file = kData + "/ape_stereo16.ape";
    const Bytes ape = readFile(file);
    std::vector<float> ref = readAll(openDecoder(kData + "/player_stereo44.wv").get());
    constexpr size_t kPer = 4096, kTotal = 10240, kTable = 52 + 24;   // 3 keret; a tábla a leíró és a fejléc után
    if (ape.size() < 200 || ref.size() < kTotal * 2 || le32(ape, 8) != 52 || le32(ape, 12) != 24 || le32(ape, 52 + 4) != kPer || le32(ape, 52 + 12) != 3) {
        CHECK(false, "az APE-tesztfájl hiányzik, vagy a szerkezete nem a várt");
        return;
    }
    ref.resize(kTotal * 2);
    const auto frameAt = [&](size_t k) { return static_cast<size_t>(le32(ape, kTable + 4 * k)); };

    // --- 1. Ép fájl: bitre azonos, bármilyen adagban, memóriából is; tekerés
    {
        auto d = openDecoder(file);
        const auto x = readAll(d.get());
        CHECK(d && isSupportedFile("A.APE") && d->sampleRate() == 44100 && d->channels() == 2 && d->bitsPerSample() == 16 && d->totalFrames() == kTotal && x == ref,
              "16 bites sztereó: bitre az eredeti (%zu keret)", x.size() / 2);
        struct CountingSource final : ByteSource {
            Bytes data;
            uint64_t bytesRead = 0;
            explicit CountingSource(Bytes b) : data(std::move(b)) {}
            size_t readAt(uint64_t off, void* dst, size_t len) override {
                if (off >= data.size()) return 0;
                len = std::min<size_t>(len, data.size() - static_cast<size_t>(off));
                std::memcpy(dst, data.data() + off, len);
                bytesRead += len;
                return len;
            }
            uint64_t size() const override { return data.size(); }
        };
        auto m = openDecoder("x.ape", nullptr, false, std::make_shared<CountingSource>(ape));
        CHECK(readAll(m.get(), 37) == ref, "memóriából, 37 mintás adagokban is ugyanaz");
        Bytes big = ape;
        big.resize(8u << 20, 0x5A);
        auto src = std::make_shared<CountingSource>(big);
        auto q = openDecoder("x.ape", nullptr, true, src);
        CHECK(q && q->totalFrames() == kTotal && src->bytesRead < 200000, "a zenetár megnyitása nem olvassa végig a fájlt (%llu bájt)", static_cast<unsigned long long>(src->bytesRead));
        bool ok = d != nullptr;
        std::string where;
        for (const size_t at : { size_t(5000), size_t(0), kPer - 1, kPer, kPer * 2 + 17, size_t(100), kTotal - 1, kTotal, size_t(4100), size_t(8191) }) {
            const bool sought = d && d->seek(at);
            const auto y = readAll(sought ? d.get() : nullptr, 777);
            if (sought && y.size() == (kTotal - at) * 2 && std::equal(y.begin(), y.end(), ref.begin() + static_cast<std::ptrdiff_t>(at * 2))) continue;
            ok = false;
            where += " " + std::to_string(at);
        }
        CHECK(ok && !d->seek(kTotal + 1), "tekerés tíz helyre, a kerethatárokra is%s", where.c_str());
    }

    // --- 2. Számformák és csatornasorrend: a jel itt is kiszámolható
    {
        const auto wave = [](uint32_t i, uint32_t c) { return static_cast<int32_t>((i * (c + 3) * 977u) % 65536u) - 32768; };
        struct Case { const char* name; uint32_t ch, bits, frames; std::function<float(uint32_t, uint32_t)> want; };
        const Case cases[] = {
            { "ape_6ch24.ape", 6, 24, 400, [&](uint32_t i, uint32_t c) { return static_cast<float>(wave(i, c) * 200 + static_cast<int32_t>(c)) / 8388608.0f; } },
            { "ape_mono8.ape", 1, 8, 1000, [&](uint32_t i, uint32_t c) { return static_cast<float>(wave(i, c) >> 8) / 128.0f; } },
            { "ape_int32.ape", 2, 32, 400, [&](uint32_t i, uint32_t c) { return static_cast<float>(wave(i, c) * 60000 + static_cast<int32_t>(i)) / 2147483648.0f; } },
            { "ape_float32.ape", 2, 32, 400, [&](uint32_t i, uint32_t c) { return static_cast<float>(wave(i, c)) / 8192.0f; } },   // ±4,0-ig: nem vágható
        };
        for (const Case& k : cases) {
            auto d = openDecoder(kData + "/" + k.name);
            const auto x = readAll(d.get());
            size_t bad = x.size() == size_t(k.frames) * k.ch ? 0 : 1;
            for (uint32_t i = 0; bad == 0 && i < k.frames; ++i)
                for (uint32_t c = 0; c < k.ch; ++c) bad += x[size_t(i) * k.ch + c] != k.want(i, c);
            CHECK(d && d->channels() == k.ch && d->bitsPerSample() == k.bits && bad == 0, "%s: %u csatorna, %u bit, mintára pontos (%zu keret)", k.name, k.ch, k.bits, x.size() / k.ch);
        }
    }

    // --- 3. Sérült keret: csend a helyén, lágy szélek, megtartott hossz; tekerés is
    // Az utolsó kettőt csak az ellenőrző összeg veszi észre: magának az összegnek egy bitje, illetve a keret vége
    for (const auto& [k, at0] : std::vector<std::pair<size_t, size_t>>{ { 1, frameAt(1) + 600 }, { 0, frameAt(0) + 600 }, { 2, frameAt(2) + 600 }, { 0, frameAt(0) }, { 1, frameAt(2) - 24 } }) {
        Bytes b = ape;
        b[at0] ^= 0x10;
        const std::string f = write("serult.ape", b);
        const size_t from = k * kPer, to = std::min(kTotal, from + kPer);
        auto d = openDecoder(f);
        const auto x = readAll(d.get());
        const std::string why = d ? softGap(x, ref, from, to, 44100) : "nem nyílik meg";
        CHECK(why.empty(), "%zu. keret sérült: a hely megmarad, a szélek lágyak %s", k + 1, why.c_str());
        auto small = openDecoder(f);
        CHECK(readAll(small.get(), 41) == x, "az olvasás adagjától nem függ (%zu. keret)", k + 1);
        for (const size_t at : { from + 2000, from == 0 ? size_t(0) : from - 50 }) {
            const bool sought = d && d->seek(at);
            const auto y = readAll(sought ? d.get() : nullptr, 777);
            CHECK(sought && x.size() == y.size() + at * 2 && std::equal(y.begin(), y.end(), x.begin() + static_cast<std::ptrdiff_t>(at * 2)),
                  "tekerés a(z) %zu. mintára (%zu. keret sérült)", at, k + 1);
        }
    }
    {
        Bytes b = ape;
        for (size_t k = 0; k < 3; ++k) b[frameAt(k) + 600] ^= 0x10;
        CHECK(!openDecoder(write("mind.ape", b)), "ha egyetlen ép keret sincs, nem nyílik meg");
        b = ape;
        put(b, kTable + 4, static_cast<uint32_t>(frameAt(1) + 7), 4);
        CHECK(readAll(openDecoder(write("tabla.ape", b)).get()) == ref, "hibás hely a keretek táblájában: a hang mégis hiánytalan");
        // Félbevágott fájl: az ép keretek végéig szól, csend és zaj nélkül
        for (const auto& [cut, frames] : std::vector<std::pair<size_t, size_t>>{ { frameAt(2) + 500, kPer * 2 }, { frameAt(1) + 500, kPer }, { frameAt(2), kPer * 2 } }) {
            const auto x = readAll(openDecoder(write("vagott.ape", Bytes(ape.begin(), ape.begin() + static_cast<std::ptrdiff_t>(cut)))).get());
            CHECK(x.size() == frames * 2 && std::equal(x.begin(), x.end(), ref.begin()), "félbevágott fájl (%zu bájt): %zu keret, várt %zu", cut, x.size() / 2, frames);
        }
    }

    // --- 4. Címkék: APEv2 a végén (borító, beágyazott CUE, ReplayGain), ID3v1 utána, ID3v2 az elején
    {
        Bytes items, img = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 1, 2, 3, 4 };
        uint32_t count = 0;
        const auto item = [&](const char* key, const std::string& v, uint32_t flags) {
            app(items, static_cast<uint32_t>(v.size()), 4); app(items, flags, 4);
            items.insert(items.end(), key, key + std::strlen(key) + 1);
            items.insert(items.end(), v.begin(), v.end());
            ++count;
        };
        const std::string sheet = "FILE \"a.ape\" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n";
        item("Title", "Árvíztűrő", 0); item("Artist", std::string("Első\0Második", 13), 0); item("Track", "3/12", 0); item("Disc", "2", 0); item("Year", "1999-05-01", 0);
        item("Cuesheet", sheet, 0); item("REPLAYGAIN_TRACK_GAIN", "-6.50 dB", 0);
        item("Cover Art (Front)", std::string("cover.png", 10) + std::string(img.begin(), img.end()), 2);
        item("Ismeretlen", std::string(70000, '\x7F'), 2);
        Bytes v1(128, 0), b;
        const auto set = [&](size_t at, const char* s) { std::memcpy(v1.data() + at, s, std::strlen(s)); };
        set(0, "TAG"); set(3, "Regi cim"); set(63, "Regi album"); v1[127] = 17;
        b = { 'I', 'D', '3', 4, 0, 0, 0, 0, 0, 27, 'T', 'P', 'E', '2', 0, 0, 0, 7, 0, 0, 3, 'E', 'g', 'y', 'u', 't', 't', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };   // kitöltéssel
        b.insert(b.end(), ape.begin(), ape.end());
        b.insert(b.end(), items.begin(), items.end());
        for (const char* s = "APETAGEX"; *s; ++s) b.push_back(static_cast<uint8_t>(*s));
        app(b, 2000, 4); app(b, static_cast<uint32_t>(items.size() + 32), 4); app(b, count, 4); app(b, 0, 4); app(b, 0, 4); app(b, 0, 4);
        const size_t foot = b.size() - 32;
        b.insert(b.end(), v1.begin(), v1.end());
        const std::string f = write("cimkes.ape", b);
        auto d = openDecoder(f);
        const TrackTags t = d ? d->tags() : TrackTags{};
        CHECK(t.title == "Árvíztűrő" && t.artist == "Első" && t.track == 3 && t.disc == 2 && t.year == 1999 && t.cueSheet == sheet && std::fabs(t.rgTrackGain + 6.5f) < 1e-4f,
              "APEv2: cím, előadó, sorszám, lemez, év, CUE, ReplayGain (%s / %s)", t.title.c_str(), t.artist.c_str());
        CHECK(t.artMime == "image/png" && t.art == std::string(img.begin(), img.end()), "APEv2 borító (%zu bájt)", t.art.size());
        CHECK(t.albumArtist == "Egyutt", "a hiányzó mező az ID3v2-ből (%s)", t.albumArtist.c_str());
        CHECK(t.album == "Regi album" && t.genre == "Rock", "a hiányzó mező az ID3v1-ből (%s, %s)", t.album.c_str(), t.genre.c_str());
        CHECK(readAll(d.get()) == ref, "a címkék nem szólalnak meg, a hang ugyanaz");
        put(b, foot + 12, 0xFFFFFFF0u, 4);                       // hamis címkeméret
        put(b, foot + 16, 0xFFFFFFFFu, 4);
        CHECK(readAll(openDecoder(write("cimke_hibas.ape", b)).get()) == ref, "hibás méretű címke mellett is szól");
        Bytes c = ape;                                           // egyetlen tétel, 4 GB-os mérettel
        app(c, 0xFFFFFFFFu, 4); app(c, 0, 4); for (char ch : { 'T', 'i', 't', 'l', 'e', '\0', 'x' }) c.push_back(static_cast<uint8_t>(ch));
        for (const char* s = "APETAGEX"; *s; ++s) c.push_back(static_cast<uint8_t>(*s));
        app(c, 2000, 4); app(c, 15 + 32, 4); app(c, 1, 4); app(c, 0, 4); app(c, 0, 4); app(c, 0, 4);
        CHECK(readAll(openDecoder(write("cimke_nagy.ape", c)).get()) == ref, "óriási címketétel nem foglal memóriát");
    }

    // --- 5. Hibás fejléc: érthető elutasítás, óriási foglalás nélkül
    {
        const struct { const char* what; size_t at; uint32_t v; int n; } bad[] = {
            { "6000-es fokozat", 52, 6000, 2 }, { "0 csatorna", 52 + 18, 0, 2 }, { "33 csatorna", 52 + 18, 33, 2 }, { "0 keret", 52 + 12, 0, 4 },
            { "több keret, mint amennyi a táblában van", 52 + 12, 5, 4 }, { "2 milliárd keret", 52 + 12, 0x7FFFFFFF, 4 }, { "4 milliárd mintás keret", 52 + 4, 0xFFFFFFFFu, 4 }, { "0 mintás keret", 52 + 4, 0, 4 },
            { "a teljesnél hosszabb utolsó keret", 52 + 8, 5000, 4 }, { "0 Hz", 52 + 20, 0, 4 }, { "12 bit", 52 + 16, 12, 2 }, { "óriási leíró", 8, 0xFFFFFFFFu, 4 },
            { "a fájlnál nagyobb tábla", 16, 0xFFFFFFFCu, 4 },
        };
        std::string opened;
        for (const auto& k : bad) {
            Bytes b = ape;
            put(b, k.at, k.v, k.n);
            if (openDecoder(write("hibas.ape", b)) || openDecoder((tmpDir / "hibas.ape").string(), nullptr, true)) opened += std::string(" ") + k.what;
        }
        CHECK(opened.empty(), "13 hibás fejléc elutasítva%s", opened.c_str());
        CHECK(!openDecoder(write("ures.ape", {})) && !openDecoder(write("jel.ape", { 'M', 'A', 'C', ' ' })) && !openDecoder(write("wav.ape", readFile(kData + "/player_stereo44.wv"))),
              "üres, csonka és más formátumú fájl elutasítva");
    }

    // --- 6. Régi fájlverziók: a fejléc és a keretek bejárása, csupa csendből álló, itt összerakott fájlon
    for (const auto& [version, per] : std::vector<std::pair<uint32_t, uint32_t>>{ { 3890, 9216 }, { 3900, 73728 }, { 3930, 73728 }, { 3970, 294912 } }) {
        const uint32_t last = 1000;
        const auto silentCrc = [](size_t bytes) {
            uint32_t c = 0xFFFFFFFFu;
            for (size_t i = 0; i < bytes; ++i) for (int k = 0; k < 8; ++k) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0u);
            return ((c ^ 0xFFFFFFFFu) >> 1) | 0x80000000u;
        };
        Bytes b = { 'M', 'A', 'C', ' ' };
        app(b, version, 2); app(b, 2000, 2); app(b, 0x22, 2); app(b, 2, 2); app(b, 44100, 4); app(b, 0, 4); app(b, 0, 4); app(b, 2, 4); app(b, last, 4);
        app(b, 40, 4); app(b, 56, 4);                             // a két keret helye
        for (const uint32_t blocks : { per, last }) { app(b, silentCrc(size_t(blocks) * 4), 4); app(b, 3, 4); app(b, 0, 4); app(b, 0, 4); }
        app(b, 0, 4);
        auto d = openDecoder(write("regi.ape", b));
        const auto x = readAll(d.get());
        CHECK(d && d->totalFrames() == per + last && x.size() == size_t(per + last) * 2 && std::all_of(x.begin(), x.end(), [](float v) { return v == 0.0f; }) && d->seek(per + 10) &&
              readAll(d.get()).size() == (last - 10) * 2, "%u.%02u-es fájlverzió: fejléc, két keret, tekerés (%zu keret)", version / 1000, version / 10 % 100, x.size() / 2);
    }
    fs::remove_all(tmpDir, ec);
}

// =========================================================================
// 5.8.0, 8. lépés: AAC a végéig (csatolócsatorna, 6.1 / 7.1, 7350 Hz, adatelemek; AAC-ELD és xHE-AAC)
// =========================================================================

namespace aac580 {

using Bytes = std::vector<uint8_t>;

struct BitWriter {
    Bytes b;
    size_t bits = 0;
    void put(uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i, ++bits) {
            if (bits % 8 == 0) b.push_back(0);
            b.back() = static_cast<uint8_t>(b.back() | (((v >> i) & 1u) << (7 - bits % 8)));
        }
    }
    void code(const char* s) { for (; *s; ++s) put(*s == '1' ? 1u : 0u, 1); }
    void align() { while (bits % 8 != 0) put(0, 1); }
};

/** Egy csatorna: hosszú ablak, egyetlen spektrumvonal (line) egységnyi értékkel; width: a sávok szélessége a spektrum elején. */
void putChannel(BitWriter& w, uint32_t line, uint32_t gain = 180, uint32_t width = 4) {
    const uint32_t sfb = line / width;
    w.put(gain, 8);
    w.put(0, 1); w.put(0, 2); w.put(0, 1); w.put(sfb + 1, 6); w.put(0, 1);   // ics_info
    if (sfb > 0) { w.put(0, 4); w.put(sfb, 5); }                             // üres sávok
    w.put(7, 4); w.put(1, 5);                                                // egy sáv a 7-es kódkönyvvel
    w.code("0");                                                             // skálatényező: a global_gain
    w.put(0, 3);                                                             // nincs pulse, TNS, gain control
    for (uint32_t k = sfb * width; k < (sfb + 1) * width; k += 2) {
        if (k == line) w.code("1000");            // (1, 0), pozitív
        else if (k + 1 == line) w.code("1010");   // (0, 1), pozitív
        else w.code("0");                         // (0, 0)
    }
}
void putSce(BitWriter& w, uint32_t line, uint32_t tag = 0, uint32_t width = 4) { w.put(0, 3); w.put(tag, 4); putChannel(w, line, 180, width); }
void putLfe(BitWriter& w, uint32_t line) { w.put(3, 3); w.put(0, 4); putChannel(w, line); }
void putCpe(BitWriter& w, uint32_t left, uint32_t right, uint32_t tag = 0) {
    w.put(1, 3); w.put(tag, 4); w.put(0, 1);
    putChannel(w, left);
    putChannel(w, right);
}
Bytes finish(BitWriter& w) { w.put(7, 3); w.align(); return w.b; }

/** AudioSpecificConfig rögzített csatornakiosztással, illetve (channelConfig == 0) PCE-vel: egy elöl álló elem és egy csatolócsatorna. */
Bytes makeAsc(uint32_t sfi, uint32_t channelConfig, bool cpe = true, uint32_t cceTag = 0, bool sbr = false) {
    BitWriter w;
    w.put(sbr ? 5 : 2, 5); w.put(sfi, 4); w.put(channelConfig, 4);
    if (sbr) { w.put(sfi - 3, 4); w.put(2, 5); }   // kétszeres kimenet (22050 -> 44100)
    w.put(0, 3);
    if (channelConfig == 0) {
        w.put(0, 4); w.put(1, 2); w.put(sfi, 4);
        w.put(1, 4); w.put(0, 4); w.put(0, 4); w.put(0, 2); w.put(0, 3); w.put(1, 4);
        w.put(0, 3);
        w.put(cpe ? 1 : 0, 1); w.put(0, 4);
        w.put(0, 1); w.put(cceTag, 4);
        w.align();
        w.put(0, 8);
    }
    w.align();
    return w.b;
}

/** Kis M4A a csomagokból, vágási adat nélkül. */
Bytes makeM4a(const Bytes& asc, const std::vector<Bytes>& packets, uint32_t rate, uint32_t delta = 1024) {
    const auto join = [](std::initializer_list<Bytes> parts) { Bytes r; for (const auto& p : parts) r.insert(r.end(), p.begin(), p.end()); return r; };
    const auto words = [](std::initializer_list<uint32_t> v) { Bytes r; for (const uint32_t x : v) be32(r, x); return r; };
    const uint8_t n = static_cast<uint8_t>(asc.size());
    const Bytes esds = join({ words({ 0 }), { 3, static_cast<uint8_t>(20 + n), 0, 1, 0, 4, static_cast<uint8_t>(15 + n), 0x40, 0x15 }, Bytes(11, 0), { 5, n }, asc });
    Bytes entry(28, 0);
    entry[7] = 1; entry[17] = 2; entry[19] = 16;
    const Bytes mp4a = mp4Box("mp4a", join({ entry, mp4Box("esds", esds) }));
    const uint32_t count = static_cast<uint32_t>(packets.size());
    Bytes sizes = words({ 0, 0, count }), data;
    for (const auto& p : packets) { be32(sizes, static_cast<uint32_t>(p.size())); data.insert(data.end(), p.begin(), p.end()); }
    const Bytes ftyp = mp4Box("ftyp", { 'M', '4', 'A', ' ', 0, 0, 0, 0 });
    const Bytes stbl = mp4Box("stbl", join({ mp4Box("stsd", join({ words({ 0, 1 }), mp4a })), mp4Box("stts", words({ 0, 1, count, delta })),
                                             mp4Box("stsc", words({ 0, 1, 1, count, 1 })), mp4Box("stsz", sizes),
                                             mp4Box("stco", words({ 0, 1, static_cast<uint32_t>(ftyp.size() + 8) })) }));
    const Bytes mdia = mp4Box("mdia", join({ mp4Box("mdhd", words({ 0, 0, 0, rate, delta * count, 0 })), mp4Box("minf", stbl) }));
    return join({ ftyp, mp4Box("mdat", data), mp4Box("moov", mp4Box("trak", mdia)) });
}

struct MemorySource final : ByteSource {
    Bytes data;
    explicit MemorySource(Bytes b) : data(std::move(b)) {}
    size_t readAt(uint64_t off, void* dst, size_t len) override {
        if (off >= data.size()) return 0;
        len = std::min<size_t>(len, data.size() - static_cast<size_t>(off));
        std::memcpy(dst, data.data() + off, len);
        return len;
    }
    uint64_t size() const override { return data.size(); }
};

std::unique_ptr<AudioDecoder> openBytes(const Bytes& b) { return openDecoder("x.m4a", nullptr, false, std::make_shared<MemorySource>(b)); }

/** A legnagyobb eltérés; eltérő hossznál 1e9. */
double worstDiff(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.empty() || a.size() != b.size()) return 1e9;
    double w = 0;
    for (size_t i = 0; i < a.size(); ++i) w = std::max(w, std::abs(double(a[i]) - b[i]));
    return w;
}

/** A nagyendián 32 bites szám az MP4 első ilyen nevű dobozában (at: a tartalom eleje utáni bájt). */
uint32_t boxWord(const Bytes& f, const char* name, size_t at) {
    const auto it = std::search(f.begin(), f.end(), name, name + 4);
    const size_t p = static_cast<size_t>(it - f.begin()) + 4 + at;
    return p + 4 > f.size() ? 0u : (uint32_t(f[p]) << 24) | (uint32_t(f[p + 1]) << 16) | (uint32_t(f[p + 2]) << 8) | f[p + 3];
}

} // namespace aac580

static void testAac580Rest() {
    using namespace aac580;
    std::printf("[5.8-C] AAC (FAAD2): csatolócsatorna, 6.1 és 7.1, 7350 Hz, adatelemek\n");
    constexpr int kPackets = 12;
    const auto repeat = [](const std::function<void(BitWriter&)>& f) {
        BitWriter w;
        f(w);
        return std::vector<Bytes>(kPackets, finish(w));
    };
    const auto decode = [](const Bytes& file, uint32_t* rate = nullptr, uint32_t* ch = nullptr) {
        auto d = openBytes(file);
        if (rate) *rate = d ? d->sampleRate() : 0;
        if (ch) *ch = d ? d->channels() : 0;
        return d ? decodeAll(*d) : std::vector<float>{};
    };

    // --- 1. Csatolócsatorna: a kimenet mindenhol a pár hangja és a külön is dekódolt csatolt hang erősítés szerinti összege
    {
        struct Case { const char* name; bool independent, afterTns, first, perBand, sign; uint32_t chSelect; const char* gain; float left, right; uint32_t tag; };
        const Case cases[] = {
            { "független, közös erősítés",             true,  false, false, false, false, 0, "",       1.0f,  1.0f, 0 },
            { "független, külön erősítés",             true,  false, false, false, false, 3, "111001", 1.0f,  0.5f, 0 },
            { "függő, a TNS előtt, a pár előtt áll",   false, false, true,  false, false, 0, "",       1.0f,  1.0f, 0 },
            { "függő, a TNS után, külön erősítés",     false, true,  false, false, false, 3, "111001", 1.0f,  0.5f, 0 },
            { "függő, csak a jobb csatornához",        false, false, false, false, false, 1, "",       0.0f,  1.0f, 0 },
            { "függő, sávonként, ellentétes előjel",   false, true,  false, true,  true,  3, "1010",   1.0f, -1.0f, 0 },
            { "a kiosztásban nem szereplő: nem szól",  true,  false, false, false, false, 0, "",       0.0f,  0.0f, 5 },
        };
        const auto putCce = [](BitWriter& w, const Case& c, bool cpeTarget) {
            w.put(2, 3); w.put(c.tag, 4); w.put(c.independent, 1); w.put(0, 3);
            w.put(cpeTarget, 1); w.put(0, 4);
            if (cpeTarget) w.put(c.chSelect, 2);
            w.put(c.afterTns, 1); w.put(c.sign, 1); w.put(1, 2);
            putChannel(w, 14, 172);
            if (cpeTarget && c.chSelect == 3) {
                if (!c.independent) w.put(!c.perBand, 1);
                w.code(c.gain);
            }
        };
        const auto coupled = repeat([](BitWriter& w) { w.put(0, 3); w.put(0, 4); putChannel(w, 14, 172); });
        const auto pair = repeat([](BitWriter& w) { putCpe(w, 9, 22); });
        const auto base = decode(makeM4a(makeAsc(4, 2), pair, 44100));
        const auto extra = decode(makeM4a(makeAsc(4, 1), coupled, 44100));
        CHECK(base.size() == (kPackets - 1) * 2048u && extra.size() == (kPackets - 1) * 1024u && toneAmp(extra, 1, 0, 4096, 4096, 14.5 * 44100 / 2048, 44100) > 1e-3,
              "összerakott minták: a pár és a csatolt hang külön szól");
        const auto expect = [](const std::vector<float>& b, const std::vector<float>& x, float l, float r) {
            std::vector<float> e = b;
            if (x.size() * 2 == b.size()) for (size_t i = 0; i < x.size(); ++i) { e[2 * i] += l * x[i]; e[2 * i + 1] += r * x[i]; }
            return e;
        };
        for (const Case& c : cases) {
            const auto x = decode(makeM4a(makeAsc(4, 0), repeat([&](BitWriter& w) {
                if (c.first) putCce(w, c, true);
                putCpe(w, 9, 22);
                if (!c.first) putCce(w, c, true);
            }), 44100));
            const double d = worstDiff(x, expect(base, extra, c.left, c.right));
            CHECK(d < 2e-6, "csatolócsatorna, %s: eltérés %.1e", c.name, d);
        }
        {
            const auto x = decode(makeM4a(makeAsc(4, 0, false), repeat([&](BitWriter& w) { putSce(w, 9); putCce(w, cases[0], false); }), 44100));
            const auto one = decode(makeM4a(makeAsc(4, 1), repeat([](BitWriter& w) { putSce(w, 9); }), 44100));
            std::vector<float> e = one;
            for (size_t i = 0; i < e.size() && i < extra.size(); ++i) e[i] += extra[i];
            CHECK(worstDiff(x, e) < 2e-6, "csatolócsatorna egycsatornás célhoz");
        }
        for (const bool sbr : { false, true }) {   // 22050 Hz: az első próba kétszerezve fut; SBR-rel a csatolt hang is a kétszerezőn megy át
            uint32_t rate = 0;
            const uint32_t out = sbr ? 44100 : 22050;
            const auto x = decode(makeM4a(makeAsc(7, 0, true, 0, sbr), repeat([&](BitWriter& w) { putCpe(w, 9, 22); putCce(w, cases[1], true); }), 22050), &rate);
            const auto b = decode(makeM4a(makeAsc(7, 2, true, 0, sbr), pair, 22050));
            const auto e = decode(makeM4a(makeAsc(7, 1, true, 0, sbr), coupled, 22050));
            const double d = worstDiff(x, expect(b, e, 1.0f, 0.5f));
            CHECK(rate == out && d < 2e-6, "csatolócsatorna 22050 Hz-es maggal, %u Hz-es kimenet: eltérés %.1e", rate, d);
        }
        {
            // Sérült erősítés: 2^40-szeres hangerő helyett a csomag helyén csend, a hossz és a többi csomag marad
            Case bad = cases[3];
            bad.gain = "1111111111111111010";
            auto packets = repeat([&](BitWriter& w) { putCpe(w, 9, 22); putCce(w, cases[3], true); });
            const auto good = decode(makeM4a(makeAsc(4, 0), packets, 44100));
            BitWriter w;
            w.put(1, 3); w.put(0, 4); w.put(0, 1); putChannel(w, 9); putChannel(w, 22);
            w.put(2, 3); w.put(0, 4); w.put(0, 1); w.put(0, 3); w.put(1, 1); w.put(0, 4); w.put(3, 2);
            w.put(1, 1); w.put(0, 1); w.put(3, 2);
            putChannel(w, 14, 172); w.put(1, 1); w.code(bad.gain);
            packets[5] = finish(w);
            const auto x = decode(makeM4a(makeAsc(4, 0), packets, 44100));
            float peak = 0, gap = 0, ref = 0;
            for (const float v : x) peak = std::max(peak, std::abs(v));
            for (const float v : good) ref = std::max(ref, std::abs(v));
            for (size_t i = 4 * 2048; i < 5 * 2048 && i < x.size(); ++i) gap = std::max(gap, std::abs(x[i]));
            CHECK(!x.empty() && x.size() == good.size() && peak <= ref * 1.001f && gap == 0.0f, "sérült csatolási erősítés: csend, nem zaj (csúcs %.3f, ép fájlban %.3f)", peak, ref);
        }
    }

    // --- 2. 6.1 és 7.1: minden csatorna a WAV szerinti helyén, a hangja a külön dekódolttal azonos
    for (const uint32_t config : { 11u, 12u }) {
        uint32_t rate = 0, ch = 0;
        const auto x = decode(makeM4a(makeAsc(3, config), repeat([&](BitWriter& w) {
            putSce(w, 4);
            putCpe(w, 8, 12, 0);
            putCpe(w, 16, 20, 1);
            if (config == 11) putSce(w, 24, 1); else putCpe(w, 24, 28, 2);
            putLfe(w, 1);
        }), 48000), &rate, &ch);
        const std::vector<uint32_t> want = config == 11 ? std::vector<uint32_t>{ 8, 12, 4, 1, 24, 16, 20 } : std::vector<uint32_t>{ 8, 12, 4, 1, 24, 28, 16, 20 };
        double worst = ch == want.size() ? 0.0 : 1e9;
        for (size_t c = 0; c < want.size() && worst < 1.0; ++c) {
            const auto one = decode(makeM4a(makeAsc(3, 1), repeat([&](BitWriter& w) { putSce(w, want[c]); }), 48000));
            std::vector<float> mine;
            for (size_t i = c; i < x.size(); i += ch) mine.push_back(x[i]);
            worst = std::max(worst, worstDiff(mine, one));
        }
        CHECK(rate == 48000 && worst < 1e-7, "%u-es csatornakiosztás: %u csatorna, WAV-sorrendben (eltérés %.1e)", config, ch, worst);
    }

    // --- 3. 7350 Hz: a táblái a 8000 Hz-esek, tehát ugyanaz a hang, de a saját mintavételével
    {
        uint32_t rate = 0;
        const auto packets = repeat([](BitWriter& w) { putSce(w, 30, 0, 12); });
        const auto a = decode(makeM4a(makeAsc(12, 1), packets, 7350), &rate);
        const auto b = decode(makeM4a(makeAsc(11, 1), packets, 8000));
        CHECK(rate == 7350 && !a.empty() && a == b, "7350 Hz: megnyílik (%u Hz, %zu keret)", rate, a.size());
    }

    // --- 4. Kitöltő elemben álló adat és adatfolyam-elem: átlépi, a hang ugyanaz
    {
        const auto plain = decode(makeM4a(makeAsc(4, 2), repeat([](BitWriter& w) { putCpe(w, 9, 22); }), 44100));
        const auto x = decode(makeM4a(makeAsc(4, 2), repeat([](BitWriter& w) {
            w.put(4, 3); w.put(0, 4); w.put(1, 1); w.put(5, 8); w.align();
            for (int i = 0; i < 5; ++i) w.put(0xA5, 8);
            putCpe(w, 9, 22);
            w.put(6, 3); w.put(15, 4); w.put(3, 8);          // 17 bájtos kitöltő elem: 10 bájt adat, üres adat, 3 bájt kitöltés
            w.put(2, 4); w.put(0, 4); w.put(10, 8);
            for (int i = 0; i < 10; ++i) w.put(0x08, 8);     // félbehagyott olvasásnál ez új hangcsatornának látszana
            w.put(2, 4); w.put(0, 4); w.put(0, 8);
            w.put(0, 4); w.put(0, 4); w.put(0, 8); w.put(0, 8);
        }), 44100));
        CHECK(!plain.empty() && x == plain, "adatelem a kitöltő elemben: a hang bitre ugyanaz");
    }
}

/** A tesztfájlokat a libxaac kódolója írta: 440 Hz, illetve sztereóban balra 440, jobbra 1000 Hz, 0,25-ös csúcs. */
static void testAac580Xaac() {
    using namespace aac580;
    std::printf("[5.8-D] AAC-ELD és xHE-AAC (libxaac)\n");
    {
        const Bytes lc = makeAsc(4, 2);
        const uint8_t eld[] = { 0xF8, 0xEC, 0x41, 0xB7, 0x40, 0x9E, 0x00 }, ld[] = { 0xBA, 0x30, 0x00, 0x00 };
        CHECK(!XaacFrames::handles(lc.data(), lc.size()) && !XaacFrames::handles(ld, sizeof ld) && XaacFrames::handles(eld, sizeof eld) && !XaacFrames::handles(eld, 1),
              "a libxaac csak a 39-es és a 42-es típusé, minden más a FAAD2-nél marad");
    }
    const auto damage = [](Bytes f, std::initializer_list<uint32_t> packets) {   // a csomagok belseje véletlen adat; az xHE-csomag első bitje (független) törölve
        for (const uint32_t p : packets) {
            size_t off = boxWord(f, "stco", 8);
            for (uint32_t i = 0; i < p; ++i) off += boxWord(f, "stsz", 12 + 4 * i);
            uint32_t r = 12345 + p;
            for (uint32_t i = 0; i < boxWord(f, "stsz", 12 + 4 * p); ++i) {
                r = r * 1664525u + 1013904223u;
                f[off + i] = static_cast<uint8_t>((r >> 24) & (i == 0 ? 0x7F : 0xFF));
            }
        }
        return f;
    };
    const auto peakOf = [](const std::vector<float>& x, size_t from, size_t to) {
        float p = 0;
        for (size_t i = from; i < to && i < x.size(); ++i) p = std::max(p, std::abs(x[i]));
        return p;
    };
    {
        const Bytes file = readFile(kData + "/aac_eld_stereo48.m4a");
        auto d = openBytes(file);
        const auto x = d ? decodeAll(*d) : std::vector<float>{};
        const bool full = d && x.size() == 40000;
        const double l = full ? toneAmp(x, 2, 0, 4096, 8192, 440, 48000) : 0, r = full ? toneAmp(x, 2, 1, 4096, 8192, 1000, 48000) : 0, cross = full ? toneAmp(x, 2, 0, 4096, 8192, 1000, 48000) : 1;
        size_t start = 0;
        while (start < x.size() / 2 && std::abs(x[start * 2]) <= 0.02f) ++start;
        CHECK(full && d->sampleRate() == 48000 && d->channels() == 2 && d->totalFrames() == 20000 && std::abs(l - 0.247) < 0.005 && std::abs(r - 0.248) < 0.005 && cross < 0.002,
              "AAC-ELD SBR-rel: 48 kHz sztereó, 20000 keret, a szint a várt (%.3f / %.3f)", l, r);
        CHECK(full && start < 16, "AAC-ELD: a vágás a szűrők késését is levonja, a hang a %zu. mintánál indul", start);
        double worst = full ? 0 : 1e9;
        for (const size_t at : { size_t(12000), size_t(500), size_t(19999), size_t(7000) }) {
            const auto y = d && d->seek(at) ? decodeAll(*d) : std::vector<float>{};
            worst = std::max(worst, worstDiff(y, std::vector<float>(x.begin() + static_cast<std::ptrdiff_t>(std::min(x.size(), at * 2)), x.end())));
        }
        CHECK(worst < 0.002, "AAC-ELD: tekerés után ugyanaz szól (eltérés %.1e)", worst);
        auto q = openBytes(damage(file, { 8, 9 }));
        const auto y = q ? decodeAll(*q) : std::vector<float>{};
        CHECK(y.size() == x.size() && full && peakOf(y, 0, y.size()) < 1.3f * peakOf(x, 0, x.size()) && toneAmp(y, 2, 0, 12288, 6144, 440, 48000) > 0.24,
              "AAC-ELD, két sérült csomag: a hossz megmarad, utána ép hang, nincs hangosabb rész (csúcs %.2f, eredetileg %.2f)", peakOf(y, 0, y.size()), peakOf(x, 0, x.size()));
    }
    {
        constexpr size_t kFrame = 2048, kTotal = 48 * kFrame;
        const Bytes file = readFile(kData + "/aac_xhe_mono44.m4a");
        auto d = openBytes(file);
        const auto x = d ? decodeAll(*d) : std::vector<float>{};
        const bool full = d && x.size() == kTotal;
        const double a = full ? toneAmp(x, 1, 0, 8192, 8192, 440, 44100) : 0;
        CHECK(full && d->sampleRate() == 44100 && d->channels() == 1 && std::abs(a - 0.248) < 0.005, "xHE-AAC: 44,1 kHz mono, %zu keret, a szint a várt (%.3f)", x.size(), a);
        double worst = full ? 0 : 1e9;
        for (const size_t at : { size_t(45 * kFrame + 100), size_t(20 * kFrame), size_t(0), size_t(3000), kTotal - 1 }) {
            const auto y = d && d->seek(at) ? decodeAll(*d) : std::vector<float>{};
            worst = std::max(worst, worstDiff(y, std::vector<float>(x.begin() + static_cast<std::ptrdiff_t>(std::min(x.size(), at)), x.end())));
        }
        CHECK(worst < 0.002, "xHE-AAC: tekerés a legközelebbi független csomagtól, ugyanaz szól (eltérés %.1e)", worst);
        // A 10. csomag sérült: a következő független csomagig (40.) csend, mert a közbülsők a hiányzóra épülnek
        auto q = openBytes(damage(file, { 10 }));
        const auto y = q ? decodeAll(*q) : std::vector<float>{};
        const bool same = full && y.size() == kTotal && std::equal(x.begin(), x.begin() + 9 * kFrame, y.begin());
        CHECK(same && peakOf(y, 10 * kFrame, 40 * kFrame) == 0.0f && peakOf(y, 0, kTotal) <= 1.2f * peakOf(x, 0, kTotal) && std::abs(toneAmp(y, 1, 0, 44 * kFrame, 3 * kFrame, 440, 44100) - a) < 0.01,
              "xHE-AAC, sérült csomag: csend a következő független csomagig, a hossz megmarad, utána ép hang (%d, %.3f, %.3f / %.3f, %.3f)",
              same, peakOf(y, 10 * kFrame, 40 * kFrame), peakOf(y, 0, kTotal), peakOf(x, 0, kTotal), y.size() == kTotal ? toneAmp(y, 1, 0, 44 * kFrame, 3 * kFrame, 440, 44100) : 0.0);
        // Félbevágott fájl és hibás beállítás: nincs összeomlás, legfeljebb a fájl nem nyílik meg
        for (const size_t cut : { size_t(400), size_t(700), size_t(9000) }) {
            auto t = openBytes(Bytes(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(std::min(cut, file.size()))));
            if (t) decodeAll(*t);
        }
    }
}

// ---- 5.8.0, 5. lépés: FLAC (libFLAC), MP3 (saját keretkezelő), Ogg Vorbis. Közös segédek.

using TestBytes = std::vector<uint8_t>;

/** Ideiglenes mappa a teszt idejére. */
struct TestDir {
    fs::path dir;
    explicit TestDir(const char* name) : dir(aq_test::tempRoot("aq_player") / name) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }
    ~TestDir() { std::error_code ec; fs::remove_all(dir, ec); }
    std::string write(const char* name, const TestBytes& b) const {
        const std::string path = (dir / name).string();
        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        return path;
    }
};

/** A teljes hang, a megadott adagokban olvasva; nullptr: üres. */
static std::vector<float> readInChunks(AudioDecoder* d, size_t chunk = 1000) {
    std::vector<float> out;
    if (!d) return out;
    std::vector<float> buf(chunk * d->channels());
    for (size_t n; out.size() < 4000000 && (n = d->read(buf.data(), chunk)) > 0;) out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n * d->channels()));
    return out;
}

/** Tekerés a megadott helyekre: onnan bitre ugyanaz szól, mint folyamatos olvasásnál. Üres: rendben, különben a hibás helyek. */
static std::string checkSeeks(AudioDecoder* d, const std::vector<float>& whole, const std::vector<size_t>& places) {
    std::string bad;
    for (const size_t at : places) {
        const bool sought = d && d->seek(at);
        const auto y = readInChunks(sought ? d : nullptr, 777);
        const size_t from = at * (d ? d->channels() : 1);
        if (!sought || y.size() + from != whole.size() || !std::equal(y.begin(), y.end(), whole.begin() + static_cast<std::ptrdiff_t>(from))) bad += " " + std::to_string(at);
    }
    return bad;
}

struct TestSource final : ByteSource {
    TestBytes data;
    uint64_t bytesRead = 0;
    explicit TestSource(TestBytes b) : data(std::move(b)) {}
    size_t readAt(uint64_t off, void* dst, size_t len) override {
        if (off >= data.size()) return 0;
        len = std::min<size_t>(len, data.size() - static_cast<size_t>(off));
        std::memcpy(dst, data.data() + off, len);
        bytesRead += len;
        return len;
    }
    uint64_t size() const override { return data.size(); }
};

/** Bitek írása, a legfelsővel kezdve. */
struct BitWriter {
    TestBytes out;
    int n = 0;
    void put(uint64_t v, int bits) {
        for (int i = bits - 1; i >= 0; --i) {
            if (n == 0) out.push_back(0);
            out.back() = static_cast<uint8_t>(out.back() | (((v >> i) & 1u) << (7 - n)));
            n = (n + 1) & 7;
        }
    }
    void align() { n = 0; }
};

/** Ellenőrző összeg a legfelső bittel kezdve (FLAC: 8 és 16 bit, Ogg: 32 bit). */
static uint32_t crcMsb(const uint8_t* p, size_t n, uint32_t poly, int bits) {
    uint32_t c = 0;
    const uint32_t top = 1u << (bits - 1);
    for (size_t i = 0; i < n; ++i) {
        c ^= uint32_t(p[i]) << (bits - 8);
        for (int k = 0; k < 8; ++k) c = (c & top) ? (c << 1) ^ poly : c << 1;
    }
    return bits == 32 ? c : c & ((1u << bits) - 1);
}

/** Az Ogg-lap ellenőrző összegének beírása (a lap a p helyen kezdődik, size bájt). */
static void sealOggPage(TestBytes& b, size_t p, size_t size) {
    std::fill(b.begin() + static_cast<std::ptrdiff_t>(p + 22), b.begin() + static_cast<std::ptrdiff_t>(p + 26), uint8_t(0));
    const uint32_t c = crcMsb(b.data() + p, size, 0x04C11DB7u, 32);
    for (int i = 0; i < 4; ++i) b[p + 22 + static_cast<size_t>(i)] = static_cast<uint8_t>(c >> (8 * i));
}

static TestBytes oggPage(uint8_t flags, uint64_t granule, uint32_t seq, const TestBytes& lacing, const TestBytes& body) {
    TestBytes b{ 'O', 'g', 'g', 'S', 0, flags };
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(granule >> (8 * i)));
    for (const uint32_t v : { 0x1234u, seq, 0u }) for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    b.push_back(static_cast<uint8_t>(lacing.size()));
    b.insert(b.end(), lacing.begin(), lacing.end());
    b.insert(b.end(), body.begin(), body.end());
    sealOggPage(b, 0, b.size());
    return b;
}
/**
 * 5.8.0: FLAC a libFLAC dekóderével: bitpontosság, sérült keretek, 32 bites forrás 33 bites különbségi csatornával, 8 fölötti
 * partíciórend, hibás metaadat, Ogg FLAC. Az adat a tests/data felvételéből és itt írt keretekből készül.
 */
static void testFlac580() {
    std::printf("[5.8-F] FLAC: bitpontosság, sérült keretek, 32 bit, Ogg FLAC\n");
    const TestDir tmp("aq_flac_580");
    const std::string file = kData + "/player_stereo44.flac";
    const TestBytes flac = readFile(file);
    const auto ref = readInChunks(openDecoder(kData + "/player_stereo44.wv").get());   // ugyanaz a felvétel WavPackben
    // A keretek helye: szinkron, és a fejléc ellenőrző összege is jó
    std::vector<size_t> at;
    size_t audio = 4;
    while (audio + 4 < flac.size()) {
        const bool last = (flac[audio] & 0x80) != 0;
        audio += 4 + ((size_t(flac[audio + 1]) << 16) | (size_t(flac[audio + 2]) << 8) | flac[audio + 3]);
        if (last) break;
    }
    for (size_t i = audio; i + 8 < flac.size(); ++i)
        if (flac[i] == 0xFF && flac[i + 1] == 0xF8)
            for (size_t n = 5; n <= 7; ++n)
                if (flac[i + 4] == at.size() && crcMsb(&flac[i], n, 0x07, 8) == flac[i + n]) { at.push_back(i); break; }
    const size_t kPer = 4096, kTotal = 44100;
    if (at.size() != 11 || ref.size() != kTotal * 2 || at[0] != audio) {
        CHECK(false, "a FLAC-tesztfájl szerkezete nem a várt (%zu keret, %zu minta)", at.size(), ref.size());
        return;
    }

    // --- 1. Ép fájl: bitre az eredeti, bármilyen adagban, memóriából is; tekerés; a zenetár nem olvas hangot
    {
        auto d = openDecoder(file);
        const auto x = readInChunks(d.get());
        CHECK(d && d->bitsPerSample() == 16 && d->totalFrames() == kTotal && x == ref, "16 bites sztereó: bitre az eredeti (%zu keret)", x.size() / 2);
        auto m = openDecoder("x.flac", nullptr, false, std::make_shared<TestSource>(flac));
        CHECK(readInChunks(m.get(), 37) == ref, "memóriából, 37 mintás adagokban is ugyanaz");
        const std::string bad = checkSeeks(d.get(), ref, { 30000, 0, 4095, 4096, 4097, 100, kTotal - 1, kTotal, 20480, 43000 });
        CHECK(bad.empty(), "tekerés tíz helyre%s", bad.c_str());
        TestBytes big = flac;
        big.resize(4u << 20, 0x5A);
        auto src = std::make_shared<TestSource>(big);
        auto q = openDecoder("x.flac", nullptr, true, src);
        CHECK(q && q->totalFrames() == kTotal && q->tags().title == "Sztereó FLAC" && src->bytesRead < 100000, "a zenetár megnyitása nem olvassa végig a fájlt (%llu bájt)",
              static_cast<unsigned long long>(src->bytesRead));
        const auto mono = readInChunks(openDecoder(kData + "/player_mono48.flac").get());
        const bool whole = !mono.empty() && std::all_of(mono.begin(), mono.end(), [](float v) { return v * 8388608.0f == std::floor(v * 8388608.0f); });
        CHECK(whole && mono.size() == 24000, "24 bites forrás: minden minta a 24 bites rácson (%zu)", mono.size());
    }

    // --- 2. Sérült keret: csend a helyén, lágy szélek, megtartott hossz; tekerés is
    for (const auto& [k, off, what] : std::vector<std::tuple<size_t, size_t, const char*>>{
             { 4, 900, "a hangadat" }, { 0, 900, "a hangadat" }, { 10, 900, "a hangadat" }, { 6, 4, "a fejléc" } }) {
        TestBytes b = flac;
        b[at[k] + off] ^= 0x04;
        const size_t from = k * kPer, to = std::min(kTotal, from + kPer);
        auto d = openDecoder(tmp.write("serult.flac", b));
        const auto x = readInChunks(d.get());
        const std::string why = softGap(x, ref, from, to, 44100);
        CHECK(why.empty(), "%zu. keret, %s sérült: a hely megmarad, a szélek lágyak %s", k + 1, what, why.c_str());
        std::string bad;
        for (const size_t p : { from + 2000, from == 0 ? size_t(0) : from - 1000, to == kTotal ? from : to + 500 }) {
            const bool sought = d && d->seek(p);
            const auto y = readInChunks(sought ? d.get() : nullptr, 777);
            if (!sought || y.size() + p * 2 != x.size() || !std::equal(y.begin(), y.end(), x.begin() + static_cast<std::ptrdiff_t>(p * 2))) bad += " " + std::to_string(p);
        }
        CHECK(bad.empty(), "tekerés a sérült %zu. keret köré%s", k + 1, bad.c_str());
    }
    {
        TestBytes b = flac;
        b.erase(b.begin() + static_cast<std::ptrdiff_t>(at[5]), b.begin() + static_cast<std::ptrdiff_t>(at[6]));
        const std::string why = softGap(readInChunks(openDecoder(tmp.write("hianyzo.flac", b)).get()), ref, 5 * kPer, 6 * kPer, 44100);
        CHECK(why.empty(), "hiányzó keret: csend a helyén %s", why.c_str());
        b.assign(flac.begin(), flac.begin() + static_cast<std::ptrdiff_t>(at[8] + 300));
        const auto x = readInChunks(openDecoder(tmp.write("vagott.flac", b)).get());
        CHECK(x.size() == 8 * kPer * 2 && std::equal(x.begin(), x.end(), ref.begin()), "félbevágott fájl: az utolsó ép keretig szól (%zu keret)", x.size() / 2);
        b = flac;
        b.insert(b.begin() + static_cast<std::ptrdiff_t>(at[3]), 5000, uint8_t(0x55));
        CHECK(readInChunks(openDecoder(tmp.write("szemet.flac", b)).get()) == ref, "szemét két keret között: a hang hiánytalan");
    }

    // --- 3. A metaadat hossza túlmutat a fájlon: a hang ettől még megvan
    {
        size_t p = 4;
        while ((flac[p] & 0x7F) != 4 && p < audio) p += 4 + ((size_t(flac[p + 1]) << 16) | (size_t(flac[p + 2]) << 8) | flac[p + 3]);
        TestBytes b = flac;
        b[p + 1] = 0xFF;
        const auto x = readInChunks(openDecoder(tmp.write("metaadat.flac", b)).get());
        CHECK(p < audio && x == ref, "túl hosszúnak írt címkeblokk: a hang hiánytalan (%zu keret)", x.size() / 2);
    }

    // --- 4. Saját keretek: 32 bit (33 bites különbségi csatornával) és 1024 partíció
    const auto header = [](uint32_t bits, uint32_t ch, uint32_t block, uint32_t total) {
        BitWriter w;
        w.out = { 'f', 'L', 'a', 'C', 0x80, 0, 0, 34 };
        w.put(block, 16); w.put(block, 16); w.put(0, 24); w.put(0, 24); w.put(44100, 20); w.put(ch - 1, 3); w.put(bits - 1, 5); w.put(total, 36);
        w.out.resize(w.out.size() + 16, 0);
        return w.out;
    };
    const auto frame = [](TestBytes& file, uint32_t blockCode, uint32_t assignment, uint32_t bitsCode, uint32_t number, const std::function<void(BitWriter&)>& body) {
        BitWriter w;
        w.put(0xFFF8, 16); w.put(blockCode, 4); w.put(9, 4); w.put(assignment, 4); w.put(bitsCode, 3); w.put(0, 1); w.put(number, 8);
        w.put(crcMsb(w.out.data(), w.out.size(), 0x07, 8), 8);
        body(w);
        w.align();
        w.put(crcMsb(w.out.data(), w.out.size(), 0x8005, 16), 16);
        file.insert(file.end(), w.out.begin(), w.out.end());
    };
    {
        constexpr uint32_t kBlock = 576;   // 2-es kód
        const auto left = [](uint32_t i) { return i % 5 == 0 ? INT32_MAX : i % 5 == 1 ? INT32_MIN : static_cast<int32_t>(i * 2654435761u); };
        const auto right = [](uint32_t i) { return i % 5 == 0 ? INT32_MIN : i % 5 == 1 ? INT32_MAX : static_cast<int32_t>(i * 1103515245u + 12345u); };
        TestBytes b = header(32, 2, kBlock, 3 * kBlock);
        for (uint32_t f = 0; f < 3; ++f)      // független csatornák, bal + különbség, közép + különbség
            frame(b, 2, f == 0 ? 1 : f == 1 ? 8 : 10, 7, f, [&](BitWriter& w) {
                for (int c = 0; c < 2; ++c) {
                    w.put(1, 7); w.put(0, 1);  // tömörítetlen alkeret
                    for (uint32_t i = f * kBlock; i < (f + 1) * kBlock; ++i) {
                        const int64_t l = left(i), r = right(i), side = l - r;
                        if (f == 0) w.put(static_cast<uint32_t>(c ? r : l), 32);
                        else if (c == 1) w.put(static_cast<uint64_t>(side) & 0x1FFFFFFFFull, 33);
                        else w.put(static_cast<uint32_t>(f == 1 ? l : (l + r) >> 1), 32);
                    }
                }
            });
        auto d = openDecoder(tmp.write("bit32.flac", b));
        const auto x = readInChunks(d.get());
        size_t bad = x.size() == 3 * kBlock * 2 ? 0 : 1;
        for (uint32_t i = 0; bad == 0 && i < 3 * kBlock; ++i)
            bad += x[2 * i] != static_cast<float>(left(i)) / 2147483648.0f || x[2 * i + 1] != static_cast<float>(right(i)) / 2147483648.0f;
        CHECK(d && d->bitsPerSample() == 32 && bad == 0, "32 bites forrás, 33 bites különbségi csatorna: minden minta jó (%zu keret)", x.size() / 2);
    }
    {
        const auto wave = [](uint32_t i) { return static_cast<int32_t>((i * 37u) % 201u) - 100; };
        TestBytes b = header(16, 1, 4096, 4096);
        frame(b, 12, 0, 4, 0, [&](BitWriter& w) {
            w.put(8, 7); w.put(0, 1);          // nulladrendű előrejelzés: maga a jel a maradék
            w.put(0, 2); w.put(10, 4);         // 1024 partíció, egyenként 4 minta
            for (uint32_t i = 0; i < 4096; ++i) {
                if (i % 4 == 0) w.put(5, 4);
                const int32_t v = wave(i);
                const uint32_t u = v < 0 ? static_cast<uint32_t>(-2 * v - 1) : static_cast<uint32_t>(2 * v);
                w.put(1, static_cast<int>(u >> 5) + 1);
                w.put(u & 31, 5);
            }
        });
        const auto x = readInChunks(openDecoder(tmp.write("particio.flac", b)).get());
        size_t bad = x.size() == 4096 ? 0 : 1;
        for (uint32_t i = 0; bad == 0 && i < 4096; ++i) bad += x[i] != static_cast<float>(wave(i)) / 32768.0f;
        CHECK(bad == 0, "10-es partíciórend: minden minta jó (%zu keret)", x.size());
    }

    // --- 5. Ogg FLAC: .flac és .ogg néven is, címkével, tekeréssel
    {
        TestBytes ogg;
        uint32_t seq = 0;
        const auto packet = [&](const TestBytes& p, uint8_t flags, uint64_t granule) {
            TestBytes lacing(p.size() / 255, 255);
            lacing.push_back(static_cast<uint8_t>(p.size() % 255));
            const TestBytes page = oggPage(flags, granule, seq++, lacing, p);
            ogg.insert(ogg.end(), page.begin(), page.end());
        };
        TestBytes first{ 0x7F, 'F', 'L', 'A', 'C', 1, 0, 0, 1, 'f', 'L', 'a', 'C', 0, 0, 0, 34 };
        first.insert(first.end(), flac.begin() + 8, flac.begin() + 42);
        packet(first, 2, 0);
        TestBytes tags{ 0x84, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 9, 0, 0, 0, 'T', 'I', 'T', 'L', 'E', '=', 'O', 'g', 'g' };
        tags[3] = static_cast<uint8_t>(tags.size() - 4);
        packet(tags, 0, 0);
        for (size_t k = 0; k < at.size(); ++k)
            packet(TestBytes(flac.begin() + static_cast<std::ptrdiff_t>(at[k]), k + 1 < at.size() ? flac.begin() + static_cast<std::ptrdiff_t>(at[k + 1]) : flac.end()),
                   k + 1 == at.size() ? 4 : 0, std::min(kTotal, (k + 1) * kPer));
        for (const char* name : { "ogg.flac", "flac.ogg" }) {
            auto d = openDecoder(tmp.write(name, ogg));
            const auto x = readInChunks(d.get());
            const std::string bad = checkSeeks(d.get(), ref, { 30000, 0, 4096, 43999 });
            CHECK(d && d->tags().title == "Ogg" && d->totalFrames() == kTotal && x == ref && bad.empty(), "Ogg FLAC (%s): bitre az eredeti, címkével; tekerés%s", name, bad.c_str());
        }
    }
}
/**
 * 5.8.0: MP3 és Layer II a saját keretkezelővel: címkék a hang előtt és után, összefűzött és sérült fájl, iTunSMPB, pontos tekerés,
 * kiemelés, vegyes blokkok, szabad bitrátájú Layer II. Az adat a tests/data felvételéből és itt írt keretekből készül.
 */
static void testMp3580() {
    std::printf("[5.8-M] MP3: címkék, vágás, sérült keretek, tekerés, vegyes blokkok\n");
    const TestDir tmp("aq_mp3_580");
    const std::string file = kData + "/player_stereo44.mp3";
    TestBytes mp3 = readFile(file);
    if (mp3.size() > 128) mp3.resize(mp3.size() - 128);        // az ID3v1 nélkül
    std::vector<size_t> at;                                    // a keretek helye (44,1 kHz, változó bitráta); az első a Xing-keret
    for (size_t p = 0; p + 4 <= mp3.size() && mp3[p] == 0xFF && mp3[p + 1] == 0xFB;) {
        static constexpr uint32_t kKbps[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
        at.push_back(p);
        p += 144000u * kKbps[mp3[p + 2] >> 4] / 44100u + ((mp3[p + 2] >> 1) & 1u);
    }
    auto refDec = openDecoder(file);
    const auto ref = readInChunks(refDec.get());
    if (at.size() < 20 || std::memcmp(&mp3[36], "Xing", 4) != 0 || ref.size() != 44100 * 2) {
        CHECK(false, "az MP3-tesztfájl szerkezete nem a várt (%zu keret, %zu minta)", at.size(), ref.size() / 2);
        return;
    }
    const auto play = [&](const char* name, const TestBytes& b) { return readInChunks(openDecoder(tmp.write(name, b)).get()); };
    const auto join = [](std::initializer_list<TestBytes> parts) { TestBytes b; for (const auto& p : parts) b.insert(b.end(), p.begin(), p.end()); return b; };
    const auto id3 = [](const char* title, uint8_t flags, size_t pad) {   // ID3v2.4, egy TIT2 keret
        TestBytes body{ 'T', 'I', 'T', '2', 0, 0, 0, static_cast<uint8_t>(1 + std::strlen(title)), 0, 0, 3 };
        body.insert(body.end(), title, title + std::strlen(title));
        body.resize(body.size() + pad, 0);
        const auto size = static_cast<uint32_t>(body.size());
        TestBytes b{ 'I', 'D', '3', 4, 0, flags, 0, 0, static_cast<uint8_t>(size >> 7), static_cast<uint8_t>(size & 0x7F) };
        const TestBytes head = b;
        b.insert(b.end(), body.begin(), body.end());
        if (flags & 0x10) { b.insert(b.end(), head.begin(), head.end()); b[b.size() - 10] = '3'; b[b.size() - 9] = 'D'; b[b.size() - 8] = 'I'; }
        return b;
    };

    // Layer II folyam: 48 kHz, 96 kbit/s, 288 bájtos keretek; csak a legalsó sáv szól; sztereó és joint keretek váltakoznak
    const auto layer2 = [](bool freeFormat) {
        TestBytes out;
        for (int f = 0; f < 12; ++f) {
            const bool joint = f % 4 == 1;
            BitWriter w;
            w.put(0xFFFD0000u | (freeFormat ? 0x0400u : 0x6400u) | (joint ? 0x40u : 0u), 32);
            for (int sb = 0; sb < 8; ++sb) for (int c = 0; c < (joint && sb >= 4 ? 1 : 2); ++c) w.put(sb == 0 ? 4 : 0, sb < 2 ? 4 : 3);
            for (int c = 0; c < 2; ++c) w.put(2, 2);
            for (int c = 0; c < 2; ++c) w.put(9, 6);
            for (int s = 0; s < 36; s += 3) for (int c = 0; c < 2; ++c) for (int k = 0; k < 3; ++k) w.put(((s + k) / 6) & 1 ? 12 : 2, 4);
            w.out.resize(288, 0);
            out.insert(out.end(), w.out.begin(), w.out.end());
        }
        return out;
    };

    // --- 1. Lebegőpontos kimenet, teljes kivezérlésen belül; tekerés bitre pontosan, a keretek bármely pontjára
    {
        const bool fine = std::any_of(ref.begin(), ref.end(), [](float v) { return v * 32768.0f != std::floor(v * 32768.0f); });
        const bool inside = std::all_of(ref.begin(), ref.end(), [](float v) { return std::fabs(v) <= 1.0f; });
        CHECK(fine && inside, "a hang nem kerekítődik 16 bitre, és nem megy teljes kivezérlés fölé");
        const std::string bad = checkSeeks(refDec.get(), ref, { 20000, 0, 1, 46, 47, 48, 1151, 1152, 1200, 5000, 30001, 43999, 44099, 44100 });
        CHECK(bad.empty(), "tekerés 14 helyre: bitre ugyanaz, mint folyamatosan%s", bad.c_str());
    }

    // --- 2. Címkék a hang után és előtt: a hang ugyanaz, egyetlen bájtjuk sem szólal meg
    {
        // A címkék tartalma itt valódi MP3-keretekből áll: ha a dekóder nem ugorja át őket, megszólalnak
        const TestBytes frames(mp3.begin() + static_cast<std::ptrdiff_t>(at[1]), mp3.end());
        const auto put32 = [](TestBytes& b, size_t p, size_t v) { for (size_t i = 0; i < 4; ++i) b[p + i] = static_cast<uint8_t>(v >> (8 * i)); };
        TestBytes item{ 0, 0, 0, 0, 2, 0, 0, 0, 'A', 'd', 'a', 't', 0 };
        put32(item, 0, frames.size());
        TestBytes ape{ 'A', 'P', 'E', 'T', 'A', 'G', 'E', 'X', 0xD0, 7, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0x80, 0, 0, 0, 0, 0, 0, 0, 0 };
        put32(ape, 12, 32 + item.size() + frames.size());
        const TestBytes apeTag = join({ ape, item, frames, ape });
        TestBytes v1(128, 0);
        std::memcpy(v1.data(), "TAG", 3);
        std::memcpy(v1.data() + 3, "\xFF\xFB\x90\x64", 4);     // keretfejlécnek látszó cím
        const std::string begin = "LYRICSBEGIN", end = "000000LYRICS200";
        const TestBytes lyrics = join({ TestBytes(begin.begin(), begin.end()), frames, TestBytes(end.begin(), end.end()) });
        CHECK(play("ape.mp3", join({ mp3, apeTag })) == ref && play("ape_v1.mp3", join({ mp3, apeTag, v1 })) == ref, "APEv2, illetve APEv2 és ID3v1 a végén");
        TestBytes lyr2 = lyrics;
        {
            char n[7];
            std::snprintf(n, sizeof(n), "%06zu", lyrics.size() - 15);
            std::memcpy(lyr2.data() + lyr2.size() - 15, n, 6);
        }
        CHECK(play("lyrics.mp3", join({ mp3, lyr2, v1 })) == ref, "Lyrics3v2 és ID3v1 a végén");
        auto d = openDecoder(tmp.write("hatul.mp3", join({ mp3, id3("Hatul", 0x10, 0) })));
        CHECK(readInChunks(d.get()) == ref && d && d->tags().title == "Hatul", "ID3v2.4 a fájl végén: a címe is megvan (%s)", d ? d->tags().title.c_str() : "");
        d = openDecoder(tmp.write("ketto.mp3", join({ id3("Elso", 0, 300), id3("Masodik", 0x10, 50), mp3 })));
        CHECK(readInChunks(d.get()) == ref && d && d->tags().title == "Elso", "két ID3v2 egymás után, az egyik lábléccel");
        TestBytes shortTag = id3("Rovid", 0, 700);
        shortTag[8] = 1;                                       // a valódinál kisebb méret: nullák maradnak a hang előtt
        CHECK(play("rovid.mp3", join({ shortTag, mp3 })) == ref, "túl kicsire írt ID3v2-méret: a vágás akkor is pontos");
    }

    // --- 3. Szünetmentes vágás: CRC-s Info-keret, iTunSMPB, két összefűzött fájl
    {
        TestBytes b = mp3;
        b[1] = 0xFA;                                           // CRC jelölve, a „Xing” mégis a CRC nélküli helyen áll (LAME)
        CHECK(play("crc.mp3", b) == ref, "CRC-s Xing-keret: nem szólal meg, és a vágás érvényes");
        const TestBytes bare(mp3.begin() + static_cast<std::ptrdiff_t>(at[1]), mp3.end());
        const size_t raw = (at.size() - 1) * 1152;
        CHECK(play("csupasz.mp3", bare).size() == raw * 2, "fejléc nélkül vágatlan (%zu keret)", raw);
        char text[128];
        std::snprintf(text, sizeof(text), " 00000000 00000240 %08X %016X 00000000", static_cast<unsigned>(raw - 576 - 44100), 44100u);
        TestBytes comm{ 'C', 'O', 'M', 'M', 0, 0, 0, 0, 0, 0, 0, 'e', 'n', 'g', 'i', 'T', 'u', 'n', 'S', 'M', 'P', 'B', 0 };
        comm.insert(comm.end(), text, text + std::strlen(text));
        comm[7] = static_cast<uint8_t>(comm.size() - 10);
        const TestBytes head{ 'I', 'D', '3', 3, 0, 0, 0, 0, 0, static_cast<uint8_t>(comm.size()) };
        CHECK(comm.size() < 128 && play("smpb.mp3", join({ head, comm, bare })) == ref, "iTunSMPB: ugyanaz a vágás, mint a LAME-fejlécből");
        auto d = openDecoder(tmp.write("ketszer.mp3", join({ mp3, mp3 })));
        const auto x = readInChunks(d.get());
        CHECK(d && d->totalFrames() == 2 * 44100 && x.size() == 4 * 44100 && std::equal(ref.begin(), ref.end(), x.begin()) && std::equal(ref.begin(), ref.end(), x.begin() + 2 * 44100),
              "két összefűzött fájl: mindkettő végigszól, a varratnál szünet nélkül (%zu keret)", x.size() / 2);
        const std::string bad = checkSeeks(d.get(), x, { 60000, 44100, 44099, 44200, 10 });
        CHECK(bad.empty(), "tekerés az összefűzött fájlban%s", bad.c_str());
    }

    // --- 4. Sérült és széttolt keretek
    {
        TestBytes gaps, b;
        for (size_t k = 0; k < at.size(); ++k) {
            gaps.insert(gaps.end(), mp3.begin() + static_cast<std::ptrdiff_t>(at[k]), k + 1 < at.size() ? mp3.begin() + static_cast<std::ptrdiff_t>(at[k + 1]) : mp3.end());
            gaps.insert(gaps.end(), k % 3, 0);
        }
        CHECK(play("nullak.mp3", gaps) == ref, "0–2 nulla bájt a keretek között: a hang hiánytalan");
        // Állandó bitrátájú folyamban (Layer II, 288 bájtos keretek) két keret bitrátája érvénytelen: a helyük megmarad
        const TestBytes good = layer2(false);
        TestBytes bad2 = good;
        for (size_t k = 5; k < 7; ++k) bad2[k * 288 + 2] |= 0xF0;
        const auto y = play("ep.mp2", good), x = play("hibas.mp2", bad2);
        const size_t from = 5 * 1152 * 2, to = 7 * 1152 * 2, fade = 240 * 2, later = to + 1152 * 2;   // utána a szűrő fél ezredmásodperc múlva áll be
        const auto it = [](const std::vector<float>& v, size_t i) { return v.begin() + static_cast<std::ptrdiff_t>(i); };
        const bool ok = y.size() == 12 * 1152 * 2 && x.size() == y.size() && std::all_of(it(x, from), it(x, to), [](float v) { return v == 0.0f; }) &&
                        std::equal(x.begin(), it(x, from - fade), y.begin()) && std::equal(it(x, later), x.end(), it(y, later)) && std::fabs(x[from - 1]) < 0.001f && std::fabs(x[to]) < 0.001f;
        float peak = 0.0f, refPeak = 0.0f;
        for (float v : x) peak = std::max(peak, std::fabs(v));
        for (float v : y) refPeak = std::max(refPeak, std::fabs(v));
        CHECK(ok && peak <= refPeak, "két hibás fejléc: lágy szélű csend a helyükön, a többi változatlan (%zu keret, csúcs %.3f / %.3f)", x.size() / 2, peak, refPeak);
        b = mp3;
        b.insert(b.end(), 4096, 0x5A);
        CHECK(play("farok.mp3", b) == ref, "szemét a hang után: az utolsó keret is megszólal");
        b.assign(mp3.begin() + static_cast<std::ptrdiff_t>(at[1]), mp3.begin() + static_cast<std::ptrdiff_t>(at[2]));
        const auto one = play("egy.mp3", b);
        CHECK(one.size() == 1152 * 2 && std::any_of(one.begin(), one.end(), [](float v) { return std::fabs(v) > 0.05f; }), "egyetlen keretből álló fájl");
    }

    // --- 5. 50/15 µs-os kiemelés jelzése: a magas hangok visszahalkulnak, semmi nem lesz hangosabb
    {
        TestBytes b = mp3;
        for (const size_t p : at) b[p + 3] = static_cast<uint8_t>((b[p + 3] & 0xFC) | 1);
        const auto x = play("kiemeles.mp3", b);
        const auto level = [&](const std::vector<float>& v, int c, double f) { return 20 * std::log10(toneAmp(v, 2, static_cast<size_t>(c), 11025, 11025, f, 44100)); };
        const auto want = [](double f) { const double w = 2 * kPi * f; return 10 * std::log10((1 + w * w * 225e-12) / (1 + w * w * 2500e-12)); };
        const bool ok = x.size() == ref.size();
        const double l = ok ? level(x, 0, 440) - level(ref, 0, 440) : 9, r = ok ? level(x, 1, 1000) - level(ref, 1, 1000) : 9;
        CHECK(std::fabs(l - want(440)) < 0.02 && std::fabs(r - want(1000)) < 0.02, "kiemelés visszavonva: 440 Hz %.3f dB (várt %.3f), 1 kHz %.3f dB (várt %.3f)", l, want(440), r, want(1000));
    }

    // --- 6. Vegyes blokk ablaka: egy indító blokk lecsengése a legalsó sávokban nem függhet attól, hogy a következő, néma rövid blokk vegyes-e
    {
        const auto stream = [](bool mixedStart, bool mixedShort) {
            BitWriter w;
            w.put(0xFFFB90C0u, 32);
            w.put(0, 9 + 5 + 4);
            for (int gr = 0; gr < 2; ++gr) {
                w.put(gr ? 0 : 5, 12); w.put(gr ? 0 : 1, 9); w.put(200, 8); w.put(0, 4); w.put(1, 1);
                w.put(gr ? 2 : 1, 2); w.put(gr ? mixedShort : mixedStart, 1);
                w.put(gr ? 0 : 1, 5); w.put(0, 5); w.put(0, 9); w.put(0, 3);
            }
            w.put(0, 3 + 2);                                    // egy (1, 1) pár, mindkettő pozitív
            w.align();
            w.out.resize(417, 0);
            for (int i = 0; i < 2; ++i) {                       // két néma keret
                BitWriter z;
                z.put(0xFFFB90C0u, 32);
                z.out.resize(417, 0);
                w.out.insert(w.out.end(), z.out.begin(), z.out.end());
            }
            return w.out;
        };
        for (const bool start : { false, true }) {
            const auto a = play("vegyes.mp3", stream(start, true)), b = play("tiszta.mp3", stream(start, false));
            double diff = a.size() == b.size() && a.size() == 3 * 1152 ? 0.0 : 9.0, peak = 0.0;
            for (size_t i = 0; diff < 9.0 && i < a.size(); ++i) { diff = std::max(diff, std::fabs(double(a[i]) - b[i])); peak = std::max(peak, std::fabs(double(b[i]))); }
            CHECK(peak > 0.005 && peak < 0.9 && diff < peak * 1e-5, "%s indító blokk után a vegyes és a tiszta rövid blokk egyformán cseng le (csúcs %.4f, eltérés %.1e)", start ? "vegyes" : "tiszta", peak, diff);
        }
    }

    // --- 7. Layer II szabad bitrátával: a kiosztási tábla a valódi bitráta (96 kbit/s) szerinti, sztereó és joint keretek váltakoznak
    {
        const auto a = play("szabad.mp2", layer2(true)), b = play("rendes.mp2", layer2(false));
        float peak = 0.0f;
        for (float v : b) peak = std::max(peak, std::fabs(v));
        CHECK(b.size() == 12 * 1152 * 2 && peak > 0.02f && a == b, "szabad bitrátájú Layer II: ugyanaz, mint a jelölt 96 kbit/s (%zu keret)", a.size() / 2);
    }
}
/** 5.8.0: Ogg Vorbis: kezdő vágás, üres lapok, szemét a lapok között, elveszett lap. Az adat a tests/data felvételének átírt lapjaiból készül. */
static void testVorbis580() {
    std::printf("[5.8-V] Ogg Vorbis: a folyam eleje, üres lapok, szemét és elveszett lap\n");
    const TestDir tmp("aq_vorbis_580");
    const TestBytes ogg = readFile(kData + "/player_stereo44.ogg");
    const auto ref = readInChunks(openDecoder(kData + "/player_stereo44.ogg").get());
    // A csomagok, és hogy a hang hol tart utánuk; utána új lapok, laponként legfeljebb 12 csomaggal
    std::vector<TestBytes> packets(1);
    std::vector<size_t> pageAt;
    for (size_t p = 0; p + 27 < ogg.size() && std::memcmp(&ogg[p], "OggS", 4) == 0;) {
        pageAt.push_back(p);
        const size_t ns = ogg[p + 26];
        size_t q = p + 27 + ns;
        for (size_t i = 0; i < ns; ++i) {
            const size_t n = ogg[p + 27 + i];
            packets.back().insert(packets.back().end(), ogg.begin() + static_cast<std::ptrdiff_t>(q), ogg.begin() + static_cast<std::ptrdiff_t>(q + n));
            q += n;
            if (n < 255) packets.emplace_back();
        }
        p = q;
    }
    packets.pop_back();
    if (pageAt.size() != 4 || packets.size() < 40 || ref.size() != 44100 * 2) {
        CHECK(false, "a Vorbis-tesztfájl szerkezete nem a várt (%zu lap, %zu csomag, %zu minta)", pageAt.size(), packets.size(), ref.size() / 2);
        return;
    }
    const auto play = [&](const char* name, const TestBytes& b) { return readInChunks(openDecoder(tmp.write(name, b)).get()); };
    // Az eredeti lapok; a hanglapok sorszámozott helye eltolható, és eléjük beszúrható bármi
    const auto rebuild = [&](int64_t shift, const TestBytes& between) {
        TestBytes b;
        for (size_t k = 0; k < 4; ++k) {
            const size_t end = k + 1 < 4 ? pageAt[k + 1] : ogg.size();
            if (k >= 2) b.insert(b.end(), between.begin(), between.end());
            const size_t p = b.size();
            b.insert(b.end(), ogg.begin() + static_cast<std::ptrdiff_t>(pageAt[k]), ogg.begin() + static_cast<std::ptrdiff_t>(end));
            if (k < 2) continue;
            uint64_t g = 0;
            for (int i = 0; i < 8; ++i) g |= uint64_t(b[p + 6 + static_cast<size_t>(i)]) << (8 * i);
            g = static_cast<uint64_t>(static_cast<int64_t>(g) + shift);
            for (int i = 0; i < 8; ++i) b[p + 6 + static_cast<size_t>(i)] = static_cast<uint8_t>(g >> (8 * i));
            sealOggPage(b, p, end - pageAt[k]);
        }
        return b;
    };
    CHECK(play("ugyanaz.ogg", rebuild(0, {})) == ref, "az átírt lapok szerkezete jó");
    {
        auto d = openDecoder(tmp.write("eleje.ogg", rebuild(-100, {})));
        const auto x = readInChunks(d.get());
        const bool same = x.size() == ref.size() - 200 && std::equal(x.begin(), x.end(), ref.begin() + 200);
        const std::string bad = checkSeeks(d.get(), x, { 0, 50, 20000, 37300, 40000, 43000 });
        CHECK(d && d->totalFrames() == 44000 && same && bad.empty(), "az első lap szerint eldobandó 100 minta nem szól, tekerés%s (%zu keret)", bad.c_str(), x.size() / 2);
        d = openDecoder(tmp.write("kivagott.ogg", rebuild(50000, {})));
        const auto y = readInChunks(d.get());
        const std::string bad2 = checkSeeks(d.get(), ref, { 0, 20000, 40000, 43000 });
        CHECK(d && d->totalFrames() == 44100 && y == ref && bad2.empty(), "hosszabb felvételből kivágott folyam: jó hossz, tekerés%s", bad2.c_str());
    }
    {
        // Üres lap a csomag közepén is: a csomagok 255 bájtos darabjai külön lapokra kerülnek
        TestBytes b(ogg.begin(), ogg.begin() + static_cast<std::ptrdiff_t>(pageAt[2]));
        uint32_t seq = 2;
        const auto add = [&](const TestBytes& page) { b.insert(b.end(), page.begin(), page.end()); };
        const auto body = [&](size_t from, size_t to) { return TestBytes(ogg.begin() + static_cast<std::ptrdiff_t>(from), ogg.begin() + static_cast<std::ptrdiff_t>(to)); };
        for (size_t k = 2; k < 4; ++k) {
            const size_t p = pageAt[k], ns = ogg[p + 26];
            size_t q = p + 27 + ns;
            uint64_t g = 0;
            for (int i = 0; i < 8; ++i) g |= uint64_t(ogg[p + 6 + static_cast<size_t>(i)]) << (8 * i);
            for (size_t i = 0; i < ns; ++i) {
                const size_t n = ogg[p + 27 + i];
                const bool inside = i > 0 && ogg[p + 27 + i - 1] == 255, last = i + 1 == ns;
                add(oggPage(static_cast<uint8_t>((inside ? 1 : 0) | (last && k == 3 ? 4 : 0)), last ? g : UINT64_MAX, seq++, { static_cast<uint8_t>(n) }, body(q, q + n)));
                if (!(last && k == 3)) add(oggPage(0, UINT64_MAX, seq++, {}, {}));
                q += n;
            }
        }
        const auto x = play("ures.ogg", b);
        CHECK(x == ref, "üres lapok a csomagok között és belsejében: a hang hiánytalan (%zu keret)", x.size() / 2);
    }
    {
        TestBytes junk(3000, 0x4F);
        const char fake[] = "OggS\0\0";                          // csonka lapfejléc, hibás összeggel
        junk.insert(junk.begin() + 1500, fake, fake + 6);
        auto d = openDecoder(tmp.write("szemet.ogg", rebuild(0, junk)));
        const auto x = readInChunks(d.get());
        const std::string bad = checkSeeks(d.get(), ref, { 0, 20000, 40000, 43000 });
        CHECK(x == ref && bad.empty(), "szemét a lapok között: a hang hiánytalan (%zu keret), tekerés%s", x.size() / 2, bad.c_str());
    }
    {
        // Egy lap elveszett, a következő egy csomag folytatásával kezdődik: a maradék kimarad, utána szól tovább
        TestBytes b(ogg.begin(), ogg.begin() + static_cast<std::ptrdiff_t>(pageAt[2]));
        uint32_t seq = 2;
        const size_t per = 5;
        TestBytes lacing, data;
        std::vector<TestBytes> pages;
        std::vector<bool> cont;
        bool inside = false;
        for (size_t i = 3; i < packets.size(); ++i) {
            packets[i].resize(std::max<size_t>(packets[i].size(), 300), 0);   // a kódolt adat utáni bájtok nem számítanak; így egy csomag két darab
            for (size_t o = 0; o <= packets[i].size(); o += 255) {
                const size_t n = std::min<size_t>(255, packets[i].size() - o);
                if (lacing.empty()) cont.push_back(inside);
                lacing.push_back(static_cast<uint8_t>(n));
                data.insert(data.end(), packets[i].begin() + static_cast<std::ptrdiff_t>(o), packets[i].begin() + static_cast<std::ptrdiff_t>(o + n));
                inside = n == 255;
                const bool end = i + 1 == packets.size() && n < 255;
                if (lacing.size() == per || end) {
                    pages.push_back(oggPage(static_cast<uint8_t>((cont.back() ? 1 : 0) | (end ? 4 : 0)), end ? 44100 : UINT64_MAX, seq++, lacing, data));
                    lacing.clear();
                    data.clear();
                }
            }
        }
        size_t drop = 0;
        for (size_t k = 8; k + 6 < pages.size() && drop == 0; ++k) if (cont[k + 1]) drop = k;
        for (size_t k = 0; k < pages.size(); ++k) if (k != drop) b.insert(b.end(), pages[k].begin(), pages[k].end());
        const auto x = play("elveszett.ogg", b);
        const size_t tail = 4000;   // a vége ugyanaz, tehát tovább szólt, zaj nélkül
        float peak = 0.0f, refPeak = 0.0f;
        for (float v : x) peak = std::max(peak, std::fabs(v));
        for (float v : ref) refPeak = std::max(refPeak, std::fabs(v));
        bool same = x.size() > 60000 && x.size() < ref.size();
        // Az utolsó lap vágása a helyzet ismerete nélkül nem mindig lehetséges, ezért a lecsengést a hang belsejében keressük
        const auto it = same ? std::search(x.begin(), x.end(), ref.end() - static_cast<std::ptrdiff_t>(2 * tail + 4000), ref.end() - 4000) : x.end();
        same = same && it != x.end();
        CHECK(drop > 0 && same && peak < refPeak * 1.05f, "elveszett lap, félbemaradt csomaggal: utána szól tovább (%zu keret, csúcs %.3f / %.3f)", x.size() / 2, peak, refPeak);
    }
}
/** Időkorlátos futtatás külön szálon; false: a korlátig nem végzett (végtelen ciklus). A szál ilyenkor a program végéig fut. */
static bool finishesIn(int seconds, std::function<void()> work) {
    auto done = std::make_shared<std::promise<void>>();
    auto ready = done->get_future();
    std::thread([done, work = std::move(work)] { work(); done->set_value(); }).detach();
    return ready.wait_for(std::chrono::seconds(seconds)) == std::future_status::ready;
}

/** Egy fájl eleje és vége, közte tetszőlegesen sok nulla bájt, foglalás nélkül. */
struct HoleSource final : ByteSource {
    TestBytes head, tail;
    uint64_t hole;
    HoleSource(TestBytes h, uint64_t n, TestBytes t) : head(std::move(h)), tail(std::move(t)), hole(n) {}
    size_t readAt(uint64_t off, void* dst, size_t len) override {
        if (off >= size()) return 0;
        len = static_cast<size_t>(std::min<uint64_t>(len, size() - off));
        std::memset(dst, 0, len);
        const auto put = [&](const TestBytes& b, uint64_t at) {
            const uint64_t from = std::max(off, at), to = std::min(off + len, at + b.size());
            if (from < to) std::memcpy(static_cast<uint8_t*>(dst) + (from - off), b.data() + (from - at), static_cast<size_t>(to - from));
        };
        put(head, 0);
        put(tail, head.size() + hole);
        return len;
    }
    uint64_t size() const override { return head.size() + hole + tail.size(); }
};

/** 5.8.0: a dekóderek független kódátnézésének találatai, mindegyik a hibát előhozó, itt összerakott fájllal. */
static void testReview580() {
    std::printf("[5.8-R] A dekóderek átnézésének javításai\n");
    const TestDir tmp("aq_atnezes_580");

    // --- 1. AAC csatolócsatorna be nem jelentve (nincs PCE)
    {
        using aac580::makeAsc;
        using aac580::makeM4a;
        const auto cce = [](aac580::BitWriter& w, bool independent) {   // a 0-s pár mindkét csatornájához, egységnyi erősítéssel
            w.put(2, 3); w.put(0, 4); w.put(independent, 1); w.put(0, 3); w.put(1, 1); w.put(0, 4); w.put(0, 2); w.put(0, 2); w.put(1, 2);
            aac580::putChannel(w, 14, 172);
        };
        const auto packet = [&](int coupled, bool independent = true) {
            aac580::BitWriter w;
            aac580::putCpe(w, 9, 22);
            for (int i = 0; i < coupled; ++i) cce(w, independent);
            return aac580::finish(w);
        };
        const auto decode = [](const TestBytes& f) { auto d = aac580::openBytes(f); return d ? decodeAll(*d) : std::vector<float>{}; };
        std::vector<TestBytes> twice(12, packet(1));
        twice[0] = packet(2);
        auto x = std::make_shared<std::vector<float>>();
        const TestBytes file = makeM4a(makeAsc(4, 2), twice, 44100);
        const bool ends = finishesIn(20, [x, file, decode] { *x = decode(file); });
        CHECK(ends && !x->empty(), "AAC: az első csomagban kétszer szereplő csatolócsatorna nem fagyaszt le, a többi csomag szól");

        // A csomag a célpárral kezdődik: a csatolt hang az első csomagból sem hiányozhat
        aac580::BitWriter w;
        w.put(0, 3); w.put(0, 4);
        aac580::putChannel(w, 14, 172);
        const auto base = decode(makeM4a(makeAsc(4, 2), std::vector<TestBytes>(12, packet(0)), 44100));
        const auto extra = decode(makeM4a(makeAsc(4, 1), std::vector<TestBytes>(12, aac580::finish(w)), 44100));
        std::vector<float> want = base;
        for (size_t i = 0; i < want.size() && i / 2 < extra.size(); ++i) want[i] += extra[i / 2];
        for (const bool independent : { true, false }) {
            const double diff = aac580::worstDiff(decode(makeM4a(makeAsc(4, 2), std::vector<TestBytes>(12, packet(1, independent)), 44100)), want);
            CHECK(extra.size() * 2 == base.size() && diff < 2e-6, "AAC: a célja után álló, %s csatolócsatorna már az első csomagban is szól (eltérés %.1e)", independent ? "független" : "függő", diff);
        }

        // Véletlen bithibák: bármi lehet a hang, de a dekóder mindig végez
        const bool all = finishesIn(120, [=] {
            uint32_t r = 580;
            const auto next = [&r] { r = r * 1664525u + 1013904223u; return r >> 8; };
            for (int i = 0; i < 150; ++i) {
                std::vector<TestBytes> p(12, packet(1 + i % 2));
                if (i % 4 == 3) p[0] = packet(1, false);
                for (auto& b : p) for (uint32_t k = next() % 4; k > 0; --k) b[next() % b.size()] ^= static_cast<uint8_t>(1u << (next() % 8));
                decode(makeM4a(makeAsc(4, i % 3 == 0 ? 0 : 2), p, 44100));
            }
        });
        CHECK(all, "AAC: 150 sérült csatolócsatornás fájl, egyik sem fagyaszt le");
    }

    // --- 1b. AAC MAIN profil: hangos részről halkba tekerve az előrejelző (a fő és a csatolt csatornán is) nem hozhatja át a régi hangot
    for (const bool coupled : { false, true }) {
        const auto channel = [](aac580::BitWriter& w, uint32_t gain, bool predict) {      // mint a putChannel, a 9-es vonalon, előrejelzéssel
            w.put(gain, 8); w.put(0, 1); w.put(0, 2); w.put(0, 1); w.put(3, 6); w.put(predict, 1);
            if (predict) w.put(7, 4);                                                     // nincs nullázás, mindhárom sáv előrejelzett
            w.put(0, 4); w.put(2, 5); w.put(7, 4); w.put(1, 5); w.code("0"); w.put(0, 3); w.code("1010"); w.code("0");
        };
        std::vector<TestBytes> packets;
        for (int i = 0; i < 160; ++i) {
            const uint32_t gain = i < 60 ? 180 : 140;
            aac580::BitWriter w;
            w.put(0, 3); w.put(0, 4);
            channel(w, coupled ? 100 : gain, !coupled);
            if (coupled) {
                w.put(2, 3); w.put(0, 4); w.put(1, 1); w.put(0, 3); w.put(0, 1); w.put(0, 4); w.put(0, 2); w.put(1, 2);
                channel(w, gain, true);
            }
            packets.push_back(aac580::finish(w));
        }
        TestBytes asc = aac580::makeAsc(4, 1);
        asc[0] = static_cast<uint8_t>((asc[0] & 7) | (1 << 3));                           // MAIN
        auto d = aac580::openBytes(aac580::makeM4a(asc, packets, 44100));
        const auto x = d ? decodeAll(*d) : std::vector<float>{};
        const auto peak = [](const std::vector<float>& v, size_t from, size_t n) { float p = 0; for (size_t i = from; i < from + n && i < v.size(); ++i) p = std::max(p, std::fabs(v[i])); return p; };
        std::vector<float> loud(2048);
        const bool ok = d && x.size() == 159 * 1024 && d->seek(50 * 1024) && d->read(loud.data(), 2048) == 2048 && d->seek(100 * 1024);
        const auto y = ok ? decodeAll(*d) : std::vector<float>{};
        const float before = peak(loud, 0, 2048), want = peak(x, 100 * 1024, 20480), got = peak(y, 0, 20480);
        CHECK(ok && before > 5 * want && want > 0 && got <= 1.1f * want && peak(y, 40960, 8192) > 0, "AAC MAIN, %s csatorna: hangosból halkba tekerve nincs hangosabb zavar (előtte %.4f, várt %.4f, kapott %.4f)",
              coupled ? "csatolt" : "fő", before, want, got);
    }

    // --- 2. MP3: megbízható fejléc után egy második Xing-keret a tekerés útjában
    TestBytes mp3 = readFile(kData + "/player_stereo44.mp3");
    if (mp3.size() > 128) mp3.resize(mp3.size() - 128);        // az ID3v1 nélkül
    std::vector<size_t> at;
    for (size_t p = 0; p + 4 <= mp3.size() && mp3[p] == 0xFF && mp3[p + 1] == 0xFB;) {
        static constexpr uint32_t kKbps[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
        at.push_back(p);
        p += 144000u * kKbps[mp3[p + 2] >> 4] / 44100u + ((mp3[p + 2] >> 1) & 1u);
    }
    if (at.size() > 25 && std::memcmp(&mp3[36], "Xing", 4) == 0 && (mp3[43] & 3) == 3) {
        TestBytes b = mp3;
        b.insert(b.begin() + static_cast<std::ptrdiff_t>(at[15]), mp3.begin(), mp3.begin() + static_cast<std::ptrdiff_t>(at[1]));
        for (int i = 0; i < 4; ++i) b[48 + static_cast<size_t>(i)] = static_cast<uint8_t>(b.size() >> (24 - 8 * i));
        const size_t lame = 52 + ((mp3[43] & 4) ? 100 : 0) + ((mp3[43] & 8) ? 4 : 0) + 34;
        uint32_t c = 0;
        for (size_t i = 0; i < lame; ++i) { c ^= b[i]; for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0xA001u : c >> 1; }
        b[lame] = static_cast<uint8_t>(c >> 8);
        b[lame + 1] = static_cast<uint8_t>(c);
        const std::string f = tmp.write("ket_xing.mp3", b);
        auto d = openDecoder(f);
        const auto x = readInChunks(d.get());
        std::string bad;
        for (const size_t p : { size_t(30000), size_t(44099), size_t(17000), size_t(100) }) bad += checkSeeks(openDecoder(f).get(), x, { p });   // mindig friss dekóderrel
        bad += checkSeeks(d.get(), x, { 30000, 0, 44099 });
        CHECK(d && d->totalFrames() == 44100 && x.size() == 44100 * 2 && bad.empty(), "MP3: második Xing-keret a fájl közepén: a hossz marad, a tekerés pontos%s (%zu keret)", bad.c_str(), x.size() / 2);
    } else {
        CHECK(false, "az MP3-tesztfájl szerkezete nem a várt (%zu keret)", at.size());
    }

    // --- 3. Összefűzött FLAC: a második rész számozása elölről indul; visszatekerés az elsőbe
    {
        const TestBytes flac = readFile(kData + "/player_stereo44.flac");
        const auto ref = readInChunks(openDecoder(kData + "/player_stereo44.flac").get());
        size_t audio = 4;
        while (audio + 4 < flac.size()) {
            const bool last = (flac[audio] & 0x80) != 0;
            audio += 4 + ((size_t(flac[audio + 1]) << 16) | (size_t(flac[audio + 2]) << 8) | flac[audio + 3]);
            if (last) break;
        }
        std::vector<float> whole = ref;
        whole.insert(whole.end(), ref.begin(), ref.end());
        for (const uint32_t total : { 88200u, 0u }) {
            TestBytes b = flac;
            b.insert(b.end(), flac.begin() + static_cast<std::ptrdiff_t>(audio), flac.end());
            b[21] &= 0xF0;                                 // a kiírt hossz
            for (int i = 0; i < 4; ++i) b[22 + static_cast<size_t>(i)] = static_cast<uint8_t>(total >> (24 - 8 * i));
            auto d = openDecoder(tmp.write("ketszer.flac", b));
            const auto x = readInChunks(d.get());
            const std::string bad = checkSeeks(d.get(), whole, { 20000, 0, 60000, 44100, 44099, 88000, 100 });
            CHECK(x == whole && bad.empty(), "FLAC: két összefűzött rész, kiírt hossz %u: hiánytalan (%zu keret), tekerés oda-vissza%s", total, x.size() / 2, bad.c_str());
        }
    }

    // --- 4. MP3: óriási szakadás nem foglal memóriát, a kicsi helye megmarad
    {
        TestBytes frame{ 0xFF, 0xF3, 0x14, 0xC0 };             // 24 kHz, mono, 8 kbit/s: 24 bájtos, néma keret
        frame.resize(24, 0);
        TestBytes four;
        for (int i = 0; i < 4; ++i) four.insert(four.end(), frame.begin(), frame.end());
        for (const auto& [lost, want] : std::vector<std::pair<uint64_t, uint64_t>>{ { 1000, 1008 }, { 2000000, 8 } }) {
            auto d = openDecoder("x.mp3", nullptr, false, std::make_shared<HoleSource>(four, lost * 24, four));
            CHECK(d && d->totalFrames() == want * 576, "MP3: %llu keretnyi szakadás: %llu keret hosszú, várt %llu", static_cast<unsigned long long>(lost),
                  static_cast<unsigned long long>(d ? d->totalFrames() / 576 : 0), static_cast<unsigned long long>(want));
        }
    }

    // --- 5. Sokcsatornás WavPack: a puffernél hosszabb, sérült blokk eleje sem szólalhat meg
    {
        constexpr size_t kStreams = 200, kCh = 2 * kStreams, kBlock = 11025;
        const TestBytes wv = readFile(kData + "/player_stereo44.wv");
        const auto ref = readInChunks(openDecoder(kData + "/player_stereo44.wv").get());
        const auto le32 = [](const TestBytes& v, size_t p) { return v[p] | (uint32_t(v[p + 1]) << 8) | (uint32_t(v[p + 2]) << 16) | (uint32_t(v[p + 3]) << 24); };
        const auto put32 = [](TestBytes& v, size_t p, uint32_t x) { for (size_t i = 0; i < 4; ++i) v[p + i] = static_cast<uint8_t>(x >> (8 * i)); };
        const auto build = [&](size_t damaged) {               // a sztereó blokk kStreams példányban, közös csatornakiosztással
            TestBytes out;
            for (size_t k = 0, p = 0; k < 2; ++k) {
                const size_t len = 8 + le32(wv, p + 4);
                for (size_t s = 0; s < kStreams; ++s) {
                    TestBytes b(wv.begin() + static_cast<std::ptrdiff_t>(p), wv.begin() + static_cast<std::ptrdiff_t>(p + len));
                    if (s == 0) {
                        const uint8_t info[8] = { 0x0D, 3, uint8_t((kCh - 1) & 0xFF), uint8_t((kStreams - 1) & 0xFF),
                                                  uint8_t(((kCh - 1) >> 8) | (((kStreams - 1) >> 4) & 0xF0)), 0, 0, 0 };
                        b.insert(b.begin() + 32, info, info + 8);
                    }
                    put32(b, 4, static_cast<uint32_t>(b.size() - 8));
                    put32(b, 12, 2 * kBlock);
                    put32(b, 24, (le32(b, 24) & ~0x1800u) | (s == 0 ? 0x800u : 0u) | (s + 1 == kStreams ? 0x1000u : 0u));
                    if (k == 0 && s == damaged) b[b.size() - 60] ^= 0x08;   // a blokk végén: az első adag kibontása még hibátlan
                    uint32_t sum = 0xFFFFFFFFu;                // a blokk összege jó, csak a kibontott hangé nem
                    for (size_t q = 0; q + 6 < b.size(); q += 2) sum = sum * 3 + b[q] + (uint32_t(b[q + 1]) << 8);
                    put32(b, b.size() - 4, sum);
                    out.insert(out.end(), b.begin(), b.end());
                }
                p += len;
            }
            return out;
        };
        // Keretenként: 'n' csupa nulla, 'e' minden csatorna az eredeti, 'x' más
        const auto play = [&](AudioDecoder* d, size_t from) {
            std::string r;
            std::vector<float> buf(1000 * kCh);
            for (size_t n; d && (n = d->read(buf.data(), 1000)) > 0;)
                for (size_t i = 0; i < n; ++i) {
                    const size_t f = from + r.size();
                    bool zero = true, same = f < ref.size() / 2;
                    for (size_t c = 0; c < kCh; ++c) { const float v = buf[i * kCh + c]; zero = zero && v == 0.0f; same = same && v == ref[2 * f + (c & 1)]; }
                    r += same ? 'e' : zero ? 'n' : 'x';
                }
            return r;
        };
        if (wv.size() > 40 && ref.size() == 44100 * 2 && le32(wv, 20) == kBlock) {
            auto d = openDecoder("x.wv", nullptr, false, std::make_shared<TestSource>(build(kStreams)));
            const std::string x = play(d.get(), 0);
            const std::string y = d && d->seek(3000) ? play(d.get(), 3000) : "";
            CHECK(d && d->channels() == kCh && x == std::string(2 * kBlock, 'e') && y == std::string(2 * kBlock - 3000, 'e'), "WavPack, %zu csatorna, adagokban olvasott ép blokk: hibátlan, tekerés után is (%zu keret)", kCh, x.size());
            d = openDecoder("x.wv", nullptr, false, std::make_shared<TestSource>(build(57)));
            const auto silent = [&](const std::string& r, size_t from) {   // a sérült blokk végéig csend, 5 ms-os átmenet, utána az eredeti
                size_t bad = r.size() == 2 * kBlock - from ? 0 : 1;
                for (size_t i = 0; i < r.size(); ++i) {
                    const size_t f = from + i;
                    const bool quiet = r[i] == 'n' || (r[i] == 'e' && ref[2 * f] == 0.0f && ref[2 * f + 1] == 0.0f);
                    bad += f < kBlock ? !quiet : f >= kBlock + 220 && r[i] != 'e';
                }
                return bad;
            };
            // Hiányzó blokk helyén állva előretekerés a következő, már betöltött blokk belsejébe
            TestBytes gap = wv;
            const size_t second = 8 + le32(wv, 4);
            gap.erase(gap.begin() + static_cast<std::ptrdiff_t>(second), gap.begin() + static_cast<std::ptrdiff_t>(second + 8 + le32(wv, second + 4)));
            const auto whole = readInChunks(openDecoder("x.wv", nullptr, false, std::make_shared<TestSource>(gap)).get());
            auto g = openDecoder("x.wv", nullptr, false, std::make_shared<TestSource>(gap));
            std::vector<float> skip(12000 * 2);
            const bool inside = g && g->read(skip.data(), 12000) == 12000;
            const std::string off = checkSeeks(g.get(), whole, { 25000 });
            CHECK(inside && whole.size() == ref.size() && off.empty(), "WavPack: hiányzó blokk helyéről a következő blokkba tekerve ugyanaz szól, mint folyamatosan%s", off.c_str());

            const size_t bad = silent(play(d.get(), 0), 0), bad2 = d && d->seek(3000) ? silent(play(d.get(), 3000), 3000) : 1;
            CHECK(bad == 0 && bad2 == 0, "WavPack, %zu csatorna, a blokk 58. párja sérült: a teljes blokk helyén csend, tekerés után is (%zu, %zu hibás keret)", kCh, bad, bad2);
        } else {
            CHECK(false, "a WavPack-tesztfájl szerkezete nem a várt");
        }
    }

    // --- 6. Nem véges minta a fájlban: a lejátszó nullát ad helyette, minden más bitre az eredeti
    {
        std::vector<float> src(4000 * 2);
        for (size_t i = 0; i < src.size(); ++i) src[i] = static_cast<float>(0.7 * std::sin(0.01 * static_cast<double>(i)));
        std::vector<float> want = src;
        const float odd[] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity() };
        for (size_t k = 0; k < 3; ++k) { src[1001 + 500 * k] = odd[k]; want[1001 + 500 * k] = 0.0f; }
        src[3000] = want[3000] = 1e30f;
        src[3001] = want[3001] = 1e-41f;
        const std::string path = tmp.write("nan.wav", {});
        writeWavFloat(path, 48000, 2, src);
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        const bool open = p.open(path);
        const auto x = pullFrames(p, *out, 3000);
        CHECK(open && x.size() == 6000 && std::memcmp(x.data(), want.data(), x.size() * sizeof(float)) == 0, "NaN és végtelen a fájlban: a lejátszó kimenetén nulla, a többi minta bitre ugyanaz");
        p.stop();
    }

    // --- 7. xHE-AAC, 1560 csomagon át független csomag nélkül: a tekerés nem dekódol a fájl elejétől
    {
        constexpr size_t kFrame = 2048, kRepeat = 40, kNear = 40 + 39 * kRepeat;
        const TestBytes file = readFile(kData + "/aac_xhe_mono44.m4a");
        size_t off = aac580::boxWord(file, "stco", 8);
        std::vector<TestBytes> one, packets;
        for (uint32_t i = 0; i < aac580::boxWord(file, "stsz", 8) && i < 48; ++i) {
            const size_t n = aac580::boxWord(file, "stsz", 12 + 4 * i);
            if (off + n > file.size()) break;
            one.emplace_back(file.begin() + static_cast<std::ptrdiff_t>(off), file.begin() + static_cast<std::ptrdiff_t>(off + n));
            off += n;
        }
        const char kEsds[] = "esds";
        size_t p = static_cast<size_t>(std::search(file.begin(), file.end(), kEsds, kEsds + 4) - file.begin()) + 8;
        const auto tag = [&](uint8_t want, size_t skip) {      // leíró: típus, 1–4 bájtos hossz
            if (p + 6 > file.size() || file[p] != want) return size_t(0);
            size_t n = 0;
            for (++p; p < file.size(); ) { const uint8_t c = file[p++]; n = (n << 7) | (c & 0x7F); if (!(c & 0x80)) break; }
            p += skip;
            return n;
        };
        const size_t ascLen = tag(3, 3) && tag(4, 13) ? tag(5, 0) : 0;
        if (one.size() == 48 && ascLen > 0 && ascLen < 100 && p + ascLen <= file.size()) {
            const TestBytes asc(file.begin() + static_cast<std::ptrdiff_t>(p), file.begin() + static_cast<std::ptrdiff_t>(p + ascLen));
            packets.assign(one.begin(), one.begin() + 40);
            for (size_t k = 0; k < kRepeat; ++k) packets.insert(packets.end(), one.begin() + 1, one.begin() + 40);
            packets.insert(packets.end(), one.begin() + 40, one.end());
            size_t before = 0;
            for (size_t i = 0; i < 1500; ++i) before += packets[i].size();
            auto src = std::make_shared<TestSource>(aac580::makeM4a(asc, packets, 44100, kFrame));
            auto d = openDecoder("x.m4a", nullptr, false, src);
            const uint64_t start = src->bytesRead;
            const auto t0 = std::chrono::steady_clock::now();
            const bool sought = d && d->seek(1500 * kFrame + 100);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            const uint64_t used = src->bytesRead - start;
            const auto x = sought ? decodeAll(*d) : std::vector<float>{};
            const size_t quiet = (kNear - 1500) * kFrame - 100;
            const bool whole = x.size() == quiet + 8 * kFrame;
            const bool silent = whole && std::all_of(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(quiet), [](float v) { return v == 0.0f; });
            const double tone = whole ? toneAmp(x, 1, 0, quiet + 4 * kFrame, 3 * kFrame, 440, 44100) : 0;
            CHECK(used < before / 4 && silent && std::abs(tone - 0.248) < 0.01, "xHE-AAC: messze a legközelebbi független csomag: korlátos tekerés (%llu / %zu bájt, %.0f ms), csend, majd ép hang (%.3f)",
                  static_cast<unsigned long long>(used), before, ms, tone);
            const auto y = d && d->seek((kNear + 4) * kFrame) ? decodeAll(*d) : std::vector<float>{};
            CHECK(y.size() == 4 * kFrame && std::abs(toneAmp(y, 1, 0, 0, 3 * kFrame, 440, 44100) - 0.248) < 0.01, "xHE-AAC: közeli független csomagnál a célnál rögtön ép hang");
        } else {
            CHECK(false, "az xHE-AAC-tesztfájl szerkezete nem a várt (%zu csomag, %zu bájtos beállítás)", one.size(), ascLen);
        }
    }

    // --- 8. APE: képtelen hangadathossz félbevágott fájlban
    {
        TestBytes b = readFile(kData + "/ape_stereo16.ape");
        const size_t third = b.size() > 100 ? b[84] | (size_t(b[85]) << 8) | (size_t(b[86]) << 16) : 0;   // a 3. keret helye
        const auto ref = readInChunks(openDecoder(kData + "/player_stereo44.wv").get());
        if (third > 100 && third + 500 < b.size()) {
            std::fill(b.begin() + 24, b.begin() + 32, uint8_t(0xFF));
            b.resize(third + 500);
            const auto x = readInChunks(openDecoder(tmp.write("kepetelen.ape", b)).get());
            CHECK(x.size() == 2 * 4096 * 2 && std::equal(x.begin(), x.end(), ref.begin()), "APE: képtelen hangadathossz félbevágott fájlban: az ép keretek végéig szól (%zu keret)", x.size() / 2);
        } else {
            CHECK(false, "az APE-tesztfájl szerkezete nem a várt");
        }
    }

    // --- 10. MP3 kiemelés: a csendbe forduló hang lecsengésében nincs denormális minta
    {
        TestBytes b;
        for (int f = 0; f < 12; ++f) {
            BitWriter w;
            w.put(0xFFFD6401u, 32);
            if (f < 4) {
                for (int sb = 0; sb < 8; ++sb) for (int c = 0; c < 2; ++c) w.put(sb == 0 ? 4 : 0, sb < 2 ? 4 : 3);
                for (int c = 0; c < 2; ++c) w.put(2, 2);
                for (int c = 0; c < 2; ++c) w.put(9, 6);
                for (int s = 0; s < 36; s += 3) for (int c = 0; c < 2; ++c) for (int k = 0; k < 3; ++k) w.put(((s + k) / 6) & 1 ? 12 : 2, 4);
            }
            w.out.resize(288, 0);
            b.insert(b.end(), w.out.begin(), w.out.end());
        }
        const auto x = readInChunks(openDecoder(tmp.write("lecsenges.mp2", b)).get());
        const auto tiny = std::count_if(x.begin(), x.end(), [](float v) { return std::fpclassify(v) == FP_SUBNORMAL; });
        const bool sounds = std::any_of(x.begin(), x.end(), [](float v) { return std::fabs(v) > 0.02f; });
        CHECK(x.size() == 12 * 1152 * 2 && sounds && tiny == 0, "MP3 kiemelés: a lecsengésben nincs denormális minta (%d)", static_cast<int>(tiny));
    }

    // --- 11. MP3: keretfejlécnek látszó szemét átugrása nem olvassa újra meg újra a fájlt
    {
        TestBytes frame{ 0xFF, 0xFB, 0x90, 0xC0 };             // 44,1 kHz, mono, 128 kbit/s: 417 bájtos, néma keret
        frame.resize(417, 0);
        TestBytes b;
        for (int i = 0; i < 4; ++i) b.insert(b.end(), frame.begin(), frame.end());
        for (int i = 0; i < 250000; ++i) b.insert(b.end(), frame.begin(), frame.begin() + 4);
        for (int i = 0; i < 4; ++i) b.insert(b.end(), frame.begin(), frame.end());
        auto src = std::make_shared<TestSource>(b);
        auto d = openDecoder("x.mp3", nullptr, false, src);
        const double ratio = static_cast<double>(src->bytesRead) / static_cast<double>(b.size());
        CHECK(d && ratio < 1.5, "MP3: hamis fejlécek közt a keresés egyszer olvassa a fájlt (%.2f-szoros)", ratio);
    }
}
// ---- 5.8.0, 7. lépés: 32 bites egész és 64 bites lebegőpontos minták kerekítés nélkül (AudioDecoder::readWide)

using Openers = std::function<std::unique_ptr<AudioDecoder>()>;

/** Bitre ugyanaz az érték (két NaN is). */
template <class T>
static bool sameValue(T a, T b) { return a == b || (a != a && b != b); }

/** A várt pontos minták: szélső értékek, a float rácsa közti egészek, utána álvéletlen. */
static std::vector<int32_t> wideSignal(size_t samples) {
    std::vector<int32_t> v = { INT32_MIN, INT32_MAX, 1, -1, (1 << 24) + 1, -(1 << 24) - 1, 0, INT32_MIN + 1, INT32_MAX - 1, 0x40000001, -0x40000001, 129 };
    uint32_t s = 1;
    while (v.size() < samples) { s = s * 1664525u + 1013904223u; v.push_back(static_cast<int32_t>(s)); }
    v.resize(samples);
    return v;
}
static std::vector<double> toExact(const std::vector<int32_t>& v) {
    std::vector<double> x(v.size());
    for (size_t i = 0; i < v.size(); ++i) x[i] = v[i] / 2147483648.0;
    return x;
}

static std::vector<double> readWideInChunks(AudioDecoder* d, size_t chunk = 1000) {
    std::vector<double> out;
    if (!d) return out;
    std::vector<double> buf(chunk * d->channels());
    for (size_t n; out.size() < 4000000 && (n = d->readWide(buf.data(), chunk)) > 0;) out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n * d->channels()));
    return out;
}

/** A széles olvasás a várt értékeket adja, a read() ennek a float-ra kerekítettje, és a kettő közös helyről halad. Üres: rendben. */
static std::string checkWide(const Openers& open, const std::vector<double>& want, const std::vector<size_t>& places) {
    const auto differs = [](const auto& got, const std::vector<double>& ref, size_t from) -> std::string {
        using T = typename std::decay_t<decltype(got)>::value_type;
        if (got.size() + from != ref.size()) return "hossz " + std::to_string(got.size()) + " / " + std::to_string(ref.size() - from);
        for (size_t i = 0; i < got.size(); ++i) if (!sameValue(got[i], static_cast<T>(ref[from + i]))) return std::to_string(from + i) + ". minta";
        return {};
    };
    auto d = open();
    if (!d) return "nem nyílik meg";
    if (!d->wide()) return "nem széles";
    const size_t ch = d->channels();
    if (const auto e = differs(readWideInChunks(d.get()), want, 0); !e.empty()) return "readWide: " + e;
    if (const auto e = differs(readWideInChunks(open().get(), 37), want, 0); !e.empty()) return "readWide 37-es adagokban: " + e;
    if (const auto e = differs(readInChunks(open().get()), want, 0); !e.empty()) return "read: " + e;
    for (const size_t at : places) {
        if (!d->seek(at)) return "tekerés: " + std::to_string(at);
        if (const auto e = differs(readWideInChunks(d.get(), 777), want, at * ch); !e.empty()) return "tekerés " + std::to_string(at) + ": " + e;
    }
    // Felváltva
    auto m = open();
    std::vector<double> w(300 * ch);
    std::vector<float> f(300 * ch);
    size_t at = 0;
    for (int k = 0;; ++k) {
        const size_t n = k % 2 ? m->read(f.data(), 217) : m->readWide(w.data(), 300);
        if (n == 0) break;
        for (size_t i = 0; i < n * ch; ++i, ++at)
            if (at >= want.size() || !(k % 2 ? sameValue(f[i], static_cast<float>(want[at])) : sameValue(w[i], want[at]))) return "felváltva: " + std::to_string(at) + ". minta";
    }
    return at == want.size() ? std::string() : "felváltva: hossz " + std::to_string(at);
}

static void appendInt(TestBytes& b, uint64_t v, int bytes, bool big) {
    for (int i = 0; i < bytes; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * (big ? bytes - 1 - i : i))));
}

/** WAV; tag: 1 egész, 3 lebegőpontos; put: az i. minta bájtjai. */
static TestBytes wavBytes(uint32_t rate, uint32_t ch, uint32_t bits, uint32_t bytes, uint32_t tag, size_t samples, const std::function<uint64_t(size_t)>& put) {
    TestBytes b;
    const auto id = [&](const char* s) { b.insert(b.end(), s, s + 4); };
    const auto n = [&](uint64_t v, int k) { appendInt(b, v, k, false); };
    id("RIFF"); n(36 + samples * bytes, 4); id("WAVE"); id("fmt "); n(16, 4); n(tag, 2); n(ch, 2); n(rate, 4); n(rate * ch * bytes, 4); n(ch * bytes, 2); n(bits, 2);
    id("data"); n(samples * bytes, 4);
    for (size_t i = 0; i < samples; ++i) n(put(i), static_cast<int>(bytes));
    return b;
}
static TestBytes wav32(uint32_t rate, uint32_t ch, const std::vector<int32_t>& v) {
    return wavBytes(rate, ch, 32, 4, 1, v.size(), [&](size_t i) { return static_cast<uint32_t>(v[i]); });
}

static void testWide580Wav() {
    std::printf("[5.8-P1] Pontos minták: WAV, AIFF, CUE\n");
    const TestDir tmp("aq_wide_1");
    const auto v = wideSignal(6000);
    const auto want = toExact(v);
    const auto bitsOf = [](double x) { uint64_t u; std::memcpy(&u, &x, 8); return u; };
    for (const uint32_t ch : { 2u, 1u, 6u }) {
        const std::string f = tmp.write("i32.wav", wav32(44100, ch, v));
        const std::string why = checkWide([&] { return openDecoder(f); }, want, { 1, 6000 / ch - 1, 6000 / ch, 517, 0 });
        CHECK(why.empty(), "WAV, 32 bites egész, %u csatorna: minden minta pontos %s", ch, why.c_str());
    }
    {
        const TestBytes b = wav32(96000, 2, v);
        const std::string why = checkWide([&] { return openDecoder("x.wav", nullptr, false, std::make_shared<TestSource>(b)); }, want, { 517 });
        CHECK(why.empty(), "WAV memóriából is %s", why.c_str());
    }
    {
        std::vector<double> x = { 0.1, -0.1, 1.0, -1.0, 1.0 + std::ldexp(1.0, -40), 1.0 - std::ldexp(1.0, -50), 1e300, -1e300, 1e-310, -0.0, HUGE_VAL, -HUGE_VAL, NAN, std::ldexp(1.0, -33) };
        for (size_t i = x.size(); i < 3000; ++i) x.push_back(std::sin(static_cast<double>(i) * 0.37) * 0.9);
        const std::string f = tmp.write("f64.wav", wavBytes(48000, 2, 64, 8, 3, x.size(), [&](size_t i) { return bitsOf(x[i]); }));
        const std::string why = checkWide([&] { return openDecoder(f); }, x, { 700, 0 });
        CHECK(why.empty(), "WAV, 64 bites lebegőpontos: a NaN, a végtelen és a parányi érték is változatlan %s", why.c_str());
        const std::string g = tmp.write("i64.wav", wavBytes(48000, 2, 64, 8, 1, 1000, [&](size_t i) { return static_cast<uint64_t>(static_cast<int64_t>(v[i]) * 4294967296LL); }));
        const std::string why2 = checkWide([&] { return openDecoder(g); }, std::vector<double>(want.begin(), want.begin() + 1000), { 100 });
        CHECK(why2.empty(), "WAV, 64 bites egész: 53 bitig pontos %s", why2.c_str());
        const auto aiff = [&](const char* type, uint32_t bits, const std::function<void(TestBytes&)>& body, size_t samples) {
            TestBytes comm, ssnd(8, 0), b{ 'F', 'O', 'R', 'M' };
            appendInt(comm, 2, 2, true); appendInt(comm, samples / 2, 4, true); appendInt(comm, bits, 2, true);
            comm.insert(comm.end(), { 0x40, 0x0E, 0xAC, 0x44, 0, 0, 0, 0, 0, 0 });
            comm.insert(comm.end(), type, type + 4);
            comm.insert(comm.end(), { 0, 0 });
            body(ssnd);
            appendInt(b, 4 + 8 + comm.size() + 8 + ssnd.size(), 4, true);
            for (const char c : std::string("AIFCCOMM")) b.push_back(static_cast<uint8_t>(c));
            appendInt(b, comm.size(), 4, true); b.insert(b.end(), comm.begin(), comm.end());
            for (const char c : std::string("SSND")) b.push_back(static_cast<uint8_t>(c));
            appendInt(b, ssnd.size(), 4, true); b.insert(b.end(), ssnd.begin(), ssnd.end());
            return b;
        };
        for (const char* type : { "NONE", "in32", "sowt" }) {
            const bool big = std::strcmp(type, "sowt") != 0;
            const std::string a = tmp.write("i32.aifc", aiff(type, 32, [&](TestBytes& s) { for (const int32_t k : v) appendInt(s, static_cast<uint32_t>(k), 4, big); }, v.size()));
            const std::string e = checkWide([&] { return openDecoder(a); }, want, { 517 });
            CHECK(e.empty(), "AIFF-C „%s”, 32 bites egész (%s bájtsorrend) %s", type, big ? "nagy-endián" : "kis-endián", e.c_str());
        }
        const std::string a = tmp.write("f64.aifc", aiff("fl64", 64, [&](TestBytes& s) { for (const double k : x) appendInt(s, bitsOf(k), 8, true); }, x.size()));
        const std::string e = checkWide([&] { return openDecoder(a); }, x, { 517 });
        CHECK(e.empty(), "AIFF-C „fl64” (nagy-endián) %s", e.c_str());
    }
    {
        // 24 bites egész és 32 bites lebegőpontos: a float pontos, nincs széles út
        auto a = openDecoder(tmp.write("i24.wav", wavBytes(44100, 2, 24, 3, 1, 600, [&](size_t i) { return static_cast<uint64_t>(v[i] >> 8); })));
        auto b = openDecoder(tmp.write("f32.wav", wavBytes(44100, 2, 32, 4, 3, 600, [](size_t) { return uint64_t(0x3E99999Au); })));
        double one[2] = {};
        CHECK(a && b && !a->wide() && !b->wide() && a->readWide(one, 1) == 0 && b->readWide(one, 1) == 0 && !openDecoder(kData + "/player_stereo44.flac")->wide() &&
              !openDecoder(kData + "/player_stereo44.mp3")->wide() && !openDecoder(kData + "/ape_float32.ape")->wide(),
              "24 bites, float32-es és veszteséges forrás nem széles");
    }
    {
        // CUE: a számok eleje és vége a széles úton is ugyanott van, a folytatás is (openNext)
        tmp.write("lemez.wav", wav32(44100, 2, v));
        const std::string text = "FILE \"lemez.wav\" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    INDEX 01 00:00:03\n";
        const std::string cue = tmp.write("lemez.cue", TestBytes(text.begin(), text.end()));
        constexpr std::ptrdiff_t cut = 3 * 588 * 2;
        const std::vector<double> w1(want.begin(), want.begin() + cut), w2(want.begin() + cut, want.end());
        const std::string e1 = checkWide([&] { return openDecoder(cue + "#1"); }, w1, { 0, 1000, 3 * 588 });
        const std::string e2 = checkWide([&] { return openDecoder(cue + "#2"); }, w2, { 0, 1, 1000 });
        auto first = openDecoder(cue + "#1");
        const auto x1 = readWideInChunks(first.get(), 500);
        auto second = first ? first->openNext(cue + "#2") : nullptr;
        CHECK(e1.empty() && e2.empty() && second && second->wide() && x1 == w1 && readWideInChunks(second.get(), 333) == w2,
              "CUE: a darabok határa mintára pontos %s%s", e1.c_str(), e2.c_str());
    }
}

/** Az átnézés pontjai (2026-12-30): 25–31 bites WAV, szabálytalan keretméret, és mikor mondhatja a lánc, hogy nem nyúlt a jelhez. */
static void testWide580Review() {
    std::printf("[5.8-P6] 25–31 bites WAV, szabálytalan keretméret; a lánc „érintetlen” jelzése\n");
    const TestDir tmp("aq_wide_6");
    const auto v = wideSignal(6000);
    for (const uint32_t bits : { 25u, 28u, 31u }) {
        // 4 bájtos tároló; a szabvány szerint felül igazítva, de az alsó bitek szemetét is változatlanul adjuk
        const std::string f = tmp.write("szeles28.wav", wavBytes(44100, 2, bits, 4, 1, v.size(), [&](size_t i) { return static_cast<uint32_t>(v[i]); }));
        const std::string why = checkWide([&] { return openDecoder(f); }, toExact(v), { 1, 2999, 517 });
        CHECK(why.empty(), "WAV, %u bit 4 bájton: a read() bitre a readWide() kerekítettje %s", bits, why.c_str());
    }
    {
        // blockAlign: 32. bájttól 2 bájt. A dr_wav ennyi bájtot ír keretenként, ha a bitmélység nem osztható 8-cal
        const auto broken = [&](uint32_t bits, uint32_t bytes, uint32_t tag, uint16_t align) {
            TestBytes b = wavBytes(44100, 2, bits, bytes, tag, 60000, [&](size_t i) { return static_cast<uint32_t>(v[i % v.size()]); });
            b[32] = static_cast<uint8_t>(align);
            b[33] = static_cast<uint8_t>(align >> 8);
            return tmp.write("rossz.wav", b);
        };
        struct Case { uint32_t bits, bytes, tag; uint16_t align; };
        for (const Case c : { Case{ 28, 4, 1, 9 }, Case{ 28, 4, 1, 1000 }, Case{ 60, 8, 3, 17 }, Case{ 60, 8, 1, 17 }, Case{ 28, 4, 1, 7 }, Case{ 28, 4, 1, 0 } }) {
            auto d = openDecoder(broken(c.bits, c.bytes, c.tag, c.align));
            bool ok = true;
            if (d) {
                std::vector<double> x(2048 * d->channels());
                std::vector<float> y(2048 * d->channels());
                ok = d->readWide(x.data(), 2048) == 0;   // hibásan itt írt túl a pufferen (ASan)
                ok = ok && !d->wide();
                d->read(y.data(), 2048);
            }
            CHECK(ok, "WAV, %u bit, blockAlign = %u: %s", c.bits, c.align, d ? "nincs széles út, és nem ír a pufferen túl" : "nem nyílik meg");
        }
    }
    {
        constexpr size_t n = 1024;
        std::vector<float> in(n * 2), s;
        for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(v[i + 100] / 2147483648.0);
        auto dsp = std::make_unique<ChainPlayerDsp>(transparentParams());
        const auto block = [&] { s = in; dsp->process(s.data(), n); return std::memcmp(s.data(), in.data(), in.size() * 4) == 0; };
        for (const uint32_t rate : { 44100u, 768000u }) {
            dsp->setVolume(1.0, 0);
            dsp->prepare(rate, n, 0);
            block();
            block();
            const bool plain = block() && dsp->untouched();
            // A szünet halkítása fut, és a törlése a process() után, a lekérdezés előtt érkezik
            dsp->startPauseFade(rate);
            const bool faded = !block();
            dsp->clearPauseFade();
            const bool afterFade = !dsp->untouched();
            const bool again = block() && dsp->untouched();
            dsp->setVolume(0.5, 0);                          // 384 kHz fölött is hat (hangerő-védelem), ott sem maradhat „érintetlen”
            const bool quiet = !block() && !dsp->untouched() && !block() && !dsp->untouched();
            CHECK(quiet, "%u Hz: lehalkítva nem érintetlen", rate);
            CHECK(plain && faded && afterFade && again, "%u Hz: a szünet halkítása alatti blokk nem érintetlen, akkor sem, ha közben törlik", rate);
        }
        // A blokkon belül érkezik a jel az érintetlen állapotba: visszatérő hangerő, illetve az ürítés utáni felúsztatás
        dsp->prepare(44100, n, 0);
        block();
        dsp->setVolume(0.5, 0);
        block();
        block();
        dsp->setVolume(1.0, 0);
        const bool glide = !block() && !dsp->untouched(), full = block() && dsp->untouched();
        CHECK(glide && full, "a 100 %%-ra visszaúszó hangerő blokkja nem érintetlen, a következő igen");
        dsp->flush();
        const bool rise = !block() && !dsp->untouched(), settled = block() && dsp->untouched();
        CHECK(rise && settled, "az ürítés utáni felúsztatás blokkja nem érintetlen, a következő igen");
    }
}

/** Sérült keret a széles úton: a hely, a hossz és az átmenet a várt minták float értékéhez képest; a két olvasás és a tekerés egyezik. */
static std::string checkWideGap(const std::string& file, const std::vector<double>& want, size_t from, size_t to) {
    auto d = openDecoder(file);
    if (!d || !d->wide()) return "nem nyílik meg, vagy nem széles";
    const std::vector<double> x = readWideInChunks(d.get());
    if (std::string e = softGap(std::vector<float>(x.begin(), x.end()), std::vector<float>(want.begin(), want.end()), from, to, d->sampleRate()); !e.empty()) return e;
    const size_t fade = d->sampleRate() / 200, a = from > fade ? from - fade : 0, b = std::min(want.size() / 2, to + fade);
    for (size_t i = 0; i < x.size(); ++i) if ((i < a * 2 || i >= b * 2) && x[i] != want[i]) return "az ép rész nem pontos: " + std::to_string(i / 2);
    // Az átmeneten belülre nem tekerünk: ott a FLAC, az ALAC és a WavPack a blokk megmaradt részén halkít (a float úton is)
    std::vector<size_t> places = { from + 100, a > 50 ? a - 50 : 0, to - 1 };
    if (b + 10 < want.size() / 2) places.push_back(b + 10);
    return checkWide([&] { return openDecoder(file); }, x, places);
}

static void testWide580Packed() {
    std::printf("[5.8-P2] Pontos minták: FLAC, ALAC, WavPack, Monkey's Audio\n");
    const TestDir tmp("aq_wide_2");
    {
        // FLAC: 5 tömörítetlen keret, egyenként 576 minta
        constexpr uint32_t kBlock = 576, kFrames = 5;
        const auto v = wideSignal(kBlock * kFrames * 2);
        for (const uint32_t bits : { 32u, 28u, 24u }) {
            BitWriter w;
            w.out = { 'f', 'L', 'a', 'C', 0x80, 0, 0, 34 };
            w.put(kBlock, 16); w.put(kBlock, 16); w.put(0, 24); w.put(0, 24); w.put(44100, 20); w.put(1, 3); w.put(bits - 1, 5); w.put(kBlock * kFrames, 36);
            w.out.resize(w.out.size() + 16, 0);
            TestBytes b = w.out;
            std::vector<size_t> at;
            std::vector<double> want;
            for (const int32_t k : v) want.push_back((k >> (32 - bits)) * std::ldexp(1.0, 1 - static_cast<int>(bits)));
            for (uint32_t f = 0; f < kFrames; ++f) {
                BitWriter x;
                x.put(0xFFF8, 16); x.put(2, 4); x.put(9, 4); x.put(1, 4); x.put(bits == 32 ? 7 : bits == 24 ? 6 : 0, 3); x.put(0, 1); x.put(f, 8);   // 0: a fejléc szerint
                x.put(crcMsb(x.out.data(), x.out.size(), 0x07, 8), 8);
                for (uint32_t c = 0; c < 2; ++c) {
                    x.put(1, 7); x.put(0, 1);
                    for (uint32_t i = 0; i < kBlock; ++i) x.put(static_cast<uint32_t>(v[(f * kBlock + i) * 2 + c]) >> (32 - bits), static_cast<int>(bits));
                }
                x.align();
                x.put(crcMsb(x.out.data(), x.out.size(), 0x8005, 16), 16);
                at.push_back(b.size());
                b.insert(b.end(), x.out.begin(), x.out.end());
            }
            const std::string f = tmp.write("pontos.flac", b);
            if (bits == 24) { auto d = openDecoder(f); CHECK(d && !d->wide() && !readInChunks(d.get()).empty(), "24 bites FLAC: nincs széles út"); continue; }
            const std::string why = checkWide([&] { return openDecoder(f); }, want, { 0, 575, 576, 1300, kBlock * kFrames - 1, kBlock * kFrames });
            CHECK(why.empty(), "FLAC, %u bit: minden minta pontos %s", bits, why.c_str());
            for (const uint32_t k : { 2u, 0u, 4u }) {
                TestBytes bad = b;
                bad[at[k] + 300] ^= 0x10;
                const std::string e = checkWideGap(tmp.write("serult.flac", bad), want, k * kBlock, (k + 1) * kBlock);
                CHECK(e.empty(), "FLAC, %u bit, %u. keret sérült: csend a helyén, lágy szélek %s", bits, k + 1, e.c_str());
            }
        }
    }
    {
        // ALAC (CAF, tömörítetlen elemek): 3 csomag; 2 és 3 csatorna (a sorrend is). A csomag hosszát a fájl adja meg: 4096 és más is
        constexpr uint32_t kPackets = 3;
        for (const auto& [kPer, ch] : { std::pair{ 4096u, 2u }, { 4096u, 3u }, { 600u, 2u }, { 5000u, 2u } }) {
            const auto v = wideSignal(size_t(kPer) * kPackets * ch);        // WAV-sorrendben: L, R, C
            TestBytes b, desc, kuki, pakt, data(4, 0);
            std::vector<size_t> at;
            const auto id = [](TestBytes& t, const char* s) { t.insert(t.end(), s, s + 4); };
            const auto chunk = [&](const char* name, const TestBytes& body) { id(b, name); appendInt(b, body.size(), 8, true); b.insert(b.end(), body.begin(), body.end()); };
            id(b, "caff"); be32(b, 0x00010000);
            desc = { 0x40, 0xE5, 0x88, 0x80, 0, 0, 0, 0 };
            id(desc, "alac"); be32(desc, 4); be32(desc, 0); be32(desc, kPer); be32(desc, ch); be32(desc, 0);
            be32(kuki, kPer); kuki.insert(kuki.end(), { 0, 32, 40, 10, 14, static_cast<uint8_t>(ch), 0, 255 }); be32(kuki, 0); be32(kuki, 0); be32(kuki, 44100);
            be32(pakt, 0); be32(pakt, kPackets); be32(pakt, 0); be32(pakt, kPer * kPackets); be32(pakt, 0); be32(pakt, 0);
            for (uint32_t p = 0; p < kPackets; ++p) {
                BitWriter w;
                const auto sample = [&](uint32_t i, uint32_t c) { return static_cast<uint32_t>(v[(size_t(p) * kPer + i) * ch + c]); };
                if (ch == 3) {                                              // középső: egycsatornás elem
                    w.put(0, 3); w.put(0, 4); w.put(0, 12); w.put(1, 4);
                    for (uint32_t i = 0; i < kPer; ++i) w.put(sample(i, 2), 32);
                }
                w.put(1, 3); w.put(0, 4); w.put(0, 12); w.put(1, 4);
                for (uint32_t i = 0; i < kPer; ++i) { w.put(sample(i, 0), 32); w.put(sample(i, 1), 32); }
                w.put(7, 3);
                const uint32_t n = static_cast<uint32_t>(w.out.size());
                for (int s = 21; s >= 0; s -= 7) pakt.push_back(static_cast<uint8_t>(((n >> s) & 0x7Fu) | (s ? 0x80u : 0u)));
                at.push_back(data.size());
                data.insert(data.end(), w.out.begin(), w.out.end());
            }
            chunk("desc", desc); chunk("kuki", kuki); chunk("pakt", pakt);
            const size_t body = b.size() + 12;
            chunk("data", data);
            const auto want = toExact(v);
            const std::string f = tmp.write("pontos.caf", b);
            const std::string why = checkWide([&] { return openDecoder(f); }, want, { 0, kPer - 1, kPer, kPer * 2 + 100, kPer * kPackets - 1, kPer * kPackets });
            CHECK(why.empty(), "ALAC, 32 bit, %u csatorna, %u keretes csomagok: minden minta pontos, tekerés után is %s", ch, kPer, why.c_str());
            if (ch != 2) continue;
            for (const uint32_t k : { 1u, 2u }) {
                TestBytes bad = b;
                bad[body + at[k] + 1] = 0xFF;                               // a fenntartott bitek nem nullák
                const std::string e = checkWideGap(tmp.write("serult.caf", bad), want, k * kPer, (k + 1) * kPer);
                CHECK(e.empty(), "ALAC, 32 bit, %u. csomag sérült: csend a helyén, lágy szélek %s", k + 1, e.c_str());
            }
        }
    }
    {
        // WavPack: 3 blokk, egyenként 512 keret (a hivatalos kódolóval, a wideSignal(3072) jelből)
        const auto want = toExact(wideSignal(3072));
        const std::string f = kData + "/wv_int32.wv";
        const std::string why = checkWide([&] { return openDecoder(f); }, want, { 0, 511, 512, 1000, 1535 });
        CHECK(why.empty(), "WavPack, 32 bit: minden minta pontos %s", why.c_str());
        TestBytes b = readFile(f);
        std::vector<size_t> at;
        for (size_t p = 0; p + 32 <= b.size() && std::memcmp(b.data() + p, "wvpk", 4) == 0;) {
            at.push_back(p);
            p += 8 + (b[p + 4] | (size_t(b[p + 5]) << 8) | (size_t(b[p + 6]) << 16));
        }
        const bool three = at.size() >= 3;
        for (const size_t k : { size_t(1), size_t(0), size_t(2) }) {
            TestBytes bad = b;
            if (three) bad[at[k] + 700] ^= 0x08;
            const std::string e = three ? checkWideGap(tmp.write("serult.wv", bad), want, k * 512, (k + 1) * 512) : "nem a várt szerkezet";
            CHECK(e.empty(), "WavPack, 32 bit, %zu. blokk sérült: csend a helyén, lágy szélek %s", k + 1, e.c_str());
        }
    }
    {
        // Monkey's Audio: az egyetlen 400 mintás keret, illetve ugyanez háromszor egymás után
        std::vector<double> one, want;
        for (uint32_t i = 0; i < 400; ++i)
            for (uint32_t c = 0; c < 2; ++c) one.push_back(((static_cast<int32_t>((i * (c + 3) * 977u) % 65536u) - 32768) * 60000 + static_cast<int32_t>(i)) / 2147483648.0);
        const std::string f = kData + "/ape_int32.ape";
        const std::string why = checkWide([&] { return openDecoder(f); }, one, { 0, 1, 399, 400 });
        CHECK(why.empty(), "Monkey's Audio, 32 bit: minden minta pontos %s", why.c_str());
        const TestBytes a = readFile(f);
        const auto le = [&](size_t p) { return a[p] | (uint32_t(a[p + 1]) << 8) | (uint32_t(a[p + 2]) << 16) | (uint32_t(a[p + 3]) << 24); };
        constexpr size_t kTable = 52 + 24;
        const size_t start = a.size() > kTable + 4 ? le(kTable) : 0, table = le(16), len = le(24);   // a tábla és a hangadat hossza (bájt)
        std::string e = "nem a várt szerkezet";
        if (start == kTable + table + le(20) && table == 4 && start + len <= a.size() && len % 4 == 0) {
            TestBytes b(a.begin(), a.begin() + kTable);
            const auto set = [&](size_t p, uint32_t x) { for (int i = 0; i < 4; ++i) b[p + static_cast<size_t>(i)] = static_cast<uint8_t>(x >> (8 * i)); };
            set(16, 12); set(24, static_cast<uint32_t>(3 * len));
            set(52 + 4, 400); set(52 + 12, 3);
            for (uint32_t k = 0; k < 3; ++k) appendInt(b, start + 8 + k * len, 4, false);
            b.insert(b.end(), a.begin() + kTable + 4, a.begin() + static_cast<std::ptrdiff_t>(start));
            for (int k = 0; k < 3; ++k) { b.insert(b.end(), a.begin() + static_cast<std::ptrdiff_t>(start), a.begin() + static_cast<std::ptrdiff_t>(start + len)); want.insert(want.end(), one.begin(), one.end()); }
            const std::string whole = tmp.write("harom.ape", b);
            e = checkWide([&] { return openDecoder(whole); }, want, { 0, 399, 400, 777, 1199, 1200 });
            if (e.empty()) {
                b[start + 8 + len + 200] ^= 0x10;
                e = checkWideGap(tmp.write("serult.ape", b), want, 400, 800);
            }
        }
        CHECK(e.empty(), "Monkey's Audio, 32 bit, három keret: a középső sérült, csend a helyén, lágy szélek %s", e.c_str());
    }
}

/** Kimenet, amely a pontos mintákat is elkéri (mint a 32 bites ALSA-kimenet); takes = false: a mintái float-ok. */
class WideOutput : public FakeOutput {
public:
    explicit WideOutput(bool takes = true) : takes_(takes) {}
    bool openWide(uint32_t sr, bool first, RenderWideFn r, std::string* e) override {
        { std::lock_guard<std::mutex> l(m); wide = std::move(r); wideFirst = first; }
        return FakeOutput::open(sr, [](float*, size_t) {}, e);
    }
    bool takesExact() const override { return takes_; }
    /** -1: nem fut; különben a renderWide válasza. */
    int pullWide(float* s, double* x, size_t n) {
        std::lock_guard<std::mutex> l(m);
        if (!opened || !active || !wide) return -1;
        return wide(s, x, n) ? 1 : 0;
    }
    RenderWideFn wide;
    bool wideFirst = false;

private:
    const bool takes_;
};

/** A minta elárulja a helyét: bal = i * 40503 + 77 (moduló 2^32), jobb = a bal ellentettje eggyel eltolva. */
static int32_t placed(uint32_t i, uint32_t c) { const uint32_t l = i * 40503u + 77u; return static_cast<int32_t>(c ? ~l : l); }

static void testWide580Player() {
    std::printf("[5.8-P3] Pontos minták a lejátszóban: gyűrű, szünet, tekerés, ReplayGain, versenyhelyzet\n");
    const TestDir tmp("aq_wide_3");
    constexpr uint32_t kFrames = 44100 * 4;
    std::vector<int32_t> v;
    for (uint32_t i = 0; i < kFrames; ++i) for (uint32_t c = 0; c < 2; ++c) v.push_back(placed(i, c));
    const std::string wav = tmp.write("hely.wav", wav32(44100, 2, v));
    std::vector<float> s(512 * 2);
    std::vector<double> x(512 * 2);

    {
        // Nem véges és a float tartományán kívüli minta 64 bites fájlban: mindkét úton nulla, a többi bitre a fájlé
        std::vector<double> src(4096 * 2);
        for (size_t i = 0; i < src.size(); ++i) src[i] = 0.7 * std::sin(0.01 * static_cast<double>(i));
        std::vector<double> want = src;
        const double odd[] = { std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), 1e300 };
        for (size_t k = 0; k < 4; ++k) { src[101 + 50 * k] = odd[k]; want[101 + 50 * k] = 0.0; }
        const std::string f = tmp.write("nan64.wav", wavBytes(44100, 2, 64, 8, 3, src.size(), [&](size_t i) { uint64_t u; std::memcpy(&u, &src[i], 8); return u; }));
        for (const bool takes : { true, false }) {
            auto* out = new WideOutput(takes);
            FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
            const bool opened = p.open(f);
            waitBuffered(p, 512);
            const int exact = out->pullWide(s.data(), x.data(), 512);
            bool same = opened && exact == (takes ? 1 : 0);
            for (size_t i = 0; same && i < 1024; ++i) same = s[i] == static_cast<float>(want[i]) && (!takes || x[i] == want[i]);
            CHECK(same, "64 bites fájl NaN, végtelen és óriási mintával: nulla szól helyettük, a többi ugyanaz (%s)", takes ? "pontos út" : "float út");
        }
    }
    {
        // Külön szálon fogyaszt, közben a vezérlés szünetel, folytat, teker. Minden pontos minta az, aminek a float is a kerekítettje.
        // Az eleji csend 512-es blokkokban nem jön ki egészre: a csend és a hang határa is egy blokkon belül van.
        auto* out = new WideOutput;
        out->settle = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        const bool opened = p.open(wav);
        std::atomic<bool> quit{ false };
        std::atomic<size_t> exactFrames{ 0 }, bad{ 0 }, faded{ 0 }, jumps{ 0 }, partial{ 0 };
        const uint64_t allocs0 = g_rtAllocCount.load();
        std::thread rt([&] {
            std::vector<float> fs(512 * 2);
            std::vector<double> fx(512 * 2);
            uint32_t next = 0;
            while (!quit) {
                g_rtTrackAlloc = true;
                const int have = out->pullWide(fs.data(), fx.data(), 512);
                g_rtTrackAlloc = false;
                if (have < 0) { std::this_thread::yield(); continue; }
                if (have == 0) { faded += std::any_of(fs.begin(), fs.end(), [](float k) { return k != 0.0f; }); }
                partial += have == 1 && fx[0] != fx[0];
                for (size_t i = 0; have == 1 && i < 512; ++i) {
                    if (fx[2 * i] != fx[2 * i]) { bad += fs[2 * i] != 0.0f || fs[2 * i + 1] != 0.0f || fx[2 * i + 1] == fx[2 * i + 1]; continue; }
                    // 40503 inverze moduló 2^32: a helye a mintából
                    static constexpr uint32_t kInv = [] { uint32_t k = 1; for (int j = 0; j < 5; ++j) k *= 2u - 40503u * k; return k; }();
                    const int32_t l = static_cast<int32_t>(fx[2 * i] * 2147483648.0);
                    const uint32_t at = (static_cast<uint32_t>(l) - 77u) * kInv;
                    if (at >= kFrames || fx[2 * i] != placed(at, 0) / 2147483648.0 || fx[2 * i + 1] != placed(at, 1) / 2147483648.0 ||
                        fs[2 * i] != static_cast<float>(fx[2 * i]) || fs[2 * i + 1] != static_cast<float>(fx[2 * i + 1])) ++bad;
                    if (at != next) ++jumps;
                    next = at + 1;
                    ++exactFrames;
                }
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        });
        std::string e;
        for (int k = 0; k < 12; ++k) {
            const size_t before = exactFrames;
            for (int i = 0; i < 2000 && exactFrames < before + 3000; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (exactFrames < before + 3000) e = "nem jön pontos minta (" + std::to_string(k) + ". kör)";
            if (k % 3 == 0) { p.pause(); p.play(); }
            else if (k % 3 == 1) p.seek(0.1 * k);
            else p.open(wav);
        }
        quit = true;
        rt.join();
        p.stop();
        CHECK(opened && e.empty() && bad == 0 && faded >= 4 && partial >= 1 && g_rtAllocCount.load() == allocs0,
              "%zu pontos keret, mind a helyén; úsztatott blokk %zu, csenddel kezdődő %zu, ugrás %zu, hibás %zu, foglalás a hangszálon %llu %s", exactFrames.load(),
              faded.load(), partial.load(), jumps.load(), bad.load(), static_cast<unsigned long long>(g_rtAllocCount.load() - allocs0), e.c_str());
    }
    // Egy blokk a szám elejéről: van-e pontos minta, és a float-ok
    const auto firstBlocks = [&](WideOutput* out, const std::string& file, const std::function<void(FilePlayer&)>& set, std::vector<float>& got) {
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        if (set) set(p);
        got.clear();
        if (!p.open(file)) return -2;
        int exact = 0;
        for (int k = 0; k < 2; ++k) {   // az ape / wv tesztfájlok rövidek
            waitBuffered(p, 512);
            exact = std::max(exact, out->pullWide(s.data(), x.data(), 512));
            got.insert(got.end(), s.begin(), s.end());
        }
        return exact;
    };
    {
        std::vector<float> a, b;
        const int yes = firstBlocks(new WideOutput, wav, nullptr, a), no = firstBlocks(new WideOutput(false), wav, nullptr, b);
        CHECK(yes == 1 && no == 0 && a == b, "float kimenetnek a lejátszó nem ad és nem is tárol pontos mintát; a float-ok ugyanazok");
        CHECK(firstBlocks(new WideOutput, tmp.write("hat.wav", wav32(44100, 6, wideSignal(6 * 8000))), nullptr, a) == 0, "5.1: a lekeverésnek nincs pontos mintája");
        // Rögzített memória: a széles gyűrű is beleszámít (44100 keret: 8 bájt float és 16 bájt double)
        for (const bool takes : { true, false }) {
            FilePlayer p{ std::unique_ptr<PlayerOutput>(new WideOutput(takes)) };
            p.open(wav);
            const uint64_t want = p.memoryLockInfo().want;
            CHECK(want == 44100u * (takes ? 24u : 8u), "%s: a hangpuffer %llu bájt", takes ? "pontos kimenet" : "float kimenet", static_cast<unsigned long long>(want));
        }
        FilePlayer p{ std::unique_ptr<PlayerOutput>(new WideOutput) };
        p.open(kData + "/player_stereo44.flac");
        CHECK(p.memoryLockInfo().want == 44100u * 8u, "nem széles forrásnál a széles gyűrű nem foglalódik le");
    }
    {
        // ReplayGain: APEv2-címke a 32 bites WavPack-fájl végén
        TestBytes b = readFile(kData + "/wv_int32.wv");
        const std::string key = "REPLAYGAIN_TRACK_GAIN", val = "-6.00 dB";
        TestBytes item;
        appendInt(item, val.size(), 4, false); appendInt(item, 0, 4, false);
        item.insert(item.end(), key.begin(), key.end()); item.push_back(0); item.insert(item.end(), val.begin(), val.end());
        b.insert(b.end(), item.begin(), item.end());
        for (const char c : std::string("APETAGEX")) b.push_back(static_cast<uint8_t>(c));
        appendInt(b, 2000, 4, false); appendInt(b, item.size() + 32, 4, false); appendInt(b, 1, 4, false); appendInt(b, 0, 4, false); appendInt(b, 0, 8, false);
        const std::string f = tmp.write("rg.wv", b);
        const auto src = wideSignal(3072);
        const float g = std::pow(10.0f, -6.0f / 20.0f);
        std::vector<float> off, on, plain;
        const int e0 = firstBlocks(new WideOutput, f, nullptr, off);
        const int e1 = firstBlocks(new WideOutput, f, [](FilePlayer& p) { p.setReplayGain(1, 0.0f, true); }, on);
        firstBlocks(new WideOutput(false), f, [](FilePlayer& p) { p.setReplayGain(1, 0.0f, true); }, plain);
        bool ok = on.size() == 2048 && off.size() == 2048;
        for (size_t i = 0; ok && i < on.size(); ++i) ok = on[i] == static_cast<float>(src[i] / 2147483648.0) * g && off[i] == static_cast<float>(src[i] / 2147483648.0);
        CHECK(e0 == 1 && e1 == 0 && ok && on == plain, "ReplayGain: kikapcsolva pontos, bekapcsolva a mai float-szorzat, pontos minta nélkül");
    }
}

/** WAV a megadott mintabájtokkal; tag: 1 egész, 3 lebegőpontos. */
static void writeWavRaw(const std::string& path, uint16_t tag, uint16_t bits, uint32_t rate, uint16_t ch, const void* data, size_t bytes) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint16_t frame = static_cast<uint16_t>(ch * bits / 8);
    f.write("RIFF", 4); u32(static_cast<uint32_t>(36 + bytes)); f.write("WAVEfmt ", 8); u32(16); u16(tag); u16(ch); u32(rate);
    u32(rate * frame); u16(frame); u16(bits); f.write("data", 4); u32(static_cast<uint32_t>(bytes));
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(bytes));
}

static void testWideSource() {
    std::printf("\n[31] Széles forrás: a 32 bites egész és a 64 bites lebegőpontos minta a dekódolásnál kerekedik (nem bitpontos)\n");
    const uint32_t sr = 48000;
    const size_t n = sr;   // 1 s sztereó
    std::mt19937_64 rng(32);
    std::vector<int32_t> i32(n * 2);
    std::vector<double> f64(n * 2);
    std::vector<float> f32(n * 2);
    std::vector<uint8_t> i24(n * 2 * 3);
    std::vector<int16_t> i16(n * 2);
    for (size_t i = 0; i < n * 2; ++i) {
        i32[i] = static_cast<int32_t>(static_cast<uint32_t>(rng()));
        f64[i] = static_cast<double>(static_cast<int64_t>(rng())) / 9223372036854775808.0 * 0.9;
        f32[i] = static_cast<float>(f64[i]);
        for (int k = 0; k < 3; ++k) i24[i * 3 + static_cast<size_t>(k)] = static_cast<uint8_t>(static_cast<uint32_t>(i32[i]) >> (8 + 8 * k));
        i16[i] = static_cast<int16_t>(i32[i] >> 16);
    }
    std::vector<int32_t> low(i32);   // 32 bites fájl, de csak 24 értékes bittel
    for (int32_t& v : low) v &= ~0xFF;

    const std::string p32 = tmpPath("szeles_i32.wav"), p64 = tmpPath("szeles_f64.wav"), pf = tmpPath("szeles_f32.wav"), p24 = tmpPath("szeles_i24.wav"),
                      p16 = tmpPath("szeles_i16.wav"), pLow = tmpPath("szeles_i32_24.wav"), pFlac = tmpPath("szeles_i32.flac"),
                      pCue = tmpPath("szeles.cue"), pAlac = tmpPath("szeles_alac.m4a");
    writeWavRaw(p32, 1, 32, sr, 2, i32.data(), i32.size() * 4);
    writeWavRaw(pLow, 1, 32, sr, 2, low.data(), low.size() * 4);
    writeWavRaw(p64, 3, 64, sr, 2, f64.data(), f64.size() * 8);
    writeWavRaw(pf, 3, 32, sr, 2, f32.data(), f32.size() * 4);
    writeWavRaw(p24, 1, 24, sr, 2, i24.data(), i24.size());
    writeWavRaw(p16, 1, 16, sr, 2, i16.data(), i16.size() * 2);
    std::ofstream(pFlac, std::ios::binary) << aq_test::flac32(sr, i32);
    std::ofstream(pCue, std::ios::binary) << "FILE \"szeles_i32.wav\" WAVE\nTRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 00:00:45\n";

    struct Case { const char* name; std::string file; std::function<double(size_t)> src; bool wide, exact; };
    const auto fromInt = [](const std::vector<int32_t>& v) { return [&v](size_t i) { return v[i] / 2147483648.0; }; };
    const Case cases[] = {
        { "32 bites egész WAV", p32, fromInt(i32), true, false },
        { "32 bites egész FLAC", pFlac, fromInt(i32), true, false },
        { "32 bites egész WAV, CUE-ból", pCue + "#1", fromInt(i32), true, false },
        { "64 bites lebegőpontos WAV", p64, [&](size_t i) { return f64[i]; }, true, false },
        { "32 bites egész WAV, 24 értékes bittel (óvatos jelzés)", pLow, fromInt(low), true, true },
        { "32 bites lebegőpontos WAV", pf, [&](size_t i) { return static_cast<double>(f32[i]); }, false, true },
        { "24 bites egész WAV", p24, [&](size_t i) { return (i32[i] >> 8) / 8388608.0; }, false, true },
        { "16 bites egész WAV", p16, [&](size_t i) { return i16[i] / 32768.0; }, false, true },
    };
    for (const Case& c : cases) {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        std::string err;
        const bool before = p.samplesIntact();
        const bool open = p.open(c.file, &err);
        const std::vector<float> got = open ? pullFrames(p, *out, n / 2) : std::vector<float>{};
        size_t diff = 0;
        double worst = 0.0;
        for (size_t i = 0; i < got.size(); ++i)
            if (const double e = std::abs(static_cast<double>(got[i]) - c.src(i)); e != 0.0) { ++diff; worst = std::max(worst, e); }
        const bool full = got.size() == n;
        const std::string most = diff ? ", legfeljebb " + std::to_string(std::lround(20.0 * std::log10(worst))) + " dBFS" : std::string();
        CHECK(full && (diff == 0) == c.exact, "%s: %zu / %zu kiadott minta tér el a forrástól%s %s", c.name, diff, got.size(), most.c_str(), err.c_str());
        CHECK(before && p.samplesIntact() != c.wide, "%s: a jelzés szerint %s", c.name, p.samplesIntact() ? "érintetlen" : "kerekedhetett");
        p.pause();
        const bool paused = p.samplesIntact();
        p.releaseOutput();
        const bool released = p.samplesIntact();
        p.stop();
        CHECK(paused != c.wide && released && p.samplesIntact(), "%s: szünetben marad, elengedett kimenetnél és leállítás után nincs kifogás", c.name);
    }

    // Szünetmentes váltás: a jelzés a hallott számé, nem a már betöltötté
    {
        auto* out = new FakeOutput;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        PlayQueue q(p, [](const std::string& id, std::string& path) { path = id; return true; });
        std::vector<QueueItem> items(3);
        items[0].id = p24; items[1].id = p32; items[2].id = pf;
        q.play(items, 0);
        const auto at = [&](const std::string& file) {
            for (int i = 0; i < 4000 && p.info().path != file; ++i) { float blk[512]; waitBuffered(p, 256); out->pull(blk, 256); }
            return p.info().path == file;
        };
        const bool a = at(p24) && p.samplesIntact();
        const bool b = at(p32) && !p.samplesIntact();
        const bool c = at(pf) && p.samplesIntact();
        CHECK(a && b && c, "sorban 24 bites, 32 bites, lebegőpontos szám: a jelzés a hallott számot követi (%d %d %d)", a, b, c);
        p.stop();
    }

    // ALAC és WavPack: a jelzés a fájl bitmélységét követi (32 bites ALAC a tesztfájl fejlécének átírásával)
    {
        auto alac16 = openDecoder(kData + "/player_stereo44.m4a"), wv = openDecoder(kData + "/player_stereo44.wv"), mp3 = openDecoder(kData + "/player_stereo44.mp3");
        CHECK(alac16 && !alac16->wide() && wv && !wv->wide() && mp3 && !mp3->wide(), "16 bites ALAC, %u bites WavPack és MP3: nem széles", wv ? wv->bitsPerSample() : 0u);
        auto wv32 = openDecoder(kData + "/player_int32.wv");   // 512 sztereó keret: az i. minta i * 2654435761 (32 biten)
        const std::vector<float> x = wv32 ? decodeAll(*wv32) : std::vector<float>{};
        size_t diff = 0;
        double worst = 0.0;
        for (size_t i = 0; i < x.size(); ++i) {
            const double e = std::abs(x[i] - static_cast<int32_t>(static_cast<uint32_t>(i) * 2654435761u) / 2147483648.0);
            diff += e != 0.0;
            worst = std::max(worst, e);
        }
        CHECK(wv32 && wv32->bitsPerSample() == 32 && wv32->wide() && x.size() == 1024 && diff > 0 && worst < 1e-7,
              "32 bites WavPack: széles, %zu / %zu minta kerekedett", diff, x.size());
        auto raw = readFile(kData + "/player_stereo44.m4a");
        const uint8_t mark[] = { 0, 0, 0x10, 0, 0, 16 };   // frameLength = 4096, compatibleVersion = 0, bitDepth = 16
        const auto pos = std::search(raw.begin(), raw.end(), std::begin(mark), std::end(mark));
        if (pos != raw.end()) *(pos + 5) = 32;
        std::ofstream(pAlac, std::ios::binary).write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
        auto alac32 = openDecoder(pAlac, nullptr, /*probe=*/true);
        CHECK(alac32 && alac32->bitsPerSample() == 32 && alac32->wide(), "32 bites ALAC: széles");
        CHECK(AudioDecoder::exceedsFloat32(32, false) && AudioDecoder::exceedsFloat32(64, true) && !AudioDecoder::exceedsFloat32(32, true) &&
                  !AudioDecoder::exceedsFloat32(24, false) && !AudioDecoder::exceedsFloat32(0, false), "a feltétel: 24 bitnél több egész, 32 bitnél több lebegőpontos");
    }

    // ReplayGain, lekeverés és a közvetlen kimenet formátuma
    {
        const std::string pRg = tmpPath("szeles_rg.mp3"), p51 = tmpPath("szeles_51.wav");
        std::vector<uint8_t> tagged = id3Tag23({ id3Frame23("TXXX", txxx("REPLAYGAIN_TRACK_GAIN", "-6.02 dB")) });
        const std::vector<uint8_t> mp3 = readFile(kData + "/player_stereo44.mp3");
        tagged.insert(tagged.end(), mp3.begin(), mp3.end());
        std::ofstream(pRg, std::ios::binary).write(reinterpret_cast<const char*>(tagged.data()), static_cast<std::streamsize>(tagged.size()));
        writeWavRaw(p51, 1, 16, sr, 6, i16.data(), i16.size() * 2 / 12 * 12);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(new FakeOutput) };
        const auto direct = [&](int bits, bool measured, bool vol = false) {
            const FilePlayer::DirectOutput d{ bits, measured, vol };
            return p.samplesIntact(&d);
        };
        p.setReplayGain(1, 0.0f, true);
        const bool plain = p.open(p16) && p.samplesIntact();
        const bool tag = p.open(pRg) && !p.samplesIntact() && p.currentGainDb() < -6.0f;
        p.setReplayGain(0, 0.0f, true);
        CHECK(plain && tag && p.samplesIntact(), "ReplayGain: -6 dB-nél nem érintetlen, címke nélkül és kikapcsolva igen (%d %d)", plain, tag);
        CHECK(p.open(p51) && !p.samplesIntact(), "5.1 forrás: a sztereóra keverés miatt nem érintetlen");

        struct Row { const char* name; const std::string& file; int bits; bool measured, want; };
        const Row rows[] = { { "16 bit -> 16 bit", p16, 16, false, true },  { "24 bit -> 16 bit", p24, 16, true, false },
                             { "24 bit -> 24 bit", p24, 24, false, true },  { "24 bit -> 32 bit float", p24, 0, false, true },
                             { "24 bit -> ismeretlen", p24, -1, true, false }, { "32 bit float -> 32 bit float", pf, 0, false, true },
                             { "32 bit float -> 32 bit egész, mérve pontos", pf, 32, true, true },
                             { "32 bit float -> 32 bit egész, mérve nem", pf, 32, false, false }, { "32 bit egész -> 32 bit egész", p32, 32, true, false } };
        for (const Row& r : rows) CHECK(p.open(r.file) && direct(r.bits, r.measured) == r.want, "közvetlen kimenet, %s: %s", r.name, r.want ? "érintetlen" : "nem érintetlen");
        CHECK(p.open(p16) && !direct(16, true, true) && p.samplesIntact(), "közvetlen kimenet: a digitális hangerő miatt nem érintetlen");
        std::error_code e;
        p.stop();
        fs::remove(pRg, e); fs::remove(p51, e);
    }
    std::error_code ec;
    for (const std::string& f : { p32, p64, pf, p24, p16, pLow, pFlac, pCue, pAlac }) fs::remove(f, ec);
}

/** A „Bitpontos” jelzés széles forrásnál: csak akkor igaz, ha a közvetlen kimenet tényleg a pontos mintát viszi. */
static void testExactBadge() {
    std::printf("[5.8-P5] A jelzés a pontos úton\n");
    const TestDir tmp("aq_wide_5");
    const auto v = wideSignal(2 * 44100);
    const std::string i32 = tmp.write("i32.wav", wav32(44100, 2, v)), six = tmp.write("hat.wav", wav32(44100, 6, v));
    const auto f64 = [&](const char* name, bool fine) {
        return tmp.write(name, wavBytes(44100, 2, 64, 8, 3, 44100, [&](size_t i) { const double x = fine ? v[i] / 2147483648.0 / 3.0 : (v[i] >> 8) / 8388608.0; uint64_t u; std::memcpy(&u, &x, 8); return u; }));
    };
    const std::string dbl = f64("f64.wav", true);
    using D = FilePlayer::DirectOutput;
    const D int32{ 32, false, false, true }, int32m{ 32, true, false, true }, int32loud{ 32, true, true, true }, asio64{ 0, false, false, true }, flt{ 0, true, false, false },
            int24{ 24, true, false, false };
    struct Row { const char* name; const std::string& file; const D* out; bool want; };
    const Row rows[] = {
        { "32 bites egész -> 32 bites egész, pontos úton", i32, &int32, true }, { "ugyanez lebegőpontos folyamon", i32, &flt, false }, { "ugyanez 24 bites kártyán", i32, &int24, false },
        { "ugyanez digitális hangerővel", i32, &int32loud, false }, { "ugyanez megosztott kimeneten", i32, nullptr, false }, { "ugyanez 64 bites lebegőpontos ASIO-n", i32, &asio64, true },
        { "64 bites lebegőpontos -> 32 bites egész, mérve nem fér el", dbl, &int32, false }, { "ugyanez, mérve elfér", dbl, &int32m, true },
        { "ugyanez 64 bites lebegőpontos ASIO-n", dbl, &asio64, true }, { "32 bites 5.1 (lekeverés)", six, &int32m, false },
    };
    FilePlayer p{ std::unique_ptr<PlayerOutput>(new WideOutput) };
    for (const Row& r : rows) CHECK(p.open(r.file) && p.samplesIntact(r.out) == r.want, "%s: %s", r.name, r.want ? "érintetlen" : "nem érintetlen");
    audioopt::AudioOptions o;
    o.upsampleRule = audioopt::UpsampleRule::Double;
    p.setUpsampleOptions(o);
    CHECK(p.open(i32) && p.isUpsampleActive() && !p.samplesIntact(&int32m), "felmintavételezve a széles forrás nem érintetlen");
    {
        // Élő folyam (32 bites FLAC-rádió): a jelzése széles, de csak float mintája van; a pontos kimeneten is szólnia kell
        struct Live : AudioDecoder {
            uint32_t sampleRate() const override { return 44100; }
            uint32_t channels() const override { return 2; }
            uint64_t totalFrames() const override { return 0; }
            size_t read(float* x, size_t n) override { std::fill(x, x + n * 2, 0.25f); return n; }
            bool seek(uint64_t) override { return false; }
            bool isLive() const override { return true; }
            bool wide() const override { return true; }
        };
        auto* out = new WideOutput;
        FilePlayer live{ std::unique_ptr<PlayerOutput>(out) };
        const bool opened = live.openStream(std::make_unique<Live>(), "adó");
        waitBuffered(live, 512);
        std::vector<float> s(1024);
        std::vector<double> x(1024);
        const int exact = out->pullWide(s.data(), x.data(), 512);
        CHECK(opened && exact == 0 && std::all_of(s.begin(), s.end(), [](float k) { return k == 0.25f; }) && !live.samplesIntact(&int32), "élő 32 bites folyam: a float mintái szólnak, és nem érintetlen");
    }
}


// ---------------------------------------------------------------- DSD-módú WavPack (.wv)

/**
 * Saját 1 bites jel (MSB-first bájtok): másodrendű szigma-delta modulátor egész számokkal, háromszögjellel, ezért minden gépen
 * ugyanaz. A tests/data/dsd64_*.wv fájlok ebből készültek a hivatalos WavPack 5.9.0 kódolóval.
 */
static std::vector<std::vector<uint8_t>> wvDsdBits(size_t bytes, uint32_t channels) {
    std::vector<std::vector<uint8_t>> out(channels, std::vector<uint8_t>(bytes));
    constexpr int64_t kFull = 1 << 20;
    for (uint32_t c = 0; c < channels; ++c) {
        const int64_t period = 2822 + 611 * static_cast<int64_t>(c);
        int64_t i1 = 0, i2 = 0;
        for (size_t n = 0; n < bytes * 8; ++n) {
            const int64_t ph = (static_cast<int64_t>(n) + period / 4) % period;
            const int64_t x = (ph < period / 2 ? 4 * ph - period : 3 * period - 4 * ph) * (kFull * 2 / 5) / period;   // csúcs: 0,4
            const int64_t y = i2 >= 0 ? kFull : -kFull;
            i1 += x - y;
            i2 += i1 - y;
            if (y > 0) out[c][n / 8] = static_cast<uint8_t>(out[c][n / 8] | (0x80u >> (n % 8)));
        }
    }
    return out;
}

/** Egy WavPack-blokk tömörítetlen DSD-adattal (0-s mód). A mode és a flags a hibás esetekhez írható át. */
struct WvDsdBlock {
    uint64_t index = 0, total = 0;
    uint32_t exponent = 3;          // a bájtok mintavétele: 44 100 (vagy 48 000) * 2^exponent
    bool family48 = false;
    uint32_t channels = 2;
    uint8_t mode = 0;
    uint32_t extraFlags = 0x80000000u;   // DSD_FLAG
    bool badCrc = false;

    TestBytes make(const std::vector<std::vector<uint8_t>>& bits, size_t from, size_t n) const {
        TestBytes out;
        const auto le = [](TestBytes& v, uint32_t x, int k) { for (int i = 0; i < k; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); };
        for (uint32_t c = 0; c < channels; c += 2) {
            const bool mono = c + 1 == channels;
            TestBytes data = { static_cast<uint8_t>(exponent), mode }, body;
            uint32_t crc = 0xFFFFFFFFu;
            for (size_t i = from; i < from + n; ++i)
                for (uint32_t k = c; k < c + (mono ? 1u : 2u); ++k) { data.push_back(bits[k][i]); crc = crc * 3 + bits[k][i]; }
            if (badCrc) crc ^= 1;
            if (c == 0 && channels > 2) { body = { 0x0D, 1, static_cast<uint8_t>(channels), static_cast<uint8_t>((1u << channels) - 1) }; }   // csatornaszám és maszk
            const bool odd = data.size() & 1;
            body.push_back(static_cast<uint8_t>(0x0E | 0x80 | (odd ? 0x40 : 0)));
            if (odd) data.push_back(0);
            le(body, static_cast<uint32_t>(data.size() / 2), 3);
            body.insert(body.end(), data.begin(), data.end());
            const uint32_t flags = extraFlags | (mono ? 4u : 0u) | (c == 0 ? 0x800u : 0u) | (c + 2 >= channels ? 0x1000u : 0u) | ((family48 ? 10u : 9u) << 23);
            for (const char ch : { 'w', 'v', 'p', 'k' }) out.push_back(static_cast<uint8_t>(ch));
            le(out, static_cast<uint32_t>(body.size() + 24), 4); le(out, 0x410, 2);
            out.push_back(static_cast<uint8_t>(index >> 32)); out.push_back(static_cast<uint8_t>(total >> 32));
            le(out, static_cast<uint32_t>(total), 4); le(out, static_cast<uint32_t>(index), 4); le(out, static_cast<uint32_t>(n), 4);
            le(out, flags, 4); le(out, crc, 4);
            out.insert(out.end(), body.begin(), body.end());
        }
        return out;
    }
};

/** A DSD-módú .wv ugyanazokat a biteket és ugyanazt a PCM-et adja, mint a DSF; sérült adat helyén DSD-csend, zaj soha. */
static void testWavpackDsd580() {
    std::printf("[5.8-W] DSD-módú WavPack: bitek, PCM, DoP, tekerés, címkék, sérülés\n");
    const fs::path dir = aq_test::tempRoot("aq_player") / "aq_wvdsd_580";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const auto at = [&](const std::string& name) { const auto s = (dir / name).u8string(); return std::string(s.begin(), s.end()); };
    const auto write = [&](const std::string& name, const TestBytes& b) {
        std::ofstream(at(name), std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
        return at(name);
    };
    const auto rawAll = [](const std::string& path, size_t chunk = 1000) {   // váltakozó csatornák, MSB-first
        TestBytes out;
        auto s = dsd::openDsdRawFile(path);
        if (!s) return out;
        TestBytes b(chunk * s->info().channels);
        for (size_t n; out.size() < 40000000 && (n = s->read(b.data(), chunk)) > 0;) out.insert(out.end(), b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n * s->info().channels));
        return out;
    };
    const auto pcmAll = [](AudioDecoder* d, size_t chunk = 1000) {
        std::vector<float> out;
        if (!d) return out;
        std::vector<float> b(chunk * d->channels());
        for (size_t n; out.size() < 40000000 && (n = d->read(b.data(), chunk)) > 0;) out.insert(out.end(), b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n * d->channels()));
        return out;
    };
    const auto interleave = [](const std::vector<std::vector<uint8_t>>& bits) {
        TestBytes out;
        for (size_t i = 0; i < bits[0].size(); ++i) for (const auto& c : bits) out.push_back(c[i]);
        return out;
    };
    const auto file = [](const std::vector<std::vector<uint8_t>>& bits, WvDsdBlock b, size_t per) {
        TestBytes out;
        b.total = bits[0].size();
        for (size_t p = 0; p < bits[0].size(); p += per) { b.index = p; const auto x = b.make(bits, p, std::min(per, bits[0].size() - p)); out.insert(out.end(), x.begin(), x.end()); }
        return out;
    };

    // --- 1. A hivatalos kódolóval tömörített fájlok (gyors és erős mód) és az azonos tartalmú DSF
    constexpr size_t kBytes = 12000;
    const auto bits = wvDsdBits(kBytes, 2);
    writeDsfTestFile(at("ref.dsf"), 2822400, 2, bits, {});
    const auto refPcm = pcmAll(openDecoder(at("ref.dsf")).get());
    for (const char* name : { "dsd64_gyors.wv", "dsd64_eros.wv" }) {
        const std::string path = kData + "/" + name;
        std::string err;
        auto d = openDecoder(path, &err);
        CHECK(d && d->dsdSampleRate() == 2822400 && d->sampleRate() == 88200 && d->channels() == 2 && d->totalFrames() == kBytes / 4,
              "%s megnyílik: DSD %u Hz, PCM %u Hz, %llu keret %s", name, d ? d->dsdSampleRate() : 0, d ? d->sampleRate() : 0,
              d ? static_cast<unsigned long long>(d->totalFrames()) : 0ull, err.c_str());
        CHECK(rawAll(path) == interleave(bits), "%s: minden DSD-bit a forrásé", name);
        CHECK(!refPcm.empty() && pcmAll(d.get()) == refPcm, "%s: a PCM bitre a DSF-é (%zu keret)", name, refPcm.size() / 2);
        auto probe = openDecoder(path, nullptr, true);
        CHECK(probe && probe->totalFrames() == kBytes / 4 && probe->dsdSampleRate() == 2822400, "%s: a zenetár is látja a hosszát", name);
        struct Mem final : ByteSource {
            TestBytes b;
            size_t readAt(uint64_t o, void* dst, size_t n) override { if (o >= b.size()) return 0; n = std::min<size_t>(n, b.size() - static_cast<size_t>(o)); std::memcpy(dst, b.data() + o, n); return n; }
            uint64_t size() const override { return b.size(); }
        };
        auto mem = std::make_shared<Mem>();
        mem->b = readFile(path);
        CHECK(pcmAll(openDecoder("mem.wv", nullptr, false, mem).get()) == refPcm, "%s: memóriából is ugyanaz", name);
    }

    // --- 2. Mintavételek és csatornaszámok, a DSF-fel összevetve; tekerés; az olvasás adagja
    struct Case { uint32_t rate; uint32_t exponent; bool f48; uint32_t ch; };
    for (const Case& c : { Case{ 2822400, 3, false, 1 }, Case{ 5644800, 4, false, 2 }, Case{ 11289600, 5, false, 2 }, Case{ 22579200, 6, false, 2 }, Case{ 3072000, 3, true, 2 }, Case{ 2822400, 3, false, 6 } }) {
        const auto x = wvDsdBits(20001, c.ch);
        WvDsdBlock b;
        b.exponent = c.exponent; b.family48 = c.f48; b.channels = c.ch;
        const std::string wv = write("m.wv", file(x, b, 3000));
        writeDsfTestFile(at("m.dsf"), c.rate, c.ch, x, {});
        auto a = openDecoder(wv), e = openDecoder(at("m.dsf"));
        const auto pa = pcmAll(a.get(), 777), pe = pcmAll(e.get());
        CHECK(a && a->dsdSampleRate() == c.rate && a->channels() == c.ch && rawAll(wv, 131) == interleave(x) && !pe.empty() && pa == pe,
              "%u Hz, %u csatorna: a bitek és a PCM a DSF-fel azonosak (%zu keret)", c.rate, c.ch, pa.size() / c.ch);
        bool ok = a && !pa.empty();
        const size_t frames = pa.size() / c.ch;
        for (const size_t f : { frames / 2, size_t(0), frames - 1, frames / 3, frames / 3 + 1 }) {
            ok = ok && a->seek(f);
            const auto y = pcmAll(ok ? a.get() : nullptr, 211);
            ok = ok && y.size() == pa.size() - f * c.ch && std::equal(y.begin(), y.end(), pa.begin() + static_cast<std::ptrdiff_t>(f * c.ch));
        }
        CHECK(ok, "%u Hz, %u csatorna: tekerés után ugyanaz szól", c.rate, c.ch);
    }

    // --- 3. Címkék, borító, ágyazott CUE, zenetár
    {
        TestBytes items, b = readFile(kData + "/dsd64_gyors.wv");
        const auto le = [](TestBytes& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); };
        uint32_t count = 0;
        const auto item = [&](const char* key, const std::string& v, uint32_t flags) {
            le(items, static_cast<uint32_t>(v.size())); le(items, flags);
            items.insert(items.end(), key, key + std::strlen(key) + 1);
            items.insert(items.end(), v.begin(), v.end());
            ++count;
        };
        const std::string img("\x89PNG\r\n\x1a\n1234", 12);
        item("Title", "Hídon", 0); item("Artist", "Próba", 0); item("Album", "DSD", 0); item("Track", "2", 0);
        item("Cuesheet", "FILE \"c.wv\" WAVE\n  TRACK 01 AUDIO\n    TITLE \"Egy\"\n    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    TITLE \"Ketto\"\n    INDEX 01 00:00:01\n", 0);
        item("Cover Art (Front)", std::string("cover.png", 10) + img, 2);
        b.insert(b.end(), items.begin(), items.end());
        for (const char* s = "APETAGEX"; *s; ++s) b.push_back(static_cast<uint8_t>(*s));
        le(b, 2000); le(b, static_cast<uint32_t>(items.size() + 32)); le(b, count); le(b, 0); le(b, 0); le(b, 0);
        fs::create_directories(dir / "tar", ec);
        const std::string f = write("tar/c.wv", b);
        auto d = openDecoder(f);
        const TrackTags t = d ? d->tags() : TrackTags{};
        CHECK(t.title == "Hídon" && t.artist == "Próba" && t.album == "DSD" && t.track == 2 && t.art == img && t.artMime == "image/png", "címkék és borító (%s)", t.title.c_str());
        CHECK(pcmAll(d.get()) == refPcm, "a címke nem szólal meg");
        auto second = openDecoder(f + "#2");
        const size_t from = 88200 / 75;
        const auto x = pcmAll(second.get());
        CHECK(second && second->tags().title == "Ketto" && second->dsdSampleRate() == 2822400 && x.size() == refPcm.size() - from * 2 &&
              std::equal(x.begin(), x.end(), refPcm.begin() + static_cast<std::ptrdiff_t>(from * 2)), "ágyazott CUE: a 2. szám a helyén kezdődik (%zu keret)", x.size() / 2);
        library::MusicLibrary lib;
        lib.setRoots({ at("tar") });
        const bool done = lib.waitIdle(20000);
        const auto idx = lib.snapshot();
        CHECK(done && idx->skipped == 0 && !idx->tracks.empty() && idx->tracks[0].rate == 88200 && idx->tracks[0].channels == 2 && idx->tracks[0].album == "DSD",
              "a zenetár felveszi (%zu szám, %zu kihagyva)", idx->tracks.size(), static_cast<size_t>(idx->skipped));
    }

    // --- 4. DoP: ugyanazok a szavak, mint a DSF-ből; tekerés; PCM-visszalépés; formátum-kijelzés
    {
        const auto words = [&](const std::string& path, double seekTo, std::string& state) {
            auto* out = new FakeOutput;
            out->settle = out->allowDop = true;
            FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
            p.setDsdDop(true);
            std::string err;
            if (!p.open(path, &err)) { state = "nem nyílik: " + err; return std::vector<int32_t>{}; }
            state = std::string(p.isDopActive() ? "dop" : "pcm") + " " + std::to_string(out->rate) + " " + std::to_string(p.info().fmtDsd) + " " + p.dopFallbackReason();
            const size_t lead = static_cast<size_t>(p.leadInFrames());
            if (seekTo > 0) p.seek(seekTo);
            auto w = pullDopFrames(p, *out, (seekTo > 0 ? 0 : lead) + 2000);
            p.stop();
            return w;
        };
        for (const double seekTo : { 0.0, 0.0123 }) {
            std::string a, b;
            const auto wv = words(kData + "/dsd64_eros.wv", seekTo, a), dsf = words(at("ref.dsf"), seekTo, b);
            CHECK(a == "dop 176400 2822400 " && a == b && wv.size() >= 4000 && wv == dsf, "DoP %s: szóról szóra a DSF-é (%s, %zu szó)", seekTo > 0 ? "tekerés után" : "az elejétől", a.c_str(), wv.size());
        }
        {
            std::string state;
            const auto w = words(at("tar/c.wv") + "#2", 0, state);   // a beágyazott CUE 2. száma: 1/75 s = 4704 bájt / csatorna
            constexpr size_t kFrom = 4704, kLead = 2 * ((176400 * FilePlayer::kRateSettleMs / 1000 + 1) & ~1u);
            bool same = w.size() >= kLead + 4000;
            for (size_t i = 0; same && i < 4000; ++i) {
                const auto& c = bits[i % 2];
                same = (static_cast<uint32_t>(w[kLead + i]) & 0xFFFFu) == ((uint32_t(c[kFrom + i / 2 * 2]) << 8) | c[kFrom + i / 2 * 2 + 1]);
            }
            CHECK(state == "dop 176400 2822400 " && same, "DoP: a CUE 2. száma a helyén kezdődik (%s)", state.c_str());
        }
        const auto six = wvDsdBits(4000, 6);
        WvDsdBlock b;
        b.channels = 6;
        std::string state;
        words(write("hat.wv", file(six, b, 1000)), 0, state);
        CHECK(state == "pcm 88200 2822400 format", "6 csatorna: PCM-ben szól, nem DoP-ban (%s)", state.c_str());
        auto* out = new FakeOutput;
        out->settle = true;
        FilePlayer p{ std::unique_ptr<PlayerOutput>(out) };
        p.setDsdDop(true);
        CHECK(p.open(kData + "/dsd64_gyors.wv") && !p.isDopActive() && out->rate == 88200 && p.dopFallbackReason() == "format", "ha a kimenet nem fogad DoP-ot, PCM-ben szól");
        p.stop();
    }

    // --- 5. Sérülés: a blokk helyén DSD-csend, minden más bit és a hossz marad
    const auto gapIs = [](const TestBytes& x, const TestBytes& ref, size_t from, size_t to) {   // bájt, minden csatornával
        if (x.size() != ref.size()) return false;
        for (size_t i = 0; i < x.size(); ++i) if (x[i] != (i >= from && i < to ? dsd::kDsdSilenceByte : ref[i])) return false;
        return true;
    };
    const auto blocksOf = [](const TestBytes& f) {
        std::vector<size_t> at;
        for (size_t p = 0; p + 32 <= f.size() && std::memcmp(&f[p], "wvpk", 4) == 0; p += 8 + (f[p + 4] | (size_t(f[p + 5]) << 8) | (size_t(f[p + 6]) << 16))) at.push_back(p);
        return at;
    };
    {
        // A tömörített fájl minden blokkja: elrontott adat, illetve kivágott blokk
        for (const char* name : { "dsd64_gyors.wv", "dsd64_eros.wv" }) {
            const TestBytes f = readFile(kData + "/" + name);
            const auto blk = blocksOf(f);
            const TestBytes ref = interleave(bits);
            CHECK(blk.size() >= 3, "%s: %zu blokk", name, blk.size());
            for (size_t i = 0; blk.size() >= 3 && i < blk.size(); ++i) {
                const size_t end = i + 1 < blk.size() ? blk[i + 1] : f.size();
                const auto index = [&](size_t k) { return k < blk.size() ? (f[blk[k] + 16] | (size_t(f[blk[k] + 17]) << 8)) * 2 : ref.size(); };
                for (const bool cut : { false, true }) {
                    if (cut && i == 0) continue;   // nyom nélkül hiányzó kezdet: szándékosan elvágott fájl, onnan indul (mint a PCM-es .wv)
                    TestBytes b = f;
                    if (cut) b.erase(b.begin() + static_cast<std::ptrdiff_t>(blk[i]), b.begin() + static_cast<std::ptrdiff_t>(end));
                    else b[blk[i] + (end - blk[i]) / 2] ^= 0x10;
                    const std::string p = write("s.wv", b);
                    CHECK(gapIs(rawAll(p, 997), ref, index(i), index(i + 1)), "%s, %zu. blokk %s: a helyén DSD-csend", name, i + 1, cut ? "hiányzik" : "sérült");
                    auto d = openDecoder(p);
                    const auto x = pcmAll(d.get());
                    float peak = 0.0f;
                    for (const float v : x) peak = std::max(peak, std::fabs(v));
                    float refPeak = 0.0f;
                    for (const float v : refPcm) refPeak = std::max(refPeak, std::fabs(v));
                    CHECK(x.size() == refPcm.size() && peak < refPeak * 1.3f, "%s, %zu. blokk: PCM-ben is megmarad a hossz, zaj nincs (csúcs %.3f / %.3f)", name, i + 1, peak, refPeak);
                    // Tekerés a hiányba
                    const size_t mid = (index(i) + index(i + 1)) / 2 / 2 / 4;
                    const bool sought = d && d->seek(mid);
                    const auto y = pcmAll(sought ? d.get() : nullptr, 313);
                    CHECK(sought && y.size() + mid * 2 == x.size() && std::equal(y.begin(), y.end(), x.begin() + static_cast<std::ptrdiff_t>(mid * 2)), "tekerés a hiányba");
                }
            }
        }
        // Tekerés a hiányból a következő, ép blokkba (DSD és PCM): eddig felszabadított memóriából olvasott, vagy a blokk néma maradt
        for (const char* name : { "dsd64_gyors.wv", "dsd64_eros.wv", "player_stereo44.wv" }) {
            const TestBytes f = readFile(kData + "/" + name);
            const auto blk = blocksOf(f);
            const bool dsdFile = std::strncmp(name, "dsd", 3) == 0;
            const auto frameOf = [&](size_t k) { return (f[blk[k] + 16] | (size_t(f[blk[k] + 17]) << 8)) / (dsdFile ? 4u : 1u); };
            for (const size_t lost : { size_t(0), size_t(1) }) {
                TestBytes b = f;
                if (lost == 0) b[blk[0] + 200] ^= 0x10;
                else b.erase(b.begin() + static_cast<std::ptrdiff_t>(blk[1]), b.begin() + static_cast<std::ptrdiff_t>(blk[2]));
                const std::string p = write("lyukbol.wv", b);
                const auto whole = pcmAll(openDecoder(p).get());
                const size_t from = frameOf(lost), to = frameOf(lost + 1), target = to + (lost + 2 < blk.size() ? frameOf(lost + 2) - to : 400) / 2;
                for (const int how : { 0, 1, 2 }) {   // olvasással a hiányba, tekeréssel a hiányba, közvetlenül a megnyitás után
                    auto d = openDecoder(p);
                    std::vector<float> skip((from + (to - from) / 2) * 2);
                    bool ok = d != nullptr;
                    if (ok && how == 0 && !skip.empty()) d->read(skip.data(), skip.size() / 2);
                    if (ok && how == 1) { ok = d->seek(from + (to - from) / 2); d->read(skip.data(), 1); }
                    ok = ok && d->seek(target);
                    const auto y = pcmAll(ok ? d.get() : nullptr);
                    CHECK(ok && y.size() + target * 2 == whole.size() && std::equal(y.begin(), y.end(), whole.begin() + static_cast<std::ptrdiff_t>(target * 2)),
                          "%s, %zu. blokk hiányzik: onnan a következőbe tekerve az ép hang szól (%d. mód)", name, lost + 1, how + 1);
                }
            }
        }
        // Hibás ellenőrző összeg a blokk végén: az eleje sem szólhat meg
        const auto x = wvDsdBits(9000, 2);
        WvDsdBlock good, bad;
        good.total = bad.total = 9000;
        bad.badCrc = true;
        const auto put = [](TestBytes& f, const TestBytes& b) { f.insert(f.end(), b.begin(), b.end()); };
        const auto joined = [&](const WvDsdBlock& second) {
            TestBytes f;
            good.index = 0; put(f, good.make(x, 0, 3000));
            WvDsdBlock s = second;
            s.index = 3000; put(f, s.make(x, 3000, 3000));
            good.index = 6000; put(f, good.make(x, 6000, 3000));
            return f;
        };
        CHECK(gapIs(rawAll(write("crc.wv", joined(bad)), 100), interleave(x), 6000, 12000), "hibás ellenőrző összegű blokk: elejétől csend");
        // PCM-nek jelölt blokk egy DSD-fájlban, és fordítva: a másik értelmezésben zaj volna
        WvDsdBlock pcm = good;
        pcm.extraFlags = 0;
        CHECK(gapIs(rawAll(write("vegyes.wv", joined(pcm))), interleave(x), 6000, 12000), "PCM-blokk a DSD-fájlban: csend");
        {
            TestBytes f = readFile(kData + "/player_stereo44.wv");
            const auto blk = blocksOf(f);
            const auto ref = pcmAll(openDecoder(kData + "/player_stereo44.wv").get());
            WvDsdBlock d;
            d.index = 11025; d.total = 44100;
            const auto noisy = d.make(wvDsdBits(11025, 2), 0, 11025);
            TestBytes b(f.begin(), f.begin() + static_cast<std::ptrdiff_t>(blk[1]));
            put(b, noisy);
            b.insert(b.end(), f.begin() + static_cast<std::ptrdiff_t>(blk[2]), f.end());
            const auto y = pcmAll(openDecoder(write("pcm_vegyes.wv", b)).get());
            CHECK(y.size() == ref.size() && std::all_of(y.begin() + 11025 * 2, y.begin() + 22050 * 2, [](float v) { return v == 0.0f; }) &&
                  std::equal(y.begin() + 23000 * 2, y.end(), ref.begin() + 23000 * 2), "DSD-blokk a PCM-fájlban: csend");
        }
        // Más csatornaszámú blokk a fájl közepén: a hiányzó csatorna 0x00 bájtjai teljes egyenszintet adnának, ezért a blokk néma
        struct Mix { uint32_t file, block, flags; const char* what; };
        for (const Mix& m : { Mix{ 2, 1, 0, "monó blokk" }, Mix{ 1, 2, 0, "sztereó blokk" }, Mix{ 6, 2, 0, "sztereó blokk" }, Mix{ 6, 4, 0, "négycsatornás blokksor" },
                              Mix{ 5, 6, 0, "hatcsatornás blokksor" }, Mix{ 1, 1, 0x40000000u, "monó és „hamis sztereó” egyszerre" } }) {
            constexpr size_t kHead = 3000, kMid = 196607;   // a leghosszabb elfogadott blokk: a kétszeres írás a puffer végén túlérne
            const auto y = wvDsdBits(kHead + kMid + kHead, 6);
            const std::vector<std::vector<uint8_t>> own(y.begin(), y.begin() + m.file);
            WvDsdBlock b;
            b.channels = m.file;
            b.total = kHead + kMid + kHead;
            TestBytes f = b.make(y, 0, kHead);
            WvDsdBlock odd = b;
            odd.index = kHead; odd.channels = m.block; odd.extraFlags |= m.flags;
            put(f, odd.make(y, kHead, kMid));
            b.index = kHead + kMid;
            put(f, b.make(y, kHead + kMid, kHead));
            CHECK(gapIs(rawAll(write("csatorna.wv", f), 5000), interleave(own), kHead * m.file, (kHead + kMid) * m.file), "%u csatornás DSD-fájlban %s: csend, utána a helyén szól", m.file, m.what);
        }
        {
            // Ugyanez PCM-nél, a hivatalos kódoló monó blokkjával: eddig a második fele csend, az eleje összetolt hang volt
            const TestBytes f = readFile(kData + "/player_stereo44.wv");
            TestBytes mono = readFile(kData + "/wv_mono_blokk.wv");
            const auto blk = blocksOf(f);
            const auto end = blocksOf(mono);
            const uint32_t len = mono[20] | (uint32_t(mono[21]) << 8);
            mono.resize(end.size() > 1 ? end[1] : mono.size());
            const auto at32 = [&](size_t p, uint32_t v) { for (int k = 0; k < 4; ++k) mono[p + static_cast<size_t>(k)] = static_cast<uint8_t>(v >> (8 * k)); };
            const size_t size = 8 + (mono[4] | (size_t(mono[5]) << 8));
            mono.resize(size);
            at32(12, 44100); at32(16, 11025);
            uint32_t sum = 0xFFFFFFFFu;
            for (size_t p = 0; p < size - 6; p += 2) sum = sum * 3 + mono[p] + (uint32_t(mono[p + 1]) << 8);
            at32(size - 4, sum);
            TestBytes b(f.begin(), f.begin() + static_cast<std::ptrdiff_t>(blk[1]));
            put(b, mono);
            b.insert(b.end(), f.begin() + static_cast<std::ptrdiff_t>(blk[2]), f.end());
            const auto ref = pcmAll(openDecoder(kData + "/player_stereo44.wv").get()), y = pcmAll(openDecoder(write("pcm_mono.wv", b)).get());
            CHECK(len == 11025 && y.size() == ref.size() && std::all_of(y.begin() + 11025 * 2, y.begin() + 22050 * 2, [](float v) { return v == 0.0f; }) &&
                  std::equal(y.begin() + 23000 * 2, y.end(), ref.begin() + 23000 * 2), "sztereó PCM-fájlban monó blokk: csend, utána a helyén szól");
        }
        // Félbevágott fájl: a hossz a meglévő hangé, nincs utána percekig csend
        {
            const TestBytes f = joined(good);
            const auto blk = blocksOf(f);
            const TestBytes cut(f.begin(), f.begin() + static_cast<std::ptrdiff_t>(blk[2] + 1000));
            const TestBytes ref = interleave(x);
            auto d = openDecoder(write("vagott.wv", cut));
            CHECK(d && d->totalFrames() == 6000 / 4 && rawAll(at("vagott.wv")) == TestBytes(ref.begin(), ref.begin() + 12000), "félbevágott fájl: %llu keret", d ? static_cast<unsigned long long>(d->totalFrames()) : 0ull);
            // A fejléc óriási hosszt ír: a megnyitás gyors, és a valódi hossz érvényes
            WvDsdBlock huge;
            huge.total = uint64_t(1) << 38;
            const auto h = huge.make(x, 0, 9000);
            d = openDecoder(write("oriasi.wv", h));
            CHECK(d && d->totalFrames() == 9000 / 4, "hamis, óriási hossz a fejlécben: %llu keret", d ? static_cast<unsigned long long>(d->totalFrames()) : 0ull);
        }
        // Hosszabb hiány, mint amennyit a könyvtár pótol: csend, utána a helyén szól tovább
        {
            constexpr size_t kHole = 700000;
            const auto y = wvDsdBits(3000, 1);
            WvDsdBlock b;
            b.channels = 1;
            b.total = kHole + 6000;
            TestBytes f = b.make(y, 0, 3000);
            b.index = kHole + 3000;
            put(f, b.make(y, 0, 3000));
            const TestBytes got = rawAll(write("lyuk.wv", f), 4096);
            CHECK(got.size() == b.total && std::equal(y[0].begin(), y[0].end(), got.begin()) && std::equal(y[0].begin(), y[0].end(), got.end() - 3000) &&
                  std::all_of(got.begin() + 3000, got.end() - 3000, [](uint8_t v) { return v == dsd::kDsdSilenceByte; }), "hosszú hiány: csend, utána a helyén folytatódik (%zu bájt)", got.size());
        }
    }

    // --- 6. Ami nem játszható le: érthető hiba
    {
        const auto x = wvDsdBits(3000, 2);
        const auto why = [&](const WvDsdBlock& b) { std::string err; return openDecoder(write("rossz.wv", file(x, b, 3000)), &err) ? std::string("megnyílt") : err; };
        WvDsdBlock mode, hybrid, slow;
        mode.mode = 2; hybrid.extraFlags |= 8; slow.exponent = 1;
        CHECK(why(mode) == "A WavPack-fájl DSD-tömörítése ismeretlen vagy sérült.", "ismeretlen mód: %s", why(mode).c_str());
        CHECK(why(hybrid) == "A hibrid (veszteséges) DSD-módú WavPack nem támogatott.", "hibrid: %s", why(hybrid).c_str());
        CHECK(why(slow) == "Nem támogatott DSD mintavételi frekvencia a WavPack-fájlban.", "705,6 kHz-es DSD: %s", why(slow).c_str());
        std::string err;
        CHECK(!dsd::openDsdRawFile(kData + "/player_stereo44.wv", &err) && !err.empty(), "PCM-es .wv nem nyers DSD-forrás: %s", err.c_str());
        CHECK(!openDecoder(write("ures.wv", {}), &err) && err == "A WavPack (.wv) fájl nem nyitható meg.", "üres fájl: %s", err.c_str());
    }
}
int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // hiba esetén se vesszen el a kimenet (pl. CI, átirányítás)
    std::printf("========================================================\n");
    std::printf(" Aqulify 2.x – beépített lejátszó\n");
    std::printf("========================================================\n");
    const auto preloadTests = [] {
        testPreloadSlowSource();
        testPreloadSpinUp();
        testPreloadUpsampleStatus();
        testPreloadDecoders();
        testPreloadBitExact();
        testPreloadInterrupt();
        testPreloadSkipReasons();
        testPreloadPressure();
        testPreloadStaleCleanup();
    };
    if (argc > 1 && std::strcmp(argv[1], "tulterheles") == 0) {   // csak a [24] (ismétléshez)
        testOverloadedDecoderKeepsControl();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "kiurites") == 0) {   // csak a [26]; a 2. paraméter egyetlen eset sorszáma
        testFlushedFilterNewInput(argc > 2 ? std::atoi(argv[2]) : 0);
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "preload") == 0) {   // csak a memóriába töltés (ismétléshez)
        preloadTests();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "wa580") == 0) {     // csak a 3. lépés WAVE/AIFF tesztjei
        testWaveAiff580Fixes();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "serult580") == 0) {   // csak a 4. lépés tesztjei (sérült részek, .mp2)
        testDamage580Fixes();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "ape580") == 0) {      // csak a Monkey's Audio
        testApe580();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "aac580") == 0) {      // csak az AAC (csatolócsatorna, 6.1/7.1, AAC-ELD, xHE-AAC)
        testAac580Fixes();
        testAac580Rest();
        testAac580Xaac();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "flac580") == 0) {     // csak a FLAC
        testFlac580();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "mp3580") == 0) {      // csak az MP3 és a Layer II
        testMp3580();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "vorbis580") == 0) {   // csak az Ogg Vorbis
        testVorbis580();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "atnezes580") == 0) {  // csak az átnézés javításai
        testReview580();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "szeles") == 0) {   // csak a [31]
        testWideSource();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "pontos580") == 0) {   // csak a 32 bites egész / 64 bites út
        testWide580Wav();
        testWide580Packed();
        testWide580Player();
        testWide580Review();
        testWideSource();
        testExactBadge();
        return finish();
    }
    if (argc > 1 && std::strcmp(argv[1], "wvdsd580") == 0) {    // csak a DSD-módú WavPack
        testWavpackDsd580();
        return finish();
    }
    testDecoders();
    testWideSource();
    testAacLocalDecoders();
    testSeek();
    testTags();
    testReplayGain();
    testPlayer();
    testDownmix();
    testOutputLatency();
    testDspLatencyPosition();
    testLibrary();
    testLibraryBrowse();
    testLibraryHardening();
    testLibraryCache();
    testQueue();
    testQueueEdits();
    testSmart();
    testPhoneStream();
    testErrors();
    testAlacFrameLength();
    testDecoder571Fixes();
    testDsdDop();
    testDsd580Quality();
    testAac580Fixes();
    testWaveAiff580Fixes();
    testDamage580Fixes();
    testApe580();
    testAac580Rest();
    testAac580Xaac();
    testFlac580();
    testMp3580();
    testVorbis580();
    testReview580();
    testWide580Wav();
    testWide580Packed();
    testWide580Player();
    testWide580Review();
    testExactBadge();
    testWavpackDsd580();
    testUpsamplePlayerK1K6K7K8K16();
    testFilterOnlyPlayer();
    testBeforePlayCallback();
    testReleaseOutput();
    testRunningSettingsInUseAndLoadStats();
    testReopenForSettings();
    testOverloadedDecoderKeepsControl();
    testPauseResumeDeclick();
    testPreDspInputModified();
    testUpsampleTapsDraining();
    testFlushedFilterNewInput();
    testOutputHeldBack();
    testVolumeStore();
    testDopAllowed();
    preloadTests();
    testOpenOptionsSnapshot();
    return finish();
}
