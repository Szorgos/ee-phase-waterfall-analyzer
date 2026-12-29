#pragma once
/**
 * @file external_url_allow.hpp
 * @brief Külső böngészőben megnyitható URL-ek közös engedélyezőlistája (Linux, Windows, macOS).
 *
 * Csak szabványos C++-t használ, hogy a macOS Objective-C++ kódja (`macos/app/main.mm`) is
 * közvetlenül be tudja húzni. Minden előtag `https://`-sel kezdődik és `/`-re végződik,
 * hogy az aldomain-trükk (pl. `squig.link.evil.com`) ne menjen át.
 */

#include <array>
#include <string_view>

namespace aqulify {

/** Engedélyezett külső URL-előtagok egyetlen közös listában. */
inline constexpr std::array<std::string_view, 8> kAllowedExternalUrlPrefixes = {
    // Támogatás és projekt
    "https://revolut.me/",
    "https://github.com/Szorgos/",
    // Külső mérési források (C lépés)
    "https://graph.hangout.audio/",
    "https://www.rtings.com/",
    "https://reference-audio-analyzer.pro/",
    "https://squig.link/",
    // OPRA-tároló és -licenc
    "https://github.com/opra-project/",
    "https://creativecommons.org/licenses/",
};

/** Pontos címek: az alattuk lévő többi cím nem engedélyezett. A videócsomag kiadója (windows/gui/video_trusted_libs.hpp, macos/app/video_view.mm). */
inline constexpr std::array<std::string_view, 7> kAllowedExternalUrls = {
    "https://github.com/mpv-player/mpv/releases/tag/v0.42.0",
    "https://mpv.io/installation/",
    "https://formulae.brew.sh/formula/mpv",
    "https://brew.sh/",
    "https://ports.macports.org/port/mpv/",
    "https://www.macports.org/install.php",
    // a fedorás kodeklap (gui5: CodecGuide.tsx)
    "https://rpmfusion.org/Howto/Multimedia",
};

/**
 * Tiltott karakterek (shell-metakarakterek, idézőjelek, szóköz), mivel Linuxon
 * végső tartalékként shellen át (`xdg-open`) nyílik meg a cím.
 */
inline constexpr std::string_view kForbiddenExternalUrlChars = "'\\ \"<>`$;&|";

/**
 * Igaz, ha a külső hivatkozás biztonságosan megnyitható a rendszer böngészőjében:
 * - a pontos címek egyike, vagy valamelyik engedélyezett `https://.../` előtaggal kezdődik;
 * - nem tartalmazza a tiltott karakterek egyikét;
 * - nem tartalmaz 0x20 alatti vezérlőkaraktert vagy 0x7F-et (DEL).
 */
inline constexpr bool isAllowedExternalUrl(std::string_view url) noexcept {
    for (std::string_view exact : kAllowedExternalUrls)
        if (url == exact) return true;
    bool prefixOk = false;
    for (std::string_view prefix : kAllowedExternalUrlPrefixes) {
        if (url.size() >= prefix.size() && url.compare(0, prefix.size(), prefix) == 0) {
            prefixOk = true;
            break;
        }
    }
    if (!prefixOk) return false;

    for (char ch : url) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20 || byte == 0x7F) return false;
        if (kForbiddenExternalUrlChars.find(ch) != std::string_view::npos) return false;
    }
    return true;
}

}  // namespace aqulify
