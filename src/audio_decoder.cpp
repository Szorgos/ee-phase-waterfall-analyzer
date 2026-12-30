/**
 * @file audio_decoder.cpp
 * @brief A beépített lejátszó dekóderei (FLAC, WAV, MP3, Ogg Vorbis) és a címkék (Vorbis-megjegyzés, ID3v2, FLAC
 *        PICTURE) feldolgozása. A könyvtárak megvalósítását a src/decoders_impl.c fordítja.
 */
#include "audio_decoder.hpp"
#include "ape_frames.hpp"
#include "audio_types.hpp"
#include "cue_sheet.hpp"
#include "dsd.hpp"
#include "flac_stream.hpp"
#include "gap_fader.hpp"
#include "lyrics.hpp"
#include "mpeg_stream.hpp"
#include "sacd_iso.hpp"
#include "xaac_frames.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <filesystem>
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

#include "dr_wav.h"
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#include "alac/ALACDecoder.h"
#include "alac/ALACBitUtilities.h"
#include "neaacdec.h"
#include "opusfile.h"
#include "wavpack.h"
#include "wavpack_segment.h"
#include "dst_decoder.h"

namespace ee_analyzer::player {

namespace {

constexpr size_t kMaxArtBytes = 8u << 20;   // ennél nagyobb borítót nem tartunk meg

#ifdef _WIN32
/** UTF-8 útvonal Windows-os széles karakteres alakja (a char* fájlmegnyitás az ékezetes nevet nem kezeli). */
std::wstring widePath(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize(static_cast<size_t>(n - 1));
    return w;
}
#endif

std::string lowerExt(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    const size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1]); }
uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
uint64_t be64(const uint8_t* p) { return (static_cast<uint64_t>(be32(p)) << 32) | be32(p + 4); }
uint32_t synchsafe(const uint8_t* p) { return (uint32_t(p[0] & 0x7f) << 21) | (uint32_t(p[1] & 0x7f) << 14) | (uint32_t(p[2] & 0x7f) << 7) | (p[3] & 0x7f); }

bool fileSeek64(FILE* f, uint64_t off, int whence) {
#ifdef _WIN32
    return _fseeki64(f, static_cast<__int64>(off), whence) == 0;
#else
    return fseeko(f, static_cast<off_t>(off), whence) == 0;
#endif
}

uint64_t fileTell64(FILE* f) {
#ifdef _WIN32
    const __int64 p = _ftelli64(f);
#else
    const off_t p = ftello(f);
#endif
    return p > 0 ? static_cast<uint64_t>(p) : 0;
}

FILE* openBinaryFile(const std::string& path) {
#ifdef _WIN32
    return _wfopen(widePath(path).c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

/** Olvasóhely a saját tárolókezelőknek (MP4, AAC, DSD): a fájlban, vagy ha a hívó adott, a bájtforrásban (track_memory.hpp). */
class InFile {
public:
    InFile() = default;
    ~InFile() { close(); }
    InFile(const InFile&) = delete;
    InFile& operator=(const InFile&) = delete;
    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        close();
        if (src) cur_ = ByteCursor(std::move(src));
        else f_ = openBinaryFile(path);
        return static_cast<bool>(*this);
    }
    void close() {
        if (f_) std::fclose(f_);
        f_ = nullptr;
        cur_ = ByteCursor();
    }
    explicit operator bool() const { return f_ || cur_; }
    size_t read(void* dst, size_t n) { return f_ ? std::fread(dst, 1, n, f_) : cur_ ? cur_.read(dst, n) : 0; }
    bool seek(uint64_t off, int whence) { return f_ ? fileSeek64(f_, off, whence) : cur_ && cur_.seek(static_cast<int64_t>(off), whence); }
    uint64_t tell() const { return f_ ? fileTell64(f_) : cur_.tell(); }

private:
    FILE* f_ = nullptr;
    ByteCursor cur_;
};

// A külső dekóderek visszahívásai egy ByteCursor fölött (a dr_libs három könyvtárának eltérő típusaival)
template <class Origin, int Set, int Cur>
struct DrIo {
    static size_t read(void* u, void* dst, size_t n) { return static_cast<ByteCursor*>(u)->read(dst, n); }
    static bool seekAt(void* u, int off, Origin o) {
        return static_cast<ByteCursor*>(u)->seek(off, static_cast<int>(o) == Set ? SEEK_SET : static_cast<int>(o) == Cur ? SEEK_CUR : SEEK_END);
    }
};

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/** Érvényes UTF-8-e, és van-e benne nem ASCII karakter (a „Latin-1”-nek jelölt, de UTF-8 címkék felismeréséhez). */
bool looksUtf8(const uint8_t* p, size_t n) {
    bool multi = false;
    for (size_t i = 0; i < n && p[i];) {
        const uint8_t c = p[i];
        size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (len == 0 || i + len > n) return false;
        for (size_t k = 1; k < len; ++k)
            if ((p[i + k] & 0xC0) != 0x80) return false;
        multi |= len > 1;
        i += len;
    }
    return multi;
}

/**
 * ID3 szöveg (kódolás: 0 Latin-1, 1 UTF-16 BOM-mal, 2 UTF-16BE, 3 UTF-8) UTF-8-ra, az első NUL-ig. Sok program
 * (pl. a libsndfile / LAME) UTF-8 bájtokat ír a Latin-1-nek jelölt mezőbe: ha a bájtok érvényes UTF-8-at adnak, úgy
 * olvassuk (valódi Latin-1 ékezetes szövegnél ez gyakorlatilag nem fordul elő).
 * trim = false: a záró szóközök megmaradnak (a SYLT szótagjainál a szóköz a szavak határa). Dalszöveghez: id3Lyrics.
 */
std::string id3Text(uint8_t enc, const uint8_t* p, size_t n, bool trim = true) {
    std::string out;
    if (enc == 0 && !looksUtf8(p, n)) {
        for (size_t i = 0; i < n && p[i]; ++i) appendUtf8(out, p[i]);
    } else if (enc == 0 || enc == 3) {
        size_t len = 0;
        while (len < n && p[len]) ++len;
        out.assign(reinterpret_cast<const char*>(p), len);
    } else if (enc == 1 || enc == 2) {
        bool bigEndian = enc == 2;
        size_t i = 0;
        if (enc == 1 && n >= 2) {
            if (p[0] == 0xFE && p[1] == 0xFF) { bigEndian = true; i = 2; }
            else if (p[0] == 0xFF && p[1] == 0xFE) { bigEndian = false; i = 2; }
        }
        for (; i + 1 < n; i += 2) {
            uint32_t u = bigEndian ? (uint32_t(p[i]) << 8 | p[i + 1]) : (uint32_t(p[i + 1]) << 8 | p[i]);
            if (u == 0) break;
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < n) {     // pótlólagos pár (pl. emoji)
                const uint32_t lo = bigEndian ? (uint32_t(p[i + 2]) << 8 | p[i + 3]) : (uint32_t(p[i + 3]) << 8 | p[i + 2]);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
            }
            if (u >= 0xD800 && u < 0xE000) u = 0xFFFD;            // pár nélküli fél: UTF-8-ban nem írható le
            appendUtf8(out, u);
        }
    }
    while (trim && !out.empty() && (out.back() == ' ')) out.pop_back();
    return out;
}

/** A NUL-lal lezárt mező hossza a kódolás szerint (UTF-16-nál két nulla bájt, páros helyen), a lezáróval együtt. */
size_t id3FieldLen(uint8_t enc, const uint8_t* p, size_t n) {
    if (enc == 1 || enc == 2) {
        for (size_t i = 0; i + 1 < n; i += 2)
            if (p[i] == 0 && p[i + 1] == 0) return i + 2;
        return n;
    }
    for (size_t i = 0; i < n; ++i)
        if (p[i] == 0) return i + 1;
    return n;
}

/**
 * Dalszöveg ID3 mezőből. A „Latin-1” jelölésű (0) bájtok nyersen mennek tovább: a kódlapot (UTF-8, Windows-1250 vagy 1252)
 * a lyrics::toUtf8 dönti el az egész szövegből, mert sok magyar fájlban ez a jelölés valójában Windows-1250-et takar.
 */
std::string id3Lyrics(uint8_t enc, const uint8_t* p, size_t n) {
    if (enc != 0) return id3Text(enc, p, n, false);
    size_t len = 0;
    while (len < n && p[len]) ++len;
    return std::string(reinterpret_cast<const char*>(p), len);
}

/** Szövegcímke megtartása: az első; ha az időzítés nélküli, és a későbbi időzített, a későbbi. */
void offerLyrics(std::string& kept, std::string text) {
    if (text.empty() || text.size() > lyrics::kMaxBytes) return;
    if (kept.empty() || (!lyrics::isTimed(kept) && lyrics::isTimed(text))) kept = std::move(text);
}

/**
 * ID3 SYLT (időzített szöveg) LRC-formára: kódolás, nyelv (3), időformátum, tartalomtípus, leírás, majd (szöveg, idő)
 * párok. Ha a szövegekben sortörés van, a párok szótagok, és a sortörés kezdi az új sort; különben minden pár egy sor.
 * Csak az ezredmásodperces időformátumot (2) és a szöveg jellegű tartalmat (0, 1, 2) olvassuk.
 */
std::string syltToLrc(const uint8_t* f, size_t fn) {
    if (fn < 7 || f[4] != 2 || f[5] > 2) return {};
    const uint8_t enc = f[0];
    size_t q = 6;
    q += id3FieldLen(enc, f + q, fn - q);
    struct Piece { uint32_t ms; std::string text; };
    std::vector<Piece> pieces;
    bool breaks = false;
    while (q < fn) {
        const size_t len = id3FieldLen(enc, f + q, fn - q);
        if (q + len + 4 > fn) break;
        std::string text = id3Lyrics(enc, f + q, len);
        for (char& c : text) if (c == '\r') c = '\n';
        breaks |= text.find('\n') != std::string::npos;
        pieces.push_back({ be32(f + q + len), std::move(text) });
        q += len + 4;
        if (pieces.size() > 100000) break;
    }
    std::string out;
    auto stamp = [&](uint32_t ms) {
        char b[32];
        std::snprintf(b, sizeof(b), "\n[%02u:%02u.%03u]", ms / 60000u, ms / 1000u % 60u, ms % 1000u);
        out += b;
    };
    bool newLine = true;
    for (const Piece& p : pieces) {
        size_t from = 0;
        if (breaks) {
            while (from < p.text.size() && p.text[from] == '\n') { newLine = true; ++from; }
        } else newLine = true;
        if (newLine) stamp(p.ms);
        newLine = false;
        for (size_t i = from; i < p.text.size(); ++i) {
            if (p.text[i] != '\n') { out += p.text[i]; continue; }
            newLine = true;                                          // a sorvégi törés a következő darabot kezdi új sorban
            if (p.text.find_first_not_of("\n ", i) != std::string::npos) { stamp(p.ms); newLine = false; }
        }
    }
    return out;
}

/** Borító megtartása: az első, vagy ha az új az előlap (3), az előlap. */
void offerArt(TrackTags& t, uint32_t& keptType, uint32_t type, std::string mime, const uint8_t* data, size_t size) {
    if (size == 0 || size > kMaxArtBytes) return;
    if (!t.art.empty() && !(type == 3 && keptType != 3)) return;
    if (mime.empty() || mime == "-->") return;                     // a "-->" link, nem kép
    for (char& c : mime) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (mime == "jpg") mime = "image/jpeg";
    else if (mime == "png") mime = "image/png";
    else if (mime.find('/') == std::string::npos) mime = "image/" + mime;
    t.artMime = mime;
    t.art.assign(reinterpret_cast<const char*>(data), size);
    keptType = type;
}

std::vector<uint8_t> base64Decode(const char* s, size_t n) {
    std::vector<uint8_t> out;
    out.reserve(n * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;   // = és szóköz
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back(static_cast<uint8_t>(acc >> bits)); }
    }
    return out;
}

bool startsWithNoCase(const char* s, size_t len, const char* key) {
    const size_t k = std::strlen(key);
    if (len < k) return false;
    for (size_t i = 0; i < k; ++i)
        if (std::toupper(static_cast<unsigned char>(s[i])) != key[i]) return false;
    return true;
}

// ---------------------------------------------------------------- dekóderek

class WavDecoder : public AudioDecoder {
public:
    ~WavDecoder() override { if (ok_) drwav_uninit(&wav_); }
    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        if (src) {
            using Io = DrIo<drwav_seek_origin, DRWAV_SEEK_SET, DRWAV_SEEK_CUR>;
            cur_ = ByteCursor(std::move(src));
            ok_ = drwav_init(&wav_, &Io::read, [](void* u, int off, drwav_seek_origin o) -> drwav_bool32 { return Io::seekAt(u, off, o); },
                             [](void* u, drwav_int64* pos) -> drwav_bool32 { *pos = static_cast<drwav_int64>(static_cast<ByteCursor*>(u)->tell()); return DRWAV_TRUE; },
                             &cur_, nullptr);
            return ok_ && wav_.channels > 0;
        }
#ifdef _WIN32
        ok_ = drwav_init_file_w(&wav_, widePath(path).c_str(), nullptr);
#else
        ok_ = drwav_init_file(&wav_, path.c_str(), nullptr);
#endif
        return ok_ && wav_.channels > 0;
    }
    uint32_t sampleRate() const override { return wav_.sampleRate; }
    uint32_t channels() const override { return wav_.channels; }
    /** ADPCM-nél 0: veszteséges, a 4 bites kódszó nem a minta bitmélysége. */
    uint32_t bitsPerSample() const override {
        const auto f = wav_.translatedFormatTag;
        return f == DR_WAVE_FORMAT_ADPCM || f == DR_WAVE_FORMAT_DVI_ADPCM ? 0u : wav_.bitsPerSample;
    }
    uint64_t totalFrames() const override { return wav_.totalPCMFrameCount; }
    size_t read(float* out, size_t frames) override { return static_cast<size_t>(drwav_read_pcm_frames_f32(&wav_, frames, out)); }
    bool wide() const override {
        const uint32_t n = sampleBytes();   // más méretet (szabálytalan fejléc) a readWide() nem olvas
        return exceedsFloat32(bitsPerSample(), wav_.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT) && (n == 4 || n == 8);
    }
    size_t readWide(double* out, size_t frames) override {
        if (!wide()) return 0;
        const size_t ch = wav_.channels, bytes = sampleBytes(), frame = frameBytes();
        if (frame != ch * bytes) return 0;
        const bool isFloat = wav_.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT;
        size_t done = 0;
        while (done < frames) {
            const size_t want = std::min<size_t>(frames - done, 1024);
            if (raw_.size() < want * frame) raw_.resize(want * frame);
            const size_t got = static_cast<size_t>(drwav_read_pcm_frames(&wav_, want, raw_.data()));   // a gép bájtsorrendjében
            if (got == 0) break;
            const uint8_t* p = raw_.data();
            double* o = out + done * ch;
            for (size_t i = 0; i < got * ch; ++i, p += bytes) {
                if (isFloat) {
                    std::memcpy(o + i, p, 8);
                } else if (bytes == 4) {
                    int32_t v;
                    std::memcpy(&v, p, 4);
                    o[i] = v / 2147483648.0;
                } else {
                    int64_t v;
                    std::memcpy(&v, p, 8);
                    o[i] = static_cast<double>(v) / 9223372036854775808.0;   // 53 bitig pontos
                }
            }
            done += got;
        }
        return done;
    }
    bool seek(uint64_t frame) override { return drwav_seek_to_pcm_frame(&wav_, frame); }

private:
    /** Egy keret bájtban, ahogy a dr_wav számolja (drwav_get_bytes_per_pcm_frame): ennyit ír a drwav_read_pcm_frames(). */
    uint32_t frameBytes() const { return wav_.bitsPerSample % 8 == 0 ? wav_.bitsPerSample * wav_.fmt.channels / 8u : wav_.fmt.blockAlign; }
    /** Egy minta helye a fájlban (bájt): a 25–31 bites egész 4 bájton áll. 0: a keret nem osztható a csatornák közt (hibás fejléc). */
    uint32_t sampleBytes() const { return wav_.channels > 0 && frameBytes() % wav_.channels == 0 ? frameBytes() / wav_.channels : 0u; }

    ByteCursor cur_;
    drwav wav_{};
    bool ok_ = false;
    std::vector<uint8_t> raw_;
};

/** Apple QuickTime AIFF-C "ima4" ADPCM dekóder (csatornánként 34 bájtos csomag = 64 PCM keret). */
class AiffIma4Decoder : public AudioDecoder {
public:
    static constexpr uint32_t kMaxChannels = 16;
    static constexpr size_t   kPacketBytes = 34;
    static constexpr size_t   kFramesPerPacket = 64;
    static constexpr uint32_t kMaxChunks = 65536;

    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        if (!file_.open(path, std::move(src))) return false;
        if (!file_.seek(0, SEEK_END)) return false;
        fileSize_ = file_.tell();
        if (fileSize_ < 12 || !file_.seek(0, SEEK_SET)) return false;

        uint8_t top[12];
        if (file_.read(top, sizeof(top)) != sizeof(top)) return false;
        if (std::memcmp(top, "FORM", 4) != 0 || std::memcmp(top + 8, "AIFC", 4) != 0) return false;

        bool foundComm = false;
        bool foundSsnd = false;
        uint64_t commPackets = 0;
        uint64_t pos = 12;

        for (uint32_t iter = 0; iter < kMaxChunks && pos + 8 <= fileSize_; ++iter) {
            if (!file_.seek(pos, SEEK_SET)) break;
            uint8_t hdr[8];
            if (file_.read(hdr, sizeof(hdr)) != sizeof(hdr)) break;
            const uint32_t size = be32(hdr + 4);
            const uint64_t dataPos = pos + 8;

            if (std::memcmp(hdr, "COMM", 4) == 0 && !foundComm) {
                if (size < 22 || dataPos + 22 > fileSize_) return false;
                uint8_t c[22];
                if (file_.read(c, sizeof(c)) != sizeof(c)) return false;
                if (std::memcmp(c + 18, "ima4", 4) != 0) return false;
                channels_ = be16(c + 0);
                commPackets = be32(c + 2);
                sampleRate_ = parseExt80(c + 8);
                if (channels_ == 0 || channels_ > kMaxChannels || sampleRate_ == 0) return false;
                foundComm = true;
            } else if (std::memcmp(hdr, "SSND", 4) == 0 && !foundSsnd) {
                if (size < 8 || dataPos + 8 > fileSize_) return false;
                uint8_t s[8];
                if (file_.read(s, sizeof(s)) != sizeof(s)) return false;
                const uint32_t offset = be32(s + 0);
                const uint64_t avail = std::min<uint64_t>(static_cast<uint64_t>(size) - 8, fileSize_ - (dataPos + 8));
                if (offset > avail) return false;
                ssndDataStart_ = dataPos + 8 + offset;
                ssndDataSize_ = avail - offset;
                foundSsnd = true;
            }

            if (dataPos > fileSize_ - size) break;
            uint64_t nextPos = dataPos + size;
            if ((size & 1u) && nextPos < fileSize_) {
                uint8_t pad = 0;
                if (file_.seek(nextPos, SEEK_SET) && file_.read(&pad, 1) == 1 && pad == 0) nextPos += 1;
            }
            if (nextPos <= pos) break;
            pos = nextPos;
        }

        if (!foundComm || !foundSsnd) return false;
        const uint64_t groupBytes = static_cast<uint64_t>(channels_) * kPacketBytes;
        const uint64_t maxPackets = ssndDataSize_ / groupBytes;
        totalPackets_ = std::min<uint64_t>(commPackets, maxPackets);
        totalFrames_ = totalPackets_ * kFramesPerPacket;
        packetBuf_.resize(static_cast<size_t>(channels_) * kFramesPerPacket);
        return seek(0);
    }

    uint32_t sampleRate() const override { return sampleRate_; }
    uint32_t channels() const override { return channels_; }
    uint32_t bitsPerSample() const override { return 0; }   // ADPCM: veszteséges
    uint64_t totalFrames() const override { return totalFrames_; }

    size_t read(float* out, size_t frames) override {
        size_t written = 0;
        while (written < frames && framePos_ < totalFrames_) {
            if (bufPos_ >= bufLen_) {
                if (!decodePacketGroup()) break;
            }
            const size_t avail = std::min<size_t>(bufLen_ - bufPos_, static_cast<size_t>(totalFrames_ - framePos_));
            const size_t take = std::min(frames - written, avail);
            if (take == 0) break;
            std::memcpy(out + written * channels_, packetBuf_.data() + bufPos_ * channels_,
                        take * channels_ * sizeof(float));
            bufPos_ += take;
            framePos_ += take;
            written += take;
        }
        return written;
    }

    bool seek(uint64_t frame) override {
        if (frame > totalFrames_) frame = totalFrames_;
        const uint64_t pkt = frame / kFramesPerPacket;
        const size_t rem = static_cast<size_t>(frame % kFramesPerPacket);
        curPacket_ = pkt;
        bufPos_ = 0;
        bufLen_ = 0;
        framePos_ = frame;
        const uint64_t byteOff = ssndDataStart_ + pkt * static_cast<uint64_t>(channels_) * kPacketBytes;
        if (!file_.seek(byteOff, SEEK_SET)) return false;
        if (rem > 0 && pkt < totalPackets_) {
            if (!decodePacketGroup()) return false;
            bufPos_ = rem;
        }
        return true;
    }

private:
    static uint32_t parseExt80(const uint8_t p[10]) {
        if (p[0] & 0x80u) return 0;
        const uint16_t expRaw = static_cast<uint16_t>(((uint16_t(p[0]) & 0x7Fu) << 8) | p[1]);
        const uint64_t mant = (static_cast<uint64_t>(be32(p + 2)) << 32) | be32(p + 6);
        if ((expRaw == 0 && mant == 0) || expRaw == 0x7FFFu) return 0;
        const int exp = static_cast<int>(expRaw) - 16383 - 63;
        const double val = std::ldexp(static_cast<double>(mant), exp);
        if (!(val >= 1.0 && val <= 768000.0)) return 0;
        return static_cast<uint32_t>(val + 0.5);
    }

    bool decodePacketGroup() {
        if (curPacket_ >= totalPackets_) return false;
        static constexpr int32_t kIndexTable[16] = {
            -1, -1, -1, -1, 2, 4, 6, 8,
            -1, -1, -1, -1, 2, 4, 6, 8
        };
        static constexpr int32_t kStepTable[89] = {
            7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
            50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
            337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
            2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
            15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
        };

        uint8_t raw[kMaxChannels * kPacketBytes];
        const size_t need = static_cast<size_t>(channels_) * kPacketBytes;
        if (file_.read(raw, need) != need) return false;

        for (uint32_t ch = 0; ch < channels_; ++ch) {
            const uint8_t* p = raw + ch * kPacketBytes;
            const uint16_t hdr = be16(p);
            int32_t predictor = static_cast<int16_t>(hdr & 0xFF80u);
            int32_t stepIndex = std::clamp<int32_t>(static_cast<int32_t>(hdr & 0x007Fu), 0, 88);
            size_t outFrame = 0;

            for (size_t i = 0; i < 32; ++i) {
                const uint8_t b = p[2 + i];
                const uint8_t nibs[2] = { static_cast<uint8_t>(b & 0x0Fu), static_cast<uint8_t>((b >> 4) & 0x0Fu) };
                for (int k = 0; k < 2; ++k) {
                    const uint8_t nib = nibs[k];
                    const int32_t step = kStepTable[stepIndex];
                    int32_t diff = step >> 3;
                    if (nib & 1u) diff += step >> 2;
                    if (nib & 2u) diff += step >> 1;
                    if (nib & 4u) diff += step;
                    if (nib & 8u) predictor -= diff;
                    else          predictor += diff;
                    if (predictor >  32767) predictor =  32767;
                    if (predictor < -32768) predictor = -32768;
                    stepIndex = std::clamp(stepIndex + kIndexTable[nib], 0, 88);
                    packetBuf_[outFrame * channels_ + ch] = static_cast<float>(predictor) / 32768.0f;
                    ++outFrame;
                }
            }
        }
        bufPos_ = 0;
        bufLen_ = kFramesPerPacket;
        ++curPacket_;
        return true;
    }

    InFile file_;
    uint64_t fileSize_ = 0;
    uint32_t sampleRate_ = 0;
    uint32_t channels_ = 0;
    uint64_t ssndDataStart_ = 0;
    uint64_t ssndDataSize_ = 0;
    uint64_t totalPackets_ = 0;
    uint64_t totalFrames_ = 0;
    uint64_t curPacket_ = 0;
    uint64_t framePos_ = 0;
    std::vector<float> packetBuf_;
    size_t bufPos_ = 0;
    size_t bufLen_ = 0;
};

/** FLAC és Ogg FLAC (flac_stream.hpp). A sérült keret helyén csend, lágy szélekkel; ép fájlnál a hang bitre pontos. */
class FlacDecoder : public AudioDecoder {
public:
    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        if (!file_.open(path, std::move(src)) || !file_.seek(0, SEEK_END)) return false;
        const uint64_t size = file_.tell();
        TrackTags id3Tags;
        const uint64_t start = skipId3v2(size, id3Tags);

        flac::Io io;
        io.size = size;
        io.read = [this](void* dst, size_t n) { return file_.read(dst, n); };
        io.seek = [this](uint64_t off) { return file_.seek(off, SEEK_SET); };
        flac::Tags tags;
        tags.comment = [this](const char* c, size_t n) { detail::applyVorbisComment(c, n, tags_); };
        tags.picture = [this](uint32_t type, const std::string& mime, const uint8_t* d, size_t n) { offerArt(tags_, artType_, type, mime, d, n); };
        flac_ = flac::Stream::openFile(std::move(io), start, tags);
        if (!flac_) return false;

        // A FLAC saját Vorbis-címkéi és borítója élveznek elsőbbséget; ami ott hiányzik, az ID3v2-ből pótlódik
        if (tags_.title.empty()) tags_.title = id3Tags.title;
        if (tags_.artist.empty()) tags_.artist = id3Tags.artist;
        if (tags_.album.empty()) tags_.album = id3Tags.album;
        if (tags_.albumArtist.empty()) tags_.albumArtist = id3Tags.albumArtist;
        if (tags_.track == 0) tags_.track = id3Tags.track;
        if (tags_.disc == 0) tags_.disc = id3Tags.disc;
        if (tags_.year == 0) tags_.year = id3Tags.year;
        if (tags_.genre.empty()) tags_.genre = id3Tags.genre;
        if (tags_.art.empty() && !id3Tags.art.empty()) { tags_.art = id3Tags.art; tags_.artMime = id3Tags.artMime; }
        if (tags_.lyrics.empty()) tags_.lyrics = id3Tags.lyrics;
        if (tags_.lyricsSynced.empty()) tags_.lyricsSynced = id3Tags.lyricsSynced;
        detail::finalizeTags(tags_);
        fader_.configure(sampleRate(), channels());
        return true;
    }
    uint32_t sampleRate() const override { return flac_->info().sampleRate; }
    uint32_t channels() const override { return flac_->info().channels; }
    uint32_t bitsPerSample() const override { return flac_->info().bitsPerSample; }
    uint64_t totalFrames() const override { return flac_->info().totalFrames; }
    size_t read(float* out, size_t frames) override {
        if (wide()) return readRounded(out, frames);
        return fader_.of<float>().read(out, frames, [this](auto& b) { return flac_->next(b.pcm, b.frames, b.gap); });
    }
    bool wide() const override { return flac_->wide(); }
    size_t readWide(double* out, size_t frames) override {
        return fader_.of<double>().read(out, frames, [this](auto& b) { return flac_->nextWide(b.pcm, b.frames, b.gap); });
    }
    bool seek(uint64_t frame) override {
        fader_.reset();
        return flac_->seek(frame);
    }

