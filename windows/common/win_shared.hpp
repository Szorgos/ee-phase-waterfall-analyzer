#pragma once
/**
 * @file win_shared.hpp
 * @brief Windows-specifikus segédek: közös memória (plugin <-> motor) és a beállítások tartós tárolása.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#include <new>
#include <cstring>
#include <cstddef>
#include <string>
#include <vector>
#include "shared_state.hpp"
#include "ir_data.hpp"

namespace ee_analyzer::win {

/**
 * Biztonsági leíró a közös memóriához:
 *  - mindenki (WD), a SYSTEM (SY) és a LOCAL SERVICE (LS) teljes hozzáférést kap,
 *  - alacsony integritási címke (LW, no-write-up): így a normál felhasználói jogú Aqulify.exe
 *    is írhatja az audiodg.exe (szolgáltatás) által létrehozott objektumot.
 */
struct ScopedSecurity {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd = nullptr;
    explicit ScopedSecurity(const wchar_t* sddl) {
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = FALSE;
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
            sa.lpSecurityDescriptor = sd;
        }
    }
    ~ScopedSecurity() { if (sd) LocalFree(sd); }
    SECURITY_ATTRIBUTES* get() { return sa.lpSecurityDescriptor ? &sa : nullptr; }
};

class SharedMapping {
public:
    SharedMapping() = default;
    ~SharedMapping() { close(); }
    SharedMapping(const SharedMapping&) = delete;
    SharedMapping& operator=(const SharedMapping&) = delete;

    /**
     * Plugin oldal: létrehozás vagy csatlakozás. Előbb a Global\, majd a Local\ névteret próbálja.
     * @param createdNew true, ha ez a hívás hozta létre (ekkor inicializálni kell)
     */
    bool create(bool& createdNew) {
        close();
        ScopedSecurity sec(L"D:(A;;GA;;;WD)(A;;GA;;;SY)(A;;GA;;;LS)S:(ML;;NW;;;LW)");
        const DWORD size = static_cast<DWORD>(sizeof(AetherSharedState));
        for (const wchar_t* name : { kSharedNameGlobal, kSharedNameLocal }) {
            HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, sec.get(), PAGE_READWRITE, 0, size, name);
            if (!h) continue;
            createdNew = GetLastError() != ERROR_ALREADY_EXISTS;
            if (mapView(h)) {
                isGlobal_ = (name == kSharedNameGlobal);
                if (createdNew) initialize();
                return true;
            }
            CloseHandle(h);
        }
        return false;
    }

    /** Motor oldal: csatlakozás egy már létező leképezéshez (Global\, majd Local\). */
    bool open() {
        close();
        for (const wchar_t* name : { kSharedNameGlobal, kSharedNameLocal }) {
            HANDLE h = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
            if (!h) continue;
            if (mapView(h)) {
                if (state_->magic == kSharedMagic && state_->version == kSharedVersion) {
                    isGlobal_ = (name == kSharedNameGlobal);
                    return true;
                }
            }
            close();
        }
        return false;
    }

    void close() {
        if (state_) UnmapViewOfFile(state_);
        state_ = nullptr;
        if (handle_) CloseHandle(handle_);
        handle_ = nullptr;
    }

    AetherSharedState* state() const { return state_; }
    bool isGlobal() const { return isGlobal_; }

