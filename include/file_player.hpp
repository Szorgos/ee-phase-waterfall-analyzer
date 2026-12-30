#pragma once
/**
 * @file file_player.hpp
 * @brief A 2.x beépített zenelejátszója: dekódolás egy saját szálon, a hang egy rendes lejátszó-hangfolyamon át
 *        arra a kimenetre megy, amelyen az Aqulify DSP fut (Linuxon az „Aqulify” virtuális eszköz), így a teljes
 *        DSP-láncon (EQ, A/B, mérők, vízesés) változatlanul átmegy.
 *
 * Szálak és zárak:
 *  - a vezérlés (open / play / pause / seek / stop, info) bármely szálról jöhet, a m_ zár alatt fut;
 *  - a dekódoló szál a gyűrűpuffert tölti (1 s), szintén a m_ alatt dekódol;
 *  - a kimenet szála a render()-t hívja, a kimenet saját zárja alatt (pl. pw_thread_loop), a m_-t soha nem veszi el;
 *  - a betöltő szál (setPreload) a mostani és a következő szám fájlját a memóriába tölti; a m_-t soha nem veszi el, olvasás
 *    közben a lejátszó egyetlen zárját sem tartja. A dekódoló szál a preMu_ zárral üzen neki. A felszabadítás is itt történik.
 *  A zárak sorrendje mindig: m_, utána a kimenet zárja, illetve m_, utána a preMu_; így nincs holtpont.
 * A kimenet mindig sztereó: monó fájlnál a két csatorna azonos, kettőnél több csatornánál a bal / jobb az elülső,
 * a középső (-3 dB) és a hátsó csatornák (-3 dB) összege (ITU-szerű lekeverés).
 *
 * Szünetmentes váltás (lejátszási sor): ha a következő számot megadó függvény (setNextProvider) be van állítva, a
 * dekóder a fájl végén a következő számmal folytatja ugyanabban a pufferben, ha a mintavételi frekvenciája azonos;
 * a két szám mintapontosan egymás után szól. A számok egy közös idővonalon „szakaszok”; a „most szól” adatai és a
 * pozíció a hallott szakaszé, így a váltás a ténylegesen hallott ponton látszik. Eltérő mintavételnél a következő
 * szám a mostani vége után új hangfolyamon indul (rövid szünettel).
 *
 * ReplayGain (setReplayGain): a szám vagy az album hangosságcímkéje szerinti erősítés, előerősítéssel; a csúcs-címke
 * alapján a túlvezérlés elleni korláttal. Kikapcsolva a minták érintetlenek (bitpontos lejátszás).
 *
 * Szám betöltése a memóriába (setPreload): a szóló szám fájlját háttérszál tölti a memóriába (track_memory.hpp), lejátszás
 * közben; a dekóder ugyanonnan olvas, a még hiányzó részt soron kívül kéri, így az indítás nem vár a betöltésre. Ha a szóló szám
 * teljesen bent van, a sor következő száma jön. Ami nem fér be, az az eredeti helyéről szól; a következő számnak ilyenkor is
 * betöltődik az eleje, a váltás előtt, hogy egy felpörgő lemez ne okozzon kihagyást. Az állapotot és az okot a preloadJson() adja.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_decoder.hpp"
#include "dsd.hpp"
#include "media_session.hpp"
#include "track_memory.hpp"
#include "thread_cpu_clock.hpp"
#include "upsample_engine.hpp"

namespace ee_analyzer::player {

/** A platform hangkimenete (Linux: PipeWire-hangfolyam). A render a kimenet saját szálán, a zárja alatt fut. */
class PlayerOutput {
public:
    using RenderFn = std::function<void(float* stereo, size_t frames)>;
    using RenderDopFn = std::function<void(int32_t* stereoDop24, size_t frames)>;
    /** Lásd FilePlayer::renderWide(). exact: nullptr, ha a kimenet nem tud vele mit kezdeni. */
    using RenderWideFn = std::function<bool(float* stereo, double* exact, size_t frames)>;
    virtual ~PlayerOutput() = default;
    /** Új hangfolyam a megadott mintavételi frekvenciával (2 csatorna, float); inaktív állapotban indul. */
    virtual bool open(uint32_t sampleRate, RenderFn render, std::string* error) = 0;
    /**
     * Mint az open(), de a kimenet a float mellett a széles forrás pontos mintáit is elkérheti. Csak az a kimenet írja felül, amelyik
     * 32 bites egészt (vagy 64 bites lebegőpontost) ad az eszköznek; a többi a float mintákból szól, mint eddig.
     * wideFirst: a hangfolyam széles számmal indul. A kimenet ilyenkor a pontos formátumot veheti előre, ha többet is tud.
     */
    virtual bool openWide(uint32_t sampleRate, bool wideFirst, RenderWideFn render, std::string* error) {
        (void)wideFirst;
        return open(sampleRate, [render = std::move(render)](float* stereo, size_t frames) { render(stereo, nullptr, frames); }, error);
    }
    /** Az openWide() folyama most el is tudja vinni a pontos mintákat; ha nem, a lejátszó nem is tárolja őket. Bármely szálról. */
    virtual bool takesExact() const { return false; }
    /**
     * Natív DSD (DoP 1.1) hangfolyam megnyitása (2 csatorna, 24 bites DoP szavak 32 bites egészben az alsó 24 biten:
     * [23:16]=0x05/0xFA marker, [15:8]=b0, [7:0]=b1; a kimenet 24-in-32 MSB-igazítottan adja át az eszköznek).
     * Ha a kimenet nem támogatja vagy az eszköz elutasítja a formátumot, false (error: az ok), és a lejátszó PCM-re lép vissza.
     */
    virtual bool openDop(uint32_t dopSampleRate, RenderDopFn render, std::string* error) {
        (void)dopSampleRate;
        (void)render;
        if (error) *error = "format";
        return false;
    }
    virtual void close() = 0;
    /**
     * Hangerő-védelem: a kért kimenet (ASIO, kizárólagos mód) nem nyílt meg vagy menet közben kiesett, és a zene csak olyan
     * úton szólhatna, ahol a digitális hangerő vagy a lánc halkítása nem érvényes. A kimenet ilyenkor magától nem vált át: a
     * lejátszó a helyén szünetel, a play() újrapróbálja (egy próba gombnyomásonként). Bármely szálról.
     */
    virtual bool heldBack() const { return false; }
    /**
     * Hangerő-védelem: szólhat-e most a DSD natívan (DoP / natív DSD). Ott a digitális hangerő és a némítás nem hat, ezért
     * lehalkított vagy némított hangerőnél hamis: a szám PCM-re alakítva szól, a beállított szinten. A lejátszó a szám
     * betöltésekor kérdezi, mert azonos mintavételű DSD-számok között nincs új megnyitás. Bármely szálról.
     */
    virtual bool dopAllowed() const { return true; }
    /** false: szünet; a kimenet a már átvett, még meg nem szólalt mintákat megtartja (folytatáskor azok szólnak). */
    virtual void setActive(bool active) = 0;
    /** Amíg zárva van, a render nem fut (a lejátszó ilyenkor üríti a puffert tekeréskor). */
    virtual void lock() = 0;
    virtual void unlock() = 0;
    /** Tekerés: a kimenet saját pufferének eldobása (a lock() alatt hívódik). */
    virtual void flush() {}
    /**
     * A hangeszköz által az utolsó megnyitás / flush óta ténylegesen megszólaltatott keretek (a kimenet pufferében
     * várakozók nélkül); UINT64_MAX: nem ismert (ilyenkor a pozíció a kimenetnek átadott keretekből számol).
     */
    virtual uint64_t consumedFrames() const { return UINT64_MAX; }
    /**
     * A kimenet saját DSP-láncának késleltetése keretben (kizárólagos mód: a lejátszó lánca, akár 2 s is). A
     * megszólaltatott keretekből (consumedFrames) ennyi a lánc késleltető vonalából jött: a hallott pozíció ennyivel
     * kisebb, és a szám vége csak ennyi keret után szól el. 0: nincs ilyen lánc. Bármely szálról.
     */
    virtual uint64_t dspLatencyFrames() const { return 0; }
    /**
     * Késleltetett saját DSP-lánc (dspLatencyFrames() > 0) kimeneti szünet-halkításának indítása (10 ms).
     * Igaz, ha a kimenet elindította a lánc végi halkítást, és a pause() megvárhatja a dspPauseFadeDone()-t.
     */
    virtual bool startDspPauseFade(uint32_t sampleRate) { (void)sampleRate; return false; }
    virtual bool dspPauseFadeDone() const { return true; }
    virtual void clearDspPauseFade() {}
    /**
     * Kizárólagos (bitpontos) hangfolyam szól-e: ilyenkor a DAC a mintavétel váltásakor új órajelre áll (relék, PLL),
     * és ez alatt a szám eleje csattanhat vagy levágódhat. Ha igaz, a lejátszó az új hangfolyamot rövid csenddel
     * kezdi (FilePlayer::kRateSettleMs). Megosztott módban a rendszer keverője igazít, a DAC nem vált: false.
     */
    virtual bool settlesOnRateChange() const { return false; }
    /** A kimenet által támogatott mintavételi frekvenciák (alapértelmezett: 44.1..192k). */
    virtual std::vector<uint32_t> supportedRates() const {
        return { 44100, 48000, 88200, 96000, 176400, 192000 };
    }
    /** A hardver / keverő ténylegesen futó mintavétele (0: a kért mintavétel érvényes). */
    virtual uint32_t actualRate() const { return 0; }
    /** T3: elkésett hangperiódusok / írási hibák halmozott száma ezen a kimeneten (nem nullázódik). */
    virtual uint64_t lateAudioPeriods() const noexcept { return 0; }
    /** A kimeneti hangszálat a Windows multimédia-ütemezője (MMCSS) kezeli-e; máshol hamis. */
    virtual bool threadIsMmcss() const noexcept { return false; }
    /** A kimeneti hangszál (pl. kizárólagos ALSA + DSP) halmozott CPU- és hangideje (nem nullázódik). */
    virtual load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept { return {}; }
};

