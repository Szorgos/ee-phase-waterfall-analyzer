/**
 * @file video_window_linux.cpp
 * @brief Videó az Aqulify linuxos ablakában (lásd video_window_linux.hpp).
 */
#include "video_window_linux.hpp"

// a saját fejlécek előbb: az X11 makrói (Bool, None) az utánuk jövő neveket elrontanák
#include "audio_types.hpp"
#include "live_source.hpp"
#include "media_session.hpp"
#include "mini_json.hpp"
#include "mpv_api.hpp"
#include "opened_files.hpp"
#include "video_film.hpp"
#include "video_mini_linux.hpp"
#include "video_thumbs.hpp"
#include "video_types.hpp"

#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <gdk/gdk.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#endif
#ifdef GDK_WINDOWING_X11
#include <epoxy/glx.h>
#include <gdk/gdkx.h>
#endif
#include <webkit2/webkit2.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>


namespace aq_video {

namespace json = ee_analyzer::json;
namespace {

std::string q(const std::string& s) { return "\"" + ee_analyzer::media::jsonEscape(s) + "\""; }
/** A kép legfeljebb ennyivel nagyobb a lyuknál minden oldalon, feketével: átméretezéskor a lyuk egy kockával megelőzheti. */
constexpr int kEdge = 48;
/** A perem oldalanként; a webes nézet szélén túl nem mehet, mert ott már az ablakon kívül látszana. */
struct Edges {
    int l = 0, t = 0, r = 0, b = 0;
    bool operator==(const Edges&) const = default;
};
struct Rect { int x = 0, y = 0, w = 0, h = 0; bool shown = false; };

/** Az Előtte / Utána két lapja a rajzoló GL-környezetben. */
struct Pages {
    GLuint tex[2] = {}, fbo[2] = {};
    int w = 0, h = 0;
    bool ready[2] = {};
    /** A page lap rajzolócélja, w × h képpontban; ha a méret változik, mindkettő újra kell. */
    GLuint target(int page, int nw, int nh) {
        if (nw != w || nh != h) {
            if (!tex[0]) { glGenTextures(2, tex); glGenFramebuffers(2, fbo); }
            for (int i = 0; i < 2; ++i) {
                glBindTexture(GL_TEXTURE_2D, tex[i]);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, nw, nh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
                ready[i] = false;
            }
            w = nw;
            h = nh;
        }
        return fbo[page];
    }
    bool both() const { return ready[0] && ready[1]; }
    /** x-ig az Előtte, onnan az Utána kép a most kötött rajzolócél x0, y0 sarkától, dw × dh méretben. */
    void show(double x, int x0, int y0, int dw, int dh) const {
        const int cut = static_cast<int>(std::lround(x * dw)), from = static_cast<int>(std::lround(x * w));
        glDisable(GL_SCISSOR_TEST);
        for (int i = 0; i < 2; ++i) {
            const int a = i ? cut : 0, b = i ? dw : cut, sa = i ? from : 0, sb = i ? w : from;
            if (b <= a || sb <= sa) continue;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[i]);
            glBlitFramebuffer(sa, 0, sb, h, x0 + a, y0, x0 + b, y0 + dh, GL_COLOR_BUFFER_BIT, dw == w && dh == h ? GL_NEAREST : GL_LINEAR);
        }
    }
    void drop() {
        if (tex[0]) { glDeleteFramebuffers(2, fbo); glDeleteTextures(2, tex); }
        *this = {};
    }
};

/** A most kötött rajzolócél képe BGRX sorokban, felülről lefelé (az OpenGL alulról kezdi). */
void readPixels(std::vector<uint8_t>& to, std::vector<uint8_t>& raw, int w, int h) {
    const bool gl = epoxy_is_desktop_gl();
    const size_t row = static_cast<size_t>(w) * 4;
    raw.resize(row * static_cast<size_t>(h));
    to.resize(raw.size());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, w, h, gl ? GL_BGRA : GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    for (int y = 0; y < h; ++y) std::memcpy(&to[static_cast<size_t>(y) * row], &raw[static_cast<size_t>(h - 1 - y) * row], row);
    if (!gl) for (size_t i = 0; i < to.size(); i += 4) std::swap(to[i], to[i + 2]);
}

/** A "key" esemény a lapnak: a billentyű neve, a módosítókkal, és hogy nyomva tartják-e; üres: nem továbbítható. */
std::string keyEvent(const GdkEventKey* e, bool repeat) {
    const guint u = gdk_keyval_to_unicode(e->keyval);
    std::string n;
    switch (e->keyval) {
        case GDK_KEY_Escape: n = "Escape"; break;
        case GDK_KEY_Left: n = "ArrowLeft"; break;
        case GDK_KEY_Right: n = "ArrowRight"; break;
        case GDK_KEY_Up: n = "ArrowUp"; break;
        case GDK_KEY_Down: n = "ArrowDown"; break;
        case GDK_KEY_AudioNext: n = "MediaTrackNext"; break;
        case GDK_KEY_AudioPrev: n = "MediaTrackPrevious"; break;
        case GDK_KEY_AudioPlay: case GDK_KEY_AudioPause: n = "MediaPlayPause"; break;
        default:
            if (e->keyval >= GDK_KEY_F1 && e->keyval <= GDK_KEY_F12) n = "F" + std::to_string(e->keyval - GDK_KEY_F1 + 1);
            else if (u && g_unichar_isprint(u)) { char b[6]; n.assign(b, static_cast<size_t>(g_unichar_to_utf8(u, b))); }
    }
    if (n.empty()) return {};
    const auto mod = [&](const char* k, guint bit) { return std::string(",\"") + k + "\":" + (e->state & bit ? "true" : "false"); };
    return "{\"event\":\"key\",\"key\":" + q(n) + mod("ctrl", GDK_CONTROL_MASK) + mod("shift", GDK_SHIFT_MASK) + mod("alt", GDK_MOD1_MASK) + ",\"repeat\":" + (repeat ? "true}" : "false}");
}

/** Az általános betűnév valódi készlete, ahogy a rendszer (Pango) választja; üres: nem derült ki. */
std::string systemFont(const std::string& generic) {
    std::string name;
    PangoContext* c = gdk_pango_context_get();
    PangoFontDescription* want = pango_font_description_from_string(generic.c_str());
    if (PangoFont* f = pango_context_load_font(c, want)) {
        PangoFontDescription* got = pango_font_describe(f);
        if (const char* s = pango_font_description_get_family(got)) name = s;
        pango_font_description_free(got);
        g_object_unref(f);
    }
    pango_font_description_free(want);
    g_object_unref(c);
    return name;
}

/** Összeomlás-jel: ha a felület videó közben hal meg, a következő indulás gyorsítás nélkül próbálja. */
std::string crashMark() {
    // Csak a felhasználó saját mappája lehet: a közös /tmp-ben más felhasználó hivatkozást tehetne a megjósolható név helyére.
    if (const char* d = g_getenv("XDG_RUNTIME_DIR"); d && *d == '/') return std::string(d) + "/aqulify-video-fut";
    const std::string dir = std::string(g_get_user_cache_dir()) + "/aqulify";
    g_mkdir_with_parents(dir.c_str(), 0700);
    return dir + "/aqulify-video-fut";
}
} // namespace

struct VideoWindow::Impl {
    GtkWidget *win, *view;
    std::function<void(const std::string&)> emit;

    aq_mpv::Api api;
    std::string apiError;
    bool apiTried = false, saidSafe = false;
    aq_mpv::RenderContext* rc = nullptr;

