#pragma once
/**
 * @file video_types.hpp
 * @brief Mi számít videófájlnak: a motor sora, a fájlválasztó és az ablakra húzás ugyanezt a listát használja.
 */
#include <string>

namespace ee_analyzer::player {

inline constexpr const char* kVideoExtensions[] = { "mkv", "mp4", "m4v", "webm", "mov", "avi", "ts", "m2ts", "mts", "mpg", "mpeg",
                                                    "vob", "wmv", "flv", "ogv", "3gp" };

/** A kiterjesztés alapján (kis- és nagybetűtől függetlenül); a tartalmat nem nézi. */
inline bool isVideoFile(const std::string& path) {
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
    std::string e;
    for (char c : path.substr(dot + 1)) e += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    for (const char* k : kVideoExtensions) if (e == k) return true;
    return false;
}

} // namespace ee_analyzer::player
