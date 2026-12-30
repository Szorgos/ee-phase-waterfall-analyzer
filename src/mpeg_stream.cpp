/**
 * @file mpeg_stream.cpp
 * @brief MPEG-keretek keresése, jegyzéke és lejátszása (mpeg_stream.hpp).
 */
#include "mpeg_stream.hpp"

#include "dr_mp3.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ee_analyzer::mpeg {
namespace {

constexpr uint32_t kMaxFrameBytes = DRMP3_MAX_FREE_FORMAT_FRAME_SIZE;   // a dekóder munkaterülete is ekkora keretre való
constexpr uint64_t kMaxLead = 32u << 20;        // az első keret előtt ennyi idegen bájtig keresünk
constexpr uint32_t kMaxZeroGap = 16;            // ennyi nulla bájt két keret között még nem szakadás
constexpr uint32_t kMaxTagSlack = 4096;         // ennyivel térhet el a fájl a Xing-fejlécben megadott bájtszámtól
constexpr uint32_t kDecoderDelay = 529;         // a dekóder saját késése, a LAME-mezők ezt nem tartalmazzák
constexpr uint32_t kMaxSmpbDelay = 1u << 16;
constexpr size_t kMaxFrames = 1u << 24;         // a jegyzék legfeljebb ennyi keretes (128 MB; 44,1 kHz-en 5 nap)
constexpr uint64_t kMaxLost = 1u << 20;         // a szakadások helyén összesen ennyi keretet pótolunk (44,1 kHz-en 7,6 óra)

uint32_t be16(const uint8_t* p) { return (uint32_t(p[0]) << 8) | p[1]; }
uint32_t be32(const uint8_t* p) { return (be16(p) << 16) | be16(p + 2); }

/** Egy keret fejléce (4 bájt). */
struct Header {
    uint8_t b[4] = {};
    bool valid() const {
        const bool version = (b[1] & 0xF0) == 0xF0 || (b[1] & 0xFE) == 0xE2;   // MPEG-1, MPEG-2; a 2.5 csak Layer III
        return b[0] == 0xFF && version && layerBits() != 0 && (b[2] >> 4) != 15 && ((b[2] >> 2) & 3) != 3;
    }
    int layerBits() const { return (b[1] >> 1) & 3; }        // 1: Layer III, 2: Layer II, 3: Layer I
    bool mpeg1() const { return (b[1] & 0x08) != 0; }
    bool crc() const { return (b[1] & 1) == 0; }
    bool freeFormat() const { return (b[2] >> 4) == 0; }
    bool mono() const { return (b[3] >> 6) == 3; }
    int emphasis() const { return b[3] & 3; }
    uint32_t rate() const {
        static constexpr uint32_t kHz[3] = { 44100, 48000, 32000 };
        return kHz[(b[2] >> 2) & 3] >> (mpeg1() ? 0 : 1) >> ((b[1] & 0x10) ? 0 : 1);
    }
    uint32_t samples() const { return layerBits() == 3 ? 384 : layerBits() == 1 && !mpeg1() ? 576 : 1152; }
    uint32_t kbps() const {
        static constexpr uint16_t kRates[5][15] = {
            { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },   // MPEG-1 Layer I
            { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },      // MPEG-1 Layer II
            { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 },       // MPEG-1 Layer III
            { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },      // MPEG-2 Layer I
            { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },           // MPEG-2 Layer II, III
        };
        return kRates[mpeg1() ? 3 - layerBits() : layerBits() == 3 ? 3 : 4][b[2] >> 4];
    }
    uint32_t padding() const { return (b[2] & 2) ? (layerBits() == 3 ? 4 : 1) : 0; }
    /** A keret hossza a fejléccel együtt; szabad bitrátánál a mért alaphosszból. 0: nem ismert. */
    uint32_t bytes(uint32_t freeBytes) const {
        uint32_t n = samples() * kbps() * 125 / rate();
        if (layerBits() == 3) n &= ~3u;
        if (freeFormat()) n = freeBytes;
        return n ? n + padding() : 0;
    }
    /** Ugyanannak a folyamnak a kerete lehet-e (a bitráta és a csatornamód keretenként változhat). */
    bool sameStream(const Header& o) const {
        return o.valid() && ((b[1] ^ o.b[1]) & 0xFE) == 0 && ((b[2] ^ o.b[2]) & 0x0C) == 0 && freeFormat() == o.freeFormat();
    }
};

uint16_t crc16(const uint8_t* p, size_t n) {   // a LAME-kiterjesztés ellenőrző összege (CRC-16/ARC)
    uint32_t c = 0;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0xA001u : c >> 1;
    }
    return static_cast<uint16_t>(c);
}

