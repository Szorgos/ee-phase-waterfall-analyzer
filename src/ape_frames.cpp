/**
 * @file ape_frames.cpp
 * @brief A MACLib magjának (bitolvasó, előrejelzők, visszaalakítás) burka: fejléc, keretek, ellenőrző összeg (ape_frames.hpp).
 *
 * Csak ez a fájl látja a MACLib fejléceit. A keretbontás az SDK APEDecompressCore.cpp-jét követi, szál és közös puffer nélkül.
 */
#include "ape_frames.hpp"

#include "All.h"
#include "APEInfo.h"
#include "CRC.h"
#include "FloatTransform.h"
#include "NewPredictor.h"
#include "Old/NewPredictorOld.h"
#include "Old/UnBitArrayOld.h"
#include "Old/UnMACOld.h"
#include "Prepare.h"
#include "UnBitArray.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace ee_analyzer::ape {
namespace {

constexpr uint64_t kMaxJunk = 1u << 20;              // a fejléc előtt ennyi idegen bájtig keresünk (az SDK határa)
constexpr uint32_t kMaxHeaderPart = 1u << 20;        // a leíró és a fejléc mérete a fájl szerint
constexpr uint32_t kMaxFrames = 1u << 20;            // kb. 20 nap 44,1 kHz-en
constexpr uint64_t kMaxFrameBytes = 160u << 20;      // a legnagyobb keret, amit a kódoló írhat: 1 179 648 × 32 csatorna × 4 bájt

uint32_t le16(const uint8_t* p) { return p[0] | (uint32_t(p[1]) << 8); }
uint32_t le32(const uint8_t* p) { return le16(p) | (le16(p + 2) << 16); }

/** A könyvtár fájlfelülete egy [0, limit) tartomány fölött; csak olvas. */
class RangeIo final : public APE::IAPEIO {
public:
    explicit RangeIo(const ReadAt& read) : read_(read) {}
    void setLimit(uint64_t limit) { limit_ = static_cast<APE::int64>(limit); }

    int Open(const APE::str_utfn*, bool) override { return APE_ERROR_UNDEFINED; }
    int Close() override { return APE_ERROR_SUCCESS; }
    int Read(void* dst, APE::int64 n, APE::int64* got) override {
        const APE::int64 want = std::clamp<APE::int64>(limit_ - pos_, 0, std::max<APE::int64>(n, 0));
        const APE::int64 have = want > 0 ? static_cast<APE::int64>(read_(static_cast<uint64_t>(pos_), dst, static_cast<size_t>(want))) : 0;
        pos_ += have;
        if (got) *got = have;
        return APE_ERROR_SUCCESS;
    }
    int Write(const void*, APE::int64, APE::int64*) override { return APE_ERROR_IO_WRITE; }
    int Seek(APE::int64 to, APE::SeekMethod how) override {
        const APE::int64 p = to + (how == APE::SeekFileBegin ? 0 : how == APE::SeekFileCurrent ? pos_ : limit_);
        if (p < 0) return APE_ERROR_IO_READ;
        pos_ = p;
        return APE_ERROR_SUCCESS;
    }
    int Create(const APE::str_utfn*) override { return APE_ERROR_UNDEFINED; }
    int Delete() override { return APE_ERROR_UNDEFINED; }
    int SetEOF() override { return APE_ERROR_UNDEFINED; }
    unsigned char* GetBuffer(int*) override { return nullptr; }
    APE::int64 GetPosition() override { return pos_; }
    APE::int64 GetSize() override { return limit_; }

private:
    const ReadAt& read_;
    APE::int64 pos_ = 0, limit_ = 0;
};

/** A bitolvasó, amely azt is tudja, a fájl melyik bájtjánál jár (a következő keret kezdete). */
class BitSource {
public:
    virtual ~BitSource() = default;
    virtual APE::CUnBitArrayBase& bits() = 0;
    virtual void start(uint64_t offset, uint32_t remainder) = 0;
    virtual uint64_t position() const = 0;
};

template <class Base>
class TrackedBits final : public BitSource, private Base {
public:
    TrackedBits(APE::IAPEIO* io, uint32_t version) : Base(io, static_cast<APE::intn>(version), 0) {}
    APE::CUnBitArrayBase& bits() override { return *this; }
    void start(uint64_t offset, uint32_t remainder) override {
        if (this->FillAndResetBitArray(static_cast<APE::int64>(offset), static_cast<APE::int64>(remainder) * 8) != APE_ERROR_SUCCESS) throw 1;
        base_ = offset;
    }
    uint64_t position() const override { return base_ + (this->m_nCurrentBitIndex + 7) / 8; }
    int FillBitArray() override {
        base_ += static_cast<uint64_t>(this->m_nCurrentBitIndex >> 5) * 4;
        return Base::FillBitArray();
    }

private:
    uint64_t base_ = 0;
};

struct Header {
    Info info;
    uint32_t programVersion = 0, flags = 0;
    std::vector<uint64_t> offsets;   // a keretek kezdete a fájlban
    std::vector<uint8_t> seekBits;   // 3.80-ig a keret nem bájthatáron kezdődik
};

APE::WAVEFORMATEX waveFormat(const Info& i) {
    APE::WAVEFORMATEX w;
    w.wFormatTag = WAVE_FORMAT_PCM;
    w.nChannels = static_cast<uint16_t>(i.channels);
    w.nSamplesPerSec = i.sampleRate;
    w.wBitsPerSample = static_cast<uint16_t>(i.bitsPerSample);
    w.nBlockAlign = static_cast<uint16_t>(i.blockAlign);
    w.nAvgBytesPerSec = i.sampleRate * i.blockAlign;
    return w;
}

// ---------------------------------------------------------------- 3.93 és újabb

class CurrentReader final : public FrameReader {
public:
    CurrentReader(ReadAt read, uint64_t size, Header h) : read_(std::move(read)), io_(read_), size_(size), h_(std::move(h)) {
        info_ = h_.info;
        wave_ = waveFormat(info_);
        if (info_.version < 3990) source_ = std::make_unique<TrackedBits<APE::CUnBitArray3891To3989>>(&io_, info_.version);
        else source_ = std::make_unique<TrackedBits<APE::CUnBitArray>>(&io_, info_.version);
        makePredictors(false);
    }

