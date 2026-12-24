#pragma once
/**
 * @file plugin_reboot.hpp
 * @brief „A gépet újra kell indítani” jelzés a csendes frissítés után; a telepítő írja, a motor olvassa.
 *
 * Ha frissítéskor a hangszolgáltatás nem indítható újra, a régi plugin betöltve maradhat, és a beállítások nem hatnak a
 * hangra. A varázsló ezt a záró oldalán kiírja, a csendes frissítésnek (/S /launch) viszont nincs ablaka: jelzést hagy,
 * és a motor az indulásakor a tálcaikon értesítésében írja ki.
 *
 * A jelzés illékony (REG_OPTION_VOLATILE) kulcs: a Windows az újraindításkor magától eldobja, tehát pont addig él, amíg
 * a teendő fennáll, és nem kell hozzá se időbélyeg, se utólagos törlés (a motornak a HKLM-hez nincs is írási joga).
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

namespace ee_analyzer::win {

constexpr const wchar_t* kPluginRebootParent = L"Software\\Aqulify";
constexpr const wchar_t* kPluginRebootSubkey = L"PluginNeedsReboot";

/** A jelzés kiírása (needed) vagy törlése. Igaz, ha a kért állapot állt be. */
inline bool setPluginReboot(bool needed, HKEY root = HKEY_LOCAL_MACHINE, const wchar_t* parent = kPluginRebootParent) {
    HKEY p = nullptr, k = nullptr;
    // A szülőkulcs külön, tartósan: a RegCreateKeyExW a hiányzó köztes kulcsokat is illékonyan hozná létre
    if (RegCreateKeyExW(root, parent, 0, nullptr, 0, KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, nullptr, &p, nullptr) != ERROR_SUCCESS)
        return false;
    LONG r;
    if (needed) {
        r = RegCreateKeyExW(p, kPluginRebootSubkey, 0, nullptr, REG_OPTION_VOLATILE, KEY_QUERY_VALUE | KEY_WOW64_64KEY, nullptr, &k, nullptr);
        if (r == ERROR_SUCCESS) RegCloseKey(k);
    } else {
        r = RegDeleteKeyExW(p, kPluginRebootSubkey, KEY_WOW64_64KEY, 0);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(p);
    return r == ERROR_SUCCESS;
}

/** Hagyott-e jelzést egy csendes frissítés, amióta a Windows elindult. Olvasási jog elég hozzá. */
inline bool pluginRebootPending(HKEY root = HKEY_LOCAL_MACHINE, const wchar_t* parent = kPluginRebootParent) {
    HKEY k = nullptr;
    const std::wstring key = std::wstring(parent) + L"\\" + kPluginRebootSubkey;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

/**
 * Egy értesítés, amelyet addig próbálunk kitenni, amíg a tálca el nem fogadja: bejelentkezéskor a motor a tálca előtt is
 * elindulhat, és olyankor az első kísérlet elveszne. Futásonként egyszer jelenik meg.
 */
class PendingNotice {
public:
    explicit PendingNotice(bool pending) : pending_(pending) {}
    template <class Show> void tick(Show&& show) {
        if (pending_ && show()) pending_ = false;
    }

private:
    bool pending_;
};

} // namespace ee_analyzer::win
