#pragma once
/**
 * @file refine_eq.hpp
 * @brief Utómérés U2: a finomító kör. Az ellenőrző mérés (U1, "verify": true) maradék hibájából a lánc ténylegesen
 *        alkalmazott EQ-sávjainak kis lépésű, csillapított finomítása az auto_eq szabályai szerint.
 *
 * A kör (a terv 5.2 pontja szerint):
 *  - Az 1. kör az egy körös javaslat (a korrekció nélküli mérésből). Az ellenőrző mérés a lánc akkori korrekcióját
 *    méri; a k. ellenőrző mérés a k. kör korrekcióját. Belőle a (k + 1). kör javaslata készül, ha nincs leállás.
 *  - Kiindulás: a lánc mostani EQ-sávjai, ahogy az ellenőrző mérés alatt szóltak (a mérés indulásakor a lánc
 *    beállításából vett pillanatkép, ChainEq). A felhasználó közben átállíthatta a javaslatot; a mért görbe az
 *    akkori láncot mutatja, ezért a finomítás csak abból indulhat.
 *  - Bemenet: a maradék hiba e(f) = cél − ellenőrző görbe, 1/6 oktávra simítva, 300 Hz – 3 kHz 0 dB-re igazítva (mint
 *    a verify_residual_rms_db).
 *  - A maradékra az egy körös javaslat szabályai (calculateAutoEq): ami azok szerint nem korrigálható (keskeny völgy,
 *    a hangfal alsó határa alatti emelés, a vágáskorlát, a felső tartomány szabályai), az a finomításba sem kerül.
 *    A finomítás a korrekciós sávban (fullCorrectionMaxHz alatt) dolgozik; a fölötte lévő sávokhoz nem nyúl.
 *    Kivétel a meglévő, túl mély vágás: a maradékban keskeny „völgynek” látszik, de ha a becsült korrekció nélküli
 *    görbében (ellenőrző görbe − a lánc EQ-ja) nincs ott völgy, a vágás 0 dB felé visszavehető (ez nem emelés a
 *    terem kioltásába). A terem valódi kioltása felé a meglévő sávok sem mozdulnak.
 *  - Csillapítás: körönként a szabályok szerint korrigálható maradék kRefineDamping része (60 %) kerül be.
 *  - A meglévő peaking sávok erősítése, frekvenciája és Q-ja kis lépésben változik (kRefineMaxGainStepDb,
 *    kRefineMaxFreqStepOct, kRefineMaxQRatio). Új sáv csak ott, ahol a szabályok szerint korrigálható maradék van, és
 *    nincs a közelében meglévő sáv.
 *  - Az emelés nem lépheti túl azt, amit az egy körös javaslat engedne: a teljes EQ összegzett emelése sehol sem több
 *    a maxBoostDb-nél (ahol a felhasználó lánca már most többet emel, ott nem nő); emelésnél Q <= maxBoostQ; a hangfal
 *    alsó határa alatt nincs új emelés. Az emelés szigorítása (E1) nem ennek a lépésnek a dolga.
 *  - A felhasználó mélyvágását a finomítás nem veszi figyelembe (az ellenőrző mérés mélyvágás nélkül megy).
 *  - Brumm-védelem: a védett sávba (guard) nem kerül új sáv, az ott lévőhöz a finomítás nem nyúl, meglévő sáv nem
 *    mozdulhat bele vagy át rajta, és az EQ összege ott legfeljebb guardMaxDb (ha a lánc már most többet tesz, annál nem több).
 *
 * Leállás (refineStopReason): legfeljebb kRefineMaxRounds kör; ha az előző finomítás után az RMS
 * kRefineMinImprovementDb-nél kevesebbet javult; ha a maradék kisebb a pontok közti szórásnál. Ha a szabályok szerint
 * nincs mit finomítani, az is leállás (nothing_to_refine).
 *
 * Tiszta függvények, állapot nélkül; a mérésvezénylő (measurement_session.hpp) hívja a munkaszálon.
 */
#include "auto_eq.hpp"
#include "param_block.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aqulify::room {

