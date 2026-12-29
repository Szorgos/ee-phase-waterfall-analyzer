/**
 * @file video_surface_win.cpp
 * @brief A film képe a Windows-ablakban (lásd video_surface_win.hpp).
 */
#include "video_surface_win.hpp"

#include <d3d11_4.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

using Microsoft::WRL::ComPtr;

namespace aq_video {

namespace {
std::string hex(const char* what, HRESULT hr) {
    char b[96];
    std::snprintf(b, sizeof b, "%s (0x%08lX)", what, static_cast<unsigned long>(hr));
    return b;
}
bool deviceGone(HRESULT hr) { return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG; }
} // namespace

/** A rajzolószál eszközei; csak azon a szálon él. */
struct VideoSurface::Gpu {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDCompositionDevice> comp;
    ComPtr<IDCompositionTarget> mainTarget, outTarget;
    ComPtr<IDCompositionVisual> mainRoot, black, film, outRoot, outFilm, outLayer;
    ComPtr<IDXGISwapChain1> chain, blackChain, layerChain;   // layerChain: a külön ablak képe fölötti réteg
    int layerW = 0, layerH = 0;
    bool layerOn = false;
    ComPtr<ID3D11Texture2D> page[2];    // Előtte / Utána, a képlánc méretében és formátumában
    bool pageReady[2] = {};
    ComPtr<ID3D11Texture2D> dummy;      // ide „rajzol” a libmpv, amíg a kép sehol nem látszik
    int w = 0, h = 0;
    bool hdr = false;
    std::string name;

