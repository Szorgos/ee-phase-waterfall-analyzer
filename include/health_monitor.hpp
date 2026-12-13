#pragma once
/**
 * @file health_monitor.hpp
 * @brief A motor őrszála és helyi állapotfájlja (beépített hibajelentés, 1. szakasz: H1, R2, H3 alapja).
 *
 * - Őrszál: 100 ms-onként ellenőrzi a szívveréseket (watchdog.hpp). Ha egy szál a küszöbnél (alap 5 s) tovább nem
 *   jelez, a motor naplójába ír (szál, mióta, utolsó címke), és azonnal frissíti az állapotfájlt. A megfigyelt szálak
 *   zárait nem veszi fel; a motorból csak a neki átadott (setSection) másolatokat olvassa.
 * - Állapotfájl: <diag>/state.json, 10 s-onként és változáskor (átmeneti fájl + átnevezés): verzió, platform,
 *   csomagtípus, szívverések, beragadások, CPU / memória, a motor által átadott részek (lejátszási út, audio_opts,
 *   hangkártyák).
 * - „Rendben leállt” jel: a <diag>/running fájl induláskor létrejön, rendes leálláskor (stopClean) törlődik. Ha
 *   induláskor megvan, az előző futás rendellenesen ért véget: az előző állapotból, az összeomlás-jelből és a napló
 *   utolsó ~200 sorából helyi jelentés készül (<diag>/previous-run.json és .txt). Küldés nincs (3. szakasz).
 * - Kikapcsolt beállításnál (errorReports = false) a jelentés csak helyben él, és a következő rendes indításkor
 *   törlődik; bekapcsolva a küldésig (3. szakasz) megmarad.
 * - Az őrszem csak figyel és jelent: nem öl szálat, nem indít újra semmit.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "crash_handler.hpp"
#include "error_report.hpp"
#include "mini_json.hpp"
#include "watchdog.hpp"

#ifdef _WIN32
#include <psapi.h>
#else
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>
#include <streambuf>
#include <iostream>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#endif

namespace aq::health {

namespace fs = std::filesystem;

#ifndef _WIN32
/**
 * Linux / macOS: a motor szabványos kimenetének (std::cout, std::cerr) tükre a <diag>/engine.log-ba, soronként
 * (szálanként külön sorpufferrel). A napló tetején minden indulás egy kLogBanner sorral kezdődik.
 * Kikapcsolt beállításnál indításkor csak az előző futás marad meg (a régebbiek törlődnek); bekapcsolva 1 MB-onként
 * forog (engine.log.1).
 */
class LogTee : public std::streambuf {
public:
    static bool install(const fs::path& path, bool keepOnlyLastRun, size_t maxBytes = 1024 * 1024) {
        File& f = file();
        std::lock_guard<std::mutex> lk(f.m);
        if (f.fd.load() >= 0) return true;
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        if (keepOnlyLastRun) {
            std::string data = report::detail::readAll(path, 4 * 1024 * 1024);
            const size_t b = data.rfind(report::kLogBanner);
            if (b != std::string::npos) {
                const size_t ls = data.rfind('\n', b);
                data = data.substr(ls == std::string::npos ? 0 : ls + 1);
            } else {
                data.clear();
            }
            std::ofstream o(path, std::ios::binary | std::ios::trunc);
            o << data;
            fs::remove(path.string() + ".1", ec);
        }
        f.path = path;
        f.maxBytes = maxBytes;
        const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        f.size = static_cast<size_t>(fs::file_size(path, ec));
        f.fd.store(fd);
        // szándékosan soha nem szűnik meg: a cout / cerr a program legvégén (a statikus objektumok után) is írhat
        static LogTee* out = new LogTee(0, std::cout.rdbuf());
        static LogTee* err = new LogTee(1, std::cerr.rdbuf());
        std::cout.rdbuf(out);
        std::cerr.rdbuf(err);
        char ts[64];
        const std::time_t t = std::time(nullptr);
        std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
        const std::string banner = std::string("\n") + report::kLogBanner + ": " + ts + " =====\n";
        writeLocked(f, banner.data(), banner.size());
        return true;
    }

    static bool active() { return file().fd.load() >= 0; }

    /** Közvetlen sor a naplóba (az őrszál: a tükör zárja és a cout nélkül; a szabványos hibakimenetre is). */
    static void writeRaw(const std::string& line) {
        const int fd = file().fd.load();
        if (fd >= 0) { const ssize_t r = ::write(fd, line.data(), line.size()); (void)r; }
        const ssize_t r2 = ::write(2, line.data(), line.size());
        (void)r2;
    }

protected:
    int overflow(int ch) override {
        if (ch == traits_type::eof()) return traits_type::not_eof(ch);
        std::string& l = line();
        l += static_cast<char>(ch);
        if (ch == '\n') emit(l);
        return ch;
    }
    std::streamsize xsputn(const char* s, std::streamsize n) override {
        std::string& l = line();
        for (std::streamsize i = 0; i < n; ++i) {
            l += s[i];
            if (s[i] == '\n') emit(l);
        }
        return n;
    }
    int sync() override { return orig_ ? orig_->pubsync() : 0; }

private:
    struct File {
        std::mutex m;
        std::atomic<int> fd{ -1 };
        fs::path path;
        size_t size = 0;
        size_t maxBytes = 1024 * 1024;
    };
    static File& file() { static File* f = new File(); return *f; }

