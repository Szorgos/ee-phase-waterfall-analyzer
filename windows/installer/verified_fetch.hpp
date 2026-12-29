#pragma once
/**
 * @file verified_fetch.hpp
 * @brief Letöltött külső telepítő védett kezelése az Aqulify telepítőjében.
 *
 * Miért kell: a telepítő rendszergazdai jogon fut, ezért amit elindít, az is azon fut. Ha a letöltött fájl olyan
 * mappában van, amelyet egy átlagos jogú program is írhat, az a letöltés és az indítás között kicserélheti a fájlt,
 * vagy DLL-t tehet mellé. Ez a fejléc ezt zárja ki:
 *
 *  1. WorkDir: új, véletlen nevű mappa a %ProgramData% gyökerében, nem örökölt jogosultsággal (csak a SYSTEM és a
 *     Rendszergazdák csoport). Ha a név már létezik, vagy a kész mappa jogosultsága nem az elvárt, nincs mappa.
 *  2. fetchToFile: csak https:// cím, méretkorláttal és teljes időkorláttal.
 *  3. LockedFile: a fájl írást, törlést és átnevezést kizáró megosztással nyílik meg, és az ellenőrzéstől az
 *     elindított program kilépéséig nyitva marad: az ellenőrzött és az elindított tartalom így ugyanaz.
 *  4. Ellenőrzés: rögzített méret és SHA-256 (checkPinned), illetve aláírás és aláírónév (checkSignature).
 *  5. runLocked: indítás CreateProcessW-vel, teljes útvonallal, kizárólag zárolt fájlra; az elindított program
 *     ideiglenes mappája (TEMP/TMP) is a védett munkamappán belül van (WorkDir::makeTemp).
 *
 * Ismert korlátok: az elindított program gyerekfolyamatait nem fogjuk össze (nincs Job Object), ezért időkorlátnál
 * csak maga a program áll le; a megszakadt telepítés után ottmaradt munkamappát csak a következő telepítés törli, és
 * csak egy nap után (removeStaleWorkDirs, install_ops.hpp); a 3010-es
 * („újraindítás kell”) kilépési kódot nem kezeljük külön.
 *
 * Minden hiba zárt: bármelyik lépés bukásánál a hívó hibakódot kap, és semmi nem indul el.
 * A fejléc nem függ a telepítő szövegeitől és felületétől. Teszt: src/test_verified_fetch.cpp.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>
#include <shlobj.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>

#include "../common/win_download.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <functional>
#include <string>
#include <vector>

namespace aether_setup::fetch {

enum class Error {
    None,
    BadUrl,     // nem https:// cím
    WorkDir,    // a védett munkamappa nem jött létre
    Download,   // hálózati hiba vagy megszakítás
    TooLarge,   // a válasz nagyobb a megengedettnél
    Open,       // a fájl nem nyitható meg zárolva (vagy nem közönséges fájl)
    Size,       // a méret nem a rögzített
    Hash,       // a SHA-256 nem a rögzített
    Signature,  // nincs érvényes, megbízható aláírás
    Signer,     // az aláíró nincs az engedélyezettek között
    Launch,     // a program nem indítható
    Timeout,    // a letöltés vagy a program nem ért véget időben (megszakítottuk, illetve leállítottuk)
    NoExitCode, // a program lefutott, de a kilépési kódja nem olvasható ki (sikernek nem számít)
};

inline const char* errorName(Error e) {
    switch (e) {
        case Error::None: return "None";
        case Error::BadUrl: return "BadUrl";
        case Error::WorkDir: return "WorkDir";
        case Error::Download: return "Download";
        case Error::TooLarge: return "TooLarge";
        case Error::Open: return "Open";
        case Error::Size: return "Size";
        case Error::Hash: return "Hash";
        case Error::Signature: return "Signature";
        case Error::Signer: return "Signer";
        case Error::Launch: return "Launch";
        case Error::Timeout: return "Timeout";
        case Error::NoExitCode: return "NoExitCode";
    }
    return "?";
}

// ------------------------------------------------------------------ védett munkamappa

/** Csak a SYSTEM és a Rendszergazdák: teljes hozzáférés; a szülő jogosultságai nem öröklődnek (P); tulajdonos: Rendszergazdák. */
inline constexpr const wchar_t* kProtectedSddl = L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";
inline constexpr const wchar_t* kWorkDirPrefix = L"Aqulify-telepito-";

