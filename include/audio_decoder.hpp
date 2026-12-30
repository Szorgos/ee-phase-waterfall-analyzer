#pragma once
/**
 * @file audio_decoder.hpp
 * @brief Hangfájlok dekódolása a beépített lejátszóhoz (2.x): FLAC, WAV, AIFF, MP3 (és MPEG Layer II), Ogg Vorbis, ALAC és AAC (M4A / CAF / ADTS AAC), Opus, WavPack, Monkey's Audio, DSD (DSF, DSDIFF).
 *
 * A dekóderek a third_party/decoders és third_party/faad2 könyvtárai (libFLAC, dr_wav, dr_mp3, stb_vorbis, Apple ALAC,
 * FAAD2, libxaac, libopus, WavPack, MACLib). A kimenet 32 bites lebegőpontos, a fájl saját csatornaszámával és mintavételi frekvenciájával;
 * az átalakítást (sztereóra, a kimenet frekvenciájára) a lejátszó és a rendszer végzi. A 24 bitnél finomabb forrás (32 bites egész,
 * 64 bites lebegőpontos) mintái kerekítés nélkül is kérhetők (wide, readWide).
 */
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "track_memory.hpp"

namespace ee_analyzer::player {

/** A fájl címkéi. Az üres mező: nincs ilyen címke (a cím helyett a lejátszó a fájlnevet mutatja). */
struct TrackTags {
    std::string title, artist, album;
    std::string albumArtist;              // ha nincs előadó, az előadó helyén is ez áll (finalizeTags)
    int track = 0, disc = 0, year = 0;    // 0: nincs megadva
    std::string genre;                    // műfaj (az ID3 számkódja szöveggé alakítva); üres: nincs megadva
    std::string artMime;   // a borító típusa (pl. "image/jpeg"); üres: nincs borító
    std::string art;       // a borító bájtjai
    // Dalszöveg a címkéből, nyersen (lyrics.hpp értelmezi): a lyrics sima vagy LRC-formájú, a lyricsSynced LRC-formájú
    std::string lyrics, lyricsSynced;
    std::string cueSheet;  // a fájlba ágyazott CUESHEET címke szövege (FLAC, WavPack, Monkey's Audio); üres: nincs (cue_sheet.hpp)
    // ReplayGain (REPLAYGAIN_* Vorbis / APE / ID3 TXXX, Opusnál R128_* is): dB a -18 LUFS-os referenciához, csúcs
    // lineárisan; NAN: nincs megadva
    float rgTrackGain = NAN, rgTrackPeak = NAN, rgAlbumGain = NAN, rgAlbumPeak = NAN;
};

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;
    virtual uint32_t sampleRate() const = 0;
    virtual uint32_t channels() const = 0;
    /** A hossz mintakeretben; 0: ismeretlen (ilyenkor a tekerés nem engedélyezett). */
    virtual uint64_t totalFrames() const = 0;
    /** Legfeljebb `frames` keret, csatornánként váltakozva (interleaved); 0: a fájl vége (vagy olvasási hiba). */
    virtual size_t read(float* interleaved, size_t frames) = 0;
    /**
     * Széles forrásnál (wide) mint a read(), de a minták pontosan (az egész a kettő hatványával osztva). A két olvasás közös helyről
     * halad, tetszőlegesen váltogatható, és a read() bitre ugyanennek a float-ra kerekített értéke. Élő folyam (internetrádió) és nem
     * széles forrás itt nem ad hangot (0).
     */
    virtual size_t readWide(double* interleaved, size_t frames) { (void)interleaved; (void)frames; return 0; }
    /** Ugrás a megadott keretre; false: nem sikerült (a pozíció ilyenkor határozatlan). */
    virtual bool seek(uint64_t frame) = 0;
    /** A forrás bitmélysége (a kijelzéshez); 0: ismeretlen vagy veszteséges / nincs értelmezve. */
    virtual uint32_t bitsPerSample() const { return 0; }
    /**
     * Széles forrás: a mintája nem biztos, hogy elfér a read() 32 bites lebegőpontos kimenetében (24 bit mantissza), ezért ott
     * kerekedhet; pontosan a readWide() adja. A fájl fajtája dönt, nem a tartalma: a legfeljebb 24 értékes bitet használó 32 bites
     * egész fájl is széles, mert ezt előre nem tudni.
     */
    virtual bool wide() const { return exceedsFloat32(bitsPerSample(), false); }
    /** A wide() feltétele, egy helyen: 24 bitnél több egész, illetve 32 bitnél több lebegőpontos minta. */
    static constexpr bool exceedsFloat32(uint32_t bits, bool isFloat) { return bits > (isFloat ? 32u : 24u); }
    /** DSD-forrásnál az eredeti 1 bites mintavétel Hz-ben (pl. 2822400); egyébként 0. */
    virtual uint32_t dsdSampleRate() const { return 0; }
    /** Többcsatornás -> sztereó lekeverés erősítése (alap: 1,0; 5+ csatornás AAC-nél a korábbi FAAD2 DM_MUL: 0,32037724). */
    virtual float downmixGain() const { return 1.0f; }
    /** 4 csatornás kimenetnél true, ha a csatornasorrend L, R, C, Cs (AAC/ALAC); false, ha FL, FR, RL, RR (FLAC/WAV/Vorbis/Opus). */
    virtual bool fourChannelIsLrcCs() const { return false; }
    /** Élő hálózati folyam (internetrádió): a „most szól” adatai menet közben változnak (liveInfo). */
    virtual bool isLive() const { return false; }
    /** Élő folyamnál a hallott rész címe, előadója és az állomás neve (szálbiztos). */
    virtual void liveInfo(std::string& title, std::string& artist, std::string& album) const {
        (void)title; (void)artist; (void)album;
    }
    const TrackTags& tags() const { return tags_; }
    /**
     * Ha a path a mostani szám közvetlen folytatása ugyanabban a fájlban (CUE-s lemez következő száma, cue_sheet.hpp),
     * a folytatás a már megnyitott dekóderrel; különben nullptr. A két dekóder közös állapotot használ: csak ugyanazon
     * zár alatt hívhatók.
     */
    virtual std::unique_ptr<AudioDecoder> openNext(const std::string& path) { (void)path; return nullptr; }

protected:
    /** A read() a readWide()-ból, float-ra kerekítve. */
    size_t readRounded(float* out, size_t frames) {
        const size_t ch = channels();
        if (roundBuf_.size() < frames * ch) roundBuf_.resize(frames * ch);
        const size_t n = readWide(roundBuf_.data(), frames);
        for (size_t i = 0; i < n * ch; ++i) out[i] = static_cast<float>(roundBuf_[i]);
        return n;
    }

