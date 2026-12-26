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
 */
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "file_player.hpp"
#include "play_stats.hpp"

namespace ee_analyzer::player {

struct QueueItem {
    std::string id, title, artist, album;
    double duration = 0.0;
};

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

    PlayQueue(FilePlayer& player, Resolve resolve, Save save = nullptr);
    ~PlayQueue();
    PlayQueue(const PlayQueue&) = delete;
    PlayQueue& operator=(const PlayQueue&) = delete;

    /** Új sor és lejátszás a start indexű tételtől (nem nyitható tételnél a következőtől). Keverésnél a start az első. */
    bool play(std::vector<QueueItem> items, size_t start, std::string* error = nullptr);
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

    /** A „most szól” adatai a sor szerinti következő / előző lehetőséggel. */
    media::Info mediaInfo() const;
    /** {"type":"queue", rev, index, repeat, shuffle, items:[…]} (index -1: a lejátszó nem a sorból játszik). */
    std::string json() const;
    /** Az állapotüzenet "queue" mezője: {rev, index, count, repeat, shuffle}; üres, ha a sor üres. Sorszámváltáskor menti a sort. */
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

    private:
        FilePlayer& p_;
    };
    QueueOutput& out() const {
        QueueOutput* o = out_.load();
        return o ? *o : local_;
    }

    struct Entry {
        QueueItem item;
        uint64_t uid = 0;
    };

    /** Az i. tétel után következő indexe (ismétlés szerint); -1: nincs. */
    int nextIndexLocked(size_t i) const;
    int indexOfLocked(uint64_t uid) const;
    int currentIndexLocked(uint64_t token, bool hasTrack) const;
    /** A tétel megnyitása; nem nyitható tételnél dir irányban a következő (legfeljebb néhányat ugrik át). */
    bool openIndex(size_t index, int dir, std::string* error);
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
    Resolve resolve_;
    Save save_;
    mutable std::mutex m_;
    std::vector<Entry> items_;
    std::unordered_map<uint64_t, size_t> pos_;   // uid -> index
    std::vector<uint64_t> original_;             // keverésnél a keverés előtti sorrend
    uint64_t nextUid_ = 1;                       // a jelek soha nem 0-k (a 0 jel: nem a sorból)
    uint64_t rev_ = 0;                           // a tételek változásainak száma
    uint64_t currentUid_ = 0;                    // a legutóbb ismert hallott tétel (lejátszás nélkül a mentett)
    uint64_t savedUid_ = 0;                      // a legutóbb mentett hallott tétel
    Repeat repeat_ = Repeat::Off;
    bool shuffle_ = false;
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
};

} // namespace ee_analyzer::player
