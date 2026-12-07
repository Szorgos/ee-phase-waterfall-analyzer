/**
 * @file sacd_iso.cpp
 * @brief Kísérleti SACD ISO-képfájl olvasó és DsdRawSource megvalósítás (sztereó TWOCHTOC terület).
 *
 * Bájtelrendezési referencia (önálló C++20 megvalósítás, forráskód-átvétel nélkül):
 *  - sacd-ripper (https://github.com/sacd-ripper/sacd-ripper), libs/libsacd/
 *    (`scarletbook.h`, `scarletbook_read.c`, `sacd_reader.c`),
 *    commit: 01c90ddafb0256f3eb194d2c62e7ee5ba14b1c12 (GPL-2.0-or-later).
 */
#include "sacd_iso.hpp"
#include "dst_decoder.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ee_analyzer::sacd {

namespace {

constexpr uint32_t kLsnSize = 2048u;
constexpr uint32_t kRawSectorSize = 2064u;
constexpr uint32_t kRawSectorSkip = 12u;
constexpr uint32_t kMasterTocLenSectors = 10u;
constexpr uint32_t kMaxAreaTocSectors = 96u;
constexpr uint32_t kSacdSampleRate = 2822400u;
constexpr uint32_t kSacdFrameRate = 75u;
constexpr uint32_t kFrameBytesPerCh = 4704u;        // 2822400 / (75 * 8)
constexpr uint32_t kMaxDstFrameBytes = 64u * 1024u; // 65536 B (MAX_DST_SIZE)
constexpr uint32_t kMaxPacketBytes = 2045u;
constexpr uint8_t kDataTypeAudio = 2u;

// Karakterkészlet-kódok (scarletbook.h: character_set_t)
constexpr uint8_t kCharsetIso646 = 1u;
constexpr uint8_t kCharsetIso8859_1 = 2u;
constexpr uint8_t kCharsetIso8859_1Esc = 7u;

// Track szövegtípusok (scarletbook.h: track_type_t)
constexpr uint8_t kTrackTypeTitle = 0x01u;
constexpr uint8_t kTrackTypePerformer = 0x02u;

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize(static_cast<size_t>(n - 1));
    return w;
}
#endif

std::string isoStemFromPath(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name.resize(dot);
    return name;
}

bool tagEq8(const uint8_t* p, const char* id8) {
    return std::memcmp(p, id8, 8) == 0;
}

uint32_t timecodeToFrames(uint8_t minutes, uint8_t seconds, uint8_t frames) {
    return static_cast<uint32_t>(minutes) * 60u * kSacdFrameRate +
           static_cast<uint32_t>(seconds) * kSacdFrameRate +
           static_cast<uint32_t>(frames);
}

bool isSupportedLatinCharset(uint8_t charsetCode) {
    const uint8_t cs = charsetCode & 0x07u;
    return cs == kCharsetIso646 || cs == kCharsetIso8859_1 || cs == kCharsetIso8859_1Esc;
}

/**
 * ISO 646 (ASCII) vagy ISO 8859-1 null-terminált karakterlánc átalakítása UTF-8-ra.
 * Nem latin karakterkészletek (Shift-JIS, KSC 5601, GB2312, BIG5): NINCS MEGVALÓSÍTVA -> üres szöveg.
 */
