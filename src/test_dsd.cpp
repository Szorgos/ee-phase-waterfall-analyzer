/**
 * @file test_dsd.cpp
 * @brief DSD (.dsf / .dff) fejléc-értelmező, Kaiser-FIR átalakító, ID3v2 címke, tekerés,
 *        DST-dekóder (uncoded + aritmetikai + DSTI + hibás keret) és DoP 1.1 csomagoló/kibontó teszt.
 */
#include "audio_decoder.hpp"
#include "dsd.hpp"
#include "dst_decoder.h"
#include "file_player.hpp"
#include "music_library.hpp"
#include "sacd_iso.hpp"
#include "test_tmpdir.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace ee_analyzer;

namespace {

int gFail = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { std::cerr << "[HIBA] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n"; ++gFail; } \
} while (0)

constexpr double kPi = 3.14159265358979323846;

void writeLe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void writeLe64(std::vector<uint8_t>& out, uint64_t v) {
    writeLe32(out, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    writeLe32(out, static_cast<uint32_t>(v >> 32));
}

void writeBe16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void writeBe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void writeBe64(std::vector<uint8_t>& out, uint64_t v) {
    writeBe32(out, static_cast<uint32_t>(v >> 32));
    writeBe32(out, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
}

void writeFourCC(std::vector<uint8_t>& out, const char* id4) {
    out.insert(out.end(), id4, id4 + 4);
}

/**
 * 3. rendű, visszacsatolással stabilizált szigma-delta modulátor (DSD64 szimulátor).
 * Kimenet: MSB-first bájtfolyam (1 bit = +1.0, 0 bit = -1.0).
 * -6 dBFS (amp = 0,501187) szinuszra teljesen stabil, és >85 dB sávon belüli SNR-t ad.
 */
std::vector<uint8_t> generateSdmDsd(double freqHz, double ampLinear, uint32_t dsdRate, size_t numBytes) {
    double i1 = 0.0, i2 = 0.0, i3 = 0.0;
    double y = -1.0;
    std::vector<uint8_t> bytes(numBytes, 0);
    const double phaseStep = 2.0 * kPi * freqHz / static_cast<double>(dsdRate);
    double phase = 0.0;

    for (size_t b = 0; b < numBytes; ++b) {
        uint8_t acc = 0;
        for (int bit = 0; bit < 8; ++bit) {
            const double x = ampLinear * std::sin(phase);
            phase += phaseStep;
            // Stabil 3. rendű CIFB hurokszűrő
            const double err = x - y;
            i1 += 0.25 * err;
            i2 += 0.50 * (i1 - y);
            i3 += 0.85 * (i2 - y);
            // Szaturációs védelem az integratorok túlcsordulása ellen
            i1 = std::clamp(i1, -4.0, 4.0);
            i2 = std::clamp(i2, -4.0, 4.0);
            i3 = std::clamp(i3, -4.0, 4.0);
            const uint8_t bitVal = (i3 >= 0.0) ? 1u : 0u;
            y = bitVal ? 1.0 : -1.0;
            acc = static_cast<uint8_t>((acc << 1) | bitVal); // MSB-first
        }
        bytes[b] = acc;
    }
    return bytes;
}

/** Egyszerű ID3v2.3 blokk építése TIT2, TPE1, TALB szövegekkel. */
std::vector<uint8_t> buildId3v2Tag(const std::string& title, const std::string& artist, const std::string& album) {
    std::vector<uint8_t> frames;
    auto addTextFrame = [&](const char* id, const std::string& val) {
        frames.insert(frames.end(), id, id + 4);
        const uint32_t sz = static_cast<uint32_t>(1 + val.size());
        writeBe32(frames, sz);
        writeBe16(frames, 0); // flags
        frames.push_back(3);  // UTF-8 (ID3v2 stílus; parseId3v2 támogatja)
        frames.insert(frames.end(), val.begin(), val.end());
    };
    addTextFrame("TIT2", title);
    addTextFrame("TPE1", artist);
    addTextFrame("TALB", album);

    std::vector<uint8_t> tag;
    tag.insert(tag.end(), {'I', 'D', '3', 3, 0, 0}); // v2.3
    const uint32_t sz = static_cast<uint32_t>(frames.size());
    tag.push_back(static_cast<uint8_t>((sz >> 21) & 0x7Fu));
    tag.push_back(static_cast<uint8_t>((sz >> 14) & 0x7Fu));
    tag.push_back(static_cast<uint8_t>((sz >> 7) & 0x7Fu));
    tag.push_back(static_cast<uint8_t>(sz & 0x7Fu));
    tag.insert(tag.end(), frames.begin(), frames.end());
    return tag;
}

/** Sony DSF v1.01 fájl összeállítása MSB-first csatornánkénti bájtokból + opcionális ID3v2-vel. */
bool writeDsfFile(const fs::path& p, uint32_t dsdRate, uint32_t channels,
                  const std::vector<std::vector<uint8_t>>& chBytesMsb,
                  const std::vector<uint8_t>& id3Tag) {
    constexpr uint32_t kBlockSize = 4096;
    const size_t rawPerCh = chBytesMsb[0].size();
    const uint64_t sampleCount = static_cast<uint64_t>(rawPerCh) * 8ULL;
    const size_t numBlocks = (rawPerCh + kBlockSize - 1) / kBlockSize;
    const uint64_t dataPayloadBytes = static_cast<uint64_t>(numBlocks) * kBlockSize * channels;
    const uint64_t dataChunkSize = 12ULL + dataPayloadBytes;
    const uint64_t metaOffset = id3Tag.empty() ? 0ULL : (28ULL + 52ULL + dataChunkSize);
    const uint64_t totalFileSize = 28ULL + 52ULL + dataChunkSize + id3Tag.size();

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(totalFileSize));

    // [DSF Section 2.1] DSD chunk (28 bájt)
    writeFourCC(out, "DSD ");
    writeLe64(out, 28);
    writeLe64(out, totalFileSize);
    writeLe64(out, metaOffset);

    // [DSF Section 2.2] fmt chunk (52 bájt)
    writeFourCC(out, "fmt ");
    writeLe64(out, 52);
    writeLe32(out, 1);                          // format version = 1
    writeLe32(out, 0);                          // format id = 0 (DSD raw)
    writeLe32(out, channels == 1 ? 1u : 2u);    // channel type (1=mono, 2=stereo)
    writeLe32(out, channels);                   // channel num
    writeLe32(out, dsdRate);                    // sampling freq
    writeLe32(out, 1);                          // bits per sample = 1 (LSB-first)
    writeLe64(out, sampleCount);                // sample count per channel
    writeLe32(out, kBlockSize);                 // block size = 4096
    writeLe32(out, 0);                          // reserved = 0

    // [DSF Section 2.3] data chunk
    writeFourCC(out, "data");
    writeLe64(out, dataChunkSize);
    for (size_t blk = 0; blk < numBlocks; ++blk) {
        for (uint32_t c = 0; c < channels; ++c) {
            for (uint32_t i = 0; i < kBlockSize; ++i) {
                const size_t idx = blk * kBlockSize + i;
                // DSF bitsPerSample == 1: LSB-first per byte -> bitfordítás az MSB-first bemenetről
                uint8_t b = (idx < rawPerCh) ? dsd::reverseBits8(chBytesMsb[c][idx]) : 0x00u;
                out.push_back(b);
            }
        }
    }

    // [DSF Section 2.4] Metadata chunk (ID3v2)
    out.insert(out.end(), id3Tag.begin(), id3Tag.end());

    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return f.good();
}

/** Philips DSDIFF v1.5 fájl összeállítása MSB-first csatornánkénti bájtokból. */
bool writeDsdiffFile(const fs::path& p, uint32_t dsdRate, uint32_t channels,
                     const std::vector<std::vector<uint8_t>>& chBytesMsb, bool fakeDst = false) {
    std::vector<uint8_t> propSub;
    // FS
    writeFourCC(propSub, "FS  ");
    writeBe64(propSub, 4);
    writeBe32(propSub, dsdRate);
    // CHNL
    writeFourCC(propSub, "CHNL");
    writeBe64(propSub, 2 + static_cast<uint64_t>(channels) * 4);
    writeBe16(propSub, static_cast<uint16_t>(channels));
    for (uint32_t c = 0; c < channels; ++c) writeFourCC(propSub, c == 0 ? "SLFT" : "SRGT");
    // CMPR
    const std::string cmprName = fakeDst ? "DST" : "not compressed";
    const uint64_t cmprSize = 4 + 1 + cmprName.size();
    writeFourCC(propSub, "CMPR");
    writeBe64(propSub, cmprSize);
    writeFourCC(propSub, fakeDst ? "DST " : "DSD ");
    propSub.push_back(static_cast<uint8_t>(cmprName.size()));
    propSub.insert(propSub.end(), cmprName.begin(), cmprName.end());
    if (cmprSize & 1ULL) propSub.push_back(0); // [DFF 2.1] páros igazítás

    std::vector<uint8_t> fverChunk;
    writeFourCC(fverChunk, "FVER");
    writeBe64(fverChunk, 4);
    writeBe32(fverChunk, 0x01050000u); // v1.5

    std::vector<uint8_t> propChunk;
    writeFourCC(propChunk, "PROP");
    writeBe64(propChunk, 4 + propSub.size());
    writeFourCC(propChunk, "SND ");
    propChunk.insert(propChunk.end(), propSub.begin(), propSub.end());

    const size_t rawPerCh = chBytesMsb.empty() ? 0 : chBytesMsb[0].size();
    const uint64_t dataPayload = fakeDst ? 16ULL : (static_cast<uint64_t>(rawPerCh) * channels);
    std::vector<uint8_t> dataChunk;
    writeFourCC(dataChunk, fakeDst ? "DST " : "DSD ");
    writeBe64(dataChunk, dataPayload);
    if (fakeDst) {
        dataChunk.resize(dataChunk.size() + 16, 0);
    } else {
        for (size_t i = 0; i < rawPerCh; ++i) {
            for (uint32_t c = 0; c < channels; ++c) {
                dataChunk.push_back(chBytesMsb[c][i]); // MSB-first, 1 bájt/csatorna összefésülve
            }
        }
    }
    if (dataPayload & 1ULL) dataChunk.push_back(0);

    std::vector<uint8_t> out;
    writeFourCC(out, "FRM8");
    writeBe64(out, 4 + fverChunk.size() + propChunk.size() + dataChunk.size());
    writeFourCC(out, "DSD ");
    out.insert(out.end(), fverChunk.begin(), fverChunk.end());
    out.insert(out.end(), propChunk.begin(), propChunk.end());
    out.insert(out.end(), dataChunk.begin(), dataChunk.end());

    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return f.good();
}

/** Philips DSDIFF v1.5 DST-tömörített fájl összeállítása kész DSTF keretpuffer-listából. */
bool writeDstDsdiffFile(const fs::path& p, uint32_t dsdRate, uint32_t channels, uint16_t frameRate,
                        const std::vector<std::vector<uint8_t>>& dstFrames, bool withDsti, bool withDstc) {
    std::vector<uint8_t> propSub;
    writeFourCC(propSub, "FS  ");
    writeBe64(propSub, 4);
    writeBe32(propSub, dsdRate);

    writeFourCC(propSub, "CHNL");
    writeBe64(propSub, 2 + static_cast<uint64_t>(channels) * 4);
    writeBe16(propSub, static_cast<uint16_t>(channels));
    for (uint32_t c = 0; c < channels; ++c) writeFourCC(propSub, c == 0 ? "SLFT" : "SRGT");

    const std::string cmprName = "DST Encoded";
    const uint64_t cmprSize = 4 + 1 + cmprName.size();
    writeFourCC(propSub, "CMPR");
    writeBe64(propSub, cmprSize);
    writeFourCC(propSub, "DST ");
    propSub.push_back(static_cast<uint8_t>(cmprName.size()));
    propSub.insert(propSub.end(), cmprName.begin(), cmprName.end());
    if (cmprSize & 1ULL) propSub.push_back(0);

    std::vector<uint8_t> fverChunk;
    writeFourCC(fverChunk, "FVER");
    writeBe64(fverChunk, 4);
    writeBe32(fverChunk, 0x01050000u);

    std::vector<uint8_t> propChunk;
    writeFourCC(propChunk, "PROP");
    writeBe64(propChunk, 4 + propSub.size());
    writeFourCC(propChunk, "SND ");
    propChunk.insert(propChunk.end(), propSub.begin(), propSub.end());

    // DST chunk belseje: FRTE + DSTF (+ opcionális DSTC)
    std::vector<uint8_t> dstInner;
    writeFourCC(dstInner, "FRTE");
    writeBe64(dstInner, 6);
    writeBe32(dstInner, static_cast<uint32_t>(dstFrames.size()));
    writeBe16(dstInner, frameRate);

    std::vector<std::pair<uint64_t, uint32_t>> relIndex;
    relIndex.reserve(dstFrames.size());
    for (const auto& fr : dstFrames) {
        writeFourCC(dstInner, "DSTF");
        writeBe64(dstInner, fr.size());
        const uint64_t relPayloadOff = dstInner.size();
        dstInner.insert(dstInner.end(), fr.begin(), fr.end());
        if (fr.size() & 1u) dstInner.push_back(0);
        relIndex.push_back({relPayloadOff, static_cast<uint32_t>(fr.size())});
        if (withDstc) {
            // Opcionális CRC alchunk, a dekódernek át kell ugrania
            writeFourCC(dstInner, "DSTC");
            writeBe64(dstInner, 4);
            writeBe32(dstInner, 0x12345678u);
        }
    }

    std::vector<uint8_t> dstChunk;
    writeFourCC(dstChunk, "DST ");
    writeBe64(dstChunk, dstInner.size());
    dstChunk.insert(dstChunk.end(), dstInner.begin(), dstInner.end());
    if (dstInner.size() & 1u) dstChunk.push_back(0);

    // Abszolút offset, ahol a DST chunk adatrésze kezdődik a fájlban:
    // FRM8 (16) + FVER + PROP + DST header (12)
    const uint64_t dstDataAbsOff = 16ULL + fverChunk.size() + propChunk.size() + 12ULL;

    std::vector<uint8_t> dstiChunk;
    if (withDsti) {
        writeFourCC(dstiChunk, "DSTI");
        writeBe64(dstiChunk, static_cast<uint64_t>(relIndex.size()) * 12ULL);
        for (const auto& e : relIndex) {
            writeBe64(dstiChunk, dstDataAbsOff + e.first);
            writeBe32(dstiChunk, e.second);
        }
    }

    std::vector<uint8_t> out;
    writeFourCC(out, "FRM8");
    writeBe64(out, 4 + fverChunk.size() + propChunk.size() + dstChunk.size() + dstiChunk.size());
    writeFourCC(out, "DSD ");
    out.insert(out.end(), fverChunk.begin(), fverChunk.end());
    out.insert(out.end(), propChunk.begin(), propChunk.end());
    out.insert(out.end(), dstChunk.begin(), dstChunk.end());
    out.insert(out.end(), dstiChunk.begin(), dstiChunk.end());

    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return f.good();
}

/**
 * Minimális szintetikus DSTCoded=1 (aritmetikailag kódolt) keret előállító az aritmetikai
 * dekóder önellenőrzéséhez (ISO/IEC 14496-3 Subpart 10).
 */
std::vector<uint8_t> encodeSyntheticDstFrame(const uint8_t* interleavedMsb, size_t bytesPerCh, uint32_t channels) {
    std::vector<uint8_t> bits;
    bits.reserve(bytesPerCh * channels * 9);
    auto pushBit = [&](uint32_t b) { bits.push_back(static_cast<uint8_t>(b & 1u)); };
    auto pushBits = [&](uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i) pushBit((v >> i) & 1u);
    };

    // DSTCoded=1, SameSeg=1, SameSegAllCh=1, EndOfChSeg=1, SameMap=1, AllChSame=1
    pushBit(1);
    pushBit(1);
    pushBit(1);
    pushBit(1);
    pushBit(1);
    pushBit(1);
    // HalfProb: minden csatornán 1 (az első filterLen mintán prob=128)
    for (uint32_t c = 0; c < channels; ++c) pushBit(1);

    // Filter Coef Set (1 elem, length=4, uncoded)
    const int fCoeff[4] = {64, -32, 16, -8};
    pushBits(4 - 1, 7);
    pushBit(0);
    for (int c : fCoeff) pushBits(static_cast<uint32_t>(c) & 0x1FFu, 9);

    // Probability Table (1 elem, length=4, uncoded, offset=1)
    const int pCoeff[4] = {100, 80, 60, 40};
    pushBits(4 - 1, 6);
    pushBit(0);
    for (int p : pCoeff) pushBits(static_cast<uint32_t>(p - 1) & 0x7Fu, 7);

    // Arithmetic Coded Data start bit = 0
    pushBit(0);

    // Aritmetikai kódoló (a dekóder ac_get pontos inverze, carry-propagálással)
    const size_t acStartBit = bits.size();
    uint32_t A = 4095u;
    uint32_t C = 0u;
    auto emitAcBit = [&](uint32_t bit, uint32_t carry) {
        if (carry) {
            size_t idx = bits.size();
            while (idx > acStartBit) {
                --idx;
                if (bits[idx] == 0) {
                    bits[idx] = 1;
                    break;
                }
                bits[idx] = 0;
            }
        }
        bits.push_back(static_cast<uint8_t>(bit & 1u));
    };
    auto acPut = [&](int prob, int residual) {
        const uint32_t k = (A >> 8) | ((A >> 7) & 1u);
        const uint32_t q = k * static_cast<uint32_t>(prob);
        const uint32_t a_q = A - q;
        if (residual) {
            A = a_q;
        } else {
            C += a_q;
            A = q;
        }
        while (A < 2048u) {
            A <<= 1;
            const uint32_t carry = C >> 12;
            const uint32_t outBit = (C >> 11) & 1u;
            emitAcBit(outBit, carry);
            C = (C & 0x7FFu) << 1;
        }
    };

    // dst_x_bit (0)
    const uint8_t xProb = static_cast<uint8_t>((dsd::reverseBits8(static_cast<uint8_t>(fCoeff[0] & 127)) >> 1) + 1);
    acPut(xProb, 0);

    std::vector<uint64_t> statusLo(channels, 0xAAAAAAAAAAAAAAAAULL);
    const size_t samplesPerFrame = bytesPerCh * 8u;
    for (size_t i = 0; i < samplesPerFrame; ++i) {
        const size_t byteBase = (i >> 3) * channels;
        const unsigned bitShift = 7u - static_cast<unsigned>(i & 7u);
        for (uint32_t ch = 0; ch < channels; ++ch) {
            const uint64_t s0 = statusLo[ch];
            int predict = 0;
            for (int l = 0; l < 4; ++l) {
                predict += (static_cast<int>((s0 >> l) & 1u) * 2 - 1) * fCoeff[l];
            }
            const int16_t pred16 = static_cast<int16_t>(predict);
            int prob = 128;
            if (i >= 4u) {
                const unsigned absP = static_cast<unsigned>(pred16 < 0 ? -static_cast<int>(pred16) : static_cast<int>(pred16));
                const unsigned idx = std::min<unsigned>(absP >> 3, 3u);
                prob = pCoeff[idx];
            }
            const int v = (interleavedMsb[byteBase + ch] >> bitShift) & 1;
            const int residual = ((static_cast<int>(pred16) >> 15) ^ v) & 1;
            acPut(prob, residual);
            statusLo[ch] = (s0 << 1) | static_cast<uint64_t>(v);
        }
    }

    // Maradék 12 bit kiürítése carry-vel + 16 db záró 0 bit
    for (int i = 0; i < 12; ++i) {
        const uint32_t carry = C >> 12;
        const uint32_t outBit = (C >> 11) & 1u;
        emitAcBit(outBit, carry);
        C = (C & 0x7FFu) << 1;
    }
    for (int i = 0; i < 16; ++i) pushBit(0);

    std::vector<uint8_t> out((bits.size() + 7u) / 8u, 0);
    for (size_t i = 0; i < bits.size(); ++i) {
        if (bits[i]) out[i >> 3] |= static_cast<uint8_t>(1u << (7u - (i & 7u)));
    }
    return out;
}