private:
    /** Egyes programok ID3v2 címkét (akár többet) tesznek a FLAC-fájl elejére: a hossza, és a címkéi tartaléknak. */
    uint64_t skipId3v2(uint64_t size, TrackTags& id3Tags) {
        uint64_t pos = 0;
        uint8_t hdr[10];
        for (int guard = 0; guard < 8 && pos + 10 <= size; ++guard) {
            if (!file_.seek(pos, SEEK_SET) || file_.read(hdr, 10) != 10) break;
            if (std::memcmp(hdr, "ID3", 3) != 0 || hdr[3] == 0xFF || hdr[4] == 0xFF || ((hdr[6] | hdr[7] | hdr[8] | hdr[9]) & 0x80u) != 0) break;
            const uint64_t tagSize = 10ull + synchsafe(hdr + 6) + ((hdr[5] & 0x10u) ? 10ull : 0ull);
            if (pos + tagSize > size) break;
            if (tagSize <= (16u << 20)) {   // címkék és borító, ésszerű méretkorláttal
                std::vector<uint8_t> raw(static_cast<size_t>(tagSize));
                std::memcpy(raw.data(), hdr, 10);
                if (tagSize == 10 || file_.read(raw.data() + 10, static_cast<size_t>(tagSize - 10)) == tagSize - 10)
                    detail::parseId3v2(raw.data(), raw.size(), id3Tags);
            }
            pos += tagSize;
        }
        return pos;
    }

    InFile file_;                          // a flac_ ebből olvas
    std::unique_ptr<flac::Stream> flac_;
    DualGapFader fader_;
    uint32_t artType_ = 0;
};
/**
 * MP3 és MPEG Layer II (mpeg_stream.hpp). Itt a hangadat határai és a címkék: ID3v2 elöl és hátul, ID3v1, APEv2, Lyrics3. A sérült
 * keret helyén csend, lágy szélekkel.
 */
class Mp3Decoder : public AudioDecoder {
public:
    bool open(const std::string& path, bool probe, std::shared_ptr<ByteSource> src) {
        if (!file_.open(path, std::move(src)) || !file_.seek(0, SEEK_END)) return false;
        return openRange(0, file_.tell(), probe);
    }

    /** MPEG hang RIFF / WAVE burokban (.wav, 0x0055: MP3, 0x0050: Layer II): csak a „data” blokk a hangfolyam. */
    bool openRiff(const std::string& path, bool probe, std::shared_ptr<ByteSource> src) {
        uint64_t off = 0, len = 0;
        return file_.open(path, std::move(src)) && findRiffData(off, len) && openRange(off, off + len, probe);
    }

    uint32_t sampleRate() const override { return mpeg_->sampleRate(); }
    uint32_t channels() const override { return mpeg_->channels(); }
    uint64_t totalFrames() const override { return mpeg_->totalFrames(); }
    size_t read(float* out, size_t frames) override {
        return fader_.read(out, frames, [this](GapFader::Block& b) { return mpeg_->next(b.pcm, b.frames, b.gap); });
    }
    bool seek(uint64_t frame) override {
        fader_.reset();
        return mpeg_->seek(frame);
    }

private:
    static constexpr uint64_t kMaxTagBytes = 16u << 20;   // ennél nagyobb címkét csak átugrunk

    bool openRange(uint64_t begin, uint64_t end, bool probe) {
        TrackTags v1;
        skipHead(begin, end);
        skipTail(begin, end, v1);
        mpeg_ = mpeg::Stream::open([this](uint64_t off, void* dst, size_t n) { return file_.seek(off, SEEK_SET) ? file_.read(dst, n) : 0; },
                                   begin, end, smpb_, probe);
        if (!mpeg_) return false;
        // az ID3v1 (Latin-1, rögzített hosszú mezők) csak tartalék: az ID3v2 pontosabb (Unicode, hosszabb)
        if (tags_.title.empty()) tags_.title = v1.title;
        if (tags_.artist.empty()) tags_.artist = v1.artist;
        if (tags_.album.empty()) tags_.album = v1.album;
        if (tags_.genre.empty()) tags_.genre = v1.genre;
        detail::finalizeTags(tags_);
        fader_.configure(mpeg_->sampleRate(), mpeg_->channels());
        return true;
    }

    bool readAt(uint64_t off, void* dst, size_t n) { return file_.seek(off, SEEK_SET) && file_.read(dst, n) == n; }

    /** Egy teljes ID3v2 címke (fejléccel, a len a lábléc nélkül is jó). */
    void readId3v2(uint64_t off, uint64_t len) {
        if (len > kMaxTagBytes) return;
        std::vector<uint8_t> raw(static_cast<size_t>(len));
        if (!readAt(off, raw.data(), raw.size())) return;
        detail::parseId3v2(raw.data(), raw.size(), tags_);
        if (smpb_.length == 0) findSmpb(raw);
    }

    /** ID3v2 címkék a hang előtt (több is állhat egymás után). */
    void skipHead(uint64_t& begin, uint64_t end) {
        uint8_t h[10];
        for (int i = 0; i < 8 && end - begin >= 10 && readAt(begin, h, 10); ++i) {
            if (std::memcmp(h, "ID3", 3) != 0 || h[3] == 0xFF || h[4] == 0xFF || ((h[6] | h[7] | h[8] | h[9]) & 0x80u) != 0) return;
            const uint64_t len = 10ull + synchsafe(h + 6) + ((h[5] & 0x10u) ? 10u : 0u);
            if (len > end - begin) return;
            readId3v2(begin, len);
            begin += len;
        }
    }

    /** Címkék a hang után, hátulról: ID3v1 (és „TAG+”), APEv2, Lyrics3, a fájl végére írt ID3v2.4. */
    void skipTail(uint64_t begin, uint64_t& end, TrackTags& v1) {
        for (int i = 0; i < 8; ++i) {
            const uint64_t len = tailTag(begin, end, v1);
            if (len == 0 || len > end - begin) return;
            end -= len;
        }
    }

    /** A hangadat végén álló címke hossza; 0: nincs. */
    uint64_t tailTag(uint64_t begin, uint64_t end, TrackTags& v1) {
        const uint64_t size = end - begin;
        uint8_t b[128];
        if (size >= 128 && readAt(end - 128, b, 128) && std::memcmp(b, "TAG", 3) == 0) {
            if (v1.title.empty() && v1.artist.empty() && v1.album.empty()) {
                v1.title = id3Text(0, b + 3, 30);
                v1.artist = id3Text(0, b + 33, 30);
                v1.album = id3Text(0, b + 63, 30);
                v1.genre = detail::id3v1Genre(b[127]);
            }
            return size >= 128 + 227 && readAt(end - 128 - 227, b, 4) && std::memcmp(b, "TAG+", 4) == 0 ? 128 + 227 : 128;
        }
        if (size >= 32 && readAt(end - 32, b, 32) && std::memcmp(b, "APETAGEX", 8) == 0) {
            const uint64_t len = b[12] | (uint32_t(b[13]) << 8) | (uint32_t(b[14]) << 16) | (uint32_t(b[15]) << 24);   // a lábléccel, a fejléc nélkül
            return len >= 32 ? len + ((b[23] & 0x80) ? 32 : 0) : 32;
        }
        if (size >= 20 && readAt(end - 10, b, 10) && std::memcmp(b, "3DI", 3) == 0 && ((b[6] | b[7] | b[8] | b[9]) & 0x80u) == 0) {
            const uint64_t len = 20ull + synchsafe(b + 6);
            if (len <= size && readAt(end - len, b, 3) && std::memcmp(b, "ID3", 3) == 0) {
                readId3v2(end - len, len);
                return len;
            }
        }
        if (size >= 15 + 11 && readAt(end - 15, b, 15) && std::memcmp(b + 6, "LYRICS200", 9) == 0) {
            uint64_t len = 15;
            for (int i = 0; i < 6; ++i) {
                if (b[i] < '0' || b[i] > '9') return 0;
                b[i] = static_cast<uint8_t>(b[i] - '0');
            }
            len += b[0] * 100000u + b[1] * 10000u + b[2] * 1000u + b[3] * 100u + b[4] * 10u + b[5];
            if (len <= size && readAt(end - len, b, 11) && std::memcmp(b, "LYRICSBEGIN", 11) == 0) return len;
        } else if (size >= 20 && std::memcmp(b + 6, "LYRICSEND", 9) == 0) {   // 1-es változat: hossz nélkül, legfeljebb 5100 bájt szöveg
            std::vector<char> text(static_cast<size_t>(std::min<uint64_t>(size, 5100 + 20)));
            if (!readAt(end - text.size(), text.data(), text.size())) return 0;
            static const char kBegin[] = "LYRICSBEGIN";
            const auto it = std::find_end(text.begin(), text.end(), kBegin, kBegin + 11);
            if (it != text.end()) return static_cast<uint64_t>(text.end() - it);
        }
        return 0;
    }

    /** iTunSMPB megjegyzés (iTunes): " 00000000 00000240 000001D5 00000000000A1B2C …": elő- és utótöltés, hossz. Lehet UTF-16-ban is. */
    void findSmpb(const std::vector<uint8_t>& tag) {
        static const char kKey[] = "iTunSMPB";
        for (const size_t step : { size_t(1), size_t(2) }) {
            for (size_t i = 0; i + 8 * step < tag.size(); ++i) {
                size_t k = 0;
                while (k < 8 && tag[i + k * step] == static_cast<uint8_t>(kKey[k])) ++k;
                if (k < 8) continue;
                uint64_t field[4] = {};
                int n = 0, digits = 0;
                const size_t stop = std::min(tag.size(), i + 8 * step + 200 * step);
                for (size_t p = i + 8 * step; p < stop && n < 4; ++p) {
                    const int c = std::tolower(tag[p]);
                    const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                    if (v >= 0 && digits < 16) { field[n] = field[n] * 16 + static_cast<uint64_t>(v); ++digits; }
                    else if (c == ' ' && digits > 0) { ++n; digits = 0; }
                }
                if (n == 3 && digits > 0) ++n;
                if (n == 4 && field[1] <= UINT32_MAX && field[2] <= UINT32_MAX) {
                    smpb_.delay = static_cast<uint32_t>(field[1]);
                    smpb_.padding = static_cast<uint32_t>(field[2]);
                    smpb_.length = field[3];
                }
                return;
            }
        }
    }

    /** A RIFF-blokkok bejárása: MPEG a „fmt ”-ben, és hol a „data”. A hosszakat a fájl méretéhez vágja. */
    bool findRiffData(uint64_t& off, uint64_t& dataLen) {
        if (!file_.seek(0, SEEK_END)) return false;
        const uint64_t size = file_.tell();
        uint8_t h[12] = {};
        if (!readAt(0, h, 12) || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0) return false;
        bool mpeg = false;
        uint64_t pos = 12;
        for (int i = 0; i < 4096 && pos + 8 <= size; ++i) {
            if (!readAt(pos, h, 8)) return false;
            const uint32_t len = h[4] | (uint32_t(h[5]) << 8) | (uint32_t(h[6]) << 16) | (uint32_t(h[7]) << 24);
            pos += 8;
            if (std::memcmp(h, "fmt ", 4) == 0) {
                uint8_t tag[2] = {};
                if (len < 16 || file_.read(tag, 2) != 2) return false;
                mpeg = tag[1] == 0 && (tag[0] == 0x55 || tag[0] == 0x50);
                if (!mpeg) return false;
            } else if (std::memcmp(h, "data", 4) == 0) {
                off = pos;
                dataLen = len == 0 ? size - pos : std::min<uint64_t>(len, size - pos);   // 0: lezáratlan fejléc, a fájl végéig
                return mpeg && dataLen > 0;
            }
            pos += uint64_t(len) + (len & 1u);
        }
        return false;
    }

    InFile file_;                          // az mpeg_ ebből olvas
    std::unique_ptr<mpeg::Stream> mpeg_;
    mpeg::Smpb smpb_;
    GapFader fader_;
};
class VorbisDecoder : public AudioDecoder {
public:
    ~VorbisDecoder() override { if (v_) stb_vorbis_close(v_); }
    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        int err = 0;
        // Ez a könyvtár a memóriából csak egyben tud olvasni: amíg a fájl nincs teljesen bent, a lemezről megy
        const uint8_t* mem = src && src->size() <= static_cast<uint64_t>(INT32_MAX) ? src->contiguous() : nullptr;
        if (mem) {
            src_ = std::move(src);
            v_ = stb_vorbis_open_memory(mem, static_cast<int>(src_->size()), &err, nullptr);
        } else {
#ifdef _WIN32
            FILE* f = _wfopen(widePath(path).c_str(), L"rb");
            v_ = f ? stb_vorbis_open_file(f, 1, &err, nullptr) : nullptr;   // 1: a fájlt a stb_vorbis_close zárja
            if (!v_ && f) std::fclose(f);
#else
            v_ = stb_vorbis_open_filename(path.c_str(), &err, nullptr);
#endif
        }
        if (!v_) return false;
        const stb_vorbis_info info = stb_vorbis_get_info(v_);
        rate_ = info.sample_rate;
        ch_ = static_cast<uint32_t>(info.channels);
        total_ = stb_vorbis_stream_length_in_samples(v_);
        // Az első hanglap mondja meg, honnan indul a számozás: a korábbi minták eldobandók, a vágott folyam később kezdődik
        shift_ = stb_vorbis_get_start_shift(v_, &firstKnown_);
        if (shift_ > 0) total_ = total_ > static_cast<uint64_t>(shift_) ? total_ - static_cast<uint64_t>(shift_) : 0;
        else skip_ = static_cast<uint64_t>(-static_cast<int64_t>(shift_));
        const stb_vorbis_comment c = stb_vorbis_get_comment(v_);
        for (int i = 0; i < c.comment_list_length; ++i)
            if (c.comment_list[i]) detail::applyVorbisComment(c.comment_list[i], std::strlen(c.comment_list[i]), tags_);
        detail::finalizeTags(tags_);
        return ch_ > 0 && rate_ > 0;
    }
    uint32_t sampleRate() const override { return rate_; }
    uint32_t channels() const override { return ch_; }
    uint64_t totalFrames() const override { return total_; }
    size_t read(float* out, size_t frames) override {
        size_t done = 0;
        for (int idle = 0; done < frames;) {
            const size_t got = decode(out + done * ch_, frames - done);
            const size_t drop = static_cast<size_t>(std::min<uint64_t>(skip_, got));   // tekerés, illetve a folyam eleje
            if (drop) {
                skip_ -= drop;
                std::memmove(out + done * ch_, out + (done + drop) * ch_, (got - drop) * ch_ * sizeof(float));
            }
            done += got - drop;
            if (got) idle = 0;
            else if (stb_vorbis_at_end(v_) || ++idle > 1024) break;   // 0 minta a vége előtt: elveszett csomag, utána folytatódik
        }
        if (ch_ >= 3 && ch_ <= 8) detail::reorderChannelsToWav(out, done, ch_, detail::ChannelOrder::Vorbis);
        return done;
    }
    bool seek(uint64_t frame) override {
        skip_ = 0;
        const int64_t at = static_cast<int64_t>(frame) + std::max(shift_, 0);
        const bool firstPage = shift_ != 0 && at < static_cast<int64_t>(firstKnown_);   // ott a könyvtár még nem ismeri az eltolást
        if (!firstPage && at <= UINT32_MAX && stb_vorbis_seek(v_, static_cast<unsigned int>(at))) return true;
        stb_vorbis_seek_start(v_);                       // az elejétől, a cél előtti részt eldobva
        skip_ = frame + static_cast<uint64_t>(std::max<int64_t>(-static_cast<int64_t>(shift_), 0));
        return true;
    }

private:
    size_t decode(float* out, size_t frames) {
        const size_t n = std::min<size_t>(frames, static_cast<size_t>(INT32_MAX) / 256);
        return static_cast<size_t>(std::max(0, stb_vorbis_get_samples_float_interleaved(v_, static_cast<int>(ch_), out, static_cast<int>(n * ch_))));
    }

    std::shared_ptr<ByteSource> src_;   // a v_ ennek a memóriájából olvas
    int shift_ = 0;                     // az első kibontott minta helye a folyam számozásában
    unsigned int firstKnown_ = 0;       // az első hanglap végének helye
    uint64_t skip_ = 0;                 // ennyi minta még eldobandó
    stb_vorbis* v_ = nullptr;
    uint32_t rate_ = 0, ch_ = 0;
    uint64_t total_ = 0;
};

/** FAAD2 kimeneti csatornák átrendezése WAV/SMPTE sorrendbe a channel_position alapján. */
void reorderAacChannelsToWav(float* interleaved, size_t frames, uint32_t ch, const unsigned char* pos) {
    if (!interleaved || frames == 0 || ch < 3 || ch > 8) return;
    auto rank = [](unsigned char p) -> int {
        switch (p) {
        case FRONT_CHANNEL_LEFT:   return 0;
        case FRONT_CHANNEL_RIGHT:  return 1;
        case FRONT_CHANNEL_CENTER: return 2;
        case LFE_CHANNEL:          return 3;
        case BACK_CHANNEL_LEFT:    return 4;
        case BACK_CHANNEL_RIGHT:   return 5;
        case BACK_CHANNEL_CENTER:  return 6;
        case SIDE_CHANNEL_LEFT:    return 7;
        case SIDE_CHANNEL_RIGHT:   return 8;
        default:                   return 9;
        }
    };
    bool anyKnown = false;
    for (uint32_t c = 0; c < ch; ++c) {
        if (pos && rank(pos[c]) < 9) { anyKnown = true; break; }
    }
    if (!anyKnown) {
        detail::reorderChannelsToWav(interleaved, frames, ch, detail::ChannelOrder::Alac);
        return;
    }
    uint8_t order[8];
    for (uint32_t c = 0; c < ch; ++c) order[c] = static_cast<uint8_t>(c);
    std::stable_sort(order, order + ch, [&](uint8_t a, uint8_t b) {
        return rank(pos[a]) < rank(pos[b]);
    });
    bool identity = true;
    for (uint32_t c = 0; c < ch; ++c) if (order[c] != c) { identity = false; break; }
    if (identity) return;
    float tmp[8];
    for (size_t f = 0; f < frames; ++f) {
        float* p = interleaved + f * ch;
        for (uint32_t c = 0; c < ch; ++c) tmp[c] = p[c];
        for (uint32_t c = 0; c < ch; ++c) p[c] = tmp[order[c]];
    }
}

/**
 * MP4 / M4A / CAF konténer alapú dekóder: támogatja az ALAC ('alac' MP4 és CAF) és az AAC ('mp4a' + 'esds': FAAD2, az AAC-ELD és
 * az xHE-AAC pedig libxaac, lásd xaac_frames.hpp)
 * hangsávokat, külön trak-feldolgozással (fejezet- és borító-sávok nem zavarják), ilst címkékkel és borítóval.
 */
class Mp4AudioDecoder : public AudioDecoder {
public:
    ~Mp4AudioDecoder() override { closeHandles(); }

    bool open(const std::string& path, bool probe = false, std::shared_ptr<ByteSource> src = nullptr) {
        if (!file_.open(path, std::move(src))) return false;

        if (!file_.seek(0, SEEK_END)) return false;
        const uint64_t fileSize = file_.tell();
        fileSize_ = fileSize;
        if (fileSize <= 8) return false;
        if (!file_.seek(0, SEEK_SET)) return false;

        uint8_t magic[4] = {};
        if (file_.read(magic, 4) != 4) return false;
        file_.seek(0, SEEK_SET);

        bool ok = false;
        if (std::memcmp(magic, "caff", 4) == 0) {
            ok = parseCaf(fileSize);
        } else {
            ok = parseMp4(fileSize);
        }
        if (!ok || codec_ == Codec::None || packets_.empty() || cookie_.empty()) return false;

        detail::finalizeTags(tags_);

        if (codec_ == Codec::Alac) {
            wide_ = exceedsFloat32(bitDepth_, false);
            if (channels_ == 0 || sampleRate_ == 0) return false;
            if (probe) {
                closeHandles();
                return true;
            }
            if (alac_.Init(cookie_.data(), static_cast<uint32_t>(cookie_.size())) != 0) return false;
            // A csomag hosszát a fájl adja meg (szokásosan 4096 keret): a dekóder a belső puffereit ehhez foglalja, ezért
            // ennél többet kérni tőle memórián kívüli írás volna
            alacFrames_ = alac_.mConfig.frameLength;
            if (alacFrames_ == 0 || alacFrames_ > kMaxAlacFrames) return false;
            if (static_cast<uint64_t>(alacFrames_) * channels_ > uint64_t(kMaxAlacFrames) * 8u) return false;
            pcmRaw_.resize(static_cast<size_t>(alacFrames_) * channels_ * 4);
            fader_.configure(sampleRate_, channels_);
            // A szám eleje is lehet sérült: akkor nyílik meg, ha az első csomagok között van ép. Az ép csomagot záró jel zárja; ha a
            // fájl írója kiteszi, a hiánya is sérülést jelent (alacEndTag_).
            bool any = false;
            for (size_t i = 0; i < std::min<size_t>(packets_.size(), kMaxAlacConsecErrors) && !alacEndTag_; ++i)
                any = decodeAlacPacket(i) || any;
            return any && seek(0);
        }

        // MP4 AAC (FAAD2): először implicit SBR engedélyezéssel vizsgáljuk az első csomagokat,
        // hogy a HE-AAC magas hangjai soha ne vesszenek el; csak akkor kapcsoljuk ki a felesleges duplázást,
        // ha a folyamban tényleg nincs SBR (NO_SBR_UPSAMPLED).
        dontUpsampleImplicitSbr_ = false;
        aacSbrMode_ = NO_SBR;
        if (!initAac()) return false;
        if (xaac_) sampleRate_ = channels_ = 0;   // a konténer adata tájékoztató, a valódit az első csomag adja

        uint32_t decodedSr = 0, decodedCh = 0;
        size_t firstFrames = 0;
        size_t firstIdx = 0;
        bool sawRealSbr = false;
        bool sawForcedUpsample = false;
        const size_t probeLimit = std::min<size_t>(packets_.size(), 8);
        for (size_t i = 0; i < probeLimit; ++i) {
            uint32_t sr = 0, ch = 0;
            size_t outF = 0;
            unsigned char sbr = NO_SBR;
            if (!decodeAacPacket(i, &sr, &ch, &outF, &sbr)) continue;
            if (sbr == SBR_UPSAMPLED || sbr == SBR_DOWNSAMPLED) {
                sawRealSbr = true;
                aacSbrMode_ = sbr;
            } else if (sbr == NO_SBR_UPSAMPLED) {
                sawForcedUpsample = true;
            }
            if (firstFrames == 0 && outF > 0 && sr > 0 && ch > 0) {
                decodedSr = sr;
                decodedCh = ch;
                firstFrames = outF;
                firstIdx = i;
            }
        }
        if (!sawRealSbr && sawForcedUpsample) {
            dontUpsampleImplicitSbr_ = true;
            aacSbrMode_ = NO_SBR;
            if (!initAac()) return false;
            decodedSr = decodedCh = 0;
            firstFrames = firstIdx = 0;
            for (size_t i = 0; i < probeLimit; ++i) {
                uint32_t sr = 0, ch = 0;
                size_t outF = 0;
                if (!decodeAacPacket(i, &sr, &ch, &outF)) continue;
                if (outF > 0 && sr > 0 && ch > 0) {
                    decodedSr = sr;
                    decodedCh = ch;
                    firstFrames = outF;
                    firstIdx = i;
                    break;
                }
            }
        }
        if (decodedSr == 0 || decodedCh == 0 || firstFrames == 0) return false;

        sampleRate_ = decodedSr;
        channels_ = decodedCh;
        bitDepth_ = 0;   // veszteséges (AAC)
        aacPrimePackets_ = xaac_ ? 0 : firstIdx;   // a FAAD2 első csomagja 0 mintát ad ki (MDCT priming), a libxaacé nem
        aacDefaultFrames_ = static_cast<uint32_t>(firstFrames);

        // SBR (HE-AAC) vagy eltérő timescale esetén a csomagok kimeneti keretszámának igazítása,
        // a priming csomagok 0 kimeneti kerettel szerepelnek, így a startFrame egzaktul a dekódolt PCM pozíció
        const uint32_t origDelta = packets_[firstIdx].frameCount;
        uint32_t scaleNum = 1, scaleDen = 1;
        if (origDelta > 0 && firstFrames != origDelta) {
            if (firstFrames == static_cast<size_t>(origDelta) * 2) {
                scaleNum = 2;
            } else if (trackTimescale_ > 0 && trackTimescale_ != sampleRate_) {
                scaleNum = sampleRate_;
                scaleDen = trackTimescale_;
            }
        }
        {
            uint64_t cur = 0;
            for (size_t i = 0; i < packets_.size(); ++i) {
                auto& p = packets_[i];
                if (i < aacPrimePackets_) {
                    p.frameCount = 0;
                    p.startFrame = 0;
                    continue;
                }
                if (scaleNum != 1 || scaleDen != 1) {
                    p.frameCount = static_cast<uint32_t>((static_cast<uint64_t>(p.frameCount) * scaleNum + scaleDen / 2) / scaleDen);
                    if (p.frameCount == 0) p.frameCount = static_cast<uint32_t>(firstFrames);
                }
                p.startFrame = cur;
                cur += p.frameCount;
            }
            rawTotalFrames_ = cur;
        }

        // Szünetmentes vágás: az MP4 elst az első (ha pontosan 1 médiabejegyzése van és tartományon belül esik),
        // különben az iTunSMPB (HE-AAC-nál is). A FAAD2 az első csomagot (aacPrimePackets_ * firstFrames) elnyeli,
        // míg az SBR QMF szűrőbank +962 (dual-rate) ill. +481 (single-rate) minta késést ad hozzá.
        const int64_t primeSamples = static_cast<int64_t>(aacPrimePackets_) * static_cast<int64_t>(firstFrames);
        const int64_t sbrDelay = xaac_ ? static_cast<int64_t>(xaac_->delay()) : (aacSbrMode_ == SBR_UPSAMPLED) ? 962 : (aacSbrMode_ == SBR_DOWNSAMPLED ? 481 : 0);
        const int64_t faadNetShift = primeSamples - sbrDelay;

        // iTunSMPB kimeneti rátára skálázott értékei (durva mvhd időalapnál és elst nélküli esetnél is használjuk)
        uint64_t smpbDelayOut = aacDelay_;
        uint64_t smpbValidOut = aacValidFrames_;
        if (smpbValidOut > 0 && scaleNum == 2 && scaleDen == 1 &&
            smpbValidOut <= (rawTotalFrames_ * 3ULL) / 4ULL &&
            smpbValidOut * 2ULL <= rawTotalFrames_ + firstFrames * 4ULL) {
            smpbDelayOut *= 2ULL;
            smpbValidOut *= 2ULL;
        }
        const uint64_t rawSttsTotalOut = rawTotalFrames_ + static_cast<uint64_t>(primeSamples);

        leadSilenceFrames_ = 0;
        skipStart_ = 0;
        totalFrames_ = rawTotalFrames_;

        bool appliedElst = false;
        if (!elst_.empty()) {
            const uint64_t maxLeadFrames = static_cast<uint64_t>(sampleRate_) * 600ULL; // legfeljebb 10 perc kezdő csend
            const double maxReasonableDur = static_cast<double>(rawTotalFrames_ + firstFrames * 4ULL) +
                                            static_cast<double>(maxLeadFrames);
            uint64_t leadSil = 0;
            int mediaEntryCount = 0;
            int64_t mediaTime = 0;
            uint64_t segDur = 0;
            bool elstValid = true;
            for (const auto& e : elst_) {
                if (e.mediaTime < 0) {
                    if (mediaEntryCount == 0 && e.segmentDuration > 0 && movieTimescale_ > 0) {
                        const double dLead = static_cast<double>(e.segmentDuration) * static_cast<double>(sampleRate_) /
                                             static_cast<double>(movieTimescale_);
                        if (!std::isfinite(dLead) || dLead < 0.0 || dLead > static_cast<double>(maxLeadFrames)) {
                            elstValid = false;
                            break;
                        }
                        const uint64_t add = static_cast<uint64_t>(std::llround(dLead));
                        if (add > maxLeadFrames - leadSil) {
                            elstValid = false;
                            break;
                        }
                        leadSil += add;
                    }
                } else {
                    ++mediaEntryCount;
                    if (mediaEntryCount == 1) {
                        mediaTime = e.mediaTime;
                        segDur = e.segmentDuration;
                    }
                }
            }
            // Csak pontosan 1 médiabejegyzésnél alkalmazzuk az elst-et; több bejegyzésnél a teljes sáv marad
            if (elstValid && mediaEntryCount == 1) {
                const uint32_t mediaTs = trackTimescale_ > 0 ? trackTimescale_ : sampleRate_;
                const double dMedia = static_cast<double>(mediaTime) * static_cast<double>(sampleRate_) /
                                      static_cast<double>(mediaTs);
                if (std::isfinite(dMedia) && dMedia >= 0.0 && dMedia <= maxReasonableDur) {
                    const int64_t mediaOut = static_cast<int64_t>(std::llround(dMedia));
                    const int64_t skip = mediaOut - faadNetShift;
                    const uint64_t skipU = (skip > 0) ? static_cast<uint64_t>(skip) : 0ULL;
                    uint64_t playFrames = (rawTotalFrames_ > skipU) ? (rawTotalFrames_ - skipU) : 0ULL;
                    bool durOk = true;
                    if (segDur > 0 && movieTimescale_ > 0) {
                        const double dDur = static_cast<double>(segDur) * static_cast<double>(sampleRate_) /
                                            static_cast<double>(movieTimescale_);
                        if (!std::isfinite(dDur) || dDur <= 0.0 || dDur > maxReasonableDur) {
                            durOk = false;
                        } else {
                            uint64_t durOut = static_cast<uint64_t>(std::llround(dDur));
                            // Durva mvhd időalapnál (pl. 600 vagy 1000 Hz) ±1 mvhd-ütem kerekítés lehet:
                            // ha az iTunSMPB vagy a sáv saját stts-hossza 1 ütemen belül egyezik, a mintapontosat használjuk.
                            const uint64_t mvhdTick = (movieTimescale_ < sampleRate_)
                                                          ? ((sampleRate_ + movieTimescale_ - 1u) / movieTimescale_)
                                                          : 0ULL;
                            if (mvhdTick > 0) {
                                auto nearTick = [&](uint64_t a, uint64_t b) {
                                    return (a >= b ? a - b : b - a) <= mvhdTick;
                                };
                                const uint64_t trackNet = (rawSttsTotalOut > static_cast<uint64_t>(mediaOut))
                                                              ? (rawSttsTotalOut - static_cast<uint64_t>(mediaOut))
                                                              : 0ULL;
                                if (smpbValidOut > 0 && nearTick(durOut, smpbValidOut)) {
                                    durOut = smpbValidOut;
                                } else if (trackNet > 0 && nearTick(durOut, trackNet)) {
                                    durOut = trackNet;
                                }
                            }
                            if (durOut > 0 && durOut <= rawTotalFrames_ + firstFrames * 4ULL) {
                                playFrames = durOut;
                            } else {
                                durOk = false;
                            }
                        }
                    }
                    if (durOk && skipU <= rawTotalFrames_ + firstFrames * 2ULL) {
                        skipStart_ = skipU;
                        leadSilenceFrames_ = leadSil;
                        totalFrames_ = leadSilenceFrames_ + playFrames;
                        appliedElst = true;
                    }
                }
            }
        }

        if (!appliedElst && smpbValidOut > 0) {
            const int64_t skip = static_cast<int64_t>(smpbDelayOut) - faadNetShift;
            const uint64_t skipU = (skip > 0) ? static_cast<uint64_t>(skip) : 0ULL;
            if (skipU < rawTotalFrames_ + firstFrames * 2ULL &&
                skipU + smpbValidOut <= rawTotalFrames_ + firstFrames * 4ULL) {
                skipStart_ = skipU;
                totalFrames_ = smpbValidOut;
            }
        }

        if (probe) {
            closeHandles();
            return true;
        }
        fader_.configure(sampleRate_, channels_);
        return seek(0);
    }

