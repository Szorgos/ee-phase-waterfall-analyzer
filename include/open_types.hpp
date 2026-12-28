#pragma once
/**
 * @file open_types.hpp
 * @brief Mit nyithat meg az Aqulify a fájlkezelőből („Megnyitás ezzel”): zene és film. A telepítő és az ablak ugyanezt a
 *        listát használja; a filmeké a video_types.hpp-ban van.
 */
#include <string>

#include "video_types.hpp"

namespace ee_analyzer::player {

inline constexpr const char* kMusicExtensions[] = { "flac", "wav", "wv", "mp3", "ogg", "opus", "m4a", "aac", "aiff", "aif", "ape", "dsf", "dff" };

/** A kiterjesztés alapján (kis- és nagybetűtől függetlenül); a tartalmat nem nézi. */
inline bool isMusicFile(const std::string& path) {
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
    std::string e;
    for (char c : path.substr(dot + 1)) e += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    for (const char* k : kMusicExtensions) if (e == k) return true;
    return false;
}

} // namespace ee_analyzer::player
