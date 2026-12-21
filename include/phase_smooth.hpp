#pragma once
/**
 * @file phase_smooth.hpp
 * @brief Közös fázissimítás (terv S10, S10-M1): legfeljebb 4 másodrendű mindentáteresztő (all-pass) szakasz, a bal és a
 *        jobb csatornán azonos együtthatókkal.
 *
 * Mit csinál és mit nem:
 *  - Az amplitúdót nem változtatja (all-pass), csak csoportkésést ad hozzá az f0 körül. Kauzális, ezért késést elvenni
 *    nem tud. A szakaszokat a felhasználó állítja be kézzel; a modul értéket nem számol, nem keres és nem javasol
 *    (terv S10, 6.1).
 *  - A bal és a jobb csatorna ugyanazt a szűrőt kapja; csatornánkénti késés- vagy erősítéskeresés nincs.
 *  - Az EQ módjától (IIR / FIR / FFT / SPM) független, saját blokk a láncban: a mélyvágás után, az EQ előtt, így a
 *    több kimenetes keresztváltó előtt minden utat egyformán ér (aether_chain.hpp, processChunk).
 *
 * Szakasz: RBJ (Audio EQ Cookbook) all-pass, a0-ra normálva: b0 = a2, b1 = a1, b2 = 1, ahol
 *   w0 = 2π·f0/fs, α = sin(w0)/(2Q), a1 = −2·cos(w0)/(1+α), a2 = (1−α)/(1+α).
 * A csoportkésés f0-n analóg közelítésben 4Q/ω0 = 2Q/(π·f0) (pl. 50 Hz, Q 1: 12,7 ms); a teszt a digitális átviteli
 * függvény pontos értékéhez méri.
 *
 * Valós idejű szabályok: a process() nem foglal, nem zárol, nem ír naplót és nem dob kivételt. Új példány nincs: a
 * szakaszok rögzített tömbben élnek, és csak együtthatók változnak. Az együtthatók (néhány cos/sin) a feldolgozó
 * szálon számolódnak, mert az átállás kattanásmentes csúsztatása blokkonként új együtthatót kér; ez korlátos idejű
 * számolás, foglalás nélkül.
 *
 * Átállás:
 *  - f0 vagy Q változása (azonos szakaszszámnál): az f0 és a Q logaritmikus skálán, egypólusú simítással csúszik az új
 *    értékre (időállandó kGlideMs), kStep mintánként új együtthatóval. Nincs ugrás, nincs csend.
 *  - Be- és kikapcsolás, illetve a szakaszszám változása: a lánc szokásos le-fel úsztatott váltása (aether_chain.hpp,
 *    needsDeclick), mint minden más modul kapcsolásánál; a váltáskor az állapot nullázódik.
 *
 * Denormálok: a lánc a feldolgozást ee::DspScope alatt futtatja (FTZ/DAZ), és a modul blokkonként a nagyon kicsi
 * állapotot is nullára veszi (kDenormFloor), így csend után sem lassul.
 *
 * Kikapcsolva (a lánc nem hívja) a jel érintetlen, és a modul miatt a dither sem indul el (modifiesSignal).
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "param_block.hpp"

namespace ee_analyzer::phase {

constexpr double kPi = 3.14159265358979323846;
constexpr double kGlideMs = 30.0;        // az f0 / Q csúszásának időállandója
constexpr size_t kStep = 32;             // ennyi mintánként új együttható csúszás közben
constexpr double kSnapLog = 1e-5;        // ennél kisebb log-eltérésnél a csúszás véget ér (pontos célérték)
constexpr double kDenormFloor = 1e-25;   // ennél kisebb állapot nullára (denormál ellen)

/** A modul hat-e az adott beállításban. */
inline bool active(const ParamData& d) { return d.has(kFlagPhaseSmooth) && d.psCount > 0; }

/** RBJ all-pass együtthatók: c = { b0, b1, b2, a1, a2 } (a0 = 1). Nem valós idejű korlát nélkül is hívható. */
inline void allpassCoefficients(double f0, double q, double sr, double c[5]) {
    const double w0 = 2.0 * kPi * f0 / sr;
    const double cw = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    c[3] = -2.0 * cw / a0;
    c[4] = (1.0 - alpha) / a0;
    c[0] = c[4];
    c[1] = c[3];
    c[2] = 1.0;
}

class PhaseSmooth {
public:
    /** Mintavétel (a lánc leállított feldolgozás mellett vagy a feldolgozó szálon hívja; nem foglal). */
    void setSampleRate(uint32_t sr) {
        sr_ = sr > 0 ? static_cast<double>(sr) : 48000.0;
        glideK_ = 1.0 - std::exp(-static_cast<double>(kStep) / (kGlideMs * 1e-3 * sr_));
        reset();
    }

