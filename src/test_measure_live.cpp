/**
 * @file test_measure_live.cpp
 * @brief A teljes szobamérés élő tesztje (tests/live/measure_live.sh indítja elszigetelt PipeWire-ben).
 *
 * Valódi út, mikrofon helyett visszacsatolással: a mérésvezénylő (room/measurement_session.hpp) a motor beépített
 * lejátszójával (FilePlayer + PwPlayerOutput) a `dac_st` sztereó null-kimenetre játssza a mérőjelet, a PipeWire-es
 * felvevő a `dac_st` monitorjáról vesz fel, majd a kiértékelés lefut. A hurok digitális, így a mért görbe sík, a
 * bal–jobb különbség 0 – ezt ellenőrizzük, a lánc mérési módjának be- és kikapcsolásával együtt.
 */
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "live_test_guard.hpp"
#include "chain_player_dsp.hpp"
#include "file_player.hpp"
#include "player_output_pw.hpp"
#include "room/measurement_session.hpp"

using namespace aqulify::room;
namespace player = ee_analyzer::player;

static int g_fail = 0;
#define CHECK(c, ...) do { const bool ok_ = static_cast<bool>(c); std::printf("  [%s] ", ok_ ? "OK" : "HIBA"); std::printf(__VA_ARGS__); std::printf("\n"); if (!ok_) ++g_fail; } while (0)

// Saját, egyedi ideiglenes mappa folyamatonként (a mérőjel fix nevű fájlba kerül, ezért két egyszerre futó
// tesztfolyamat a közös /tmp-ben összeakadna); a folyamat végén törlődik.
namespace {
struct TestTempDir {
    std::filesystem::path path;
    TestTempDir() {
        std::error_code ec;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path(ec) /
               ("aq_test_measure_live_" + std::to_string(static_cast<long long>(::getpid())) + "_" + std::to_string(static_cast<long long>(stamp)));
        std::filesystem::create_directories(path, ec);
    }
    ~TestTempDir() { std::error_code ec; std::filesystem::remove_all(path, ec); }
};
const std::string& testTempDir() { static TestTempDir t; static const std::string s = t.path.string(); return s; }
}  // namespace

static std::mutex g_mu;
static std::vector<std::string> g_posts;
static std::atomic<int> g_bypassOn{0}, g_bypassOff{0};

static std::string waitFor(MeasurementSession& s, const char* type, double maxSec) {
    const std::string key = std::string("\"type\":\"") + type + "\"";
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(maxSec * 1000));
    for (;;) {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            for (const auto& p : g_posts) if (p.find(key) != std::string::npos) return p;
        }
        if (!s.busy() || std::chrono::steady_clock::now() > until) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            std::lock_guard<std::mutex> lk(g_mu);
            for (const auto& p : g_posts) if (p.find(key) != std::string::npos) return p;
            return std::string();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

static std::vector<double> jsonArr(const std::string& j, const std::string& key) {
    std::vector<double> v;
    auto p = j.find("\"" + key + "\":[");
    if (p == std::string::npos) return v;
    p += key.size() + 4;
    while (p < j.size() && j[p] != ']') {
        char* e = nullptr;
        v.push_back(std::strtod(j.c_str() + p, &e));
        p = static_cast<size_t>(e - j.c_str());
        if (p < j.size() && j[p] == ',') ++p;
    }
    return v;
}

static double jsonNum(const std::string& j, const std::string& key) {
    const auto p = j.find("\"" + key + "\":");
    return p == std::string::npos ? NAN : std::atof(j.c_str() + p + key.size() + 3);
}

static void lastErrors() {
    std::lock_guard<std::mutex> lk(g_mu);
    for (const auto& p : g_posts) if (p.find("measurement_error") != std::string::npos) std::printf("     %s\n", p.c_str());
}

/**
 * U1: a lejátszó kimenete a valódi lánccal. A render után a ChainPlayerDsp (AetherChain) dolgozza fel a blokkot a
 * kimenet szálán – ugyanaz a lánc és ugyanaz a paraméterátadás (seqlock), mint a motor kizárólagos útján.
 */
