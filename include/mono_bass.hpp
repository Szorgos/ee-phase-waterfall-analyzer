#pragma once
/**
 * @file mono_bass.hpp
 * @brief Mono és mélyvágás. A mélyvágás a láncban a Preamp után, a Bass Enhancer előtt fut (processSubsonic), a
 *        mono-keverés a Stereo Tools után, a Crossfeed előtt (processMix).
 *
 * Két rész, mindkettő 24 dB/oktáves Linkwitz–Riley 4. rendű (két egymás utáni Butterworth 2. rendű szakasz):
 *   - Mélyvágás (10–35 Hz): a bal és a jobb csatornán, a teljes jelen (minimumfázisú IIR, késleltetés nélkül).
 *   - Mono-keverés (0–100 %, a határfrekvencia alatt; 40–250 Hz, alapérték 100 Hz): az oldalsó jel (S = (L−R)/2) mély
 *     részét veszi el, fáziskoherens (komplementer) módon:
 *         M_out = AP(M),   S_out = AP(S) − a·LP(S)
 *     ahol LP az LR4 aluláteresztő, AP pedig az LR4 felül- és aluláteresztő összege (HP + LP), ami pontosan egy
 *     másodrendű, Q = 1/√2 mindenáteresztő. A középső és az oldalsó jel így ugyanazt a fázisforgatást kapja, a
 *     szintjük nem változik (100 %-on S_out = HP(S)).
 *
 *     A korábbi képlet (S_out = (1−a)·S + a·HP(S)) a határfrekvencián hibás volt: ott HP = −0,5, ezért 67 % körül az
 *     oldalsó jel kioltott (bevágás), 100 %-on pedig a határfrekvencia körül a csak bal oldali basszus a jobb oldalon
 *     szólt hangosabban (0,25 / 0,75 a helyes 0,75 / 0,25 helyett), mert az oldalsó jel a középsőhöz képest fordított
 *     polaritású lett.
 *
 *     Ára: bekapcsolt keverésnél a teljes jel egy enyhe, mindkét csatornán azonos fázisforgatást kap a határfrekvencia
 *     körül (csoportkésleltetés a határfrekvencián 2·√2/ω, 100 Hz-en kb. 4,5 ms; egy oktávval feljebb kb. 1,3 ms).
 *     A szintje nem változik.
 *
 * Kikapcsolt modulnál (a láncban nem hívjuk) és 0 % keverésnél, vágás nélkül a kimenet bit-pontosan a bemenet. A 0 %
 * és a bekapcsolt keverés között a váltás 20 ms-os áttűnéssel megy (ennyi ideig a nyers és a forgatott jel keveredik).
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "param_block.hpp"

namespace ee_analyzer {
namespace mono {

constexpr double kPi = 3.14159265358979323846;
constexpr double kButterworthQ = 0.70710678118654752440;   // 1 / sqrt(2)
constexpr double kMonoHz = 100.0;                          // a mono-keverés felső határának alapértéke
constexpr double kMixRampMs = 20.0;                        // a keverés változása ennyi idő alatt simul

/** Másodrendű Butterworth-szakasz (RBJ-kialakítás, transzponált II. direkt alak), kétszeres pontosságú állapottal. */
class Biquad {
public:
    enum class Kind { HighPass, LowPass, AllPass };

    void design(Kind kind, double fc, double sr) {
        const double w0 = 2.0 * kPi * fc / sr;
        const double cw = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * kButterworthQ);
        const double a0 = 1.0 + alpha;
        switch (kind) {
        case Kind::HighPass:
            b0_ = (1.0 + cw) / (2.0 * a0); b1_ = -(1.0 + cw) / a0; b2_ = b0_;
            break;
        case Kind::LowPass:
            b0_ = (1.0 - cw) / (2.0 * a0); b1_ = (1.0 - cw) / a0; b2_ = b0_;
            break;
        case Kind::AllPass:
            b0_ = (1.0 - alpha) / a0; b1_ = -2.0 * cw / a0; b2_ = 1.0;
            break;
        }
        a1_ = -2.0 * cw / a0;
        a2_ = (1.0 - alpha) / a0;
    }

    double process(double x) {
        const double y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }

    void reset() { z1_ = z2_ = 0.0; }

private:
    double b0_ = 0.0, b1_ = 0.0, b2_ = 0.0, a1_ = 0.0, a2_ = 0.0;
    double z1_ = 0.0, z2_ = 0.0;
};

/** 24 dB/oktáves (Linkwitz–Riley 4.) felül- vagy aluláteresztő: két azonos Butterworth-szakasz sorba kötve. */
class LinkwitzRiley4 {
public:
    void design(Biquad::Kind kind, double fc, double sr) { a_.design(kind, fc, sr); b_.design(kind, fc, sr); }
    double process(double x) { return b_.process(a_.process(x)); }
    void reset() { a_.reset(); b_.reset(); }

private:
    Biquad a_, b_;
};

