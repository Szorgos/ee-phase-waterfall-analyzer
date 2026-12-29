/**
 * @file video_mini_linux.cpp
 * @brief A videó kisablaka Linuxon: a működése, és a sima Wayland-ablak (lásd video_mini_linux.hpp).
 */
#include "video_mini_linux.hpp"
#include "video_mini_shell.hpp"

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace aq_video {

namespace {
constexpr guint kHideMs = 2500;          // ennyi mozdulatlanság után tűnnek el a gombok
constexpr guint32 kFirstTouchMs = 40;   // érintésnél az odaérés és a koppintás egyszerre jön: az első csak a gombokat hozza elő

std::filesystem::path placeFile() { return std::filesystem::path(g_get_user_config_dir()) / "aqulify" / "video-mini.json"; }

mini::Mask textMask(const std::string& s, int px) {
    PangoContext* c = pango_font_map_create_context(pango_cairo_font_map_get_default());
    PangoLayout* l = pango_layout_new(c);
    PangoFontDescription* f = pango_font_description_from_string("Inter, Noto Sans, sans-serif");
    pango_font_description_set_weight(f, PANGO_WEIGHT_SEMIBOLD);
    pango_font_description_set_absolute_size(f, px * PANGO_SCALE);
    pango_layout_set_font_description(l, f);
    pango_layout_set_text(l, s.c_str(), static_cast<int>(s.size()));
    mini::Mask m;
    pango_layout_get_pixel_size(l, &m.w, &m.h);
    if (m.w > 0 && m.h > 0 && m.w < 4096 && m.h < 1024) {
        cairo_surface_t* i = cairo_image_surface_create(CAIRO_FORMAT_A8, m.w, m.h);
        cairo_t* cr = cairo_create(i);
        pango_cairo_show_layout(cr, l);
        cairo_destroy(cr);
        cairo_surface_flush(i);
        const int stride = cairo_image_surface_get_stride(i);
        if (const unsigned char* p = cairo_image_surface_get_data(i))
            for (int y = 0; y < m.h; ++y) m.a.insert(m.a.end(), p + y * stride, p + y * stride + m.w);
        cairo_surface_destroy(i);
    }
    pango_font_description_free(f);
    g_object_unref(l);
    g_object_unref(c);
    return m;
}

/** Az Aqulify kijelzőjének sorszáma. */
size_t areaOf(GtkWidget* owner) {
    size_t here = 0;
    GdkDisplay* dpy = gtk_widget_get_display(owner);
    if (GdkWindow* w = gtk_widget_get_window(owner))
        for (int i = 0, n = gdk_display_get_n_monitors(dpy); i < n; ++i)
            if (gdk_display_get_monitor(dpy, i) == gdk_display_get_monitor_at_window(dpy, w)) here = static_cast<size_t>(i);
    return here;
}

/** Ha nincs X-kiszolgáló: sima ablak, amelyet a többi eltakarhat, és a helyét nem mi választjuk. */
struct GtkShell final : MiniShell {
    GtkWidget* win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    bool alpha = false;
    HeldKey held;

    GtkShell() {
        gtk_window_set_title(GTK_WINDOW(win), "Aqulify");
        gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
        gtk_widget_set_app_paintable(win, TRUE);
        GdkScreen* s = gtk_widget_get_screen(win);
        if (GdkVisual* v = gdk_screen_get_rgba_visual(s); v && gdk_screen_is_composited(s)) { gtk_widget_set_visual(win, v); alpha = true; }
        gtk_widget_add_events(win, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
        connect("draw", G_CALLBACK(+[](GtkWidget*, cairo_t* cr, gpointer p) -> gboolean { self(p)->on.draw(cr); return TRUE; }));
        connect("configure-event", G_CALLBACK(+[](GtkWidget*, GdkEventConfigure* e, gpointer p) -> gboolean { self(p)->on.placed({ 0, 0, e->width, e->height }); return FALSE; }));
        connect("motion-notify-event", G_CALLBACK(+[](GtkWidget*, GdkEventMotion* e, gpointer p) -> gboolean { self(p)->on.move(e->x, e->y, e->time); return TRUE; }));
        connect("enter-notify-event", G_CALLBACK(+[](GtkWidget*, GdkEventCrossing* e, gpointer p) -> gboolean { self(p)->on.move(e->x, e->y, e->time); return FALSE; }));
        connect("leave-notify-event", G_CALLBACK(+[](GtkWidget*, GdkEventCrossing* e, gpointer p) -> gboolean { if (e->mode == GDK_CROSSING_NORMAL) self(p)->on.leave(); return FALSE; }));
        connect("button-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* e, gpointer p) -> gboolean {
            if (e->button == 1 && e->type == GDK_BUTTON_PRESS) self(p)->on.press(e->x, e->y, e->x_root, e->y_root, e->time);
            return TRUE;
        }));
        connect("button-release-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* e, gpointer p) -> gboolean { const auto f = self(p)->on.release; if (e->button == 1) f(e->x, e->y); return TRUE; }));
        connect("key-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventKey* e, gpointer p) -> gboolean { const auto f = self(p)->on.key; f(e, self(p)->held.press(e)); return TRUE; }));
        held.watch(win);
        connect("delete-event", G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer p) -> gboolean { const auto f = self(p)->on.close; f(); return TRUE; }));
    }
    ~GtkShell() override {
        g_signal_handlers_disconnect_by_data(win, this);
        g_signal_handlers_disconnect_by_data(win, &held);
        gtk_widget_hide(win);   // a saját eseménykezelőjéből is zárhatjuk: a megszüntetés azután jön
        g_idle_add(+[](gpointer w) -> gboolean { gtk_widget_destroy(GTK_WIDGET(w)); return G_SOURCE_REMOVE; }, win);
    }
    static GtkShell* self(gpointer p) { return static_cast<GtkShell*>(p); }
    void connect(const char* n, GCallback f) { g_signal_connect(win, n, f, this); }

    bool onTop() const override { return false; }
    bool knowsPlace() const override { return false; }
    bool rounded() const override { return alpha; }
    double unit() const override { return 1; }
    int density() const override { return std::max(1, gtk_widget_get_scale_factor(win)); }
    std::vector<mini::Rect> areas() const override {
        std::vector<mini::Rect> v;
        GdkDisplay* d = gtk_widget_get_display(win);
        for (int i = 0, n = gdk_display_get_n_monitors(d); i < n; ++i) {
            GdkRectangle g{};
            gdk_monitor_get_workarea(gdk_display_get_monitor(d, i), &g);
            v.push_back({ g.x, g.y, g.width, g.height });
        }
        return v;
    }
    void hints(double ratio) {
        GdkGeometry g{};
        g.min_width = static_cast<int>(std::lround(ratio >= 1 ? mini::kMinSide : mini::kMinSide * ratio));
        g.min_height = static_cast<int>(std::lround(ratio >= 1 ? mini::kMinSide / ratio : mini::kMinSide));
        gtk_window_set_geometry_hints(GTK_WINDOW(win), nullptr, &g, GDK_HINT_MIN_SIZE);
    }
    void show(const mini::Rect& r, double ratio) override {
        hints(ratio);
        gtk_window_set_default_size(GTK_WINDOW(win), r.w, r.h);
        gtk_widget_show(win);
    }
    void redraw() override { gtk_widget_queue_draw(win); }
    void cursor(int edge, bool button) override {
        const char* n = button ? "pointer" : edge == (mini::kLeft | mini::kTop) || edge == (mini::kRight | mini::kBottom) ? "nwse-resize"
                      : edge == (mini::kRight | mini::kTop) || edge == (mini::kLeft | mini::kBottom) ? "nesw-resize"
                      : edge == mini::kLeft || edge == mini::kRight ? "ew-resize" : edge == mini::kTop || edge == mini::kBottom ? "ns-resize" : "default";
        GdkCursor* c = gdk_cursor_new_from_name(gtk_widget_get_display(win), n);
        if (GdkWindow* w = gtk_widget_get_window(win)) gdk_window_set_cursor(w, c);
        if (c) g_object_unref(c);
    }
    void drag(int edge, double rootX, double rootY, guint32 time) override {
        static const std::pair<int, GdkWindowEdge> kEdges[] = {
            { mini::kLeft, GDK_WINDOW_EDGE_WEST }, { mini::kRight, GDK_WINDOW_EDGE_EAST }, { mini::kTop, GDK_WINDOW_EDGE_NORTH }, { mini::kBottom, GDK_WINDOW_EDGE_SOUTH },
            { mini::kLeft | mini::kTop, GDK_WINDOW_EDGE_NORTH_WEST }, { mini::kRight | mini::kTop, GDK_WINDOW_EDGE_NORTH_EAST },
            { mini::kLeft | mini::kBottom, GDK_WINDOW_EDGE_SOUTH_WEST }, { mini::kRight | mini::kBottom, GDK_WINDOW_EDGE_SOUTH_EAST } };
        const int x = static_cast<int>(rootX), y = static_cast<int>(rootY);
        for (const auto& [e, w] : kEdges)
            if (e == edge) { gtk_window_begin_resize_drag(GTK_WINDOW(win), w, 1, x, y, time); return; }
        gtk_window_begin_move_drag(GTK_WINDOW(win), 1, x, y, time);
    }
    void reshape(const mini::Rect& r, double ratio) override {
        hints(ratio);
        gtk_window_resize(GTK_WINDOW(win), r.w, r.h);
    }
};
} // namespace