// Csillapítás: a szabályok szerint korrigálható maradék 60 %-a kerül be körönként (a terv 50–70 %-a közepe). A mérés
// a helyfüggő ingadozást és a zajt is mutatja, ezért teljes lépés (100 %) túllőhet; az 50 % lassú: tiszta modellhiba
// esetén 3 kör után a maradék 0,5² = 25 %-a marad, 60 %-nál 0,4² = 16 %-a. Ha a terem a vártnál erősebben reagál
// (pl. a módus a vártnál keskenyebb), a csillapított lépés a 1 / 0,6 ≈ 1,7-szeres hatásig nem lő túl, és 3,3-szeresig
// konvergál (70 %-nál 1,4- és 2,9-szeres).
constexpr float kRefineDamping = 0.6f;
constexpr int kRefineMaxRounds = 3;               // az 1. kör az egy körös javaslat
constexpr double kRefineMinImprovementDb = 0.3;   // ennél kisebb javulás (RMS) két kör között: leállás
constexpr float kRefineMaxGainStepDb = 3.0f;      // egy körben egy sáv erősítése legfeljebb ennyit változik
constexpr float kRefineMaxFreqStepOct = 1.0f / 6.0f;   // ... a frekvenciája legfeljebb 1/6 oktávot
constexpr float kRefineMaxQRatio = 1.5f;          // ... a Q-ja legfeljebb 1,5-szeresére vagy 1/1,5-ére
constexpr float kRefineCoverOct = 1.0f / 3.0f;    // ennyin belül a meglévő sáv viszi a javítást (nincs új sáv)
constexpr float kRefineMinNewBandDb = 0.5f;       // új sáv csak ennél nagyobb (csillapított) erősítéssel
constexpr float kRefineMinChangeDb = 0.1f;        // a görbén ennél kisebb változás: nincs mit finomítani
constexpr double kRefineBandLowHz = 30.0;         // a maradék RMS-ének sávja (= verify_residual_band_hz)
constexpr double kRefineBandHighHz = 500.0;

/** A lánc EQ-ja az ellenőrző mérés alatt (pillanatkép a mérés indulásakor). */
struct ChainEq {
    bool eqOn = false;
    bool split = false;                               // külön bal / jobb EQ
    std::vector<ee_analyzer::EqBandPod> bands;        // közös, illetve split esetén a bal csatornáé
    std::vector<ee_analyzer::EqBandPod> bandsR;       // a jobb csatornáé (csak split esetén)
};

inline bool sameEqBand(const ee_analyzer::EqBandPod& a, const ee_analyzer::EqBandPod& b) {
    return a.type == b.type && a.mode == b.mode && a.slope == b.slope && a.freq == b.freq && a.gainDb == b.gainDb &&
           a.q == b.q && a.width == b.width;
}

inline bool sameChainEq(const ChainEq& a, const ChainEq& b) {
    auto same = [](const std::vector<ee_analyzer::EqBandPod>& x, const std::vector<ee_analyzer::EqBandPod>& y) {
        if (x.size() != y.size()) return false;
        for (size_t i = 0; i < x.size(); ++i)
            if (!sameEqBand(x[i], y[i])) return false;
        return true;
    };
    return a.eqOn == b.eqOn && a.split == b.split && same(a.bands, b.bands) && same(a.bandsR, b.bandsR);
}

/** A lánc EQ-ja a paraméterblokkból (a híd ezt adja a mérésvezénylőnek). */
inline ChainEq chainEqFromParams(const ee_analyzer::ParamData& p) {
    ChainEq c;
    c.eqOn = (p.flags & ee_analyzer::kFlagEq) != 0;
    c.split = p.eqSplit != 0;
    const uint32_t n = std::min(p.numBands, ee_analyzer::kMaxEqBands);
    c.bands.assign(p.bands, p.bands + n);
    if (c.split) {
        const uint32_t nr = std::min(p.numBandsR, ee_analyzer::kMaxEqBands);
        c.bandsR.assign(p.bandsR, p.bandsR + nr);
    }
    return c;
}

/**
 * A sáv görbéje számolható-e az auto_eq modelljével (peaking és polc, RLC BT mód, x1 meredekség). A peaking a motor
 * képletével pontos; a polc közelítés (evalFilterDb).
 */
inline bool chainBandEvaluable(const ee_analyzer::EqBandPod& b) {
    using ee_analyzer::EqBandType;
    return b.mode == static_cast<int32_t>(ee_analyzer::EqFilterMode::RlcBt) && b.slope == 0 &&
           (b.type == static_cast<int32_t>(EqBandType::Bell) || b.type == static_cast<int32_t>(EqBandType::HiShelf) ||
            b.type == static_cast<int32_t>(EqBandType::LoShelf));
}

