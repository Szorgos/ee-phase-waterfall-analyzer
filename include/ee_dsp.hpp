#pragma once
/**
 * @file ee_dsp.hpp
 * @brief Az EasyEffects-szel egyező DSP modulok (src/ee_dsp_*.cpp).
 *
 * Mindegyik modul ugyanazt a könyvtárat és ugyanazt a beállítás -> DSP leképezést használja,
 * mint az EasyEffects:
 *   - Equalizer:     LSP Parametric Equalizer x32 (lsp-dsp-units dspu::Equalizer + dspu::Oversampler),
 *                    a para_equalizer plugin update_settings()/process() logikájával
 *   - Limiter:       LSP Limiter Stereo (dspu::Limiter + Oversampler + Delay + Dither), a limiter plugin logikájával
 *   - BassEnhancer:  Calf Bass Enhancer (tap_distortion + RBJ biquadok)
 *   - Crossfeed:     libbs2b
 *   - Convolver:     zita-convolver (FFTW3), IR újramintavételezés SpeexDSP-vel, EasyEffects kernel-előkészítés
 *   - Loudness:      LSP Loudness Compensator (lsp-plugins-loud-comp loud_comp), ISO 226 görbék, IIR vagy FFT mód
 *
 * A process() függvények valós idejű szálból hívhatók (nem foglalnak memóriát, nem várnak zárra).
 * A konvolver példányokat (FFTW tervek, zita szálak) kizárólag a háttérszál hozza létre és szabadítja fel.
 */
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "param_block.hpp"
#include "rt_load_stats.hpp"

namespace ee_analyzer::ee {

/** Az LSP DSP könyvtár inicializálása (CPU-specifikus SIMD függvények kiválasztása). Többször is hívható. */
void initDsp();

/** Valós idejű feldolgozási környezet (denormal -> 0, mint az LSP plugin-burkolókban). */
class DspScope {
public:
    DspScope();
    ~DspScope();
    DspScope(const DspScope&) = delete;
    DspScope& operator=(const DspScope&) = delete;
private:
    alignas(16) unsigned char ctx_[64];
};

inline float dbToGain(float db) { return db <= -100.0f ? 0.0f : static_cast<float>(std::pow(10.0, db / 20.0)); }

// ============================================================ Equalizer
class Equalizer {
public:
    Equalizer();
    ~Equalizer();
    Equalizer(const Equalizer&) = delete;
    Equalizer& operator=(const Equalizer&) = delete;

    /**
     * Nem valós idejű: előkészíti az `sr` mintavételhez tartozó FIR-rangú (firRankFor) példányt, ha az eltér a
     * futótól (foglal). Utána a setSampleRate(sr) foglalás nélkül vált rá. false: a foglalás nem sikerült.
     */
    bool prepare(uint32_t sr);
    /**
     * Mintavétel beállítása; valós idejű szálból is hívható (nem foglal, nem zárol). Ha a ráta más FIR-rangot kér,
     * és a prepare(sr) már elkészítette, mutatócserével átveszi (minden szűrőbeállítást újraküld); ha nincs kész,
     * a régi rang marad. A lecserélt példányt a következő prepare() vagy a destruktor szabadítja fel.
     * A beállítások az utána következő update()-tel lépnek életbe az új rátán.
     */
    void setSampleRate(uint32_t sr);
    /** A futó FIR/FFT/SPM kernel rangja (2^rang minta). */
    size_t firRank() const;
    /**
     * A mintavételhez tartozó rang: < 88,2 kHz: 12, < 176,4 kHz: 13, < 352,8 kHz: 14, fölötte 15. Így a kernel
     * frekvenciafelbontása (Hz) és a késleltetés (ms) minden rátán a 44,1/48 kHz-es (decramp nem számít bele).
     */
    static uint32_t firRankFor(uint32_t sampleRate);

