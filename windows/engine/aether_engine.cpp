/**
 * @file aether_engine.cpp
 * @brief Aqulify.exe – Windows 11 motor a fázis- és vízesés-analizátorhoz.
 *
 * Jelforrások (automatikus választás):
 *   1. Aqulify EQ APO plugin (közös memória) – a feldolgozott jel pontosan a láncban lévő helyén,
 *      és a GUI-ról állított DSP (preamp, EQ, crossfeed, limiter) a plugin-ban, élőben hat a hangra.
 *   2. WASAPI loopback – az alapértelmezett lejátszóeszköz kimenete (csak analízis, plugin nélkül).
 *
 * A GUI (gui5) a ws://127.0.0.1:47810 (foglaltság esetén 47811-47814, végül 8080) hídon csatlakozik.
 *
 * Konzolablak nélküli háttéralkalmazás tálcaikonnal (dupla katt: felület, jobb klikk: menü).
 * Kapcsolók: --background (indításkor nem nyitja meg a felületet), --console (naplózás konzolba), --port N
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
// Az llvm-mingw shlwapi.h-jából hiányzik (Windows 8 óta; értéke a Microsoft leírása szerint 0x1000)
#ifndef ASSOCF_IS_PROTOCOL
#define ASSOCF_IS_PROTOCOL static_cast<ASSOCF>(0x00001000)
#endif
#include <iphlpapi.h>
#include <psapi.h>
#include <xmmintrin.h>
#include <pmmintrin.h>

#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <cstring>

#include "ws_bridge.hpp"
#include "pair_cli.hpp"
#include "profile_cli.hpp"
#include "startup_restore.hpp"
#include "param_block.hpp"
#include "aether_chain.hpp"
#include "shared_state.hpp"
#include "aq_i18n.hpp"
#include "av_delay_export.hpp"
#include "../common/win_shared.hpp"
#include "../common/eqapo_paths.hpp"
#include "../common/gui_window.hpp"
#include "../common/plugin_reboot.hpp"
#include "../common/video_delay.hpp"
#include "dsp_state.hpp"
#include "wasapi_loopback.hpp"
#include "apo_detect.hpp"
#include <endpointvolume.h>
#include "tray.hpp"
#include "media_smtc.hpp"
#include "audio_options.hpp"
#include "log_debounce.hpp"
#include "load_advisor.hpp"
#include "load_watcher.hpp"
#include "load_advisor_engine.hpp"
#include "file_player.hpp"
#include "quiet_mode.hpp"
#include "library_bridge.hpp"
#include "lyrics.hpp"
#include "radio_bridge.hpp"
#include "upnp_bridge.hpp"
#include "streamer_bridge.hpp"
#include "video_controller.hpp"
#include "player_output_wasapi.hpp"
#include "preload_copy.hpp"
#include "player_output_win.hpp"
#include "win_live_bridge.hpp"
#include "win_live_source.hpp"
#include "live_source_cap.hpp"

namespace ee_analyzer::player {
/** A motor kimenete: WASAPI (megosztott / kizárólagos) vagy ASIO, a haladó hangkimenet beállítása szerint. */
using WinPlayerOutput = BasicWinPlayerOutput<WasapiPlayerOutput>;
}
#include "updater.hpp"
#include "volume_store.hpp"
#include "health_monitor.hpp"
#include "report_sender.hpp"
#include "device_format.hpp"

using namespace ee_analyzer;

namespace {
// A „most szól” sáv hangerő-csúszkája: az alapértelmezett lejátszóeszköz hangereje (mint a tálca hangerő-szabályzójáé)
const IID kIID_IAudioEndpointVolume = {0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};

template <class F>
bool withEndpointVolume(F&& fn, const std::wstring& deviceId = {}) {
    const HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        win::ComPtr<IMMDeviceEnumerator> en;
        win::ComPtr<IMMDevice> dev;
        win::ComPtr<IAudioEndpointVolume> vol;
        if (SUCCEEDED(CoCreateInstance(win::kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, win::kIID_IMMDeviceEnumerator,
                                       reinterpret_cast<void**>(en.put())))) {
            const HRESULT ghr = deviceId.empty()
                ? en->GetDefaultAudioEndpoint(eRender, eConsole, dev.put())
                : en->GetDevice(deviceId.c_str(), dev.put());
            if (SUCCEEDED(ghr) &&
                SUCCEEDED(dev->Activate(kIID_IAudioEndpointVolume, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(vol.put())))) {
                ok = fn(vol.p);
            }
        }
    }
    if (SUCCEEDED(ci)) CoUninitialize();
    return ok;
}

std::string endpointVolumeJson(const std::wstring& deviceId = {}) {
    float level = 0.0f;
    BOOL muted = FALSE;
    if (!withEndpointVolume([&](IAudioEndpointVolume* v) {
            return SUCCEEDED(v->GetMasterVolumeLevelScalar(&level)) && SUCCEEDED(v->GetMute(&muted));
        }, deviceId))
        return {};
    return ",\"volume\":{\"level\":" + std::to_string(level) + ",\"muted\":" + (muted ? "true" : "false") + "}";
}

/**
 * Van-e az eszköznek hardveres hangereje. Ha nem olvasható, nincs (false): a csúszka ilyenkor a digitális úton
 * szabályoz, és nem hat csendben egy olyan hangerőre, amelyet nem lehet állítani.
 */
bool endpointHardwareVolume(const std::wstring& deviceId = {}) {
    DWORD mask = 0;
    if (!withEndpointVolume([&](IAudioEndpointVolume* v) { return SUCCEEDED(v->QueryHardwareSupport(&mask)); }, deviceId))
        return false;
    return (mask & ENDPOINT_HARDWARE_SUPPORT_VOLUME) != 0;
}

void setEndpointVolume(double level, int mute, const std::wstring& deviceId = {}) {
    withEndpointVolume([&](IAudioEndpointVolume* v) {
        if (level >= 0.0) v->SetMasterVolumeLevelScalar(static_cast<float>(std::min(1.0, level)), nullptr);
        if (mute >= 0) v->SetMute(mute ? TRUE : FALSE, nullptr);
        return true;
    }, deviceId);
}
} // namespace

namespace {

std::wstring exeDirectory() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf, n);
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring(L".") : p.substr(0, slash);
}

bool fileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

void openGui() {
    const std::wstring dir = exeDirectory();
    // Saját ablakos felület (WebView2); ha nincs meg, a böngészős megnyitás a tartalék
    const std::wstring app = dir + L"\\AqulifyGui.exe";
    if (fileExists(app)) {
        const INT_PTR r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", app.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL));
        if (r > 32) {
            std::cout << "[GUI] Felület megnyitva saját ablakban.\n";
            return;
        }
        std::cout << "[GUI] Az AqulifyGui.exe nem indítható (ShellExecute: " << static_cast<long long>(r)
                  << ", GetLastError: " << GetLastError() << ").\n";
    } else {
        std::cout << "[GUI] Az AqulifyGui.exe hiányzik a motor mellől (telepítsd újra; a vírusirtó karanténba tehette).\n";
    }
    // A régi (4.x) felület megszűnt (2026-12-21): az 5.0-t közvetlenül nyitjuk meg (gui\gui5\index.html)
    for (const std::wstring& candidate : { dir + L"\\gui\\gui5\\index.html",
                                           dir + L"\\gui5\\index.html",
                                           dir + L"\\..\\gui5\\index.html" }) {
        if (fileExists(candidate)) {
            // Saját alkalmazásablak az Edge-dzsel (--app: fülek és címsor nélkül); végső tartalék a böngésző
            std::wstring url = L"file:///" + candidate;
            for (auto& c : url) if (c == L'\\') c = L'/';
            std::wstring open = candidate;
            // A böngészőben nyíló felület a helyi kulcsot az indítólaptól kapja (bridge_key.hpp)
            std::string keyErr;
            if (const auto page = bridge_key::launchPage(aq_i18n::narrow(url), keyErr); !page.empty()) {
                open = page.wstring();
                url = L"file:///" + open;
                for (auto& c : url) if (c == L'\\') c = L'/';
            } else {
                std::cout << "[GUI] Az indítólap nem írható (" << keyErr << "); a felület így nem tud csatlakozni.\n";
            }
            const std::wstring args = L"--app=\"" + url + L"\" --window-size=1480,940";
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"msedge.exe", args.c_str(), nullptr, SW_SHOWNORMAL)) > 32) {
                std::cout << "[GUI] Felület megnyitva saját ablakban (Edge alkalmazásmód).\n";
                return;
            }
            ShellExecuteW(nullptr, L"open", open.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            std::cout << "[GUI] Grafikus felület megnyitva az alapértelmezett böngészőben.\n";
            return;
        }
    }
    std::cout << "[GUI] A gui\\gui5\\index.html nem található az exe mellett.\n";
}


// A GUI ugyanezt a listát próbálja végig (gui5/src/ws/client.ts: DEFAULT_WS_PORTS).
// A 8080 csak tartalék: gyakran foglalja más program (fejlesztői szerverek, proxyk).
const int kEnginePorts[] = { 47810, 47811, 47812, 47813, 47814, 8080 };

// Melyik folyamat figyel az adott 127.0.0.1 / 0.0.0.0 TCP porton? (üres, ha nem deríthető ki)
std::wstring portOwner(int port) {
    ULONG size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    std::vector<unsigned char> buf(size + 1024);
    size = static_cast<ULONG>(buf.size());
    if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) return {};
    const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buf.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const auto& row = table->table[i];
        if (ntohs(static_cast<u_short>(row.dwLocalPort)) != port) continue;
        std::wstring name = L"PID " + std::to_wstring(row.dwOwningPid);
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.dwOwningPid)) {
            wchar_t path[MAX_PATH];
            DWORD n = MAX_PATH;
            if (QueryFullProcessImageNameW(h, 0, path, &n)) {
                std::wstring full(path, n);
                const size_t sl = full.find_last_of(L"\\/");
                name = (sl == std::wstring::npos ? full : full.substr(sl + 1)) + L" (" + name + L")";
            }
            CloseHandle(h);
        }
        return name;
    }
    return {};
}

// ---------------------------------------------------------------- EQ profilok, hálózati elérés
// A felület JSON dokumentuma: %APPDATA%\Aqulify\presets.json (felhasználónként, újraindítás után is megmarad);
// a hálózati elérés beállításai és a párosított eszközök: %APPDATA%\Aqulify\remote.json
std::wstring userFilePath(const wchar_t* name, bool createDir) {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH) ? std::wstring(buf) : win::dataDirectory(createDir);
    dir += L"\\Aqulify";
    if (createDir) CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\" + name;
}

std::wstring presetFilePath(bool createDir) { return userFilePath(L"presets.json", createDir); }

std::string readSmallFile(const std::wstring& path, size_t maxBytes) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string out;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= static_cast<LONGLONG>(maxBytes)) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr)) read = 0;
        out.resize(read);
    }
    CloseHandle(f);
    return out;
}

bool writeFileAtomic(const std::wstring& path, const std::string& doc) {
    const std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(f, doc.data(), static_cast<DWORD>(doc.size()), &written, nullptr);
    CloseHandle(f);
    if (!ok || written != doc.size()) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::string loadPresetFile() {
    // Régi név (AetherAudio, 1.4.8-ig): a profilok egyszeri átvétele
    {
        const std::wstring now = presetFilePath(false);
        std::wstring old = now;
        const size_t k = old.rfind(L"\\Aqulify\\");
        if (k != std::wstring::npos && GetFileAttributesW(now.c_str()) == INVALID_FILE_ATTRIBUTES) {
            old.replace(k, 9, std::wstring(L"\\Aether") + L"Audio\\");
            if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES) {
                presetFilePath(true);
                CopyFileW(old.c_str(), now.c_str(), TRUE);
            }
        }
    }
    return readSmallFile(presetFilePath(false), kBridgeMaxPresetBytes);
}

bool savePresetFile(const std::string& doc) { return writeFileAtomic(presetFilePath(true), doc); }

// IR-tár: az IR-profilok impulzusválaszai (%APPDATA%\Aqulify\irs\<azonosító>.bin, az ir.bin formátumában)
std::wstring libraryIrPath(const std::string& id, bool createDir) {
    const std::wstring dir = userFilePath(L"irs", createDir);
    if (createDir) CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\" + std::wstring(id.begin(), id.end()) + L".bin";   // az azonosító csak 0-9 és a-z
}

std::string loadLibraryIr(const std::string& id) {
    return isValidIrId(id) ? readSmallFile(libraryIrPath(id, false), 8u << 20) : std::string();
}

bool saveLibraryIr(const std::string& id, const std::string& bytes) {
    return isValidIrId(id) && !bytes.empty() && writeFileAtomic(libraryIrPath(id, true), bytes);
}

bool removeLibraryIr(const std::string& id) {
    return isValidIrId(id) && DeleteFileW(libraryIrPath(id, false).c_str()) != 0;
}

bool hasArg(int argc, char** argv, const char* a) {
    for (int i = 1; i < argc; ++i) if (std::strcmp(argv[i], a) == 0) return true;
    return false;
}

/**
 * A beépített lejátszó saját DSP-lánca a kizárólagos módhoz (WASAPI exclusive): ilyenkor az Equalizer APO kimarad,
 * ezért a lánc itt, a lejátszó kimenetének szálán fut (mint macOS-en). A beállítások és az IR ugyanazok, mint amelyeket
 * a motor a pluginnak küld; a feldolgozott jel a vízesésnek és a mérőknek a saját lehallgatóba kerül.
 */
class PlayerDsp : public player::ExclusiveDsp {
public:
    explicit PlayerDsp(const ParamData& initial = transparentParams()) : tap_(std::make_unique<SharedTapRing>()) {
        chain_.setSampleRate(48000);
        chain_.startWorker();
        params_.write(initial);
    }
    ~PlayerDsp() override { chain_.stopWorker(); }

    void setParams(const ParamData& p) { params_.write(p); }
    void submitIr(IrData ir) { chain_.submitIr(std::move(ir)); }
    /** A betöltött impulzusválasz saját késése (ms); a pluginé ugyanez, mert ugyanazt a szűrőt kapja. */
    double irDelayMs(const ParamData& d) const { return 1000.0 * chain_.irDelaySeconds(d); }
    /** Élő korlát: csak amíg a rendszerhang-híd hangja megy a láncon; a lejátszó a teljes beállítással szól. */
    void setLiveCap(bool on) { chain_.setLiveCap(on); }
    /** A felhasználó választása: a DAC hardveres hangereje (true) vagy a digitális (false). A következő számtól hat. */
    void setHardwarePref(bool on) { hwPref_ = on; }
    /**
     * Natív DSD-n a digitális hangerő és a némítás nem hat: csak 100 %-on, vagy ha az eszköz hardveres hangereje szabályoz. A
     * hwVolume_ a legutóbbi PCM-nyitásé, ezért itt a mostani választás és eszköz számít.
     */
    bool nativeDsdAllowed(const std::wstring& deviceId) const {
        return (!muted_.load() && level_.load() >= 1.0f) || (hwPref_.load() && endpointHardwareVolume(deviceId));
    }
    /** Az éppen használt valódi kimeneti végpont azonosítója (üres = rendszer alapértelmezettje; a hídnál a valódi DAC). */
    void setActiveDeviceFn(std::function<std::wstring()> fn) {
        std::lock_guard<std::mutex> lk(devFnMu_);
        activeDeviceFn_ = std::move(fn);
    }

    /**
     * Digitális hangerő (a felület csúszkája, 0..1) és némítás. Csak hardveres hangerő nélküli eszközön hat; ott a lánc
     * végén (a limiter után, a dither előtt) szabályoz. Hardveres hangerőnél a lánc kimenete érintetlen (bitpontos).
     */
    void setVolume(double level, int mute) {
        if (level >= 0.0) level_ = static_cast<float>(std::clamp(level, 0.0, 1.0));
        if (mute >= 0) muted_ = mute != 0;
        applyVolume();
    }
    bool hardwareVolume() const { return hwVolume_.load(); }
    double volumeLevel() const { return level_.load(); }
    bool volumeMuted() const { return muted_.load(); }
    /** A digitális hangerő nem halkít (100 %, nincs némítva), vagy az eszköz hardveres hangereje szabályoz. */
    bool volumeUnity() const { return hwVolume_.load() || (!muted_.load() && level_.load() >= 1.0f); }
    /** A beállított lánc nem módosítja a jelet (a beállításból, futó kimenet nélkül is). Bizonytalan olvasásnál hamis. */
    bool chainTransparent() const {
        ParamData pd;
        uint32_t seq = 0;
        for (int i = 0; i < 10; ++i)
            if (params_.tryRead(pd, seq)) return !AetherChain::modifiesSignal(pd);
        return false;
    }
    std::string volumeJson() const {
        return ",\"volume\":{\"level\":" + std::to_string(level_.load()) + ",\"muted\":" + (muted_.load() ? "true" : "false") +
               ",\"digital\":true}";
    }
    /** A digitális hangerő módosítja-e most a jelet (nem bitpontos). */
    bool volumeTouches() const { return chain_.outputGain() != 1.0f; }

    // ---- player::ExclusiveDsp (a kimenet szálán)
    void prepare(uint32_t rate, uint32_t blockFrames, int ditherBits) override {
        // a hardveres út csak akkor, ha a felhasználó azt választotta és a valódi céleszköz tényleg tud hangerőt
        std::wstring devId;
        {
            std::lock_guard<std::mutex> lk(devFnMu_);
            if (activeDeviceFn_) devId = activeDeviceFn_();
        }
        hwVolume_ = hwPref_.load() && endpointHardwareVolume(devId);
        applyVolume();
        std::cout << "[Lejátszó] Hangerő kizárólagos módban: "
                  << (hwVolume_ ? "az eszköz hardveres hangereje" : "digitális (a DSP-lánc végén)")
                  << (hwPref_.load() == hwVolume_ ? "" : " (a hardveres hangerő nem érhető el)") << ".\n";
        chain_.setSampleRate(rate);
        chain_.reset();
        chain_.snapOutputGain();         // az első minta is a beállított hangerőn
        rate_ = rate;
        bits_ = ditherBits;
        chain_.setDeviceDitherBits(ditherBits);
        appliedSeq_ = 0;                 // a beállítás újra, az új bitmélységgel
        L_.assign(blockFrames, 0.0f);
        R_.assign(blockFrames, 0.0f);
    }

