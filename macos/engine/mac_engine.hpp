#pragma once
/**
 * @file mac_engine.hpp
 * @brief Aqulify motor macOS-re (Core Audio).
 *
 * A rendszerhang forrása:
 *   - Core Audio Tap (macOS 14.2+): az összes alkalmazás hangja (a saját folyamatunk nélkül), az eredeti
 *     kimenet némítva, amíg a motor olvassa; illesztőprogram nem kell, csak a rendszerhang-rögzítési engedély;
 *   - BlackHole (régebbi macOS, vagy ha a Tap nem engedélyezett): a rendszer kimenete a BlackHole 2ch virtuális
 *     eszköz, a motor annak bemenetéről olvas.
 * Mindkét esetben egy privát aggregált eszköz készül (fő eszköz: a valódi kimenet, mellette a forrás
 * sodródás-kiegyenlítéssel), így egyetlen IOProc olvas és ír, közös órajellel. A feldolgozás a közös
 * AetherChain (ugyanaz, mint Linuxon és Windowson).
 *
 * A beépített lejátszó hangja: BlackHole módban a motoron megy át; a tapből viszont a saját folyamat ki van zárva, ezért
 * ott (és ha a motornak nincs működő forrása) a lejátszó a saját láncát futtatja (playerChain). A rendszerhang és a lejátszó ilyenkor két külön láncon és
 * két külön limiteren megy, a két jelet a rendszer keverője adja össze.
 *
 * Több kimenet (2–4 hangkártya): a további kimeneti eszközök is az aggregált eszközbe kerülnek (sodródás-
 * kiegyenlítéssel, a Core Audio saját újramintavételezésével), így ugyanaz az IOProc írja őket, közös órán.
 * A DSP a MultiOutputEngine (független zónák vagy aktív keresztváltó), az 1. kimenet a fő lánc.
 */
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "aether_chain.hpp"
#include "audio_options.hpp"
#include "io_start_guard.hpp"
#include "live_source.hpp"
#include "live_upsample_bridge.hpp"
#include "multi_output_config.hpp"
#include "param_block.hpp"
#include "rt_load_stats.hpp"
#include "shared_player_dsp.hpp"
#include "tap_ring.hpp"
#include "thread_cpu_clock.hpp"
#include "watchdog.hpp"

namespace ee_analyzer::mac {

enum class Source { None, ProcessTap, BlackHole };
/** Miért nem fut a feldolgozás (a felület ennek megfelelő útmutatót mutat). */
enum class Problem { None, Permission, NoSource, Device };

struct OutputDevice {
    std::string uid, name;
    bool isDefault = false;
    /** Nyelvfüggetlen fajta a felület feliratához: "usb", "hdmi", "bluetooth" vagy üres (beépített és egyéb). */
    std::string kind;
};

class Engine {
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    AetherChain chain;
    StereoTapRing<65536> visualizerTap;
    ParamBlock params;

    /** Indítás (aszinkron, a motor saját sorában; a rendszerhang-engedély kérése is itt történik). */
    void start();
    /** Újrapróbálás, ha nem fut (pl. a felhasználó közben engedélyt adott, vagy telepítette a BlackHole-t). */
    void retry();
    /**
     * Leállítás (szinkron): BlackHole módban a rendszer kimenete visszaáll az eredeti eszközre. maxSec > 0: legfeljebb eddig
     * vár a motor sorára. false: a sor nem végzett (egy Core Audio-hívás beragadt vagy lassú), és a leállítás bármikor
     * később is lefuthat, ezért ilyenkor az Engine nem szűnhet meg: a hívónak _exit()-tel kell kilépnie.
     */
    bool stop(double maxSec = 0.0);
    /**
     * A motor egy lépése 10 s óta tart, és közben nincs feldolgozás. A felületnek szól; az őrszem már 5 s után naplóz
     * (queue_watch.hpp). Ha a lépés mégis befejeződik, magától megszűnik.
     */
    bool stalled() const;

    /** A kimeneti eszközök (BlackHole és a saját aggregált eszköz nélkül). */
    std::vector<OutputDevice> outputDevices() const;
    /** A választott kimenet ("" = a rendszer alapértelmezettje), és amin most szól. */
    std::string selectedOutputUid() const;
    std::string activeOutputUid() const;
    std::string activeOutputName() const;
    /** Kimenet választása (UID, vagy "" = a rendszer alapértelmezettje); az aggregált eszköz újraépül. */
    void setOutput(const std::string& uid);

