#pragma once
/**
 * @file win_cable_format.hpp
 * @brief A virtuális kábel (pl. VB-Cable „CABLE Input”) Windowsos alapformátuma a rendszerhang-hídhoz.
 *
 * A „Minden hang” híd a kábelt megosztott módú loopbackkel hallgatja, a mintavételt tehát a kábel keverési formátuma
 * adja. A VB-Cable gyári formátuma 48 kHz: ilyenkor a Windows keverője a 44,1 kHz-es zenét (TIDAL, Spotify, CD-rip)
 * már az Aqulify előtt 48 kHz-re alakítja, és a felület „48 → 96”-ot mutat „44,1 → 88,2” helyett. A híd ezért
 * bekapcsoláskor a kábel formátumát 44,1 kHz-re állítja (csak a mintavétel változik: a csatornaszám, a bitmélység
 * és a típus marad), és kikapcsoláskor, kilépéskor, illetve összeomlás után a következő induláskor visszaállítja.
 *
 * Ugyanaz az IPolicyConfig felület, amellyel a 2.9.3 óta az alapértelmezett eszközt állítjuk (win_default_device.hpp).
 * Ha nem érhető el, vagy a kábel nem fogadja el a formátumot, a hívás false-szal tér vissza, és marad a Windows beállítása.
 */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "win_default_device.hpp"

namespace ee_analyzer::win {

/**
 * A kábel alapmintavétele a hídon: a streaming-zene nagy része 44,1 kHz-es (a tulajdonos döntése, 2026-11-29). A
 * felhasználó a felületen mást is választhat (AudioOptions::systemCableRate, 2026-11-30): az ilyen rátájú forrás
 * átalakítás nélkül jut át, minden mást a Windows erre alakít.
 */
constexpr uint32_t kCableRate = 44100;

/** Egy WAVEFORMATEX (a kiterjesztéssel együtt) bájtjai. */
using FormatBlob = std::vector<uint8_t>;

namespace cablefmt_detail {
constexpr size_t kHeader = 18;        // sizeof(WAVEFORMATEX), csomagolás nélkül
constexpr size_t kMaxExtra = 64;      // a WAVEFORMATEXTENSIBLE 22 bájtja bőven elfér
inline uint16_t rd16(const FormatBlob& b, size_t o) { return static_cast<uint16_t>(b[o] | (b[o + 1] << 8)); }
inline uint32_t rd32(const FormatBlob& b, size_t o) {
    return static_cast<uint32_t>(b[o]) | (static_cast<uint32_t>(b[o + 1]) << 8) | (static_cast<uint32_t>(b[o + 2]) << 16) |
           (static_cast<uint32_t>(b[o + 3]) << 24);
}
inline void wr32(FormatBlob& b, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[o + i] = static_cast<uint8_t>(v >> (8 * i));
}
} // namespace cablefmt_detail

/** A formátum mintavétele (0, ha értelmezhetetlen). */
inline uint32_t formatBlobRate(const FormatBlob& b) {
    return b.size() >= cablefmt_detail::kHeader ? cablefmt_detail::rd32(b, 4) : 0;
}

/** Ugyanaz a formátum más mintavétellel (csatornaszám, bitmélység, típus marad). Üres, ha értelmezhetetlen. */
inline FormatBlob formatWithRate(const FormatBlob& b, uint32_t rate) {
    using namespace cablefmt_detail;
    if (b.size() < kHeader || rate < 8000) return {};
    const uint16_t channels = rd16(b, 2), blockAlign = rd16(b, 12);
    if (channels == 0 || blockAlign == 0) return {};
    FormatBlob out = b;
    wr32(out, 4, rate);                                        // nSamplesPerSec
    wr32(out, 8, rate * static_cast<uint32_t>(blockAlign));    // nAvgBytesPerSec
    return out;
}

/** Hexa szöveg (az állapotfájlhoz) és vissza; hibás bemenetből üres. */
inline std::string formatBlobToHex(const FormatBlob& b) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(b.size() * 2);
    for (uint8_t x : b) {
        s += d[x >> 4];
        s += d[x & 15];
    }
    return s;
}
inline FormatBlob formatBlobFromHex(const std::string& s) {
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    FormatBlob b;
    if (s.size() % 2 || s.size() / 2 > cablefmt_detail::kHeader + cablefmt_detail::kMaxExtra) return {};
    for (size_t i = 0; i < s.size(); i += 2) {
        const int h = nib(s[i]), l = nib(s[i + 1]);
        if (h < 0 || l < 0) return {};
        b.push_back(static_cast<uint8_t>(h * 16 + l));
    }
    if (!b.empty() && b.size() < cablefmt_detail::kHeader) return {};
    return b;
}