    void process(float* lr, size_t n) override {
        const unsigned int oldCsr = _mm_getcsr();
        _mm_setcsr(oldCsr | 0x8040);     // FTZ | DAZ (mint a pluginban)
        const uint32_t seq = params_.currentSeq();
        if (seq != appliedSeq_ && (seq & 1u) == 0) {
            ParamData pd;
            uint32_t readSeq = 0;
            if (params_.tryRead(pd, readSeq)) {
                if (bits_) pd.ditherBits = bits_;   // a dither a kimenet tényleges bitmélységére
                chain_.applyParamsRT(pd);
                transparent_.store(!AetherChain::modifiesSignal(pd), std::memory_order_relaxed);
                appliedSeq_ = readSeq;
            }
        }
        if (L_.size() < n) { L_.resize(n); R_.resize(n); }   // nem várt blokkméret (nem fordulhat elő)
        for (size_t i = 0; i < n; ++i) { L_[i] = lr[2 * i]; R_[i] = lr[2 * i + 1]; }
        chain_.process(L_.data(), R_.data(), n);
        // 384 kHz fölött a modulok bekapcsolva sem futnak, és a lánc nem vág
        const bool bypassed = chain_.dspBypassedForRate();
        untouched_ = (bypassed || chain_.passThroughRT()) && player::sameSignal(lr, L_.data(), R_.data(), n, bypassed ? HUGE_VALF : 1.0f);
        for (size_t i = 0; i < n; ++i) { lr[2 * i] = L_[i]; lr[2 * i + 1] = R_[i]; }
        tap_->write(L_.data(), R_.data(), static_cast<uint32_t>(n));
        gr_.store(static_cast<float>(chain_.gainReductionDb()), std::memory_order_relaxed);
        bass_.store(static_cast<float>(chain_.bassHarmonicsDb()), std::memory_order_relaxed);
        harmIn_.store(chain_.harmonicsInput(), std::memory_order_relaxed);
        latency_.store(chain_.dspLatencySamples(static_cast<uint32_t>(n)), std::memory_order_relaxed);
        delayMs_.store(static_cast<float>(chain_.audibleDelayMs(static_cast<uint32_t>(n))), std::memory_order_relaxed);
        lastData_.store(GetTickCount64(), std::memory_order_relaxed);
        _mm_setcsr(oldCsr);
    }

    bool untouched() const noexcept override { return untouched_; }
    size_t latencySamples() const override { return latency_.load(std::memory_order_relaxed); }
    /** Mennyivel később szól a jel a láncon át (ms; av_delay_export.hpp). */
    double audibleDelayMs() const { return delayMs_.load(std::memory_order_relaxed); }
    /**
     * Tekerés, szünet, kézi számváltás: a lánc a következő blokk előtt üres. Csak ha a lánc módosítja a jelet (vagy a
     * kikapcsolása még folyik, és késleltet): az ürítés 5 ms-os felúsztatást indít, a bitpontos út pedig érintetlen marad.
     */
    void flush() override {
        if (!transparent_.load(std::memory_order_relaxed) || latencySamples() > 0) chain_.requestFlush();
    }
    void setInputModified(bool modified) noexcept override { chain_.setInputModified(modified); }
    void newTrack() noexcept override { chain_.newTrack(); }

    // ---- a motornak (bármely szálról)
    const SharedTapRing& tap() const { return *tap_; }
    /** A „Mit változtat?” kép mérőpárja (AetherChain::changeView). */
    change::ChangeHost& changeView() noexcept { return chain_.changeView(); }
    bool dspBypassed() const { return chain_.dspBypassedForRate(); }
    uint32_t sampleRate() const { return rate_.load(); }
    double gainReductionDb() const { return gr_.load(); }
    double bassHarmonicsDb() const { return bass_.load(); }
    HarmonicsLive harmonicsInput() const { return harmIn_.load(); }
    CompressorLive compressorLive() const { return chain_.compressorLive(); }
    bool transparent() const { return transparent_.load(); }
    MonoRuntime monoRuntime(const ParamData& wanted) const { return chain_.monoRuntime(wanted); }
    uint64_t lastDataMs() const { return lastData_.load(); }
    // Túlterhelés-figyelő (1w; a ChainPlayerDsp mintájára): a lánc FIR- és konvolver-segédszálainak T4-e és CPU-ideje.
    // A lejátszó és a rendszerhang-híd ugyanezt a láncot használja, ezért ez egyetlen forrás (figyelő szál olvassa).
    uint64_t helperStops() const noexcept { return chain_.helperStops(); }
    bool helperFallbackActive() const noexcept { return chain_.helperFallbackActive(); }
    load::HelperModulesCpuSnapshot helperCpuSnapshot() const noexcept { return chain_.helperCpuSnapshot(); }
    std::string magicDiagJson() const {
        magic::MagicDiag d;
        return chain_.magicDiag(d) ? magic::diagToJson(d) : std::string();
    }

private:
    void applyVolume() {
        const float l = level_.load();
        // hallás szerinti skála: 0 → néma, 1 → 0 dB, közte dB-ben egyenletesen (-50 dB-ig)
        float g = muted_.load() || l <= 0.0f ? 0.0f : (l >= 1.0f ? 1.0f : std::pow(10.0f, (l - 1.0f) * 50.0f / 20.0f));
        if (hwVolume_.load()) g = 1.0f;
        chain_.setOutputGain(g);
    }

    AetherChain chain_;
    ParamBlock params_;
    std::unique_ptr<SharedTapRing> tap_;
    std::vector<float> L_, R_;
    bool untouched_ = false;                 // a legutóbbi process() érintetlenül hagyta-e a jelet (csak a kimenet szálán)
    uint32_t appliedSeq_ = 0;
    int bits_ = 0;
    std::atomic<uint32_t> rate_{48000};
    std::atomic<float> gr_{0.0f}, bass_{-100.0f};
    std::atomic<HarmonicsLive> harmIn_{HarmonicsLive{}};
    std::atomic<bool> transparent_{true};
    std::atomic<size_t> latency_{0};
    std::atomic<float> delayMs_{0.0f};
    std::atomic<uint64_t> lastData_{0};
    std::atomic<float> level_{1.0f};
    std::atomic<bool> muted_{false};
    std::atomic<bool> hwVolume_{false}, hwPref_{false};
    std::mutex devFnMu_;
    std::function<std::wstring()> activeDeviceFn_;
};

/** Az EQ APO plugin közös memóriájának figyelése és a jelforrás kiválasztása. */
class SourceManager {
public:
    SourceManager(win::WasapiLoopback& lb, PlayerDsp& dsp, player::WinPlayerOutput& out)
        : loopback_(lb), player_(dsp), playerOut_(out), apoDevice_(loadApoDevice()) {}

    /**
     * A rendszerhang-híd (win_live_bridge.hpp) állapota. Amíg a híd fut, a programok hangja a virtuális kábelen át a
     * motor DSP-láncába (PlayerDsp) jut, és onnan kizárólagos módban a valódi eszközre: a DSP a motorban fut. A kábelen
     * is ott lehet az Equalizer APO a pluginnal; az ilyenkor átengedő beállítást kap, különben a lánc kétszer futna le.
     */
    void setBridgeActiveFn(std::function<bool()> fn) {
        std::lock_guard<std::mutex> lk(mutex_);
        bridgeActiveFn_ = std::move(fn);
    }

    /** A pluginnak szánt beállítás: a híd alatt minden modul ki (bitpontos átengedés), egyébként a felület lánca. */
    static ParamData pluginParamsFor(const ParamData& p, bool bridgeActive) {
        if (!bridgeActive) return p;
        ParamData q = p;
        q.flags &= kFlagInitialized | kProfileLoadMask;   // a számláló marad: a híd leállása nem profilbetöltés
        return q;
    }

    /**
     * Élő korlát (live_source_cap.hpp; bármely szálról): a híd alatt a motor lánca, különben a plugin kapja a léptetett
     * beállítást. A mentett beállítás (lastParams_) nem változik.
     */
    void setLiveCap(bool on) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (on == liveCapOn_) return;
        liveCapOn_ = on;
        std::cout << "[Hangminőség] Az élő út késési korlátja: " << (on ? "be" : "ki") << "\n";
        player_.setLiveCap(on && bridgeActive_);
        if (!bridgeActive_) writePluginLocked();
    }
    /** Változtatna-e a korlát a mostani láncon (különben a hangforrást nem kell figyelni). */
    bool liveCapMatters() {
        std::lock_guard<std::mutex> lk(mutex_);
        return liveCapOn_ || liveq::chainLatency(lastParams_, 48000, fir48_) > static_cast<size_t>(std::max(0, lastParams_.liveCapMs)) * 48;
    }
    /** A beépített lejátszó most nyit: a lánca a teljes beállítással induljon (a poll() a hídnál visszakapcsolja). */
    void playerTakesChain() {
        std::lock_guard<std::mutex> lk(mutex_);
        player_.setLiveCap(false);
    }

    /** Rendszeresen hívandó (pl. 250 ms-onként) a fő szálból. */
    void poll() {
        std::lock_guard<std::mutex> lk(mutex_);
        // A rendszerhang-híd indulása / leállása: a forrás és a plugin beállítása ehhez igazodik
        const bool bridge = bridgeActiveFn_ && bridgeActiveFn_() && !playerOut_.exclusiveActive();
        if (bridge != bridgeActive_) {
            bridgeActive_ = bridge;
            std::cout << (bridge ? "[Forrás] Rendszerhang-híd: a DSP a motorban fut (a kábelen a plugin átenged).\n"
                                 : "[Forrás] A rendszerhang-híd leállt: a DSP ismét az Equalizer APO pluginban fut.\n");
            writePluginLocked();
        }
        player_.setLiveCap(liveCapOn_ && bridgeActive_);
        // A lépcsők a plugin mintavételétől függnek: rátaváltáskor újra
        if (liveCapOn_ && !bridgeActive_ && mapping_.state() && mapping_.state()->sampleRate.load() != pluginCapRate_) writePluginLocked();
        if (!mapping_.state()) {
            if (mapping_.open()) {
                std::cout << "[Plugin] Aqulify EQ APO plugin közös memória megtalálva ("
                          << (mapping_.isGlobal() ? "Global" : "Local") << ").\n";
                // A GUI-ban beállított, mentett lánc átadása a pluginnak
                // (a régi, leállás előtti lánc nem maradhat élesen; a híd alatt átengedés)
                writePluginLocked();
                {
                    std::lock_guard<std::mutex> ik(irMutex_);
                    if (!ir_.empty()) win::writeIrBlock(mapping_.state()->ir, ir_);
                }
                pluginReadPos_ = mapping_.state()->tap.writePos.load();
            }
        }
        // A lejátszó kizárólagos módban: a hang nem megy át a pluginon, a mérés a lejátszó saját láncából jön
        const bool excl = playerOut_.exclusiveActive();
        if (excl != playerActive_) {
            playerActive_ = excl;
            std::cout << (excl ? "[Forrás] Beépített lejátszó, kizárólagos mód (a DSP a motorban fut).\n"
                               : "[Forrás] A kizárólagos mód véget ért.\n");
            playerReadPos_ = player_.tap().writePos.load();
            lastPlayerData_ = GetTickCount64();
            if (!excl) {
                if (pluginActive_ && mapping_.state()) pluginReadPos_ = mapping_.state()->tap.writePos.load();
                loopbackReadPos_ = loopback_.ring().writePos.load();
            }
        }
        refreshApoOnDeviceLocked();
        // A plugin csak akkor a forrás, ha a mostani eszköz hangját dolgozza fel: ha ezen az eszközön nincs Equalizer
        // APO (pl. új USB DAC), a plugin egy másik eszközön fut, a zene feldolgozás nélkül szól. Ilyenkor a vízesés a
        // loopbackből kap jelet, és a felület megmondja, mit kell bekapcsolni.
        const bool rawPluginAlive = pluginAliveLocked();
        pluginSeen_ = rawPluginAlive;
        const bool alive = pluginServesDevice(rawPluginAlive, apoOnDevice_);
        if (alive != pluginActive_) {
            pluginActive_ = alive;
            if (alive) pluginReadPos_ = mapping_.state()->tap.writePos.load();
            else loopbackReadPos_ = loopback_.ring().writePos.load();
            playback_.reset();   // a lejátszás mérése a plugin leállásától indul
        }
        // A [Forrás] naplósor hiszterézissel (2,5 s) íródik, hogy a pillanatnyi audiodg/plugin újrapéldányosítás
        // ne szemetelje tele a naplót (a tényleges jelforrás-váltás fent azonnal megtörténik).
        const int srcKind = alive ? kSrcApo : (rawPluginAlive ? kSrcLoopbackNoApo : kSrcLoopback);
        int loggedKind = 0;
        // a híd alatt a forrás a motor (fent naplózva); a kábel plugin / loopback váltakozása nem érdekes
        if (sourceLog_.update(srcKind, GetTickCount64(), loggedKind) && !bridgeActive_) {
            if (loggedKind == kSrcLoopbackNoApo)
                std::cout << "[Forrás] A mostani eszközön nincs bekapcsolva az Equalizer APO: WASAPI loopback (csak "
                             "analízis); a plugin egy másik eszközön fut.\n";
            else if (loggedKind == kSrcApo)
                std::cout << "[Forrás] EQ APO plugin jel aktív (DSP élőben vezérelhető).\n";
            else
                std::cout << "[Forrás] WASAPI loopback (csak analízis; a DSP-hez az EQ APO plugin kell).\n";
        }
        if (!loopback_.active()) playback_.reset();   // nincs lehallgatás (nincs eszköz): nincs lejátszás
        // Az eszköz, amelyen a plugin fut (az alapértelmezett lejátszóeszköz): ha később egy másik eszközre
        // vált a hang (pl. bedugott USB hangkártya), a felület meg tudja mondani, hol működött eddig
        if (pluginActive_ && apoOnDevice_ == ApoOnDevice::Yes) {   // csak biztosan feldolgozott eszközt jegyzünk meg
            const std::string dev = loopback_.deviceName();
            if (!dev.empty() && dev != apoDevice_) {
                apoDevice_ = dev;
                saveApoDevice(dev);
            }
        }
    }

    size_t pull(float* lr, size_t maxFrames) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) {
            const size_t n = readTapRing(player_.tap(), playerReadPos_, lr, maxFrames);
            const uint64_t now = GetTickCount64();
            if (n > 0) {
                lastPlayerData_ = now;
                return n;
            }
            // szünetben (vagy DoP módban, ahol a DSP kimarad) nincs feldolgozás: csend, hogy a vízesés és a mérők lecsengjenek
            if (now - player_.lastDataMs() > 100 && now - lastPlayerData_ > 20) {
                const uint64_t ms = std::min<uint64_t>(now - lastPlayerData_, 100);
                const uint32_t sr = playerOut_.dopActive() ? playerOut_.currentRate() : player_.sampleRate();
                const size_t frames = std::min<size_t>(maxFrames, static_cast<size_t>(ms * (sr ? sr : 48000) / 1000));
                std::fill(lr, lr + frames * 2, 0.0f);
                lastPlayerData_ = now;
                return frames;
            }
            return 0;
        }
        if (pluginActive_ && mapping_.state()) {
            const AetherSharedState* st = mapping_.state();
            const size_t n = readTapRing(st->tap, pluginReadPos_, lr, maxFrames);
            const uint64_t now = GetTickCount64();
            if (n > 0) {
                lastPluginData_ = now;
                return n;
            }
            // Az EQ APO szünetben nem hívja a plugint: csendet adunk, hogy a vízesés lecsengjen
            const uint64_t tick = st->ownerTickMs.load();
            if (now - tick > 100 && now - lastPluginData_ > 20) {
                const uint64_t ms = std::min<uint64_t>(now - lastPluginData_, 100);
                const size_t frames = std::min<size_t>(maxFrames, static_cast<size_t>(ms * st->sampleRate.load() / 1000));
                std::fill(lr, lr + frames * 2, 0.0f);
                lastPluginData_ = now;
                return frames;
            }
            return 0;
        }
        const size_t n = readTapRing(loopback_.ring(), loopbackReadPos_, lr, maxFrames);
        playback_.push(lr, n, loopback_.sampleRate());   // szól-e a zene, miközben a plugin nem fut
        return n;
    }

    double sampleRate() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) return playerOut_.dopActive() ? playerOut_.currentRate() : player_.sampleRate();
        if (pluginActive_ && mapping_.state()) return mapping_.state()->sampleRate.load();
        return loopback_.sampleRate();
    }

    /** Csak a motorban futó láncból ismert; az APO plugin a közös memórián nem adja át (known = false). */
    MonoRuntime monoRuntime(const ParamData& w) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) return playerOut_.dopActive() ? MonoRuntime{} : player_.monoRuntime(w);
        if (bridgeActive_) return player_.monoRuntime(w);
        return MonoRuntime{};
    }

    /** A „Mit változtat?” képhez a szóló lánc. A rendszerhang lánca a pluginban, másik folyamatban fut: ott még nem mérhető. */
    change::ChangeSource changeSource() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_ && playerOut_.dopActive()) return { nullptr, "dsd" };
        if (!playerActive_ && !bridgeActive_) return { nullptr, "plugin" };
        return player_.dspBypassed() ? change::ChangeSource{ nullptr, "rate" } : change::ChangeSource{ &player_.changeView(), "ok" };
    }

    /** A Bass Enhancer felharmonikus-szintje (dB) a pluginból; plugin nélkül nincs feldolgozás (-100). */
    double bassHarmonicsDb() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) return playerOut_.dopActive() ? -100.0 : player_.bassHarmonicsDb();
        if (bridgeActive_) return player_.bassHarmonicsDb();
        if (pluginActive_ && mapping_.state()) return mapping_.state()->bassHarmonicsDb.load();
        return -100.0;
    }

    /** A Felharmonikusok végfok-modelljének élő értékei a szóló láncból; in = -1: nem fut. */
    HarmonicsLive harmonicsInput() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) return playerOut_.dopActive() ? HarmonicsLive{} : player_.harmonicsInput();
        if (bridgeActive_) return player_.harmonicsInput();
        if (pluginActive_ && mapping_.state()) return mapping_.state()->harmonicsInput.load();
        return {};
    }

    /** A Kompresszor élő értékei a szóló láncból; bands = 0: nem fut. */
    CompressorLive compressorLive() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) return playerOut_.dopActive() ? CompressorLive{} : player_.compressorLive();
        if (bridgeActive_) return player_.compressorLive();
        if (pluginActive_ && mapping_.state()) return comp::load(mapping_.state()->compressorLive);
        return {};
    }

    /** A programok hangját feldolgozó plugin láncának késése (ms); 0, ha a mostani eszközön nem az dolgozik. */
    double pluginDelayMs() {
        std::lock_guard<std::mutex> lk(mutex_);
        return pluginActive_ && !bridgeActive_ && mapping_.state() ? mapping_.state()->chainDelayMs.load() : 0.0;
    }
    /** A programok hangját most vivő lánc késése (ms) a felületnek; nullopt: egy másodperce nem megy rajta hang. */
    std::optional<double> liveChainDelayMs() {
        std::lock_guard<std::mutex> lk(mutex_);
        const uint64_t now = GetTickCount64();
        if (bridgeActive_) return now - player_.lastDataMs() < 1000 ? std::optional<double>(player_.audibleDelayMs()) : std::nullopt;
        const AetherSharedState* st = mapping_.state();
        if (!pluginActive_ || !st || now - st->ownerTickMs.load() >= 1000) return std::nullopt;
        return st->chainDelayMs.load();
    }
    /** Ugyanez a megadott eszközön (üres: az alapértelmezett): a film a felületen választott kimenetre szól. A főszál hívja. */
    double pluginDelayMsOn(const std::wstring& deviceId) {
        if (deviceId.empty()) return pluginDelayMs();
        const uint64_t now = GetTickCount64();
        if (deviceId != videoDevice_ || now - videoCheckedAt_ > 5000) {
            videoDevice_ = deviceId;
            videoCheckedAt_ = now;
            videoApo_ = win::apoOnRenderDevice(deviceId);
        }
        std::lock_guard<std::mutex> lk(mutex_);
        return videoApo_ != ApoOnDevice::No && !bridgeActive_ && pluginAliveLocked() ? mapping_.state()->chainDelayMs.load() : 0.0;
    }

    /** Fut-e a bővítmény, és be van-e kapcsolva ezen a végponton. Zár nélkül (a kimenet szála kérdezi nyitás közben). */
    bool pluginServes(const std::wstring& deviceId) const {
        return pluginSeen_.load() && win::apoOnRenderDevice(deviceId) == ApoOnDevice::Yes;
    }

    /** Új konvolver IR a GUI-ból: tárolás, mentés a pluginnak, és átadás a közös memórián. */
    void setIr(IrData&& ir) {
        {
            std::lock_guard<std::mutex> ik(irMutex_);
            ir_ = std::move(ir);
            if (!win::saveIrFile(ir_)) std::cout << "[IR] Figyelem: az ir.bin nem menthető a ProgramData mappába.\n";
            player_.submitIr(ir_);
        }
        std::lock_guard<std::mutex> lk(mutex_);
        if (mapping_.state()) {
            std::lock_guard<std::mutex> ik(irMutex_);
            if (ir_.empty()) {
                // "Nincs IR" jelzése: üres blokk új sorszámmal
                IrData none;
                win::writeIrBlock(mapping_.state()->ir, none);
            } else {
                win::writeIrBlock(mapping_.state()->ir, ir_);
            }
        }
    }

    IrData irCopy() {
        std::lock_guard<std::mutex> ik(irMutex_);
        return ir_;
    }

    void loadStoredIr() {
        IrData ir;
        if (win::loadIrFile(ir)) {
            std::cout << "[IR] Mentett impulzusválasz: " << ir.name << " (" << ir.frames() << " minta)\n";
            std::lock_guard<std::mutex> ik(irMutex_);
            ir_ = std::move(ir);
            player_.submitIr(ir_);
        }
    }

    /** Az élő lánc (mérés alatt a mérési) a lejátszó láncának és a pluginnak; a poll() is a legutóbb kiküldöttet adja át. */
    void pushParams(const ParamData& p) {
        std::lock_guard<std::mutex> lk(mutex_);
        lastParams_ = p;
        player_.setParams(p);
        writePluginLocked();
    }

    /** Rövid, emberi leírás a tálcaikonhoz. */
    std::wstring label() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) {
            wchar_t buf[96];
            if (playerOut_.asioActive()) {
                swprintf(buf, 96, playerOut_.dopActive() ? L"ASIO DSD (%.1f kHz)" : L"ASIO (%.1f kHz)",
                         playerOut_.currentRate() / 1000.0);
            } else if (playerOut_.dopActive()) {
                swprintf(buf, 96, L"WASAPI exclusive DoP (%.1f kHz)", playerOut_.currentRate() / 1000.0);
            } else {
                swprintf(buf, 96, L"WASAPI exclusive (%.1f kHz)", player_.sampleRate() / 1000.0);
            }
            return buf;
        }
        if (bridgeActive_) {
            return win::systemAudioLabel(player_.sampleRate() / 1000.0);
        }
        if (pluginActive_ && mapping_.state()) {
            wchar_t buf[96];
            swprintf(buf, 96, L"EQ APO plugin (%.1f kHz)", mapping_.state()->sampleRate.load() / 1000.0);
            return buf;
        }
        return L"WASAPI loopback – " + win::utf8ToWide(loopback_.deviceName());
    }

    std::string statusFields() {
        std::lock_guard<std::mutex> lk(mutex_);
        std::string s = "\"platform\":\"windows\"";
        char buf[160];
        if (playerActive_) {
            const bool dop = playerOut_.dopActive();
            const uint32_t sr = dop ? playerOut_.currentRate() : player_.sampleRate();
            const bool asio = playerOut_.asioActive();
            std::snprintf(buf, sizeof(buf), ",\"source\":\"%s\",\"dspActive\":%s,\"sr\":%u,\"gr\":%.2f",
                          asio ? (dop ? "ASIO (DSD)" : "ASIO") : dop ? "WASAPI exclusive (DoP)" : "WASAPI exclusive",
                          dop ? "false" : "true", sr, dop ? 0.0 : player_.gainReductionDb());
            s += buf;
            s += ",\"dspState\":\"active\"";
        } else if (bridgeActive_) {
            // Rendszerhang-híd: a lánc a motorban fut (a kábelen a plugin átenged), a mintavétel a valódi eszközé
            std::snprintf(buf, sizeof(buf), ",\"source\":\"%s\",\"dspActive\":true,\"sr\":%u,\"gr\":%.2f",
                          "System audio bridge", player_.sampleRate(), player_.gainReductionDb());
            s += buf;
            s += ",\"dspState\":\"active\"";
        } else if (pluginActive_ && mapping_.state()) {
            std::snprintf(buf, sizeof(buf),
                          ",\"source\":\"EQ APO plugin\",\"dspActive\":true,\"sr\":%u,\"instances\":%u,\"gr\":%.2f",
                          mapping_.state()->sampleRate.load(), mapping_.state()->activeInstances.load(),
                          static_cast<double>(mapping_.state()->gainReductionDb.load()));
            s += buf;
            s += ",\"dspState\":\"active\"";
        } else {
            std::snprintf(buf, sizeof(buf), ",\"source\":\"WASAPI loopback\",\"dspActive\":false,\"sr\":%u",
                          loopback_.sampleRate());
            s += buf;
            const std::string dev = loopback_.deviceName();
            s += ",\"device\":\"" + jsonEscape(dev) + "\"";
            // A telepítő beillesztette a plugint, de az nem jelentkezik: a mostani eszközön nincs bekapcsolva az
            // Equalizer APO (pl. új USB hangkártya), vagy frissítés után a régi plugin fut még
            if (pluginIntegrated()) {
                // szünet (nem hiba), hiba, másik eszköz vagy nincs eszköz (dsp_state.hpp)
                DspStateInput in;
                in.pluginAlive = pluginAliveLocked();
                in.deviceOk = loopback_.active();
                in.device = dev;
                in.apoDevice = apoDevice_;
                in.playingMs = playback_.playingMs();
                in.apoOnDevice = apoOnDevice_;
                // Ha ezen az eszközön nincs Equalizer APO, a „hol működik” név egy olyan eszköz legyen, amelyen van
                // (a korábban mentett név lehet éppen ez az eszköz, ha a plugin közben egy másikon futott)
                if (apoOnDevice_ == ApoOnDevice::No && (in.apoDevice.empty() || in.apoDevice == dev)) in.apoDevice = apoDeviceHint_;
                s += ",\"dspState\":\"" + std::string(dspStateName(classifyDspState(in))) + "\"";
                s += ",\"pluginExpected\":true";
                if (!in.apoDevice.empty() && in.apoDevice != dev) s += ",\"apoDevice\":\"" + jsonEscape(in.apoDevice) + "\"";
                if (!win::eqApoConfiguratorPath().empty()) s += ",\"apoConfigurator\":true";
            }
        }
        return s;
    }

    /** A telepítő beillesztette-e a plugint az Equalizer APO-ba (HKLM\Software\Aqulify, EqApoIntegrated). */
    static bool pluginIntegrated() {
        DWORD v = 0, size = sizeof(v);
        return RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\Aqulify", L"EqApoIntegrated", RRF_RT_REG_DWORD, nullptr, &v,
                            &size) == ERROR_SUCCESS && v != 0;
    }

    /** A Magic Touch mérései (csak a pluginból: WASAPI loopbacknél nincs DSP). Üres, ha nincs adat. */
    std::string magicDiagJson() {
        std::lock_guard<std::mutex> lk(mutex_);
        if (playerActive_) return playerOut_.dopActive() ? std::string{} : player_.magicDiagJson();
        if (bridgeActive_) return player_.magicDiagJson();
        if (!pluginActive_ || !mapping_.state()) return {};
        magic::MagicDiag d;
        if (!mapping_.state()->magicDiag.read(d)) return {};
        return magic::diagToJson(d);
    }