    bool oldCard = false;                    // a videókártya OpenGL 3.0-t sem tud (kb. 2010 előtti); a Raspberry Pi tudomásunk szerint 3.1-et tud
    std::unique_ptr<Thumbs> thumbs;          // csak ha van libmpv
    std::filesystem::path lastShot;          // a legutóbb elmentett pillanatkép
    // a kép másik kijelzőn: saját, teljes képernyős ablak; a főablakban (Waylanden) kis élő kép marad
    GtkWidget* out = nullptr;
    GdkMonitor* outMonitor = nullptr;
    std::string outId, outName;
    HeldKey outHeld;                         // a másik kijelző ablakában nyomva tartott billentyű
    int outNumber = 0;                       // a kijelző sorszáma a megnyitáskor (névtelen kijelző kiírásához)
    guint outTimer = 0;
    // kisablak: a kép a rajzoló GL-környezetből a memórián át megy bele, ezért a nyitása és a zárása a filmet nem érinti
    std::unique_ptr<MiniWindow> mini;
    mini::Look miniLook;                     // a lap adatai (némítás, téma, feliratok)
    bool miniPlays = false;                  // a kisablakban megy a film
    std::function<void()> miniChanged;
    std::vector<uint8_t> miniFrame, miniRaw; // Waylanden a miniFrame, a miniW, a miniH és a miniSent az m alatt
    int miniW = 0, miniH = 0;                // a kért képméret; 0: nincs kisablak
    bool miniSent = false;                   // a kocka a fő szálra vár
    bool miniNew = false;                    // Waylanden, az m alatt: most nyílt, még nem kapott kockát
    GLuint miniTex = 0, miniFbo = 0;         // X11: a kisablak méretű kép az area GL-környezetében
    int miniTw = 0, miniTh = 0;
    guint miniSettle = 0, miniMove = 0;
    unsigned miniTicks = 0;
    std::vector<std::string> dragged;        // az ablak fölött húzott film- és hangfájlok
    bool draggedAny = false;                 // húztak-e egyáltalán fájlt
    guint filmTimer = 0;                     // csak film közben jár

    Rect rect;
    bool transparent = false;
    gulong drawHook = 0;
    std::atomic<gint64> frameAsked{ 0 };     // X11: mikor szólt a lejátszó a mostani kockáért (bármely szálról)
    double late = 0, leadSet = 0;            // X11: ennyi idő alatt készül el egy kocka, és ennyivel adjuk később a hangot
    double lift = 0;                         // ennyi képpontot takarnak alul a lap vezérlői
    GtkCssProvider* css = nullptr;

    // X11: GtkGLArea
    GtkWidget *fixed = nullptr, *area = nullptr;
    Pages areaPages;                         // az area GL-környezetében
    double areaSplit = -1;
#ifdef GDK_WINDOWING_WAYLAND
    // Wayland: képréteg saját szállal. Az m alatt: wake, quit, w, h, scale, shown.
    wl_subcompositor* subcomp = nullptr;
    wl_surface* surf = nullptr;
    wl_subsurface* sub = nullptr;
    wl_egl_window* eglWin = nullptr;
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    bool wake = false, quit = false, shown = false, rcReady = false, rcFailed = false;
    int w = 16, h = 16, scale = 1;
    int grabPage = -1;                       // az m alatt: ezt a lapot kéri a fő szál (-1: kész); splitAt: a vonal helye, vagy -1
    bool grabOk = false;
    unsigned grabSeq = 0;                    // hányadik kérés: a késve elkészült lap nem válaszolhat egy későbbi kérésre
    double splitAt = -1;
    Edges edge;                              // az m alatt, a lap képpontjaiban
    // a másik kijelző képrétege; az m alatt: xwant, xhas, xw, xh, xscale
    wl_surface* xsurf = nullptr;
    wl_subsurface* xsub = nullptr;
    wl_egl_window* xwin = nullptr;
    bool xwant = false, xhas = false;
    int xw = 16, xh = 16, xscale = 1;
    int sentW = 0, sentH = 0;                // az m alatt: a miniFrame mérete
#endif
    Film film{ host(), options(), crashMark() };   // a film vezérlése: a közös kód; csak a fő szál

