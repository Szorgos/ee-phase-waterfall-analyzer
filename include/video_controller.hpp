#pragma once
/**
 * @file video_controller.hpp
 * @brief Videó a lejátszási sorban, motoroldal: a képet a felület (a saját ablakában, libmpv-vel) játssza le, a motor a
 *        sort, a parancsokat és az állapotot tartja.
 *
 * - A gazda („host”) az a helyi, a helyi kulccsal azonosított felület, amely utoljára jelentette be, hogy videót tud
 *   játszani (video_host). A film útvonala csak neki megy ki, egyetlen kapcsolatra; naplóba, állapotüzenetbe és
 *   hibajelentésbe soha.
 * - Üzenetek: a gazdának video_open és video_cmd; tőle video_event (loaded, position, stopped, ended, error). Minden
 *   esemény a megnyitás jelét (token) viszi; a régi jelű esemény kiesik. Ugyanaz a film újra megnyitva új jelet kap.
 * - A leállás akkor kész, ha a gazda visszajelezte (stopped / ended / error), vagy a kapcsolata megszűnt. A sor a zenét
 *   csak ezután indítja (waitStopped), így a kettő nem szól egyszerre.
 * - Amit az ablak a videó alapjain túl tud, azt a video_host "features" listája mondja meg (régi ablaknál hiányzik). A
 *   "remember": a film megjegyzett beállításait a megnyitásban (video_open "settings") veszi át; aki nem ismeri, annak nem
 *   küldjük, és az állapotban sem szerepelnek. Az "audiofile": a film külön hangfájlját is (video_open "audioFile").
 * - A tényleges megjelenést (teljes képernyő, kijelző) a gazda "view" eseménye mondja meg; az állapotban ez áll, nem a kérés.
 * - Éjszakai mód (prefs.night): a motor az élő láncra teszi (Config::night), amíg film van megnyitva; a film vége, a
 *   leállás és a hiba kikapcsolja. A sor a zenét csak ezután indítja.
 * - Ha a gazda eltűnik, kHostGraceMs-ig visszatérhet ugyanazzal a tétellel (a video_host "token" mezője); utána a videó
 *   leálltnak számít, a helye megmarad.
 *
 * Zárak: minden hívás bármely szálról jöhet; a visszahívások a saját zár nélkül futnak. A waitStopped nem hívható arról a
 * szálról, amely a gazda üzeneteit kézbesíti (a híd szála): azon azonnal visszatér.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "mini_json.hpp"
#include "play_queue.hpp"

namespace ee_analyzer::player {

/**
 * A helyben megnyitott videófájlok: azonosító („v_” + az útvonal kivonata) -> útvonal, cím, hossz, ahol a film
 * abbamaradt, és ahogy a felhasználó nézte (sávok, arány, forgatás, igazítások). A sor csak az azonosítót látja.
 * Mentés: videos.json (csak ezen a gépen; útvonalakat tartalmaz).
 */
class VideoStore {
public:
    using Save = std::function<void(const std::string& doc)>;
    using Settings = std::map<std::string, std::string>;   // kulcs -> ellenőrzött JSON-érték
    static constexpr size_t kMaxItems = 500;          // a legrégebben használt esik ki
    static constexpr double kMinResumeSeconds = 30;   // ennél korábbról nincs folytatás
    static constexpr double kEndFraction = 0.95;      // a film végéhez közel (stáblista) sincs

    explicit VideoStore(Save save = nullptr) : save_(std::move(save)) {}
    /**
     * A zenetár filmjei: azonosítóból útvonal (false: nem az övé). Ezek megnyitás nélkül is kérhetők, de a mentett listába csak
     * akkor kerülnek, amikor a film tényleg elindult (started). Indulás előtt hívandó; a saját zár nélkül hívódik.
     */
    void setLibrary(std::function<bool(const std::string& id, std::string& path)> f) { library_ = std::move(f); }
    /** A film hossza a zenetárból (0: nem ismert); a saját zár nélkül hívódik. */
    void setLibraryLength(std::function<double(const std::string& id)> f) { libraryLength_ = std::move(f); }
    /** A film betöltődött: ha még nem volt a listában (a zenetárból jött), bekerül az elejére. */
    void started(const std::string& id);

    /** Videófájl-e a kiterjesztése alapján. */
    /** Hálózati cím felvétele (isVideoUrl); nem mentődik, és a címét csak a lejátszó kapja meg. Hiba: "bad_url". */
    bool addUrl(const std::string& url, QueueItem& item, std::string* error);
    static bool isVideoPath(const std::string& path);
    static bool isVideoId(const std::string& id) { return id.rfind("v_", 0) == 0; }

