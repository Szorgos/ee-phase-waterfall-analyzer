#pragma once
/**
 * @file video_package_win.hpp
 * @brief A felhasználó által letöltött videócsomag (ZIP) ellenőrzése és beállítása. Az elfogadott csomagok adatai:
 *        video_trusted_libs.hpp. Az Aqulify nem tölt le semmit: a fájlt a felhasználó hozza a kiadó oldaláról.
 *
 * Sorrend: a ZIP mérete és összege; csak a libmpv-2.dll kibontása ideiglenes mappába (a Windows saját tar.exe-jével, a ZIP
 * közben zárolva); a DLL összege; próbabetöltés KÜLÖN folyamatban, hogy egy hibás könyvtár ne vigye magával az ablakot;
 * végül átnevezés a helyére. Hibánál a meglévő könyvtár érintetlen marad, és ideiglenes fájl nem marad hátra.
 */
#include <functional>
#include <span>
#include <string>

#include "video_trusted_libs.hpp"

namespace aq_video {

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
