#pragma once
/**
 * @file cable_ops.hpp
 * @brief A VB-CABLE (a VB-Audio Software virtuális hangkábele) felajánlott telepítése az Aqulify telepítőjéből.
 *
 * A kábel a „Minden hang (rendszerhang is)” módhoz kell. Nem csomagoljuk be: a telepítő a gyártó állandó címéről
 * tölti le, és csak akkor, ha a felhasználó kérte (jelölőnégyzet vagy /DOWNLOADCABLE). A gyártó írásban hozzájárult,
 * és megadta a csendes telepítés hívását (-h -i -H; siker: 0 kilépési kód; utána újraindítás kell).
 *
 * A telepítő rendszergazdai jogon fut, ezért a gyártó telepítője is azon indul. Indítás előtt minden lépésnek
 * sikerülnie kell (verified_fetch.hpp), különben semmi nem indul el, és a letöltött fájlok törlődnek:
 *  1. védett, új munkamappa;
 *  2. letöltés https-en, a zip rögzített méretével és SHA-256 kivonatával (ez a nem aláírt .inf fájlokat is lefedi);
 *  3. kicsomagolás a Windows saját tar.exe-jével (teljes rendszerútvonal), a zip zárolva marad;
 *  4. a kicsomagolt mappa pontosan a rögzített fájllista (név és méret), mappa és hivatkozás nélkül;
 *  5. a gyártó telepítője zárolva: rögzített SHA-256, érvényes aláírás, engedélyezett aláírónév;
 *  6. indítás a zárolt fájlból, a kicsomagolt mappából mint munkakönyvtárból, a védett mappán belüli ideiglenes
 *     mappával (TEMP/TMP), legfeljebb 15 perc várakozással;
 *  7. „telepítve” csak akkor, ha a futás után a kábel megtalálható a gépen (finalOutcome).
 *
 * Ha a gyártó ugyanazon a néven új csomagot tesz ki, a 2. lépés elutasítja: az ajánlat ilyenkor a kézi telepítésre
 * (www.vb-cable.com) esik vissza, amíg a rögzített értékeket a következő kiadásunk nem frissíti.
 * Az eltávolítónk a kábelhez nem nyúl. Teszt: src/test_cable_setup.cpp.
 */
#include "verified_fetch.hpp"

#include <cwchar>
#include <functional>
#include <string>
#include <vector>

