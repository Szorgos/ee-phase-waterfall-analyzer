/**
 * @file flac_stream.cpp
 * @brief A libFLAC dekóderének burka: metaadat, keretek, pótolt csend, tekerés (flac_stream.hpp).
 *
 * Csak ez a fájl látja a libFLAC fejléceit.
 */
#include "flac_stream.hpp"

#include "FLAC/stream_decoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace ee_analyzer::flac {
namespace {

constexpr uint32_t kMaxMetaBlocks = 65536;            // ennyi metaadat-blokkot járunk be
constexpr size_t kMaxPictureBlock = (8u << 20) + 65536;
constexpr size_t kMaxSeekTable = 1u << 20;
constexpr size_t kStreamInfoLen = 34;
constexpr size_t kGapChunk = 4096;                    // a pótolt csend ekkora részekben jön
constexpr size_t kLiveRead = 4096;                    // élő folyamnál ennyi bájtot várunk meg egyszerre

uint32_t be24(const uint8_t* p) { return (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2]; }
uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | be24(p + 1); }
uint32_t le32(const uint8_t* p) { return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

/** VORBIS_COMMENT blokk: a gyártó neve, darabszám, majd (hossz, szöveg) párok; minden hossz a blokkon belül. */
void parseComments(const std::vector<uint8_t>& b, const Tags& tags) {
    if (!tags.comment || b.size() < 8) return;
    size_t pos = 4;
    const uint32_t vendor = le32(b.data());
    if (vendor > b.size() - 8) return;
    pos += vendor;
    const uint32_t count = le32(b.data() + pos);
    pos += 4;
    for (uint32_t i = 0; i < count && b.size() - pos >= 4; ++i) {
        const uint32_t len = le32(b.data() + pos);
        pos += 4;
        if (len > b.size() - pos) return;
        if (len) tags.comment(reinterpret_cast<const char*>(b.data() + pos), len);
        pos += len;
    }
}

void parsePicture(const std::vector<uint8_t>& b, const Tags& tags) {
    if (!tags.picture || b.size() < 32) return;
    size_t pos = 8;
    const uint32_t mimeLen = be32(b.data() + 4);
    if (mimeLen > b.size() - pos - 24) return;
    const std::string mime(reinterpret_cast<const char*>(b.data() + pos), mimeLen);
    pos += mimeLen;
    const uint32_t descLen = be32(b.data() + pos);
    pos += 4;
    if (descLen > b.size() - pos - 20) return;
    pos += descLen + 16;
    const uint32_t len = be32(b.data() + pos);
    pos += 4;
    if (len > b.size() - pos) return;
    tags.picture(be32(b.data()), mime, b.data() + pos, len);
}

class LibStream final : public Stream {
public:
    ~LibStream() override { if (dec_) FLAC__stream_decoder_delete(dec_); }

    bool initFile(Io io, uint64_t start, const Tags& tags) {
        io_ = std::move(io);
        if (!io_.read || !io_.seek || start >= io_.size) return false;
        uint8_t magic[4] = {};
        if (!readAt(start, magic, 4)) return false;
        bool ok;
        if (std::memcmp(magic, "OggS", 4) == 0) {
            ogg_ = true;
            base_ = start;
            ok = create(&tags);
        } else {
            ok = std::memcmp(magic, "fLaC", 4) == 0 && readMetadata(start + 4, tags);
        }
        wide_ = info_.bitsPerSample > 24;   // itt még egyetlen hangkeret sincs kibontva
        return ok;
    }

    bool initLive(Io io, bool ogg, const Tags& tags) {
        io_ = std::move(io);
        io_.seek = nullptr;
        ogg_ = ogg;
        live_ = true;
        return io_.read && create(&tags);
    }

    bool next(std::vector<float>& pcm, size_t& frames, bool& gap) noexcept override { return !wide_ && nextPart(pcm, frames, gap); }
    bool nextWide(std::vector<double>& pcm, size_t& frames, bool& gap) noexcept override { return wide_ && nextPart(pcm, frames, gap); }

    bool seek(uint64_t target) noexcept override {
        try {
            if (!io_.seek || !create(nullptr)) return false;
            if (info_.totalFrames > 0 && target >= info_.totalFrames) {
                begin(info_.totalFrames);
                ended_ = true;
                return true;
            }
            // Ha a cél sérült keretbe esik, a könyvtár keresése nem talál oda: egyre korábbi kerettől, a kihagyott részt eldobva.
            // Összefűzött fájlban ugyanaz a sorszám többször is előfordulhat, ott a keresés rossz részre vinne: az elejétől.
            for (uint64_t back = 0; !joined_; back = back ? back * 4 : info_.maxBlock) {
                const uint64_t from = target > back ? target - back : 0;
                FLAC__stream_decoder_flush(dec_);
                begin(from);
                if (FLAC__stream_decoder_seek_absolute(dec_, static_cast<FLAC__uint64>(static_cast<int64_t>(from) + first_)) && haveBlock_) {
                    skip_ = target - from;
                    return true;
                }
                if (from == 0 || back > uint64_t(info_.maxBlock) * 64) break;
            }
            // Végső eset: az elejétől
            begin(0);
            first_ = 0;                          // a számozás eltolását a place() az elejétől újra megállapítja
            if (!FLAC__stream_decoder_reset(dec_) || !FLAC__stream_decoder_process_until_end_of_metadata(dec_)) return false;
            skip_ = target;
            return true;
        } catch (...) {
            return false;
        }
    }

    bool formatChanged() const override { return formatChanged_; }

private:
    template <class Sample>
    bool nextPart(std::vector<Sample>& pcm, size_t& frames, bool& gap) noexcept {
        try {
            for (;;) {
                frames = 0;
                gap = false;
                if (!step(pcm, frames, gap)) return false;
                if (skip_ == 0) return true;
                const size_t drop = static_cast<size_t>(std::min<uint64_t>(skip_, frames));   // tekerés: a cél előtti rész
                skip_ -= drop;
                frames -= drop;
                if (frames == 0) continue;
                std::memmove(pcm.data(), pcm.data() + drop * info_.channels, frames * info_.channels * sizeof(Sample));
                return true;
            }
        } catch (...) {
            ended_ = true;
            return false;
        }
    }

    // ---- metaadat (natív fájl) ----

    bool readAt(uint64_t off, void* dst, size_t len) { return io_.seek(off) && io_.read(dst, len) == len; }

    /**
     * A blokkok bejárása a fájlban. A könyvtár egy rövid fejlécet kap (prefix_: „fLaC”, STREAMINFO, tekerési tábla), és utána a fájlt az
     * első hangkerettől. Ha egy blokk hossza túlmutat a fájlon, onnantól a könyvtár keresi meg az első keretet.
     */
    bool readMetadata(uint64_t pos, const Tags& tags) {
        std::vector<uint8_t> info(kStreamInfoLen), seekTable, block;
        bool haveInfo = false;
        for (uint32_t i = 0; i < kMaxMetaBlocks; ++i) {
            uint8_t h[4];
            if (io_.size - pos < 4 || !readAt(pos, h, 4)) break;
            const bool last = (h[0] & 0x80) != 0;
            const uint32_t type = h[0] & 0x7F, len = be24(h + 1);
            if (type == 127 || (type == FLAC__METADATA_TYPE_STREAMINFO) == haveInfo || len > io_.size - pos - 4) break;
            if (type == FLAC__METADATA_TYPE_STREAMINFO) {
                if (len < kStreamInfoLen || !readAt(pos + 4, info.data(), kStreamInfoLen)) return false;
                haveInfo = true;
            } else if ((type == FLAC__METADATA_TYPE_SEEKTABLE && len > 0 && len <= kMaxSeekTable && len % 18 == 0 && seekTable.empty()) ||
                       (type == FLAC__METADATA_TYPE_VORBIS_COMMENT && tags.comment) ||
                       (type == FLAC__METADATA_TYPE_PICTURE && len <= kMaxPictureBlock && tags.picture)) {
                block.resize(len);
                if (len && !readAt(pos + 4, block.data(), len)) return false;
                if (type == FLAC__METADATA_TYPE_SEEKTABLE) seekTable = block;
                else if (type == FLAC__METADATA_TYPE_VORBIS_COMMENT) parseComments(block, tags);
                else parsePicture(block, tags);
            }
            pos += 4 + uint64_t(len);
            if (last) break;
        }
        if (!haveInfo) return false;
        info_.maxBlock = std::max<uint32_t>(16, (uint32_t(info[2]) << 8) | info[3]);
        info_.sampleRate = be24(info.data() + 10) >> 4;
        info_.channels = ((info[12] >> 1) & 7u) + 1;
        info_.bitsPerSample = (((info[12] & 1u) << 4) | (info[13] >> 4)) + 1;
        info_.totalFrames = (uint64_t(info[13] & 0x0F) << 32) | be32(info.data() + 14);
        if (info_.sampleRate == 0 || info_.bitsPerSample < 4) return false;

        const auto addBlock = [this](uint32_t type, bool last, const std::vector<uint8_t>& b) {
            const uint8_t h[4] = { static_cast<uint8_t>(type | (last ? 0x80 : 0)), static_cast<uint8_t>(b.size() >> 16),
                                   static_cast<uint8_t>(b.size() >> 8), static_cast<uint8_t>(b.size()) };
            prefix_.insert(prefix_.end(), h, h + 4);
            prefix_.insert(prefix_.end(), b.begin(), b.end());
        };
        prefix_.assign({ 'f', 'L', 'a', 'C' });
        addBlock(FLAC__METADATA_TYPE_STREAMINFO, seekTable.empty(), info);
        if (!seekTable.empty()) addBlock(FLAC__METADATA_TYPE_SEEKTABLE, true, seekTable);
        base_ = pos;
        return true;
    }

    // ---- a könyvtár ----

    bool create(const Tags* tags) {
        if (dec_) return true;
        if (ended_) return false;
        dec_ = FLAC__stream_decoder_new();
        if (!dec_) return false;
        FLAC__stream_decoder_set_md5_checking(dec_, false);
        tags_ = tags;
        if (ogg_ || live_) {   // itt a könyvtár olvassa a metaadatot
            if (tags && tags->comment) FLAC__stream_decoder_set_metadata_respond(dec_, FLAC__METADATA_TYPE_VORBIS_COMMENT);
            if (tags && tags->picture) FLAC__stream_decoder_set_metadata_respond(dec_, FLAC__METADATA_TYPE_PICTURE);
        }
        vpos_ = 0;
        filePosValid_ = false;
        const bool seekable = static_cast<bool>(io_.seek);
        const auto init = ogg_ ? &FLAC__stream_decoder_init_ogg_stream : &FLAC__stream_decoder_init_stream;
        const auto st = init(dec_, &onRead, seekable ? &onSeek : nullptr, seekable ? &onTell : nullptr, seekable ? &onLength : nullptr,
                             seekable ? &onEof : nullptr, &onWrite, &onMeta, &onError, this);
        const bool ok = st == FLAC__STREAM_DECODER_INIT_STATUS_OK && FLAC__stream_decoder_process_until_end_of_metadata(dec_) &&
                        info_.sampleRate > 0 && info_.channels > 0 && info_.channels <= FLAC__MAX_CHANNELS;
        tags_ = nullptr;
        errors_ = false;
        if (!ok) ended_ = true;
        return ok;
    }

    uint64_t virtualSize() const { return prefix_.size() + (io_.size - base_); }

    static FLAC__StreamDecoderReadStatus onRead(const FLAC__StreamDecoder*, FLAC__byte* dst, size_t* bytes, void* u) {
        auto* s = static_cast<LibStream*>(u);
        size_t got = 0;
        try {
            if (s->live_) {
                got = s->io_.read(dst, std::min(*bytes, kLiveRead));
            } else if (s->vpos_ < s->prefix_.size()) {
                got = std::min<size_t>(*bytes, s->prefix_.size() - static_cast<size_t>(s->vpos_));
                std::memcpy(dst, s->prefix_.data() + s->vpos_, got);
            } else {
                if (!s->filePosValid_) s->filePosValid_ = s->io_.seek(s->base_ + (s->vpos_ - s->prefix_.size()));
                if (s->filePosValid_) got = s->io_.read(dst, *bytes);
            }
        } catch (...) {
            return FLAC__STREAM_DECODER_READ_STATUS_ABORT;
        }
        *bytes = got;
        s->vpos_ += got;
        return got ? FLAC__STREAM_DECODER_READ_STATUS_CONTINUE : FLAC__STREAM_DECODER_READ_STATUS_END_OF_STREAM;
    }
    static FLAC__StreamDecoderSeekStatus onSeek(const FLAC__StreamDecoder*, FLAC__uint64 off, void* u) {
        auto* s = static_cast<LibStream*>(u);
        if (off > s->virtualSize()) return FLAC__STREAM_DECODER_SEEK_STATUS_ERROR;
        s->vpos_ = off;
        s->filePosValid_ = false;
        return FLAC__STREAM_DECODER_SEEK_STATUS_OK;
    }
    static FLAC__StreamDecoderTellStatus onTell(const FLAC__StreamDecoder*, FLAC__uint64* off, void* u) {
        *off = static_cast<LibStream*>(u)->vpos_;
        return FLAC__STREAM_DECODER_TELL_STATUS_OK;
    }
    static FLAC__StreamDecoderLengthStatus onLength(const FLAC__StreamDecoder*, FLAC__uint64* len, void* u) {
        *len = static_cast<LibStream*>(u)->virtualSize();
        return FLAC__STREAM_DECODER_LENGTH_STATUS_OK;
    }
    static FLAC__bool onEof(const FLAC__StreamDecoder*, void* u) {
        const auto* s = static_cast<LibStream*>(u);
        return s->vpos_ >= s->virtualSize();
    }
    static void onError(const FLAC__StreamDecoder*, FLAC__StreamDecoderErrorStatus, void* u) { static_cast<LibStream*>(u)->errors_ = true; }

    static void onMeta(const FLAC__StreamDecoder*, const FLAC__StreamMetadata* m, void* u) {
        auto* s = static_cast<LibStream*>(u);
        try {
            if (m->type == FLAC__METADATA_TYPE_STREAMINFO) {
                const auto& si = m->data.stream_info;
                if (s->info_.sampleRate > 0) return;   // natív fájl: már megvan
                s->info_.sampleRate = si.sample_rate;
                s->info_.channels = si.channels;
                s->info_.bitsPerSample = si.bits_per_sample;
                s->info_.maxBlock = std::max(16u, static_cast<unsigned>(si.max_blocksize));
                s->info_.totalFrames = si.total_samples;
            } else if (m->type == FLAC__METADATA_TYPE_VORBIS_COMMENT && s->tags_ && s->tags_->comment) {
                const auto& c = m->data.vorbis_comment;
                for (uint32_t i = 0; i < c.num_comments; ++i)
                    if (c.comments[i].entry && c.comments[i].length)
                        s->tags_->comment(reinterpret_cast<const char*>(c.comments[i].entry), c.comments[i].length);
            } else if (m->type == FLAC__METADATA_TYPE_PICTURE && s->tags_ && s->tags_->picture) {
                const auto& p = m->data.picture;
                if (p.data && p.mime_type) s->tags_->picture(static_cast<uint32_t>(p.type), p.mime_type, p.data, p.data_length);
            }
        } catch (...) {
        }
    }

    /**
     * Egy kész, ellenőrzött keret. Hiányzó keretnél a könyvtár előbb csendet ír ugyanebben a lépésben; azt az utolsó, valódi keret
     * felülírja, mert a csendet mi pótoljuk (a fájl elején és végén is, és meg is jelöljük).
     */
    static FLAC__StreamDecoderWriteStatus onWrite(const FLAC__StreamDecoder*, const FLAC__Frame* f, const FLAC__int32* const* in, void* u) {
        auto* s = static_cast<LibStream*>(u);
        const uint32_t ch = f->header.channels, n = f->header.blocksize, bps = f->header.bits_per_sample;
        try {
            s->blockFrames_ = n;
            s->blockPos_ = static_cast<int64_t>(f->header.number.sample_number);
            s->blockFits_ = ch == s->info_.channels && f->header.sample_rate == s->info_.sampleRate && bps >= 4 && bps <= 32;
            if (s->blockFits_) {
                if (s->wide_) store(s->blockWide_, in, n, ch, bps);
                else store(s->block_, in, n, ch, bps);   // float: 24 bitig pontos
            }
        } catch (...) {
            return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
        }
        s->haveBlock_ = n > 0;
        return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
    }

    template <class Sample>
    static void store(std::vector<Sample>& block, const FLAC__int32* const* in, uint32_t n, uint32_t ch, uint32_t bps) {
        if (block.size() < size_t(n) * ch) block.resize(size_t(n) * ch);
        Sample* out = block.data();
        const Sample k = std::ldexp(static_cast<Sample>(1), 1 - static_cast<int>(bps));
        if (ch == 2) {
            const FLAC__int32 *l = in[0], *r = in[1];
            for (uint32_t i = 0; i < n; ++i) {
                out[2 * i] = static_cast<Sample>(l[i]) * k;
                out[2 * i + 1] = static_cast<Sample>(r[i]) * k;
            }
        } else {
            for (uint32_t c = 0; c < ch; ++c)
                for (uint32_t i = 0; i < n; ++i) out[size_t(i) * ch + c] = static_cast<Sample>(in[c][i]) * k;
        }
    }

    // ---- lejátszás ----

    void begin(uint64_t pos) {
        haveBlock_ = placed_ = ended_ = errors_ = false;
        gapLeft_ = skip_ = 0;
        pos_ = pos;
    }

    template <class Sample>
    bool step(std::vector<Sample>& pcm, size_t& frames, bool& gap) {
        for (;;) {
            if (gapLeft_ > 0) {
                frames = static_cast<size_t>(std::min<uint64_t>(gapLeft_, kGapChunk));
                if (skip_ >= gapLeft_) frames = static_cast<size_t>(std::min<uint64_t>(gapLeft_, SIZE_MAX / 2));   // úgyis eldobjuk
                gapLeft_ -= frames;
                pos_ += frames;
                if (skip_ >= frames) { skip_ -= frames; continue; }
                pcm.assign(frames * info_.channels, Sample(0));
                gap = true;
                return true;
            }
            if (haveBlock_) {
                if (!placed_ && !place()) return false;
                if (gapLeft_ > 0) continue;
                haveBlock_ = placed_ = false;
                errors_ = false;
                pos_ += blockFrames_;
                frames = blockFrames_;
                if (!blockFits_) { pcm.assign(frames * info_.channels, Sample(0)); gap = true; }   // más csatornaszámú vagy mintavételű keret a fájlban
                else if constexpr (std::is_same_v<Sample, double>) pcm.swap(blockWide_);
                else pcm.swap(block_);
                return true;
            }
            if (ended_ || !create(nullptr)) return false;
            while (!haveBlock_) {
                const bool ok = FLAC__stream_decoder_process_single(dec_);
                const auto st = FLAC__stream_decoder_get_state(dec_);
                if (haveBlock_) break;
                if (!ok || (st != FLAC__STREAM_DECODER_SEARCH_FOR_METADATA && st != FLAC__STREAM_DECODER_READ_METADATA &&
                            st != FLAC__STREAM_DECODER_SEARCH_FOR_FRAME_SYNC && st != FLAC__STREAM_DECODER_READ_FRAME)) {
                    ended_ = true;
                    // A sérült utolsó keret helye is megmarad. A félbevágott fájl végét (több keret) nem pótoljuk.
                    if (!live_ && errors_ && info_.totalFrames > pos_ && info_.totalFrames - pos_ <= info_.maxBlock) gapLeft_ = info_.totalFrames - pos_;
                    break;
                }
            }
            if (ended_ && gapLeft_ == 0) return false;
        }
    }

    /** A keret helye a számban: előtte hiányzó rész (gapLeft_), vagy a számozás eltolása (first_). false: a formátum megváltozott. */
    bool place() {
        placed_ = true;
        if (live_) {
            if (!blockFits_) { formatChanged_ = ended_ = true; haveBlock_ = false; return false; }
            return true;
        }
        const int64_t at = blockPos_ - first_;
        const int64_t missing = at - static_cast<int64_t>(pos_);
        if (missing == 0) return true;
        // Ismert hossznál a hiány a helyén marad. Ismeretlennél legfeljebb 5 mp vagy 50 keret (a könyvtár határa): a nagyobb ugrás és a
        // visszafelé lépő számozás egy hosszabb felvételből kivágott vagy összefűzött fájl, amely folyamatosan szól.
        const uint64_t limit = std::max<uint64_t>(5ull * info_.sampleRate, 50ull * info_.maxBlock);
        const bool atStart = pos_ == 0 && first_ == 0;
        const bool inside = info_.totalFrames > 0 && at >= 0 && static_cast<uint64_t>(at) + blockFrames_ <= info_.totalFrames;
        if (missing > 0 && ((inside && !atStart) || (static_cast<uint64_t>(missing) <= limit && (info_.totalFrames == 0 ? !atStart : inside))))
            gapLeft_ = static_cast<uint64_t>(missing);
        else {
            first_ = blockPos_ - static_cast<int64_t>(pos_);
            joined_ = joined_ || pos_ > 0;
        }
        return true;
    }

    Io io_;
    bool ogg_ = false, live_ = false;
    std::vector<uint8_t> prefix_;            // natív fájl: a könyvtárnak adott rövid fejléc
    uint64_t base_ = 0;                      // a fájlban itt kezdődik, ami a prefix_ után jön
    uint64_t vpos_ = 0;                      // a könyvtár olvasási helye (prefix_ + fájl)
    bool filePosValid_ = false;

    FLAC__StreamDecoder* dec_ = nullptr;
    const Tags* tags_ = nullptr;             // csak a megnyitás alatt
    bool errors_ = false;                    // hibát jelzett az utolsó kiadott keret óta

    std::vector<float> block_;               // a legutóbb kibontott keret
    std::vector<double> blockWide_;          // ugyanez, ha a fájl széles (wide_)
    uint32_t blockFrames_ = 0;
    int64_t blockPos_ = 0;                   // a sorszáma szerinti hely
    bool blockFits_ = false, haveBlock_ = false, placed_ = false;

    int64_t first_ = 0;                      // a szám elejének helye a keretek számozásában
    bool joined_ = false;                    // a számozás menet közben ugrott (összefűzött vagy átszerkesztett fájl)
    uint64_t pos_ = 0;                       // a következő kiadott keret helye a számban
    uint64_t gapLeft_ = 0, skip_ = 0;
    bool ended_ = false, formatChanged_ = false;
};

} // namespace

std::unique_ptr<Stream> Stream::openFile(Io io, uint64_t start, const Tags& tags) noexcept {
    try {
        auto s = std::make_unique<LibStream>();
        if (s->initFile(std::move(io), start, tags)) return s;
    } catch (...) {
    }
    return nullptr;
}

std::unique_ptr<Stream> Stream::openLive(Io io, bool ogg, const Tags& tags) noexcept {
    try {
        auto s = std::make_unique<LibStream>();
        if (s->initLive(std::move(io), ogg, tags)) return s;
    } catch (...) {
    }
    return nullptr;
}

} // namespace ee_analyzer::flac
