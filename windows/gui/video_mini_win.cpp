/**
 * @file video_mini_win.cpp
 * @brief A videó kisablaka Windowson (lásd video_mini_win.hpp).
 */
#include "video_mini_win.hpp"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace aq_video {

namespace {
constexpr const wchar_t* kClass = L"AqulifyVideoMini";
constexpr UINT_PTR kHideTimer = 1;
constexpr UINT kHideMs = 2500;              // ennyi mozdulatlanság után tűnnek el a gombok
constexpr ULONGLONG kFirstTouchMs = 150;    // érintésnél az első koppintás csak a gombokat hozza elő
constexpr DWORD kCorner = 33;               // DWMWA_WINDOW_CORNER_PREFERENCE (Windows 11); régebbi rendszeren hatástalan
constexpr DWORD kCornerRound = 2;

struct Areas { std::vector<mini::Rect> all; size_t here = 0; HMONITOR mine = nullptr; };
/** A kijelzők szabad (tálca nélküli) területe; here: amelyiken az ablak van. */
Areas areas(HWND w) {
    Areas a;
    a.mine = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
        auto& to = *reinterpret_cast<Areas*>(p);
        MONITORINFO i{};
        i.cbSize = sizeof i;
        if (!GetMonitorInfoW(m, &i)) return TRUE;
        if (m == to.mine) to.here = to.all.size();
        to.all.push_back({ i.rcWork.left, i.rcWork.top, i.rcWork.right - i.rcWork.left, i.rcWork.bottom - i.rcWork.top });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&a));
    return a;
}
double sane(double ratio) { return std::isfinite(ratio) ? std::clamp(ratio, 0.2, 5.0) : 16.0 / 9; }
} // namespace

namespace mini {

void keepRatio(RECT& r, WPARAM edge, double ratio, int least) {
    const bool left = edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT, right = edge == WMSZ_RIGHT || edge == WMSZ_TOPRIGHT || edge == WMSZ_BOTTOMRIGHT;
    const bool top = edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT, bottom = edge == WMSZ_BOTTOM || edge == WMSZ_BOTTOMLEFT || edge == WMSZ_BOTTOMRIGHT;
    double w = r.right - r.left, h = r.bottom - r.top;
    if (left || right) w = top || bottom ? std::max(w, h * ratio) : w;   // sarokból a nagyobbik irány dönt
    else w = h * ratio;
    w = std::max(w, ratio >= 1 ? static_cast<double>(least) : least * ratio);
    const LONG nw = std::lround(w), nh = std::max(1L, std::lround(w / ratio));
    if (left) r.left = r.right - nw; else r.right = r.left + nw;
    if (top) r.top = r.bottom - nh; else r.bottom = r.top + nh;
}

Mask textMask(const std::string& utf8, int px) {
    Mask m;
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0 || px < 1) return m;
    std::wstring t(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), t.data(), n);
    const HDC dc = CreateCompatibleDC(nullptr);
    constexpr int k = 4;   // négyszeres méretből kicsinyítve: ekkora betűnél a képpontra igazított alakok szemcsések és szélesek
    const HFONT f = CreateFontW(-px * k, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const HGDIOBJ oldFont = SelectObject(dc, f);
    SIZE s{};
    if (GetTextExtentPoint32W(dc, t.c_str(), n, &s) && s.cx > 0 && s.cy > 0 && s.cx < 16384) {
        const int w = (s.cx + k - 1) / k, h = (s.cy + k - 1) / k;
        BITMAPINFO i{};
        i.bmiHeader = { sizeof(BITMAPINFOHEADER), w * k, -h * k, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
        void* bits = nullptr;
        if (const HBITMAP b = CreateDIBSection(dc, &i, DIB_RGB_COLORS, &bits, nullptr, 0)) {
            const HGDIOBJ old = SelectObject(dc, b);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            TextOutW(dc, 0, 0, t.c_str(), n);
            GdiFlush();
            m.w = w;
            m.h = h;
            m.a.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
            const auto* px4 = static_cast<const uint32_t*>(bits);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    unsigned sum = 0;
                    for (int i = 0; i < k * k; ++i) sum += px4[static_cast<size_t>(y * k + i / k) * static_cast<size_t>(w * k) + static_cast<size_t>(x * k + i % k)] >> 8 & 255;
                    m.a[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = static_cast<uint8_t>(sum / (k * k));
                }
            SelectObject(dc, old);
            DeleteObject(b);
        }
    }
    SelectObject(dc, oldFont);
    DeleteObject(f);
    DeleteDC(dc);
    return m;
}

} // namespace mini

struct MiniWindow::Impl {
    HWND wnd = nullptr;
    Host host;
    mini::Look look;
    std::filesystem::path file;
    double ratio = 16.0 / 9;
    int w = 0, h = 0;
    bool shown = false, ready = false;
    ULONGLONG shownAt = 0;
    mini::Button down = mini::Button::Nothing;
    POINT last{ -1, -1 };

