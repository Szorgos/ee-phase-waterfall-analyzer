#pragma once
/**
 * @file live_bridge_pair.hpp
 * @brief A „Minden hang” hídja két úttal: a beállított szűrővel (hosszú) és kis késéssel (rövid), hallható szakadás nélküli váltással.
 *
 * Böngészőnél és videónál (ugyanaz a döntés, mint a lánc élő korlátjáé, live_source.hpp) a hosszú szűrő helyett a libsoxr
 * Lineáris szűrője szól, kis előtöltéssel. A kimenet közben nyitva marad, a mintavétel nem változik.
 *
 * Szálak:
 *  - pushInput() és pullOutput(): valós idejű szálak. Nem foglalnak, nem zárolnak; csak atomi parancsot olvasnak.
 *  - vezérlőszál (tick()): a másik utat beállítja és elindítja, majd parancsot ad az átúsztatásra; a leváltott utat
 *    leállítja, miután mindkét valós idejű szál elengedte.
 *  - configure() / start() / stop(): a hívó gondoskodik róla, hogy közben nincs pullOutput (ahogy az egyes hídnál is).
 *
 * Az átúsztatás súlyainak összege minden mintánál 1, ezért a kimenet egy pillanatra sem hangosabb a két út közül a
 * hangosabbiknál. Rövidre váltáskor a hosszú úton még el nem hangzott hang kimarad; vissza ezért csendben vált.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

#include "audio_options.hpp"
#include "live_upsample_bridge.hpp"

namespace ee_analyzer::livebridge {

/** A rövid út szűrője: a libsoxr Lineárisa; a hangerő-tartalék és a szálszám a beállított marad (nincs szintugrás). */
inline audioopt::AudioOptions shortBridgeOptions(audioopt::AudioOptions o) {
    audioopt::applyUpsamplePreset(o, 0);
    o.upsampleEngine = 0;
    o.upsampleThreads = 1;   // a kis adagokat egy szál számolja ki a leghamarabb
    return o;
}

class LiveBridgePair {
public:
    using Clock = int64_t (*)();

    static constexpr double kFadeMs = 20.0;
    static constexpr double kPrefillBaseMs = 20.0;      // tartalék a bemenet és a kimenet egy-egy adagján felül
    static constexpr double kWorthMs = 150.0;           // ennél rövidebb beállított útnál nem váltunk
    static constexpr float kSilence = 1e-5f;            // −100 dBFS alatt csend
    static constexpr int64_t kQuietNs = 200'000'000LL;  // ennyi csend után a rövid út már biztosan elszólt
    static constexpr int64_t kPauseNs = 100'000'000LL;  // ennyi bemenet nélkül: a forrás szünetel (nem elakadás)
    static constexpr int64_t kStarveWindowNs = 60'000'000'000LL;     // két elakadás ennyin belül: a gép nem bírja
    static constexpr int64_t kBlockNs = 30LL * 60'000'000'000LL;     // utána ennyi ideig nem próbáljuk újra

    /** blockMs: a rögzítés és a kimenet várható adagja, amíg nincs mért érték. */
    explicit LiveBridgePair(double blockMs = 21.4) : inBlockMs_(blockMs), outBlockMs_(blockMs) { 
        mix_.assign(kMix * 2, 0.0f);
        lanes_[kShort].setUrgent(true);
    }
    ~LiveBridgePair() { stop(); }
    LiveBridgePair(const LiveBridgePair&) = delete;
    LiveBridgePair& operator=(const LiveBridgePair&) = delete;

    // ------------------------------------------------------------------ életciklus (nem valós idejű)