/** Szintetikus SACD ISO-író segédstruktúrái (csak teszteléshez; valódi SACD ISO-t nem helyettesít). */
struct SynthSacdTrackSpec {
    std::string titleLatin1;
    std::string artistLatin1;
    std::vector<std::vector<uint8_t>> frames; // nyers 9408 B DSD vagy DST keretbájtok
};

struct SynthSacdDiscSpec {
    bool hasStereo = true;
    bool hasMultiChannel = false;
    bool dstEncoded = false; // false -> FRAME_FORMAT_DSD_3_IN_14 (2), true -> FRAME_FORMAT_DST (0)
    uint8_t charsetCode = 2; // 2 = ISO-8859-1, 3 = RIS-506 (nem támogatott)
    std::string albumLatin1 = "\xC9jszakai Szimf\xF3nia"; // "Éjszakai Szimfónia" (ISO-8859-1)
    std::string artistLatin1 = "B\xE1rdos \xC1""d\xE1m";  // "Bárdos Ádám" (ISO-8859-1)
    uint16_t year = 2024;
    std::vector<SynthSacdTrackSpec> tracks;
    int corruptAudioSectorRel = -1; // >=0 esetén az adott relatív audió szektor szándékosan sérült lesz
};

void putBe16At(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[1] = static_cast<uint8_t>(v & 0xFFu);
}

