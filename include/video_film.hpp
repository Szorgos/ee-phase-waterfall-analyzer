#pragma once
/**
 * @file video_film.hpp
 * @brief Egy film vezérlése a libmpv-vel, ablakrendszer nélkül: megnyitás, tekerés, sávok, felirat, hibák, a hang láncának
 *        késése. A lap parancsait (video_open, video_cmd) hajtja végre, és az eseményeit adja; az ablak (rajzolás, kijelzők,
 *        párbeszédek) a Host visszahívásain át kapcsolódik. A linuxos (src/video_window_linux.cpp) és a windowsos ablak
 *        (windows/gui/video_window_win.cpp) is ezt használja: új beállítást csak itt kell megírni.
 *
 * A hang láncának késése (setChainDelay): ahol a rendszer nem tudja, mennyit késik a hang a lejátszó után (Windows, az
 * Equalizer APO alatti lánc), a kép ennyivel később jön (audio-delay). A felhasználó saját hangeltolása ehhez adódik.
 *
 * Minden hívás az ablak szálán jön; a Host::wake bármely szálról hívódhat, és a drain()-t kell az ablak szálán futtatnia.
 */
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "mini_json.hpp"
#include "mpv_api.hpp"

namespace aq_video {

/** A film képe a fekete csíkok nélkül, a tárolt kép képpontjaiban; w = 0: nincs mit levágni. */
struct Crop { int x = 0, y = 0, w = 0, h = 0; };

/** Az UTF-8 útvonal a rendszer saját formájában. */
inline std::filesystem::path u8Path(const std::string& p) { return std::filesystem::path(std::u8string(p.begin(), p.end())); }
inline std::string u8Text(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

/** A kisablak állása. Plain: nyitva van, de ezen az asztalon nem maradhat a többi ablak fölött. */
enum class Mini { Off, Plain, OnTop };

class Film {
public:
    struct Host {
        std::function<void(const std::string& json)> emit;          // esemény a lapnak
        std::function<void()> awake;                                // nem kötelező: a ticking() igaz lett, az időzítő induljon (az ablak szálán)
        std::function<void()> wake;                                 // a libmpv üzenete vár: drain() az ablak szálán
        std::function<bool()> ensureOutput;                         // a rajzolás előkészítése; false: nincs hová rajzolni
        // Nem kötelező. A film adatai már ismertek, a kép még nem indult: a rajzolás más videókártyára költözhet; false: nem megy
        std::function<bool(const std::string& codec, int width, int height)> pickOutput;
        // Nem kötelező. Él-e a rajzoló eszköz; ha megszűnt, a libmpv hibával zárja le a filmet, és azt újra kell nyitni
        std::function<bool()> outputAlive;
        std::function<std::string()> gpu;                           // nem kötelező: a dekódoló videókártya neve
        // Nem kötelező. Túl sok-e ennyi képpont másodpercenként a videókártya dekóderének: akkor a processzor dekódol
        std::function<bool(double pixelsPerSecond)> tooMuchForGpu;
        std::function<void(const std::string& id)> setScreen;       // "": az ablakban, különben a kijelző azonosítója
        std::function<bool()> onOtherScreen;                        // másik kijelzőn vagy a kisablakban megy-e a kép (ott a lap nem rajzol feliratot)
        std::function<void()> changed;                              // film nyílt vagy állt le: a kép helye változhat
        std::function<void()> finished;                             // nincs több film (a másik kijelző hamarosan bezárható)
        std::function<void(uint64_t token, const std::string& path)> thumbs;   // a most játszott film (0: nincs)
        std::function<std::string(const std::string& device)> audioDevice;     // a motor eszközneve -> libmpv-eszköznév
        // Nem kötelező. Az alapértelmezett kimenet biztosan virtuális hangkábel-e (a „Minden hang” híd bemenete): az elvett hang csak ide
        // térhet át a kért eszközről. Ha hiányzik vagy bizonytalan: false, a film nem szólalhat meg magától másik hangszórón
        std::function<bool()> defaultIsCable;
        std::function<std::pair<std::filesystem::path, bool>()> shotDir;       // pillanatképek mappája; second: a Képek-e
        std::function<void(const std::filesystem::path& file)> shotSaved;
        // Nem kötelező: a fekete csíkok megkeresése a háttérben; a válasz a cropFound(). Ha hiányzik, a csíklevágás nem választható
        std::function<void(uint64_t token)> findCrop;
        /**
         * Nem kötelező: az Előtte / Utána kép rajzolása; ha hiányzik, a vonal nem választható. A grab a mostani képet rajzolja a
         * 0. (Előtte) vagy az 1. (Utána) lapra, és legfeljebb kGrabMs-ig várja; false: nem ment. A split a két lapot mutatja, x-ig (0…1, balról) az
         * elsőt; negatív x: ismét a film látszik.
         */
        std::function<bool(int page)> grab;
        std::function<void(double x)> split;
        // Nem kötelező: az általános betűnévhez (sans-serif, serif, monospace) a rendszer valódi készletének neve; üres: nem ismert
        std::function<std::string(const std::string& generic)> font;
        bool audioFiles = false;                                    // tud-e fájlt választatni a filmhez (addAudioFile)
        /** Nem kötelező: a kisablak nyitása és zárása, a film megállása nélkül; a tényleges állást adja vissza. A kép és a gombok: video_mini.hpp. */
        std::function<Mini(bool on)> setMini;
        std::function<void(const std::string& text)> log;           // nem kötelező; film neve és útvonal nem kerül bele
        /**
         * Nem kötelező: a hang nem a libmpv kimenetén, hanem csövön megy ki (film_audio_pipe.hpp, macOS). Ilyenkor minden
         * indulás és ugrás álló filmmel történik: hold, ugrás, arm, és csak utána indul újra. Ahol nincs, semmi nem változik.
         */
        struct Audio {
            std::function<void()> hold;     // elhallgat, és a már úton lévő hang elvész
            std::function<void()> arm;      // üres út: a következő minta a film mostani helye
            std::function<void()> finish;   // a film végén: több hang nem jön
            std::function<bool()> done;     // minden hang kiszólt
            std::function<bool()> lost;     // elfogyott vagy elcsúszott a hang: újra össze kell hangolni
        } audio;
    };
    using Options = std::vector<std::pair<std::string, std::string>>;

    /** options: a rendszer saját libmpv-beállításai (ao, tanúsítványok…); crashMark: a jel fájlja, amíg film megy. */
    Film(Host host, Options options, std::filesystem::path crashMark);
    ~Film();
    Film(const Film&) = delete;
    Film& operator=(const Film&) = delete;

    /** A betöltött könyvtár; az ensure() előtt kell. */
    void setApi(const aq_mpv::Api& api) { api_ = api; haveApi_ = true; }
    bool haveApi() const { return haveApi_; }
    const aq_mpv::Api& api() const { return api_; }
    /** A libmpv-példány létrehozása (ha még nincs); false: nem jött létre. */
    bool ensure();
    aq_mpv::Handle* mpv() const { return mpv_; }
    /** A legutóbbi futás film közben állt le: gyorsítás nélkül indul (az ensure() előtt érvényes). */
    bool safeMode() const { return safe_; }

    void open(const ee_analyzer::json::Value& request);
    void command(const ee_analyzer::json::Value& request);
    /** A lap megszűnt vagy bezárul: leállás visszajelzés nélkül. */
    void abandon();
    /** A rajzoló eszköz megszűnt: a film ugyanonnan folytatódik egy új eszközön; false: nincs hol, vagy már többször megszűnt. */
    bool reopen();
    /** A rajzoló eszköz megszűnt: a film hibával leáll, a következő megnyitás újat kér. */
    void outputLost();
    /** A libmpv várakozó eseményei. */
    void drain();
    /** Időzített teendők; kb. 50 ms-onként, amíg a ticking() igaz. */
    void tick();
    /** Kell-e most az időzítő: tölt, megy, vagy van hátralévő teendő. Álló filmnél az utolsó művelet után 1 s-mal hamis; a Host::awake ébreszti. */
    bool ticking() const {
        const clock::time_point none{};
        return (token_ != 0 && (!loaded_ || (!paused_ && (!ended_ || endWaits_)) || jumping_)) || loadBy_ != none || startBy_ != none ||
               pagesAt_ != none || clock::now() < linger_;
    }
    bool busy() const { return token_ != 0 || posNext_ != clock::time_point{}; }
    static inline int slowSeekMs = 3000;   // ennél lassabb tekerés számít lassúnak (a teszt átírja)
    static constexpr int kJumpMs = 10000, kRetryMs = 3000;   // csövön menő hangnál: meddig vár egy ugrásra, és milyen sűrűn hangol újra
    /** Minden leáll; a rajzolókörnyezetet az ablak előtte már megszüntette. */
    void shutdown();

    uint64_t token() const { return token_; }
    bool loaded() const { return loaded_; }
    bool stopping() const { return stopping_ != 0; }
    const std::string& path() const { return path_; }
    double timePos() const { return dbl(prop("time-pos")); }

    /**
     * Külön hangfájl a betöltött filmhez (a párbeszéd az ablaké). A lap az "audiofile" eseményt kapja (ok); a motor az
     * "audiotrack" eseményből jegyzi meg az útvonalat, amelyet a következő megnyitásban ("audioFile") visszaad. Ha ott már
     * nem nyitható meg, a film a saját hangjával megy, és az "audiotrack" ezt mondja (missing).
     */
    void addAudioFile(const std::string& file);
    void clearAudioFile();      // vissza a film saját hangjára
    /** Ahol a hangfájl párbeszéde nyíljon: a mostani hangfájl, különben a film mellett (hálózati filmnél üres). */
    std::filesystem::path audioFolder() const;

    /** A felirat helye: ennyi képpontot takarnak alul a vezérlők, a kép magassága ugyanebben az egységben. */
    void setLift(double px, double height) { lift_ = px; height_ = height; applySubPos(); }
    /** A kép átkerült az ablak és a másik kijelző között. */
    void screenChanged() { if (mpv_) { chooseSubRenderer(); applySubPos(); } }

    /** A hang láncának késése másodpercben. Film közben nagyobb változásnál a mostani helyre újra összehangol. */
    void setChainDelay(double seconds);
    double chainDelay() const { return chain_; }
    /** Az ablak ennyivel később tud csak rajzolni (X11), ezért a hang is ennyivel később jön. Rajzolás közben is hívható. */
    void setDrawDelay(double seconds);
    static constexpr int kGrabMs = 2000;             // ha a rajzolószál bármiért áll, az ablak nem fagyhat le vele
    static constexpr int kSoundWaitMs = 200, kSoundRetryMs = 2500, kSoundTries = 6;   // elveszett hang: az első próba, a többi, és hány
    static constexpr double kResyncSeconds = 0.06;   // ekkora változástól ugrik; alatta a libmpv magától simul bele

    std::string prop(const char* name) const;
    void set(const char* name, const std::string& value) { if (mpv_) api_.set_property_string(mpv_, name, value.c_str()); }
    void cmd(std::initializer_list<std::string> args);
    void event(uint64_t token, const std::string& body);
    /** A képességekhez: a felhasználónak fontos kodekek közül a dekódolhatók, JSON-tömbként. */
    std::string decodersJson();
    /** Amit ez az ablak a videó alapjain túl tud (a video_host "features" mezője). "remember": a film megjegyzett beállításai; "channels": csatornamód;
     *  "loop": részlet ismétlése; "substyle": a feliratok kinézete; "sub2": második felirat;
     *  "substext": a teljes felirat olvasása (Thumbs::allLines); "audiofile": külön hangfájl, ahol az ablaknak van hozzá fájlválasztója; "mini": kisablak. */
    std::string featuresJson() const {
        return std::string("[\"remember\",\"channels\",\"loop\",\"substyle\",\"sub2\",\"substext\"") + (colorsUsable_ ? ",\"picture\"" : "") + (h_.findCrop ? ",\"crop\"" : "") + (colorsUsable_ && h_.grab && h_.split ? ",\"compare\"" : "") + (h_.audioFiles ? ",\"audiofile\"" : "") + (h_.setMini ? ",\"mini\"" : "") + "]";
    }

    /** A kisablak nyitása vagy zárása; az ablak saját „Vissza” gombja is ezt hívja. A tényleges állás a "mini" esemény. */
    void mini(bool on);
    Mini miniNow() const { return mini_; }
    /** A látható kép oldalaránya, a levágással és a forgatással együtt; amíg nem ismert, 16 : 9. */
    double pictureRatio() const;

    /** Előtte / Utána vonal az álló képen: balra a kép a színbeállítások nélkül. A válasz a "compare" esemény. */
    void compare(bool on, double x);
    /**
     * Használhatók-e a színek és az Előtte / Utána vonal. HDR-kimeneten nem: a libmpv skálája ott a jel fényességét sokszorozza
     * (fényerő +10: 100 helyett 263 nit). A beállított értékek megmaradnak, csak nem hatnak; a képességek listája is követi.
     */
    void setColorsUsable(bool on);
    /** Változott a kép helye vagy mérete: az Előtte / Utána kép újra elkészül. */
    void pictureMoved() { if (comparing_) comparePages(true); }
    /** A findCrop válasza. */
    void cropFound(uint64_t token, const Crop& c);

    static double dbl(const std::string& s);
    static std::string num(double v);
    static std::string quote(const std::string& s);
    static bool isUrl(const std::string& p) { return p.find("://") != std::string::npos; }

private:
    using clock = std::chrono::steady_clock;
    static constexpr std::array<const char*, 5> kAsk{ "time-pos", "audio-pts", "avsync", "frame-drop-count", "estimated-frame-number" };
    static constexpr uint64_t kShotReply = 7, kAudioReply = 8, kAskReply = 100, kLoadReply = 1000;   // a kLoadReply fölött minden betöltés más
    static constexpr double kLfeOff = -100;   // a mélysugárzó-csatorna alapállása: nincs a lekeverésben

    void onProperty(const aq_mpv::EventProperty& p);
    void onOpened();
    void onRestart();
    void onEnd(const aq_mpv::EventEndFile& e);
    void load();
    void finishLoad();
    void noPicture(const std::string& missing);
    void sendLoaded();
    void position();
    void answer(const aq_mpv::Event& e);
    std::string waiting(double pos, const std::string& audioPts);
    bool lostSource();
    bool decodable(const std::string& codec);
    bool slowH264();
    bool hasTrack(const char* type, const std::string& id);
    void chooseSubRenderer();
    void applySubPos();
    void applySecondSub();
    void applySubStyle();
    std::string fontName(const std::string& generic) const;
    void sendSubtitle();
    std::string audioTrack(const std::string& file);   // a külön hangfájl lejátszható sávja (üres: nincs)
    std::string ownAudio();
    void soundAgain();
    void audioAdded(bool ok);
    void dropAudioFiles(const std::string& keep);
    void applyMix();
    std::string mixFilter() const;       // a hangszűrő a mostani beállításokhoz; üres: nem kell
    std::string channelFilter() const;
    void startSound();
    void startNow();
    void applyMirror(bool on);
    void applyColors(bool on);
    void applyPeak();
    void settleColors();
    void applyCrop(const Crop& c);
    void applyRotation(int degrees);
    void redrawPaused();
    void sameFrame();
    bool geometryShown() const;
    void comparePages(bool both);
    void compareEnd();
    void applyLoop(double a, double b);
    void miniEvent();
    void loopTick();
    void rouse() { linger_ = clock::now() + std::chrono::seconds(1); if (h_.awake) h_.awake(); }
    std::string delay() const { return num(userDelay_ + draw_ - chain_); }
    void applyDelay() { set("audio-delay", delay()); }
    void setKey(const std::string& key, const ee_analyzer::json::Value& v);
    void stop(uint64_t token);
    void idle();
    void snapshot();
    void shotDone(bool ok);
    // csövön menő hang
    bool piped() const { return static_cast<bool>(h_.audio.arm); }
    void quiet() { if (piped()) h_.audio.hold(); }
    void jump(const std::string& to, const std::string& how, bool play);
    void landed();
    void resync() { if (loaded_ && !ended_ && !jumping_) jump("0", "relative+exact", !still()); }   // egy úton lévő ugrás úgyis összehangol
    bool still() const { return jumping_ ? !jumpPlay_ : paused_; }

    Host h_;
    Options options_;
    std::filesystem::path mark_;
    aq_mpv::Api api_;
    aq_mpv::Handle* mpv_ = nullptr;
    bool haveApi_ = false, safe_ = false;

    uint64_t token_ = 0, stopping_ = 0;
    std::string path_, title_, decoders_, hwdec_;
    bool startPaused_ = false, slowSeek_ = false, cpuOnly_ = false;
    int slowSeeks_ = 0;                  // egymás utáni lassú tekerések
    int reopened_ = 0;
    uint64_t loadReply_ = kLoadReply;
    int64_t entry_ = 0;               // a legutóbbi betöltés azonosítója a libmpv-ben (kLoading: még nincs meg; 0: nem ismert)
    int64_t started_ = 0;             // amelyik betöltés eseményei most jönnek
    bool ours() const { return entry_ == 0 || started_ == entry_; }   // különben egy korábbi film késve érkező eseménye
    static constexpr int64_t kLoading = -1;
    int wantAid_ = 0, wantSid_ = 0;   // a megnyitáskor kért sáv (0: a libmpv választ); a libmpv a választás előtt nem adja vissza
    int userAid_ = 0;                 // a film saját sávjai közül választott (0: a libmpv választ)
    struct Like { std::string lang, title; };
    Like likeAudio_, likeSub_;        // a sorozat másik részén választott nyelv; üres: nincs
    int likeTrack(const char* type, const Like& like);
    std::string device_, soundId_;    // a motor által kért kimenet, és a legutóbb szóló hangsáv (üres: a film még nem szólt)
    int soundTries_ = 0;              // hányszor próbáltuk visszahozni az elveszett hangot
    clock::time_point soundBy_{};     // ekkor nézzük meg (újra), szól-e
    std::string audioFile_, audioAsked_;   // a szóló és a most hozzáadott külön hangfájl
    uint64_t audioAskedFor_ = 0;
    bool loaded_ = false, ended_ = false, paused_ = false, webSubs_ = false;
    clock::time_point seekAt_{}, stillSince_{}, posNext_{}, loadBy_{};
    double lastPos_ = 0, seekTo_ = -1;
    double centerDb_ = 0, lfeDb_ = kLfeOff;
    clock::time_point startBy_{};         // a film egy tekerés végére vár az induláshoz, legfeljebb eddig
    std::string channels_ = "stereo";   // csatornamód; csak kétcsatornás hangnál hat
    double stillPos_ = -1;
    bool stillAudio_ = false;
    int sid2_ = -1;                   // a kért második felirat (-1: nincs)
    bool second_ = false;             // a második felirat be van kapcsolva a libmpv-ben
    struct SubLook { std::string style = "box", font = "sans", color = "#FFFFFF", edge = "none", box = "solid"; } look_;
    bool looked_ = false;             // a kinézet már eltért az alaptól
    std::string plainFont_, plainEdge_;   // a libmpv alapértékei (a betű valódi neve, ha az ablak tudja)
    double subPos_ = 100, lift_ = 0, height_ = 0;
    double chain_ = 0, userDelay_ = 0, draw_ = 0;
    std::array<double, 4> colors_{ 0, 0, 0, 1 };   // fényerő, kontraszt, telítettség (−50…50), gamma (0,5…2)
    bool cropWanted_ = false, cropKnown_ = false;
    Crop found_;                        // amit a keresés ennél a filmnél talált (cropKnown_)
    Crop crop_;                         // ami most a libmpv-nél van (w = 0: nincs levágás)
    int rotate_ = 0, rotateShown_ = 0;  // a kért forgatás, és a kirajzolt kép várt állása a film saját forgatásával együtt
    int redraws_ = 0;                   // álló képnél ennyiszer kérhető még újra ugyanaz a kocka
    bool colorsUsable_ = true, peakOff_ = false;   // peakOff_: a HDR-film csúcskeresése most ki van kapcsolva
    bool comparing_ = false, pagesBoth_ = false;
    Mini mini_ = Mini::Off;
    double compareX_ = 0;
    clock::time_point linger_{};        // eddig álló filmnél is jár az időzítő: az utolsó hely és kép még kimegy
    clock::time_point pagesAt_{};       // ekkor készül el újra az Előtte / Utána kép (0: naprakész)
    std::filesystem::path shotFile_;
    bool shotInPictures_ = false;
    std::array<std::string, 5> answers_;
    int asked_ = 0;
    bool askAgain_ = false;
    uint64_t askedFor_ = 0;
    // csövön menő hangnál: egy ugrás van úton, és utána menni fog-e; közben csak a legutóbb kért hely várakozik
    bool jumping_ = false, jumpPlay_ = false, endWaits_ = false;
    clock::time_point endCheck_{};    // egy ugrás után eddig kérdezzük, hogy a film a végén jár-e
    void atEnd();
    double loopA_ = -1, loopB_ = -1;  // részlet ismétlése (a libmpv sajátja a cső ürítését kihagyná)
    bool loopIn_ = false;             // a film a B előtt járt: ha eléri, az A-ra ugrik; a B mögé tekerve nem
    std::string nextTo_, nextHow_;
    clock::time_point jumpBy_{}, retryAt_{};
};

} // namespace aq_video
