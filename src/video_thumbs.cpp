/**
 * @file video_thumbs.cpp
 * @brief Kis képek a filmekből (lásd video_thumbs.hpp).
 */
#include "video_thumbs.hpp"
#include "media_session.hpp"
#include "video_platform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace aq_video {

namespace fs = std::filesystem;
namespace {
constexpr int kSwSize = 17, kSwFormat = 18, kSwStride = 19, kSwPointer = 20;   // render.h, a 2-es főverzió állandói

std::string dataUrl(const std::string& jpeg) {
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (jpeg.empty()) return "";
    std::string s = "data:image/jpeg;base64,";
    for (size_t i = 0; i < jpeg.size(); i += 3) {
        const auto at = [&](size_t j) { return j < jpeg.size() ? static_cast<unsigned char>(jpeg[j]) : 0u; };
        const unsigned v = at(i) << 16 | at(i + 1) << 8 | at(i + 2);
        s += k[v >> 18];
        s += k[v >> 12 & 63];
        s += i + 1 < jpeg.size() ? k[v >> 6 & 63] : '=';
        s += i + 2 < jpeg.size() ? k[v & 63] : '=';
    }
    return s;
}

/** Csak a saját azonosítóinkból lesz fájlnév. */
bool validId(const std::string& id) {
    return id.size() == 18 && id.rfind("v_", 0) == 0 && std::all_of(id.begin() + 2, id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
std::string num(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.3f", std::isfinite(v) ? v : 0.0);   // LC_NUMERIC "C": a libmpv megköveteli
    return b;
}
double dbl(const char* s) { return s ? std::strtod(s, nullptr) : 0.0; }
} // namespace

struct Thumbs::Alive { std::function<void(const std::string&)> emit; };   // csak a fő szál olvassa és üríti

Thumbs::Thumbs(const aq_mpv::Api& api, std::function<void(const std::string&)> emit) : api_(api), alive_(std::make_shared<Alive>()) {
    alive_->emit = std::move(emit);
    th_ = std::thread([this] { run(); });
}
Thumbs::~Thumbs() {
    { std::lock_guard<std::mutex> l(m_); quit_ = true; }
    cv_.notify_all();
    th_.join();
    alive_->emit = nullptr;   // a még sorban álló üzenetek már nem mennek sehova
}

bool Thumbs::quitting() { std::lock_guard<std::mutex> l(m_); return quit_; }

std::string Thumbs::learn(const std::string& path) {
    const std::string id = "v_" + ee_analyzer::media::hashId(path);
    std::lock_guard<std::mutex> l(m_);
    if (paths_.size() > 2000) paths_.clear();
    paths_[id] = path;
    return id;
}
void Thumbs::film(uint64_t token, const std::string& path) {
    if (token) learn(path);
    { std::lock_guard<std::mutex> l(m_); token_ = token; film_ = path; wantPreview_ = wantLines_ = false; cropDone_ = nullptr; }
    cv_.notify_all();
}
void Thumbs::preview(double t) {
    { std::lock_guard<std::mutex> l(m_); wantPreview_ = token_ != 0; previewAt_ = std::max(0.0, t); }
    cv_.notify_all();
}
void Thumbs::lines(double at, int sid, const std::string& ext) {
    { std::lock_guard<std::mutex> l(m_); wantLines_ = token_ != 0; linesAt_ = at; linesSid_ = sid; linesExt_ = ext; }
    cv_.notify_all();
}
void Thumbs::crop(uint64_t token, std::function<void(uint64_t, const Crop&)> done) {
    bool known;
    {
        std::lock_guard<std::mutex> l(m_);
        known = token != 0 && token == token_;   // hálózati filmről nem készül kis kép, így csíkot sem keresünk
        if (known) { cropDone_ = done; cropToken_ = token; }
    }
    if (known) cv_.notify_all();
    else done(token, {});
}
void Thumbs::poster(const std::string& id) {
    if (!validId(id)) return;
    {
        std::lock_guard<std::mutex> l(m_);
        if (posters_.size() >= 500 || std::find(posters_.begin(), posters_.end(), id) != posters_.end()) return;
        posters_.push_back(id);
    }
    cv_.notify_all();
}
void Thumbs::shot(const std::string& file) {
    { std::lock_guard<std::mutex> l(m_); if (shots_.size() < 8) shots_.push_back(file); }
    cv_.notify_all();
}

void Thumbs::post(std::string json) {
    platform::post([a = alive_, s = std::move(json)] { if (a->emit) a->emit(s); });
}

void Thumbs::run() {
    // a libmpv itt létrejövő szálai ezt öröklik: a lejátszás és a hang mindig előbb jut a processzorhoz és a lemezhez
    platform::backgroundThread();
    const fs::path dir = platform::thumbDir();
    std::unique_lock<std::mutex> l(m_);
    for (;;) {
        const auto work = [this] { return quit_ || wantPreview_ || wantLines_ || cropDone_ || !posters_.empty() || !shots_.empty(); };
        if (mpv_) {
            if (!cv_.wait_for(l, std::chrono::seconds(kSpareSeconds), work)) { l.unlock(); close(); l.lock(); continue; }
        } else {
            cv_.wait(l, work);
        }
        if (quit_) break;
        if (!shots_.empty()) {
            const std::string f = shots_.front();
            shots_.pop_front();
            l.unlock();
            post("{\"event\":\"shot\",\"src\":\"" + dataUrl(platform::jpegFromFile(f, kWidth)) + "\"}");
            l.lock();
        } else if (wantPreview_) {
            wantPreview_ = false;
            const double t = previewAt_;
            const uint64_t tok = token_;
            const std::string path = film_;
            l.unlock();
            const std::string img = open(path) ? grab(t) : "";
            post("{\"event\":\"preview\",\"token\":" + std::to_string(tok) + ",\"t\":" + num(t) + ",\"src\":\"" + dataUrl(img) + "\"}");
            l.lock();
        } else if (cropDone_) {
            const auto done = std::exchange(cropDone_, nullptr);
            const uint64_t tok = cropToken_;
            const std::string path = film_;
            l.unlock();
            const Crop c = open(path) ? findCrop() : Crop{};
            platform::post([a = alive_, done, tok, c] { if (a->emit) done(tok, c); });
            l.lock();
        } else if (wantLines_) {
            wantLines_ = false;
            const double from = std::max(0.0, linesAt_ - 45), to = linesAt_ + 75;
            const uint64_t tok = token_;
            const int sid = linesSid_;
            const std::string path = film_, ext = linesExt_;
            l.unlock();
            std::string v = readLines(path, from, to, sid, ext, false);
            if (v.empty()) v = readLines(path, from, to, sid, ext, true);   // hangsáv nélküli film
            post("{\"event\":\"lines\",\"token\":" + std::to_string(tok) + ",\"from\":" + num(from) + ",\"to\":" + num(to) + ",\"lines\":[" + v + "]}");
            l.lock();
        } else {
            const std::string id = posters_.front();
            posters_.pop_front();
            const auto it = paths_.find(id);
            const std::string path = it == paths_.end() ? "" : it->second;
            l.unlock();
            const fs::path file = dir / (id + ".jpg");
            std::string img;
            std::error_code ec;
            if (std::ifstream in(file, std::ios::binary); in) {
                img.assign(std::istreambuf_iterator<char>(in), {});
                fs::last_write_time(file, fs::file_time_type::clock::now(), ec);   // a legrégebben használt törlődik előbb
            } else if (!path.empty() && open(path)) {
                char* d = api_.get_property_string(mpv_, "duration");
                const double dur = dbl(d);
                if (d) api_.free(d);
                img = grab(std::min(dur * 0.1, 300.0));   // az eleje gyakran fekete
                if (!img.empty() && platform::makePrivateDir(dir)) {
                    { std::ofstream(file, std::ios::binary) << img; }
                    prune(dir, kMaxFiles, kMaxBytes);
                }
            }
            post("{\"event\":\"poster\",\"id\":\"" + id + "\",\"src\":\"" + dataUrl(img) + "\"}");
            l.lock();
        }
    }
    l.unlock();
    close();
}

/**
 * A feliratsorok két időpont között. A libmpv kész listát nem ad, ezért egy harmadik, hang és kép nélküli példány gyorsítva
 * végigmegy a szakaszon, és közben olvassuk, mi látszana. Két perc kb. két másodperc alatt megvan.
 */
std::string Thumbs::readLines(const std::string& path, double from, double to, int sid, const std::string& ext, bool video) {
    aq_mpv::Handle* h = api_.create();
    if (!h) return {};
    const std::string start = num(std::max(0.0, from - 3));   // az első sorok az indulás alatt elvesznének
    for (const auto& [k, v] : { std::pair<const char*, const char*>{ "config", "no" }, { "load-scripts", "no" }, { "ytdl", "no" }, { "terminal", "no" }, { "osd-level", "0" },
                                { "access-references", "no" }, { "sub-auto", "no" }, { "vo", "null" }, { "ao", "null" }, { "vid", video ? "auto" : "no" },
                                { "aid", video ? "no" : "auto" }, { "sid", "no" }, { "hwdec", "no" }, { "vd-lavc-threads", "2" }, { "vd-lavc-skipframe", "nonref" },
                                { "audio-pitch-correction", "no" }, { "speed", "60" }, { "start", start.c_str() }, { "pause", "yes" },
                                { "demuxer-mkv-subtitle-preroll", "yes" }, { "demuxer-max-bytes", "8MiB" } })
        api_.set_option_string(h, k, v);
    std::string out;
    const auto get = [&](const char* k) { char* s = api_.get_property_string(h, k); std::string r = s ? s : ""; if (s) api_.free(s); return r; };
    const char* load[] = { "loadfile", path.c_str(), nullptr };
    if (api_.initialize(h) >= 0 && api_.command(h, load) >= 0) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        std::string last;
        while (std::chrono::steady_clock::now() < end && !quitting()) {
            const aq_mpv::Event* e = api_.wait_event(h, 0.004);
            if (e->id == aq_mpv::kEndFile || e->id == aq_mpv::kShutdown) break;
            if (e->id == aq_mpv::kFileLoaded) {
                if (ext.empty()) api_.set_property_string(h, "sid", std::to_string(sid).c_str());
                else { const char* add[] = { "sub-add", ext.c_str(), "select", nullptr }; api_.command(h, add); }
                api_.set_property_string(h, "pause", "no");
            }
            const std::string t = get("sub-start"), text = get("sub-text");
            if (!t.empty() && !text.empty() && t != last && t == get("sub-start")) {   // közben nem váltott
                last = t;
                const double at = dbl(t.c_str());
                if (at >= from && at <= to) out += (out.empty() ? "{\"t\":" : ",{\"t\":") + num(at) + ",\"text\":\"" + ee_analyzer::media::jsonEscape(text.substr(0, 400)) + "\"}";
            }
            if (const std::string p = get("time-pos"); !p.empty() && dbl(p.c_str()) > to) break;
        }
    }
    api_.terminate_destroy(h);
    return out;
}

void Thumbs::prune(const fs::path& dir, size_t maxFiles, size_t maxBytes) {
    struct F { fs::path p; fs::file_time_type t; uintmax_t n; };
    std::vector<F> v;
    std::error_code ec;
    uintmax_t sum = 0;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (e.path().extension() != ".jpg") continue;
        F f{ e.path(), e.last_write_time(ec), e.file_size(ec) };
        sum += f.n;
        v.push_back(std::move(f));
    }
    std::sort(v.begin(), v.end(), [](const F& a, const F& b) { return a.t < b.t; });
    size_t left = v.size();
    for (const auto& f : v) {
        if (left <= maxFiles && sum <= maxBytes) break;
        fs::remove(f.p, ec);
        sum -= f.n;
        --left;
    }
}

