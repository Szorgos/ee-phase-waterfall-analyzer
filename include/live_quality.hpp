#pragma once
/**
 * @file live_quality.hpp
 * @brief Hangminőség-fokozatok (Kis gépigény / Kiegyensúlyozott / Legjobb minőség) és az élő út késési korlátja.
 *
 * Terv: _eszkozok/terv-hangminoseg-ablak-2026-12-09.md (2. és 4. fejezet, a tulajdonos 9 döntésével).
 *
 * - A fokozat beállításcsomag: a valódi (mentett) mezőket írja át (applyTier), a felület a modulpaneleken ugyanezt
 *   látja. Ha a mezők eltérnek a táblázattól, a fokozat „Egyéni” (matchTier = kTierNone).
 * - A mentett beállítás a lejátszó oszlopa. Az élő láncok (rendszerhang, zónák) ebből egy hatásos másolatot futtatnak
 *   (applyLive): amíg a becsült késés a ParamData::liveCapMs fölött van, a modulmódok lefelé lépnek: EQ -> IIR,
 *   mélyvágás -> IIR, mono -> IIR, Loudness -> rövidebb mód, végül a limiter túlmintavételezése -> ki.
 * - A késés becslése a modulok saját képleteiből számol (a decramp és a limiter túlmintavételezőjének késését felülről
 *   becsli: az LSP Oversampler legfeljebb 62 mintát késleltet). A lánc által jelentett késést nem lépheti túl; ezt a
 *   test_dsp [9f] ellenőrzi, a keresztkorrelációval mért késéssel együtt.
 * - Nem része a korlátnak (nem lép le): a konvolver blokkillesztése (a hoszt blokkméretétől függ), a kimeneti fokozat
 *   csatornakésleltetése (a hangszórók távolságának kiegyenlítése) és a Stereo Tools késleltetése (csatornák közötti).
 *
 * Minden függvény valós idejű szálról is hívható (csak mezőírás és számolás, foglalás nélkül), kivéve a
 * firLatencyFor-t (a mono-keverés FIR-kernelének tervezése) és az AudioOptions-szal dolgozókat (azok másolnak): ezek
 * nem valós idejűek.
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "param_block.hpp"
#include "audio_options.hpp"
#include "ee_dsp.hpp"
#include "harmonics.hpp"
#include "mono_bass.hpp"
#include "out_stage.hpp"

namespace ee_analyzer::liveq {

/** A fokozatok azonosítója (ParamData::qualityTier és a protokoll "tier" mezője). */
enum Tier : int32_t { kTierNone = 0, kTierLow = 1, kTierBalanced = 2, kTierBest = 3 };

/** A protokoll neve: "low", "balanced", "best"; ismeretlen / nincs fokozat: "custom" („Egyéni”). */
inline const char* tierName(int32_t t) {
    switch (t) {
        case kTierLow: return "low";
        case kTierBalanced: return "balanced";
        case kTierBest: return "best";
        default: return "custom";
    }
}

/**
 * Egy fokozat mentett (lejátszó oldali) mezői. A szintek, a görbék, a modulok be/ki állapota és a konvolver nem
 * változnak. A felmintavételezésből csak a szűrő minősége (motor és előbeállítás; a 7. döntés), a szabály és a
 * célráta nem.
 */
struct TierPreset {
    int32_t eqMode;            // EqMode
    int32_t eqDecramp;
    int32_t playerEqRank;      // a lejátszó saját láncának EQ-alaprangja (0 = automatikus; AetherChain::setPlayerEqRank)
    int32_t subsonicMode;      // 0 IIR, 1 FIR
    int32_t monoMode;          // 0 IIR, 1 FIR
    int32_t loudMode;          // 0..7
    int32_t limOversampling;   // 0..22
    int32_t ditherMode;        // Legjobbnál feltétel nélkül bekapcsol (applyTier); más fokozatnál csak bekapcsolva íródik
    int upsampleEngine;        // audioopt: 0 libsoxr
    int upsamplePreset;        // audioopt: 0 lineáris, 1 köztes, 2 minimum, 4 referencia
};

