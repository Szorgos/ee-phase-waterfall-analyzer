#pragma once
/**
 * @file output_turns.hpp
 * @brief Kié a hangkimenet: a zenéé vagy a filmé (macOS). Ahol a film hangja is a lejátszó kimenetén és DSP-láncán szól, ott a
 *        kettő soha nem futtathatja egyszerre a láncot, és egyik sem zárhatja le a másik hangját.
 *
 * - Aki megnyitja, azé. A zene (szám, rádió, mérőjel) mindig elveheti a filmtől; a film a zenétől soha.
 * - Akitől elvették, annak minden későbbi hívása (hold, flush, close…) hatástalan. A sor ettől függetlenül leállítja a filmet,
 *   de a visszajelzését a híd szálán nem tudja megvárni (VideoController::waitStopped).
 * - Az átvétel halkítással megy: a film hangja és a láncban lévő maradéka 10 ms alatt elhallgat, és csak utána nyílik a zene.
 * - A kizárólagos kimenet is ezt a láncot futtatja: annak a megnyitása is elveszi a filmtől.
 *
 * A hangszálon itt nincs zár és foglalás. A többi hívás bármely szálról jöhet; a film hívásai egy zár alatt futnak, a zenééi
 * közül csak a megnyitás és a lezárás.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "file_player.hpp"   // PlayerOutput

namespace ee_analyzer::player {

class FilmOutput;

/** A közös állapot; a két oldalnál tovább él. */
class OutputTurns {
    friend class FilmOutput;
    friend class MusicOutput;
    std::recursive_mutex m_;       // a film lock()…unlock() párja alatt is tart, közben ugyanaz a szál a flush()-t is hívja
    FilmOutput* film_ = nullptr;   // nyitott filmhang
    int music_ = 0;                // nyitott zenei kimenetek
};

/** A film oldala; a kimenet nem az övé. */
class FilmOutput final : public PlayerOutput {
public:
    static constexpr int kFadeMs = 10, kWaitMs = 250;

    FilmOutput(PlayerOutput& output, OutputTurns& turns) : o_(output), t_(turns) {}
    ~FilmOutput() override { close(); }

    /** false, ha épp zene (szám, rádió, mérőjel) szól. */
    bool open(uint32_t rate, RenderFn render, std::string* error) override {
        std::lock_guard<std::recursive_mutex> l(t_.m_);
        close();
        taken_ = false;
        if (t_.music_ > 0) {
            if (error) *error = "a kimeneten zene szól";
            return false;
        }
        rate_ = rate;
        step_ = 1000.0f / static_cast<float>(rate * kFadeMs);
        gain_ = 1.0f;
        leaving_ = quiet_ = active_ = false;
        if (!o_.open(rate, [this, render = std::move(render)](float* out, size_t n) { play(render, out, n); }, error)) return false;
        t_.film_ = this;
        return true;
    }
    void close() override {
        std::lock_guard<std::recursive_mutex> l(t_.m_);
        if (!mine()) return;
        o_.close();
        t_.film_ = nullptr;
    }
    /** A zene elvette, és azóta nem nyílt újra. */
    bool taken() const { return taken_.load(); }

    void setActive(bool on) override { if (Turn t{ *this }) { active_ = on; o_.setActive(on); } }
    void lock() override { t_.m_.lock(); if (mine()) o_.lock(); }
    void unlock() override { if (mine()) o_.unlock(); t_.m_.unlock(); }
    void flush() override { if (Turn t{ *this }) o_.flush(); }
    uint64_t consumedFrames() const override { Turn t{ *this }; return t ? o_.consumedFrames() : UINT64_MAX; }
    uint64_t dspLatencyFrames() const override { Turn t{ *this }; return t ? o_.dspLatencyFrames() : 0; }
    bool startDspPauseFade(uint32_t rate) override { Turn t{ *this }; return t && o_.startDspPauseFade(rate); }
    bool dspPauseFadeDone() const override { Turn t{ *this }; return !t || o_.dspPauseFadeDone(); }
    void clearDspPauseFade() override { if (Turn t{ *this }) o_.clearDspPauseFade(); }
    uint32_t actualRate() const override { Turn t{ *this }; return t ? o_.actualRate() : 0; }

private:
    friend class MusicOutput;
    /** Egy hívás idejére a zár; hamis, ha a kimenet már nem a filmé. */
    struct Turn {
        explicit Turn(const FilmOutput& f) : l(f.t_.m_), ok(f.mine()) {}
        explicit operator bool() const { return ok; }
        std::lock_guard<std::recursive_mutex> l;
        bool ok;
    };
    bool mine() const { return t_.film_ == this; }

