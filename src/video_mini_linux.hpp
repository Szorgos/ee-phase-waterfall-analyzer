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

namespace aq_video {

class MiniWindow {
public:
    struct Host {
        std::function<void(mini::Button)> press;     // megnyomták a gombot (bezáráskor és Escnél is: Back)
        std::function<void(GdkEventKey*)> key;       // más billentyű: a lapé
        std::function<void()> resized;               // más méretű kép kell
    };
    /** owner: az Aqulify ablaka (melyik kijelzőn nyíljon). */
    MiniWindow(GtkWidget* owner, double ratio, mini::Look look, Host host);
    ~MiniWindow();
    MiniWindow(const MiniWindow&) = delete;
    MiniWindow& operator=(const MiniWindow&) = delete;

    bool onTop() const;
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
