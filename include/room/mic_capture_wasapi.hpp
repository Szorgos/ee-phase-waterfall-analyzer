#pragma once
/**
 * @file mic_capture_wasapi.hpp
 * @brief Mikrofonfelvétel WASAPI-val (Windows) – a `mic_capture.hpp` felületének megvalósítása.
 *
 * Megosztott módú felvétel a kiválasztott bemenetről (eCapture végpont), vagy – teszthez és visszacsatolt méréshez –
 * egy kimenet hangjáról (eRender végpont, loopback). A kért formátum monó, 32 bites lebegőpontos, a kért mintavételen;
 * az átalakítást a Windows audiomotorja végzi (AUTOCONVERTPCM + SRC_DEFAULT_QUALITY). Saját szálon fut.
 * Ha a Windows adatvédelmi beállítása tiltja a mikrofont, az Activate / Initialize E_ACCESSDENIED-del tér vissza:
 * ilyenkor "permission" hiba, nem néma felvétel.
 *
 * Indítás (J2, 2026-12-17):
 *  - a HRESULT → hibakód leképezés a platformfüggetlen `wasapiStartErrorCode` (wasapi_errors.hpp);
 *  - minden indításról egy sor kerül a motor naplójába (std::cout → engine.log, ezt olvassa a hibajelentő is): az
 *    eszköz azonosítója és neve („default” feloldva), a lépések HRESULT-ja hexában és az indulási idő;
 *  - a hívó legfeljebb kStartTimeoutMs-ig vár. Ha addig nincs indulás vagy hiba, "timeout" a kód, és a szál
 *    leválik (mic_start_handshake.hpp): a beragadt rendszerhívás visszatérése után maga takarít és kilép. A szál csak
 *    a közös, shared_ptr-ben tartott állapotot (Shared) használja, a felvevő objektumot nem. A következő indítás
 *    naplózza, hogyan ért véget (vagy hogy még mindig függ).
 *
 * Újrapróbálás (K9, 2026-12-23): ha az eszköz lekérése utáni valamelyik lépés AUDCLNT_E_DEVICE_INVALIDATED-et ad,
 * a szál elengedi a COM-objektumokat, 300 ms múlva újra lekéri az eszközt, és egyszer újrapróbálja
 * (`openWasapiWithRetry`, wasapi_errors.hpp).
 *
 * Nyers mód (S3, 2026-12-21): valódi bemenetnél az Initialize előtt RAW-t kér (wasapi_raw.hpp), így a Windows és a
 * gyártó hangfeldolgozó lánca (zajkapu, AGC, zajcsökkentés, a mikrofonon lévő Equalizer APO) kimarad. Ha az eszköz
 * elutasítja, a mai módon nyit; ha RAW-val az Initialize formátum- vagy illesztőhibával bukik, új klienssel RAW nélkül
 * újra. Az állapot (`rawInfo()`, mic_raw_state.hpp) a naplósorba is bekerül.
 *
 * Forrás: Microsoft Learn – Core Audio APIs: IMMDeviceEnumerator, IAudioClient::Initialize (AUDCLNT_STREAMFLAGS_*),
 * IAudioClient2::SetClientProperties (AUDCLNT_STREAMOPTIONS_RAW), IAudioCaptureClient; Capturing a Stream; Loopback
 * Recording.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propsys.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "mic_capture.hpp"
#include "mic_raw_state.hpp"
#include "mic_start_handshake.hpp"
#include "wasapi_errors.hpp"
#include "wasapi_raw.hpp"

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace aqulify::room {

// A platformfüggetlen állandók egyeznek a Windows-fejlécek értékeivel (E_NOTFOUND = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
// a HRESULT_FROM_WIN32 egyes SDK-kban inline függvény, ezért a MAKE_HRESULT alakkal vetjük össze).
static_assert(wasapi_hr::kNotFound == static_cast<int32_t>(MAKE_HRESULT(SEVERITY_ERROR, FACILITY_WIN32, ERROR_NOT_FOUND)),
              "E_NOTFOUND");
static_assert(wasapi_hr::kAccessDenied == static_cast<int32_t>(E_ACCESSDENIED), "E_ACCESSDENIED");
static_assert(wasapi_hr::kDeviceInvalidated == static_cast<int32_t>(AUDCLNT_E_DEVICE_INVALIDATED), "AUDCLNT_E_DEVICE_INVALIDATED");
static_assert(wasapi_hr::kUnsupportedFormat == static_cast<int32_t>(AUDCLNT_E_UNSUPPORTED_FORMAT), "AUDCLNT_E_UNSUPPORTED_FORMAT");
static_assert(wasapi_hr::kDeviceInUse == static_cast<int32_t>(AUDCLNT_E_DEVICE_IN_USE), "AUDCLNT_E_DEVICE_IN_USE");
static_assert(wasapi_hr::kExclusiveModeNotAllowed == static_cast<int32_t>(AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED),
              "AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED");
static_assert(sizeof(HRESULT) == sizeof(int32_t), "HRESULT 32 bites");
static_assert(wasapi_hr::kRawModeUnsupported == static_cast<int32_t>(AUDCLNT_E_RAW_MODE_UNSUPPORTED),
              "AUDCLNT_E_RAW_MODE_UNSUPPORTED");
static_assert(wasapi_hr::kInvalidArg == static_cast<int32_t>(E_INVALIDARG), "E_INVALIDARG");
static_assert(wasapi_hr::kNoInterface == static_cast<int32_t>(E_NOINTERFACE), "E_NOINTERFACE");

namespace wasapi_detail {
// GUID-ok közvetlenül (MinGW és MSVC alatt egyformán fordul; ugyanazok, mint a windows/engine/wasapi_loopback.hpp-ban)
static const CLSID kCLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const IID kIID_IMMDeviceEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const IID kIID_IAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const IID kIID_IAudioCaptureClient = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};
static const PROPERTYKEY kPKEY_FriendlyName = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};

template <class T>
struct Com {
    T* p = nullptr;
    ~Com() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T** put() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

inline std::string utf8(const wchar_t* w) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

/** COM a hívó szálon, ha még nincs (a hívás végén csak azt bontja, amit maga nyitott). */
struct ComScope {
    bool own = false;
    ComScope() { own = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~ComScope() { if (own) CoUninitialize(); }
};

/** Egy végpont barátságos neve (üres, ha nem olvasható). */
inline std::string friendlyName(IMMDevice* dev) {
    std::string name;
    Com<IPropertyStore> props;
    if (dev && SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.put()))) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(props->GetValue(kPKEY_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) name = utf8(pv.pwszVal);
        PropVariantClear(&pv);
    }
    return name;
}

