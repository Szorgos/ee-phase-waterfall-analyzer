#pragma once
/**
 * @file music_library.hpp
 * @brief A 2.x zenetára: a megadott zenei mappák és almappáik bejárása, index (szám, album, mappa), borítók.
 *
 * - A bejárás háttérszálon fut; közben a régi index érvényes, a végén egyben cserélődik.
 * - Azonosítók: a teljes útvonalból (szám, mappa), illetve az albumelőadó + album nevéből képzett kivonat ("t…",
 *   "f…", "a…"), így újrabejárás után is ugyanazok (a telefon és a lejátszási listák ezekre hivatkozhatnak).
 * - A hálózatról jövő kérés csak azonosítót adhat meg; útvonalat a motor a saját gépén kívülre nem ad ki (a mappák
 *   listája csak helyi kliensnek jár), és csak a megadott mappákon belüli fájl játszható le.
 * - Album: azonos albumelőadó (ennek hiányában előadó) és albumcím; album címke nélkül a mappa.
 * - Borító: a fájlba ágyazott kép (az előlap elsőbbséget kap), különben a mappa képe (cover / folder / front /
 *   album / albumart .jpg / .jpeg / .png).
 * - Egy fájlba mentett lemez (külső .cue vagy ágyazott CUESHEET, cue_sheet.hpp): az albumokban, az okos listákban és a
 *   számlálókban a számai látszanak; a nagy fájl maga (Track::whole) csak a Mappák nézetben, ott egyben indítható.
 * - Filmek (video_types.hpp kiterjesztései): külön listában (Index::videos), megnyitás nélkül felvéve. A számok, az albumok és
 *   a számlálóik nem tudnak róluk. Az azonosítójuk ugyanaz, mint a megnyitott filmeké (VideoStore), így a megjegyzett hely közös.
 * Az útvonalak UTF-8 szövegek (Windowson is).
 */
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "film_length.hpp"

namespace ee_analyzer::library {

struct Track {
    std::string id, path, file, title, artist, album, albumArtist, genre;
    std::string folderId, albumId;
    int track = 0, disc = 0, year = 0;
    int64_t added = 0;                   // a fájl módosítási ideje (Unix-idő, s): a „felkerülés” az okos listákhoz
    uint64_t size = 0;                   // a fájl mérete (bájtban): a gyorsítótár érvényességéhez
    int64_t mtime = 0;                   // a fájl utolsó módosítási ideje (s)
    double duration = 0.0;               // 0: ismeretlen
    uint32_t rate = 0, channels = 0;
    bool embeddedArt = false;
    std::string audioPath;               // CUE-s lemez számánál a hangfájl (a path virtuális); különben üres
    bool whole = false;                  // a nagy fájl, amelynek a számai külön is az indexben vannak
    int8_t sheet = -1;                   // van-e a fájlban CUESHEET címke: 1 igen, 0 nem, -1 még nem néztük (régi gyorsítótár)
};

struct Video {
    std::string id, path, title;         // cím: a fájl neve kiterjesztés nélkül
};

/** Amit egy film fájljáról a bejárás után, háttérben olvasunk ki; a gyorsítótárba is kerül. */
struct FilmInfo {
    uint64_t size = 0;
    int64_t mtime = 0;                   // Unix-idő (s): a „felkerülés”
    double duration = 0.0;               // 0: a fejlécből nem állapítható meg
};
using FilmInfos = std::unordered_map<std::string, FilmInfo>;   // útvonal szerint

struct Album {
    std::string id, title, artist;       // artist üres és various = true, ha több előadóé és nincs albumelőadó
    bool various = false;
    int year = 0;
    std::vector<size_t> tracks;          // az Index::tracks indexei, lemez / sorszám / fájlnév szerint
    double duration = 0.0;
    std::string artTrack;                // beágyazott borítójú szám útvonala (üres: nincs)
    std::string coverFile;               // a mappa képe (üres: nincs)
};

struct Folder {
    std::string id, path, name, parentId;
    std::vector<size_t> folders;         // az Index::folders indexei
    std::vector<size_t> tracks;          // közvetlenül ebben a mappában
    size_t totalTracks = 0;              // az egész részfában
    std::vector<size_t> videos;          // az Index::videos indexei, közvetlenül ebben a mappában, név szerint
    size_t totalVideos = 0;              // az egész részfában
    std::string coverFile;
};

struct RootError {
    std::string path;
    std::string error;   // "permission_denied", "not_found", "not_directory", "error"
    std::string detail;
};

struct Index {
    std::vector<Track> tracks;
    std::vector<Album> albums;           // előadó, év, cím szerint
    std::vector<Folder> folders;
    std::vector<size_t> roots;
    std::vector<Video> videos;
    std::unordered_map<std::string, size_t> trackById, albumById, folderById, videoById;
    std::vector<RootError> errors;       // sikertelen gyökérmappák (jogosultság, hiányzó mappa, I/O hiba)
    size_t wholeFiles = 0;               // a számokra bontott nagy fájlok (Track::whole) száma: a számlálókból kimaradnak
    size_t skipped = 0;                  // jogosultsági / olvasási / dekódolási hiba miatt kihagyott elemek
};

struct CueEntry;   // egy beolvasott CUE a fájl méretével és idejével (music_library.cpp)
struct FilmReader;  // a filmek fejlécének olvasója (music_library.cpp)

class MusicLibrary {
public:
    MusicLibrary() = default;
    ~MusicLibrary();
    MusicLibrary(const MusicLibrary&) = delete;
    MusicLibrary& operator=(const MusicLibrary&) = delete;

