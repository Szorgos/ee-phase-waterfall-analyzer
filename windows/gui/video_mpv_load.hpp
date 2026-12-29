#pragma once
/**
 * @file video_mpv_load.hpp
 * @brief A libmpv-2.dll ellenőrzött betöltése: csak olyan fájl töltődik be, amelynek az SHA-256 összege a programba épített
 *        listán van (video_trusted_libs.hpp). A fájl a kiadótól jön: a felhasználó vagy a telepítő tölti le. Az Aqulify nem
 *        terjeszti; a két helye: common/video_place.hpp.
 *
 * - A fájl az ellenőrzés és a betöltés alatt írás, törlés és átnevezés ellen zárolva van: az töltődik be, amit megmértünk.
 * - A könyvtár függőségei csak a saját mappájából és a System32-ből jöhetnek, a PATH-ból és a munkamappából nem.
 */
#include <windows.h>
#include <crtdbg.h>
#include <stdlib.h>

#include <cstdio>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "mpv_api.hpp"
#include "sha256.hpp"
#include "video_trusted_libs.hpp"

namespace aq_video {

/**
 * A könyvtár belső hibájánál (a hivatalos kiadásban az ellenőrzések élnek, és leállítják a programot) ne nyíljon a rendszer
 * hibaablaka; az ok a log fájl végére kerül (üres név: a szabványos hibakimenetre). A libmpv és a program ugyanazt a rendszer-
 * szintű futtatókönyvtárat (UCRT) használja, ezért a beállítás a könyvtárra is érvényes. A betöltés előtt kell hívni.
 */
inline void quietRuntime(const std::wstring& log) {
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    if (!log.empty() && _wfreopen(log.c_str(), L"a", stderr)) std::setvbuf(stderr, nullptr, _IONBF, 0);
}

enum class LibLoad { Ok, Missing, Unknown, Incomplete, WrongVersion };

/** approve: az egyező összeg után, a betöltés előtt hívódik, amíg a fájl zárolva van; hamisra a könyvtár nem töltődik be. */
inline LibLoad loadMpvLibrary(const std::wstring& path, std::span<const TrustedLib> trusted, aq_mpv::Api& api, std::string& why,
                              const std::function<bool(const std::string& digest, std::string& why)>& approve = {}) {
    const HANDLE f = path.empty() ? INVALID_HANDLE_VALUE
                                  : CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                                FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (f == INVALID_HANDLE_VALUE) { why = "nincs meg a fájl, vagy éppen írják"; return LibLoad::Missing; }
    struct Close { HANDLE h; ~Close() { CloseHandle(h); } } close{ f };
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(f, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        why = "nem rendes fájl";
        return LibLoad::Unknown;
    }
    ee_analyzer::Sha256 sum;
    std::vector<char> buf(1 << 20);
    for (DWORD n = 0;;) {
        if (!ReadFile(f, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) { why = "nem olvasható"; return LibLoad::Missing; }
        if (n == 0) break;
        sum.update(buf.data(), n);
    }
    const std::string digest = sum.hexDigest();
    bool known = false;
    for (const TrustedLib& t : trusted) known = known || digest == t.sha256;
    if (!known) { why = "ismeretlen változat, SHA-256: " + digest; return LibLoad::Unknown; }
    if (approve && !approve(digest, why)) return LibLoad::Incomplete;

    const HMODULE so = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!so) { why = "nem tölthető be (" + std::to_string(GetLastError()) + ")"; return LibLoad::Incomplete; }
    aq_mpv::Api found;
    LibLoad r = LibLoad::Ok;
    if (!found.bind([so](const char* name) { return reinterpret_cast<void*>(GetProcAddress(so, name)); }, why)) r = LibLoad::Incomplete;
    else if (const unsigned long v = found.client_api_version(); v >> 16 != 2) {
        why = "más főverzió: " + std::to_string(v >> 16);
        r = LibLoad::WrongVersion;
    }
    if (r != LibLoad::Ok) { FreeLibrary(so); return r; }
    api = found;   // a könyvtár a program végéig betöltve marad
    return LibLoad::Ok;
}

} // namespace aq_video