    LogTee(int idx, std::streambuf* orig) : idx_(idx), orig_(orig) {}
    std::string& line() {
        thread_local std::string lines[2];
        return lines[idx_];
    }
    void emit(std::string& l) {
        File& f = file();
        std::lock_guard<std::mutex> lk(f.m);
        if (orig_) orig_->sputn(l.data(), static_cast<std::streamsize>(l.size()));
        writeLocked(f, l.data(), l.size());
        l.clear();
    }
    static void writeLocked(File& f, const char* d, size_t n) {
        int fd = f.fd.load();
        if (fd < 0) return;
        const ssize_t r = ::write(fd, d, n);
        (void)r;
        f.size += n;
        if (f.size > f.maxBytes) {   // forgatás: engine.log → engine.log.1
            std::error_code ec;
            fs::rename(f.path, f.path.string() + ".1", ec);
            const int nfd = ::open(f.path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
            if (nfd >= 0) {
                f.fd.store(nfd);
                ::close(fd);
                f.size = 0;
            }
        }
    }

    int idx_;
    std::streambuf* orig_;
};
#endif

struct Config {
    fs::path dir;                    // a diagnosztikai mappa (létrejön)
    fs::path logPath;                // a motor naplója (a jelentés utolsó sorai ebből)
    std::string version, platform, package;
    double thresholdSec = 5.0;       // ennyi szívverés nélküli idő után jelez
    // Az állapotfájl rendszeres írása. Az elakadás és a változás azonnal íródik; a rendszeres írás csak a futásidőt és a
    // CPU-t frissíti, ezért elég ritkán (2 s-onként a háttérben is folyamatos lemezírás volt: hibajelentés 2026-12-04)
    int writeIntervalMs = 10000;
    int checkIntervalMs = 100;       // az őrszál ellenőrzési üteme
    bool enabled = false;            // a felhasználó beállítása (errorReports); alapból ki
    bool crashHandlers = false;      // összeomlás-kezelők (a motorban igen, a tesztekben csak a gyermekfolyamatban)
    aq::wd::Registry* registry = nullptr;   // null: a folyamat közös regisztere
    std::vector<std::string> scrubNames;    // a felhasználó adta nevek (párosított eszközök) a tisztításhoz
    std::string sessionIdOverride;          // csak tesztekhez (üres: a rendszer aktuális munkamenet-azonosítója)
    double suspendGapExtraSec = 3.0;        // checkIntervalMs + ennyi idő feletti ciklusköz = folyamat-felfüggesztés
    std::function<int64_t()> clockFn;       // csak tesztekhez: injektálható óra (üres: aq::wd::nowNs)
};

class Monitor {
public:
    Monitor() = default;
    ~Monitor() { stop(); }
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;

