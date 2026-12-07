#pragma once
/**
 * @file sacd_iso.hpp
 * @brief Kísérleti SACD ISO-képfájl értelmező és hangfolyam-olvasó (csak sztereó TWOCHTOC terület).
 *
 * Bájtelrendezési referencia (önálló C++20 megvalósítás, forráskód-átvétel nélkül):
 *  - sacd-ripper (https://github.com/sacd-ripper/sacd-ripper), libs/libsacd/
 *    (`scarletbook.h`, `scarletbook_read.c`, `sacd_reader.c`),
 *    commit: 01c90ddafb0256f3eb194d2c62e7ee5ba14b1c12 (GPL-2.0-or-later).
 *
 * Korlátozások:
 *  - Csak kész, olvasható ISO-képfájlt kezel; fizikai lemezolvasás és másolásvédelem-megkerülés nincs.
 *  - NINCS MEGVALÓSÍTVA: többcsatornás SACD-terület (MULCHTOC) lejátszása (csak a sztereó TWOCHTOC).
 *  - NINCS MEGVALÓSÍTVA: nem latin karakterkészletek (Shift-JIS, KSC 5601, GB2312, BIG5) szövegdekódolása;
 *    ezeknél a szám címe „<N>. szám”, az album az ISO fájlneve kiterjesztés nélkül.
 */
#include "dsd.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ee_analyzer::sacd {

/** A Scarlet Book területi TOC `frame_format` mezője (scarletbook.h: frame_format_t). */
enum class FrameFormat : uint8_t {
    Dst = 0,       // DST veszteségmentes tömörítés (1/75 s keretek)
    Dsd3In14 = 2,  // Tömörítetlen nyers DSD, 3 keret 14 szektorban
    Dsd3In16 = 3,  // Tömörítetlen nyers DSD, 3 keret 16 szektorban
    Unknown = 255
};

/** Egyetlen sztereó SACD szám metaadatai és helye az ISO-képfájlban. */
struct SacdTrackInfo {
    uint32_t trackNumber = 0;     // 1-től számozva (a sztereó területen)
    uint32_t startLsn = 0;        // kezdő logikai szektorszám (SACDTRL1)
    uint32_t lengthLsn = 0;       // hossz szektorokban (SACDTRL1)
    uint32_t startFrame = 0;      // kezdő keret-időkód 1/75 s egységben (SACDTRL2)
    uint32_t durationFrames = 0;  // időtartam 1/75 s keretekben (SACDTRL2)

    std::string title;
    std::string artist;
    std::string album;
    std::string albumArtist;
    std::string genre;
    int disc = 0;
    int year = 0;

    double durationSec() const { return static_cast<double>(durationFrames) / 75.0; }
};

/** Az SACD ISO lemez és sztereó területének kiolvasott szerkezete. */
struct SacdDiscInfo {
    uint32_t sectorSize = 2048;       // 2048 (szabványos ISO) vagy 2064 (raw 12+2048+4)
    uint32_t sectorHeaderSkip = 0;    // 0 (2048 B) vagy 12 (2064 B)
    uint64_t totalSectors = 0;

    bool hasStereo = false;
    bool hasMultiChannel = false;
    FrameFormat stereoFormat = FrameFormat::Unknown;
    uint32_t stereoChannels = 2;
    uint32_t dsdSampleRate = 2822400; // DSD64 (64 * 44,1 kHz)
    uint32_t areaTrackStartLsn = 0;
    uint32_t areaTrackEndLsn = 0;

    std::string albumTitle;
    std::string albumArtist;
    std::string genre;
    int disc = 0;
    int year = 0;

    std::vector<SacdTrackInfo> tracks;
};

/** A probeSacdIso eredménykódja. */
enum class ProbeStatus {
    Ok,                // Érvényes SACD ISO, van sztereó (TWOCHTOC) terület
    NotSacd,           // Nem SACD-képfájl (pl. adat-ISO, hiányzó SACDMTOC)
    MultiChannelOnly,  // Érvényes SACD ISO, de csak többcsatornás területe van
    Error              // Olvasási vagy hibás/csonka SACD szerkezeti hiba
};

/**
 * SACD ISO fejlécének, Master TOC-jának és sztereó területi TOC-jának (TWOCHTOC) gyors felolvasása.
 * Zenetár-bejáráshoz és megnyitás előtti ellenőrzéshez; hangszektorokat nem olvas.
 */
ProbeStatus probeSacdIso(const std::string& isoPath, SacdDiscInfo& out, std::string& error);

/**
 * Egyetlen sztereó SACD szám megnyitása nyers MSB-first DSD forrásként (DsdRawSource).
 * Mind a DSD→PCM dekóder, mind a DoP 1.1 kimenet ezen a felületen olvassa a számot.
 * `trackNo`: 1-től számozott sztereó számsorszám.
 */
std::unique_ptr<dsd::DsdRawSource> openSacdIsoTrack(const std::string& isoPath,
                                                    uint32_t trackNo,
                                                    SacdTrackInfo* outTrackInfo,
                                                    std::string& error);

} // namespace ee_analyzer::sacd
