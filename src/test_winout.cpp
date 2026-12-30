// A Windows-motor kimenet-váltójának tesztje (C rész bekötése): WASAPI ↔ ASIO, DSP a motorban, visszalépés, DoP,
// a beállítás JSON-ja és a lejátszó újranyitása. Hangeszköz nélkül fut: hamis WASAPI-kimenet és Claude saját,
// a specifikációból (Steinberg ASIO SDK 2.3, common/asio.h) írt hamis ASIO-meghajtója.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "audio_options.hpp"
#include "exclusive_dsp.hpp"
#include "chain_player_dsp.hpp"
#include "file_player.hpp"
#include "play_queue.hpp"
#include "mini_json.hpp"
#include "player_output_wasapi.hpp"
#include "player_output_win.hpp"
#include "apo_detect.hpp"
#include "wasapi_loopback.hpp"
#include "win_live_bridge.hpp"
#include "win_output_select.hpp"
#include "watchdog.hpp"

// A hangeszköz alapformátumának olvasója (1b, P3). A befagyasztott tesztcommitban még nincs meg: akkor a
// helyettesítő üres szöveget ad, és a [12] csoport elbukik.
#if __has_include("device_format.hpp")
#include "device_format.hpp"
#else
namespace aq::devfmt {
inline std::string readRegistry(HKEY, const std::wstring&) { return {}; }
}
#endif

using namespace ee_analyzer;
using namespace ee_analyzer::player;

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...)                                   \
    do {                                                   \
        if (cond) { ++g_ok; std::printf("  [OK]   "); }    \
        else { ++g_fail; std::printf("  [HIBA] "); }       \
        std::printf(__VA_ARGS__);                          \
        std::printf("\n");                                 \
    } while (0)

// ---------------------------------------------------------------------------------------------------------------
// Hamis WASAPI-kimenet (a motor által használt felülettel)
// ---------------------------------------------------------------------------------------------------------------
struct FakeWasapi : PlayerOutput {
    int opens = 0, dopOpens = 0, closes = 0;
    bool open_ = false, active = false, wantExcl = false, wantDop_ = false;
    uint32_t rate = 0;
    RenderFn render;
    ExclusiveDsp* dsp = nullptr;
    void setExclusiveDsp(ExclusiveDsp* d) { dsp = d; }
    void setExclusive(bool on) { wantExcl = on; }
    bool wantExclusive() const { return wantExcl; }
    bool exclusiveActive() const { return open_ && wantExcl; }
    void setWantDop(bool on) { wantDop_ = on; }
    bool wantDop() const { return wantDop_; }
    bool dopActive() const { return false; }
    uint32_t currentRate() const { return rate; }
    bool quantExact() const { return true; }
    int intBits() const { return 0; }
    std::string statusJson(double) const {
        return "\"quantum\":480,\"bufReq\":0,\"bufMs\":10.00,\"totalMs\":10.0,\"load\":0.0,\"peak\":0.0,\"overruns\":0,"
               "\"exclusive\":{\"want\":false,\"active\":false,\"fallback\":\"\",\"hr\":\"0x00000000\",\"format\":\"\",\"exact\":true}";
    }
    bool open(uint32_t r, RenderFn fn, std::string*) override { ++opens; if (refuse) { held = true; return false; } open_ = true; rate = r; render = std::move(fn); return true; }
    bool wideFirst = false;
    bool openWide(uint32_t r, bool first, RenderWideFn fn, std::string* e) override { wideFirst = first; return PlayerOutput::openWide(r, first, std::move(fn), e); }
    bool openDop(uint32_t, RenderDopFn, std::string* e) override { ++dopOpens; if (e) *e = "notAllowed"; return false; }
    void close() override { if (open_) ++closes; open_ = false; active = false; }
    bool held = false, refuse = false;        // a hangerő-védelem utánzata: menet közben / nyitáskor
    bool heldBack() const override { return held; }
    void setActive(bool a) override { active = a; }
    void lock() override {}
    void unlock() override {}
    uint64_t consumedFrames() const override { return 7; }
    int flushes = 0;
    void flush() override { ++flushes; }
    uint64_t dspLatencyFrames() const override { return 4321; }
    std::vector<uint32_t> supportedRates() const override { return { 44100, 48000 }; }
    uint32_t actualRate() const override { return open_ ? rate : 0; }
    // 1w: a WASAPI-ág halmozott T3-ja és CPU-ideje (a váltó ezeket az ASIO-ágéval összeadja)
    uint64_t late = 0;
    load::ThreadCpuSnapshot cpu{};
    uint64_t lateAudioPeriods() const noexcept override { return late; }
    load::ThreadCpuSnapshot dspCpuSnapshot() const noexcept override { return cpu; }
};

// ---------------------------------------------------------------------------------------------------------------
// Claude saját hamis ASIO-meghajtója (független a test_asio.cpp-től)
// ---------------------------------------------------------------------------------------------------------------
struct DrvState {
    ASIOSampleType pcmType = ASIOSTFloat32LSB;
    ASIOSampleType dsdType = ASIOSTDSDInt8MSB1;
    bool dsdOk = false;
    std::set<long> pcmRates{ 44100, 96000 };
    std::set<long> dsdRates{ 2822400 };
    long pcmBuf = 256;
    long dsdBuf = 4096;                       // DSD-ben bitben (a specifikáció szerint)
    long ioFormat = kASIOPCMFormat;
    double rate = 44100;
    ASIOCallbacks cb{};
    bool haveCb = false;
    std::vector<uint8_t> buf[2][2];
    size_t payload = 0;
    int inits = 0;
    static constexpr size_t kGuard = 32;
    size_t bytesFor(long frames) const {
        if (ioFormat == kASIODSDFormat) return static_cast<size_t>(frames) / 8u;   // 8 DSD-minta egy bájtban
        switch (pcmType) {
        case ASIOSTInt16LSB: return frames * 2u;
        case ASIOSTInt24LSB: return frames * 3u;
        case ASIOSTFloat64LSB: return frames * 8u;
        default: return frames * 4u;
        }
    }
    bool guardsOk() const {
        for (auto& c : buf)
            for (auto& b : c)
                for (size_t i = payload; i < b.size(); ++i)
                    if (b[i] != 0xC3) return false;
        return true;
    }
};

class MyFakeAsio : public IASIO {
public:
    explicit MyFakeAsio(std::shared_ptr<DrvState> s) : s_(std::move(s)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** p) override { *p = this; AddRef(); return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG r = --ref_; if (!r) delete this; return r; }
    ASIOBool init(void*) override { ++s_->inits; return ASIOTrue; }
    void getDriverName(char* n) override { std::strcpy(n, "ClaudeFake"); }
    long getDriverVersion() override { return 1; }
    void getErrorMessage(char* s) override { std::strcpy(s, ""); }
    ASIOError start() override { return ASE_OK; }
    ASIOError stop() override { return ASE_OK; }
    ASIOError getChannels(long* i, long* o) override { *i = 0; *o = 2; return ASE_OK; }
    ASIOError getLatencies(long* i, long* o) override { *i = *o = 0; return ASE_OK; }
    ASIOError getBufferSize(long* mn, long* mx, long* pr, long* gr) override {
        const long b = s_->ioFormat == kASIODSDFormat ? s_->dsdBuf : s_->pcmBuf;
        *mn = *mx = *pr = b;
        *gr = 0;
        return ASE_OK;
    }
    ASIOError canSampleRate(ASIOSampleRate r) override {
        const long v = static_cast<long>(std::llround(r));
        return (s_->ioFormat == kASIODSDFormat ? s_->dsdRates.count(v) : s_->pcmRates.count(v)) ? ASE_OK : ASE_NoClock;
    }
    ASIOError getSampleRate(ASIOSampleRate* r) override { *r = s_->rate; return ASE_OK; }
    ASIOError setSampleRate(ASIOSampleRate r) override {
        if (canSampleRate(r) != ASE_OK) return ASE_NoClock;
        s_->rate = r;
        return ASE_OK;
    }
    ASIOError getClockSources(ASIOClockSource*, long* n) override { *n = 0; return ASE_OK; }
    ASIOError setClockSource(long) override { return ASE_OK; }
    ASIOError getSamplePosition(ASIOSamples* sp, ASIOTimeStamp* ts) override { *sp = {}; *ts = {}; return ASE_OK; }
    ASIOError getChannelInfo(ASIOChannelInfo* ci) override {
        ci->isActive = ASIOTrue;
        ci->channelGroup = 0;
        ci->type = s_->ioFormat == kASIODSDFormat ? s_->dsdType : s_->pcmType;
        std::strcpy(ci->name, "out");
        return ASE_OK;
    }
    ASIOError createBuffers(ASIOBufferInfo* bi, long n, long size, ASIOCallbacks* cb) override {
        if (n != 2) return ASE_InvalidParameter;
        s_->payload = s_->bytesFor(size);
        for (int c = 0; c < 2; ++c)
            for (int b = 0; b < 2; ++b) {
                s_->buf[c][b].assign(s_->payload + DrvState::kGuard, 0xC3);
                bi[c].buffers[b] = s_->buf[c][b].data();
            }
        s_->cb = *cb;
        s_->haveCb = true;
        return ASE_OK;
    }
    ASIOError disposeBuffers() override { s_->haveCb = false; return ASE_OK; }
    ASIOError controlPanel() override { return ASE_NotPresent; }
    ASIOError future(long sel, void* opt) override {
        if (sel == kAsioSetIoFormat && opt) {
            auto* f = static_cast<ASIOIoFormat*>(opt);
            if (f->FormatType == kASIODSDFormat && !s_->dsdOk) { f->FormatType = kASIOFormatInvalid; return ASE_InvalidMode; }
            s_->ioFormat = f->FormatType;
            return ASE_SUCCESS;
        }
        return ASE_InvalidParameter;
    }
    ASIOError outputReady() override { return ASE_OK; }
private:
    std::shared_ptr<DrvState> s_;
    ULONG ref_ = 1;
};

/** A DSP a motorban: a teszt felezi a jelet, és rögzíti a prepare paramétereit. */
struct HalfDsp : ExclusiveDsp {
    uint32_t rate = 0, block = 0;
    int dither = -1, processed = 0;
    void prepare(uint32_t r, uint32_t b, int d) override { rate = r; block = b; dither = d; }
    void process(float* s, size_t n) override { for (size_t i = 0; i < n * 2; ++i) s[i] *= 0.5f; ++processed; }
    size_t latency = 0;
    int flushes = 0;
    size_t latencySamples() const override { return latency; }
    void flush() override { ++flushes; }
};

using TestOut = BasicWinPlayerOutput<FakeWasapi>;

static std::unique_ptr<TestOut> makeOut(std::shared_ptr<DrvState> st, bool driverPresent = true) {
    auto fw = std::make_unique<FakeWasapi>();
    auto factory = [st, driverPresent](std::string* err) -> IASIO* {
        if (!driverPresent) { if (err) *err = "no_driver"; return nullptr; }
        return new MyFakeAsio(st);
    };
    return std::make_unique<TestOut>(std::move(fw), std::make_unique<AsioPlayerOutput>(std::string(), factory));
}

static bool waitFor(const std::function<bool()>& f) {
    for (int i = 0; i < 500; ++i) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    return false;
}

static bool parseStatus(const std::string& fields, json::Value& v) { return json::parse("{" + fields + "}", v); }

// ---------------------------------------------------------------------------------------------------------------
// [23] Hangerő-védelem: a kért kimenet kiesésekor a zene soha nem szól magától hangosabban
// ---------------------------------------------------------------------------------------------------------------
/** A valódi váltó, lejátszó, sor és DSP-lánc; csak az ASIO-meghajtó és a WASAPI-kimenet hamis. Hang nem szól. */
struct VolumeRig {
    std::shared_ptr<DrvState> st = std::make_shared<DrvState>();
    std::shared_ptr<std::atomic<bool>> present = std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<std::atomic<int>> tries = std::make_shared<std::atomic<int>>(0);
    std::unique_ptr<ChainPlayerDsp> dsp;
    TestOut* out = nullptr;
    std::unique_ptr<FilePlayer> p;
    std::vector<std::string> wavs;

