// A lejátszó saját lánca a megosztott kimenetben (shared_player_dsp.hpp, macOS), a valódi FilePlayer + ChainPlayerDsp +
// SharedPlayerDsp úton, hangeszköz nélkül. A próba-kimenet a macos/engine/player_output_coreaudio.hpp visszahívását követi
// (render, szünetben renderIdle, tekeréskor flush), a Core Audio változó blokkméretével is.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "chain_player_dsp.hpp"
#include "file_player.hpp"
#include "player_output_select.hpp"
#include "room/measure_bypass.hpp"
#include "shared_player_dsp.hpp"
#include "test_tmpdir.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::player;
using aqulify::room::MeasureBypass;
using aqulify::room::measureBypassParams;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; std::printf("  [HIBA] " __VA_ARGS__); } else { std::printf("  [OK]   " __VA_ARGS__); } std::printf("\n"); } while (0)

// Foglalásszámláló a hangszál hívásaihoz (csak a bekapcsolt szálon számol)
static thread_local volatile bool g_trackAlloc = false;
static std::atomic<uint64_t> g_allocs{0};
void* operator new(std::size_t size) {
    if (g_trackAlloc) g_allocs.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static constexpr double kPi = 3.14159265358979323846;
static constexpr uint32_t kSr = 48000;

static double toneAmp(const std::vector<float>& x, size_t ch, size_t from, size_t n, double f) {
    std::complex<double> acc(0, 0);
    for (size_t i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n - 1));
        acc += w * x[(from + i) * 2 + ch] * std::polar(1.0, -2 * kPi * f * static_cast<double>(i) / kSr);
    }
    return 2.0 * std::abs(acc) / (static_cast<double>(n) * 0.5);
}

static void writeWav(const std::string& path, const std::vector<float>& x) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = static_cast<uint32_t>(x.size() * 4);
    f.write("RIFF", 4); u32(36 + data); f.write("WAVEfmt ", 8); u32(16); u16(3); u16(2); u32(kSr);
    u32(kSr * 8); u16(8); u16(32); f.write("data", 4); u32(data);
    f.write(reinterpret_cast<const char*>(x.data()), data);
}

/** A Core Audio megosztott kimenet próbamása: ugyanazok a SharedPlayerDsp-hívások, a visszahívás helyett pull(). */
class SharedOut : public PlayerOutput {
public:
    SharedOut(ExclusiveDsp* dsp, PlayerChainGate* gate) { shared.attach(dsp, gate); }
    ~SharedOut() override { close(); }
    bool open(uint32_t sr, RenderFn r, std::string*) override {
        close();
        render_ = std::move(r);
        rate = sr;
        active_ = false;
        consumed_ = 0;
        shared.open(sr, 4096);
        return true;
    }
    void close() override {
        shared.close();
        std::lock_guard<std::mutex> lk(m_);
        render_ = nullptr;
    }
    void setActive(bool a) override { active_ = a; }
    void lock() override { m_.lock(); }
    void unlock() override { m_.unlock(); }
    void flush() override { consumed_ = 0; shared.flush(); }
    uint64_t consumedFrames() const override { return consumed_.load(); }
    uint64_t dspLatencyFrames() const override { return shared.latencyFrames(); }
    bool startDspPauseFade(uint32_t sr) override { return active_.load() && shared.startPauseFade(sr); }
    bool dspPauseFadeDone() const override { return !active_.load() || shared.pauseFadeDone(); }
    void clearDspPauseFade() override { shared.clearPauseFade(); }

    /** Egy visszahívás. true: a lejátszó mintái mentek ki (nem szünet). */
    bool pull(float* out, size_t n) {
        std::lock_guard<std::mutex> lk(m_);
        if (active_.load() && render_) {
            g_trackAlloc = true;
            shared.render(out, n, render_);
            g_trackAlloc = false;
            consumed_ += n;
            return true;
        }
        consumed_ += shared.renderIdle(out, n);
        return false;
    }
    SharedPlayerDsp shared;
    uint32_t rate = 0;

private:
    std::mutex m_;
    RenderFn render_;
    std::atomic<bool> active_{false};
    std::atomic<uint64_t> consumed_{0};
};

