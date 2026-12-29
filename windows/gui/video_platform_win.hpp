#pragma once
/** @file video_platform_win.hpp  @brief A video_platform.hpp windowsos kiegészítései (az ablakhoz). */
#include <windows.h>

#include <string>
#include <utility>

#include "video_platform.hpp"

namespace aq_video::platform {

inline constexpr UINT kPostedMessage = WM_APP + 40;
/** Az az ablak, amelynek a szálán a post() függvényei lefutnak; az ablakeljárása a kPostedMessage-re a runPosted-et hívja. */
void setPostWindow(HWND hwnd);
void runPosted(LPARAM lp);
void dropPosted(LPARAM lp);

/** Az Aqulify helyi adatmappája (%LOCALAPPDATA%\Aqulify); a próbaprogramok másikat adnak meg, még az ablak előtt. */
std::filesystem::path dataDir();
void setDataDir(const std::filesystem::path& dir);
/** A videókönyvtár közös mappája, ahová a telepítő teszi (video_place.hpp); próbánál, más adatmappával üres. */
std::filesystem::path sharedVideoDir();
/** A pillanatképek mappája; second: a Képek mappa-e (különben a felhasználó saját mappája, próbánál a megadott adatmappa). */
std::pair<std::filesystem::path, bool> shotDir();

/** Ismert mappa (FOLDERID_…); hiba: üres. */
std::filesystem::path knownFolder(const GUID& id);
/** A Windows alapértelmezett kimenetének neve; üres, ha nincs, nem olvasható, vagy a zenéé és a többi hangé nem ugyanaz az eszköz. */
std::string defaultOutputName();
/** Képfájl a vágólapra. */
bool copyImage(HWND owner, const std::filesystem::path& file);

} // namespace aq_video::platform