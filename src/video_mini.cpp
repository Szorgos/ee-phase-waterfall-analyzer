/**
 * @file video_mini.cpp
 * @brief A videó kisablakának közös része (lásd video_mini.hpp).
 */
#include "video_mini.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <utility>

namespace aq_video::mini {

namespace json = ee_analyzer::json;
namespace {

constexpr uint32_t kDark = 0x0F0D0C, kLight = 0xF4EFE9;   // a felület sötét alapja és szövegszíne
constexpr double kPi = 3.14159265358979323846;

struct Point { double x, y; };
using Line = std::vector<Point>;

/** A jelek a felület ikonjaiból (Lucide, 24 × 24-es rács, 2 egység vastag, kerek végű vonal). */
Line arc(double cx, double cy, double r, double from, double to) {
    Line l;
    for (int i = 0; i <= 12; ++i) {
        const double a = (from + (to - from) * i / 12) * kPi / 180;
        l.push_back({ cx + r * std::cos(a), cy + r * std::sin(a) });
    }
    return l;
}
const Line kSpeaker{ { 11, 4.7 }, { 10.2, 4 }, { 6.4, 7.6 }, { 5.4, 8 }, { 3, 8 }, { 2, 9 }, { 2, 15 }, { 3, 16 }, { 5.4, 16 }, { 6.4, 16.4 }, { 10.2, 20 }, { 11, 19.3 }, { 11, 4.7 } };
std::vector<Line> icon(Button b, const Look& k) {
    if (b == Button::Sound && k.muted) return { kSpeaker, { { 22, 9 }, { 16, 15 } }, { { 16, 9 }, { 22, 15 } } };
    if (b == Button::Sound) return { kSpeaker, arc(12, 12, 5, -36.9, 36.9), arc(13, 12, 9, -45, 45) };
    if (b == Button::Back) return { { { 15, 3 }, { 21, 3 }, { 21, 9 } }, { { 21, 3 }, { 14, 10 } }, { { 3, 21 }, { 10, 14 } }, { { 9, 21 }, { 3, 21 }, { 3, 15 } } };
    if (k.playing) return { { { 5.5, 3.5 }, { 9.5, 3.5 }, { 9.5, 20.5 }, { 5.5, 20.5 }, { 5.5, 3.5 } }, { { 14.5, 3.5 }, { 18.5, 3.5 }, { 18.5, 20.5 }, { 14.5, 20.5 }, { 14.5, 3.5 } } };
    return { { { 5, 5 }, { 6, 3.3 }, { 8, 3.3 }, { 20, 10.3 }, { 21, 12 }, { 20, 13.7 }, { 8, 20.7 }, { 6, 20.7 }, { 5, 19 }, { 5, 5 } } };
}

double toSegment(Point p, Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
    const double t = len > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len, 0.0, 1.0) : 0;
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

struct Canvas {
    int w, h;
    std::vector<uint8_t> px;
    Canvas(int width, int height) : w(width), h(height), px(static_cast<size_t>(width) * static_cast<size_t>(height) * 4) {}
    void put(int x, int y, uint32_t rgb, double alpha) {
        if (x < 0 || y < 0 || x >= w || y >= h || alpha <= 0) return;
        uint8_t* p = &px[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4];
        const double a = std::min(alpha, 1.0);
        const double c[4] = { static_cast<double>(rgb & 255), static_cast<double>(rgb >> 8 & 255), static_cast<double>(rgb >> 16 & 255), 255 };
        for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(std::lround(c[i] * a + p[i] * (1 - a)));
    }
    /** distance(x, y): előjeles távolság az alakzat szélétől, belül negatív; a széle egy képponton simul. */
    template <class F> void fill(double x0, double y0, double x1, double y1, uint32_t rgb, double alpha, F distance) {
        const int xa = std::max(0, static_cast<int>(std::floor(x0)) - 1), xb = std::min(w, static_cast<int>(std::ceil(x1)) + 1);
        const int ya = std::max(0, static_cast<int>(std::floor(y0)) - 1), yb = std::min(h, static_cast<int>(std::ceil(y1)) + 1);
        for (int y = ya; y < yb; ++y)
            for (int x = xa; x < xb; ++x) put(x, y, rgb, alpha * std::clamp(0.5 - distance(x + 0.5, y + 0.5), 0.0, 1.0));
    }
    void circle(double cx, double cy, double r, uint32_t rgb, double alpha) {
        fill(cx - r, cy - r, cx + r, cy + r, rgb, alpha, [=](double x, double y) { return std::hypot(x - cx, y - cy) - r; });
    }
    void box(double x0, double y0, double bw, double bh, double r, uint32_t rgb, double alpha) {
        r = std::min({ r, bw / 2, bh / 2 });
        fill(x0, y0, x0 + bw, y0 + bh, rgb, alpha, [=](double x, double y) {
            const double dx = std::abs(x - x0 - bw / 2) - bw / 2 + r, dy = std::abs(y - y0 - bh / 2) - bh / 2 + r;
            return std::hypot(std::max(dx, 0.0), std::max(dy, 0.0)) + std::min(std::max(dx, dy), 0.0) - r;
        });
    }
    /** A 24-es rácsú jel, középpontja cx, cy, mérete size képpont. */
    void sign(const std::vector<Line>& lines, double cx, double cy, double size, uint32_t rgb) {
        const double k = size / 24;
        fill(cx - size / 2, cy - size / 2, cx + size / 2, cy + size / 2, rgb, 1, [&](double x, double y) {
            const Point p{ (x - cx) / k + 12, (y - cy) / k + 12 };
            double d = 1e9;
            for (const Line& l : lines)
                for (size_t i = 1; i < l.size(); ++i) d = std::min(d, toSegment(p, l[i - 1], l[i]));
            return (d - 1) * k;
        });
    }
};

/** A legnagyobb közös terület; ha sehol sincs közös, a középponthoz legközelebbi. */
size_t areaOf(const Rect& r, const std::vector<Rect>& areas) {
    size_t best = 0;
    double most = -1e18;
    for (size_t i = 0; i < areas.size(); ++i) {
        const Rect& a = areas[i];
        const double ox = std::min(r.x + r.w, a.x + a.w) - std::max(r.x, a.x), oy = std::min(r.y + r.h, a.y + a.h) - std::max(r.y, a.y);
        const double v = ox > 0 && oy > 0 ? ox * oy : -std::hypot(r.x + r.w / 2.0 - a.x - a.w / 2.0, r.y + r.h / 2.0 - a.y - a.h / 2.0);
        if (v > most) { most = v; best = i; }
    }
    return best;
}

/** A hosszabb oldalból és az arányból a méret, úgy, hogy a területen elférjen. */
void size(Rect& r, int side, double ratio, const Rect& area) {
    ratio = std::isfinite(ratio) && ratio > 0 ? std::clamp(ratio, 0.2, 5.0) : 16.0 / 9;
    double w = ratio >= 1 ? side : side * ratio, h = ratio >= 1 ? side / ratio : side;
    if (area.w > 0 && area.h > 0)
        if (const double k = std::min({ 1.0, area.w / w, area.h / h }); k < 1) { w *= k; h *= k; }
    r.w = std::max(1, static_cast<int>(std::lround(w)));
    r.h = std::max(1, static_cast<int>(std::lround(h)));
}

void into(Rect& r, const Rect& a) {
    r.x = std::max(a.x, std::min(r.x, a.x + a.w - r.w));
    r.y = std::max(a.y, std::min(r.y, a.y + a.h - r.h));
}
} // namespace

void Look::read(const json::Value& r) {
    if (const json::Value* m = r.get("muted"); m && m->type == json::Value::Type::Bool) muted = m->b;
    for (const auto& [key, to] : { std::pair{ "accent", &accent }, { "accentInk", &accentInk } })
        if (const json::Value* c = r.get(key)) {
            const std::string s = c->stringOr("");
            if (s.size() == 7 && s[0] == '#' && s.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) *to = static_cast<uint32_t>(std::stoul(s.substr(1), nullptr, 16));
        }
    if (const json::Value* l = r.get("labels"); l && l->type == json::Value::Type::Object)
        for (const auto& [key, to] : { std::pair{ "sound", &sound }, { "play", &play }, { "pause", &pause }, { "back", &back } })
            if (const json::Value* t = l->get(key))
                if (const std::string s = t->stringOr(""); s.size() <= 60) *to = s;
}

Layout layout(int w, int h, double scale) {
    Layout l;
    // a rajzon 390 × 166 egység a kép; ennél kisebb ablakban arányosan kisebb, legfeljebb a feléig
    const double u = l.unit = scale * std::clamp(std::min(w / scale / 300, h / scale / 140), 0.5, 1.0);
    const double cx = w / 2.0;
    l.labels = h >= 120 * u && w >= 200 * u;
    const double cy = h / 2.0 - (l.labels ? 12 * u : 0);
    l.button = { { { cx - 60 * u, cy, 16 * u }, { cx, cy, 20 * u }, { cx + 60 * u, cy, 16 * u } } };
    const int m = static_cast<int>(std::lround(11 * u)), t = std::max(2, static_cast<int>(std::lround(3 * u)));
    l.bar = { m, h - m + static_cast<int>(std::lround(1 * u)) - t, w - 2 * m, t };
    return l;
}

Button hit(const Layout& l, double x, double y) {
    for (size_t i = 0; i < 3; ++i)   // a kör köré még egy kicsi: legalább 40 egységnyi célfelület
        if (std::hypot(x - l.button[i].x, y - l.button[i].y) <= std::max(l.button[i].r + 3 * l.unit, 20 * l.unit)) return static_cast<Button>(i + 1);
    return Button::Nothing;
}

int edge(int w, int h, double scale, double x, double y) {
    const double e = 8 * scale, corner = 20 * scale;
    const bool l = x < e, r = x >= w - e, t = y < e, b = y >= h - e;
    int v = (l ? kLeft : 0) | (r ? kRight : 0) | (t ? kTop : 0) | (b ? kBottom : 0);
    if (!v) return kInside;
    // a sarok a szélen végig hosszabb, hogy könnyű legyen eltalálni
    if (l || r) v |= y < corner ? kTop : y >= h - corner ? kBottom : 0;
    if (t || b) v |= x < corner ? kLeft : x >= w - corner ? kRight : 0;
    return v;
}

std::vector<uint8_t> draw(int w, int h, double scale, const Look& k, const Text& text) {
    if (w < 1 || h < 1) return {};
    Canvas c(w, h);
    const Layout l = layout(w, h, scale);
    const double u = l.unit;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) c.put(x, y, kDark, 0.45);
    const std::string* const names[] = { &k.sound, k.playing ? &k.pause : &k.play, &k.back };
    for (size_t i = 0; i < 3; ++i) {
        const auto b = static_cast<Button>(i + 1);
        const auto& o = l.button[i];
        const bool main = b == Button::Play, over = k.hover == b;
        if (over) c.circle(o.x, o.y, o.r + 2.5 * u, main ? kLight : k.accent, 1);   // a mutatott gomb gyűrűje
        c.circle(o.x, o.y, o.r, main ? k.accent : kDark, main ? 1 : over ? 1 : 0.85);
        c.sign(icon(b, k), o.x, o.y, (main ? 17 : 15) * u, main ? k.accentInk : kLight);
        if (!l.labels || !text || names[i]->empty()) continue;
        const Mask t = text(*names[i], std::max(9, static_cast<int>(std::lround(10 * u))));
        if (t.w < 1 || t.h < 1 || t.a.size() < static_cast<size_t>(t.w) * static_cast<size_t>(t.h)) continue;
        const double room = std::min(58 * u, 2 * std::min(o.x, w - o.x));   // hosszabb szónál inkább nincs felirat, mint egymásra lógó
        const double pw = t.w + 10 * u, ph = t.h + 4 * u, py = o.y + l.button[1].r + 4 * u;
        if (pw > room) continue;
        c.box(o.x - pw / 2, py, pw, ph, 4 * u, kDark, 0.85);
        const int tx = static_cast<int>(std::lround(o.x - t.w / 2.0)), ty = static_cast<int>(std::lround(py + (ph - t.h) / 2));
        for (int y = 0; y < t.h; ++y)
            for (int x = 0; x < t.w; ++x) c.put(tx + x, ty + y, kLight, t.a[static_cast<size_t>(y) * static_cast<size_t>(t.w) + static_cast<size_t>(x)] / 255.0);
    }
    if (k.done >= 0) {
        c.box(l.bar.x, l.bar.y, l.bar.w, l.bar.h, l.bar.h, kLight, 0.35);
        if (const double f = l.bar.w * std::min(k.done, 1.0); f >= 1) c.box(l.bar.x, l.bar.y, f, l.bar.h, l.bar.h, k.accent, 1);
    }
    return std::move(c.px);
}

