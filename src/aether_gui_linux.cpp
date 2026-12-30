/**
 * @file aether_gui_linux.cpp
 * @brief Aqulify felület saját ablakban Linuxon (WebKitGTK, a webview/webview 0.12.0 könyvtárral).
 *
 * A felület mappáját (benne gui5/index.html) keresi (sorrendben): $AQULIFY_GUI_DIR, <bináris>/../share/aqulify/gui,
 * ~/.local/share/aqulify/gui, <bináris> mappája. A régi (4.x) felület megszűnt (2026-12-21): a gui5-öt közvetlenül
 * nyitja meg; a gui5 a közös fájlokat (gui_i18n.js stb.) a szülő mappából olvassa. Ha a WebKitGTK ablak nem
 * indul, Chromium alapú böngésző alkalmazásablakában (--app), végső esetben az alapértelmezett böngészőben nyitja
 * meg (xdg-open).
 */
#include "webview/webview.h"

#include <glib-unix.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif

#include <arpa/inet.h>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <spawn.h>
#include <vector>

#include "aq_folder_collect.hpp"
#include "aq_i18n.hpp"
#include "aq_pi_window.hpp"
#include "aq_ui_defaults.hpp"
#include "aq_window_close.hpp"
#include "aq_window_fullscreen.hpp"
#include "bridge_key.hpp"
#include "external_url_allow.hpp"
#include "opened_files.hpp"
#include "video_types.hpp"
#ifdef AQ_HAVE_VIDEO_WINDOW
#include "video_window_linux.hpp"
#endif

extern char** environ;

/**
 * Az ablak alkalmazás-azonosítója: ez alapján keresi meg az asztali környezet a menübejegyzést és benne az ikont.
 * Waylanden az ablakra tett ikont (gtk_window_set_icon_*) a kompozitor nem használja, csak az app_id-hoz tartozó
 * .desktop fájlt: e nélkül a program nevéből lett „aqulify-gui” azonosítóhoz nincs bejegyzés, és pl. a KDE a
 * Wayland általános „W” ikonját mutatja. A név a csomagok (és az install.sh) .desktop fájljáé.
 * A g_set_prgname-et szándékosan nem írjuk át: a WebKitGTK a program nevéből képzett mappában tartja a felület
 * beállításait (localStorage), az átnevezéssel ezek elvesznének.
 */
static constexpr const char* kAppId = "io.github.szorgos.Aqulify";

static void applyWaylandAppId(GtkWidget* widget) {
#if defined(GDK_WINDOWING_WAYLAND) && GTK_CHECK_VERSION(3, 24, 22)
    GdkWindow* gw = gtk_widget_get_window(widget);
    if (gw && GDK_IS_WAYLAND_WINDOW(gw)) gdk_wayland_window_set_application_id(gw, kAppId);
#else
    (void)widget;
#endif
}

/**
 * Ébren tartás (burn-in): a systemd-inhibit alvás-zárat tart, amíg a gyerekfolyamata fut. Csak az alvást tiltja,
 * a kijelző elalhat. A gyerek a `tail --pid=<felület>` : a felület kilépésekor (összeomláskor is) magától leáll,
 * így a zár nem marad meg. posix_spawn (nem fork + exec, ami többszálú GTK-programban nem biztonságos); a saját
 * folyamatcsoportot a spawn állítja be, így a leállítás nem versenyez vele.
 */
static pid_t g_keepAwakePid = -1;
static void setKeepAwakeLinux(bool on) {
    if (on && g_keepAwakePid < 0) {
        const std::string pidArg = "--pid=" + std::to_string(getpid());
        const char* argv[] = { "systemd-inhibit", "--what=sleep", "--who=Aqulify", "--why=Burn-in",
                               "tail", pidArg.c_str(), "-f", "/dev/null", nullptr };
        posix_spawnattr_t attr;
        posix_spawnattr_init(&attr);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attr, 0);
        pid_t pid = -1;
        if (posix_spawnp(&pid, "systemd-inhibit", nullptr, &attr, const_cast<char* const*>(argv), environ) == 0)
            g_keepAwakePid = pid;   // nem systemd-s rendszeren a spawn sikertelen: nincs ébren tartás
        posix_spawnattr_destroy(&attr);
    } else if (!on && g_keepAwakePid > 0) {
        kill(-g_keepAwakePid, SIGTERM);
        waitpid(g_keepAwakePid, nullptr, 0);
        g_keepAwakePid = -1;
    }
}

#ifndef AQULIFY_VERSION
#define AQULIFY_VERSION "0.0.0"
#endif

