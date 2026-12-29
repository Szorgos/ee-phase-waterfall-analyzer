#pragma once
/**
 * @file video_window_win.hpp
 * @brief Videó az Aqulify windowsos ablakában: a libmpv képe a webes felület ALATT, a felület egy átlátszó lyukán át.
 *        Ugyanazt a felületet adja a lapnak, mint a linuxos ablak (video_window_linux.hpp): a parancsok és az események
 *        azonosak. A film vezérlése: video_film.hpp; a kép: video_surface_win.hpp; a könyvtár: video_mpv_load.hpp.
 *
 * - A könyvtár ellenőrzése és betöltése háttérszálon megy; amíg nem kész (vagy nincs meg), a lap szerint nincs
 *   lejátszókönyvtár, és minden más működik.
 * - A kép a hang láncának késéséhez igazodik, amelyet a motor közös memórián ad át (video_delay.hpp).
 * - Ha a lap újratöltődik vagy összeomlik, a film leáll.
 *
 * Minden hívás az ablak szálán jön. Naplóba útvonal nem kerül.
 */
#include <windows.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct ICoreWebView2Controller;

namespace aq_video {

/** Videófájl-választó; üres: mégsem. */
std::wstring pickVideoFile(HWND owner);

class VideoWindow {
public:
    /** emit: egy JSON-objektum a lapnak (window.aqVideoEvent), az ablak szálán; log: egy sor az ablak naplójába; extra: további
     *  libmpv-beállítások (a próbaprogramok így kapcsolják ki a hangot). */
    VideoWindow(HWND window, ICoreWebView2Controller* view, std::function<void(const std::string& json)> emit,
                std::function<void(const std::string& line)> log, const std::vector<std::pair<std::string, std::string>>& extra = {});
    ~VideoWindow();
    VideoWindow(const VideoWindow&) = delete;
    VideoWindow& operator=(const VideoWindow&) = delete;

    /** A lapba töltendő kód (minden betöltéskor): a húzott videófájlok jelzése és átadása. */
    static const char* pageScript();
    /** A lap hívása (a híd JSON-tömbje, egy objektummal: {"op": …}); a válasz JSON ("init": a képességek, különben null). */
    std::string call(const std::string& request);
    /** Az ablak tényleges teljes képernyős állapota. */
    void windowFullscreen(bool on);
    /** Másik kijelzőn vagy a kisablakban megy-e a kép (ilyenkor lejátszás közben az sem sötétülhet el). */
    bool onOtherScreen() const;
    /** A kisablakban épp megy-e a film; a changed a változásakor jön, az ablak szálán. */
    bool miniPlaying() const;
    void onMiniPlaying(std::function<void()> changed);
    /** A lap megszűnt vagy újratöltődik: a film leáll, a kép eltűnik. */
    void pageLost();
    /**
     * A letöltött videócsomag beállítása (video_package_win.hpp); a válaszok JSON-ok, az ablak szálán. Info: a csomag adatai és
     * állapota (missing, ready, damaged). Pick: fájlválasztó; az útvonalat a lap nem kapja meg. Install: az utoljára választott
     * fájl; siker után a könyvtár azonnal használható. Download: ugyanez a kiadótól letöltve; közben "package" események jönnek
     * a haladásról ({"got","total"} bájtban; "checking": a letöltés kész, az ellenőrzés fut). Cancel: a letöltés megszakítása.
     */
    void packageInfo(std::function<void(const std::string& json)> reply);
    std::string packagePick();
    void packageInstall(std::function<void(const std::string& json)> reply);
    void packageDownload(std::function<void(const std::string& json)> reply);
    void packageCancel();
    /** Fájlválasztó nélkül, a próbaprogramoknak. */
    void usePackage(const std::wstring& zip);
    /** Az ablak üzenetei, az eredeti kezelő után (méretezés, kijelzőváltozás). */
    void afterMessage(UINT msg);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace aq_video