    uint32_t sampleRate() const override { return sampleRate_; }
    uint32_t channels() const override { return channels_; }
    uint32_t bitsPerSample() const override { return codec_ == Codec::Alac ? bitDepth_ : 0; }
    uint64_t totalFrames() const override { return totalFrames_; }
    float downmixGain() const override { return (codec_ == Codec::Aac && channels_ >= 5) ? 0.32037724f : 1.0f; }
    bool fourChannelIsLrcCs() const override { return channels_ == 4; }

    size_t read(float* out, size_t frames) override { return wide_ ? readRounded(out, frames) : readAs(out, frames); }
    bool wide() const override { return wide_; }
    size_t readWide(double* out, size_t frames) override { return wide_ ? readAs(out, frames) : 0; }

    template <class Sample>
    size_t readAs(Sample* out, size_t frames) {
        if (!file_ || currentFrame_ >= totalFrames_) return 0;
        const size_t limit = static_cast<size_t>(std::min<uint64_t>(frames, totalFrames_ - currentFrame_));
        size_t framesRead = 0;
        while (framesRead < limit) {
            if (currentFrame_ < leadSilenceFrames_) {
                const size_t sil = static_cast<size_t>(std::min<uint64_t>(limit - framesRead, leadSilenceFrames_ - currentFrame_));
                std::fill_n(out + framesRead * channels_, sil * channels_, Sample(0));
                framesRead += sil;
                currentFrame_ += sil;
                continue;
            }
            const size_t want = limit - framesRead;
            const size_t got = fader_.of<Sample>().read(out + framesRead * channels_, want, [this](auto& b) { return loadBlock<Sample>(b); });
            framesRead += got;
            currentFrame_ += got;
            if (got < want) {
                // Ha az elst/iTunSMPB hossza a FAAD2 1 csomagos elnyelése miatt a csomagok végén túlnyúlik,
                // a fennmaradó kereteket csenddel zárjuk, hogy a hossz pontos maradjon.
                if (codec_ == Codec::Aac && currentPkt_ >= packets_.size()) {
                    const size_t rem = limit - framesRead;
                    std::fill_n(out + framesRead * channels_, rem * channels_, Sample(0));
                    framesRead += rem;
                    currentFrame_ += rem;
                }
                break;
            }
        }
        return framesRead;
    }

    bool seek(uint64_t frame) override {
        if (!file_ || packets_.empty()) return false;
        alacConsecErrors_ = 0;
        stopped_ = false;
        fader_.reset();
        if (frame > totalFrames_) frame = totalFrames_;
        if (frame == totalFrames_) {
            currentPkt_ = packets_.size();
            currentFrame_ = frame;
            return true;
        }
        const uint64_t mediaFrame = (frame > leadSilenceFrames_) ? (frame - leadSilenceFrames_) : 0ULL;
        const uint64_t rawTarget = mediaFrame + skipStart_;
        auto it = std::upper_bound(packets_.begin(), packets_.end(), rawTarget,
            [](uint64_t f, const Packet& p) { return f < p.startFrame + p.frameCount; });
        if (it == packets_.end()) it = packets_.end() - 1;
        const size_t targetPkt = static_cast<size_t>(std::distance(packets_.begin(), it));

        if (codec_ == Codec::Aac) {
            // 2 csomagos elődekódolás (MDCT overlap + esetleges SBR QMF bemelegítés)
            const size_t preStart = xaac_ ? xaacSeekStart(targetPkt) : (targetPkt > aacPrimePackets_ + 2) ? (targetPkt - 2) : 0;
            if (preStart == 0 || xaac_) {
                if (!initAac()) return false;
            } else {
                NeAACDecPostSeekReset(aac_, static_cast<long>(preStart + 2));
            }
            for (size_t p = preStart; p < targetPkt; ++p) {
                decodeAacPacket(p);
            }
            size_t nextPkt = targetPkt + 1;
            const bool gap = !decodeAacPacket(targetPkt);
            if (gap) {
                silencePacket(packets_[targetPkt]);
            } else {
                while (bufFrames_ == 0 && nextPkt < packets_.size()) {
                    if (!decodeAacPacket(nextPkt++)) break;
                }
            }
            const uint64_t pktStart = packets_[targetPkt].startFrame;
            const uint64_t rel = rawTarget > pktStart ? (rawTarget - pktStart) : 0;
            startFrom<float>(gap, rel);
            currentPkt_ = nextPkt;
            currentFrame_ = frame;
            return true;
        }

        const bool gap = !decodeAlacPacket(targetPkt);
        if (gap) silencePacket(packets_[targetPkt]);   // sérült csomagba is lehet tekerni: a helyén csend szól
        const uint64_t pktStart = packets_[targetPkt].startFrame;
        const uint64_t rel = rawTarget > pktStart ? (rawTarget - pktStart) : 0;
        if (wide_) startFrom<double>(gap, rel);
        else startFrom<float>(gap, rel);
        currentPkt_ = targetPkt + 1;
        currentFrame_ = frame;
        return true;
    }

private:
    enum class Codec { None, Alac, Aac };

    struct Packet {
        uint64_t fileOffset = 0;
        uint32_t byteSize = 0;
        uint32_t frameCount = 0;
        uint64_t startFrame = 0;
    };

    struct SttsEntry { uint32_t count = 0, delta = 0; };
    struct StscEntry { uint32_t firstChunk = 0, samplesPerChunk = 0, descIdx = 0; };
    struct ElstEntry { uint64_t segmentDuration = 0; int64_t mediaTime = 0; };
    struct TrexDefaults { uint32_t trackId = 0, defaultDur = 0, defaultSize = 0; };

    struct Mp4Track {
        Codec codec = Codec::None;
        uint32_t trackId = 0;
        uint32_t timescale = 0;
        uint32_t sampleRate = 0, channels = 0, bitDepth = 0;
        std::vector<uint8_t> cookie;
        std::vector<uint32_t> sampleSizes;
        std::vector<SttsEntry> stts;
        std::vector<StscEntry> stsc;
        std::vector<uint64_t> chunkOffsets;
        std::vector<ElstEntry> elst;
        std::vector<Packet> fragPackets;
    };

    struct Mp4Context {
        uint32_t movieTimescale = 0;
        std::vector<TrexDefaults> trex;
    };

    void closeHandles() {
        if (aac_) { NeAACDecClose(aac_); aac_ = nullptr; }
        xaac_.reset();
        file_.close();
    }

    bool initAac() {
        if (XaacFrames::handles(cookie_.data(), cookie_.size())) {
            if (xaac_) return xaac_->reset();
            xaac_ = XaacFrames::open(cookie_.data(), cookie_.size());
            return xaac_ != nullptr;
        }
        if (aac_) { NeAACDecClose(aac_); aac_ = nullptr; }
        aac_ = NeAACDecOpen();
        if (!aac_) return false;
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(aac_);
        cfg->outputFormat = FAAD_FMT_FLOAT;
        cfg->downMatrix = 0;
        cfg->dontUpSampleImplicitSBR = dontUpsampleImplicitSbr_ ? 1 : 0;
        NeAACDecSetConfiguration(aac_, cfg);
        unsigned long sr = 0;
        unsigned char ch = 0;
        if (NeAACDecInit2(aac_, cookie_.data(), static_cast<unsigned long>(cookie_.size()), &sr, &ch) < 0) {
            NeAACDecClose(aac_);
            aac_ = nullptr;
            return false;
        }
        return true;
    }

    /**
     * Tekerés AAC-ELD és xHE-AAC fájlban: innen kell dekódolni, hogy a célnál már ép hang szóljon. ELD: néhány csomag, mert az SBR
     * burkolója az előző csomagokéra épülhet. xHE-AAC: a cél előtti második vagy korábbi független csomag, legfeljebb
     * kMaxXheLookBack csomagra; ha ott nincs, maga a cél: a dekóder a következő független csomagig csendet ad.
     */
    size_t xaacSeekStart(size_t target) {
        if (!xaac_->isUsac()) return target > kEldPreroll ? target - kEldPreroll : 0;
        const size_t stop = target > kMaxXheLookBack ? target - kMaxXheLookBack : 0;
        for (size_t i = target > 2 ? target - 2 : 0; i > stop; --i) {
            uint8_t first = 0;
            if (packets_[i].byteSize == 0 || !file_.seek(packets_[i].fileOffset, SEEK_SET) || file_.read(&first, 1) != 1) continue;
            if (xaac_->startsHere(&first, 1)) return i;
        }
        return stop > 0 ? target : 0;
    }

    bool decodePacket(size_t idx) {
        return codec_ == Codec::Aac ? decodeAacPacket(idx) : decodeAlacPacket(idx);
    }

    /** Csend a hibás csomag helyére, a csomag (korlátozott) hosszában. */
    void silencePacket(const Packet& pkt) {
        const size_t whole = codec_ == Codec::Alac ? alacFrames_ : aacDefaultFrames_ > 0 ? aacDefaultFrames_ : 1024u;
        const size_t cap = codec_ == Codec::Alac ? alacFrames_ : kMaxSilenceConcealFrames;
        bufFrames_ = std::min<size_t>(pkt.frameCount > 0 ? pkt.frameCount : whole, cap);
        if (wide_) packetWide_.assign(bufFrames_ * channels_, 0.0);
        else packetBuf_.assign(bufFrames_ * channels_, 0.0f);
    }

    /** Az utoljára dekódolt csomag a fájl pontosságában. */
    template <class Sample>
    std::vector<Sample>& packet() {
        if constexpr (std::is_same_v<Sample, double>) return packetWide_;
        else return packetBuf_;
    }

    /** Tekerés: a hang a most dekódolt csomag rel-edik keretétől folytatódik. */
    template <class Sample>
    void startFrom(bool gap, uint64_t rel) {
        fader_.of<Sample>().start(packet<Sample>(), bufFrames_, gap, static_cast<size_t>(std::min<uint64_t>(rel, bufFrames_)));
    }

    /** A következő csomag; false: a sáv vége, csonka fájl, vagy túl sok egymást követő hiba (a következő tekerésig). */
    template <class Sample>
    bool loadBlock(typename BasicGapFader<Sample>::Block& b) {
        if (stopped_ || currentPkt_ >= packets_.size()) return false;
        const Packet pkt = packets_[currentPkt_++];
        // Fizikai fájlcsonkulás (EOF, túlcsordulás nélkül): ne pótoljuk csenddel a hiányzó fájlvéget
        if (pkt.byteSize > 0 && (pkt.byteSize > fileSize_ || pkt.fileOffset > fileSize_ - pkt.byteSize)) { stopped_ = true; return false; }
        if (decodePacket(currentPkt_ - 1)) {
            alacConsecErrors_ = 0;
        } else {
            // Sérült csomag (ALAC és AAC): a hibás csomag helyén korlátos csend, majd folytatás; 50 hiba után megállás
            // (az xHE-AAC-nál a következő független csomagig kihagyott ép csomagok nem számítanak hibának)
            if (!(xaac_ && xaac_->skipped()) && ++alacConsecErrors_ >= kMaxAlacConsecErrors) { stopped_ = true; return false; }
            silencePacket(pkt);
            b.gap = true;
        }
        b.pcm.swap(packet<Sample>());
        b.frames = bufFrames_;
        return true;
    }

    bool decodeAacPacket(size_t idx, uint32_t* outSr = nullptr, uint32_t* outCh = nullptr,
                         size_t* outFrames = nullptr, unsigned char* outSbr = nullptr) {
        if (idx >= packets_.size() || !file_ || (!aac_ && !xaac_)) return false;
        const auto& pkt = packets_[idx];
        if (pkt.byteSize == 0 || pkt.byteSize > (1u << 20)) return false;
        if (!file_.seek(pkt.fileOffset, SEEK_SET)) return false;
        inBuf_.resize(pkt.byteSize);
        if (file_.read(inBuf_.data(), pkt.byteSize) != pkt.byteSize) return false;

        if (xaac_) {
            size_t n = 0;
            if (!xaac_->decode(inBuf_.data(), inBuf_.size(), packetBuf_, n)) return false;
            // Menet közben a formátum nem változhat: a hossz és a tekerés az első csomagra épül
            if (channels_ > 0 && (xaac_->channels() != channels_ || xaac_->sampleRate() != sampleRate_)) return false;
            bufFrames_ = n;
            if (outSr) *outSr = xaac_->sampleRate();
            if (outCh) *outCh = xaac_->channels();
            if (outFrames) *outFrames = n;
            return true;
        }

        NeAACDecFrameInfo fi{};
        void* pcm = NeAACDecDecode(aac_, &fi, inBuf_.data(), static_cast<unsigned long>(inBuf_.size()));
        if (fi.error != 0) return false;
        if (outSbr) *outSbr = fi.sbr;
        if (!pcm || fi.samples == 0 || fi.channels == 0) {
            bufFrames_ = 0;
            if (outFrames) *outFrames = 0;
            return true;
        }
        const size_t nFrames = fi.samples / fi.channels;
        if (channels_ > 0 && fi.channels != channels_) {
            // Ritka csatornaváltás: igazítjuk a puffert
            std::vector<float> tmp(static_cast<const float*>(pcm), static_cast<const float*>(pcm) + fi.samples);
            if (fi.channels >= 3 && fi.channels <= 8) {
                reorderAacChannelsToWav(tmp.data(), nFrames, fi.channels, fi.channel_position);
            }
            packetBuf_.assign(nFrames * channels_, 0.0f);
            const size_t copyCh = std::min<size_t>(fi.channels, channels_);
            for (size_t f = 0; f < nFrames; ++f) {
                for (size_t c = 0; c < copyCh; ++c) packetBuf_[f * channels_ + c] = tmp[f * fi.channels + c];
                if (fi.channels == 1 && channels_ == 2) packetBuf_[f * 2 + 1] = tmp[f];
            }
        } else {
            const float* src = static_cast<const float*>(pcm);
            packetBuf_.assign(src, src + fi.samples);
            if (fi.channels >= 3 && fi.channels <= 8) {
                reorderAacChannelsToWav(packetBuf_.data(), nFrames, fi.channels, fi.channel_position);
            }
        }
        bufFrames_ = nFrames;
        if (outSr) *outSr = static_cast<uint32_t>(fi.samplerate);
        if (outCh) *outCh = fi.channels;
        if (outFrames) *outFrames = nFrames;
        return true;
    }

    bool decodeAlacPacket(size_t idx) {
        if (idx >= packets_.size() || !file_) return false;
        const Packet& pkt = packets_[idx];
        return decodeAlacAt(pkt.fileOffset, pkt.byteSize) || (repairAlacSize(idx) && decodeAlacAt(pkt.fileOffset, pkt.byteSize));
    }

    /**
     * A mérettábla egy hibás bejegyzése: a csomag hosszabb, mint a tábla szerint, ezért a darab (chunk) többi csomagját is rossz
     * helyről olvasnánk. Csak akkor javít, ha a csomag a valódi adattal végig dekódolható, és a következő csomag a tábla szerinti
     * helyen hibás, az eltolt helyen viszont pontosan kijön.
     */
    bool repairAlacSize(size_t idx) {
        if (idx + 1 >= packets_.size()) return false;
        const Packet pkt = packets_[idx], next = packets_[idx + 1];
        if (pkt.byteSize == 0 || pkt.byteSize > UINT32_MAX - kMaxAlacSizeError) return false;
        if (pkt.fileOffset + pkt.byteSize != next.fileOffset || next.fileOffset > fileSize_) return false;
        const uint32_t window = pkt.byteSize + static_cast<uint32_t>(std::min<uint64_t>(kMaxAlacSizeError, fileSize_ - next.fileOffset));
        uint32_t used = 0, nextUsed = 0;
        if (!decodeAlacAt(pkt.fileOffset, window, &used) || used <= pkt.byteSize) return false;
        const uint32_t shift = used - pkt.byteSize;
        if (decodeAlacAt(next.fileOffset, next.byteSize, &nextUsed) && nextUsed == next.byteSize) return false;
        if (!decodeAlacAt(next.fileOffset + shift, next.byteSize, &nextUsed) || nextUsed != next.byteSize) return false;
        packets_[idx].byteSize = used;
        uint64_t end = next.fileOffset;
        for (size_t i = idx + 1; i < packets_.size() && packets_[i].fileOffset == end; ++i) {
            end += packets_[i].byteSize;
            packets_[i].fileOffset += shift;
        }
        return true;
    }