struct Rig {
    PlayerChainGate gate;
    std::unique_ptr<ChainPlayerDsp> dsp;
    SharedOut* out = nullptr;
    std::unique_ptr<FilePlayer> player;
    explicit Rig(const ParamData& pd) : dsp(std::make_unique<ChainPlayerDsp>(pd)) {
        want(true);
        out = new SharedOut(dsp.get(), &gate);
        player = std::make_unique<FilePlayer>(std::unique_ptr<PlayerOutput>(out));
        player->setInputModifiedSink(   // mint a macos/app/main.mm
            [](void* ctx, bool m) noexcept { static_cast<ChainPlayerDsp*>(ctx)->setInputModified(m); }, dsp.get());
    }
    ~Rig() { player.reset(); }
    /** Tap (a lánc fut) vagy BlackHole (nem fut). Várakozás nélkül: ha itt nincs külön hangszál, nem lenne kire várni. */
    void want(bool on) { gate.publish(on ? EngineFeed::Tap : EngineFeed::BlackHole, 1, 0); }
    /** frames keret, a blockAt(k) blokkméretekkel; a lánc háttérszálát az első blokkok után megvárja. */
    template <class BlockAt>
    std::vector<float> runWith(size_t frames, BlockAt&& blockAt) {
        std::vector<float> all(frames * 2);
        size_t pos = 0;
        for (size_t k = 0; pos < frames; ++k) {
            const size_t n = std::min<size_t>(blockAt(k), frames - pos);
            waitBuffered(n + 4096);
            if (!out->pull(all.data() + pos * 2, n)) break;
            pos += n;
            if (k < 6) dsp->waitWorkerIdle(5000);
        }
        all.resize(pos * 2);
        return all;
    }
    std::vector<float> run(size_t frames, size_t block = 512) {
        return runWith(frames, [block](size_t) { return block; });
    }
    void waitBuffered(size_t frames) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (player->bufferedFrames() < frames && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
};

/** 1 kHz és 5 kHz, csatornánként 0,1 amplitúdóval, 12 s. */
static std::string twoToneWav() {
    static const std::string path = [] {
        const std::string p = (aq_test::tempRoot("aq_shared_dsp") / "ketto.wav").string();
        std::vector<float> x(kSr * 12 * 2);
        for (size_t i = 0; i < x.size() / 2; ++i) {
            const double t = static_cast<double>(i) / kSr;
            x[2 * i] = x[2 * i + 1] = static_cast<float>(0.1 * std::sin(2 * kPi * 1000 * t) + 0.1 * std::sin(2 * kPi * 5000 * t));
        }
        writeWav(p, x);
        return p;
    }();
    return path;
}

static ParamData eqParams(float gainDb = -20.0f) {
    ParamData pd = transparentParams();
    pd.set(kFlagEq, true);
    pd.numBands = 1;
    pd.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    pd.bands[0].freq = 1000.0f;
    pd.bands[0].gainDb = gainDb;
    pd.bands[0].q = 4.36f;   // az 5 kHz-en -0,7 dB, mint a Mac-mérésben
    sanitizeParams(pd);
    return pd;
}

/** Az 1 kHz szintje a bemenethez képest dB-ben, a szakasz végén (0,25 s). */
static double levelDb(const std::vector<float>& x, double f = 1000.0, size_t ch = 0) {
    const size_t n = kSr / 4, frames = x.size() / 2;
    if (frames < n) return NAN;
    return 20.0 * std::log10(std::max(1e-9, toneAmp(x, ch, frames - n, n, f) / 0.1));
}

static void testPolicy() {
    std::printf("[1] Mikor fusson a lejátszó lánca\n");
    CHECK(playerChainWanted(EngineFeed::Tap, 1), "tap, a saját folyamat kizárva: fut");
    CHECK(!playerChainWanted(EngineFeed::Tap, 0), "tap, a saját hang is benne van (a motor dolgozza fel): nem fut");
    CHECK(!playerChainWanted(EngineFeed::Tap, -1), "tap, ismeretlen: nem fut");
    for (int own : { -1, 0, 1 }) {
        CHECK(playerChainWanted(EngineFeed::None, own), "nincs működő forrás (%d): fut", own);
        CHECK(!playerChainWanted(EngineFeed::Starting, own), "indul, még nem tudni (%d): nem fut", own);
        CHECK(!playerChainWanted(EngineFeed::BlackHole, own), "BlackHole (%d): nem fut", own);
    }
    CHECK(!PlayerChainGate().wanted(), "az első forrás eldőltéig nem fut");
}

static void testEqOnceAndSwitch() {
    std::printf("[2] Az EQ egyszer hat, és forrásváltáskor menet közben ki-be kapcsol\n");
    Rig r(eqParams());
    r.want(false);
    CHECK(r.player->open(twoToneWav()), "megnyitva");
    CHECK(!r.out->shared.running() && r.out->dspLatencyFrames() == 0, "kikapcsolva: nem fut, nincs késleltetés");
    auto x = r.run(kSr);
    CHECK(std::abs(levelDb(x)) < 0.01 && std::abs(levelDb(x, 5000)) < 0.01, "kikapcsolva (BlackHole): 1 kHz %.2f dB, 5 kHz %.2f dB",
          levelDb(x), levelDb(x, 5000));
    r.want(true);                                 // BlackHole -> tap
    x = r.run(kSr);
    const double on = levelDb(x);
    CHECK(r.out->shared.running() && on < -19.0 && on > -21.0, "bekapcsolva (tap): 1 kHz %.2f dB (egyszeres EQ: -20)", on);
    CHECK(std::abs(levelDb(x, 5000)) < 1.0, "5 kHz %.2f dB", levelDb(x, 5000));
    float vis[2 * 1024];
    uint64_t rp = r.dsp->tap().writePos.load() - 1024;
    const size_t got = readTapRing(r.dsp->tap(), rp, vis, 1024);
    float pk = 0;
    for (size_t i = 0; i < got * 2; ++i) pk = std::max(pk, std::fabs(vis[i]));
    CHECK(got == 1024 && pk > 0.05f, "a lánc lehallgatópontján (spektrum, szintmérő) ott a lejátszó hangja (csúcs %.3f)", pk);
    r.want(false);                                // tap -> BlackHole
    x = r.run(kSr);
    CHECK(std::abs(levelDb(x)) < 0.01, "újra kikapcsolva: %.2f dB", levelDb(x));
    r.want(true);                                 // és vissza: a régi maradék nem szól, az EQ újra hat
    x = r.run(kSr);
    CHECK(std::abs(levelDb(x) - on) < 0.05, "újra bekapcsolva: %.2f dB", levelDb(x));
}

static void testTransparentUntouched() {
    std::printf("[3] Ha a DSP nem módosít, a lejátszó mintái bitre ugyanazok (dither és vágás nélkül)\n");
    // Nagyon halk minták (a dither látszana) és 1,0 fölötti csúcsok (a lánc vágása látszana)
    std::vector<float> src(kSr * 2 * 2);
    for (size_t i = 0; i < src.size() / 2; ++i) {
        src[2 * i] = (i % 9 == 0) ? 1e-7f : static_cast<float>(1.2 * std::sin(2 * kPi * 440 * static_cast<double>(i) / kSr));
        src[2 * i + 1] = -src[2 * i] * 0.5f;
    }
    const std::string path = (aq_test::tempRoot("aq_shared_dsp") / "atlatszo.wav").string();
    writeWav(path, src);
    ParamData pd = transparentParams();
    pd.set(kFlagOutStage, true);                  // bekapcsolt dither, semleges kimeneti fokozat
    pd.ditherMode = 1;
    pd.ditherBits = 16;
    sanitizeParams(pd);
    for (const bool varying : { false, true }) {
        Rig r(pd);
        // A lánc előtti módosítás jelzője minden blokkban (felmintavételezés, ReplayGain): dither ettől sem lehet
        r.player->setInputModifiedSink([](void* ctx, bool) noexcept { static_cast<ChainPlayerDsp*>(ctx)->setInputModified(true); },
                                       r.dsp.get());
        r.player->open(path);
        const auto x = r.runWith(kSr, [varying](size_t k) { return varying ? 470 + (k % 2) : size_t(512); });
        const size_t skip = 2048;                 // az új hangfolyam 5 ms-os felúszása
        CHECK(x.size() == kSr * 2 && std::memcmp(x.data() + skip * 2, src.data() + skip * 2, x.size() * 4 - skip * 8) == 0,
              "bitre azonos (%s blokkméret)", varying ? "változó" : "állandó");
    }
}

static void testVolumeOnce() {
    std::printf("[4] Hangerő: megosztott módban a lánc digitális hangereje nem hat, a kizárólagosé megmarad\n");
    Rig r(eqParams(0.0f));
    r.dsp->setVolume(0.5, 0);                     // a kizárólagos módban beállított érték: -25 dB
    r.player->open(twoToneWav());
    auto x = r.run(kSr);
    CHECK(std::abs(levelDb(x, 5000)) < 0.05, "megosztott mód: %.2f dB (a hangeszköz szabályoz)", levelDb(x, 5000));
    r.dsp->setVolume(0.2, 1);                     // közben állítva és némítva sem hat
    x = r.run(kSr);
    CHECK(std::abs(levelDb(x, 5000)) < 0.05, "közben állítva: %.2f dB", levelDb(x, 5000));
    r.dsp->setVolume(0.5, 0);
    r.player->stop();
    r.out->close();
    // Ugyanaz a lánc a kizárólagos kimenetben (process közvetlenül): az érték él
    r.dsp->prepare(kSr, 512, 0);
    std::vector<float> y(kSr * 2);
    for (size_t i = 0; i < kSr; ++i) y[2 * i] = y[2 * i + 1] = static_cast<float>(0.1 * std::sin(2 * kPi * 5000 * static_cast<double>(i) / kSr));
    for (size_t p = 0; p + 512 <= kSr; p += 512) r.dsp->process(y.data() + p * 2, 512);
    y.resize((kSr / 512) * 512 * 2);
    CHECK(std::abs(levelDb(y, 5000) + 25.0) < 0.1, "kizárólagos mód utána: %.2f dB (beállított: -25)", levelDb(y, 5000));
}

static IrData flatIr(float gain) {
    IrData ir;
    ir.sampleRate = kSr;
    ir.name = "teszt";
    ir.left.assign(4096, 0.0f);
    ir.left[0] = gain;
    ir.right = ir.left;
    return ir;
}

static void testMeasurement() {
    std::printf("[5] Szobamérés: a sima mérőjelen nincs EQ, az ellenőrző mérésen rajta van a korrekció\n");
    ParamData user = eqParams();
    user.preampDb = -6.0f;
    user.set(kFlagConvolver, true);
    user.convAutogain = 0;
    sanitizeParams(user);
    for (const bool varying : { false, true }) {   // változó: 48 kHz-es mérőjel más mintavételű eszközön
        const char* what = varying ? "változó blokkméret" : "állandó blokkméret";
        auto blocks = [varying](size_t k) { return varying ? 557 + (k % 2) : size_t(512); };
        Rig r(user);
        r.dsp->submitIr(flatIr(0.5f));
        r.player->open(twoToneWav());
        const double music = levelDb(r.runWith(kSr, blocks));
        CHECK(std::abs(music + 32.0) < 1.0, "zene közben: %.2f dB (EQ -20, előerősítés -6, konvolver -6) – %s", music, what);
        r.player->stop();

        r.dsp->setParams(measureBypassParams(user, MeasureBypass::Full));   // mint a motor kapuja (ParamGate), a mérőjel előtt
        r.player->open(twoToneWav(), nullptr, 0, /*bypassUpsample=*/true);
        auto x = r.runWith(kSr, blocks);
        CHECK(std::abs(levelDb(x)) < 0.01 && std::abs(levelDb(x, 5000)) < 0.01, "sima mérés: 1 kHz %.3f dB, 5 kHz %.3f dB – %s",
              levelDb(x), levelDb(x, 5000), what);
        r.player->stop();

        r.dsp->setParams(measureBypassParams(user, MeasureBypass::Verify));
        r.player->open(twoToneWav(), nullptr, 0, /*bypassUpsample=*/true);
        x = r.runWith(kSr, blocks);
        CHECK(std::abs(levelDb(x) - music) < 0.05, "ellenőrző mérés: %.2f dB, ugyanaz a korrekció – %s", levelDb(x), what);
        // Folytonosság: a konvolver minden blokkban fut (a kihagyott blokk 6 dB-es szintugrás lenne)
        double lo = 1e9, hi = -1e9;
        for (size_t at = kSr / 2; at + 480 <= kSr; at += 480) {
            const double a = 20 * std::log10(toneAmp(x, 0, at, 480, 5000) / 0.1);
            lo = std::min(lo, a);
            hi = std::max(hi, a);
        }
        CHECK(hi - lo < 0.2, "ellenőrző mérés: a szint végig egyenletes (%.2f dB ingás) – %s", hi - lo, what);
    }
}

static float maxStep(const std::vector<float>& x) {
    float m = 0;
    for (size_t i = 2; i < x.size(); ++i) m = std::max(m, std::fabs(x[i] - x[i - 2]));
    return m;
}

static void testPause() {
    std::printf("[6] Szünet: kattanásmentes, és láncváltás közben sem akad meg\n");
    const std::string path = (aq_test::tempRoot("aq_shared_dsp") / "mely.wav").string();
    {
        std::vector<float> x(kSr * 8 * 2);   // 100 Hz: egy mintányi ugrás legfeljebb 0,0065, a félbevágás jól látszik
        for (size_t i = 0; i < x.size() / 2; ++i)
            x[2 * i] = 0.5f * static_cast<float>(std::sin(2 * kPi * 100 * static_cast<double>(i) / kSr)),
            x[2 * i + 1] = 0.5f * static_cast<float>(std::cos(2 * kPi * 100 * static_cast<double>(i) / kSr));
        writeWav(path, x);
    }
    struct Case { const char* name; int mode; bool varying; bool switchOff; };
    for (const Case c : { Case{ "IIR EQ", 0, false, false }, Case{ "IIR EQ, változó blokk", 0, true, false },
                          Case{ "hosszú szűrő", 3, true, false }, Case{ "hosszú szűrő, közben kikapcsol", 3, false, true } }) {
        ParamData pd = eqParams(-3.0f);
        pd.eqMode = c.mode;
        Rig r(pd);
        r.player->open(path);
        r.dsp->waitWorkerIdle(5000);
        r.run(kSr, 512);
        std::vector<float> all;
        std::atomic<bool> stop{false};
        std::atomic<int> idle{0};
        std::thread t([&] {
            std::vector<float> b(1024 * 2);
            for (size_t k = 0; !stop; ++k) {
                const size_t n = c.varying ? 470 + (k % 2) : 512;
                if (!r.out->pull(b.data(), n)) ++idle;
                all.insert(all.end(), b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n * 2));
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        std::thread off;
        if (c.switchOff) off = std::thread([&] { r.want(false); });
        const auto t0 = std::chrono::steady_clock::now();
        r.player->pause();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        while (idle < 5) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        stop = true;
        t.join();
        if (off.joinable()) off.join();
        CHECK(r.player->state() == FilePlayer::State::Paused && ms < 2000.0, "%s: szünet %.0f ms alatt", c.name, ms);
        if (!c.switchOff) CHECK(maxStep(all) < 0.02f, "%s: nincs kattanás (legnagyobb lépés %.4f)", c.name, maxStep(all));
        r.want(true);
        r.player->play();
        const auto x = r.run(kSr, 512);
        CHECK(x.size() == kSr * 2 && maxStep(x) < 0.05f, "%s: folytatás szól (legnagyobb lépés %.4f)", c.name, maxStep(x));
    }
}

/** Kizárólagos kimenet próbamása: csak azt nézi, hogy a lánc digitális hangereje ott él-e. */
static void testSwitchToExclusive() {
    std::printf("[7] Megosztott -> kizárólagos kimenet a valódi választóval: a lánc átkerül, a kapcsoló ott nem számít\n");
    struct ExclOut : SharedOut {               // process közvetlenül, mint a CoreAudioExclusiveOutput
        ExclusiveDsp* dsp;
        RenderFn fn;
        explicit ExclOut(ExclusiveDsp* d) : SharedOut(nullptr, nullptr), dsp(d) {}
        bool open(uint32_t sr, RenderFn r, std::string*) override { fn = std::move(r); dsp->prepare(sr, 512, 0); return true; }
        void close() override { fn = nullptr; }
        void flush() override { dsp->flush(); }
        void setActive(bool) override {}
    };
    PlayerChainGate gate;
    gate.publish(EngineFeed::Tap, 1);
    auto dsp = std::make_unique<ChainPlayerDsp>(eqParams());
    dsp->setVolume(0.8, 0);                    // -10 dB
    auto sh = std::make_unique<SharedOut>(dsp.get(), &gate);
    auto ex = std::make_unique<ExclOut>(dsp.get());
    SharedOut* shp = sh.get();
    ExclOut* exp = ex.get();
    auto sel = std::make_unique<SelectablePlayerOutput>(std::move(sh), std::move(ex));
    SelectablePlayerOutput* selp = sel.get();
    FilePlayer p(std::move(sel));
    p.open(twoToneWav());
    CHECK(!selp->exclusiveActive() && shp->shared.running(), "megosztott módban a lánc a megosztott kimenetben fut");
    selp->setExclusive(true);
    p.open(twoToneWav());
    CHECK(selp->exclusiveActive() && !shp->shared.running(), "váltás után a megosztott kimenet lánca áll");
    std::vector<float> x(kSr * 2);
    for (size_t k = 0; k + 512 <= kSr; k += 512) {
        while (p.bufferedFrames() < 4096) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        exp->fn(x.data() + k * 2, 512);
        dsp->process(x.data() + k * 2, 512);
        if (k < 3000) dsp->waitWorkerIdle(5000);
    }
    x.resize((kSr / 512) * 512 * 2);
    CHECK(std::abs(levelDb(x) + 30.0) < 1.0, "kizárólagos mód: EQ -20 és digitális hangerő -10: %.2f dB", levelDb(x));
    p.stop();
}

/** 100 Hz, 0,5 amplitúdó, 20 s: a természetes lépés legfeljebb 0,0065, a váltás kattanása jól látszik. */
static std::string lowToneWav() {
    static const std::string path = [] {
        const std::string p = (aq_test::tempRoot("aq_shared_dsp") / "valtas.wav").string();
        std::vector<float> x(kSr * 20 * 2);
        for (size_t i = 0; i < x.size() / 2; ++i)
            x[2 * i] = x[2 * i + 1] = 0.5f * static_cast<float>(std::sin(2 * kPi * 100 * static_cast<double>(i) / kSr));
        writeWav(p, x);
        return p;
    }();
    return path;
}

static void testTransitions() {
    std::printf("[9] Forrásváltás lejátszás közben: nem kattan, és nincs kétszer feldolgozott blokk\n");
    struct Step { const char* name; EngineFeed from; int fromOwn; EngineFeed to; int toOwn; };
    const Step steps[] = {
        { "indul -> tap", EngineFeed::Starting, -1, EngineFeed::Tap, 1 },
        { "nincs forrás -> tap", EngineFeed::None, -1, EngineFeed::Tap, 1 },
        { "tap -> visszavont engedély", EngineFeed::Tap, 1, EngineFeed::None, 1 },
        { "nincs forrás -> BlackHole", EngineFeed::None, -1, EngineFeed::BlackHole, -1 },
        { "BlackHole -> nincs forrás", EngineFeed::BlackHole, -1, EngineFeed::None, -1 },
        { "nincs forrás -> tap a saját hanggal", EngineFeed::None, -1, EngineFeed::Tap, 0 },
    };
    for (const int mode : { 0, 3 }) for (const bool varying : { false, true }) for (const Step& s : steps) {
        ParamData pd = eqParams(-3.0f);
        pd.eqMode = mode;                          // 0: késleltetés nélküli, 3: hosszú szűrő
        Rig r(pd);
        r.gate.publish(s.from, s.fromOwn, 0);
        r.player->open(lowToneWav());
        r.dsp->waitWorkerIdle(5000);
        r.run(kSr * 2, 512);                       // a hosszú szűrő késleltetése is lement
        const bool before = playerChainWanted(s.from, s.fromOwn), after = playerChainWanted(s.to, s.toOwn);
        CHECK(r.gate.busy() == before, "%s: előtte a lánc %s", s.name, before ? "fut" : "áll");
        // Külön hangszál; a motor csak a publish() után kezdi feldolgozni a lejátszó hangját
        std::atomic<bool> stop{false}, engineOn{!before};
        std::atomic<int> blocks{0}, twice{0};
        std::vector<float> all;
        all.reserve(kSr * 2 * 4);
        std::thread rt([&] {
            std::vector<float> b(1024 * 2);
            for (size_t k = 0; !stop; ++k) {
                const size_t n = varying ? 470 + (k % 2) : 512;
                const bool eng = engineOn;
                r.waitBuffered(n + 4096);
                r.out->pull(b.data(), n);
                if (eng && !after && r.gate.busy()) ++twice;
                if (all.size() + n * 2 <= all.capacity()) all.insert(all.end(), b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n * 2));
                ++blocks;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        auto waitBlocks = [&](int more) {
            const int until = blocks + more;
            while (blocks < until) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        };
        waitBlocks(5);
        if (after) engineOn = false;               // a motor előbb hagyja abba
        r.gate.publish(s.to, s.toOwn, 5000);
        const bool stillBusy = r.gate.busy();
        if (!after) engineOn = true;
        waitBlocks(60);
        stop = true;
        rt.join();
        CHECK(after || !stillBusy, "%s: mire a motor indulhat, a lánc már nem szól", s.name);
        CHECK(twice == 0, "%s: nincs kétszer feldolgozott blokk", s.name);
        CHECK(r.gate.busy() == after, "%s: utána a lánc %s", s.name, after ? "fut" : "áll");
        CHECK(maxStep(all) < 0.02f, "%s: nincs kattanás (legnagyobb lépés %.4f; EQ-mód %d, %s blokk)", s.name, maxStep(all), mode,
              varying ? "változó" : "állandó");
        if (before == after && !varying) {         // nem vált utat: nincs kihagyás sem
            size_t quiet = 0;
            for (size_t i = 0; i + 480 * 2 <= all.size(); i += 480 * 2) {
                float pk = 0;
                for (size_t j = 0; j < 480 * 2; ++j) pk = std::max(pk, std::fabs(all[i + j]));
                if (pk < 0.4f) ++quiet;
            }
            CHECK(quiet == 0, "%s: a hang folyamatos", s.name);
        }
    }
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("Aqulify – a lejátszó lánca a megosztott kimenetben (macOS)\n");
    testPolicy();
    testEqOnceAndSwitch();
    testTransparentUntouched();
    testVolumeOnce();
    testMeasurement();
    testPause();
    testSwitchToExclusive();
    testTransitions();
    CHECK(g_allocs.load() == 0, "[8] a hangszál hívásaiban nincs foglalás (%llu)", static_cast<unsigned long long>(g_allocs.load()));
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
