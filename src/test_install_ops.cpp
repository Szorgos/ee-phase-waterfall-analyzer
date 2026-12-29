/**
 * @file test_install_ops.cpp
 * @brief A telepítő fájlműveleteinek tesztje (windows/installer/install_ops.hpp): mappatörlés hivatkozások mellett,
 *        az Equalizer APO felderítése (működő, hiányos, hiányzó telepítés), beépülés és visszavonás a config
 *        mappában (három kódolás, hivatkozások), és az eltávolító „csak a saját fájlok” törlése.
 *
 * A valódi kódot hívja: a deleteTree-t valódi csatolási ponttal (junction) és szimbolikus hivatkozással, a saját
 * ideiglenes mappájában; a felderítést a HKCU alá épített próbakulcsokkal és próbamappával. A gép valódi Equalizer
 * APO-jához csak olvasva nyúl (az [ADAT] sorhoz). Hangot nem ad, motort és telepítőt nem indít.
 *
 * Az újraindításkori törlés bejegyzéseit a teszt a saját listájába tereli (rebootDeleteHook), így a gép valódi
 * listáját (PendingFileRenameOperations) nem módosítja; azt csak a végén, olvasva nézi meg.
 *
 * Környezeti változó (nem kötelező): AQ_EXPECT_APO = installed | incomplete | missing – ha meg van adva, a gép valódi
 * állapotának ezzel kell egyeznie.
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include "../windows/installer/install_ops.hpp"
#include "../windows/installer/open_with.hpp"
#include "../windows/gui/open_files_win.hpp"
#include "../windows/engine/tray.hpp"

#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace aether_setup;

static int g_fail = 0, g_ok = 0, g_skip = 0;
#define CHECK(cond, ...)                                   \
    do {                                                   \
        if (cond) { ++g_ok; std::printf("  [OK]   "); }    \
        else { ++g_fail; std::printf("  [HIBA] "); }       \
        std::printf(__VA_ARGS__);                          \
        std::printf("\n");                                 \
    } while (0)

static std::string narrowUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

static bool writeText(const std::wstring& p, const char* text) { return writeFileBytes(p, text, std::strlen(text)); }
static bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

/**
 * Meglévő, üres mappa csatolási ponttá (junction) alakítása: link -> target. Úgy nyitja meg, ahogy egy másik program
 * tenné egy éppen használt mappával: csak attribútum-írásra, mindent megosztva (ezt a mappa más megnyitói nem zárják ki).
 */
static bool setJunctionOn(const std::wstring& link, const std::wstring& target) {
    HANDLE h = CreateFileW(link.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const std::wstring sub = L"\\??\\" + target;
    const size_t subBytes = sub.size() * sizeof(wchar_t), printBytes = target.size() * sizeof(wchar_t);
    // REPARSE_DATA_BUFFER (csatolási pont): címke, adathossz, tartalék; majd a két név helye és hossza, végül a nevek
    std::vector<BYTE> buf(16 + subBytes + 2 + printBytes + 2, 0);
    auto put16 = [&](size_t off, size_t v) { const USHORT x = static_cast<USHORT>(v); std::memcpy(&buf[off], &x, 2); };
    const ULONG tag = IO_REPARSE_TAG_MOUNT_POINT;
    std::memcpy(&buf[0], &tag, 4);
    put16(4, 8 + subBytes + 2 + printBytes + 2);
    put16(8, 0);
    put16(10, subBytes);
    put16(12, subBytes + 2);
    put16(14, printBytes);
    std::memcpy(&buf[16], sub.data(), subBytes);
    std::memcpy(&buf[16 + subBytes + 2], target.data(), printBytes);
    DWORD ret = 0;
    const BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf.data(), static_cast<DWORD>(buf.size()), nullptr, 0, &ret, nullptr);
    CloseHandle(h);
    return ok != FALSE;
}

/** Valódi csatolási pont (junction) létrehozása: link -> target. Ehhez nem kell rendszergazdai jog. */
static bool makeJunction(const std::wstring& link, const std::wstring& target) {
    if (!CreateDirectoryW(link.c_str(), nullptr)) return false;
    if (setJunctionOn(link, target)) return true;
    RemoveDirectoryW(link.c_str());
    return false;
}

static std::string readText(const std::wstring& p) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    char buf[256];
    DWORD n = 0;
    ReadFile(h, buf, sizeof(buf), &n, nullptr);
    CloseHandle(h);
    return std::string(buf, n);
}

static bool isReparse(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

// ---- próbakulcsok a felderítéshez (HKCU alatt, a teszt végén törlődnek)
static bool regSet(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const LONG r = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                                  static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static const char* stateName(const EqApoInfo& i) { return i.installed ? "installed" : i.incomplete ? "incomplete" : "missing"; }

// ---- újraindításkori törlés: a teszt alatt a bejegyzések ide kerülnek, a gép valódi listájához semmi nem nyúl
static std::vector<std::wstring> g_scheduled;
static bool recordRebootDelete(const std::wstring& p) {
    g_scheduled.push_back(p);
    return true;
}
static int scheduledIndex(const std::wstring& p) {
    for (size_t i = 0; i < g_scheduled.size(); ++i)
        if (_wcsicmp(g_scheduled[i].c_str(), p.c_str()) == 0) return static_cast<int>(i);
    return -1;
}

/** A gép valódi újraindításkori listája nyersen (csak olvasás); üres, ha nincs ilyen érték. */
static std::vector<wchar_t> realPendingList() {
    const wchar_t* key = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"PendingFileRenameOperations", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS)
        return {};
    std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
    bytes = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"PendingFileRenameOperations", RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &bytes) != ERROR_SUCCESS)
        return {};
    return buf;
}
static bool listMentions(const std::vector<wchar_t>& list, const std::wstring& needle) {
    return std::search(list.begin(), list.end(), needle.begin(), needle.end(),
                       [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); }) != list.end();
}

/** Fájl nyitva tartása úgy, ahogy egy másik program zárolná: se törölni, se átnevezni nem lehet. */
static HANDLE lockFile(const std::wstring& p) {
    return CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
}

/** Fájl betöltése programképként (mint egy futó folyamatba töltött DLL): törölni nem lehet, átnevezni igen. */
struct LoadedImage {
    HANDLE map = nullptr;
    void* view = nullptr;
    bool load(const std::wstring& p) {
        HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        map = CreateFileMappingW(f, nullptr, PAGE_READONLY | SEC_IMAGE, 0, 0, nullptr);
        CloseHandle(f);
        if (map) view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
        return view != nullptr;
    }
    void unload() {
        if (view) UnmapViewOfFile(view);
        if (map) CloseHandle(map);
        view = nullptr;
        map = nullptr;
    }
};