    double scale() const { return std::max(96u, GetDpiForWindow(wnd)) / 96.0; }
    mini::Rect at() const { RECT r{}; GetWindowRect(wnd, &r); return { r.left, r.top, r.right - r.left, r.bottom - r.top }; }
    void put(const mini::Rect& r, UINT flags = 0) { SetWindowPos(wnd, HWND_TOPMOST, r.x, r.y, r.w, r.h, SWP_NOACTIVATE | flags); }
    mini::Button hit(POINT c) const { return mini::hit(mini::layout(w, h, scale()), c.x, c.y); }

    void draw() { if (ready && shown && w > 0 && h > 0) host.layer(mini::draw(w, h, scale(), look, mini::textMask), w, h); }
    void show(bool on) {
        if (on) SetTimer(wnd, kHideTimer, kHideMs, nullptr);
        else KillTimer(wnd, kHideTimer);
        if (on == shown) return;
        shown = on;
        if (on) { shownAt = GetTickCount64(); draw(); return; }
        look.hover = mini::Button::Nothing;
        host.layer({}, 0, 0);
    }
    /** Az egér az ablakon mozdult; c: az ablakon belüli hely. */
    void moved(POINT c, bool client) {
        TRACKMOUSEEVENT t{ sizeof t, static_cast<DWORD>(client ? TME_LEAVE : TME_LEAVE | TME_NONCLIENT), wnd, 0 };
        TrackMouseEvent(&t);
        if (c.x == last.x && c.y == last.y) return;   // a rendszer mozdulat nélkül is küld ilyet, például amikor alatta új réteg jelenik meg
        last = c;
        const mini::Button b = hit(c);
        const bool other = b != look.hover;
        look.hover = b;
        if (shown && other) draw();
        show(true);
    }
    void left() {
        POINT p{};
        RECT r{};
        if (GetCursorPos(&p) && GetWindowRect(wnd, &r) && PtInRect(&r, p)) return;   // csak a gomb és a kép közt lépett át
        last = { -1, -1 };
        show(false);
    }

    LRESULT hitTest(LPARAM l) const {
        POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(wnd, &p);
        const int e = mini::edge(w, h, scale(), p.x, p.y);
        const bool lt = e & mini::kLeft, rt = e & mini::kRight, tp = e & mini::kTop, bt = e & mini::kBottom;
        if (tp) return lt ? HTTOPLEFT : rt ? HTTOPRIGHT : HTTOP;
        if (bt) return lt ? HTBOTTOMLEFT : rt ? HTBOTTOMRIGHT : HTBOTTOM;
        if (lt) return HTLEFT;
        if (rt) return HTRIGHT;
        return hit(p) != mini::Button::Nothing ? HTCLIENT : HTCAPTION;   // a gombokon kívül az egész ablak húzható
    }

    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        if (m == WM_NCCREATE) {
            auto* s = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            s->wnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
        }
        auto* s = reinterpret_cast<Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        return s ? s->on(m, wp, lp) : DefWindowProcW(h, m, wp, lp);
    }
    // a gomb, az Esc és a zárás az ablakot és ezt az objektumot is megszüntetheti: utána már semmihez nem nyúlunk
    LRESULT press(mini::Button b) {
        const auto f = host.press;
        f(b);
        return 0;
    }
    LRESULT on(UINT m, WPARAM wp, LPARAM lp) {
        const POINT c{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        switch (m) {
        case WM_NCCALCSIZE: if (wp) return 0; break;          // a keret helyén is a kép van
        case WM_NCPAINT: return 0;
        case WM_NCACTIVATE: return TRUE;                      // ne rajzoljon régi keretet
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: ValidateRect(wnd, nullptr); return 0;
        case WM_NCHITTEST: return hitTest(lp);
        case WM_SIZING:
            mini::keepRatio(*reinterpret_cast<RECT*>(lp), wp, ratio, static_cast<int>(std::lround(mini::kMinSide * scale())));
            return TRUE;
        case WM_GETMINMAXINFO: {
            auto* i = reinterpret_cast<MINMAXINFO*>(lp);
            i->ptMinTrackSize = { 16, 16 };                   // a legkisebb méretet a keepRatio adja; keskeny filmnél a rendszeré túl széles
            return 0;
        }
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) return 0;
            w = LOWORD(lp);
            h = HIWORD(lp);
            if (ready && w > 0 && h > 0) { host.resized(w, h); draw(); }
            return 0;
        case WM_EXITSIZEMOVE:
            mini::save(file, mini::placeOf(at()));
            host.moved();
            return 0;
        case WM_DPICHANGED: {   // másik méretezésű kijelzőre került
            const RECT r = *reinterpret_cast<const RECT*>(lp);
            put(mini::refit({ r.left, r.top, r.right - r.left, r.bottom - r.top }, {}, ratio));
            return 0;
        }
        case WM_NCMOUSEMOVE: {
            POINT p = c;
            ScreenToClient(wnd, &p);
            moved(p, false);
            break;
        }
        case WM_MOUSEMOVE: moved(c, true); return 0;
        case WM_NCMOUSELEAVE: case WM_MOUSELEAVE: left(); return 0;
        case WM_TIMER:
            if (wp == kHideTimer) show(look.hover != mini::Button::Nothing);   // amíg az egér egy gombon áll, marad
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            const bool first = !shown || GetTickCount64() - shownAt < kFirstTouchMs;
            moved(c, true);
            down = first ? mini::Button::Nothing : hit(c);
            SetFocus(wnd);
            return 0;
        }
        case WM_LBUTTONUP: {
            const mini::Button b = std::exchange(down, mini::Button::Nothing);
            return b != mini::Button::Nothing && hit(c) == b ? press(b) : 0;
        }
        case WM_NCLBUTTONDBLCLK: case WM_NCRBUTTONDOWN: case WM_NCRBUTTONUP: return 0;   // se teljes méret, se rendszermenü
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
            break;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) return press(mini::Button::Back);
            [[fallthrough]];
        case WM_SYSKEYDOWN: case WM_CHAR: case WM_SYSCHAR: {
            const auto f = host.key;
            if (f(m, wp, lp)) return 0;
            break;
        }
        case WM_CLOSE: return press(mini::Button::Back);
        default: break;
        }
        return DefWindowProcW(wnd, m, wp, lp);
    }
};