    bool configure(uint32_t srcRate, uint32_t dstRate, const audioopt::AudioOptions& opts) {
        std::lock_guard<std::mutex> lk(apiMu_);
        stopLocked();
        configured_.store(false, std::memory_order_seq_cst);
        waitIdle(inPush_);
        waitIdle(inPull_);
        cmd_.store(kNone);
        fading_ = false;
        if (!sameFilter(srcRate, dstRate, opts)) unblock();   // új beállítás: a rövid út újra próbálható
        src_ = srcRate;
        dst_ = dstRate;
        opts_ = opts;
        if (!lanes_[kLong].configure(srcRate, dstRate, opts)) return false;
        worth_.store(srcRate != dstRate && lanes_[kLong].expectedLatencyMs() > kWorthMs, std::memory_order_release);
        // Ha már videó szól, rögtön a rövid út indul
        const bool s = wantShort(clock_()) && configureShort();
        cur_.store(s ? kShort : kLong, std::memory_order_release);
        feed_.store(1u << (s ? kShort : kLong), std::memory_order_seq_cst);
        phase_ = s ? Phase::Short : Phase::Long;
        starveReset();
        switches_.fetch_add(1, std::memory_order_relaxed);
        configured_.store(true, std::memory_order_seq_cst);
        return true;
    }

    bool start() {
        std::lock_guard<std::mutex> lk(apiMu_);
        if (!configured_.load(std::memory_order_acquire) || !lanes_[cur_.load()].start()) return false;
        if (ctl_.joinable()) return true;
        quit_ = false;
        ctl_ = std::thread(&LiveBridgePair::controlLoop, this);
        return true;
    }

    void stop() {
        std::lock_guard<std::mutex> lk(apiMu_);
        stopLocked();
    }

    /**
     * Kell-e a rövid út (bármely, nem valós idejű szálról; a configure() nem törli). Rövidre azonnal vált. Vissza az első
     * csendes pillanatban, vagy now esetén rögtön (a felhasználó saját kapcsolása): ekkor az utolsó, a hosszú út
     * többletkésésének megfelelő hangrészlet ismétlődik.
     */
    void setShort(bool on, bool now = false) {
        {
            std::lock_guard<std::mutex> lk(ctlMu_);
            want_.store(on, std::memory_order_release);
            releaseNow_ = !on && now;
            wake_ = true;
        }
        ctlCv_.notify_all();
    }

    // ------------------------------------------------------------------ valós idejű szálak

    size_t pushInput(const float* stereo, size_t frames) {
        if (!stereo || frames == 0) return 0;
        const InFlight in(inPush_);
        if (!configured_.load(std::memory_order_seq_cst)) return 0;
        const int64_t now = clock_();
        const int64_t gap = now - lastInNs_.load(std::memory_order_relaxed);
        if (gap > kPauseNs) lastPauseNs_.store(now, std::memory_order_relaxed);
        lastInNs_.store(now, std::memory_order_relaxed);
        // Az egyszerre érkező darabok egy adagnak számítanak
        burst_ = gap < 3'000'000LL ? burst_ + frames : frames;
        noteBlock(inBlockMs_, 1000.0 * static_cast<double>(burst_) / src_);
        if (audible(stereo, frames)) lastSoundNs_.store(now, std::memory_order_seq_cst);
        const uint32_t feed = feed_.load(std::memory_order_seq_cst);
        size_t got = 0;
        for (size_t i = 0; i < lanes_.size(); ++i)
            if (feed & (1u << i)) got = std::max(got, lanes_[i].pushInput(stereo, frames));
        return got;
    }

