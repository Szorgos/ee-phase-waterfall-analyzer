#pragma once
/**
 * @file install_ops.hpp
 * @brief Az Aqulify telepítő műveletei (felhasználói felülettől független rész).
 *
 *  - beágyazott fájlok kicsomagolása
 *  - Equalizer APO felismerése, letöltése, a plugin bemásolása és beillesztése a config.txt-be (Include:)
 *  - parancsikonok, automatikus indítás, "Programok és szolgáltatások" bejegyzés
 *  - mindezek visszavonása eltávolításkor
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shldisp.h>
#include <exdisp.h>
#include <shlguid.h>
#include <winhttp.h>
#include <tlhelp32.h>
#include "../common/browser_data.hpp"
#include "../common/plugin_reboot.hpp"
#include "../common/win_download.hpp"
#include "verified_fetch.hpp"
#include "eqapo_source.hpp"
#include "audio_service.hpp"
#include <cwctype>

#include "aq_i18n.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace aether_setup {

constexpr const wchar_t* kAppName = L"Aqulify";
#ifndef AQULIFY_VERSION
#define AQULIFY_VERSION "0.0.0"
#endif
#define AQ_WIDEN2(x) L##x
#define AQ_WIDEN(x) AQ_WIDEN2(x)
constexpr const wchar_t* kVersion = AQ_WIDEN(AQULIFY_VERSION);
constexpr const wchar_t* kPublisher = L"Szorgos";
constexpr const wchar_t* kUninstallKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Aqulify";
constexpr const wchar_t* kAppKey = L"Software\\Aqulify";
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kEngineWindowClass = L"AqulifyEngineWnd";
constexpr const wchar_t* kEqApoKey = L"SOFTWARE\\EqualizerAPO";
constexpr const wchar_t* kIncludeLine = L"Include: Aqulify.txt";
constexpr const wchar_t* kIncludeComment = L"# Aqulify (a telepítő adta hozzá, eltávolításkor törlődik)";
// Az Equalizer APO telepítőjének letöltési címei, rögzített kivonata és a kézi telepítés hivatkozása: eqapo_source.hpp

using Logger = std::function<void(const std::wstring&)>;

// ------------------------------------------------------------------ általános segédek

inline std::wstring joinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a.back() == L'\\' || a.back() == L'/') return a + b;
    return a + L"\\" + b;
}

inline std::wstring parentDir(const std::wstring& p) {
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? std::wstring() : p.substr(0, s);
}

inline bool fileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

inline bool dirExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

inline bool createDirs(const std::wstring& p) {
    return SHCreateDirectoryExW(nullptr, p.c_str(), nullptr) == ERROR_SUCCESS || dirExists(p);
}

inline std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) out = p;
    if (p) CoTaskMemFree(p);
    return out;
}

inline std::wstring regReadString(HKEY root, const wchar_t* key, const wchar_t* value, REGSAM view = KEY_WOW64_64KEY) {
    HKEY k;
    if (RegOpenKeyExW(root, key, 0, KEY_READ | view, &k) != ERROR_SUCCESS) return {};
    wchar_t buf[2048];
    DWORD size = sizeof(buf), type = 0;
    std::wstring out;
    if (RegQueryValueExW(k, value, nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
        out.assign(buf, size / sizeof(wchar_t));
        while (!out.empty() && out.back() == L'\0') out.pop_back();
    }
    RegCloseKey(k);
    return out;
}

inline bool regWriteString(HKEY root, const wchar_t* key, const wchar_t* name, const std::wstring& v) {
    HKEY k;
    if (RegCreateKeyExW(root, key, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()),
                                  static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

inline bool regWriteDword(HKEY root, const wchar_t* key, const wchar_t* name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(root, key, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

inline void regDeleteValue(HKEY root, const wchar_t* key, const wchar_t* name) {
    HKEY k;
    if (RegOpenKeyExW(root, key, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS) {
        RegDeleteValueW(k, name);
        RegCloseKey(k);
    }
}

inline void regDeleteTree(HKEY root, const wchar_t* key) {
    RegDeleteTreeW(root, key);
    RegDeleteKeyExW(root, key, KEY_WOW64_64KEY, 0);
}

inline bool readFileBytes(const std::wstring& path, std::vector<char>& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    GetFileSizeEx(f, &sz);
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD r = 0;
    const bool ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &r, nullptr) && r == out.size());
    CloseHandle(f);
    return ok;
}

inline bool writeFileBytes(const std::wstring& path, const void* data, size_t len) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    const bool ok = len == 0 || (WriteFile(f, data, static_cast<DWORD>(len), &w, nullptr) && w == len);
    CloseHandle(f);
    return ok;
}

inline bool scheduleRebootDelete(const std::wstring& p);
inline bool rebootDeleteAllowed(const std::wstring& dir);

/**
 * Fájl cseréje akkor is, ha egy futó folyamat (pl. audiodg.exe) betöltve tartja:
 * a zárolt fájl átnevezhető, így a régi példány "félreáll", az új a helyére kerül.
 * A félretett példány újraindításkori törlése útvonalra szól, ezért csak a Program Files ágaiban jegyezzük be
 * (lásd rebootDeleteAllowed); egyéni telepítési helyen a fájl a helyén marad, és az eltávolító törli.
 */
inline bool replaceFile(const std::wstring& dst, const void* data, size_t len, Logger log, bool* setAside = nullptr) {
    if (setAside) *setAside = false;
    if (writeFileBytes(dst, data, len)) return true;
    if (!fileExists(dst)) return false;
    const std::wstring aside = dst + L".old-" + std::to_wstring(GetTickCount64());
    if (!MoveFileExW(dst.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
    const bool scheduled = rebootDeleteAllowed(parentDir(dst)) && scheduleRebootDelete(aside);
    if (log)
        log(aq_i18n::fmtw(scheduled ? aq_i18n::Msg::ops_fileAside : aq_i18n::Msg::ops_fileAsideKept, { { "path", aq_i18n::narrow(aside) } }));
    if (setAside) *setAside = true;
    return writeFileBytes(dst, data, len);
}

/**
 * A Windows hangszolgáltatás (Audiosrv) újraindítása. Az audiodg.exe a régi plugint tartja betöltve, amíg él:
 * enélkül frissítés után a régi plugin futna tovább, és nem látná az új motor beállításait (a gép
 * újraindításáig). Az újraindítás alatt a hang egy pillanatra megszakad. A futó függő szolgáltatásokat (pl. Realtek)
 * is újraindítja, és hiba esetén is visszaindít mindent (audio_service.hpp).
 * @return true, ha a hangszolgáltatás tényleg újraindult, tehát az új plugin töltődik be; false: a gép újraindítása kell.
 */
inline bool restartAudioService(Logger log, const audiosvc::Ops& ops = audiosvc::systemOps()) {
    const audiosvc::Result r = audiosvc::restart(ops);
    if (log) {
        std::wstring line = aq_i18n::trw(r.ok ? aq_i18n::Msg::ops_audioRestarted : aq_i18n::Msg::ops_audioRestartFailed);
        if (!r.ok) line += L" [" + r.what + L": " + std::to_wstring(r.error) + L"]";
        log(line);
    }
    return r.ok;
}

// ------------------------------------------------------------------ újraindításkori törlés
/**
 * Az újraindításkori törlés a Windows listájára ÚTVONALAT jegyez be, amelyet a rendszer csak a következő induláskor,
 * rendszerjogon old fel. Ha az útvonal valamelyik mappáját addig átlagos jogú program hivatkozásra cserélheti, a
 * bejegyzés idegen fájlra mutathat. Ezért a deleteTree és a replaceFile csak ott ütemez, ahol ilyen csere nem
 * lehetséges: a Program Files ágaiban (rebootDeleteAllowed). Máshol a zárolt fájl a helyén marad, és a hívó ezt kiírja.
 * (A letöltések védett munkamappája – verified_fetch.hpp – külön eset: azt csak a rendszergazda írhatja.)
 */
using RebootDeleteFn = bool (*)(const std::wstring&);

inline bool rebootDeleteReal(const std::wstring& p) { return MoveFileExW(p.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT) != 0; }

/** A bejegyzés egyetlen belépési pontja a törlő függvényekben; a teszt lecseréli, hogy a gép valódi listájához ne nyúljon. */
inline RebootDeleteFn& rebootDeleteHook() {
    static RebootDeleteFn fn = &rebootDeleteReal;
    return fn;
}

inline bool scheduleRebootDelete(const std::wstring& p) { return rebootDeleteHook()(p); }

/** A `path` a `root` mappán belül van-e (nem maga a gyökér). Szöveges vizsgálat a teljes, „..” nélküli útvonalon. */
inline bool isInsideDir(const std::wstring& path, const std::wstring& root) {
    if (path.empty() || root.empty()) return false;
    auto full = [](const std::wstring& p) {
        wchar_t buf[MAX_PATH * 2];
        const DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 2, buf, nullptr);
        std::wstring out = (n > 0 && n < MAX_PATH * 2) ? std::wstring(buf, n) : std::wstring();
        while (out.size() > 3 && out.back() == L'\\') out.pop_back();
        return out;
    };
    const std::wstring p = full(path), r = full(root);
    if (p.empty() || r.empty() || p.size() <= r.size() + 1 || p[r.size()] != L'\\') return false;
    return CompareStringOrdinal(p.c_str(), static_cast<int>(r.size()), r.c_str(), static_cast<int>(r.size()), TRUE) == CSTR_EQUAL;
}

/**
 * Ütemezhető-e újraindításkori törlés ebben a mappában: csak a Program Files ágaiban, ahol átlagos jogú program nem
 * írhat. Minden más helyen (pl. %ProgramData%\Aqulify, a felhasználó saját mappái, egyéni telepítési hely) nem.
 * Szöveges vizsgálat: a mappatörlő a megnyitott mappa TÉNYLEGES helyével hívja (lásd deleteTreeImpl), nem a kapott
 * útvonallal, így egy hivatkozáson át a Program Files alá „látszó” mappa nem számít bele.
 */
inline bool rebootDeleteAllowed(const std::wstring& dir) {
    return isInsideDir(dir, knownFolder(FOLDERID_ProgramFiles)) || isInsideDir(dir, knownFolder(FOLDERID_ProgramFilesX86));
}

// ------------------------------------------------------------------ mappatörlés a megnyitott leírókon át
/**
 * A mappatörlés építőkövei. A kiinduló mappa megnyitása után a törlés egyetlen útvonalat sem old fel újra: minden
 * elemet a szülőmappa LEÍRÓJÁHOZ képest, a puszta nevével nyit meg (hivatkozást nem követve), megnézi a megnyitott
 * leírón, hogy mi az, és azt törli, ami a leíró mögött van.
 *
 * Miért így: egy megnyitva tartott mappát is hivatkozássá lehet alakítani, amint kiürült (ehhez elég egy csak
 * attribútum-írásra nyitott másik leíró, amelyet a megosztási mód nem zár ki; mérve: 2026-12-22). Ha a törlés
 * útvonalon menne tovább, a már felsorolt neveket a hivatkozás céljában keresné. A leíróhoz képest nyitott név
 * viszont mindig a valódi mappában marad, bármi áll közben az útvonalán.
 */
namespace treedel {

// A leíróhoz képesti megnyitás (NtOpenFile) saját, minimális szerkezetei, hogy ne kelljen hozzá külön fejléc
struct NtString {
    USHORT Length;
    USHORT MaximumLength;
    wchar_t* Buffer;
};
struct NtObjectAttributes {
    ULONG Length;
    HANDLE RootDirectory;
    NtString* ObjectName;
    ULONG Attributes;
    void* SecurityDescriptor;
    void* SecurityQualityOfService;
};
struct NtIoStatus {
    union {
        LONG Status;
        void* Pointer;
    };
    ULONG_PTR Information;
};
using NtOpenFileFn = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, NtObjectAttributes*, NtIoStatus*, ULONG, ULONG);
using NtSetInformationFileFn = LONG(NTAPI*)(HANDLE, NtIoStatus*, void*, ULONG, int);
using NtCreateFileFn = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, NtObjectAttributes*, NtIoStatus*, LARGE_INTEGER*, ULONG, ULONG, ULONG, ULONG, void*, ULONG);

template <typename Fn>
inline Fn ntFunction(const char* name) {
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    return nt ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(nt, name))) : nullptr;
}

constexpr ACCESS_MASK kItemAccess = DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | SYNCHRONIZE;
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr int kMaxDepth = 128;   // ennél mélyebb mappaszerkezetbe nem megyünk le (a verem védelme)

// A megnyitás kimenetelei, amelyeket megkülönböztetünk (NTSTATUS)
constexpr LONG kNtInvalidName = static_cast<LONG>(0xC0000033);        // a név nem egyetlen mappaelem
constexpr LONG kNtNameNotFound = static_cast<LONG>(0xC0000034);       // ilyen nevű elem nincs a mappában
constexpr LONG kNtSharingViolation = static_cast<LONG>(0xC0000043);   // más program úgy tartja nyitva, hogy ezt nem engedi

