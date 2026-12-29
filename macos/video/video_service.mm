/**
 * @file video_service.mm
 * @brief A videófolyamat (XPC-szolgáltatás): betölti a libmpv-t, a közös Film vezérlőt futtatja (video_film.hpp), és a képet
 *        közös képpufferekbe rajzolja. Lásd video_xpc.h.
 *
 * Szálak: a Film minden hívása a film_ soron; a rajzolás saját szálon; a kis képek a Thumbs szálán.
 */
#define GL_SILENCE_DEPRECATION
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <OpenGL/CGLIOSurface.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>

#import <objc/runtime.h>

#include <dlfcn.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "film_queue.h"
#include "render_scale.hpp"
#include "video_film.hpp"
#include "video_thumbs.hpp"
#import "video_xpc.h"

namespace {

using aq_video::Film;
namespace json = ee_analyzer::json;

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

/** A kép: OpenGL-környezet, a libmpv rajzolója és a képpufferek, saját szálon. */
class Picture {
public:
    std::function<void(IOSurface*)> show;
    std::function<void(int page, IOSurface*)> showPage;
    std::function<void(const std::string&)> log;

    ~Picture() { stop(); }

    bool start(const aq_mpv::Api& api, aq_mpv::Handle* mpv) {
        if (th_.joinable()) return ok_;
        api_ = api;
        mpv_ = mpv;
        quit_ = ready_ = ok_ = false;
        th_ = std::thread([this] { @autoreleasepool { run(); } });
        std::unique_lock<std::mutex> l(m_);
        if (!cv_.wait_for(l, std::chrono::seconds(kStartSeconds), [this] { return ready_; })) {
            // a beragadt szálat nem lehet leállítani; tiszta folyamattal a következő film elindulhat
            if (log) log("[Videó] A kép rajzolója nem indult el időben, a videófolyamat kilép.");
            std::this_thread::sleep_for(std::chrono::milliseconds(200));   // az üzenet még kimegy
            std::_Exit(1);
        }
        const bool ok = ok_;
        l.unlock();
        if (!ok) th_.join();
        return ok;
    }
    /** A libmpv lezárása előtt hívandó. */
    void stop() {
        if (!th_.joinable()) return;
        { std::lock_guard<std::mutex> l(m_); quit_ = true; }
        cv_.notify_all();
        th_.join();
    }
    /** Új film: lassú gépen is teljes mérettel kezd. */
    void film(double fps) {
        { std::lock_guard<std::mutex> l(m_); scale_.film(fps); }
    }
    void size(int w, int h) {
        { std::lock_guard<std::mutex> l(m_); wantW_ = w; wantH_ = h; wake_ = true; }
        cv_.notify_all();
    }

    /** Az Előtte / Utána egyik lapja a mostani képről, külön pufferbe; legfeljebb waitMs-ig vár. A képméretezésnek nem számít. */
    bool grab(int page, int waitMs) {
        std::unique_lock<std::mutex> l(m_);
        if (!ok_ || quit_) return false;
        page_ = page;
        pageOk_ = false;
        ++pageSeq_;   // a késve elkészült lap nem válaszolhat egy későbbi kérésre
        wake_ = true;
        cv_.notify_all();
        const bool done = cv_.wait_for(l, std::chrono::milliseconds(waitMs), [this] { return page_ < 0 || quit_; });
        page_ = -1;
        ++pageSeq_;
        return done && pageOk_;
    }

private:
    static constexpr int kStartSeconds = 5;   // a főprogram 6 s után lefagyottnak venné a folyamatot

    struct Buffer {
        IOSurface* surface = nil;
        GLuint tex = 0, fbo = 0;
    };

    void run() {
        CGLContextObj ctx = context();
        aq_mpv::RenderContext* rc = nullptr;
        aq_mpv::GlInit gl{ [](void*, const char* name) -> void* { return dlsym(RTLD_DEFAULT, name); }, nullptr };
        aq_mpv::RenderParam init[] = { { aq_mpv::kApiType, const_cast<char*>("opengl") }, { aq_mpv::kGlInit, &gl }, { 0, nullptr } };
        const bool ok = ctx && api_.render_context_create(&rc, mpv_, init) >= 0;
        if (ok) api_.render_context_set_update_callback(rc, [](void* p) {
            auto* s = static_cast<Picture*>(p);
            { std::lock_guard<std::mutex> l(s->m_); s->wake_ = true; }
            s->cv_.notify_all();
        }, this);
        else if (log) log(ctx ? "[Videó] A libmpv rajzolója nem indult el." : "[Videó] Nincs használható OpenGL.");
        { std::lock_guard<std::mutex> l(m_); ok_ = ok; ready_ = true; }
        cv_.notify_all();
        if (ok) {
            loop(rc, ctx);
            api_.render_context_set_update_callback(rc, nullptr, nullptr);
            api_.render_context_free(rc);
        }
        for (Buffer& b : buffers_) release(b);
        buffers_.clear();
        if (ctx) { CGLSetCurrentContext(nullptr); CGLDestroyContext(ctx); }
    }