    /**
     * A rang felső határa. Mérve (WSL, x86 AVX-512, 2026-12-09, a hangminoseg-m2 jelentésében): az LSP csomagolt FFT-je
     * (az SPM mód ezt használja) 17-es rangtól hibás eredményt ad (oda-vissza eltérés ±1-es bemeneten 3,5 a 16-os rang
     * 6·10⁻⁵-je helyett), a gyors konvolúció (FIR / FFT mód) 18-as rangon csupa nullát. Az ok: az LSP SIMD FFT-táblái
     * eddig a rangig érnek. Ezért 16 fölé semmilyen rátán nem megyünk.
     */
    static constexpr uint32_t kMaxRank = 16;
    /**
     * A rang alaprangból. base <= 0: automatikus (firRankFor). Különben a 48 kHz-es alaprang (12..16) a rátával
     * ugyanúgy nő, mint a firRankFor-é (88,2 kHz-től +1, 176,4 kHz-től +2, 352,8 kHz-től +3), de legfeljebb kMaxRank.
     */
    static uint32_t rankFor(uint32_t sampleRate, int32_t base);
    /**
     * Az alaprang (ParamData::playerEqRank; 0 = automatikus). Csak a lejátszó saját lánca állítja; az élő láncok
     * automatikus rangon maradnak. Bármely szálról; a prepare() és a setSampleRate() ebből számol.
     */
    void setRankBase(int32_t base);
    int32_t rankBase() const;
    /** A mostani mintavételhez és alaprangjához tartozó rang (a feldolgozó szálról). */
    size_t wantedRank() const;
    /** Kész-e a wantedRank() rangú tartalék (a feldolgozó szálról; a prepare() készíti el). */
    bool spareReady() const;
    /**
     * Valós idejű: ha kész a wantedRank() rangú tartalék, átveszi (mutatócsere, foglalás nélkül). A késleltető vonal
     * üres lesz. true: a futó rang most más, mint előtte volt.
     */
    bool adoptWantedRank();
    /**
     * Beállítások átvétele (a plugin update_settings() megfelelője; valós idejű szálból is hívható). Háttérszálas
     * kernelépítésnél (setAsync) FIR / FFT / SPM módban itt nem épül kernel: lásd serviceWorker() és pollKernel().
     */
    void update(const ParamData& d);

    // ---- A FIR / FFT / SPM kernel építése háttérszálon (M2b)
    //
    // Háttérszál nélkül (setAsync(false), alapállapot) a kernel az update() / process() hívójának szálán épül, mint az
    // LSP pluginban. Bekapcsolva az update() csak közzéteszi, milyen kernel kell; a serviceWorker() építi meg egy azonos
    // rangú „építő” példányban, a feldolgozó szál pedig mutatócserével veszi át (foglalás, felszabadítás, zár nélkül).
    //  - Sávállítás (a mód, a decramp, a ráta és a rang ugyanaz): a régi kernel szól, amíg az új el nem készül; az
    //    átmenet ugyanaz, mint háttérszál nélkül (SPM: az átfedő ablakos összeadás, FIR / FFT: az LSP keresztúsztatása).
    //  - Szerkezetváltás (mód, decramp, ráta, rang): a késleltető vonal üresen indul, és az első keret végéig (FIR / FFT:
    //    2^rang, SPM: 2^rang / 2 minta) az EQ kernel nélkül is fut (addig csak gyűjti a bemenetet, a kimenete csend, mint
    //    háttérszál nélkül). Ha a kernel addig megérkezik, a kimenet mintára ugyanaz, mint háttérszál nélkül.
    //  - Tartalék: ha a kernel az első keret végéig nem érkezik meg (túlterhelt gép, vagy a valós időnél gyorsabb
    //    feldolgozás), a feldolgozó szál maga építi meg, ahogy háttérszál nélkül mindig; az rtKernelBuilds() ezt számolja.
    // Az IIR mód mindig a hívó szálán számol (ott csak biquad-együtthatók készülnek).