    /** Felvétel a sorhoz; false: nem létező vagy nem videófájl (error: "file" / "not_video"). */
    bool add(const std::string& path, QueueItem& item, std::string* error);
    bool resolve(const std::string& id, std::string& path) const;
    /** Egy már ismert videó a sorhoz (távolról is kérhető: útvonal nem kell hozzá; a jogot a hívó nézi); false: ismeretlen azonosító. */
    bool item(const std::string& id, QueueItem& out) const;
    /** Hálózati cím-e (ez csak a program futása alatt él, listába nem menthető). */
    bool isUrl(const std::string& id) const;
    /** Egy film mappájának (filmFolder) többi filmje tételként. Ezek is lejátszhatók, de a „legutóbb megnyitottak” közé csak elinduláskor kerülnek. */
    PlayQueue::Beside beside(const FilmFolder& f);
    static constexpr size_t kMaxBeside = 200;
    /** A már megnyitott film hossza és megjegyzett helye (mp); ismeretlennél nem ír semmit. */
    void known(const std::string& id, double& duration, double& position) const;
    /** {"type":"video_paths","items":[{id, path}]}: csak a gazdának mehet ki. Hálózati cím és ismeretlen azonosító kimarad. */
    std::string pathsJson(const std::vector<std::string>& ids) const;
    static constexpr size_t kMaxPaths = 100;
    /** A legutóbb megnyitott videók üzenete ("video_list"), útvonal és mappanév nélkül. Megnézi, megvannak-e a fájlok
     *  (hálózati meghajtónál lassú lehet): a híd szálán ne hívd. */
    std::string listJson() const;
    static constexpr size_t kMaxListed = 200;
    /** Ahol a film abbamaradt (0: az elejétől). */
    double resumeAt(const std::string& id) const;
    /** A hely megjegyzése (a határokon kívül: törlése). Kikapcsolt folytatásnál nem csinál semmit. */
    void remember(const std::string& id, double position, double duration);
    void forget(const std::string& id) { remember(id, 0.0, 0.0); }
    /** A film a végére ért: a helye törlődik, és megnézett lesz (kikapcsolt folytatásnál nem jegyezzük meg). */
    void finished(const std::string& id);
    /** A „megnézve” jelölés: tartós, és nem csak a legutóbb megnyitottakra szól. Bekapcsolva a megjegyzett hely törlődik. Hálózati címhez nincs. */
    void setWatched(const std::vector<std::string>& ids, bool on);
    static constexpr size_t kMaxWatched = 20000;     // a legrégebbi jelölés esik ki
    /** A következő megnyitás az elejéről induljon, a megjegyzett hely helyett. Egyszer hat; üres: visszavonva. */
    void startOver(const std::string& id);
    /** Megnyitáskor: honnan induljon (resumeAt, vagy 0, ha startOver volt). fromStart: az utóbbi. */
    double startAt(const std::string& id, bool& fromStart);
    /** Amit a filmek listája egy filmről tud. rank: 1 a legutóbb megnyitott, 0: nem volt (vagy már kiesett); watched: mikor lett megnézve (0: nem). */
    struct State { double duration = 0.0, position = 0.0; size_t rank = 0; int64_t watched = 0; };
    std::map<std::string, State> states() const;
    /** Nő, ha a states() érdemben változott: megnézve, új hossz, film indult vagy állt le. A hely lejátszás közbeni mentése nem számít. */
    uint64_t filmsRev() const { return filmsRev_.load(); }
    void filmStopped() { ++filmsRev_; }
    /** A film megjegyzett beállításai; az alapértékűek hiányoznak. A felhasználó ezeket látja és a lapon visszaállíthatja. */
    Settings settings(const std::string& id) const;
    void setSettings(const std::string& id, const Settings& s);
    /** A filmhez választott külön hangfájl útvonala; üres: a film saját hangja. */
    std::string audioFile(const std::string& id) const;
    void setAudioFile(const std::string& id, const std::string& path);
    /** Egy választott hangsáv vagy felirat: a nyelve és a neve, mert a sorszáma részenként más lehet. off: kikapcsolt felirat. */
    struct Voice {
        std::string lang, title;
        bool off = false;
        bool empty() const { return !off && lang.empty() && title.empty(); }
    };
    /**
     * Sorozat (sameSeries) részén választott hang vagy felirat: a többi része is ezt kapja, ha ahhoz nincs saját. Üres: nincs választás. Hálózati címnél nem
     * jegyzi meg. Ha a fájlnévben csak sorszám van („01 Cím”), a sorozatot a mappa jelenti.
     */
    void setSeriesVoice(const std::string& id, bool audio, const Voice& v);
    Voice seriesVoice(const std::string& id, bool audio) const;
    static constexpr size_t kMaxSeries = 50;
    /** A folytatás ki-be kapcsolása; kikapcsoláskor a megjegyzett helyek is törlődnek. */
    void setResume(bool on);
    bool resume() const;
    /** Az éjszakai mód kapcsolója: az egész programra szól, és megmarad. */
    void setNight(bool on);
    bool night() const;
    /** A feliratok kinézete, az egész programra: a video_set "sub…" kulcsai, mindig mind az öt. A négy részlet csak "custom" stílusnál hat. */
    Settings subtitleStyle() const;
    /** Egy ellenőrzött érték (JSON) beállítása; false: nem változott. */
    bool setSubtitleStyle(const std::string& key, const std::string& value);

