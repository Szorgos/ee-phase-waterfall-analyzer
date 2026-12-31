#pragma once
/**
 * @file dynamics.hpp
 * @brief Kompresszor (dinamikaszabályozó) hangfeldolgozó magja C++20-ban, külső könyvtár nélkül.
 *
 * Működés (terv: kompresszor-2026-12-27):
 *  - Közös sztereó oldallánc (a két csatorna teljesítményének átlaga), így a sztereó kép nem húzódik el.
 *  - A felvétel saját átlagához igazodó szintgörbe (60 s-os dB-átlag, gyors kezdés, -10 dB-es kapu, csendben áll).
 *  - 1 sáv: szélessávú erősítés; 3 vagy 4 sáv: TPT állapotváltozós mozgó hangszínpolcok + felső sáv erősítése. A sávok
 *    összehangoltan mozognak: a közös változtatástól legfeljebb kBandSpreadDb-lel térnek el, de egy csak zajt tartalmazó sáv nem emelkedik velük.
 *    Ha minden sáv 0 dB-en áll, a jel érintetlen (0 fok fázisforgatás, bitre azonos kimenet).
 *  - Késés: 0 minta. Erősítés-frissítés 16 mintánként (állítható), közte mintánként simán átvezetve.
 *
 * Valós idejű szabályok:
 *  - A process(), setParams(), reset(), resetReference() és meter() nem foglal memóriát, nem zárol,
 *    nem végez I/O-t, nem naplóz és nem dob kivételt.
 *  - Kikapcsolva, 0%-os mértéknél és csupa 0 dB-es sávnál a kimenet bitre azonos a bemenettel.
 *  - Be/kikapcsoláskor és sávszámváltáskor rövid átúsztatás előzi meg a kattanást.
 */
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ee_analyzer::dynamics {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSqrt2 = 1.41421356237309504880;
constexpr double kInvSqrt2 = 0.70710678118654752440;
constexpr double kDenormFloor = 1e-25;
constexpr double kDefaultRefDb = -23.0;
constexpr double kSilenceFloorDb = -70.0;
constexpr double kRefGateDownDb = 10.0;
constexpr double kRefTauSec = 60.0;
constexpr double kRefStartSec = 3.0;      // új felvétel elején eddig minden hang számít az átlagba (a halk is)
constexpr double kRefLowHoldSec = 15.0;   // ennyi folyamatos halk jel után kezd áttérni az új szintre
constexpr double kRefUnlockTauSec = 3.5;  // sima áttérés időállandója (15 s alatt <0,5 dB-re ér)
constexpr double kRefAboveResetSec = 1.0; // ennyi folyamatos hangos jel nullázza a 15 s-os számlálót
constexpr double kRefLowLeak = 4.0;       // az átlagot elérő hang ennyiszeres sebességgel törli a halk időt (átállás előtt)
constexpr double kRefUnlockLeak = 0.25;   // áttérés közben a hangos idő ennyiszeres sebességgel felejtődik
// Visszatérés halk jelenet után: az átálláskor megjegyzett átlag közelébe tartósan visszatérő jel a régi átlagot kapja vissza
constexpr double kReturnNearDb = 3.0;     // „közel”: a jel legfeljebb ennyivel halkabb a megjegyzett átlagnál
constexpr double kReturnMinDropDb = 3.0;  // ennél kisebb süllyedést nem kell visszaállítani
constexpr double kReturnSpanSec = 1.05;   // az első közeli hang óta ennyi időnek kell eltelnie (1 s-nál rövidebb esemény nem elég),
constexpr double kReturnNearSec = 0.5;    // ebből összesen ennyi legyen közeli (a szótagok közti szünet nem nulláz),
constexpr double kReturnGapSec = 0.5;     // de ennél hosszabb szünet után elölről kezdődik
constexpr double kReturnTauSec = 0.1;     // az átlag visszamenetelének időállandója
constexpr double kReturnSec = 0.6;        // ennyi ideig tart a visszaállás,
constexpr double kReturnReleaseSec = 0.15; // és közben az erősítés visszatérése legfeljebb ilyen lassú
constexpr double kDetTauSec = 0.020;      // 20 ms RMS figyelés
constexpr double kCurveDeadbandDb = 3.0;  // ±3 dB-en belül nem nyúl hozzá
constexpr double kNoiseFadeSpanDb = 15.0; // zajhatár fölötti fokozatos átmenet (45 - 30 = 15 dB)
constexpr double kMinXoverRatio = 1.25;
constexpr double kFadeMs = 30.0;          // be/kikapcsolás átúsztatása (a 0 %-os mérték is ki), lágy indulással és érkezéssel
constexpr double kXfadeMs = 15.0;         // sávszámváltás átúsztatása
constexpr double kBandSpreadDb = 1.5;      // 3 és 4 sávnál a sávok ennél jobban nem térnek el a közös mozgástól
constexpr double kBandPullUpDb = 2.0;      // de a közös mozgás egy sávot a saját céljánál legfeljebb ennyivel emelhet tovább (zaj)
constexpr double kBandLagFromDb = 3.0, kBandLagToDb = 6.0;   // emelésnél az ennyivel lemaradó sáv egyre kevésbé számít a közös célba
constexpr double kXoverGlideOctPerSec = 4.0; // sávhatár csúszási sebessége (oktáv/s)
constexpr size_t kMaxBands = 4;
constexpr size_t kDefaultStep = 16;

// ------------------------------------------------------------------ paraméterek és kész beállítások

struct Params {
    bool enabled = false;
    float amountPct = 45.0f;                                        // 0..100 %
    int bands = 1;                                                  // 1, 3 vagy 4
    std::array<float, 3> xoverHz = { 150.0f, 1000.0f, 5000.0f };    // sávhatárok Hz-ben
    std::array<bool, 4> bandEnabled = { true, true, true, true };
    std::array<float, 4> bandAmountPct = { 100.0f, 100.0f, 100.0f, 100.0f }; // sávonkénti mérték 0..100 %
    float attackMs = 15.0f;                                         // felfutás (visszavétel) ms
    float releaseMs = 350.0f;                                       // visszatérés ms
    float maxUpDb = 12.0f;                                          // legnagyobb emelés dB
    float maxDownDb = 18.0f;                                        // legnagyobb visszavétel dB
    float noiseFloorDb = 45.0f;                                     // zajhatár a felvétel átlaga alatt dB
    float sidechainHpHz = 100.0f;                                   // oldallánc-felüláteresztő Hz (0: nincs)
};

enum class Preset : int {
    NightMovie = 0,       // Esti film
    BackgroundMusic = 1,  // Háttérzene
    NoisyPlace = 2        // Zajos hely
};

/** Kész beállítások a terv irányelvei szerint. */
inline Params makePreset(Preset preset) noexcept {
    Params p;
    p.enabled = true;
    switch (preset) {
    case Preset::NightMovie:
        // Egyben, erős, oldallánc-szűrő nélkül (a robbanások mélye is számít). Külön mozgó sávokkal ekkora mértéknél a hangszín
        // hullámzott (hallgatási próba, 2026-12-27); a sávhatárok a sávokra váltás kezdőértékei.
        p.bands = 1;
        p.xoverHz = { 160.0f, 2500.0f, 6000.0f };
        p.amountPct = 65.0f;
        p.bandEnabled = { true, true, true, true };
        p.bandAmountPct = { 100.0f, 100.0f, 100.0f, 100.0f };
        p.attackMs = 12.0f;
        p.releaseMs = 350.0f;
        p.maxUpDb = 12.0f;
        p.maxDownDb = 22.0f;
        p.noiseFloorDb = 45.0f;
        p.sidechainHpHz = 0.0f;
        break;
    case Preset::BackgroundMusic:
        // 1 sáv, enyhe, lassú, 100 Hz-es oldallánc-szűrő (basszusdob ne rángassa az éneket)
        p.bands = 1;
        p.amountPct = 25.0f;
        p.bandEnabled = { true, true, true, true };
        p.bandAmountPct = { 100.0f, 100.0f, 100.0f, 100.0f };
        p.attackMs = 30.0f;
        p.releaseMs = 700.0f;
        p.maxUpDb = 8.0f;
        p.maxDownDb = 12.0f;
        p.noiseFloorDb = 42.0f;
        p.sidechainHpHz = 100.0f;
        break;
    case Preset::NoisyPlace:
        // 3 sáv, közepes, emelő (a halk részleteket és a beszédet kiemeli)
        p.bands = 3;
        p.xoverHz = { 180.0f, 3000.0f, 6000.0f };
        p.amountPct = 55.0f;
        p.bandEnabled = { true, true, true, true };
        p.bandAmountPct = { 85.0f, 100.0f, 90.0f, 100.0f };
        p.attackMs = 15.0f;
        p.releaseMs = 300.0f;
        p.maxUpDb = 15.0f;
        p.maxDownDb = 14.0f;
        p.noiseFloorDb = 50.0f;
        p.sidechainHpHz = 80.0f;
        break;
    }
    return p;
}

/** Minden mezőt érvényes határok közé szorít; NaN és végtelen nem juthat be. */
inline Params sanitizeParams(Params p) noexcept {
    const auto clean = [](float v, float lo, float hi, float def) noexcept {
        return std::isfinite(v) ? std::clamp(v, lo, hi) : def;
    };
    p.amountPct = clean(p.amountPct, 0.0f, 100.0f, 45.0f);
    if (p.bands <= 1) p.bands = 1;
    else if (p.bands <= 3) p.bands = 3;
    else p.bands = 4;

    constexpr float kDefXover[3] = { 150.0f, 1000.0f, 5000.0f };
    for (size_t i = 0; i < 3; ++i) {
        p.xoverHz[i] = clean(p.xoverHz[i], 40.0f, 16000.0f, kDefXover[i]);
    }
    // Szigorúan növekvő sávhatárok biztosítása (felülről és alulról is érvényes tartományban)
    if (p.xoverHz[0] > 9000.0f) p.xoverHz[0] = 9000.0f;
    if (p.xoverHz[1] < p.xoverHz[0] * static_cast<float>(kMinXoverRatio))
        p.xoverHz[1] = p.xoverHz[0] * static_cast<float>(kMinXoverRatio);
    if (p.xoverHz[1] > 12500.0f) p.xoverHz[1] = 12500.0f;
    if (p.xoverHz[2] < p.xoverHz[1] * static_cast<float>(kMinXoverRatio))
        p.xoverHz[2] = p.xoverHz[1] * static_cast<float>(kMinXoverRatio);
    if (p.xoverHz[2] > 16000.0f) p.xoverHz[2] = 16000.0f;

    for (size_t b = 0; b < kMaxBands; ++b) {
        p.bandAmountPct[b] = clean(p.bandAmountPct[b], 0.0f, 100.0f, 100.0f);
    }
    p.attackMs = clean(p.attackMs, 1.0f, 200.0f, 15.0f);
    p.releaseMs = clean(p.releaseMs, 50.0f, 3000.0f, 350.0f);
    p.maxUpDb = clean(p.maxUpDb, 0.0f, 24.0f, 12.0f);
    p.maxDownDb = clean(p.maxDownDb, 0.0f, 36.0f, 18.0f);
    p.noiseFloorDb = clean(p.noiseFloorDb, 20.0f, 80.0f, 45.0f);
    if (!std::isfinite(p.sidechainHpHz)) p.sidechainHpHz = 100.0f;
    else if (p.sidechainHpHz <= 0.0f) p.sidechainHpHz = 0.0f;
    else p.sidechainHpHz = std::clamp(p.sidechainHpHz, 20.0f, 500.0f);
    return p;
}

/** Hat-e a beállítás a hangra (kikapcsolva vagy 0% effektív mértéknél hamis). */
inline bool isActive(const Params& p) noexcept {
    if (!p.enabled || p.amountPct <= 0.0f) return false;
    for (int b = 0; b < p.bands; ++b) {
        if (p.bandEnabled[static_cast<size_t>(b)] && p.bandAmountPct[static_cast<size_t>(b)] > 0.0f) return true;
    }
    return false;
}

// ------------------------------------------------------------------ kijelző-adatok (zármentes)

struct MeterData {
    int bands = 1;
    std::array<float, 4> bandGainDb = { 0.0f, 0.0f, 0.0f, 0.0f };
    std::array<float, 4> bandInputDb = { -120.0f, -120.0f, -120.0f, -120.0f };
    std::array<float, 4> bandRefDb = { -23.0f, -23.0f, -23.0f, -23.0f };
    float inputDb = -120.0f;
    float outputDb = -120.0f;
    float refDb = -23.0f;
};

// ------------------------------------------------------------------ szűrő építőkövek

/** Másodrendű biquad (Direct Form II Transposed, kétszeres pontosság) az oldallánchoz. */
struct Biquad2Ch {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1[2] = { 0.0, 0.0 };
    double z2[2] = { 0.0, 0.0 };

    void clear() noexcept { z1[0] = z1[1] = z2[0] = z2[1] = 0.0; }

    void floorState() noexcept {
        for (int c = 0; c < 2; ++c) {
            if (!std::isfinite(z1[c]) || std::fabs(z1[c]) < kDenormFloor) z1[c] = 0.0;
            if (!std::isfinite(z2[c]) || std::fabs(z2[c]) < kDenormFloor) z2[c] = 0.0;
        }
    }

    void set(double B0, double B1, double B2, double A0, double A1, double A2) noexcept {
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }

    void lowpass(double fc, double fs, double q = kInvSqrt2) noexcept {
        const double f = std::clamp(fc, 10.0, 0.45 * fs);
        const double w = 2.0 * kPi * f / fs;
        const double c = std::cos(w), al = std::sin(w) / (2.0 * q);
        set((1.0 - c) * 0.5, 1.0 - c, (1.0 - c) * 0.5, 1.0 + al, -2.0 * c, 1.0 - al);
    }

    void highpass(double fc, double fs, double q = kInvSqrt2) noexcept {
        const double f = std::clamp(fc, 10.0, 0.45 * fs);
        const double w = 2.0 * kPi * f / fs;
        const double c = std::cos(w), al = std::sin(w) / (2.0 * q);
        set((1.0 + c) * 0.5, -(1.0 + c), (1.0 + c) * 0.5, 1.0 + al, -2.0 * c, 1.0 - al);
    }

    inline double step(int c, double x) noexcept {
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }
};

/** TPT (állapotváltozós) mélypolc együtthatói: 0 dB-nél pontosan 1-es átvitel, 0 fok fázis. */
struct ShelfCoeffs {
    double a1 = 1.0, a2 = 0.0, a3 = 0.0;
    double m1 = 0.0, m2 = 0.0;

    static ShelfCoeffs design(double fc, double fs, double gainDb) noexcept {
        const double f = std::clamp(fc, 10.0, 0.45 * fs);
        const double A = (std::fabs(gainDb) < 1e-9) ? 1.0 : std::pow(10.0, gainDb / 40.0);
        const double g = std::tan(kPi * f / fs) / std::sqrt(A);
        ShelfCoeffs c;
        c.a1 = 1.0 / (1.0 + g * (g + kSqrt2));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        if (std::fabs(gainDb) < 1e-9) {
            c.m1 = 0.0;
            c.m2 = 0.0;
        } else {
            c.m1 = kSqrt2 * (A - 1.0);
            c.m2 = A * A - 1.0;
        }
        return c;
    }
};

/** Kétcsatornás TPT állapotváltozós mélypolc. */
struct TptLowShelf2Ch {
    ShelfCoeffs cur{};
    ShelfCoeffs stepDelta{};
    double ic1[2] = { 0.0, 0.0 };
    double ic2[2] = { 0.0, 0.0 };

    void clear() noexcept { ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0; }

    void floorState() noexcept {
        for (int c = 0; c < 2; ++c) {
            if (!std::isfinite(ic1[c]) || std::fabs(ic1[c]) < kDenormFloor) ic1[c] = 0.0;
            if (!std::isfinite(ic2[c]) || std::fabs(ic2[c]) < kDenormFloor) ic2[c] = 0.0;
        }
    }

    void setImmediate(const ShelfCoeffs& c) noexcept {
        cur = c;
        stepDelta = { 0.0, 0.0, 0.0, 0.0, 0.0 };
    }

    void setRamp(const ShelfCoeffs& target, size_t nSamples) noexcept {
        const double inv = nSamples > 0 ? 1.0 / static_cast<double>(nSamples) : 0.0;
        stepDelta.a1 = (target.a1 - cur.a1) * inv;
        stepDelta.a2 = (target.a2 - cur.a2) * inv;
        stepDelta.a3 = (target.a3 - cur.a3) * inv;
        stepDelta.m1 = (target.m1 - cur.m1) * inv;
        stepDelta.m2 = (target.m2 - cur.m2) * inv;
    }

    inline void advance() noexcept {
        cur.a1 += stepDelta.a1;
        cur.a2 += stepDelta.a2;
        cur.a3 += stepDelta.a3;
        cur.m1 += stepDelta.m1;
        cur.m2 += stepDelta.m2;
    }

    inline double processSample(int c, double x) noexcept {
        const double v3 = x - ic2[c];
        const double v1 = cur.a1 * ic1[c] + cur.a2 * v3;
        const double v2 = ic2[c] + cur.a2 * ic1[c] + cur.a3 * v3;
        ic1[c] = 2.0 * v1 - ic1[c];
        ic2[c] = 2.0 * v2 - ic2[c];
        return x + cur.m1 * v1 + cur.m2 * v2;
    }
};

/**
 * Mozgó hangszínpolcokból álló hangút (1, 3 vagy 4 sávra).
 * A legfelső sáv erősítése szélessávú szorzó, az alatta lévők különbségi mélypolcok.
 */
struct ShelfBank {
    int bands = 1;
    std::array<TptLowShelf2Ch, 3> shelves{};
    double topGain = 1.0;
    double topGainStep = 0.0;

    void clear() noexcept {
        for (auto& s : shelves) s.clear();
    }

    void floorState() noexcept {
        for (auto& s : shelves) s.floorState();
    }

    void setImmediate(int nb, const std::array<float, 3>& xoverHz, double fs, const std::array<double, 4>& gainDb) noexcept {
        bands = nb;
        const int numShelves = nb - 1;
        for (int i = 0; i < numShelves; ++i) {
            const double diffDb = gainDb[static_cast<size_t>(i)] - gainDb[static_cast<size_t>(i + 1)];
            shelves[static_cast<size_t>(i)].setImmediate(ShelfCoeffs::design(xoverHz[static_cast<size_t>(i)], fs, diffDb));
        }
        const double gTop = gainDb[static_cast<size_t>(nb - 1)];
        topGain = (std::fabs(gTop) < 1e-9) ? 1.0 : std::pow(10.0, gTop / 20.0);
        topGainStep = 0.0;
    }

    void setRamp(const std::array<float, 3>& xoverHz, double fs, const std::array<double, 4>& targetGainDb, size_t nSamples) noexcept {
        const int numShelves = bands - 1;
        for (int i = 0; i < numShelves; ++i) {
            const double diffDb = targetGainDb[static_cast<size_t>(i)] - targetGainDb[static_cast<size_t>(i + 1)];
            shelves[static_cast<size_t>(i)].setRamp(ShelfCoeffs::design(xoverHz[static_cast<size_t>(i)], fs, diffDb), nSamples);
        }
        const double gTop = targetGainDb[static_cast<size_t>(bands - 1)];
        const double tgtTop = (std::fabs(gTop) < 1e-9) ? 1.0 : std::pow(10.0, gTop / 20.0);
        topGainStep = nSamples > 0 ? (tgtTop - topGain) / static_cast<double>(nSamples) : 0.0;
    }

    inline void processSample(double& l, double& r) noexcept {
        const int numShelves = bands - 1;
        for (int i = 0; i < numShelves; ++i) {
            shelves[static_cast<size_t>(i)].advance();
            l = shelves[static_cast<size_t>(i)].processSample(0, l);
            r = shelves[static_cast<size_t>(i)].processSample(1, r);
        }
        topGain += topGainStep;
        l *= topGain;
        r *= topGain;
    }
};

// ------------------------------------------------------------------ a Kompresszor osztály

class Dynamics {
public:
    Dynamics() noexcept { prepare(48000.0); }

    /** Mintavétel beállítása (44,1–384 kHz). Nem foglal, minden állapotot nulláz. */
    void prepare(double sampleRate) noexcept {
        sr_ = (std::isfinite(sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        fadeLen_ = std::max<size_t>(1, static_cast<size_t>(std::llround(kFadeMs * 1e-3 * sr_)));
        xfadeLen_ = std::max<size_t>(1, static_cast<size_t>(std::llround(kXfadeMs * 1e-3 * sr_)));
        updateTimingCoeffs();
        designSidechainFilters();
        reset();
    }

    /** Új paraméterek (valós idejű szálon is biztonságos). */
    void setParams(const Params& raw) noexcept {
        const Params p = sanitizeParams(raw);
        const bool wasActive = isActive(params_);
        const bool nowActive = isActive(p);
        const bool bandsChanged = (p.bands != params_.bands);
        const bool xoverChanged = (p.xoverHz != params_.xoverHz);
        const bool scHpChanged = (p.sidechainHpHz != params_.sidechainHpHz);

        if (!primed_) {
            params_ = p;
            curXoverHz_ = p.xoverHz;
            activeBands_ = p.bands;
            wet_ = nowActive ? 1.0 : 0.0;
            wetTarget_ = wet_;
            wetStep_ = 0.0;
            wetLeft_ = 0;
            xfadeLeft_ = 0;
            updateTimingCoeffs();
            designSidechainFilters();
            snapBankToCurrentGain();
            publishMeters();
            return;
        }

        // Kikapcsolás: a wet ág kFadeMs alatt úszik ki, addig a running() igaz
        if (wasActive && !nowActive) {
            params_ = p;
            wetTarget_ = 0.0;
            wetLeft_ = fadeLen_;
            wetStep_ = (wetTarget_ - wet_) / static_cast<double>(wetLeft_);
            return;
        }

        // Bekapcsolás kikapcsolt (vagy éppen kifutó) állapotból
        if (!wasActive && nowActive) {
            params_ = p;
            curXoverHz_ = p.xoverHz;
            activeBands_ = p.bands;
            updateTimingCoeffs();
            designSidechainFilters();
            if (wet_ <= 0.0 || bank_.bands != p.bands) {
                resetFiltersAndEnvelopes();
                resetReference();
                snapBankToCurrentGain();
            }
            wetTarget_ = 1.0;
            wetLeft_ = fadeLen_;
            wetStep_ = (wetTarget_ - wet_) / static_cast<double>(wetLeft_);
            return;
        }

        // Mindkettő aktív
        if (nowActive) {
            if (bandsChanged) {
                // Régi hangút átmentése rövid átúsztatáshoz
                prevBank_ = bank_;
                prevBank_.topGainStep = 0.0;
                for (auto& s : prevBank_.shelves) s.stepDelta = { 0.0, 0.0, 0.0, 0.0, 0.0 };
                xfadeLeft_ = xfadeLen_;

                params_ = p;
                curXoverHz_ = p.xoverHz;
                activeBands_ = p.bands;
                updateTimingCoeffs();
                designSidechainFilters();
                resetBandDetectorsOnly();
                bank_.clear();
                snapBankToCurrentGain();
                return;
            }

            params_ = p;
            updateTimingCoeffs();
            if (scHpChanged) {
                designSidechainFilters();
            }
            return;
        }

        // Mindkettő inaktív
        params_ = p;
        curXoverHz_ = p.xoverHz;
        activeBands_ = p.bands;
        updateTimingCoeffs();
        if (xoverChanged || scHpChanged) designSidechainFilters();
    }

    const Params& params() const noexcept { return params_; }

    /** Teljes állapot-nullázás (szűrők, burkolók, felvétel átlaga). */
    void reset() noexcept {
        resetFiltersAndEnvelopes();
        resetReference();
        primed_ = false;
        const bool act = isActive(params_);
        wet_ = act ? 1.0 : 0.0;
        wetTarget_ = wet_;
        wetStep_ = 0.0;
        wetLeft_ = 0;
        xfadeLeft_ = 0;
        activeBands_ = params_.bands;
        curXoverHz_ = params_.xoverHz;
        snapBankToCurrentGain();
        publishMeters();
    }

    /** Tekerés, szünet: a szűrők és a burkolók üresek, a felvétel már kimért átlaga marad. */
    void flush() noexcept {
        const auto keep = bandRef_;
        const auto wide = wideRef_;
        reset();
        bandRef_ = keep;
        wideRef_ = wide;
        publishMeters();
    }

    /** Csak a felvétel átlagának nullázása (pl. új szám kezdetén, kattanás nélkül). */
    void resetReference() noexcept {
        for (size_t b = 0; b < kMaxBands; ++b) {
            bandRef_[b].reset();
            bandEnv_[b] = 1e-12;
            bandAcc_[b] = 0.0;
        }
        wideRef_.reset();
        wideEnv_ = 1e-12;
        wideAcc_ = outAcc_ = 0.0;
        publishMeters();
    }

    /** Erősítés-számítási lépésköz mintában (alap: 16; teszteléshez 1..64 között állítható). */
    void setStepSamples(size_t step) noexcept {
        stepSamples_ = std::clamp<size_t>(step, 1, 64);
        stepPos_ = 0;
        for (double& a : bandAcc_) a = 0.0;
        wideAcc_ = outAcc_ = 0.0;
        updateTimingCoeffs();
    }

    size_t stepSamples() const noexcept { return stepSamples_; }

    /** Fut-e: hat, vagy kikapcsolás után még kiúszik. Ha hamis, a process() a jelhez nem nyúl. */
    bool running() const noexcept { return wet_ > 0.0 || wetLeft_ > 0 || wetTarget_ > 0.0; }

    /** Késés mintában: mindig 0. */
    size_t latency() const noexcept { return 0; }

    /** Sávhatár sima csúsztatása (legfeljebb kXoverGlideOctPerSec oktáv/s). */
    static double glideXover(double curHz, double targetHz, double dtSec) noexcept {
        if (curHz == targetHz) return targetHz;
        const double maxMul = std::exp(kXoverGlideOctPerSec * std::log(2.0) * dtSec);
        const double ratio = targetHz / curHz;
        if (ratio > maxMul) return curHz * maxMul;
        if (ratio < 1.0 / maxMul) return curHz / maxMul;
        return targetHz;
    }

    const std::array<float, 3>& currentXoverHz() const noexcept { return curXoverHz_; }

    /** A szintgörbe képlete dB-ben (a proba.py curve() függvénye). */
    static double evalCurve(double levelDb, double refDb, double amount,
                            double maxUpDb, double maxDownDb, double noiseFloorDb) noexcept {
        if (amount <= 0.0) return 0.0;
        const double d = levelDb - refDb;
        const double absD = std::fabs(d);
        if (absD <= kCurveDeadbandDb) return 0.0;

        const double signD = (d > 0.0) ? 1.0 : -1.0;
        double g = -amount * signD * (absD - kCurveDeadbandDb);
        if (g > 0.0) {
            g = (maxUpDb > 1e-6) ? maxUpDb * std::tanh(g / maxUpDb) : 0.0;
        } else if (g < 0.0) {
            g = (maxDownDb > 1e-6) ? -maxDownDb * std::tanh(-g / maxDownDb) : 0.0;
        }
        if (d < 0.0) {
            const double off = noiseFloorDb;
            const double quiet = std::max(kCurveDeadbandDb, off - kNoiseFadeSpanDb);
            const double span = std::max(1e-6, off - quiet);
            const double fade = std::clamp((d + off) / span, 0.0, 1.0);
            g *= fade;
        }
        return g;
    }

    /** Helyben feldolgozás (valós idejű: 0 foglalás, 0 zár, 0 kivétel). */
    void process(float* L, float* R, size_t numSamples) noexcept {
        if (numSamples == 0 || L == nullptr || R == nullptr) return;
        primed_ = true;

        // Teljesen kikapcsolt (vagy 0%-os) nyugalmi állapot: bitre azonos, nem nyúlunk a pufferekhez
        if (!running()) {
            return;
        }

        const bool useScHp = (params_.sidechainHpHz > 0.0f);
        const int nb = activeBands_;

        for (size_t i = 0; i < numSamples; ++i) {
            const float rawL = L[i];
            const float rawR = R[i];
            const double inL = std::isfinite(rawL) ? static_cast<double>(rawL) : 0.0;
            const double inR = std::isfinite(rawR) ? static_cast<double>(rawR) : 0.0;

            // Oldallánc bemenet (korlátozva, hogy négyzetre emelésnél ne lehessen inf)
            double scL = std::clamp(inL, -1e12, 1e12);
            double scR = std::clamp(inR, -1e12, 1e12);
            wideAcc_ += 0.5 * (scL * scL + scR * scR);

            if (useScHp) {
                scL = scHp_.step(0, scL);
                scR = scHp_.step(1, scR);
            }

            if (nb == 1) {
                bandAcc_[0] += 0.5 * (scL * scL + scR * scR);
            } else {
                // Oldallánc sávbontás (LR4 kaszkád: 2× LP2 / 2× HP2 minden sávhatáron)
                double remL = scL;
                double remR = scR;
                for (int b = 0; b < nb - 1; ++b) {
                    const size_t bi = static_cast<size_t>(b);
                    double lowL = splitLp_[bi][1].step(0, splitLp_[bi][0].step(0, remL));
                    double lowR = splitLp_[bi][1].step(1, splitLp_[bi][0].step(1, remR));
                    bandAcc_[bi] += 0.5 * (lowL * lowL + lowR * lowR);

                    remL = splitHp_[bi][1].step(0, splitHp_[bi][0].step(0, remL));
                    remR = splitHp_[bi][1].step(1, splitHp_[bi][0].step(1, remR));
                }
                bandAcc_[static_cast<size_t>(nb - 1)] += 0.5 * (remL * remL + remR * remR);
            }

            // Hangút feldolgozása
            double wetL = inL;
            double wetR = inR;
            bank_.processSample(wetL, wetR);

            // Ha minden sáv 0 dB-en áll és nincs átúsztatás, a kimenet bitre azonos marad
            const bool pureZeroGain = allBandsZeroGain_ && xfadeLeft_ == 0 && wetLeft_ == 0 && wet_ >= 1.0;

            if (xfadeLeft_ > 0) {
                double oldL = inL;
                double oldR = inR;
                prevBank_.processSample(oldL, oldR);
                const double t = 1.0 - static_cast<double>(xfadeLeft_) / static_cast<double>(xfadeLen_);
                wetL = oldL * (1.0 - t) + wetL * t;
                wetR = oldR * (1.0 - t) + wetR * t;
                --xfadeLeft_;
            }

            if (wetLeft_ > 0) {
                wet_ = (--wetLeft_ == 0) ? wetTarget_ : (wet_ + wetStep_);
            }

            if (!pureZeroGain) {
                const double w = wet_ * wet_ * (3.0 - 2.0 * wet_);
                double outL = (wet_ >= 1.0) ? wetL : (inL + w * (wetL - inL));
                double outR = (wet_ >= 1.0) ? wetR : (inR + w * (wetR - inR));
                if (!std::isfinite(outL)) outL = 0.0;
                if (!std::isfinite(outR)) outR = 0.0;
                L[i] = static_cast<float>(outL);
                R[i] = static_cast<float>(outR);
            } else if (!std::isfinite(rawL) || !std::isfinite(rawR)) {
                L[i] = static_cast<float>(inL);
                R[i] = static_cast<float>(inR);
            }

            const double oL = std::clamp(static_cast<double>(L[i]), -1e12, 1e12), oR = std::clamp(static_cast<double>(R[i]), -1e12, 1e12);
            outAcc_ += 0.5 * (oL * oL + oR * oR);

            // Rögzített stepSamples_ határon frissítjük a detektort és a célerősítéseket
            if (++stepPos_ >= stepSamples_) {
                stepPos_ = 0;
                controlStep();
            }
        }
    }

    /** Zármentes kijelző-adatok kiolvasása (pl. UI szálról). */
    MeterData meter() const noexcept {
        MeterData m;
        m.bands = mBands_.load(std::memory_order_relaxed);
        for (size_t b = 0; b < kMaxBands; ++b) {
            m.bandGainDb[b] = mBandGain_[b].load(std::memory_order_relaxed);
            m.bandInputDb[b] = mBandIn_[b].load(std::memory_order_relaxed);
            m.bandRefDb[b] = mBandRef_[b].load(std::memory_order_relaxed);
        }
        m.inputDb = mWideIn_.load(std::memory_order_relaxed);
        m.outputDb = mWideOut_.load(std::memory_order_relaxed);
        m.refDb = mWideRef_.load(std::memory_order_relaxed);
        return m;
    }

private:
    struct RefTracker {
        double acc = 0.0;
        double w = 0.0;
        double ref = kDefaultRefDb;
        double lowTimeSec = 0.0;
        double aboveTimeSec = 0.0;
        double startSec = 0.0;
        bool hasRef = false;
        bool unlocking = false;
        // A halk jelenet előtti átlag (és súlya), a visszatérés figyelése és a folyamatban lévő visszaállás
        double memRef = 0.0, memW = 0.0;
        double retSpanSec = 0.0, retNearSec = 0.0, retGapSec = 0.0, returnSec = 0.0;
        bool hasMem = false;
        bool returning = false;

        void forgetReturn() noexcept {
            retSpanSec = retNearSec = retGapSec = returnSec = 0.0;
            returning = false;
        }

        /** Tartósan visszatért-e a jel a megjegyzett átlag közelébe. A szótagok közti szünet nem nulláz. */
        bool returned(double levelDb, double dtSec) noexcept {
            const bool closeBy = levelDb > memRef - kReturnNearDb;
            if (retNearSec <= 0.0 && !closeBy) return false;
            retSpanSec += dtSec;
            if (closeBy) {
                retNearSec += dtSec;
                retGapSec = 0.0;
                return retSpanSec >= kReturnSpanSec && retNearSec >= kReturnNearSec;
            }
            retGapSec += dtSec;
            if (retGapSec > kReturnGapSec) forgetReturn();
            return false;
        }

        void reset() noexcept {
            acc = 0.0;
            w = 0.0;
            ref = kDefaultRefDb;
            lowTimeSec = 0.0;
            aboveTimeSec = 0.0;
            startSec = 0.0;
            hasRef = false;
            unlocking = false;
            memRef = memW = 0.0;
            hasMem = false;
            forgetReturn();
        }

        double update(double levelDb, double dtSec, double aRef, double aUnlock, double aReturn) noexcept {
            if (hasMem && !returning) {
                if (memRef - ref > kReturnMinDropDb) {
                    returning = returned(levelDb, dtSec);
                } else {
                    forgetReturn();
                    if (!unlocking) hasMem = false; // az átlag magától visszaért
                }
            }
            if (returning) {
                // Sima visszamenetel a megjegyzett értékre (fölé soha), a végén az akkori súllyal folytatva
                ref = aReturn * ref + (1.0 - aReturn) * memRef;
                returnSec += dtSec;
                const bool done = returnSec >= kReturnSec;
                if (done) ref = memRef;
                w = memW;
                acc = ref * w;
                unlocking = false;
                lowTimeSec = 0.0;
                aboveTimeSec = 0.0;
                if (done) {
                    hasMem = false;
                    forgetReturn();
                }
                return ref;
            }
            if (levelDb <= kSilenceFloorDb) {
                return hasRef ? ref : kDefaultRefDb; // csendben áll
            }
            if (!hasRef) {
                acc = levelDb;
                w = 1.0;
                ref = levelDb;
                hasRef = true;
                return ref;
            }
            if (unlocking) {
                // Sima áttérés az új szintre; az akkumulátor szinkronban marad, így nincs ugrás kilépéskor. Akkor ért oda, ha a
                // jel összesen kb. 1 s-ig az átlag körül vagy fölötte járt: egy rövid, hangos esemény nem szakítja meg.
                if (levelDb < ref - 1.0) {
                    ref = aUnlock * ref + (1.0 - aUnlock) * levelDb;
                    aboveTimeSec = std::max(0.0, aboveTimeSec - kRefUnlockLeak * dtSec);
                } else {
                    aboveTimeSec += dtSec;
                }
                w = std::max(w * aRef, 1.0);
                acc = ref * w;
                if (aboveTimeSec >= kRefAboveResetSec) {
                    unlocking = false;
                    lowTimeSec = 0.0;
                    aboveTimeSec = 0.0;
                }
                return ref;
            }
            // Az elején nincs kapu: a számváltás jelzése után még jöhet egy kevés az előző számból (blokkhatár, kimeneti puffer),
            // és egy hangos maradék különben 15 s-ra kizárná az új, halk felvételt
            const bool starting = startSec < kRefStartSec;
            if (starting) startSec += dtSec;
            if (starting || levelDb > ref - kRefGateDownDb) {
                acc = acc * aRef + levelDb;
                w = w * aRef + 1.0;
                ref = acc / w;
                aboveTimeSec += dtSec;
                // Az átlagot elérő hang a halk időt fokozatosan törli: a beszéd rövid szünetei nem adódnak össze átállássá
                if (levelDb >= ref) lowTimeSec = std::max(0.0, lowTimeSec - kRefLowLeak * dtSec);
                if (aboveTimeSec >= kRefAboveResetSec) {
                    lowTimeSec = 0.0;
                }
            } else {
                aboveTimeSec = 0.0;
                lowTimeSec += dtSec;
                if (lowTimeSec >= kRefLowHoldSec) {
                    aboveTimeSec = 0.0;
                    unlocking = true;
                    if (!hasMem || ref > memRef) {
                        memRef = ref;
                        memW = w;
                        hasMem = true;
                    }
                }
            }
            return ref;
        }
    };

    void updateTimingCoeffs() noexcept {
        const double dt = static_cast<double>(stepSamples_) / sr_;
        stepDtSec_ = dt;
        aDet_ = std::exp(-dt / kDetTauSec);
        aAtt_ = std::exp(-dt / (static_cast<double>(params_.attackMs) * 1e-3));
        aRel_ = std::exp(-dt / (static_cast<double>(params_.releaseMs) * 1e-3));
        aRef_ = std::exp(-dt / kRefTauSec);
        aUnlock_ = std::exp(-dt / kRefUnlockTauSec);
        aReturn_ = std::exp(-dt / kReturnTauSec);
        aReturnRel_ = std::exp(-dt / kReturnReleaseSec);
    }

    void designSidechainFilters() noexcept {
        if (params_.sidechainHpHz > 0.0f) {
            scHp_.highpass(static_cast<double>(params_.sidechainHpHz), sr_, kInvSqrt2);
        }
        for (size_t i = 0; i < 3; ++i) {
            const double fc = static_cast<double>(curXoverHz_[i]);
            splitLp_[i][0].lowpass(fc, sr_, kInvSqrt2);
            splitLp_[i][1].lowpass(fc, sr_, kInvSqrt2);
            splitHp_[i][0].highpass(fc, sr_, kInvSqrt2);
            splitHp_[i][1].highpass(fc, sr_, kInvSqrt2);
        }
    }

    void resetBandDetectorsOnly() noexcept {
        for (size_t b = 0; b < kMaxBands; ++b) {
            bandAcc_[b] = 0.0;
            bandEnv_[b] = 1e-12;
            bandLevelDb_[b] = -120.0;
            bandGainDb_[b] = 0.0;
            bandRef_[b].reset();
        }
        for (auto& pair : splitLp_) for (auto& f : pair) f.clear();
        for (auto& pair : splitHp_) for (auto& f : pair) f.clear();
        stepPos_ = 0;
        allBandsZeroGain_ = true;
    }

    void resetFiltersAndEnvelopes() noexcept {
        scHp_.clear();
        wideAcc_ = outAcc_ = 0.0;
        wideEnv_ = outEnv_ = 1e-12;
        wideLevelDb_ = outLevelDb_ = -120.0;
        resetBandDetectorsOnly();
        bank_.clear();
        prevBank_.clear();
    }

    void snapBankToCurrentGain() noexcept {
        bank_.setImmediate(activeBands_, curXoverHz_, sr_, bandGainDb_);
        allBandsZeroGain_ = true;
        for (int b = 0; b < activeBands_; ++b) {
            if (std::fabs(bandGainDb_[static_cast<size_t>(b)]) > 1e-9) allBandsZeroGain_ = false;
        }
    }

    void controlStep() noexcept {
        const double invN = 1.0 / static_cast<double>(stepSamples_);
        const int nb = activeBands_;

        // Szélessávú szint és átlag (kijelzőhöz)
        const double wideP = wideAcc_ * invN;
        wideAcc_ = 0.0;
        wideEnv_ = aDet_ * wideEnv_ + (1.0 - aDet_) * wideP;
        if (!std::isfinite(wideEnv_) || wideEnv_ < 1e-30) wideEnv_ = 1e-30;
        wideLevelDb_ = 10.0 * std::log10(wideEnv_ + 1e-12);
        outEnv_ = aDet_ * outEnv_ + (1.0 - aDet_) * outAcc_ * invN;
        outAcc_ = 0.0;
        if (!std::isfinite(outEnv_) || outEnv_ < 1e-30) outEnv_ = 1e-30;
        outLevelDb_ = 10.0 * std::log10(outEnv_ + 1e-12);
        const double wideRefNow = wideRef_.update(wideLevelDb_, stepDtSec_, aRef_, aUnlock_, aReturn_);

        const double masterAmt = static_cast<double>(params_.amountPct) * 0.01;
        bool nowAllZero = true;
        std::array<double, 4> want{}, amt{};
        double common = 0.0;   // a sávok céljának átlaga 100 %-os mértékre vetítve
        int moving = 0;

        for (int b = 0; b < nb; ++b) {
            const size_t bi = static_cast<size_t>(b);
            const double p = bandAcc_[bi] * invN;
            bandAcc_[bi] = 0.0;
            bandEnv_[bi] = aDet_ * bandEnv_[bi] + (1.0 - aDet_) * p;
            if (!std::isfinite(bandEnv_[bi]) || bandEnv_[bi] < 1e-30) bandEnv_[bi] = 1e-30;
            bandLevelDb_[bi] = 10.0 * std::log10(bandEnv_[bi] + 1e-12);

            const double refDb = bandRef_[bi].update(bandLevelDb_[bi], stepDtSec_, aRef_, aUnlock_, aReturn_);
            const double bandAmt = (params_.enabled && params_.bandEnabled[bi])
                                       ? masterAmt * (static_cast<double>(params_.bandAmountPct[bi]) * 0.01)
                                       : 0.0;

            want[bi] = evalCurve(bandLevelDb_[bi], refDb, bandAmt,
                                 static_cast<double>(params_.maxUpDb),
                                 static_cast<double>(params_.maxDownDb),
                                 static_cast<double>(params_.noiseFloorDb));
            amt[bi] = bandAmt;
            if (bandAmt > 0.0) { common += want[bi] / bandAmt; ++moving; }
        }
        if (moving > 0) common /= moving;
        // Ha a többi sáv emelkedne, egy csak zajt tartalmazó (vagy állandó szintű) sáv ne húzza vissza őket. A visszavételt kérő
        // sáv mindig teljes súllyal számít, így a súly előjelváltáskor sem ugrik.
        if (nb > 1 && common > 0.0) {
            double sum = 0.0, weight = 0.0;
            for (int b = 0; b < nb; ++b) {
                const size_t bi = static_cast<size_t>(b);
                if (amt[bi] <= 0.0) continue;
                const double lag = std::clamp((common * amt[bi] - want[bi] - kBandLagFromDb) / (kBandLagToDb - kBandLagFromDb), 0.0, 1.0);
                const double k = 1.0 - lag * (1.0 - std::clamp(-want[bi] / kBandLagFromDb, 0.0, 1.0));
                sum += k * want[bi] / amt[bi];
                weight += k;
            }
            if (weight > 1e-9) common = sum / weight;
        }

        // A sávok együtt mozognak, egymástól csak keveset térnek el: szabadon mozgó sávokkal nagyobb mértéknél a hangszín
        // hullámzott (hallgatási próba, 2026-12-27). A kikapcsolt vagy 0 %-os sáv nem változik.
        for (int b = 0; b < nb; ++b) {
            const size_t bi = static_cast<size_t>(b);
            const double mid = amt[bi] * common;
            const double wantDb = nb > 1 && amt[bi] > 0.0
                                      ? std::min(std::clamp(want[bi], mid - kBandSpreadDb, mid + kBandSpreadDb), std::max(want[bi], 0.0) + kBandPullUpDb)
                                      : want[bi];

            const double prevG = bandGainDb_[bi];
            const double rel = bandRef_[bi].returning ? std::min(aRel_, aReturnRel_) : aRel_;
            const double c = (wantDb < prevG) ? aAtt_ : rel;
            double nextG = c * prevG + (1.0 - c) * wantDb;
            if (!std::isfinite(nextG) || (std::fabs(wantDb) < 1e-9 && std::fabs(nextG) < 1e-5)) {
                nextG = 0.0;
            }
            bandGainDb_[bi] = nextG;
            if (std::fabs(prevG) > 1e-9 || std::fabs(nextG) > 1e-9) {
                nowAllZero = false;
            }
        }

        // Sávhatárok sima csúsztatása lejátszás közben (max 4 oktáv/s)
        bool xoverMoved = false;
        for (size_t i = 0; i < 3; ++i) {
            if (curXoverHz_[i] != params_.xoverHz[i]) {
                curXoverHz_[i] = static_cast<float>(glideXover(curXoverHz_[i], params_.xoverHz[i], stepDtSec_));
                xoverMoved = true;
            }
        }
        if (xoverMoved) {
            designSidechainFilters();
        }

        allBandsZeroGain_ = nowAllZero;
        bank_.setRamp(curXoverHz_, sr_, bandGainDb_, stepSamples_);

        // Denormal-védelem rögzített mintahelyen (blokkmérettől független)
        scHp_.floorState();
        for (auto& pair : splitLp_) for (auto& f : pair) f.floorState();
        for (auto& pair : splitHp_) for (auto& f : pair) f.floorState();
        bank_.floorState();
        if (xfadeLeft_ > 0) prevBank_.floorState();

        // Kijelző-adatok frissítése (zármentesen)
        mBands_.store(nb, std::memory_order_relaxed);
        for (int b = 0; b < nb; ++b) {
            const size_t bi = static_cast<size_t>(b);
            mBandGain_[bi].store(static_cast<float>(bandGainDb_[bi]), std::memory_order_relaxed);
            mBandIn_[bi].store(static_cast<float>(bandLevelDb_[bi]), std::memory_order_relaxed);
            mBandRef_[bi].store(static_cast<float>(bandRef_[bi].hasRef ? bandRef_[bi].ref : kDefaultRefDb),
                                std::memory_order_relaxed);
        }
        for (int b = nb; b < static_cast<int>(kMaxBands); ++b) {
            const size_t bi = static_cast<size_t>(b);
            mBandGain_[bi].store(0.0f, std::memory_order_relaxed);
            mBandIn_[bi].store(-120.0f, std::memory_order_relaxed);
            mBandRef_[bi].store(static_cast<float>(kDefaultRefDb), std::memory_order_relaxed);
        }
        mWideIn_.store(static_cast<float>(wideLevelDb_), std::memory_order_relaxed);
        mWideOut_.store(static_cast<float>(outLevelDb_), std::memory_order_relaxed);
        mWideRef_.store(static_cast<float>(wideRefNow), std::memory_order_relaxed);
    }

    void publishMeters() noexcept {
        mBands_.store(activeBands_, std::memory_order_relaxed);
        for (size_t b = 0; b < kMaxBands; ++b) {
            mBandGain_[b].store(static_cast<float>(bandGainDb_[b]), std::memory_order_relaxed);
            mBandIn_[b].store(static_cast<float>(bandLevelDb_[b]), std::memory_order_relaxed);
            mBandRef_[b].store(static_cast<float>(bandRef_[b].hasRef ? bandRef_[b].ref : kDefaultRefDb),
                               std::memory_order_relaxed);
        }
        mWideIn_.store(static_cast<float>(wideLevelDb_), std::memory_order_relaxed);
        mWideOut_.store(static_cast<float>(outLevelDb_), std::memory_order_relaxed);
        mWideRef_.store(static_cast<float>(wideRef_.hasRef ? wideRef_.ref : kDefaultRefDb), std::memory_order_relaxed);
    }

    Params params_{};
    std::array<float, 3> curXoverHz_ = { 150.0f, 1000.0f, 5000.0f };
    double sr_ = 48000.0;
    size_t stepSamples_ = kDefaultStep;
    size_t stepPos_ = 0;
    int activeBands_ = 1;
    bool primed_ = false;
    bool allBandsZeroGain_ = true;

    // Időállandók (stepSamples_ lépésközre)
    double stepDtSec_ = 16.0 / 48000.0;
    double aDet_ = 0.0, aAtt_ = 0.0, aRel_ = 0.0, aRef_ = 0.0, aUnlock_ = 0.0, aReturn_ = 0.0, aReturnRel_ = 0.0;

    // Be/kikapcsolás és sávszámváltás átúsztatása
    size_t fadeLen_ = 480;
    size_t xfadeLen_ = 720;
    double wet_ = 0.0, wetTarget_ = 0.0, wetStep_ = 0.0;
    size_t wetLeft_ = 0;
    size_t xfadeLeft_ = 0;

    // Oldallánc
    Biquad2Ch scHp_{};
    Biquad2Ch splitLp_[3][2]{};
    Biquad2Ch splitHp_[3][2]{};
    std::array<double, 4> bandAcc_ = { 0.0, 0.0, 0.0, 0.0 };
    std::array<double, 4> bandEnv_ = { 1e-12, 1e-12, 1e-12, 1e-12 };
    std::array<double, 4> bandLevelDb_ = { -120.0, -120.0, -120.0, -120.0 };
    std::array<double, 4> bandGainDb_ = { 0.0, 0.0, 0.0, 0.0 };
    std::array<RefTracker, 4> bandRef_{};

    double wideAcc_ = 0.0;
    double wideEnv_ = 1e-12;
    double wideLevelDb_ = -120.0;
    double outAcc_ = 0.0, outEnv_ = 1e-12, outLevelDb_ = -120.0;   // a kimenő szint (kijelzőhöz)
    RefTracker wideRef_{};

    // Hangút (aktuális és kifutó)
    ShelfBank bank_{};
    ShelfBank prevBank_{};

    // Zármentes kijelző-adatok
    std::atomic<int> mBands_{ 1 };
    std::atomic<float> mBandGain_[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
    std::atomic<float> mBandIn_[4]{ -120.0f, -120.0f, -120.0f, -120.0f };
    std::atomic<float> mBandRef_[4]{ -23.0f, -23.0f, -23.0f, -23.0f };
    std::atomic<float> mWideIn_{ -120.0f };
    std::atomic<float> mWideOut_{ -120.0f };
    std::atomic<float> mWideRef_{ -23.0f };
};

} // namespace ee_analyzer::dynamics