    bool wayland() const {
#ifdef GDK_WINDOWING_WAYLAND
        return GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(win));
#else
        return false;
#endif
    }

    // ------------------------------------------------------------------ libmpv
    static Film::Options options() {
        Film::Options o{ { "ao", "pipewire" }, { "audio-client-name", ee_analyzer::livesrc::kOwnVideoName } };   // erről ismeri fel a motor a saját videót
        for (const char* ca : { "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/certs/ca-certificates.crt", "/etc/ssl/cert.pem" })
            if (g_file_test(ca, G_FILE_TEST_EXISTS)) { o.emplace_back("tls-ca-file", ca); o.emplace_back("tls-verify", "yes"); break; }
        return o;
    }

    Film::Host host() {
        Film::Host h;
        h.emit = [this](const std::string& s) { emit(s); };
        h.wake = [this] { g_idle_add(+[](gpointer d) -> gboolean { static_cast<Impl*>(d)->film.drain(); return G_SOURCE_REMOVE; }, this); };
        h.awake = [this] { ensureTick(); };
        h.ensureOutput = [this] { return ensureOutput(); };
        // Régi kártya: 1080p-nél a dekódere kb. 56 képet bír (i5-520M, mérve), a processzor ennek többszörösét. Efölött a kép
        // lemaradna a hangtól.
        h.tooMuchForGpu = [this](double load) { return oldCard && load > 1920.0 * 1088 * 40; };
        h.setScreen = [this](const std::string& id) { setScreen(id); };
        h.onOtherScreen = [this] { return out || mini; };
        h.setMini = [this](bool on) { return setMini(on); };
        h.changed = [this] { applyRect(); };
        h.finished = [this] { closeOutLater(); };
        h.thumbs = [this](uint64_t t, const std::string& p) { if (thumbs) thumbs->film(t, p); };
        h.audioDevice = [](const std::string& d) { return "pipewire/" + d; };
        h.shotDir = [] {
            const char* pics = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
            const bool has = pics && *pics;
            return std::pair{ std::filesystem::path(has ? pics : g_get_home_dir()), has };
        };
        h.shotSaved = [this](const std::filesystem::path& f) { lastShot = f; if (thumbs) thumbs->shot(f.string()); };
        h.audioFiles = true;
        h.font = systemFont;
        h.log = [](const std::string& s) { std::cerr << s << "\n"; };
        h.findCrop = [this](uint64_t t) {
            if (thumbs) thumbs->crop(t, [this](uint64_t tok, const Crop& c) { film.cropFound(tok, c); });
            else film.cropFound(t, {});
        };
        h.grab = [this](int page) { return grab(page); };
        h.split = [this](double x) { split(x); };
        return h;
    }

    bool ensureApi() {
        if (!apiTried) {
            apiTried = true;
            if (api.load(apiError)) film.setApi(api);
            else std::cerr << "[Videó] A lejátszókönyvtár nem elérhető: " << apiError << "\n";
        }
        return film.haveApi();
    }

    void open(const json::Value& r) {
        ensureApi();
        film.open(r);
    }
    /** A film időzítője; szünetben és a film végén leáll, a film műveletei újraindítják (Host::awake). A kisablak is ebből frissül. */
    void ensureTick() {
        if (filmTimer) return;
        filmTimer = g_timeout_add(50, +[](gpointer d) -> gboolean {
            auto* s = static_cast<Impl*>(d);
            s->film.tick();
            // a kérdezés megvárja a libmpv-t, az pedig X11-en ennek a szálnak a rajzolására várhat: elég másodpercenként négyszer
            if (++s->miniTicks % 5 == 0 || !s->film.ticking()) s->updateMini();
            if (s->film.ticking()) return G_SOURCE_CONTINUE;
            s->filmTimer = 0;
            return G_SOURCE_REMOVE;
        }, this);
    }

    // ------------------------------------------------------------------ Előtte / Utána
    bool grab(int page) {
#ifdef GDK_WINDOWING_WAYLAND
        if (wayland()) {
            std::unique_lock<std::mutex> l(m);
            if (!th.joinable() || !rcReady || quit) return false;
            grabPage = page;
            grabOk = false;
            ++grabSeq;
            wake = true;
            cv.notify_all();
            if (cv.wait_for(l, std::chrono::milliseconds(Film::kGrabMs), [this] { return grabPage < 0 || quit; })) return grabOk;
            grabPage = -1;
            ++grabSeq;
            return false;
        }
#endif
        if (!area || !rc) return false;
        gtk_gl_area_make_current(GTK_GL_AREA(area));
        const int s = gtk_widget_get_scale_factor(area), aw = gtk_widget_get_allocated_width(area) * s, ah = gtk_widget_get_allocated_height(area) * s;
        if (aw < 16 || ah < 16) return false;
        render(static_cast<int>(areaPages.target(page, aw, ah)), 16, 16, false);   // más méret: a libmpv nem adhatja vissza a kész, régi képet
        render(static_cast<int>(areaPages.target(page, aw, ah)), aw, ah, false);
        areaPages.ready[page] = true;
        return true;
    }
    void split(double x) {
#ifdef GDK_WINDOWING_WAYLAND
        if (wayland()) {
            { std::lock_guard<std::mutex> l(m); splitAt = x; wake = true; }
            cv.notify_all();
            return;
        }
#endif
        areaSplit = x;
        if (area) gtk_gl_area_queue_render(GTK_GL_AREA(area));
    }

    // ------------------------------------------------------------------ kisablak
    Mini setMini(bool on) {
        if (!on) { closeMini(); return Mini::Off; }
        if (mini) return mini->onTop() ? Mini::OnTop : Mini::Plain;
        if (!ensureOutput()) return Mini::Off;
        if (out) { closeOut(); screenEvent(); }
        MiniWindow::Host h;
        h.press = [this](mini::Button b) {
            if (b == mini::Button::Back) film.mini(false);
            else emit(std::string("{\"event\":\"mini_button\",\"button\":\"") + (b == mini::Button::Sound ? "sound" : "play") + "\"}");
        };
        h.key = [this](GdkEventKey* e, bool repeat) { if (const std::string s = keyEvent(e, repeat); !s.empty()) emit(s); };
        h.resized = [this] { sizeMini(); };
        mini = std::make_unique<MiniWindow>(win, film.pictureRatio(), miniLook, std::move(h));
#ifdef GDK_WINDOWING_WAYLAND
        { std::lock_guard<std::mutex> l(m); miniNew = true; }
#endif
        sizeMini();
        ensureTick();   // szünetben az időzítő már állhat
        return mini->onTop() ? Mini::OnTop : Mini::Plain;
    }

    void closeMini() {
        if (!mini) return;
#ifdef GDK_WINDOWING_WAYLAND
        { std::lock_guard<std::mutex> l(m); miniW = miniH = 0; wake = true; }
        cv.notify_all();
#else
        miniW = miniH = 0;
#endif
        mini.reset();
        setMiniPlays(false);
        if (miniFbo) {
            if (area && gtk_widget_get_realized(area) && !gtk_gl_area_get_error(GTK_GL_AREA(area))) {   // különben a GL-környezettel együtt már megszűntek
                gtk_gl_area_make_current(GTK_GL_AREA(area));
                glDeleteFramebuffers(1, &miniFbo);
                glDeleteTextures(1, &miniTex);
            }
            miniFbo = miniTex = 0;
            miniTw = miniTh = 0;
        }
    }

    void sizeMini() {
        if (!mini) return;   // a megnyitás közben jön: a setMini a végén maga hívja
        const int nw = mini->pixelWidth(), nh = mini->pixelHeight();
#ifdef GDK_WINDOWING_WAYLAND
        if (wayland()) {
            { std::lock_guard<std::mutex> l(m); miniW = nw; miniH = nh; wake = true; }
            cv.notify_all();
            return;
        }
#endif
        miniW = nw;
        miniH = nh;
        areaMini(true);
    }

    void setMiniPlays(bool on) {
        if (on == miniPlays) return;
        miniPlays = on;
        if (miniChanged) miniChanged();
    }

    void updateMini() {
        if (!mini) return;
        const double all = Film::dbl(film.prop("duration"));
        miniLook.playing = film.prop("pause") == "no" && film.prop("eof-reached") != "yes";
        miniLook.done = all > 0 && film.loaded() ? std::clamp(film.timePos() / all, 0.0, 1.0) : -1;
        setMiniPlays(film.loaded() && miniLook.playing);
        mini->update(film.loaded() ? film.pictureRatio() : 16.0 / 9, miniLook);
    }

    /**
     * Ha a fő szál 0,2 másodpercnél tovább nem rajzol, a libmpv lemond az új kockáról: a jelzése megjön, de új kockát már nem mond, és
     * az utolsó rajzolás a régit mutatja. Szünetben így a régi kép maradna kint, ezért ilyenkor kicsit később újrarajzoljuk.
     */
    void redrawMiniLater() {
        if (!miniSettle)
            miniSettle = g_timeout_add(60, +[](gpointer d) -> gboolean {
                auto* s = static_cast<Impl*>(d);
                s->miniSettle = 0;
                s->areaMini(true);
                return G_SOURCE_REMOVE;
            }, this);
    }

    /** X11: a kocka a kisablakba. A főablak rajzolási körére nem vár: az lehet kis méretre zárva is. */
    void areaMini(bool force) {
        if (!mini || !area || !rc || miniW < 1) return;
        gtk_gl_area_make_current(GTK_GL_AREA(area));
        const bool frame = api.render_context_update(rc) & aq_mpv::kUpdateFrame;
        const gint64 t0 = frameAsked.exchange(0);
        if (!frame && !force) { redrawMiniLater(); return; }
        if (!miniFbo) { glGenTextures(1, &miniTex); glGenFramebuffers(1, &miniFbo); }
        glBindFramebuffer(GL_FRAMEBUFFER, miniFbo);
        if (miniTw != miniW || miniTh != miniH) {
            glBindTexture(GL_TEXTURE_2D, miniTex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, miniW, miniH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, miniTex, 0);
            miniTw = miniW;
            miniTh = miniH;
        }
        render(static_cast<int>(miniFbo), miniW, miniH, false);
        glBindFramebuffer(GL_FRAMEBUFFER, miniFbo);
        readPixels(miniFrame, miniRaw, miniW, miniH);
        mini->frame(miniFrame, miniW, miniH);
        if (frame && t0) lead(static_cast<double>(g_get_monotonic_time() - t0) / 1e6);
        gtk_gl_area_queue_render(GTK_GL_AREA(area));   // a főablakban kis élő kép marad
    }

    // ------------------------------------------------------------------ másik kijelző
    static std::string monitorName(GdkMonitor* m) { const char* s = gdk_monitor_get_model(m); return s ? s : ""; }
    static std::string monitorId(int i, GdkMonitor* m) { return std::to_string(i) + ":" + monitorName(m); }

    void screenEvent() {
        emit("{\"event\":\"screen\",\"id\":" + q(outId) + ",\"name\":" + q(outName) + ",\"live\":" + (wayland() ? "true" : "false") + "}");
    }

    /** "": az ablakban; különben a kijelző azonosítója (info()). Ismeretlen kijelző: marad az ablakban. */
    void setScreen(const std::string& id) {
        if (outTimer) { g_source_remove(outTimer); outTimer = 0; }
        if (id == outId) return;
        closeOut();
        GdkDisplay* dpy = gtk_widget_get_display(win);
        for (int i = 0, n = gdk_display_get_n_monitors(dpy); i < n && !id.empty(); ++i)
            if (GdkMonitor* m = gdk_display_get_monitor(dpy, i); monitorId(i, m) == id) { openOut(m, i, id); break; }
        film.screenChanged();
        applyRect();
        screenEvent();
    }

    void openOut(GdkMonitor* mon, int index, const std::string& id) {
        if (!ensureOutput()) return;
        GdkRectangle g{};
        gdk_monitor_get_geometry(mon, &g);
        out = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        outMonitor = mon;
        outId = id;
        outName = monitorName(mon);
        outNumber = index + 1;
        gtk_window_set_title(GTK_WINDOW(out), "Aqulify");
        gtk_window_set_decorated(GTK_WINDOW(out), FALSE);
        gtk_window_set_default_size(GTK_WINDOW(out), g.width, g.height);
        gtk_window_move(GTK_WINDOW(out), g.x, g.y);   // X11: van ablakkezelő, amelyik csak a helyéből tudja, melyik kijelzőn legyen teljes képernyős
        gtk_style_context_add_class(gtk_widget_get_style_context(out), "aq-video-out");
        g_signal_connect(out, "key-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventKey* e, gpointer p) -> gboolean {
            // a lap kezeli, mintha a főablakban nyomták volna meg
            auto* i = static_cast<Impl*>(p);
            if (const std::string s = keyEvent(e, i->outHeld.press(e)); !s.empty()) i->emit(s);
            return TRUE;
        }), this);
        outHeld.forget();
        outHeld.watch(out);
        g_signal_connect(out, "delete-event", G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer p) -> gboolean {
            static_cast<Impl*>(p)->emit("{\"event\":\"key\",\"key\":\"Escape\"}");
            return TRUE;
        }), this);
        g_signal_connect(out, "size-allocate", G_CALLBACK(+[](GtkWidget*, GdkRectangle*, gpointer p) { static_cast<Impl*>(p)->sizeOut(); }), this);
        gtk_widget_realize(out);
        if (GdkCursor* c = gdk_cursor_new_for_display(gtk_widget_get_display(out), GDK_BLANK_CURSOR)) {
            gdk_window_set_cursor(gtk_widget_get_window(out), c);
            g_object_unref(c);
        }
        if (!wayland()) moveArea(true);
        gtk_window_fullscreen_on_monitor(GTK_WINDOW(out), gtk_widget_get_screen(win), index);
        gtk_widget_show_all(out);
