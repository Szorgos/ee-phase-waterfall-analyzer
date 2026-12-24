#pragma once
/**
 * @file auto_eq.hpp
 * @brief Automatikus szobakorrekció (Auto-EQ), célgörbe illesztés, gain limitek, többpontos átlagolás.
 */

#include "engine_filter.hpp"
#include "smoothing.hpp"
#include "mono_bass.hpp"
#include "param_block.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace aqulify::room {

struct AutoEqBand {
    int type = 1;         // 1 = Peaking (Bell), 3 = Highshelf, 5 = Lowshelf
    float freq = 1000.0f;
    float gainDb = 0.0f;
    float q = 1.0f;       // a motor saját Q-ja (RLC BT); a harangnál nem az RBJ szerinti Q, lásd engine_filter.hpp
};

struct AutoEqLimits {
    float fullCorrectionMaxHz = 500.0f;  // teljes erejű korrekció felső határa (Hz)
    float highMaxGainDb = 2.5f;          // felső határ fölött legnagyobb eltérés (±dB)
    float highMaxQ = 1.0f;               // felső határ fölött csak széles szűrő (Q <= 1,0)
    float maxBoostQ = 3.0f;              // emelésnél legnagyobb Q (keskeny kioltást nem tölt fel)
    float maxCutQ = 10.0f;               // vágásnál legnagyobb Q
    // Vágáskorlát (M1): a vágás a teljes erejű sávban se legyen mélyebb a cutCapOctaveFraction oktávra simított
    // többletnél. Finom (pl. „Változó”, 200 Hz alatt 1/24 oktávos) simításnál a keskeny nyers csúcsra különben mély
    // vágás jutna. 0: nincs korlát.
    int cutCapOctaveFraction = 6;
    // A módustartomány felső határa. Fölötte a csúcsok jellemzően nem szobamódusok (hanem pl. tükröződések), ezért ott
    // a vágás összegzetten legfeljebb aboveModalMaxCutDb, a Q legfeljebb aboveModalMaxQ lehet, a keskeny
    // (Q > 1,5 · aboveModalMaxQ) csúcsot pedig nem vágjuk. aboveModalMaxCutDb = 0: nincs ilyen korlát.
    float modalMaxHz = 300.0f;
    float aboveModalMaxCutDb = 4.0f;
    float aboveModalMaxQ = 3.0f;
    float rolloffDropDb = 6.0f;          // hangszóró alsó határ: -6 dB a 300 Hz–3 kHz átlaghoz képest
    bool enforceRolloffGuard = true;     // alsó határ alatt tilos emelni
    bool enforceTotalBoostLimit = true;  // a sávok összegzett emelése se lépje túl a maxBoostDb-t
    // Brumm-védelem: a védett sávban nincs szűrőközép, és a szomszédos szűrők szoknyája ott összesen sem több
    // guardMaxDb-nél (a mérés rácspontjain). Az utolsó guardReserveDb csak a távoli szűrőké (a szoknyájuk ott legfeljebb
    // 0,1 dB): a közeli szűrők a keretet nem merítik ki előlük.
    float guardMaxDb = 1.0f;
    float guardReserveDb = 0.2f;
    float guardMaxNarrow = 2.0f;         // a szoknya miatt a szűrő Q-ja legfeljebb ennyiszeres lehet
};

struct AutoEqResult {
    std::vector<AutoEqBand> bands;
    float peakErrorDb = 0.0f;
    float rmsErrorDb = 0.0f;
    float targetPreampDb = 0.0f;
    float speakerLowCutoffHz = 20.0f;
    std::vector<float> skippedDips;      // kihagyott mély, keskeny kioltások frekvenciái (Hz)
};

/** A javasolt mélyvágás legnagyobb vesztesége a hangfal −6 dB-es alsó pontján (S2, a tulajdonos döntése: 0,3 dB). */
constexpr double kSubsonicRecommendMaxLossDb = 0.3;
/** Ez alatti alsó ponttal (teljes sávú rendszer vagy mélynyomó) nincs javaslat. */
constexpr double kSubsonicRecommendMinF6Hz = 24.0;
/** A mérés figyelmeztetési küszöbe (measurement_manager): ennél kisebb jel-zaj viszonynál nincs javaslat. */
constexpr double kSubsonicRecommendMinSnrDb = 12.0;
/** A calculateAutoEq ezt adja, ha 300 Hz alatt nem talált alsó pontot: ilyenkor az alsó pont ismeretlen. */
constexpr double kSubsonicRecommendNoF6Hz = 300.0;