/**
 * Az átállított kábel eredeti formátuma. saved(): a kábelt mi állítottuk át, kikapcsoláskor ezt kell visszaírni.
 * A keverési formátum lehet üres (ha a Windows nem adta meg): ilyenkor az eszközformátum megy mindkét helyre.
 */
struct CableFormatState {
    std::wstring cableId;
    FormatBlob deviceFmt, mixFmt;
    uint32_t appliedRate = 0;   // amire mi állítottuk (0: régi állapotfájl, akkor kCableRate)
    bool saved() const { return !cableId.empty() && !deviceFmt.empty(); }
    uint32_t ourRate() const { return appliedRate ? appliedRate : kCableRate; }
};

/** Teendő a kábel formátumával. */
struct CableFormatAction {
    bool set = false;             // írjuk a kábelre ezt: deviceFmt / mixFmt
    FormatBlob deviceFmt, mixFmt;
    bool stateChanged = false;    // a megőrzendő állapot változott (fájlba írás)
};

/**
 * Bekapcsolt híd: a kábel legyen rate mintavételű. Az eredeti formátumot csak akkor jegyezzük meg, ha még nincs
 * megjegyzett (összeomlás után a fájlból jön: a mostani formátum ilyenkor már a miénk, azt nem szabad eredetinek venni).
 * Ha a kábel már eleve rate-en áll, nem nyúlunk hozzá, és nincs mit visszaállítani. Ha a felhasználó más rátát
 * választ, az eredeti formátum marad megjegyezve, csak az általunk beállított ráta (appliedRate) változik.
 */
inline CableFormatAction planCableEngage(CableFormatState& st, const std::wstring& cableId, const FormatBlob& curDevice,
                                         const FormatBlob& curMix, uint32_t rate) {
    CableFormatAction a;
    if (cableId.empty() || formatBlobRate(curDevice) == 0) return a;
    if (formatBlobRate(curDevice) == rate && (curMix.empty() || formatBlobRate(curMix) == rate)) {
        // Mi állítottuk át korábban erre (pl. összeomlás után): a visszaállításhoz a ráta legyen pontos
        if (st.saved() && st.cableId == cableId && st.ourRate() != rate) {
            st.appliedRate = rate;
            a.stateChanged = true;
        }
        return a;
    }
    if (!st.saved() || st.cableId != cableId) {
        st.cableId = cableId;
        st.deviceFmt = curDevice;
        st.mixFmt = curMix;
        a.stateChanged = true;
    }
    if (st.appliedRate != rate) {
        st.appliedRate = rate;
        a.stateChanged = true;
    }
    a.deviceFmt = formatWithRate(curDevice, rate);
    a.mixFmt = curMix.empty() ? FormatBlob{} : formatWithRate(curMix, rate);
    a.set = !a.deviceFmt.empty();
    return a;
}

/**
 * Kikapcsolt híd: az eredeti formátum vissza, ha a kábel még a mi mintavételünkön áll (ha a felhasználó közben a
 * Windows hangbeállításában maga választott másikat, azt nem írjuk felül). Az állapot mindenképp törlődik.
 */
inline CableFormatAction planCableRelease(CableFormatState& st, const FormatBlob& curDevice) {
    CableFormatAction a;
    if (!st.saved()) return a;
    const uint32_t rate = st.ourRate();
    if (formatBlobRate(curDevice) == rate && formatBlobRate(st.deviceFmt) != rate) {
        a.set = true;
        a.deviceFmt = st.deviceFmt;
        a.mixFmt = st.mixFmt;
    }
    st = CableFormatState{};
    a.stateChanged = true;
    return a;
}

/**
 * Megőrzött állapot: 1. sor a kábel azonosítója, 2. az eszközformátum, 3. a keverési formátum (hexában), 4. a ráta,
 * amire mi állítottuk (a régi, háromsoros fájlban nincs: akkor kCableRate).
 */