bool Thumbs::open(const std::string& path) {
    if (path.empty() || path == bad_) return false;
    if (mpv_ && path == opened_) return true;
    if (!mpv_) {
        mpv_ = api_.create();
        if (!mpv_) return false;
        for (const auto& [k, v] : { std::pair{ "config", "no" }, { "load-scripts", "no" }, { "ytdl", "no" }, { "terminal", "no" }, { "osd-level", "0" },
                                    { "access-references", "no" }, { "vo", "libmpv" }, { "ao", "null" }, { "aid", "no" }, { "sid", "no" }, { "sub-auto", "no" },
                                    { "pause", "yes" }, { "hwdec", "no" }, { "hr-seek", "no" }, { "vd-lavc-threads", "2" }, { "vd-lavc-skiploopfilter", "all" },
                                    { "vd-lavc-fast", "yes" }, { "sws-fast", "yes" }, { "demuxer-max-bytes", "4MiB" }, { "demuxer-max-back-bytes", "0" },
                                    { "cache", "no" }, { "keep-open", "yes" } })
            api_.set_option_string(mpv_, k, v);
#ifdef _WIN32
        // A hivatalos 0.42.0 beépített átméretezője (zimg) 1920x1080-ról 256x144-re páratlan oszloptartományt kér, és a könyvtár
        // saját ellenőrzése ettől leállítja az egész programot (repack.c 887; windows/tools/video_size_check). A másik átméretező jó.
        api_.set_option_string(mpv_, "sws-allow-zimg", "no");
#endif
        aq_mpv::RenderParam p[] = { { aq_mpv::kApiType, const_cast<char*>("sw") }, { aq_mpv::kInvalid, nullptr } };
        if (api_.initialize(mpv_) < 0 || api_.render_context_create(&rc_, mpv_, p) < 0) { rc_ = nullptr; close(); return false; }
    }
    opened_ = path;
    const char* c[] = { "loadfile", path.c_str(), "replace", nullptr };
    // előbb a betöltés: az előző film utolsó ugrásának jelzése még a sorban lehet, és annál az új film adatai nincsenek meg
    if (api_.command(mpv_, c) < 0 || !waitFor(aq_mpv::kFileLoaded, 10) || !waitFor(aq_mpv::kPlaybackRestart, 10)) {
        close();
        bad_ = path;   // sérült vagy dekóder nélküli film: nem próbáljuk újra minden mozdulatnál
        return false;
    }
    const auto get = [&](const char* k) { char* s = api_.get_property_string(mpv_, k); const double v = dbl(s); if (s) api_.free(s); return v; };
    const double dw = get("dwidth"), dh = get("dheight");
    w_ = kWidth;
    h_ = dw > 0 && dh > 0 ? std::clamp(static_cast<int>(std::lround(kWidth * dh / dw / 2)) * 2, 64, 400) : 144;
    return dw > 0;
}

