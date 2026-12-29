/**
 * @file video_package_win.cpp
 * @brief A videókönyvtár betöltése és próbája (lásd video_package_win.hpp).
 */
#include "video_package_win.hpp"

#include <windows.h>

#include <filesystem>
#include <fstream>

#include "video_film.hpp"

namespace aq_video {

namespace fs = std::filesystem;

const char* packageResultName(PackageResult r) {
    switch (r) {
    case PackageResult::Ok: return "ok";
    case PackageResult::Wrong: return "wrong";
    case PackageResult::Truncated: return "truncated";
    case PackageResult::Unreadable: return "unreadable";
    case PackageResult::WriteFailed: return "write_failed";
    case PackageResult::LoadFailed: return "load_failed";
    case PackageResult::Offline: return "offline";
    case PackageResult::Cancelled: return "cancelled";
    }
    return "unreadable";
}

LibLoad loadInstalledLibrary(std::span<const LibraryPlace> places, const std::wstring& marker, std::span<const TrustedLib> trusted,
                             const std::function<bool(const std::wstring&, std::string&)>& trial, aq_mpv::Api& api, std::string& why) {
    LibLoad result = LibLoad::Missing;
    why.clear();
    for (const LibraryPlace& p : places) {
        if (p.dir.empty()) continue;
        const std::wstring dll = (fs::path(p.dir) / ee_analyzer::win::kVideoDll).wstring();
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
    const int k = exe.empty() ? -1 : package::run(exe, std::wstring(kVideoTrialArg) + L" \"" + dll + L"\"", 30000);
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
