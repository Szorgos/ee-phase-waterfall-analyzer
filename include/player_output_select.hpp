#pragma once
/**
 * @file player_output_select.hpp
 * @brief Választó a beépített lejátszó két kimenete között: megosztott (Linux: PipeWire, az „Aqulify” eszközre, a
 *        rendszer DSP-útján) és kizárólagos (Linux: közvetlen ALSA). A választás a következő hangfolyam megnyitásától
 *        hat; ha a kizárólagos kimenet nem nyitható meg (foglalt eszköz, nem támogatott mintavétel…), a lejátszó a
 *        megosztottra lép vissza, és az okot megőrzi (fallback()).
 */
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "file_player.hpp"

namespace ee_analyzer::player {

class SelectablePlayerOutput : public PlayerOutput {
public:
    SelectablePlayerOutput(std::unique_ptr<PlayerOutput> shared, std::unique_ptr<PlayerOutput> exclusive)
        : shared_(std::move(shared)), exclusive_(std::move(exclusive)) {}
    ~SelectablePlayerOutput() override { close(); }

    /** A kizárólagos kimenet kérése (a következő megnyitástól). */
    void setExclusive(bool on) { want_ = on; }
    bool wantExclusive() const { return want_.load(); }
    /**
     * A kizárólagos kimenet tiltása, a kéréstől (setExclusive) függetlenül: élő keresztváltónál a kizárólagos út teljes
     * sávú jelet adna egy hangszóróra (crossover_guard.hpp). A következő megnyitás már a megosztott kimenetre megy; a
     * most nyitott kizárólagos hangfolyamot a hívó nyitja újra. Igaz, ha ilyen most nyitva van.
     */
    bool setExclusiveBlocked(bool on) {
        blocked_ = on;
        return on && exclusiveActive();
    }
    bool exclusiveBlocked() const { return blocked_.load(); }
    /** Most a kizárólagos kimenet szól-e (nyitott hangfolyam). */
    bool exclusiveActive() const { return cur_.load() == exclusive_.get() && cur_.load() != nullptr; }
    /** A legutóbbi visszalépés oka (üres: nem volt). */
    std::string fallback() const { std::lock_guard<std::mutex> lk(m_); return fallback_; }
    PlayerOutput* exclusiveOutput() { return exclusive_.get(); }
    PlayerOutput* sharedOutput() { return shared_.get(); }

    /** Értesítés a kizárólagos kimenet tényleges aktiválódásáról / bezárásáról (pl. őrszem elnyomása ALSA alatt). */
    void setExclusiveChangedCallback(std::function<void(bool active)> fn) {
        std::lock_guard<std::mutex> lk(cbMu_);
        onExclusiveChanged_ = std::move(fn);
    }

    /**
     * Egy működő közvetlen (kizárólagos) kimenet lezárása után, a megosztott kimenet megnyitása előtt hívódik:
     * a motor itt várhat rövid ideig, amíg a hangrendszer (WirePlumber) visszaveszi az imént elengedett DAC-ot.
     * Ha korábban nem volt aktív kizárólagos kimenet (csak a nyitása sikertelen volt), nem fut le.
     */
    void setBeforeFallbackToSharedHook(std::function<void()> fn) {
        std::lock_guard<std::mutex> lk(cbMu_);
        beforeFallbackToShared_ = std::move(fn);
    }

