#pragma once
/**
 * @file playlists.hpp
 * @brief A 2.x lejátszási listái: a motor tárolja őket (playlists.json), így a telefon és a PC ugyanazt látja, a zene
 *        másolása nélkül.
 *
 * - A lista a zenetár azonosítóira hivatkozik; minden számnál a cím, az előadó, az album és a hossz is mentődik, így
 *   a lista akkor is olvasható, ha a zenetár éppen újraindexel, vagy egy fájl már nincs meg (a lejátszáskor a sor
 *   átugorja).
 * - Az azonosító „p” + 16 hexa jegy (véletlen), átnevezéskor nem változik.
 * - Okos lista (3c2): számok helyett szabályok (smart_lists.hpp); a tartalmat a híd számolja lekéréskor. Az első
 *   induláskor a négy alaplista kerül fel (seedOnce), a mentésben a "seeded" jelzi, hogy törlés után se jöjjenek vissza.
 * - Minden módosítás után mentés (a save függvény); a rev a változások száma (a kliens ebből látja, hogy újra kell
 *   kérnie).
 * - A tételek hozzáadása, törlése és mozgatása visszavonható: a tároló a módosítás előtti tartalmat őrzi meg, így a már nem található
 *   fájlok tételei is a helyükre kerülnek.
 * - Film is lehet a listában (a „v_” kezdetű azonosító a VideoStore-é); a mentés formája ugyanaz.
 */
#include <cstdint>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "play_queue.hpp"

namespace ee_analyzer::player {

struct Playlist {
    std::string id, name;
    int64_t created = 0, updated = 0;   // Unix-idő (s)
    std::vector<QueueItem> items;       // okos listánál üres (a tartalmat a szabályok adják)
    bool smart = false;
    std::string rules;                  // okos lista: a szabályok egységes JSON alakja (smart_lists.hpp)
    uint64_t rev = 0;                   // a tartalom változatszáma (nem mentődik; újraindítás után is nagyobb a réginél)
};

class PlaylistStore {
public:
    using Save = std::function<void(const std::string& doc)>;
    static constexpr size_t kMaxLists = 1000;
    static constexpr size_t kMaxItems = 10000;
    static constexpr size_t kMaxName = 200;   // bájt (UTF-8)

    explicit PlaylistStore(Save save = nullptr);

    /** A mentett dokumentum betöltése (mentés nélkül). false: hibás dokumentum (a tároló üres marad). */
    bool load(const std::string& doc);
    std::string doc() const;

    // A műveletek eredménye: üres szöveg = sikerült, különben a hiba kódja
    // ("name", "unknown", "full", "index", "empty", "smart": okos listához kézzel nem adható szám, "notSmart").
    std::string create(const std::string& name, std::vector<QueueItem> items, std::string& id);
    /** Okos lista (a szabályokat a hívó ellenőrzi, és az egységes JSON alakot adja). */
    std::string createSmart(const std::string& name, const std::string& rules, std::string& id);
    std::string setRules(const std::string& id, const std::string& rules);
    /** A beépített alaplisták (név, szabályok) egyszer, az első induláskor; később a felhasználó törölheti őket. */
    void seedOnce(const std::vector<std::pair<std::string, std::string>>& lists);
    /**
     * Az alaplisták nevének átállítása a másik nyelvre: target a kívánt, other a másik nyelv (név, szabályok) sora,
     * azonos sorrendben. Csak az az okos lista változik, amelynek a neve és a szabályai is pontosan egyeznek az other
     * egyik sorával (a felhasználó által átnevezett vagy átszabott listához nem nyúl). Az "updated" nem változik (nem
     * felhasználói szerkesztés); mentés és rev-növelés csak akkor, ha volt átnevezés. true: volt átnevezés.
     */
    bool relocalizeDefaults(const std::vector<std::pair<std::string, std::string>>& target,
                            const std::vector<std::pair<std::string, std::string>>& other);
    std::string rename(const std::string& id, const std::string& name);
    std::string remove(const std::string& id);
    // A tartalom módosítása. rev: a változatszám, amelyhez az indexek tartoznak; ha a lista azóta változott, "changed" hiba (0: nincs ellenőrzés).
    /** Hozzáadás a position helyére (a lista végénél nagyobb vagy negatív: a végére). truncated: nem fért be minden. */
    std::string add(const std::string& id, std::vector<QueueItem> items, long position = -1, uint64_t rev = 0, bool* truncated = nullptr);
    /** Tételek törlése (az indexek sorrendje mindegy, a hibás indexek kimaradnak). */
    std::string removeItems(const std::string& id, std::vector<size_t> indices, uint64_t rev = 0);
    std::string move(const std::string& id, size_t from, size_t to, uint64_t rev = 0);
    /** Több tétel egy tömbben, a listabeli sorrendjükben, a mozgatás előtti before indexű tétel elé (before = méret: a végére). */
    std::string moveItems(const std::string& id, std::vector<size_t> indices, size_t before, uint64_t rev = 0);

    /** Egy visszavonható módosítás. op: "add", "remove", "move"; count: hány tételt érintett. */
    struct Change { uint64_t step = 0; std::string op; size_t count = 0; };
    static constexpr size_t kMaxUndo = 20;           // az összes listára együtt; a régebbi kiesik
    static constexpr size_t kMaxUndoItems = 50000;   // a megőrzött tételek száma összesen (memória)
    /** A lista utolsó visszavonható módosítása; false: nincs. Csak a program futása alatt él. */
    bool lastChange(const std::string& id, Change& out) const;
    /** A lista a módosítás előtti tartalmát kapja vissza. step: a várt módosítás (0: az utolsó). Hiba: "nothing", "changed". */
    std::string undo(const std::string& id, uint64_t step = 0);

    bool get(const std::string& id, Playlist& out) const;
    std::vector<Playlist> all() const;
    size_t count() const;
    uint64_t rev() const;

    /** A név ellenőrzése és tisztítása (szóközök a két végén; legfeljebb kMaxName bájt, karakterhatáron vágva). */
    static std::string cleanName(const std::string& name);

private:
    Playlist* findLocked(const std::string& id);
    void changedLocked();
    std::string docLocked() const;
    std::string newIdLocked();
    /** A módosítandó lista; hibánál (ismeretlen, okos, közben megváltozott) nullptr és az error. */
    Playlist* editLocked(const std::string& id, uint64_t rev, std::string& error);
    /** A tartalom cseréje visszavonható lépésként, mentéssel. */
    void replaceLocked(Playlist& l, std::vector<QueueItem> items, const char* op, size_t count);

    Save save_;
    mutable std::mutex m_;
    struct Step { std::string list; Change change; std::vector<QueueItem> before; };
    std::vector<Playlist> lists_;
    std::vector<Step> steps_;           // a végén a legutóbbi
    uint64_t rev_ = 0;
    uint64_t next_;                     // a listák változatszámai és a lépések: az órából indul, így régi szám újraindítás után sem egyezik
    bool seeded_ = false;               // az alaplisták már felkerültek (a mentésben is)
    std::mt19937_64 rng_{ std::random_device{}() };
};

} // namespace ee_analyzer::player