/**
 * S2b: a mért hangfal-esésből javasolt védő mélyvágás (Hz; 0 = nincs javaslat).
 * A legnagyobb egész fc 10–60 Hz között, amelynél a motor valódi mélyvágó szűrőjének (Butterworth-4, ugyanazok az
 * együtthatók, 48 kHz-en) vesztesége f6-on legfeljebb kSubsonicRecommendMaxLossDb. Nincs javaslat, ha f6 ≤ 24 Hz, ha f6
 * a mérési rács alja (a valódi alsó pont nem ismert), ha nincs alsó pont (300 Hz), vagy ha a jel-zaj viszony 12 dB alatti.
 * Nem valós idejű (a mérés eredményének összeállításakor fut).
 * @param f6Hz a hangfal −6 dB-es alsó pontja (speakerLowCutoffHz; kétcsatornás mérésnél a kisebbik)
 * @param snrDb a mérés jel-zaj viszonya
 * @param gridLoHz a mérési rács legalsó frekvenciája
 */
inline int recommendSubsonicHz(double f6Hz, double snrDb, double gridLoHz) {
    if (!std::isfinite(f6Hz) || !std::isfinite(snrDb) || f6Hz <= kSubsonicRecommendMinF6Hz) return 0;
    if (snrDb < kSubsonicRecommendMinSnrDb) return 0;
    if (f6Hz <= gridLoHz * (1.0 + 1e-6) || f6Hz >= kSubsonicRecommendNoF6Hz) return 0;
    constexpr double sr = 48000.0;
    for (int fc = ee_analyzer::kSubsonicMaxHz; fc >= ee_analyzer::kSubsonicMinHz; --fc) {
        const double lossDb = -20.0 * std::log10(std::abs(ee_analyzer::mono::subsonicResponse(fc, sr, f6Hz)));
        if (lossDb <= kSubsonicRecommendMaxLossDb) return fc;
    }
    return 0;   // 24 Hz fölötti f6-nál nem fordul elő (10 Hz-nél a veszteség 24 Hz-en is < 0,01 dB)
}

/**
 * Több mérési pozíció energiaspektrumának átlagolása (Power Averaging).
 * Elkerüli a fáziskioltásokat.
 */
inline std::vector<FreqPoint> powerAveragePositions(const std::vector<std::vector<FreqPoint>>& positions) {
    if (positions.empty()) return {};
    if (positions.size() == 1) return positions[0];

    const size_t numPoints = positions[0].size();
    std::vector<FreqPoint> avg = positions[0];

    for (size_t i = 0; i < numPoints; ++i) {
        double sumPower = 0.0;
        size_t count = 0;
        for (const auto& pos : positions) {
            if (i < pos.size()) {
                sumPower += std::pow(10.0, pos[i].magDb / 10.0);
                count++;
            }
        }
        if (count > 0 && sumPower > 1e-12) {
            avg[i].magDb = static_cast<float>(10.0 * std::log10(sumPower / count));
        }
    }

    return avg;
}

/** Brumm-védelem: f valamelyik védett sávban van-e. */
inline bool inGuard(float f, const std::vector<GuardBand>& guard) {
    return std::any_of(guard.begin(), guard.end(), [f](const GuardBand& g) { return f >= g.loHz && f <= g.hiHz; });
}

/** Több pont védett sávjainak egyesítése: növekvő, egymást nem átfedő sávok (lineHz: a legalsó vonal). */
inline std::vector<GuardBand> mergeGuards(std::vector<GuardBand> g) {
    std::sort(g.begin(), g.end(), [](const GuardBand& a, const GuardBand& b) { return a.loHz < b.loHz; });
    std::vector<GuardBand> out;
    for (const auto& b : g) {
        if (!out.empty() && b.loHz <= out.back().hiHz) {
            out.back().hiHz = std::max(out.back().hiHz, b.hiHz);
            out.back().lineHz = std::min(out.back().lineHz, b.lineHz);
        } else out.push_back(b);
    }
    return out;
}

/**
 * A védett sávok a felületnek, a `guard_zones` mező értéke: [{"lo_hz":45.60,"hi_hz":54.20,"line_hz":50,"reason":"hum"}],
 * növekvő sorrendben; összevont sávnál a line_hz a legalsó vonal. Ugyanezt küldi a mérési eredmény (üres listánál a mező
 * ki sem megy) és a Részletes korrekció válasza (detailed_json.hpp; ott üres is lehet).
 */
inline std::string guardZonesJson(const std::vector<GuardBand>& guard) {
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(2);
    o << '[';
    for (size_t i = 0; i < guard.size(); ++i)
        o << (i ? "," : "") << "{\"lo_hz\":" << guard[i].loHz << ",\"hi_hz\":" << guard[i].hiHz
          << ",\"line_hz\":" << static_cast<int>(std::lround(guard[i].lineHz)) << ",\"reason\":\"hum\"}";
    o << ']';
    return o.str();
}

