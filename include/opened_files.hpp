#pragma once
/**
 * @file opened_files.hpp
 * @brief Az ablakra bízott helyi fájlok („Megnyitás ezzel”, behúzás) közös alakja a lap felé.
 */
#include <string>
#include <vector>

#include "audio_types.hpp"
#include "media_session.hpp"
#include "video_types.hpp"

namespace ee_analyzer::player {

inline bool isOpenable(const std::string& path) { return isVideoFile(path) || isAudioFile(path); }

/** "files":[{"path","kind":"video"|"music"}],"add":false,"refused":… (kapcsos zárójel nélkül). refused: kértek fájlt, de egyik sem jó. */
inline std::string openedFilesFields(const std::vector<std::string>& files, bool refused) {
    std::string s = "\"files\":[";
    for (size_t i = 0; i < files.size(); ++i)
        s += (i ? "," : "") + std::string("{\"path\":\"") + media::jsonEscape(files[i]) + "\",\"kind\":\"" + (isVideoFile(files[i]) ? "video" : "music") + "\"}";
    return s + "],\"add\":false,\"refused\":" + (refused ? "true" : "false");
}

} // namespace ee_analyzer::player
