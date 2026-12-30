#pragma once
/**
 * @file dsd.hpp
 * @brief Tiszta, platformfüggetlen DSD-értelmező (.dsf / .dff), DSD→PCM (Kaiser-FIR) átalakító és DoP 1.1 csomagoló.
 *
 * Szabványforrások (minden mezőnél külön is hivatkozva):
 *  - [DSF] Sony Corporation: "DSF File Format Specification" v1.01
 *          (2.1 DSD chunk, 2.2 fmt chunk, 2.3 data chunk, 2.4 Metadata chunk).
 *  - [DFF] Royal Philips Electronics: "DSDIFF File Format Specification" v1.5
 *          (2.1 Chunk structure / even padding / big-endian, 3.1 FRM8, 3.2 FVER, 3.3 PROP/FS/CHNL/CMPR, 3.4 DSD, 3.5 DST).
 *  - [DoP] dCS et al.: "DoP open Standard" v1.1
 *          (24 bites PCM konténer, 0x05/0xFA váltakozó jelölő a felső 8 biten, t0..t15 MSB→LSB az alsó 16 biten).
 *
 * DSD → PCM aluláteresztő FIR szűrő paraméterei (kód által számítva):
 *  - Kimeneti mintavételi frekvencia: 44,1 kHz-es DSD család → 88 200 Hz; 48 kHz-es DSD család → 96 000 Hz.
 *  - Tizedelési arány: D = dsdSampleRate / pcmSampleRate (pl. DSD64 → D = 32, DSD128 → D = 64, DSD256 → D = 128).
 *  - Ablakfüggvény: páratlan hosszúságú (Type-I, 0 késésű) Kaiser-ablakos sinc, célzott zárósáv-csillapítás
 *    A_s ≈ 178 dB (béta = 18,5), 8 bites LUT és összegzés double pontossággal.
 *  - Áteresztési határ: f_p = 20 000 Hz (áteresztő sávbeli hullámzás < ±0,01 dB).
 *  - Vágási (félmagasságú) frekvencia: f_c = 31 000 Hz; zárósáv kezdete: f_s < 42 000 Hz (< Nyquist: 44 100 Hz).
 *  - Erősítés: DSD bit '1' -> +1, '0' -> -1; a FIR együtthatók összege pontosan 1.0, a kimenet ×2 (+6,02 dB,
 *    kOutputGain): az 50%-os modulációs mélység (0 dB SACD) = 0 dBFS PCM.
 */
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace ee_analyzer::player { class ByteSource; }   // track_memory.hpp