/**
 * A `parent` mappa `name` nevű elemének megnyitása a mappa leírójához képest; hivatkozást nem követ.
 * Sikertelenül INVALID_HANDLE_VALUE, a `status` pedig megmondja az okát.
 */
inline HANDLE openChild(HANDLE parent, const std::wstring& name, ACCESS_MASK access, LONG* status = nullptr) {
    if (status) *status = kNtInvalidName;
    if (name.empty() || name == L"." || name == L".." || name.size() > 255 || name.find_first_of(L"\\/") != std::wstring::npos)
        return INVALID_HANDLE_VALUE;
    static const NtOpenFileFn ntOpenFile = ntFunction<NtOpenFileFn>("NtOpenFile");
    if (!ntOpenFile) return INVALID_HANDLE_VALUE;
    std::wstring buf = name;
    NtString us{ static_cast<USHORT>(buf.size() * sizeof(wchar_t)), static_cast<USHORT>(buf.size() * sizeof(wchar_t)), buf.data() };
    NtObjectAttributes oa{ sizeof(NtObjectAttributes), parent, &us, 0x40 /* a kis- és nagybetű nem számít */, nullptr, nullptr };
    NtIoStatus io{};
    HANDLE h = INVALID_HANDLE_VALUE;
    constexpr ULONG kOpenReparsePoint = 0x00200000, kSynchronousIo = 0x00000020;
    const LONG st = ntOpenFile(&h, access | SYNCHRONIZE, &oa, &io, kShareAll, kOpenReparsePoint | kSynchronousIo);
    if (status) *status = st;
    return st >= 0 ? h : INVALID_HANDLE_VALUE;
}

struct Entry {
    std::wstring name;
    DWORD attrs;   // csak tájékoztató: a döntés mindig a megnyitott leíróról leolvasott állapoton múlik
};

/** A mappa elemeinek felsorolása a leíróján át (a „.” és „..” nélkül). Előre összegyűjt, a törlés csak utána jön. */
inline bool listDir(HANDLE dir, std::vector<Entry>& out) {
    std::vector<BYTE> buf(64 * 1024);
    FILE_INFO_BY_HANDLE_CLASS cls = FileIdBothDirectoryRestartInfo;
    for (;;) {
        if (!GetFileInformationByHandleEx(dir, cls, buf.data(), static_cast<DWORD>(buf.size()))) return GetLastError() == ERROR_NO_MORE_FILES;
        cls = FileIdBothDirectoryInfo;
        const BYTE* p = buf.data();
        for (;;) {
            const auto* e = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(p);
            std::wstring name(e->FileName, e->FileNameLength / sizeof(wchar_t));
            if (name != L"." && name != L"..") out.push_back({ std::move(name), e->FileAttributes });
            if (!e->NextEntryOffset) break;
            p += e->NextEntryOffset;
        }
    }
}

/** A leíró mögötti elem törlése (fájl, üres mappa, vagy maga a hivatkozás); az írásvédettség nem akadály. */
inline bool markDelete(HANDLE h, DWORD attrs) {
    // Újabb Windowson: a név azonnal eltűnik akkor is, ha más még nyitva tartja (mint a DeleteFile-nál)
    struct {
        DWORD Flags;
    } ex{ 0x1 /* törlés */ | 0x2 /* a név azonnal eltűnik */ | 0x10 /* írásvédett is */ };
    if (SetFileInformationByHandle(h, static_cast<FILE_INFO_BY_HANDLE_CLASS>(21) /* FileDispositionInfoEx */, &ex, sizeof(ex))) return true;
    // Régebbi Windowson az írásvédettséget előbb le kell venni (csak azt; a többi attribútum marad)
    constexpr DWORD kSettable = FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE |
                                FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;
    auto setAttrs = [h](DWORD a) {
        FILE_BASIC_INFO bi{};
        bi.FileAttributes = a ? a : FILE_ATTRIBUTE_NORMAL;
        return SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof(bi)) != 0;
    };
    const bool cleared = (attrs & FILE_ATTRIBUTE_READONLY) && setAttrs(attrs & kSettable & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
    FILE_DISPOSITION_INFO di{ TRUE };
    if (SetFileInformationByHandle(h, FileDispositionInfo, &di, sizeof(di))) return true;
    if (cleared) setAttrs(attrs & kSettable);   // nem törlődött: az írásvédettség visszaáll, a fájl változatlan marad
    return false;
}

/**
 * A leíró mögötti fájl átnevezése a SAJÁT mappáján belül: az új név puszta név, útvonal nincs benne, és a mappát
 * ehhez nem kell megnyitni. Közvetlenül a rendszerhívást használjuk, mert a SetFileInformationByHandle a puszta
 * nevet a futó program aktuális mappájához képest értelmezné, és oda vinné át a fájlt (mérve: 2026-12-22).
 */
inline bool renameInPlace(HANDLE h, const std::wstring& newName) {
    if (newName.empty() || newName.size() > 255 || newName.find_first_of(L"\\/:") != std::wstring::npos) return false;
    static const NtSetInformationFileFn ntSetInformationFile = ntFunction<NtSetInformationFileFn>("NtSetInformationFile");
    if (!ntSetInformationFile) return false;
    const DWORD bytes = static_cast<DWORD>(newName.size() * sizeof(wchar_t));
    std::vector<BYTE> buf(sizeof(FILE_RENAME_INFO) + bytes + sizeof(wchar_t), 0);
    auto* ri = reinterpret_cast<FILE_RENAME_INFO*>(buf.data());
    ri->ReplaceIfExists = TRUE;
    ri->RootDirectory = nullptr;
    ri->FileNameLength = bytes;
    std::memcpy(ri->FileName, newName.data(), bytes);
    NtIoStatus io{};
    return ntSetInformationFile(h, &io, buf.data(), static_cast<ULONG>(buf.size()), 10 /* FileRenameInformation */) >= 0;
}

/** A megnyitott elem tényleges helye (alapból kötetnévvel), ahogy a rendszer a leíróról megmondja; hiba esetén üres. */
inline std::wstring finalPath(HANDLE h, DWORD flags = 0x2 /* VOLUME_NAME_NT */) {
    std::wstring s(512, L'\0');
    for (int i = 0; i < 2; ++i) {
        const DWORD n = GetFinalPathNameByHandleW(h, s.data(), static_cast<DWORD>(s.size()), flags);
        if (n == 0) return {};
        if (n < s.size()) {
            s.resize(n);
            return s;
        }
        s.assign(static_cast<size_t>(n) + 1, L'\0');
    }
    return {};
}

/**
 * A megnyitott `child` tényleg a `parent` leíró mögötti mappa `name` nevű eleme-e. Második védvonal: ha a rendszer a
 * leíróhoz képesti megnyitást valamiért mégis máshová vinné (például egy közben hivatkozássá alakított mappán át),
 * az elem tényleges helye nem a mappán belül lenne, és nem nyúlunk hozzá.
 */
inline bool isChildOf(HANDLE child, HANDLE parent, const std::wstring& name) {
    const std::wstring c = finalPath(child);
    std::wstring want = finalPath(parent);
    if (c.empty() || want.empty()) return false;
    if (want.back() != L'\\') want += L'\\';
    want += name;
    return c.size() == want.size() &&
           CompareStringOrdinal(c.c_str(), static_cast<int>(c.size()), want.c_str(), static_cast<int>(want.size()), TRUE) == CSTR_EQUAL;
}

/** A megnyitott elem tényleges helye betűjeles alakban (pl. C:\mappa\elem); hiba esetén üres. */
inline std::wstring realPath(HANDLE h) {
    std::wstring s = finalPath(h, 0 /* FILE_NAME_NORMALIZED | VOLUME_NAME_DOS */);
    if (s.rfind(L"\\\\?\\UNC\\", 0) == 0) s = L"\\\\" + s.substr(8);
    else if (s.rfind(L"\\\\?\\", 0) == 0) s = s.substr(4);
    return s;
}

/** A szöveges útvonal teljes, hosszú nevű alakja a záró „\” nélkül: ezt vetjük össze a tényleges hellyel. */
inline std::wstring expectedPath(const std::wstring& p) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 2, buf, nullptr);
    if (n == 0 || n >= MAX_PATH * 2) return {};
    std::wstring out(buf, n);
    while (out.size() > 3 && out.back() == L'\\') out.pop_back();
    n = GetLongPathNameW(out.c_str(), buf, MAX_PATH * 2);
    if (n > 0 && n < MAX_PATH * 2) out.assign(buf, n);
    return out;
}

/**
 * A megnyitott mappa ott van-e, ahol az útvonala szerint lennie kell. Ha az útvonal valamelyik mappája hivatkozás
 * (csatolási pont, szimbolikus hivatkozás), a megnyitott mappa tényleges helye más, mint amit kértünk: ilyenkor a
 * hívó nem töröl, nem ír és nem ütemez, csak jelzi. (Hálózati vagy helyettesített meghajtón is eltér: ott sem nyúlunk hozzá.)
 */
inline bool isAtExpectedPlace(HANDLE h, const std::wstring& path) {
    const std::wstring real = realPath(h), want = expectedPath(path);
    return !real.empty() && real.size() == want.size() &&
           CompareStringOrdinal(real.c_str(), static_cast<int>(real.size()), want.c_str(), static_cast<int>(want.size()), TRUE) == CSTR_EQUAL;
}

inline bool clearDir(HANDLE dir, const std::wstring& path, bool mayDefer, int depth);

/**
 * A `parent` mappa egy elemének törlése. Az `parentPath` csak a naplóhoz és az újraindításkori törléshez kell;
 * az utóbbi útvonalon megy, ezért csak ott fut (mayDefer), ahol az útvonalat átlagos jogú program nem cserélheti ki.
 * Igaz, ha az elem törlődött, már nem volt meg, vagy ütemezve van; hamis, ha a helyén maradt.
 */
inline bool removeChild(HANDLE parent, const std::wstring& parentPath, const std::wstring& name, DWORD hint, bool mayDefer, int depth) {
    const std::wstring path = joinPath(parentPath, name);
    const bool hintDir = (hint & FILE_ATTRIBUTE_DIRECTORY) && !(hint & FILE_ATTRIBUTE_REPARSE_POINT);
    bool canDelete = true;
    LONG st = 0;
    const ACCESS_MASK list = hintDir ? FILE_LIST_DIRECTORY : 0;
    HANDLE h = openChild(parent, name, kItemAccess | list, &st);
    // Ha az attribútum írását a jogosultság nem engedi, törlési joggal még megnyitható lehet
    if (h == INVALID_HANDLE_VALUE && st != kNtNameNotFound && st != kNtSharingViolation)
        h = openChild(parent, name, (kItemAccess & ~static_cast<ACCESS_MASK>(FILE_WRITE_ATTRIBUTES)) | list, &st);
    if (h == INVALID_HANDLE_VALUE) {
        if (st == kNtNameNotFound) return true;   // közben eltűnt: nincs teendő
        // Csak akkor megyünk tovább, ha más program tartja nyitva; minden más hibánál az elem a helyén marad,
        // és útvonalra szóló bejegyzés sem készül (pl. ha a szülőmappát közben hivatkozássá alakították)
        if (st != kNtSharingViolation) return false;
        if (!hintDir) return mayDefer && scheduleRebootDelete(path);   // se törölni, se átnevezni nem lehet
        canDelete = false;   // mappa: a tartalmát még kiürítjük, maga marad
        h = openChild(parent, name, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES);
        if (h == INVALID_HANDLE_VALUE) return false;
    }
    FILE_ATTRIBUTE_TAG_INFO ti{};
    if (!isChildOf(h, parent, name) || !GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof(ti))) {
        CloseHandle(h);
        return false;   // nem az, aminek lennie kell, vagy nem olvasható le, hogy mi: nem nyúlunk hozzá
    }
    bool done;
    if (ti.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        done = canDelete && markDelete(h, ti.FileAttributes);   // csak maga a hivatkozás, a célja nem
    } else if (ti.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (!hintDir) {
            done = false;   // a felsorolás óta fájl helyett mappa került ide: nem nyúlunk hozzá
        } else {
            const bool clean = depth < kMaxDepth && clearDir(h, path, mayDefer, depth + 1);
            done = (canDelete && markDelete(h, ti.FileAttributes)) || (mayDefer && scheduleRebootDelete(path) && clean);
        }
    } else {
        done = canDelete && markDelete(h, ti.FileAttributes);
        if (!done && mayDefer) {
            // Használatban lévő fájl (pl. betöltött DLL) védett helyen: félretesszük, és újraindításkor törlődik.
            // Így a régi név azonnal felszabadul, és egy újraindítás előtti újratelepítés fájlját a bejegyzés nem éri.
            const std::wstring aside = name + L".del-" + std::to_wstring(GetTickCount64());
            done = scheduleRebootDelete(canDelete && renameInPlace(h, aside) ? joinPath(parentPath, aside) : path);
        }
    }
    CloseHandle(h);
    return done;
}

