#pragma once
/**
 * @file wasapi_loopback.hpp
 * @brief WASAPI loopback rögzítés: az alapértelmezett lejátszóeszköz kimenetét "hallgatja le".
 *
 * Saját szálon fut, automatikusan követi az alapértelmezett eszköz váltását,
 * és hiba (pl. eszköz kihúzása) esetén újraindul. Csendben is ír (nullákat),
 * hogy a vízesés szépen lecsengjen.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propsys.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "aq_i18n.hpp"
#include "live_upsample_bridge.hpp"
#include "tap_ring.hpp"
#include "watchdog.hpp"

namespace ee_analyzer::win {

// GUID-ok közvetlenül definiálva, hogy MinGW és MSVC alatt is ugyanúgy forduljon
static const CLSID kCLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const IID kIID_IMMDeviceEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const IID kIID_IAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const IID kIID_IAudioCaptureClient = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};
static const GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
static const PROPERTYKEY kPKEY_Device_FriendlyName = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};
/** PKEY_Device_EnumeratorName – az eszközt felsoroló alrendszer neve (pl. "BTHENUM", "HDAUDIO"). */
static const PROPERTYKEY kPKEY_Device_EnumeratorName = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 24};
static const GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

template <class T>
struct ComPtr {
    T* p = nullptr;
    ~ComPtr() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T** put() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

static const PROPERTYKEY kPKEY_DeviceInterface_FriendlyName = {{0x026E516E, 0xB814, 0x414B, {0x83, 0xCD, 0x85, 0x6D, 0x6F, 0xEF, 0x48, 0x22}}, 2};
static const PROPERTYKEY kPKEY_Device_ContainerId = {{0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};

/** Visszaadja-e, hogy a PKEY_Device_EnumeratorName értéke Bluetooth-végpontra utal-e. */
inline bool isBtEnumeratorName(const std::wstring& name) {
    // Windows három különböző alrendszert sorol fel a Bluetooth-végpontokhoz:
    //   BTHENUM  – klasszikus Bluetooth A2DP (SBC, AAC, aptX…)
    //   BTHHFENUM – Bluetooth Hands-Free (HSP/HFP, egycsatornás)
    //   BTHLEDEVICE – Bluetooth Low Energy Audio (LC3)
    return name == L"BTHENUM" || name == L"BTHHFENUM" || name == L"BTHLEDEVICE";
}

/** Egy aktív Windowsos WASAPI lejátszóeszköz adatai (pl. valódi DAC vagy virtuális hangkábel). */
struct WasapiEndpointInfo {
    std::wstring id;
    std::string idUtf8;
    std::string name;
    bool isVirtual = false;
    bool isDefault = false;
    /** Bluetooth-végpont-e (BTHENUM / BTHHFENUM / BTHLEDEVICE enumerátor). */
    bool isBluetooth = false;
};

/** Egy hangvégpont párosításhoz szükséges adatai (a kábel lejátszó és rögzítő oldalának összekötéséhez). */
struct EndpointKeyInfo {
    std::wstring id;
    std::string name;
    std::string iface;       // az adapter neve (PKEY_DeviceInterface_FriendlyName), pl. "VB-Audio Virtual Cable"
    std::string container;   // a készülék tároló-azonosítója (PKEY_Device_ContainerId) szövegként
};

/**
 * A rögzítés módja. Alapból a lejátszóeszköz loopbackje (a rendszer keverése után). A „Minden hang” híd
 * forrásráta-követésénél a kábel rögzítő oldala (pl. „CABLE Output”) közvetlenül, lehetőleg kizárólagos módban.
 */
struct CaptureConfig {
    bool captureEndpoint = false;   // true: rögzítőeszköz közvetlen rögzítése; false: lejátszóeszköz loopbackje
    uint32_t exclusiveRate = 0;     // rögzítőeszköznél: kizárólagos mód ezen a rátán (0: megosztott)
    bool operator==(const CaptureConfig& o) const {
        return captureEndpoint == o.captureEndpoint && exclusiveRate == o.exclusiveRate;
    }
    bool operator!=(const CaptureConfig& o) const { return !(*this == o); }
};

/**
 * Csend-figyelés (energiatakarékosság). Ez alatti mintaértéket digitális csendnek veszünk (kb. -100 dBFS): a
 * lejátszó szünetében a programok gyakran nullákat vagy elhanyagolható maradékot küldenek.
 */
constexpr float kSoundThreshold = 1e-5f;
/** A lehallgatás ennyi csend után kérdezi le ritkábban a WASAPI-t (10 ms helyett kSlowPollMs-onként). */
constexpr std::chrono::milliseconds kSlowPollAfter{15000};
/** A ritkított lekérdezés üteme; a megosztott rögzítés pufferje 200 ms, így adat nem vész el. */
constexpr DWORD kSlowPollMs = 100;

/** Van-e hallható minta (kSoundThreshold felett) a sztereó blokkban. NaN nem számít hangnak. */
inline bool hasSound(const float* lr, size_t samples, float threshold = kSoundThreshold) {
    if (!lr) return false;
    for (size_t i = 0; i < samples; ++i)
        if (lr[i] > threshold || lr[i] < -threshold) return true;
    return false;
}

/** Ritkábban kérdezzen-e le a lehallgatás: kizárólagos rögzítésnél soha (kisebb puffer), egyébként tartós csendben. */
inline bool slowPollNow(bool exclusive, std::chrono::steady_clock::duration silentFor) {
    return !exclusive && silentFor >= kSlowPollAfter;
}

class WasapiLoopback {
public:
    using Ring = StereoTapRing<65536>;
    using FrameCallback = std::function<void(const float* lr, size_t frames, uint32_t rate)>;

    explicit WasapiLoopback(std::string hbName = "loopback") : hbName_(std::move(hbName)) {}
    ~WasapiLoopback() { stop(); }

    void start() {
        if (running_.exchange(true)) return;
        thread_ = std::thread(&WasapiLoopback::threadMain, this);
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (thread_.joinable()) thread_.join();
    }

    /** Céleszköz WASAPI-azonosítója (üres = rendszer alapértelmezett lejátszóeszköze). */
    void setTargetDeviceId(const std::wstring& id) {
        std::lock_guard<std::mutex> lk(targetMutex_);
        targetDeviceId_ = id;
    }

    /** A rögzítés módja (a következő (újra)csatlakozástól érvényes; a híd a váltáskor újraindítja a rögzítést). */
    void setCaptureConfig(const CaptureConfig& c) {
        std::lock_guard<std::mutex> lk(targetMutex_);
        config_ = c;
    }
    /** A mostani rögzítés kizárólagos módban fut-e (rögzítőeszközön). */
    bool exclusiveCapture() const { return exclusiveOn_.load(); }

    /** Visszahívás minden rögzített sztereó blokkra (a rögzítő szálról, valós időben). */
    void setFrameCallback(FrameCallback cb) {
        std::lock_guard<std::mutex> lk(cbMutex_);
        frameCb_ = std::move(cb);
    }

    static std::string wideToUtf8(const wchar_t* w) {
        if (!w) return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
        if (n <= 1) return {};
        std::string s(static_cast<size_t>(n - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
        return s;
    }

    static std::wstring utf8ToWide(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        if (n <= 1) return {};
        std::wstring w(static_cast<size_t>(n - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
        return w;
    }

    /** Az összes aktív WASAPI lejátszóeszköz listázása (COM-biztos, bármely szálról hívható). */
    static std::vector<WasapiEndpointInfo> listRenderEndpoints() {
        std::vector<WasapiEndpointInfo> out;
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool needUninit = (comHr == S_OK || comHr == S_FALSE);
        {
            ComPtr<IMMDeviceEnumerator> en;
            if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                           reinterpret_cast<void**>(en.put())))) {
                const std::wstring defId = defaultDeviceId(en.p);
                ComPtr<IMMDeviceCollection> col;
                if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, col.put()))) {
                    UINT count = 0;
                    if (SUCCEEDED(col->GetCount(&count))) {
                        for (UINT i = 0; i < count; ++i) {
                            ComPtr<IMMDevice> dev;
                            if (FAILED(col->Item(i, dev.put())) || !dev) continue;
                            WasapiEndpointInfo info;
                            LPWSTR id = nullptr;
                            if (SUCCEEDED(dev->GetId(&id)) && id) {
                                info.id = id;
                                CoTaskMemFree(id);
                            }
                            if (info.id.empty()) continue;
                            info.idUtf8 = wideToUtf8(info.id.c_str());
                            info.isDefault = (!defId.empty() && info.id == defId);
                            ComPtr<IPropertyStore> props;
                            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.put()))) {
                                PROPVARIANT pv;
                                PropVariantInit(&pv);
                                if (SUCCEEDED(props->GetValue(kPKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) {
                                    info.name = wideToUtf8(pv.pwszVal);
                                }
                                PropVariantClear(&pv);
                                // Bluetooth felismerés az enumerátor neve alapján
                                if (SUCCEEDED(props->GetValue(kPKEY_Device_EnumeratorName, &pv)) && pv.vt == VT_LPWSTR) {
                                    info.isBluetooth = isBtEnumeratorName(pv.pwszVal);
                                }
                                PropVariantClear(&pv);
                            }
                            if (info.name.empty()) info.name = info.idUtf8;
                            info.isVirtual = livebridge::isVirtualCableName(info.name);
                            out.push_back(std::move(info));
                        }
                    }
                }
            }
        }
        if (needUninit) CoUninitialize();
        return out;
    }

    /** Egy végpont párosítási adatai (név, adapter, tároló); a COM-ot a hívó inicializálja. */
    static EndpointKeyInfo endpointKeys(IMMDevice* dev) {
        EndpointKeyInfo k;
        if (!dev) return k;
        LPWSTR id = nullptr;
        if (SUCCEEDED(dev->GetId(&id)) && id) {
            k.id = id;
            CoTaskMemFree(id);
        }
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.put()))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(props->GetValue(kPKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) k.name = wideToUtf8(pv.pwszVal);
            PropVariantClear(&pv);
            if (SUCCEEDED(props->GetValue(kPKEY_DeviceInterface_FriendlyName, &pv)) && pv.vt == VT_LPWSTR)
                k.iface = wideToUtf8(pv.pwszVal);
            PropVariantClear(&pv);
            if (SUCCEEDED(props->GetValue(kPKEY_Device_ContainerId, &pv)) && pv.vt == VT_CLSID && pv.puuid) {
                wchar_t buf[64] = {};
                if (StringFromGUID2(*pv.puuid, buf, 64) > 0) k.container = wideToUtf8(buf);
            }
            PropVariantClear(&pv);
        }
        return k;
    }

    /** Egy lejátszó- vagy rögzítőeszköz párosítási adatai azonosító alapján (üres, ha nincs ilyen eszköz). */
    static EndpointKeyInfo endpointKeysById(const std::wstring& id) {
        EndpointKeyInfo k;
        if (id.empty()) return k;
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IMMDeviceEnumerator> en;
            ComPtr<IMMDevice> dev;
            if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                           reinterpret_cast<void**>(en.put()))) &&
                SUCCEEDED(en->GetDevice(id.c_str(), dev.put())) && dev)
                k = endpointKeys(dev.p);
        }
        if (comHr == S_OK || comHr == S_FALSE) CoUninitialize();
        return k;
    }

    /** Az aktív rögzítőeszközök (mikrofonok, a virtuális kábelek rögzítő oldala) párosítási adatai. */
    static std::vector<EndpointKeyInfo> listCaptureEndpoints() {
        std::vector<EndpointKeyInfo> out;
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IMMDeviceEnumerator> en;
            ComPtr<IMMDeviceCollection> col;
            UINT count = 0;
            if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                           reinterpret_cast<void**>(en.put()))) &&
                SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, col.put())) && SUCCEEDED(col->GetCount(&count))) {
                for (UINT i = 0; i < count; ++i) {
                    ComPtr<IMMDevice> dev;
                    if (FAILED(col->Item(i, dev.put())) || !dev) continue;
                    EndpointKeyInfo k = endpointKeys(dev.p);
                    if (!k.id.empty()) out.push_back(std::move(k));
                }
            }
        }
        if (comHr == S_OK || comHr == S_FALSE) CoUninitialize();
        return out;
    }

    /**
     * Kizárólagosan foglalja-e egy másik program ezt a lejátszóeszközt (pl. a TIDAL „Exclusive Mode”-ja a kábelt):
     * ilyenkor a megosztott loopback nyitása AUDCLNT_E_DEVICE_IN_USE hibát ad. A próba nem indít hangfolyamot.
     */
    static bool renderEndpointHeldExclusively(const std::wstring& id) {
        if (id.empty()) return false;
        bool held = false;
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IMMDeviceEnumerator> en;
            ComPtr<IMMDevice> dev;
            ComPtr<IAudioClient> client;
            WAVEFORMATEX* wf = nullptr;
            if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                           reinterpret_cast<void**>(en.put()))) &&
                SUCCEEDED(en->GetDevice(id.c_str(), dev.put())) && dev &&
                SUCCEEDED(dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put())))) {
                if (SUCCEEDED(client->GetMixFormat(&wf)) && wf) {
                    const HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, wf, nullptr);
                    held = (hr == AUDCLNT_E_DEVICE_IN_USE);
                    CoTaskMemFree(wf);
                } else {
                    held = false;
                }
            }
        }
        if (comHr == S_OK || comHr == S_FALSE) CoUninitialize();
        return held;
    }

    /** Kizárólagos rögzítési formátum (a mix formátum csatornáival): 32 bit float, 32 / 24-in-32 bit egész, 16 bit. */
    static WAVEFORMATEXTENSIBLE exclusiveCaptureFormat(uint32_t rate, WORD channels, DWORD mask, int variant) {
        static const WORD kBits[] = { 32, 32, 32, 16 };
        static const WORD kValid[] = { 32, 32, 24, 16 };
        WAVEFORMATEXTENSIBLE wf{};
        wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wf.Format.nChannels = channels;
        wf.Format.nSamplesPerSec = rate;
        wf.Format.wBitsPerSample = kBits[variant];
        wf.Format.nBlockAlign = static_cast<WORD>(channels * kBits[variant] / 8);
        wf.Format.nAvgBytesPerSec = rate * wf.Format.nBlockAlign;
        wf.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        wf.Samples.wValidBitsPerSample = kValid[variant];
        wf.dwChannelMask = mask;
        wf.SubFormat = variant == 0 ? kSubtypeFloat : kSubtypePcm;
        return wf;
    }
    static constexpr int kExclusiveVariants = 4;

    /**
     * A rögzítőeszköz kizárólagos módban elfogadott rátái (bármely gyakori mintaformátummal). Ha a kábel a lejátszó
     * oldal kizárólagos folyamának rátájára áll, ez egyetlen érték: a forrás rátája.
     */
    static std::vector<uint32_t> exclusiveCaptureRates(const std::wstring& id) {
        static const uint32_t kRates[] = { 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };
        std::vector<uint32_t> res;
        if (id.empty()) return res;
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IMMDeviceEnumerator> en;
            ComPtr<IMMDevice> dev;
            ComPtr<IAudioClient> client;
            WAVEFORMATEX* mix = nullptr;
            if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                           reinterpret_cast<void**>(en.put()))) &&
                SUCCEEDED(en->GetDevice(id.c_str(), dev.put())) && dev &&
                SUCCEEDED(dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put()))) &&
                SUCCEEDED(client->GetMixFormat(&mix)) && mix) {
                const WORD ch = mix->nChannels;
                DWORD mask = 0;
                if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22)
                    mask = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask;
                CoTaskMemFree(mix);
                for (uint32_t r : kRates) {
                    for (int v = 0; v < kExclusiveVariants; ++v) {
                        WAVEFORMATEXTENSIBLE wf = exclusiveCaptureFormat(r, ch, mask, v);
                        if (client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, reinterpret_cast<const WAVEFORMATEX*>(&wf),
                                                      nullptr) == S_OK) {
                            res.push_back(r);
                            break;
                        }
                    }
                }
            }
        }
        if (comHr == S_OK || comHr == S_FALSE) CoUninitialize();
        return res;
    }

    const Ring& ring() const { return ring_; }
    uint32_t sampleRate() const { return sampleRate_.load(); }
    bool active() const { return active_.load(); }

    std::string deviceName() const {
        std::lock_guard<std::mutex> lk(nameMutex_);
        return deviceName_;
    }
    /** A mostani lejátszóeszköz WASAPI-azonosítója (üres, ha még nincs eszköz). */
    std::wstring deviceId() const {
        std::lock_guard<std::mutex> lk(nameMutex_);
        return deviceId_;
    }