/**
 * A görbe a védett sávokon áthidalva: a sáv két szomszédja között log-frekvencián egyenes. A brumm így a szomszédos
 * csúcsok szélességét, a hangfal alsó határát és a vágáskorlátot sem torzítja.
 */
inline std::vector<FreqPoint> bridgeGuards(std::vector<FreqPoint> c, const std::vector<GuardBand>& guard) {
    const size_t n = c.size();
    for (size_t i = 0; i < n;) {
        if (!inGuard(c[i].freq, guard)) { ++i; continue; }
        size_t e = i;
        while (e < n && inGuard(c[e].freq, guard)) ++e;
        if (i == 0 && e == n) return c;   // nincs miből áthidalni
        const FreqPoint a = i > 0 ? c[i - 1] : c[e], b = e < n ? c[e] : c[i - 1];
        const double span = std::log2(static_cast<double>(b.freq) / a.freq);
        for (size_t k = i; k < e; ++k) {
            const double t = i > 0 && e < n ? std::log2(static_cast<double>(c[k].freq) / a.freq) / span : 0.0;
            c[k].magDb = static_cast<float>(a.magDb + t * (static_cast<double>(b.magDb) - a.magDb));
        }
        i = e;
    }
    return c;
}

/** A szobakorrekció számításainak mintavétele (Hz): ezen számol a felület előnézete is (gui5 roomMath.ts). */
constexpr double kAutoEqSampleRate = 48000.0;
/**
 * Az emelési korlát és az előerősítés második ellenőrző mintavétele (Hz). A motor harangja a Nyquist-frekvencia közelében
 * a mintavételtől függ: 48 kHz-en 10 kHz fölött keskenyebb, mint 96 kHz-en vagy fölötte. Ezért az egymást átfedő magas
 * sávok összege nagyobb mintavételen (vagy decramp mellett) több lehet, mint 48 kHz-en. A legnagyobb mintavételen a harang
 * gyakorlatilag az analóg alakja; a két szélső eset együtt a köztes mintavételeket is lefedi.
 */
constexpr double kAutoEqHighSampleRate = 384000.0;

/**
 * Harang a szokásos (RBJ, analóg prototípus) képlettel (dB). NEM a motor RLC BT harangja: ott a Q mást jelent (lásd
 * engine_filter.hpp). Csak oda való, ahol valóban RBJ szerinti szűrő szól (pl. APO módú sáv, szintetikus szoba).
 */
inline float evalRbjBellDb(const AutoEqBand& b, float f) {
    const double w = static_cast<double>(f) / std::max(1.0f, b.freq);
    const double q = std::max(0.1f, b.q);
    const double A = std::pow(10.0, b.gainDb / 40.0);
    const double re = 1.0 - w * w;
    const double num_im = w * (A / q);
    const double den_im = w / (A * q);
    const double mag2 = (re * re + num_im * num_im) / std::max(1e-12, (re * re + den_im * den_im));
    return static_cast<float>(10.0 * std::log10(std::max(1e-12, mag2)));
}

/**
 * Egy EQ-sáv (RLC BT, x1) átvitele (dB).
 *
 * Harang (1): pontosan az, amit a motor megszólaltat (engine_filter.hpp, sectionLnH); a b.q a motor saját Q-ja.
 * Polcok (3 felső, 5 alsó): közelítés, a Q-tól független, és NEM egyezik a motor polcával (a motoré a sarok körül
 * meredekebb, és a Q-tól is függ). Az egy körös javaslat nem ad polcot; a képletet a finomító kör (a felhasználó meglévő
 * polcai) és a tartalék előerősítés használja. Az eltérést a test_room „w1” szakasza kiírja.
 * @param fs a szűrő mintavétele
 */
inline float evalFilterDb(const AutoEqBand& b, float f, double fs = kAutoEqSampleRate) {
    if (b.type == 1) {
        engine_filter::Sec s;
        s.type = 1;
        s.f = std::max(1.0f, b.freq);
        s.db = b.gainDb;
        s.q = std::max(0.0f, b.q);
        return static_cast<float>(engine_filter::kDbPerNeper * engine_filter::sectionLnH(s, fs, f).real());
    }
    const double w = static_cast<double>(f) / std::max(1.0f, b.freq);
    const double g = b.gainDb;
    if (b.type == 3) return static_cast<float>(g * (w * w) / (1.0 + w * w));   // Highshelf
    if (b.type == 5) return static_cast<float>(g / (1.0 + w * w));             // Lowshelf
    return 0.0f;
}

/**
 * A javasolt harang motor-Q-ja: a kívánt alak-Q (félérték-szélességből, RBJ szerint) átszámítva a motor Q-jára ennél az
 * erősítésnél, legfeljebb maxQ. A korlát így a motornak kiadott Q-ra szól: a javaslat nem lehet keskenyebb, mint amit a
 * motor ezzel a Q-határral eddig is megszólaltatott.
 */