    bool load(const std::string& doc);
    std::string doc() const;

private:
    struct Entry {
        std::string id, path, title;
        double duration = 0.0, position = 0.0;
        Settings settings;
        std::string audioFile;
        bool url = false;   // hálózati cím: csak a memóriában él, mert jelszó vagy kulcs is lehet benne
    };
    std::string docLocked() const;
    void saveLocked() { if (save_) save_(docLocked()); }
    void watchLocked(const std::string& id, bool on);
    Entry* findLocked(const std::string& id);

    mutable std::mutex m_;
    Save save_;
    std::function<bool(const std::string&, std::string&)> library_;
    std::function<double(const std::string&)> libraryLength_;
    std::map<std::string, int64_t> watched_;          // azonosító -> mikor (Unix-idő, s)
    std::string fromStart_;
    std::atomic<uint64_t> filmsRev_{ 0 };
    std::vector<Entry> items_;   // elöl a legutóbb használt
    std::vector<std::pair<std::string, std::string>> beside_;   // a legutóbb kért mappa filmjei: azonosító, útvonal (a sor újraindítás után is ismerje)
    struct Series { std::string title, dir; Voice audio, sub; };   // dir: csak ha a névben nincs sorozatnév
    static bool ofSeries(const Series& s, const std::string& path);
    std::vector<Series> series_;   // elöl a legutóbb használt; title: egy része
    bool resume_ = true;
    bool night_ = false;
    Settings subStyle_;                               // ami eltér az alapértéktől
};

class VideoController final : public QueueOutput {
public:
    struct Config {
        /** Üzenet egyetlen kapcsolatnak (a gazdának). */
        std::function<void(uint64_t client, const std::string& text)> send;
        /** Videó indítása előtt: a többi hangforrás (rádió, külső lejátszó) leállítása. */
        std::function<void()> beforePlay;
        /** A videó hangja megállt (szünet, leállítás): a DSP-láncban maradt hang elhalkítása és ürítése. */
        std::function<void()> silenced;
        /** A film véget ért, illetve nem játszható (fatal: a rendszerből hiányzik valami, a következő sem menne). */
        std::function<void(uint64_t token)> ended;
        std::function<void(uint64_t token, bool fatal)> failed;
        /** A DSP-lánc bemenetének csúcsa az előző hívás óta (1,0 = teljes kivezérlés); hiányozhat. */
        std::function<double()> inputPeak;
        /** Az éjszakai mód be- és kikapcsolása az élő láncon, változáskor; nélküle a mód nem kérhető ("features": nincs "night"). */
        std::function<void(bool on)> night;
        /** Az éjszakai mód kapcsolta-e be a Limitert. */
        std::function<bool()> nightLimiter;
        /** A hangkimenet neve, ahová a gazda játsszon. */
        std::string device = "aqulify_sink";
        /** Ha van, minden megnyitáskor ez adja a kimenet nevét (Windows: a választott végpont; üres: az alapértelmezett). */
        std::function<std::string()> deviceNow;
        /**
         * Ha van: miért nem szólhat most film ezen a gépen (hibakód; üres: szólhat). Megnyitáskor és menet közben is számít: a
         * szóló film leáll. macOS: aktív keresztváltónál a film teljes sávot adna minden hangszóróra ("crossover").
         */
        std::function<std::string()> refuse;
    };
    static constexpr int kHostGraceMs = 1500;     // ennyi idő után számít leálltnak, ha a gazda kapcsolata megszűnt
    static constexpr int kSilentMs = 2500;        // élő, de néma gazda: az állapot ezután „nem játszik”
    static constexpr int kOpenTimeoutMs = 30000;  // eddig kell betöltenie a filmet
    static constexpr int kSettingsMs = 1000;      // ennyivel az utolsó változás után mentődik egy beállítás (húzott csúszka)
    static constexpr int kSaveEveryMs = 10000;    // a folytatás helyének mentése lejátszás közben
    static constexpr int kPeakSettleMs = 1000;    // indulás és sávváltás után ennyivel később számít a csúcs (addig a régi hang is szólhat)

