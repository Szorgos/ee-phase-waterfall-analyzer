/**
 * @file test_verified_fetch.cpp
 * @brief A telepítő védett letöltő–ellenőrző részének tesztje (windows/installer/verified_fetch.hpp).
 *
 * A valódi kódot hívja valódi fájlokon: zárolás, méret és SHA-256, beágyazott aláírás és aláírónév, indítás a zárolt
 * fájlból, védett munkamappa. Hálózatot nem használ, a gépre semmit nem telepít; minden próbafájl a %TEMP% egy saját
 * mappájában van, és a végén törlődik.
 *
 * A védett munkamappa pozitív ága rendszergazdai jogot kér (a tulajdonos a Rendszergazdák csoport): emelt jog nélkül
 * a teszt azt ellenőrzi, hogy a létrehozás hibával áll meg, és a kihagyott ágat a végén külön kiírja.
 *
 * Gyerekfolyamat-mód (a teszt saját magát indítja a zárolt másolatából):
 *   test_verified_fetch.exe --child-exit N        N kóddal kilép
 *   test_verified_fetch.exe --child-cwd <mappa>   0, ha a munkakönyvtár ez a mappa, különben 3
 *   test_verified_fetch.exe --child-sleep         30 másodpercet vár (az időkorlát próbájához)
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include "../windows/installer/verified_fetch.hpp"
#include "../windows/installer/eqapo_source.hpp"   // az Equalizer APO rögzített címei és kivonata (7. szakasz)

#include <shellapi.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace aether_setup::fetch;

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

static std::wstring makeTempDir() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring d = std::wstring(tmp) + L"aq-test-vf-" + std::to_wstring(GetCurrentProcessId());
    removeTree(d);
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

/** Beágyazott (nem katalógusos) aláírású rendszerfájl keresése a pozitív aláíráspróbához; legfeljebb 16 MB-os. */
static std::wstring findSignedFixture() {
    wchar_t sys[MAX_PATH], win[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    GetWindowsDirectoryW(win, MAX_PATH);
    wchar_t pf[MAX_PATH] = {};
    GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
    auto trusted = [](const std::wstring& p) {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
        if (a.nFileSizeHigh != 0 || a.nFileSizeLow > 16u * 1024 * 1024 || a.nFileSizeLow < 4096) return false;
        LockedFile f;
        return f.open(p) && readSignature(f).trusted;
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

static int childMain(int argc, wchar_t** argv) {
    const std::wstring mode = argv[1];
    if (mode == L"--child-exit" && argc >= 3) return _wtoi(argv[2]);
    if (mode == L"--child-cwd" && argc >= 3) {
        wchar_t cwd[MAX_PATH * 2];
        GetCurrentDirectoryW(MAX_PATH * 2, cwd);
        return _wcsicmp(cwd, argv[2]) == 0 ? 0 : 3;
    }
    if (mode == L"--child-sleep") {
        Sleep(30000);
        return 0;
    }
    if (mode == L"--child-temp" && argc >= 3) {
        // 0: a TEMP és a TMP is a megadott mappa, a GetTempPathW is ezt adja, és a többi környezeti változó megmaradt
        wchar_t v[MAX_PATH * 2] = {};
        if (GetEnvironmentVariableW(L"TEMP", v, MAX_PATH * 2) == 0 || _wcsicmp(v, argv[2]) != 0) return 3;
        if (GetEnvironmentVariableW(L"TMP", v, MAX_PATH * 2) == 0 || _wcsicmp(v, argv[2]) != 0) return 4;
        if (GetTempPathW(MAX_PATH * 2, v) == 0 || _wcsnicmp(v, argv[2], wcslen(argv[2])) != 0) return 5;
        if (GetEnvironmentVariableW(L"SystemRoot", v, MAX_PATH * 2) == 0) return 6;
        if (GetEnvironmentVariableW(L"AQ_TESZT_JELZO", v, MAX_PATH * 2) == 0 || wcscmp(v, L"megvan") != 0) return 7;
        return 0;
    }
    if (mode == L"--child-temp-inherited") {
        // Külön TEMP megadása nélkül a gyerek a szülő változóit örökli (ez az alapeset, a rendszer saját eszközeinél)
        wchar_t a[MAX_PATH * 2] = {}, b[MAX_PATH * 2] = {};
        GetEnvironmentVariableW(L"TEMP", a, MAX_PATH * 2);
        GetEnvironmentVariableW(L"AQ_TESZT_SZULO_TEMP", b, MAX_PATH * 2);
        return (a[0] && _wcsicmp(a, b) == 0) ? 0 : 3;
    }
    return 99;
}

int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2 && std::wstring(argv[1]).rfind(L"--child-", 0) == 0) return childMain(argc, argv);

    SetConsoleOutputCP(CP_UTF8);
    std::printf("========================================================\n");
    std::printf(" Aqulify – telepítő: védett letöltés és ellenőrzés teszt\n");
    std::printf("========================================================\n");
    const bool elevated = isElevated();
    std::printf("Futás: %s\n", elevated ? "rendszergazdai (emelt) jogon" : "emelt jog nélkül");
    const std::wstring tmp = makeTempDir();

    // ---------------------------------------------------------------- 1. cím és méretkorlát
    std::printf("\n[1] Cím és méretkorlát\n");
    CHECK(isHttpsUrl(L"https://download.vb-audio.com/x.zip"), "https cím elfogadva");
    CHECK(isHttpsUrl(L"HTTPS://Example.org/a"), "a séma kis- és nagybetűvel is elfogadva");
    CHECK(!isHttpsUrl(L"http://download.vb-audio.com/x.zip"), "http cím elutasítva");
    CHECK(!isHttpsUrl(L"ftp://example.org/x"), "ftp cím elutasítva");
    CHECK(!isHttpsUrl(L""), "üres cím elutasítva");
    CHECK(!isHttpsUrl(L"https://"), "gazdanév nélküli cím elutasítva");
    CHECK(!isHttpsUrl(L"https:///x"), "üres gazdanevű cím elutasítva");
    CHECK(!isHttpsUrl(L" https://example.org/x"), "szóközzel kezdődő cím elutasítva");
    CHECK(!isHttpsUrl(L"file:///C:/x.exe"), "file cím elutasítva");
    CHECK(!overCap(100, 100, 100), "a korláttal egyező méret belefér");
    CHECK(overCap(101, 0, 100), "a korlátnál több letöltött bájt: túl nagy");
    CHECK(overCap(1, 101, 100), "a korlátnál nagyobb jelzett méret: túl nagy (már az elején)");
    {
        const std::wstring dest = tmp + L"\\http-proba.bin";
        const Error e = fetchToFile(L"http://127.0.0.1:9/x", dest, 1024, nullptr, nullptr);
        CHECK(e == Error::BadUrl, "http címről a letöltés el sem indul (%s)", errorName(e));
        CHECK(!exists(dest), "http címnél nem jön létre fájl");
        LockedFile lf;
        const Pin pin{ 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" };
        const Error e2 = fetchPinned(L"http://127.0.0.1:9/x", dest, pin, lf, nullptr, nullptr);
        CHECK(e2 == Error::BadUrl && !lf.valid(), "fetchPinned http címmel: hiba, zárolt fájl nincs (%s)", errorName(e2));
    }
    // A teljes letöltési időkorlát és a megállási okok (hálózat nélkül, megadott idővel)
    CHECK(kFetchTimeoutMs >= 60 * 1000 && kFetchTimeoutMs <= 30 * 60 * 1000, "a letöltésnek van teljes időkorlátja (1 és 30 perc között)");
    CHECK(!pastDeadline(1000, 1000 + 600000, 600000), "pontosan a korlátnál még nem járt le");
    CHECK(pastDeadline(1000, 1000 + 600001, 600000), "a korlát után egy ezredmásodperccel lejárt");
    CHECK(!pastDeadline(1000, 999999999, 0), "0 korlát: nincs időkorlát");
    CHECK(!pastDeadline(5000, 4000, 100), "visszafelé lépő óránál nem jár le tévesen");
    {
        FetchGuard g{ 100, 1000, 5000 };
        CHECK(!g.mustStop(50, 100, 2000, false) && g.result(true) == Error::None, "korláton belül a letöltés folytatódik, a siker siker");
        CHECK(g.result(false) == Error::Download, "ok nélkül megszakadt letöltés: letöltési hiba");
        CHECK(g.mustStop(60, 100, 6001, false) && g.result(false) == Error::Timeout, "időkorlát után megáll, az eredmény időtúllépés (%s)",
              errorName(g.result(false)));
        CHECK(g.result(true) == Error::Timeout, "lejárt időkorlátnál akkor sincs siker, ha a letöltő épp végzett");
        FetchGuard big{ 100, 1000, 5000 };
        CHECK(big.mustStop(101, 0, 1500, false) && big.result(false) == Error::TooLarge, "méretkorlát fölött megáll: túl nagy");
        FetchGuard both{ 100, 1000, 5000 };
        both.mustStop(101, 0, 9000, false);
        CHECK(both.result(false) == Error::TooLarge, "ha a méret és az idő is túllépett, a méret az erősebb ok");
        FetchGuard cancelled{ 100, 1000, 5000 };
        CHECK(cancelled.mustStop(10, 100, 1500, true) && cancelled.result(false) == Error::Download, "megszakítás: megáll, letöltési hiba");
        FetchGuard noLimit{ 100, 1000, 0 };
        CHECK(!noLimit.mustStop(10, 100, UINT64_MAX, false), "0 időkorláttal az idő nem állítja meg");
    }

    // ---------------------------------------------------------------- 2. zárolt fájl
    std::printf("\n[2] Zárolt fájl\n");
    const std::wstring abc = tmp + L"\\abc.txt";
    writeFile(abc, "abc", 3);
    {
        LockedFile lf;
        CHECK(lf.open(abc), "közönséges fájl megnyílik zárolva");
        CHECK(lf.size() == 3, "méret: 3 bájt");
        CHECK(lf.sha256() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 („abc” ismert kivonata)");
        CHECK(lf.sha256() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "a kivonat másodszor is ugyanaz (a leíró visszaáll az elejére)");

        HANDLE w = CreateFileW(abc.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        const DWORD werr = GetLastError();
        CHECK(w == INVALID_HANDLE_VALUE && werr == ERROR_SHARING_VIOLATION, "zárolás alatt írásra nem nyitható meg (hiba: %lu)", werr);
        if (w != INVALID_HANDLE_VALUE) CloseHandle(w);
        CHECK(!DeleteFileW(abc.c_str()) && exists(abc), "zárolás alatt nem törölhető");
        const std::wstring moved = tmp + L"\\abc-athelyezve.txt";
        CHECK(!MoveFileExW(abc.c_str(), moved.c_str(), MOVEFILE_REPLACE_EXISTING) && exists(abc) && !exists(moved),
              "zárolás alatt nem nevezhető át");
        const std::wstring other = tmp + L"\\masik.txt";
        writeFile(other, "xyz", 3);
        CHECK(!MoveFileExW(other.c_str(), abc.c_str(), MOVEFILE_REPLACE_EXISTING), "zárolás alatt más fájl nem tehető a helyére");
        DeleteFileW(other.c_str());
        HANDLE r = CreateFileW(abc.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(r != INVALID_HANDLE_VALUE, "zárolás alatt olvasásra megnyitható (a futtatáshoz ez kell)");
        if (r != INVALID_HANDLE_VALUE) CloseHandle(r);
        lf.close();
        CHECK(!lf.valid() && lf.size() == UINT64_MAX && lf.sha256().empty(), "lezárás után érvénytelen: nincs méret, nincs kivonat");
        HANDLE w2 = CreateFileW(abc.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(w2 != INVALID_HANDLE_VALUE, "lezárás után újra írható (a zár tényleg a leíróhoz kötött)");
        if (w2 != INVALID_HANDLE_VALUE) CloseHandle(w2);
    }
    {
        LockedFile lf;
        CHECK(!lf.open(tmp), "mappa nem nyitható meg zárolt fájlként");
        CHECK(!lf.open(tmp + L"\\nincs-ilyen.bin"), "hiányzó fájl: hiba");
        CHECK(checkPinned(lf, Pin{ 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" }) == Error::Open,
              "érvénytelen zárral az ellenőrzés hibát ad");
    }

    // ---------------------------------------------------------------- 3. rögzített méret és SHA-256
    std::printf("\n[3] Rögzített méret és SHA-256\n");
    {
        LockedFile lf;
        lf.open(abc);
        const char* good = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        CHECK(checkPinned(lf, Pin{ 3, good }) == Error::None, "a helyes méret és kivonat elfogadva");
        CHECK(checkPinned(lf, Pin{ 3, "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD" }) == Error::None,
              "nagybetűs hexa kivonat is elfogadva");
        CHECK(checkPinned(lf, Pin{ 4, good }) == Error::Size, "eltérő méret: elutasítva");
        CHECK(checkPinned(lf, Pin{ 0, good }) == Error::Size, "nulla rögzített méret: elutasítva");
        CHECK(checkPinned(lf, Pin{ 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ae" }) == Error::Hash,
              "egy jegyben eltérő kivonat: elutasítva");
        CHECK(checkPinned(lf, Pin{ 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015a" }) == Error::Hash,
              "63 jegyű (csonka) kivonat: elutasítva");
        CHECK(checkPinned(lf, Pin{ 3, "" }) == Error::Hash, "üres rögzített kivonat: elutasítva");
        CHECK(checkPinned(lf, Pin{ 3, nullptr }) == Error::Hash, "hiányzó rögzített kivonat: elutasítva");
        CHECK(checkPinned(lf, Pin{ 3, "zz7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" }) == Error::Hash,
              "nem hexa kivonat: elutasítva");
    }
    {
        const std::wstring abd = tmp + L"\\abd.txt";
        writeFile(abd, "abd", 3);
        LockedFile lf;
        lf.open(abd);
        CHECK(checkPinned(lf, Pin{ 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" }) == Error::Hash,
              "azonos méretű, egy bájtban eltérő fájl: elutasítva");
    }
    CHECK(!sameDigest("", ""), "két üres kivonat nem számít egyezésnek");

    // ---------------------------------------------------------------- 4. indítás a zárolt fájlból
    std::printf("\n[4] Indítás a zárolt fájlból\n");
    const std::wstring child = tmp + L"\\gyerek.exe";
    CHECK(CopyFileW(selfPath().c_str(), child.c_str(), FALSE) != 0, "a teszt másolata gyerekprogramnak elkészült");
    {
        LockedFile lf;
        CHECK(lf.open(child), "a gyerekprogram zárolva megnyílik");
        DWORD code = 999;
        Error e = runLocked(lf, L"--child-exit 7", tmp, 20000, &code);
        CHECK(e == Error::None && code == 7, "a zárolt fájl elindul, a kilépési kód visszajön (%s, kód: %lu)", errorName(e), code);
        code = 999;
        e = runLocked(lf, L"--child-exit 0", tmp, 20000, &code);
        CHECK(e == Error::None && code == 0, "0 kilépési kód is pontosan visszajön (%s, kód: %lu)", errorName(e), code);
        code = 999;
        e = runLocked(lf, L"--child-cwd \"" + tmp + L"\"", tmp, 20000, &code);
        CHECK(e == Error::None && code == 0, "a gyerek munkakönyvtára a megadott mappa (%s, kód: %lu)", errorName(e), code);
        const ULONGLONG t0 = GetTickCount64();
        e = runLocked(lf, L"--child-sleep", tmp, 700, &code);
        const ULONGLONG dt = GetTickCount64() - t0;
        CHECK(e == Error::Timeout && dt < 15000, "időkorlát: a beragadt program leáll, a hívás visszatér (%s, %llu ms)", errorName(e), dt);
        CHECK(!DeleteFileW(child.c_str()) && exists(child), "a futtatások után a fájl még mindig zárolt");

        // A gyerek ideiglenes mappája: megadva a TEMP és a TMP oda mutat, a többi változó megmarad
        const std::wstring childTemp = tmp + L"\\gyerek-temp";
        CreateDirectoryW(childTemp.c_str(), nullptr);
        SetEnvironmentVariableW(L"AQ_TESZT_JELZO", L"megvan");
        code = 999;
        e = runLocked(lf, L"--child-temp \"" + childTemp + L"\"", tmp, 20000, &code, childTemp);
        CHECK(e == Error::None && code == 0, "megadott ideiglenes mappával a gyerek TEMP-je és TMP-je az, a többi változó megmaradt (%s, kód: %lu)",
              errorName(e), code);
        wchar_t parentTemp[MAX_PATH * 2] = {};
        GetEnvironmentVariableW(L"TEMP", parentTemp, MAX_PATH * 2);
        CHECK(_wcsicmp(parentTemp, childTemp.c_str()) != 0, "a szülő (a telepítő) saját TEMP-je közben nem változott");
        SetEnvironmentVariableW(L"AQ_TESZT_SZULO_TEMP", parentTemp);
        code = 999;
        e = runLocked(lf, L"--child-temp-inherited", tmp, 20000, &code);
        CHECK(e == Error::None && code == 0, "ideiglenes mappa megadása nélkül a gyerek a szülő TEMP-jét örökli (%s, kód: %lu)", errorName(e), code);
    }
    {
        // A környezeti blokk szerkezete: pontosan egy TEMP és egy TMP, a régi érték nincs benne, a vége dupla 0
        wchar_t savedTmp[MAX_PATH * 2] = {};
        const bool hadTmp = GetEnvironmentVariableW(L"TMP", savedTmp, MAX_PATH * 2) > 0;
        SetEnvironmentVariableW(L"tmp", L"C:\\regi-ertek-kisbetus-nevvel");
        const std::vector<wchar_t> block = envBlockWithTemp(L"C:\\uj\\temp");
        SetEnvironmentVariableW(L"TMP", hadTmp ? savedTmp : nullptr);
        int temps = 0, tmps = 0, old = 0, entries = 0;
        bool sorted = true;
        std::wstring prevName;
        size_t i = 0;
        while (i < block.size() && block[i] != L'\0') {
            const std::wstring entry = &block[i];
            i += entry.size() + 1;
            ++entries;
            if (entry[0] == L'=') continue;
            const std::wstring name = entry.substr(0, entry.find(L'='));
            if (_wcsicmp(name.c_str(), L"TEMP") == 0) { ++temps; if (entry != L"TEMP=C:\\uj\\temp") ++old; }
            if (_wcsicmp(name.c_str(), L"TMP") == 0) { ++tmps; if (entry != L"TMP=C:\\uj\\temp") ++old; }
            if (!prevName.empty() && _wcsicmp(prevName.c_str(), name.c_str()) > 0) sorted = false;
            prevName = name;
        }
        CHECK(temps == 1 && tmps == 1 && old == 0, "a blokkban pontosan egy TEMP és egy TMP van, mindkettő az új mappa (TEMP: %d, TMP: %d, régi: %d)",
              temps, tmps, old);
        CHECK(entries > 4 && sorted, "a többi változó megmaradt, a blokk név szerint rendezett (%d bejegyzés)", entries);
        CHECK(block.size() >= 2 && block[block.size() - 1] == L'\0' && block[block.size() - 2] == L'\0' && i == block.size() - 1,
              "a blokk dupla 0-val zárul");
    }
    {
        LockedFile none;
        DWORD code = 999;
        CHECK(runLocked(none, L"", tmp, 1000, &code) == Error::Launch && code == 999, "érvénytelen zárral semmi nem indul");
        LockedFile txt;
        txt.open(abc);
        CHECK(runLocked(txt, L"", tmp, 1000, &code) == Error::Launch, "nem futtatható fájl: indítási hiba");
    }

    // ---------------------------------------------------------------- 5. aláírás és aláírónév
    std::printf("\n[5] Aláírás és aláírónév\n");
    {
        LockedFile self;
        self.open(child);
        const Signature s = readSignature(self);
        CHECK(!s.trusted && s.signer.empty(), "aláíratlan program (a teszt másolata): nem megbízható (állapot: 0x%08lX)",
              static_cast<unsigned long>(s.status));
        CHECK(checkSignature(self, { L"Microsoft Windows" }) == Error::Signature, "aláíratlan program: elutasítva");
    }
    const std::wstring fixture = findSignedFixture();
    CHECK(!fixture.empty(), "beágyazott aláírású rendszerfájl a próbához: %s", fixture.empty() ? "NEM TALÁLHATÓ" : narrow(fixture).c_str());
    if (!fixture.empty()) {
        const std::wstring copy = tmp + L"\\alairt-masolat.bin";
        CopyFileW(fixture.c_str(), copy.c_str(), FALSE);
        SetFileAttributesW(copy.c_str(), FILE_ATTRIBUTE_NORMAL);
        std::wstring signer;
        {
            LockedFile lf;
            lf.open(copy);
            const Signature s = readSignature(lf);
            signer = s.signer;
            CHECK(s.trusted && !s.signer.empty(), "aláírt fájl másolata: megbízható, aláíró: %s", narrow(s.signer).c_str());
            std::printf("  [ADAT] a visszavonás ellenőrzése ezen a gépen most %s\n",
                        s.revocationChecked ? "lefutott" : "nem volt elérhető (az aláírás enélkül lett elfogadva)");
            // Visszavonás-ellenőrzés nélkül is ugyanaz az aláíró jön vissza (ez a tartalék út, ha a kiadó nem érhető el)
            const Signature offline = verifyTrustOnce(lf, false);
            CHECK(offline.trusted && !offline.revocationChecked && offline.signer == s.signer,
                  "a visszavonás-ellenőrzés nélküli út ugyanazt az aláírót adja, és jelzi, hogy nem ellenőrzött");
            CHECK(checkSignature(lf, { signer }) == Error::None, "a pontos aláírónévvel elfogadva");
            CHECK(checkSignature(lf, { L"Valaki Más Kft.", signer }) == Error::None, "több engedélyezett név közül a másodikkal is elfogadva");
            CHECK(checkSignature(lf, { L"BUREL VINCENT Entrepreneur individuel" }) == Error::Signer,
                  "érvényes aláírás, de más aláíró: elutasítva");
            CHECK(checkSignature(lf, { signer + L" " }) == Error::Signer, "a név csak betűre egyezve fogadható el (záró szóköz: elutasítva)");
            std::wstring lower = signer;
            for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
            if (lower != signer) CHECK(checkSignature(lf, { lower }) == Error::Signer, "kisbetűsre írt név: elutasítva");
            CHECK(checkSignature(lf, {}) == Error::Signature, "üres engedélyezési lista: elutasítva");
            CHECK(checkSignature(lf, { L"" }) == Error::Signer, "üres név a listán nem egyezik semmivel");
        }
        // Egyetlen bájt elrontása a fájl elején lévő kódrészben: az aláírás megmarad, de már nem erre a tartalomra szól
        std::vector<char> bytes;
        readFile(copy, bytes);
        const size_t pos = bytes.size() > 0x2000 ? 0x1000 : bytes.size() / 2;
        bytes[pos] = static_cast<char>(bytes[pos] ^ 0x01);
        const std::wstring bad = tmp + L"\\alairt-elrontva.bin";
        writeFile(bad, bytes.data(), bytes.size());
        LockedFile lf;
        lf.open(bad);
        const Signature s = readSignature(lf);
        CHECK(!s.trusted, "egy bájtban elrontott aláírt fájl: nem megbízható (állapot: 0x%08lX)", static_cast<unsigned long>(s.status));
        CHECK(checkSignature(lf, { signer }) == Error::Signature, "egy bájtban elrontott aláírt fájl: a helyes névvel is elutasítva");
        CHECK(!verifyTrustOnce(lf, false).trusted, "az elrontott fájl a visszavonás-ellenőrzés nélküli úton sem megbízható");
    }
    // Mikor engedhető el a visszavonás ellenőrzése: csak ha nem volt elvégezhető, visszavont tanúsítványnál soha
    CHECK(isRevocationUnavailable(static_cast<LONG>(CERT_E_REVOCATION_FAILURE)) &&
              isRevocationUnavailable(static_cast<LONG>(CRYPT_E_REVOCATION_OFFLINE)) &&
              isRevocationUnavailable(static_cast<LONG>(CRYPT_E_NO_REVOCATION_CHECK)),
          "az elérhetetlen visszavonási kiszolgáló három hibakódja felismerve");
    CHECK(!isRevocationUnavailable(static_cast<LONG>(CERT_E_REVOKED)) && !isRevocationUnavailable(static_cast<LONG>(CRYPT_E_REVOKED)),
          "a visszavont tanúsítvány nem tartozik ide: az elutasítva marad");
    CHECK(!isRevocationUnavailable(static_cast<LONG>(TRUST_E_NOSIGNATURE)) && !isRevocationUnavailable(static_cast<LONG>(TRUST_E_BAD_DIGEST)) &&
              !isRevocationUnavailable(static_cast<LONG>(CERT_E_UNTRUSTEDROOT)) && !isRevocationUnavailable(ERROR_SUCCESS),
          "hiányzó vagy hibás aláírás, nem megbízható gyökér: nem engedhető el");
    {
        LockedFile none;
        CHECK(checkSignature(none, { L"Microsoft Windows" }) == Error::Signature, "érvénytelen zárral az aláírás-ellenőrzés hibát ad");
    }

    // ---------------------------------------------------------------- 6. védett munkamappa
    std::printf("\n[6] Védett munkamappa\n");
    CHECK(!isProtectedDir(tmp), "a felhasználó ideiglenes mappája nem számít védettnek");
    {
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        CHECK(!isProtectedDir(sys), "a System32 sem felel meg (a felhasználók olvashatják, más tulajdonos)");
        CHECK(!isProtectedDir(abc), "fájl nem számít védett mappának");
        CHECK(!isProtectedDir(tmp + L"\\nincs-ilyen"), "hiányzó mappa nem számít védettnek");
        const std::wstring pd = programDataDir();
        CHECK(!pd.empty() && !isProtectedDir(pd), "a %%ProgramData%% gyökere maga nem védett (ezért kell saját mappa)");
        CHECK(!isProtectedDir(pd + L"\\Aqulify") , "a %%ProgramData%%\\Aqulify (ha van) nem védett: oda nem tölthetünk");
    }
    {
        // A három feltétel külön-külön: mindig csak egy tér el a védett mappától (a próbamappák a %TEMP%-ben vannak)
        auto mkdirWith = [&](const wchar_t* name, const wchar_t* sddl) {
            const std::wstring p = tmp + L"\\" + name;
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) return std::wstring();
            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = sd;
            const BOOL ok = CreateDirectoryW(p.c_str(), &sa);
            LocalFree(sd);
            return ok ? p : std::wstring();
        };
        if (elevated) {
            const std::wstring good = mkdirWith(L"ved-jo", kProtectedSddl);
            CHECK(!good.empty() && isProtectedDir(good), "összehasonlítási alap: a pontos jogosultságú mappa védettnek számít");
            const std::wstring extra = mkdirWith(L"ved-tobblet", L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FR;;;BU)");
            CHECK(!extra.empty() && !isProtectedDir(extra), "egyetlen többlet bejegyzés (a Felhasználók olvashatják): nem védett");
            // Öröklő mappa ugyanazzal a két bejegyzéssel: a védett mappa gyereke, saját jogosultság megadása nélkül.
            // (Kifejezett listával létrehozott mappánál a Windows maga tiltja le az öröklést, ezért kell a gyerek.)
            const std::wstring inherit = good + L"\\oroklo";
            CHECK(!good.empty() && CreateDirectoryW(inherit.c_str(), nullptr) && !isProtectedDir(inherit),
                  "ugyanaz a két bejegyzés, de örökölve (az öröklés nincs letiltva): nem védett");
            RemoveDirectoryW(inherit.c_str());
            // Tiltó bejegyzés rendszergazdai csoportra (csak a jogosultság-átírást tiltja, a törlést nem): a név rendben
            // volna, a típus nem
            const std::wstring deny = mkdirWith(L"ved-tilto", L"O:BAG:BAD:P(D;OICI;WD;;;BA)(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)");
            CHECK(!deny.empty() && !isProtectedDir(deny), "nem engedélyező típusú bejegyzés: nem védett (csak a pontos lista fogadható el)");
            for (const auto& d : { good, extra, deny })
                if (!d.empty()) RemoveDirectoryW(d.c_str());
        }
        // Emelt jog nélkül a tulajdonos maga a felhasználó: a lista és az öröklés rendben, mégsem fogadható el
        if (!elevated) {
            const std::wstring own = mkdirWith(L"ved-sajat-tulajdonos", L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)");
            CHECK(!own.empty() && !isProtectedDir(own), "a lista jó, de a tulajdonos nem rendszergazda: nem védett");
            if (!own.empty()) RemoveDirectoryW(own.c_str());
        }
    }
    if (elevated) {
        WorkDir a, b;
        CHECK(a.create(), "védett munkamappa létrejön: %s", narrow(a.path()).c_str());
        CHECK(a.valid() && a.path().find(programDataDir() + L"\\" + kWorkDirPrefix) == 0, "a %%ProgramData%% gyökerében van, a saját előtaggal");
        CHECK(isProtectedDir(a.path()), "csak a SYSTEM és a Rendszergazdák férnek hozzá, öröklés nélkül");
        CHECK(b.create() && b.path() != a.path(), "a következő mappa más (véletlen) nevet kap");
        const std::wstring inner = a.file(L"proba.bin");
        CHECK(writeFile(inner, "x", 1), "a mappába a telepítő tud írni");
        const std::wstring kept = a.path();
        // Az elindított program ideiglenes mappája: a munkamappán belül, ugyanazzal a védelemmel
        const std::wstring ct = a.makeTemp();
        CHECK(!ct.empty() && ct.find(a.path() + L"\\") == 0 && isProtectedDir(ct), "a gyerek ideiglenes mappája a munkamappán belül van, és védett");
        CHECK(a.makeTemp() == ct, "másodszorra ugyanazt a mappát adja");
        // Létező névre nem települünk rá: a más által előkészített mappát nem vesszük át, és nem is töröljük
        const std::wstring base = programDataDir();
        const std::wstring name = kept.substr(base.size() + 1);
        WorkDir c;
        CHECK(!c.createNamed(base, name) && !c.valid(), "létező névvel a létrehozás hibázik, mappa nincs átvéve");
        CHECK(exists(inner), "a már létező mappa tartalma érintetlen maradt");
        a.remove();
        CHECK(!a.valid() && !exists(kept), "a remove() tartalmastul törli a mappát");
        const std::wstring keptB = b.path();
        b.remove();
        CHECK(!exists(keptB), "a második mappa is törlődött");
        // Lazább jogosultságú mappát a kód akkor sem fogad el, ha a saját nevén jön létre: ezt az isProtectedDir dönti el
        const std::wstring loose = base + L"\\" + kWorkDirPrefix + L"teszt-laza-" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW(loose.c_str(), nullptr);
        CHECK(!isProtectedDir(loose), "örökölt (lazább) jogosultságú mappa nem felel meg");
        RemoveDirectoryW(loose.c_str());
    } else {
        WorkDir a;
        CHECK(!a.create() && !a.valid(), "emelt jog nélkül a védett mappa nem jön létre (zárt hiba), és nem marad félkész mappa");
        CHECK(a.makeTemp().empty(), "munkamappa nélkül ideiglenes mappa sincs (a hívó így semmit nem indít)");
        ++g_skip;
        std::printf("  [KIHAGYVA] a védett mappa pozitív ága rendszergazdai jogot kér; itt nem futott\n");
    }

    // ---------------------------------------------------------------- 7. az Equalizer APO rögzített adatai
    std::printf("\n[7] Az Equalizer APO telepítőjének rögzített címei és kivonata (eqapo_source.hpp)\n");
    {
        using aether_setup::kEqApoDownloadUrls;
        using aether_setup::kEqApoPin;
        bool https = true, fixedVersion = true;
        for (const wchar_t* u : kEqApoDownloadUrls) {
            const std::wstring url = u;
            if (!isHttpsUrl(url)) https = false;
            if (url.find(L"/1.4.2/EqualizerAPO-x64-1.4.2.exe") == std::wstring::npos || url.find(L"latest") != std::wstring::npos)
                fixedVersion = false;
        }
        CHECK(https, "minden letöltési cím https");
        CHECK(fixedVersion, "minden cím a rögzített 1.4.2-es fájlra mutat (nincs „latest” cím)");
        CHECK(isHexDigest(kEqApoPin.sha256) && kEqApoPin.size == 11980366, "a rögzített kivonat szabályos, a méret 11 980 366 bájt");
        CHECK(isHttpsUrl(aether_setup::kEqApoPage), "a kézi telepítés hivatkozása https cím");
        // A már letöltött valódi fájl összevetése a kódban rögzített értékkel (a fájl NEM indul el)
        wchar_t real[MAX_PATH * 2] = {};
        if (GetEnvironmentVariableW(L"AQ_APO_REAL_FILE", real, MAX_PATH * 2) > 0) {
            LockedFile f;
            const Error e = f.open(real) ? checkPinned(f, kEqApoPin) : Error::Open;
            CHECK(e == Error::None, "a valódi telepítőfájl egyezik a rögzített mérettel és kivonattal (%s)", errorName(e));
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] AQ_APO_REAL_FILE nincs megadva (a fájl nem kerül a tárolóba és a CI-be)\n");
        }
    }

    removeTree(tmp);
    std::printf("\n%s (%d hiba, %d rendben, %d kihagyva)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail, g_ok, g_skip);
    return g_fail ? 1 : 0;
}
