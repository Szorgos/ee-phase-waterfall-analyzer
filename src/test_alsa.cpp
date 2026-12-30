// A közvetlen ALSA-kimenet tesztje (player_output_alsa.hpp) hangkártya nélkül: az ALSA „null” eszközével ugyanaz a
// kódút fut (megnyitás, formátum, szál, DSP-lánc, kattanásmentes indulás), csak a hang nem szól sehol. A valódi DAC-os
// próba (eszközfoglalás a PipeWire-től, hw: eszköz) élő próba, nem itt.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <condition_variable>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "chain_player_dsp.hpp"
#include "dsd.hpp"
#include "file_player.hpp"
#include "player_output_alsa.hpp"
#include "player_output_select.hpp"
#include "test_tmpdir.hpp"

using namespace ee_analyzer;
using namespace ee_analyzer::player;
namespace fs = std::filesystem;

/** A „null” eszköz minden formátumot elfogad; ezzel legfeljebb ennyi bites hangkártyát utánoz (0: nincs korlát). */
static std::atomic<int> g_maxBits{0};
extern "C" int snd_pcm_hw_params_test_format(snd_pcm_t* pcm, snd_pcm_hw_params_t* hw, snd_pcm_format_t f) {
    using Fn = int (*)(snd_pcm_t*, snd_pcm_hw_params_t*, snd_pcm_format_t);
    static const Fn real = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "snd_pcm_hw_params_test_format"));
    if (g_maxBits > 0 && snd_pcm_format_width(f) > g_maxBits) return -EINVAL;
    return real ? real(pcm, hw, f) : -ENOSYS;
}

static int g_fail = 0;
static void CHECK(bool ok, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::printf("  [%s] ", ok ? "OK" : "HIBA");
    std::vprintf(fmt, ap);
    std::printf("\n");
    va_end(ap);
    if (!ok) ++g_fail;
}