inline float autoEqEngineQ(double shapeQ, float gainDb, float maxQ) {
    return static_cast<float>(std::clamp(bellQRbjToEngine(shapeQ, gainDb), 0.0, static_cast<double>(maxQ)));
}

/**
 * Célgörbéhez illesztett parametrikus korrekció számítása biztonsági határokkal.
 * @param measuredIn Mért (és simított, kalibrált) frekvenciamenet
 * @param target Célgörbe (ha üres, 0 dB vízszintes cél)
 * @param maxBands Legfeljebb ennyi parametrikus sáv (alapból 10, max 32)
 * @param maxBoostDb Legnagyobb megengedett emelés (összegzetten is, alapból +3.0 dB)
 * @param minCutDb Legnagyobb megengedett vágás (pl. -24.0 dB szobamódusokhoz)
 * @param limits Konfigurálható korrekciós határok (felső határ, alsó határ, keskeny emelés, összegzett korlát)
 * @param rawMeasuredIn A simítatlan mért görbe ugyanazon a rácson (a vágáskorláthoz). Ha üres vagy más a rácsa, a
 *                    korlátot a measured görbe további simításával számoljuk.
 * @param guard Brumm-védelem: a növekvő, egymást nem átfedő védett sávok (mergeGuards). Oda nem kerül szűrő, és a görbe
 *              ottani része a számítást sem befolyásolja. Üres: az eredmény bitre a védelem nélküli.
 */