namespace {

bool fileExists(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string exeDir() {
    char buf[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    std::string p(buf, static_cast<size_t>(n));
    const size_t sl = p.find_last_of('/');
    return sl == std::string::npos ? "." : p.substr(0, sl);
}

std::string findGuiFolder() {
    std::string candidates[5];
    int k = 0;
    if (const char* env = std::getenv("AQULIFY_GUI_DIR"); env && *env) candidates[k++] = env;
    const std::string dir = exeDir();
    candidates[k++] = dir + "/../share/aqulify/gui";
    if (const char* home = std::getenv("HOME"); home && *home) candidates[k++] = std::string(home) + "/.local/share/aqulify/gui";
    candidates[k++] = dir;
    candidates[k++] = dir + "/..";
    for (int i = 0; i < k; ++i)
        if (fileExists(candidates[i] + "/gui5/index.html")) return candidates[i];
    return {};
}

/** Program keresése a PATH-ban. */
bool inPath(const std::string& prog) {
    const char* path = std::getenv("PATH");
    std::string p = path ? path : "/usr/local/bin:/usr/bin:/bin";
    size_t start = 0;
    while (start <= p.size()) {
        const size_t end = p.find(':', start);
        const std::string dir = p.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty() && access((dir + "/" + prog).c_str(), X_OK) == 0) return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
}

/**
 * Tartalék WebKitGTK nélkül: saját alkalmazásablak Chromium alapú böngészővel (--app: nincsenek fülek és
 * címsor); csak ha ilyen nincs telepítve, akkor nyílik meg az alapértelmezett böngészőben (xdg-open).
 */
int openInBrowser(std::string url) {
    // A helyi kulcsot egy indítólap adja tovább (bridge_key.hpp): így nem kerül a parancssorba
    std::string keyErr;
    if (const auto page = ee_analyzer::bridge_key::launchPage(url, keyErr); !page.empty())
        url = "file://" + page.string();
    else
        std::cerr << "[Aqulify] Az indítólap nem írható (" << keyErr << "); a felület így nem tud csatlakozni a motorhoz.\n";
    for (const char* b : { "chromium", "chromium-browser", "google-chrome", "google-chrome-stable",
                           "brave-browser", "microsoft-edge", "vivaldi" }) {
        if (!inPath(b)) continue;
        const std::string cmd = std::string(b) + " --app='" + url + "' --class=Aqulify --window-size=1480,940 >/dev/null 2>&1 &";
        if (std::system(cmd.c_str()) == 0) return 0;
    }
    const std::string cmd = "xdg-open '" + url + "' >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0 ? 0 : 1;
}


/** JS-ből hívható külső link (pl. támogatás): csak engedélyezett https címeket nyit meg a rendszer böngészőjében. */
std::string allowedExternalUrl(const std::string& req) {
    // req: JSON tömb, pl. ["https://revolut.me/gergoqhg6"]
    const size_t a = req.find('"');
    const size_t b = a == std::string::npos ? std::string::npos : req.find('"', a + 1);
    if (b == std::string::npos) return {};
    const std::string url = req.substr(a + 1, b - a - 1);
    return aqulify::isAllowedExternalUrl(url) ? url : std::string{};
}


/** Fut-e már a motor (figyel-e valami a WebSocket-portok valamelyikén a 127.0.0.1-en)? */
bool engineReachable() {
    for (int port : { 47810, 47811, 47812, 47813, 47814, 8080 }) {
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) continue;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(static_cast<uint16_t>(port));
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        const bool ok = connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0;
        close(fd);
        if (ok) return true;
    }
    return false;
}

/**
 * A felület indításakor a motort is elindítja, ha nem fut (pl. közvetlenül a csomag telepítése után,
 * amikor a systemd felhasználói szolgáltatás csak a következő bejelentkezéskor indulna magától).
 */
void ensureEngineRunning() {
    if (engineReachable()) return;
    if (std::system("systemctl --user start aqulify.service >/dev/null 2>&1") != 0) {
        // Nincs systemd felhasználói szolgáltatás: a motor közvetlen indítása a háttérben
        std::string engine = exeDir() + "/aqulify-engine";
        if (access(engine.c_str(), X_OK) != 0) engine = "aqulify-engine";
        const pid_t pid = fork();
        if (pid == 0) {
            setsid();
            if (fork() == 0) {
                execlp(engine.c_str(), engine.c_str(), static_cast<char*>(nullptr));
            }
            _exit(0);
        }
        if (pid > 0) waitpid(pid, nullptr, 0);
    }
    for (int i = 0; i < 30 && !engineReachable(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

/** A GTK címsor (kliensoldali dekoráció) a felület témájának színeit kapja (a felület szól, ha téma vált). */
void applyTitlebar(bool light) {
    static GtkCssProvider* css = nullptr;
    if (!css) {
        css = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
                                                  GTK_STYLE_PROVIDER_PRIORITY_USER);
    }
    const char* bg = light ? "#E9EEF4" : "#0A0F15";
    const char* fg = light ? "#0F172A" : "#E8EEF4";
    const char* line = light ? "#D8E0E9" : "#1F2C3A";
    const char* btn = light ? "#475569" : "#A3B3C2";
    const char* hover = light ? "rgba(0,0,0,0.06)" : "rgba(255,255,255,0.06)";
    const std::string rules =
        std::string("headerbar, .titlebar, .titlebar:backdrop, headerbar:backdrop {") +
        "  background: " + bg + "; background-image: none; color: " + fg + ";" +
        "  border-bottom: 1px solid " + line + "; box-shadow: none; }" +
        "headerbar .title, .titlebar .title { color: " + fg + "; }" +
        "headerbar button, .titlebar button { color: " + btn + "; background: transparent; border: none; box-shadow: none; }" +
        "headerbar button:hover, .titlebar button:hover { background: " + hover + "; color: " + fg + "; }" +
        "decoration { box-shadow: 0 3px 12px rgba(0,0,0," + (light ? "0.18" : "0.5") + "); }";
    gtk_css_provider_load_from_data(css, rules.c_str(), -1, nullptr);
}

/**
 * Bezáráskor a WebKit tartalomfolyamatát (WebKitWebProcess) is leállítjuk. Ha a felület kilépésekor éppen
 * egy hosszabb rajzolást végez, a WebKit 10 másodperc múlva szándékosan összeomlasztaná (g_error, core dump,
 * hibajelentés); így ehelyett azonnal és csendben leáll.
 */
// Ablak bezárása: a bezárás gombra a felület kérdez (háttérbe / bezárás), és az ablak a válaszára zár; ha a felület
// nem jelez, magától zárul, a motor pedig fut tovább (aq_window_close.hpp).
webview::webview* g_wv = nullptr;
aq_window_close::Controller g_winClose;
GtkWindow* g_closeWindow = nullptr;
#ifdef AQ_HAVE_VIDEO_WINDOW
std::unique_ptr<aq_video::VideoWindow> g_video;   // az ablak előtt szűnik meg (onWindowDelete)
#endif

gboolean closeWindowIdle(gpointer window) {
    g_winClose.allow();
    gtk_window_close(GTK_WINDOW(window));
    return G_SOURCE_REMOVE;
}

gboolean closeTimeout(gpointer ticket) {
    if (g_winClose.expired(GPOINTER_TO_INT(ticket)) && g_closeWindow) closeWindowIdle(g_closeWindow);
    return G_SOURCE_REMOVE;
}

void askPage(gpointer window, aq_window_close::Engine engine) {
    g_closeWindow = GTK_WINDOW(window);
    if (g_wv) g_wv->eval(aq_window_close::askScript(engine));
    g_timeout_add(aq_window_close::kAnswerMs, closeTimeout, GINT_TO_POINTER(g_winClose.ticket()));
}

gboolean onWindowDelete(GtkWidget* window, GdkEvent*, gpointer view) {
    using aq_window_close::Engine;
    const auto act = g_winClose.request();
    if (act == aq_window_close::Controller::Action::ask) askPage(window, engineReachable() ? Engine::running : Engine::stopped);
    if (act != aq_window_close::Controller::Action::close) return TRUE;   // a felület válaszáig az ablak nyitva marad
    g_closeWindow = nullptr;
#ifdef AQ_HAVE_VIDEO_WINDOW
    g_video.reset();   // a film és a képréteg az ablak előtt
#endif
#if WEBKIT_CHECK_VERSION(2, 34, 0)
    if (view) webkit_web_view_terminate_web_process(WEBKIT_WEB_VIEW(view));
#else
    (void)view;
#endif
    return FALSE;   // a bezárás folytatódik (az ablak megszűnik, a program kilép)
}

/** SIGTERM (a tálca „Kilépés” pontja is ezt küldi) / SIGINT: a lap ment, és az ablak kérdés nélkül zárul. */
gboolean onQuitSignal(gpointer window) {
    if (g_winClose.exit() == aq_window_close::Controller::Action::ask) askPage(window, aq_window_close::Engine::exiting);
    return G_SOURCE_CONTINUE;   // ismételt jelzés se állítsa le a programot mentés közben
}

/**
 * A kijelző ébren tartása a felület teljes képernyőjén, lejátszás közben: a munkamenet képernyővédő-szolgáltatását
 * (org.freedesktop.ScreenSaver) kéri meg. A kérés a D-Bus-kapcsolathoz kötött, ezért a program kilépésekor
 * (összeomláskor is) magától megszűnik. Ahol nincs ilyen szolgáltatás, a hívásnak nincs hatása.
 */
struct DisplayAwake {
    bool wanted = false;
    bool pending = false;   // az Inhibit válasza még nem jött meg
    bool held = false;
    guint32 cookie = 0;
};
DisplayAwake g_displayAwake;

void syncDisplayAwake();

void onInhibitReply(GObject* bus, GAsyncResult* res, gpointer) {
    GError* err = nullptr;
    GVariant* r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), res, &err);
    g_displayAwake.pending = false;
    if (!r) {
        std::cerr << "[Aqulify] A kijelző nem tartható ébren: " << (err ? err->message : "ismeretlen hiba") << "\n";
        g_clear_error(&err);
        return;   // csak a következő kérésnél próbáljuk újra
    }
    g_variant_get(r, "(u)", &g_displayAwake.cookie);
    g_variant_unref(r);
    g_displayAwake.held = true;
    syncDisplayAwake();   // közben visszavonhatták
}

void syncDisplayAwake() {
    DisplayAwake& d = g_displayAwake;
    if (d.pending || d.wanted == d.held) return;
    static GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) return;
    constexpr const char* name = "org.freedesktop.ScreenSaver";
    constexpr const char* path = "/org/freedesktop/ScreenSaver";
    if (d.wanted) {
        d.pending = true;
        g_dbus_connection_call(bus, name, path, name, "Inhibit", g_variant_new("(ss)", "Aqulify", "Playback"),
                               G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr, onInhibitReply, nullptr);
    } else {
        d.held = false;
        g_dbus_connection_call(bus, name, path, name, "UnInhibit", g_variant_new("(u)", d.cookie), nullptr,
                               G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr, nullptr, nullptr);
    }
}

/**
 * Teljes képernyő: kis kijelző / --kiosk / --fullscreen (aq_pi_window.hpp), az F11, és a felület teljes képernyős
 * nézete (aetherWindowFullscreen). Mind ugyanazon az állapotkezelőn megy át (aq_window_fullscreen.hpp); a tényleges
 * állapotot a window-state-event jelzi. A korábbi helyet, méretet és maximalizáltságot az ablakkezelő állítja vissza.
 */
aq_window_fullscreen::Controller g_fullscreen;
bool g_piFullscreen = false;   // a teljes képernyőt a Pi-terv kapcsolta be (kis kijelző / kioszk), nem a --fullscreen

int64_t nowMs() { return g_get_monotonic_time() / 1000; }

bool g_awakeAsked = false;   // a lap legutóbbi aetherKeepDisplayAwake kérése

void applyFullscreen(GtkWindow* win, const aq_window_fullscreen::Step& s) {
    if (win && s.command == 1) gtk_window_fullscreen(win);
    else if (win && s.command == 0) gtk_window_unfullscreen(win);
    if (s.notifyExit && g_wv) g_wv->eval(aq_window_fullscreen::kExitEventJs);
    g_displayAwake.wanted = g_fullscreen.displayAwake();
#ifdef AQ_HAVE_VIDEO_WINDOW
    if (g_video && g_video->onOtherScreen()) g_displayAwake.wanted = g_awakeAsked || g_video->miniPlaying();   // film a másik kijelzőn vagy a kisablakban
#endif
    syncDisplayAwake();
}

gboolean onWindowState(GtkWidget* win, GdkEventWindowState* ev, gpointer) {
    if (ev->changed_mask & GDK_WINDOW_STATE_FULLSCREEN) {
        const bool full = (ev->new_window_state & GDK_WINDOW_STATE_FULLSCREEN) != 0;
        applyFullscreen(GTK_WINDOW(win), g_fullscreen.windowChanged(full, nowMs()));
#ifdef AQ_HAVE_VIDEO_WINDOW
        if (g_video) g_video->windowFullscreen(full);
#endif
    }
    return FALSE;
}

/** F11: teljes képernyő ki/be (a WebKit nézet előtt kapja meg, így a felület nem nyeli el). Belépéskor a lap is
 *  értesül, így az Analóg nézet megnyitja a teljes képernyős rétegét. */
gboolean onWindowKey(GtkWidget* win, GdkEventKey* ev, gpointer) {
    if (ev->keyval == GDK_KEY_F11) {
        const aq_window_fullscreen::Step s = g_fullscreen.toggle(nowMs());
        applyFullscreen(GTK_WINDOW(win), s);
        if (s.command == 1 && g_wv) g_wv->eval(aq_window_fullscreen::kEnterEventJs);
        return TRUE;
    }
    return FALSE;
}

/** A monitor logikai mérete (pixel, méretezés nélkül), amelyen az ablak nyílik; ismeretlen: 0×0. */
void primaryMonitorSize(int& w, int& h) {
    w = h = 0;
    GdkDisplay* dpy = gdk_display_get_default();
    if (!dpy) return;
    GdkMonitor* mon = gdk_display_get_primary_monitor(dpy);
    if (!mon && gdk_display_get_n_monitors(dpy) > 0) mon = gdk_display_get_monitor(dpy, 0);
    if (!mon) return;
    GdkRectangle r{};
    gdk_monitor_get_geometry(mon, &r);
    w = r.width;
    h = r.height;
}

} // namespace

