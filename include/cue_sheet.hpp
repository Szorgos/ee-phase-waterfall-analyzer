#pragma once
/**
 * @file cue_sheet.hpp
 * @brief Egy fájlba mentett lemez (CUE) számai: a CUE értelmezése, a hozzá tartozó hangfájl megkeresése, és a dekóder,
 *        amely a nagy fájlnak csak az egyik számát adja ki.
 *
 * - Virtuális útvonal: "<lemez.cue>#<N>" (külső CUE), illetve "<lemez.flac>#<N>" (a fájl CUESHEET címkéje;
 *   FLAC, WavPack, Monkey's Audio, Ogg Vorbis, Opus). N a TRACK sorrendje a CUE-ban (1-től); a 0 a lemez elején lévő hosszú rejtett rész („Pregap”).
 * - Egy CUE-kocka 1/75 s. Egy szám vége és a következő eleje ugyanabból a kockaszámból, ugyanazzal a lefelé kerekítéssel
 *   lesz keretszám, ezért a szomszédos számok között nem marad ki és nem ismétlődik minta.
 * - Csak azt a fájlt bontjuk számokra, amelyikben legalább két szám kezdődik. A hibás CUE (nem növekvő időpont, hiányzó
 *   INDEX 01, a fájl végén túli szám) nem érvényes: a zenetár ilyenkor a nagy fájlt mutatja.
 * - A CUE-ból jövő fájlnév nem vezethet ki a CUE mappájából (a ".." és az abszolút út nem érvényesül).
 * NINCS MEGVALÓSÍTVA: a FLAC bináris CUESHEET blokkja, a PREGAP / POSTGAP csendje (nincs a fájlban), a Windows-1250 /
 * 1252-n kívüli régi egybájtos kódlapok; a fájlnévben az ékezetes betűk kis- és nagybetűs, illetve bontott (NFD) alakjának
 * egyeztetése; hosszú MP3 közepéről indulásnál tekerőtábla (a dekóder az elejétől olvas); a „most szól” borítója, ha a
 * hangfájl a CUE almappájában van (a CUE mappájának képe jelenik meg).
 */
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio_decoder.hpp"
#include "dsd.hpp"

namespace ee_analyzer::cue {

constexpr uint64_t kFramesPerSecond = 75;
constexpr uint64_t kToEnd = UINT64_MAX;                       // a szám a fájl végéig tart
constexpr uint64_t kPregapFrames = 5 * kFramesPerSecond;      // eddig az eleji rejtett rész az első számé
constexpr size_t kMaxBytes = 1u << 20;                        // ennél nagyobb CUE-t nem olvasunk
constexpr uint32_t kMaxTracks = 255;                          // a FILE sorokra is
constexpr size_t kMaxText = 1024;                             // egy cím vagy előadó legfeljebb ennyi bájt

struct SheetTrack {
    int number = 0;                       // a TRACK sor száma
    bool audio = true;
    std::string title, performer;
    size_t file = 0;                      // az INDEX 01 fájlja (Sheet::files)
    uint64_t start = kToEnd;              // INDEX 01, CUE-kockában (kToEnd: nincs megadva)
    float rgGain = NAN, rgPeak = NAN;
};

struct Sheet {
    std::string title, performer, genre;
    int year = 0, disc = 0;
    float rgGain = NAN, rgPeak = NAN;     // az albumé
    std::vector<std::string> files;       // a FILE sorok neve
    std::vector<SheetTrack> tracks;
};

/** Egy szám helye a hangfájlban. */
struct Piece {
    uint32_t n = 0;                       // a virtuális útvonal sorszáma
    int number = 0;                       // a kiírt sorszám (0: nincs)
    std::string title, performer;
    uint64_t start = 0, end = kToEnd;     // CUE-kockában
    float rgGain = NAN, rgPeak = NAN;
};

/** A CUE szövege UTF-8-ra, a lyrics::toUtf8 szabályával. false: üres vagy nem szöveg. */
bool toUtf8(const std::string& raw, std::string& out);
/** A CUE értelmezése (a nyers bájtokból). false: hibás. */
bool parse(const std::string& raw, Sheet& out);
/** A fájl számai; üres, ha a fájlt nem kell (kevesebb mint két szám) vagy nem lehet (hibás időpontok) felbontani. */
std::vector<Piece> pieces(const Sheet& s, size_t file);
/** Mind belefér-e a számok kezdete a totalFrames hosszú fájlba (0: ismeretlen hossz, elfogadva). */
bool fits(const std::vector<Piece>& p, uint32_t rate, uint64_t totalFrames);

/** CUE-kockából a hangfájl kerete (lefelé kerekítve; egész számú minta a 75-tel osztható mintavételeknél). */
constexpr uint64_t toAudioFrame(uint64_t cueFrame, uint32_t rate) {
    return (cueFrame / kFramesPerSecond) * rate + (cueFrame % kFramesPerSecond) * rate / kFramesPerSecond;
}

/** A virtuális útvonal szétbontása (lásd a fájl elejét). A fájl létezését nem nézi. */
bool splitPath(const std::string& path, std::string& base, uint32_t& n);
inline bool isTrackPath(const std::string& path) {
    std::string b;
    uint32_t n = 0;
    return splitPath(path, b, n);
}
/** Lehet-e a fájlban CUESHEET címke (a kiterjesztés szerint: .flac, .wv, .ape, .ogg, .oga, .opus).
 *  Csak az ilyen fájl címkéjéből lesznek számok, mert a splitPath is csak ezeket fogadja el. */
bool mayEmbedSheet(const std::string& path);
bool isCueFileName(const std::string& name);

/** Mennyire biztos a hangfájl megtalálása (a kisebb a jobb): több CUE közül a pontosabban rá mutató nyer. */
enum class Match : uint8_t { Exact, Case, Extension, CueName, OnlyFile, None };

/** Egy mappa almappái és hangfájljai; a DirCache a bejárás alatt mappánként egyetlen listázást enged. */
struct DirEntry {
    std::string name;
    bool dir = false;
};
using DirCache = std::unordered_map<std::string, std::vector<DirEntry>>;

/**
 * A FILE sorához tartozó hangfájl a CUE mappájában (vagy a megadott almappájában). only: a CUE-ban egyetlen FILE van,
 * ekkor a CUE nevével egyező, illetve a mappa egyetlen hangfájlja is jó. Üres: nincs meg (match = None).
 */
std::string findAudio(const std::string& cuePath, const std::string& fileRef, bool only, Match& match,
                      DirCache* cache = nullptr);

/** A CUE beolvasása és értelmezése. false: nem olvasható vagy hibás. */
bool readSheet(const std::string& cuePath, Sheet& out);

/** A virtuális útvonal számának dekódere; nullptr: nem nyitható. */
std::unique_ptr<player::AudioDecoder> openTrack(const std::string& path, std::string* error, bool probe);
/** Ugyanaz nyers DSD-forrásként (DoP), ha a hangfájl DSF / DFF. */
std::unique_ptr<dsd::DsdRawSource> openRawTrack(const std::string& path, std::string* error);

} // namespace ee_analyzer::cue