class FilePlayer {
public:
    enum class State { Idle, Playing, Paused, Ended };

    /**
     * A következő szám a sorból: afterToken a mostani szám jele; true esetén path és token a következőé. A dekódoló
     * szál hívja, a lejátszó zárja alatt: a függvény nem hívhatja vissza a lejátszót.
     */
    using NextProvider = std::function<bool(uint64_t afterToken, std::string& path, uint64_t& token)>;
    /**
     * Felhasználói lejátszásindítás előtt hívódik (open / openStream / play — zár nélkül, sikeres fájlmegnyitás után;
     * a dekódoló szál szünetmentes léptetésekor NEM). A motor itt állíthatja meg a külső lejátszókat (MPRIS/SMTC/MediaRemote).
     */
    using BeforePlayCallback = std::function<void()>;

    explicit FilePlayer(std::unique_ptr<PlayerOutput> out);
    ~FilePlayer();
    FilePlayer(const FilePlayer&) = delete;
    FilePlayer& operator=(const FilePlayer&) = delete;

    /** Visszahívás regisztrálása (vagy törlése: nullptr) felhasználói lejátszásindítás elé. */
    void setBeforePlayCallback(BeforePlayCallback cb);
    /** A BeforePlayCallback után hívódik: ha hibakódot ad, a lejátszás nem indul (az open ezt adja vissza, a play nem tesz semmit). Üres: mehet. */
    void setPlayGate(std::function<std::string()> gate);

    /**
     * A fájl megnyitása és lejátszása (az előző leáll). token: a sor jele a számhoz (0: nem a sorból).
     * false: nem nyitható (error: a magyarázat).
     */
    bool open(const std::string& path, std::string* error = nullptr, uint64_t token = 0, bool bypassUpsample = false);
    /**
     * Már megnyitott, élő folyam lejátszása (internetrádió, radio_stream.hpp): ugyanazon a láncon szól, mint egy fájl,
     * de nincs hossza, nem tekerhető és nincs ReplayGain. title: az állomás neve (amíg nincs „most szól” adat).
     * token: a folyam jele (0: nincs; a UPnP-renderer a sajátját adja, hogy felismerje, mikor szól).
     */
    bool openStream(std::unique_ptr<AudioDecoder> dec, const std::string& title, std::string* error = nullptr,
                    uint64_t token = 0);
    void setNextProvider(NextProvider next);
    /**
     * A sor megváltozott: az előre betöltött következő szám(ok) kiesnek, és a lejátszó a mostani szám végén újra
     * kérdezi a következőt. A kimenetnek már átadott minták maradnak (a hallott szám nem szakad meg).
     */
    void dropPrefetched();
    /** A hallott szám jele (0: nincs szám, vagy nem a sorból). */
    uint64_t currentToken() const;
    void play();
    void pause();
    void toggle();
    void stop();
    /** Tekerés másodpercre (csak ismert hosszú fájlnál). */
    void seek(double seconds);
    /** A részlet ismétlésének legrövidebb hossza (másodperc). */
    static constexpr double kMinLoopSeconds = 0.5;
    /**
     * A hallott szám egy részletének ismétlése (másodperc, a szám elejétől). b < 0: csak az A pont van meg, még nincs ismétlés;
     * a < 0: vége. A B-nél a dekóder A-ra ugrik: a hangfolyam nem szakad meg, a részlet mintapontosan ismétlődik, a varrat 5 ms-os
     * átvezetés (DoP-nál átvezetés nélkül). Ha a hallott hely már a B-n túl van, azonnal A-ra ugrik. Új szám megnyitása törli.
     * false: nincs szám, nem ismert a hossza (élő adás), vagy túl rövid a részlet; ilyenkor semmi nem változik.
     */
    bool setLoop(double a, double b);
    /** A hallott szám ismétlése; false: nincs. b < 0: csak az A pont van meg. */
    bool loop(double& a, double& b) const;
    /** A "media" parancsok (play / pause / toggle / seek); a next / previous a lejátszási soré (PlayQueue). */
    void command(const std::string& action, double value);

