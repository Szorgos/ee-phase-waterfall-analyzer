#pragma once
/**
 * @file video_mini_win.hpp
 * @brief A videó kisablaka Windowson: keret nélküli, mindig felül lévő ablak. A film képét és a gombok rétegét a VideoSurface teszi
 *        bele, ugyanabba a DirectComposition-fába, így mozgatáskor nem csúszhatnak el egymástól. Csak az ablak szála használja.
 *
 * A mozgatást és a méretezést a rendszer végzi (WM_NCHITTEST), az arányt a WM_SIZING tartja. A gombok az egér mozdulatára jönnek
 * elő, és maguktól eltűnnek. A közös rész (rajz, helyek, megjegyzett hely): video_mini.hpp.
 */
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "video_mini.hpp"

namespace aq_video {

class MiniWindow {
public:
    struct Host {
        std::function<void(mini::Button)> press;                                   // megnyomott gomb; Escnél és bezáráskor Back. Az ablakot is megszüntetheti
        std::function<bool(UINT msg, WPARAM w)> key;                               // más billentyű: a lapé; true: elfogyasztotta
        std::function<void(int w, int h)> resized;                                 // más méretű kép kell
        std::function<void(std::vector<uint8_t> bgra, int w, int h)> layer;        // a gombok rétege; üres: nem látszik
        std::function<void()> moved;                                               // a felhasználó letette: másik kijelzőre is kerülhetett
    };
    /** owner: az Aqulify ablaka (melyik kijelzőn nyíljon); placeFile: a megjegyzett hely. */
    MiniWindow(HWND owner, double ratio, const mini::Look& look, std::filesystem::path placeFile, Host host);
    ~MiniWindow();
    MiniWindow(const MiniWindow&) = delete;
    MiniWindow& operator=(const MiniWindow&) = delete;

    /** nullptr: nem jött létre. */
    HWND window() const;
    int width() const;
    int height() const;
    double ratio() const;
    /** A film oldalaránya és állása; rajzolás csak akkor, ha látszik rajta változás. */
    void update(double ratio, const mini::Look& look);
    /** Változtak a kijelzők: az ablak nem maradhat olyan helyen, ahol már nem látszik. */
    void displayChanged();

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

namespace mini {
/** Méretezés közben a húzott szélhez igazítva tartja az arányt (WM_SIZING); least: a hosszabb oldal legkisebb mérete. */
void keepRatio(RECT& r, WPARAM edge, double ratio, int least);
/** Egy sor szöveg fedettsége a rendszer betűjével. */
Mask textMask(const std::string& utf8, int pixelSize);
} // namespace mini

} // namespace aq_video