struct MiniWindow::Impl {
    Host host;
    std::unique_ptr<MiniShell> shell;
    mini::Look look;
    double ratio = 16.0 / 9;
    mini::Rect at;                    // a hely és a méret az ablak egységében
    bool shown = false, sized = false;
    // A választott méret a felület egységében. Nagyításváltáskor az ablakkezelő maga is átméretezheti az ablakot, ezért nem a mostani
    // méretet szorozzuk, hanem ebből számolunk; csak a felhasználó méretezése (sizing) írja át.
    double side = 0;
    bool sizing = false;
    guint32 shownAt = 0;              // annak az eseménynek az ideje, amelyik előhozta a gombokat
    guint hide = 0;
    mini::Button down = mini::Button::Nothing;
    std::vector<uint8_t> film, over;  // a képkocka; a gombok rétege
    int fw = 0, fh = 0, ow = 0, oh = 0;

    int pixels(int v) const { return v * shell->density(); }
    double scale() const { return shell->unit() * shell->density(); }   // képpont a felület egy egységére

    void show(bool on) {
        if (hide) { g_source_remove(hide); hide = 0; }
        if (on)
            hide = g_timeout_add(kHideMs, +[](gpointer p) -> gboolean {
                auto* s = static_cast<Impl*>(p);
                s->hide = 0;
                s->show(s->look.hover != mini::Button::Nothing);   // amíg az egér egy gombon áll, marad
                return G_SOURCE_REMOVE;
            }, this);
        if (on == shown) return;
        shown = on;
        if (!on) look.hover = mini::Button::Nothing;
        redrawOver();
    }
    void redrawOver() { over.clear(); shell->redraw(); }

