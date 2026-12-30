#pragma once
/**
 * @file play_queue.hpp
 * @brief A 2.x lejátszási sora: album, mappa, lista vagy számlista lejátszása egy adott számtól, következő / előző,
 *        a szám vége után a következő (azonos mintavételnél szünetmentesen, a FilePlayer szakaszaival); a sor
 *        szerkesztése, ismétlés és keverés.
 *
 * - A sor a motorban van: a telefon és a PC ugyanazt látja és vezérli. A tételek a zenetár azonosítói; az útvonalat
 *   a resolve függvény adja (a hálózatról útvonal nem érkezik).
 * - Minden tétel saját, állandó jelet kap (uid); a lejátszó ezt kapja a számhoz (token). Így szerkesztés (beszúrás,
 *   törlés, átrendezés, keverés) után is egyértelmű, melyik tétel szól; a régi sor jele az újjal nem keveredik.
 * - Szerkesztés után a lejátszó az előre betöltött következő számot eldobja (dropPrefetched), és a mostani szám végén
 *   újra kérdez: mindig a sor szerinti szám jön.
 * - Zárak: a lejátszó a következő számot a saját zárja alatt kéri (provider), ezért a sor a saját zárja alatt soha
 *   nem hívja a lejátszót (a zárak sorrendje: lejátszó, utána a sor).
 * - Mentés: a tételek, a hallott tétel, az ismétlés, a keverés és a keverés előtti sorrend (queue.json);
 *   újraindítás után a sor visszaáll, de magától nem indul el, és a lejátszót sem nyitja meg.
 * - Kimenet: alapból a helyi FilePlayer. A streamer-cél (streamer_bridge.hpp) a setOutput-tal a saját kimenetét
 *   állítja be: ilyenkor a sor a streamert vezérli (megnyitás, szünet, tekerés, következő / előző a sorban), a
 *   „most szól” és a hallott tétel a streamertől jön. A sor a kimenetet sem a saját zárja alatt hívja.
 * - Videó (setVideoOutput): a tétel fajtája dönti el, hol szól. Zene és videó soha nem szól egyszerre: videó előtt a zene
 *   azonnal leáll; zene előtt a videó leállítást kap, és a zene csak a visszajelzése után indul, a sor saját szálán (a
 *   hívó, pl. a híd szála nem vár). A film vége után, és ha zene után videó következik, szintén a saját szál lép tovább;
 *   a FilePlayer (és a streamer) ilyenkor „nincs következő” választ kap.
 * - Egyetlen film indításakor a mappájának többi filmje is a sorba kerül (QueueItem::beside). Ezek közt léptetni lehet, de a film
 *   végén magától csak a sorozat következő része indul (seriesFollows); amit a felhasználó maga tett a sorba, az mindig.
 */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "file_player.hpp"
#include "film_folder.hpp"
#include "play_stats.hpp"

