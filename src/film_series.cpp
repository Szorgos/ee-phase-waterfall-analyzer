#include "film_series.hpp"

#include <algorithm>
#include <initializer_list>
#include <vector>

namespace ee_analyzer::player {
namespace {

struct Part {
    std::string series;                 // a sorszám előtti rész, kisbetűvel, elválasztók nélkül
    int season = -1, first = -1, last = -1;
    int year = 0;
    bool bare = false;                  // csak egy szám a név végén vagy az elején
};

bool digit(char c) { return c >= '0' && c <= '9'; }

/** Szavakra bontás: betű, szám és ékezetes betű; kisbetűsen (a magyar és a nyugati ékezetesek is). */
std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> v(1);
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]), n = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        if (c == 0xE2 && n == 0x80) { i += 2; if (!v.back().empty()) v.emplace_back(); continue; }   // gondolatjel, idézőjel
        if (c == 0xC3 && n >= 0x80 && n <= 0x9E && n != 0x97) { v.back() += { s[i], static_cast<char>(n + 0x20) }; ++i; }   // À–Þ
        else if (c == 0xC5 && (n == 0x90 || n == 0xB0)) { v.back() += { s[i], static_cast<char>(n + 1) }; ++i; }            // Ő, Ű
        else if (c >= 'A' && c <= 'Z') v.back() += static_cast<char>(c + 32);
        else if (c >= 0x80 || digit(s[i]) || (c >= 'a' && c <= 'z')) v.back() += s[i];
        else if (!v.back().empty()) v.emplace_back();
    }
    if (v.back().empty()) v.pop_back();
    return v;
}

/** Szám a w szó i. helyén, legfeljebb max jegyű; az i mögé lép. -1: nincs, vagy hosszabb. */
int number(const std::string& w, size_t& i, size_t max) {
    size_t e = i;
    while (e < w.size() && digit(w[e])) ++e;
    if (e == i || e - i > max) return -1;
    const int n = std::stoi(w.substr(i, e - i));
    i = e;
    return n;
}
/** Az egész szó egy legfeljebb háromjegyű szám. */
int plain(const std::string& w) {
    size_t i = 0;
    const int n = number(w, i, 3);
    return i == w.size() ? n : -1;
}
bool any(const std::string& w, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* x) { return w == x; }); }
bool after(const std::string& w) { return any(w, { "rész", "resz", "epizód", "epizod" }); }   // „2. rész”
bool before(const std::string& w) {                                                          // „Part 2”
    return any(w, { "part", "pt", "ep", "e", "episode", "épisode", "episodio", "episódio", "parte", "partie", "teil", "folge", "cd", "disc" });
}
bool season(const std::string& w) { return any(w, { "season", "staffel", "saison", "temporada", "stagione" }); }

/** S01E02, S01E02E03, 1x02 egy szóban. */
bool code(const std::string& w, Part& p) {
    size_t i = w[0] == 's' ? 1 : 0;
    const char mid = i ? 'e' : 'x';
    p.season = number(w, i, 2);
    if (p.season < 0 || i >= w.size() || w[i] != mid) return false;
    const size_t from = ++i;
    p.first = p.last = number(w, i, 3);
    if (p.first < 0 || (mid == 'x' && i - from < 2)) return false;   // az 1x2 inkább méret
    while (i < w.size() && w[i] == 'e') { ++i; if (const int n = number(w, i, 3); n >= 0) p.last = n; else return false; }
    return i == w.size();
}

/** Rész sorszáma az i. szónál: „2 rész”, „part 2”, „ep02”; -1: nincs. */
int partAt(const std::vector<std::string>& w, size_t i) {
    if (const int n = plain(w[i]); n >= 0) return i + 1 < w.size() && after(w[i + 1]) ? n : -1;
    size_t d = 0;
    while (d < w[i].size() && !digit(w[i][d])) ++d;
    if (d == w[i].size()) return i + 1 < w.size() && before(w[i]) ? plain(w[i + 1]) : -1;
    return before(w[i].substr(0, d)) ? plain(w[i].substr(d)) : -1;
}