    mini::Button hit(double x, double y) const { const int s = shell->density(); return mini::hit(mini::layout(pixels(at.w), pixels(at.h), scale()), x * s, y * s); }

    void moved(double x, double y, guint32 time) {
        sizing = false;   // méretezés közben az egér az ablakkezelőé
        if (!shown) shownAt = time;
        const mini::Button b = hit(x, y);
        const bool other = b != look.hover;
        look.hover = b;
        show(true);
        if (other) redrawOver();
        shell->cursor(mini::edge(at.w, at.h, shell->unit(), x, y), b != mini::Button::Nothing);
    }

    void pressed(double x, double y, double rootX, double rootY, guint32 time) {
        moved(x, y, time);
        const bool first = time - shownAt < kFirstTouchMs;   // az események saját ideje: ha az ablak közben elakadt, a jó kattintás se vesszen el
        down = first ? mini::Button::Nothing : look.hover;
        if (look.hover != mini::Button::Nothing) return;
        const int part = mini::edge(at.w, at.h, shell->unit(), x, y);
        sizing = part != mini::kInside;
        shell->drag(part, rootX, rootY, time);
    }

    void placed(const mini::Rect& r) {
        const bool other = r.w != at.w || r.h != at.h;
        at = r;
        sized = true;
        if (sizing) side = std::max(r.w, r.h) / shell->unit();
        if (other) { over.clear(); host.resized(); }
    }

    void path(cairo_t* cr, double inset) const {
        const double r = (shell->rounded() ? 10 * shell->unit() : 0) - inset, x0 = inset, y0 = inset, x1 = at.w - inset, y1 = at.h - inset;
        cairo_new_sub_path(cr);
        if (r <= 0) { cairo_rectangle(cr, x0, y0, x1 - x0, y1 - y0); return; }
        cairo_arc(cr, x1 - r, y0 + r, r, -G_PI_2, 0);
        cairo_arc(cr, x1 - r, y1 - r, r, 0, G_PI_2);
        cairo_arc(cr, x0 + r, y1 - r, r, G_PI_2, G_PI);
        cairo_arc(cr, x0 + r, y0 + r, r, G_PI, 1.5 * G_PI);
        cairo_close_path(cr);
    }