/** A megnyitott mappa kiürítése. Igaz, ha semmi nem maradt a helyén ütemezés nélkül. */
inline bool clearDir(HANDLE dir, const std::wstring& path, bool mayDefer, int depth) {
    std::vector<Entry> items;
    bool clean = listDir(dir, items);
    for (const auto& it : items) clean = removeChild(dir, path, it.name, it.attrs, mayDefer, depth) && clean;
    return clean;
}

// ---- fájlok olvasása és írása egy megnyitott mappában (az Equalizer APO config mappájához)
//
// A config mappát a Felhasználók csoport is írhatja, a telepítő pedig rendszergazdai jogon dolgozik benne. Ha a
// mappát vagy egy benne lévő nevet útvonalon át érnénk el, egy átlagos jogú program hivatkozással máshová vihetné az
// írást vagy a törlést. Ezért a mappát egyszer nyitjuk meg (hivatkozást nem követve, a tényleges helyét ellenőrizve),
// és minden fájlját a mappa leírójához képest, a puszta nevével érjük el; a megnyitott fájlról pedig előbb leolvassuk,
// hogy közönséges fájl-e, és csak utána kerül bele adat.

/**
 * Valódi mappa megnyitása az útvonalán. Csak akkor ad leírót, ha a megnyitott elem közönséges mappa (nem hivatkozás),
 * és ott van, ahol az útvonala szerint lennie kell. `misplaced`: van ott valami, de nem ilyen.
 */
inline HANDLE openRealDir(const std::wstring& path, bool* misplaced = nullptr) {
    if (misplaced) *misplaced = false;
    HANDLE h = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE, kShareAll, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return h;
    FILE_ATTRIBUTE_TAG_INFO ti{};
    if (GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof(ti)) && (ti.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(ti.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && isAtExpectedPlace(h, path))
        return h;
    if (misplaced) *misplaced = true;
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
}

/** A megnyitott elem közönséges fájl-e a `parent` mappában: nem hivatkozás, nem mappa, és egyetlen név mutat rá. */
inline bool isPlainFileIn(HANDLE h, HANDLE parent, const std::wstring& name) {
    FILE_ATTRIBUTE_TAG_INFO ti{};
    FILE_STANDARD_INFO si{};
    return isChildOf(h, parent, name) && GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof(ti)) &&
           !(ti.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
           GetFileInformationByHandleEx(h, FileStandardInfo, &si, sizeof(si)) && !si.Directory && si.NumberOfLinks == 1;
}

constexpr ULONG kCreateNew = 2;      // csak új fájl: ha a név foglalt (akár hivatkozással), hiba
constexpr ULONG kOpenOrCreate = 3;   // megnyitja, ha van, különben létrehozza; a tartalmához nem nyúl

/** Fájl megnyitása vagy létrehozása a `parent` mappában, a leírójához képest; hivatkozást nem követ, mappát nem nyit meg. */
inline HANDLE createChild(HANDLE parent, const std::wstring& name, ACCESS_MASK access, ULONG disposition) {
    if (name.empty() || name == L"." || name == L".." || name.size() > 255 || name.find_first_of(L"\\/:") != std::wstring::npos)
        return INVALID_HANDLE_VALUE;
    static const NtCreateFileFn ntCreateFile = ntFunction<NtCreateFileFn>("NtCreateFile");
    if (!ntCreateFile) return INVALID_HANDLE_VALUE;
    std::wstring buf = name;
    NtString us{ static_cast<USHORT>(buf.size() * sizeof(wchar_t)), static_cast<USHORT>(buf.size() * sizeof(wchar_t)), buf.data() };
    NtObjectAttributes oa{ sizeof(NtObjectAttributes), parent, &us, 0x40 /* a kis- és nagybetű nem számít */, nullptr, nullptr };
    NtIoStatus io{};
    HANDLE h = INVALID_HANDLE_VALUE;
    constexpr ULONG kOpenReparsePoint = 0x00200000, kSynchronousIo = 0x00000020, kNotDirectory = 0x00000040;
    const LONG st = ntCreateFile(&h, access | SYNCHRONIZE, &oa, &io, nullptr, FILE_ATTRIBUTE_NORMAL, 0 /* kizárólagos */, disposition,
                                 kOpenReparsePoint | kSynchronousIo | kNotDirectory, nullptr, 0);
    return st >= 0 ? h : INVALID_HANDLE_VALUE;
}

enum class ReadResult { Ok, Missing, Unsafe, Failed };

/** Közönséges fájl beolvasása a mappából. Unsafe: a néven hivatkozás, mappa vagy több nevű fájl áll, ezért nem olvassuk be. */
inline ReadResult readChild(HANDLE dir, const std::wstring& name, std::vector<char>& out) {
    out.clear();
    LONG st = 0;
    HANDLE h = openChild(dir, name, FILE_READ_DATA | FILE_READ_ATTRIBUTES, &st);
    if (h == INVALID_HANDLE_VALUE) return st == kNtNameNotFound ? ReadResult::Missing : ReadResult::Failed;
    ReadResult r = ReadResult::Unsafe;
    if (isPlainFileIn(h, dir, name)) {
        r = ReadResult::Failed;
        LARGE_INTEGER sz{};
        if (GetFileSizeEx(h, &sz) && sz.QuadPart <= 64 * 1024 * 1024) {
            out.resize(static_cast<size_t>(sz.QuadPart));
            DWORD got = 0;
            if (out.empty() || (ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size())) r = ReadResult::Ok;
        }
    }
    CloseHandle(h);
    return r;
}

/**
 * A `name` nevű fájl megírása a mappában (a régi tartalma helyére). Ha a néven nem közönséges fájl áll (hivatkozás,
 * vagy több névvel is elérhető fájl), csak magát a bejegyzést távolítja el, és új fájlt hoz létre: a hivatkozás
 * céljába soha nem ír. `mustBeNew`: meglévő névhez nem nyúl. `keep`: siker esetén a nyitott leírót adja vissza.
 */
inline bool writeChild(HANDLE dir, const std::wstring& dirPath, const std::wstring& name, const void* data, size_t len,
                       bool mustBeNew = false, HANDLE* keep = nullptr) {
    constexpr ACCESS_MASK kAccess = FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | DELETE;
    HANDLE h = createChild(dir, name, kAccess, mustBeNew ? kCreateNew : kOpenOrCreate);
    if (h != INVALID_HANDLE_VALUE && !isPlainFileIn(h, dir, name)) {
        CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
        if (!mustBeNew && removeChild(dir, dirPath, name, 0, false, 0)) {
            h = createChild(dir, name, kAccess, kCreateNew);
            if (h != INVALID_HANDLE_VALUE && !isPlainFileIn(h, dir, name)) {
                CloseHandle(h);
                h = INVALID_HANDLE_VALUE;
            }
        }
    }
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    LARGE_INTEGER zero{};
    const bool ok = SetFilePointerEx(h, zero, nullptr, FILE_BEGIN) && SetEndOfFile(h) &&
                    (len == 0 || (WriteFile(h, data, static_cast<DWORD>(len), &w, nullptr) && w == len));
    if (ok && keep) *keep = h;
    else CloseHandle(h);
    return ok;
}

/** Fájl cseréje egy lépésben: ideiglenes fájlba ír ugyanabban a mappában, majd azt helyben átnevezi a végleges névre. */
inline bool replaceChild(HANDLE dir, const std::wstring& dirPath, const std::wstring& name, const void* data, size_t len) {
    HANDLE h = INVALID_HANDLE_VALUE;
    if (!writeChild(dir, dirPath, name + L".aether-tmp", data, len, false, &h)) return false;
    const bool ok = renameInPlace(h, name);
    if (!ok) markDelete(h, 0);   // nem sikerült a helyére tenni: az ideiglenes fájl nem marad ott
    CloseHandle(h);
    return ok;
}

}   // namespace treedel

/**
 * Mappa törlése tartalmastul. Csatolási pontba és szimbolikus hivatkozásba SOHA nem lép be, a kiinduló mappánál
 * sem: ilyenkor csak magát a hivatkozást távolítja el, a célját nem.
 *
 * Miért kell: a telepítő rendszergazdai jogon töröl olyan mappát is, amelyet átlagos jogú program írhat
 * (%ProgramData%\Aqulify, a régi %ProgramData%\AetherAudio). Ha az oda tett hivatkozást követné, egy másik program
 * tetszőleges idegen mappát töröltethetne vele.
 *
 * Útvonalat csak egyszer old fel, a kiinduló mappa megnyitásakor; onnantól a megnyitott leírókon át dolgozik
 * (lásd treedel), ezért az sem téríti el, ha egy mappát törlés közben cserélnek hivatkozásra. A kiinduló mappa
 * SZÜLŐIRE sem hagyatkozik: a megnyitott mappa tényleges helyét összeveti a kért útvonallal, és ha a kettő eltér
 * (az útvonal valamelyik mappája hivatkozás), nem töröl és nem ütemez, csak jelzi (`misplaced`).
 *
 * Használatban lévő fájl: ha a hely engedi (lásd Defer, rebootDeleteAllowed), újraindításkor törlődik; különben a
 * helyén marad a mappájával együtt, és semmi nem kerül az újraindításkori listára.
 *
 * Igaz, ha a mappa törlődött (vagy nem is létezett), vagy a maradéka újraindításkori törlésre van ütemezve;
 * hamis, ha valami a helyén maradt.
 */
enum class Defer {
    Never,     // semmi nem kerül az újraindításkori listára
    Always,    // csak tesztben: a hely vizsgálata nélkül ütemez
    ByPlace,   // a megnyitott mappa TÉNYLEGES helye dönt: csak a Program Files ágaiban
};

namespace treedel {

/** A kiinduló mappa megnyitva (ez az egyetlen útvonal-feloldás), és amit a leírójáról leolvastunk. */
struct Root {
    HANDLE h = INVALID_HANDLE_VALUE;
    bool missing = false;     // nincs ilyen mappa: nincs teendő
    bool misplaced = false;   // nem ott van, ahol az útvonala szerint lennie kell: nem nyúlunk hozzá
    bool canDelete = true;    // hamis: más program úgy tartja nyitva, hogy maga a mappa nem törölhető
    bool isLink = false;      // a helyén hivatkozás áll
    bool mayDefer = false;
    DWORD attrs = 0;
    void close() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }
};

inline Root openRoot(const std::wstring& dir, Defer defer) {
    Root r;
    // Hiányzónak csak az számít, ami biztosan nincs meg; más hibánál (pl. nincs jog megnézni) a mappa a helyén maradt
    auto notFound = [] {
        const DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    };
    constexpr DWORD kFlags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
    r.h = CreateFileW(dir.c_str(), kItemAccess | FILE_LIST_DIRECTORY, kShareAll, nullptr, OPEN_EXISTING, kFlags, nullptr);
    if (r.h == INVALID_HANDLE_VALUE && !notFound()) {
        // Más program úgy tartja nyitva, hogy nem törölhető: a tartalmát még kiürítjük, maga a mappa marad
        r.canDelete = false;
        r.h = CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING, kFlags, nullptr);
    }
    if (r.h == INVALID_HANDLE_VALUE) {
        r.missing = notFound();
        return r;
    }
    FILE_ATTRIBUTE_TAG_INFO ti{};
    if (!GetFileInformationByHandleEx(r.h, FileAttributeTagInfo, &ti, sizeof(ti))) {
        r.close();
        return r;
    }
    const std::wstring real = realPath(r.h);
    if (!isAtExpectedPlace(r.h, dir)) {
        r.misplaced = true;
        r.close();
        return r;
    }
    r.attrs = ti.FileAttributes;
    r.isLink = (ti.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    r.mayDefer = defer == Defer::Always || (defer == Defer::ByPlace && rebootDeleteAllowed(real));
    return r;
}

}   // namespace treedel

inline bool deleteTreeImpl(const std::wstring& dir, Defer defer, bool* misplaced = nullptr) {
    treedel::Root r = treedel::openRoot(dir, defer);
    if (misplaced) *misplaced = r.misplaced;
    if (r.h == INVALID_HANDLE_VALUE) return r.missing;
    bool gone = false;
    if (r.isLink) {
        // A kiinduló mappa helyén hivatkozás áll: csak maga a hivatkozás törlődik, a célja nem
        gone = r.canDelete && treedel::markDelete(r.h, r.attrs);
    } else if (r.attrs & FILE_ATTRIBUTE_DIRECTORY) {   // fájlra hívva nem töröl
        const bool clean = treedel::clearDir(r.h, dir, r.mayDefer, 0);
        // Ha maradt benne valami: ahol szabad, a mappa az újraindításkor törlődik (a benne lévő fájlok utáni sorban);
        // máshol a helyén marad, és nem jegyzünk be semmit
        gone = (r.canDelete && treedel::markDelete(r.h, r.attrs)) || (r.mayDefer && scheduleRebootDelete(dir) && clean);
    }
    r.close();
    return gone;
}

