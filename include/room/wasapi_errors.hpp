#pragma once
/**
 * @file wasapi_errors.hpp
 * @brief A WASAPI-mikrofonindítás HRESULT-jainak leképezése a felület hibakódjaira, és az indítás naplósora.
 *
 * Platformfüggetlen: Windows-fejlécet nem használ, a HRESULT-okat saját állandóként tartja. Így a leképezést a
 * `test_room` Linuxon is ellenőrzi. Windowson a `mic_capture_wasapi.hpp` `static_assert`-tel veti össze az
 * állandókat a rendszer fejléceinek értékeivel.
 *
 * A hibakódok a `mic_capture.hpp` szerintiek ("no_device", "busy", "permission", "format", "backend"); a felület
 * `MIC_<kód>`-ként kapja a `measurement_error.error` mezőben.
 *
 * Forrás: Microsoft Learn – IMMDeviceEnumerator::GetDefaultAudioEndpoint / GetDevice (E_NOTFOUND),
 * IMMDevice::Activate, IAudioClient::Initialize (AUDCLNT_E_*), Audio Client error codes (audioclient.h).
 */
#include <cstdint>
#include <cstdio>
#include <string>

namespace aqulify::room {

/** HRESULT-állandók (32 bites, előjeles, mint a Windows HRESULT-ja). */
namespace wasapi_hr {
constexpr int32_t hr(uint32_t v) { return static_cast<int32_t>(v); }
constexpr int32_t kOk = 0;
constexpr int32_t kNotFound = hr(0x80070490u);                  // E_NOTFOUND = HRESULT_FROM_WIN32(ERROR_NOT_FOUND)
constexpr int32_t kAccessDenied = hr(0x80070005u);              // E_ACCESSDENIED
constexpr int32_t kDeviceInvalidated = hr(0x88890004u);         // AUDCLNT_E_DEVICE_INVALIDATED
constexpr int32_t kUnsupportedFormat = hr(0x88890008u);         // AUDCLNT_E_UNSUPPORTED_FORMAT
constexpr int32_t kDeviceInUse = hr(0x8889000Au);               // AUDCLNT_E_DEVICE_IN_USE
constexpr int32_t kExclusiveModeNotAllowed = hr(0x8889000Eu);   // AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED
} // namespace wasapi_hr

/** Az indítás lépései, sorrendben (a napló is ebben a sorrendben írja ki őket). */
enum class WasapiStep : int {
    Enumerator = 0,   // CoCreateInstance(MMDeviceEnumerator)
    GetDevice,        // GetDefaultAudioEndpoint (alapértelmezett) vagy GetDevice (azonosítóval)
    Activate,         // IMMDevice::Activate(IAudioClient)
    Initialize,       // IAudioClient::Initialize
    GetService,       // IAudioClient::GetService(IAudioCaptureClient)
    Start,            // IAudioClient::Start
    Count
};
constexpr int kWasapiStepCount = static_cast<int>(WasapiStep::Count);

inline const char* wasapiStepName(WasapiStep s) {
    switch (s) {
        case WasapiStep::Enumerator: return "Enumerator";
        case WasapiStep::GetDevice: return "GetDevice";
        case WasapiStep::Activate: return "Activate";
        case WasapiStep::Initialize: return "Initialize";
        case WasapiStep::GetService: return "GetService";
        case WasapiStep::Start: return "Start";
        default: return "?";
    }
}

/**
 * Egy sikertelen indítási lépés HRESULT-jából a felület hibakódja.
 * - E_NOTFOUND, AUDCLNT_E_DEVICE_INVALIDATED → "no_device" (nincs ilyen, kihúzták vagy épp újracsatlakozik);
 * - E_ACCESSDENIED → "permission" (a Windows adatvédelmi beállítása tiltja a mikrofont);
 * - AUDCLNT_E_DEVICE_IN_USE, AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED → "busy";
 * - AUDCLNT_E_UNSUPPORTED_FORMAT → "format";
 * - minden más → "backend" (a HRESULT a naplóban van).
 * Sikeres HRESULT-nál csak a GetDevice lépés adhat hibát (nem kapott eszközt): "no_device"; máshol "backend".
 */
constexpr const char* wasapiStartErrorCode(WasapiStep step, int32_t hr) {
    using namespace wasapi_hr;
    if (hr >= 0) return step == WasapiStep::GetDevice ? "no_device" : "backend";
    if (hr == kNotFound || hr == kDeviceInvalidated) return "no_device";
    if (hr == kAccessDenied) return "permission";
    if (hr == kDeviceInUse || hr == kExclusiveModeNotAllowed) return "busy";
    if (hr == kUnsupportedFormat) return "format";
    return "backend";
}

/**
 * K9: érdemes-e a megnyitást újrapróbálni. Az AUDCLNT_E_DEVICE_INVALIDATED az eszköz lekérése UTÁNI lépéseknél
 * (Activate … Start) azt jelenti, hogy a Windows a lekért végpontot közben érvénytelenítette (pl. a mikrofon épp
 * újracsatlakozott): friss eszközlekéréssel a megnyitás sikerülhet. Minden más hibát azonnal jelentünk.
 */
constexpr bool wasapiStartRetryable(WasapiStep step, int32_t hr) {
    return hr == wasapi_hr::kDeviceInvalidated && step >= WasapiStep::Activate;
}
/** Ennyit vár a felvevőszál a két kísérlet között. */
constexpr int kWasapiRetryWaitMs = 300;

/** Egy megnyitási kísérlet eredménye. Sikertelenül a hibás lépés és a HRESULT-ja. */
struct WasapiOpenResult {
    bool ok = false;
    bool cancelled = false;   // a hívó közben lemondott a szálról (időtúllépés): nem hiba, nincs hibakód
    WasapiStep step = WasapiStep::Enumerator;
    int32_t hr = 0;
};

/**
 * K9: az eszköz megnyitása, legfeljebb egy újrapróbálással. `open()` egy teljes kísérlet (az eszköz lekérésétől a
 * Start-ig); sikertelenül minden COM-objektumát elengedi, mielőtt visszatér. `beforeRetry(első eredmény)` várakozik a
 * második kísérlet előtt, és false-szal jelzi, ha közben a hívó lemondott.
 */
template <class Open, class BeforeRetry>
WasapiOpenResult openWasapiWithRetry(Open&& open, BeforeRetry&& beforeRetry) {
    WasapiOpenResult r = open();
    if (!r.ok && !r.cancelled && wasapiStartRetryable(r.step, r.hr) && beforeRetry(r)) r = open();
    return r;
}

/** HRESULT hexában, pl. "0x88890004". */
inline std::string hrHex(int32_t hr) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%08X", static_cast<unsigned>(static_cast<uint32_t>(hr)));
    return b;
}

