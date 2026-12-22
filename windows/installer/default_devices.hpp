#pragma once
/**
 * @file default_devices.hpp
 * @brief A Windows alapértelmezett hangeszközeinek megtartása a VB-CABLE telepítése közben.
 *
 * A kábel megjelenésekor a Windows magától a kábelre állítja az alapértelmezett lejátszót és felvevőt, és újraindítás
 * után sem áll vissza (mérve: Windows 11, 2026-12-22): a gép elnémulna. A telepítő ezért a gyártó telepítőjének
 * indítása előtt megjegyzi a hat értéket (lejátszó és felvevő, három szerep), utána pedig szerepenként visszaállítja
 * azt, amelyik a kábelre váltott. Amelyik nem a kábelre váltott, vagy már előtte is a kábel volt, ahhoz nem nyúl.
 *
 * Az átállításhoz ugyanaz az IPolicyConfig COM-felület kell, amelyet a motor használ (windows/engine/win_default_device.hpp);
 * nem hivatalos, ezért a sikert mindig visszaolvasás dönti el. A motor fejlécét azért nem vesszük át, mert a teljes
 * hangfelvevő és felmintavételező kódot magával hozná a telepítőbe.
 */
#include "cable_ops.hpp"

#include <mmdeviceapi.h>
#include <objbase.h>

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace aether_setup::defaultdev {

/** A hat alapértelmezett eszköz azonosítója (üres: nincs, vagy nem olvasható). Sorrend: slot(). */
constexpr size_t kSlots = 6;
using Defaults = std::array<std::wstring, kSlots>;

constexpr size_t slot(EDataFlow flow, ERole role) { return (flow == eCapture ? 3u : 0u) + static_cast<size_t>(role); }
constexpr EDataFlow slotFlow(size_t s) { return s < 3 ? eRender : eCapture; }
constexpr ERole slotRole(size_t s) { return static_cast<ERole>(s % 3); }

/** Amit a döntés egy eszközről tud. */
struct EndpointInfo {
    bool cable = false;    // az illesztőprogramja a VB-CABLE
    bool active = false;   // jelen van és használható (DEVICE_STATE_ACTIVE)
};
using Lookup = std::function<EndpointInfo(EDataFlow, const std::wstring& id)>;

/**
 * Mit kell visszaállítani (tiszta döntés): azokat a szerepeket, amelyek a kábelre váltottak, miközben előtte más, most
 * is használható eszköz volt ott. Ha a felhasználó már a telepítés előtt is a kábelt használta, az úgy marad.
 */
inline std::vector<size_t> planRestore(const Defaults& before, const Defaults& now, const Lookup& info) {
    std::vector<size_t> out;
    for (size_t s = 0; s < kSlots; ++s) {
        if (before[s].empty() || now[s].empty() || before[s] == now[s]) continue;
        if (!info(slotFlow(s), now[s]).cable) continue;
        const EndpointInfo old = info(slotFlow(s), before[s]);
        if (!old.cable && old.active) out.push_back(s);
    }
    return out;
}

/** A gép elérése; a teszt mindet kicseréli, így a valódi alapértelmezett eszközhöz nem nyúl. */
struct Ops {
    std::function<Defaults()> read;
    std::function<bool(size_t slot, const std::wstring& id)> set;
    Lookup info;
    std::function<void(DWORD ms)> sleep;
};

enum class KeepResult {
    Untouched,   // a Windows nem váltott a kábelre (vagy előtte is az volt): nem állítottunk át semmit
    Restored,    // váltott, és a korábbi eszközök ismét az alapértelmezettek (visszaolvasva)
    Failed,      // váltott, és legalább egy szerep a kábelen maradt
};

inline constexpr DWORD kStepMs = 250;
inline constexpr DWORD kQuietMs = 5000;   // ennyi ideig figyeljük, vált-e (újra) a Windows
inline constexpr DWORD kMaxMs = 15000;    // legfeljebb eddig próbálkozunk

/**
 * Figyelés és visszaállítás a gyártó telepítőjének lefutása után: a Windows a végpont megjelenésekor, a telepítőtől
 * függetlenül vált. Minden átállítás után újrakezdődik a csendes idő; a végeredményt a visszaolvasott állapot adja.
 */
inline KeepResult keepDefaults(const Defaults& before, const Ops& ops) {
    bool switched = false;
    DWORD quiet = 0;
    for (DWORD t = 0; t < kMaxMs && quiet < kQuietMs; t += kStepMs) {
        const std::vector<size_t> todo = planRestore(before, ops.read(), ops.info);
        for (const size_t s : todo) ops.set(s, before[s]);
        if (!todo.empty()) {
            switched = true;
            quiet = 0;
        }
        ops.sleep(kStepMs);
        quiet += kStepMs;
    }
    if (!planRestore(before, ops.read(), ops.info).empty()) return KeepResult::Failed;
    return switched ? KeepResult::Restored : KeepResult::Untouched;
}

/** Lefutott-e (vagy elindult-e) a gyártó telepítője: csak ilyenkor válthatott miatta a Windows. */
inline bool setupMayHaveRun(cable::Outcome o) {
    return cable::installedNow(o) || o == cable::Outcome::NotDetected || o == cable::Outcome::SetupFailed ||
           o == cable::Outcome::TimedOut;
}

// ------------------------------------------------------------------ a valódi gép

inline constexpr const wchar_t* kCaptureBase = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture";

/** Egy végpont adatai a rendszerleíró adatbázisból. Az azonosító alakja: {0.0.0.00000000}.{guid}; a kulcs neve a {guid}. */
inline EndpointInfo endpointInfoIn(HKEY root, const wchar_t* base, const std::wstring& id, REGSAM view) {
    EndpointInfo r;
    const size_t p = id.rfind(L'{');
    if (p == std::wstring::npos || id.find(L'\\', p) != std::wstring::npos) return r;
    const std::wstring key = std::wstring(base) + L"\\" + id.substr(p);
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k) == ERROR_SUCCESS) {
        DWORD state = 0, size = sizeof(state), type = 0;
        r.active = RegQueryValueExW(k, L"DeviceState", nullptr, &type, reinterpret_cast<BYTE*>(&state), &size) == ERROR_SUCCESS &&
                   type == REG_DWORD && (state & 0xF) == DEVICE_STATE_ACTIVE;
        RegCloseKey(k);
    }
    if (RegOpenKeyExW(root, (key + L"\\Properties").c_str(), 0, KEY_QUERY_VALUE | view, &k) == ERROR_SUCCESS) {
        wchar_t buf[512] = {};
        DWORD bytes = sizeof(buf) - sizeof(wchar_t), type = 0;
        r.cable = RegQueryValueExW(k, cable::kEndpointInterfaceName, nullptr, &type, reinterpret_cast<BYTE*>(buf), &bytes) ==
                      ERROR_SUCCESS &&
                  type == REG_SZ && cable::isVbCableName(buf);
        RegCloseKey(k);
    }
    return r;
}