inline bool deleteTree(const std::wstring& dir, bool* misplaced = nullptr) { return deleteTreeImpl(dir, Defer::ByPlace, misplaced); }

/** A helyén maradt mappa egysoros szövege a naplóba vagy a záró üzenetbe: miért maradt, és hol van. */
inline std::wstring leftBehindText(const std::wstring& path, bool misplaced) {
    return aq_i18n::fmtw(misplaced ? aq_i18n::Msg::ops_notRealPlace : aq_i18n::Msg::ops_leftInPlace, { { "path", aq_i18n::narrow(path) } });
}

/** Ugyanez, de ha valami a helyén maradt, a napló kiírja (a felhasználó kézzel törölheti), és a `left` listába is bekerül. */
inline bool deleteTreeLogged(const std::wstring& dir, const Logger& log, std::vector<std::wstring>* left = nullptr) {
    bool misplaced = false;
    const bool gone = deleteTree(dir, &misplaced);
    if (!gone) {
        const std::wstring line = leftBehindText(dir, misplaced);
        if (log) log(line);
        if (left) left->push_back(line);
    }
    return gone;
}

// ------------------------------------------------------------------ félbemaradt telepítések munkamappái
/** A WorkDir által adott név-e: a rögzített előtag és pontosan 32 kisbetűs hexa jegy. */
inline bool isWorkDirName(const std::wstring& name) {
    const std::wstring prefix = fetch::kWorkDirPrefix;
    return name.size() == prefix.size() + 32 && name.compare(0, prefix.size(), prefix) == 0 &&
           name.find_first_not_of(L"0123456789abcdef", prefix.size()) == std::wstring::npos;
}

/** Ennél fiatalabb munkamappa egy másik, éppen futó telepítőé is lehet: a helyén marad. */
inline constexpr uint64_t kStaleWorkDirMs = 24ull * 60 * 60 * 1000;

/**
 * Egy közben leállított telepítő munkamappája a letöltött fájllal együtt (legfeljebb kb. 66 MB) a gépen marad. A következő
 * telepítés törli, ha biztosan a miénk: a védett munkamappák helyén van, a neve a miénk, rendszergazdai tulajdonú és
 * jogosultságú (isProtectedDir: ilyet átlagos jogú program nem hozhat létre, és nem cserélhet ki), és egy napja nem változott.
 * A törlő hivatkozást nem követ, és újraindításkori törlést nem jegyez be; ami nem törölhető, a helyén marad.
 * A paraméterek a teszthez kellenek; élesben az alapértékek érvényesek. @return a törölt mappák száma.
 */