#ifdef GDK_WINDOWING_WAYLAND
        if (wayland()) {
            GdkDisplay* gd = gtk_widget_get_display(win);
            xsurf = wl_compositor_create_surface(gdk_wayland_display_get_wl_compositor(gd));
            xsub = wl_subcompositor_get_subsurface(subcomp, xsurf, gdk_wayland_window_get_wl_surface(gtk_widget_get_window(out)));
            wl_subsurface_set_desync(xsub);
            wl_region* none = wl_compositor_create_region(gdk_wayland_display_get_wl_compositor(gd));
            wl_surface_set_input_region(xsurf, none);
            wl_region_destroy(none);
            xwin = wl_egl_window_create(xsurf, 16, 16);
            sizeOut();
            { std::lock_guard<std::mutex> l(m); xwant = xhas = wake = true; }   // innentől a rajzolószál használhatja
            cv.notify_all();
        }
#endif
    }

    void sizeOut() {
        if (!out) return;
#ifdef GDK_WINDOWING_WAYLAND
        if (xwin) {
            const int s = gtk_widget_get_scale_factor(out);
            { std::lock_guard<std::mutex> l(m); xw = std::max(16, gtk_widget_get_allocated_width(out) * s); xh = std::max(16, gtk_widget_get_allocated_height(out) * s); xscale = s; wake = true; }
            cv.notify_all();
            gtk_widget_queue_draw(out);
            return;
        }
#endif
        if (area) gtk_gl_area_queue_render(GTK_GL_AREA(area));
    }

    void closeOut() {
        if (!out) return;
#ifdef GDK_WINDOWING_WAYLAND
        if (xwin) {
            {
                std::unique_lock<std::mutex> l(m);
                xwant = false;
                wake = true;
                cv.notify_all();
                cv.wait(l, [this] { return !xhas || quit; });   // a rajzolószál elengedte a felületet
            }
            wl_egl_window_destroy(xwin); xwin = nullptr;
            wl_subsurface_destroy(xsub); xsub = nullptr;
            wl_surface_destroy(xsurf); xsurf = nullptr;
        }
#endif
        if (!wayland()) moveArea(false);
        GtkWidget* w0 = out;
        out = nullptr;
        outMonitor = nullptr;
        outId.clear();
        outName.clear();
        gtk_widget_destroy(w0);
    }
    /** A film vége után rövid ideig nyitva marad: a sor következő filmje ugyanott folytatódik. */
    void closeOutLater() {
        if ((!out && !mini) || outTimer) return;
        outTimer = g_timeout_add(2500, +[](gpointer p) -> gboolean {
            auto* s = static_cast<Impl*>(p);
            s->outTimer = 0;
            if (s->film.token() == 0) { s->film.mini(false); if (s->out) { s->closeOut(); s->screenEvent(); } s->applyRect(); }
            return G_SOURCE_REMOVE;
        }, this);
    }

    /** Változott a kijelzők listája; ha az tűnt el, amelyiken a film megy, a kép visszajön, és a lejátszás megáll. */
    void monitorsChanged(GdkMonitor* removed) {
        if (removed && removed == outMonitor) {
            const std::string name = outName;
            film.set("pause", "yes");
            closeOut();
            film.screenChanged();
            applyRect();
            screenEvent();
            emit("{\"event\":\"screen_lost\",\"number\":" + std::to_string(outNumber) + ",\"name\":" + q(name) + "}");
        }
        emit("{\"event\":\"screens\"}");
        displaysMoved();
    }
    /** Az ablakkezelő és az XWayland a kijelzők változását később követi: a kisablakot kicsivel utána, egyszer igazítjuk. */
    void displaysMoved() {
        if (!mini) return;
        if (miniMove) g_source_remove(miniMove);
        miniMove = g_timeout_add(700, +[](gpointer p) -> gboolean {
            auto* s = static_cast<Impl*>(p);
            s->miniMove = 0;
            if (s->mini) s->mini->displayChanged();
            return G_SOURCE_REMOVE;
        }, this);
    }

    /** X11: a rajzoló elem átköltöztetése. Az új ablakban új GL-környezet jön létre, ezért a kép rövid időre megszakad. */
    void moveArea(bool outside) {
        if (!area) return;
        const std::string vid = film.prop("vid");
        film.set("vid", "no");
        if (rc) {
            gtk_gl_area_make_current(GTK_GL_AREA(area));
            areaPages.drop();
            api.render_context_set_update_callback(rc, nullptr, nullptr);
            api.render_context_free(rc);
            rc = nullptr;
        }
        g_object_ref(area);
        gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(area)), area);
        gtk_widget_set_size_request(area, 16, 16);
        if (outside) gtk_container_add(GTK_CONTAINER(out), area);
        else gtk_fixed_put(GTK_FIXED(fixed), area, 0, 0);
        g_object_unref(area);
        gtk_widget_show(area);
        gtk_widget_realize(area);
        areaContext();
        film.set("vid", vid.empty() || vid == "no" ? "auto" : vid);
    }

    /** Változhatott a választott felirat: a teljes felirat olvasása ilyenkor leáll. */
    void textTracks() { if (thumbs) thumbs->tracks([this](const char* k) { return film.prop(k); }); }

    /** Fájlválasztó a filmhez: a párbeszéd a natívé, a lap az útvonalat nem kapja meg. Üres: mégse, vagy közben váltott a film. */
    std::string filmFile(const char* name, const std::vector<std::string>& types, const std::string& dir, bool any) {
        GtkFileChooserNative* n = gtk_file_chooser_native_new(nullptr, GTK_WINDOW(win), GTK_FILE_CHOOSER_ACTION_OPEN, nullptr, nullptr);
        GtkFileFilter* flt = gtk_file_filter_new();
        gtk_file_filter_set_name(flt, name);
        for (const std::string& e : types) {
            std::string up = e;
            for (char& c : up) c = g_ascii_toupper(c);
            gtk_file_filter_add_pattern(flt, ("*." + e).c_str());
            gtk_file_filter_add_pattern(flt, ("*." + up).c_str());
        }
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(n), flt);
        if (any) {
            GtkFileFilter* all = gtk_file_filter_new();
            gtk_file_filter_set_name(all, "*");
            gtk_file_filter_add_pattern(all, "*");
            gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(n), all);
        }
        if (!dir.empty()) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(n), dir.c_str());
        const uint64_t t = film.token();
        std::string picked;
        if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(n)) == GTK_RESPONSE_ACCEPT && t == film.token())
            if (char* file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(n))) {
                picked = file;
                g_free(file);
            }
        g_object_unref(n);
        return picked;
    }
    void subtitleFile() {
        if (!film.token() || !film.loaded()) return;
        const std::string file = filmFile("SRT, ASS, VTT, SUB, SUP", { "srt", "ass", "ssa", "vtt", "sub", "sup" },
                                          Film::isUrl(film.path()) ? std::string() : std::filesystem::path(film.path()).parent_path().string(), false);
        if (file.empty()) return;
        const char* a[] = { "sub-add", file.c_str(), "select", nullptr };
        const bool ok = api.command(film.mpv(), a) >= 0;
        film.event(film.token(), std::string("\"event\":\"subfile\",\"ok\":") + (ok ? "true" : "false"));
    }
    void audioFile() {
        if (!film.token() || !film.loaded()) return;
        std::vector<std::string> types(std::begin(ee_analyzer::player::kAudioExtensions), std::end(ee_analyzer::player::kAudioExtensions));
        types.insert(types.end(), std::begin(ee_analyzer::player::kFilmAudioExtensions), std::end(ee_analyzer::player::kFilmAudioExtensions));
        if (const std::string file = filmFile("FLAC, WAV, MP3, AAC, AC3, DTS, MKA", types, u8Text(film.audioFolder()), true); !file.empty()) {
            if (g_utf8_validate(file.c_str(), -1, nullptr)) film.addAudioFile(file);
            else film.event(film.token(), "\"event\":\"audiofile\",\"ok\":false");   // más kódolású név: a motor nem tudná megjegyezni
        }
    }

    /** A legutóbbi pillanatkép a vágólapra. */
    void copyShot() {
        GdkPixbuf* p = lastShot.empty() ? nullptr : gdk_pixbuf_new_from_file(lastShot.string().c_str(), nullptr);
        if (p) { gtk_clipboard_set_image(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), p); g_object_unref(p); }
        emit(std::string("{\"event\":\"copied\",\"ok\":") + (p ? "true" : "false") + "}");
    }

    /**
     * Fájlok az ablak fölött: a WebKit a húzás közben elkéri a listát, mi is megnézzük. Ha van benne film vagy hangfájl, a lap
     * mutatja a célterületet, és az elengedésnél ("drop") kapja meg az útvonalakat; minden más húzás a lapé marad.
     */
    void dragData(GtkSelectionData* data) {
        char** uris = gtk_selection_data_get_uris(data);
        if (!uris) return;
        dragged.clear();
        draggedAny = *uris != nullptr;
        bool video = false, audio = false;
        for (char** u = uris; *u && dragged.size() < 200; ++u)
            if (char* f = g_filename_from_uri(*u, nullptr, nullptr)) {
                if (ee_analyzer::player::isOpenable(f) && g_utf8_validate(f, -1, nullptr)) {
                    dragged.emplace_back(f);
                    (ee_analyzer::player::isVideoFile(f) ? video : audio) = true;
                }
                g_free(f);
            }
        g_strfreev(uris);
        emit(std::string("{\"event\":\"drag\",\"video\":") + (video ? "true" : "false") + ",\"audio\":" + (audio ? "true" : "false") + "}");
    }
    void drop() {
        const std::string fields = ee_analyzer::player::openedFilesFields(dragged, draggedAny && dragged.empty());
        dragged.clear();
        draggedAny = false;
        emit("{\"event\":\"drop\"," + fields + "}");
    }

    std::string info() {
        const bool ok = ensureApi();
        if (ok && film.safeMode() && !std::exchange(saidSafe, true)) std::cerr << "[Videó] A felület a legutóbb videó közben állt le: most gyorsítás nélkül indul.\n";
        const bool made = ok && film.ensure();
        if (made && !thumbs) thumbs = std::make_unique<Thumbs>(api, emit);
        std::string s = std::string("{\"ready\":") + (made ? "true" : "false") + ",\"mpv\":\"\",\"decoders\":" + (made ? film.decodersJson() : "[]") +
                        ",\"features\":" + film.featuresJson() + ",\"screens\":[";
        GdkDisplay* dpy = gtk_widget_get_display(win);
        const int n = gdk_display_get_n_monitors(dpy);
        GdkWindow* gw = gtk_widget_get_window(win);
        GdkMonitor* here = gw ? gdk_display_get_monitor_at_window(dpy, gw) : nullptr;   // ahol az Aqulify ablaka van
        for (int i = 0; i < n && i < 16; ++i) {
            GdkMonitor* m = gdk_display_get_monitor(dpy, i);
            GdkRectangle g{};
            gdk_monitor_get_geometry(m, &g);
            const int sc = gdk_monitor_get_scale_factor(m);
            const char* model = gdk_monitor_get_model(m);
            const std::string name = model ? model : "";
            s += (i ? ",{" : "{") + std::string("\"id\":") + q(monitorId(i, m)) + ",\"x\":" + std::to_string(g.x) + ",\"y\":" + std::to_string(g.y) + ",\"name\":" + q(name) + ",\"width\":" +
                 std::to_string(g.width * sc) + ",\"height\":" + std::to_string(g.height * sc) + ",\"primary\":" +
                 (gdk_monitor_is_primary(m) ? "true" : "false") + ",\"here\":" + (m == here ? "true" : "false") + "}";   // a HDR-képességet a GDK nem mondja meg
        }
        return s + "],\"audioDrop\":true" + (plainFedora() ? ",\"codecGuide\":\"fedora\"" : "") + "}";
    }

    /**
     * Sima Fedora-e: ott a rendszer csomagjaiból kimarad a H.264 és a H.265 teljes dekódere, és a lap megmondja, honnan
     * pótolható. A Fedorára épülő, de saját néven futó rendszerek mást adnak, a képfájlból frissülőkön (ostree) pedig a parancsok
     * nem működnek: ezeken a lap nem jelenik meg.
     */
    static bool plainFedora() {
        std::error_code ec;
        if (std::filesystem::exists("/run/ostree-booted", ec)) return false;
        std::ifstream f("/etc/os-release");
        for (std::string l; std::getline(f, l);)
            if (l == "ID=fedora" || l == "ID=\"fedora\"") return true;
        return false;
    }

    // ------------------------------------------------------------------ átlátszó ablak, a kép helye
    void setTransparent(bool on) {
        if (!css) {
            css = gtk_css_provider_new();
            gtk_css_provider_load_from_data(css, "window.aq-video { background: transparent; } window.aq-video-gl, window.aq-video-out { background: #000; }", -1, nullptr);
            gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(win), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_USER);
        }
        if (on == transparent) return;
        transparent = on;
        if (wayland() && !drawHook)
            // OpenGL nélkül (régi videókártya) a GTK a tartós képpufferre rajzol: átlátszó háttérnél a korábbi tartalom ott maradna
            drawHook = g_signal_connect(win, "draw", G_CALLBACK(+[](GtkWidget*, cairo_t* cr, gpointer p) -> gboolean {
                if (static_cast<Impl*>(p)->transparent) {
                    cairo_save(cr);
                    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
                    cairo_paint(cr);
                    cairo_restore(cr);
                }
                return FALSE;
            }), this);
        GtkStyleContext* sc = gtk_widget_get_style_context(win);
        const char* cls = wayland() ? "aq-video" : "aq-video-gl";
        if (on) gtk_style_context_add_class(sc, cls);
        else gtk_style_context_remove_class(sc, cls);
        if (wayland()) {
            gtk_widget_set_app_paintable(win, on);
            if (GdkWindow* gw = gtk_widget_get_window(win); on && gw) gdk_window_set_opaque_region(gw, nullptr);
        }
        const GdkRGBA clear{ 0, 0, 0, 0 }, solid{ 10 / 255.0, 15 / 255.0, 21 / 255.0, 1.0 };
        webkit_web_view_set_background_color(WEBKIT_WEB_VIEW(view), on ? &clear : &solid);
        gtk_widget_queue_draw(win);
    }

    void applyRect() {
        const bool on = rect.shown && film.token() != 0 && rect.w > 0 && rect.h > 0 && (!out || wayland());
        setTransparent(on);
        const int s = gtk_widget_get_scale_factor(win);
#ifdef GDK_WINDOWING_WAYLAND
        if (wayland() && sub) {
            int tx = 0, ty = 0;
            gtk_widget_translate_coordinates(view, win, rect.x, rect.y, &tx, &ty);
            const auto fit = [](int room) { return std::clamp(room, 0, kEdge); };
            const Edges e{ fit(rect.x), fit(rect.y), fit(gtk_widget_get_allocated_width(view) - rect.x - rect.w),
                           fit(gtk_widget_get_allocated_height(view) - rect.y - rect.h) };
            if (on) wl_subsurface_set_position(sub, tx - e.l, ty - e.t);
            {
                std::lock_guard<std::mutex> l(m);
                shown = on;
                if (on) { w = rect.w * s; h = rect.h * s; scale = s; edge = e; }
                wake = true;
            }
            cv.notify_one();
            gtk_widget_queue_draw(win);   // a hely az ablak következő kirajzolásával érvényes
            return;
        }
#endif
        if (area) {
            if (on && !out) {
                gtk_widget_set_size_request(area, rect.w, rect.h);
                gtk_fixed_move(GTK_FIXED(fixed), area, rect.x, rect.y);
            }
            gtk_gl_area_queue_render(GTK_GL_AREA(area));
        }
    }

    bool ensureOutput() {
        if (rc) return true;
#ifdef GDK_WINDOWING_WAYLAND
        if (wayland()) return startSub();
#endif
        return startArea();
    }

    void render(int fbo, int fw, int fh, bool skip) {
        aq_mpv::GlFbo f{ fbo, fw, fh, 0 };
        int flip = 1, block = 0, sk = skip ? 1 : 0;
        aq_mpv::RenderParam p[] = { { aq_mpv::kGlFbo, &f }, { aq_mpv::kFlipY, &flip }, { aq_mpv::kBlockForTargetTime, &block },
                                    { aq_mpv::kSkipRendering, &sk }, { aq_mpv::kInvalid, nullptr } };
        api.render_context_render(rc, p);
    }
    bool createRc(void* (*getProc)(void*, const char*), int displayParam, void* display) {
        aq_mpv::GlInit gl{ getProc, nullptr };
        aq_mpv::RenderParam p[] = { { aq_mpv::kApiType, const_cast<char*>("opengl") }, { aq_mpv::kGlInit, &gl },
                                    { display ? displayParam : aq_mpv::kInvalid, display }, { aq_mpv::kInvalid, nullptr } };
        const int r = api.render_context_create(&rc, film.mpv(), p);
        if (r < 0) { rc = nullptr; std::cerr << "[Videó] A kép nem jeleníthető meg: " << api.error_string(r) << "\n"; }
        return r >= 0;
    }

    // ---- X11 (és minden, ami nem Wayland): GtkGLArea az átlátszó webes nézet alatt
    bool startArea() {
        if (!area) {
            g_object_ref(view);
            gtk_container_remove(GTK_CONTAINER(win), view);
            GtkWidget* overlay = gtk_overlay_new();
            fixed = gtk_fixed_new();
            area = gtk_gl_area_new();
            gtk_gl_area_set_auto_render(GTK_GL_AREA(area), FALSE);
            gtk_widget_set_size_request(area, 16, 16);
            gtk_fixed_put(GTK_FIXED(fixed), area, 0, 0);
            gtk_container_add(GTK_CONTAINER(overlay), fixed);
            gtk_overlay_add_overlay(GTK_OVERLAY(overlay), view);
            gtk_container_add(GTK_CONTAINER(win), overlay);
            g_object_unref(view);
            g_signal_connect(area, "render", G_CALLBACK(+[](GtkGLArea* a, GdkGLContext*, gpointer d) -> gboolean {
                auto* s = static_cast<Impl*>(d);
                GtkWidget* wd = GTK_WIDGET(a);
                const int sc = gtk_widget_get_scale_factor(wd);
                GLint fbo = 0;
                glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
                glClearColor(0, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                if (s->mini && s->miniFbo) {   // a film a kisablakban megy: ide annak a kicsinyített képe kerül
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, s->miniFbo);
                    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(fbo));
                    glDisable(GL_SCISSOR_TEST);
                    glBlitFramebuffer(0, 0, s->miniTw, s->miniTh, 0, 0, gtk_widget_get_allocated_width(wd) * sc, gtk_widget_get_allocated_height(wd) * sc, GL_COLOR_BUFFER_BIT, GL_LINEAR);
                    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
                } else if (s->rc) {
                    const bool frame = s->api.render_context_update(s->rc) & aq_mpv::kUpdateFrame;
                    const gint64 t0 = s->frameAsked.exchange(0);
                    if (s->areaSplit >= 0 && s->areaPages.both()) {   // álló kép: a két lap látszik; a libmpv kockáját elfogyasztjuk
                        if (frame) s->render(fbo, 1, 1, true);
                        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(fbo));
                        s->areaPages.show(s->areaSplit, 0, 0, gtk_widget_get_allocated_width(wd) * sc, gtk_widget_get_allocated_height(wd) * sc);
                        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
                        return TRUE;
                    }
                    s->render(fbo, gtk_widget_get_allocated_width(wd) * sc, gtk_widget_get_allocated_height(wd) * sc, false);
                    if (frame && t0) { glFinish(); s->lead(static_cast<double>(g_get_monotonic_time() - t0) / 1e6); }
                }
                return TRUE;
            }), this);
            gtk_widget_show_all(overlay);
            gtk_widget_grab_focus(view);
        }
        return areaContext();
    }

    /**
     * Itt a kép az ablak rajzolási körére vár, ezért a jelzés után mérhetően később készül el, és a hang megelőzné. A hangot a
     * mért (simított) idővel később adjuk. Waylanden a külön szál a jelzésre azonnal rajzol, ott nincs rá szükség.
     */
    void lead(double sec) {
        late += (std::min(sec, 0.1) - late) * 0.1;
        if (std::abs(late - leadSet) < 0.010) return;
        leadSet = late;
        film.setDrawDelay(leadSet);
    }

    /** A libmpv rajzolókörnyezete a GtkGLArea mostani GL-környezetében. */
    bool areaContext() {
        gtk_gl_area_make_current(GTK_GL_AREA(area));
        if (gtk_gl_area_get_error(GTK_GL_AREA(area))) return false;
        oldCard = epoxy_is_desktop_gl() && epoxy_gl_version() < 30;
        void* dpy = nullptr;
#ifdef GDK_WINDOWING_X11
        if (GDK_IS_X11_DISPLAY(gtk_widget_get_display(win))) dpy = gdk_x11_display_get_xdisplay(gtk_widget_get_display(win));
#endif
        // a GTK X11-en GLX- vagy EGL-környezetet is adhat: a függvényeket ugyanonnan kell kérni
        const bool ok = createRc(+[](void*, const char* n) -> void* {
#ifdef GDK_WINDOWING_X11
            if (glXGetCurrentContext()) return reinterpret_cast<void*>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(n)));
#endif
            return reinterpret_cast<void*>(eglGetProcAddress(n));
        }, aq_mpv::kX11Display, dpy);
        if (ok)
            api.render_context_set_update_callback(rc, [](void* p) {
                gint64 none = 0;
                static_cast<Impl*>(p)->frameAsked.compare_exchange_strong(none, g_get_monotonic_time());
                g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer d) -> gboolean {
                    auto* s = static_cast<Impl*>(d);
                    if (s->mini) s->areaMini(false);
                    else if (s->area) gtk_gl_area_queue_render(GTK_GL_AREA(s->area));
                    return G_SOURCE_REMOVE;
                }, p, nullptr);
            }, this);
        return ok;
    }