namespace ee_analyzer::player {

struct QueueItem {
    enum class Kind : uint8_t { Music, Video };
    std::string id, title, artist, album;
    double duration = 0.0;
    /** A sorban mindig az azonosítóból jön (kindOf): a „v_” kezdetű a VideoStore videója. */
    Kind kind = Kind::Music;
    bool beside = false;   // nem kérték: a megnyitott film mappájából került a sorba
    static Kind kindOf(const std::string& id) { return id.rfind("v_", 0) == 0 ? Kind::Video : Kind::Music; }
};
/** A tétel, ahogy a nem jogosult eszköz látja: a filmnek csak az azonosítója és a hossza marad. */
inline QueueItem hiddenFilm(QueueItem it) {
    if (QueueItem::kindOf(it.id) != QueueItem::Kind::Video) return it;
    it.title = "Film";
    it.artist.clear();
    it.album.clear();
    return it;
}

/**
 * A sor kimenete (lásd fent). A sor a saját zárja nélkül hívja; a megvalósítás nem hívhatja vissza a sort a saját zárja
 * alatt. A hívások gyorsak legyenek (a híd szálán futnak): a hálózati munka a megvalósítás saját szálán megy.
 */
class QueueOutput {
public:
    virtual ~QueueOutput() = default;
    /** A tétel megnyitása és lejátszása (token: a tétel jele). false: nem nyitható (error), a sor továbblép. */
    virtual bool open(const std::string& path, const QueueItem& item, uint64_t token, std::string* error) = 0;
    virtual void stop() = 0;
    virtual void seek(double seconds) = 0;
    /** A "media" parancsok közül a lejátszóé (play, pause, toggle, stop, seek). */
    virtual void command(const std::string& action, double value) = 0;
    /** A szóló (betöltött) tétel jele; 0: nincs. */
    virtual uint64_t currentToken() const = 0;
    virtual bool hasTrack() const = 0;
    virtual double position() const = 0;
    virtual media::Info info() const = 0;
    /** A sor változott: az előre betöltött (a streamernél az előre megadott) következő szám érvénytelen. */
    virtual void dropPrefetched() = 0;
    /** Az imént megnyitott tétel előtt ezt a sor átugrotta (error: az open() hibája; üres: a fájl nem található). */
    virtual void skipped(const QueueItem& item, const std::string& error) { (void)item; (void)error; }
    /** Egyetlen próbált tétel sem nyílt meg, semmi nem indult (item, error: az első tétel és az oka; count: hány). */
    virtual void nothingOpened(const QueueItem& item, const std::string& error, size_t count) {
        (void)item; (void)error; (void)count;
    }
    // ---- a zene és a videó közti váltáshoz
    /** Indulhat-e most itt tétel (error: miért nem); a másik kimenet csak ezután áll le. */
    virtual bool canOpen(std::string* error) const { (void)error; return true; }
    /** Végigszólt-e a mostani tétel úgy, hogy a kimenet nem kapott következőt. */
    virtual bool ended() const { return false; }
    /** Szólhat-e még (a leállítás visszajelzéséig igaz). */
    virtual bool running() const { return hasTrack(); }
    /** Legfeljebb ms ideig vár a leállásra; false: nem állt le. */
    virtual bool waitStopped(int ms) { (void)ms; return true; }
    /** Kb. 250 ms-onként, a sor saját szálán. */
    virtual void queueTick() {}
    // ---- részlet ismétlése (FilePlayer::setLoop szerint); false: ez a kimenet, vagy ez a tétel nem tudja
    virtual bool setLoop(double a, double b) { (void)a; (void)b; return false; }
    virtual bool loopPoints(double& a, double& b) const { (void)a; (void)b; return false; }
};

class PlayQueue {
public:
    /** A zenetár azonosítójához a fájl útvonala; false: ismeretlen (a sor átugorja). */
    using Resolve = std::function<bool(const std::string& id, std::string& path)>;
    using Save = std::function<void(const std::string& doc)>;
    enum class Repeat { Off, All, One };

    /** Legfeljebb ennyi tétel lehet a sorban. */
    static constexpr size_t kMaxItems = 10000;
    /** Az „előző” ennyi másodperc lejátszás után a szám elejére ugrik (előtte az előző számra). */
    static constexpr double kRestartSeconds = 3.0;
    /** A videó leállására ennyit vár a sor, mielőtt zene indulna; ha nem áll le, a zene nem indul. */
    static constexpr int kVideoStopMs = 2500;

    PlayQueue(FilePlayer& player, Resolve resolve, Save save = nullptr);
    ~PlayQueue();
    PlayQueue(const PlayQueue&) = delete;
    PlayQueue& operator=(const PlayQueue&) = delete;

    /** Új sor és lejátszás a start indexű tételtől (nem nyitható tételnél a következőtől). Keverésnél a start az első. */
    bool play(std::vector<QueueItem> items, size_t start, std::string* error = nullptr);
    /** Egy film szomszédai a mappájában, a film előtt és után állók. */
    struct Beside { std::vector<QueueItem> before, after; };
    using ReadFolder = std::function<FilmFolder(const std::atomic<bool>& cancel)>;
    /**
     * Az imént egyedül elindított film szomszédainak hozzáadása később: a read (a lemezt olvassa) külön szálon fut, a film közben megy; utána a
     * use készít belőle tételeket. Ha közben a sor megváltozott, nem történik semmi. Új kérés a még el nem kezdett régit leváltja.
     * A read csak a saját adataihoz nyúlhat: ha egy elakadt meghajtón áll, a sor megszűnése nem várja meg.
     */
    void addBeside(ReadFolder read, std::function<Beside(const FilmFolder&)> use);
    static constexpr int kBesideStopMs = 300;    // a megszűnés legfeljebb ennyit vár a mappa olvasására
    /** Új sor beállítása a start indexű tételtől, azonnali lejátszás nélkül. */
    bool load(std::vector<QueueItem> items, size_t start, std::string* error = nullptr);
    /** Ugrás a sor egy tételére. */
    bool jump(size_t index, std::string* error = nullptr);
    /** Következő tétel (az utolsó után az egész sor ismétlésénél az első). */
    bool next();
    /** kRestartSeconds után (vagy az első tételnél) a szám elejére, különben az előző tételre. */
    bool previous();
    /** A "media" parancsok: next / previous a soré, a többi a lejátszóé. */
    void command(const std::string& action, double value);

