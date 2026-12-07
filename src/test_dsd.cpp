/**
 * @file test_dsd.cpp
 * @brief DSD (.dsf / .dff) fejléc-értelmező, Kaiser-FIR átalakító, ID3v2 címke, tekerés,
 *        DST-dekóder (uncoded + aritmetikai + DSTI + hibás keret) és DoP 1.1 csomagoló/kibontó teszt.
 */
#include "audio_decoder.hpp"
#include "dsd.hpp"
#include "dst_decoder.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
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

    const fs::path tmpDir = fs::temp_directory_path() / "aqulify_dsd_test";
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