inline int removeStaleWorkDirs(const std::wstring& base = fetch::programDataDir(), bool (*ours)(const std::wstring&) = &fetch::isProtectedDir,
                               uint64_t minAgeMs = kStaleWorkDirMs) {
    if (base.empty()) return 0;
    const auto ticks = [](const FILETIME& t) { return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    const uint64_t now = ticks(ft), age = minAgeMs * 10000;   // a FILETIME egysége 100 ns
    const auto old = [&](const FILETIME& t) { return ticks(t) < now && now - ticks(t) > age; };
    WIN32_FIND_DATAW fd{};
    const HANDLE h = FindFirstFileW(joinPath(base, std::wstring(fetch::kWorkDirPrefix) + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int removed = 0;
    do {
        const std::wstring dir = joinPath(base, fd.cFileName);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && isWorkDirName(fd.cFileName) &&
            old(fd.ftCreationTime) && old(fd.ftLastWriteTime) && ours(dir) && deleteTreeImpl(dir, Defer::Never))
            ++removed;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return removed;
}

// ------------------------------------------------------------------ csendes telepítés: a mappa a parancssorból
/**
 * A /D= kapcsoló mappája; a kapcsoló az utolsó, ezért a mappa a parancssor végéig tart, belső szóközökkel együtt. A végi
 * szóköz (a PowerShell Start-Process magától odateszi) és a körülvevő idézőjelpár nem része a névnek; az idézőjel az egész
 * kapcsoló körül is állhat ("/D=C:\\Egy mappa"). Kapcsoló nélkül a fallback. Üres eredmény: a megadott mappa nem használható, a
 * telepítő ilyenkor hibával áll meg, és nem választ helyette másikat.
 */
inline std::wstring silentInstallDir(const std::wstring& cmd, const std::wstring& fallback) {
    const size_t at = cmd.find(L"/D=");
    if (at == std::wstring::npos) return fallback;
    std::wstring d = cmd.substr(at + 3);
    const auto trim = [&d](const wchar_t* chars) { d.erase(d.find_last_not_of(chars) + 1); };
    trim(L" \t");
    if (!d.empty() && d.back() == L'"') {
        const bool inner = d.size() > 1 && d.front() == L'"';
        if (!inner && (at == 0 || cmd[at - 1] != L'"')) return {};   // páratlan idézőjel
        d = d.substr(inner ? 1 : 0, d.size() - (inner ? 2 : 1));
    }
    trim(L" \t\\");
    const bool drive = d.size() > 3 && iswalpha(d[0]) && d[1] == L':' && (d[2] == L'\\' || d[2] == L'/');
    const bool share = d.size() > 4 && d.compare(0, 2, L"\\\\") == 0;
    // „ /” a mappa után: a /D= nem az utolsó kapcsoló volt
    if ((!drive && !share) || d.find_first_of(L"\"<>|?*") != std::wstring::npos || d.find(L" /") != std::wstring::npos || d.find(L':', 2) != std::wstring::npos) return {};
    return d;
}

// ------------------------------------------------------------------ eltávolítás: a mentett beállítások
/** Csendes eltávolításnál nincs kérdés, és semmi nem törlődik; különben csak a kifejezett „Igen” számít. */
inline bool savedDataRemovalWanted(bool silent, const std::function<int()>& ask) { return !silent && ask() == IDYES; }

/** Kinek a fiókjával fut az eltávolító a bejelentkezett felhasználóhoz képest. */
enum class RunningAs { SignedInUser, OtherUser, Unknown };

/** A folyamat felhasználójának azonosítója (SID); üres, ha nem olvasható ki. */
inline std::vector<BYTE> processUserSid(HANDLE process) {
    std::vector<BYTE> sid;
    HANDLE token = nullptr;
    if (!process || !OpenProcessToken(process, TOKEN_QUERY, &token)) return sid;
    DWORD n = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &n);
    std::vector<BYTE> user(n);
    if (n && GetTokenInformation(token, TokenUser, user.data(), n, &n)) {
        const PSID s = reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;
        sid.resize(GetLengthSid(s));
        if (!CopySid(static_cast<DWORD>(sid.size()), sid.data(), s)) sid.clear();
    }
    CloseHandle(token);
    return sid;
}

inline RunningAs compareUsers(std::vector<BYTE> own, std::vector<BYTE> signedIn) {
    if (own.empty() || signedIn.empty()) return RunningAs::Unknown;
    return EqualSid(own.data(), signedIn.data()) ? RunningAs::SignedInUser : RunningAs::OtherUser;
}

/**
 * A bejelentkezett felhasználó az, akié a rendszerhéj (az asztal) ablaka. Ha az eltávolítást egy másik fiók
 * rendszergazdai jelszavával hagyták jóvá, a „saját” mappáink annak a fióknak a mappái: azokat nem törölhetjük.
 */
inline RunningAs runningAs(HWND shell = GetShellWindow()) {
    DWORD pid = 0;
    if (!shell || !GetWindowThreadProcessId(shell, &pid) || !pid) return RunningAs::Unknown;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    const RunningAs r = compareUsers(processUserSid(GetCurrentProcess()), processUserSid(p));
    if (p) CloseHandle(p);
    return r;
}

/**
 * A mentett beállítások törölhető mappái, teljes úttal: a plugin adatai mindig; a naplók, a profilok, a listák és a
 * felület böngészőjének adatai (browser_data.hpp) csak akkor, ha biztosan a bejelentkezett felhasználó fiókjával futunk.
 * Az ismeretlen (üres) szülőmappa kimarad. A szülők a teszthez adhatók meg; élesben az alapértékek érvényesek.
 */
inline std::vector<std::wstring> savedDataDirs(RunningAs who, const std::wstring& programData = knownFolder(FOLDERID_ProgramData),
                                               const std::wstring& local = knownFolder(FOLDERID_LocalAppData),
                                               const std::wstring& roaming = knownFolder(FOLDERID_RoamingAppData)) {
    std::vector<std::wstring> dirs;
    if (!programData.empty()) dirs.push_back(joinPath(programData, L"Aqulify"));
    if (who != RunningAs::SignedInUser) return dirs;
    if (!local.empty()) dirs.push_back(joinPath(local, L"Aqulify"));
    if (!roaming.empty()) {
        dirs.push_back(joinPath(roaming, L"Aqulify"));
        dirs.push_back(ee_analyzer::win::browserDataDir(false, roaming, local));
    }
    return dirs;
}

/**
 * A mentett beállítások törlése: csak a megadott mappák (savedDataDirs), a deleteTree biztonságos útján (hivatkozást
 * nem követ, a tényleges helyet ellenőrzi). A böngésző segédfolyamatai az ablak leállítása után még rövid ideig nyitva
 * tarthatják a fájljaikat: ami elsőre nem törölhető, azt összesen legfeljebb `waitMs` ideig újrapróbálja.
 * @return a helyükön maradt mappák szövege; üres, ha minden törlődött.
 */
inline std::vector<std::wstring> removeSavedData(const std::vector<std::wstring>& dirs, DWORD waitMs = 5000) {
    std::vector<std::wstring> left;
    const ULONGLONG until = GetTickCount64() + waitMs;
    for (const auto& d : dirs) {
        if (d.empty()) continue;
        bool misplaced = false, gone = deleteTree(d, &misplaced);
        while (!gone && !misplaced && GetTickCount64() < until) {
            Sleep(100);
            gone = deleteTree(d, &misplaced);
        }
        if (!gone) left.push_back(leftBehindText(d, misplaced));
    }
    return left;
}

// ------------------------------------------------------------------ eltávolítás: csak a saját fájlok
/**
 * A régi verziók által telepített, a mostani csomagban már nem szereplő fájlok (a telepítési mappához képest).
 * Frissítéskor a telepítő törli őket, eltávolításkor az eltávolító a sajátjának ismeri fel. Ha a csomagból kikerül
 * egy fájl, ide fel kell venni. Forrás: a csomaglista története a CMakeLists.txt-ben, a 3.0.0-tól (a még régebbi,
 * más nevű program fájljai külön mappában voltak: azokat a removeLegacyAetherAudio kezeli).
 */
inline constexpr const wchar_t* kFormerFiles[] = { L"gui\\gui_player.js" };

/**
 * A telepítő saját maradványának eredeti neve: a félretett régi példány (`név.old-<szám>`, lásd replaceFile) és a
 * törlésre váró fájl (`név.del-<szám>`, lásd treedel) az eredeti fájlhoz tartozik. Más névnél a nevet adja vissza.
 */
inline std::wstring stripAsideSuffix(const std::wstring& name) {
    for (const wchar_t* tag : { L".old-", L".del-" }) {
        const size_t at = name.rfind(tag);
        if (at == std::wstring::npos || at == 0) continue;
        const size_t digits = at + 5;
        if (digits < name.size() && name.find_first_not_of(L"0123456789", digits) == std::wstring::npos) return name.substr(0, at);
    }
    return name;
}

/** A saját fájlok törlésének eredménye (lásd removeOwnFiles). */
struct OwnRemoval {
    bool gone = false;          // a telepítési mappa törlődött (vagy nem is volt), illetve a maradéka ütemezve van
    bool foreignLeft = false;   // nem a telepítőtől származó fájl vagy mappa van benne: a mappa ezért megmaradt
    bool ownLeft = false;       // saját fájl vagy üres saját mappa maradt a helyén (használatban van, és nem ütemezhető)
    bool misplaced = false;     // a mappa nem a várt helyén lévő valódi mappa: nem nyúltunk hozzá
};

namespace treedel {

inline std::wstring lowered(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

/** A saját fájlok relatív útvonalai kisbetűvel, „\” elválasztóval. */
struct OwnSet {
    std::vector<std::wstring> files;
    bool isFile(const std::wstring& rel) const { return std::find(files.begin(), files.end(), rel) != files.end(); }
    bool isDir(const std::wstring& rel) const {
        const std::wstring pre = rel + L"\\";
        return std::any_of(files.begin(), files.end(), [&](const std::wstring& f) { return f.rfind(pre, 0) == 0; });
    }
};

/**
 * A megnyitott mappából a saját fájlok törlése (`rel`: a mappa helye a telepítési mappához képest, kisbetűvel, a végén
 * „\”, vagy üres). A csomag saját almappáiba belép, és csak akkor törli őket, ha kiürültek; minden máshoz (idegen
 * fájl, idegen mappa, hivatkozás egy mappára) hozzá sem nyúl. Igaz, ha a mappában semmi nem maradt (legfeljebb
 * újraindításkori törlésre ütemezett elem): ekkor a hívó magát a mappát is törölheti.
 */
inline bool removeOwnIn(HANDLE dir, const std::wstring& path, const std::wstring& rel, const OwnSet& own, bool mayDefer, int depth,
                        OwnRemoval& res) {
    std::vector<Entry> items;
    bool empty = listDir(dir, items);
    if (!empty) res.ownLeft = true;   // nem sorolható fel: nem tudjuk, mi van benne, ezért a mappa marad
    for (const auto& it : items) {
        const std::wstring childRel = rel + lowered(it.name);
        const bool plainDir = (it.attrs & FILE_ATTRIBUTE_DIRECTORY) && !(it.attrs & FILE_ATTRIBUTE_REPARSE_POINT);
        if (!plainDir && own.isFile(stripAsideSuffix(childRel))) {
            if (removeChild(dir, path, it.name, it.attrs, mayDefer, depth)) continue;
            res.ownLeft = true;
        } else if (plainDir && own.isDir(childRel) && depth < kMaxDepth) {
            const std::wstring sub = joinPath(path, it.name);
            bool canDelete = true;
            HANDLE h = openChild(dir, it.name, kItemAccess | FILE_LIST_DIRECTORY);
            if (h == INVALID_HANDLE_VALUE) {
                canDelete = false;
                h = openChild(dir, it.name, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES);
            }
            FILE_ATTRIBUTE_TAG_INFO ti{};
            const bool isDir = h != INVALID_HANDLE_VALUE && isChildOf(h, dir, it.name) &&
                               GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof(ti)) &&
                               (ti.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(ti.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
            bool subGone = false;
            if (!isDir) {
                res.ownLeft = true;   // a felsorolás óta más került a helyére, vagy nem nyitható meg: nem nyúlunk hozzá
            } else if (removeOwnIn(h, sub, childRel + L"\\", own, mayDefer, depth + 1, res)) {
                subGone = (canDelete && markDelete(h, ti.FileAttributes)) || (mayDefer && scheduleRebootDelete(sub));
                if (!subGone) res.ownLeft = true;
            }
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            if (subGone) continue;
        } else {
            res.foreignLeft = true;
        }
        empty = false;
    }
    return empty;
}

}   // namespace treedel

/**
 * Eltávolítás: a telepítési mappából csak a telepítő saját fájljai törlődnek (`ownFiles`: relatív útvonalak, plusz a
 * saját maradványaik, lásd stripAsideSuffix), utána a kiürült saját almappák, végül maga a telepítési mappa, ha üres.
 * Ha a felhasználó egy meglévő mappájába telepített (például D:\Zene), a saját fájljai így megmaradnak.
 * A törlés a megnyitott leírókon át megy, hivatkozásba nem lép be (lásd treedel), és a mappa tényleges helyét ellenőrzi.
 */
inline OwnRemoval removeOwnFiles(const std::wstring& installDir, const std::vector<std::wstring>& ownFiles, Defer defer = Defer::ByPlace) {
    OwnRemoval res;
    treedel::OwnSet own;
    for (std::wstring f : ownFiles) {
        std::replace(f.begin(), f.end(), L'/', L'\\');
        own.files.push_back(treedel::lowered(f));
    }
    treedel::Root r = treedel::openRoot(installDir, defer);
    if (r.h == INVALID_HANDLE_VALUE) {
        res.gone = r.missing;
        res.misplaced = r.misplaced;
        res.ownLeft = !r.missing && !r.misplaced;
        return res;
    }
    if (r.isLink || !(r.attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        res.misplaced = true;   // a telepítési mappa helyén hivatkozás (vagy fájl) áll: a célját nem bolygatjuk
    } else if (treedel::removeOwnIn(r.h, installDir, L"", own, r.mayDefer, 0, res)) {
        res.gone = (r.canDelete && treedel::markDelete(r.h, r.attrs)) || (r.mayDefer && scheduleRebootDelete(installDir));
        if (!res.gone) res.ownLeft = true;
    }
    r.close();
    return res;
}

// ------------------------------------------------------------------ beágyazott fájlok

struct PayloadFile {
    std::wstring resName;
    std::wstring relPath;
};

inline std::vector<PayloadFile> payloadIndex() {
    std::vector<PayloadFile> out;
    HRSRC r = FindResourceW(nullptr, L"PAYLOAD_INDEX", MAKEINTRESOURCEW(10)); // RT_RCDATA
    if (!r) return out;
    const char* data = static_cast<const char*>(LockResource(LoadResource(nullptr, r)));
    const DWORD size = SizeofResource(nullptr, r);
    std::string text(data, size);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        auto widen = [](const std::string& s) {
            const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
            return w;
        };
        out.push_back({ widen(line.substr(0, bar)), widen(line.substr(bar + 1)) });
    }
    return out;
}

inline bool payloadData(const std::wstring& resName, const void*& data, size_t& size) {
    HRSRC r = FindResourceW(nullptr, resName.c_str(), MAKEINTRESOURCEW(10));
    if (!r) return false;
    data = LockResource(LoadResource(nullptr, r));
    size = SizeofResource(nullptr, r);
    return data != nullptr;
}

// ------------------------------------------------------------------ Equalizer APO

struct EqApoInfo {
    bool installed = false;    // működőképes telepítés: csak ilyenkor épülünk be, és csak ilyenkor írjuk ki, hogy telepítve van
    bool incomplete = false;   // a mappája megvan, de a telepítés hiányos (félbemaradt telepítés vagy eltávolítás)
    std::wstring installPath;
    std::wstring configPath;

    /** Van-e a gépen bármilyen (akár hiányos) telepítés mappája: a saját fájljaink eltakarításához ez is elég. */
    bool present() const { return installed || incomplete; }
};

/** Az Equalizer APO két hangfeldolgozó osztálya (a hangmotor ezeket tölti be az EqualizerAPO.dll-ből). */
inline constexpr const wchar_t* kEqApoClassIds[] = {
    L"{EACD2258-FCAC-4FF4-B36D-419E924A6D79}",
    L"{EC1CC9CE-FAED-4822-828A-82A81A6F018F}",
};
inline constexpr const wchar_t* kClassesKey = L"SOFTWARE\\Classes";

/**
 * A felderítés magja (a gyökér, a kulcsok és a Program Files mappa a teszt miatt paraméter).
 *
 * Működőképes a telepítés, ha mindhárom megvan:
 *  1. a saját kulcsában az InstallPath, és ez létező mappa (a ConfigPath-ot az EqualizerAPO.dll innen olvassa:
 *     e kulcs nélkül a hangmotorba töltve sem csinál semmit);
 *  2. legalább az egyik hangfeldolgozó osztálya be van jegyezve (CLSID\…\InprocServer32);
 *  3. a bejegyzett DLL létezik.
 * Ha ezek közül valami hiányzik, de a mappája megvan (a kulcs szerinti, vagy a szokásos Program Files\EqualizerAPO
 * az Editor.exe-vel), a telepítés hiányos: ilyenkor nem épülünk be, és nem állítjuk, hogy telepítve van.
 */
inline EqApoInfo detectEqApoIn(HKEY root, const wchar_t* apoKey, const wchar_t* classesKey, const std::wstring& programFiles) {
    EqApoInfo info;
    const std::wstring regPath = regReadString(root, apoKey, L"InstallPath");
    info.configPath = regReadString(root, apoKey, L"ConfigPath");
    const bool keyOk = !regPath.empty() && dirExists(regPath);

    bool classOk = false;
    for (const wchar_t* id : kEqApoClassIds) {
        const std::wstring key = std::wstring(classesKey) + L"\\CLSID\\" + id + L"\\InprocServer32";
        std::wstring dll = regReadString(root, key.c_str(), L"");
        // A bejegyzés idézőjeles és környezeti változós alakban is állhat
        if (dll.size() >= 2 && dll.front() == L'"' && dll.back() == L'"') dll = dll.substr(1, dll.size() - 2);
        wchar_t expanded[2048];
        const DWORD n = ExpandEnvironmentStringsW(dll.c_str(), expanded, 2048);
        if (n > 0 && n <= 2048) dll = expanded;
        if (!dll.empty() && fileExists(dll)) classOk = true;
    }

    if (keyOk) info.installPath = regPath;
    else if (fileExists(joinPath(programFiles, L"EqualizerAPO\\Editor.exe"))) info.installPath = joinPath(programFiles, L"EqualizerAPO");
    if (info.installPath.empty()) {
        info.configPath.clear();
        return info;   // nincs telepítve
    }
    if (info.configPath.empty()) info.configPath = joinPath(info.installPath, L"config");
    info.installed = keyOk && classOk;
    info.incomplete = !info.installed;
    return info;
}

inline EqApoInfo detectEqApo() {
    return detectEqApoIn(HKEY_LOCAL_MACHINE, kEqApoKey, kClassesKey, knownFolder(FOLDERID_ProgramFiles));
}

// A külső telepítő letöltése, ellenőrzése és indítása: verified_fetch.hpp (védett mappa, rögzített SHA-256, zárolt indítás)

/**
 * config.txt kódolás-megtartó olvasása (UTF-8 BOM-mal/nélkül, UTF-16LE). Ha a fájl nem érvényes UTF-8 (jellemzően a
 * rendszer ANSI kódlapján mentett, ékezetes eszköznévvel), `Bytes` módban bájtonként kezeljük: a `text` minden
 * karaktere a fájl egy bájtja (0–255), így a meglévő tartalom bájtra változatlanul íródik vissza. A saját sorainkat
 * ilyenkor UTF-8 bájtokként tesszük bele (ownText), és úgy is ismerjük fel (lineText).
 */
struct TextFile {
    enum class Enc { Utf8, Utf8Bom, Utf16, Bytes } enc = Enc::Utf8;
    std::wstring text;
};

/** Saját szövegünk abban az alakban, ahogy a `tf.text`-be illeszthető (Bytes módban UTF-8 bájtonként). */
inline std::wstring ownText(const TextFile& tf, const std::wstring& s) {
    if (tf.enc != TextFile::Enc::Bytes || s.empty()) return s;
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string u(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), u.data(), n, nullptr, nullptr);
    std::wstring out;
    for (const unsigned char c : u) out.push_back(static_cast<wchar_t>(c));
    return out;
}

/** Egy sor olvasható alakja az összehasonlításhoz: Bytes módban a sor bájtjai a megadott kódlap szerint. */
inline std::wstring lineText(const TextFile& tf, const std::wstring& line, UINT codePage) {
    if (tf.enc != TextFile::Enc::Bytes || line.empty()) return line;
    std::string b;
    for (const wchar_t c : line) b.push_back(static_cast<char>(c & 0xFF));
    const int n = MultiByteToWideChar(codePage, 0, b.data(), static_cast<int>(b.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(codePage, 0, b.data(), static_cast<int>(b.size()), out.data(), n);
    return out;
}

inline void decodeText(const std::vector<char>& b, TextFile& tf) {
    if (b.size() >= 2 && static_cast<unsigned char>(b[0]) == 0xFF && static_cast<unsigned char>(b[1]) == 0xFE) {
        tf.enc = TextFile::Enc::Utf16;
        tf.text.assign(reinterpret_cast<const wchar_t*>(b.data() + 2), (b.size() - 2) / 2);
        return;
    }
    size_t off = 0;
    tf.enc = TextFile::Enc::Utf8;
    if (b.size() >= 3 && static_cast<unsigned char>(b[0]) == 0xEF && static_cast<unsigned char>(b[1]) == 0xBB &&
        static_cast<unsigned char>(b[2]) == 0xBF) {
        tf.enc = TextFile::Enc::Utf8Bom;
        off = 3;
    }
    const int len = static_cast<int>(b.size() - off);
    const int n = len > 0 ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b.data() + off, len, nullptr, 0) : 0;
    if (len > 0 && n <= 0) {
        // Nem érvényes UTF-8 (pl. ANSI kódlapon mentett ékezetes eszköznév): átkódolva az ékezetek elromlanának,
        // ezért a fájl bájtjait egyenként visszük tovább, és a végén ugyanazokat írjuk vissza
        tf.enc = TextFile::Enc::Bytes;
        tf.text.clear();
        for (const char c : b) tf.text.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
        return;
    }
    tf.text.assign(static_cast<size_t>(n), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b.data() + off, len, tf.text.data(), n);
}

inline std::vector<char> encodeText(const TextFile& tf) {
    std::vector<char> out;
    if (tf.enc == TextFile::Enc::Utf16) {
        out.push_back(static_cast<char>(0xFF));
        out.push_back(static_cast<char>(0xFE));
        const char* p = reinterpret_cast<const char*>(tf.text.data());
        out.insert(out.end(), p, p + tf.text.size() * 2);
    } else if (tf.enc == TextFile::Enc::Bytes) {
        for (const wchar_t c : tf.text) out.push_back(static_cast<char>(c & 0xFF));
    } else {
        if (tf.enc == TextFile::Enc::Utf8Bom) { out.push_back(static_cast<char>(0xEF)); out.push_back(static_cast<char>(0xBB)); out.push_back(static_cast<char>(0xBF)); }
        const int n = WideCharToMultiByte(CP_UTF8, 0, tf.text.data(), static_cast<int>(tf.text.size()), nullptr, 0, nullptr, nullptr);
        const size_t base = out.size();
        out.resize(base + static_cast<size_t>(n));
        WideCharToMultiByte(CP_UTF8, 0, tf.text.data(), static_cast<int>(tf.text.size()), out.data() + base, n, nullptr, nullptr);
    }
    return out;
}

/** Rövid várakozás a config.txt cseréjének újrapróbálása előtt (lásd ConfigDir::updateText); a tesztek kicserélik. */
inline std::function<void(int)>& configRetryHook() {
    static std::function<void(int)> hook = [](int) { Sleep(120); };
    return hook;
}

/**
 * Az Equalizer APO config mappája megnyitva. A mappát a Felhasználók csoport is írhatja, ezért mindent a megnyitott
 * mappa leírójához képest, hivatkozás követése nélkül olvasunk, írunk és törlünk (lásd treedel), és újraindításkori
 * törlést itt nem ütemezünk. Ha a mappa nem valódi mappa a várt helyen (`misplaced`), nem nyúlunk hozzá.
 */
class ConfigDir {
public:
    explicit ConfigDir(const std::wstring& path) : path_(path), h_(treedel::openRealDir(path, &misplaced_)) {}
    ConfigDir(const ConfigDir&) = delete;
    ConfigDir& operator=(const ConfigDir&) = delete;
    ~ConfigDir() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    }

    bool ok() const { return h_ != INVALID_HANDLE_VALUE; }
    bool misplaced() const { return misplaced_; }
    const std::wstring& path() const { return path_; }

    /** Szövegfájl beolvasása a kódolásával együtt; `raw`: a fájl eredeti bájtjai (a biztonsági másolathoz). */
    treedel::ReadResult read(const std::wstring& name, TextFile& tf, std::vector<char>* raw = nullptr) const {
        std::vector<char> b;
        const treedel::ReadResult r = ok() ? treedel::readChild(h_, name, b) : treedel::ReadResult::Failed;
        if (r == treedel::ReadResult::Ok) decodeText(b, tf);
        if (raw) *raw = std::move(b);
        return r;
    }
    bool write(const std::wstring& name, const void* data, size_t len) const { return ok() && treedel::writeChild(h_, path_, name, data, len); }
    /** Csak akkor ír, ha ilyen nevű elem még nincs (a biztonsági másolat nem írja felül a korábbit). */
    bool writeNew(const std::wstring& name, const void* data, size_t len) const {
        return ok() && treedel::writeChild(h_, path_, name, data, len, true);
    }
    /**
     * Szövegfájl módosítása egy lépésben, az eredeti kódolásában: beolvassa, az `edit` módosítja a szöveget (igazat ad,
     * ha változott), és az eredményt a fájl helyére teszi. Az Equalizer APO és a szerkesztője rövid időre megnyitva
     * tarthatja a fájlt, ezért néhányszor röviden újrapróbáljuk; minden próbálkozás ÚJRA BEOLVASSA a fájlt, és a
     * módosítást a friss tartalomra teszi, így a közben mentett változás nem vész el (az `edit` ezért többször is
     * lefuthat). Közvetlenül a csere előtt még egyszer megnézi, hogy a fájl nem változott-e a beolvasás óta.
     * @param createIfMissing ha a fájl nincs meg: üres szövegből indul, és létrehozza (különben Missing a válasz)
     * @return Ok: a helyén van (vagy nem volt mit változtatni); Unsafe: a néven nem közönséges fájl áll; Failed
     */
    template <typename Edit>
    treedel::ReadResult updateText(const std::wstring& name, Edit edit, bool createIfMissing) const {
        if (!ok()) return treedel::ReadResult::Failed;
        for (int attempt = 0;; ++attempt) {
            TextFile tf;
            std::vector<char> base;
            const treedel::ReadResult r = read(name, tf, &base);
            if (r == treedel::ReadResult::Unsafe || (r == treedel::ReadResult::Missing && !createIfMissing)) return r;
            if (r != treedel::ReadResult::Failed) {
                if (!edit(tf)) return treedel::ReadResult::Ok;
                const std::vector<char> out = encodeText(tf);
                std::vector<char> now;
                if (treedel::readChild(h_, name, now) == r && now == base && treedel::replaceChild(h_, path_, name, out.data(), out.size()))
                    return treedel::ReadResult::Ok;
            }
            if (attempt >= 4) return treedel::ReadResult::Failed;
            configRetryHook()(attempt);
        }
    }
    /** Fájl (vagy a helyén álló hivatkozás) törlése; a hivatkozás célja érintetlen. Igaz, ha már nincs ott. */
    bool remove(const std::wstring& name) const { return ok() && treedel::removeChild(h_, path_, name, 0, false, 0); }

private:
    std::wstring path_;
    bool misplaced_ = false;
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

/** Igaz, ha a szövegben van pontosan ilyen (szóközök/CR nélkül vett) sor. */
inline bool hasLine(const std::wstring& text, const std::wstring& wanted) {
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t eol = text.find(L'\n', pos);
        if (eol == std::wstring::npos) eol = text.size();
        std::wstring line = text.substr(pos, eol - pos);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t')) line.pop_back();
        size_t a = line.find_first_not_of(L" \t\xFEFF");
        if (a != std::wstring::npos && line.compare(a, std::wstring::npos, wanted) == 0) return true;
        pos = eol + 1;
    }
    return false;
}

/**
 * Van-e Aqulify plugin az Equalizer APO mappájában. Ha a beépülés most nem sikerült, de egy korábbi telepítés
 * pluginja ott maradt, az Equalizer APO azt használhatja tovább: a telepítő záró szövege ilyenkor ezt mondja.
 */
inline bool eqApoPluginPresent(const EqApoInfo& apo) {
    return !apo.installPath.empty() && fileExists(joinPath(apo.installPath, L"VSTPlugins\\Aqulify\\Aqulify.dll"));
}

/**
 * A plugin mappájában maradt, korábban félretett saját példányok (`Aqulify.dll.old-<szám>`, `Aqulify.dll.del-<szám>`)
 * törlése. Igaz, ha valamelyik nem törölhető: egy folyamat még betöltve tartja, tehát a régi plugin fut tovább akkor
 * is, ha a mostani csere simán ment. Csak közönséges fájlhoz nyúl, a mappa ellenőrzött leíróján át (lásd treedel);
 * újraindításkori törlést nem jegyez be.
 */
inline bool oldPluginStillLoaded(const std::wstring& pluginDir) {
    HANDLE dir = treedel::openRealDir(pluginDir);
    if (dir == INVALID_HANDLE_VALUE) return false;
    std::vector<treedel::Entry> items;
    treedel::listDir(dir, items);
    bool loaded = false;
    for (const auto& it : items) {
        if (it.attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const std::wstring original = stripAsideSuffix(it.name);
        if (original == it.name || _wcsicmp(original.c_str(), L"Aqulify.dll") != 0) continue;
        if (!treedel::removeChild(dir, pluginDir, it.name, it.attrs, false, 0)) loaded = true;
    }
    CloseHandle(dir);
    return loaded;
}

/**
 * A sikeres beépülés után: ha a régi plugin be van töltve, a hangszolgáltatás újraindítása. A varázsló a záró oldalán
 * mondja meg, ha a gépet kell újraindítani; csendes módban nincs ablak, ezért ott jelzés marad, és a motor a következő
 * indulásakor írja ki (plugin_reboot.hpp). Ha nincs (már) teendő, egy korábbi frissítés jelzése is törlődik.
 * @return true, ha az új plugin csak a gép újraindítása után lép életbe.
 */
inline bool activatePlugin(const EqApoInfo& apo, bool pluginInUse, bool silent, Logger log,
                           const audiosvc::Ops& ops = audiosvc::systemOps(), HKEY root = HKEY_LOCAL_MACHINE,
                           const wchar_t* appKey = kAppKey) {
    const bool needsReboot = pluginInUse && !restartAudioService(log, ops);
    // A régi példányt már semmi nem tartja betöltve: a félretett fájlja is törölhető
    if (pluginInUse && !needsReboot) oldPluginStillLoaded(joinPath(apo.installPath, L"VSTPlugins\\Aqulify"));
    if (!needsReboot) ee_analyzer::win::setPluginReboot(false, root, appKey);
    else if (silent) ee_analyzer::win::setPluginReboot(true, root, appKey);
    return needsReboot;
}

/**
 * A plugin beillesztése: Aqulify.txt + "Include:" sor a config.txt végére (idempotens).
 * @param pluginInUse true, ha a régi plugin be van töltve (most kellett félretenni, vagy egy korábban félretett példány
 *        nem törölhető): ilyenkor a hangszolgáltatást újra kell indítani.
 * @param configUnsafe true, ha azért nem épültünk be, mert a config mappa vagy a config.txt nem a valódi helyén lévő
 *        közönséges mappa, illetve fájl (hivatkozás): ilyenkor semmit nem írunk, a plugint sem másoljuk be.
 */
inline bool integrateEqApo(const EqApoInfo& apo, const void* dll, size_t dllSize, Logger log, bool* pluginInUse = nullptr,
                           bool* configUnsafe = nullptr) {
    if (configUnsafe) *configUnsafe = false;
    // Előbb a config mappa és a config.txt: ha ezekbe nem írhatunk biztonságosan, a plugin se kerüljön a helyére
    if (!createDirs(apo.configPath)) { log(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigDir, { { "path", aq_i18n::narrow(apo.configPath) } })); return false; }
    const ConfigDir cfg(apo.configPath);
    const std::wstring cfgPath = joinPath(apo.configPath, L"config.txt");
    TextFile tf;
    std::vector<char> original;
    const treedel::ReadResult had = cfg.read(L"config.txt", tf, &original);
    if (cfg.misplaced() || had == treedel::ReadResult::Unsafe) {
        if (configUnsafe) *configUnsafe = true;
        log(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigLink, { { "path", aq_i18n::narrow(cfg.misplaced() ? apo.configPath : cfgPath) } }));
        return false;
    }
    // Ha a config.txt megvan, de most nem olvasható (pl. más program kizárólagosan nyitva tartja), nem írjuk felül üressel
    if (!cfg.ok() || had == treedel::ReadResult::Failed) {
        log(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigDir, { { "path", aq_i18n::narrow(cfg.ok() ? cfgPath : apo.configPath) } }));
        return false;
    }

    const std::wstring pluginDir = joinPath(apo.installPath, L"VSTPlugins\\Aqulify");
    if (!createDirs(pluginDir)) { log(aq_i18n::fmtw(aq_i18n::Msg::ops_errMkdir, { { "path", aq_i18n::narrow(pluginDir) } })); return false; }
    const std::wstring dllPath = joinPath(pluginDir, L"Aqulify.dll");
    if (!replaceFile(dllPath, dll, dllSize, log, pluginInUse)) { log(aq_i18n::fmtw(aq_i18n::Msg::ops_errCopyPlugin, { { "path", aq_i18n::narrow(dllPath) } })); return false; }
    if (oldPluginStillLoaded(pluginDir) && pluginInUse) *pluginInUse = true;
    log(aq_i18n::fmtw(aq_i18n::Msg::ops_pluginCopied, { { "path", aq_i18n::narrow(dllPath) } }));

    const std::string inc =
        "# Aqulify DSP + analizátor csatlakozási pont\r\n"
        "# Ezt a fájlt az Aqulify telepítője kezeli; a beállításokat az Aqulify felületén módosítsd.\r\n"
        "# Bypass 1 = a DSP lánc kikerülése (az analizátor továbbra is kap jelet); Remote 0 = a felület nem vezérli.\r\n"
        "VSTPlugin: Library \"Aqulify\\Aqulify.dll\" Bypass 0 Remote 1\r\n";
    const std::wstring incPath = joinPath(apo.configPath, L"Aqulify.txt");
    if (!cfg.write(L"Aqulify.txt", inc.data(), inc.size())) { log(aq_i18n::fmtw(aq_i18n::Msg::ops_errWrite, { { "path", aq_i18n::narrow(incPath) } })); return false; }

    // Biztonsági másolat az eredeti config.txt-ről, egyszer: a már meglévő másolatot nem írjuk felül
    if (had == treedel::ReadResult::Ok) cfg.writeNew(L"config.txt.aqulify-backup", original.data(), original.size());

    // A config.txt módosítása a fájl éppen aktuális tartalmán (újrapróbáláskor frissen beolvasva, lásd updateText)
    int disabled = 0;
    bool already = false;
    const treedel::ReadResult wrote = cfg.updateText(
        L"config.txt",
        [&](TextFile& t) {
            // Korábban kézzel (Configuration Editorral) felvett Aqulify plugin sorok kikapcsolása,
            // különben a lánc kétszer futna
            std::wstring out;
            size_t pos = 0;
            disabled = 0;
            while (pos < t.text.size()) {
                size_t eol = t.text.find(L'\n', pos);
                const size_t end = eol == std::wstring::npos ? t.text.size() : eol + 1;
                std::wstring line = t.text.substr(pos, end - pos);
                std::wstring low = line;
                for (auto& c : low) c = static_cast<wchar_t>(towlower(c));
                const size_t first = low.find_first_not_of(L" \t");
                if (first != std::wstring::npos && low.compare(first, 10, L"vstplugin:") == 0 &&
                    low.find(L"aqulify.dll") != std::wstring::npos) {
                    line = ownText(t, L"# (Aqulify telepítő: kikapcsolva, az Aqulify.txt beillesztés helyettesíti) ") + line;
                    ++disabled;
                }
                out += line;
                pos = end;
            }
            if (disabled > 0) t.text = out;
            // Ha a beillesztő sor már benne van, és más sem változott, a fájlt nem írjuk újra
            already = hasLine(t.text, kIncludeLine);
            if (already) return disabled > 0;
            if (!t.text.empty() && t.text.back() != L'\n') t.text += L"\r\n";
            t.text += ownText(t, kIncludeComment) + L"\r\n" + kIncludeLine + L"\r\n";
            return true;
        },
        true);
    if (wrote == treedel::ReadResult::Unsafe) {
        if (configUnsafe) *configUnsafe = true;
        log(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigLink, { { "path", aq_i18n::narrow(cfgPath) } }));
        return false;
    }
    if (wrote != treedel::ReadResult::Ok) { log(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigWrite, { { "path", aq_i18n::narrow(cfgPath) } })); return false; }
    if (disabled > 0) log(aq_i18n::fmtw(aq_i18n::Msg::ops_manualDisabled, { { "n", std::to_string(disabled) } }));
    log(aq_i18n::trw(already ? aq_i18n::Msg::ops_alreadyIncluded : aq_i18n::Msg::ops_chained));
    return true;
}

