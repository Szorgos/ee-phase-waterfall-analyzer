#pragma once
/**
 * @file film_folder.hpp
 * @brief Egy film mappája: a mellette lévő filmek, természetes sorrendben.
 */
#include <atomic>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace ee_analyzer::player {

/** A count elemű listából legfeljebb max elem [első, utolsó utáni), az at mindig benne van: negyedrészt az előzők, a többi a következők. */
inline std::pair<size_t, size_t> windowAround(size_t count, size_t at, size_t max) {
    if (count <= max) return { 0, count };
    const size_t before = max / 4, first = at > before ? at - before : 0;
    return first + max <= count ? std::pair{ first, first + max } : std::pair{ count - max, count };
}

struct FilmFolder {
    std::vector<std::string> paths;   // a kért film is köztük van; üres: a mappa nem olvasható, vagy a film nincs benne
    size_t at = 0;                    // a kért film helye
};

/**
 * A film mappájának filmjei (almappák és rejtett fájlok nélkül), legfeljebb max. Az útvonalak eleje betűre a kért filmé, így az azonosítójuk
 * ugyanaz, mint külön megnyitva. A lemezt olvassa: hálózati meghajtónál lassú lehet, ezért a híd szálán ne hívd. cancel:
 * igazra váltva két elem között abbahagyja, és üreset ad.
 */
FilmFolder filmFolder(const std::string& path, size_t max, const std::atomic<bool>& cancel);

} // namespace ee_analyzer::player
