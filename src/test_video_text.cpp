/**
 * @file test_video_text.cpp
 * @brief A teljes felirat olvasása (Thumbs::allLines) a valódi libmpv-vel, itt előállított filmeken: SRT, ASS és képes felirat,
 *        két felirat egyszerre, külső fájl, váltás olvasás közben. Hang és ablak nélkül.
 *
 * Ha a gépen nincs libmpv, csak a párosítás próbája fut, és ezt a program ki is írja. "--hosszu": egy kétórás film mért ideje.
 */
#include <algorithm>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "mini_json.hpp"
#include "video_platform.hpp"
#include "video_thumbs.hpp"

namespace fs = std::filesystem;
namespace json = ee_analyzer::json;
using aq_video::SubLine;
using aq_video::Thumbs;
using Clock = std::chrono::steady_clock;

static int g_bad = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (!ok_) ++g_bad; std::printf("  %s ", ok_ ? "OK  " : "HIBA"); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

// ------------------------------------------------------------------ a rendszerfüggő rész: üzenetsor a teszt fő szálán
static std::mutex g_m;
static std::deque<std::function<void()>> g_q;
namespace aq_video::platform {
fs::path thumbDir() { return fs::temp_directory_path() / "aq-text-nincs"; }
bool makePrivateDir(const fs::path&) { return false; }
std::string jpegFromRgb(const unsigned char*, int, int) { return {}; }
std::string jpegFromFile(const std::string&, int) { return {}; }
void backgroundThread() {}
void post(std::function<void()> fn) { std::lock_guard<std::mutex> l(g_m); g_q.push_back(std::move(fn)); }
} // namespace aq_video::platform
static void pump() {
    for (;;) {
        std::function<void()> f;
        { std::lock_guard<std::mutex> l(g_m); if (g_q.empty()) return; f = std::move(g_q.front()); g_q.pop_front(); }
        f();
    }
}

// ------------------------------------------------------------------ kis Matroska-író
struct Cue { double t, end; std::string text; };
struct SubTrack { std::string codec, priv; std::vector<Cue> cues; };

static std::string be(uint64_t v, int n) { std::string s; for (int i = n - 1; i >= 0; --i) s += static_cast<char>(v >> (8 * i)); return s; }
static std::string el(uint32_t id, const std::string& body) {
    std::string s;
    for (int i = 3; i >= 0; --i) if (id >> (8 * i)) s += static_cast<char>(id >> (8 * i));
    return s + be(uint64_t{ 1 } << 56 | body.size(), 8) + body;
}
static std::string un(uint32_t id, uint64_t v) { return el(id, be(v, 8)); }
static std::string fl(uint32_t id, double d) { uint64_t v; std::memcpy(&v, &d, 8); return el(id, be(v, 8)); }