int yearOf(const std::string& w) {
    size_t i = 0;
    const int n = w.size() == 4 ? number(w, i, 4) : -1;
    return i == 4 && n >= 1900 && n < 2100 ? n : 0;
}
/** Innen a kiadás adatai jönnek (év, felbontás, forrás, kódolás): ami utánuk áll, nem a film neve. */
bool technical(const std::string& w) {
    size_t i = 0;
    const int n = number(w, i, 4);
    if (n >= 240 && i + 1 == w.size() && (w[i] == 'p' || w[i] == 'i')) return true;
    return yearOf(w) || any(w, { "4k", "uhd", "hdr", "bluray", "bdrip", "brrip", "web", "webrip", "webdl", "hdtv", "dvdrip", "x264", "x265", "h264", "h265", "hevc", "xvid" });
}

std::string join(const std::vector<std::string>& w, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; ++i) s += (i ? " " : "") + w[i];
    return s;
}

bool parse(const std::string& name, Part& p) {
    const std::vector<std::string> w = words(name);
    const auto at = [&](size_t i, int first) { p.series = join(w, i); p.first = p.last = first; return true; };
    for (size_t i = 0; i < w.size(); ++i) {
        if (code(w[i], p)) { p.series = join(w, i); return true; }
        // S01 E02: két szóban
        if (size_t a = 1, b = 1; w[i][0] == 's' && i + 1 < w.size() && w[i + 1][0] == 'e') {
            const int s = number(w[i], a, 2), e = number(w[i + 1], b, 3);
            if (s >= 0 && e >= 0 && a == w[i].size() && b == w[i + 1].size()) { p.season = s; return at(i, e); }
        }
    }
    p.season = -1;
    for (size_t i = 0; i + 1 < w.size(); ++i) {   // „1. évad 2. rész”, „Season 1 Episode 2”, „1. évad 02”
        const bool number1 = plain(w[i]) >= 0 && any(w[i + 1], { "évad", "evad" });
        if (!number1 && !(season(w[i]) && plain(w[i + 1]) >= 0)) continue;
        for (size_t k = i + 2; k < w.size(); ++k)
            if (const int n = partAt(w, k) >= 0 ? partAt(w, k) : k == i + 2 ? plain(w[k]) : -1; n >= 0) { p.season = plain(w[number1 ? i : i + 1]); return at(i, n); }
    }
    for (size_t i = 0; i < w.size(); ++i)
        if (const int n = partAt(w, i); n >= 0) return at(i, n);

    size_t end = w.empty() ? 0 : 1;
    while (end < w.size() && !technical(w[end])) ++end;
    for (size_t i = end; i < w.size() && !p.year; ++i) p.year = yearOf(w[i]);
    if (end == 0) return false;
    p.bare = true;
    if (const int n = plain(w[0]); n >= 0 && end > 1) {
        // elöl álló sorszám: „01 Cím”, „1. Cím”, „1 - Cím”; a „12 dühös ember” szám a címben
        size_t i = name.find_first_of("0123456789"), e = name.find_first_not_of("0123456789", i);
        if (e != std::string::npos && name[e] == ' ') ++e;
        if (w[0][0] == '0' || (e != std::string::npos && (std::string(".)-_").find(name[e]) != std::string::npos || name.compare(e, 2, "\xE2\x80") == 0))) return at(0, n);
    }
    if (const int n = plain(w[end - 1]); n >= 0) return at(end - 1, n);
    return false;
}

bool together(const std::string& x, const std::string& y, Part& a, Part& b) {
    return parse(x, a) && parse(y, b) && a.series == b.series && (a.season < 0) == (b.season < 0) && a.bare == b.bare &&
           !(a.bare && a.year && b.year && a.year != b.year);
}

} // namespace

bool sameSeries(const std::string& x, const std::string& y) {
    Part a, b;
    return together(x, y, a, b);
}

bool seriesFollows(const std::string& prev, const std::string& next) {
    Part a, b;
    if (!together(prev, next, a, b)) return false;
    if (a.season != b.season) return b.season == a.season + 1 && b.first <= 1;
    return b.first == a.last + 1;
}

} // namespace ee_analyzer::player
