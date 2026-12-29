/**
 * @file setup.cpp
 * @brief Aqulify-Setup.exe – egyfájlos Windows telepítő és eltávolító.
 *
 * Telepítés:   Aqulify-Setup.exe            (varázsló)
 *              Aqulify-Setup.exe /S [/LAUNCH] [/NOAPO] [/DOWNLOADAPO] [/DOWNLOADCABLE] [/D=mappa]   (csendes telepítés;
 *              /D= a végén; /LAUNCH: utána az Aqulify elindul – az egykattintásos frissítés így hívja;
 *              /DOWNLOADCABLE: a VB-CABLE virtuális hangkábel letöltése és telepítése is – csak ez a kapcsoló kéri)
 *              Kilépési kód csendes módban: 0 = kész; 1 = a telepítés nem sikerült; 2 = az Aqulify települt, de a
 *              /DOWNLOADCABLE kapcsolóval kért hangkábel nem, vagy megvan, de hangeszköze nincs (újraindítás kell).
 * Eltávolítás: Uninstall.exe /uninstall [/S]     (a "Programok és szolgáltatások" ezt hívja; a hangkábelhez nem nyúl)
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include "install_ops.hpp"
#include "open_with.hpp"
#include "cable_ops.hpp"
#include "default_devices.hpp"
#include "wizard_layout.hpp"
#include "firewall.hpp"
#include "video_ops.hpp"
#include "aq_i18n.hpp"

#include <commctrl.h>
#include <shellapi.h>

#include <atomic>
#include <future>
#include <memory>
#include <thread>

using namespace aether_setup;
using aq_i18n::Msg;

namespace {

// Szöveg a választott nyelven (a felületen választott, különben a Windows nyelve)
std::wstring T(Msg m) { return aq_i18n::trw(m); }
std::wstring T(Msg m, const char* name, const std::wstring& value) {
    return aq_i18n::fmtw(m, { { name, aq_i18n::narrow(value) } });
}

// ------------------------------------------------------------------ beállítások
struct Options {
    std::wstring installDir;
    bool integrateApo = true;
    bool downloadApo = true;
    bool autostart = true;
    bool desktopIcon = true;
    bool silent = false;
    // VB-CABLE (virtuális hangkábel a „Minden hang” módhoz): alapból NEM. Csak a varázsló jelölőnégyzete vagy a
    // /DOWNLOADCABLE kapcsoló állítja be; a frissítő hívása (/S /launch) soha.
    bool installCable = false;
    // A videó lejátszókönyvtára (video_ops.hpp): csak a varázsló állítja be. Csendes telepítésnél és egykattintásos
    // frissítésnél None: se kérdés, se letöltés, a meglévő könyvtár marad.
    video::Mode video = video::Mode::None;
    video::Found videoFound;
    std::wstring videoFile;     // Mode::File: a felhasználó által kiválasztott ZIP
    std::wstring videoShared;   // a közös mappa
};

struct Result {
    bool ok = false;
    bool apoIntegrated = false;
    bool apoIncomplete = false;   // van Equalizer APO a gépen, de hiányos: nem épültünk be
    std::wstring apoConfigLink;   // nem üres: az Equalizer APO config mappája vagy config.txt-je hivatkozás, ezért nem épültünk be
    bool apoOldPluginLeft = false;   // ilyenkor egy korábbi telepítés pluginja az Equalizer APO mappájában maradt
    bool apoInstalledNow = false;
    bool pluginNeedsReboot = false;   // a régi plugin betöltve maradt: az új csak a gép újraindítása után lép életbe
    cable::Result cable;   // a hangkábel lépésének eredménye (NotRequested, ha nem kérték)
    video::Outcome video = video::Outcome::NotRequested;
    bool defaultsLost = false;   // a Windows a kábelre váltott, és a korábbi hangeszközt nem sikerült visszaállítani
    std::wstring message;
};

/** A telepítőnk jegyzi fel, ha a hangkábelt ő telepítette: az eltávolító csak ekkor szól, hogy a kábel a gépen maradt. */
constexpr const wchar_t* kCableMarker = L"CableBySetup";

/** Meddig vár a telepítő a gyártó telepítőjére: a varázslóban 15, csendes módban 10 percet (soha nem végtelen). */
DWORD cableSetupTimeoutMs(bool silent) { return silent ? 10 * 60 * 1000 : cable::kSetupTimeoutMs; }

/** Az ok egy tagmondatban: mi történt a hangkábel lépésében (a tényleges hibának megfelelő szöveggel). */
std::wstring cableReason(const cable::Result& r, bool silent) {
    switch (r.outcome) {
        case cable::Outcome::PrepareFailed: return T(Msg::setup_cableErrPrepare);
        case cable::Outcome::DownloadFailed: return T(Msg::setup_cableErrDownload);
        case cable::Outcome::VerifyFailed:
            // Aláírási hibánál a kivonat addigra már egyezett: ott nem a csomag tér el, hanem az aláírás nem fogadható el
            return T(r.detail == fetch::Error::Signature || r.detail == fetch::Error::Signer ? Msg::setup_cableErrSignature
                                                                                           : Msg::setup_cableErrVerify);
        case cable::Outcome::ExtractFailed: return T(Msg::setup_cableErrExtract);
        case cable::Outcome::NotDetected: return T(Msg::setup_cableErrNotDetected);
        default: break;   // SetupFailed, TimedOut, InstalledUnclean: a futás részlete dönt
    }
    if (r.detail == fetch::Error::Timeout)
        return T(Msg::setup_cableErrTimeout, "minutes", std::to_wstring(cableSetupTimeoutMs(silent) / 60000));
    if (r.detail == fetch::Error::NoExitCode) return T(Msg::setup_cableErrNoResult);
    if (r.detail == fetch::Error::None) return T(Msg::setup_cableErrSetup, "code", std::to_wstring(r.exitCode));
    return T(Msg::setup_cableErrLaunch);
}

/** A felhasználónak szóló mondat arról, miért nem települt a hangkábel, a kézi telepítés helyével. */
std::wstring cableFailureText(const cable::Result& r, bool silent) {
    return aq_i18n::fmtw(Msg::setup_cableFailed, { { "reason", aq_i18n::narrow(cableReason(r, silent)) },
                                                   { "url", aq_i18n::narrow(std::wstring(cable::kVbCablePage)) } });
}

/** A kábel a gépen van, de a gyártó telepítője hibát jelzett vagy nem ért véget: ezt mondjuk ki, nem azt, hogy „telepítve”. */
std::wstring cableUncleanText(const cable::Result& r, bool silent) {
    return aq_i18n::fmtw(Msg::setup_cableUnclean, { { "reason", aq_i18n::narrow(cableReason(r, silent)) },
                                                    { "url", aq_i18n::narrow(std::wstring(cable::kVbCablePage)) } });
}

/** A videó sora a naplóban és a záró oldalon; üres, ha nem volt teendő. */
std::wstring videoText(video::Outcome o) {
    switch (o) {
        case video::Outcome::NotRequested: return {};
        case video::Outcome::Present: return T(Msg::setup_videoPresent);
        case video::Outcome::Installed: return T(Msg::setup_videoInstalled);
        case video::Outcome::Later: return T(Msg::setup_videoLaterDone);
        case video::Outcome::Skipped: return T(Msg::setup_videoFailed, "reason", T(Msg::setup_videoErrSkipped));
        case video::Outcome::DownloadFailed: return T(Msg::setup_videoFailed, "reason", T(Msg::setup_cableErrDownload));
        case video::Outcome::WrongFile: return T(Msg::setup_videoFailed, "reason", T(Msg::setup_cableErrVerify));
        case video::Outcome::InstallFailed: return T(Msg::setup_videoFailed, "reason", T(Msg::setup_cableErrExtract));
    }
    return {};
}

int g_dpi = 96;
int S(int v) { return MulDiv(v, g_dpi, 96); }

std::wstring defaultInstallDir() {
    const std::wstring prev = regReadString(HKEY_LOCAL_MACHINE, kAppKey, L"InstallDir");
    if (!prev.empty()) return prev;
    return joinPath(knownFolder(FOLDERID_ProgramFiles), L"Aqulify");
}

// ------------------------------------------------------------------ telepítés (háttérszál)
class Installer {
public:
    Logger log;
    std::function<void(int)> progress;     // 0..100
    std::function<void(const std::wstring&)> phase;
    std::atomic<bool> cancel{false};   // a downloadFile megszakítása (atomi, a letöltés háttérszálon fut)
    aq_video::FetchStop* videoStop = nullptr;    // a videócsomag letöltésének kihagyása
    std::function<void(bool)> canSkip;           // látszik-e a „Kihagyás” gomb

