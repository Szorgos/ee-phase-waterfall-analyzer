#pragma once
/**
 * @file gap_fader.hpp
 * @brief Sérült részek lágy szélei a fájldekódereknek: a dekóder blokkokat ad (csomag, blokk), és megjelöli, melyik helyén áll
 *        pótolt csend. A csend előtti hang vége lehalkul, az utána jövő eleje felhangosodik (5 ms, emelt koszinusz), így nem kattan.
 *
 * Sérülés nélkül egyetlen minta sem változik: a szorzás csak a megjelölt csenddel határos blokkot éri. A következő blokkot csak
 * akkor kéri el, amikor a mostani utolsó 5 ms-a következik. A dekóder szálán fut (foglalhat és fájlból olvashat), nem a valós idejűn.
 *
 * A minta típusa float, a 24 bitnél finomabb forrásoké (AudioDecoder::wide) double. Az átmenet mindkettőnél a float érték szorzata:
 * a double folyam így a széleken is pontosan a float folyam finomabb változata, float-ra kerekítve bitre ugyanaz.
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

namespace ee_analyzer::player {

template <class Sample>
class BasicGapFader {
public:
    struct Block {
        std::vector<Sample> pcm;  // váltakozva; legalább frames * csatornaszám elem
        size_t frames = 0;
        bool gap = false;         // true: sérült adat helyén pótolt csend
    };

    void configure(uint32_t sampleRate, uint32_t channels) {
        ch_ = std::max<size_t>(1, channels);
        fade_ = std::clamp<size_t>(sampleRate / 200u, 32, 8192);
        reset();
    }

    /** Tekerés: a megkezdett és az előre kért blokk eldobása. */
    void reset() {
        cur_.frames = next_.frames = off_ = 0;
        cur_.gap = next_.gap = peeked_ = haveNext_ = false;
    }

    /** Tekerés után: a már dekódolt blokk átvétele (a pcm a régi pufferre cserélődik), az off-adik kerettől. */
    void start(std::vector<Sample>& pcm, size_t frames, bool gap, size_t off) {
        reset();
        cur_.pcm.swap(pcm);
        cur_.frames = frames;
        cur_.gap = gap;
        off_ = std::min(off, frames);
    }

    /** load(Block&) -> bool: a következő blokk; false: nincs több. A nulla hosszú blokk megengedett (átugorja). */
    template <class Load>
    size_t read(Sample* out, size_t frames, Load&& load) {
        size_t done = 0;
        while (done < frames) {
            if (off_ >= cur_.frames) {
                if (!advance(load)) break;
                continue;
            }
            const size_t body = cur_.gap ? cur_.frames : cur_.frames - std::min(fade_, cur_.frames);
            if (!peeked_ && off_ >= body) {
                peeked_ = true;
                haveNext_ = pull(next_, load);
                if (haveNext_ && next_.gap) ramp(cur_, cur_.frames - body, false);
            }
            const size_t n = std::min(frames - done, (peeked_ ? cur_.frames : body) - off_);
            std::memcpy(out + done * ch_, cur_.pcm.data() + off_ * ch_, n * ch_ * sizeof(Sample));
            done += n;
            off_ += n;
        }
        return done;
    }

private:
    template <class Load>
    static bool pull(Block& b, Load&& load) {
        do {
            b.frames = 0;
            b.gap = false;
            if (!load(b)) { b.frames = 0; return false; }
        } while (b.frames == 0);
        return true;
    }

    template <class Load>
    bool advance(Load&& load) {
        const bool afterGap = cur_.frames > 0 && cur_.gap;
        bool ok = haveNext_;
        if (peeked_) std::swap(cur_, next_);
        else ok = pull(cur_, load);
        peeked_ = haveNext_ = false;
        off_ = 0;
        if (!ok) { cur_.frames = 0; return false; }
        if (afterGap && !cur_.gap) ramp(cur_, std::min(fade_, cur_.frames), true);
        return true;
    }

    /** A blokk elejének felhangosítása (up), illetve a végének lehalkítása n kereten. */
    void ramp(Block& b, size_t n, bool up) const {
        constexpr double kPiD = 3.14159265358979323846;
        Sample* p = b.pcm.data() + (up ? 0 : (b.frames - n) * ch_);
        for (size_t i = 0; i < n; ++i) {
            const size_t k = up ? i : n - 1 - i;   // k: távolság a csendtől
            const float g = static_cast<float>(0.5 - 0.5 * std::cos(kPiD * static_cast<double>(k + 1) / static_cast<double>(n + 1)));
            for (size_t c = 0; c < ch_; ++c) p[i * ch_ + c] = static_cast<float>(p[i * ch_ + c]) * g;
        }
    }

    Block cur_, next_;
    size_t ch_ = 2, fade_ = 220, off_ = 0;
    bool peeked_ = false, haveNext_ = false;   // peeked_: a következő blokkot már elkértük; haveNext_: volt is
};

using GapFader = BasicGapFader<float>;

/** Mindkét pontosság egy dekóderben: egy megnyitott fájlnál mindig csak az egyik dolgozik. */
class DualGapFader {
public:
    template <class Sample>
    BasicGapFader<Sample>& of() {
        if constexpr (std::is_same_v<Sample, double>) return wide_;
        else return narrow_;
    }
    void configure(uint32_t sampleRate, uint32_t channels) {
        narrow_.configure(sampleRate, channels);
        wide_.configure(sampleRate, channels);
    }
    void reset() {
        narrow_.reset();
        wide_.reset();
    }

private:
    GapFader narrow_;
    BasicGapFader<double> wide_;
};

} // namespace ee_analyzer::player