    /** Egy ALAC-csomag a packetBuf_-ba. used: a záró jelig felhasznált bájtok, 0: nem volt záró jel. */
    bool decodeAlacAt(uint64_t offset, uint32_t size, uint32_t* used = nullptr) {
        if (used) *used = 0;
        if (size > fileSize_ || offset > fileSize_ - size) return false;
        // A tömörítetlen csomag mintánként legfeljebb 4 bájt; a kétszerese és 1 MB kísérő adat fölött a méret hibás
        if (size > uint64_t(alacFrames_) * channels_ * 8u + (1u << 20)) return false;
        if (!file_.seek(offset, SEEK_SET)) return false;
        // Az ALAC-dekóder a csomag végét csak az elemek határán nézi: hibás csomagnál egy teljes elemnyit is túlolvashat (két csatorna,
        // mintánként legfeljebb 73 bit). Ennyi nullázott ráhagyás kell a csomag után.
        const size_t kReadAhead = static_cast<size_t>(alacFrames_) * 20 + 64;
        inBuf_.resize(static_cast<size_t>(size) + kReadAhead);
        if (file_.read(inBuf_.data(), size) != size) return false;
        std::fill(inBuf_.end() - kReadAhead, inBuf_.end(), static_cast<uint8_t>(0));
        BitBuffer bits;
        BitBufferInit(&bits, inBuf_.data(), size);
        uint32_t outFrames = 0;
        if (alac_.Decode(&bits, pcmRaw_.data(), alacFrames_, channels_, &outFrames) != 0) return false;
        // Ha a dekóder túlolvasta a csomagot a nullázott ráhagyásba, a csomag csonka/sérült volt
        if (bits.cur > bits.end || (bits.cur == bits.end && bits.bitIndex > 0)) return false;
        // A csatornák után záró jelnek (vagy kísérő adatnak) kell jönnie; ha a fájlban eddig volt, a hiánya sérülés: a hang zaj volna
        const uint8_t tag = bits.cur < bits.end ? BitBufferReadSmall(&bits, 3) : static_cast<uint8_t>(ID_SCE);
        if (tag == ID_END) {
            BitBufferByteAlign(&bits, false);
            if (bits.cur <= bits.end) {
                alacEndTag_ = true;
                if (used) *used = static_cast<uint32_t>(bits.cur - inBuf_.data());
            }
        } else if (alacEndTag_ && tag != ID_FIL && tag != ID_DSE) {
            return false;
        }
        bufFrames_ = outFrames;
        if (wide_) {
            packetWide_.resize(static_cast<size_t>(alacFrames_) * channels_);
            const int32_t* s32 = reinterpret_cast<const int32_t*>(pcmRaw_.data());
            for (size_t i = 0; i < outFrames * channels_; ++i) packetWide_[i] = s32[i] / 2147483648.0;
            if (outFrames > 0 && channels_ >= 3 && channels_ <= 8)
                detail::reorderChannelsToWav(packetWide_.data(), outFrames, channels_, detail::ChannelOrder::Alac);
            return true;
        }
        packetBuf_.resize(static_cast<size_t>(alacFrames_) * channels_);
        if (bitDepth_ == 16) {
            const int16_t* s16 = reinterpret_cast<const int16_t*>(pcmRaw_.data());
            for (size_t i = 0; i < outFrames * channels_; ++i) packetBuf_[i] = s16[i] / 32768.0f;
        } else if (bitDepth_ == 20 || bitDepth_ == 24) {
            const uint8_t* p = pcmRaw_.data();
            for (size_t i = 0; i < outFrames * channels_; ++i, p += 3) {
                const int32_t s = (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[0];
                packetBuf_[i] = s / 8388608.0f;
            }
        }
        if (outFrames > 0 && channels_ >= 3 && channels_ <= 8) {
            detail::reorderChannelsToWav(packetBuf_.data(), outFrames, channels_, detail::ChannelOrder::Alac);
        }
        return true;
    }

    /** MPEG-4 descriptor hossz olvasása (1..4 bájt, 7 bit/bájt). */
    static bool readDescLen(const uint8_t* p, size_t n, size_t& pos, size_t& lenOut) {
        lenOut = 0;
        for (int i = 0; i < 4 && pos < n; ++i) {
            const uint8_t b = p[pos++];
            lenOut = (lenOut << 7) | (b & 0x7Fu);
            if ((b & 0x80u) == 0) return true;
        }
        return false;
    }

    /** AudioSpecificConfig kinyerése az MP4 esds doboz payloadjából (4 bájtos FullBox fejléc után). */
    static bool parseEsds(const uint8_t* p, size_t n, std::vector<uint8_t>& ascOut) {
        if (n < 4) return false;
        size_t pos = 4;   // version (1) + flags (3)
        auto parseDecoderConfig = [&](size_t start, size_t end) -> bool {
            size_t q = start;
            if (q + 13 > end) return false;
            const uint8_t objType = p[q];
            // 0x40 = MPEG-4 Audio (AAC), 0x66..0x68 = MPEG-2 AAC; MP3 (0x69/0x6B) stb. elutasítva
            if (objType != 0x40 && objType != 0x66 && objType != 0x67 && objType != 0x68) return false;
            q += 13;
            while (q + 2 <= end) {
                const uint8_t tag = p[q++];
                size_t len = 0;
                if (!readDescLen(p, end, q, len) || q + len > end) break;
                if (tag == 0x05 && len >= 2 && len <= 1024) {   // az xHE-AAC beállítása hangerő-adatokat is hordoz
                    ascOut.assign(p + q, p + q + len);
                    return true;
                }
                q += len;
            }
            return false;
        };

        while (pos + 2 <= n) {
            const uint8_t tag = p[pos++];
            size_t len = 0;
            if (!readDescLen(p, n, pos, len)) break;
            const size_t end = std::min(n, pos + len);
            if (tag == 0x03) {   // ES_DescrTag
                if (pos + 3 > end) break;
                pos += 2;   // ES_ID
                const uint8_t flags = p[pos++];
                if (flags & 0x80u) { if (pos + 2 > end) break; pos += 2; }
                if (flags & 0x40u) { if (pos + 1 > end) break; const uint8_t ulen = p[pos++]; if (pos + ulen > end) break; pos += ulen; }
                if (flags & 0x20u) { if (pos + 2 > end) break; pos += 2; }
                while (pos + 2 <= end) {
                    const uint8_t subTag = p[pos++];
                    size_t subLen = 0;
                    if (!readDescLen(p, end, pos, subLen)) break;
                    const size_t subEnd = std::min(end, pos + subLen);
                    if (subTag == 0x04 && parseDecoderConfig(pos, subEnd)) return true;
                    pos = subEnd;
                }
                return false;
            } else if (tag == 0x04) {
                if (parseDecoderConfig(pos, end)) return true;
            }
            pos = end;
        }
        return false;
    }

    /** Gyermek dobozok keresése az stsd hangbejegyzésében (QuickTime 'wave' burkolón belül is). */
    static void scanSampleEntryChildren(const uint8_t* data, size_t start, size_t end, uint32_t fmt, Mp4Track& trk) {
        size_t pos = start;
        while (pos + 8 <= end) {
            const uint32_t chSz = be32(data + pos);
            const uint32_t chType = be32(data + pos + 4);
            if (chSz < 8 || pos + chSz > end) break;
            if (fmt == 0x616c6163 && chType == 0x616c6163 && chSz >= 12) {
                const size_t cookieLen = chSz - 12;
                trk.cookie.assign(data + pos + 12, data + pos + 12 + cookieLen);
                if (trk.cookie.size() >= 24) {
                    trk.codec = Codec::Alac;
                    trk.bitDepth = trk.cookie[5];
                    trk.channels = trk.cookie[9];
                    trk.sampleRate = be32(trk.cookie.data() + 20);
                }
                return;
            } else if (fmt == 0x6d703461 && chType == 0x65736473 && chSz >= 12) {
                if (parseEsds(data + pos + 8, chSz - 8, trk.cookie)) {
                    trk.codec = Codec::Aac;
                    return;
                }
            } else if (chType == 0x77617665) {   // QuickTime 'wave' konténer
                scanSampleEntryChildren(data, pos + 8, pos + chSz, fmt, trk);
                if (trk.codec != Codec::None) return;
            }
            pos += chSz;
        }
    }

    bool parseCaf(uint64_t fileSize) {
        if (fileSize < 12) return false;
        uint8_t hdr[8];
        if (file_.read(hdr, 8) != 8) return false;
        std::vector<uint32_t> paktSizes;
        uint64_t dataOffset = 0;
        uint64_t perPacket = 4096;   // egy csomag hossza keretben; a „desc” adja meg
        while (file_.tell() + 12 <= fileSize) {
            uint8_t chdr[12];
            if (file_.read(chdr, 12) != 12) break;
            const uint32_t ctype = be32(chdr);
            const int64_t csize = static_cast<int64_t>(be64(chdr + 4));
            const uint64_t curPos = file_.tell();
            const uint64_t nextPos = (csize < 0) ? fileSize : std::min<uint64_t>(fileSize, curPos + static_cast<uint64_t>(csize));

            if (ctype == 0x64657363 && csize >= 32) { // "desc"
                uint8_t desc[32];
                if (file_.read(desc, 32) == 32) {
                    double sr = 0.0;
                    uint64_t srBits = be64(desc);
                    std::memcpy(&sr, &srBits, sizeof(double));
                    sampleRate_ = static_cast<uint32_t>(sr);
                    const uint32_t fmt = be32(desc + 8);
                    if (fmt != 0x616c6163) return false;
                    if (const uint32_t n = be32(desc + 20); n > 0) perPacket = n;
                    channels_ = be32(desc + 24);
                    bitDepth_ = be32(desc + 28);
                }
            } else if (ctype == 0x6b756b69 && csize >= 24 && csize <= (1 << 20)) { // "kuki"
                cookie_.resize(static_cast<size_t>(csize));
                if (file_.read(cookie_.data(), cookie_.size()) == cookie_.size()) {
                    if (cookie_.size() >= 24) {
                        bitDepth_ = cookie_[5];
                        channels_ = cookie_[9];
                        sampleRate_ = be32(cookie_.data() + 20);
                    }
                }
            } else if (ctype == 0x70616b74 && csize >= 24 && csize <= (32 << 20)) { // "pakt"
                std::vector<uint8_t> pdata(static_cast<size_t>(csize));
                if (file_.read(pdata.data(), pdata.size()) == pdata.size()) {
                    const int64_t numPkts = static_cast<int64_t>(be64(pdata.data()));
                    const int64_t validFrames = static_cast<int64_t>(be64(pdata.data() + 8));
                    totalFrames_ = validFrames > 0 ? static_cast<uint64_t>(validFrames) : 0;
                    size_t pos = 24;
                    while (pos < pdata.size() && static_cast<int64_t>(paktSizes.size()) < numPkts) {
                        uint32_t val = 0;
                        while (pos < pdata.size()) {
                            const uint8_t b = pdata[pos++];
                            val = (val << 7) | (b & 0x7f);
                            if ((b & 0x80) == 0) break;
                        }
                        paktSizes.push_back(val);
                    }
                }
            } else if (ctype == 0x64617461) { // "data"
                dataOffset = file_.tell() + 4;
            }
            if (csize < 0) break;
            file_.seek(nextPos, SEEK_SET);
        }

        if (paktSizes.empty() || dataOffset == 0) return false;
        codec_ = Codec::Alac;
        uint64_t curOff = dataOffset;
        uint64_t curFrame = 0;
        uint64_t rem = totalFrames_;
        for (size_t i = 0; i < paktSizes.size(); ++i) {
            Packet p;
            p.fileOffset = curOff;
            p.byteSize = paktSizes[i];
            p.frameCount = static_cast<uint32_t>(std::min<uint64_t>(perPacket, rem > 0 ? rem : perPacket));
            p.startFrame = curFrame;
            curFrame += p.frameCount;
            if (rem > p.frameCount) rem -= p.frameCount; else rem = 0;
            curOff += p.byteSize;
            packets_.push_back(p);
        }
        if (totalFrames_ == 0) totalFrames_ = curFrame;
        return true;
    }

    void parseIlst(uint64_t endPos) {
        while (file_.tell() + 8 <= endPos) {
            const uint64_t boxStart = file_.tell();
            uint8_t hdr[8];
            if (file_.read(hdr, 8) != 8) break;
            const uint32_t boxSize = be32(hdr);
            if (boxSize < 8) break;
            const uint32_t tagCode = be32(hdr + 4);
            const uint64_t nextBox = std::min(endPos, boxStart + static_cast<uint64_t>(boxSize));

            if (tagCode == 0x2d2d2d2d) { // "----" freeform atom (iTunSMPB, ReplayGain)
                std::string name, val;
                while (file_.tell() + 8 <= nextBox) {
                    const uint64_t sStart = file_.tell();
                    uint8_t shdr[8];
                    if (file_.read(shdr, 8) != 8) break;
                    const uint32_t ssz = be32(shdr);
                    const uint32_t stype = be32(shdr + 4);
                    if (ssz < 8 || sStart + ssz > nextBox) break;
                    if (stype == 0x6e616d65 && ssz > 12 && ssz < 1024) { // "name"
                        file_.seek(sStart + 12, SEEK_SET);
                        name.resize(ssz - 12);
                        if (file_.read(name.data(), name.size()) != name.size()) name.clear();
                    } else if (stype == 0x64617461 && ssz > 16 && ssz < 4096) { // "data"
                        file_.seek(sStart + 16, SEEK_SET);
                        val.resize(ssz - 16);
                        if (file_.read(val.data(), val.size()) != val.size()) val.clear();
                    }
                    file_.seek(sStart + ssz, SEEK_SET);
                }
                if (name == "iTunSMPB" && !val.empty()) {
                    unsigned long long z = 0, d = 0, pad = 0, valid = 0;
                    if (std::sscanf(val.c_str(), " %llx %llx %llx %llx", &z, &d, &pad, &valid) == 4 && valid > 0) {
                        aacDelay_ = static_cast<uint64_t>(d);
                        aacValidFrames_ = static_cast<uint64_t>(valid);
                    }
                } else if (!name.empty() && !val.empty()) {
                    detail::applyReplayGain(name, val, tags_);
                }
                file_.seek(nextBox, SEEK_SET);
                continue;
            }

            while (file_.tell() + 8 <= nextBox) {
                const uint64_t dataStart = file_.tell();
                uint8_t dhdr[8];
                if (file_.read(dhdr, 8) != 8) break;
                const uint32_t dsz = be32(dhdr);
                if (dsz < 16 || dataStart + dsz > nextBox) break;
                const uint32_t dtype = be32(dhdr + 4);
                if (dtype == 0x64617461) { // "data"
                    uint8_t flags[8];
                    if (file_.read(flags, 8) == 8) {
                        const uint32_t type = be32(flags);
                        const size_t psize = dsz - 16;
                        if (psize <= kMaxArtBytes) {
                            std::vector<uint8_t> pbuf(psize);
                            if (file_.read(pbuf.data(), psize) == psize) {
                                if (type == 1) { // UTF-8 text
                                    const std::string str(pbuf.begin(), pbuf.end());
                                    if (tagCode == 0xa96e616d && tags_.title.empty()) tags_.title = str;
                                    else if (tagCode == 0xa9415254 && tags_.artist.empty()) tags_.artist = str;
                                    else if (tagCode == 0x61415254 && tags_.albumArtist.empty()) tags_.albumArtist = str;
                                    else if (tagCode == 0xa9616c62 && tags_.album.empty()) tags_.album = str;
                                    else if (tagCode == 0xa9646179 && tags_.year == 0) tags_.year = detail::leadingNumber(str);
                                    else if (tagCode == 0xa967656e && tags_.genre.empty()) tags_.genre = detail::normalizeGenre(str);
                                    else if (tagCode == 0xa96c7972) offerLyrics(tags_.lyrics, str);   // ©lyr
                                } else if (tagCode == 0x74726b6e && psize >= 6) { // trkn
                                    if (!tags_.track) tags_.track = (pbuf[2] << 8) | pbuf[3];
                                } else if (tagCode == 0x6469736b && psize >= 6) { // disk
                                    if (!tags_.disc) tags_.disc = (pbuf[2] << 8) | pbuf[3];
                                } else if (tagCode == 0x676e7265 && psize >= 2) { // gnre
                                    const int n = ((pbuf[0] << 8) | pbuf[1]) - 1;
                                    if (tags_.genre.empty()) tags_.genre = detail::id3v1Genre(n);
                                } else if (tagCode == 0x636f7672 && psize > 0) { // covr
                                    const std::string mime = (type == 14) ? "image/png" : "image/jpeg";
                                    offerArt(tags_, artType_, 3, mime, pbuf.data(), psize);
                                }
                            }
                        }
                    }
                }
                file_.seek(dataStart + dsz, SEEK_SET);
            }
            file_.seek(nextBox, SEEK_SET);
        }
    }

    /** Töredezett MP4 (fMP4 / DASH): moof -> traf -> tfhd + trun csomagok kinyerése. */
    void parseMoof(uint64_t moofStart, uint64_t moofEnd, std::vector<Mp4Track>& tracks, const Mp4Context& ctx) {
        constexpr uint64_t kMaxBoxRead = 32u << 20;
        while (file_.tell() + 8 <= moofEnd) {
            const uint64_t boxStart = file_.tell();
            uint8_t hdr[8];
            if (file_.read(hdr, 8) != 8) break;
            const uint32_t sz32 = be32(hdr);
            uint64_t boxSize = sz32;
            uint32_t hdrLen = 8;
            if (sz32 == 1) {
                uint8_t hdr64[8];
                if (file_.read(hdr64, 8) != 8) break;
                boxSize = be64(hdr64);
                hdrLen = 16;
            } else if (sz32 == 0) {
                boxSize = moofEnd - boxStart;
            }
            if (boxSize < hdrLen) break;
            const uint32_t type = be32(hdr + 4);
            const uint64_t nextBox = std::min(moofEnd, boxStart + boxSize);
            if (type == 0x74726166) { // "traf"
                uint32_t trackId = 0;
                uint64_t baseDataOffset = moofStart;
                bool hasBaseOff = false;
                uint32_t defDur = 0, defSize = 0;
                uint64_t runningOff = moofStart;
                bool runningOffSet = false;
                Mp4Track* target = nullptr;

                while (file_.tell() + 8 <= nextBox) {
                    const uint64_t sStart = file_.tell();
                    uint8_t sh[8];
                    if (file_.read(sh, 8) != 8) break;
                    const uint32_t ssz32 = be32(sh);
                    uint64_t sSize = ssz32;
                    uint32_t sHdr = 8;
                    if (ssz32 == 1) {
                        uint8_t sh64[8];
                        if (file_.read(sh64, 8) != 8) break;
                        sSize = be64(sh64);
                        sHdr = 16;
                    } else if (ssz32 == 0) {
                        sSize = nextBox - sStart;
                    }
                    if (sSize < sHdr) break;
                    const uint32_t sType = be32(sh + 4);
                    const uint64_t sNext = std::min(nextBox, sStart + sSize);
                    const uint64_t sPay = sNext - (sStart + sHdr);

                    if (sType == 0x74666864 && sPay >= 8 && sPay <= 1024) { // "tfhd"
                        std::vector<uint8_t> buf(static_cast<size_t>(sPay));
                        if (file_.read(buf.data(), buf.size()) == buf.size()) {
                            const uint32_t flags = (uint32_t(buf[1]) << 16) | (uint32_t(buf[2]) << 8) | buf[3];
                            trackId = be32(buf.data() + 4);
                            size_t pos = 8;
                            if (flags & 0x000001u) {
                                if (pos + 8 <= buf.size()) { baseDataOffset = be64(buf.data() + pos); hasBaseOff = true; }
                                pos += 8;
                            }
                            if (flags & 0x000002u) pos += 4; // sample_description_index
                            if (flags & 0x000008u) {
                                if (pos + 4 <= buf.size()) defDur = be32(buf.data() + pos);
                                pos += 4;
                            }
                            if (flags & 0x000010u) {
                                if (pos + 4 <= buf.size()) defSize = be32(buf.data() + pos);
                                pos += 4;
                            }
                            // trex alapértékek, ha a tfhd nem adta meg
                            for (const auto& tx : ctx.trex) {
                                if (tx.trackId == trackId) {
                                    if (defDur == 0) defDur = tx.defaultDur;
                                    if (defSize == 0) defSize = tx.defaultSize;
                                    break;
                                }
                            }
                            target = nullptr;
                            for (auto& tr : tracks) {
                                if (tr.trackId == trackId) { target = &tr; break; }
                            }
                            if (!target && tracks.size() == 1) target = &tracks[0];
                            if (hasBaseOff || (flags & 0x020000u)) {
                                runningOff = hasBaseOff ? baseDataOffset : moofStart;
                                runningOffSet = true;
                            }
                        }
                    } else if (sType == 0x7472756e && target && sPay >= 8 && sPay <= kMaxBoxRead) { // "trun"
                        std::vector<uint8_t> buf(static_cast<size_t>(sPay));
                        if (file_.read(buf.data(), buf.size()) == buf.size()) {
                            const uint32_t flags = (uint32_t(buf[1]) << 16) | (uint32_t(buf[2]) << 8) | buf[3];
                            const uint32_t count = be32(buf.data() + 4);
                            size_t pos = 8;
                            uint64_t curOff = runningOffSet ? runningOff : baseDataOffset;
                            if (flags & 0x000001u) {
                                if (pos + 4 <= buf.size()) {
                                    const int32_t rel = static_cast<int32_t>(be32(buf.data() + pos));
                                    const int64_t sum = static_cast<int64_t>(baseDataOffset) + rel;
                                    if (sum >= 0) curOff = static_cast<uint64_t>(sum);
                                }
                                pos += 4;
                            }
                            if (flags & 0x000004u) pos += 4; // first_sample_flags
                            const uint32_t fallbackDur = (target->codec == Codec::Alac) ? 4096u : 1024u;
                            for (uint32_t i = 0; i < count && target->fragPackets.size() < 2000000u; ++i) {
                                uint32_t sDur = defDur > 0 ? defDur : fallbackDur;
                                uint32_t sSz = defSize;
                                if (flags & 0x000100u) {
                                    if (pos + 4 > buf.size()) break;
                                    sDur = be32(buf.data() + pos);
                                    pos += 4;
                                }
                                if (flags & 0x000200u) {
                                    if (pos + 4 > buf.size()) break;
                                    sSz = be32(buf.data() + pos);
                                    pos += 4;
                                }
                                if (flags & 0x000400u) {
                                    if (pos + 4 > buf.size()) break;
                                    pos += 4;
                                }
                                if (flags & 0x000800u) {
                                    if (pos + 4 > buf.size()) break;
                                    pos += 4;
                                }
                                Packet p;
                                p.fileOffset = curOff;
                                p.byteSize = sSz;
                                p.frameCount = sDur > 0 ? sDur : fallbackDur;
                                target->fragPackets.push_back(p);
                                curOff += sSz;
                            }
                            runningOff = curOff;
                            runningOffSet = true;
                        }
                    }
                    file_.seek(sNext, SEEK_SET);
                }
            }
            file_.seek(nextBox, SEEK_SET);
        }
    }

    void walkMp4(uint64_t endPos, std::vector<Mp4Track>& tracks, Mp4Track* cur, Mp4Context& ctx) {
        constexpr uint64_t kMaxBoxRead = 32u << 20;
        while (file_.tell() + 8 <= endPos) {
            const uint64_t boxStart = file_.tell();
            uint8_t hdr[8];
            if (file_.read(hdr, 8) != 8) break;
            const uint32_t sz32 = be32(hdr);
            uint64_t boxSize = sz32;
            uint32_t hdrLen = 8;
            if (sz32 == 1) {
                uint8_t hdr64[8];
                if (file_.read(hdr64, 8) != 8) break;
                boxSize = be64(hdr64);
                hdrLen = 16;
            } else if (sz32 == 0) {
                boxSize = endPos - boxStart;
            }
            if (boxSize < hdrLen) break;
            const uint32_t type = be32(hdr + 4);
            const uint64_t nextBox = std::min(endPos, boxStart + boxSize);
            const uint64_t payloadSize = nextBox - (boxStart + hdrLen);

            if (type == 0x7472616b) { // "trak": külön sáv (fejezet / borító sáv nem keveredik a hanggal)
                tracks.emplace_back();
                walkMp4(nextBox, tracks, &tracks.back(), ctx);
            } else if (type == 0x6d6f6f76 || type == 0x6d646961 || type == 0x65647473 ||
                       type == 0x6d766578 || type == 0x6d696e66 || type == 0x75647461 || type == 0x7374626c) {
                walkMp4(nextBox, tracks, cur, ctx);
            } else if (type == 0x6d6f6f66) { // "moof" (töredezett MP4)
                parseMoof(boxStart, nextBox, tracks, ctx);
            } else if (type == 0x6d766864 && payloadSize >= 16 && payloadSize <= 1024) { // "mvhd"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint8_t ver = buf[0];
                    if (ver == 0 && buf.size() >= 16) ctx.movieTimescale = be32(buf.data() + 12);
                    else if (ver == 1 && buf.size() >= 24) ctx.movieTimescale = be32(buf.data() + 20);
                }
            } else if (type == 0x746b6864 && cur && payloadSize >= 16 && payloadSize <= 1024) { // "tkhd"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint8_t ver = buf[0];
                    if (ver == 0 && buf.size() >= 16) cur->trackId = be32(buf.data() + 12);
                    else if (ver == 1 && buf.size() >= 24) cur->trackId = be32(buf.data() + 20);
                }
            } else if (type == 0x656c7374 && cur && payloadSize >= 8 && payloadSize <= kMaxBoxRead) { // "elst"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint8_t ver = buf[0];
                    const uint32_t count = be32(buf.data() + 4);
                    size_t pos = 8;
                    const size_t entrySz = (ver == 1) ? 20u : 12u;
                    for (uint32_t i = 0; i < count && pos + entrySz <= buf.size(); ++i, pos += entrySz) {
                        ElstEntry e{};
                        if (ver == 1) {
                            e.segmentDuration = be64(buf.data() + pos);
                            e.mediaTime = static_cast<int64_t>(be64(buf.data() + pos + 8));
                        } else {
                            e.segmentDuration = be32(buf.data() + pos);
                            e.mediaTime = static_cast<int32_t>(be32(buf.data() + pos + 4));
                        }
                        cur->elst.push_back(e);
                    }
                }
            } else if (type == 0x74726578 && payloadSize >= 24 && payloadSize <= 1024) { // "trex"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    TrexDefaults tx{};
                    tx.trackId = be32(buf.data() + 4);
                    tx.defaultDur = be32(buf.data() + 12);
                    tx.defaultSize = be32(buf.data() + 16);
                    ctx.trex.push_back(tx);
                }
            } else if (type == 0x6d657461) { // "meta": ISO FullBox (+4 bájt) vagy ritka QuickTime konténer (+0)
                if (payloadSize >= 8) {
                    const uint64_t metaBody = file_.tell();
                    uint8_t peek[8] = {};
                    if (file_.read(peek, 8) == 8) {
                        const uint32_t t0 = be32(peek + 4);
                        const bool nonFull = (t0 == 0x68646c72 || t0 == 0x696c7374 || t0 == 0x6b657973);
                        file_.seek(metaBody + (nonFull ? 0 : 4), SEEK_SET);
                        walkMp4(nextBox, tracks, cur, ctx);
                    }
                }
            } else if (type == 0x6d646864 && cur && payloadSize >= 16 && payloadSize <= 1024) { // "mdhd"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint8_t ver = buf[0];
                    if (ver == 0 && buf.size() >= 16) cur->timescale = be32(buf.data() + 12);
                    else if (ver == 1 && buf.size() >= 24) cur->timescale = be32(buf.data() + 20);
                }
            } else if (type == 0x73747364 && cur && payloadSize >= 8 && payloadSize <= kMaxBoxRead) { // "stsd"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint32_t count = be32(buf.data() + 4);
                    size_t pos = 8;
                    for (uint32_t e = 0; e < count && pos + 8 <= buf.size(); ++e) {
                        const uint32_t entrySize = be32(buf.data() + pos);
                        const uint32_t fmt = be32(buf.data() + pos + 4);
                        if (entrySize < 8) break;
                        const size_t entryEnd = std::min(buf.size(), pos + static_cast<size_t>(entrySize));
                        if ((fmt == 0x616c6163 || fmt == 0x6d703461) && pos + 36 <= entryEnd) {
                            const uint16_t ver = be16(buf.data() + pos + 16);
                            const size_t hdrOff = (ver == 1) ? 52 : (ver == 2) ? 72 : 36;
                            if (fmt == 0x6d703461) {
                                cur->channels = be16(buf.data() + pos + 24);
                                cur->sampleRate = be32(buf.data() + pos + 32) >> 16;
                            }
                            if (pos + hdrOff < entryEnd) {
                                scanSampleEntryChildren(buf.data(), pos + hdrOff, entryEnd, fmt, *cur);
                            }
                            if (cur->codec == Codec::None && hdrOff != 36 && pos + 36 < entryEnd) {
                                scanSampleEntryChildren(buf.data(), pos + 36, entryEnd, fmt, *cur);
                            }
                        }
                        pos = entryEnd;
                    }
                }
            } else if (type == 0x73747473 && cur && payloadSize >= 8 && payloadSize <= kMaxBoxRead) { // "stts"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint32_t count = be32(buf.data() + 4);
                    size_t pos = 8;
                    for (uint32_t i = 0; i < count && pos + 8 <= buf.size(); ++i, pos += 8) {
                        cur->stts.push_back({ be32(buf.data() + pos), be32(buf.data() + pos + 4) });
                    }
                }
            } else if (type == 0x73747363 && cur && payloadSize >= 8 && payloadSize <= kMaxBoxRead) { // "stsc"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint32_t count = be32(buf.data() + 4);
                    size_t pos = 8;
                    for (uint32_t i = 0; i < count && pos + 12 <= buf.size(); ++i, pos += 12) {
                        cur->stsc.push_back({ be32(buf.data() + pos), be32(buf.data() + pos + 4), be32(buf.data() + pos + 8) });
                    }
                }
            } else if (type == 0x7374737a && cur && payloadSize >= 12 && payloadSize <= kMaxBoxRead) { // "stsz"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint32_t uniformSize = be32(buf.data() + 4);
                    const uint32_t count = be32(buf.data() + 8);
                    if (uniformSize != 0) {
                        if (count <= 20000000u) cur->sampleSizes.assign(count, uniformSize);
                    } else {
                        size_t pos = 12;
                        for (uint32_t i = 0; i < count && pos + 4 <= buf.size(); ++i, pos += 4) {
                            cur->sampleSizes.push_back(be32(buf.data() + pos));
                        }
                    }
                }
            } else if (type == 0x7374636f && cur && payloadSize >= 8 && payloadSize <= kMaxBoxRead) { // "stco"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint32_t count = be32(buf.data() + 4);
                    size_t pos = 8;
                    for (uint32_t i = 0; i < count && pos + 4 <= buf.size(); ++i, pos += 4) {
                        cur->chunkOffsets.push_back(be32(buf.data() + pos));
                    }
                }
            } else if (type == 0x636f3634 && cur && payloadSize >= 8 && payloadSize <= kMaxBoxRead) { // "co64"
                std::vector<uint8_t> buf(static_cast<size_t>(payloadSize));
                if (file_.read(buf.data(), buf.size()) == buf.size()) {
                    const uint32_t count = be32(buf.data() + 4);
                    size_t pos = 8;
                    for (uint32_t i = 0; i < count && pos + 8 <= buf.size(); ++i, pos += 8) {
                        cur->chunkOffsets.push_back(be64(buf.data() + pos));
                    }
                }
            } else if (type == 0x696c7374) {
                parseIlst(nextBox);
            }
            file_.seek(nextBox, SEEK_SET);
        }
    }

    bool parseMp4(uint64_t fileSize) {
        std::vector<Mp4Track> tracks;
        Mp4Context ctx;
        walkMp4(fileSize, tracks, nullptr, ctx);

        // Az első érvényes hang-sáv kiválasztása (ALAC vagy AAC, hagyományos stbl vagy töredezett moof)
        const Mp4Track* chosen = nullptr;
        for (const auto& trk : tracks) {
            const bool hasStbl = !trk.sampleSizes.empty() && !trk.chunkOffsets.empty() && !trk.stsc.empty();
            const bool hasFrag = !trk.fragPackets.empty();
            if (trk.codec != Codec::None && !trk.cookie.empty() && (hasStbl || hasFrag)) {
                chosen = &trk;
                break;
            }
        }
        if (!chosen) return false;

        codec_ = chosen->codec;
        movieTimescale_ = ctx.movieTimescale;
        trackTimescale_ = chosen->timescale;
        sampleRate_ = chosen->sampleRate;
        channels_ = chosen->channels;
        bitDepth_ = chosen->bitDepth;
        cookie_ = chosen->cookie;
        elst_ = chosen->elst;

        const auto& sampleSizes = chosen->sampleSizes;
        const auto& sttsTable = chosen->stts;
        const auto& stscTable = chosen->stsc;
        const auto& chunkOffsets = chosen->chunkOffsets;

        uint64_t currentFrame = 0;
        const uint32_t defaultDelta = (codec_ == Codec::Aac) ? 1024u : 4096u;
        if (!sampleSizes.empty() && !chunkOffsets.empty() && !stscTable.empty()) {
            std::vector<uint32_t> samplesPerChunk(chunkOffsets.size(), 0);
            for (size_t i = 0; i < stscTable.size(); ++i) {
                const uint32_t first = stscTable[i].firstChunk > 0 ? stscTable[i].firstChunk - 1 : 0;
                const uint32_t last = (i + 1 < stscTable.size() && stscTable[i + 1].firstChunk > 0)
                    ? (stscTable[i + 1].firstChunk - 1)
                    : static_cast<uint32_t>(chunkOffsets.size());
                for (uint32_t c = first; c < last && c < chunkOffsets.size(); ++c) {
                    samplesPerChunk[c] = stscTable[i].samplesPerChunk;
                }
            }

            std::vector<uint32_t> packetFrames;
            for (const auto& e : sttsTable) {
                if (packetFrames.size() + e.count > sampleSizes.size() + 64) break;
                packetFrames.insert(packetFrames.end(), e.count, e.delta);
            }

            size_t pktIdx = 0;
            packets_.reserve(sampleSizes.size() + chosen->fragPackets.size());
            for (size_t c = 0; c < chunkOffsets.size(); ++c) {
                uint64_t off = chunkOffsets[c];
                const uint32_t count = samplesPerChunk[c];
                for (uint32_t s = 0; s < count && pktIdx < sampleSizes.size(); ++s, ++pktIdx) {
                    Packet p;
                    p.fileOffset = off;
                    p.byteSize = sampleSizes[pktIdx];
                    p.frameCount = (pktIdx < packetFrames.size() && packetFrames[pktIdx] > 0) ? packetFrames[pktIdx] : defaultDelta;
                    p.startFrame = currentFrame;
                    currentFrame += p.frameCount;
                    off += p.byteSize;
                    packets_.push_back(p);
                }
            }
        }
        // Töredezett MP4 (moof/trun) csomagok hozzáfűzése
        for (const auto& fp : chosen->fragPackets) {
            Packet p = fp;
            if (p.frameCount == 0) p.frameCount = defaultDelta;
            p.startFrame = currentFrame;
            currentFrame += p.frameCount;
            packets_.push_back(p);
        }
        totalFrames_ = currentFrame;
        return !packets_.empty();
    }

    InFile file_;
    uint64_t fileSize_ = 0;
    Codec codec_ = Codec::None;
    ALACDecoder alac_;
    static constexpr uint32_t kMaxAlacFrames = 262144;    // a szabvány nem ad felső határt; ez 44,1 kHz-en kb. 6 s
    static constexpr uint32_t kMaxAlacSizeError = 4096;   // ennyi bájttal kisebb méretet javít a repairAlacSize
    static constexpr uint32_t kMaxAlacConsecErrors = 50;
    static constexpr size_t kMaxSilenceConcealFrames = 8192;
    uint32_t alacFrames_ = 0;             // egy ALAC-csomag legnagyobb hossza keretben (a fájl beállítása)
    uint32_t alacConsecErrors_ = 0;       // egymást követő hibás ALAC/AAC-csomagok száma
    static constexpr size_t kMaxXheLookBack = 1024;   // 44,1 kHz-en kb. 48 mp: a tekerés ideje korlátos marad
    static constexpr size_t kEldPreroll = 32;
    NeAACDecHandle aac_ = nullptr;
    std::unique_ptr<XaacFrames> xaac_;    // AAC-ELD és xHE-AAC; ilyenkor az aac_ üres
    bool dontUpsampleImplicitSbr_ = false;
    unsigned char aacSbrMode_ = NO_SBR;
    uint32_t aacDefaultFrames_ = 1024;
    uint32_t movieTimescale_ = 0;
    uint32_t trackTimescale_ = 0;
    uint32_t sampleRate_ = 0, channels_ = 0, bitDepth_ = 0;
    uint64_t totalFrames_ = 0, rawTotalFrames_ = 0;
    uint64_t aacDelay_ = 0, aacValidFrames_ = 0, skipStart_ = 0, leadSilenceFrames_ = 0;
    size_t aacPrimePackets_ = 0;
    std::vector<ElstEntry> elst_;
    std::vector<Packet> packets_;
    std::vector<uint8_t> cookie_;
    std::vector<uint8_t> inBuf_, pcmRaw_;
    std::vector<float> packetBuf_;        // az utoljára dekódolt csomag, bufFrames_ keret; olvasáskor a fader_ veszi át
    std::vector<double> packetWide_;      // ugyanez 32 bites ALAC-nál (wide_)
    bool wide_ = false;
    DualGapFader fader_;
    bool stopped_ = false;                // csonka fájl vagy túl sok hiba: tekerésig nincs több hang
    bool alacEndTag_ = false;             // volt már szabályos záró jel az ALAC-csomagok végén
    size_t currentPkt_ = 0;
    size_t bufFrames_ = 0;
    uint64_t currentFrame_ = 0;
    uint32_t artType_ = 0;
};

