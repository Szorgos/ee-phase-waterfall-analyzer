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
#include <vector>

#include "mpv_api.hpp"

namespace aq_video {

class VideoSurface {
public:
    VideoSurface() = default;
    ~VideoSurface();
    VideoSurface(const VideoSurface&) = delete;
    VideoSurface& operator=(const VideoSurface&) = delete;

    /**
     * A rajzolás indítása a window ablakban, a card videókártyán (video_gpu_win.hpp); megvárja, hogy kiderüljön, megy-e. Ha már
     * fut, de másik kártyán, átköltözik. Ha a kártya nem indul, a rendszer alapértelmezettje jön. Az ablak a stop()-ig él.
     */
    bool start(HWND window, const aq_mpv::Api& api, aq_mpv::Handle* mpv, const LUID& card, std::string& why);
    /** A kért kártya; mindegy, hogy a rajzolás él-e még. */
    LUID card() const { return card_; }
    /** A kártya neve, amelyiken a kép tényleg készül; üres: szoftveres rajzolás. */
    std::string cardName() const;
    /** false: nem indult el, vagy a videókártya-eszköz közben megszűnt (meghajtófrissítés, kihúzott kártya). */
    bool running() const;
    /** A film helye az ablak ügyfélterületén, valódi képpontban; on = false: nem látszik. */
    void place(bool on, const RECT& rect);
    /** A film a másik kijelző ablakában is (w × h képpont); a hideOut() után az ablak megszüntethető. */
    void showOut(HWND window, int w, int h);
    void hideOut();
    /** Réteg a külön ablak képe fölé (a kisablak gombjai): BGRA, előszorzott, w × h; üres: nem látszik. */
    void layer(std::vector<unsigned char> bgra, int w, int h);
    /** 10 bites PQ-kimenet (HDR-kijelző és HDR-film); különben a szokásos 8 bites. */
    void setHdr(bool on);
    /** Előtte / Utána (Film::Host): a mostani kép a page lapra, megvárva; és a két lap mutatása x-ig, negatív x-nél ismét a film. */
    bool grab(int page, int waitMs);
    void split(double x);
    void stop();

private:
    struct Gpu;
    struct Want {
        bool on = false, hdr = false;
        RECT rect{};
        HWND out = nullptr;
        int outW = 0, outH = 0;
    };
    void run(HWND window, const aq_mpv::Api& api, aq_mpv::Handle* mpv, LUID card);
    void wake();

    LUID card_{};
    std::thread th_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    bool wake_ = false, quit_ = false, ready_ = false, failed_ = false, lost_ = false, outHeld_ = false, grabOk_ = false;   // lost_: menet közben szűnt meg az eszköz
    int grabPage_ = -1;      // ezt a lapot kéri az ablak szála (-1: kész)
    unsigned grabSeq_ = 0;   // hányadik kérés: a késve elkészült lap nem válaszolhat egy későbbi kérésre
    double split_ = -1;
    std::vector<unsigned char> layer_;
    int layerW_ = 0, layerH_ = 0;
    unsigned layerSeq_ = 0;
    std::string why_, name_;
    Want want_;
};

} // namespace aq_video