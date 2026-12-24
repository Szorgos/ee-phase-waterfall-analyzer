#pragma once
/**
 * Hallásvédelem ott, ahol a beállítás és a konvolver szűrője külön úton ér a láncba (Windows-plugin: közös memória; a
 * beállítást a hangszál olvassa, a szűrőt a lánc háttérszála, amely egy hosszú szűrő építése közben nem néz rá).
 *
 * Amíg a közös blokk szűrője és az utoljára átvett szűrő eltér, az új beállítás várhat egy másik szűrőre: ilyenkor a lánc
 * a régi beállítással megy tovább, a régi szűrővel együtt. Ha a szűrő a határidőig sem érkezik meg (például megszakadt az
 * írása), a beállítás életbe lép, de a konvolver egyik erősítése sem nőhet; a teljes érték a szűrő átvétele után jön.
 *
 * Csak a hangszál hívja; foglalás, zár és I/O nélkül.
 */
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include "param_block.hpp"

namespace ee_analyzer {

class IrParamGate {
public:
    enum class Action {
        None,   // nincs teendő
        Hold,   // új beállítás van, de a szűrőjére vár
        Safe,   // életbe léphet, de a konvolver erősítései nem nőhetnek (safeParams)
        Full,   // életbe léphet
    };
    static constexpr double kMaxWaitSec = 3.0;

    /**
     * Blokkonként egyszer, a beállítás kiolvasása UTÁN olvasott szűrő-sorszámmal.
     * @param fresh van-e még nem alkalmazott beállítás
     * @param irShared a közös blokk szűrőjének sorszáma (0: még nem volt; páratlan: épp íródik)
     * @param irTaken a láncnak átadott legutóbbi szűrő sorszáma
     */
    Action update(bool fresh, uint32_t irShared, uint32_t irTaken, size_t frames, double sampleRate) {
        if (irShared == 0 || irShared == irTaken) {
            waited_ = 0;
            waitingFor_ = 0;
            const bool apply = fresh || reduced_;
            reduced_ = false;
            return apply ? Action::Full : Action::None;
        }
        // Páratlan (épp íródó) és utána páros sorszám ugyanaz a szűrő: az íródás ideje is a várakozásba számít
        const uint32_t target = (irShared + 1u) & ~1u;
        if (target != waitingFor_) {
            waitingFor_ = target;
            waited_ = 0;
        }
        const double limit = kMaxWaitSec * std::max(1.0, sampleRate);
        if (static_cast<double>(waited_) < limit) {
            waited_ += frames;
            return fresh ? Action::Hold : Action::None;
        }
        if (!fresh) return Action::None;
        reduced_ = true;
        return Action::Safe;
    }

    /** A `next` beállítás, de a konvolver erősítései nem nagyobbak a `playing`-nél; a régi szűrő automatikus szintje marad. */
    static ParamData safeParams(const ParamData& playing, const ParamData& next) {
        ParamData d = next;
        d.convInputGainDb = std::min(playing.convInputGainDb, next.convInputGainDb);
        d.convOutputGainDb = std::min(playing.convOutputGainDb, next.convOutputGainDb);
        d.convDryDb = std::min(playing.convDryDb, next.convDryDb);
        d.convWetDb = std::min(playing.convWetDb, next.convWetDb);
        d.convAutogain = playing.convAutogain;
        d.convIrWidth = playing.convIrWidth;
        return d;
    }

    /**
     * A hangszál teljes lépése, blokkonként egyszer: az új beállítás kiolvasása, és ha életbe léphet, `apply(beállítás)`.
     * A szűrő sorszámát a beállítás kiolvasása UTÁN nézi: így a beállítás előtt írt szűrő biztosan látszik.
     * @param current a láncban lévő beállítás, @param appliedSeq a hozzá tartozó sorszám (mindkettőt frissíti)
     */
    template <class Apply>
    void poll(const ParamBlock& params, const std::atomic<uint32_t>& irShared, const std::atomic<uint32_t>& irTaken,
              ParamData& current, uint32_t& appliedSeq, size_t frames, double sampleRate, Apply&& apply) {
        const uint32_t seq = params.currentSeq();
        const bool fresh = seq != appliedSeq && (seq & 1u) == 0;
        ParamData next;
        uint32_t readSeq = appliedSeq;
        if ((fresh || reduced_) && !params.tryRead(next, readSeq)) return;   // épp írják: a következő blokkban újra
        const uint32_t ir = irShared.load(std::memory_order_acquire);
        const Action act = update(readSeq != appliedSeq, ir, irTaken.load(std::memory_order_acquire), frames, sampleRate);
        if (act != Action::Safe && act != Action::Full) return;
        current = act == Action::Safe ? safeParams(current, next) : next;
        appliedSeq = readSeq;
        apply(static_cast<const ParamData&>(current));
    }

    /** A legutóbbi alkalmazás csökkentett volt: a teljes beállítás a szűrő átvételére vár. */
    bool reduced() const { return reduced_; }

private:
    uint64_t waited_ = 0;       // ennyi mintát várt az új beállítás a `waitingFor_` sorszámú szűrőre
    uint32_t waitingFor_ = 0;
    bool reduced_ = false;      // a teljes beállítás még hátravan (Safe után)
};

} // namespace ee_analyzer
