#pragma once
/**
 * @file video_delay.hpp
 * @brief A hang láncának késése a motortól az ablaknak (videó): egy pár bájtos közös memória a felhasználó saját
 *        munkamenetében. A Windows nem tudja, mennyit késik az Equalizer APO alatti lánc vagy a „Minden hang” híd, ezért a
 *        videó képe ehhez igazodik (video_film.hpp, setChainDelay). A motor ír, az ablak csak olvas.
 *
 * Csak a saját felhasználó férhet hozzá, és minden bejelentkezett munkamenetnek saját blokkja van. Az ablak az ismeretlen
 * szerkezetű blokkot és a határon kívüli értéket nem veszi figyelembe, mert hibás szám elcsúsztatná a filmet.
 */
#include <windows.h>
#include <sddl.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "pw_latency_policy.hpp"

namespace ee_analyzer::win {

inline constexpr const wchar_t* kVideoDelayName = L"Local\\AqulifyVideoDelay";
inline constexpr uint32_t kVideoDelayVersion = 0x41515601;   // a szerkezet változásakor léptetni kell
inline constexpr double kVideoDelayMaxMs = 15000.0;

struct VideoDelayBlock {
    std::atomic<uint32_t> version;  // kVideoDelayVersion
    std::atomic<uint32_t> ready;    // 1: van érvényes érték
    std::atomic<uint32_t> micros;   // a késés mikroszekundumban
};
static_assert(std::atomic<uint32_t>::is_always_lock_free);

class VideoDelayLink {
public:
    /** writer: létrehozza (a motor); különben csak olvasásra nyitja meg, ha a motor már létrehozta. */
    explicit VideoDelayLink(bool writer, const wchar_t* name = kVideoDelayName) : writer_(writer), name_(name) { open(); }
    ~VideoDelayLink() {
        if (block_ && writer_) block_->ready.store(0);
        close();
    }
    VideoDelayLink(const VideoDelayLink&) = delete;
    VideoDelayLink& operator=(const VideoDelayLink&) = delete;

    void publish(double ms) {
        if (!block_ || !writer_ || !std::isfinite(ms)) return;
        block_->micros.store(static_cast<uint32_t>(std::lround(std::fmin(std::fmax(ms, 0.0), kVideoDelayMaxMs) * 1000.0)));
        block_->version.store(kVideoDelayVersion);
        block_->ready.store(1);
    }
    /** A késés ms-ban; nincs érték: a motor nem fut, még nem számolt, vagy a blokk tartalma érvénytelen. */
    std::optional<double> read() {
        if (!block_ && !open()) return std::nullopt;
        if (!block_->ready.load()) {   // a motor kilépett; ha újraindul, új blokkot hozhat létre
            if (!writer_) close();
            return std::nullopt;
        }
        const double ms = block_->micros.load() / 1000.0;
        if (block_->version.load() != kVideoDelayVersion || ms > kVideoDelayMaxMs) return std::nullopt;
        return ms;
    }

private:
    /** Hozzáférés csak a saját felhasználónak. */
    static PSECURITY_DESCRIPTOR onlyMe() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return nullptr;
        DWORD n = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &n);
        std::vector<BYTE> user(n);
        PSECURITY_DESCRIPTOR sd = nullptr;
        LPWSTR sid = nullptr;
        if (n && GetTokenInformation(token, TokenUser, user.data(), n, &n) &&
            ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid)) {
            const std::wstring sddl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")";
            ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr);
            LocalFree(sid);
        }
        CloseHandle(token);
        return sd;
    }
    bool open() {
        if (writer_) {
            SECURITY_ATTRIBUTES sa{ sizeof(SECURITY_ATTRIBUTES), onlyMe(), FALSE };
            if (!sa.lpSecurityDescriptor) return false;
            h_ = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(VideoDelayBlock), name_);
            LocalFree(sa.lpSecurityDescriptor);
        } else {
            h_ = OpenFileMappingW(FILE_MAP_READ, FALSE, name_);
        }
        if (!h_) return false;
        block_ = static_cast<VideoDelayBlock*>(MapViewOfFile(h_, writer_ ? FILE_MAP_READ | FILE_MAP_WRITE : FILE_MAP_READ, 0, 0, sizeof(VideoDelayBlock)));
        if (!block_) close();
        return block_ != nullptr;
    }
    void close() {
        if (block_) UnmapViewOfFile(block_);
        if (h_) CloseHandle(h_);
        block_ = nullptr;
        h_ = nullptr;
    }
    bool writer_;
    const wchar_t* name_;
    HANDLE h_ = nullptr;
    VideoDelayBlock* block_ = nullptr;
};

/** Az ablak oldala: az első érték azonnal számít, utána csak a 10 ms-nál nagyobb, két leolvasáson át azonos változás. */
class VideoDelayFollower {
public:
    /** true: a ms() most változott. */
    bool update(double ms) {
        const pw_latency::Own now{ 0.0f, std::llround(ms * 1e6) };
        if (first_) {
            first_ = false;
            value_ = ms;
            filter_ = {};
            filter_.update(now, 0);
            filter_.update(now, 0);
            return true;
        }
        if (!filter_.update(now, pw_latency::kBridgeToleranceNs)) return false;
        value_ = static_cast<double>(filter_.published().ns) / 1e6;
        return true;
    }
    void restart() { first_ = true; }
    double ms() const { return value_; }

private:
    pw_latency::ChangeFilter filter_;
    double value_ = 0.0;
    bool first_ = true;
};

} // namespace ee_analyzer::win