/** A finomítás ezt a sávot állíthatja: peaking (RLC BT, x1) a korrekciós sávban (20 Hz .. fullCorrectionMaxHz). */
inline bool chainBandRefinable(const ee_analyzer::EqBandPod& b, const AutoEqLimits& lim) {
    return chainBandEvaluable(b) && b.type == static_cast<int32_t>(ee_analyzer::EqBandType::Bell) && b.freq >= 20.0f &&
           b.freq <= lim.fullCorrectionMaxHz;
}

inline AutoEqBand toAutoEqBand(const ee_analyzer::EqBandPod& b) { return AutoEqBand{ b.type, b.freq, b.gainDb, b.q }; }

enum class RefineStop { None, NoImprovement, BelowSpread, MaxRounds, NothingToRefine, ChainChanged, ChannelMismatch };

inline const char* refineStopName(RefineStop s) {
    switch (s) {
        case RefineStop::None: return "";
        case RefineStop::NoImprovement: return "no_improvement";
        case RefineStop::BelowSpread: return "below_spread";
        case RefineStop::MaxRounds: return "max_rounds";
        case RefineStop::NothingToRefine: return "nothing_to_refine";
        case RefineStop::ChainChanged: return "chain_changed";
        case RefineStop::ChannelMismatch: return "channel_mismatch";
    }
    return "";
}

/**
 * A leállási feltételek (a sorrend a kiírt ok elsőbbsége).
 * @param measuredRound az ellenőrző mérés által mért kör (1: az egy körös javaslat korrekciója)
 * @param prevRms az előző kör maradékának RMS-e (NaN: nincs előző finomító kör, az 1. körnél nem vizsgáljuk)
 * @param curRms a mostani maradék RMS-e
 * @param spreadRms a pontok közti szórás RMS-e (NaN: egy pont, nem vizsgálható)
 */
inline RefineStop refineStopReason(int measuredRound, double prevRms, double curRms, double spreadRms) {
    if (measuredRound >= 2 && std::isfinite(prevRms) && std::isfinite(curRms) &&
        prevRms - curRms < kRefineMinImprovementDb)
        return RefineStop::NoImprovement;
    if (std::isfinite(spreadRms) && std::isfinite(curRms) && curRms < spreadRms) return RefineStop::BelowSpread;
    if (measuredRound >= kRefineMaxRounds) return RefineStop::MaxRounds;
    return RefineStop::None;
}

struct RefineResult {
    bool changed = false;                              // false: a szabályok szerint nincs mit finomítani
    std::vector<ee_analyzer::EqBandPod> bands;         // a teljes, alkalmazható sávlista (a nem állított sávok is)
    float preampDb = 0.0f;                             // −(a teljes EQ legnagyobb összegzett emelése), 0: nincs emelés
    double predictedRmsDb = NAN;                       // a modell szerint várható maradék RMS (kRefineBand*)
    std::vector<float> skippedDips;                    // a maradékban kihagyott keskeny völgyek (Hz)
    int adjusted = 0;                                  // a változott meglévő sávok száma
    int added = 0;                                     // új sávok száma
};

/**
 * Egy görbe finomítása.
 * @param verifyCurve az ellenőrző görbe (1/6 oktáv, 0 dB-re igazítva) a cél rácsán
 * @param target a célgörbe ugyanazon a rácson
 * @param chainBands a lánc mostani sávjai ehhez a csatornához (kikapcsolt EQ-nál üres)
 * @param speakerLowCutoffHz a hangfal alsó határa a korrekció nélküli mérésből (alatta nincs új emelés)
 * @param damping a csillapítás (a teszt összevetéséhez paraméter; a motor kRefineDamping-et használ)
 * @param guard a védett sávok (mergeGuards); üres: az eredmény bitre a védelem nélküli
 */