/**
 * Nyers ADTS AAC (.aac) fájlok dekódere FAAD2-vel (AAC-LC, HE-AAC / SBR, HE-AACv2 / PS), ID3v2 címke- és
 * borítóolvasással, valamint csomagalapú tekeréssel.
 */
class AdtsAacDecoder : public AudioDecoder {
public:
    ~AdtsAacDecoder() override { closeHandles(); }

    bool open(const std::string& path, bool probe = false, std::shared_ptr<ByteSource> src = nullptr) {
        if (!file_.open(path, std::move(src))) return false;
        if (!file_.seek(0, SEEK_END)) return false;
        const uint64_t fileSize = file_.tell();
        fileSize_ = fileSize;
        if (fileSize < 7) return false;
        file_.seek(0, SEEK_SET);

        // Opcionális ID3v2 címke a fájl elején
        uint64_t audioStart = 0;
        uint8_t id3Hdr[10] = {};
        if (fileSize >= 10 && file_.read(id3Hdr, 10) == 10 && std::memcmp(id3Hdr, "ID3", 3) == 0) {
            const uint32_t bodyLen = synchsafe(id3Hdr + 6);
            const uint32_t footer = (id3Hdr[5] & 0x10u) ? 10u : 0u;
            const uint64_t totalTag = 10ull + bodyLen + footer;
            if (totalTag <= fileSize && totalTag <= (16u << 20)) {
                std::vector<uint8_t> tagBuf(static_cast<size_t>(10ull + bodyLen));
                std::memcpy(tagBuf.data(), id3Hdr, 10);
                if (bodyLen == 0 || file_.read(tagBuf.data() + 10, bodyLen) == bodyLen) {
                    detail::parseId3v2(tagBuf.data(), tagBuf.size(), tags_);
                }
                audioStart = totalTag;
            }
        }
        detail::finalizeTags(tags_);

        // ADTS keretek indexelése (csak a fejlécek beolvasása, teljes dekódolás nélkül)
        if (!scanAdtsFrames(audioStart, fileSize)) return false;
        dontUpsampleImplicitSbr_ = false;
        if (!initAac()) return false;

        // Először implicit SBR engedélyezéssel vizsgáljuk az első csomagokat: ha valódi SBR van, marad;
        // ha csak felesleges duplázás (NO_SBR_UPSAMPLED), akkor kapcsoljuk be dontUpSampleImplicitSBR-t.
        uint32_t sr = 0, ch = 0;
        size_t pktFrames = 0;
        size_t firstIdx = 0;
        bool sawRealSbr = false;
        bool sawForcedUpsample = false;
        const size_t probeLim = std::min<size_t>(packets_.size(), 8);
        for (size_t i = 0; i < probeLim; ++i) {
            uint32_t psr = 0, pch = 0;
            size_t pf = 0;
            unsigned char sbr = NO_SBR;
            if (!decodePacket(i, &psr, &pch, &pf, &sbr)) continue;
            if (sbr == SBR_UPSAMPLED || sbr == SBR_DOWNSAMPLED) sawRealSbr = true;
            else if (sbr == NO_SBR_UPSAMPLED) sawForcedUpsample = true;
            if (pktFrames == 0 && pf > 0 && psr > 0 && pch > 0) {
                sr = psr; ch = pch; pktFrames = pf; firstIdx = i;
            }
        }
        if (!sawRealSbr && sawForcedUpsample) {
            dontUpsampleImplicitSbr_ = true;
            if (!initAac()) return false;
            sr = ch = 0; pktFrames = firstIdx = 0;
            for (size_t i = 0; i < probeLim; ++i) {
                if (decodePacket(i, &sr, &ch, &pktFrames) && pktFrames > 0 && sr > 0 && ch > 0) {
                    firstIdx = i;
                    break;
                }
            }
        }
        if (sr == 0 || ch == 0 || pktFrames == 0) return false;

        sampleRate_ = sr;
        channels_ = ch;
        primePackets_ = firstIdx;
        defaultFrames_ = static_cast<uint32_t>(pktFrames);
        uint64_t cur = 0;
        for (size_t i = 0; i < packets_.size(); ++i) {
            auto& p = packets_[i];
            if (i < primePackets_) {
                p.frameCount = 0;
                p.startFrame = 0;
                continue;
            }
            p.frameCount = static_cast<uint32_t>(pktFrames);
            p.startFrame = cur;
            cur += p.frameCount;
        }
        totalFrames_ = cur;

        if (probe) {
            closeHandles();
            return true;
        }
        fader_.configure(sampleRate_, channels_);
        return seek(0);
    }

    uint32_t sampleRate() const override { return sampleRate_; }
    uint32_t channels() const override { return channels_; }
    uint64_t totalFrames() const override { return totalFrames_; }
    float downmixGain() const override { return (channels_ >= 5) ? 0.32037724f : 1.0f; }
    bool fourChannelIsLrcCs() const override { return channels_ == 4; }

    size_t read(float* out, size_t frames) override {
        if (!file_ || currentFrame_ >= totalFrames_) return 0;
        const size_t limit = static_cast<size_t>(std::min<uint64_t>(frames, totalFrames_ - currentFrame_));
        const size_t got = fader_.read(out, limit, [this](GapFader::Block& b) { return loadBlock(b); });
        currentFrame_ += got;
        return got;
    }

    bool seek(uint64_t frame) override {
        if (!file_ || packets_.empty()) return false;
        stopped_ = false;
        fader_.reset();
        if (frame > totalFrames_) frame = totalFrames_;
        if (frame == totalFrames_) {
            currentPkt_ = packets_.size();
            currentFrame_ = frame;
            return true;
        }
        auto it = std::upper_bound(packets_.begin(), packets_.end(), frame,
            [](uint64_t f, const Packet& p) { return f < p.startFrame + p.frameCount; });
        if (it == packets_.end()) it = packets_.end() - 1;
        const size_t targetPkt = static_cast<size_t>(std::distance(packets_.begin(), it));

        const size_t preStart = (targetPkt > primePackets_ + 2) ? (targetPkt - 2) : 0;
        if (preStart == 0) {
            if (!initAac()) return false;
        } else {
            NeAACDecPostSeekReset(aac_, static_cast<long>(preStart + 2));
        }
        for (size_t p = preStart; p < targetPkt; ++p) {
            decodePacket(p);
        }
        if (!decodePacket(targetPkt)) return false;
        size_t nextPkt = targetPkt + 1;
        while (bufFrames_ == 0 && nextPkt < packets_.size()) {
            if (!decodePacket(nextPkt++)) break;
        }
        const uint64_t rel = frame > packets_[targetPkt].startFrame ? (frame - packets_[targetPkt].startFrame) : 0;
        fader_.start(packetBuf_, bufFrames_, false, static_cast<size_t>(std::min<uint64_t>(rel, bufFrames_)));
        currentPkt_ = nextPkt;
        currentFrame_ = frame;
        return true;
    }

private:
    struct Packet {
        uint64_t fileOffset = 0;
        uint32_t byteSize = 0;
        uint32_t frameCount = 0;
        uint64_t startFrame = 0;
    };

    /** A következő csomag, sérült csomag helyén korlátos csenddel; false: a fájl vége vagy túl sok egymást követő hiba. */
    bool loadBlock(GapFader::Block& b) {
        if (stopped_ || currentPkt_ >= packets_.size()) return false;
        const size_t idx = currentPkt_++;
        const Packet& pkt = packets_[idx];
        // Fizikai fájlcsonkulás (EOF, túlcsordulás nélkül): ne pótoljuk csenddel a hiányzó fájlvéget
        if (pkt.byteSize > 0 && (pkt.byteSize > fileSize_ || pkt.fileOffset > fileSize_ - pkt.byteSize)) { stopped_ = true; return false; }
        if (decodePacket(idx)) {
            consecErrors_ = 0;
        } else {
            if (++consecErrors_ >= kMaxConsecErrors) { stopped_ = true; return false; }
            size_t n = pkt.frameCount > 0 ? pkt.frameCount : defaultFrames_;
            if (n == 0) n = 1024;
            bufFrames_ = std::min<size_t>(n, kMaxSilenceConcealFrames);
            packetBuf_.assign(bufFrames_ * channels_, 0.0f);
            b.gap = true;
        }
        b.pcm.swap(packetBuf_);
        b.frames = bufFrames_;
        return true;
    }

    void closeHandles() {
        if (aac_) { NeAACDecClose(aac_); aac_ = nullptr; }
        file_.close();
    }

    static bool validAdtsHeader(const uint8_t h[7], uint32_t& frameLenOut) {
        if (h[0] != 0xFF || (h[1] & 0xF6u) != 0xF0u) return false;
        const uint8_t srIdx = (h[2] >> 2) & 0x0Fu;
        if (srIdx >= 13) return false;
        const uint32_t hdrLen = (h[1] & 0x01u) ? 7u : 9u;
        const uint32_t flen = (static_cast<uint32_t>(h[3] & 0x03u) << 11) |
                              (static_cast<uint32_t>(h[4]) << 3) |
                              (static_cast<uint32_t>(h[5] & 0xE0u) >> 5);
        if (flen < hdrLen) return false;
        frameLenOut = flen;
        return true;
    }

    bool scanAdtsFrames(uint64_t startOff, uint64_t fileSize) {
        // Első érvényes ADTS szinkron megkeresése (max 64 KB átugrása)
        uint64_t pos = startOff;
        const uint64_t searchLim = std::min<uint64_t>(fileSize, startOff + 65536ull);
        if (!file_.seek(pos, SEEK_SET)) return false;
        std::vector<uint8_t> probeBuf(static_cast<size_t>(searchLim - pos));
        if (probeBuf.size() < 7 || file_.read(probeBuf.data(), probeBuf.size()) != probeBuf.size()) return false;

        bool found = false;
        for (size_t i = 0; i + 7 <= probeBuf.size(); ++i) {
            uint32_t flen = 0;
            if (!validAdtsHeader(probeBuf.data() + i, flen)) continue;
            if (pos + i + flen > fileSize) continue;
            if (pos + i + flen == fileSize) {
                pos += i;
                found = true;
                break;
            }
            // Következő keret szinkronjának igazolása téves találat ellen
            if (i + flen + 7 <= probeBuf.size()) {
                uint32_t flen2 = 0;
                if (validAdtsHeader(probeBuf.data() + i + flen, flen2)) {
                    pos += i;
                    found = true;
                    break;
                }
            } else {
                uint8_t nextH[7] = {};
                if (file_.seek(pos + i + flen, SEEK_SET) && file_.read(nextH, 7) == 7) {
                    uint32_t flen2 = 0;
                    if (validAdtsHeader(nextH, flen2)) {
                        pos += i;
                        found = true;
                        break;
                    }
                }
            }
        }
        if (!found) return false;

        // Végigugrálás az ADTS kereteken
        packets_.clear();
        while (pos + 7 <= fileSize) {
            uint8_t h[7] = {};
            if (!file_.seek(pos, SEEK_SET) || file_.read(h, 7) != 7) break;
            uint32_t flen = 0;
            if (!validAdtsHeader(h, flen) || pos + flen > fileSize) break;
            packets_.push_back({ pos, flen, 1024, 0 });
            pos += flen;
            if (packets_.size() >= 2000000u) break;   // védelem
        }
        return !packets_.empty();
    }

    bool initAac() {
        if (aac_) { NeAACDecClose(aac_); aac_ = nullptr; }
        aac_ = NeAACDecOpen();
        if (!aac_) return false;
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(aac_);
        cfg->outputFormat = FAAD_FMT_FLOAT;
        cfg->downMatrix = 0;
        cfg->dontUpSampleImplicitSBR = dontUpsampleImplicitSbr_ ? 1 : 0;
        NeAACDecSetConfiguration(aac_, cfg);

        std::vector<uint8_t> initBuf;
        for (size_t i = 0; i < packets_.size() && initBuf.size() < 16384; ++i) {
            const auto& p = packets_[i];
            const size_t old = initBuf.size();
            initBuf.resize(old + p.byteSize);
            if (!file_.seek(p.fileOffset, SEEK_SET) ||
                file_.read(initBuf.data() + old, p.byteSize) != p.byteSize) {
                initBuf.resize(old);
                break;
            }
        }
        if (initBuf.size() < 7) return false;
        unsigned long sr = 0;
        unsigned char ch = 0;
        if (NeAACDecInit(aac_, initBuf.data(), static_cast<unsigned long>(initBuf.size()), &sr, &ch) < 0) {
            NeAACDecClose(aac_);
            aac_ = nullptr;
            return false;
        }
        return true;
    }

    bool decodePacket(size_t idx, uint32_t* outSr = nullptr, uint32_t* outCh = nullptr,
                      size_t* outFrames = nullptr, unsigned char* outSbr = nullptr) {
        if (idx >= packets_.size() || !file_ || !aac_) return false;
        const auto& pkt = packets_[idx];
        if (!file_.seek(pkt.fileOffset, SEEK_SET)) return false;
        inBuf_.resize(pkt.byteSize);
        if (file_.read(inBuf_.data(), pkt.byteSize) != pkt.byteSize) return false;

        NeAACDecFrameInfo fi{};
        void* pcm = NeAACDecDecode(aac_, &fi, inBuf_.data(), static_cast<unsigned long>(inBuf_.size()));
        if (fi.error != 0) return false;
        if (outSbr) *outSbr = fi.sbr;
        if (!pcm || fi.samples == 0 || fi.channels == 0) {
            bufFrames_ = 0;
            if (outFrames) *outFrames = 0;
            return true;
        }
        const size_t nFrames = fi.samples / fi.channels;
        if (channels_ > 0 && fi.channels != channels_) {
            std::vector<float> tmp(static_cast<const float*>(pcm), static_cast<const float*>(pcm) + fi.samples);
            if (fi.channels >= 3 && fi.channels <= 8) {
                reorderAacChannelsToWav(tmp.data(), nFrames, fi.channels, fi.channel_position);
            }
            packetBuf_.assign(nFrames * channels_, 0.0f);
            const size_t copyCh = std::min<size_t>(fi.channels, channels_);
            for (size_t f = 0; f < nFrames; ++f) {
                for (size_t c = 0; c < copyCh; ++c) packetBuf_[f * channels_ + c] = tmp[f * fi.channels + c];
                if (fi.channels == 1 && channels_ == 2) packetBuf_[f * 2 + 1] = tmp[f];
            }
        } else {
            const float* src = static_cast<const float*>(pcm);
            packetBuf_.assign(src, src + fi.samples);
            if (fi.channels >= 3 && fi.channels <= 8) {
                reorderAacChannelsToWav(packetBuf_.data(), nFrames, fi.channels, fi.channel_position);
            }
        }
        bufFrames_ = nFrames;
        if (outSr) *outSr = static_cast<uint32_t>(fi.samplerate);
        if (outCh) *outCh = fi.channels;
        if (outFrames) *outFrames = nFrames;
        return true;
    }

    InFile file_;
    uint64_t fileSize_ = 0;
    NeAACDecHandle aac_ = nullptr;
    static constexpr uint32_t kMaxConsecErrors = 50;
    static constexpr size_t kMaxSilenceConcealFrames = 8192;
    bool dontUpsampleImplicitSbr_ = false;
    uint32_t defaultFrames_ = 1024;
    uint32_t consecErrors_ = 0;
    uint32_t sampleRate_ = 0, channels_ = 0;
    uint64_t totalFrames_ = 0;
    size_t primePackets_ = 0;
    std::vector<Packet> packets_;
    std::vector<uint8_t> inBuf_;
    std::vector<float> packetBuf_;   // az utoljára dekódolt csomag, bufFrames_ keret; olvasáskor a fader_ veszi át
    GapFader fader_;
    bool stopped_ = false;           // csonka fájl vagy túl sok hiba: tekerésig nincs több hang
    size_t currentPkt_ = 0;
    size_t bufFrames_ = 0;
    uint64_t currentFrame_ = 0;
};

class OpusDecoder : public AudioDecoder {
public:
    ~OpusDecoder() override {
        if (of_) op_free(of_);
    }

    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        int err = 0;
        if (src) {
            cur_ = ByteCursor(std::move(src));
            static const OpusFileCallbacks io = {
                [](void* u, unsigned char* dst, int n) { return static_cast<int>(static_cast<ByteCursor*>(u)->read(dst, static_cast<size_t>(std::max(n, 0)))); },
                [](void* u, opus_int64 off, int whence) { return static_cast<ByteCursor*>(u)->seek(off, whence) ? 0 : -1; },
                [](void* u) { return static_cast<opus_int64>(static_cast<ByteCursor*>(u)->tell()); }, nullptr
            };
            of_ = op_open_callbacks(&cur_, &io, nullptr, 0, &err);
        } else {
            of_ = op_open_file(path.c_str(), &err);
        }
        if (!of_) return false;
        const OpusHead* head = op_head(of_, -1);
        if (!head || head->channel_count <= 0) return false;
        ch_ = static_cast<uint32_t>(head->channel_count);
        rate_ = 48000;
        const ogg_int64_t total = op_pcm_total(of_, -1);
        total_ = total > 0 ? static_cast<uint64_t>(total) : 0;

        const OpusTags* tags = op_tags(of_, -1);
        if (tags) {
            for (int i = 0; i < tags->comments; ++i) {
                if (tags->user_comments[i]) {
                    const int len = tags->comment_lengths[i];
                    detail::applyVorbisComment(tags->user_comments[i], len > 0 ? static_cast<size_t>(len) : std::strlen(tags->user_comments[i]), tags_);
                }
            }
        }
        detail::finalizeTags(tags_);
        return true;
    }

    uint32_t sampleRate() const override { return rate_; }
    uint32_t channels() const override { return ch_; }
    uint64_t totalFrames() const override { return total_; }

    size_t read(float* out, size_t frames) override {
        if (!of_ || frames == 0) return 0;
        size_t framesRead = 0;
        while (framesRead < frames) {
            const int want = static_cast<int>((frames - framesRead) * ch_);
            const int ret = op_read_float(of_, out + framesRead * ch_, want, nullptr);
            if (ret <= 0) break;
            framesRead += static_cast<size_t>(ret);
        }
        if (framesRead > 0 && ch_ >= 3 && ch_ <= 8) {
            detail::reorderChannelsToWav(out, framesRead, ch_, detail::ChannelOrder::Vorbis);
        }
        return framesRead;
    }

    bool seek(uint64_t frame) override {
        if (!of_) return false;
        return op_pcm_seek(of_, static_cast<ogg_int64_t>(frame)) == 0;
    }

private:
    ByteCursor cur_;
    OggOpusFile* of_ = nullptr;
    uint32_t rate_ = 48000, ch_ = 0;
    uint64_t total_ = 0;
};

class WavpackDecoder : public AudioDecoder {
public:
    WavpackDecoder() = default;
    ~WavpackDecoder() override {
        if (wpc_) WavpackCloseFile(wpc_);
    }

    bool open(const std::string& path, std::shared_ptr<ByteSource> src) {
        char error[80] = {0};
        // Ha a szám a memóriából szól (ByteSource), de a mellette lévő .wvc javítófájl létezik a lemezen,
        // fájlból nyitjuk meg, hogy a hibrid veszteségmentes javítás (.wvc) is működjön.
        auto hasCorrectionFile = [&]() -> bool {
            if (path.empty()) return false;
            for (const char* suf : { "c", "C" }) {
                if (FILE* f = openBinaryFile(path + suf)) {
                    std::fclose(f);
                    return true;
                }
            }
            return false;
        };
        int flags = OPEN_TAGS | OPEN_WVC;
#ifdef _WIN32
        flags |= OPEN_FILE_UTF8;
#endif
        if (src && !hasCorrectionFile()) {
            cur_ = ByteCursor(std::move(src));
            static WavpackStreamReader64 io = {
                [](void* u, void* dst, int32_t n) { return static_cast<int32_t>(static_cast<ByteCursor*>(u)->read(dst, static_cast<size_t>(std::max(n, 0)))); },
                nullptr, [](void* u) { return static_cast<int64_t>(static_cast<ByteCursor*>(u)->tell()); },
                [](void* u, int64_t pos) { return static_cast<ByteCursor*>(u)->seek(pos, SEEK_SET) ? 0 : -1; },
                [](void* u, int64_t d, int mode) { return static_cast<ByteCursor*>(u)->seek(d, mode) ? 0 : -1; },
                [](void* u, int c) { return static_cast<ByteCursor*>(u)->seek(-1, SEEK_CUR) ? c : EOF; },
                [](void* u) { return static_cast<int64_t>(static_cast<ByteCursor*>(u)->size()); }, [](void*) { return 1; }, nullptr, nullptr
            };
            wpc_ = WavpackOpenFileInputEx64(&io, &cur_, nullptr, error, flags, 0);
        } else {
            wpc_ = WavpackOpenFileInput(path.c_str(), error, flags, 0);
        }
        if (!wpc_) return false;

        ch_ = static_cast<uint32_t>(WavpackGetNumChannels(wpc_));
        rate_ = WavpackGetSampleRate(wpc_);
        aqWavpackKeepDamagedStart(wpc_);   // sérült első blokk: a szám eleje nem csúszhat el
        const int64_t total = WavpackGetNumSamples64(wpc_);
        total_ = total > 0 ? static_cast<uint64_t>(total) : 0;
        bytesPerSample_ = WavpackGetBytesPerSample(wpc_);
        bitsPerSample_ = WavpackGetBitsPerSample(wpc_);
        isFloat_ = (WavpackGetMode(wpc_) & MODE_FLOAT) != 0;

        readTags(wpc_, tags_);
        if (ch_ == 0 || rate_ == 0) return false;
        wide_ = exceedsFloat32(bitsPerSample(), isFloat_);
        // Egy adag legfeljebb egy blokk (a könyvtár szerint 131 072 keretig), sok csatornánál kevesebb: a puffer legfeljebb 16 MB
        maxSegment_ = std::clamp<uint32_t>((wide_ ? 2u << 20 : 4u << 20) / ch_, 1024, 131072);
        fader_.configure(rate_, ch_);
        return true;
    }

