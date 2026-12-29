#pragma once
/**
 * @file wizard_layout.hpp
 * @brief A telepítő varázslóablakának méretezése: az ablak mindig férjen el a képernyő munkaterületén.
 *
 * A varázsló rögzített elrendezésű (tervezési egységekben megadott helyek, a rendszer nagyításával szorozva). Nagy
 * nagyításnál és kis képernyőn az így kapott ablak magasabb lehet a munkaterületnél (a tálca fölötti résznél):
 * ilyenkor a gombsor a tálca alá kerülne. Ezért ha az ablak nem fér el, az egész elrendezést (a betűkkel együtt)
 * arányosan kisebb nagyítással rajzoljuk ki. Teszt: src/test_cable_setup.cpp.
 */
#include <algorithm>

namespace aether_setup::layout {

/** Ennél kisebb nagyításra nem megyünk le (a 96 a 100%): az alatt a szöveg már olvashatatlan volna. */
inline constexpr int kMinDpi = 60;

/** A videós oldal: a bevezető alatti sorok helye kétsoros bevezetővel; ha a szöveg hosszabb, ennyivel lejjebb csúsznak. */
inline constexpr int kVideoTextY = 144, kVideoTextH = 40, kVideoW = 564, kVideoRadioH = 24, kVideoInfoX = 46, kVideoInfoW = 546, kVideoInfoH = 20,
                     kVideoHaveW = 460, kVideoNoteY = 352;
/** A záró oldal szövegének magassága. */
inline constexpr int kFinishTextW = 560;

/** Tervezési egység képpontban az adott nagyításnál (ugyanaz a kerekítés, mint a MulDiv-é, nem negatív értékekre). */
inline int scaled(int units, int dpi) { return static_cast<int>((static_cast<long long>(units) * dpi + 48) / 96); }

/**
 * A legnagyobb nagyítás (legfeljebb a mostani), amellyel a designW × designH egységnyi ügyfélterületű ablak a
 * kerettel együtt (ncW, ncH képpont: címsor és szegély, ez nem skálázódik) elfér az availW × availH képpontos
 * munkaterületen. Ha a mostanival is elfér, azt adja vissza változatlanul.
 */
inline int fitDpi(int dpi, int designW, int designH, int ncW, int ncH, int availW, int availH) {
    if (dpi <= 0 || designW <= 0 || designH <= 0 || availW <= 0 || availH <= 0) return dpi;
    int d = dpi;
    while (d > kMinDpi && (scaled(designW, d) + ncW > availW || scaled(designH, d) + ncH > availH)) --d;
    return d;
}

/** Az ablak bal felső sarka úgy, hogy a munkaterület közepére kerüljön, de soha ne lógjon ki fölül vagy balra. */
inline int centered(int areaStart, int areaSize, int windowSize) { return areaStart + std::max(0, (areaSize - windowSize) / 2); }

} // namespace aether_setup::layout