inline AutoEqResult calculateAutoEq(const std::vector<FreqPoint>& measuredIn,
                                    const std::vector<FreqPoint>& target = {},
                                    uint32_t maxBands = 10,
                                    float maxBoostDb = 3.0f,
                                    float minCutDb = -24.0f,
                                    const AutoEqLimits& limits = AutoEqLimits{},
                                    const std::vector<FreqPoint>& rawMeasuredIn = {},
                                    const std::vector<GuardBand>& guard = {}) {
    AutoEqResult res;
    const bool guarded = !guard.empty();
    std::vector<FreqPoint> bridged, bridgedRaw;
    if (guarded) {
        bridged = bridgeGuards(measuredIn, guard);
        bridgedRaw = rawMeasuredIn;
        // A simítatlan görbe egyes pontjai szórnak: a sávban az áthidalt simított görbe áll a helyükön
        for (size_t i = 0; bridgedRaw.size() == bridged.size() && i < bridged.size(); ++i)
            if (inGuard(bridged[i].freq, guard)) bridgedRaw[i].magDb = bridged[i].magDb;
    }
    const std::vector<FreqPoint>& measured = guarded ? bridged : measuredIn;
    const std::vector<FreqPoint>& rawMeasured = guarded ? bridgedRaw : rawMeasuredIn;
    if (measured.empty()) return res;

    const size_t n = measured.size();
    std::vector<float> errorCurve(n, 0.0f);
    std::vector<float> rawNeeded(n, 0.0f);
    std::vector<float> targetDbs(n, 0.0f);
    std::vector<float> freqs(n);

    // 1. Hangszóró alsó határának becslése: -6 dB pont a 300 Hz – 3 kHz átlaghoz képest
    double midSum = 0.0;
    int midCnt = 0;
    for (const auto& p : measured) {
        if (p.freq >= 300.0f && p.freq <= 3000.0f) {
            midSum += p.magDb;
            ++midCnt;
        }
    }
    const float midRefDb = midCnt > 0 ? static_cast<float>(midSum / midCnt) : 0.0f;
    float lowCutoffHz = measured.front().freq;
    if (limits.enforceRolloffGuard) {
        const float thresh = midRefDb - limits.rolloffDropDb;
        lowCutoffHz = 300.0f;
        for (const auto& p : measured) {
            if (p.freq > 300.0f) break;
            if (p.magDb >= thresh) {
                lowCutoffHz = p.freq;
                break;
            }
        }
    }
    res.speakerLowCutoffHz = lowCutoffHz;

    // 2. Különbség képzése a célgörbéhez képest
    for (size_t i = 0; i < n; ++i) {
        freqs[i] = measured[i].freq;
        float targetDb = 0.0f;
        if (!target.empty()) {
            if (freqs[i] <= target.front().freq) targetDb = target.front().magDb;
            else if (freqs[i] >= target.back().freq) targetDb = target.back().magDb;
            else {
                size_t lo = 0, hi = target.size() - 1;
                while (hi - lo > 1) {
                    const size_t mid = (lo + hi) >> 1;
                    if (target[mid].freq <= freqs[i]) lo = mid;
                    else hi = mid;
                }
                const double logF = std::log10(freqs[i]);
                const double logL = std::log10(target[lo].freq);
                const double logH = std::log10(target[hi].freq);
                const double t = (logH > logL) ? ((logF - logL) / (logH - logL)) : 0.0;
                targetDb = static_cast<float>(target[lo].magDb + t * (target[hi].magDb - target[lo].magDb));
            }
        }

        // Korrekciós igény = Target - Measured
        targetDbs[i] = targetDb;
        float needed = targetDb - measured[i].magDb;
        rawNeeded[i] = needed;
        // A hangszóró saját alsó határa alatt tilos emelni
        if (limits.enforceRolloffGuard && freqs[i] < lowCutoffHz && needed > 0.0f) {
            needed = 0.0f;
        }
        // Gain limitek érvényesítése (hangszóró- és klippelésvédelem)
        needed = std::clamp(needed, minCutDb, maxBoostDb);
        errorCurve[i] = needed;
    }

    // 2b. Vágáskorlát (M1): a cél és a cutCapOctaveFraction oktávra simított mért görbe különbsége. A simítatlan görbéből
    // számoljuk, ha megvan ugyanazon a rácson; különben a már simított measured görbét simítjuk tovább.
    std::vector<float> capNeeded;
    if (limits.cutCapOctaveFraction > 0) {
        bool rawOk = rawMeasured.size() == n;
        for (size_t i = 0; rawOk && i < n; ++i) {
            rawOk = std::fabs(rawMeasured[i].freq - freqs[i]) <= 1e-3f * freqs[i];
        }
        const std::vector<FreqPoint> capSm = smoothSpectrum(rawOk ? rawMeasured : measured, limits.cutCapOctaveFraction);
        capNeeded.resize(n);
        for (size_t i = 0; i < n; ++i) {
            capNeeded[i] = std::clamp(targetDbs[i] - capSm[i].magDb, minCutDb, maxBoostDb);
        }
    }

    // A félérték-metszés frekvenciája a két szomszédos rácspont között log f-ben lineárisan interpolálva. A rács első
    // félérték alatti pontja a csúcsot oldalanként akár egy rácslépéssel (1/24 oktáv) szélesebbnek mutatná, és a vágás
    // Q-ja ezzel kisebb, a szűrő szélesebb lenne.
    auto crossFreq = [&](const std::vector<float>& curve, size_t inIdx, size_t outIdx, float half) -> float {
        const float a = curve[inIdx], b = curve[outIdx];
        const float t = (std::fabs(a - b) > 1e-6f) ? std::clamp((a - half) / (a - b), 0.0f, 1.0f) : 1.0f;
        const double la = std::log2(static_cast<double>(freqs[inIdx]));
        const double lb = std::log2(static_cast<double>(freqs[outIdx]));
        return static_cast<float>(std::pow(2.0, la + t * (lb - la)));
    };

    // 3. Iteratív szűrőillesztés a reziduális hibára
    std::vector<float> residual = errorCurve;
    std::vector<float> totalEq(n, 0.0f);
    std::vector<float> totalEqHi(n, 0.0f);   // ugyanez kAutoEqHighSampleRate-en, csak az emelési korláthoz és a preamphoz
    std::vector<bool> masked(n, false);
    std::vector<size_t> guardIdx;            // a rács védett pontjai
    for (size_t i = 0; guarded && i < n; ++i)
        if (inGuard(freqs[i], guard)) { guardIdx.push_back(i); masked[i] = true; }

    auto recordSkippedDip = [&](float freq) {
        for (float existing : res.skippedDips) {
            if (std::fabs(std::log2(freq / std::max(1.0f, existing))) < 0.35f) return;
        }
        res.skippedDips.push_back(freq);
    };

    const uint32_t maxAttempts = std::max<uint32_t>(maxBands * 8, 24);
    for (uint32_t attempt = 0; attempt < maxAttempts && res.bands.size() < maxBands; ++attempt) {
        // Legnagyobb abszolút hiba keresése a nem maszkolt pontokon
        size_t maxIdx = 0;
        float maxErr = 0.0f;
        bool found = false;
        for (size_t i = 0; i < n; ++i) {
            if (masked[i]) continue;
            if (std::abs(residual[i]) > std::abs(maxErr)) {
                maxErr = residual[i];
                maxIdx = i;
                found = true;
            }
        }

        if (!found || std::abs(maxErr) < 0.25f) break; // Elértük a kívánt toleranciát

        const float peakF = freqs[maxIdx];
        const float peakGain = maxErr;

        // Q becslése félérték-szélességből
        const float halfVal = peakGain * 0.5f;
        size_t leftIdx = 0, rightIdx = n - 1;
        float leftF = freqs.front(), rightF = freqs.back();
        bool leftFound = false, rightFound = false;

        for (int i = static_cast<int>(maxIdx) - 1; i >= 0; --i) {
            if ((peakGain > 0.0f && residual[i] <= halfVal) || (peakGain < 0.0f && residual[i] >= halfVal)) {
                leftIdx = static_cast<size_t>(i);
                leftF = freqs[i];
                leftFound = true;
                break;
            }
        }
        for (size_t i = maxIdx + 1; i < n; ++i) {
            if ((peakGain > 0.0f && residual[i] <= halfVal) || (peakGain < 0.0f && residual[i] >= halfVal)) {
                rightIdx = i;
                rightF = freqs[i];
                rightFound = true;
                break;
            }
        }

        const double bwOct = std::log2(std::max(1.05, static_cast<double>(rightF) / std::max(1.0f, leftF)));
        const double qEst = std::sqrt(std::pow(2.0, bwOct)) / std::max(0.01, std::pow(2.0, bwOct) - 1.0);

        auto maskSpan = [&]() {
            const size_t lo = (leftIdx < maxIdx) ? leftIdx : (maxIdx > 0 ? maxIdx - 1 : 0);
            const size_t hi = (rightIdx > maxIdx) ? rightIdx : std::min(n - 1, maxIdx + 1);
            for (size_t i = lo; i <= hi; ++i) masked[i] = true;
        };

        // Hangszóró alsó határa alatt nincs emelés
        if (peakGain > 0.0f && limits.enforceRolloffGuard && peakF < lowCutoffHz) {
            maskSpan();
            continue;
        }

        // Pozitív igénynél a clampelt plató hamis, túl kicsi Q-t adna: a valódi kioltás szélességét a nyers igényen mérjük
        if (peakGain > 0.0f && peakF <= limits.fullCorrectionMaxHz) {
            size_t rawPeakIdx = maxIdx;
            float rawPeakVal = rawNeeded[maxIdx];
            const size_t sLo = (leftIdx < maxIdx) ? leftIdx : (maxIdx > 0 ? maxIdx - 1 : 0);
            const size_t sHi = (rightIdx > maxIdx) ? rightIdx : std::min(n - 1, maxIdx + 1);
            for (size_t i = sLo; i <= sHi; ++i) {
                if (rawNeeded[i] > rawPeakVal) {
                    rawPeakVal = rawNeeded[i];
                    rawPeakIdx = i;
                }
            }
            const float rawHalf = rawPeakVal * 0.5f;
            float rLeftF = freqs.front(), rRightF = freqs.back();
            for (int i = static_cast<int>(rawPeakIdx) - 1; i >= 0; --i) {
                if (rawNeeded[i] <= rawHalf) { rLeftF = freqs[i]; break; }
            }
            for (size_t i = rawPeakIdx + 1; i < n; ++i) {
                if (rawNeeded[i] <= rawHalf) { rRightF = freqs[i]; break; }
            }
            const double rawBwOct = std::log2(std::max(1.05, static_cast<double>(rRightF) / std::max(1.0f, rLeftF)));
            const double rawQEst = std::sqrt(std::pow(2.0, rawBwOct)) / std::max(0.01, std::pow(2.0, rawBwOct) - 1.0);
            if (rawQEst > static_cast<double>(limits.maxBoostQ)) {
                if (rawPeakVal >= 3.5f) recordSkippedDip(freqs[rawPeakIdx]);
                // A teljes kioltás környékét lemaszkoljuk, hogy a plató szélére se kerüljön emelés
                size_t mLo = rawPeakIdx, mHi = rawPeakIdx;
                while (mLo > 0 && rawNeeded[mLo - 1] > 0.5f) --mLo;
                while (mHi + 1 < n && rawNeeded[mHi + 1] > 0.5f) ++mHi;
                for (size_t i = mLo; i <= mHi; ++i) masked[i] = true;
                continue;
            }
        }

        float bandGain = peakGain;
        float bandQ = static_cast<float>(qEst);   // alak-Q (a görbe félérték-szélességéből)
        float maxEngineQ = limits.maxCutQ;        // a sávtípus Q-határa, a motornak kiadott Q-ra

        if (peakF > limits.fullCorrectionMaxHz) {
            // Felső határ fölött keskeny (fésűszűrő) eltéréseket nem korrigálunk; csak széles, kis sáv engedett
            if (qEst > static_cast<double>(limits.highMaxQ) * 1.5 || limits.highMaxGainDb < 0.25f) {
                maskSpan();
                continue;
            }
            bandQ = std::clamp(static_cast<float>(qEst), 0.5f, limits.highMaxQ);
            maxEngineQ = limits.highMaxQ;
            const float hiMaxBoost = std::min(maxBoostDb, limits.highMaxGainDb);
            const float hiMinCut = std::max(minCutDb, -limits.highMaxGainDb);
            bandGain = std::clamp(peakGain, hiMinCut, hiMaxBoost);
            if (std::abs(bandGain) < 0.35f) {
                maskSpan();
                continue;
            }
        } else if (peakGain > 0.0f) {
            // Mély, keskeny kioltás: EQ nem tölti fel (csak a terhelés nőne)
            if (qEst > static_cast<double>(limits.maxBoostQ)) {
                if (rawNeeded[maxIdx] >= 3.5f) recordSkippedDip(peakF);
                maskSpan();
                continue;
            }
            bandQ = std::clamp(static_cast<float>(qEst), 0.5f, limits.maxBoostQ);
            maxEngineQ = limits.maxBoostQ;
            bandGain = std::clamp(peakGain, 0.0f, maxBoostDb);
        } else {
            // Vágás a teljes erejű sávban. Q a rácspontok közt interpolált félérték-szélességből.
            const float lF = leftFound ? crossFreq(residual, leftIdx + 1, leftIdx, halfVal) : leftF;
            const float rF = rightFound ? crossFreq(residual, rightIdx - 1, rightIdx, halfVal) : rightF;
            const double cutBwOct = std::log2(std::max(1.05, static_cast<double>(rF) / std::max(1.0f, lF)));
            const double cutQ = std::sqrt(std::pow(2.0, cutBwOct)) / std::max(0.01, std::pow(2.0, cutBwOct) - 1.0);
            bandQ = std::clamp(static_cast<float>(cutQ), 0.5f, limits.maxCutQ);
            bandGain = std::clamp(peakGain, minCutDb, 0.0f);

            // M1: a vágás legfeljebb a simított többlet (a csúcs félérték-szélességén belül a legnagyobb, a már
            // elhelyezett sávokkal csökkentve), a módustartomány fölött pedig legfeljebb aboveModalMaxCutDb.
            float floorDb = bandGain;
            if (!capNeeded.empty()) {
                const size_t lo = (leftIdx < maxIdx) ? leftIdx : (maxIdx > 0 ? maxIdx - 1 : 0);
                const size_t hi = (rightIdx > maxIdx) ? rightIdx : std::min(n - 1, maxIdx + 1);
                float smExcess = 0.0f;
                for (size_t i = lo; i <= hi; ++i) smExcess = std::min(smExcess, capNeeded[i] - totalEq[i]);
                floorDb = std::max(floorDb, smExcess);
            }
            if (limits.aboveModalMaxCutDb > 0.0f && peakF > limits.modalMaxHz) {
                // Keskeny csúcs a módustartomány fölött: helyfüggő (tükröződés, fésűszűrő), nem vágjuk.
                if (bandQ > limits.aboveModalMaxQ * 1.5f) {
                    maskSpan();
                    continue;
                }
                bandQ = std::min(bandQ, limits.aboveModalMaxQ);
                maxEngineQ = std::min(maxEngineQ, limits.aboveModalMaxQ);
                // A korlát az összegzett vágásra szól: a már elhelyezett sávok itteni vágását is beszámítjuk.
                floorDb = std::max(floorDb, -limits.aboveModalMaxCutDb - std::min(0.0f, totalEq[maxIdx]));
            }
            if (floorDb > -0.35f) {
                maskSpan();
                continue;
            }
            bandGain = floorDb;
        }

        // A motor harangjának szélessége az erősítéstől is függ, ezért a kiadott Q mindig az adott erősítéshez tartozik
        // (a lenti két felezésben is): a sáv alakja így a kívánt marad.
        auto bandWithGain = [&](float g) {
            AutoEqBand b;
            b.type = 1; // Peaking
            b.freq = peakF;
            b.gainDb = g;
            b.q = autoEqEngineQ(bandQ, g, maxEngineQ);
            return b;
        };
        AutoEqBand band = bandWithGain(bandGain);

        // M1: a módustartomány fölötti sáv (az 500 Hz fölötti széles is) a modalMaxHz..fullCorrectionMaxHz zónában
        // sehol ne vigye az összegzett vágást aboveModalMaxCutDb alá (a szomszédos sávok szoknyájával együtt).
        if (band.gainDb < 0.0f && limits.aboveModalMaxCutDb > 0.0f && peakF > limits.modalMaxHz) {
            auto zoneOk = [&](float gTest) {
                const AutoEqBand tmp = bandWithGain(gTest);
                for (size_t i = 0; i < n; ++i) {
                    if (freqs[i] <= limits.modalMaxHz || freqs[i] > limits.fullCorrectionMaxHz) continue;
                    const float after = totalEq[i] + evalFilterDb(tmp, freqs[i]);
                    if (after < std::min(totalEq[i], -limits.aboveModalMaxCutDb) - 0.01f) return false;
                }
                return true;
            };
            if (!zoneOk(band.gainDb)) {
                float lo = 0.0f, hi = band.gainDb;   // lo megfelel, hi nem
                for (int it = 0; it < 14; ++it) {
                    const float mid = 0.5f * (lo + hi);
                    if (zoneOk(mid)) lo = mid;
                    else hi = mid;
                }
                band = bandWithGain(lo);
                if (band.gainDb > -0.35f) {
                    maskSpan();
                    continue;
                }
            }
        }

        // Brumm-védelem: a szűrő szoknyája a védett sávban. Előbb keskenyebb szűrő (a csúcs javítása így megmarad), és
        // csak ha az kevés, kisebb erősítés; 1 dB alatt már nem érdemes szűrőt tenni.
        if (!guardIdx.empty()) {
            auto guardOk = [&](const AutoEqBand& b) {
                float own = 0.0f, total = 0.0f;
                for (size_t i : guardIdx) {
                    const float s = evalFilterDb(b, freqs[i]);
                    own = std::max(own, std::fabs(s));
                    total = std::max(total, std::fabs(totalEq[i] + s));
                }
                return total <= limits.guardMaxDb - (own > 0.1f ? limits.guardReserveDb : 0.0f);
            };
            if (!guardOk(band)) {
                const float g0 = band.gainDb, q0 = bandQ;
                auto withQ = [&](float s, float g) { bandQ = q0 * s; return bandWithGain(g); };
                float lo = 1.0f, hi = limits.guardMaxNarrow;
                if (guardOk(withQ(hi, g0))) {   // lo nem felel meg, hi igen
                    for (int it = 0; it < 12; ++it) {
                        const float mid = 0.5f * (lo + hi);
                        if (guardOk(withQ(mid, g0))) hi = mid;
                        else lo = mid;
                    }
                    band = withQ(hi, g0);
                } else {
                    float ok = 0.0f, bad = g0;
                    for (int it = 0; it < 14; ++it) {
                        const float mid = 0.5f * (ok + bad);
                        if (guardOk(withQ(hi, mid))) ok = mid;
                        else bad = mid;
                    }
                    band = withQ(hi, ok);
                }
                if (std::fabs(band.gainDb) < std::min(1.0f, std::fabs(g0))) {
                    maskSpan();
                    continue;
                }
            }
        }

        // Összegzett emelés korlátozása: az egymást átfedő sávok összege se lépje túl a maxBoostDb-t, a motor egyik
        // mintavételén sem
        if (limits.enforceTotalBoostLimit && band.gainDb > 0.0f) {
            auto maxTotalWith = [&](float gTest) {
                const AutoEqBand tmp = bandWithGain(gTest);
                float pk = 0.0f;
                for (size_t i = 0; i < n; ++i) {
                    pk = std::max({ pk, totalEq[i] + evalFilterDb(tmp, freqs[i]),
                                    totalEqHi[i] + evalFilterDb(tmp, freqs[i], kAutoEqHighSampleRate) });
                }
                return pk;
            };
            if (maxTotalWith(band.gainDb) > maxBoostDb) {
                float lo = 0.0f, hi = band.gainDb;
                for (int it = 0; it < 14; ++it) {
                    const float mid = 0.5f * (lo + hi);
                    // Kis tartalék: a korlátig kitöltött helyen különben egy távoli sáv 0,001 dB-es szoknyája is túllépés
                    // volna, és a további emelések (máshol is) kimaradnának.
                    if (maxTotalWith(mid) <= maxBoostDb - 0.01f) lo = mid;
                    else hi = mid;
                }
                band = bandWithGain(lo);
                if (band.gainDb < 0.25f) {
                    maskSpan();
                    continue;
                }
            }
        }

        res.bands.push_back(band);

        // Reziduum és összegzett EQ frissítése
        for (size_t i = 0; i < n; ++i) {
            const float fDb = evalFilterDb(band, freqs[i]);
            totalEq[i] += fDb;
            totalEqHi[i] += evalFilterDb(band, freqs[i], kAutoEqHighSampleRate);
            residual[i] -= fDb;
        }
    }

    // 4. Csúcs- és RMS hiba, valamint szükséges előerősítés (preamp) számítása
    float peakErr = 0.0f;
    double sumSq = 0.0;
    float maxPositiveEq = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float e = std::abs(residual[i]);
        peakErr = std::max(peakErr, e);
        sumSq += static_cast<double>(e) * e;
        maxPositiveEq = std::max({ maxPositiveEq, totalEq[i], totalEqHi[i] });
    }
    res.peakErrorDb = peakErr;
    res.rmsErrorDb = static_cast<float>(std::sqrt(sumSq / std::max<size_t>(1, n)));
    res.targetPreampDb = maxPositiveEq > 0.01f ? -maxPositiveEq : 0.0f;

    return res;
}

} // namespace aqulify::room