/** Egy sor a motor naplójába (Windows-motor: std::cout → engine.log; egyetlen írás, hogy a sorok ne keveredjenek). */
inline void logLine(const std::string& s) {
    std::cout << (s + "\n") << std::flush;
}

/**
 * A felvevőszál és a hívó közös állapota. A szál a saját shared_ptr-jével tartja életben, így időtúllépés és
 * leválasztás után is csak érvényes memóriához nyúl.
 */
struct Shared {
    MicStartHandshake hs;
    std::atomic<bool> running{false};
    CaptureBuffer buffer;

    void setStep(WasapiStep s, HRESULT h) {
        std::lock_guard<std::mutex> lk(traceMu_);
        trace_.set(s, static_cast<int32_t>(h));
    }
    void setDevice(const std::string& id, const std::string& name, bool loopback) {
        std::lock_guard<std::mutex> lk(traceMu_);
        trace_.deviceId = id;
        trace_.deviceName = name;
        trace_.loopback = loopback;
    }
    void setRequestedDefault(bool d) {
        std::lock_guard<std::mutex> lk(traceMu_);
        trace_.requestedDefault = d;
    }
    WasapiStartTrace trace() const {
        std::lock_guard<std::mutex> lk(traceMu_);
        return trace_;
    }
    void setRaw(const MicRawInfo& r) {
        std::lock_guard<std::mutex> lk(traceMu_);
        raw_ = r;
    }
    MicRawInfo raw() const {
        std::lock_guard<std::mutex> lk(traceMu_);
        return raw_;
    }
    /** K9: újrapróbálás előtt: az előző kísérlet lépései és RAW-állapota törlődik. */
    void restartTrace() {
        std::lock_guard<std::mutex> lk(traceMu_);
        trace_.restartFromDevice();
        raw_ = MicRawInfo{};
    }

private:
    mutable std::mutex traceMu_;
    WasapiStartTrace trace_;
    MicRawInfo raw_;   // S3: a RAW mód állapota (az indítás előtt NotApplicable)
};