    bool hasTrack() const { return state_.load() != State::Idle; }
    bool isPlaying() const { return state_.load() == State::Playing; }
    /** Mennyi ideje nem szól: 0, ha most szól; milliseconds::max(), ha még nem szólt. Bármely szálról, zár nélkül. */
    std::chrono::milliseconds sincePlaying() const noexcept { return state_.sincePlaying(); }
    /**
     * A kimenet elengedése szünetelő vagy véget ért számnál: a szám és a hallott hely megmarad, de a hangeszköz
     * bezárul, így más (pl. a Windowsos rendszerhang-híd) kizárólagosan megnyithatja ugyanazt a DAC-ot. A play()
     * újranyitja (kizárólagos módban a megszokott rövid csenddel). true: nincs nyitott kimenet (üres lejátszónál is);
     * false: a lejátszó szól, a kimenet marad.
     */
    bool releaseOutput();
    /** A kimenet el van engedve (releaseOutput), a szám a play()-re nyitja újra. */
    bool outputReleased() const { return outputReleased_.load(); }
    /** A szám azért szünetel, mert a kért kimenet nem nyílt meg (PlayerOutput::heldBack); a play() újrapróbálja. */
    bool outputHeld() const { return outputHeld_.load() && outputReleased_.load(); }
    /** A kimenet menet közben kiesett (heldBack): a szóló szám a hallott helyen szünetel, elengedett kimenettel. */
    void holdOutput();
    State state() const { return state_.load(); }
    double position() const;
    double duration() const;
    /** ReplayGain: mode 0 = ki, 1 = szám, 2 = album (ha nincs albumérték, a számé); az új beállítás a még nem
     *  dekódolt részre hat. */
    void setReplayGain(int mode, float preampDb, bool preventClip);
    /** A szóló és a sor következő számának betöltése a memóriába (legfeljebb preload::Options::maxBytes, együtt). */
    void setPreload(bool on);
    /**
     * Az afterToken jelű szám után következő fájl a betöltéshez (false: nincs ilyen). A betöltő szál hívja,
     * a lejátszó zárja nélkül; nem hívhatja vissza a lejátszót. A setPreloadProvider(nullptr) megvárja a futó hívást.
     */
    using PreloadProvider = std::function<bool(uint64_t afterToken, std::string& path)>;
    void setPreloadProvider(PreloadProvider next);
    /** Tesztekhez: méretkorlát, tartalék memória, visszahívások. A setPreload(true) előtt hívandó. */
    void setPreloadOptions(preload::Options opt);
    /**
     * A hallott szám betöltésének állapota (status.preload): {"state", "reason", "pct", "mb"}.
     * state: "off" (kikapcsolva vagy nincs szám), "loading" (töltődik, pct: hány százaléka van bent), "memory" (teljesen a
     * memóriában van, a fájl már nem kell), "skipped" (az eredetiről szól, az ok a reason-ben: preload::skipName).
     * mb: a hallott fájl mérete MB-ban (2^20 bájt; 0: nem ismert).
     */
    std::string preloadJson() const;
    /** Élő folyam (rádió, hálózati vétel) szól-e, nem fájl. */
    bool audibleIsLive() const;
    /** A hangpuffer és a betöltött számok rögzítése a memóriában, illetve a feloldása (page_lock.hpp). Vezérlő szálról. */
    void setMemoryLock(bool on);
    /** A hangpuffer és a hallott szám: mennyit kellene rögzíteni, és mennyi van tényleg rögzítve (bájt). */
    struct LockInfo {
        uint64_t want = 0, locked = 0;
    };
    LockInfo memoryLockInfo() const;
    /** A lejátszó hangját átadó szál visszaolvasott ütemezése; Unknown: a rendszer nem mondja meg, vagy még nem szólt. */
    struct ThreadSched {
        enum class Kind : uint8_t { Unknown, Normal, Fifo, Rr, Mmcss } kind = Kind::Unknown;
        int priority = 0;
    };
    ThreadSched threadSched() const;
    /** A következő hangadagnál a hangszál újra kiolvassa a saját ütemezését (két nem blokkoló rendszerhívás). */
    void askThreadSched() noexcept { schedAsk_.store(true, std::memory_order_relaxed); }
    /** Tesztekhez: a path mint következő szám teljesen betöltődött-e (failed: ehelyett eldőlt-e, hogy nem fog). */
    bool preloadReady(const std::string& path, bool failed = false) {
        std::lock_guard<std::mutex> lk(preMu_);
        return preState_ == (failed ? PreState::Failed : PreState::Done) && prePath_ == path;
    }
    /** Felmintavételezés bekapcsolása (vagy kikapcsolása). */
    void setUpsample(bool on);
    /** Felmintavételezés beállításainak átadása az AudioOptions alapján. */
    void setUpsampleOptions(const audioopt::AudioOptions& opts);
    /** A megnyitási horgoknak kellő beállítások egységes másolata (egyetlen atomikus szó, bármely szálról, zár nélkül). */
    struct OpenOptions {
        uint32_t fixedRate = 0;
        uint16_t rateMode = 0;    // audioopt::RateMode
        uint16_t keepAwake = 0;
        audioopt::RateMode mode() const { return static_cast<audioopt::RateMode>(rateMode); }
    };
    /** A setUpsampleOptions() a lejátszó zárja alatt cseréli, a megnyitás ugyanazt a zárat tartja: egy megnyitáson
     *  belül ez és a felmintavételezés beállítása mindig ugyanabból az élesítésből való. */
    OpenOptions openOptions() const { return openOptions_.load(); }
    bool isUpsampleActive() const { return upsampleActive_.load(); }
    uint32_t upsampleSrcRate() const { return upsampleSrcRate_.load(); }
    uint32_t upsampleTargetRate() const { return upsampleTargetRate_.load(); }
    uint64_t upsampleClippedSamples() const;
    uint64_t upsampleProcessedFrames() const;
    double upsampleDelayMs() const;
    std::string upsampleReason() const;
    /** A felmintavételezés ténylegesen használt szálainak száma (1 vagy 2; 0, ha nincs átalakítás). */
    int upsampleThreadsInUse() const { return upsampleActive_.load() ? upsampleThreadsUsed_.load() : 0; }
    /**
     * A futó adatfolyamban ténylegesen használt felmintavételezési beállítások (terv 4.2 / 3., K1):
     * csak a startStreamLocked() / stopLocked() frissíti őket, a setUpsampleOptions() nem.
     * - engineInUse(): 0 = libsoxr, 1 = FFT64, 2 = FFT-DD; -1, ha nincs aktív átalakítás vagy DoP fut.
     * - precisionInUse(): 20 / 24 / 28 / 32 bit; 0, ha nincs aktív átalakítás vagy DoP fut.
     * - targetRateInUse(): a futó adatfolyam célmintavétele (Hz); 0, ha nincs futó adatfolyam.
     */
    int engineInUse() const noexcept { return engineInUse_.load(std::memory_order_relaxed); }
    int precisionInUse() const noexcept { return precisionInUse_.load(std::memory_order_relaxed); }
    uint32_t targetRateInUse() const noexcept { return targetRateInUse_.load(std::memory_order_relaxed); }
    /** Hangkimaradások: a kimenet több keretet kért, mint amennyi a pufferben volt (a fájl vége előtt). */
    uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }
    /** T1: a lejátszó gyűrűjének halmozott kiürülései (soha nem nullázódik; figyelő szál olvassa). */
    uint64_t playerUnderruns() const noexcept { return underruns_.load(std::memory_order_relaxed); }
    /** T3: a lejátszó kimenetének (pl. ALSA) halmozott elkésett periódusai / írási hibái. */
    uint64_t outputLateAudioPeriods() const noexcept { return out_ ? out_->lateAudioPeriods() : 0; }
    /** A kimeneti hangszál (kizárólagos ALSA + DSP) halmozott CPU- és hangideje (figyelő szál olvassa). */
    load::ThreadCpuSnapshot outputDspCpuSnapshot() const noexcept {
        return out_ ? out_->dspCpuSnapshot() : load::ThreadCpuSnapshot{};
    }
    /** A dekódoló szál halmozott CPU- és hangideje (figyelő szál olvassa, nem nulláz). */
    load::ThreadCpuSnapshot decoderCpuSnapshot() const noexcept { return decoderCpuMeter_.snapshot(); }
    /** A felmintavételező segédszálának halmozott CPU-ideje (figyelő szál olvassa, nem nulláz). */
    load::ThreadCpuSnapshot upsampleWorkerCpuSnapshot() const noexcept { return upsampler_.workerCpuSnapshot(); }
    /** A dekódoló fő- és segédszálának együttes CPU-pillanatképe (K8; figyelő szál olvassa). */
    load::ThreadPairCpuSnapshot decoderPairCpuSnapshot() const noexcept {
        return load::ThreadPairCpuSnapshot{ decoderCpuMeter_.snapshot(), upsampler_.workerCpuSnapshot() };
    }
    /** A dekóder-szál tényleges rögzítése (-1: nincs rögzítve; csak Linux / Windows). */
    int dedicatedCoreApplied() const { return coreApplied_.load(); }
    /**
     * A felmintavételező segédszálának magja, ha pontosan egy magra van szorítva (különben -1; lásd
     * UpsampleEngine::workerCore()). A figyelő szál ebből és a dedicatedCoreApplied()-ből tudja, hogy a két szál egy
     * magon fut-e.
     */
    int upsampleWorkerCore() const noexcept { return upsampler_.workerCore(); }
    /**
     * Beállási számláló (túlterhelés-figyelő): nő minden új hangfolyamnál (indulás, új mintavételű szám, újranyitás),
     * kézi számváltásnál és tekerésnél, vagyis amikor a puffer kiürül és újratölt. A szünetmentes továbblépés nem
     * növeli. A vezérlő és a dekódoló szál írja az m_ zár alatt, a figyelő szál olvassa; a hangszál nem nyúl hozzá.
     */
    uint64_t settleEpoch() const noexcept { return settleEpoch_.load(std::memory_order_relaxed); }
    /** Natív DSD (DoP 1.1) kérése (csak kizárólagos kimeneten; elutasításkor a lejátszó PCM-re lép vissza). */
    void setDsdDop(bool on);
    bool dsdDop() const { return dsdDop_.load(); }
    /**
     * A kimenet újranyitása (pl. a kimenet típusa változott: WASAPI ↔ ASIO): a hallott számot ugyanattól a helytől
     * nyitja meg újra, a szünet megmarad. Ha nincs betöltött szám, nem csinál semmit.
     */
    void reopenOutput();
    /**
     * A hallott szám újranyitása a helyén, hogy a közben megváltozott felmintavételezési beállítás (motor, felső
     * korlát, szálak) a FUTÓ adatfolyamra is hasson (a setUpsampleOptions() csak eltárol). Mint a reopenOutput(), de
     * ha az újranyitással a kimenet mintavétele változott, kizárólagos módban a hangfolyam eleji csend
     * (kRateSettleMs) a helyreállító tekerés után is megmarad, amíg a DAC az új órajelre áll.
     * Hamis, ha nem volt mit újranyitni (nincs betöltött szám, a kimenet el van engedve) vagy a megnyitás nem
     * sikerült; ilyenkor a beállítás a következő indítástól hat.
     */
    bool reopenForSettings();
    /**
     * A hallott szám tekerhető fájl-e (nem élő folyam, nem SACD ISO sávja és nem CUE-s lemez száma): a „Következő szám
     * átmásolása előre” csak ilyen fájloknál segít.
     * Nem várakozik: ha a lejátszó zárja épp foglalt (megnyitás, dekódolás), a legutóbb látott értéket adja. A
     * túlterhelés-figyelő másodpercenként hívja.
     */
    bool audibleIsPlainFile() const;
    /** Most ténylegesen DoP-kereteket ad-e a lejátszó. */
    bool isDopActive() const { return dopActive_.load(); }
    /** A szóló DSD-fájl eredeti 1 bites mintavétele (pl. 2822400 DSD64-nél; 0, ha nem DSD). */
    uint32_t dopDsdRate() const { return dopDsdRate_.load(); }
    /** Ha a DoP nem indult el és a lejátszó PCM-re lépett vissza, az elutasítás oka (pl. "format", "busy"). */
    std::string dopFallbackReason() const;
    /** A hallott szám ReplayGain-erősítése dB-ben (0: nincs változtatás). */
    float currentGainDb() const;
    /** A közvetlen (kizárólagos) kimenet, ahol a lejátszó mintái a saját láncon át a hangkártya formátumára alakulnak. */
    struct DirectOutput {
        int intBits = -1;             // a hangkártyának átadott egész bitek; 0: lebegőpontos (a minta változatlan); -1: nem ismert
        bool measuredExact = false;   // a megnyitás óta minden minta pontosan a rácsra esett (ha a kimenet ezt méri)
        bool volumeTouches = false;   // a digitális hangerő szorozza a jelet
        bool takesExact = false;      // a széles forrás pontos mintáit is átadja (PlayerOutput::takesExact)
    };
    /**
     * A „Bitpontos” jelzés lejátszóra eső feltétele, minden platformnak egy helyen: a hallott szám mintái változatlanul
     * mennek-e a DSP-láncra, direct mellett a hangkártyáig. Hamis: a széles forrás mintája float-ra kerekedik (AudioDecoder::wide,
     * hacsak a közvetlen kimenet a pontos mintát nem viszi), ReplayGain szól, kettőnél több csatorna keveredik sztereóra, illetve a
     * hangkártya formátuma vagy a digitális hangerő változtat.
     * Igaz, ha nincs szám, a kimenet el van engedve, vagy DoP szól. A láncot, a rátaváltást és a DSD → PCM utat nem nézi.
     */
    bool samplesIntact(const DirectOutput* direct = nullptr) const;

    /** A hangfolyam mintavétele (a hallott fájlé); 0: nincs szám. */
    uint32_t streamRate() const;
    /** A „most szól” adatai a meglévő protokoll szerint (media::toJson). */
    media::Info info() const;
    /** A borító, ha az azonosító a mostani száméval egyezik. */
    bool art(const std::string& id, std::string& mime, std::string& bytes) const;

    /** A kimenet szála hívja: frames sztereó keret; ha nincs elég adat, csenddel tölt. */
    void render(float* stereo, size_t frames) { renderWide(stereo, nullptr, frames); }
    /**
     * Mint a render(), és ha a blokkban van széles forrásból (32 bites egész, 64 bites lebegőpontos) érintetlenül érkező hang, a pontos
     * mintái az exact-ba kerülnek (ahol nincs ilyen: NaN); igaz, ha volt. Hamisnál az exact tartalma érdektelen. Az úsztatott blokk
     * (szünet, folytatás) mindig a float mintákból szól.
     */
    bool renderWide(float* stereo, double* exact, size_t frames);
    /** A kimenet szála hívja DoP módban: frames sztereó 24 bites DoP szó; csendnél kDsdSilenceByte (0xAA) csomagolva. */
    void renderDop(int32_t* stereoDop24, size_t frames);
    /** A pufferben lévő, még meg nem szólaltatott keretek (diagnosztika, tesztek). */
    size_t bufferedFrames() const { return static_cast<size_t>(wr_.load() - rd_.load()); }
    /** A dekóder elérte-e a fájl végét (a puffer ettől még tartalmazhat adatot). */
    bool decodeAtEnd() const { return eof_.load(); }

    /**
     * Kattanásmentes váltás kizárólagos módban: minden új hangfolyam (első indítás, eltérő mintavételű szám) és a
     * leállt kimenet újraindítása (a szám vége után új szám) kRateSettleMs ezredmásodperc csenddel kezd, amíg a DAC
     * az órajelre áll és elnémítását feloldja. Azonos mintavételű új számnál a hangfolyam nem zárul be (open() a
     * meglévőn folytatja), így a szóló zene közbeni számváltás azonnali és csend nélküli; a szünetmentes váltás is.
     */
    static constexpr uint32_t kRateSettleMs = 800;
    /**
     * Azonos DSD-fokozatú két DSD-fájl közötti kézi váltáskor (a kimenet újranyitása nélkül) beiktatott rövid
     * DoP/DSD csend, hogy a két független 1-bites sigma-delta bitfolyam határán ne legyen hallható pattanás.
     */
    static constexpr uint32_t kDsdSwitchSilenceMs = 60;
    /** Szünetkor 10 ms leúsztatás: clamp(sr / 100, 64, 8192) keret. */
    static constexpr uint32_t pauseFadeOutFrames(uint32_t sr) noexcept {
        return std::clamp<uint32_t>(sr / 100u, 64u, 8192u);
    }
    /** Folytatáskor (play() szünet után) 5 ms felúsztatás: clamp(sr / 200, 32, 4096) keret. */
    static constexpr uint32_t resumeFadeInFrames(uint32_t sr) noexcept {
        return std::clamp<uint32_t>(sr / 200u, 32u, 4096u);
    }
    /** A pause() legfeljebb ennyi ideig vár (zár nélkül) a halkítás lefutására, mielőtt lekapcsolja a kimenetet. */
    static constexpr uint32_t kPauseFadeTimeoutMs = 60;
    /**
     * A dekódoló szál időszeletelt töltése: egy körben legfeljebb ennyi ideig tölt a lejátszó zárja alatt (az éppen
     * futó adag még befejeződik), utána kFillYieldMs időre elengedi a zárat. Enélkül a valós időnél lassabb dekódolás
     * (túlterhelt gép) mellett a puffer soha nem telik meg, a zár soha nem szabadul fel, és megáll az állapot, a
     * szünet, a tekerés és a beállításváltás. Ha a puffer megtelik, a kör a szelet vége előtt véget ér (rendes gépen
     * ez a szokásos eset, ott nincs változás).
     */
    static constexpr uint32_t kFillSliceMs = 40;
    static constexpr uint32_t kFillYieldMs = 1;
    /**
     * Az előtöltés (megnyitás, tekerés, számváltás, újranyitás) időkorlátja: a hívó szál a zár alatt legfeljebb eddig
     * tölt (az éppen futó adag még befejeződik). Ha a puffer addig nem telik meg, a hívás visszatér, és a dekódoló szál
     * tölt tovább. Ahol a puffer ennél hamarabb megtelik (rendes gép), ott nincs változás.
     */
    static constexpr uint32_t kPrefillMaxMs = 500;
    /**
     * A zár elengedésének módja a szeletek között. false: a szál alszik (pontos időzítőjű rendszeren ez a legolcsóbb).
     * true: alvás helyett a szál a futási jogát adja át újra és újra, mert durva időzítőnél (Windows, alapból kb.
     * 15,6 ms) az 1 ms-os alvás a dekódolás idejének akár negyedét is elvinné. Alapérték: Windowson true, máshol false;
     * a teszt mindkét módot kipróbálja.
     */
    void setFillYieldSpin(bool spin) { fillYieldSpin_.store(spin, std::memory_order_relaxed); }
    /** Az új hangfolyam elején még hátralévő csend kerete (tesztekhez). */
    uint64_t leadInFrames() const { return leadIn_.load(); }
    /**
     * filterOnly (ha nem nullptr): „szűrő a DAC rátáján” kell-e – a felmintavételezés be van kapcsolva, a forrás PCM
     * (nem DSD / DoP), nincs megkerülés, a DAC a forrás mintavételét tudja, de nagyobbat nem (ok: "dac_unsupported"),
     * és a terhelés-tanácsadó felső korlátja a 2·srcRate köztes mintavételt megengedi. Ilyenkor a cél = srcRate, de a
     * lejátszó a felhasználó szűrőjével 2·srcRate-re, majd átlátszó lépéssel vissza alakít.
     */
    uint32_t decideTargetRate(uint32_t srcRate, bool bypassUpsample, bool isDsd, bool* filterOnly = nullptr) const;
    /** A mostani hangfolyam „szűrő a DAC rátáján” módban szól (két lépés, a kimenet = a forrás mintavétele). */
    bool isUpsampleFilterOnly() const {
        return !dopActive_.load() && upsampleActive_.load() && upsampleFilterOnly_.load();
    }
    /**
     * Célfüggvény a lánc előtti módosítás jelzéséhez (H4/b). A render() minden blokk végén meghívja (zár és foglalás
     * nélkül, közvetlenül a DSP-lánc process() hívása előtt).
     */
    using InputModifiedFn = void (*)(void* ctx, bool modified) noexcept;
    void setInputModifiedSink(InputModifiedFn fn, void* ctx) noexcept {
        inputModCtx_.store(ctx, std::memory_order_relaxed);
        inputModFn_.store(fn, std::memory_order_release);
    }
    /**
     * Célfüggvény az új szám jelzéséhez: a render() hívja, ha a kiadott blokkban egy szám legelső kerete van (megnyitás, kézi
     * váltás és folyamatos továbblépés; tekerés nem). Zár és foglalás nélkül, közvetlenül a DSP-lánc process() hívása előtt.
     */
    using TrackStartFn = void (*)(void* ctx) noexcept;
    void setTrackStartSink(TrackStartFn fn, void* ctx) noexcept {
        trackStartCtx_.store(ctx, std::memory_order_relaxed);
        trackStartFn_.store(fn, std::memory_order_release);
    }
    /** Igaz, ha a legutóbb render()-rel kiadott blokkban a jel a DSP-lánc előtt már módosult (zármentes). */
    bool isInputModifiedBeforeDsp() const noexcept { return preDspModified_.load(std::memory_order_relaxed); }

