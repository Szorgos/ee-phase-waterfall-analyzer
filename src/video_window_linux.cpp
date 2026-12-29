/**
 * @file video_window_linux.cpp
 * @brief Videó az Aqulify linuxos ablakában (lásd video_window_linux.hpp).
 */
#include "video_window_linux.hpp"

// a saját fejlécek előbb: az X11 makrói (Bool, None) az utánuk jövő neveket elrontanák
#include "live_source.hpp"
#include "media_session.hpp"
#include "mini_json.hpp"
#include "mpv_api.hpp"
#include "opened_files.hpp"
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
std::string num(double v) {
    char b[48];
    g_ascii_formatd(b, sizeof b, "%.3f", std::isfinite(v) ? v : 0.0);
    return b;
}
double dbl(const std::string& s) { return s.empty() ? 0.0 : g_ascii_strtod(s.c_str(), nullptr); }

/** A kép legfeljebb ennyivel nagyobb a lyuknál minden oldalon, feketével: átméretezéskor a lyuk egy kockával megelőzheti. */
constexpr int kEdge = 48;
/** A perem oldalanként; a webes nézet szélén túl nem mehet, mert ott már az ablakon kívül látszana. */
struct Edges {
    int l = 0, t = 0, r = 0, b = 0;
    bool operator==(const Edges&) const = default;
};
/** A pillanatkép kérésének jele a libmpv válaszában. */
constexpr uint64_t kShotReply = 7;
constexpr uint64_t kAskReply = 100;
/** A mélysugárzó-csatorna alapállása: nincs a lekeverésben (ahogy a libmpv sem keveri bele). */
constexpr double kLfeOff = -100;

/** Az azonosító nem az útvonal: a lap és a motor csak ezt látja. */
bool isUrl(const std::string& p) { return p.find("://") != std::string::npos; }

struct Rect { int x = 0, y = 0, w = 0, h = 0; bool shown = false; };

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
    bool apiTried = false, apiOk = false, safeMode = false;
    aq_mpv::Handle* mpv = nullptr;
    aq_mpv::RenderContext* rc = nullptr;

    // a mostani tétel (csak a fő szál)
    uint64_t token = 0, stopping = 0;
    std::string path, title;
    std::string decoders;                    // a libmpv dekóderlistája (JSON)
    bool startPaused = false, slowSeek = false;
    gint64 seekAt = 0;
    double lastPos = 0, seekTo = -1;         // az utolsó valódi hely, és a még nem teljesült tekerés célja
    static constexpr gint64 kSlowSeekUs = 1500000;
    bool loaded = false, ended = false, paused = false, wantVideo = true, webSubs = false;
    std::string hwdec;
    bool oldCard = false;                    // a videókártya nem tud OpenGL 3.2-t (kb. 2012 előtti)
    std::unique_ptr<Thumbs> thumbs;          // csak ha van libmpv
    std::filesystem::path shotFile, lastShot; // az éppen mentett és a legutóbb elmentett pillanatkép
    bool shotInPictures = false;
    // a kép másik kijelzőn: saját, teljes képernyős ablak; a főablakban (Waylanden) kis élő kép marad
    GtkWidget* out = nullptr;
    GdkMonitor* outMonitor = nullptr;
    std::string outId, outName;
    int outNumber = 0;                       // a kijelző sorszáma a megnyitáskor (névtelen kijelző kiírásához)
    guint outTimer = 0;
    double centerDb = 0, lfeDb = kLfeOff;    // 5.1-es hang lekeverése
    std::vector<std::string> dragged;        // az ablak fölött húzott film- és hangfájlok
    bool draggedAny = false;                 // húztak-e egyáltalán fájlt
    double stillPos = -1;                    // a hely, amíg nem halad
    gint64 stillSince = 0;
    bool stillAudio = false;
    static constexpr std::array<const char*, 5> kAsk{ "time-pos", "audio-pts", "avsync", "frame-drop-count", "estimated-frame-number" };
    std::array<std::string, 5> answers;
    int asked = 0;                           // ennyi válasz hiányzik még
    bool askAgain = false;
    uint64_t askedFor = 0;
    guint posTimer = 0, loadTimer = 0;

    Rect rect;
    bool transparent = false;
    gulong drawHook = 0;
    std::atomic<gint64> frameAsked{ 0 };     // X11: mikor szólt a lejátszó a mostani kockáért (bármely szálról)
    double late = 0, leadSet = 0;            // X11: ennyi idő alatt készül el egy kocka, és ennyivel adjuk később a hangot
    double userDelay = 0;                    // a hang eltolása, ahogy a felhasználó beállította
    double subPos = 100, lift = 0;   // lift: ennyi képpontot takarnak alul a lap vezérlői
    GtkCssProvider* css = nullptr;

    // X11: GtkGLArea
    GtkWidget *fixed = nullptr, *area = nullptr;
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
    Edges edge;                              // az m alatt, a lap képpontjaiban
    // a másik kijelző képrétege; az m alatt: xwant, xhas, xw, xh, xscale
    wl_surface* xsurf = nullptr;
    wl_subsurface* xsub = nullptr;
    wl_egl_window* xwin = nullptr;
    bool xwant = false, xhas = false;
    int xw = 16, xh = 16, xscale = 1;
#endif

    bool wayland() const {
#ifdef GDK_WINDOWING_WAYLAND
        return GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(win));
#else
        return false;