    uint32_t sampleRate() const override { return rate_; }
    uint32_t channels() const override { return ch_; }
    uint64_t totalFrames() const override { return total_; }

    size_t read(float* interleaved, size_t frames) override {
        if (!wpc_ || frames == 0) return 0;
        if (wide_) return readRounded(interleaved, frames);
        return fader_.of<float>().read(interleaved, frames, [this](auto& b) { return loadBlock<float>(b); });
    }
    bool wide() const override { return wide_; }
    size_t readWide(double* interleaved, size_t frames) override {
        if (!wide_ || frames == 0) return 0;
        return fader_.of<double>().read(interleaved, frames, [this](auto& b) { return loadBlock<double>(b); });
    }

    bool seek(uint64_t frame) override {
        if (!wpc_) return false;
        fader_.reset();
        const int r = aqWavpackSeek(wpc_, static_cast<int64_t>(frame));
        if (r == 0) return false;
        pos_ = frame;
        ended_ = r == 2;
        return true;
    }

private:
    /** A következő blokk, vagy a hiányzó / sérült blokk helyén csend. */
    template <class Sample>
    bool loadBlock(typename BasicGapFader<Sample>::Block& b) {
        int gap = 0;
        uint32_t n = 0;
        if (!ended_) {
            if (rawBuf_.empty()) rawBuf_.resize(static_cast<size_t>(maxSegment_) * ch_);
            n = aqWavpackReadSegment(wpc_, rawBuf_.data(), maxSegment_, &gap, &intactEnd_);
            if (n == 0) ended_ = true;
        }
        if (n == 0) {
            // Az utolsó blokk sérült: a szám hossza megmarad. A félbevágott fájl végét és a hosszú hiányt nem pótoljuk.
            if (total_ <= pos_ || total_ - pos_ > AQ_WAVPACK_MAX_GAP || std::strstr(WavpackGetErrorMessage(wpc_), "last block")) return false;
            n = static_cast<uint32_t>(std::min<uint64_t>(total_ - pos_, maxSegment_));
            gap = 1;
        }
        pos_ += n;
        b.frames = n;
        b.gap = gap != 0;
        const size_t totalSamples = static_cast<size_t>(n) * ch_;
        if (b.pcm.size() < totalSamples) b.pcm.resize(totalSamples);
        if (gap) std::fill_n(b.pcm.data(), totalSamples, Sample(0));
        else convert(b.pcm.data(), totalSamples);
        return true;
    }

    /** 25–32 bites egész: a könyvtár a 32 bites tartomány tetejére igazítva adja. */
    void convert(double* interleaved, size_t totalSamples) const {
        for (size_t i = 0; i < totalSamples; ++i) interleaved[i] = rawBuf_[i] / 2147483648.0;
    }

    void convert(float* interleaved, size_t totalSamples) const {
        if (isFloat_) {
            for (size_t i = 0; i < totalSamples; ++i) {
                int32_t v = rawBuf_[i];
                float f;
                std::memcpy(&f, &v, sizeof(float));
                interleaved[i] = f;
            }
        } else {
            float scale = 1.0f;
            if (bytesPerSample_ == 1) scale = 1.0f / 128.0f;
            else if (bytesPerSample_ == 2) scale = 1.0f / 32768.0f;
            else if (bytesPerSample_ == 3) scale = 1.0f / 8388608.0f;
            else if (bytesPerSample_ == 4) scale = 1.0f / 2147483648.0f;
            else if (bitsPerSample_ > 0 && bitsPerSample_ <= 32) scale = 1.0f / static_cast<float>(1ULL << (bitsPerSample_ - 1));

            for (size_t i = 0; i < totalSamples; ++i) {
                interleaved[i] = static_cast<float>(rawBuf_[i]) * scale;
            }
        }
    }

public:
    /** A címkék és a borító; a DSD-módú fájl is ezt használja (WavpackDsdRawSource). */
    static void readTags(WavpackContext* wpc_, TrackTags& tags_) {
        if (!wpc_) return;
        char buf[1024];
        auto getStr = [&](const char* item, std::string& out) {
            if (WavpackGetTagItem(wpc_, item, buf, sizeof(buf))) {
                out = buf;
            }
        };
        getStr("Title", tags_.title);
        getStr("Artist", tags_.artist);
        getStr("Album", tags_.album);
        getStr("AlbumArtist", tags_.albumArtist);
        if (tags_.albumArtist.empty()) getStr("Album Artist", tags_.albumArtist);

        std::string s;
        getStr("Track", s);
        if (!s.empty()) tags_.track = detail::leadingNumber(s);
        s.clear();
        getStr("Disc", s);
        if (!s.empty()) tags_.disc = detail::leadingNumber(s);
        s.clear();
        getStr("Year", s);
        if (s.empty()) getStr("Date", s);
        if (!s.empty()) tags_.year = detail::leadingNumber(s);
        s.clear();
        getStr("Genre", s);
        if (!s.empty()) tags_.genre = detail::normalizeGenre(s);
        for (const char* k : { "Lyrics", "UnsyncedLyrics", "SyncedLyrics" }) {
            const int len = WavpackGetTagItem(wpc_, k, nullptr, 0);   // a szöveg hosszabb lehet a közös puffernél
            if (len <= 0 || static_cast<size_t>(len) > lyrics::kMaxBytes) continue;
            std::string text(static_cast<size_t>(len) + 1, '\0');
            text.resize(static_cast<size_t>(std::max(0, WavpackGetTagItem(wpc_, k, text.data(), len + 1))));
            detail::applyLyrics(k, text, tags_);
        }
        // Ágyazott CUE: a rögzített pufferbe nem fér bele
        if (const int n = WavpackGetTagItem(wpc_, "Cuesheet", nullptr, 0); n > 0 && static_cast<size_t>(n) <= cue::kMaxBytes) {
            std::vector<char> c(static_cast<size_t>(n) + 1);
            if (WavpackGetTagItem(wpc_, "Cuesheet", c.data(), n + 1) == n) tags_.cueSheet.assign(c.data(), static_cast<size_t>(n));
        }
        for (const char* k : { "REPLAYGAIN_TRACK_GAIN", "REPLAYGAIN_TRACK_PEAK", "REPLAYGAIN_ALBUM_GAIN", "REPLAYGAIN_ALBUM_PEAK" }) {
            s.clear();
            getStr(k, s);
            if (!s.empty()) detail::applyReplayGain(k, s, tags_);
        }

        // Binary cover art (APEv2 "Cover Art (Front)")
        int binSize = WavpackGetBinaryTagItem(wpc_, "Cover Art (Front)", nullptr, 0);
        if (binSize > 0) {
            std::vector<char> binData(binSize);
            if (WavpackGetBinaryTagItem(wpc_, "Cover Art (Front)", binData.data(), binSize) == binSize) {
                int imgOffset = 0;
                for (int i = 0; i < binSize; ++i) {
                    if (binData[i] == 0) {
                        imgOffset = i + 1;
                        break;
                    }
                }
                if (imgOffset > 0 && imgOffset < binSize) {
                    tags_.art.assign(binData.data() + imgOffset, binSize - imgOffset);
                    if (tags_.art.size() >= 4 && reinterpret_cast<const uint8_t*>(tags_.art.data())[0] == 0xFF && reinterpret_cast<const uint8_t*>(tags_.art.data())[1] == 0xD8) {
                        tags_.artMime = "image/jpeg";
                    } else if (tags_.art.size() >= 8 && std::memcmp(tags_.art.data(), "\x89PNG\r\n\x1a\n", 8) == 0) {
                        tags_.artMime = "image/png";
                    } else {
                        tags_.artMime = "image/jpeg";
                    }
                }
            }
        }

        detail::finalizeTags(tags_);
    }

private:
    WavpackContext* wpc_ = nullptr;
    uint32_t rate_ = 0, ch_ = 0;
    uint64_t total_ = 0;
    int bytesPerSample_ = 0;
public:
    uint32_t bitsPerSample() const override { return bitsPerSample_ > 0 ? static_cast<uint32_t>(bitsPerSample_) : 0u; }

private:
    int bitsPerSample_ = 0;
    bool isFloat_ = false, wide_ = false;
    std::vector<int32_t> rawBuf_;
    DualGapFader fader_;
    uint32_t maxSegment_ = 0;
    int64_t intactEnd_ = -1;  // az adagokban olvasott, már ellenőrzött blokk vége
    uint64_t pos_ = 0;        // a könyvtárból eddig elkért hang vége
    bool ended_ = false;      // a könyvtárban nincs több ép blokk
    ByteCursor cur_;
};

// ---------------------------------------------------------------- Monkey's Audio (.ape)

/** Az üres mezők pótlása egy másik címkéből (a pontosabb címke az első). */
void fillMissingTags(TrackTags& t, TrackTags&& o) {
    for (auto [a, b] : { std::pair{ &t.title, &o.title }, { &t.artist, &o.artist }, { &t.album, &o.album }, { &t.albumArtist, &o.albumArtist },
                         { &t.genre, &o.genre }, { &t.lyrics, &o.lyrics }, { &t.lyricsSynced, &o.lyricsSynced }, { &t.cueSheet, &o.cueSheet } })
        if (a->empty()) *a = std::move(*b);
    for (auto [a, b] : { std::pair{ &t.track, &o.track }, { &t.disc, &o.disc }, { &t.year, &o.year } }) if (*a == 0) *a = *b;
    for (auto [a, b] : { std::pair{ &t.rgTrackGain, &o.rgTrackGain }, { &t.rgTrackPeak, &o.rgTrackPeak }, { &t.rgAlbumGain, &o.rgAlbumGain }, { &t.rgAlbumPeak, &o.rgAlbumPeak } })
        if (std::isnan(*a)) *a = *b;
    if (t.art.empty()) { t.art = std::move(o.art); t.artMime = std::move(o.artMime); }
}

/** APEv2 címke a fájl végén (end: a lábléc utáni hely). Tételenként olvas; a túl nagy és az ismeretlen bináris tételt átugorja. */
void readApeV2(InFile& in, uint64_t end, TrackTags& t) {
    const auto u32 = [](const uint8_t* p) { return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); };
    uint8_t foot[32];
    if (end < 32 || !in.seek(end - 32, SEEK_SET) || in.read(foot, 32) != 32 || std::memcmp(foot, "APETAGEX", 8) != 0) return;
    const uint64_t size = u32(foot + 12), stop = end - 32;
    if (size < 32 || size > end) return;
    uint32_t artType = 0;
    uint64_t pos = end - size;
    for (uint32_t i = 0, n = std::min(u32(foot + 16), 1024u); i < n && pos + 10 < stop; ++i) {
        uint8_t head[8 + 256];
        if (!in.seek(pos, SEEK_SET)) return;
        const size_t got = in.read(head, static_cast<size_t>(std::min<uint64_t>(sizeof(head), stop - pos)));
        const uint8_t* nul = got > 8 ? static_cast<const uint8_t*>(std::memchr(head + 8, 0, got - 8)) : nullptr;
        if (!nul) return;
        const uint64_t len = u32(head);
        const uint32_t kind = (u32(head + 4) >> 1) & 3;             // 0: UTF-8 szöveg, 1: bináris, 2: hivatkozás
        std::string key(reinterpret_cast<const char*>(head + 8), static_cast<size_t>(nul - head - 8));
        const uint64_t at = pos + static_cast<uint64_t>(nul + 1 - head);
        if (len > stop - at) return;
        pos = at + len;
        for (char& c : key) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const bool cover = kind == 1 && key.rfind("COVER ART", 0) == 0;
        if (len == 0 || (!cover && kind != 0) || len > (cover ? kMaxArtBytes + 1024 : std::max<uint64_t>(lyrics::kMaxBytes, cue::kMaxBytes))) continue;
        std::string v(static_cast<size_t>(len), '\0');
        if (!in.seek(at, SEEK_SET) || in.read(v.data(), v.size()) != v.size()) return;
        if (!cover) {
            v.resize(std::min(v.size(), v.find('\0')));             // több érték közül az első, mint a WavPacknél
            if (key == "TRACK") key = "TRACKNUMBER";
            else if (key == "DISC") key = "DISCNUMBER";
            const std::string c = key + "=" + v;
            detail::applyVorbisComment(c.data(), c.size(), t);
            continue;
        }
        // Leírás (fájlnév), nulla bájt, kép
        const size_t z = v.find('\0');
        const std::string img = z == std::string::npos ? v : v.substr(z + 1);
        const char* mime = img.rfind("\x89PNG", 0) == 0 ? "image/png" : img.rfind("GIF8", 0) == 0 ? "image/gif" :
                           img.size() > 12 && img.compare(0, 4, "RIFF") == 0 && img.compare(8, 4, "WEBP") == 0 ? "image/webp" : "image/jpeg";
        offerArt(t, artType, key == "COVER ART (FRONT)" ? 3 : 0, mime, reinterpret_cast<const uint8_t*>(img.data()), img.size());
    }
}

/**
 * Monkey's Audio. A hang csak akkor adható ki, ha a kerete a végéig ép (ellenőrző összeg), egy keret viszont a legerősebb fokozaton
 * 27 másodperc is lehet. Ezért a következő keret a mostani lejátszása közben, apránként készül el: így a terhelés egyenletes.
 */
class ApeDecoder : public AudioDecoder {
public:
    bool open(const std::string& path, bool probe, std::shared_ptr<ByteSource> src) {
        if (!file_.open(path, std::move(src)) || !file_.seek(0, SEEK_END)) return false;
        const uint64_t size = file_.tell();
        reader_ = ape::FrameReader::open([this](uint64_t off, void* dst, size_t n) { return file_.seek(off, SEEK_SET) ? file_.read(dst, n) : size_t(0); }, size);
        if (!reader_) return false;
        const auto& i = reader_->info();
        total_ = i.totalBlocks;
        fader_.configure(i.sampleRate, i.channels);
        readTags(size);
        return probe || prime();
    }

    uint32_t sampleRate() const override { return reader_->info().sampleRate; }
    uint32_t channels() const override { return reader_->info().channels; }
    uint32_t bitsPerSample() const override { return reader_->info().bitsPerSample; }
    uint64_t totalFrames() const override { return total_; }

    size_t read(float* out, size_t frames) override { return wide() ? readRounded(out, frames) : readAs(out, frames); }
    bool wide() const override { return exceedsFloat32(bitsPerSample(), reader_->info().isFloat); }
    size_t readWide(double* out, size_t frames) override { return wide() ? readAs(out, frames) : 0; }

    bool seek(uint64_t frame) override {
        if (frame > total_) return false;
        const uint32_t per = reader_->info().blocksPerFrame;
        const uint32_t k = static_cast<uint32_t>(std::min<uint64_t>(frame / per, reader_->info().frames - 1));
        if (cur_.index != k) {
            if (next_.index != k) start(k);
            finishNext();
            std::swap(cur_, next_);
            next_.index = kNone;
        }
        if (next_.index != k + 1) start(k + 1);
        // Az átmenet a tekerés helyétől függetlenül ugyanaz: a darab a hely előtt kezdődik
        const uint32_t off = static_cast<uint32_t>(frame - uint64_t(k) * per);
        handed_ = off - std::min(off, kChunk);
        fader_.reset();
        if (wide()) startFrom<double>(off);
        else startFrom<float>(off);
        pos_ = frame;
        return true;
    }

private:
    static constexpr uint32_t kNone = UINT32_MAX;
    static constexpr uint32_t kChunk = 8192;   // ennyi mintás darabokban megy tovább (legalább az átmenet hossza)

    template <class Sample>
    size_t readAs(Sample* out, size_t frames) {
        if (cur_.index == kNone && !prime()) return 0;              // csak a címkékért nyitott fájlból is lehet olvasni
        const size_t n = fader_.of<Sample>().read(out, frames, [this](auto& b) { return loadBlock<Sample>(b); });
        pos_ += n;
        if (n > 0) workAhead(n);
        return n;
    }
    template <class Sample>
    void startFrom(uint32_t off) {
        const uint32_t from = handed_;
        typename BasicGapFader<Sample>::Block b;
        if (takeChunk<Sample>(b)) fader_.of<Sample>().start(b.pcm, b.frames, b.gap, off - from);
    }

    struct Frame {
        std::vector<uint8_t> raw;
        uint32_t index = kNone, blocks = 0;
        bool ready = false, gap = false;
    };

    void start(uint32_t index) {
        next_.index = index < reader_->info().frames ? index : kNone;
        next_.ready = false;
        next_.raw.clear();
        if (next_.index == kNone) return;
        next_.blocks = reader_->frameBlocks(index);
        reader_->begin(index);
    }
    void stepNext(uint32_t blocks) {
        const auto s = reader_->step(std::max<uint32_t>(blocks, 1), next_.raw);
        if (s == ape::FrameReader::Step::More) return;
        next_.ready = true;
        next_.gap = s == ape::FrameReader::Step::Bad;
    }
    void finishNext() { while (next_.index != kNone && !next_.ready) stepNext(1u << 20); }

    /** Az első keret; ha sérült, a következő pár közt kell ép: különben ez nem lejátszható fájl. */
    bool prime() {
        start(0);
        finishNext();
        std::swap(cur_, next_);
        handed_ = 0;
        bool ok = !cur_.gap;
        for (uint32_t k = 1; !ok && k < std::min<uint32_t>(reader_->info().frames, 5); ++k) {
            start(k);
            finishNext();
            ok = !next_.gap;
        }
        if (ok && next_.index != 1) start(1);
        if (!ok) cur_.index = kNone;
        return ok;
    }

    /** A következő keret annyival halad, hogy a mostani vége előtt kész legyen. */
    void workAhead(size_t played) {
        if (next_.index == kNone || next_.ready || cur_.index == kNone) return;
        const uint64_t end = uint64_t(cur_.index) * reader_->info().blocksPerFrame + cur_.blocks, margin = 2 * uint64_t(kChunk);
        const uint64_t left = end > pos_ + margin ? end - pos_ - margin : 1;
        const uint64_t need = next_.blocks - std::min<uint64_t>(next_.blocks, next_.raw.size() / reader_->info().blockAlign);
        stepNext(static_cast<uint32_t>(std::min<uint64_t>(need, std::max<uint64_t>(played * 2, need * played / left + 1))));
    }

    template <class Sample>
    bool loadBlock(typename BasicGapFader<Sample>::Block& b) {
        if (cur_.index == kNone) return false;
        if (handed_ >= cur_.blocks) {
            if (next_.index == kNone) return false;
            finishNext();
            // Félbevágott fájl utolsó, csonka kerete: itt véget ér a szám, a végét nem pótoljuk csenddel
            if (next_.gap && reader_->info().truncated && next_.index + 1 == reader_->info().frames) return false;
            std::swap(cur_, next_);
            handed_ = 0;
            start(cur_.index + 1);
        }
        return takeChunk<Sample>(b);
    }

    template <class Sample>
    bool takeChunk(typename BasicGapFader<Sample>::Block& b) {
        const uint32_t left = cur_.blocks - std::min(handed_, cur_.blocks), n = left <= 2 * kChunk ? left : kChunk;
        if (n == 0) return false;
        const auto& i = reader_->info();
        const size_t count = size_t(n) * i.channels;
        if (b.pcm.size() < count) b.pcm.resize(count);
        b.frames = n;
        b.gap = cur_.gap;
        if (cur_.gap) std::fill_n(b.pcm.data(), count, Sample(0));
        else convert(cur_.raw.data() + size_t(handed_) * i.blockAlign, b.pcm.data(), count);
        handed_ += n;
        return true;
    }

    void convert(const uint8_t* p, double* out, size_t count) const {   // 32 bites egész
        for (size_t k = 0; k < count; ++k, p += 4) { int32_t v; std::memcpy(&v, p, 4); out[k] = v / 2147483648.0; }
    }
    void convert(const uint8_t* p, float* out, size_t count) const {    // legfeljebb 24 bites egész vagy lebegőpontos
        const auto& i = reader_->info();
        if (i.isFloat) { std::memcpy(out, p, count * 4); return; }
        switch (i.bitsPerSample) {
        case 8: for (size_t k = 0; k < count; ++k) out[k] = static_cast<float>(int(p[k]) - 128) / 128.0f; break;
        case 16: for (size_t k = 0; k < count; ++k, p += 2) out[k] = static_cast<float>(static_cast<int16_t>(p[0] | (p[1] << 8))) / 32768.0f; break;
        default:   // 24
            for (size_t k = 0; k < count; ++k, p += 3)
                out[k] = static_cast<float>(static_cast<int32_t>((uint32_t(p[0]) << 8) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 24)) >> 8) / 8388608.0f;
        }
    }

    /** APEv2 a fájl végén, utána ID3v2 az elején, végül ID3v1: a későbbi csak a hiányzó mezőket adja. */
    void readTags(uint64_t size) {
        uint8_t v1[128] = {};
        const bool hasV1 = size >= 128 && file_.seek(size - 128, SEEK_SET) && file_.read(v1, 128) == 128 && std::memcmp(v1, "TAG", 3) == 0;
        readApeV2(file_, hasV1 ? size - 128 : size, tags_);
        uint8_t h[10];
        if (file_.seek(0, SEEK_SET) && file_.read(h, 10) == 10 && std::memcmp(h, "ID3", 3) == 0) {
            std::vector<uint8_t> b(static_cast<size_t>(std::min<uint64_t>({ size, 10 + uint64_t(synchsafe(h + 6)), 2 * uint64_t(kMaxArtBytes) })));
            if (file_.seek(0, SEEK_SET) && file_.read(b.data(), b.size()) == b.size()) {
                TrackTags t;
                detail::parseId3v2(b.data(), b.size(), t);
                fillMissingTags(tags_, std::move(t));
            }
        }
        if (hasV1) {
            TrackTags t;
            t.title = id3Text(0, v1 + 3, 30);
            t.artist = id3Text(0, v1 + 33, 30);
            t.album = id3Text(0, v1 + 63, 30);
            t.year = detail::leadingNumber(id3Text(0, v1 + 93, 4));
            if (v1[125] == 0) t.track = v1[126];
            t.genre = detail::id3v1Genre(v1[127]);
            fillMissingTags(tags_, std::move(t));
        }
        detail::finalizeTags(tags_);
    }

    InFile file_;
    std::unique_ptr<ape::FrameReader> reader_;
    DualGapFader fader_;
    Frame cur_, next_;          // cur_: ép (vagy csenddel pótolt) kész keret; next_: a következő, készülőben
    uint32_t handed_ = 0;       // a cur_ ennyi mintája ment már tovább az átmenetkezelőnek
    uint64_t total_ = 0, pos_ = 0;
};
// ---------------------------------------------------------------- DSD (.dsf / .dff)

class FileDsdRawSource final : public dsd::DsdRawSource {
public:
    ~FileDsdRawSource() override {
        if (dstDec_) aq_dst_decoder_destroy(dstDec_);
    }

    bool open(const std::string& path, std::string& error, bool probe = false, std::shared_ptr<ByteSource> source = nullptr) {
        if (!fp_.open(path, std::move(source))) {
            error = "A DSD fájl nem nyitható meg.";
            return false;
        }
        if (!seekAbs(0) || seekEnd() < 0) {
            error = "A DSD fájlméret nem kérdezhető le.";
            return false;
        }
        const uint64_t fsize = fileSize_;
        const std::string ext = lowerExt(path);
        dsd::DsdFileInfo info{};
        const bool ok = (ext == "dff")
                            ? dsd::parseDsdiffHeader(&FileDsdRawSource::readAtCb, this, fsize, info, error)
                            : dsd::parseDsfHeader(&FileDsdRawSource::readAtCb, this, fsize, info, error);
        if (!ok) return false;
        if (info.isDst) {
            dstMode_ = true;
            dstInfo_ = info;
            dstTotalChannelBytes_ = (info.sampleCount + 7ULL) / 8ULL;
            if (!probe && !initDst(error)) return false;
            return true;
        }
        if (!stream_.init(info, &FileDsdRawSource::readAtCb, this)) {
            error = "A DSD folyam nem inicializálható.";
            return false;
        }
        return true;
    }

    bool readBytesAt(uint64_t offset, void* dst, size_t len) {
        if (!fp_) return false;
        if (!seekAbs(offset)) return false;
        return len == 0 || fp_.read(dst, len) == len;
    }

    const dsd::DsdFileInfo& info() const override { return dstMode_ ? dstInfo_ : stream_.info(); }
    uint64_t totalChannelBytes() const override { return dstMode_ ? dstTotalChannelBytes_ : stream_.totalChannelBytes(); }
    size_t read(uint8_t* dstInterleavedMsb, size_t channelBytes) override {
        if (dstMode_) return readDst(dstInterleavedMsb, channelBytes);
        return stream_.readChannelBytes(dstInterleavedMsb, channelBytes);
    }
    bool seekByte(uint64_t chByteOffset) override {
        if (dstMode_) {
            if (!dstDec_) {
                std::string dummy;
                if (!initDst(dummy)) return false;
            }
            dstBytePos_ = std::min(chByteOffset, dstTotalChannelBytes_);
            return true;
        }
        return stream_.seekByte(chByteOffset);
    }

private:
    struct DstFrameSpan {
        uint64_t offset = 0;
        uint32_t length = 0;
    };

    static constexpr uint32_t kMaxDstFrameBytes = 4u << 20; // 4 MB felső korlát egyetlen DST-keretre