    /** A háttérszálas kernelépítés be- és kikapcsolása (a lánc háttérszálának indulásakor és leállásakor; bármely szálról). */
    void setAsync(bool on);
    bool async() const;
    /**
     * Nem valós idejű (a lánc háttérszála; leállított feldolgozásnál a hívó szál is): a legutóbbi update() által kért
     * kernel elkészítése, ha még nincs kész. Mindig a legutolsó kérésből épít; a még át nem vett, elavult kernelt
     * visszaveszi. Zárol és (az első építésnél) foglal.
     * @return true, ha nincs több teendő; false, ha a hely épp foglalt (rövid várakozás után újra kell hívni).
     */
    bool serviceWorker();
    /** A serviceWorker() minden eddigi kérést feldolgozott-e (bármely szálról; háttérszál nélkül mindig true). */
    bool workerIdle() const;
    /** Valós idejű: az elkészült kernel átvétele, ha a futó szerkezethez készült. Minden blokk elején hívandó. */
    void pollKernel();
    /** A futó kernel a legutóbbi update() beállításához tartozik-e (a feldolgozó szálról; háttérszál nélkül mindig). */
    bool kernelCurrent() const;
    /** A feldolgozó szálon (update / process) épült FIR / FFT / SPM kernelek száma, csatornánként számolva. */
    uint64_t rtKernelBuilds() const;
    /** A serviceWorker() által épített kernelek száma (sztereó páronként egy). */
    uint64_t workerKernelBuilds() const;
    /**
     * Helyben végzett sztereó feldolgozás. Az IIR mód (és a FIR mód kernele) double együtthatós, double állapotú
     * biquad-kaszkáddal számol (az LSP float bankja helyett; mérés és teszt: test_eq_precision). Biztonsági őrrel: ha
     * a kimeneti blokkban NaN vagy végtelen minta van, a blokk csend lesz, és az EQ állapota nullázódik
     * (guardTrips()). A véges, akár nagyon nagy kimenet érintetlenül megy tovább a limiterre: ép beállítással is
     * jóval +60 dB fölé mehet (két +36 dB-es sáv, magas Q-jú szűrő, ±36 dB előerősítés).
     */
    void process(float* L, float* R, size_t n);
    /**
     * A biztonsági őr ennyiszer nullázott (bármely szálról; a naplózás nem valós idejű szálon olvassa). A NaN nem
     * feltétlenül az EQ-ból jön: a lánc korábbi moduljából vagy a bemenetből is érkezhet.
     */
    uint64_t guardTrips() const;
    /** Késleltetés mintában (FIR/FFT/SPM mód és decramp túlmintavételezés). */
    size_t latency() const;
    void reset();
    /** IIR módban a legutóbb kapott sávok azonnal élnek, átúsztatás nélkül (néma pillanatban; a reset() is ezt teszi). */
    void settle();