private:
    bool mapView(HANDLE h) {
        void* view = MapViewOfFile(h, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(AetherSharedState));
        if (!view) return false;
        handle_ = h;
        state_ = static_cast<AetherSharedState*>(view);
        return true;
    }

    void initialize() {
        // A CreateFileMapping nullázott lapokat ad; az atomikat placement new-val "élesítjük".
        new (&state_->sampleRate) std::atomic<uint32_t>(48000);
        new (&state_->ownerToken) std::atomic<uint32_t>(0);
        new (&state_->ownerTickMs) std::atomic<uint64_t>(0);
        new (&state_->activeInstances) std::atomic<uint32_t>(0);
        new (&state_->gainReductionDb) std::atomic<float>(0.0f);
        new (&state_->bassHarmonicsDb) std::atomic<float>(-100.0f);
        new (&state_->harmonicsInput) std::atomic<HarmonicsLive>(HarmonicsLive{});
        for (auto& v : state_->compressorLive) new (&v) std::atomic<float>(0.0f);   // 0 sáv: a Kompresszor nem fut
        new (&state_->chainDelayMs) std::atomic<float>(0.0f);
        new (&state_->tap.writePos) std::atomic<uint64_t>(0);
        new (&state_->params.seq) std::atomic<uint32_t>(0);
        new (&state_->ir.seq) std::atomic<uint32_t>(0);
        state_->version = kSharedVersion;
        std::atomic_thread_fence(std::memory_order_release);
        state_->magic = kSharedMagic;
    }

    HANDLE handle_ = nullptr;
    AetherSharedState* state_ = nullptr;
    bool isGlobal_ = false;
};

// ---------------------------------------------------------------- tartós beállítások

constexpr uint32_t kParamFileMagic = 0x50454141; // 'AAEP'
constexpr uint32_t kParamFileVersion = kParamLayoutVersion;

struct ParamFile {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    ParamData data;
};

/** C:\ProgramData\Aqulify mappa (opcionálisan létrehozva a megfelelő jogosultságokkal). */
inline std::wstring dataDirectory(bool createDir);

/** C:\ProgramData\Aqulify\params.bin – a motor írja, a plugin (LOCAL SERVICE) is olvashatja. */
inline std::wstring paramFilePath(bool createDir) {
    return dataDirectory(createDir) + L"\\params.bin";
}

inline std::wstring dataDirectory(bool createDir) {
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", buf, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH) ? std::wstring(buf) : std::wstring(L"C:\\ProgramData");
    dir += L"\\Aqulify";
    if (createDir) {
        // LS (LOCAL SERVICE = audiodg.exe) is írhat ide, hogy a plugin állapotnaplót hagyhasson.
        ScopedSecurity sec(L"D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;IU)(A;OICI;FA;;;LS)(A;OICI;FR;;;WD)");
        CreateDirectoryW(dir.c_str(), sec.get());
    }
    return dir;
}

/** C:\ProgramData\Aqulify\last_params.bin – az utolsó működő lánc: kilépéskor ebből áll vissza a következő indításkor
 *  (a params.bin kilépéskor alapra vált, mert a plugin a program bezárása után is abból olvas). */
inline std::wstring restoreFilePath(bool createDir) {
    return dataDirectory(createDir) + L"\\last_params.bin";
}

inline bool loadParamFileAt(const std::wstring& path, ParamData& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::vector<char> buf(sizeof(ParamFile) + 1024);
    DWORD read = 0;
    const BOOL ok = ReadFile(f, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr);
    CloseHandle(f);
    if (!ok || read < 12) return false;
    uint32_t hdr[3];
    std::memcpy(hdr, buf.data(), sizeof(hdr));
    // Régebbi verziók (v2, v3) is betölthetők: a régi beállítások az új paraméterekre kerülnek
    if (hdr[0] != kParamFileMagic) return false;
    return loadParamBytes(buf.data() + 12, read - 12, hdr[1], hdr[2], out);
}

inline bool loadParamFile(ParamData& out) { return loadParamFileAt(paramFilePath(false), out); }

