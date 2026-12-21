/**
 * A linuxos ablak kis kijelzős döntései (aq_pi_window.hpp) – egységteszt.
 * Ellenőrzi: a kapcsolók és az AQULIFY_KIOSK értelmezését, a kis monitor határait (a gui5 küszöbével egyezően), a
 * teljes képernyő / Pi-nézet / rejtett kurzor döntést, az alap- és a legkisebb ablakméretet, az indító URL
 * query-jét, és a felület teljes képernyős kérésének kezelését.
 */
#include <cstdio>
#include <string>

#include "aq_pi_window.hpp"

int main() {
    using namespace aq_pi_window;
    int fail = 0;
    auto check = [&](bool cond, const char* what) {
        std::printf("  [%s] %s\n", cond ? "OK" : "HIBA", what);
        if (!cond) ++fail;
    };

    std::printf("=== [1] Kapcsolók ===\n");
    {
        const char* a0[] = { "aqulify-gui" };
        const Options o = parseOptions(1, a0, nullptr);
        check(!o.kiosk && !o.fullscreen && !o.windowed, "kapcsoló nélkül minden ki");
        const char* a1[] = { "aqulify-gui", "--kiosk" };
        check(parseOptions(2, a1, nullptr).kiosk, "--kiosk");
        const char* a2[] = { "aqulify-gui", "--fullscreen", "--windowed", "--ismeretlen" };
        const Options o2 = parseOptions(4, a2, nullptr);
        check(o2.fullscreen && o2.windowed && !o2.kiosk, "--fullscreen --windowed, az ismeretlen kapcsoló nem számít");
        check(parseOptions(1, a0, "1").kiosk, "AQULIFY_KIOSK=1");
        check(parseOptions(1, a0, "true").kiosk, "AQULIFY_KIOSK=true");
        check(!parseOptions(1, a0, "0").kiosk, "AQULIFY_KIOSK=0 nem kioszk");
        check(!parseOptions(1, a0, "").kiosk, "üres AQULIFY_KIOSK nem kioszk");
        const char* a3[] = { "aqulify-gui", nullptr };
        check(!parseOptions(2, a3, nullptr).kiosk, "nullptr argumentum nem omlik össze");
    }

    std::printf("=== [2] Kis monitor ===\n");
    check(isSmallMonitor(800, 480), "800×480 kicsi");
    check(isSmallMonitor(480, 800), "480×800 (álló) kicsi");
    check(isSmallMonitor(900, 540), "900×540 (határ) kicsi");
    check(!isSmallMonitor(901, 540), "901×540 nem kicsi");
    check(!isSmallMonitor(900, 541), "900×541 nem kicsi");
    check(!isSmallMonitor(1024, 600), "1024×600 nem kicsi");
    check(!isSmallMonitor(1280, 720), "1280×720 nem kicsi");
    check(!isSmallMonitor(0, 0), "ismeretlen méret nem kicsi");

    std::printf("=== [3] Döntés ===\n");
    {
        const Plan d = decide(Options{}, 1920, 1080);
        check(!d.fullscreen && !d.piMode && !d.hideCursor, "asztali monitor: semmi nem változik");
        check(d.minW == 1000 && d.minH == 640, "asztali monitor: a legkisebb méret 1000×640 marad");
        check(d.defaultW == 1480 && d.defaultH == 940, "asztali monitor: az alapméret 1480×940 marad");
        const Plan h = decide(Options{}, 1280, 720);
        check(!h.fullscreen && !h.piMode && h.minW == 1000 && h.minH == 640, "1280×720: változatlan");

        const Plan s = decide(Options{}, 800, 480);
        check(s.fullscreen && s.piMode && !s.hideCursor, "800×480 magától: teljes képernyő + Pi-nézet, kurzor marad");
        check(s.minW <= 800 && s.minH <= 480, "800×480: a legkisebb méret belefér a kijelzőbe");
        check(s.minW == 480 && s.minH == 320, "800×480: a legkisebb méret 480×320");
        check(s.defaultW == 800 && s.defaultH == 480, "800×480: az alapméret a kijelzőhöz igazodik");

        Options win; win.windowed = true;
        const Plan sw = decide(win, 800, 480);
        check(!sw.fullscreen && sw.piMode && sw.minW == 480, "800×480 --windowed: ablakban, de Pi-nézet és kis minimum");

        Options k; k.kiosk = true;
        const Plan kb = decide(k, 1920, 1080);
        check(kb.fullscreen && kb.piMode && kb.hideCursor, "--kiosk nagy monitoron is: teljes képernyő, Pi, rejtett kurzor");
        check(kb.minW == 480 && kb.minH == 320, "--kiosk: kis minimum");
        Options kw; kw.kiosk = true; kw.windowed = true;
        check(decide(kw, 800, 480).fullscreen, "--kiosk --windowed: a kioszk erősebb");

        Options f; f.fullscreen = true;
        const Plan fb = decide(f, 1920, 1080);
        check(fb.fullscreen && !fb.piMode && !fb.hideCursor && fb.minW == 1000, "--fullscreen nagy monitoron: csak teljes képernyő");

        const Plan unk = decide(Options{}, 0, 0);
        check(!unk.fullscreen && !unk.piMode && unk.minW == 1000, "ismeretlen monitor: asztali viselkedés");
    }

    std::printf("=== [4] Indító URL ===\n");
    {
        const std::string base = "file:///usr/share/aqulify/gui/gui_integrated_system.html";
        check(startUrl(base, decide(Options{}, 1920, 1080)) == base, "asztali: query nélkül");
        check(startUrl(base, decide(Options{}, 800, 480)) == base + "?mode=pi", "kis kijelző: ?mode=pi");
        Options k; k.kiosk = true;
        check(startUrl(base, decide(k, 1920, 1080)) == base + "?mode=pi&cursor=none", "kioszk: ?mode=pi&cursor=none");
        check(startUrl(base + "?x=1", decide(Options{}, 800, 480)) == base + "?x=1&mode=pi", "meglévő query után &");
    }

    std::printf("=== [5] A felület teljes képernyős kérése ===\n");
    {
        // A felület induláskor és nézetváltáskor küld: Pi-nézet → [true], asztali nézet → [false]
        const Plan small = decide(Options{}, 800, 480);
        check(small.piFullscreen, "kis kijelző: a teljes képernyő a Pi-tervé");
        check(fullscreenRequest("[false]", small.piFullscreen) == 0, "kis kijelző, Asztali nézet: kilépés");
        check(fullscreenRequest("[true]", small.piFullscreen) == 1, "kis kijelző, vissza a Pi-nézetbe: vissza");

        Options k; k.kiosk = true;
        const Plan kiosk = decide(k, 1920, 1080);
        check(kiosk.piFullscreen && fullscreenRequest("[false]", kiosk.piFullscreen) == 0, "kioszk, Asztali nézet: kilépés");

        // A hiba (2026-12-21): nagy monitoron --fullscreen + asztali nézet → a felület [false]-ja kiléptetett
        Options f; f.fullscreen = true;
        const Plan fs = decide(f, 1920, 1080);
        check(fs.fullscreen && !fs.piFullscreen, "--fullscreen nagy monitoron: teljes képernyő, de nem a Pi-tervé");
        check(fullscreenRequest("[false]", fs.piFullscreen) == -1, "--fullscreen + asztali nézet: a felület NEM lépteti ki");
        check(fullscreenRequest("[true]", fs.piFullscreen) == -1, "--fullscreen + kézi Pi-nézet: nincs teendő");
        Options fw; fw.fullscreen = true; fw.windowed = true;
        const Plan fsw = decide(fw, 800, 480);
        check(fsw.fullscreen && !fsw.piFullscreen, "kis kijelző --fullscreen --windowed: a --fullscreen-é, nem a Pi-tervé");

        const Plan desk = decide(Options{}, 1920, 1080);
        check(!desk.piFullscreen && fullscreenRequest("[true]", desk.piFullscreen) == -1,
              "asztali ablak, kézi Pi-nézet: nem vált teljes képernyőre");
        check(fullscreenRequest("[false]", desk.piFullscreen) == -1, "asztali ablak, asztali nézet: nincs teendő");
        check(fullscreenRequest("[]", true) == -1, "üres kérés: nincs teendő");
    }

    std::printf(fail ? "\n%d HIBA\n" : "\nMINDEN RENDBEN\n", fail);
    return fail ? 1 : 0;
}