#endif
    }

    // ------------------------------------------------------------------ libmpv
    std::string prop(const char* name) const {
        if (!mpv) return {};
        char* s = api.get_property_string(mpv, name);
        std::string r = s ? s : "";
        if (s) api.free(s);
        return r;
    }
    void set(const char* name, const std::string& v) { if (mpv) api.set_property_string(mpv, name, v.c_str()); }
    void cmd(std::initializer_list<std::string> args) {
        if (!mpv) return;
        std::vector<const char*> a;
        for (const auto& s : args) a.push_back(s.c_str());
        a.push_back(nullptr);
        api.command_async(mpv, 0, a.data());
    }

    bool ensureApi() {
        if (!apiTried) {
            apiTried = true;
            apiOk = api.load(apiError);
            if (!apiOk) std::cerr << "[Videó] A lejátszókönyvtár nem elérhető: " << apiError << "\n";
        }
        return apiOk;
    }

    bool ensureMpv() {
        if (mpv) return true;
        if (!ensureApi()) return false;
        setlocale(LC_NUMERIC, "C");   // a libmpv megköveteli
        mpv = api.create();
        if (!mpv) return false;
        const auto opt = [&](const char* k, const char* v) { api.set_option_string(mpv, k, v); };
        opt("config", "no");
        opt("load-scripts", "no");
        opt("ytdl", "no");
        opt("terminal", "no");
        opt("input-default-bindings", "no");
        opt("osc", "no");
        opt("osd-level", "0");
        opt("access-references", "no");         // a film nem nyithat meg más fájlokat
        opt("vo", "libmpv");
        opt("framedrop", "decoder+vo");         // ha a gép nem bírja, a kép ritkul, de a hangtól nem marad le
        opt("video-timing-offset", "0");        // a képkocka a kitűzött időben jön, nem 50 ms-mal előbb
        opt("hwdec", safeMode ? "no" : "auto-safe");
        opt("ao", "pipewire");
        opt("audio-client-name", ee_analyzer::livesrc::kOwnVideoName);   // erről ismeri fel a motor a saját videót
        opt("audio-channels", "stereo");        // a DSP-lánc kétcsatornás
        opt("audio-format", "float");           // egész mintás 5.1-nél a lekeverés különben már a lánc előtt levágna 1,0-nál
        opt("keep-open", "yes");                // a végén az utolsó kocka marad; a sor léptetése a motoré
        opt("sub-auto", "fuzzy");               // felirat a film mellől
        // tekerés és folytatás után az épp látszó felirat is kell: a sora a hely előtt kezdődött
        opt("demuxer-mkv-subtitle-preroll", "yes");
        opt("demuxer-mkv-subtitle-preroll-secs", "8");
        opt("load-unsafe-playlists", "no");
        opt("network-timeout", "20");
        for (const char* ca : { "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/certs/ca-certificates.crt", "/etc/ssl/cert.pem" })
            if (g_file_test(ca, G_FILE_TEST_EXISTS)) { opt("tls-ca-file", ca); opt("tls-verify", "yes"); break; }
        // a szöveges felirat, ha a libmpv rajzolja (másik kijelzőn): ugyanolyan sötét dobozban, mint a lapon
        opt("sub-border-style", "background-box");
        opt("sub-back-color", "#DB0C0B0A");
        opt("force-window", "no");
        if (api.initialize(mpv) < 0) {
            api.terminate_destroy(mpv);
            mpv = nullptr;
            return false;
        }
        api.hook_add(mpv, 0, "on_preloaded", 0);
        api.observe_property(mpv, 1, "pause", aq_mpv::kFlag);
        api.observe_property(mpv, 2, "eof-reached", aq_mpv::kFlag);
        api.observe_property(mpv, 3, "sub-text", aq_mpv::kString);
        api.observe_property(mpv, 4, "hwdec-current", aq_mpv::kString);
        api.observe_property(mpv, 5, "current-tracks/sub/id", aq_mpv::kString);
        api.observe_property(mpv, 6, "current-tracks/audio/id", aq_mpv::kString);
        api.observe_property(mpv, 7, "audio-params/channels", aq_mpv::kString);
        api.set_wakeup_callback(mpv, [](void* p) {
            g_idle_add(+[](gpointer d) -> gboolean { static_cast<Impl*>(d)->drain(); return G_SOURCE_REMOVE; }, p);
        }, this);
        return true;
    }

    void event(uint64_t t, const std::string& body) { emit("{\"token\":" + std::to_string(t) + "," + body + "}"); }
    /**
     * Mire vár a kép: "audio" (a hosszú lánc még nem szól; a hang helye a kép mögött van), "cache" (hálózat vagy lassú
     * lemez), "" ha halad vagy kStillMs-nál rövidebb ideje áll.
     */
    std::string waiting(double pos, const std::string& audioPts) {
        constexpr int kStillMs = 500;
        const gint64 now = g_get_monotonic_time();
        if (paused || ended || std::abs(pos - stillPos) > 0.02) { stillPos = pos; stillSince = now; stillAudio = false; return {}; }
        if (!audioPts.empty() && dbl(audioPts) < pos - 0.1) stillAudio = true;   // a szakasz végéig ez az ok, a hang beértekor is
        if (now - stillSince < kStillMs * 1000) return {};
        return stillAudio ? "audio" : "cache";
    }

    /**
     * A hely és a mérések jelentése. A lekérdezés nem vár: X11-en ez a szál rajzol is, és a várakozó lekérdezés a libmpv-vel
     * egymásra várva néha több képkockát késleltetett. A válaszok a drain()-be érkeznek, az utolsónál megy ki az esemény.
     */
    void position() {
        if (token == 0 || !loaded) return;
        if (asked > 0) { askAgain = true; return; }   // egy kérés már úton van: utána a legfrissebb állapot is kimegy
        askAgain = false;
        askedFor = token;
        for (size_t i = 0; i < kAsk.size(); ++i)
            if (api.get_property_async(mpv, kAskReply + i, kAsk[i], aq_mpv::kString) >= 0) ++asked;
    }
    void answer(const aq_mpv::Event& e) {
        const size_t i = static_cast<size_t>(e.userdata - kAskReply);
        const auto* p = static_cast<aq_mpv::EventProperty*>(e.data);
        answers[i] = e.error >= 0 && p && p->format == aq_mpv::kString && p->data ? *static_cast<char**>(p->data) : "";
        if (--asked > 0) return;
        if (askAgain || token != askedFor) { position(); return; }   // közben változott valami (szünet, másik film)
        if (token == 0 || !loaded) return;
        const double pos = dbl(answers[0]);
        if (seekTo < 0 || std::abs(pos - seekTo) < 30) { lastPos = pos; seekTo = -1; }   // a kért helytől messze: a tekerés nem sikerült
        event(token, "\"event\":\"position\",\"position\":" + num(pos) + ",\"wait\":\"" + waiting(pos, answers[1]) + "\",\"playing\":" +
                         (!paused && !ended ? "true" : "false") + ",\"avsyncMs\":" + num(1000 * dbl(answers[2])) +
                         ",\"dropped\":" + std::to_string(static_cast<int>(dbl(answers[3]))) +
                         ",\"frame\":" + std::to_string(static_cast<long long>(dbl(answers[4]))));
    }

    /**
     * A „vége” jöhet attól is, hogy a meghajtó vagy a hálózat film közben eltűnt: a libmpv az olvasási hibát is a fájl
     * végének veszi. Ha a film vége még messze van, megnézzük, olvasható-e a fájl vége; ha igen (csonka fájl), az tényleg a vége.
     */
    bool lostSource() {
        const double d = dbl(prop("duration"));
        if (d <= 0 || lastPos > d - std::max(10.0, d * 0.02)) return false;
        if (isUrl(path)) return true;
        std::ifstream f(path, std::ios::binary);
        char c;
        return !f || !f.seekg(-1, std::ios::end) || !f.get(c);
    }

    /** Van-e a libmpv-ben dekóder a kodekhez (a lista a program futása alatt nem változik). */
    bool decodable(const std::string& codec) {
        if (decoders.empty()) decoders = prop("decoder-list");
        return codec.empty() || decoders.empty() || decoders.find("\"codec\":\"" + codec + "\"") != std::string::npos;
    }

    /**
     * A fájl megnyílt, de a libmpv még nem választott sávot, és ránk vár ("on_preloaded" horog): mielőtt bármi megszólalna,
     * megnézzük, van-e dekóder a képhez. Ha egy hangsávhoz nincs, az nem lehet a választott, amíg van másik lejátszható; ha
     * egyik sem az, a film hang nélkül megy, és a lap ezt kimondja.
     */
    void onOpened() {
        if (token == 0) return;
        std::string missing;
        bool picture = false, allAudio = true;
        int sound = 0;
        bool soundDefault = false;
        double load = 0;   // a legnagyobb képsáv képpontja másodpercenként
        for (int i = 0, n = static_cast<int>(dbl(prop("track-list/count"))); i < n; ++i) {
            const std::string t = "track-list/" + std::to_string(i) + "/", type = prop((t + "type").c_str()), codec = prop((t + "codec").c_str());
            const bool ok = decodable(codec);
            if (type == "video" && prop((t + "albumart").c_str()) != "yes") {
                if (ok) {
                    picture = true;
                    load = std::max(load, dbl(prop((t + "demux-w").c_str())) * dbl(prop((t + "demux-h").c_str())) * dbl(prop((t + "demux-fps").c_str())));
                }
                else if (missing.empty()) missing = codec;
            } else if (type == "audio") {
                if (!ok) { allAudio = false; continue; }
                const bool def = prop((t + "default").c_str()) == "yes";
                if (sound == 0 || (def && !soundDefault)) { sound = static_cast<int>(dbl(prop((t + "id").c_str()))); soundDefault = def; }
            }
        }
        if (!picture && !missing.empty()) { noPicture(missing); return; }
        // Régi kártya: 1080p-nél a dekódere kb. 56 képet bír (i5-520M, mérve), a processzor ennek többszörösét. Efölött a kép
        // lemaradna a hangtól. Itt dől el, a dekóder indulása előtt: film közben a váltás elnémítaná a hangot.
        if (oldCard && !safeMode) set("hwdec", load > 1920.0 * 1088 * 40 ? "no" : "auto-safe");
        if (!allAudio && sound && prop("aid") == "auto") set("aid", std::to_string(sound));   // különben a libmpv választ
    }

    /** Nincs mit mutatni: a film megáll, mielőtt a hangja elindulna. */
    void noPicture(const std::string& missing) {
        const uint64_t t = token;
        token = 0;
        cmd({ "stop" });
        idle();
        closeOutLater();
        event(t, missing.empty() ? "\"event\":\"error\",\"code\":\"not_media\""
                                 : "\"event\":\"error\",\"code\":\"no_decoder\",\"codec\":" + q(missing));
    }

    void drain() {
        while (mpv) {
            const aq_mpv::Event* e = api.wait_event(mpv, 0);
            if (e->id == aq_mpv::kNone) return;
            if (e->id == aq_mpv::kPropertyChange) onProperty(*static_cast<aq_mpv::EventProperty*>(e->data));
            else if (e->id == aq_mpv::kHook) {
                const uint64_t id = static_cast<aq_mpv::EventHook*>(e->data)->id;   // az esemény a következő hívásig érvényes
                onOpened();
                api.hook_continue(mpv, id);
            }
            else if (e->id == aq_mpv::kPlaybackRestart) onRestart();
            else if (e->id == aq_mpv::kGetPropertyReply && e->userdata >= kAskReply && e->userdata < kAskReply + kAsk.size()) answer(*e);
            else if (e->id == aq_mpv::kCommandReply && e->userdata == kShotReply) shotDone(e->error >= 0);
            else if (e->id == aq_mpv::kEndFile) onEnd(*static_cast<aq_mpv::EventEndFile*>(e->data));
        }
    }

    void onProperty(const aq_mpv::EventProperty& p) {
        const std::string name = p.name;
        const bool flag = p.format == aq_mpv::kFlag && p.data && *static_cast<int*>(p.data);
        const std::string text = p.format == aq_mpv::kString && p.data ? *static_cast<char**>(p.data) : "";
        if (name == "pause") {
            paused = flag;
            position();
        } else if (name == "eof-reached") {
            if (flag && token && loaded && !ended && lostSource()) {
                const uint64_t t = token;
                token = 0;
                cmd({ "stop" });
                idle();
                closeOutLater();
                event(t, "\"event\":\"error\",\"code\":\"read\",\"position\":" + num(lastPos));
            } else if (flag && token && loaded && !ended) {
                ended = true;
                event(token, "\"event\":\"ended\"");
            } else if (!flag && ended) {   // visszatekerés a végéről
                ended = false;
                set("pause", "no");
                position();
            }
        } else if (name == "sub-text") {
            if (token) event(token, "\"event\":\"subtitle\",\"text\":" + q(webSubs ? text : ""));
        } else if (name == "audio-params/channels") {
            applyMix();
        } else if (name == "hwdec-current") {
            if (text != hwdec) { hwdec = text; if (loaded) sendLoaded(); }
        } else if (name == "current-tracks/sub/id" || name == "current-tracks/audio/id") {
            if (!loaded) return;
            chooseSubRenderer();
            sendLoaded();   // a felület a tényleges sávot mutatja
        }
    }

    /** A sima szöveges feliratot a lap rajzolja (a gombok fölé tud csúszni); a formázottat és a képest a libmpv a képre. */
    void chooseSubRenderer() {
        const std::string c = prop("current-tracks/sub/codec");
        webSubs = !out && (c == "subrip" || c == "webvtt" || c == "mov_text" || c == "text");   // a másik kijelzőn nincs lap
        set("sub-visibility", webSubs ? "no" : "yes");
        if (token) event(token, "\"event\":\"subtitle\",\"text\":" + q(webSubs ? prop("sub-text") : ""));
    }

    void onRestart() {
        if (token == 0) return;
        if (seekAt && g_get_monotonic_time() - seekAt > kSlowSeekUs) slowSeek = true;
        seekAt = 0;
        if (loaded) { position(); return; }
        if (!prop("video-params/w").empty()) { finishLoad(); return; }
        // még nincs kép: vagy rögtön jön, vagy nincs hozzá dekóder
        if (!loadTimer)
            loadTimer = g_timeout_add(400, +[](gpointer d) -> gboolean {
                auto* s = static_cast<Impl*>(d);
                s->loadTimer = 0;
                if (s->token && !s->loaded) s->finishLoad();
                return G_SOURCE_REMOVE;
            }, this);
    }

    void finishLoad() {
        const int n = static_cast<int>(dbl(prop("track-list/count")));
        std::string missing;
        bool picture = false;
        for (int i = 0; i < n; ++i) {
            const std::string t = "track-list/" + std::to_string(i) + "/";
            if (prop((t + "type").c_str()) != "video" || prop((t + "albumart").c_str()) == "yes") continue;
            if (prop((t + "selected").c_str()) == "yes") picture = true;
            else if (missing.empty()) missing = prop((t + "codec").c_str());
        }
        if (!picture) {   // a libmpv ilyenkor csak a hangot játszaná, hiba nélkül
            noPicture(missing);
            return;
        }
        loaded = true;
        if (!startPaused) set("pause", "no");
        chooseSubRenderer();
        sendLoaded();
        position();
    }

    /**
     * A film H.264-es, a processzor dekódolja, és a rendszer lejátszókönyvtára csak a szűkített, egyetlen magot használó
     * dekódert ismeri. Nagyobb felbontásnál ez a szűk keresztmetszet akkor is, ha a gép bírná (mérve: 24–35 kép/mp, a teljes
     * készlettel ugyanott 134–196).
     */
    bool slowH264() {
        if (!(hwdec.empty() || hwdec == "no") || prop("current-tracks/video/codec") != "h264") return false;
        if (decoders.empty()) decoders = prop("decoder-list");
        json::Value v;
        if (!json::parse(decoders, v) || v.type != json::Value::Type::Array) return false;
        bool narrow = false;
        for (const auto& d : v.arr) {
            const std::string codec = d.get("codec") ? d.get("codec")->stringOr("") : "", driver = d.get("driver") ? d.get("driver")->stringOr("") : "";
            if (codec != "h264") continue;
            if (driver == "h264") return false;   // a teljes, többszálú dekóder is megvan
            if (driver == "libopenh264") narrow = true;
        }
        return narrow;
    }

    void sendLoaded() {
        std::string s = "\"event\":\"loaded\",\"duration\":" + num(dbl(prop("duration"))) + ",\"width\":" +
                        std::to_string(static_cast<int>(dbl(prop("width")))) + ",\"height\":" + std::to_string(static_cast<int>(dbl(prop("height")))) +
                        ",\"fps\":" + num(dbl(prop("container-fps"))) + ",\"vcodec\":" + q(prop("current-tracks/video/codec")) +
                        ",\"acodec\":" + q(prop("current-tracks/audio/codec")) + ",\"hdr\":" +
                        (prop("video-params/gamma") == "pq" || prop("video-params/gamma") == "hlg" ? "true" : "false") + ",\"hwdec\":" +
                        q(hwdec == "no" ? "" : hwdec) + (slowH264() ? ",\"slowDecoder\":true" : "") + ",\"container\":" + q(prop("file-format")) + ",\"bytes\":" +
                        std::to_string(static_cast<long long>(dbl(prop("file-size")))) + ",\"aid\":" + std::to_string(static_cast<int>(dbl(prop("current-tracks/audio/id")))) +
                        ",\"sid\":" + std::to_string(static_cast<int>(dbl(prop("current-tracks/sub/id")))) + ",\"tracks\":[";
        const int n = std::min(64, static_cast<int>(dbl(prop("track-list/count"))));
        bool first = true;
        for (int i = 0; i < n; ++i) {
            const std::string t = "track-list/" + std::to_string(i) + "/";
            const auto get = [&](const char* k) { return prop((t + k).c_str()); };
            if (get("albumart") == "yes") continue;
            s += (first ? "{" : ",{") + std::string("\"id\":") + std::to_string(static_cast<int>(dbl(get("id")))) + ",\"kind\":" + q(get("type")) +
                 ",\"lang\":" + q(get("lang")) + ",\"title\":" + q(get("title")) + ",\"codec\":" + q(get("codec")) + ",\"channels\":" +
                 std::to_string(static_cast<int>(dbl(get("demux-channel-count")))) + (decodable(get("codec")) ? "}" : ",\"playable\":false}");
            first = false;
        }
        s += "],\"chapters\":[";
        const int c = std::min(500, static_cast<int>(dbl(prop("chapters"))));
        for (int i = 0; i < c; ++i) {
            const std::string t = "chapter-list/" + std::to_string(i) + "/";
            s += (i ? ",{" : "{") + std::string("\"t\":") + num(dbl(prop((t + "time").c_str()))) + ",\"title\":" + q(prop((t + "title").c_str())) + "}";
        }
        event(token, s + "]");
    }

    void onEnd(const aq_mpv::EventEndFile& e) {
        if (stopping) {
            const uint64_t t = stopping;
            stopping = 0;
            idle();
            event(t, "\"event\":\"stopped\"");
            return;
        }
        if (token == 0 || e.reason != aq_mpv::kError) return;   // egy új megnyitás váltotta le
        std::error_code ec;
        const bool there = std::filesystem::is_regular_file(path, ec);
        const char* code = !there ? "not_found" : e.error == aq_mpv::kUnknownFormat || e.error == aq_mpv::kNothingToPlay ? "not_media" : "failed";
        if (isUrl(path)) code = "network";
        const uint64_t t = token;
        token = 0;
        idle();
        closeOutLater();
        event(t, std::string("\"event\":\"error\",\"code\":\"") + code + "\"");
    }

    /** Nincs betöltött film: a mérés és az összeomlás-jel is megszűnik. */
    void idle() {
        loaded = ended = false;
        if (posTimer) { g_source_remove(posTimer); posTimer = 0; }
        if (loadTimer) { g_source_remove(loadTimer); loadTimer = 0; }
        if (thumbs) thumbs->film(0, "");
        std::error_code ec;
        std::filesystem::remove(crashMark(), ec);
    }

    // ------------------------------------------------------------------ parancsok a laptól
    static std::string track(const json::Value* v) {
        const double d = v ? v->numberOr(0) : 0;
        return d < 0 ? "no" : d < 1 ? "auto" : std::to_string(static_cast<int>(d));
    }

    void open(const json::Value& r) {
        const auto str = [&](const char* k) { const json::Value* v = r.get(k); return v ? v->stringOr("") : std::string(); };
        const auto t = static_cast<uint64_t>(r.get("token") ? r.get("token")->numberOr(0) : 0);
        if (t == 0) return;
        if (!ensureMpv() || !ensureOutput()) {
            event(t, "\"event\":\"error\",\"code\":\"no_player\"");
            return;
        }
        path = str("path");
        const bool url = isUrl(path);
        if (url ? !ee_analyzer::player::isVideoUrl(path) : path.empty() || path[0] != '/') {   // mást a motor sem küld
            event(t, "\"event\":\"error\",\"code\":\"not_found\"");
            return;
        }
        // hálózati film csak a hálózatról hivatkozhat tovább (pl. élő adás darabjai); helyi film semmire
        set("access-references", url ? "yes" : "no");
        set("demuxer-lavf-o", url ? "protocol_whitelist=%30%http,https,tcp,tls,crypto,data" : "");
        set("stream-lavf-o", url ? "protocol_whitelist=%30%http,https,tcp,tls,crypto,data" : "");
        token = t;
        stopping = 0;
        title = url ? "video" : std::filesystem::path(path).stem().string();
        loaded = ended = false;
        stillPos = -1;
        if (thumbs) thumbs->film(isUrl(path) ? 0 : t, path);
        subPos = 100;
        hwdec.clear();
        centerDb = 0;
        lfeDb = kLfeOff;
        // az előző film beállításai nem öröklődnek
        for (const auto& [k, v] : { std::pair{ "speed", "1" }, { "sub-delay", "0" }, { "sub-pos", "100" }, { "sub-scale", "1" },
                                    { "panscan", "0" }, { "keepaspect", "yes" }, { "video-rotate", "0" }, { "vf", "" }, { "af", "" } })
            set(k, v);
        userDelay = 0;
        set("audio-delay", num(leadSet));
        set("audio-device", "pipewire/" + str("device"));
        set("aid", track(r.get("aid")));
        set("sid", track(r.get("sid")));
        set("start", num(r.get("start") ? r.get("start")->numberOr(0) : 0));
        slowSeek = false;
        seekTo = -1;
        lastPos = r.get("start") ? r.get("start")->numberOr(0) : 0;
        seekAt = 0;
        startPaused = r.get("paused") && r.get("paused")->b;
        set("pause", "yes");   // állva töltődik be: a hang nem indulhat el kép nélkül (onOpened, finishLoad)
        setScreen(str("screen"));
        std::ofstream(crashMark()) << "1";
        cmd({ "loadfile", path, "replace" });
        if (!posTimer)
            posTimer = g_timeout_add(250, +[](gpointer d) -> gboolean { static_cast<Impl*>(d)->position(); return G_SOURCE_CONTINUE; }, this);
        applyRect();
    }

    void stop(uint64_t t) {
        if (token == 0 || t != token) {   // nincs betöltve (pl. hibás volt): azonnal áll
            if (t && t != stopping) event(t, "\"event\":\"stopped\"");
            return;
        }
        stopping = token;
        token = 0;
        cmd({ "stop" });   // a visszajelzés a libmpv END_FILE eseményénél megy ki
        closeOutLater();
        applyRect();
    }

    void command(const json::Value& r) {
        const auto t = static_cast<uint64_t>(r.get("token") ? r.get("token")->numberOr(0) : 0);
        const std::string a = r.get("action") ? r.get("action")->stringOr("") : "";
        const json::Value* v = r.get("value");
        const json::Value* at = r.get("position");
        if (a == "stop") return stop(t);
        if (t == 0 || t != token) return;
        if (!loaded && (a == "play" || a == "pause")) startPaused = a == "pause";   // betöltés közben érkezett
        if (!loaded && a == "play") return;
        if (a == "play") {
            if (at) cmd({ "seek", num(at->numberOr(0)), "absolute+exact" });
            set("pause", "no");
        } else if (a == "pause") {
            set("pause", "yes");
        } else if (a == "seek") {
            if (at) {
                // pontos tekerés; ha ennél a filmnél egyszer már lassú volt (nagy kulcskocka-köz, gyenge gép), a legközelebbi
                // kulcskockáig, mert az azonnali
                cmd({ "seek", num(at->numberOr(0)), slowSeek ? "absolute+keyframes" : "absolute+exact" });
                seekAt = g_get_monotonic_time();
                lastPos = seekTo = at->numberOr(0);
            }
        } else if (a == "step") {
            cmd({ v && v->numberOr(1) < 0 ? "frame-back-step" : "frame-step" });
        } else if (a == "snapshot") {
            snapshot();
        } else if (a == "set" && v) {
            setKey(r.get("key") ? r.get("key")->stringOr("") : "", *v);
        }
    }

    void setKey(const std::string& k, const json::Value& v) {
        const double d = v.numberOr(0);
        if (k == "aid") set("aid", track(&v));
        else if (k == "sid") set("sid", track(&v));
        else if (k == "chapter") set("chapter", std::to_string(static_cast<int>(d)));
        else if (k == "speed") set("speed", num(d));
        else if (k == "audioDelayMs") { userDelay = d / 1000; set("audio-delay", num(userDelay + leadSet)); }
        else if (k == "subDelayMs") set("sub-delay", num(d / 1000));
        else if (k == "subPos") { subPos = d; applySubPos(); }
        else if (k == "subScale") set("sub-scale", num(d));
        else if (k == "rotate") set("video-rotate", std::to_string(static_cast<int>(d)));
        else if (k == "mirror") set("vf", v.b ? "hflip" : "");
        else if (k == "aspect") {
            set("keepaspect", v.str == "stretch" ? "no" : "yes");
            set("panscan", v.str == "fill" ? "1" : "0");
        }
        else if (k == "screen") setScreen(v.str);
        else if (k == "centerDb" || k == "lfeDb") { (k == "lfeDb" ? lfeDb : centerDb) = d; applyMix(); }
        // "fullscreen" a lapé
    }

    /**
     * Beszéd (középcsatorna) és mélysugárzó-csatorna a sztereó lekeverésben. Alapállásban nincs szűrő, a lekeverés a
     * libmpv-é, bitre ugyanaz, mint nélküle. A szűrő lebegőpontos: emelésnél sem vág a DSP-lánc előtt.
     * A mélysugárzó-csatorna 0 dB-en a mozis szinten szól (+10 dB), a két csatornára felezve.
     */
    void applyMix() {
        const std::string lay = prop("audio-params/channels");
        const bool lfe = lfeDb > kLfeOff;
        if ((centerDb == 0 && !lfe) || (lay != "5.1" && lay != "5.1(side)" && lay != "7.1")) {
            if (!prop("af").empty()) set("af", "");
            return;
        }
        const std::string g = num(std::pow(10.0, centerDb / 20)), k = lfe ? "+" + num(0.5 * std::pow(10.0, (lfeDb + 10) / 20)) + "*c3" : "";
        set("af", "lavfi=[aformat=sample_fmts=fltp,pan=" + lay + "|c0=c0" + k + "|c1=c1" + k + "|c2=" + g + "*c2|c3=c3|c4=c4|c5=c5" + (lay == "7.1" ? "|c6=c6|c7=c7" : "") + "]");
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
        if (mpv) chooseSubRenderer();
        applySubPos();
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
            const guint u = gdk_keyval_to_unicode(e->keyval);
            const char* n = e->keyval == GDK_KEY_Escape ? "Escape" : e->keyval == GDK_KEY_Left ? "ArrowLeft" : e->keyval == GDK_KEY_Right ? "ArrowRight"
                          : e->keyval == GDK_KEY_Up ? "ArrowUp" : e->keyval == GDK_KEY_Down ? "ArrowDown" : nullptr;
            const std::string c(1, static_cast<char>(u < 0x7F ? u : 0));
            if (n || c[0] >= ' ') static_cast<Impl*>(p)->emit("{\"event\":\"key\",\"key\":" + q(n ? n : c) + "}");
            return TRUE;
        }), this);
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
        if (!out || outTimer) return;
        outTimer = g_timeout_add(2500, +[](gpointer p) -> gboolean {
            auto* s = static_cast<Impl*>(p);
            s->outTimer = 0;
            if (s->token == 0) { s->closeOut(); s->applyRect(); s->screenEvent(); }
            return G_SOURCE_REMOVE;
        }, this);
    }

    /** Változott a kijelzők listája; ha az tűnt el, amelyiken a film megy, a kép visszajön, és a lejátszás megáll. */
    void monitorsChanged(GdkMonitor* removed) {
        if (removed && removed == outMonitor) {
            const std::string name = outName;
            set("pause", "yes");
            closeOut();
            chooseSubRenderer();
            applySubPos();
            applyRect();
            screenEvent();
            emit("{\"event\":\"screen_lost\",\"number\":" + std::to_string(outNumber) + ",\"name\":" + q(name) + "}");
        }
        emit("{\"event\":\"screens\"}");
    }

    /** X11: a rajzoló elem átköltöztetése. Az új ablakban új GL-környezet jön létre, ezért a kép rövid időre megszakad. */
    void moveArea(bool outside) {
        if (!area) return;
        const std::string vid = prop("vid");
        set("vid", "no");
        if (rc) {
            gtk_gl_area_make_current(GTK_GL_AREA(area));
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
        set("vid", vid.empty() || vid == "no" ? "auto" : vid);
    }

    /** A libmpv által rajzolt felirat (ASS, PGS) is a gombok fölé kerül, amíg azok látszanak. */
    void applySubPos() {
        const double up = !out && rect.h > 0 ? 100.0 * lift / rect.h : 0;
        set("sub-pos", num(std::max(0.0, subPos - up)));
    }

    /** Külső feliratfájl: a választó a natívé, a lap az útvonalat nem kapja meg. */
    void subtitleFile() {
        if (token == 0 || !loaded) return;
        GtkFileChooserNative* n = gtk_file_chooser_native_new(nullptr, GTK_WINDOW(win), GTK_FILE_CHOOSER_ACTION_OPEN, nullptr, nullptr);
        GtkFileFilter* flt = gtk_file_filter_new();
        gtk_file_filter_set_name(flt, "SRT, ASS, VTT, SUB, SUP");
        for (const char* e : { "srt", "ass", "ssa", "vtt", "sub", "sup" }) {
            gtk_file_filter_add_pattern(flt, (std::string("*.") + e).c_str());
            gtk_file_filter_add_pattern(flt, (std::string("*.") + static_cast<char>(e[0] - 32) + static_cast<char>(e[1] - 32) + static_cast<char>(e[2] - 32)).c_str());
        }
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(n), flt);
        if (const std::string dir = std::filesystem::path(path).parent_path().string(); !dir.empty())
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(n), dir.c_str());
        const uint64_t t = token;
        if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(n)) == GTK_RESPONSE_ACCEPT && t == token) {   // közben válthatott a film
            if (char* file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(n))) {
                const char* a[] = { "sub-add", file, "select", nullptr };
                const bool ok = api.command(mpv, a) >= 0;
                event(t, std::string("\"event\":\"subfile\",\"ok\":") + (ok ? "true" : "false"));
                g_free(file);
            }
        }
        g_object_unref(n);
    }

    void snapshot() {
        const char* pics = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
        const std::filesystem::path dir = pics && *pics ? pics : g_get_home_dir();
        const int sec = static_cast<int>(dbl(prop("time-pos")));
        char when[32];
        std::snprintf(when, sizeof when, " %d-%02d-%02d", sec / 3600, sec / 60 % 60, sec % 60);
        std::error_code ec;
        std::filesystem::path& f = shotFile;
        shotInPictures = pics && *pics;
        for (int i = 1; i < 1000; ++i) {   // meglévő fájlt nem írunk felül
            f = dir / (title + when + (i > 1 ? " (" + std::to_string(i) + ")" : "") + ".png");
            if (!std::filesystem::exists(f, ec)) break;
        }
        const std::string file = f.string();
        const char* a[] = { "screenshot-to-file", file.c_str(), "video", nullptr };
        if (!mpv || api.command_async(mpv, kShotReply, a) < 0) shotDone(false);   // a mentés nem tartja fel az ablakot
    }
    void shotDone(bool ok) {
        std::error_code ec;
        ok = ok && std::filesystem::exists(shotFile, ec);
        event(token, std::string("\"event\":\"snapshot\",\"ok\":") + (ok ? "true" : "false") + ",\"where\":" + (shotInPictures ? "\"pictures\"" : "\"home\""));
        if (ok) { lastShot = shotFile; if (thumbs) thumbs->shot(lastShot.string()); }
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
        std::string s = std::string("{\"ready\":") + (ok ? "true" : "false") + ",\"mpv\":\"\",\"decoders\":[";
        if (ok) {
            if (mpv == nullptr) {
                safeMode = std::filesystem::exists(crashMark());
                if (safeMode) std::cerr << "[Videó] A felület a legutóbb videó közben állt le: most gyorsítás nélkül indul.\n";
            }
            // a dekóderek listája: csak a felhasználónak fontos kodekek
            if (ensureMpv()) {
                if (!thumbs) thumbs = std::make_unique<Thumbs>(api, emit);
                const std::string list = prop("decoder-list");
                bool first = true;
                for (const char* c : { "h264", "hevc", "av1", "vp9", "vp8", "mpeg2video", "mpeg4", "vvc", "aac", "ac3", "eac3", "dts", "truehd", "opus", "flac" })
                    if (list.find(std::string("\"codec\":\"") + c + "\"") != std::string::npos) { s += (first ? "\"" : ",\"") + std::string(c) + "\""; first = false; }
            }
        }
        s += "],\"screens\":[";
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
        const bool on = rect.shown && token != 0 && rect.w > 0 && rect.h > 0 && (!out || wayland());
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
        const int r = api.render_context_create(&rc, mpv, p);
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
                if (s->rc) {
                    const bool frame = s->api.render_context_update(s->rc) & aq_mpv::kUpdateFrame;
                    const gint64 t0 = s->frameAsked.exchange(0);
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
        cmd({ "set", "audio-delay", num(userDelay + leadSet) });
    }

    /** A libmpv rajzolókörnyezete a GtkGLArea mostani GL-környezetében. */
    bool areaContext() {
        gtk_gl_area_make_current(GTK_GL_AREA(area));
        if (gtk_gl_area_get_error(GTK_GL_AREA(area))) return false;
        oldCard = epoxy_is_desktop_gl() && epoxy_gl_version() < 32;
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
                    if (s->area) gtk_gl_area_queue_render(GTK_GL_AREA(s->area));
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
        // régi videókártya (kb. 2012 előtt): csak a 2.1-es OpenGL megy; a libmpv-nek és a másolásnak az is elég
        if (c && x == EGL_NO_CONTEXT) {
            x = eglCreateContext(d, c, EGL_NO_CONTEXT, nullptr);
            oldCard = true;   // a főszál az rcReady után olvassa
        }
        EGLSurface s = x != EGL_NO_CONTEXT ? eglCreateWindowSurface(d, c, reinterpret_cast<EGLNativeWindowType>(eglWin), nullptr) : EGL_NO_SURFACE;
        if (s == EGL_NO_SURFACE || !eglMakeCurrent(d, s, s, x)) return fail();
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
        unsigned count = 0;
        for (;;) {
            int fw, fh, sc, ow, oh, osc;
            bool on, ext, held;
            Edges e;
            {
                std::unique_lock<std::mutex> l(m);
                cv.wait(l, [this] { return wake || quit; });
                if (quit) break;
                wake = false;
                fw = w; fh = h; sc = scale; on = shown; e = edge;
                ow = xw; oh = xh; osc = xscale; ext = xwant; held = xhas;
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
            if (!on) {
                if (frame && !ext) render(0, 1, 1, true);   // a képkockát elfogyasztjuk, különben a lejátszás várna rá
                if (visible) {
                    visible = false;
                    wl_surface_attach(surf, nullptr, 0, 0);
                    wl_surface_commit(surf);
                    wl_display_flush(wd);
                }
                if (!ext) continue;
            }
            // a film a nagyobbik, másik kijelző méretében készül; a főablak akkor kicsinyített másolatot kap
            const int rw = ext ? ow : fw, rh = ext ? oh : fh;
            const bool moved = on && (fw != aw || fh != ah || e != ae), extMoved = ext && (ow != bw || oh != bh);
            const bool resized = rw != cw || rh != ch;
            if (!frame && !resized && !moved && !extMoved && (visible || !on)) continue;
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
            glBlitFramebuffer(0, 0, rw, rh, x0, y0, x0 + fw, y0 + fh, GL_COLOR_BUFFER_BIT, ext ? GL_LINEAR : GL_NEAREST);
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
        if (outTimer) { g_source_remove(outTimer); outTimer = 0; }
        closeOut();
        if (mpv) api.set_wakeup_callback(mpv, nullptr, nullptr);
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
        idle();
        if (mpv) { api.terminate_destroy(mpv); mpv = nullptr; }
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

bool VideoWindow::onOtherScreen() const { return d_->out != nullptr; }

VideoWindow::~VideoWindow() {
    g_signal_handlers_disconnect_by_data(gtk_widget_get_display(d_->win), this);
    if (d_->view && G_IS_OBJECT(d_->view)) g_signal_handlers_disconnect_by_data(d_->view, this);
    d_->shutdown();
}

void VideoWindow::pageLost() {
    if (d_->token || d_->stopping) {
        d_->token = d_->stopping = 0;
        d_->cmd({ "stop" });
        d_->idle();
    }
    d_->rect.shown = false;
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
    else if (op == "cmd") d_->command(r);
    else if (op == "lift") {
        d_->lift = r.get("px") ? std::clamp(r.get("px")->numberOr(0), 0.0, 2000.0) : 0;
        d_->applySubPos();
    } else if (op == "subfile") d_->subtitleFile();
    else if (op == "copy") d_->copyShot();
    else if (op == "copytext") {   // a lapnak file:// címen nem mindig van vágólapja
        const std::string text = r.get("text") ? r.get("text")->stringOr("") : "";
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text.c_str(), static_cast<gint>(text.size()));
        return text.empty() ? "null" : "{\"ok\":true}";
    } else if (op == "drop") d_->drop();
    else if (op == "lines") {
        const std::string e = d_->prop("current-tracks/sub/external-filename");
        const int sid = static_cast<int>(dbl(d_->prop("current-tracks/sub/id")));
        if (d_->thumbs && sid > 0 && d_->token) d_->thumbs->lines(dbl(d_->prop("time-pos")), sid, e);
        else d_->emit("{\"event\":\"lines\",\"token\":" + std::to_string(d_->token) + ",\"from\":0,\"to\":0,\"lines\":[]}");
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
        d_->rect = { n("x"), n("y"), n("w"), n("h"), r.get("shown") && r.get("shown")->b };
        d_->applyRect();
        d_->applySubPos();
    }
    return "null";
}

} // namespace aq_video
