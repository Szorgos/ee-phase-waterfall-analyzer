/**
 * @file film_audio_pipe.cpp
 * @brief A film hangjának csöve és kimenete (lásd film_audio_pipe.hpp).
 */
#include "film_audio_pipe.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace aq_video {

namespace {
void closeFd(int& fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
}
std::string why(const char* what) { return std::string(what) + ": " + std::strerror(errno); }
constexpr size_t kFrameBytes = 2 * sizeof(float);
constexpr int kFastMs = 5, kSlowMs = 50, kIdleMs = 250;   // ilyen sűrűn néz a csőbe film közben, 1 s és 10 s csend után
#ifdef AQ_TEST_FIFO_NO_WAKE
constexpr short kPipeEvents = 0;        // teszt: a poll() a csőnél nem ébreszt, mint macOS-en
#else
constexpr short kPipeEvents = POLLIN;
#endif
} // namespace

bool FilmAudioPipe::waitFor(const std::function<bool()>& ready) const {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kWaitMs);
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool FilmAudioPipe::open(uint32_t rate, std::string& err) {
    close();
    audio_.prepare(rate);
    std::error_code ec;
    std::string dir = (std::filesystem::temp_directory_path(ec) / "aqulify-film-XXXXXX").string();
    if (ec || !::mkdtemp(dir.data())) { err = why("ideiglenes mappa"); return false; }   // 0700
    dir_ = dir;
    path_ = dir_ + "/hang";
    // előbb az olvasó: enélkül a nem várakozó írókéz nem nyílna meg
    if (::mkfifo(path_.c_str(), 0600) != 0 || (rd_ = ::open(path_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0 ||
        (wr_ = ::open(path_.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC)) < 0 || ::pipe(wake_) != 0) {
        err = why("a hang csöve");
        close();
        return false;
    }
    for (int fd : wake_) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, O_NONBLOCK);
    }
    calls_ = dryAt_ = 0;
    if (!openOutput(err)) {
        close();
        return false;
    }
    quit_ = wantArm_ = resting_ = false;
    reader_ = std::thread([this] { run(); });
    return true;
}

bool FilmAudioPipe::openOutput(std::string& err) {
    if (!output_.open(audio_.rate(), [this](float* out, size_t n) {
            audio_.render(out, n);
            const uint64_t at = calls_.fetch_add(n, std::memory_order_relaxed) + n;
            if (dryAt_.load(std::memory_order_relaxed) == 0 && audio_.drained()) dryAt_.store(at, std::memory_order_release);
        }, &err)) return false;
    // néhány néma blokk: a lánc a saját késését csak feldolgozás közben tudja meg
    const uint64_t from = calls_.load(std::memory_order_relaxed);
    output_.setActive(true);
    waitFor([this, from] { return calls_.load(std::memory_order_relaxed) >= from + audio_.rate() / 50; });
    output_.setActive(false);
    return true;
}

void FilmAudioPipe::close() {
    if (reader_.joinable()) {
        hold();
        { std::lock_guard<std::mutex> l(m_); quit_ = true; }
        (void)!::write(wake_[1], "q", 1);
        reader_.join();
        output_.close();
    }
    closeFd(rd_);
    closeFd(wr_);
    closeFd(wake_[0]);
    closeFd(wake_[1]);
    if (!path_.empty()) ::unlink(path_.c_str());
    if (!dir_.empty()) ::rmdir(dir_.c_str());
    path_.clear();
    dir_.clear();
}

std::vector<std::pair<std::string, std::string>> FilmAudioPipe::mpvOptions() const {
    return { { "ao", "pcm" }, { "ao-pcm-file", path_ }, { "ao-pcm-waveheader", "no" }, { "audio-samplerate", std::to_string(audio_.rate()) } };
}

