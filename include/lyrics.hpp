#pragma once
/**
 * @file lyrics.hpp
 * @brief A szóló szám szövege a felhasználó saját fájljaiból: a hangfájl melletti .lrc / .txt, illetve a hangfájl címkéje.
 *        Hálózatról semmit nem tölt le.
 *
 * Források, sorrendben (az időzített szöveg mindig megelőzi az időzítés nélkülit):
 *   1. azonos nevű .lrc, időzítéssel;  2. időzített címke (ID3 SYLT, SYNCEDLYRICS, vagy LRC-formájú szövegcímke);
 *   3. azonos nevű .lrc, időzítés nélkül;  4. szövegcímke (USLT, LYRICS, ©lyr, APE Lyrics);  5. azonos nevű .txt.
 *
 * A beolvasás a LyricsService saját szálán fut: a lejátszó, a hangszál és a híd soha nem vár a lemezre vagy a NAS-ra.
 *
 * NINCS MEGVALÓSÍTVA: szöveg a virtuális számokhoz (SACD ISO "<iso>#N", CUE "<cue>#N"; a hely: sidecarStem()), a
 * szavankénti idők megőrzése (a jelek kikerülnek), MPEG-keretben megadott SYLT-időpontok, valamint a Windows-1250 /
 * 1252-n kívüli régi kódlapok.
 */
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "media_session.hpp"

namespace ee_analyzer::lyrics {

constexpr size_t kMaxBytes = 512u << 10;    // ennél nagyobb fájlt vagy címkét nem használunk
constexpr size_t kMaxLines = 5000;
constexpr size_t kMaxLineChars = 1000;      // karakter (kódpont), nem bájt
/** A kibontott szöveg (minden ismétléssel) legfeljebb ennyi bájt; fölötte nincs szöveg. A híd 16 MB-nál bontana. */
constexpr size_t kMaxExpandedBytes = 1u << 20;

struct Line {
    double t = 0.0;      // másodperc (csak időzített szövegnél), az [offset:] már beleszámolva
    std::string text;    // UTF-8; az azonos idejű sorok '\n'-nel összefűzve; üres: hangszeres rész
};

struct Document {
    std::string source;  // "lrc", "tag", "txt"; üres: nincs szöveg
    bool synced = false;
    std::vector<Line> lines;
    bool empty() const { return lines.empty(); }
};

/**
 * Nyers szövegbájtok UTF-8-ra: BOM (UTF-8, UTF-16), különben UTF-8 (egy-egy sérült bájt helyén U+FFFD), különben
 * egybájtos: alapból Windows-1252; ha csak magyar ékezetes betűk vannak benne, és köztük az ő / ű helyén álló bájt is,
 * Windows-1250. A kimenet mindig érvényes UTF-8. false: nem szöveg (nulla bájt van benne).
 * (A cue::toUtf8 szabálya ugyanez, a sérült bájtok pótlása nélkül; az ágak összefésülésekor ezt érdemes megtartani.)
 */
bool toUtf8(const std::string& raw, std::string& out);

/** Van-e a szövegben legalább két különböző LRC-időbélyeg (vagyis időzített szöveg-e). */
bool isTimed(const std::string& utf8);

/** LRC vagy sima szöveg értelmezése (UTF-8). A synced hamis, ha nincs benne használható időzítés. */
Document parse(const std::string& utf8);

/** A hangfájl melletti szövegfájl nevének alapja (kiterjesztés nélkül); üres: ehhez az útvonalhoz nem kereshető. */
std::string sidecarStem(const std::string& audioPath);

/** A hangfájl szövege a fenti sorrend szerint. Lemezről olvas: valós idejű vagy a hidat kiszolgáló szálról ne hívd. */
Document load(const std::string& audioPath);

/** A "media_lyrics" üzenet: {type, id, source, synced, lines:[{t, text}]}; időzítés nélkül a t hiányzik. */
std::string toJson(const std::string& id, const Document& d);

/** A szóló szám szövegének háttérben futó betöltője. Bármely szálról hívható. */
class LyricsService {
public:
    using Loader = std::function<Document(const std::string& audioPath)>;
    /** loader: a tesztekhez cserélhető (pl. nem válaszoló meghajtó); alapból a load(). */
    explicit LyricsService(Loader loader = load);
    /** Legfeljebb kQuitWait ideig vár a futó beolvasásra; egy nem válaszoló meghajtó a kilépést nem tartja fel. */
    ~LyricsService();
    static constexpr std::chrono::milliseconds kQuitWait{500};
    LyricsService(const LyricsService&) = delete;
    LyricsService& operator=(const LyricsService&) = delete;

    /**
     * A „most szól” adatainak kiegészítése a szöveg azonosítójával (m.lyricsId), ha már betöltődött. Új számnál
     * elindítja a betöltést, és azonnal visszatér. A szám újraindulásakor (ismétlés) újraolvassa a fájlokat.
     */
    void annotate(media::Info& m);
    /** A "media_lyrics" válasz az azonosítóhoz (a mostani és néhány előző szám); ismeretlennél a sorok hiányoznak. */
    std::string reply(const std::string& id) const;

private:
    struct Entry {
        std::string id, json;
    };
    /** A szál és a szolgáltatás közös állapota (a szál a kilépés után is életben tarthatja). */
    struct State {
        std::mutex m;
        std::condition_variable cv;
        std::string path;             // a szám, amelyhez a curId tartozik
        double pos = 0.0;             // a legutóbb látott hely
        std::string curId;
        bool pending = false;
        bool quit = false;
        bool ended = false;           // a szál végzett
        std::deque<Entry> done;       // a legutóbbi szövegek (egy épp úton lévő kéréshez az előzőé is)
    };
    static void run(State& s, const Loader& load);
    std::shared_ptr<State> s_;
};

} // namespace ee_analyzer::lyrics