void putBe32At(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

void writeTimecodeAt(uint8_t* p, uint32_t totalFrames) {
    p[0] = static_cast<uint8_t>(totalFrames / (60u * 75u));
    p[1] = static_cast<uint8_t>((totalFrames / 75u) % 60u);
    p[2] = static_cast<uint8_t>(totalFrames % 75u);
    p[3] = 0;
}

bool writeSyntheticSacdIso(const fs::path& p, const SynthSacdDiscSpec& spec) {
    constexpr size_t kLsn = 2048;
    constexpr uint32_t kMasterLsn = 510;
    constexpr uint32_t kTwoChTocLsn = 520;
    constexpr uint32_t kMulChTocLsn = 525;
    constexpr uint32_t kAudioStartLsn = 530;

    // 1. Összes sztereó keret becsomagolása 2048 bájtos hangszektorokba (számhatáron szektor-megosztással!)
    struct PendingChunk {
        bool frameStart;
        uint32_t tc;
        uint8_t dstTotalPkts;
        std::vector<uint8_t> data;
    };
    std::vector<std::vector<uint8_t>> audioSectors;
    std::vector<uint32_t> trackStartLsn(spec.tracks.size(), kAudioStartLsn);
    std::vector<uint32_t> trackEndLsn(spec.tracks.size(), kAudioStartLsn);
    std::vector<uint32_t> trackStartFrame(spec.tracks.size(), 0);
    std::vector<uint32_t> trackDurFrames(spec.tracks.size(), 0);

    if (spec.hasStereo && !spec.tracks.empty()) {
        // Aktív szektor építő
        struct CurSec {
            struct Pkt { bool start; uint8_t type; std::vector<uint8_t> data; };
            struct Fi { uint32_t tc; uint8_t secCnt; };
            std::vector<Pkt> pkts;
            std::vector<Fi> fis;
            size_t headerBytes(bool dst) const {
                return 1u + pkts.size() * 2u + fis.size() * (dst ? 4u : 3u);
            }
            size_t payloadBytes() const {
                size_t s = 0;
                for (const auto& pk : pkts) s += pk.data.size();
                return s;
            }
            size_t freeForNextPkt(bool dst, bool isStart) const {
                if (pkts.size() >= 7u) return 0;
                if (isStart && fis.size() >= 7u) return 0;
                const size_t needHdr = headerBytes(dst) + 2u + (isStart ? (dst ? 4u : 3u) : 0u);
                const size_t used = needHdr + payloadBytes();
                return (used < kLsn) ? (kLsn - used) : 0;
            }
            std::vector<uint8_t> flush(bool dst) {
                std::vector<uint8_t> sec(kLsn, 0);
                sec[0] = static_cast<uint8_t>(((pkts.size() & 7u) << 5) | ((fis.size() & 7u) << 2) | (dst ? 1u : 0u));
                size_t pos = 1;
                for (const auto& pk : pkts) {
                    const uint16_t len = static_cast<uint16_t>(pk.data.size());
                    sec[pos] = static_cast<uint8_t>((pk.start ? 0x80u : 0u) | ((pk.type & 7u) << 3) | ((len >> 8) & 7u));
                    sec[pos + 1] = static_cast<uint8_t>(len & 0xFFu);
                    pos += 2;
                }
                for (const auto& fi : fis) {
                    sec[pos] = static_cast<uint8_t>(fi.tc / (60u * 75u));
                    sec[pos + 1] = static_cast<uint8_t>((fi.tc / 75u) % 60u);
                    sec[pos + 2] = static_cast<uint8_t>(fi.tc % 75u);
                    pos += 3;
                    if (dst) {
                        sec[pos++] = static_cast<uint8_t>((fi.secCnt & 0x1Fu) << 2); // stereo: ch_bit2=0, ch_bit3=0
                    }
                }
                for (const auto& pk : pkts) {
                    std::memcpy(sec.data() + pos, pk.data.data(), pk.data.size());
                    pos += pk.data.size();
                }
                pkts.clear();
                fis.clear();
                return sec;
            }
        } cur;

        uint32_t globalTc = 0;
        for (size_t t = 0; t < spec.tracks.size(); ++t) {
            trackStartFrame[t] = globalTc;
            trackDurFrames[t] = static_cast<uint32_t>(spec.tracks[t].frames.size());
            bool setStartLsn = false;
            for (const auto& fr : spec.tracks[t].frames) {
                // Előre kiszámítjuk, hány csomagba fér el a keret (DST sector_count mezőhöz)
                // Konzervatívan max 1900 bájt/csomag, az első csomag befér az aktuális szektorba ha legalább 128 bájt szabad
                std::vector<std::vector<uint8_t>> chunks;
                size_t off = 0;
                size_t firstAvail = cur.freeForNextPkt(spec.dstEncoded, true);
                if (firstAvail < 128u && !cur.pkts.empty()) {
                    audioSectors.push_back(cur.flush(spec.dstEncoded));
                    firstAvail = cur.freeForNextPkt(spec.dstEncoded, true);
                }
                if (!setStartLsn) {
                    trackStartLsn[t] = kAudioStartLsn + static_cast<uint32_t>(audioSectors.size());
                    setStartLsn = true;
                }
                const size_t firstTake = std::min<size_t>(fr.size(), std::min<size_t>(firstAvail, 1900u));
                chunks.emplace_back(fr.begin(), fr.begin() + static_cast<std::ptrdiff_t>(firstTake));
                off += firstTake;
                while (off < fr.size()) {
                    const size_t take = std::min<size_t>(fr.size() - off, 2000u);
                    chunks.emplace_back(fr.begin() + static_cast<std::ptrdiff_t>(off),
                                        fr.begin() + static_cast<std::ptrdiff_t>(off + take));
                    off += take;
                }
                const uint8_t pktCnt = static_cast<uint8_t>(chunks.size());
                for (size_t ci = 0; ci < chunks.size(); ++ci) {
                    const bool isStart = (ci == 0);
                    if (cur.freeForNextPkt(spec.dstEncoded, isStart) < chunks[ci].size()) {
                        audioSectors.push_back(cur.flush(spec.dstEncoded));
                        if (isStart && t > 0 && trackStartLsn[t] < kAudioStartLsn + audioSectors.size()) {
                            // Csak akkor frissítjük, ha az első keret ténylegesen az új szektorban indult
                            if (&fr == &spec.tracks[t].frames.front()) {
                                trackStartLsn[t] = kAudioStartLsn + static_cast<uint32_t>(audioSectors.size());
                            }
                        }
                    }
                    if (isStart) cur.fis.push_back({globalTc, pktCnt});
                    cur.pkts.push_back({isStart, 2u, std::move(chunks[ci])});
                    trackEndLsn[t] = kAudioStartLsn + static_cast<uint32_t>(audioSectors.size());
                }
                ++globalTc;
            }
        }
        if (!cur.pkts.empty()) {
            audioSectors.push_back(cur.flush(spec.dstEncoded));
        }
        if (spec.corruptAudioSectorRel >= 0 &&
            static_cast<size_t>(spec.corruptAudioSectorRel) < audioSectors.size()) {
            // Szándékosan hibás szektor (érvénytelen fejléc: 0 csomag)
            std::fill(audioSectors[static_cast<size_t>(spec.corruptAudioSectorRel)].begin(),
                      audioSectors[static_cast<size_t>(spec.corruptAudioSectorRel)].end(), 0x00u);
        }
    }

    const uint32_t totalSectors = kAudioStartLsn + static_cast<uint32_t>(audioSectors.size()) + 1u;
    std::vector<uint8_t> img(static_cast<size_t>(totalSectors) * kLsn, 0);
    auto secPtr = [&](uint32_t lsn) -> uint8_t* { return img.data() + static_cast<size_t>(lsn) * kLsn; };

    // 2. Master TOC (510..519)
    {
        uint8_t* mt = secPtr(kMasterLsn);
        std::memcpy(mt, "SACDMTOC", 8);
        mt[8] = 1; mt[9] = 20;
        putBe16At(mt + 16, 1); // album_set_size
        putBe16At(mt + 18, 1); // album_sequence_number (disc 1)
        mt[40] = 1; mt[43] = 5; // General -> Classical
        if (spec.hasStereo) {
            putBe32At(mt + 64, kTwoChTocLsn);
            putBe16At(mt + 84, 5);
        }
        if (spec.hasMultiChannel) {
            putBe32At(mt + 72, kMulChTocLsn);
            putBe16At(mt + 86, 1);
        }
        putBe16At(mt + 120, spec.year);
        mt[122] = 12; mt[123] = 7;
        mt[128] = 1; // text_area_count
        mt[136] = 'e'; mt[137] = 'n'; mt[138] = spec.charsetCode; mt[139] = 0;

        // SACDText (511..518)
        for (uint32_t li = 0; li < 8; ++li) {
            uint8_t* st = secPtr(kMasterLsn + 1u + li);
            std::memcpy(st, "SACDText", 8);
            if (li == 0) {
                uint16_t off = 48;
                if (!spec.albumLatin1.empty()) {
                    putBe16At(st + 16, off);
                    std::memcpy(st + off, spec.albumLatin1.data(), spec.albumLatin1.size());
                    off = static_cast<uint16_t>(off + spec.albumLatin1.size() + 1u);
                }
                if (!spec.artistLatin1.empty()) {
                    putBe16At(st + 18, off);
                    std::memcpy(st + off, spec.artistLatin1.data(), spec.artistLatin1.size());
                }
            }
        }
        std::memcpy(secPtr(kMasterLsn + 9u), "SACD_Man", 8);
    }

    // 3. TWOCHTOC (520..524)
    if (spec.hasStereo) {
        uint8_t* at = secPtr(kTwoChTocLsn);
        std::memcpy(at, "TWOCHTOC", 8);
        at[8] = 1; at[9] = 20;
        putBe16At(at + 10, 5); // area toc size
        at[20] = 0x04;         // DSD64 (2822400 Hz)
        at[21] = spec.dstEncoded ? 0u : 2u; // FRAME_FORMAT_DST (0) vagy FRAME_FORMAT_DSD_3_IN_14 (2)
        at[32] = 2;            // 2 csatorna
        at[33] = 0;            // stereo loudspeaker_config = 0
        at[69] = static_cast<uint8_t>(spec.tracks.size());
        putBe32At(at + 72, kAudioStartLsn);
        const uint32_t lastLsn = audioSectors.empty() ? kAudioStartLsn : (kAudioStartLsn + static_cast<uint32_t>(audioSectors.size()) - 1u);
        putBe32At(at + 76, lastLsn);
        at[80] = 1;
        at[88] = 'e'; at[89] = 'n'; at[90] = spec.charsetCode; at[91] = 0;

        // SACDTRL1 (521)
        uint8_t* t1 = secPtr(kTwoChTocLsn + 1u);
        std::memcpy(t1, "SACDTRL1", 8);
        for (size_t i = 0; i < spec.tracks.size(); ++i) {
            putBe32At(t1 + 8u + i * 4u, trackStartLsn[i]);
            const uint32_t lenLsn = (trackEndLsn[i] >= trackStartLsn[i]) ? (trackEndLsn[i] - trackStartLsn[i] + 1u) : 1u;
            putBe32At(t1 + 8u + 255u * 4u + i * 4u, lenLsn);
        }

        // SACDTRL2 (522)
        uint8_t* t2 = secPtr(kTwoChTocLsn + 2u);
        std::memcpy(t2, "SACDTRL2", 8);
        for (size_t i = 0; i < spec.tracks.size(); ++i) {
            writeTimecodeAt(t2 + 8u + i * 4u, trackStartFrame[i]);
            writeTimecodeAt(t2 + 8u + 255u * 4u + i * 4u, trackDurFrames[i]);
        }

        // SACDTTxt (523)
        uint8_t* tt = secPtr(kTwoChTocLsn + 3u);
        std::memcpy(tt, "SACDTTxt", 8);
        size_t pos = 8u + spec.tracks.size() * 2u;
        if (pos < 64u) pos = 64u;
        for (size_t i = 0; i < spec.tracks.size(); ++i) {
            putBe16At(tt + 8u + i * 2u, static_cast<uint16_t>(pos));
            const uint8_t amount = static_cast<uint8_t>((!spec.tracks[i].titleLatin1.empty() ? 1u : 0u) +
                                                        (!spec.tracks[i].artistLatin1.empty() ? 1u : 0u));
            tt[pos] = amount;
            pos += 4u;
            if (!spec.tracks[i].titleLatin1.empty()) {
                tt[pos++] = 0x01u; // TRACK_TYPE_TITLE
                tt[pos++] = 0x20u;
                std::memcpy(tt + pos, spec.tracks[i].titleLatin1.data(), spec.tracks[i].titleLatin1.size());
                pos += spec.tracks[i].titleLatin1.size();
                tt[pos++] = 0;
            }
            if (!spec.tracks[i].artistLatin1.empty()) {
                tt[pos++] = 0x02u; // TRACK_TYPE_PERFORMER
                tt[pos++] = 0x20u;
                std::memcpy(tt + pos, spec.tracks[i].artistLatin1.data(), spec.tracks[i].artistLatin1.size());
                pos += spec.tracks[i].artistLatin1.size();
                tt[pos++] = 0;
            }
        }

        // SACD_IGL (524)
        std::memcpy(secPtr(kTwoChTocLsn + 4u), "SACD_IGL", 8);
    }

    // 4. MULCHTOC (525, opcionális)
    if (spec.hasMultiChannel) {
        uint8_t* mc = secPtr(kMulChTocLsn);
        std::memcpy(mc, "MULCHTOC", 8);
        mc[8] = 1; mc[9] = 20;
        putBe16At(mc + 10, 1);
        mc[20] = 0x04;
        mc[21] = 0u;
        mc[32] = 6;
        mc[33] = static_cast<uint8_t>(4u << 3);
        mc[69] = 1;
    }

    // 5. Hangszektorok bemásolása (530..)
    for (size_t i = 0; i < audioSectors.size(); ++i) {
        std::memcpy(secPtr(kAudioStartLsn + static_cast<uint32_t>(i)), audioSectors[i].data(), kLsn);
    }

    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(img.data()), static_cast<std::streamsize>(img.size()));
    return f.good();
}

/** Néma tesztkimenet a valódi FilePlayer PCM és DoP útjának ellenőrzéséhez (hangot nem ad ki). */
class SilentTestOutput final : public player::PlayerOutput {
public:
    bool open(uint32_t sampleRate, RenderFn render, std::string*) override {
        std::lock_guard<std::mutex> lk(mu_);
        rate_ = sampleRate;
        dop_ = false;
        render_ = std::move(render);
        renderDop_ = nullptr;
        return true;
    }
    bool openDop(uint32_t dopSampleRate, RenderDopFn render, std::string*) override {
        std::lock_guard<std::mutex> lk(mu_);
        rate_ = dopSampleRate;
        dop_ = true;
        render_ = nullptr;
        renderDop_ = std::move(render);
        return true;
    }
    void close() override {
        std::lock_guard<std::mutex> lk(mu_);
        active_ = false;
        render_ = nullptr;
        renderDop_ = nullptr;
    }
    void setActive(bool active) override { active_ = active; }
    void lock() override { mu_.lock(); }
    void unlock() override { mu_.unlock(); }
    void flush() override {}
    std::vector<uint32_t> supportedRates() const override { return {44100, 48000, 88200, 96000, 176400, 192000}; }

