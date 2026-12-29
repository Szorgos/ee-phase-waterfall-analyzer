/**
 * @file video_mini_xcb.cpp
 * @brief A kisablak X11-ablaka, a GTK-tól független saját kapcsolattal (lásd video_mini_shell.hpp).
 *
 * Waylanden is ez fut, az XWayland-kiszolgálón. A GTK erre nem jó: ha a programban Wayland- és X11-kijelző is nyitva van, az
 * X11-es egéresemények feldolgozásakor összeomlik (GTK 3.24), és ha az XWayland leáll, a GDK az egész programot kilépteti. Itt a
 * megszakadt kapcsolat csak bezárja a kisablakot.
 */
#include "video_mini_shell.hpp"

#include <dlfcn.h>
#include <glib.h>
#include <xcb/xcb.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

namespace aq_video {
namespace {

template <class T> struct Free { void operator()(T* p) const { std::free(p); } };
template <class T> using Reply = std::unique_ptr<T, Free<T>>;

struct XcbShell final : MiniShell {
    GtkWidget* owner;
    xcb_connection_t* c = nullptr;
    xcb_screen_t* scr = nullptr;
    xcb_window_t win = 0;
    xcb_gcontext_t gc = 0;
    xcb_colormap_t map = 0;
    uint8_t depth = 0;
    bool top = false, alpha = false;
    double k = 1;                          // X-képpont a felület egy egységére
    mini::Rect at;
    guint watch = 0, paint = 0;
    std::map<std::string, xcb_atom_t> atoms;
    std::map<std::string, xcb_cursor_t> cursors;
    std::string cursorNow;
    // Nyomva tartott billentyűnél az X felengedést és ugyanabban a pillanatban új lenyomást küld. held: a lenyomott billentyű, up: az utoljára felengedett
    int held = -1, up = -1;
    xcb_timestamp_t upAt = 0;
    // témázott egérmutató, ha a rendszeren megvan hozzá a könyvtár (a KDE-n mindig); különben az X beépített mutatói
    void *cursorLib = nullptr, *cursorCtx = nullptr;
    xcb_cursor_t (*cursorLoad)(void*, const char*) = nullptr;
    void (*cursorFree)(void*) = nullptr;

    explicit XcbShell(GtkWidget* o) : owner(o) {}
    ~XcbShell() override {
        if (watch) g_source_remove(watch);
        if (paint) g_source_remove(paint);
        if (cursorCtx) cursorFree(cursorCtx);
        if (c) xcb_disconnect(c);
        if (cursorLib) dlclose(cursorLib);
    }

