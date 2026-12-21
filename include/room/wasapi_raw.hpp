#pragma once
/**
 * @file wasapi_raw.hpp
 * @brief WASAPI nyers (RAW) felvételi mód és a mikrofon hangjavításainak felmérése (Windows, S3).
 *
 * - `rawSupportReported`: mit jelent be az eszköz (PKEY_Devices_AudioDevice_RawProcessingSupported). Csak tájékoztat; a
 *   tényleges állapotot a `requestRawMode` + `Initialize` eredménye adja.
 * - `requestRawMode`: IAudioClient2::SetClientProperties(AudioCategory_Other, AUDCLNT_STREAMOPTIONS_RAW). Az
 *   IAudioClient::Initialize ELŐTT kell hívni (Microsoft Learn: IAudioClient2::SetClientProperties).
 * - `captureFxInfo`: a felvevőeszköz FxProperties kulcsa a Registryben (csak olvas): ki vannak-e kapcsolva a Windows
 *   hangjavításai (PKEY_AudioEndpoint_Disable_SysFx), és milyen APO-osztályok vannak rajta.
 *
 * A RAW mód a Microsoft leírása szerint a ki nem kapcsolható (always-on) eszköz- és illesztőprogram-feldolgozást nem
 * kerüli meg: a „nyers” itt csak azt jelenti, hogy a Windows hangfeldolgozó (APO) lánca kimarad.
 *
 * Forrás: Microsoft Learn – Core Audio APIs: IAudioClient2::SetClientProperties, AudioClientProperties,
 * AUDCLNT_STREAMOPTIONS; Audio Signal Processing Modes (raw mode); PKEY_AudioEndpoint_Disable_SysFx.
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

#include <cstdint>
#include <string>
#include <vector>

namespace aqulify::room::wasapi_raw {

// GUID-ok és kulcsok közvetlenül (MinGW és MSVC alatt egyformán fordul; a többi a mic_capture_wasapi.hpp-ban van)
static const IID kIID_IAudioClient2 = {0x726778CD, 0xF60A, 0x4EDA, {0x82, 0xDE, 0xE4, 0x76, 0x10, 0xCD, 0x78, 0xAA}};
static const PROPERTYKEY kPKEY_RawProcessingSupported = {
    {0x8943B373, 0x388C, 0x4395, {0xB5, 0x57, 0xBC, 0x6D, 0xBA, 0xFF, 0xAF, 0xDB}}, 2};

// A Windows 8.1-es (Options mezős) AudioClientProperties: 4 × 32 bit
static_assert(sizeof(AudioClientProperties) == 16, "AudioClientProperties (Windows 8.1+, Options mezővel)");
static_assert(static_cast<int>(AUDCLNT_STREAMOPTIONS_RAW) == 1, "AUDCLNT_STREAMOPTIONS_RAW");
static_assert(static_cast<int32_t>(AUDCLNT_E_RAW_MODE_UNSUPPORTED) == static_cast<int32_t>(0x88890027),
              "AUDCLNT_E_RAW_MODE_UNSUPPORTED");

enum class Reported { Yes, No, Unknown };

inline const char* reportedName(Reported r) {
    return r == Reported::Yes ? "igen" : r == Reported::No ? "nem" : "ismeretlen";
}

/** Mit jelent be az eszköz a RAW-támogatásról (ha a tulajdonság nincs meg vagy nem olvasható: Unknown). */
inline Reported rawSupportReported(IMMDevice* dev) {
    if (!dev) return Reported::Unknown;
    IPropertyStore* props = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props)) || !props) return Reported::Unknown;
    Reported out = Reported::Unknown;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    if (SUCCEEDED(props->GetValue(kPKEY_RawProcessingSupported, &pv))) {
        if (pv.vt == VT_BOOL) out = pv.boolVal ? Reported::Yes : Reported::No;
    }
    PropVariantClear(&pv);
    props->Release();
    return out;
}

/**
 * RAW mód kérése egy még nem inicializált kliensen. S_OK: a kérés elfogadva (a tényleges eredményt az Initialize
 * adja). Ha a kliensnek nincs IAudioClient2-je, E_NOINTERFACE.
 */
