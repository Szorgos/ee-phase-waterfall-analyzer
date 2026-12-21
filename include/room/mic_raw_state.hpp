#pragma once
/**
 * @file mic_raw_state.hpp
 * @brief A mikrofon nyers (RAW) felvételi módjának és hangjavításainak állapota – platformfüggetlen (S3 / L1).
 *
 * A Windows-felvevő (`mic_capture_wasapi.hpp`) a mérés mikrofonját RAW módban kéri: így a Windows és a gyártó
 * hangfeldolgozó (APO) lánca – automatikus erősítés, zajcsökkentés, zajkapu, visszhangszűrés, és ha fent van, az
 * Equalizer APO is – kimarad. A ki nem kapcsolható (always-on) eszköz- és illesztőprogram-feldolgozás a Microsoft
 * leírása szerint ettől még működhet, ezért az állapot neve „nyers mód”, nem „feldolgozás nélküli”.
 *
 * Itt csak a döntések vannak (Windows-fejléc nélkül), hogy a `test_room` Linuxon is ellenőrizze őket:
 *  - `rawFallbackNeeded`: RAW-val bukott Initialize után érdemes-e RAW nélkül újra próbálni;
 *  - `classifyCaptureFx`: a Registryből olvasott FxProperties alapján be vannak-e kapcsolva a hangjavítások;
 *  - `formatMicRawLog`: a naplósor RAW-része.
 * Más platformon (Linux, macOS) és a telefonos mikrofonnál az állapot `NotApplicable`.
 */
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "../apo_names.hpp"
#include "wasapi_errors.hpp"