inline bool isAdminSid(PSID sid) {
    return sid && IsValidSid(sid) && (IsWellKnownSid(sid, WinLocalSystemSid) || IsWellKnownSid(sid, WinBuiltinAdministratorsSid));
}

/**
 * Igaz, ha a mappa valódi mappa (nem csatolási pont), a jogosultsága nem öröklött, a tulajdonosa és minden
 * hozzáférési bejegyzése a SYSTEM vagy a Rendszergazdák csoport. Jogosultságot nem tároló köteten (FAT) hamis.
 */
inline bool isProtectedDir(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr,
                              &dacl, nullptr, &sd) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    SECURITY_DESCRIPTOR_CONTROL ctl = 0;
    DWORD rev = 0;
    ACL_SIZE_INFORMATION info{};
    // Hiányzó (NULL) hozzáférési lista mindenkinek mindent megengedne
    if (GetSecurityDescriptorControl(sd, &ctl, &rev) && (ctl & SE_DACL_PROTECTED) && dacl && isAdminSid(owner) &&
        GetAclInformation(dacl, &info, sizeof(info), AclSizeInformation) && info.AceCount > 0) {
        ok = true;
        for (DWORD i = 0; i < info.AceCount && ok; ++i) {
            void* ace = nullptr;
            if (!GetAce(dacl, i, &ace) || static_cast<ACE_HEADER*>(ace)->AceType != ACCESS_ALLOWED_ACE_TYPE ||
                !isAdminSid(&static_cast<ACCESS_ALLOWED_ACE*>(ace)->SidStart)) {
                ok = false;
            }
        }
    }
    LocalFree(sd);
    return ok;
}

/** Mappa törlése tartalmastul; csatolási pontot nem követ. Ami használatban van, újraindításkor törlődik; ami már nincs meg, nem kerül arra a listára. */
inline void removeTree(const std::wstring& dir) {
    const auto later = [](const std::wstring& p) {
        if (const DWORD e = GetLastError(); e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) MoveFileExW(p.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    };
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            const std::wstring p = dir + L"\\" + name;
            const bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const bool isLink = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (isDir && !isLink) {
                removeTree(p);
            } else if (isDir) {
                RemoveDirectoryW(p.c_str());
            } else {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                if (!DeleteFileW(p.c_str())) later(p);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!RemoveDirectoryW(dir.c_str())) later(dir);
}

inline std::wstring programDataDir() {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &p)) && p) out = p;
    if (p) CoTaskMemFree(p);
    return out;
}

/** Védett, egyszer használatos munkamappa; a megszűnésekor (vagy a remove() hívásakor) tartalmastul törlődik. */
class WorkDir {
public:
    WorkDir() = default;
    WorkDir(const WorkDir&) = delete;
    WorkDir& operator=(const WorkDir&) = delete;
    ~WorkDir() { remove(); }

    /** Új mappa a %ProgramData% gyökerében. Hamis: nincs mappa, a hívó nem tölthet le. */
    bool create() { return createIn(programDataDir()); }

    bool createIn(const std::wstring& base) {
        unsigned char rnd[16];
        if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, rnd, sizeof(rnd), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) return false;
        static const wchar_t* kHex = L"0123456789abcdef";
        std::wstring name = kWorkDirPrefix;
        for (unsigned char b : rnd) {
            name += kHex[b >> 4];
            name += kHex[b & 15];
        }
        return createNamed(base, name);
    }

    /** A név rögzítése csak a teszthez kell; élesben a createIn véletlen nevet ad. */
    bool createNamed(const std::wstring& base, const std::wstring& name) {
        remove();
        if (base.empty() || name.empty()) return false;
        const std::wstring p = base + L"\\" + name;
        if (!makeProtected(p)) return false;
        path_ = p;
        if (!isProtectedDir(p)) {
            remove();
            return false;
        }
        return true;
    }

    /**
     * Ideiglenes mappa az elindított programnak (TEMP/TMP), a munkamappán belül, ugyanazzal a védelemmel. Enélkül a
     * külső telepítő a felhasználó saját, bárki által írható ideiglenes mappájába csomagolná ki, amit aztán
     * rendszergazdai jogon betölt. Üres szöveg: nem jött létre (a hívó ne indítson semmit).
     */
    std::wstring makeTemp() {
        if (path_.empty()) return {};
        const std::wstring p = path_ + L"\\temp";
        if (isProtectedDir(p)) return p;
        if (!makeProtected(p) || !isProtectedDir(p)) return {};
        return p;
    }

    void remove() {
        if (path_.empty()) return;
        removeTree(path_);
        path_.clear();
    }

    bool valid() const { return !path_.empty(); }
    const std::wstring& path() const { return path_; }
    std::wstring file(const std::wstring& name) const { return path_ + L"\\" + name; }