    size_t pullOutput(float* stereo, size_t frames) {
        if (!stereo || frames == 0) return 0;
        const InFlight in(inPull_);
        if (!configured_.load(std::memory_order_seq_cst)) {
            std::memset(stereo, 0, frames * 2 * sizeof(float));
            return 0;
        }
        noteBlock(outBlockMs_, 1000.0 * static_cast<double>(frames) / dst_);
        int cur = cur_.load(std::memory_order_acquire);
        int cmd = cmd_.load(std::memory_order_acquire);
        if (!fading_ && (cmd == kFadeToShort || cmd == kFadeToLong)) {
            const int to = cmd == kFadeToShort ? kShort : kLong;
            if (lanes_[to].readyToPlay() && cmd_.compare_exchange_strong(cmd, kBusy)) {
                fading_ = true;
                fadeTo_ = to;
                fadePos_ = 0;
                fadeLen_ = std::max<size_t>(1, static_cast<size_t>(kFadeMs * dst_ / 1000.0));
            }
        }
        size_t done = 0, got = 0;
        while (fading_ && done < frames) {
            const size_t n = std::min({ frames - done, fadeLen_ - fadePos_, kMix });
            float* a = stereo + done * 2;
            got += pullLane(cur, a, n);
            pullLane(fadeTo_, mix_.data(), n);
            for (size_t i = 0; i < n; ++i) {
                const float g = static_cast<float>(static_cast<double>(fadePos_ + i + 1) / static_cast<double>(fadeLen_));
                a[2 * i] += g * (mix_[2 * i] - a[2 * i]);
                a[2 * i + 1] += g * (mix_[2 * i + 1] - a[2 * i + 1]);
            }
            fadePos_ += n;
            done += n;
            if (fadePos_ == fadeLen_) {
                fading_ = false;
                cur = fadeTo_;
                takeOver(cur);
            }
        }
        if (done < frames) {
            got += pullLane(cur, stereo + done * 2, frames - done);
            if (cmd == kQuietToLong && cur == kShort) {
                // A hosszú út a csend kezdete óta kapja a bemenetet: ha itt még csend van, semmi nem marad ki és nem ismétlődik
                const bool quiet = !audible(stereo + done * 2, frames - done);
                if (cmd_.compare_exchange_strong(cmd, kBusy)) {
                    if (quiet) takeOver(kLong);
                    else { quietBroken_.store(true, std::memory_order_release); cmd_.store(kNone, std::memory_order_release); }
                }
            }
        }
        return got;
    }

    void reprime() { for (auto& l : lanes_) l.reprime(); }

    // ------------------------------------------------------------------ állapot (bármely szálról)

    /** A most hallható út állapota. */
    BridgeStatus status() const {
        BridgeStatus st = lane().status();
        st.active = st.active && configured_.load(std::memory_order_acquire);
        st.shortPath = cur_.load(std::memory_order_acquire) == kShort;
        st.shortFailed = blocked_.load(std::memory_order_acquire) && want_.load(std::memory_order_acquire);
        st.delayEpoch += switches_.load(std::memory_order_relaxed) << 52;
        return st;
    }
    /** Hosszú-e a beállított út: érdemes-e figyelni, hogy böngésző vagy videó szól-e. */
    bool shortWouldHelp() const { return configured_.load(std::memory_order_acquire) && worth_.load(std::memory_order_acquire); }
    uint32_t srcRate() const { return lane().srcRate(); }
    uint32_t dstRate() const { return lane().dstRate(); }
    int threadsInUse() const noexcept { return lane().threadsInUse(); }
    int precisionInUse() const noexcept { return lane().precisionInUse(); }
    size_t outAvailableFrames() const { return lane().outAvailableFrames(); }

    /** Halmozott számlálók: a két út összege, így váltáskor sem lépnek vissza. */
    load::BridgeCountersSnapshot loadCountersSnapshot() const noexcept {
        const auto a = lanes_[kLong].loadCountersSnapshot(), b = lanes_[kShort].loadCountersSnapshot();
        return { a.lagUnderrunFrames + b.lagUnderrunFrames, a.inputOverrunFrames + b.inputOverrunFrames, a.inFrames + b.inFrames };
    }
    load::ThreadPairCpuSnapshot bridgePairCpuSnapshot() const noexcept {
        const auto a = lanes_[kLong].bridgePairCpuSnapshot(), b = lanes_[kShort].bridgePairCpuSnapshot();
        const auto sum = [](const load::ThreadCpuSnapshot& x, const load::ThreadCpuSnapshot& y) {
            return load::ThreadCpuSnapshot{ x.cpuTimeNs + y.cpuTimeNs, x.audioTimeNs + y.audioTimeNs };
        };
        return { sum(a.primary, b.primary), sum(a.worker, b.worker) };
    }