/**
 * A táblázat (terv 2.1; mérve: 1. fejezet). A Kis gépigény az élő út korlátja alatt van (15,7 ms), így ott az élő út és
 * a lejátszó ugyanazt kapja; a másik kettő élő oszlopát az applyLive állítja elő.
 */
inline const TierPreset& preset(int32_t tier) {
    static constexpr TierPreset kLow{ 0, 0, 0, 0, 0, 2, 0, 1, 0, 2 };
    static constexpr TierPreset kBalanced{ 3, 0, 13, 1, 1, 5, 22, 1, 0, 1 };
    static constexpr TierPreset kBest{ 3, 0, 16, 1, 1, 7, 22, 2, 0, 4 };
    return tier == kTierLow ? kLow : tier == kTierBest ? kBest : kBalanced;
}

/**
 * A Legjobb fokozat dithere, kikapcsolt Kimeneti fokozat mellett (K7). Ha a kikapcsolt modulban eltett szint, polaritás vagy
 * késleltetés van, a fokozat nem kapcsolhatja be a modult, mert azok is életbe lépnének: a modul kikapcsolva marad, és a
 * lánc végén csak a dither fut. Az állapot a meglévő mezőkből következik, külön mező nincs hozzá.
 */
inline bool tierDitherOnly(const ParamData& d) {
    return !d.has(kFlagOutStage) && d.qualityTier == kTierBest && d.ditherMode == preset(kTierBest).ditherMode &&
           !outstage::OutStage::neutral(d);
}

/** Be van-e kapcsolva a lánc végi dither (a modullal, vagy a Legjobb fokozattal). Hogy fut-e, a jel módosításától is függ. */
inline bool endDitherOn(const ParamData& d) { return d.ditherMode != 0 && (d.has(kFlagOutStage) || tierDitherOnly(d)); }

/** A fokozat beírása a mentett mezőkbe (1..3; más érték: nem változik semmi). */
inline void applyTier(ParamData& d, int32_t tier) {
    if (tier < kTierLow || tier > kTierBest) return;
    const TierPreset& t = preset(tier);
    d.eqMode = t.eqMode;
    d.eqDecramp = t.eqDecramp;
    d.playerEqRank = t.playerEqRank;
    d.subsonicMode = t.subsonicMode;
    d.monoMode = t.monoMode;
    d.loudMode = t.loudMode;
    d.limOversampling = t.limOversampling;
    if (tier == kTierBest) {
        if (outstage::OutStage::neutral(d)) d.set(kFlagOutStage, true);   // különben csak a dither fut (tierDitherOnly)
        d.ditherMode = t.ditherMode;
    } else if (d.ditherMode != 0) {
        d.ditherMode = t.ditherMode;
    }
    d.qualityTier = tier;
}

/**
 * A fokozat teljes beírása: a mentett mezők (applyTier) és a felmintavételezési szűrő. A szűrőből nemcsak az előbeállítás
 * sorszáma, hanem a tényleges értékei is (sávszélesség, záró sáv, pontosság, fázis; automatikus szűrőhossz), mert az
 * átalakító csak ezeket olvassa. A set_quality_tier üzenet és a terhelés-tanácsadó `tier` lépése is ezt hívja, így a
 * kettő ugyanazt írja. Érvénytelen fokozatra nem változik semmi.
 */
inline void applyTierWithUpsample(ParamData& d, audioopt::AudioOptions& o, int32_t tier) {
    if (tier < kTierLow || tier > kTierBest) return;
    applyTier(d, tier);
    o.upsampleEngine = preset(tier).upsampleEngine;
    audioopt::applyUpsamplePreset(o, preset(tier).upsamplePreset);
}