/**
 * A `drop` szerinti sorok kivétele a config.txt-ből (a sort záró szóköz és CR nélkül kapja meg).
 * Ok: a fájlban nincs (már) ilyen sor, vagy nincs is config.txt; Unsafe: a config.txt nem közönséges fájl;
 * Failed: nem lehetett beolvasni vagy visszaírni, a sorok benne maradtak. `changed`: volt ilyen sor, és kikerült.
 */
template <typename Pred>
inline treedel::ReadResult dropConfigLines(const ConfigDir& cfg, Pred drop, bool* changed = nullptr) {
    if (changed) *changed = false;
    bool found = false;
    // A sorokat a fájl éppen aktuális tartalmából vesszük ki (újrapróbáláskor frissen beolvasva, lásd updateText)
    const treedel::ReadResult r = cfg.updateText(
        L"config.txt",
        [&](TextFile& tf) {
            std::wstring out;
            size_t pos = 0;
            found = false;
            while (pos <= tf.text.size()) {
                size_t eol = tf.text.find(L'\n', pos);
                const bool last = eol == std::wstring::npos;
                if (last) eol = tf.text.size();
                std::wstring line = tf.text.substr(pos, eol - pos);
                std::wstring trimmed = line;
                while (!trimmed.empty() && (trimmed.back() == L'\r' || trimmed.back() == L' ')) trimmed.pop_back();
                // Bájtonként kezelt fájlban a saját (ékezetes) megjegyzéssorunk UTF-8 vagy a rendszer kódlapja szerint állhat
                const bool bytes = tf.enc == TextFile::Enc::Bytes;
                if (drop(trimmed) || (bytes && (drop(lineText(tf, trimmed, CP_UTF8)) || drop(lineText(tf, trimmed, CP_ACP))))) {
                    found = true;
                } else {
                    out += line;
                    if (!last) out += L'\n';
                }
                if (last) break;
                pos = eol + 1;
            }
            if (found) tf.text = out;
            return found;
        },
        false);
    if (r == treedel::ReadResult::Missing) return treedel::ReadResult::Ok;
    if (r == treedel::ReadResult::Ok && found && changed) *changed = true;
    return r;
}