private:
    /** Új mappa a rögzített jogosultsággal, egy lépésben. Létező névnél hibázik: más által előkészített mappát nem veszünk át. */
    static bool makeProtected(const std::wstring& p) {
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kProtectedSddl, SDDL_REVISION_1, &sd, nullptr)) return false;
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = sd;
        const BOOL made = CreateDirectoryW(p.c_str(), &sa);
        LocalFree(sd);
        return made != FALSE;
    }

    std::wstring path_;
};

// ------------------------------------------------------------------ letöltés

/** Csak a https:// séma fogadható el (a közös downloadFile a http://-t is letöltené). */
inline bool isHttpsUrl(const std::wstring& url) {
    static const wchar_t kPrefix[] = L"https://";
    const size_t n = 8;
    if (url.size() <= n) return false;
    for (size_t i = 0; i < n; ++i)
        if (static_cast<wchar_t>(towlower(url[i])) != kPrefix[i]) return false;
    return iswalnum(url[n]) != 0;
}

inline bool overCap(uint64_t got, uint64_t total, uint64_t maxBytes) { return got > maxBytes || total > maxBytes; }

/** A teljes letöltés időkorlátja. A legnagyobb letöltött fájl kb. 12 MB: ez 10 perc alatt 20 kB/s-mal is lejön. */
inline constexpr uint64_t kFetchTimeoutMs = 10ull * 60 * 1000;

/** Lejárt-e a korlát (a kezdet és a mostani idő ezredmásodpercben; 0 korlát: nincs korlát). */
inline bool pastDeadline(uint64_t startMs, uint64_t nowMs, uint64_t limitMs) {
    return limitMs != 0 && nowMs >= startMs && nowMs - startMs > limitMs;
}

/**
 * A letöltés közbeni megállási okok egy helyen (méretkorlát, teljes időkorlát, megszakítás), hogy hálózat nélkül is
 * tesztelhetők legyenek. A mustStop minden beolvasott darab után hívódik; a result a letöltő visszatérési értékéből
 * és a megjegyzett okból adja a végeredményt (a méret- és az időkorlát erősebb a puszta „nem sikerült”-nél).
 */
struct FetchGuard {
    uint64_t maxBytes = 0;
    uint64_t startMs = 0;
    uint64_t limitMs = 0;
    bool tooLarge = false;
    bool timedOut = false;

    bool mustStop(uint64_t got, uint64_t total, uint64_t nowMs, bool cancelled) {
        if (overCap(got, total, maxBytes)) tooLarge = true;
        if (pastDeadline(startMs, nowMs, limitMs)) timedOut = true;
        return tooLarge || timedOut || cancelled;
    }

    Error result(bool downloaded) const {
        if (tooLarge) return Error::TooLarge;
        if (timedOut) return Error::Timeout;
        return downloaded ? Error::None : Error::Download;
    }
};

/**
 * HTTPS letöltés méretkorláttal és teljes időkorláttal. A WinHTTP alapbeállítása a https → http átirányítást nem
 * követi; a tartalomról ettől függetlenül a hívó rögzített ellenőrzőösszege dönt.
 * Az időkorlátot a letöltés minden beolvasott darab után nézi; adat nélkül egy-egy olvasás a közös letöltő saját
 * korlátjáig (kDownloadTimeoutMs) vár, tehát lassan csepegő kapcsolat sem tarthatja a telepítőt a végtelenségig.
 */
inline Error fetchToFile(const std::wstring& url, const std::wstring& dest, uint64_t maxBytes,
                         std::function<void(uint64_t, uint64_t)> progress, const std::atomic<bool>* cancel,
                         uint64_t totalTimeoutMs = kFetchTimeoutMs) {
    if (!isHttpsUrl(url)) return Error::BadUrl;
    std::atomic<bool> stop{false};
    FetchGuard guard{ maxBytes, GetTickCount64(), totalTimeoutMs };
    const bool ok = ee_analyzer::win::downloadFile(
        url, dest,
        [&](uint64_t got, uint64_t total) {
            if (guard.mustStop(got, total, GetTickCount64(), cancel && cancel->load())) stop.store(true);
            if (progress) progress(got, total);
        },
        &stop);
    const Error e = guard.result(ok);
    if (e == Error::TooLarge || e == Error::Timeout) DeleteFileW(dest.c_str());
    return e;
}