std::string jsonQuoteLinux(const std::string& s) {
    if (s.empty()) return "null";
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

/** A legutóbb használt filmes mappa (a beállítások mellett); ha nincs vagy nem érhető el: a Videók, végül a saját mappa. */
static std::string videoFolderFile() { return std::string(g_get_user_config_dir()) + "/aqulify/video-folder"; }
static std::string videoFolder() {
    char* text = nullptr;
    std::string dir;
    if (g_file_get_contents(videoFolderFile().c_str(), &text, nullptr, nullptr)) { dir = text; g_free(text); }
    if (!dir.empty() && g_file_test(dir.c_str(), G_FILE_TEST_IS_DIR)) return dir;
    const char* videos = g_get_user_special_dir(G_USER_DIRECTORY_VIDEOS);
    return videos && g_file_test(videos, G_FILE_TEST_IS_DIR) ? videos : g_get_home_dir();
}

std::string pickPathDialogLinux(GtkWindow* parent, bool pickFolder, bool video = false) {
    std::string res;
    aq_i18n::init();   // a felületen közben váltott nyelv is érvényesüljön
    GtkFileChooserNative* dlg = gtk_file_chooser_native_new(
        aq_i18n::tr(pickFolder ? aq_i18n::Msg::linux_pickFolder : aq_i18n::Msg::linux_pickFile),
        parent,
        pickFolder ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER : GTK_FILE_CHOOSER_ACTION_OPEN,
        aq_i18n::tr(aq_i18n::Msg::linux_pickSelect), aq_i18n::tr(aq_i18n::Msg::btn_cancel));
    if (!dlg) return res;
    if (video) {
        GtkFileFilter* f = gtk_file_filter_new();
        gtk_file_filter_set_name(f, "Video");
        gtk_file_filter_add_mime_type(f, "video/*");
        for (const char* e : ee_analyzer::player::kVideoExtensions) gtk_file_filter_add_pattern(f, (std::string("*.") + e).c_str());
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), f);   // a párbeszédé lesz
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), videoFolder().c_str());   // enélkül a „Legutóbbi” nézet nyílna
    }
    while (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        char* fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (!fn) break;
        const std::string chosen = fn;
        g_free(fn);
        if (!pickFolder && g_file_test(chosen.c_str(), G_FILE_TEST_IS_DIR)) {
            // a „Legutóbbi” és a keresés nézetben mappa is kiválasztható: ez a mappa megnyitása, nem fájl
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dlg), chosen.c_str());
            continue;
        }
        res = chosen;
        if (video) {
            char* dir = g_path_get_dirname(chosen.c_str());
            g_file_set_contents(videoFolderFile().c_str(), dir, -1, nullptr);   // ha nem írható, legközelebb a Videók nyílik
            g_free(dir);
        }
        break;
    }
    g_object_unref(dlg);
    return res;
}