inline bool saveParamFileAt(const std::wstring& path, const ParamData& d) {
    const std::wstring tmp = path + L".tmp";
    ParamFile pf{ kParamFileMagic, kParamFileVersion, static_cast<uint32_t>(sizeof(ParamData)), d };
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(f, &pf, sizeof(pf), &written, nullptr);
    CloseHandle(f);
    if (!ok || written != sizeof(pf)) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

inline bool saveParamFile(const ParamData& d) { return saveParamFileAt(paramFilePath(true), d); }
inline bool loadRestoreParamFile(ParamData& out) { return loadParamFileAt(restoreFilePath(false), out); }
inline bool saveRestoreParamFile(const ParamData& d) { return saveParamFileAt(restoreFilePath(true), d); }

/** C:\ProgramData\Aqulify\restore.json – az indításkori visszaállítás beállítása (startup_restore.hpp). */
inline std::string loadRestorePrefText() {
    const std::wstring path = dataDirectory(false) + L"\\restore.json";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string out;
    char buf[4096];
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(f, buf, sizeof(buf), &read, nullptr) || read == 0) break;
        out.append(buf, read);
    }
    CloseHandle(f);
    return out;
}

inline bool saveRestorePrefText(const std::string& doc) {
    const std::wstring path = dataDirectory(true) + L"\\restore.json";
    const std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(f, doc.data(), static_cast<DWORD>(doc.size()), &written, nullptr);
    CloseHandle(f);
    if (!ok || written != doc.size()) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

} // namespace ee_analyzer::win