    /**
     * Új beállítás (a feldolgozó szálon, foglalás nélkül). Azonos szakaszszámnál csak a célértéket írja át (csúszás);
     * más szakaszszámnál a célértékre ugrik (a lánc ilyenkor le-fel úsztat, és reset()-et hív).
     */
    void update(const ParamData& d) {
        const int32_t n = std::clamp(d.psCount, 0, kPhaseSmoothMaxSections);
        const bool jump = n != count_;
        count_ = n;
        for (int32_t k = 0; k < kPhaseSmoothMaxSections; ++k) {
            Sec& s = sec_[k];
            s.f0t = std::clamp(static_cast<double>(d.psF0Hz[k]), static_cast<double>(kPhaseSmoothMinHz),
                               static_cast<double>(kPhaseSmoothMaxHz));
            s.qt = std::clamp(static_cast<double>(d.psQ[k]), static_cast<double>(kPhaseSmoothMinQ),
                              static_cast<double>(kPhaseSmoothMaxQ));
            if (jump || !primed_) { s.f0 = s.f0t; s.q = s.qt; design(s); }
        }
        primed_ = true;
    }

    /** Az állapot nullázása, a csúszás a célértékre ugrik (bekapcsoláskor, mintavétel-váltáskor, ürítéskor). */
    void reset() {
        for (Sec& s : sec_) {
            s.zL1 = s.zL2 = s.zR1 = s.zR2 = 0.0;
            s.f0 = s.f0t;
            s.q = s.qt;
            design(s);
        }
        phase_ = 0;
    }

    /** Feldolgozás helyben (valós idejű: nincs foglalás, zár, I/O, kivétel). */
    void process(float* L, float* R, size_t m) {
        size_t i = 0;
        while (i < m) {
            if (phase_ == 0) glide();
            const size_t run = std::min(m - i, kStep - phase_);
            for (int32_t k = 0; k < count_; ++k) {
                Sec& s = sec_[k];
                double zL1 = s.zL1, zL2 = s.zL2, zR1 = s.zR1, zR2 = s.zR2;
                const double b0 = s.b0, b1 = s.b1, a1 = s.a1, a2 = s.a2;
                for (size_t j = i; j < i + run; ++j) {
                    const double xl = L[j];
                    const double yl = b0 * xl + zL1;
                    zL1 = b1 * xl - a1 * yl + zL2;
                    zL2 = xl - a2 * yl;            // b2 = 1
                    L[j] = static_cast<float>(yl);
                    const double xr = R[j];
                    const double yr = b0 * xr + zR1;
                    zR1 = b1 * xr - a1 * yr + zR2;
                    zR2 = xr - a2 * yr;
                    R[j] = static_cast<float>(yr);
                }
                s.zL1 = zL1; s.zL2 = zL2; s.zR1 = zR1; s.zR2 = zR2;
            }
            i += run;
            phase_ = (phase_ + run) % kStep;
        }
        for (int32_t k = 0; k < count_; ++k) {
            Sec& s = sec_[k];
            for (double* z : { &s.zL1, &s.zL2, &s.zR1, &s.zR2 })
                if (std::fabs(*z) < kDenormFloor) *z = 0.0;
        }
    }

    int32_t count() const { return count_; }
    /** A pillanatnyi (csúszó) f0 és Q (teszteknek). */
    double currentF0(int32_t k) const { return sec_[k].f0; }
    double currentQ(int32_t k) const { return sec_[k].q; }
    /** Csúszik-e még valamelyik aktív szakasz (teszteknek). */
    bool gliding() const {
        for (int32_t k = 0; k < count_; ++k)
            if (sec_[k].f0 != sec_[k].f0t || sec_[k].q != sec_[k].qt) return true;
        return false;
    }

private:
    struct Sec {
        double b0 = 1.0, b1 = 0.0, a1 = 0.0, a2 = 1.0;
        double zL1 = 0.0, zL2 = 0.0, zR1 = 0.0, zR2 = 0.0;
        double f0 = kPhaseSmoothDefaultHz, q = kPhaseSmoothDefaultQ;     // pillanatnyi (csúszó)
        double f0t = kPhaseSmoothDefaultHz, qt = kPhaseSmoothDefaultQ;   // cél
    };

    void design(Sec& s) const {
        double c[5];
        allpassCoefficients(s.f0, s.q, sr_, c);
        s.b0 = c[0]; s.b1 = c[1]; s.a1 = c[3]; s.a2 = c[4];
    }

    /** Egy csúszási lépés (kStep mintánként): log-skálán egypólusú közelítés, a végén pontosan a célra áll. */
    void glide() {
        for (int32_t k = 0; k < count_; ++k) {
            Sec& s = sec_[k];
            if (s.f0 == s.f0t && s.q == s.qt) continue;
            const double df = std::log(s.f0t / s.f0), dq = std::log(s.qt / s.q);
            if (std::fabs(df) < kSnapLog && std::fabs(dq) < kSnapLog) {
                s.f0 = s.f0t;
                s.q = s.qt;
            } else {
                s.f0 *= std::exp(glideK_ * df);
                s.q *= std::exp(glideK_ * dq);
            }
            design(s);
        }
    }

    Sec sec_[kPhaseSmoothMaxSections];
    int32_t count_ = 0;
    bool primed_ = false;
    size_t phase_ = 0;       // a kStep-es csúszási ütem helyzete
    double sr_ = 48000.0;
    double glideK_ = 0.0;
};

} // namespace ee_analyzer::phase