    void loop(aq_mpv::RenderContext* rc, CGLContextObj ctx) {
        int w = 0, h = 0;
        size_t next = 0;
        for (;;) {
            int wantW = 0, wantH = 0, page = -1;
            unsigned seq = 0;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [this] { return wake_ || quit_; });
                if (quit_) return;
                wake_ = false;
                wantW = scale_.size(wantW_);
                wantH = scale_.size(wantH_);
                page = page_;
                seq = pageSeq_;
            }
            const bool frame = api_.render_context_update(rc) & aq_mpv::kUpdateFrame;
            if (page >= 0) {
                const bool ok = drawPage(rc, ctx, page, seq, wantW, wantH);
                { std::lock_guard<std::mutex> l(m_); if (seq == pageSeq_) { page_ = -1; pageOk_ = ok; } }
                cv_.notify_all();
            }
            const bool resized = wantW != w || wantH != h;
            if (!frame && !resized) continue;
            if (wantW < 16 || wantH < 16) {   // nem látszik: a kockát akkor is el kell venni, különben a libmpv várna rá
                int skip = 1;
                aq_mpv::RenderParam p[] = { { aq_mpv::kSkipRendering, &skip }, { 0, nullptr } };
                if (frame) api_.render_context_render(rc, p);
                continue;
            }
            const double began = now();
            @autoreleasepool {
                if (resized) {
                    for (Buffer& b : buffers_) release(b);
                    buffers_.assign(4, {});
                    w = wantW;
                    h = wantH;
                    for (Buffer& b : buffers_)
                        if (!allocate(b, w, h, ctx)) { if (log) log("[Videó] A képpuffer nem foglalható le."); break; }
                }
                Buffer* to = nullptr;
                for (size_t i = 0; i < buffers_.size() && !to; ++i)
                    if (Buffer& b = buffers_[(next + i) % buffers_.size()]; b.surface && !b.surface.inUse) { to = &b; next = (next + i + 1) % buffers_.size(); }
                if (!to) { to = &buffers_[next]; next = (next + 1) % buffers_.size(); }   // mind a képernyőn van vagy úton: a legrégebbi
                if (!to->surface) continue;
                draw(rc, to->fbo, w, h);
                show(to->surface);
            }
            if (!frame || resized) continue;   // az átméretezés foglalása nem számít lassúságnak
            double smaller = 0;
            { std::lock_guard<std::mutex> l(m_); if (scale_.add(now() - began)) smaller = scale_.scale(); }
            if (smaller > 0 && log) log("[Videó] A gép nem győzi a képet: " + std::to_string(static_cast<int>(smaller * 100)) + " százalékos mérettel rajzol.");
        }
    }

    void draw(aq_mpv::RenderContext* rc, GLuint target, int w, int h) {
        int noWait = 0, noFlip = 0;
        aq_mpv::GlFbo fbo{ static_cast<int>(target), w, h, GL_RGBA8 };
        aq_mpv::RenderParam p[] = { { aq_mpv::kGlFbo, &fbo }, { aq_mpv::kFlipY, &noFlip }, { aq_mpv::kBlockForTargetTime, &noWait }, { 0, nullptr } };
        api_.render_context_render(rc, p);
        glFinish();   // a másik folyamat csak kész képet kapjon, és a videókártya ideje is a mérésben legyen
    }
    /** A két lap ugyanakkora: az Utána mindig az utolsó Előtte méretében készül, akkor is, ha közben a rajzolás kisebbre váltott. */
    bool drawPage(aq_mpv::RenderContext* rc, CGLContextObj ctx, int page, unsigned seq, int w, int h) {
        if (page == 0) { pageW_ = w; pageH_ = h; }
        if (pageW_ < 16 || pageH_ < 16 || w < 16 || h < 16) return false;
        @autoreleasepool {
            Buffer b;
            if (!allocate(b, pageW_, pageH_, ctx)) return false;
            draw(rc, b.fbo, 16, 16);   // más méret: a libmpv nem adhatja vissza a kész, régi színű képet
            draw(rc, b.fbo, pageW_, pageH_);
            bool wanted;
            { std::lock_guard<std::mutex> l(m_); wanted = seq == pageSeq_; }
            if (wanted) showPage(page, b.surface);   // a határidő után elkészült lapot már senki nem mutatná, csak a memóriát foglalná
            release(b);                              // a képpuffert a főprogram tartja meg, amíg mutatja
            return wanted;
        }
    }

    static CGLContextObj context() {
        // előbb gyorsítva; ha a gép nem tudja (virtuális gép), bármelyik rajzolóval
        const CGLPixelFormatAttribute fast[] = { kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core), kCGLPFAAccelerated,
                                                 kCGLPFAAllowOfflineRenderers, static_cast<CGLPixelFormatAttribute>(0) };
        const CGLPixelFormatAttribute any[] = { kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
                                                kCGLPFAAllowOfflineRenderers, static_cast<CGLPixelFormatAttribute>(0) };
        CGLPixelFormatObj pf = nullptr;
        GLint n = 0;
        if (CGLChoosePixelFormat(fast, &pf, &n) != kCGLNoError || !pf) CGLChoosePixelFormat(any, &pf, &n);
        CGLContextObj c = nullptr;
        if (pf) {
            CGLCreateContext(pf, nullptr, &c);
            CGLDestroyPixelFormat(pf);
        }
        if (c) CGLSetCurrentContext(c);
        return c;
    }

    static bool allocate(Buffer& b, int w, int h, CGLContextObj ctx) {
        b.surface = [[IOSurface alloc] initWithProperties:@{
            IOSurfacePropertyKeyWidth : @(w), IOSurfacePropertyKeyHeight : @(h), IOSurfacePropertyKeyBytesPerElement : @4,
            IOSurfacePropertyKeyPixelFormat : @(static_cast<uint32_t>('BGRA')) }];
        if (!b.surface) return false;
        glGenTextures(1, &b.tex);
        glBindTexture(GL_TEXTURE_RECTANGLE, b.tex);
        const CGLError e = CGLTexImageIOSurface2D(ctx, GL_TEXTURE_RECTANGLE, GL_RGBA8, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV,
                                                  (__bridge IOSurfaceRef)b.surface, 0);
        glGenFramebuffers(1, &b.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, b.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_RECTANGLE, b.tex, 0);
        const bool ok = e == kCGLNoError && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_RECTANGLE, 0);
        if (!ok) release(b);
        return ok;
    }
    static void release(Buffer& b) {
        if (b.fbo) glDeleteFramebuffers(1, &b.fbo);
        if (b.tex) glDeleteTextures(1, &b.tex);
        b = {};
    }

    aq_mpv::Api api_;
    aq_mpv::Handle* mpv_ = nullptr;
    std::vector<Buffer> buffers_;
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    bool quit_ = false, ready_ = false, ok_ = false, wake_ = false;
    int wantW_ = 0, wantH_ = 0;
    aq_mac_video::RenderScale scale_;
    int page_ = -1;            // az m_ alatt: ezt a lapot kérik (-1: nincs, vagy kész)
    bool pageOk_ = false;
    unsigned pageSeq_ = 0;
    int pageW_ = 0, pageH_ = 0;   // csak a rajzolószál
};