    /**
     * Az EQ eredő átviteli függvénye, ahogy ténylegesen szól, ugyanazzal a decramp mintavételi frekvenciával, mint a
     * feldolgozás. FIR / FFT / SPM módban a kernel véges frekvenciafelbontásával (automatikus kernelhossznál) és a mély
     * sávok beállított kezelésével (kFlagEqLinearBass: FIR / FFT módban minden sáv a kernelben marad); a fázisban
     * a kernel állandó késleltetése nincs benne. Nem valós idejű.
     */
    static void response(const ParamData& d, uint32_t sampleRate, const float* freqs, size_t count,
                         float* magDb, float* phaseDeg, size_t* latencySamples = nullptr, int channel = 0);
    /**
     * Összevetéshez (tesztek): az EQ IIR-ága az eredeti LSP-úton (float együtthatók, float állapot, decramp nélkül),
     * helyben a `buf` csatornán. Nem valós idejű (foglal).
     */
    static void lspReferenceIir(const ParamData& d, uint32_t sampleRate, float* buf, size_t n, int channel = 0);
    /**
     * Összevetéshez (tesztek): az EQ IIR-ága a double kaszkáddal, de szakaszonként sorosan (decramp nélkül), helyben a
     * `buf` csatornán. A valódi feldolgozás (csővezetékes, SIMD) kimenete ezzel bitre egyezik. Nem valós idejű (foglal).
     */
    static void doubleSequentialIir(const ParamData& d, uint32_t sampleRate, float* buf, size_t n, int channel = 0);
    /**
     * IIR módban mindkét csatorna a double pontosságú kaszkáddal szól-e (false: valamelyik sáv nem képezhető le, és az
     * LSP float bankja dolgozik). A feldolgozó szálról vagy leállított láncnál, a process() után olvasd.
     */
    bool doublePathActive() const;
    /**
     * Összevetéshez és méréshez (tesztek): a double kaszkád útja, eqdbl::Path értékként (0: a processzorhoz illő
     * leggyorsabb, ez az alapállapot). A kimenet minden úton bitre azonos. A feldolgozó szálról vagy leállított láncnál.
     */
    void setIirPathForTest(int path);
    /** A decramp beállításból adódó túlmintavételezés (para_equalizer::calc_decramping). */
    static uint32_t decrampFactor(int32_t decramp, uint32_t sampleRate);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// ============================================================ Limiter
class Limiter {
public:
    Limiter();
    ~Limiter();
    Limiter(const Limiter&) = delete;
    Limiter& operator=(const Limiter&) = delete;

    void setSampleRate(uint32_t sr);
    /**
     * Beállítások. Szóló hang közben az erősítések simulnak, minden más (az előretekintés is) átúsztatva lép életbe; csak a
     * túlmintavételezés módja vált azonnal, azt a lánc úsztatja. A latency() rögtön az új beállításé.
     */
    void update(const ParamData& d);
    void process(float* L, float* R, size_t n);
    /**
     * Be- és kikapcsolás (alapból be). snap = false: szóló hang közben; bekapcsoláskor a bemenet szól, amíg a késleltető vonal
     * meg nem telik, utána átúszik a limiterre, kikapcsoláskor vissza. A process() a kikapcsolt jelet ±1,0-ra vágja.
     */
    void setOn(bool on, bool snap);
    /** Fut-e: be van kapcsolva, vagy még átúszik. Ha hamis, nem kell hívni. */
    bool running() const;
    /** A legutóbb kapott beállítás azonnal él, átúsztatás nélkül (néma pillanatban; a reset() is ezt teszi). */
    void settle();
    size_t latency() const;
    /** A legutóbbi blokk legnagyobb erősítéscsökkentése dB-ben (pozitív szám). */
    float gainReductionDb() const { return grDb_.load(std::memory_order_relaxed); }
    /** Csak az adatkésleltető ürítése; a futó erősítéscsökkentés megmarad (teljes ürítés: clearState). */
    void reset();
    /** Teljes ürítés a feldolgozó szálon, foglalás nélkül: a késleltetők üresek, a csatornák erősítése 1. */
    void clearState();

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
    std::atomic<float> grDb_{0.0f};
};

// ============================================================ Bass Enhancer (Calf)
class BassEnhancer {
public:
    BassEnhancer();
    ~BassEnhancer();
    BassEnhancer(const BassEnhancer&) = delete;
    BassEnhancer& operator=(const BassEnhancer&) = delete;

    void setSampleRate(uint32_t sr);
    void update(const ParamData& d);
    void process(float* L, float* R, size_t n);
    void reset();
    /** A legutóbb kapott beállítás azonnal él, átúsztatás nélkül (néma pillanatban; a reset() is ezt teszi). */
    void settle();
    /** A Calf "meter_drive" kimenete (harmonikus szint, dB). */
    float harmonicsDb() const { return harmonicsDb_.load(std::memory_order_relaxed); }

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
    std::atomic<float> harmonicsDb_{-100.0f};
};

// ============================================================ Stereo Tools (Calf)
class StereoTools {
public:
    StereoTools();
    ~StereoTools();
    StereoTools(const StereoTools&) = delete;
    StereoTools& operator=(const StereoTools&) = delete;