void Thumbs::close() {
    if (rc_) { api_.render_context_free(rc_); rc_ = nullptr; }
    if (mpv_) { api_.terminate_destroy(mpv_); mpv_ = nullptr; }
    opened_.clear();
}

/** Az új képkocka átvétele a memóriába (ha senki nem veszi át, a libmpv vár rá). */
bool Thumbs::frame() {
    if (!rc_ || !(api_.render_context_update(rc_) & aq_mpv::kUpdateFrame)) return false;
    int size[2] = { w_ ? w_ : 16, h_ ? h_ : 16 };
    size_t stride = static_cast<size_t>(size[0]) * 4;
    int block = 0;
    px_.resize(stride * static_cast<size_t>(size[1]));
    aq_mpv::RenderParam p[] = { { kSwSize, size }, { kSwFormat, const_cast<char*>("rgb0") }, { kSwStride, &stride }, { kSwPointer, px_.data() },
                                { aq_mpv::kBlockForTargetTime, &block }, { aq_mpv::kInvalid, nullptr } };
    return api_.render_context_render(rc_, p) >= 0;
}

bool Thumbs::waitFor(int event, double seconds) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end && !quitting()) {
        frame();
        const aq_mpv::Event* e = api_.wait_event(mpv_, 0.005);
        if (e->id == event) return true;
        if (e->id == aq_mpv::kEndFile || e->id == aq_mpv::kShutdown) {
            const auto* end_ = static_cast<aq_mpv::EventEndFile*>(e->data);
            if (e->id == aq_mpv::kShutdown || !end_ || end_->reason == aq_mpv::kError) return false;   // az előző film vége nem hiba
        }
    }
    return false;
}