constexpr int64_t kReplyMs = 1500;   // a hangút lépései egyenként legfeljebb 250 ms-osak
char kConnectionId;   // a kapcsolathoz rendelt sorszám kulcsa

} // namespace

@interface Service : NSObject <AqVideoService, NSXPCListenerDelegate>
@end

@implementation Service {
    dispatch_queue_t queue_;         // a Film és a kis képek szála (filmQueue)
    dispatch_source_t timer_;
    NSXPCConnection* host_;          // csak a queue_
    uint64_t hostId_;                // hányadik kapcsolat; csak a queue_
    std::atomic<uint64_t> connections_;
    std::unique_ptr<Film> film_;
    std::unique_ptr<aq_video::Thumbs> thumbs_;
    Picture picture_;
    aq_mpv::Api api_;
    std::string library_;
    int width_, height_;             // a kép helye a lapon; a magasság a felirat emeléséhez is kell
    double lift_;
    uint64_t sized_;                 // melyik filmre indult már a rajzolás méretezése
    std::atomic<bool> drainAsked_, done_, lost_;
    std::atomic<uint64_t> epoch_, audioAsk_;
    std::atomic<double> grabUntil_;  // eddig a queue_ egy lap rajzolására várhat: ez nem lefagyás
}

- (instancetype)init {
    if ((self = [super init])) queue_ = filmQueue();
    return self;
}