private:
    /**
     * A hallott szám újranyitása a mostani helyről (dsdOnly: csak DSD-fájlnál; a DoP-váltáshoz).
     * keepLeadOnRateChange: lásd reopenForSettings(). Igaz, ha a szám újra megnyílt.
     */
    bool reopenAudible(bool dsdOnly, bool keepLeadOnRateChange = false);
    /** A seek() törzse; settleLead: a tekerés után a hangfolyam eleji csend újraindul (kizárólagos módban). */
    void seekInternal(double seconds, bool settleLead);
    /** A pause() törzse; fadeOut=false szünetelő szám kimenet-újranyitása után azonnal visszaállítja a szünetet. */
    void pauseInternal(bool fadeOut);
    enum class FadeCmd : uint8_t { None = 0, FadeIn = 1, FadeOut = 2, Silence = 3 };
    /** Halkítási parancs élesítése az m_ zár alatt (a render() atomikusan, zár nélkül veszi át). */
    void armFadeLocked(FadeCmd cmd) noexcept;
    /** Az RT halkítási állapot teljes alaphelyzetbe állítása (új hangfolyam / out_->lock() alatt). */
    void resetFadeRtLocked() noexcept;
    /** Az audibleIsPlainFile() legutóbb látott értéke (ha a zár foglalt). */
    mutable std::atomic<bool> plainFileSeen_{false};
    /** A következő open() új hangfolyamot nyit (nem csak a számot cseréli) – a reopenOutput() kéri. */
    std::atomic<bool> forceNewStream_{false};
    /** A kimenet el van engedve (releaseOutput); a play() a reopenReleasedLocked()-dal nyitja újra. */
    std::atomic<bool> outputReleased_{false};
    std::atomic<bool> outputHeld_{false};   // az elengedés oka a hangerő-védelem (heldBack); csak outputReleased_ mellett számít
    /** Az elengedett kimenet újranyitása a mostani mintavétellel; false: nem nyílt meg (a lejátszó leáll). */
    bool reopenReleasedLocked();
    /** Egy szám az idővonalon (az idővonal a tekerés / megnyitás óta folyamatos, az első szám kereteiben indul). */
    struct Segment {
        std::shared_ptr<preload::TrackMemory> mem;    // a szám fájlja a memóriában (vagy épp töltődik)
        preload::Skip skip = preload::Skip::Direct;   // ha nincs mem: miért az eredetiről
        uint64_t bytes = 0;                 // a fájl mérete (csak bekapcsolt betöltésnél; 0: nem ismert)
        std::unique_ptr<AudioDecoder> dec;
        std::unique_ptr<dsd::DsdRawSource> dopRaw; // natív DSD (DoP) módban a nyers MSB-first DSD bájtforrás
        uint32_t dopRate = 0;               // DoP keret-mintavétel (pl. 176400 DSD64-nél)
        uint32_t dsdRate = 0;               // eredeti 1 bites DSD mintavétel (pl. 2822400)
        uint64_t dopTotal = 0;              // a fájl hossza DoP keretben (1 keret = 2 DSD bájt / csatorna)
        std::string dopFallback;            // ha a DoP nem nyitható, a visszalépés oka
        float gain = 1.0f;                  // ReplayGain (lineáris)
        std::string path, title, artId;
        std::string coverMime, cover;       // a mappa képe, ha a fájlba nincs borító ágyazva
        uint32_t channels = 0;
        uint64_t total = 0;                 // a fájl hossza keretben (0: ismeretlen)
        uint64_t start = 0;                 // az idővonalon az első kerete
        uint64_t end = UINT64_MAX;          // az idővonalon az utolsó utáni kerete (a dekódolás végén derül ki)
        uint64_t srcPos = 0;                // a dekóder helye a szám elejétől (a forrás, DoP-nál a DoP-folyam kereteiben)
        struct Jump { uint64_t at, start; };
        std::deque<Jump> jumps;             // részlet ismétlése: az idővonal at keretétől a szám eleje a start-ra esik
        uint64_t token = 0;
        bool bypassUpsample = false;
        bool fresh = true;                  // az első kerete még nem került a pufferbe (új szám jelzése)
    };

    /**
     * have: a szám már meglévő memóriája (pl. újranyitáskor). A betöltésre soha nem vár.
     * previous (csak a m_ alatt): az idővonal utolsó számának dekódere; ha a path ennek a folytatása ugyanabban a
     * fájlban (CUE), a szám a már megnyitott dekóderrel megy tovább (AudioDecoder::openNext).
     */
    std::unique_ptr<Segment> makeSegment(const std::string& path, std::string* error, uint64_t token, bool bypassUpsample,
                                         std::shared_ptr<preload::TrackMemory> have,
                                         AudioDecoder* previous = nullptr);
    /** Az idővonalon lévő szám memóriája, ha a path épp abból szól (a m_ alatt). */
    std::shared_ptr<preload::TrackMemory> memoryInUseLocked(const std::string& path) const;
    /** A felhasználói indítás előtti visszahívás futtatása a m_ zár nélkül. */
    std::string invokeBeforePlay();   // a setPlayGate válasza
    /** Belső megnyitás: runBeforePlay=false, ha szüneteltetett szám kimenetét nyitjuk újra. */
    bool openInternal(const std::string& path, std::string* error, uint64_t token, bool bypassUpsample, bool runBeforePlay);
    /** A kész szakasz lejátszása (open és openStream közös része). */
    bool openSegment(std::unique_ptr<Segment> seg, std::string* error);
    float gainFor(const TrackTags& t) const;
    void decodeLoop();
    // ---- a számok betöltése a memóriába (lásd a fájl elejét)
    void preloadLoop();
    /** A dekódoló szál, a m_ alatt: a szóló szám és a rá következő betöltésének kérése, illetve visszavonása. */
    void updatePreloadLocked();
    void postPreload(bool active, uint64_t afterToken, std::shared_ptr<preload::TrackMemory> cur);
    /** Új szám memóriája (a hely lefoglalása és a betöltés a betöltő szálé); nullptr: nem fér be (why: az ok). */
    std::shared_ptr<preload::TrackMemory> newMemory(const std::string& path, uint64_t bytes, preload::Skip& why);
    /** A következő számként betöltött (vagy épp töltődő) memória átvétele várakozás nélkül; nullptr: nincs. */
    std::shared_ptr<preload::TrackMemory> takePreload(const std::string& path);
    std::string preloadTarget(uint64_t afterToken);
    void dropPreloadLocked();   // a preMu_ alatt
    // csak a betöltő szál:
    /** A következő szám kiválasztása és előkészítése (méret, borító); a preMu_ zárat közben elengedi. */
    void pickNextMemory(std::unique_lock<std::mutex>& lk, uint64_t gen);
    /** A szóló, majd a következő szám egy betöltési lépése. false: most nincs teendő. */
    bool loadStep(std::unique_lock<std::mutex>& lk, uint64_t gen);
    /** Igaz, ha a mostani szám végéig már csak annyi idő van, amennyi a következő elejének betöltéséhez biztonsággal kell. */
    bool nextIsUrgent() const;
    /** Kevés szabad memóriánál előbb a következő, aztán a szóló szám memóriája szabadul fel. */
    void relieveMemory(std::unique_lock<std::mutex>& lk);
    /** A betöltött számok rögzítése vagy feloldása a setMemoryLock() szerint. */
    void syncMemoryLocks(std::unique_lock<std::mutex>& lk);
    void lockRingLocked();     // a hangpufferé, a m_ alatt
    void unlockRingLocked();
    void readSchedRT() noexcept;   // a hangszálon
    void stopLocked();
    void seekLocked(uint64_t frame, bool settleLead = false);
    /** Az idővonal t kerete a számon belül hányadik (részlet ismétlésénél a varratok szerint). */
    static uint64_t trackFrame(const Segment& s, uint64_t t);
    /** Van-e ismétlendő részlet ebben a számban; in, out: a két pont keretben, a rate mintavételen. */
    bool loopFramesLocked(const Segment& s, uint32_t rate, uint64_t& in, uint64_t& out) const;
    bool loopIsForLocked(const Segment& s) const { return loopA_ >= 0.0 && s.token == loopToken_ && s.path == loopPath_; }
    /**
     * A következő adag a dekódertől a decodeBuf_-ba; a B pontnál átvezetés, és a dekóder A-ra áll (*jumped; *in: az A kerete).
     * *exact: az adag pontos mintái a decodeWide_-ban vannak, és a decodeBuf_ ezek float-ra kerekítettje.
     */
    size_t readPcmLocked(Segment& s, bool* jumped, uint64_t* in, bool* exact);
    /** Széles forrás, amelynek a mintái pontosan jutnak a gyűrűig: nem élő folyam, nincs lekeverés, ReplayGain, átalakított mintavétel. */
    bool plainWideLocked(const Segment& s) const;
    /** A pontos minták a gyűrűbe, a w kerettől; jelölni a hívó dolga (kFrameExact), a wr_ léptetése előtt. */
    void writeWideLocked(uint64_t w, size_t frames, uint32_t channels);
    /** A széles gyűrű elengedése; csak zárt kimenetnél. */
    void dropWideRingLocked();
    /** Új hangfolyam az első szakasszal (megnyitás, illetve eltérő mintavételű / módú következő szám). */
    bool startStreamLocked(std::unique_ptr<Segment> seg, std::string* error, bool modeChanged = false);
    /** Új szám a meglévő hangfolyamon (azonos mintavétel, kizárólagos mód); streamStopped: a kimenet állt. */
    void replaceTrackLocked(std::unique_ptr<Segment> seg, bool streamStopped);
    /**
     * Dekódolás a puffer szabad részébe; false: az idővonal vége (nincs több azonos mintavételű szám).
     * Minden hívás mér (U2), az indításkori előtöltés is: a decoderCpuMeter_ szakaszonként a HÍVÓ szál CPU-óráját
     * olvassa (beginSpan / endSpan ugyanazon a szálon), így a vezérlő szálon futó előtöltés is helyesen könyvelődik.
     * A hívások az m_ zár alatt sorban futnak.
     * sliceEnd / sliceExpired: ha a puffer a sliceEnd időpontig nem telt meg, a függvény a következő adag előtt
     * visszatér, és *sliceExpired igaz lesz (van még tölteni való). A dekódoló szál kFillSliceMs-os szeletekkel hívja,
     * az előtöltés a prefillLocked()-on át kPrefillMaxMs korláttal.
     */
    bool fillLocked(std::chrono::steady_clock::time_point sliceEnd, bool* sliceExpired);
    /** Előtöltés a vezérlő szálon (megnyitás, tekerés, számváltás): a puffer megteltéig, de legfeljebb kPrefillMaxMs-ig. */
    /** Új szám jelzése: a most írt [w, w + written) keretek között kezdődő számok első kerete (kFrameTrackStart). */
    void markTrackStartsLocked(uint64_t w, size_t written);
    void prefillLocked();
    /** Elengedett DSD-szám folytatása, ha a DSD már nem szólhat natívan (dopAllowed): PCM-ben, ugyanonnan. Hamis: nem szól. */
    bool reopenReleasedAsPcmLocked();
    /** A fájl végén: a következő szám a sorból (azonos mintavételnél a szakaszok végére, különben a pending_-be). */
    bool appendNextLocked();
    /** A ténylegesen hallott pozíció keretben: a tekerés helye + a kimenet által már megszólaltatott rész. */
    uint64_t audibleFrame() const;
    /** A hallott szakasz indexe a segs_-ben. */
    size_t audibleIndexLocked() const;
    const Segment* audibleLocked() const;

    std::unique_ptr<PlayerOutput> out_;
    mutable std::mutex beforePlayMu_;
    BeforePlayCallback beforePlay_;
    std::function<std::string()> playGate_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread thread_;
    bool quit_ = false;