/** Egy indítás nyoma a naplóhoz: az eszköz és a lépések HRESULT-ja (a nem elért lépés nincs kiírva). */
struct WasapiStartTrace {
    bool requestedDefault = true;   // a felület "default"-ot kért (a Windows eConsole alapértelmezettje)
    std::string deviceId;           // a feloldott végpont-azonosító (üres: nem jutott el idáig)
    std::string deviceName;         // barátságos név (üres: nem olvasható)
    bool loopback = false;          // kimeneti végpont monitorja (teszt, visszacsatolt mérés)
    bool reached[kWasapiStepCount] = {};
    int32_t hr[kWasapiStepCount] = {};

    void set(WasapiStep s, int32_t h) {
        reached[static_cast<int>(s)] = true;
        hr[static_cast<int>(s)] = h;
    }
    /** K9: újrapróbálás előtt: az eszköz lekérésétől a lépések újra indulnak (a napló csak az új kísérletet mutatja). */
    void restartFromDevice() {
        for (int i = static_cast<int>(WasapiStep::GetDevice); i < kWasapiStepCount; ++i) {
            reached[i] = false;
            hr[i] = 0;
        }
    }
    /** Az első lépés, ahová a szál még nem jutott el (a függőben lévő lépés időtúllépésnél); Count: mind megvolt. */
    WasapiStep firstPending() const {
        for (int i = 0; i < kWasapiStepCount; ++i)
            if (!reached[i]) return static_cast<WasapiStep>(i);
        return WasapiStep::Count;
    }
};

/**
 * Egysoros napló egy indításról, pl.
 * `[Mérés] Mikrofon indítása: "Mikrofon (USB Audio)" (alapértelmezett) id={0.0.1.00000000}.{…} | Enumerator=0x00000000
 * GetDevice=0x00000000 Activate=0x00000000 Initialize=0x00000000 GetService=0x00000000 Start=0x00000000 | 41 ms | ok`.
 * Időtúllépésnél a függőben lévő lépés „Activate=függőben”. `result`: "ok", vagy a hibakód.
 * `extra`: ha nem üres, a lépések után külön mezőként kerül be (S3: a RAW-állapot, `formatMicRawLog`); üresen a sor a
 * régi.
 */
inline std::string formatWasapiStartLog(const WasapiStartTrace& t, const std::string& result, long long elapsedMs,
                                        bool timedOut, const std::string& extra = std::string()) {
    std::string s = "[Mérés] Mikrofon indítása: ";
    if (!t.deviceName.empty()) s += "\"" + t.deviceName + "\" ";
    s += t.requestedDefault ? "(alapértelmezett)" : "(kiválasztott)";
    if (t.loopback) s += " (kimenet monitorja)";
    s += " id=" + (t.deviceId.empty() ? std::string("?") : t.deviceId);
    s += " |";
    const WasapiStep pending = t.firstPending();
    for (int i = 0; i < kWasapiStepCount; ++i) {
        const auto st = static_cast<WasapiStep>(i);
        if (t.reached[i]) {
            s += std::string(" ") + wasapiStepName(st) + "=" + hrHex(t.hr[i]);
        } else {
            if (timedOut && st == pending) s += std::string(" ") + wasapiStepName(st) + "=függőben";
            break;
        }
    }
    if (!extra.empty()) s += " | " + extra;
    s += " | " + std::to_string(elapsedMs) + " ms | " + result;
    return s;
}

} // namespace aqulify::room