    static void layer(cairo_t* cr, std::vector<uint8_t>& px, cairo_format_t f, int w, int h, double toW, double toH) {
        cairo_surface_t* i = cairo_image_surface_create_for_data(px.data(), f, w, h, w * 4);
        cairo_save(cr);
        cairo_scale(cr, toW / w, toH / h);
        cairo_set_source_surface(cr, i, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
        cairo_paint(cr);
        cairo_restore(cr);
        cairo_surface_destroy(i);
    }

    void draw(cairo_t* cr) {
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        cairo_save(cr);
        path(cr, 0);
        cairo_clip(cr);
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_paint(cr);
        if (!film.empty()) layer(cr, film, CAIRO_FORMAT_RGB24, fw, fh, at.w, at.h);
        if (shown) {
            if (over.empty()) { ow = pixels(at.w); oh = pixels(at.h); over = mini::draw(ow, oh, scale(), look, textMask); }
            if (!over.empty()) layer(cr, over, CAIRO_FORMAT_ARGB32, ow, oh, at.w, at.h);
        }
        cairo_restore(cr);
        path(cr, 0.5);
        cairo_set_source_rgba(cr, 1, 1, 1, 0.18);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
};

MiniWindow::MiniWindow(GtkWidget* owner, double ratio, mini::Look look, Host host) : d_(new Impl) {
    Impl& d = *d_;
    d.host = std::move(host);
    d.look = std::move(look);
    d.look.hover = mini::Button::Nothing;
    d.ratio = std::clamp(ratio, 0.2, 5.0);
    d.shell = xcbShell(owner);
    if (!d.shell) d.shell = std::make_unique<GtkShell>();
    ShellEvents& on = d.shell->on;
    on.draw = [&d](cairo_t* cr) { d.draw(cr); };
    on.move = [&d](double x, double y, guint32 t) { d.moved(x, y, t); };
    on.leave = [&d] { d.show(false); };
    on.press = [&d](double x, double y, double rx, double ry, guint32 t) { d.pressed(x, y, rx, ry, t); };
    // a gomb, az Esc és a zárás az ablakot is megszüntetheti: utána a d-hez és ehhez a függvényhez már nem nyúlunk
    on.release = [&d](double x, double y) {
        const mini::Button b = std::exchange(d.down, mini::Button::Nothing);
        if (b == mini::Button::Nothing || d.hit(x, y) != b) return;
        const auto press = d.host.press;
        press(b);
    };
    on.key = [&d](GdkEventKey* e, bool repeat) {
        const Host h = d.host;
        if (e->keyval == GDK_KEY_Escape) h.press(mini::Button::Back);
        else h.key(e, repeat);
    };
    on.placed = [&d](const mini::Rect& r) { d.placed(r); };
    on.close = [&d] { const auto press = d.host.press; press(mini::Button::Back); };

    d.at = mini::place(mini::load(placeFile()), d.shell->areas(), areaOf(owner), d.ratio, d.shell->unit());
    d.side = std::max(d.at.w, d.at.h) / d.shell->unit();
    d.shell->show(d.at, d.ratio);
}

MiniWindow::~MiniWindow() {
    Impl& d = *d_;
    if (d.hide) g_source_remove(d.hide);
    if (d.sized) mini::save(placeFile(), mini::remember(mini::load(placeFile()), d.at, d.shell->knowsPlace()));
}

void MiniWindow::displayChanged() {
    Impl& d = *d_;
    d.shell->displayChanged();
    if (!d.shell->knowsPlace()) return;   // a rendszer helyezi el
    mini::Place p = mini::placeOf(d.at);  // a hely marad; ami kilógna, azt a place visszahozza
    p.side = static_cast<int>(std::lround(d.side * d.shell->unit()));
    if (const mini::Rect r = mini::place(p, d.shell->areas(), 0, d.ratio, d.shell->unit()); r != d.at) d.shell->reshape(r, d.ratio);
}

bool MiniWindow::onTop() const { return d_->shell->onTop(); }
int MiniWindow::pixelWidth() const { return std::max(16, d_->pixels(d_->at.w)); }
int MiniWindow::pixelHeight() const { return std::max(16, d_->pixels(d_->at.h)); }

void MiniWindow::frame(std::vector<uint8_t>& bgrx, int w, int h) {
    if (w < 1 || h < 1 || bgrx.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return;
    d_->film.swap(bgrx);
    d_->fw = w;
    d_->fh = h;
    d_->shell->redraw();
}

void MiniWindow::update(double ratio, const mini::Look& look) {
    Impl& d = *d_;
    ratio = std::clamp(ratio, 0.2, 5.0);
    if (std::abs(ratio - d.ratio) > 0.01) {
        d.ratio = ratio;
        d.shell->reshape(mini::refit(d.at, d.shell->areas(), ratio), ratio);
    }
    mini::Look n = look;
    n.hover = d.look.hover;
    const double step = 1.0 / std::max(1, d.pixels(d.at.w));   // a csík egy képpontja
    if (std::abs(n.done - d.look.done) < step && n.done >= 0) n.done = d.look.done;
    if (n == d.look) return;
    d.look = std::move(n);
    if (d.shown) d.redrawOver();
}

} // namespace aq_video