/** Egy fájlnyi hang: összefűzött fájlban több is van, mindegyik a saját Xing / Info keretével és vágásával. */
struct Part {
    uint64_t first = 0, frames = 0;          // az első keret sorszáma és a keretek száma
    uint32_t delay = 0, padding = 0;         // az elejéről és a végéről levágandó mintakeretek
    uint64_t begin = 0, length = 0;          // helye a számban, mintakeretben
};

class MpegStream final : public Stream {
public:
    bool init(ReadAt read, uint64_t begin, uint64_t end, const Smpb& smpb, bool probe) {
        read_ = std::move(read);
        end_ = end;
        smpb_ = smpb;
        if (!findFirst(begin)) return false;
        rate_ = ref_.rate();
        ch_ = ref_.mono() ? 1 : 2;
        spf_ = ref_.samples();
        emphasis_ = ref_.emphasis() == 1;
        scanOne();                            // az első keret; ha Xing / Info / VBRI, a fejléce is megvan
        if (tagTrusted_) {
            parts_[0].frames = tagFrames_;
            layout();
        } else if (probe) {
            if (tagFrames_ > 0) {
                parts_[0].frames = tagFrames_;
                layout();
            }
            total_ = parts_[0].frames ? total_ : 0;
            ready_ = false;                   // a lejátszáshoz még végig kell olvasni
            return true;
        } else {
            scanAll();
        }
        ready_ = true;
        return !index_.empty() || !complete_;
    }

    bool next(std::vector<float>& pcm, size_t& frames, bool& gap) noexcept override {
        try {
            if (!prepare()) return false;
            while (part_ < parts_.size()) {
                const Part& p = parts_[part_];
                if (cur_ < p.first) cur_ = p.first;
                const uint64_t k = cur_ - p.first;
                const uint64_t from = p.delay, to = p.delay + p.length;     // a megtartott rész a kibontott hangban
                if (k >= p.frames || k * spf_ >= to) {
                    ++part_;
                    if (part_ < parts_.size()) cur_ = parts_[part_].first;
                    continue;
                }
                if (!ensure(cur_)) return false;
                decode(cur_, pcm, gap);
                ++cur_;
                const uint64_t a = std::max(from, k * spf_) + skip_, b = std::min(to, (k + 1) * spf_);
                if (a >= b) {
                    if (b > std::max(from, k * spf_)) skip_ -= b - std::max(from, k * spf_);
                    continue;
                }
                skip_ = 0;
                frames = static_cast<size_t>(b - a);
                const size_t off = static_cast<size_t>(a - k * spf_);
                if (off) std::memmove(pcm.data(), pcm.data() + off * ch_, frames * ch_ * sizeof(float));
                return true;
            }
        } catch (...) {
        }
        return false;
    }