    bool start(const Config& c) {
        if (thread_.joinable()) return false;
        cfg_ = c;
        reg_ = c.registry ? c.registry : &aq::wd::Registry::global();
        wd_ = std::make_unique<aq::wd::Watchdog>(*reg_, c.thresholdSec);
        enabled_ = c.enabled;
        std::error_code ec;
        fs::create_directories(cfg_.dir, ec);
        if (!fs::is_directory(cfg_.dir, ec)) return false;
        openLog();

        prevAbnormal_ = false;
        prevSessionEnded_ = false;
        cleanMarked_ = false;
        shutdownPending_.store(false);
        sessionId_ = !cfg_.sessionIdOverride.empty() ? cfg_.sessionIdOverride : currentSessionId();

        // Az előző futás vizsgálata: összeomlás (crash.txt) mindig rendellenes; megmaradt running fájlnál akkor
        // készül jelentés, ha nem volt tiszta leállás és nem egy új Windows-munkamenet / rendszerindítás vetett
        // véget a futásnak akadás nélkül.
        const bool hadRunning = fs::exists(cfg_.dir / "running", ec);
        const bool hadCrash = fs::exists(cfg_.dir / "crash.txt", ec) && fs::file_size(cfg_.dir / "crash.txt", ec) > 0;
        const bool prevCleanState = previousStateCleanExit(cfg_.dir);
        const bool prevHadStalls = previousStateHasStalls(cfg_.dir);
        const std::string prevSession = hadRunning ? readRunningField(cfg_.dir / "running", "session=") : std::string();
        const long long prevBoot = hadRunning ? readRunningInt(cfg_.dir / "running", "boot=") : 0;
        const long long curBoot = cfg_.sessionIdOverride.empty() ? currentBootUnix() : 0;
        const bool bootChanged = prevBoot > 0 && curBoot > 0 && std::llabs(curBoot - prevBoot) > 60;
        const bool sessionChanged = (!prevSession.empty() && !sessionId_.empty() && prevSession != sessionId_) || bootChanged;

        if (hadCrash) {
            prevAbnormal_ = true;
        } else if (!hadRunning || prevCleanState) {
            prevAbnormal_ = false;
        } else if (sessionChanged && !prevHadStalls) {
            prevAbnormal_ = false;
            prevSessionEnded_ = true;
            log("[Hibajelentés] Az előző futás munkamenet-váltás / rendszerindítás közben ért véget (összeomlás és akadás nélkül); hibajelentés nem készült.\n");
        } else {
            prevAbnormal_ = true;
        }

        const fs::path repJson = previousReportPath(), repTxt = cfg_.dir / "previous-run.txt";
        if (prevAbnormal_) {
            report::ScrubContext ctx = report::systemScrubContext();
            ctx.names.insert(ctx.names.end(), cfg_.scrubNames.begin(), cfg_.scrubNames.end());
            const report::Report r = report::build(cfg_.dir, cfg_.logPath, ctx, "previous_abnormal", "", 200, true);
            writeAtomic(repJson, r.json);
            writeAtomic(repTxt, r.preview);
            log("[Hibajelentés] Az előző futás nem állt le rendesen; helyi jelentés készült (diag/previous-run.json).\n");
        } else if (!enabled_.load()) {
            fs::remove(repJson, ec);   // kikapcsolt beállítás: a jelentés nem marad meg tartósan
            fs::remove(repTxt, ec);
        }
        fs::remove(cfg_.dir / "crash.txt", ec);
        fs::remove(cfg_.dir / "state.json", ec);
        fs::remove(cfg_.dir / "state.json.tmp", ec);
        writeRunningFile();
        if (cfg_.crashHandlers) aq::crash::install(cfg_.dir / "crash.txt", reg_);

        startedNs_ = nowNs();
        startedUnix_ = static_cast<long long>(std::time(nullptr));
        lastCpuS_ = cpuSeconds();
        lastCpuNs_ = startedNs_;
        quit_ = false;
        powerSuspended_.store(false, std::memory_order_release);
        powerResumePending_.store(false, std::memory_order_release);
        powerSuspendedTicks_ = 0;
        if (!cfg_.clockFn) registerPowerNotify();
        {
            std::lock_guard<std::mutex> slk(stateMu_);
            writeStateLocked(false);
        }
        thread_ = std::thread(&Monitor::loop, this);
        return true;
    }

    /** A motor részadata (érvényes JSON-objektum; más szöveg karakterláncként kerül be). Bármely nem valós idejű szálról. */
    void setSection(const std::string& name, const std::string& json) {
        ee_analyzer::json::Value v;
        const bool ok = ee_analyzer::json::parse(json, v) && v.type == ee_analyzer::json::Value::Type::Object;
        std::string body = ok ? json : "\"" + report::detail::jsonEsc(json) + "\"";
        std::lock_guard<std::mutex> lk(secMu_);
        Section& s = sections_[name];
        // Azonnali írás csak tényleges változásnál (a motor 2 s-onként ugyanazt is beküldi); a frissesség (updatedNs)
        // mindig frissül, a következő rendszeres írás azt is kiírja
        if (s.json != body) dirty_ = true;
        s.json = std::move(body);
        s.updatedNs = aq::wd::nowNs();
    }

    /** A hangkártyák gyári típusneve és formátumai (szöveg). */
    void setSoundCards(const std::string& text) {
        std::string t = text.size() > 16384 ? text.substr(0, 16384) : text;
        std::lock_guard<std::mutex> lk(secMu_);
        if (soundCards_ != t) dirty_ = true;
        soundCards_ = std::move(t);
    }

    void setEnabled(bool on) {
        enabled_ = on;
        dirty_ = true;
    }
    bool enabled() const { return enabled_.load(); }

    /** Rendes leállás: utolsó állapot clean_exit = true-val, a „fut” jel törlése. Szálbiztos. */
    void stopClean() {
        std::lock_guard<std::mutex> lk(lifecycleMu_);
        markCleanLocked();
        if (!cleanMarked_) return;
        cleanMarked_ = false;
        aq::crash::disarm();
        closeLog();
    }

    /** A „rendben leállt” jel kiírása a leállás legelején (a hosszabb leállítási lépések előtt): ha a telepítő vagy
     *  a rendszer a leállás közben kilövi a folyamatot, az nem számít rendellenes végnek. Szálbiztos és többször
     *  hívható (pl. WM_ENDSESSION, konzol-vezérlő jel, WS-híd és fő szál felől); a stopClean() utána már csak lezár. */
    void markClean() {
        std::lock_guard<std::mutex> lk(lifecycleMu_);
        markCleanLocked();
    }

    /**
     * Függőben lévő rendszerleállítás jelzése (pl. Windows WM_QUERYENDSESSION): az őrszál leállítása nélkül
     * azonnal lemezre menti a clean_exit = true állapotot és törli a running fájlt. Ha a Windows WM_ENDSESSION
     * nélkül kilövi a folyamatot, már tiszta a leállás; ha a felhasználó megszakítja, cancelShutdownPending()
     * visszaállítja a futás-jelet.
     */
    void markShutdownPending() {
        std::lock_guard<std::mutex> lk(lifecycleMu_);
        if (cleanMarked_ || shutdownPending_.load() || !thread_.joinable()) return;
        std::lock_guard<std::mutex> slk(stateMu_);
        shutdownPending_.store(true);
        writeStateLocked(true);
        removeWithRetry(cfg_.dir / "running");
    }