    explicit VolumeRig(double level, float preampDb = 0.0f, bool asio = true) {
        ParamData d = transparentParams();
        if (preampDb != 0.0f) {
            d.flags = kFlagEq | kFlagInitialized;
            d.preampDb = preampDb;
            d.numBands = 1;
            d.bands[0].freq = 8000.0f;
            d.bands[0].gainDb = 1.0f;
        }
        dsp = std::make_unique<ChainPlayerDsp>(d);
        dsp->setVolume(level, 0);
        st->pcmRates = { 44100, 48000 };
        auto s = st;
        auto v = present;
        auto n = tries;
        auto o = std::make_unique<TestOut>(std::make_unique<FakeWasapi>(), std::make_unique<AsioPlayerOutput>(std::string(), [s, v, n](std::string* e) -> IASIO* {
            ++*n;
            if (!*v) { if (e) *e = "no_driver"; return nullptr; }
            return new MyFakeAsio(s);
        }));
        out = o.get();
        out->setExclusiveDsp(dsp.get());
        out->setAsio(asio, "");
        p = std::make_unique<FilePlayer>(std::move(o));
    }
    ~VolumeRig() {
        p.reset();
        std::error_code ec;
        for (const auto& w : wavs) std::filesystem::remove(w, ec);
    }
    std::string tone(uint32_t rate, double sec) {
        const std::string path = (std::filesystem::temp_directory_path() / ("aq_winout_vol_" + std::to_string(GetCurrentProcessId()) + "_" +
                                                                            std::to_string(reinterpret_cast<uintptr_t>(this)) + "_" + std::to_string(wavs.size()) + ".wav")).string();
        wavs.push_back(path);
        const uint32_t n = static_cast<uint32_t>(rate * sec), bytes = n * 8;
        std::vector<float> x(n * 2);
        for (uint32_t i = 0; i < n; ++i) x[2 * i] = x[2 * i + 1] = 0.5f * std::sin(0.0627f * static_cast<float>(i));
        std::ofstream f(path, std::ios::binary);
        auto u32 = [&](uint32_t y) { f.write(reinterpret_cast<const char*>(&y), 4); };
        auto u16 = [&](uint16_t y) { f.write(reinterpret_cast<const char*>(&y), 2); };
        f.write("RIFF", 4); u32(36 + bytes); f.write("WAVEfmt ", 8); u32(16); u16(3); u16(2); u32(rate); u32(rate * 8); u16(8); u16(32);
        f.write("data", 4); u32(bytes);
        f.write(reinterpret_cast<const char*>(x.data()), bytes);
        return path;
    }
    /** A motor fő ciklusának ide tartozó része (aether_engine.cpp, saveIfDue). */
    void engineLoop() {
        if (out->asioNeedsReopen()) { out->acknowledgeAsioStop(); p->reopenOutput(); }
        if (p->isPlaying() && out->heldBack()) p->holdOutput();
    }
    /** A meghajtó visszahívásai: a DAC-ra adott legnagyobb minta az utolsó 200 periódusban (az indulási csend után). */
    double asioPeak(int periods = 700) {
        double pk = 0;
        for (int i = 0; i < periods; ++i) {
            if (!st->haveCb || !waitFor([&] { return out->asio().isRunning(); })) return -1;
            st->cb.bufferSwitch(i & 1, ASIOTrue);
            for (int c = 0; i >= periods - 200 && c < 2; ++c) {
                const float* b = reinterpret_cast<const float*>(st->buf[c][i & 1].data());
                for (long k = 0; k < st->pcmBuf; ++k) pk = std::max(pk, static_cast<double>(std::fabs(b[k])));
            }
            std::this_thread::sleep_for(std::chrono::microseconds(700));
        }
        return pk;
    }
    void loseAsio(bool comesBack) {
        *present = comesBack;
        st->cb.asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
        waitFor([&] { return !out->asio().isOpen(); });
        engineLoop();
    }
    /** A megosztott út néma és zárt, a szám szünetel, és magától nem próbálkozik tovább. */
    bool silentAndHeld() {
        const int before = tries->load();
        for (int i = 0; i < 20; ++i) { engineLoop(); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        return p->state() == FilePlayer::State::Paused && p->outputHeld() && out->wasapi().opens == 0 && !out->asio().isOpen() && tries->load() == before;
    }
};

static void testVolumeGuard() {
    std::printf("\n[23] Hangerő-védelem: kieső ASIO / kizárólagos mód mellett a zene magától soha nem szól hangosabban\n");
    CHECK(sharedFallbackSafe(true, true, false) && sharedFallbackSafe(true, false, true) && sharedFallbackSafe(true, true, true) &&
              !sharedFallbackSafe(true, false, false) && !sharedFallbackSafe(false, true, true) && !sharedFallbackSafe(false, false, true) &&
              !sharedFallbackSafe(false, true, false) && !sharedFallbackSafe(false, false, false),
          "megosztott visszaesés csak 100%% digitális hangerőnél, átlátszó lánccal vagy a végponton futó bővítménnyel");

    struct Level { double volume; float preamp; };
    for (const Level lv : { Level{ 0.4, 0.0f }, Level{ 1.0, -12.0f }, Level{ 1.0, 0.0f } }) {
        std::printf("  -- digitális hangerő %.0f %%, EQ-előerősítés %.0f dB\n", lv.volume * 100, lv.preamp);
        {   // szám közben: a meghajtó resetet kér, és nem nyílik újra
            VolumeRig g(lv.volume, lv.preamp);
            g.p->open(g.tone(44100, 30));
            const double before = g.asioPeak();
            const double pos = g.p->position();
            g.loseAsio(false);
            CHECK(before > 0 && g.silentAndHeld() && std::abs(g.p->position() - pos) < 0.05,
                  "szám közben kiesik: a helyén szünetel (%.2f s, előtte %.2f s), a WASAPI nem nyílt meg", g.p->position(), pos);
            const int tries = g.tries->load();
            g.p->play();
            CHECK(g.tries->load() > tries && g.tries->load() <= tries + 2 && g.silentAndHeld(), "Lejátszás, még mindig nincs ASIO: újrapróbálja, és szünetel");
            *g.present = true;
            g.p->play();
            const double after = g.asioPeak();
            CHECK(g.p->state() == FilePlayer::State::Playing && !g.p->outputHeld() && after > 0 && after <= before * 1.001 && g.p->position() >= pos - 0.05,
                  "Lejátszás, az ASIO visszajött: onnan folytatja, csúcs %.5f (előtte %.5f)", after, before);
        }
        {   // szünet és elengedés (rendszerhang-híd, videó) után nem nyílik
            VolumeRig g(lv.volume, lv.preamp);
            g.p->open(g.tone(44100, 30));
            g.asioPeak();
            g.p->pause();
            g.p->releaseOutput();
            const double pos = g.p->position();
            *g.present = false;
            g.p->play();
            CHECK(g.silentAndHeld() && std::abs(g.p->position() - pos) < 0.05, "elengedés utáni folytatás ASIO nélkül: a helyén szünetel");
        }
        {   // induláskor és új számnál nem nyílik
            VolumeRig g(lv.volume, lv.preamp);
            *g.present = false;
            std::string err;
            const bool opened = g.p->open(g.tone(44100, 5), &err);
            CHECK(opened && err == "no_driver" && g.silentAndHeld() && g.p->position() == 0.0, "az első indításkor nincs ASIO: betöltve, a szám elején szünetel (ok: %s)", err.c_str());
        }
    }
    {   // a sor eltérő mintavételű következő száma: a váltáskor esik ki
        VolumeRig g(0.4);
        const std::string a = g.tone(44100, 1.0), b = g.tone(48000, 5);
        PlayQueue q(*g.p, [&](const std::string& id, std::string& path) { path = id == "a" ? a : b; return true; });
        std::vector<QueueItem> items(3);
        items[0].id = "a"; items[1].id = "b"; items[2].id = "a";
        q.play(items, 0);
        waitFor([&] { return g.out->asio().isRunning(); });
        *g.present = false;
        for (int i = 0; i < 4000 && g.p->isPlaying(); ++i) { if (g.st->haveCb) g.st->cb.bufferSwitch(i & 1, ASIOTrue); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        CHECK(g.silentAndHeld() && q.currentIndex() == 1, "eltérő mintavételű következő szám: annak az elején szünetel, a sor nem ugrik tovább (%d.)", q.currentIndex() + 1);
        const int tries = g.tries->load();
        q.next();
        CHECK(g.silentAndHeld() && q.currentIndex() == 2 && g.tries->load() <= tries + 2, "kézi következő: egy próba, és szünetel");
        g.p->stop();
    }
    {   // ellenpróba: az ASIO újranyílik, szól tovább, ugyanazon a szinten
        VolumeRig g(0.4);
        g.p->open(g.tone(44100, 30));
        const double before = g.asioPeak();
        g.loseAsio(true);
        const double after = g.asioPeak();
        CHECK(g.p->state() == FilePlayer::State::Playing && after > 0 && after <= before * 1.001, "ha az ASIO újranyílik, a zene szól tovább (csúcs %.5f, előtte %.5f)", after, before);
    }
    // A felhasználó szóló zenénél kikapcsolja az ASIO-t vagy a kizárólagos módot (aether_engine.cpp, commitAudioLocked)
    for (const bool asio : { true, false }) {
        const char* const what = asio ? "ASIO" : "kizárólagos mód";
        for (const bool safe : { false, true }) {
            VolumeRig g(safe ? 1.0 : 0.4, 0.0f, asio);
            if (!asio) g.out->setExclusive(true);
            g.p->open(g.tone(44100, 30));
            std::vector<float> b(512);
            if (asio) g.asioPeak(400);
            else for (int i = 0; i < 300; ++i) { g.out->wasapi().render(b.data(), 256); std::this_thread::sleep_for(std::chrono::microseconds(300)); }
            const int opens = g.out->wasapi().opens;
            const bool stopped = pauseBeforeSharedSwitch(*g.p, g.out->exclusiveActive(), /*sharedNext=*/true, sharedFallbackSafe(g.dsp->volumeLevel() >= 1.0, true, false));
            const double pos = g.p->position();
            const bool closedFirst = !g.out->wasapi().open_ && !g.out->asio().isOpen();
            g.out->setExclusive(false);
            g.out->setAsio(false, "");
            if (asio) g.p->reopenOutput();
            if (safe) {
                CHECK(!stopped && g.p->isPlaying() && g.out->wasapi().open_ && g.out->wasapi().active, "%s kikapcsolva 100%%-os hangerőnél: szól tovább megosztott módban", what);
                continue;
            }
            CHECK(stopped && closedFirst && g.p->state() == FilePlayer::State::Paused && !g.p->outputHeld() && g.out->wasapi().opens == opens && !g.out->wasapi().open_,
                  "%s kikapcsolva 40%%-os hangerőnél: a kimenet előbb bezár, a szám szünetel, megosztottan nem nyílt meg", what);
            g.p->play();
            CHECK(g.p->isPlaying() && g.out->wasapi().open_ && g.out->wasapi().opens == opens + 1 && std::abs(g.p->position() - pos) < 0.05,
                  "%s: a következő Lejátszás megosztott módban, ugyanonnan indítja (%.2f s, előtte %.2f s)", what, g.p->position(), pos);
        }
        {   // szünetelő számnál sem nyílhat meg egy pillanatra sem
            VolumeRig g(0.4, 0.0f, asio);
            if (!asio) g.out->setExclusive(true);
            g.p->open(g.tone(44100, 5));
            g.p->pause();
            const int opens = g.out->wasapi().opens;
            pauseBeforeSharedSwitch(*g.p, g.out->exclusiveActive(), true, false);
            g.out->setExclusive(false);
            g.out->setAsio(false, "");
            if (asio) g.p->reopenOutput();
            CHECK(g.p->state() == FilePlayer::State::Paused && g.out->wasapi().opens == opens && !g.out->wasapi().open_, "%s, szünetelő szám: a kikapcsolás nem nyit megosztott kimenetet", what);
        }
    }
    {   // kizárólagos WASAPI: a kimenet menet közben jelzi, hogy csak hangosabban nyílhatna
        VolumeRig g(0.4, 0.0f, /*asio=*/false);
        g.out->setExclusive(true);
        g.p->open(g.tone(44100, 30));
        std::vector<float> b(512);
        for (int i = 0; i < 300; ++i) { g.out->wasapi().render(b.data(), 256); std::this_thread::sleep_for(std::chrono::microseconds(300)); }
        g.engineLoop();
        const bool playing = g.p->isPlaying();
        g.out->wasapi().held = true;
        g.engineLoop();
        CHECK(playing && g.p->state() == FilePlayer::State::Paused && g.p->outputHeld() && !g.out->wasapi().open_, "kizárólagos WASAPI menet közben kiesik: a helyén szünetel, a kimenet zárva");
        g.out->wasapi().refuse = true;
        g.p->play();
        CHECK(g.p->state() == FilePlayer::State::Paused && g.p->outputHeld(), "Lejátszás, de csak hangosabban nyílhatna: szünetel");
        g.out->wasapi().refuse = g.out->wasapi().held = false;
        g.p->play();
        CHECK(g.p->isPlaying() && !g.p->outputHeld(), "Lejátszás, a kizárólagos mód újra nyílik: szól");
    }
}

static void writeDsf(const std::string& path, uint32_t dsdRate, uint32_t channels,
                             const std::vector<std::vector<uint8_t>>& chBytesMsb,
                             const std::vector<uint8_t>& id3Tag) {
    constexpr uint32_t kBlockSize = 4096;
    const size_t rawPerCh = chBytesMsb[0].size();
    const uint64_t sampleCount = static_cast<uint64_t>(rawPerCh) * 8ULL;
    const size_t numBlocks = (rawPerCh + kBlockSize - 1) / kBlockSize;
    const uint64_t dataPayloadBytes = static_cast<uint64_t>(numBlocks) * kBlockSize * channels;
    const uint64_t dataChunkSize = 12ULL + dataPayloadBytes;
    const uint64_t metaOffset = id3Tag.empty() ? 0ULL : (28ULL + 52ULL + dataChunkSize);
    const uint64_t totalFileSize = 28ULL + 52ULL + dataChunkSize + id3Tag.size();

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(totalFileSize));
    auto w4 = [&](const char* id4) { out.insert(out.end(), id4, id4 + 4); };
    auto le32 = [&](uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    auto le64 = [&](uint64_t v) {
        le32(static_cast<uint32_t>(v & 0xFFFFFFFFULL));
        le32(static_cast<uint32_t>(v >> 32));
    };
    w4("DSD "); le64(28); le64(totalFileSize); le64(metaOffset);
    w4("fmt "); le64(52); le32(1); le32(0); le32(channels == 1 ? 1u : 2u); le32(channels);
    le32(dsdRate); le32(1); le64(sampleCount); le32(kBlockSize); le32(0);
    w4("data"); le64(dataChunkSize);
    for (size_t blk = 0; blk < numBlocks; ++blk) {
        for (uint32_t c = 0; c < channels; ++c) {
            for (uint32_t i = 0; i < kBlockSize; ++i) {
                const size_t idx = blk * kBlockSize + i;
                const uint8_t b = (idx < rawPerCh) ? dsd::reverseBits8(chBytesMsb[c][idx]) : 0x00u;
                out.push_back(b);
            }
        }
    }
    out.insert(out.end(), id3Tag.begin(), id3Tag.end());
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

static constexpr double kF = 1000.0;
static constexpr uint32_t kDsd = 2822400;
/** 1 kHz-es szinusz, masodfoku szigma-delta bitfolyamkent (MSB elol). */
static std::vector<uint8_t> dsdTone(double sec, double amp) {
    const size_t n = static_cast<size_t>(sec * kDsd) / 8; std::vector<uint8_t> out(n);
    double i1 = 0, i2 = 0, y = 1;
    size_t t = 0;
    for (size_t k = 0; k < n; ++k) { uint8_t b = 0; for (int j = 7; j >= 0; --j, ++t) { const double x = amp * std::sin(2 * 3.14159265358979 * kF * double(t) / kDsd); i1 += x - y; i2 += i1 - y; y = i2 >= 0 ? 1 : -1; if (y > 0) b |= uint8_t(1u << j); } out[k] = b; }
    return out;
}
static double amp(const std::vector<double>& x, double rate) {   // a kF osszetevo csucsa, egesz masodpercnyi hanyadon
    double c = 0, s = 0; const size_t per = size_t(rate / 100.0), n = x.size() / per * per;
    for (size_t i = 0; i < n; ++i) { const double p = 2 * 3.14159265358979 * kF * double(i) / rate; c += x[i] * std::cos(p); s += x[i] * std::sin(p); }
    return n ? 2 * std::sqrt(c * c + s * s) / double(n) : -1;
}

/** Egy DSD-szám kimenete a hamis ASIO-meghajtón: a bal csatorna 1 kHz-es csúcsa (natívnál a bitfolyamé) és a natív bájtok. */
struct DsdRun { double peak = -1; bool native = false; std::vector<uint8_t> bytes; };
static DsdRun recordDsd(VolumeRig& g) {
    DsdRun r;
    r.native = g.out->asio().isNativeDsdActive();
    const double rate = r.native ? kDsd : g.out->currentRate(), frames = r.native ? static_cast<double>(g.st->dsdBuf) : static_cast<double>(g.st->pcmBuf);
    const int skip = static_cast<int>(0.9 * rate / frames) + 1, all = skip + static_cast<int>(0.3 * rate / frames);
    std::vector<double> x;
    for (int i = 0; i < all; ++i) {
        if (!g.st->haveCb || !waitFor([&] { return g.out->asio().isRunning(); })) return r;
        for (int w = 0; w < 500 && g.p->bufferedFrames() < 4096 && !g.p->decodeAtEnd(); ++w) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        g.st->cb.bufferSwitch(i & 1, ASIOTrue);
        if (i < skip) continue;
        const auto& b = g.st->buf[0][i & 1];
        if (r.native) {
            for (size_t k = 0; k < g.st->payload; ++k) {
                r.bytes.push_back(b[k]);
                for (int j = 7; j >= 0; --j) x.push_back((b[k] >> j) & 1 ? 1.0 : -1.0);
            }
        } else {
            for (long k = 0; k < g.st->pcmBuf; ++k) x.push_back(reinterpret_cast<const float*>(b.data())[k]);
        }
    }
    r.peak = amp(x, rate);
    return r;
}

// [24] Natív DSD-n a digitális hangerő és a némítás nem hat: lehalkítva a szám PCM-ben, a beállított szinten szól
static void testDsdVolume() {
    std::printf("\n[24] DSD lehalkított vagy némított hangerőnél: PCM-ben, a beállított szinten; 100%%-on natívan, változatlanul\n");
    const std::string dsf = (std::filesystem::temp_directory_path() / ("aq_winout_dsd_" + std::to_string(GetCurrentProcessId()) + ".dsf")).string();
    const auto x = dsdTone(3.0, 0.25);
    writeDsf(dsf, kDsd, 2, { x, x }, {});
    const auto setup = [&](VolumeRig& g, int mute, bool check = true) {
        g.st->dsdOk = true;
        g.st->dsdRates = { static_cast<long>(kDsd) };
        g.st->pcmRates = { 44100, 48000, 88200, 176400 };
        g.dsp->setVolume(-1.0, mute);
        if (check) g.out->setDopCheck([d = g.dsp.get()] { return !d->volumeMuted() && d->volumeLevel() >= 1.0; });
        g.p->setDsdDop(true);
    };
    DsdRun plain, full, low, muted;
    { VolumeRig g(1.0); setup(g, 0, /*check=*/false); g.p->open(dsf); plain = recordDsd(g); }
    { VolumeRig g(1.0); setup(g, 0); g.p->open(dsf); full = recordDsd(g); }
    CHECK(plain.native && full.native && full.bytes.size() > 50000 && full.bytes == plain.bytes, "100%%: natív DSD, bájtra azonos a védelem nélkülivel (%zu bájt)", full.bytes.size());
    {
        VolumeRig g(0.4);
        setup(g, 0);
        g.p->open(dsf);
        low = recordDsd(g);
        CHECK(!low.native && g.p->dopFallbackReason() == "volume" && g.out->wasapi().opens == 0 && std::abs(low.peak - 0.5 * std::pow(10.0, -1.5)) < 1e-4,
              "-30 dB: PCM-ben, ASIO-n, a beállított szinten (csúcs %.5f, a 100%%-os PCM 0,5)", low.peak);
    }
    { VolumeRig g(1.0); setup(g, 1); g.p->open(dsf); muted = recordDsd(g); }
    CHECK(!muted.native && muted.peak >= 0 && muted.peak < 1e-9, "némítva: csend");
    {   // a kimenet biztosítéka: a betöltés után változik a hangerő
        VolumeRig g(1.0);
        setup(g, 0);
        std::string err;
        g.dsp->setVolume(0.4, 0);
        CHECK(!g.out->openDop(176400, [](int32_t*, size_t) {}, &err) && err == "volume" && !g.out->heldBack(), "az openDop is elutasítja lehalkítva (%s), és nem számít kiesésnek", err.c_str());
    }
    {   // natívan indul, szünet és elengedés, közben lehalkítva: folytatás PCM-ben, ugyanonnan
        VolumeRig g(1.0);
        setup(g, 0);
        g.p->open(dsf);
        const DsdRun before = recordDsd(g);
        g.p->pause();
        g.p->releaseOutput();
        const double pos = g.p->position();
        g.dsp->setVolume(0.4, 0);
        g.p->play();
        const double at = g.p->position();
        const DsdRun after = recordDsd(g);
        CHECK(before.native && pos > 0.1 && g.p->state() == FilePlayer::State::Playing && std::abs(at - pos) < 0.01 && !after.native && after.peak > 0 && after.peak < 0.016,
              "elengedés után lehalkítva folytatva: PCM-ben, ugyanonnan (%.3f s, előtte %.3f s), csúcs %.5f", at, pos, after.peak);
    }
    std::error_code ec;
    std::filesystem::remove(dsf, ec);
}

// ---------------------------------------------------------------------------------------------------------------
// Széles forrás (32 bites egész, 64 bites lebegőpontos) pontosan az eszközig: ASIO és kizárólagos WASAPI
// ---------------------------------------------------------------------------------------------------------------
/** A valódi lánc; allow = false: soha nem jelzi, hogy érintetlen, vagyis a széles út nélküli kimenet szól. */
struct ExactGate : ExclusiveDsp {
    std::unique_ptr<ChainPlayerDsp> own;   // nagy objektum: a kupacon
    ChainPlayerDsp& chain;
    bool allow;
    ExactGate(const ParamData& d, bool on) : own(std::make_unique<ChainPlayerDsp>(d)), chain(*own), allow(on) {}
    void prepare(uint32_t r, uint32_t b, int d) override { chain.prepare(r, b, d); }
    void process(float* s, size_t n) override { chain.process(s, n); }
    void flush() override { chain.flush(); }
    bool untouched() const noexcept override { return allow && chain.untouched(); }
};

template <class T>
static std::string wideWav(const char* name, uint16_t tag, const std::vector<T>& x) {
    const auto p = std::filesystem::temp_directory_path() / ("aq_winout_" + std::to_string(GetCurrentProcessId()) + "_" + name);
    std::ofstream f(p, std::ios::binary);
    const auto n = [&](uint32_t v, int k) { f.write(reinterpret_cast<const char*>(&v), k); };
    const uint32_t by = sizeof(T), data = static_cast<uint32_t>(x.size() * by);
    f.write("RIFF", 4); n(36 + data, 4); f.write("WAVEfmt ", 8); n(16, 4); n(tag, 2); n(2, 2); n(44100, 4); n(44100 * 2 * by, 4); n(2 * by, 2); n(by * 8, 2);
    f.write("data", 4); n(data, 4); f.write(reinterpret_cast<const char*>(x.data()), data);
    return p.string();
}

/** A fájl lejátszása ASIO-n; a két csatorna bájtjai felváltva, az eleji csend nélkül. T: a meghajtó mintája. */
template <class T>
static std::vector<T> playAsio(const std::string& file, ASIOSampleType type, bool allow, double level, bool* takes = nullptr) {
    auto st = std::make_shared<DrvState>();
    st->pcmType = type;
    auto own = makeOut(st);
    TestOut* out = own.get();
    ExactGate dsp(transparentParams(), allow);
    dsp.chain.setVolume(level, 0);
    out->setExclusiveDsp(&dsp);
    out->setAsio(true, "");
    std::vector<T> got;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(std::move(own)) };
    if (!p.open(file) || !waitFor([&] { return st->haveCb; })) return got;
    if (takes) *takes = out->takesExact();
    const size_t skip = 44100u * FilePlayer::kRateSettleMs / 1000 * 2;
    long idx = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (p.state() == FilePlayer::State::Playing && std::chrono::steady_clock::now() < until) {
        if (p.bufferedFrames() < 256 && !p.decodeAtEnd()) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue; }
        st->cb.bufferSwitch(idx, ASIOTrue);
        for (size_t i = 0; i < 256; ++i)
            for (int c = 0; c < 2; ++c) {
                T v;
                std::memcpy(&v, st->buf[c][idx].data() + i * sizeof(T), sizeof(T));
                got.push_back(v);
            }
        idx ^= 1;
        if (p.decodeAtEnd() && p.bufferedFrames() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(st->guardsOk() && p.underruns() == 0, "a meghajtó puffere mögötti bájtok épek, nincs kihagyás");
    p.stop();
    got.erase(got.begin(), got.begin() + static_cast<std::ptrdiff_t>(std::min(got.size(), skip)));
    return got;
}

static void testExactOutputs() {
    std::printf("\n[5.8-P4] Széles forrás: a minták pontosan az ASIO- és a kizárólagos WASAPI-kimenetig\n");
    std::vector<int32_t> src = { INT32_MIN, INT32_MAX, 1, -1, (1 << 24) + 1, -(1 << 24) - 1, 0, INT32_MAX - 1 };
    uint32_t seed = 1;
    while (src.size() < 30000) { seed = seed * 1664525u + 1013904223u; src.push_back(static_cast<int32_t>(seed)); }
    std::vector<double> dbl = { 1.0, -1.0, 1.0 - std::ldexp(1.0, -50), std::ldexp(1.0, -40), 0.0, -0.75 };
    while (dbl.size() < 30000) dbl.push_back(std::sin(static_cast<double>(dbl.size()) * 0.0371) * 0.93);
    const std::string i32 = wideWav("i32.wav", 1, src), f64 = wideWav("f64.wav", 3, dbl);
    const auto starts = [](const auto& got, const auto& want) { return got.size() >= want.size() && std::equal(want.begin(), want.end(), got.begin()); };
    const auto asFloat = [](double v) { return static_cast<double>(static_cast<float>(v)); };
    {
        bool takes = false;
        const auto now = playAsio<int32_t>(i32, ASIOSTInt32LSB, true, 1.0, &takes);
        const auto old = playAsio<int32_t>(i32, ASIOSTInt32LSB, false, 1.0);
        bool today = old.size() >= src.size();
        for (size_t i = 0; today && i < src.size(); ++i) today = old[i] == pcm::toInt32Code(asFloat(src[i] / 2147483648.0));
        CHECK(takes && starts(now, src) && today, "ASIO, 32 bites egész: minden minta bitre a fájlé (a float úton kerekedne)");
        const auto half = playAsio<int32_t>(i32, ASIOSTInt32LSB, true, 0.5), halfOld = playAsio<int32_t>(i32, ASIOSTInt32LSB, false, 0.5);
        CHECK(half.size() >= src.size() && starts(halfOld, std::vector<int32_t>(half.begin(), half.begin() + static_cast<std::ptrdiff_t>(src.size()))),
              "ASIO, hangerő 50 %%: bitre a széles út nélküli kimenet");
    }
    {
        bool takes = false;
        CHECK(starts(playAsio<double>(f64, ASIOSTFloat64LSB, true, 1.0, &takes), dbl) && takes, "ASIO, 64 bites lebegőpontos: minden minta bitre a fájlé");
        std::vector<double> want;
        for (const int32_t v : src) want.push_back(v / 2147483648.0);
        CHECK(starts(playAsio<double>(i32, ASIOSTFloat64LSB, true, 1.0), want), "ASIO, 64 bites lebegőpontos: a 32 bites egész fájl is pontos");
        std::vector<float> wantF;
        for (const int32_t v : src) wantF.push_back(static_cast<float>(v / 2147483648.0));
        CHECK(starts(playAsio<float>(i32, ASIOSTFloat32LSB, true, 1.0, &takes), wantF) && !takes, "ASIO, 32 bites lebegőpontos: marad a float, és a kimenet nem jelez pontos utat");
    }
    {
        // WASAPI: a formátumok sorrendje és egy periódus, eszköz nélkül
        const auto normal = WasapiPlayerOutput::exclusiveFormats(false), wide = WasapiPlayerOutput::exclusiveFormats(true);
        CHECK(normal.size() == 5 && wide.size() == 5 && normal[0].isFloat && WasapiPlayerOutput::isInt32(normal[1]) && WasapiPlayerOutput::isInt32(wide[0]) &&
              wide[1].isFloat && wide[2].valid == 24 && normal[4].bits == 16,
              "WASAPI: csak a széles számmal induló folyamnál előzi meg a 32 bites egész a lebegőpontost");
        const WasapiFormat int32 = wide[0], flt = wide[1], int24 = wide[2];
        const size_t n = 512;
        const PlayerOutput::RenderWideFn give = [&](float* s, double* x, size_t frames) {
            for (size_t i = 0; i < frames * 2; ++i) { const double v = src[i] / 2147483648.0; s[i] = static_cast<float>(v); if (x) x[i] = v; }
            return x != nullptr;
        };
        const auto run = [&](const WasapiFormat& f, bool allow, double level) {
            ExactGate dsp(transparentParams(), allow);
            dsp.chain.setVolume(level, 0);
            dsp.prepare(44100, n, f.ditherBits);
            std::vector<float> tmp(n * 2);
            std::vector<double> ex(n * 2);
            std::vector<BYTE> out(n * 8);
            for (int k = 0; k < 2; ++k)   // az első periódusban a lánc még felúsztat (prepare)
                WasapiPlayerOutput::renderExclusive(give, &dsp, tmp.data(), WasapiPlayerOutput::isInt32(f) ? ex.data() : nullptr, n, out.data(), f);
            return out;
        };
        CHECK(std::memcmp(run(int32, true, 1.0).data(), src.data(), n * 8) == 0 && run(int32, false, 1.0) != run(int32, true, 1.0),
              "WASAPI, 32 bites egész: minden minta bitre a fájlé");
        CHECK(run(int32, true, 0.5) == run(int32, false, 0.5) && run(flt, true, 1.0) == run(flt, false, 1.0) && run(int24, true, 1.0) == run(int24, false, 1.0),
              "WASAPI: hangerőnél, lebegőpontos és 24 bites formátumnál bitre a széles út nélküli kimenet");
    }
    {
        // A lejátszó csak a széles számmal induló folyamot jelzi; a megosztott (hamis WASAPI) út nem kap pontos mintát
        const std::string s16 = wideWav("i16.wav", 1, std::vector<int16_t>(8000, 100));
        for (const auto& [file, want] : { std::pair{ i32, true }, { s16, false }, { f64, true } }) {
            auto own = std::make_unique<TestOut>(std::make_unique<FakeWasapi>(), std::make_unique<AsioPlayerOutput>());
            TestOut* out = own.get();
            FilePlayer p{ std::unique_ptr<PlayerOutput>(std::move(own)) };
            const bool ok = p.open(file);
            CHECK(ok && out->wasapi().wideFirst == want && !out->takesExact(), "a hangfolyam %s számmal indul, a kimenet ezt tudja", want ? "széles" : "nem széles");
        }
        std::error_code ec;
        std::filesystem::remove(s16, ec);
    }
    std::error_code ec;
    std::filesystem::remove(i32, ec);
    std::filesystem::remove(f64, ec);
}

int main() {
    std::printf("========================================================\n");
    std::printf(" Aqulify – Windows kimenet-váltó (WASAPI / ASIO) teszt\n");
    std::printf("========================================================\n");

    std::printf("\n[1] ASIO kikapcsolva: a WASAPI szól\n");
    {
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        std::string err;
        CHECK(out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.1f); }, &err) && out->wasapi().opens == 1,
              "WASAPI-n nyílt meg (WASAPI-megnyitások: %d)", out->wasapi().opens);
        CHECK(!out->asioActive() && st->inits == 0, "az ASIO-meghajtó nem töltődött be (init: %d)", st->inits);
        json::Value v;
        CHECK(parseStatus(out->statusJson(0.0), v) && !v.get("asio"), "az állapotban nincs \"asio\" objektum, ha nem kérték");
        CHECK(out->consumedFrames() == 7 && out->supportedRates().size() == 2, "a WASAPI-kimenet adatai jönnek át");
        out->close();
    }

