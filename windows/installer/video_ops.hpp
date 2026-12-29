#pragma once
/**
 * @file video_ops.hpp
 * @brief A telepítő videós lépése: megvan-e már a lejátszókönyvtár, és ha nincs, a beszerzése a felhasználó által választott
 *        módon. A könyvtár a közös helyre kerül (video_place.hpp).
 *
 * A telepítő rendszergazdaként fut, ezért a könyvtárat soha nem tölti be; az első próbát az ablak végzi, a felhasználó jogaival
 * (loadInstalledLibrary). A lépés hibája az Aqulify telepítését nem állítja meg. Teszt: src/test_video_win.cpp.
 */
#include "../common/video_download.hpp"
#include "../common/video_package.hpp"
#include "../common/video_place.hpp"
#include "install_ops.hpp"
#include "verified_fetch.hpp"

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace aether_setup::video {

/** Hol keressük a könyvtárat, illetve a már letöltött csomagot. Az üres mappa kimarad. */
struct Places {
    std::wstring shared;                  // a közös hely: ide telepítünk
    std::wstring own;                     // a bejelentkezett felhasználó saját példánya
    std::wstring downloads;               // a bejelentkezett felhasználó Letöltések mappája
    std::vector<std::wstring> path;       // a PATH mappái
};

/** Ready: nincs teendő; Library, Package: a path helyén elfogadott könyvtár, illetve ZIP van, csak a helyére kell tenni. */
struct Found {
    enum class Kind { None, Ready, Library, Package } kind = Kind::None;
    std::wstring path;
};

/** A bejelentkezett felhasználó ismert mappája; üres, ha más fiókkal futunk, és az övé nem olvasható ki. */
inline std::wstring signedInFolder(REFKNOWNFOLDERID id) {
    if (runningAs() == RunningAs::SignedInUser) return knownFolder(id);
    DWORD pid = 0;
    if (const HWND shell = GetShellWindow(); !shell || !GetWindowThreadProcessId(shell, &pid) || !pid) return {};
    std::wstring dir;
    if (const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        HANDLE token = nullptr;
        if (OpenProcessToken(p, TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE, &token)) {
            PWSTR s = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, token, &s)) && s) dir = s;
            CoTaskMemFree(s);
            CloseHandle(token);
        }
        CloseHandle(p);
    }
    return dir;
}

inline Places systemPlaces() {
    Places p;
    if (const std::wstring pf = knownFolder(FOLDERID_ProgramFiles); !pf.empty()) p.shared = joinPath(pf, ee_analyzer::win::kVideoSubdir);
    if (const std::wstring local = signedInFolder(FOLDERID_LocalAppData); !local.empty()) p.own = joinPath(local, ee_analyzer::win::kVideoSubdir);
    p.downloads = signedInFolder(FOLDERID_Downloads);
    std::wstring env(32768, L'\0');
    env.resize(GetEnvironmentVariableW(L"PATH", env.data(), static_cast<DWORD>(env.size())));
    for (size_t b = 0; b < env.size();) {
        const size_t e = std::min(env.find(L';', b), env.size());
        if (e > b) p.path.push_back(env.substr(b, e - b));
        b = e + 1;
    }
    return p;
}

/** A keresés: csak olvas, és csak egyező méretű fájlt mér végig. Az egész lemezt nem kutatja át. */
inline Found find(const Places& places, std::span<const aq_video::TrustedLib> trusted) {
    const auto dllIn = [](const std::wstring& dir) { return joinPath(dir, ee_analyzer::win::kVideoDll); };
    for (const std::wstring& d : { places.shared, places.own })
        if (!d.empty() && aq_video::knownLibrary(dllIn(d), trusted)) return { Found::Kind::Ready, dllIn(d) };
    for (const std::wstring& d : places.path)
        if (aq_video::knownLibrary(dllIn(d), trusted)) return { Found::Kind::Library, dllIn(d) };
    if (!places.downloads.empty())
        for (const aq_video::TrustedLib& t : trusted) {
            // a böngésző a második letöltéshez számot tesz: „név (1).zip”
            const std::wstring name = aq_video::package::widen(t.zipName), stem = name.substr(0, name.rfind(L'.'));
            WIN32_FIND_DATAW fd{};
            const HANDLE h = name.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW(joinPath(places.downloads, stem + L"*.zip").c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) continue;
            std::wstring hit;
            do {
                std::string why;
                const std::wstring f = joinPath(places.downloads, fd.cFileName);
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ((static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow) == t.zipBytes &&
                    aq_video::checkPackage(f, trusted, why) == aq_video::PackageResult::Ok) hit = f;
            } while (hit.empty() && FindNextFileW(h, &fd));
            FindClose(h);
            if (!hit.empty()) return { Found::Kind::Package, hit };
        }
    return {};
}