/**
 * Az időtúllépéssel elengedett indítások. A következő indítás naplózza, hogyan értek véget, vagy hogy még függnek.
 * Szándékosan soha nem szabadul fel (a program végén se fusson a destruktora, amíg egy leválasztott szál él).
 */
struct AbandonedStarts {
    std::mutex m;
    std::vector<std::shared_ptr<Shared>> list;
};
inline AbandonedStarts& abandonedStarts() {
    static AbandonedStarts* a = new AbandonedStarts();
    return *a;
}
} // namespace wasapi_detail

class WasapiMicCapture final : public MicCapture {
public:
    ~WasapiMicCapture() override { stop(); }

    std::vector<InputDevice> listInputs(bool includeMonitors) override {
        using namespace wasapi_detail;
        std::vector<InputDevice> out;
        ComScope com;
        Com<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                    reinterpret_cast<void**>(en.put()))))
            return out;
        auto add = [&](EDataFlow flow, bool monitor) {
            std::wstring defId;
            {
                Com<IMMDevice> def;
                LPWSTR id = nullptr;
                if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, eConsole, def.put())) && SUCCEEDED(def->GetId(&id)) && id) {
                    defId = id;
                    CoTaskMemFree(id);
                }
            }
            Com<IMMDeviceCollection> col;
            if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, col.put()))) return;
            UINT n = 0;
            col->GetCount(&n);
            for (UINT i = 0; i < n; ++i) {
                Com<IMMDevice> dev;
                if (FAILED(col->Item(i, dev.put()))) continue;
                LPWSTR id = nullptr;
                if (FAILED(dev->GetId(&id)) || !id) continue;
                InputDevice d;
                d.id = utf8(id);
                d.isDefault = defId == id;
                d.isMonitor = monitor;
                CoTaskMemFree(id);
                d.name = friendlyName(dev.p);
                if (d.name.empty()) d.name = d.id;
                out.push_back(std::move(d));
            }
        };
        add(eCapture, false);
        if (includeMonitors) add(eRender, true);
        return out;
    }

    /** Ennyit vár a hívó az eszköz indulására (az USB-mikrofon ébredése, a Windows hangmotorjának indulása). */
    static constexpr int kStartTimeoutMs = 10000;

    bool start(const std::string& deviceId, uint32_t sampleRate, double maxSeconds, std::string& error) override {
        using namespace wasapi_detail;
        stop();
        sh_.reset();
        if (sampleRate < 8000 || sampleRate > 384000 || !(maxSeconds > 0.0) || maxSeconds > 600.0) {
            error = "format";
            return false;
        }
        reportAbandoned();
        auto sh = std::make_shared<Shared>();
        sh->buffer.reset(static_cast<size_t>(maxSeconds * sampleRate) + 1);
        sh->setRequestedDefault(deviceId.empty());
        sh->running = true;
        try {
            thread_ = std::thread(&WasapiMicCapture::threadMain, sh, deviceId, sampleRate);
        } catch (...) {
            error = "backend";
            logLine("[Mérés] Mikrofon indítása: a felvevőszál nem indítható | backend");
            return false;
        }
        sh_ = sh;
        const auto outcome = sh->hs.wait(std::chrono::milliseconds(kStartTimeoutMs), error);
        const bool timedOut = outcome == MicStartHandshake::Outcome::TimedOut;
        const long long ms = timedOut ? sh->hs.elapsedMs() : sh->hs.startMs();
        logLine(formatWasapiStartLog(sh->trace(), outcome == MicStartHandshake::Outcome::Started ? "ok" : error, ms,
                                     timedOut, formatMicRawLog(sh->raw())));
        if (outcome == MicStartHandshake::Outcome::Started) return true;
        if (timedOut) {
            // A beragadt szálat nem várjuk meg: leválik, és a rendszerhívás visszatérése után maga takarít.
            sh->running = false;
            thread_.detach();
            {
                auto& a = abandonedStarts();
                std::lock_guard<std::mutex> lk(a.m);
                a.list.push_back(sh);
            }
            sh_.reset();
            logLine("[Mérés] A mikrofon " + std::to_string(kStartTimeoutMs / 1000) +
                    " s alatt nem indult el; az indító szál leválasztva, a visszatérése után maga takarít.");
            return false;
        }
        // Hiba: a szál már kilépett vagy épp kilép (csak a COM-objektumait engedi el).
        stop();
        sh_.reset();
        return false;
    }

    std::vector<float> stop() override {
        if (sh_) sh_->running = false;
        if (thread_.joinable()) thread_.join();
        return sh_ ? sh_->buffer.take() : std::vector<float>();
    }

    bool running() const override { return sh_ && sh_->running; }
    float takePeak() override { return sh_ ? sh_->buffer.takePeak() : 0.0f; }
    size_t recordedFrames() const override { return sh_ ? sh_->buffer.written() : 0; }
    std::vector<float> snapshot(size_t from, size_t n) const override {
        return sh_ ? sh_->buffer.copy(from, n) : std::vector<float>();
    }
    MicRawInfo rawInfo() const override { return sh_ ? sh_->raw() : MicRawInfo{}; }

