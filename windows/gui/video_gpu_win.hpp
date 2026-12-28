#pragma once
/**
 * @file video_gpu_win.hpp
 * @brief A gép videókártyái, és hogy melyik mit dekódol hardveresen (Direct3D 11 videodekóder-lekérdezéssel). A választás
 *        szabálya: include/video_gpu_pick.hpp.
 */
#include <windows.h>

#include <string>
#include <vector>

#include "video_gpu_pick.hpp"

namespace aq_video {

struct GpuInfo {
    LUID id{};
    GpuCard card;
};

inline bool sameGpu(const LUID& a, const LUID& b) { return a.LowPart == b.LowPart && a.HighPart == b.HighPart; }

/** A valódi videókártyák (a szoftveres megjelenítő nélkül); a monitort hajtó kártya a display. */
std::vector<GpuInfo> videoCards(HMONITOR monitor);

/**
 * Dekódolja-e a kártya az adott filmet. codec: a libmpv neve. A bitmélység a megnyitáskor még nem ismert, ezért H.265, VP9 és
 * AV1 esetén csak az számít képesnek, amelyik a 10 bitest is tudja.
 */
bool gpuDecodes(const LUID& id, const std::string& codec, int width, int height);

bool onBattery();

} // namespace aq_video