std::string decodeLatinToUtf8(const uint8_t* base, size_t maxBytes, size_t offset, uint8_t charsetCode) {
    if (!isSupportedLatinCharset(charsetCode)) return {};
    if (offset == 0 || offset >= maxBytes) return {};
    const uint8_t cs = charsetCode & 0x07u;
    std::string out;
    for (size_t i = offset; i < maxBytes && i < offset + 255u; ++i) {
        const uint8_t b = base[i];
        if (b == 0) break;
        if (b < 0x20u) {
            out.push_back(' ');
        } else if (b < 0x80u) {
            out.push_back(static_cast<char>(b));
        } else if (cs == kCharsetIso8859_1 || cs == kCharsetIso8859_1Esc) {
            out.push_back(static_cast<char>(0xC0u | (b >> 6)));
            out.push_back(static_cast<char>(0x80u | (b & 0x3Fu)));
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    size_t lead = 0;
    while (lead < out.size() && out[lead] == ' ') ++lead;
    if (lead > 0) out.erase(0, lead);
    return out;
}

std::string decodeInlineLatinToUtf8(const uint8_t* ptr, size_t maxLen, uint8_t charsetCode) {
    if (!isSupportedLatinCharset(charsetCode) || maxLen == 0) return {};
    const uint8_t cs = charsetCode & 0x07u;
    std::string out;
    const size_t lim = std::min<size_t>(maxLen, 255u);
    for (size_t i = 0; i < lim; ++i) {
        const uint8_t b = ptr[i];
        if (b == 0) break;
        if (b < 0x20u) {
            out.push_back(' ');
        } else if (b < 0x80u) {
            out.push_back(static_cast<char>(b));
        } else if (cs == kCharsetIso8859_1 || cs == kCharsetIso8859_1Esc) {
            out.push_back(static_cast<char>(0xC0u | (b >> 6)));
            out.push_back(static_cast<char>(0x80u | (b & 0x3Fu)));
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    size_t lead = 0;
    while (lead < out.size() && out[lead] == ' ') ++lead;
    if (lead > 0) out.erase(0, lead);
    return out;
}

std::string sacdGenreName(uint8_t category, uint8_t genre) {
    if (category != 1u) return {}; // CATEGORY_GENERAL
    static constexpr const char* kGenres[] = {
        "", "", "Adult Contemporary", "Alternative Rock", "Children's Music", "Classical",
        "Contemporary Christian", "Country", "Dance", "Easy Listening", "Erotic", "Folk",
        "Gospel", "Hip Hop", "Jazz", "Latin", "Musical", "New Age", "Opera", "Operetta",
        "Pop", "Rap", "Reggae", "Rock", "R&B", "Sound Effects", "Soundtrack",
        "Spoken Word", "World Music", "Blues"
    };
    if (genre >= 2u && genre < sizeof(kGenres) / sizeof(kGenres[0])) return kGenres[genre];
    return {};
}

/** 64 bites fájlelérés (4–8 GB+ SACD ISO fájlokhoz, Windows és POSIX alatt egyaránt). */
class SacdFile {
public:
    SacdFile() = default;
    ~SacdFile() { close(); }
    SacdFile(const SacdFile&) = delete;
    SacdFile& operator=(const SacdFile&) = delete;

    bool open(const std::string& path) {
        close();
#ifdef _WIN32
        fp_ = _wfopen(utf8ToWide(path).c_str(), L"rb");
#else
        fp_ = std::fopen(path.c_str(), "rb");
#endif
        if (!fp_) return false;
#ifdef _WIN32
        if (_fseeki64(fp_, 0, SEEK_END) != 0) { close(); return false; }
        const __int64 sz = _ftelli64(fp_);
        if (sz < 0) { close(); return false; }
        size_ = static_cast<uint64_t>(sz);
        _fseeki64(fp_, 0, SEEK_SET);
#else
        if (fseeko(fp_, 0, SEEK_END) != 0) { close(); return false; }
        const off_t sz = ftello(fp_);
        if (sz < 0) { close(); return false; }
        size_ = static_cast<uint64_t>(sz);
        fseeko(fp_, 0, SEEK_SET);
#endif
        return true;
    }

    void close() {
        if (fp_) {
            std::fclose(fp_);
            fp_ = nullptr;
        }
        size_ = 0;
    }

    uint64_t size() const { return size_; }

    bool readAt(uint64_t offset, void* dst, size_t len) {
        if (!fp_) return false;
        if (len == 0) return true;
        if (offset > size_ || len > size_ - offset) return false;
#ifdef _WIN32
        if (_fseeki64(fp_, static_cast<__int64>(offset), SEEK_SET) != 0) return false;
#else
        if (fseeko(fp_, static_cast<off_t>(offset), SEEK_SET) != 0) return false;
#endif
        return std::fread(dst, 1, len, fp_) == len;
    }

    bool readSectors(uint32_t lsn, uint32_t count, uint32_t sectorSize, uint32_t headerSkip, uint8_t* dst) {
        if (count == 0) return true;
        if (sectorSize == kLsnSize && headerSkip == 0) {
            const uint64_t off = static_cast<uint64_t>(lsn) * kLsnSize;
            return readAt(off, dst, static_cast<size_t>(count) * kLsnSize);
        }
        // 2064 bájtos nyers szektorok: szektoronként 12 bájt fejléc átugrása, 2048 bájt adat olvasása
        for (uint32_t i = 0; i < count; ++i) {
            const uint64_t off = static_cast<uint64_t>(lsn + i) * sectorSize + headerSkip;
            if (!readAt(off, dst + static_cast<size_t>(i) * kLsnSize, kLsnSize)) return false;
        }
        return true;
    }

private:
    FILE* fp_ = nullptr;
    uint64_t size_ = 0;
};

/** Megkeresi a SACDMTOC kezdőszektorát (510, 520 vagy 530) 2048 vagy 2064 bájtos szektormérettel. */
bool detectMasterToc(SacdFile& file, uint32_t& outSectorSize, uint32_t& outHeaderSkip, uint32_t& outMasterLsn) {
    static constexpr uint32_t kCandidates[] = {510u, 520u, 530u};
    uint8_t sig[8]{};
    // 1. Szabványos 2048 bájtos ISO
    for (uint32_t lsn : kCandidates) {
        if (file.readAt(static_cast<uint64_t>(lsn) * kLsnSize, sig, 8) && tagEq8(sig, "SACDMTOC")) {
            outSectorSize = kLsnSize;
            outHeaderSkip = 0u;
            outMasterLsn = lsn;
            return true;
        }
    }
    // 2. Nyers 2064 bájtos szektoros ISO (12 bájt fejléc + 2048 bájt adat + 4 bájt EDC)
    for (uint32_t lsn : kCandidates) {
        const uint64_t off = static_cast<uint64_t>(lsn) * kRawSectorSize + kRawSectorSkip;
        if (file.readAt(off, sig, 8) && tagEq8(sig, "SACDMTOC")) {
            outSectorSize = kRawSectorSize;
            outHeaderSkip = kRawSectorSkip;
            outMasterLsn = lsn;
            return true;
        }
    }
    return false;
}

bool readAreaBlock(SacdFile& file, const SacdDiscInfo& disc, uint32_t toc1Start, uint32_t toc2Start,
                   uint16_t tocSize, std::vector<uint8_t>& outArea, const char* expectedTag) {
    if (tocSize == 0 || tocSize > kMaxAreaTocSectors) return false;
    outArea.resize(static_cast<size_t>(tocSize) * kLsnSize);
    auto tryRead = [&](uint32_t startLsn) -> bool {
        if (startLsn == 0) return false;
        if (!file.readSectors(startLsn, tocSize, disc.sectorSize, disc.sectorHeaderSkip, outArea.data())) return false;
        if (expectedTag && !tagEq8(outArea.data(), expectedTag)) return false;
        return true;
    };
    return tryRead(toc1Start) || tryRead(toc2Start);
}

ProbeStatus parseDisc(SacdFile& file, const std::string& isoPath, SacdDiscInfo& out, std::string& error) {
    out = {};
    uint32_t masterLsn = 0;
    if (!detectMasterToc(file, out.sectorSize, out.sectorHeaderSkip, masterLsn)) {
        error = "Nem SACD ISO-képfájl (hiányzó SACDMTOC fejléc).";
        return ProbeStatus::NotSacd;
    }
    out.totalSectors = file.size() / out.sectorSize;

    std::vector<uint8_t> masterData(static_cast<size_t>(kMasterTocLenSectors) * kLsnSize);
    if (!file.readSectors(masterLsn, kMasterTocLenSectors, out.sectorSize, out.sectorHeaderSkip, masterData.data())) {
        error = "Csonka SACD Master TOC blokk.";
        return ProbeStatus::Error;
    }

    const uint8_t* mt = masterData.data();
    if (!tagEq8(mt, "SACDMTOC")) {
        error = "Érvénytelen SACDMTOC fejléc.";
        return ProbeStatus::NotSacd;
    }
    const uint8_t verMajor = mt[8];
    const uint8_t verMinor = mt[9];
    if (verMajor > 1u || (verMajor == 1u && verMinor > 20u)) {
        error = "Nem támogatott SACD Master TOC verzió.";
        return ProbeStatus::Error;
    }

    const uint16_t albumSeq = dsd::readBe16(mt + 18);
    if (albumSeq > 0) out.disc = static_cast<int>(albumSeq);

    const uint32_t area1Toc1 = dsd::readBe32(mt + 64);
    const uint32_t area1Toc2 = dsd::readBe32(mt + 68);
    const uint32_t area2Toc1 = dsd::readBe32(mt + 72);
    const uint32_t area2Toc2 = dsd::readBe32(mt + 76);
    const uint16_t area1Size = dsd::readBe16(mt + 84);
    const uint16_t area2Size = dsd::readBe16(mt + 86);
    const uint16_t discYear = dsd::readBe16(mt + 120);
    if (discYear >= 1900u && discYear <= 2100u) out.year = static_cast<int>(discYear);

    // Műfaj: album_genre[0] (offset 40) vagy disc_genre[0] (offset 104)
    out.genre = sacdGenreName(mt[40], mt[43]);
    if (out.genre.empty()) out.genre = sacdGenreName(mt[104], mt[107]);

    // Master Text (SACDText: 1..8. szektor, locales[0..7] az offset 136-tól)
    const uint8_t textAreaCount = std::min<uint8_t>(mt[128], 8u);
    const uint8_t scanLangs = (textAreaCount > 0) ? textAreaCount : 1u;
    int chosenMasterLang = -1;
    for (uint8_t li = 0; li < scanLangs; ++li) {
        const uint8_t cs = mt[136u + static_cast<size_t>(li) * 4u + 2u];
        const uint8_t* sec = masterData.data() + static_cast<size_t>(1u + li) * kLsnSize;
        if (tagEq8(sec, "SACDText") && isSupportedLatinCharset(cs)) {
            chosenMasterLang = static_cast<int>(li);
            break;
        }
    }
    if (chosenMasterLang >= 0) {
        const uint8_t cs = mt[136u + static_cast<size_t>(chosenMasterLang) * 4u + 2u];
        const uint8_t* st = masterData.data() + static_cast<size_t>(1u + chosenMasterLang) * kLsnSize;
        const uint16_t albumTitlePos = dsd::readBe16(st + 16);
        const uint16_t albumArtistPos = dsd::readBe16(st + 18);
        const uint16_t discTitlePos = dsd::readBe16(st + 32);
        const uint16_t discArtistPos = dsd::readBe16(st + 34);
        out.albumTitle = decodeLatinToUtf8(st, kLsnSize, albumTitlePos, cs);
        if (out.albumTitle.empty()) out.albumTitle = decodeLatinToUtf8(st, kLsnSize, discTitlePos, cs);
        out.albumArtist = decodeLatinToUtf8(st, kLsnSize, albumArtistPos, cs);
        if (out.albumArtist.empty()) out.albumArtist = decodeLatinToUtf8(st, kLsnSize, discArtistPos, cs);
    }
    // Nem latin karakterkészletnél (NINCS MEGVALÓSÍTVA) vagy hiányzó albumcímnél: az ISO fájlneve kiterjesztés nélkül
    if (out.albumTitle.empty()) {
        out.albumTitle = isoStemFromPath(isoPath);
    }

    // Többcsatornás terület jelenlétének ellenőrzése (csak észleléshez; lejátszása NINCS MEGVALÓSÍTVA)
    if (area2Toc1 > 0 || area2Toc2 > 0) {
        std::vector<uint8_t> mchCheck;
        if (readAreaBlock(file, out, area2Toc1, area2Toc2, std::min<uint16_t>(area2Size, 1u), mchCheck, "MULCHTOC")) {
            out.hasMultiChannel = true;
        }
    }

    // Sztereó terület (TWOCHTOC) beolvasása
    std::vector<uint8_t> areaData;
    if (area1Toc1 == 0 && area1Toc2 == 0) {
        if (out.hasMultiChannel) {
            error = "NINCS MEGVALÓSÍTVA: csak többcsatornás SACD-terület.";
            return ProbeStatus::MultiChannelOnly;
        }
        error = "Az SACD ISO nem tartalmaz sztereó területet (TWOCHTOC).";
        return ProbeStatus::Error;
    }
    if (!readAreaBlock(file, out, area1Toc1, area1Toc2, area1Size, areaData, "TWOCHTOC")) {
        if (out.hasMultiChannel) {
            error = "NINCS MEGVALÓSÍTVA: csak többcsatornás SACD-terület.";
            return ProbeStatus::MultiChannelOnly;
        }
        error = "A sztereó SACD terület TOC-ja (TWOCHTOC) nem olvasható vagy hibás.";
        return ProbeStatus::Error;
    }

    const uint8_t* at = areaData.data();
    const uint8_t areaVerMajor = at[8];
    const uint8_t areaVerMinor = at[9];
    if (areaVerMajor > 1u || (areaVerMajor == 1u && areaVerMinor > 20u)) {
        error = "Nem támogatott SACD Area TOC verzió.";
        return ProbeStatus::Error;
    }

    const uint16_t areaTocSectors = std::min<uint16_t>(dsd::readBe16(at + 10), area1Size);
    const uint8_t sampleFreqCode = at[20];
    const uint8_t frameFormatCode = at[21] & 0x0Fu;
    const uint8_t chCount = at[32];
    const uint8_t speakerCfg = (at[33] >> 3) & 0x1Fu;
    const uint8_t trackCount = at[69];
    const uint32_t areaStartLsn = dsd::readBe32(at + 72);
    const uint32_t areaEndLsn = dsd::readBe32(at + 76);

    if (sampleFreqCode != 0x04u) {
        error = "Nem támogatott SACD mintavételi frekvencia (csak DSD64 támogatott).";
        return ProbeStatus::Error;
    }
    if (chCount != 2u || speakerCfg != 0u) {
        if (out.hasMultiChannel) {
            error = "NINCS MEGVALÓSÍTVA: csak többcsatornás SACD-terület.";
            return ProbeStatus::MultiChannelOnly;
        }
        error = "Az SACD terület nem sztereó (2 csatornás).";
        return ProbeStatus::Error;
    }
    if (frameFormatCode != 0u && frameFormatCode != 2u && frameFormatCode != 3u) {
        error = "Nem támogatott SACD keretformátum.";
        return ProbeStatus::Error;
    }
    if (trackCount == 0u) {
        error = "Az SACD sztereó területe nem tartalmaz számot.";
        return ProbeStatus::Error;
    }

    out.hasStereo = true;
    out.stereoFormat = static_cast<FrameFormat>(frameFormatCode);
    out.stereoChannels = chCount;
    out.dsdSampleRate = kSacdSampleRate;
    out.areaTrackStartLsn = areaStartLsn;
    out.areaTrackEndLsn = areaEndLsn;

    // Area nyelv-tábla (languages[0..9], offset 88, 4 bájt / elem)
    std::array<uint8_t, 10> areaCharsets{};
    for (size_t i = 0; i < 10; ++i) {
        areaCharsets[i] = at[88u + i * 4u + 2u];
    }

    out.tracks.resize(trackCount);
    for (uint8_t i = 0; i < trackCount; ++i) {
        out.tracks[i].trackNumber = static_cast<uint32_t>(i) + 1u;
        out.tracks[i].album = out.albumTitle;
        out.tracks[i].albumArtist = out.albumArtist;
        out.tracks[i].genre = out.genre;
        out.tracks[i].disc = out.disc;
        out.tracks[i].year = out.year;
    }

    bool hasTrl1 = false;
    bool hasTrl2 = false;
    bool parsedTrackText = false;
    size_t sacdTextIdx = 0;

    // Az Area TOC további szektorainak bejárása (SACDTRL1, SACDTRL2, SACDTTxt, SACD_IGL, SACD_ACC)
    const size_t areaBytes = static_cast<size_t>(areaTocSectors) * kLsnSize;
    size_t off = kLsnSize;
    while (off + kLsnSize <= areaBytes) {
        const uint8_t* p = areaData.data() + off;
        if (tagEq8(p, "SACDTRL1")) {
            hasTrl1 = true;
            for (uint8_t i = 0; i < trackCount; ++i) {
                out.tracks[i].startLsn = dsd::readBe32(p + 8u + static_cast<size_t>(i) * 4u);
                out.tracks[i].lengthLsn = dsd::readBe32(p + 8u + 255u * 4u + static_cast<size_t>(i) * 4u);
            }
            off += kLsnSize;
        } else if (tagEq8(p, "SACDTRL2")) {
            hasTrl2 = true;
            for (uint8_t i = 0; i < trackCount; ++i) {
                const uint8_t* st = p + 8u + static_cast<size_t>(i) * 4u;
                const uint8_t* du = p + 8u + 255u * 4u + static_cast<size_t>(i) * 4u;
                out.tracks[i].startFrame = timecodeToFrames(st[0], st[1], st[2]);
                out.tracks[i].durationFrames = timecodeToFrames(du[0], du[1], du[2]);
            }
            off += kLsnSize;
        } else if (tagEq8(p, "SACDTTxt")) {
            const uint8_t cs = (sacdTextIdx < areaCharsets.size()) ? areaCharsets[sacdTextIdx] : 0u;
            if (!parsedTrackText && isSupportedLatinCharset(cs)) {
                parsedTrackText = true;
                for (uint8_t i = 0; i < trackCount; ++i) {
                    const uint16_t tpos = dsd::readBe16(p + 8u + static_cast<size_t>(i) * 2u);
                    if (tpos < 8u || static_cast<size_t>(tpos) + 4u > kLsnSize) continue;
                    const uint8_t amount = p[tpos];
                    size_t ptr = static_cast<size_t>(tpos) + 4u;
                    for (uint8_t j = 0; j < amount && ptr + 2u < kLsnSize; ++j) {
                        const uint8_t ttype = p[ptr];
                        ptr += 2u; // típus + 0x20 elválasztó
                        if (ptr < kLsnSize && p[ptr] != 0) {
                            const std::string val = decodeInlineLatinToUtf8(p + ptr, kLsnSize - ptr, cs);
                            if (ttype == kTrackTypeTitle && !val.empty()) {
                                out.tracks[i].title = val;
                            } else if (ttype == kTrackTypePerformer && !val.empty()) {
                                out.tracks[i].artist = val;
                            }
                        }
                        if (j + 1u < amount) {
                            while (ptr < kLsnSize && p[ptr] != 0) ++ptr;
                            while (ptr < kLsnSize && p[ptr] == 0) ++ptr;
                        }
                    }
                }
            }
            ++sacdTextIdx;
            off += kLsnSize;
        } else if (tagEq8(p, "SACD_IGL")) {
            // Opcionális: számonkénti műfaj, ha a lemezműfaj üres (offset 8 + 255*12 + 4 = 3072)
            if (off + 2u * kLsnSize <= areaBytes) {
                for (uint8_t i = 0; i < trackCount; ++i) {
                    if (out.tracks[i].genre.empty()) {
                        const uint8_t* g = p + 3072u + static_cast<size_t>(i) * 4u;
                        out.tracks[i].genre = sacdGenreName(g[0], g[3]);
                    }
                }
            }
            off += 2u * kLsnSize;
        } else if (tagEq8(p, "SACD_ACC")) {
            off += 32u * kLsnSize;
        } else {
            break;
        }
    }

    if (!hasTrl1) {
        error = "Hiányzó SACDTRL1 számlista a sztereó területben.";
        return ProbeStatus::Error;
    }

    // Számadatok kiegészítése (fallback cím, előadó, hossz és szektortartomány)
    for (uint8_t i = 0; i < trackCount; ++i) {
        auto& tr = out.tracks[i];
        if (tr.title.empty()) {
            tr.title = std::to_string(tr.trackNumber) + ". szám";
        }
        if (tr.artist.empty()) {
            tr.artist = out.albumArtist;
        }
        if (tr.lengthLsn == 0) {
            if (i + 1u < trackCount && out.tracks[i + 1u].startLsn >= tr.startLsn) {
                tr.lengthLsn = out.tracks[i + 1u].startLsn - tr.startLsn + 1u;
            } else if (out.areaTrackEndLsn >= tr.startLsn) {
                tr.lengthLsn = out.areaTrackEndLsn - tr.startLsn + 1u;
            }
        }
        if (!hasTrl2 || tr.durationFrames == 0) {
            if (hasTrl2 && i + 1u < trackCount && out.tracks[i + 1u].startFrame > tr.startFrame) {
                tr.durationFrames = out.tracks[i + 1u].startFrame - tr.startFrame;
            } else if (out.stereoFormat == FrameFormat::Dsd3In14) {
                tr.durationFrames = (tr.lengthLsn * 3u) / 14u;
            } else if (out.stereoFormat == FrameFormat::Dsd3In16) {
                tr.durationFrames = (tr.lengthLsn * 3u) / 16u;
            }
        }
    }

    return ProbeStatus::Ok;
}

/** Egy audió szektor előfeldolgozott fejléce (scarletbook.h: audio_sector_t). */
struct ParsedSector {
    bool valid = false;
    bool dstEncoded = false;
    uint8_t packetCount = 0;
    uint8_t frameInfoCount = 0;

    struct PacketInfo {
        bool frameStart = false;
        uint8_t dataType = 0;
        uint16_t length = 0;
        uint16_t dataOffset = 0;
    };
    struct FrameInfo {
        uint32_t timecode = 0;
        uint8_t sectorCount = 0;
    };

    std::array<PacketInfo, 7> packets{};
    std::array<FrameInfo, 7> frames{};
};

ParsedSector parseAudioSectorHeader(const uint8_t* sec) {
    ParsedSector out{};
    const uint8_t hdr = sec[0];
    out.packetCount = (hdr >> 5) & 0x07u;
    out.frameInfoCount = (hdr >> 2) & 0x07u;
    out.dstEncoded = (hdr & 0x01u) != 0;

    if (out.packetCount == 0 || out.packetCount > 7u || out.frameInfoCount > 7u) {
        return out;
    }

    size_t pos = 1u;
    for (uint8_t i = 0; i < out.packetCount; ++i) {
        if (pos + 2u > kLsnSize) return out;
        const uint8_t b0 = sec[pos];
        const uint8_t b1 = sec[pos + 1u];
        out.packets[i].frameStart = ((b0 >> 7) & 1u) != 0;
        out.packets[i].dataType = (b0 >> 3) & 0x07u;
        out.packets[i].length = static_cast<uint16_t>(((static_cast<uint16_t>(b0 & 0x07u)) << 8) | b1);
        pos += 2u;
    }

    const size_t frameInfoSize = out.dstEncoded ? 4u : 3u;
    for (uint8_t i = 0; i < out.frameInfoCount; ++i) {
        if (pos + frameInfoSize > kLsnSize) return out;
        out.frames[i].timecode = timecodeToFrames(sec[pos], sec[pos + 1u], sec[pos + 2u]);
        out.frames[i].sectorCount = out.dstEncoded ? static_cast<uint8_t>((sec[pos + 3u] >> 2) & 0x1Fu) : 0u;
        pos += frameInfoSize;
    }

    for (uint8_t i = 0; i < out.packetCount; ++i) {
        const uint16_t len = out.packets[i].length;
        if (len > kMaxPacketBytes || pos + len > kLsnSize) return out;
        out.packets[i].dataOffset = static_cast<uint16_t>(pos);
        pos += len;
    }

    out.valid = true;
    return out;
}

/**
 * Egyetlen sztereó SACD szám nyers MSB-first DSD forrása (DsdRawSource).
 * Mind a nyers DSD (3-in-14 / 3-in-16), mind a DST (third_party/dst) kereteket kezeli.
 * A read() és seekByte() kizárólag a lejátszó dekóderszálán fut (nem a valós idejű szálon).
 */
class SacdIsoRawSource final : public dsd::DsdRawSource {
public:
    ~SacdIsoRawSource() override {
        if (dstDec_) aq_dst_decoder_destroy(dstDec_);
    }

    bool open(const std::string& isoPath, uint32_t trackNo, SacdTrackInfo* outTrackInfo, std::string& error) {
        if (!file_.open(isoPath)) {
            error = "Az SACD ISO-képfájl nem nyitható meg.";
            return false;
        }
        const ProbeStatus st = parseDisc(file_, isoPath, disc_, error);
        if (st != ProbeStatus::Ok) return false;
        if (trackNo == 0 || trackNo > disc_.tracks.size()) {
            error = "Érvénytelen SACD számsorszám: " + std::to_string(trackNo) + ".";
            return false;
        }

        track_ = disc_.tracks[trackNo - 1u];
        if (track_.durationFrames == 0) {
            error = "Az SACD szám hossza ismeretlen vagy nulla.";
            return false;
        }
        if (outTrackInfo) *outTrackInfo = track_;

        // DST-dekóder előkészítése (DST formátumnál, illetve vegyes szektorok esetére is biztonságosan)
        dstDec_ = aq_dst_decoder_create(disc_.stereoChannels, kSacdSampleRate, kSacdFrameRate);
        if (!dstDec_) {
            error = "A DST-dekóder nem inicializálható SACD ISO-hoz.";
            return false;
        }

        const uint32_t ch = disc_.stereoChannels;
        rawFrameBytes_ = kFrameBytesPerCh * ch;
        totalChannelBytes_ = static_cast<uint64_t>(track_.durationFrames) * static_cast<uint64_t>(kFrameBytesPerCh);

        // Szektor-olvasási határok (a terület végéig legfeljebb kis ráhagyással a határkeret lezárásához)
        const uint64_t maxFileLsn = (disc_.totalSectors > 0) ? (disc_.totalSectors - 1ULL) : 0ULL;
        const uint64_t areaEnd = (disc_.areaTrackEndLsn >= track_.startLsn)
                                     ? std::min<uint64_t>(disc_.areaTrackEndLsn, maxFileLsn)
                                     : maxFileLsn;
        trackEndSearchLsn_ = static_cast<uint32_t>(
            std::min<uint64_t>(areaEnd, static_cast<uint64_t>(track_.startLsn) + track_.lengthLsn));
        streamEndLsn_ = static_cast<uint32_t>(
            std::min<uint64_t>(areaEnd, static_cast<uint64_t>(trackEndSearchLsn_) + 32ULL));

        info_ = {};
        info_.container = dsd::ContainerType::Dsdiff;
        info_.dsdSampleRate = kSacdSampleRate;
        info_.pcmSampleRate = 88200u;
        info_.dopSampleRate = kSacdSampleRate / 16u; // 176400 Hz
        info_.channels = ch;
        info_.bitsPerSample = 8;
        info_.blockSizePerChannel = 1;
        info_.lsbFirst = false;
        info_.sampleCount = totalChannelBytes_ * 8ULL;
        info_.isDst = (disc_.stereoFormat == FrameFormat::Dst);
        info_.dstFrameCount = track_.durationFrames;
        info_.dstFrameRate = kSacdFrameRate;

        decodedFrame_.assign(rawFrameBytes_, dsd::kDsdSilenceByte);
        frameAccum_.reserve(kMaxDstFrameBytes);
        resetStreamAt(track_.startLsn);
        return true;
    }

    const dsd::DsdFileInfo& info() const override { return info_; }
    uint64_t totalChannelBytes() const override { return totalChannelBytes_; }

    bool seekByte(uint64_t chByteOffset) override {
        bytePos_ = std::min(chByteOffset, totalChannelBytes_);
        return true;
    }

    size_t read(uint8_t* dstInterleavedMsb, size_t requestedBytes) override {
        if (bytePos_ >= totalChannelBytes_ || requestedBytes == 0) return 0;
        const size_t avail = static_cast<size_t>(std::min<uint64_t>(requestedBytes, totalChannelBytes_ - bytePos_));
        const uint32_t ch = info_.channels;
        size_t done = 0;

        while (done < avail) {
            const uint64_t cur = bytePos_ + done;
            const uint64_t frameIdx = cur / kFrameBytesPerCh;
            const size_t inFrame = static_cast<size_t>(cur % kFrameBytesPerCh);
            const size_t take = std::min<size_t>(avail - done, kFrameBytesPerCh - inFrame);

            if (cachedFrameIdx_ != frameIdx) {
                loadFrame(frameIdx);
            }

            std::memcpy(dstInterleavedMsb + done * ch, decodedFrame_.data() + inFrame * ch, take * ch);
            done += take;
        }
        bytePos_ += done;
        return done;
    }

private:
    static constexpr uint32_t kCacheSectors = 64u; // 128 KB szekvenciális előolvasási ablak

    const uint8_t* getSector(uint32_t lsn) {
        if (lsn >= disc_.totalSectors) return nullptr;
        if (cacheCount_ > 0 && lsn >= cacheStartLsn_ && lsn < cacheStartLsn_ + cacheCount_) {
            return sectorCache_.data() + static_cast<size_t>(lsn - cacheStartLsn_) * kLsnSize;
        }
        const uint32_t avail = static_cast<uint32_t>(std::min<uint64_t>(kCacheSectors, disc_.totalSectors - lsn));
        if (avail == 0) return nullptr;
        sectorCache_.resize(static_cast<size_t>(avail) * kLsnSize);
        if (!file_.readSectors(lsn, avail, disc_.sectorSize, disc_.sectorHeaderSkip, sectorCache_.data())) {
            cacheCount_ = 0;
            return nullptr;
        }
        cacheStartLsn_ = lsn;
        cacheCount_ = avail;
        return sectorCache_.data();
    }

    void resetStreamAt(uint32_t lsn) {
        curLsn_ = lsn;
        curSecLoaded_ = false;
        curPktIdx_ = 0;
        curFrameInfoIdx_ = 0;
        frameStarted_ = false;
        frameDstEncoded_ = false;
        frameHadSectorCount_ = false;
        frameRemSectors_ = 0;
        frameTc_ = 0;
        frameAccum_.clear();
        streamNextExpectedFrame_ = UINT64_MAX;
    }

    void logLimitedError(const char* what, uint32_t lsn, uint64_t frameIdx, int code) {
        if (errLogCount_ < 10u) {
            ++errLogCount_;
            std::fprintf(stderr,
                         "[aqulify] SACD ISO %s (lsn=%u, keret=%llu, kód=%d) — csenddel pótolva\n",
                         what, lsn, static_cast<unsigned long long>(frameIdx), code);
        }
    }

    /** Egy szektor első keretkezdésének időkódja (bináris kereséshez); false, ha nincs benne keretkezdés. */
    bool sectorFirstTimecode(uint32_t lsn, uint32_t& outTc) {
        const uint8_t* sec = getSector(lsn);
        if (!sec) return false;
        const ParsedSector ps = parseAudioSectorHeader(sec);
        if (!ps.valid || ps.frameInfoCount == 0) return false;
        outTc = ps.frames[0].timecode;
        return true;
    }

    /**
     * Bináris keresés a hangszektorok keret-időkódjai alapján a `targetTc` előtti/azt tartalmazó
     * legnagyobb LSN megtalálására (nyers DSD-hez és változó méretű DST-hez egyaránt).
     */
    uint32_t findSectorForTimecode(uint32_t targetTc) {
        if (targetTc <= track_.startFrame || trackEndSearchLsn_ <= track_.startLsn) {
            return track_.startLsn;
        }
        uint32_t lo = track_.startLsn;
        uint32_t hi = trackEndSearchLsn_;
        uint32_t best = track_.startLsn;

        while (lo <= hi) {
            const uint32_t mid = lo + (hi - lo) / 2u;
            uint32_t tc = 0;
            bool found = false;
            uint32_t probeLsn = mid;

            // Ha `mid` egy hosszú DST-keret közepe (nincs frame_start), keressünk szomszédos szektort
            for (uint32_t step = 0; step <= 16u; ++step) {
                if (mid + step <= hi && sectorFirstTimecode(mid + step, tc)) {
                    probeLsn = mid + step;
                    found = true;
                    break;
                }
                if (step > 0 && mid >= lo + step && sectorFirstTimecode(mid - step, tc)) {
                    probeLsn = mid - step;
                    found = true;
                    break;
                }
            }
            if (!found) break;

            if (tc <= targetTc) {
                best = probeLsn;
                if (probeLsn >= hi) break;
                lo = probeLsn + 1u;
            } else {
                if (probeLsn <= lo) break;
                hi = probeLsn - 1u;
            }
        }
        return best;
    }

    /**
     * Következő teljes keret összegyűjtése a hangszektorokból (DST vagy nyers DSD).
     * Visszatérés: true, ha előállt egy keret (`outTc`, `outDst`, `outData`), false EOF/hiba esetén.
     */
    bool readNextAssembledFrame(uint32_t& outTc, bool& outDst, std::vector<uint8_t>& outData) {
        while (true) {
            if (!curSecLoaded_) {
                if (curLsn_ > streamEndLsn_) {
                    // A folyam végén az utolsó megkezdett keret lezárása, ha kész
                    if (frameStarted_ && !frameAccum_.empty()) {
                        outTc = frameTc_;
                        outDst = frameDstEncoded_;
                        outData.swap(frameAccum_);
                        frameAccum_.clear();
                        frameStarted_ = false;
                        return true;
                    }
                    return false;
                }
                const uint8_t* raw = getSector(curLsn_);
                if (!raw) {
                    ++curLsn_;
                    continue;
                }
                std::memcpy(curSecBuf_.data(), raw, kLsnSize);
                curSec_ = parseAudioSectorHeader(curSecBuf_.data());
                if (!curSec_.valid) {
                    // Hibás/csonka szektor: megkezdett keret megszakítása, következő szektor
                    frameStarted_ = false;
                    frameAccum_.clear();
                    ++curLsn_;
                    continue;
                }
                curSecLoaded_ = true;
                curPktIdx_ = 0;
                curFrameInfoIdx_ = 0;
            }

            if (curPktIdx_ >= curSec_.packetCount) {
                curSecLoaded_ = false;
                ++curLsn_;
                continue;
            }

            const auto& pkt = curSec_.packets[curPktIdx_];
            if (pkt.dataType != kDataTypeAudio) {
                ++curPktIdx_;
                continue;
            }

            if (pkt.frameStart) {
                // Ha az előző keret meg volt kezdve, most lezárjuk és kiadjuk; a mostani csomagot a következő hívás dolgozza fel
                if (frameStarted_ && !frameAccum_.empty()) {
                    outTc = frameTc_;
                    outDst = frameDstEncoded_;
                    outData.swap(frameAccum_);
                    frameAccum_.clear();
                    frameStarted_ = false;
                    return true;
                }
                if (curFrameInfoIdx_ >= curSec_.frameInfoCount) {
                    // Fejléc-ellentmondás: kihagyjuk ezt a csomagot
                    frameStarted_ = false;
                    frameAccum_.clear();
                    ++curPktIdx_;
                    continue;
                }
                const auto& fi = curSec_.frames[curFrameInfoIdx_++];
                frameStarted_ = true;
                frameDstEncoded_ = curSec_.dstEncoded;
                frameHadSectorCount_ = (fi.sectorCount > 0);
                frameRemSectors_ = fi.sectorCount;
                frameTc_ = fi.timecode;
                frameAccum_.clear();
            }

            if (frameStarted_) {
                if (frameAccum_.size() + pkt.length <= kMaxDstFrameBytes) {
                    const uint8_t* src = curSecBuf_.data() + pkt.dataOffset;
                    frameAccum_.insert(frameAccum_.end(), src, src + pkt.length);
                    if (frameDstEncoded_ && frameRemSectors_ > 0) {
                        --frameRemSectors_;
                    }
                } else {
                    // Túlcsorduló hibás keret eldobása
                    frameStarted_ = false;
                    frameAccum_.clear();
                }
            }

            ++curPktIdx_;

            // Azonnali lezárás, ha biztosan teljes a keret (így a szám utolsó kereténél nem kell a következő szektort olvasni)
            if (frameStarted_ && !frameAccum_.empty()) {
                const bool dstComplete = frameDstEncoded_ && frameHadSectorCount_ && (frameRemSectors_ == 0);
                const bool rawComplete = !frameDstEncoded_ && (frameAccum_.size() == rawFrameBytes_);
                if (dstComplete || rawComplete) {
                    outTc = frameTc_;
                    outDst = frameDstEncoded_;
                    outData.swap(frameAccum_);
                    frameAccum_.clear();
                    frameStarted_ = false;
                    return true;
                }
            }
        }
    }

    void decodeAssembledToCache(uint64_t frameIdx, bool isDst, const std::vector<uint8_t>& payload) {
        if (isDst) {
            const int rc = aq_dst_decode_frame(dstDec_, payload.data(), payload.size(),
                                               decodedFrame_.data(), decodedFrame_.size());
            if (rc != 0) {
                std::memset(decodedFrame_.data(), dsd::kDsdSilenceByte, decodedFrame_.size());
                logLimitedError("DST keret dekódolási hiba", curLsn_, frameIdx, rc);
            }
        } else {
            if (payload.size() == rawFrameBytes_) {
                std::memcpy(decodedFrame_.data(), payload.data(), rawFrameBytes_);
            } else {
                const size_t n = std::min<size_t>(payload.size(), rawFrameBytes_);
                if (n > 0) std::memcpy(decodedFrame_.data(), payload.data(), n);
                std::memset(decodedFrame_.data() + n, dsd::kDsdSilenceByte, rawFrameBytes_ - n);
                logLimitedError("csonka nyers DSD keret", curLsn_, frameIdx, static_cast<int>(payload.size()));
            }
        }
    }

    void loadFrame(uint64_t targetFrameIdx) {
        const uint32_t targetTc = track_.startFrame + static_cast<uint32_t>(targetFrameIdx);

        if (streamNextExpectedFrame_ != targetFrameIdx) {
            const uint32_t startLsn = findSectorForTimecode(targetTc);
            resetStreamAt(startLsn);
        }

        std::vector<uint8_t> payload;
        uint32_t tc = 0;
        bool isDst = false;
        uint32_t guardSteps = 0;
        constexpr uint32_t kMaxSkipFrames = 128u;

        while (guardSteps++ < kMaxSkipFrames && readNextAssembledFrame(tc, isDst, payload)) {
            if (tc < targetTc) {
                continue;
            }
            if (tc == targetTc) {
                decodeAssembledToCache(targetFrameIdx, isDst, payload);
                cachedFrameIdx_ = targetFrameIdx;
                streamNextExpectedFrame_ = targetFrameIdx + 1ULL;
                return;
            }
            // Túlléptük a keresett időkódot (hiányzó / hibás keret a fájlban)
            break;
        }

        // Hiányzó vagy hibás keret: csenddel pótoljuk, a folyamot a következő olvasáskor újrapozícionáljuk
        std::memset(decodedFrame_.data(), dsd::kDsdSilenceByte, decodedFrame_.size());
        logLimitedError("hiányzó vagy nem olvasható keret", curLsn_, targetFrameIdx, -1);
        cachedFrameIdx_ = targetFrameIdx;
        streamNextExpectedFrame_ = UINT64_MAX;
    }

    SacdFile file_;
    SacdDiscInfo disc_{};
    SacdTrackInfo track_{};
    dsd::DsdFileInfo info_{};
    AqDstDecoder* dstDec_ = nullptr;

    size_t rawFrameBytes_ = 0;
    uint64_t totalChannelBytes_ = 0;
    uint64_t bytePos_ = 0;
    uint64_t cachedFrameIdx_ = UINT64_MAX;
    uint64_t streamNextExpectedFrame_ = UINT64_MAX;

    uint32_t trackEndSearchLsn_ = 0;
    uint32_t streamEndLsn_ = 0;

    // 128 KB szektor-előolvasási gyorsítótár
    uint32_t cacheStartLsn_ = 0;
    uint32_t cacheCount_ = 0;
    std::vector<uint8_t> sectorCache_;

    // Aktuális szektor és keret-összeszerelő állapot
    uint32_t curLsn_ = 0;
    bool curSecLoaded_ = false;
    std::array<uint8_t, kLsnSize> curSecBuf_{};
    ParsedSector curSec_{};
    uint8_t curPktIdx_ = 0;
    uint8_t curFrameInfoIdx_ = 0;

    bool frameStarted_ = false;
    bool frameDstEncoded_ = false;
    bool frameHadSectorCount_ = false;
    uint8_t frameRemSectors_ = 0;
    uint32_t frameTc_ = 0;
    std::vector<uint8_t> frameAccum_;
    std::vector<uint8_t> decodedFrame_;
    uint32_t errLogCount_ = 0;
};

} // namespace

ProbeStatus probeSacdIso(const std::string& isoPath, SacdDiscInfo& out, std::string& error) {
    SacdFile file;
    if (!file.open(isoPath)) {
        error = "Az SACD ISO-képfájl nem nyitható meg.";
        return ProbeStatus::Error;
    }
    return parseDisc(file, isoPath, out, error);
}

std::unique_ptr<dsd::DsdRawSource> openSacdIsoTrack(const std::string& isoPath,
                                                    uint32_t trackNo,
                                                    SacdTrackInfo* outTrackInfo,
                                                    std::string& error) {
    auto src = std::make_unique<SacdIsoRawSource>();
    if (!src->open(isoPath, trackNo, outTrackInfo, error)) return nullptr;
    return src;
}

} // namespace ee_analyzer::sacd