/**
 * A saját sorok és a saját beillesztett fájl kivétele az Equalizer APO config mappájából (`includeFile`: a fájl neve).
 * Ami nem sikerült, azt a `stayed` kapja meg egy-egy kiírható sorban. `removedLine`: a config.txt-ből kikerült a sor.
 */
template <typename Pred, typename Stayed>
inline void cleanConfigDir(const EqApoInfo& apo, const std::wstring& includeFile, Pred drop, Stayed stayed, bool* removedLine = nullptr) {
    if (removedLine) *removedLine = false;
    const ConfigDir cfg(apo.configPath);
    if (cfg.misplaced()) {
        stayed(leftBehindText(apo.configPath, true));
        return;
    }
    if (!cfg.ok()) {
        if (dirExists(apo.configPath)) stayed(leftBehindText(apo.configPath, false));
        return;
    }
    const std::wstring cfgPath = joinPath(apo.configPath, L"config.txt");
    const treedel::ReadResult r = dropConfigLines(cfg, drop, removedLine);
    if (r == treedel::ReadResult::Unsafe) stayed(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigLink, { { "path", aq_i18n::narrow(cfgPath) } }));
    else if (r != treedel::ReadResult::Ok) stayed(aq_i18n::fmtw(aq_i18n::Msg::ops_errConfigWrite, { { "path", aq_i18n::narrow(cfgPath) } }));
    if (!cfg.remove(includeFile)) stayed(leftBehindText(joinPath(apo.configPath, includeFile), false));
}

/**
 * Visszavonás: Include sor + Aqulify.txt + plugin DLL. Ami a helyén maradt, az a naplóba és a `left` listába kerül
 * (az eltávolító záró üzenete ebből mondja meg, mit kell kézzel rendbe tenni).
 */
inline void removeEqApoIntegrationIn(const EqApoInfo& apo, Logger log, std::vector<std::wstring>* left = nullptr) {
    // Hiányos telepítésnél is takarítunk: egy korábbi Aqulify-telepítő oda is bemásolhatta a plugint
    if (!apo.present()) return;
    bool removedLine = false;
    cleanConfigDir(
        apo, L"Aqulify.txt", [](const std::wstring& t) { return t == kIncludeLine || t == kIncludeComment; },
        [&](const std::wstring& line) {
            if (log) log(line);
            if (left) left->push_back(line);
        },
        &removedLine);
    if (removedLine && log) log(aq_i18n::trw(aq_i18n::Msg::ops_lineRemoved));
    // Az EQ APO a config változását figyeli és elengedi a plugint; adunk neki egy kis időt
    const std::wstring dll = joinPath(apo.installPath, L"VSTPlugins\\Aqulify\\Aqulify.dll");
    for (int i = 0; i < 20 && fileExists(dll); ++i) {
        if (DeleteFileW(dll.c_str())) break;
        Sleep(250);
    }
    deleteTreeLogged(joinPath(apo.installPath, L"VSTPlugins\\Aqulify"), log, left);
}

inline void removeEqApoIntegration(Logger log, std::vector<std::wstring>* left = nullptr) {
    removeEqApoIntegrationIn(detectEqApo(), log, left);
}


// ------------------------------------------------------------------ régi név (AetherAudio, 1.4.8-ig)
/**
 * A régi program beállításfájljainak átvétele az új adatmappába (ha ott még nincs ilyen nevű). Mindkét mappát
 * átlagos jogú program is írhatja, ezért nem útvonalon másolunk: mindkét mappát hivatkozás követése nélkül nyitjuk
 * meg, és a tényleges helyüket ellenőrizzük; a forrásból csak közönséges fájlt olvasunk be (hivatkozást és több
 * névvel elérhető fájlt nem, különben egy másik program egy számára nem olvasható fájlt másoltathatna ki velünk);
 * a célba pedig csak új fájlt hozunk létre, a mappa leírójához képest.
 * @param incomplete igaz, ha egy meglévő régi beállításfájl átvétele elmaradt (elutasítás, zárolás vagy írási hiba
 *        miatt). Az nem számít ennek, ha az Aqulify-nak már van sajátja.
 * @return az átvett fájlok száma
 */
inline int takeOverSettings(const std::wstring& oldData, const std::wstring& newData, std::initializer_list<const wchar_t*> files,
                            Logger log, bool* incomplete = nullptr) {
    if (incomplete) *incomplete = false;
    const auto unsafe = [&](const std::wstring& path) {
        log(aq_i18n::fmtw(aq_i18n::Msg::ops_settingsNotTaken, { { "path", aq_i18n::narrow(path) } }));
    };
    bool srcMisplaced = false, dstMisplaced = false;
    HANDLE src = treedel::openRealDir(oldData, &srcMisplaced);
    if (src == INVALID_HANDLE_VALUE) {
        if (srcMisplaced) {
            unsafe(oldData);
            if (incomplete) *incomplete = true;
        }
        return 0;   // nincs régi adatmappa, vagy nem valódi mappa a helyén
    }
    HANDLE dst = treedel::openRealDir(newData, &dstMisplaced);
    if (dst == INVALID_HANDLE_VALUE && dstMisplaced) unsafe(newData);
    int taken = 0;
    for (const wchar_t* f : files) {
        std::vector<char> data;
        const treedel::ReadResult r = treedel::readChild(src, f, data);
        if (r == treedel::ReadResult::Missing) continue;
        bool done = false;
        if (dst != INVALID_HANDLE_VALUE) {
            LONG st = 0;
            HANDLE existing = treedel::openChild(dst, f, FILE_READ_ATTRIBUTES, &st);
            if (existing != INVALID_HANDLE_VALUE) {
                CloseHandle(existing);
                continue;   // az Aqulify-nak már van sajátja (vagy áll ott valami): nem írjuk felül, és ez nem hiba
            }
            if (r == treedel::ReadResult::Unsafe) {
                unsafe(joinPath(oldData, f));
            } else if (r == treedel::ReadResult::Ok && st == treedel::kNtNameNotFound &&
                       treedel::writeChild(dst, newData, f, data.data(), data.size(), true)) {
                done = true;
                ++taken;
                log(aq_i18n::fmtw(aq_i18n::Msg::ops_settingTaken, { { "file", aq_i18n::narrow(std::wstring(f)) } }));
            }
        }
        if (!done && incomplete) *incomplete = true;
    }
    if (dst != INVALID_HANDLE_VALUE) CloseHandle(dst);
    CloseHandle(src);
    return taken;
}

/**
 * A régi adatmappa átvétele és eltakarítása: a beállításfájlok átkerülnek az új adatmappába (lásd takeOverSettings),
 * utána a régi mappa törlődik. Ha egy meglévő beállításfájl átvétele elmaradt, a régi mappa a helyén marad, hogy a
 * beállítás ne vesszen el, és a napló megnevezi.
 * @return igaz, ha minden átvehető beállítás átkerült, és a régi mappa törlésre került (annak eredménye a naplóban)
 */
inline bool migrateLegacyData(const std::wstring& oldData, const std::wstring& newData, Logger log) {
    bool incomplete = false;
    takeOverSettings(oldData, newData, { L"params.bin", L"ir.bin" }, log, &incomplete);
    if (incomplete) {
        log(aq_i18n::fmtw(aq_i18n::Msg::ops_legacyDataKept, { { "path", aq_i18n::narrow(oldData) } }));
        return false;
    }
    // A régi adatmappát átlagos jogú program is írhatja: ami ott zárolt, a helyén marad (nincs újraindításkori törlés)
    deleteTreeLogged(oldData, log);
    return true;
}

/**
 * A régi nevű program telepítési mappájába került fájlok. Forrás: a csomaglista története a CMakeLists.txt-ben
 * (mind a 11 régi kiadás, az 1.4.8-ig), és a régi telepítő által létrehozott Uninstall.exe. A régi felület az
 * adatait nem ide, hanem a felhasználó helyi adatmappájába írta.
 */
