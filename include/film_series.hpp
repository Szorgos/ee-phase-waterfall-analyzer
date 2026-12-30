#pragma once
/**
 * @file film_series.hpp
 * @brief Két film a fájlneve alapján ugyanannak a sorozatnak egymás utáni része-e.
 */
#include <string>

namespace ee_analyzer::player {

/**
 * Igaz, ha a next közvetlenül a prev után következő rész (a nevek kiterjesztés nélkül). Felismert alakok: S01E02, S01E02E03, 1x02, „1. évad 2. rész”,
 * „2. rész”, „Part 2”, „Ep02”, sorszám a név végén vagy az elején. Évadváltásnál az új évad első része. Az évszám és a felbontás nem sorszám; ha csak
 * sorszám van, de az évszámok eltérnek, az külön film. Kimaradt résznél hamis. Bizonytalan esetben is: akkor a film a végén megáll.
 */
bool seriesFollows(const std::string& prev, const std::string& next);
/** Ugyanannak a sorozatnak két része-e, bármilyen sorrendben (az évad is lehet más). */
bool sameSeries(const std::string& a, const std::string& b);

} // namespace ee_analyzer::player
