/**
 * @file video_mini.hpp
 * @brief A videó kisablakának közös része: a három gomb képe és helye, meg az ablak megjegyzett helye és mérete.
 *
 * Az ablakot minden rendszer maga nyitja (Film::Host::setMini), és a draw() képét teszi a film fölé, amíg az egér rajta van.
 * Itt nincs szál, ablak és betűkészlet: a feliratot a rendszer rajzolja (Text), a szövegét a lap adja (Look::read).
 */
#pragma once

#include "mini_json.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace aq_video::mini {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Rect&) const = default;
};

enum class Button { Nothing, Sound, Play, Back };

/** Egy sor szöveg fedettsége (0…255), soronként w bájt. */
struct Mask {
    int w = 0, h = 0;
    std::vector<uint8_t> a;
};
using Text = std::function<Mask(const std::string& utf8, int pixelSize)>;

struct Look {
    bool playing = true, muted = false;
    double done = 0;              // a film hányadánál jár (0…1); negatív: nem ismert, nincs csík
    Button hover = Button::Nothing;
    uint32_t accent = 0xFBBF24, accentInk = 0x0F0D0C;   // 0xRRGGBB; a téma kiemelőszíne és a rajta lévő jel színe
    std::string sound, play, pause, back;               // üres: felirat nélkül
    bool operator==(const Look&) const = default;
    /** A lap "mini" hívása: muted, accent, accentInk ("#RRGGBB"), labels {sound, play, pause, back}. Ami hiányzik, marad. */
    void read(const ee_analyzer::json::Value& request);
};

/** Mi hol van az ablakban, képpontban; scale: hány képpont a felület egy egysége. */
struct Layout {
    struct Circle { double x = 0, y = 0, r = 0; };
    std::array<Circle, 3> button;   // Hang, Lejátszás / Szünet, Vissza
    bool labels = false;            // elfér-e a felirat
    Rect bar;
    double unit = 1;                // a rajz egysége: kis ablakban kisebb a scale-nél
};
Layout layout(int w, int h, double scale);
Button hit(const Layout& l, double x, double y);

/** A kép alól-felül fekvő teljes réteg: BGRA, előszorzott, w × h × 4 bájt. */
std::vector<uint8_t> draw(int w, int h, double scale, const Look& look, const Text& text);

/** Az ablak szélének melyik részén van az egér: ott méretez, máshol húzza az ablakot. */
enum Edge { kInside = 0, kLeft = 1, kRight = 2, kTop = 4, kBottom = 8 };
int edge(int w, int h, double scale, double x, double y);

constexpr int kMinSide = 200;   // a hosszabb oldal legalább ennyi egység

/** A megjegyzett hely: a bal felső sarok és a hosszabb oldal; side = 0: még nincs. known: hamis, ha csak a méret ismert. */
struct Place {
    int x = 0, y = 0, side = 0;
    bool known = true;
    bool operator==(const Place&) const = default;
};
Place load(const std::filesystem::path& file);
bool save(const std::filesystem::path& file, const Place& p);
inline Place placeOf(const Rect& r) { return { r.x, r.y, r.w > r.h ? r.w : r.h }; }
/** Amit bezáráskor mentünk. Ha az ablak nem tudja, hol van (Wayland), a korábban megjegyzett hely marad, új csak a méret. */
inline Place remember(const Place& was, const Rect& now, bool knowsPlace) {
    Place p = placeOf(now);
    if (!knowsPlace) { p.x = was.x; p.y = was.y; p.known = was.side > 0 && was.known; }
    return p;
}

/**
 * Hol nyíljon az ablak. areas: a kijelzők szabad területe, here: amelyiken az Aqulify van; ratio: a kép oldalaránya.
 * Megjegyzett hely nélkül a jobb alsó sarokban (ha a méret ismert, akkorában); ha a megjegyzett hely kijelzője már nincs meg, a legközelebbin, teljesen látszva.
 */
Rect place(const Place& saved, const std::vector<Rect>& areas, size_t here, double ratio, double scale);

/** Más arányú film jött: a hosszabb oldal marad, és a kijelző közelebbi sarka felőli sarok helyben marad. */
Rect refit(const Rect& now, const std::vector<Rect>& areas, double ratio);

} // namespace aq_video::mini