inline RefineResult refineEq(const std::vector<FreqPoint>& verifyCurve, const std::vector<FreqPoint>& target,
                             const std::vector<ee_analyzer::EqBandPod>& chainBands, float speakerLowCutoffHz,
                             uint32_t maxBands, float maxBoostDb, float maxCutDb, const AutoEqLimits& limits,
                             float damping = kRefineDamping, const std::vector<GuardBand>& guard = {}) {
    using ee_analyzer::EqBandPod;
    RefineResult res;
    res.bands = chainBands;
    const size_t n = verifyCurve.size();
    if (n < 2 || target.size() != n) return res;

    std::vector<float> fr(n), e(n);
    for (size_t i = 0; i < n; ++i) {
        fr[i] = verifyCurve[i].freq;
        e[i] = target[i].magDb - verifyCurve[i].magDb;
    }
    std::vector<bool> prot(n, false);   // brumm-védelem: a rács védett pontjai
    for (size_t i = 0; i < n; ++i) prot[i] = inGuard(fr[i], guard);
    std::vector<float> D(n, 0.0f), eOld(n, 0.0f), refOld(n, 0.0f);

    // 2. A szabad paraméterek: a meglévő, állítható sávok és az új sávok
    struct Free {
        size_t idx;          // a res.bands-ben
        float g0, f0, q0;    // a kiinduló értékek (új sávnál a javasolt, csillapított értékek)
        float gOrig;         // a lánc eredeti erősítése (új sávnál 0): emelés ennél nem nőhet a hangfal határa alatt
        float g, f, q;
        std::vector<float> resp;
    };
    std::vector<Free> fb;
    size_t refinableCount = 0;
    for (size_t k = 0; k < chainBands.size(); ++k) {
        const EqBandPod& b = chainBands[k];
        if (!chainBandEvaluable(b)) continue;
        const AutoEqBand ab = toAutoEqBand(b);
        for (size_t i = 0; i < n; ++i) eOld[i] += evalFilterDb(ab, fr[i]);
        if (!chainBandRefinable(b, limits) || inGuard(b.freq, guard)) continue;
        ++refinableCount;
        for (size_t i = 0; i < n; ++i) refOld[i] += evalFilterDb(ab, fr[i]);
        fb.push_back({ k, b.gainDb, b.freq, b.q, b.gainDb, b.gainDb, b.freq, b.q, {} });
    }

    // 1. A maradékra (cél − ellenőrző görbe) az egy körös javaslat szabályai: ez a szabályok szerint korrigálható
    //    rész (D). A korrekciós sáv fölötti sávok kimaradnak. Az emelési korlát a teljes EQ-ra vonatkozik (lim, lent);
    //    a maradékban a meglévő vágás visszavétele is „emelésnek” látszik, ezért itt a korlát az állítható sávok
    //    legmélyebb vágásával nagyobb. A teljes EQ összegzett emelése így is legfeljebb maxBoostDb.
    float deepestCut = 0.0f;
    for (size_t i = 0; i < n; ++i)
        if (fr[i] <= limits.fullCorrectionMaxHz) deepestCut = std::max(deepestCut, -refOld[i]);
    const AutoEqResult P = calculateAutoEq(verifyCurve, target, maxBands, maxBoostDb + deepestCut, maxCutDb, limits, {}, guard);
    std::vector<AutoEqBand> pb;
    for (const auto& b : P.bands) {
        if (b.freq > limits.fullCorrectionMaxHz) continue;
        pb.push_back(b);
        for (size_t i = 0; i < n; ++i) D[i] += evalFilterDb(b, fr[i]);
    }
    //    A kihagyott keskeny völgyek. A maradékban egy túl mély meglévő vágás is keskeny „völgynek” látszik, de annak
    //    visszavétele (legfeljebb 0 dB-ig) nem emelés a terem kioltásába. Hogy melyik melyik, azt a becsült
    //    korrekció nélküli görbe (ellenőrző görbe − a lánc EQ-ja) dönti el: ha abban is keskeny völgy van a közelben
    //    (1/3 oktávon belül), az a terem kioltása: kihagyott völgy marad, és a meglévő sávok sem mozdulnak felé. Ha
    //    nincs, a völgyet a vágás okozza: a környékén (±1/2 oktáv, amíg a maradék pozitív) az állítható sávok
    //    vágásának visszavehető része bekerül D-be.
    if (!P.skippedDips.empty()) {
        std::vector<FreqPoint> roomEst = verifyCurve;
        for (size_t i = 0; i < n; ++i) roomEst[i].magDb = verifyCurve[i].magDb - eOld[i];
        const AutoEqResult P0 = calculateAutoEq(roomEst, target, maxBands, maxBoostDb, maxCutDb, limits, {}, guard);
        for (float d : P.skippedDips) {
            if (d > limits.fullCorrectionMaxHz) continue;
            bool roomNull = false;
            for (float d0 : P0.skippedDips)
                if (std::fabs(std::log2(d0 / d)) <= kRefineCoverOct) roomNull = true;
            if (roomNull) { res.skippedDips.push_back(d); continue; }
            size_t c = 0;
            for (size_t i = 1; i < n; ++i)
                if (std::fabs(std::log2(fr[i] / d)) < std::fabs(std::log2(fr[c] / d))) c = i;
            // csak az állítható sávok vágása vehető vissza (a többit a finomítás nem mozgatja)
            auto back = [&](size_t i) { return std::min(std::max(0.0f, e[i] - D[i]), std::max(0.0f, -refOld[i])); };
            auto nearDip = [&](size_t i) { return std::fabs(std::log2(fr[i] / d)) <= 0.5f && e[i] - D[i] > 0.0f; };
            std::vector<float> add(n, 0.0f);
            for (size_t i = c; i < n && nearDip(i); ++i) add[i] = back(i);
            for (size_t i = c; i-- > 0 && nearDip(i);) add[i] = back(i);
            for (size_t i = 0; i < n; ++i) if (!prot[i]) D[i] += add[i];
        }
    }

    for (const auto& p : pb) {
        bool covered = false;
        for (const auto& f : fb) {
            if (std::fabs(std::log2(p.freq / std::max(1.0f, f.f0))) <= kRefineCoverOct) { covered = true; break; }
        }
        if (covered) continue;
        const float g = damping * p.gainDb;
        if (std::fabs(g) < kRefineMinNewBandDb) continue;
        if (g > 0.0f && p.freq < speakerLowCutoffHz) continue;   // a hangfal alsó határa alatt nincs emelés
        if (refinableCount + static_cast<size_t>(res.added) >= maxBands ||
            res.bands.size() >= ee_analyzer::kMaxEqBands)
            continue;
        EqBandPod nb{};
        nb.type = static_cast<int32_t>(ee_analyzer::EqBandType::Bell);
        nb.mode = static_cast<int32_t>(ee_analyzer::EqFilterMode::RlcBt);
        nb.slope = 0;
        nb.freq = p.freq;
        nb.gainDb = g;
        nb.q = p.q;   // kiindulás; a csillapított erősítéshez illő Q-t a mintakeresés állítja be
        res.bands.push_back(nb);
        ++res.added;
        fb.push_back({ res.bands.size() - 1, g, p.freq, p.q, 0.0f, g, p.freq, p.q, {} });
    }
    if (fb.empty()) return res;

    // A cél: a mostani állítható sávok + a korrigálható maradék csillapított része. A korlát: a teljes EQ összegzett
    // emelése sehol sem több a maxBoostDb-nél (ahol a lánc már most többet emel, ott a mostaninál).
    std::vector<float> T(n), fixedE(n), lim(n), limLo(n, -1e9f);
    for (size_t i = 0; i < n; ++i) {
        T[i] = refOld[i] + damping * D[i];
        fixedE[i] = eOld[i] - refOld[i];
        lim[i] = std::max(maxBoostDb, eOld[i]);
        if (prot[i]) {
            lim[i] = std::min(lim[i], std::max(limits.guardMaxDb, eOld[i]));
            limLo[i] = std::min(-limits.guardMaxDb, eOld[i]);
        }
    }

    const float fLo = 20.0f, fHi = limits.fullCorrectionMaxHz;
    // A doboz: kis lépés a kiinduló értékhez képest, a javaslat határain belül. A kiinduló érték mindig a dobozban
    // van (a felhasználó a határokon kívüli értéket is beállíthatott; azt a finomítás nem kényszeríti el).
    auto boxed = [&](const Free& b, float& g, float& f, float& q) {
        const float gLo = std::min(b.g0, std::max(maxCutDb, b.g0 - kRefineMaxGainStepDb));
        const float gHi = std::max(b.g0, std::min(maxBoostDb, b.g0 + kRefineMaxGainStepDb));
        g = std::clamp(g, gLo, gHi);
        const float fL = std::min(b.f0, std::max(fLo, b.f0 * std::pow(2.0f, -kRefineMaxFreqStepOct)));
        const float fH = std::max(b.f0, std::min(fHi, b.f0 * std::pow(2.0f, kRefineMaxFreqStepOct)));
        f = std::clamp(f, fL, fH);
        const float qL = std::min(b.q0, std::max(0.5f, b.q0 / kRefineMaxQRatio));
        const float qH = std::max(b.q0, std::min(limits.maxCutQ, b.q0 * kRefineMaxQRatio));
        q = std::clamp(q, qL, qH);
    };
    // Az auto_eq emelési szabályai sávonként: emelésnél Q <= maxBoostQ (a lánc meglévő keskeny emelése nem nőhet);
    // a hangfal alsó határa alatt az emelés nem nőhet a lánc eredeti értéke fölé (új sávnál: nincs emelés).
    auto allowed = [&](const Free& b, float g, float f, float q) {
        if (g > 0.0f && q > limits.maxBoostQ && !(g <= b.gOrig + 1e-4f && q <= b.q0 + 1e-4f)) return false;
        if (g > 0.0f && f < speakerLowCutoffHz && g > std::max(0.0f, b.gOrig) + 1e-4f) return false;
        for (const auto& z : guard)
            if (std::max(f, b.f0) >= z.loHz && std::min(f, b.f0) <= z.hiHz) return false;   // védett sávba vagy át rajta
        return true;
    };
    auto respOf = [&](float g, float f, float q, std::vector<float>& out) {
        out.resize(n);
        const AutoEqBand ab{ 1, f, g, q };
        for (size_t i = 0; i < n; ++i) out[i] = evalFilterDb(ab, fr[i]);
    };
    std::vector<float> cur(n, 0.0f);
    for (auto& b : fb) {
        respOf(b.g, b.f, b.q, b.resp);
        for (size_t i = 0; i < n; ++i) cur[i] += b.resp[i];
    }
    auto costOf = [&](const std::vector<float>& c) {
        double s = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double d = static_cast<double>(T[i]) - c[i];
            s += d * d;
            const double over = static_cast<double>(fixedE[i]) + c[i] - lim[i] - 0.005;
            if (over > 0.0) s += 1000.0 * over * over;
            const double under = static_cast<double>(limLo[i]) - 0.005 - fixedE[i] - c[i];
            if (under > 0.0) s += 1000.0 * under * under;
        }
        return s;
    };

    // 3. Mintakeresés (koordinátánként, felező lépésközzel): determinisztikus, a dobozkorlátokon belül
    double cost = costOf(cur);
    float sg = 1.0f, sf = 1.0f / 12.0f, sq = 0.25f;   // dB, oktáv, log2(Q)
    std::vector<float> trial(n), tr;
    for (int it = 0; it < 300 && sg > 0.02f; ++it) {
        bool improved = false;
        for (auto& b : fb) {
            for (int par = 0; par < 3; ++par) {
                for (int dir = -1; dir <= 1; dir += 2) {
                    float g = b.g, f = b.f, q = b.q;
                    if (par == 0) g += dir * sg;
                    else if (par == 1) f *= std::pow(2.0f, dir * sf);
                    else q *= std::pow(2.0f, dir * sq);
                    boxed(b, g, f, q);
                    if (g == b.g && f == b.f && q == b.q) continue;
                    if (!allowed(b, g, f, q)) continue;
                    respOf(g, f, q, tr);
                    for (size_t i = 0; i < n; ++i) trial[i] = cur[i] - b.resp[i] + tr[i];
                    const double c = costOf(trial);
                    if (c < cost - 1e-9) {
                        cost = c;
                        cur.swap(trial);
                        b.resp.swap(tr);
                        b.g = g; b.f = f; b.q = q;
                        improved = true;
                    }
                }
            }
        }
        if (!improved) { sg *= 0.5f; sf *= 0.5f; sq *= 0.5f; }
    }

    // 4. Az emelési korlát biztosan: ha a mintakeresés után valahol túllépné, a változást a kiinduló értékek felé
    //    arányosan visszavesszük (s = 0: a lánc mostani állapota, ami a korlátot teljesíti).
    auto totalAt = [&](double s, std::vector<float>& out) {
        out.assign(n, 0.0f);
        std::vector<float> r;
        for (const auto& b : fb) {
            const bool isNew = b.idx >= chainBands.size();
            const float gs = isNew ? static_cast<float>(s * b.g) : static_cast<float>(b.g0 + s * (b.g - b.g0));
            const float fs = static_cast<float>(b.f0 * std::pow(static_cast<double>(b.f) / b.f0, s));
            const float qs = static_cast<float>(b.q0 * std::pow(static_cast<double>(b.q) / b.q0, s));
            respOf(gs, fs, qs, r);
            for (size_t i = 0; i < n; ++i) out[i] += r[i];
        }
    };
    auto violates = [&](const std::vector<float>& c) {
        for (size_t i = 0; i < n; ++i)
            if (fixedE[i] + c[i] > lim[i] + 0.01f || fixedE[i] + c[i] < limLo[i] - 0.01f) return true;
        return false;
    };
    if (violates(cur)) {
        double lo = 0.0, hi = 1.0;
        std::vector<float> tmp;
        for (int k = 0; k < 20; ++k) {
            const double mid = 0.5 * (lo + hi);
            totalAt(mid, tmp);
            if (violates(tmp)) hi = mid; else lo = mid;
        }
        for (auto& b : fb) {
            const bool isNew = b.idx >= chainBands.size();
            b.g = isNew ? static_cast<float>(lo * b.g) : static_cast<float>(b.g0 + lo * (b.g - b.g0));
            b.f = static_cast<float>(b.f0 * std::pow(static_cast<double>(b.f) / b.f0, lo));
            b.q = static_cast<float>(b.q0 * std::pow(static_cast<double>(b.q) / b.q0, lo));
            if (!allowed(b, b.g, b.f, b.q)) {
                // A visszavett köztes pont csak a fenti sávonkénti szabályt sértheti: emelésnél szélesebb Q, illetve a
                // hangfal határa alatt legfeljebb az eredeti emelés (mindkettő csak csökkenti az emelést)
                if (b.g > 0.0f && b.q > limits.maxBoostQ) b.q = limits.maxBoostQ;
                if (b.g > 0.0f && b.f < speakerLowCutoffHz) b.g = std::min(b.g, std::max(0.0f, b.gOrig));
            }
        }
        cur.assign(n, 0.0f);
        for (auto& b : fb) {
            respOf(b.g, b.f, b.q, b.resp);
            for (size_t i = 0; i < n; ++i) cur[i] += b.resp[i];
        }
    }

    // 5. Volt-e érdemi változás (a görbén)
    float maxChange = 0.0f;
    for (size_t i = 0; i < n; ++i) maxChange = std::max(maxChange, std::fabs(cur[i] - refOld[i]));
    if (maxChange < kRefineMinChangeDb) {
        res.bands = chainBands;
        res.added = 0;
        return res;
    }
    res.changed = true;
    for (const auto& b : fb) {
        EqBandPod& o = res.bands[b.idx];
        const bool isNew = b.idx >= chainBands.size();
        if (!isNew && (std::fabs(b.g - b.g0) > 0.005f || std::fabs(b.f - b.f0) > 0.005f || std::fabs(b.q - b.q0) > 0.005f))
            ++res.adjusted;
        o.gainDb = b.g;
        o.freq = b.f;
        o.q = b.q;
    }

    // 6. Előerősítés (mint az egy körös javaslatnál: a teljes EQ legnagyobb összegzett emelése) és a várható maradék
    float maxPos = 0.0f;
    double ss = 0.0;
    int cnt = 0;
    for (size_t i = 0; i < n; ++i) {
        float hi = 0.0f;   // ugyanez a legnagyobb mintavételen (kAutoEqHighSampleRate): a magas sávok ott szélesebbek
        for (const auto& b : res.bands)
            if (chainBandEvaluable(b)) hi += evalFilterDb(toAutoEqBand(b), fr[i], kAutoEqHighSampleRate);
        maxPos = std::max({ maxPos, fixedE[i] + cur[i], hi });
        if (fr[i] >= kRefineBandLowHz && fr[i] <= kRefineBandHighHz) {
            const double d = static_cast<double>(e[i]) - (cur[i] - refOld[i]);
            ss += d * d;
            ++cnt;
        }
    }
    res.preampDb = maxPos > 0.01f ? -maxPos : 0.0f;
    res.predictedRmsDb = cnt > 0 ? std::sqrt(ss / cnt) : NAN;
    return res;
}

} // namespace aqulify::room
