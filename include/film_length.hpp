#pragma once
/**
 * @file film_length.hpp
 * @brief Egy film hossza a fájl fejlécéből, lejátszókönyvtár nélkül.
 */
#include <istream>
#include <string>

namespace ee_analyzer::player {

/**
 * A film hossza másodpercben; 0: nem állapítható meg. Matroska / WebM, MP4 / MOV / 3GP és AVI; a többi formátum hossza az első lejátszáskor
 * derül ki. Csak a fejlécet olvassa (néhány kB, legfeljebb kb. 3 MB), de hálózati meghajtónál így is lassú lehet. Sérült fájlnál 0, a méreteknek nem hisz.
 */
double filmLength(const std::string& path);
/** Ugyanez egy megnyitott adatfolyamból (tesztek). */
double filmLength(std::istream& in);

} // namespace ee_analyzer::player