/** Egy film csendes hanggal (vagy hang nélkül, apró képpel) és a megadott feliratokkal; mutatóval, hogy tekerni is lehessen. */
[[maybe_unused]] static void writeFilm(const fs::path& file, int seconds, const std::vector<SubTrack>& subs, bool sound = true) {
    std::ofstream f(file, std::ios::binary);
    f << el(0x1A45DFA3, el(0x4282, "matroska") + un(0x4287, 4) + un(0x4285, 2));
    std::string tracks;
    if (sound) tracks += el(0xAE, un(0xD7, 1) + un(0x73C5, 1) + un(0x83, 2) + el(0x86, "A_PCM/INT/LIT") + el(0xE1, fl(0xB5, 8000) + un(0x9F, 1) + un(0x6264, 8)));
    else tracks += el(0xAE, un(0xD7, 1) + un(0x73C5, 1) + un(0x83, 1) + un(0x23E383, 100000000) + el(0x86, "V_UNCOMPRESSED") + el(0xE0, un(0xB0, 16) + un(0xBA, 16) + el(0x2EB524, "I420")));
    for (size_t i = 0; i < subs.size(); ++i)
        tracks += el(0xAE, un(0xD7, i + 2) + un(0x73C5, i + 2) + un(0x83, 17) + el(0x86, subs[i].codec) + (subs[i].priv.empty() ? "" : el(0x63A2, subs[i].priv)));
    const std::string info = el(0x1549A966, un(0x2AD7B1, 1000000) + fl(0x4489, seconds * 1000.0) + el(0x4D80, "aq") + el(0x5741, "aq")), tr = el(0x1654AE6B, tracks);
    std::vector<std::string> clusters;
    const std::string quiet(sound ? 8000 : 384, static_cast<char>(0x80));
    for (int s = 0; s < seconds; ++s) {
        std::string c = un(0xE7, static_cast<uint64_t>(s) * 1000);
        for (int k = 0; k < (sound ? 1 : 10); ++k) c += el(0xA3, std::string("\x81", 1) + be(static_cast<uint64_t>(k * 100), 2) + '\x80' + quiet);
        for (size_t i = 0; i < subs.size(); ++i)
            for (const Cue& q : subs[i].cues)
                if (q.t >= s && q.t < s + 1)
                    c += el(0xA0, el(0xA1, std::string(1, static_cast<char>(0x82 + i)) + be(static_cast<uint64_t>(std::lround((q.t - s) * 1000)), 2) + '\0' + q.text) + un(0x9B, static_cast<uint64_t>(std::lround((q.end - q.t) * 1000))));
        clusters.push_back(el(0x1F43B675, c));
    }
    const auto seek = [&](uint64_t cues) { return el(0x114D9B74, el(0x4DBB, el(0x53AB, "\x1C\x53\xBB\x6B") + un(0x53AC, cues))); };
    uint64_t at = seek(0).size() + info.size() + tr.size();
    std::string cues;
    for (size_t s = 0; s < clusters.size(); ++s) {
        cues += el(0xBB, un(0xB3, s * 1000) + el(0xB7, un(0xF7, 1) + un(0xF1, at)));
        at += clusters[s].size();
    }
    cues = el(0x1C53BB6B, cues);
    f << std::string("\x18\x53\x80\x67", 4) << be(uint64_t{ 1 } << 56 | (at + cues.size()), 8) << seek(at) << info << tr;
    for (const auto& c : clusters) f << c;
    f << cues;
}