void FilmAudioPipe::hold() {
    if (!reader_.joinable() || audio_.silent()) return;
    audio_.hold();
    if (output_.startDspPauseFade(audio_.rate())) waitFor([this] { return output_.dspPauseFadeDone(); });   // a lánc végén halkul: a hosszú szűrőben lévő hang sem szól tovább
    waitFor([this] { return audio_.silent(); });
    output_.lock();
    output_.flush();
    output_.unlock();
    output_.setActive(false);
    output_.clearDspPauseFade();
}

void FilmAudioPipe::rest() {
    if (!reader_.joinable() || resting_) return;
    hold();
    output_.close();
    resting_ = true;
}

bool FilmAudioPipe::wake(std::string& err) {
    if (resting_ && !openOutput(err)) return false;
    resting_ = false;
    (void)!::write(wake_[1], "w", 1);   // film jön: az olvasó újra sűrűn nézzen a csőbe
    return true;
}

void FilmAudioPipe::arm() {
    if (!reader_.joinable()) return;
    if (std::string err; !wake(err)) return;   // közben zene szól: a film néma marad, amíg le nem áll
    hold();
    std::unique_lock<std::mutex> l(m_);
    wantArm_ = true;
    (void)!::write(wake_[1], "a", 1);
    cv_.wait_for(l, std::chrono::milliseconds(kWaitMs), [this] { return !wantArm_; });
    l.unlock();
    output_.setActive(true);
}

bool FilmAudioPipe::done() const {
    if (!audio_.drained()) return false;
    const uint64_t dry = dryAt_.load(std::memory_order_acquire);
    return dry != 0 && calls_.load(std::memory_order_relaxed) >= dry + output_.dspLatencyFrames();
}

void FilmAudioPipe::run() {
    std::vector<char> buf(256 * 1024);
    size_t have = 0;                              // egy keret eleje is maradhat az előző olvasásból
    const auto drain = [&](bool keep) {           // igaz, ha volt mit olvasni
        bool any = false;
        for (;;) {
            const ssize_t n = ::read(rd_, buf.data() + have, buf.size() - have);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return any;
            any = true;
            if (!keep) continue;
            have += static_cast<size_t>(n);
            const size_t frames = have / kFrameBytes;
            audio_.write(reinterpret_cast<const float*>(buf.data()), frames);
            have -= frames * kFrameBytes;
            std::memmove(buf.data(), buf.data() + frames * kFrameBytes, have);
        }
    };
    // A macOS poll()-ja a névvel ellátott csőnél nem ébreszt fel, ha az adat várakozás közben jön: a cső megtelne, és a libmpv
    // írás közben örökre megállna. Ezért a várakozásnak mindig van határideje, és lejártakor is olvasunk.
    using clock = std::chrono::steady_clock;
    clock::time_point last = clock::now();        // az utolsó adat vagy kérés
    bool more = false;                            // az előbb jött adat: a megtelt csőre váró író azonnal folytatja
    for (;;) {
        pollfd p[2] = { { rd_, kPipeEvents, 0 }, { wake_[0], POLLIN, 0 } };
        const auto calm = clock::now() - last;
        if (::poll(p, 2, more ? 1 : calm < std::chrono::seconds(1) ? kFastMs : calm < std::chrono::seconds(10) ? kSlowMs : kIdleMs) < 0 && errno != EINTR)
            std::this_thread::sleep_for(std::chrono::milliseconds(kFastMs));
        char c[16];
        bool asked = false;
        while (::read(wake_[0], c, sizeof c) > 0) asked = true;
        if (asked) {
            last = clock::now();
            std::lock_guard<std::mutex> l(m_);
            if (quit_) return;
            if (wantArm_) {
                have = 0;
                drain(false);
                output_.lock();                   // a hangszál közben nem fut
                output_.flush();
                audio_.arm();
                output_.unlock();
                dryAt_ = 0;
                wantArm_ = false;
                cv_.notify_all();
                more = false;
                continue;
            }
        }
        more = drain(true);
        if (more) last = clock::now();
    }
}

} // namespace aq_video