    std::printf("\n[2] ASIO bekapcsolva, működő meghajtó (32 bit float): a DSP a motorban fut\n");
    {
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        const bool ok = out->open(96000, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.4f); }, &err);
        CHECK(ok && out->asioActive() && out->wasapi().opens == 0, "ASIO-n nyílt meg, a WASAPI nem (err='%s')", err.c_str());
        CHECK(dsp.rate == 96000 && dsp.block == 256 && dsp.dither == 0,
              "a DSP prepare: %u Hz, %u keret, dither %d (várt: 96000, 256, 0)", dsp.rate, dsp.block, dsp.dither);
        CHECK(out->exclusiveActive() && !out->dopActive() && out->currentRate() == 96000 && out->settlesOnRateChange(),
              "kizárólagosként viselkedik (a DSP-lánc és a digitális hangerő a motorban)");
        out->setActive(true);
        waitFor([&] { return st->haveCb; });
        st->cb.bufferSwitch(0, ASIOTrue);
        float l0 = 0, r0 = 0;
        std::memcpy(&l0, st->buf[0][0].data(), 4);
        std::memcpy(&r0, st->buf[1][0].data(), 4);
        CHECK(l0 == 0.2f && r0 == 0.2f && dsp.processed == 1, "a pufferbe a DSP-n átment jel került (0,4 × 0,5 = %.3f / %.3f)", l0, r0);
        CHECK(out->consumedFrames() == 256, "consumedFrames = %llu (várt 256)", static_cast<unsigned long long>(out->consumedFrames()));
        CHECK(st->guardsOk(), "a meghajtó pufferei mögötti őrbájtok sértetlenek");
        json::Value v;
        const std::string s = out->statusJson(1.5);
        const bool parsed = parseStatus(s, v);
        const json::Value* a = parsed ? v.get("asio") : nullptr;
        CHECK(a && a->get("active") && a->get("active")->b && a->get("format") && a->get("format")->str == "32 bit float" &&
              a->get("buffer") && a->get("buffer")->num == 256 && v.get("quantum") && v.get("quantum")->num == 256,
              "állapot: asio.active, formátum, puffer (%s)", s.substr(0, 160).c_str());
        out->close();
        CHECK(!out->asioActive() && out->consumedFrames() == 0, "zárás után nincs aktív kimenet");
    }

    std::printf("\n[2b] A lánc késleltetése és ürítése a használt kimeneten (K16)\n");
    {
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st);
        HalfDsp dsp;
        dsp.latency = 1000;
        out->setExclusiveDsp(&dsp);
        CHECK(out->dspLatencyFrames() == 0, "zárt kimeneten nincs késleltetés");
        std::string err;
        auto silence = [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); };
        out->open(44100, silence, &err);
        CHECK(out->dspLatencyFrames() == 4321, "WASAPI: a WASAPI-kimenet késleltetése jön át (%llu)",
              static_cast<unsigned long long>(out->dspLatencyFrames()));
        out->flush();
        CHECK(out->wasapi().flushes == 1 && dsp.flushes == 0, "WASAPI: az ürítés a WASAPI-kimenethez jut (a láncot az a saját szálán üríti)");

        out->setAsio(true, "");
        out->open(96000, silence, &err);
        CHECK(out->asioActive() && out->dspLatencyFrames() == 1000, "ASIO: a lánc késleltetése (%llu, várt 1000)",
              static_cast<unsigned long long>(out->dspLatencyFrames()));
        out->lock();
        out->flush();
        out->unlock();
        CHECK(dsp.flushes == 1 && out->wasapi().flushes == 1, "ASIO: az ürítés a láncot is üríti (%d)", dsp.flushes);
        out->close();
        CHECK(out->dspLatencyFrames() == 0, "zárás után nincs késleltetés");

        // DSD-nél a lánc kimarad: nincs késleltetése, és nincs mit üríteni
        st->dsdOk = true;
        const bool dop = out->openDop(176400, [](int32_t* s, size_t n) { std::fill(s, s + n * 2, 0); }, &err);
        out->lock();
        out->flush();
        out->unlock();
        CHECK(dop && out->dopActive() && out->dspLatencyFrames() == 0 && dsp.flushes == 1, "ASIO natív DSD: késleltetés 0, a lánc nem ürül (%s)", err.c_str());
        out->close();
    }

    // A teljes út: a valódi lejátszó a váltón és az ASIO-kimeneten át, egy valóban késleltető lánccal
    std::printf("\n[2c] A szám vége és a tekerés késleltető lánccal, ASIO-n (K16)\n");
    {
        constexpr size_t kLat = 8192;
        struct DelayDsp : ExclusiveDsp {
            std::vector<float> line = std::vector<float>(kLat * 2, 0.0f);
            size_t pos = 0;
            std::atomic<bool> flushReq{ false };
            void prepare(uint32_t, uint32_t, int) override { flushReq = true; }
            void process(float* s, size_t n) override {
                if (flushReq.exchange(false)) std::fill(line.begin(), line.end(), 0.0f);
                for (size_t i = 0; i < n * 2; ++i) { std::swap(s[i], line[pos]); pos = (pos + 1) % line.size(); }
            }
            size_t latencySamples() const override { return kLat; }
            void flush() override { flushReq = true; }
        };
        const uint32_t sr = 44100;
        const size_t len = sr / 2;   // 0,5 s: az első negyede +0,25, utána -0,25
        const auto path = std::filesystem::temp_directory_path() / ("aq_winout_k16_" + std::to_string(GetCurrentProcessId()) + ".wav");
        {
            std::ofstream f(path, std::ios::binary);
            auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
            auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
            f.write("RIFF", 4); u32(static_cast<uint32_t>(36 + len * 8)); f.write("WAVEfmt ", 8);
            u32(16); u16(3); u16(2); u32(sr); u32(sr * 8); u16(8); u16(32);
            f.write("data", 4); u32(static_cast<uint32_t>(len * 8));
            for (size_t i = 0; i < len * 2; ++i) { const float v = i < len / 2 ? 0.25f : -0.25f; f.write(reinterpret_cast<const char*>(&v), 4); }
        }
        auto st = std::make_shared<DrvState>();
        auto own = makeOut(st);
        TestOut* out = own.get();
        DelayDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        {
            FilePlayer p{ std::unique_ptr<PlayerOutput>(std::move(own)) };
            // Egy periódus a meghajtó visszahívásával; a bal csatorna mintái a `heard` végére
            std::vector<float> heard;
            long idx = 0;
            auto period = [&] {
                st->cb.bufferSwitch(idx, ASIOTrue);
                const auto* b = reinterpret_cast<const float*>(st->buf[0][idx].data());
                heard.insert(heard.end(), b, b + 256);
                idx ^= 1;
            };
            const bool opened = p.open(path.string());
            CHECK(opened && out->asioActive() && waitFor([&] { return st->haveCb; }), "a szám ASIO-n szól");
            if (opened) {
                // Szám vége: a meghajtó addig kér adatot, amíg a lejátszó le nem áll
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
                while (p.state() != FilePlayer::State::Ended && std::chrono::steady_clock::now() < until) {
                    period();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                size_t sounded = 0;
                for (float v : heard) sounded += v == 0.25f || v == -0.25f;
                CHECK(p.state() == FilePlayer::State::Ended && sounded == len,
                      "a szám vége is megszólal: %zu / %zu keret (a lánc %zu keretet késleltet)", sounded, len, kLat);

                // Tekerés a szám elejéről a végére: a láncban várakozó régi (+0,25) hang nem szólhat
                p.play();
                heard.clear();
                waitFor([&] { period(); return !heard.empty() && heard.back() == 0.25f; });
                CHECK(!heard.empty() && heard.back() == 0.25f, "újraindítva a szám eleje szól");
                p.seek(0.3);
                heard.clear();
                waitFor([&] { period(); return heard.back() == -0.25f; });
                size_t old = 0;
                for (float v : heard) old += v == 0.25f;
                CHECK(heard.back() == -0.25f && old == 0, "tekerés után csak az új rész szól (régi hang: %zu keret)", old);
            }
            p.stop();
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    std::printf("\n[3] ASIO 24 bites egész: a lánc dithere 24 bit, a bájtok a specifikáció szerint\n");
    {
        auto st = std::make_shared<DrvState>();
        st->pcmType = ASIOSTInt24LSB;
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.5f); }, &err);
        out->setActive(true);
        waitFor([&] { return st->haveCb; });
        st->cb.bufferSwitch(1, ASIOTrue);
        const uint8_t* b = st->buf[0][1].data();
        // 0,5 × 0,5 = 0,25 → 0,25 · 2^23 = 2097152 = 0x200000 → kis-endián 00 00 20
        CHECK(dsp.dither == 24 && b[0] == 0x00 && b[1] == 0x00 && b[2] == 0x20 && b[3] == 0x00 && b[5] == 0x20,
              "dither %d, első minta %02X %02X %02X (várt 00 00 20)", dsp.dither, b[0], b[1], b[2]);
        CHECK(st->guardsOk() && st->payload == 256 * 3, "24 bites puffer: %zu bájt, őrbájtok sértetlenek", st->payload);
        CHECK(out->quantExact() && out->directOutput().intBits == 24 && !out->directOutput().measuredExact, "24 bites egészre bitpontosnak jelzi; a jelút 24 egész bitet kap, mérés nélkül");
        out->close();
    }

    std::printf("\n[4] 16 bites ASIO: dither 16, nem bitpontosnak jelzi\n");
    {
        auto st = std::make_shared<DrvState>();
        st->pcmType = ASIOSTInt16LSB;
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err);
        CHECK(dsp.dither == 16 && !out->quantExact() && out->directOutput().intBits == 16, "dither %d, quantExact %d, egész bitek: %d", dsp.dither, out->quantExact() ? 1 : 0, out->directOutput().intBits);
        out->close();
    }

    std::printf("\n[5] Nincs ASIO-meghajtó: nincs önműködő váltás WASAPI-ra, a hiba az állapotban\n");
    {
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st, /*driverPresent=*/false);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        const bool ok = out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err);
        CHECK(!ok && out->heldBack() && !out->asioActive() && out->wasapi().opens == 0 && out->asioError() == "no_driver" && err == "no_driver",
              "a kimenet nem nyílik meg, a WASAPI-t nem próbálja (%d megnyitás), asioError='%s'", out->wasapi().opens, out->asioError().c_str());
        json::Value v;
        const bool parsed = parseStatus(out->statusJson(0.0), v);
        const json::Value* a = parsed ? v.get("asio") : nullptr;
        CHECK(a && a->get("want") && a->get("want")->b && a->get("active") && !a->get("active")->b && a->get("error") &&
              a->get("error")->str == "no_driver", "állapot: asio.want=true, active=false, error=no_driver");
        CHECK(out->supportedRates() == std::vector<uint32_t>({ 44100, 48000 }), "meghajtó nélkül a WASAPI mintavételei");
        out->close();
    }

    testVolumeGuard();
    testDsdVolume();

    std::printf("\n[6] Mintavételek ASIO-n: a meghajtó szerint\n");
    {
        auto st = std::make_shared<DrvState>();
        st->pcmRates = { 44100, 88200, 176400, 768000 };
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        const auto r = out->supportedRates();
        CHECK(r == std::vector<uint32_t>({ 44100, 88200, 176400, 768000 }), "supportedRates a meghajtóé (%zu db)", r.size());
        out->setAsio(false, "");
        CHECK(out->supportedRates() == std::vector<uint32_t>({ 44100, 48000 }), "ASIO nélkül a WASAPI-é");
    }

    std::printf("\n[7] Natív DSD ASIO-n; ha a meghajtó nem tudja, nincs WASAPI-DoP kísérlet\n");
    {
        auto st = std::make_shared<DrvState>();
        st->dsdOk = true;
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        const bool ok = out->openDop(176400, [](int32_t* d, size_t n) {
            for (size_t i = 0; i < n * 2; ++i) d[i] = static_cast<int32_t>((((i / 2) & 1u) ? 0xFAu : 0x05u) << 16 | 0x9669u);
        }, &err);
        CHECK(ok && out->asioActive() && out->dopActive(), "natív DSD ASIO-n nyílt meg (err='%s')", err.c_str());
        out->setActive(true);
        waitFor([&] { return st->haveCb; });
        st->cb.bufferSwitch(0, ASIOTrue);
        CHECK(st->payload == 4096 / 8 && st->guardsOk() && st->buf[0][0][0] == 0x96 && st->buf[0][0][1] == 0x69,
              "DSD-puffer %zu bájt (4096 bit / 8), bájtok %02X %02X, őrbájtok sértetlenek", st->payload, st->buf[0][0][0],
              st->buf[0][0][1]);
        CHECK(out->consumedFrames() == 4096 / 16, "consumedFrames = %llu (4096 / 16 DoP-keret)",
              static_cast<unsigned long long>(out->consumedFrames()));
        CHECK(dsp.processed == 0, "natív DSD-ben a DSP-lánc kimarad");
        out->close();

        auto st2 = std::make_shared<DrvState>();
        st2->dsdOk = false;
        st2->pcmRates = { 44100 };   // DoP-rátát (176,4 kHz) PCM-ben sem tud
        auto out2 = makeOut(st2);
        out2->setExclusiveDsp(&dsp);
        out2->setAsio(true, "");
        std::string err2;
        const bool ok2 = out2->openDop(176400, [](int32_t*, size_t) {}, &err2);
        CHECK(!ok2 && err2 == "format" && out2->wasapi().dopOpens == 0,
              "elutasítás: false, '%s', WASAPI-DoP nem próbált (%d)", err2.c_str(), out2->wasapi().dopOpens);
        CHECK(out2->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err2) && out2->asioActive(),
              "a PCM-re alakított hang ASIO-n szól");
        out2->close();
    }

    std::printf("\n[8] Váltás ASIO ↔ WASAPI újranyitással, zárak\n");
    {
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err);
        const bool wasAsio = out->asioActive();
        out->lock();
        out->flush();
        out->unlock();
        out->setAsio(false, "");
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err);
        CHECK(wasAsio && !out->asioActive() && out->wasapi().opens == 1, "ASIO → WASAPI váltás újranyitással");
        out->setAsio(true, "");
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err);
        CHECK(out->asioActive() && out->wasapi().closes >= 1, "WASAPI → ASIO vissza, a WASAPI bezárult");
        out->close();
    }

    std::printf("\n[8b] A meghajtó resetet kér: a váltó egyszer jelzi az újranyitást, az ok az állapotban\n");
    {
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st);
        HalfDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err);
        out->setActive(true);
        waitFor([&] { return st->haveCb; });
        CHECK(!out->asioNeedsReopen(), "szóló ASIO-n nincs újranyitási jelzés");
        st->cb.asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
        const bool stopped = waitFor([&] { return !out->asio().isOpen(); });
        CHECK(stopped && out->asioNeedsReopen(), "reset után a hangfolyam leállt, és a váltó újranyitást kér");
        out->acknowledgeAsioStop();
        CHECK(!out->asioNeedsReopen(), "a jelzés egyszeri (nyugtázás után nincs)");
        json::Value v;
        const bool parsed = parseStatus(out->statusJson(0.0), v);
        const json::Value* a = parsed ? v.get("asio") : nullptr;
        CHECK(a && a->get("error") && a->get("error")->str == "reset", "állapot: asio.error = reset");
        CHECK(out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.0f); }, &err) && out->asioActive() &&
              !out->asioNeedsReopen(), "az újranyitás után ismét ASIO-n szól");
        out->close();
    }

    std::printf("\n[9] Beállítás: asio / asioDriver JSON\n");
    {
        audioopt::AudioOptions o;
        o.asio = true;
        o.asioDriver = "My \"DAC\" \\ Á";
        json::Value v;
        const std::string j = audioopt::toJson(o);
        const bool p = json::parse(j, v);
        const audioopt::AudioOptions back = audioopt::fromJson(v);
        CHECK(p && back.asio && back.asioDriver == o.asioDriver && back == o, "oda-vissza (idézőjel, visszaper, ékezet): '%s'",
              back.asioDriver.c_str());
        json::Value old;
        json::parse("{\"exclusive\":true}", old);
        const audioopt::AudioOptions o2 = audioopt::fromJson(old);
        CHECK(!o2.asio && o2.asioDriver.empty(), "régi JSON: ASIO ki, nincs meghajtó");
        json::Value bad;
        json::parse("{\"asio\":true,\"asioDriver\":\"a\\u0001b\"}", bad);
        CHECK(audioopt::fromJson(bad).asioDriver.empty(), "vezérlőkarakteres meghajtónév elvetve");
    }

    std::printf("\n[10] A lejátszó újranyitja a kimenetet (FilePlayer::reopenOutput)\n");
    {
        // a kimenet „órajelre áll be” (mint kizárólagos WASAPI-n és ASIO-n): ilyenkor az azonos mintavételű open()
        // csak a számot cseréli – a reopenOutput()-nak ennek ellenére új hangfolyamot kell nyitnia
        struct CountOut : PlayerOutput {
            std::atomic<int> opens{0};
            bool open(uint32_t, RenderFn, std::string*) override { ++opens; return true; }
            void close() override {}
            void setActive(bool) override {}
            void lock() override {}
            void unlock() override {}
            bool settlesOnRateChange() const override { return true; }
        };
        auto co = std::make_unique<CountOut>();
        CountOut* cop = co.get();
        FilePlayer fp(std::move(co));
        fp.reopenOutput();
        CHECK(cop->opens == 0, "betöltött szám nélkül nem nyit (%d)", cop->opens.load());
        // 1 másodperces, 44,1 kHz-es 16 bites sztereó WAV
        // folyamatonként egyedi név: párhuzamosan futó példányok ne írják / töröljék egymás fájlját
        const std::filesystem::path wav = std::filesystem::temp_directory_path() /
                                          ("aq_winout_test_" + std::to_string(GetCurrentProcessId()) + ".wav");
        {
            const uint32_t sr = 44100, n = sr;
            const uint32_t dataBytes = n * 4;
            std::ofstream f(wav, std::ios::binary);
            auto u32 = [&](uint32_t x) { f.write(reinterpret_cast<const char*>(&x), 4); };
            auto u16 = [&](uint16_t x) { f.write(reinterpret_cast<const char*>(&x), 2); };
            f.write("RIFF", 4); u32(36 + dataBytes); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(2); u32(sr);
            u32(sr * 4); u16(4); u16(16); f.write("data", 4); u32(dataBytes);
            std::vector<char> z(dataBytes, 0);
            f.write(z.data(), z.size());
        }
        std::string err;
        const bool opened = fp.open(wav.string(), &err);
        const int afterOpen = cop->opens;
        fp.reopenOutput();
        CHECK(opened && afterOpen >= 1 && cop->opens == afterOpen + 1, "szóló számnál újranyit (%d → %d)", afterOpen, cop->opens.load());
        const int afterReopen = cop->opens;
        fp.open(wav.string(), &err);
        CHECK(cop->opens == afterReopen, "a következő, azonos mintavételű szám nem nyit új hangfolyamot (a kényszer egyszeri: %d → %d)",
              afterReopen, cop->opens.load());
        fp.stop();
        std::error_code ec;
        std::filesystem::remove(wav, ec);
    }

    std::printf("\n[9] Equalizer APO a lejátszóeszközön (2.6.1: a regisztrációs adatbázisból, csak olvasva)\n");
    {
        using win::endpointKeyFromId;
        CHECK(endpointKeyFromId(L"{0.0.0.00000000}.{56869ca8-1234-4abc-8def-0123456789ab}") ==
                  L"{56869ca8-1234-4abc-8def-0123456789ab}",
              "a WASAPI-azonosítóból a regisztrációs kulcs");
        CHECK(endpointKeyFromId(L"").empty() && endpointKeyFromId(L"{0.0.0.00000000}").empty() &&
                  endpointKeyFromId(L"{0.0.0.00000000}.{rövid}").empty(),
              "hibás azonosítóból üres kulcs (ismeretlen, nincs riasztás)");
        CHECK(win::isEqApoClassName(L"EqualizerAPO Pre-Mix Class") && win::isEqApoClassName(L"EqualizerAPO Post-Mix Class") &&
                  !win::isEqApoClassName(L"Realtek Audio Effects") && !win::isEqApoClassName(L""),
              "az Equalizer APO osztálynév felismerése (más gyártó effektje nem az)");
        CHECK(win::isVendorApoClassName(L"MaxxAudioAPO Class") && win::isVendorApoClassName(L"RtkAPOMFX2 Class") &&
                  !win::isVendorApoClassName(L"EqualizerAPO Pre-Mix Class") &&
                  !win::isVendorApoClassName(L"Microsoft Audio Engine") &&
                  !win::isVendorApoClassName(L"WM LFX APO") && !win::isVendorApoClassName(L"WM GFX APO") &&
                  !win::isVendorApoClassName(L"CplPage Class") && !win::isVendorApoClassName(L""),
              "gyártói APO osztálynevek felismerése (Equalizer APO és Windows alap APO-k kizárva)");
        CHECK(win::apoOnRenderDevice(L"nem-azonosito") == ApoOnDevice::Unknown, "értelmezhetetlen azonosító: ismeretlen");
        CHECK(win::vendorAposOnRenderDevice(L"nem-azonosito").empty(), "értelmezhetetlen azonosító: nincs gyártói APO");
        // A gép valódi eszközei: a lista és az egyenkénti lekérdezés ugyanazt mondja
        const auto devs = win::listRenderDevices();
        bool consistent = true;
        for (const auto& d : devs) {
            const std::wstring devId = L"{0.0.0.00000000}." + d.key;
            const ApoOnDevice one = win::apoOnRenderDevice(devId);
            if (one != d.apo) consistent = false;
            const auto vend = win::vendorAposOnRenderDevice(devId);
            std::printf("         %s %-60s APO: %s (gyártói: %zu)\n", d.active ? "[aktív]" : "[ -   ]", d.name.c_str(),
                        d.apo == ApoOnDevice::Yes ? "igen" : d.apo == ApoOnDevice::No ? "nem" : "?", vend.size());
        }
        CHECK(consistent, "a lista és az egyenkénti lekérdezés egyezik (%zu eszköz)", devs.size());
    }

    std::printf("\n[11] Őrszem: a rendszerhang-figyelő (loopback) szála jelez; leállítás után nincs beragadás\n");
    if (std::getenv("AQ_NO_AUDIO_DEVICE")) {   // olyan gépen, ahol a teszt nem nyithat valódi hangeszközt
        std::printf("  [KIHAGYVA] AQ_NO_AUDIO_DEVICE: a valódi lehallgatás nem nyílik meg\n");
    } else {
        auto findHb = [](const char* name) -> const aq::wd::Slot* {
            const aq::wd::Slot* slots = aq::wd::Registry::global().slots();
            for (int i = 0; i < aq::wd::kMaxSlots; ++i)
                if (slots[i].used.load() && std::strncmp(slots[i].name, name, aq::wd::kNameLen) == 0) return &slots[i];
            return nullptr;
        };
        // Valódi WASAPI: hangeszközzel a rögzítés ciklusa, eszköz nélkül (pl. CI) az újrapróbálkozás ciklusa fut
        win::WasapiLoopback lb;
        aq::wd::Watchdog wd(aq::wd::Registry::global(), 0.5);
        lb.start();
        const aq::wd::Slot* s = nullptr;
        for (int i = 0; i < 200 && !(s && s->lastNs.load() > 0); ++i) {
            s = findHb("loopback");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(s != nullptr && s->lastNs.load() > 0, "a szál regisztrált és jelzett (loopback)");
        int stalls = 0;
        int64_t first = s ? s->lastNs.load() : 0;
        for (int i = 0; i < 50; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            for (const auto& e : wd.check(aq::wd::nowNs())) stalls += (e.thread == "loopback" && !e.recovered) ? 1 : 0;
        }
        const int64_t last = s ? s->lastNs.load() : 0;
        const char* label = s ? s->label.load() : "";
        CHECK(last > first, "a ciklus közben jelez (1 s alatt %.0f ms-mal későbbi szívverés, címke: \"%s\", eszköz: %s)",
              (last - first) / 1e6, label ? label : "", lb.active() ? "rögzít" : "nincs / újrapróbálkozik");
        CHECK(label && std::strncmp(label, "loopback:", 9) == 0, "a címke a ciklus helyét mondja");
        CHECK(stalls == 0, "futás közben nincs beragadás-jelzés (küszöb 0,5 s)");
        lb.stop();
        for (int i = 0; i < 40; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            for (const auto& e : wd.check(aq::wd::nowNs())) stalls += (e.thread == "loopback" && !e.recovered) ? 1 : 0;
        }
        CHECK(findHb("loopback") == nullptr, "leállítás után a szál kikerült a regiszterből");
        CHECK(stalls == 0, "leállítás után nincs beragadás-jelzés");
    }

    std::printf("\n[12] A hangeszköz alapformátuma a regisztrációs adatbázisból ({f19f064d-…},0, COM nélkül)\n");
    {
        const wchar_t* sub = L"Software\\AqulifyDevFmtTest_1b\\{00000000-1111-2222-3333-444444444444}\\Properties";
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\AqulifyDevFmtTest_1b");
        HKEY k = nullptr;
        bool made = RegCreateKeyExW(HKEY_CURRENT_USER, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS;
        // Egy valódi végpont értéke: 8 bájtos fejléc + WAVEFORMATEXTENSIBLE (48 kHz, 24 bit 32 bites tárolóban, sztereó)
        const uint8_t blob[] = { 0x41, 0, 0, 0, 1, 0, 0, 0, 0xfe, 0xff, 2, 0, 0x80, 0xbb, 0, 0, 0, 0xdc, 5, 0, 8, 0, 0x20, 0,
                                 0x16, 0, 0x18, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 };
        if (made) {
            made = RegSetValueExW(k, L"{f19f064d-082c-4e27-bc73-6882a1bb8e4c},0", 0, REG_BINARY, blob, sizeof(blob)) == ERROR_SUCCESS;
            RegCloseKey(k);
        }
        const std::string got = aq::devfmt::readRegistry(HKEY_CURRENT_USER, sub);
        CHECK(made && got == "48000 Hz, 24 bit (32-bit container), 2 ch, PCM", "a bináris érték kiolvasva: \"%s\"", got.c_str());
        const std::string none = aq::devfmt::readRegistry(HKEY_CURRENT_USER, L"Software\\AqulifyDevFmtTest_1b\\nincs\\Properties");
        CHECK(none.empty(), "hiányzó kulcs: üres szöveg");
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\AqulifyDevFmtTest_1b");
        // A gép valódi aktív eszközei (csak kiírás: a formátum a beállítástól függ)
        for (const auto& d : win::listRenderDevices()) {
            if (!d.active) continue;
            const std::string f = aq::devfmt::readRegistry(HKEY_LOCAL_MACHINE, std::wstring(win::apo_detail::renderBase()) + d.key + L"\\Properties");
            std::printf("         %-60s %s\n", d.name.c_str(), f.empty() ? "?" : f.c_str());
        }
    }

    std::printf("\n[13] Rendszerhang-felmintavételezés: virtuális kábel választás és visszacsatolás-védelem\n");
    {
        using win::WasapiEndpointInfo;
        const std::vector<WasapiEndpointInfo> onlyReal = {
            { L"dev-dac", "dev-dac", "Speakers (USB HiFi DAC)", false, true }
        };
        const auto pNoVirt = win::chooseWinBridgeDevices(onlyReal, "", false);
        CHECK(!pNoVirt.ok && pNoVirt.reason == "no_virtual_device", "virtuális kábel nélkül: no_virtual_device");

        const std::vector<WasapiEndpointInfo> virtAndDac = {
            { L"dev-vb", "dev-vb", "CABLE Input (VB-Audio Virtual Cable)", true, true },
            { L"dev-dac", "dev-dac", "Speakers (USB HiFi DAC)", false, false }
        };
        const auto pOk = win::chooseWinBridgeDevices(virtAndDac, "", false);
        CHECK(pOk.ok && pOk.captureId == L"dev-vb" && pOk.outputId == L"dev-dac" && pOk.captureId != pOk.outputId,
              "VB-Cable (default) -> USB HiFi DAC párosítás, visszacsatolás nélkül");

        const std::vector<WasapiEndpointInfo> onlyVirt = {
            { L"dev-vb", "dev-vb", "CABLE Input (VB-Audio Virtual Cable)", true, true }
        };
        const auto pLoop = win::chooseWinBridgeDevices(onlyVirt, "", false);
        CHECK(!pLoop.ok && pLoop.reason == "no_output_device",
              "csak virtuális kábel (fizikai DAC nélkül): nem indul visszacsatolásba");

        const auto pAsio = win::chooseWinBridgeDevices(onlyVirt, "", true);
        CHECK(pAsio.ok && pAsio.captureId == L"dev-vb" && pAsio.outputName == "ASIO",
              "ASIO módban csak a virtuális kábel is elegendő a rögzítéshez");

        // A kábel már az alapértelmezett: a megjegyzett DAC legyen a kimenet, ne az első valódi eszköz
        const std::vector<WasapiEndpointInfo> cableDefault = {
            { L"dev-hdmi", "dev-hdmi", "Monitor (HDMI)", false, false },
            { L"dev-vb", "dev-vb", "CABLE Input (VB-Audio Virtual Cable)", true, true },
            { L"dev-dac", "dev-dac", "Speakers (USB HiFi DAC)", false, false }
        };
        const auto pPref = win::chooseWinBridgeDevices(cableDefault, "", false, L"dev-dac");
        CHECK(pPref.ok && pPref.outputId == L"dev-dac", "a megjegyzett DAC a kimenet, nem a HDMI");
        const auto pGone = win::chooseWinBridgeDevices(cableDefault, "", false, L"dev-kihuzva");
        CHECK(pGone.ok && pGone.outputId == L"dev-hdmi", "kihúzott megjegyzett eszköz: az első valódi eszköz");
    }

    std::printf("\n[14] Rendszerhang-híd: a Windows alapértelmezett kimenetének átállítása és visszaállítása\n");
    {
        win::DefaultDeviceState st;
        // Bekapcsolás: a DAC az alapértelmezett -> megjegyezzük, a rendszer a kábelre áll
        auto a = win::planEngage(st, L"dac", false, L"vb", L"dac");
        CHECK(a.setDefault && a.target == L"vb" && st.engaged && st.restoreId == L"dac" && a.stateChanged,
              "bekapcsolás: a DAC megjegyezve, a kimenet a kábelre áll");
        a = win::planEngage(st, L"vb", true, L"vb", L"dac");
        CHECK(!a.setDefault && !a.stateChanged, "már a kábelen: nincs teendő");
        // A felhasználó a fejhallgatóra váltott: az lesz a cél, a rendszer vissza a kábelre
        a = win::planEngage(st, L"phones", false, L"vb", L"dac");
        CHECK(a.setDefault && a.target == L"vb" && st.restoreId == L"phones", "kézi váltás: új visszaállítási cél");
        // Kikapcsolás: vissza a megjegyzett eszközre
        a = win::planRelease(st, L"vb", true);
        CHECK(a.setDefault && a.target == L"phones" && !st.engaged && a.stateChanged,
              "kikapcsolás: a Windows kimenete vissza a valódi eszközre");
        a = win::planRelease(st, L"vb", true);
        CHECK(!a.setDefault && !a.stateChanged, "nem kapcsolt be: nem nyúlunk a kimenethez");

        // Kézzel a kábelre állított rendszer: a híd kimenete lesz a visszaállítási cél
        win::DefaultDeviceState st2;
        a = win::planEngage(st2, L"vb", true, L"vb", L"dac");
        CHECK(!a.setDefault && st2.engaged && st2.restoreId == L"dac", "kézi kábel: a DAC a visszaállítási cél");
        // Közben a felhasználó maga váltott valódi eszközre: azt nem írjuk felül
        a = win::planRelease(st2, L"hdmi", false);
        CHECK(!a.setDefault && !st2.engaged, "valódi eszközön áll: nem írjuk felül");

        // Megőrzés fájlban (összeomlás utáni visszaállításhoz)
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        const std::wstring path = std::wstring(tmp) + L"aq_test_sysaudio_dev.txt";
        win::DefaultDeviceState s3;
        s3.engaged = true;
        s3.restoreId = L"{0.0.0.00000000}.{dac}";
        s3.cableId = L"{0.0.0.00000000}.{vb}";
        CHECK(win::saveDefaultDeviceState(path, s3), "állapot mentve");
        const auto l3 = win::loadDefaultDeviceState(path);
        CHECK(l3.engaged && l3.restoreId == s3.restoreId && l3.cableId == s3.cableId, "állapot visszaolvasva");
        CHECK(win::saveDefaultDeviceState(path, win::DefaultDeviceState{}) && !win::loadDefaultDeviceState(path).engaged,
              "kikapcsolt állapot: a fájl törölve");
    }

    std::printf("\n[15] Rendszerhang-híd: a virtuális kábel mintavétele (választható, alap 44,1 kHz) és az eredeti visszaállítása\n");
    {
        using win::FormatBlob;
        // A VB-Cable gyári formátuma: WAVEFORMATEXTENSIBLE, 48 kHz, 24 bit 32 bites tárolóban, 16 csatorna
        // (eszközformátum), illetve 32 bit float (keverési formátum)
        auto makeFmt = [](uint32_t rate, uint16_t ch, uint16_t bits, bool isFloat) {
            WAVEFORMATEXTENSIBLE w{};
            w.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
            w.Format.nChannels = ch;
            w.Format.nSamplesPerSec = rate;
            w.Format.wBitsPerSample = bits;
            w.Format.nBlockAlign = static_cast<WORD>(ch * bits / 8);
            w.Format.nAvgBytesPerSec = rate * w.Format.nBlockAlign;
            w.Format.cbSize = 22;
            w.Samples.wValidBitsPerSample = isFloat ? 32 : 24;
            w.dwChannelMask = 0;
            w.SubFormat = isFloat ? win::kSubtypeFloat : win::kSubtypePcm;
            const auto* p = reinterpret_cast<const uint8_t*>(&w);
            return FormatBlob(p, p + sizeof(WAVEFORMATEX) + 22);
        };
        const FormatBlob dev48 = makeFmt(48000, 16, 32, false), mix48 = makeFmt(48000, 16, 32, true);
        CHECK(sizeof(WAVEFORMATEX) == 18 && dev48.size() == 40 && win::formatBlobRate(dev48) == 48000,
              "a formátum bájtjai (40 bájt, 48 kHz)");
        const FormatBlob dev44 = win::formatWithRate(dev48, 44100);
        WAVEFORMATEXTENSIBLE back{};
        std::memcpy(&back, dev44.data(), dev44.size());
        CHECK(back.Format.nSamplesPerSec == 44100 && back.Format.nAvgBytesPerSec == 44100u * 64 &&
                  back.Format.nChannels == 16 && back.Format.wBitsPerSample == 32 && back.Samples.wValidBitsPerSample == 24 &&
                  std::memcmp(&back.SubFormat, &win::kSubtypePcm, sizeof(GUID)) == 0,
              "csak a mintavétel változik (16 csatorna, 24/32 bit PCM marad, bájtráta újraszámolva)");
        CHECK(win::formatWithRate(FormatBlob(10, 0), 44100).empty() && win::formatWithRate(dev48, 0).empty(),
              "értelmezhetetlen formátumból nem lesz beírandó");
        CHECK(win::formatBlobFromHex(win::formatBlobToHex(mix48)) == mix48 && win::formatBlobFromHex("zz").empty() &&
                  win::formatBlobFromHex("abc").empty(),
              "hexa oda-vissza; hibás szöveg elvetve");

        // Bekapcsolás: 48 kHz-es kábel -> 44,1, az eredeti megjegyezve
        win::CableFormatState st;
        auto a = win::planCableEngage(st, L"vb", dev48, mix48, win::kCableRate);
        CHECK(a.set && win::formatBlobRate(a.deviceFmt) == 44100 && win::formatBlobRate(a.mixFmt) == 44100 &&
                  a.stateChanged && st.saved() && st.deviceFmt == dev48 && st.mixFmt == mix48,
              "bekapcsolás: a kábel 44,1 kHz-re, az eredeti (48 kHz) megjegyezve");
        // Már 44,1 kHz-en (pl. összeomlás után a fájlból visszatöltve): nincs teendő, az eredeti nem íródik felül
        const FormatBlob mix44 = win::formatWithRate(mix48, 44100);
        a = win::planCableEngage(st, L"vb", dev44, mix44, win::kCableRate);
        CHECK(!a.set && !a.stateChanged && st.deviceFmt == dev48, "már 44,1 kHz: nincs teendő, az eredeti 48 kHz marad");
        // Kikapcsolás: vissza 48 kHz-re
        a = win::planCableRelease(st, dev44);
        CHECK(a.set && a.deviceFmt == dev48 && a.mixFmt == mix48 && !st.saved() && a.stateChanged,
              "kikapcsolás: az eredeti formátum vissza, az állapot törölve");
        a = win::planCableRelease(st, dev44);
        CHECK(!a.set && !a.stateChanged, "nem mi állítottuk át: nem nyúlunk hozzá");
        // A felhasználó közben maga választott formátumot (96 kHz): azt nem írjuk felül
        win::CableFormatState st2;
        win::planCableEngage(st2, L"vb", dev48, mix48, win::kCableRate);
        a = win::planCableRelease(st2, win::formatWithRate(dev48, 96000));
        CHECK(!a.set && !st2.saved(), "kézzel átállított kábel: nem írjuk vissza");
        // Eleve 44,1 kHz-es kábel: nincs teendő, és nincs mit visszaállítani
        win::CableFormatState st3;
        a = win::planCableEngage(st3, L"vb", dev44, mix44, win::kCableRate);
        CHECK(!a.set && !st3.saved(), "eleve 44,1 kHz: nem nyúlunk a kábelhez");
        // Keverési formátum nélkül is megy (az eszközformátum kerül mindkét helyre)
        win::CableFormatState st4;
        a = win::planCableEngage(st4, L"vb", dev48, FormatBlob{}, win::kCableRate);
        CHECK(a.set && a.mixFmt.empty() && st4.saved(), "keverési formátum nélkül: csak az eszközformátum");

        // A felhasználó más kábelrátát választ (44,1 -> 96 -> 48 kHz): az eredeti (48 kHz) végig megmarad
        win::CableFormatState st6;
        a = win::planCableEngage(st6, L"vb", dev48, mix48, 44100);
        CHECK(a.set && st6.ourRate() == 44100 && st6.deviceFmt == dev48, "44,1 kHz: az eredeti 48 kHz megjegyezve");
        const FormatBlob dev96 = win::formatWithRate(dev48, 96000);
        a = win::planCableEngage(st6, L"vb", dev44, mix44, 96000);
        CHECK(a.set && a.stateChanged && win::formatBlobRate(a.deviceFmt) == 96000 && st6.ourRate() == 96000 &&
                  st6.deviceFmt == dev48,
              "átváltás 96 kHz-re: a kábel 96 kHz-re, az eredeti 48 kHz marad");
        a = win::planCableRelease(st6, dev96);
        CHECK(a.set && a.deviceFmt == dev48 && !st6.saved(), "kikapcsolás 96 kHz-ről: vissza az eredeti 48 kHz-re");
        win::CableFormatState st7;
        win::planCableEngage(st7, L"vb", dev48, mix48, 44100);
        a = win::planCableEngage(st7, L"vb", dev44, mix44, 48000);
        CHECK(a.set && win::formatBlobRate(a.deviceFmt) == 48000 && st7.ourRate() == 48000, "átváltás az eredeti 48 kHz-re");
        a = win::planCableRelease(st7, dev48);
        CHECK(!a.set && !st7.saved(), "a kábel már az eredeti rátán: nincs mit visszaírni");
        // Összeomlás után (a kábel 96 kHz-en maradt, a fájl szerint is): a visszaállítás 96 kHz-ről működik
        win::CableFormatState st8;
        st8.cableId = L"vb";
        st8.deviceFmt = dev48;
        st8.mixFmt = mix48;
        st8.appliedRate = 96000;
        a = win::planCableRelease(st8, dev96);
        CHECK(a.set && a.deviceFmt == dev48, "összeomlás után: a 96 kHz-es kábel vissza 48 kHz-re");
        // Régi (háromsoros) állapotfájl: a mi rátánk kCableRate
        win::CableFormatState st9;
        st9.cableId = L"vb";
        st9.deviceFmt = dev48;
        CHECK(st9.ourRate() == win::kCableRate, "régi állapotfájl: a mi rátánk 44,1 kHz");

        // Megőrzés fájlban
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        const std::wstring path = std::wstring(tmp) + L"aq_test_cable_format.txt";
        win::CableFormatState s5;
        s5.cableId = L"{0.0.0.00000000}.{vb-16ch}";
        s5.deviceFmt = dev48;
        s5.mixFmt = mix48;
        s5.appliedRate = 96000;
        CHECK(win::saveCableFormatState(path, s5), "állapot mentve");
        const auto l5 = win::loadCableFormatState(path);
        CHECK(l5.saved() && l5.cableId == s5.cableId && l5.deviceFmt == dev48 && l5.mixFmt == mix48 && l5.ourRate() == 96000,
              "állapot visszaolvasva (a mi rátánkkal együtt)");
        {
            // Régi, háromsoros fájl: a ráta kCableRate
            FILE* f = _wfopen(path.c_str(), L"wb");
            std::fprintf(f, "vb\n%s\n%s\n", win::formatBlobToHex(dev48).c_str(), win::formatBlobToHex(mix48).c_str());
            std::fclose(f);
            const auto old = win::loadCableFormatState(path);
            CHECK(old.saved() && old.appliedRate == 0 && old.ourRate() == win::kCableRate, "régi állapotfájl: 44,1 kHz");
        }
        CHECK(win::saveCableFormatState(path, win::CableFormatState{}) && !win::loadCableFormatState(path).saved(),
              "visszaállított állapot: a fájl törölve");
        // A gép valódi virtuális kábelei: a formátum olvasható-e (csak kiírás, nem írunk a kábelre)
        for (const auto& d : win::WasapiLoopback::listRenderEndpoints()) {
            if (!d.isVirtual) continue;
            FormatBlob dv, mx;
            const bool ok = win::getCableFormats(d.id, dv, mx);
            std::printf("         %-60s %s %u Hz (keverés: %u Hz)\n", d.name.c_str(), ok ? "olvasható," : "nem olvasható",
                        win::formatBlobRate(dv), win::formatBlobRate(mx));
        }
    }

    std::printf("\n[16] Rendszerhang-híd: a beépített lejátszó elsőbbsége (csak a szóló szám tartja a DAC-ot)\n");
    {
        using std::chrono::milliseconds;
        using std::chrono::seconds;
        const auto never = std::chrono::steady_clock::duration::max();
        CHECK(win::playerHoldsDac(true, false, never, true, milliseconds(0)), "szóló szám: a DAC a lejátszóé");
        CHECK(!win::playerHoldsDac(false, false, never, false, never), "nincs lejátszás: a híd viheti");
        CHECK(win::playerHoldsDac(false, false, never, true, milliseconds(500)),
              "épp most állt meg (türelmi idő): a lejátszó tartja (gyors szünet-folytatásnál nincs váltogatás)");
        CHECK(!win::playerHoldsDac(false, false, never, true, seconds(3)),
              "szünetel / véget ért (%lld ms után): a híd visszaveszi a DAC-ot",
              static_cast<long long>(win::kPlayerGrace.count()));
        CHECK(win::playerHoldsDac(false, true, milliseconds(300), true, seconds(30)),
              "a lejátszó épp nyit (suspendForPlayer): a híd nem nyit közbe");
        CHECK(!win::playerHoldsDac(false, true, seconds(11), true, seconds(30)),
              "a nyitás nem sikerült, a lejátszó nem szólalt meg: %lld s után a híd újraindul",
              static_cast<long long>(std::chrono::duration_cast<seconds>(win::kPlayerSuspendTimeout).count()));
    }

    std::printf("\n[16b] Energiatakarékosság: csendben megálló híd-kimenet, ritkább lehallgatás\n");
    {
        using std::chrono::milliseconds;
        using std::chrono::seconds;
        std::vector<float> blk(882 * 2, 0.0f);
        CHECK(!win::hasSound(blk.data(), blk.size()), "csupa nulla: csend");
        blk[100] = 5e-6f;
        blk[101] = -8e-6f;
        CHECK(!win::hasSound(blk.data(), blk.size()), "-100 dBFS alatti maradék: csend (a gép elalhat)");
        blk.back() = -2e-4f;
        CHECK(win::hasSound(blk.data(), blk.size()), "a blokk utolsó, negatív mintája hallható: hang");
        std::vector<float> nanBlk(64, std::numeric_limits<float>::quiet_NaN());
        CHECK(!win::hasSound(nanBlk.data(), nanBlk.size()), "NaN nem számít hangnak");
        CHECK(!win::hasSound(nullptr, 10), "üres mutató: csend");

        CHECK(!win::bridgeShouldIdle(true, seconds(9)), "9 s csend: a híd kimenete még fut");
        CHECK(win::bridgeShouldIdle(true, win::kBridgeIdleAfter), "%lld s csend: a kimenet megáll",
              static_cast<long long>(std::chrono::duration_cast<seconds>(win::kBridgeIdleAfter).count()));
        CHECK(!win::bridgeShouldIdle(false, seconds(60)), "nem futó kimenetet nem állítunk meg");

        CHECK(!win::slowPollNow(false, seconds(5)), "rövid csend: 10 ms-os lehallgatás");
        CHECK(win::slowPollNow(false, win::kSlowPollAfter), "tartós csend: ritkább lehallgatás");
        CHECK(!win::slowPollNow(true, seconds(60)), "kizárólagos rögzítésnél soha nem ritkít (kisebb puffer)");
        CHECK(win::kSlowPollAfter > win::kBridgeIdleAfter,
              "a lehallgatás csak a híd megállása után ritkít (a futó híd egyenletes bemenetet kap)");
        CHECK(win::kSlowPollMs < 200, "a ritkított ütem rövidebb a 200 ms-os rögzítési puffernél (nincs adatvesztés)");
    }

    std::printf("\n[17] Rendszerhang-híd: forrásráta-követés (kizárólagosan foglalt kábel -> a kábel rögzítő oldala)\n");
    {
        using win::EndpointKeyInfo;
        const EndpointKeyInfo cableIn{ L"r-vb", "CABLE Input (VB-Audio Virtual Cable)", "VB-Audio Virtual Cable",
                                       "{00000000-0000-0000-ffff-ffffffffffff}" };
        const EndpointKeyInfo cable16{ L"r-vb16", "CABLE In 16ch (VB-Audio Virtual Cable)", "VB-Audio Virtual Cable",
                                       "{00000000-0000-0000-ffff-ffffffffffff}" };
        const std::vector<EndpointKeyInfo> caps = {
            { L"c-mic", "Microphone (USB Audio)", "USB Audio", "{11111111-2222-3333-4444-555555555555}" },
            { L"c-vm", "VoiceMeeter Output (VB-Audio VoiceMeeter VAIO)", "VB-Audio VoiceMeeter VAIO",
              "{00000000-0000-0000-ffff-ffffffffffff}" },
            { L"c-vb", "CABLE Output (VB-Audio Virtual Cable)", "VB-Audio Virtual Cable",
              "{00000000-0000-0000-ffff-ffffffffffff}" },
        };
        const auto* p1 = win::pickCablePair(cableIn, caps);
        CHECK(p1 && p1->id == L"c-vb", "CABLE Input -> CABLE Output (azonos adapter; a VoiceMeeter és a mikrofon nem)");
        const auto* p16 = win::pickCablePair(cable16, caps);
        CHECK(p16 && p16->id == L"c-vb", "CABLE In 16ch -> CABLE Output");
        // Adapternév nélkül: az általános tároló-azonosító nem párosít (minden virtuális eszközé ugyanaz), a név igen
        EndpointKeyInfo noIface = cableIn;
        noIface.iface.clear();
        std::vector<EndpointKeyInfo> capsNoIface = caps;
        for (auto& c : capsNoIface) c.iface.clear();
        const auto* p2 = win::pickCablePair(noIface, capsNoIface);
        CHECK(p2 && p2->id == L"c-vb", "adapternév nélkül a névből (azonos zárójeles utótag)");
        // Valódi tároló-azonosító (nem általános): azzal párosít
        const EndpointKeyInfo dacOut{ L"r-dac", "Speakers (USB Audio)", "", "{11111111-2222-3333-4444-555555555555}" };
        const auto* p3 = win::pickCablePair(dacOut, caps);
        CHECK(p3 && p3->id == L"c-mic", "azonos (nem általános) tároló-azonosító: párosít");
        // Két azonos adapterű rögzítő: az „Output” nevű
        std::vector<EndpointKeyInfo> two = caps;
        two.push_back({ L"c-vb-mic", "CABLE Mic (VB-Audio Virtual Cable)", "VB-Audio Virtual Cable", "" });
        const auto* p4 = win::pickCablePair(cableIn, two);
        CHECK(p4 && p4->id == L"c-vb", "több találatnál az „Output” nevű");
        const EndpointKeyInfo other{ L"r-x", "Valami", "Ismeretlen", "" };
        CHECK(win::pickCablePair(other, caps) == nullptr, "nincs egyértelmű pár: nullptr");

        CHECK(win::pickFollowRate({ 96000 }) == 96000, "egyetlen kizárólagos ráta: az a forrás rátája");
        CHECK(win::pickFollowRate({ 44100, 48000, 96000 }) == 0 && win::pickFollowRate({}) == 0,
              "több vagy nincs: a forrás rátája nem ismert (megosztott rögzítés)");

        // A visszaváltás valódi időhöz kötött (a figyelőszál 1 s-nál sűrűbben is ébredhet): sok gyors kör sem vált vissza
        using std::chrono::milliseconds;
        const auto t0 = std::chrono::steady_clock::time_point{} + std::chrono::hours(1);
        win::SourceFollowState fs;
        CHECK(!win::updateSourceFollow(fs, false, t0), "szabad kábel: loopback");
        CHECK(win::updateSourceFollow(fs, true, t0), "kizárólagosan foglalt: a rögzítő oldal");
        bool stayed = true;
        for (int i = 1; i <= 40; ++i) stayed = win::updateSourceFollow(fs, false, t0 + milliseconds(100 * i)) && stayed;
        CHECK(stayed, "számváltáskor 4 s-ig szabad, 40 gyors körben: marad a rögzítő oldal (nincs ide-oda váltás)");
        CHECK(win::updateSourceFollow(fs, false, t0 + milliseconds(5050)), "4,95 s szabad idő még kevés");
        CHECK(!win::updateSourceFollow(fs, false, t0 + milliseconds(5200)),
              "%lld ms folyamatosan szabad kábel után vissza a loopbackre",
              static_cast<long long>(win::kFollowReleaseDelay.count()));
        // Közben újra foglalt: az idő elölről indul
        win::SourceFollowState fs2;
        win::updateSourceFollow(fs2, true, t0);
        win::updateSourceFollow(fs2, false, t0 + milliseconds(1000));
        win::updateSourceFollow(fs2, true, t0 + milliseconds(4000));
        win::updateSourceFollow(fs2, false, t0 + milliseconds(4500));
        CHECK(win::updateSourceFollow(fs2, false, t0 + milliseconds(7000)) &&
                  !win::updateSourceFollow(fs2, false, t0 + milliseconds(9600)),
              "a közbeni foglaltság az időt elölről indítja (4,5 s-tól számít)");

        // A gép valódi eszközei (csak kiírás): a kábelek rögzítő párja, és hogy most foglalja-e őket valaki
        const auto realCaps = win::WasapiLoopback::listCaptureEndpoints();
        for (const auto& d : win::WasapiLoopback::listRenderEndpoints()) {
            if (!d.isVirtual) continue;
            const auto* pr = win::pickCablePair(win::WasapiLoopback::endpointKeysById(d.id), realCaps);
            std::string rates;
            if (pr)
                for (uint32_t r : win::WasapiLoopback::exclusiveCaptureRates(pr->id)) rates += std::to_string(r) + " ";
            std::printf("         %-45s -> %-45s foglalt: %s, kizárólagos ráták: %s\n", d.name.c_str(),
                        pr ? pr->name.c_str() : "(nincs pár)",
                        win::WasapiLoopback::renderEndpointHeldExclusively(d.id) ? "igen" : "nem",
                        rates.empty() ? "-" : rates.c_str());
        }
    }

    std::printf("\n[18] Kimeneti eszköz választó: a lista szűrése, a választás feloldása és mentése\n");
    {
        using win::WasapiEndpointInfo;
        // Az élő teszt összeállítása: laptop hangszóró, a VB-Cable két lejátszó oldala és a HIFI DSD USB DAC. A
        // virtuális jelzőt a névből számoljuk, ahogy a valódi eszközlista (listRenderEndpoints) is.
        auto ep = [](const wchar_t* id, const char* idU, const char* name, bool def) {
            return WasapiEndpointInfo{ id, idU, name, livebridge::isVirtualCableName(name), def };
        };
        const std::vector<WasapiEndpointInfo> devs = {
            ep(L"{0.0.0.00000000}.{spk}", "{0.0.0.00000000}.{spk}", "Hangszórók (Realtek(R) Audio)", true),
            ep(L"{0.0.0.00000000}.{vb2}", "{0.0.0.00000000}.{vb2}", "CABLE Input (VB-Audio Virtual Cable)", false),
            ep(L"{0.0.0.00000000}.{vb16}", "{0.0.0.00000000}.{vb16}", "CABLE In 16ch (VB-Audio Virtual Cable)", false),
            ep(L"{0.0.0.00000000}.{dac}", "{0.0.0.00000000}.{dac}", "Hangszórók (HIFI DSD)", false),
        };
        CHECK(devs[1].isVirtual && devs[2].isVirtual && !devs[3].isVirtual, "a CABLE Input és a CABLE In 16ch virtuális");
        const auto sel = win::selectableOutputs(devs);
        CHECK(sel.size() == 2 && sel[0]->name == "Hangszórók (Realtek(R) Audio)" && sel[1]->name == "Hangszórók (HIFI DSD)",
              "választható kimenet: csak a hangszóró és a HIFI DSD (a kábel a híd bemenete)");

        auto parseSinks = [](const std::string& j, json::Value& v) {
            v = json::Value{};   // az elemző a meglévő tömbhöz fűzne
            return json::parse(j, v) && v.type == json::Value::Type::Array;
        };
        auto field = [](const json::Value& e, const char* k) { return e.get(k) ? e.get(k)->stringOr("") : std::string(); };
        auto active = [](const json::Value& e) { return e.get("active") && e.get("active")->type == json::Value::Type::Bool && e.get("active")->b; };

        // Választás nélkül: első a „Rendszer alapértelmezett”, az aktív, és a hangszóró nevét viseli
        std::string cur;
        json::Value v;
        const std::string j0 = win::outputSinksJson(devs, "", L"", cur);
        CHECK(parseSinks(j0, v) && v.arr.size() == 3, "a lista: alapértelmezett + 2 valódi eszköz (%zu elem)", v.arr.size());
        if (v.arr.size() == 3) {
            CHECK(field(v.arr[0], "name") == "default" && field(v.arr[0], "kind") == "default" && active(v.arr[0]) &&
                      field(v.arr[0], "desc") == "Hangszórók (Realtek(R) Audio)",
                  "az első elem a „Rendszer alapértelmezett” (a Windows alapértelmezettjével), és az aktív");
            CHECK(field(v.arr[2], "name") == "{0.0.0.00000000}.{dac}" && field(v.arr[2], "desc") == "Hangszórók (HIFI DSD)" &&
                      !active(v.arr[2]),
                  "a HIFI DSD a listában (azonosító + Windows-név)");
            bool cable = false;
            for (const auto& e : v.arr) cable = cable || field(e, "desc").find("CABLE") != std::string::npos;
            CHECK(!cable, "a VB-Cable végpontok nincsenek a listában");
        }
        CHECK(cur == "default", "választás nélkül a currentSink: default");

        // A HIFI DSD választva: ő az aktív, a currentSink az azonosítója
        const std::string j1 = win::outputSinksJson(devs, "{0.0.0.00000000}.{dac}", L"", cur);
        CHECK(parseSinks(j1, v) && v.arr.size() == 3 && !active(v.arr[0]) && active(v.arr[2]) && cur == "{0.0.0.00000000}.{dac}",
              "a választott HIFI DSD az aktív elem, a currentSink az azonosítója");

        // A híd a Windows kimenetét a kábelre állította: az alapértelmezett elem a híd valódi DAC-jának nevét mutatja
        std::vector<WasapiEndpointInfo> engaged = devs;
        engaged[0].isDefault = false;
        engaged[2].isDefault = true;
        CHECK(win::defaultOutputName(engaged, L"{0.0.0.00000000}.{dac}") == "Hangszórók (HIFI DSD)",
              "a kábel az alapértelmezett: az „alapértelmezett” a híd valódi DAC-ja");
        CHECK(win::defaultOutputName(engaged, L"").empty(), "a kábel az alapértelmezett, megjegyzett DAC nélkül: nincs név");

        // A választás feloldása
        const auto cOk = win::resolveOutputChoice(devs, "{0.0.0.00000000}.{dac}");
        CHECK(cOk.id == L"{0.0.0.00000000}.{dac}" && cOk.name == "Hangszórók (HIFI DSD)" && !cOk.missing,
              "a csatlakoztatott választott eszköz a cél");
        const auto cDef = win::resolveOutputChoice(devs, "default");
        CHECK(cDef.id.empty() && !cDef.missing, "„default”: a rendszer alapértelmezettje (nem hiányzó)");
        std::vector<WasapiEndpointInfo> unplugged = devs;
        unplugged.pop_back();   // a HIFI DSD-t kihúzták
        const auto cGone = win::resolveOutputChoice(unplugged, "{0.0.0.00000000}.{dac}");
        CHECK(cGone.id.empty() && cGone.missing, "kihúzott választott eszköz: vissza az alapértelmezettre (hiányzóként jelölve)");
        const auto cCable = win::resolveOutputChoice(devs, "{0.0.0.00000000}.{vb16}");
        CHECK(cCable.id.empty(), "a virtuális kábel nem lehet kimenet (visszacsatolás-védelem)");
        const std::string jGone = win::outputSinksJson(unplugged, "{0.0.0.00000000}.{dac}", L"", cur);
        CHECK(parseSinks(jGone, v) && v.arr.size() == 2 && active(v.arr[0]) && cur == "default",
              "kihúzott választott eszköz: a listában az alapértelmezett az aktív");

        // Tényleges cél: a választott; hiányzó vagy nincs választás esetén a híd megjegyzett DAC-ja, vagy az alapértelmezett
        CHECK(win::effectiveOutputId(cOk, L"{0.0.0.00000000}.{spk}") == L"{0.0.0.00000000}.{dac}", "a választás elsőbbséget kap");
        CHECK(win::effectiveOutputId(cGone, L"{0.0.0.00000000}.{spk}") == L"{0.0.0.00000000}.{spk}",
              "hiányzó választás: a híd megjegyzett valódi eszköze");
        CHECK(win::effectiveOutputId(cGone, L"").empty(), "hiányzó választás, híd nélkül: a rendszer alapértelmezettje");

        // A „Minden hang” híd ugyanarra az eszközre szól: a választott HIFI DSD, nem a bekapcsolás előtti alapértelmezett
        const auto pSel = win::chooseWinBridgeDevices(engaged, "", false, win::effectiveOutputId(cOk, L"{0.0.0.00000000}.{spk}"));
        CHECK(pSel.ok && pSel.outputId == L"{0.0.0.00000000}.{dac}" && pSel.captureId == L"{0.0.0.00000000}.{vb2}",
              "a híd kimenete a választott HIFI DSD (a megjegyzett laptop hangszóró helyett)");
        const auto pGoneB = win::chooseWinBridgeDevices(unplugged, "", false, win::effectiveOutputId(cGone, L"{0.0.0.00000000}.{spk}"));
        CHECK(pGoneB.ok && pGoneB.outputId == L"{0.0.0.00000000}.{spk}", "kihúzott választás: a híd a megjegyzett eszközre szól");
        const auto pAsioSel = win::chooseWinBridgeDevices(engaged, "", true, win::effectiveOutputId(cOk, L""));
        CHECK(pAsioSel.ok && pAsioSel.outputId.empty() && pAsioSel.outputName == "ASIO", "ASIO-nál a választás nem számít");

        // A szálbiztos tároló: a hiányzó eszköz feloldása az alapértelmezettre, visszadugás után újra a választott
        win::OutputSelection os;
        os.set("{0.0.0.00000000}.{dac}", "Hangszórók (HIFI DSD)");
        CHECK(os.resolve(unplugged).missing && os.resolve(unplugged).id.empty(), "OutputSelection: kihúzva -> alapértelmezett");
        CHECK(os.resolve(devs).id == L"{0.0.0.00000000}.{dac}", "OutputSelection: visszadugva -> újra a HIFI DSD");
        os.set("default", "bármi");
        CHECK(os.id().empty() && os.name().empty() && !os.resolve(devs).missing, "OutputSelection: „default” = üres választás");

        // Mentés és visszatöltés (újraindítás után is megmarad)
        std::string id, name;
        win::parseOutputSelectionDoc(win::serializeOutputSelection("{0.0.0.00000000}.{dac}", "Hangszórók (HIFI DSD)"), id, name);
        CHECK(id == "{0.0.0.00000000}.{dac}" && name == "Hangszórók (HIFI DSD)", "a mentett választás visszaolvasva");
        win::parseOutputSelectionDoc("{0.0.0.00000000}.{dac}\r\nHangszórók (HIFI DSD)\r\n", id, name);
        CHECK(id == "{0.0.0.00000000}.{dac}" && name == "Hangszórók (HIFI DSD)", "CRLF sorvég is jó");
        win::parseOutputSelectionDoc(win::serializeOutputSelection("", "x"), id, name);
        CHECK(id.empty() && name.empty(), "az alapértelmezett mentése üres fájl");
        win::parseOutputSelectionDoc("default\n", id, name);
        CHECK(id.empty(), "„default” a fájlban: alapértelmezett");

        // A gép valódi kimenetei (csak kiírás)
        std::string realCur;
        const auto realDevs = win::WasapiLoopback::listRenderEndpoints();
        for (const auto* d : win::selectableOutputs(realDevs))
            std::printf("         választható: %s%s\n", d->name.c_str(), d->isDefault ? " (alapértelmezett)" : "");
        CHECK(parseSinks(win::outputSinksJson(realDevs, "", L"", realCur), v) && !v.arr.empty() && realCur == "default",
              "a gép valódi eszközlistája érvényes JSON");
    }

    std::printf("\n[19] Bluetooth-végpont felismerése (isBtEnumeratorName)\n");
    {
        // Bluetooth alrendszerek → true
        CHECK(win::isBtEnumeratorName(L"BTHENUM"),    "BTHENUM → Bluetooth");
        CHECK(win::isBtEnumeratorName(L"BTHHFENUM"),  "BTHHFENUM → Bluetooth (Hands-Free)");
        CHECK(win::isBtEnumeratorName(L"BTHLEDEVICE"),"BTHLEDEVICE → Bluetooth (LE Audio)");
        // Nem-Bluetooth alrendszerek → false
        CHECK(!win::isBtEnumeratorName(L"HDAUDIO"),   "HDAUDIO → nem Bluetooth");
        CHECK(!win::isBtEnumeratorName(L"USB"),        "USB → nem Bluetooth");
        CHECK(!win::isBtEnumeratorName(L"HDMI"),       "HDMI → nem Bluetooth");
        CHECK(!win::isBtEnumeratorName(L""),           "üres → nem Bluetooth");
    }

    std::printf("\n[20] outputSinksJson: BT-végpont és \"default\" elem kind-ja\n");
    {
        using win::WasapiEndpointInfo;
        // Áleszközök: egy nem-BT (alapértelmezett) és egy BT (nem alapértelmezett)
        WasapiEndpointInfo nonBt;
        nonBt.id = L"{non-bt-id}"; nonBt.idUtf8 = "{non-bt-id}"; nonBt.name = "HDAUDIO Device";
        nonBt.isDefault = true; nonBt.isBluetooth = false;

        WasapiEndpointInfo bt;
        bt.id = L"{bt-id}"; bt.idUtf8 = "{bt-id}"; bt.name = "BT Headphones";
        bt.isDefault = false; bt.isBluetooth = true;

        // --- 1. eset: alapértelmezett kimenet NEM BT ---
        {
            const std::vector<WasapiEndpointInfo> devs = {nonBt, bt};
            std::string cur;
            const std::string json = win::outputSinksJson(devs, "default", L"", cur);
            CHECK(cur == "default", "[20] useDefault=true → currentSink=default");
            // kind mindig "default" (a régi felület és a telefon „Alapértelmezett" felirathoz)
            CHECK(json.find("\"id\":\"default\",\"name\":\"default\",\"kind\":\"default\"") != std::string::npos,
                  "[20] default elem kind=default (nem BT esetén)");
            // devKind: nem-BT alapértelmezettél üres
            CHECK(json.find("\"devKind\":\"\"") != std::string::npos,
                  "[20] default elem devKind=üres, ha az alapértelmezett NEM BT");
            // BT eszköz saját bejegyzése
            CHECK(json.find("\"kind\":\"bluetooth\"") != std::string::npos,
                  "[20] BT eszköz saját bejegyzése kind=bluetooth");
        }

        // --- 2. eset: alapértelmezett kimenet BT ---
        {
            WasapiEndpointInfo nonBt2 = nonBt; nonBt2.isDefault = false;
            WasapiEndpointInfo bt2    = bt;    bt2.isDefault = true;
            const std::vector<WasapiEndpointInfo> devs = {nonBt2, bt2};
            std::string cur;
            const std::string json = win::outputSinksJson(devs, "default", L"", cur);
            CHECK(cur == "default", "[20] useDefault=true (BT alapértelmezett) → currentSink=default");
            // kind marad "default", devKind="bluetooth"
            CHECK(json.find("\"id\":\"default\",\"name\":\"default\",\"kind\":\"default\",\"devKind\":\"bluetooth\"") != std::string::npos,
                  "[20] default elem kind=default, devKind=bluetooth, ha az alapértelmezett BT");
        }

        // --- 3. eset: explicit BT-végpont választva ---
        {
            const std::vector<WasapiEndpointInfo> devs = {nonBt, bt};
            std::string cur;
            const std::string json = win::outputSinksJson(devs, "{bt-id}", L"", cur);
            CHECK(cur == "{bt-id}", "[20] explicit BT választás → currentSink={bt-id}");
            CHECK(json.find("\"active\":true") != std::string::npos,
                  "[20] az explicit BT bejegyzés active=true");
        }
    }

    std::printf("\n[21] effectiveOutputDevice: a ténylegesen szóló eszköz az automatikus profilváltáshoz (BT-EQ A2)\n");
    {
        using win::WasapiEndpointInfo;
        WasapiEndpointInfo spk;
        spk.id = L"{spk-id}"; spk.idUtf8 = "{spk-id}"; spk.name = "Hangszórók (HD Audio)";
        WasapiEndpointInfo bt;
        bt.id = L"{bt-id}"; bt.idUtf8 = "{bt-id}"; bt.name = "BT Headphones"; bt.isBluetooth = true;
        WasapiEndpointInfo cable;
        cable.id = L"{cable-id}"; cable.idUtf8 = "{cable-id}"; cable.name = "CABLE Input (VB-Audio Virtual Cable)";
        cable.isVirtual = true;

        // Választott, csatlakoztatott BT-eszköz: az a kulcs, a fajta bluetooth.
        {
            const std::vector<WasapiEndpointInfo> devs = {spk, bt};
            const auto d = win::effectiveOutputDevice(devs, "{bt-id}", L"");
            CHECK(d.key == "{bt-id}" && d.desc == "BT Headphones" && d.kind == "bluetooth",
                  "[21] választott BT-végpont → kulcs, név, kind=bluetooth");
            CHECK(std::string(autoprofile::categoryOf(d)) == "bluetooth", "[21] kategória: bluetooth");
        }
        // Alapértelmezett mód: a Windows alapértelmezettje (valódi eszköz).
        {
            WasapiEndpointInfo s = spk; s.isDefault = true;
            const std::vector<WasapiEndpointInfo> devs = {s, bt};
            const auto d = win::effectiveOutputDevice(devs, "", L"");
            CHECK(d.key == "{spk-id}" && d.kind.empty(), "[21] alapértelmezett mód → a Windows alapértelmezettje");
            CHECK(std::string(autoprofile::categoryOf(d)) == "speakers", "[21] kategória: speakers");
        }
        // A választott eszköz nincs csatlakoztatva: az alapértelmezettre esik vissza.
        {
            WasapiEndpointInfo b = bt; b.isDefault = true;
            const std::vector<WasapiEndpointInfo> devs = {spk, b};
            const auto d = win::effectiveOutputDevice(devs, "{eltunt-id}", L"");
            CHECK(d.key == "{bt-id}", "[21] hiányzó választás → az alapértelmezett (BT) eszköz");
        }
        // A híd a kábelre állította az alapértelmezettet: a megjegyzett valódi DAC számít.
        {
            WasapiEndpointInfo c = cable; c.isDefault = true;
            const std::vector<WasapiEndpointInfo> devs = {spk, bt, c};
            const auto d = win::effectiveOutputDevice(devs, "default", L"{bt-id}");
            CHECK(d.key == "{bt-id}" && d.kind == "bluetooth", "[21] kábel alapértelmezett → a híd valódi DAC-ja");
        }
        // Nincs ismert valódi eszköz: üres kulcs (a profilváltó nem vált).
        {
            WasapiEndpointInfo c = cable; c.isDefault = true;
            const std::vector<WasapiEndpointInfo> devs = {c};
            const auto d = win::effectiveOutputDevice(devs, "", L"{cable-id}");
            CHECK(d.key.empty(), "[21] csak virtuális kábel → üres kulcs");
        }
    }

    std::printf("\n[22] Túlterhelés-figyelő (1w-1): az ASIO-ág halmozott T3-ja és CPU-ideje a valódi váltón\n");
    {
        // A szál-CPU-óra csak kalibráció után mér (a motor a main()-ben kalibrál; a plugin soha).
        const bool clockOk = load::calibrateThreadCpuClock();
        CHECK(clockOk && load::PlatformThreadCpuClock::active(), "a szál-CPU-óra kalibrálva, aktív");

        // A lassú DSP periódusonként 15 ms-ig pörög (faliórán); 256 keret 44,1 kHz-en 5,8 ms, így minden periódus késik.
        struct SlowDsp : ExclusiveDsp {
            int processed = 0;
            void prepare(uint32_t, uint32_t, int) override {}
            void process(float* s, size_t n) override {
                const auto t0 = std::chrono::steady_clock::now();
                volatile float acc = 0.0f;
                while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(15))
                    for (int i = 0; i < 1000; ++i) acc = acc + 1e-7f;
                for (size_t i = 0; i < n * 2; ++i) s[i] *= 0.5f;
                ++processed;
            }
        };
        auto st = std::make_shared<DrvState>();
        auto out = makeOut(st);
        out->wasapi().late = 5;
        out->wasapi().cpu = load::ThreadCpuSnapshot{ 1000, 2000 };
        SlowDsp dsp;
        out->setExclusiveDsp(&dsp);
        out->setAsio(true, "");
        std::string err;
        const bool ok = out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.1f); }, &err);
        out->setActive(true);
        waitFor([&] { return st->haveCb; });
        CHECK(ok && out->asioActive() && out->lateAudioPeriods() == 5,
              "ASIO-n szól; a T3 kezdetben csak a WASAPI-ág értéke (%llu, várt 5)",
              static_cast<unsigned long long>(out->lateAudioPeriods()));
        const auto c0 = out->dspCpuSnapshot();
        for (int i = 0; i < 3; ++i) st->cb.bufferSwitch(i & 1, ASIOTrue);
        const auto c1 = out->dspCpuSnapshot();
        CHECK(dsp.processed == 3 && out->lateAudioPeriods() == 5 + 3,
              "3 lassú periódus → a T3 3-mal nőtt (%llu, várt 8; a WASAPI-ágé hozzáadva)",
              static_cast<unsigned long long>(out->lateAudioPeriods()));
        const uint64_t audioNs = load::counterDelta(c0.audioTimeNs, c1.audioTimeNs);
        const uint64_t cpuNs = load::counterDelta(c0.cpuTimeNs, c1.cpuTimeNs);
        CHECK(audioNs == 3 * load::framesToNs(256, 44100),
              "a CPU-mérő hangideje pontosan 3 × 256 keret (%llu ns)", static_cast<unsigned long long>(audioNs));
        // A pörgés 3 × 15 ms faliórán; terhelés mellett a szál ennél kevesebb CPU-időt kaphat, ezért laza alsó határ.
        // Felső határ: a CPU-idő nem lehet több a teljes faliórás időnél (rossz kalibráció itt bukna).
        CHECK(cpuNs >= 3 * 5'000'000ULL && cpuNs <= 3 * 15'000'000ULL * 3,
              "a CPU-idő a lassú DSP pörgését méri (%.1f ms; várt kb. 45 ms, terhelés mellett kevesebb)", cpuNs / 1e6);
        CHECK(c0.cpuTimeNs == 1000 && c0.audioTimeNs == 2000,
              "a váltó a WASAPI-ág CPU-mérőjét is hozzáadja (az ASIO-ágé kezdetben 0)");

        // Újranyitás (pl. számváltás vagy ASIO-reset): a halmozott értékek nem nullázódnak.
        out->close();
        CHECK(out->lateAudioPeriods() == 8 && out->dspCpuSnapshot().audioTimeNs == c1.audioTimeNs,
              "zárás után a halmozott T3 és hangidő megmarad");
        out->open(44100, [](float* s, size_t n) { std::fill(s, s + n * 2, 0.1f); }, &err);
        out->setActive(true);
        waitFor([&] { return st->haveCb; });
        st->cb.bufferSwitch(0, ASIOTrue);
        CHECK(out->asioActive() && out->lateAudioPeriods() == 9 &&
                  out->dspCpuSnapshot().audioTimeNs == c1.audioTimeNs + load::framesToNs(256, 44100),
              "újranyitás után a számlálók tovább nőnek (T3 = %llu, várt 9)",
              static_cast<unsigned long long>(out->lateAudioPeriods()));
        out->close();
    }

    testExactOutputs();
    std::printf("\n%s (%d hiba, %d rendben)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail, g_ok);
    return g_fail ? 1 : 0;
}