MiniWindow::MiniWindow(HWND owner, double ratio, const mini::Look& look, std::filesystem::path placeFile, Host host) : d_(new Impl) {
    Impl& d = *d_;
    d.host = std::move(host);
    d.look = look;
    d.look.hover = mini::Button::Nothing;
    d.file = std::move(placeFile);
    d.ratio = sane(ratio);
    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpfnWndProc = Impl::proc;
    c.lpszClassName = kClass;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&c);   // másodszor hibát ad, és az osztály megvan
    const Areas a = areas(owner);
    // A kijelző méretezése csak a kész ablakból derül ki: rejtve, a leendő kijelzőjén jön létre. A WS_THICKFRAME adja az árnyékot és
    // a rendszer méretezését; a tálcán és az Alt+Tab listában nincs külön helye (TOOLWINDOW)
    const mini::Place saved = mini::load(d.file);
    const mini::Rect guess = mini::place(saved, a.all, a.here, d.ratio, std::max(96u, GetDpiForWindow(owner)) / 96.0);
    CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, kClass, L"Aqulify", WS_POPUP | WS_THICKFRAME, guess.x, guess.y, guess.w, guess.h, nullptr, nullptr, c.hInstance, &d);
    if (!d.wnd) return;
    DwmSetWindowAttribute(d.wnd, kCorner, &kCornerRound, sizeof kCornerRound);
    const MARGINS shadow{ 0, 0, 0, 1 };
    DwmExtendFrameIntoClientArea(d.wnd, &shadow);
    const mini::Rect r = mini::place(saved, a.all, a.here, d.ratio, d.scale());
    d.put(r, SWP_FRAMECHANGED);
    d.w = r.w;
    d.h = r.h;
    d.ready = true;
    ShowWindow(d.wnd, SW_SHOWNOACTIVATE);   // a billentyűzet ott marad, ahol volt
}

MiniWindow::~MiniWindow() {
    if (!d_->wnd) return;
    mini::save(d_->file, mini::placeOf(d_->at()));
    SetWindowLongPtrW(d_->wnd, GWLP_USERDATA, 0);
    DestroyWindow(d_->wnd);
}

HWND MiniWindow::window() const { return d_->wnd; }
int MiniWindow::width() const { return d_->w; }
int MiniWindow::height() const { return d_->h; }
double MiniWindow::ratio() const { return d_->ratio; }

void MiniWindow::update(double ratio, const mini::Look& look) {
    Impl& d = *d_;
    if (!d.wnd) return;
    ratio = sane(ratio);
    if (std::abs(ratio - d.ratio) > 0.01) {
        d.ratio = ratio;
        d.put(mini::refit(d.at(), areas(d.wnd).all, ratio));
    }
    mini::Look n = look;
    n.hover = d.look.hover;
    if (n.done >= 0 && std::abs(n.done - d.look.done) < 1.0 / std::max(1, d.w)) n.done = d.look.done;   // a csík egy képpontja
    if (n == d.look) return;
    d.look = std::move(n);
    d.draw();
}

void MiniWindow::displayChanged() {
    Impl& d = *d_;
    if (!d.wnd) return;
    const Areas a = areas(d.wnd);
    d.put(mini::place(mini::placeOf(d.at()), a.all, a.here, d.ratio, d.scale()));
}

} // namespace aq_video