class ChainedOutput : public player::PlayerOutput {
public:
    ChainedOutput(std::unique_ptr<player::PlayerOutput> inner, player::ChainPlayerDsp* dsp) : inner_(std::move(inner)), dsp_(dsp) {}
    bool open(uint32_t sr, RenderFn render, std::string* error) override {
        dsp_->prepare(sr, 16384, 0);
        player::ChainPlayerDsp* d = dsp_;
        return inner_->open(sr, [render, d](float* st, size_t n) { render(st, n); d->process(st, n); }, error);
    }
    void close() override { inner_->close(); }
    void setActive(bool a) override { inner_->setActive(a); }
    void lock() override { inner_->lock(); }
    void unlock() override { inner_->unlock(); }
    void flush() override { inner_->flush(); dsp_->flush(); }
    uint64_t consumedFrames() const override { return inner_->consumedFrames(); }
    std::vector<uint32_t> supportedRates() const override { return inner_->supportedRates(); }
    uint32_t actualRate() const override { return inner_->actualRate(); }
private:
    std::unique_ptr<player::PlayerOutput> inner_;
    player::ChainPlayerDsp* dsp_;
};

static double atFreq(const std::vector<double>& f, const std::vector<double>& m, double hz) {
    double best = 1e9, v = NAN;
    for (size_t i = 0; i < f.size() && i < m.size(); ++i) {
        const double d = std::fabs(std::log(f[i] / hz));
        if (d < best) { best = d; v = m[i]; }
    }
    return v;
}

/**
 * U1: ellenőrző mérés a valódi lánccal. A felhasználó beállítása: EQ (−6 dB, 100 Hz, Q 1), −6 dB előerősítés és
 * bekapcsolt crossfeed (hangszínező modul). A korrekció nélküli mérés (Full) sík görbét ad; az ellenőrző mérés
 * (Verify) a beállított szűrőt mutatja, a crossfeed nélkül; a lánc a mérés után a felhasználó beállítására áll vissza.
 * A mérési mód a motorok kapuján (room/measure_bypass.hpp, ParamGate) át jut a láncba.
 */
