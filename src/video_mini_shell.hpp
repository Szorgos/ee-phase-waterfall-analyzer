/**
 * @file video_mini_shell.hpp
 * @brief A linuxos kisablak két ablakfajtája: X11 (video_mini_xcb.cpp) és sima Wayland (video_mini_linux.cpp). Csak a kisablak kódja használja.
 */
#pragma once

#include "video_mini.hpp"

#include <gtk/gtk.h>

#include <functional>
#include <memory>

namespace aq_video {

/** Az ablak eseményei; a helyek az ablak saját egységében. A key és a close az ablakot is megszüntetheti. */
struct ShellEvents {
    std::function<void(cairo_t*)> draw;
    std::function<void(double x, double y, guint32 time)> move;   // time: az esemény ideje (ms), nem a feldolgozásé
    std::function<void()> leave;
    std::function<void(double x, double y, double rootX, double rootY, guint32 time)> press;   // bal gomb
    std::function<void(double x, double y)> release;
    std::function<void(GdkEventKey*, bool repeat)> key;   // repeat: a billentyűt nyomva tartják
    std::function<void(const mini::Rect&)> placed;
    std::function<void()> close;
};

struct MiniShell {
    ShellEvents on;
    virtual ~MiniShell() = default;
    virtual bool onTop() const = 0;
    virtual bool knowsPlace() const = 0;     // Waylanden az ablak nem tudja, hol van
    virtual bool rounded() const = 0;
    virtual double unit() const = 0;         // a felület egy egysége az ablak egységében
    virtual int density() const = 0;         // képpont az ablak egy egységében
    virtual std::vector<mini::Rect> areas() const = 0;
    virtual void show(const mini::Rect& r, double ratio) = 0;
    virtual void redraw() = 0;
    virtual void cursor(int edge, bool button) = 0;
    virtual void drag(int edge, double rootX, double rootY, guint32 time) = 0;   // kInside: az egész ablak
    virtual void reshape(const mini::Rect& r, double ratio) = 0;
    /** Változtak a kijelzők: az új egység a régihez képest (1: nem változott). Ahol az ablakot a rendszer helyezi el, nincs teendő. */
    virtual double displayChanged() { return 1; }
};

/** nullptr: nincs elérhető X-kiszolgáló. */
std::unique_ptr<MiniShell> xcbShell(GtkWidget* owner);

} // namespace aq_video