private:
    /** A korábban elengedett indítások sorsa a naplóba: amelyik azóta véget ért, kikerül a listából. */
    static void reportAbandoned() {
        using namespace wasapi_detail;
        auto& a = abandonedStarts();
        std::lock_guard<std::mutex> lk(a.m);
        size_t hanging = 0;
        for (auto it = a.list.begin(); it != a.list.end();) {
            const auto& s = *it;
            if (!s->hs.ended()) {
                ++hanging;
                ++it;
                continue;
            }
            const std::string err = s->hs.error();
            logLine(formatWasapiStartLog(s->trace(),
                                         "korábban elengedett indítás, vége: " + (err.empty() ? std::string("eldobva") : err),
                                         s->hs.endMs(), false, formatMicRawLog(s->raw())));
            it = a.list.erase(it);
        }
        if (hanging)
            logLine("[Mérés] Figyelem: " + std::to_string(hanging) +
                    " korábbi mikrofonindítás rendszerhívása még nem tért vissza.");
    }

    /**
     * A felvevőszál. Csak a saját `sh` állapotát és a helyi COM-objektumait használja (a felvevő objektumot nem), így
     * leválasztva is biztonságos. Minden lépés után megnézi, hogy a hívó lemondott-e róla.
     */
    static void threadMain(std::shared_ptr<wasapi_detail::Shared> sh, std::string deviceId, uint32_t sampleRate) {
        using namespace wasapi_detail;
        // Elsőként létrehozva, utolsóként bomlik: a COM-objektumok és a CoUninitialize után jelzi a szál végét.
        struct EndGuard {
            Shared& s;
            ~EndGuard() {
                s.running = false;
                s.hs.markEnded();
            }
        } endGuard{*sh};
        ComScope com;
        auto fail = [&](WasapiStep st, HRESULT h) { sh->hs.markFailed(wasapiStartErrorCode(st, static_cast<int32_t>(h))); };
        auto gone = [&] { return sh->hs.abandoned(); };

        Com<IMMDeviceEnumerator> en;
        HRESULT hr = CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                      reinterpret_cast<void**>(en.put()));
        sh->setStep(WasapiStep::Enumerator, hr);
        if (FAILED(hr)) { fail(WasapiStep::Enumerator, hr); return; }
        if (gone()) return;

        Com<IAudioClient> client;
        Com<IAudioCaptureClient> cap;
        // Egy teljes megnyitási kísérlet. A COM-objektumai helyiek, így sikertelenül a visszatéréskor mind
        // felszabadul; sikernél a kliens és a felvevő kerül ki a fenti két változóba.
        auto open = [&]() -> WasapiOpenResult {
            const auto failed = [](WasapiStep st, HRESULT h) {
                return WasapiOpenResult{ false, false, st, static_cast<int32_t>(h) };
            };
            const WasapiOpenResult cancelled{ false, true };
            Com<IMMDevice> dev;
            bool loopback = false;
            std::wstring resolvedId;   // a feloldott végpont-azonosító (a „default” is): a Registry-kulcshoz
            HRESULT hr = S_OK;
            if (deviceId.empty()) {
                hr = en->GetDefaultAudioEndpoint(eCapture, eConsole, dev.put());
            } else {
                hr = en->GetDevice(wide(deviceId).c_str(), dev.put());
            }
            sh->setStep(WasapiStep::GetDevice, hr);
            if (FAILED(hr) || !dev) return failed(WasapiStep::GetDevice, hr);
            {
                if (!deviceId.empty()) {
                    // a kimeneti végpont „monitorja”: loopback-felvétel
                    Com<IMMEndpoint> ep;
                    static const IID kIID_IMMEndpoint = {0x1BE09788, 0x6894, 0x4089, {0x85, 0x86, 0x9A, 0x2A, 0x6C, 0x26, 0x5A, 0xC5}};
                    EDataFlow flow = eCapture;
                    if (SUCCEEDED(dev->QueryInterface(kIID_IMMEndpoint, reinterpret_cast<void**>(ep.put()))) && ep)
                        ep->GetDataFlow(&flow);
                    loopback = flow == eRender;
                }
                // a naplóhoz: a feloldott azonosító (a „default” is) és a barátságos név
                std::string id;
                LPWSTR w = nullptr;
                if (SUCCEEDED(dev->GetId(&w)) && w) {
                    id = utf8(w);
                    resolvedId = w;
                    CoTaskMemFree(w);
                }
                sh->setDevice(id, friendlyName(dev.p), loopback);
            }
            if (gone()) return cancelled;

            Com<IAudioClient> cl;
            hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(cl.put()));
            sh->setStep(WasapiStep::Activate, hr);
            if (FAILED(hr)) return failed(WasapiStep::Activate, hr);
            if (gone()) return cancelled;

            // S3: nyers (RAW) mód kérése az Initialize ELŐTT (IAudioClient2::SetClientProperties). Csak valódi
            // bemenetnél; a kimenet monitorjánál (loopback) nem. Ha az eszköz elutasítja, a felvétel a mai módon megy
            // (Unsupported).
            MicRawInfo raw;
            if (!loopback) {
                raw.reported = wasapi_raw::rawSupportReported(dev.p);
                raw.fx = classifyCaptureFx(wasapi_raw::captureFxInfo(resolvedId));
                raw.hrRequest = static_cast<int32_t>(wasapi_raw::requestRawMode(cl.p));
                raw.state = raw.hrRequest >= 0 ? MicRawState::Active : MicRawState::Unsupported;
            }
            sh->setRaw(raw);
            if (gone()) return cancelled;

            WAVEFORMATEX wf{};
            wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            wf.nChannels = 1;
            wf.nSamplesPerSec = sampleRate;
            wf.wBitsPerSample = 32;
            wf.nBlockAlign = 4;
            wf.nAvgBytesPerSec = sampleRate * 4;
            DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            if (loopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
            hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000 /* 200 ms */, 0, &wf, nullptr);
            if (FAILED(hr) && raw.state == MicRawState::Active) {
                // RAW-val bukott. Ha a hiba a formátumra vagy az illesztőprogramra utal, új klienssel RAW nélkül újra
                // (egy sikertelen Initialize után ugyanazt a klienst nem használjuk); ha az eszköz hiányzik, foglalt
                // vagy tiltott, RAW nélkül is ugyanígy bukna: a mai hibaút fut.
                raw.state = MicRawState::Failed;
                raw.hrRawInit = static_cast<int32_t>(hr);
                sh->setRaw(raw);
                if (rawFallbackNeeded(static_cast<int32_t>(hr))) {
                    cl.reset();
                    hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(cl.put()));
                    sh->setStep(WasapiStep::Activate, hr);
                    if (FAILED(hr)) return failed(WasapiStep::Activate, hr);
                    if (gone()) return cancelled;
                    hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000 /* 200 ms */, 0, &wf, nullptr);
                }
            }
            sh->setStep(WasapiStep::Initialize, hr);
            if (FAILED(hr)) return failed(WasapiStep::Initialize, hr);
            if (gone()) return cancelled;

            Com<IAudioCaptureClient> cc;
            hr = cl->GetService(kIID_IAudioCaptureClient, reinterpret_cast<void**>(cc.put()));
            sh->setStep(WasapiStep::GetService, hr);
            if (FAILED(hr) || !cc) return failed(WasapiStep::GetService, FAILED(hr) ? hr : E_POINTER);
            hr = cl->Start();
            sh->setStep(WasapiStep::Start, hr);
            if (FAILED(hr)) return failed(WasapiStep::Start, hr);
            std::swap(client.p, cl.p);
            std::swap(cap.p, cc.p);
            return WasapiOpenResult{ true };
        };
        // K9: érvénytelenné vált eszköznél (újracsatlakozás) rövid várakozás után még egyszer; a lemondást közben is
        // figyeljük.
        const WasapiOpenResult opened = openWasapiWithRetry(open, [&](const WasapiOpenResult& first) {
            logLine(std::string("[Mérés] Mikrofon indítása: az eszköz érvénytelenné vált (") + wasapiStepName(first.step) +
                    "=" + hrHex(first.hr) + "), újrapróbálás " + std::to_string(kWasapiRetryWaitMs) + " ms múlva.");
            for (int ms = 0; ms < kWasapiRetryWaitMs && !gone(); ms += 10) Sleep(10);
            if (gone()) return false;
            sh->restartTrace();
            return true;
        });
        if (!opened.ok) {
            if (!opened.cancelled) fail(opened.step, static_cast<HRESULT>(opened.hr));
            return;
        }
        if (!sh->hs.markStarted()) {
            // Időtúllépés után indult el: a hívó már nem vár rá, nem veszünk fel.
            client->Stop();
            return;
        }
        CaptureBuffer& buffer = sh->buffer;
        std::vector<float> zeros(48000, 0.0f);
        while (sh->running) {
            Sleep(5);
            UINT32 packet = 0;
            if (FAILED(cap->GetNextPacketSize(&packet))) break;   // pl. az eszközt kihúzták
            while (packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD fl = 0;
                if (FAILED(cap->GetBuffer(&data, &frames, &fl, nullptr, nullptr))) { packet = 0; break; }
                if ((fl & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                    for (UINT32 left = frames; left > 0;) {
                        const UINT32 k = left < zeros.size() ? left : static_cast<UINT32>(zeros.size());
                        buffer.push(zeros.data(), k);
                        left -= k;
                    }
                } else {
                    buffer.push(reinterpret_cast<const float*>(data), frames);
                }
                cap->ReleaseBuffer(frames);
                if (FAILED(cap->GetNextPacketSize(&packet))) { packet = 0; break; }
            }
        }
        client->Stop();
        // a running = false-t az EndGuard állítja (a COM-takarítás után)
    }

    std::thread thread_;
    std::shared_ptr<wasapi_detail::Shared> sh_;   // a legutóbbi indítás állapota (nullptr: nincs)
};

} // namespace aqulify::room