/**
 * Mappás import a felület fájl-inputjáról. A WebKitGTK alapértelmezett fájlválasztója csak fájlt tud választani
 * (a `webkitdirectory` attribútumot nem veszi figyelembe, és a kérésben sincs mappa-jelző), ezért a felület a
 * mappás inputra ezt a saját MIME-jelölőt teszi az `accept`-be. Ilyen kérésnél mappaválasztó nyílik, és a
 * mappából összegyűjtött importálható fájlok mennek vissza, mintha kézzel jelölték volna ki őket. Minden más
 * kérést az alapértelmezett kezelő kap.
 */
static constexpr const char* kFolderPickMime = "application/x-aqulify-folder";

static bool fileChooserWantsFolder(WebKitFileChooserRequest* request) {
    const gchar* const* mimes = webkit_file_chooser_request_get_mime_types(request);
    for (; mimes && *mimes; ++mimes)
        if (g_strcmp0(*mimes, kFolderPickMime) == 0) return true;
    return false;
}

static void onFolderChooserResponse(GtkNativeDialog* dlg, gint response, gpointer data) {
    auto* request = static_cast<WebKitFileChooserRequest*>(data);
    bool chosen = false;
    if (response == GTK_RESPONSE_ACCEPT) {
        char* folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
        if (folder) {
            const aq_import::FolderCollectResult found = aq_import::collectImportFiles(folder);
            if (found.truncated)
                std::cerr << "[Aqulify] Mappás import: a(z) " << folder << " mappából csak " << found.files.size()
                          << " fájl került át (a mélység- vagy darabkorlát levágta a listát)\n";
            if (found.files.empty()) {
                std::cerr << "[Aqulify] Mappás import: a(z) " << folder
                          << " mappában nincs importálható fájl (.txt, .csv, .yml, .yaml, .wav, .irs)\n";
            } else {
                std::vector<const gchar*> paths;
                paths.reserve(found.files.size() + 1);
                for (const std::string& p : found.files) paths.push_back(p.c_str());
                paths.push_back(nullptr);
                webkit_file_chooser_request_select_files(request, paths.data());
                chosen = true;
            }
            g_free(folder);
        }
    }
    if (!chosen) webkit_file_chooser_request_cancel(request);
    g_object_unref(request);
    g_object_unref(dlg);
}