/**
 * A ParamData fokozatmezői egyeznek-e a fokozattal.
 * A Legjobb fokozat szigorú (bekapcsolt lánc végi dither és ditherMode == 2 is kell hozzá); a Kis gépigény és a
 * Kiegyensúlyozott tűrő marad (a kikapcsolt dither nem számít).
 */
inline bool matchesParams(const ParamData& d, int32_t tier) {
    if (tier < kTierLow || tier > kTierBest) return false;
    const TierPreset& t = preset(tier);
    const bool ditherOk = tier == kTierBest ? (endDitherOn(d) && d.ditherMode == t.ditherMode)
                                            : (d.ditherMode == 0 || d.ditherMode == t.ditherMode);
    return d.eqMode == t.eqMode && d.eqDecramp == t.eqDecramp && d.playerEqRank == t.playerEqRank &&
           d.subsonicMode == t.subsonicMode && d.monoMode == t.monoMode && d.loudMode == t.loudMode &&
           d.limOversampling == t.limOversampling && ditherOk;
}

/** Melyik fokozattal egyezik a ParamData (a felmintavételezés nélkül); kTierNone: „Egyéni”. */
inline int32_t matchTierParams(const ParamData& d) {
    for (int32_t t = kTierLow; t <= kTierBest; ++t)
        if (matchesParams(d, t)) return t;
    return kTierNone;
}

/**
 * Tényleges dither-beállítások a Legjobb fokozatnál (H4/a és H4/c; a mentett ParamData-t nem módosítja):
 *  - H4/a: 16 bites eszköznél 16 bitre, különben (24 bit vagy ismeretlen / lebegőpontos élő út) 24 bitre számol;
 *  - H4/c: ha a lánc végi dither be van kapcsolva (endDitherOn), a limiter saját dithere 0.
 * Feltétel: matchTierParams(saved) == kTierBest.
 */
inline void applyEffectiveDither(ParamData& eff, const ParamData& saved, int deviceBits) noexcept {
    if (matchTierParams(saved) != kTierBest) return;
    eff.ditherBits = deviceBits == 16 ? 16 : 24;
    if (endDitherOn(eff)) eff.limDither = 0;
}

/**
 * A szűrő tényleges értékei (sávszélesség, záró sáv, pontosság, fázis, automatikus szűrőhossz) az előbeállításéi-e. A
 * mentett sorszám nem számít: régi mentésben a sorszám mellett más értékek is állhatnak. Tűrés: mint az
 * AudioOptions::operator==.
 */
inline bool usesFilterOf(const audioopt::AudioOptions& o, int upsamplePreset) {
    audioopt::AudioOptions w;
    audioopt::applyUpsamplePreset(w, upsamplePreset);
    if (w.upsamplePreset != upsamplePreset) return false;   // az Egyéninek nincsenek gyári értékei
    return o.upsampleTaps == w.upsampleTaps && o.upsamplePrecision == w.upsamplePrecision &&
           std::abs(o.upsamplePassbandEnd - w.upsamplePassbandEnd) < 1e-4 &&
           std::abs(o.upsampleStopbandBegin - w.upsampleStopbandBegin) < 1e-4 &&
           std::abs(o.upsamplePhase - w.upsamplePhase) < 1e-4;
}

/** A fokozat felmintavételezési szűrője egyezik-e: a motor és a szűrő tényleges értékei. */
inline bool matchesUpsample(const audioopt::AudioOptions& o, int32_t tier) {
    if (tier < kTierLow || tier > kTierBest) return false;
    return o.upsampleEngine == preset(tier).upsampleEngine && usesFilterOf(o, preset(tier).upsamplePreset);
}

