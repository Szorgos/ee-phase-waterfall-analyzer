#pragma once
/**
 * @file ir_curve.hpp
 * @brief A konvolver betöltött szűrőjének frekvenciamenete a felületnek ("ir_curve" válasz).
 *
 * A görbe abból a kernelből készül, amelyet a lánc is kap: ugyanaz az ee::prepareConvKernel ugyanazokkal a beállításokkal
 * (kimeneti ráta, sztereó szélesség, automatikus szint). Nem valós idejű: foglal, és hosszú szűrőnél másodpercekig is
 * tarthat; a híd háttérszálon hívja, az eredményt az IrCurveCache tartja meg.
 */
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "ee_dsp.hpp"
#include "ir_data.hpp"

namespace ee_analyzer {

/** A rács: 20 Hz – 20 kHz, oktávonként kb. 24 pont, log-egyenközű. */
inline constexpr size_t kIrCurvePoints = 241;
/** A teljes kioltás (−végtelen dB) helyett ez az érték megy ki. */
inline constexpr double kIrCurveFloorDb = -120.0;

struct IrCurve {
    // A név, a ráta és a csatornaszám a betöltött szűrőé, ugyanaz, mint a state.ir mezői: a felület ebből tudja, hogy a
    // görbe a most betöltött szűrőé. (Maga a görbe a kimenet rátájára alakított kernelből készül.)
    std::string name;
    uint32_t sampleRate = 0;
    uint32_t channels = 0;     // 1, 2 vagy 4 (4: a görbe az egyenes ágaké, LL és RR); 0: nincs szűrő
    std::vector<float> freqs, leftDb, rightDb;
};

/** Minden, amitől a görbe függ. A szűrőt a tartalmának lenyomata azonosítja. */
struct IrCurveKey {
    uint64_t content = 0;
    uint32_t rate = 0;
    int32_t width = 100;
    bool autogain = false;
    bool operator==(const IrCurveKey&) const = default;
};

namespace ircurve_detail {

/** 64 bites FNV-1a a szűrő nevére, rátájára és minden csatornájára (a négycsatornás áthallás-ágakéra is). */
inline uint64_t contentHash(const IrData& ir) {
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](uint32_t v) { h = (h ^ v) * 0x100000001b3ull; };
    mix(ir.sampleRate);
    mix(static_cast<uint32_t>(ir.name.size()));
    for (unsigned char c : ir.name) mix(c);
    for (const auto* v : { &ir.left, &ir.right, &ir.lr, &ir.rl }) {
        mix(static_cast<uint32_t>(v->size()));
        for (float f : *v) {
            uint32_t u;
            std::memcpy(&u, &f, 4);
            mix(u);
        }
    }
    return h;
}

/**
 * |H(f)| dB-ben, pontosan az f frekvencián (közvetlen Fourier-összeg, dupla pontossággal; nincs rácsra kerekítés, ezért
 * egy hosszú szűrő keskeny csúcsa is a helyén van). A forgó fázisokat 16 párhuzamos sáv számolja, blokkonként újra
 * felvéve, így a kerekítési hiba nem gyűlik.
 */
inline double magnitudeDb(const std::vector<float>& h, double f, double rate) {
    constexpr size_t kLanes = 16, kBlock = 4096;
    const double w = 2.0 * 3.14159265358979323846 * f / rate;
    const double sr = std::cos(w * kLanes), si = -std::sin(w * kLanes);
    std::array<double, kLanes> ar{}, ai{}, pr{}, pi{};
    const size_t n = h.size();
    for (size_t start = 0; start < n; start += kBlock) {
        const size_t end = std::min(n, start + kBlock);
        for (size_t k = 0; k < kLanes; ++k) {
            const double a = w * static_cast<double>(start + k);
            pr[k] = std::cos(a);
            pi[k] = -std::sin(a);
        }
        size_t i = start;
        for (; i + kLanes <= end; i += kLanes) {
            const float* x = h.data() + i;
            for (size_t k = 0; k < kLanes; ++k) {
                const double v = x[k];
                ar[k] += v * pr[k];
                ai[k] += v * pi[k];
                const double r = pr[k] * sr - pi[k] * si;
                pi[k] = pr[k] * si + pi[k] * sr;
                pr[k] = r;
            }
        }
        for (size_t k = 0; i < end; ++i, ++k) {
            ar[k] += h[i] * pr[k];
            ai[k] += h[i] * pi[k];
        }
    }
    double re = 0.0, im = 0.0;
    for (size_t k = 0; k < kLanes; ++k) { re += ar[k]; im += ai[k]; }
    const double mag = std::hypot(re, im);
    return mag > 0.0 ? std::max(kIrCurveFloorDb, 20.0 * std::log10(mag)) : kIrCurveFloorDb;
}

} // namespace ircurve_detail

/**
 * Az `ir` szűrőből készült `k` kernel görbéje a rácson; a kimenet fél mintavételi rátájától a pontok kimaradnak.
 * Érvénytelen kernelnél üres freqs.
 */
inline IrCurve irCurveOfKernel(const ee::ConvKernel& k, const IrData& ir) {
    IrCurve c;
    c.name = ir.name;
    c.sampleRate = ir.sampleRate;
    c.channels = ir.channels();
    if (!k.valid()) return c;
    const bool same = k.left == k.right;   // mono szűrő: a két oldal azonos
    for (size_t i = 0; i < kIrCurvePoints; ++i) {
        const double f = 20.0 * std::pow(1000.0, static_cast<double>(i) / static_cast<double>(kIrCurvePoints - 1));
        if (f >= 0.5 * k.rate) break;
        const double l = ircurve_detail::magnitudeDb(k.left, f, k.rate);
        c.freqs.push_back(static_cast<float>(f));
        c.leftDb.push_back(static_cast<float>(l));
        c.rightDb.push_back(static_cast<float>(same ? l : ircurve_detail::magnitudeDb(k.right, f, k.rate)));
    }
    return c;
}

/** A már kiszámolt görbék (a legutóbbi néhány: rátaváltás oda-vissza ne számoljon újra). Nem szálbiztos. */
class IrCurveCache {
public:
    static constexpr size_t kMaxEntries = 4;

    /** A szűrő görbéje; üres szűrőnél csatorna és pont nélkül. A `computed` nő, ha számolni kellett. */
    const IrCurve& get(const IrData& ir, uint32_t rate, int32_t width, bool autogain, uint64_t& computed) {
        static const IrCurve none;
        if (ir.empty()) return none;
        const IrCurveKey key{ ircurve_detail::contentHash(ir), rate, width, autogain };
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (entries_[i].first == key) {
                std::rotate(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(i),
                            entries_.begin() + static_cast<std::ptrdiff_t>(i) + 1);   // a legutóbb használt elöl
                return entries_.front().second;
            }
        }
        IrCurve c = irCurveOfKernel(
            ee::prepareConvKernel(ir.left, ir.right, ir.sampleRate, rate, width, autogain, ir.lr, ir.rl), ir);
        ++computed;
        entries_.insert(entries_.begin(), { key, std::move(c) });
        if (entries_.size() > kMaxEntries) entries_.pop_back();
        return entries_.front().second;
    }

private:
    std::vector<std::pair<IrCurveKey, IrCurve>> entries_;
};

} // namespace ee_analyzer