/** Van-e a mappában (egy szinten) „.del-” nevű, félretett fájl. */
static bool hasAsideFile(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(joinPath(dir, L"*.del-*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}

// ---- hamis szolgáltatáskezelő a hangszolgáltatás újraindításához: saját órával, a gép szolgáltatásaihoz nem nyúl
struct FakeScm {
    struct Svc {
        DWORD state = SERVICE_STOPPED;
        bool disabled = false;
        DWORD stopError = 0;           // a leállítást ezzel a hibával utasítja el
        ULONGLONG stopTakes = 200;     // ennyi idő alatt áll le
        int startFailures = 0;         // ennyi indítás bukik el előbb
        ULONGLONG stopsAt = 0;
    };
    std::vector<std::pair<std::wstring, Svc>> deps;   // leállítási sorrendben
    Svc audio;
    ULONGLONG clock = 1000;
    std::vector<std::wstring> calls;   // „stop X”, „start X”
    std::vector<DWORD> hosts{ 100 };
    bool hostSurvives = false;
    int lateDependentAfter = -1;       // ennyi függő-leállítás után egy új függő indul el
    int failCall = -1, callNo = 0;     // a hányadik stop / start hívás bukjon el váratlanul

    Svc* find(const std::wstring& n) {
        if (n == audiosvc::kAudioService) return &audio;
        for (auto& d : deps)
            if (d.first == n) return &d.second;
        return nullptr;
    }
    void tick() {
        auto settle = [this](Svc& s) { if (s.state == SERVICE_STOP_PENDING && clock >= s.stopsAt) s.state = SERVICE_STOPPED; };
        settle(audio);
        for (auto& d : deps) settle(d.second);
        if (audio.state == SERVICE_STOPPED && !hostSurvives) hosts.clear();
    }
    bool injected() { return callNo++ == failCall; }
    audiosvc::Ops ops() {
        audiosvc::Ops o;
        o.activeDependents = [this](std::vector<std::wstring>& out) -> DWORD {
            tick();
            out.clear();
            for (auto& d : deps)
                if (d.second.state != SERVICE_STOPPED) out.push_back(d.first);
            return 0;
        };
        o.canStart = [this](const std::wstring& n) { return find(n) && !find(n)->disabled; };
        o.stop = [this](const std::wstring& n) -> DWORD {
            tick();
            calls.push_back(L"stop " + n);
            if (injected()) return ERROR_ACCESS_DENIED;
            Svc& s = *find(n);
            if (s.state == SERVICE_STOPPED) return ERROR_SERVICE_NOT_ACTIVE;
            if (s.stopError) return s.stopError;
            if (&s == &audio) {
                for (auto& d : deps)
                    if (d.second.state != SERVICE_STOPPED) return ERROR_DEPENDENT_SERVICES_RUNNING;
            } else if (lateDependentAfter >= 0 && lateDependentAfter-- == 0) {
                deps.push_back({ L"KesoiFuggo", {} });
                deps.back().second.state = SERVICE_RUNNING;
                Svc& again = *find(n);   // a tároló átrendeződhetett
                again.state = SERVICE_STOP_PENDING;
                again.stopsAt = clock + again.stopTakes;
                return 0;
            }
            s.state = SERVICE_STOP_PENDING;
            s.stopsAt = clock + s.stopTakes;
            return 0;
        };
        o.start = [this](const std::wstring& n) -> DWORD {
            tick();
            calls.push_back(L"start " + n);
            if (injected()) return ERROR_ACCESS_DENIED;
            Svc& s = *find(n);
            if (s.state == SERVICE_RUNNING) return ERROR_SERVICE_ALREADY_RUNNING;
            if (s.startFailures > 0) { --s.startFailures; return ERROR_SERVICE_REQUEST_TIMEOUT; }
            if (&s != &audio && audio.state != SERVICE_RUNNING) return ERROR_SERVICE_DEPENDENCY_FAIL;
            s.state = SERVICE_RUNNING;
            if (&s == &audio && hosts.empty()) hosts.push_back(200);
            return 0;
        };
        o.state = [this](const std::wstring& n) -> DWORD { tick(); return find(n)->state; };
        o.audioHosts = [this] { tick(); return hosts; };
        o.sleep = [this](DWORD ms) { clock += ms; };
        o.now = [this] { return clock; };
        return o;
    }
    std::wstring log() const {
        std::wstring s;
        for (const auto& c : calls) s += (s.empty() ? L"" : L", ") + c;
        return s;
    }
};

/** Az alaphelyzet: fut az Audiosrv és a Realtek szolgáltatása, egy másik függő szolgáltatás áll. */
static FakeScm realtekPc() {
    FakeScm f;
    f.audio.state = SERVICE_RUNNING;
    f.deps = { { L"RtkAudioUniversalService", {} }, { L"AarSvc", {} } };
    f.deps[0].second.state = SERVICE_RUNNING;
    return f;
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::printf("========================================================\n");
    std::printf(" Aqulify – telepítő: mappatörlés és EQ APO felderítés teszt\n");
    std::printf("========================================================\n");

    wchar_t tp[MAX_PATH];
    GetTempPathW(MAX_PATH, tp);
    const std::wstring tmpName = L"aq-teszt-installops-" + std::to_wstring(GetCurrentProcessId());
    const std::wstring tmp = std::wstring(tp) + tmpName;
    CreateDirectoryW(tmp.c_str(), nullptr);
    // A teszt teljes ideje alatt az újraindításkori törlés bejegyzései a teszt saját listájába kerülnek
    rebootDeleteHook() = &recordRebootDelete;

    // ---------------------------------------------------------------- 1. deleteTree és a hivatkozások
    std::printf("\n[1] Mappatörlés: hivatkozásba nem lép be\n");
    {
        // Az „idegen” mappa, amelyhez a törlésnek nem szabad hozzáérnie
        const std::wstring outside = joinPath(tmp, L"idegen");
        createDirs(joinPath(outside, L"al"));
        const std::wstring keep1 = joinPath(outside, L"fontos.txt"), keep2 = joinPath(outside, L"al\\melyen.txt");
        writeText(keep1, "ez nem a mienk");
        writeText(keep2, "ez sem");

        // A törlendő mappa: saját fájlok, írásvédett fájl, almappa, és két csatolási pont az idegen mappára
        const std::wstring victim = joinPath(tmp, L"torlendo");
        createDirs(joinPath(victim, L"al\\melyebb"));
        writeText(joinPath(victim, L"a.txt"), "a");
        writeText(joinPath(victim, L"al\\b.txt"), "b");
        writeText(joinPath(victim, L"al\\melyebb\\c.txt"), "c");
        const std::wstring ro = joinPath(victim, L"irasvedett.txt");
        writeText(ro, "ro");
        SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN);
        const bool j1 = makeJunction(joinPath(victim, L"csapda"), outside);
        const bool j2 = makeJunction(joinPath(victim, L"al\\csapda-melyen"), joinPath(outside, L"al"));
        CHECK(j1 && j2, "két valódi csatolási pont elkészült a törlendő mappában (az idegen mappára mutatnak)");
        CHECK(exists(joinPath(victim, L"csapda\\fontos.txt")), "a csatolási ponton át az idegen fájl tényleg elérhető (a csapda éles)");

        deleteTree(victim);
        CHECK(!exists(victim), "a törlendő mappa eltűnt (saját fájlok, írásvédett fájl, almappák)");
        CHECK(exists(keep1) && exists(keep2), "az idegen mappa fájljai megmaradtak: a törlés nem lépett be a csatolási pontba");
        CHECK(exists(joinPath(outside, L"al")), "az idegen mappa almappája is megmaradt");

        // A kiinduló mappa maga a csatolási pont (a %ProgramData%\Aqulify helyére tett hivatkozás esete)
        const std::wstring startLink = joinPath(tmp, L"indulo-hivatkozas");
        CHECK(makeJunction(startLink, outside), "csatolási pont a kiinduló mappa helyén");
        deleteTree(startLink);
        CHECK(!exists(startLink), "a kiinduló csatolási pont maga eltűnt");
        CHECK(exists(keep1) && exists(keep2), "a célja (az idegen mappa) érintetlen maradt");

        // Szimbolikus hivatkozások (fájlra és mappára): létrehozásukhoz jog kell, ezért lehet, hogy kimarad
        const std::wstring victim2 = joinPath(tmp, L"torlendo2");
        createDirs(victim2);
        writeText(joinPath(victim2, L"sajat.txt"), "x");
        SetFileAttributesW(keep1.c_str(), FILE_ATTRIBUTE_READONLY);
        const DWORD kFlag = 0x2;   // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
        const bool s1 = CreateSymbolicLinkW(joinPath(victim2, L"fajl-hivatkozas.txt").c_str(), keep1.c_str(), kFlag) != 0;
        const bool s2 = CreateSymbolicLinkW(joinPath(victim2, L"mappa-hivatkozas").c_str(), outside.c_str(), kFlag | 0x1) != 0;
        if (s1 && s2) {
            deleteTree(victim2);
            CHECK(!exists(victim2), "szimbolikus hivatkozásokat tartalmazó mappa törölve");
            CHECK(exists(keep1) && exists(keep2), "a szimbolikus hivatkozások céljai megmaradtak");
            CHECK((GetFileAttributesW(keep1.c_str()) & FILE_ATTRIBUTE_READONLY) != 0,
                  "a hivatkozott fájl írásvédettsége sem változott (a hivatkozáson át nem nyúltunk hozzá)");
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] szimbolikus hivatkozás itt nem hozható létre (jog kell hozzá); a csatolási pontos próba lefutott\n");
            deleteTree(victim2);
        }
        SetFileAttributesW(keep1.c_str(), FILE_ATTRIBUTE_NORMAL);

        // A mappát más program is nyitva tartja (törlést megengedve): a tartalma törlődik, a mappa a leíró lezárásával tűnik el
        const std::wstring held = joinPath(tmp, L"fogott");
        createDirs(held);
        writeText(joinPath(held, L"benne.txt"), "x");
        HANDLE other = CreateFileW(held.c_str(), DELETE | FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        CHECK(other != INVALID_HANDLE_VALUE, "a próbamappát egy másik leíró törlési joggal nyitva tartja");
        CHECK(deleteTree(held) && !exists(joinPath(held, L"benne.txt")), "ilyenkor is törlődik a tartalma");
        if (other != INVALID_HANDLE_VALUE) CloseHandle(other);
        CHECK(!exists(held), "a másik leíró lezárása után a mappa sincs meg");

        // A mappát más program úgy tartja nyitva, hogy törölni nem engedi: a tartalma törlődik, a mappa marad, és ezt jelzi
        const std::wstring held2 = joinPath(tmp, L"fogott-nem-torolheto");
        createDirs(held2);
        writeText(joinPath(held2, L"benne.txt"), "x");
        other = CreateFileW(held2.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        CHECK(other != INVALID_HANDLE_VALUE && !deleteTree(held2) && exists(held2) && !exists(joinPath(held2, L"benne.txt")),
              "törlést nem engedő másik leíró mellett: a tartalom törlődik, a mappa marad, a visszatérés hamis");
        if (other != INVALID_HANDLE_VALUE) CloseHandle(other);
        CHECK(deleteTree(held2) && !exists(held2), "a leíró lezárása után a mappa rendesen törlődik");

        // Kemény hivatkozás (hard link) egy idegen fájlra: csak a mappában lévő név törlődik, az idegen fájl nem
        const std::wstring victim3 = joinPath(tmp, L"torlendo3");
        createDirs(victim3);
        if (CreateHardLinkW(joinPath(victim3, L"masik-nev.txt").c_str(), keep1.c_str(), nullptr)) {
            CHECK(deleteTree(victim3) && !exists(victim3) && readText(keep1) == "ez nem a mienk",
                  "kemény hivatkozás az idegen fájlra: a mappa törlődött, az idegen fájl a tartalmával megmaradt");
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] kemény hivatkozás itt nem hozható létre\n");
            deleteTree(victim3);
        }

        // A mappát törlés KÖZBEN alakítják hivatkozássá (a telepítő már megnyitotta és felsorolta). Egy megnyitva tartott
        // mappával ez megtehető, amint kiürült; a már felsorolt nevek ilyenkor útvonalon át az idegen mappába vezetnének.
        {
            const std::wstring trap = joinPath(tmp, L"menet-kozben");
            createDirs(trap);
            writeText(joinPath(trap, L"fontos.txt"), "a mienk");
            createDirs(joinPath(trap, L"al"));
            HANDLE dh = CreateFileW(trap.c_str(), treedel::kItemAccess | FILE_LIST_DIRECTORY, treedel::kShareAll, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            std::vector<treedel::Entry> items;
            CHECK(dh != INVALID_HANDLE_VALUE && treedel::listDir(dh, items) && items.size() == 2,
                  "a törlendő mappa megnyitva és felsorolva (két elem: „al”, „fontos.txt”)");
            HANDLE own = treedel::openChild(dh, L"fontos.txt", FILE_READ_ATTRIBUTES);
            CHECK(own != INVALID_HANDLE_VALUE && treedel::isChildOf(own, dh, L"fontos.txt") && !treedel::isChildOf(own, dh, L"masik.txt") &&
                  !treedel::isChildOf(dh, dh, L"fontos.txt"),
                  "a leíróhoz képest megnyitott saját elem helye a megnyitott mappában van (és csak a saját nevén)");
            if (own != INVALID_HANDLE_VALUE) CloseHandle(own);
            // A másik program lépése: kiüríti a mappát, és az idegen mappára mutató csatolási ponttá alakítja
            DeleteFileW(joinPath(trap, L"fontos.txt").c_str());
            RemoveDirectoryW(joinPath(trap, L"al").c_str());
            CHECK(setJunctionOn(trap, outside), "a megnyitva tartott (kiürült) mappa hivatkozássá alakítható – ez a támadó lépése");
            CHECK(isReparse(trap) && exists(joinPath(trap, L"fontos.txt")) && exists(joinPath(trap, L"al\\melyen.txt")),
                  "útvonalon át most az idegen mappa fájljai látszanak a felsorolt neveken (a csapda éles)");
            LONG st1 = 0, st2 = 0;
            HANDLE c1 = treedel::openChild(dh, L"fontos.txt", DELETE, &st1), c2 = treedel::openChild(dh, L"al", DELETE, &st2);
            std::printf("  [ADAT] a felsorolt nevek megnyitása a leíróhoz képest: 0x%08lX és 0x%08lX\n", static_cast<unsigned long>(st1),
                        static_cast<unsigned long>(st2));
            CHECK(c1 == INVALID_HANDLE_VALUE && c2 == INVALID_HANDLE_VALUE, "a leíróhoz képest az idegen mappa elemei NEM nyithatók meg");
            if (c1 != INVALID_HANDLE_VALUE) CloseHandle(c1);
            if (c2 != INVALID_HANDLE_VALUE) CloseHandle(c2);
            // Második védvonal: ha egy megnyitás mégis az idegen mappába vinne (itt: útvonalon nyitva), a hely-ellenőrzés kiszűri
            HANDLE via = CreateFileW(joinPath(trap, L"fontos.txt").c_str(), FILE_READ_ATTRIBUTES, treedel::kShareAll, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            CHECK(via != INVALID_HANDLE_VALUE && !treedel::isChildOf(via, dh, L"fontos.txt"),
                  "útvonalon megnyitva az idegen fájl jön, de a hely-ellenőrzés szerint nem a megnyitott mappa eleme");
            if (via != INVALID_HANDLE_VALUE) CloseHandle(via);
            for (const auto& it : items) treedel::removeChild(dh, trap, it.name, it.attrs, false, 0);
            CHECK(exists(keep1) && exists(keep2), "a felsorolt nevek törlése a leírón át: az idegen fájlok megmaradtak");
            for (const auto& it : items) treedel::removeChild(dh, trap, it.name, it.attrs, true, 0);
            CHECK(exists(keep1) && exists(keep2) && g_scheduled.empty(),
                  "ütemezést megengedve sem: az idegen fájlok megmaradtak, és útvonalra szóló bejegyzés sem készült (%zu db)", g_scheduled.size());
            treedel::clearDir(dh, trap, false, 0);
            treedel::clearDir(dh, trap, true, 0);
            CHECK(exists(keep1) && exists(keep2) && g_scheduled.empty(), "a mappa kiürítése a leírón át: ugyanígy");
            g_scheduled.clear();
            CHECK(treedel::markDelete(dh, FILE_ATTRIBUTE_DIRECTORY), "a leíró mögötti elem törölhető");
            if (dh != INVALID_HANDLE_VALUE) CloseHandle(dh);
            CHECK(!exists(trap) && exists(keep1) && exists(keep2) && exists(joinPath(outside, L"al")),
                  "csak maga a hivatkozás tűnt el, az idegen mappa ép");
            // Név, amely kivezetne a mappából: nem nyitható meg
            HANDLE oh = CreateFileW(outside.c_str(), FILE_LIST_DIRECTORY, treedel::kShareAll, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            LONG st = 0;
            CHECK(treedel::openChild(oh, L"..", DELETE) == INVALID_HANDLE_VALUE && treedel::openChild(oh, L"al\\melyen.txt", DELETE) == INVALID_HANDLE_VALUE &&
                  treedel::openChild(oh, L"", DELETE) == INVALID_HANDLE_VALUE &&
                  treedel::openChild(oh, L"nincs-ilyen.txt", DELETE, &st) == INVALID_HANDLE_VALUE && st == treedel::kNtNameNotFound,
                  "a leíróhoz képesti megnyitás csak egyetlen, a mappában lévő nevet fogad el; a hiányzó nevet jelzi");
            HANDLE lock = lockFile(keep1);
            CHECK(treedel::openChild(oh, L"fontos.txt", DELETE, &st) == INVALID_HANDLE_VALUE && st == treedel::kNtSharingViolation,
                  "más program által zárolt fájl: a megnyitás ezt külön jelzi (0x%08lX)", static_cast<unsigned long>(st));
            if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
            if (oh != INVALID_HANDLE_VALUE) CloseHandle(oh);
        }

        // Szélső esetek
        deleteTree(joinPath(tmp, L"nincs-ilyen-mappa"));
        const std::wstring plain = joinPath(tmp, L"csak-fajl.txt");
        writeText(plain, "x");
        deleteTree(plain);
        CHECK(exists(plain), "fájlra hívva nem töröl semmit (hiányzó mappára hívva sem történik semmi)");
        DeleteFileW(plain.c_str());
        const std::wstring empty = joinPath(tmp, L"ures");
        createDirs(empty);
        deleteTree(empty);
        CHECK(!exists(empty), "üres mappa törölve");
        CHECK(!isReparse(outside) && exists(keep1), "a próba végén az idegen mappa még mindig ép");
        deleteTree(outside);
        CHECK(g_scheduled.empty(), "az eddigi törlések semmit nem jegyeztek be újraindításkori törlésre");
    }

    // ---------------------------------------------------------------- 1b. zárolt fájl és az újraindításkori törlés
    std::printf("\n[1b] Zárolt fájl: írható helyen nincs újraindításkori törlés, a Program Files ágaiban van\n");
    {
        // Hol ütemezhető: csak a Program Files ágaiban
        const std::wstring pf = knownFolder(FOLDERID_ProgramFiles), pf86 = knownFolder(FOLDERID_ProgramFilesX86);
        CHECK(!pf.empty(), "a Program Files helye ismert: %s", narrowUtf8(pf).c_str());
        CHECK(rebootDeleteAllowed(joinPath(pf, L"Aqulify")) && rebootDeleteAllowed(joinPath(pf, L"EqualizerAPO\\VSTPlugins\\Aqulify")),
              "Program Files alatti mappa: ütemezhető");
        CHECK(pf86.empty() || rebootDeleteAllowed(joinPath(pf86, L"Aqulify")), "Program Files (x86) alatti mappa: ütemezhető");
        std::wstring upper = joinPath(pf, L"Aqulify"), slashes = upper;
        for (auto& c : upper) c = static_cast<wchar_t>(towupper(c));
        for (auto& c : slashes) if (c == L'\\') c = L'/';
        CHECK(rebootDeleteAllowed(upper) && rebootDeleteAllowed(slashes) && rebootDeleteAllowed(joinPath(pf, L"Aqulify") + L"\\"),
              "nagybetűvel, perjellel és záró fordított perjellel írva is ugyanaz");
        CHECK(!rebootDeleteAllowed(pf), "maga a Program Files nem számít bele");
        CHECK(!rebootDeleteAllowed(pf + L"X\\Aqulify") && !rebootDeleteAllowed(pf + L" masolat\\Aqulify"),
              "hasonló nevű testvérmappa (pl. „Program FilesX”): nem ütemezhető");
        CHECK(!rebootDeleteAllowed(joinPath(pf, L"..\\ProgramData\\Aqulify")) && !rebootDeleteAllowed(joinPath(pf, L"Aqulify\\..\\..\\Kint")),
              "„..” lépéssel a Program Filesból kivezető útvonal: nem ütemezhető");
        CHECK(!rebootDeleteAllowed(joinPath(knownFolder(FOLDERID_ProgramData), L"Aqulify")) &&
              !rebootDeleteAllowed(joinPath(knownFolder(FOLDERID_ProgramData), std::wstring(L"Aether") + L"Audio")),
              "%%ProgramData%% alatti adatmappák (a mostani és a régi nevű): nem ütemezhető");
        CHECK(!rebootDeleteAllowed(joinPath(knownFolder(FOLDERID_LocalAppData), L"Aqulify")) &&
              !rebootDeleteAllowed(joinPath(knownFolder(FOLDERID_CommonPrograms), L"Aqulify")) && !rebootDeleteAllowed(tmp) &&
              !rebootDeleteAllowed(L"D:\\Programok\\Aqulify") && !rebootDeleteAllowed(L""),
              "a felhasználó mappája, a Start menü, az ideiglenes mappa, egyéni hely, üres útvonal: nem ütemezhető");
        CHECK(isInsideDir(L"C:\\a\\b", L"C:\\a") && isInsideDir(L"C:\\a\\b\\c", L"C:\\a\\") && !isInsideDir(L"C:\\a", L"C:\\a") &&
              !isInsideDir(L"C:\\ab", L"C:\\a") && !isInsideDir(L"C:\\a\\b", L"") && !isInsideDir(L"", L"C:\\a"),
              "a „mappán belül van-e” vizsgálat szélső esetei");

        // Programképként betölthető próbafájl (a teszt saját másolata); ha a betöltés itt nem zárja a törlést, az a rész kimarad
        wchar_t self[MAX_PATH * 2];
        GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
        bool imageWorks = false;
        {
            const std::wstring probe = joinPath(tmp, L"kep-proba.dll");
            LoadedImage li;
            if (CopyFileW(self, probe.c_str(), FALSE) && li.load(probe)) imageWorks = !DeleteFileW(probe.c_str()) && exists(probe);
            if (imageWorks) {
                // A félretevés alapja: a betöltött programkép a leírón át átnevezhető, és a SAJÁT mappájában marad
                // (nem a futó program aktuális mappájába kerül, akármi is az)
                const std::wstring x1 = L"kep-proba.dll.x1";
                wchar_t cwd[MAX_PATH] = {};
                GetCurrentDirectoryW(MAX_PATH, cwd);
                HANDLE ph = CreateFileW(probe.c_str(), DELETE, treedel::kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
                CHECK(ph != INVALID_HANDLE_VALUE && !treedel::renameInPlace(ph, L"al\\x") && !treedel::renameInPlace(ph, L"..\\x") &&
                      !treedel::renameInPlace(ph, L"C:x") && !treedel::renameInPlace(ph, L"") && exists(probe),
                      "a helyben átnevezés útvonalat, meghajtót vagy üres nevet nem fogad el");
                const bool renamed = ph != INVALID_HANDLE_VALUE && treedel::renameInPlace(ph, x1);
                if (ph != INVALID_HANDLE_VALUE) CloseHandle(ph);
                CHECK(renamed && exists(joinPath(tmp, x1)) && !exists(probe), "a betöltött programkép a leírón át átnevezhető, és a saját mappájában marad");
                CHECK(_wcsicmp(cwd, tmp.c_str()) != 0 && !exists(joinPath(cwd, x1)), "az aktuális mappába nem került át semmi");
                li.unload();
                DeleteFileW(joinPath(tmp, x1).c_str());
            }
            li.unload();
            DeleteFileW(probe.c_str());
        }

        struct Scene {
            std::wstring root, freeFile, held, sub, heldDeep, image;
            HANDLE h1 = INVALID_HANDLE_VALUE, h2 = INVALID_HANDLE_VALUE;
            LoadedImage li;
        };
        auto build = [&](Scene& s, const wchar_t* name) {
            s.root = joinPath(tmp, name);
            s.sub = joinPath(s.root, L"al");
            createDirs(s.sub);
            s.freeFile = joinPath(s.root, L"szabad.txt");
            s.held = joinPath(s.root, L"fogott.bin");
            s.heldDeep = joinPath(s.sub, L"fogott-melyen.bin");
            s.image = joinPath(s.root, L"betoltott.dll");
            writeText(s.freeFile, "x");
            writeText(s.held, "x");
            writeText(s.heldDeep, "x");
            s.h1 = lockFile(s.held);
            s.h2 = lockFile(s.heldDeep);
            bool ok = s.h1 != INVALID_HANDLE_VALUE && s.h2 != INVALID_HANDLE_VALUE;
            if (imageWorks) ok = CopyFileW(self, s.image.c_str(), FALSE) && s.li.load(s.image) && ok;
            return ok;
        };
        auto release = [](Scene& s) {
            if (s.h1 != INVALID_HANDLE_VALUE) CloseHandle(s.h1);
            if (s.h2 != INVALID_HANDLE_VALUE) CloseHandle(s.h2);
            s.h1 = s.h2 = INVALID_HANDLE_VALUE;
            s.li.unload();
        };

        // A) Írható hely (mint a %ProgramData%\Aqulify): a zárolt fájl a helyén marad, bejegyzés nincs
        {
            Scene s;
            CHECK(build(s, L"zarolt-irhato"), "próbamappa zárolt fájlokkal (írható helyen)%s", imageWorks ? ", betöltött programképpel" : "");
            g_scheduled.clear();
            const bool gone = deleteTree(s.root);
            CHECK(!gone, "a törlés jelzi, hogy valami a helyén maradt");
            CHECK(g_scheduled.empty(), "NEM került be újraindításkori törlési bejegyzés (%zu db)", g_scheduled.size());
            CHECK(!exists(s.freeFile), "a szabad fájl törlődött");
            CHECK(exists(s.held) && exists(s.heldDeep) && exists(s.sub) && exists(s.root), "a zárolt fájlok és a mappáik a helyükön maradtak");
            CHECK(!hasAsideFile(s.root) && !hasAsideFile(s.sub), "félretett („.del-”) fájl sem keletkezett");
            if (imageWorks) CHECK(exists(s.image), "a betöltött programkép is az eredeti nevén maradt");
            int lines = 0;
            std::wstring lastLine;
            const bool gone2 = deleteTreeLogged(s.root, [&](const std::wstring& l) { ++lines; lastLine = l; });
            CHECK(!gone2 && lines == 1 && lastLine.find(s.root) != std::wstring::npos, "a napló egy sorban kiírja, mi maradt a helyén");
            CHECK(g_scheduled.empty(), "a második próbálkozás sem jegyzett be semmit");
            release(s);
            lines = 0;
            CHECK(deleteTreeLogged(s.root, [&](const std::wstring&) { ++lines; }) && !exists(s.root) && lines == 0,
                  "a zárolás megszűnése után a mappa rendesen törlődik, naplósor nélkül");
        }
        // B) Védett hely (mint a Program Files): marad a mostani működés, a zárolt fájl és a mappája ütemezve
        {
            Scene s;
            CHECK(build(s, L"zarolt-vedett"), "próbamappa zárolt fájlokkal (védett helyként kezelve)");
            g_scheduled.clear();
            const bool gone = deleteTreeImpl(s.root, Defer::Always);
            CHECK(gone, "a törlés késznek jelzi: ami maradt, ütemezve van");
            const int iHeld = scheduledIndex(s.held), iDeep = scheduledIndex(s.heldDeep), iSub = scheduledIndex(s.sub),
                      iRoot = scheduledIndex(s.root);
            CHECK(iHeld >= 0 && iDeep >= 0, "a két zárolt fájl a saját útvonalán ütemezve");
            CHECK(iSub > iDeep && iRoot > iSub && iRoot > iHeld, "a mappák a bennük lévő fájlok után következnek a listán");
            CHECK(exists(s.held) && exists(s.heldDeep) && !exists(s.freeFile), "a zárolt fájlok még megvannak, a szabad törlődött");
            if (imageWorks) {
                std::wstring aside;
                for (const auto& e : g_scheduled)
                    if (e.rfind(s.image + L".del-", 0) == 0) aside = e;
                CHECK(!aside.empty() && exists(aside) && !exists(s.image),
                      "a betöltött programkép félretéve („.del-”), és a félretett fájl van ütemezve");
                CHECK(g_scheduled.size() == 5, "pontosan öt bejegyzés (%zu)", g_scheduled.size());
            } else {
                CHECK(g_scheduled.size() == 4, "pontosan négy bejegyzés (%zu)", g_scheduled.size());
            }
            release(s);
            CHECK(deleteTreeImpl(s.root, Defer::Never) && !exists(s.root), "takarítás a zárolás megszűnése után");
        }
        if (!imageWorks) {
            ++g_skip;
            std::printf("  [KIHAGYVA] betöltött programkép: ezen a gépen a betöltés nem zárta a törlést, ez a rész kimaradt\n");
        }
        // C) Fájlcsere (replaceFile) írható helyen: a használatban lévő régi fájl félreáll, de bejegyzés nem készül
        if (imageWorks) {
            const std::wstring dir = joinPath(tmp, L"csere"), f = joinPath(dir, L"program.dll");
            createDirs(dir);
            LoadedImage li;
            const bool ready = CopyFileW(self, f.c_str(), FALSE) && li.load(f);
            g_scheduled.clear();
            bool aside = false;
            std::wstring line;
            const bool ok = ready && replaceFile(f, "uj", 2, [&](const std::wstring& l) { line = l; }, &aside);
            CHECK(ok && aside && readText(f) == "uj", "a betöltött fájl helyére az új került, a régi félreállt");
            CHECK(g_scheduled.empty(), "írható helyen a félretett fájl NEM kerül az újraindításkori listára (%zu db)", g_scheduled.size());
            CHECK(line.find(f + L".old-") != std::wstring::npos, "a napló megmondja, hol maradt a félretett fájl");

            // Ha a törlés nem sikerül (betöltött, írásvédett fájl), az írásvédettség és a rejtett jelző megmarad
            li.unload();
            const std::wstring ro = joinPath(dir, L"vedett.dll");
            const bool roReady = CopyFileW(self, ro.c_str(), FALSE) && li.load(ro) &&
                                 SetFileAttributesW(ro.c_str(), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN);
            HANDLE h = CreateFileW(ro.c_str(), treedel::kItemAccess, treedel::kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
            const bool marked = h != INVALID_HANDLE_VALUE && treedel::markDelete(h, FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            const DWORD after = GetFileAttributesW(ro.c_str());
            CHECK(roReady && !marked && after != INVALID_FILE_ATTRIBUTES && (after & FILE_ATTRIBUTE_READONLY) && (after & FILE_ATTRIBUTE_HIDDEN),
                  "sikertelen törlés után a fájl írásvédett és rejtett maradt (0x%lx)", static_cast<unsigned long>(after));
            li.unload();
            CHECK(deleteTreeImpl(dir, Defer::Never) && !exists(dir), "takarítás a betöltés megszűnése után");
        }
        g_scheduled.clear();
    }

    // ---------------------------------------------------------------- 1c. a kiinduló mappa tényleges helye
    std::printf("\n[1c] Mappatörlés: ha a mappa nem a várt helyén van, nem nyúl hozzá\n");
    {
        // A valódi mappa máshol van; az „átjáró” csatolási ponton át a kért útvonal ide vezetne
        const std::wstring realParent = joinPath(tmp, L"valodi-hely"), target = joinPath(realParent, L"Aqulify");
        createDirs(target);
        const std::wstring keep = joinPath(target, L"fontos.txt");
        writeText(keep, "marad");
        const std::wstring gate = joinPath(tmp, L"atjaro");
        CHECK(makeJunction(gate, realParent), "az útvonal egyik mappája csatolási pont (máshová vezet)");
        const std::wstring via = joinPath(gate, L"Aqulify");
        g_scheduled.clear();
        bool misplaced = false;
        CHECK(exists(via) && !deleteTree(via, &misplaced) && misplaced, "a törlés jelzi, hogy a mappa nem a várt helyén van");
        misplaced = false;
        CHECK(!deleteTreeImpl(via, Defer::Always, &misplaced) && misplaced && g_scheduled.empty(),
              "ütemezni sem ütemez, akkor sem, ha a hely egyébként engedné");
        CHECK(readText(keep) == "marad" && exists(target), "a hivatkozáson át elért mappa és a fájlja érintetlen");
        std::wstring line;
        int lines = 0;
        deleteTreeLogged(via, [&](const std::wstring& l) { ++lines; line = l; });
        CHECK(lines == 1 && line == leftBehindText(via, true) && line != leftBehindText(via, false) && line.find(via) != std::wstring::npos,
              "a napló külön szöveggel mondja meg, hogy nem a várt helyén van");
        RemoveDirectoryW(gate.c_str());   // csak maga a csatolási pont

        // Ugyanaz a valódi mappa másképp írva (nagybetű, „..”, záró perjel): ez a várt helye, törölhető
        std::wstring odd = joinPath(tmp, L"nincs\\..\\VALODI-HELY\\aqulify\\");
        misplaced = true;
        CHECK(deleteTree(odd, &misplaced) && !misplaced && !exists(target), "másképp írt, de valódi útvonalon a mappa rendesen törlődik");

        // Töröltnek csak az számít, ami biztosan nincs meg
        CHECK(deleteTree(joinPath(tmp, L"nincs-ilyen")) && deleteTree(joinPath(tmp, L"nincs\\ilyen\\sem")), "hiányzó mappa: nincs teendő");
        CHECK(!deleteTree(joinPath(tmp, L"rossz|nev")), "értelmezhetetlen útvonal: nem jelenti töröltnek");
        CHECK(g_scheduled.empty(), "ebben a részben semmi nem került az újraindításkori listára");
        deleteTree(realParent);
    }

    // ---------------------------------------------------------------- 2. Equalizer APO felderítése
    std::printf("\n[2] Equalizer APO felderítése: működő, hiányos, hiányzó\n");
    {
        const std::wstring regBase = L"Software\\Aqulify-teszt-installops-" + std::to_wstring(GetCurrentProcessId());
        const std::wstring apoKey = regBase + L"\\EqualizerAPO", classes = regBase + L"\\Classes";
        auto classKey = [&](int i) { return classes + L"\\CLSID\\" + kEqApoClassIds[i] + L"\\InprocServer32"; };
        auto reset = [&] { RegDeleteTreeW(HKEY_CURRENT_USER, regBase.c_str()); };
        auto detect = [&](const std::wstring& pf) { return detectEqApoIn(HKEY_CURRENT_USER, apoKey.c_str(), classes.c_str(), pf); };

        // Próbamappák: a szokásos helyen (pf\EqualizerAPO) és egy egyéni helyen
        const std::wstring pf = joinPath(tmp, L"pf"), pfEmpty = joinPath(tmp, L"pf-ures");
        const std::wstring std_ = joinPath(pf, L"EqualizerAPO"), custom = joinPath(tmp, L"egyeni\\EQ APO");
        createDirs(std_);
        createDirs(custom);
        createDirs(pfEmpty);
        writeText(joinPath(std_, L"Editor.exe"), "x");
        writeText(joinPath(std_, L"EqualizerAPO.dll"), "x");
        writeText(joinPath(custom, L"Editor.exe"), "x");
        writeText(joinPath(custom, L"EqualizerAPO.dll"), "x");
        const std::wstring stdDll = joinPath(std_, L"EqualizerAPO.dll"), customDll = joinPath(custom, L"EqualizerAPO.dll");

        reset();
        EqApoInfo i = detect(pfEmpty);
        CHECK(!i.installed && !i.incomplete && !i.present() && i.installPath.empty() && i.configPath.empty(),
              "se kulcs, se mappa: nincs telepítve (%s)", stateName(i));

        // Valódi gépen talált állapot: a fájlok megvannak, az osztályok be vannak jegyezve, de a saját kulcsa hiányzik
        regSet(classKey(0), L"", stdDll);
        regSet(classKey(1), L"", stdDll);
        i = detect(pf);
        CHECK(!i.installed && i.incomplete && i.present(), "mappa és bejegyzett osztályok, de a saját kulcsa hiányzik: hiányos (%s)", stateName(i));
        CHECK(i.installPath == std_ && i.configPath == joinPath(std_, L"config"), "hiányos állapotban is megvan, hol a mappája (a takarításhoz)");

        reset();
        i = detect(pf);
        CHECK(!i.installed && i.incomplete, "csak a mappája van meg az Editor.exe-vel (a régi kód ezt telepítettnek vette): hiányos (%s)", stateName(i));

        // Működő telepítés a szokásos helyen
        regSet(apoKey, L"InstallPath", std_);
        regSet(apoKey, L"ConfigPath", joinPath(std_, L"config"));
        regSet(classKey(0), L"", stdDll);
        regSet(classKey(1), L"", stdDll);
        i = detect(pf);
        CHECK(i.installed && !i.incomplete && i.present(), "kulcs, mappa és bejegyzett osztályok: működő telepítés (%s)", stateName(i));
        CHECK(i.installPath == std_ && i.configPath == joinPath(std_, L"config"), "az útvonalak a kulcsból jönnek");

        // Működő telepítés egyéni helyen, a konfiguráció máshol; a Program Files-ban nincs semmi
        reset();
        regSet(apoKey, L"InstallPath", custom);
        regSet(apoKey, L"ConfigPath", joinPath(tmp, L"egyeni-konfig"));
        regSet(classKey(1), L"", customDll);
        i = detect(pfEmpty);
        CHECK(i.installed && i.installPath == custom && i.configPath == joinPath(tmp, L"egyeni-konfig"),
              "egyéni helyre telepített, működő példány is felismerve, a második osztály bejegyzése is elég (%s)", stateName(i));

        // ConfigPath nélkül az alapértelmezett config mappa
        reset();
        regSet(apoKey, L"InstallPath", custom);
        regSet(classKey(0), L"", customDll);
        i = detect(pfEmpty);
        CHECK(i.installed && i.configPath == joinPath(custom, L"config"), "ConfigPath nélkül a telepítési mappa config almappája");

        // Idézőjeles és környezeti változós DLL-bejegyzés
        SetEnvironmentVariableW(L"AQ_TESZT_APO_MAPPA", custom.c_str());
        regSet(classKey(0), L"", L"\"%AQ_TESZT_APO_MAPPA%\\EqualizerAPO.dll\"");
        i = detect(pfEmpty);
        CHECK(i.installed, "idézőjeles, környezeti változós DLL-bejegyzéssel is működőnek számít (%s)", stateName(i));

        // Hiányos változatok: mindig csak egy feltétel hiányzik
        reset();
        regSet(apoKey, L"InstallPath", custom);
        i = detect(pfEmpty);
        CHECK(!i.installed && i.incomplete && i.installPath == custom, "a kulcs megvan, de egyik osztály sincs bejegyezve: hiányos (%s)", stateName(i));
        regSet(classKey(0), L"", joinPath(custom, L"nincs-ilyen.dll"));
        i = detect(pfEmpty);
        CHECK(!i.installed && i.incomplete, "az osztály be van jegyezve, de a DLL-je nincs meg: hiányos (%s)", stateName(i));
        regSet(classKey(0), L"", custom);
        i = detect(pfEmpty);
        CHECK(!i.installed && i.incomplete, "a bejegyzés mappára mutat, nem fájlra: hiányos (%s)", stateName(i));

        // A kulcs nem létező mappára mutat
        reset();
        regSet(apoKey, L"InstallPath", joinPath(tmp, L"mar-torolt-mappa"));
        regSet(apoKey, L"ConfigPath", joinPath(tmp, L"mar-torolt-mappa\\config"));
        regSet(classKey(0), L"", stdDll);
        i = detect(pfEmpty);
        CHECK(!i.present() && i.installPath.empty() && i.configPath.empty(),
              "a kulcs nem létező mappára mutat, máshol sincs: nincs telepítve, útvonal sincs (%s)", stateName(i));
        i = detect(pf);
        CHECK(!i.installed && i.incomplete && i.installPath == std_ && i.configPath == joinPath(tmp, L"mar-torolt-mappa\\config"),
              "ugyanez, de a szokásos helyen ott a mappa: hiányos, a mappa a szokásos hely (%s)", stateName(i));
        reset();

        // A gép valódi állapota (csak olvasás)
        const EqApoInfo real = detectEqApo();
        std::printf("  [ADAT] ezen a gépen az Equalizer APO: %s (%s)\n", stateName(real),
                    real.installPath.empty() ? "nincs mappa" : narrowUtf8(real.installPath).c_str());
        wchar_t want[32] = {};
        if (GetEnvironmentVariableW(L"AQ_EXPECT_APO", want, 32) > 0) {
            CHECK(narrowUtf8(want) == stateName(real), "a gép valódi állapota a vártnak felel meg (várt: %s)", narrowUtf8(want).c_str());
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] AQ_EXPECT_APO nincs megadva: a valódi állapot csak kiírva, nem ellenőrizve\n");
        }
    }

    // ---------------------------------------------------------------- 3. Equalizer APO config mappa
    std::printf("\n[3] Equalizer APO config mappa: beépülés és visszavonás, hivatkozások mellett\n");
    {
        const std::wstring apoDir = joinPath(tmp, L"apo"), cfgDir = joinPath(apoDir, L"config");
        const std::wstring cfgFile = joinPath(cfgDir, L"config.txt"), incFile = joinPath(cfgDir, L"Aqulify.txt");
        const std::wstring backup = cfgFile + L".aqulify-backup", tmpFile = cfgFile + L".aether-tmp";
        const std::wstring pluginDir = joinPath(apoDir, L"VSTPlugins\\Aqulify"), pluginDll = joinPath(pluginDir, L"Aqulify.dll");
        const std::wstring foreign = joinPath(tmp, L"idegen-cel.txt");
        const std::string foreignText = "idegen tartalom";
        EqApoInfo apo;
        apo.installed = true;
        apo.installPath = apoDir;
        apo.configPath = cfgDir;
        Logger log = [](const std::wstring&) {};
        auto bytesOf = [](const std::wstring& p) {
            std::vector<char> b;
            readFileBytes(p, b);
            return std::string(b.begin(), b.end());
        };
        auto putBytes = [](const std::wstring& p, const std::string& b) { return writeFileBytes(p, b.data(), b.size()); };
        auto fresh = [&] {
            deleteTreeImpl(apoDir, Defer::Never);
            createDirs(cfgDir);
            putBytes(foreign, foreignText);
            g_scheduled.clear();
        };
        auto integrate = [&](bool* unsafe = nullptr) { return integrateEqApo(apo, "dll", 3, log, nullptr, unsafe); };
        auto encode = [](const std::wstring& t, int enc) {
            std::string out;
            if (enc == 2) {
                out = "\xFF\xFE";
                out.append(reinterpret_cast<const char*>(t.data()), t.size() * sizeof(wchar_t));
            } else {
                if (enc == 1) out = "\xEF\xBB\xBF";
                out += narrowUtf8(t);
            }
            return out;
        };
        const std::wstring userText = L"Preamp: -6 dB\r\nInclude: sajat.txt\r\n# megjegyzés: árvíztűrő tükörfúrógép\r\n";
        const std::wstring added = std::wstring(kIncludeComment) + L"\r\n" + kIncludeLine + L"\r\n";
        const std::string plain = encode(userText, 0);

        // a) A három kódolás: a meglévő tartalom megmarad, a visszavonás bájtra az eredetit adja vissza
        const char* encName[] = { "UTF-8", "UTF-8 BOM-mal", "UTF-16" };
        for (int enc = 0; enc < 3; ++enc) {
            fresh();
            const std::string orig = encode(userText, enc);
            putBytes(cfgFile, orig);
            CHECK(integrate() && bytesOf(cfgFile) == encode(userText + added, enc),
                  "%s: a config.txt kódolása és meglévő tartalma megmaradt, a beillesztő sor a végére került", encName[enc]);
            CHECK(bytesOf(backup) == orig, "%s: a biztonsági másolat bájtra az eredeti fájl", encName[enc]);
            CHECK(bytesOf(incFile).find("VSTPlugin: Library") != std::string::npos && bytesOf(pluginDll) == "dll" && !exists(tmpFile),
                  "%s: a beillesztett fájl és a plugin a helyén, ideiglenes fájl nem maradt", encName[enc]);
            const std::string once = bytesOf(cfgFile);
            CHECK(integrate() && bytesOf(cfgFile) == once && bytesOf(backup) == orig,
                  "%s: újrafuttatva nincs dupla sor, és a másolat az eredeti marad", encName[enc]);
            std::vector<std::wstring> left;
            removeEqApoIntegrationIn(apo, log, &left);
            CHECK(left.empty() && bytesOf(cfgFile) == orig && !exists(incFile) && !exists(pluginDir),
                  "%s: visszavonás után a config.txt bájtra az eredeti, a saját fájlok eltűntek", encName[enc]);
        }

        // b) Nincs config.txt: újat ír, másolat nem készül
        fresh();
        CHECK(integrate() && bytesOf(cfgFile) == narrowUtf8(added) && !exists(backup), "hiányzó config.txt: új fájl a beillesztő sorral, másolat nélkül");

        // c) Más program nyitva tartja a config.txt-t: nem írjuk felül (üressel sem)
        fresh();
        putBytes(cfgFile, plain);
        HANDLE lk = lockFile(cfgFile);
        CHECK(lk != INVALID_HANDLE_VALUE && !integrate() && bytesOf(cfgFile) == plain && !exists(tmpFile),
              "olvasásra nyitva tartott config.txt: nem épül be, a fájl változatlan, ideiglenes fájl nem marad");
        if (lk != INVALID_HANDLE_VALUE) CloseHandle(lk);
        fresh();
        putBytes(cfgFile, plain);
        lk = CreateFileW(cfgFile.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        const bool refused = lk != INVALID_HANDLE_VALUE && !integrate();
        if (lk != INVALID_HANDLE_VALUE) CloseHandle(lk);
        CHECK(refused && bytesOf(cfgFile) == plain && !exists(pluginDll),
              "kizárólagosan nyitva tartott config.txt: nem épül be, nem írja felül, a plugint sem másolja be");

        // d) Szimbolikus hivatkozások a config mappában (létrehozásukhoz jog kell, ezért lehet, hogy kimarad)
        const DWORD kFlag = 0x2;   // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
        fresh();
        if (CreateSymbolicLinkW(cfgFile.c_str(), foreign.c_str(), kFlag)) {
            bool unsafe = false;
            CHECK(!integrate(&unsafe) && unsafe, "a config.txt szimbolikus hivatkozás: nem épül be, és jelzi az okát");
            CHECK(bytesOf(foreign) == foreignText && isReparse(cfgFile), "a hivatkozás célja és maga a hivatkozás érintetlen");
            CHECK(!exists(incFile) && !exists(pluginDll) && !exists(backup), "semmit nem írt: se beillesztett fájl, se plugin, se másolat");
            std::vector<std::wstring> left;
            removeEqApoIntegrationIn(apo, log, &left);
            CHECK(left.size() == 1 && left[0].find(cfgFile) != std::wstring::npos && bytesOf(foreign) == foreignText && isReparse(cfgFile),
                  "visszavonáskor is érintetlen, és a helyén maradtak között szerepel");

            fresh();
            putBytes(cfgFile, plain);
            const bool l1 = CreateSymbolicLinkW(incFile.c_str(), foreign.c_str(), kFlag) != 0;
            const bool l2 = CreateSymbolicLinkW(tmpFile.c_str(), foreign.c_str(), kFlag) != 0;
            CHECK(l1 && l2 && integrate(), "az Aqulify.txt és az ideiglenes fájl helyén hivatkozás áll: a beépülés így is sikerül");
            CHECK(bytesOf(foreign) == foreignText, "a hivatkozások céljába nem írt");
            CHECK(!isReparse(incFile) && bytesOf(incFile).find("VSTPlugin: Library") != std::string::npos && !exists(tmpFile) &&
                  bytesOf(cfgFile) == encode(userText + added, 0),
                  "a hivatkozások helyére közönséges fájl került, a config.txt rendben");
            DeleteFileW(incFile.c_str());
            const bool l3 = CreateSymbolicLinkW(incFile.c_str(), foreign.c_str(), kFlag) != 0;
            left.clear();
            removeEqApoIntegrationIn(apo, log, &left);
            CHECK(l3 && left.empty() && !exists(incFile) && bytesOf(foreign) == foreignText && bytesOf(cfgFile) == plain,
                  "visszavonás: az Aqulify.txt helyén álló hivatkozás törlődött, a célja megmaradt");
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] szimbolikus hivatkozás itt nem hozható létre (jog kell hozzá)\n");
        }

        // e) Kemény hivatkozás: a név egy idegen fájl második neve
        fresh();
        putBytes(cfgFile, plain);
        if (CreateHardLinkW(incFile.c_str(), foreign.c_str(), nullptr)) {
            CHECK(integrate() && bytesOf(foreign) == foreignText && bytesOf(incFile).find("VSTPlugin: Library") != std::string::npos,
                  "az Aqulify.txt egy idegen fájl második neve: az idegen fájl tartalma nem változott, a név új fájlt kapott");
            fresh();
            putBytes(foreign, plain);
            bool unsafe = false;
            CHECK(CreateHardLinkW(cfgFile.c_str(), foreign.c_str(), nullptr) && !integrate(&unsafe) && unsafe && bytesOf(foreign) == plain,
                  "a config.txt egy idegen fájl második neve: nem épül be, az idegen fájl változatlan");
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] kemény hivatkozás itt nem hozható létre\n");
        }

        // f) Maga a config mappa csatolási pont egy idegen mappára
        fresh();
        const std::wstring foreignCfg = joinPath(tmp, L"idegen-config");
        const std::wstring foreignCfgFile = joinPath(foreignCfg, L"config.txt"), foreignInc = joinPath(foreignCfg, L"Aqulify.txt");
        createDirs(foreignCfg);
        putBytes(foreignCfgFile, "idegen config\r\n" + narrowUtf8(added));
        putBytes(foreignInc, "nem a mienk");
        RemoveDirectoryW(cfgDir.c_str());
        CHECK(makeJunction(cfgDir, foreignCfg), "a config mappa helyén csatolási pont áll (idegen mappára mutat)");
        bool unsafeDir = false;
        CHECK(!integrate(&unsafeDir) && unsafeDir, "nem épül be, és jelzi az okát");
        std::vector<std::wstring> leftDir;
        removeEqApoIntegrationIn(apo, log, &leftDir);
        CHECK(leftDir.size() == 1 && leftDir[0] == leftBehindText(cfgDir, true), "visszavonáskor megmondja, hogy a mappa nem a várt helyén van");
        CHECK(bytesOf(foreignCfgFile) == "idegen config\r\n" + narrowUtf8(added) && bytesOf(foreignInc) == "nem a mienk" && !exists(pluginDll) &&
              !exists(foreignCfgFile + L".aqulify-backup") && !exists(foreignCfgFile + L".aether-tmp"),
              "az idegen mappában semmi nem változott (a beillesztő sor és az Aqulify.txt is ott maradt), a plugin sem került a helyére");
        RemoveDirectoryW(cfgDir.c_str());   // csak maga a csatolási pont

        // g) ANSI kódlapon mentett config.txt (nem érvényes UTF-8): az ékezetes sorok bájtjai nem változhatnak.
        //    A bájtok a közép-európai kódlap szerinti „Hangszórók (Régi kártya) őű”.
        auto fileId = [](const std::wstring& p) {
            BY_HANDLE_FILE_INFORMATION bi{};
            HANDLE h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) return 0ull;
            GetFileInformationByHandle(h, &bi);
            CloseHandle(h);
            return (static_cast<unsigned long long>(bi.nFileIndexHigh) << 32) | bi.nFileIndexLow;
        };
        const std::string deviceLine = "Device: Hangsz\xF3r\xF3k (R\xE9gi k\xE1rtya) \xF5\xFB\r\n";
        const std::string ansi = deviceLine + "Preamp: -3 dB\r\n";
        const std::string addedBytes = narrowUtf8(added);
        fresh();
        putBytes(cfgFile, ansi);
        CHECK(integrate() && bytesOf(cfgFile) == ansi + addedBytes && bytesOf(backup) == ansi,
              "ANSI-s, ékezetes config.txt: beépülés után az eredeti bájtok változatlanok, a beillesztő sor a végén van");
        const unsigned long long idAnsi = fileId(cfgFile);
        CHECK(integrate() && bytesOf(cfgFile) == ansi + addedBytes && idAnsi != 0 && fileId(cfgFile) == idAnsi,
              "ANSI-s config.txt újrafuttatva: nincs dupla sor, és a fájlt nem írta újra");
        {
            std::vector<std::wstring> left;
            removeEqApoIntegrationIn(apo, log, &left);
            CHECK(left.empty() && bytesOf(cfgFile) == ansi, "ANSI-s config.txt: eltávolítás után bájtra az eredeti (az ékezetes Device: sor is)");
        }
        // kézzel felvett plugin sor ANSI-s fájlban: kikapcsolja, a többi bájt marad
        fresh();
        const std::string manual = "VSTPlugin: Library \"Aqulify\\Aqulify.dll\"\r\n";
        putBytes(cfgFile, ansi + manual);
        CHECK(integrate() &&
                  bytesOf(cfgFile) == ansi + narrowUtf8(L"# (Aqulify telepítő: kikapcsolva, az Aqulify.txt beillesztés helyettesíti) ") + manual + addedBytes,
              "ANSI-s config.txt kézi plugin sorral: a sor kikapcsolva, minden más bájt változatlan");
        // a megjegyzéssorunkat egy szerkesztő a rendszer kódlapjára mentette át: eltávolításkor így is felismerjük
        {
            BOOL lossy = FALSE;
            const std::wstring comment = kIncludeComment;
            char acp[256] = {};
            const int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, comment.data(), static_cast<int>(comment.size()), acp, 255, nullptr, &lossy);
            if (n > 0 && !lossy) {
                fresh();
                putBytes(cfgFile, ansi + std::string(acp, static_cast<size_t>(n)) + "\r\n" + narrowUtf8(kIncludeLine) + "\r\n");
                std::vector<std::wstring> left;
                removeEqApoIntegrationIn(apo, log, &left);
                CHECK(left.empty() && bytesOf(cfgFile) == ansi, "a rendszer kódlapjára átmentett megjegyzéssor is kikerül, a többi bájt marad");
            } else {
                ++g_skip;
                std::printf("  [KIHAGYVA] a megjegyzéssor ezen a gépen nem írható le a rendszer kódlapján (kódlap: %u)\n", GetACP());
            }
        }
        // érvényes UTF-8 fájlnál is: ha nincs változás, a fájlt nem írja újra
        fresh();
        putBytes(cfgFile, plain);
        const bool first = integrate();
        const unsigned long long idPlain = fileId(cfgFile);
        CHECK(first && integrate() && idPlain != 0 && fileId(cfgFile) == idPlain, "UTF-8-as config.txt újrafuttatva: változás nélkül nem írja újra a fájlt");

        // h) A config.txt hivatkozás, de egy korábbi telepítés pluginja bent van: ezt a telepítő külön jelzi
        fresh();
        CHECK(!eqApoPluginPresent(apo), "friss mappában nincs korábbi plugin");
        createDirs(pluginDir);
        putBytes(pluginDll, "regi plugin");
        if (CreateSymbolicLinkW(cfgFile.c_str(), foreign.c_str(), 0x2)) {
            bool unsafe = false;
            CHECK(!integrate(&unsafe) && unsafe && eqApoPluginPresent(apo) && bytesOf(pluginDll) == "regi plugin" && bytesOf(foreign) == foreignText,
                  "hivatkozott config.txt mellett a korábbi plugin a helyén maradt (nem frissült), és ez lekérdezhető");
            DeleteFileW(cfgFile.c_str());
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] szimbolikus hivatkozás itt nem hozható létre\n");
        }

        // i) A config.txt-t más program nyitva tartja, és az újrapróbálásig át is írja: a módosításunk a friss
        //    tartalomra kerül, a közben mentett sor nem vész el. (A várakozás helyén a teszt végzi el az átírást.)
        {
            const auto oldHook = configRetryHook();
            const std::string freshLine = "Preamp: -9 dB\r\n", laterLine = "Preamp: -1 dB\r\n";
            int waits = 0;
            fresh();
            putBytes(cfgFile, plain);
            HANDLE held = lockFile(cfgFile);
            configRetryHook() = [&](int) {
                if (waits++ != 0) return;
                CloseHandle(held);
                putBytes(cfgFile, plain + freshLine);
            };
            CHECK(held != INVALID_HANDLE_VALUE && integrate() && waits == 1 && bytesOf(cfgFile) == plain + freshLine + addedBytes,
                  "beépülés közben átírt config.txt: a frissen mentett sor megmaradt, a beillesztő sor a friss tartalom végére került");
            waits = 0;
            held = lockFile(cfgFile);
            configRetryHook() = [&](int) {
                if (waits++ != 0) return;
                CloseHandle(held);
                putBytes(cfgFile, plain + freshLine + addedBytes + laterLine);
            };
            std::vector<std::wstring> left;
            removeEqApoIntegrationIn(apo, log, &left);
            CHECK(held != INVALID_HANDLE_VALUE && left.empty() && waits == 1 && bytesOf(cfgFile) == plain + freshLine + laterLine,
                  "eltávolítás közben átírt config.txt: a frissen mentett sor megmaradt, csak a saját sorok kerültek ki");
            // végig nyitva tartott fájl: véges számú próbálkozás után feladja, és nem ír bele
            fresh();
            putBytes(cfgFile, plain);
            waits = 0;
            configRetryHook() = [&](int) { ++waits; };
            HANDLE never = lockFile(cfgFile);
            CHECK(!integrate() && waits == 4 && bytesOf(cfgFile) == plain && !exists(tmpFile),
                  "végig nyitva tartott config.txt: négy újrapróbálás után feladja, a fájl változatlan");
            if (never != INVALID_HANDLE_VALUE) CloseHandle(never);
            configRetryHook() = oldHook;
        }
        CHECK(g_scheduled.empty(), "a config mappa műveletei semmit nem jegyeztek be az újraindításkori listára");

        deleteTreeImpl(apoDir, Defer::Never);
        deleteTreeImpl(foreignCfg, Defer::Never);
        DeleteFileW(foreign.c_str());
    }

    // ---------------------------------------------------------------- 4. eltávolítás: csak a saját fájlok
    std::printf("\n[4] Eltávolítás: a telepítési mappából csak a saját fájlok törlődnek\n");
    {
        const std::vector<std::wstring> own = { L"Uninstall.exe", L"Aqulify.exe", L"plugin\\Aqulify.dll", L"gui\\gui5\\app.js",
                                                L"gui\\gui_i18n.js", L"OLVASS_EL.md", L"gui\\gui_player.js" };
        auto put = [](const std::wstring& dir, const wchar_t* rel, const char* text = "x") {
            const std::wstring p = joinPath(dir, rel);
            createDirs(parentDir(p));
            return writeText(p, text);
        };
        auto installInto = [&](const std::wstring& dir) {
            for (const auto& f : own) put(dir, f.c_str());
        };
        const std::wstring outside = joinPath(tmp, L"kint");
        createDirs(outside);
        writeText(joinPath(outside, L"fontos.txt"), "kint marad");

        // a) Saját mappába telepítve (mint a D:\Zene): a felhasználó fájljai megmaradnak
        const std::wstring music = joinPath(tmp, L"Zene");
        installInto(music);
        put(music, L"Aqulify.exe.old-123456");            // a telepítő félretett régi példánya: saját
        put(music, L"plugin\\Aqulify.dll.del-99");        // törlésre váró saját fájl
        put(music, L"kedvenc.flac", "zene");
        put(music, L"Albumok\\elso\\01.flac", "zene");
        put(music, L"gui\\jegyzet.txt", "jegyzet");
        put(music, L"Aqulify.exe.old-regi", "nem maradvány");   // nem a telepítő névmintája: idegen
        createDirs(joinPath(music, L"Uninstall.exe.d"));
        const bool trap = makeJunction(joinPath(music, L"plugin-masolat"), outside);
        SetFileAttributesW(joinPath(music, L"OLVASS_EL.md").c_str(), FILE_ATTRIBUTE_READONLY);
        g_scheduled.clear();
        OwnRemoval r = removeOwnFiles(music, own);
        CHECK(trap && !r.gone && r.foreignLeft && !r.ownLeft && !r.misplaced, "idegen fájlok mellett a mappa megmarad, és ezt jelzi");
        bool ownGone = !exists(joinPath(music, L"Aqulify.exe.old-123456")) && !exists(joinPath(music, L"plugin\\Aqulify.dll.del-99"));
        for (const auto& f : own) ownGone = ownGone && !exists(joinPath(music, f));
        CHECK(ownGone, "a telepítő minden saját fájlja törlődött (az írásvédett, a régi verzióé és a félretett maradvány is)");
        CHECK(!exists(joinPath(music, L"plugin")) && !exists(joinPath(music, L"gui\\gui5")), "a kiürült saját almappák törlődtek");
        CHECK(readText(joinPath(music, L"kedvenc.flac")) == "zene" && readText(joinPath(music, L"Albumok\\elso\\01.flac")) == "zene" &&
              readText(joinPath(music, L"gui\\jegyzet.txt")) == "jegyzet" && readText(joinPath(music, L"Aqulify.exe.old-regi")) == "nem maradvány" &&
              exists(joinPath(music, L"Uninstall.exe.d")),
              "a felhasználó fájljai és mappái érintetlenek (a saját almappában lévő idegen fájl is)");
        CHECK(isReparse(joinPath(music, L"plugin-masolat")) && readText(joinPath(outside, L"fontos.txt")) == "kint marad",
              "a mappában lévő hivatkozáshoz és a céljához nem nyúlt");
        CHECK(g_scheduled.empty(), "semmi nem került az újraindításkori listára");
        RemoveDirectoryW(joinPath(music, L"plugin-masolat").c_str());

        // b) Csak a saját fájlok vannak benne (más kis- és nagybetűvel a lemezen): a mappa is eltűnik
        const std::wstring clean = joinPath(tmp, L"CsakAqulify");
        installInto(clean);
        MoveFileW(joinPath(clean, L"Aqulify.exe").c_str(), joinPath(clean, L"AQULIFY.EXE").c_str());
        r = removeOwnFiles(clean, own);
        CHECK(r.gone && !r.foreignLeft && !r.ownLeft && !exists(clean), "csak saját fájlokkal a telepítési mappa is törlődik");
        r = removeOwnFiles(clean, own);
        CHECK(r.gone && !r.foreignLeft && !r.ownLeft && !r.misplaced, "hiányzó telepítési mappa: nincs teendő");

        // c) Használatban lévő saját fájl
        const std::wstring busy = joinPath(tmp, L"Foglalt");
        installInto(busy);
        HANDLE lk = lockFile(joinPath(busy, L"gui\\gui5\\app.js"));
        g_scheduled.clear();
        r = removeOwnFiles(busy, own);
        CHECK(lk != INVALID_HANDLE_VALUE && !r.gone && r.ownLeft && !r.foreignLeft && g_scheduled.empty() && exists(joinPath(busy, L"gui\\gui5\\app.js")) &&
              !exists(joinPath(busy, L"Aqulify.exe")),
              "írható helyen a használatban lévő saját fájl a mappáival a helyén marad, bejegyzés nélkül; a többi törlődik");
        r = removeOwnFiles(busy, own, Defer::Always);
        const int iFile = scheduledIndex(joinPath(busy, L"gui\\gui5\\app.js")), iSub = scheduledIndex(joinPath(busy, L"gui\\gui5")),
                  iGui = scheduledIndex(joinPath(busy, L"gui")), iRoot = scheduledIndex(busy);
        CHECK(r.gone && !r.ownLeft && iFile >= 0 && iSub > iFile && iGui > iSub && iRoot > iGui && g_scheduled.size() == 4,
              "védett helyként kezelve a fájl és a mappái ütemezve, a fájl utáni sorrendben (%zu bejegyzés)", g_scheduled.size());
        if (lk != INVALID_HANDLE_VALUE) CloseHandle(lk);
        g_scheduled.clear();
        r = removeOwnFiles(busy, own);
        CHECK(r.gone && !exists(busy), "a zárolás megszűnése után a mappa rendesen törlődik");

        // d) A telepítési mappa nem a várt helyén van (az útvonal egyik mappája hivatkozás), vagy maga hivatkozás
        const std::wstring realHome = joinPath(tmp, L"valodi-otthon"), realInst = joinPath(realHome, L"Aqulify");
        installInto(realInst);
        const std::wstring gate = joinPath(tmp, L"atjaro-otthon"), linkInst = joinPath(tmp, L"Aqulify-hivatkozas");
        const bool gates = makeJunction(gate, realHome) && makeJunction(linkInst, realInst);
        r = removeOwnFiles(joinPath(gate, L"Aqulify"), own, Defer::Always);
        const OwnRemoval r2 = removeOwnFiles(linkInst, own, Defer::Always);
        bool intact = true;
        for (const auto& f : own) intact = intact && exists(joinPath(realInst, f));
        CHECK(gates && r.misplaced && !r.gone && r2.misplaced && !r2.gone && intact && isReparse(linkInst) && g_scheduled.empty(),
              "hivatkozáson át elért telepítési mappához nem nyúl, nem ütemez, és jelzi");
        RemoveDirectoryW(gate.c_str());
        RemoveDirectoryW(linkInst.c_str());
        r = removeOwnFiles(realInst, own);
        CHECK(r.gone && !exists(realInst), "a valódi útvonalán ugyanez a mappa rendesen törlődik");

        CHECK(stripAsideSuffix(L"a.dll.old-12") == L"a.dll" && stripAsideSuffix(L"a.dll.del-7") == L"a.dll" && stripAsideSuffix(L"a.dll.old-") == L"a.dll.old-" &&
              stripAsideSuffix(L"a.dll.old-1x") == L"a.dll.old-1x" && stripAsideSuffix(L".old-1") == L".old-1" && stripAsideSuffix(L"a.dll") == L"a.dll",
              "a telepítő maradványának névmintája: csak a „.old-<szám>” és a „.del-<szám>” végződés");
        deleteTreeImpl(music, Defer::Never);
        deleteTreeImpl(realHome, Defer::Never);
        deleteTreeImpl(outside, Defer::Never);
        g_scheduled.clear();
    }

    // ---------------------------------------------------------------- 4a. félbemaradt telepítések munkamappái
    {
        std::printf("\nFélbemaradt telepítések munkamappái\n");
        const std::wstring base = joinPath(tmp, L"munkamappak"), outside = joinPath(tmp, L"munkamappak-kint"), prefix = fetch::kWorkDirPrefix;
        createDirs(base);
        createDirs(outside);
        writeText(joinPath(outside, L"fontos.txt"), "kint marad");
        const auto name = [&](wchar_t c) { return prefix + std::wstring(32, c); };
        const auto age = [](const std::wstring& p, uint64_t hours) {   // a létrehozás és az utolsó módosítás ideje is
            FILETIME t{};
            GetSystemTimeAsFileTime(&t);
            const uint64_t v = ((static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) - hours * 36000000000ull;
            t = { static_cast<DWORD>(v), static_cast<DWORD>(v >> 32) };
            const HANDLE h = CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            const bool ok = h != INVALID_HANDLE_VALUE && SetFileTime(h, &t, nullptr, &t);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            return ok;
        };
        const auto make = [&](const std::wstring& n, uint64_t hours) {
            const std::wstring d = joinPath(base, n);
            createDirs(joinPath(d, L"csomag"));
            writeText(joinPath(d, L"video.zip"), "félkész");
            writeText(joinPath(d, L"csomag\\a.dll"), "x");
            CHECK(age(d, hours), "%s: %llu órás próbamappa", narrowUtf8(n.substr(0, prefix.size() + 1)).c_str(), static_cast<unsigned long long>(hours));
            return d;
        };
        bool (*const mine)(const std::wstring&) = [](const std::wstring&) { return true; };
        bool (*const foreign)(const std::wstring&) = [](const std::wstring&) { return false; };

        const std::wstring stale = make(name(L'a'), 25), fresh = make(name(L'b'), 23);
        const std::wstring shortName = make(prefix + std::wstring(31, L'c'), 100), badName = make(prefix + std::wstring(31, L'c') + L"g", 100), upper = make(prefix + std::wstring(32, L'C'), 100),
                           other = make(L"Aqulify", 100);
        const std::wstring inner = make(name(L'd'), 100);
        const bool in = makeJunction(joinPath(inner, L"hivatkozas"), outside) && age(inner, 100);
        const std::wstring link = joinPath(base, name(L'e'));
        const bool top = makeJunction(link, outside) && age(link, 100);
        writeText(joinPath(base, name(L'f')), "ez fájl");
        CHECK(age(joinPath(base, name(L'f')), 100) && in && top, "hivatkozások és egy azonos nevű fájl");

        CHECK(removeStaleWorkDirs(base, foreign) == 0 && exists(stale) && exists(inner), "nem rendszergazdai mappa: a helyén marad");
        g_scheduled.clear();
        CHECK(removeStaleWorkDirs(base, mine) == 2 && !exists(stale) && !exists(inner), "a két régi munkamappa törlődik, a benne lévő hivatkozással együtt");
        CHECK(exists(joinPath(fresh, L"video.zip")), "a 23 órás (akár éppen futó telepítőé) megmarad");
        CHECK(exists(shortName) && exists(badName) && exists(upper) && exists(other) && exists(joinPath(base, name(L'f'))), "más nevű mappához és azonos nevű fájlhoz nem nyúl");
        CHECK(isReparse(link) && readText(joinPath(outside, L"fontos.txt")) == "kint marad", "hivatkozás a mappa helyén: marad, és egyik hivatkozás célja sem sérül");

        const std::wstring busy = make(name(L'1'), 100), after = make(name(L'2'), 100);
        HANDLE lk = lockFile(joinPath(busy, L"video.zip"));
        CHECK(age(busy, 100) && lk != INVALID_HANDLE_VALUE && removeStaleWorkDirs(base, mine) == 1 && exists(joinPath(busy, L"video.zip")) && !exists(after) && g_scheduled.empty(),
              "használatban lévő mappa: a helyén marad, a többi törlődik, újraindításkori bejegyzés nincs");
        if (lk != INVALID_HANDLE_VALUE) CloseHandle(lk);
        CHECK(removeStaleWorkDirs(joinPath(tmp, L"nincs-ilyen")) == 0 && removeStaleWorkDirs(L"") == 0, "hiányzó vagy ismeretlen hely: nincs teendő");

        // Az éles szabállyal: átlagos jogú program által létrehozott, jó nevű mappa marad; a valódi munkamappa törlődik
        const std::wstring planted = make(name(L'3'), 100);
        CHECK(removeStaleWorkDirs(base) == 0 && exists(planted), "éles szabály: a nem védett, de jó nevű mappa marad");
        fetch::WorkDir work;
        if (work.createIn(base)) {
            const std::wstring real = work.path();
            writeText(work.file(L"video.zip"), "félkész");
            CHECK(removeStaleWorkDirs(base) == 0 && exists(real), "éles szabály: a friss, valódi munkamappa marad");
            CHECK(age(real, 25) && removeStaleWorkDirs(base) == 1 && !exists(real) && exists(planted), "éles szabály: a régi, valódi munkamappa törlődik");
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] valódi védett munkamappa itt nem hozható létre (rendszergazdai jog kell)\n");
        }
        RemoveDirectoryW(link.c_str());
        deleteTreeImpl(base, Defer::Never);
        deleteTreeImpl(outside, Defer::Never);
        g_scheduled.clear();
    }

    // ---------------------------------------------------------------- 4a2. csendes telepítés: a /D= kapcsoló
    {
        std::printf("\nCsendes telepítés: a /D= mappája\n");
        const std::wstring def = L"C:\\Program Files\\Aqulify";
        const auto dir = [&](const wchar_t* tail) { return silentInstallDir(std::wstring(L"\"C:\\le toltve\\Aqulify-Setup.exe\" /S /NOAPO") + tail, def); };
        CHECK(dir(L"") == def, "kapcsoló nélkül az alapértelmezett mappa");
        const std::wstring want = L"D:\\Zene programok\\Aqulify";
        for (const wchar_t* t : { L" /D=D:\\Zene programok\\Aqulify", L" /D=D:\\Zene programok\\Aqulify ", L" /D=D:\\Zene programok\\Aqulify\\ \t ", L" /D=\"D:\\Zene programok\\Aqulify\"",
                                 L" /D=\"D:\\Zene programok\\Aqulify\\\" ", L" \"/D=D:\\Zene programok\\Aqulify\"", L" \"/D=D:\\Zene programok\\Aqulify \" " })
            CHECK(dir(t) == want, "a mappa: [%s]", narrowUtf8(t).c_str());
        CHECK(dir(L" /D=C:/Aqulify") == L"C:/Aqulify" && dir(L" /D=\\\\gep\\megosztas\\Aqulify") == L"\\\\gep\\megosztas\\Aqulify", "perjellel írt és hálózati út: változatlan");
        for (const wchar_t* t : { L" /D=", L" /D= ", L" /D=\"\"", L" /D=\"", L" /D=D:", L" /D=D:\\", L" /D=Aqulify", L" /D=\\Aqulify", L" /D=..\\Aqulify", L" /D=\"D:\\Aqulify", L" /D=D:\\Aqulify\"",
                                 L" /D=D:\\Aqu|lify", L" /D=D:\\Aqulify /LAUNCH", L" /D=D:\\a:b" })
            CHECK(dir(t).empty(), "használhatatlan, nem telepít máshová: [%s]", narrowUtf8(t).c_str());
    }

    // ---------------------------------------------------------------- 4b. eltávolítás: a mentett beállítások
    {
        std::printf("\nEltávolítás: a mentett beállítások (a gép valódi adatmappáihoz nem nyúl)\n");
        const std::wstring home = joinPath(tmp, L"adatok");
        const std::vector<std::wstring> parents = { joinPath(home, L"ProgramData"), joinPath(home, L"Local"), L"", joinPath(home, L"Roaming") };
        const std::wstring roam = parents[3], ours = joinPath(roam, L"Aqulify"), other = joinPath(roam, L"Aqulify Remote"),
                           music = joinPath(home, L"Zene"), browser = joinPath(roam, L"AqulifyGui.exe"), profile = joinPath(browser, L"EBWebView\\Default"),
                           nearby = joinPath(roam, L"AqulifyGui.exe.regi");
        for (const auto& d : { joinPath(parents[0], L"Aqulify"), joinPath(parents[1], L"Aqulify"), joinPath(ours, L"measurements"), other, music, profile, nearby }) createDirs(d);
        writeText(joinPath(profile, L"Preferences"), "{}");
        writeText(joinPath(nearby, L"idegen.txt"), "idegen");
        writeText(joinPath(parents[0], L"Aqulify\\params.bin"), "x");
        writeText(joinPath(ours, L"presets.json"), "{}");
        writeText(joinPath(ours, L"measurements\\1.json"), "{}");
        writeText(joinPath(other, L"idegen.txt"), "idegen");
        writeText(joinPath(music, L"szam.flac"), "zene");
        const bool link = makeJunction(joinPath(ours, L"zene-hivatkozas"), music) && makeJunction(joinPath(browser, L"zene-hivatkozas"), music);
        const std::vector<std::wstring> dirs = savedDataDirs(RunningAs::SignedInUser, parents[0], parents[1], roam);

        // Ugyanaz a két lépés, mint az eltávolítóban: kérdés, majd csak igen esetén törlés
        int asked = 0;
        auto uninstall = [&](bool silent, int answer) {
            return savedDataRemovalWanted(silent, [&] { ++asked; return answer; }) ? removeSavedData(dirs) : std::vector<std::wstring>{};
        };
        auto intact = [&] {
            return exists(joinPath(parents[0], L"Aqulify\\params.bin")) && exists(joinPath(parents[1], L"Aqulify")) &&
                   exists(joinPath(ours, L"presets.json")) && exists(joinPath(ours, L"measurements\\1.json")) && exists(joinPath(profile, L"Preferences"));
        };
        uninstall(true, IDYES);
        CHECK(asked == 0 && intact(), "csendes eltávolítás: nem kérdez, és minden beállítás megmarad");
        uninstall(false, IDNO);
        CHECK(asked == 1 && intact(), "„Nem” válasznál minden beállítás megmarad");
        uninstall(false, IDCANCEL);
        CHECK(intact(), "ami nem „Igen”, attól sem töröl");
        std::vector<std::wstring> left = uninstall(false, IDYES);
        CHECK(left.empty() && !exists(ours) && !exists(joinPath(parents[0], L"Aqulify")) && !exists(joinPath(parents[1], L"Aqulify")) && !exists(browser),
              "„Igen” válasznál mindhárom adatmappa törlődik, és a böngészőé is");
        CHECK(readText(joinPath(nearby, L"idegen.txt")) == "idegen" && readText(joinPath(other, L"idegen.txt")) == "idegen" && exists(parents[0]) && exists(parents[1]), "a mellettük lévő idegen mappa és a szülőmappák megmaradnak");
        CHECK(link && readText(joinPath(music, L"szam.flac")) == "zene", "a mappából kifelé mutató hivatkozást nem követi: a zenefájl megmarad");
        CHECK(uninstall(false, IDYES).empty(), "hiányzó adatmappák: nincs teendő");

        // Ha maga az adatmappa hivatkozás, csak a hivatkozás tűnik el; ha a szülője az, nem töröl, és ezt meg is mondja
        const bool swapped = makeJunction(ours, music);
        left = uninstall(false, IDYES);
        CHECK(swapped && left.empty() && !exists(ours) && readText(joinPath(music, L"szam.flac")) == "zene",
              "hivatkozásra cserélt adatmappa: csak a hivatkozás törlődik, a célja nem");
        const bool swappedBrowser = makeJunction(browser, music);
        left = uninstall(false, IDYES);
        CHECK(swappedBrowser && left.empty() && !exists(browser) && readText(joinPath(music, L"szam.flac")) == "zene",
              "hivatkozásra cserélt böngészőmappa: ugyanígy");

        // A böngésző segédfolyamatai az ablak után is foghatják a fájljaikat: rövid várakozás, utána őszinte jelzés
        auto hold = [&] {
            createDirs(profile);
            writeText(joinPath(profile, L"Cookies"), "x");
            return CreateFileW(joinPath(profile, L"Cookies").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        };
        HANDLE held = hold();
        left = removeSavedData(dirs, 200);
        CHECK(held != INVALID_HANDLE_VALUE && left.size() == 1 && left[0] == leftBehindText(browser, false) && exists(joinPath(profile, L"Cookies")),
              "végig használatban lévő böngészőfájl: a mappa marad, és megnevezi");
        CloseHandle(held);
        held = hold();
        std::thread letGo([held] { Sleep(400); CloseHandle(held); });
        left = removeSavedData(dirs, 30000);
        letGo.join();
        CHECK(left.empty() && !exists(browser), "közben elengedett böngészőfájl: a mappa törlődik");
        const std::wstring gate = joinPath(home, L"Atjaro");
        createDirs(ours);
        writeText(joinPath(ours, L"presets.json"), "{}");
        const bool gated = makeJunction(gate, roam);
        left = removeSavedData(savedDataDirs(RunningAs::SignedInUser, L"", L"", gate));
        CHECK(gated && left.size() == 1 && left[0] == leftBehindText(joinPath(gate, L"Aqulify"), true) && exists(joinPath(ours, L"presets.json")),
              "hivatkozáson át elért szülőmappa: nem töröl, és megnevezi a helyén maradt mappát");
        RemoveDirectoryW(gate.c_str());

        // Kinek a fiókjával futunk: azonos, eltérő, ismeretlen. A valódi mappáknak csak a listája készül el, törlés nélkül.
        const std::vector<BYTE> me = processUserSid(GetCurrentProcess());
        std::vector<BYTE> sys(SECURITY_MAX_SID_SIZE);
        DWORD sysLen = SECURITY_MAX_SID_SIZE;
        const bool haveSys = CreateWellKnownSid(WinLocalSystemSid, nullptr, sys.data(), &sysLen) != 0;
        CHECK(!me.empty() && compareUsers(me, me) == RunningAs::SignedInUser, "azonos fiók: a bejelentkezett felhasználó");
        CHECK(haveSys && compareUsers(me, sys) == RunningAs::OtherUser && compareUsers(sys, me) == RunningAs::OtherUser, "eltérő fiók: másik felhasználó");
        CHECK(compareUsers(me, {}) == RunningAs::Unknown && compareUsers({}, me) == RunningAs::Unknown && compareUsers({}, {}) == RunningAs::Unknown &&
              processUserSid(nullptr).empty() && runningAs(nullptr) == RunningAs::Unknown, "hiányzó azonosító vagy asztal: ismeretlen");
        HWND own = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
        CHECK(own && runningAs(own) == RunningAs::SignedInUser, "az ablak folyamatából olvasva is azonos");
        if (own) DestroyWindow(own);
        const std::wstring realLocal = knownFolder(FOLDERID_LocalAppData), realRoam = knownFolder(FOLDERID_RoamingAppData);
        const std::vector<std::wstring> mine = savedDataDirs(RunningAs::SignedInUser);
        CHECK(!realLocal.empty() && !realRoam.empty() && mine == std::vector<std::wstring>({ joinPath(knownFolder(FOLDERID_ProgramData), L"Aqulify"), joinPath(realLocal, L"Aqulify"),
                                                                                              joinPath(realRoam, L"Aqulify"), joinPath(realRoam, L"AqulifyGui.exe") }),
              "azonos fióknál a felhasználó mappái is törölhetők: pontosan ez a négy mappa");
        // Az ablak ugyanebből a függvényből kapja a helyet: a rendes mappa a listán van, a tartalék az egyik listázott mappán belül
        CHECK(ee_analyzer::win::browserDataDir(false, realRoam, realLocal) == mine[3] && ee_analyzer::win::browserDataDir(true, realRoam, realLocal) == mine[1] + L"\\WebView2-uj",
              "az ablak mindkét böngészőmappáját eléri a törlés");
        CHECK(savedDataDirs(RunningAs::SignedInUser, L"", L"", L"").empty() && savedDataDirs(RunningAs::SignedInUser, L"", realLocal, L"").size() == 1 &&
              ee_analyzer::win::browserDataDir(false, L"", realLocal).empty() && ee_analyzer::win::browserDataDir(true, realRoam, L"").empty(),
              "ismeretlen szülőmappából nem lesz törlendő út");
        for (const RunningAs who : { RunningAs::OtherUser, RunningAs::Unknown }) {
            const std::vector<std::wstring> common = savedDataDirs(who);
            CHECK(common.size() == 1 && common[0] == joinPath(knownFolder(FOLDERID_ProgramData), L"Aqulify"), "%s fióknál csak a ProgramData törölhető",
                  who == RunningAs::OtherUser ? "eltérő" : "ismeretlen");
        }
        deleteTreeImpl(home, Defer::Never);
        g_scheduled.clear();
    }

    // ---------------------------------------------------------------- 5. régi program: beállítások és telepítési mappa
    std::printf("\n[5] Régi program: a beállítások átvétele és a régi telepítési mappa\n");
    {
        const std::wstring oldData = joinPath(tmp, L"regi-adat"), newData = joinPath(tmp, L"uj-adat");
        const std::wstring secret = joinPath(tmp, L"titok.bin"), elsewhere = joinPath(tmp, L"masik-hely");
        std::vector<std::wstring> lines;
        Logger log = [&](const std::wstring& s) { lines.push_back(s); };
        auto mentions = [&](const std::wstring& what) {
            return std::any_of(lines.begin(), lines.end(), [&](const std::wstring& l) { return l.find(what) != std::wstring::npos; });
        };
        auto reset = [&] {
            for (const auto& d : { oldData, newData, elsewhere }) {
                RemoveDirectoryW(d.c_str());   // ha csatolási pont, csak az tűnik el
                deleteTreeImpl(d, Defer::Never);
                createDirs(d);
            }
            writeText(secret, "titkos");
            lines.clear();
            g_scheduled.clear();
        };
        auto take = [&] { return takeOverSettings(oldData, newData, { L"params.bin", L"ir.bin" }, log); };
        const std::wstring oldParams = joinPath(oldData, L"params.bin"), newParams = joinPath(newData, L"params.bin");

        // a) rendes átvétel; a meglévő sajátot nem írja felül
        reset();
        writeFileBytes(oldParams, "P\0\x01\xFF", 4);
        writeText(joinPath(oldData, L"ir.bin"), "IR");
        std::vector<char> got;
        CHECK(take() == 2 && readFileBytes(newParams, got) && got == std::vector<char>({ 'P', '\0', '\x01', '\xFF' }) &&
                  readText(joinPath(newData, L"ir.bin")) == "IR" && exists(oldParams),
              "a régi params.bin és ir.bin bájtra azonosan átkerült, a forrás megmaradt");
        reset();
        writeText(oldParams, "regi");
        writeText(newParams, "sajat");
        CHECK(take() == 0 && readText(newParams) == "sajat", "ha az Aqulify-nak már van sajátja, nem írja felül");

        // b) idegen params.bin: hivatkozás egy titkos fájlra – nem másolja ki
        reset();
        if (CreateSymbolicLinkW(oldParams.c_str(), secret.c_str(), 0x2)) {
            CHECK(take() == 0 && !exists(newParams) && mentions(oldParams), "szimbolikus hivatkozás a params.bin helyén: nem veszi át, és a napló megnevezi");
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] szimbolikus hivatkozás itt nem hozható létre\n");
        }
        reset();
        if (CreateHardLinkW(oldParams.c_str(), secret.c_str(), nullptr)) {
            CHECK(take() == 0 && !exists(newParams) && mentions(oldParams), "idegen fájl második neve a params.bin helyén: nem veszi át");
            DeleteFileW(oldParams.c_str());
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] kemény hivatkozás itt nem hozható létre\n");
        }

        // c) hivatkozott célmappa: nem ír a hivatkozás céljába
        reset();
        writeText(oldParams, "regi");
        RemoveDirectoryW(newData.c_str());
        CHECK(makeJunction(newData, elsewhere) && take() == 0 && !exists(joinPath(elsewhere, L"params.bin")) && mentions(newData),
              "a célmappa csatolási pont: semmi nem került a hivatkozás céljába, és a napló megnevezi");
        RemoveDirectoryW(newData.c_str());
        // a célban a néven hivatkozás áll: nem ír bele
        reset();
        writeText(oldParams, "regi");
        if (CreateSymbolicLinkW(newParams.c_str(), secret.c_str(), 0x2)) {
            CHECK(take() == 0 && readText(secret) == "titkos" && isReparse(newParams), "a célban hivatkozás áll a néven: a célfájl érintetlen");
            DeleteFileW(newParams.c_str());
        }
        // a forrásmappa csatolási pont: nem olvas a hivatkozás céljából
        reset();
        writeText(joinPath(elsewhere, L"params.bin"), "mashonnan");
        RemoveDirectoryW(oldData.c_str());
        CHECK(makeJunction(oldData, elsewhere) && take() == 0 && !exists(newParams) && mentions(oldData),
              "a forrásmappa csatolási pont: nem vesz át semmit a hivatkozás céljából");
        RemoveDirectoryW(oldData.c_str());

        // c2) ha az átvétel elmarad, a régi adatmappa megmarad; ha az Aqulify-nak már van sajátja, az nem hiba
        reset();
        writeText(oldParams, "regi");
        HANDLE busy = CreateFileW(oldParams.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(busy != INVALID_HANDLE_VALUE && !migrateLegacyData(oldData, newData, log) && exists(oldParams) && !exists(newParams) && mentions(oldData),
              "zárolt régi params.bin: nem vehető át, ezért a régi adatmappa megmarad, és a napló megnevezi");
        if (busy != INVALID_HANDLE_VALUE) CloseHandle(busy);
        lines.clear();
        CHECK(migrateLegacyData(oldData, newData, log) && readText(newParams) == "regi" && !exists(oldData) && !mentions(oldData),
              "a zárolás után újra: a beállítás átkerül, és a régi adatmappa eltűnik");
        reset();
        writeText(oldParams, "regi");
        writeText(newParams, "sajat");
        CHECK(migrateLegacyData(oldData, newData, log) && readText(newParams) == "sajat" && !exists(oldData),
              "ha az Aqulify-nak már van sajátja: ez nem hiba, a régi adatmappa törlődik");
        reset();
        if (CreateHardLinkW(oldParams.c_str(), secret.c_str(), nullptr)) {
            CHECK(!migrateLegacyData(oldData, newData, log) && exists(oldParams) && !exists(newParams) && readText(secret) == "titkos",
                  "elutasított (idegen fájlra mutató) params.bin: a régi adatmappa megmarad");
            DeleteFileW(oldParams.c_str());
        }
        reset();
        writeText(oldParams, "regi");
        RemoveDirectoryW(newData.c_str());
        CHECK(makeJunction(newData, elsewhere) && !migrateLegacyData(oldData, newData, log) && exists(oldParams),
              "hivatkozott célmappa: nincs átvétel, a régi adatmappa megmarad");
        RemoveDirectoryW(newData.c_str());
        reset();
        CHECK(migrateLegacyData(oldData, newData, log) && !exists(oldData) && lines.empty(), "üres régi adatmappa: nincs mit átvenni, a mappa törlődik");
        CHECK(g_scheduled.empty(), "az átvétel semmit nem jegyzett be az újraindításkori listára");

        // d) régi telepítési mappa egyéni helyen: az idegen fájlok megmaradnak
        const std::wstring oldName = std::wstring(L"Aether") + L"Audio";
        const std::wstring custom = joinPath(tmp, L"Zene-regi"), onlyOld = joinPath(tmp, L"csak-regi");
        auto put = [](const std::wstring& dir, const std::wstring& rel) {
            const std::wstring p = joinPath(dir, rel);
            createDirs(parentDir(p));
            return writeText(p, "x");
        };
        for (const auto& f : legacyOwnFiles(oldName)) {
            put(custom, f);
            put(onlyOld, f);
        }
        put(custom, L"dal.flac");
        put(custom, L"album\\01.flac");
        put(custom, L"gui\\sajat.css");
        lines.clear();
        OwnRemoval rm = removeLegacyInstallDir(custom, oldName, log);
        CHECK(rm.foreignLeft && !rm.gone && exists(joinPath(custom, L"dal.flac")) && exists(joinPath(custom, L"album\\01.flac")) &&
                  exists(joinPath(custom, L"gui\\sajat.css")),
              "régi egyéni mappa: az idegen fájlok és mappák megmaradtak");
        CHECK(!exists(joinPath(custom, oldName + L".exe")) && !exists(joinPath(custom, L"Uninstall.exe")) && !exists(joinPath(custom, L"plugin")) &&
                  !exists(joinPath(custom, L"gui\\three.min.js")) && !exists(joinPath(custom, L"OLVASS_EL.md")),
              "a régi program saját fájljai és a kiürült almappája eltűntek");
        CHECK(mentions(custom), "a napló megnevezi a megmaradt mappát");
        lines.clear();
        rm = removeLegacyInstallDir(onlyOld, oldName, log);
        CHECK(rm.gone && !rm.foreignLeft && !exists(onlyOld) && lines.empty(), "csak a régi program fájljait tartalmazó mappa teljesen eltűnik, üzenet nélkül");
        CHECK(g_scheduled.empty(), "a régi mappa takarítása semmit nem jegyzett be az újraindításkori listára");

        for (const auto& d : { oldData, newData, elsewhere, custom }) deleteTreeImpl(d, Defer::Never);
        DeleteFileW(secret.c_str());
        g_scheduled.clear();
    }

    // ---------------------------------------------------------------- a hangszolgáltatás újraindítása (K34)
    std::printf("\n[K34a] Hangszolgáltatás: újraindítás a futó függő szolgáltatásokkal\n");
    {
        const std::wstring rtk = L"RtkAudioUniversalService";
        std::wstring line;
        auto log = [&](const std::wstring& l) { line = l; };
        auto running = [](FakeScm& f, const std::wstring& n) { f.tick(); return f.find(n)->state == SERVICE_RUNNING; };
        {
            FakeScm f = realtekPc();
            f.deps.clear();
            CHECK(restartAudioService(log, f.ops()) && f.log() == L"stop Audiosrv, start Audiosrv" && f.hosts == std::vector<DWORD>{ 200 },
                  "nincs függő: csak az Audiosrv áll le és indul el (%s)", narrowUtf8(f.log()).c_str());
        }
        {
            FakeScm f = realtekPc();
            const bool ok = restartAudioService(log, f.ops());
            CHECK(ok && f.log() == L"stop " + rtk + L", stop Audiosrv, start Audiosrv, start " + rtk,
                  "egy futó függő: előbb ő áll le, a végén ő indul vissza (%s)", narrowUtf8(f.log()).c_str());
            CHECK(running(f, audiosvc::kAudioService) && running(f, rtk) && f.hosts == std::vector<DWORD>{ 200 },
                  "mindkettő fut, az audiodg.exe új folyamat");
            CHECK(!running(f, L"AarSvc"), "az eleve álló függő szolgáltatást nem indítja el");
        }
        {
            FakeScm f = realtekPc();
            f.deps.insert(f.deps.begin(), { L"Masik", {} });
            f.deps[0].second.state = SERVICE_RUNNING;
            CHECK(restartAudioService(log, f.ops()) &&
                      f.log() == L"stop Masik, stop " + rtk + L", stop Audiosrv, start Audiosrv, start " + rtk + L", start Masik",
                  "két függő: a visszaindítás a leállítás fordított sorrendjében megy");
        }
        {
            FakeScm f = realtekPc();
            f.deps[0].second.stopError = ERROR_INVALID_SERVICE_CONTROL;
            const bool ok = restartAudioService(log, f.ops());
            CHECK(!ok && f.log() == L"stop " + rtk && running(f, rtk) && running(f, audiosvc::kAudioService),
                  "a függő nem állítható le: az Audiosrv-hoz hozzá sem nyúl, minden fut, az eredmény hamis");
            CHECK(line.find(rtk + L": 1052") != std::wstring::npos, "a napló megmondja, min bukott el (%s)", narrowUtf8(line).c_str());
        }
        {
            FakeScm f = realtekPc();
            f.deps[0].second.stopTakes = audiosvc::kStopTimeoutMs + 5000;   // csak a határidő után áll le
            CHECK(!restartAudioService(log, f.ops()) && running(f, rtk) && running(f, audiosvc::kAudioService),
                  "a függő csak a határidő után áll le: megvárja, és akkor is visszaindítja");
        }
        {
            FakeScm f = realtekPc();
            f.audio.stopError = ERROR_ACCESS_DENIED;
            CHECK(!restartAudioService(log, f.ops()) && running(f, rtk) && running(f, audiosvc::kAudioService),
                  "az Audiosrv nem áll le: a már leállított függő visszaindul");
        }
        {
            FakeScm f = realtekPc();
            f.audio.startFailures = 5;
            CHECK(restartAudioService(log, f.ops()) && running(f, rtk) && running(f, audiosvc::kAudioService),
                  "az Audiosrv nem indul el elsőre: újrapróbálja, amíg fut");
        }
        {
            FakeScm f = realtekPc();
            f.audio.startFailures = 1000000;
            const ULONGLONG t0 = f.clock;
            CHECK(!restartAudioService(log, f.ops()) && f.clock - t0 < 120000, "ha az indítás végleg bukik: hamis, korlátos idő után (%llu ms)",
                  static_cast<unsigned long long>(f.clock - t0));
        }
        {
            FakeScm f = realtekPc();
            f.hostSurvives = true;
            CHECK(!restartAudioService(log, f.ops()) && running(f, rtk) && running(f, audiosvc::kAudioService),
                  "a régi audiodg.exe nem lép ki: hamis (a régi plugin betöltve maradt), de minden fut");
        }
        {
            FakeScm f = realtekPc();
            f.deps[0].second.disabled = true;
            CHECK(!restartAudioService(log, f.ops()) && f.calls.empty() && running(f, rtk),
                  "nem visszaindítható (letiltott) függő: semmit nem állít le");
        }
        {
            FakeScm f = realtekPc();
            f.lateDependentAfter = 0;
            CHECK(restartAudioService(log, f.ops()) && running(f, rtk) && running(f, L"KesoiFuggo") && running(f, audiosvc::kAudioService),
                  "közben induló új függő: újra felsorolja, és azt is visszaindítja");
        }
        {
            // Bármelyik hívás bukik el, a végén minden fut, ami az elején futott
            int bad = 0, n = 0;
            for (;; ++n) {
                FakeScm f = realtekPc();
                f.failCall = n;
                restartAudioService(log, f.ops());
                if (!running(f, rtk) || !running(f, audiosvc::kAudioService) || running(f, L"AarSvc")) ++bad;
                if (f.callNo <= n) break;   // ennyi hívás már nem volt
            }
            CHECK(bad == 0 && n >= 4, "bármelyik szolgáltatáshívás bukik el (%d eset), a hang és a Realtek a végén fut", n);
        }
    }

    // ---------------------------------------------------------------- félretett, még betöltött plugin (K34)
    std::printf("\n[K34b] Korábban félretett, még betöltött plugin felismerése\n");
    {
        wchar_t me[MAX_PATH];
        GetModuleFileNameW(nullptr, me, MAX_PATH);
        EqApoInfo apo;
        apo.installed = true;
        apo.installPath = joinPath(tmp, L"k34-apo");
        apo.configPath = joinPath(apo.installPath, L"config");
        const std::wstring dir = joinPath(apo.installPath, L"VSTPlugins\\Aqulify"), old = joinPath(dir, L"Aqulify.dll.old-123456");
        const std::wstring freed = joinPath(dir, L"Aqulify.dll.old-99"), alien1 = joinPath(dir, L"Aqulify.dll.old-regi"),
                           alien2 = joinPath(dir, L"masik.dll.old-5"), sub = joinPath(dir, L"Aqulify.dll.old-77");
        createDirs(dir);
        LoadedImage li;
        if (CopyFileW(me, old.c_str(), FALSE) && li.load(old)) {
            writeText(joinPath(dir, L"Aqulify.dll"), "5.2.3");   // szabadon felülírható: a régi kód ezt nem vette észre
            writeText(freed, "x");
            writeText(alien1, "x");
            writeText(alien2, "x");
            createDirs(sub);
            g_scheduled.clear();
            bool inUse = false;
            const bool ok = integrateEqApo(apo, "5.3.0", 5, [](const std::wstring&) {}, &inUse);
            CHECK(ok && readText(joinPath(dir, L"Aqulify.dll")) == "5.3.0", "az új plugin a helyére került");
            CHECK(inUse, "a félretett, még betöltött régi példány miatt a hangszolgáltatást újra kell indítani");
            CHECK(exists(old) && !exists(freed), "a betöltött példány a helyén, a már szabad maradvány törölve");
            CHECK(exists(alien1) && exists(alien2) && exists(sub), "más nevű fájlhoz és mappához nem nyúl");
            CHECK(g_scheduled.empty(), "újraindításkori törlést ez nem jegyez be");
            li.unload();
            inUse = false;
            CHECK(integrateEqApo(apo, "5.3.0", 5, [](const std::wstring&) {}, &inUse) && !inUse && !exists(old),
                  "a betöltés megszűnése után: nem kell újraindítás, a maradvány törlődött");
            const std::wstring link = joinPath(tmp, L"k34-hivatkozas");
            writeText(old, "x");
            CHECK(makeJunction(link, dir) && !oldPluginStillLoaded(link) && exists(old), "hivatkozáson át elért mappához nem nyúl");
            RemoveDirectoryW(link.c_str());
        } else {
            ++g_skip;
            std::printf("  [KIHAGYVA] a programkép nem tölthető be\n");
        }
        deleteTreeImpl(apo.installPath, Defer::Never);
        g_scheduled.clear();
    }

    // ---------------------------------------------------------------- csendes frissítés: a gépet újra kell indítani (K37)
    std::printf("\n[K38] „Megnyitás ezzel”: bejegyzések, és a fájl átadása a futó ablaknak\n");
    {
        const std::wstring classes = L"Software\\Aqulify-teszt-k38-" + std::to_wstring(GetCurrentProcessId());
        const auto value = [&](const std::wstring& sub, const wchar_t* name) { return regReadString(HKEY_CURRENT_USER, (classes + L"\\" + sub).c_str(), name); };
        const auto has = [&](const std::wstring& sub, const wchar_t* name) {
            return RegGetValueW(HKEY_CURRENT_USER, (classes + L"\\" + sub).c_str(), name, RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        };
        // a kulcs teljes tartalma szövegként: így látszik minden, ami maradt vagy megváltozott
        std::function<std::wstring(const std::wstring&)> dump = [&](const std::wstring& key) {
            std::wstring out;
            HKEY k;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return out;
            wchar_t n[512];
            for (DWORD i = 0, c = 512; RegEnumValueW(k, i, n, &c, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, c = 512)
                out += key + L" | " + n + L" = " + regReadString(HKEY_CURRENT_USER, key.c_str(), n) + L"\n";
            for (DWORD i = 0, c = 512; RegEnumKeyExW(k, i, n, &c, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, c = 512) {
                const std::wstring sub = key + L"\\" + n;
                out += sub + L"\n" + dump(sub);
            }
            RegCloseKey(k);
            return out;
        };
        const auto put = [&](const std::wstring& sub, const wchar_t* name, const wchar_t* v) { regWriteString(HKEY_CURRENT_USER, (classes + L"\\" + sub).c_str(), name, v); };
        regDeleteTree(HKEY_CURRENT_USER, classes.c_str());
        // idegen bejegyzések: ezeknek mindenhol érintetlenül kell maradniuk
        put(L".mkv", nullptr, L"Masik.Lejatszo");
        put(L".mkv\\OpenWithProgids", L"Masik.Lejatszo", L"");
        put(L".flac", L"PerceivedType", L"audio");
        put(L"Applications\\masik.exe\\shell\\open\\command", nullptr, L"masik.exe %1");
        const std::wstring before = dump(classes);

        const std::wstring exe = L"C:\\Program Files\\Aqulify\\AqulifyGui.exe";
        CHECK(registerOpenWith(exe, HKEY_CURRENT_USER, classes, false), "a bejegyzés sikerül");
        const std::wstring once = dump(classes);
        CHECK(value(L"Aqulify.Media\\shell\\open\\command", nullptr) == L"\"" + exe + L"\" \"%1\"" &&
              value(L"Applications\\AqulifyGui.exe\\shell\\open\\command", nullptr) == L"\"" + exe + L"\" \"%1\"", "a parancs: az ablak programja, idézőjelek közt a fájl");
        CHECK(has(L".mkv\\OpenWithProgids", kOpenProgId) && has(L".flac\\OpenWithProgids", kOpenProgId) && has(L"Applications\\AqulifyGui.exe\\SupportedTypes", L".dsf"),
              "film és zene is felkerül a listára");
        CHECK(value(L".mkv", nullptr) == L"Masik.Lejatszo" && has(L".mkv\\OpenWithProgids", L"Masik.Lejatszo"), "a meglévő társítás és a másik program a helyén marad");
        CHECK(!has(L".mp4", nullptr) && !has(L".txt\\OpenWithProgids", kOpenProgId), "alapértelmezettet nem állít, más fájltípushoz nem nyúl");
        registerOpenWith(exe, HKEY_CURRENT_USER, classes, false);
        CHECK(dump(classes) == once, "frissítés: ugyanaz az állapot, semmi nem duplázódik");
        put(L".régi\\OpenWithProgids", L"x", L"");
        unregisterOpenWith(HKEY_CURRENT_USER, classes, false);
        regDeleteTree(HKEY_CURRENT_USER, (classes + L"\\.régi").c_str());
        CHECK(dump(classes) == before, "eltávolítás után pontosan az eredeti állapot marad");
        regDeleteTree(HKEY_CURRENT_USER, classes.c_str());

        // --- mit nyithat meg
        const std::wstring dir = joinPath(tmp, L"k38 – próba");
        createDirs(joinPath(dir, L"mappa.mkv"));
        const auto file = [&](const wchar_t* n) { const std::wstring p = joinPath(dir, n); writeFileBytes(p, "x", 1); return p; };
        const std::wstring film = file(L"árvíztűrő 2.mkv"), film10 = file(L"árvíztűrő 10.mkv"), song = file(L"dal.FLAC"), text = file(L"jegyzet.txt");
        CHECK(aq_open::wellFormed(film) && aq_open::wellFormed(song) && aq_open::existsFile(film), "film és zene, ékezettel, nagybetűs kiterjesztéssel is");
        CHECK(!aq_open::wellFormed(text) && !aq_open::wellFormed(L"C:\\zene\\a.ape") && !aq_open::existsFile(joinPath(dir, L"nincs.mkv")) &&
              !aq_open::existsFile(joinPath(dir, L"mappa.mkv")), "más típus, a lejátszó által nem ismert zene, hiányzó fájl és mappa nem");
        const std::wstring nas = L"\\\\NAS\\zene\\Előadó\\a.flac";
        CHECK(aq_open::wellFormed(nas) && aq_open::wellFormed(L"\\\\192.168.1.5\\film\\b.mkv"), "hálózati megosztás fájlja igen");
        CHECK(!aq_open::wellFormed(L"\\\\?\\" + film) && !aq_open::wellFormed(L"\\\\.\\C:\\a.mkv") && !aq_open::wellFormed(L"\\\\?\\UNC\\NAS\\zene\\a.flac") &&
              !aq_open::wellFormed(L"\\\\NAS\\a.flac") && !aq_open::wellFormed(L"\\\\\\zene\\a.flac") && !aq_open::wellFormed(L"\\\\NAS\\\\a.flac"),
              "eszközútvonal, és ami nem \\\\gép\\megosztás\\fájl alakú, nem");
        CHECK(!aq_open::wellFormed(L"https://pelda.hu/a.mkv") && !aq_open::wellFormed(L"file:///C:/a.mkv") && !aq_open::wellFormed(L"\\\\pelda.hu@SSL\\dav\\a.mkv") &&
              !aq_open::wellFormed(L"\\\\pelda.hu@8080\\dav\\a.mkv"), "webcím és webes megosztás nem");
        CHECK(!aq_open::wellFormed(film + L":adat.mkv") && !aq_open::wellFormed(dir + L"\\mappa.mkv\\..\\dal.FLAC") && !aq_open::wellFormed(L""),
              "másik adatfolyam és feloldatlan útvonal nem");
        std::wstring a0 = L"AqulifyGui.exe", a1 = L"--valami", a2 = film, a3 = text;
        wchar_t* args[] = { a0.data(), a1.data(), a2.data(), a3.data() };
        const aq_open::Request r = aq_open::fromArgs(4, args);
        CHECK(r.asked && r.files.size() == 1 && r.files[0] == film, "a paraméterekből csak a megnyitható fájl marad");
        CHECK(!aq_open::fromArgs(2, args).asked, "kapcsoló nem fájl");
        std::wstring a4 = nas;
        wchar_t* share[] = { a0.data(), a4.data() };
        CHECK(aq_open::fromArgs(2, share).files == std::vector<std::wstring>{ nas }, "parancssorból a megosztott fájl is átjut");
        wchar_t* bad[] = { a0.data(), a3.data() };
        const aq_open::Request refused = aq_open::fromArgs(2, bad);
        CHECK(refused.asked && refused.files.empty(), "csak elutasított fájl: a kérés megvan, a lap szólhat róla");

        // --- átadás valódi üzenettel, egy másik szál ablakának
        struct Seen { aq_open::Request r; bool user = false, taken = false; int count = 0; };
        static Seen seen;
        std::atomic<HWND> window{ nullptr };
        std::thread host([&] {
            WNDCLASSW c{};
            c.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
                if (m == WM_COPYDATA) {
                    ++seen.count;
                    seen.user = aq_open::sameUser(reinterpret_cast<HWND>(w));
                    seen.taken = aq_open::unpack(reinterpret_cast<const COPYDATASTRUCT*>(l), seen.r);
                    return seen.user && seen.taken;
                }
                if (m == WM_CLOSE) { DestroyWindow(h); PostQuitMessage(0); return 0; }
                return DefWindowProcW(h, m, w, l);
            };
            c.hInstance = GetModuleHandleW(nullptr);
            c.lpszClassName = L"AqTesztK38";
            RegisterClassW(&c);
            window = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr);
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
        });
        while (!window) Sleep(1);
        CHECK(aq_open::send(window, { film10, film, text }) && seen.user && seen.r.files.size() == 2 && seen.r.files[0] == film10,
              "az átadás megérkezik, és a fogadó is kiszűri, ami nem nyitható meg");
        CHECK(aq_open::send(window, { nas }) && seen.r.files == std::vector<std::wstring>{ nas }, "üzenetben is átjut a megosztott fájl");
        CHECK(aq_open::send(window, {}) && seen.r.asked && seen.r.files.empty(), "üres kérés is átmegy (elutasított fájl)");
        const auto raw = [&](ULONG_PTR id, const void* p, DWORD n, HWND from) {
            COPYDATASTRUCT c{ id, n, const_cast<void*>(p) };
            return SendMessageW(window, WM_COPYDATA, reinterpret_cast<WPARAM>(from), reinterpret_cast<LPARAM>(&c));
        };
        const std::wstring good = aq_open::pack({ film });
        CHECK(!raw(1, good.data(), static_cast<DWORD>(good.size() * 2), window) && !raw(aq_open::kCopyId, good.data(), static_cast<DWORD>(good.size() * 2 - 1), window) &&
              !raw(aq_open::kCopyId, good.data(), static_cast<DWORD>(good.size() * 2 - 2), window) && !raw(aq_open::kCopyId, nullptr, 0, window),
              "idegen azonosító, csonka, lezáratlan és üres üzenet: elutasítva");
        CHECK(!raw(aq_open::kCopyId, good.data(), static_cast<DWORD>(good.size() * 2), nullptr), "küldő nélküli üzenet: elutasítva");
        const std::wstring big(aq_open::kMaxChars + 1, L'\0');
        CHECK(!raw(aq_open::kCopyId, big.data(), static_cast<DWORD>(big.size() * 2), window), "túl nagy üzenet: elutasítva");
        PostMessageW(window, WM_CLOSE, 0, 0);
        host.join();

        // --- a létezés ellenőrzése: egy nem válaszoló tároló sem tartja fel az ablakot, és más fájlt sem
        MSG drained;
        PeekMessageW(&drained, nullptr, 0, 0, PM_NOREMOVE);
        const HWND mine = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
        const auto next = [&](aq_open::Checker& c) {   // a következő kész kérés
            for (const ULONGLONG until = GetTickCount64() + 20000; GetTickCount64() < until; Sleep(2)) {
                MSG m;
                while (PeekMessageW(&m, mine, WM_APP, WM_APP, PM_REMOVE))
                    if (auto l = c.collect(); !l.empty()) return l.front();
            }
            return aq_open::Request{};
        };
        aq_open::Checker check;
        const HANDLE answer = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        check.start(mine, WM_APP, { { nas }, true }, [&](const std::wstring&) { return WaitForSingleObject(answer, 20000) == WAIT_OBJECT_0; });
        check.start(mine, WM_APP, { { film, joinPath(dir, L"nincs.mkv") }, true });
        const aq_open::Request local = next(check);
        CHECK(WaitForSingleObject(answer, 0) == WAIT_TIMEOUT && local.files == std::vector<std::wstring>{ film }, "a helyi fájl átjut, amíg a tároló hallgat; a hiányzó kimarad");
        SetEvent(answer);
        CHECK(next(check).files == std::vector<std::wstring>{ nas }, "a tároló válasza után az ott lévő fájl is átjut");
        check.start(mine, WM_APP, { { nas }, true }, [](const std::wstring&) { return false; });
        const aq_open::Request gone = next(check);
        CHECK(gone.asked && gone.files.empty(), "elérhetetlen tároló: elutasított kérés, a lap szól róla");
        CloseHandle(answer);
        DestroyWindow(mine);

        // --- a lap dobozában
        const auto quote = [](const std::wstring& w) { return "\"" + aq_open::utf8(w.substr(w.find_last_of(L'\\') + 1)) + "\""; };
        aq_open::Inbox box;
        box.put({ { film10 }, true });
        box.put({ { film }, true });
        box.put({ { film }, true });
        const std::string first = box.take(100000, quote);
        CHECK(first == "{\"files\":[{\"path\":\"árvíztűrő 2.mkv\",\"kind\":\"video\"},{\"path\":\"árvíztűrő 10.mkv\",\"kind\":\"video\"}],\"add\":false,\"refused\":false}",
              "a külön érkezők egy csomagban, név szerint, ismétlés nélkül: %s", first.c_str());
        CHECK(aq_open::filesJson({ song, film10, film }, false, false, quote) ==
                  "{\"files\":[{\"path\":\"dal.FLAC\",\"kind\":\"music\"},{\"path\":\"árvíztűrő 10.mkv\",\"kind\":\"video\"},{\"path\":\"árvíztűrő 2.mkv\",\"kind\":\"video\"}],\"add\":false,\"refused\":false}" &&
              aq_open::filesJson({}, false, true, quote) == "{\"files\":[],\"add\":false,\"refused\":true}", "behúzás: ugyanez az alak, a húzás sorrendjében");
        CHECK(box.take(100001, quote) == "{\"files\":[],\"add\":false,\"refused\":false}", "az átvétel után üres");
        box.put({ { song }, true });
        CHECK(box.take(102000, quote).find("\"kind\":\"music\"}],\"add\":true") != std::string::npos, "a rögtön utána érkező ugyanahhoz a kijelöléshez tartozik");
        box.put({ { film }, true });
        CHECK(box.take(200000, quote).find("\"add\":false") != std::string::npos, "a későbbi új megnyitás");
        box.put({ {}, true });
        CHECK(box.take(300000, quote) == "{\"files\":[],\"add\":false,\"refused\":true}", "elutasított fájl: a lap megtudja");
    }

    std::printf("\n[K37] Csendes frissítés: jelzés a motornak, ha a hangszolgáltatás nem indult újra\n");
    {
        using namespace ee_analyzer;
        const std::wstring app = L"Software\\Aqulify-teszt-k37-" + std::to_wstring(GetCurrentProcessId());
        const std::wstring flag = app + L"\\" + win::kPluginRebootSubkey;
        auto cleanup = [&] { RegDeleteTreeW(HKEY_CURRENT_USER, app.c_str()); RegDeleteKeyW(HKEY_CURRENT_USER, app.c_str()); };
        auto pending = [&] { return win::pluginRebootPending(HKEY_CURRENT_USER, app.c_str()); };
        // Tartós alkulcs csak tartós kulcs alatt hozható létre: ebből látszik, hogy a kulcs illékony-e
        auto addChild = [](const std::wstring& parent) {
            HKEY k = nullptr;
            const LONG r = RegCreateKeyExW(HKEY_CURRENT_USER, (parent + L"\\proba").c_str(), 0, nullptr, 0, KEY_QUERY_VALUE, nullptr, &k, nullptr);
            if (r == ERROR_SUCCESS) RegCloseKey(k);
            return r;
        };
        EqApoInfo apo;
        apo.installed = true;
        apo.installPath = joinPath(tmp, L"k37-apo");
        std::wstring line;
        auto log = [&](const std::wstring& l) { line = l; };
        // A telepítő valódi döntése, a szolgáltatáskezelő utánzatával és a teszt saját kulcsával
        auto activate = [&](bool inUse, bool silent, bool audioFails) {
            FakeScm f = realtekPc();
            if (audioFails) f.deps[0].second.stopError = ERROR_INVALID_SERVICE_CONTROL;
            const bool r = activatePlugin(apo, inUse, silent, log, f.ops(), HKEY_CURRENT_USER, app.c_str());
            if (!inUse && !f.calls.empty()) CHECK(false, "betöltött régi plugin nélkül a hangszolgáltatáshoz nem nyúl");
            return r;
        };
        cleanup();
        CHECK(!pending(), "alaphelyzet: nincs jelzés");
        CHECK(!activate(true, true, false) && !pending(), "csendes frissítés, a hang újraindult: nincs teendő, nincs jelzés");
        CHECK(activate(true, true, true) && pending(), "csendes frissítés, a hang nem indult újra: a motor megkapja a jelzést");
        CHECK(addChild(flag) == ERROR_CHILD_MUST_BE_VOLATILE, "a jelzés illékony kulcs: a gép újraindításakor magától eltűnik");
        CHECK(addChild(app) == ERROR_SUCCESS, "az Aqulify saját kulcsa közben tartós marad");
        CHECK(activate(true, false, true) && pending(), "utána a varázslóval is sikertelen: a korábbi jelzés megmarad");
        CHECK(!activate(true, true, false) && !pending(), "egy későbbi, sikeres frissítés törli a jelzést");
        activate(true, true, true);
        CHECK(!activate(false, true, true) && !pending(), "ha a régi plugin már nincs betöltve: a jelzés törlődik");
        CHECK(activate(true, false, true) && !pending(), "varázsló: a záró oldal szól, jelzés nem marad");
        activate(true, true, true);
        regDeleteTree(HKEY_CURRENT_USER, app.c_str());
        CHECK(!pending(), "az eltávolítás a jelzést is viszi");
        CHECK(win::setPluginReboot(true, HKEY_CURRENT_USER, app.c_str()) && pending() && addChild(app) == ERROR_SUCCESS,
              "hiányzó szülőkulcsnál is csak a jelzés illékony");
        cleanup();

        // A motor oldala: a tálca első elutasításai után is kijut az értesítés, és csak egyszer
        int asked = 0;
        win::PendingNotice notice(true);
        for (int i = 0; i < 10; ++i) notice.tick([&] { return ++asked >= 4; });
        CHECK(asked == 4, "az értesítés a tálca elfogadásáig ismétlődik, utána nem (%d kísérlet)", asked);
        win::PendingNotice none(false);
        none.tick([&] { ++asked; return true; });
        CHECK(asked == 4, "jelzés nélkül nincs értesítés");
        win::TrayApp tray{ win::TrayApp::Callbacks{} };
        CHECK(tray.create(GetModuleHandleW(nullptr), L"AqulifyTesztK37Wnd", false) && !tray.balloon(L"Aqulify", L"-", NIIF_WARNING),
              "tálcaikon nélkül a kísérlet sikertelennek számít (nem jelenik meg semmi)");
        DestroyWindow(tray.hwnd());
        // A tálca minden értesítése, minden nyelven: a Windows a hosszabb szöveg végét szó nélkül levágja. Új értesítés szövegét
        // (TrayApp::balloon) ide is fel kell venni. A korlát UTF-16 egységben értendő, a záró nullával együtt.
        const aq_i18n::Msg balloons[] = { aq_i18n::Msg::setup_donePluginReboot };
        constexpr size_t kText = ARRAYSIZE(NOTIFYICONDATAW{}.szInfo);
        static_assert(kText == 256 && ARRAYSIZE(NOTIFYICONDATAW{}.szInfoTitle) == 64 && ARRAYSIZE(NOTIFYICONDATAW{}.szTip) == 128);
        const std::string lang = aq_i18n::code();
        for (const char* code : aq_i18n::kLangCodes) {
            aq_i18n::set(code);
            for (const aq_i18n::Msg m : balloons) {
                const size_t len = aq_i18n::trw(m).size();
                CHECK(len > 0 && len + 1 <= kText, "%s: az értesítés szövege elfér (%zu / %zu)", code, len, kText - 1);
            }
            // A tálcaikon buboréksúgója rendszerhangnál: a felirat az adott nyelvű, és a legnagyobb mintavétellel is elfér
            const std::wstring tip = win::trayTip(win::systemAudioLabel(768.0));
            const std::wstring name = aq_i18n::trw(aq_i18n::Msg::tray_systemAudio);
            CHECK(!name.empty() && tip == L"Aqulify – " + name + L" (768.0 kHz)", "%s: a buboréksúgó a lefordított feliratot mutatja", code);
            CHECK(tip.size() + 1 <= ARRAYSIZE(NOTIFYICONDATAW{}.szTip), "%s: a buboréksúgó elfér (%zu / 127)", code, tip.size());
        }
        aq_i18n::set(lang);
    }

    deleteTree(tmp);
    CHECK(!exists(tmp), "a teszt ideiglenes mappája eltakarítva");
    CHECK(g_scheduled.empty(), "a takarítás sem jegyzett be újraindításkori törlést");
    CHECK(!listMentions(realPendingList(), tmpName), "a gép valódi újraindításkori listájában nincs a teszt útvonala (csak olvasva)");
    std::printf("\n%s (%d hiba, %d rendben, %d kihagyva)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail, g_ok, g_skip);
    return g_fail ? 1 : 0;
}