- (BOOL)listener:(NSXPCListener*)l shouldAcceptNewConnection:(NSXPCConnection*)c {
    c.exportedInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqVideoService)];
    c.exportedObject = self;
    c.remoteObjectInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqVideoHost)];
    // A főprogram bontott vagy eltűnt: a film ne menjen tovább. Kilépni nem szabad, egy új kapcsolat már úton lehet.
    // Kapcsolatonként saját kiszolgáló és sorszám: egy régi kapcsolat vége az új filmjét nem állíthatja le
    const uint64_t id = ++connections_;
    objc_setAssociatedObject(c, &kConnectionId, @(id), OBJC_ASSOCIATION_RETAIN);
    c.invalidationHandler = ^{ dispatch_async(self->queue_, ^{
        if (self->hostId_ != id) return;
        [self closeFilm];
        self->host_ = nil;
    }); };
    [c resume];
    return YES;
}

- (void)closeFilm {
    if (timer_) { dispatch_source_cancel(timer_); timer_ = nil; }
    thumbs_.reset();
    if (film_) film_->abandon();
    picture_.stop();   // a libmpv lezárása előtt
    film_.reset();
}

- (id<AqVideoHost>)host { return [host_ remoteObjectProxy]; }

/**
 * A hangút vezérlése: a Film csak a válasz után megy tovább (hold után csend van, arm után üres az út). A válasz a kapcsolat
 * szálán jön, és legfeljebb kReplyMs-ig várunk rá. Ha az indulásé késik, a hang elveszettnek számít: a Film később újra kéri.
 */
- (void)audio:(AqVideoAudio)what {
    const uint64_t ask = ++audioAsk_;
    dispatch_semaphore_t answered = dispatch_semaphore_create(0);
    id<AqVideoHost> h = [host_ remoteObjectProxyWithErrorHandler:^(NSError*) { dispatch_semaphore_signal(answered); }];
    [h audio:what reply:^(uint64_t epoch) {
        if (what == AqVideoAudioArm && ask == self->audioAsk_) {   // egy elkésett válasz már nem számít
            self->done_ = self->lost_ = false;
            self->epoch_ = epoch;
        }
        dispatch_semaphore_signal(answered);
    }];
    if (dispatch_semaphore_wait(answered, dispatch_time(DISPATCH_TIME_NOW, kReplyMs * NSEC_PER_MSEC)) == 0) return;
    ++audioAsk_;
    [[self host] log:what == AqVideoAudioArm ? @"[Videó] A hangút nem indult el időben." : @"[Videó] A hangút nem válaszolt időben."];
    if (what == AqVideoAudioArm) lost_ = true;
}

- (std::string)load:(const std::string&)path {
    if (path == library_) return {};
    void* so = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!so) { const char* e = dlerror(); return e ? e : "dlopen"; }
    aq_mpv::Api a;
    std::string err;
    if (!a.bind([so](const char* n) { return dlsym(so, n); }, err)) return "hiányzó függvény: " + err;
    if (a.client_api_version() >> 16 != 2) return "más főverzió: " + std::to_string(a.client_api_version() >> 16);
    api_ = a;
    library_ = path;
    return {};
}

- (void)begin:(NSString*)library cache:(NSString*)dir options:(NSDictionary<NSString*, NSString*>*)options reply:(void (^)(NSString*))reply {
    NSXPCConnection* c = NSXPCConnection.currentConnection;
    dispatch_async(queue_, ^{
        [self closeFilm];
        self->host_ = c;
        self->hostId_ = static_cast<NSNumber*>(objc_getAssociatedObject(c, &kConnectionId)).unsignedLongLongValue;
        const auto fail = [&](const std::string& why) { reply(ns("{\"ok\":false,\"error\":" + Film::quote(why) + "}")); };
        if (const std::string e = [self load:library.UTF8String]; !e.empty()) return fail(e);
        Film::Options o;
        for (NSString* k in options) o.emplace_back(k.UTF8String, options[k].UTF8String);
        self->film_ = std::make_unique<Film>([self filmHost], std::move(o), std::filesystem::path(dir.UTF8String) / "aqulify-video-fut");
        self->film_->setApi(self->api_);
        if (!self->film_->ensure()) return fail("a libmpv nem indult el");
        if (self->film_->safeMode()) [[self host] log:@"[Videó] A videó a legutóbb film közben állt le: most gyorsítás nélkül indul."];
        id<AqVideoHost> h = [self host];
        self->thumbs_ = std::make_unique<aq_video::Thumbs>(self->api_, [h](const std::string& s) { [h emit:ns(s)]; });
        self->picture_.show = [h](IOSurface* s) { [h frame:s]; };
        self->picture_.showPage = [h](int page, IOSurface* s) { [h page:page surface:s]; };
        self->picture_.log = [h](const std::string& s) { [h log:ns(s)]; };
        reply(ns("{\"ok\":true,\"mpv\":" + Film::quote(self->film_->prop("mpv-version")) + ",\"decoders\":" + self->film_->decodersJson() +
                 ",\"features\":" + self->film_->featuresJson() + "}"));
    });
}