class MonoBass {
public:
    void setSampleRate(uint32_t sr) {
        sr_ = sr > 0 ? static_cast<double>(sr) : 48000.0;
        designMix();
        apM_.reset();
        apS_.reset();
        lpS_.reset();
        aStep_ = 1.0 / (kMixRampMs * 0.001 * sr_);
        const int32_t hz = subsonicHz();
        subHz_ = -1;   // a jelenlegi fc-t új mintavételi frekvencián tervezzük újra
        setSubsonic(hz);
    }

    /** A valós idejű szálon, a beállítás életbe lépésekor. */
    void update(const ParamData& d) {
        aTarget_ = std::clamp(static_cast<double>(d.monoAmount) / 100.0, 0.0, 1.0);
        setSubsonic(d.subsonicHz);
        // Új határfrekvencia: csak az együtthatók cserélődnek, az állapot marad (a csúszka húzása közben sincs kattanás)
        const double hz = std::clamp(static_cast<double>(d.monoFreqHz), 40.0, 250.0);
        if (hz != monoHz_) { monoHz_ = hz; designMix(); }
    }

    double monoHz() const { return monoHz_; }

    /** Mindkét rész egymás után (mélyvágás, majd mono-keverés). Csak bekapcsolt modulnál hívandó. */
    void process(float* L, float* R, size_t n) {
        processSubsonic(L, R, n);
        processMix(L, R, n);
    }

    /**
     * A mélyvágás külön: a láncban a Preamp után, a Bass Enhancer előtt fut, hogy a hallható tartomány alatti zörejből
     * a Bass Enhancer ne keltsen hallható felharmonikusokat. Vágás nélkül nem nyúl a jelhez.
     */
    void processSubsonic(float* L, float* R, size_t n) {
        if (subHz_ <= 0) return;
        for (size_t i = 0; i < n; ++i) {
            L[i] = static_cast<float>(subL_.process(L[i]));
            R[i] = static_cast<float>(subR_.process(R[i]));
        }
    }

    /**
     * A mono-keverés: a láncban a Stereo Tools után, a Crossfeed előtt. A szűrők állapota a modul teljes ideje alatt fut,
     * így a keverés be- és kikapcsolása nem indít tranzienst. g: a nyers és a fáziskoherens ág közti áttűnés (0 = nyers).
     */
    void processMix(float* L, float* R, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const double l = L[i], r = R[i];
            const double m = 0.5 * (l + r);
            const double s = 0.5 * (l - r);
            const double mAp = apM_.process(m);
            const double sAp = apS_.process(s);
            const double sLp = lpS_.process(s);
            if (aCur_ != aTarget_) aCur_ += std::clamp(aTarget_ - aCur_, -aStep_, aStep_);
            // Az áttűnés a keveréssel együtt indul, és csak akkor tér vissza a nyers jelre, ha a keverés már 0
            const double gTarget = (aTarget_ > 0.0 || aCur_ > 0.0) ? 1.0 : 0.0;
            if (gCur_ != gTarget) gCur_ += std::clamp(gTarget - gCur_, -aStep_, aStep_);
            if (gCur_ <= 0.0) continue;   // 0 %: a jel érintetlen (bit-pontos)
            const double sOut = sAp - aCur_ * sLp;
            double lo = mAp + sOut, ro = mAp - sOut;
            if (gCur_ < 1.0) { lo = l + gCur_ * (lo - l); ro = r + gCur_ * (ro - r); }
            L[i] = static_cast<float>(lo);
            R[i] = static_cast<float>(ro);
        }
    }

    void reset() {
        subL_.reset();
        subR_.reset();
        apM_.reset();
        apS_.reset();
        lpS_.reset();
    }

    int32_t subsonicHz() const { return subHz_ < 0 ? 0 : subHz_; }

private:
    void setSubsonic(int32_t hz) {
        if (hz == subHz_) return;
        subHz_ = hz;
        if (subHz_ > 0) {
            subL_.design(Biquad::Kind::HighPass, static_cast<double>(subHz_), sr_);
            subR_.design(Biquad::Kind::HighPass, static_cast<double>(subHz_), sr_);
        }
        subL_.reset();
        subR_.reset();
    }

    /** A mono-keverés szűrői a határfrekvencián; csak az együtthatók cserélődnek, az állapot marad. */
    void designMix() {
        apM_.design(Biquad::Kind::AllPass, monoHz_, sr_);
        apS_.design(Biquad::Kind::AllPass, monoHz_, sr_);
        lpS_.design(Biquad::Kind::LowPass, monoHz_, sr_);
    }

    double sr_ = 48000.0;
    double monoHz_ = kMonoHz;
    int32_t subHz_ = 0;
    LinkwitzRiley4 subL_, subR_;
    Biquad apM_, apS_;          // LR4 felül- + aluláteresztő összege = másodrendű mindenáteresztő (M és S azonosan)
    LinkwitzRiley4 lpS_;        // az oldalsó jel mély része, ezt vesszük el a keveréssel
    double aTarget_ = 0.0, aCur_ = 0.0, aStep_ = 0.0;
    double gCur_ = 0.0;
};

} // namespace mono
} // namespace ee_analyzer
