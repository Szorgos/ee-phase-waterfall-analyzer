/**
 * @file quiet_mode.cpp
 * @brief A háttérmunka várakozása és az „Audiofil úri huncutság” motorrésze (a leírás: quiet_mode.hpp).
 */
#include "quiet_mode.hpp"

#include <algorithm>

#include "file_player.hpp"

namespace ee_analyzer::player {

QuietMode::QuietMode(FilePlayer& player, std::chrono::milliseconds grace, std::string cgroupFile, std::string cgroupRoot)
    : player_(player), grace_(grace), swap_(std::move(cgroupFile), std::move(cgroupRoot)) {
    swap_.recover();
}

void QuietMode::setEnabled(bool on) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (enabled_.exchange(on) == on || quit_) return;
        dirty_ = true;
        if (on && !thread_.joinable()) thread_ = std::thread([this] { loop(); });
    }
    cv_.notify_all();
}

void QuietMode::setMeasuring(bool on) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (measuring_.exchange(on) == on) return;
        dirty_ = true;
    }
    cv_.notify_all();
}

void QuietMode::stop() {
    {
        std::lock_guard<std::mutex> lk(m_);
        quit_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void QuietMode::loop() {
    std::unique_lock<std::mutex> lk(m_);
    while (!quit_) {
        dirty_ = false;
        lk.unlock();
        step();
        lk.lock();
        const auto woken = [this] { return quit_ || dirty_; };
        if (enabled_) cv_.wait_for(lk, std::chrono::seconds(1), woken);
        else cv_.wait(lk, woken);
    }
    lk.unlock();
    leave();
    reason_ = "off";
}

void QuietMode::step() {
    const auto now = std::chrono::steady_clock::now();
    const bool live = player_.audibleIsLive(), playing = player_.isPlaying();
    if (playing && !live) lastPlay_ = now;
    const char* why = "";
    if (!enabled_) why = "off";
    else if (measuring_) why = "measuring";
    else if (live) why = "live";
    else if (!playing && !(active_ && now - lastPlay_ < grace_)) why = other_ ? "other_source" : "idle";
    if (*why) {
        leave();
        reason_ = why;
        return;
    }
    noSwap_ = swap_.engage();   // minden körben: a rendszer közben felülírhatta
    player_.setMemoryLock(!noSwap_);
    player_.askThreadSched();
    active_ = true;
    reason_ = "";
}

void QuietMode::leave() {
    if (!active_.exchange(false)) return;
    noSwap_ = false;
    player_.setMemoryLock(false);
    swap_.release();
}

std::chrono::milliseconds QuietMode::backgroundWait() const {
    using std::chrono::milliseconds;
    const milliseconds since = player_.sincePlaying();
    if (since >= grace_ || measuring_ || player_.audibleIsLive()) return milliseconds(0);
    return (std::min)(grace_ - since, milliseconds(10000));
}

std::string QuietMode::json() const {
    const bool active = active_.load(), noSwap = noSwap_.load();
    std::string s = std::string("{\"active\":") + (active ? "true" : "false") + ",\"reason\":\"" + (active ? "" : reason_.load()) + "\"";
    if (!active) {
        s += ",\"memory\":\"off\",\"lockBy\":\"\"";
    } else if (noSwap) {
        s += ",\"memory\":\"full\",\"lockBy\":\"noswap\"";   // nem rögzítés: MB-szám nincs
    } else {
        const FilePlayer::LockInfo k = player_.memoryLockInfo();
        const auto mb = [](uint64_t b) { return std::to_string((b + (1u << 20) - 1) >> 20); };
        s += std::string(",\"memory\":\"") + (k.locked == 0 ? "failed" : k.locked < k.want ? "partial" : "full") + "\",\"lockBy\":\"" +
             (k.locked ? pagelock::callName() : "") + "\",\"lockedMb\":" + std::to_string(k.locked >> 20) + ",\"wantMb\":" + mb(k.want);
    }
    const FilePlayer::ThreadSched t = player_.threadSched();
    using K = FilePlayer::ThreadSched::Kind;
    if (active && t.kind != K::Unknown) {
        s += std::string(",\"rt\":\"") + (t.kind == K::Normal ? "normal" : "realtime") + "\",\"rtBy\":\"" +
             (t.kind == K::Fifo ? "sched_fifo" : t.kind == K::Rr ? "sched_rr" : t.kind == K::Mmcss ? "mmcss" : "") + "\"";
        if (t.kind == K::Fifo || t.kind == K::Rr) s += ",\"rtPrio\":" + std::to_string(t.priority);
    } else {
        s += ",\"rt\":\"unknown\"";
    }
    return s + ",\"underruns\":" + std::to_string(player_.underruns()) + "}";
}

} // namespace ee_analyzer::player