    /** Megszakított rendszerleállítás (WM_ENDSESSION wParam=FALSE): a running fájl és az állapotfigyelés visszaáll. */
    void cancelShutdownPending() {
        std::lock_guard<std::mutex> lk(lifecycleMu_);
        if (cleanMarked_ || !shutdownPending_.load() || !thread_.joinable()) return;
        std::lock_guard<std::mutex> slk(stateMu_);
        writeRunningFile();
        shutdownPending_.store(false);
        writeStateLocked(false);
    }

    /** Rendszer alvás / készenlét belépés jelzése (zármentes, bármely szálról hívható). */
    void notifyPowerSuspend() {
        powerSuspended_.store(true, std::memory_order_release);
    }

    /** Rendszer ébredés jelzése (zármentes): a következő ellenőrzéskor minden szál életkora újraindul. */
    void notifyPowerResume() {
        powerResumePending_.store(true, std::memory_order_release);
        powerSuspended_.store(false, std::memory_order_release);
    }

    /** Az őrszál leállítása a „rendben leállt” jel nélkül. */
    void stop() {
        std::lock_guard<std::mutex> lk(lifecycleMu_);
        stopLocked();
    }

    bool previousRunAbnormal() const { return prevAbnormal_; }
    bool previousRunSessionEnded() const { return prevSessionEnded_; }
    fs::path previousReportPath() const { return cfg_.dir / "previous-run.json"; }
    fs::path statePath() const { return cfg_.dir / "state.json"; }
    const fs::path& dir() const { return cfg_.dir; }

    /**
     * Az aktuális operációs rendszer munkamenetének azonosítója (Windowson: Logon Session LUID + bejelentkezési idő).
     * Ugyanabban a bejelentkezésben minden újraindításnál azonos marad, míg gépleállítás, újraindítás, Fast Startup
     * vagy kijelentkezés→bejelentkezés után megváltozik.
     */
    static std::string currentSessionId() {
#ifdef _WIN32
        HANDLE tok = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok) || !tok) return {};
        TOKEN_STATISTICS ts{};
        DWORD len = 0;
        const BOOL ok = GetTokenInformation(tok, TokenStatistics, &ts, sizeof(ts), &len);
        CloseHandle(tok);
        if (!ok) return {};
        LUID authId = ts.AuthenticationId;
        long long logonTime = 0;
        // A secur32.dll dinamikus betöltése (nincs ntsecapi.h ütközés a WASAPI devicetopology.h-val, sem plusz lib);
        // a SECURITY_LOGON_SESSION_DATA eleje rögzített Win32 ABI (Windows XP óta változatlan).
        struct LsaUniStr { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
        struct LsaSessionPrefix {
            ULONG Size;
            LUID LogonId;
            LsaUniStr UserName;
            LsaUniStr LogonDomain;
            LsaUniStr AuthenticationPackage;
            ULONG LogonType;
            ULONG Session;
            PSID Sid;
            LARGE_INTEGER LogonTime;
        };
        using GetDataFn = LONG(WINAPI*)(PLUID, void**);
        using FreeBufFn = LONG(WINAPI*)(void*);
        static HMODULE sec = LoadLibraryW(L"secur32.dll");
        if (sec) {
            static auto getData = reinterpret_cast<GetDataFn>(GetProcAddress(sec, "LsaGetLogonSessionData"));
            static auto freeBuf = reinterpret_cast<FreeBufFn>(GetProcAddress(sec, "LsaFreeReturnBuffer"));
            if (getData && freeBuf) {
                void* raw = nullptr;
                if (getData(&authId, &raw) == 0 && raw) {
                    const auto* data = static_cast<const LsaSessionPrefix*>(raw);
                    if (data->Size >= sizeof(LsaSessionPrefix) &&
                        data->LogonId.LowPart == authId.LowPart && data->LogonId.HighPart == authId.HighPart) {
                        logonTime = data->LogonTime.QuadPart;
                    }
                    freeBuf(raw);
                }
            }
        }
        char buf[96];
        if (logonTime > 0) {
            std::snprintf(buf, sizeof(buf), "%08lx:%08lx:%lld",
                          static_cast<unsigned long>(authId.HighPart),
                          static_cast<unsigned long>(authId.LowPart),
                          logonTime);
        } else {
            std::snprintf(buf, sizeof(buf), "%08lx:%08lx",
                          static_cast<unsigned long>(authId.HighPart),
                          static_cast<unsigned long>(authId.LowPart));
        }
        return buf;
#else
        return {};
#endif
    }

