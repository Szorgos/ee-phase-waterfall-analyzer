/**
 * @file film_library.cpp
 * @brief A zenetár filmjei egyben, sorozatokba rendezve (lásd film_library.hpp).
 */
#include "film_library.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <tuple>

#include "film_series.hpp"
#include "media_session.hpp"
#include "natural_order.hpp"

namespace ee_analyzer::library {
namespace {

std::string q(const std::string& v) { return "\"" + media::jsonEscape(v) + "\""; }

std::string num(const char* key, double v) {
    char b[64];
    std::snprintf(b, sizeof(b), ",\"%s\":%.3f", key, v);
    return b;
}

/** Kétjegyű számmal és szóközzel kezdődő cím. */
bool numbered(const std::string& t) {
    const auto digit = [&](size_t i) { return i < t.size() && t[i] >= '0' && t[i] <= '9'; };
    return digit(0) && digit(1) && t.size() > 2 && t[2] == ' ';
}

/** Az évadmappa száma („1. évad”, „Season 2”, „S03”); -1: nem csak évad. A felismerő ugyanaz, mint a fájlneveké. */
int seasonOf(const std::string& folder) {
    player::Episode e;
    if (player::parseEpisode(folder + " 01", e) && e.season >= 0 && e.series.empty()) return e.season;
    if (player::parseEpisode(folder + "E01", e) && e.season >= 0 && e.series.empty()) return e.season;
    return -1;
}

} // namespace

FilmGroups groupFilms(const Index& idx) {
    struct Part { size_t film; player::Episode e; };
    FilmGroups g;
    g.place.resize(idx.videos.size());
    g.folder.resize(idx.videos.size());
    // a sorozat mappája, a neve és a felismerés módja szerint: a puszta sorszámos nevek nem keverednek az S01E02 alakúakkal
    std::map<std::tuple<size_t, std::string, bool>, std::vector<Part>> found;
    for (size_t f = 0; f < idx.folders.size(); ++f) {
        const Folder& fo = idx.folders[f];
        if (fo.videos.empty()) continue;
        const int season = seasonOf(fo.name);
        const auto up = season >= 0 ? idx.folderById.find(fo.parentId) : idx.folderById.end();
        const size_t home = up != idx.folderById.end() ? up->second : f;
        // „01 Cím” … „09 Cím” mellett a „10 Cím” is rész: magában nézve lehetne egy cím eleje is
        const bool padded = std::any_of(fo.videos.begin(), fo.videos.end(), [&](size_t v) { return player::paddedNumber(idx.videos[v].title); });
        for (size_t v : fo.videos) {
            g.folder[v] = fo.id;
            player::Episode e;
            const std::string& title = idx.videos[v].title;
            if (!player::parseEpisode(title, e) && !(padded && numbered(title) && player::parseEpisode("0" + title, e))) continue;
            if (e.season < 0 && season >= 0) e.season = season;
            found[{ home, e.series, e.bare }].push_back({ v, e });
        }
    }
    for (auto& [key, parts] : found) {
        if (parts.size() < 2) continue;
        std::stable_sort(parts.begin(), parts.end(), [&](const Part& a, const Part& b) {
            if (std::tie(a.e.season, a.e.first) != std::tie(b.e.season, b.e.first)) return std::tie(a.e.season, a.e.first) < std::tie(b.e.season, b.e.first);
            return naturalLess(idx.videos[a.film].title, idx.videos[b.film].title);
        });
        if (std::get<2>(key)) {
            bool follows = false, years = true;
            int year = 0;
            for (size_t i = 0; i < parts.size(); ++i) {
                follows = follows || (i && parts[i].e.season == parts[i - 1].e.season && parts[i].e.first == parts[i - 1].e.last + 1);
                if (parts[i].e.year) { years = years && (!year || year == parts[i].e.year); year = parts[i].e.year; }
            }
            if (!follows || !years) continue;
        }
        FilmSeries s;
        s.folderId = idx.folders[std::get<0>(key)].id;
        s.id = "s" + media::hashId(s.folderId + "|" + std::get<1>(key) + (std::get<2>(key) ? "|1" : "|0"));
        s.name = parts[0].e.name.empty() ? idx.folders[std::get<0>(key)].name : parts[0].e.name;
        for (const Part& p : parts) {
            s.films.push_back(p.film);
            g.place[p.film] = { static_cast<int>(g.list.size()), std::max(0, p.e.season), std::max(0, p.e.first) };
        }
        g.list.push_back(std::move(s));
    }
    // név szerint; a helyek a rendezett listára mutatnak
    std::vector<size_t> order(g.list.size()), at(g.list.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return naturalLess(g.list[a].name, g.list[b].name); });
    std::vector<FilmSeries> sorted;
    for (size_t i = 0; i < order.size(); ++i) { at[order[i]] = i; sorted.push_back(std::move(g.list[order[i]])); }
    g.list = std::move(sorted);
    for (auto& p : g.place) if (p.series >= 0) p.series = static_cast<int>(at[static_cast<size_t>(p.series)]);
    return g;
}