- (Film::Host)filmHost {
    Film::Host h;
    h.emit = [self](const std::string& s) {
        if (s.find("\"event\":\"loaded\"") != std::string::npos && std::exchange(self->sized_, self->film_->token()) != self->film_->token())
            self->picture_.film(Film::dbl(self->film_->prop("container-fps")));
        [[self host] emit:ns(s)];
    };
    h.wake = [self] {   // bármely szálról
        if (self->drainAsked_.exchange(true)) return;
        dispatch_async(self->queue_, ^{ self->drainAsked_ = false; if (self->film_) self->film_->drain(); if (self->film_ && self->film_->ticking()) [self tickWhileBusy]; });
    };
    h.awake = [self] { [self tickWhileBusy]; };   // a Film sorában hívódik
    h.ensureOutput = [self] { return self->picture_.start(self->api_, self->film_->mpv()); };
    h.setScreen = [](const std::string&) {};   // NINCS MEGVALÓSÍTVA: a kép másik kijelzőn; a kijelzők listája ezért üres
    h.onOtherScreen = [] { return false; };
    h.changed = h.finished = [] {};
    h.audioFiles = true;   // a fájlválasztó a főprogramé (video_view.mm)
    h.thumbs = [self](uint64_t t, const std::string& p) { if (self->thumbs_) self->thumbs_->film(t, p); };
    h.audioDevice = [](const std::string&) { return "auto"; };
    h.shotDir = [] {
        NSString* p = NSSearchPathForDirectoriesInDomains(NSPicturesDirectory, NSUserDomainMask, YES).firstObject;
        return std::pair{ std::filesystem::path((p ?: NSHomeDirectory()).UTF8String), p != nil };
    };
    h.shotSaved = [self](const std::filesystem::path& f) {
        [[self host] shot:ns(f.string())];
        if (self->thumbs_) self->thumbs_->shot(f.string());
    };
    h.log = [self](const std::string& s) { [[self host] log:ns(s)]; };
    h.findCrop = [self](uint64_t t) {   // a kis képek példánya keresi; a válasza is ezen a soron jön
        if (!self->thumbs_) return self->film_->cropFound(t, {});
        self->thumbs_->crop(t, [self](uint64_t token, const aq_video::Crop& c) { if (self->film_) self->film_->cropFound(token, c); });
    };
    // A rajzolószálra vár, az pedig a queue_-ra és a főprogramra soha: a hangút szinkron hívásaival nem akadhat össze
    h.grab = [self](int page) {
        self->grabUntil_ = now() + Film::kGrabMs / 1000.0;
        const bool ok = self->picture_.grab(page, Film::kGrabMs);
        self->grabUntil_ = 0;
        return ok;
    };
    h.split = [self](double x) { [[self host] split:x]; };
    h.audio.hold = [self] { [self audio:AqVideoAudioHold]; };
    h.audio.arm = [self] { [self audio:AqVideoAudioArm]; };
    h.audio.finish = [self] { [self audio:AqVideoAudioFinish]; };
    h.audio.done = [self] { return self->done_.load(); };
    h.audio.lost = [self] { return self->lost_.load(); };
    return h;
}