/**
 * Az élő út (rendszerhang) a Legjobb fokozat szűrője helyett a Lineárist kapja-e. A Referencia szűrő a rendszerhang-híd
 * előtöltését kb. 90-ről 540 ms-ra emelné, így a videók hangja késne. Feltételek:
 *  - a szűrőt a Legjobb fokozat állította be: a legutóbb alkalmazott fokozat (ParamData::qualityTier) a Legjobb, és a
 *    hangopciók pontosan az ő értékei. A kézzel, fokozat nélkül beállított szűrőt az élő út is változatlanul kapja;
 *  - az élő korlát módja nem „Mindig hosszú”. Ahol a korlát nincs megvalósítva (Windows), ott a mód nem számít.
 * Szándékosan nem függ attól, hogy a korlát éppen fut-e (felismert videó): a híd szűrőváltása újratöltéssel, vagyis
 * kihagyással jár, így a szűrő csak a felhasználó saját váltására változik.
 */
inline bool liveUsesFastFilter(const audioopt::AudioOptions& o, int32_t qualityTier, bool capImplemented) {
    if (qualityTier != kTierBest || !matchesUpsample(o, kTierBest)) return false;
    return !capImplemented || o.liveCapMode != static_cast<int>(livesrc::Mode::Long);
}

/** A rendszerhang-híd hatásos hangopciói (a mentett beállítás nem változik). Nem valós idejű: másol. */
inline audioopt::AudioOptions liveUpsampleOptions(audioopt::AudioOptions o, int32_t qualityTier, bool capImplemented) {
    if (liveUsesFastFilter(o, qualityTier, capImplemented)) audioopt::applyUpsamplePreset(o, 0);
    return o;
}

// ------------------------------------------------------------------ késésbecslés (mintában, a lánc rátáján)

/**
 * A Mono FIR-ágának késleltetése (mono_bass.hpp: félhossz + blokk), mintában; 0: ismeretlen. A mélyvágásé (S2 óta)
 * képletből jön (mono::subsonicFirLatency), ezért itt nincs táblázata.
 */
struct FirLatency {
    size_t mix = 0;
};

/** Nem valós idejű (a keverés kernelét megtervezi): ugyanaz a számítás, mint a MonoBass::setSampleRate-é. */
inline FirLatency firLatencyFor(uint32_t sr) {
    FirLatency f;
    if (sr == 0) return f;
    const double s = static_cast<double>(sr);
    f.mix = mono::firHalfLength(mono::kFirMonoDesignHz, s) + mono::firBlock(s);
    return f;
}

/** Az LSP Oversampler legnagyobb késleltetése (Lanczos 24 bit, lsp-dsp-units Oversampler::latency). */
constexpr size_t kOversamplerMaxLatency = 62;

/**
 * A Loudness késleltetése: 1 << rang, a rang a mód 48 kHz-es mérete a rátához igazítva, 8..16 (ee_dsp_loudness.cpp). Az
 * IIR módé 0, kivéve 176,4 kHz-től, ahol helyette az FFT 512 fut (ee::Loudness::effectiveMode).
 */
inline size_t loudnessLatency(int32_t mode, uint32_t sr) {
    mode = ee::Loudness::effectiveMode(mode, sr);
    if (mode <= 0 || sr == 0) return 0;
    static constexpr int kRank[8] = { 0, 8, 9, 10, 11, 12, 13, 14 };
    const int shift = static_cast<int>(std::lround(std::log2(static_cast<double>(sr) / 48000.0)));
    const int r = std::clamp(kRank[std::min(mode, 7)] + shift, 8, 16);
    return size_t{1} << r;
}

/**
 * Az EQ késleltetése: IIR-ben csak a decramp túlmintavételezője; FIR/FFT-ben 1,5·N, SPM-ben N (N = 2^rang).
 * A decramp (túlmintavételezés) csak IIR és FIR módban fut (ee_dsp_lsp.cpp calc_oversampler_mode): FIR-ben a kernel
 * késése a szorzóval osztva, plusz a túlmintavételező (felső becslés); FFT / SPM módban nincs decramp.
 * playerRank: a lejátszó saját lánca (a rang a ParamData::playerEqRank szerint, Equalizer::rankFor); különben az élő
 * láncok automatikus rangja (Equalizer::firRankFor).
 */