    /** A hangszálon: a film hangja, és ha elveszik tőle, a halkítása. */
    void play(const RenderFn& render, float* out, size_t n) {
        render(out, n);
        if (!leaving_.load(std::memory_order_acquire)) return;
        for (size_t i = 0; i < n; ++i) {
            gain_ = std::max(0.0f, gain_ - step_);
            out[2 * i] *= gain_;
            out[2 * i + 1] *= gain_;
        }
        if (gain_ <= 0.0f) quiet_.store(true, std::memory_order_release);
    }

    /** A zene szálán, a zár alatt: halkítás, a lánc kiürítése, lezárás. */
    void give() {
        if (active_) {   // szünetben nincs mit halkítani
            leaving_.store(true, std::memory_order_release);
            const bool chain = o_.startDspPauseFade(rate_);   // a hosszú szűrőben lévő hang sem szólhat tovább
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kWaitMs);
            while ((!quiet_.load(std::memory_order_acquire) || (chain && !o_.dspPauseFadeDone())) && std::chrono::steady_clock::now() < until)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        o_.lock();
        o_.flush();
        o_.unlock();
        o_.setActive(false);
        o_.clearDspPauseFade();
        o_.close();
        t_.film_ = nullptr;
        taken_ = true;
    }

    PlayerOutput& o_;
    OutputTurns& t_;
    uint32_t rate_ = 48000;
    bool active_ = false;                          // a zár alatt
    std::atomic<bool> leaving_{ false }, quiet_{ false }, taken_{ false };
    float gain_ = 1.0f, step_ = 0.0f;              // nyitott kimenetnél csak a hangszálé
};

/** A zene oldala: egy kimenet (megosztott vagy kizárólagos), amelyet a megnyitás előtt a filmtől is elvesz. */
class MusicOutput final : public PlayerOutput {
public:
    MusicOutput(std::unique_ptr<PlayerOutput> output, OutputTurns& turns) : o_(std::move(output)), t_(turns) {}
    ~MusicOutput() override { close(); }

    bool open(uint32_t rate, RenderFn render, std::string* error) override {
        return take([&] { return o_->open(rate, std::move(render), error); });
    }
    bool openWide(uint32_t rate, bool wideFirst, RenderWideFn render, std::string* error) override {
        return take([&] { return o_->openWide(rate, wideFirst, std::move(render), error); });
    }
    bool takesExact() const override { return open_ && o_->takesExact(); }
    bool openDop(uint32_t rate, RenderDopFn render, std::string* error) override {
        return take([&] { return o_->openDop(rate, std::move(render), error); });
    }
    void close() override {
        std::lock_guard<std::recursive_mutex> l(t_.m_);
        if (!open_.exchange(false)) return;   // különben a film kimenetét zárná le
        o_->close();
        --t_.music_;
    }

    // Nyitott zenei kimenetet a film nem vehet el, ezért itt zár nem kell; zárt kimenetnél minden hívás hatástalan
    void setActive(bool on) override { if (open_) o_->setActive(on); }
    // Mindig ugyanaz a zár: a kettő között más szál is nyithat vagy zárhat (az a lezárással az unlock()-ig vár)
    void lock() override { o_->lock(); }
    void unlock() override { o_->unlock(); }
    void flush() override { if (open_) o_->flush(); }
    uint64_t consumedFrames() const override { return open_ ? o_->consumedFrames() : UINT64_MAX; }
    uint64_t dspLatencyFrames() const override { return open_ ? o_->dspLatencyFrames() : 0; }
    bool startDspPauseFade(uint32_t rate) override { return open_ && o_->startDspPauseFade(rate); }
    bool dspPauseFadeDone() const override { return !open_ || o_->dspPauseFadeDone(); }
    void clearDspPauseFade() override { if (open_) o_->clearDspPauseFade(); }
    bool settlesOnRateChange() const override { return o_->settlesOnRateChange(); }
    std::vector<uint32_t> supportedRates() const override { return o_->supportedRates(); }
    uint32_t actualRate() const override { return open_ ? o_->actualRate() : 0; }
    uint64_t lateAudioPeriods() const noexcept override { return o_->lateAudioPeriods(); }
    bool threadIsMmcss() const noexcept override { return o_->threadIsMmcss(); }
    load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept override { return o_->dspCpuSnapshot(); }

private:
    template <class Open>
    bool take(Open&& open) {
        std::lock_guard<std::recursive_mutex> l(t_.m_);
        close();
        if (t_.film_) t_.film_->give();
        if (!open()) return false;
        ++t_.music_;
        open_ = true;
        return true;
    }

    std::unique_ptr<PlayerOutput> o_;
    OutputTurns& t_;
    std::atomic<bool> open_{ false };
};

} // namespace ee_analyzer::player