    /** A zenei mappák beállítása és az újrabejárás indítása (a futó bejárás leáll). */
    void setRoots(std::vector<std::string> roots);
    std::vector<std::string> roots() const;
    void rescan();
    /**
     * A magától induló bejárás várakozása zene közben (a megkezdetté is, fájlhatáron). check: mennyit várjon még, mielőtt újra kérdez
     * (0: mehet); a bejáró szál hívja. A kézi rescan(), a mappák módosítása és az első bejárás (amíg nincs mit mutatni) nem vár.
     * maxWait: egy bejárás összesen ennyit várhat, utána a hátralévő része alacsony elsőbbséggel lefut. Az első setRoots előtt hívandó.
     */
    void setHoldCheck(std::function<std::chrono::milliseconds()> check, std::chrono::milliseconds maxWait = std::chrono::hours(2)) {
        holdCheck_ = std::move(check);
        maxHold_ = maxWait;
    }
    /** Fut-e bejárás. Amíg a zene végére vár, nem: a felület ilyenkor a meglévő zenetárat mutatja, és engedi a kézi keresést. */
    bool scanning() const { return scanning_.load() && !held_.load(); }
    /** A gyorsítótárból van-e az index (amíg a háttérbejárás nem zárult le). */
    bool cached() const { return cached_.load(); }
    /** Minden befejezett bejáráskor vagy gyökérváltáskor növekvő számláló (a felület automatikus frissítéséhez). */
    uint64_t rev() const { return rev_.load(); }
    /** Megvárja a bejárás végét (tesztek); false: időtúllépés. */
    bool waitIdle(int timeoutMs) const;
    std::shared_ptr<const Index> snapshot() const;

    /** Gyorsítótár perzisztencia kezelőinek beállítása (betöltés és mentés). */
    void setCacheStorage(std::function<std::string()> loadCache, std::function<void(const std::string&)> saveCache);
    /**
     * A háttérbejárás indulás előtti várakozása (alapból 20 ms: a felület addig a gyorsítótárból jelenik meg). A
     * setRoots előtt hívandó; a rescan() a várakozást megszakítja. A tesztek hosszú várakozással a gyorsítótárból
     * induló állapotot versenyhelyzet nélkül vizsgálhatják.
     */
    void setScanStartDelay(std::chrono::milliseconds d) { scanStartDelay_ = d; }

    /** Tesztekhez: a film hosszát olvasó függvény, és meddig vár egy fájlra. A setRoots előtt hívandó. */
    void setFilmReader(std::function<double(const std::string& path)> f, std::chrono::milliseconds timeout) { filmReader_ = std::move(f); filmTimeout_ = timeout; }

    // ---- a protokoll üzenetei (JSON, "type" mezővel)
    /** {"type":"library", rev, scanning, scanned, tracks, albums, folders, skipped, errorCount[, roots, errors]}; a mappák/hibás útvonalak csak helyi kliensnek. */
    /** videos: az összes film száma is ("videos"); csak a saját gépnek és a rendszergazdának jár. */
    std::string infoJson(bool includeRoots, bool videos = false) const;
    /** Könnyűsúlyú állapot-összefoglaló a periodikus status üzenethez (útvonalak nélkül, távoli kliensnek is biztonságos). */
    std::string statusJson() const;
    /** {"type":"library_albums", offset, total, items:[…]} */
    std::string albumsJson(size_t offset, size_t limit) const;
    /** {"type":"library_album", …, tracks:[…]}; üres: ismeretlen azonosító. */
    std::string albumJson(const std::string& id) const;
    /** {"type":"library_folder", id, name, parent, folders:[…], tracks:[…]}; az üres azonosító a gyökér (a mappák). */
    std::string folderJson(const std::string& id) const { return folderJson(id, false, {}); }
    /**
     * videos: a filmek is: a mappáknál a számuk ("videos") és csak filmes mappánál legfeljebb 3 azonosító ("videoIds"), a
     * megnyitott mappánál a listájuk ("videos":[{id, title, duration, position}]). known: a már játszott film hossza és helye
     * (másodperc). videos nélkül a csak filmes almappa sem látszik.
     */
    using KnownVideo = std::function<void(const std::string& id, double& duration, double& position)>;
    std::string folderJson(const std::string& id, bool videos, const KnownVideo& known) const;
    /** A szám fájlja (csak indexelt szám, a megadott mappákon belül); false: ismeretlen. */
    bool trackPath(const std::string& id, std::string& path) const;
    /** A film fájlja (csak indexelt film, a megadott mappákon belül, ahogy a trackPath); false: ismeretlen. */
    bool videoPath(const std::string& id, std::string& path) const;
    /** A film hossza a fájljából; 0: ismeretlen film, nem állapítható meg, vagy még nem került rá sor. */
    double filmLength(const std::string& id) const;
    /** A filmek fájljainak eddig kiolvasott adatai. */
    FilmInfos films() const;
    /** Nő, ha új filmek adatai lettek ismertek (kötegenként, nem filmenként). */
    uint64_t filmsRev() const { return filmsRev_.load(); }
    /** Borító album, mappa vagy szám azonosítójához; false: nincs. */
    bool art(const std::string& id, std::string& mime, std::string& bytes) const;
    /** Okos párosítás (4b): megegyezik-e a telefonos szám egy helyi számmal (cím, előadó, időtartam ±2.5s). */
    bool matchLocalTrack(const std::string& title, const std::string& artist, double duration, std::string& outId) const;
    /** Szám végleges másolása a PC zenei könyvtárába (4c: Aqulify a telefonról). */
    bool importTrack(const std::string& sourcePath, const std::string& artist,
                     const std::string& album, const std::string& filename,
                     std::string& outPath);

