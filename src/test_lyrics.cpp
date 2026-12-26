// A dalszöveg tesztje (lyrics.hpp): kódolások, LRC-értelmezés, a címkék olvasása a valódi dekóderekkel (FLAC, MP3, M4A,
// WavPack), a források sorrendje, a háttérben futó betöltő a valódi lejátszóval, és a "status.media" mezője.
// A tesztfájlok: tests/data/player_*, amelyekbe a teszt teszi a címkét. Minden szöveg ide írt, kitalált szöveg.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "audio_decoder.hpp"
#include "file_player.hpp"
#include "lyrics.hpp"
#include "media_session.hpp"
#include "mini_json.hpp"
#include "test_tmpdir.hpp"

using namespace ee_analyzer;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

static const std::string kData = std::getenv("AQ_TEST_DATA_DIR") ? std::getenv("AQ_TEST_DATA_DIR") : AQ_TEST_DATA_DIR;

static fs::path u8p(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
static std::string u8s(const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }

static Bytes readBytes(const std::string& p) {
    std::ifstream f(u8p(p), std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static void writeBytes(const std::string& p, const Bytes& b) {
    std::ofstream f(u8p(p), std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
static void writeText(const std::string& p, const std::string& s) { writeBytes(p, Bytes(s.begin(), s.end())); }
static void put(Bytes& v, const std::string& s) { v.insert(v.end(), s.begin(), s.end()); }
static void put32be(Bytes& v, uint32_t x) { for (int i = 3; i >= 0; --i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }
static void put32le(Bytes& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }
static uint32_t get32be(const Bytes& v, size_t p) { return (uint32_t(v[p]) << 24) | (uint32_t(v[p + 1]) << 16) | (uint32_t(v[p + 2]) << 8) | v[p + 3]; }
static void set32be(Bytes& v, size_t p, uint32_t x) { for (int i = 0; i < 4; ++i) v[p + i] = static_cast<uint8_t>(x >> (24 - 8 * i)); }

/** Olvasható alak az összevetéshez: "12.340|szöveg;…" (időzítés nélkül "szöveg;…"). */
static std::string dump(const lyrics::Document& d) {
    std::string s;
    for (const auto& l : d.lines) {
        char b[32] = "";
        if (d.synced) std::snprintf(b, sizeof(b), "%.3f|", l.t);
        s += b;
        for (char c : l.text) s += c == '\n' ? '/' : c;
        s += ';';
    }
    return s;
}

#define CHECK_DUMP(doc, want, name) do { const std::string got_ = dump(doc); CHECK(got_ == (want), "%s: %s", name, got_.c_str()); } while (0)

// ---------------------------------------------------------------- kódolások

static void testEncoding() {
    std::printf("[1] Kódolások: UTF-8, UTF-16, Windows-1250 / 1252, hibás bájtok\n");
    std::string o;
    const std::string want = "Őszi tűz, árvíz";
    CHECK(lyrics::toUtf8(want, o) && o == want, "UTF-8 jelölés nélkül");
    CHECK(lyrics::toUtf8("\xEF\xBB\xBF" + want, o) && o == want, "UTF-8 BOM-mal: a BOM kimarad");
    std::string le = "\xFF\xFE", be = "\xFE\xFF";
    for (char16_t c : std::u16string(u"Őszi tűz, árvíz")) {
        le += static_cast<char>(c & 0xFF); le += static_cast<char>(c >> 8);
        be += static_cast<char>(c >> 8); be += static_cast<char>(c & 0xFF);
    }
    CHECK(lyrics::toUtf8(le, o) && o == want, "UTF-16LE: %s", o.c_str());
    CHECK(lyrics::toUtf8(be, o) && o == want, "UTF-16BE: %s", o.c_str());
    CHECK(lyrics::toUtf8(std::string("\xFF\xFE\x3D\xD8\x00\xDE\x00\xD8", 8), o) && o == "\xF0\x9F\x98\x80\xEF\xBF\xBD",
          "UTF-16: kiegészítő pár egy karakter, a pár nélküli fél jelölve");
    CHECK(lyrics::toUtf8("\xD5szi t\xFBz, \xE1rv\xEDz", o) && o == want, "Windows-1250 (magyar ő, ű): %s", o.c_str());
    CHECK(lyrics::toUtf8("\x84\xC1lom\x94 \x96 \xF5r", o) && o == "„Álom” – őr", "Windows-1250 írásjelekkel: %s", o.c_str());
    CHECK(lyrics::toUtf8("caf\xE9 \xE0 la cr\xE8me, s\xFBr", o) && o == "café à la crème, sûr", "Windows-1252 (francia): %s", o.c_str());
    CHECK(lyrics::toUtf8("n\xE3o, cora\xE7\xF5""es", o) && o == "não, corações", "Windows-1252 (portugál õ marad): %s", o.c_str());
    // Hibás UTF-8 a címkében: a kimenetnek érvényesnek kell lennie, mert a WebSocket szöveges keretébe kerül
    const char* bad[] = { "a\xC3", "\xC0\xAF", "\xED\xA0\x80", "\xF5\x80\x80\x80", "ok \xFF vege" };
    bool allValid = true;
    for (const char* b : bad) {
        std::string once, twice;
        allValid = allValid && lyrics::toUtf8(b, once) && lyrics::toUtf8(once, twice) && once == twice && once != b;
    }
    CHECK(allValid, "hibás UTF-8 (csonka, túl hosszú, helyettesítő pár, U+10FFFF fölött): a kimenet érvényes UTF-8");
    CHECK(lyrics::toUtf8("Őszi t\xFFűz, árvíz", o) && o == "Őszi t\xEF\xBF\xBDűz, árvíz", "egy sérült bájt az UTF-8 szövegben: csak az az egy jel vész el: %s", o.c_str());
    CHECK(lyrics::toUtf8("Őszi tűz, árv\xC3", o) && o == "Őszi tűz, árv\xEF\xBF\xBD", "félbevágott utolsó karakter: %s", o.c_str());
    CHECK(!lyrics::toUtf8(std::string("RIFF\0\0abc", 9), o), "bináris tartalom: nem szöveg");
}

// ---------------------------------------------------------------- LRC

static void testLrc() {
    std::printf("[2] LRC: időbélyegek, fejlécek, eltolás, ismétlés, szavankénti idők, hibás sorok\n");
    using lyrics::parse;
    CHECK_DUMP(parse("[ti:Próba]\n[ar:Senki]\n[00:01.50]Első sor\n[00:03.250]Második sor\r\n[01:02]Harmadik\r[00:59:07]Negyedik\n"),
               "1.500|Első sor;3.250|Második sor;59.070|Negyedik;62.000|Harmadik;", "tört, század, ezred, kettőspont, minden sortörés, rendezve");
    CHECK_DUMP(parse("[00:10.00][00:30.00] [00:50.0]Refrén\n[00:20.00]Versszak"),
               "10.000|Refrén;20.000|Versszak;30.000|Refrén;50.000|Refrén;", "több időbélyeg egy sorban");
    CHECK_DUMP(parse("[125:30.00]Hosszú\n[1:02:03.5]Órás\n[00:01.00]Eleje"), "1.000|Eleje;3723.500|Órás;7530.000|Hosszú;", "99 perc fölött és óra:perc:mp");
    CHECK_DUMP(parse("[offset:+500]\n[00:00.20]a\n[00:02.00]b"), "0.000|a;1.500|b;", "pozitív eltolás: korábban, de nem 0 előtt");
    CHECK_DUMP(parse("[00:01.00]a\n[00:02.00]b\n[offset: -250 ]"), "1.250|a;2.250|b;", "negatív eltolás: később, a fájl végén is érvényes");
    CHECK_DUMP(parse("[offset:nagyon]\n[00:01.00]a\n[00:02.00]b"), "1.000|a;2.000|b;", "értelmetlen eltolás: nem hat");
    CHECK_DUMP(parse("[00:01.00]Szia\n[00:01.00]Hello\n[00:02.00]b\n[00:02.00]b"), "1.000|Szia/Hello;2.000|b;", "azonos idejű sorok egy egység, ismétlés nélkül");
    CHECK_DUMP(parse("[00:01.00]a\n[00:05.00]\n[00:09.00]b"), "1.000|a;5.000|;9.000|b;", "üres időbélyeg: hangszeres rész");
    CHECK_DUMP(parse("[00:01.00]<00:01.00> Szép <00:01.40> nap\n[00:02.00]Ket[00:02.30]tő"), "1.000|Szép nap;2.000|Kettő;", "szavankénti idők kivéve");
    CHECK_DUMP(parse("[00:01.00][Refrén] x < y, a [b] c\n[00:02.00]z"), "1.000|[Refrén] x < y, a [b] c;2.000|z;", "a szöveg saját jelei megmaradnak");
    CHECK_DUMP(parse("[00:01.00]a\n[00:x2.00]b\n[00:75.00]c\n[00:04.00]d"), "1.000|a/b/c;4.000|d;", "hibás időbélyeg: a sor szövege nem vész el");
    CHECK_DUMP(parse("[00:01.00]a\nfolytatás\n\n[00:02.00]b"), "1.000|a/folytatás;2.000|b;", "időbélyeg nélküli sor az előzőhöz tartozik");
    CHECK_DUMP(parse("\n\n[Versszak: 1]\nElső\n\nMásodik  \tszó\n\n\n"), "[Versszak: 1];Első;;Második szó;", "sima szöveg: a belső üres sor marad, a szélső nem");
    lyrics::Document d = parse("[00:00.00]Egy\n[00:00.00]Kettő");
    CHECK(!d.synced && dump(d) == "Egy;Kettő;", "csupa nulla időbélyeg: nem időzített szöveg (%s)", dump(d).c_str());
    CHECK(parse("").empty() && parse("[ar:x]\n[ti:y]\n").empty() && parse("[00:01.00]\n[00:02.00]").empty(), "üres, csak fejléc, csak üres időbélyeg: nincs szöveg");

    std::string many;
    for (int i = 0; i < 6000; ++i) { char b[32]; std::snprintf(b, sizeof(b), "[%02d:%02d.00]s\n", i / 60, i % 60); many += b; }
    d = parse(many);
    CHECK(d.synced && d.lines.size() == lyrics::kMaxLines && d.lines.back().t == 4999.0, "6000 sor: az első %zu marad", d.lines.size());
    std::string wide = "[00:01.00]";
    for (int i = 0; i < 3000; ++i) wide += "ű";
    d = parse(wide + "\n[00:02.00]b");
    CHECK(d.lines.size() == 2 && d.lines[0].text.size() == 2 * lyrics::kMaxLineChars, "túl hosszú sor: %zu bájt, karakterhatáron vágva", d.lines[0].text.size());

    CHECK_DUMP(parse("[00:01.00][00:03.00]Refrén\nChorus\nmég egy\n[00:05.00]vége"),
               "1.000|Refrén/Chorus/még egy;3.000|Refrén/Chorus/még egy;5.000|vége;", "a folytatósor az ismételt sor minden példányához kerül");
    // Kevés bájtból sok szöveg: ismételt időbélyegek hosszú sorral. A kész üzenet nem érheti el a híd 16 MB-os korlátját
    std::string bomb, emoji, cont;
    for (int i = 0; i < 5000; ++i) { char b[24]; std::snprintf(b, sizeof(b), "[%02d:%02d.%02d]", i / 6000, i / 100 % 60, i % 100); bomb += b; }
    for (int i = 0; i < 1000; ++i) emoji += "\xF0\x9F\x98\x80";
    for (int i = 0; i < 60; ++i) cont += "\n" + std::string(990, 'a');
    CHECK(bomb.size() + emoji.size() < lyrics::kMaxBytes && parse(bomb + emoji).empty() &&
          parse(bomb.substr(0, 4000 * 10) + "a" + cont).empty(),
          "%zu bájtból kibontva több mint 1 MB: nincs szöveg (sor és folytatósor)", bomb.size() + emoji.size());
    d = parse(bomb + std::string(200, 'a'));
    CHECK(d.lines.size() == 5000 && lyrics::toJson("i", d).size() < (2u << 20), "ugyanennyi rövid sor belefér: az üzenet %zu bájt", lyrics::toJson("i", d).size());

    json::Value v;
    const std::string js = lyrics::toJson("ab\"c", parse("[00:01.50]Idéző \"jel\" \\ per\n[00:02.00]x\n[00:02.00]y"));
    const bool ok = json::parse(js, v) && v.get("lines") && v.get("lines")->arr.size() == 2;
    CHECK(ok && v.get("type")->stringOr("") == "media_lyrics" && v.get("id")->stringOr("") == "ab\"c" && v.get("synced")->b &&
          std::abs(v.get("lines")->arr[0].get("t")->numberOr(-1) - 1.5) < 1e-9 &&
          v.get("lines")->arr[0].get("text")->stringOr("") == "Idéző \"jel\" \\ per" &&
          v.get("lines")->arr[1].get("text")->stringOr("") == "x\ny", "az üzenet érvényes JSON: %s", js.c_str());
    json::Value pv;
    CHECK(json::parse(lyrics::toJson("i", parse("sima")), pv) && !pv.get("synced")->b && pv.get("lines")->arr.size() == 1 &&
          !pv.get("lines")->arr[0].get("t"), "időzítés nélkül nincs \"t\" mező");
}

// ---------------------------------------------------------------- címkék a valódi fájlokban

static Bytes id3Frame(const char* id, const Bytes& body) {
    Bytes f(id, id + 4);
    put32be(f, static_cast<uint32_t>(body.size()));
    f.push_back(0); f.push_back(0);
    f.insert(f.end(), body.begin(), body.end());
    return f;
}

static Bytes mp3With(const std::vector<Bytes>& frames) {
    Bytes mp3 = readBytes(kData + "/player_stereo44.mp3");
    if (mp3.size() > 10 && std::memcmp(mp3.data(), "ID3", 3) == 0) {
        const size_t old = 10 + ((size_t(mp3[6]) << 21) | (size_t(mp3[7]) << 14) | (size_t(mp3[8]) << 7) | mp3[9]);
        mp3.erase(mp3.begin(), mp3.begin() + static_cast<long>(std::min(old, mp3.size())));
    }
    Bytes body;
    for (const auto& f : frames) body.insert(body.end(), f.begin(), f.end());
    Bytes tag = { 'I', 'D', '3', 3, 0, 0 };
    const uint32_t n = static_cast<uint32_t>(body.size());
    for (int s = 21; s >= 0; s -= 7) tag.push_back((n >> s) & 0x7f);
    tag.insert(tag.end(), body.begin(), body.end());
    tag.insert(tag.end(), mp3.begin(), mp3.end());
    return tag;
}

static void putUtf16(Bytes& b, const std::u16string& s) {
    b.push_back(0xFF); b.push_back(0xFE);
    for (char16_t c : s) { b.push_back(c & 0xFF); b.push_back(static_cast<uint8_t>(c >> 8)); }
    b.push_back(0); b.push_back(0);
}

static Bytes uslt(const std::string& text) {
    Bytes b = { 3, 'h', 'u', 'n' };              // UTF-8, nyelv
    put(b, "leírás"); b.push_back(0);
    put(b, text);
    return b;
}

static Bytes sylt(uint8_t timeFormat, uint8_t content, const std::vector<std::pair<uint32_t, std::string>>& items) {
    Bytes b = { 3, 'h', 'u', 'n', timeFormat, content, 'x', 0 };
    for (const auto& [ms, text] : items) { put(b, text); b.push_back(0); put32be(b, ms); }
    return b;
}

/** A FLAC Vorbis-megjegyzés blokkjának cseréje a megadott megjegyzésekre. */
static Bytes flacWith(const std::vector<std::string>& comments) {
    const Bytes in = readBytes(kData + "/player_stereo44.flac");
    Bytes vc;
    put32le(vc, 5); put(vc, "teszt");
    put32le(vc, static_cast<uint32_t>(comments.size()));
    for (const auto& c : comments) { put32le(vc, static_cast<uint32_t>(c.size())); put(vc, c); }
    Bytes out(in.begin(), in.begin() + 4);
    for (size_t p = 4; p + 4 <= in.size();) {
        const bool last = in[p] & 0x80;
        const uint8_t type = in[p] & 0x7F;
        const size_t n = (size_t(in[p + 1]) << 16) | (size_t(in[p + 2]) << 8) | in[p + 3];
        if (type == 4) {
            out.push_back(in[p]);
            for (int s = 16; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(vc.size() >> s));
            out.insert(out.end(), vc.begin(), vc.end());
        } else out.insert(out.end(), in.begin() + static_cast<long>(p), in.begin() + static_cast<long>(p + 4 + n));
        p += 4 + n;
        if (last) { out.insert(out.end(), in.begin() + static_cast<long>(p), in.end()); break; }
    }
    return out;
}

static size_t findBox(const Bytes& b, const char* type, size_t from = 0) {
    for (size_t i = from; i + 4 <= b.size(); ++i)
        if (std::memcmp(b.data() + i, type, 4) == 0) return i - 4;
    return std::string::npos;
}

/** ©lyr atom az M4A ilst dobozának végére; a szülődobozok mérete és az stco eltolásai is változnak (moov az mdat előtt). */
static Bytes m4aWith(const std::string& text) {
    Bytes b = readBytes(kData + "/player_stereo44.m4a");
    Bytes atom;
    put32be(atom, static_cast<uint32_t>(24 + text.size())); put(atom, "\xA9lyr");
    put32be(atom, static_cast<uint32_t>(16 + text.size())); put(atom, "data");
    put32be(atom, 1); put32be(atom, 0); put(atom, text);
    const uint32_t add = static_cast<uint32_t>(atom.size());
    const size_t stco = findBox(b, "stco");
    const uint32_t n = get32be(b, stco + 12);
    for (uint32_t i = 0; i < n; ++i) set32be(b, stco + 16 + 4 * i, get32be(b, stco + 16 + 4 * i) + add);
    const size_t ilst = findBox(b, "ilst");
    const size_t end = ilst + get32be(b, ilst);
    for (const char* t : { "moov", "udta", "meta", "ilst" }) { const size_t p = findBox(b, t); set32be(b, p, get32be(b, p) + add); }
    b.insert(b.begin() + static_cast<long>(end), atom.begin(), atom.end());
    return b;
}

/** WavPack az eredeti APEv2 címke helyett egyetlen "Lyrics" tétellel. */
static Bytes wvWith(const std::string& text) {
    Bytes b = readBytes(kData + "/player_stereo44.wv");
    const uint8_t* foot = b.data() + b.size() - 32;
    const uint32_t size = foot[12] | (foot[13] << 8) | (foot[14] << 16) | (uint32_t(foot[15]) << 24);
    b.resize(b.size() - size);
    if (b.size() > 32 && std::memcmp(b.data() + b.size() - 32, "APETAGEX", 8) == 0) b.resize(b.size() - 32);   // fejléc
    Bytes item;
    put32le(item, static_cast<uint32_t>(text.size())); put32le(item, 0); put(item, "Lyrics"); item.push_back(0); put(item, text);
    b.insert(b.end(), item.begin(), item.end());
    put(b, "APETAGEX"); put32le(b, 2000); put32le(b, static_cast<uint32_t>(item.size() + 32)); put32le(b, 1);
    put32le(b, 0); put32le(b, 0); put32le(b, 0);
    return b;
}

static std::string dir() { return u8s(aq_test::tempRoot("aq_lyrics")) + "/"; }

static void testTags() {
    std::printf("[3] Címkék a valódi dekóderekkel: MP3 (USLT, SYLT, TXXX), FLAC, M4A, WavPack\n");
    const std::string plain = "Kitalált első sor\nMásodik sor őszi széllel", timed = "[00:00.10]Egy\n[00:00.50]Kettő";
    auto check = [](const char* name, const std::string& path, const Bytes& data, const std::string& want, bool synced) {
        writeBytes(path, data);
        std::string err;
        const auto d = player::openDecoder(path, &err);
        const lyrics::Document doc = lyrics::load(path);
        CHECK(d && d->totalFrames() > 40000 && doc.synced == synced && doc.source == (want.empty() ? "" : "tag") && dump(doc) == want,
              "%s: %s (a hang is dekódolható%s)", name, dump(doc).c_str(), err.c_str());
        std::error_code ec;
        fs::remove(u8p(path), ec);
    };
    const std::string plainDump = "Kitalált első sor;Második sor őszi széllel;", timedDump = "0.100|Egy;0.500|Kettő;";
    check("MP3 USLT", dir() + "a.mp3", mp3With({ id3Frame("USLT", uslt(plain)) }), plainDump, false);
    check("MP3 USLT, LRC-formájú", dir() + "a.mp3", mp3With({ id3Frame("USLT", uslt(timed)) }), timedDump, true);
    Bytes u16 = { 1, 'h', 'u', 'n' };
    putUtf16(u16, u"x"); putUtf16(u16, u"Őszi\nszél");
    check("MP3 USLT, UTF-16", dir() + "a.mp3", mp3With({ id3Frame("USLT", u16) }), "Őszi;szél;", false);
    check("MP3 SYLT soronként", dir() + "a.mp3", mp3With({ id3Frame("USLT", uslt(plain)), id3Frame("SYLT", sylt(2, 1, { { 100, "Egy" }, { 500, "Kettő" } })) }),
          timedDump, true);
    check("MP3 SYLT szótagonként", dir() + "a.mp3",
          mp3With({ id3Frame("SYLT", sylt(2, 1, { { 100, "Haj" }, { 200, "nali " }, { 300, "fény" }, { 65500, "\nMá" }, { 65600, "sik\n" }, { 70000, "Vége" } })) }),
          "0.100|Hajnali fény;65.500|Másik;70.000|Vége;", true);
    check("MP3 SYLT akkordokkal (nem szöveg)", dir() + "a.mp3", mp3With({ id3Frame("SYLT", sylt(2, 5, { { 100, "Am" }, { 500, "C" } })) }), "", false);
    check("MP3 SYLT MPEG-keretben: a sima szöveg marad", dir() + "a.mp3",
          mp3With({ id3Frame("SYLT", sylt(1, 1, { { 1, "Egy" }, { 5, "Kettő" } })), id3Frame("USLT", uslt(plain)) }), plainDump, false);
    Bytes cut = sylt(2, 1, { { 100, "Egy" }, { 500, "Kettő" } });
    cut.resize(cut.size() - 2);
    check("MP3 csonka SYLT: nem omlik össze", dir() + "a.mp3", mp3With({ id3Frame("SYLT", cut) }), "Egy;", false);
    // „Latin-1” jelölés, valójában Windows-1250: a kódlap az egész szövegből derül ki
    const std::string cp1250 = "\xD5szi t\xFBz, \xE1rv\xEDz";
    Bytes l1 = { 0, 'h', 'u', 'n', 0 }, s1 = { 0, 'h', 'u', 'n', 2, 1, 0 }, x1 = { 0 };
    put(l1, cp1250);
    put(s1, "\nt\xFB"); s1.push_back(0); put32be(s1, 100); put(s1, "z \xE9g"); s1.push_back(0); put32be(s1, 200);
    put(s1, "\n\xE9s"); s1.push_back(0); put32be(s1, 900);
    put(x1, "LYRICS"); x1.push_back(0); put(x1, cp1250);
    check("MP3 USLT, Latin-1 jelölésű Windows-1250", dir() + "a.mp3", mp3With({ id3Frame("USLT", l1) }), "Őszi tűz, árvíz;", false);
    check("MP3 SYLT szótagonként, Windows-1250", dir() + "a.mp3", mp3With({ id3Frame("SYLT", s1) }), "0.100|tűz ég;0.900|és;", true);
    check("MP3 TXXX LYRICS, Windows-1250", dir() + "a.mp3", mp3With({ id3Frame("TXXX", x1) }), "Őszi tűz, árvíz;", false);
    Bytes half = { 1, 'h', 'u', 'n' };
    putUtf16(half, u"x"); putUtf16(half, std::u16string(u"ő") + char16_t(0xD800) + u"ű");
    check("MP3 USLT, UTF-16 pár nélküli fél", dir() + "a.mp3", mp3With({ id3Frame("USLT", half) }), "ő\xEF\xBF\xBDű;", false);
    Bytes txxx = { 3 };
    put(txxx, "SYNCEDLYRICS"); txxx.push_back(0); put(txxx, timed);
    check("MP3 TXXX SYNCEDLYRICS", dir() + "a.mp3", mp3With({ id3Frame("TXXX", txxx) }), timedDump, true);
    check("FLAC LYRICS", dir() + "a.flac", flacWith({ "TITLE=x", "lyrics=" + plain }), plainDump, false);
    check("FLAC UNSYNCED LYRICS + SYNCEDLYRICS", dir() + "a.flac", flacWith({ "UNSYNCED LYRICS=" + plain, "SYNCEDLYRICS=" + timed }), timedDump, true);
    check("FLAC két szövegcímke: az időzített nyer", dir() + "a.flac", flacWith({ "LYRICS=" + plain, "UNSYNCEDLYRICS=" + timed }), timedDump, true);
    check("FLAC hibás UTF-8", dir() + "a.flac", flacWith({ "LYRICS=caf\xE9 \xE0" }), "café à;", false);
    check("FLAC túl nagy címke: nem használjuk", dir() + "a.flac", flacWith({ "LYRICS=" + std::string(lyrics::kMaxBytes + 1, 'a') }), "", false);
    check("M4A ©lyr", dir() + "a.m4a", m4aWith(plain), plainDump, false);
    check("M4A ©lyr, LRC-formájú", dir() + "a.m4a", m4aWith(timed), timedDump, true);
    std::string longText;                        // hosszabb a többi WavPack-címke 1 KB-os pufferénél
    for (int i = 0; i < 100; ++i) longText += "Kitalált hosszabb sor\n";
    writeBytes(dir() + "a.wv", wvWith(longText));
    const lyrics::Document wv = lyrics::load(dir() + "a.wv");
    CHECK(wv.source == "tag" && wv.lines.size() == 100 && wv.lines.back().text == "Kitalált hosszabb sor", "WavPack APE Lyrics, 2 KB fölött: %zu sor", wv.lines.size());
    fs::remove(u8p(dir() + "a.wv"));
}

// ---------------------------------------------------------------- források

static void testSources() {
    std::printf("[4] A források sorrendje és a fájl megkeresése\n");
    const std::string base = dir() + "Őszi szám 1.5";
    const std::string timedLrc = "[00:01.00]lrc\n[00:02.00]ketto", timedTag = "[00:01.00]cimke\n[00:02.00]ketto";
    auto src = [&](const char* audio = ".flac") { const auto d = lyrics::load(base + audio); return d.source + (d.synced ? "+" : "-") + (d.empty() ? "" : d.lines[0].text); };
    writeBytes(base + ".flac", flacWith({ "LYRICS=" + timedTag }));
    CHECK(src() == "tag+cimke", "csak címke: %s", src().c_str());
    writeText(base + ".txt", "txt sor");
    CHECK(src() == "tag+cimke", "a .txt nem előzi meg a címkét: %s", src().c_str());
    writeText(base + ".lrc", "lrc sima");
    CHECK(src() == "tag+cimke", "az időzített címke megelőzi az időzítés nélküli .lrc-t: %s", src().c_str());
    writeText(base + ".lrc", timedLrc);
    CHECK(src() == "lrc+lrc", "az időzített .lrc az első: %s", src().c_str());
    writeBytes(base + ".flac", flacWith({ "LYRICS=cimke sima" }));
    writeText(base + ".lrc", "lrc sima");
    CHECK(src() == "lrc-lrc sima", "időzítés nélkül a .lrc megelőzi a címkét: %s", src().c_str());
    fs::remove(u8p(base + ".lrc"));
    writeText(base + ".LRC", timedLrc);
    CHECK(src() == "lrc+lrc", "nagybetűs .LRC is megvan: %s", src().c_str());
    fs::remove(u8p(base + ".LRC"));
    writeBytes(base + ".flac", flacWith({ "TITLE=x" }));
    CHECK(src() == "txt-txt sor", "végül a .txt: %s", src().c_str());
    writeText(base + ".txt", std::string(lyrics::kMaxBytes + 1, 'a'));
    CHECK(src() == "-", "túl nagy fájl: nincs szöveg");
    writeText(base + ".txt", "");
    CHECK(src() == "-", "üres fájl: nincs szöveg");
    fs::remove(u8p(base + ".txt"));
    fs::create_directories(u8p(base + ".lrc"));
    CHECK(src() == "-", "azonos nevű mappa: nem szövegfájl");
    fs::remove_all(u8p(base + ".lrc"));
    CHECK(lyrics::load(dir() + "nincs ilyen.flac").empty() && lyrics::load("").empty(), "nem létező fájl, üres út: nincs szöveg, nincs hiba");
    CHECK(lyrics::sidecarStem("/z/lemez.iso#3").empty() && lyrics::sidecarStem("/z/lemez.cue#12").empty() &&
          lyrics::sidecarStem("/z/lemez.flac#1").empty(), "virtuális szám (SACD ISO, CUE): a nagy fájl szövegét nem veszi át");
    CHECK(lyrics::sidecarStem("/z/a#1.flac") == "/z/a#1" && lyrics::sidecarStem("C:\\z.x\\b.mp3") == "C:\\z.x\\b" &&
          lyrics::sidecarStem("/z.x/kiterjesztetlen").empty(), "a név alapja: # és pont a névben, pont a mappában");
}

// ---------------------------------------------------------------- betöltő és lejátszó

/** Kimenet, amelyből a teszt kézzel veszi ki a hangot. */
class PullOutput : public player::PlayerOutput {
public:
    bool open(uint32_t, RenderFn r, std::string*) override { std::lock_guard<std::mutex> l(m); render = std::move(r); return true; }
    void close() override { std::lock_guard<std::mutex> l(m); render = nullptr; }
    void setActive(bool a) override { std::lock_guard<std::mutex> l(m); active = a; }
    void lock() override { m.lock(); }
    void unlock() override { m.unlock(); }
    void pull(size_t frames) {
        std::vector<float> b(512 * 2);
        for (size_t n = 0; n < frames; n += 512) {
            { std::lock_guard<std::mutex> l(m); if (render && active) render(b.data(), 512); }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    }
    std::mutex m;
    RenderFn render;
    bool active = false;
};

template <class F> static bool waitFor(F f) {
    for (int i = 0; i < 4000; ++i) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    return false;
}

static void testService() {
    std::printf("[5] Betöltő a valódi lejátszóval: azonosító, számváltás, ismétlés, ismeretlen kérés\n");
    const std::string a = dir() + "elso.flac", b = dir() + "masodik.flac", c = dir() + "harmadik.flac";
    writeBytes(a, flacWith({ "TITLE=A" }));
    writeText(dir() + "elso.lrc", "[00:00.20]a-egy\n[00:00.60]a-ketto");
    writeBytes(b, flacWith({ "TITLE=B" }));
    writeBytes(c, flacWith({ "TITLE=C", "LYRICS=c-sima" }));

    auto* out = new PullOutput;
    player::FilePlayer p{ std::unique_ptr<player::PlayerOutput>(out) };
    lyrics::LyricsService svc;
    auto now = [&] { media::Info m = p.info(); svc.annotate(m); return m; };

    media::Info m = now();
    CHECK(!m.available && m.lyricsId.empty(), "nem szól semmi: nincs szöveg");
    p.open(a);
    CHECK(waitFor([&] { return !now().lyricsId.empty(); }), "az első szám szövege betöltődik");
    m = now();
    const std::string idA = m.lyricsId, st = media::toJson(m);
    CHECK(st.find("\"lyrics\":\"" + idA + "\"") != std::string::npos && st.find("elso") == std::string::npos,
          "status.media: az azonosító benne van, az útvonal nincs: %s", st.c_str());
    json::Value v;
    CHECK(json::parse(svc.reply(idA), v) && v.get("id")->stringOr("") == idA && v.get("source")->stringOr("") == "lrc" && v.get("synced")->b &&
          v.get("lines")->arr.size() == 2 && v.get("lines")->arr[1].get("text")->stringOr("") == "a-ketto", "a kérésre a szöveg jön: %s", svc.reply(idA).c_str());
    json::Value unknown, none;   // külön változók: a parse a meglévő mezőket nem törli
    CHECK(json::parse(svc.reply("nincs\"ilyen"), unknown) && unknown.get("id")->stringOr("") == "nincs\"ilyen" && !unknown.get("lines") &&
          json::parse(svc.reply(""), none) && !none.get("lines"), "ismeretlen és üres azonosító: sorok nélküli, érvényes válasz");

    p.open(b);
    CHECK(now().lyricsId.empty(), "szöveg nélküli szám: az előző azonosító azonnal eltűnik");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(now().lyricsId.empty() && media::toJson(now()).find("lyrics") == std::string::npos, "szöveg nélküli számnál a mező hiányzik");
    json::Value prev;
    CHECK(json::parse(svc.reply(idA), prev) && prev.get("lines"), "az előző szám szövege még kérhető");
    p.open(c);
    CHECK(waitFor([&] { return !now().lyricsId.empty(); }) && now().lyricsId != idA && svc.reply(now().lyricsId).find("\"synced\":false") != std::string::npos,
          "harmadik szám: a címke szövege, új azonosítóval");

    // gyors váltogatás: a végén mindig az utolsó számé látszik
    for (int i = 0; i < 40; ++i) { p.open(i % 2 ? c : a); now(); }
    p.open(a);
    CHECK(waitFor([&] { return now().lyricsId == idA; }), "gyors számváltás után az utolsó szám szövege marad");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(now().lyricsId == idA, "későn elkészült régi betöltés nem írja felül");

    // a szám újraindulása: a közben javított .lrc érvényes; addig a régi látszik
    writeText(dir() + "elso.lrc", "[00:00.20]javitott\n[00:00.60]a-ketto");
    { media::Info x = p.info(); x.position = 30.0; svc.annotate(x); }
    m = now();
    CHECK(m.position < 2.0 && !m.lyricsId.empty(), "újrainduláskor a szöveg nem tűnik el");
    CHECK(waitFor([&] { return now().lyricsId != idA && !now().lyricsId.empty(); }) && svc.reply(now().lyricsId).find("javitott") != std::string::npos,
          "újrainduláskor a megváltozott fájl szövege jön, új azonosítóval");

    media::Info live; live.available = true; live.live = true; live.path = a;
    svc.annotate(live);
    CHECK(live.lyricsId.empty(), "élő folyam (rádió): nincs szöveg");

    // a DSP-lánc késése (Linux, megosztott mód)
    media::Info lat; lat.available = lat.playing = true; lat.duration = 10.0; lat.position = 5.0;
    media::subtractLatency(lat, 0.128);
    const double mid = lat.position;
    lat.position = 0.05; media::subtractLatency(lat, 0.128);
    const double start = lat.position;
    lat.position = 10.0; lat.playing = false; media::subtractLatency(lat, 0.128);
    const double end = lat.position;
    lat.position = 4.0; media::subtractLatency(lat, 0.128);
    CHECK(std::abs(mid - 4.872) < 1e-9 && start == 0.0 && end == 10.0 && std::abs(lat.position - 3.872) < 1e-9,
          "a lánc késése a helyből levonva: közben %.3f, az elején %.3f, a végén %.3f, szünetben %.3f", mid, start, end, lat.position);

    // a hallott hely és az időbélyegek ugyanazon az órán vannak
    p.open(a);
    out->pull(static_cast<size_t>(0.65 * 44100));
    const double pos = p.info().position;
    CHECK(pos > 0.6 && pos < 0.7, "a lejátszó helye %.3f s: a második sor (0,6 s) szól", pos);
    p.seek(0.3);
    CHECK(std::abs(p.info().position - 0.3) < 0.02, "tekerés után a hely %.3f s: az első sor szól", p.info().position);
    p.stop();
    CHECK(now().lyricsId.empty(), "leállítás után nincs azonosító");
}

static void testQuit() {
    std::printf("[6] Kilépés, miközben a beolvasás egy nem válaszoló meghajtóra vár\n");
    auto released = std::make_shared<std::atomic<bool>>(false), entered = std::make_shared<std::atomic<bool>>(false), left = std::make_shared<std::atomic<bool>>(false);
    auto svc = std::make_unique<lyrics::LyricsService>([=](const std::string&) {
        *entered = true;
        for (int i = 0; i < 2000 && !*released; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        *left = true;
        return lyrics::parse("[00:01.00]a\n[00:02.00]b");
    });
    media::Info m; m.available = true; m.path = "/nas/a.flac";
    svc->annotate(m);
    CHECK(waitFor([&] { return entered->load(); }), "a beolvasás elindult, és vár");
    const auto t0 = std::chrono::steady_clock::now();
    svc.reset();
    const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(sec < 2.0 && !left->load(), "a kilépés %.2f s, nem várja meg a meghajtót", sec);
    *released = true;
    CHECK(waitFor([&] { return left->load(); }), "a szál később rendben befejeződik a megszűnt szolgáltatás mellett is");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto t1 = std::chrono::steady_clock::now();
    { lyrics::LyricsService idle; }
    CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() < 0.3, "tétlen szolgáltatásnál a kilépés azonnali");
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
#endif
    testEncoding();
    testLrc();
    testTags();
    testSources();
    testService();
    testQuit();
    std::printf(g_fail ? "\n%d HIBA\n" : "\nMINDEN OK\n", g_fail);
    return g_fail ? 1 : 0;
}
