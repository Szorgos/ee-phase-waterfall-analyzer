#pragma once
/**
 * @file video_thumbs.hpp
 * @brief Kis képek a filmekből: előnézet az idővonalhoz és bélyegkép a sorhoz.
 *
 * Saját, második libmpv-példány és saját szál a legkisebb elsőbbséggel (a libmpv szálai öröklik), a processzoron, két
 * dekódolószállal: a lejátszást nem lassíthatja. Az előnézetek közül mindig csak a legutóbb kért készül el. A példány
 * csak addig él, amíg kell (utána kSpareSeconds). A bélyegképek a felhasználó gyorsítótárában maradnak, korlátozott
 * helyen (kMaxFiles, kMaxBytes; a legrégebben használt megy). Hálózati filmből nem készül kép.
 *
 * A képek "data:" címként mennek a lapnak, így az útvonalat a lap itt sem látja.
 */
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#include "mpv_api.hpp"
#include "video_film.hpp"

namespace aq_video {

class Thumbs {
public:
    static constexpr int kWidth = 256, kSpareSeconds = 20;
    static constexpr size_t kMaxFiles = 300, kMaxBytes = 8 * 1024 * 1024;

    /** emit: egy JSON-objektum a lapnak, az ablak szálán: {"event":"preview","token","t","src"}, {"event":"poster","id","src"},
     *  {"event":"shot","src"}. Üres src: nincs kép. */
    Thumbs(const aq_mpv::Api& api, std::function<void(const std::string& json)> emit);
    ~Thumbs();
    Thumbs(const Thumbs&) = delete;
    Thumbs& operator=(const Thumbs&) = delete;

    /** A film azonosítója az útvonalból (ugyanaz, mint a motorban), és megjegyzi, hol van. */
    std::string learn(const std::string& path);
    /** A most játszott film: az előnézetek ebből készülnek (0: nincs). */
    void film(uint64_t token, const std::string& path);
    void preview(double t);
    void poster(const std::string& id);
    /** A most játszott film képe a fekete csíkok nélkül; a válasz az ablak szálán (w = 0: nincs csík, vagy nem dönthető el). */
    void crop(uint64_t token, std::function<void(uint64_t token, const Crop&)> done);
    /** A film feliratsorai a hely körül ({"event":"lines","token","from","to","lines":[{"t","text"}]}); ext: külső feliratfájl. */
    void lines(double at, int sid, const std::string& ext);
    /** Mentett pillanatkép kicsiben. */
    void shot(const std::string& file);
    /** A legrégebben használt képek törlése a korlátig; a tesztek közvetlenül is hívják. */
    static void prune(const std::filesystem::path& dir, size_t maxFiles, size_t maxBytes);

private:
    struct Alive;
    void run();
    std::string readLines(const std::string& path, double from, double to, int sid, const std::string& ext, bool video);
    bool open(const std::string& path);
    void close();
    bool waitFor(int event, double seconds);
    bool frame();
    Crop findCrop();
    bool darkEdges(double t, int w, int h, int& first, int& last, bool rows);
    std::string grab(double t);
    void post(std::string json);
    bool quitting();

    aq_mpv::Api api_;
    std::shared_ptr<Alive> alive_;
    std::mutex m_;
    std::condition_variable cv_;
    bool quit_ = false, wantPreview_ = false, wantLines_ = false;
    std::function<void(uint64_t, const Crop&)> cropDone_;   // van: a mostani filmnél keresés vár
    uint64_t cropToken_ = 0;
    double previewAt_ = 0, linesAt_ = 0;
    int linesSid_ = 0;
    std::string linesExt_;
    uint64_t token_ = 0;
    std::string film_;
    std::deque<std::string> posters_, shots_;
    std::unordered_map<std::string, std::string> paths_;
    // csak a munkaszál
    aq_mpv::Handle* mpv_ = nullptr;
    aq_mpv::RenderContext* rc_ = nullptr;
    std::string opened_, bad_;
    int w_ = 0, h_ = 0;
    std::string px_;
    std::thread th_;
};

} // namespace aq_video
