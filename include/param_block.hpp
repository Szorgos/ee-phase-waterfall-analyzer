#pragma once
/**
 * @file param_block.hpp
 * @brief Zármentes paraméterblokk (seqlock) a GUI/híd szál és a valós idejű audio szál között.
 *
 * Kizárólag POD típusokat és címfüggetlen (lock-free) atomikat tartalmaz, ezért
 * folyamatok közötti közös memóriában (Windows: audiodg.exe <-> Aqulify.exe)
 * is biztonságosan használható.
 *
 * A modulok paraméterei az EasyEffects beállításaival egyeznek (ugyanaz a jelentés, mértékegység,
 * tartomány és alapérték), mert ugyanazokat a DSP könyvtárakat hajtják meg:
 *   EQ: LSP Parametric Equalizer x32, Limiter: LSP Limiter Stereo, Bass Enhancer: Calf,
 *   Crossfeed: libbs2b, Convolver: zita-convolver.
 * A Magic Touch (automatikus hangszépítő, magic_touch.hpp) az Aqulify saját modulja.
 */
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ee_analyzer {

constexpr uint32_t kMaxEqBands = 32;

/** A params.bin fájl és a közös memória paraméter-formátumának verziója. */
constexpr uint32_t kParamLayoutVersion = 19;

/** Közös fázissimítás (phase_smooth.hpp): a szakaszok száma és a beállítási tartomány (terv S10, 6.1: 30–300 Hz). */
constexpr int32_t kPhaseSmoothMaxSections = 4;
constexpr float kPhaseSmoothMinHz = 30.0f;
constexpr float kPhaseSmoothMaxHz = 300.0f;
constexpr float kPhaseSmoothMinQ = 0.3f;
constexpr float kPhaseSmoothMaxQ = 3.0f;
constexpr float kPhaseSmoothDefaultHz = 80.0f;
constexpr float kPhaseSmoothDefaultQ = 0.7f;

/** Felharmonikusok (harmonics.hpp): a sávok legnagyobb száma, és a 2.–5. felharmonikus legnagyobb mértéke (%). */
constexpr int32_t kHarmMaxBands = 5;
constexpr float kHarmMaxPct[4] = { 20.0f, 15.0f, 8.0f, 6.0f };
/** Kompresszor (compressor.hpp): a sávok legnagyobb száma. */
constexpr int32_t kCompMaxBands = 4;

/** Az élő út alapértelmezett késési korlátja (ms): ITU-R BT.1359-1, a hang megengedett késése a képhez képest. */
constexpr int32_t kLiveCapDefaultMs = 30;
/** Az élő út késési korlátjának felső határa (ms): EBU R37-2007, végpontok között a hang legfeljebb ennyit késhet. */
constexpr int32_t kLiveCapMaxMs = 60;

/** A mélyvágás (subsonicHz) állítható tartománya, 1 Hz-es lépésben; 0 = ki (S2, 2026-12-21; előtte 10/15/…/35 Hz). */
constexpr int32_t kSubsonicMinHz = 10;
constexpr int32_t kSubsonicMaxHz = 60;

enum ParamFlags : uint32_t {
    kFlagEq        = 1u << 0,
    kFlagCrossfeed = 1u << 1,
    kFlagConvolver = 1u << 2,
    kFlagLimiter   = 1u << 3,
    kFlagBass      = 1u << 4,
    kFlagMagic     = 1u << 5,   // Magic Touch
    kFlagMono      = 1u << 6,   // Mono-keverés (mono_bass.hpp); a mélyvágás a v16 óta ettől független (subsonicHz > 0)
    kFlagAutogain  = 1u << 7,   // Autogain (autogain.hpp)
    kFlagOutStage  = 1u << 8,   // Kimeneti fokozat: csatornánkénti késleltetés / szint / polaritás és dither (out_stage.hpp)
    kFlagLoudness  = 1u << 9,   // Loudness (ISO 226, LSP loud_comp)
    kFlagStereoTools = 1u << 10, // Stereo Tools (Calf Stereo Tools)
    kFlagPhaseSmooth = 1u << 11, // Közös fázissimítás (phase_smooth.hpp, params v18): csak psCount > 0 mellett hat
    kFlagEqLinearBass = 1u << 12, // EQ, FIR / FFT mód: a mély, keskeny sávok is a lineáris fázisú kernelben maradnak
                                  // („Végig lineáris”). 0 = pontos: ezeket a kernel előtti IIR számolja. SPM és IIR
                                  // módban nincs hatása. Nem modul, önmagában semmit nem kapcsol be.
    // 13–15. bit: a láncos profilbetöltés számlálója (kProfileLoadMask), nem kapcsoló
    kFlagHarmonics = 1u << 16,   // Felharmonikusok (harmonics.hpp, params v19): csak 0-nál nagyobb hatásnál fut
    kFlagCompressor = 1u << 17,  // Kompresszor (compressor.hpp, params v19): csak 0-nál nagyobb mértéknél fut
    kFlagInitialized = 1u << 31, // a GUI legalább egyszer beállította
};

/**
 * A teljes hangláncot hozó profil betöltésének számlálója a flags-ben: 1 … 7 körbe, 0 = ebben a motorfutásban még nem volt. A
 * lánc a változásából tudja, hogy a váltás profilbetöltés (AetherChain::applyParamsRT: mindig úsztatott váltás, utána lassú
 * felfutás). Azért itt van, mert a Windowson az Equalizer APO pluginje csak a ParamData-t kapja meg, és így az elrendezés (v18)
 * nem változik. A 0-ra váltás nem betöltés. Fájlból és zónába nem kerül (loadParamBytes, multiout::sanitize), különben a
 * visszaállítás betöltésnek látszana.
 */
constexpr uint32_t kProfileLoadShift = 13;
constexpr uint32_t kProfileLoadMask = 7u << kProfileLoadShift;

/** EasyEffects / LSP sávtípus ("bandTypeLabels") */
enum class EqBandType : int32_t {
    Off = 0, Bell = 1, HiPass = 2, HiShelf = 3, LoPass = 4, LoShelf = 5, Notch = 6,
    Resonance = 7, AllPass = 8, BandPass = 9, LadderPass = 10, LadderRej = 11,
};
constexpr int32_t kEqBandTypeCount = 12;

/** EasyEffects / LSP sáv szűrőmód ("bandModeLabels") */
enum class EqFilterMode : int32_t {
    RlcBt = 0, RlcMt = 1, BwcBt = 2, BwcMt = 3, LrxBt = 4, LrxMt = 5, ApoDr = 6,
};
constexpr int32_t kEqFilterModeCount = 7;

/** EasyEffects / LSP EQ üzemmód ("modeLabels": IIR, FIR, FFT, SPM) */
enum class EqMode : int32_t { Iir = 0, Fir = 1, Fft = 2, Spm = 3 };

/** A Felharmonikusok végfok-modelljének élő értékei a felületnek. */
struct HarmonicsLive {
    float in = -1.0f;      // a bemenő csúcs a névleges kivezérléshez képest; -1: nem fut
    float shift = 0.0f;    // az ellenütemű munkapont eltolódása, V
};

/** A Kompresszor élő értékei a felületnek (dB). */
struct CompressorLive {
    int32_t bands = 0;                                  // 0: nem fut
    float in = -120.0f, out = -120.0f, ref = -23.0f;    // be- és kimenő szint, a felvétel átlaga
    float gain[kCompMaxBands] = {};                     // a sávok pillanatnyi erősítése
    float level[kCompMaxBands] = { -120.0f, -120.0f, -120.0f, -120.0f };
};

struct EqBandPod {
    int32_t type = 1;        // EqBandType
    int32_t mode = 0;        // EqFilterMode
    int32_t slope = 0;       // 0..3 = x1..x4
    float freq = 1000.0f;    // Hz (10 .. 24000)
    float gainDb = 0.0f;     // dB (-36 .. 36)
    float q = 4.36f;         // 0 .. 100
    float width = 4.0f;      // oktáv (0 .. 12): sávszélesség a sáváteresztő/létra típusoknál
    int32_t reserved = 0;
};

/** A teljes DSP beállítás egyetlen másolható pillanatképe. */
struct ParamData {
    float preampDb = 0.0f;       // az EQ bemeneti erősítése (EasyEffects: Equalizer "inputGain")
    uint32_t flags = 0;          // ParamFlags
    int32_t crossfeedPreset = 0; // csak a felületnek: 0 = Bauer bs2b, 1 = Jan Meier, 2 = közeltéri stúdió, 3 = egyedi
    uint32_t numBands = 0;
    EqBandPod bands[kMaxEqBands];

    // --- Equalizer (LSP para_equalizer) ---
    int32_t eqMode = 0;          // EqMode
    int32_t eqDecramp = 0;       // 0 = Off, 1 = x2, 2 = x3, 3 = x4 (44,1 kHz-hez viszonyítva; az x6 / x8 megszűnt).
                                 // Off: pontosan az AutoEq / Equalizer APO görbéje (T06 jelentés)

    // --- Crossfeed (libbs2b) ---
    float crossfeedFcut = 700.0f;  // Hz (300 .. 2000)
    float crossfeedFeedDb = 4.5f;  // dB (1 .. 15)

    // --- Limiter (LSP limiter_stereo) ---
    int32_t limMode = 0;           // 0..11: Herm/Exp/Line × Thin/Wide/Tail/Duck
    int32_t limOversampling = 22;  // 0..22: None, Half x2/16 bit ... Full x8/24 bit, True Peak/16 bit, True Peak/24 bit
    int32_t limDither = 0;         // 0..8: None, 7, 8, 11, 12, 15, 16, 23, 24 bit
    float limThresholdDb = -1.0f;  // -48 .. 0
    float limLookaheadMs = 5.0f;   // 0,1 .. 20
    float limAttackMs = 5.0f;      // 0,25 .. 20
    float limReleaseMs = 5.0f;     // 0,25 .. 20
    int32_t limGainBoost = 0;
    float limStereoLink = 100.0f;  // %
    int32_t limAlr = 0;
    float limAlrAttackMs = 5.0f;   // 0,1 .. 200
    float limAlrReleaseMs = 50.0f; // 10 .. 1000
    float limAlrKneeDb = 0.0f;     // -12 .. 12
    float limAlrKneeSmoothDb = -5.0f; // -48 .. 0
    float limInputGainDb = 0.0f;
    float limOutputGainDb = 0.0f;

    // --- Bass Enhancer (Calf) ---
    float bassAmountDb = 0.0f;     // -100 .. 36 (lineáris "amount" port dB-ben)
    float bassHarmonics = 8.5f;    // 0,1 .. 10 ("drive")
    float bassScopeHz = 100.0f;    // 10 .. 250 ("freq")
    float bassFloorHz = 20.0f;     // 10 .. 120
    float bassBlend = 0.0f;        // -10 .. 10
    int32_t bassFloorActive = 0;
    int32_t bassListen = 0;
    float bassInputGainDb = 0.0f;
    float bassOutputGainDb = 0.0f;

    // --- Convolver (zita-convolver) ---
    int32_t convIrWidth = 100;     // % (0 .. 200)
    int32_t convAutogain = 1;
    float convDryDb = -100.0f;     // -100 (= ki) .. 20
    float convWetDb = 0.0f;        // -100 (= ki) .. 20
    float convInputGainDb = 0.0f;
    float convOutputGainDb = 0.0f;

    // --- Magic Touch (az Aqulify saját modulja, aqulify-mobile/docs/plans/magic-touch.md) ---
    float magicAmount = 50.0f;     // % (0 .. 200): az intenzitás (100 % fölött „Bátor” tartomány)
    int32_t magicCompare = 0;      // A/B: 1 = az eredeti (feldolgozatlan) jel szól, hangerőre kiegyenlítve
    int32_t magicCharacter = 0;    // Karakter: 0 Természetes, 1 Meleg, 2 Fényes, 3 Tágas
    int32_t magicContent = 0;      // Tartalom: 0 Automatikus, 1 Zene, 2 Beszéd, 3 Archív felvétel

    // --- Mono és mélyvágás (mono_bass.hpp, a v7-ben került a végére) ---
    int32_t subsonicHz = 0;        // 0 = ki, 10..60 Hz (1 Hz-es lépés): 24 dB/oktáves (4. rendű Butterworth) felüláteresztő
                                   // a teljes jelen; a 2026-12-21 (S2) előtti 10/15/…/35 érték változatlanul érvényes
    float monoAmount = 0.0f;       // % (0 .. 100): az oldalsó jel monoFreqHz alatti részének mono-keverése (0 = ki)

    // --- A/B összehasonlítás (ab_compare.hpp): az eredeti jel szól, a feldolgozottal azonos hangerőn (0 / 1) ---
    int32_t eqCompare = 0;
    int32_t convCompare = 0;

    // --- Autogain (autogain.hpp, a v10-ben került a végére) ---
    float agcTargetLufs = -18.0f;  // -30 .. -6: a rövid távú hangosság célszintje (LUFS)
    float agcMaxGainDb = 6.0f;     // 0,5 .. 12: a legnagyobb erősítés és csillapítás (dB)

    // --- A mono-keverés határfrekvenciája, A/B a Bass Enhancerhez és a Monóhoz (a v11-ben kerültek a végére) ---
    float monoFreqHz = 100.0f;     // 40 .. 250 Hz: a mono-keverés felső határa (a v10-ig fix 100 Hz)
    int32_t bassCompare = 0;
    int32_t monoCompare = 0;

    // --- Kimeneti fokozat (a v12-ben kerültek a végére): [0] bal, [1] jobb csatorna ---
    float chDelayMs[2] = { 0.0f, 0.0f };   // 0 .. 20 ms: a hangszórók távolságának kiegyenlítése (1 ms ≈ 34,3 cm)
    float chGainDb[2] = { 0.0f, 0.0f };    // -24 .. +6 dB
    int32_t chInvert[2] = { 0, 0 };        // polaritásfordítás csatornánként
    int32_t ditherMode = 0;                // 0 = ki, 1 = TPDF, 2 = zajformált (TPDF + hibavisszacsatolás)
    int32_t ditherBits = 24;               // 16 vagy 24: a hangkártya bitmélysége

    // --- Loudness (LSP loud_comp, a v13-ban került a végére) ---
    float loudVolumeDb = 0.0f;             // -83.0 .. 7.0 dB: hangerőszint (EasyEffects "volume")
    float loudInputDb = 0.0f;              // -36.0 .. 36.0 dB: bemeneti erősítés (EasyEffects "input-gain")
    float loudOutputDb = 0.0f;             // -36.0 .. 36.0 dB: kimeneti erősítés (EasyEffects "output-gain")
    int32_t loudStd = 1;                   // 0..4: görbeszabvány (0 = Flat, 1 = ISO 226:2003 [alapérték], 2 = Fletcher-Munson, 3 = Robinson-Dadson, 4 = ISO 226:2023)
    int32_t loudMode = 5;                  // 0..7: üzemmód (0 = IIR [Zero Latency], 1 = FFT 256, 2 = FFT 512, 3 = FFT 1024, 4 = FFT 2048, 5 = FFT 4096 [alapérték], 6 = FFT 8192, 7 = FFT 16384)
    int32_t loudHclip = 0;                 // 0..1: hard-clipping védelem (0 = ki, 1 = be)
    float loudHclipRangeDb = 6.0f;         // 0.0 .. 24.0 dB: clipping térköz (EasyEffects "clipping-range", alapérték: 6 dB)
    int32_t loudCompare = 0;               // 0..1: A/B összehasonlítás (1 = az eredeti jel szól, a loudness késleltetésével kiegyenlítve)
    int32_t loudApprox = 2;                // 0..4: IIR közelítési fokozat (0 = Fastest [16], 1 = Low [24], 2 = Normal [32, alapérték], 3 = High [48], 4 = Best [64 szűrő])

    // --- Stereo Tools (Calf Stereo Tools, a v14-ben került a végére) ---
    float stInputGainDb = 0.0f;            // -36.0 .. 36.0 dB (EasyEffects "input-gain", alap: 0.0 dB)
    float stOutputGainDb = 0.0f;           // -36.0 .. 36.0 dB (EasyEffects "output-gain", alap: 0.0 dB)
    float stBalanceIn = 0.0f;              // -1.0 .. 1.0 (EasyEffects / Calf "balance-in", alap: 0.0)
    float stBalanceOut = 0.0f;             // -1.0 .. 1.0 (EasyEffects / Calf "balance-out", alap: 0.0)
    int32_t stSoftclip = 0;                // 0..1 (EasyEffects / Calf "softclip", alap: 0)
    int32_t stMutel = 0;                   // 0..1 (EasyEffects / Calf "mutel", alap: 0)
    int32_t stMuter = 0;                   // 0..1 (EasyEffects / Calf "muter", alap: 0)
    int32_t stPhasel = 0;                  // 0..1 (EasyEffects / Calf "phasel", alap: 0)
    int32_t stPhaser = 0;                  // 0..1 (EasyEffects / Calf "phaser", alap: 0)
    int32_t stMode = 0;                    // 0..6 (EasyEffects / Calf "mode", 0 = "LR > LR", alap: 0)
    float stSlevDb = 0.0f;                 // -36.0 .. 36.0 dB (EasyEffects "slev", alap: 0.0 dB)
    float stSbal = 0.0f;                   // -1.0 .. 1.0 (EasyEffects / Calf "sbal", alap: 0.0)
    float stMlevDb = 0.0f;                 // -36.0 .. 36.0 dB (EasyEffects "mlev", alap: 0.0 dB)
    float stMpan = 0.0f;                   // -1.0 .. 1.0 (EasyEffects / Calf "mpan", alap: 0.0)
    float stStereoBase = 0.0f;             // -1.0 .. 1.0 (EasyEffects / Calf "stereo-base", alap: 0.0)
    float stDelayMs = 0.0f;                // -20.0 .. 20.0 ms (EasyEffects / Calf "delay", alap: 0.0 ms)
    float stScLevel = 1.0f;                // 1.0 .. 100.0 (EasyEffects / Calf "sc-level", alap: 1.0)
    float stStereoPhase = 0.0f;            // 0.0 .. 360.0 deg (EasyEffects / Calf "stereo-phase", alap: 0.0 deg)
    float stDryDb = -100.0f;               // -100.0 .. 20.0 dB (EasyEffects "dry", alap: -100.0 dB)
    float stWetDb = 0.0f;                  // -100.0 .. 20.0 dB (EasyEffects "wet", alap: 0.0 dB)
    int32_t stCompare = 0;                 // 0..1: A/B összehasonlítás (1 = az eredeti jel szól kiegyenlítve)

    // --- Külön bal / jobb EQ (a v15-ben került a végére) ---
    int32_t eqSplit = 0;                   // 0 = mindkét csatorna azonos (a bands mező), 1 = külön bal / jobb csatorna
    uint32_t numBandsR = 0;                // a jobb csatorna sávjainak száma (ha eqSplit != 0)
    EqBandPod bandsR[kMaxEqBands];         // a jobb csatorna sávjai (ha eqSplit != 0)

    // --- Mono és Mélyvágás szűrőmódja (a v16-ban kerültek a végére; mono_bass.hpp) ---
    int32_t monoMode = 0;                  // a mono-keverés: 0 = IIR (minimumfázis), 1 = FIR (lineáris fázis); 2 (FFT) fenntartva
    int32_t subsonicMode = 0;              // a mélyvágás: 0 = IIR, 1 = FIR (lineáris fázis)

    // --- Hangminőség (a v17-ben kerültek a végére; live_quality.hpp) ---
    int32_t liveCapMs = kLiveCapDefaultMs; // az élő út (rendszerhang, zónák) késési korlátja ms-ban; 0 = nincs korlát.
                                           // Az élő láncok a korlát fölötti modulmódokat lefelé léptetik (a mentett
                                           // beállítás nem változik); a lejátszó saját lánca a teljes beállítással fut.
    int32_t playerEqRank = 0;              // a lejátszó saját láncának EQ-alaprangja 48 kHz-en (12..16; 0 = automatikus).
                                           // NINCS MEGVALÓSÍTVA a láncban: az M2 lépés használja.
    int32_t qualityTier = 0;               // a legutóbb alkalmazott fokozat (0 nincs, 1 Kis gépigény, 2 Kiegyensúlyozott,
                                           // 3 Legjobb minőség); a lánc nem olvassa, a rendszerhang-híd
                                           // szűrőválasztása igen (liveq::liveUsesFastFilter)

    // --- Közös fázissimítás (a v18-ban kerültek a végére; phase_smooth.hpp) ---
    // Legfeljebb 4 másodrendű mindentáteresztő (all-pass) szakasz, a bal és a jobb csatornán azonos értékkel. A
    // felhasználó állítja be kézzel; a program értéket nem számol és nem javasol (terv S10, 6.1). Bekapcsolva is csak
    // psCount > 0 mellett hat (kFlagPhaseSmooth).
    int32_t psCount = 0;                                        // 0 .. kPhaseSmoothMaxSections
    float psF0Hz[kPhaseSmoothMaxSections] = { kPhaseSmoothDefaultHz, kPhaseSmoothDefaultHz, kPhaseSmoothDefaultHz,
                                              kPhaseSmoothDefaultHz };   // 30 .. 300 Hz
    float psQ[kPhaseSmoothMaxSections] = { kPhaseSmoothDefaultQ, kPhaseSmoothDefaultQ, kPhaseSmoothDefaultQ,
                                           kPhaseSmoothDefaultQ };       // 0,3 .. 3

    // --- Felharmonikusok (a v19-ben kerültek a végére; harmonics.hpp) ---
    int32_t harmMode = 0;                  // 0 = Hangulatok (sávos), 1 = számított végfok-modell
    float harmAmount = 100.0f;             // 0 .. 100 %: „Mennyi legyen?”, a sávok mértékét arányosan állítja
    int32_t harmBands = 4;                 // 3 .. 5 sáv
    float harmXoverHz[kHarmMaxBands - 1] = { 150.0f, 1000.0f, 5000.0f, 10000.0f };   // az első harmBands - 1 él
    int32_t harmBandOn = 0x1F;             // sávonként egy bit
    float harmPct[kHarmMaxBands][4] = { { 3, 0, 0, 0 }, { 8, 0, 1.5f, 0 }, { 5, 0, 0, 0 }, { 2, 0, 0, 0 }, { 2, 0, 0, 0 } };
                                           // sávonként a 2., 3., 4., 5. felharmonikus %-ban (alap: „Finom melegség”)
    int32_t harmDynamics = 1;              // 0 = Egyenletes, 1 = Hangerővel erősödő
    int32_t harmMatch = 1;                 // állandó hangerő-kiegyenlítés
    int32_t harmSolo = 0;                  // 0 = nincs, 1 .. 5: csak ennek a sávnak a kísérőhangjai szólnak (nem marad meg)
    int32_t harmCompare = 0;               // A/B: 1 = az eredeti jel szól, kiegyenlítve (nem marad meg)
    int32_t harmTubeTopology = 0;          // 0 = egyvégű, 1 = ellenütemű
    float harmTubeDrive = 40.0f;           // 0 .. 100 %: kivezérlés; egyvégűnél 66,7, ellenüteműnél 59 %-ig valósághű
    int32_t harmTubeMismatch = 1;          // 0 / 1 / 2 = 0 / 5 / 10 % csőpár-eltérés (csak ellenüteműnél)
    int32_t harmTubeLoad = 0;              // a hangszóró visszahatása: 0 = ki, 1 .. 3 = 0,6 / 1,5 / 2,5 ohm

    // --- Kompresszor (szintén a v19-ben; compressor.hpp). Alap: az „Esti film” (dynamics.hpp, makePreset) ---
    float compAmount = 65.0f;              // 0 .. 100 %: „Mennyire legyen egyenletes?”
    int32_t compBands = 1;                 // 1, 3 vagy 4 sáv
    float compXoverHz[kCompMaxBands - 1] = { 160.0f, 2500.0f, 6000.0f };   // az első compBands - 1 él
    int32_t compBandOn = 0xF;              // sávonként egy bit
    float compBandAmount[kCompMaxBands] = { 100.0f, 100.0f, 100.0f, 100.0f };   // sávonkénti mérték, 0 .. 100 %
    float compAttackMs = 12.0f;            // 1 .. 200
    float compReleaseMs = 350.0f;          // 50 .. 3000
    float compMaxUpDb = 12.0f;             // 0 .. 24
    float compMaxDownDb = 22.0f;           // 0 .. 36
    float compNoiseFloorDb = 45.0f;        // 20 .. 80: a felvétel átlaga alatt ennyivel már nem emel
    float compSidechainHz = 0.0f;          // az oldallánc felüláteresztője: 0 = nincs, 20 .. 500 Hz
    int32_t compMatch = 1;                 // A/B-nél az eredeti a feldolgozott lassú (30 s-os) átlagos hangerején szól
    int32_t compCompare = 0;               // A/B: 1 = az eredeti jel szól (nem marad meg)

    bool has(uint32_t f) const { return (flags & f) != 0; }
    void set(uint32_t f, bool on) { flags = on ? (flags | f) : (flags & ~f); }
};

/** A betöltés jelzése a láncnak: a számláló a következő értékére lép (sosem 0-ra). */
inline void markProfileLoad(ParamData& p) {
    const uint32_t next = ((p.flags & kProfileLoadMask) >> kProfileLoadShift) % 7u + 1u;
    p.flags = (p.flags & ~kProfileLoadMask) | (next << kProfileLoadShift);
}

static_assert(std::atomic<uint32_t>::is_always_lock_free, "lock-free atomics kellenek");

/**
 * Egyíró / többolvasó seqlock. Az író (GUI híd) sosem várakozik sokáig,
 * az olvasó (audio szál) sosem blokkol: ha éppen írás zajlik, a régi beállítással megy tovább.
 */
struct ParamBlock {
    std::atomic<uint32_t> seq{0};
    ParamData data;

    void write(const ParamData& d) {
        const uint32_t s = seq.load(std::memory_order_relaxed);
        seq.store(s + 1, std::memory_order_relaxed); // páratlan: írás folyamatban
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(static_cast<void*>(&data), &d, sizeof(ParamData));
        std::atomic_thread_fence(std::memory_order_release);
        seq.store(s + 2, std::memory_order_release); // páros: kész
    }

    /** @return true, ha konzisztens pillanatképet sikerült olvasni */
    bool tryRead(ParamData& out, uint32_t& outSeq) const {
        const uint32_t s1 = seq.load(std::memory_order_acquire);
        if (s1 & 1u) return false;
        std::memcpy(&out, static_cast<const void*>(&data), sizeof(ParamData));
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = seq.load(std::memory_order_relaxed);
        if (s1 != s2) return false;
        outSeq = s1;
        return true;
    }

    uint32_t currentSeq() const { return seq.load(std::memory_order_acquire); }
};

/** Átlátszó (bit-pontosan érintetlen) alapállapot: minden modul kikapcsolva. */
inline ParamData transparentParams() {
    ParamData d{};
    d.preampDb = 0.0f;
    d.flags = 0;
    d.numBands = 0;
    d.eqSplit = 0;
    d.numBandsR = 0;
    return d;
}

/** Értékhatárok (EasyEffects beállítási tartományai); a hídból és a fájlból érkező adatra is. */
inline void sanitizeParams(ParamData& d) {
    auto cl = [](float& v, float lo, float hi, float def) { v = (v == v) ? std::clamp(v, lo, hi) : def; };
    auto ci = [](int32_t& v, int32_t lo, int32_t hi) { v = std::clamp(v, lo, hi); };
    cl(d.preampDb, -36.0f, 36.0f, 0.0f);
    if (d.numBands > kMaxEqBands) d.numBands = kMaxEqBands;
    for (uint32_t i = 0; i < kMaxEqBands; ++i) {
        EqBandPod& b = d.bands[i];
        ci(b.type, 0, kEqBandTypeCount - 1);
        ci(b.mode, 0, kEqFilterModeCount - 1);
        ci(b.slope, 0, 3);
        cl(b.freq, 10.0f, 24000.0f, 1000.0f);
        cl(b.gainDb, -36.0f, 36.0f, 0.0f);
        cl(b.q, 0.0f, 100.0f, 4.36f);
        cl(b.width, 0.0f, 12.0f, 4.0f);
    }
    ci(d.eqSplit, 0, 1);
    if (d.numBandsR > kMaxEqBands) d.numBandsR = kMaxEqBands;
    for (uint32_t i = 0; i < kMaxEqBands; ++i) {
        EqBandPod& b = d.bandsR[i];
        ci(b.type, 0, kEqBandTypeCount - 1);
        ci(b.mode, 0, kEqFilterModeCount - 1);
        ci(b.slope, 0, 3);
        cl(b.freq, 10.0f, 24000.0f, 1000.0f);
        cl(b.gainDb, -36.0f, 36.0f, 0.0f);
        cl(b.q, 0.0f, 100.0f, 4.36f);
        cl(b.width, 0.0f, 12.0f, 4.0f);
    }
    ci(d.eqMode, 0, 3);
    ci(d.eqDecramp, 0, 3);   // az x6 / x8 megszűnt (a mély, keskeny sávokat rontotta, T06): a mentett 4 / 5 -> x4
    ci(d.crossfeedPreset, 0, 3);
    cl(d.crossfeedFcut, 300.0f, 2000.0f, 700.0f);
    cl(d.crossfeedFeedDb, 1.0f, 15.0f, 4.5f);
    ci(d.limMode, 0, 11);
    ci(d.limOversampling, 0, 22);
    ci(d.limDither, 0, 8);
    cl(d.limThresholdDb, -48.0f, 0.0f, -1.0f);
    cl(d.limLookaheadMs, 0.1f, 20.0f, 5.0f);
    cl(d.limAttackMs, 0.25f, 20.0f, 5.0f);
    cl(d.limReleaseMs, 0.25f, 20.0f, 5.0f);
    cl(d.limStereoLink, 0.0f, 100.0f, 100.0f);
    cl(d.limAlrAttackMs, 0.1f, 200.0f, 5.0f);
    cl(d.limAlrReleaseMs, 10.0f, 1000.0f, 50.0f);
    cl(d.limAlrKneeDb, -12.0f, 12.0f, 0.0f);
    cl(d.limAlrKneeSmoothDb, -48.0f, 0.0f, -5.0f);
    cl(d.limInputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.limOutputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.bassAmountDb, -100.0f, 36.0f, 0.0f);
    cl(d.bassHarmonics, 0.1f, 10.0f, 8.5f);
    cl(d.bassScopeHz, 10.0f, 250.0f, 100.0f);
    cl(d.bassFloorHz, 10.0f, 120.0f, 20.0f);
    cl(d.bassBlend, -10.0f, 10.0f, 0.0f);
    cl(d.bassInputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.bassOutputGainDb, -36.0f, 36.0f, 0.0f);
    ci(d.convIrWidth, 0, 200);
    cl(d.convDryDb, -100.0f, 20.0f, -100.0f);
    cl(d.convWetDb, -100.0f, 20.0f, 0.0f);
    cl(d.convInputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.convOutputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.magicAmount, 0.0f, 200.0f, 50.0f);
    ci(d.magicCompare, 0, 1);
    ci(d.magicCharacter, 0, 3);
    ci(d.magicContent, 0, 3);
    // Csak a 0 (és a 0 alatti) érték kapcsolja ki a vágást; a tartományon kívüli érték a szélre áll (S2, a tulajdonos
    // döntése: a védőszűrő ne tűnjön el egy túlfutó értéktől). A kerekítést a híd végzi.
    if (d.subsonicHz <= 0) d.subsonicHz = 0;
    else d.subsonicHz = std::clamp(d.subsonicHz, kSubsonicMinHz, kSubsonicMaxHz);
    cl(d.monoAmount, 0.0f, 100.0f, 0.0f);
    ci(d.eqCompare, 0, 1);
    ci(d.convCompare, 0, 1);
    cl(d.agcTargetLufs, -30.0f, -6.0f, -18.0f);
    cl(d.agcMaxGainDb, 0.5f, 12.0f, 6.0f);
    cl(d.monoFreqHz, 40.0f, 250.0f, 100.0f);
    ci(d.bassCompare, 0, 1);
    ci(d.monoCompare, 0, 1);
    for (int c = 0; c < 2; ++c) {
        cl(d.chDelayMs[c], 0.0f, 50.0f, 0.0f);
        cl(d.chGainDb[c], -24.0f, 6.0f, 0.0f);
        ci(d.chInvert[c], 0, 1);
    }
    ci(d.ditherMode, 0, 2);
    d.ditherBits = d.ditherBits == 16 ? 16 : 24;
    cl(d.loudVolumeDb, -83.0f, 7.0f, 0.0f);
    cl(d.loudInputDb, -36.0f, 36.0f, 0.0f);
    cl(d.loudOutputDb, -36.0f, 36.0f, 0.0f);
    ci(d.loudStd, 0, 4);
    ci(d.loudMode, 0, 7);
    ci(d.loudHclip, 0, 1);
    cl(d.loudHclipRangeDb, 0.0f, 24.0f, 6.0f);
    ci(d.loudCompare, 0, 1);
    ci(d.loudApprox, 0, 4);
    cl(d.stInputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.stOutputGainDb, -36.0f, 36.0f, 0.0f);
    cl(d.stBalanceIn, -1.0f, 1.0f, 0.0f);
    cl(d.stBalanceOut, -1.0f, 1.0f, 0.0f);
    ci(d.stSoftclip, 0, 1);
    ci(d.stMutel, 0, 1);
    ci(d.stMuter, 0, 1);
    ci(d.stPhasel, 0, 1);
    ci(d.stPhaser, 0, 1);
    ci(d.stMode, 0, 6);
    cl(d.stSlevDb, -36.0f, 36.0f, 0.0f);
    cl(d.stSbal, -1.0f, 1.0f, 0.0f);
    cl(d.stMlevDb, -36.0f, 36.0f, 0.0f);
    cl(d.stMpan, -1.0f, 1.0f, 0.0f);
    cl(d.stStereoBase, -1.0f, 1.0f, 0.0f);
    cl(d.stDelayMs, -20.0f, 20.0f, 0.0f);
    cl(d.stScLevel, 1.0f, 100.0f, 1.0f);
    cl(d.stStereoPhase, 0.0f, 360.0f, 0.0f);
    cl(d.stDryDb, -100.0f, 20.0f, -100.0f);
    cl(d.stWetDb, -100.0f, 20.0f, 0.0f);
    ci(d.stCompare, 0, 1);
    ci(d.monoMode, 0, 1);       // a 2 (FFT) nincs megvalósítva: a hozzá legközelebbi (azonos hangú) FIR fut
    ci(d.subsonicMode, 0, 1);
    // Élő úti korlát: 0 = nincs; 1–9 ms (pl. a kiadatlan v17-es „Legjobb minőség” jelző 1-ese) és negatív -> alap
    if (d.liveCapMs < 0 || (d.liveCapMs > 0 && d.liveCapMs < 10)) d.liveCapMs = kLiveCapDefaultMs;
    if (d.liveCapMs > kLiveCapMaxMs) d.liveCapMs = kLiveCapMaxMs;
    // A lejátszó EQ-alaprangja: 0 = automatikus, különben 12..16 (a 16 fölötti rang késése 96 kHz fölött nem egyezett a
    // jelentettel, terv 2.3)
    if (d.playerEqRank <= 0) d.playerEqRank = 0;
    else ci(d.playerEqRank, 12, 16);
    ci(d.qualityTier, 0, 3);
    // Közös fázissimítás: 30–300 Hz, Q 0,3–3; nem véges értéknél az alapérték
    ci(d.psCount, 0, kPhaseSmoothMaxSections);
    for (int32_t k = 0; k < kPhaseSmoothMaxSections; ++k) {
        d.psF0Hz[k] = std::isfinite(d.psF0Hz[k]) ? std::clamp(d.psF0Hz[k], kPhaseSmoothMinHz, kPhaseSmoothMaxHz)
                                                 : kPhaseSmoothDefaultHz;
        d.psQ[k] = std::isfinite(d.psQ[k]) ? std::clamp(d.psQ[k], kPhaseSmoothMinQ, kPhaseSmoothMaxQ) : kPhaseSmoothDefaultQ;
    }
    // Felharmonikusok: a sávhatárok növekvő sorrendben, legalább 1,25-szoros távolsággal, 40 Hz és 14 kHz között
    ci(d.harmMode, 0, 1);
    cl(d.harmAmount, 0.0f, 100.0f, 100.0f);
    ci(d.harmBands, 3, kHarmMaxBands);
    d.harmBandOn &= (1 << kHarmMaxBands) - 1;
    static constexpr float kXoverDef[kHarmMaxBands - 1] = { 150.0f, 1000.0f, 5000.0f, 10000.0f };
    for (int32_t i = 0; i < kHarmMaxBands - 1; ++i) {
        cl(d.harmXoverHz[i], 40.0f, 14000.0f, kXoverDef[i]);
        if (i > 0) d.harmXoverHz[i] = std::max(d.harmXoverHz[i], 1.25f * d.harmXoverHz[i - 1]);
    }
    float top = 14000.0f;
    for (int32_t i = kHarmMaxBands - 2; i >= 0; --i, top /= 1.25f) d.harmXoverHz[i] = std::min(d.harmXoverHz[i], top);
    for (auto& band : d.harmPct)
        for (int k = 0; k < 4; ++k) cl(band[k], 0.0f, kHarmMaxPct[k], 0.0f);
    ci(d.harmDynamics, 0, 1);
    ci(d.harmMatch, 0, 1);
    if (d.harmSolo < 0 || d.harmSolo > d.harmBands) d.harmSolo = 0;
    ci(d.harmCompare, 0, 1);
    ci(d.harmTubeTopology, 0, 1);
    cl(d.harmTubeDrive, 0.0f, 100.0f, 40.0f);
    ci(d.harmTubeMismatch, 0, 2);
    ci(d.harmTubeLoad, 0, 3);
    // Kompresszor: a tartományok a dynamics.hpp sanitizeParams szerint
    cl(d.compAmount, 0.0f, 100.0f, 65.0f);
    d.compBands = d.compBands <= 1 ? 1 : d.compBands <= 3 ? 3 : kCompMaxBands;
    static constexpr float kCompXoverDef[kCompMaxBands - 1] = { 160.0f, 2500.0f, 6000.0f };
    for (int32_t i = 0; i < kCompMaxBands - 1; ++i) {
        cl(d.compXoverHz[i], 40.0f, 14000.0f, kCompXoverDef[i]);
        if (i > 0) d.compXoverHz[i] = std::max(d.compXoverHz[i], 1.25f * d.compXoverHz[i - 1]);
    }
    top = 14000.0f;
    for (int32_t i = kCompMaxBands - 2; i >= 0; --i, top /= 1.25f) d.compXoverHz[i] = std::min(d.compXoverHz[i], top);
    d.compBandOn &= (1 << kCompMaxBands) - 1;
    for (float& v : d.compBandAmount) cl(v, 0.0f, 100.0f, 100.0f);
    cl(d.compAttackMs, 1.0f, 200.0f, 12.0f);
    cl(d.compReleaseMs, 50.0f, 3000.0f, 350.0f);
    cl(d.compMaxUpDb, 0.0f, 24.0f, 12.0f);
    cl(d.compMaxDownDb, 0.0f, 36.0f, 22.0f);
    cl(d.compNoiseFloorDb, 20.0f, 80.0f, 45.0f);
    cl(d.compSidechainHz, 0.0f, 500.0f, 0.0f);
    if (d.compSidechainHz > 0.0f && d.compSidechainHz < 20.0f) d.compSidechainHz = d.compSidechainHz < 10.0f ? 0.0f : 20.0f;
    ci(d.compMatch, 0, 1);
    ci(d.compCompare, 0, 1);
}

/** A params.bin v4 mérete: a Magic Touch mezői előtti rész (v5-ben ezek a végére kerültek). */
constexpr size_t kParamSizeV4 = offsetof(ParamData, magicAmount);
/** A params.bin v5 mérete: a Karakter és a Tartalom választó előtti rész (v6-ban ezek a végére kerültek). */
constexpr size_t kParamSizeV5 = offsetof(ParamData, magicCharacter);
/** A params.bin v6 mérete: a mélyvágás (v7-ben) mezője előtti rész. */
constexpr size_t kParamSizeV6 = offsetof(ParamData, subsonicHz);
/** A params.bin v7 mérete: a mono-keverés (v8-ban) mezője előtti rész. */
constexpr size_t kParamSizeV7 = offsetof(ParamData, monoAmount);
/** A params.bin v8 mérete: az A/B összehasonlítás (v9-ben) mezői előtti rész. */
constexpr size_t kParamSizeV8 = offsetof(ParamData, eqCompare);
/** A params.bin v9 mérete: az Autogain mezői (v10-ben) előtti rész. */
constexpr size_t kParamSizeV9 = offsetof(ParamData, agcTargetLufs);
/** A params.bin v10 mérete: a mono határfrekvencia és a Bass / Mono A/B (v11-ben) előtti rész. */
constexpr size_t kParamSizeV10 = offsetof(ParamData, monoFreqHz);
/** A params.bin v11 mérete: a kimeneti fokozat (v12-ben) mezői előtti rész. */
constexpr size_t kParamSizeV11 = offsetof(ParamData, chDelayMs);
/** A params.bin v12 mérete: a Loudness mezői (v13-ban) előtti rész. */
constexpr size_t kParamSizeV12 = offsetof(ParamData, loudVolumeDb);
/** A params.bin v13 mérete: a Stereo Tools mezői (v14-ben) előtti rész. */
constexpr size_t kParamSizeV13 = offsetof(ParamData, stInputGainDb);
constexpr size_t kParamSizeV14 = offsetof(ParamData, eqSplit);
/** A params.bin v15 mérete: a Mono és a Mélyvágás szűrőmódja (v16-ban) előtti rész. */
constexpr size_t kParamSizeV15 = offsetof(ParamData, monoMode);
/** A params.bin v16 mérete: a hangminőség mezői (v17-ben) előtti rész. */
constexpr size_t kParamSizeV16 = offsetof(ParamData, liveCapMs);
/**
 * A kiadatlan (2026-12-08-i, 8544919) v17 mérete: a v16 + egyetlen int32 („Legjobb minőség” jelző). A v17 ezt
 * helyben átdolgozta (terv-hangminoseg-ablak 4.3, K1-A); az ilyen fejlesztői fájl v16-ként töltődik be.
 */
constexpr size_t kParamSizeV17Pre = kParamSizeV16 + sizeof(int32_t);
/** A params.bin v17 mérete: a közös fázissimítás mezői (v18-ban) előtti rész. */
constexpr size_t kParamSizeV17 = offsetof(ParamData, psCount);
static_assert(kParamSizeV17 == kParamSizeV16 + 3 * sizeof(int32_t), "a v17 a három hangminőség-mezővel bővült");
/** A params.bin v18 mérete: a Felharmonikusok mezői (v19-ben) előtti rész. */
constexpr size_t kParamSizeV18 = offsetof(ParamData, harmMode);
static_assert(kParamSizeV18 == kParamSizeV17 + sizeof(int32_t) + 2 * kPhaseSmoothMaxSections * sizeof(float),
              "a v18 a közös fázissimítás mezőivel bővült");
static_assert(sizeof(ParamData) == kParamSizeV18 + (36 + 18) * sizeof(int32_t), "a v19 a Felharmonikusok és a Kompresszor mezőivel bővült");

/** A mono-keverés és a mélyvágás futásidejű állapota a futó láncból (state.monoBass). known = false: nem olvasható ki. */
struct MonoRuntime {
    bool known = false;
    int32_t modeActive = 0, subModeActive = 0;   // a ténylegesen futó mód (0 IIR, 1 FIR)
    double latencyMs = 0.0, subLatencyMs = 0.0;  // IIR-ben és kikapcsolt résznél 0
};

// ------------------------------------------------------------------ régi (v2/v3) params.bin átvétele

namespace legacy {
struct EqBandPodV3 { int32_t type; float freq; float gainDb; float q; };
struct ParamDataV3 {
    float preampDb; uint32_t flags; int32_t crossfeedPreset; uint32_t numBands; EqBandPodV3 bands[kMaxEqBands];
    int32_t eqMode; float crossfeedCutoffHz; float crossfeedFeedDb; float limiterCeilingDb; float limiterReleaseMs;
    float bassCrossoverHz; float bassHarmonicsDb; int32_t bassType; float bassSubcutHz; float convGainDb;
    int32_t convPhaseMode; int32_t convMaxTaps;
    int32_t limiterOversample; float limiterLookaheadMs; float crossfeedDelayMs; int32_t eqDecramp;
};
} // namespace legacy

/** Minden modul A/B állása „Feldolgozott” (újraindítás és profilváltás után). */
inline void clearCompare(ParamData& d) {
    d.eqCompare = d.convCompare = d.bassCompare = d.monoCompare = d.loudCompare = d.stCompare = 0;
    d.magicCompare = d.harmCompare = d.compCompare = 0;
}

/**
 * Paraméterfájl tartalmának betöltése (a 12 bájtos fejléc után).
 * v19: közvetlen másolat. v18: a Felharmonikusok és a Kompresszor nélkül (alap: ki; a két bit a v18-ban nem volt használva).
 * v18-tól a fázissimítás is megmarad (a kFlagEqLinearBass bit a korábbi v18-as fájlokban 0, vagyis pontos). v17: a közös fázissimítás nélkül (alap: ki, 0 szakasz; a kFlagPhaseSmooth bit a v17-ben
 * nem volt használva, ezért 0). A kiadatlan, rövidebb v17 (kParamSizeV17Pre, „Legjobb minőség” jelzővel) v16-ként. v16: a
 * hangminőség mezői nélkül (alap: 30 ms-os élő korlát, automatikus EQ-rang, nincs fokozat). v15 és korábbi: a Mono és a Mélyvágás szűrőmódja nélkül (alap: IIR, mint addig); a mélyvágás
 * a v15-ig csak bekapcsolt Mono modullal hatott, ezért kikapcsolt Mono mellett a mentett vágás kikapcsolódik (különben
 * magától bekapcsolna). v11: a kimeneti fokozat nélkül (alap: ki). v10: a mono határfrekvencia (alap: 100 Hz, mint addig) és a Bass / Mono A/B nélkül, v9: az
 * Autogain nélkül, v8: az A/B összehasonlítás nélkül (alap: ki), v7: a mono-keverés nélkül (alap: 0 %), v6: a mélyvágás nélkül (alap: ki), v5: ugyanaz a Karakter
 * és a Tartalom nélkül, v4: a Magic Touch mezői nélkül (ezek alapértéket kapnak). v2/v3: a régi saját DSP beállításai a
 * megfelelő EasyEffects paraméterekre: a régi RBJ biquad sávok "APO (DR)" szűrőmódot kapnak (ugyanaz a hangolás), a többi
 * az alapértéket.
 */
inline bool loadParamBytes(const char* bytes, size_t len, uint32_t version, uint32_t size, ParamData& out) {
    if (size > len) return false;
    // A kiadatlan v17 (v16 + „Legjobb minőség” jelző): a jelző megszűnt, a többi bájt a v16-é
    if (version == 17 && size == kParamSizeV17Pre) {
        version = 16;
        size = static_cast<uint32_t>(kParamSizeV16);
    }
    if (version == kParamLayoutVersion || version == 18 || version == 17 || version == 16 || version == 15 || version == 14 || version == 13 || version == 12 || version == 11 || version == 10 || version == 9 || version == 8 || version == 7 || version == 6 ||
        version == 5 || version == 4) {
        const size_t want = version == kParamLayoutVersion ? sizeof(ParamData) : version == 18 ? kParamSizeV18 : version == 17 ? kParamSizeV17 : version == 16 ? kParamSizeV16 : version == 15 ? kParamSizeV15 : version == 14 ? kParamSizeV14 : version == 13 ? kParamSizeV13 : version == 12 ? kParamSizeV12
                          : version == 11 ? kParamSizeV11
                          : version == 10 ? kParamSizeV10
                          : version == 9 ? kParamSizeV9 : version == 8 ? kParamSizeV8
                          : version == 7 ? kParamSizeV7 : version == 6 ? kParamSizeV6 : version == 5 ? kParamSizeV5 : kParamSizeV4;
        if (size != want) return false;
        ParamData d{};
        std::memcpy(static_cast<void*>(&d), bytes, want);
        clearCompare(d);      // az A/B összehasonlítás nem marad bekapcsolva újraindítás után, egyik modulnál sem
        d.bassListen = 0;     // „Csak a felharmonikusok”: hallgatási segéd, a zene nem tűnhet el miatta újraindítás után
        d.harmSolo = 0;
        d.flags &= ~kProfileLoadMask;   // a számláló csak egy motorfutásra szól
        if (version < 16 && !d.has(kFlagMono)) d.subsonicHz = 0;   // v15-ig a vágás csak bekapcsolt Monóval hatott
        if (version < 18) d.flags &= ~(kFlagPhaseSmooth | kFlagEqLinearBass);   // ezek a bitek a v18 előtt nem voltak használva
        if (version < 19) d.flags &= ~(kFlagHarmonics | kFlagCompressor);   // ez a bit a v19 előtt nem volt használva
        sanitizeParams(d);
        out = d;
        return true;
    }
    if (version < 2 || version > 3) return false;
    if (size < offsetof(legacy::ParamDataV3, eqMode) + sizeof(int32_t) || size > sizeof(legacy::ParamDataV3)) return false;
    legacy::ParamDataV3 o{};
    o.crossfeedCutoffHz = 700.0f; o.crossfeedFeedDb = 4.5f; o.limiterCeilingDb = -1.0f;
    o.limiterLookaheadMs = 5.0f; o.eqDecramp = 4;
    std::memcpy(&o, bytes, size);
    ParamData d{};
    d.preampDb = o.preampDb;
    d.flags = o.flags & (kFlagEq | kFlagCrossfeed | kFlagConvolver | kFlagLimiter | kFlagBass | kFlagInitialized);
    d.numBands = std::min(o.numBands, kMaxEqBands);
    static const int32_t typeMap[5] = { 1 /*Peaking->Bell*/, 5 /*LowShelf*/, 3 /*HighShelf*/, 4 /*LowPass*/, 2 /*HighPass*/ };
    for (uint32_t i = 0; i < d.numBands; ++i) {
        const legacy::EqBandPodV3& b = o.bands[i];
        EqBandPod& n = d.bands[i];
        n.type = typeMap[std::clamp(b.type, 0, 4)];
        n.mode = static_cast<int32_t>(EqFilterMode::ApoDr);
        n.slope = 0;
        n.freq = b.freq;
        n.gainDb = b.gainDb;
        n.q = b.q;
    }
    d.eqMode = o.eqMode == 0 ? 0 : 1;
    d.eqDecramp = o.eqDecramp >= 4 ? 3 : o.eqDecramp >= 2 ? 1 : 0;
    d.crossfeedPreset = std::clamp(o.crossfeedPreset, 0, 2);
    d.crossfeedFcut = o.crossfeedCutoffHz;
    d.crossfeedFeedDb = o.crossfeedFeedDb;
    d.limThresholdDb = o.limiterCeilingDb;
    d.limLookaheadMs = o.limiterLookaheadMs;
    sanitizeParams(d);
    out = d;
    return true;
}

} // namespace ee_analyzer