    /**
     * Több kimenet: a beállítás és a 2–4. kimenet eszközének UID-je (üres: nincs). Eszközváltozásnál az aggregált
     * eszköz újraépül; DSP-változásnál csak a hangszál kapja meg az új beállítást.
     */
    void setMultiOutput(const multiout::MultiConfig& cfg, const std::array<std::string, 3>& targetUids);
    /** A 2–4. kimenet állapota JSON-ként: [{"output","target","streaming","underruns"}…]. */
    std::string multiStatusJson() const;
    /** A k-adik kimenet (1–3) saját lánca (pl. impulzusválasz egy zónának). */
    AetherChain& zoneChain(int k);

    /**
     * Az élő út (rendszerhang, zónák) késési korlátja be / ki (Hangminőség M1b; bármely szálról, futás közben is). A
     * döntés a hangforrás szerint születik (livesrc::SourceCap, main.mm).
     */
    void setLiveCapEnabled(bool on);
    /**
     * A most hangot adó más programok (macOS 14.2-től; saját szálról hívandó, Core Audio-lekérdezés). A rendszer csak
     * azt mondja meg, hogy a folyamat kimenete fut-e, a szintet nem: a futó, de néma kimenet is szólónak számít.
     * @return false: ezen a rendszeren nincs felismerés, vagy a lekérdezés nem sikerült.
     */
    static bool readLiveSources(std::vector<livesrc::Source>& out);
    /** Rendszerhang-felmintavételezés beállításai (bármely szálról; szükség esetén újraépíti az IO-t). */
    void setLiveUpsampleOptions(const audioopt::AudioOptions& opts);
    /**
     * A legutóbb alkalmazott fokozat (ParamData::qualityTier; bármely szálról). A híd a Legjobb fokozat hosszú szűrője
     * helyett a Lineárist futtatja, ha az élő korlát módja nem „Mindig hosszú” (liveq::liveUsesFastFilter).
     */
    void setLiveQualityTier(int32_t tier);
    /** Aktív-e a saját motoros (libsoxr / Aqulify FFT64) rendszerhang-felmintavételezés. */
    bool liveUpsampleActive() const;
    /** A saját motoros élő felmintavételező híd állapota (szálbiztos). */
    livebridge::BridgeStatus liveUpsampleStatus() const;
    /** Az élő felmintavételezés utolsó oka/státusza (pl. "off", "dac_unsupported", ""). */
    std::string liveUpsampleReason() const;

    /**
     * Pufferméret (mintában, 0: a rendszer alapértéke): az aggregált eszköz IO-puffere (kAudioDevicePropertyBufferFrameSize,
     * az eszköz által engedett tartományba igazítva). Az IOProc folyamatosan fut, így a hangkártya nem alszik el.
     */
    void setBufferFrames(uint32_t frames);
    /** A ténylegesen beállított IO-puffer mintában (0: még nincs eszköz). */
    uint32_t bufferFrames() const { return ioFrames_.load(); }
    /** A feldolgozás átlagos terhelése a puffer idejéhez képest (0–1), a csúcs az előző lekérdezés óta, a túllépések. */
    float dspLoad() const { return loadAvg_.load(std::memory_order_relaxed); }
    float takeDspPeak() { return loadPeak_.exchange(0.0f, std::memory_order_relaxed); }
    uint32_t overruns() const { return overruns_.load(std::memory_order_relaxed); }

    // Túlterhelés-figyelő (1m): halmozott mérőszámok a közös figyelőnek (load_watcher.hpp); az olvasás nem nulláz.
    /**
     * T3: elkésett hangperiódusok, két forrásból: az IOProc feldolgozása tovább tartott a puffer idejénél (faliórával,
     * mint az `overruns`), és a Core Audio saját túlterhelés-jelzése az aggregált eszközön
     * (kAudioDeviceProcessorOverload). Ugyanaz az esemény mindkettőben megjelenhet; a figyelő a T3-at ütemenként
     * igen / nem alapon nézi (rt_load_stats.hpp, hasT3), ezért a kettős számlálás nem torzít.
     */
    uint64_t lateAudioPeriods() const noexcept { return lateAudioPeriods_.load() + processorOverloads_.load(); }
    /** Ebből a Core Audio túlterhelés-jelzései (hibajelentéshez). */
    uint64_t processorOverloads() const noexcept { return processorOverloads_.load(); }
    /** A hangszál (IOProc: a DSP-lánc a rendszerhangon és a zónákon) CPU-ideje és hangideje. */
    load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept { return rtCpuMeter_.snapshot(); }
    /** A rendszerhang-felmintavételező híd számlálói, szálpárjának CPU-ideje, szálszáma és pontossága (szálbiztos). */
    load::BridgeCountersSnapshot liveBridgeLoadCounters() const noexcept;
    load::ThreadPairCpuSnapshot liveBridgeCpuSnapshot() const noexcept;
    int liveBridgeThreadsInUse() const noexcept;
    int liveBridgePrecisionInUse() const noexcept;
    /** A 2–4. kimenet láncainak segédszál-leállásai és tartalék módja (a fő lánc a `chain`). */
    uint64_t zoneHelperStops() const noexcept;
    bool zoneHelperFallbackActive() const noexcept;
    /**
     * Minden újraépítés elején és a sikeres IO-indításkor nő (eszköz- vagy rátaváltás, a 2–4. kimenet változása, #116
     * újrapróba): a figyelő beállási kulcsába kerül, hogy az újraépítés körüli másodpercek mérése ne számítson. Külön
     * ébredés-kezelő nincs: az ébredés csak akkor számít, ha a Core Audio eseménye újraépítést indít.
     */
    uint64_t buildEpoch() const noexcept { return buildEpoch_.load(std::memory_order_relaxed); }

