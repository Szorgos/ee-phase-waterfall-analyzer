/**
 * @file video_size_check.cpp
 * @brief Ablak és hang nélküli méretpróba a libmpv könyvtárral: páratlan és szélsőséges képméretek a kis képeknél (szoftveres
 *        rajzolás), a D3D11-es képnél és a pillanatképnél. A hivatalos könyvtár belső ellenőrzései leállítják a programot; a
 *        naplóba minden lépés ELŐTT kiíródik a méret, így az utolsó sor mutatja, mi váltotta ki.
 *
 *   video_size_check.exe <libmpv-2.dll> <film> <kis|kis-zimg|kep> <munkamappa>
 *     kis: a kis képek mostani beállításával; kis-zimg: a könyvtár alapbeállításával (a 0.42.0-nál ez áll le); kep: D3D11
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11_4.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../gui/video_mpv_load.hpp"
#include "video_film.hpp"

using Microsoft::WRL::ComPtr;
using namespace aq_mpv;

namespace {
Api api;
Handle* mpv = nullptr;
RenderContext* rc = nullptr;
bool fresh = false;

/** Vár az eseményre, közben a kész képkockákat a draw() veszi át. */
template <class Draw>
bool waitFor(int event, Draw&& draw, double seconds = 10) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        if (api.render_context_update(rc) & kUpdateFrame) { fresh = true; draw(); }
        const Event* e = api.wait_event(mpv, 0.005);
        if (e->id == event) return true;
        if (e->id == kEndFile) { std::printf("a film nem nyilt meg\n"); return false; }
    }
    return false;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 5) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::wstring mode = argv[3];
    const bool gpu = mode == L"kep";
    const std::filesystem::path dir = argv[4];
    std::string why;
    aq_video::quietRuntime(L"");
    if (aq_video::loadMpvLibrary(argv[1], aq_video::trustedLibs(), api, why) != aq_video::LibLoad::Ok) { std::printf("konyvtar: %s\n", why.c_str()); return 2; }
    mpv = api.create();
    for (const auto& [k, v] : { std::pair{ "config", "no" }, { "load-scripts", "no" }, { "terminal", "no" }, { "vo", "libmpv" }, { "ao", "null" }, { "pause", "yes" },
                                { "hr-seek", "no" }, { "keep-open", "yes" }, { "sid", "no" } })
        api.set_option_string(mpv, k, v);
    api.set_option_string(mpv, "hwdec", gpu ? "auto-safe" : "no");
    if (mode == L"kis" || gpu) api.set_option_string(mpv, "sws-allow-zimg", "no");
    if (api.initialize(mpv) < 0) return 2;

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (gpu) {
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                                     D3D11_SDK_VERSION, &dev, nullptr, &ctx))) { std::printf("nincs D3D11\n"); return 2; }
        D3d11Init init{ dev.Get() };
        RenderParam p[] = { { kApiType, const_cast<char*>("d3d11") }, { kD3d11Init, &init }, { kInvalid, nullptr } };
        if (api.render_context_create(&rc, mpv, p) < 0) return 2;
    } else {
        RenderParam p[] = { { kApiType, const_cast<char*>("sw") }, { kInvalid, nullptr } };
        if (api.render_context_create(&rc, mpv, p) < 0) return 2;
    }

    int w = 16, h = 16, drawn = 0;
    std::vector<unsigned char> px;
    const auto draw = [&] {
        int block = 0;
        if (gpu) {
            ComPtr<ID3D11Texture2D> t;
            D3D11_TEXTURE2D_DESC d{};
            d.Width = static_cast<UINT>(w);
            d.Height = static_cast<UINT>(h);
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = drawn % 2 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
            d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture2D(&d, nullptr, &t))) { std::printf("textura %dx%d nem jott letre\n", w, h); return; }
            D3d11Fbo f{ t.Get() };
            RenderParam p[] = { { kD3d11Fbo, &f }, { kBlockForTargetTime, &block }, { kInvalid, nullptr } };
            if (api.render_context_render(rc, p) < 0) std::printf("rajzolasi hiba %dx%d\n", w, h);
            ctx->ClearState();
        } else {
            int size[2] = { w, h };
            size_t stride = static_cast<size_t>(w) * 4;
            px.resize(stride * static_cast<size_t>(h));
            RenderParam p[] = { { 17, size }, { 18, const_cast<char*>("rgb0") }, { 19, &stride }, { 20, px.data() }, { kBlockForTargetTime, &block }, { kInvalid, nullptr } };
            if (api.render_context_render(rc, p) < 0) std::printf("rajzolasi hiba %dx%d\n", w, h);
        }
        ++drawn;
    };
    const std::string film = aq_video::u8Text(argv[2]);
    const char* load[] = { "loadfile", film.c_str(), nullptr };
    std::printf("megnyitas 16x16\n");
    if (api.command(mpv, load) < 0 || !waitFor(kPlaybackRestart, draw)) return 3;
    const auto get = [&](const char* k) { char* s = api.get_property_string(mpv, k); const std::string r = s ? s : "-"; if (s) api.free(s); return r; };
    std::printf("film %sx%s, %s, dekodolas %s\n", get("width").c_str(), get("height").c_str(), get("video-params/pixelformat").c_str(), get("hwdec-current").c_str());

    std::vector<std::pair<int, int>> sizes;
    for (int a : { 1, 2, 3, 5, 9, 16, 17, 31, 63, 64, 65, 127, 128, 143, 144, 255, 256, 257, 333, 341, 479, 511, 600, 639, 641, 853, 1023, 1279, 1366, 1535, 1917, 1920 })
        for (int b : { 1, 2, 7, 64, 107, 143, 144, 145, 192, 256, 337, 338, 399, 719, 1079, 1080 }) sizes.emplace_back(a, b);
    int shots = 0, bad = 0;
    for (size_t i = 0; i < sizes.size(); ++i) {
        w = sizes[i].first;
        h = sizes[i].second;
        std::printf("%dx%d\n", w, h);
        draw();   // a mostani kocka az uj meretben, ahogy atmeretezeskor
        if (i % 7 == 0) {   // tekeres utan uj kocka ebben a meretben, ahogy a kis kepnel
            const std::string at = std::to_string(0.5 * static_cast<double>(i % 6));
            const char* c[] = { "seek", at.c_str(), "absolute+keyframes", nullptr };
            if (api.command(mpv, c) < 0 || !waitFor(kPlaybackRestart, draw, 5)) { std::printf("a tekeres nem fejezodott be\n"); ++bad; }
        }
        if (gpu && i % 40 == 0) {
            const std::string f = aq_video::u8Text(dir / ("meret-" + std::to_string(i) + ".png"));
            std::printf("pillanatkep\n");
            const char* c[] = { "screenshot-to-file", f.c_str(), i % 80 ? "video" : "subtitles", nullptr };
            std::error_code ec;
            if (api.command(mpv, c) < 0 || !std::filesystem::exists(aq_video::u8Path(f), ec)) { std::printf("a pillanatkep nem keszult el\n"); ++bad; }
            else ++shots;
            std::filesystem::remove(aq_video::u8Path(f), ec);
        }
    }
    api.render_context_free(rc);
    api.terminate_destroy(mpv);
    std::printf("KESZ: %zu meret, %d rajzolas, %d pillanatkep, %d hiba\n", sizes.size(), drawn, shots, bad);
    return bad ? 1 : 0;
}