namespace ee_analyzer::dsd {

enum class ContainerType {
    Dsf,
    Dsdiff
};

/** Fejlécből kiolvasott DSD folyam-adatok. */
struct DsdFileInfo {
    ContainerType container = ContainerType::Dsf;
    uint32_t dsdSampleRate = 0;       // pl. 2822400 (DSD64), 3072000 (DSD64x48)
    uint32_t pcmSampleRate = 0;       // 88200 vagy 96000
    uint32_t dopSampleRate = 0;       // dsdSampleRate / 16 (pl. 176400 DSD64-nél)
    uint32_t channels = 0;            // csatornaszám
    uint32_t bitsPerSample = 1;       // DSF [2.2]: 1 (LSB-first) vagy 8 (MSB-first); DSDIFF [3.4]: 8 (MSB-first)
    uint32_t blockSizePerChannel = 1; // DSF [2.2]: jellemzően 4096; DSDIFF [3.4]: 1 (bájtonként összefésülve)
    bool lsbFirst = false;            // true: bájton belül bit0 a legkorábbi; false: bit7 (MSB) a legkorábbi
    uint64_t sampleCount = 0;         // csatornánkénti 1 bites DSD minták száma
    uint64_t dataOffset = 0;          // a nyers mintaadat kezdőbájtja a fájlban
    uint64_t dataBytes = 0;           // a mintaadat-blokk mérete bájtban (pad-dal együtt)
    uint64_t metadataOffset = 0;      // DSF [2.1]: az ID3v2 blokk helye (0 ha nincs)
    uint64_t metadataMaxBytes = 0;    // metadataOffset és fájlvég közötti bájtmennyiség
    bool isDst = false;               // DSDIFF [3.5]: DST-tömörített adatfolyam
    uint32_t dstFrameCount = 0;       // DSDIFF [3.5.1]: FRTE keretszám
    uint32_t dstFrameRate = 0;        // DSDIFF [3.5.1]: FRTE keretráta (jellemzően 75 Hz)
    uint64_t dstIndexOffset = 0;      // DSDIFF [3.6]: opcionális DSTI keretindex adat-offsetje (0 ha nincs)
    uint64_t dstIndexBytes = 0;       // DSDIFF [3.6]: opcionális DSTI keretindex mérete bájtban
};

/** Fájlszelet olvasására szolgáló függvénymutató (tetszőleges I/O réteg fölött). */
using ReadAtFn = bool (*)(void* ctx, uint64_t offset, void* dst, size_t len);

// ---------------------------------------------------------------------------
// Bájtsorrend és bitfordítás segédfüggvények
// ---------------------------------------------------------------------------

inline uint16_t readLe16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t readLe64(const uint8_t* p) {
    return static_cast<uint64_t>(readLe32(p)) | (static_cast<uint64_t>(readLe32(p + 4)) << 32);
}

inline uint16_t readBe16(const uint8_t* p) {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

inline uint32_t readBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline uint64_t readBe64(const uint8_t* p) {
    return (static_cast<uint64_t>(readBe32(p)) << 32) | static_cast<uint64_t>(readBe32(p + 4));
}

inline bool tagEq(const uint8_t* p, const char* id4) {
    return p[0] == static_cast<uint8_t>(id4[0]) && p[1] == static_cast<uint8_t>(id4[1]) &&
           p[2] == static_cast<uint8_t>(id4[2]) && p[3] == static_cast<uint8_t>(id4[3]);
}

/** 8 bites bitfordító tábla (LSB-first DSF bájtok <-> MSB-first bájtok). */
inline uint8_t reverseBits8(uint8_t b) {
    static constexpr std::array<uint8_t, 256> kRev = [] {
        std::array<uint8_t, 256> t{};
        for (int i = 0; i < 256; ++i) {
            uint8_t v = static_cast<uint8_t>(i), r = 0;
            for (int bit = 0; bit < 8; ++bit) {
                r = static_cast<uint8_t>((r << 1) | (v & 1u));
                v >>= 1;
            }
            t[static_cast<size_t>(i)] = r;
        }
        return t;
    }();
    return kRev[b];
}

/**
 * DSD mintavételi frekvencia ellenőrzése és cél PCM ráta meghatározása:
 * 44,1 kHz család -> 88 200 Hz; 48 kHz család -> 96 000 Hz.
 * Feltétel: dsdRate / pcmOut osztható legyen 8-cal (egész bájtszámú keretenkénti tizedelés).
 */
inline bool resolveDsdRates(uint32_t dsdRate, uint32_t& outPcmRate, uint32_t& outDopRate) {
    if (dsdRate < 2822400u) return false;
    // 44,1 kHz család (pl. 2822400, 5644800, 11289600, 22579200)
    if (dsdRate % (8u * 88200u) == 0) {
        outPcmRate = 88200u;
        outDopRate = dsdRate / 16u;
        return true;
    }
    // 48 kHz család (pl. 3072000, 6144000, 12288000, 24576000)
    if (dsdRate % (8u * 96000u) == 0) {
        outPcmRate = 96000u;
        outDopRate = dsdRate / 16u;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// 1. Sony DSF v1.01 fejléc-értelmező [DSF 2.1 - 2.4]
// ---------------------------------------------------------------------------

/**
 * Sony DSF fájl fejlécének értelmezése. Minden numerikus mező little-endian [DSF 2].
 * Csatornánkénti adatelrendezés: blockSizePerChannel (jellemzően 4096) bájtnyi blokkokban [DSF 2.2-2.3].
 */
inline bool parseDsfHeader(ReadAtFn readAt, void* ctx, uint64_t fileSize, DsdFileInfo& out, std::string& error) {
    if (!readAt || fileSize < 92) {
        error = "Érvénytelen vagy csonka DSF fájl (túl kicsi fejléc).";
        return false;
    }

    // [DSF Section 2.1] DSD chunk (28 bájt)
    uint8_t dsdChunk[28]{};
    if (!readAt(ctx, 0, dsdChunk, sizeof(dsdChunk))) {
        error = "DSF fejléc olvasási hiba.";
        return false;
    }
    if (!tagEq(dsdChunk, "DSD ")) {
        error = "Nem DSF fájl (hiányzó 'DSD ' azonosító).";
        return false;
    }
    const uint64_t dsdChunkSize = readLe64(dsdChunk + 4);      // [DSF 2.1] Chunk size (28)
    const uint64_t declaredTotalSize = readLe64(dsdChunk + 12); // [DSF 2.1] Total file size
    const uint64_t metadataPtr = readLe64(dsdChunk + 20);       // [DSF 2.1] Pointer to Metadata chunk
    if (dsdChunkSize < 28 || dsdChunkSize > fileSize) {
        error = "Érvénytelen DSF DSD-chunk méret.";
        return false;
    }
    (void)declaredTotalSize;

    // [DSF Section 2.2] fmt chunk (legalább 52 bájt a dsdChunkSize ofszeten)
    const uint64_t fmtOff = dsdChunkSize;
    if (fmtOff + 52 > fileSize) {
        error = "Hiányzó vagy csonka DSF fmt chunk.";
        return false;
    }
    uint8_t fmtChunk[52]{};
    if (!readAt(ctx, fmtOff, fmtChunk, sizeof(fmtChunk))) {
        error = "DSF fmt chunk olvasási hiba.";
        return false;
    }
    if (!tagEq(fmtChunk, "fmt ")) {
        error = "Érvénytelen DSF formátum (hiányzó 'fmt ' chunk).";
        return false;
    }
    const uint64_t fmtSize = readLe64(fmtChunk + 4);           // [DSF 2.2] Chunk size (általában 52)
    const uint32_t fmtVersion = readLe32(fmtChunk + 12);       // [DSF 2.2] Format version (1)
    const uint32_t fmtId = readLe32(fmtChunk + 16);            // [DSF 2.2] Format ID (0 = DSD raw)
    const uint32_t channelType = readLe32(fmtChunk + 20);      // [DSF 2.2] Channel type (1..7)
    const uint32_t channelNum = readLe32(fmtChunk + 24);       // [DSF 2.2] Channel num
    const uint32_t sampleFreq = readLe32(fmtChunk + 28);       // [DSF 2.2] Sampling frequency
    const uint32_t bitsPerSample = readLe32(fmtChunk + 32);    // [DSF 2.2] Bits per sample (1 vagy 8)
    const uint64_t sampleCount = readLe64(fmtChunk + 36);      // [DSF 2.2] Sample count per channel
    const uint32_t blockSize = readLe32(fmtChunk + 44);        // [DSF 2.2] Block size per channel (4096)
    (void)channelType;

    if (fmtSize < 52 || fmtOff + fmtSize + 12 > fileSize) {
        error = "Érvénytelen DSF fmt chunk méret.";
        return false;
    }
    if (fmtVersion != 1 || fmtId != 0) {
        error = "Nem támogatott DSF verzió vagy tömörítés.";
        return false;
    }
    if (channelNum == 0 || channelNum > 8) {
        error = "Érvénytelen csatornaszám a DSF fájlban.";
        return false;
    }
    if (bitsPerSample != 1 && bitsPerSample != 8) {
        error = "Érvénytelen mintamélység a DSF fájlban (csak 1 vagy 8 bit támogatott).";
        return false;
    }
    if (blockSize == 0 || blockSize > (1u << 20)) {
        error = "Érvénytelen blokkméret a DSF fájlban.";
        return false;
    }
    uint32_t pcmRate = 0, dopRate = 0;
    if (!resolveDsdRates(sampleFreq, pcmRate, dopRate)) {
        error = "Nem támogatott DSD mintavételi frekvencia a DSF fájlban.";
        return false;
    }

    // [DSF Section 2.3] data chunk (12 bájtos fejléc + mintaadat)
    const uint64_t dataHdrOff = fmtOff + fmtSize;
    uint8_t dataHdr[12]{};
    if (!readAt(ctx, dataHdrOff, dataHdr, sizeof(dataHdr))) {
        error = "DSF data chunk olvasási hiba.";
        return false;
    }
    if (!tagEq(dataHdr, "data")) {
        error = "Érvénytelen DSF formátum (hiányzó 'data' chunk).";
        return false;
    }
    const uint64_t dataChunkSize = readLe64(dataHdr + 4); // [DSF 2.3] 12 + mintaadat méret
    if (dataChunkSize < 12) {
        error = "Érvénytelen DSF data chunk méret.";
        return false;
    }
    const uint64_t payloadOffset = dataHdrOff + 12;
    const uint64_t availPayload = fileSize - payloadOffset;
    const uint64_t payloadBytes = std::min<uint64_t>(dataChunkSize - 12, availPayload);

    // [DSF Section 2.2 & 2.3] Tényleges mintaszám lefedése a fizikai adatblokkból
    const uint64_t fullBlocks = payloadBytes / (static_cast<uint64_t>(blockSize) * channelNum);
    const uint64_t maxSamplesFromData = fullBlocks * blockSize * 8ULL;
    const uint64_t validSamples = std::min<uint64_t>(sampleCount, maxSamplesFromData);

    out = {};
    out.container = ContainerType::Dsf;
    out.dsdSampleRate = sampleFreq;
    out.pcmSampleRate = pcmRate;
    out.dopSampleRate = dopRate;
    out.channels = channelNum;
    out.bitsPerSample = bitsPerSample;
    out.blockSizePerChannel = blockSize;
    out.lsbFirst = (bitsPerSample == 1); // [DSF 2.2-2.3] 1: LSB-first per byte; 8: MSB-first
    out.sampleCount = validSamples;
    out.dataOffset = payloadOffset;
    out.dataBytes = payloadBytes;

    // [DSF Section 2.4] Metadata chunk (fájl végi ID3v2 blokk)
    if (metadataPtr >= payloadOffset + payloadBytes && metadataPtr < fileSize) {
        out.metadataOffset = metadataPtr;
        out.metadataMaxBytes = fileSize - metadataPtr;
    }
    return true;
}

// ---------------------------------------------------------------------------
// 2. Philips DSDIFF v1.5 fejléc-értelmező [DFF 2.1, 3.1 - 3.5]
// ---------------------------------------------------------------------------

/**
 * Philips DSDIFF (.dff) fejlécének értelmezése. Minden szám big-endian, a chunkok
 * hossza fájlpozícióban páros bájtra igazított [DFF Section 2.1].
 * Mind a tömörítetlen 'DSD ', mind a DST-tömörített 'DST ' (FRTE/DSTF/DSTI) támogatott.
 */
inline bool parseDsdiffHeader(ReadAtFn readAt, void* ctx, uint64_t fileSize, DsdFileInfo& out, std::string& error) {
    if (!readAt || fileSize < 16) {
        error = "Érvénytelen vagy csonka DSDIFF (.dff) fájl.";
        return false;
    }

    // [DFF Section 3.1] Form DSD Chunk ('FRM8', 8 bájtos méret, formType = 'DSD ')
    uint8_t frm[16]{};
    if (!readAt(ctx, 0, frm, sizeof(frm))) {
        error = "DSDIFF fejléc olvasási hiba.";
        return false;
    }
    if (!tagEq(frm, "FRM8") || !tagEq(frm + 12, "DSD ")) {
        error = "Nem DSDIFF fájl (hiányzó 'FRM8'/'DSD ' fejléc).";
        return false;
    }
    const uint64_t frmDataSize = readBe64(frm + 4);
    const uint64_t formEnd = std::min<uint64_t>(fileSize, (frmDataSize > fileSize ? fileSize : 12 + frmDataSize));

    bool hasProp = false, hasRate = false, hasCh = false, hasCmpr = false, hasData = false, hasFrte = false;
    uint32_t sampleRate = 0;
    uint16_t numChannels = 0;
    bool isDst = false;
    std::string cmprId;
    uint64_t dataOffset = 0, dataBytes = 0;
    uint32_t dstFrameCount = 0, dstFrameRate = 0;
    uint64_t dstIndexOffset = 0, dstIndexBytes = 0;

    // Alchunkok bejárása FRM8-on belül (offset 16-tól formEnd-ig)
    uint64_t pos = 16;
    while (pos + 12 <= formEnd) {
        uint8_t chHdr[12]{};
        if (!readAt(ctx, pos, chHdr, sizeof(chHdr))) break;
        const uint64_t ckSize = readBe64(chHdr + 4); // [DFF 2.1] ckDataSize (uint64 BE)
        const uint64_t ckDataOff = pos + 12;
        if (ckSize > formEnd - ckDataOff) break;
        const uint64_t ckNext = ckDataOff + ckSize + (ckSize & 1ULL); // [DFF 2.1] páros igazítás

        if (tagEq(chHdr, "PROP") && ckSize >= 4) {
            // [DFF Section 3.3] Property Chunk (propType == 'SND ')
            uint8_t propType[4]{};
            if (readAt(ctx, ckDataOff, propType, 4) && tagEq(propType, "SND ")) {
                hasProp = true;
                uint64_t ppos = ckDataOff + 4;
                const uint64_t propEnd = ckDataOff + ckSize;
                while (ppos + 12 <= propEnd) {
                    uint8_t subHdr[12]{};
                    if (!readAt(ctx, ppos, subHdr, sizeof(subHdr))) break;
                    const uint64_t subSize = readBe64(subHdr + 4);
                    const uint64_t subOff = ppos + 12;
                    if (subSize > propEnd - subOff) break;
                    const uint64_t subNext = subOff + subSize + (subSize & 1ULL);

                    if (tagEq(subHdr, "FS  ") && subSize >= 4) {
                        // [DFF Section 3.3.1] Sample Rate Chunk (uint32 BE)
                        uint8_t buf[4]{};
                        if (readAt(ctx, subOff, buf, 4)) {
                            sampleRate = readBe32(buf);
                            hasRate = true;
                        }
                    } else if (tagEq(subHdr, "CHNL") && subSize >= 2) {
                        // [DFF Section 3.3.2] Channels Chunk (uint16 BE numChannels + 4*numChannels char ID)
                        uint8_t buf[2]{};
                        if (readAt(ctx, subOff, buf, 2)) {
                            numChannels = readBe16(buf);
                            hasCh = true;
                        }
                    } else if (tagEq(subHdr, "CMPR") && subSize >= 4) {
                        // [DFF Section 3.3.3] Compression Type Chunk ('DSD ' vagy 'DST ' + pstring)
                        uint8_t buf[4]{};
                        if (readAt(ctx, subOff, buf, 4)) {
                            cmprId.assign(reinterpret_cast<const char*>(buf), 4);
                            hasCmpr = true;
                            if (tagEq(buf, "DST ")) isDst = true;
                        }
                    }
                    ppos = subNext;
                }
            }
        } else if (tagEq(chHdr, "DSD ")) {
            // [DFF Section 3.4] DSD Sound Data Chunk (tömörítetlen, 1 bájt/csatorna összefésülve, MSB-first)
            if (!hasData) {
                hasData = true;
                dataOffset = ckDataOff;
                dataBytes = ckSize;
            }
        } else if (tagEq(chHdr, "DST ")) {
            // [DFF Section 3.5] DST Sound Data Chunk (FRTE + DSTF + opcionális DSTC alchunkok)
            isDst = true;
            if (!hasData) {
                hasData = true;
                dataOffset = ckDataOff;
                dataBytes = ckSize;
                uint64_t dpos = ckDataOff;
                const uint64_t dstEnd = ckDataOff + ckSize;
                while (dpos + 12 <= dstEnd) {
                    uint8_t subHdr[12]{};
                    if (!readAt(ctx, dpos, subHdr, sizeof(subHdr))) break;
                    const uint64_t subSize = readBe64(subHdr + 4);
                    const uint64_t subOff = dpos + 12;
                    if (subSize > dstEnd - subOff) break;
                    const uint64_t subNext = subOff + subSize + (subSize & 1ULL);
                    if (tagEq(subHdr, "FRTE") && subSize >= 6) {
                        // [DFF Section 3.5.1] DST Frame Information Chunk: uint32 BE numFrames, uint16 BE frameRate
                        uint8_t fbuf[6]{};
                        if (readAt(ctx, subOff, fbuf, sizeof(fbuf))) {
                            dstFrameCount = readBe32(fbuf);
                            dstFrameRate = readBe16(fbuf + 4);
                            hasFrte = true;
                        }
                        break;
                    }
                    if (subNext <= dpos) break;
                    dpos = subNext;
                }
            }
        } else if (tagEq(chHdr, "DSTI")) {
            // [DFF Section 3.6] DST Sound Index Chunk (opcionális, keretenként 12 bájt: uint64 BE offset + uint32 BE length)
            if (dstIndexOffset == 0 && ckSize >= 12) {
                dstIndexOffset = ckDataOff;
                dstIndexBytes = ckSize;
            }
        }

        if (ckNext <= pos) break;
        pos = ckNext;
    }

    if (!hasProp || !hasRate || !hasCh) {
        error = "Hiányos DSDIFF fejléc (hiányzó PROP/FS/CHNL tulajdonságok).";
        return false;
    }
    if (hasCmpr && cmprId != "DSD " && cmprId != "DST ") {
        error = "Nem támogatott tömörítés a DSDIFF fájlban: '" + cmprId + "'.";
        return false;
    }
    if (isDst) {
        if (!hasData || dataBytes < 18 || !hasFrte || dstFrameCount == 0 || dstFrameRate == 0) {
            error = "Hiányos vagy érvénytelen DST adatblokk (FRTE) a DSDIFF fájlban.";
            return false;
        }
        if (numChannels == 0 || numChannels > 6) {
            error = "Érvénytelen csatornaszám a DST DSDIFF fájlban (1–6 támogatott).";
            return false;
        }
        uint32_t pcmRate = 0, dopRate = 0;
        if (!resolveDsdRates(sampleRate, pcmRate, dopRate) ||
            (sampleRate % (static_cast<uint32_t>(dstFrameRate) * 8u)) != 0) {
            error = "Nem támogatott DSD mintavételi vagy keretfrekvencia a DST DSDIFF fájlban.";
            return false;
        }
        const uint64_t samplesPerFrame = static_cast<uint64_t>(sampleRate / dstFrameRate);
        out = {};
        out.container = ContainerType::Dsdiff;
        out.dsdSampleRate = sampleRate;
        out.pcmSampleRate = pcmRate;
        out.dopSampleRate = dopRate;
        out.channels = numChannels;
        out.bitsPerSample = 8;
        out.blockSizePerChannel = 1;
        out.lsbFirst = false;
        out.sampleCount = static_cast<uint64_t>(dstFrameCount) * samplesPerFrame;
        out.dataOffset = dataOffset;
        out.dataBytes = dataBytes;
        out.isDst = true;
        out.dstFrameCount = dstFrameCount;
        out.dstFrameRate = dstFrameRate;
        out.dstIndexOffset = dstIndexOffset;
        out.dstIndexBytes = dstIndexBytes;
        return true;
    }
    if (!hasData || dataBytes == 0) {
        error = "Hiányzó vagy üres DSD adatblokk a DSDIFF fájlban.";
        return false;
    }
    if (numChannels == 0 || numChannels > 8) {
        error = "Érvénytelen csatornaszám a DSDIFF fájlban.";
        return false;
    }
    uint32_t pcmRate = 0, dopRate = 0;
    if (!resolveDsdRates(sampleRate, pcmRate, dopRate)) {
        error = "Nem támogatott DSD mintavételi frekvencia a DSDIFF fájlban.";
        return false;
    }

    const uint64_t bytesPerCh = dataBytes / numChannels;
    out = {};
    out.container = ContainerType::Dsdiff;
    out.dsdSampleRate = sampleRate;
    out.pcmSampleRate = pcmRate;
    out.dopSampleRate = dopRate;
    out.channels = numChannels;
    out.bitsPerSample = 8;        // [DFF 3.4] bájtonként 8 bit, MSB-first
    out.blockSizePerChannel = 1;  // [DFF 3.4] 1 bájt/csatorna felváltva
    out.lsbFirst = false;
    out.sampleCount = bytesPerCh * 8ULL;
    out.dataOffset = dataOffset;
    out.dataBytes = dataBytes;
    return true;
}

// ---------------------------------------------------------------------------
// 3. DoP v1.1 csomagoló és kibontó [DoP Section 2.1 - 2.2]
// ---------------------------------------------------------------------------

/**
 * Egy DoP 1.1 24 bites PCM szó összeállítása két időrendben egymást követő MSB-first DSD bájtból
 * (b0 tartalmazza t0..t7 biteket, b0 bit7 = t0; b1 tartalmazza t8..t15 biteket, b1 bit0 = t15).
 * Az eredmény 32 bites egészben az alsó 24 biten áll:
 *   bits [23:16] = marker (0x05 vagy 0xFA, keretenként váltakozva, minden csatornán azonos)
 *   bits [15:8]  = b0 (időben első 8 DSD bit, t0 a 15. biten)
 *   bits [7:0]   = b1 (következő 8 DSD bit, t15 a 0. biten)
 */
inline int32_t packDopSample(uint8_t b0Msb, uint8_t b1Msb, uint8_t marker) {
    return static_cast<int32_t>((static_cast<uint32_t>(marker) << 16) |
                                (static_cast<uint32_t>(b0Msb) << 8) |
                                static_cast<uint32_t>(b1Msb));
}

/** DoP 24 bites PCM szó kibontása (teszteléshez és ellenőrzéshez). */
inline void unpackDopSample(int32_t pcm24, uint8_t& outMarker, uint8_t& outB0Msb, uint8_t& outB1Msb) {
    const uint32_t u = static_cast<uint32_t>(pcm24);
    outMarker = static_cast<uint8_t>((u >> 16) & 0xFFu);
    outB0Msb = static_cast<uint8_t>((u >> 8) & 0xFFu);
    outB1Msb = static_cast<uint8_t>(u & 0xFFu);
}

/**
 * Többcsatornás, csatornánként bájtonként váltakozó MSB-first DSD puffer csomagolása DoP 1.1 keretekbe.
 * @param dsdInterleavedMsb  bemenet: `frames * channels * 2` bájt (keretenként 2 DSD bájt / csatorna)
 * @param frames             DoP keretek száma (1 DoP keret = 16 DSD bit / csatorna)
 * @param channels           csatornaszám
 * @param startPhase         0 -> első keret jelölője 0x05; 1 -> 0xFA (majd váltakozik)
 * @param dopPcmOut          kimenet: `frames * channels` db 32 bites egészben tárolt 24 bites DoP minta
 * @return                   a következő kerethez tartozó fázis (0 vagy 1)
 */
inline uint8_t packDopFrames(const uint8_t* dsdInterleavedMsb, size_t frames, uint32_t channels,
                             uint8_t startPhase, int32_t* dopPcmOut) {
    uint8_t phase = startPhase & 1u;
    for (size_t f = 0; f < frames; ++f) {
        const uint8_t marker = (phase == 0) ? 0x05u : 0xFAu;
        const size_t base = f * static_cast<size_t>(channels);
        for (uint32_t c = 0; c < channels; ++c) {
            const uint8_t b0 = dsdInterleavedMsb[(base + c) * 2u];
            const uint8_t b1 = dsdInterleavedMsb[(base + c) * 2u + 1u];
            dopPcmOut[base + c] = packDopSample(b0, b1, marker);
        }
        phase ^= 1u;
    }
    return phase;
}

// ---------------------------------------------------------------------------
// 4. Nyers DSD bájtforrás (egységes DSF/DSDIFF olvasó, DoP és FIR számára egyaránt)
// ---------------------------------------------------------------------------

/** DSD csendbájt (váltakozó +1/-1 bit -> 0 DC, Nyquist frekvencián). */
inline constexpr uint8_t kDsdSilenceByte = 0xAAu;

/**
 * Összefüggő (csatornánként felbontott) DSD bájtok olvasására alkalmas általános adatfolyam-kezelő.
 * Minden kiadott bájt MSB-first formátumú (bit 7 a legkorábbi időbeli DSD minta).
 */
class DsdRawStream {
public:
    bool init(const DsdFileInfo& info, ReadAtFn readAt, void* ctx) {
        info_ = info;
        readAt_ = readAt;
        ctx_ = ctx;
        totalChannelBytes_ = (info_.sampleCount + 7ULL) / 8ULL;
        bytePos_ = 0;
        if (info_.container == ContainerType::Dsf) {
            blockBuf_.resize(static_cast<size_t>(info_.blockSizePerChannel) * info_.channels);
        } else {
            // DSDIFF esetén több keretet olvasunk egyszerre az I/O csökkentésére
            interleaveChunkBytes_ = 4096u * info_.channels;
            blockBuf_.resize(interleaveChunkBytes_);
        }
        cachedBlock_ = UINT64_MAX;
        return info_.channels > 0 && readAt_ != nullptr;
    }

    const DsdFileInfo& info() const { return info_; }
    uint64_t totalChannelBytes() const { return totalChannelBytes_; }
    uint64_t bytePosition() const { return bytePos_; }

    bool seekByte(uint64_t chByteOffset) {
        bytePos_ = std::min(chByteOffset, totalChannelBytes_);
        return true;
    }

    /**
     * Legfeljebb `requestedBytes` csatornánkénti DSD bájtot olvas.
     * Kimenet: `chBytesOut[ch][i]` (MSB-first, többletbiteknél a fájl végén `kDsdSilenceByte` kiegészítés nélkül —
     * a visszatérési érték a ténylegesen beolvasott bájt/csatorna mennyiség).
     */
    size_t readChannelBytes(uint8_t* dstInterleavedMsb, size_t requestedBytes) {
        if (bytePos_ >= totalChannelBytes_ || requestedBytes == 0) return 0;
        const size_t avail = static_cast<size_t>(std::min<uint64_t>(requestedBytes, totalChannelBytes_ - bytePos_));
        const uint32_t ch = info_.channels;

        if (info_.container == ContainerType::Dsf) {
            const uint32_t bsz = info_.blockSizePerChannel;
            size_t done = 0;
            while (done < avail) {
                const uint64_t cur = bytePos_ + done;
                const uint64_t blkIdx = cur / bsz;
                const size_t inBlk = static_cast<size_t>(cur % bsz);
                const size_t take = std::min(avail - done, static_cast<size_t>(bsz - inBlk));
                if (cachedBlock_ != blkIdx) {
                    const uint64_t fileOff = info_.dataOffset + blkIdx * static_cast<uint64_t>(bsz) * ch;
                    if (!readAt_(ctx_, fileOff, blockBuf_.data(), blockBuf_.size())) break;
                    cachedBlock_ = blkIdx;
                }
                for (size_t i = 0; i < take; ++i) {
                    uint8_t* dstFrame = dstInterleavedMsb + (done + i) * ch;
                    for (uint32_t c = 0; c < ch; ++c) {
                        uint8_t raw = blockBuf_[static_cast<size_t>(c) * bsz + inBlk + i];
                        dstFrame[c] = info_.lsbFirst ? reverseBits8(raw) : raw;
                    }
                }
                done += take;
            }
            // Utolsó részleges bájt maszkmentes átadása: ha sampleCount nem osztható 8-cal, a végső bitek 0/pad helyett kDsdSilenceByte-ra cserélhetők
            bytePos_ += done;
            return done;
        }

        // DSDIFF: 1 bájt / csatorna felváltva, már eleve MSB-first
        size_t done = 0;
        const size_t bytesPerStep = 4096u;
        while (done < avail) {
            const uint64_t cur = bytePos_ + done;
            const uint64_t blkIdx = cur / bytesPerStep;
            const size_t inBlk = static_cast<size_t>(cur % bytesPerStep);
            const size_t take = std::min(avail - done, bytesPerStep - inBlk);
            if (cachedBlock_ != blkIdx) {
                const uint64_t fileOff = info_.dataOffset + blkIdx * bytesPerStep * ch;
                const uint64_t remInData = (info_.dataOffset + info_.dataBytes > fileOff)
                                               ? (info_.dataOffset + info_.dataBytes - fileOff)
                                               : 0;
                const size_t toRead = static_cast<size_t>(std::min<uint64_t>(blockBuf_.size(), remInData));
                std::fill(blockBuf_.begin(), blockBuf_.end(), kDsdSilenceByte);
                if (toRead > 0 && !readAt_(ctx_, fileOff, blockBuf_.data(), toRead)) break;
                cachedBlock_ = blkIdx;
            }
            std::memcpy(dstInterleavedMsb + done * ch, blockBuf_.data() + inBlk * ch, take * ch);
            done += take;
        }
        bytePos_ += done;
        return done;
    }

private:
    DsdFileInfo info_{};
    ReadAtFn readAt_ = nullptr;
    void* ctx_ = nullptr;
    uint64_t totalChannelBytes_ = 0;
    uint64_t bytePos_ = 0;
    uint64_t cachedBlock_ = UINT64_MAX;
    size_t interleaveChunkBytes_ = 0;
    std::vector<uint8_t> blockBuf_;
};

// ---------------------------------------------------------------------------
// 5. DSD → PCM Kaiser-ablakos sinc FIR szűrő és 8 bites LUT tizedelő
// ---------------------------------------------------------------------------

namespace detail {
inline double besselI0(double x) {
    double sum = 1.0;
    double term = 1.0;
    const double x2 = 0.25 * x * x;
    for (int k = 1; k <= 50; ++k) {
        term *= x2 / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < sum * 1e-16) break;
    }
    return sum;
}
} // namespace detail

/**
 * DSD → PCM valós idejű tizedelő FIR szűrő (8 bites bájt-LUT gyorsítással, double pontossággal).
 *
 * Matematikai modell:
 *  - A szűrő együtthatóit a kód számolja: páratlan aktív hosszúságú (Type-I, pontosan 0 késésű) Kaiser-ablakos
 *    ideális aluláteresztő sinc (f_c = 31 kHz, áteresztés 20 kHz-ig sík, zárósáv ~178 dB -> béta = 18,5).
 *  - A szűrő hossza T_bytes * 8 DSD minta (coeffs_[0] = 0, szimmetria-középpont: halfFilterBytes * 8);
 *    egy PCM minta előállításához D / 8 új bájt lép be.
 *  - Minden 8 bitnyi csoporthoz (minden szűrőbájthoz) 256 előre számolt double összeget tárolunk (±1.0 súlyokkal),
 *    így az összegzés végig double pontosságú, és csak a végső kimenet lesz float.
 */
class DsdToPcmConverter {
public:
    static constexpr double kCutoffHz = 31000.0;
    static constexpr double kKaiserBeta = 18.5;  // ~178 dB zárósáv-csillapítás
    /**
     * Kimeneti erősítés: ×2 (+6,02 dB). A SACD-szabvány szerinti referenciaszint (0 dB SACD) az 50%-os modulációs
     * mélység; ×2-vel ez épp a PCM teljes skálája (0 dBFS) lesz – a DSD→PCM átalakítók szokásos beállítása.
     * A kimenet lebegőpontos: az 50% fölötti (a szabvány szerint megengedett) csúcsok 1,0 fölé mehetnek, itt nincs
     * vágás; a további lánc (hangerő, limiter) kezeli. A FIR maga egységnyi erősítésű (a coeffs_ összege 1,0).
     */
    static constexpr double kOutputGain = 2.0;

    /**
     * Ettől a tizedelési aránytól (DSD128 → 88,2 kHz: 64) kétfokozatú a tizedelés: (A) rövid FIR az 1 bites jelen a
     * kimenet 8-szorosára (705,6 / 768 kHz), (B) a fenti egyfokozatúval azonos időtartamú és menetű FIR a kimenetre.
     * DSD128–DSD1024-en a kétfokozatú út kis L1/L2-be férő A-LUT-tal és vektorizálható B-FIR-rel fut.
     */
    static constexpr uint32_t kTwoStageMinDecim = 64;
    static constexpr uint32_t kFilterHalfPcmSpan = 25u;    // 50 PCM keret (aktív páratlan hossz: 50*D - 1 tap)
    static constexpr uint32_t kStageAHalfGroups = 7u;      // 14 köztes minta (aktív páratlan hossz)
    static constexpr double kStageABeta = 18.5;            // ~178 dB zárósáv az A-fokozatban is

    /** allowTwoStage = false: mindig az egyfokozatú út (a teszt ezzel veti össze a kétfokozatút a bevált úttal). */
    bool init(uint32_t dsdSampleRate, uint32_t pcmSampleRate, uint32_t channels, bool allowTwoStage = true) {
        if (channels == 0 || pcmSampleRate == 0 || dsdSampleRate % (8u * pcmSampleRate) != 0) return false;
        dsdRate_ = dsdSampleRate;
        pcmRate_ = pcmSampleRate;
        channels_ = channels;
        decimFactor_ = dsdSampleRate / pcmSampleRate;
        bytesPerPcmFrame_ = decimFactor_ / 8u; // pl. DSD64 -> 32 / 8 = 4 bájt
        twoStage_ = allowTwoStage && decimFactor_ >= kTwoStageMinDecim && decimFactor_ % 64u == 0;
        if (twoStage_) return initTwoStage();

        // Páratlan aktív hosszúságú (Type-I) szimmetrikus FIR:
        // filterBytes_ = 2 * kFilterHalfPcmSpan * step (50 PCM keret -> DSD64-nél 1600 tap, aktív 1599 tap).
        // A szimmetria-középpont pontosan az n = halfFilterBytes_ * 8 egész DSD bit (0,000 minta késés).
        preRollBytes_ = kFilterHalfPcmSpan * bytesPerPcmFrame_;
        postRollBytes_ = preRollBytes_;
        filterBytes_ = 2u * preRollBytes_;
        halfFilterBytes_ = preRollBytes_;
        const size_t taps = static_cast<size_t>(filterBytes_) * 8u;
        const double fcNorm = kCutoffHz / static_cast<double>(dsdSampleRate); // [0..0.5]

        coeffs_ = kaiserLowpassOddCentered(taps, fcNorm, kKaiserBeta);

        // 8 bites double LUT feltöltése (MSB-first bájtsorrendre: bit 7 = legkorábbi minta az ablak adott bájtjában)
        lut_.assign(static_cast<size_t>(filterBytes_) * 256u, 0.0);
        for (uint32_t b = 0; b < filterBytes_; ++b) {
            const double* hb = &coeffs_[static_cast<size_t>(b) * 8u];
            double* table = &lut_[static_cast<size_t>(b) * 256u];
            for (int val = 0; val < 256; ++val) {
                double acc = 0.0;
                for (int bit = 0; bit < 8; ++bit) {
                    const bool one = ((val >> (7 - bit)) & 1) != 0;
                    acc += one ? hb[bit] : -hb[bit];
                }
                table[val] = acc * kOutputGain;
            }
        }

        history_.assign(static_cast<size_t>(channels_) * filterBytes_, kDsdSilenceByte);
        histHead_ = 0;
        return true;
    }

    uint32_t bytesPerPcmFrame() const { return bytesPerPcmFrame_; }
    uint32_t filterBytes() const { return filterBytes_; }
    uint32_t halfFilterBytes() const { return halfFilterBytes_; }
    uint32_t preRollBytes() const { return preRollBytes_; }
    uint32_t postRollBytes() const { return postRollBytes_; }
    const std::vector<double>& coeffs() const { return coeffs_; }

    /** Kétfokozatú-e (DSD128 és fölötte). */
    bool twoStage() const { return twoStage_; }

    /** Szűrőállapot alaphelyzetbe állítása DSD csenddel (tekerés előtt vagy fájl elején). */
    void reset() { resetWithPattern(nullptr); }

    /** Szűrőállapot alaphelyzetbe állítása csatornánkénti csendbájttal (nullptr -> kDsdSilenceByte). */
    void resetWithPattern(const uint8_t* chSilenceBytes) {
        if (twoStage_) {
            if (!chSilenceBytes) {
                std::fill(aHist_.begin(), aHist_.end(), kDsdSilenceByte);
            } else {
                for (uint32_t c = 0; c < channels_; ++c) {
                    std::fill_n(&aHist_[static_cast<size_t>(c) * aBytes_], aBytes_, chSilenceBytes[c]);
                }
            }
            std::fill(bHist_.begin(), bHist_.end(), 0.0);
            aHead_ = bHead_ = 0;
            byteCount_ = 0;
            return;
        }
        if (!chSilenceBytes) {
            std::fill(history_.begin(), history_.end(), kDsdSilenceByte);
        } else {
            for (uint32_t c = 0; c < channels_; ++c) {
                std::fill_n(&history_[static_cast<size_t>(c) * filterBytes_], filterBytes_, chSilenceBytes[c]);
            }
        }
        histHead_ = 0;
    }

    /** Egy `chBytesCount` bájt/csatorna előzetes betöltése a gyűrűpufferbe (kimenet nélkül, pre-rollhoz). */
    void pushSilenceBytes(uint32_t chBytesCount) {
        if (twoStage_) {
            for (uint32_t i = 0; i < chBytesCount; ++i) pushByteTwoStage(nullptr);
            return;
        }
        for (uint32_t i = 0; i < chBytesCount; ++i) {
            for (uint32_t c = 0; c < channels_; ++c) {
                history_[static_cast<size_t>(c) * filterBytes_ + histHead_] = kDsdSilenceByte;
            }
            if (++histHead_ == filterBytes_) histHead_ = 0;
        }
    }

    /** Csatornánkénti 1- vagy 2-bájtos csendminta betöltése kimenet nélkül (pre-rollhoz / fájlszélhez). */
    void pushRepeatedPattern(const uint8_t* chPat0, const uint8_t* chPat1, uint32_t chBytesCount, uint64_t startPhase = 0) {
        if (twoStage_) {
            for (uint32_t i = 0; i < chBytesCount; ++i) {
                const uint8_t* pat = (((startPhase + i) & 1ULL) == 0ULL) ? chPat0 : chPat1;
                pushByteTwoStage(pat);
            }
            return;
        }
        for (uint32_t i = 0; i < chBytesCount; ++i) {
            const uint8_t* pat = (((startPhase + i) & 1ULL) == 0ULL) ? chPat0 : chPat1;
            for (uint32_t c = 0; c < channels_; ++c) {
                history_[static_cast<size_t>(c) * filterBytes_ + histHead_] = pat ? pat[c] : kDsdSilenceByte;
            }
            if (++histHead_ == filterBytes_) histHead_ = 0;
        }
    }

    /** `chBytesCount` bájtnyi (interleaved MSB-first) adat betöltése kimenet generálása nélkül. */
    void pushBytesOnly(const uint8_t* interleavedMsb, size_t chBytesCount) {
        if (twoStage_) {
            for (size_t i = 0; i < chBytesCount; ++i) pushByteTwoStage(interleavedMsb + i * channels_);
            return;
        }
        for (size_t i = 0; i < chBytesCount; ++i) {
            const uint8_t* src = interleavedMsb + i * channels_;
            for (uint32_t c = 0; c < channels_; ++c) {
                history_[static_cast<size_t>(c) * filterBytes_ + histHead_] = src[c];
            }
            if (++histHead_ == filterBytes_) histHead_ = 0;
        }
    }

    /**
     * `pcmFrames * bytesPerPcmFrame()` csatornánkénti DSD bájt feldolgozása -> `pcmFrames` PCM minta/csatorna.
     * @param dsdInterleavedMsb  bemenet: `pcmFrames * bytesPerPcmFrame() * channels` bájt (MSB-first)
     * @param pcmFrames          legyártandó PCM keretek száma
     * @param pcmOut             kimenet: `pcmFrames * channels` float (-1.0 .. +1.0)
     */
    void process(const uint8_t* dsdInterleavedMsb, size_t pcmFrames, float* pcmOut) {
        if (twoStage_) {
            processTwoStage(dsdInterleavedMsb, pcmFrames, pcmOut);
            return;
        }
        const size_t step = bytesPerPcmFrame_;
        const uint32_t fBytes = filterBytes_;
        for (size_t f = 0; f < pcmFrames; ++f) {
            // 1. Új keret (`step` bájt/csatorna) betolása a gyűrűpufferbe
            for (size_t s = 0; s < step; ++s) {
                const uint8_t* src = dsdInterleavedMsb + (f * step + s) * channels_;
                for (uint32_t c = 0; c < channels_; ++c) {
                    history_[static_cast<size_t>(c) * fBytes + histHead_] = src[c];
                }
                if (++histHead_ == fBytes) histHead_ = 0;
            }

            // 2. Konvolúció kiértékelése a gyűrűpufferen a 8 bites double LUT-tal (két elágazásmentes szakaszban)
            float* outFrame = pcmOut + f * channels_;
            const uint32_t head = histHead_;
            const uint32_t firstLen = fBytes - head;
            for (uint32_t c = 0; c < channels_; ++c) {
                const uint8_t* chHist = &history_[static_cast<size_t>(c) * fBytes];
                const double* lutPtr = lut_.data();
                const uint8_t* hPtr = chHist + head;
                double acc = 0.0;
                for (uint32_t b = 0; b < firstLen; ++b) {
                    acc += lutPtr[hPtr[b]];
                    lutPtr += 256u;
                }
                for (uint32_t b = 0; b < head; ++b) {
                    acc += lutPtr[chHist[b]];
                    lutPtr += 256u;
                }
                outFrame[c] = static_cast<float>(acc);
            }
        }
    }

private:
    /**
     * Páratlan aktív hosszúságú (Type-I) Kaiser-ablakos sinc aluláteresztő:
     * `taps` páros (2 * half), h[0] = 0, a szimmetria-középpont pontosan az egész `center = taps / 2` indexen van.
     * Egységnyi DC erősítés, nulla töredék-minta késés.
     */
    static std::vector<double> kaiserLowpassOddCentered(size_t taps, double fcNorm, double beta) {
        std::vector<double> h(taps, 0.0);
        if (taps < 4u) return h;
        const size_t centerIdx = taps / 2u;
        const double center = static_cast<double>(centerIdx);
        const double halfLen = static_cast<double>(centerIdx - 1u);
        const double denom = detail::besselI0(beta);
        constexpr double kPi = 3.14159265358979323846;
        double sum = 0.0;
        for (size_t n = 1; n < taps; ++n) {
            const double d = static_cast<double>(n) - center;
            const double sinc = (n == centerIdx) ? (2.0 * fcNorm) : (std::sin(2.0 * kPi * fcNorm * d) / (kPi * d));
            const double r = d / halfLen;
            h[n] = sinc * detail::besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / denom;
            sum += h[n];
        }
        for (size_t n = 1; n < taps; ++n) h[n] /= sum;
        return h;
    }

    /**
     * Kétfokozatú tizedelés (DSD128 / DSD256 / DSD512 / DSD1024). Köztes mintavétel: a kimenet 8-szorosa (705,6 / 768 kHz).
     *  A: az 1 bites jelen, 2*kStageAHalfGroups (14) köztes minta hosszú Type-I FIR (double bájt-LUT), ~178 dB zárósáv.
     *  B: a köztes jelen az egyfokozatúval azonos menetű Type-I double FIR (31 kHz, β = 18,5, 50 kimeneti periódus).
     */
    bool initTwoStage() {
        bpi_ = bytesPerPcmFrame_ / 8u;                                    // bájt / köztes minta (DSD128: 1, DSD256: 2, DSD512: 4, DSD1024: 8)
        const double ri = 8.0 * static_cast<double>(pcmRate_);           // köztes mintavétel
        const uint32_t aHalfBytes = kStageAHalfGroups * bpi_;
        aBytes_ = 2u * aHalfBytes;
        const double fcA = 0.5 * (20000.0 + (ri - 42000.0)) / static_cast<double>(dsdRate_);
        const std::vector<double> hA = kaiserLowpassOddCentered(static_cast<size_t>(aBytes_) * 8u, fcA, kStageABeta);
        aLut_.assign(static_cast<size_t>(aBytes_) * 256u, 0.0);
        for (uint32_t b = 0; b < aBytes_; ++b) {
            const double* hb = &hA[static_cast<size_t>(b) * 8u];
            double* table = &aLut_[static_cast<size_t>(b) * 256u];
            for (int val = 0; val < 256; ++val) {
                double acc = 0.0;
                for (int bit = 0; bit < 8; ++bit) acc += (((val >> (7 - bit)) & 1) != 0) ? hb[bit] : -hb[bit];
                table[val] = acc;
            }
        }
        const uint32_t bHalfTaps = kFilterHalfPcmSpan * 8u;
        bTaps_ = 2u * bHalfTaps;
        const std::vector<double> hB = kaiserLowpassOddCentered(bTaps_, kCutoffHz / ri, kKaiserBeta);
        bCoeffs_.assign(hB.size(), 0.0);
        for (size_t i = 0; i < hB.size(); ++i) bCoeffs_[i] = hB[i] * kOutputGain;
        coeffs_ = hB;
        // Pontos pre-roll és post-roll (0,000 DSD bit késés a két Type-I fokozat összegében):
        // az első teljes bHist_ k = bHalfTaps középpontja pontosan a 0. bájt 0. bitjére esik.
        preRollBytes_ = aHalfBytes + bHalfTaps * bpi_;
        postRollBytes_ = aHalfBytes + (bHalfTaps - 1u) * bpi_;
        filterBytes_ = aBytes_ + bTaps_ * bpi_;
        halfFilterBytes_ = preRollBytes_;
        aHist_.assign(static_cast<size_t>(channels_) * aBytes_, kDsdSilenceByte);
        bHist_.assign(static_cast<size_t>(channels_) * bTaps_, 0.0);
        aHead_ = bHead_ = 0;
        byteCount_ = 0;
        return true;
    }

    /** Egy bájt / csatorna be az A-fokozatba; minden bpi_. bájt után egy köztes minta a B gyűrűjébe. */
    void pushByteTwoStage(const uint8_t* srcOrNull) {
        for (uint32_t c = 0; c < channels_; ++c)
            aHist_[static_cast<size_t>(c) * aBytes_ + aHead_] = srcOrNull ? srcOrNull[c] : kDsdSilenceByte;
        if (++aHead_ == aBytes_) aHead_ = 0;
        if (++byteCount_ < bpi_) return;
        byteCount_ = 0;
        const uint32_t head = aHead_;
        const uint32_t firstLen = aBytes_ - head;
        for (uint32_t c = 0; c < channels_; ++c) {
            const uint8_t* h = &aHist_[static_cast<size_t>(c) * aBytes_];
            const double* lutPtr = aLut_.data();
            const uint8_t* hPtr = h + head;
            double acc = 0.0;
            for (uint32_t b = 0; b < firstLen; ++b) {
                acc += lutPtr[hPtr[b]];
                lutPtr += 256u;
            }
            for (uint32_t b = 0; b < head; ++b) {
                acc += lutPtr[h[b]];
                lutPtr += 256u;
            }
            bHist_[static_cast<size_t>(c) * bTaps_ + bHead_] = acc;
        }
        if (++bHead_ == bTaps_) bHead_ = 0;
    }

    void processTwoStage(const uint8_t* dsd, size_t pcmFrames, float* out) {
        const size_t step = bytesPerPcmFrame_;
        for (size_t f = 0; f < pcmFrames; ++f) {
            for (size_t s = 0; s < step; ++s) pushByteTwoStage(dsd + (f * step + s) * channels_);
            float* o = out + f * channels_;
            const uint32_t head = bHead_;
            const uint32_t firstLen = bTaps_ - head;
            for (uint32_t c = 0; c < channels_; ++c) {
                const double* h = &bHist_[static_cast<size_t>(c) * bTaps_];
                const double* cPtr = bCoeffs_.data();
                const double* hPtr = h + head;
                double acc = 0.0;
                for (uint32_t k = 0; k < firstLen; ++k) acc += cPtr[k] * hPtr[k];
                cPtr += firstLen;
                for (uint32_t k = 0; k < head; ++k) acc += cPtr[k] * h[k];
                o[c] = static_cast<float>(acc);
            }
        }
    }

    uint32_t dsdRate_ = 0;
    uint32_t pcmRate_ = 0;
    uint32_t channels_ = 0;
    uint32_t decimFactor_ = 0;
    uint32_t bytesPerPcmFrame_ = 0;
    uint32_t filterBytes_ = 0;
    uint32_t halfFilterBytes_ = 0;
    uint32_t preRollBytes_ = 0;
    uint32_t postRollBytes_ = 0;
    uint32_t histHead_ = 0;
    std::vector<double> coeffs_;
    std::vector<double> lut_;
    std::vector<uint8_t> history_;
    // kétfokozatú út (DSD128 / DSD256 / DSD512 / DSD1024)
    bool twoStage_ = false;
    uint32_t bpi_ = 0, aBytes_ = 0, bTaps_ = 0, aHead_ = 0, bHead_ = 0, byteCount_ = 0;
    std::vector<double> aLut_, bCoeffs_, bHist_;
    std::vector<uint8_t> aHist_;
};

/**
 * Nyers MSB-first DSD bájtforrás fájl alapú megnyitáshoz (DoP kimenet számára; a lejátszóba még nincs bekötve).
 * Implementáció: src/audio_decoder.cpp.
 */
class DsdRawSource {
public:
    virtual ~DsdRawSource() = default;
    virtual const DsdFileInfo& info() const = 0;
    virtual uint64_t totalChannelBytes() const = 0;
    /** Csatornánként legfeljebb `channelBytes` bájt olvasása MSB-first sorrendben (interleaved: ch0, ch1, ...). */
    virtual size_t read(uint8_t* dstInterleavedMsb, size_t channelBytes) = 0;
    virtual bool seekByte(uint64_t chByteOffset) = 0;
};

/**
 * DSD (.dsf / .dff, beleértve a DST-tömörített .dff-et, és a DSD-módú .wv) fájl megnyitása nyers DSD bájt-olvasásra (DoP-csomagoláshoz).
 * Hibás vagy csonka fájl esetén nullptr-t ad vissza és kitölti az `error`-t.
 */
std::unique_ptr<DsdRawSource> openDsdRawFile(const std::string& path, std::string* error = nullptr,
                                             std::shared_ptr<ee_analyzer::player::ByteSource> source = nullptr);

} // namespace ee_analyzer::dsd