    VideoController(VideoStore& store, Config cfg) : store_(store), cfg_(std::move(cfg)) {}
    ~VideoController() override;

    // ---- a híd felől
    /** video_host / video_event / video_paths a client kapcsolatról (a híd csak helyi, kulccsal azonosított kliensét adja át). */
    void hostMessage(uint64_t client, const std::string& type, const json::Value& msg);
    /** Egy kapcsolat megszűnt. */
    void hostGone(uint64_t client);
    /** video_set bármely klienstől: {"key", "value"}; a hibás kulcs vagy érték hatástalan. */
    void set(const json::Value& msg, bool remote);
    /** A felhasználó a Kompresszorhoz nyúlt: ha épp az éjszakai mód szól, az kikapcsol. A saját beállítása elé hívandó. */
    void compressorTouched();
    /** A video_state üzenet; útvonal nincs benne, a külön hangfájl neve is csak a helyi felületnek megy (remote: false); guest: a film, a sávok és a fejezetek címe nélkül. A version minden látható változáskor nő (a hely nem számít annak). */
    std::string stateJson(bool remote = false, bool guest = false) const;
    uint64_t version() const { return version_.load(); }

    /** "video_list" kérés (a híd távolról csak rendszergazdától adja át): a válasz saját szálon készül, és a send visszahívással megy ki. */
    void sendList(uint64_t client);

    /** Más hang indul a gépen (rádió, fájl): a videó leáll. A híd szálán nem vár, máshol a visszajelzésig. */
    void stopForOther();

    // ---- QueueOutput
    bool canOpen(std::string* error) const override;
    bool open(const std::string& path, const QueueItem& item, uint64_t token, std::string* error) override;
    void stop() override;
    void seek(double seconds) override;
    void command(const std::string& action, double value) override;
    uint64_t currentToken() const override;
    bool hasTrack() const override;
    double position() const override;
    media::Info info() const override;
    void dropPrefetched() override {}
    /** A sor nem tudott videót indítani (pl. nincs nyitott ablak): az állapotban minden kliens látja az okát. */
    void nothingOpened(const QueueItem& item, const std::string& error, size_t count) override;
    bool running() const override;
    bool waitStopped(int ms) override;
    void queueTick() override;
    /** Csak ismert hosszú, megnyílt filmnél, és ha az ablak tudja ("loop" a features listában). Nem jegyezzük meg a filmhez. */
    bool setLoop(double a, double b) override;
    bool loopPoints(double& a, double& b) const override;

private:
    using clock = std::chrono::steady_clock;
    enum class St { Idle, Opening, Playing, Paused, Ended, Error };
    struct Host {
        uint64_t client = 0;
        bool ready = false;
        std::string mpv;
        std::vector<std::string> decoders, features;
        std::string screensJson = "[]";
        std::vector<std::string> screenIds;
    };
    struct Out {                       // a zár elengedése után végrehajtandó
        std::vector<std::pair<uint64_t, std::string>> msgs;
        bool silenced = false;
        uint64_t endedTok = 0, failedTok = 0;
        bool fatal = false;
    };
    void run(Out& o);                  // a zár nélkül
    void syncNight();                  // a zár nélkül: az éjszakai mód az élő láncon a film állapotához igazodik
    /** Szól vagy szólhat-e film: a leállítás visszajelzéséig igen, de a végigment film leállítása már nem számít. */
    bool filmLocked() const { return (stopping_ != 0 && stoppingFilm_) || (token_ != 0 && st_ != St::Error && st_ != St::Ended); }
    void listThreadLocked();           // a listM_ alatt: a listákat készítő szál indítása
    Host* hostLocked(uint64_t client);
    Host* bestHostLocked();
    static bool can(const Host& h, const char* feature) { return std::find(h.features.begin(), h.features.end(), feature) != h.features.end(); }
    void cmdLocked(Out& o, const std::string& body);
    void stopLocked(Out& o, const char* error = "");
    void ackLocked();                  // a leállítás visszaigazolva
    void bumpLocked() { version_.fetch_add(1); }
    void peakLocked();                 // túlment-e a lekevert hang a teljes kivezérlésen
    void restartPeakLocked() { tooLoud_ = false; peakFrom_ = clock::now() + std::chrono::milliseconds(kPeakSettleMs); }
    double positionLocked() const;
    void rememberLocked();
    void saveSettingsLocked();         // a film megjegyzett beállításai a tárba
    void eventLocked(uint64_t client, const json::Value& msg, Out& o);
    void hostInfoLocked(uint64_t client, const json::Value& msg, Out& o);
    void failLocked(Out& o, const std::string& code, const std::string& codec);
    static const char* stName(St s);