#ifdef GDK_WINDOWING_WAYLAND
    // ---- Wayland: képréteg az ablak alatt
    bool startSub() {
        if (th.joinable()) return !rcFailed;
        GdkWindow* gw = gtk_widget_get_window(win);
        if (!gw) return false;
        GdkDisplay* gd = gtk_widget_get_display(win);
        wl_display* wd = gdk_wayland_display_get_wl_display(gd);
        wl_event_queue* queue = wl_display_create_queue(wd);
        auto* wrap = static_cast<wl_display*>(wl_proxy_create_wrapper(wd));
        wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrap), queue);
        wl_registry* reg = wl_display_get_registry(wrap);
        static const wl_registry_listener lis = {
            [](void* d, wl_registry* r, uint32_t name, const char* i, uint32_t) {
                if (!strcmp(i, "wl_subcompositor"))
                    static_cast<Impl*>(d)->subcomp = static_cast<wl_subcompositor*>(wl_registry_bind(r, name, &wl_subcompositor_interface, 1));
            },
            [](void*, wl_registry*, uint32_t) {} };
        wl_registry_add_listener(reg, &lis, this);
        wl_display_roundtrip_queue(wd, queue);
        wl_registry_destroy(reg);
        wl_proxy_wrapper_destroy(wrap);
        if (!subcomp) return false;
        wl_surface* parent = gdk_wayland_window_get_wl_surface(gw);
        wl_compositor* comp = gdk_wayland_display_get_wl_compositor(gd);
        surf = wl_compositor_create_surface(comp);
        sub = wl_subcompositor_get_subsurface(subcomp, surf, parent);
        wl_subsurface_place_below(sub, parent);
        wl_subsurface_set_desync(sub);
        wl_region* none = wl_compositor_create_region(comp);   // az egér mindig a felületé
        wl_surface_set_input_region(surf, none);
        wl_region_destroy(none);
        eglWin = wl_egl_window_create(surf, 16, 16);
        rcReady = rcFailed = quit = false;
        th = std::thread([this, wd] { subThread(wd); });
        std::unique_lock<std::mutex> l(m);
        cv.wait(l, [this] { return rcReady || rcFailed; });
        return !rcFailed;
    }

    /** Waylanden a rajzolószál kockája a kisablakba; ha a fő szál lemarad, a köztes kockák kimaradnak. */
    void showMini() {
        std::vector<uint8_t> f;
        int nw, nh;
        { std::lock_guard<std::mutex> l(m); miniSent = false; f.swap(miniFrame); nw = sentW; nh = sentH; }
        if (mini) mini->frame(f, nw, nh);
    }

    void subThread(wl_display* wd) {
        const auto fail = [this] { { std::lock_guard<std::mutex> l(m); rcFailed = true; } cv.notify_all(); };
        EGLDisplay d = eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_KHR, wd, nullptr);
        if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API)) return fail();
        const EGLint ca[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                              EGL_BLUE_SIZE, 8, EGL_NONE };
        EGLConfig cfgs[64];
        EGLConfig c = nullptr;
        EGLint n = 0;
        eglChooseConfig(d, ca, cfgs, 64, &n);
        for (EGLint i = 0; i < n && !c; ++i) {   // átlátszatlan réteg, 8 bites színekkel
            EGLint a = -1, r = 0;
            eglGetConfigAttrib(d, cfgs[i], EGL_ALPHA_SIZE, &a);
            eglGetConfigAttrib(d, cfgs[i], EGL_RED_SIZE, &r);
            if (a == 0 && r == 8) c = cfgs[i];
        }
        if (!c && n > 0) c = cfgs[0];
        const EGLint xa[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE };
        EGLContext x = c ? eglCreateContext(d, c, EGL_NO_CONTEXT, xa) : EGL_NO_CONTEXT;
        // Régi videókártyán csak a 2.1-es OpenGL megy, a Raspberry Pi-n tudomásunk szerint a 3.1-es; a libmpv-nek és a másolásnak az is elég
        if (c && x == EGL_NO_CONTEXT) x = eglCreateContext(d, c, EGL_NO_CONTEXT, nullptr);
        EGLSurface s = x != EGL_NO_CONTEXT ? eglCreateWindowSurface(d, c, reinterpret_cast<EGLNativeWindowType>(eglWin), nullptr) : EGL_NO_SURFACE;
        if (s == EGL_NO_SURFACE || !eglMakeCurrent(d, s, s, x)) return fail();
        oldCard = epoxy_gl_version() < 30;   // a főszál az rcReady után olvassa
        eglSwapInterval(d, 0);   // rejtett ablaknál se álljon meg a szál; az ütem a libmpv-é
        if (!createRc(+[](void*, const char* p) { return reinterpret_cast<void*>(eglGetProcAddress(p)); }, aq_mpv::kWlDisplay, wd)) return fail();
        api.render_context_set_update_callback(rc, [](void* p) {
            auto* i = static_cast<Impl*>(p);
            { std::lock_guard<std::mutex> l(i->m); i->wake = true; }
            i->cv.notify_all();
        }, this);
        { std::lock_guard<std::mutex> l(m); rcReady = true; }
        cv.notify_all();

        GLuint tex = 0, fbo = 0;
        int cw = 0, ch = 0, aw = 0, ah = 0, bw = 0, bh = 0;
        bool visible = false;
        Edges ae;
        EGLSurface xs = EGL_NO_SURFACE;   // a másik kijelző
        Pages pages;                      // Előtte / Utána
        double splitNow = -1;             // ami most látszik
        unsigned count = 0;
        std::vector<uint8_t> ready, raw;  // a kisablak kockája
        for (;;) {
            int fw, fh, sc, ow, oh, osc, page, mw, mh;
            unsigned seq;
            bool on, ext, held, fresh;
            double line;
            Edges e;
            {
                std::unique_lock<std::mutex> l(m);
                cv.wait(l, [this] { return wake || quit; });
                if (quit) break;
                wake = false;
                fw = w; fh = h; sc = scale; on = shown; e = edge;
                ow = xw; oh = xh; osc = xscale; ext = xwant; held = xhas;
                page = grabPage; seq = grabSeq; line = splitAt;
                mw = miniW; mh = miniH;
                fresh = mw > 0 && std::exchange(miniNew, false);   // amíg nincs mérete, a jel megmarad
            }
            if (ext != (xs != EGL_NO_SURFACE)) {
                if (ext) {
                    xs = eglCreateWindowSurface(d, c, reinterpret_cast<EGLNativeWindowType>(xwin), nullptr);
                    if (xs == EGL_NO_SURFACE) ext = false;
                } else {
                    eglDestroySurface(d, xs);
                    xs = EGL_NO_SURFACE;
                }
                bw = bh = 0;
            }
            if (held && !ext) {   // elengedve (vagy létre sem jött): a főszál megszüntetheti a felületet
                { std::lock_guard<std::mutex> l(m); xhas = xwant = false; }
                cv.notify_all();
            }
            const bool frame = api.render_context_update(rc) & aq_mpv::kUpdateFrame;
            if (page >= 0) {
                const bool can = on && !ext && !mw && fw >= 16 && fh >= 16;
                if (can) {
                    render(static_cast<int>(pages.target(page, fw, fh)), 16, 16, false);   // lásd a grab()-ot
                    render(static_cast<int>(pages.target(page, fw, fh)), fw, fh, false);
                    glFinish();
                    pages.ready[page] = true;
                }
                { std::lock_guard<std::mutex> l(m); if (seq == grabSeq) { grabPage = -1; grabOk = can; } }
                cv.notify_all();
            }
            if (!on) {
                if (frame && !ext && !mw) render(0, 1, 1, true);   // a képkockát elfogyasztjuk, különben a lejátszás várna rá
                if (visible) {
                    visible = false;
                    wl_surface_attach(surf, nullptr, 0, 0);
                    wl_surface_commit(surf);
                    wl_display_flush(wd);
                }
                if (!ext && !mw) continue;
            }
            // a film a másik kijelző vagy a kisablak méretében készül; a főablak akkor átméretezett másolatot kap
            const bool away = ext || mw > 0;
            const int rw = ext ? ow : mw ? mw : fw, rh = ext ? oh : mw ? mh : fh;
            const bool moved = on && (fw != aw || fh != ah || e != ae), extMoved = ext && (ow != bw || oh != bh);
            if (line < 0 || away || !pages.both()) line = -1;
            const bool lined = line != splitNow || (line >= 0 && page >= 0);   // a vonal mozdult, megjelent, eltűnt, vagy új lap készült
            const bool resized = rw != cw || rh != ch;
            // az új kisablak szünetben is kap egy kockát, akkor is, ha a mérete az előzőével azonos
            if (!frame && !resized && !moved && !extMoved && !lined && !fresh && (visible || !on)) continue;
            splitNow = line;
            if (moved) {
                aw = fw; ah = fh; ae = e;
                wl_surface_set_buffer_scale(surf, sc);
                wl_egl_window_resize(eglWin, fw + (e.l + e.r) * sc, fh + (e.t + e.b) * sc, 0, 0);
            }
            if (extMoved) {
                bw = ow; bh = oh;
                wl_surface_set_buffer_scale(xsurf, osc);
                wl_egl_window_resize(xwin, ow, oh, 0, 0);
            }
            if (resized) {
                cw = rw; ch = rh;
                if (!tex) { glGenTextures(1, &tex); glGenFramebuffers(1, &fbo); }
                glBindTexture(GL_TEXTURE_2D, tex);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
            }
            render(static_cast<int>(fbo), rw, rh, false);
            if (mw && !ext) {
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                readPixels(ready, raw, rw, rh);
                bool post;
                {
                    std::lock_guard<std::mutex> l(m);
                    miniFrame.swap(ready);
                    sentW = rw; sentH = rh;
                    post = !std::exchange(miniSent, true);
                }
                if (post) g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer p) -> gboolean { static_cast<Impl*>(p)->showMini(); return G_SOURCE_REMOVE; }, this, nullptr);
                if (!on || (visible && !moved && ++count % 2)) continue;
            }
            if (ext) {
                eglMakeCurrent(d, xs, xs, x);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glDisable(GL_SCISSOR_TEST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
                glBlitFramebuffer(0, 0, rw, rh, 0, 0, ow, oh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                eglSwapBuffers(d, xs);
                eglMakeCurrent(d, s, s, x);
                if (!on || (visible && !moved && ++count % 2)) continue;   // a kis képnek elég minden második kocka
            }
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
            const int x0 = e.l * sc, y0 = e.b * sc;   // az OpenGL alulról számol
            if (line >= 0) pages.show(line, x0, y0, fw, fh);
            else glBlitFramebuffer(0, 0, rw, rh, x0, y0, x0 + fw, y0 + fh, GL_COLOR_BUFFER_BIT, away ? GL_LINEAR : GL_NEAREST);
            eglSwapBuffers(d, s);
            visible = true;
        }
        api.render_context_set_update_callback(rc, nullptr, nullptr);
        api.render_context_free(rc);
        rc = nullptr;
        eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (xs != EGL_NO_SURFACE) eglDestroySurface(d, xs);
        { std::lock_guard<std::mutex> l(m); xhas = false; }
        cv.notify_all();
        eglDestroySurface(d, s);
        eglDestroyContext(d, x);
    }
