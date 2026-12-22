#pragma once
/**
 * @file eqapo_source.hpp
 * @brief Honnan és melyik Equalizer APO telepítőt tölti le a telepítőnk (külön fájlban, hogy a teszt is lássa).
 *
 * A letöltött telepítő rendszergazdai jogon indul, ezért csak akkor indul el, ha pontosan a rögzített fájl
 * (kEqApoPin; lásd verified_fetch.hpp). Teszt: src/test_verified_fetch.cpp, 7. szakasz.
 */
#include "verified_fetch.hpp"

namespace aether_setup {

// Mindkét cím a rögzített 1.4.2-es fájlra mutat (a „latest” cím egy új Equalizer APO-kiadás után más fájlt adna,
// amit az ellenőrzés elutasítana). Ha egyik sem ad egyező fájlt, semmi nem indul el, és a telepítő a kézi linket
// ajánlja (kEqApoPage).
inline constexpr const wchar_t* kEqApoDownloadUrls[] = {
    L"https://sourceforge.net/projects/equalizerapo/files/1.4.2/EqualizerAPO-x64-1.4.2.exe/download",
    L"https://downloads.sourceforge.net/project/equalizerapo/1.4.2/EqualizerAPO-x64-1.4.2.exe",
};
// EqualizerAPO-x64-1.4.2.exe: méret és SHA-256. A fájl nincs aláírva, ezért a kivonat az egyetlen ellenőrzés.
// Az érték a 2026-12-22-én letöltött fájlból való, és egyezik a SourceForge fájloldalán közölt SHA-256, SHA-1 és
// MD5 értékkel. Új Equalizer APO verzióra váltáskor a két címmel együtt cserélendő.
inline constexpr fetch::Pin kEqApoPin = { 11980366ull, "7403be7427bbe1936a40dded082829b6e217fc4f5990fee5cba501f0ae055afa" };
// Kézi telepítéshez (ha a letöltés vagy az ellenőrzés nem sikerül)
inline constexpr const wchar_t* kEqApoPage = L"https://sourceforge.net/projects/equalizerapo/";

} // namespace aether_setup