namespace detail {

// CLSID_MMDeviceEnumerator, IID_IMMDeviceEnumerator; CLSID_PolicyConfigClient, IID_IPolicyConfig (Windows 7+)
inline constexpr CLSID kEnumClsid = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
inline constexpr IID kEnumIid = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
inline constexpr CLSID kPolicyClsid = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};
inline constexpr IID kPolicyIid = {0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}};

/** Csak a vtábla sorrendje számít: a SetDefaultEndpoint a 11. saját metódus; az előtte lévőket nem hívjuk. */
struct IPolicyConfigSetup : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE unused1() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused2() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused3() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused4() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused5() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused6() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused7() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused8() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused9() = 0;
    virtual HRESULT STDMETHODCALLTYPE unused10() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR deviceId, ERole role) = 0;
};

/** COM a hívás idejére; ha a szálon már él (akár más módban), azt használjuk, és nem zárjuk le. */
struct ComScope {
    const bool uninit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    ComScope() = default;
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    ~ComScope() { if (uninit) CoUninitialize(); }
};

} // namespace detail

inline Defaults readDefaults() {
    Defaults out;
    detail::ComScope com;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(detail::kEnumClsid, nullptr, CLSCTX_ALL, detail::kEnumIid, reinterpret_cast<void**>(&en))) || !en)
        return out;
    for (size_t s = 0; s < kSlots; ++s) {
        IMMDevice* dev = nullptr;
        if (FAILED(en->GetDefaultAudioEndpoint(slotFlow(s), slotRole(s), &dev)) || !dev) continue;
        LPWSTR id = nullptr;
        if (SUCCEEDED(dev->GetId(&id)) && id) out[s] = id;
        CoTaskMemFree(id);
        dev->Release();
    }
    en->Release();
    return out;
}

inline bool setDefault(size_t s, const std::wstring& id) {
    detail::ComScope com;
    detail::IPolicyConfigSetup* pc = nullptr;
    if (FAILED(CoCreateInstance(detail::kPolicyClsid, nullptr, CLSCTX_ALL, detail::kPolicyIid, reinterpret_cast<void**>(&pc))) || !pc)
        return false;
    const HRESULT hr = pc->SetDefaultEndpoint(id.c_str(), slotRole(s));
    pc->Release();
    return SUCCEEDED(hr);
}

inline Ops systemOps() {
    return { readDefaults, setDefault,
             [](EDataFlow flow, const std::wstring& id) {
                 return endpointInfoIn(HKEY_LOCAL_MACHINE, flow == eCapture ? kCaptureBase : cable::kRenderBase, id, KEY_WOW64_64KEY);
             },
             [](DWORD ms) { Sleep(ms); } };
}

} // namespace aether_setup::defaultdev