static void testU1VerifyLive() {
    std::printf("[U1] Ellenőrző mérés a valódi lánccal (EQ −6 dB @ 100 Hz, előerősítés −6 dB, crossfeed be)\n");
    using namespace ee_analyzer;
    ParamData user{};
    user.flags = kFlagEq | kFlagCrossfeed | kFlagInitialized;
    user.preampDb = -6.0f;
    user.numBands = 1;
    user.bands[0].type = static_cast<int32_t>(EqBandType::Bell);
    user.bands[0].mode = static_cast<int32_t>(EqFilterMode::RlcBt);
    user.bands[0].freq = 100.0f;
    user.bands[0].gainDb = -6.0f;
    user.bands[0].q = 1.0f;
    auto dsp = std::make_unique<player::ChainPlayerDsp>(user);
    player::FilePlayer fp(std::make_unique<ChainedOutput>(std::make_unique<player::PwPlayerOutput>("dac_st"), dsp.get()));

    std::mutex pmu;
    ParamData cur = user, live = user;   // a felhasználó beállítása; ami a láncba jut
    std::vector<MeasureBypass> modes;
    ParamGate gate(pmu, cur, [&](const ParamData& p) {
        { std::lock_guard<std::mutex> lk(pmu); live = p; }
        dsp->setParams(p);
    });
    SessionDeps d;
    d.tempDir = testTempDir();
    d.bypassChain = [&](MeasureBypass m) {
        { std::lock_guard<std::mutex> lk(pmu); modes.push_back(m); }
        gate.setMode(m);
    };
    d.chainPreampDb = [&]() -> float { std::lock_guard<std::mutex> lk(pmu); return cur.preampDb; };
    d.playFile = [&fp](const std::string& path, std::string& err) { return fp.open(path, &err, 0, /*bypassUpsample=*/true); };
    d.stopPlayback = [&fp] { fp.stop(); };
    d.pauseMedia = [] {};
    d.makeMic = [] { return createMicCapture(); };
    d.post = [](const std::string& s) { std::lock_guard<std::mutex> lk(g_mu); g_posts.push_back(s); };
    MeasurementSession s(std::move(d));

    MeasureConfig cfg;
    cfg.channel = "left";
    cfg.durationSec = 2.0f;
    cfg.levelDb = -12.0f;
    cfg.targetType = "flat";
    cfg.smoothingFraction = 12;
    std::string res[2];
    for (int v = 0; v < 2; ++v) {
        { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
        std::string err;
        CHECK(s.startMeasurement(cfg, "dac_st", err, false, v == 1), "U1.%d: %s mérés indul (%s)", v + 1,
              v ? "ellenőrző" : "korrekció nélküli", err.c_str());
        res[v] = waitFor(s, "measurement_result", 30.0);
        CHECK(!res[v].empty(), "U1.%d: eredmény érkezett", v + 1);
        if (res[v].empty()) { lastErrors(); return; }
    }
    {
        std::lock_guard<std::mutex> lk(pmu);
        CHECK((modes == std::vector<MeasureBypass>{ MeasureBypass::Full, MeasureBypass::Off, MeasureBypass::Verify, MeasureBypass::Off }),
              "U1.3: a lánc módjai: Full, Off, Verify, Off (%zu hívás)", modes.size());
        CHECK(std::memcmp(&live, &user, sizeof(ParamData)) == 0 && std::memcmp(&cur, &user, sizeof(ParamData)) == 0,
              "U1.3: a mérések után a felhasználó beállítása szól");
    }
    const auto f = jsonArr(res[0], "freqs"), m = jsonArr(res[0], "measured_dbs");
    double maxDev = 0.0;
    for (size_t i = 0; i < f.size() && i < m.size(); ++i)
        if (f[i] >= 30.0 && f[i] <= 16000.0) maxDev = std::max(maxDev, std::fabs(m[i]));
    CHECK(f.size() > 100 && maxDev < 1.0, "U1.4: a korrekció nélküli görbe sík (±1 dB): %.2f dB", maxDev);
    const auto vf = jsonArr(res[1], "freqs"), vm = jsonArr(res[1], "verify_measured_dbs");
    const double v100 = atFreq(vf, vm, 100.0), v50 = atFreq(vf, vm, 50.0), v30 = atFreq(vf, vm, 30.0);
    double hiDev = 0.0;
    for (size_t i = 0; i < vf.size() && i < vm.size(); ++i)
        if (vf[i] >= 1000.0 && vf[i] <= 16000.0) hiDev = std::max(hiDev, std::fabs(vm[i]));
    std::printf("     ellenőrző görbe: 30 Hz %+.2f, 50 Hz %+.2f, 100 Hz %+.2f dB, 1–16 kHz legfeljebb %.2f dB; maradék %.2f -> %.2f dB;"
                " SNR %.1f dB (romlás %.1f dB)\n", v30, v50, v100, hiDev, jsonNum(res[1], "verify_before_residual_rms_db"),
                jsonNum(res[1], "verify_residual_rms_db"), jsonNum(res[1], "verify_snr_db"), jsonNum(res[1], "verify_snr_drop_db"));
    CHECK(vm.size() == vf.size() && std::fabs(v100 - (-6.0)) < 1.0, "U1.5: az ellenőrző görbe a beállított szűrőt mutatja (100 Hz: %+.2f dB)", v100);
    CHECK(hiDev < 1.0, "U1.5: 1–16 kHz-en sík, a crossfeed nem szól (%.2f dB)", hiDev);
    CHECK(std::fabs(atFreq(f, m, 100.0)) < 1.0, "U1.5: a measured_dbs a korrekció nélküli pont marad (100 Hz: %+.2f dB)", atFreq(f, m, 100.0));
    // A −6 dB előerősítés bent volt: az ellenőrző pont csúcsszintje ennyivel kisebb. A digitális hurokban a zajpadló a
    // jellel együtt skálázódik, így a jel-zaj viszony nem romlik, és a verify_low_snr helyesen false (a valódi
    // teremben a zaj állandó: ott romlana; ezt a test_room U1.11 ellenőrzi).
    const double basePk = jsonNum(res[0], "peak_db");
    const auto vp = res[1].find("\"verify_points\":[");
    const double verPk = vp == std::string::npos ? NAN : jsonNum(res[1].substr(vp), "peak_db");
    std::printf("     csúcsszint: korrekció nélkül %.2f dBFS, ellenőrzőnél %.2f dBFS\n", basePk, verPk);
    CHECK(std::fabs(jsonNum(res[1], "verify_preamp_db") + 6.0) < 0.01 && std::fabs(verPk - basePk + 6.0) < 1.0,
          "U1.6: a −6 dB előerősítés bent volt: verify_preamp_db = −6, a csúcs %.2f dB-lel kisebb", basePk - verPk);
    CHECK(std::fabs(jsonNum(res[1], "verify_snr_drop_db")) < 3.0 && res[1].find("\"verify_low_snr\":false") != std::string::npos,
          "U1.6: SNR-romlás nélkül nincs figyelmeztetés (%.1f dB)", jsonNum(res[1], "verify_snr_drop_db"));
    CHECK(s.pointCount() == 1 && s.verifyPointCount() == 1, "U1.7: a pontok külön listában (%zu / %zu)", s.pointCount(), s.verifyPointCount());
}

int main(int argc, char** argv) {
    if (!liveTestIsolated("tests/live/measure_live.sh")) return kLiveTestNotIsolated;
    // "test_measure_live u1": csak az U1 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "u1") {
        testU1VerifyLive();
        std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nMINDEN TESZT SIKERES (0 hiba)\n", g_fail);
        return g_fail ? 1 : 0;
    }
    std::printf("[1] Élő mérés: a motor lejátszója -> dac_st (sztereó null-kimenet) -> monitor-felvétel -> kiértékelés\n");
    player::FilePlayer fp(std::make_unique<player::PwPlayerOutput>("dac_st"));
    SessionDeps d;
    d.tempDir = testTempDir();
    d.bypassChain = [](MeasureBypass m) { (m != MeasureBypass::Off ? g_bypassOn : g_bypassOff)++; };
    d.playFile = [&fp](const std::string& path, std::string& err) { return fp.open(path, &err, 0, /*bypassUpsample=*/true); };
    d.stopPlayback = [&fp] { fp.stop(); };
    d.pauseMedia = [] {};
    d.makeMic = [] { return createMicCapture(); };
    d.post = [](const std::string& s) { std::lock_guard<std::mutex> lk(g_mu); g_posts.push_back(s); };
    MeasurementSession s(std::move(d));

    const std::string list = s.listInputsJson();
    CHECK(list.find("\"available\":true") != std::string::npos, "a felvevő elérhető: %.120s", list.c_str());

    for (const char* ch : { "left", "both" }) {
        { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
        MeasureConfig cfg;
        cfg.channel = ch;
        cfg.durationSec = 3.0f;   // a felület mérőjele (toolsStore: 3,0 s); 2026-12-21 előtt 2 s
        cfg.levelDb = -12.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 12;
        std::string err;
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(s.startMeasurement(cfg, "dac_st", err), "%s: a mérés elindul", ch);
        const std::string res = waitFor(s, "measurement_result", 30.0);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(!res.empty(), "%s: eredmény érkezett (%.1f s)", ch, secs);
        if (res.empty()) { lastErrors(); continue; }
        // K1: a mérőjel bemelegítéssel kezdődik (zaj + csend a sweep előtt), ezért a mérés legalább ennyivel hosszabb
        const double warmSec = MeasurementSession::kWarmupSec + MeasurementSession::kWarmupGapSec;
        CHECK(secs > warmSec + MeasurementSession::kLeadSec + cfg.durationSec, "%s: a mérés a bemelegítéssel együtt fut (%.1f s > %.1f s)",
              ch, secs, warmSec + MeasurementSession::kLeadSec + cfg.durationSec);
        const auto f = jsonArr(res, "freqs"), m = jsonArr(res, "measured_dbs");
        double maxDev = 0.0, atF = 0.0;
        for (size_t i = 0; i < f.size() && i < m.size(); ++i)
            if (f[i] >= 30.0 && f[i] <= 16000.0 && std::fabs(m[i]) > maxDev) { maxDev = std::fabs(m[i]); atF = f[i]; }
        std::printf("     görbe: %zu pont, legnagyobb eltérés 30 Hz – 16 kHz: %.2f dB (%.0f Hz); SNR %.1f dB\n",
                    f.size(), maxDev, atF, jsonNum(res, "snr_db"));
        CHECK(f.size() > 100 && maxDev < 1.0, "%s: a digitális hurok görbéje sík (±1 dB): %.2f dB", ch, maxDev);
        // Elő-rész (2026-12-21): a basszus a valódi úton is sík (25–250 Hz, ±0,1 dB; a régi 5 ms-os elő-résszel
        // kb. −0,4 dB volt). 3 s-os sweepnél az elő-rész 100 ms (deconvPreMs); 2 s-nál 26 Hz körül 0,18 dB maradt.
        double bassDev = 0.0, bassF = 0.0;
        for (size_t i = 0; i < f.size() && i < m.size(); ++i)
            if (f[i] >= 25.0 && f[i] <= 250.0 && std::fabs(m[i]) > bassDev) { bassDev = std::fabs(m[i]); bassF = f[i]; }
        std::printf("     basszus 25–250 Hz: legnagyobb eltérés %.3f dB (%.1f Hz)\n", bassDev, bassF);
        CHECK(bassDev <= 0.1, "%s: a basszus a digitális hurokban ±0,1 dB-en belül (%.3f dB)", ch, bassDev);
        CHECK(jsonNum(res, "snr_db") > 40.0, "%s: jel-zaj viszony > 40 dB", ch);
        // S2b: sík hurok -> az alsó pont a rács alja, nincs mélyvágás-javaslat (a mező jelen van, értéke 0)
        CHECK(jsonNum(res, "recommended_subsonic_hz") == 0.0, "%s: sík hurok: recommended_subsonic_hz 0 (alsó pont %.1f Hz)",
              ch, jsonNum(res, "speaker_low_cutoff_hz"));
        if (std::string(ch) == "both") {
            const double lr = jsonNum(res, "lr_delay_ms");
            std::printf("     bal–jobb különbség: %.3f ms\n", lr);
            CHECK(std::fabs(lr) < 0.05, "both: a bal–jobb különbség ~0 (%.3f ms)", lr);
            CHECK(res.find("\"lr_polarity_differs\":false") != std::string::npos, "both: azonos polaritás");
            CHECK(res.find("\"bands_left\":[") != std::string::npos && res.find("\"bands_right\":[") != std::string::npos,
                  "both: bands_left és bands_right megérkezik");
            CHECK(!std::isnan(jsonNum(res, "lr_level_diff_db")) && std::fabs(jsonNum(res, "lr_level_diff_db")) < 0.5,
                  "both: lr_level_diff_db ~ 0 dB a digitális hurokban (%.2f)", jsonNum(res, "lr_level_diff_db"));
        }
        CHECK(g_bypassOn.load() == g_bypassOff.load(), "%s: a lánc visszaállt (%d/%d)", ch, g_bypassOn.load(), g_bypassOff.load());
    }

    std::printf("[2] Szintpróba élőben (mic_level) és leállítás\n");
    {
        { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
        std::string err;
        CHECK(s.startLevelCheck("dac_st", -20.0f, "both", err), "a szintpróba elindul");
        // K1: a szintüzenetek a rövid bemelegítés után indulnak
        std::this_thread::sleep_for(std::chrono::milliseconds(2500 + static_cast<int>(1000.0 *
            (MeasurementSession::kLevelWarmupSec + MeasurementSession::kLevelWarmupGapSec))));
        s.stop();
        for (int i = 0; i < 100 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        double maxPk = -200.0;
        int n = 0;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            for (const auto& p : g_posts)
                if (p.find("\"type\":\"mic_level\"") != std::string::npos) { ++n; maxPk = std::max(maxPk, jsonNum(p, "peak_db")); }
        }
        std::printf("     %d szintüzenet, legnagyobb csúcs: %.1f dBFS (a jel: −20 dBFS, a monitor monóra keverve)\n", n, maxPk);
        CHECK(n >= 10, "szintüzenetek érkeznek (%d)", n);
        CHECK(maxPk > -30.0 && maxPk < -10.0, "a mért szint a lejátszott szint körül: %.1f dBFS", maxPk);
        CHECK(!s.busy() && g_bypassOn.load() == g_bypassOff.load(), "leállt, a lánc visszaállt");
    }

    std::printf("[3] Nem létező mikrofon: érthető hiba, a lánc érintetlen\n");
    {
        { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
        const int on = g_bypassOn.load();
        MeasureConfig cfg;
        std::string err;
        s.startMeasurement(cfg, "nincs-ilyen-mikrofon", err);
        const std::string e = waitFor(s, "measurement_error", 10.0);
        CHECK(e.find("MIC_no_device") != std::string::npos, "hiba: %s", e.c_str());
        CHECK(g_bypassOn.load() == on, "a lánc nem változott");
    }


    std::printf("[K15] Szobamérés bekapcsolt felmintavételezés (×2, minimumfázis) mellett: megkerülő út\n");
    {
        for (int i = 0; i < 100 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
        ee_analyzer::audioopt::AudioOptions uo;
        uo.upsampleRule = ee_analyzer::audioopt::UpsampleRule::Double;
        uo.upsamplePreset = 2; // Minimumfázis
        uo.upsamplePhase = 0.0;
        uo.upsampleHeadroomDb = -1.0f;
        fp.setUpsampleOptions(uo);
        const uint64_t procBefore = fp.upsampleProcessedFrames();

        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 2.0f;
        cfg.levelDb = -12.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 12;
        std::string err;
        CHECK(s.startMeasurement(cfg, "dac_st", err), "K15: a mérés elindul bekapcsolt felmintavételezéssel");
        const std::string res = waitFor(s, "measurement_result", 30.0);
        CHECK(!res.empty(), "K15: mérési eredmény érkezett");
        if (!res.empty()) {
            const auto f = jsonArr(res, "freqs"), m = jsonArr(res, "measured_dbs");
            double maxDev = 0.0;
            for (size_t i = 0; i < f.size() && i < m.size(); ++i)
                if (f[i] >= 30.0 && f[i] <= 16000.0 && std::fabs(m[i]) > maxDev) maxDev = std::fabs(m[i]);
            CHECK(f.size() > 100 && maxDev < 1.0, "K15: a görbe sík (±1 dB): %.2f dB", maxDev);
            CHECK(jsonNum(res, "snr_db") > 40.0, "K15: SNR > 40 dB (%.1f dB)", jsonNum(res, "snr_db"));
        }
        const uint64_t procAfter = fp.upsampleProcessedFrames();
        CHECK(procAfter == procBefore && !fp.isUpsampleActive() && fp.upsampleReason() == "bypass",
              "K15: a felmintavételező nem futott a mérés alatt (feldolgozott keretek: %llu -> %llu, ok: %s)",
              static_cast<unsigned long long>(procBefore),
              static_cast<unsigned long long>(procAfter),
              fp.upsampleReason().c_str());
    }

    std::printf("[4] Élő mérés kalibrációs görbével, 2 pont teljesítményátlagával és recompute-tal\n");
    {
        for (int i = 0; i < 100 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 1.5f;
        cfg.levelDb = -12.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = -1; // változó simítás
        cfg.micCal = {
            { 20.0f, 0.0f, 0.0f },
            { 1000.0f, 0.0f, 0.0f },
            { 5000.0f, 3.0f, 0.0f },
            { 20000.0f, 3.0f, 0.0f }
        };
        std::string res2;
        for (int pt = 0; pt < 2; ++pt) {
            { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
            std::string err;
            CHECK(s.startMeasurement(cfg, "dac_st", err, /*append=*/pt > 0), "4.%d: kalibrált pont indul", pt + 1);
            res2 = waitFor(s, "measurement_result", 30.0);
            CHECK(!res2.empty(), "4.%d: eredmény érkezett", pt + 1);
        }
        if (!res2.empty()) {
            CHECK(static_cast<int>(jsonNum(res2, "point_count")) == 2, "4: 2 mérési pont átlagolva (point_count=2)");
            const auto f = jsonArr(res2, "freqs"), m = jsonArr(res2, "measured_dbs");
            double v10k = 0.0, best = 1e9;
            for (size_t i = 0; i < f.size() && i < m.size(); ++i) {
                double d = std::fabs(std::log(f[i] / 10000.0));
                if (d < best) { best = d; v10k = m[i]; }
            }
            std::printf("     kalibrált 2 pontos hurok 10 kHz-en: %+.2f dB (várt ~ -3.0 dB)\n", v10k);
            CHECK(std::fabs(v10k - (-3.0)) < 0.8, "4: kalibráció levonása 10 kHz-en ~ -3.0 dB (%.2f)", v10k);
        }
        // Recompute új célgörbére
        for (int i = 0; i < 100 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));   // az eredmény kicsit a foglaltság vége előtt jön
        { std::lock_guard<std::mutex> lk(g_mu); g_posts.clear(); }
        MeasureConfig cfgRec = cfg;
        cfgRec.targetType = "room_balanced";
        cfgRec.customTargetParams = true;
        cfgRec.targetBassDb = 4.0f;
        cfgRec.targetTrebleDb = -3.0f;
        cfgRec.targetKneeHz = 160.0f;
        std::string rerr;
        CHECK(s.recompute(cfgRec, rerr), "4: recompute sikeres (%s)", rerr.c_str());
        const std::string recRes = waitFor(s, "measurement_result", 5.0);
        CHECK(!recRes.empty() && recRes.find("\"recomputed\":true") != std::string::npos, "4: recompute eredmény érkezett");
    }

    for (int i = 0; i < 100 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    testU1VerifyLive();

    std::printf(g_fail ? "\nHIBA: %d ellenőrzés nem sikerült\n" : "\nMINDEN TESZT SIKERES (0 hiba)\n", g_fail);
    return g_fail ? 1 : 0;
}