enum class Mode { None, UseFound, Download, File, Later };
enum class Outcome { NotRequested, Present, Installed, Later, Skipped, DownloadFailed, WrongFile, InstallFailed };

inline bool failed(Outcome o) { return o == Outcome::Skipped || o == Outcome::DownloadFailed || o == Outcome::WrongFile || o == Outcome::InstallFailed; }

struct Hooks {
    std::function<void(bool downloading)> step;           // letöltés, illetve ellenőrzés és kibontás kezdődik
    std::function<void(uint64_t, uint64_t)> progress;     // letöltött / összes bájt
    aq_video::UrlPolicy allowed = aq_video::videoUrlAllowed;
    std::function<std::wstring()> workFile;               // a letöltés helye; üres eredmény: nincs védett mappa
};

inline Outcome fromPackage(aq_video::PackageResult r) {
    using R = aq_video::PackageResult;
    return r == R::Ok ? Outcome::Installed : r == R::Wrong || r == R::Truncated ? Outcome::WrongFile : Outcome::InstallFailed;
}

/** A könyvtár beszerzése és a közös helyre tétele. A file a Mode::File és a talált csomag vagy könyvtár útvonala. */
inline Outcome install(Mode mode, const Found& found, const std::wstring& file, const std::wstring& shared, std::span<const aq_video::TrustedLib> trusted,
                       aq_video::FetchStop& stop, const Hooks& hooks) {
    if (mode == Mode::None) return Outcome::NotRequested;
    if (mode == Mode::Later) return Outcome::Later;
    if (mode == Mode::UseFound && found.kind == Found::Kind::Ready) return Outcome::Present;
    if (shared.empty() || trusted.empty()) return Outcome::InstallFailed;
    std::string why;
    if (mode != Mode::Download) {
        if (hooks.step) hooks.step(false);
        const std::wstring from = mode == Mode::File ? file : found.path;
        return fromPackage(mode == Mode::UseFound && found.kind == Found::Kind::Library ? aq_video::installLibraryCopy(from, shared, trusted, why)
                                                                                           : aq_video::installPackage(from, shared, trusted, {}, why));
    }
    if (hooks.step) hooks.step(true);
    const aq_video::TrustedLib& lib = trusted.front();
    const std::wstring zip = hooks.workFile ? hooks.workFile() : std::wstring();
    if (zip.empty()) return Outcome::InstallFailed;
    switch (aq_video::fetchVideoZip(aq_video::package::widen(lib.zipUrl), zip, lib.zipBytes, stop, hooks.progress, hooks.allowed)) {
        case aq_video::Fetch::Ok: break;
        case aq_video::Fetch::Cancelled: return Outcome::Skipped;
        case aq_video::Fetch::Wrong: return Outcome::WrongFile;
        case aq_video::Fetch::Disk: return Outcome::InstallFailed;
        case aq_video::Fetch::Refused:
        case aq_video::Fetch::Timeout:
        case aq_video::Fetch::Network: return Outcome::DownloadFailed;
    }
    if (hooks.step) hooks.step(false);
    const Outcome o = fromPackage(aq_video::installPackage(zip, shared, trusted, {}, why));
    DeleteFileW(zip.c_str());
    return o;
}

/**
 * A „Később” válasz emléke (HKLM): frissítéskor a lap nem jön elő újra. Sikertelen vagy kihagyott letöltés nem számít
 * válasznak: ott a következő varázsló ismét kérdez.
 */
inline constexpr const wchar_t* kChoiceValue = L"VideoSetup";
inline constexpr const wchar_t* kChoiceLater = L"later";
inline bool chosenLater(HKEY root = HKEY_LOCAL_MACHINE, const wchar_t* key = kAppKey) { return regReadString(root, key, kChoiceValue) == kChoiceLater; }
inline void rememberChoice(Outcome o, HKEY root = HKEY_LOCAL_MACHINE, const wchar_t* key = kAppKey) {
    if (o == Outcome::Later) regWriteString(root, key, kChoiceValue, kChoiceLater);
    else if (o == Outcome::Installed || o == Outcome::Present) regDeleteValue(root, key, kChoiceValue);
}

/** Eltávolítás: a közös könyvtár, és ha a program máshol volt, a kiürült szülőmappa. false: a mappa a helyén maradt. */
inline bool uninstall(const std::wstring& shared, bool* misplaced = nullptr) {
    if (shared.empty()) return true;
    const bool gone = deleteTree(shared, misplaced);
    RemoveDirectoryW(parentDir(shared).c_str());   // csak akkor törlődik, ha üres
    return gone;
}

} // namespace aether_setup::video
