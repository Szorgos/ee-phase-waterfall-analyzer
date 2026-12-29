/**
 * A videófolyamat: betölti a libmpv-t, a filmet közös képpufferekbe rajzolja, a hangot a csőbe íratja.
 * A libmpv nyilvános felülete: client.h, render.h, render_gl.h (ISC licenc); a számértékek a 2-es főverzió állandói.
 */
#define GL_SILENCE_DEPRECATION
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <OpenGL/CGLIOSurface.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>

#include <dlfcn.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "kozos.h"

namespace {

struct Param { int tipus; void* adat; };
struct GlInit { void* (*cim)(void*, const char*); void* ctx; };
struct GlFbo { int fbo, w, h, belso; };
struct Esemeny { int id; int hiba; uint64_t jel; void* adat; };
enum { kApi = 1, kGl = 2, kFbo = 3, kFlip = 4, kVarjon = 12, kSwMeret = 17, kSwAlak = 18, kSwLepes = 19, kSwCim = 20 };

struct Mpv {
    unsigned long (*valtozat)() = nullptr;
    const char* (*hibaszoveg)(int) = nullptr;
    void (*szabadit)(void*) = nullptr;
    void* (*letrehoz)() = nullptr;
    int (*indit)(void*) = nullptr;
    void (*veg)(void*) = nullptr;
    int (*opcio)(void*, const char*, const char*) = nullptr;
    int (*parancs)(void*, const char**) = nullptr;
    int (*tul)(void*, const char*, const char*) = nullptr;
    char* (*kerd)(void*, const char*) = nullptr;
    Esemeny* (*var)(void*, double) = nullptr;
    int (*rajzNyit)(void**, void*, Param*) = nullptr;
    void (*rajzJelez)(void*, void (*)(void*), void*) = nullptr;
    uint64_t (*rajzUj)(void*) = nullptr;
    int (*rajzol)(void*, Param*) = nullptr;
    void (*rajzZar)(void*) = nullptr;

    bool betolt(const char* ut, std::string& hiba) {
        void* so = dlopen(ut, RTLD_NOW | RTLD_LOCAL);
        if (!so) { const char* e = dlerror(); hiba = e ? e : "dlopen"; return false; }
        const auto fv = [&](auto& f, const char* nev) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(dlsym(so, nev));
            if (!f && hiba.empty()) hiba = std::string("hiányzó függvény: ") + nev;
        };
        fv(valtozat, "mpv_client_api_version"); fv(hibaszoveg, "mpv_error_string"); fv(szabadit, "mpv_free"); fv(letrehoz, "mpv_create");
        fv(indit, "mpv_initialize"); fv(veg, "mpv_terminate_destroy"); fv(opcio, "mpv_set_option_string"); fv(parancs, "mpv_command");
        fv(tul, "mpv_set_property_string"); fv(kerd, "mpv_get_property_string"); fv(var, "mpv_wait_event");
        fv(rajzNyit, "mpv_render_context_create"); fv(rajzJelez, "mpv_render_context_set_update_callback"); fv(rajzUj, "mpv_render_context_update");
        fv(rajzol, "mpv_render_context_render"); fv(rajzZar, "mpv_render_context_free");
        if (hiba.empty() && valtozat() >> 16 != 2) hiba = "más főverzió: " + std::to_string(valtozat() >> 16);
        return hiba.empty();
    }
};

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @"(nem UTF-8)"; }

/** Egy képpuffer, és OpenGL-nél a hozzá tartozó rajzolócél. */
struct Puffer {
    IOSurface* kep = nil;
    GLuint tex = 0, fbo = 0;
};

class Film {
public:
    using Valasz = void (^)(NSDictionary*);
    ~Film() { allj(); }

    void kezdd(std::string lib, std::string film, std::string cso, bool sw, double keses, id<AqGazda> gazda, Valasz valasz) {
        allj();
        kilep_ = false;
        gazda_ = gazda;
        th_ = std::thread([this, lib, film, cso, sw, keses, valasz] { @autoreleasepool { fut(lib, film, cso, sw, keses, valasz); } });
    }
    void meret(int w, int h) {
        { std::lock_guard<std::mutex> l(m_); w_ = w; h_ = h; uj_ = true; }
        cv_.notify_all();
    }
    void allj() {
        if (!th_.joinable()) return;
        { std::lock_guard<std::mutex> l(m_); kilep_ = true; }
        cv_.notify_all();
        th_.join();
    }

private:
    std::string tul(const char* nev) {
        char* s = mpv_.kerd(h_mpv_, nev);
        std::string r = s ? s : "";
        if (s) mpv_.szabadit(s);
        return r;
    }