    /** Az alapértelmezett zenei mappa (Linux: XDG_MUSIC_DIR, ~/Music; Windows: a Zene ismert mappa). */
    static std::string defaultMusicDir();
    /**
     * Felhasználói mappaútvonal normalizálása: idézőjelek, file:/// URI, ~ ($HOME / %USERPROFILE%),
     * POSIX shell-escape (\ ) és fölösleges záró perjel rendezése.
     */
    static std::string normalizeRootPath(const std::string& raw);

private:
    void startScan();
    void stopScan();
    void waitHeld();   // a bejáró szál: vár, amíg a holdCheck_ kéri
    std::shared_ptr<Index> scan(const std::vector<std::string>& roots);
    /** A filmek hossza és ideje a fájlokból, a bejárás után; csak az új és a megváltozott fájlt olvassa. true: van új adat. */
    bool readFilms();

    mutable std::mutex m_;
    std::vector<std::string> roots_;
    std::shared_ptr<const Index> index_ = std::make_shared<Index>();
    FilmInfos films_;
    std::atomic<uint64_t> filmsRev_{0};
    std::function<double(const std::string&)> filmReader_ = [](const std::string& p) { return player::filmLength(p); };
    std::chrono::milliseconds filmTimeout_{10000};
    std::shared_ptr<FilmReader> stuck_;              // csak a bejáró szál: az elakadt olvasó
    std::thread thread_;
    std::atomic<bool> scanning_{false}, cancel_{false};
    std::atomic<bool> rescanRequested_{false}, cached_{false};
    std::atomic<bool> held_{false}, manual_{false};   // held_: a bejárás a zene végére vár; manual_: a futó vagy kért bejárás nem várhat
    std::function<std::chrono::milliseconds()> holdCheck_;
    std::chrono::milliseconds maxHold_{0};
    std::chrono::steady_clock::duration holdLeft_{};  // a bejáró szál: a mostani bejárás ennyit várhat még
    bool rootsSet_ = false;                           // az első setRoots az indulásé, nem a felhasználóé
    std::atomic<size_t> scanned_{0};
    std::atomic<uint64_t> rev_{0};
    std::string lastErrorLogSig_;
    /** A már beolvasott CUE-k és CUESHEET címkék (útvonal szerint; csak a bejáró szál használja): az időszakos
     *  újrabejárás a változatlan fájlokat nem olvassa újra. */
    std::unordered_map<std::string, std::shared_ptr<const CueEntry>> cueCache_;
    std::mutex cvMutex_;
    std::condition_variable cv_;
    std::function<std::string()> loadCache_;
    std::function<void(const std::string&)> saveCache_;
    std::chrono::milliseconds scanStartDelay_{20};
};

/** Gyorsítótár szerializálás JSON formátumba (version: 1). */
std::string serializeCache(const Index& idx, const std::vector<std::string>& roots, const FilmInfos& films = {});
/** Gyorsítótár deszerializálás JSON-ból; nullptr, ha sérült vagy nem egyezik a verzió / gyökér. films: a filmek adatai, ha kell. */
std::shared_ptr<Index> parseCache(const std::string& doc, const std::vector<std::string>& roots, FilmInfos* films = nullptr);
/** Teljes Index felépítése meglévő Track listából (gyorsítótár azonnali betöltéséhez). */
std::shared_ptr<Index> buildIndexFromTracks(const std::vector<std::string>& roots, std::vector<Track> tracks, std::vector<std::string> videoPaths = {});

/**
 * A hangfájl mappájának képe (cover / folder / front / album / albumart .jpg / .jpeg / .png), ugyanúgy, mint a
 * zenetárban; a lejátszó ezt mutatja, ha a fájlba nincs borító ágyazva. false: nincs ilyen kép.
 */
bool folderCover(const std::string& audioPath, std::string& mime, std::string& bytes);

} // namespace ee_analyzer::library
