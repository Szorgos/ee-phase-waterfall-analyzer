#pragma once
/**
 * @file film_library.hpp
 * @brief A zenetár filmjei egyben: a „Filmek” fül adatai, sorozatokba rendezve.
 *
 * A részeket a film_series.hpp ismeri fel a fájlnévből; itt a csoportosítás történik:
 * - egy sorozat részei egy mappában vannak, vagy ugyanannak a mappának az évadmappáiban („1. évad”, „Season 2”, „S03”);
 * - ha a név csak egy számot tartalmaz, az akkor sorozat, ha van két egymás utáni rész, és az évszámok nem mondanak ellent;
 * - egyetlen rész nem sorozat.
 */
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "music_library.hpp"
#include "video_controller.hpp"

namespace ee_analyzer::library {

struct FilmSeries {
    std::string id, name, folderId;      // folderId: a sorozat mappája (az évadmappák fölött)
    std::vector<size_t> films;           // az Index::videos indexei, évad és rész szerint
};

struct FilmGroups {
    struct Place { int series = -1, season = 0, episode = 0; };   // series: a list indexe; season 0: nincs a névben
    std::vector<Place> place;            // az Index::videos szerint
    std::vector<std::string> folder;     // a film mappájának azonosítója, ugyanúgy
    std::vector<FilmSeries> list;        // név szerint
};

/** A filmek sorozatai egy indexben. */
FilmGroups groupFilms(const Index& idx);

/** A „library_films” és a „library_films_watched” üzenet válasza. Bármely szálról hívható. */
class FilmLibrary {
public:
    static constexpr size_t kMaxPage = 2000;
    FilmLibrary(const MusicLibrary& lib, player::VideoStore& videos) : lib_(lib), videos_(videos) {}
    /** Egy lap; a mappák és a sorozatok az elsőn jönnek. */
    std::string json(size_t offset, size_t limit);
    /** Változásszámláló az állapotüzenetbe. */
    uint64_t rev() const { return lib_.filmsRev() + videos_.filmsRev(); }

private:
    std::shared_ptr<const FilmGroups> groups(const std::shared_ptr<const Index>& idx);

    const MusicLibrary& lib_;
    player::VideoStore& videos_;
    std::mutex m_;
    std::shared_ptr<const Index> for_;             // ehhez az indexhez készült
    std::shared_ptr<const FilmGroups> groups_;
};

} // namespace ee_analyzer::library