    /** A rendszer indulási ideje (Unix másodperc, Windowson NtQuerySystemInformation / BootTime; 0, ha nem elérhető). */
    static long long currentBootUnix() {
#ifdef _WIN32
        struct SysTimeOfDayPrefix {
            LARGE_INTEGER BootTime;
            LARGE_INTEGER CurrentTime;
            LARGE_INTEGER TimeZoneBias;
            ULONG TimeZoneId;
            ULONG Reserved;
            ULONGLONG BootTimeBias;
            ULONGLONG SleepTimeBias;
        };
        using NtQuerySysInfoFn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);
        static HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return 0;
        static auto queryFn = reinterpret_cast<NtQuerySysInfoFn>(GetProcAddress(ntdll, "NtQuerySystemInformation"));
        if (!queryFn) return 0;
        SysTimeOfDayPrefix info{};
        ULONG retLen = 0;
        // SystemTimeOfDayInformation = 3 (Windows NT óta változatlan)
        if (queryFn(3, &info, sizeof(info), &retLen) != 0 || info.BootTime.QuadPart <= 116444736000000000LL) return 0;
        return static_cast<long long>((info.BootTime.QuadPart - 116444736000000000LL) / 10000000LL);
#else
        return 0;
#endif
    }

private:
    struct Section {
        std::string json;
        int64_t updatedNs = 0;
    };
    struct Stall {
        std::string thread, label;
        int64_t sinceNs = 0;
        long long atUnix = 0;
        double seconds = 0.0;
        bool ongoing = true;
        bool stopped = false;   // a kiesés úgy ért véget, hogy a szálat már nem várjuk (nem szívveréssel)
    };

    int64_t nowNs() const { return cfg_.clockFn ? cfg_.clockFn() : aq::wd::nowNs(); }

    void loop() {
        int64_t lastCheck = startedNs_;
        int64_t lastWrite = startedNs_;
        std::unique_lock<std::mutex> lk(cvMu_);
        while (!quit_) {
            cv_.wait_for(lk, std::chrono::milliseconds(cfg_.checkIntervalMs), [this] { return quit_; });
            if (quit_) break;
            lk.unlock();
            const int64_t now = nowNs();
            if (!shutdownPending_.load()) {
                std::lock_guard<std::mutex> slk(stateMu_);
                if (!shutdownPending_.load()) {
                    // Mechanizmustól független folyamat-felfüggesztés felismerése (Modern Standby / DAM, S3,
                    // hibernálás, debugger): ha két saját ellenőrzés között jóval több idő telt el a ciklusidőnél,
                    // az egész folyamat le volt fagyasztva — nem rögzítünk hamis beragadást.
                    const int64_t gapNs = now - lastCheck;
                    lastCheck = now;
                    const int64_t suspendGapNs = static_cast<int64_t>(cfg_.checkIntervalMs) * 1000000LL +
                                                 static_cast<int64_t>(cfg_.suspendGapExtraSec * 1e9);
                    const bool bigGap = gapNs > suspendGapNs;
                    const bool powerResumed = powerResumePending_.exchange(false, std::memory_order_acq_rel);
                    if (bigGap) {
                        powerSuspended_.store(false, std::memory_order_release);
                        powerSuspendedTicks_ = 0;
                        wd_->resetAfterSuspend(now);
                        lastCpuS_ = cpuSeconds();
                        lastCpuNs_ = now;
                        char buf[192];
                        std::snprintf(buf, sizeof(buf),
                                      "[Őrszem] A folyamat %.1f s-ig fel volt függesztve (alvás/készenlét), ezt nem számolom akadásnak.\n",
                                      static_cast<double>(gapNs) / 1e9);
                        log(buf);
                    } else if (powerResumed) {
                        powerSuspendedTicks_ = 0;
                        wd_->resetAfterSuspend(now);
                        lastCpuS_ = cpuSeconds();
                        lastCpuNs_ = now;
                    } else if (powerSuspended_.load(std::memory_order_acquire)) {
                        // Biztonsági korlát: ha alvás-értesítés után ébredési jelzés nélkül mégis folyamatosan fut
                        // a folyamat (~30 s-ig), a figyelés magától újraindul.
                        const int maxTicks = std::max(1, 30000 / std::max(1, cfg_.checkIntervalMs));
                        if (++powerSuspendedTicks_ >= maxTicks) {
                            powerSuspended_.store(false, std::memory_order_release);
                            powerSuspendedTicks_ = 0;
                            wd_->resetAfterSuspend(now);
                        }
                    } else {
                        powerSuspendedTicks_ = 0;
                        for (const aq::wd::Event& e : wd_->check(now)) {
                            char buf[256];
                            if (!e.recovered) {
                                Stall s;
                                s.thread = e.thread;
                                s.label = e.label;
                                s.sinceNs = now - static_cast<int64_t>(e.seconds * 1e9);
                                s.atUnix = static_cast<long long>(std::time(nullptr));
                                s.seconds = e.seconds;
                                if (stalls_.size() >= 50) stalls_.erase(stalls_.begin());
                                stalls_.push_back(s);
                                std::snprintf(buf, sizeof(buf), "[Őrszem] A(z) \"%s\" szál %.1f s óta nem jelez (utolsó: %s).\n",
                                              e.thread.c_str(), e.seconds, e.label.c_str());
                            } else {
                                for (auto it = stalls_.rbegin(); it != stalls_.rend(); ++it)
                                    if (it->ongoing && it->thread == e.thread) {
                                        it->ongoing = false;
                                        it->seconds = e.seconds;
                                        it->stopped = e.stopped;
                                        break;
                                    }
                                if (e.stopped)   // nem szívverés: a szálat már nem várjuk (leállt vagy újraépül)
                                    std::snprintf(buf, sizeof(buf),
                                                  "[Őrszem] A(z) \"%s\" szál %.1f s jelzés nélkül leállt (már nem várunk rá).\n",
                                                  e.thread.c_str(), e.seconds);
                                else
                                    std::snprintf(buf, sizeof(buf), "[Őrszem] A(z) \"%s\" szál ismét jelez (%.1f s kiesés után; %s).\n",
                                                  e.thread.c_str(), e.seconds, e.label.c_str());
                            }
                            log(buf);
                            dirty_ = true;
                        }
                    }
                    if (dirty_.exchange(false) || now - lastWrite >= static_cast<int64_t>(cfg_.writeIntervalMs) * 1000000) {
                        writeStateLocked(false);
                        lastWrite = now;
                    }
                }
            }
            lk.lock();
        }
    }

    void writeStateLocked(bool cleanExit) {
        const int64_t now = nowNs();
        // CPU (az előző írás óta) és memória
        const double cpu = cpuSeconds();
        const double dt = static_cast<double>(now - lastCpuNs_) / 1e9;
        const double pct = dt > 0.05 ? 100.0 * (cpu - lastCpuS_) / dt : lastPct_;
        if (dt > 0.05) { lastCpuS_ = cpu; lastCpuNs_ = now; lastPct_ = pct; }
        char num[256];
        std::string j = "{\"format\":1,\"version\":\"" + esc(cfg_.version) + "\",\"platform\":\"" + esc(cfg_.platform) +
                        "\",\"package\":\"" + esc(cfg_.package) + "\"";
        std::snprintf(num, sizeof(num),
                      ",\"pid\":%lld,\"started_unix\":%lld,\"updated_unix\":%lld,\"uptime_s\":%.1f,\"threshold_s\":%.1f",
                      static_cast<long long>(pidNow()), startedUnix_, static_cast<long long>(std::time(nullptr)),
                      static_cast<double>(now - startedNs_) / 1e9, wd_->threshold());
        j += num;
        j += std::string(",\"clean_exit\":") + (cleanExit ? "true" : "false");
        j += std::string(",\"reports_enabled\":") + (enabled_.load() ? "true" : "false");
        j += ",\"heartbeats\":" + wd_->heartbeatsJson(now);
        j += ",\"stalls\":[";
        for (size_t i = 0; i < stalls_.size(); ++i) {
            const Stall& s = stalls_[i];
            const double secs = s.ongoing ? static_cast<double>(now - s.sinceNs) / 1e9 : s.seconds;
            // ended: hogyan ért véget a kiesés ("beat": a szál ismét jelzett; "stopped": a szálat már nem várjuk)
            std::snprintf(num, sizeof(num), "\",\"seconds\":%.1f,\"at_unix\":%lld,\"ongoing\":%s%s}", secs, s.atUnix,
                          s.ongoing ? "true" : "false",
                          s.ongoing ? "" : (s.stopped ? ",\"ended\":\"stopped\"" : ",\"ended\":\"beat\""));
            j += std::string(i ? "," : "") + "{\"thread\":\"" + esc(s.thread) + "\",\"label\":\"" + esc(s.label) + num;
        }
        j += "]";
        std::snprintf(num, sizeof(num), ",\"process\":{\"cpu_pct\":%.1f,\"cpu_s\":%.1f,\"rss_kb\":%lld}", pct, cpu,
                      rssKb());
        j += num;
        {
            std::lock_guard<std::mutex> lk(secMu_);
            j += ",\"sections\":{";
            bool first = true;
            for (const auto& [name, s] : sections_) {
                j += std::string(first ? "" : ",") + "\"" + esc(name) + "\":" + s.json;
                first = false;
            }
            j += "},\"section_age_s\":{";
            first = true;
            for (const auto& [name, s] : sections_) {
                std::snprintf(num, sizeof(num), "%.1f", static_cast<double>(now - s.updatedNs) / 1e9);
                j += std::string(first ? "" : ",") + "\"" + esc(name) + "\":" + num;
                first = false;
            }
            j += "},\"sound_cards\":\"" + report::detail::jsonEsc(soundCards_) + "\"";
        }
        j += "}";
        writeAtomic(statePath(), j);
    }

    static std::string esc(const std::string& s) { return report::detail::jsonEsc(s); }

    static bool writeAtomic(const fs::path& p, const std::string& data) {
        fs::path tmp = p;
        tmp += ".tmp";
#ifdef _WIN32
        const std::wstring wtmp = tmp.wstring();
        const std::wstring wdst = p.wstring();
        HANDLE h = CreateFileW(wtmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        size_t off = 0;
        bool ok = true;
        while (off < data.size()) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - off, 64 * 1024));
            DWORD written = 0;
            if (!WriteFile(h, data.data() + off, chunk, &written, nullptr) || written == 0) {
                ok = false;
                break;
            }
            off += written;
        }
        // Lemezre ürítés az átnevezés előtt: hirtelen leállásnál / áramtalanításnál ne maradjon 0 bájtos state.json
        if (ok) FlushFileBuffers(h);
        CloseHandle(h);
        if (!ok) {
            DeleteFileW(wtmp.c_str());
            return false;
        }
        for (int attempt = 0; attempt < 5; ++attempt) {
            if (MoveFileExW(wtmp.c_str(), wdst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
            const DWORD err = GetLastError();
            if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION) break;
            Sleep(10);
        }
        return false;
#else
        const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        size_t off = 0;
        bool ok = true;
        while (off < data.size()) {
            const ssize_t w = ::write(fd, data.data() + off, data.size() - off);
            if (w <= 0) { ok = false; break; }
            off += static_cast<size_t>(w);
        }
        if (ok) {
            const int sr = ::fsync(fd);
            (void)sr;
        }
        ::close(fd);
        if (!ok) {
            std::error_code ec;
            fs::remove(tmp, ec);
            return false;
        }
        std::error_code ec;
        fs::rename(tmp, p, ec);
        return !ec;
#endif
    }

    static bool removeWithRetry(const fs::path& p) {
#ifdef _WIN32
        const std::wstring wp = p.wstring();
        for (int attempt = 0; attempt < 5; ++attempt) {
            if (DeleteFileW(wp.c_str())) return true;
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
            if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION) return false;
            Sleep(10);
        }
        return false;
