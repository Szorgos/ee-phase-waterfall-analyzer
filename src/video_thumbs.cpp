/**
 * @file video_thumbs.cpp
 * @brief Kis képek a filmekből (lásd video_thumbs.hpp).
 */
#include "video_thumbs.hpp"
#include "media_session.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace aq_video {

namespace fs = std::filesystem;
namespace {
constexpr int kSwSize = 17, kSwFormat = 18, kSwStride = 19, kSwPointer = 20;   // render.h, a 2-es főverzió állandói

std::string cacheDir() { return std::string(g_get_user_cache_dir()) + "/aqulify/video-kepek"; }

std::string dataUrl(const char* bytes, size_t n) {
    char* b = g_base64_encode(reinterpret_cast<const guchar*>(bytes), n);
    std::string s = std::string("data:image/jpeg;base64,") + b;
    g_free(b);
    return s;
}
std::string dataUrl(const std::string& jpeg) { return jpeg.empty() ? "" : dataUrl(jpeg.data(), jpeg.size()); }

std::string jpeg(GdkPixbuf* p) {
    char* buf = nullptr;
    gsize n = 0;
    std::string s;
    if (p && gdk_pixbuf_save_to_buffer(p, &buf, &n, "jpeg", nullptr, "quality", "78", nullptr)) s.assign(buf, n);
    g_free(buf);
    return s;
}

/** Csak a saját azonosítóinkból lesz fájlnév. */
bool validId(const std::string& id) {
    return id.size() == 18 && id.rfind("v_", 0) == 0 && std::all_of(id.begin() + 2, id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
std::string num(double v) {
    char b[40];
    g_ascii_formatd(b, sizeof b, "%.3f", std::isfinite(v) ? v : 0.0);
    return b;
}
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
    { std::lock_guard<std::mutex> l(m_); token_ = token; film_ = path; wantPreview_ = wantLines_ = false; }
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
    struct Msg { std::shared_ptr<Alive> a; std::string s; };
    g_idle_add(+[](gpointer d) -> gboolean {
        std::unique_ptr<Msg> m(static_cast<Msg*>(d));
        if (m->a->emit) m->a->emit(m->s);
        return G_SOURCE_REMOVE;
    }, new Msg{ alive_, std::move(json) });
}

void Thumbs::run() {
    // a libmpv itt létrejövő szálai ezt öröklik: a lejátszás és a hang mindig előbb jut a processzorhoz és a lemezhez
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 19);
    syscall(SYS_ioprio_set, 1, 0, 3 << 13);
    const std::string dir = cacheDir();
    std::unique_lock<std::mutex> l(m_);
    for (;;) {
        const auto work = [this] { return quit_ || wantPreview_ || wantLines_ || !posters_.empty() || !shots_.empty(); };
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
            GdkPixbuf* p = gdk_pixbuf_new_from_file_at_scale(f.c_str(), kWidth, kWidth, TRUE, nullptr);
            post("{\"event\":\"shot\",\"src\":\"" + dataUrl(jpeg(p)) + "\"}");
            if (p) g_object_unref(p);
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
            const fs::path file = fs::path(dir) / (id + ".jpg");
            std::string img;
            std::error_code ec;
            if (std::ifstream in(file, std::ios::binary); in) {
                img.assign(std::istreambuf_iterator<char>(in), {});
                fs::last_write_time(file, fs::file_time_type::clock::now(), ec);   // a legrégebben használt törlődik előbb
            } else if (!path.empty() && open(path)) {
                char* d = api_.get_property_string(mpv_, "duration");
                const double dur = d ? g_ascii_strtod(d, nullptr) : 0;
                if (d) api_.free(d);
                img = grab(std::min(dur * 0.1, 300.0));   // az eleje gyakran fekete
                if (!img.empty() && g_mkdir_with_parents(dir.c_str(), 0700) == 0) {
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
                const double at = g_ascii_strtod(t.c_str(), nullptr);
                if (at >= from && at <= to) out += (out.empty() ? "{\"t\":" : ",{\"t\":") + num(at) + ",\"text\":\"" + ee_analyzer::media::jsonEscape(text.substr(0, 400)) + "\"}";
            }
            if (const std::string p = get("time-pos"); !p.empty() && g_ascii_strtod(p.c_str(), nullptr) > to) break;
        }
    }
    api_.terminate_destroy(h);
    return out;
}

void Thumbs::prune(const std::string& dir, size_t maxFiles, size_t maxBytes) {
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
        aq_mpv::RenderParam p[] = { { aq_mpv::kApiType, const_cast<char*>("sw") }, { aq_mpv::kInvalid, nullptr } };
        if (api_.initialize(mpv_) < 0 || api_.render_context_create(&rc_, mpv_, p) < 0) { rc_ = nullptr; close(); return false; }
    }
    opened_ = path;
    const char* c[] = { "loadfile", path.c_str(), "replace", nullptr };
    if (api_.command(mpv_, c) < 0 || !waitFor(aq_mpv::kPlaybackRestart, 10)) {
        close();
        bad_ = path;   // sérült vagy dekóder nélküli film: nem próbáljuk újra minden mozdulatnál
        return false;
    }
    const auto get = [&](const char* k) { char* s = api_.get_property_string(mpv_, k); const double v = s ? g_ascii_strtod(s, nullptr) : 0; if (s) api_.free(s); return v; };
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

std::string Thumbs::grab(double t) {
    const std::string at = num(t);
    const char* c[] = { "seek", at.c_str(), "absolute+keyframes", nullptr };
    if (api_.command(mpv_, c) < 0 || !waitFor(aq_mpv::kPlaybackRestart, 5)) return {};
    frame();
    const size_t n = static_cast<size_t>(w_) * static_cast<size_t>(h_);
    if (px_.size() != n * 4) return {};
    std::string rgb(n * 3, '\0');
    for (size_t i = 0; i < n; ++i) for (size_t k = 0; k < 3; ++k) rgb[i * 3 + k] = px_[i * 4 + k];
    GdkPixbuf* p = gdk_pixbuf_new_from_data(reinterpret_cast<const guchar*>(rgb.data()), GDK_COLORSPACE_RGB, FALSE, 8, w_, h_, w_ * 3, nullptr, nullptr);
    std::string s = jpeg(p);
    g_object_unref(p);
    return s;
}

} // namespace aq_video