namespace ee_analyzer::win {

// ---------------------------------------------------------------- impulzusválasz (konvolver)

/** Seqlock írás a közös IR blokkba (motor oldal, nem valós idejű). */
inline void writeIrBlock(IrBlock& blk, const IrData& ir) {
    const uint32_t s = blk.seq.load(std::memory_order_relaxed);
    blk.seq.store(s | 1u, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    const uint32_t frames = static_cast<uint32_t>(std::min<size_t>(ir.frames(), kMaxIrFrames));
    const uint32_t ch = ir.channels();
    blk.sampleRate = ir.sampleRate;
    blk.channels = ch;
    blk.frames = frames;
    std::memset(blk.name, 0, kIrNameLen);
    std::memcpy(blk.name, ir.name.data(), std::min<size_t>(ir.name.size(), kIrNameLen - 1));
    for (uint32_t i = 0; i < frames; ++i) {
        if (ch == 4u && ir.isTrueStereo()) {
            blk.data[static_cast<size_t>(i) * 4u]      = ir.left[i];
            blk.data[static_cast<size_t>(i) * 4u + 1u] = ir.lr[i];
            blk.data[static_cast<size_t>(i) * 4u + 2u] = ir.rl[i];
            blk.data[static_cast<size_t>(i) * 4u + 3u] = ir.right[i];
        } else if (ch == 2u) {
            blk.data[static_cast<size_t>(i) * 2u]      = ir.left[i];
            blk.data[static_cast<size_t>(i) * 2u + 1u] = ir.right[i];
        } else if (ch == 1u) {
            blk.data[i] = ir.left[i];
        }
    }
    std::atomic_thread_fence(std::memory_order_release);
    blk.seq.store((s | 1u) + 1u, std::memory_order_release);
}

/** Seqlock olvasás (plugin háttérszál). @return true, ha konzisztens másolat készült. */
inline bool readIrBlock(const IrBlock& blk, IrData& out, uint32_t& outSeq) {
    const uint32_t s1 = blk.seq.load(std::memory_order_acquire);
    if (s1 & 1u) return false;
    const uint32_t frames = std::min(blk.frames, kMaxIrFrames);
    const uint32_t rawCh = blk.channels;
    const uint32_t ch = (rawCh == 1u || rawCh == 2u || rawCh == 4u) ? rawCh : 0u;
    const uint32_t sr = blk.sampleRate;
    char name[kIrNameLen];
    std::memcpy(name, blk.name, kIrNameLen);
    name[kIrNameLen - 1] = '\0';
    std::vector<float> data(static_cast<size_t>(frames) * (ch ? ch : 1u));
    if (frames && ch) std::memcpy(data.data(), blk.data, data.size() * sizeof(float));
    std::atomic_thread_fence(std::memory_order_acquire);
    if (blk.seq.load(std::memory_order_relaxed) != s1) return false;
    out = (frames && ch) ? IrData::fromInterleaved(data.data(), frames, ch, sr, name) : IrData{};
    outSeq = s1;
    return true;
}

constexpr uint32_t kIrFileMagic = 0x46524941; // 'AIRF'

/** C:\ProgramData\Aqulify\ir.bin – a GUI-ból betöltött IR, hogy a plugin újraindítás után is megkapja. */
inline bool saveIrFile(const IrData& ir) {
    const std::wstring path = dataDirectory(true) + L"\\ir.bin";
    if (ir.empty()) { DeleteFileW(path.c_str()); return true; }
    const std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    const uint32_t ch = ir.channels();
    const uint32_t hdr[6] = { kIrFileMagic, 1u, ir.sampleRate, ch, static_cast<uint32_t>(ir.frames()),
                              static_cast<uint32_t>(ir.name.size()) };
    DWORD w = 0;
    bool ok = WriteFile(f, hdr, sizeof(hdr), &w, nullptr) && w == sizeof(hdr);
    ok = ok && WriteFile(f, ir.name.data(), static_cast<DWORD>(ir.name.size()), &w, nullptr);
    ok = ok && WriteFile(f, ir.left.data(), static_cast<DWORD>(ir.left.size() * 4), &w, nullptr);
    if (ch >= 2u && !ir.right.empty()) ok = ok && WriteFile(f, ir.right.data(), static_cast<DWORD>(ir.right.size() * 4), &w, nullptr);
    if (ch == 4u && ir.isTrueStereo()) {
        ok = ok && WriteFile(f, ir.lr.data(), static_cast<DWORD>(ir.lr.size() * 4), &w, nullptr);
        ok = ok && WriteFile(f, ir.rl.data(), static_cast<DWORD>(ir.rl.size() * 4), &w, nullptr);
    }
    CloseHandle(f);
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

inline bool loadIrFile(IrData& out) {
    const std::wstring path = dataDirectory(false) + L"\\ir.bin";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    uint32_t hdr[6] = {};
    DWORD r = 0;
    bool ok = ReadFile(f, hdr, sizeof(hdr), &r, nullptr) && r == sizeof(hdr) && hdr[0] == kIrFileMagic &&
              hdr[1] == 1u && (hdr[3] == 1u || hdr[3] == 2u || hdr[3] == 4u) && hdr[4] > 0 && hdr[4] <= kMaxIrFrames && hdr[5] < 4096;
    IrData ir;
    if (ok) {
        ir.sampleRate = hdr[2];
        ir.name.resize(hdr[5]);
        ok = ReadFile(f, ir.name.data(), hdr[5], &r, nullptr) && r == hdr[5];
        ir.left.resize(hdr[4]);
        ok = ok && ReadFile(f, ir.left.data(), hdr[4] * 4, &r, nullptr) && r == hdr[4] * 4;
        if (ok && hdr[3] >= 2u) {
            ir.right.resize(hdr[4]);
            ok = ReadFile(f, ir.right.data(), hdr[4] * 4, &r, nullptr) && r == hdr[4] * 4;
        }
        if (ok && hdr[3] == 4u) {
            ir.lr.resize(hdr[4]);
            ir.rl.resize(hdr[4]);
            ok = ReadFile(f, ir.lr.data(), hdr[4] * 4, &r, nullptr) && r == hdr[4] * 4;
            ok = ok && ReadFile(f, ir.rl.data(), hdr[4] * 4, &r, nullptr) && r == hdr[4] * 4;
        }
    }
    CloseHandle(f);
    if (ok) {
        for (auto* v : { &ir.left, &ir.right, &ir.lr, &ir.rl })
            for (float& x : *v) if (!std::isfinite(x)) x = 0.0f;
        out = std::move(ir);
    }
    return ok;
}

} // namespace ee_analyzer::win
