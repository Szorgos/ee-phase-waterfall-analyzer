#pragma once
/**
 * @file film_audio_pipe.hpp
 * @brief A film hangjának csöve és kimenete (film_audio.hpp; POSIX-rendszerekre). A cső egy csak a felhasználónak elérhető
 *        névvel ellátott cső egy saját, ideiglenes mappában; a libmpv ide ír, akár ebben, akár egy másik folyamatban fut.
 *
 * A csövet egy saját szál mindig azonnal kiüríti. Ha megtelne, a libmpv írás közben megállna, és minden hívása várna rá.
 *
 * A hold(), az arm() és az open() a vezérlő szálán jön, és legfeljebb kWaitMs-ig vár; hangszálról nem hívhatók.
 */
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "file_player.hpp"   // PlayerOutput
#include "film_audio.hpp"

namespace aq_video {

class FilmAudioPipe {
public:
    static constexpr int kWaitMs = 250;

    /** output: a lejátszó megosztott kimenete, nem birtokolt; a film idejére csak ezé. */
    explicit FilmAudioPipe(ee_analyzer::player::PlayerOutput& output) : output_(output) {}
    ~FilmAudioPipe() { close(); }
    FilmAudioPipe(const FilmAudioPipe&) = delete;
    FilmAudioPipe& operator=(const FilmAudioPipe&) = delete;

    /** A cső és a kimenet megnyitása; false: err. Utána a dspLatencyFrames() már a lánc valódi késését adja. */
    bool open(uint32_t rate, std::string& err);
    void close();
    bool isOpen() const { return reader_.joinable(); }

    /** A libmpv beállításai ehhez a csőhöz (ao, formátum); az open() után. */
    std::vector<std::pair<std::string, std::string>> mpvOptions() const;

    /** Elhallgatás, a láncban maradt hang ürítése. Szünet, tekerés és leállás előtt; ismételve hatástalan. */
    void hold();
    /** Új indulás: a cső, a gyűrű és a lánc üres, a következő minta a film mostani helye. Csak álló libmpv mellett. */
    void arm();
    void finish() { audio_.finish(); }
    /** A film végén: a kimenet lezárul (ne ébressze a gépet), a cső megmarad; a következő arm() újra megnyitja. */
    void rest();
    /** A pihenő kimenet újranyitása (az arm() is ezt teszi); false: közben zene szól. */
    bool wake(std::string& err);
    /** A film vége után a láncból is kiment minden. */
    bool done() const;
    bool lost() const { return audio_.lost(); }
    float takePeak() { return audio_.takePeak(); }
    double driftPpm() const { return audio_.driftPpm(); }
    /** Ennyivel az írás után szól egy minta, az eszköz saját késése nélkül (s). */
    double latencySeconds() const { return FilmAudio::kReserveSec + static_cast<double>(output_.dspLatencyFrames()) / audio_.rate(); }

private:
    void run();
    bool openOutput(std::string& err);
    bool waitFor(const std::function<bool()>& ready) const;

    ee_analyzer::player::PlayerOutput& output_;
    FilmAudio audio_;
    std::string dir_, path_;
    int rd_ = -1, wr_ = -1;                       // wr_: saját írókéz, hogy a cső az író cseréjekor se érjen véget
    int wake_[2] = { -1, -1 };
    std::thread reader_;
    std::mutex m_;
    std::condition_variable cv_;
    bool quit_ = false, wantArm_ = false;
    bool resting_ = false;                        // csak a hívó szálé
    std::atomic<uint64_t> calls_{ 0 }, dryAt_{ 0 };   // a hangszál által kiadott keretek; ennyinél ürült ki a gyűrű (0: még nem)
};

} // namespace aq_video