namespace aether_setup::cable {

// ------------------------------------------------------------------ a rögzített csomag

struct PackageFile {
    const wchar_t* name;
    uint64_t size;
};

struct Package {
    const wchar_t* url;               // állandó, verziózott cím
    fetch::Pin zip;                   // a letöltött zip
    const PackageFile* files;         // a zip teljes tartalma
    size_t fileCount;
    const wchar_t* setupName;         // a 64 bites telepítő neve a zipben
    fetch::Pin setup;                 // a telepítő
    const wchar_t* const* signers;    // az elfogadott aláírónevek
    size_t signerCount;
    const wchar_t* installArgs;       // a gyártó csendes telepítési kapcsolói
};

/**
 * VBCABLE_Driver_Pack46.zip (illesztőprogram 3.5.2.0). Az értékek a gyártó oldaláról 2026-12-22-én letöltött
 * csomagból valók; a telepítő aláírója akkor: „BUREL VINCENT Entrepreneur individuel” (GlobalSign EV kódaláíró lánc).
 */
inline constexpr PackageFile kPack46Files[] = {
    { L"pin_in.ico", 7358 },
    { L"pin_out.ico", 7358 },
    { L"readme.txt", 3846 },
    { L"vbaudio_cable_2003.cat", 8868 },
    { L"vbaudio_cable_2003.sys", 34024 },
    { L"vbaudio_cable_vista.cat", 8872 },
    { L"vbaudio_cable_vista.sys", 34024 },
    { L"vbaudio_cable_win7.cat", 8868 },
    { L"vbaudio_cable_win7.sys", 34024 },
    { L"vbaudio_cable_xp.cat", 8860 },
    { L"vbaudio_cable_xp.sys", 34024 },
    { L"vbaudio_cable64_2003.cat", 8876 },
    { L"vbaudio_cable64_2003.sys", 41192 },
    { L"vbaudio_cable64_vista.cat", 8880 },
    { L"vbaudio_cable64_vista.sys", 41192 },
    { L"vbaudio_cable64_win10.cat", 12993 },
    { L"vbaudio_cable64_win10.sys", 144632 },
    { L"vbaudio_cable64_win7.cat", 8876 },
    { L"vbaudio_cable64_win7.sys", 41192 },
    { L"vbaudio_cable64arm_win10.sys", 152824 },
    { L"VBCABLE_ControlPanel.exe", 930848 },
    { L"VBCABLE_Setup.exe", 914176 },
    { L"VBCABLE_Setup_x64.exe", 937728 },
    { L"vbMmeCable_2003.inf", 4586 },
    { L"vbMmeCable_vista.inf", 4142 },
    { L"vbMmeCable_win7.inf", 4138 },
    { L"vbMmeCable_xp.inf", 4576 },
    { L"vbMmeCable64_2003.inf", 4596 },
    { L"vbMmeCable64_vista.inf", 4150 },
    { L"vbMmeCable64_win10.inf", 11361 },
    { L"vbMmeCable64_win7.inf", 4146 },
};
inline constexpr const wchar_t* kVbAudioSigners[] = { L"BUREL VINCENT Entrepreneur individuel" };
inline constexpr Package kVbCablePack46 = {
    L"https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip",
    { 1324680ull, "bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90" },
    kPack46Files,
    sizeof(kPack46Files) / sizeof(kPack46Files[0]),
    L"VBCABLE_Setup_x64.exe",
    { 937728ull, "734c35dfa6d98f48782a451633ceb471166ec70d60482fd89a1123d0ee3c4f41" },
    kVbAudioSigners,
    sizeof(kVbAudioSigners) / sizeof(kVbAudioSigners[0]),
    L"-h -i -H",
};

/** A gyártó oldala: ezt mutatjuk kézi telepítéshez és az eredet megjelöléséhez. */
inline constexpr const wchar_t* kVbCablePage = L"www.vb-cable.com";
/** Ugyanez megnyitható címként. Rögzített érték: a hivatkozás mindig ezt nyitja, bármi áll a lefordított szövegben. */
inline constexpr const wchar_t* kVbCableUrl = L"https://www.vb-cable.com";

/** A hangkábel oldalának szövege két részben: a sima bekezdések, és a kattintható címet tartalmazó utolsó. */
struct PageText {
    std::wstring plain, linked;   // linked üres: a szövegben nincs benne a cím, minden a plain-ben van
};
inline PageText splitPageText(const std::wstring& text) {
    const std::wstring page = kVbCablePage;
    const size_t at = text.find(page);
    if (at == std::wstring::npos) return { text, L"" };
    const size_t nl = text.rfind(L"\n\n", at);
    const size_t from = nl == std::wstring::npos ? 0 : nl + 2;
    return { nl == std::wstring::npos ? L"" : text.substr(0, nl),
             text.substr(from, at - from) + L"<a>" + page + L"</a>" + text.substr(at + page.size()) };
}
/** A gyártó kérése szerint szó szerint, fordítás nélkül megjelenítendő mondat. */
inline constexpr const wchar_t* kVbCableDonationLine = L"VB-CABLE is a donationware, all participations are welcome.";

// ------------------------------------------------------------------ parancssor

/** A parancssor kapcsolói: a program neve nélkül, és csak a „/D=” előtt (ami utána áll, az telepítési útvonal). */
inline std::wstring switchPart(const std::wstring& cmd) {
    size_t i = 0;
    while (i < cmd.size() && iswspace(cmd[i])) ++i;
    if (i < cmd.size() && cmd[i] == L'"') {
        const size_t q = cmd.find(L'"', i + 1);
        i = q == std::wstring::npos ? cmd.size() : q + 1;
    } else {
        while (i < cmd.size() && !iswspace(cmd[i])) ++i;
    }
    std::wstring rest = cmd.substr(i);
    const size_t d = rest.find(L"/D=");
    if (d != std::wstring::npos) rest.resize(d);
    return rest;
}

/** Igaz, ha a kapcsoló önálló szóként szerepel (kis- és nagybetűtől függetlenül); részszó vagy útvonalrész nem számít. */
inline bool hasExactSwitch(const std::wstring& cmd, const wchar_t* sw) {
    std::wstring hay = switchPart(cmd), needle = sw;
    for (auto& c : hay) c = static_cast<wchar_t>(towlower(c));
    for (auto& c : needle) c = static_cast<wchar_t>(towlower(c));
    if (needle.empty()) return false;
    for (size_t pos = hay.find(needle); pos != std::wstring::npos; pos = hay.find(needle, pos + 1)) {
        const size_t end = pos + needle.size();
        const bool startOk = pos == 0 || iswspace(hay[pos - 1]);
        const bool endOk = end == hay.size() || iswspace(hay[end]);
        if (startOk && endOk) return true;
    }
    return false;
}

/** A kábelt csendes módban csak a kifejezett /DOWNLOADCABLE kapcsoló kéri; a frissítő hívása (/S /launch) soha. */
inline bool cableRequested(const std::wstring& cmd) { return hasExactSwitch(cmd, L"/downloadcable"); }

// ------------------------------------------------------------------ felismerés

inline constexpr const wchar_t* kUninstallBase = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
/** A VB-CABLE saját eltávolító-kulcsa (a gyártó telepítője írja). A gyártó más termékei más kulcsot használnak. */
inline constexpr const wchar_t* kVbCableUninstallName = L"VB:VBCABLE {87459874-1236-4469}";
inline constexpr const wchar_t* kRenderBase = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render";
/** Az illesztőprogram neve a hangvégpontokon (az .inf DeviceName értéke). */
inline constexpr const wchar_t* kVbCableDeviceName = L"VB-Audio Virtual Cable";
/** A hangvégpont tulajdonsága, amely az illesztőprogram nevét hordozza (PKEY_DeviceInterface_FriendlyName). */
inline constexpr const wchar_t* kEndpointInterfaceName = L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6";

/** Pontos egyezés kell: ugyanennek a gyártónak más virtuális eszközei is „VB-Audio …” néven futnak. */
inline bool isVbCableName(const std::wstring& name) { return _wcsicmp(name.c_str(), kVbCableDeviceName) == 0; }

inline bool uninstallKeyPresent(HKEY root, const wchar_t* base, REGSAM view) {
    const std::wstring key = std::wstring(base) + L"\\" + kVbCableUninstallName;
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

/** Van-e jelen lévő (nem eltávolított) lejátszó végpont, amelynek az illesztőprogramja a VB-CABLE. */
inline bool cableEndpointPresent(HKEY root, const wchar_t* renderBase, REGSAM view) {
    HKEY base;
    if (RegOpenKeyExW(root, renderBase, 0, KEY_ENUMERATE_SUB_KEYS | view, &base) != ERROR_SUCCESS) return false;
    bool found = false;
    wchar_t sub[256];
    for (DWORD i = 0; !found; ++i) {
        DWORD n = 256;
        if (RegEnumKeyExW(base, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY dev;
        if (RegOpenKeyExW(base, sub, 0, KEY_QUERY_VALUE | view, &dev) != ERROR_SUCCESS) continue;
        DWORD state = 0, size = sizeof(state), type = 0;
        const bool hasState = RegQueryValueExW(dev, L"DeviceState", nullptr, &type, reinterpret_cast<BYTE*>(&state), &size) == ERROR_SUCCESS &&
                              type == REG_DWORD;
        RegCloseKey(dev);
        if (!hasState || (state & 0xF) == 4) continue;   // 4 = DEVICE_STATE_NOTPRESENT: eltávolított eszköz maradványa
        HKEY props;
        const std::wstring p = std::wstring(sub) + L"\\Properties";
        if (RegOpenKeyExW(base, p.c_str(), 0, KEY_QUERY_VALUE | view, &props) != ERROR_SUCCESS) continue;
        wchar_t buf[512] = {};
        DWORD bytes = sizeof(buf) - sizeof(wchar_t);
        if (RegQueryValueExW(props, kEndpointInterfaceName, nullptr, &type, reinterpret_cast<BYTE*>(buf), &bytes) == ERROR_SUCCESS &&
            type == REG_SZ && isVbCableName(buf)) {
            found = true;
        }
        RegCloseKey(props);
    }
    RegCloseKey(base);
    return found;
}

/** Mi van a gépen a VB-CABLE-ből. Más virtuális hangeszköz (akár ugyanettől a gyártótól) nem számít. */
enum class Presence {
    Absent,     // semmi
    NoDevice,   // a gyártó telepítője bejegyezte (eltávolító-kulcs), de hangeszköze nincs: újraindítás előtti vagy sérült állapot
    Working,    // van jelen lévő hangeszköze: használható, nincs teendő
};

/** A felismerés magja (a gyökér és a kulcsok a teszt miatt paraméterek). A hangeszköz megléte az erősebb jel. */
inline Presence cablePresenceIn(HKEY root, const wchar_t* uninstallBase, const wchar_t* renderBase) {
    if (cableEndpointPresent(root, renderBase, KEY_WOW64_64KEY)) return Presence::Working;
    if (uninstallKeyPresent(root, uninstallBase, KEY_WOW64_64KEY) || uninstallKeyPresent(root, uninstallBase, KEY_WOW64_32KEY))
        return Presence::NoDevice;
    return Presence::Absent;
}

inline Presence cablePresence() { return cablePresenceIn(HKEY_LOCAL_MACHINE, kUninstallBase, kRenderBase); }

/** A gépen van-e a VB-CABLE bármilyen nyoma (bejegyzés vagy hangeszköz). */
inline bool vbCableInstalled() { return cablePresence() != Presence::Absent; }

/** ARM64-es Windows (ott az x64-es telepítőnk emulálva fut): a csomag x64-es telepítőjét ott nem ajánljuk fel. */
inline bool isArm64Windows() {
    using Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    const Fn fn = k ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(k, "IsWow64Process2"))) : nullptr;
    USHORT proc = 0, native = 0;
    return fn && fn(GetCurrentProcess(), &proc, &native) && native == IMAGE_FILE_MACHINE_ARM64;
}

// ------------------------------------------------------------------ kicsomagolás és tartalom

/** A zárolt zip kicsomagolása a Windows saját tar.exe-jével (System32, teljes útvonal), ablak nélkül. */
inline fetch::Error extractZip(const fetch::LockedFile& zip, const std::wstring& destDir, DWORD timeoutMs = 120000,
                               const std::wstring& tempDir = {}) {
    if (!zip.valid()) return fetch::Error::Open;
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return fetch::Error::Launch;
    const std::wstring tar = std::wstring(sys) + L"\\tar.exe";
    if (GetFileAttributesW(tar.c_str()) == INVALID_FILE_ATTRIBUTES) return fetch::Error::Launch;
    DWORD code = 1;
    const std::wstring args = L"-xf \"" + zip.path() + L"\" -C \"" + destDir + L"\"";
    const fetch::Error e = fetch::runProcess(tar, args, destDir, timeoutMs, &code, true, tempDir);
    if (e != fetch::Error::None) return e;
    return code == 0 ? fetch::Error::None : fetch::Error::Launch;
}

/**
 * A mappa tartalma pontosan a rögzített lista-e: minden várt fájl megvan a várt mérettel, és semmi más nincs benne
 * (se idegen fájl, se almappa, se hivatkozás). A nevek betűre egyeznek.
 */
inline bool contentsMatch(const std::wstring& dir, const PackageFile* files, size_t count) {
    if (!files || count == 0) return false;
    std::vector<bool> seen(count, false);
    size_t found = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) { ok = false; break; }
        size_t idx = count;
        for (size_t i = 0; i < count; ++i)
            if (name == files[i].name) { idx = i; break; }
        const uint64_t size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        if (idx == count || seen[idx] || size != files[idx].size) { ok = false; break; }
        seen[idx] = true;
        ++found;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok && found == count;
}

// ------------------------------------------------------------------ előkészítés és telepítés

enum class Outcome {
    NotRequested,      // a felhasználó nem kérte
    Unsupported,       // ARM64: nem ajánljuk fel
    AlreadyInstalled,  // a VB-CABLE működő hangeszközzel már a gépen van: nincs teendő
    NoDevice,          // be van jegyezve, de hangeszköze nincs, és újratelepítést nem kértek: újraindítás kell
    Ready,             // (csak az előkészítés eredménye) minden ellenőrzés sikerült, a telepítő indítható
    SetupOk,           // (csak a futtatás eredménye) a gyártó telepítője 0 kóddal lépett ki; ez még nem „telepítve”
    Installed,         // a gyártó telepítője 0 kóddal lépett ki, ÉS utána a kábel megtalálható a gépen
    InstalledUnclean,  // a kábel megjelent a gépen, de a gyártó telepítője hibát jelzett vagy nem ért véget időben
    NotDetected,       // a gyártó telepítője 0 kóddal lépett ki, de utána a kábel nem található a gépen
    PrepareFailed,     // nem jött létre védett munkamappa
    DownloadFailed,    // a letöltés nem sikerült
    VerifyFailed,      // a csomag vagy a telepítő nem a rögzített, ellenőrzött változat
    ExtractFailed,     // a kicsomagolás nem sikerült
    SetupFailed,       // a gyártó telepítője nem indult el, nem 0 kóddal lépett ki, vagy a kódja nem olvasható ki
    TimedOut,          // a gyártó telepítője nem lépett ki időben (nem vártunk rá tovább, a folyamatát leállítottuk)
};

inline bool failed(Outcome o) {
    return o == Outcome::PrepareFailed || o == Outcome::DownloadFailed || o == Outcome::VerifyFailed ||
           o == Outcome::ExtractFailed || o == Outcome::SetupFailed || o == Outcome::TimedOut || o == Outcome::NotDetected;
}

/** A kábel a mostani futás végén a gépen van-e úgy, hogy a mi telepítőnk indította a telepítését. */
inline bool installedNow(Outcome o) { return o == Outcome::Installed || o == Outcome::InstalledUnclean; }

enum class Step { Download, Verify, Setup };

/**
 * Meddig várunk a gyártó telepítőjére. Rejtett ablakkal fut (-h), a felhasználó nem tudja bezárni, a mi ablakunk
 * pedig a telepítés alatt nem szakítható meg: ezért a várakozás a varázslóban is véges.
 */
inline constexpr DWORD kSetupTimeoutMs = 15 * 60 * 1000;

struct Hooks {
    std::function<void(Step)> step;                    // a felület ebből ír szakaszt és naplót
    std::function<void(uint64_t, uint64_t)> progress;  // letöltött / összes bájt
    const std::atomic<bool>* cancel = nullptr;
    DWORD setupTimeoutMs = kSetupTimeoutMs;            // soha nem végtelen
    bool reinstall = false;                            // bejegyzett, de hangeszköz nélküli kábelnél is fusson-e a telepítő
    DWORD detectWaitMs = 10000;                        // a futás után legfeljebb ennyit várunk, hogy a kábel megjelenjen
};

struct Result {
    Outcome outcome = Outcome::NotRequested;
    DWORD exitCode = 0;                          // a gyártó telepítőjének kilépési kódja (ha volt)
    fetch::Error detail = fetch::Error::None;    // melyik ellenőrzés vagy lépés bukott (szöveghez, naplóhoz, teszthez)
};

/** A zip megszerzése a megadott helyre, zárolva. Élesben letöltés (downloadPackage); a teszt helyi fájlt ad. */
using Obtain = std::function<fetch::Error(const std::wstring& dest, fetch::LockedFile& out)>;

/** Az előkészített csomag: amíg él, a zip és a telepítő zárolva van; a megszűnésekor a munkamappa törlődik. */
struct Prepared {
    fetch::WorkDir work;        // előbb jön létre, utoljára szűnik meg
    std::wstring dir;           // a kicsomagolt csomag mappája
    std::wstring childTemp;     // az elindított programok ideiglenes mappája (TEMP/TMP); nélküle a telepítő nem indul
    fetch::LockedFile zip;
    fetch::LockedFile setup;
};

/**
 * Megszerzés, ellenőrzés, kicsomagolás és a telepítő zárolása a megadott mappában. A zip rögzített méretét és
 * kivonatát itt mindig újra ellenőrizzük, bárhonnan is jött. Outcome::Ready: a p.setup indítható.
 */
inline Outcome prepareIn(const Package& pkg, const std::wstring& workDir, Prepared& p, const Obtain& obtain, const Hooks& hooks,
                         fetch::Error* detail = nullptr) {
    auto fail = [&](Outcome o, fetch::Error e) {
        p.setup.close();
        p.zip.close();
        if (detail) *detail = e;
        return o;
    };
    if (hooks.step) hooks.step(Step::Download);
    const std::wstring zipPath = workDir + L"\\csomag.zip";
    fetch::Error e = obtain ? obtain(zipPath, p.zip) : fetch::Error::Download;
    if (e != fetch::Error::None) {
        const bool wrongFile = e == fetch::Error::TooLarge || e == fetch::Error::Size || e == fetch::Error::Hash;
        return fail(wrongFile ? Outcome::VerifyFailed : Outcome::DownloadFailed, e);
    }
    if (hooks.step) hooks.step(Step::Verify);
    e = fetch::checkPinned(p.zip, pkg.zip);
    if (e != fetch::Error::None) return fail(Outcome::VerifyFailed, e);

    p.dir = workDir + L"\\csomag";
    if (!CreateDirectoryW(p.dir.c_str(), nullptr)) return fail(Outcome::ExtractFailed, fetch::Error::WorkDir);
    e = extractZip(p.zip, p.dir, 120000, p.childTemp);
    if (e != fetch::Error::None) return fail(Outcome::ExtractFailed, e);
    if (!contentsMatch(p.dir, pkg.files, pkg.fileCount)) return fail(Outcome::VerifyFailed, fetch::Error::Size);

    if (!p.setup.open(p.dir + L"\\" + pkg.setupName)) return fail(Outcome::VerifyFailed, fetch::Error::Open);
    e = fetch::checkPinned(p.setup, pkg.setup);
    if (e != fetch::Error::None) return fail(Outcome::VerifyFailed, e);
    e = fetch::checkSignature(p.setup, std::vector<std::wstring>(pkg.signers, pkg.signers + pkg.signerCount));
    if (e != fetch::Error::None) return fail(Outcome::VerifyFailed, e);
    return Outcome::Ready;
}

/**
 * Ugyanez új, védett munkamappában (élesben mindig ez fut). Az elindított programok ideiglenes mappája is itt jön
 * létre, a védett mappán belül: a gyártó telepítője így nem a felhasználó bárki által írható TEMP mappájába dolgozik.
 */
inline Outcome prepare(const Package& pkg, Prepared& p, const Obtain& obtain, const Hooks& hooks, fetch::Error* detail = nullptr) {
    p.childTemp = p.work.create() ? p.work.makeTemp() : std::wstring();
    if (p.childTemp.empty()) {
        if (detail) *detail = fetch::Error::WorkDir;
        return Outcome::PrepareFailed;
    }
    return prepareIn(pkg, p.work.path(), p, obtain, hooks, detail);
}

/**
 * A gyártó telepítőjének indítása a zárolt, ellenőrzött fájlból; a munkakönyvtár a kicsomagolt csomag mappája.
 * Az eredmény itt csak a futásról szól (SetupOk: 0 kilépési kód). Hogy a kábel tényleg a gépen van-e, azt a hívó
 * az utána végzett felderítéssel dönti el (finalOutcome).
 */
inline Result runSetup(const Package& pkg, Prepared& p, const Hooks& hooks) {
    Result res;
    if (!p.setup.valid() || p.childTemp.empty() || hooks.setupTimeoutMs == INFINITE) {
        res.outcome = Outcome::SetupFailed;
        res.detail = fetch::Error::Launch;
        return res;
    }
    if (hooks.step) hooks.step(Step::Setup);
    DWORD code = 0;
    res.detail = fetch::runLocked(p.setup, pkg.installArgs, p.dir, hooks.setupTimeoutMs, &code, p.childTemp);
    if (res.detail == fetch::Error::Timeout) {
        res.outcome = Outcome::TimedOut;
    } else if (res.detail != fetch::Error::None) {
        res.outcome = Outcome::SetupFailed;   // nem indult el, vagy a kilépési kódja nem olvasható ki
    } else {
        res.exitCode = code;
        res.outcome = code == 0 ? Outcome::SetupOk : Outcome::SetupFailed;
    }
    return res;
}

/**
 * A végeredmény a futásból ÉS az előtte–utána végzett felderítésből. „Telepítve” csak akkor, ha a kábel a futás
 * után megtalálható:
 *  - 0 kilépési kód, a kábel megvan: Installed; nincs meg: NotDetected (hiba);
 *  - hibakód, időtúllépés vagy kiolvashatatlan kód: ha a kábel a futás előtt nem volt a gépen, utána viszont megvan,
 *    InstalledUnclean (a kábel ott van, a hibát mellé írjuk); különben marad a hiba. Ha már előtte is be volt
 *    jegyezve, a „megvan” semmit nem bizonyít a mostani futásról, ezért ott a hiba hiba marad.
 */
inline Outcome finalOutcome(Outcome ran, Presence before, Presence after) {
    if (ran == Outcome::SetupOk) return after != Presence::Absent ? Outcome::Installed : Outcome::NotDetected;
    if ((ran == Outcome::SetupFailed || ran == Outcome::TimedOut) && before == Presence::Absent && after != Presence::Absent)
        return Outcome::InstalledUnclean;
    return ran;
}

/** A felderítés ismétlése, amíg a kábel meg nem jelenik, legfeljebb a megadott ideig (a telepítő kilépése után). */
inline Presence waitForPresence(const std::function<Presence()>& detect, DWORD maxWaitMs, DWORD stepMs = 500) {
    Presence p = detect();
    for (DWORD waited = 0; p == Presence::Absent && waited < maxWaitMs; waited += stepMs) {
        Sleep(stepMs);
        p = detect();
    }
    return p;
}

/** A csomag letöltése a gyártó címéről (https, rögzített méret és SHA-256). */
inline Obtain downloadPackage(const Package& pkg, const Hooks& hooks) {
    return [&pkg, &hooks](const std::wstring& dest, fetch::LockedFile& out) {
        return fetch::fetchPinned(pkg.url, dest, pkg.zip, out, hooks.progress, hooks.cancel);
    };
}

/**
 * A teljes lépés: felismerés, letöltés, ellenőrzés, a gyártó telepítőjének futtatása, takarítás.
 * A hívó dönti el, hogy a felhasználó kérte-e; ez a függvény kérés nélkül soha nem hívható.
 */
inline Result install(const Package& pkg, const Hooks& hooks) {
    Result res;
    if (isArm64Windows()) {
        res.outcome = Outcome::Unsupported;
        return res;
    }
    const Presence before = cablePresence();
    if (before == Presence::Working) {
        res.outcome = Outcome::AlreadyInstalled;
        return res;
    }
    if (before == Presence::NoDevice && !hooks.reinstall) {
        // Valószínűleg csak az újraindítás hiányzik: kérés nélkül nem telepítjük rá még egyszer
        res.outcome = Outcome::NoDevice;
        return res;
    }
    Prepared p;
    res.outcome = prepare(pkg, p, downloadPackage(pkg, hooks), hooks, &res.detail);
    if (res.outcome != Outcome::Ready) return res;
    res = runSetup(pkg, p, hooks);
    // Sikeres futás után adunk időt, hogy a bejegyzés megjelenjen; hiba után egyetlen felderítés elég
    const Presence after = res.outcome == Outcome::SetupOk ? waitForPresence(cablePresence, hooks.detectWaitMs) : cablePresence();
    res.outcome = finalOutcome(res.outcome, before, after);
    return res;
    // a `p` megszűnése itt lezárja a zárakat, és törli a munkamappát a letöltött fájlokkal együtt
}

} // namespace aether_setup::cable