    // ---- szerkesztés (false: hibás index, vagy túl sok tétel)
    /** Hozzáadás a hallott tétel után (next = true, „lejátszás következőként”), különben a sor végére. */
    bool add(std::vector<QueueItem> items, bool next);
    /** Tétel törlése; a hallott tétel törlésekor a helyére lépő szól (ha nincs ilyen, a lejátszás leáll). */
    bool remove(size_t index);
    bool move(size_t from, size_t to);
    /** A sor ürítése (a sorból szóló lejátszás leáll). */
    void clear();
    void setRepeat(Repeat mode);
    /** Keverés: a hallott tétel után következők véletlen sorrendben; kikapcsoláskor az eredeti sorrend áll vissza. */
    void setShuffle(bool on);
    Repeat repeat() const;
    bool shuffle() const;

    /** A szóló tétel egy részletének ismétlése (másodperc); b < 0: csak az A pont, a < 0: vége. */
    bool setLoop(double a, double b) { return out().setLoop(a, b); }
    /** Az állapotüzenet "loop" mezője: {a, b?}; üres: nincs ismétlés. */
    std::string loopJson() const;

    enum class StopAfter { Off, Item, Time };
    static constexpr double kMaxStopMinutes = 240.0;
    /**
     * Megállás a szóló tétel végén (Item: a következő nem indul), illetve minutes perc múlva (Time: szünet, a rádiónál és a
     * filmnél is). Egyszer hat, utána kikapcsol; akkor is, ha kb. 2 másodpercig nincs mit megállítani. Ha az idő két tétel között jár le, a
     * következő tétel áll meg.
     */
    void setStopAfter(StopAfter mode, double minutes = 0.0);
    /** A most szóló tétel után semmi nem indul magától; csak erre a tételre és erre az indítására szól. */
    void stayAfterCurrent();
    /** Az állapotüzenet "stopAfter" mezője: {mode, left?} (left: másodperc); üres: nincs beállítva. */
    std::string stopAfterJson() const;

    /** A „most szól” adatai a sor szerinti következő / előző lehetőséggel. */
    media::Info mediaInfo() const;
    /** {"type":"queue", rev, index, repeat, shuffle, items:[…]} (index -1: a lejátszó nem a sorból játszik). */
    /** hideFilms: a filmek a helyükön maradnak, de cím nélkül (hiddenFilm), így a sorszám szerinti műveletek jó tételt érintenek. */
    std::string json(bool hideFilms = false) const;
    /**
     * Az állapotüzenet "queue" mezője: {rev, index, count, repeat, shuffle, nextEpisode?}; üres, ha a sor üres. Sorszámváltáskor menti a sort.
     * nextEpisode: a szóló film végén magától induló következő rész sorszáma (cím nélkül: az állapotot minden eszköz megkapja).
     */
    std::string statusJson();
    /** A mentett sor visszaállítása (lejátszás nélkül). false: hibás vagy üres dokumentum. */
    bool restore(const std::string& doc);
    std::string doc() const;
    /** A hallott tétel indexe (-1: nincs, vagy a lejátszó nem a sorból játszik; lejátszás nélkül a mentett). */
    int currentIndex() const;
    size_t size() const;
    /** A sor tételei (a „sor mentése listaként”). */
    std::vector<QueueItem> items() const;

    static const char* repeatName(Repeat r);
    static bool parseRepeat(const std::string& s, Repeat& out);

    /**
     * Lejátszáskor (a ListenTracker szabálya szerint, lejátszásonként egyszer) hívódik a tétel zenetár-azonosítójával;
     * a napló (PlayStats) ezzel számol. A sor saját mérőszála hívja, a sor zárja nélkül.
     */
    void setPlayedCallback(std::function<void(const std::string& id)> played);