#else
        std::error_code ec;
        fs::remove(p, ec);
        return !ec;
#endif
    }

    void writeRunningFile() {
        std::string body = std::to_string(pidNow()) + "\n";
        if (!sessionId_.empty()) body += "session=" + sessionId_ + "\n";
        const long long boot = cfg_.sessionIdOverride.empty() ? currentBootUnix() : 0;
        if (boot > 0) body += "boot=" + std::to_string(boot) + "\n";
        writeAtomic(cfg_.dir / "running", body);
    }

    static std::string readRunningField(const fs::path& p, const std::string& prefix) {
        const std::string txt = report::detail::readAll(p, 4096);
        for (const std::string& line : report::detail::splitLines(txt)) {
            if (line.rfind(prefix, 0) == 0) return line.substr(prefix.size());
        }
        return {};
    }

    static long long readRunningInt(const fs::path& p, const std::string& prefix) {
        const std::string v = readRunningField(p, prefix);
        if (v.empty()) return 0;
        char* end = nullptr;
        const long long n = std::strtoll(v.c_str(), &end, 10);
        return (end && end != v.c_str()) ? n : 0;
    }

    static bool previousStateHasStalls(const fs::path& dir) {
        std::string txt;
        ee_analyzer::json::Value v;
        if (!report::readStateJson(dir, txt, v)) return false;
        const auto* st = v.get("stalls");
        return st && st->type == ee_analyzer::json::Value::Type::Array && !st->arr.empty();
    }

    static bool previousStateCleanExit(const fs::path& dir) {
        std::string txt;
        ee_analyzer::json::Value v;
        if (!report::readStateJson(dir, txt, v)) return false;
        const auto* ce = v.get("clean_exit");
        return ce && ce->type == ee_analyzer::json::Value::Type::Bool && ce->b;
    }

    static long long pidNow() {
#ifdef _WIN32
        return static_cast<long long>(GetCurrentProcessId());
#else
        return static_cast<long long>(getpid());
#endif
    }

    static double cpuSeconds() {
#ifdef _WIN32
        FILETIME c, e, k, u;
        if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0.0;
        auto toS = [](const FILETIME& f) { return (static_cast<double>(f.dwHighDateTime) * 4294967296.0 + f.dwLowDateTime) / 1e7; };
        return toS(k) + toS(u);
#else
        struct rusage ru{};
        if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
        return static_cast<double>(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) +
               static_cast<double>(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e6;
#endif
    }

    /** A pillanatnyi memóriahasználat (Linux, macOS: rezidens; Windows: munkakészlet; más rendszeren: csúcsérték). */
    static long long rssKb() {
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS pmc{};
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) return static_cast<long long>(pmc.WorkingSetSize / 1024);
        return -1;
#elif defined(__linux__)
        std::ifstream f("/proc/self/statm");
        long long size = 0, res = 0;
        if (f >> size >> res) return res * (sysconf(_SC_PAGESIZE) / 1024);
        return -1;
#elif defined(__APPLE__)
        mach_task_basic_info_data_t info{};
        mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
        if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
            return static_cast<long long>(info.resident_size / 1024);
        return -1;
#else
        struct rusage ru{};
        if (getrusage(RUSAGE_SELF, &ru) == 0) return static_cast<long long>(ru.ru_maxrss / 1024);
        return -1;
#endif
    }

    void openLog() {
#ifdef _WIN32
        if (!cfg_.logPath.empty())
            logHandle_ = CreateFileW(cfg_.logPath.wstring().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
        if (!cfg_.logPath.empty() && !LogTee::active())
            logFd_ = ::open(cfg_.logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
#endif
    }
    void closeLog() {
#ifdef _WIN32
        if (logHandle_ != INVALID_HANDLE_VALUE) CloseHandle(logHandle_);
        logHandle_ = INVALID_HANDLE_VALUE;
#else
        if (logFd_ >= 0) ::close(logFd_);
        logFd_ = -1;
#endif
    }
    /** Közvetlen naplósor (a cout és a motor zárai nélkül). */
    void log(const std::string& line) {
#ifdef _WIN32
        DWORD w = 0;
        if (logHandle_ != INVALID_HANDLE_VALUE) WriteFile(logHandle_, line.data(), static_cast<DWORD>(line.size()), &w, nullptr);
#else
        if (LogTee::active()) { LogTee::writeRaw(line); return; }
        if (logFd_ >= 0) { const ssize_t r = ::write(logFd_, line.data(), line.size()); (void)r; }
        const ssize_t r2 = ::write(2, line.data(), line.size());
        (void)r2;
#endif
    }

    Config cfg_;
    aq::wd::Registry* reg_ = nullptr;
    std::unique_ptr<aq::wd::Watchdog> wd_;
    std::atomic<bool> enabled_{ false };
    std::atomic<bool> dirty_{ false };
    bool prevAbnormal_ = false;
    bool prevSessionEnded_ = false;
    std::string sessionId_;
    int64_t startedNs_ = 0;
    long long startedUnix_ = 0;
    double lastCpuS_ = 0.0, lastPct_ = 0.0;
    int64_t lastCpuNs_ = 0;
    std::vector<Stall> stalls_;
    std::mutex secMu_;
    std::map<std::string, Section> sections_;
    std::string soundCards_;
    void markCleanLocked() {
        if (cleanMarked_ || !thread_.joinable()) return;
        shutdownPending_.store(true);
        stopLocked();
        {
            std::lock_guard<std::mutex> slk(stateMu_);
            writeStateLocked(true);
            removeWithRetry(cfg_.dir / "running");
        }
        cleanMarked_ = true;
    }

    void stopLocked() {
        {
            std::lock_guard<std::mutex> lk(cvMu_);
            quit_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
        unregisterPowerNotify();
    }

    void registerPowerNotify() {
#ifdef _WIN32
        if (powerNotifyHandle_) return;
        // Kiegészítő Modern Standby / S3 értesítés a powrprof.dll-ből (dinamikus betöltés, a tray.hpp érintése nélkül).
        // A visszahívás csak atomikus jelzőket állít (zármentes, leiratkozáskor holtpont-mentes).
        struct PowerNotifyParams {
            ULONG(WINAPI* Callback)(PVOID, ULONG, PVOID);
            PVOID Context;
        };
        using RegFn = DWORD(WINAPI*)(DWORD, HANDLE, PVOID*);
        static HMODULE powr = LoadLibraryW(L"powrprof.dll");
        if (!powr) return;
        static auto regFn = reinterpret_cast<RegFn>(GetProcAddress(powr, "PowerRegisterSuspendResumeNotification"));
        if (!regFn) return;
        PowerNotifyParams params{ &Monitor::powerNotifyCallback, this };
        constexpr DWORD kDeviceNotifyCallback = 2;
        PVOID handle = nullptr;
        if (regFn(kDeviceNotifyCallback, reinterpret_cast<HANDLE>(&params), &handle) == ERROR_SUCCESS && handle) {
            powerNotifyHandle_ = handle;
        }
#endif
    }

    void unregisterPowerNotify() {
#ifdef _WIN32
        if (!powerNotifyHandle_) return;
        using UnregFn = DWORD(WINAPI*)(PVOID);
        static HMODULE powr = GetModuleHandleW(L"powrprof.dll");
        if (powr) {
            static auto unregFn = reinterpret_cast<UnregFn>(GetProcAddress(powr, "PowerUnregisterSuspendResumeNotification"));
            if (unregFn) unregFn(powerNotifyHandle_);
        }
        powerNotifyHandle_ = nullptr;
#endif
    }

#ifdef _WIN32
    static ULONG WINAPI powerNotifyCallback(PVOID ctx, ULONG type, PVOID) {
        auto* self = static_cast<Monitor*>(ctx);
        if (!self) return 0;
        constexpr ULONG kSuspend = 0x0004;        // PBT_APMSUSPEND
        constexpr ULONG kResumeSuspend = 0x0007;  // PBT_APMRESUMESUSPEND
        constexpr ULONG kResumeAuto = 0x0012;     // PBT_APMRESUMEAUTOMATIC
        if (type == kSuspend) self->notifyPowerSuspend();
        else if (type == kResumeSuspend || type == kResumeAuto) self->notifyPowerResume();
        return 0;
    }
#endif

    std::mutex lifecycleMu_;
    std::mutex stateMu_;
    std::mutex cvMu_;
    std::condition_variable cv_;
    bool quit_ = false;
    bool cleanMarked_ = false;
    std::atomic<bool> shutdownPending_{ false };
    std::atomic<bool> powerSuspended_{ false };
    std::atomic<bool> powerResumePending_{ false };
    int powerSuspendedTicks_ = 0;
    std::thread thread_;
#ifdef _WIN32
    HANDLE logHandle_ = INVALID_HANDLE_VALUE;
    PVOID powerNotifyHandle_ = nullptr;
#else
    int logFd_ = -1;
#endif
};

} // namespace aq::health
