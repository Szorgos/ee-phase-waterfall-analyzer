/**
 * @file open_with.hpp
 * @brief Az Aqulify a fájlkezelő „Megnyitás ezzel” listáján (zene és film), gépszinten.
 *
 * Csak a listára kerül fel: alapértelmezett programot nem állít, a kiterjesztések meglévő társítását nem írja át. Minden
 * kiterjesztés kulcsában egyetlen, a saját nevünket viselő érték van; az eltávolító csak ezt törli, a kulcsot magát csak
 * akkor, ha teljesen üres (tehát mi hoztuk létre).
 */
#pragma once

#include <windows.h>
#include <shlobj.h>

#include <string>

#include "install_ops.hpp"
#include "audio_types.hpp"
#include "video_types.hpp"

namespace aether_setup {

constexpr const wchar_t* kOpenProgId = L"Aqulify.Media";
constexpr const wchar_t* kOpenAppKey = L"Applications\\AqulifyGui.exe";

template <class Fn>
void forOpenExtensions(Fn&& fn) {
    for (const std::string e : ee_analyzer::player::kAudioExtensions) fn(L"." + std::wstring(e.begin(), e.end()));
    for (const std::string e : ee_analyzer::player::kVideoExtensions) fn(L"." + std::wstring(e.begin(), e.end()));
}

/** A kulcs törlése, ha nincs benne semmi. */
inline void regDeleteIfEmpty(HKEY root, const std::wstring& key) {
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return;
    DWORD subkeys = 1, values = 1;
    const bool empty = RegQueryInfoKeyW(k, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS &&
                       subkeys == 0 && values == 0;
    RegCloseKey(k);
    if (empty) RegDeleteKeyExW(root, key.c_str(), KEY_WOW64_64KEY, 0);
}

/** notify: a fájlkezelő értesítése (a tesztben nem kell). */
inline void unregisterOpenWith(HKEY root = HKEY_LOCAL_MACHINE, const std::wstring& classes = kClassesKey, bool notify = true) {
    forOpenExtensions([&](const std::wstring& ext) {
        const std::wstring key = classes + L"\\" + ext, list = key + L"\\OpenWithProgids";
        regDeleteValue(root, list.c_str(), kOpenProgId);
        regDeleteIfEmpty(root, list);
        regDeleteIfEmpty(root, key);
    });
    regDeleteTree(root, (classes + L"\\" + kOpenProgId).c_str());
    regDeleteTree(root, (classes + L"\\" + kOpenAppKey).c_str());
    if (notify) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

/** guiExe: az ablak programja (AqulifyGui.exe). Frissítéskor előbb a régi bejegyzések tűnnek el. */
inline bool registerOpenWith(const std::wstring& guiExe, HKEY root = HKEY_LOCAL_MACHINE, const std::wstring& classes = kClassesKey, bool notify = true) {
    unregisterOpenWith(root, classes, false);
    const std::wstring command = L"\"" + guiExe + L"\" \"%1\"", icon = guiExe + L",0";
    const std::wstring prog = classes + L"\\" + kOpenProgId, app = classes + L"\\" + kOpenAppKey;
    bool ok = regWriteString(root, prog.c_str(), nullptr, L"Aqulify");
    for (const std::wstring& k : { prog, app }) {
        ok = regWriteString(root, k.c_str(), L"FriendlyAppName", L"Aqulify") && ok;
        ok = regWriteString(root, (k + L"\\DefaultIcon").c_str(), nullptr, icon) && ok;
        ok = regWriteString(root, (k + L"\\shell\\open").c_str(), L"MultiSelectModel", L"Player") && ok;
        ok = regWriteString(root, (k + L"\\shell\\open\\command").c_str(), nullptr, command) && ok;
    }
    forOpenExtensions([&](const std::wstring& ext) {
        ok = regWriteString(root, (app + L"\\SupportedTypes").c_str(), ext.c_str(), L"") && ok;
        ok = regWriteString(root, (classes + L"\\" + ext + L"\\OpenWithProgids").c_str(), kOpenProgId, L"") && ok;
    });
    if (!ok) unregisterOpenWith(root, classes, false);   // félig bejegyezve ne maradjon
    if (notify) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

} // namespace aether_setup