    bool seek(uint64_t target) noexcept override {
        try {
            if (!prepare()) return false;
            target = std::min(target, total_);
            size_t pi = 0;
            while (pi < parts_.size() && target >= parts_[pi].begin + parts_[pi].length) ++pi;
            part_ = pi;
            skip_ = 0;
            if (pi == parts_.size()) return true;    // a szám vége
            const Part p = parts_[pi];                // másolat: az ensure() bővítheti a parts_ tömböt
            const uint64_t raw = target - p.begin + p.delay;
            const uint64_t at = p.first + raw / spf_;
            if (!ensure(at)) {                        // a fejléc több keretet ígért, mint amennyi van
                part_ = parts_.size();
                return true;
            }
            skip_ = raw - std::max<uint64_t>(p.delay, raw / spf_ * spf_);
            // Előfutás: a hang az előző két keret átlapolásából és szűrőállapotából is dolgozik, azok pedig (Layer III) a korábbi keretek
            // maradék bájtjaiból, legfeljebb 511-ből
            const uint32_t overhead = 6 + sideBytes(ref_);
            uint64_t start = at;
            uint32_t have = 0;
            for (int n = 0; n < 256 && start > p.first && !(index_[static_cast<size_t>(start)] & kReset) && (n < 3 || (ref_.layerBits() == 1 && have < 511)); ++n) {
                const uint32_t size = sizeOf(start - 1);
                if (size == 0) break;
                --start;
                if (n >= 2) have += size > overhead ? size - overhead : 0;
            }
            reset();
            bool gap = false;
            for (; start < at; ++start) decode(start, tmp_, gap);
            cur_ = at;
            return true;
        } catch (...) {
            return false;
        }
    }

private:
    // ---- jegyzék: keretenként 8 bájt, benne a hely, a hossz és az, hogy előtte szakadás volt; 0 hosszú: elveszett keret ----

    static constexpr uint64_t kReset = 1u << 12;
    static uint64_t entry(uint64_t off, uint32_t size, bool afterBreak) { return (off << 13) | (afterBreak ? kReset : 0) | size; }
    uint32_t sizeOf(uint64_t i) const { return static_cast<uint32_t>(index_[static_cast<size_t>(i)] & 0xFFF); }
    uint64_t offsetOf(uint64_t i) const { return index_[static_cast<size_t>(i)] >> 13; }

    static uint32_t sideBytes(const Header& h) { return h.mpeg1() ? (h.mono() ? 17 : 32) : (h.mono() ? 9 : 17); }

    // ---- olvasás ----

    static constexpr size_t kLookBack = 8192;      // több, mint amennyire a confirmed() előrenéz (három leghosszabb keret)

    /** len bájt (legfeljebb egy keret) a megadott helyről az olvasópufferben; nullptr: a hangadatban nincs ennyi. */
    const uint8_t* at(uint64_t off, size_t len) {
        if (off > end_ || len > end_ - off) return nullptr;
        if (off < bufOff_ || off + len > bufOff_ + bufLen_) {
            if (buf_.empty()) buf_.resize(65536);
            // Folytatólagos olvasásnál a puffer vége megmarad: a keresés az előrenézés után ide lép vissza, nem kell újra beolvasni
            const uint64_t bufEnd = bufOff_ + bufLen_;
            const size_t keep = off >= bufOff_ && off <= bufEnd + kLookBack ? std::min<size_t>(bufLen_, kLookBack) : 0;
            if (keep) std::memmove(buf_.data(), buf_.data() + (bufLen_ - keep), keep);
            bufOff_ = keep ? bufEnd - keep : off;
            bufLen_ = keep;
            bufLen_ += read_(bufOff_ + keep, buf_.data() + keep, static_cast<size_t>(std::min<uint64_t>(buf_.size() - keep, end_ - bufOff_ - keep)));
            if (off + len > bufOff_ + bufLen_) return nullptr;
        }
        return buf_.data() + (off - bufOff_);
    }
    bool header(uint64_t off, Header& h) {
        const uint8_t* p = at(off, 4);
        if (p) std::memcpy(h.b, p, 4);
        return p != nullptr;
    }
    /** Néhány nulla bájt átugrása két keret között (hibás darabolók hagyják ott). */
    uint64_t skipZeros(uint64_t off) {
        for (uint32_t i = 0; i < kMaxZeroGap; ++i) {
            const uint8_t* p = at(off + i, 1);
            if (!p) return off;
            if (*p) return off + i;
        }
        return off;
    }