    /**
     * Más forrás következő száma (a UPnP-renderer szünetmentes váltásához): ha a lejátszó olyan jel után kérdez, amely
     * nem a sor tétele, ez a függvény válaszol. A lejátszó zárja alatt hívódik (nem hívhatja vissza a lejátszót).
     */
    void setForeignNext(FilePlayer::NextProvider next);

    /**
     * A sor kimenete (nullptr: a helyi FilePlayer). A kimenetnek a következő setOutput(nullptr)-ig élnie kell. A váltás
     * a helyi lejátszót nem állítja le (azt a hívó dönti el).
     */
    void setOutput(QueueOutput* out);
    /** A videótételek kimenete (nullptr: nincs, a videók kimaradnak). A sor megszűnéséig vagy a következő hívásig él. */
    void setVideoOutput(QueueOutput* out);
    /** A videó kimenete jelzi: a film véget ért, illetve nem játszható (fatal: a következő videó sem menne). Bármely szálról. */
    void videoEnded(uint64_t token);
    void videoFailed(uint64_t token, bool fatal);
    /**
     * Ha videó megy: leállítja, és az fn-t a leállása után futtatja, a sor saját szálán (a híd szála nem várhat rá).
     * false: nem megy videó, az fn nem futott (a hívó azonnal indíthat).
     */
    bool runAfterVideo(std::function<void()> fn);
    /** Betöltött tétel nélkül a sor mostani tétele videó-e (pl. bezárt ablak után): a "play" ezt indítja. */
    bool videoWaiting() const;
    /** Átirányított-e a sor (streamer-cél). */
    bool redirected() const { return out_.load() != nullptr; }

    /**
     * A sor szerint az after jelű tétel után következő tétel (ismétlés szerint): 1 talált (path üres, ha nem oldható
     * fel; item: a tétel adatai, ha nem null), 0 nincs következő, -1 az after nem a sor tétele. Bármely szálról hívható
     * (csak a sor zárját veszi).
     */
    int nextAfter(uint64_t after, std::string& path, uint64_t& token, QueueItem* item = nullptr) const;
    /** A sor tételének adatai a jele alapján; false: nincs ilyen. */
    bool itemFor(uint64_t token, QueueItem& item) const;

private:
    /** A helyi kimenet: a FilePlayer. */
    class LocalOutput final : public QueueOutput {
    public:
        explicit LocalOutput(FilePlayer& p) : p_(p) {}
        bool open(const std::string& path, const QueueItem&, uint64_t token, std::string* error) override {
            return p_.open(path, error, token);
        }
        void stop() override { p_.stop(); }
        void seek(double s) override { p_.seek(s); }
        void command(const std::string& action, double value) override { p_.command(action, value); }
        uint64_t currentToken() const override { return p_.currentToken(); }
        bool hasTrack() const override { return p_.hasTrack(); }
        double position() const override { return p_.position(); }
        media::Info info() const override { return p_.info(); }
        void dropPrefetched() override { p_.dropPrefetched(); }
        bool ended() const override { return p_.state() == FilePlayer::State::Ended; }
        bool setLoop(double a, double b) override { return p_.setLoop(a, b); }
        bool loopPoints(double& a, double& b) const override { return p_.loop(a, b); }

    private:
        FilePlayer& p_;
    };
    /** A zene kimenete: a gép lejátszója vagy a streamer. */
    QueueOutput& musicOut() const {
        QueueOutput* o = out_.load();
        return o ? *o : local_;
    }
    /** A mostani kimenet: a videóé, amíg legutóbb videó indult (és közben más, pl. a rádió, nem vette át a lejátszót). */
    QueueOutput& out() const {
        QueueOutput* v = video_.load();
        return v && videoCurrent_.load() && (v->hasTrack() || !player_.hasTrack()) ? *v : musicOut();
    }

    struct Entry {
        QueueItem item;
        uint64_t uid = 0;
    };