    Result run(const Options& opt) {
        Result res;
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const std::vector<PayloadFile> files = payloadIndex();
        if (files.empty()) {
            res.message = T(Msg::setup_corrupt);
            CoUninitialize();
            return res;
        }
        const std::wstring exe = joinPath(opt.installDir, L"Aqulify.exe");
        removeStaleWorkDirs();   // egy korábban leállított telepítő letöltései; a sikere nem feltétel

        phase(T(Msg::setup_phaseClosing));
        closeRunningEngine(exe);
        removeLegacyAetherAudio(log);   // régi név (AetherAudio) telepítésének átvétele
        progress(5);

        // 1. Fájlok
        phase(T(Msg::setup_phaseCopying));
        if (!createDirs(opt.installDir)) {
            res.message = T(Msg::setup_mkdirFail, "path", opt.installDir);
            CoUninitialize();
            return res;
        }
        const void* dllData = nullptr;
        size_t dllSize = 0;
        int done = 0;
        for (const auto& f : files) {
            const void* data = nullptr;
            size_t size = 0;
            if (!payloadData(f.resName, data, size)) continue;
            if (f.relPath == L"plugin\\Aqulify.dll") { dllData = data; dllSize = size; }
            const std::wstring dst = joinPath(opt.installDir, f.relPath);
            createDirs(parentDir(dst));
            if (!replaceFile(dst, data, size, log)) {
                res.message = T(Msg::setup_writeFail, "path", dst);
                CoUninitialize();
                return res;
            }
            log(L"  " + f.relPath);
            progress(5 + 35 * (++done) / static_cast<int>(files.size()));
        }
        // Frissítés: a régi (4.x) felület már nem szállított fájljai. Csak a saját, név szerint ismert fájljainkat
        // töröljük a telepítési mappából (kFormerFiles; az eltávolító is ebből ismeri fel őket); ha nincs ott, a
        // DeleteFileW egyszerűen hibával tér vissza.
        for (const wchar_t* rel : kFormerFiles) {
            if (DeleteFileW(joinPath(opt.installDir, rel).c_str())) log(L"  - " + std::wstring(rel));
        }
        // Eltávolító = a telepítő másolata
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::wstring uninst = joinPath(opt.installDir, L"Uninstall.exe");
        if (_wcsicmp(self, uninst.c_str()) != 0) {
            if (!CopyFileW(self, uninst.c_str(), FALSE)) {
                std::vector<char> bytes;
                if (readFileBytes(self, bytes)) replaceFile(uninst, bytes.data(), bytes.size(), log);
            }
        }
        prepareDataDir();
        progress(45);

        // 2. Equalizer APO
        EqApoInfo apo = detectEqApo();
        if (opt.integrateApo && !apo.installed && opt.downloadApo) {
            phase(T(Msg::setup_phaseDlApo));
            // A telepítő rendszergazdai jogon indítja el, amit letölt. Ezért a fájl csak rendszergazdának írható, új
            // mappába kerül (nem a felhasználóknak is írható ProgramData\Aqulify alá), csak akkor indul el, ha
            // pontosan a rögzített fájl, és az ellenőrzéstől a kilépéséig zárolva marad (verified_fetch.hpp).
            fetch::WorkDir work;
            fetch::LockedFile setupFile;
            bool got = false, rejected = false;
            // Az elindított telepítő ideiglenes mappája is a védett mappán belül van; ha ez sincs meg, semmi nem indul el
            const std::wstring childTemp = work.create() ? work.makeTemp() : std::wstring();
            const bool prepared = !childTemp.empty();
            if (prepared) {
                const std::wstring tmp = work.file(L"EqualizerAPO-setup.exe");
                for (const wchar_t* url : kEqApoDownloadUrls) {
                    log(T(Msg::setup_logDownload, "url", url));
                    const fetch::Error e = fetch::fetchPinned(
                        url, tmp, kEqApoPin, setupFile,
                        [&](uint64_t a, uint64_t t) { if (t) progress(45 + static_cast<int>(20 * a / t)); }, &cancel);
                    if (e == fetch::Error::None) {
                        got = true;
                        break;
                    }
                    // Megjött egy fájl, de nem az, amit ellenőriztünk: ezt a felhasználónak külön megmondjuk
                    if (e == fetch::Error::TooLarge || e == fetch::Error::Size || e == fetch::Error::Hash) rejected = true;
                    log(T(Msg::setup_logDlFailed));
                }
            }
            if (got) {
                phase(T(Msg::setup_phaseApoInstall));
                log(T(Msg::setup_logApoStarted));
                // Itt nincs időkorlát: ez a telepítő látható ablakban fut, a felhasználó kezeli és bármikor bezárhatja
                // (közben hangeszközt választ). Hogy sikerült-e, azt nem a kilépési kódja, hanem az utána végzett
                // felderítés dönti el; ha el sem indult, az is ott derül ki.
                fetch::runLocked(setupFile, L"", work.path(), INFINITE, nullptr, childTemp);
                setupFile.close();
                apo = detectEqApo();
                res.apoInstalledNow = apo.installed;
                log(apo.installed ? T(Msg::setup_logApoInstalled) : T(Msg::setup_logApoFailed));
            } else if (!prepared) {
                // Nem a letöltés bukott: el sem kezdődött, mert nincs hová biztonságosan letölteni
                log(T(Msg::setup_logApoPrepareFailed, "url", kEqApoPage));
            } else {
                log(T(rejected ? Msg::setup_logApoRejected : Msg::setup_logApoDlFailed, "url", kEqApoPage));
            }
            work.remove();
        }
        progress(70);

        if (opt.integrateApo && apo.installed) {
            phase(T(Msg::setup_phaseIntegrate));
            bool pluginInUse = false, configUnsafe = false;
            if (dllData) res.apoIntegrated = integrateEqApo(apo, dllData, dllSize, log, &pluginInUse, &configUnsafe);
            if (configUnsafe) res.apoConfigLink = apo.configPath;   // a záró oldal is megmondja, miért nem épültünk be
            // Ha most nem írhattunk a config mappába, de egy korábbi telepítés pluginja bent maradt, az Equalizer APO
            // azt használhatja tovább: a záró oldal ezt mondja, és a korábbi beépülés jelzőjét sem írjuk át
            res.apoOldPluginLeft = configUnsafe && eqApoPluginPresent(apo);
            if (!res.apoOldPluginLeft) regWriteDword(HKEY_LOCAL_MACHINE, kAppKey, L"EqApoIntegrated", res.apoIntegrated ? 1 : 0);
            // Frissítés: a régi plugin a hangszolgáltatás újraindításáig betöltve maradna (lásd restartAudioService)
            if (res.apoIntegrated) res.pluginNeedsReboot = activatePlugin(apo, pluginInUse, opt.silent, log);
        } else if (opt.integrateApo && apo.incomplete) {
            // Hiányos Equalizer APO: a plugin bemásolva sem szólna, ezért nem épülünk be, és ezt meg is mondjuk
            res.apoIncomplete = true;
            regWriteDword(HKEY_LOCAL_MACHINE, kAppKey, L"EqApoIntegrated", 0);
            log(aq_i18n::fmtw(Msg::setup_logApoIncomplete,
                              { { "path", aq_i18n::narrow(apo.installPath) }, { "url", aq_i18n::narrow(kEqApoPage) } }));
        } else if (opt.integrateApo) {
            log(T(Msg::setup_logAnalyzerOnly));
        }
        progress(80);

        // 3. Parancsikonok, automatikus indítás
        phase(T(Msg::setup_phaseShortcuts));
        const std::wstring menuDir = joinPath(knownFolder(FOLDERID_CommonPrograms), L"Aqulify");
        createDirs(menuDir);
        createShortcut(joinPath(menuDir, L"Aqulify.lnk"), exe, L"", T(Msg::setup_shortcutDesc), opt.installDir);
        // A Start menü mappáját az eltávolító egészében törli, így a lefordított parancsikonnév nem marad ott
        createShortcut(joinPath(menuDir, T(Msg::setup_uninstallName) + L".lnk"), uninst, L"/uninstall", T(Msg::setup_uninstallName),
                       opt.installDir);
        const std::wstring desk = joinPath(knownFolder(FOLDERID_PublicDesktop), L"Aqulify.lnk");
        if (opt.desktopIcon) createShortcut(desk, exe, L"", L"Aqulify", opt.installDir);
        else DeleteFileW(desk.c_str());

        regDeleteValue(HKEY_LOCAL_MACHINE, kRunKey, L"Aqulify");
        if (opt.autostart) regWriteString(HKEY_CURRENT_USER, kRunKey, L"Aqulify", L"\"" + exe + L"\" --background");
        else regDeleteValue(HKEY_CURRENT_USER, kRunKey, L"Aqulify");

        // „Megnyitás ezzel” lista (open_with.hpp); az alapértelmezett programhoz nem nyúlunk
        log(registerOpenWith(joinPath(opt.installDir, L"AqulifyGui.exe")) ? L"  Open with: Aqulify" : L"  Open with: not added");

        // Tűzfal: a telefonos távirányító elérje a gépet, és a kiválasztott streamer letölthesse a számot (firewall.hpp)
        log(addRemoteFirewallRules(exe) ? L"  Windows Firewall: Aqulify Remote (TCP 47820-47824, UDP 5353), streamer playback (TCP 47825)"
                                        : L"  Windows Firewall: rule not added");
        progress(90);

        // 4. Programok és szolgáltatások
        regWriteString(HKEY_LOCAL_MACHINE, kAppKey, L"InstallDir", opt.installDir);
        regWriteString(HKEY_LOCAL_MACHINE, kAppKey, L"Version", kVersion);
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayName", L"Aqulify");
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayVersion", kVersion);
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"Publisher", kPublisher);
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayIcon", exe + L",0");
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallLocation", opt.installDir);
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"UninstallString", L"\"" + uninst + L"\" /uninstall");
        regWriteString(HKEY_LOCAL_MACHINE, kUninstallKey, L"QuietUninstallString", L"\"" + uninst + L"\" /uninstall /S");
        regWriteDword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoModify", 1);
        regWriteDword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoRepair", 1);
        regWriteDword(HKEY_LOCAL_MACHINE, kUninstallKey, L"EstimatedSize", 12 * 1024);

        // 5. VB-CABLE, csak kérésre. Az Aqulify ekkor már teljesen települt: a hangkábel hibája ezen nem változtat.
        if (opt.installCable) res.cable = installCable(opt, res.defaultsLost);

        // 6. A videó lejátszókönyvtára, utolsóként: a letöltése hosszú lehet, és a hibája a telepítésen nem változtat.
        if (opt.video != video::Mode::None) {
            res.video = installVideo(opt);
            video::rememberChoice(res.video);
            log(videoText(res.video));
        }
        // A Gépházban kiírt méret a videó közös könyvtárával együtt, csendes frissítés után is
        const aq_video::package::Locked lib(joinPath(joinPath(knownFolder(FOLDERID_ProgramFiles), ee_analyzer::win::kVideoSubdir), ee_analyzer::win::kVideoDll));
        if (lib.ok()) regWriteDword(HKEY_LOCAL_MACHINE, kUninstallKey, L"EstimatedSize", 12 * 1024 + static_cast<DWORD>(lib.size() / 1024));
        progress(100);
        phase(T(Msg::setup_phaseDone));
        res.ok = true;
        CoUninitialize();
        return res;
    }

