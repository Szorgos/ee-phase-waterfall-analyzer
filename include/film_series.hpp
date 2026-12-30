#pragma once
/**
 * @file film_series.hpp
 * @brief Két film a fájlneve alapján ugyanannak a sorozatnak egymás utáni része-e.
 */
#include <string>

namespace ee_analyzer::player {

/** Egy film a fájlneve szerint sorozat része. */
struct Episode {
    std::string series;           // összevetéshez: kisbetűs, elválasztók nélkül; üres, ha a sorszám elöl áll
    std::string name;             // megjelenítéshez: ugyanaz eredeti írásmóddal
    int season = -1;              // -1: a névben nincs évad
    int first = -1, last = -1;    // S01E02E03: 2 és 3
    int year = 0;                 // csak a bare esetben
    bool bare = false;            // csak egy szám a név végén vagy az elején: magában lehet külön film is
};

/**
 * A rész adatai a fájlnévből (kiterjesztés nélkül). Felismert alakok: S01E02, S01E02E03, 1x02, „1. évad 2. rész”, „2. rész”, „Part 2”, „Ep02”, sorszám a
 * név végén vagy az elején. Az évszám és a felbontás nem sorszám. false: nincs benne sorszám.
 */
bool parseEpisode(const std::string& name, Episode& out);

/** Kétjegyű sorszámmal kezdődik-e a név, vezető nullával („09 Cím”): ahol ilyen van, ott a „10 Cím” is sorszám, a „12 dühös ember” viszont máshol nem. */
bool paddedNumber(const std::string& name);

/**
 * Igaz, ha a next közvetlenül a prev után következő rész; évadváltásnál az új évad első része. Ha csak sorszám van, de az évszámok eltérnek, az külön film.
 * Kimaradt résznél hamis. Bizonytalan esetben is: akkor a film a végén megáll. padded: a mappában van vezető nullás sorszám (paddedNumber).
 */
bool seriesFollows(const std::string& prev, const std::string& next, bool padded = false);
/** Ugyanannak a sorozatnak két része-e, bármilyen sorrendben (az évad is lehet más). Üres sorozatnévnél csak egy mappán belül mond valamit. */
bool sameSeries(const std::string& a, const std::string& b, bool padded = false);

} // namespace ee_analyzer::player
