#pragma once
/**
 * @file video_package_win.hpp
 * @brief A videókönyvtár az ablakban: a már meglévő példány betöltése, a próbabetöltés, és a lapnak szóló adatok. A letöltött
 *        csomag ellenőrzése és a helyére tétele: common/video_package.hpp (a telepítővel közös).
 */
#include <functional>
#include <span>
#include <string>

#include "../common/video_package.hpp"
#include "video_mpv_load.hpp"
#include "video_trusted_libs.hpp"

namespace aq_video {

/**
 * Egy mappa, ahol a könyvtár lehet. trial: az első használat előtt próbabetöltés kell. A közös helyre a telepítő teszi, és ő
 * rendszergazdaként fut, ezért nem töltheti be; a saját helyre az ablak már kipróbált könyvtárat tesz.
 */
struct LibraryPlace { std::wstring dir; bool trial = false; };

/**
 * Az első használható könyvtár betöltése a megadott sorrendben. marker: ebbe a fájlba kerül a sikeresen kipróbált könyvtár
 * összege, hogy a próba csak egyszer fusson; sikertelen próba nem kerül bele. Ha egyik hely sem jó: Missing, ha sehol nincs
 * fájl, különben az első hiba.
 */
LibLoad loadInstalledLibrary(std::span<const LibraryPlace> places, const std::wstring& marker, std::span<const TrustedLib> trusted,
                             const std::function<bool(const std::wstring& dll, std::string& why)>& trial, aq_mpv::Api& api, std::string& why);

/** A lap ezt a nevet kapja: "ok", "wrong", "truncated", "unreadable", "write_failed", "load_failed", "offline", "cancelled". */
const char* packageResultName(PackageResult r);

/** A csomag adatai a lapnak (a lista első eleme); state: "missing", "ready", "damaged". Üres listánál "null". */
std::string packageInfoJson(std::span<const TrustedLib> trusted, const char* state);

/** Próbabetöltés a saját programunk új példányában (kVideoTrialArg); legfeljebb 30 s. */
bool trialInOwnProcess(const std::wstring& dll, std::string& why);
inline constexpr const wchar_t* kVideoTrialArg = L"--video-proba";
/** A próbapéldány teendője: betölti és elindítja a könyvtárat, hang és kép nélkül. 0: használható. A program elején hívandó. */
int runVideoTrial(const std::wstring& dll, std::span<const TrustedLib> trusted);

} // namespace aq_video