    void pullPcm(float* stereo, size_t frames) {
        std::lock_guard<std::mutex> lk(mu_);
        if (render_) render_(stereo, frames);
    }
    void pullDop(int32_t* stereoDop, size_t frames) {
        std::lock_guard<std::mutex> lk(mu_);
        if (renderDop_) renderDop_(stereoDop, frames);
    }
    bool isDop() const { return dop_; }
    uint32_t openedRate() const { return rate_; }

private:
    std::mutex mu_;
    uint32_t rate_ = 0;
    bool dop_ = false;
    bool active_ = false;
    RenderFn render_;
    RenderDopFn renderDop_;
};

/** FIR frekvenciaátvitel |H(f)| mérése dB-ben a szűrő tényleges együtthatóiból. */
double measureFirMagnitudeDb(const std::vector<double>& h, double freqHz, double dsdRate) {
    double re = 0.0, im = 0.0;
    const double w = 2.0 * kPi * freqHz / dsdRate;
    for (size_t n = 0; n < h.size(); ++n) {
        re += h[n] * std::cos(w * static_cast<double>(n));
        im -= h[n] * std::sin(w * static_cast<double>(n));
    }
    const double mag = std::hypot(re, im);
    return 20.0 * std::log10(std::max(mag, 1e-12));
}

/** Hann-ablakolt spektrumanalízis a dekódolt PCM csatornán: csúcsfrekvencia, jelszint és 20 Hz–20 kHz sávzaj. */
struct SpectrumStats {
    double peakFreqHz = 0.0;
    double peakLevelDbfs = -200.0;
    double noise20_20kDbfs = -200.0;
};

SpectrumStats analyzePcmChannel(const std::vector<float>& interleaved, uint32_t channels, uint32_t chIdx,
                                uint32_t sampleRate, size_t startFrame, size_t N) {
    // Blackman-Harris ablak az igen alacsony oldalnyalábokért (>-92 dB), hogy az 1 kHz-es alaphang
    // szivárgása ne takarja el a 20 Hz-20 kHz zajszintet.
    std::vector<double> x(N);
    double wSum = 0.0;
    for (size_t n = 0; n < N; ++n) {
        const double t = 2.0 * kPi * static_cast<double>(n) / static_cast<double>(N - 1);
        const double w = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2.0 * t) - 0.01168 * std::cos(3.0 * t);
        x[n] = static_cast<double>(interleaved[(startFrame + n) * channels + chIdx]) * w;
        wSum += w;
    }

    const size_t minBin = std::max<size_t>(1, static_cast<size_t>(std::ceil(20.0 * N / sampleRate)));
    const size_t maxBin = std::min<size_t>(N / 2 - 1, static_cast<size_t>(std::floor(20000.0 * N / sampleRate)));

    std::vector<double> mag2(maxBin + 1, 0.0);
    size_t bestBin = minBin;
    double bestMag2 = -1.0;

    for (size_t k = minBin; k <= maxBin; ++k) {
        double re = 0.0, im = 0.0;
        const double w = 2.0 * kPi * static_cast<double>(k) / static_cast<double>(N);
        for (size_t n = 0; n < N; ++n) {
            re += x[n] * std::cos(w * static_cast<double>(n));
            im -= x[n] * std::sin(w * static_cast<double>(n));
        }
        mag2[k] = re * re + im * im;
        if (mag2[k] > bestMag2) {
            bestMag2 = mag2[k];
            bestBin = k;
        }
    }

    // Szinusz amplitúdó: koherens nyereség wSum / 2 -> 0 dBFS szinusz csúcsértéke 1.0
    const double peakAmp = 2.0 * std::sqrt(bestMag2) / wSum;

    // 20 Hz..20 kHz sávon belüli összzaj (a csúcs ±4 bin ablakának és egyenáramú komponensnek kizárásával,
    // ablak ekvivalens zaj-sávszélességével ENBW korrekcióval).
    double w2Sum = 0.0;
    for (size_t n = 0; n < N; ++n) {
        const double t = 2.0 * kPi * static_cast<double>(n) / static_cast<double>(N - 1);
        const double w = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2.0 * t) - 0.01168 * std::cos(3.0 * t);
        w2Sum += w * w;
    }
    const double enbw = static_cast<double>(N) * w2Sum / (wSum * wSum); // ~2.004 Blackman-Harrisra

    double noisePower = 0.0;
    for (size_t k = minBin; k <= maxBin; ++k) {
        if (k + 4 >= bestBin && k <= bestBin + 4) continue;
        // Kétoldali spektrum konvertálása egyoldali RMS négyzetre: 2 * |X[k]|^2 / (N * w2Sum) * (enbw korrekció)
        noisePower += 2.0 * mag2[k] / (static_cast<double>(N) * w2Sum);
    }
    noisePower /= enbw;

    // dBFS-hez képest: teljes skálás szinusz RMS = 1 / sqrt(2) -> P_fs = 0.5
    SpectrumStats st;
    st.peakFreqHz = static_cast<double>(bestBin) * static_cast<double>(sampleRate) / static_cast<double>(N);
    st.peakLevelDbfs = 20.0 * std::log10(std::max(peakAmp, 1e-12));
    st.noise20_20kDbfs = 10.0 * std::log10(std::max(noisePower / 0.5, 1e-15));
    return st;
}

} // namespace