static std::string srtTime(double t) {
    const int ms = static_cast<int>(std::lround(t * 1000));
    char b[40];
    std::snprintf(b, sizeof b, "%02d:%02d:%02d,%03d", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
    return b;
}
[[maybe_unused]] static void writeSrt(const fs::path& file, const std::vector<Cue>& cues) {
    std::ofstream f(file, std::ios::binary);
    int n = 0;
    for (const Cue& c : cues) f << ++n << "\n" << srtTime(c.t) << " --> " << srtTime(c.end) << "\n" << c.text << "\n\n";
}

// ------------------------------------------------------------------ az olvasó a lap szemével
struct Reader {
    std::map<std::string, std::string> props;   // amit a lejátszó mondana
    struct Event { double from, to; bool done, picture; size_t n; uint64_t token; double at; };
    std::vector<Event> events;
    std::vector<SubLine> lines;
    std::string bad;
    Clock::time_point t0 = Clock::now();
    std::unique_ptr<Thumbs> th;

    explicit Reader(const aq_mpv::Api& api) { th = std::make_unique<Thumbs>(api, [this](const std::string& s) { take(s); }); }
    void take(const std::string& s) {
        json::Value v;
        if (!json::parse(s, v) || !v.get("lines") || !v.get("done")) { bad = s; return; }
        const auto n = [&](const char* k) { return v.get(k)->numberOr(-1); };
        events.push_back({ n("from"), n("to"), v.get("done")->b, v.get("picture")->b, v.get("lines")->arr.size(), static_cast<uint64_t>(n("token")),
                           std::chrono::duration<double>(Clock::now() - t0).count() });
        for (const auto& x : v.get("lines")->arr) lines.push_back({ x.get("t")->numberOr(-1), 0, x.get("text")->stringOr("?"), x.get("text2") ? x.get("text2")->stringOr("?") : "" });
    }
    void choose(int sid, int sid2 = 0, const std::string& ext = "", const std::string& ext2 = "") {
        props = { { "current-tracks/sub/id", std::to_string(sid) }, { "current-tracks/sub2/id", sid2 ? std::to_string(sid2) : "" },
                  { "current-tracks/sub/external-filename", ext }, { "current-tracks/sub2/external-filename", ext2 } };
    }
    Thumbs::Prop prop() { return [this](const char* k) { return props[k]; }; }
    void ask(uint64_t token, double at) {
        events.clear(); lines.clear(); t0 = Clock::now();
        th->allLines(token, at, prop());
    }
    template <class F> bool wait(F&& f, double seconds) {
        const auto end = Clock::now() + std::chrono::duration<double>(seconds);
        while (Clock::now() < end) { pump(); if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        return false;
    }
    bool done(double seconds) { return wait([&] { return !events.empty() && events.back().done; }, seconds); }
    double covered() const { double s = 0; for (const auto& e : events) s += e.to - e.from; return s; }
};

/** Minden várt sor pontosan egyszer jött-e, a helyén, a párjával. */
[[maybe_unused]] static void compare(Reader& r, std::vector<SubLine> want, const char* what, double tolerance = 0.002) {
    std::sort(r.lines.begin(), r.lines.end(), [](const SubLine& a, const SubLine& b) { return a.t < b.t; });
    size_t wrong = 0;
    for (size_t i = 0; i < std::max(want.size(), r.lines.size()); ++i) {
        const SubLine a = i < want.size() ? want[i] : SubLine{}, b = i < r.lines.size() ? r.lines[i] : SubLine{};
        if (a.text == b.text && a.text2 == b.text2 && std::abs(a.t - b.t) <= tolerance) continue;
        if (++wrong <= 4) std::printf("    várt: %.3f [%s] [%s]; jött: %.3f [%s] [%s]\n", a.t, a.text.c_str(), a.text2.c_str(), b.t, b.text.c_str(), b.text2.c_str());
    }
    CHECK(wrong == 0 && r.bad.empty(), "%s: %zu sor, mind egyszer és a helyén (jött: %zu)", what, want.size(), r.lines.size());
}

static void testPairs() {
    std::printf("[1] A két felirat párosítása\n");
    const auto r = Thumbs::pairLines({ { 1, 3, "a", "" }, { 4, 6, "b", "" }, { 10, 12, "c", "" } },
                                     { { 1.3, 2, "A1", "" }, { 2, 3.2, "A2", "" }, { 2.9, 5.5, "B", "" }, { 7, 8, "egyedül", "" } });
    CHECK(r.size() == 4 && r[0].text2 == "A1\nA2" && r[1].text2 == "B" && r[2].t == 7 && r[2].text.empty() && r[2].text2 == "egyedül" && r[3].text2.empty(),
          "a leghosszabb közös idő dönt, a pár nélküli sor külön marad");
    CHECK(Thumbs::pairLines({}, {}).empty(), "üres");
    const double big = Thumbs::readSpeed(45e9, 7200);
    CHECK(std::abs(big * 45e9 / 7200 - 60e6) < 1 && Thumbs::readSpeed(4e9, 7200) == 100 && Thumbs::readSpeed(200e9, 7200) == 4 && Thumbs::readSpeed(0, 7200) == 4 && Thumbs::readSpeed(1e9, 0) == 4,
          "az olvasás sebessége: 45 GB-os, kétórás filmnél %.1f-szeres (60 MB/s), 4 és 100 között, ismeretlen méretnél 4", big);
}

#ifndef _WIN32
static std::vector<Cue> cuesOf(int seconds, const char* word, double shift) {
    std::vector<Cue> v;
    for (int i = 0; 4 * i + 3 < seconds; ++i) v.push_back({ 4 * i + 0.5 + shift, 4 * i + 2.5 + shift, std::string(word) + " " + std::to_string(i) });
    return v;
}
static std::vector<SubLine> asLines(const std::vector<Cue>& a, const std::vector<Cue>& b = {}) {
    std::vector<SubLine> v;
    for (size_t i = 0; i < a.size(); ++i) v.push_back({ a[i].t, a[i].end, a[i].text, i < b.size() ? b[i].text : "" });
    return v;
}

static void testReal(const aq_mpv::Api& api, const fs::path& dir) {
    const int len = 600;
    const fs::path film = dir / "árvíztűrő film.mkv", other = dir / "masik.mkv";
    std::vector<Cue> hu = cuesOf(len, "Őrült \"sor\"", 0), en = cuesOf(len, "line", 0.3);
    hu[7].text = "első sora\nmásodik sora";
    hu.front().text = hu.back().text = "ugyanaz elöl és hátul";
    const std::string assHead = "[Script Info]\nScriptType: v4.00+\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, "
                                "StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: Default,Arial,20,&H00FFFFFF,&H00FFFFFF,"
                                "&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,1,0,2,10,10,10,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
    std::vector<Cue> ass;
    int order = 0;
    const auto line = [&](double t, double end, const std::string& s) { ass.push_back({ t, end, std::to_string(order++) + ",0,Default,,0,0,0,," + s }); };
    line(10, 12, "{\\i1}dőlt{\\i0} szöveg\\Nkét sorban");
    line(20, 26, "hosszú");
    line(22, 24, "közben");
    line(26, 28, "utána");
    for (int k = 0; k < 40; ++k) line(100 + k * 0.05, 100 + (k + 1) * 0.05, "{\\pos(" + std::to_string(k) + ",5)}mozgó");
    std::sort(ass.begin(), ass.end(), [](const Cue& a, const Cue& b) { return a.t < b.t; });
    writeFilm(film, len, { { "S_TEXT/UTF8", "", hu }, { "S_TEXT/UTF8", "", en }, { "S_TEXT/ASS", assHead, ass }, { "S_HDMV/PGS", "", { { 5, 6, std::string("\x80\0\0", 3) } } } });
    writeFilm(other, len, { { "S_TEXT/UTF8", "", cuesOf(len, "masik", 0) } });

    Reader r(api);
    std::printf("[2] Két beépített felirat, a film közepétől\n");
    r.th->film(5, film.string());
    r.choose(1, 2);
    r.ask(5, 300);
    CHECK(r.done(60), "a végére ért: %.1f s, %zu darabban", r.events.empty() ? 0 : r.events.back().at, r.events.size());
    compare(r, asLines(hu, en), "minden sor a párjával");
    if (!r.events.empty()) {
        const auto& e = r.events.front();
        CHECK(e.token == 5 && std::abs(e.from - 270) < 0.01 && e.to > 280 && !e.done && e.n > 0, "az első darab a hely körüli: %.1f–%.1f s, %.2f s után", e.from, e.to, e.at);
        CHECK(std::abs(r.covered() - len) < 1, "a darabok együtt a teljes filmet adják (%.1f s)", r.covered());
        CHECK(std::count_if(r.events.begin(), r.events.end(), [](const auto& x) { return x.done; }) == 1, "egyetlen \"done\"");
    }
    std::printf("[3] A film elejétől, egy felirat\n");
    r.choose(1);
    r.ask(5, 0);
    CHECK(r.done(60), "a végére ért");
    compare(r, asLines(hu), "az első sor sem vész el");

    std::printf("[4] Formázott felirat, egymásra csúszó és mozgó sorokkal\n");
    r.choose(3);
    r.ask(5, 40);
    CHECK(r.done(60), "a végére ért");
    compare(r, { { 10, 0, "dőlt szöveg\nkét sorban", "" }, { 20, 0, "hosszú", "" }, { 22, 0, "közben", "" }, { 26, 0, "utána", "" }, { 100, 0, "mozgó", "" } }, "címkék nélkül", 0.4);

    std::printf("[5] Képes felirat\n");
    r.choose(4);
    r.ask(5, 40);
    CHECK(r.done(20) && r.events.size() == 1 && r.events[0].picture && r.lines.empty(), "egy válasz: képes, szöveg nélkül (%.2f s)", r.events.empty() ? 0 : r.events[0].at);

    std::printf("[6] Külső feliratfájlok\n");
    const fs::path a = dir / "külső, 1.srt", b = dir / "kulso 2.srt";
    std::vector<Cue> x = cuesOf(len, "kint", 0), y = cuesOf(len, "outside", 0.2);
    y.push_back({ 595, 596, "csak a második" });
    x.erase(x.begin() + 148, x.end());
    y.erase(y.begin() + 148, y.end() - 1);
    writeSrt(a, x);
    writeSrt(b, y);
    r.choose(5, 6, a.string(), b.string());
    r.ask(5, 100);
    CHECK(r.done(60), "a végére ért");
    auto want = asLines(x, y);
    want.push_back({ 595, 0, "", "csak a második" });
    compare(r, want, "a fájlokból, párosítva");

    std::printf("[7] Váltás olvasás közben\n");
    r.choose(1, 2);
    r.ask(5, 300);
    CHECK(r.wait([&] { return !r.events.empty(); }, 20), "elindult");
    r.th->tracks(r.prop());
    const size_t before = r.events.size();
    CHECK(r.wait([&] { return r.events.size() > before; }, 20), "ha a felirat ugyanaz maradt, folytatja");
    r.choose(2);
    r.th->tracks(r.prop());   // a már sorban álló darab sem jöhet meg
    const size_t n = r.events.size();
    CHECK(!r.wait([&] { return r.events.size() > n; }, 2), "sávváltás után nem jön több darab");
    r.ask(5, 300);
    CHECK(r.done(60), "az új sáv végigért");
    compare(r, asLines(en), "csak az új sáv sorai");
    r.choose(1);
    r.ask(5, 300);
    r.wait([&] { return !r.events.empty(); }, 20);
    r.th->film(6, other.string());
    r.ask(6, 0);
    CHECK(r.done(60) && std::all_of(r.events.begin(), r.events.end(), [](const auto& e) { return e.token == 6; }), "új film: csak annak a darabjai jönnek");
    compare(r, asLines(cuesOf(len, "masik", 0)), "az új film sorai");

    std::printf("[8] A mai olvasás (igazítás hallás után) és a teljes egyszerre\n");
    r.th->film(5, film.string());
    r.choose(1, 2);
    r.ask(5, 300);
    r.bad.clear();
    r.th->lines(100, 1, "");
    CHECK(r.wait([&] { return !r.bad.empty(); }, 20) && r.bad.find("\"done\"") == std::string::npos && r.bad.find("sor\\\" 24") != std::string::npos && r.bad.find("text2") == std::string::npos,
          "a régi válasz a régi mezőkkel jön (%zu sor)", [&] { size_t k = 0; for (size_t i = 0; (i = r.bad.find("{\"t\":", i)) != std::string::npos; ++i) ++k; return k; }());
    CHECK([&] { size_t k = 0; for (size_t i = 0; (i = r.bad.find("{\"t\":", i)) != std::string::npos; ++i) ++k; return k; }() == 30, "és mind a 30 sor megvan");
    r.bad.clear();
    CHECK(r.done(60), "közben a teljes olvasás is végigért");
    compare(r, asLines(hu, en), "hiánytalan");
    const auto part = [&](double at, int sid, const std::string& ext) {
        r.bad.clear();
        r.th->lines(at, sid, ext);
        r.wait([&] { return !r.bad.empty(); }, 20);
        json::Value v;
        return !r.bad.empty() && json::parse(r.bad, v) && v.get("lines") && !v.get("done") ? static_cast<int>(v.get("lines")->arr.size()) : -1;
    };
    int n1 = part(10, 1, ""), n2 = part(590, 2, "");
    CHECK(n1 == 22 && n2 == 13, "a film elején és végén is (%d, %d sor)", n1, n2);
    n1 = part(100, 5, a.string());
    n2 = part(100, 4, "");
    CHECK(n1 == 30 && n2 == 0, "külső fájlból; képes feliratnál üres (%d, %d sor)", n1, n2);
    r.bad.clear();

    std::printf("[9] Ami nem olvasható\n");
    r.choose(0);
    r.ask(5, 0);
    CHECK(r.events.size() == 1 && r.events[0].done && r.lines.empty(), "nincs felirat: azonnali üres válasz");
    r.th->film(0, "");
    r.choose(1);
    r.ask(9, 0);
    CHECK(r.events.size() == 1 && r.events[0].done && r.events[0].token == 9, "hálózati film: azonnali üres válasz");
    r.th->film(7, (dir / "nincs.mkv").string());
    r.ask(7, 0);
    CHECK(r.done(20) && r.lines.empty(), "eltűnt fájl: üres válasz");

    std::printf("[10] Hang nélküli film\n");
    const fs::path mute = dir / "nema.mkv";
    const auto few = cuesOf(120, "nema", 0);
    writeFilm(mute, 120, { { "S_TEXT/UTF8", "", few } }, false);
    r.th->film(8, mute.string());
    r.ask(8, 60);
    CHECK(r.done(60), "a végére ért");
    compare(r, asLines(few), "minden sor");

    std::printf("[11] Felső korlát (25 000 sor)\n");
    {
        const fs::path bigSrt = dir / "sok_sor.srt";
        std::vector<Cue> many;
        many.reserve(25000);
        for (int i = 0; i < 25000; ++i) many.push_back({ i * 0.02, i * 0.02 + 0.015, "s" + std::to_string(i) });
        writeSrt(bigSrt, many);
        r.th->film(5, film.string());
        r.choose(5, 0, bigSrt.string());
        r.ask(5, 0);
        CHECK(r.done(120), "a 25 000 soros felirat megállt a korlátnál");
        bool ordered = true;
        for (size_t i = 1; i < r.lines.size(); ++i) if (r.lines[i].t < r.lines[i - 1].t) ordered = false;
        CHECK(r.lines.size() == Thumbs::kMaxTextLines && ordered, "pontosan %zu sor, jó sorrendben (jött: %zu)", Thumbs::kMaxTextLines, r.lines.size());
    }

    std::printf("[12] Bezárás olvasás közben\n");
    r.th->film(5, film.string());
    r.ask(5, 300);
    r.wait([&] { return !r.events.empty(); }, 20);
    const auto t = Clock::now();
    r.th.reset();
    CHECK(std::chrono::duration<double>(Clock::now() - t).count() < 1.0, "azonnal leáll (%.0f ms)", 1000 * std::chrono::duration<double>(Clock::now() - t).count());
}

static double cpuSeconds() { return static_cast<double>(std::clock()) / CLOCKS_PER_SEC; }

static void testLong(const aq_mpv::Api& api, const std::string& path, double at) {
    Reader r(api);
    r.th->film(5, path);
    r.choose(1, 2);
    r.ask(5, at);
    const double c = cpuSeconds();
    const bool ok = r.done(1200);
    CHECK(ok, "%zu sor, %zu darab, első: %.2f s, vége: %.1f s, processzoridő: %.1f s, film: %.0f s", r.lines.size(), r.events.size(), r.events.empty() ? 0 : r.events[0].at,
          r.events.empty() ? 0 : r.events.back().at, cpuSeconds() - c, r.covered());
}
#endif

int main(int argc, char** argv) {
    std::setlocale(LC_NUMERIC, "C");
    testPairs();
#ifndef _WIN32
    aq_mpv::Api api;
    std::string err;
    if (!api.load(err)) {
        std::printf("KIHAGYVA: nincs libmpv a gépen, a valódi olvasás nem futott\n");
    } else {
        const fs::path dir = fs::temp_directory_path() / ("aq-text-" + std::to_string(::getpid()));
        fs::create_directories(dir);
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "--hosszu") {
            const fs::path film = dir / "hosszu.mkv";
            writeFilm(film, 7200, { { "S_TEXT/UTF8", "", cuesOf(7200, "sor", 0) }, { "S_TEXT/UTF8", "", cuesOf(7200, "line", 0.3) } });
            testLong(api, film.string(), 3600);
        } else if (mode == "--film" && argc > 2) testLong(api, argv[2], 60);   // egy meglévő film mérése
        else testReal(api, dir);
        fs::remove_all(dir);
    }
#else
    (void)argc; (void)argv;
#endif
    std::printf(g_bad ? "\n%d HIBA\n" : "\nMinden rendben (%d hiba)\n", g_bad);
    return g_bad ? 1 : 0;
}