private:
    video::Outcome installVideo(const Options& opt) {
        fetch::WorkDir work;   // csak rendszergazdának írható: a letöltött fájl az ellenőrzésig sem cserélhető ki
        aq_video::FetchStop none;
        video::Hooks hooks;
        hooks.workFile = [&] { return work.create() ? work.file(L"video.zip") : std::wstring(); };
        hooks.step = [this](bool downloading) {
            phase(T(downloading ? Msg::setup_phaseVideo : Msg::setup_phaseVideoInstall));
            if (downloading) {
                log(T(Msg::setup_logDownload, "url", aq_video::package::widen(aq_video::trustedLibs().front().zipUrl)));
                progress(0);   // ennek a letöltésnek saját haladása van: 66 MB lassú neten percekig tart
            } else {
                progress(100);
            }
            if (canSkip) canSkip(downloading);
        };
        int last = -1;
        hooks.progress = [&](uint64_t a, uint64_t t) {
            if (const int p = t ? static_cast<int>(100 * a / t) : 0; p != last) progress(last = p);
        };
        const video::Outcome o = video::install(opt.video, opt.videoFound, opt.videoFile, opt.videoShared, aq_video::trustedLibs(),
                                                videoStop ? *videoStop : none, hooks);
        if (canSkip) canSkip(false);
        return o;
    }

    /** A gyártó csomagjának letöltése, ellenőrzése és a telepítőjének futtatása (cable_ops.hpp). */
    cable::Result installCable(const Options& opt, bool& defaultsLost) {
        progress(92);
        cable::Hooks hooks;
        hooks.cancel = &cancel;
        hooks.progress = [this](uint64_t a, uint64_t t) { if (t) progress(92 + static_cast<int>(6 * a / t)); };
        // A gyártó telepítője rejtett ablakkal fut, és a mi ablakunk közben nem szakítható meg: a várakozás ezért a
        // varázslóban is véges (15 perc), csendes módban 10 perc
        const bool silent = opt.silent;
        hooks.setupTimeoutMs = cableSetupTimeoutMs(silent);
        // Bejegyzett, de hangeszköz nélküli kábelnél a varázslóban a felhasználó kifejezetten az újratelepítést jelölte
        // be; csendes módban ilyenkor nem telepítünk rá (valószínűleg csak az újraindítás hiányzik)
        hooks.reinstall = !silent;
        // A kábel megjelenésekor a Windows magától arra vált: a gyártó telepítőjének indítása előtt megjegyezzük a
        // felhasználó hangeszközeit, utána visszaállítjuk (default_devices.hpp)
        const defaultdev::Ops devOps = defaultdev::systemOps();
        defaultdev::Defaults devBefore;
        hooks.step = [this, silent, &devOps, &devBefore](cable::Step s) {
            if (s == cable::Step::Download) {
                phase(T(Msg::setup_phaseCable));
                log(T(Msg::setup_logDownload, "url", cable::kVbCablePack46.url));
            } else if (s == cable::Step::Setup) {
                devBefore = devOps.read();
                phase(T(Msg::setup_phaseCableInstall));
                log(T(Msg::setup_logCableStarted));
                log(T(Msg::setup_logCableWait, "minutes", std::to_wstring(cableSetupTimeoutMs(silent) / 60000)));
            }
        };
        const cable::Result r = cable::install(cable::kVbCablePack46, hooks);
        // A jelölő azt rögzíti, hogy a kábel telepítését mi indítottuk, és utána a kábel a gépen van
        if (cable::installedNow(r.outcome)) regWriteDword(HKEY_LOCAL_MACHINE, kAppKey, kCableMarker, 1);
        if (r.outcome == cable::Outcome::Installed) log(T(Msg::setup_cableInstalled));
        else if (r.outcome == cable::Outcome::InstalledUnclean) log(cableUncleanText(r, silent));
        else if (r.outcome == cable::Outcome::AlreadyInstalled) log(T(Msg::setup_cablePresent));
        else if (r.outcome == cable::Outcome::NoDevice) log(T(Msg::setup_logCableNoDevice, "url", cable::kVbCablePage));
        else if (cable::failed(r.outcome)) log(cableFailureText(r, silent));
        // Hibás vagy félbemaradt kábeltelepítés után is: a kábel eszköze akkor is megjelenhetett
        if (defaultdev::setupMayHaveRun(r.outcome)) {
            const defaultdev::KeepResult k = defaultdev::keepDefaults(devBefore, devOps);
            defaultsLost = k == defaultdev::KeepResult::Failed;
            if (k == defaultdev::KeepResult::Restored) log(T(Msg::setup_logDefaultsRestored));
            else if (defaultsLost) log(T(Msg::setup_defaultsNotRestored));
        }
        return r;
    }
};