// ------------------------------------------------------------------ zárolt fájl

/**
 * Olvasásra megnyitott fájl, amelyet a nyitva tartás alatt más nem írhat, nem törölhet és nem nevezhet át
 * (a megosztás csak olvasást enged). Szimbolikus hivatkozást és mappát nem fogad el.
 */
class LockedFile {
public:
    LockedFile() = default;
    LockedFile(const LockedFile&) = delete;
    LockedFile& operator=(const LockedFile&) = delete;
    ~LockedFile() { close(); }

    bool open(const std::wstring& path) {
        close();
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION bi{};
        if (!GetFileInformationByHandle(h, &bi) ||
            (bi.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            CloseHandle(h);
            return false;
        }
        h_ = h;
        path_ = path;
        return true;
    }

    void close() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
        path_.clear();
    }

    bool valid() const { return h_ != INVALID_HANDLE_VALUE; }
    HANDLE handle() const { return h_; }
    const std::wstring& path() const { return path_; }

    /** A fájl mérete; hiba esetén UINT64_MAX (ami egyetlen rögzített mérettel sem egyezik). */
    uint64_t size() const {
        LARGE_INTEGER sz{};
        if (!valid() || !GetFileSizeEx(h_, &sz)) return UINT64_MAX;
        return static_cast<uint64_t>(sz.QuadPart);
    }

    /** A teljes tartalom SHA-256 kivonata a zárolt leírón át (kisbetűs hexa); hiba esetén üres. */
    std::string sha256() const {
        LARGE_INTEGER zero{};
        if (!valid() || !SetFilePointerEx(h_, zero, nullptr, FILE_BEGIN)) return {};
        ee_analyzer::Sha256 h;
        std::vector<char> buf(64 * 1024);
        for (;;) {
            DWORD r = 0;
            if (!ReadFile(h_, buf.data(), static_cast<DWORD>(buf.size()), &r, nullptr)) return {};
            if (r == 0) break;
            h.update(buf.data(), r);
        }
        return h.hexDigest();
    }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
    std::wstring path_;
};

// ------------------------------------------------------------------ rögzített méret és ellenőrzőösszeg

struct Pin {
    uint64_t size;        // bájt
    const char* sha256;   // 64 hexa jegy
};