inline std::vector<std::wstring> legacyOwnFiles(const std::wstring& oldName) {
    return { oldName + L".exe", oldName + L"Gui.exe", L"plugin\\" + oldName + L".dll", L"Uninstall.exe",
             L"gui\\gui_integrated_system.html", L"gui\\autoeq_index.js", L"gui\\three.min.js", L"gui\\three.js-LICENSE.txt",
             L"OLVASS_EL.md" };
}

/**
 * A régi program telepítési mappájának eltakarítása frissítéskor: csak a régi program saját fájljai törlődnek
 * (lásd removeOwnFiles), utána az üres mappák. Ha valaki saját mappába telepítette (például D:\Zene), a benne lévő
 * többi fájl megmarad, és a napló megnevezi a mappát.
 */
inline OwnRemoval removeLegacyInstallDir(const std::wstring& oldDir, const std::wstring& oldName, Logger log) {
    const OwnRemoval rm = removeOwnFiles(oldDir, legacyOwnFiles(oldName));
    if (rm.misplaced || rm.ownLeft) log(leftBehindText(oldDir, rm.misplaced));
    if (rm.foreignLeft)
        log(aq_i18n::fmtw(aq_i18n::Msg::ops_legacyForeignLeft, { { "name", aq_i18n::narrow(oldName) }, { "path", aq_i18n::narrow(oldDir) } }));
    return rm;
}

/**
 * A korábbi "AetherAudio" telepítés eltávolítása frissítéskor: futó motor/felület, EQ APO plugin sora
 * (különben két plugin dolgozna egymás után), parancsikonok, automatikus indítás, programmappa,
 * eltávolító bejegyzés. A ProgramData beállításai (params.bin, ir.bin) átkerülnek az Aqulify mappájába.
 */
inline void removeLegacyAetherAudio(Logger log) {
    const std::wstring oldName = std::wstring(L"Aether") + L"Audio";
    const std::wstring oldUninstKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + oldName;
    std::wstring oldDir = regReadString(HKEY_LOCAL_MACHINE, oldUninstKey.c_str(), L"InstallLocation");
    if (oldDir.empty()) oldDir = joinPath(knownFolder(FOLDERID_ProgramFiles), oldName);
    const std::wstring oldData = joinPath(knownFolder(FOLDERID_ProgramData), oldName);
    const EqApoInfo apo = detectEqApo();
    const bool present = fileExists(joinPath(oldDir, oldName + L".exe")) || dirExists(oldData) ||
                         (apo.present() && fileExists(joinPath(apo.configPath, oldName + L".txt")));
    if (!present) return;
    log(aq_i18n::fmtw(aq_i18n::Msg::ops_legacyFound, { { "name", aq_i18n::narrow(oldName) } }));

    // 1. Futó régi motor és felület
    const std::wstring oldWndClass = oldName + L"EngineWnd";
    for (int round = 0; round < 3; ++round) {
        HWND w = nullptr;
        while ((w = FindWindowExW(nullptr, w, oldWndClass.c_str(), nullptr)) != nullptr) PostMessageW(w, WM_CLOSE, 0, 0);
        for (int i = 0; i < 20 && FindWindowW(oldWndClass.c_str(), nullptr); ++i) Sleep(100);
    }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (_wcsicmp(pe.szExeFile, (oldName + L".exe").c_str()) != 0 && _wcsicmp(pe.szExeFile, (oldName + L"Gui.exe").c_str()) != 0) continue;
            if (HANDLE pr = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID)) {
                TerminateProcess(pr, 0);
                WaitForSingleObject(pr, 3000);
                CloseHandle(pr);
            }
        }
        CloseHandle(snap);
    }

    // 2. EQ APO: régi Include sor, include fájl és plugin DLL
    if (apo.present()) {
        const std::wstring oldInclude = L"Include: " + oldName + L".txt";
        const std::wstring oldComment = L"# " + oldName + L" (a telepítő adta hozzá";
        bool removedLine = false;
        cleanConfigDir(
            apo, oldName + L".txt", [&](const std::wstring& t) { return t == oldInclude || t.rfind(oldComment, 0) == 0; },
            [&](const std::wstring& line) { log(line); }, &removedLine);
        if (removedLine) log(aq_i18n::fmtw(aq_i18n::Msg::ops_legacyLineRemoved, { { "name", aq_i18n::narrow(oldName) } }));
        const std::wstring oldDll = joinPath(apo.installPath, L"VSTPlugins\\" + oldName + L"\\" + oldName + L".dll");
        for (int i = 0; i < 20 && fileExists(oldDll); ++i) {
            if (DeleteFileW(oldDll.c_str())) break;
            Sleep(250);
        }
        deleteTreeLogged(joinPath(apo.installPath, L"VSTPlugins\\" + oldName), log);
    }

    // 3. Beállítások átvétele (ha az Aqulify-nak még nincs sajátja)
    const std::wstring newData = joinPath(knownFolder(FOLDERID_ProgramData), L"Aqulify");
    createDirs(newData);
    // A régi adatmappa csak akkor törlődik, ha a beállítások átvétele nem maradt el (lásd migrateLegacyData)
    migrateLegacyData(oldData, newData, log);

    // 4. Parancsikonok, automatikus indítás, programmappa, eltávolító bejegyzés
    deleteTreeLogged(joinPath(knownFolder(FOLDERID_CommonPrograms), oldName), log);
    DeleteFileW(joinPath(knownFolder(FOLDERID_PublicDesktop), oldName + L".lnk").c_str());
    regDeleteValue(HKEY_CURRENT_USER, kRunKey, oldName.c_str());
    regDeleteValue(HKEY_LOCAL_MACHINE, kRunKey, oldName.c_str());
    if (dirExists(oldDir) && fileExists(joinPath(oldDir, oldName + L".exe"))) removeLegacyInstallDir(oldDir, oldName, log);
    regDeleteTree(HKEY_LOCAL_MACHINE, oldUninstKey.c_str());
    regDeleteTree(HKEY_LOCAL_MACHINE, (L"Software\\" + oldName).c_str());
    log(aq_i18n::fmtw(aq_i18n::Msg::ops_legacyRemoved, { { "name", aq_i18n::narrow(oldName) } }));
}

// ------------------------------------------------------------------ rendszer integráció

/** ProgramData\Aqulify: a motor (felhasználó) írja, az audiodg (LOCAL SERVICE) olvassa/naplóz. */
inline void prepareDataDir() {
    const std::wstring dir = joinPath(knownFolder(FOLDERID_ProgramData), L"Aqulify");
    createDirs(dir);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;IU)(A;OICI;FA;;;LS)(A;OICI;0x1301bf;;;BU)(A;OICI;FR;;;WD)",
            SDDL_REVISION_1, &sd, nullptr)) {
        SetFileSecurityW(dir.c_str(), DACL_SECURITY_INFORMATION, sd);
        LocalFree(sd);
    }
}

inline bool createShortcut(const std::wstring& lnk, const std::wstring& target, const std::wstring& args,
                           const std::wstring& desc, const std::wstring& workDir) {
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&sl))))
        return false;
    sl->SetPath(target.c_str());
    sl->SetArguments(args.c_str());
    sl->SetDescription(desc.c_str());
    sl->SetWorkingDirectory(workDir.c_str());
    sl->SetIconLocation(target.c_str(), 0);
    IPersistFile* pf = nullptr;
    bool ok = false;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&pf)))) {
        ok = SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
        pf->Release();
    }
    sl->Release();
    return ok;
}

/** A futó motor(ok) és felület(ek) bezárása (tálcaablak WM_CLOSE, végső esetben a folyamat leállítása). */
inline void closeRunningEngine(const std::wstring& exePath) {
    for (int round = 0; round < 3; ++round) {
        HWND w = nullptr;
        while ((w = FindWindowExW(nullptr, w, kEngineWindowClass, nullptr)) != nullptr) PostMessageW(w, WM_CLOSE, 0, 0);
        for (int i = 0; i < 20 && FindWindowW(kEngineWindowClass, nullptr); ++i) Sleep(100);
    }
    // Más munkamenetben (vagy beragadt) futó példány: folyamat név + útvonal alapján
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        const bool isEngine = _wcsicmp(pe.szExeFile, L"Aqulify.exe") == 0;
        const bool isGui = _wcsicmp(pe.szExeFile, L"AqulifyGui.exe") == 0;
        if (!isEngine && !isGui) continue;
        HANDLE p = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t img[MAX_PATH];
        DWORD n = MAX_PATH;
        // A felület (AqulifyGui.exe) ugyanabban a mappában van, mint a motor
        std::wstring want = exePath;
        if (isGui && !want.empty()) {
            const size_t sl = want.find_last_of(L"\\/");
            want = (sl == std::wstring::npos ? std::wstring() : want.substr(0, sl + 1)) + L"AqulifyGui.exe";
        }
        if (QueryFullProcessImageNameW(p, 0, img, &n) && (want.empty() || _wcsicmp(img, want.c_str()) == 0)) {
            // A motor az ablaka eltűnése után még menti az állapotot és rendben leáll: addig várunk rá (legfeljebb
            // 10 mp), különben a kilövés „rendellenes leállás” jelentést okozna a következő indításkor.
            if (isEngine && WaitForSingleObject(p, 10000) == WAIT_OBJECT_0) {
                CloseHandle(p);
                continue;
            }
            TerminateProcess(p, 0);
            WaitForSingleObject(p, 3000);
        }
        CloseHandle(p);
    }
    CloseHandle(snap);
}

/**
 * Megnyitás az Asztal shell-jén keresztül, tehát a felhasználó normál jogaival. Ha a shell nem érhető el, hamissal tér
 * vissza, és semmit nem indít: emelt jogú tartalék itt szándékosan nincs (a böngésző soha ne fusson rendszergazdaként).
 */
inline bool shellOpenUnelevated(const std::wstring& target, const std::wstring& args, const std::wstring& dir) {
    bool ok = false;
    IShellWindows* sw = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_IShellWindows,
                                   reinterpret_cast<void**>(&sw)))) {
        VARIANT loc, empty;
        VariantInit(&loc);
        VariantInit(&empty);
        long hwnd = 0;
        IDispatch* disp = nullptr;
        if (sw->FindWindowSW(&loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &disp) == S_OK && disp) {
            IServiceProvider* sp = nullptr;
            if (SUCCEEDED(disp->QueryInterface(IID_IServiceProvider, reinterpret_cast<void**>(&sp)))) {
                IShellBrowser* sb = nullptr;
                if (SUCCEEDED(sp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void**>(&sb)))) {
                    IShellView* sv = nullptr;
                    if (SUCCEEDED(sb->QueryActiveShellView(&sv))) {
                        IDispatch* bg = nullptr;
                        if (SUCCEEDED(sv->GetItemObject(SVGIO_BACKGROUND, IID_IDispatch, reinterpret_cast<void**>(&bg)))) {
                            IShellFolderViewDual* fv = nullptr;
                            if (SUCCEEDED(bg->QueryInterface(IID_IShellFolderViewDual, reinterpret_cast<void**>(&fv)))) {
                                IDispatch* app = nullptr;
                                if (SUCCEEDED(fv->get_Application(&app))) {
                                    IShellDispatch2* sd = nullptr;
                                    if (SUCCEEDED(app->QueryInterface(IID_IShellDispatch2, reinterpret_cast<void**>(&sd)))) {
                                        BSTR file = SysAllocString(target.c_str());
                                        VARIANT vArgs, vDir, vOp, vShow;
                                        VariantInit(&vArgs); VariantInit(&vDir); VariantInit(&vOp); VariantInit(&vShow);
                                        vArgs.vt = VT_BSTR; vArgs.bstrVal = SysAllocString(args.c_str());
                                        vDir.vt = VT_BSTR; vDir.bstrVal = SysAllocString(dir.c_str());
                                        vShow.vt = VT_I4; vShow.lVal = SW_SHOWNORMAL;
                                        ok = SUCCEEDED(sd->ShellExecute(file, vArgs, vDir, vOp, vShow));
                                        SysFreeString(file);
                                        VariantClear(&vArgs);
                                        VariantClear(&vDir);
                                        sd->Release();
                                    }
                                    app->Release();
                                }
                                fv->Release();
                            }
                            bg->Release();
                        }
                        sv->Release();
                    }
                    sb->Release();
                }
                sp->Release();
            }
            disp->Release();
        }
        sw->Release();
    }
    return ok;
}

/**
 * Program indítása NEM emelt jogosultsággal egy emelt telepítőből, hogy a motor a felhasználó normál jogaival fusson.
 * Ha az Asztal shell-je nem érhető el, közvetlenül indítja el.
 */
inline bool launchUnelevated(const std::wstring& exe, const std::wstring& args) {
    bool ok = shellOpenUnelevated(exe, args, parentDir(exe));
    if (!ok) {
        ok = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), args.c_str(), parentDir(exe).c_str(),
                                                    SW_SHOWNORMAL)) > 32;
    }
    return ok;
}

} // namespace aether_setup