// ------------------------------------------------------------------ eltávolítás
int runUninstall(bool silent) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring installDir = regReadString(HKEY_LOCAL_MACHINE, kAppKey, L"InstallDir");
    if (installDir.empty()) installDir = parentDir(self);

    // A Start menüből indítva az aktuális mappánk a telepítési mappa: amíg az, a mappa nem törölhető
    wchar_t sysDir[MAX_PATH] = {};
    const UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
    const bool haveSysDir = sysLen > 0 && sysLen < MAX_PATH && SetCurrentDirectoryW(sysDir);

    // Ha a telepítési mappából futunk, másolatból folytatjuk, hogy a saját fájlunk is törölhető legyen. A másolat
    // védett, csak rendszergazdának írható munkamappába kerül (verified_fetch.hpp), nem a felhasználó ideiglenes
    // mappájába: ott egy másik program a másolás és az indítás között kicserélhetné, és rendszergazdai jogon futna le.
    const std::wstring cmd = GetCommandLineW();
    if (cmd.find(L"/fromtemp") == std::wstring::npos) {
        fetch::WorkDir work;
        const std::wstring copy = work.create() ? work.file(L"Aqulify-uninstall.exe") : std::wstring();
        if (!copy.empty() && CopyFileW(self, copy.c_str(), TRUE)) {
            // A másolat megvárja a kilépésünket (/parent:<folyamatazonosító>), hogy a telepítési mappában lévő
            // példányunk már ne legyen használatban, amikor törölni kezd
            const std::wstring args = std::wstring(L"/uninstall /fromtemp /parent:") + std::to_wstring(GetCurrentProcessId()) +
                                      (silent ? L" /S" : L"");
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            // Az indítás a visszatérésig befejeződik, és megkapjuk a folyamat leíróját: így a másolat biztosan fut
            // (a fájlja használatban van), mielőtt a munkamappa megszűnésekor törölni próbálnánk
            sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
            sei.lpFile = copy.c_str();
            sei.lpParameters = args.c_str();
            sei.lpDirectory = haveSysDir ? sysDir : nullptr;
            sei.nShow = SW_SHOWNORMAL;
            // Sikeres indítás után a munkamappa megszűnésekor (itt, a kilépéskor) a futó másolat és a mappája
            // újraindításkori törlésre kerül; a bejegyzés útvonala csak rendszergazdának írható helyre mutat
            if (ShellExecuteExW(&sei)) {
                if (sei.hProcess) CloseHandle(sei.hProcess);
                return 0;
            }
        }
        // Védett mappa nélkül, vagy ha a másolat nem indult el, helyben folytatjuk (a felhasználó ideiglenes mappáját
        // nem használjuk): a saját, futó fájlunk ilyenkor nem törölhető, a záró üzenet megmondja, hogy a mappa a helyén maradt
    } else if (const size_t at = cmd.find(L"/parent:"); at != std::wstring::npos) {
        // Másolatként futunk: megvárjuk, amíg az indító példány kilép (legfeljebb 15 másodpercig)
        const DWORD parent = wcstoul(cmd.c_str() + at + 8, nullptr, 10);
        if (HANDLE p = parent ? OpenProcess(SYNCHRONIZE, FALSE, parent) : nullptr) {
            WaitForSingleObject(p, 15000);
            CloseHandle(p);
        }
    }

    if (!silent &&
        MessageBoxW(nullptr, T(Msg::uninst_confirm).c_str(), T(Msg::setup_uninstallName).c_str(), MB_ICONQUESTION | MB_YESNO) != IDYES) {
        return 1;
    }
    const bool removeData = savedDataRemovalWanted(silent, [] {   // végleges törlés: a „Nem” az alapértelmezett gomb
        return MessageBoxW(nullptr, T(Msg::uninst_removeData).c_str(), T(Msg::setup_uninstallName).c_str(),
                           MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2);
    });

    // A hangkábel nem az Aqulify része: nem távolítjuk el, és a gyártó eltávolítóját sem hívjuk. Ha a mi telepítőnk
    // tette fel, és még a gépen van, a záró üzenet megmondja, hol távolítható el. (A jelzőt a kAppKey törlése előtt olvassuk.)
    DWORD cableMarker = 0, markerSize = sizeof(cableMarker);
    const bool cableLeft = RegGetValueW(HKEY_LOCAL_MACHINE, kAppKey, kCableMarker, RRF_RT_REG_DWORD, nullptr, &cableMarker,
                                        &markerSize) == ERROR_SUCCESS &&
                           cableMarker == 1 && cable::vbCableInstalled();
    std::wstring cableName = regReadString(
        HKEY_LOCAL_MACHINE, (std::wstring(cable::kUninstallBase) + L"\\" + cable::kVbCableUninstallName).c_str(), L"DisplayName");
    if (cableName.empty()) cableName = L"VB-CABLE";

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Logger log = [](const std::wstring&) {};
    closeRunningEngine(joinPath(installDir, L"Aqulify.exe"));
    // Ami nem törölhető, és újraindításkori törlésre sem ütemezhető (a mappatörlő a Program Files ágain kívül nem
    // ütemez), vagy nem a várt helyén van, az a helyén marad: a záró üzenet felsorolja. Ide kerül az is, ami az
    // Equalizer APO mappáiban maradt (például a config.txt-ben a beillesztő sor).
    std::wstring leftBehind;
    std::vector<std::wstring> apoLeft;
    removeEqApoIntegration(log, &apoLeft);
    for (const auto& line : apoLeft) leftBehind += L"\n" + line;
    removeRemoteFirewallRules();

    auto removeDir = [&leftBehind](const std::wstring& d) {
        bool misplaced = false;
        if (!deleteTree(d, &misplaced)) leftBehind += L"\n" + leftBehindText(d, misplaced);
    };
    {   // a videó közös könyvtára a programmal együtt törlődik; a felhasználó saját példánya a mentett adatokkal
        const std::wstring shared = joinPath(knownFolder(FOLDERID_ProgramFiles), ee_analyzer::win::kVideoSubdir);
        bool misplaced = false;
        if (!video::uninstall(shared, &misplaced)) leftBehind += L"\n" + leftBehindText(shared, misplaced);
    }
    DeleteFileW(joinPath(knownFolder(FOLDERID_PublicDesktop), L"Aqulify.lnk").c_str());
    removeDir(joinPath(knownFolder(FOLDERID_CommonPrograms), L"Aqulify"));
    regDeleteValue(HKEY_CURRENT_USER, kRunKey, L"Aqulify");
    regDeleteValue(HKEY_LOCAL_MACHINE, kRunKey, L"Aqulify");
    unregisterOpenWith();
    regDeleteValue(HKEY_CURRENT_USER, L"Software\\Aqulify", L"ApoDevice");   // a motor jegyzi meg (az eszköz neve)
    regDeleteTree(HKEY_LOCAL_MACHINE, kUninstallKey);
    regDeleteTree(HKEY_LOCAL_MACHINE, kAppKey);
    // A telepítési mappából csak a saját fájljaink törlődnek (a csomag fájljai, az eltávolító, a régi verziók név
    // szerint ismert fájljai), utána a kiürült mappák. Ha a felhasználó egy meglévő mappájába telepített, a saját
    // fájljai megmaradnak, és a záró üzenet megnevezi a mappát.
    if (dirExists(installDir) && fileExists(joinPath(installDir, L"Aqulify.exe"))) {
        std::vector<std::wstring> own = { L"Uninstall.exe" };
        for (const auto& f : payloadIndex()) own.push_back(f.relPath);
        for (const wchar_t* f : kFormerFiles) own.push_back(f);
        const OwnRemoval rm = removeOwnFiles(installDir, own);
        if (rm.misplaced || rm.ownLeft) leftBehind += L"\n" + leftBehindText(installDir, rm.misplaced);
        if (rm.foreignLeft) leftBehind += L"\n" + T(Msg::uninst_foreignLeft, "path", installDir);
    }
    const RunningAs who = removeData ? runningAs() : RunningAs::Unknown;
    if (removeData)
        for (const auto& line : removeSavedData(savedDataParents(who))) leftBehind += L"\n" + line;
    CoUninitialize();
    if (!silent) {
        std::wstring done = T(Msg::uninst_done);
        if (!leftBehind.empty()) done += L"\n" + leftBehind;
        if (removeData && who != RunningAs::SignedInUser)   // a változós alak a felhasználó fiókjában a saját mappáját nyitja meg
            done += L"\n\n" + T(Msg::uninst_dataKept, "paths", L"%APPDATA%\\Aqulify\n%LOCALAPPDATA%\\Aqulify");
        if (cableLeft) {
            done += L"\n\n" + aq_i18n::fmtw(Msg::uninst_cableNote, { { "name", aq_i18n::narrow(cableName) },
                                                                    { "url", aq_i18n::narrow(std::wstring(cable::kVbCablePage)) } });
        }
        MessageBoxW(nullptr, done.c_str(), L"Aqulify", MB_ICONINFORMATION | MB_OK);
    }
    return 0;
}

// ------------------------------------------------------------------ varázsló ablak
enum Page { kWelcome, kOptions, kVideo, kCable, kProgress, kFinish };
enum Ctl : int {
    IDC_BACK = 1001, IDC_NEXT, IDC_CANCEL, IDC_BROWSE, IDC_DIR, IDC_CHK_APO, IDC_CHK_DLAPO, IDC_CHK_AUTO,
    IDC_CHK_DESK, IDC_CHK_LAUNCH, IDC_CHK_REBOOT, IDC_PROGRESS, IDC_LOG, IDC_PHASE, IDC_CHK_CABLE,
    IDC_CABLE_LINK, IDC_VIDEO_GET, IDC_VIDEO_HAVE, IDC_VIDEO_LATER, IDC_VIDEO_BROWSE
};
// Az ablak belső magassága és az alsó gombsor helye. A hangkábel saját oldala (a gyártó által kért sorokkal) és a
// leghosszabb záró szöveg szabja meg: 125% fölött a betűk kerekítése miatt a szöveg az aránynál több helyet kér, és a
// hosszabb nyelveknek 150%-on is el kell férniük. A többi oldal elrendezése ettől nem változik.
// Ha így nem fér el a munkaterületen (például 200%-os nagyításnál), az elrendezés arányosan kisebb lesz (wizard_layout.hpp).
constexpr int kClientW = 620;
constexpr int kClientH = 516;
constexpr int kButtonsY = kClientH - 46;
constexpr int kSeparatorY = kClientH - 58;
constexpr UINT WM_INST_LOG = WM_APP + 10;
constexpr UINT WM_INST_PROGRESS = WM_APP + 11;
constexpr UINT WM_INST_PHASE = WM_APP + 12;
constexpr UINT WM_INST_DONE = WM_APP + 13;
constexpr UINT WM_INST_SKIP = WM_APP + 14;   // wParam: látszik-e a „Kihagyás” gomb

/** Mi van már a gépen a videóhoz, és hol. */
struct VideoState { video::Places places; video::Found found; };