    /**
     * Ami az i. tétel végén magától indul: a sorozat következő része, különben a következő kért tétel (a mappából hozzávett idegen film soha). Az
     * egész sor ismétlésénél utána az első kért tétel, sorozatnál az első része. failed: a tétel hibás volt, önmaga ne ismétlődjön.
     */
    int autoNextLocked(size_t i, bool failed = false) const;
    /** A b tétel az a után a sorozat következő része-e; padded: a sorban van vezető nullás sorszám. */
    bool followsLocked(size_t a, size_t b, bool padded) const;
    bool paddedLocked() const;
    int indexOfLocked(uint64_t uid) const;
    int currentIndexLocked(uint64_t token, bool hasTrack) const;
    /** A tétel megnyitása; nem nyitható tételnél dir irányban a következő (legfeljebb néhányat ugrik át; 0: egyet sem). */
    /**
     * dir: ha a tétel nem nyitható, merre menjen tovább: +1 / -1 a szomszédra, 0 sehová, kAutoStep arra, ami magától következne
     * (autoNextLocked): a mappa nem kért filmje ilyenkor sem indulhat.
     */
    static constexpr int kAutoStep = 2;
    bool openIndex(size_t index, int dir, std::string* error);
    /** Az openIndex törzse; gen: ha közben újabb indítás jött, nem csinál semmit. */
    bool openNow(size_t index, int dir, std::string* error, uint64_t gen);
    void setCurrentUid(uint64_t uid);
    void post(std::function<void()> task);        // a sor saját szálára
    void stepFromMusicEnd();
    void stopAfterTick();
    void afterVideo(uint64_t token, bool failed, bool fatal);
    void reindexLocked();
    void changedLocked();            // rev++, mentés
    std::string docLocked(int index) const;
    std::vector<Entry> makeEntriesLocked(std::vector<QueueItem> items);
    void shuffleAfterLocked(int keep);
    /** A sor változása után: a lejátszó előre betöltött része kiesik (a zár nélkül hívandó). */
    void refreshPlayer();

    FilePlayer& player_;
    mutable LocalOutput local_{ player_ };
    std::atomic<QueueOutput*> out_{ nullptr };
    std::atomic<QueueOutput*> video_{ nullptr };
    std::atomic<bool> videoCurrent_{ false };
    std::atomic<uint64_t> openGen_{ 0 };         // minden indítás növeli: a várakozó régebbi elavul
    std::mutex openM_;                           // egyszerre egy indítás (a lejátszó és a sor zárja előtt)
    std::vector<std::function<void()>> tasks_;   // a tickM_ alatt
    uint64_t endHandled_ = 0;                    // csak a sor szála: e zene végét már feldolgozta
    std::atomic<int> videoFails_{ 0 };           // egymás után nem játszható videók
    Resolve resolve_;
    Save save_;
    mutable std::mutex m_;
    std::vector<Entry> items_;
    std::unordered_map<uint64_t, size_t> pos_;   // uid -> index
    std::vector<uint64_t> original_;             // keverésnél a keverés előtti sorrend
    uint64_t nextUid_ = 1;                       // a jelek soha nem 0-k (a 0 jel: nem a sorból)
    uint64_t rev_ = 0;                           // a tételek változásainak száma
    uint64_t stayUid_ = 0;                       // e tétel után nem indul semmi (stayAfterCurrent)
    uint64_t currentUid_ = 0;                    // a legutóbb ismert hallott tétel (lejátszás nélkül a mentett)
    uint64_t savedUid_ = 0;                      // a legutóbb mentett hallott tétel
    Repeat repeat_ = Repeat::Off;
    bool shuffle_ = false;
    StopAfter stopAfter_ = StopAfter::Off;
    std::chrono::steady_clock::time_point stopAt_{};
    int stopIdleTicks_ = 0;                      // csak a sor szála: ennyi köre nincs mit megállítani
    std::atomic<int> opening_{ 0 };              // folyamatban lévő megnyitások (lassú lemeznél több másodperc is lehet)
    std::mt19937 rng_{ std::random_device{}() };

    // a hallott idő mérése (0,25 s-onként): a lejátszási naplóhoz
    void trackLoop();
    std::function<void(const std::string& id)> played_;
    std::mutex foreignM_;
    FilePlayer::NextProvider foreign_;
    ListenTracker tracker_;
    std::mutex tickM_;
    std::condition_variable tickCv_;
    bool quit_ = false;
    std::thread tick_;

    struct BesideWork;                           // a mappaolvasó szállal közös; a szál a sor megszűnése után is élhet
    static void besideLoop(std::shared_ptr<BesideWork> w);
    void insertBeside(uint64_t uid, Beside b);
    std::shared_ptr<BesideWork> beside_;         // az első kéréskor indul
};

} // namespace ee_analyzer::player