    // ---- keretkeresés ----

    /** Szabad bitráta: a keret hossza a következő két azonos folyamú fejléc távolságából. */
    uint32_t measureFree(uint64_t off, const Header& h) {
        for (uint32_t k = 4; k <= kMaxFrameBytes; ++k) {
            Header n, m;
            if (!header(off + k, n)) return 0;
            if (!h.sameStream(n) || k <= h.padding()) continue;
            const uint32_t base = k - h.padding();
            const uint64_t after = off + k + base + n.padding();
            if (after == end_ || (header(after, m) && h.sameStream(m))) return base;
        }
        return 0;
    }

    /** Legfeljebb count egymás utáni, ugyanahhoz a folyamhoz tartozó keret követi-e. A hangadat vége is jó; első keretnél csak pontosan. */
    bool confirmed(uint64_t off, const Header& h, uint32_t freeBytes, int count) {
        Header cur = h;
        for (int i = 0; i < count; ++i) {
            const uint32_t size = cur.bytes(freeBytes);
            if (size == 0 || size > kMaxFrameBytes) return false;
            if (off + size > end_) return i > 0;                 // félbevágott utolsó keret
            off = skipZeros(off + size);
            if (end_ - off < 4) return i > 0 || off == end_;
            if (!header(off, cur) || !h.sameStream(cur)) return false;
        }
        return true;
    }

    bool findFirst(uint64_t from) {
        const uint64_t limit = std::min(end_, from + kMaxLead);
        for (uint64_t off = from; off < limit; ++off) {
            const uint8_t* p = at(off, 1);
            if (!p) return false;
            if (*p != 0xFF) continue;
            Header h;
            if (!header(off, h)) return false;
            if (!h.valid()) continue;
            const uint32_t free = h.freeFormat() ? measureFree(off, h) : 0;
            if (!confirmed(off, h, free, 3)) continue;
            ref_ = h;
            free_ = free;
            scanPos_ = off;
            return true;
        }
        return false;
    }

    /** A jegyzék bővítése a következő kerettel. false: nincs több. */
    bool scanOne() {
        if (complete_) return false;
        if (index_.size() >= kMaxFrames) {
            complete_ = true;
            return false;
        }
        uint64_t off = skipZeros(scanPos_);
        Header h;
        bool broken = pendingBreak_;
        pendingBreak_ = false;
        const auto fits = [&](uint64_t o) {
            const uint32_t n = h.bytes(free_);
            return n > 4 && n <= kMaxFrameBytes && n <= end_ - o;
        };
        if (!header(off, h) || !ref_.sameStream(h) || !fits(off)) {
            // Szakadás: a következő keret, amelyet egy újabb követ
            uint64_t lostFrom = scanPos_;
            if (const uint8_t* id = at(scanPos_, 10); id && std::memcmp(id, "ID3", 3) == 0 && ((id[6] | id[7] | id[8] | id[9]) & 0x80) == 0) {
                // Összefűzött fájl: a következő szám ID3v2 címkéje (a borítóban lehet keretnek látszó adat)
                const uint64_t n = 10 + ((uint32_t(id[6]) << 21) | (uint32_t(id[7]) << 14) | (uint32_t(id[8]) << 7) | id[9]) + ((id[5] & 0x10) ? 10 : 0);
                if (n < end_ - scanPos_) lostFrom += n;
            }
            bool found = false;
            for (off = lostFrom + (lostFrom == scanPos_ ? 1 : 0);; ++off) {
                const uint8_t* p = at(off, 4);
                if (!p) break;
                if (p[0] != 0xFF) continue;
                std::memcpy(h.b, p, 4);
                if (!ref_.sameStream(h) || !fits(off) || !confirmed(off, h, free_, 1)) continue;
                found = true;
                break;
            }
            if (!found) {
                complete_ = true;
                return false;
            }
            addLost(off - lostFrom, h);
            broken = true;
        }
        const uint32_t size = h.bytes(free_);
        scanPos_ = off + size;
        if (parseTag(off, h, size)) return true;
        index_.push_back(entry(off, size, broken));
        lastBytes_ = size - h.padding();
        return true;
    }