inline bool isHexDigest(const char* s) {
    if (!s || std::strlen(s) != 64) return false;
    for (const char* p = s; *p; ++p) {
        const char c = *p;
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

/** Két 64 jegyű hexa kivonat egyezése, a kis- és nagybetűt nem megkülönböztetve. Hibás alakú bemenet soha nem egyezik. */
inline bool sameDigest(const std::string& a, const char* b) {
    if (!isHexDigest(a.c_str()) || !isHexDigest(b)) return false;
    for (size_t i = 0; i < 64; ++i) {
        const char x = a[i], y = b[i];
        const char lx = (x >= 'A' && x <= 'F') ? static_cast<char>(x - 'A' + 'a') : x;
        const char ly = (y >= 'A' && y <= 'F') ? static_cast<char>(y - 'A' + 'a') : y;
        if (lx != ly) return false;
    }
    return true;
}

/** A zárolt fájl pontosan a rögzített fájl-e (méret, majd SHA-256). */
inline Error checkPinned(const LockedFile& f, const Pin& pin) {
    if (!f.valid()) return Error::Open;
    if (pin.size == 0 || f.size() != pin.size) return Error::Size;
    return sameDigest(f.sha256(), pin.sha256) ? Error::None : Error::Hash;
}

/**
 * Letöltés, zárolás és ellenőrzés egyben. Siker esetén az `out` a letöltött fájlt zárolva tartja: a hívó ezt adja
 * tovább az indításnak, és csak utána zárja le. Hiba esetén a fájl törlődik, az `out` üres.
 * A méretkorlát maga a rögzített méret: ennél nagyobb válasz biztosan nem a várt fájl.
 */
inline Error fetchPinned(const std::wstring& url, const std::wstring& dest, const Pin& pin, LockedFile& out,
                         std::function<void(uint64_t, uint64_t)> progress, const std::atomic<bool>* cancel,
                         uint64_t totalTimeoutMs = kFetchTimeoutMs) {
    out.close();
    Error e = fetchToFile(url, dest, pin.size, std::move(progress), cancel, totalTimeoutMs);
    if (e != Error::None) return e;
    if (!out.open(dest)) {
        DeleteFileW(dest.c_str());
        return Error::Open;
    }
    e = checkPinned(out, pin);
    if (e != Error::None) {
        out.close();
        DeleteFileW(dest.c_str());
    }
    return e;
}

// ------------------------------------------------------------------ aláírás

struct Signature {
    bool trusted = false;            // a WinVerifyTrust sikerrel tért vissza
    bool revocationChecked = false;  // a siker a visszavonás-ellenőrzéssel együtt született
    LONG status = 0;                 // a WinVerifyTrust eredménye (az utolsó hívásé)
    std::wstring signer;             // az aláíró tanúsítvány „köznapi neve” (CN); csak megbízható aláírásnál van kitöltve
};

/**
 * Azt jelenti-e az eredmény, hogy a visszavonás ellenőrzése nem volt elvégezhető (a kiadó kiszolgálója nem érhető
 * el)? A visszavont tanúsítvány más kódot ad (CERT_E_REVOKED), az nem tartozik ide.
 */
inline bool isRevocationUnavailable(LONG status) {
    return status == static_cast<LONG>(CERT_E_REVOCATION_FAILURE) || status == static_cast<LONG>(CRYPT_E_REVOCATION_OFFLINE) ||
           status == static_cast<LONG>(CRYPT_E_NO_REVOCATION_CHECK);
}

/** Egy WinVerifyTrust-hívás a zárolt leírón, felület nélkül; `revocation`: a lánc visszavonás-ellenőrzésével-e. */
inline Signature verifyTrustOnce(const LockedFile& f, bool revocation) {
    Signature out;
    WINTRUST_FILE_INFO fi{};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = f.path().c_str();
    fi.hFile = f.handle();
    WINTRUST_DATA wd{};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = revocation ? WTD_REVOKE_WHOLECHAIN : WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = revocation ? WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT : WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    out.status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    if (out.status == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(wd.hWVTStateData);
        CRYPT_PROVIDER_SGNR* sg = pd ? WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0) : nullptr;
        CRYPT_PROVIDER_CERT* pc = sg ? WTHelperGetProvCertFromChain(sg, 0) : nullptr;
        if (pc && pc->pCert) {
            wchar_t name[512] = {};
            if (CertGetNameStringW(pc->pCert, CERT_NAME_ATTR_TYPE, 0, const_cast<char*>(szOID_COMMON_NAME), name, 512) > 1) {
                out.signer = name;
                out.trusted = true;
                out.revocationChecked = revocation;
            }
        }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    return out;
}

/**
 * A fájlba ágyazott Authenticode-aláírás ellenőrzése a zárolt leírón (felület nélkül, a tanúsítványlánc
 * visszavonás-ellenőrzésével). A lejárt, de érvényes időbélyeggel ellátott aláírást a Windows érvényesnek tekinti.
 *
 * Ha a visszavonás ellenőrzése nem végezhető el (nincs kapcsolat a kiadó kiszolgálójához), az aláírást visszavonás-
 * ellenőrzés nélkül is elfogadjuk (`allowUnavailableRevocation`). Indok: ezt a vizsgálatot csak rögzített kivonatú
 * fájlra használjuk, ott a kivonat már pontosan egy, előre megnézett fájlt enged át; az elérhetetlen kiszolgáló
 * ehhez nem ad kockázatot, a bukás viszont fölöslegesen venné el a telepítést. Ha a kiszolgáló elérhető, és a
 * tanúsítványt visszavonták, az aláírás továbbra sem fogadható el.
 */
inline Signature readSignature(const LockedFile& f, bool allowUnavailableRevocation = true) {
    if (!f.valid()) {
        Signature none;
        none.status = static_cast<LONG>(TRUST_E_NOSIGNATURE);
        return none;
    }
    Signature s = verifyTrustOnce(f, true);
    if (!s.trusted && allowUnavailableRevocation && isRevocationUnavailable(s.status)) s = verifyTrustOnce(f, false);
    return s;
}

/** Érvényes aláírás ÉS az aláíró neve betűre egyezik az engedélyezettek egyikével. Üres lista mindig hiba. */
inline Error checkSignature(const LockedFile& f, const std::vector<std::wstring>& allowedSigners) {
    if (!f.valid() || allowedSigners.empty()) return Error::Signature;
    const Signature s = readSignature(f);
    if (!s.trusted || s.signer.empty()) return Error::Signature;
    for (const auto& a : allowedSigners)
        if (!a.empty() && s.signer == a) return Error::None;
    return Error::Signer;
}

// ------------------------------------------------------------------ indítás

/**
 * A mostani környezet másolata úgy, hogy a TEMP és a TMP a megadott mappára mutat (CreateProcessW-nek, Unicode
 * blokként: „név=érték” sorok 0-val elválasztva, a végén még egy 0). A többi változó változatlan marad.
 */
inline std::vector<wchar_t> envBlockWithTemp(const std::wstring& tempDir) {
    std::vector<std::wstring> special, vars;   // a „=C:=…” alakú rejtett bejegyzések elöl maradnak
    if (LPWCH env = GetEnvironmentStringsW()) {
        for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
            const std::wstring entry = p;
            if (entry[0] == L'=') {
                special.push_back(entry);
                continue;
            }
            const std::wstring name = entry.substr(0, entry.find(L'='));
            if (_wcsicmp(name.c_str(), L"TEMP") == 0 || _wcsicmp(name.c_str(), L"TMP") == 0) continue;
            vars.push_back(entry);
        }
        FreeEnvironmentStringsW(env);
    }
    vars.push_back(L"TEMP=" + tempDir);
    vars.push_back(L"TMP=" + tempDir);
    // A Windows név szerint rendezett blokkot vár (kis- és nagybetűtől függetlenül)
    std::stable_sort(vars.begin(), vars.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.substr(0, a.find(L'=')).c_str(), b.substr(0, b.find(L'=')).c_str()) < 0;
    });
    std::vector<wchar_t> block;
    for (const auto* list : { &special, &vars })
        for (const auto& e : *list) {
            block.insert(block.end(), e.begin(), e.end());
            block.push_back(L'\0');
        }
    block.push_back(L'\0');
    return block;
}