    TrackTags tags_;

private:
    std::vector<double> roundBuf_;
};

/**
 * Így olvas a lejátszó. A lebegőpontos fájlban (WAV, AIFF, WavPack, APE) nem véges minta is állhat; egyetlen ilyen a szűrők állapotát
 * végleg elrontaná, ezért nulla lesz belőle. Minden más minta bitre változatlan.
 */
inline size_t readFinite(AudioDecoder& dec, float* out, size_t frames) {
    const size_t got = dec.read(out, frames), n = got * dec.channels();
    for (size_t i = 0; i < n; ++i)
        if (!std::isfinite(out[i])) out[i] = 0.0f;
    return got;
}
/** Ugyanez széles forrásnál: a pontos minták és a float-ra kerekítettjük. A float tartományán kívül eső minta itt is nulla. */
inline size_t readFiniteWide(AudioDecoder& dec, double* exact, float* rounded, size_t frames) {
    const size_t got = dec.readWide(exact, frames), n = got * dec.channels();
    for (size_t i = 0; i < n; ++i) {
        rounded[i] = static_cast<float>(exact[i]);
        if (!std::isfinite(rounded[i])) exact[i] = rounded[i] = 0.0f;
    }
    return got;
}

/**
 * Virtuális SACD ISO útvonal szétbontása: "<valódi.iso>#<sorszám>" (1-től számozva).
 * Csak akkor ad vissza true-t, ha az utolsó '#' előtti rész ".iso"-ra végződik (kis-/nagybetű független),
 * utána csak ASCII számjegyek állnak (1..255), és ha `requireFileExists == true`, az ISO-fájl létezik.
 */
