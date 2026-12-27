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

/**
 * Megnyitható hálózati cím: csak http és https, szóköz és vezérlőjel nélkül, kiszolgálónévvel. Minden más (helyi fájl, más
 * protokoll, eszköz) kiesik; ugyanezt ellenőrzi a motor és a lejátszó is.
 */
inline bool isVideoUrl(const std::string& s) {
    size_t skip = 0;
    std::string low;
    for (char c : s.substr(0, 8)) low += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    if (low.rfind("http://", 0) == 0) skip = 7;
    else if (low == "https://") skip = 8;
    if (skip == 0 || s.size() <= skip || s.size() > 2048 || s[skip] == '/' || s[skip] == ':' || s[skip] == '?' || s[skip] == '#') return false;
    for (char c : s) if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7F || c == '"' || c == '\\' || c == '<' || c == '>') return false;
    return true;
}

} // namespace ee_analyzer::player