inline bool saveCableFormatState(const std::wstring& path, const CableFormatState& st) {
    if (path.empty()) return false;
    if (!st.saved()) return DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    const std::string id = WasapiLoopback::wideToUtf8(st.cableId.c_str());
    std::fprintf(f, "%s\n%s\n%s\n%u\n", id.c_str(), formatBlobToHex(st.deviceFmt).c_str(), formatBlobToHex(st.mixFmt).c_str(),
                 st.ourRate());
    std::fclose(f);
    return true;
}

inline CableFormatState loadCableFormatState(const std::wstring& path) {
    CableFormatState st;
    if (path.empty()) return st;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return st;
    char buf[1024];
    std::string lines[4];
    for (auto& l : lines) {
        if (!std::fgets(buf, sizeof(buf), f)) break;
        l = buf;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
    }
    std::fclose(f);
    st.cableId = WasapiLoopback::utf8ToWide(lines[0]);
    st.deviceFmt = formatBlobFromHex(lines[1]);
    st.mixFmt = formatBlobFromHex(lines[2]);
    const unsigned long r = std::strtoul(lines[3].c_str(), nullptr, 10);
    st.appliedRate = (r >= 8000 && r <= 768000) ? static_cast<uint32_t>(r) : 0;
    if (formatBlobRate(st.deviceFmt) == 0) st = CableFormatState{};
    return st;
}

namespace cablefmt_detail {
inline FormatBlob blobOf(const WAVEFORMATEX* wf) {
    if (!wf) return {};
    const size_t extra = wf->wFormatTag == WAVE_FORMAT_PCM ? 0 : wf->cbSize;
    if (extra > kMaxExtra) return {};
    const auto* p = reinterpret_cast<const uint8_t*>(wf);
    return FormatBlob(p, p + kHeader + extra);
}
inline bool makePolicyConfig(ComPtr<policy_detail::IPolicyConfigAq>& pc) {
    return SUCCEEDED(CoCreateInstance(policy_detail::kCLSID_PolicyConfigClient, nullptr, CLSCTX_ALL,
                                      policy_detail::kIID_IPolicyConfig, reinterpret_cast<void**>(pc.put()))) &&
           pc;
}
} // namespace cablefmt_detail

/** A kábel mostani eszköz- és keverési formátuma (a keverési üres lehet). false: nem olvasható. */
inline bool getCableFormats(const std::wstring& id, FormatBlob& device, FormatBlob& mix) {
    device.clear();
    mix.clear();
    if (id.empty()) return false;
    policy_detail::ComScope com;
    ComPtr<policy_detail::IPolicyConfigAq> pc;
    if (!cablefmt_detail::makePolicyConfig(pc)) return false;
    void* dev = nullptr;
    if (SUCCEEDED(pc->GetDeviceFormat(id.c_str(), /*bDefault=*/0, &dev)) && dev) {
        device = cablefmt_detail::blobOf(static_cast<const WAVEFORMATEX*>(dev));
        CoTaskMemFree(dev);
    }
    void* m = nullptr;
    if (SUCCEEDED(pc->GetMixFormat(id.c_str(), &m)) && m) {
        mix = cablefmt_detail::blobOf(static_cast<const WAVEFORMATEX*>(m));
        CoTaskMemFree(m);
    }
    return !device.empty();
}

/** A kábel formátumának beírása (eszköz és keverés együtt); true, ha utána a kábel valóban ezen a mintavételen áll. */
inline bool setCableFormats(const std::wstring& id, const FormatBlob& device, const FormatBlob& mix) {
    if (id.empty() || device.size() < cablefmt_detail::kHeader) return false;
    policy_detail::ComScope com;
    ComPtr<policy_detail::IPolicyConfigAq> pc;
    if (!cablefmt_detail::makePolicyConfig(pc)) return false;
    FormatBlob d = device, m = mix.empty() ? device : mix;
    if (FAILED(pc->SetDeviceFormat(id.c_str(), d.data(), m.data()))) return false;
    FormatBlob nowDev, nowMix;
    return getCableFormats(id, nowDev, nowMix) && formatBlobRate(nowDev) == formatBlobRate(device);
}

} // namespace ee_analyzer::win