/**
 * A kép első és utolsó nem fekete sora (rows) vagy oszlopa a t helyen: a kép w × h-ra nyomva készül, így a keresett irány a
 * film valódi felbontásában marad. false: nem készült kép, vagy az egész sötét.
 */
bool Thumbs::darkEdges(double t, int w, int h, int& first, int& last, bool rows) {
    // világosság szerint, mert a színzaj a fekete csíkban is erős; egyetlen világosabb pont még zaj. Ha a kép legvilágosabb sora
    // sem éri el a kPicture-t, a kocka túl sötét a döntéshez
    constexpr int kDark = 24, kPicture = 60;
    w_ = w;
    h_ = h;
    const std::string at = num(t);
    const char* c[] = { "seek", at.c_str(), "absolute+keyframes", nullptr };
    if (api_.command(mpv_, c) < 0 || !waitFor(aq_mpv::kPlaybackRestart, 5)) return false;
    frame();
    if (px_.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return false;
    first = last = -1;
    int top = 0;
    for (int i = 0, n = rows ? h : w; i < n; ++i) {
        int bright = 0, second = 0;
        for (int k = 0, m = rows ? w : h; k < m; ++k) {
            const auto* p = reinterpret_cast<const unsigned char*>(px_.data()) + (static_cast<size_t>(rows ? i : k) * static_cast<size_t>(w) + static_cast<size_t>(rows ? k : i)) * 4;
            const int y = (2 * p[0] + 5 * p[1] + p[2]) / 8;
            if (y > bright) second = std::exchange(bright, y);
            else second = std::max(second, y);
        }
        top = std::max(top, second);
        if (second > kDark) { if (first < 0) first = i; last = i; }
    }
    return top >= kPicture;
}

/**
 * A fekete csíkok: a film nyolc pontján megnézzük, hol kezdődik a kép, és a legnagyobb talált kép marad (ha a film közben
 * képarányt vált, így semmi nem vész el). Csak akkor vágunk, ha legalább három kocka használható volt, és a csík érdemi.
 */
Crop Thumbs::findCrop() {
    const auto get = [&](const char* k) { char* s = api_.get_property_string(mpv_, k); const double v = dbl(s); if (s) api_.free(s); return v; };
    const int w = static_cast<int>(get("video-params/w")), h = static_cast<int>(get("video-params/h"));
    const double dur = get("duration");
    if (w < 64 || h < 64 || w > 16384 || h > 16384 || dur <= 0) return {};
    const auto set = [&](const char* k, const char* v) { api_.set_property_string(mpv_, k, v); };
    set("keepaspect", "no");
    set("video-rotate", "no");          // a tárolt kép képpontjaiban számolunk, a film saját forgatása nélkül
    set("sws-allow-zimg", "no");        // a másik átméretező ilyen arányoknál leállíthatja a programot (lásd open)
    int x0 = w, x1 = -1, y0 = h, y1 = -1, used = 0;
    for (int i = 0; i < 8 && !quitting(); ++i) {
        const double t = dur * (0.08 + 0.115 * i);
        int a, b, c, d;
        if (!darkEdges(t, 64, h, a, b, true) || !darkEdges(t, w, 64, c, d, false)) continue;
        ++used;
        y0 = std::min(y0, a); y1 = std::max(y1, b);
        x0 = std::min(x0, c); x1 = std::max(x1, d);
        if (used >= 2 && y0 < h / 100 + 4 && h - 1 - y1 < h / 100 + 4 && x0 < w / 100 + 4 && w - 1 - x1 < w / 100 + 4) break;   // nincs csík
    }
#ifndef _WIN32
    set("sws-allow-zimg", "yes");
#endif
    set("video-rotate", "0");
    set("keepaspect", "yes");
    opened_.clear();                    // a következő kis kép a saját méretével nyissa meg újra
    if (used < 3) return {};
    // az első nem fekete sor még kevert lehet: a következő páros helytől; a nagyon keskeny szél nem csík
    const auto side = [](int gap, int size) { return gap < size / 100 + 4 ? 0 : (gap + 1) / 2 * 2; };
    Crop r;
    r.x = side(x0, w);
    r.y = side(y0, h);
    r.w = w - r.x - side(w - 1 - x1, w);
    r.h = h - r.y - side(h - 1 - y1, h);
    if ((r.w == w && r.h == h) || r.w < w * 2 / 5 || r.h < h * 2 / 5) return {};
    return r;
}

std::string Thumbs::grab(double t) {
    const std::string at = num(t);
    const char* c[] = { "seek", at.c_str(), "absolute+keyframes", nullptr };
    if (api_.command(mpv_, c) < 0 || !waitFor(aq_mpv::kPlaybackRestart, 5)) return {};
    frame();
    const size_t n = static_cast<size_t>(w_) * static_cast<size_t>(h_);
    if (px_.size() != n * 4) return {};
    std::string rgb(n * 3, '\0');
    for (size_t i = 0; i < n; ++i) for (size_t k = 0; k < 3; ++k) rgb[i * 3 + k] = px_[i * 4 + k];
    return platform::jpegFromRgb(reinterpret_cast<const unsigned char*>(rgb.data()), w_, h_);
}

} // namespace aq_video