class Wizard {
public:
    int run(HINSTANCE inst) {
        inst_ = inst;
        opt_.installDir = defaultInstallDir();
        apo_ = detectEqApo();
        // A hangkábel oldala ARM64-en nem jelenik meg; ha a kábel már a gépen van, az oldal ezt írja ki ajánlat helyett
        cableOffered_ = !cable::isArm64Windows();
        cablePresence_ = cableOffered_ ? cable::cablePresence() : cable::Presence::Absent;
        // A videó könyvtárának keresése háttérben: egy meglévő példány végigolvasása 160 MB
        videoSearch_ = std::async(std::launch::async, [] {
            VideoState s;
            s.places = video::systemPlaces();
            s.found = video::find(s.places, aq_video::trustedLibs());
            return s;
        });

        // Az ablak férjen el a munkaterületen (a tálca fölött): nagy nagyításnál vagy kis képernyőn az egész
        // elrendezést a betűkkel együtt arányosan kisebbre vesszük, különben a gombsor a tálca alá kerülne.
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        RECT work{};
        if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) || work.right <= work.left || work.bottom <= work.top)
            work = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        {
            RECT nc{ 0, 0, 0, 0 };   // a keret (címsor, szegély) mérete: ez nem függ az elrendezés nagyításától
            AdjustWindowRect(&nc, style, FALSE);
            g_dpi = layout::fitDpi(g_dpi, kClientW, kClientH, nc.right - nc.left, nc.bottom - nc.top, work.right - work.left,
                                   work.bottom - work.top);
        }

        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
        ncm.lfMessageFont.lfHeight = -S(13);
        font_ = CreateFontIndirectW(&ncm.lfMessageFont);
        LOGFONTW big = ncm.lfMessageFont;
        big.lfHeight = -S(20);
        big.lfWeight = FW_SEMIBOLD;
        fontBig_ = CreateFontIndirectW(&big);
        LOGFONTW title = ncm.lfMessageFont;
        title.lfHeight = -S(24);
        title.lfWeight = FW_BOLD;
        fontTitle_ = CreateFontIndirectW(&title);

        icon_ = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(48), S(48), LR_DEFAULTCOLOR));
        HICON smallIcon = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                         GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Wizard::wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        wc.lpszClassName = L"AqulifySetupWnd";
        wc.hIcon = icon_;
        wc.hIconSm = smallIcon;
        RegisterClassExW(&wc);

        RECT r{ 0, 0, S(kClientW), S(kClientH) };
        AdjustWindowRect(&r, style, FALSE);
        const int w = r.right - r.left, h = r.bottom - r.top;
        hwnd_ = CreateWindowExW(0, wc.lpszClassName, T(Msg::setup_windowTitle).c_str(), style,
                                layout::centered(work.left, work.right - work.left, w),
                                layout::centered(work.top, work.bottom - work.top, h), w, h, nullptr, nullptr, inst, this);
        if (!hwnd_) return 1;
        createControls();
        showPage(kWelcome);
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_);

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(hwnd_, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (worker_.joinable()) worker_.join();
        return result_.ok ? 0 : 1;
    }

