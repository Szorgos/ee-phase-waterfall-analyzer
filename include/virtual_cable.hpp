#pragma once
/**
 * @file virtual_cable.hpp
 * @brief Virtuális hangkábel felismerése a neve alapján: a „Minden hang” híd és a videó ablaka ugyanezt használja.
 */
#include <string>

namespace ee_analyzer::livebridge {

/** Kisbetűs ASCII-keresés: virtuális hangkábel / loopback eszköz felismerése (Windows / macOS). */
inline bool isVirtualCableName(const std::string& name) {
    std::string low;
    low.reserve(name.size());
    for (unsigned char c : name) low.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? (c - 'A' + 'a') : c));
    return low.find("vb-audio") != std::string::npos ||
           low.find("cable input") != std::string::npos ||
           low.find("cable output") != std::string::npos ||
           low.find("virtual audio cable") != std::string::npos ||
           low.find("voicemeeter") != std::string::npos ||
           low.find("hi-fi cable") != std::string::npos ||
           low.find("blackhole") != std::string::npos ||
           low.find("loopback") != std::string::npos;
}

} // namespace ee_analyzer::livebridge