    // ------------------------------------------------------------------ virtuális idejű próba (test_bridge_delay.cpp)

    /** Saját óra, háttérszálak nélkül: a hívó lépteti az utakat (stepLanes) és a vezérlést (tick). A configure() előtt. */
    void setManual(Clock c) { clock_ = c; manual_ = true; }
    void stepLanes() {
        const uint32_t feed = feed_.load();
        for (size_t i = 0; i < lanes_.size(); ++i)
            if (feed & (1u << i)) while (lanes_[i].stepOnce()) {}
    }

    /** A vezérlés egy lépése (a vezérlőszál, illetve a próba hívja). */
    void tick() {
        const int64_t now = clock_();
        const bool want = wantShort(now);
        const int cur = cur_.load(std::memory_order_acquire);
        switch (phase_) {
            case Phase::Long:
                if (!want) break;
                if (startLane(kShort)) { cmd_.store(kFadeToShort, std::memory_order_release); phase_ = Phase::ToShort; }
                else block(now);
                break;
            case Phase::ToShort:
                if (cur == kShort) {
                    stopLane(kLong);
                    phase_ = Phase::Short;
                    starveReset();
                    std::cout << "[Felmintavételezés] Böngésző vagy videó szól: rövid híd (libsoxr, Lineáris, előtöltés "
                              << std::lround(prefillMs_) << " ms).\n";
                } else if (!want && cancel(kFadeToShort)) {
                    stopLane(kShort);
                    phase_ = Phase::Long;
                }
                break;
            case Phase::Short:
                if (starving(now)) {
                    block(now);
                    std::cout << "[Felmintavételezés] A rövid híd elakadt (terhelt gép): vissza a beállított szűrőre.\n";
                    backWithFade();
                } else if (!want) {
                    if (releaseNow_.exchange(false)) backWithFade();
                    else backInSilence(now);
                } else if (const double need = neededPrefillMs(); need > prefillMs_ + 5.0) {
                    prefillMs_ = need;   // nagyobb adagok: egy rövid újratöltés többet ér, mint a sorozatos kifogyás
                    lanes_[kShort].setPrefillMs(need);
                }
                break;
            case Phase::ToLongFade:
                if (cur == kLong) finishLong();
                break;
            case Phase::ToLongQuiet:
                if (cur == kLong) finishLong();
                else if (quietBroken_.load(std::memory_order_acquire) || (want && cancel(kQuietToLong))) {
                    stopLane(kLong);
                    phase_ = Phase::Short;
                }
                break;
        }
    }

private:
    enum : int { kLong = 0, kShort = 1 };
    enum Cmd : int { kNone, kFadeToShort, kFadeToLong, kQuietToLong, kBusy };
    enum class Phase { Long, ToShort, Short, ToLongFade, ToLongQuiet };
    static constexpr size_t kMix = 1024;