Place load(const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    std::string s;
    for (char ch; s.size() < 4096 && f.get(ch);) s += ch;
    json::Value v;
    if (!json::parse(s, v) || v.type != json::Value::Type::Object) return {};
    const auto n = [&](const char* k) { const json::Value* x = v.get(k); const double d = x ? x->numberOr(0) : 0; return std::isfinite(d) && std::abs(d) <= 100000 ? static_cast<int>(d) : 0; };
    const Place p{ n("x"), n("y"), n("side"), v.get("x") && v.get("y") };
    return p.side > 0 ? p : Place{};
}

bool save(const std::filesystem::path& file, const Place& p) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f << "{";
    if (p.known) f << "\"x\":" << p.x << ",\"y\":" << p.y << ",";
    f << "\"side\":" << p.side << "}\n";
    return static_cast<bool>(f.flush());
}

Rect place(const Place& saved, const std::vector<Rect>& areas, size_t here, double ratio, double scale) {
    const int least = static_cast<int>(std::lround(kMinSide * scale));
    Rect r{ saved.x, saved.y, 0, 0 };
    if (areas.empty()) { size(r, std::max(least, saved.side ? saved.side : 2 * least), ratio, {}); return r; }
    if (saved.side <= 0 || !saved.known) {
        const Rect& a = areas[std::min(here, areas.size() - 1)];
        const int gap = static_cast<int>(std::lround(24 * scale));
        size(r, saved.side > 0 ? std::max(least, saved.side) : std::clamp(static_cast<int>(a.w * 0.24), static_cast<int>(320 * scale), static_cast<int>(560 * scale)), ratio, a);
        r.x = a.x + a.w - r.w - gap;
        r.y = a.y + a.h - r.h - gap;
        into(r, a);
        return r;
    }
    size(r, std::max(least, saved.side), ratio, {});
    const Rect& a = areas[areaOf(r, areas)];
    size(r, std::max(least, saved.side), ratio, a);
    into(r, a);
    return r;
}

Rect refit(const Rect& now, const std::vector<Rect>& areas, double ratio) {
    Rect r = now;
    if (areas.empty()) { size(r, std::max(now.w, now.h), ratio, {}); return r; }
    const Rect& a = areas[areaOf(now, areas)];
    size(r, std::max(now.w, now.h), ratio, a);
    if (now.x + now.w / 2 > a.x + a.w / 2) r.x = now.x + now.w - r.w;
    if (now.y + now.h / 2 > a.y + a.h / 2) r.y = now.y + now.h - r.h;
    into(r, a);
    return r;
}

} // namespace aq_video::mini