    void begin(uint32_t index) noexcept override {
        index_ = index;
        done_ = 0;
        started_ = false;
        tries_ = 0;
        const uint64_t table = h_.offsets[index];
        // A keretek egymás után állnak: ha a tábla mást mond, mint ahol az előző ép keret véget ért, előbb az utóbbit próbáljuk
        const auto add = [&](uint64_t at, bool interim) { if (tries_ < try_.size()) try_[tries_++] = { at, interim }; };
        // Az 5.01–8.51-es kódolók 24 biten kissé más számítással írtak; a fájl nem jelöli, csak az összeg árulja el
        const bool maybeInterim = info_.bitsPerSample == 24 && info_.version >= 3950 && h_.programVersion < 13170;
        const bool follow = index > 0 && endOf_ == index && end_ != table;
        if (follow) add(end_, interim_);
        add(table, interim_);
        if (maybeInterim) {
            if (follow) add(end_, !interim_);
            add(table, !interim_);
        }
        try_i_ = 0;
    }

    Step step(uint32_t maxBlocks, std::vector<uint8_t>& raw) noexcept override {
        const uint32_t total = frameBlocks(index_);
        try {
            if (!started_) {
                raw.clear();
                done_ = 0;
                startFrame(try_[try_i_]);
                started_ = true;
            }
            const uint32_t n = std::min(maxBlocks, total - done_);
            const size_t from = raw.size();
            raw.resize(from + static_cast<size_t>(n) * info_.blockAlign);
            decode(raw.data() + from, n);
            crc_ = APE::CRC_update(crc_, raw.data() + from, static_cast<int>(raw.size() - from));
            done_ += n;
            if (done_ < total) return Step::More;
            source_->bits().Finalize();
            if (((crc_ ^ 0xFFFFFFFFu) >> 1) == storedCrc_) {
                endOf_ = index_ + 1;
                end_ = source_->position();
                if (info_.isFloat) APE::CFloatTransform::Process(reinterpret_cast<APE::uint32*>(raw.data()), static_cast<APE::int64>(raw.size() / 4));
                return Step::Done;
            }
        } catch (...) {
            // hibás bitfolyam (vagy elfogyott memória): mint az ellenőrző összeg eltérése
        }
        raw.clear();
        started_ = false;
        if (++try_i_ < tries_) return Step::More;
        try_i_ = 0;
        return Step::Bad;
    }

private:
    struct Try { uint64_t offset = 0; bool interim = false; };