static gboolean onRunFileChooser(WebKitWebView*, WebKitFileChooserRequest* request, gpointer parent) {
    if (!fileChooserWantsFolder(request)) return FALSE;   // fájlválasztás: az alapértelmezett párbeszédablak
    aq_i18n::init();   // a felületen közben váltott nyelv is érvényesüljön
    GtkFileChooserNative* dlg = gtk_file_chooser_native_new(
        aq_i18n::tr(aq_i18n::Msg::linux_pickFolder), parent ? GTK_WINDOW(parent) : nullptr, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        aq_i18n::tr(aq_i18n::Msg::linux_pickSelect), aq_i18n::tr(aq_i18n::Msg::btn_cancel));
    if (!dlg) return FALSE;
    gtk_native_dialog_set_modal(GTK_NATIVE_DIALOG(dlg), TRUE);
    g_object_ref(request);   // a válaszig életben tartjuk; a válaszkezelő engedi el
    g_signal_connect(dlg, "response", G_CALLBACK(onFolderChooserResponse), request);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(dlg));
    return TRUE;
}

// ------------------------------------------------------------------ „Megnyitás ezzel”: fájlok a fájlkezelőből
//
// A fájlok az ablakhoz jönnek, és ugyanazon az úton mennek tovább, mint a ráhúzás: a motor filmet csak a helyi kulccsal azonosított
// ablaktól fogad el. Ha már van nyitva ablak, a D-Buson (a felhasználó saját buszán) az kapja meg, és ez a folyamat kilép.
// A lap: window.aqOpenPending() jelzi, hogy van mit átvenni; aqTakeOpenFiles() egyszer adja oda (az alakja: opened_files.hpp).

namespace {

constexpr const char* kOpenName = "io.github.szorgos.Aqulify.Window";
constexpr const char* kOpenPath = "/io/github/szorgos/Aqulify/Window";
constexpr size_t kMaxOpenFiles = 1000;   // ennyi fér a lejátszási sorba

std::vector<std::string> g_openFiles;
bool g_openRefused = false;   // fájlt kértek, de egyiket sem lehet megnyitni: a lap kiírja
GtkWindow* g_openWindow = nullptr;

/** Helyi fájl teljes útvonala, ha a kiterjesztése ismert; bármi más: üres. A fájlt nem nézi meg. */
std::string openablePath(const char* arg) {
    GFile* f = g_file_new_for_commandline_arg(arg);
    char* p = g_file_get_path(f);
    g_object_unref(f);
    std::string path = p ? p : "";
    g_free(p);
    const bool ok = !path.empty() && g_utf8_validate(path.c_str(), static_cast<gssize>(path.size()), nullptr) && ee_analyzer::player::isOpenable(path);
    return ok ? path : std::string();
}

/** Csak a létező fájlok; nem válaszoló hálózati tárolónál sokáig tarthat. */
std::vector<std::string> existing(std::vector<std::string> files) {
    std::erase_if(files, [](const std::string& f) { return !g_file_test(f.c_str(), G_FILE_TEST_IS_REGULAR); });
    if (files.size() > kMaxOpenFiles) files.resize(kMaxOpenFiles);
    return files;
}

/** Az új kérés leváltja a még át nem vettet: mindig az utoljára megnyitott szóljon. */
void setOpenFiles(std::vector<std::string> files) {
    g_openFiles = std::move(files);
    g_openRefused = g_openFiles.empty();
}

std::string takeOpenFiles() {
    const std::string s = "{" + ee_analyzer::player::openedFilesFields(g_openFiles, g_openRefused) + "}";
    g_openFiles.clear();
    g_openRefused = false;
    return s;
}

/** A nyitott ablaknak adja át a fájlokat; false: nincs ilyen (vagy nem válaszolt). */
bool sendToOpenWindow(const std::vector<std::string>& files) {
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) return false;
    const char* token = g_getenv("XDG_ACTIVATION_TOKEN");   // ezzel kerülhet előre a nyitott ablak
    if (!token) token = g_getenv("DESKTOP_STARTUP_ID");
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("as"));
    for (const std::string& f : files) g_variant_builder_add(&b, "s", f.c_str());
    GVariant* r = g_dbus_connection_call_sync(bus, kOpenName, kOpenPath, kOpenName, "OpenFiles", g_variant_new("(ass)", &b, token ? token : ""),
                                              G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr, nullptr);
    gboolean ok = FALSE;
    if (r) { g_variant_get(r, "(b)", &ok); g_variant_unref(r); }
    g_object_unref(bus);
    return ok;
}