inline size_t eqLatency(const ParamData& d, uint32_t sr, bool playerRank = false) {
    if (!d.has(kFlagEq) || sr == 0) return 0;
    const bool iir = d.eqMode == static_cast<int32_t>(EqMode::Iir);
    const bool fir = d.eqMode == static_cast<int32_t>(EqMode::Fir);
    const uint32_t dec = iir || fir ? std::max<uint32_t>(1, ee::Equalizer::decrampFactor(d.eqDecramp, sr)) : 1u;
    const size_t ovs = dec > 1 ? kOversamplerMaxLatency : 0;
    if (iir) return ovs;
    const size_t n = size_t{1} << (playerRank ? ee::Equalizer::rankFor(sr, d.playerEqRank) : ee::Equalizer::firRankFor(sr));
    const size_t base = d.eqMode == static_cast<int32_t>(EqMode::Spm) ? n : n + n / 2;
    return base / dec + ovs;
}

/** A limiter késleltetése: előretekintés + kétszer a túlmintavételező (felső becslés, ee_dsp_lsp.cpp Limiter::update). */
inline size_t limiterLatency(const ParamData& d, uint32_t sr) {
    if (!d.has(kFlagLimiter) || sr == 0) return 0;
    const size_t look = static_cast<size_t>(std::ceil(static_cast<double>(d.limLookaheadMs) * sr / 1000.0));
    return look + (d.limOversampling > 0 ? 2 * kOversamplerMaxLatency : 0) + 2;
}

/** A mélyvágás FIR-késleltetése (IIR-ben és kikapcsolva 0): a MonoBass-szal azonos képlet, foglalás nélkül. */
inline size_t subsonicLatency(const ParamData& d, uint32_t sr) {
    if (d.subsonicHz <= 0 || d.subsonicMode == 0 || sr == 0) return 0;
    return mono::subsonicFirLatency(static_cast<double>(d.subsonicHz), static_cast<double>(sr));
}

/** A mono-keverés FIR-késleltetése (IIR-ben és kikapcsolva 0). */
inline size_t monoLatency(const ParamData& d, const FirLatency& fir) {
    return d.has(kFlagMono) && d.monoMode != 0 ? fir.mix : 0;
}

/**
 * A korlát alá tartozó modulok becsült összes késleltetése, mintában (384 kHz fölött a lánc átenged: 0). playerRank: a
 * lejátszó saját lánca (az EQ hosszú szűrője, lásd eqLatency).
 */
inline size_t chainLatency(const ParamData& d, uint32_t sr, const FirLatency& fir, bool playerRank = false) {
    if (sr == 0 || sr > audioopt::kMaxDspRate) return 0;
    return eqLatency(d, sr, playerRank) + (d.has(kFlagLoudness) ? loudnessLatency(d.loudMode, sr) : 0) + subsonicLatency(d, sr) +
           monoLatency(d, fir) + harm::latencyFor(d, sr) + limiterLatency(d, sr);
}

inline double toMs(size_t samples, uint32_t sr) { return sr ? 1000.0 * static_cast<double>(samples) / sr : 0.0; }

// ------------------------------------------------------------------ az élő út korlátja

/** Melyik modul módját léptette le az élő út (a felület „élő úton: …” jelzéséhez). */
enum Override : uint32_t {
    kOvSubsonic = 1u << 0, kOvMono = 1u << 1, kOvEq = 1u << 2, kOvLoud = 1u << 3, kOvLimiter = 1u << 4,
};

/** A felülírások protokollneve, ebben a sorrendben. */
struct OverrideName { uint32_t bit; const char* name; };
inline constexpr OverrideName kOverrideNames[] = {
    { kOvSubsonic, "subsonic" }, { kOvMono, "mono" }, { kOvEq, "eq" }, { kOvLoud, "loudness" }, { kOvLimiter, "limiter" },
};