    void makePredictors(bool interim) {
        using namespace APE;
        const int level = static_cast<int>(info_.level), bits = static_cast<int>(info_.bitsPerSample);
        const APE_VERSION v(static_cast<int>(info_.version), static_cast<int>(h_.programVersion), interim ? APE_VERSION_FLAG_INTERIM : 0);
        predictors_.clear();
        for (uint32_t c = 0; c < info_.channels; ++c) {
            if (info_.version < 3950) predictors_.push_back(std::make_unique<CPredictorDecompress3930to3950>(level, v));
            else if (interim) predictors_.push_back(std::make_unique<CPredictorDecompressInterim>(level, v, bits));
            else if (bits < 32) predictors_.push_back(std::make_unique<CPredictorDecompress3950toCurrent<int, short>>(level, v, bits));
            else predictors_.push_back(std::make_unique<CPredictorDecompress3950toCurrent<int64, int>>(level, v, bits));
        }
        interim_ = interim;
    }

    void startFrame(const Try& t) {
        if (t.interim != interim_ || predictors_.size() != info_.channels) makePredictors(t.interim);
        const uint64_t first = h_.offsets[0];
        if (t.offset < first || t.offset >= size_) throw 1;
        // A sérült adat olvasása nem futhat végig a fájlon. Ép keret is lehet a nyers hangnál jóval nagyobb (32 bites, ellenfázisú
        // teljes szintnél mért: 2,25-szoros)
        const uint64_t most = uint64_t(frameBlocks(index_)) * info_.blockAlign * 4 + 65536;
        io_.setLimit(std::min(size_, t.offset + most));
        const uint32_t rem = static_cast<uint32_t>((t.offset - first) % 4);
        source_->start(t.offset - rem, rem);
        APE::CUnBitArrayBase& b = source_->bits();
        crc_ = 0xFFFFFFFFu;
        storedCrc_ = b.DecodeValue(APE::CUnBitArrayBase::DECODE_VALUE_METHOD_UNSIGNED_INT);
        special_ = (storedCrc_ & 0x80000000u) ? b.DecodeValue(APE::CUnBitArrayBase::DECODE_VALUE_METHOD_UNSIGNED_INT) : 0;
        storedCrc_ &= 0x7FFFFFFFu;
        for (auto& p : predictors_) p->Flush();
        for (uint32_t c = 0; c < info_.channels; ++c) b.FlushState(states_[c]);
        b.FlushBitArray();
        lastX_ = 0;
    }

    void decode(uint8_t* out, uint32_t blocks) {
        APE::CUnBitArrayBase& b = source_->bits();
        const uint32_t ch = info_.channels, align = info_.blockAlign;
        if (ch > 2) {
            for (uint32_t i = 0; i < blocks; ++i, out += align) {
                for (uint32_t c = 0; c < ch; ++c) values_[c] = predictors_[c]->DecompressValue(b.DecodeValueRange(states_[c]), 0);
                prepare_.Unprepare(values_.data(), &wave_, out);
            }
            return;
        }
        const uint32_t silence = ch == 2 ? APE_SPECIAL_FRAME_LEFT_SILENCE | APE_SPECIAL_FRAME_RIGHT_SILENCE : APE_SPECIAL_FRAME_MONO_SILENCE;
        const bool mute = (special_ & silence) == silence;
        const bool single = ch == 1 || (special_ & APE_SPECIAL_FRAME_PSEUDO_STEREO) != 0;
        for (uint32_t i = 0; i < blocks; ++i, out += align) {
            int v[2] = { 0, 0 };
            if (mute) {
            } else if (single) {
                v[0] = predictors_[0]->DecompressValue(b.DecodeValueRange(states_[0]));
            } else if (info_.version >= 3950) {
                const APE::int64 y = b.DecodeValueRange(states_[1]);
                const APE::int64 x = b.DecodeValueRange(states_[0]);
                v[1] = predictors_[1]->DecompressValue(y, lastX_);
                v[0] = lastX_ = predictors_[0]->DecompressValue(x, v[1]);
            } else {
                v[0] = predictors_[0]->DecompressValue(b.DecodeValueRange(states_[0]));
                v[1] = predictors_[1]->DecompressValue(b.DecodeValueRange(states_[1]));
            }
            prepare_.Unprepare(v, &wave_, out);
        }
    }

    ReadAt read_;
    RangeIo io_;
    uint64_t size_;
    Header h_;
    APE::WAVEFORMATEX wave_;
    APE::CPrepare prepare_;
    std::unique_ptr<BitSource> source_;
    std::vector<std::unique_ptr<APE::IPredictorDecompress>> predictors_;
    std::array<APE::UNBIT_ARRAY_STATE, APE_MAXIMUM_CHANNELS> states_{};
    std::array<int, APE_MAXIMUM_CHANNELS> values_{};
    bool interim_ = false;