    void fut(const std::string& lib, const std::string& film, const std::string& cso, bool sw, double keses, Valasz valasz) {
        std::string hiba;
        const auto rossz = [&](const std::string& s) { valasz(@{ @"ok" : @NO, @"hiba" : ns(s) }); };
        if (!mpv_.rajzZar && !mpv_.betolt(lib.c_str(), hiba)) { mpv_ = Mpv{}; return rossz(hiba); }
        h_mpv_ = mpv_.letrehoz();
        if (!h_mpv_) return rossz("a lejátszó nem jött létre");
        const std::string del = std::to_string(-keses);
        const char* opciok[][2] = { { "config", "no" }, { "load-scripts", "no" }, { "ytdl", "no" }, { "terminal", "no" }, { "osc", "no" }, { "vo", "libmpv" },
                                    { "hwdec", sw ? "no" : "auto-safe" }, { "ao", "pcm" }, { "ao-pcm-file", cso.c_str() }, { "ao-pcm-waveheader", "no" },
                                    { "audio-format", "float" }, { "audio-channels", "stereo" }, { "audio-samplerate", "48000" }, { "audio-delay", del.c_str() },
                                    { "video-timing-offset", "0" }, { "keep-open", "yes" }, { "sws-allow-zimg", "no" }, { "input-media-keys", "no" }, { "media-controls", "no" } };
        for (const auto& o : opciok)
            if (const int r = mpv_.opcio(h_mpv_, o[0], o[1]); r < 0) NSLog(@"opció: %s: %s", o[0], mpv_.hibaszoveg(r));
        if (const int r = mpv_.indit(h_mpv_); r < 0) { vege(); return rossz(std::string("indítás: ") + mpv_.hibaszoveg(r)); }

        std::string rajzolo = "processzor";
        CGLContextObj ctx = nullptr;
        if (!sw) {
            ctx = glNyit(rajzolo, hiba);
            if (!ctx) { vege(); return rossz(hiba); }
        }
        void* rc = nullptr;
        GlInit gi{ [](void*, const char* nev) -> void* { return dlsym(RTLD_DEFAULT, nev); }, nullptr };
        Param nyit[] = { { kApi, const_cast<char*>(sw ? "sw" : "opengl") }, { sw ? 0 : kGl, &gi }, { 0, nullptr } };
        const int r = mpv_.rajzNyit(&rc, h_mpv_, nyit);
        if (r < 0) {
            if (ctx) glZar(ctx);
            vege();
            return rossz(std::string("rajzolófelület: ") + mpv_.hibaszoveg(r));
        }
        mpv_.rajzJelez(rc, [](void* p) {
            auto* f = static_cast<Film*>(p);
            { std::lock_guard<std::mutex> l(f->m_); f->uj_ = true; }
            f->cv_.notify_all();
        }, this);
        const char* tolt[] = { "loadfile", film.c_str(), nullptr };
        mpv_.parancs(h_mpv_, tolt);
        valasz(@{ @"ok" : @YES, @"hiba" : @"", @"valtozat" : ns(tul("mpv-version")), @"rajzolo" : ns(rajzolo) });

        std::vector<Puffer> pufferek;
        int w = 0, h = 0, kesz = 0, foglalt = 0;
        for (;;) {
            int kertW = 0, kertH = 0;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait_for(l, std::chrono::milliseconds(100), [this] { return uj_ || kilep_; });
                if (kilep_) break;
                uj_ = false;
                kertW = w_;
                kertH = h_;
            }
            while (const Esemeny* e = mpv_.var(h_mpv_, 0)) if (e->id == 0) break;
            const bool kocka = mpv_.rajzUj(rc) & 1;
            const bool masik = kertW != w || kertH != h;
            if ((!kocka && !masik) || kertW < 16 || kertH < 16) continue;
            @autoreleasepool {
                if (masik) {
                    for (Puffer& p : pufferek) elenged(p);
                    pufferek.assign(4, {});
                    w = kertW;
                    h = kertH;
                    for (Puffer& p : pufferek)
                        if (!foglal(p, w, h, ctx, hiba)) { [gazda_ adat:@{ @"hiba" : ns(hiba) }]; break; }
                }
                Puffer* cel = nullptr;
                for (Puffer& p : pufferek) if (p.kep && !p.kep.inUse) { cel = &p; break; }
                if (!cel) { cel = &pufferek[static_cast<size_t>(kesz) % pufferek.size()]; ++foglalt; }   // mind a képernyőn vagy úton van
                if (!cel->kep) continue;
                rajzol(rc, *cel, w, h, sw);
                [gazda_ kocka:cel->kep];
                if (++kesz % 60 == 30)
                    [gazda_ adat:@{ @"hwdec" : ns(tul("hwdec-current")), @"eldobott" : ns(tul("frame-drop-count")), @"kesz" : @(kesz), @"foglalt" : @(foglalt) }];
            }
        }
        mpv_.rajzJelez(rc, nullptr, nullptr);
        mpv_.rajzZar(rc);
        for (Puffer& p : pufferek) elenged(p);
        if (ctx) glZar(ctx);
        vege();
    }

    void vege() {
        mpv_.veg(h_mpv_);
        h_mpv_ = nullptr;
    }

    static CGLContextObj glNyit(std::string& nev, std::string& hiba) {
        // előbb gyorsítva; ha a gép nem tudja (virtuális gép), bármelyik rajzolóval
        const CGLPixelFormatAttribute gyors[] = { kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core), kCGLPFAAccelerated,
                                                  kCGLPFAAllowOfflineRenderers, static_cast<CGLPixelFormatAttribute>(0) };
        const CGLPixelFormatAttribute barmi[] = { kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
                                                  kCGLPFAAllowOfflineRenderers, static_cast<CGLPixelFormatAttribute>(0) };
        CGLPixelFormatObj pf = nullptr;
        GLint db = 0;
        CGLError e = CGLChoosePixelFormat(gyors, &pf, &db);
        if (e != kCGLNoError || !pf) e = CGLChoosePixelFormat(barmi, &pf, &db);
        CGLContextObj c = nullptr;
        if (e == kCGLNoError && pf) {
            e = CGLCreateContext(pf, nullptr, &c);
            CGLDestroyPixelFormat(pf);
        }
        if (e != kCGLNoError || !c) { hiba = std::string("OpenGL: ") + CGLErrorString(e); return nullptr; }
        CGLSetCurrentContext(c);
        const auto szoveg = [](GLenum k) { const GLubyte* s = glGetString(k); return std::string(s ? reinterpret_cast<const char*>(s) : "?"); };
        nev = szoveg(GL_RENDERER) + " / " + szoveg(GL_VERSION);
        return c;
    }
    static void glZar(CGLContextObj c) {
        CGLSetCurrentContext(nullptr);
        CGLDestroyContext(c);
    }

    static bool foglal(Puffer& p, int w, int h, CGLContextObj ctx, std::string& hiba) {
        p.kep = [[IOSurface alloc] initWithProperties:@{
            IOSurfacePropertyKeyWidth : @(w), IOSurfacePropertyKeyHeight : @(h), IOSurfacePropertyKeyBytesPerElement : @4,
            IOSurfacePropertyKeyPixelFormat : @(static_cast<uint32_t>('BGRA')) }];
        if (!p.kep) { hiba = "képpuffer"; return false; }
        if (!ctx) return true;
        glGenTextures(1, &p.tex);
        glBindTexture(GL_TEXTURE_RECTANGLE, p.tex);
        const CGLError e = CGLTexImageIOSurface2D(ctx, GL_TEXTURE_RECTANGLE, GL_RGBA8, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV,
                                                  (__bridge IOSurfaceRef)p.kep, 0);
        glGenFramebuffers(1, &p.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, p.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_RECTANGLE, p.tex, 0);
        const GLenum allapot = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_RECTANGLE, 0);
        if (e == kCGLNoError && allapot == GL_FRAMEBUFFER_COMPLETE) return true;
        hiba = std::string("rajzolócél: ") + CGLErrorString(e) + ", állapot " + std::to_string(allapot);
        return false;
    }
    static void elenged(Puffer& p) {
        if (p.fbo) glDeleteFramebuffers(1, &p.fbo);
        if (p.tex) glDeleteTextures(1, &p.tex);
        p = {};
    }

    void rajzol(void* rc, Puffer& p, int w, int h, bool sw) {
        int nemVar = 0, nemFordit = 0;
        if (sw) {
            [p.kep lockWithOptions:0 seed:nullptr];
            int meret[2] = { w, h };
            size_t lepes = static_cast<size_t>(p.kep.bytesPerRow);
            Param v[] = { { kSwMeret, meret }, { kSwAlak, const_cast<char*>("bgr0") }, { kSwLepes, &lepes }, { kSwCim, p.kep.baseAddress }, { kVarjon, &nemVar }, { 0, nullptr } };
            mpv_.rajzol(rc, v);
            [p.kep unlockWithOptions:0 seed:nullptr];
            return;
        }
        GlFbo cel{ static_cast<int>(p.fbo), w, h, GL_RGBA8 };
        Param v[] = { { kFbo, &cel }, { kFlip, &nemFordit }, { kVarjon, &nemVar }, { 0, nullptr } };
        mpv_.rajzol(rc, v);
        glFlush();   // a másik folyamat csak a kiadott parancsok eredményét látja
    }

    Mpv mpv_;
    void* h_mpv_ = nullptr;
    id<AqGazda> gazda_ = nil;
    std::thread th_;
    std::mutex m_;
    std::condition_variable cv_;
    int w_ = 0, h_ = 0;
    bool uj_ = false, kilep_ = false;
};

} // namespace