private:
    std::wstring currentTargetId() const {
        std::lock_guard<std::mutex> lk(targetMutex_);
        return targetDeviceId_;
    }
    CaptureConfig currentConfig() const {
        std::lock_guard<std::mutex> lk(targetMutex_);
        return config_;
    }

    /**
     * Kizárólagos rögzítés megnyitása rate-en (eseményjelzés nélkül, 10 ms-os lekérdezéshez elég, ~100 ms-os pufferrel).
     * Sikernél a client a nyitott klienst tartja, fmt a formátum bájtjait.
     */
    static bool openExclusiveCapture(IMMDevice* dev, ComPtr<IAudioClient>& client, uint32_t rate, WORD channels, DWORD mask,
                                     std::vector<uint8_t>& fmt) {
        for (int v = 0; v < kExclusiveVariants; ++v) {
            WAVEFORMATEXTENSIBLE wf = exclusiveCaptureFormat(rate, channels, mask, v);
            REFERENCE_TIME buffer = 1000000;   // 100 ms
            for (int attempt = 0; attempt < 3; ++attempt) {
                client.reset();
                if (FAILED(dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put()))))
                    return false;
                if (client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, reinterpret_cast<const WAVEFORMATEX*>(&wf), nullptr) != S_OK)
                    break;
                REFERENCE_TIME def = 0, minimum = 0;
                if (FAILED(client->GetDevicePeriod(&def, &minimum)) || def <= 0) def = 100000;
                const HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, 0, std::max(buffer, def), def,
                                                      reinterpret_cast<const WAVEFORMATEX*>(&wf), nullptr);
                if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                    UINT32 frames = 0;
                    if (FAILED(client->GetBufferSize(&frames)) || frames == 0) break;
                    buffer = static_cast<REFERENCE_TIME>(10000000.0 * frames / rate + 0.5);
                    continue;
                }
                if (SUCCEEDED(hr)) {
                    const auto* p = reinterpret_cast<const uint8_t*>(&wf);
                    fmt.assign(p, p + sizeof(WAVEFORMATEXTENSIBLE));
                    return true;
                }
                break;
            }
        }
        client.reset();
        return false;
    }

    void dispatchFrames(const float* lr, size_t frames, uint32_t rate) {
        FrameCallback cb;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            cb = frameCb_;
        }
        if (cb && frames > 0) cb(lr, frames, rate);
    }

    void threadMain() {
        // Őrszem (beépített hibajelentés): a szál a rögzítés ciklusában 10 ms-onként, az újrapróbálkozás szünetében
        // 100 ms-onként jelez; a regisztráció a szál élettartamára szól (leállítás után nem figyelt)
        aq::wd::Heartbeat hb(hbName_.c_str());
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        while (running_) {
            hb.beat("loopback: open");
            if (!captureSession(hb)) {
                active_ = false;
                // Hiba vagy eszközváltás: rövid szünet, majd újrapróbálkozás
                for (int i = 0; i < 10 && running_; ++i) {
                    hb.beat("loopback: retry");
                    Sleep(100);
                }
            }
        }
        active_ = false;
        CoUninitialize();
    }

    static std::wstring defaultDeviceId(IMMDeviceEnumerator* en) {
        ComPtr<IMMDevice> dev;
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) return {};
        LPWSTR id = nullptr;
        std::wstring out;
        if (SUCCEEDED(dev->GetId(&id)) && id) {
            out = id;
            CoTaskMemFree(id);
        }
        return out;
    }

    /** Egy rögzítési munkamenet; false-szal tér vissza, ha újra kell indítani. */
    bool captureSession(aq::wd::Heartbeat& hb) {
        ComPtr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator,
                                    reinterpret_cast<void**>(en.put())))) {
            return false;
        }
        ComPtr<IMMDevice> dev;
        const std::wstring wantTarget = currentTargetId();
        const CaptureConfig cfg = currentConfig();
        if (!wantTarget.empty()) {
            if (FAILED(en->GetDevice(wantTarget.c_str(), dev.put()))) return false;
        } else {
            if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, dev.put()))) return false;
        }

        std::wstring devId;
        {
            LPWSTR id = nullptr;
            if (SUCCEEDED(dev->GetId(&id)) && id) { devId = id; CoTaskMemFree(id); }
        }
        {
            ComPtr<IPropertyStore> props;
            std::string name = aq_i18n::tr(aq_i18n::Msg::device_unknown);
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.put()))) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(props->GetValue(kPKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) {
                    name = wideToUtf8(pv.pwszVal);
                }
                PropVariantClear(&pv);
            }
            std::lock_guard<std::mutex> lk(nameMutex_);
            if (deviceName_ != name) std::cout << "[Loopback] Lejátszóeszköz: " << name << "\n";
            deviceName_ = name;
            deviceId_ = devId;
        }

        ComPtr<IAudioClient> client;
        if (FAILED(dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put())))) {
            return false;
        }
        std::vector<uint8_t> fmtBytes;
        WORD mixChannels = 0;
        DWORD mixMask = 0;
        {
            WAVEFORMATEX* mix = nullptr;
            if (FAILED(client->GetMixFormat(&mix)) || !mix) return false;
            const size_t extra = mix->wFormatTag == WAVE_FORMAT_PCM ? 0 : mix->cbSize;
            const auto* p = reinterpret_cast<const uint8_t*>(mix);
            fmtBytes.assign(p, p + sizeof(WAVEFORMATEX) + std::min<size_t>(extra, 64));
            mixChannels = mix->nChannels;
            if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22)
                mixMask = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask;
            CoTaskMemFree(mix);
        }

        // Rögzítőeszköz kizárólagos módban (a forrás saját rátáján, a Windows keverője nélkül); ha nem megy, megosztottan
        bool exclusive = false;
        if (cfg.captureEndpoint && cfg.exclusiveRate >= 8000) {
            std::vector<uint8_t> ex;
            exclusive = openExclusiveCapture(dev.p, client, cfg.exclusiveRate, mixChannels, mixMask, ex);
            if (exclusive) {
                fmtBytes = std::move(ex);
            } else if (FAILED(dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.put())))) {
                return false;
            }
        }
        HRESULT hr = S_OK;
        if (!exclusive) {
            const REFERENCE_TIME bufferDuration = 2000000; // 200 ms
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, cfg.captureEndpoint ? 0 : AUDCLNT_STREAMFLAGS_LOOPBACK,
                                    bufferDuration, 0, reinterpret_cast<const WAVEFORMATEX*>(fmtBytes.data()), nullptr);
            if (FAILED(hr)) return false;
        }
        exclusiveOn_ = exclusive;
        const WAVEFORMATEX* wf = reinterpret_cast<const WAVEFORMATEX*>(fmtBytes.data());

        enum class Fmt { F32, I16, I24, I32, Unknown } fmt = Fmt::Unknown;
        const WORD channels = wf->nChannels;
        const WORD bits = wf->wBitsPerSample;
        const DWORD rate = wf->nSamplesPerSec;
        bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        bool isPcm = wf->wFormatTag == WAVE_FORMAT_PCM;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
            isFloat = std::memcmp(&ext->SubFormat, &kSubtypeFloat, sizeof(GUID)) == 0;
            isPcm = std::memcmp(&ext->SubFormat, &kSubtypePcm, sizeof(GUID)) == 0;
        }
        if (isFloat && bits == 32) fmt = Fmt::F32;
        else if (isPcm && bits == 16) fmt = Fmt::I16;
        else if (isPcm && bits == 24) fmt = Fmt::I24;
        else if (isPcm && bits == 32) fmt = Fmt::I32;
        const UINT32 blockAlign = wf->nBlockAlign;
        if (fmt == Fmt::Unknown || channels == 0) {
            std::cerr << "[Loopback] Nem támogatott keverési formátum.\n";
            return false;
        }

        ComPtr<IAudioCaptureClient> capture;
        if (FAILED(client->GetService(kIID_IAudioCaptureClient, reinterpret_cast<void**>(capture.put())))) return false;
        if (FAILED(client->Start())) return false;

        sampleRate_ = rate;
        active_ = true;

        std::vector<float> lr;
        auto lastData = std::chrono::steady_clock::now();
        auto lastDeviceCheck = lastData;
        auto lastSound = lastData;   // utoljára hallható minta: tartós csendben ritkább lekérdezés (kevesebb ébredés)

        while (running_) {
            hb.beat("loopback: capture");
            Sleep(slowPollNow(exclusive, std::chrono::steady_clock::now() - lastSound) ? kSlowPollMs : 10);

            UINT32 packet = 0;
            hr = capture->GetNextPacketSize(&packet);
            if (FAILED(hr)) break; // pl. AUDCLNT_E_DEVICE_INVALIDATED

            bool gotData = false;
            while (packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(hr)) break;

                lr.resize(static_cast<size_t>(frames) * 2);
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                    std::fill(lr.begin(), lr.end(), 0.0f);
                } else {
                    for (UINT32 i = 0; i < frames; ++i) {
                        const BYTE* frame = data + static_cast<size_t>(i) * blockAlign;
                        const float l = sampleAt(frame, 0, fmt);
                        const float r = channels > 1 ? sampleAt(frame, 1, fmt) : l;
                        lr[2 * i] = l;
                        lr[2 * i + 1] = r;
                    }
                    if (hasSound(lr.data(), lr.size())) lastSound = std::chrono::steady_clock::now();
                }
                ring_.writeInterleaved(lr.data(), frames);
                dispatchFrames(lr.data(), frames, rate);
                capture->ReleaseBuffer(frames);
                gotData = true;

                hr = capture->GetNextPacketSize(&packet);
                if (FAILED(hr)) break;
            }
            if (FAILED(hr)) break;

            const auto now = std::chrono::steady_clock::now();
            if (gotData) {
                lastData = now;
            } else if (now - lastData > std::chrono::milliseconds(50)) {
                // Nincs lejátszás: a WASAPI nem ad csomagot -> csendet írunk, hogy a kijelző lecsengjen és a híd órajele haladjon
                const auto gap = std::chrono::duration_cast<std::chrono::microseconds>(now - lastData).count();
                const uint32_t frames = static_cast<uint32_t>(std::min<long long>(gap * rate / 1000000LL, 8192));
                if (frames > 0) {
                    lr.assign(static_cast<size_t>(frames) * 2, 0.0f);
                    ring_.writeInterleaved(lr.data(), frames);
                    dispatchFrames(lr.data(), frames, rate);
                    lastData = now;
                }
            }

            if (now - lastDeviceCheck > std::chrono::seconds(1)) {
                lastDeviceCheck = now;
                const std::wstring curTarget = currentTargetId();
                if (curTarget != wantTarget || currentConfig() != cfg) {
                    std::cout << "[Loopback] A rögzítési céleszköz megváltozott, újracsatlakozás...\n";
                    break;
                }
                if (wantTarget.empty() && defaultDeviceId(en.p) != devId) {
                    std::cout << "[Loopback] Az alapértelmezett lejátszóeszköz megváltozott, újracsatlakozás...\n";
                    break;
                }
            }
        }

        client->Stop();
        active_ = false;
        exclusiveOn_ = false;
        return false;
    }

    template <class F>
    static float sampleAt(const BYTE* frame, int ch, F fmt) {
        using E = decltype(fmt);
        switch (fmt) {
            case E::F32: { float v; std::memcpy(&v, frame + ch * 4, 4); return v; }
            case E::I16: { int16_t v; std::memcpy(&v, frame + ch * 2, 2); return v / 32768.0f; }
            case E::I24: {
                const BYTE* p = frame + ch * 3;
                int32_t v = (static_cast<int32_t>(p[0]) << 8) | (static_cast<int32_t>(p[1]) << 16) | (static_cast<int32_t>(p[2]) << 24);
                return static_cast<float>(v / 2147483648.0);
            }
            case E::I32: { int32_t v; std::memcpy(&v, frame + ch * 4, 4); return static_cast<float>(v / 2147483648.0); }
            default: return 0.0f;
        }
    }

    Ring ring_;
    std::string hbName_;
    std::atomic<bool> running_{false};
    std::atomic<bool> active_{false};
    std::atomic<uint32_t> sampleRate_{48000};
    mutable std::mutex nameMutex_;
    std::string deviceName_;
    std::wstring deviceId_;
    mutable std::mutex targetMutex_;
    std::wstring targetDeviceId_;
    CaptureConfig config_;
    std::atomic<bool> exclusiveOn_{false};
    mutable std::mutex cbMutex_;
    FrameCallback frameCb_;
    std::thread thread_;
};

} // namespace ee_analyzer::win
