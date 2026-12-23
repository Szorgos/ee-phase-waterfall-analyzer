/**
 * @file test_cable_setup.cpp
 * @brief A VB-CABLE felajánlott telepítésének tesztje (windows/installer/cable_ops.hpp).
 *
 * A valódi kódot hívja: parancssor (ki kéri a kábelt), felismerés (a kábel saját kulcsa és eszközneve), kicsomagolás
 * a Windows tar.exe-jével, a tartalom összevetése a rögzített listával, a telepítő rögzített kivonata, aláírása és
 * aláírója, indítás a zárolt fájlból. A gyártó csomagját nem tölti le és nem indítja el: a próbákhoz itt készül egy
 * hamis csomag (benne egy aláírt rendszerfájl másolata „telepítőként”, amelyet a teszt soha nem futtat), az indítást
 * pedig a teszt saját másolata játssza el. A gépre semmit nem telepít; minden próbafájl a %TEMP% saját mappájában van.
 *
 * Környezeti változók (nem kötelezők):
 *   AQ_EXPECT_CABLE=0|1     a gép valódi állapotának ellenőrzése: van-e VB-CABLE (enélkül csak kiírja)
 *   AQ_CABLE_REAL_ZIP=<zip> a gyártó már letöltött csomagjának teljes ellenőrzése a rögzített értékekkel
 *                           (kicsomagol, ellenőriz, zárol; a telepítőt NEM indítja el)
 *
 * Gyerekfolyamat-mód: --child-exit N, --child-sleep (lásd test_verified_fetch.cpp).
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include "../windows/installer/cable_ops.hpp"
#include "../windows/installer/default_devices.hpp"
#include "../windows/installer/wizard_layout.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace aether_setup;
using cable::Outcome;

static int g_fail = 0, g_ok = 0, g_skip = 0;
#define CHECK(cond, ...)                                   \
    do {                                                   \
        if (cond) { ++g_ok; std::printf("  [OK]   "); }    \
        else { ++g_fail; std::printf("  [HIBA] "); }       \
        std::printf(__VA_ARGS__);                          \
        std::printf("\n");                                 \
    } while (0)

static std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

static const char* outcomeName(Outcome o) {
    switch (o) {
        case Outcome::NotRequested: return "NotRequested";
        case Outcome::Unsupported: return "Unsupported";
        case Outcome::AlreadyInstalled: return "AlreadyInstalled";
        case Outcome::NoDevice: return "NoDevice";
        case Outcome::Ready: return "Ready";
        case Outcome::SetupOk: return "SetupOk";
        case Outcome::Installed: return "Installed";
        case Outcome::InstalledUnclean: return "InstalledUnclean";
        case Outcome::NotDetected: return "NotDetected";
        case Outcome::PrepareFailed: return "PrepareFailed";
        case Outcome::DownloadFailed: return "DownloadFailed";
        case Outcome::VerifyFailed: return "VerifyFailed";
        case Outcome::ExtractFailed: return "ExtractFailed";
        case Outcome::SetupFailed: return "SetupFailed";
        case Outcome::TimedOut: return "TimedOut";
    }
    return "?";
}

static bool writeFile(const std::wstring& p, const void* data, size_t n) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    const bool ok = n == 0 || (WriteFile(f, data, static_cast<DWORD>(n), &w, nullptr) && w == n);
    CloseHandle(f);
    return ok;
}

static bool readFile(const std::wstring& p, std::vector<char>& out) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    GetFileSizeEx(f, &sz);
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD r = 0;
    const bool ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &r, nullptr) && r == out.size());
    CloseHandle(f);
    return ok;
}

static bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static bool isElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION el{};
    DWORD n = 0;
    const bool ok = GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &n) && el.TokenIsElevated;
    CloseHandle(tok);
    return ok;
}

static std::wstring selfPath() {
    wchar_t buf[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return buf;
}

static std::wstring systemTar() {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    return std::wstring(sys) + L"\\tar.exe";
}

static fetch::Pin pinOf(const std::wstring& path, std::string& keep) {
    fetch::LockedFile f;
    f.open(path);
    keep = f.sha256();
    return fetch::Pin{ f.size(), keep.c_str() };
}

/** Beágyazott aláírású rendszerfájl keresése (legfeljebb 16 MB); a teszt csak másolja és ellenőrzi, nem futtatja. */
static std::wstring findSignedFixture() {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    wchar_t pf[MAX_PATH] = {};
    GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
    auto trusted = [](const std::wstring& p) {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
        if (a.nFileSizeHigh != 0 || a.nFileSizeLow > 16u * 1024 * 1024 || a.nFileSizeLow < 4096) return false;
        fetch::LockedFile f;
        return f.open(p) && fetch::readSignature(f).trusted;
    };
    const std::wstring known[] = {
        std::wstring(sys) + L"\\MpSigStub.exe",
        std::wstring(pf) + L"\\Windows Defender\\MpCmdRun.exe",
        std::wstring(pf) + L"\\Windows Defender\\MsMpEng.exe",
        std::wstring(sys) + L"\\xgamehelper.exe",
    };
    for (const auto& p : known)
        if (trusted(p)) return p;
    for (const std::wstring& pat : { std::wstring(sys) + L"\\*.exe", std::wstring(pf) + L"\\Windows Defender\\*.exe",
                                     std::wstring(pf) + L"\\Windows Defender\\*.dll", std::wstring(sys) + L"\\*.dll" }) {
        const std::wstring dir = pat.substr(0, pat.find_last_of(L'\\'));
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        std::wstring found;
        do {
            const std::wstring p = dir + L"\\" + fd.cFileName;
            if (trusted(p)) { found = p; break; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (!found.empty()) return found;
    }
    return {};
}

/** Zip készítése a Windows tar.exe-jével a megadott mappa megnevezett elemeiből. */
static bool makeZip(const std::wstring& zip, const std::wstring& srcDir, const std::wstring& items) {
    DeleteFileW(zip.c_str());
    DWORD code = 1;
    const fetch::Error e = fetch::runProcess(systemTar(), L"-a -cf \"" + zip + L"\" -C \"" + srcDir + L"\" " + items, srcDir, 60000, &code, true);
    return e == fetch::Error::None && code == 0 && exists(zip);
}

/** A próbacsomag leírása; a mutatók a tagokban tartott adatra mutatnak. */
struct FakePackage {
    std::vector<cable::PackageFile> files;
    std::vector<const wchar_t*> signers;
    std::string zipHash, setupHash;
    cable::Package pkg{};
};

static cable::Obtain copyFrom(const std::wstring& src) {
    return [src](const std::wstring& dest, fetch::LockedFile& out) {
        if (!CopyFileW(src.c_str(), dest.c_str(), FALSE)) return fetch::Error::Download;
        SetFileAttributesW(dest.c_str(), FILE_ATTRIBUTE_NORMAL);
        return out.open(dest) ? fetch::Error::None : fetch::Error::Open;
    };
}

static int g_workSeq = 0;
static std::wstring g_tmp;

/** Egy előkészítés friss próbamappában; visszaadja az eredményt, a `p`-t a hívó tartja életben. */
static Outcome prep(const cable::Package& pkg, const cable::Obtain& obtain, cable::Prepared& p, fetch::Error* detail = nullptr,
                    std::wstring* workOut = nullptr) {
    const std::wstring work = g_tmp + L"\\munka-" + std::to_wstring(++g_workSeq);
    CreateDirectoryW(work.c_str(), nullptr);
    if (workOut) *workOut = work;
    return cable::prepareIn(pkg, work, p, obtain, cable::Hooks{}, detail);
}

static int childMain(int argc, wchar_t** argv) {
    const std::wstring mode = argv[1];
    if (mode == L"--child-exit" && argc >= 3) return _wtoi(argv[2]);
    if (mode == L"--child-temp-is" && argc >= 3) {
        // 0, ha a TEMP és a TMP is pontosan a megadott mappa; különben 7
        wchar_t t1[MAX_PATH * 2] = {}, t2[MAX_PATH * 2] = {};
        GetEnvironmentVariableW(L"TEMP", t1, MAX_PATH * 2);
        GetEnvironmentVariableW(L"TMP", t2, MAX_PATH * 2);
        return _wcsicmp(t1, argv[2]) == 0 && _wcsicmp(t2, argv[2]) == 0 ? 0 : 7;
    }
    if (mode == L"--child-sleep") {
        Sleep(30000);
        return 0;
    }
    return 99;
}

int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2 && std::wstring(argv[1]).rfind(L"--child-", 0) == 0) return childMain(argc, argv);

    SetConsoleOutputCP(CP_UTF8);
    std::printf("========================================================\n");
    std::printf(" Aqulify – telepítő: a VB-CABLE felajánlott telepítése teszt\n");
    std::printf("========================================================\n");
    const bool elevated = isElevated();
    std::printf("Futás: %s\n", elevated ? "rendszergazdai (emelt) jogon" : "emelt jog nélkül");
    {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        g_tmp = std::wstring(tmp) + L"aq-test-kabel-" + std::to_wstring(GetCurrentProcessId());
        fetch::removeTree(g_tmp);
        CreateDirectoryW(g_tmp.c_str(), nullptr);
    }

    // ---------------------------------------------------------------- 1. ki kéri a kábelt
    std::printf("\n[1] Parancssor: a kábelt csak a kifejezett kapcsoló kéri\n");
    const wchar_t* exe = L"\"C:\\Users\\x\\Downloads\\Aqulify-Setup.exe\"";
    auto req = [&](const wchar_t* rest) { return cable::cableRequested(std::wstring(exe) + rest); };
    CHECK(!req(L""), "kapcsoló nélkül (varázsló): nem kér kábelt");
    CHECK(!req(L" /S"), "/S: nem kér kábelt");
    CHECK(!req(L" /S /launch"), "/S /launch (a frissítő hívása): nem kér kábelt");
    CHECK(!req(L" /S /NOAPO"), "/S /NOAPO: nem kér kábelt");
    CHECK(!req(L" /S /DOWNLOADAPO"), "/S /DOWNLOADAPO: nem kér kábelt");
    CHECK(!req(L" /S /LAUNCH /NOAPO /D=C:\\Program Files\\Aqulify"), "/S /LAUNCH /NOAPO /D=...: nem kér kábelt");
    CHECK(req(L" /S /DOWNLOADCABLE"), "/S /DOWNLOADCABLE: kéri");
    CHECK(req(L" /s /DownloadCable /D=C:\\Aqulify"), "kis- és nagybetűvel, /D= előtt: kéri");
    CHECK(req(L" /DOWNLOADCABLE /S"), "a kapcsolók sorrendje nem számít: kéri");
    CHECK(req(L" /S\t/DOWNLOADCABLE\t/NOAPO"), "tabulátorral elválasztva: kéri");
    CHECK(!req(L" /S /DOWNLOADCABLEX"), "hosszabb szó (/DOWNLOADCABLEX): nem kéri");
    CHECK(!req(L" /S X/DOWNLOADCABLE"), "szó belsejében: nem kéri");
    CHECK(!req(L" /S /D=C:\\x /DOWNLOADCABLE"), "a /D= után álló szöveg útvonal, nem kapcsoló: nem kéri");
    CHECK(!req(L" /S /D=C:/letoltes/downloadcable"), "útvonal része (/D=C:/letoltes/downloadcable): nem kéri");
    CHECK(!cable::cableRequested(L"\"C:\\a /downloadcable b\\Aqulify-Setup.exe\" /S"), "a program útvonalában szereplő szöveg: nem kéri");
    CHECK(!cable::cableRequested(L"C:\\a\\/downloadcable\\Aqulify-Setup.exe /S"), "idézőjel nélküli programnév része: nem kéri");
    CHECK(!cable::hasExactSwitch(std::wstring(exe) + L" /S", L""), "üres kapcsolónév soha nem egyezik");

    // ---------------------------------------------------------------- 2. a rögzített csomag adatai
    std::printf("\n[2] A rögzített csomag (VBCABLE_Driver_Pack46) adatainak összhangja\n");
    {
        const cable::Package& k = cable::kVbCablePack46;
        CHECK(fetch::isHttpsUrl(k.url), "a cím https");
        CHECK(std::wstring(k.url) == L"https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip", "a cím a gyártó állandó, verziózott címe");
        CHECK(fetch::isHexDigest(k.zip.sha256) && k.zip.size == 1324680, "a zip rögzített kivonata szabályos, mérete 1 324 680 bájt");
        CHECK(fetch::isHexDigest(k.setup.sha256), "a telepítő rögzített kivonata szabályos");
        CHECK(k.fileCount == 31, "a fájllista 31 elemű (%zu)", k.fileCount);
        bool unique = true, flat = true, setupListed = false;
        uint64_t total = 0;
        for (size_t i = 0; i < k.fileCount; ++i) {
            const std::wstring n = k.files[i].name;
            total += k.files[i].size;
            if (n.find_first_of(L"\\/:") != std::wstring::npos || n == L"." || n == L".." || n.empty()) flat = false;
            for (size_t j = 0; j < i; ++j)
                if (_wcsicmp(k.files[j].name, k.files[i].name) == 0) unique = false;
            if (n == k.setupName && k.files[i].size == k.setup.size) setupListed = true;
        }
        CHECK(unique, "a listában nincs ismétlődő név");
        CHECK(flat, "a listában nincs útvonal (minden fájl a csomag gyökerében van)");
        CHECK(setupListed, "a telepítő szerepel a listán, a rögzített méretével");
        CHECK(total > k.zip.size, "a kicsomagolt fájlok együtt nagyobbak a zipnél (%llu bájt)", static_cast<unsigned long long>(total));
        CHECK(k.signerCount == 1 && std::wstring(k.signers[0]) == L"BUREL VINCENT Entrepreneur individuel", "egyetlen elfogadott aláíró: a gyártó");
        CHECK(std::wstring(k.installArgs) == L"-h -i -H", "a telepítési kapcsolók a gyártótól kapottak (-h -i -H)");
        CHECK(std::wstring(cable::kVbCableDonationLine) == L"VB-CABLE is a donationware, all participations are welcome.",
              "a gyártó által kért mondat szó szerinti");
    }

    {
        CHECK(std::wstring(cable::kVbCableUrl) == L"https://www.vb-cable.com" &&
                  std::wstring(cable::kVbCableUrl) == std::wstring(L"https://") + cable::kVbCablePage,
              "a megnyitott cím rögzített, és ugyanaz, mint ami az oldalon olvasható");
        const cable::PageText t = cable::splitPageText(L"Első.\n\nMásodik.\n\nA gyártó (www.vb-cable.com) oldala.");
        CHECK(t.plain == L"Első.\n\nMásodik." && t.linked == L"A gyártó (<a>www.vb-cable.com</a>) oldala.",
              "az oldal szövege: csak az utolsó bekezdésben a cím lesz kattintható");
        const cable::PageText one = cable::splitPageText(L"Lásd: www.vb-cable.com");
        CHECK(one.plain.empty() && one.linked == L"Lásd: <a>www.vb-cable.com</a>", "egyetlen bekezdés: az egész a hivatkozásos rész");
        const cable::PageText none = cable::splitPageText(L"Nincs benne cím.");
        CHECK(none.plain == L"Nincs benne cím." && none.linked.empty(), "cím nélküli szöveg: változatlan, hivatkozás nélkül");
    }

    // ---------------------------------------------------------------- 3. felismerés
    std::printf("\n[3] Felismerés: csak a VB-CABLE számít, a gyártó más eszközei nem\n");
    CHECK(cable::isVbCableName(L"VB-Audio Virtual Cable"), "„VB-Audio Virtual Cable”: a kábel");
    CHECK(cable::isVbCableName(L"vb-audio virtual cable"), "kis- és nagybetű nem számít");
    CHECK(!cable::isVbCableName(L"VB-Audio Voicemeeter VAIO"), "„VB-Audio Voicemeeter VAIO”: nem a kábel");
    CHECK(!cable::isVbCableName(L"VB-Audio Hi-Fi Cable"), "„VB-Audio Hi-Fi Cable”: nem ez a csomag");
    CHECK(!cable::isVbCableName(L"VB-Audio Virtual Cable A"), "hosszabb név: nem egyezik");
    CHECK(!cable::isVbCableName(L""), "üres név: nem egyezik");
    {
        const std::wstring root = L"Software\\AqulifyTeszt-" + std::to_wstring(GetCurrentProcessId());
        const std::wstring uninst = root + L"\\Uninstall", render = root + L"\\Render";
        auto mk = [](const std::wstring& key) {
            HKEY k = nullptr;
            RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr);
            return k;
        };
        auto endpointAt = [&](const std::wstring& base, const wchar_t* id, DWORD state, const wchar_t* driverName) {
            HKEY dev = mk(base + L"\\" + id);
            RegSetValueExW(dev, L"DeviceState", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&state), sizeof(state));
            RegCloseKey(dev);
            HKEY props = mk(base + L"\\" + id + L"\\Properties");
            RegSetValueExW(props, cable::kEndpointInterfaceName, 0, REG_SZ, reinterpret_cast<const BYTE*>(driverName),
                           static_cast<DWORD>((wcslen(driverName) + 1) * sizeof(wchar_t)));
            RegCloseKey(props);
        };
        auto endpoint = [&](const wchar_t* id, DWORD state, const wchar_t* driverName) { endpointAt(render, id, state, driverName); };
        RegCloseKey(mk(uninst));
        RegCloseKey(mk(render));
        CHECK(!cable::uninstallKeyPresent(HKEY_CURRENT_USER, uninst.c_str(), 0), "üres eltávolító-lista: nincs kábel");
        RegCloseKey(mk(uninst + L"\\VB:Voicemeeter {17359A74-1236-5467}"));
        CHECK(!cable::uninstallKeyPresent(HKEY_CURRENT_USER, uninst.c_str(), 0), "a gyártó másik termékének kulcsa: nincs kábel");
        RegCloseKey(mk(uninst + L"\\" + cable::kVbCableUninstallName));
        CHECK(cable::uninstallKeyPresent(HKEY_CURRENT_USER, uninst.c_str(), 0), "a kábel saját eltávolító-kulcsa: van kábel");
        CHECK(!cable::uninstallKeyPresent(HKEY_CURRENT_USER, (root + L"\\NincsIlyen").c_str(), 0), "hiányzó lista: nincs kábel");

        CHECK(!cable::cableEndpointPresent(HKEY_CURRENT_USER, render.c_str(), 0), "végpont nélkül: nincs kábel");
        endpoint(L"{00000000-0000-0000-0000-000000000001}", 1, L"VB-Audio Voicemeeter VAIO");
        endpoint(L"{00000000-0000-0000-0000-000000000002}", 1, L"Realtek(R) Audio");
        CHECK(!cable::cableEndpointPresent(HKEY_CURRENT_USER, render.c_str(), 0), "más virtuális és valódi eszközök mellett: nincs kábel");
        endpoint(L"{00000000-0000-0000-0000-000000000003}", 4, L"VB-Audio Virtual Cable");
        CHECK(!cable::cableEndpointPresent(HKEY_CURRENT_USER, render.c_str(), 0), "eltávolított kábel maradványa (nincs jelen): nincs kábel");
        endpoint(L"{00000000-0000-0000-0000-000000000004}", 0x10000001, L"VB-Audio Virtual Cable");
        CHECK(cable::cableEndpointPresent(HKEY_CURRENT_USER, render.c_str(), 0), "működő kábelvégpont: van kábel");
        endpoint(L"{00000000-0000-0000-0000-000000000004}", 2, L"VB-Audio Virtual Cable");
        CHECK(cable::cableEndpointPresent(HKEY_CURRENT_USER, render.c_str(), 0), "letiltott kábelvégpont: a kábel telepítve van");
        CHECK(!cable::cableEndpointPresent(HKEY_CURRENT_USER, (root + L"\\NincsIlyen").c_str(), 0), "hiányzó végpontlista: nincs kábel");

        // Egy végpont a teljes azonosítója alapján (a hangeszközök visszaállításához, 7b.)
        auto info = [&](const wchar_t* id) { return defaultdev::endpointInfoIn(HKEY_CURRENT_USER, render.c_str(), id, 0); };
        endpoint(L"{00000000-0000-0000-0000-000000000004}", 1, L"VB-Audio Virtual Cable");
        const defaultdev::EndpointInfo cab = info(L"{0.0.0.00000000}.{00000000-0000-0000-0000-000000000004}");
        const defaultdev::EndpointInfo dac = info(L"{0.0.0.00000000}.{00000000-0000-0000-0000-000000000002}");
        const defaultdev::EndpointInfo gone = info(L"{0.0.0.00000000}.{00000000-0000-0000-0000-000000000003}");
        const defaultdev::EndpointInfo none = info(L"{0.0.0.00000000}.{00000000-0000-0000-0000-00000000000f}");
        CHECK(cab.cable && cab.active, "végpont azonosítóval: a kábel, használható");
        CHECK(!dac.cable && dac.active, "végpont azonosítóval: valódi eszköz, használható");
        CHECK(gone.cable && !gone.active, "végpont azonosítóval: eltávolított kábel, nem használható");
        CHECK(!none.cable && !none.active && !info(L"").active && !info(L"nem azonosító").active, "ismeretlen vagy hibás azonosító: semmi");

        // A kettő együtt: a bejegyzés hangeszköz nélkül NEM „nincs teendő”, hanem külön állapot
        using cable::Presence;
        const std::wstring u2 = root + L"\\U2", r2 = root + L"\\R2";
        auto presence = [&] { return cable::cablePresenceIn(HKEY_CURRENT_USER, u2.c_str(), r2.c_str()); };
        CHECK(presence() == Presence::Absent, "hiányzó listák: nincs kábel (Absent)");
        RegCloseKey(mk(u2));
        RegCloseKey(mk(r2));
        endpointAt(r2, L"{00000000-0000-0000-0000-000000000001}", 1, L"Realtek(R) Audio");
        CHECK(presence() == Presence::Absent, "se bejegyzés, se kábelvégpont: nincs kábel (Absent)");
        RegCloseKey(mk(u2 + L"\\" + cable::kVbCableUninstallName));
        CHECK(presence() == Presence::NoDevice, "csak az eltávolító-kulcs van meg: bejegyezve, hangeszköz nélkül (NoDevice)");
        endpointAt(r2, L"{00000000-0000-0000-0000-000000000002}", 4, L"VB-Audio Virtual Cable");
        CHECK(presence() == Presence::NoDevice, "kulcs + nem jelen lévő végpontmaradvány: továbbra is hangeszköz nélkül (NoDevice)");
        endpointAt(r2, L"{00000000-0000-0000-0000-000000000003}", 1, L"VB-Audio Virtual Cable");
        CHECK(presence() == Presence::Working, "kulcs + jelen lévő kábelvégpont: használható (Working)");
        RegDeleteTreeW(HKEY_CURRENT_USER, u2.c_str());
        CHECK(presence() == Presence::Working, "kábelvégpont eltávolító-kulcs nélkül is: használható (Working)");

        RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
        RegDeleteKeyW(HKEY_CURRENT_USER, root.c_str());
    }
    {
        const bool real = cable::vbCableInstalled();
        const cable::Presence rp = cable::cablePresence();
        CHECK(real == (rp != cable::Presence::Absent), "a kétféle felderítés (van-e nyoma / milyen állapotban) nem mond ellent egymásnak");
        std::printf("  [ADAT] ezen a gépen a VB-CABLE: %s; ARM64-es Windows: %s\n",
                    rp == cable::Presence::Working ? "telepítve, hangeszközzel"
                    : rp == cable::Presence::NoDevice ? "bejegyezve, hangeszköz nélkül" : "nincs telepítve",
                    cable::isArm64Windows() ? "igen" : "nem");
        wchar_t want[8] = {};
        if (GetEnvironmentVariableW(L"AQ_EXPECT_CABLE", want, 8) > 0) {
            CHECK(real == (want[0] == L'1'), "a gép valódi állapota a várt (AQ_EXPECT_CABLE=%ls)", want);
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] a gép valódi állapotának ellenőrzése: AQ_EXPECT_CABLE nincs megadva\n");
        }
    }

    // ---------------------------------------------------------------- 4. a mappa tartalma a rögzített lista
    std::printf("\n[4] A kicsomagolt mappa tartalma pontosan a rögzített lista\n");
    {
        const std::wstring d = g_tmp + L"\\tartalom";
        CreateDirectoryW(d.c_str(), nullptr);
        writeFile(d + L"\\a.txt", "12345", 5);
        writeFile(d + L"\\B.inf", "123", 3);
        const cable::PackageFile both[] = { { L"a.txt", 5 }, { L"B.inf", 3 } };
        CHECK(cable::contentsMatch(d, both, 2), "pontosan a várt két fájl: egyezik");
        const cable::PackageFile wrongSize[] = { { L"a.txt", 6 }, { L"B.inf", 3 } };
        CHECK(!cable::contentsMatch(d, wrongSize, 2), "eltérő méret: nem egyezik");
        const cable::PackageFile wrongCase[] = { { L"a.txt", 5 }, { L"b.inf", 3 } };
        CHECK(!cable::contentsMatch(d, wrongCase, 2), "kis- és nagybetűben eltérő név: nem egyezik");
        const cable::PackageFile three[] = { { L"a.txt", 5 }, { L"B.inf", 3 }, { L"c.sys", 1 } };
        CHECK(!cable::contentsMatch(d, three, 3), "hiányzó fájl: nem egyezik");
        CHECK(!cable::contentsMatch(d, both, 1), "idegen (a listán nem szereplő) fájl: nem egyezik");
        CHECK(!cable::contentsMatch(d, both, 0) && !cable::contentsMatch(d, nullptr, 2), "üres vagy hiányzó lista: nem egyezik");
        CreateDirectoryW((d + L"\\almappa").c_str(), nullptr);
        CHECK(!cable::contentsMatch(d, both, 2), "almappa: nem egyezik");
        RemoveDirectoryW((d + L"\\almappa").c_str());
        CHECK(cable::contentsMatch(d, both, 2), "az almappa nélkül újra egyezik");
        CHECK(!cable::contentsMatch(g_tmp + L"\\nincs-ilyen", both, 2), "hiányzó mappa: nem egyezik");
    }

    // ---------------------------------------------------------------- 5. előkészítés hamis csomaggal
    std::printf("\n[5] Előkészítés: megszerzés, kivonat, kicsomagolás, tartalom, a telepítő kivonata és aláírása\n");
    const std::wstring fixture = findSignedFixture();
    CHECK(!fixture.empty(), "beágyazott aláírású rendszerfájl a próbához: %s", fixture.empty() ? "NEM TALÁLHATÓ" : narrow(fixture).c_str());
    CHECK(exists(systemTar()), "a Windows saját tar.exe-je megvan");
    const std::wstring src = g_tmp + L"\\forras";
    CreateDirectoryW(src.c_str(), nullptr);
    const std::wstring child = g_tmp + L"\\gyerek.exe";
    CopyFileW(selfPath().c_str(), child.c_str(), FALSE);
    if (!fixture.empty()) {
        CopyFileW(fixture.c_str(), (src + L"\\Telepito.exe").c_str(), FALSE);
        SetFileAttributesW((src + L"\\Telepito.exe").c_str(), FILE_ATTRIBUTE_NORMAL);
        writeFile(src + L"\\olvass.txt", "proba", 5);
        writeFile(src + L"\\eszkoz.inf", "[Version]\r\n", 11);
        CopyFileW(child.c_str(), (src + L"\\Alairatlan.exe").c_str(), FALSE);
        CreateDirectoryW((src + L"\\mappa").c_str(), nullptr);
        writeFile(src + L"\\mappa\\benne.txt", "x", 1);

        std::wstring signer;
        {
            fetch::LockedFile f;
            f.open(src + L"\\Telepito.exe");
            signer = fetch::readSignature(f).signer;
        }
        const std::wstring zip = g_tmp + L"\\jo.zip";
        CHECK(makeZip(zip, src, L"Telepito.exe olvass.txt eszkoz.inf"), "próbacsomag (3 fájl) elkészült a tar.exe-vel");

        auto build = [&](FakePackage& fp, const std::wstring& zipPath, const wchar_t* setupName) {
            fetch::LockedFile s;
            s.open(src + L"\\" + setupName);
            fp.files = { { setupName, s.size() }, { L"olvass.txt", 5 }, { L"eszkoz.inf", 11 } };
            fp.signers = { signer.c_str() };
            fp.pkg.url = L"https://example.invalid/proba.zip";
            fp.pkg.zip = pinOf(zipPath, fp.zipHash);
            fp.pkg.files = fp.files.data();
            fp.pkg.fileCount = fp.files.size();
            fp.pkg.setupName = setupName;
            fp.pkg.setup = pinOf(src + L"\\" + setupName, fp.setupHash);
            fp.pkg.signers = fp.signers.data();
            fp.pkg.signerCount = fp.signers.size();
            fp.pkg.installArgs = L"--child-exit 0";
        };
        FakePackage good;
        build(good, zip, L"Telepito.exe");

        {
            cable::Prepared p;
            fetch::Error detail = fetch::Error::None;
            std::wstring work;
            const Outcome o = prep(good.pkg, copyFrom(zip), p, &detail, &work);
            CHECK(o == Outcome::Ready, "a jó csomag előkészül (%s, %s)", outcomeName(o), fetch::errorName(detail));
            CHECK(p.setup.valid() && p.setup.path() == p.dir + L"\\Telepito.exe", "a telepítő zárolva, a kicsomagolt mappában");
            CHECK(!DeleteFileW(p.setup.path().c_str()) && exists(p.setup.path()), "a zárolt telepítő nem törölhető (nem cserélhető ki)");
            CHECK(!DeleteFileW(p.zip.path().c_str()), "a zip is zárolva marad");
            CHECK(cable::contentsMatch(p.dir, good.pkg.files, good.pkg.fileCount), "a kicsomagolt tartalom a lista szerinti");
        }
        auto rejects = [&](const char* what, const cable::Package& pkg, const cable::Obtain& obtain, Outcome want, bool mustNotExtract) {
            cable::Prepared p;
            fetch::Error detail = fetch::Error::None;
            std::wstring work;
            const Outcome o = prep(pkg, obtain, p, &detail, &work);
            CHECK(o == want && !p.setup.valid(), "%s: %s (%s), indítható telepítő nincs", what, outcomeName(o), fetch::errorName(detail));
            if (mustNotExtract) CHECK(!exists(work + L"\\csomag"), "   ...és a kicsomagolás el sem indult");
        };
        {   // egy bájtban elrontott zip (a mérete ugyanaz)
            std::vector<char> b;
            readFile(zip, b);
            b[b.size() / 2] = static_cast<char>(b[b.size() / 2] ^ 0x01);
            const std::wstring bad = g_tmp + L"\\elrontott.zip";
            writeFile(bad, b.data(), b.size());
            rejects("egy bájtban elrontott zip", good.pkg, copyFrom(bad), Outcome::VerifyFailed, true);
        }
        {   // más méretű fájl a zip helyén
            rejects("más méretű fájl a zip helyén", good.pkg, copyFrom(src + L"\\olvass.txt"), Outcome::VerifyFailed, true);
        }
        {   // a megszerzés hibázik
            rejects("sikertelen letöltés", good.pkg,
                    [](const std::wstring&, fetch::LockedFile&) { return fetch::Error::Download; }, Outcome::DownloadFailed, true);
            rejects("a letöltés szerint túl nagy válasz", good.pkg,
                    [](const std::wstring&, fetch::LockedFile&) { return fetch::Error::TooLarge; }, Outcome::VerifyFailed, true);
            rejects("a megszerzés sikert jelez, de nincs zárolt fájl", good.pkg,
                    [](const std::wstring&, fetch::LockedFile&) { return fetch::Error::None; }, Outcome::VerifyFailed, true);
            rejects("hiányzó megszerző", good.pkg, nullptr, Outcome::DownloadFailed, true);
        }
        {   // a zip jó, de több fájl van benne, mint a listán
            const std::wstring z = g_tmp + L"\\tobblet.zip";
            makeZip(z, src, L"Telepito.exe olvass.txt eszkoz.inf Alairatlan.exe");
            FakePackage fp;
            build(fp, z, L"Telepito.exe");
            rejects("idegen fájl a csomagban", fp.pkg, copyFrom(z), Outcome::VerifyFailed, false);
        }
        {   // a zipben almappa van
            const std::wstring z = g_tmp + L"\\almappas.zip";
            makeZip(z, src, L"Telepito.exe olvass.txt eszkoz.inf mappa");
            FakePackage fp;
            build(fp, z, L"Telepito.exe");
            rejects("almappa a csomagban", fp.pkg, copyFrom(z), Outcome::VerifyFailed, false);
        }
        {   // hiányzó fájl: a lista többet vár, mint ami a zipben van
            FakePackage fp;
            build(fp, zip, L"Telepito.exe");
            fp.files.push_back({ L"hianyzik.sys", 10 });
            fp.pkg.files = fp.files.data();
            fp.pkg.fileCount = fp.files.size();
            rejects("hiányzó fájl a csomagból", fp.pkg, copyFrom(zip), Outcome::VerifyFailed, false);
        }
        {   // a telepítő rögzített kivonata más
            FakePackage fp;
            build(fp, zip, L"Telepito.exe");
            fp.setupHash[0] = fp.setupHash[0] == '0' ? '1' : '0';
            fp.pkg.setup.sha256 = fp.setupHash.c_str();
            rejects("a telepítő kivonata nem a rögzített", fp.pkg, copyFrom(zip), Outcome::VerifyFailed, false);
        }
        {   // érvényes aláírás, de nem az elfogadott aláíró
            FakePackage fp;
            build(fp, zip, L"Telepito.exe");
            fp.signers = { L"BUREL VINCENT Entrepreneur individuel" };
            fp.pkg.signers = fp.signers.data();
            rejects("más az aláíró, mint az elfogadott", fp.pkg, copyFrom(zip), Outcome::VerifyFailed, false);
        }
        {   // nincs elfogadott aláíró megadva
            FakePackage fp;
            build(fp, zip, L"Telepito.exe");
            fp.pkg.signerCount = 0;
            rejects("üres aláírólista", fp.pkg, copyFrom(zip), Outcome::VerifyFailed, false);
        }
        {   // aláíratlan „telepítő”, egyébként minden rögzített érték stimmel
            const std::wstring z = g_tmp + L"\\alairatlan.zip";
            makeZip(z, src, L"Alairatlan.exe olvass.txt eszkoz.inf");
            FakePackage fp;
            build(fp, z, L"Alairatlan.exe");
            rejects("aláíratlan telepítő (a kivonata stimmel)", fp.pkg, copyFrom(z), Outcome::VerifyFailed, false);
        }
        {   // aláírt, de utólag egy bájtban módosított „telepítő”: a rögzített kivonat a módosított fájlé, tehát
            // itt egyedül az aláírás ellenőrzése állíthatja meg
            std::vector<char> b;
            readFile(src + L"\\Telepito.exe", b);
            b[b.size() / 2] = static_cast<char>(b[b.size() / 2] ^ 0x01);
            writeFile(src + L"\\Modositott.exe", b.data(), b.size());
            const std::wstring z = g_tmp + L"\\modositott.zip";
            makeZip(z, src, L"Modositott.exe olvass.txt eszkoz.inf");
            FakePackage fp;
            build(fp, z, L"Modositott.exe");
            rejects("aláírt, de utólag módosított telepítő (a kivonata stimmel)", fp.pkg, copyFrom(z), Outcome::VerifyFailed, false);
        }
        {   // a telepítő neve nincs a csomagban
            FakePackage fp;
            build(fp, zip, L"Telepito.exe");
            fp.pkg.setupName = L"Nincs.exe";
            rejects("a telepítő hiányzik a csomagból", fp.pkg, copyFrom(zip), Outcome::VerifyFailed, false);
        }
        if (elevated) {
            cable::Prepared p;
            fetch::Error detail = fetch::Error::None;
            const Outcome o = cable::prepare(good.pkg, p, copyFrom(zip), cable::Hooks{}, &detail);
            CHECK(o == Outcome::Ready && fetch::isProtectedDir(p.work.path()), "védett munkamappában is előkészül (%s, %s)", outcomeName(o),
                  fetch::errorName(detail));
            CHECK(!p.childTemp.empty() && p.childTemp.rfind(p.work.path() + L"\\", 0) == 0 && fetch::isProtectedDir(p.childTemp),
                  "az elindított programok ideiglenes mappája a védett munkamappán belül van, és maga is védett");
            const std::wstring kept = p.work.path();
            p.setup.close();
            p.zip.close();
            p.work.remove();
            CHECK(!exists(kept), "a védett munkamappa a letöltött fájlokkal együtt törlődik");
        } else {
            cable::Prepared p;
            fetch::Error detail = fetch::Error::None;
            const Outcome o = cable::prepare(good.pkg, p, copyFrom(zip), cable::Hooks{}, &detail);
            CHECK(o == Outcome::PrepareFailed && detail == fetch::Error::WorkDir && !p.setup.valid(),
                  "emelt jog nélkül nincs védett mappa: az előkészítés megáll, semmi nem töltődik le (%s)", outcomeName(o));
            ++g_skip;
            std::printf("  [KIHAGYVA] előkészítés védett munkamappában: rendszergazdai jogot kér; itt nem futott\n");
        }
    }

    // ---------------------------------------------------------------- 6. a telepítő futtatása
    std::printf("\n[6] A telepítő futtatása a zárolt fájlból (a teszt saját másolata játssza a telepítőt)\n");
    {
        cable::Package pkg = cable::kVbCablePack46;
        cable::Hooks hooks;
        hooks.setupTimeoutMs = 20000;
        int steps = 0;
        hooks.step = [&](cable::Step s) { if (s == cable::Step::Setup) ++steps; };
        cable::Prepared p;
        p.dir = g_tmp;
        p.childTemp = g_tmp + L"\\gyerek-temp";
        CreateDirectoryW(p.childTemp.c_str(), nullptr);
        p.setup.open(child);
        pkg.installArgs = L"--child-exit 0";
        cable::Result r = cable::runSetup(pkg, p, hooks);
        CHECK(r.outcome == Outcome::SetupOk && r.exitCode == 0, "0 kilépési kód: a futás rendben, de ez még nem „telepítve” (%s)",
              outcomeName(r.outcome));
        const std::wstring tempArgs = L"--child-temp-is \"" + p.childTemp + L"\"";
        pkg.installArgs = tempArgs.c_str();
        r = cable::runSetup(pkg, p, hooks);
        CHECK(r.outcome == Outcome::SetupOk, "a telepítő TEMP és TMP mappája a megadott ideiglenes mappa (%s, kód: %lu)",
              outcomeName(r.outcome), r.exitCode);
        pkg.installArgs = L"--child-exit 5";
        r = cable::runSetup(pkg, p, hooks);
        CHECK(r.outcome == Outcome::SetupFailed && r.exitCode == 5 && r.detail == fetch::Error::None,
              "nem 0 kilépési kód: sikertelen, a kód megvan (%s, %lu)", outcomeName(r.outcome), r.exitCode);
        pkg.installArgs = L"--child-sleep";
        hooks.setupTimeoutMs = 700;
        r = cable::runSetup(pkg, p, hooks);
        CHECK(r.outcome == Outcome::TimedOut && r.detail == fetch::Error::Timeout, "beragadt telepítő: időkorlát, leállítva (%s)",
              outcomeName(r.outcome));
        CHECK(steps == 4, "a felület mind a négy indításról értesült");
        cable::Prepared none;
        r = cable::runSetup(pkg, none, hooks);
        CHECK(r.outcome == Outcome::SetupFailed && steps == 4, "zárolt telepítő nélkül semmi nem indul (%s)", outcomeName(r.outcome));
        {
            cable::Prepared noTemp;
            noTemp.dir = g_tmp;
            noTemp.setup.open(child);
            pkg.installArgs = L"--child-exit 0";
            hooks.setupTimeoutMs = 20000;
            r = cable::runSetup(pkg, noTemp, hooks);
            CHECK(r.outcome == Outcome::SetupFailed && steps == 4, "saját ideiglenes mappa nélkül semmi nem indul (%s)", outcomeName(r.outcome));
        }
        hooks.setupTimeoutMs = INFINITE;
        pkg.installArgs = L"--child-exit 0";
        r = cable::runSetup(pkg, p, hooks);
        CHECK(r.outcome == Outcome::SetupFailed && steps == 4, "végtelen várakozással semmi nem indul (%s)", outcomeName(r.outcome));
        CHECK(cable::Hooks{}.setupTimeoutMs == cable::kSetupTimeoutMs && cable::kSetupTimeoutMs == 15u * 60 * 1000,
              "az alapértelmezett várakozás véges: 15 perc");

        CHECK(cable::failed(Outcome::SetupFailed) && cable::failed(Outcome::VerifyFailed) && cable::failed(Outcome::TimedOut) &&
              cable::failed(Outcome::DownloadFailed) && cable::failed(Outcome::ExtractFailed) && cable::failed(Outcome::PrepareFailed) &&
              cable::failed(Outcome::NotDetected) && !cable::failed(Outcome::Installed) && !cable::failed(Outcome::InstalledUnclean) &&
              !cable::failed(Outcome::AlreadyInstalled) && !cable::failed(Outcome::NoDevice) && !cable::failed(Outcome::NotRequested) &&
              !cable::failed(Outcome::Unsupported) && !cable::failed(Outcome::SetupOk),
              "a hibás és a nem hibás kimenetek szétválasztása");
        CHECK(cable::installedNow(Outcome::Installed) && cable::installedNow(Outcome::InstalledUnclean) &&
              !cable::installedNow(Outcome::SetupOk) && !cable::installedNow(Outcome::AlreadyInstalled) &&
              !cable::installedNow(Outcome::NoDevice) && !cable::installedNow(Outcome::NotDetected) &&
              !cable::installedNow(Outcome::SetupFailed) && !cable::installedNow(Outcome::TimedOut),
              "„most telepítve” csak a felderítéssel igazolt két kimenet");
    }

    // ---------------------------------------------------------------- 7. „telepítve” csak felderítés után
    std::printf("\n[7] A végeredmény: „telepítve” csak akkor, ha a futás után a kábel megtalálható\n");
    {
        using cable::Presence;
        using cable::finalOutcome;
        CHECK(finalOutcome(Outcome::SetupOk, Presence::Absent, Presence::Working) == Outcome::Installed, "0 kód, utána hangeszközzel megvan: telepítve");
        CHECK(finalOutcome(Outcome::SetupOk, Presence::Absent, Presence::NoDevice) == Outcome::Installed,
              "0 kód, utána bejegyezve (a hangeszköz az újraindítás után jön): telepítve");
        CHECK(finalOutcome(Outcome::SetupOk, Presence::Absent, Presence::Absent) == Outcome::NotDetected, "0 kód, de utána nem található: hiba (NotDetected)");
        CHECK(finalOutcome(Outcome::SetupOk, Presence::NoDevice, Presence::NoDevice) == Outcome::Installed, "újratelepítés 0 kóddal, a bejegyzés megvan: telepítve");
        CHECK(finalOutcome(Outcome::SetupOk, Presence::NoDevice, Presence::Absent) == Outcome::NotDetected, "újratelepítés 0 kóddal, de utána eltűnt: hiba");
        CHECK(finalOutcome(Outcome::SetupFailed, Presence::Absent, Presence::Absent) == Outcome::SetupFailed, "hibakód, utána sincs: hiba marad");
        CHECK(finalOutcome(Outcome::SetupFailed, Presence::Absent, Presence::NoDevice) == Outcome::InstalledUnclean,
              "hibakód, de a kábel megjelent: a gépen van, a hiba kimondva (InstalledUnclean)");
        CHECK(finalOutcome(Outcome::SetupFailed, Presence::Absent, Presence::Working) == Outcome::InstalledUnclean, "hibakód, a hangeszköz megjelent: ugyanígy");
        CHECK(finalOutcome(Outcome::TimedOut, Presence::Absent, Presence::Absent) == Outcome::TimedOut, "időtúllépés, utána sincs: időtúllépés marad");
        CHECK(finalOutcome(Outcome::TimedOut, Presence::Absent, Presence::Working) == Outcome::InstalledUnclean, "időtúllépés, de a kábel megjelent: InstalledUnclean");
        CHECK(finalOutcome(Outcome::SetupFailed, Presence::NoDevice, Presence::NoDevice) == Outcome::SetupFailed,
              "újratelepítés hibakóddal: a régi bejegyzés semmit nem bizonyít, hiba marad");
        CHECK(finalOutcome(Outcome::TimedOut, Presence::NoDevice, Presence::NoDevice) == Outcome::TimedOut, "újratelepítés időtúllépéssel: időtúllépés marad");
        CHECK(finalOutcome(Outcome::VerifyFailed, Presence::Absent, Presence::Working) == Outcome::VerifyFailed &&
              finalOutcome(Outcome::PrepareFailed, Presence::Absent, Presence::Working) == Outcome::PrepareFailed,
              "ha a telepítő el sem indult, a kimenet nem változik");

        int calls = 0;
        Presence got = cable::waitForPresence([&] { ++calls; return Presence::NoDevice; }, 5000, 10);
        CHECK(got == Presence::NoDevice && calls == 1, "ha a kábel azonnal megvan, nincs várakozás (1 felderítés)");
        calls = 0;
        got = cable::waitForPresence([&] { return ++calls >= 3 ? Presence::Working : Presence::Absent; }, 5000, 10);
        CHECK(got == Presence::Working && calls == 3, "késve megjelenő kábelt a várakozás megtalálja (%d felderítés)", calls);
        calls = 0;
        got = cable::waitForPresence([&] { ++calls; return Presence::Absent; }, 50, 10);
        CHECK(got == Presence::Absent && calls == 6, "ha nem jelenik meg, a várakozás véges (%d felderítés)", calls);
        calls = 0;
        got = cable::waitForPresence([&] { ++calls; return Presence::Absent; }, 0, 10);
        CHECK(got == Presence::Absent && calls == 1, "0 várakozási idővel egyetlen felderítés");
    }

    // ---------------------------------------------------------------- 7b. a Windows hangeszközei a kábel után is a régiek
    std::printf("\n[7b] A Windows alapértelmezett hangeszközei (szimulált gépen; a valódi beállításhoz nem nyúl)\n");
    {
        using namespace defaultdev;
        const std::wstring spk = L"hangszoro", mic = L"mikrofon", tel = L"fejhallgato", cabOut = L"kabel-be", cabIn = L"kabel-ki";
        // A szimulált gép: a Windows a megadott lépésben (alvásnál) vált a kábelre
        struct Pc {
            Defaults now;
            bool spkActive = true;
            bool stuck = false;            // az átállítás „sikerül”, de nem marad meg
            std::vector<DWORD> switchAt;   // ennyi eltelt idő után vált (ismét) a kábelre
            DWORD t = 0;
            int sets = 0;
        };
        auto ops = [&](Pc& pc) {
            Ops o;
            o.read = [&pc] { return pc.now; };
            o.set = [&pc](size_t s, const std::wstring& id) {
                ++pc.sets;
                if (!pc.stuck) pc.now[s] = id;
                return true;
            };
            o.info = [&](EDataFlow, const std::wstring& id) {
                return EndpointInfo{ id == cabOut || id == cabIn, id != spk || pc.spkActive };
            };
            o.sleep = [&](DWORD ms) {
                pc.t += ms;
                for (const DWORD at : pc.switchAt)
                    if (pc.t - ms < at && at <= pc.t) pc.now = { cabOut, cabOut, pc.now[2], cabIn, cabIn, cabIn };
            };
            return o;
        };
        const Defaults before = { spk, spk, tel, mic, mic, tel };
        const Defaults measured = { cabOut, cabOut, tel, cabIn, cabIn, cabIn };   // ahogy a valódi gépen mértük
        CHECK(slot(eRender, eConsole) == 0 && slot(eCapture, eCommunications) == 5 && slotFlow(3) == eCapture && slotRole(4) == eMultimedia,
              "a hat érték sorrendje: lejátszó, majd felvevő, szerepenként");
        {
            Pc pc;
            pc.now = measured;
            CHECK(keepDefaults(before, ops(pc)) == KeepResult::Restored && pc.now == before && pc.sets == 5,
                  "már átváltott: szerepenként az eredeti áll vissza, a nem váltott szerephez nem nyúl (%d átállítás)", pc.sets);
            CHECK(pc.t >= kQuietMs, "a visszaállítás után még figyel (%lu ms)", pc.t);
        }
        {
            Pc pc;
            pc.now = before;
            pc.switchAt = { 2000, 6000 };
            CHECK(keepDefaults(before, ops(pc)) == KeepResult::Restored && pc.now == before && pc.sets == 10,
                  "késve, majd ismét vált: mindkétszer visszaáll");
        }
        {
            Pc pc;
            pc.now = before;
            CHECK(keepDefaults(before, ops(pc)) == KeepResult::Untouched && pc.sets == 0 && pc.t == kQuietMs, "nem váltott: semmit nem állít át");
        }
        {
            Pc pc;
            pc.now = measured;
            const Defaults own = { cabOut, cabOut, tel, cabIn, cabIn, cabIn };
            CHECK(keepDefaults(own, ops(pc)) == KeepResult::Untouched && pc.sets == 0, "előtte is a kábelt használta: úgy marad");
            const Defaults other = { L"regi-kabel", spk, tel, mic, mic, tel };
            Ops o = ops(pc);
            const Lookup base = o.info;
            o.info = [&base](EDataFlow f, const std::wstring& id) { return id == L"regi-kabel" ? EndpointInfo{ true, true } : base(f, id); };
            CHECK(keepDefaults(other, o) == KeepResult::Restored && pc.now[0] == cabOut && pc.now[1] == spk,
                  "a kábel korábbi végpontja volt az egyik szerepben: ahhoz nem nyúl, a többi visszaáll");
        }
        {
            Pc pc;
            pc.now = { tel, tel, tel, tel, tel, tel };
            CHECK(keepDefaults(before, ops(pc)) == KeepResult::Untouched && pc.sets == 0, "közben más, valódi eszközt választott: az marad");
        }
        {
            Pc pc;
            pc.now = measured;
            pc.spkActive = false;
            CHECK(keepDefaults(before, ops(pc)) == KeepResult::Restored && pc.now[0] == cabOut && pc.now[3] == mic,
                  "a korábbi hangszóró már nincs jelen: arra nem állít vissza, a felvevőt igen");
            Pc none;
            none.now = measured;
            CHECK(keepDefaults(Defaults{}, ops(none)) == KeepResult::Untouched && none.sets == 0, "előtte nem volt ismert eszköz: nem nyúl semmihez");
        }
        {
            Pc pc;
            pc.now = measured;
            pc.stuck = true;
            CHECK(keepDefaults(before, ops(pc)) == KeepResult::Failed && pc.t == kMaxMs,
                  "az átállítás nem marad meg: véges idő után hibát jelez, nem sikert");
        }
        CHECK(setupMayHaveRun(Outcome::Installed) && setupMayHaveRun(Outcome::InstalledUnclean) && setupMayHaveRun(Outcome::NotDetected) &&
                  setupMayHaveRun(Outcome::SetupFailed) && setupMayHaveRun(Outcome::TimedOut),
              "a gyártó telepítőjének elindulása után mindig ellenőriz, hiba után is");
        CHECK(!setupMayHaveRun(Outcome::NotRequested) && !setupMayHaveRun(Outcome::Unsupported) && !setupMayHaveRun(Outcome::AlreadyInstalled) &&
                  !setupMayHaveRun(Outcome::NoDevice) && !setupMayHaveRun(Outcome::DownloadFailed) && !setupMayHaveRun(Outcome::VerifyFailed),
              "ha a gyártó telepítője nem indult el, nem ellenőriz");

        // A valódi gép: csak olvasás
        const Defaults real = readDefaults();
        const Ops sys = systemOps();
        bool known = true;
        for (size_t s = 0; s < kSlots; ++s) known = known && (real[s].empty() || sys.info(slotFlow(s), real[s]).active);
        CHECK(known, "a gép valódi alapértelmezett eszközei a rendszerleíró adatbázisban is megvannak, és használhatók");
        CHECK(readDefaults() == real && planRestore(real, real, sys.info).empty(), "a kiolvasás ismételhető, és önmagához képest nincs teendő");
        std::printf("  [ADAT] ezen a gépen ismert alapértelmezett eszköz: %d a 6 szerepből\n",
                    static_cast<int>(kSlots - static_cast<size_t>(std::count(real.begin(), real.end(), std::wstring()))));
    }

    // ---------------------------------------------------------------- 8. az ablak elfér a munkaterületen
    std::printf("\n[8] A varázsló ablaka elfér a munkaterületen (a gombsor nem kerül a tálca alá)\n");
    {
        using layout::fitDpi;
        using layout::scaled;
        const int W = 620, H = 516, ncW = 16, ncH = 39;
        auto fits = [&](int d, int aw, int ah) { return scaled(W, d) + ncW <= aw && scaled(H, d) + ncH <= ah; };
        CHECK(scaled(480, 96) == 480 && scaled(480, 192) == 960 && scaled(13, 144) == MulDiv(13, 144, 96) && scaled(46, 120) == MulDiv(46, 120, 96),
              "a méretezés a rendszerével azonos kerekítésű");
        CHECK(fitDpi(96, W, H, ncW, ncH, 1920, 1032) == 96, "100%%, 1920×1080: változatlan");
        CHECK(fitDpi(192, W, H, ncW, ncH, 3840, 2064) == 192, "200%%, 3840×2160: változatlan");
        CHECK(fitDpi(144, W, H, ncW, ncH, 1920, 1008) == 144, "150%%, 1920×1080: változatlan");
        int d = fitDpi(192, W, H, ncW, ncH, 1920, 1000);
        CHECK(d >= 173 && d < 192 && fits(d, 1920, 1000) && !fits(d + 1, 1920, 1000), "200%%, 1920×1080: legalább 180%%-os marad, és elfér (%d)", d);
        d = fitDpi(192, W, H, ncW, ncH, 1366, 688);
        CHECK(d < 192 && fits(d, 1366, 688) && !fits(d + 1, 1366, 688), "200%%, 1366×768: kisebb, a legnagyobb, ami elfér (%d)", d);
        d = fitDpi(240, W, H, ncW, ncH, 1920, 1000);
        CHECK(d < 240 && fits(d, 1920, 1000) && !fits(d + 1, 1920, 1000), "250%%, 1920×1080: kisebb, a legnagyobb, ami elfér (%d)", d);
        d = fitDpi(144, W, H, ncW, ncH, 800, 2000);
        CHECK(d < 144 && fits(d, 800, 2000) && !fits(d + 1, 800, 2000), "keskeny munkaterület: a szélesség is korlátoz (%d)", d);
        CHECK(fitDpi(192, W, H, ncW, ncH, 300, 200) == layout::kMinDpi, "túl kicsi munkaterület: az alsó határnál megáll");
        CHECK(fitDpi(48, W, H, ncW, ncH, 300, 200) == 48, "a határnál kisebb nagyítást nem növel");
        CHECK(fitDpi(192, W, H, ncW, ncH, 0, 0) == 192 && fitDpi(0, W, H, ncW, ncH, 800, 600) == 0, "érvénytelen adatnál nem változtat");
        CHECK(layout::centered(0, 1920, 636) == 642 && layout::centered(100, 1000, 600) == 300, "középre igazítás a munkaterületen belül");
        CHECK(layout::centered(0, 500, 636) == 0 && layout::centered(40, 500, 636) == 40, "nagyobb ablak sem lóg ki fölül vagy balra");
        RECT work{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
            HDC dc = GetDC(nullptr);
            const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(nullptr, dc);
            RECT nc{ 0, 0, 0, 0 };
            AdjustWindowRect(&nc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
            const int f = fitDpi(dpi, W, H, nc.right - nc.left, nc.bottom - nc.top, work.right - work.left, work.bottom - work.top);
            std::printf("  [ADAT] ezen a gépen: munkaterület %ld×%ld, nagyítás %d, az ablak nagyítása %d\n", work.right - work.left,
                        work.bottom - work.top, dpi, f);
        }
    }

    // ---------------------------------------------------------------- 9. a gyártó valódi csomagja (ha kéznél van)
    std::printf("\n[9] A gyártó valódi csomagja a rögzített értékekkel (a telepítő nem indul el)\n");
    {
        wchar_t real[MAX_PATH * 2] = {};
        if (GetEnvironmentVariableW(L"AQ_CABLE_REAL_ZIP", real, MAX_PATH * 2) > 0) {
            cable::Prepared p;
            fetch::Error detail = fetch::Error::None;
            Outcome o;
            if (elevated) {
                o = cable::prepare(cable::kVbCablePack46, p, copyFrom(real), cable::Hooks{}, &detail);
                CHECK(o != Outcome::Ready || fetch::isProtectedDir(p.work.path()), "a munkamappa védett");
            } else {
                o = prep(cable::kVbCablePack46, copyFrom(real), p, &detail);
            }
            CHECK(o == Outcome::Ready, "a valódi csomag átmegy minden ellenőrzésen (%s, %s)", outcomeName(o), fetch::errorName(detail));
            if (o == Outcome::Ready) {
                const fetch::Signature s = fetch::readSignature(p.setup);
                std::printf("  [ADAT] a telepítő aláírója: %s\n", narrow(s.signer).c_str());
            }
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] AQ_CABLE_REAL_ZIP nincs megadva (a csomag nem kerül a tárolóba és a CI-be)\n");
        }
    }

    fetch::removeTree(g_tmp);
    std::printf("\n%s (%d hiba, %d rendben, %d kihagyva)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail, g_ok, g_skip);
    return g_fail ? 1 : 0;
}
