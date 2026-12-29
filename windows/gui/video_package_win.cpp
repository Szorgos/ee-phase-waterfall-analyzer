/**
 * @file video_package_win.cpp
 * @brief A felhasználó által letöltött videócsomag beállítása (lásd video_package_win.hpp).
 */
#include "video_package_win.hpp"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

#include "../common/video_place.hpp"
#include "sha256.hpp"
#include "video_film.hpp"

namespace aq_video {

namespace fs = std::filesystem;

namespace {

constexpr const wchar_t* kDllName = ee_analyzer::win::kVideoDll;

/** Olvasásra megnyitott fájl; amíg él, más nem írhatja, nem törölheti. */
struct Locked {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Locked(const std::wstring& p) : h(CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {}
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

HANDLE cancelEvent() {
    static const HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    return h;
}

/** Program futtatása ablak nélkül; -1: nem indult, nem végzett időben, vagy megszakítottuk. */
int run(const std::wstring& exe, const std::wstring& args, DWORD timeoutMs) {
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

std::wstring systemFile(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(dir) + L"\\" + name : std::wstring();
}

} // namespace

void cancelPackageWork() { SetEvent(cancelEvent()); }

const char* packageResultName(PackageResult r) {
    switch (r) {
    case PackageResult::Ok: return "ok";
    case PackageResult::Wrong: return "wrong";
    case PackageResult::Truncated: return "truncated";
    case PackageResult::Unreadable: return "unreadable";
    case PackageResult::WriteFailed: return "write_failed";
    case PackageResult::LoadFailed: return "load_failed";
    }
    return "unreadable";
}

PackageResult installPackage(const std::wstring& zip, const std::wstring& libraryDir, std::span<const TrustedLib> trusted,
                             const std::function<bool(const std::wstring&, std::string&)>& trial, std::string& why) {
    why.clear();
    const Locked f(zip);
    const uint64_t size = f.size();
    if (!f.ok() || size == 0) { why = "a kiválasztott fájl nem nyitható meg vagy üres"; return PackageResult::Unreadable; }
    const TrustedLib* lib = nullptr;
    for (const TrustedLib& t : trusted) if (size == t.zipBytes) lib = &t;
    if (!lib) {   // a mérete egyik elfogadott csomagé sem: a neve alapján félbemaradt letöltés, vagy más fájl
        const std::string name = u8Text(fs::path(zip).filename());
        why = "a fájl mérete " + std::to_string(size) + " bájt, ilyen elfogadott csomag nincs";
        return std::any_of(trusted.begin(), trusted.end(), [&](const TrustedLib& t) { return name == t.zipName && size < t.zipBytes; })
                   ? PackageResult::Truncated : PackageResult::Wrong;
    }
    const std::string sum = f.sha256();
    if (sum.empty()) { why = "a kiválasztott fájl nem olvasható végig"; return PackageResult::Unreadable; }
    if (sum != lib->zipSha256) { why = "a fájl összege más, SHA-256: " + sum; return PackageResult::Wrong; }

    std::error_code ec;
    const fs::path dir = libraryDir, tmp = dir / (L"uj-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    fs::create_directories(tmp, ec);
    struct Clean { const fs::path& p; ~Clean() { std::error_code e; fs::remove_all(p, e); } } clean{ tmp };
    if (!fs::is_directory(tmp, ec)) { why = "az adatmappa nem írható"; return PackageResult::WriteFailed; }
    // csak a könyvtár kell; a ZIP a zárolás miatt közben nem cserélhető ki
    const int k = run(systemFile(L"tar.exe"), L"-xf \"" + zip + L"\" -C \"" + tmp.wstring() + L"\" " + kDllName, 180000);
    const fs::path dll = tmp / kDllName;
    {
        const Locked d(dll.wstring());
        if (k != 0 || !d.ok() || d.size() != lib->bytes || d.sha256() != lib->sha256) {
            why = "a kibontás nem sikerült (kód " + std::to_string(k) + ")";
            return PackageResult::WriteFailed;
        }
    }
    if (!trial(dll.wstring(), why)) return PackageResult::LoadFailed;
    if (!MoveFileExW(dll.c_str(), (dir / kDllName).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        why = "a könyvtár nem tehető a helyére (" + std::to_string(GetLastError()) + ")";
        return PackageResult::WriteFailed;
    }
    return PackageResult::Ok;
}

LibLoad loadInstalledLibrary(std::span<const LibraryPlace> places, const std::wstring& marker, std::span<const TrustedLib> trusted,
                             const std::function<bool(const std::wstring&, std::string&)>& trial, aq_mpv::Api& api, std::string& why) {
    LibLoad result = LibLoad::Missing;
    why.clear();
    for (const LibraryPlace& p : places) {
        if (p.dir.empty()) continue;
        const std::wstring dll = (fs::path(p.dir) / kDllName).wstring();
        std::string here;
        const LibLoad r = loadMpvLibrary(dll, trusted, api, here, [&](const std::string& digest, std::string& bad) {
            if (!p.trial) return true;
            std::string tried;
            std::getline(std::ifstream(fs::path(marker)), tried);
            if (tried == digest) return true;
            if (!trial(dll, bad)) return false;
            std::error_code ec;
            fs::create_directories(fs::path(marker).parent_path(), ec);
            std::ofstream(fs::path(marker), std::ios::trunc) << digest << '\n';   // ha nem írható, legközelebb ismét kipróbáljuk
            return true;
        });
        if (r == LibLoad::Ok) return r;
        if (result == LibLoad::Missing) { result = r; why = here; }
    }
    return result;
}

std::string packageInfoJson(std::span<const TrustedLib> trusted, const char* state) {
    if (trusted.empty()) return "null";
    const TrustedLib& t = trusted.front();
    const auto q = [](const char* s) { return Film::quote(s); };
    return "{\"state\":" + q(state) + ",\"file\":" + q(t.zipName) + ",\"version\":" + q(t.version) + ",\"bytes\":" + std::to_string(t.zipBytes) +
           ",\"source\":" + q(t.source) + ",\"license\":" + q(t.license) + ",\"pageUrl\":" + q(t.pageUrl) + ",\"helpUrl\":" + q(t.helpUrl) + "}";
}

bool trialInOwnProcess(const std::wstring& dll, std::string& why) {
    std::wstring exe(32768, L'\0');
    exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
    const int k = exe.empty() ? -1 : run(exe, std::wstring(kVideoTrialArg) + L" \"" + dll + L"\"", 30000);
    if (k != 0) why = "a könyvtár próbabetöltése nem sikerült (kód " + std::to_string(k) + ")";
    return k == 0;
}

int runVideoTrial(const std::wstring& dll, std::span<const TrustedLib> trusted) {
    quietRuntime(L"");
    aq_mpv::Api api;
    std::string why;
    if (loadMpvLibrary(dll, trusted, api, why) != LibLoad::Ok) return 2;
    aq_mpv::Handle* h = api.create();
    if (!h) return 3;
    for (const auto& [k, v] : { std::pair{ "config", "no" }, { "load-scripts", "no" }, { "terminal", "no" }, { "vo", "null" }, { "ao", "null" } })
        api.set_option_string(h, k, v);
    if (api.initialize(h) < 0) return 4;
    char* s = api.get_property_string(h, "decoder-list");
    const std::string list = s ? s : "";
    if (s) api.free(s);
    api.terminate_destroy(h);
    return list.find("\"codec\":\"h264\"") != std::string::npos ? 0 : 5;
}

} // namespace aq_video