#if defined(_WIN32)
    std::atomic<bool> fillYieldSpin_{true};    // lásd setFillYieldSpin()
#else
    std::atomic<bool> fillYieldSpin_{false};
#endif

    std::deque<Segment> segs_;             // elöl a hallott (vagy korábbi), hátul a dekódolás alatt álló szám
    std::unique_ptr<Segment> pending_;      // a következő szám eltérő mintavétellel: a mostani vége után indul
    double loopA_ = -1.0, loopB_ = -1.0;    // részlet ismétlése (a m_ alatt), és hogy melyik számé
    uint64_t loopToken_ = 0;
    std::string loopPath_;
    std::vector<float> loopBuf_;            // az A pont előtti rész az átvezetéshez
    NextProvider next_;
    uint32_t rate_ = 0;
    std::vector<float> decodeBuf_;
    std::vector<double> decodeWide_;

    // gyűrűpuffer (sztereó keretek); írás: dekódoló szál, olvasás: kimenet szála
    std::vector<float> ring_;
    std::vector<uint8_t> modRing_;          // keretenkénti jelzők: kFrameModified, kFrameTrackStart
    static constexpr uint8_t kFrameModified = 1u;     // H4/b: a jel a DSP-lánc előtt már módosult
    static constexpr uint8_t kFrameTrackStart = 2u;   // egy szám legelső kerete
    static constexpr uint8_t kFrameExact = 4u;        // a wideRing_ ugyanezen helyén a keret pontos mintái állnak
    /**
     * Széles forrásnál a float gyűrű mellett a pontos minták, ugyanazokkal a helyekkel. A dekódoló oldal (az m_ alatt) foglalja le az
     * első ilyen adagnál, és egy hangfolyamon belül nem mozdítja el; nem széles forrásnál üres.
     *
     * Átadás a hangszálnak, zár nélkül: az író előbb a mintákat (első alkalommal magát a foglalást is), utána a modRing_ jelzőjét írja,
     * és csak ezután lépteti a wr_-t (release). A hangszál a wr_-t olvassa először (acquire), és a wideRing_-hez csak a [rd_, wr_)
     * olyan kereténél nyúl, amelyen ott a kFrameExact: ami azt megelőzte, azt mind látja. Visszafelé ugyanígy: a rd_-t (release) csak
     * azután lépteti, hogy a mintákat a kimenet pufferébe másolta, az író pedig csak az így elengedett (acquire) helyekre ír.
     */
    std::vector<double> wideRing_;
    std::atomic<TrackStartFn> trackStartFn_{nullptr};
    std::atomic<void*> trackStartCtx_{nullptr};
    std::atomic<bool> preDspModified_{false};
    std::atomic<InputModifiedFn> inputModFn_{nullptr};
    std::atomic<void*> inputModCtx_{nullptr};
    void reportInputModified(bool modified) noexcept {
        preDspModified_.store(modified, std::memory_order_relaxed);
        if (const InputModifiedFn fn = inputModFn_.load(std::memory_order_acquire))
            fn(inputModCtx_.load(std::memory_order_relaxed), modified);
    }
    std::vector<int32_t> dopRing_;          // DoP módban: sztereó 24 bites DoP szavak (32 bites egészben)
    std::vector<uint8_t> dopRawBuf_;        // nyers DSD bájtok (interleaved)
    std::vector<uint8_t> dopPackBuf_;       // csatornánként 2 egymást követő DSD bájt a packDopFrames számára
    std::vector<int32_t> dopFrameBuf_;      // ideiglenes DoP keretpuffer
    uint8_t dopPhase_ = 0;                  // a dekóder DoP-jelölő fázisa (0 -> 0x05, 1 -> 0xFA)
    uint8_t dopRenderPhase_ = 0;            // a kimeneti szál DoP-jelölő fázisa (folytonos csend/keret váltakozás)
    size_t ringFrames_ = 0;
    std::atomic<uint64_t> wr_{0}, rd_{0};
    std::atomic<bool> eof_{false}, finished_{false};
    // A szám vége felmintavételezéskor: a libsoxr szűrőjét több lépésben ürítjük, mindig csak annyit, amennyi a
    // gyűrűben elfér (hosszú szűrőnél, pl. a Referencia előbeállításnál, a visszatartott rész 1 s-nál is több lehet)
    std::atomic<bool> draining_{false};
    std::atomic<uint64_t> played_{0};   // a kimenetnek átadott keretek (a fájl elejétől számolva)
    std::atomic<uint64_t> base_{0};     // az utolsó tekerés (vagy a megnyitás) helye
    /** Az állapot, és hogy mikor hagyta abba a lejátszást; így senkinek nem kell időnként ránéznie. */
    class StateBox {
    public:
        State load(std::memory_order o = std::memory_order_seq_cst) const noexcept { return s_.load(o); }
        void store(State s, std::memory_order o = std::memory_order_seq_cst) noexcept {
            if (s != State::Playing && s_.load(std::memory_order_relaxed) == State::Playing) left_.store(now(), std::memory_order_relaxed);
            s_.store(s, o);
        }
        StateBox& operator=(State s) noexcept { store(s); return *this; }
        std::chrono::milliseconds sincePlaying() const noexcept {
            if (s_.load() == State::Playing) return std::chrono::milliseconds(0);
            const int64_t t = left_.load(std::memory_order_relaxed);
            return t < 0 ? std::chrono::milliseconds::max() : std::chrono::milliseconds(now() - t);
        }

    private:
        static int64_t now() noexcept {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }
        std::atomic<State> s_{State::Idle};
        std::atomic<int64_t> left_{-1};
    };
    StateBox state_;
    std::atomic<int> rgMode_{0};
    std::atomic<float> rgPreampDb_{0.0f};
    std::atomic<bool> rgPreventClip_{true};
    // Betöltés a memóriába. preMu_ védi a kérést és az eredményt; a preProviderMu_ alatt fut a sor lekérdezése.
    std::atomic<bool> preload_{false};
    std::atomic<bool> preAsked_{false};      // a mostani szám betöltése már kérve (a sor változása törli)
    bool prePosted_ = false;                 // van élő kérés a betöltő szálnál (csak a dekódoló szál használja)
    std::atomic<size_t> ringCap_{0};         // a gyűrű mérete a betöltő szálnak
    std::atomic<double> remainSec_{0.0};     // ennyi idő van még a dekódolt szám végéig (0: nem ismert)
    std::mutex preProviderMu_;
    PreloadProvider preProvider_;
    std::mutex preMu_;
    std::condition_variable preCv_;
    std::thread preThread_;                  // az első setPreload(true) indítja
    bool preQuit_ = false;
    bool preActive_ = false;                 // kell-e tölteni
    uint64_t preAfter_ = 0;                  // e jelű szám után következőt
    uint64_t preGen_ = 0;                    // a kérés sorszáma: a változása ébreszti és szakítja meg a betöltést
    enum class PreState : uint8_t { None, Loading, Done, Failed };
    PreState preState_ = PreState::None;     // a következő számé
    std::string prePath_;
    std::shared_ptr<preload::TrackMemory> preCur_, preMem_;   // a szóló és a következő szám
    // Minden élő memória: az utolsó hivatkozást a betöltő szál engedi el, így a nagy területek felszabadítása sem a vezérlést,
    // sem a dekódolást nem tartja fel
    std::vector<std::shared_ptr<preload::TrackMemory>> memAll_;
    preload::Options preOpt_;
    const std::shared_ptr<preload::Budget> memBudget_ = std::make_shared<preload::Budget>();
    double preSpeed_ = 0.0;                                   // csak a betöltő szál: a legutóbb mért olvasási sebesség (bájt/s)
    std::chrono::steady_clock::time_point preMemCheck_{};     // csak a betöltő szál
    std::atomic<bool> memLock_{false};
    bool preLockDirty_ = false;                               // a preMu_ alatt: a memLock_ változott
    void* ringLockPtr_ = nullptr;                             // a m_ alatt: a rögzített hangpuffer
    size_t ringLockBytes_ = 0;
    size_t wideLockBytes_ = 0;                                // a wideRing_-é (0: nincs rögzítve)
    std::atomic<bool> schedAsk_{true};
    std::atomic<uint32_t> sched_{0};                          // a hangszál írja: Kind és a prioritás (<< 8)
    uint64_t preGrowGen_ = 0;                                 // csak a betöltő szál: ennél a kérésnél már próbálta bővíteni
    std::atomic<bool> dsdDop_{false};
    std::atomic<bool> dopActive_{false};
    std::atomic<uint32_t> dopDsdRate_{0};
    std::string dopFallback_;
    // kattanásmentes váltás (lásd kRateSettleMs): a hátralévő és az összes csend a hangfolyam elején
    std::atomic<uint64_t> leadIn_{0}, leadTotal_{0};
    // Szünetkori 10 ms halkítás és folytatáskori 5 ms felúsztatás (zár- és foglalásmentes RT átadás)
    std::atomic<FadeCmd> fadeCmd_{FadeCmd::None};
    std::atomic<uint32_t> fadeCmdGen_{0};
    std::atomic<uint32_t> fadeInLen_{240};
    std::atomic<uint32_t> fadeOutLen_{480};
    std::atomic<bool> fadeOutDone_{true};
    std::atomic<bool> pausePending_{false};
    uint64_t pauseWaitEpoch_ = 0;   // az m_ zár alatt nő minden vezérlőműveletnél
    // Csak a render() (vagy zárt kimenet / out_->lock()) olvassa és írja:
    uint32_t rtFadeGen_ = 0;
    FadeCmd rtFadeMode_ = FadeCmd::None;
    uint32_t rtFadeLen_ = 1;
    uint32_t rtFadeRem_ = 0;
    float rtGain_ = 1.0f;

    // Felmintavételezés belső állapota és átalakító motorja
    audioopt::AudioOptions upsampleOpts_;
    std::atomic<OpenOptions> openOptions_{OpenOptions{}};
    static_assert(std::atomic<OpenOptions>::is_always_lock_free);
    bool upsampleEnabled_ = false;
    std::atomic<bool> upsampleActive_{false};
    std::atomic<uint32_t> upsampleSrcRate_{0};
    std::atomic<uint32_t> upsampleTargetRate_{0};
    std::atomic<bool> upsampleFilterOnly_{false};   // szűrő a DAC rátáján (lásd decideTargetRate)
    mutable std::string upsampleReason_{ "off" };
    UpsampleEngine upsampler_;
    // A sor a szűrő kiürítése közben változott (dropPrefetched): a kiürítés végén a sort újra meg kell kérdezni,
    // különben a most hozzáadott szám kimaradna. A félbehagyott kiürítés a szám végét vágná le. (m_ alatt)
    bool askAfterDrain_ = false;
    std::vector<float> upsampleOutBuf_;
    std::atomic<int> upsampleThreadsUsed_{1};
    // Futó adatfolyam visszaolvasható beállításai (írja: startStreamLocked/stopLocked; olvassa: figyelő szál / vezérlés)
    std::atomic<int> engineInUse_{-1};
    std::atomic<int> precisionInUse_{0};
    std::atomic<uint32_t> targetRateInUse_{0};
    std::atomic<uint64_t> settleEpoch_{0};   // lásd settleEpoch(); írja: startStreamLocked / replaceTrackLocked / seekLocked
    std::atomic<uint64_t> underruns_{0};
    // A dekódolás halmozott CPU-mérője (írja: fillLocked() az m_ zár alatt, a decodeLoop() szálán és az előtöltésnél a
    // vezérlő szálon; olvassa: figyelő szál / hibajelentés)
    load::PlatformThreadCpuMeter decoderCpuMeter_;
    std::atomic<int> coreWanted_{-1};    // a beállítás szerint kért mag (-1: nincs rögzítés)
    std::atomic<int> coreApplied_{-1};   // a dekóder-szálon ténylegesen beállított mag
    std::vector<float> stereoMixBuf_;
};

} // namespace ee_analyzer::player