    void setSampleRate(uint32_t sr);
    void update(const ParamData& d);
    void process(float* L, float* R, size_t n);
    void reset();
    /** A legutóbb kapott beállítás azonnal él, átúsztatás nélkül (néma pillanatban; a reset() is ezt teszi). */
    void settle();
    size_t latency() const { return 0; }
    /** A Calf "meter_phase" kimenete (fáziskorreláció, 0..1). */
    float phaseCorrelation() const { return phaseCorrelation_.load(std::memory_order_relaxed); }

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
    std::atomic<float> phaseCorrelation_{0.0f};
};

// ============================================================ Crossfeed (libbs2b)
class Crossfeed {
public:
    Crossfeed();
    ~Crossfeed();
    Crossfeed(const Crossfeed&) = delete;
    Crossfeed& operator=(const Crossfeed&) = delete;

    void setSampleRate(uint32_t sr);
    void update(const ParamData& d);
    void process(float* L, float* R, size_t n);
    void reset();
    /** A legutóbb kapott beállítás azonnal él, átúsztatás nélkül (néma pillanatban; a reset() is ezt teszi). */
    void settle();

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// ============================================================ Convolver (zita-convolver)

/** Konvolúciós kernel (sztereó vagy 4 csatornás true stereo), EasyEffects ConvolverKernelManager::KernelData megfelelője. */
struct ConvKernel {
    uint32_t rate = 0;
    std::vector<float> left, right;
    std::vector<float> lr, rl;
    bool isTrueStereo() const { return !lr.empty() && !rl.empty() && lr.size() == left.size() && rl.size() == left.size(); }
    bool valid() const {
        if (rate == 0 || left.empty() || left.size() != right.size()) return false;
        if (!lr.empty() || !rl.empty()) return isTrueStereo();
        return true;
    }
};

/**
 * Kernel előkészítése: monó -> sztereó vagy 4 csatornás true stereo, újramintavételezés SpeexDSP-vel
 * (QUALITY_DESKTOP, skip_zeros nélkül, a végén a bemeneti késleltetésnyi nulla kiürítésével), sztereó
 * szélesség (ir_width) és autogain. Nem valós idejű.
 */
ConvKernel prepareConvKernel(const std::vector<float>& left, const std::vector<float>& right, uint32_t irRate,
                             uint32_t targetRate, int irWidth, bool autogain,
                             const std::vector<float>& lr = {}, const std::vector<float>& rl = {});

/**
 * Egy zita-convolver példány a hozzá tartozó blokkméret-illesztéssel (EasyEffects Convolver::process). A konvolúció a
 * hívások méretétől függetlenül folytonos: a példány bármekkora hívást feldolgoz, állandó késleltetéssel.
 * Létrehozás és törlés csak a háttérszálon.
 */
class ZitaInstance {
public:
    ZitaInstance();
    ~ZitaInstance();
    ZitaInstance(const ZitaInstance&) = delete;
    ZitaInstance& operator=(const ZitaInstance&) = delete;

