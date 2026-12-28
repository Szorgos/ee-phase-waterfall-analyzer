#pragma once
/**
 * @file video_gpu_pick.hpp
 * @brief Melyik videókártya dekódolja és rajzolja a filmet, ha a gépben több van. Tiszta döntés, rendszerhívás nélkül.
 *
 * Szabály: a kijelző kártyája, ha hardveresen dekódolja a filmet, különben az első másik, amelyik igen; akkumulátorról a
 * takarékos kártya áll elöl. Ha egyik sem tudja, a kijelző kártyája rajzol, és a processzor dekódol.
 *
 * A dekódolás és a rajzolás mindig ugyanazon a kártyán van, a kész képet a rendszer viszi át a kijelzőére.
 */
#include <algorithm>
#include <cstddef>
#include <vector>

namespace aq_video {

struct GpuCard {
    bool display = false;    // ezen van a kijelző, amelyen a film látszik
    bool lowPower = false;   // a rendszer szerint a takarékosabb (jellemzően a processzorba épített)
    bool lost = false;       // ennél a filmnél már megszűnt alóla az eszköz
};
struct GpuPick {
    std::size_t card = 0;    // cards.size(), ha nincs egy kártya sem
    bool hardware = false;   // dekódolni is tud
};

/** decodes(i): dekódolja-e az i. kártya a filmet; csak addig kérdezi, amíg kell (egy alvó kártyát nem ébreszt fel fölöslegesen). */
template <class Decodes>
GpuPick pickGpu(const std::vector<GpuCard>& cards, bool battery, Decodes&& decodes) {
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < cards.size(); ++i)
        if (!cards[i].lost) order.push_back(i);
    if (order.empty())   // mindegyik kiesett: a kijelzőé kap még egy esélyt (egy meghajtófrissítés után visszajön)
        for (std::size_t i = 0; i < cards.size(); ++i) order.push_back(i);
    const auto rank = [&](std::size_t i) { return battery && cards[i].lowPower ? 0 : cards[i].display ? 1 : 2; };
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return rank(a) < rank(b); });
    for (const std::size_t i : order)
        if (decodes(i)) return { i, true };
    for (const std::size_t i : order)
        if (cards[i].display) return { i, false };
    return { order.empty() ? cards.size() : order.front(), false };
}

} // namespace aq_video
