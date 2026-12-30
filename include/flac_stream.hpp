#pragma once
/**
 * @file flac_stream.hpp
 * @brief FLAC és Ogg FLAC dekódolása a libFLAC magjával (third_party/decoders/flac), a könyvtár fejlécei nélkül.
 *
 * A natív fájl metaadatait itt olvassuk, korlátokkal, és a könyvtár csak a STREAMINFO-t, a tekerési táblát és a hangot kapja. Minden
 * keretet a saját ellenőrző összege igazol; a sérült vagy hiányzó keret helyén csend jön (gap), a hossz megmarad. Kivétel nem lép ki.
 */
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ee_analyzer::flac {

struct Info {
    uint32_t sampleRate = 0, channels = 0, bitsPerSample = 0;
    uint32_t maxBlock = 0;       // a leghosszabb keret mintakeretben
    uint64_t totalFrames = 0;    // 0: ismeretlen
};

/** A bájtok helye. Ha nincs seek, a folyam csak előre olvasható (internetrádió). */
struct Io {
    std::function<size_t(void* dst, size_t len)> read;   // 0: nincs több
    std::function<bool(uint64_t offset)> seek;
    uint64_t size = 0;
};

struct Tags {
    std::function<void(const char* text, size_t len)> comment;                                       // egy Vorbis-megjegyzés
    std::function<void(uint32_t type, const std::string& mime, const uint8_t* data, size_t size)> picture;
};

class Stream {
public:
    virtual ~Stream() = default;
    /**
     * Fájl (seek kell hozzá): a start helyen „fLaC” vagy „OggS” áll. nullptr: nem FLAC, vagy a fejléce hibás. A natív fájl
     * megnyitása hangot nem dekódol.
     */
    static std::unique_ptr<Stream> openFile(Io io, uint64_t start, const Tags& tags) noexcept;
    /** Élő folyam: a hangkeretek sorszámát nem nézi (közben is be lehet kapcsolódni), csendet nem pótol. */
    static std::unique_ptr<Stream> openLive(Io io, bool ogg, const Tags& tags) noexcept;

    const Info& info() const { return info_; }
    /** 24 bitnél több bites fájl: a hangot a nextWide() adja, pontosan (a next() ilyenkor hamis). Élő folyam soha nem ilyen. */
    bool wide() const { return wide_; }
    /** A következő rész a pcm elejére, csatornánként váltakozva; gap: sérült vagy hiányzó keret helyén csend. false: vége. */
    virtual bool next(std::vector<float>& pcm, size_t& frames, bool& gap) noexcept = 0;
    virtual bool nextWide(std::vector<double>& pcm, size_t& frames, bool& gap) noexcept = 0;
    /** A következő next() pontosan ettől a kerettől ad hangot. */
    virtual bool seek(uint64_t frame) noexcept = 0;
    /** Élő folyam: menet közben más lett a mintavétel vagy a csatornaszám; ilyenkor a next() false. */
    virtual bool formatChanged() const = 0;

protected:
    Info info_;
    bool wide_ = false;
};

} // namespace ee_analyzer::flac
