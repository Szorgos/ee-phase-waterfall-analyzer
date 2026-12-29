#pragma once
/**
 * @file video_package_win.hpp
 * @brief A felhasználó által letöltött videócsomag (ZIP) ellenőrzése és beállítása, és a már meglévő könyvtár betöltése. Az
 *        elfogadott csomagok adatai: video_trusted_libs.hpp.
 *
 * Sorrend: a ZIP mérete és összege; csak a libmpv-2.dll kibontása ideiglenes mappába (a Windows saját tar.exe-jével, a ZIP
 * közben zárolva); a DLL összege; próbabetöltés KÜLÖN folyamatban, hogy egy hibás könyvtár ne vigye magával az ablakot;
 * végül átnevezés a helyére. Hibánál a meglévő könyvtár érintetlen marad, és ideiglenes fájl nem marad hátra.
 */
#include <functional>
#include <span>
#include <string>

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

enum class PackageResult { Ok, Wrong, Truncated, Unreadable, WriteFailed, LoadFailed };
/** A lap ezt a nevet kapja: "ok", "wrong", "truncated", "unreadable", "write_failed", "load_failed". */
const char* packageResultName(PackageResult r);

/** trial: próbabetöltés (a DLL útvonalával); why: az ok az ablak naplójába, útvonal nélkül. Hosszú művelet: háttérszálon. */
PackageResult installPackage(const std::wstring& zip, const std::wstring& libraryDir, std::span<const TrustedLib> trusted,
                             const std::function<bool(const std::wstring& dll, std::string& why)>& trial, std::string& why);

/** A program bezárul: a futó kibontás és próbabetöltés azonnal megszakad (a meglévő könyvtár érintetlen). */
void cancelPackageWork();

/** A csomag adatai a lapnak (a lista első eleme); state: "missing", "ready", "damaged". Üres listánál "null". */
std::string packageInfoJson(std::span<const TrustedLib> trusted, const char* state);

/** Próbabetöltés a saját programunk új példányában (kVideoTrialArg); legfeljebb 30 s. */
bool trialInOwnProcess(const std::wstring& dll, std::string& why);
inline constexpr const wchar_t* kVideoTrialArg = L"--video-proba";
/** A próbapéldány teendője: betölti és elindítja a könyvtárat, hang és kép nélkül. 0: használható. A program elején hívandó. */
int runVideoTrial(const std::wstring& dll, std::span<const TrustedLib> trusted);

} // namespace aq_video
