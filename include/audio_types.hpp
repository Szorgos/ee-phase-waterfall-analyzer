#pragma once
/**
 * @file audio_types.hpp
 * @brief Mi számít hangfájlnak a kiterjesztése alapján: a dekóder (isSupportedFile) és az ablak „Megnyitás ezzel” útja ugyanezt a
 *        listát használja. A lemezkép (.iso) nincs benne: arról csak a tartalma mondja meg, hogy zene-e.
 */
#include <string>

namespace ee_analyzer::player {

inline constexpr const char* kAudioExtensions[] = { "flac", "wav", "mp3", "mp2", "ogg", "oga", "m4a", "aac", "alac", "caf", "opus", "wv", "ape",
                                                    "aif", "aiff", "aifc", "dsf", "dff" };

/** Filmek külön hangjaként ezek is előfordulnak; a párbeszéd szűrőjéhez, a dekódolást a videólejátszó végzi. */
inline constexpr const char* kFilmAudioExtensions[] = { "mka", "ac3", "eac3", "dts", "wma" };

inline bool isAudioFile(const std::string& path) {
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
    std::string e;
    for (char c : path.substr(dot + 1)) e += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    for (const char* k : kAudioExtensions) if (e == k) return true;
    return false;
}

} // namespace ee_analyzer::player
