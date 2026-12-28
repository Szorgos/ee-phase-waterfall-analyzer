#pragma once
/**
 * @file video_platform.hpp
 * @brief A kis képek (video_thumbs.cpp) rendszerfüggő része: képkódolás, a gyorsítótár helye, háttérszál, üzenet az ablak
 *        szálára. Linux: src/video_platform_linux.cpp; Windows: windows/gui/video_platform_win.cpp.
 */
#include <filesystem>
#include <functional>
#include <string>

namespace aq_video::platform {

/** A bélyegképek mappája a felhasználó gyorsítótárában (nem hozza létre). */
std::filesystem::path thumbDir();
/** Mappa létrehozása csak a felhasználónak; true, ha megvan. */
bool makePrivateDir(const std::filesystem::path& dir);
/** JPEG RGB képpontokból (w*3 bájt soronként); hiba: üres. */
std::string jpegFromRgb(const unsigned char* rgb, int w, int h);
/** Egy képfájl kicsinyítve, legfeljebb side képpontos oldallal, JPEG-ben; hiba: üres. */
std::string jpegFromFile(const std::string& file, int side);
/** A hívó szál (és az innen induló szálak) a legkisebb elsőbbségre kerül. */
void backgroundThread();
/** Az fn az ablak szálán fut le, később. Bármely szálról. */
void post(std::function<void()> fn);

} // namespace aq_video::platform