    bool initDst(std::string& error) {
        if (dstDec_) return true;
        dstDec_ = aq_dst_decoder_create(dstInfo_.channels, dstInfo_.dsdSampleRate, dstInfo_.dstFrameRate);
        if (!dstDec_) {
            error = "A DST-dekóder nem inicializálható.";
            return false;
        }
        dstFrameBytesPerCh_ = aq_dst_bytes_per_channel(dstDec_);
        if (dstFrameBytesPerCh_ == 0) {
            error = "Érvénytelen DST keretméret.";
            return false;
        }

        const uint64_t dstStart = dstInfo_.dataOffset;
        const uint64_t dstEnd = dstInfo_.dataOffset + dstInfo_.dataBytes;
        dstFrames_.clear();

        // 1. Opcionális DSTI keretindex használata, ha jelen van és érvényes [DFF Section 3.6]
        constexpr uint32_t kMaxIndexFrames = 4000000u; // ~14,8 óra @ 75 fps
        if (dstInfo_.dstIndexOffset > 0 && dstInfo_.dstFrameCount > 0 &&
            dstInfo_.dstFrameCount <= kMaxIndexFrames &&
            dstInfo_.dstIndexBytes >= static_cast<uint64_t>(dstInfo_.dstFrameCount) * 12ULL) {
            const size_t idxBytes = static_cast<size_t>(dstInfo_.dstFrameCount) * 12u;
            std::vector<uint8_t> idxBuf(idxBytes);
            if (readBytesAt(dstInfo_.dstIndexOffset, idxBuf.data(), idxBytes)) {
                const uint64_t off0 = dsd::readBe64(idxBuf.data());
                uint64_t hdrShift = 0;
                bool indexOk = false;
                uint8_t tag[4]{};
                if (off0 >= dstStart + 12 && readBytesAt(off0 - 12, tag, 4) && dsd::tagEq(tag, "DSTF")) {
                    hdrShift = 0;
                    indexOk = true;
                } else if (off0 >= dstStart && off0 + 12 <= dstEnd &&
                           readBytesAt(off0, tag, 4) && dsd::tagEq(tag, "DSTF")) {
                    hdrShift = 12;
                    indexOk = true;
                }
                if (indexOk) {
                    dstFrames_.reserve(dstInfo_.dstFrameCount);
                    for (uint32_t i = 0; i < dstInfo_.dstFrameCount; ++i) {
                        const uint8_t* e = idxBuf.data() + static_cast<size_t>(i) * 12u;
                        const uint64_t off = dsd::readBe64(e) + hdrShift;
                        const uint32_t len = dsd::readBe32(e + 8);
                        if (off < dstStart || off > dstEnd || static_cast<uint64_t>(len) > dstEnd - off) {
                            indexOk = false;
                            break;
                        }
                        dstFrames_.push_back({off, len});
                    }
                    if (!indexOk) dstFrames_.clear();
                }
            }
        }

        // 2. Ha nincs (vagy hibás) a DSTI index, a DST chunk alchunkjainak bejárása (FRTE, DSTF, DSTC)
        if (dstFrames_.empty()) {
            dstFrames_.reserve(std::min<uint32_t>(dstInfo_.dstFrameCount, kMaxIndexFrames));
            uint64_t pos = dstStart;
            while (pos + 12 <= dstEnd) {
                uint8_t subHdr[12]{};
                if (!readBytesAt(pos, subHdr, sizeof(subHdr))) break;
                const uint64_t subSize = dsd::readBe64(subHdr + 4);
                const uint64_t subOff = pos + 12;
                if (subSize > dstEnd - subOff) break;
                const uint64_t subNext = subOff + subSize + (subSize & 1ULL);
                if (dsd::tagEq(subHdr, "DSTF")) {
                    const uint32_t len = (subSize <= kMaxDstFrameBytes) ? static_cast<uint32_t>(subSize) : 0u;
                    dstFrames_.push_back({subOff, len});
                }
                if (subNext <= pos) break;
                pos = subNext;
            }
        }

        if (dstFrames_.empty()) {
            error = "Nem található DST-keret (DSTF) a DSDIFF fájlban.";
            return false;
        }

        dstTotalChannelBytes_ = static_cast<uint64_t>(dstFrames_.size()) * static_cast<uint64_t>(dstFrameBytesPerCh_);
        dstInfo_.dstFrameCount = static_cast<uint32_t>(dstFrames_.size());
        dstInfo_.sampleCount = dstTotalChannelBytes_ * 8ULL;
        dstDecodedBuf_.resize(dstFrameBytesPerCh_ * dstInfo_.channels);
        dstCachedFrame_ = UINT64_MAX;
        dstBytePos_ = 0;
        dstErrLogCount_ = 0;
        return true;
    }

    size_t readDst(uint8_t* dstInterleavedMsb, size_t requestedBytes) {
        if (!dstDec_) {
            std::string dummy;
            if (!initDst(dummy)) return 0;
        }
        if (dstBytePos_ >= dstTotalChannelBytes_ || requestedBytes == 0) return 0;
        const size_t avail = static_cast<size_t>(std::min<uint64_t>(requestedBytes, dstTotalChannelBytes_ - dstBytePos_));
        const uint32_t ch = dstInfo_.channels;
        size_t done = 0;

        while (done < avail) {
            const uint64_t cur = dstBytePos_ + done;
            const uint64_t frameIdx = cur / dstFrameBytesPerCh_;
            const size_t inFrame = static_cast<size_t>(cur % dstFrameBytesPerCh_);
            const size_t take = std::min(avail - done, dstFrameBytesPerCh_ - inFrame);

            if (dstCachedFrame_ != frameIdx) {
                bool decodedOk = false;
                int decErr = -1;
                uint32_t pktLen = 0;
                if (frameIdx < dstFrames_.size()) {
                    const DstFrameSpan& sp = dstFrames_[static_cast<size_t>(frameIdx)];
                    pktLen = sp.length;
                    if (sp.length > 1 && sp.length <= kMaxDstFrameBytes) {
                        dstPacketBuf_.resize(sp.length);
                        if (readBytesAt(sp.offset, dstPacketBuf_.data(), sp.length)) {
                            decErr = aq_dst_decode_frame(dstDec_, dstPacketBuf_.data(), sp.length,
                                                         dstDecodedBuf_.data(), dstDecodedBuf_.size());
                            decodedOk = (decErr == 0);
                        }
                    }
                }
                if (!decodedOk) {
                    // Hibás vagy csonka DST-keret: csenddel pótoljuk, és a nem valós idejű szálon naplózzuk
                    std::memset(dstDecodedBuf_.data(), dsd::kDsdSilenceByte, dstDecodedBuf_.size());
                    if (dstErrLogCount_ < 10) {
                        ++dstErrLogCount_;
                        std::fprintf(stderr,
                                     "[aqulify] DST-keret dekódolási hiba (keret=%llu, méret=%u, kód=%d) — csenddel pótolva\n",
                                     static_cast<unsigned long long>(frameIdx), pktLen, decErr);
                    }
                }
                dstCachedFrame_ = frameIdx;
            }

            std::memcpy(dstInterleavedMsb + done * ch, dstDecodedBuf_.data() + inFrame * ch, take * ch);
            done += take;
        }
        dstBytePos_ += done;
        return done;
    }

    static bool readAtCb(void* ctx, uint64_t offset, void* dst, size_t len) {
        return static_cast<FileDsdRawSource*>(ctx)->readBytesAt(offset, dst, len);
    }

    bool seekAbs(uint64_t off) { return fp_.seek(off, SEEK_SET); }

    int64_t seekEnd() {
        if (!fp_.seek(0, SEEK_END)) return -1;
        fileSize_ = fp_.tell();
        fp_.seek(0, SEEK_SET);
        return static_cast<int64_t>(fileSize_);
    }

    InFile fp_;
    uint64_t fileSize_ = 0;
    dsd::DsdRawStream stream_;

    // DST-tömörített DSDIFF állapot (a dekóder-/olvasószálon használva, nem a valós idejű szálon)
    bool dstMode_ = false;
    dsd::DsdFileInfo dstInfo_{};
    AqDstDecoder* dstDec_ = nullptr;
    size_t dstFrameBytesPerCh_ = 0;
    uint64_t dstTotalChannelBytes_ = 0;
    uint64_t dstBytePos_ = 0;
    uint64_t dstCachedFrame_ = UINT64_MAX;
    uint32_t dstErrLogCount_ = 0;
    std::vector<DstFrameSpan> dstFrames_;
    std::vector<uint8_t> dstPacketBuf_;
    std::vector<uint8_t> dstDecodedBuf_;
};

/**
 * DSD-módú WavPack (.wv) nyers bitfolyama, ugyanazon a felületen, mint a DSF / DSDIFF: így a PCM-átalakítás, a DoP és a natív DSD
 * útja közös velük. A könyvtár a bájtokat mindig MSB-first sorrendben adja, akármi volt az eredeti fájl.
 * Sérült vagy hiányzó blokk helyén DSD-csend van, a hossz megmarad.
 */
class WavpackDsdRawSource final : public dsd::DsdRawSource {
public:
    ~WavpackDsdRawSource() override {
        if (wpc_) WavpackCloseFile(wpc_);
    }

    /** false és üres error: a fájl nem DSD-módú WavPack. */
    bool open(const std::string& path, std::string& error, bool probe, std::shared_ptr<ByteSource> source) {
        if (!file_.open(path, std::move(source))) return false;
        static WavpackStreamReader64 io = {
            [](void* u, void* dst, int32_t n) { return static_cast<int32_t>(static_cast<InFile*>(u)->read(dst, static_cast<size_t>(std::max(n, 0)))); },
            nullptr, [](void* u) { return static_cast<int64_t>(static_cast<InFile*>(u)->tell()); },
            [](void* u, int64_t pos) { return pos >= 0 && static_cast<InFile*>(u)->seek(static_cast<uint64_t>(pos), SEEK_SET) ? 0 : -1; },
            [](void* u, int64_t d, int mode) { return static_cast<InFile*>(u)->seek(static_cast<uint64_t>(d), mode) ? 0 : -1; },
            [](void* u, int c) { return static_cast<InFile*>(u)->seek(static_cast<uint64_t>(-1), SEEK_CUR) ? c : EOF; },
            [](void* u) {
                auto* f = static_cast<InFile*>(u);
                const uint64_t at = f->tell();
                const int64_t size = f->seek(0, SEEK_END) ? static_cast<int64_t>(f->tell()) : 0;
                f->seek(at, SEEK_SET);
                return size;
            },
            [](void*) { return 1; }, nullptr, nullptr
        };
        char why[80] = {};
        wpc_ = WavpackOpenFileInputEx64(&io, &file_, nullptr, why, OPEN_TAGS | OPEN_DSD_NATIVE, 0);
        if (!wpc_) {
            if (startsWithDsdBlock()) error = "A WavPack-fájl DSD-tömörítése ismeretlen vagy sérült.";
            return false;
        }
        if (!aqWavpackIsDsd(wpc_)) return false;
        if (WavpackGetMode(wpc_) & MODE_HYBRID) {
            error = "A hibrid (veszteséges) DSD-módú WavPack nem támogatott.";
            return false;
        }
        aqWavpackKeepDamagedStart(wpc_);   // sérült első blokk: a szám eleje nem csúszhat el

        info_.container = dsd::ContainerType::Dsdiff;   // ugyanaz az elrendezés: bájtonként váltakozó csatornák, MSB-first
        info_.bitsPerSample = 8;
        const int channels = WavpackGetNumChannels(wpc_);
        if (channels < 1 || channels > 8) {
            error = "Érvénytelen csatornaszám a DSD-módú WavPack-fájlban.";
            return false;
        }
        info_.channels = static_cast<uint32_t>(channels);
        info_.dsdSampleRate = WavpackGetNativeSampleRate(wpc_);
        if (!dsd::resolveDsdRates(info_.dsdSampleRate, info_.pcmSampleRate, info_.dopSampleRate)) {
            error = "Nem támogatott DSD mintavételi frekvencia a WavPack-fájlban.";
            return false;
        }
        const int64_t total = WavpackGetNumSamples64(wpc_);
        if (total <= 0) {
            error = "A DSD-módú WavPack-fájl hossza ismeretlen.";
            return false;
        }
        total_ = static_cast<uint64_t>(total);
        if (!probe) trimMissingEnd();
        info_.sampleCount = total_ * 8u;
        return true;
    }

    void readTags(TrackTags& tags) const { WavpackDecoder::readTags(wpc_, tags); }

    const dsd::DsdFileInfo& info() const override { return info_; }
    uint64_t totalChannelBytes() const override { return total_; }
    bool seekByte(uint64_t chByteOffset) override {
        pos_ = std::min(chByteOffset, total_);
        return true;
    }

    size_t read(uint8_t* dstInterleavedMsb, size_t channelBytes) override {
        const uint32_t ch = info_.channels;
        size_t done = 0;
        while (done < channelBytes && pos_ < total_) {
            if (pos_ < segStart_ || pos_ - segStart_ >= segLen_) loadSegment();
            const size_t at = static_cast<size_t>(pos_ - segStart_);
            const size_t take = std::min(channelBytes - done, segLen_ - at);
            std::memcpy(dstInterleavedMsb + done * ch, seg_.data() + at * ch, take * ch);
            done += take;
            pos_ += take;
        }
        return done;
    }

private:
    // A könyvtár fejlécellenőrzése ennél hosszabb blokkot nem fogad el: egy blokk mindig egyben jön ki, ezért ha a végén derül ki,
    // hogy hibás (ellenőrző összeg), semmi nem szólt még belőle
    static constexpr uint32_t kMaxSegment = 3u << 16;
    static constexpr uint64_t kNowhere = UINT64_MAX;

    /** A pos_ helyétől a következő blokk (hátraléka), vagy ha nincs ott ép adat, csend. A hossza legalább 1. */
    void loadSegment() {
        const uint32_t ch = info_.channels;
        const size_t values = static_cast<size_t>(kMaxSegment) * ch;
        if (raw_.empty()) {
            raw_.resize(values);
            seg_.resize(values);
        }
        if (libPos_ != pos_) libPos_ = aqWavpackSeek(wpc_, static_cast<int64_t>(pos_)) == 1 ? pos_ : kNowhere;
        int gap = 0;
        uint64_t n = libPos_ == pos_ ? aqWavpackReadSegment(wpc_, raw_.data(), kMaxSegment, &gap, nullptr) : 0;
        if (n > 0) {
            libPos_ += n;
        } else {                        // a könyvtár a hosszú hiánynál megáll: a következő adagnál újra megkeressük a helyünket
            n = kMaxSegment;
            gap = 1;
            libPos_ = kNowhere;
        }
        segStart_ = pos_;
        segLen_ = static_cast<size_t>(std::min(n, total_ - pos_));
        if (gap) std::fill_n(seg_.data(), segLen_ * ch, dsd::kDsdSilenceByte);
        else std::transform(raw_.begin(), raw_.begin() + static_cast<std::ptrdiff_t>(segLen_ * ch), seg_.begin(), [](int32_t v) { return static_cast<uint8_t>(v); });
    }

    /** Félbevágott fájlnál a fejléc szerinti hossz helyett a meglévő hangé; a sérült utolsó blokk helye viszont megmarad. */
    void trimMissingEnd() {
        const auto soundFrom = [this](uint64_t at) { return aqWavpackSeek(wpc_, static_cast<int64_t>(at)) == 1; };
        if (soundFrom(total_ - 1)) return;
        uint64_t last = 0, none = total_ - 1;   // last: innen még van ép blokk; none: innen már nincs
        while (none - last > 1) {
            const uint64_t mid = last + (none - last) / 2;
            (soundFrom(mid) ? last : none) = mid;
        }
        bool cut = total_ - none > AQ_WAVPACK_MAX_GAP;
        if (!cut && soundFrom(last)) {          // rövid hiány: félbevágott vagy csak sérült az utolsó blokk?
            std::vector<int32_t> tmp(info_.channels);
            int gap = 0;
            while (aqWavpackReadSegment(wpc_, tmp.data(), 1, &gap, nullptr) > 0) {}
            cut = std::strstr(WavpackGetErrorMessage(wpc_), "last block") != nullptr;
        }
        if (cut) total_ = none;
    }

    /** Az első hangot tartalmazó blokk fejléce szerint DSD-módú-e (a hibaüzenethez, ha a könyvtár nem nyitotta meg). */
    bool startsWithDsdBlock() {
        std::vector<uint8_t> b(1u << 16);
        if (!file_.seek(0, SEEK_SET)) return false;
        b.resize(file_.read(b.data(), b.size()));
        for (size_t i = 0; i + 32 <= b.size(); ++i)
            if (std::memcmp(&b[i], "wvpk", 4) == 0 && dsd::readLe32(&b[i + 20]) != 0) return (dsd::readLe32(&b[i + 24]) & 0x80000000u) != 0;
        return false;
    }

    InFile file_;
    WavpackContext* wpc_ = nullptr;
    dsd::DsdFileInfo info_{};
    uint64_t total_ = 0, pos_ = 0;       // bájt / csatorna
    uint64_t libPos_ = kNowhere;         // a könyvtár helye
    uint64_t segStart_ = 0;
    size_t segLen_ = 0;
    std::vector<int32_t> raw_;
    std::vector<uint8_t> seg_;           // a kibontott blokk: a visszalépő olvasás (szélminta, tekerés) ebből megy
};

} // namespace

namespace detail {
void parseId3v2(const uint8_t* data, size_t size, TrackTags& out);
void finalizeTags(TrackTags& t);
} // namespace detail

namespace {

class DsdDecoder final : public AudioDecoder {
public:
    bool open(const std::string& path, std::string& error, bool probe = false, std::shared_ptr<ByteSource> source = nullptr) {
        auto src = std::make_unique<FileDsdRawSource>();
        if (!src->open(path, error, probe, std::move(source))) return false;

        const dsd::DsdFileInfo info = src->info();
        if (info.channels == 0 || info.pcmSampleRate == 0 || info.dsdSampleRate < info.pcmSampleRate) {
            error = "Érvénytelen DSD folyamparaméterek.";
            return false;
        }
        const uint32_t decim = info.dsdSampleRate / info.pcmSampleRate;
        totalFrames_ = info.sampleCount / decim;

        // DSF-nél a fájl végi ID3v2 blokk beolvasása a meglévő parseId3v2 segéddel [DSF Section 2.4]
        if (info.container == dsd::ContainerType::Dsf && info.metadataOffset > 0 && info.metadataMaxBytes >= 10) {
            const size_t metaLen = static_cast<size_t>(std::min<uint64_t>(info.metadataMaxBytes, 16u << 20));
            std::vector<uint8_t> id3(metaLen);
            if (src->readBytesAt(info.metadataOffset, id3.data(), metaLen)) {
                detail::parseId3v2(id3.data(), id3.size(), tags_);
                detail::finalizeTags(tags_);
            }
        }

        raw_ = std::move(src);
        if (!probe) {
            if (!conv_.init(info.dsdSampleRate, info.pcmSampleRate, info.channels)) {
                error = "A DSD→PCM szűrő inicializálása sikertelen.";
                return false;
            }
            detectEdgeSilence();
            seek(0);
        }
        return true;
    }

    bool openSacdTrack(const std::string& isoPath, uint32_t trackNo, std::string& error, bool probe = false) {
        sacd::SacdTrackInfo trInfo{};
        auto src = sacd::openSacdIsoTrack(isoPath, trackNo, &trInfo, error);
        if (!src) return false;

        const dsd::DsdFileInfo info = src->info();
        if (info.channels == 0 || info.pcmSampleRate == 0 || info.dsdSampleRate < info.pcmSampleRate) {
            error = "Érvénytelen SACD DSD folyamparaméterek.";
            return false;
        }
        const uint32_t decim = info.dsdSampleRate / info.pcmSampleRate;
        totalFrames_ = info.sampleCount / decim;

        tags_.title = trInfo.title;
        tags_.artist = trInfo.artist;
        tags_.album = trInfo.album;
        tags_.albumArtist = trInfo.albumArtist;
        tags_.genre = trInfo.genre;
        tags_.track = static_cast<int>(trInfo.trackNumber);
        tags_.disc = trInfo.disc;
        tags_.year = trInfo.year;
        detail::finalizeTags(tags_);

        raw_ = std::move(src);
        if (!probe) {
            if (!conv_.init(info.dsdSampleRate, info.pcmSampleRate, info.channels)) {
                error = "A DSD→PCM szűrő inicializálása sikertelen.";
                return false;
            }
            detectEdgeSilence();
            seek(0);
        }
        return true;
    }

    /** DSD-módú WavPack (.wv). false és üres error: a fájl nem ilyen. */
    bool openWavpack(const std::string& path, std::string& error, bool probe, std::shared_ptr<ByteSource> source) {
        auto src = std::make_unique<WavpackDsdRawSource>();
        if (!src->open(path, error, probe, std::move(source))) return false;
        const dsd::DsdFileInfo info = src->info();
        totalFrames_ = info.sampleCount / (info.dsdSampleRate / info.pcmSampleRate);
        src->readTags(tags_);
        raw_ = std::move(src);
        if (!probe) {
            if (!conv_.init(info.dsdSampleRate, info.pcmSampleRate, info.channels)) {
                error = "A DSD→PCM szűrő inicializálása sikertelen.";
                return false;
            }
            detectEdgeSilence();
            seek(0);
        }
        return true;
    }

    uint32_t sampleRate() const override { return raw_ ? raw_->info().pcmSampleRate : 0; }
    uint32_t channels() const override { return raw_ ? raw_->info().channels : 0; }
    uint32_t dsdSampleRate() const override { return raw_ ? raw_->info().dsdSampleRate : 0; }
    uint64_t totalFrames() const override { return totalFrames_; }

    size_t read(float* interleaved, size_t frames) override {
        if (!raw_ || pcmPos_ >= totalFrames_ || frames == 0) return 0;
        const uint32_t ch = raw_->info().channels;
        const size_t step = conv_.bytesPerPcmFrame();
        const uint64_t totalRaw = raw_->totalChannelBytes();
        const size_t todo = static_cast<size_t>(std::min<uint64_t>(frames, totalFrames_ - pcmPos_));

        size_t done = 0;
        while (done < todo) {
            const size_t chunk = std::min<size_t>(todo - done, 2048u);
            const size_t needBytes = chunk * step;
            tmpBytes_.resize(needBytes * ch);
            size_t got = 0;
            if (rawReadPos_ < totalRaw) {
                const size_t canRead = static_cast<size_t>(std::min<uint64_t>(needBytes, totalRaw - rawReadPos_));
                got = raw_->read(tmpBytes_.data(), canRead);
                if (lastByteValidBits_ != 0 && got > 0 && rawReadPos_ + got == totalRaw) {
                    maskPartialLastByte(tmpBytes_.data() + (got - 1u) * ch, ch);
                }
            }
            if (got < needBytes) {
                const uint64_t padBase = (rawReadPos_ + got >= totalRaw)
                                             ? (rawReadPos_ + got - totalRaw + (lastByteValidBits_ ? 1ULL : 0ULL))
                                             : 0ULL;
                fillTailSilence(tmpBytes_.data() + got * ch, needBytes - got, ch, padBase);
            }
            rawReadPos_ += needBytes;
            conv_.process(tmpBytes_.data(), chunk, interleaved + done * ch);
            done += chunk;
            pcmPos_ += chunk;
        }
        return done;
    }

    bool seek(uint64_t frame) override {
        if (!raw_ || frame > totalFrames_) return false;
        const uint32_t ch = raw_->info().channels;
        const uint32_t step = conv_.bytesPerPcmFrame();
        const uint32_t pre = conv_.preRollBytes();
        const uint32_t post = conv_.postRollBytes();
        const uint64_t totalRaw = raw_->totalChannelBytes();

        conv_.resetWithPattern(headPat0_.data());
        const int64_t centerByte = static_cast<int64_t>(frame) * static_cast<int64_t>(step);
        const int64_t winStart = centerByte - static_cast<int64_t>(pre);
        const int64_t winEnd = centerByte + static_cast<int64_t>(post) - static_cast<int64_t>(step);

        if (winStart < 0) {
            const int64_t preSil = std::min<int64_t>(-winStart, winEnd - winStart);
            if (preSil > 0) {
                conv_.pushRepeatedPattern(headPat0_.data(), headPat1_.data(),
                                          static_cast<uint32_t>(preSil),
                                          static_cast<uint64_t>(winStart) & 1ULL);
            }
        }
        const uint64_t fileStart = (winStart > 0) ? static_cast<uint64_t>(winStart) : 0ULL;
        const uint64_t fileWantEnd = (winEnd > 0) ? static_cast<uint64_t>(winEnd) : 0ULL;
        const uint64_t availEnd = std::min(fileWantEnd, totalRaw);

        if (availEnd > fileStart) {
            const size_t toRead = static_cast<size_t>(availEnd - fileStart);
            tmpBytes_.resize(toRead * ch);
            raw_->seekByte(fileStart);
            const size_t got = raw_->read(tmpBytes_.data(), toRead);
            if (lastByteValidBits_ != 0 && got > 0 && fileStart + got == totalRaw) {
                maskPartialLastByte(tmpBytes_.data() + (got - 1u) * ch, ch);
            }
            if (got > 0) conv_.pushBytesOnly(tmpBytes_.data(), got);
            if (got < toRead) {
                conv_.pushRepeatedPattern(tailPat0_.data(), tailPat1_.data(),
                                          static_cast<uint32_t>(toRead - got),
                                          lastByteValidBits_ ? 1ULL : 0ULL);
            }
        }
        if (fileWantEnd > availEnd) {
            const uint64_t padBase = (availEnd >= totalRaw)
                                         ? (availEnd - totalRaw + (lastByteValidBits_ ? 1ULL : 0ULL))
                                         : 0ULL;
            conv_.pushRepeatedPattern(tailPat0_.data(), tailPat1_.data(),
                                      static_cast<uint32_t>(fileWantEnd - availEnd),
                                      padBase & 1ULL);
        }

        raw_->seekByte(std::min(fileWantEnd, totalRaw));
        rawReadPos_ = fileWantEnd;
        pcmPos_ = frame;
        return true;
    }

private:
    static int popcount8(uint8_t b) {
        int n = 0;
        for (int i = 0; i < 8; ++i) n += (b >> i) & 1;
        return n;
    }