    uint32_t index_ = 0, done_ = 0;
    bool started_ = false;
    std::array<Try, 4> try_{};       // a keret lehetséges helye és számítási módja, sorban
    size_t tries_ = 0, try_i_ = 0;
    uint32_t crc_ = 0, storedCrc_ = 0, special_ = 0;
    int lastX_ = 0;
    uint32_t endOf_ = UINT32_MAX;    // az end_ ennek a keretnek a kezdete (az előző ép keret vége)
    uint64_t end_ = 0;
};

// ---------------------------------------------------------------- 3.93 előtti fájlok

/** A régi dekóder a fájl adatait ezen a felületen kérdezi. */
class OldFileInfo final : public APE::IAPEDecompress {
public:
    OldFileInfo(const Header& h, APE::IAPEIO* io, uint64_t size) : h_(h), io_(io), size_(size) {}
    int Initialize(APE::IAPEInfo*, APE::int64, APE::int64) override { return APE_ERROR_UNDEFINED; }
    int GetData(unsigned char*, APE::int64, APE::int64*, APE_GET_DATA_PROCESSING*) override { return APE_ERROR_UNDEFINED; }
    int Seek(APE::int64) override { return APE_ERROR_UNDEFINED; }
    int SetNumberOfThreads(int) override { return 1; }
    APE::int64 GetInfo(APE_INFO_FIELDS field, APE::int64 p1, APE::int64) override {
        const Info& i = h_.info;
        const bool inside = p1 >= 0 && p1 < static_cast<APE::int64>(i.frames);
        const size_t f = inside ? static_cast<size_t>(p1) : 0;
        switch (field) {
        case APE_INFO_FILE_VERSION: return i.version;
        case APE_INFO_COMPRESSION_LEVEL: return i.level;
        case APE_INFO_FORMAT_FLAGS: return h_.flags;
        case APE_INFO_CHANNELS: return i.channels;
        case APE_INFO_BLOCKS_PER_FRAME: return i.blocksPerFrame;
        case APE_INFO_FINAL_FRAME_BLOCKS: return i.finalFrameBlocks;
        case APE_INFO_TOTAL_FRAMES: return i.frames;
        case APE_INFO_IO_SOURCE: return APE_POINTER_TO_INT64_WITH_NAMESPACE(io_);
        case APE_INFO_SEEK_BYTE: return inside ? static_cast<APE::int64>(h_.offsets[f]) : 0;
        case APE_INFO_SEEK_BIT: return inside && f < h_.seekBits.size() ? h_.seekBits[f] : 0;
        case APE_INFO_FRAME_BYTES: {
            if (!inside) return APE_ERROR_UNDEFINED;
            const uint64_t end = f + 1 < h_.offsets.size() ? h_.offsets[f + 1] : size_;
            // Csak a puffer előtöltéséhez kell: a valódinál nagyobb érték nem árt, a túl nagyot levágjuk
            return end > h_.offsets[f] ? static_cast<APE::int64>(std::min<uint64_t>(end - h_.offsets[f], 1u << 24)) : 0;
        }
        case APE_INFO_WAVEFORMATEX: *reinterpret_cast<APE::WAVEFORMATEX*>(p1) = waveFormat(i); return APE_ERROR_SUCCESS;
        default: return 0;   // címke, záró bájtok, lista: nincs
        }
    }

private:
    const Header& h_;
    APE::IAPEIO* io_;
    uint64_t size_;
};

class OldReader final : public FrameReader {
public:
    OldReader(ReadAt read, uint64_t size, Header h) : read_(std::move(read)), io_(read_), h_(std::move(h)), file_(h_, &io_, size) {
        info_ = h_.info;
        io_.setLimit(size);
        if (decoder_.Initialize(&file_) != APE_ERROR_SUCCESS) throw 1;
    }
    void begin(uint32_t index) noexcept override { index_ = index; }
    /** Ezek a keretek rövidek (legfeljebb 294 912 minta), és a régi dekóder csak egyben adja őket. */
    Step step(uint32_t, std::vector<uint8_t>& raw) noexcept override {
        try {
            const uint32_t blocks = frameBlocks(index_);
            raw.assign(static_cast<size_t>(blocks) * info_.blockAlign, 0);
            int err = APE_ERROR_UNDEFINED;
            if (h_.offsets[index_] < static_cast<uint64_t>(io_.GetSize()) &&
                decoder_.DecompressFrame(raw.data(), static_cast<APE::int32>(index_), &err) == static_cast<APE::intn>(blocks) && err == APE_ERROR_SUCCESS)
                return Step::Done;
        } catch (...) {
        }
        raw.clear();
        return Step::Bad;
    }

private:
    ReadAt read_;
    RangeIo io_;
    Header h_;
    OldFileInfo file_;
    APE::CUnMACOld decoder_;
    uint32_t index_ = 0;
};

// ---------------------------------------------------------------- fejléc

bool knownLevel(uint32_t l) { return l >= 1000 && l <= 5000 && l % 1000 == 0; }

/** A keretek táblája: 32 bites helyek a fejléc kezdetétől; 4 GB fölött körbefordulnak. */
bool readOffsets(const ReadAt& read, uint64_t at, uint64_t base, uint32_t frames, std::vector<uint64_t>& out) {
    std::vector<uint8_t> t(static_cast<size_t>(frames) * 4);
    if (read(at, t.data(), t.size()) != t.size()) return false;
    out.resize(frames);
    uint64_t high = 0;
    uint32_t prev = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        const uint32_t v = le32(t.data() + size_t(i) * 4);
        if (v < prev && prev - v > 0x80000000u) high += uint64_t(1) << 32;   // kis visszalépés: hibás bejegyzés, nem körbefordulás
        out[i] = base + high + v;
        prev = v;
    }
    return true;
}

