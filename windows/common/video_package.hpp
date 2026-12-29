#pragma once
/**
 * @file video_package.hpp
 * @brief Letöltött videócsomag (ZIP) vagy már meglévő könyvtár ellenőrzése és a helyére tétele. Közös az ablakkal és a
 *        telepítővel. Az elfogadott csomagok adatai: video_trusted_libs.hpp, a két hely: video_place.hpp.
 *
 * A ZIP útja: a mérete és az összege; csak a libmpv-2.dll kibontása ideiglenes mappába (a Windows saját tar.exe-jével, a ZIP
 * közben zárolva); a DLL mérete és összege; próbabetöltés (az ablaknál); végül átnevezés a helyére. Hibánál a meglévő
 * könyvtár érintetlen marad, és ideiglenes fájl nem marad hátra.
 */
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "../gui/video_trusted_libs.hpp"
#include "sha256.hpp"
#include "video_download.hpp"
#include "video_place.hpp"

namespace aq_video {

enum class PackageResult { Ok, Wrong, Truncated, Unreadable, WriteFailed, LoadFailed, Offline, Cancelled };

/** trial: próbabetöltés (a DLL útvonalával); why: az ok a naplóba, útvonal nélkül. */
using LibraryTrial = std::function<bool(const std::wstring& dll, std::string& why)>;

namespace package {

/** Olvasásra megnyitott, rendes fájl; amíg él, más nem írhatja, nem törölheti. */
struct Locked {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Locked(const std::wstring& p)
        : h(CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {}
    ~Locked() { if (ok()) CloseHandle(h); }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
    uint64_t size() const { LARGE_INTEGER n{}; return ok() && GetFileSizeEx(h, &n) ? static_cast<uint64_t>(n.QuadPart) : 0; }
    std::string sha256() const {   // üres: olvasási hiba
        ee_analyzer::Sha256 s;
        std::vector<char> buf(1 << 20);
        for (DWORD n = 0;;) {
            if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) return {};
            if (n == 0) return s.hexDigest();
            s.update(buf.data(), n);
        }
    }
};

inline HANDLE cancelEvent() {
    static const HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    return h;
}

/** Program futtatása ablak nélkül; -1: nem indult, nem végzett időben, vagy megszakítottuk. */
inline int run(const std::wstring& exe, const std::wstring& args, DWORD timeoutMs) {
    std::wstring line = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
    DWORD code = 1;
    const HANDLE both[] = { pi.hProcess, cancelEvent() };
    if (WaitForMultipleObjects(2, both, FALSE, timeoutMs) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else { TerminateProcess(pi.hProcess, 1); WaitForSingleObject(pi.hProcess, 5000); code = static_cast<DWORD>(-1); }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

inline std::wstring systemFile(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(dir) + L"\\" + name : std::wstring();
}

inline std::wstring widen(const char* s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 1 ? static_cast<size_t>(n - 1) : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

/** Ideiglenes mappa a könyvtár mellett (ugyanazon a köteten: a végén csak átnevezés kell); a végén törlődik. */
struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::filesystem::path& parent)
        : path(parent / (L"uj-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()))) {
        std::error_code ec;
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(path, ec); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    bool ok() const { std::error_code ec; return std::filesystem::is_directory(path, ec); }
};

inline bool putInPlace(const std::filesystem::path& dll, const std::wstring& libraryDir, std::string& why) {
    const std::filesystem::path to = std::filesystem::path(libraryDir) / ee_analyzer::win::kVideoDll;
    if (MoveFileExW(dll.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    why = "a könyvtár nem tehető a helyére (" + std::to_string(GetLastError()) + ")";
    return false;
}

} // namespace package

/** A program bezárul: a futó kibontás és próbabetöltés azonnal megszakad (a meglévő könyvtár érintetlen). */
inline void cancelPackageWork() { SetEvent(package::cancelEvent()); }

/** Elfogadott könyvtár-e a fájl (méret, majd összeg); nullptr: nem, vagy nincs ott. A teljes fájlt csak egyező méretnél olvassa. */
inline const TrustedLib* knownLibrary(const std::wstring& dll, std::span<const TrustedLib> trusted) {
    const package::Locked f(dll);
    const uint64_t size = f.size();
    if (!size || std::none_of(trusted.begin(), trusted.end(), [&](const TrustedLib& t) { return t.bytes == size; })) return nullptr;
    const std::string sum = f.sha256();
    for (const TrustedLib& t : trusted) if (t.bytes == size && sum == t.sha256) return &t;
    return nullptr;
}

/** Elfogadott csomag-e a ZIP; Ok-nál a lib a sora a listán. */
inline PackageResult checkPackage(const package::Locked& f, const std::wstring& name, std::span<const TrustedLib> trusted, const TrustedLib*& lib, std::string& why) {
    const uint64_t size = f.size();
    if (!f.ok() || size == 0) { why = "a kiválasztott fájl nem nyitható meg vagy üres"; return PackageResult::Unreadable; }
    lib = nullptr;
    for (const TrustedLib& t : trusted) if (size == t.zipBytes) lib = &t;
    if (!lib) {   // a mérete egyik elfogadott csomagé sem: a neve alapján félbemaradt letöltés, vagy más fájl
        why = "a fájl mérete " + std::to_string(size) + " bájt, ilyen elfogadott csomag nincs";
        return std::any_of(trusted.begin(), trusted.end(), [&](const TrustedLib& t) { return name == package::widen(t.zipName) && size < t.zipBytes; })
                   ? PackageResult::Truncated : PackageResult::Wrong;
    }
    const std::string sum = f.sha256();
    if (sum.empty()) { why = "a kiválasztott fájl nem olvasható végig"; return PackageResult::Unreadable; }
    if (sum != lib->zipSha256) { why = "a fájl összege más, SHA-256: " + sum; return PackageResult::Wrong; }
    return PackageResult::Ok;
}

inline PackageResult checkPackage(const std::wstring& zip, std::span<const TrustedLib> trusted, std::string& why) {
    const package::Locked f(zip);
    const TrustedLib* lib = nullptr;
    return checkPackage(f, std::filesystem::path(zip).filename().wstring(), trusted, lib, why);
}

/** A csomag beállítása. trial: üres, ha a hívó nem próbálhatja ki (a telepítő: ott az ablak teszi meg első használatkor). */
inline PackageResult installPackage(const std::wstring& zip, const std::wstring& libraryDir, std::span<const TrustedLib> trusted,
                                    const LibraryTrial& trial, std::string& why) {
    why.clear();
    const package::Locked f(zip);
    const TrustedLib* lib = nullptr;
    if (const PackageResult r = checkPackage(f, std::filesystem::path(zip).filename().wstring(), trusted, lib, why); r != PackageResult::Ok) return r;
    const package::TempDir tmp(libraryDir);
    if (!tmp.ok()) { why = "a célmappa nem írható"; return PackageResult::WriteFailed; }
    // csak a könyvtár kell; a ZIP a zárolás miatt közben nem cserélhető ki
    const int k = package::run(package::systemFile(L"tar.exe"), L"-xf \"" + zip + L"\" -C \"" + tmp.path.wstring() + L"\" " + ee_analyzer::win::kVideoDll, 180000);
    const std::filesystem::path dll = tmp.path / ee_analyzer::win::kVideoDll;
    {
        const package::Locked d(dll.wstring());
        if (k != 0 || !d.ok() || d.size() != lib->bytes || d.sha256() != lib->sha256) {
            why = "a kibontás nem sikerült (kód " + std::to_string(k) + ")";
            return PackageResult::WriteFailed;
        }
    }
    if (trial && !trial(dll.wstring(), why)) return PackageResult::LoadFailed;
    return package::putInPlace(dll, libraryDir, why) ? PackageResult::Ok : PackageResult::WriteFailed;
}

/**
 * A lista első csomagjának letöltése a megadott helyre, majd a beállítása. A letöltött ZIP a végén mindig törlődik.
 * downloaded: a letöltés kész, az ellenőrzés és a kibontás kezdődik (innentől nem szakítható meg a stoppal).
 */
inline PackageResult downloadPackage(const std::wstring& zip, const std::wstring& libraryDir, std::span<const TrustedLib> trusted, const LibraryTrial& trial,
                                     FetchStop& stop, const std::function<void(uint64_t, uint64_t)>& progress, const std::function<void()>& downloaded,
                                     std::string& why, const UrlPolicy& allowed = videoUrlAllowed) {
    why.clear();
    if (trusted.empty()) { why = "nincs elfogadott csomag"; return PackageResult::Wrong; }
    const TrustedLib& lib = trusted.front();
    switch (fetchVideoZip(package::widen(lib.zipUrl), zip, lib.zipBytes, stop, progress, allowed)) {
        case Fetch::Ok: break;
        case Fetch::Network: why = "a letöltés nem sikerült vagy félbeszakadt"; return PackageResult::Offline;
        case Fetch::Timeout: why = "a letöltés nem ért véget időben"; return PackageResult::Offline;
        case Fetch::Refused: why = "a letöltés nem elfogadott címre vezetett"; return PackageResult::Offline;
        case Fetch::Cancelled: why = "megszakítva"; return PackageResult::Cancelled;
        case Fetch::Wrong: why = "a letöltött fájl mérete más"; return PackageResult::Wrong;
        case Fetch::Disk: why = "a letöltött fájl nem írható"; return PackageResult::WriteFailed;
    }
    if (downloaded) downloaded();
    const PackageResult r = installPackage(zip, libraryDir, trusted, trial, why);
    DeleteFileW(zip.c_str());
    return r;
}

/** Máshol talált, elfogadott könyvtár másolása a helyére; a MÁSOLAT összegét nézi meg, nem a forrásét. */
inline PackageResult installLibraryCopy(const std::wstring& from, const std::wstring& libraryDir, std::span<const TrustedLib> trusted, std::string& why) {
    why.clear();
    const package::TempDir tmp(libraryDir);
    const std::filesystem::path dll = tmp.path / ee_analyzer::win::kVideoDll;
    if (!tmp.ok() || !CopyFileW(from.c_str(), dll.c_str(), TRUE)) { why = "a könyvtár nem másolható (" + std::to_string(GetLastError()) + ")"; return PackageResult::WriteFailed; }
    SetFileAttributesW(dll.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (!knownLibrary(dll.wstring(), trusted)) { why = "a másolt könyvtár nem az elfogadott változat"; return PackageResult::Wrong; }
    return package::putInPlace(dll, libraryDir, why) ? PackageResult::Ok : PackageResult::WriteFailed;
}

} // namespace aq_video