private:
    HWND add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, std::vector<HWND>* page,
             HFONT f = nullptr) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | style, S(x), S(y), S(w), S(h), hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst_, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f ? f : font_), TRUE);
        if (page) page->push_back(c);
        return c;
    }

    /** A hangkábel oldalának szövege; a gyártó címe kattintható. Ha a hivatkozás nem hozható létre, sima szövegként marad. */
    void addCableText(const std::wstring& text) {
        constexpr int kX = 28, kY = 144, kW = 564, kH = 118;
        const cable::PageText t = cable::splitPageText(text);
        HWND link = t.linked.empty() ? nullptr
                                     : add(WC_LINK, t.linked.c_str(), WS_TABSTOP | LWS_NOPREFIX, kX, kY, kW, kH, IDC_CABLE_LINK, nullptr);
        if (!link) {
            add(L"STATIC", text.c_str(), SS_LEFT, kX, kY, kW, kH, 0, &pCable_);
            return;
        }
        // A sima bekezdések magassága a betűtől és a nyelvtől függ: megmérjük, és egy üres sor után jön a hivatkozásos rész
        int top = 0;
        if (!t.plain.empty()) {
            RECT r{ 0, 0, S(kW), 0 }, line{ 0, 0, S(kW), 0 };
            HDC dc = GetDC(hwnd_);
            HGDIOBJ old = SelectObject(dc, font_);
            DrawTextW(dc, t.plain.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            DrawTextW(dc, L"A", -1, &line, DT_CALCRECT | DT_SINGLELINE);
            SelectObject(dc, old);
            ReleaseDC(hwnd_, dc);
            HWND plain = add(L"STATIC", t.plain.c_str(), SS_LEFT | SS_NOPREFIX, kX, kY, kW, kH, 0, &pCable_);
            SetWindowPos(plain, nullptr, 0, 0, S(kW), r.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            top = r.bottom + line.bottom;
        }
        SetWindowPos(link, nullptr, S(kX), S(kY) + top, S(kW), S(kH) - top, SWP_NOZORDER | SWP_NOACTIVATE);
        pCable_.push_back(link);
    }

    void createControls() {
        // Közös gombok
        btnBack_ = add(L"BUTTON", T(Msg::btn_back).c_str(), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 300, kButtonsY, 96, 30, IDC_BACK, nullptr);
        btnNext_ = add(L"BUTTON", T(Msg::btn_next).c_str(), WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 402, kButtonsY, 96, 30, IDC_NEXT, nullptr);
        btnCancel_ = add(L"BUTTON", T(Msg::btn_cancel).c_str(), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 510, kButtonsY, 96, 30, IDC_CANCEL, nullptr);

        // 1. Üdvözlés
        add(L"STATIC", T(Msg::setup_welcomeTitle).c_str(), SS_LEFT, 28, 104, 560, 32, 0, &pWelcome_, fontBig_);
        // A fordítások hossza eltér: a szövegek és a jelölőnégyzetek több sorba is törhetnek
        add(L"STATIC", T(Msg::setup_welcomeText).c_str(), SS_LEFT, 28, 144, 560, 150, 0, &pWelcome_);
        lblApoStatus_ = add(L"STATIC", L"", SS_LEFT, 28, 300, 560, 80, 0, &pWelcome_);

        // 2. Beállítások
        add(L"STATIC", T(Msg::setup_dirLabel).c_str(), SS_LEFT, 28, 104, 300, 20, 0, &pOptions_);
        edDir_ = add(L"EDIT", opt_.installDir.c_str(), WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 28, 126, 460, 26, IDC_DIR, &pOptions_);
        add(L"BUTTON", T(Msg::setup_browse).c_str(), WS_TABSTOP | BS_PUSHBUTTON, 496, 125, 96, 28, IDC_BROWSE, &pOptions_);
        chkApo_ = add(L"BUTTON", T(Msg::setup_chkApo).c_str(),
                      WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 28, 164, 570, 34, IDC_CHK_APO, &pOptions_);
        chkDlApo_ = add(L"BUTTON", T(Msg::setup_chkDlApo).c_str(),
                        WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 48, 200, 550, 34, IDC_CHK_DLAPO, &pOptions_);
        chkAuto_ = add(L"BUTTON", T(Msg::setup_chkAuto).c_str(), WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 28, 238,
                       570, 34, IDC_CHK_AUTO, &pOptions_);
        chkDesk_ = add(L"BUTTON", T(Msg::setup_chkDesk).c_str(), WS_TABSTOP | BS_AUTOCHECKBOX, 28, 274, 570, 24, IDC_CHK_DESK, &pOptions_);
        lblOptNote_ = add(L"STATIC", L"", SS_LEFT, 28, 306, 570, 80, 0, &pOptions_);
        SendMessageW(chkApo_, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(chkDlApo_, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(chkAuto_, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(chkDesk_, BM_SETCHECK, BST_CHECKED, 0);

        // 2b. Hangkábel (VB-CABLE) – nem kötelező; a jelölőnégyzet alapból üres. A gyártó kérése: az eredet
        // (www.vb-cable.com) és a „donationware” mondat szó szerint látsszon.
        add(L"STATIC", T(Msg::setup_cableTitle).c_str(), SS_LEFT, 28, 104, 560, 32, 0, &pCable_, fontBig_);
        // Ha a kábel be van jegyezve, de hangeszköze nincs: nem azt írjuk, hogy nincs teendő, hanem hogy újraindítás
        // kell, és az újratelepítés is választható marad
        const bool noDevice = cablePresence_ == cable::Presence::NoDevice;
        addCableText(T(noDevice ? Msg::setup_cableNoDevice : Msg::setup_cableText, "url", cable::kVbCablePage));
        chkCable_ = add(L"BUTTON", T(noDevice ? Msg::setup_chkCableAgain : Msg::setup_chkCable).c_str(),
                        WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 28, 266, 570, 34, IDC_CHK_CABLE, &pCable_);
        lblCablePresent_ = add(L"STATIC", T(Msg::setup_cablePresent).c_str(), SS_LEFT, 28, 272, 564, 24, 0, &pCable_);
        const std::wstring cableNote = aq_i18n::fmtw(
            Msg::setup_cableNote, { { "donation", aq_i18n::narrow(std::wstring(cable::kVbCableDonationLine)) },
                                    { "licence", "vb-audio.com/Services/licensing.htm" } });
        lblCableNote_ = add(L"STATIC", cableNote.c_str(), SS_LEFT, 28, 306, 564, 138, 0, &pCable_);

        createVideoPage();

        // 3. Folyamat
        lblPhase_ = add(L"STATIC", T(Msg::setup_preparing).c_str(), SS_LEFT, 28, 104, 570, 22, IDC_PHASE, &pProgress_);
        prog_ = add(PROGRESS_CLASSW, L"", 0, 28, 132, 564, 20, IDC_PROGRESS, &pProgress_);
        SendMessageW(prog_, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        lstLog_ = add(L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_HSCROLL | LBS_NOINTEGRALHEIGHT | LBS_NOSEL, 28, 164, 564,
                      kSeparatorY - 170, IDC_LOG, &pProgress_);
        SendMessageW(lstLog_, LB_SETHORIZONTALEXTENT, S(1600), 0);

        // 4. Befejezés
        lblFinTitle_ = add(L"STATIC", L"", SS_LEFT, 28, 104, 560, 32, 0, &pFinish_, fontBig_);
        lblFinText_ = add(L"STATIC", L"", SS_LEFT, 28, 144, 560, kSeparatorY - 214, 0, &pFinish_);
        chkLaunch_ = add(L"BUTTON", T(Msg::setup_chkLaunch).c_str(), WS_TABSTOP | BS_AUTOCHECKBOX, 28, kSeparatorY - 68, 560, 24,
                         IDC_CHK_LAUNCH, &pFinish_);
        chkReboot_ = add(L"BUTTON", T(Msg::setup_chkReboot).c_str(),
                         WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 28, kSeparatorY - 42, 560, 34, IDC_CHK_REBOOT, &pFinish_);
        SendMessageW(chkLaunch_, BM_SETCHECK, BST_CHECKED, 0);
        updateApoTexts();
    }

    /** A sima betűvel írt szöveg magassága képpontban, a megadott (tervezési egységben értett) szélességen tördelve. */
    int textHeight(const std::wstring& text, int w) const {
        RECT r{ 0, 0, S(w), 0 };
        HDC dc = GetDC(hwnd_);
        HGDIOBJ old = SelectObject(dc, font_);
        DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(hwnd_, dc);
        return r.bottom;
    }

    /** 2c. Videó: csak akkor jelenik meg, ha a könyvtár nincs a gépen. A hosszabb bevezető a többi sort lejjebb tolja. */
    void createVideoPage() {
        using namespace layout;
        const aq_video::TrustedLib& lib = aq_video::trustedLibs().front();
        const auto mb = [](uint64_t bytes) { return std::to_string((bytes + 500000) / 1000000); };
        add(L"STATIC", T(Msg::setup_videoTitle).c_str(), SS_LEFT, 28, 104, 560, 32, 0, &pVideo_, fontBig_);
        const std::wstring text = T(Msg::setup_videoText);
        const int h = MulDiv(textHeight(text, kVideoW), 96, g_dpi) + 1, dy = std::max(0, h - kVideoTextH);
        add(L"STATIC", text.c_str(), SS_LEFT | SS_NOPREFIX, 28, kVideoTextY, kVideoW, std::max(h, kVideoTextH), 0, &pVideo_);
        radGet_ = add(L"BUTTON", T(Msg::setup_videoGet).c_str(), WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 28, 194 + dy, kVideoW, kVideoRadioH, IDC_VIDEO_GET, &pVideo_);
        const std::wstring info = aq_i18n::fmtw(Msg::setup_videoGetInfo, { { "mb", mb(lib.zipBytes) }, { "disk", mb(lib.bytes) }, { "source", lib.source }, { "license", lib.license } });
        lblGetInfo_ = add(L"STATIC", info.c_str(), SS_LEFT | SS_NOPREFIX, kVideoInfoX, 219 + dy, kVideoInfoW, kVideoInfoH, 0, &pVideo_);
        radHave_ = add(L"BUTTON", T(Msg::setup_videoHave).c_str(), BS_AUTORADIOBUTTON, 28, 252 + dy, kVideoHaveW, kVideoRadioH, IDC_VIDEO_HAVE, &pVideo_);
        lblHaveInfo_ = add(L"STATIC", aq_video::package::widen(lib.zipName).c_str(), SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, kVideoInfoX, 277 + dy, kVideoInfoW, kVideoInfoH, 0, &pVideo_);
        radLater_ = add(L"BUTTON", T(Msg::setup_videoLater).c_str(), BS_AUTORADIOBUTTON, 28, 310 + dy, kVideoW, kVideoRadioH, IDC_VIDEO_LATER, &pVideo_);
        btnVideoBrowse_ = add(L"BUTTON", T(Msg::setup_browse).c_str(), WS_TABSTOP | WS_GROUP | WS_DISABLED | BS_PUSHBUTTON, 496, 250 + dy, 96, 28, IDC_VIDEO_BROWSE, &pVideo_);
        add(L"STATIC", T(Msg::setup_videoNote).c_str(), SS_LEFT | SS_NOPREFIX, 28, kVideoNoteY + dy, kVideoW, kSeparatorY - kVideoNoteY - dy - 6, 0, &pVideo_);
        SendMessageW(radGet_, BM_SETCHECK, BST_CHECKED, 0);
    }

    bool checked(HWND c) const { return SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED; }

    /** A keresés eredménye; az első híváskor megvárja (a Beállítások oldalig rendszerint kész). */
    const VideoState& videoState() {
        if (videoSearch_.valid()) {
            const HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
            video_ = videoSearch_.get();
            SetCursor(old);
        }
        return video_;
    }
    /** Kérdezünk-e: csak hiányzó könyvtárnál, és ha korábban nem a „Később” volt a válasz. */
    bool videoAsked() { return videoState().found.kind == video::Found::Kind::None && !video::chosenLater(); }

    /** A letöltött ZIP kiválasztása; azonnal kiderül, hogy a várt fájl-e. */
    void browseVideo() {
        IFileOpenDialog* dlg = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, reinterpret_cast<void**>(&dlg)))) return;
        const COMDLG_FILTERSPEC zip{ L"ZIP", L"*.zip" };
        dlg->SetFileTypes(1, &zip);
        IShellItem* start = nullptr;
        if (!videoState().places.downloads.empty() && SUCCEEDED(SHCreateItemFromParsingName(videoState().places.downloads.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
            dlg->SetDefaultFolder(start);
            start->Release();
        }
        if (SUCCEEDED(dlg->Show(hwnd_))) {
            IShellItem* item = nullptr;
            PWSTR path = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    std::string why;
                    const std::wstring p = path, name = std::filesystem::path(p).filename().wstring();
                    const HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
                    const bool good = aq_video::checkPackage(p, aq_video::trustedLibs(), why) == aq_video::PackageResult::Ok;
                    SetCursor(old);
                    videoFile_ = good ? p : std::wstring();
                    SetWindowTextW(lblHaveInfo_, (good ? T(Msg::setup_videoPickOk, "file", name)
                                                       : T(Msg::setup_videoPickWrong, "file", aq_video::package::widen(aq_video::trustedLibs().front().zipName))).c_str());
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }

    void updateApoTexts() {
        std::wstring st;
        if (apo_.installed) {
            st = T(Msg::setup_apoInstalled, "path", apo_.installPath);
        } else if (apo_.incomplete) {
            st = T(Msg::setup_apoIncomplete, "path", apo_.installPath);
        } else {
            st = T(Msg::setup_apoMissing);
        }
        SetWindowTextW(lblApoStatus_, st.c_str());
        // Hiányos telepítésnél ugyanaz a védett letöltés az újratelepítést kínálja
        SetWindowTextW(chkDlApo_, T(apo_.incomplete ? Msg::setup_chkReinstallApo : Msg::setup_chkDlApo).c_str());
        ShowWindow(chkDlApo_, (!apo_.installed && page_ == kOptions) ? SW_SHOW : SW_HIDE);
        std::wstring note = apo_.installed ? T(Msg::setup_noteInstalled) : T(Msg::setup_noteMissing);
        SetWindowTextW(lblOptNote_, note.c_str());
    }

    void showPage(Page p) {
        page_ = p;
        for (auto* v : { &pWelcome_, &pOptions_, &pVideo_, &pCable_, &pProgress_, &pFinish_ })
            for (HWND c : *v) ShowWindow(c, SW_HIDE);
        std::vector<HWND>& cur = p == kWelcome ? pWelcome_ : p == kOptions ? pOptions_ : p == kVideo ? pVideo_ : p == kCable ? pCable_
                                 : p == kProgress ? pProgress_ : pFinish_;
        for (HWND c : cur) ShowWindow(c, SW_SHOW);
        if (p == kOptions) updateApoTexts();
        if (p == kCable) {
            // Ha a kábel működő hangeszközzel már a gépen van, ajánlat helyett ezt írjuk ki
            const bool working = cablePresence_ == cable::Presence::Working;
            ShowWindow(chkCable_, working ? SW_HIDE : SW_SHOW);
            ShowWindow(lblCablePresent_, working ? SW_SHOW : SW_HIDE);
            ShowWindow(lblCableNote_, working ? SW_HIDE : SW_SHOW);
        }
        if (p == kFinish) ShowWindow(chkReboot_, rebootSuggested() ? SW_SHOW : SW_HIDE);
        if (p == kFinish) ShowWindow(chkLaunch_, result_.ok ? SW_SHOW : SW_HIDE);

        // A telepítés az utolsó beállító oldalról indul: ez a hangkábel oldala, ha megjelenik, különben a videóé vagy a Beállítások
        const bool lastBeforeInstall = p == kCable || (!cableOffered_ && (p == kVideo || (p == kOptions && !videoAsked())));
        EnableWindow(btnBack_, p == kOptions || p == kVideo || p == kCable);
        ShowWindow(btnBack_, p == kFinish || p == kProgress ? SW_HIDE : SW_SHOW);
        SetWindowTextW(btnNext_, (lastBeforeInstall ? T(Msg::btn_install) : p == kFinish ? T(Msg::btn_finish) : T(Msg::btn_next)).c_str());
        SetWindowPos(btnNext_, nullptr, S(p == kFinish ? 510 : 402), S(kButtonsY), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        EnableWindow(btnNext_, p != kProgress);
        ShowWindow(btnCancel_, p == kFinish ? SW_HIDE : SW_SHOW);
        EnableWindow(btnCancel_, p != kProgress);
        InvalidateRect(hwnd_, nullptr, TRUE);
    }

    void browse() {
        IFileOpenDialog* dlg = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                                    reinterpret_cast<void**>(&dlg)))) return;
        DWORD fl = 0;
        dlg->GetOptions(&fl);
        dlg->SetOptions(fl | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(T(Msg::setup_browseTitle).c_str());
        if (SUCCEEDED(dlg->Show(hwnd_))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    std::wstring p = path;
                    CoTaskMemFree(path);
                    if (p.find(L"Aqulify") == std::wstring::npos) p = joinPath(p, L"Aqulify");
                    SetWindowTextW(edDir_, p.c_str());
                }
                item->Release();
            }
        }
        dlg->Release();
    }

    /** A Beállítások oldal értékeinek átvétele; hamis, ha a telepítési mappa nem érvényes (az oldalon maradunk). */
    bool readOptions() {
        wchar_t buf[MAX_PATH * 2];
        GetWindowTextW(edDir_, buf, MAX_PATH * 2);
        opt_.installDir = buf;
        while (!opt_.installDir.empty() && (opt_.installDir.back() == L'\\' || opt_.installDir.back() == L' ')) opt_.installDir.pop_back();
        if (opt_.installDir.size() < 4) {
            MessageBoxW(hwnd_, T(Msg::setup_invalidDir).c_str(), L"Aqulify", MB_ICONWARNING);
            return false;
        }
        opt_.integrateApo = SendMessageW(chkApo_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        opt_.downloadApo = SendMessageW(chkDlApo_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        opt_.autostart = SendMessageW(chkAuto_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        opt_.desktopIcon = SendMessageW(chkDesk_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        return true;
    }

    /** Újraindítást akkor ajánlunk, ha most települt az Equalizer APO vagy a hangkábel. */
    bool rebootSuggested() const { return result_.apoInstalledNow || cable::installedNow(result_.cable.outcome); }

    void startInstall() {
        // A hangkábelt csak a saját oldalán bejelölt négyzet kéri; ha az oldal nem jelent meg, vagy a kábel már megvan, nem
        opt_.installCable = cableOffered_ && cablePresence_ != cable::Presence::Working &&
                            SendMessageW(chkCable_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const VideoState& v = videoState();
        opt_.videoShared = v.places.shared;
        opt_.videoFound = v.found;
        opt_.videoFile = videoFile_;
        opt_.video = v.found.kind != video::Found::Kind::None ? video::Mode::UseFound
                     : !videoAsked()                          ? video::Mode::None
                     : checked(radHave_)                      ? video::Mode::File
                     : checked(radLater_)                     ? video::Mode::Later
                                                              : video::Mode::Download;
        showPage(kProgress);

        HWND h = hwnd_;
        worker_ = std::thread([this, h] {
            Installer ins;
            ins.log = [h](const std::wstring& s) { PostMessageW(h, WM_INST_LOG, 0, reinterpret_cast<LPARAM>(new std::wstring(s))); };
            ins.progress = [h](int p) { PostMessageW(h, WM_INST_PROGRESS, static_cast<WPARAM>(p), 0); };
            ins.phase = [h](const std::wstring& s) { PostMessageW(h, WM_INST_PHASE, 0, reinterpret_cast<LPARAM>(new std::wstring(s))); };
            ins.videoStop = &videoStop_;
            ins.canSkip = [h](bool on) { PostMessageW(h, WM_INST_SKIP, on, 0); };
            auto* r = new Result(ins.run(opt_));
            PostMessageW(h, WM_INST_DONE, 0, reinterpret_cast<LPARAM>(r));
        });
    }

    void finish() {
        if (result_.ok && IsWindowVisible(chkReboot_) && SendMessageW(chkReboot_, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            DestroyWindow(hwnd_);
            HANDLE tok;
            if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
                TOKEN_PRIVILEGES tp{};
                LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
                tp.PrivilegeCount = 1;
                tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
                CloseHandle(tok);
            }
            ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_INSTALLATION | SHTDN_REASON_FLAG_PLANNED);
            return;
        }
        if (result_.ok && SendMessageW(chkLaunch_, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            launchUnelevated(joinPath(opt_.installDir, L"Aqulify.exe"), L"");
        }
        DestroyWindow(hwnd_);
    }

    void paintBanner(HDC dc) {
        RECT rc;
        GetClientRect(hwnd_, &rc);
        const int bh = S(84);
        // Átmenetes sáv (mélykék -> lila), mint az ikon háttere
        for (int x = 0; x < rc.right; x += 2) {
            const double t = static_cast<double>(x) / rc.right;
            HBRUSH b = CreateSolidBrush(RGB(14 + static_cast<int>(44 * t), 22 + static_cast<int>(12 * t), 40 + static_cast<int>(52 * t)));
            RECT r{ x, 0, x + 2, bh };
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        if (icon_) DrawIconEx(dc, S(20), (bh - S(48)) / 2, icon_, S(48), S(48), 0, nullptr, DI_NORMAL);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        HGDIOBJ old = SelectObject(dc, fontTitle_);
        RECT tr{ S(84), S(14), rc.right - S(20), S(46) };
        DrawTextW(dc, L"Aqulify", -1, &tr, DT_LEFT | DT_SINGLELINE);
        SelectObject(dc, font_);
        SetTextColor(dc, RGB(120, 220, 255));
        const std::wstring sub = T(page_ == kWelcome ? Msg::setup_subWelcome
                                   : page_ == kOptions ? Msg::setup_subOptions
                                   : page_ == kVideo ? Msg::setup_videoTitle
                                   : page_ == kCable ? Msg::setup_subCable
                                   : page_ == kProgress ? Msg::setup_subProgress
                                   : Msg::setup_subFinish);
        RECT sr{ S(86), S(48), rc.right - S(20), S(72) };
        DrawTextW(dc, sub.c_str(), -1, &sr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        SetTextColor(dc, RGB(150, 150, 160));
        RECT vr{ rc.right - S(200), S(56), rc.right - S(16), S(78) };
        std::wstring v = std::wstring(L"v") + kVersion;
        DrawTextW(dc, v.c_str(), -1, &vr, DT_RIGHT | DT_SINGLELINE);
        SelectObject(dc, old);
        // elválasztó a gombsor felett
        HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DLIGHT));
        HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, 0, S(kSeparatorY), nullptr);
        LineTo(dc, rc.right, S(kSeparatorY));
        SelectObject(dc, op);
        DeleteObject(pen);
    }

    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd_, &ps);
                paintBanner(dc);
                EndPaint(hwnd_, &ps);
                return 0;
            }
            case WM_CTLCOLORSTATIC: {
                HDC dc = reinterpret_cast<HDC>(wp);
                SetBkColor(dc, GetSysColor(COLOR_WINDOW));
                if (const HWND c = reinterpret_cast<HWND>(lp); c == lblGetInfo_ || c == lblHaveInfo_) SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
            }
            case WM_NOTIFY: {
                // Kattintás vagy Enter a gyártó címén. Ha a böngésző nem nyitható meg normál joggal, nem történik semmi:
                // a cím az oldalon olvasható marad
                const NMHDR* n = reinterpret_cast<const NMHDR*>(lp);
                if (n->idFrom == IDC_CABLE_LINK && (n->code == NM_CLICK || n->code == NM_RETURN))
                    shellOpenUnelevated(cable::kVbCableUrl, L"", L"");
                return 0;
            }
            case WM_COMMAND:
                switch (LOWORD(wp)) {
                    case IDC_NEXT:
                        if (page_ == kWelcome) showPage(kOptions);
                        else if (page_ == kOptions) {
                            if (!readOptions()) return 0;
                            if (videoAsked()) showPage(kVideo);
                            else if (cableOffered_) showPage(kCable);
                            else startInstall();
                        } else if (page_ == kVideo) {
                            if (checked(radHave_) && videoFile_.empty()) browseVideo();   // fájl nélkül nem megyünk tovább
                            if (checked(radHave_) && videoFile_.empty()) return 0;
                            if (cableOffered_) showPage(kCable);
                            else startInstall();
                        } else if (page_ == kCable) startInstall();
                        else if (page_ == kFinish) finish();
                        return 0;
                    case IDC_BACK:
                        if (page_ == kOptions) showPage(kWelcome);
                        else if (page_ == kVideo) showPage(kOptions);
                        else if (page_ == kCable) showPage(videoAsked() ? kVideo : kOptions);
                        return 0;
                    case IDC_CANCEL:
                        if (page_ == kProgress) {   // ilyenkor ez a „Kihagyás”: csak a videócsomag letöltése alatt él
                            EnableWindow(btnCancel_, FALSE);
                            videoStop_.cancel();
                        } else if (page_ != kProgress &&
                            MessageBoxW(hwnd_, T(Msg::setup_cancelConfirm).c_str(), L"Aqulify", MB_ICONQUESTION | MB_YESNO) == IDYES)
                            DestroyWindow(hwnd_);
                        return 0;
                    case IDC_BROWSE: browse(); return 0;
                    case IDC_VIDEO_GET: case IDC_VIDEO_HAVE: case IDC_VIDEO_LATER:
                        EnableWindow(btnVideoBrowse_, checked(radHave_));
                        return 0;
                    case IDC_VIDEO_BROWSE: browseVideo(); return 0;
                    case IDC_CHK_APO:
                        EnableWindow(chkDlApo_, SendMessageW(chkApo_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        return 0;
                }
                break;
            case WM_INST_LOG: {
                std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lp));
                const LRESULT i = SendMessageW(lstLog_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s->c_str()));
                SendMessageW(lstLog_, LB_SETTOPINDEX, static_cast<WPARAM>(i), 0);
                return 0;
            }
            case WM_INST_PHASE: {
                std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lp));
                SetWindowTextW(lblPhase_, s->c_str());
                return 0;
            }
            case WM_INST_PROGRESS:
                SendMessageW(prog_, PBM_SETPOS, wp, 0);
                return 0;
            case WM_INST_SKIP:
                SetWindowTextW(btnCancel_, T(wp ? Msg::btn_skip : Msg::btn_cancel).c_str());
                EnableWindow(btnCancel_, wp != 0);
                return 0;
            case WM_INST_DONE: {
                std::unique_ptr<Result> r(reinterpret_cast<Result*>(lp));
                result_ = *r;
                if (worker_.joinable()) worker_.join();
                if (result_.ok) {
                    SetWindowTextW(lblFinTitle_, T(Msg::setup_doneTitle).c_str());
                    std::wstring t = !result_.apoConfigLink.empty()
                                         ? T(result_.apoOldPluginLeft ? Msg::setup_doneApoConfigLinkOld : Msg::setup_doneApoConfigLink,
                                             "path", result_.apoConfigLink)
                                         : T(result_.pluginNeedsReboot ? Msg::setup_donePluginReboot
                                             : result_.apoIntegrated ? Msg::setup_doneIntegrated
                                             : result_.apoIncomplete ? Msg::setup_doneApoIncomplete
                                             : Msg::setup_doneAnalyzer);
                    t += L"\n\n";
                    // A hangkábel sora (ha kérték): települt, vagy miért nem – a tényleges eredmény szerint
                    std::wstring cableLine;
                    if (result_.cable.outcome == cable::Outcome::Installed) cableLine = T(Msg::setup_cableInstalled);
                    else if (result_.cable.outcome == cable::Outcome::InstalledUnclean) cableLine = cableUncleanText(result_.cable, false);
                    else if (cable::failed(result_.cable.outcome)) cableLine = cableFailureText(result_.cable, false);
                    if (result_.defaultsLost) cableLine += L"\n" + T(Msg::setup_defaultsNotRestored);
                    if (result_.apoInstalledNow) t += T(Msg::setup_doneReboot) + L"\n";
                    if (!cableLine.empty()) t += cableLine + L"\n";
                    if (const std::wstring v = videoText(result_.video); !v.empty()) t += v + L"\n";
                    if (result_.apoInstalledNow || !cableLine.empty() || result_.video != video::Outcome::NotRequested) t += L"\n";
                    // Ha több lépés is meghiúsult (pl. internet nélkül), a hibák fontosabbak a tálcáról szóló tudnivalónál
                    if (const std::wstring all = t + T(Msg::setup_doneTray); textHeight(all, layout::kFinishTextW) <= S(kSeparatorY - 214)) t = all;
                    SetWindowTextW(lblFinText_, t.c_str());
                    if (cable::installedNow(result_.cable.outcome))
                        SetWindowTextW(chkReboot_, T(Msg::setup_chkRebootCable).c_str());
                    if (rebootSuggested()) {
                        SendMessageW(chkReboot_, BM_SETCHECK, BST_CHECKED, 0);
                        SendMessageW(chkLaunch_, BM_SETCHECK, BST_UNCHECKED, 0);
                    }
                } else {
                    SetWindowTextW(lblFinTitle_, T(Msg::setup_failTitle).c_str());
                    SetWindowTextW(lblFinText_, (result_.message + L"\n\n" + T(Msg::setup_failDetails)).c_str());
                }
                showPage(kFinish);
                return 0;
            }
            case WM_CLOSE:
                if (page_ == kProgress) return 0;
                if (page_ == kFinish ||
                    MessageBoxW(hwnd_, T(Msg::setup_cancelConfirm).c_str(), L"Aqulify", MB_ICONQUESTION | MB_YESNO) == IDYES)
                    DestroyWindow(hwnd_);
                return 0;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }

    static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            static_cast<Wizard*>(cs->lpCreateParams)->hwnd_ = h;
        }
        auto* self = reinterpret_cast<Wizard*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        return self ? self->handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
    }

    std::future<VideoState> videoSearch_;
    VideoState video_;
    aq_video::FetchStop videoStop_;
    std::wstring videoFile_;   // a kiválasztott és jónak talált ZIP
    HWND radGet_{}, radHave_{}, radLater_{}, lblGetInfo_{}, lblHaveInfo_{}, btnVideoBrowse_{};

    HINSTANCE inst_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr, fontBig_ = nullptr, fontTitle_ = nullptr;
    HICON icon_ = nullptr;
    Page page_ = kWelcome;
    Options opt_;
    EqApoInfo apo_;
    Result result_;
    std::thread worker_;
    std::vector<HWND> pWelcome_, pOptions_, pVideo_, pCable_, pProgress_, pFinish_;
    bool cableOffered_ = false;
    cable::Presence cablePresence_ = cable::Presence::Absent;
    HWND chkCable_{}, lblCablePresent_{}, lblCableNote_{};
    HWND btnBack_{}, btnNext_{}, btnCancel_{}, edDir_{}, chkApo_{}, chkDlApo_{}, chkAuto_{}, chkDesk_{}, lblOptNote_{};
    HWND lblApoStatus_{}, lblPhase_{}, prog_{}, lstLog_{}, lblFinTitle_{}, lblFinText_{}, chkLaunch_{}, chkReboot_{};
};