/** Fejléc a megadott helyen; false: nem az, vagy hibás. */
bool parseHeader(const ReadAt& read, uint64_t size, uint64_t at, Header& h) {
    uint8_t d[52] = {};
    if (read(at, d, 32) != 32 || (std::memcmp(d, "MAC ", 4) != 0 && std::memcmp(d, "MACF", 4) != 0)) return false;
    Info& i = h.info;
    i.version = le16(d + 4);
    uint64_t dataEnd = 0;   // 0: a fejléc nem mondja meg
    uint32_t entries = 0;
    uint64_t table = 0;
    if (i.version >= 3980) {
        uint8_t f[24];
        if (read(at, d, 52) != 52) return false;
        h.programVersion = le16(d + 6);
        const uint32_t descBytes = std::max(le32(d + 8), 52u), headBytes = std::max(le32(d + 12), 24u), tableBytes = le32(d + 16), wavBytes = le32(d + 20);
        if (descBytes > kMaxHeaderPart || headBytes > kMaxHeaderPart || read(at + descBytes, f, 24) != 24) return false;
        i.level = le16(f);
        h.flags = le16(f + 2);
        i.blocksPerFrame = le32(f + 4);
        i.finalFrameBlocks = le32(f + 8);
        i.frames = le32(f + 12);
        i.bitsPerSample = le16(f + 16);
        i.channels = le16(f + 18);
        i.sampleRate = le32(f + 20);
        i.isFloat = (h.flags & APE_FORMAT_FLAG_FLOATING_POINT) != 0;
        table = at + descBytes + headBytes;
        entries = tableBytes / 4;
        const uint64_t before = table + tableBytes + wavBytes, audio = (uint64_t(le32(d + 28)) << 32) | le32(d + 24);
        dataEnd = audio > UINT64_MAX - before ? UINT64_MAX : before + audio;   // képtelen hossz nem fordulhat körbe
    } else {
        i.level = le16(d + 6);
        h.flags = le16(d + 8);
        i.channels = le16(d + 10);
        i.sampleRate = le32(d + 12);
        const uint32_t wavBytes = le32(d + 16);
        i.frames = le32(d + 24);
        i.finalFrameBlocks = le32(d + 28);
        i.bitsPerSample = (h.flags & APE_FORMAT_FLAG_8_BIT) ? 8 : (h.flags & APE_FORMAT_FLAG_24_BIT) ? 24 : 16;
        i.blocksPerFrame = i.version >= 3950 ? 73728 * 4 : i.version >= 3900 || (i.version >= 3800 && i.level == APE_COMPRESSION_LEVEL_EXTRA_HIGH) ? 73728 : 9216;
        if (i.channels > 2 || i.level > APE_COMPRESSION_LEVEL_EXTRA_HIGH + (i.version >= 3950 ? 1000u : 0u)) return false;
        table = at + 32;
        if (h.flags & APE_FORMAT_FLAG_HAS_PEAK_LEVEL) table += 4;
        entries = i.frames;
        if (h.flags & APE_FORMAT_FLAG_HAS_SEEK_ELEMENTS) {
            uint8_t e[4];
            if (read(table, e, 4) != 4) return false;
            entries = le32(e);
            table += 4;
        }
        if (!(h.flags & APE_FORMAT_FLAG_CREATE_WAV_HEADER)) table += wavBytes;
    }
    if (i.finalFrameBlocks == 0 && i.frames > 0) { --i.frames; i.finalFrameBlocks = i.blocksPerFrame; }
    const bool bitsOk = i.isFloat ? i.bitsPerSample == 32 : i.bitsPerSample == 8 || i.bitsPerSample == 16 || i.bitsPerSample == 24 || i.bitsPerSample == 32;
    if (!knownLevel(i.level) || !bitsOk || i.channels == 0 || i.channels > APE_MAXIMUM_CHANNELS || i.sampleRate == 0 || i.sampleRate > 3072000 ||
        i.frames == 0 || i.frames > kMaxFrames || i.frames > entries || i.blocksPerFrame == 0 || i.finalFrameBlocks > i.blocksPerFrame) return false;
    i.blockAlign = i.bitsPerSample / 8 * i.channels;
    if (i.blocksPerFrame > (i.level == APE_COMPRESSION_LEVEL_INSANE ? 10000000u : 1000000u) || uint64_t(i.blocksPerFrame) * i.blockAlign > kMaxFrameBytes) return false;
    if (uint64_t(entries) * 4 > size || !readOffsets(read, table, at, i.frames, h.offsets) || h.offsets[0] >= size) return false;
    if (i.version <= 3800) {
        h.seekBits.resize(i.frames);
        if (read(table + uint64_t(entries) * 4, h.seekBits.data(), i.frames) != i.frames) return false;
    }
    // Félbevágott fájl: a hiányzó, és ha a következő kezdete már kívül esik, a félig meglévő keret sem része a számnak
    if (dataEnd == 0 || dataEnd > size) {
        bool cut = dataEnd > size;
        while (i.frames > 1 && (h.offsets[i.frames - 1] >= size || (i.frames < h.offsets.size() && h.offsets[i.frames] > size))) {
            --i.frames;
            i.finalFrameBlocks = i.blocksPerFrame;
            cut = true;
        }
        i.truncated = cut;
    }
    i.totalBlocks = uint64_t(i.frames - 1) * i.blocksPerFrame + i.finalFrameBlocks;
    return true;
}

