#pragma once
/**
 * @file video_window_linux.hpp
 * @brief Videó az Aqulify linuxos ablakában: a libmpv képe a webes felület ALATT, a felület egy átlátszó lyukán át.
 *
 * - Wayland: külön képréteg (wl_subsurface) az ablak alatt, saját rajzolószállal; a felület megakadása a képet nem érinti.
 * - Máshol (X11): GtkGLArea az átlátszó webes nézet alatt. Az ablak ehhez csak az első videónál alakul át.
 * - A lap (gui5) mondja meg, hol van a kép helye ("rect"); a motorral a lap beszél, ez az osztály csak a lapnak jelent.
 * - Ha a lap újratöltődik vagy összeomlik, a film magától leáll: a motor a megszűnt kapcsolatot leállásnak veszi.
 *
 * Minden hívás a GTK fő szálán jön. Naplóba útvonal nem kerül.
 */
#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <string>

namespace aq_video {

/**
 * A GTK indulása előtt hívandó. A GTK 3 legalább OpenGL 3.2-t kér; ha a videókártya csak OpenGL ES-t tud hozzá (kb. 2012 előtti
 * gépek), a webes nézet gyorsítás nélkül indulna, és azon az átlátszó lyukon át a film nem látszana. Ilyenkor (és csak ilyenkor,
 * Waylanden) a GTK-t OpenGL ES-re állítja. A felhasználó saját GDK_GL beállítását nem írja felül.
 */
void chooseGl();

class VideoWindow {
public:
    /** emit: egy JSON-objektum a lapnak (window.aqVideoEvent), a fő szálon hívódik. */
    VideoWindow(GtkWidget* window, GtkWidget* view, std::function<void(const std::string& json)> emit);
    ~VideoWindow();
    VideoWindow(const VideoWindow&) = delete;
    VideoWindow& operator=(const VideoWindow&) = delete;

    /** A lap hívása (a híd JSON-tömbje, egy objektummal: {"op": …}); a válasz JSON ("init": a képességek, különben null). */
    std::string call(const std::string& request);
    /** Az ablak tényleges teljes képernyős állapota. */
    void windowFullscreen(bool on);
    /** Másik kijelzőn megy-e a kép (ilyenkor lejátszás közben az sem sötétülhet el). */
    bool onOtherScreen() const;
    /** A film a kisablakban megy: a kijelző maradjon ébren. A changed a fő szálon szól, ha ez változik. */
    bool miniPlaying() const;
    void onMiniPlaying(std::function<void()> changed);
    /** A lap megszűnt vagy újratöltődik: a film leáll, a kép eltűnik. */
    void pageLost();

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace aq_video
