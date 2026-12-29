/**
 * @file video_mini_linux.hpp
 * @brief A videó kisablaka Linuxon: ablak, amely a memóriában kapott képkockát és a közös gombokat rajzolja (video_mini.hpp).
 *
 * Waylanden egy program nem kérheti, hogy az ablaka a többi fölött maradjon, ezért ott az ablak a rendszer X11-kiszolgálóján
 * (XWayland) nyílik; ha az nincs, sima Wayland-ablak, és az onTop() hamis. Csak a fő szál.
 */
#pragma once

#include "video_mini.hpp"

#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <utility>

namespace aq_video {

/**
 * A GTK nem jelzi, ha egy billentyűt nyomva tartanak: újabb lenyomás jön felengedés nélkül. Az ablakon kívül felengedettről nem
 * tudunk, ezért fókuszvesztéskor el kell felejteni (watch), különben a következő leütés ismétlésnek látszana.
 */
class HeldKey {
public:
    /** A lenyomáskor: ismétlés-e. */
    bool press(const GdkEventKey* e) { return std::exchange(code_, static_cast<int>(e->hardware_keycode)) == static_cast<int>(e->hardware_keycode); }
    void release(const GdkEventKey* e) { if (code_ == static_cast<int>(e->hardware_keycode)) code_ = -1; }
    void forget() { code_ = -1; }
    /** A felengedés és a fókuszvesztés figyelése; a HeldKey az ablakkal együtt vagy tovább él. */
    void watch(GtkWidget* window) {
        g_signal_connect(window, "key-release-event", G_CALLBACK(+[](GtkWidget*, GdkEventKey* e, gpointer p) -> gboolean { static_cast<HeldKey*>(p)->release(e); return FALSE; }), this);
        g_signal_connect(window, "focus-out-event", G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer p) -> gboolean { static_cast<HeldKey*>(p)->forget(); return FALSE; }), this);
    }

private:
    int code_ = -1;
};

class MiniWindow {
public:
    struct Host {
        std::function<void(mini::Button)> press;     // megnyomták a gombot (bezáráskor és Escnél is: Back)
        std::function<void(GdkEventKey*, bool repeat)> key;   // más billentyű: a lapé
        std::function<void()> resized;               // más méretű kép kell
    };
    /** owner: az Aqulify ablaka (melyik kijelzőn nyíljon). */
    MiniWindow(GtkWidget* owner, double ratio, mini::Look look, Host host);
    ~MiniWindow();
    MiniWindow(const MiniWindow&) = delete;
    MiniWindow& operator=(const MiniWindow&) = delete;

    bool onTop() const;
    /** Kijelző tűnt el vagy változott a felbontás: az ablak teljesen látható helyre kerül. */
    void displayChanged();
    int pixelWidth() const;
    int pixelHeight() const;
    /** A film egy kockája: BGRX, felülről lefelé; a tartalmát átveszi. */
    void frame(std::vector<uint8_t>& bgrx, int w, int h);
    /** A film oldalaránya, állása (a look.playing, look.done, a lap adatai): rajzolás csak akkor, ha látszik rajta változás. */
    void update(double ratio, const mini::Look& look);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace aq_video