std::shared_ptr<const FilmGroups> FilmLibrary::groups(const std::shared_ptr<const Index>& idx) {
    std::lock_guard<std::mutex> lk(m_);
    if (for_ != idx) {
        groups_ = std::make_shared<FilmGroups>(groupFilms(*idx));
        for_ = idx;
    }
    return groups_;
}

std::string FilmLibrary::json(size_t offset, size_t limit) {
    const auto idx = lib_.snapshot();
    const auto g = groups(idx);
    const uint64_t rev = this->rev();   // előbb a szám, utána az adat: a közben jött változás új kérést ér
    const FilmInfos files = lib_.films();
    const auto states = videos_.states();
    const auto state = [&](size_t v) { const auto it = states.find(idx->videos[v].id); return it == states.end() ? player::VideoStore::State{} : it->second; };
    limit = std::clamp<size_t>(limit, 1, kMaxPage);
    std::string s = "{\"type\":\"library_films\",\"rev\":" + std::to_string(rev) + ",\"scanning\":" + (lib_.scanning() ? "true" : "false") +
                    ",\"offset\":" + std::to_string(offset) + ",\"total\":" + std::to_string(idx->videos.size()) + ",\"items\":[";
    for (size_t i = offset, n = 0; i < idx->videos.size() && n < limit; ++i, ++n) {
        const Video& v = idx->videos[i];
        const auto st = state(i);
        const auto file = files.find(v.path);
        const FilmGroups::Place& p = g->place[i];
        s += (n ? ",{\"id\":" : "{\"id\":") + q(v.id) + ",\"title\":" + q(v.title) + ",\"folder\":" + q(g->folder[i]) +
             ",\"added\":" + std::to_string(file == files.end() ? 0 : file->second.mtime) +
             num("duration", st.duration > 0.0 || file == files.end() ? st.duration : file->second.duration) + num("position", st.position) +
             ",\"watched\":" + (st.watched ? "true" : "false");
        if (st.rank) s += ",\"recent\":" + std::to_string(st.rank);
        if (p.series >= 0)
            s += ",\"series\":" + q(g->list[static_cast<size_t>(p.series)].id) + ",\"season\":" + std::to_string(p.season) + ",\"episode\":" + std::to_string(p.episode);
        s += "}";
    }
    s += "]";
    if (offset == 0) {
        s += ",\"folders\":[";
        bool first = true;
        for (const Folder& f : idx->folders) {
            if (!f.totalVideos) continue;
            s += (first ? "{\"id\":" : ",{\"id\":") + q(f.id) + ",\"name\":" + q(f.name) + ",\"parent\":" + q(f.parentId) + "}";
            first = false;
        }
        s += "],\"series\":[";
        for (size_t i = 0; i < g->list.size(); ++i) {
            const FilmSeries& se = g->list[i];
            std::vector<std::pair<int, size_t>> seasons;
            size_t watched = 0, lastSeen = SIZE_MAX, going = SIZE_MAX, goingRank = SIZE_MAX;
            int64_t lastWhen = 0;
            std::vector<char> seen;
            for (size_t k = 0; k < se.films.size(); ++k) {
                const auto st = state(se.films[k]);
                const int season = g->place[se.films[k]].season;
                if (seasons.empty() || seasons.back().first != season) seasons.push_back({ season, 0 });
                ++seasons.back().second;
                seen.push_back(st.watched != 0);
                if (st.watched) { ++watched; if (st.watched >= lastWhen) { lastWhen = st.watched; lastSeen = k; } }
                if (st.position > 0.0 && st.rank && st.rank < goingRank) { goingRank = st.rank; going = k; }
            }
            // a félbehagyott rész, vagy a legutóbb megnézett utáni első még nem látott, vagy (ha azok elfogytak) az első nem látott
            size_t next = going;
            for (size_t k = lastSeen == SIZE_MAX ? 0 : lastSeen + 1; next == SIZE_MAX && k < seen.size(); ++k) if (!seen[k]) next = k;
            for (size_t k = 0; next == SIZE_MAX && k < seen.size(); ++k) if (!seen[k]) next = k;
            s += (i ? ",{\"id\":" : "{\"id\":") + q(se.id) + ",\"name\":" + q(se.name) + ",\"folder\":" + q(se.folderId) + ",\"count\":" + std::to_string(se.films.size()) +
                 ",\"watched\":" + std::to_string(watched) + (next != SIZE_MAX ? ",\"next\":" + q(idx->videos[se.films[next]].id) : "") + ",\"seasons\":[";
            for (size_t k = 0; k < seasons.size(); ++k)
                s += (k ? ",{\"season\":" : "{\"season\":") + std::to_string(seasons[k].first) + ",\"count\":" + std::to_string(seasons[k].second) + "}";
            s += "]}";
        }
        s += "]";
    }
    return s + "}";
}

} // namespace ee_analyzer::library