    /** @param quantum a hoszt blokkmérete (ebből számolja az EasyEffects a zita blokkméretét) */
    bool init(const ConvKernel& k, uint32_t quantum);
    /**
     * Egyszerű FIR: `channels` (1 vagy 2) független csatorna, mindegyiken ugyanaz a `h` kernel (a Mono / Mélyvágás
     * lineáris fázisú szűrője). A `quantum` kettőhatvány (64..8192): a feldolgozás közvetlen, a példány saját késleltetése 0.
     * Létrehozás csak a háttérszálon. Egycsatornás példánynál a process() R paramétere nullptr.
     */
    bool initFir(const std::vector<float>& h, uint32_t quantum, uint32_t channels);
    uint32_t quantum() const { return quantum_; }
    /**
     * Egy ekkora hoszt-blokkmérethez készült példány késleltetése (minta). Kettőhatvány blokknál 0; más méretnél annyi,
     * hogy a kettőhatvány blokkok miatt soha ne hiányozzon kimenet (blokk − lnko).
     */
    static size_t latencyFor(uint32_t quantum);
    /** Ennek a példánynak a késleltetése: a hívások méretétől függetlenül állandó. */
    size_t latency() const;
    /** Ennyi bemenet után teljes a kimenet (a kernel hossza és két blokk): eddig egy új, üres példány utócsengése hiányos. */
    size_t settleSamples() const;
    /**
     * Valós idejű: n minta helyben; false, ha a példány leállt (failed()), ekkor a puffer változatlan. Az init() után n
     * bármekkora lehet, hívásonként más is; az initFir() után csak a quantum().
     */
    bool process(float* L, float* R, size_t n);
    bool failed() const { return failed_.load(std::memory_order_relaxed); }
    /**
     * T4 eseményszámláló beállítása (nem valós idejű, a példány létrehozásakor a háttérszálon).
     * A példány életében legfeljebb egyszer (ép -> leállt átmenetkor) hív rajta relaxed add(1)-et.
     */
    void setStopCounter(load::AtomicCounter* counter) noexcept { stopCounter_ = counter; }
    /**
     * Szintenkénti segédszál CPU-számláló beállítása (nem valós idejű, init() / initFir() előtt).
     * A mutatott objektumnak tovább kell élnie, mint a ZitaInstance (a destruktor leállítja a szálakat).
     */
    void setHelperCpuCounters(load::HelperCpuCounters* counters) noexcept { helperCpuCounters_ = counters; }
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
    uint32_t quantum_ = 0;
    std::atomic<bool> failed_{false};
    load::AtomicCounter* stopCounter_ = nullptr; // írja: létrehozó szál init előtt; valós idejű szál csak relaxed add(1)
    load::HelperCpuCounters* helperCpuCounters_ = nullptr; // írja: létrehozó szál init előtt; zita munkaszálak relaxed fetch_add
};

// ============================================================ Loudness (LSP loud_comp)
class Loudness {
public:
    Loudness();
    ~Loudness();
    Loudness(const Loudness&) = delete;
    Loudness& operator=(const Loudness&) = delete;

    /** Nem valós idejű: mintavételi frekvencia beállítása. */
    void setSampleRate(uint32_t sr);
    /** Beállítások átvétele (valós idejű szálból is hívható). */
    void update(const ParamData& d);
    /** Helyben végzett sztereó feldolgozás. */
    void process(float* L, float* R, size_t n);
    /**
     * A ténylegesen futó mód: ettől a mintavételtől az IIR (0) helyett az FFT 512 (2) fut, kb. 11 ms késleltetéssel. A
     * többi mód változatlan. A késésbecslés (live_quality.hpp) és az állapotsor is ezt használja.
     */
    static constexpr uint32_t kIirRateLimit = 176400;
    static int32_t effectiveMode(int32_t mode, uint32_t sampleRate);
    /** Késleltetés mintában (IIR: 0, FFT: FFT méret; a ténylegesen futó módé). */
    size_t latency() const;
    /** A biztonsági őr ennyiszer nullázott (NaN vagy végtelen a kimeneten; bármely szálról). */
    uint64_t guardTrips() const;
    void reset();
    /** A legutóbb kapott beállítás azonnal él, átúsztatás nélkül (néma pillanatban; a reset() is ezt teszi). */
    void settle();
    /** A görbe számított kimeneti maximális erősítése lineárisan (EasyEffects outGain). */
    float outputGain() const;
    /** Hard-clipping határolás történt-e (a jelzés bekapcsolva marad, amíg nem törlik, mint az LSP-ben). */
    bool isClipping() const;
    /** Hard-clipping jelzés törlése (LSP hcclean megfelelője). */
    void clearClipping();

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

} // namespace ee_analyzer::ee