/** Sony DSF v1.01 fájl összeállítása tesztekhez. */
static void writeDsfTestFile(const fs::path& path, uint32_t dsdRate, uint32_t channels,
                             const std::vector<std::vector<uint8_t>>& chBytesMsb) {
    constexpr uint32_t kBlockSize = 4096;
    const size_t rawPerCh = chBytesMsb[0].size();
    const uint64_t sampleCount = static_cast<uint64_t>(rawPerCh) * 8ULL;
    const size_t numBlocks = (rawPerCh + kBlockSize - 1) / kBlockSize;
    const uint64_t dataPayloadBytes = static_cast<uint64_t>(numBlocks) * kBlockSize * channels;
    const uint64_t dataChunkSize = 12ULL + dataPayloadBytes;
    const uint64_t totalFileSize = 28ULL + 52ULL + dataChunkSize;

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
    w4("DSD "); le64(28); le64(totalFileSize); le64(0);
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
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

/** 16 bites sztereó WAV; a minták float megfelelőjét (x / 32768) visszaadja. */
static std::vector<float> writeWav(const fs::path& p, uint32_t rate, size_t frames) {
    std::vector<int16_t> s(frames * 2);
    std::vector<float> f(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        const int16_t l = static_cast<int16_t>(((i * 37) % 2000) - 1000 + 1);   // az első minta sem nulla
        const int16_t r = static_cast<int16_t>(((i * 53) % 3000) - 1500 + 7);
        s[2 * i] = l; s[2 * i + 1] = r;
        f[2 * i] = l / 32768.0f; f[2 * i + 1] = r / 32768.0f;
    }
    std::ofstream o(p, std::ios::binary);
    auto u32 = [&](uint32_t v) { o.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { o.write(reinterpret_cast<const char*>(&v), 2); };
    o.write("RIFF", 4); u32(static_cast<uint32_t>(36 + s.size() * 2)); o.write("WAVEfmt ", 8);
    u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    o.write("data", 4); u32(static_cast<uint32_t>(s.size() * 2));
    o.write(reinterpret_cast<const char*>(s.data()), static_cast<std::streamsize>(s.size() * 2));
    return f;
}

/** A DSP kimenetét (az első cap keretet) rögzítő burkoló a valódi lánc körül. */
class SpyDsp : public ExclusiveDsp {
public:
    SpyDsp(ChainPlayerDsp& inner, size_t cap) : inner_(inner), cap_(cap) {}
    void prepare(uint32_t rate, uint32_t block, int bits) override { inner_.prepare(rate, block, bits); prepared = rate; }
    void process(float* s, size_t n) override {
        inner_.process(s, n);
        std::lock_guard<std::mutex> lk(m);
        for (size_t i = 0; i < n * 2 && got.size() < cap_ * 2; ++i) got.push_back(s[i]);
    }
    size_t latencySamples() const override { return inner_.latencySamples(); }
    /** Az ürítés (tekerés, szünet, kézi váltás) a valódi láncnak is megy; a hívásokat számolja. */
    void flush() override { ++flushes; inner_.flush(); }
    void startPauseFade(uint32_t sampleRate) override { inner_.startPauseFade(sampleRate); }
    bool pauseFadeDone() const override { return inner_.pauseFadeDone(); }
    void clearPauseFade() override { inner_.clearPauseFade(); }
    std::mutex m;
    std::vector<float> got;
    std::atomic<uint32_t> prepared{0};
    std::atomic<int> flushes{0};

private:
    ChainPlayerDsp& inner_;
    size_t cap_;
};

/**
 * U6: kapu a valódi lánc körül. A kimenet szála csak annyi periódust dolgozhat fel, amennyit a teszt enged, így a
 * pillanatképek ismert állapotban készülnek (a szál a kapuban vár), fix alvás nélkül. A „null” eszköz nem várakoztat,
 * kapu nélkül a szál a fájlt néhány ezredmásodperc alatt lejátszaná.
 * A várakozásnak 10 s-os felső korlátja van, hogy hibás teszt se akassza meg a kimenet leállítását.
 */
class GateDsp : public ExclusiveDsp {
public:
    explicit GateDsp(ChainPlayerDsp& inner) : inner_(inner) {}
    void prepare(uint32_t rate, uint32_t block, int bits) override {
        inner_.prepare(rate, block, bits);
        std::lock_guard<std::mutex> lk(m_);
        rate_ = rate;
    }
    void process(float* s, size_t n) override {
        {
            std::unique_lock<std::mutex> lk(m_);
            ++entered_;
            cv_.notify_all();
            cv_.wait_for(lk, std::chrono::seconds(10), [this] { return open_ || credits_ > 0; });
            if (credits_ > 0) --credits_;
        }
        inner_.process(s, n);
        std::lock_guard<std::mutex> lk(m_);
        doneAudioNs_ += ee_analyzer::load::framesToNs(n, rate_);
        cv_.notify_all();
    }
    size_t latencySamples() const override { return inner_.latencySamples(); }
    void flush() override { inner_.flush(); }
    void startPauseFade(uint32_t sampleRate) override { inner_.startPauseFade(sampleRate); }
    bool pauseFadeDone() const override { return inner_.pauseFadeDone(); }
    void clearPauseFade() override { inner_.clearPauseFade(); }

    /** k további periódus engedélyezése. */
    void grant(uint32_t k) { std::lock_guard<std::mutex> lk(m_); credits_ += k; cv_.notify_all(); }
    /** A kapu nyitva: a szál korlát nélkül dolgozhat (leállítás előtt kötelező). */
    void openGate() { std::lock_guard<std::mutex> lk(m_); open_ = true; cv_.notify_all(); }
    /** Vár, amíg a szál legalább n-szer belépett a process()-be (állapotra vár, időkorláttal). */
    bool waitEntered(uint64_t n, int ms) {
        std::unique_lock<std::mutex> lk(m_);
        return cv_.wait_for(lk, std::chrono::milliseconds(ms), [&] { return entered_ >= n; });
    }
    uint64_t entered() { std::lock_guard<std::mutex> lk(m_); return entered_; }
    /** A befejezett process() hívások hangideje összesen (ns), a kimenet rátájával. */
    uint64_t doneAudioNs() { std::lock_guard<std::mutex> lk(m_); return doneAudioNs_; }

private:
    ChainPlayerDsp& inner_;
    std::mutex m_;
    std::condition_variable cv_;
    uint32_t rate_ = 48000;
    uint32_t credits_ = 0;
    bool open_ = false;
    uint64_t entered_ = 0;
    uint64_t doneAudioNs_ = 0;
};

/** Megosztott (PipeWire helyett) próba-kimenet: csak a megnyitást jegyzi. */
class NullShared : public PlayerOutput {
public:
    bool open(uint32_t r, RenderFn, std::string*) override { rate = r; ++opens; return true; }
    void close() override {}
    void setActive(bool) override {}
    void lock() override { m.lock(); }
    void unlock() override { m.unlock(); }
    std::mutex m;
    std::atomic<int> opens{0};
    uint32_t rate = 0;
};

static bool waitUntil(const std::function<bool()>& f, int ms = 5000) {
    for (int i = 0; i < ms / 5; ++i) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    return f();
}

template <class O>
concept HasSupportedRates = requires(const O& o) {
    o.supportedRates();
    o.actualRate();
};

template <class AlsaT = AlsaPlayerOutput>
static void testAlsaSupportedRatesK11() {
    std::printf("\n[K11] Kimeneti képességlekérdezés (supportedRates, actualRate)\n");
    if constexpr (HasSupportedRates<AlsaT>) {
        auto alsa = std::make_unique<AlsaT>("null");
        const auto rates = alsa->supportedRates();
        CHECK(!rates.empty(), "ALSA null: supportedRates nem üres (%zu mintavétel)", rates.size());
        CHECK(alsa->actualRate() == 0, "ALSA inaktív: actualRate == 0");
    } else {
        CHECK(false, "K11: PlayerOutput::supportedRates vagy actualRate nincs megvalósítva");
    }
}

/**
 * Foglalt eszköz szimulálása: a megnyitás cseréjével (a valódi eszköz foglaltságát a kernel dönti el, azt itt nem
 * lehet előállítani). Azt bizonyítja, hogy az open() / openDop() időkorláton belül hibával visszatér, és nem akad el.
 */
static void testBusyDevice() {
    std::printf("\n[6] Foglalt hangkártya: az open() időkorláton belül hibával tér vissza (szimulált megnyitás)\n");
    using clk = std::chrono::steady_clock;
    const auto ms = [](clk::time_point a) { return std::chrono::duration_cast<std::chrono::milliseconds>(clk::now() - a).count(); };
    const AlsaPlayerOutput::RenderFn silence = [](float* b, size_t n) { std::fill(b, b + n * 2, 0.0f); };
    const AlsaPlayerOutput::RenderDopFn dopSilence = [](int32_t* b, size_t n) { std::fill(b, b + n * 2, 0); };

    {   // a) mindig foglalt: az újrapróbálás után hibával tér vissza
        AlsaPlayerOutput a("null");
        std::atomic<int> calls{0};
        a.setOpenHooksForTest([&](snd_pcm_t**, const char*) { ++calls; return -EBUSY; }, 300, 5000);
        std::string err;
        auto t0 = clk::now();
        const bool ok = a.open(44100, silence, &err);
        const auto took = ms(t0);
        CHECK(!ok && took >= 250 && took < 2000, "open(): foglalt eszköz -> hiba %lld ms alatt (%d próba, ok: \"%s\")",
              static_cast<long long>(took), calls.load(), err.c_str());
        CHECK(calls > 3 && !a.isOpen(), "közben többször újrapróbálta (%d), és a kimenet nincs nyitva", calls.load());
        std::string derr;
        t0 = clk::now();
        const bool okDop = a.openDop(705600, dopSilence, &derr);
        CHECK(!okDop && derr == "busy" && ms(t0) < 2000, "openDop(): foglalt eszköz -> \"busy\" (%s)", derr.c_str());
    }
    {   // b) röviddel később felszabadul: az újrapróbálás megnyitja, és szól
        AlsaPlayerOutput a("null");
        std::atomic<int> calls{0};
        a.setOpenHooksForTest(
            [&](snd_pcm_t** p, const char* dev) {
                if (++calls <= 3) return -EBUSY;
                return snd_pcm_open(p, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
            },
            2000, 5000);
        std::string err;
        const bool ok = a.open(44100, silence, &err);
        CHECK(ok && a.isOpen() && calls == 4, "felszabaduló eszköz: a %d. próbára megnyílt (%s)", calls.load(), ok ? "" : err.c_str());
        a.setActive(true);
        CHECK(waitUntil([&] { return a.consumedFrames() > 0; }), "az újrapróbálással megnyitott kimenet halad (blokkoló írás)");
        a.close();
        CHECK(!a.isOpen(), "bezáráskor a kimenet bezárul");
    }
    {   // c) a megnyitás elakad (mintha a kernelben aludna): a hívó az időkorlátnál visszatér, a szál később maga takarít
        AlsaPlayerOutput a("null");
        a.setOpenHooksForTest(
            [&](snd_pcm_t** p, const char* dev) {
                std::this_thread::sleep_for(std::chrono::milliseconds(800));
                return snd_pcm_open(p, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
            },
            3000, 250);
        std::string err;
        auto t0 = clk::now();
        const bool ok = a.open(44100, silence, &err);
        const auto took = ms(t0);
        CHECK(!ok && took >= 200 && took < 700, "elakadt megnyitás: az open() %lld ms után visszatér (ok: \"%s\")",
              static_cast<long long>(took), err.c_str());
        CHECK(!a.isOpen(), "a késve megnyílt eszközt a szál elengedi, nem marad nyitva");
        t0 = clk::now();
        a.close();   // join: a szál a megnyitás végén kilép
        CHECK(ms(t0) < 2000 && !a.isOpen(), "a close() a szál kilépése után visszatér (%lld ms)", static_cast<long long>(ms(t0)));
        a.setOpenHooksForTest({}, 3000, 10000);
        CHECK(a.open(44100, silence, &err) && a.isOpen(), "utána a valódi megnyitás (null eszköz) rendben működik");
    }
}

/**
 * Hangminőség M2: a lejátszó hosszú szűrője (EQ SPM, 16-os rang, 1,49 s 44,1 kHz-en) a közvetlen ALSA-kimeneten (null
 * eszköz, hang nélkül). A kimenet a lánc késését jelenti a lejátszónak; a lánc ürítése (ExclusiveDsp::flush, a kimenet
 * szálán) tekeréskor, szünetkor és kézi számváltáskor fut, szünetmentes váltáskor nem.
 */
static void testLongFilterFlush() {
    std::printf("\n[8] Hosszú szűrő a közvetlen kimeneten: késés, ürítés tekeréskor / szünetkor / kézi váltáskor, szünetmentes váltáskor nem\n");
    const fs::path a = aq_test::tempRoot("aq_alsa") / "aq_alsa_m2_a.wav", b = aq_test::tempRoot("aq_alsa") / "aq_alsa_m2_b.wav";
    writeWav(a, 44100, 22050);   // 0,5 s
    writeWav(b, 44100, 441000);  // 10 s: a lánc 1,49 s-os késése mellett is bőven szól még, amikor a teszt szünetet kér
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.numBands = 1;
    d.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    d.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
    d.bands[0].freq = 1000.0f; d.bands[0].gainDb = 3.0f; d.bands[0].q = 1.0f;
    d.eqMode = static_cast<int32_t>(EqMode::Spm);
    d.playerEqRank = 16;
    sanitizeParams(d);
    ChainPlayerDsp chain(d);
    SpyDsp spy(chain, 0);
    auto* alsa = new AlsaPlayerOutput("null");
    alsa->setExclusiveDsp(&spy);
    auto* shared = new NullShared;
    auto* sel = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(shared), std::unique_ptr<PlayerOutput>(alsa));
    sel->setExclusive(true);
    {
        FilePlayer p{ std::unique_ptr<PlayerOutput>(sel) };
        int nextCalls = 0;
        p.setNextProvider([&](uint64_t, std::string& path, uint64_t& tok) {
            if (++nextCalls > 1) return false;
            path = b.string();
            tok = 2;
            return true;
        });
        const bool opened = p.open(a.string()) && sel->exclusiveActive();
        const bool latOk = waitUntil([&] { return sel->dspLatencyFrames() >= 65536; });
        CHECK(opened && latOk && chain.eqRank() == 16,
              "a közvetlen kimenet a lánc késését jelenti: %llu keret (%.0f ms, EQ-rang %zu)",
              static_cast<unsigned long long>(sel->dspLatencyFrames()), 1000.0 * sel->dspLatencyFrames() / 44100.0, chain.eqRank());
        const int f0 = spy.flushes.load();

        // szünetmentes váltás A -> B: a hallott szám a B lesz (a lánc késése után), ürítés nélkül
        const bool switched = waitUntil([&] { return p.currentToken() == 2; }, 15000);
        CHECK(switched && spy.flushes.load() == f0, "szünetmentes váltás A -> B: a lánc nem ürül (ürítések: %d -> %d)", f0,
              spy.flushes.load());

        // tekerés: a kimenet szála üríti a láncot
        p.seek(0.5);
        const bool seekFlushed = waitUntil([&] { return spy.flushes.load() == f0 + 1; });
        CHECK(seekFlushed, "tekerés: a lánc ürül (%d)", spy.flushes.load() - f0);

        // szünet: a lánc ürül, a pozíció a hallott helyen marad (a dekóder oda áll vissza)
        //         (a szünet csak szóló számon hat: a teszt előbb ellenőrzi, hogy a lejátszó még szól)
        waitUntil([&] { return p.position() > 0.6; }, 8000);
        const bool playing = p.state() == FilePlayer::State::Playing;
        const double before = p.position();
        p.pause();
        const double after = p.position();
        const bool pauseFlushed = waitUntil([&] { return spy.flushes.load() == f0 + 2; });
        // A null eszköz valós időnél gyorsabban fogyaszt, ezért a 10 ms-os halkítás alatt a hallott hely előrelép (valódi,
        // ütemezett eszközön ez ~10 ms). A lényeg: a pozíció nem hátrál, és szünet után megáll.
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const double later = p.position();
        CHECK(playing && pauseFlushed && after >= before - 0.001 && std::fabs(later - after) < 0.001 &&
                  p.state() == FilePlayer::State::Paused,
              "szünet: a lánc ürül (%d), a pozíció %.3f s -> %.3f s (a hallott hely; szünet előtt szólt: %s)",
              spy.flushes.load() - f0, before, after, playing ? "igen" : "nem");

        // kézi váltás (azonos formátum, ugyanaz a hangfolyam): a lánc ürül
        p.play();
        const bool manual = p.open(a.string());
        const bool manualFlushed = waitUntil([&] { return spy.flushes.load() == f0 + 3; });
        CHECK(manual && manualFlushed, "kézi számváltás: a lánc ürül (%d)", spy.flushes.load() - f0);
        p.stop();
    }
    fs::remove(a);
    fs::remove(b);
}

// ---- 5.8.0, 7. lépés: a széles források (32 bites egész, 64 bites lebegőpontos) pontos útja az eszköz bájtjaiig

/** WAV; tag: 1 egész, 3 lebegőpontos. */
template <class T>
static std::string writeWavOf(const std::string& name, uint32_t rate, uint32_t ch, uint32_t tag, const std::vector<T>& x) {
    const fs::path p = aq_test::tempRoot("aq_alsa") / name;
    std::ofstream o(p, std::ios::binary);
    const auto n = [&](uint32_t v, int k) { o.write(reinterpret_cast<const char*>(&v), k); };
    const uint32_t by = sizeof(T), data = static_cast<uint32_t>(x.size() * by);
    o.write("RIFF", 4); n(36 + data, 4); o.write("WAVEfmt ", 8); n(16, 4); n(tag, 2); n(ch, 2); n(rate, 4); n(rate * ch * by, 4); n(ch * by, 2); n(by * 8, 2);
    o.write("data", 4); n(data, 4); o.write(reinterpret_cast<const char*>(x.data()), data);
    return p.string();
}

static std::vector<int32_t> wideNoise(size_t samples, uint32_t seed = 1) {
    std::vector<int32_t> v = { INT32_MIN, INT32_MAX, 1, -1, (1 << 24) + 1, -(1 << 24) - 1, 0, INT32_MIN + 1, INT32_MAX - 1, 0x40000001 };
    while (v.size() < samples) { seed = seed * 1664525u + 1013904223u; v.push_back(static_cast<int32_t>(seed)); }
    return v;
}

/** A valódi lánc; allow = false: a kimenet soha nem kaphat pontos mintát, vagyis a mai (float) út szól. */
class ExactGate : public ExclusiveDsp {
public:
    ExactGate(ChainPlayerDsp& inner, bool allow) : inner_(inner), allow_(allow) {}
    void prepare(uint32_t rate, uint32_t block, int bits) override { inner_.prepare(rate, block, bits); }
    void process(float* s, size_t n) override { inner_.process(s, n); }
    size_t latencySamples() const override { return inner_.latencySamples(); }
    void flush() override { inner_.flush(); }
    bool untouched() const noexcept override { return allow_ && inner_.untouched(); }
    void startPauseFade(uint32_t r) override { inner_.startPauseFade(r); }
    bool pauseFadeDone() const override { return inner_.pauseFadeDone(); }
    void clearPauseFade() override { inner_.clearPauseFade(); }

private:
    ChainPlayerDsp& inner_;
    bool allow_;
};

struct ExactRun {
    std::vector<std::string> files;
    ParamData params = transparentParams();
    bool chain = true;                                                     // false: a kimeneten nincs lánc
    size_t maxFrames = 0;                                                  // az eleji csend után ennyi keret (0: a szám végéig)
    std::function<void(FilePlayer&, ChainPlayerDsp&)> before;
    std::function<void(FilePlayer&, ChainPlayerDsp&, size_t)> at;          // minden periódus után, a kimenet szálán (az eddigi keretek)
};

/** Lejátszás a null eszközre: ami az eszköznek megy (32 bites egész), az eleji csend nélkül. A szám nem ürülhet ki közben. */
static std::vector<int32_t> playExact(const ExactRun& r, bool allow) {
    ChainPlayerDsp chain(r.params);
    if (!chain.waitWorkerIdle()) CHECK(false, "a lánc háttérszála nem készült el");
    ExactGate dsp(chain, allow);
    auto* a = new AlsaPlayerOutput("null");
    if (r.chain) a->setExclusiveDsp(&dsp);
    std::vector<int32_t> pcm;
    std::atomic<bool> enough{ false }, wrong{ false };
    std::atomic<uint64_t> missed{ 0 };   // kihagyás, amíg a teszt gyűjt (utána a null eszköz szabadon fut)
    size_t skip = 0;
    FilePlayer p{ std::unique_ptr<PlayerOutput>(a) };
    a->setRawTap([&](const uint8_t* b, size_t bytes, const AlsaFormat& f) {
        if (f.bits != 32 || f.valid != 32) { wrong = true; return; }
        const size_t frames = bytes / 8;
        if (!enough) {
            missed = p.underruns();
            const size_t old = pcm.size();
            pcm.resize(old + frames * 2);
            std::memcpy(pcm.data() + old, b, bytes);
            if (skip == 0) skip = size_t(p.streamRate()) * FilePlayer::kRateSettleMs / 1000;
            const size_t done = pcm.size() / 2;
            if (r.at && done > skip) r.at(p, chain, done - skip);
            if (r.maxFrames && done >= skip + r.maxFrames) enough = true;
        }
        for (int i = 0; i < 5000 && !enough && p.bufferedFrames() < frames && !p.decodeAtEnd(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    if (r.before) r.before(p, chain);
    size_t next = 1;
    p.setNextProvider([&](uint64_t, std::string& path, uint64_t& tok) {
        if (next >= r.files.size()) return false;
        path = r.files[next++];
        tok = next;
        return true;
    });
    std::string err;
    const bool opened = p.open(r.files[0], &err, 1);
    const bool ended = opened && waitUntil([&] { return enough || p.state() != FilePlayer::State::Playing; }, 60000);
    p.stop();
    if (!opened || !ended || wrong || missed != 0)
        CHECK(false, "lejátszás: nyitás %d (%s), vége %d, más formátum %d, kihagyás %llu", opened, err.c_str(), ended, wrong.load(), static_cast<unsigned long long>(missed.load()));
    pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(std::min(pcm.size(), skip * 2)));
    return pcm;
}

/** A float minta mai 32 bites kódja (a floatToInt-tól függetlenül számolva). */
static int32_t codeOfFloat(float f) {
    const double v = std::nearbyint(static_cast<double>(f) * 2147483648.0);
    return v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : static_cast<int32_t>(v);
}
static bool startsWith(const std::vector<int32_t>& got, const std::vector<int32_t>& want, size_t from = 0) {
    return got.size() >= from + want.size() && std::equal(want.begin(), want.end(), got.begin() + static_cast<std::ptrdiff_t>(from));
}

static void testExactPath() {
    std::printf("\n[9] Széles forrás: 32 bites egész és 64 bites lebegőpontos minták pontosan az eszközig (null eszköz)\n");
    // --- egységek
    {
        const float f[] = { 0.5f, 0.5f, 1.0f, -1.0f, NAN, HUGE_VALF, -HUGE_VALF, 3e10f, 0.25f, 1.0f, HUGE_VALF, 0.0f };
        const double e[] = { 0.5 + std::ldexp(1.0, -31), 0.5 + std::ldexp(1.0, -20), 1.0 - std::ldexp(1.0, -31), -1.0, NAN, 1e300, -1e300, 3e10, NAN, 1.0 + std::ldexp(1.0, -40), 1e38, 1e-60 };
        const int32_t want[] = { (1 << 30) + 1, 1 << 30, INT32_MAX, INT32_MIN, 0, INT32_MAX, INT32_MIN, INT32_MAX, 1 << 29, INT32_MAX, INT32_MAX, 0 };
        int32_t got[12] = {};
        pcm::exactToInt32(f, e, reinterpret_cast<uint8_t*>(got), 12);
        std::string bad;
        for (int i = 0; i < 12; ++i) if (got[i] != want[i]) bad += " " + std::to_string(i) + ":" + std::to_string(got[i]);
        CHECK(bad.empty(), "összefésülés: csak az egyező minta pontos; NaN, végtelen, ±teljes kivezérlés átfordulás nélkül%s", bad.c_str());
    }

    // --- átlátszó lánc: a fájl egészei bitre
    std::string first;
    for (const uint32_t rate : { 44100u, 384000u, 768000u }) {
        const auto src = wideNoise(size_t(rate) / 2 * 2);
        const std::string f = writeWavOf("i32_" + std::to_string(rate) + ".wav", rate, 2, 1, src);
        if (first.empty()) first = f;
        ExactRun r{ { f } };
        const auto now = playExact(r, true), old = playExact(r, false);
        bool today = old.size() >= src.size(), near = today && now.size() >= src.size();
        size_t finer = 0;
        for (size_t i = 0; near && i < src.size(); ++i) {
            const float x = static_cast<float>(src[i] / 2147483648.0);
            today = today && old[i] == codeOfFloat(x);
            const double half = (std::nextafter(std::fabs(x), 2.0f) - std::fabs(x)) * 2147483648.0 / 2;
            near = std::fabs(static_cast<double>(now[i]) - old[i]) <= std::max(half, 1.0);
            finer += now[i] != old[i];
        }
        CHECK(startsWith(now, src) && today && near && finer > src.size() / 2,
              "%u Hz: minden egész minta bitre a fájlé; a mai úttól legfeljebb fél float-lépés (%zu / %zu mintában)", rate, finer, src.size());
        if (rate == 44100) {
            r.chain = false;
            CHECK(startsWith(playExact(r, true), src), "lánc nélküli kimeneten is");
        } else {
            fs::remove(f);
        }
    }
    const auto src = wideNoise(44100);
    {
        const std::vector<int32_t> mono(src.begin(), src.begin() + 20000);
        std::vector<int32_t> both;
        for (const int32_t v : mono) { both.push_back(v); both.push_back(v); }
        CHECK(startsWith(playExact({ { writeWavOf("mono.wav", 44100, 1, 1, mono) } }, true), both), "monó: mindkét oldalon a fájl egészei");
    }
    {
        std::vector<double> x = { NAN, HUGE_VAL, -HUGE_VAL, 1e300, -1e300, 1.0 + std::ldexp(1.0, -40), -1.0 - std::ldexp(1.0, -40), 1.0, -1.0, 1.0 - std::ldexp(1.0, -31), 1e-320, -0.0, 1.5, -1.5 };
        for (size_t i = x.size(); i < 30000; ++i) x.push_back(std::sin(static_cast<double>(i) * 0.0371) * 0.93);
        std::vector<int32_t> want;
        for (const double v : x) want.push_back(!std::isfinite(static_cast<float>(v)) ? 0 : v >= 1.0 ? INT32_MAX : v <= -1.0 ? INT32_MIN : static_cast<int32_t>(std::min(std::nearbyint(v * 2147483648.0), 2147483647.0)));
        const std::string f = writeWavOf("f64.wav", 44100, 2, 3, x);
        ExactRun r{ { f } };
        const auto now = playExact(r, true);
        r.chain = false;
        CHECK(startsWith(now, want) && startsWith(playExact(r, true), want), "64 bites lebegőpontos: a legközelebbi egész; a NaN, a végtelen és a float-ban sem ábrázolható helyén csend, a túlvezérlés a szélső kód");
        fs::remove(f);
    }

    // --- ami hozzányúl a jelhez: bitre a mai kimenet
    const auto sameAsToday = [&](const char* what, const ExactRun& r) {
        const auto now = playExact(r, true), old = playExact(r, false);
        const size_t n = std::min(now.size(), old.size());
        size_t raw = 0, loud = 0;
        for (size_t i = 0; i < std::min(n, src.size()); ++i) { raw += now[i] == src[i]; loud += now[i] != 0; }
        CHECK(n >= 20000 && std::equal(now.begin(), now.begin() + static_cast<std::ptrdiff_t>(n), old.begin()),
              "%s: a kimenet bitre a mai (%zu minta, ebből nem nulla %zu, a fájléval egyezik %zu)", what, n, loud, raw);
        return now;
    };
    {
        ExactRun r{ { first } };
        r.before = [](FilePlayer&, ChainPlayerDsp& c) { c.setVolume(0.5, -1); };
        sameAsToday("hangerő 50 %", r);
        r.before = [](FilePlayer&, ChainPlayerDsp& c) { c.setVolume(-1.0, 1); };
        const auto quiet = sameAsToday("némítás", r);
        CHECK(std::all_of(quiet.begin(), quiet.end(), [](int32_t v) { return v == 0; }), "némítva minden minta nulla");
        r.before = nullptr;
        for (const float db : { 3.0f, 0.0f }) {
            r.params = transparentParams();
            r.params.set(kFlagEq, true);
            r.params.numBands = 1;
            r.params.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
            r.params.bands[0].mode = static_cast<int32_t>(EqFilterMode::ApoDr);
            r.params.bands[0].freq = 1000.0f; r.params.bands[0].gainDb = db; r.params.bands[0].q = 1.0f;
            r.params.eqMode = static_cast<int32_t>(EqMode::Iir);
            sanitizeParams(r.params);
            sameAsToday(db != 0.0f ? "EQ, +3 dB-es sáv" : "EQ, 0 dB-es sáv (a lánc módosítónak számít)", r);
        }
        r.params = transparentParams();
        r.before = [](FilePlayer& p, ChainPlayerDsp&) {
            audioopt::AudioOptions o;
            o.upsampleRule = audioopt::UpsampleRule::Double;
            p.setUpsampleOptions(o);
        };
        sameAsToday("felmintavételezés", r);
        r.before = nullptr;
        const std::string six = writeWavOf("hat.wav", 44100, 6, 1, wideNoise(6 * 15000));
        sameAsToday("5.1", ExactRun{ { six } });
        fs::remove(six);
    }
    {
        // Hangerő menet közben: addig pontos, utána a mai
        size_t turned = 0;
        ExactRun r{ { first } };
        r.at = [&](FilePlayer&, ChainPlayerDsp& c, size_t frames) { if (frames >= 8000 && c.volumeLevel() == 1.0) { c.setVolume(0.5, -1); turned = frames; } };
        const auto now = playExact(r, true);
        const size_t cut = turned * 2;
        const auto old = playExact(r, false);
        CHECK(cut > 0 && cut + 8000 < src.size() && std::equal(src.begin(), src.begin() + static_cast<std::ptrdiff_t>(cut), now.begin()) &&
              std::equal(now.begin() + static_cast<std::ptrdiff_t>(cut), now.begin() + static_cast<std::ptrdiff_t>(src.size()), old.begin() + static_cast<std::ptrdiff_t>(cut)),
              "hangerő menet közben: a %zu. keretig pontos, utána bitre a mai", turned);
    }
    {
        // Tekerés: onnan pontosan a cél kerete; a lánc az ürítés után 5 ms alatt úszik fel, ezért az első periódus (441 keret) a mai jel
        size_t from = 0;
        ExactRun r{ { first } };
        r.at = [&](FilePlayer& p, ChainPlayerDsp&, size_t frames) { if (!from && frames >= 9000) { from = frames; p.seek(0.1); } };
        const auto now = playExact(r, true);
        const size_t cut = from * 2;
        from = 0;
        const auto old = playExact(r, false);
        const std::vector<int32_t> rest(src.begin() + 4410 * 2, src.end());
        size_t bad = 0, soft = 0;
        for (size_t i = 0; i < rest.size(); ++i) {
            if (cut + i >= std::min(now.size(), old.size())) { ++bad; break; }
            const int32_t k = now[cut + i];
            if (k == rest[i]) continue;
            ++soft;
            bad += i >= 441 * 2 || k != old[cut + i];
        }
        CHECK(cut > 0 && cut == from * 2 && std::equal(now.begin(), now.begin() + static_cast<std::ptrdiff_t>(cut), src.begin()) && bad == 0 && soft > 200,
              "tekerés a %zu. keretnél: a céltól ismét bitre a fájl, a felúsztatás periódusa (%zu eltérő minta) bitre a mai", from, soft);
    }
    {
        // Részlet ismétlése: csak a varrat 5 ms-a float
        const std::vector<int32_t> longer = wideNoise(44100 * 3 * 2, 7);
        const std::string f = writeWavOf("kor.wav", 44100, 2, 1, longer);
        ExactRun r{ { f } };
        r.maxFrames = 100000;
        bool on = false;
        r.at = [&](FilePlayer& p, ChainPlayerDsp&, size_t) { if (!on) { on = true; p.setLoop(0.2, 1.0); } };
        const auto now = playExact(r, true);
        on = false;
        const auto old = playExact(r, false);
        constexpr size_t kIn = 8820, kOut = 44100, kFade = 220;
        size_t bad = 0, faded = 0, pos = 0;
        for (size_t i = 0; i < 100000 && i * 2 + 1 < std::min(now.size(), old.size()); ++i) {
            const bool fade = pos >= kOut - kFade;
            for (size_t c = 0; c < 2; ++c) bad += now[i * 2 + c] != (fade ? old[i * 2 + c] : longer[pos * 2 + c]);
            faded += fade;
            if (++pos == kOut) pos = kIn;
        }
        CHECK(bad == 0 && faded == 2 * kFade, "részlet ismétlése: minden minta pontos, a varrat (%zu keret) bitre a mai", faded);
        fs::remove(f);
    }
    {
        // Szünetmentes 16 -> 32 -> 16 bit egy hangfolyamon
        std::vector<int16_t> s16;
        for (const int32_t v : wideNoise(20000, 3)) s16.push_back(static_cast<int16_t>(v >> 16));
        const std::string a = writeWavOf("tizenhat.wav", 44100, 2, 1, s16);
        std::vector<int32_t> want;
        for (const int16_t v : s16) want.push_back(v * 65536);
        const std::vector<int32_t> narrow = want;
        want.insert(want.end(), src.begin(), src.end());
        want.insert(want.end(), narrow.begin(), narrow.end());
        CHECK(startsWith(playExact({ { a, first, a } }, true), want), "szünetmentes 16 -> 32 -> 16 bit: végig bitre a fájlok mintái");
        fs::remove(a);
    }
    std::error_code ec;
    fs::remove(first, ec);
    fs::remove(aq_test::tempRoot("aq_alsa") / "mono.wav", ec);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "pontos580") == 0) {   // csak a széles források útja
        testExactPath();
        std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
        return g_fail ? 1 : 0;
    }
    std::printf("[1] Eszköznév -> kártyaszám\n");
    CHECK(alsaCardIndex("hw:1,0") == 1 && alsaCardIndex("plughw:2,0") == 2 && alsaCardIndex("hw:3") == 3,
          "hw:N,M / plughw:N,M / hw:N");
    CHECK(alsaCardIndex("null") == -1 && alsaCardIndex("default") == -1 && alsaCardIndex("hw:CARD=nincsilyen,DEV=0") < 0,
          "nem hardveres eszköz és ismeretlen kártyanév: -1 / hiba");
    const auto cards = listAlsaCards();
    std::printf("  (hangkártyák ezen a gépen: %zu; alapértelmezett közvetlen eszköz: \"%s\")\n", cards.size(),
                defaultAlsaDevice().c_str());

    std::printf("[2] Lejátszás kizárólagos módban az ALSA null eszközére, a DSP-láncon át\n");
    const fs::path wav = aq_test::tempRoot("aq_alsa") / "aq_alsa_test.wav";
    const size_t frames = 22050;
    const std::vector<float> src = writeWav(wav, 44100, frames);
    ChainPlayerDsp chain(transparentParams());
    const size_t lead = 44100u * FilePlayer::kRateSettleMs / 1000;
    SpyDsp spy(chain, lead + frames + 4096);
    auto* alsa = new AlsaPlayerOutput("null");
    alsa->setExclusiveDsp(&spy);
    auto* shared = new NullShared;
    auto* sel = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(shared), std::unique_ptr<PlayerOutput>(alsa));
    sel->setExclusive(true);
    {
        FilePlayer p{ std::unique_ptr<PlayerOutput>(sel) };
        std::string err;
        const bool opened = p.open(wav.string(), &err);
        CHECK(opened && sel->exclusiveActive() && shared->opens == 0, "megnyílt a közvetlen kimeneten (%s)",
              opened ? alsa->describe().c_str() : err.c_str());
        CHECK(spy.prepared == 44100, "a DSP-lánc a fájl mintavételére készült fel (%u Hz)", spy.prepared.load());
        CHECK(sel->settlesOnRateChange(), "a kimenet jelzi, hogy a DAC-nak át kell állnia (kattanásmentes indulás)");
        const bool done = waitUntil([&] { std::lock_guard<std::mutex> lk(spy.m); return spy.got.size() >= (lead + frames) * 2; });
        std::vector<float> got;
        { std::lock_guard<std::mutex> lk(spy.m); got = spy.got; }
        const bool zeros = got.size() >= lead * 2 && std::all_of(got.begin(), got.begin() + lead * 2, [](float v) { return v == 0.0f; });
        const bool exact = done && got.size() >= (lead + frames) * 2 && std::equal(src.begin(), src.end(), got.begin() + lead * 2);
        CHECK(done && zeros && exact, "a DSP kimenete: %zu keret csend, utána a fájl bitpontosan (átlátszó lánc)", lead);
        CHECK(waitUntil([&] { return alsa->consumedFrames() > 0; }), "a kimenet halad (megszólaltatott keretek: %llu)",
              static_cast<unsigned long long>(alsa->consumedFrames()));
        CHECK(alsa->quantExact(), "a float -> egész átalakítás bitpontos volt");
        p.stop();
        CHECK(!alsa->isOpen(), "leállításkor a közvetlen kimenet bezárul");
    }

    std::printf("[2b] A „Bitpontos” jelzés a hangkártya formátuma szerint\n");
    {
        const fs::path wav24 = aq_test::tempRoot("aq_alsa") / "aq_alsa_24.wav";
        std::vector<uint8_t> x(static_cast<size_t>(44100) * 6);
        for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<uint8_t>(i % 3 == 2 ? 0x08 : i * 31 + 1);   // 24 bites, kis szintű minták
        {
            std::ofstream o(wav24, std::ios::binary);
            auto u32 = [&](uint32_t v) { o.write(reinterpret_cast<const char*>(&v), 4); };
            auto u16 = [&](uint16_t v) { o.write(reinterpret_cast<const char*>(&v), 2); };
            o.write("RIFF", 4); u32(static_cast<uint32_t>(36 + x.size())); o.write("WAVEfmt ", 8); u32(16); u16(1); u16(2); u32(44100);
            u32(44100 * 6); u16(6); u16(24); o.write("data", 4); u32(static_cast<uint32_t>(x.size()));
            o.write(reinterpret_cast<const char*>(x.data()), static_cast<std::streamsize>(x.size()));
        }
        const fs::path wav32 = writeWavOf("aq_alsa_32.wav", 44100, 2, 1, wideNoise(88200));
        std::vector<double> x64(88200);
        for (size_t i = 0; i < x64.size(); ++i) x64[i] = std::sin(static_cast<double>(i) * 0.0371) / 3.0;
        const fs::path wav64 = writeWavOf("aq_alsa_64.wav", 44100, 2, 3, x64);
        struct Case { int cardBits; const fs::path& file; int fileBits; bool intact; };
        const Case cases[] = { { 16, wav, 16, true }, { 16, wav24, 24, false }, { 24, wav24, 24, true }, { 32, wav24, 24, true },
                               { 32, wav32, 32, true }, { 24, wav32, 32, false }, { 16, wav32, 32, false }, { 32, wav64, 64, false } };
        for (const Case& c : cases) {
            g_maxBits = c.cardBits;
            ChainPlayerDsp dsp(transparentParams());
            auto* card = new AlsaPlayerOutput("null");
            card->setExclusiveDsp(&dsp);
            FilePlayer p{ std::unique_ptr<PlayerOutput>(card) };
            std::string err;
            const bool opened = p.open(c.file.string(), &err);
            const bool played = opened && waitUntil([&] { return card->consumedFrames() > 44100 / 2; });
            const FilePlayer::DirectOutput d = card->directOutput();
            CHECK(played && d.intBits == c.cardBits && d.measuredExact == c.intact && p.samplesIntact(&d) == c.intact,
                  "%d bites fájl %d bites hangkártyán: %s, a mérés szerint is (%s %s)", c.fileBits, c.cardBits, c.intact ? "bitpontos" : "nem bitpontos",
                  card->describe().c_str(), err.c_str());
            p.stop();
        }
        g_maxBits = 0;
        std::error_code ec;
        fs::remove(wav24, ec);
        fs::remove(wav32, ec);
        fs::remove(wav64, ec);
    }

    std::printf("[3] Visszalépés: a közvetlen eszköz nem nyitható meg\n");
    {
        auto* alsa2 = new AlsaPlayerOutput("hw:99,0");
        auto* shared2 = new NullShared;
        auto* sel2 = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(shared2), std::unique_ptr<PlayerOutput>(alsa2));
        sel2->setExclusive(true);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(sel2) };
        const bool opened = p.open(wav.string());
        CHECK(opened && !sel2->exclusiveActive() && shared2->opens == 1 && !sel2->fallback().empty(),
              "nem létező eszköz: a lejátszás a megosztott kimeneten szól, az ok: \"%s\"", sel2->fallback().c_str());
        CHECK(!sel2->settlesOnRateChange(), "megosztott kimeneten nincs kattanásmentes csend");
    }
    {
        auto* shared3 = new NullShared;
        auto* sel3 = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(shared3), std::make_unique<AlsaPlayerOutput>("null"));
        FilePlayer p{ std::unique_ptr<PlayerOutput>(sel3) };
        p.open(wav.string());
        CHECK(!sel3->exclusiveActive() && shared3->opens == 1 && sel3->fallback().empty(),
              "kizárólagos mód kérése nélkül a megosztott kimenet szól, visszalépés nélkül");
    }
    std::printf("[4] Valós idejű prioritás nélküli futás (RLIMIT_RTPRIO = 0)\n");
    {
        struct rlimit rlOrig{};
        const bool hadLimit = (getrlimit(RLIMIT_RTPRIO, &rlOrig) == 0);
        if (hadLimit) {
            struct rlimit rlZero = rlOrig;
            rlZero.rlim_cur = 0;
            setrlimit(RLIMIT_RTPRIO, &rlZero);
        }
        auto* alsa4 = new AlsaPlayerOutput("null");
        auto* shared4 = new NullShared;
        auto* sel4 = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(shared4), std::unique_ptr<PlayerOutput>(alsa4));
        sel4->setExclusive(true);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(sel4) };
        const bool opened = p.open(wav.string());
        const bool progressed = opened && waitUntil([&] { return alsa4->consumedFrames() > 0; });
        CHECK(opened && progressed, "RT-jog nélkül is elindul és halad a közvetlen lejátszás (RT prioritás: %d)",
              alsa4->realtimePriority());
        p.stop();
        if (hadLimit) setrlimit(RLIMIT_RTPRIO, &rlOrig);
    }
    fs::remove(wav);

    std::printf("[5] Natív DSD (DoP 1.1) közvetlen ALSA-kimeneten (null eszköz)\n");
    const fs::path dsfPath = aq_test::tempRoot("aq_alsa") / "aq_alsa_dop_test.dsf";
    constexpr uint32_t kDsdRate = 2822400;
    constexpr size_t kDopFrames = 4096;
    constexpr size_t kBytesPerCh = kDopFrames * 2;
    std::vector<uint8_t> leftDsd(kBytesPerCh), rightDsd(kBytesPerCh);
    for (size_t i = 0; i < kBytesPerCh; ++i) {
        leftDsd[i] = static_cast<uint8_t>((i * 37u + 0x12u) & 0xFFu);
        rightDsd[i] = static_cast<uint8_t>((i * 73u + 0xA5u) & 0xFFu);
    }
    writeDsfTestFile(dsfPath, kDsdRate, 2, { leftDsd, rightDsd });

    {
        auto* alsaDop = new AlsaPlayerOutput("null");
        std::mutex dopGotMutex;
        std::vector<int32_t> dopGot;
        alsaDop->setDopTap([&](const int32_t* d, size_t n) {
            std::lock_guard<std::mutex> lk(dopGotMutex);
            dopGot.insert(dopGot.end(), d, d + n * 2);
        });
        auto* sharedDop = new NullShared;
        auto* selDop = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(sharedDop), std::unique_ptr<PlayerOutput>(alsaDop));
        selDop->setExclusive(true);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(selDop) };
        p.setDsdDop(true);
        std::string dopErr;
        const bool opened = p.open(dsfPath.string(), &dopErr);
        CHECK(opened && p.isDopActive() && alsaDop->isDopMode() && selDop->exclusiveActive() && sharedDop->opens == 0,
              "DoP megnyitás sikeres a közvetlen ALSA kimeneten (null eszköz): %s",
              opened ? alsaDop->describe().c_str() : dopErr.c_str());
        CHECK(p.dopDsdRate() == kDsdRate, "DoP DSD-ráta egyezik (%u Hz)", p.dopDsdRate());

        // Az indítási csend hossza új megnyitáskor (a kimenet állt): kRateSettleMs a DoP-keretrátán, páros keretszámra
        // kerekítve. A p.leadInFrames() visszaszámláló (a dekóder a csend kiírásával csökkenti): terhelt gépen a
        // megnyitás után olvasva már 0 lehet, ezért a teszt a kimenetre ténylegesen kiírt kereteken számolja meg a csendet,
        // miután megvárta, hogy a csend és utána adat is megérkezzen.
        const size_t want = static_cast<size_t>((static_cast<uint64_t>(p.streamRate()) * FilePlayer::kRateSettleMs / 1000) &
                                                ~uint64_t(1));
        const bool gotEnough = want > 0 && waitUntil([&] {
            std::lock_guard<std::mutex> lk(dopGotMutex);
            return dopGot.size() >= (want + 512) * 2;
        }, 15000);
        CHECK(gotEnough, "DoP keretek megérkeztek a kimenetre (a várt %zu keretnyi csend + 512 keret)", want);

        std::vector<int32_t> samples;
        {
            std::lock_guard<std::mutex> lk(dopGotMutex);
            samples = dopGot;
        }
        // a hangfolyam elején álló csendkeretek (csomagolt 0xAA, váltakozó jelölővel) száma
        size_t lead = 0;
        while ((lead + 1) * 2 <= samples.size()) {
            const uint8_t m = (lead % 2 == 0) ? 0x05u : 0xFAu;
            const int32_t w = dsd::packDopSample(dsd::kDsdSilenceByte, dsd::kDsdSilenceByte, m);
            if (samples[lead * 2] != w || samples[lead * 2 + 1] != w) break;
            ++lead;
        }
        CHECK(lead == want && lead > 0 && (lead % 2) == 0,
              "DoP indítási csend: %zu keret a kimeneten (várt %zu = %u ms a %u Hz-es DoP-rátán, páros keretszám)", lead, want,
              FilePlayer::kRateSettleMs, p.streamRate());

        bool leadSilenceOk = lead > 0 && samples.size() >= lead * 2;
        bool nonZeroSilence = true;
        for (size_t f = 0; leadSilenceOk && f < lead; ++f) {
            const uint8_t wantMarker = (f % 2 == 0) ? 0x05u : 0xFAu;
            const int32_t wantWord = dsd::packDopSample(dsd::kDsdSilenceByte, dsd::kDsdSilenceByte, wantMarker);
            const int32_t wl = samples[f * 2], wr = samples[f * 2 + 1];
            if (wl == 0 || wr == 0) nonZeroSilence = false;
            if (wl != wantWord || wr != wantWord) leadSilenceOk = false;
        }
        CHECK(leadSilenceOk && nonZeroSilence,
              "DoP indítási csend: minden keret csomagolt 0xAA (0x05AAAA / 0xFAAAAA), soha nem nulla PCM");

        // Csend utáni első keretek: adat a váltakozó jelölővel (fázis 0-val indul)
        bool payloadMarkersOk = samples.size() >= (lead + 64) * 2;
        for (size_t f = 0; payloadMarkersOk && f < 64; ++f) {
            const uint8_t wantMarker = (f % 2 == 0) ? 0x05u : 0xFAu;
            uint8_t ml = 0, mr = 0, b0l = 0, b1l = 0, b0r = 0, b1r = 0;
            dsd::unpackDopSample(samples[(lead + f) * 2], ml, b0l, b1l);
            dsd::unpackDopSample(samples[(lead + f) * 2 + 1], mr, b0r, b1r);
            if (ml != wantMarker || mr != wantMarker) payloadMarkersOk = false;
        }
        CHECK(payloadMarkersOk, "DoP adatkeretek: a jelölők szabályosan váltakoznak (0x05 / 0xFA)");

        p.stop();
        CHECK(!alsaDop->isOpen(), "Leállításkor az ALSA DoP kimenet bezárult");
    }

    // Visszalépés tesztje DoP esetén: nem nyitható közvetlen eszköz -> visszalépés PCM-re
    {
        auto* alsaFail = new AlsaPlayerOutput("hw:99,0");
        auto* sharedFail = new NullShared;
        auto* selFail = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(sharedFail), std::unique_ptr<PlayerOutput>(alsaFail));
        selFail->setExclusive(true);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(selFail) };
        p.setDsdDop(true);
        const bool opened = p.open(dsfPath.string());
        CHECK(opened && !p.isDopActive() && !p.dopFallbackReason().empty() && sharedFail->opens == 1,
              "Nem nyitható DoP eszköz: visszalépés PCM-re a megosztott kimeneten (ok: \"%s\")",
              p.dopFallbackReason().c_str());
    }
    // Visszalépés tesztje: kizárólagos mód nincs bekapcsolva -> openDop elutasítva ("notAllowed") -> visszalépés PCM-re
    {
        auto* sharedNoExcl = new NullShared;
        auto* selNoExcl = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(sharedNoExcl), std::make_unique<AlsaPlayerOutput>("null"));
        selNoExcl->setExclusive(false);
        FilePlayer p{ std::unique_ptr<PlayerOutput>(selNoExcl) };
        p.setDsdDop(true);
        const bool opened = p.open(dsfPath.string());
        CHECK(opened && !p.isDopActive() && p.dopFallbackReason() == "notAllowed" && sharedNoExcl->opens == 1,
              "Kizárólagos mód nélkül a DoP nem engedélyezett: visszalépés PCM-re (ok: \"%s\")",
              p.dopFallbackReason().c_str());
    }
    fs::remove(dsfPath);
    testAlsaSupportedRatesK11();
    testBusyDevice();

    std::printf("\n[7] SelectablePlayerOutput: kizárólagos állapot-értesítés és ALSA -> megosztott átmeneti hook\n");
    {
        auto* alsa7 = new AlsaPlayerOutput("null");
        auto* shared7 = new NullShared;
        auto* sel7 = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(shared7), std::unique_ptr<PlayerOutput>(alsa7));
        std::vector<bool> exclEvents;
        int fallbackHookCalls = 0;
        int sharedOpensAtHook = -1;
        sel7->setExclusiveChangedCallback([&](bool active) { exclEvents.push_back(active); });
        sel7->setBeforeFallbackToSharedHook([&]() {
            ++fallbackHookCalls;
            sharedOpensAtHook = shared7->opens.load();
        });
        const PlayerOutput::RenderFn silence = [](float* b, size_t n) { std::fill(b, b + n * 2, 0.0f); };

        // 1. Megosztott mód eleve: nincs exclusive esemény és nincs fallback hook
        CHECK(sel7->open(44100, silence, nullptr) && !sel7->exclusiveActive(), "megosztott megnyitás rendben");
        CHECK(exclEvents.empty() && fallbackHookCalls == 0, "tisztán megosztott módban nincs ALSA->megosztott hook");

        // 2. Kizárólagos megnyitás: exclusiveChanged(true)
        sel7->setExclusive(true);
        CHECK(sel7->open(44100, silence, nullptr) && sel7->exclusiveActive(), "kizárólagos (null) megnyitás rendben");
        CHECK(exclEvents.size() == 1 && exclEvents[0] == true, "kizárólagos megnyitáskor exclusiveChanged(true)");

        // 3. Váltás megosztottra (exclusive: false): előbb exclusiveChanged(false), majd fallback hook a shared->open előtt
        const int opensBefore = shared7->opens.load();
        sel7->setExclusive(false);
        CHECK(sel7->open(96000, silence, nullptr) && !sel7->exclusiveActive(), "váltás megosztottra (96 kHz) rendben");
        CHECK(exclEvents.size() == 2 && exclEvents[1] == false, "kizárólagos zárásakor exclusiveChanged(false)");
        CHECK(fallbackHookCalls == 1 && sharedOpensAtHook == opensBefore && shared7->opens.load() == opensBefore + 1,
              "ALSA -> megosztott váltáskor a hook pontosan a shared->open() előtt futott");

        // 4. Működő kizárólagos ALSA lezárása után sikertelen újranyitás -> visszalépésnél lefut a hook (wasExclusive == true)
        int openAttempt = 0;
        alsa7->setOpenHooksForTest(
            [&](snd_pcm_t** p, const char* dev) {
                if (++openAttempt == 1) return snd_pcm_open(p, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
                return -EINVAL;
            },
            200, 2000);
        sel7->setExclusive(true);
        CHECK(sel7->open(44100, silence, nullptr) && sel7->exclusiveActive(), "2. kizárólagos megnyitás (null) rendben");
        const int opensBeforeFallback = shared7->opens.load();
        CHECK(sel7->open(96000, silence, nullptr) && !sel7->exclusiveActive(),
              "aktív ALSA utáni sikertelen újranyitásnál visszalépés megosztottra");
        CHECK(fallbackHookCalls == 2 && sharedOpensAtHook == opensBeforeFallback && shared7->opens.load() == opensBeforeFallback + 1,
              "aktív kizárólagos lezárása utáni fallbacknél a hook a shared->open() előtt futott");

        // 5. Kizárólagos sikertelen megnyitás előzetes aktív kizárólagos nélkül -> NINCS várakozás / hook (wasExclusive == false)
        delete sel7;
        auto* alsaFail7 = new AlsaPlayerOutput("hw:99,0");
        auto* sharedFail7 = new NullShared;
        SelectablePlayerOutput selFail7{ std::unique_ptr<PlayerOutput>(sharedFail7), std::unique_ptr<PlayerOutput>(alsaFail7) };
        int failHookCalls = 0;
        selFail7.setBeforeFallbackToSharedHook([&]() { ++failHookCalls; });
        selFail7.setExclusive(true);
        CHECK(selFail7.open(96000, silence, nullptr) && !selFail7.exclusiveActive() && failHookCalls == 0,
              "előzetes aktív ALSA nélküli sikertelen kizárólagos nyitáskor nincs felesleges várakozás (hook = 0)");
    }

    testLongFilterFlush();

    std::printf("\n[H1] ALSA kimeneti szál CPU-idő mérése (PlayerOutput / FilePlayer)\n");
    {
        const fs::path wavH1 = aq_test::tempRoot("aq_alsa") / "aq_test_alsa_h1.wav";
        writeWav(wavH1, 48000, 48000 * 2);
        ChainPlayerDsp dsp(transparentParams());
        GateDsp gate(dsp);
        auto* alsaH1 = new AlsaPlayerOutput("null");
        alsaH1->setExclusiveDsp(&gate);
        auto* sharedH1 = new NullShared;
        auto* selH1 = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(sharedH1), std::unique_ptr<PlayerOutput>(alsaH1));
        selH1->setExclusive(true);
        FilePlayer fpH1{ std::unique_ptr<PlayerOutput>(selH1) };

        // U6: a szál pontosan kPeriods periódust dolgoz fel, a következőnél a kapuban vár. Ekkor az első kPeriods
        // periódus mérése (markStepFrames a writei után) már lefutott, a következőé még nem: a számlálók állnak.
        constexpr uint32_t kPeriods = 4;
        const auto s0 = fpH1.outputDspCpuSnapshot();
        CHECK(fpH1.open(wavH1.string()), "H1: teszt WAV megnyitása ALSA null kimeneten");
        gate.grant(kPeriods);
        const bool blocked = gate.waitEntered(kPeriods + 1, 5000);
        const auto s1 = fpH1.outputDspCpuSnapshot();
        const auto s1Direct = alsaH1->dspCpuSnapshot();
        const uint64_t expectedNs = gate.doneAudioNs();
        const auto r = ee_analyzer::load::computeCpuRatio(s0, s1);
        CHECK(blocked && r.valid && r.audioTimeNs == expectedNs && r.cpuTimeNs > 0 && r.ratio() > 0.0,
              "H1: ALSA kimeneti szál mér: pontosan %u periódus hangideje (audioNs=%llu, várt=%llu, cpuNs=%llu, ratio=%.4f)",
              kPeriods, static_cast<unsigned long long>(r.audioTimeNs), static_cast<unsigned long long>(expectedNs),
              static_cast<unsigned long long>(r.cpuTimeNs), r.ratio());
        CHECK(blocked && s1.audioTimeNs == s1Direct.audioTimeNs && s1.cpuTimeNs == s1Direct.cpuTimeNs,
              "H1: FilePlayer::outputDspCpuSnapshot() továbbítja az ALSA számlálókat (álló szálnál olvasva)");

        // Szünet a lejátszás közepén (a 2 s-os fájlból eddig kPeriods periódus szólt), nem a szám végén
        fpH1.pause();
        CHECK(fpH1.state() == FilePlayer::State::Paused, "H1: a szünet a lejátszás közepén jött (állapot: Paused)");
        gate.openGate();
        // A kapuban várt periódus még lefut és könyvelődik; utána a szál a szünet ágában vár.
        const bool lastBooked = waitUntil([&] {
            const uint64_t done = gate.doneAudioNs();
            return done > expectedNs && fpH1.outputDspCpuSnapshot().audioTimeNs == s0.audioTimeNs + done;
        }, 3000);
        const uint64_t pausedEntered = gate.entered();
        const auto p0 = fpH1.outputDspCpuSnapshot();
        // A kapu nyitva van, tehát csak a szünet tarthatja vissza a szálat: nem léphet újra a process()-be.
        const bool ranDuringPause = waitUntil([&] { return gate.entered() > pausedEntered; }, 300);
        const auto p1 = fpH1.outputDspCpuSnapshot();
        CHECK(lastBooked && pausedEntered == kPeriods + 1 && !ranDuringPause &&
                  !ee_analyzer::load::computeCpuRatio(p0, p1).valid,
              "H1: szünet alatt az ALSA-szál nem dolgozik, a hangideje nem nő (valid == false)");
        // Ellenpróba: folytatás után a szál újra dolgozik (élt, csak a szünet tartotta vissza).
        fpH1.play();
        CHECK(gate.waitEntered(pausedEntered + 1, 5000), "H1: folytatás után az ALSA-szál újra dolgozik");
        fpH1.stop();
        std::error_code ec;
        fs::remove(wavH1, ec);
    }

    std::printf("\n[8] Hangszóróvédelem: élő keresztváltónál nincs kizárólagos kimenet\n");
    {
        const fs::path wavX = fs::temp_directory_path() / "aq_alsa_xguard.wav";
        writeWav(wavX, 44100, 44100 * 5);
        auto* alsaX = new AlsaPlayerOutput("null");
        auto* sharedX = new NullShared;
        auto* selX = new SelectablePlayerOutput(std::unique_ptr<PlayerOutput>(sharedX), std::unique_ptr<PlayerOutput>(alsaX));
        FilePlayer pX{ std::unique_ptr<PlayerOutput>(selX) };
        selX->setExclusive(true);
        CHECK(!selX->setExclusiveBlocked(false) && pX.open(wavX.string()) && selX->exclusiveActive(), "tiltás nélkül kizárólagosan nyílik");
        // Bekapcsolás lejátszás közben: a hívó újranyitja a számot, és az a megosztott úton folytatódik
        const int opensX = sharedX->opens.load();
        CHECK(selX->setExclusiveBlocked(true), "a tiltás jelzi, hogy kizárólagos hangfolyam van nyitva");
        pX.reopenOutput();
        CHECK(!selX->exclusiveActive() && sharedX->opens.load() == opensX + 1 && pX.hasTrack(),
              "lejátszás közben: a kizárólagos bezárul, a szám a megosztott kimeneten folytatódik");
        pX.stop();
        CHECK(pX.open(wavX.string()) && !selX->exclusiveActive() && selX->wantExclusive(), "a következő szám is megosztott, a beállítás megmarad");
        std::string errX;
        CHECK(!selX->openDop(176400, [](int32_t*, size_t) {}, &errX) && !selX->exclusiveActive() && errX == "notAllowed",
              "a DoP sem nyit kizárólagos kimenetet");
        selX->setExclusiveBlocked(false);
        CHECK(pX.open(wavX.string()) && selX->exclusiveActive(), "a keresztváltó kikapcsolása után újra kizárólagos");
        pX.stop();
        std::error_code ecX;
        fs::remove(wavX, ecX);
    }

    testExactPath();
    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