    /** Bent van-e a valós idejű szál: a vezérlőszál csak elengedett útat állít le. */
    struct InFlight {
        std::atomic<int>& n;
        explicit InFlight(std::atomic<int>& c) : n(c) { n.fetch_add(1, std::memory_order_seq_cst); }
        ~InFlight() { n.fetch_sub(1, std::memory_order_seq_cst); }
    };
    static void waitIdle(const std::atomic<int>& n) {
        while (n.load(std::memory_order_seq_cst) != 0) std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    static int64_t steadyNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    static bool audible(const float* s, size_t frames) {
        for (size_t i = 0; i < frames * 2; ++i)
            if (s[i] > kSilence || s[i] < -kSilence) return true;
        return false;
    }
    /** A legnagyobb mostani adag, lassú (kb. 10 s-os) lecsengéssel: egy kivételes adag nem marad meg örökre. */
    static void noteBlock(std::atomic<double>& m, double ms) {
        const double v = m.load(std::memory_order_relaxed);
        m.store(ms >= v ? std::min(ms, 100.0) : v - (v - ms) * 0.001, std::memory_order_relaxed);
    }

    const LiveUpsampleBridge& lane() const { return lanes_[cur_.load(std::memory_order_acquire)]; }

    size_t pullLane(int i, float* out, size_t frames) {
        const size_t got = lanes_[i].pullOutput(out, frames);
        // A rövid út kifogyott: egy tiszta újratöltés, nem sorozatos recsegés
        if (i == kShort && got < frames) lanes_[i].reprime();
        return got;
    }
    void takeOver(int to) {
        cur_.store(to, std::memory_order_release);
        switches_.fetch_add(1, std::memory_order_relaxed);
        cmd_.store(kNone, std::memory_order_release);
    }

    bool sameFilter(uint32_t src, uint32_t dst, const audioopt::AudioOptions& o) const {
        return src == src_ && dst == dst_ && o.upsampleEngine == opts_.upsampleEngine && o.upsamplePreset == opts_.upsamplePreset &&
               o.upsampleTaps == opts_.upsampleTaps && o.upsamplePrecision == opts_.upsamplePrecision &&
               o.upsamplePhase == opts_.upsamplePhase && o.upsamplePassbandEnd == opts_.upsamplePassbandEnd;
    }
    bool wantShort(int64_t now) {
        if (blocked_.load(std::memory_order_relaxed) && now >= blockedUntil_) blocked_.store(false, std::memory_order_release);
        return want_.load(std::memory_order_acquire) && worth_.load(std::memory_order_relaxed) && !blocked_.load(std::memory_order_relaxed);
    }
    void block(int64_t now) {
        blockedUntil_ = fails_++ == 0 ? now + kBlockNs : INT64_MAX;   // másodszorra új beállításig vagy újraindításig
        blocked_.store(true, std::memory_order_release);
    }
    void unblock() {
        fails_ = 0;
        blocked_.store(false, std::memory_order_release);
    }

    double neededPrefillMs() const {
        return std::min(120.0, kPrefillBaseMs + inBlockMs_.load(std::memory_order_relaxed) + outBlockMs_.load(std::memory_order_relaxed));
    }
    bool configureShort() {
        prefillMs_ = neededPrefillMs();
        return lanes_[kShort].configure(src_, dst_, shortBridgeOptions(opts_), nullptr, true, prefillMs_);
    }
    bool startLane(int i) {
        const bool ok = i == kShort ? configureShort() : lanes_[i].configure(src_, dst_, opts_);
        if (!ok || (!manual_ && !lanes_[i].start())) return false;
        feed_.fetch_or(1u << i, std::memory_order_seq_cst);
        return true;
    }
    void stopLane(int i) {
        feed_.fetch_and(~(1u << i), std::memory_order_seq_cst);
        waitIdle(inPush_);
        waitIdle(inPull_);
        lanes_[i].stop();
    }
    bool cancel(int cmd) { return cmd_.compare_exchange_strong(cmd, kNone); }

    void backWithFade() {
        releaseNow_ = false;
        if (!startLane(kLong)) return;   // a következő lépés újra megpróbálja
        cmd_.store(kFadeToLong, std::memory_order_release);
        phase_ = Phase::ToLongFade;
    }
    void backInSilence(int64_t now) {
        const int64_t sound = lastSoundNs_.load(std::memory_order_seq_cst);
        if (now - sound < kQuietNs || !startLane(kLong)) return;
        waitIdle(inPush_);   // innen minden bemenet a hosszú útra is megy
        if (lastSoundNs_.load(std::memory_order_seq_cst) != sound) { stopLane(kLong); return; }   // közben megszólalt valami
        quietBroken_.store(false, std::memory_order_release);
        cmd_.store(kQuietToLong, std::memory_order_release);
        phase_ = Phase::ToLongQuiet;
    }
    void finishLong() {
        stopLane(kShort);
        phase_ = Phase::Long;
        std::cout << "[Felmintavételezés] A híd ismét a beállított szűrővel szól.\n";
    }

    void starveReset() {
        under_ = lanes_[kShort].status().underruns;
        pendNs_ = lastStarveNs_ = 0;
    }
    /** Kifogyott-e kétszer egy percen belül, miközben folyamatosan jött hallható bemenet (a szünet és a csend nem számít). */
    bool starving(int64_t now) {
        const uint64_t u = lanes_[kShort].status().underruns;
        if (u != under_) {
            under_ = u;
            if (pendNs_ == 0) pendNs_ = now;
        }
        if (pendNs_ == 0 || now - pendNs_ < 250'000'000LL) return false;
        const int64_t at = pendNs_;
        pendNs_ = 0;
        const bool flowing = now - lastInNs_.load(std::memory_order_relaxed) < kPauseNs &&
                             now - lastPauseNs_.load(std::memory_order_relaxed) > 400'000'000LL;
        if (!flowing || lastSoundNs_.load(std::memory_order_relaxed) < at - 500'000'000LL) return false;
        const bool again = lastStarveNs_ != 0 && at - lastStarveNs_ < kStarveWindowNs;
        lastStarveNs_ = at;
        return again;
    }

    void stopLocked() {
        {
            std::lock_guard<std::mutex> lk(ctlMu_);
            quit_ = true;
        }
        ctlCv_.notify_all();
        if (ctl_.joinable()) ctl_.join();
        for (auto& l : lanes_) l.stop();
    }
    void controlLoop() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(ctlMu_);
                const auto woken = [&] { return wake_ || quit_; };
                if (phase_ != Phase::Long) ctlCv_.wait_for(lk, std::chrono::milliseconds(10), woken);
                else if (want_.load()) ctlCv_.wait_for(lk, std::chrono::seconds(1), woken);   // a letiltás ideje lejárhat
                else ctlCv_.wait(lk, woken);
                if (quit_) return;
                wake_ = false;
            }
            tick();
        }
    }

    std::array<LiveUpsampleBridge, 2> lanes_;
    std::vector<float> mix_;                    // az átúsztatás másik útja (előre foglalva)
    Clock clock_ = &steadyNs;
    bool manual_ = false;

    std::mutex apiMu_;                          // configure / start / stop
    std::mutex ctlMu_;                          // a vezérlőszál ébresztése
    std::condition_variable ctlCv_;
    std::thread ctl_;
    bool wake_ = false, quit_ = false;          // ctlMu_

    // Csak a vezérlőszál, illetve álló vezérlőszálnál a configure()
    Phase phase_ = Phase::Long;
    uint32_t src_ = 0, dst_ = 0;                // a valós idejű szál is olvassa: csak configured_ == false mellett változik
    audioopt::AudioOptions opts_;
    double prefillMs_ = 0.0;
    int fails_ = 0;
    int64_t blockedUntil_ = 0;
    uint64_t under_ = 0;
    int64_t pendNs_ = 0, lastStarveNs_ = 0;

    std::atomic<bool> configured_{false};
    std::atomic<bool> worth_{false};
    std::atomic<bool> want_{false};
    std::atomic<bool> releaseNow_{false};
    std::atomic<bool> blocked_{false};
    std::atomic<bool> quietBroken_{false};
    std::atomic<int> cur_{kLong};
    std::atomic<int> cmd_{kNone};
    std::atomic<uint32_t> feed_{1u << kLong};   // melyik út kap bemenetet
    std::atomic<int> inPush_{0}, inPull_{0};
    std::atomic<uint64_t> switches_{0};
    std::atomic<int64_t> lastInNs_{0}, lastPauseNs_{0}, lastSoundNs_{0};
    std::atomic<double> inBlockMs_, outBlockMs_;

    size_t burst_ = 0;                          // csak a rögzítő szál
    bool fading_ = false;                       // csak a kimenet szála (és álló kimenetnél a configure)
    int fadeTo_ = kLong;
    size_t fadePos_ = 0, fadeLen_ = 1;
};

}  // namespace ee_analyzer::livebridge
