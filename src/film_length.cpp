/**
 * @file film_length.cpp
 * @brief Egy film hossza a fájl fejlécéből (lásd film_length.hpp).
 */
#include "film_length.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace ee_analyzer::player {
namespace {

constexpr int kMaxHops = 400;                 // ennyi elemet lép át legfeljebb (sérült fájl sem tarthat sokáig)
constexpr double kMaxSeconds = 7 * 86400.0;   // ennél hosszabb filmet nem hiszünk el

/** Korlátos olvasó: minden hely a fájlon belül van, a hibás olvasás nem számít. */
struct Reader {
    std::istream& in;
    uint64_t size = 0;
    bool at(uint64_t pos, void* out, size_t n) {
        if (pos > size || n > size - pos) return false;
        in.clear();
        in.seekg(static_cast<std::streamoff>(pos));
        in.read(static_cast<char*>(out), static_cast<std::streamsize>(n));
        return in.gcount() == static_cast<std::streamsize>(n);
    }
    uint64_t be(uint64_t pos, size_t n, bool& ok) {
        uint8_t b[8] = {};
        ok = n <= 8 && at(pos, b, n) && ok;
        uint64_t v = 0;
        for (size_t i = 0; i < n && i < 8; ++i) v = v << 8 | b[i];
        return v;
    }
    uint32_t le32(uint64_t pos, bool& ok) {
        uint8_t b[4] = {};
        ok = at(pos, b, 4) && ok;
        return static_cast<uint32_t>(b[0]) | static_cast<uint32_t>(b[1]) << 8 | static_cast<uint32_t>(b[2]) << 16 | static_cast<uint32_t>(b[3]) << 24;
    }
};

// ---- Matroska / WebM (EBML)

/** Egy elem fejléce a pos helyen; a pos a tartalom elejére lép. unknown: a méret nincs megadva (élő felvétel). */
bool ebml(Reader& r, uint64_t& pos, uint64_t& id, uint64_t& len, bool& unknown) {
    uint8_t b = 0;
    if (!r.at(pos, &b, 1) || b == 0) return false;
    size_t n = 1;
    for (uint8_t m = 0x80; !(b & m); m = static_cast<uint8_t>(m >> 1)) ++n;
    bool ok = n <= 4;
    if (!ok) return false;
    id = r.be(pos, n, ok);
    pos += n;
    if (!ok || !r.at(pos, &b, 1) || b == 0) return false;
    n = 1;
    for (uint8_t m = 0x80; !(b & m); m = static_cast<uint8_t>(m >> 1)) ++n;
    const uint64_t mask = n == 8 ? 0x00FFFFFFFFFFFFFFull : (1ull << (7 * n)) - 1;
    len = r.be(pos, n, ok) & mask;
    pos += n;
    unknown = len == mask;
    return ok;
}

double matroska(Reader& r) {
    uint64_t pos = 0, id = 0, len = 0;
    bool unknown = false;
    if (!ebml(r, pos, id, len, unknown) || id != 0x1A45DFA3 || unknown || len > r.size) return 0.0;
    pos += len;
    if (!ebml(r, pos, id, len, unknown) || id != 0x18538067) return 0.0;   // Segment
    for (int hop = 0; hop < kMaxHops; ++hop) {
        if (!ebml(r, pos, id, len, unknown) || unknown || len > r.size - std::min(pos, r.size)) return 0.0;
        if (id != 0x1549A966) { pos += len; continue; }                     // nem Info
        const uint64_t end = pos + len;
        double scale = 1000000.0, duration = 0.0;
        while (pos < end && ++hop < kMaxHops) {
            if (!ebml(r, pos, id, len, unknown) || unknown || len > end - std::min(pos, end)) return 0.0;
            bool ok = true;
            if (id == 0x2AD7B1) scale = static_cast<double>(r.be(pos, static_cast<size_t>(std::min<uint64_t>(len, 9)), ok));
            else if (id == 0x4489 && len == 4) { const uint32_t v = static_cast<uint32_t>(r.be(pos, 4, ok)); float f; std::memcpy(&f, &v, 4); duration = static_cast<double>(f); }
            else if (id == 0x4489 && len == 8) { const uint64_t v = r.be(pos, 8, ok); std::memcpy(&duration, &v, 8); }
            if (!ok) return 0.0;
            pos += len;
        }
        return duration * scale / 1e9;
    }
    return 0.0;
}

// ---- MP4 / MOV

double mp4(Reader& r) {
    uint64_t pos = 0, end = r.size;
    for (int hop = 0; hop < kMaxHops && end - pos >= 8; ++hop) {
        bool ok = true;
        uint64_t len = r.be(pos, 4, ok);
        const uint64_t type = r.be(pos + 4, 4, ok);
        uint64_t head = 8;
        if (len == 1) { len = r.be(pos + 8, 8, ok); head = 16; }
        else if (len == 0) len = end - pos;
        if (!ok || len < head || len > end - pos) return 0.0;
        if (type == 0x6D6F6F76) { end = pos + len; pos += head; continue; }   // moov: belül az mvhd
        if (type == 0x6D766864) {
            const uint64_t body = pos + head;
            const bool wide = r.be(body, 1, ok) == 1;
            const double scale = static_cast<double>(r.be(body + (wide ? 20 : 12), 4, ok));
            const uint64_t ticks = r.be(body + (wide ? 24 : 16), wide ? 8 : 4, ok);
            if (!ok || scale <= 0.0 || ticks == (wide ? ~0ull : 0xFFFFFFFFull)) return 0.0;   // nem ismert
            return static_cast<double>(ticks) / scale;
        }
        pos += len;
    }
    return 0.0;
}

// ---- AVI

double avi(Reader& r) {
    double best = 0.0;
    bool ok = true;
    uint64_t pos = 12, end = r.size;
    for (int hop = 0; hop < kMaxHops && end - std::min(pos, end) >= 8; ++hop) {
        char id[4], kind[4];
        if (!r.at(pos, id, 4)) return best;
        const uint64_t len = r.le32(pos + 4, ok);
        if (!ok || len > end - pos - 8) return best;
        const uint64_t body = pos + 8;
        if (!std::memcmp(id, "LIST", 4)) {
            if (len < 4 || !r.at(body, kind, 4) || !std::memcmp(kind, "movi", 4)) return best;   // a képek kezdődnek: a fejléc véget ért
            if (!std::memcmp(kind, "hdrl", 4) || !std::memcmp(kind, "strl", 4)) { pos = body + 4; continue; }
        } else if (!std::memcmp(id, "avih", 4) && len >= 20) {
            const double us = r.le32(body, ok), frames = r.le32(body + 16, ok);
            if (ok) best = std::max(best, us * frames / 1e6);
        } else if (!std::memcmp(id, "strh", 4) && len >= 36 && r.at(body, kind, 4) && !std::memcmp(kind, "vids", 4)) {
            // az 1 GB-nál nagyobb fájlnál az avih csak az első részt számolja
            const double scale = r.le32(body + 20, ok), rate = r.le32(body + 24, ok), frames = r.le32(body + 32, ok);
            if (ok && rate > 0.0) best = std::max(best, frames * scale / rate);
        }
        pos = body + len + (len & 1);
    }
    return best;
}

} // namespace

double filmLength(std::istream& in) {
    in.clear();
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 32) return 0.0;
    Reader r{ in, static_cast<uint64_t>(size) };
    uint8_t h[12];
    if (!r.at(0, h, 12)) return 0.0;
    const double s = h[0] == 0x1A && h[1] == 0x45 && h[2] == 0xDF && h[3] == 0xA3 ? matroska(r)
                     : !std::memcmp(h, "RIFF", 4) && !std::memcmp(h + 8, "AVI ", 4) ? avi(r)
                     : !std::memcmp(h + 4, "ftyp", 4) || !std::memcmp(h + 4, "moov", 4) || !std::memcmp(h + 4, "mdat", 4) || !std::memcmp(h + 4, "wide", 4) ||
                               !std::memcmp(h + 4, "free", 4) ? mp4(r) : 0.0;
    return std::isfinite(s) && s > 0.0 && s < kMaxSeconds ? s : 0.0;
}

double filmLength(const std::string& path) {
    std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    return in ? filmLength(in) : 0.0;
}

} // namespace ee_analyzer::player