    /** A fájl elején és végén lévő saját csendminta felismerése csatornánként (kattanásmentes szélkezelés). */
    void detectEdgeSilence() {
        const uint32_t ch = raw_->info().channels;
        const uint64_t totalRaw = raw_->totalChannelBytes();
        lastByteValidBits_ = static_cast<uint32_t>(raw_->info().sampleCount & 7ULL);
        headPat0_.assign(ch, dsd::kDsdSilenceByte);
        headPat1_.assign(ch, dsd::kDsdSilenceByte);
        tailPat0_.assign(ch, dsd::kDsdSilenceByte);
        tailPat1_.assign(ch, dsd::kDsdSilenceByte);
        if (totalRaw == 0) return;

        // 1. Fájl eleji szélminta
        const size_t nHead = static_cast<size_t>(std::min<uint64_t>(4ULL, totalRaw));
        std::vector<uint8_t> buf(nHead * ch);
        raw_->seekByte(0);
        const size_t gotHead = raw_->read(buf.data(), nHead);
        if (gotHead >= 1) {
            for (uint32_t c = 0; c < ch; ++c) {
                const uint8_t b0 = buf[c];
                if (gotHead >= 4 &&
                    buf[c] == buf[2u * ch + c] && buf[ch + c] == buf[3u * ch + c] &&
                    buf[c] != buf[ch + c] &&
                    popcount8(buf[c]) + popcount8(buf[ch + c]) == 8) {
                    headPat0_[c] = buf[c];
                    headPat1_[c] = buf[ch + c];
                } else if (popcount8(b0) == 4) {
                    headPat0_[c] = headPat1_[c] = b0;
                } else {
                    const uint8_t sil = (b0 & 0x80u) ? 0xAAu : 0x55u;
                    headPat0_[c] = headPat1_[c] = sil;
                }
            }
        }

        // 2. Fájl végi szélminta (az utolsó teljes bájtok alapján)
        const uint64_t fullBytes = (lastByteValidBits_ == 0) ? totalRaw : (totalRaw > 0 ? totalRaw - 1ULL : 0ULL);
        if (fullBytes > 0) {
            const size_t nTail = static_cast<size_t>(std::min<uint64_t>(4ULL, fullBytes));
            buf.resize(nTail * ch);
            raw_->seekByte(fullBytes - nTail);
            const size_t gotTail = raw_->read(buf.data(), nTail);
            if (gotTail >= 1) {
                for (uint32_t c = 0; c < ch; ++c) {
                    const uint8_t last = buf[(gotTail - 1u) * ch + c];
                    if (gotTail >= 4 &&
                        buf[(gotTail - 4u) * ch + c] == buf[(gotTail - 2u) * ch + c] &&
                        buf[(gotTail - 3u) * ch + c] == buf[(gotTail - 1u) * ch + c] &&
                        buf[(gotTail - 2u) * ch + c] != last &&
                        popcount8(buf[(gotTail - 2u) * ch + c]) + popcount8(last) == 8) {
                        tailPat0_[c] = buf[(gotTail - 2u) * ch + c];
                        tailPat1_[c] = last;
                    } else if (popcount8(last) == 4) {
                        tailPat0_[c] = tailPat1_[c] = last;
                    } else {
                        const uint8_t sil = (last & 0x01u) ? 0x55u : 0xAAu;
                        tailPat0_[c] = tailPat1_[c] = sil;
                    }
                }
            }
        }
    }

    /** Részleges utolsó bájt (sampleCount % 8 != 0) kitöltetlen bitjeinek cseréje a fájl saját csendmintájára. */
    void maskPartialLastByte(uint8_t* lastFrameBytes, uint32_t ch) const {
        const uint8_t keepMask = static_cast<uint8_t>(0xFFu << (8u - lastByteValidBits_));
        const uint8_t fillMask = static_cast<uint8_t>(~keepMask);
        for (uint32_t c = 0; c < ch; ++c) {
            lastFrameBytes[c] = static_cast<uint8_t>((lastFrameBytes[c] & keepMask) | (tailPat0_[c] & fillMask));
        }
    }

    void fillTailSilence(uint8_t* dst, size_t byteFrames, uint32_t ch, uint64_t startPhase) const {
        for (size_t i = 0; i < byteFrames; ++i) {
            const uint8_t* pat = (((startPhase + i) & 1ULL) == 0ULL) ? tailPat0_.data() : tailPat1_.data();
            std::memcpy(dst + i * ch, pat, ch);
        }
    }

    std::unique_ptr<dsd::DsdRawSource> raw_;
    dsd::DsdToPcmConverter conv_;
    uint64_t totalFrames_ = 0;
    uint64_t pcmPos_ = 0;
    uint64_t rawReadPos_ = 0;
    uint32_t lastByteValidBits_ = 0;
    std::vector<uint8_t> headPat0_, headPat1_;
    std::vector<uint8_t> tailPat0_, tailPat1_;
    std::vector<uint8_t> tmpBytes_;
};

} // namespace

namespace detail {

bool applyReplayGain(const std::string& key, const std::string& value, TrackTags& t) {
    std::string k = key;
    for (char& ch : k) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    const char* v = value.c_str();
    char* end = nullptr;
    const double x = std::strtod(v, &end);   // "-6.54 dB" -> -6.54; „0.988” -> 0.988
    if (end == v || !std::isfinite(x)) return k.rfind("REPLAYGAIN_", 0) == 0 || k.rfind("R128_", 0) == 0;
    if (k == "REPLAYGAIN_TRACK_GAIN") t.rgTrackGain = static_cast<float>(x);
    else if (k == "REPLAYGAIN_TRACK_PEAK") t.rgTrackPeak = static_cast<float>(x);
    else if (k == "REPLAYGAIN_ALBUM_GAIN") t.rgAlbumGain = static_cast<float>(x);
    else if (k == "REPLAYGAIN_ALBUM_PEAK") t.rgAlbumPeak = static_cast<float>(x);
    // Opus (RFC 7845): Q7.8 egész, a -23 LUFS-hoz; a ReplayGain referenciája -18 LUFS, ezért +5 dB.
    // A REPLAYGAIN_* címke elsőbbséget kap, ha mindkettő megvan.
    else if (k == "R128_TRACK_GAIN") { if (std::isnan(t.rgTrackGain)) t.rgTrackGain = static_cast<float>(x / 256.0 + 5.0); }
    else if (k == "R128_ALBUM_GAIN") { if (std::isnan(t.rgAlbumGain)) t.rgAlbumGain = static_cast<float>(x / 256.0 + 5.0); }
    else return false;
    return true;
}

bool applyLyrics(const std::string& key, const std::string& value, TrackTags& t) {
    std::string k;   // nagybetűvel, szóköz és aláhúzás nélkül ("UNSYNCED LYRICS" is előfordul)
    for (char ch : key)
        if (ch != ' ' && ch != '_') k += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (k == "SYNCEDLYRICS") offerLyrics(t.lyricsSynced, value);
    else if (k == "LYRICS" || k == "UNSYNCEDLYRICS") offerLyrics(t.lyrics, value);
    else return false;
    return true;
}

void applyVorbisComment(const char* c, size_t len, TrackTags& t) {
    const char* eq = static_cast<const char*>(std::memchr(c, '=', len));
    if (!eq) return;
    const size_t keyLen = static_cast<size_t>(eq - c);
    const std::string value(eq + 1, len - keyLen - 1);
    auto is = [&](const char* key) { return keyLen == std::strlen(key) && startsWithNoCase(c, len, key); };
    if (is("TITLE") && t.title.empty()) t.title = value;
    else if (is("ARTIST") && t.artist.empty()) t.artist = value;
    else if ((is("ALBUMARTIST") || is("ALBUM ARTIST")) && t.albumArtist.empty()) t.albumArtist = value;
    else if (is("ALBUM") && t.album.empty()) t.album = value;
    else if (is("TRACKNUMBER") && t.track == 0) t.track = leadingNumber(value);
    else if (is("DISCNUMBER") && t.disc == 0) t.disc = leadingNumber(value);
    else if ((is("DATE") || is("YEAR")) && t.year == 0) t.year = leadingNumber(value);
    else if (is("GENRE") && t.genre.empty()) t.genre = normalizeGenre(value);
    else if (is("CUESHEET") && t.cueSheet.empty()) { if (value.size() <= cue::kMaxBytes) t.cueSheet = value; }
    else if (applyReplayGain(std::string(c, keyLen), value, t)) {}
    else if (applyLyrics(std::string(c, keyLen), value, t)) {}
    else if (is("METADATA_BLOCK_PICTURE")) {
        const std::vector<uint8_t> raw = base64Decode(value.data(), value.size());
        std::string mime, bytes;
        uint32_t type = 0, kept = t.art.empty() ? 0 : 3;   // a már meglévő borítót csak előlap írhatja felül
        if (parseFlacPicture(raw.data(), raw.size(), mime, bytes, type))
            offerArt(t, kept, type, mime, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    }
}

void finalizeTags(TrackTags& t) {
    if (t.artist.empty()) t.artist = t.albumArtist;
}

std::string id3v1Genre(int n) {
    // Az ID3v1 szabvány 80 műfaja (0–79); a többi szám nem szabványos
    static const char* const kGenres[80] = {
        "Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop", "Jazz", "Metal",
        "New Age", "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock", "Techno", "Industrial",
        "Alternative", "Ska", "Death Metal", "Pranks", "Soundtrack", "Euro-Techno", "Ambient", "Trip-Hop", "Vocal",
        "Jazz+Funk", "Fusion", "Trance", "Classical", "Instrumental", "Acid", "House", "Game", "Sound Clip", "Gospel",
        "Noise", "AlternRock", "Bass", "Soul", "Punk", "Space", "Meditative", "Instrumental Pop", "Instrumental Rock",
        "Ethnic", "Gothic", "Darkwave", "Techno-Industrial", "Electronic", "Pop-Folk", "Eurodance", "Dream",
        "Southern Rock", "Comedy", "Cult", "Gangsta", "Top 40", "Christian Rap", "Pop/Funk", "Jungle",
        "Native American", "Cabaret", "New Wave", "Psychadelic", "Rave", "Showtunes", "Trailer", "Lo-Fi", "Tribal",
        "Acid Punk", "Acid Jazz", "Polka", "Retro", "Musical", "Rock & Roll", "Hard Rock" };
    return n >= 0 && n < 80 ? kGenres[n] : std::string();
}

std::string normalizeGenre(const std::string& raw) {
    // ID3v2: "(17)", "(17)Rock" (a zárójel utáni szöveg a pontosítás), "17", "(RX)" / "(CR)"; Vorbis: szöveg
    std::string s = raw;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
    size_t a = 0;
    while (a < s.size() && s[a] == ' ') ++a;
    s.erase(0, a);
    auto numeric = [](const std::string& x) {
        return !x.empty() && x.size() <= 3 && std::all_of(x.begin(), x.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    if (!s.empty() && s[0] == '(') {
        const size_t close = s.find(')');
        if (close != std::string::npos) {
            const std::string inner = s.substr(1, close - 1), rest = s.substr(close + 1);
            if (!rest.empty() && rest[0] != '(') return rest;
            if (numeric(inner)) return id3v1Genre(std::stoi(inner));
            if (inner == "RX") return "Remix";
            if (inner == "CR") return "Cover";
        }
    }
    if (numeric(s)) return id3v1Genre(std::stoi(s));
    return s;
}

int leadingNumber(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    int v = 0, digits = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < 9; ++i, ++digits) v = v * 10 + (s[i] - '0');
    return v;
}

bool parseFlacPicture(const uint8_t* p, size_t n, std::string& mime, std::string& bytes, uint32_t& type) {
    size_t pos = 0;
    auto u32 = [&](uint32_t& v) { if (pos + 4 > n) return false; v = be32(p + pos); pos += 4; return true; };
    uint32_t mimeLen = 0, descLen = 0, w, h, d, cols, dataLen = 0;
    if (!u32(type) || !u32(mimeLen) || pos + mimeLen > n) return false;
    mime.assign(reinterpret_cast<const char*>(p + pos), mimeLen);
    pos += mimeLen;
    if (!u32(descLen) || pos + descLen > n) return false;
    pos += descLen;
    if (!u32(w) || !u32(h) || !u32(d) || !u32(cols) || !u32(dataLen) || pos + dataLen > n) return false;
    bytes.assign(reinterpret_cast<const char*>(p + pos), dataLen);
    return true;
}

void parseId3v2(const uint8_t* data, size_t size, TrackTags& t) {
    if (size < 10 || std::memcmp(data, "ID3", 3) != 0) return;
    const uint8_t ver = data[3], flags = data[5];
    if (ver < 2 || ver > 4) return;
    size_t end = std::min<size_t>(size, 10 + synchsafe(data + 6));
    // Az egész címkére kiterjedő „unsynchronisation”: a 0xFF után beszúrt 0x00 bájtok eltávolítása
    std::vector<uint8_t> buf;
    const uint8_t* p = data;
    if (flags & 0x80) {
        buf.reserve(end);
        for (size_t i = 0; i < end; ++i) {
            buf.push_back(data[i]);
            if (data[i] == 0xFF && i + 1 < end && data[i + 1] == 0x00) ++i;
        }
        p = buf.data();
        end = buf.size();
    }
    size_t pos = 10;
    if ((flags & 0x40) && ver >= 3 && pos + 4 <= end)   // kiterjesztett fejléc
        pos += ver == 4 ? synchsafe(p + pos) : be32(p + pos) + 4;
    uint32_t artType = 0;
    const size_t hdr = ver == 2 ? 6 : 10;
    while (pos + hdr <= end) {
        char id[5] = {};
        size_t fsize;
        uint16_t fflags = 0;
        if (ver == 2) {
            std::memcpy(id, p + pos, 3);
            fsize = (size_t(p[pos + 3]) << 16) | (size_t(p[pos + 4]) << 8) | p[pos + 5];
        } else {
            std::memcpy(id, p + pos, 4);
            fsize = ver == 4 ? synchsafe(p + pos + 4) : be32(p + pos + 4);
            fflags = static_cast<uint16_t>((p[pos + 8] << 8) | p[pos + 9]);
        }
        if (id[0] == 0) break;   // kitöltés
        pos += hdr;
        if (fsize == 0 || pos + fsize > end) break;
        const uint8_t* f = p + pos;
        size_t fn = fsize;
        pos += fsize;
        // tömörített / titkosított keret: kihagyjuk; adathossz-jelző (v2.4) és csoportazonosító (v2.3) átugrása
        if (ver == 4) {
            if (fflags & 0x000C) continue;
            if (fflags & 0x0040) { if (fn < 1) continue; ++f; --fn; }
            if (fflags & 0x0001) { if (fn < 4) continue; f += 4; fn -= 4; }
        } else if (ver == 3) {
            if (fflags & 0x00C0) continue;
            if (fflags & 0x0020) { if (fn < 1) continue; ++f; --fn; }
        }
        const std::string sid = id;
        if (fn < 1) continue;
        if (sid == "TIT2" || sid == "TT2") { if (t.title.empty()) t.title = id3Text(f[0], f + 1, fn - 1); }
        else if (sid == "TPE1" || sid == "TP1") { if (t.artist.empty()) t.artist = id3Text(f[0], f + 1, fn - 1); }
        else if (sid == "TPE2" || sid == "TP2") { if (t.albumArtist.empty()) t.albumArtist = id3Text(f[0], f + 1, fn - 1); }
        else if (sid == "TALB" || sid == "TAL") { if (t.album.empty()) t.album = id3Text(f[0], f + 1, fn - 1); }
        else if (sid == "TRCK" || sid == "TRK") { if (!t.track) t.track = leadingNumber(id3Text(f[0], f + 1, fn - 1)); }
        else if (sid == "TPOS" || sid == "TPA") { if (!t.disc) t.disc = leadingNumber(id3Text(f[0], f + 1, fn - 1)); }
        else if (sid == "TYER" || sid == "TDRC" || sid == "TYE") { if (!t.year) t.year = leadingNumber(id3Text(f[0], f + 1, fn - 1)); }
        else if (sid == "TCON" || sid == "TCO") { if (t.genre.empty()) t.genre = normalizeGenre(id3Text(f[0], f + 1, fn - 1)); }
        else if (sid == "TXXX" || sid == "TXX") {
            // felhasználói szöveg: kódolás, leírás (pl. REPLAYGAIN_TRACK_GAIN), érték
            const uint8_t enc = f[0];
            const size_t dl = id3FieldLen(enc, f + 1, fn - 1);
            if (1 + dl > fn) continue;
            const std::string key = id3Text(enc, f + 1, dl);
            if (!applyReplayGain(key, id3Text(enc, f + 1 + dl, fn - 1 - dl), t))
                applyLyrics(key, id3Lyrics(enc, f + 1 + dl, fn - 1 - dl), t);
        }
        else if (sid == "USLT" || sid == "ULT") {
            // kódolás, nyelv (3 bájt), leírás, szöveg
            if (fn < 5) continue;
            const size_t dl = id3FieldLen(f[0], f + 4, fn - 4);
            offerLyrics(t.lyrics, id3Lyrics(f[0], f + 4 + dl, fn - 4 - dl));
        }
        else if (sid == "SYLT" || sid == "SLT") offerLyrics(t.lyricsSynced, syltToLrc(f, fn));
        else if (sid == "APIC" || sid == "PIC") {
            const uint8_t enc = f[0];
            size_t q = 1;
            std::string mime;
            if (sid == "PIC") {                       // v2.2: 3 betűs formátum (JPG, PNG)
                if (q + 3 > fn) continue;
                mime.assign(reinterpret_cast<const char*>(f + q), 3);
                q += 3;
            } else {
                const size_t ml = id3FieldLen(0, f + q, fn - q);
                mime.assign(reinterpret_cast<const char*>(f + q), ml > 0 && f[q + ml - 1] == 0 ? ml - 1 : ml);
                q += ml;
            }
            if (q + 1 > fn) continue;
            const uint32_t ptype = f[q++];
            q += id3FieldLen(enc, f + q, fn - q);    // leírás
            if (q < fn) offerArt(t, artType, ptype, mime, f + q, fn - q);
        }
    }
}

template <class Sample>
static void reorderToWav(Sample* interleaved, size_t frames, uint32_t channels, ChannelOrder srcOrder) {
    if (!interleaved || frames == 0 || channels < 3 || channels > 8) return;
    // map[dst] = melyik forráscsatorna kerül a WAV/SMPTE sorrend dst-edik helyére (L, R, C, LFE, hátsók/oldalsók)
    static constexpr uint8_t kVorbis[6][8] = {
        { 0, 2, 1, 0, 0, 0, 0, 0 }, // 3ch: L, C, R -> L, R, C
        { 0, 1, 2, 3, 0, 0, 0, 0 }, // 4ch: FL, FR, RL, RR (azonos)
        { 0, 2, 1, 3, 4, 0, 0, 0 }, // 5ch: FL, C, FR, RL, RR -> L, R, C, RL, RR
        { 0, 2, 1, 5, 3, 4, 0, 0 }, // 6ch (5.1): FL, C, FR, RL, RR, LFE -> L, R, C, LFE, RL, RR
        { 0, 2, 1, 6, 5, 3, 4, 0 }, // 7ch (6.1): FL, C, FR, SL, SR, RC, LFE -> L, R, C, LFE, RC, SL, SR
        { 0, 2, 1, 7, 5, 6, 3, 4 }, // 8ch (7.1): FL, C, FR, SL, SR, RL, RR, LFE -> L, R, C, LFE, RL, RR, SL, SR
    };
    static constexpr uint8_t kAlac[6][8] = {
        { 1, 2, 0, 0, 0, 0, 0, 0 }, // 3ch: C, L, R -> L, R, C
        { 1, 2, 0, 3, 0, 0, 0, 0 }, // 4ch: C, L, R, Cs -> L, R, C, Cs
        { 1, 2, 0, 3, 4, 0, 0, 0 }, // 5ch: C, L, R, Ls, Rs -> L, R, C, Ls, Rs
        { 1, 2, 0, 5, 3, 4, 0, 0 }, // 6ch (5.1): C, L, R, Ls, Rs, LFE -> L, R, C, LFE, Ls, Rs
        { 1, 2, 0, 6, 5, 3, 4, 0 }, // 7ch (6.1): C, L, R, Ls, Rs, Cs, LFE -> L, R, C, LFE, Cs, Ls, Rs
        { 3, 4, 0, 7, 5, 6, 1, 2 }, // 8ch (7.1): C, Lc, Rc, L, R, Ls, Rs, LFE -> L, R, C, LFE, Ls, Rs, Lc, Rc
    };
    if (srcOrder == ChannelOrder::Vorbis && channels == 4) return;
    const uint8_t* map = (srcOrder == ChannelOrder::Vorbis ? kVorbis : kAlac)[channels - 3];
    Sample tmp[8];
    for (size_t f = 0; f < frames; ++f) {
        Sample* p = interleaved + f * channels;
        for (uint32_t c = 0; c < channels; ++c) tmp[c] = p[c];
        for (uint32_t c = 0; c < channels; ++c) p[c] = tmp[map[c]];
    }
}
void reorderChannelsToWav(float* interleaved, size_t frames, uint32_t channels, ChannelOrder srcOrder) {
    reorderToWav(interleaved, frames, channels, srcOrder);
}
void reorderChannelsToWav(double* interleaved, size_t frames, uint32_t channels, ChannelOrder srcOrder) {
    reorderToWav(interleaved, frames, channels, srcOrder);
}

} // namespace detail

bool splitVirtualPath(const std::string& path, std::string& isoPath, uint32_t& trackNo,
                      bool requireFileExists) {
    const size_t hash = path.rfind('#');
    if (hash == std::string::npos || hash < 5 || hash + 1 >= path.size()) return false;
    const std::string numStr = path.substr(hash + 1);
    if (numStr.size() > 6) return false;
    uint32_t num = 0;
    for (char c : numStr) {
        if (c < '0' || c > '9') return false;
        num = num * 10u + static_cast<uint32_t>(c - '0');
    }
    if (num == 0 || num > 255u) return false;
    const std::string base = path.substr(0, hash);
    if (lowerExt(base) != "iso") return false;
    if (requireFileExists) {
        std::error_code ec;
#if defined(__cpp_char8_t)
        const std::filesystem::path p(std::u8string(reinterpret_cast<const char8_t*>(base.data()), base.size()));
#else
        const std::filesystem::path p = std::filesystem::u8path(base);
#endif
        if (!std::filesystem::is_regular_file(p, ec) || ec) return false;
    }
    isoPath = base;
    trackNo = num;
    return true;
}

bool isSupportedFile(const std::string& path) {
    std::string iso;
    uint32_t trk = 0;
    if (splitVirtualPath(path, iso, trk, true)) return true;
    return isAudioFile(path) || lowerExt(path) == "iso";
}

std::unique_ptr<AudioDecoder> openDecoder(const std::string& path, std::string* error, bool probe, std::shared_ptr<ByteSource> src) {
    auto fail = [&](const char* why) -> std::unique_ptr<AudioDecoder> { if (error) *error = why; return nullptr; };
    if (cue::isTrackPath(path)) return cue::openTrack(path, error, probe);   // egy fájlba mentett lemez egyik száma
    std::string isoPath;
    uint32_t trackNo = 0;
    if (splitVirtualPath(path, isoPath, trackNo, true)) {
        auto d = std::make_unique<DsdDecoder>();
        std::string sacdErr;
        if (d->openSacdTrack(isoPath, trackNo, sacdErr, probe)) return d;
        return fail(sacdErr.empty() ? "Az SACD ISO szám nem nyitható meg." : sacdErr.c_str());
    }
    const std::string e = lowerExt(path);
    if (e == "iso") {
        return fail("Az SACD ISO számok a zenetárból (<fájl>.iso#<sorszám>) nyithatók meg.");
    }
    if (e == "flac") { auto d = std::make_unique<FlacDecoder>(); if (d->open(path, src)) return d; return fail("A FLAC fájl nem nyitható meg."); }
    if (e == "wav") {
        auto d = std::make_unique<WavDecoder>();
        if (d->open(path, src)) return d;
        auto mpeg = std::make_unique<Mp3Decoder>();
        if (mpeg->openRiff(path, probe, src)) return mpeg;
        return fail("A WAV fájl nem nyitható meg.");
    }
    // AIFF / AIFF-C: ugyanaz a dekóder (dr_wav; a tárolót a fájl fejlécéből ismeri fel), 768 kHz-ig; ima4 esetén AiffIma4Decoder
    if (e == "aif" || e == "aiff" || e == "aifc") {
        auto d = std::make_unique<WavDecoder>();
        if (d->open(path, src)) return d;
        auto ima = std::make_unique<AiffIma4Decoder>();
        if (ima->open(path, src)) return ima;
        return fail("Az AIFF fájl nem nyitható meg.");
    }
    if (e == "mp3" || e == "mp2") { auto d = std::make_unique<Mp3Decoder>(); if (d->open(path, probe, src)) return d; return fail("Az MP3 fájl nem nyitható meg."); }
    if (e == "ogg" || e == "oga") {
        auto d = std::make_unique<VorbisDecoder>();
        if (d->open(path, src)) return d;
        auto dopus = std::make_unique<OpusDecoder>();
        if (dopus->open(path, src)) return dopus;
        auto dflac = std::make_unique<FlacDecoder>();
        if (dflac->open(path, src)) return dflac;
        return fail("Az Ogg fájl nem nyitható meg (nem Vorbis, Opus vagy FLAC adatfolyam).");
    }
    if (e == "m4a" || e == "alac" || e == "caf") {
        auto d = std::make_unique<Mp4AudioDecoder>();
        if (d->open(path, probe, src)) return d;
        return fail("Az M4A / ALAC / AAC fájl nem nyitható meg.");
    }
    if (e == "aac") {
        auto d = std::make_unique<AdtsAacDecoder>();
        if (d->open(path, probe, src)) return d;
        auto mp4 = std::make_unique<Mp4AudioDecoder>();
        if (mp4->open(path, probe, src)) return mp4;
        return fail("Az AAC fájl nem nyitható meg.");
    }
    if (e == "opus") { auto d = std::make_unique<OpusDecoder>(); if (d->open(path, src)) return d; return fail("Az Opus fájl nem nyitható meg."); }
    if (e == "wv") {
        auto d = std::make_unique<WavpackDecoder>();
        if (d->open(path, src)) return d;
        auto dsdDec = std::make_unique<DsdDecoder>();   // DSD-módú WavPack: a fenti dekóder nem nyitja meg
        std::string dsdErr;
        if (dsdDec->openWavpack(path, dsdErr, probe, src)) return dsdDec;
        return fail(dsdErr.empty() ? "A WavPack (.wv) fájl nem nyitható meg." : dsdErr.c_str());
    }
    if (e == "ape") { auto d = std::make_unique<ApeDecoder>(); if (d->open(path, probe, src)) return d; return fail("A Monkey's Audio (.ape) fájl nem nyitható meg."); }
    if (e == "dsf" || e == "dff") {
        auto d = std::make_unique<DsdDecoder>();
        std::string dsdErr;
        if (d->open(path, dsdErr, probe, src)) return d;
        return fail(dsdErr.empty() ? "A DSD fájl nem nyitható meg." : dsdErr.c_str());
    }
    return fail("Nem támogatott formátum (FLAC, WAV, AIFF, MP3, Ogg Vorbis, ALAC, AAC, Opus, WavPack, Monkey's Audio, DSF, DFF, SACD ISO).");
}

} // namespace ee_analyzer::player

namespace ee_analyzer::dsd {

std::unique_ptr<DsdRawSource> openDsdRawFile(const std::string& path, std::string* error, std::shared_ptr<ee_analyzer::player::ByteSource> source) {
    if (ee_analyzer::cue::isTrackPath(path)) return ee_analyzer::cue::openRawTrack(path, error);
    std::string isoPath;
    uint32_t trackNo = 0;
    if (ee_analyzer::player::splitVirtualPath(path, isoPath, trackNo, true)) {
        std::string err;
        auto src = ee_analyzer::sacd::openSacdIsoTrack(isoPath, trackNo, nullptr, err);
        if (!src && error) *error = err;
        return src;
    }
    std::string err;
    if (ee_analyzer::player::lowerExt(path) == "wv") {
        auto wv = std::make_unique<ee_analyzer::player::WavpackDsdRawSource>();
        if (wv->open(path, err, false, std::move(source))) return wv;
        if (error) *error = err.empty() ? "A WavPack-fájl nem DSD-módú." : err;
        return nullptr;
    }
    auto src = std::make_unique<ee_analyzer::player::FileDsdRawSource>();
    if (!src->open(path, err, false, std::move(source))) {
        if (error) *error = err;
        return nullptr;
    }
    return src;
}

} // namespace ee_analyzer::dsd