    /**
     * A kimeneti eszköz hangereje (0–1, a Core Audio skálája, mint a menüsor hangerő-szabályzójáé) és némítása.
     * false: az eszköznek nincs állítható hangereje. level < 0 / mute < 0: az adott érték nem változik.
     */
    bool outputVolume(float& level, bool& muted) const;
    void setOutputVolume(float level, int mute);

    /**
     * Fusson-e a lejátszó saját lánca a megosztott kimeneten (shared_player_dsp.hpp). A motor sora írja, amint a forrás
     * eldőlt; a lejátszó hangszála blokkonként olvassa. Újraépítés közben az előző érték marad: a motor addig semmit nem
     * dolgoz fel. BlackHole módra váltáskor a lánc még azelőtt leáll, hogy a rendszer kimenete a BlackHole lenne, így a
     * lejátszó hangja kétszer nem mehet át láncon.
     */
    player::PlayerChainGate& playerChain() noexcept { return playerChain_; }
    Source source() const { return source_.load(); }
    /** A forrás neve a felületnek ("Core Audio Tap", "BlackHole 2ch", vagy üres). */
    std::string sourceName() const;
    Problem problem() const { return problem_.load(); }
    /** Problem::Permission esetén: a mikrofonengedély hiányzik (különben a rendszerhang-felvételé). */
    bool micPermissionMissing() const { return problem_.load() == Problem::Permission && micProblem_.load(); }
    bool processing() const { return processing_.load(); }
    uint32_t sampleRate() const { return sampleRate_.load(); }

    /**
     * A kimenet diagnosztikája a hibajelentés állapotfájljába (io_start_guard.hpp, OutputDiag): JSON-mezők vezető
     * vesszővel. Pillanatkép a felépítéskor és az indítás-ellenőrzéskor (nem változik másodpercenként, így az
     * állapotfájl nem íródik feleslegesen). Bármely szálról hívható.
     */
    std::string outputDiagJson(bool playerExclusive) const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
    std::atomic<Source> source_{Source::None};
    std::atomic<Problem> problem_{Problem::None};
    std::atomic<bool> micProblem_{false};
    player::PlayerChainGate playerChain_;
    std::atomic<bool> processing_{false};
    // Őrszem (beépített hibajelentés): a motor IOProc-ja a feldolgozás alatt folyamatosan fut, így csak ekkor várunk
    // jelzést (mint Linuxon a pw-output). Kivétel: tapnél, ha más program nem szól, a Core Audio nem hívja (nem
    // beragadás). A jelzőt a motor sora írja; a visszahívás csak időbélyeget ír.
    std::atomic<bool> ioExpected_{false};
    aq::wd::Heartbeat outputHeartbeat_{ "mac-output", &ioExpected_ };
    // Az IOProc hívásszáma (csak relaxed fetch_add a valós idejű szálon): az indítás-felügyelet ebből látja, hogy a
    // Core Audio egyáltalán hívja-e a visszahívást (hibajelentés #116)
    std::atomic<uint64_t> ioCalls_{0};
    std::atomic<uint32_t> sampleRate_{48000};
    std::atomic<uint32_t> wantFrames_{0}, ioFrames_{0};
    std::atomic<float> loadAvg_{0.0f}, loadPeak_{0.0f};
    std::atomic<uint32_t> overruns_{0};
    load::AtomicCounter lateAudioPeriods_;     // T3: írja az IOProc; olvassa a figyelő szál / hibajelentés
    load::AtomicCounter processorOverloads_;   // T3: írja a motor sora (a túlterhelés-jelzés figyelője)
    load::PlatformThreadCpuMeter rtCpuMeter_;  // írja az IOProc (egy-olvasásos mód, J1); olvassa a figyelő szál
    std::atomic<uint64_t> buildEpoch_{0};      // írja a motor sora (rebuild); olvassa a figyelő szál
    friend struct Impl;
};

} // namespace ee_analyzer::mac