    /** Állandó bitrátánál a kimaradt bájtokból látszik, hány keret veszett el: a helyük megmarad. Különben (beszúrt szemét) nem. */
    void addLost(uint64_t gap, const Header& next) {
        const uint32_t base = next.bytes(free_) - next.padding();
        if (index_.empty() || base != lastBytes_) return;
        const double exact = next.freeFormat() ? base : static_cast<double>(next.samples()) * next.kbps() * 125.0 / next.rate();
        const double n = std::floor(static_cast<double>(gap) / exact + 0.5);
        if (n < 1 || std::fabs(static_cast<double>(gap) - n * exact) > 4.0) return;
        const uint64_t count = static_cast<uint64_t>(n);
        if (count > kMaxLost - lost_) return;                // ekkora hiányt nem pótolunk: a memória véges
        lost_ += count;
        index_.insert(index_.end(), static_cast<size_t>(count), entry(0, 0, true));
    }

    void scanAll() {
        while (scanOne()) {}
        for (size_t i = 0; i < parts_.size(); ++i) parts_[i].frames = (i + 1 < parts_.size() ? parts_[i + 1].first : index_.size()) - parts_[i].first;
        layout();
    }

    bool ensure(uint64_t i) {
        while (index_.size() <= i)
            if (!scanOne()) return false;
        return true;
    }

    // ---- Xing / Info / VBRI ----

    /**
     * A folyam elején (vagy összefűzött fájl közepén) álló, hangot nem tartalmazó fejlécek. A „Xing” / „Info” helye az oldalinformáció
     * után van; CRC-s folyamnál egyes kódolók a CRC két bájtját is beszámítják, mások nem.
     */
    bool parseTag(uint64_t off, const Header& h, uint32_t size) {
        if (h.layerBits() != 1) return false;
        const bool first = index_.empty() && parts_.size() == 1;
        const uint32_t side = sideBytes(h);
        const uint8_t* f = at(off, size);
        if (!f) return false;
        uint32_t tag = 0;
        for (const uint32_t o : { 4 + side, 6 + side }) {
            if ((o == 6 + side && !h.crc()) || o + 8 > size) continue;
            if (std::memcmp(f + o, "Xing", 4) == 0 || std::memcmp(f + o, "Info", 4) == 0) { tag = o; break; }
        }
        if (tag == 0) {
            if (first && size >= 36 + 18 && std::memcmp(f + 36, "VBRI", 4) == 0) {
                const uint32_t n = be32(f + 36 + 14);    // a VBRI keretet is beleszámolja
                if (n > 1 && plausible(n - 1)) tagFrames_ = n - 1;
                return true;
            }
            return false;
        }
        // A folyam közepén csak üres oldalinformációval fejléc, különben lehetne véletlen hangadat is
        if (!first && std::any_of(f + tag - side, f + tag, [](uint8_t b) { return b != 0; })) return false;

        Part part;
        part.first = index_.size();
        const uint32_t flags = be32(f + tag + 4);
        uint32_t p = tag + 8, frames = 0, bytes = 0;
        if (flags & 1) { if (p + 4 <= size) frames = be32(f + p); p += 4; }
        if (flags & 2) { if (p + 4 <= size) bytes = be32(f + p); p += 4; }
        if (flags & 4) p += 100;
        if (flags & 8) p += 4;
        bool sealed = false;
        if (p + 36 <= size && f[p] != 0) {               // a LAME-kiterjesztés (a Lavc és mások is írják)
            part.delay = ((uint32_t(f[p + 21]) << 4) | (f[p + 22] >> 4)) + kDecoderDelay;
            const uint32_t pad = (uint32_t(f[p + 22] & 0x0F) << 8) | f[p + 23];
            part.padding = pad > kDecoderDelay ? pad - kDecoderDelay : 0;
            haveLame_ = true;
            sealed = crc16(f, p + 34) == be16(f + p + 34);
        }
        if (first) {
            parts_[0] = part;
            if (frames > 0 && plausible(frames)) {
                tagFrames_ = frames;
                const uint64_t left = end_ - off;
                const uint64_t differ = bytes > left ? bytes - left : left - bytes;
                tagTrusted_ = sealed && bytes > 0 && differ <= kMaxTagSlack;
            }
        } else if (!tagTrusted_) {                       // különben a hossz már rögzített: a fejléc kimarad, a hang folyamatos
            parts_.push_back(part);
        }
        pendingBreak_ = !index_.empty();                 // az új fájl nem a régi maradék bájtjaiból dolgozik
        return true;
    }