namespace aqulify::room {

namespace wasapi_hr {
constexpr int32_t kRawModeUnsupported = hr(0x88890027u);   // AUDCLNT_E_RAW_MODE_UNSUPPORTED
constexpr int32_t kInvalidArg = hr(0x80070057u);           // E_INVALIDARG
constexpr int32_t kNoInterface = hr(0x80004002u);          // E_NOINTERFACE (nincs IAudioClient2: Windows 8 előtt)
} // namespace wasapi_hr

/** A RAW mód tényleges állapota egy indítás után. */
enum class MicRawState {
    NotApplicable,   // nem Windows, telefonos mikrofon, kimenet monitorja (loopback), vagy nem jutott el idáig
    Active,          // a RAW-kérés és az Initialize is sikerült: a Windows hangfeldolgozó lánca kimarad
    Unsupported,     // az eszköz (vagy a Windows) a RAW-kérést elutasította; a felvétel a mai módon megy
    Failed           // a RAW-kérést elfogadta, de RAW-val az Initialize bukott; formátum- vagy illesztőhibánál a felvétel
                     // RAW nélkül, újranyitva megy (rawFallbackNeeded), máskor a mai hibaút fut
};

/** A mikrofon hangjavításai a Registry szerint (csak akkor számít, ha a RAW nem él). */
enum class MicFx { Unknown, On, Off };

/** Mit jelent be az eszköz a RAW-ról (PKEY_Devices_AudioDevice_RawProcessingSupported); csak tájékoztató. */
enum class RawReported { Unknown, Yes, No };

inline const char* micRawStateName(MicRawState s) {
    switch (s) {
        case MicRawState::Active: return "active";
        case MicRawState::Unsupported: return "unsupported";
        case MicRawState::Failed: return "failed";
        default: return "n/a";
    }
}
inline const char* micFxName(MicFx f) { return f == MicFx::On ? "on" : f == MicFx::Off ? "off" : "unknown"; }
inline const char* rawReportedName(RawReported r) {
    return r == RawReported::Yes ? "igen" : r == RawReported::No ? "nem" : "?";
}

/** A felvevőeszköz FxProperties kulcsa, ahogy a Registryből kiolvasható (a Windows-oldal tölti ki). */
struct CaptureFxRegistry {
    bool keyMissing = false;    // nincs FxProperties kulcs: az eszközön nincs effektus-beállítás
    bool keyReadable = false;   // a kulcs megnyitható volt
    int disableSysFx = -1;      // PKEY_AudioEndpoint_Disable_SysFx: -1 nincs érték; 0 engedélyezve; > 0 kikapcsolva
    std::vector<std::string> apoClasses;   // a lánc APO-osztályainak neve (UTF-8; ha nem olvasható, a CLSID)
};

struct MicFxResult {
    MicFx fx = MicFx::Unknown;
    bool eqApo = false;    // az Equalizer APO a mikrofon láncában van, és a hangjavítások nincsenek kikapcsolva
    int vendorApos = 0;    // gyártói APO-k száma a láncban
};

/**
 * A hangjavítások állapota:
 *  - nincs FxProperties kulcs → Off (nincs mit feldolgozni);
 *  - a kulcs nem olvasható → Unknown (téves riasztás helyett);
 *  - Disable_SysFx > 0 → Off (a Windows a teljes APO-láncot kikapcsolta, az Equalizer APO-t is);
 *  - gyártói APO vagy Equalizer APO a láncban → On (ha a Disable_SysFx érték hiányzik, az a Windows alapja: bekapcsolva);
 *  - üres lánc → Off;
 *  - csak a Windows rendszerszintű APO-i → Unknown (nem tudjuk, mit csinálnak ezen az eszközön).
 */
inline MicFxResult classifyCaptureFx(const CaptureFxRegistry& r) {
    MicFxResult out;
    if (r.keyMissing) { out.fx = MicFx::Off; return out; }
    if (!r.keyReadable) return out;
    if (r.disableSysFx > 0) { out.fx = MicFx::Off; return out; }
    for (const auto& c : r.apoClasses) {
        if (apo::isEqApoClassName(c)) out.eqApo = true;
        else if (apo::isVendorApoClassName(c)) ++out.vendorApos;
    }
    if (out.eqApo || out.vendorApos > 0) out.fx = MicFx::On;
    else if (r.apoClasses.empty()) out.fx = MicFx::Off;
    else out.fx = MicFx::Unknown;
    return out;
}

/**
 * RAW-val bukott Initialize után próbáljuk-e újra RAW nélkül (új klienssel)? Csak akkor, ha a hiba a formátumra vagy
 * az illesztőprogramra utal ("format", "backend": pl. AUDCLNT_E_RAW_MODE_UNSUPPORTED, E_INVALIDARG,
 * AUDCLNT_E_UNSUPPORTED_FORMAT). Ha az eszköz nincs meg, foglalt, vagy a Windows tiltja a mikrofont, RAW nélkül is
 * ugyanígy bukna: ilyenkor a mai hibaút fut, felesleges második megnyitás nélkül.
 */
constexpr bool rawFallbackNeeded(int32_t initHr) {
    if (initHr >= 0) return false;
    const std::string_view code = wasapiStartErrorCode(WasapiStep::Initialize, initHr);
    return code == "format" || code == "backend";
}

/** Egy indítás RAW-állapota (a felvevő tölti ki; a felület és a napló ebből dolgozik). */
struct MicRawInfo {
    MicRawState state = MicRawState::NotApplicable;
    int32_t hrRequest = 0;    // IAudioClient2 lekérése vagy SetClientProperties (Unsupported esetén a hiba)
    int32_t hrRawInit = 0;    // a RAW-val próbált Initialize hibája (Failed esetén)
    RawReported reported = RawReported::Unknown;
    MicFxResult fx;           // a Registry szerinti hangjavítások (RAW mellett is kitöltve, tájékoztatásul)
};

/**
 * A naplósor RAW-része, pl. `raw=active bejelentve=igen fx=on eqapo=igen gyartoi_apo=5`, vagy
 * `raw=unsupported(0x88890027) …`, `raw=failed(0x80070057) …`. NotApplicable-nél üres (a sor a régi marad).
 */
inline std::string formatMicRawLog(const MicRawInfo& i) {
    if (i.state == MicRawState::NotApplicable) return {};
    std::string s = std::string("raw=") + micRawStateName(i.state);
    if (i.state == MicRawState::Unsupported) s += "(" + hrHex(i.hrRequest) + ")";
    if (i.state == MicRawState::Failed) s += "(" + hrHex(i.hrRawInit) + ")";
    s += std::string(" bejelentve=") + rawReportedName(i.reported);
    s += std::string(" fx=") + micFxName(i.fx.fx);
    if (i.fx.eqApo) s += " eqapo=igen";
    if (i.fx.vendorApos > 0) s += " gyartoi_apo=" + std::to_string(i.fx.vendorApos);
    return s;
}

/**
 * S3 L3: a mic_level és a measurement_result opcionális mezői (WS-protokoll, terv 6. pont), vezető vesszővel:
 * `,"mic_raw":"active"`, vagy nem aktív nyers módnál `,"mic_raw":"unsupported","mic_fx":"on"`. NotApplicable-nél
 * (Linux, macOS, telefonos mikrofon) üres: az üzenet bitre a régi.
 */
inline std::string micRawJsonFields(const MicRawInfo& i) {
    if (i.state == MicRawState::NotApplicable) return {};
    std::string s = std::string(",\"mic_raw\":\"") + micRawStateName(i.state) + "\"";
    if (i.state != MicRawState::Active) s += std::string(",\"mic_fx\":\"") + micFxName(i.fx.fx) + "\"";
    return s;
}

} // namespace aqulify::room