int main() {
    std::cout << "=== TEST_DSD INDÍTÁS ===\n";

    // 1. Szűrő tervezésének és paramétereinek ellenőrzése (44.1 kHz és 48 kHz DSD család)
    {
        dsd::DsdToPcmConverter conv64;
        CHECK(conv64.init(2822400, 88200, 2), "DSD64->88200 FIR init sikertelen");
        double coeffSum = 0.0;
        for (double c : conv64.coeffs()) coeffSum += c;
        CHECK(std::abs(coeffSum - 1.0) < 1e-6, "FIR együtthatók összege != 1.0 (0 dB erősítés)");

        const double h1k = measureFirMagnitudeDb(conv64.coeffs(), 1000.0, 2822400.0);
        const double h20k = measureFirMagnitudeDb(conv64.coeffs(), 20000.0, 2822400.0);
        const double h42k = measureFirMagnitudeDb(conv64.coeffs(), 42000.0, 2822400.0);
        const double h68k = measureFirMagnitudeDb(conv64.coeffs(), 68200.0, 2822400.0);
        const double h500k = measureFirMagnitudeDb(conv64.coeffs(), 500000.0, 2822400.0);
        std::cout << "[FIR] taps=" << conv64.coeffs().size()
                  << " H(1kHz)=" << h1k << " dB, H(20kHz)=" << h20k
                  << " dB, H(42kHz)=" << h42k << " dB, H(68.2kHz)=" << h68k
                  << " dB, H(500kHz)=" << h500k << " dB\n";
        CHECK(std::abs(h1k) < 0.05, "FIR átvitel 1 kHz-en kívül esik a +-0.05 dB-en");
        CHECK(std::abs(h20k) < 0.10, "FIR átvitel 20 kHz-en túl sokat esik");
        CHECK(h42k < -95.0 && h68k < -95.0 && h500k < -95.0, "FIR zárósáv csillapítás < 95 dB");

        uint32_t pcm48 = 0, dop48 = 0;
        CHECK(dsd::resolveDsdRates(3072000, pcm48, dop48) && pcm48 == 96000 && dop48 == 192000,
              "48 kHz család DSD64 -> 96000 Hz feloldás hibás");
    }

    // 2. DSD64 (0,5 s = 1 411 200 minta = 176 400 bájt / csatorna = 44 100 PCM keret @ 88 200 Hz)
    // Bal csatorna: 1000 Hz, -6.0 dBFS; Jobb csatorna: 2000 Hz, -6.0 dBFS
    constexpr uint32_t kDsdRate = 2822400;
    constexpr uint32_t kPcmRate = 88200;
    constexpr uint32_t kChannels = 2;
    constexpr size_t kDsdBytesPerCh = 176400; // 43 * 4096 + 272 -> nem osztható 4096-tal, így a DSF blokkhatárt és paddinget is teszteli!
    constexpr uint64_t kExpectedPcmFrames = (static_cast<uint64_t>(kDsdBytesPerCh) * 8ULL) / 32ULL; // 44100
    const double ampMinus6Db = std::pow(10.0, -6.0 / 20.0); // 0.501187

    std::vector<std::vector<uint8_t>> dsdChannels(2);
    dsdChannels[0] = generateSdmDsd(1000.0, ampMinus6Db, kDsdRate, kDsdBytesPerCh);
    dsdChannels[1] = generateSdmDsd(2000.0, ampMinus6Db, kDsdRate, kDsdBytesPerCh);

    const fs::path tmpDir = aq_test::tempRoot("aq_dsd") / "aqulify_dsd_test";
    fs::create_directories(tmpDir);
    const fs::path dsfPath = tmpDir / "sinus_1k_2k.dsf";
    const fs::path dffPath = tmpDir / "sinus_1k_2k.dff";
    const fs::path dstDffPath = tmpDir / "compressed_dst.dff";

    const auto id3 = buildId3v2Tag("DSD Szinusz Teszt", "Aqulify SDM", "DSD64 Referencia");
    CHECK(writeDsfFile(dsfPath, kDsdRate, kChannels, dsdChannels, id3), "DSF fájl írása sikertelen");
    CHECK(writeDsdiffFile(dffPath, kDsdRate, kChannels, dsdChannels, false), "DFF fájl írása sikertelen");
    CHECK(writeDsdiffFile(dstDffPath, kDsdRate, kChannels, dsdChannels, true), "DST DFF fájl írása sikertelen");

    CHECK(player::isSupportedFile(dsfPath.string()), "isSupportedFile false .dsf-re");
    CHECK(player::isSupportedFile(dffPath.string()), "isSupportedFile false .dff-re");

    // 3. DSF és DFF dekódolás, fejléc, ID3v2, PCM szint/frekvencia/zaj, tekerés ellenőrzése
    auto verifyPcmDecoder = [&](const fs::path& p, bool expectTags, const char* label) {
        std::string err;
        auto dec = player::openDecoder(p.string(), &err, false);
        CHECK(dec != nullptr, std::string(label) + " openDecoder sikertelen: " + err);
        if (!dec) return;

        CHECK(dec->sampleRate() == kPcmRate, std::string(label) + " sampleRate != 88200");
        CHECK(dec->channels() == kChannels, std::string(label) + " channels != 2");
        CHECK(dec->totalFrames() == kExpectedPcmFrames, std::string(label) + " totalFrames != 44100");

        if (expectTags) {
            CHECK(dec->tags().title == "DSD Szinusz Teszt", "DSF ID3v2 TIT2 hibás");
            CHECK(dec->tags().artist == "Aqulify SDM", "DSF ID3v2 TPE1 hibás");
            CHECK(dec->tags().album == "DSD64 Referencia", "DSF ID3v2 TALB hibás");
        }

        std::vector<float> pcm(kExpectedPcmFrames * kChannels, 0.0f);
        size_t totalRead = 0;
        while (totalRead < kExpectedPcmFrames) {
            const size_t got = dec->read(pcm.data() + totalRead * kChannels,
                                         std::min<size_t>(4096, kExpectedPcmFrames - totalRead));
            if (got == 0) break;
            totalRead += got;
        }
        CHECK(totalRead == kExpectedPcmFrames, std::string(label) + " tényleges olvasott hossz != totalFrames");
        // Fájlvég után 0-t ad vissza
        float extra[4]{};
        CHECK(dec->read(extra, 2) == 0, std::string(label) + " EOF után még adott adatot");

        // 88200 Hz-en 8820 minta = pontosan 0.1 s (bin szélesség = 10 Hz -> 1000 Hz pontosan bin 100, 2000 Hz pontosan bin 200!)
        constexpr size_t kStart = 8820;
        constexpr size_t kAnaN = 8820;
        const auto stL = analyzePcmChannel(pcm, kChannels, 0, kPcmRate, kStart, kAnaN);
        const auto stR = analyzePcmChannel(pcm, kChannels, 1, kPcmRate, kStart, kAnaN);
        std::cout << "[" << label << "] L: f=" << stL.peakFreqHz << " Hz, szint=" << stL.peakLevelDbfs
                  << " dBFS, zaj(20Hz-20kHz)=" << stL.noise20_20kDbfs << " dBFS\n";
        std::cout << "[" << label << "] R: f=" << stR.peakFreqHz << " Hz, szint=" << stR.peakLevelDbfs
                  << " dBFS, zaj(20Hz-20kHz)=" << stR.noise20_20kDbfs << " dBFS\n";

        CHECK(std::abs(stL.peakFreqHz - 1000.0) < 1.0, std::string(label) + " L csúcsfrekvencia != 1000 Hz");
        CHECK(std::abs(stR.peakFreqHz - 2000.0) < 1.0, std::string(label) + " R csúcsfrekvencia != 2000 Hz");
        // A -6 dBFS-es (≈50%-os modulációs mélységű, azaz 0 dB SACD) bemenet a ×2 kimeneti erősítéssel (+6,02 dB,
        // DsdToPcmConverter::kOutputGain) ≈ 0 dBFS lesz: várt szint -6,0 + 6,0206 = +0,02 dBFS
        const double expectedDb = -6.0 + 20.0 * std::log10(dsd::DsdToPcmConverter::kOutputGain);
        CHECK(std::abs(stL.peakLevelDbfs - expectedDb) <= 0.2, std::string(label) + " L jelszint kívül a várt (+0,02 dBFS) ±0,2 dB-en");
        CHECK(std::abs(stR.peakLevelDbfs - expectedDb) <= 0.2, std::string(label) + " R jelszint kívül a várt (+0,02 dBFS) ±0,2 dB-en");
        // Indokolt zajküszöb: a 3. rendű SDM kvantálási zaja 20 Hz-20 kHz között (OSR=70,5) és a
        // 105 dB-es Kaiser-sinc FIR visszaverődési padlója együtt ~ -90 dBFS körül mérhető;
        // konzervatív küszöb: -80.0 dBFS (a tényleges mért értéknél >10 dB tartalékkal szigorú).
        CHECK(stL.noise20_20kDbfs < -80.0 && stR.noise20_20kDbfs < -80.0,
              std::string(label) + " 20 Hz-20 kHz sávzaj >= -80 dBFS");

        // Tekerés tesztje több 4096-os DSF blokkon túli pozícióra: frame 25000 (DSD bájt 100 000 -> ~24.4 blokk)
        constexpr uint64_t kSeekFrame = 25000;
        CHECK(dec->seek(kSeekFrame), std::string(label) + " seek(25000) sikertelen");
        std::vector<float> seeked(1024 * kChannels);
        const size_t gotSeek = dec->read(seeked.data(), 1024);
        CHECK(gotSeek == 1024, std::string(label) + " seek utáni read hossza != 1024");
        double maxSeekDiff = 0.0;
        for (size_t i = 0; i < 1024 * kChannels; ++i) {
            maxSeekDiff = std::max<double>(maxSeekDiff, std::abs(seeked[i] - pcm[kSeekFrame * kChannels + i]));
        }
        std::cout << "[" << label << "] seek(25000) max eltérés = " << maxSeekDiff << "\n";
        CHECK(maxSeekDiff < 1e-6, std::string(label) + " seek utáni PCM eltér a folyamatos olvasástól");
    };

    verifyPcmDecoder(dsfPath, true, "DSF");
    verifyPcmDecoder(dffPath, false, "DFF");

    // 4. DST-tömörített DFF tesztelése (uncoded DSTCoded=0, DSTI-vel és DSTI nélkül, DSTC-vel,
    //    aritmetikai DSTCoded=1, tekerés, PCM + DoP bitazonosság, hibás keret -> csend, sebességmérés)
    {
        // 4a. Hiányos DST (FRTE nélküli) DFF továbbra is érthető hibát ad
        {
            std::string err;
            auto dec = player::openDecoder(dstDffPath.string(), &err, false);
            CHECK(dec == nullptr, "FRTE nélküli hibás DST DFF-et el kellett volna utasítani");
            CHECK(err.find("DST") != std::string::npos, "Hibás DST DFF hibaüzenet nem tartalmazza a 'DST' okot: " + err);
            std::cout << "[DST] hiányos DST elutasítási hibaüzenet: " << err << "\n";
        }

        // 4b. Szintetikus DST-s DFF (DSTCoded=0, 37 teljes keret @ 75 Hz -> 37 * 4704 = 174 048 bájt/csat)
        constexpr uint16_t kDstFrameRate = 75;
        constexpr size_t kFrameBytesPerCh = kDsdRate / (kDstFrameRate * 8u); // 4704
        constexpr size_t kNumDstFrames = kDsdBytesPerCh / kFrameBytesPerCh;  // 37
        constexpr size_t kDstRawPerCh = kNumDstFrames * kFrameBytesPerCh;    // 174048
        constexpr uint64_t kDstPcmFrames = (static_cast<uint64_t>(kDstRawPerCh) * 8ULL) / 32ULL;

        std::vector<std::vector<uint8_t>> uncodedFrames(kNumDstFrames);
        for (size_t f = 0; f < kNumDstFrames; ++f) {
            auto& pkt = uncodedFrames[f];
            pkt.resize(1 + kFrameBytesPerCh * kChannels);
            pkt[0] = 0x00u; // DSTCoded = 0, reserved 7 bit = 0
            for (size_t i = 0; i < kFrameBytesPerCh; ++i) {
                const size_t srcIdx = f * kFrameBytesPerCh + i;
                for (uint32_t c = 0; c < kChannels; ++c) {
                    pkt[1 + i * kChannels + c] = dsdChannels[c][srcIdx];
                }
            }
        }

        const fs::path dstUncodedDstiPath = tmpDir / "sinus_dst_uncoded_dsti.dff";
        const fs::path dstUncodedNoIdxPath = tmpDir / "sinus_dst_uncoded_noidx.dff";
        CHECK(writeDstDsdiffFile(dstUncodedDstiPath, kDsdRate, kChannels, kDstFrameRate, uncodedFrames, true, true),
              "DST uncoded (DSTI+DSTC) DFF írása sikertelen");
        CHECK(writeDstDsdiffFile(dstUncodedNoIdxPath, kDsdRate, kChannels, kDstFrameRate, uncodedFrames, false, true),
              "DST uncoded (DSTI nélkül) DFF írása sikertelen");

        // Referencia: a tömörítetlen DFF pontosan ugyanerre a 37 keretre (174 048 bájt/csat)
        std::vector<std::vector<uint8_t>> refCh(kChannels);
        for (uint32_t c = 0; c < kChannels; ++c) {
            refCh[c].assign(dsdChannels[c].begin(), dsdChannels[c].begin() + kDstRawPerCh);
        }
        const fs::path refDffPath = tmpDir / "sinus_ref_37fr.dff";
        CHECK(writeDsdiffFile(refDffPath, kDsdRate, kChannels, refCh, false), "Referencia DFF írása sikertelen");

        // Referencia PCM és DoP kiolvasása a tömörítetlen DFF-ből
        std::vector<float> refPcm(kDstPcmFrames * kChannels, 0.0f);
        {
            std::string err;
            auto dec = player::openDecoder(refDffPath.string(), &err, false);
            CHECK(dec != nullptr, "Referencia DFF openDecoder sikertelen: " + err);
            if (dec) {
                size_t got = 0;
                while (got < kDstPcmFrames) {
                    const size_t n = dec->read(refPcm.data() + got * kChannels,
                                               std::min<size_t>(4096, kDstPcmFrames - got));
                    if (n == 0) break;
                    got += n;
                }
                CHECK(got == kDstPcmFrames, "Referencia DFF olvasott hossza hibás");
            }
        }
        std::vector<uint8_t> refRaw(kDstRawPerCh * kChannels);
        {
            std::string err;
            auto raw = dsd::openDsdRawFile(refDffPath.string(), &err);
            CHECK(raw != nullptr, "Referencia DFF openDsdRawFile sikertelen");
            if (raw) CHECK(raw->read(refRaw.data(), kDstRawPerCh) == kDstRawPerCh, "Referencia DFF nyers olvasás hibás");
        }

        auto verifyDstFile = [&](const fs::path& dstPath, const char* label) {
            // Nyers DSD + DoP + seekByte ellenőrzés
            std::string err;
            auto raw = dsd::openDsdRawFile(dstPath.string(), &err);
            CHECK(raw != nullptr, std::string(label) + " openDsdRawFile sikertelen: " + err);
            if (raw) {
                CHECK(raw->info().isDst, std::string(label) + " info().isDst false");
                CHECK(raw->info().dopSampleRate == 176400, std::string(label) + " dopSampleRate != 176400");
                CHECK(raw->totalChannelBytes() == kDstRawPerCh, std::string(label) + " totalChannelBytes hibás");
                std::vector<uint8_t> gotRaw(kDstRawPerCh * kChannels);
                CHECK(raw->read(gotRaw.data(), kDstRawPerCh) == kDstRawPerCh, std::string(label) + " teljes nyers olvasás hibás");
                CHECK(gotRaw == refRaw, std::string(label) + " nyers DSD nem egyezik bitre a tömörítetlen DFF-fel");

                // DoP csomagolás bitazonosság (első 512 DoP keret)
                constexpr size_t kDopFrames = 512;
                std::vector<int32_t> dopDst(kDopFrames * kChannels), dopRef(kDopFrames * kChannels);
                dsd::packDopFrames(gotRaw.data(), kDopFrames, kChannels, 0, dopDst.data());
                dsd::packDopFrames(refRaw.data(), kDopFrames, kChannels, 0, dopRef.data());
                CHECK(dopDst == dopRef, std::string(label) + " DoP kimenet eltér a tömörítetlen DFF-től");

                // Tekerés kerethatáron átnyúló pozícióra (pl. 12. keret közepe -> átlép a 13. keretbe)
                const uint64_t seekOff = 12ULL * kFrameBytesPerCh + 3000ULL;
                const size_t seekLen = 3500u;
                CHECK(raw->seekByte(seekOff), std::string(label) + " seekByte sikertelen");
                std::vector<uint8_t> seekRaw(seekLen * kChannels);
                CHECK(raw->read(seekRaw.data(), seekLen) == seekLen, std::string(label) + " seekByte utáni read hibás");
                CHECK(std::memcmp(seekRaw.data(), refRaw.data() + seekOff * kChannels, seekLen * kChannels) == 0,
                      std::string(label) + " seekByte utáni nyers DSD eltér a referenciától");
            }

            // DSD -> PCM + seek ellenőrzés
            auto dec = player::openDecoder(dstPath.string(), &err, false);
            CHECK(dec != nullptr, std::string(label) + " openDecoder sikertelen: " + err);
            if (dec) {
                CHECK(dec->sampleRate() == kPcmRate, std::string(label) + " sampleRate != 88200");
                CHECK(dec->channels() == kChannels, std::string(label) + " channels != 2");
                CHECK(dec->totalFrames() == kDstPcmFrames, std::string(label) + " totalFrames hibás");

                std::vector<float> gotPcm(kDstPcmFrames * kChannels, 0.0f);
                size_t totalRead = 0;
                while (totalRead < kDstPcmFrames) {
                    const size_t n = dec->read(gotPcm.data() + totalRead * kChannels,
                                               std::min<size_t>(4096, kDstPcmFrames - totalRead));
                    if (n == 0) break;
                    totalRead += n;
                }
                CHECK(totalRead == kDstPcmFrames, std::string(label) + " PCM olvasott hossz hibás");
                double maxDiff = 0.0;
                for (size_t i = 0; i < gotPcm.size(); ++i) {
                    maxDiff = std::max<double>(maxDiff, std::abs(gotPcm[i] - refPcm[i]));
                }
                CHECK(maxDiff == 0.0, std::string(label) + " PCM kimenet eltér a tömörítetlen DFF-től");

                // PCM tekerés (frame 25000)
                constexpr uint64_t kSeekFrame = 25000;
                CHECK(dec->seek(kSeekFrame), std::string(label) + " PCM seek(25000) sikertelen");
                std::vector<float> seeked(1024 * kChannels);
                CHECK(dec->read(seeked.data(), 1024) == 1024, std::string(label) + " PCM seek utáni read hibás");
                double maxSeekDiff = 0.0;
                for (size_t i = 0; i < seeked.size(); ++i) {
                    maxSeekDiff = std::max<double>(maxSeekDiff, std::abs(seeked[i] - refPcm[kSeekFrame * kChannels + i]));
                }
                CHECK(maxSeekDiff < 1e-6, std::string(label) + " PCM seek utáni kimenet eltér a referenciától");
                std::cout << "[" << label << "] nyers DSD, DoP, PCM (maxDiff=" << maxDiff
                          << ") és tekerés (maxSeekDiff=" << maxSeekDiff << ") bitre egyezik.\n";
            }
        };

        verifyDstFile(dstUncodedDstiPath, "DST-uncoded-DSTI");
        verifyDstFile(dstUncodedNoIdxPath, "DST-uncoded-noDSTI");

        // 4c. Szintetikus DSTCoded=1 (aritmetikailag kódolt) keretek tesztje + sebességmérés
        {
            constexpr size_t kCodedFrames = 6;
            std::vector<std::vector<uint8_t>> codedFrames(kCodedFrames);
            for (size_t f = 0; f < kCodedFrames; ++f) {
                codedFrames[f] = encodeSyntheticDstFrame(refRaw.data() + f * kFrameBytesPerCh * kChannels,
                                                         kFrameBytesPerCh, kChannels);
            }
            const fs::path dstCodedPath = tmpDir / "sinus_dst_coded.dff";
            CHECK(writeDstDsdiffFile(dstCodedPath, kDsdRate, kChannels, kDstFrameRate, codedFrames, true, false),
                  "DSTCoded=1 DFF írása sikertelen");

            std::string err;
            auto raw = dsd::openDsdRawFile(dstCodedPath.string(), &err);
            CHECK(raw != nullptr, "DSTCoded=1 openDsdRawFile sikertelen: " + err);
            if (raw) {
                const size_t wantBytes = kCodedFrames * kFrameBytesPerCh;
                std::vector<uint8_t> decRaw(wantBytes * kChannels);
                CHECK(raw->read(decRaw.data(), wantBytes) == wantBytes, "DSTCoded=1 read hossza hibás");
                CHECK(std::memcmp(decRaw.data(), refRaw.data(), wantBytes * kChannels) == 0,
                      "DSTCoded=1 aritmetikai dekódolás nem egyezik bitre a bemenettel");
                std::cout << "[DST-arith] " << kCodedFrames << " db DSTCoded=1 keret bitre pontosan visszaállítva ("
                          << codedFrames[0].size() << " B / keret).\n";
            }

            // Valós idejű dekódolási sebesség mérése (DSD64 sztereó, 75 keret = 1 másodperc)
            AqDstDecoder* benchDec = aq_dst_decoder_create(kChannels, kDsdRate, kDstFrameRate);
            CHECK(benchDec != nullptr, "aq_dst_decoder_create benchmark sikertelen");
            if (benchDec) {
                std::vector<uint8_t> outFrame(kFrameBytesPerCh * kChannels);
                constexpr int kBenchIters = 75;
                const auto t0 = std::chrono::steady_clock::now();
                int okCnt = 0;
                for (int i = 0; i < kBenchIters; ++i) {
                    const auto& pkt = codedFrames[static_cast<size_t>(i) % kCodedFrames];
                    if (aq_dst_decode_frame(benchDec, pkt.data(), pkt.size(), outFrame.data(), outFrame.size()) == 0) {
                        ++okCnt;
                    }
                }
                const auto t1 = std::chrono::steady_clock::now();
                const double totalMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
                const double msPerFrame = totalMs / kBenchIters;
                CHECK(okCnt == kBenchIters, "Benchmark DST dekódolási hiba");
                std::cout << "[DST-bench] DSD64 sztereó DSTCoded=1: " << msPerFrame
                          << " ms / keret (keretidő: 13.33 ms @ 75 fps, 1s=" << totalMs << " ms)\n";
                aq_dst_decoder_destroy(benchDec);
            }
        }

        // 4d. Hibás / csonka DST-keret: csend (kDsdSilenceByte = 0xAA), nincs összeomlás vagy végtelen ciklus
        {
            std::vector<std::vector<uint8_t>> badFrames(3);
            badFrames[0] = uncodedFrames[0];                          // érvényes
            badFrames[1] = {0xFFu, 0x00u, 0x00u, 0x00u};              // csonka / hibás kódolt keret
            badFrames[2] = uncodedFrames[2];                          // érvényes
            const fs::path badDstPath = tmpDir / "corrupt_dst.dff";
            CHECK(writeDstDsdiffFile(badDstPath, kDsdRate, kChannels, kDstFrameRate, badFrames, false, false),
                  "Hibás DST DFF írása sikertelen");

            std::string err;
            auto raw = dsd::openDsdRawFile(badDstPath.string(), &err);
            CHECK(raw != nullptr, "Hibás keretű DST DFF megnyitása sikertelen: " + err);
            if (raw) {
                std::vector<uint8_t> got(3 * kFrameBytesPerCh * kChannels);
                CHECK(raw->read(got.data(), 3 * kFrameBytesPerCh) == 3 * kFrameBytesPerCh,
                      "Hibás keretű DST DFF olvasási hossza hibás");
                bool allSilence = true;
                for (size_t i = kFrameBytesPerCh * kChannels; i < 2 * kFrameBytesPerCh * kChannels; ++i) {
                    if (got[i] != dsd::kDsdSilenceByte) { allSilence = false; break; }
                }
                CHECK(allSilence, "Hibás DST-keret kimenete nem kDsdSilenceByte (0xAA)");
                CHECK(std::memcmp(got.data() + 2 * kFrameBytesPerCh * kChannels,
                                  refRaw.data() + 2 * kFrameBytesPerCh * kChannels,
                                  kFrameBytesPerCh * kChannels) == 0,
                      "A hibás keret utáni érvényes DST-keret nem dekódolódott helyesen");
                std::cout << "[DST-hiba] csonka keret 0xAA csenddel pótolva, következő keret sértetlen.\n";
            }
        }
    }

    // 5. Nyers DSD bájt olvasó + DoP 1.1 bitre pontos oda-vissza átalakítás és jelölőváltakozás
    {
        std::string err1, err2;
        auto rawDsf = dsd::openDsdRawFile(dsfPath.string(), &err1);
        auto rawDff = dsd::openDsdRawFile(dffPath.string(), &err2);
        CHECK(rawDsf != nullptr && rawDff != nullptr, "openDsdRawFile sikertelen");
        if (rawDsf && rawDff) {
            CHECK(rawDsf->info().dopSampleRate == 176400, "DoP mintafr != 176400");
            CHECK(rawDsf->totalChannelBytes() == kDsdBytesPerCh, "DSF nyers bájtszám hibás");
            CHECK(rawDff->totalChannelBytes() == kDsdBytesPerCh, "DFF nyers bájtszám hibás");

            // 1024 bájt/csatorna beolvasása (= 512 DoP keret @ 2 bájt/csatorna/keret)
            constexpr size_t kDopFrames = 512;
            constexpr size_t kRawBytes = kDopFrames * 2;
            std::vector<uint8_t> bufDsf(kRawBytes * kChannels), bufDff(kRawBytes * kChannels);
            CHECK(rawDsf->read(bufDsf.data(), kRawBytes) == kRawBytes, "rawDsf read hibás");
            CHECK(rawDff->read(bufDff.data(), kRawBytes) == kRawBytes, "rawDff read hibás");
            CHECK(bufDsf == bufDff, "DSF és DFF MSB-first nyers DSD bájtfolyama nem egyezik");

            std::vector<int32_t> dopOut(kDopFrames * kChannels);
            const uint8_t nextPhase = dsd::packDopFrames(bufDsf.data(), kDopFrames, kChannels, 0, dopOut.data());
            CHECK(nextPhase == (kDopFrames & 1u), "packDopFrames zárófázis hibás");

            std::vector<uint8_t> unpacked(kRawBytes * kChannels);
            for (size_t f = 0; f < kDopFrames; ++f) {
                const uint8_t expectedMarker = (f % 2 == 0) ? 0x05u : 0xFAu;
                for (uint32_t c = 0; c < kChannels; ++c) {
                    uint8_t m = 0, b0 = 0, b1 = 0;
                    dsd::unpackDopSample(dopOut[f * kChannels + c], m, b0, b1);
                    CHECK(m == expectedMarker, "DoP marker eltér a várt 0x05/0xFA váltakozástól");
                    unpacked[(f * kChannels + c) * 2u] = b0;
                    unpacked[(f * kChannels + c) * 2u + 1u] = b1;
                }
            }
            CHECK(unpacked == bufDsf, "DoP oda-vissza kicsomagolás nem bitpontos");
            std::cout << "[DoP] 512 keret (176400 Hz, 0x05/0xFA jelölőváltakozás, L/R azonos marker) bitre pontos.\n";
        }
    }

    // 6. Kísérleti SACD ISO teszt (saját szintetikus ISO-val; valódi SACD ISO-val nincs ellenőrizve):
    //    számlista + latin-1 szövegek, nyers DSD + DSTCoded=0 + DSTCoded=1 hang, számhatár,
    //    tekerés, MusicLibrary + cache + trackPath jogosultság, FilePlayer (PCM + DoP), hibás esetek.
    {
        constexpr size_t kFrameBytesPerCh = 4704u;
        constexpr size_t kNumTotalFrames = kDsdBytesPerCh / kFrameBytesPerCh; // 37
        constexpr size_t kT1Frames = 18u;
        constexpr size_t kT2Frames = kNumTotalFrames - kT1Frames;             // 19
        constexpr size_t kTotalRawPerCh = kNumTotalFrames * kFrameBytesPerCh; // 174048

        std::vector<uint8_t> refInterleaved(kTotalRawPerCh * kChannels);
        for (size_t i = 0; i < kTotalRawPerCh; ++i) {
            for (uint32_t c = 0; c < kChannels; ++c) {
                refInterleaved[i * kChannels + c] = dsdChannels[c][i];
            }
        }

        // Referencia PCM kiszámítása a két számra külön-külön (összehasonlításhoz)
        auto makeRefPcmForRange = [&](size_t startFrame, size_t numFrames) {
            std::vector<std::vector<uint8_t>> subCh(kChannels);
            const size_t byteStart = startFrame * kFrameBytesPerCh;
            const size_t byteLen = numFrames * kFrameBytesPerCh;
            for (uint32_t c = 0; c < kChannels; ++c) {
                subCh[c].assign(dsdChannels[c].begin() + static_cast<std::ptrdiff_t>(byteStart),
                                dsdChannels[c].begin() + static_cast<std::ptrdiff_t>(byteStart + byteLen));
            }
            const fs::path subDff = tmpDir / ("sacd_ref_" + std::to_string(startFrame) + ".dff");
            writeDsdiffFile(subDff, kDsdRate, kChannels, subCh, false);
            const uint64_t pcmLen = (static_cast<uint64_t>(byteLen) * 8ULL) / 32ULL;
            std::vector<float> pcm(pcmLen * kChannels, 0.0f);
            std::string err;
            auto dec = player::openDecoder(subDff.string(), &err, false);
            if (dec) {
                size_t got = 0;
                while (got < pcmLen) {
                    const size_t n = dec->read(pcm.data() + got * kChannels, std::min<size_t>(4096, pcmLen - got));
                    if (n == 0) break;
                    got += n;
                }
            }
            return pcm;
        };
        const auto refPcmT1 = makeRefPcmForRange(0, kT1Frames);
        const auto refPcmT2 = makeRefPcmForRange(kT1Frames, kT2Frames);

        auto buildTwoTrackSpec = [&](bool dstEncoded, bool dstArith) {
            SynthSacdDiscSpec sp;
            sp.hasStereo = true;
            sp.dstEncoded = dstEncoded;
            sp.charsetCode = 2; // ISO-8859-1
            sp.albumLatin1 = "\xC9jszakai Szimf\xF3nia"; // Éjszakai Szimfónia
            sp.artistLatin1 = "B\xE1rdos \xC1""d\xE1m";  // Bárdos Ádám
            sp.year = 2024;
            const size_t n1 = dstArith ? 3u : kT1Frames;
            const size_t n2 = dstArith ? 3u : kT2Frames;
            SynthSacdTrackSpec t1, t2;
            t1.titleLatin1 = "Nyit\xE1ny - 1. t\xE9tel"; // Nyitány - 1. tétel
            t1.artistLatin1 = "Kov\xE1""cs \xC9va";      // Kovács Éva
            t2.titleLatin1 = "Fin\xE1l\xE9 - 2. t\xE9tel"; // Finálé - 2. tétel
            t2.artistLatin1 = "B\xE1rdos \xC1""d\xE1m";
            auto makeFr = [&](size_t fIdx) {
                const uint8_t* ptr = refInterleaved.data() + fIdx * kFrameBytesPerCh * kChannels;
                if (!dstEncoded) {
                    return std::vector<uint8_t>(ptr, ptr + kFrameBytesPerCh * kChannels);
                }
                if (dstArith) {
                    return encodeSyntheticDstFrame(ptr, kFrameBytesPerCh, kChannels);
                }
                std::vector<uint8_t> pkt(1 + kFrameBytesPerCh * kChannels);
                pkt[0] = 0x00u; // DSTCoded = 0
                std::memcpy(pkt.data() + 1, ptr, kFrameBytesPerCh * kChannels);
                return pkt;
            };
            for (size_t f = 0; f < n1; ++f) t1.frames.push_back(makeFr(f));
            for (size_t f = 0; f < n2; ++f) t2.frames.push_back(makeFr(n1 + f));
            sp.tracks.push_back(std::move(t1));
            sp.tracks.push_back(std::move(t2));
            return sp;
        };

        const fs::path sacdRawIso = tmpDir / "sacd_raw_stereo.iso";
        const fs::path sacdDstUncodedIso = tmpDir / "sacd_dst_uncoded.iso";
        const fs::path sacdDstArithIso = tmpDir / "sacd_dst_arith.iso";
        CHECK(writeSyntheticSacdIso(sacdRawIso, buildTwoTrackSpec(false, false)), "Szintetikus nyers SACD ISO írása sikertelen");
        CHECK(writeSyntheticSacdIso(sacdDstUncodedIso, buildTwoTrackSpec(true, false)), "Szintetikus DST uncoded SACD ISO írása sikertelen");
        CHECK(writeSyntheticSacdIso(sacdDstArithIso, buildTwoTrackSpec(true, true)), "Szintetikus DST aritmetikai SACD ISO írása sikertelen");

        // Virtuális útvonal-felismerő határesetei
        {
            std::string isoOut;
            uint32_t trkOut = 0;
            CHECK(player::splitVirtualPath(sacdRawIso.string() + "#1", isoOut, trkOut) && isoOut == sacdRawIso.string() && trkOut == 1,
                  "splitVirtualPath érvényes #1 sikertelen");
            CHECK(!player::splitVirtualPath(sacdRawIso.string() + "#0", isoOut, trkOut), "splitVirtualPath #0-t elfogadta");
            CHECK(!player::splitVirtualPath(sacdRawIso.string() + "#abc", isoOut, trkOut), "splitVirtualPath #abc-t elfogadta");
            CHECK(!player::splitVirtualPath((tmpDir / "nem_letezo.iso").string() + "#1", isoOut, trkOut),
                  "splitVirtualPath nem létező ISO-t elfogadta");
            CHECK(!player::splitVirtualPath(dffPath.string() + "#1", isoOut, trkOut), "splitVirtualPath .dff#1-et elfogadta");
        }

        // 6a–6d. Hang (nyers DSD, DSTCoded=0), számhatár (0 kimaradt / ismételt keret), DoP, PCM és tekerés (közép + vég)
        auto verifySacdTwoTrackIso = [&](const fs::path& isoPath, const char* label) {
            const std::string v1 = isoPath.string() + "#1";
            const std::string v2 = isoPath.string() + "#2";

            // Nyers DSD + számhatár összevetése a 37 keretes teljes referenciával
            std::string e1, e2;
            auto raw1 = dsd::openDsdRawFile(v1, &e1);
            auto raw2 = dsd::openDsdRawFile(v2, &e2);
            CHECK(raw1 != nullptr && raw2 != nullptr, std::string(label) + " openDsdRawFile sikertelen: " + e1 + " / " + e2);
            if (raw1 && raw2) {
                CHECK(raw1->totalChannelBytes() == kT1Frames * kFrameBytesPerCh, std::string(label) + " 1. szám bájthossza hibás");
                CHECK(raw2->totalChannelBytes() == kT2Frames * kFrameBytesPerCh, std::string(label) + " 2. szám bájthossza hibás");

                std::vector<uint8_t> combined(kTotalRawPerCh * kChannels);
                const size_t g1 = raw1->read(combined.data(), kT1Frames * kFrameBytesPerCh);
                const size_t g2 = raw2->read(combined.data() + kT1Frames * kFrameBytesPerCh * kChannels,
                                             kT2Frames * kFrameBytesPerCh);
                CHECK(g1 == kT1Frames * kFrameBytesPerCh && g2 == kT2Frames * kFrameBytesPerCh,
                      std::string(label) + " olvasott bájthossz hibás");
                CHECK(combined == refInterleaved,
                      std::string(label) + " a két szám összefűzött nyers DSD kimenete nem egyezik bitre (számhatár/adat hiba)");

                // DoP csomagolás az 1. szám elején
                constexpr size_t kDopN = 256;
                std::vector<int32_t> dopIso(kDopN * kChannels), dopRef(kDopN * kChannels);
                dsd::packDopFrames(combined.data(), kDopN, kChannels, 0, dopIso.data());
                dsd::packDopFrames(refInterleaved.data(), kDopN, kChannels, 0, dopRef.data());
                CHECK(dopIso == dopRef, std::string(label) + " DoP kimenet eltér a referenciától");

                // Tekerés a 2. szám közepére és végére (seekByte)
                const uint64_t midOff = 9ULL * kFrameBytesPerCh + 1234ULL;
                const size_t midLen = 4000u;
                CHECK(raw2->seekByte(midOff), std::string(label) + " raw2 seekByte(közép) sikertelen");
                std::vector<uint8_t> midBuf(midLen * kChannels);
                CHECK(raw2->read(midBuf.data(), midLen) == midLen, std::string(label) + " raw2 mid read hibás");
                const size_t absMid = (kT1Frames * kFrameBytesPerCh + midOff) * kChannels;
                CHECK(std::memcmp(midBuf.data(), refInterleaved.data() + absMid, midLen * kChannels) == 0,
                      std::string(label) + " raw2 seekByte(közép) eltér a referenciától");

                const uint64_t endOff = (kT2Frames - 1ULL) * kFrameBytesPerCh + 2000ULL;
                const size_t endLen = kFrameBytesPerCh - 2000u;
                CHECK(raw2->seekByte(endOff), std::string(label) + " raw2 seekByte(vég) sikertelen");
                std::vector<uint8_t> endBuf(endLen * kChannels);
                CHECK(raw2->read(endBuf.data(), endLen) == endLen, std::string(label) + " raw2 end read hibás");
                const size_t absEnd = (kT1Frames * kFrameBytesPerCh + endOff) * kChannels;
                CHECK(std::memcmp(endBuf.data(), refInterleaved.data() + absEnd, endLen * kChannels) == 0,
                      std::string(label) + " raw2 seekByte(vég) eltér a referenciától");
            }

            // DSD -> PCM + latin-1 címkék + PCM tekerés (közép + vég)
            auto checkPcmTrack = [&](const std::string& vpath, const std::vector<float>& expectedPcm,
                                     const char* wantTitle, const char* wantArtist, int wantTrack) {
                std::string err;
                auto dec = player::openDecoder(vpath, &err, false);
                CHECK(dec != nullptr, std::string(label) + " openDecoder sikertelen: " + err);
                if (!dec) return;
                CHECK(dec->sampleRate() == kPcmRate && dec->channels() == kChannels && dec->dsdSampleRate() == kDsdRate,
                      std::string(label) + " dekóder paraméterek hibásak");
                CHECK(dec->tags().title == wantTitle, std::string(label) + " cím hibás: " + dec->tags().title);
                CHECK(dec->tags().artist == wantArtist, std::string(label) + " előadó hibás: " + dec->tags().artist);
                CHECK(dec->tags().album == "Éjszakai Szimfónia", std::string(label) + " album hibás: " + dec->tags().album);
                CHECK(dec->tags().track == wantTrack && dec->tags().year == 2024 && dec->tags().genre == "Classical",
                      std::string(label) + " track/year/genre címke hibás");

                const uint64_t nFrames = dec->totalFrames();
                CHECK(nFrames * kChannels == expectedPcm.size(), std::string(label) + " PCM totalFrames eltér");
                std::vector<float> pcm(nFrames * kChannels, 0.0f);
                size_t got = 0;
                while (got < nFrames) {
                    const size_t n = dec->read(pcm.data() + got * kChannels, std::min<size_t>(4096, nFrames - got));
                    if (n == 0) break;
                    got += n;
                }
                CHECK(got == nFrames, std::string(label) + " PCM olvasott hossz hibás");
                double maxDiff = 0.0;
                for (size_t i = 0; i < pcm.size(); ++i) maxDiff = std::max<double>(maxDiff, std::abs(pcm[i] - expectedPcm[i]));
                CHECK(maxDiff == 0.0, std::string(label) + " PCM kimenet eltér a referenciától");

                // PCM tekerés a közepére és a végére
                const uint64_t midF = nFrames / 2;
                CHECK(dec->seek(midF), std::string(label) + " PCM seek(közép) sikertelen");
                std::vector<float> sMid(512 * kChannels);
                CHECK(dec->read(sMid.data(), 512) == 512, std::string(label) + " PCM seek(közép) read hibás");
                double dMid = 0.0;
                for (size_t i = 0; i < sMid.size(); ++i) dMid = std::max<double>(dMid, std::abs(sMid[i] - expectedPcm[midF * kChannels + i]));
                CHECK(dMid < 1e-6, std::string(label) + " PCM seek(közép) eltér");

                const uint64_t endF = nFrames - 256;
                CHECK(dec->seek(endF), std::string(label) + " PCM seek(vég) sikertelen");
                std::vector<float> sEnd(256 * kChannels);
                CHECK(dec->read(sEnd.data(), 256) == 256, std::string(label) + " PCM seek(vég) read hibás");
                double dEnd = 0.0;
                for (size_t i = 0; i < sEnd.size(); ++i) dEnd = std::max<double>(dEnd, std::abs(sEnd[i] - expectedPcm[endF * kChannels + i]));
                CHECK(dEnd < 1e-6, std::string(label) + " PCM seek(vég) eltér");
            };
            checkPcmTrack(v1, refPcmT1, "Nyitány - 1. tétel", "Kovács Éva", 1);
            checkPcmTrack(v2, refPcmT2, "Finálé - 2. tétel", "Bárdos Ádám", 2);
            std::cout << "[" << label << "] 2 szám, számhatár, latin-1 szövegek, nyers DSD, DoP, PCM és tekerés (közép/vég) rendben.\n";
        };

        verifySacdTwoTrackIso(sacdRawIso, "SACD-ISO-nyersDSD");
        verifySacdTwoTrackIso(sacdDstUncodedIso, "SACD-ISO-DST-uncoded");

        // 6e. DSTCoded=1 aritmetikai SACD ISO (3 + 3 keret)
        {
            std::string e1, e2;
            auto r1 = dsd::openDsdRawFile(sacdDstArithIso.string() + "#1", &e1);
            auto r2 = dsd::openDsdRawFile(sacdDstArithIso.string() + "#2", &e2);
            CHECK(r1 != nullptr && r2 != nullptr, "SACD-ISO-DST-arith openDsdRawFile sikertelen");
            if (r1 && r2) {
                std::vector<uint8_t> got(6u * kFrameBytesPerCh * kChannels);
                CHECK(r1->read(got.data(), 3u * kFrameBytesPerCh) == 3u * kFrameBytesPerCh, "DST-arith ISO #1 read hibás");
                CHECK(r2->read(got.data() + 3u * kFrameBytesPerCh * kChannels, 3u * kFrameBytesPerCh) == 3u * kFrameBytesPerCh,
                      "DST-arith ISO #2 read hibás");
                CHECK(std::memcmp(got.data(), refInterleaved.data(), got.size()) == 0,
                      "SACD-ISO-DST-arith kimenet eltér a referenciától");
                std::cout << "[SACD-ISO-DST-arith] 2x3 szintetikus DSTCoded=1 keret bitre egyezik.\n";
            }
        }

        // 6f. Nem latin karakterkészlet fallback + hibás esetek (csonka ISO, adat-ISO, csak többcsatornás ISO, hibás szektor)
        {
            auto nonLatinSpec = buildTwoTrackSpec(false, false);
            nonLatinSpec.charsetCode = 3; // RIS-506 (Shift-JIS): NINCS MEGVALÓSÍTVA -> fallback
            const fs::path jisIso = tmpDir / "NemLatinAlbum.iso";
            CHECK(writeSyntheticSacdIso(jisIso, nonLatinSpec), "Nem-latin teszt ISO írása sikertelen");
            sacd::SacdDiscInfo di{};
            std::string err;
            CHECK(sacd::probeSacdIso(jisIso.string(), di, err) == sacd::ProbeStatus::Ok, "Nem-latin ISO probe sikertelen");
            CHECK(di.albumTitle == "NemLatinAlbum" && di.tracks.size() == 2 &&
                  di.tracks[0].title == "1. szám" && di.tracks[1].title == "2. szám",
                  "Nem-latin fallback cím/album hibás");

            // Hibás hangszektor közepén: csend (0xAA), nincs összeomlás vagy végtelen ciklus
            auto badSecSpec = buildTwoTrackSpec(true, false);
            badSecSpec.corruptAudioSectorRel = 10;
            const fs::path badSecIso = tmpDir / "sacd_corrupt_sector.iso";
            CHECK(writeSyntheticSacdIso(badSecIso, badSecSpec), "Hibás szektorú ISO írása sikertelen");
            auto badRaw = dsd::openDsdRawFile(badSecIso.string() + "#1", &err);
            CHECK(badRaw != nullptr, "Hibás szektorú ISO megnyitása sikertelen");
            if (badRaw) {
                std::vector<uint8_t> buf(kT1Frames * kFrameBytesPerCh * kChannels);
                CHECK(badRaw->read(buf.data(), kT1Frames * kFrameBytesPerCh) == kT1Frames * kFrameBytesPerCh,
                      "Hibás szektorú ISO olvasás hossza hibás");
                bool foundSilenceFrame = false;
                for (size_t f = 0; f < kT1Frames; ++f) {
                    bool allAA = true;
                    for (size_t b = 0; b < kFrameBytesPerCh * kChannels; ++b) {
                        if (buf[f * kFrameBytesPerCh * kChannels + b] != dsd::kDsdSilenceByte) { allAA = false; break; }
                    }
                    if (allAA) { foundSilenceFrame = true; break; }
                }
                CHECK(foundSilenceFrame, "Hibás hangszektor nem 0xAA csendkeretet adott");
            }
        }

        // 6g. Zenetár (MusicLibrary), gyorsítótár, hibás ISO-k kihagyása, trackPath biztonság + FilePlayer (PCM + DoP)
        {
            const fs::path libDir = tmpDir / "sacd_lib_root";
            const fs::path outsideDir = tmpDir / "sacd_outside";
            fs::create_directories(libDir);
            fs::create_directories(outsideDir);

            const fs::path libIso = libDir / "Album.iso";
            const fs::path outIso = outsideDir / "Titkos.iso";
            CHECK(writeSyntheticSacdIso(libIso, buildTwoTrackSpec(true, false)), "libIso írása sikertelen");
            CHECK(writeSyntheticSacdIso(outIso, buildTwoTrackSpec(false, false)), "outIso írása sikertelen");

            // Csak többcsatornás ISO -> kihagyás
            SynthSacdDiscSpec mchSpec;
            mchSpec.hasStereo = false;
            mchSpec.hasMultiChannel = true;
            CHECK(writeSyntheticSacdIso(libDir / "only_mch.iso", mchSpec), "only_mch.iso írása sikertelen");

            // Adat-ISO (nem SACD) -> kihagyás
            {
                std::ofstream f(libDir / "data_cd.iso", std::ios::binary);
                std::vector<uint8_t> zeros(520u * 2048u, 0x20u);
                f.write(reinterpret_cast<const char*>(zeros.data()), static_cast<std::streamsize>(zeros.size()));
            }
            // Csonka ISO -> kihagyás
            {
                std::ofstream f(libDir / "truncated.iso", std::ios::binary);
                const char* junk = "SACDMTOC_BROKEN";
                f.write(junk, 15);
            }

            std::string savedCache;
            library::MusicLibrary lib;
            lib.setScanStartDelay(std::chrono::milliseconds(0));
            lib.setCacheStorage([&]() { return savedCache; }, [&](const std::string& doc) { savedCache = doc; });
            lib.setRoots({libDir.string()});
            CHECK(lib.waitIdle(10000), "MusicLibrary első bejárás időtúllépés");

            const auto snap1 = lib.snapshot();
            CHECK(snap1->tracks.size() == 2, "MusicLibrary SACD ISO tracks.size() != 2 (kapott: " + std::to_string(snap1->tracks.size()) + ")");
            CHECK(snap1->skipped == 3, "MusicLibrary hibás/mch ISO skipped != 3 (kapott: " + std::to_string(snap1->skipped) + ")");
            if (snap1->tracks.size() == 2) {
                const std::string id1 = snap1->tracks[0].id;
                const std::string id2 = snap1->tracks[1].id;
                CHECK(snap1->tracks[0].file == "Album.iso" && snap1->tracks[1].file == "Album.iso", "ISO track.file != Album.iso");
                CHECK(snap1->tracks[0].track == 1 && snap1->tracks[1].track == 2, "ISO track sorszámok hibásak");
                CHECK(snap1->tracks[0].title == "Nyitány - 1. tétel" && snap1->tracks[1].title == "Finálé - 2. tétel",
                      "MusicLibrary SACD track címek hibásak");

                std::string resolved;
                CHECK(lib.trackPath(id1, resolved) && resolved == fs::weakly_canonical(libIso).string() + "#1",
                      "trackPath(id1) hibás");

                // Újrabejárás: stabil ID-k (gyorsítótárból is)
                lib.rescan();
                CHECK(lib.waitIdle(10000), "MusicLibrary rescan időtúllépés");
                const auto snap2 = lib.snapshot();
                CHECK(snap2->tracks.size() == 2 && snap2->tracks[0].id == id1 && snap2->tracks[1].id == id2,
                      "Újrabejárás után megváltoztak a virtuális SACD ID-k");

                // Új példány gyorsítótár betöltésével (mind a 2 szám visszajön a cache-ből!)
                CHECK(!savedCache.empty(), "MusicLibrary nem mentett gyorsítótárat");
                library::MusicLibrary libCached;
                libCached.setScanStartDelay(std::chrono::milliseconds(5000));
                libCached.setCacheStorage([&]() { return savedCache; }, nullptr);
                libCached.setRoots({libDir.string()});
                const auto snapC = libCached.snapshot();
                CHECK(snapC->tracks.size() == 2 && snapC->tracks[0].id == id1 && snapC->tracks[1].id == id2 &&
                      snapC->tracks[0].file == "Album.iso",
                      "Gyorsítótárból nem mind a 2 SACD szám tért vissza");

                // trackPath biztonsági ellenőrzés: mappán kívüli ISO-ra (manipulált cache) false!
                auto fakeIdx = std::make_shared<library::Index>(*snapC);
                library::Track evil = fakeIdx->tracks[0];
                evil.path = outIso.string() + "#1";
                evil.id = "t_evil_outside_iso";
                fakeIdx->tracks.push_back(evil);
                const std::string evilCache = library::serializeCache(*fakeIdx, {libDir.string()});
                library::MusicLibrary libEvil;
                libEvil.setScanStartDelay(std::chrono::milliseconds(5000));
                libEvil.setCacheStorage([&]() { return evilCache; }, nullptr);
                libEvil.setRoots({libDir.string()});
                const auto snapE = libEvil.snapshot();
                std::string evilId;
                for (const auto& tr : snapE->tracks) {
                    if (tr.path == outIso.string() + "#1") evilId = tr.id;
                }
                std::string evilResolved;
                CHECK(!evilId.empty() && !libEvil.trackPath(evilId, evilResolved),
                      "trackPath engedett egy gyökérmappán kívüli SACD ISO-t!");
            }

            // Valódi FilePlayer próba néma kimenettel: PCM + DoP + tekerés + számváltás
            auto outPtr = std::make_unique<SilentTestOutput>();
            SilentTestOutput* rawOut = outPtr.get();
            player::FilePlayer fp(std::move(outPtr));
            fp.setPreload(true); // Az előre másolás nem akad el virtuális ISO útvonalon, és az okot is megmondja

            // PCM mód
            std::string fpErr;
            CHECK(fp.open(libIso.string() + "#1", &fpErr), "FilePlayer PCM open(ISO#1) sikertelen: " + fpErr);
            fp.play();
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            std::vector<float> pcmPull(512 * 2, 0.0f);
            rawOut->pullPcm(pcmPull.data(), 512);
            const auto mi1 = fp.info();
            CHECK(mi1.available && mi1.playing && mi1.fmtDsd == kDsdRate && mi1.title == "Nyitány - 1. tétel",
                  "FilePlayer PCM info hibás SACD ISO#1-re");
            CHECK(fp.preloadJson() == "{\"state\":\"skipped\",\"reason\":\"sacd\",\"pct\":0,\"mb\":0.0}",
                  "status.preload hibás SACD ISO-nál: " + fp.preloadJson());
            fp.seek(0.1);
            CHECK(fp.open(libIso.string() + "#2", &fpErr), "FilePlayer számváltás ISO#2 sikertelen: " + fpErr);
            CHECK(fp.info().title == "Finálé - 2. tétel", "FilePlayer számváltás után cím hibás");

            // DoP mód
            fp.setDsdDop(true);
            CHECK(fp.isDopActive() && rawOut->isDop() && rawOut->openedRate() == 176400u,
                  "FilePlayer DoP mód nem aktiválódott SACD ISO-ra");
            fp.play();
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            std::vector<int32_t> dopPull(256 * 2, 0);
            rawOut->pullDop(dopPull.data(), 256);
            bool markersOk = true;
            for (size_t i = 0; i < 256; ++i) {
                const uint8_t mL = static_cast<uint8_t>((static_cast<uint32_t>(dopPull[2 * i]) >> 16) & 0xFFu);
                const uint8_t mR = static_cast<uint8_t>((static_cast<uint32_t>(dopPull[2 * i + 1]) >> 16) & 0xFFu);
                if (mL != mR || (mL != 0x05u && mL != 0xFAu)) { markersOk = false; break; }
            }
            CHECK(markersOk, "FilePlayer DoP render markerei hibásak SACD ISO-nál");
            fp.seek(0.1);
            fp.stop();
            std::cout << "[SACD-ISO-Lib+Player] MusicLibrary (2 szám, 3 kihagyva), cache, trackPath biztonság és FilePlayer (PCM + DoP + tekerés + számváltás) rendben.\n";
        }
    }

    // Ideiglenes tesztfájlok takarítása
    std::error_code ec;
    fs::remove_all(tmpDir, ec);

    if (gFail == 0) {
        std::cout << "=== TEST_DSD SIKERES (0 HIBA) ===\n";
        return 0;
    }
    std::cerr << "=== TEST_DSD SIKERTELEN (" << gFail << " HIBA) ===\n";
    return 1;
}
