/**
 * @file test_video_mini.cpp
 * @brief A videó kisablakának közös része: a gombok helye és képe, az ablak megjegyzett helye (video_mini.hpp).
 *
 * test_video_mini [mappa]: a mappába a gombok képét is kiírja (PPM), szemmel nézéshez.
 */
#include "video_mini.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>
#include <tuple>

using namespace aq_video::mini;
namespace fs = std::filesystem;
namespace json = ee_analyzer::json;

static int g_fail = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (!ok_) ++g_fail; std::printf(ok_ ? "  [OK]   " : "  [HIBA] "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static json::Value J(const std::string& s) { json::Value v; json::parse(s, v); return v; }
static const uint8_t* at(const std::vector<uint8_t>& p, int w, double x, double y) { return &p[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4]; }
static bool inside(const Rect& r, const Rect& a) { return r.x >= a.x && r.y >= a.y && r.x + r.w <= a.x + a.w && r.y + r.h <= a.y + a.h; }
static Mask block(const std::string& s, int px) { const int w = static_cast<int>(s.size()) * px / 2; return { w, px, std::vector<uint8_t>(static_cast<size_t>(w * px), 255) }; }

static void buttons() {
    std::printf("1. A gombok helye\n");
    for (const auto& [w, h, s] : { std::tuple{ 390, 166, 1.0 }, { 200, 112, 1.0 }, { 200, 84, 1.0 }, { 112, 200, 1.0 }, { 1120, 630, 2.0 }, { 480, 270, 1.5 } }) {
        const Layout l = layout(w, h, s);
        bool good = true;
        for (size_t i = 0; i < 3; ++i) {
            const auto& b = l.button[i];
            good = good && b.x - b.r >= 0 && b.x + b.r <= w && b.y - b.r >= 0 && b.y + b.r <= l.bar.y && hit(l, b.x, b.y) == static_cast<Button>(i + 1) && hit(l, b.x + b.r * 0.7, b.y + b.r * 0.6) == static_cast<Button>(i + 1);
        }
        CHECK(good && l.bar.y + l.bar.h <= h && hit(l, 1, 1) == Button::Nothing && hit(l, w / 2.0, h - 2) == Button::Nothing, "%d × %d, %.1f-szeres: mind látszik és eltalálható", w, h, s);
    }
    CHECK(edge(400, 200, 1, 200, 100) == kInside && edge(400, 200, 1, 2, 100) == kLeft && edge(400, 200, 1, 398, 198) == (kRight | kBottom) && edge(400, 200, 1, 385, 197) == (kRight | kBottom) && edge(400, 200, 1, 200, 1) == kTop,
          "a szélén és a sarkánál méretez, belül húz");
}

static void picture() {
    std::printf("2. A gombok képe\n");
    const int w = 390, h = 220;
    Look k;
    k.sound = "Hang"; k.play = "Indul"; k.pause = "Megáll"; k.back = "Vissza";
    k.done = 0.4;
    const auto a = draw(w, h, 1, k, block);
    const Layout l = layout(w, h, 1);
    CHECK(a.size() == static_cast<size_t>(w * h * 4), "a méret");
    bool pre = true;
    for (size_t i = 0; i < a.size(); i += 4) pre = pre && a[i] <= a[i + 3] && a[i + 1] <= a[i + 3] && a[i + 2] <= a[i + 3];
    CHECK(pre, "előszorzott: egyik szín sem nagyobb a fedettségnél");
    const uint8_t* corner = at(a, w, 3, 3);
    CHECK(corner[3] > 90 && corner[3] < 140, "a film a gombok mögött is látszik (fedettség %d)", corner[3]);
    const uint8_t* mid = at(a, w, l.button[1].x - 15, l.button[1].y);
    CHECK(mid[2] == 0xFB && mid[1] == 0xBF && mid[0] == 0x24 && mid[3] == 255, "a középső gomb a kiemelőszínnel");
    const uint8_t *early = at(a, w, l.bar.x + l.bar.w * 0.39, l.bar.y + 1), *late = at(a, w, l.bar.x + l.bar.w * 0.42, l.bar.y + 1);
    CHECK(early[3] == 255 && early[2] == 0xFB && late[3] < 255, "a csík a film 40%%-áig telt");
    const auto differs = [&](const Look& o) { return draw(w, h, 1, o, block) != a; };
    Look o = k; o.playing = false; const bool d1 = differs(o);
    o = k; o.muted = true; const bool d2 = differs(o);
    o = k; o.hover = Button::Back; const bool d3 = differs(o);
    CHECK(d1 && d2 && d3 && !differs(k), "a megállított, a némított és a mutatott állás másképp látszik");
    o = k; o.back = std::string(40, 'x');
    CHECK(differs(o) && draw(w, h, 1, o, {}).size() == a.size(), "a túl hosszú felirat kimarad, szövegrajzoló nélkül is van kép");
    CHECK(draw(0, 10, 1, k, block).empty() && !draw(1, 1, 1, k, block).empty(), "szélső méretek");

    Look r;
    r.read(J("{\"muted\":true,\"accent\":\"#7CB0ff\",\"accentInk\":\"piros\",\"labels\":{\"sound\":\"Hang\",\"back\":5}}"));
    CHECK(r.muted && r.accent == 0x7CB0FF && r.accentInk == 0x0F0D0C && r.sound == "Hang" && r.back.empty(), "a lap adatai; a hibás érték kimarad");
    r.read(J("{\"accent\":\"#000000\"}"));
    CHECK(r.muted && r.sound == "Hang" && r.accent == 0, "ami hiányzik, marad");
}

static void where() {
    std::printf("3. Az ablak helye\n");
    const std::vector<Rect> two{ { 0, 0, 1920, 1040 }, { 1920, 0, 2560, 1400 } };
    const Rect a = place({}, two, 1, 16.0 / 9, 1);
    CHECK(inside(a, two[1]) && a.x + a.w == 1920 + 2560 - 24 && a.y + a.h == 1400 - 24 && std::abs(a.w * 9 - a.h * 16) <= 16, "először jobbra lent, az Aqulify kijelzőjén (%d × %d)", a.w, a.h);
    const Rect b = place({ 100, 200, 500 }, two, 1, 2.0, 1);
    CHECK((b == Rect{ 100, 200, 500, 250 }), "a megjegyzett helyen és méretben");
    CHECK(placeOf(b) == (Place{ 100, 200, 500 }), "és ugyanaz jegyezhető meg");
    const Rect c = place({ 3000, 900, 700 }, { two[0] }, 0, 16.0 / 9, 1);
    CHECK(inside(c, two[0]) && c.w == 700, "ha az a kijelző már nincs meg, a megmaradón teljesen látszik");
    const Rect d = place({ 0, 0, 5000 }, two, 0, 0.5, 1);
    CHECK(inside(d, two[0]) || inside(d, two[1]), "a kijelzőnél nem nagyobb (%d × %d)", d.w, d.h);
    const Rect small = place({ 0, 0, 10 }, two, 0, 1.0, 2);
    CHECK(small.w == 400 && place({}, {}, 0, NAN, 1).w > 0, "túl kicsi nem lehet; kijelzőadat nélkül is nyílik");
    const Rect e = refit(a, two, 9.0 / 16);
    CHECK(e.x + e.w == a.x + a.w && e.h == a.w && inside(e, two[1]), "álló filmre váltva a jobb szélén marad");
    CHECK(refit(b, two, 2.0) == b, "azonos aránynál nem mozdul");

    std::random_device rd;
    const fs::path dir = fs::temp_directory_path() / ("aq-mini-" + std::to_string(rd())), file = dir / "uj" / "kisablak.json";
    CHECK(load(file) == Place{} && save(file, { -50, 20, 480 }) && load(file) == (Place{ -50, 20, 480 }), "mentve és visszaolvasva");
    const Rect now{ 0, 0, 400, 225 };   // sima Wayland-ablak: a helyét nem tudja
    CHECK(remember({ 700, 300, 480 }, now, false) == (Place{ 700, 300, 400 }) && remember({ 700, 300, 480 }, now, true) == (Place{ 0, 0, 400 }), "ahol az ablak nem tudja a helyét, a korábbi marad");
    save(file, remember({}, now, false));
    const Place first = load(file);
    const Rect f = place(first, two, 0, 16.0 / 9, 1);
    CHECK(!first.known && first.side == 400 && f.w == 400 && f.x + f.w == 1920 - 24 && f.y + f.h == 1040 - 24, "korábbi hely nélkül csak a méretet jegyzi meg: legközelebb a sarokban nyílik, nem a (0, 0) pontban");
    CHECK(remember(first, now, false) == first, "és ez így is marad");
    std::ofstream(file) << "{\"x\":1e300,\"side\":\"a\"";
    CHECK(load(file) == Place{}, "az elrontott fájl nem számít");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

int main(int argc, char** argv) {
    buttons();
    picture();
    where();
    if (argc > 1) {
        Look k;
        k.sound = k.play = k.pause = k.back = "xx";
        k.done = 0.39;
        for (int n = 0; n < 4; ++n) {
            k.playing = n % 2 == 0;
            k.muted = n >= 2;
            k.hover = static_cast<Button>(n);
            const int w = n == 3 ? 200 : 780, h = n == 3 ? 112 : 332;
            const auto a = draw(w, h, n == 3 ? 1 : 2, k, block);
            std::ofstream f(fs::path(argv[1]) / ("mini-" + std::to_string(n) + ".ppm"), std::ios::binary);
            f << "P6\n" << w << " " << h << "\n255\n";
            for (size_t i = 0; i < a.size(); i += 4)   // középkék film fölött
                for (const auto& [c, back] : { std::pair{ 2, 70 }, { 1, 110 }, { 0, 150 } }) f.put(static_cast<char>(a[i + static_cast<size_t>(c)] + back * (255 - a[i + 3]) / 255));
        }
    }
    std::printf("%s: %d hiba\n", g_fail ? "SIKERTELEN" : "RENDBEN", g_fail);
    return g_fail ? 1 : 0;
}
