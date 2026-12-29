#pragma once
/**
 * @file video_place.hpp
 * @brief A videólejátszó könyvtár helye és neve: a telepítő és az ablak ebből dolgozik.
 *
 * Két hely van:
 *  - közös: %ProgramFiles%\Aqulify\video. A telepítő teszi ide, és csak rendszergazda írhatja. Akkor is ez a hely, ha maga a
 *    program máshová települt: egy egyéni mappát átlagos jogú program is írhatna.
 *  - saját: %LOCALAPPDATA%\Aqulify\video. Az ablak teszi ide a „Csomag a videóhoz” lapról, rendszergazdai jog nélkül.
 * A betöltés előtt mindkét helyen ugyanaz az ellenőrzés fut (video_mpv_load.hpp).
 */

namespace ee_analyzer::win {

inline constexpr const wchar_t* kVideoDll = L"libmpv-2.dll";
/** A könyvtár mappája a %ProgramFiles%, illetve a %LOCALAPPDATA% alatt. */
inline constexpr const wchar_t* kVideoSubdir = L"Aqulify\\video";

} // namespace ee_analyzer::win