/**
 * Program indítása teljes útvonallal és megvárása. timeoutMs: INFINITE, vagy ennyi idő után a folyamatot leállítjuk.
 * tempDir: ha nem üres, az elindított program TEMP és TMP változója erre a mappára mutat.
 * Csak a rendszer saját eszközeihez (pl. System32\tar.exe) hívható közvetlenül; letöltött fájlra a runLocked való.
 * Siker (Error::None) csak akkor, ha a program magától kilépett, ÉS a kilépési kódja kiolvasható volt.
 */
inline Error runProcess(const std::wstring& exe, const std::wstring& args, const std::wstring& cwd, DWORD timeoutMs,
                        DWORD* exitCode, bool noWindow, const std::wstring& tempDir = {}) {
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!args.empty()) cmd += L" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    std::vector<wchar_t> env;
    if (!tempDir.empty()) env = envBlockWithTemp(tempDir);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const DWORD flags = (noWindow ? CREATE_NO_WINDOW : 0) | (env.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT);
    if (!CreateProcessW(exe.c_str(), buf.data(), nullptr, nullptr, FALSE, flags, env.empty() ? nullptr : env.data(),
                        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
        return Error::Launch;
    }
    CloseHandle(pi.hThread);
    Error res = Error::None;
    if (WaitForSingleObject(pi.hProcess, timeoutMs) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
        res = Error::Timeout;
    } else {
        DWORD code = 0;
        if (!GetExitCodeProcess(pi.hProcess, &code)) res = Error::NoExitCode;
        else if (exitCode) *exitCode = code;
    }
    CloseHandle(pi.hProcess);
    return res;
}

/**
 * Az ellenőrzött, zárolt fájl indítása. Az útvonal magából a zárból jön, és a zár a program kilépéséig nyitva van:
 * a fájl közben nem cserélhető ki, és az őt tartalmazó mappa sem nevezhető át.
 */
inline Error runLocked(const LockedFile& f, const std::wstring& args, const std::wstring& cwd, DWORD timeoutMs,
                       DWORD* exitCode, const std::wstring& tempDir = {}) {
    if (!f.valid()) return Error::Launch;
    return runProcess(f.path(), args, cwd, timeoutMs, exitCode, false, tempDir);
}

} // namespace aether_setup::fetch