    bool open(uint32_t sampleRate, RenderFn render, std::string* error) override {
        return openWith([&](PlayerOutput& o, std::string* e) { return o.open(sampleRate, render, e); }, error);
    }
    bool openWide(uint32_t sampleRate, bool wideFirst, RenderWideFn render, std::string* error) override {
        return openWith([&](PlayerOutput& o, std::string* e) { return o.openWide(sampleRate, wideFirst, render, e); }, error);
    }
    bool takesExact() const override { PlayerOutput* c = cur_.load(); return c && c->takesExact(); }

private:
    template <class Open>
    bool openWith(Open&& openOn, std::string* error) {
        const bool wasExclusive = exclusiveActive();
        close();
        if (want_.load() && !blocked_.load() && exclusive_) {
            std::string why;
            if (openOn(*exclusive_, &why)) {
                cur_ = exclusive_.get();
                // A tiltás a megnyitás közben is jöhetett: vagy itt látszik, vagy a setExclusiveBlocked látja a nyitott folyamot
                if (!blocked_.load()) {
                    setFallback("");
                    notifyExclusive(true);
                    return true;
                }
                cur_ = nullptr;
                exclusive_->close();
                why = kBlockedReason;
            }
            setFallback(why.empty() ? "a kizárólagos kimenet nem nyitható meg" : why);
        } else if (want_.load() && blocked_.load()) {
            setFallback(kBlockedReason);
        } else {
            setFallback("");
        }
        if (wasExclusive) {
            std::function<void()> hook;
            { std::lock_guard<std::mutex> lk(cbMu_); hook = beforeFallbackToShared_; }
            if (hook) hook();
        }
        if (!openOn(*shared_, error)) return false;
        cur_ = shared_.get();
        return true;
    }

public:
    bool openDop(uint32_t dopSampleRate, RenderDopFn render, std::string* error) override {
        close();
        if (want_.load() && !blocked_.load() && exclusive_) {
            std::string why;
            if (exclusive_->openDop(dopSampleRate, std::move(render), &why)) {
                cur_ = exclusive_.get();
                if (!blocked_.load()) {
                    setFallback("");
                    notifyExclusive(true);
                    return true;
                }
                cur_ = nullptr;
                exclusive_->close();
                why = "notAllowed";
            }
            // DoP esetén nincs visszalépés a megosztott kimenetre (az nem támogatja a DoP-ot)
            const std::string fb = why.empty() ? "format" : why;
            setFallback(fb);
            if (error) *error = fb;
            return false;
        }
        setFallback("");
        if (error) *error = "notAllowed";
        return false;
    }
    void close() override {
        if (PlayerOutput* c = cur_.exchange(nullptr)) {
            const bool wasExcl = (c == exclusive_.get());
            c->close();
            if (wasExcl) notifyExclusive(false);
        }
    }
    void setActive(bool active) override { if (PlayerOutput* c = cur_.load()) c->setActive(active); }
    void lock() override { if (PlayerOutput* c = cur_.load()) c->lock(); else idle_.lock(); }
    void unlock() override { if (PlayerOutput* c = cur_.load()) c->unlock(); else idle_.unlock(); }
    void flush() override { if (PlayerOutput* c = cur_.load()) c->flush(); }
    uint64_t consumedFrames() const override { PlayerOutput* c = cur_.load(); return c ? c->consumedFrames() : UINT64_MAX; }
    uint64_t dspLatencyFrames() const override { PlayerOutput* c = cur_.load(); return c ? c->dspLatencyFrames() : 0; }
    bool startDspPauseFade(uint32_t sampleRate) override {
        PlayerOutput* c = cur_.load();
        return c ? c->startDspPauseFade(sampleRate) : false;
    }
    bool dspPauseFadeDone() const override {
        PlayerOutput* c = cur_.load();
        return !c || c->dspPauseFadeDone();
    }
    void clearDspPauseFade() override {
        if (PlayerOutput* c = cur_.load()) c->clearDspPauseFade();
    }
    bool settlesOnRateChange() const override { PlayerOutput* c = cur_.load(); return c && c->settlesOnRateChange(); }
    std::vector<uint32_t> supportedRates() const override {
        if (want_.load() && !blocked_.load() && exclusive_) return exclusive_->supportedRates();
        if (shared_) return shared_->supportedRates();
        return PlayerOutput::supportedRates();
    }
    uint32_t actualRate() const override {
        if (PlayerOutput* c = cur_.load()) return c->actualRate();
        return 0;
    }
    /** T3: mindkét kimenet halmozott elkésett periódusai (kimenetváltáskor sem csökken). */
    uint64_t lateAudioPeriods() const noexcept override {
        return (shared_ ? shared_->lateAudioPeriods() : 0u) + (exclusive_ ? exclusive_->lateAudioPeriods() : 0u);
    }
    /** A kimeneti hangszál halmozott CPU- és hangideje (mindkét kimenet összege, hogy váltáskor se csökkenjen). */
    load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept override {
        const auto s = shared_ ? shared_->dspCpuSnapshot() : load::ThreadCpuSnapshot{};
        const auto e = exclusive_ ? exclusive_->dspCpuSnapshot() : load::ThreadCpuSnapshot{};
        return load::ThreadCpuSnapshot{ s.cpuTimeNs + e.cpuTimeNs, s.audioTimeNs + e.audioTimeNs };
    }

private:
    static constexpr const char* kBlockedReason = "élő keresztváltónál nincs kizárólagos kimenet";
    void setFallback(const std::string& s) { std::lock_guard<std::mutex> lk(m_); fallback_ = s; }
    void notifyExclusive(bool active) {
        std::function<void(bool)> fn;
        { std::lock_guard<std::mutex> lk(cbMu_); fn = onExclusiveChanged_; }
        if (fn) fn(active);
    }

    std::unique_ptr<PlayerOutput> shared_, exclusive_;
    std::atomic<PlayerOutput*> cur_{nullptr};
    std::atomic<bool> want_{false};
    std::atomic<bool> blocked_{false};
    std::mutex idle_;
    mutable std::mutex m_;
    std::string fallback_;
    mutable std::mutex cbMu_;
    std::function<void(bool)> onExclusiveChanged_;
    std::function<void()> beforeFallbackToShared_;
};

} // namespace ee_analyzer::player