bool hasSwitch(const std::wstring& cmd, const wchar_t* sw) {
    std::wstring low = cmd, s = sw;
    for (auto& c : low) c = static_cast<wchar_t>(towlower(c));
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return low.find(s) != std::wstring::npos;
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    HDC dc = GetDC(nullptr);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_LINK_CLASS };
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // Nyelv: a felületen korábban választott (frissítéskor), különben a Windows megjelenítési nyelve
    aq_i18n::init();

    const std::wstring cmd = GetCommandLineW();
    const bool silent = hasSwitch(cmd, L" /s");
    int rc = 0;
    if (hasSwitch(cmd, L"/uninstall")) {
        rc = runUninstall(silent);
    } else if (silent) {
        Options opt;
        opt.installDir = silentInstallDir(cmd, defaultInstallDir());
        if (opt.installDir.empty()) {   // használhatatlan /D=: nem telepítünk máshová
            CoUninitialize();
            return 1;
        }
        opt.integrateApo = !hasSwitch(cmd, L"/noapo");
        opt.downloadApo = hasSwitch(cmd, L"/downloadapo");
        // A hangkábelt csak a pontos, önálló /DOWNLOADCABLE kapcsoló kéri (útvonalrész vagy részszó nem)
        opt.installCable = cable::cableRequested(cmd);
        opt.desktopIcon = false;
        opt.silent = true;
        // Frissítés (már telepítve): az automatikus indítás és az asztali ikon a felhasználó eddigi választása szerint marad
        if (fileExists(joinPath(opt.installDir, L"Aqulify.exe"))) {
            opt.autostart = !regReadString(HKEY_CURRENT_USER, kRunKey, L"Aqulify").empty();
            opt.desktopIcon = fileExists(joinPath(knownFolder(FOLDERID_PublicDesktop), L"Aqulify.lnk"));
        }
        Installer ins;
        ins.log = [](const std::wstring&) {};
        ins.progress = [](int) {};
        ins.phase = [](const std::wstring&) {};
        const Result r = ins.run(opt);
        // 2: az Aqulify települt, de a kifejezetten kért hangkábel most nem használható (hiba, ARM64-en nem támogatott,
        // vagy be van jegyezve, de hangeszköze nincs: újraindítás kell)
        const bool cableMissing = opt.installCable && (cable::failed(r.cable.outcome) || r.cable.outcome == cable::Outcome::Unsupported ||
                                                       r.cable.outcome == cable::Outcome::NoDevice);
        rc = !r.ok ? 1 : cableMissing ? 2 : 0;
        // /launch (egykattintásos frissítés a motorból): utána az Aqulify újraindul, a felhasználó normál jogaival
        if (r.ok && hasSwitch(cmd, L"/launch")) launchUnelevated(joinPath(opt.installDir, L"Aqulify.exe"), L"");
    } else {
        // Egyszerre csak egy telepítő fusson
        HANDLE m = CreateMutexW(nullptr, TRUE, L"Global\\AqulifySetup");
        if (m && GetLastError() == ERROR_ALREADY_EXISTS) {
            MessageBoxW(nullptr, T(Msg::setup_alreadyRunning).c_str(), L"Aqulify", MB_ICONINFORMATION);
            return 1;
        }
        Wizard w;
        rc = w.run(inst);
        if (m) CloseHandle(m);
    }
    CoUninitialize();
    return rc;
}