    HRESULT create(HWND window, const LUID& card, std::string& why) {
        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        HRESULT hr = E_FAIL;
        ComPtr<IDXGIFactory4> f4;
        ComPtr<IDXGIAdapter> wanted;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f4)))) f4->EnumAdapterByLuid(card, IID_PPV_ARGS(&wanted));
        // előbb a választott videókártya dekódolással; ha nem megy, a rendszeré, dekódolás nélkül, végül szoftveres rajzolással
        const struct { D3D_DRIVER_TYPE type; UINT flags; } tries[] = {
            { D3D_DRIVER_TYPE_UNKNOWN, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT },
            { D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT },
            { D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT },
            { D3D_DRIVER_TYPE_WARP, D3D11_CREATE_DEVICE_BGRA_SUPPORT } };
        for (const auto& t : tries) {
            const bool own = t.type == D3D_DRIVER_TYPE_UNKNOWN;
            if (own && !wanted) continue;
            hr = D3D11CreateDevice(own ? wanted.Get() : nullptr, t.type, nullptr, t.flags, levels, 2, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
            if (SUCCEEDED(hr)) break;
        }
        if (FAILED(hr)) { why = hex("D3D11-eszköz", hr); return hr; }
        // a libmpv dekódolószálai is ezt az eszközt használják
        if (ComPtr<ID3D11Multithread> mt; SUCCEEDED(ctx.As(&mt))) mt->SetMultithreadProtected(TRUE);
        ComPtr<IDXGIDevice1> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(hr = dev.As(&dxgi)) || FAILED(hr = dxgi->GetAdapter(&adapter)) || FAILED(hr = adapter->GetParent(IID_PPV_ARGS(&factory)))) {
            why = hex("DXGI", hr);
            return hr;
        }
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc)) && desc.VendorId != 0x1414) {   // 0x1414: a szoftveres megjelenítő
            char b[256] = {};
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, b, sizeof b - 1, nullptr, nullptr);
            name = b;
        }
        dxgi->SetMaximumFrameLatency(1);   // a kész kép a következő frissítéskor látszik, nem áll sorban
        if (FAILED(hr = DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&comp))) ||
            FAILED(hr = comp->CreateTargetForHwnd(window, FALSE /* a gyerekablakok mögé */, &mainTarget)) ||
            FAILED(hr = comp->CreateVisual(&mainRoot)) || FAILED(hr = comp->CreateVisual(&black)) || FAILED(hr = comp->CreateVisual(&film)) ||
            FAILED(hr = mainTarget->SetRoot(mainRoot.Get()))) {
            why = hex("DirectComposition", hr);
            return hr;
        }
        if (FAILED(hr = makeChain(8, 8, blackChain)) || FAILED(hr = makeChain(16, 16, chain))) { why = hex("képlánc", hr); return hr; }
        w = h = 16;
        // a fekete réteg: egy apró fekete kép az egész ablakra nagyítva
        for (int i = 0; i < 2; ++i) clear(blackChain.Get());
        const D2D_MATRIX_3X2_F big = scale(4096.0f, 4096.0f);
        black->SetContent(blackChain.Get());
        black->SetTransform(big);
        film->SetContent(chain.Get());
        film->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR);
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = 16;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        hr = dev->CreateTexture2D(&d, nullptr, &dummy);
        if (FAILED(hr)) why = hex("textúra", hr);
        return hr;
    }

    /** A page lap a képlánc mostani méretében; méretváltás után mindkettő újra kell. */
    ID3D11Texture2D* pageTarget(int i) {
        D3D11_TEXTURE2D_DESC d{};
        if (page[i]) page[i]->GetDesc(&d);
        const DXGI_FORMAT f = hdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
        if (static_cast<int>(d.Width) != w || static_cast<int>(d.Height) != h || d.Format != f) {
            d = {};
            d.Width = static_cast<UINT>(w);
            d.Height = static_cast<UINT>(h);
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = f;
            d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            for (int k = 0; k < 2; ++k) {
                page[k].Reset();
                pageReady[k] = false;
                if (FAILED(dev->CreateTexture2D(&d, nullptr, &page[k]))) return nullptr;
            }
        }
        return page[i].Get();
    }
    /** x-ig az Előtte, onnan az Utána lap a képláncba. false: a lapok nem ebben a méretben készültek. */
    bool showPages(double x) {
        ComPtr<ID3D11Texture2D> back;
        D3D11_TEXTURE2D_DESC a{}, b{};
        if (!pageReady[0] || !pageReady[1] || FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
        page[0]->GetDesc(&a);
        back->GetDesc(&b);
        if (a.Width != b.Width || a.Height != b.Height || a.Format != b.Format) return false;
        const UINT cut = std::min(b.Width, static_cast<UINT>(x * b.Width + 0.5));
        for (int i = 0; i < 2; ++i) {
            const D3D11_BOX box{ i ? cut : 0, 0, 0, i ? b.Width : cut, b.Height, 1 };
            if (box.right > box.left) ctx->CopySubresourceRegion(back.Get(), 0, box.left, 0, 0, page[i].Get(), 0, &box);
        }
        return true;
    }

    static D2D_MATRIX_3X2_F scale(float x, float y) {
        D2D_MATRIX_3X2_F m{};
        m._11 = x;
        m._22 = y;
        return m;
    }

    HRESULT makeChain(int cw, int ch, ComPtr<IDXGISwapChain1>& out, DXGI_ALPHA_MODE alpha = DXGI_ALPHA_MODE_IGNORE) {
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = static_cast<UINT>(cw);
        d.Height = static_cast<UINT>(ch);
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = 3;
        d.Scaling = DXGI_SCALING_STRETCH;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        d.AlphaMode = alpha;
        return factory->CreateSwapChainForComposition(dev.Get(), &d, nullptr, &out);
    }

    void setLayer(const std::vector<unsigned char>& px, int lw, int lh) {
        layerOn = false;
        if (px.empty() || px.size() < static_cast<size_t>(lw) * static_cast<size_t>(lh) * 4) return;
        if (!layerChain) {
            if (FAILED(makeChain(lw, lh, layerChain, DXGI_ALPHA_MODE_PREMULTIPLIED))) return;
        } else if ((lw != layerW || lh != layerH) && FAILED(layerChain->ResizeBuffers(3, static_cast<UINT>(lw), static_cast<UINT>(lh), DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
            layerChain.Reset();
            return;
        }
        layerW = lw;
        layerH = lh;
        ComPtr<ID3D11Texture2D> back;
        if (FAILED(layerChain->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
        ctx->UpdateSubresource(back.Get(), 0, nullptr, px.data(), static_cast<UINT>(lw) * 4, 0);
        back.Reset();
        layerOn = SUCCEEDED(layerChain->Present(0, 0));
    }

    void clear(IDXGISwapChain1* c) {
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11RenderTargetView> v;
        const float k[4] = { 0, 0, 0, 1 };
        if (FAILED(c->GetBuffer(0, IID_PPV_ARGS(&t))) || FAILED(dev->CreateRenderTargetView(t.Get(), nullptr, &v))) return;
        ctx->ClearRenderTargetView(v.Get(), k);
        c->Present(0, 0);
    }

    /** A képlánc mérete és színtere; a libmpv ezután újrarajzol bele. */
    HRESULT resize(int nw, int nh, bool wantHdr) {
        if (nw == w && nh == h && wantHdr == hdr) return S_OK;
        ctx->ClearState();
        HRESULT hr = chain->ResizeBuffers(3, static_cast<UINT>(nw), static_cast<UINT>(nh),
                                          wantHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM, 0);
        if (FAILED(hr)) return hr;
        if (wantHdr != hdr)
            if (ComPtr<IDXGISwapChain3> c3; SUCCEEDED(chain.As(&c3)))
                c3->SetColorSpace1(wantHdr ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        w = nw;
        h = nh;
        hdr = wantHdr;
        return S_OK;
    }
};

VideoSurface::~VideoSurface() { stop(); }

void VideoSurface::wake() {
    { std::lock_guard<std::mutex> l(m_); wake_ = true; }
    cv_.notify_all();
}

std::string VideoSurface::cardName() const {
    std::lock_guard<std::mutex> l(m_);
    return name_;
}

bool VideoSurface::running() const {
    std::lock_guard<std::mutex> l(m_);
    return ready_ && !failed_ && !lost_;
}

bool VideoSurface::start(HWND window, const aq_mpv::Api& api, aq_mpv::Handle* mpv, const LUID& card, std::string& why) {
    if (running() && card.LowPart == card_.LowPart && card.HighPart == card_.HighPart) return true;
    stop();
    card_ = card;
    ready_ = failed_ = lost_ = quit_ = wake_ = grabOk_ = false;
    grabPage_ = -1;
    split_ = -1;
    name_.clear();
    th_ = std::thread([this, window, &api, mpv, card] { run(window, api, mpv, card); });
    std::unique_lock<std::mutex> l(m_);
    cv_.wait(l, [this] { return ready_ || failed_; });
    why = why_;
    return !failed_;
}

void VideoSurface::place(bool on, const RECT& rect) {
    { std::lock_guard<std::mutex> l(m_); want_.on = on && rect.right > rect.left && rect.bottom > rect.top; want_.rect = rect; wake_ = true; }
    cv_.notify_all();
}
void VideoSurface::setHdr(bool on) {
    { std::lock_guard<std::mutex> l(m_); want_.hdr = on; wake_ = true; }
    cv_.notify_all();
}
bool VideoSurface::grab(int page, int waitMs) {
    std::unique_lock<std::mutex> l(m_);
    if (!ready_ || failed_ || lost_ || quit_) return false;
    grabPage_ = page;
    grabOk_ = false;
    ++grabSeq_;
    wake_ = true;
    cv_.notify_all();
    const bool done = cv_.wait_for(l, std::chrono::milliseconds(waitMs), [this] { return grabPage_ < 0 || failed_ || lost_ || !ready_; });
    grabPage_ = -1;
    ++grabSeq_;
    return done && grabOk_;
}
void VideoSurface::split(double x) {
    { std::lock_guard<std::mutex> l(m_); split_ = x; wake_ = true; }
    cv_.notify_all();
}
void VideoSurface::showOut(HWND window, int w, int h) {
    { std::lock_guard<std::mutex> l(m_); want_.out = window; want_.outW = std::max(16, w); want_.outH = std::max(16, h); wake_ = true; }
    cv_.notify_all();
}
void VideoSurface::layer(std::vector<unsigned char> bgra, int w, int h) {
    { std::lock_guard<std::mutex> l(m_); layer_ = std::move(bgra); layerW_ = w; layerH_ = h; ++layerSeq_; wake_ = true; }
    cv_.notify_all();
}
void VideoSurface::hideOut() {
    std::unique_lock<std::mutex> l(m_);
    if (!want_.out) return;
    want_.out = nullptr;
    wake_ = true;
    cv_.notify_all();
    cv_.wait(l, [this] { return !outHeld_ || failed_ || !ready_; });   // a rajzolószál elengedte az ablakot
}

void VideoSurface::stop() {
    if (!th_.joinable()) return;
    { std::lock_guard<std::mutex> l(m_); quit_ = true; }
    cv_.notify_all();
    th_.join();
    std::lock_guard<std::mutex> l(m_);
    ready_ = false;
}

void VideoSurface::run(HWND window, const aq_mpv::Api& api, aq_mpv::Handle* mpv, LUID card) {
    const auto finish = [this](bool ok, const std::string& why) {
        { std::lock_guard<std::mutex> l(m_); (ok ? ready_ : failed_) = true; why_ = why; outHeld_ = false; }
        cv_.notify_all();
    };
    Gpu g;
    std::string why;
    if (FAILED(g.create(window, card, why))) return finish(false, why);
    aq_mpv::RenderContext* rc = nullptr;
    {
        aq_mpv::D3d11Init init{ g.dev.Get() };
        aq_mpv::RenderParam p[] = { { aq_mpv::kApiType, const_cast<char*>("d3d11") }, { aq_mpv::kD3d11Init, &init }, { aq_mpv::kInvalid, nullptr } };
        if (const int r = api.render_context_create(&rc, mpv, p); r < 0) return finish(false, std::string("rajzolófelület: ") + api.error_string(r));
    }
    api.render_context_set_update_callback(rc, [](void* p) { static_cast<VideoSurface*>(p)->wake(); }, this);
    { std::lock_guard<std::mutex> l(m_); name_ = g.name; }
    finish(true, "");

    const auto render = [&](ID3D11Texture2D* tex, bool skip) {
        aq_mpv::D3d11Fbo fbo{ tex };
        int block = 0, sk = skip ? 1 : 0;
        aq_mpv::RenderParam p[] = { { aq_mpv::kD3d11Fbo, &fbo }, { aq_mpv::kBlockForTargetTime, &block }, { aq_mpv::kSkipRendering, &sk }, { aq_mpv::kInvalid, nullptr } };
        api.render_context_render(rc, p);
        // a libmpv az eszköz állapotát nem állítja vissza, a kép textúrája pedig nem maradhat bekötve
        g.ctx->ClearState();
    };
    const auto same = [](const Want& a, const Want& b) {
        return a.on == b.on && a.hdr == b.hdr && EqualRect(&a.rect, &b.rect) && a.out == b.out && a.outW == b.outW && a.outH == b.outH;
    };
    Want now;
    double lineNow = -1;   // az Előtte / Utána vonal, ahogy most látszik
    unsigned layerNow = 0;
    std::vector<unsigned char> layerPx;
    HRESULT bad = S_OK;
    while (SUCCEEDED(bad)) {
        Want w;
        int page;
        unsigned seq;
        double line;
        bool layered;
        int lw = 0, lh = 0;
        {
            std::unique_lock<std::mutex> l(m_);
            cv_.wait(l, [this] { return wake_ || quit_; });
            if (quit_) break;
            wake_ = false;
            w = want_;
            outHeld_ = outHeld_ || w.out;
            page = grabPage_;
            seq = grabSeq_;
            line = split_;
            layered = layerSeq_ != layerNow;
            if (layered) { layerPx = layer_; lw = layerW_; lh = layerH_; layerNow = layerSeq_; }
        }
        const bool frame = api.render_context_update(rc) & aq_mpv::kUpdateFrame;
        const bool moved = !same(w, now), any = w.on || w.out;
        // a film a nagyobbik helyen, a másik kijelzőn készül; a főablak akkor kicsinyítve mutatja
        const int rw = w.out ? w.outW : w.rect.right - w.rect.left, rh = w.out ? w.outH : w.rect.bottom - w.rect.top;
        if (page >= 0) {
            bool ok = w.on && !w.out;
            if (ok && FAILED(bad = g.resize(rw, rh, w.hdr))) break;
            if (ID3D11Texture2D* t = ok ? g.pageTarget(page) : nullptr) {
                render(g.dummy.Get(), false);   // más méret: a libmpv nem adhatja vissza a kész, régi színű képet
                render(t, false);
                g.pageReady[page] = true;
            }
            else ok = false;
            { std::lock_guard<std::mutex> l(m_); if (seq == grabSeq_) { grabPage_ = -1; grabOk_ = ok; } }
            cv_.notify_all();
        }
        if (!w.on || w.out || !g.pageReady[0] || !g.pageReady[1]) line = -1;
        const bool lined = line != lineNow || (line >= 0 && page >= 0);
        lineNow = line;
        if (any && (frame || moved || lined)) {
            if (FAILED(bad = g.resize(rw, rh, w.hdr))) break;
            if (line >= 0 && g.showPages(line)) {
                if (frame) render(g.dummy.Get(), true);   // álló kép: a két lap látszik, a kockát csak elfogyasztjuk
            } else {
                ComPtr<ID3D11Texture2D> back;
                if (FAILED(bad = g.chain->GetBuffer(0, IID_PPV_ARGS(&back)))) break;
                render(back.Get(), false);
            }
            if (const HRESULT hr = g.chain->Present(0, 0); deviceGone(hr)) { bad = hr; break; }
        } else if (frame) {
            render(g.dummy.Get(), true);   // a képkockát elfogyasztjuk, különben a lejátszás várna rá
        }
        if (!moved && !layered) continue;
        if (layered) g.setLayer(layerPx, lw, lh);
        if (w.out != now.out) {
            g.outFilm.Reset();
            g.outLayer.Reset();
            g.outRoot.Reset();
            g.outTarget.Reset();
            if (w.out && SUCCEEDED(g.comp->CreateTargetForHwnd(w.out, FALSE, &g.outTarget)) && SUCCEEDED(g.comp->CreateVisual(&g.outRoot)) &&
                SUCCEEDED(g.comp->CreateVisual(&g.outFilm)) && SUCCEEDED(g.comp->CreateVisual(&g.outLayer))) {
                g.outFilm->SetContent(g.chain.Get());
                g.outRoot->AddVisual(g.outFilm.Get(), FALSE, nullptr);
                g.outRoot->AddVisual(g.outLayer.Get(), TRUE, g.outFilm.Get());
                g.outTarget->SetRoot(g.outRoot.Get());
            }
        }
        if (g.outLayer) g.outLayer->SetContent(g.layerOn ? g.layerChain.Get() : nullptr);
        if (w.on != now.on) {
            g.mainRoot->RemoveAllVisuals();
            if (w.on) {
                g.mainRoot->AddVisual(g.black.Get(), FALSE, nullptr);
                g.mainRoot->AddVisual(g.film.Get(), TRUE, g.black.Get());
            }
        }
        if (w.on) {
            g.film->SetOffsetX(static_cast<float>(w.rect.left));
            g.film->SetOffsetY(static_cast<float>(w.rect.top));
            const D2D_MATRIX_3X2_F fit = Gpu::scale(static_cast<float>(w.rect.right - w.rect.left) / static_cast<float>(rw),
                                                    static_cast<float>(w.rect.bottom - w.rect.top) / static_cast<float>(rh));
            g.film->SetTransform(fit);
        }
        if (deviceGone(g.comp->Commit())) { bad = DXGI_ERROR_DEVICE_REMOVED; break; }
        now = w;
        if (!w.out) {
            { std::lock_guard<std::mutex> l(m_); if (!want_.out) outHeld_ = false; }
            cv_.notify_all();
        }
    }
    if (FAILED(bad)) {   // még a felszabadítás előtt: arra a libmpv hibával zárja a filmet, és az ablak ebből tudja, hogy nem a film a hibás
        { std::lock_guard<std::mutex> l(m_); lost_ = true; }
        cv_.notify_all();   // a grab ne várja ki az időkorlátot
    }
    api.render_context_set_update_callback(rc, nullptr, nullptr);
    api.render_context_free(rc);
    g.mainTarget->SetRoot(nullptr);
    g.outTarget.Reset();
    g.comp->Commit();
    if (FAILED(bad)) {
        finish(false, hex("a videókártya-eszköz megszűnt", bad));
    } else {
        { std::lock_guard<std::mutex> l(m_); outHeld_ = false; }
        cv_.notify_all();
    }
}

} // namespace aq_video