    /** A keretszám hihető-e: a legkisebb keretekkel is elférne-e a hangadatban. */
    bool plausible(uint64_t frames) const { return frames <= (end_ - scanPos_) / 21 + 1; }

    // ---- vágás ----

    void layout() {
        uint64_t begin = 0;
        for (size_t i = 0; i < parts_.size(); ++i) {
            Part& p = parts_[i];
            const uint64_t raw = p.frames * spf_;
            if (i == 0 && !haveLame_ && smpb_.length > 0 && parts_.size() == 1) applySmpb(p, raw);
            p.delay = static_cast<uint32_t>(std::min<uint64_t>(p.delay, raw));
            p.length = raw - p.delay - std::min<uint64_t>(p.padding, raw - p.delay);
            p.begin = begin;
            begin += p.length;
        }
        total_ = begin;
    }

    /** iTunSMPB: a töltések a dekóder késése nélkül értendők. Csak akkor hiszünk neki, ha az összege kiadja a fájl hosszát. */
    void applySmpb(Part& p, uint64_t raw) const {
        if (smpb_.delay > kMaxSmpbDelay || smpb_.padding > kMaxSmpbDelay || smpb_.length > raw) return;
        const uint64_t sum = smpb_.delay + smpb_.length + smpb_.padding, d = smpb_.delay + kDecoderDelay;
        if ((sum > raw ? sum - raw : raw - sum) > 2ull * spf_) return;
        p.delay = static_cast<uint32_t>(d);
        p.padding = d + smpb_.length < raw ? static_cast<uint32_t>(raw - d - smpb_.length) : 0;
    }

    bool prepare() {
        if (!ready_) {
            ready_ = true;
            tagTrusted_ = false;
            scanAll();
        }
        return true;
    }

    // ---- hang ----

    void reset() {
        std::memset(&dec_, 0, sizeof(dec_));
        deemph_[0] = deemph_[1] = {};
    }