#endif

    void shutdown() {
        thumbs.reset();
        if (drawHook && G_IS_OBJECT(win)) g_signal_handler_disconnect(win, drawHook);
        drawHook = 0;
        for (guint* t : { &outTimer, &filmTimer, &miniSettle, &miniMove }) if (*t) { g_source_remove(*t); *t = 0; }
        closeOut();
        closeMini();
        if (film.mpv()) api.set_wakeup_callback(film.mpv(), nullptr, nullptr);
#ifdef GDK_WINDOWING_WAYLAND
        if (th.joinable()) {
            { std::lock_guard<std::mutex> l(m); quit = true; }
            cv.notify_all();
            th.join();
        }
        if (eglWin) { wl_egl_window_destroy(eglWin); eglWin = nullptr; }
        if (sub) { wl_subsurface_destroy(sub); sub = nullptr; }
        if (surf) { wl_surface_destroy(surf); surf = nullptr; }
#endif
        if (rc) {
            api.render_context_set_update_callback(rc, nullptr, nullptr);
            if (area && gtk_widget_get_realized(area)) gtk_gl_area_make_current(GTK_GL_AREA(area));
            api.render_context_free(rc);
            rc = nullptr;
        }
        film.shutdown();
        while (g_idle_remove_by_data(this)) {}
    }
};