inline HRESULT requestRawMode(IAudioClient* client) {
    if (!client) return E_POINTER;
    IAudioClient2* c2 = nullptr;
    HRESULT hr = client->QueryInterface(kIID_IAudioClient2, reinterpret_cast<void**>(&c2));
    if (FAILED(hr) || !c2) return FAILED(hr) ? hr : E_NOINTERFACE;
    AudioClientProperties p{};
    p.cbSize = sizeof(p);
    p.bIsOffload = FALSE;
    p.eCategory = AudioCategory_Other;
    p.Options = AUDCLNT_STREAMOPTIONS_RAW;
    hr = c2->SetClientProperties(&p);
    c2->Release();
    return hr;
}

/** A felvevőeszköz hangjavításainak állapota a Registry szerint. */
struct CaptureFx {
    bool keyReadable = false;     // olvasható-e az FxProperties kulcs
    bool keyMissing = false;      // nincs FxProperties kulcs (nincs effektus-beállítás)
    int disableSysFx = -1;        // -1: nincs érték; 0: a hangjavítások engedélyezve; más: kikapcsolva
    std::vector<std::string> apoClasses;   // a láncban lévő APO-osztályok nevei (UTF-8), ha olvashatók
};

inline std::string utf8Of(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

/**
 * A WASAPI-azonosítóból ("{0.0.1.00000000}.{guid}") a felvevőeszköz FxProperties kulcsa (csak olvas). A láncot a
 * lejátszóoldali `apo_detect.hpp` kulcslistája szerint olvassa (LFX/GFX/SFX/MFX/EFX és a Composite változatok).
 */
inline CaptureFx captureFxInfo(const std::wstring& deviceId) {
    CaptureFx out;
    const size_t dot = deviceId.rfind(L"}.{");
    if (dot == std::wstring::npos) return out;
    const std::wstring key = deviceId.substr(dot + 2);
    if (key.size() != 38 || key.front() != L'{' || key.back() != L'}') return out;
    const std::wstring path =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture\\" + key + L"\\FxProperties";
    HKEY fx = nullptr;
    const LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &fx);
    if (rc == ERROR_FILE_NOT_FOUND) { out.keyMissing = true; return out; }
    if (rc != ERROR_SUCCESS) return out;
    out.keyReadable = true;
    DWORD v = 0, sz = sizeof(v);
    if (RegQueryValueExW(fx, L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5", nullptr, nullptr, reinterpret_cast<BYTE*>(&v),
                         &sz) == ERROR_SUCCESS)
        out.disableSysFx = static_cast<int>(v);
    static const wchar_t* kFxKeys[] = {
        L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},1",  L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},2",
        L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5",  L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},6",
        L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},7",  L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},13",
        L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},14", L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},15"};
    auto addClsid = [&](const std::wstring& clsid) {
        if (clsid.size() != 38 || clsid.front() != L'{' || clsid.back() != L'}') return;
        wchar_t buf[512] = {};
        DWORD size = sizeof(buf);
        const std::wstring sub = L"SOFTWARE\\Classes\\CLSID\\" + clsid;
        std::string name;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, sub.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
            name = utf8Of(buf);
        if (name.empty()) name = utf8Of(clsid);
        for (const auto& e : out.apoClasses)
            if (e == name) return;
        out.apoClasses.push_back(name);
    };
    for (const wchar_t* k : kFxKeys) {
        DWORD type = 0, size = 0;
        if (RegQueryValueExW(fx, k, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || size == 0) continue;
        std::vector<wchar_t> data(size / sizeof(wchar_t) + 2, L'\0');
        if (RegQueryValueExW(fx, k, nullptr, &type, reinterpret_cast<BYTE*>(data.data()), &size) != ERROR_SUCCESS)
            continue;
        if (type == REG_SZ) {
            addClsid(data.data());
        } else if (type == REG_MULTI_SZ) {
            for (const wchar_t* p = data.data(); *p; p += wcslen(p) + 1) addClsid(p);
        }
    }
    RegCloseKey(fx);
    return out;
}

} // namespace aqulify::room::wasapi_raw