private:
    /** A pluginnak szánt beállítás a közös memóriába: a híd alatt átengedés, élő korlátnál a léptetett, különben az élő lánc. */
    void writePluginLocked() {
        if (!mapping_.state()) return;
        ParamData p = pluginParamsFor(lastParams_, bridgeActive_);
        pluginCapRate_ = 0;
        if (liveCapOn_ && !bridgeActive_) {
            const uint32_t sr = mapping_.state()->sampleRate.load();
            if (sr != pluginFirRate_) {   // a kernel tervezése drága: rátánként egyszer
                pluginFir_ = liveq::firLatencyFor(sr <= audioopt::kMaxDspRate ? sr : 0);
                pluginFirRate_ = sr;
            }
            p = liveq::pluginLiveParams(p, sr, pluginFir_);
            pluginCapRate_ = sr;
        }
        mapping_.state()->params.write(p);
    }

    /** A mostani lejátszóeszközön van-e Equalizer APO (eszközváltáskor és 5 s-onként újraolvasva). */
    void refreshApoOnDeviceLocked() {
        const std::wstring id = loopback_.deviceId();
        const uint64_t now = GetTickCount64();
        if (id == apoCheckedId_ && now - apoCheckedAt_ < 5000) return;
        apoCheckedId_ = id;
        apoCheckedAt_ = now;
        const ApoOnDevice v = id.empty() ? ApoOnDevice::Unknown : win::apoOnRenderDevice(id);
        if (v != apoOnDevice_) {
            apoOnDevice_ = v;
            if (v == ApoOnDevice::No) {
                apoDeviceHint_ = win::firstActiveApoDeviceName();
                std::cout << "[APO] A(z) „" << loopback_.deviceName() << "” eszközön nincs bekapcsolva az Equalizer APO"
                          << (apoDeviceHint_.empty() ? std::string(".") : "; bekapcsolva itt: „" + apoDeviceHint_ + "”.")
                          << "\n";
            }
        }
    }

    bool pluginAliveLocked() const {
        const AetherSharedState* st = mapping_.state();
        if (!st) return false;
        // A plugin akkor "jelen van", ha van élő példánya. Szünetben (nincs lejátszás) az EQ APO
        // nem hívja a feldolgozást, ezért a friss írás hiánya önmagában nem jelenti a plugin eltűnését;
        // 10 perc teljes csend után (vagy összeomlott audiodg esetén) viszont visszaváltunk loopbackre.
        const uint64_t tick = st->ownerTickMs.load();
        const uint64_t now = GetTickCount64();
        return st->activeInstances.load() > 0 && tick != 0 && now >= tick && now - tick < 600000;
    }

    /** Az eszköz neve, amelyen a plugin legutóbb futott (HKCU\Software\Aqulify, ApoDevice; UTF-8). */
    static std::string loadApoDevice() {
        wchar_t buf[512] = {};
        DWORD size = sizeof(buf);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Aqulify", L"ApoDevice", RRF_RT_REG_SZ, nullptr, buf, &size) !=
            ERROR_SUCCESS)
            return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
        if (n <= 1) return {};
        std::string out(static_cast<size_t>(n - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, buf, -1, out.data(), n, nullptr, nullptr);
        return out;
    }
    static void saveApoDevice(const std::string& name) {
        const std::wstring w = win::utf8ToWide(name);
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Aqulify", L"ApoDevice", REG_SZ, w.c_str(),
                        static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
    }

    static std::string jsonEscape(const std::string& in) {
        std::string out;
        for (char c : in) {
            if (c == '"' || c == '\\') { out += '\\'; out += c; }
            else if (static_cast<unsigned char>(c) < 0x20) out += ' ';
            else out += c;
        }
        return out;
    }

    win::WasapiLoopback& loopback_;
    PlayerDsp& player_;
    player::WinPlayerOutput& playerOut_;
    win::SharedMapping mapping_;
    std::mutex mutex_;
    bool playerActive_ = false;
    uint64_t playerReadPos_ = 0;
    uint64_t lastPlayerData_ = 0;
    std::function<bool()> bridgeActiveFn_;
    bool bridgeActive_ = false;      // a rendszerhang-híd fut: a DSP a motorban (PlayerDsp), a plugin átenged
    ParamData lastParams_{};         // az élő lánc, a pushParams írja (a híd leállásakor ez megy vissza a pluginnak)
    bool liveCapOn_ = false;         // élő korlát (setLiveCap)
    uint32_t pluginCapRate_ = 0;     // a pluginnak küldött léptetett beállítás rátája (0: nem léptetett)
    uint32_t pluginFirRate_ = 0;
    liveq::FirLatency pluginFir_;
    const liveq::FirLatency fir48_ = liveq::firLatencyFor(48000);
    bool pluginActive_ = false;
    std::atomic<bool> pluginSeen_{false};   // pluginAliveLocked() a legutóbbi poll()-nál (zár nélkül olvasható)
    uint64_t pluginReadPos_ = 0;
    uint64_t loopbackReadPos_ = 0;
    uint64_t lastPluginData_ = 0;
    std::string apoDevice_;
    ApoOnDevice apoOnDevice_ = ApoOnDevice::Unknown;
    std::wstring apoCheckedId_;
    uint64_t apoCheckedAt_ = 0;
    std::string apoDeviceHint_;
    PlaybackDetector playback_;
    enum SourceLogKind { kSrcApo = 1, kSrcLoopbackNoApo = 2, kSrcLoopback = 3 };
    aq::log::StableStateLogger sourceLog_{ 2500 };
    std::mutex irMutex_;
    IrData ir_;
    // a pluginDelayMsOn() gyorsítótára
    std::wstring videoDevice_;
    ApoOnDevice videoApo_ = ApoOnDevice::Unknown;
    uint64_t videoCheckedAt_ = 0;
};

/** A parancssor UTF-8-ban. A main argv-je a rendszer kódlapján jön, ott az „ő” és az „ű” elveszhet. */
std::vector<std::string> utf8Args() {
    std::vector<std::string> out;
    int n = 0;
    if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 0; i < n; ++i) out.push_back(aq_i18n::narrow(w[i]));
        LocalFree(w);
    }
    return out;
}

/**
 * A --profile eredménye. A program ablakos alkalmazás, ezért parancsikonból indítva nincs konzolablak. Ha a kimenet át van
 * irányítva, oda megy (UTF-8); ha parancssorból vagy .bat fájlból indult, annak a konzoljára (a kódlapjától függetlenül, azt
 * nem állítjuk át). Ha egyik sincs (parancsikon, gyorsbillentyű), a siker csendes, a hibát üzenetablak mondja meg.
 */
void showCommandResult(const std::string& text, bool error) {
    const HANDLE redirected = GetStdHandle(STD_OUTPUT_HANDLE);
    if (redirected && redirected != INVALID_HANDLE_VALUE) {
        const DWORD kind = GetFileType(redirected);
        if (kind == FILE_TYPE_DISK || kind == FILE_TYPE_PIPE) {
            const std::string line = text + "\r\n";
            DWORD done = 0;
            WriteFile(redirected, line.data(), static_cast<DWORD>(line.size()), &done, nullptr);
            return;
        }
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        const HANDLE con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (con != INVALID_HANDLE_VALUE) {
            const std::wstring line = aq_i18n::widen(text) + L"\r\n";
            DWORD done = 0;
            WriteConsoleW(con, line.c_str(), static_cast<DWORD>(line.size()), &done, nullptr);
            CloseHandle(con);
        }
        FreeConsole();
        return;
    }
    if (error) MessageBoxW(nullptr, aq_i18n::widen(text).c_str(), L"Aqulify", MB_ICONWARNING | MB_OK | MB_SETFOREGROUND);
}

} // namespace

