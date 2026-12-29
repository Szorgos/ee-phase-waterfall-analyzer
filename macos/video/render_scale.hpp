#pragma once
/**
 * @file render_scale.hpp
 * @brief Mekkora képet rajzoljon a videófolyamat: ha a gép nem győzi, kisebbet, és a rendszer nagyítja fel.
 *
 * Miért kell: ha egy kocka tovább készül, mint amennyi ideig látszik, a kép a rajzolási idő kétszeresével marad a hang mögött
 * (mérve: 100 ms-os kockánál 205, 200 ms-osnál 396 ms), és ezt a libmpv nem veszi észre. A hangot eltolni nem jó: a kis
 * változást a libmpv nem követi, a nagy új összehangolást kér, ami megakasztja a hangot.
 */
#include <algorithm>
#include <cstddef>
#include <iterator>

namespace aq_mac_video {

class RenderScale {
public:
    static constexpr double kSteps[] = { 1.0, 0.75, 0.5, 0.35, 0.25 };
    static constexpr int kSlowFrames = 8;       // ennyi lassú kocka után lép: egy-egy akadás nem számít
    static constexpr double kPart = 0.8;        // a kocka idejének ekkora része juthat a rajzolásra

    /** Új film: teljes méret. fps <= 0: ismeretlen. */
    void film(double fps) {
        budget_ = kPart / std::clamp(fps > 0 ? fps : 30.0, 10.0, 60.0);
        step_ = 0;
        slow_ = 0;
    }
    /** Egy kocka rajzolási ideje (s); igaz, ha a következő már kisebb. Film közben nem lép vissza: a kép ne ugráljon. */
    bool add(double seconds) {
        slow_ = seconds > budget_ ? slow_ + 1 : std::max(0, slow_ - 1);
        if (slow_ < kSlowFrames || step_ + 1 >= std::size(kSteps)) return false;
        ++step_;
        slow_ = 0;
        return true;
    }
    double scale() const { return kSteps[step_]; }
    int size(int full) const { return full <= 0 ? 0 : std::max(16, static_cast<int>(full * scale() + 0.5)); }

private:
    double budget_ = kPart / 30.0;
    size_t step_ = 0;
    int slow_ = 0;
};

} // namespace aq_mac_video
