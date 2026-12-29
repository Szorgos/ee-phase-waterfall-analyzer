#pragma once
/**
 * @file browser_data.hpp
 * @brief A beágyazott böngésző (WebView2) adatmappájának helye: az ablak és az eltávolító ebből dolgozik.
 *
 * Két hely van:
 *  - rendes: %APPDATA%\AqulifyGui.exe. A webview.h az ablak programjának nevéből képezi, és minden eddigi verzió ezt
 *    használta. Itt vannak a felület böngészőben tárolt beállításai (téma, nyelv, elrendezés), ezért nem költözhet.
 *  - tartalék: %LOCALAPPDATA%\Aqulify\WebView2-uj. Csak akkor nyílik meg, ha a rendes mappával a böngésző nem indul
 *    (sérült, vagy egy rendszergazdaként futott példány után nem írható); minden ilyen indításkor üresen kezdődik.
 */

#include <string>

namespace ee_analyzer::win {

/** A rendes mappa neve a %APPDATA% alatt. */
inline constexpr const wchar_t* kBrowserDir = L"AqulifyGui.exe";
/** A tartalék mappa a %LOCALAPPDATA% alatt. */
inline constexpr const wchar_t* kBrowserSpareDir = L"Aqulify\\WebView2-uj";

/** Az adatmappa teljes útja; üres, ha a szülője ismeretlen. */
inline std::wstring browserDataDir(bool spare, const std::wstring& roaming, const std::wstring& local) {
    const std::wstring& parent = spare ? local : roaming;
    return parent.empty() ? std::wstring() : parent + L"\\" + (spare ? kBrowserSpareDir : kBrowserDir);
}

} // namespace ee_analyzer::win