    xcb_atom_t atom(const std::string& n) {
        if (const auto it = atoms.find(n); it != atoms.end()) return it->second;
        const Reply<xcb_intern_atom_reply_t> r(xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, static_cast<uint16_t>(n.size()), n.c_str()), nullptr));
        return atoms[n] = r ? r->atom : static_cast<xcb_atom_t>(XCB_ATOM_NONE);
    }
    std::vector<uint32_t> property(xcb_window_t w, const char* name, xcb_atom_t type) {
        const Reply<xcb_get_property_reply_t> r(xcb_get_property_reply(c, xcb_get_property(c, 0, w, atom(name), type, 0, 1024), nullptr));
        if (!r || r->format != 32) return {};
        const auto* p = static_cast<const uint32_t*>(xcb_get_property_value(r.get()));
        return { p, p + xcb_get_property_value_length(r.get()) / 4 };
    }
    void set32(const char* name, xcb_atom_t type, const std::vector<uint32_t>& v) {
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, atom(name), type, 32, static_cast<uint32_t>(v.size()), v.data());
    }

    double scaleNow() {
        // a GTK felülete és az X képpontjai közti arány: az XWayland a rendszer beállítása szerint kicsinyítve vagy képpontonként látja a kijelzőt
        int right = 1;
        GdkDisplay* d = gtk_widget_get_display(owner);
        for (int i = 0, m = gdk_display_get_n_monitors(d); i < m; ++i) {
            GdkRectangle g{};
            gdk_monitor_get_geometry(gdk_display_get_monitor(d, i), &g);
            right = std::max(right, g.x + g.width);
        }
        const Reply<xcb_get_geometry_reply_t> r(xcb_get_geometry_reply(c, xcb_get_geometry(c, scr->root), nullptr));   // a kapcsolódáskor kapott méret nem frissül
        return std::clamp(static_cast<double>(r ? r->width : scr->width_in_pixels) / right, 0.5, 4.0);
    }
    void displayChanged() override { k = scaleNow(); }

    bool start() {
        const char* name = g_getenv("DISPLAY");
        if (!name || !*name) return false;
        int n = 0;
        c = xcb_connect(name, &n);
        if (xcb_connection_has_error(c)) return false;
        xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(c));
        for (int i = n; i > 0 && it.rem > 1; --i) xcb_screen_next(&it);
        scr = it.data;
        if (!scr) return false;
        const auto can = property(scr->root, "_NET_SUPPORTED", XCB_ATOM_ATOM);
        top = std::find(can.begin(), can.end(), atom("_NET_WM_STATE_ABOVE")) != can.end();
        k = scaleNow();
        // átlátszó sarkok csak akkor, ha az asztal összeállítja az ablakokat
        const Reply<xcb_get_selection_owner_reply_t> comp(xcb_get_selection_owner_reply(c, xcb_get_selection_owner(c, atom("_NET_WM_CM_S" + std::to_string(n))), nullptr));
        xcb_visualid_t visual = scr->root_visual;
        depth = scr->root_depth;
        if (comp && comp->owner)
            for (auto dep = xcb_screen_allowed_depths_iterator(scr); dep.rem && !alpha; xcb_depth_next(&dep))
                if (dep.data->depth == 32)
                    for (auto v = xcb_depth_visuals_iterator(dep.data); v.rem && !alpha; xcb_visualtype_next(&v))
                        if (v.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR && v.data->red_mask == 0xFF0000) { visual = v.data->visual_id; depth = 32; alpha = true; }
        if (depth != 24 && depth != 32) return false;
        map = xcb_generate_id(c);
        xcb_create_colormap(c, XCB_COLORMAP_ALLOC_NONE, map, scr->root, visual);
        win = xcb_generate_id(c);
        const uint32_t v[] = { 0, 0, XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_BUTTON_PRESS |
                                     XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_LEAVE_WINDOW | XCB_EVENT_MASK_KEY_PRESS |
                                     XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_FOCUS_CHANGE, map };
        const Reply<xcb_generic_error_t> bad(xcb_request_check(c, xcb_create_window_checked(c, depth, win, scr->root, 0, 0, 16, 16, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, visual,
                                                  XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_EVENT_MASK | XCB_CW_COLORMAP, v)));
        if (bad) return false;
        gc = xcb_generate_id(c);
        xcb_create_gc(c, gc, win, 0, nullptr);
        loadCursors();
        startWatch();
        return true;
    }

    void loadCursors() {
        cursorLib = dlopen("libxcb-cursor.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!cursorLib) return;
        const auto make = reinterpret_cast<int (*)(xcb_connection_t*, xcb_screen_t*, void**)>(dlsym(cursorLib, "xcb_cursor_context_new"));
        cursorLoad = reinterpret_cast<xcb_cursor_t (*)(void*, const char*)>(dlsym(cursorLib, "xcb_cursor_load_cursor"));
        cursorFree = reinterpret_cast<void (*)(void*)>(dlsym(cursorLib, "xcb_cursor_context_free"));
        if (!make || !cursorLoad || !cursorFree || make(c, scr, &cursorCtx) < 0) cursorCtx = nullptr;
    }

    bool onTop() const override { return top; }
    bool knowsPlace() const override { return true; }
    bool rounded() const override { return alpha; }
    double unit() const override { return k; }
    int density() const override { return 1; }

    std::vector<mini::Rect> areas() const override {
        std::vector<mini::Rect> v;
        auto* self = const_cast<XcbShell*>(this);
        const auto work = self->property(scr->root, "_NET_WORKAREA", XCB_ATOM_CARDINAL);
        GdkDisplay* d = gtk_widget_get_display(owner);
        for (int i = 0, m = gdk_display_get_n_monitors(d); i < m; ++i) {
            GdkRectangle g{};
            gdk_monitor_get_workarea(gdk_display_get_monitor(d, i), &g);
            mini::Rect r{ static_cast<int>(std::lround(g.x * k)), static_cast<int>(std::lround(g.y * k)), static_cast<int>(std::lround(g.width * k)), static_cast<int>(std::lround(g.height * k)) };
            if (work.size() >= 4) {   // Waylanden a GTK nem tudja, hol a tálca: az X11-es munkaterület mondja meg
                const int x = std::max(r.x, static_cast<int>(work[0])), y = std::max(r.y, static_cast<int>(work[1]));
                const int x2 = std::min(r.x + r.w, static_cast<int>(work[0] + work[2])), y2 = std::min(r.y + r.h, static_cast<int>(work[1] + work[3]));
                if (x2 - x > r.w / 2 && y2 - y > r.h / 2) r = { x, y, x2 - x, y2 - y };
            }
            v.push_back(r);
        }
        return v;
    }

    void hints(const mini::Rect& r, double ratio) {
        const double least = mini::kMinSide * k;
        const auto n = [](double x) { return static_cast<uint32_t>(static_cast<int32_t>(std::lround(x))); };
        std::vector<uint32_t> h(18, 0);   // WM_SIZE_HINTS: a helyet mi adjuk, legkisebb méret, oldalarány
        h[0] = 1 | 2 | 16 | 128;
        h[1] = n(r.x); h[2] = n(r.y); h[3] = n(r.w); h[4] = n(r.h);
        h[5] = n(ratio >= 1 ? least : least * ratio);
        h[6] = n(ratio >= 1 ? least / ratio : least);
        h[11] = h[13] = n(ratio * 10000);
        h[12] = h[14] = 10000;
        set32("WM_NORMAL_HINTS", XCB_ATOM_WM_SIZE_HINTS, h);
    }
    void configure(const mini::Rect& r) {
        const uint32_t v[] = { static_cast<uint32_t>(r.x), static_cast<uint32_t>(r.y), static_cast<uint32_t>(r.w), static_cast<uint32_t>(r.h) };
        xcb_configure_window(c, win, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, v);
    }

    void show(const mini::Rect& r, double ratio) override {
        at = r;
        const auto text = [&](const char* name, xcb_atom_t type, const std::string& s) {
            xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, atom(name), type, 8, static_cast<uint32_t>(s.size()), s.data());
        };
        text("WM_NAME", XCB_ATOM_STRING, "Aqulify");
        text("_NET_WM_NAME", atom("UTF8_STRING"), "Aqulify");
        text("WM_CLASS", XCB_ATOM_STRING, std::string("aqulify\0Aqulify\0", 16));
        set32("WM_PROTOCOLS", XCB_ATOM_ATOM, { atom("WM_DELETE_WINDOW") });
        set32("_MOTIF_WM_HINTS", atom("_MOTIF_WM_HINTS"), { 2, 0, 0, 0, 0 });            // keret nélkül
        set32("_NET_WM_WINDOW_TYPE", XCB_ATOM_ATOM, { atom("_NET_WM_WINDOW_TYPE_UTILITY") });
        set32("_NET_WM_STATE", XCB_ATOM_ATOM, { atom("_NET_WM_STATE_ABOVE"), atom("_NET_WM_STATE_SKIP_TASKBAR"), atom("_NET_WM_STATE_SKIP_PAGER") });
        set32("_NET_WM_USER_TIME", XCB_ATOM_CARDINAL, { 0 });                            // megnyíláskor ne vigye el a billentyűzetet
        set32("WM_HINTS", XCB_ATOM_WM_HINTS, { 1, 1, 0, 0, 0, 0, 0, 0, 0 });
        hints(r, ratio);
        configure(r);
        xcb_map_window(c, win);
        xcb_flush(c);
        redraw();
    }

    void reshape(const mini::Rect& r, double ratio) override {
        hints(r, ratio);
        configure(r);
        xcb_flush(c);
    }

    void cursor(int edge, bool button) override {
        static const std::map<int, std::pair<const char*, uint16_t>> kEdges = {   // a téma neve; az X beépített mutatójának sorszáma
            { mini::kLeft, { "ew-resize", 108 } }, { mini::kRight, { "ew-resize", 108 } }, { mini::kTop, { "ns-resize", 116 } }, { mini::kBottom, { "ns-resize", 116 } },
            { mini::kLeft | mini::kTop, { "nwse-resize", 134 } }, { mini::kRight | mini::kBottom, { "nwse-resize", 14 } },
            { mini::kRight | mini::kTop, { "nesw-resize", 136 } }, { mini::kLeft | mini::kBottom, { "nesw-resize", 12 } } };
        const auto it = kEdges.find(edge);
        const std::pair<const char*, uint16_t> want = button ? std::pair<const char*, uint16_t>{ "pointer", 60 } : it != kEdges.end() ? it->second : std::pair<const char*, uint16_t>{ "default", 68 };
        const std::string key = want.first + std::to_string(want.second);
        if (key == cursorNow) return;
        cursorNow = key;
        if (!cursors.count(key)) {
            xcb_cursor_t x = cursorCtx ? cursorLoad(cursorCtx, want.first) : static_cast<xcb_cursor_t>(XCB_NONE);
            if (!x) {
                const xcb_font_t f = xcb_generate_id(c);
                xcb_open_font(c, f, 6, "cursor");
                x = xcb_generate_id(c);
                xcb_create_glyph_cursor(c, x, f, f, want.second, static_cast<uint16_t>(want.second + 1), 0, 0, 0, 65535, 65535, 65535);
                xcb_close_font(c, f);
            }
            cursors[key] = x;
        }
        xcb_change_window_attributes(c, win, XCB_CW_CURSOR, &cursors[key]);
        xcb_flush(c);
    }

    void drag(int edge, double rootX, double rootY, guint32 time) override {
        static const std::map<int, uint32_t> kWay = { { mini::kLeft | mini::kTop, 0 }, { mini::kTop, 1 }, { mini::kRight | mini::kTop, 2 }, { mini::kRight, 3 },
                                                      { mini::kRight | mini::kBottom, 4 }, { mini::kBottom, 5 }, { mini::kLeft | mini::kBottom, 6 }, { mini::kLeft, 7 } };
        const auto it = kWay.find(edge);
        xcb_ungrab_pointer(c, time);   // a gomb lenyomása óta miénk az egér; innentől az ablakkezelőé
        xcb_client_message_event_t e{};
        e.response_type = XCB_CLIENT_MESSAGE;
        e.format = 32;
        e.window = win;
        e.type = atom("_NET_WM_MOVERESIZE");
        e.data.data32[0] = static_cast<uint32_t>(std::lround(rootX));
        e.data.data32[1] = static_cast<uint32_t>(std::lround(rootY));
        e.data.data32[2] = it == kWay.end() ? 8 : it->second;
        e.data.data32[3] = 1;
        e.data.data32[4] = 1;
        xcb_send_event(c, 0, scr->root, XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT, reinterpret_cast<const char*>(&e));
        xcb_flush(c);
    }

    void redraw() override {
        if (paint) return;
        paint = g_idle_add_full(G_PRIORITY_HIGH_IDLE + 10, +[](gpointer p) -> gboolean {
            auto* s = static_cast<XcbShell*>(p);
            s->paint = 0;
            s->put();
            return G_SOURCE_REMOVE;
        }, this, nullptr);
    }
    void put() {
        if (at.w < 1 || at.h < 1 || at.w > 16384 || at.h > 16384 || !on.draw) return;
        cairo_surface_t* s = cairo_image_surface_create(alpha ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, at.w, at.h);
        cairo_t* cr = cairo_create(s);
        on.draw(cr);
        cairo_destroy(cr);
        cairo_surface_flush(s);
        const auto row = static_cast<uint32_t>(cairo_image_surface_get_stride(s));
        const uint64_t room = static_cast<uint64_t>(xcb_get_maximum_request_length(c)) * 4 - 64;
        const int rows = static_cast<int>(std::clamp<uint64_t>(room / row, 1, static_cast<uint64_t>(at.h)));
        if (const unsigned char* px = cairo_image_surface_get_data(s))
            for (int y = 0; y < at.h; y += rows) {
                const int n = std::min(rows, at.h - y);
                xcb_put_image(c, XCB_IMAGE_FORMAT_Z_PIXMAP, win, gc, static_cast<uint16_t>(at.w), static_cast<uint16_t>(n), 0, static_cast<int16_t>(y), 0, depth,
                              row * static_cast<uint32_t>(n), px + static_cast<size_t>(y) * row);
            }
        cairo_surface_destroy(s);
        xcb_flush(c);
    }

    /**
     * Az eseményhurok forrása. A kapcsolat fájlleíróját figyelni kevés: a válaszra váró hívások (xcb_…_reply) és a nagy kép küldése közben
     * az xcb az érkező eseményeket is beolvassa a saját sorába. Azokra a fájlleíró már nem ébreszt, és a kattintás a következő eseményig várna.
     */
    struct Watch { GSource base; XcbShell* shell; gpointer fd; };
    Reply<xcb_generic_event_t> next;       // a sor eleje, ha a figyelő már kivette
    bool waiting() {
        if (!next) next.reset(xcb_poll_for_queued_event(c));
        return next || xcb_connection_has_error(c);
    }
    void startWatch() {
        static GSourceFuncs f = {
            +[](GSource* g, gint* wait) -> gboolean { *wait = -1; return reinterpret_cast<Watch*>(g)->shell->waiting(); },
            +[](GSource* g) -> gboolean { auto* w = reinterpret_cast<Watch*>(g); return g_source_query_unix_fd(g, w->fd) != 0 || w->shell->waiting(); },
            +[](GSource* g, GSourceFunc, gpointer) -> gboolean { return reinterpret_cast<Watch*>(g)->shell->pump() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE; },
            nullptr, nullptr, nullptr
        };
        GSource* g = g_source_new(&f, sizeof(Watch));
        auto* w = reinterpret_cast<Watch*>(g);
        w->shell = this;
        w->fd = g_source_add_unix_fd(g, xcb_get_file_descriptor(c), static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR));
        watch = g_source_attach(g, nullptr);
        g_source_unref(g);
    }

    /** false: megszakadt a kapcsolat, vagy az ablak bezárult; ilyenkor a this már nem él. */
    bool pump() {
        const std::weak_ptr<int> life = alive;
        while (const Reply<xcb_generic_event_t> e{ next ? next.release() : xcb_poll_for_event(c) }) {
            handle(e.get());
            if (life.expired()) return false;
        }
        if (!xcb_connection_has_error(c)) return true;
        watch = 0;   // a visszatérés veszi le
        const auto close = on.close;
        close();
        return false;
    }
    std::shared_ptr<int> alive = std::make_shared<int>(0);

    void handle(const xcb_generic_event_t* e) {
        switch (e->response_type & 0x7F) {
            case XCB_EXPOSE: redraw(); break;
            case XCB_CONFIGURE_NOTIFY: {
                const auto* v = reinterpret_cast<const xcb_configure_notify_event_t*>(e);
                mini::Rect r{ v->x, v->y, v->width, v->height };
                if (!(e->response_type & 0x80))   // az ablakkezelő kerete szerinti hely: a kijelzőhöz képest kell
                    if (const Reply<xcb_translate_coordinates_reply_t> t{ xcb_translate_coordinates_reply(c, xcb_translate_coordinates(c, win, scr->root, 0, 0), nullptr) }) { r.x = t->dst_x; r.y = t->dst_y; }
                const bool other = r.w != at.w || r.h != at.h;
                at = r;
                on.placed(r);
                if (other) redraw();
                break;
            }
            // a belépés (EnterNotify) nem számít: az XWayland a megnyíló ablaknak a régi egérhelyet is belépésként jelenti
            case XCB_MOTION_NOTIFY: { const auto* v = reinterpret_cast<const xcb_motion_notify_event_t*>(e); on.move(v->event_x, v->event_y, v->time); break; }
            case XCB_LEAVE_NOTIFY: if (reinterpret_cast<const xcb_leave_notify_event_t*>(e)->mode == XCB_NOTIFY_MODE_NORMAL) on.leave(); break;
            case XCB_BUTTON_PRESS: { const auto* v = reinterpret_cast<const xcb_button_press_event_t*>(e); if (v->detail == 1) on.press(v->event_x, v->event_y, v->root_x, v->root_y, v->time); break; }
            case XCB_BUTTON_RELEASE: { const auto* v = reinterpret_cast<const xcb_button_release_event_t*>(e); const auto f = on.release; if (v->detail == 1) f(v->event_x, v->event_y); break; }
            case XCB_KEY_RELEASE: {
                const auto* v = reinterpret_cast<const xcb_key_release_event_t*>(e);
                if (v->detail == held) held = -1;
                up = v->detail;
                upAt = v->time;
                break;
            }
            case XCB_FOCUS_OUT: held = up = -1; break;   // a máshol felengedett billentyűről nem tudunk
            case XCB_KEY_PRESS: {
                const auto* v = reinterpret_cast<const xcb_key_press_event_t*>(e);
                GdkEventKey g{};
                g.type = GDK_KEY_PRESS;
                g.state = v->state;
                gdk_keymap_translate_keyboard_state(gdk_keymap_get_for_display(gtk_widget_get_display(owner)), v->detail, static_cast<GdkModifierType>(v->state & 0xFF), v->state >> 13 & 3, &g.keyval, nullptr, nullptr, nullptr);
                const bool repeat = v->detail == held || (v->detail == up && v->time == upAt);
                held = v->detail;
                const auto f = on.key;
                f(&g, repeat);
                break;
            }
            case XCB_DESTROY_NOTIFY: { const auto close = on.close; close(); break; }   // más szüntette meg
            case XCB_CLIENT_MESSAGE:
                if (reinterpret_cast<const xcb_client_message_event_t*>(e)->data.data32[0] == atom("WM_DELETE_WINDOW")) { const auto close = on.close; close(); }
                break;
            default: break;
        }
    }
};
} // namespace

std::unique_ptr<MiniShell> xcbShell(GtkWidget* owner) {
    auto s = std::make_unique<XcbShell>(owner);
    if (!s->start()) return nullptr;
    return s;
}

} // namespace aq_video