void onOpenCall(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* args, GDBusMethodInvocation* call, gpointer) {
    GVariantIter* it = nullptr;
    const char *file = nullptr, *token = nullptr;
    auto* files = new std::vector<std::string>;
    g_variant_get(args, "(as&s)", &it, &token);
    while (g_variant_iter_next(it, "&s", &file))   // a hívóban nem bízunk: ugyanaz az ellenőrzés
        if (const std::string f = openablePath(file); !f.empty() && files->size() < kMaxOpenFiles) files->push_back(f);
    g_variant_iter_free(it);
    if (g_openWindow) {
        if (token && *token) gtk_window_set_startup_id(g_openWindow, token);
        gtk_window_deiconify(g_openWindow);
        gtk_window_present(g_openWindow);
    }
    // a fájlok megnézése külön szálon: egy nem válaszoló hálózati tároló nem akaszthatja meg az ablakot
    std::thread([files] {
        *files = existing(std::move(*files));
        g_idle_add(+[](gpointer p) -> gboolean {
            std::unique_ptr<std::vector<std::string>> f(static_cast<std::vector<std::string>*>(p));
            setOpenFiles(std::move(*f));
            if (g_wv) g_wv->eval("window.aqOpenPending && window.aqOpenPending()");
            return G_SOURCE_REMOVE;
        }, files);
    }).detach();
    g_dbus_method_invocation_return_value(call, g_variant_new("(b)", TRUE));
}

/** Az első ablak veszi fel a nevet; ha az bezárul, a következő indulásé lesz. */
void ownOpenName() {
    static const char kXml[] = "<node><interface name='io.github.szorgos.Aqulify.Window'><method name='OpenFiles'><arg type='as' direction='in'/>"
                               "<arg type='s' direction='in'/><arg type='b' direction='out'/></method></interface></node>";
    static GDBusNodeInfo* info = g_dbus_node_info_new_for_xml(kXml, nullptr);
    static const GDBusInterfaceVTable vt = { onOpenCall, nullptr, nullptr, {} };
    g_bus_own_name(G_BUS_TYPE_SESSION, kOpenName, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                   +[](GDBusConnection* bus, const gchar*, gpointer) { g_dbus_connection_register_object(bus, kOpenPath, info->interfaces[0], &vt, nullptr, nullptr, nullptr); },
                   nullptr, nullptr, nullptr, nullptr);
}

} // namespace