- (void)request:(NSString*)text fifo:(NSString*)fifo {
    const std::string s = text.UTF8String, pipe = fifo.UTF8String ?: "";
    dispatch_async(queue_, ^{
        json::Value r;
        if (!self->film_ || !json::parse(s, r)) return;
        const std::string op = r.get("op") ? r.get("op")->stringOr("") : "";
        Film& f = *self->film_;
        const auto n = [&](const char* k) { return r.get(k) ? r.get(k)->numberOr(0) : 0.0; };
        const aq_video::Thumbs::Prop prop = [&f](const char* k) { return f.prop(k); };
        // változhatott a választott felirat: a teljes felirat olvasása ilyenkor leáll
        const auto textTracks = [&] { if (self->thumbs_) self->thumbs_->tracks(prop); };
        [self tickWhileBusy];   // álló filmnél is újraindul
        if (op == "open") {
            f.set("ao-pcm-file", pipe);
            f.open(r);
            [self tickWhileBusy];
        } else if (op == "cmd") {
            f.command(r);
            textTracks();
        } else if (op == "lift") { self->lift_ = std::clamp(n("px"), 0.0, 2000.0); f.setLift(self->lift_, self->height_); }
        else if (op == "rect") {
            const int w = static_cast<int>(n("w")), h = static_cast<int>(n("h"));
            const bool other = std::exchange(self->width_, w) != w || std::exchange(self->height_, h) != h;
            f.setLift(self->lift_, h);
            if (other) f.pictureMoved();
        } else if (op == "compare") f.compare(r.get("on") && r.get("on")->b, r.get("x") ? r.get("x")->numberOr(0.5) : 0.5);
        else if (op == "subadd") {
            const std::string path = r.get("path") ? r.get("path")->stringOr("") : "";
            const char* a[] = { "sub-add", path.c_str(), "select", nullptr };
            if (f.token()) f.event(f.token(), std::string("\"event\":\"subfile\",\"ok\":") + (self->api_.command(f.mpv(), a) >= 0 ? "true" : "false"));
            textTracks();
        }
        else if (op == "audioadd") f.addAudioFile(r.get("path") ? r.get("path")->stringOr("") : "");   // az útvonal naplóba nem kerülhet
        else if (op == "audioclear") f.clearAudioFile();
        else if (!self->thumbs_) return;
        else if (op == "lines" && r.get("all") && r.get("all")->b) self->thumbs_->allLines(f.token(), f.timePos(), prop);
        else if (op == "lines") {
            const int sid = static_cast<int>(Film::dbl(f.prop("current-tracks/sub/id")));
            if (sid > 0 && f.token()) self->thumbs_->lines(f.timePos(), sid, f.prop("current-tracks/sub/external-filename"));
            else [[self host] emit:ns("{\"event\":\"lines\",\"token\":" + std::to_string(f.token()) + ",\"from\":0,\"to\":0,\"lines\":[]}")];
        } else if (op == "preview") self->thumbs_->preview(n("t"));
        else if (op == "learn" || op == "poster") {
            if (const json::Value* a = r.get(op == "learn" ? "paths" : "ids"); a && a->type == json::Value::Type::Array)
                for (const auto& x : a->arr) op == "learn" ? static_cast<void>(self->thumbs_->learn(x.stringOr(""))) : self->thumbs_->poster(x.stringOr(""));
        }
    });
}

/** Csak film közben jár; szünetben és a végén álló filmnél a következő kérésig szünetel. */
- (void)tickWhileBusy {
    if (timer_ || !film_ || !film_->busy()) return;
    timer_ = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue_);
    dispatch_source_set_timer(timer_, DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC, 10 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(timer_, ^{
        if (self->film_) self->film_->tick();
        if (self->film_ && self->film_->ticking()) return;
        dispatch_source_cancel(self->timer_);
        self->timer_ = nil;
    });
    dispatch_resume(timer_);
}

- (void)width:(int)w height:(int)h { picture_.size(w, h); }
- (void)audioState:(uint64_t)epoch done:(BOOL)done lost:(BOOL)lost {
    if (epoch != epoch_) return;
    done_ = done;
    lost_ = lost;
}
- (void)chainDelay:(double)seconds { dispatch_async(queue_, ^{ if (self->film_) self->film_->setChainDelay(seconds); }); }
/** A Film sorából válaszol, mert annak a beragadása is lefagyás. Kivéve, amíg a sor egy lap rajzolására vár: az véges. */
- (void)ping:(void (^)(int))reply {
    if (now() < grabUntil_) return reply(getpid());
    dispatch_async(queue_, ^{ reply(getpid()); });
}
@end

int main() {
    signal(SIGPIPE, SIG_IGN);   // a hang csövének olvasója eltűnhet
    @autoreleasepool {
        static Service* s = [Service new];
        NSXPCListener* l = [NSXPCListener serviceListener];
        l.delegate = s;
        [l resume];   // nem tér vissza
    }
    return 0;
}