int main(int argc, char** argv) {
    // Profilváltás parancsból (profile_cli.hpp): a már futó motornak üzen, és kilép; motort és felületet nem indít
    if (const profilecli::Request req = profilecli::parseArgs(utf8Args()); req.asked) {
        std::vector<int> profilePorts(std::begin(kEnginePorts), std::end(kEnginePorts));
        for (int i = 1; i + 1 < argc; ++i)
            if (std::strcmp(argv[i], "--port") == 0) profilePorts = { std::atoi(argv[i + 1]) };
        aq_i18n::init();
        const profilecli::Result r = profilecli::run(profilePorts, req.name);
        showCommandResult(profilecli::message(r), r.code != profilecli::kOk);
        return r.code;
    }
    // Párosítás kijelző nélkül: a már futó motortól kér kódot, és kilép (pair_cli.hpp). A program ablakos
    // alkalmazás, ezért a kimenet a hívó parancssor konzoljára megy (ha nincs ilyen, saját konzol nyílik).
    if (hasArg(argc, argv, "--pair")) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
        SetConsoleOutputCP(CP_UTF8);
        std::FILE* out = std::freopen("CONOUT$", "w", stdout);
        std::vector<int> pairPorts(std::begin(kEnginePorts), std::end(kEnginePorts));
        for (int i = 1; i + 1 < argc; ++i)
            if (std::strcmp(argv[i], "--port") == 0) pairPorts = { std::atoi(argv[i + 1]) };
        const bool admin = hasArg(argc, argv, "--admin");
        aq_i18n::init();
        return paircli::run(pairPorts, aq_i18n::tr(aq_i18n::Msg::cli_pairStartWindows), out ? out : stdout, admin);
    }
    const bool console = hasArg(argc, argv, "--console");
    win::LogSink log(console);

    std::cout << "========================================================\n";
    std::cout << " Aqulify • Fázis & Akusztikai Vízesés – Windows motor\n";
    std::cout << "========================================================\n\n";

    if (hasArg(argc, argv, "--help") || hasArg(argc, argv, "-h")) {
        std::cout << "Használat: Aqulify.exe [--background] [--console] [--port N] [--pair] [--profile \"Név\"]\n"
                     "  --background  indításkor ne nyissa meg a felületet (automatikus indításhoz)\n"
                     "  --console     naplózás konzolablakba a napló fájl helyett\n"
                     "  --port N      csak ezt a WebSocket portot próbálja (alapból: 47810-47814, majd 8080)\n"
                     "  --pair        párosító kód a telefonhoz a már futó motortól (konzolba írva)\n"
                     "  --profile \"Név\"  profil betöltése a már futó motorban; kilépési kód: 0 kész, 1 nem fut, 2 nincs ilyen\n"
                     "                profil, 3 mérés fut, 4 hiányzik a szűrőfájlja, 5 régebbi motor, 6 nincs válasz, 7 több hasonló név\n";
        return 0;
    }
    std::vector<int> ports(std::begin(kEnginePorts), std::end(kEnginePorts));
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--port") == 0) ports = { std::atoi(argv[i + 1]) };
    }
    const bool background = hasArg(argc, argv, "--background") || hasArg(argc, argv, "--no-gui");

    // Egy példány felhasználónként: a második indítás csak a felületet nyitja meg
    HANDLE single = CreateMutexW(nullptr, TRUE, avdelay::kEngineMutex);
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        std::cout << "[Info] Már fut egy példány; csak a felület nyílik meg.\n";
        if (!background) openGui();
        CloseHandle(single);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // Nyelv (tálcamenü, üzenetek): a felületen választott, különben a Windows nyelve
    aq_i18n::init();
    // Túlterhelés-figyelő (1w): a szál-CPU-óra kalibrálása (kb. 60 ms alvás), MIELŐTT bármely mért szál (lejátszó,
    // híd, hangkimenet, FIR / konvolver) elindulna. Kalibráció nélkül a mérők semmit nem könyvelnek (nincs hamis adat).
    if (!load::calibrateThreadCpuClock()) std::cout << "[Terhelés] A szál-CPU-óra nem kalibrálható; a CPU-idő mérése ki.\n";

    // Indításkori visszaállítás (startup_restore.hpp): az utolsó működő lánc és az IR (a Windows-on több kimenet
    // és hangkimenet-beállítás nincs). Mód „ask”: a felület kérdez, addig az alapállapot marad.
    std::mutex paramMutex;
    std::mutex restoreMutex;
    startup_restore::Pref restorePref = startup_restore::parsePref(win::loadRestorePrefText());
    ParamData savedChain = transparentParams();
    const bool hasChain = win::loadRestoreParamFile(savedChain);
    const bool chainNow = hasChain && restorePref.mode == startup_restore::Mode::Always && restorePref.parts.chain;
    ParamData current = transparentParams();
    if (chainNow) current = savedChain;
    // A hangopciók (audio.json) a lánc nélkül is visszaállnak: a fokozat jelölése (a szűrő gazdája) velük jön, különben a
    // rendszerhang-híd a Legjobb fokozat hosszú szűrőjét kapná (liveq::liveUsesFastFilter). A láncot nem érinti.
    else if (hasChain) current.qualityTier = savedChain.qualityTier;
    bool dirty = false;
    auto lastChange = std::chrono::steady_clock::now();

    auto loopback = std::make_unique<win::WasapiLoopback>();
    loopback->start();

    // A beépített lejátszó kimenete és a kizárólagos módú saját lánca (a lánc a lejátszónál tovább él);
    // a visszaállított láncot azonnal megkapja, hogy az első GUI-módosítás előtt is egyezzen a pluginnal
    // A kupacon, mert a lánc a moduljaival együtt nő (most ~190 KB), a főszál verme pedig 1 MB; itt jön létre és itt szűnik meg, mint
    // egy helyi változó
    const auto playerDspOwned = std::make_unique<PlayerDsp>(current);
    PlayerDsp& playerDsp = *playerDspOwned;
    // A digitális hangerő (%APPDATA%\Aqulify\player-volume.json) a kimenet és a rendszerhang-híd első nyitása előtt áll vissza
    player::VolumeStore volumeStore([](const std::string& doc) {
        const bool ok = writeFileAtomic(userFilePath(L"player-volume.json", true), doc);
        if (!ok) std::cout << "[Beállítások] Figyelem: a player-volume.json nem írható.\n";
        return ok;
    });
    if (const auto v = volumeStore.load(readSmallFile(userFilePath(L"player-volume.json", false), 4096))) {
        playerDsp.setVolume(v->level, v->muted ? 1 : 0);
        std::cout << "[Beállítások] A digitális hangerő visszaállt: " << std::lround(v->level * 100.0) << " %" << (v->muted ? ", némítva" : "") << ".\n";
    }
    auto playerOutOwned = std::make_unique<player::WinPlayerOutput>();
    player::WinPlayerOutput& playerOut = *playerOutOwned;
    playerOut.setExclusiveDsp(&playerDsp);

    SourceManager sources(*loopback, playerDsp, playerOut);
    win::LiveSourceWatch liveSources;   // melyik program szól (élő korlát); a tálca előtt indul
    if (chainNow) {
        sources.loadStoredIr();
        // a plugin a params.bin-ből olvas: a visszaállított láncot oda is kiírjuk
        if (!win::saveParamFile(current)) std::cout << "[Beállítások] Figyelem: a params.bin nem írható.\n";
        std::cout << "[Beállítások] A mentett lánc visszaállítva.\n";
    }
    // A `current` mindig a felhasználó beállítása (ez mentődik); az élő láncot a kapu küldi ki, mérés alatt a mérésit (K1)
    aqulify::room::ParamGate paramGate(paramMutex, current, [&](const ParamData& live) { sources.pushParams(live); liveSources.recheck(); });
    sources.pushParams(current);
    sources.poll();
    // Mód „ask”, és van mentett lánc: a felület kérdez (a válaszig a lánc alapállapotban marad)
    std::atomic<bool> restorePending{ restorePref.mode == startup_restore::Mode::Ask && hasChain };
    if (restorePending) std::cout << "[Beállítások] Indításkor a felület megkérdezi, mit állítson vissza.\n";
    // A mentett lánc és IR élesítése (a felület kérésére)
    auto applyChain = [&] {
        if (!hasChain) return;
        sources.loadStoredIr();
        paramGate.update([&](ParamData& user) { user = savedChain; });
        if (!win::saveParamFile(savedChain)) std::cout << "[Beállítások] Figyelem: a params.bin nem írható.\n";
        std::cout << "[Beállítások] A mentett lánc visszaállítva.\n";
    };

    BridgeCallbacks cb;
    cb.pullAudio = [&](float* lr, size_t maxFrames) { return sources.pull(lr, maxFrames); };
    cb.sampleRate = [&]() { return sources.sampleRate(); };
    cb.changeSource = [&]() { return sources.changeSource(); };
    cb.bassHarmonics = [&]() { return sources.bassHarmonicsDb(); };
    cb.harmonicsInput = [&]() { return sources.harmonicsInput(); };
    cb.compressorLive = [&]() { return sources.compressorLive(); };
    cb.irDelayMs = [&](const ParamData& d) { return playerDsp.irDelayMs(d); };
    cb.monoRuntime = [&](int, const ParamData& w) { return sources.monoRuntime(w); };   // Windowson nincs több kimenet
    cb.getParams = [&]() { std::lock_guard<std::mutex> lk(paramMutex); return current; };
    cb.setParams = [&](const ParamData& p) {
        paramGate.update([&](ParamData& user) {
            user = p;
            dirty = true;
            lastChange = std::chrono::steady_clock::now();
        });
    };
    cb.setMeasureMode = [&](aqulify::room::MeasureBypass mode) { paramGate.setMode(mode); };
    cb.restoreStatus = [&]() {
        std::lock_guard<std::mutex> lk(restoreMutex);
        return startup_restore::statusMessage(restorePending.load(), restorePref, hasChain, false, false);
    };
    cb.restoreRequest = [&](const std::string& type, const json::Value& msg) {
        std::lock_guard<std::mutex> lk(restoreMutex);
        if (type == "restore_choice") {
            const bool restore = msg.get("choice") && msg.get("choice")->stringOr("") == "restore";
            const startup_restore::Parts want = restore
                ? startup_restore::partsFromJson(msg.get("parts"), startup_restore::Parts{})
                : startup_restore::Parts{ false, false, false };
            if (restorePending.exchange(false) && want.chain) applyChain();
            const json::Value* rem = msg.get("remember");
            if (rem && rem->type == json::Value::Type::Bool && rem->b) {
                restorePref.parts = want;
                restorePref.mode = startup_restore::anyPart(want) ? startup_restore::Mode::Always : startup_restore::Mode::Never;
                if (!win::saveRestorePrefText(startup_restore::serializePref(restorePref)))
                    std::cout << "[Beállítások] Figyelem: a restore.json nem írható.\n";
            }
        } else if (type == "restore_mode") {
            if (const json::Value* m = msg.get("mode"); m && m->type == json::Value::Type::String)
                restorePref.mode = startup_restore::modeFromName(m->str);
            restorePref.parts = startup_restore::partsFromJson(msg.get("parts"), restorePref.parts);
            if (!win::saveRestorePrefText(startup_restore::serializePref(restorePref)))
                std::cout << "[Beállítások] Figyelem: a restore.json nem írható.\n";
        }
    };
    // (a statusFields és a setVolume a lejátszó és a rendszerhang-híd után, lent)
    cb.setIr = [&](IrData&& ir) { sources.setIr(std::move(ir)); };
    cb.getIr = [&]() { return sources.irCopy(); };
    cb.loadLibraryIr = loadLibraryIr;
    cb.saveLibraryIr = saveLibraryIr;
    cb.removeLibraryIr = removeLibraryIr;
    std::mutex presetMutex;
    std::string presetDoc = loadPresetFile();
    cb.getPresets = [&]() { std::lock_guard<std::mutex> lk(presetMutex); return presetDoc; };
    cb.setPresets = [&](const std::string& doc) {
        std::lock_guard<std::mutex> lk(presetMutex);
        presetDoc = doc;
        if (!savePresetFile(doc)) std::cout << "[Profilok] Figyelem: a presets.json nem írható.\n";
    };
    cb.magicDiagJson = [&]() {
        {
            std::lock_guard<std::mutex> lk(paramMutex);
            if (!(current.has(kFlagMagic) && current.magicAmount > 0.0f)) return std::string();
        }
        return sources.magicDiagJson();
    };
    // A gépen szóló lejátszó (a Windows médiavezérlése): „most szól” és vezérlés a felületről és a távirányítóról
    media::SmtcSession mediaSession;
    mediaSession.start();
    // A beépített lejátszó (2.x): az alapértelmezett lejátszóeszközre játszik (WASAPI), így a hang az Equalizer APO-ban
    // futó Aqulify DSP-láncon át szól. Amíg van betöltött szám, a „most szól” és a vezérlés ezt mutatja; utána ismét
    // a gépen futó lejátszót (SMTC).
    // Kizárólagos módban (Hangkimenet, haladó) a lejátszó egyedül használja az eszközt: az APO kimarad, a lánc a motorban fut.
    player::preload::removeStale();   // egy korábbi, összeomlott futás ott maradt másolatai (élő motoréhoz nem nyúl)
    player::FilePlayer filePlayer(std::move(playerOutOwned));
    // A rendszer DSP-útján (Equalizer APO) szóló számokról a plugin nem tud: ott a Kompresszor magától áll át az új szintre
    filePlayer.setTrackStartSink([](void* ctx) noexcept { static_cast<player::ExclusiveDsp*>(ctx)->newTrack(); }, &playerDsp);
    filePlayer.setInputModifiedSink(
        [](void* ctx, bool m) noexcept { static_cast<player::ExclusiveDsp*>(ctx)->setInputModified(m); },
        &playerDsp);
    // A felületen választott kimeneti eszköz (Eszköz panel, %APPDATA%\Aqulify\output_device.txt): a beépített lejátszó
    // és a rendszerhang-híd közös kimenete. Üres: a rendszer alapértelmezettje. (A híd előtt: utána szűnik meg.)
    win::OutputSelection outputSel;
    {
        std::string id, name;
        win::parseOutputSelectionDoc(readSmallFile(userFilePath(L"output_device.txt", false), 4096), id, name);
        outputSel.set(id, name);
        if (!id.empty()) {
            std::cout << "[Kimenet] Mentett kimeneti eszköz: " << (name.empty() ? id : name) << ".\n";
            outputSel.resolve(win::WasapiLoopback::listRenderEndpoints());   // ha nincs csatlakoztatva, ezt naplózza
        }
    }
    // Windows rendszerhang-felmintavételező híd (virtuális kábel -> saját motor -> WASAPI Exclusive / ASIO). A kupacon,
    // mert ~530 KB (a lehallgatás gyűrűje), a főszál verme pedig 1 MB; itt jön létre és itt szűnik meg, mint egy helyi változó
    const auto winLiveBridgeOwned = std::make_unique<win::WinLiveBridge>();
    win::WinLiveBridge& winLiveBridge = *winLiveBridgeOwned;
    uint64_t liveBridgeReadPos = 0;
    // A híd viszi-e most a hangot a DAC-ra: a szüneteltetett / véget ért helyi szám nem számít (a híd ilyenkor
    // visszaveszi a DAC-ot), csak a ténylegesen szóló
    auto bridgeOwnsDac = [&]() { return !filePlayer.isPlaying() && winLiveBridge.isActive(); };
    {
        auto basePull = cb.pullAudio;
        auto baseRate = cb.sampleRate;
        cb.pullAudio = [&, basePull](float* lr, size_t maxFrames) -> size_t {
            if (bridgeOwnsDac()) {
                return readTapRing(playerDsp.tap(), liveBridgeReadPos, lr, maxFrames);
            }
            return basePull(lr, maxFrames);
        };
        cb.sampleRate = [&, baseRate]() -> double {
            if (bridgeOwnsDac()) {
                const uint32_t r = winLiveBridge.actualRate();
                if (r > 0) return static_cast<double>(r);
            }
            return baseRate();
        };
    }
    // A forrásválasztó tudja, mikor fut a híd: a DSP ilyenkor a motorban, a kábelen a plugin átenged (nincs kétszeres lánc)
    sources.setBridgeActiveFn([&]() { return !filePlayer.isPlaying() && winLiveBridge.dspInEngine(); });
    // A valódi végpont, amelyen most a hang szól: a híd DAC-ja, a lejátszó céleszköze (amíg a Windows kimenete a
    // kábelen áll, a lejátszó is a valódi DAC-ra szól), vagy üres = a rendszer alapértelmezettje
    auto activeOutputId = [&]() -> std::wstring {
        std::wstring id = winLiveBridge.currentOutputId();
        if (id.empty() && filePlayer.hasTrack()) id = playerOut.wasapi().targetDeviceId();
        return id;
    };
    // A híd kizárólagos kimeneténél a Windows alapértelmezettje a virtuális kábel: a hangerő a valódi céleszközre menjen.
    // A PlayerDsp::prepare() a nyitás közben kérdezi (a lejátszó ekkor még nem „szól”): a híd, különben a lejátszó célja.
    playerDsp.setActiveDeviceFn([&]() {
        std::wstring id = winLiveBridge.currentOutputId();
        return id.empty() ? playerOut.wasapi().targetDeviceId() : id;
    });
    playerOut.wasapi().setSharedFallbackCheck([&](const std::wstring& id) {
        return player::sharedFallbackSafe(playerDsp.volumeUnity(), playerDsp.chainTransparent(), sources.pluginServes(id));
    });
    playerOut.setDopCheck([&] { return playerDsp.nativeDsdAllowed(playerOut.wasapi().targetDeviceId()); });
    // A beépített lejátszó céleszköze: a választott (ha csatlakoztatva van), különben amíg a Windows kimenete a kábelen
    // áll, a híd megjegyzett valódi DAC-ja (különben a kábelbe, némán szólna), vagy üres = a rendszer alapértelmezettje
    auto playerTargetId = [&]() -> std::wstring {
        return win::effectiveOutputId(outputSel.resolve(win::WasapiLoopback::listRenderEndpoints()),
                                      winLiveBridge.playerDeviceId());
    };
    // A felület kimenetválasztója (outputSinks + currentSink, mint Linuxon és macOS-en): legfeljebb 2 s-onként listázzuk
    std::mutex sinkMutex;
    std::string sinksJson = "[]", currentSink = win::kDefaultOutputSink;
    bool currentSinkIsBt = false;   // az aktív kimenet Bluetooth-végpont-e (bitpontosság-jelzőhöz)
    autoprofile::OutputDevice currentOutputDev;   // a ténylegesen szóló eszköz (automatikus profilváltás)
    std::chrono::steady_clock::time_point lastSinkQuery{};
    auto refreshOutputSinks = [&]() {
        const auto devices = win::WasapiLoopback::listRenderEndpoints();
        outputSel.resolve(devices);   // naplózza, ha a választott eszközt kihúzták / visszadugták
        std::string cur;
        const std::string j = win::outputSinksJson(devices, outputSel.id(), winLiveBridge.playerDeviceId(), cur);
        const autoprofile::OutputDevice effDev =
            win::effectiveOutputDevice(devices, outputSel.id(), winLiveBridge.playerDeviceId());
        // Az aktív végpont BT-besorolása: "default" esetén az isDefault eszközt nézzük
        bool isBt = false;
        const bool useDefault = (cur == win::kDefaultOutputSink);
        for (const auto& d : devices) {
            if (useDefault ? d.isDefault : d.idUtf8 == cur) { isBt = d.isBluetooth; break; }
        }
        std::lock_guard<std::mutex> lk(sinkMutex);
        sinksJson = j;
        currentSink = cur;
        currentSinkIsBt = isBt;
        currentOutputDev = effDev;
        lastSinkQuery = std::chrono::steady_clock::now();
    };
    auto outputSinkFields = [&]() -> std::string {
        bool stale = false;
        {
            std::lock_guard<std::mutex> lk(sinkMutex);
            stale = std::chrono::steady_clock::now() - lastSinkQuery > std::chrono::seconds(2);
        }
        if (stale) refreshOutputSinks();
        std::lock_guard<std::mutex> lk(sinkMutex);
        return ",\"currentSink\":\"" + audioopt::jsonStringBody(currentSink) + "\",\"outputSinks\":" + sinksJson;
    };
    auto isCurrentOutputBt = [&]() -> bool {
        std::lock_guard<std::mutex> lk(sinkMutex);
        return currentSinkIsBt;
    };
    // Automatikus profilváltás: a beállítás fájlja és a ténylegesen szóló eszköz (a Windows alapértelmezettjének
    // váltása, az eszköz kihúzása / visszadugása is). A híd szála hívja; legfeljebb 1 s-os gyorsítótár.
    cb.loadAutoProfile = [] { return readSmallFile(userFilePath(L"auto-profile.json", false), 256 * 1024); };
    cb.saveAutoProfile = [](const std::string& doc) { return writeFileAtomic(userFilePath(L"auto-profile.json", true), doc); };
    cb.currentOutputDevice = [&]() {
        bool stale = false;
        {
            std::lock_guard<std::mutex> lk(sinkMutex);
            stale = std::chrono::steady_clock::now() - lastSinkQuery > std::chrono::seconds(1);
        }
        if (stale) refreshOutputSinks();
        std::lock_guard<std::mutex> lk(sinkMutex);
        return currentOutputDev;
    };
    cb.setOutputSink = [&](const std::string& target) {
        const std::string id = target == win::kDefaultOutputSink ? std::string() : target;
        const auto devices = win::WasapiLoopback::listRenderEndpoints();
        const win::OutputChoice c = win::resolveOutputChoice(devices, id);
        // Csak a listában szereplő valódi eszköz választható (a virtuális kábel a híd bemenete)
        if (!id.empty() && c.id.empty()) {
            std::cout << "[Kimenet] Ismeretlen vagy virtuális kimeneti eszköz, a választás kihagyva.\n";
            return;
        }
        if (id == outputSel.id()) return;
        outputSel.set(id, c.name);
        outputSel.resolve(devices);
        if (!writeFileAtomic(userFilePath(L"output_device.txt", true), win::serializeOutputSelection(id, c.name)))
            std::cout << "[Kimenet] Figyelem: az output_device.txt nem írható.\n";
        std::cout << "[Kimenet] Kimeneti eszköz: " << (id.empty() ? std::string("Rendszer alapértelmezett") : c.name)
                  << " (beépített lejátszó és „Minden hang” híd)"
                  << (playerOut.wantAsio() ? "; ASIO-kimenetnél a lejátszó és a híd az ASIO-meghajtón szól" : "") << ".\n";
        winLiveBridge.outputSelectionChanged();
        // A szóló (nem elengedett) szám azonnal átvált: a helyéről újranyílik az új eszközön (ASIO-nál nincs teendő)
        playerOut.wasapi().setTargetDeviceId(win::effectiveOutputId(c, winLiveBridge.playerDeviceId()));
        if (filePlayer.hasTrack() && !filePlayer.outputReleased() && !playerOut.wantAsio()) filePlayer.reopenOutput();
        refreshOutputSinks();
    };
    cb.setVolume = [&](double level, int mute) {
        const bool bridgeExcl = !filePlayer.isPlaying() && winLiveBridge.dspInEngine();
        // Kiesett kimenetnél (outputHeld) a csúszka a digitális hangerőé marad: az újranyíláskor az lesz érvényes
        const bool excl = playerOut.exclusiveActive() || bridgeExcl || filePlayer.outputHeld();
        if (excl && !playerDsp.hardwareVolume()) {
            playerDsp.setVolume(level, mute);
            volumeStore.changed(playerDsp.volumeLevel(), playerDsp.volumeMuted());
        } else setEndpointVolume(level, mute, activeOutputId());
    };
    // Zene közben a zenetár magától induló bejárása és a frissítéskeresés vár (mindig); a memória védelme az „Audiofil úri huncutság”
    // kapcsolóé. A két háttérmunka előtt jön létre, így utánuk szűnik meg: a szálaik innen kérdezik, mennyit várjanak.
    player::QuietMode quiet(filePlayer);
    // Zenetár (2.x): a mentett zenei mappák (%APPDATA%\Aqulify\library.json), különben a Zene mappa
    library::MusicLibrary musicLibrary;
    musicLibrary.setHoldCheck([&quiet] { return quiet.backgroundWait(); });
    vercheck::Checker versionChecker;   // a híd előtt jön létre, így utána szűnik meg; lent indul
    versionChecker.setHoldCheck([&quiet] { return quiet.backgroundWait(); });
    std::atomic<bool> measuring{ false };   // szól-e épp mérőjel (a lánc mérési módban)
    {
        const auto base = cb.setMeasureMode;
        cb.setMeasureMode = [&, base](aqulify::room::MeasureBypass mode) {
            measuring = mode != aqulify::room::MeasureBypass::Off;
            quiet.setMeasuring(measuring);
            if (base) base(mode);
        };
    }
    // A lejátszási napló (3c2, %APPDATA%\Aqulify\stats.json): a sor előtt, mert a sor mérőszála a megszűnéséig hívhatja
    player::PlayStats playStats([](const std::string& doc) {
        if (!writeFileAtomic(userFilePath(L"stats.json", true), doc)) std::cout << "[Lejátszó] Figyelem: a stats.json nem írható.\n";
    });
    playStats.load(readSmallFile(userFilePath(L"stats.json", false), 64u << 20));
    // Telefonos zeneátvitel gyorsítótára (4b)
    player::PhoneCache phoneCache(player::toUtf8Path(std::filesystem::path(userFilePath(L"phone-cache", true))));
    // Videó a sorban (video_controller.hpp): a képet az ablak játssza, a hangja megosztott módban a Windows kimenetére megy.
    // A sor előtt jön létre, mert a sor a megszűnéséig hívja; a sort és a rádiót a visszahívások csak futás közben érik el.
    player::VideoStore videoStore([](const std::string& doc) {
        if (!writeFileAtomic(userFilePath(L"videos.json", true), doc)) std::cout << "[Videó] Figyelem: a videos.json nem írható.\n";
    });
    videoStore.load(readSmallFile(userFilePath(L"videos.json", false), 16u << 20));
    std::function<void()> beforeVideo;
    player::PlayQueue* queueForVideo = nullptr;
    // Ahová a film szól: a felületen választott kimenet. Amíg a Windows kimenete a kábelen áll („Minden hang”), az
    // alapértelmezett eszköz (üres), mert a hang onnan jut a hídba.
    auto videoDeviceId = [&]() -> std::wstring {
        if (!winLiveBridge.playerDeviceId().empty()) return {};
        return outputSel.resolve(win::WasapiLoopback::listRenderEndpoints()).id;
    };
    player::VideoController::Config videoCfg;
    videoCfg.send = [relay = cb.relay](uint64_t client, const std::string& text) { relay->sendTo(client, text); };
    videoCfg.refuse = [&] { return std::string(measuring ? "measuring" : ""); };   // a mérőjelre és a felvételbe film ne szóljon
    videoCfg.beforePlay = [&] { if (beforeVideo) beforeVideo(); };
    // A hídnál a láncban maradt hang ürül; az Equalizer APO alatti lánc nem üríthető, a maradéka a folytatáskor szól ki
    videoCfg.silenced = [&] { if (!filePlayer.isPlaying() && winLiveBridge.dspInEngine()) playerDsp.flush(); };
    videoCfg.ended = [&](uint64_t token) { if (queueForVideo) queueForVideo->videoEnded(token); };
    videoCfg.failed = [&](uint64_t token, bool fatal) { if (queueForVideo) queueForVideo->videoFailed(token, fatal); };
    videoCfg.deviceNow = [&] { return aq_i18n::narrow(videoDeviceId()); };
    videoCfg.night = [&](bool on) { paramGate.setNight(on); };   // a hídnál a motor láncára, különben a pluginéra
    videoCfg.nightLimiter = [&] { return paramGate.nightLimiter(); };
    // NINCS MEGVALÓSÍTVA Windowson: inputPeak (a túlvezérelt filmhang jelzése), mert a plugin a bemenetét nem méri
    player::VideoController videoCtl(videoStore, videoCfg);
    // Lejátszási sor (3b): a zenetár azonosítóival; a queue.json-ból visszaáll, de magától nem indul el
    player::PlayQueue playQueue(
        filePlayer, [&](const std::string& id, std::string& path) -> bool {
            if (player::VideoStore::isVideoId(id)) return videoStore.resolve(id, path);   // a hidat a film nem függeszti fel
            // A beépített lejátszó sorból nyíló száma elsőbbséget élvez a rendszerhang-híddal szemben (streamer-célnál
            // a szám a streameren szól: a gép DAC-ja a hídé marad)
            const bool local = !playQueue.redirected();
            if (local) winLiveBridge.suspendForPlayer();
            bool ok = false;
            if (id.rfind("p_", 0) == 0) {
                if (phoneCache.resolve(id, path)) ok = true;
                else {
                    cb.send("{\"type\":\"phone_track_demand\",\"id\":\"" + media::jsonEscape(id) + "\"}");
                    ok = phoneCache.waitForTrack(id, std::chrono::milliseconds(2500), path);
                }
            } else {
                ok = musicLibrary.trackPath(id, path);
            }
            if (local && !ok && !filePlayer.isPlaying()) winLiveBridge.resumeAfterPlayer();
            return ok;
        },
        [](const std::string& doc) {
            if (!writeFileAtomic(userFilePath(L"queue.json", true), doc)) std::cout << "[Lejátszó] Figyelem: a queue.json nem írható.\n";
        });
    queueForVideo = &playQueue;
    playQueue.setVideoOutput(&videoCtl);
    playQueue.restore(readSmallFile(userFilePath(L"queue.json", false), 16u << 20));
    cb.videoHost = [&](uint64_t client, const std::string& type, const json::Value& msg) { videoCtl.hostMessage(client, type, msg); };
    cb.videoHostGone = [&](uint64_t client) { videoCtl.hostGone(client); };
    cb.videoSet = [&](const json::Value& msg, bool remote) { videoCtl.set(msg, remote); };
    cb.videoList = [&](uint64_t client) { videoCtl.sendList(client); };
    cb.videoStateJson = [&](bool remote, bool guest) { return videoCtl.stateJson(remote, guest); };
    cb.videoVersion = [&] { return videoCtl.version(); };
    cb.compressorTouched = [&] { videoCtl.compressorTouched(); };
    // Lejátszási listák (3c): a motor tárolja (%APPDATA%\Aqulify\playlists.json)
    player::PlaylistStore playlists([](const std::string& doc) {
        if (!writeFileAtomic(userFilePath(L"playlists.json", true), doc)) std::cout << "[Lejátszó] Figyelem: a playlists.json nem írható.\n";
    });
    playlists.load(readSmallFile(userFilePath(L"playlists.json", false), 64u << 20));
    // Okos listák (3c2): az alaplisták az első induláskor, a felület nyelvén; a napló a sor mérőjéből
    playQueue.setPlayedCallback([&](const std::string& id) { playStats.record(id); });
    playlists.seedOnce(library::defaultSmartLists(aq_i18n::code()));
    library::relocalizeDefaultSmartLists(playlists, aq_i18n::code());   // korábban más nyelven magolt nevek
    // Dalszöveg a szóló fájl mellől vagy a címkéjéből (saját szálon olvas, a lejátszás nem vár rá)
    lyrics::LyricsService lyricsService;
    // „Most szól”: a szüneteltetett / véget ért helyi szám nem takarja el a közben szóló másik lejátszót (pl. TIDAL)
    media::SourcePicker mediaPick;
    auto mediaUsePlayer = [&](const media::Info& ext) {
        const media::Info v = videoCtl.info();
        quiet.setOtherPlaying(ext.playing || v.playing);
        return mediaPick.usePlayer(v.available || filePlayer.hasTrack(), v.playing || filePlayer.isPlaying(), ext.available, ext.playing);
    };
    cb.mediaJson = [&]() {
        const media::Info ext = mediaSession.snapshot();
        if (!mediaUsePlayer(ext)) return media::toJson(ext);
        media::Info m = playQueue.mediaInfo();
        lyricsService.annotate(m);
        return media::toJson(m);
    };
    cb.mediaCommand = [&](const std::string& action, double value) {
        const media::Info ext = mediaSession.snapshot();
        // (bezárt ablak után a sor videója várhat: más lejátszó híján a „lejátszás” azt folytatja)
        if (mediaUsePlayer(ext) || (!ext.available && playQueue.videoWaiting())) {
            playQueue.command(action, value);
            // Szünet / leállás: a híd (kPlayerGrace múlva) visszaveheti a DAC-ot
            if (action == "stop" || !filePlayer.isPlaying()) winLiveBridge.resumeAfterPlayer();
        } else {
            mediaSession.command(action == "stop" ? "pause" : action, value);   // más lejátszót csak szüneteltetünk
        }
    };
    cb.mediaArt = [&](const std::string& id, std::string& mime, std::string& bytes, std::string& url) {
        if (filePlayer.art(id, mime, bytes)) return true;
        return mediaSession.art(id, mime, bytes, url);
    };
    cb.mediaLyrics = [&](const std::string& id) { return lyricsService.reply(id); };
    auto openFile = [&](const std::string& path, std::string& error) {
        winLiveBridge.suspendForPlayer();
        if (!filePlayer.open(path, &error)) {
            winLiveBridge.resumeAfterPlayer();
            std::cout << "[Lejátszó] " << path << ": " << error << "\n";
            return false;
        }
        if (filePlayer.outputHeld()) {
            winLiveBridge.resumeAfterPlayer();
            std::cout << "[Lejátszó] Betöltve, szünetel (a kért kimenet nem nyílt meg): " << path << "\n";
            return true;
        }
        std::cout << "[Lejátszó] Szól: " << path << "\n";
        return true;
    };
    cb.playerOpen = [&, openFile](const std::string& path, std::string& error) {
        // Videó közben előbb az áll le; a híd szála nem várhat rá, ezért a fájlt a sor szála nyitja meg
        if (playQueue.runAfterVideo([openFile, path] { std::string e; openFile(path, e); })) return true;
        return openFile(path, error);
    };
    cb.playerOpenBypass = [&](const std::string& path, std::string& error) {
        winLiveBridge.suspendForPlayer();
        if (!filePlayer.open(path, &error, 0, /*bypassUpsample=*/true)) {
            winLiveBridge.resumeAfterPlayer();
            std::cout << "[Lejátszó/Mérés] " << path << ": " << error << "\n";
            return false;
        }
        if (filePlayer.outputHeld()) {   // a kért kimenet nem nyílt meg: a mérőjel nem szól, a mérés ne várjon rá
            filePlayer.stop();
            winLiveBridge.resumeAfterPlayer();
            error = "output";
            std::cout << "[Lejátszó/Mérés] A kért kimenet nem nyílt meg, a mérőjel nem indult.\n";
            return false;
        }
        return true;
    };
    cb.playerStop = [&] {
        filePlayer.stop();
        winLiveBridge.resumeAfterPlayer();
    };
    // Szobamérés: mikrofonfelvétel WASAPI-val (room/mic_capture_wasapi.hpp)
    cb.makeMicCapture = [] { return aqulify::room::createMicCapture(); };
    // K2: kalibrációtár (%APPDATA%\Aqulify\mic-cal)
    cb.micCalDir = [] { return player::toUtf8Path(std::filesystem::path(userFilePath(L"mic-cal", true))); };
    // N8: a szobamérések megőrzése (%APPDATA%\Aqulify\measurements)
    cb.measurementsDir = [] { return player::toUtf8Path(std::filesystem::path(userFilePath(L"measurements", true))); };
    // Egykattintásos frissítés (a felület „Új verzió érhető el” ablakából): letöltés, ellenőrzés, a telepítő indítása
    win::Updater updater;
    cb.updateInstall = [&](const std::string& version, std::string& error) { return updater.start(version, error); };
    // Média-hivatkozás (URL) megnyitása a felhasználó alapértelmezett böngészőjében. Külön, rövid életű szálon: a
    // böngésző indítása eltarthat egy ideig, és ne állítsa meg a WebSocket-hidat; a ShellExecute előtt a COM-ot
    // inicializálni kell (Microsoft-leírás). A cím már ellenőrzött (isAllowedMediaUrl).
    cb.openUrl = [](const std::string& u) -> bool {
        const int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, nullptr, 0);
        if (n <= 1) return false;
        std::wstring wurl(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, wurl.data(), n);
        wurl.resize(static_cast<size_t>(n - 1));   // a záró nulla nélkül
        try {
            std::thread([wurl] {
                const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
                if (r <= 32) std::cerr << "[Hivatkozás] A megnyitás nem sikerült (" << r << ").\n";
                if (SUCCEEDED(hr)) CoUninitialize();
            }).detach();
        } catch (...) {
            return false;   // a szál nem indult el
        }
        return true;
    };
    // Van-e alkalmazás a protokollhoz (pl. "tidal"): a Windows társítása szerint. A hagyományos alkalmazásnak
    // indítóparancsa van (EXECUTABLE / COMMAND), az áruházas (Microsoft Store) alkalmazásnak nincs, de alkalmazás-
    // azonosítója van (ASSOCSTR_APPID = 21; az llvm-mingw fejlécéből hiányzik). Élő próbán a Store-os TIDAL csak
    // az APPID-re válaszolt; nem regisztrált protokollnál mindhárom hibát ad (akkor a webes lejátszó nyílik meg).
    cb.hasUrlHandler = [](const std::string& scheme) -> bool {
        const std::wstring ws(scheme.begin(), scheme.end());   // csak ASCII protokollnév jön (pl. "tidal")
        for (ASSOCSTR what : { ASSOCSTR_EXECUTABLE, ASSOCSTR_COMMAND, static_cast<ASSOCSTR>(21) }) {
            wchar_t buf[MAX_PATH * 2];
            DWORD n = static_cast<DWORD>(std::size(buf));
            if (AssocQueryStringW(ASSOCF_IS_PROTOCOL, what, ws.c_str(), nullptr, buf, &n) == S_OK && buf[0] != L'\0')
                return true;
        }
        return false;
    };
    cb.statusFields = [&]() {
        std::string s = sources.statusFields() + updater.statusJson() + outputSinkFields();
        s += ",\"preload\":" + filePlayer.preloadJson() + ",\"quiet\":" + quiet.json();   // a szám betöltése a memóriába: állapot, a kimaradás oka
        const bool bridgeExcl = !filePlayer.isPlaying() && winLiveBridge.dspInEngine();
        const bool excl = playerOut.exclusiveActive();
        const bool dop = playerOut.dopActive() || filePlayer.isDopActive();
        const bool held = filePlayer.outputHeld();   // a kért kimenet kiesett, a szám a helyén szünetel
        const bool digitalVolume = (excl || bridgeExcl || held) && !dop && !playerDsp.hardwareVolume();
        s += digitalVolume ? playerDsp.volumeJson() : endpointVolumeJson(activeOutputId());
        {
            const bool uActive = filePlayer.isUpsampleActive();
            const uint32_t uSrc = filePlayer.upsampleSrcRate();
            const uint32_t uTgt = filePlayer.upsampleTargetRate();
            const uint32_t uActual = excl ? playerOut.actualRate() : 0;
            const bool uResampleWarn = uActive && (!excl || (uActual > 0 && uTgt > 0 && uActual != uTgt));
            const std::string uReason = filePlayer.upsampleReason();
            char ubuf[384];
            std::snprintf(ubuf, sizeof(ubuf),
                          ",\"upsample\":{\"active\":%s,\"srcRate\":%u,\"targetRate\":%u,\"actualDacRate\":%u,"
                          "\"resampleWarning\":%s,\"reason\":\"%s\",\"clippedSamples\":%llu,"
                          "\"processedFrames\":%llu,\"delayMs\":%.2f}",
                          uActive ? "true" : "false", uSrc, uTgt, uActual,
                          uResampleWarn ? "true" : "false", uReason.c_str(),
                          static_cast<unsigned long long>(filePlayer.upsampleClippedSamples()),
                          static_cast<unsigned long long>(filePlayer.upsampleProcessedFrames()),
                          filePlayer.upsampleDelayMs());
            s += ubuf;
            s += winLiveBridge.statusJson();
        }
        // Elengedett kimenetű (szünetelő, a DAC-ot a hídnak átadott) számnál a jelút a hídé
        // (kiesett kimenetnél nem: az asio.error / exclusive.fallback az ok a felületnek)
        if (!filePlayer.hasTrack() || (filePlayer.outputReleased() && !held)) return s;
        // A jelút (Hangkimenet, haladó): megosztott módban a Windows hangmotorja keveri a jelet (nem bitpontos);
        // kizárólagos módban bitpontos, ha sem a lánc, sem a dekóder, a ReplayGain, a hangerő vagy a formátum (samplesIntact)
        // nem változtat rajta
        const uint32_t rate = filePlayer.streamRate();
        const float rg = filePlayer.currentGainDb();
        const double dspMs = excl && !dop && rate ? 1000.0 * static_cast<double>(playerDsp.latencySamples()) / rate : 0.0;
        // Bluetooth-végponton nincs bitpontos átvitel (tömörített codec): ha az aktív kimenet BT, transparent = false
        player::FilePlayer::DirectOutput direct = playerOut.directOutput();
        direct.volumeTouches = playerDsp.volumeTouches();
        const bool transparent = !isCurrentOutputBt() && (dop || (excl && playerDsp.transparent() && filePlayer.samplesIntact(&direct)));
        std::string out = playerOut.statusJson(dspMs);
        const std::string dopFb = filePlayer.dopFallbackReason();
        char pb[384];
        std::snprintf(pb, sizeof(pb),
                      ",\"dop\":{\"want\":%s,\"active\":%s,\"dsdRate\":%u,\"fallback\":\"%s\"},"
                      "\"dspMs\":%.2f,\"transparent\":%s,\"mixer\":%s,\"keepAwake\":false,\"playerRate\":%u,"
                      "\"playerGain\":%.2f,\"digitalVolume\":%s,\"dspTransparent\":%s,\"volTouch\":%s",
                      filePlayer.dsdDop() ? "true" : "false", dop ? "true" : "false",
                      filePlayer.dopDsdRate(), dopFb.c_str(),
                      dspMs, transparent ? "true" : "false", excl ? "false" : "true", rate, rg,
                      digitalVolume ? "true" : "false", (dop || playerDsp.transparent()) ? "true" : "false",
                      digitalVolume && playerDsp.volumeTouches() ? "true" : "false");
        out += pb;
        return s + ",\"path\":{" + out + "}";
    };
    {
        musicLibrary.setCacheStorage([] { return readSmallFile(userFilePath(L"library-cache.json", false), 64 * 1024 * 1024); },
                                     [](const std::string& doc) {
                                         if (!writeFileAtomic(userFilePath(L"library-cache.json", true), doc))
                                             std::cout << "[Zenetár] Figyelem: a library-cache.json nem írható.\n";
                                     });
        musicLibrary.setRoots(library::startupRoots(readSmallFile(userFilePath(L"library.json", false), 256 * 1024),
                                                    library::MusicLibrary::defaultMusicDir()));
    }
    library::attachLibrary(cb, musicLibrary, playQueue, playlists, playStats, [](const std::string& doc) {
        if (!writeFileAtomic(userFilePath(L"library.json", true), doc)) std::cout << "[Zenetár] Figyelem: a library.json nem írható.\n";
    }, &phoneCache, &videoStore);
    player::MarkStore marks([](const std::string& doc) {
        if (!writeFileAtomic(userFilePath(L"marks.json", true), doc)) std::cout << "[Lejátszó] Figyelem: a marks.json nem írható.\n";
    });
    marks.load(readSmallFile(userFilePath(L"marks.json", false), 16u << 20));
    library::attachPlayback(cb, musicLibrary, playQueue, marks, &videoStore);
    // Internetrádió: a felhasználó állomáslistája (%APPDATA%\Aqulify\radio.json); a lejátszás a beépített lejátszón
    radio::StationStore radioStations([](const std::string& doc) {
        if (!writeFileAtomic(userFilePath(L"radio.json", true), doc)) std::cout << "[Rádió] Figyelem: a radio.json nem írható.\n";
    });
    radioStations.load(readSmallFile(userFilePath(L"radio.json", false), 1u << 20));
    radio::RadioController radioCtl(filePlayer, radioStations);
    radio::attachRadio(cb, radioCtl, radioStations);
    // Helyi zene / rádió / UPnP indítása előtt minden éppen szóló külső lejátszót (SMTC) szüneteltetünk,
    // és megszakítjuk az esetlegesen még csatlakozó internetrádiót, így nem szólhat két zene egymásra.
    filePlayer.setBeforePlayCallback([&]() {
        radioCtl.cancelPendingIfExternal();
        mediaSession.pauseAllPlaying();
        videoCtl.stopForOther();   // rádió, UPnP, mérőjel: a videó előbb leáll
        // A rendszerhang-híd a lejátszó nyitása (vagy szünetből folytatása) előtt engedi el a DAC-ot: az eszköz nem
        // nyílik meg kétszer, és a külső lejátszó már áll, így a híd csendben zár (nincs kattanás). A lejátszó a választott
        // kimenetre szól; választás nélkül, amíg a Windows kimenete a kábelen áll, a híd valódi DAC-jára.
        winLiveBridge.suspendForPlayer();
        sources.playerTakesChain();
        playerOut.wasapi().setTargetDeviceId(playerTargetId());
    });
    // Ha a film ennyi idő alatt sem állt le, a zene, a rádió, az UPnP és a mérőjel nem indul rá
    filePlayer.setPlayGate([&] { return std::string(videoCtl.running() ? "stop_timeout" : ""); });
    beforeVideo = [&] {
        radioCtl.stop();
        mediaSession.pauseAllPlaying();
        filePlayer.releaseOutput();   // kizárólagos módban a szünetelő zene is fogná az eszközt
        winLiveBridge.handOverToSystem();
    };
    // UPnP / DLNA lejátszó (upnp_bridge.hpp): a telefonos vezérlők (BubbleUPnP, mconnect, foobar2000, …) a beépített
    // lejátszón át, a teljes láncon (kizárólagos WASAPI / ASIO, DoP / natív DSD). Alapból ki (audio.json).
    upnp::UpnpService upnpService(filePlayer, playQueue, cb.setVolume, cb.getVolume);
    cb.selfUpnpUdn = [] { return upnp::UpnpService::udn(); };
    // Streamer-cél (streamer_bridge.hpp): a sor, a "media" parancsok és a hangerő-csúszka a kiválasztott streamerre
    // mennek. A UPnP-lejátszó (fent) a helyi hangerőt kapta: a telefonos vezérlő továbbra is a gépet szabályozza.
    upnp::target::StreamerService::Config streamerCfg;
    streamerCfg.selfUdn = [] { return upnp::UpnpService::udn(); };
    upnp::target::StreamerService streamerTarget(playQueue, filePlayer, streamerCfg);
    cb.streamerSelect = [&](const std::string& id, const std::string& mode, bool remote) { return streamerTarget.select(id, mode, remote); };
    cb.streamerTargetJson = [&] { return streamerTarget.targetJson(); };
    cb.streamerVersion = [&] { return streamerTarget.version(); };
    cb.streamersFound = [&](const std::vector<streamer::Device>& d) { streamerTarget.devicesFound(d); };
    cb.streamerSinkJson = [&](const std::string& id) { return streamerTarget.sinkJson(id); };
    {
        auto localSet = cb.setVolume;
        cb.setVolume = [&, localSet](double level, int mute) {
            if (!streamerTarget.setVolume(level, mute)) localSet(level, mute);
        };
        auto localMedia = cb.mediaCommand;
        cb.mediaCommand = [&, localMedia](const std::string& action, double value) {
            if (!streamerTarget.mediaCommand(action, value)) localMedia(action, value);
        };
    }
    cb.mediaJson = [&]() {
        if (streamerTarget.active()) {   // a streamer szól (vagy áll)
            media::Info s = playQueue.mediaInfo();
            lyricsService.annotate(s);
            return media::toJson(s);
        }
        const media::Info ext = mediaSession.snapshot();
        if (!mediaUsePlayer(ext)) return media::toJson(ext);
        media::Info m = playQueue.mediaInfo();
        if (m.video) return media::toJson(m);   // a hely már a hallott hangé: az ablak számol a lánc késésével
        upnpService.patchInfo(m);
        lyricsService.annotate(m);
        return media::toJson(m);
    };
    cb.loadRemote = [] { return readSmallFile(userFilePath(L"remote.json", false), 256 * 1024); };
    cb.saveRemote = [](const std::string& doc) { return writeFileAtomic(userFilePath(L"remote.json", true), doc); };
    cb.localKey = bridge_key::engineProvider();
    cb.loadTargets = [] { return readSmallFile(userFilePath(L"remote-targets.json", false), 256 * 1024); };
    cb.saveTargets = [](const std::string& doc) { return writeFileAtomic(userFilePath(L"remote-targets.json", true), doc); };
    // Ablak bezárása „Bezárás” választással: ugyanaz, mint a tálcamenü „Kilépés” pontja (rendes leállás)
    static std::atomic<win::TrayApp*> s_tray{ nullptr };
    static std::atomic<aq::health::Monitor*> s_health{ nullptr };
    // Konzol-vezérlő jelek (Ctrl+C, konzolablak bezárása, kijelentkezés, leállítás): külön rendszerszálon fut,
    // ezért a szálbiztos markClean()-t azonnal hívja, majd zárja a tálcaablakot.
    struct ConsoleCtrl {
        static BOOL WINAPI handle(DWORD ctrlType) {
            switch (ctrlType) {
                case CTRL_C_EVENT:
                case CTRL_BREAK_EVENT:
                case CTRL_CLOSE_EVENT:
                case CTRL_LOGOFF_EVENT:
                case CTRL_SHUTDOWN_EVENT:
                    if (auto* h = s_health.load()) h->markClean();
                    if (win::TrayApp* t = s_tray.load()) t->quit();
                    return TRUE;
                default:
                    return FALSE;
            }
        }
    };
    cb.quitEngine = [] {
        if (auto* h = s_health.load()) h->markClean();
        if (win::TrayApp* t = s_tray.load()) t->quit();
    };

    // Haladó hangkimenet Windowson: csak a beépített lejátszó beállításai (ReplayGain, előbetöltés, kizárólagos mód).
    // A pufferméretet és a mintavételt a Windows hangmotorja határozza meg (az Equalizer APO abban fut); kizárólagos
    // módban a fájl mintavétele szól.
    // Élő korlát a hangforrás szerint: a böngészőnél és a videónál rövid késés (live_source.hpp, Policy)
    std::atomic<bool> liveCapByUser{false};   // a korlát most a felhasználó kapcsolása miatt változik
    livesrc::SourceCap liveCap([&](bool on) {
        sources.setLiveCap(on);
        winLiveBridge.setShortPath(on, liveCapByUser.load(std::memory_order_relaxed));   // a „Minden hang” hídja is ugyanerre vált
    });
    std::atomic<bool> liveCapAuto{true};
    const auto setLiveCapPolicy = [&](const audioopt::AudioOptions& o) {
        liveCapByUser.store(true, std::memory_order_relaxed);
        liveCap.setPolicy(static_cast<int64_t>(GetTickCount64()), o.liveCapMode, o.liveCapApps);
        liveCapByUser.store(false, std::memory_order_relaxed);
        liveCapAuto.store(o.liveCapMode == 0, std::memory_order_relaxed);
        liveSources.recheck();
    };
    cb.liveCap = true;
    cb.liveCapActive = [&liveCap] { return liveCap.active(); };
    cb.liveCapStatus = [&liveCap] { return liveCap.status(); };
    cb.liveChainDelayMs = [&] { return sources.liveChainDelayMs(); };
    std::mutex audioMutex;
    audioopt::AudioOptions audioOpts;
    bool dsdDop = false;
    aq::health::Monitor health;   // beépített hibajelentés: őrszál és helyi állapotfájl (a híd indulása után indul)
    aq::report::Service reportService;
    auto playerOnly = [](audioopt::AudioOptions o) {
        o.bufferFrames = 0;
        o.keepAwake = false;
        o.rateMode = audioopt::RateMode::System;
        o.resampleQuality = -1;
        return o;
    };
    auto optsToJsonWithDop = [](const audioopt::AudioOptions& o, bool dop) {
        std::string j = audioopt::toJson(o);
        if (!j.empty() && j.back() == '}') {
            j.pop_back();
            j += std::string(",\"dsdDop\":") + (dop ? "true}" : "false}");
        }
        return j;
    };
    {
        const std::string doc = readSmallFile(userFilePath(L"audio.json", false), 64 * 1024);
        json::Value v;
        if (!doc.empty() && json::parse(doc, v)) {
            audioOpts = playerOnly(audioopt::fromJson(v));
            if (const json::Value* d = v.get("dsdDop"); d && d->type == json::Value::Type::Bool) dsdDop = d->b;
        } else {
            // Új telepítés (még nincs audio.json): szinkron kimeneti felmintavételezés; mentett beállításnál a régi út
            audioOpts = playerOnly(audioopt::newInstallDefaults());
        }
        filePlayer.setReplayGain(audioOpts.replayGain, audioOpts.rgPreampDb, audioOpts.rgPreventClip);
        filePlayer.setPreload(audioOpts.preload || audioOpts.quietPlayback);
        quiet.setEnabled(audioOpts.quietPlayback);
        filePlayer.setUpsampleOptions(audioOpts);
        winLiveBridge.setQualityTier(cb.getParams().qualityTier);
        winLiveBridge.setOptions(audioOpts);
        setLiveCapPolicy(audioOpts);
        upnpService.apply(audioOpts.upnp, audioOpts.upnpName, audioOpts.upnpFixedVolume, audioOpts.upnpAllow);
        // Ha az előző futás a virtuális kábelen hagyta a Windows hangkimenetét, innen tudja, mire állítsa vissza
        // (és a virtuális kábel eredeti formátumát, ha a híd 44,1 kHz-re állítva hagyta)
        winLiveBridge.setStateFile(userFilePath(L"system_audio_device.txt", true),
                                   userFilePath(L"system_audio_cable_format.txt", true),
                                   userFilePath(L"system_audio_cable_capture_format.txt", true));
        // A híd csak a ténylegesen szóló helyi számnak enged; a szünetelő / véget ért szám a DAC megnyitása előtt
        // elengedi a kimenetét (a hely megmarad, a folytatás újranyitja)
        winLiveBridge.setOutputSelection(&outputSel);
        winLiveBridge.start(&playerDsp,[&]() { return filePlayer.isPlaying(); },
                            [&]() { return filePlayer.releaseOutput(); });
        playerOut.setExclusive(audioOpts.exclusive);
        playerOut.setAsio(audioOpts.asio, audioOpts.asioDriver);
        // natív DSD: kizárólagos WASAPI-n (DoP) vagy ASIO-n (natív DSD, ha a meghajtó tudja; különben DoP)
        playerOut.setWantDop(audioOpts.exclusive && dsdDop);
        filePlayer.setDsdDop((audioOpts.exclusive || audioOpts.asio) && dsdDop);
        // ASIO-n a Windows végponti hangereje nem hat a hangfolyamra: ott mindig digitális a hangerő
        playerDsp.setHardwarePref(audioOpts.exclHwVolume && !audioOpts.asio);
        if (audioOpts.asio) std::cout << "[Lejátszó] ASIO-kimenet kérve (" << (audioOpts.asioDriver.empty() ? "az első meghajtó" : audioOpts.asioDriver) << ").\n";
    }
    {
        // A fokozat a hídnak is (a szűrőválasztásához); a tanácsadó paraméterírása is ezen az úton megy
        const auto base = cb.setParams;
        cb.setParams = [&, base](const ParamData& p) {
            winLiveBridge.setQualityTier(p.qualityTier);
            base(p);
        };
    }
    cb.audioOptionsJson = [&]() -> std::string {
        std::lock_guard<std::mutex> lk(audioMutex);
        // a telepített ASIO-meghajtók (csak olvasás a registryből; üres lista, ha nincs)
        std::string drivers = "[";
        for (const auto& d : player::AsioPlayerOutput::listDrivers()) {
            if (drivers.size() > 1) drivers += ",";
            drivers += "{\"id\":\"" + audioopt::jsonStringBody(d.clsid) + "\",\"name\":\"" +
                       audioopt::jsonStringBody(d.description) + "\"}";
        }
        drivers += "]";
        return "{\"opts\":" + optsToJsonWithDop(audioOpts, dsdDop) +
               ",\"caps\":{\"buffer\":false,\"keepAwake\":false,\"rate\":false,\"resample\":false,\"player\":true,\"upsample\":true,\"quietPlayback\":true,"
               "\"systemUpsample\":true,\"virtualCables\":" + win::WinLiveBridge::virtualCablesJson() +
               ",\"exclusive\":true,\"dop\":true,\"asio\":true,\"asioDrivers\":" + drivers + ",\"upnp\":true}" +
               ",\"upnpState\":" + upnpService.statusJson() + "}";
    };
    // Az új hangopciók élesítése és mentése. Az audioMutex alatt hívandó. A kliens üzenete (cb.setAudioOptions) és a
    // terhelés-tanácsadó könnyítő lépése (lent) is ezt hívja, így a kettő ugyanazt csinálja.
    const auto commitAudioLocked = [&](const audioopt::AudioOptions& o, bool wantDop) {
        audioOpts = o;
        dsdDop = wantDop;
        health.setEnabled(o.errorReports);
        reportService.setEnabled(o.errorReports);
        filePlayer.setReplayGain(o.replayGain, o.rgPreampDb, o.rgPreventClip);
        filePlayer.setPreload(o.preload || o.quietPlayback);   // a mód a RAM-lejátszást is kéri, a saját kapcsoló állása marad
        quiet.setEnabled(o.quietPlayback);
        filePlayer.setUpsampleOptions(o);
        winLiveBridge.setOptions(o);
        setLiveCapPolicy(o);
        upnpService.apply(o.upnp, o.upnpName, o.upnpFixedVolume, o.upnpAllow);
        playerDsp.setHardwarePref(o.exclHwVolume && !o.asio);
        // A kikapcsolás előtt: megosztott módban a digitális hangerő és a motor lánca nem érvényes (hangerő-védelem)
        if (playerOut.exclusiveActive() && !o.exclusive && !o.asio) {
            std::wstring id = playerOut.wasapi().targetDeviceId();
            if (id.empty()) id = win::getDefaultRenderDeviceId();
            const bool safe = player::sharedFallbackSafe(playerDsp.volumeUnity(), playerDsp.chainTransparent(), sources.pluginServes(id));
            if (player::pauseBeforeSharedSwitch(filePlayer, true, true, safe))
                std::cout << "[Lejátszó] Kikapcsolt ASIO / kizárólagos mód: megosztott módban hangosabb lehetne, ezért a szám szünetel.\n";
        }
        if (o.exclusive != playerOut.wantExclusive()) {
            playerOut.setExclusive(o.exclusive);
            std::cout << "[Lejátszó] Kizárólagos mód: " << (o.exclusive ? "be" : "ki") << ".\n";
        }
        // ASIO be / ki vagy másik meghajtó: a szóló szám a mostani helyről újranyílik az új kimeneten
        const bool asioChanged = o.asio != playerOut.wantAsio() || (o.asio && o.asioDriver != playerOut.asioDriverWanted());
        if (asioChanged) {
            playerOut.setAsio(o.asio, o.asioDriver);
            std::cout << "[Lejátszó] ASIO-kimenet: " << (o.asio ? "be" : "ki") << ".\n";
        }
        playerOut.setWantDop(o.exclusive && dsdDop);
        const bool effDop = (o.exclusive || o.asio) && dsdDop;
        if (effDop != filePlayer.dsdDop()) {
            filePlayer.setDsdDop(effDop);   // DSD-fájlnál maga nyitja újra
            std::cout << "[Lejátszó] DSD natívan: " << (effDop ? "be" : "ki") << ".\n";
        }
        // (ha egyszerre a DSD-beállítás is változott és DSD szól, ez egy második, rövid újranyitás – ritka eset)
        if (asioChanged) filePlayer.reopenOutput();
        writeFileAtomic(userFilePath(L"audio.json", true), optsToJsonWithDop(o, dsdDop));
    };
    cb.setAudioOptions = [&](const json::Value& v) {
        std::lock_guard<std::mutex> lk(audioMutex);
        const audioopt::AudioOptions o = playerOnly(audioopt::fromJson(v, audioOpts));
        bool wantDop = dsdDop;
        if (const json::Value* d = v.get("dsdDop"); d && d->type == json::Value::Type::Bool) wantDop = d->b;
        if (o == audioOpts && wantDop == dsdDop) return;
        commitAudioLocked(o, wantDop);
    };
    // ---------------------------------------------------------------------------------------------------------
    // Terhelés-tanácsadó (1w-2): valódi túlterhelés-érzékelés a Windows-motor forrásaiból, és a könnyítő lépések
    // beírása a közös vezérlővel (load_advisor_engine.hpp). A figyelő saját szálon, másodpercenként olvassa a
    // halmozott mérőszámokat; maga semmit nem állít át. Itt jön létre, a lejátszó, a PlayerDsp és a rendszerhang-híd
    // UTÁN, így előttük szűnik meg; a szálát a leállítás a WebSocket-híd után, a rendszerhang-híd és a lejátszó
    // lebontása előtt állítja le.
    //   - A hangzás-lánc csak kizárólagos kimeneten (lejátszó vagy híd) fut a motorban; megosztott módban az Equalizer
    //     APO-ban (audiodg), ott a motor nem mér.
    //   - K3: könnyítés nem állíthatja le az EQ-t (keepEqChain): nincs `live_off`, és bekapcsolt rendszerhangnál
    //     `upsample_off` sem (mindkettő a hidat állítaná le). Második védvonal: a vezérlő beírás előtt is elutasítja.
    //   - Elengedett kimenetű lejátszónál (szünet / vége, a híd szól) a lejátszó útja nem fut (dropReleasedPlayer).
    //   - NINCS MEGVALÓSÍTVA: `live_upsample_retry` (Windowson nincs védőháló, a válasz not_offered).
    // ---------------------------------------------------------------------------------------------------------
    namespace ov = load::overload;
    std::atomic<uint64_t> loadChainEpoch{0};   // új IR: a segédszálas modul újraépül (beállási kulcs)
    std::atomic<uint64_t> loadResumeEpoch{0};  // ébredés (tálca onResume): a hangfolyamok újraindulnak (beállási kulcs)
    std::unique_ptr<ov::AdvisorEngine> advisor;   // a figyelő után jön létre (a forrásolvasó a busy()-t kérdezi)
    ov::Watcher loadWatcher([&]() -> ov::WatchSample {
        ov::WatchSample w;
        audioopt::AudioOptions o;
        { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; }
        ParamData p = paramGate.effective();
        const livebridge::BridgeStatus bst = winLiveBridge.bridgeStatus();
        const bool bridgeOn = winLiveBridge.isActive() && bst.active;
        const bool exclusive = playerOut.exclusiveActive();
        const bool bridgeChain = !filePlayer.isPlaying() && winLiveBridge.dspInEngine();

        // Tünetek (T1–T4) és szálankénti mérők. dspCpu: [0] a híd kimenete, [1] a lejátszó kimenete; a FIR- és
        // konvolver-segédszálak a közös PlayerDsp láncéi (a lejátszó és a híd ugyanazt a láncot használja).
        w.symptoms.playerUnderruns = filePlayer.playerUnderruns();
        w.symptoms.setBridge(winLiveBridge.loadCountersSnapshot());
        w.symptoms.lateAudioPeriods = winLiveBridge.outputLateAudioPeriods() + filePlayer.outputLateAudioPeriods();
        w.symptoms.helperStops = playerDsp.helperStops();
        w.decoderCpu = filePlayer.decoderPairCpuSnapshot();
        w.bridgeCpu = winLiveBridge.bridgePairCpuSnapshot();
        w.dspCpu[0] = winLiveBridge.outputDspCpuSnapshot();
        w.dspCpu[1] = filePlayer.outputDspCpuSnapshot();
        w.helperCpu[0] = playerDsp.helperCpuSnapshot();
        w.ctx.playerPlaying = filePlayer.isPlaying();
        w.ctx.helperFallbackActive = playerDsp.helperFallbackActive();
        w.ctx.bridgeOutRateHz = bst.dstRate;
        w.bridgePrefilling = bst.active && !bst.prefilled;   // előtöltés alatt (ha jön bemenet) a mérés nem számít
        w.ctx.exclusions.bridgeSilentIdle = winLiveBridge.isIdle();   // E10: a híd csend miatt áll
        w.ctx.exclusions.outputNotOurs = winLiveBridge.outputBusy();  // a kizárólagos kimenetet más foglalja

        // A motor futó tényei
        const unsigned usable = ov::usableCores();
        ov::Facts& f = w.facts;
        f.cores = usable;
        const bool uActive = filePlayer.isUpsampleActive();
        const uint32_t uSrc = filePlayer.upsampleSrcRate();
        const uint32_t streamTarget = filePlayer.targetRateInUse();
        const int eng = filePlayer.engineInUse();
        // Két szálra csak a libsoxr-ág bont (UpsampleEngine::init); az FFT-motoroknál a kért 2 szál mellett is 1 fut
        const bool split = eng == 0 && filePlayer.upsampleThreadsInUse() == 2;
        const int workerCore = filePlayer.upsampleWorkerCore();
        f.player.active = uActive && eng >= 0 && uSrc > 0 && streamTarget > uSrc;
        f.player.engine = std::max(eng, 0);
        f.player.precision = filePlayer.precisionInUse();
        f.player.sourceRate = uSrc;
        f.player.targetRate = streamTarget;
        f.player.threadsInUse = split ? 2 : 1;
        f.player.stereo = true;   // a lejátszó felmintavételezője mindig két csatornát kap
        f.player.threadsShareCore = usable <= 1 || (split && workerCore >= 0 && workerCore == filePlayer.dedicatedCoreApplied());
        f.live.active = bridgeOn && bst.srcRate > 0 && bst.dstRate > bst.srcRate;
        f.live.engine = bst.engineType;
        f.live.precision = winLiveBridge.precisionInUse();
        f.live.sourceRate = bst.srcRate;
        f.live.targetRate = bst.dstRate;
        f.live.threadsInUse = winLiveBridge.threadsInUse();
        f.live.stereo = true;
        f.live.threadsShareCore = usable <= 1;   // a híd szálait senki nem rögzíti magra
        const bool firHelpers = (p.has(kFlagMono) && p.monoMode >= mono::kModeFir) ||
                                (p.subsonicHz > 0 && p.subsonicMode >= mono::kModeFir);
        f.helpersRunning = p.has(kFlagConvolver) || firHelpers;
        f.dspModulesActive = AetherChain::modifiesSignal(p);
        // A lánc mintavétele, ahol a motorban fut (kizárólagos lejátszó vagy a híd); megosztott módban 0: ott a lánc
        // az Equalizer APO-ban fut, a fokozat-lépés a motor terhén nem segít
        f.outputRate = (exclusive || bridgeChain) ? playerDsp.sampleRate() : 0;
        // A fokozat ugyanúgy, ahogy a state.quality adja: a mentett mezők ÉS a felmintavételezési szűrő egyezése
        int32_t tier = liveq::matchTierParams(p);
        if (!liveq::matchesUpsample(o, tier)) tier = liveq::kTierNone;
        f.tier = static_cast<ov::Tier>(tier);
        f.localFile = filePlayer.audibleIsPlainFile();
        f.engineSetting = o.upsampleEngine;
        f.maxRateSetting = o.upsampleMaxRate;
        f.applyBusy = advisor && advisor->busy();
        f.preloadOn = o.preload;
        f.advisorEnabled = o.loadAdvisor;
        f.upsampleOn = o.upsampleRule != audioopt::UpsampleRule::Off;
        f.systemAudioOn = o.upsampleSystemAudio;
        f.upsampleThreadsSetting = o.upsampleThreads;
        f.precisionSetting = o.upsamplePrecision;
        f.legacyCurrentTarget = uActive ? filePlayer.upsampleTargetRate() : uSrc;
        // Elengedett kimenetű lejátszó (a híd vette át a DAC-ot): a beragadt lejátszó-tények nem számítanak
        ov::dropReleasedPlayer(f, filePlayer.outputReleased());
        ov::keepEqChain(f, o.upsampleSystemAudio);   // K3

        // Beállási kulcs: ha bármelyik eleme változik, a következő másodpercek mérése nem számít
        ov::SettleKey& k = w.settleKey;
        k.playerEpoch = filePlayer.settleEpoch();
        k.streamRate = streamTarget;
        k.exclusive = exclusive;
        k.bridgeOn = bst.active;
        k.bridgeSrcRate = bst.srcRate;
        k.bridgeDstRate = bst.dstRate;
        k.bridgeEngine = bst.engineType;
        k.graphRate = playerDsp.sampleRate();   // a motorbeli lánc rátája (a kizárólagos lejátszó vagy a híd nyitja)
        k.outputDevice = std::hash<std::wstring>{}(activeOutputId());
        // A segédszálas modulok újraépülése (új IR, a FIR-módok és a határfrekvenciák): az áttűnés alatt két példány
        // ír ugyanabba a számlálóba, ezért a váltás utáni másodpercek hányada nem megbízható
        uint64_t ce = loadChainEpoch.load(std::memory_order_relaxed);
        const auto mix = [&ce](uint64_t v) { ce = (ce ^ v) * 1099511628211ull; };
        mix(p.has(kFlagConvolver) ? 1u : 0u);
        mix(p.has(kFlagMono) ? 1u : 0u);
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.monoMode)));
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.subsonicHz)));
        mix(static_cast<uint64_t>(static_cast<uint32_t>(p.subsonicMode)));
        mix(static_cast<uint64_t>(std::lround(static_cast<double>(p.monoFreqHz) * 10.0)));
        // Ébredés után a lehallgatás és a híd újraindul: a két ütem közti ugrás (J3) mellett beállási idő is jár
        mix(loadResumeEpoch.load(std::memory_order_relaxed));
        k.chainEpoch = ce;
        return w;
    }, load::defaultThresholdPct());
    {
        // A tanácsadó a paramétereket a kliensek útja MELLETT írja (a lenti külső burkolók nélkül): a saját írása nem
        // „külső beállításváltás”, nem oldja fel az állapotot.
        ov::AdvisorHooks h;
        h.readOpts = [&] {
            std::lock_guard<std::mutex> lk(audioMutex);
            return audioOpts;
        };
        h.readParams = [&] {
            std::lock_guard<std::mutex> lk(paramMutex);
            return current;
        };
        h.modifyAudio = [&](const std::function<void(audioopt::AudioOptions&)>& edit) {
            std::lock_guard<std::mutex> lk(audioMutex);
            audioopt::AudioOptions o = audioOpts;
            edit(o);
            if (o == audioOpts) return false;
            commitAudioLocked(o, dsdDop);
            return true;
        };
        h.writeParams = cb.setParams;
        h.announceTier = [&](int32_t tier) { winLiveBridge.setQualityTier(tier); };
        h.reopenForSettings = [&] { filePlayer.reopenForSettings(); };
        h.saveDoc = [](const std::string& doc) { return writeFileAtomic(userFilePath(L"load_advisor.json", true), doc); };
        h.loadDoc = [] { return readSmallFile(userFilePath(L"load_advisor.json", false), 64 * 1024); };
        h.log = [](const std::string& line) { std::cout << line << "\n"; };
        h.keepEqChain = true;   // K3, második védvonal: a láncot leállító lépés beírás előtt is elutasítva
        advisor =std::make_unique<ov::AdvisorEngine>(loadWatcher, std::move(h));
    }
    cb.loadAdvisorCommand = [&](const std::string& command, const std::string& idName, const json::Value* to) {
        return advisor->command(command, idName, to);
    };
    cb.loadAdvisorPoll = [&]() { return advisor->poll(); };
    // A kliensek beállító útjai mostantól jelzik a tanácsadónak a külső váltást
    {
        const auto base = cb.setAudioOptions;
        cb.setAudioOptions = [&, base](const json::Value& v) {
            audioopt::AudioOptions before, after;
            { std::lock_guard<std::mutex> lk(audioMutex); before = audioOpts; }
            base(v);
            { std::lock_guard<std::mutex> lk(audioMutex); after = audioOpts; }
            advisor->externalChange(ov::loadSettingsDiffer(before, after));
        };
    }
    {
        const auto base = cb.setParams;
        cb.setParams = [&, base](const ParamData& p) {
            ParamData before;
            { std::lock_guard<std::mutex> lk(paramMutex); before = current; }
            base(p);
            advisor->externalChange(ov::loadSettingsDiffer(before, p));
        };
    }
    {
        const auto base = cb.setIr;
        cb.setIr = [&, base](IrData&& ir) {
            loadChainEpoch.fetch_add(1, std::memory_order_relaxed);
            base(std::move(ir));
            loadWatcher.notifyLoadSettingsChanged();   // új impulzusválasz: a konvolver terhe más
        };
    }
    {
        const auto base = cb.setOutputSink;
        cb.setOutputSink = [&, base](const std::string& target) {
            base(target);
            loadWatcher.notifyLoadSettingsChanged();   // másik kimeneti eszköz
        };
    }
    {
        const auto base = cb.restoreRequest;
        cb.restoreRequest = [&, base](const std::string& type, const json::Value& msg) {
            base(type, msg);
            if (type == "restore_choice") winLiveBridge.setQualityTier(cb.getParams().qualityTier);
            if (type == "restore_choice") advisor->externalChange(true);   // a mentett beállítások most léptek életbe (vagy nem)
        };
    }
    // Indulás: képességjelző, eseménykezelő, a pillanatkép betöltése. Ha a felület még megkérdezi, mit állítson vissza,
    // az ellenőrzés a válasz után fut (fent, restore_choice).
    advisor->attach(restorePending.load());
    {
        auto base = cb.statusFields;
        cb.statusFields = [&, base]() {
            std::string s = base ? base() : std::string();
            // A figyelő json()-ja csak olvas: az állapot a saját ütemén lép, nem a kliensek kérésein
            return s + loadWatcher.json(ov::LegacyLive{ filePlayer.underruns(), filePlayer.streamRate() > audioopt::kMaxDspRate,
                                                        filePlayer.upsampleThreadsInUse(), filePlayer.dedicatedCoreApplied() },
                                        advisor->appliedJson());
        };
    }
    cb.getLanguage = [] { return aq_i18n::savedLanguage(); };
    cb.setLanguage = [&playlists](const std::string& l) {
        if (!aq_i18n::set(l)) return;
        if (!aq_i18n::saveLanguage(l)) std::cout << "[Nyelv] Figyelem: a language.txt nem írható.\n";
        library::relocalizeDefaultSmartLists(playlists, aq_i18n::code());
    };
    // A legújabb kiadás ellenőrzése (6 óránként, WinHTTP-vel; AQULIFY_NO_UPDATE_CHECK=1: kikapcsolva). A híd előtt
    // jön létre, így utána szűnik meg (a híd a statusJson-t hívja).
    if (!std::getenv("AQULIFY_NO_UPDATE_CHECK")) {
        versionChecker.start([](const std::string& url) -> std::string {
            const std::wstring tmp = userFilePath(L"latest-versions.json", true);
            const std::wstring wurl(url.begin(), url.end());   // a cím rögzített, csak ASCII
            std::string text;
            if (win::downloadFile(wurl, tmp, nullptr, nullptr)) text = readSmallFile(tmp, vercheck::kMaxBytes);
            DeleteFileW(tmp.c_str());
            return text;
        }, AQULIFY_VERSION);
        cb.versionStatus = [&versionChecker] { return versionChecker.statusJson(); };
    }
    cb.errorReportStatus = [&reportService] { return reportService.statusJson(); };
    cb.errorReportPreview = [&reportService](const std::string& kind, const std::string& symptom, const std::string& note,
                                             std::string& preview, size_t& bytes, bool& configured) {
        reportService.buildPreview(kind, symptom, note, preview, bytes, configured);
    };
    cb.errorReportSend = [&reportService](const std::string& kind, const std::string& symptom, const std::string& note,
                                          std::function<void(bool, long long, const std::string&)> onDone) {
        reportService.sendAsync(kind, symptom, note, [onDone = std::move(onDone)](const aq::report::SendResult& r) {
            if (onDone) onDone(r.ok, r.id, r.error);
        });
    };
    cb.errorReportSave = [&reportService](const std::string& kind, const std::string& symptom, const std::string& note,
                                          std::string& filename, std::string& err) {
        return reportService.saveReport(kind, symptom, note, filename, err);
    };
    cb.errorReportDismissPrevious = [&reportService] { reportService.dismissPrevious(); };
    cb.errorLogRead = [&reportService](int lines, int& outLines) { return reportService.readLog(lines, outLines); };

    std::unique_ptr<WebSocketBridge> bridge;
    for (int p : ports) {
        auto b = std::make_unique<WebSocketBridge>(p);
        if (b->start(cb)) { bridge = std::move(b); break; }
        std::cout << "[Info] A " << p << " port foglalt, a következőt próbálom.\n";
    }
    if (!bridge) {
        std::string list;
        for (size_t i = 0; i < ports.size(); ++i) list += (i ? ", " : "") + std::to_string(ports[i]);
        std::wstring msg = aq_i18n::fmtw(aq_i18n::Msg::engine_portsBusy, { { "ports", list } });
        const std::wstring owner = portOwner(ports.front());
        if (!owner.empty()) {
            msg += L"\n\n" + aq_i18n::fmtw(aq_i18n::Msg::engine_portOwner, { { "port", std::to_string(ports.front()) },
                                                                               { "owner", aq_i18n::narrow(owner) } });
        }
        msg += L"\n\n" + aq_i18n::trw(aq_i18n::Msg::engine_portsHint);
        std::cout << "[Hiba] A WebSocket híd nem indult el (minden port foglalt).\n";
        MessageBoxW(nullptr, msg.c_str(), L"Aqulify", MB_ICONWARNING | MB_OK);
        loopback->stop();
        return 1;
    }

    auto saveIfDue = [&](bool force) {
        ParamData snapshot;
        bool save = false;
        {
            std::lock_guard<std::mutex> lk(paramMutex);
            snapshot = current;
            if (dirty && (force || std::chrono::steady_clock::now() - lastChange > std::chrono::milliseconds(600))) {
                dirty = false;
                save = true;
            }
        }
        volumeStore.poll(force);
        sources.poll();
        // Hosszú híd indult vagy állt le: a hangforrás-figyelő azonnal nézze meg újra, van-e dolga
        static bool shortMattered = false;
        if (const bool m = winLiveBridge.shortPathMatters(); m != shortMattered) {
            shortMattered = m;
            liveSources.recheck();
        }
        // ASIO: a meghajtó resetet kért (pl. pufferméret- vagy mintavétel-váltás a saját paneljén), vagy a hangfolyam
        // megszakadt: a szóló szám a mostani helyről újranyílik (ASIO-n, ha megy; különben WASAPI-n)
        if (playerOut.asioNeedsReopen()) {
            std::cout << "[Lejátszó] Az ASIO-hangfolyam leállt (" << playerOut.asio().lastError() << "); újranyitás.\n";
            playerOut.acknowledgeAsioStop();
            filePlayer.reopenOutput();
        }
        // Hangerő-védelem: a kizárólagos kimenet menet közben kiesett, és megosztottan hangosabb lehetne
        if (filePlayer.isPlaying() && playerOut.heldBack()) {
            std::cout << "[Lejátszó] A kért kimenet kiesett; a lejátszás a helyén szünetel, a Lejátszás gomb újrapróbálja.\n";
            filePlayer.holdOutput();
        }
        if (save) {
            if (!win::saveParamFile(snapshot)) std::cout << "[Beállítások] Figyelem: a ProgramData\\Aqulify\\params.bin nem írható.\n";
            if (!win::saveRestoreParamFile(snapshot)) std::cout << "[Beállítások] Figyelem: a last_params.bin nem írható.\n";
        }
    };

    // A böngészőbővítménynek: mennyivel később szól a programok hangja (av_delay_export.hpp). „Minden hang” módban a híd,
    // a motor lánca és a kizárólagos kimenet puffere, egyébként a plugin lánca.
    avdelay::Publisher avDelay([](const std::string& s) { return writeFileAtomic(userFilePath(L"av-delay.txt", true), s); });
    avDelay.reset();
    // A film képe ugyanezt az élő értéket kapja, kerekítés és várakozás nélkül (video_delay.hpp)
    win::VideoDelayLink videoDelay(true);
    std::wstring videoDevice;
    unsigned videoDeviceTick = 0;
    auto publishAvDelay = [&] {
        std::optional<int> ms;
        if (winLiveBridge.dspInEngine()) {
            if (const auto route = winLiveBridge.sampleRouteDelayMs()) {
                ms = avdelay::totalMs({ playerDsp.audibleDelayMs(), *route, 0.0 });
                videoDelay.publish(playerDsp.audibleDelayMs() + *route);
            }
        } else {
            ms = avdelay::totalMs({ sources.pluginDelayMs(), 0.0, 0.0 });
            if (winLiveBridge.playerDeviceId().empty()) {   // különben a híd épp nyit vagy szünetel: a legutóbbi értéke marad
                if (videoDeviceTick++ % 4 == 0) videoDevice = videoDeviceId();   // az eszközlista lekérdezése drágább
                videoDelay.publish(sources.pluginDelayMsOn(videoDevice));
            }
        }
        avDelay.update(ms, std::chrono::steady_clock::now());
    };

    // Beépített hibajelentés: őrszál, állapotfájl (%LOCALAPPDATA%\Aqulify\diag), az előző futás rendellenes végének
    // helyi jelentése. Küldés nincs (3. szakasz).
    {
        aq::health::Config hc;
        hc.dir = win::localAppDir() / L"diag";
        hc.logPath = log.path();
        hc.version = AQULIFY_VERSION;
        hc.platform = "windows";
        hc.package = "setup";
        { std::lock_guard<std::mutex> lk(audioMutex); hc.enabled = audioOpts.errorReports; }
        hc.crashHandlers = true;
        if (const char* s = std::getenv("AQULIFY_WATCHDOG_SECONDS"); s && std::atof(s) >= 1.0) hc.thresholdSec = std::atof(s);
        for (const wchar_t* f : { L"remote.json", L"remote-targets.json" })
            for (const auto& n : aq::report::namesFromJson(readSmallFile(userFilePath(f, false), 256 * 1024))) hc.scrubNames.push_back(n);
        if (!health.start(hc)) std::cout << "[Hibajelentés] A diagnosztikai mappa nem írható.\n";
        s_health.store(&health);
        // A felhasználói alkalmazások közül az első sávban (0x3FF) kapjuk meg a leállítási üzeneteket, még mielőtt
        // lassabb vagy blokkoló programok miatt a Windows erővel lezárná a munkamenetet.
        SetProcessShutdownParameters(0x3FF, 0);
        SetConsoleCtrlHandler(&ConsoleCtrl::handle, TRUE);
        reportService.start(hc.dir, hc.logPath, hc.scrubNames, hc.enabled);
        reportService.setNamesProvider([] {
            std::vector<std::string> names;
            for (const wchar_t* f : { L"remote.json", L"remote-targets.json" })
                for (const auto& n : aq::report::namesFromJson(readSmallFile(userFilePath(f, false), 256 * 1024))) names.push_back(n);
            return names;
        });
    }
    int healthTicks = 0;
    auto healthTick = [&] {
        // a tálca időzítője 250 ms-onként hív: 2 s-onként a motor állapota, 30 s-onként a hangeszközök
        const int n = healthTicks++;
        if (n % 120 == 0) {
            std::string cards;
            for (const auto& d : win::listRenderDevices()) {
                if (!d.active) continue;
                // csak a meghajtó (gyári) neve és a végpont alapformátuma; a felhasználó által átnevezhető végpontnév
                // nem kerül bele
                const std::wstring props = std::wstring(win::apo_detail::renderBase()) + d.key + L"\\Properties";
                const std::wstring iface = win::apo_detail::regString(HKEY_LOCAL_MACHINE, props, L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6");
                const std::string fmt = aq::devfmt::readRegistry(HKEY_LOCAL_MACHINE, props);
                cards += "render: " + (iface.empty() ? std::string("?") : aq_i18n::narrow(iface)) +
                         "; format: " + (fmt.empty() ? std::string("?") : fmt) +
                         (d.apo == ApoOnDevice::Yes ? " (Equalizer APO: yes)" : d.apo == ApoOnDevice::No ? " (Equalizer APO: no)" : "") + "\n";
            }
            for (const auto& d : player::AsioPlayerOutput::listDrivers()) cards += "asio driver: " + d.description + "\n";
            health.setSoundCards(cards);
        }
        if (n % 8 != 0) return;
        audioopt::AudioOptions o;
        bool dop = false;
        { std::lock_guard<std::mutex> lk(audioMutex); o = audioOpts; dop = dsdDop; }
        const bool excl = playerOut.exclusiveActive();
        const bool dopOn = playerOut.dopActive() || filePlayer.isDopActive();
        std::string path;
        if (!filePlayer.hasTrack() || filePlayer.outputReleased()) path = "Windows audio (Equalizer APO path)";
        else if (dopOn) path = std::string(o.asio ? "ASIO" : "exclusive WASAPI") + ", DSD" + std::to_string(filePlayer.dopDsdRate() / 44100);
        else path = "PCM " + std::to_string(filePlayer.streamRate()) + " Hz, " + (excl ? (o.asio ? "ASIO" : "exclusive WASAPI") : "shared WASAPI");
        char buf[384];
        std::snprintf(buf, sizeof(buf), "{\"path\":\"%s\",\"rate\":%u,\"player\":%s,\"player_underruns\":%llu,\"upsample\":%s,"
                      "\"dsd_dop_setting\":%s,\"audio_opts\":",
                      audioopt::jsonStringBody(path).c_str(), filePlayer.streamRate(), filePlayer.hasTrack() ? "true" : "false",
                      static_cast<unsigned long long>(filePlayer.underruns()), filePlayer.isUpsampleActive() ? "true" : "false",
                      dop ? "true" : "false");
        // A túlterhelés-figyelő pillanatképe (csak számok és rögzített szavak): "load":{...}
        health.setSection("engine", std::string(buf) + audioopt::toJson(o) + "," + loadWatcher.reportJson() + "}");
    };
    healthTick();
    loadWatcher.start();

    // Csendes frissítés után a hangszolgáltatás nem indult újra: a telepítőnek nem volt ablaka, ezért itt szólunk
    const bool pluginNeedsReboot = win::pluginRebootPending();
    if (pluginNeedsReboot)
        std::cout << "[Info] A frissítéskor a hangszolgáltatás nem indult újra: az új plugin a gép újraindítása után lép életbe.\n";
    win::PendingNotice rebootNotice(pluginNeedsReboot);

    liveSources.start([&](int64_t now, bool ok, const std::vector<livesrc::Source>& s) {
                          std::vector<livesrc::Source> all = s;
                          if (filePlayer.isPlaying()) {   // a beépített lejátszó: zene
                              livesrc::Source own;
                              own.binary = own.name = "Aqulify";
                              own.sounding = true;
                              all.push_back(std::move(own));
                          }
                          liveCap.tick(now, ok, all);
                      },
                      [&] { return liveCapAuto.load(std::memory_order_relaxed) && (sources.liveCapMatters() || winLiveBridge.shortPathMatters()); },
                      [&liveCap] { return liveCap.pending(); });

    win::TrayApp::Callbacks tcb;
    tcb.openGui = [] { openGui(); };
    tcb.openLog = [&] {
        if (!log.path().empty()) ShellExecuteW(nullptr, L"open", log.path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    tcb.onTimer = [&] {
        saveIfDue(false);
        publishAvDelay();
        healthTick();
        rebootNotice.tick([] {
            win::TrayApp* t = s_tray.load();
            return t && t->balloon(L"Aqulify", aq_i18n::trw(aq_i18n::Msg::setup_donePluginReboot), NIIF_WARNING);
        });
    };
    tcb.statusText = [&] { return sources.label(); };
    // Tálca „Kilépés”, WM_CLOSE (telepítő / frissítő / GUI / taskkill) vagy WM_DESTROY: a rendben-leállt jel még
    // az ablak eltűnése előtt lemezre kerül.
    tcb.onQuit = [&] { health.markClean(); };
    // A nyitott ablak se maradjon motor nélkül. A telepítő, a frissítő, az őrszem és az összeomlás nem jár ezen az úton.
    tcb.onTrayExit = [] {
        if (const int n = win::closeGuiForExit()) std::cout << "[Tálca] Kilépés: bezárási kérés " << n << " nyitott felületnek.\n";
    };
    // Már a WM_QUERYENDSESSION-ben lemezre kerül a tiszta állapot: ha a Windows a WM_ENDSESSION nélkül vagy annak
    // befejezése előtt kilövi a rejtett ablakos folyamatot (pl. „Leállítás mindenképpen”), nem marad fals jel.
    // Megszakított leállításnál (WM_ENDSESSION wParam=FALSE) az őrszem azonnal visszaállítja a futás-jelet.
    tcb.onQueryEndSession = [&] {
        std::cout << "[Info] Munkamenet-vége kérelem (WM_QUERYENDSESSION), állapot mentése...\n";
        health.markShutdownPending();
    };
    tcb.onCancelEndSession = [&] {
        std::cout << "[Info] A rendszerleállítás megszakadt (WM_ENDSESSION=FALSE), figyelés folytatódik.\n";
        health.cancelShutdownPending();
    };
    // Windows rendszerleállítás, újraindítás vagy kijelentkezés (WM_ENDSESSION): a Windows a visszatérés után
    // kilőheti a folyamatot, ezért a rendes-leállás jel, a lánc mentése és a params.bin alapra állítása szinkron fut.
    tcb.onEndSession = [&] {
        std::cout << "[Info] Munkamenet vége (WM_ENDSESSION), leállítás...\n";
        health.markClean();
        avDelay.reset();
        saveIfDue(true);
        paramGate.updateAndEndMeasure([&](ParamData& user) { user = transparentParams(); dirty = false; });   // futó mérésnél is
        win::saveParamFile(current);
    };
    // Alvás / ébredés: alvás előtt minden saját hangfolyam (a rendszerhang-híd és a vízesés lehallgatása) leáll, hogy a
    // Windows elaludhasson és hibernálhasson (powercfg /sleepstudy: „Audio Activity”); ébredés után újraindulnak.
    // A beépített lejátszó marad: szóló számnál az alvást a felhasználó kérte, a lejátszó a Windowsra bízza.
    tcb.onSuspend = [&] {
        std::cout << "[Info] A gép alvó állapotba lép: a rendszerhang-híd és a lehallgatás leáll.\n";
        winLiveBridge.setSleeping(true);
        loopback->stop();
    };
    tcb.onResume = [&] {
        std::cout << "[Info] A gép felébredt: a lehallgatás és a rendszerhang-híd újraindul.\n";
        loopback->start();
        winLiveBridge.setSleeping(false);
        loadResumeEpoch.fetch_add(1, std::memory_order_relaxed);   // a túlterhelés-figyelő beállási időt kap
    };
    win::TrayApp tray(tcb);
    s_tray.store(&tray);
    if (!tray.create(GetModuleHandleW(nullptr))) {
        std::cout << "[Hiba] A tálcaikon nem hozható létre.\n";
    }

    if (!background) openGui();
    std::cout << "Fut a háttérben (tálcaikon).\n";

    tray.run();
    s_tray.store(nullptr);

    std::cout << "[Info] Leállítás...\n";
    health.markClean(); // a „rendben leállt” jel már most: a telepítő a leállás közben is kilőhet (frissítés)
    SetConsoleCtrlHandler(&ConsoleCtrl::handle, FALSE);
    s_health.store(nullptr);
    liveSources.stop();
    bridge->stop();
    videoCtl.stop();                      // a félbehagyott film helye megmarad
    playQueue.setVideoOutput(nullptr);
    updater.stop();
    // A figyelő szál a forrásai (a rendszerhang-híd, a lejátszó, a PlayerDsp) lebontása ELŐTT áll le: a stop()
    // megvárja a futó ütemet, utána a forrásolvasó többé nem fut. A WebSocket-híd (a json() hívója) ekkor már áll.
    loadWatcher.stop();
    quiet.stop();   // a memória rögzítése visszaáll
    winLiveBridge.stop();
    filePlayer.setPlayGate(nullptr);
    filePlayer.setBeforePlayCallback(nullptr);
    filePlayer.stop();
    mediaSession.stop();
    loopback->stop();
    // Az utolsó lánc a params.bin-be és a last_params.bin-be kerül (a visszaállításhoz). Utána a params.bin alapra
    // vált: a plugin a program bezárása után is abból olvas, és nem szabad tovább szűrnie a hangot.
    saveIfDue(true);
    paramGate.updateAndEndMeasure([&](ParamData& user) { user = transparentParams(); dirty = false; });
    if (!win::saveParamFile(current)) std::cout << "[Beállítások] Figyelem: a params.bin nem állítható alapra.\n";
    avDelay.reset();
    reportService.stop(); // nem vár hálózati időkorlátra
    health.stopClean();   // a „rendben leállt” jel: a következő indítás nem készít rendellenes-vég jelentést
    if (single) { ReleaseMutex(single); CloseHandle(single); }
    CoUninitialize();
    return 0;
}