bool splitVirtualPath(const std::string& path, std::string& isoPath, uint32_t& trackNo,
                      bool requireFileExists = true);

/** A kiterjesztés alapján támogatott-e (.flac, .wav, .aif, .aiff, .aifc, .mp3, .mp2, .ogg, .oga, .m4a, .aac, .alac, .caf, .opus, .wv, .ape, .dsf, .dff, .iso és <iso>#<N>); a tartalmat az openDecoder / probeSacdIso ellenőrzi. */
bool isSupportedFile(const std::string& path);

/**
 * A fájl megnyitása a kiterjesztésnek megfelelő dekóderrel; nullptr: nem nyitható (error: a magyarázat).
 * probe = true: csak a címkék és az adatok kellenek (zenetár): MP3-nál a hosszt csak a Xing / Info fejlécből veszi
 * (különben 0, ismeretlen), a fájlt nem olvassa végig.
 * A CUE-s lemezek számai (<lemez.cue>#<N>, <lemez.flac>#<N>; cue_sheet.hpp) is így nyílnak meg.
 */
/** src: ha adott, a dekóder a fájl bájtjait innen olvassa (a path ilyenkor csak a formátumot adja); CUE-hoz és SACD ISO-hoz nem használt. */
std::unique_ptr<AudioDecoder> openDecoder(const std::string& path, std::string* error = nullptr, bool probe = false,
                                          std::shared_ptr<ByteSource> src = nullptr);

/** Belső segédek (a tesztek is használják). */
namespace detail {
/** ID3v2 címke (a teljes blokk a 10 bájtos fejléccel) feldolgozása: cím, előadó, album, borító. */
void parseId3v2(const uint8_t* data, size_t size, TrackTags& out);
/** FLAC PICTURE blokk (a METADATA_BLOCK_PICTURE Vorbis-megjegyzés tartalma is ez) feldolgozása. */
bool parseFlacPicture(const uint8_t* data, size_t size, std::string& mime, std::string& bytes, uint32_t& type);
/** Vorbis-megjegyzés (pl. "TITLE=Valami") beírása a címkékbe; a METADATA_BLOCK_PICTURE base64 borítót is. */
void applyVorbisComment(const char* comment, size_t len, TrackTags& out);
/** ReplayGain-címke a kulcs szerint (REPLAYGAIN_TRACK_GAIN, …, R128_TRACK_GAIN, R128_ALBUM_GAIN); false: nem ilyen kulcs. */
bool applyReplayGain(const std::string& key, const std::string& value, TrackTags& out);
/** Dalszöveg-címke a kulcs szerint (LYRICS, UNSYNCEDLYRICS, SYNCEDLYRICS, …); false: nem ilyen kulcs. */
bool applyLyrics(const std::string& key, const std::string& value, TrackTags& out);
/** A címkék kiegészítése a feldolgozás végén: az előadó helyén az albumelőadó, ha az előadó hiányzik. */
void finalizeTags(TrackTags& t);
/** Szám az elején ("3/12" -> 3, "2009-05-01" -> 2009); 0, ha nincs. */
int leadingNumber(const std::string& s);
/** Az ID3v1 szabványos műfaja (0–79); üres, ha a szám nem szabványos. */
std::string id3v1Genre(int n);
/** Műfaj szövegként: "(17)" és "17" -> "Rock", "(17)Egyedi" -> "Egyedi", "(RX)" -> "Remix"; a szöveg marad. */
std::string normalizeGenre(const std::string& raw);
/** Forrás csatornasorrendje többcsatornás (3–8 ch) dekódereknél. */
enum class ChannelOrder { Vorbis, Alac };
/**
 * 3–8 csatornás váltakozó (interleaved) keretek helyben történő átrendezése WAV/SMPTE sorrendbe
 * (L, R, C, LFE, hátsók/oldalsók). 1–2 csatornánál nem módosít; foglalásmentes.
 */
void reorderChannelsToWav(float* interleaved, size_t frames, uint32_t channels, ChannelOrder srcOrder);
void reorderChannelsToWav(double* interleaved, size_t frames, uint32_t channels, ChannelOrder srcOrder);
}

} // namespace ee_analyzer::player