    VideoStore& store_;
    Config cfg_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::atomic<uint64_t> version_{ 1 };
    std::atomic<std::thread::id> hostThread_{};

    std::vector<Host> hosts_;          // hátul a legutóbb jelentkezett
    // a mostani tétel
    St st_ = St::Idle;
    uint64_t client_ = 0;              // aki játssza (0: a kapcsolata megszűnt, a türelmi időben)
    uint64_t token_ = 0;                // a megnyitás jele a gazdának: minden megnyitásnál új
    uint64_t uid_ = 0;                  // a tétel jele a sornak (currentToken, ended, failed)
    uint64_t opens_ = 0;
    QueueItem item_;
    std::string error_, errorCodec_;
    double pos_ = 0.0, duration_ = 0.0, startedAt_ = 0.0;
    bool advancing_ = false;           // a gazda szerint most megy (a hely interpolálható)
    bool landing_ = false;             // a tekerés úton van: a hely a megérkezésig áll
    bool wantPlay_ = false;
    bool remember_ = false;            // a mostani gazda átveszi a megjegyzett beállításokat: a változásukat is megjegyezzük
    clock::time_point posAt_{}, lastEvent_{}, lostAt_{}, savedAt_{};
    std::string detailsJson_;          // a "loaded" adatai (ellenőrizve, újraírva)
    std::string detailsGuest_;         // ugyanez a sávok és a fejezetek címe nélkül
    size_t chapters_ = 0;
    std::string cropJson_;             // a csíkok keresésének eredménye a gazdától
    struct Track { int id; bool audio; VideoStore::Voice voice; };
    std::vector<Track> tracks_;        // a hang- és feliratsávok
    void keepVoiceLocked(const std::string& key);   // a sorozat többi részének
    std::vector<int> textSubs_;        // a szöveges feliratsávok: második feliratnak csak ilyen választható
    std::map<std::string, std::string> settings_;   // a beállított kulcsok JSON-értéke
    std::string audioFile_;            // a külön hangfájl útvonala; az állapotba csak a neve kerül
    bool audioMissing_ = false;        // nem nyitható meg: a film saját hangja szól
    bool tooLoud_ = false;             // a hang a lánc előtt 1,0 fölé ment (a mostani sávval és lekeveréssel)
    clock::time_point peakFrom_{};
    clock::time_point settingsAt_{};   // a legutóbbi, még nem mentett beállítás ideje (0: mind mentve)
    double loopA_ = -1.0, loopB_ = -1.0;   // a mostani film ismétlődő részlete (setLoop)
    bool viewFull_ = false;            // a gazda jelzése: teljes képernyőn van-e, és melyik kijelzőn ("": az ablakban)
    std::string viewScreen_;
    bool mini_ = false, miniTop_ = false;   // a kisablak tényleges állása, és hogy a többi ablak fölött marad-e
    std::string screen_;               // a kért kijelző a következő megnyitáshoz
    std::string heldId_;               // a gazda eltűnésekor szóló tétel és a helye (a folytatástól függetlenül)
    double heldPos_ = 0.0;
    std::mutex listM_;
    std::condition_variable listCv_;
    std::vector<uint64_t> listFor_;    // a listára váró kapcsolatok
    std::vector<std::pair<uint64_t, std::vector<std::string>>> pathsFor_;   // útvonalkérések (csak a gazdától)
    bool listQuit_ = false;
    std::thread listTh_;               // az első kérés indítja
    // leállítás alatt álló tétel
    uint64_t stopping_ = 0, stoppingClient_ = 0;
    bool stoppingFilm_ = false;        // a leállítás előtt szólhatott (nem ért véget)
    std::mutex nightM_;                // a syncNight hívásait sorolja; az m_ előtt
    bool nightOn_ = false;             // amit az élő lánc utoljára kapott (nightM_ alatt)
    bool nightLimiter_ = false;        // az állapotba (m_ alatt)
};

} // namespace ee_analyzer::player