@interface Szolg : NSObject <AqSzolg, NSXPCListenerDelegate>
@end

@implementation Szolg {
    Film film_;
    NSXPCConnection* gazda_;   // akinek a filmje megy; csak a sor_ nyúl hozzá
    dispatch_queue_t sor_;     // indítás és leállítás egymás után; az életjel és a méret nem vár rájuk
}
- (instancetype)init {
    if ((self = [super init])) sor_ = dispatch_queue_create("film", DISPATCH_QUEUE_SERIAL);
    return self;
}
- (BOOL)listener:(NSXPCListener*)l shouldAcceptNewConnection:(NSXPCConnection*)c {
    c.exportedInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqSzolg)];
    c.exportedObject = self;
    c.remoteObjectInterface = [NSXPCInterface interfaceWithProtocol:@protocol(AqGazda)];
    // a főprogram bontotta a kapcsolatot vagy eltűnt: a film ne menjen tovább. (Kilépni nem szabad: egy új kapcsolat már úton lehet.)
    __weak NSXPCConnection* w = c;
    c.invalidationHandler = ^{ dispatch_async(self->sor_, ^{ if (!w || self->gazda_ == w) self->film_.allj(); }); };
    [c resume];
    return YES;
}
- (void)kezdd:(NSString*)konyvtar film:(NSString*)film cso:(NSString*)cso mod:(NSString*)mod keses:(double)mp valasz:(void (^)(NSDictionary*))valasz {
    NSXPCConnection* c = NSXPCConnection.currentConnection;
    dispatch_async(sor_, ^{
        self->gazda_ = c;
        self->film_.kezdd(konyvtar.UTF8String, film.UTF8String, cso.UTF8String, [mod isEqualToString:@"sw"], mp, [c remoteObjectProxy], valasz);
    });
}
- (void)meret:(int)szeles magas:(int)magas { film_.meret(szeles, magas); }
- (void)allj:(void (^)(void))valasz {
    dispatch_async(sor_, ^{
        self->film_.allj();
        valasz();
    });
}
- (void)elsz:(void (^)(int))valasz { valasz(getpid()); }
@end

int main() {
    @autoreleasepool {
        static Szolg* s = [Szolg new];
        NSXPCListener* l = [NSXPCListener serviceListener];
        l.delegate = s;
        [l resume];   // nem tér vissza
    }
    return 0;
}