/** A fejléc keresése a from helytől, legfeljebb 1 MB-on át. */
bool findHeader(const ReadAt& read, uint64_t size, uint64_t from, Header& h) {
    constexpr size_t kChunk = 65536;
    std::vector<uint8_t> buf(kChunk + 3);
    for (uint64_t pos = from; pos < size && pos - from < kMaxJunk; pos += kChunk) {
        const size_t n = read(pos, buf.data(), buf.size());
        for (size_t k = 0; k + 4 <= n; ++k) {
            if (buf[k] != 'M' || buf[k + 1] != 'A' || buf[k + 2] != 'C' || (buf[k + 3] != ' ' && buf[k + 3] != 'F')) continue;
            Header x;
            if (!parseHeader(read, size, pos + k, x)) continue;
            h = std::move(x);
            return true;
        }
        if (n < buf.size()) break;
    }
    return false;
}

} // namespace

std::unique_ptr<FrameReader> FrameReader::open(ReadAt read, uint64_t size) noexcept {
    try {
        // Az ID3v2 címkék átugrása; ha a hosszuk hibás, a fájl elejétől is keresünk
        uint64_t pos = 0;
        for (int i = 0; i < 8; ++i) {
            uint8_t t[10];
            if (read(pos, t, 10) != 10 || std::memcmp(t, "ID3", 3) != 0) break;
            pos += 10 + ((uint64_t(t[6] & 0x7F) << 21) | (uint32_t(t[7] & 0x7F) << 14) | (uint32_t(t[8] & 0x7F) << 7) | (t[9] & 0x7Fu)) + ((t[5] & 0x10) ? 10 : 0);
        }
        Header h;
        if (!findHeader(read, size, pos, h) && (pos == 0 || !findHeader(read, size, 0, h))) return nullptr;
        if (h.info.version < 3930) return std::make_unique<OldReader>(std::move(read), size, std::move(h));
        return std::make_unique<CurrentReader>(std::move(read), size, std::move(h));
    } catch (...) {
        return nullptr;
    }
}

} // namespace ee_analyzer::ape
