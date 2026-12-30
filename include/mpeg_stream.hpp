#pragma once
/**
 * @file mpeg_stream.hpp
 * @brief MPEG-hang (MP3, Layer II, Layer I) fájlból: keretek, szünetmentes vágás, tekerés. A keret hangját a minimp3 (dr_mp3.h) bontja ki.
 *
 * A kereteket itt keressük és számoljuk, ezért a sérült keret helye megmarad (csend), a tekerés pontos, és az összefűzött fájl végig
 * szól. A kódoló elő- és utótöltését a LAME-kiterjesztés, ennek hiányában az iTunSMPB alapján vágjuk le. A címkéket a hívó olvassa,
 * és a hangadat határait adja meg. Kivétel nem lép ki.
 */
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ee_analyzer::mpeg {

/** Olvasás a megadott helyről; a fájl végén kevesebbet ad. */
using ReadAt = std::function<size_t(uint64_t offset, void* dst, size_t len)>;

/** Az iTunSMPB mezői: elő- és utótöltés, a zene hossza mintakeretben. */
struct Smpb {
    uint32_t delay = 0, padding = 0;
    uint64_t length = 0;             // 0: nincs iTunSMPB
};

class Stream {
public:
    virtual ~Stream() = default;
    /**
     * A hangadat a fájl [begin, end) része. nullptr: nincs benne MPEG-keret.
     * probe (zenetár): a hosszt csak a Xing / Info / VBRI fejlécből veszi (különben 0, ismeretlen), a fájlt nem olvassa végig.
     */
    static std::unique_ptr<Stream> open(ReadAt read, uint64_t begin, uint64_t end, const Smpb& smpb, bool probe) noexcept;

    uint32_t sampleRate() const { return rate_; }
    uint32_t channels() const { return ch_; }
    uint64_t totalFrames() const { return total_; }
    /** A következő rész a pcm elejére, csatornánként váltakozva; gap: sérült keret helyén csend. false: vége. */
    virtual bool next(std::vector<float>& pcm, size_t& frames, bool& gap) noexcept = 0;
    /** A következő next() pontosan ettől a mintakerettől ad hangot, bitre azonosan a folyamatos lejátszással. */
    virtual bool seek(uint64_t frame) noexcept = 0;

protected:
    uint32_t rate_ = 0, ch_ = 0;
    uint64_t total_ = 0;
};

} // namespace ee_analyzer::mpeg
