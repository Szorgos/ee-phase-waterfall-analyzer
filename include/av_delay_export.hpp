#pragma once
/**
 * @file av_delay_export.hpp
 * @brief A hang teljes késésének átadása a böngészőbővítménynek (Windows, macOS): mennyi, és mikor kell újraírni.
 *
 * Linuxon a rendszer továbbadja a késést (pw_latency_policy.hpp), ott erre nincs szükség. Windowson és macOS-en a
 * böngésző nem tud a mi késésünkről. A motor ezért egyetlen egész számot (ms) ír a felhasználó saját Aqulify-mappájába;
 * onnan egy külön kis program (src/av_delay_host.cpp) adja tovább a böngészőnek. A számon kívül semmi nem jut ki.
 *
 * Platformfüggetlen, determinisztikus szabályok; a motor főszála hívja (a valós idejű szál nem).
 */
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace ee_analyzer::avdelay {

inline constexpr const char* kFileName = "av-delay.txt";
/** Windowson ez a mutex él, amíg a motor fut (aether_engine.cpp: egy példány felhasználónként). */
inline constexpr const wchar_t* kEngineMutex = L"Local\\AqulifyEngine";
#ifndef _WIN32
inline constexpr const char* kLockName = "av-delay.lock";

/**
 * macOS: „fut a motor” jel. A motor a teljes futása alatt zárolva tartja a fájlt; a zárat a rendszer összeomláskor is
 * elengedi, ezért a segédprogram biztosan tudja, hogy fut-e.
 */
class RunLock {
public:
    explicit RunLock(const std::string& dir) : fd_(::open((dir + "/" + kLockName).c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600)) {
        // A segédprogram a kérdés pillanatára maga is zárolja: ezért néhány próba
        for (int i = 0; fd_ >= 0 && i < 20 && ::flock(fd_, LOCK_EX | LOCK_NB) != 0; ++i) ::usleep(5000);
    }
    ~RunLock() { if (fd_ >= 0) ::close(fd_); }
    RunLock(const RunLock&) = delete;
    RunLock& operator=(const RunLock&) = delete;

private:
    int fd_;
};
#endif
inline constexpr int kMaxMs = 8000;   // a bővítmény is legfeljebb ennyit tol
inline constexpr int kMinMs = 30;     // ennél kisebb eltérés nem vehető észre: 0, a videóhoz nem nyúlunk
inline constexpr size_t kMaxFileBytes = 8;

/** A hang útjának az a része, amelyről a böngésző nem tud (ms). */
struct Path {
    double chainMs = 0.0;    // a DSP-lánc: AetherChain::audibleDelayMs
    double bridgeMs = 0.0;   // a rendszerhang-híd („Minden hang”) átlagos késése; 0: nem fut
    double bufferMs = 0.0;   // a saját be- és kimeneti pufferünk (Windows, plugin: 0, mert ott a rendszeré a kimenet)
};

/** A böngészőnek szánt egész szám; hibás részérték esetén 0 (nincs igazítás). */
inline int totalMs(const Path& p) {
    for (double v : { p.chainMs, p.bridgeMs, p.bufferMs })
        if (!std::isfinite(v) || v < 0.0) return 0;
    const double sum = p.chainMs + p.bridgeMs + p.bufferMs;
    if (sum < kMinMs) return 0;
    return sum >= kMaxMs ? kMaxMs : static_cast<int>(std::lround(sum));
}

inline std::string serialize(int ms) { return std::to_string(ms) + "\n"; }

/** A fájl tartalma: 1–4 számjegy, a végén legfeljebb egy sorvége. Bármi más: nincs érvényes érték. */
inline std::optional<int> parse(std::string_view s) {
    if (!s.empty() && s.back() == '\n') s.remove_suffix(1);
    if (!s.empty() && s.back() == '\r') s.remove_suffix(1);
    if (s.empty() || s.size() > 4) return std::nullopt;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return std::nullopt;
        v = v * 10 + (c - '0');
    }
    return v <= kMaxMs ? std::optional<int>(v) : std::nullopt;
}

/**
 * Mikor kerül új szám a fájlba. Minden új szám a böngészőben egy pillanatnyi megakadással jár, ezért csak az ír, ami
 * legalább kSettle óta áll, és a kiírttól észrevehetően eltér: egy csúszka húzása vagy a híd ingadozása nem ír sorozatot.
 */
class Publisher {
public:
    using Clock = std::chrono::steady_clock;
    using Write = std::function<bool(const std::string&)>;   // atomi csere (ideiglenes fájl, majd átnevezés)
    static constexpr std::chrono::milliseconds kSettle{1000};
    static constexpr int kToleranceMs = 8;

    explicit Publisher(Write w) : write_(std::move(w)) {}

    /** Induláskor és leálláskor 0: ha az előző futás összeomlott, a régi szám nem marad érvényben. */
    void reset() {
        candidate_.reset();
        put(0);
    }

    /** ms: a mostani érték; nullopt: most nem mérhető (pl. a híd még tölt), marad a kiírt. */
    void update(std::optional<int> ms, Clock::time_point now) {
        if (!ms) { candidate_.reset(); return; }
        if (written_ && same(*ms, *written_)) { candidate_.reset(); return; }
        if (!candidate_ || !same(*ms, *candidate_)) {
            candidate_ = ms;
            since_ = now;
            return;
        }
        if (now - since_ < kSettle) return;
        if (put(*ms)) candidate_.reset();
        else since_ = now;   // a fájl épp foglalt: kSettle múlva újra
    }

    std::optional<int> written() const { return written_; }

private:
    /** A 0-ra váltás mindig számít (kikapcsolt lánc), a többi a tűrésen belül ugyanaz. */
    static bool same(int a, int b) { return (a == 0) == (b == 0) && std::abs(a - b) <= kToleranceMs; }
    bool put(int ms) {
        if (!write_ || !write_(serialize(ms))) { written_.reset(); return false; }
        written_ = ms;
        return true;
    }

    Write write_;
    std::optional<int> written_, candidate_;
    Clock::time_point since_{};
};

} // namespace ee_analyzer::avdelay