void chooseGl() {
    const char *wl = g_getenv("WAYLAND_DISPLAY"), *backend = g_getenv("GDK_BACKEND");
    if (g_getenv("GDK_GL") || !wl || !*wl || (backend && !strstr(backend, "wayland"))) return;
    if (!epoxy_has_egl_extension(EGL_NO_DISPLAY, "EGL_EXT_platform_base") || !epoxy_has_egl_extension(EGL_NO_DISPLAY, "EGL_MESA_platform_surfaceless")) return;
    const EGLDisplay d = eglGetPlatformDisplayEXT(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return;
    const auto can = [d](EGLenum api, EGLint bit, const EGLint* attr) {
        const EGLint ca[] = { EGL_SURFACE_TYPE, EGL_DONT_CARE, EGL_RENDERABLE_TYPE, bit, EGL_NONE };
        EGLConfig c = nullptr;
        EGLint n = 0;
        if (!eglBindAPI(api) || !eglChooseConfig(d, ca, &c, 1, &n) || n < 1) return false;
        const EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, attr);
        if (x == EGL_NO_CONTEXT) return false;
        eglDestroyContext(d, x);
        return true;
    };
    const EGLint gl[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE }, es[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    if (!can(EGL_OPENGL_API, EGL_OPENGL_BIT, gl) && can(EGL_OPENGL_ES_API, EGL_OPENGL_ES2_BIT, es)) g_setenv("GDK_GL", "gles", FALSE);
    eglTerminate(d);
    eglReleaseThread();
}

VideoWindow::VideoWindow(GtkWidget* window, GtkWidget* view, std::function<void(const std::string&)> emit) : d_(new Impl) {
    d_->win = window;
    d_->view = view;
    d_->emit = std::move(emit);
    GdkDisplay* dpy = gtk_widget_get_display(window);
    g_signal_connect(dpy, "monitor-added", G_CALLBACK(+[](GdkDisplay*, GdkMonitor*, gpointer p) { static_cast<VideoWindow*>(p)->d_->monitorsChanged(nullptr); }), this);
    g_signal_connect(dpy, "monitor-removed", G_CALLBACK(+[](GdkDisplay*, GdkMonitor* m, gpointer p) { static_cast<VideoWindow*>(p)->d_->monitorsChanged(m); }), this);
    for (const char* n : { "monitors-changed", "size-changed" })   // felbontás vagy nagyítás is
        g_signal_connect(gtk_widget_get_screen(window), n, G_CALLBACK(+[](GdkScreen*, gpointer p) { static_cast<VideoWindow*>(p)->d_->displaysMoved(); }), this);
    g_signal_connect(view, "web-process-terminated", G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason, gpointer p) {
        static_cast<VideoWindow*>(p)->pageLost();
    }), this);
    g_signal_connect(view, "drag-data-received", G_CALLBACK(+[](GtkWidget*, GdkDragContext*, gint, gint, GtkSelectionData* data, guint, guint, gpointer p) {
        static_cast<VideoWindow*>(p)->d_->dragData(data);
    }), this);
    g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent e, gpointer p) {
        if (e == WEBKIT_LOAD_STARTED) static_cast<VideoWindow*>(p)->pageLost();
    }), this);
}

