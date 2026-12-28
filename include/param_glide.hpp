#pragma once
/**
 * @file param_glide.hpp
 * @brief Kattanásmentes paraméterváltás szóló hang közben: simuló érték (Glide) és két példány közti átúsztatás (UnitFade).
 *
 * Húzás közben 16–40 ms-onként jön új érték. Egy átmenet kGlideMs hosszú, az első két deriváltja a két végén 0, ezért az
 * oldalsávja a hangtól 330 Hz-re már kicsi. Ha átmenet közben jön új érték, az megvárja a végét, és onnan indul: így húzásnál
 * sincs törés, és a hang legfeljebb két átmenetnyivel (40 ms) marad le a csúszkától.
 *
 * Az átmenet mintában számol, ezért az eredmény a hívások méretétől független. Álló értéknél egyik sem nyúl a jelhez. Valós
 * idejű: nincs foglalás, zár, kivétel.
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ee_analyzer {

constexpr double kGlideMs = 20.0;

inline uint32_t glideSamples(double sr, double ms = kGlideMs) {
    return static_cast<uint32_t>(std::max(1L, std::lround(ms * 0.001 * sr)));
}

/** Az átmenet alakja: 0 → 0, 1 → 1, simán induló és simán érkező. */
inline double glideShape(double x) { return x * x * x * (x * (x * 6.0 - 15.0) + 10.0); }

/** Egy simuló érték. A végén pontosan a beállított érték. */
template <class T>
class GlideT {
public:
    explicit GlideT(T v = T(1)) : cur_(v), from_(v), to_(v), want_(v) {}

    void setLength(uint32_t samples) { len_ = std::max(1u, samples); snap(); }
    void set(T v) { want_ = v; }
    /** A legutóbb beállított érték azonnal él. */
    void snap() { cur_ = from_ = to_ = want_; left_ = 0; }
    void snap(T v) { want_ = v; snap(); }

    /** Áll-e az érték (ha igen, a value() a beállított). */
    bool still() const { return left_ == 0 && cur_ == want_; }
    T value() const { return cur_; }
    T target() const { return want_; }

    /** A következő minta értéke. */
    T next() {
        if (left_ == 0) {
            if (cur_ == want_) return cur_;
            from_ = cur_;
            to_ = want_;
            left_ = len_;
        }
        if (--left_ == 0) return cur_ = to_;
        const double x = 1.0 - static_cast<double>(left_) / static_cast<double>(len_);
        return cur_ = static_cast<T>(from_ + (static_cast<double>(to_) - from_) * glideShape(x));
    }

    /** A jel szorzása; álló 1,0-nál a jel érintetlen. */
    void apply(float* L, float* R, size_t n) {
        size_t i = 0;
        for (; i < n && !still(); ++i) {
            const T g = next();
            L[i] *= g;
            R[i] *= g;
        }
        if (cur_ == T(1)) return;
        for (; i < n; ++i) { L[i] *= cur_; R[i] *= cur_; }
    }

private:
    uint32_t len_ = 960, left_ = 0;
    T cur_, from_, to_, want_;
};
using Glide = GlideT<float>;

/**
 * Egy hangmodul beállításának váltása: az új beállítás a futó példány másolatába kerül, a kettő kGlideMs ideig együtt fut, és
 * a kimenet az újra úszik át. Álló beállításnál egy példány fut, közvetlenül.
 *
 * Unit: másolható állapot (azonos mérettel foglalás nélkül), set(const Params&) és process(float*, float*, size_t).
 * Params: másolható, operator==.
 */
template <class Unit, class Params>
class UnitFade {
public:
    /** Új mintavétel (nem valós idejű): az üres példány; a beállítás megmarad. */
    void init(const Unit& u, double sr) {
        unit_[0] = u;
        unit_[1] = u;
        cur_ = 0;
        len_ = glideSamples(sr);
        settle();
    }

    /** Új beállítás. Ha a példány az indulás vagy a settle() óta még nem szólt, azonnal él. */
    void update(const Params& p) {
        want_ = p;
        if (!live_) settle();
    }

    /** A legutóbbi beállítás azonnal él (néma pillanatban). */
    void settle() {
        unit_[cur_].set(want_);
        now_ = want_;
        left_ = 0;
        live_ = false;
    }

    void process(float* L, float* R, size_t n) {
        live_ = true;
        while (n > 0) {
            if (left_ == 0) {
                if (want_ == now_) {
                    unit_[cur_].process(L, R, n);
                    return;
                }
                unit_[cur_ ^ 1] = unit_[cur_];
                unit_[cur_ ^ 1].set(want_);
                now_ = want_;
                left_ = len_;
            }
            const size_t m = std::min<size_t>({ n, left_, kWork });
            std::memcpy(tmp_[0], L, m * sizeof(float));
            std::memcpy(tmp_[1], R, m * sizeof(float));
            unit_[cur_].process(tmp_[0], tmp_[1], m);
            unit_[cur_ ^ 1].process(L, R, m);
            for (size_t i = 0; i < m; ++i) {
                if (--left_ == 0) break;   // az utolsó minta már az új példányé
                const float w = static_cast<float>(glideShape(1.0 - static_cast<double>(left_) / static_cast<double>(len_)));
                L[i] = tmp_[0][i] + w * (L[i] - tmp_[0][i]);
                R[i] = tmp_[1][i] + w * (R[i] - tmp_[1][i]);
            }
            if (left_ == 0) cur_ ^= 1;
            L += m;
            R += m;
            n -= m;
        }
    }

    /** Az új beállítás példánya (átmenet közben az, amelyikre átúszik). */
    Unit& unit() { return unit_[left_ > 0 ? cur_ ^ 1 : cur_]; }
    const Unit& unit() const { return unit_[left_ > 0 ? cur_ ^ 1 : cur_]; }

private:
    static constexpr size_t kWork = 256;
    Unit unit_[2]{};
    Params want_{}, now_{};
    int cur_ = 0;
    uint32_t len_ = 960, left_ = 0;
    bool live_ = false;   // szólt-e az indulás vagy a legutóbbi settle() óta
    float tmp_[2][kWork] = {};
};

} // namespace ee_analyzer