int main(int argc, char** argv) {
    const aq_pi_window::Options winOpts = aq_pi_window::parseOptions(argc, argv, std::getenv("AQULIFY_KIOSK"));
    // Örökölt leírók bezárása: ha egy régebbi motor a saját socketjeivel (47810-es WebSocket-port, mDNS) együtt
    // indította a felületet, a motor újraindítása után a felület tartaná foglalva a portot.
    for (int fd = STDERR_FILENO + 1, maxFd = static_cast<int>(sysconf(_SC_OPEN_MAX)); fd < maxFd && fd < 65536; ++fd)
        close(fd);
    {
        std::vector<std::string> files;
        bool asked = false;
        for (int i = 1; i < argc; ++i) {
            if (argv[i][0] == '-') continue;
            asked = true;
            if (const std::string f = openablePath(argv[i]); !f.empty()) files.push_back(f);
        }
        if (asked) {
            files = existing(std::move(files));
            if (sendToOpenWindow(files)) return 0;
            setOpenFiles(std::move(files));   // még nincs ablak: ez nyílik meg, és a lap indulás után átveszi
        }
    }
    const std::string folder = findGuiFolder();
    if (folder.empty()) {
        aq_i18n::init();
        std::cerr << aq_i18n::tr(aq_i18n::Msg::linux_guiMissing) << "\n";
        return 1;
    }
    char real[PATH_MAX];
    const std::string abs = realpath(folder.c_str(), real) ? std::string(real) : folder;
    // Kis kijelzőn (vagy --kiosk-kal) a felület a Pi-nézettel indul: a query-t közvetlenül a gui5/index.html kapja
    // (a régi felület kivezetése, L2). A monitor méretét csak a GTK indulása után tudjuk; addig az asztali terv él.
    aq_pi_window::Plan plan = aq_pi_window::decide(winOpts, 0, 0);
    std::string url = aq_pi_window::startUrl("file://" + abs + "/gui5/index.html", plan);

    ensureEngineRunning();

    // X11: a WM_CLASS osztálya a .desktop fájl StartupWMClass=Aqulify sorához illeszkedjen (a GTK indítása előtt)
    gdk_set_program_class("Aqulify");
#ifdef AQ_HAVE_VIDEO_WINDOW
    aq_video::chooseGl();
#endif

    try {
        webview::webview w(false, nullptr);
        {
            int monW = 0, monH = 0;
            primaryMonitorSize(monW, monH);
            plan = aq_pi_window::decide(winOpts, monW, monH);
            url = aq_pi_window::startUrl("file://" + abs + "/gui5/index.html", plan);
        }
        w.set_title("Aqulify " AQULIFY_VERSION);   // az ablak címsora a verziószámmal
        w.set_size(plan.defaultW, plan.defaultH, WEBVIEW_HINT_NONE);
        w.set_size(plan.minW, plan.minH, WEBVIEW_HINT_MIN);   // kis kijelzőn 480×320, máshol 1000×640
        if (auto win = w.window(); win.ok()) {
            GtkSettings* settings = gtk_settings_get_default();
            if (settings) {
                g_object_set(settings, "gtk-application-prefer-dark-theme", TRUE, nullptr);
            }
            applyTitlebar(false);   // a felület betöltése után a saját témája szerint (aetherSetTheme)
            // Wayland app_id: ha az ablak már látható, most; ha még nem, a megjelenítésekor
            applyWaylandAppId(GTK_WIDGET(win.value()));
            g_signal_connect(G_OBJECT(win.value()), "realize", G_CALLBACK(+[](GtkWidget* wdg, gpointer) {
                applyWaylandAppId(wdg);
            }), nullptr);
            gtk_window_set_icon_name(GTK_WINDOW(win.value()), "aqulify");
            g_signal_connect(G_OBJECT(win.value()), "window-state-event", G_CALLBACK(onWindowState), nullptr);
            g_signal_connect(G_OBJECT(win.value()), "key-press-event", G_CALLBACK(onWindowKey), nullptr);
            if (plan.fullscreen) {
                g_piFullscreen = plan.piFullscreen;
                applyFullscreen(GTK_WINDOW(win.value()), g_fullscreen.nativeRequest(true, nowMs()));
            } else {
                gtk_window_maximize(GTK_WINDOW(win.value()));
            }
            std::string iconFile = folder + "/../../icons/hicolor/256x256/apps/aqulify.png";
            if (fileExists(iconFile)) {
                gtk_window_set_icon_from_file(GTK_WINDOW(win.value()), iconFile.c_str(), nullptr);
            } else {
                std::string iconLocal = folder + "/../linux/aqulify.png";
                if (fileExists(iconLocal)) gtk_window_set_icon_from_file(GTK_WINDOW(win.value()), iconLocal.c_str(), nullptr);
            }
            auto view = w.browser_controller();
            if (view.ok()) {
                // betöltés előtt is a felület háttérszíne (nincs fehér villanás)
                const GdkRGBA bg{ 10 / 255.0, 15 / 255.0, 21 / 255.0, 1.0 };
                webkit_web_view_set_background_color(WEBKIT_WEB_VIEW(view.value()), &bg);
                // „Mappa hozzáadása”: saját mappaválasztó a jelölt fájl-inputokhoz (lásd onRunFileChooser)
                g_signal_connect(G_OBJECT(view.value()), "run-file-chooser", G_CALLBACK(onRunFileChooser),
                                 win.value());
            }
            g_signal_connect(G_OBJECT(win.value()), "delete-event", G_CALLBACK(onWindowDelete),
                             view.ok() ? view.value() : nullptr);
            g_unix_signal_add(SIGTERM, onQuitSignal, win.value());
            g_unix_signal_add(SIGINT, onQuitSignal, win.value());
        }
        // A felület témája (req: ["light"] vagy ["dark"]): a címsor ugyanazt a színt kapja
        auto winRes = w.window();
        GtkWindow* gtkWin = winRes.ok() ? GTK_WINDOW(winRes.value()) : nullptr;
        g_openWindow = gtkWin;
        w.bind("aqTakeOpenFiles", [](const std::string&) -> std::string { return takeOpenFiles(); });
        ownOpenName();
        w.bind("aetherPickFolder", [gtkWin](const std::string&) -> std::string {
            return jsonQuoteLinux(pickPathDialogLinux(gtkWin, true));
        });
        w.bind("aetherPickAudioFile", [gtkWin](const std::string&) -> std::string {
            return jsonQuoteLinux(pickPathDialogLinux(gtkWin, false));
        });
#ifdef AQ_HAVE_VIDEO_WINDOW
        // Videó az ablakban (video_window_linux.hpp): a lap parancsai, és az események vissza a lapnak
        if (auto view = w.browser_controller(); gtkWin && view.ok()) {
            g_video = std::make_unique<aq_video::VideoWindow>(GTK_WIDGET(gtkWin), GTK_WIDGET(view.value()), [](const std::string& ev) {
                if (g_wv) g_wv->eval("window.aqVideoEvent && window.aqVideoEvent(" + ev + ")");
            });
            g_video->onMiniPlaying([gtkWin] { applyFullscreen(gtkWin, {}); });
            w.bind("aqVideoNative", [](const std::string& req) -> std::string { return g_video ? g_video->call(req) : "null"; });
            w.bind("aetherPickVideoFile", [gtkWin](const std::string&) -> std::string {
                return jsonQuoteLinux(pickPathDialogLinux(gtkWin, false, true));
            });
        }
#endif
        w.bind("aetherSetTheme", [](const std::string& req) -> std::string {
            applyTitlebar(req.find("\"light\"") != std::string::npos);
            return "null";
        });
        w.bind("aetherOpenUrl", [gtkWin](const std::string& req) -> std::string {
            const std::string target = allowedExternalUrl(req);
            if (!target.empty()) {
                GError* err = nullptr;
                gboolean ok = g_app_info_launch_default_for_uri(target.c_str(), nullptr, &err);
                if (!ok) {
                    if (err) { g_error_free(err); err = nullptr; }
                    if (gtkWin && gtk_show_uri_on_window(gtkWin, target.c_str(), GDK_CURRENT_TIME, &err)) {
                        ok = TRUE;
                    } else if (err) {
                        g_error_free(err);
                        err = nullptr;
                    }
                }
                if (!ok) {
                    // Végső tartalék: közvetlen xdg-open a háttérben (a targetben nincsenek vezérlő- vagy idézőjelek)
                    const std::string cmd = "xdg-open '" + target + "' >/dev/null 2>&1 &";
                    if (std::system(cmd.c_str()) != 0) { /* nem sikerült elindítani */ }
                }
            }
            return "null";
        });
        // Burn-in alatt nincs alvás: a systemd-inhibit zárat tart, amíg a gyerekfolyamat (sleep infinity) fut.
        // Nem systemd-s rendszeren a hívás nem tesz semmit (az exec sikertelen).
        w.bind("aetherKeepAwake", [](const std::string& req) -> std::string {
            setKeepAwakeLinux(req.find("true") != std::string::npos);
            return "null";
        });
        // Teljes képernyő a felület kérésére (req: [true] / [false]): csak a Pi-terv teljes képernyőjét kapcsolja
        // (kis kijelző / kioszk): az „Asztali” nézet kiléptet, a Pi-nézet visszatesz. A puszta --fullscreen ablakot és
        // az ablakban indultat nem érinti (aq_pi_window::fullscreenRequest). Az F11 mindig működik.
        w.bind("aetherSetFullscreen", [gtkWin](const std::string& req) -> std::string {
            const int act = aq_pi_window::fullscreenRequest(req, g_piFullscreen);
            if (act >= 0) applyFullscreen(gtkWin, g_fullscreen.nativeRequest(act == 1, nowMs()));
            return "null";
        });
        // A felület teljes képernyős nézete (Analóg nézet stb.; req: [true] / [false]) és alatta, lejátszás közben a
        // kijelző ébren tartása: aq_window_fullscreen.hpp
        w.bind("aetherWindowFullscreen", [gtkWin](const std::string& req) -> std::string {
            const int on = aq_window_fullscreen::parseRequest(req);
            if (gtkWin && on >= 0) applyFullscreen(gtkWin, g_fullscreen.pageRequest(on == 1, nowMs()));
            return "null";
        });
        w.bind("aetherKeepDisplayAwake", [gtkWin](const std::string& req) -> std::string {
            g_awakeAsked = aq_window_fullscreen::parseRequest(req) == 1;
            g_fullscreen.requestDisplayAwake(g_awakeAsked);
            applyFullscreen(gtkWin, {});
            return "null";
        });
        w.init(aq_window_fullscreen::kPageStartJs);
        // Ablak bezárása (lásd onWindowDelete): a felület jelzi, hogy a kérdés látszik; a válasza "tray", "quit" vagy "cancel"
        w.bind("aetherCloseAck", [](const std::string&) -> std::string {
            g_winClose.answered();
            return "null";
        });
        w.bind("aetherCloseWindow", [gtkWin](const std::string& req) -> std::string {
            if (req.find("\"cancel\"") != std::string::npos) {
                g_winClose.answered();
                return "null";
            }
            // "quit": a felület már kérte a motortól a leállást (engine_quit); ha nem volt kapcsolat, a systemd-n át
            if (req.find("\"quit\"") != std::string::npos)
                if (std::system("systemctl --user stop aqulify.service >/dev/null 2>&1") != 0) { /* nem systemd alatt fut */ }
            if (gtkWin) g_idle_add(closeWindowIdle, gtkWin);
            return "null";
        });
        // A felület rendszerszintű alapértékei (Pi-telepítő: /etc/aqulify/ui-defaults.conf, lásd aq_ui_defaults.hpp):
        // a lap betöltése előtt futó szkript adja át (window.__aqDefaults). Hiányzó vagy hibás fájlnál nincs szkript.
        // Próbához az AQULIFY_UI_DEFAULTS környezeti változó adhat meg más fájlt.
        {
            const char* env = std::getenv("AQULIFY_UI_DEFAULTS");
            const std::string js = aq_ui_defaults::initScript(
                aq_ui_defaults::readFile(env && *env ? env : aq_ui_defaults::kDefaultPath));
            if (!js.empty()) w.init(js);
        }
        // A motor a fájlból betöltött felületet csak a közös helyi kulccsal fogadja (bridge_key.hpp)
        {
            std::string err;
            const std::string key = ee_analyzer::bridge_key::ensure(err);
            if (key.empty())
                std::cerr << "[Aqulify] A helyi kulcs nem írható (" << err << "); a felület így nem tud csatlakozni a motorhoz.\n";
            else
                w.init(ee_analyzer::bridge_key::initScript(key));
        }
        g_wv = &w;
        w.navigate(url);
        w.run();
        g_openWindow = nullptr;
#ifdef AQ_HAVE_VIDEO_WINDOW
        g_video.reset();
#endif
        g_wv = nullptr;
        return 0;
    } catch (const std::exception& e) {
        aq_i18n::init();
        std::cerr << aq_i18n::fmt(aq_i18n::Msg::linux_browserFallback, { { "err", e.what() } }) << "\n";
        return openInBrowser(url);
    }
}