    /** Az i. keret hangja a pcm elejére (spf_ mintakeret); a nem dekódolható keret helyén csend. */
    void decode(uint64_t i, std::vector<float>& pcm, bool& gap) {
        pcm.resize(size_t(DRMP3_MAX_SAMPLES_PER_FRAME));
        const uint32_t size = sizeOf(i);
        if (index_[static_cast<size_t>(i)] & kReset) reset();
        const uint8_t* f = size ? at(offsetOf(i), size) : nullptr;
        int got = 0;
        drmp3dec_frame_info info{};
        if (f) {
            // A keret határait már ismerjük: a fejléc előre beírásával a dekóder nem keres, és nem dobja el az állapotát
            std::memcpy(dec_.header, f, 4);
            dec_.free_format_bytes = static_cast<int>(free_);
            got = drmp3dec_decode_frame(&dec_, f, static_cast<int>(size), pcm.data(), &info);
        }
        gap = got != static_cast<int>(spf_);
        if (gap) {
            if (dec_.header[0] == 0) reset();             // hibás oldalinformáció: az állapot sem használható tovább
            std::fill(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(size_t(spf_) * ch_), 0.0f);
            return;
        }
        if (static_cast<uint32_t>(info.channels) != ch_) {
            if (ch_ == 2) for (size_t k = spf_; k-- > 0;) pcm[2 * k] = pcm[2 * k + 1] = pcm[k];
            else for (size_t k = 0; k < spf_; ++k) pcm[k] = 0.5f * (pcm[2 * k] + pcm[2 * k + 1]);
        }
        const size_t n = size_t(spf_) * ch_;
        for (size_t k = 0; k < n; ++k)
            if (!std::isfinite(pcm[k])) pcm[k] = 0.0f;         // sérült adat
        if (emphasis_) deemphasize(pcm.data());
        // Teljes kivezérlés fölé nem megy (a tömörítés túllövése levágva, ahogy a 16 bites kimenetnél is volt)
        for (size_t k = 0; k < n; ++k) pcm[k] = std::clamp(pcm[k], -1.0f, 1.0f);
    }

    /**
     * 50/15 µs-os kiemelés visszavonása (a fejléc jelzi, hogy a felvétel magas hangjai ki vannak emelve). Elsőfokú szűrő, egyenáramon
     * egységnyi, följebb csak csillapít; az analóg görbétől 44,1 kHz-en 15 kHz-ig 0,2 dB-en belül van.
     */
    void deemphasize(float* p) {
        const double pole = std::exp(-1.0 / (50e-6 * rate_)), zero = std::exp(-1.0 / (15e-6 * rate_));
        const double g = (1.0 - pole) / (1.0 - zero);
        for (uint32_t c = 0; c < ch_; ++c) {
            Deemph s = deemph_[c];
            for (size_t k = 0; k < spf_; ++k) {
                float& v = p[k * ch_ + c];
                const double x = v;
                s.y = g * (x - zero * s.x) + pole * s.y;
                s.x = x;
                if (std::fabs(s.y) < 1e-20) s.y = 0.0;    // denormális számok ellen
                v = static_cast<float>(s.y);
            }
            deemph_[c] = s;
        }
    }

    ReadAt read_;
    uint64_t end_ = 0;
    std::vector<uint8_t> buf_;
    uint64_t bufOff_ = 0;
    size_t bufLen_ = 0;

    Header ref_;                              // az első keret: ehhez kell illenie a többinek
    uint32_t free_ = 0;                       // szabad bitráta: a keret hossza kitöltés nélkül
    uint32_t spf_ = 1152;
    std::vector<uint64_t> index_;
    uint64_t scanPos_ = 0;
    uint32_t lastBytes_ = 0;
    uint64_t lost_ = 0;                       // a szakadások helyén eddig pótolt keretek
    bool complete_ = false, pendingBreak_ = false, ready_ = false;

    std::vector<Part> parts_{ Part{} };
    uint64_t tagFrames_ = 0;                  // a fejléc szerinti keretszám
    bool tagTrusted_ = false, haveLame_ = false;
    Smpb smpb_;

    struct Deemph { double x = 0.0, y = 0.0; };
    drmp3dec dec_{};
    Deemph deemph_[2];
    bool emphasis_ = false;
    size_t part_ = 0;
    uint64_t cur_ = 0, skip_ = 0;             // a következő keret, és a tekerés miatt eldobandó mintakeretek
    std::vector<float> tmp_;
};

} // namespace

std::unique_ptr<Stream> Stream::open(ReadAt read, uint64_t begin, uint64_t end, const Smpb& smpb, bool probe) noexcept {
    try {
        auto s = std::make_unique<MpegStream>();
        if (begin < end && s->init(std::move(read), begin, end, smpb, probe)) return s;
    } catch (...) {
    }
    return nullptr;
}

} // namespace ee_analyzer::mpeg