bool VideoWindow::miniPlaying() const { return d_->miniPlays; }
void VideoWindow::onMiniPlaying(std::function<void()> changed) { d_->miniChanged = std::move(changed); }
bool VideoWindow::onOtherScreen() const { return d_->out || d_->mini; }

VideoWindow::~VideoWindow() {
    g_signal_handlers_disconnect_by_data(gtk_widget_get_display(d_->win), this);
    g_signal_handlers_disconnect_by_data(gtk_widget_get_screen(d_->win), this);
    if (d_->view && G_IS_OBJECT(d_->view)) g_signal_handlers_disconnect_by_data(d_->view, this);
    d_->shutdown();
}

void VideoWindow::pageLost() {
    d_->film.abandon();
    d_->rect.shown = false;
    d_->film.mini(false);
    d_->closeOut();
    d_->applyRect();
}

void VideoWindow::windowFullscreen(bool on) {
    d_->emit(std::string("{\"event\":\"window\",\"fullscreen\":") + (on ? "true" : "false") + "}");
}

std::string VideoWindow::call(const std::string& request) {
    json::Value a;
    if (!json::parse(request, a) || a.type != json::Value::Type::Array || a.arr.empty()) return "null";
    const json::Value& r = a.arr[0];
    const std::string op = r.get("op") ? r.get("op")->stringOr("") : "";
    if (op == "init") return d_->info();
    if (op == "open") d_->open(r);
    else if (op == "cmd") {
        d_->film.command(r);
        d_->textTracks();
    } else if (op == "lift") {
        d_->lift = r.get("px") ? std::clamp(r.get("px")->numberOr(0), 0.0, 2000.0) : 0;
        d_->film.setLift(d_->lift, d_->rect.h);
    } else if (op == "compare") d_->film.compare(r.get("on") && r.get("on")->b, r.get("x") ? r.get("x")->numberOr(0.5) : 0.5);
    else if (op == "mini") { d_->miniLook.read(r); d_->updateMini(); }
    else if (op == "subfile") {
        d_->subtitleFile();
        d_->textTracks();
    } else if (op == "audiofile") r.get("clear") && r.get("clear")->b ? d_->film.clearAudioFile() : d_->audioFile();
    else if (op == "copy") d_->copyShot();
    else if (op == "copytext") {   // a lapnak file:// címen nem mindig van vágólapja
        const std::string text = r.get("text") ? r.get("text")->stringOr("") : "";
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text.c_str(), static_cast<gint>(text.size()));
        return text.empty() ? "null" : "{\"ok\":true}";
    } else if (op == "drop") d_->drop();
    else if (op == "lines" && r.get("all") && r.get("all")->b) {
        if (d_->thumbs) d_->thumbs->allLines(d_->film.token(), d_->film.timePos(), [&](const char* k) { return d_->film.prop(k); });
    } else if (op == "lines") {
        const int sid = static_cast<int>(Film::dbl(d_->film.prop("current-tracks/sub/id")));
        if (d_->thumbs && sid > 0 && d_->film.token()) d_->thumbs->lines(d_->film.timePos(), sid, d_->film.prop("current-tracks/sub/external-filename"));
        else d_->emit("{\"event\":\"lines\",\"token\":" + std::to_string(d_->film.token()) + ",\"from\":0,\"to\":0,\"lines\":[]}");
    } else if (op == "preview") { if (d_->thumbs) d_->thumbs->preview(r.get("t") ? r.get("t")->numberOr(0) : 0); }
    else if (op == "learn" || op == "poster") {
        const json::Value* a2 = r.get(op == "learn" ? "paths" : "ids");
        if (d_->thumbs && a2 && a2->type == json::Value::Type::Array)
            for (const auto& x : a2->arr) op == "learn" ? static_cast<void>(d_->thumbs->learn(x.stringOr(""))) : d_->thumbs->poster(x.stringOr(""));
    }
    else if (op == "rect") {
        const auto n = [&](const char* k) {
            const json::Value* v = r.get(k);
            return static_cast<int>(std::lround(std::clamp(v ? v->numberOr(0) : 0.0, -20000.0, 20000.0)));
        };
        const Rect was = d_->rect;
        d_->rect = { n("x"), n("y"), n("w"), n("h"), r.get("shown") && r.get("shown")->b };
        d_->applyRect();
        if (was.w != d_->rect.w || was.h != d_->rect.h) d_->film.pictureMoved();
        d_->film.setLift(d_->lift, d_->rect.h);
    }
    return "null";
}

} // namespace aq_video