/**
 * Az élő út hatásos beállítása helyben. Ha a becsült késés (chainLatency) a d.liveCapMs fölött van, sorban lefelé lép:
 * 1. EQ -> IIR; 2. mélyvágás -> IIR; 3. mono -> IIR; 4. Loudness -> a Legjobb fokozatban IIR (176,4 kHz alatt, nem
 * Raspberry Pi-n; a 8. döntés), különben a 4-es, a 2-es, végül a 0-s (IIR) mód közül az első, amelyik a korlát alá
 * visz (a 3-as nem pontosabb a 2-esnél, az 1-es pontatlanabb, terv 1.2; 176,4 kHz-től a 2-es az utolsó, mert ott a 0-s
 * helyett is az fut); 5. a limiter túlmintavételezése -> ki.
 * Minden lépés után újraszámol, és megáll, amint a korlát alá ért. liveCapMs = 0: nincs korlát, d érintetlen.
 * lowPower: Raspberry Pi (a Legjobb fokozat élő Loudness-e ott a 2-es mód). A szintek, a görbék, a be/ki állapot és a
 * hangerő nem változnak. @return a lefelé léptetett modulok (Override bitjei).
 */
inline uint32_t applyLive(ParamData& d, uint32_t sr, bool lowPower, const FirLatency& fir) {
    if (d.liveCapMs <= 0 || sr == 0 || sr > audioopt::kMaxDspRate) return 0;
    const size_t cap = static_cast<size_t>(static_cast<double>(d.liveCapMs) * sr / 1000.0);
    auto over = [&] { return chainLatency(d, sr, fir) > cap; };
    if (!over()) return 0;
    const bool bestTier = matchTierParams(d) == kTierBest;
    uint32_t ov = 0;
    if (d.has(kFlagEq) && d.eqMode != static_cast<int32_t>(EqMode::Iir)) {
        d.eqMode = static_cast<int32_t>(EqMode::Iir);
        ov |= kOvEq;
        if (!over()) return ov;
    }
    if (d.subsonicHz > 0 && d.subsonicMode != 0) {
        d.subsonicMode = 0;
        ov |= kOvSubsonic;
        if (!over()) return ov;
    }
    if (d.has(kFlagMono) && d.monoMode != 0) {
        d.monoMode = 0;
        ov |= kOvMono;
        if (!over()) return ov;
    }
    if (d.has(kFlagLoudness) && d.loudMode != 0) {
        const int32_t before = d.loudMode;
        if (bestTier && ee::Loudness::effectiveMode(0, sr) == 0 && !lowPower) {
            d.loudMode = 0;
        } else {
            static constexpr int32_t kSteps[] = { 4, 2, 0 };
            for (const int32_t m : kSteps) {
                if (m != 0 && m >= d.loudMode) continue;
                if (ee::Loudness::effectiveMode(m, sr) != m) break;   // ezen a rátán nincs késleltetés nélküli mód
                d.loudMode = m;
                if (!over()) break;
            }
        }
        if (d.loudMode != before) ov |= kOvLoud;
        if (!over()) return ov;
    }
    if (d.has(kFlagLimiter) && d.limOversampling != 0) {
        d.limOversampling = 0;
        ov |= kOvLimiter;
    }
    return ov;
}

/**
 * Az Equalizer APO pluginjának szánt beállítás élő korlát mellett (Windows): a motor lépteti le, mert a plugin a
 * hangforrást nem ismeri, a közös memóriában pedig nincs hely a jelzésnek. A plugin a léptetett módokból nem ismerné fel a
 * Legjobb fokozatot, ezért a tényleges dithert is itt írjuk be. d a mentett beállítás; ha a korlát alatt van, változatlan.
 */
inline ParamData pluginLiveParams(const ParamData& saved, uint32_t sr, const FirLatency& fir) {
    ParamData d = saved;
    if (applyLive(d, sr, false, fir) == 0) return saved;
    applyEffectiveDither(d, saved, 0);
    return d;
}

} // namespace ee_analyzer::liveq
