#pragma once
/**
 * @file video_trusted_libs.hpp
 * @brief AZ EGYETLEN HELY, ahol az elfogadott videócsomagok állnak: név, változat, méret, cím, ellenőrzőösszeg.
 *
 * Az mpv projekt csak a legutóbbi kiadását gondozza, ezért új kiadásnál ezt a listát mielőbb frissíteni kell:
 *  1. A csomagot a projekt GitHub-kiadásából kell letölteni, a „-gpl.zip” végű, x86_64-es libmpv-t.
 *  2. A ZIP SHA-256 összegének egyeznie kell a kiadási adattal (a GitHub API „digest” mezője).
 *  3. A ZIP és a benne lévő libmpv-2.dll mérete és összege kerül ide, a ZIP közvetlen címével; az új csomag a lista
 *     ELEJÉRE. A telepítő és a „Letöltés most” gomb csak erről a címről tölt (common/video_download.hpp).
 *  4. A windows/tools/video_size_check programot kis és kep módban is le kell futtatni vele: a kiadott könyvtár belső
 *     ellenőrzései leállítják a programot, és van olyan képméret, amelyik ezt kiváltja.
 *  5. A windows/tools/video_film_check programmal le kell játszani vele egy próbafilmet.
 * A régebbi sor maradhat, amíg a már meglévő példányokat el akarjuk fogadni; a felület mindig az elsőt ajánlja.
 */
#include <cstdint>
#include <span>

namespace aq_video {

struct TrustedLib {
    const char* sha256;          // a libmpv-2.dll összege, kisbetűs hexa
    const char* version;
    uint64_t bytes = 0;          // a libmpv-2.dll mérete (0: nem ismert)
    const char* zipName = "";
    const char* zipSha256 = "";
    uint64_t zipBytes = 0;
    const char* source = "";     // a kiadó, ahogy a felület kiírja
    const char* license = "";
    const char* pageUrl = "";    // a letöltési oldal és a tartalék hely; az external_url_allow.hpp-ben is szerepelnek
    const char* helpUrl = "";
    const char* zipUrl = "";     // a ZIP közvetlen címe
};

inline constexpr TrustedLib kTrustedLibs[] = {
    // Letöltve és a kiadási adattal egyeztetve: 2026-12-28
    { "59d68b9670699b30d2c3d47bd29b1856dbde92ade136fa57711413a5c3e07b10", "0.42.0", 159640576,
      "libmpv-v0.42.0-x86_64-w64-mingw32-gpl.zip", "b99e0d183024ae479d1b36a93fa262c0297dfb025b99715b98da377ffb6c2913", 65742725,
      "github.com/mpv-player/mpv", "GPLv3", "https://github.com/mpv-player/mpv/releases/tag/v0.42.0", "https://mpv.io/installation/",
      "https://github.com/mpv-player/mpv/releases/download/v0.42.0/libmpv-v0.42.0-x86_64-w64-mingw32-gpl.zip" },
};

inline std::span<const TrustedLib> trustedLibs() { return kTrustedLibs; }

} // namespace aq_video
