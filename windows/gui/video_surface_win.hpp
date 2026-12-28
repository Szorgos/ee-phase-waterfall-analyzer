#pragma once
/**
 * @file video_surface_win.hpp
 * @brief A film képe a Windows-ablakban: a libmpv D3D11-es rajzolófelülete saját képláncba rajzol, azt a DirectComposition
 *        a webes nézet ALÁ teszi. A webes felület a film fölött marad, egy átlátszó lyukon át látszik a kép.
 *
 * Rétegek az ablakban, alulról: fekete (a lyuk egy pillanatig megelőzheti a képet), a film, fölöttük az ablak
 * gyerekablakai (a WebView2). Másik kijelzőn ugyanaz a képlánc egy saját ablakban is látszik, a főablakban kicsinyítve.
 *
 * Minden rajzolás és minden DirectComposition-hívás a saját szálon fut; az ablak szála csak a kívánt állapotot adja át. A
 * felület megakadása így a képet nem érinti.
 */
#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include "mpv_api.hpp"

namespace aq_video {

class VideoSurface {
public:
    VideoSurface() = default;
    ~VideoSurface();
    VideoSurface(const VideoSurface&) = delete;
    VideoSurface& operator=(const VideoSurface&) = delete;

    /** A rajzolás indítása a window ablakban; megvárja, hogy kiderüljön, megy-e. Az ablak a stop()-ig él. */
    bool start(HWND window, const aq_mpv::Api& api, aq_mpv::Handle* mpv, std::string& why);
    /** false: nem indult el, vagy a videókártya-eszköz közben megszűnt (meghajtófrissítés, kihúzott kártya). */
    bool running() const;
    /** A film helye az ablak ügyfélterületén, valódi képpontban; on = false: nem látszik. */
    void place(bool on, const RECT& rect);
    /** A film a másik kijelző ablakában is (w × h képpont); a hideOut() után az ablak megszüntethető. */
    void showOut(HWND window, int w, int h);
    void hideOut();
    /** 10 bites PQ-kimenet (HDR-kijelző és HDR-film); különben a szokásos 8 bites. */
    void setHdr(bool on);
    void stop();

private:
    struct Gpu;
    struct Want {
        bool on = false, hdr = false;
        RECT rect{};
        HWND out = nullptr;
        int outW = 0, outH = 0;
    };
    void run(HWND window, const aq_mpv::Api& api, aq_mpv::Handle* mpv);
    void wake();

    std::thread th_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    bool wake_ = false, quit_ = false, ready_ = false, failed_ = false, outHeld_ = false;
    std::string why_;
    Want want_;
};

} // namespace aq_video