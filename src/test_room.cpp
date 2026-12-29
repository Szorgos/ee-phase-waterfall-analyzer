/**
 * @file test_room.cpp
 * @brief Saját szobamérő és korrekciós mag tesztjei szintetikus szobával.
 */

#include "room/room_correction.hpp"
#include "room/measurement_manager.hpp"
#include "room/measurement_session.hpp"
#include "room/room_analysis.hpp"
#include "room/mic_start_handshake.hpp"
#include "room/mic_cal_parse.hpp"
#include "room/mic_cal_store.hpp"
#include "room/wasapi_errors.hpp"
#include "room/mic_raw_state.hpp"
#include "room/hum_remove.hpp"
#include "room/room_resonances.hpp"
#include "ir_data.hpp"
#include "room/bass_joint.hpp"
#include "room/bass_joint_json.hpp"
#include "room/detailed_json.hpp"
#include "room/alignment_analysis.hpp"
#include "ee_dsp.hpp"
#include "multi_output.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <process.h>
#define AQ_TEST_GETPID _getpid
#else
#include <unistd.h>
#define AQ_TEST_GETPID getpid
#endif
#ifdef _WIN32   // a windows.h (durable_file.hpp) régi makrói; a tesztben ezek változónevek
#undef near
#undef far
#endif

#define CHECK(cond, ...) \
    do { \
        if (!(cond)) { \
            std::printf("HIBA: " __VA_ARGS__); \
            std::printf(" (%s:%d)\n", __FILE__, __LINE__); \
            std::exit(1); \
        } \
    } while (0)

using namespace aqulify::room;

/**
 * A szintetikus szoba (SyntheticRoom::acousticFilters) és a mikrofonmenet egy szűrőjének menete (dB). Ezek RBJ szerinti
 * szűrők, nem a motor EQ-sávjai: a harang Q-ja mást jelent, mint a motoré (engine_filter.hpp).
 */
static float roomFilterDb(const AutoEqBand& b, float f) { return b.type == 1 ? evalRbjBellDb(b, f) : evalFilterDb(b, f); }

/** A motor EQ-sávjai úgy átírva, hogy az RBJ szűrőkkel számoló SyntheticRoom ugyanazt a harangot szólaltassa meg. */
static std::vector<AutoEqBand> asRoomFilters(std::vector<AutoEqBand> bands) {
    for (auto& b : bands)
        if (b.type == 1) b.q = static_cast<float>(bellQEngineToRbj(b.q, b.gainDb));
    return bands;
}

static void testSweepAndInverse() {
    std::printf("[1] Sweep és inverz szűrő generálás (Farina-módszer)\n");
    const uint32_t sr = 48000;
    const double dur = 1.0; // 1 másodperc
    const double f1 = 20.0, f2 = 20000.0;

    auto sweep = generateLogSweep(f1, f2, dur, sr, 0.2f, 10.0);
    auto inv = generateInverseFilter(f1, f2, dur, sr, 0.2f, 10.0);

    CHECK(!sweep.empty(), "Sweep nem üres");
    CHECK(!inv.empty(), "Inverz szűrő nem üres");
    CHECK(sweep.size() == inv.size(), "Sweep és inverz hossza egyezik (%zu vs %zu)", sweep.size(), inv.size());

    // A sweep és az inverz valódi (lineáris) konvolúciója: csúcs az N−1. mintán, értéke 1, és az
    // átvitele a sweep tartományában sík (nem dől) – a korábbi teszt csak skaláris szorzatot nézett.
    const size_t N = sweep.size();
    size_t n = 1;
    while (n < 2 * N) n <<= 1;
    std::vector<std::complex<double>> A(n), B(n);
    for (size_t i = 0; i < N; ++i) { A[i] = sweep[i]; B[i] = inv[i]; }
    fftRadix2(A, false);
    fftRadix2(B, false);
    std::vector<std::complex<double>> H(n);
    for (size_t i = 0; i < n; ++i) H[i] = A[i] * B[i];
    // a frekvenciaátvitel (|S·I|) 100 Hz, 1 kHz és 10 kHz-en (a sávszélektől távol)
    auto magAt = [&](double f) { return 20.0 * std::log10(std::abs(H[static_cast<size_t>(std::round(f * n / sr))])); };
    const double m100 = magAt(100.0), m1k = magAt(1000.0), m10k = magAt(10000.0);
    std::printf("   -> átvitel: 100 Hz %+.2f, 1 kHz %+.2f, 10 kHz %+.2f dB\n", m100, m1k, m10k);
    CHECK(std::fabs(m100 - m1k) < 0.5 && std::fabs(m10k - m1k) < 0.5, "a sweep · inverz átvitele sík (±0,5 dB)");
    fftRadix2(H, true);
    size_t pk = 0;
    for (size_t i = 0; i < n; ++i) if (std::abs(H[i].real()) > std::abs(H[pk].real())) pk = i;
    CHECK(pk == N - 1, "a csúcs az N−1. mintán (kapott: %zu, várt: %zu)", pk, N - 1);
    const double dotPeak = H[pk].real();   // az inverz a sweep amplitúdóját is kiegyenlíti
    CHECK(std::abs(dotPeak - 1.0) < 0.05, "Dirac csúcs ~1.0 (mért: %.4f)", dotPeak);
    std::printf("   -> Dirac rekonstrukció csúcsérték: %.4f (tűrés: 0.05)\n", dotPeak);
}

static void testSyntheticRoomDeconvolution() {
    std::printf("[2] Szintetikus szoba dekonvolúciója, késleltetés és polaritás\n");
    const uint32_t sr = 48000;
    const double dur = 1.0;
    const double f1 = 20.0, f2 = 20000.0;

    auto sweep = generateLogSweep(f1, f2, dur, sr, 0.2f, 10.0);

    SyntheticRoom room;
    room.delayMs = 12.5f;           // 12.5 ms késleltetés
    room.invertPolarity = true;      // Fordított polaritás
    room.noiseLevel = 0.0001f;       // Kis alapzaj

    auto recorded = room.simulateResponse(sweep, sr);
    CHECK(recorded.size() > sweep.size(), "Felvétel hossza megfelelő");

    auto result = deconvolve(recorded, sweep, sr);
    CHECK(!result.ir.empty(), "Dekonvolválási eredmény nem üres");

    // Késleltetés ellenőrzése: elvárt 12.5 ms, megengedett tűrés 0.1 ms
    const float delayDiff = std::abs(result.delayMs - 12.5f);
    CHECK(delayDiff < 0.1f, "Késleltetés felismerve: mért %.2f ms, elvárt 12.5 ms (eltérés: %.3f ms)",
          result.delayMs, delayDiff);

    // Polaritás ellenőrzése
    CHECK(result.invertedPolarity, "Fordított polaritás helyesen felismerve");
    CHECK(result.peakValue < 0.0f, "Csúcs értéke negatív: %.4f", result.peakValue);

    std::printf("   -> Mért késleltetés: %.2f ms (tűrés: 0.1 ms)\n", result.delayMs);
    std::printf("   -> Polaritás fordítás: felismerve (csúcs: %.4f)\n", result.peakValue);
    std::printf("   -> Jel-zaj viszony (SNR): %.1f dB\n", result.snrDb);
}

static void testSmoothingAndAutoEq() {
    std::printf("[3] Simítás és Auto-EQ célgörbe illesztés és gain korlátok\n");

    // Szintetikus frekvenciamenet generálása (1/24 oktáv sűrűséggel 20 Hz .. 20 kHz)
    std::vector<FreqPoint> rawResponse;
    for (int i = 0; i < 240; ++i) {
        const double f = 20.0 * std::pow(20000.0 / 20.0, static_cast<double>(i) / 239.0);
        // Szoba módus: 45 Hz körül +6 dB csúcs (Q=5), 120 Hz körül -6 dB kioltás
        double mag = 0.0;
        const double w45 = f / 45.0;
        mag += 6.0 / (1.0 + 25.0 * (w45 - 1.0 / w45) * (w45 - 1.0 / w45)); // +6 dB peak
        const double w120 = f / 120.0;
        mag -= 6.0 / (1.0 + 9.0 * (w120 - 1.0 / w120) * (w120 - 1.0 / w120)); // -6 dB dip

        FreqPoint pt;
        pt.freq = static_cast<float>(f);
        pt.magDb = static_cast<float>(mag);
        rawResponse.push_back(pt);
    }

    // 1/6 oktáv simítás
    auto smoothed = smoothSpectrum(rawResponse, 6);
    CHECK(smoothed.size() == rawResponse.size(), "Simított pontok száma egyezik");

    // Auto-EQ számítása max +3 dB emelési korláttal
    auto eqRes = calculateAutoEq(smoothed, {}, 10, 3.0f, -24.0f);
    CHECK(!eqRes.bands.empty(), "Auto-EQ talált korrekciós sávokat (db: %zu)", eqRes.bands.size());

    // Ellenőrzés 1: A 45 Hz-es kiemelést visszavágja (negatív gain ~ -6 dB)
    bool found45Mode = false;
    for (const auto& b : eqRes.bands) {
        if (std::abs(b.freq - 45.0f) < 8.0f && b.gainDb < -3.0f) {
            found45Mode = true;
            std::printf("   -> 45 Hz-es szobamódus korrekciója: %.1f Hz, gain: %.2f dB, Q: %.2f\n",
                        b.freq, b.gainDb, b.q);
            break;
        }
    }
    CHECK(found45Mode, "45 Hz-es szobamódus vágása sikeres");

    // Ellenőrzés 2: A 120 Hz-es kioltást NEM kompenzálja túl: maxBoostDb (+3 dB) betartva!
    for (const auto& b : eqRes.bands) {
        CHECK(b.gainDb <= 3.01f, "Maximális emelési korlát betartva (mért sáv gain: %.2f dB > 3.0 dB)", b.gainDb);
    }

    CHECK(eqRes.rmsErrorDb < 1.5f, "Auto-EQ RMS reziduális hiba kicsi: %.2f dB (tűrés: 1.5 dB)", eqRes.rmsErrorDb);
    std::printf("   -> Auto-EQ sávok száma: %zu, RMS maradék hiba: %.2f dB\n", eqRes.bands.size(), eqRes.rmsErrorDb);

    // Többpozíciós energiamérés (Power Averaging) tesztje
    std::vector<std::vector<FreqPoint>> posList = { rawResponse, smoothed };
    auto avgPos = powerAveragePositions(posList);
    CHECK(avgPos.size() == rawResponse.size(), "Többpontos átlagolás pontszáma egyezik");
    std::printf("   -> Többpontos energiamérések átlagolása: sikeres (%zu pozíció)\n", posList.size());
}

static void testMicCalibration() {
    std::printf("[4] Mikrofon-kalibráció beolvasása és motoroldali levonása (10-mikrofon-kalibracio.txt)\n");
#ifdef AQ_TEST_DATA_DIR
    const std::string calPath = std::string(AQ_TEST_DATA_DIR) + "/import/10-mikrofon-kalibracio.txt";
#else
    const std::string calPath = "tests/data/import/10-mikrofon-kalibracio.txt";
#endif
    std::ifstream in(calPath);
    CHECK(in.is_open(), "Kalibrációs mintafájl megnyitható: %s", calPath.c_str());

    MeasureConfig cfg;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '"' || line[0] == '#' || line[0] == '*') continue;
        std::istringstream iss(line);
        float f = 0.0f, db = 0.0f;
        if (iss >> f >> db) {
            cfg.micCal.push_back({ f, db });
        }
    }

    CHECK(cfg.micCal.size() == 30, "Kalibrációs pontok száma 30 (31 sorból az idézőjeles fejléc kimaradt; kapott: %zu)", cfg.micCal.size());
    CHECK(std::abs(cfg.micCal.front().freq - 20.0f) < 0.01f && std::abs(cfg.micCal.front().magDb - 0.80f) < 0.01f,
          "Első pont: 20.0 Hz +0.80 dB");
    CHECK(std::abs(cfg.micCal.back().freq - 16255.0f) < 0.1f && std::abs(cfg.micCal.back().magDb - (-1.20f)) < 0.01f,
          "Utolsó pont: 16255.0 Hz -1.20 dB");

    // Ismert mért görbe: 0 dB sík átvitel + egy tesztpont köztes frekvencián logaritmikus interpolációra
    // 25.2 Hz (+0.80 dB) és 31.7 Hz (0.00 dB) mértani közepe: sqrt(25.2 * 31.7) ≈ 28.2638 Hz -> elvárt cal = +0.40 dB -> levonva: -0.40 dB
    const float midFreq = std::sqrt(25.2f * 31.7f);
    std::vector<FreqPoint> measured = {
        { 20.0f, 0.0f },
        { 25.2f, 0.0f },
        { midFreq, 0.0f },
        { 1000.0f, 5.0f },
        { 16255.0f, 0.0f },
        { 20000.0f, 0.0f }
    };

    applyMicCalibration(measured, cfg.micCal);

    CHECK(std::abs(measured[0].magDb - (-0.80f)) < 0.01f, "20 Hz: +0.80 dB levonva -> -0.80 dB (kapott: %.3f)", measured[0].magDb);
    CHECK(std::abs(measured[1].magDb - (-0.80f)) < 0.01f, "25.2 Hz: +0.80 dB levonva -> -0.80 dB (kapott: %.3f)", measured[1].magDb);
    CHECK(std::abs(measured[2].magDb - (-0.40f)) < 0.02f, "Log-interpolált %.1f Hz: +0.40 dB levonva -> -0.40 dB (kapott: %.3f)", midFreq, measured[2].magDb);
    CHECK(std::abs(measured[3].magDb - 5.0f) < 0.01f, "1000 Hz (0.00 dB cal): változatlan 5.00 dB (kapott: %.3f)", measured[3].magDb);
    CHECK(std::abs(measured[4].magDb - 1.20f) < 0.01f, "16255 Hz: -1.20 dB levonva -> +1.20 dB (kapott: %.3f)", measured[4].magDb);
    CHECK(std::abs(measured[5].magDb - 1.20f) < 0.01f, "20000 Hz (utolsó kalibrációs pont tartása): +1.20 dB (kapott: %.3f)", measured[5].magDb);
    std::printf("   -> Motoroldali kalibráció-levonás ellenőrizve (20 Hz: %.2f dB, 16.25 kHz: %+.2f dB)\n",
                measured[0].magDb, measured[4].magDb);
}

// ====================================================================================================================
// K2, 1. lépés: C++ kalibrációolvasó (room/mic_cal_parse.hpp) és kalibrációtár (room/mic_cal_store.hpp)
// ====================================================================================================================
namespace k2cal {

namespace tj = ee_analyzer::json;
namespace fsx = std::filesystem;

static std::string dataPath(const std::string& rel) {
#ifdef AQ_TEST_DATA_DIR
    return std::string(AQ_TEST_DATA_DIR) + "/" + rel;
#else
    return "tests/data/" + rel;
#endif
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    CHECK(f.is_open(), "megnyitható: %s", path.c_str());
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

static tj::Value J(const std::string& s) {
    tj::Value v;
    tj::Parser p(s);
    CHECK(p.parse(v), "érvényes JSON: %.200s", s.c_str());
    return v;
}

static std::string esc(const std::string& s) { return miccal_store_detail::esc(s); }

static std::string field(const std::string& js, const char* key) {
    const tj::Value v = J(js);
    const tj::Value* f = v.get(key);
    return f ? f->stringOr("") : std::string();
}
static double numf(const std::string& js, const char* key, double def = -1.0) {
    const tj::Value v = J(js);
    const tj::Value* f = v.get(key);
    return f ? f->numberOr(def) : def;
}

/** A válasz első üzenete mic_cal_error: a hibakód; különben üres. */
static std::string errOf(const MicCalReplies& r) {
    if (r.toRequester.empty()) return "";
    return field(r.toRequester[0], "type") == "mic_cal_error" ? field(r.toRequester[0], "error") : std::string();
}

static std::string putText(const std::string& name, const std::string& text, const std::string& extra = "") {
    return "{\"type\":\"mic_cal_put\",\"file_name\":\"" + esc(name) + "\",\"text\":\"" + esc(text) + "\"" + extra + "}";
}

/** Egyedi 3 pontos kalibráció: a 20 Hz-es érték n·0,1 dB (n = 0..99). */
static std::string calN(int n, const char* header = "") {
    char b[160];
    std::snprintf(b, sizeof(b), "%s20 %.1f\n1000 0\n20000 -1.2\n", header, n * 0.1);
    return b;
}

static size_t countFiles(const fsx::path& dir, const std::string& suffix) {
    size_t n = 0;
    std::error_code ec;
    for (const auto& e : fsx::directory_iterator(dir, ec))
        if (e.path().filename().string().size() >= suffix.size() &&
            e.path().filename().string().compare(e.path().filename().string().size() - suffix.size(), suffix.size(), suffix) == 0)
            ++n;
    return n;
}

static fsx::path tempDir(const char* tag) {
    static int seq = 0;
    const auto t = std::chrono::steady_clock::now().time_since_epoch().count();
    fsx::path p = fsx::temp_directory_path() / ("aq-micprobe-" + std::string(tag) + "-" + std::to_string(t) + "-" + std::to_string(++seq));
    fsx::remove_all(p);
    return p;
}

static void parseVectors() {
    std::printf("[K2.1a] C++ kalibrációolvasó: a tests/test_import.js kalibrációs eseteivel azonos tesztvektorok\n");
    auto near = [](double a, double b, double tol) { return std::fabs(a - b) <= tol; };

    // 15. 10-mikrofon-kalibracio.txt
    const MicCalParsed c10 = parseMicCalibration(slurp(dataPath("import/10-mikrofon-kalibracio.txt")));
    CHECK(c10.ok && c10.points.size() == 30, "10 Kalibráció: 30 pont (kapott: %zu)", c10.points.size());
    CHECK(c10.hasSensitivity && near(c10.sensitivity, -38.2, 0.01), "10 Kalibráció: Sens Factor -38,2");
    CHECK(near(c10.points[0].db, 0.8, 0.01) && near(c10.points[1].db, 0.8, 0.01), "10 Kalibráció: 20 és 25,2 Hz +0,8 dB");
    CHECK(near(c10.points.back().db, -1.2, 0.01), "10 Kalibráció: utolsó pont -1,2 dB");
    CHECK(near(c10.maxAbsDb, 1.2, 0.01), "10 Kalibráció: max abs korrekció 1,2 dB");

    // 19. hibás és speciális formák
    const MicCalParsed e0 = parseMicCalibration("   \n# komment\n* csillag\n");
    CHECK(!e0.ok && e0.points.empty() && e0.error == "empty", "üres kalibrációs fájl elutasítva (empty; kapott: %s)", e0.error.c_str());
    const MicCalParsed e1 = parseMicCalibration("20 0.5\n1000 0.0\n");
    CHECK(!e1.ok && e1.error == "tooFewPoints", "2 pont: tooFewPoints (kapott: %s)", e1.error.c_str());
    const MicCalParsed e2 = parseMicCalibration("20 0.0\n2000 0.5\n500 -0.2\n");
    CHECK(e2.ok && e2.points.size() == 3 && e2.wasSorted && near(e2.points[1].freq, 500.0, 0.01) && near(e2.points[2].freq, 2000.0, 0.01),
          "nem növekvő frekvencia rendezve elfogadva");
    const MicCalParsed e3 = parseMicCalibration("Ez egy sima szöveges dokumentum\nami nem tartalmaz méréseket.\nSemmi szám.\n");
    CHECK(!e3.ok && e3.points.empty() && e3.error == "unparsable", "szöveges fájl elutasítva (unparsable; kapott: %s)", e3.error.c_str());
    const MicCalParsed e4 = parseMicCalibration("20 0.0\n1000 35.0\n10000 0.0\n");
    CHECK(!e4.ok && e4.error == "outOfGainRange" && e4.errorDetail == "L2: 35 dB", "|dB| > 30: outOfGainRange (%s | %s)", e4.error.c_str(), e4.errorDetail.c_str());
    const MicCalParsed e5 = parseMicCalibration("5 0.0\n1000 0.0\n10000 0.0\n");
    CHECK(!e5.ok && e5.error == "outOfFreqRange" && e5.errorDetail == "L1: 5 Hz", "f < 10 Hz: outOfFreqRange (%s | %s)", e5.error.c_str(), e5.errorDetail.c_str());
    const MicCalParsed e6 = parseMicCalibration("* UMIK-1 90deg\n20.0;+0.80;15.2\n1000,0.00,0.0\n20000\t-1.20\t-10.5\n");
    CHECK(e6.ok && e6.points.size() == 3 && near(e6.points[2].phase, -10.5, 0.01) && e6.calAngle == 90, "pontosvessző/vessző/tab + fázis + 90° a fejlécből");
    const MicCalParsed e7 = parseMicCalibration("20;0,8\n1000;0\n20000;-1,2\n");
    CHECK(e7.ok && near(e7.points[0].db, 0.8, 0.001) && near(e7.points[2].db, -1.2, 0.001), "pontosvessző + tizedesvessző");
    const MicCalParsed e8 = parseMicCalibration("20\t0,8\t5,5\n1000\t0\t0\n20000\t-1,2\t-3\n");
    CHECK(e8.ok && near(e8.points[0].db, 0.8, 0.001) && near(e8.points[0].phase, 5.5, 0.001), "tab + tizedesvessző: +0,8 dB, fázis 5,5");

    // 20. mikrofon-kal/ mintafájlok
    const std::string dir = "import/mikrofon-kal/";
    auto load = [&](const char* name) { return parseMicCalibration(slurp(dataPath(dir + name)), name); };
    const MicCalParsed k01 = load("01-sens-nincs-nulla-90deg.txt");
    CHECK(k01.ok && near(k01.sensitivity, -0.7423, 0.0005) && k01.calAngle == 90, "k01 Sens Factor =-.7423dB és 90°");
    const MicCalParsed k02 = load("02-bom-utf8.cal");
    CHECK(k02.ok && near(k02.sensitivity, -0.7423, 0.0005) && k02.points.size() == 3, "k02 UTF-8 BOM");
    const MicCalParsed k03 = load("03-pontosvesszo-tizedesvesszo.csv");
    CHECK(k03.ok && near(k03.points[0].db, 0.8, 0.001), "k03 pontosvessző + tizedesvessző");
    const MicCalParsed k04 = load("04-tabulator-3oszlop.frd");
    CHECK(k04.ok && k04.points.size() == 4 && near(k04.points[0].phase, 12.5, 0.01), "k04 tabulátor, 3 oszlop");
    const MicCalParsed k05 = load("05-rendezetlen-dupla.txt");
    CHECK(k05.ok && k05.points.size() == 4 && near(k05.points[1].freq, 500.0, 0.01) && near(k05.points[2].freq, 1000.0, 0.01) &&
              near(k05.points[2].db, 0.0, 0.01) && k05.mergedDuplicates == 1,
          "k05 rendezve és összevonva (1000 Hz átlag)");
    const MicCalParsed k06 = load("06-keves-pont.txt");
    CHECK(!k06.ok && k06.error == "tooFewPoints", "k06 tooFewPoints");
    const MicCalParsed k07 = load("07-fejlec-szamokkal-0deg.txt");
    CHECK(k07.ok && near(k07.sensitivity, -0.7423, 0.0005) && k07.calAngle == 0 && k07.points.size() == 4, "k07 számos fejléc, 0°");
    const MicCalParsed k08 = load("08-mikrofon-90deg.cal");
    CHECK(k08.ok && k08.calAngle == 90, "k08 fájlnévből 90°");
    const MicCalParsed k09 = load("09-mikrofon-0deg.cal");
    CHECK(k09.ok && k09.calAngle == 0, "k09 fájlnévből 0°");

    // Szög és SERNO (a JS-hez képest új: SERNO)
    CHECK(detectMicCalAngle("UMIK-1 90deg") == 90 && detectMicCalAngle("mic 0°") == 0 && detectMicCalAngle("mic 90 °x") == -1 &&
              detectMicCalAngle("100deg") == -1 && detectMicCalAngle("a 90°") == 90 && detectMicCalAngle("0deg90deg") == 90 &&
              detectMicCalAngle("") == -1 && detectMicCalAngle("umik_0DEG.txt") == 0 && detectMicCalAngle("90degree") == -1,
          "detectMicCalAngle: 90 elsőbbséget élvez; 100deg és 90degree nem szög");
    const MicCalParsed s1 = parseMicCalibration("\"Sens Factor =-.7423dB, SERNO: 7012345\"\n20 0\n1000 0\n20000 0\n");
    CHECK(s1.ok && s1.serial == "7012345" && s1.hasSensitivity, "SERNO a fejlécből (kapott: '%s')", s1.serial.c_str());
    const MicCalParsed s2 = parseMicCalibration("20 0\n1000 0\n20000 0\n");
    CHECK(s2.ok && s2.serial.empty() && !s2.hasSensitivity && s2.calAngle == -1, "fejléc nélkül nincs SERNO, érzékenység és szög");
    // Végtelen érték és túl hosszú fejléc-előtag
    CHECK(parseMicCalibration("20 1e999\n1000 0\n20000 0\n").error == "unparsable", "nem véges érték: unparsable");
    std::string manyHeaders;
    for (int i = 0; i < 13; ++i) manyHeaders += "fejlec sor\n";
    CHECK(parseMicCalibration(manyHeaders + "20 0\n1000 0\n20000 0\n").error == "unparsable", "12-nél több fejlécsor: unparsable");
}

static void storeBasics() {
    std::printf("[K2.1b] Kalibrációtár: put, dup, névütközés, kötés, átnevezés, törlés, jogosultság, ütközés, újratöltés\n");
    const fsx::path dir = tempDir("a");
    const std::string text1 = slurp(dataPath("import/mikrofon-kal/01-sens-nincs-nulla-90deg.txt"));
    std::string id1;
    {
        MicCalStore st(dir.string());
        CHECK(st.rev() == 0 && st.recordCount() == 0, "új tár üres, rev 0");
        CHECK(field(st.handle("mic_cal_list", J("{}"), false).toRequester[0], "type") == "mic_cal_list", "list: bárki olvashat (nem író kliens is)");

        // jogosulatlan kliens: semmi nem íródik
        MicCalReplies r = st.handle("mic_cal_put", J(putText("01.txt", text1)), false);
        CHECK(errOf(r) == "unauthorized" && r.toAll.empty() && st.rev() == 0 && st.recordCount() == 0 && countFiles(dir, ".json") == 0,
              "put író jog nélkül: unauthorized, nincs fájl, rev nem változik");

        // első mentés
        r = st.handle("mic_cal_put", J(putText("01.txt", text1)), true);
        CHECK(errOf(r).empty() && r.toRequester.size() == 1 && r.toAll.size() == 1, "put: saved a kérőnek, list mindenkinek");
        const std::string saved = r.toRequester[0];
        id1 = field(saved, "id");
        CHECK(field(saved, "type") == "mic_cal_saved" && id1.size() == 64 && numf(saved, "rev") == 1.0 && J(saved).get("dup")->b == false,
              "saved: id 64 hex, rev 1, dup nem (%s)", saved.c_str());
        CHECK(field(r.toAll[0], "type") == "mic_cal_list" && numf(r.toAll[0], "rev") == 1.0, "a szórt lista rev 1");
        CHECK(fsx::exists(dir / (id1 + ".json")) && fsx::exists(dir / (id1 + ".txt")) && fsx::exists(dir / "index.json") &&
                  countFiles(dir, ".tmp") == 0,
              "rekord, eredeti szöveg és index a lemezen, ideiglenes fájl nélkül");
        CHECK(slurp((dir / (id1 + ".txt")).string()) == text1, "az eredeti szöveg bájtra megmarad");
        {
            const tj::Value l = J(r.toAll[0]);
            const tj::Value& it = l.get("items")->arr[0];
            CHECK(it.get("file_name")->str == "01.txt" && it.get("angle")->num == 90.0 && it.get("points_n")->num == 5.0 &&
                      std::fabs(it.get("sensitivity_db")->num - (-0.7423)) < 1e-9 && it.get("serial")->str == "7001234" &&
                      it.get("min_hz")->num == 20.0 && it.get("max_hz")->num == 20000.0 && it.get("added")->num > 1.6e9,
                  "lista-elem: fájlnév, szög 90 (a fejlécből), 5 pont, érzékenység, SERNO, tartomány");
        }

        // azonos tartalom másik névvel és más úton (pontokként): dup, nem változik semmi
        r = st.handle("mic_cal_put", J(putText("masik-nev.cal", text1)), true);
        CHECK(errOf(r).empty() && field(r.toRequester[0], "id") == id1 && J(r.toRequester[0]).get("dup")->b && r.toAll.empty() &&
                  st.rev() == 1 && st.recordCount() == 1,
              "azonos szöveg: dup, rev és tár változatlan");
        const MicCalParsed pp = parseMicCalibration(text1, "01.txt");
        std::string pts = "[";
        for (size_t i = 0; i < pp.points.size(); ++i) {
            char b[160];
            std::snprintf(b, sizeof(b), "%s{\"freq\":%.17g,\"db\":%.17g,\"phase\":%.17g}", i ? "," : "", pp.points[i].freq, pp.points[i].db, pp.points[i].phase);
            pts += b;
        }
        pts += "]";
        r = st.handle("mic_cal_put", J("{\"type\":\"mic_cal_put\",\"file_name\":\"x.json\",\"source\":\"migrated\",\"points\":" + pts + "}"), true);
        CHECK(errOf(r).empty() && field(r.toRequester[0], "id") == id1 && J(r.toRequester[0]).get("dup")->b,
              "ugyanaz pontokként (migrált): ugyanaz az azonosító, dup");

        // azonos név, más tartalom: " (2)", " (3)"; soha nem ír felül
        r = st.handle("mic_cal_put", J(putText("01.txt", calN(5))), true);
        CHECK(errOf(r).empty() && field(r.toRequester[0], "file_name") == "01.txt (2)" && st.recordCount() == 2, "azonos név, más tartalom: \"01.txt (2)\"");
        r = st.handle("mic_cal_put", J(putText("01.txt", calN(6))), true);
        CHECK(field(r.toRequester[0], "file_name") == "01.txt (3)" && st.recordCount() == 3, "harmadik: \"01.txt (3)\"");
        CHECK(slurp((dir / (id1 + ".txt")).string()) == text1 && st.rev() == 3, "az eredeti rekord érintetlen, rev 3");
        const std::string id2 = field(st.handle("mic_cal_put", J(putText("01.txt", calN(5))), true).toRequester[0], "id");

        // get
        r = st.handle("mic_cal_get", J("{\"id\":\"" + id1 + "\"}"), false);
        CHECK(field(r.toRequester[0], "type") == "mic_cal" && J(r.toRequester[0]).get("points")->arr.size() == 5 &&
                  std::fabs(J(r.toRequester[0]).get("points")->arr[0].get("db")->num - (-1.5)) < 1e-6,
              "get: 5 pont, az első -1,5 dB (nem író kliens is olvashat)");
        CHECK(errOf(st.handle("mic_cal_get", J("{\"id\":\"" + std::string(64, 'a') + "\"}"), true)) == "unknown", "get: ismeretlen azonosító");
        CHECK(errOf(st.handle("mic_cal_get", J("{\"id\":\"../../etc/passwd\"}"), true)) == "invalid", "get: érvénytelen azonosító (nem hex)");
        CHECK(errOf(st.handle("mic_cal_get", J("{}"), true)) == "invalid", "get: hiányzó azonosító");

        // kötés + optimista rev
        const uint64_t rev = st.rev();
        r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:alsa_input.usb-umik\",\"cal_id\":\"" + id1 + "\",\"base_rev\":" + std::to_string(rev) + "}"), false);
        CHECK(errOf(r) == "unauthorized" && st.rev() == rev, "bind író jog nélkül: unauthorized");
        r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:alsa_input.usb-umik\",\"cal_id\":\"" + id1 + "\",\"base_rev\":" + std::to_string(rev - 1) + "}"), true);
        CHECK(errOf(r) == "conflict" && r.toRequester.size() == 2 && field(r.toRequester[1], "type") == "mic_cal_list" && st.rev() == rev &&
                  numf(r.toRequester[1], "rev") == static_cast<double>(rev),
              "bind régi rev-vel: conflict + friss lista, a kötés nem jön létre");
        r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:alsa_input.usb-umik\",\"cal_id\":\"" + id1 + "\"}"), true);
        CHECK(errOf(r) == "invalid" && st.rev() == rev, "bind base_rev nélkül: invalid (nincs néma felülírás)");
        r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:alsa_input.usb-umik\",\"cal_id\":\"" + id1 + "\",\"base_rev\":" + std::to_string(rev) + "}"), true);
        CHECK(errOf(r).empty() && r.toAll.size() == 1 && st.rev() == rev + 1, "bind: rev + 1, szórás");
        {
            const tj::Value l = J(r.toAll[0]);
            CHECK(l.get("bindings")->arr.size() == 1 && l.get("bindings")->arr[0].get("cal_id")->str == id1 &&
                      !l.get("bindings")->arr[0].get("inherited"),
                  "a lista a kötést mutatja (inherited mező nélkül: öröklés nincs)");
        }
        r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:alsa_input.usb-umik\",\"cal_id\":\"" + id1 + "\",\"base_rev\":" + std::to_string(rev + 1) + "}"), true);
        CHECK(errOf(r).empty() && r.toAll.empty() && r.toRequester.size() == 1 && st.rev() == rev + 1, "ugyanaz a kötés újra: nincs változás, rev marad");
        CHECK(errOf(st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:x\",\"cal_id\":\"" + std::string(64, 'b') + "\",\"base_rev\":" + std::to_string(rev + 1) + "}"), true)) == "unknown",
              "bind ismeretlen kalibrációra: unknown");
        CHECK(errOf(st.handle("mic_cal_bind", J("{\"mic_key\":\"../x\",\"cal_id\":null,\"base_rev\":" + std::to_string(rev + 1) + "}"), true)) == "invalid",
              "bind érvénytelen mic_key-vel: invalid");

        // put + kötés egyben, ütközéssel (semmi nem íródik)
        const size_t filesBefore = countFiles(dir, ".json");
        r = st.handle("mic_cal_put", J(putText("uj.txt", calN(9), ",\"bind_mic_key\":\"pc:b\",\"base_rev\":1")), true);
        CHECK(errOf(r) == "conflict" && countFiles(dir, ".json") == filesBefore && st.recordCount() == 3, "put + bind régi rev-vel: conflict, nem íródik új rekord");
        r = st.handle("mic_cal_put", J(putText("uj.txt", calN(9), ",\"bind_mic_key\":\"pc:b\"")), true);
        CHECK(errOf(r) == "invalid", "put bind_mic_key base_rev nélkül: invalid");
        r = st.handle("mic_cal_put", J(putText("uj.txt", calN(9), ",\"bind_mic_key\":\"pc:b\",\"base_rev\":" + std::to_string(st.rev()))), true);
        CHECK(errOf(r).empty() && st.recordCount() == 4, "put + bind helyes rev-vel: rekord és kötés egy lépésben");
        CHECK(J(st.handle("mic_cal_list", J("{}"), false).toRequester[0]).get("bindings")->arr.size() == 2, "két kötés");

        // átnevezés
        const uint64_t r2 = st.rev();
        auto ren = [&](const std::string& body, bool w = true) { return st.handle("mic_cal_rename", J(body), w); };
        const std::string rv = ",\"base_rev\":" + std::to_string(r2) + "}";
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"Bal mikrofon\"" + rv, false)) == "unauthorized", "rename író jog nélkül: unauthorized");
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"" + std::string(61, 'x') + "\"" + rv)) == "invalid", "rename: 61 karakter: invalid");
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"" + std::string(60, 'x') + "\"" + rv)).empty() && st.rev() == r2 + 1, "rename: 60 karakter még jó");
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"a\\u0001b\",\"base_rev\":" + std::to_string(r2 + 1) + "}")) == "invalid", "rename: vezérlőkarakter: invalid");
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"   \"" + std::string(",\"base_rev\":") + std::to_string(r2 + 1) + "}")) == "invalid", "rename: csak szóköz: invalid");
        std::string u8name;
        for (int i = 0; i < 60; ++i) u8name += "ű";
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"" + u8name + "\",\"base_rev\":" + std::to_string(r2 + 1) + "}")).empty(), "rename: 60 ékezetes karakter (120 bájt) jó: a karakterek számítanak");
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":null,\"base_rev\":" + std::to_string(r2 + 2) + "}")).empty() &&
                  J(st.handle("mic_cal_list", J("{}"), false).toRequester[0]).get("names")->arr.empty(),
              "rename null: a név törlődik");
        CHECK(errOf(ren("{\"mic_key\":\"pc:b\",\"name\":\"Jobb\",\"base_rev\":1}")) == "conflict", "rename régi rev-vel: conflict");

        // törlés
        const uint64_t r3 = st.rev();
        CHECK(errOf(st.handle("mic_cal_delete", J("{\"id\":\"" + id1 + "\",\"base_rev\":" + std::to_string(r3) + "}"), false)) == "unauthorized" &&
                  fsx::exists(dir / (id1 + ".json")),
              "delete író jog nélkül: unauthorized, a fájl megmarad");
        CHECK(errOf(st.handle("mic_cal_delete", J("{\"id\":\"" + id1 + "\",\"base_rev\":1}"), true)) == "conflict" && fsx::exists(dir / (id1 + ".json")),
              "delete régi rev-vel: conflict, a fájl megmarad");
        CHECK(errOf(st.handle("mic_cal_delete", J("{\"id\":\"" + std::string(64, 'c') + "\",\"base_rev\":" + std::to_string(r3) + "}"), true)) == "unknown", "delete ismeretlen: unknown");
        r = st.handle("mic_cal_delete", J("{\"id\":\"" + id2 + "\",\"base_rev\":" + std::to_string(r3) + "}"), true);
        CHECK(errOf(r).empty() && !fsx::exists(dir / (id2 + ".json")) && !fsx::exists(dir / (id2 + ".txt")) && st.recordCount() == 3 && st.rev() == r3 + 1,
              "delete: a rekordfájlok törlődnek, rev + 1");
        r = st.handle("mic_cal_delete", J("{\"id\":\"" + id1 + "\",\"base_rev\":" + std::to_string(st.rev()) + "}"), true);
        CHECK(errOf(r).empty() && J(r.toAll[0]).get("bindings")->arr.size() == 1, "a törölt rekord kötése is megszűnik (a másik megmarad)");
        CHECK(errOf(st.handle("mic_cal_get", J("{\"id\":\"" + id1 + "\"}"), true)) == "unknown", "törölt rekord: get unknown");
        CHECK(errOf(st.handle("mic_cal_put", J(putText("01.txt", text1)), true)).empty(), "a törölt rekord újra elmenthető");
        // ismeretlen típus
        CHECK(errOf(st.handle("mic_cal_zzz", J("{}"), true)) == "invalid", "ismeretlen mic_cal_* típus: invalid");
    }

    // újratöltés: ugyanaz az állapot
    {
        MicCalStore a(dir.string());
        const uint64_t rev = a.rev();
        const size_t n = a.recordCount();
        const std::string list = a.handle("mic_cal_list", J("{}"), false).toRequester[0];
        MicCalStore b(dir.string());
        CHECK(b.rev() == rev && b.recordCount() == n && b.handle("mic_cal_list", J("{}"), false).toRequester[0] == list && n == 3,
              "újratöltés: ugyanaz a rev, a rekordok és a lista (rev %llu, %zu rekord)", static_cast<unsigned long long>(rev), n);
        MicCalResolved res;
        CHECK(b.load(id1, res) == MicCalStore::Lookup::Found && res.points.size() == 5, "újratöltés után a rekord pontjai olvashatók");
    }
    fsx::remove_all(dir);
}

static void storeLimitsAndBadInputs() {
    std::printf("[K2.1c] Kalibrációtár: túl nagy, túl sok, rossz név, hibás szöveg, vezérlőkarakter\n");
    const fsx::path dir = tempDir("b");
    MicCalStore st(dir.string());

    // túl nagy szöveg (256 KB + 1 bájt), még ha egyébként érvényes lenne
    std::string big = calN(1);
    big.append(kMicCalMaxTextBytes + 1 - big.size(), '\n');
    CHECK(big.size() == kMicCalMaxTextBytes + 1, "a próbaszöveg 256 KB + 1 bájt");
    CHECK(errOf(st.handle("mic_cal_put", J(putText("big.txt", big)), true)) == "too_large" && st.recordCount() == 0 && countFiles(dir, ".json") == 0,
          "256 KB fölötti szöveg: too_large, nincs fájl");
    // pontosan 256 KB még elfogadott
    std::string edge = calN(2);
    edge.append(kMicCalMaxTextBytes - edge.size(), '\n');
    CHECK(edge.size() == kMicCalMaxTextBytes && errOf(st.handle("mic_cal_put", J(putText("edge.txt", edge)), true)).empty(), "pontosan 256 KB még elfogadott");
    // túl sok pont: pontokként (4097) és szövegként (4097 sor)
    std::string manyPts = "[";
    for (size_t i = 0; i < kMicCalMaxPoints + 1; ++i) manyPts += std::string(i ? "," : "") + "{\"freq\":" + std::to_string(10 + i * 5) + ",\"db\":0}";
    manyPts += "]";
    CHECK(errOf(st.handle("mic_cal_put", J("{\"type\":\"mic_cal_put\",\"file_name\":\"p.json\",\"points\":" + manyPts + "}"), true)) == "too_large",
          "4097 pont (points): too_large");
    std::string manyLines;
    for (size_t i = 0; i < kMicCalMaxPoints + 1; ++i) manyLines += std::to_string(10 + i * 5) + " 0\n";
    CHECK(errOf(st.handle("mic_cal_put", J(putText("l.txt", manyLines)), true)) == "too_large", "4097 pont (szöveg): too_large");
    std::string okLines;
    for (size_t i = 0; i < kMicCalMaxPoints; ++i) okLines += std::to_string(10 + i * 5) + " 0\n";
    CHECK(errOf(st.handle("mic_cal_put", J(putText("l.txt", okLines)), true)).empty(), "pontosan 4096 pont még elfogadott");

    // hibás szöveg és hibás pontok
    const char* bad[] = { "Ez nem kalibráció\nSemmi szám.\n", "20 0\n1000 0\n", "5 0\n1000 0\n10000 0\n", "20 0\n1000 99\n10000 0\n", "" };
    for (const char* t : bad) {
        const MicCalReplies r = st.handle("mic_cal_put", J(putText("bad.txt", t)), true);
        CHECK(errOf(r) == "invalid" && !field(r.toRequester[0], "detail").empty(), "hibás szöveg elutasítva (invalid + ok): '%.20s'", t);
    }
    CHECK(errOf(st.handle("mic_cal_put", J("{\"type\":\"mic_cal_put\",\"file_name\":\"p.json\",\"points\":[{\"freq\":20,\"db\":0},{\"freq\":1000,\"db\":0}]}"), true)) == "invalid",
          "két pont: invalid");
    CHECK(errOf(st.handle("mic_cal_put", J("{\"type\":\"mic_cal_put\",\"file_name\":\"p.json\",\"points\":[1,2,3]}"), true)) == "invalid", "pontok nem objektumok: invalid");
    CHECK(errOf(st.handle("mic_cal_put", J("{\"type\":\"mic_cal_put\",\"file_name\":\"p.json\"}"), true)) == "invalid", "sem text, sem points: invalid");
    CHECK(errOf(st.handle("mic_cal_put", J("{\"type\":\"mic_cal_put\",\"file_name\":\"p.json\",\"text\":\"" + esc(calN(3)) + "\",\"points\":[]}"), true)) == "invalid",
          "text és points együtt: invalid");
    CHECK(errOf(st.handle("mic_cal_put", J(putText("a.txt", calN(3), ",\"angle\":45")), true)) == "invalid", "angle 45: invalid");
    {
        const MicCalReplies r = st.handle("mic_cal_put", J(putText("angle.txt", calN(11), ",\"angle\":0")), true);
        CHECK(errOf(r).empty() && numf(st.handle("mic_cal_list", J("{}"), false).toRequester[0], "rev") > 0, "angle 0 elfogadott");
        const tj::Value l = J(st.handle("mic_cal_list", J("{}"), false).toRequester[0]);
        CHECK(l.get("items")->arr.back().get("angle")->num == 0.0, "a megadott szög felülírja a nem létezőt");
    }

    // rossz fájlnevek: "..", elválasztó, vezérlőkarakter, üres, túl hosszú, érvénytelen UTF-8
    const size_t recs = st.recordCount();
    const std::string badNames[] = { "..", "../x.txt", "a..b.txt", "a/b.txt", "a\\b.txt", "/etc/passwd", "C:\\x.txt", std::string("a\0b.txt", 7),
                                     "a\nb.txt", "a\tb.txt", "a\x7f" "b", "", std::string(201, 'x'), "\xff\xfe.txt" };
    for (const std::string& n : badNames) {
        // a JSON-ba a vezérlőkaraktert escape-eltetjük; az érvénytelen UTF-8-at a mini_json bájtra hagyja
        const MicCalReplies r = st.handle("mic_cal_put", J(putText(n, calN(40))), true);
        CHECK(errOf(r) == "invalid" && field(r.toRequester[0], "detail") == "file_name", "rossz fájlnév elutasítva: '%.12s' (%zu bájt)", n.c_str(), n.size());
    }
    CHECK(st.recordCount() == recs && countFiles(dir, ".json") == recs + 1, "rossz fájlnévnél nem jön létre rekord (a lemezen csak a rekordok és az index)");
    // jó, ékezetes név megy
    CHECK(errOf(st.handle("mic_cal_put", J(putText("Mérőmikrofon árnyék.txt", calN(41))), true)).empty(), "ékezetes fájlnév elfogadott");
    // ".." a mic_key-ben sem
    CHECK(errOf(st.handle("mic_cal_rename", J("{\"mic_key\":\"pc:../../x\\u0000\",\"name\":\"n\",\"base_rev\":" + std::to_string(st.rev()) + "}"), true)) == "invalid",
          "mic_key vezérlőkarakterrel: invalid");
    CHECK(errOf(st.handle("mic_cal_rename", J("{\"mic_key\":\"valami\",\"name\":\"n\",\"base_rev\":" + std::to_string(st.rev()) + "}"), true)) == "invalid",
          "mic_key ismeretlen előtaggal: invalid");

    // túl sok rekord: 64-ig megy, a 65. nem
    for (int n = 100; n < 290 && st.recordCount() < kMicCalMaxRecords; ++n)   // egyedi tartalmak: 20 Hz-en n·0,1 dB
        CHECK(errOf(st.handle("mic_cal_put", J(putText("r" + std::to_string(n) + ".txt", calN(n))), true)).empty(), "feltöltés (%d)", n);
    const uint64_t revFull = st.rev();
    const size_t filesFull = countFiles(dir, ".json");
    CHECK(st.recordCount() == kMicCalMaxRecords, "a tár megtelt: %zu rekord", st.recordCount());
    const MicCalReplies over = st.handle("mic_cal_put", J(putText("tul.txt", calN(299))), true);
    CHECK(errOf(over) == "too_many" && st.rev() == revFull && st.recordCount() == kMicCalMaxRecords && countFiles(dir, ".json") == filesFull,
          "a 65. rekord: too_many, semmi nem íródik");
    // a már meglévő tartalom dup-ja a teli tárban is megy
    CHECK(errOf(st.handle("mic_cal_put", J(putText("edge2.txt", edge)), true)).empty() && st.rev() == revFull, "teli tárban a dup még megy");
    fsx::remove_all(dir);
}

static void storeAtomicAndCorruption() {
    std::printf("[K2.1d] Kalibrációtár: atomi írás (megszakadt átnevezés), sérült index\n");
    const fsx::path dir = tempDir("c");
    MicCalStore st(dir.string());
    CHECK(errOf(st.handle("mic_cal_put", J(putText("a.txt", calN(1))), true)).empty(), "első rekord");
    const std::string idxBefore = slurp((dir / "index.json").string());
    const uint64_t revBefore = st.rev();
    const size_t jsonBefore = countFiles(dir, ".json");
    const size_t txtBefore = countFiles(dir, ".txt");

    // az index átnevezése megszakad: io hiba, a régi index bájtra marad, nincs árva rekord és ideiglenes fájl, a memória visszaáll
    st.renameFault = [](const fsx::path& t) { return t.filename() == "index.json"; };
    MicCalReplies r = st.handle("mic_cal_put", J(putText("b.txt", calN(2))), true);
    CHECK(errOf(r) == "io" && r.toAll.empty(), "megszakadt index-átnevezés: io hiba, nincs szórás");
    CHECK(slurp((dir / "index.json").string()) == idxBefore, "a régi index.json bájtra változatlan");
    CHECK(st.rev() == revBefore && st.recordCount() == 1 && countFiles(dir, ".json") == jsonBefore && countFiles(dir, ".txt") == txtBefore &&
              countFiles(dir, ".tmp") == 0,
          "memóriában visszaállt az állapot; nincs árva rekordfájl és ideiglenes fájl");
    r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:z\",\"cal_id\":null,\"base_rev\":" + std::to_string(revBefore) + "}"), true);
    CHECK(errOf(r).empty() && st.rev() == revBefore, "kötés null-ra nem létező kötésnél: nincs változás, nincs írás (a hiba nem érinti)");
    r = st.handle("mic_cal_bind", J("{\"mic_key\":\"pc:z\",\"cal_id\":\"" + J(st.handle("mic_cal_list", J("{}"), false).toRequester[0]).get("items")->arr[0].get("id")->str +
                                    "\",\"base_rev\":" + std::to_string(revBefore) + "}"), true);
    CHECK(errOf(r) == "io" && st.rev() == revBefore && slurp((dir / "index.json").string()) == idxBefore && countFiles(dir, ".tmp") == 0,
          "bind megszakadt írással: io hiba, rev és index változatlan");
    r = st.handle("mic_cal_delete", J("{\"id\":\"" + J(st.handle("mic_cal_list", J("{}"), false).toRequester[0]).get("items")->arr[0].get("id")->str +
                                      "\",\"base_rev\":" + std::to_string(revBefore) + "}"), true);
    CHECK(errOf(r) == "io" && st.recordCount() == 1 && countFiles(dir, ".json") == jsonBefore, "delete megszakadt indexírással: io hiba, a rekordfájl megmarad");

    // a rekordfájl írása hibázik: io, semmi nem marad
    st.renameFault = [](const fsx::path& t) { return t.filename() != "index.json"; };
    r = st.handle("mic_cal_put", J(putText("c.txt", calN(3))), true);
    CHECK(errOf(r) == "io" && st.recordCount() == 1 && countFiles(dir, ".json") == jsonBefore && countFiles(dir, ".tmp") == 0 &&
              slurp((dir / "index.json").string()) == idxBefore,
          "megszakadt rekordírás: io hiba, nincs maradék");
    // a hiba elmúltával ugyanaz a mentés sikerül, az állapot következetes
    st.renameFault = nullptr;
    r = st.handle("mic_cal_put", J(putText("b.txt", calN(2))), true);
    CHECK(errOf(r).empty() && st.rev() == revBefore + 1 && st.recordCount() == 2, "a hiba után ugyanaz a put sikerül");

    // ideiglenes maradék és sérült index: a tár nem esik szét, és az adat nem vész el némán
    const size_t recs = st.recordCount();
    {
        std::ofstream(dir / "index.json.tmp", std::ios::binary) << "{ fél";
        MicCalStore again(dir.string());
        CHECK(again.recordCount() == recs, "az árva index.json.tmp nem zavar");
    }
    {
        std::ofstream(dir / "index.json", std::ios::binary | std::ios::trunc) << "{ ez nem json";
        MicCalStore broken(dir.string());
        CHECK(broken.recordCount() == 0 && broken.rev() == 0 && fsx::exists(dir / "index.json.bad") && !fsx::exists(dir / "index.json") &&
                  countFiles(dir, ".json") == recs,
              "sérült index: üres tár, a sérült fájl index.json.bad néven megmarad, a rekordfájlok nem törlődnek");
        CHECK(errOf(broken.handle("mic_cal_put", J(putText("d.txt", calN(4))), true)).empty() && broken.recordCount() == 1, "a tár a sérülés után is használható");
    }
    fsx::remove_all(dir);
}

static void storeResolveAndMeasureConfig() {
    std::printf("[K2.1e] Kalibrációtár: feloldás (csak saját kötés, öröklés nincs) és a start_measurement kalibrációja (cal_points elsőbb)\n");
    const fsx::path dir = tempDir("d");
    MicCalStore st(dir.string());
    const std::string text90 = slurp(dataPath("import/mikrofon-kal/08-mikrofon-90deg.cal"));
    const std::string idA = field(st.handle("mic_cal_put", J(putText("umik1_90deg.cal", text90)), true).toRequester[0], "id");
    const std::string idB = field(st.handle("mic_cal_put", J(putText("masik_0deg.txt", calN(7))), true).toRequester[0], "id");
    CHECK(idA.size() == 64 && idB.size() == 64 && idA != idB, "két rekord");
    auto bind = [&](const std::string& key, const std::string& id) {
        const MicCalReplies r = st.handle("mic_cal_bind", J("{\"mic_key\":\"" + key + "\",\"cal_id\":\"" + id + "\",\"base_rev\":" + std::to_string(st.rev()) + "}"), true);
        CHECK(errOf(r).empty(), "bind %s", key.c_str());
    };
    // Terméknév szerinti kulcs és öröklés nincs (a tulajdonos döntése, 2026-12-20): csak a saját, közvetlen kötés számít
    CHECK(errOf(st.handle("mic_cal_bind", J("{\"mic_key\":\"product:umik-1\",\"cal_id\":\"" + idA + "\",\"base_rev\":" + std::to_string(st.rev()) + "}"), true)) == "invalid",
          "product: kulcsra nem lehet kötni (invalid)");
    MicCalResolved res;
    CHECK(st.resolve("pc:ismeretlen", res) == MicCalStore::Lookup::None, "kötés nélküli mikrofon: None");
    bind("phone:dev1:usb:umik-1", idA);
    CHECK(st.resolve("phone:dev1:usb:umik-1", res) == MicCalStore::Lookup::Found && res.id == idA && res.angle == 90 &&
              res.fileName == "umik1_90deg.cal" && res.points.size() == 3,
          "telefonos USB-mikrofon: a saját kötése, a szög 90");
    CHECK(st.resolve("phone:dev2:usb:umik-1", res) == MicCalStore::Lookup::None,
          "másik telefon ugyanazzal a terméknévvel: nincs kalibráció (nincs öröklés)");
    CHECK(st.resolve("pc:alsa_input.usb-umik", res) == MicCalStore::Lookup::None, "PC-bemenet ugyanazzal a mikrofonnal: nincs kalibráció");
    {   // a mic_keys kérésmezőt a tár figyelmen kívül hagyja: a lista csak a saját kötéseket adja, inherited mező nélkül
        const MicCalReplies r = st.handle("mic_cal_list",
            J("{\"mic_keys\":[{\"mic_key\":\"phone:dev2:usb:umik-1\",\"product_key\":\"product:umik-1\"},{\"mic_key\":\"phone:dev1:usb:umik-1\"}]}"), false);
        const tj::Value l = J(r.toRequester[0]);
        CHECK(l.get("bindings")->arr.size() == 1 && l.get("bindings")->arr[0].get("mic_key")->str == "phone:dev1:usb:umik-1" &&
                  !l.get("bindings")->arr[0].get("inherited"),
              "mic_keys-szel is csak a saját kötés, inherited nélkül");
        CHECK(r.toRequester[0] == st.handle("mic_cal_list", J("{}"), false).toRequester[0], "a mic_keys nem változtat a listán");
    }
    {   // egy régi (K2/1-es) index product: kötése betöltéskor kimarad, a tár működik
        const fsx::path d2 = tempDir("e");
        std::string idx;
        {
            MicCalStore s2(d2.string());
            const std::string id = field(s2.handle("mic_cal_put", J(putText("x.txt", calN(5))), true).toRequester[0], "id");
            CHECK(errOf(s2.handle("mic_cal_bind", J("{\"mic_key\":\"pc:q\",\"cal_id\":\"" + id + "\",\"base_rev\":" + std::to_string(s2.rev()) + "}"), true)).empty(), "pc:q kötés");
            idx = slurp((d2 / "index.json").string());
            const size_t p = idx.find("\"pc:q\"");
            CHECK(p != std::string::npos, "a kötés az indexben");
            idx.replace(p, 6, "\"product:q\"");
        }
        std::ofstream((d2 / "index.json").string(), std::ios::binary | std::ios::trunc) << idx;
        MicCalStore s3(d2.string());
        CHECK(s3.recordCount() == 1 && J(s3.handle("mic_cal_list", J("{}"), false).toRequester[0]).get("bindings")->arr.empty(),
              "régi product: kötés betöltéskor kimarad, a rekord megmarad");
        fsx::remove_all(d2);
    }
    bind("pc:alsa_input.usb-umik", idA);
    const std::vector<FreqPoint> prefilled = { { 100.0f, 1.0f }, { 200.0f, 2.0f }, { 300.0f, 3.0f }, { 400.0f, 4.0f } };
    std::string err;

    // 1. cal_points elsőbb: a híd már feldolgozta (itt a micCal marad), a kötés és a cal_id nem számít
    {
        MeasureConfig cfg;
        cfg.micCal = prefilled;
        CHECK(st.applyToMeasureConfig(J("{\"cal_points\":[],\"cal_id\":\"" + idB + "\"}"), "alsa_input.usb-umik", cfg, err) &&
                  cfg.micCal.size() == prefilled.size() && cfg.calId.empty() && cfg.calFile.empty() && cfg.calAngle == -1,
              "cal_points mellett a cal_id és a kötés nem érvényesül, a micCal marad");
    }
    // 2. cal_id elsőbb a kötésnél
    {
        MeasureConfig cfg;
        CHECK(st.applyToMeasureConfig(J("{\"cal_id\":\"" + idB + "\"}"), "alsa_input.usb-umik", cfg, err) && cfg.calId == idB &&
                  cfg.calFile == "masik_0deg.txt" && cfg.calAngle == 0 && cfg.micCal.size() == 3,
              "cal_id a kötés előtt (%s)", err.c_str());
    }
    // 3. kötés a bemenet szerint
    {
        MeasureConfig cfg;
        CHECK(st.applyToMeasureConfig(J("{}"), "alsa_input.usb-umik", cfg, err) && cfg.calId == idA && cfg.calAngle == 90 && cfg.micCal.size() == 3 &&
                  std::fabs(cfg.micCal[0].magDb - (-1.0f)) < 0.01f && std::fabs(cfg.micCal[2].magDb - 1.2f) < 0.01f,
              "kötés az input_device szerint (pc:<id>)");
        MeasureConfig none;
        CHECK(st.applyToMeasureConfig(J("{}"), "mas-bemenet", none, err) && none.calId.empty() && none.micCal.empty(), "kötés nélküli bemenet: nincs kalibráció");
        MeasureConfig deflt;
        CHECK(st.applyToMeasureConfig(J("{}"), "", deflt, err) && deflt.calId.empty() && deflt.micCal.empty(), "alapértelmezett bemenet (üres id): nincs kalibráció");
    }
    // 4. cal_id: null kifejezetten nincs kalibráció (a kötés sem érvényesül)
    {
        MeasureConfig cfg;
        CHECK(st.applyToMeasureConfig(J("{\"cal_id\":null}"), "alsa_input.usb-umik", cfg, err) && cfg.calId.empty() && cfg.micCal.empty(), "cal_id: null: nincs kalibráció");
    }
    // 5. ismeretlen vagy hibás cal_id: hiba, nem mérünk csendben kalibráció nélkül
    {
        MeasureConfig cfg;
        err.clear();
        CHECK(!st.applyToMeasureConfig(J("{\"cal_id\":\"" + std::string(64, 'd') + "\"}"), "", cfg, err) && !err.empty(), "ismeretlen cal_id: hiba");
        CHECK(!st.applyToMeasureConfig(J("{\"cal_id\":\"../../x\"}"), "", cfg, err), "érvénytelen cal_id: hiba");
        CHECK(!st.applyToMeasureConfig(J("{\"cal_id\":5}"), "", cfg, err), "nem szöveg cal_id: hiba");
    }
    // 6. a kötött rekord fájlja eltűnt: hiba (nem néma kalibráció nélküli mérés)
    {
        fsx::remove(dir / (idA + ".json"));
        MeasureConfig cfg;
        err.clear();
        CHECK(!st.applyToMeasureConfig(J("{}"), "alsa_input.usb-umik", cfg, err) && !err.empty() && cfg.micCal.empty(), "eltűnt rekordfájl: hiba, nincs kalibráció nélküli mérés");
    }
    fsx::remove_all(dir);
}

}  // namespace k2cal

/** A simított görbe értéke a legközelebbi ponton. */
static float respAt(const std::vector<FreqPoint>& r, float f) {
    float best = 1e9f, v = 0.0f;
    for (const auto& p : r) {
        const float d = std::fabs(std::log(p.freq / f));
        if (d < best) { best = d; v = p.magDb; }
    }
    return v;
}

static void testProcessMeasurementEndToEnd() {
    std::printf("[5] Teljes feldolgozás (processMeasurement): sweep -> szintetikus szoba -> görbe és javaslat\n");
    const uint32_t sr = 48000;
    MeasureConfig cfg;
    cfg.levelDb = -20.0f;
    cfg.durationSec = 3.0f;
    cfg.smoothingFraction = 12;
    cfg.targetType = "flat";
    const float amp = std::pow(10.0f, cfg.levelDb / 20.0f);
    auto sweep = generateLogSweep(cfg.startFreq, cfg.endFreq, cfg.durationSec, sr, amp);
    // a felvétel elején 0,6 s csend (mint a valódi mérésnél), utána a szoba válasza
    std::vector<float> lead(static_cast<size_t>(0.6 * sr), 0.0f);
    std::vector<float> in = lead;
    in.insert(in.end(), sweep.begin(), sweep.end());
    SyntheticRoom room;              // 45 Hz +6 dB, 120 Hz −5 dB, 8 kHz-től −3 dB polc, 15 ms
    room.noiseLevel = 0.0002f;
    auto rec = room.simulateResponse(in, sr);
    cfg.noiseRms = 0.0002f / std::sqrt(3.0f);

    const auto t0 = std::chrono::steady_clock::now();
    MeasurementManager mgr;
    MeasureResult r = mgr.processMeasurement(cfg, sr, rec);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.success, "a feldolgozás sikeres (%s: %s)", r.errorCode.c_str(), r.errorMessage.c_str());
    std::printf("   -> feldolgozási idő: %.2f s; SNR: %.1f dB; érkezés: %.2f ms\n", secs, r.snrDb, r.measuredDelayMs);
    CHECK(secs < 5.0, "a feldolgozás gyors (FFT): %.2f s", secs);
    CHECK(std::fabs(r.measuredDelayMs - 615.0f) < 0.1f, "érkezés 600 + 15 ms (mért: %.3f ms)", r.measuredDelayMs);
    CHECK(r.snrDb > 40.0f, "jel-zaj viszony > 40 dB (%.1f)", r.snrDb);
    const float v45 = respAt(r.smoothedResponse, 45.0f), v120 = respAt(r.smoothedResponse, 120.0f);
    const float v1k = respAt(r.smoothedResponse, 1000.0f), v12k = respAt(r.smoothedResponse, 12000.0f);
    const float v500 = respAt(r.smoothedResponse, 500.0f);
    std::printf("   -> görbe: 45 Hz %+.2f, 120 Hz %+.2f, 500 Hz %+.2f, 1 kHz %+.2f, 12 kHz %+.2f dB\n", v45, v120, v500, v1k, v12k);
    CHECK(std::fabs(v1k) < 0.5f && std::fabs(v500) < 0.5f, "a középtartomány sík (1 kHz %+.2f, 500 Hz %+.2f dB)", v1k, v500);
    CHECK(v45 > 4.0f && v45 < 7.0f, "45 Hz-es módus látszik: %+.2f dB (szoba: +6, simítva)", v45);
    CHECK(v120 < -3.0f && v120 > -6.0f, "120 Hz-es kioltás látszik: %+.2f dB (szoba: −5, simítva)", v120);
    CHECK(v12k < -2.3f && v12k > -3.7f, "8 kHz-es polc: 12 kHz-en %+.2f dB (szoba: −3)", v12k);
    bool cut45 = false;
    for (const auto& b : r.correctionBands) if (std::fabs(b.freq - 45.0f) < 10.0f && b.gainDb < -3.0f) cut45 = true;
    CHECK(cut45, "a javaslat a 45 Hz-es módust vágja");
    CHECK(r.humanSummaryHu.find("Javaslat") != std::string::npos, "az összefoglaló javaslatként fogalmaz");
    CHECK(r.humanSummaryHu.find("„Korrekció alkalmazása” gombbal") != std::string::npos &&
              r.humanSummaryEn.find("“Apply Correction” button") != std::string::npos,
          "az összefoglaló a felület valódi gombjára hivatkozik (room.applyBtn)");
    CHECK(r.humanSummaryHu.find("ms") == std::string::npos, "az összefoglaló nem állít késleltetés-korrekciót");

    // Fordított polaritás és zajos szoba
    SyntheticRoom inv = room;
    inv.invertPolarity = true;
    MeasureResult ri = mgr.processMeasurement(cfg, sr, inv.simulateResponse(in, sr));
    CHECK(ri.success && ri.invertedPolarity, "fordított polaritás felismerve");
    SyntheticRoom noisy = room;
    noisy.noiseLevel = 0.2f;
    MeasureConfig cn = cfg;
    cn.noiseRms = 0.2f / std::sqrt(3.0f);
    MeasureResult rn = mgr.processMeasurement(cn, sr, noisy.simulateResponse(in, sr));
    CHECK(!rn.success && rn.errorCode == "NOISY_ROOM", "zajos szoba: érthető hiba (%s)", rn.errorCode.c_str());
}

// ---- A mérésvezénylő (MeasurementSession) álmikrofonnal és állejátszóval ----

struct FakeWorld {
    std::mutex mu;
    std::chrono::steady_clock::time_point t0;
    bool recording = false;
    double playAtFrames = -1.0;
    std::vector<float> playedL, playedR;
    SyntheticRoom roomL, roomR;
    float gainL = 1.0f, gainR = 1.0f;            // csatornánkénti szélessávú szintskálázás (pl. +2 dB eltérés)
    int bypassOn = 0, bypassOff = 0;
    bool lastBypass = false;
    std::vector<std::string> posts;
    bool failMic = false;
    // U1: a lánc mérési módja és egy hamis lánc. A „beállított” korrekció (chainEq, chainPreampDb) Off és Verify
    // módban szól, Full módban nem; a hangszínező modul (chainTonal) csak Off módban (mérésen kívül).
    MeasureBypass lastMode = MeasureBypass::Off;
    std::vector<MeasureBypass> modes;
    std::vector<AutoEqBand> chainEq;
    float chainPreampDb = 0.0f;
    std::vector<AutoEqBand> chainTonal;
    bool failPlay = false;

    // Valósághű álmikrofon hibamódok (kapcsolhatók)
    bool startClick = false;                     // 0 dBFS-es tüske az első 50 ms-ban
    float dcOffset = 0.0f;                       // egyenfeszültség-eltolás
    float usbLatencyMs = 10.0f;                  // USB-késés (alap: 10 ms)
    double clockDriftPpm = 0.0;                  // órajel-eltérés ppm-ben (pl. +100)
    bool enableAgc = false;                      // automatikus erősítés (0,5 s időállandó)
    float noiseGateThresh = 0.0f;                // zajkapu küszöb (0 = ki)
    // K10: a szintmérő (takePeak) szobazaja és a tesztjel ennyire ér el a mikrofonig (0: el sem jut)
    float micNoisePeak = 0.0f;                   // csúcs; a lejátszás előtti csendben is szól
    float micHearGain = 1.0f;
    std::vector<AutoEqBand> micResponse;         // a mikrofon saját frekvenciamenete
    // K1: a kimenet megnyitásának hatásai (a lejátszás kezdetétől, usbLatencyMs késéssel)
    float playPop = 0.0f;                        // "pattanás": ekkora csúcsú, 2 ms időállandóval lecsengő lökés
    float outputHiss = 0.0f;                     // a működő kimenet / erősítő zaja (egyenletes, ± ennyi)
    float stationaryNoise = 0.0f;                // a szoba állandó zaja a felvétel elejétől (egyenletes, ± ennyi)
    // S3 L3: hálózati brumm a felvétel elejétől (alap + 2. harmonikus fele akkora), és a felvevő RAW-állapota
    double humAmp = 0.0, humHz = 50.0;
    double humOdd = 0.0, humJumpSec = 0.0, humJumpGain = 1.0;   // K23: a 3–9. páratlan harmonikusok; ugrás ennyi mp-nél
    MicRawInfo raw;
    // K22: a lejátszás indulásának hibái
    float softStartMs = 0.0f;                    // a kimenet a hang első ennyi ms-át elnyeli, utána 50 ms alatt felfut
    size_t muteFrames = 0;                       // a fájl első ennyi mintája nem hallatszik (kihallhatatlan bemelegítés)
    float jumpMs = 0.0f;                         // a fájl jumpAt. mintájánál ennyi kiesés (ami utána jön, ennyivel később szól)
    size_t jumpAt = 96000;
    // K29: a csippanások próbái
    std::vector<std::pair<size_t, size_t>> silenced;        // a fájl e [kezdet, vég) szakaszai nem hallatszanak
    std::function<void(std::vector<float>&)> speaker;       // a hangszóró saját sávja (pl. mélysugárzó)
    double micPpm = 0.0;                         // a mikrofon órája ennyivel gyorsabb (libsoxr-rel, pontos sávszélig)
    bool noiseFromPlay = false;                  // az alapzaj a hang érkezésétől számolt: két mérésben mintára azonos
    size_t recTotal = 0;                         // a felvétel hossza a lejátszás kérésétől (0: a valós idő szerint)
    bool playAtRequest = false;                  // a lejátszás pontosan a kéréskor feljegyzett mintánál indul (nem a gép órája szerint)
    std::atomic<size_t> framesRead{ 0 };         // a mérés által legutóbb olvasott mintaszám
    double micStallSec = 0.0;                    // a felvétel ennyi másodpercnél elakad (0: nem)
    bool noSnapshot = false;                     // a felvevő nem olvasható felvétel közben
    size_t lastRecFrames = 0;                    // a legutóbbi felvétel hossza
};

static bool readStereoFloatWav(const std::string& path, std::vector<float>& L, std::vector<float>& R) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 44) return false;
    const float* d = reinterpret_cast<const float*>(b.data() + 44);
    const size_t n = (b.size() - 44) / 8;
    L.resize(n); R.resize(n);
    for (size_t i = 0; i < n; ++i) { L[i] = d[2 * i]; R[i] = d[2 * i + 1]; }
    return true;
}

class FakeMic : public MicCapture {
public:
    explicit FakeMic(FakeWorld& w) : w_(w) {}
    std::vector<InputDevice> listInputs(bool) override { return { { "mic1", "Teszt mikrofon", true, false } }; }
    bool start(const std::string&, uint32_t, double, std::string& error) override {
        if (w_.failMic) { error = "permission"; return false; }
        std::lock_guard<std::mutex> lk(w_.mu);
        w_.t0 = std::chrono::steady_clock::now();
        w_.recording = true;
        w_.playAtFrames = -1.0;
        return true;
    }
    std::vector<float> stop() override {
        std::lock_guard<std::mutex> lk(w_.mu);
        w_.recording = false;
        const size_t n = w_.recTotal > 0 && w_.playAtFrames >= 0.0 ? static_cast<size_t>(w_.playAtFrames) + w_.recTotal : framesNow();
        w_.lastRecFrames = n;
        return render(n);
    }
    /** K22: az eddigi felvétel egy része, felvétel közben (ugyanazokkal a mintákkal, mint a végén). */
    std::vector<float> snapshot(size_t from, size_t count) const override {
        std::lock_guard<std::mutex> lk(w_.mu);
        const size_t n = framesNow();
        if (w_.noSnapshot || from >= n) return {};
        const auto all = render(std::min(n, from + count));
        return std::vector<float>(all.begin() + static_cast<std::ptrdiff_t>(from), all.end());
    }
    /** A felvétel első n mintája. */
    std::vector<float> render(size_t n) const {
        std::vector<float> out(n, 0.0f);
        if (w_.playAtFrames >= 0.0) {
            // a szoba válasza a lejátszás kezdetétől, usbLatencyMs rendszerkéséssel; bal + jobb összeadódik
            auto heard = [&](std::vector<float> x) {
                std::fill_n(x.begin(), std::min(x.size(), w_.muteFrames), 0.0f);
                const size_t eat = static_cast<size_t>(w_.softStartMs * 48.0f);
                for (size_t i = 0; eat > 0 && i < std::min(x.size(), eat + 2400); ++i)
                    x[i] *= i < eat ? 0.0f : static_cast<float>(i - eat) / 2400.0f;
                for (const auto& [a, b] : w_.silenced)
                    for (size_t i = a; i < std::min(b, x.size()); ++i) x[i] = 0.0f;
                if (w_.speaker) w_.speaker(x);
                if (w_.jumpMs > 0.0f && x.size() > w_.jumpAt)
                    x.insert(x.begin() + static_cast<std::ptrdiff_t>(w_.jumpAt), static_cast<size_t>(w_.jumpMs * 48.0f), 0.0f);
                return x;
            };
            auto yl = w_.roomL.simulateResponse(heard(w_.playedL), 48000);
            auto yr = w_.roomR.simulateResponse(heard(w_.playedR), 48000);
            const size_t lat = static_cast<size_t>(std::round(w_.usbLatencyMs * 48.0));
            const size_t off = static_cast<size_t>(w_.playAtFrames) + lat;
            for (size_t i = 0; i + off < n && i < yl.size(); ++i) out[i + off] += w_.gainL * yl[i] + (i < yr.size() ? w_.gainR * yr[i] : 0.0f);
            // K1: a kimenet megnyitásakor pattanás, utána a működő kimenet zaja
            for (size_t i = 0; w_.playPop != 0.0f && i < 960 && i + off < n; ++i)
                out[i + off] += w_.playPop * std::exp(-static_cast<float>(i) / 96.0f);
            uint32_t hs = 4242;
            for (size_t i = off; w_.outputHiss != 0.0f && i < n; ++i) {
                hs = hs * 1664525u + 1013904223u;
                out[i] += (static_cast<float>(hs >> 8) / 8388608.0f - 1.0f) * w_.outputHiss;
            }
        }
        if (w_.stationaryNoise != 0.0f) {
            uint32_t ss = 5151;
            for (auto& v : out) {
                ss = ss * 1664525u + 1013904223u;
                v += (static_cast<float>(ss >> 8) / 8388608.0f - 1.0f) * w_.stationaryNoise;
            }
        }
        for (size_t i = 0; w_.humAmp != 0.0 && i < out.size(); ++i) {
            const double ph = 2.0 * M_PI * w_.humHz * static_cast<double>(i) / 48000.0 + 0.4;
            double v = std::cos(ph) + 0.5 * std::cos(2.0 * ph + 1.1);
            for (int k = 3; w_.humOdd != 0.0 && k <= 9; k += 2) v += w_.humOdd * std::cos(k * ph + 0.3 * k);
            if (w_.humJumpSec > 0.0 && static_cast<double>(i) >= w_.humJumpSec * 48000.0) v *= w_.humJumpGain;
            out[i] += static_cast<float>(w_.humAmp * v);
        }
        // Ismert mikrofon-frekvenciamenet (ha meg van adva)
        if (!w_.micResponse.empty()) {
            SyntheticRoom micFilt;
            micFilt.delayMs = 0.0f;
            micFilt.noiseLevel = 0.0f;
            micFilt.acousticFilters = w_.micResponse;
            auto filtered = micFilt.simulateResponse(out, 48000);
            if (filtered.size() >= n) out.assign(filtered.begin(), filtered.begin() + static_cast<std::ptrdiff_t>(n));
        }
        // Órajel-eltérés (4 pontos köbös Catmull-Rom újramintavételezéssel, hogy ne torzítsa a magasakat)
        if (std::fabs(w_.clockDriftPpm) > 0.01 && out.size() > 4) {
            const double step = 1.0 + w_.clockDriftPpm * 1e-6;
            std::vector<float> drifted(out.size(), 0.0f);
            for (size_t i = 0; i < out.size(); ++i) {
                const double pos = i * step;
                const size_t idx = static_cast<size_t>(pos);
                if (idx >= 1 && idx + 2 < out.size()) {
                    const double t = pos - idx;
                    const double y0 = out[idx - 1], y1 = out[idx], y2 = out[idx + 1], y3 = out[idx + 2];
                    const double c0 = y1;
                    const double c1 = 0.5 * (y2 - y0);
                    const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
                    const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
                    drifted[i] = static_cast<float>(((c3 * t + c2) * t + c1) * t + c0);
                }
            }
            out.swap(drifted);
        }
        if (w_.micPpm != 0.0) {   // K29: a mikrofon a saját órájával mintavételez
            std::vector<float> y;
            if (remote_align::resampleOnce(out, 48000.0, 48000.0 * (1.0 + w_.micPpm * 1e-6), y)) {
                y.resize(n, 0.0f);
                out.swap(y);
            }
        }
        // Alapzaj
        uint32_t seed = 777;
        if (w_.noiseFromPlay && w_.playAtFrames >= 0.0) {
            for (size_t i = static_cast<size_t>(w_.playAtFrames); i < out.size(); ++i) {
                seed = seed * 1664525u + 1013904223u;
                out[i] += (static_cast<float>(seed & 0xFFFF) / 32768.0f - 1.0f) * 0.0001f;
            }
        } else for (auto& v : out) { seed = seed * 1664525u + 1013904223u; v += (static_cast<float>(seed & 0xFFFF) / 32768.0f - 1.0f) * 0.0001f; }
        // Automatikus erősítés (AGC): 0,5 s időállandóval 0,15 RMS célszintre húzza a jelet
        if (w_.enableAgc) {
            double env = 0.05;
            const double alpha = 1.0 / (0.5 * 48000.0);
            for (auto& v : out) {
                env += alpha * (std::fabs(v) - env);
                const double gain = std::clamp(0.15 / std::max(0.005, env), 0.2, 6.0);
                v = static_cast<float>(std::clamp(v * gain, -0.95, 0.95));
            }
        }
        // Zajkapu
        if (w_.noiseGateThresh > 0.0f) {
            for (auto& v : out) if (std::fabs(v) < w_.noiseGateThresh) v = 0.0f;
        }
        // Induláskori kattanás (0 dBFS tüske 20 ms-nál, az első 50 ms-ban)
        if (w_.startClick && out.size() > 1000) {
            for (size_t i = 960; i < 968 && i < out.size(); ++i) out[i] = 1.0f;
        }
        // DC-eltolás
        if (w_.dcOffset != 0.0f) {
            for (auto& v : out) v += w_.dcOffset;
        }
        return out;
    }
    bool running() const override { return w_.recording; }
    MicRawInfo rawInfo() const override { return w_.raw; }
    float takePeak() override {
        std::lock_guard<std::mutex> lk(w_.mu);
        const float silent = std::max(0.001f, w_.micNoisePeak);
        if (w_.playAtFrames < 0.0 || w_.playedL.empty()) return silent;
        const size_t nowF = framesNow();
        const size_t lat = static_cast<size_t>(std::round(w_.usbLatencyMs * 48.0));
        const size_t playStart = static_cast<size_t>(w_.playAtFrames) + lat;
        if (nowF <= playStart) return silent;
        const size_t pos = nowF - playStart;
        const size_t win = 4800; // 100 ms ablak
        const size_t lo = pos > win ? pos - win : 0;
        const size_t hi = std::min(pos, w_.playedL.size());
        float pk = 0.0f;
        for (size_t i = lo; i < hi; ++i) {
            const float s = w_.playedL[i] + (i < w_.playedR.size() ? w_.playedR[i] : 0.0f);
            pk = std::max(pk, std::fabs(s));
        }
        pk *= w_.micHearGain;
        if (pk < 1e-5f) return silent;
        if (w_.enableAgc) return 0.18f; // AGC állandó szintre szabályoz (nem követi a -6 dB lépést)
        return std::max(pk, w_.micNoisePeak);
    }
    size_t recordedFrames() const override { return w_.framesRead = framesNow(); }
    size_t framesNow() const {
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - w_.t0).count();
        return static_cast<size_t>((w_.micStallSec > 0.0 ? std::min(sec, w_.micStallSec) : sec) * 48000.0);
    }
private:
    FakeWorld& w_;
};

// Saját, egyedi ideiglenes mappa folyamatonként: a MeasurementSession a mérőjelet fix nevű fájlba írja, ezért két
// egyszerre futó tesztfolyamat (pl. két munkamenet ugyanabban a gépben) a közös /tmp-ben összeakadna.
// A mappa a folyamat végén törlődik (a statikus objektum destruktora).
namespace {
struct TestTempDir {
    std::filesystem::path path;
    TestTempDir() {
        std::error_code ec;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path(ec) /
               ("aq_test_room_" + std::to_string(static_cast<long long>(AQ_TEST_GETPID())) + "_" + std::to_string(static_cast<long long>(stamp)));
        std::filesystem::create_directories(path, ec);
    }
    ~TestTempDir() { std::error_code ec; std::filesystem::remove_all(path, ec); }
};
const std::string& testTempDir() { static TestTempDir t; static const std::string s = t.path.string(); return s; }
}  // namespace

static SessionDeps fakeDeps(FakeWorld& w) {
    SessionDeps d;
    d.tempDir = testTempDir();
    d.bypassChain = [&w](MeasureBypass m) {
        std::lock_guard<std::mutex> lk(w.mu);
        const bool on = m != MeasureBypass::Off;
        (on ? w.bypassOn : w.bypassOff)++;
        w.lastBypass = on;
        w.lastMode = m;
        w.modes.push_back(m);
    };
    d.playFile = [&w](const std::string& path, std::string& err) {
        std::vector<float> L, R;
        if (!readStereoFloatWav(path, L, R)) { err = "olvasási hiba"; return false; }
        std::lock_guard<std::mutex> lk(w.mu);
        if (w.failPlay) { err = "a kimenet nem nyitható"; return false; }
        // A hamis lánc: a mérőjel a lánc aktuális módja szerint szól
        if (w.lastMode != MeasureBypass::Full) {
            auto filt = [](std::vector<float>& x, const std::vector<AutoEqBand>& bs) {
                if (bs.empty()) return;
                SyntheticRoom f;   // késés és zaj nélkül: csak a szűrők
                f.delayMs = 0.0f;
                f.noiseLevel = 0.0f;
                f.acousticFilters = bs;
                const auto y = f.simulateResponse(x, 48000);
                std::copy(y.begin(), y.begin() + static_cast<std::ptrdiff_t>(x.size()), x.begin());
            };
            const float g = std::pow(10.0f, w.chainPreampDb / 20.0f);
            for (auto* ch : { &L, &R }) {
                for (auto& v : *ch) v *= g;
                filt(*ch, asRoomFilters(w.chainEq));   // a lánc sávjai a motor harangjai
                if (w.lastMode == MeasureBypass::Off) filt(*ch, w.chainTonal);
            }
        }
        w.playedL = std::move(L);
        w.playedR = std::move(R);
        w.playAtFrames = w.playAtRequest ? static_cast<double>(w.framesRead.load())
                                         : std::chrono::duration<double>(std::chrono::steady_clock::now() - w.t0).count() * 48000.0;
        return true;
    };
    d.stopPlayback = [] {};
    d.pauseMedia = [] {};
    d.makeMic = [&w]() -> std::unique_ptr<MicCapture> { return std::make_unique<FakeMic>(w); };
    d.post = [&w](const std::string& s) { std::lock_guard<std::mutex> lk(w.mu); w.posts.push_back(s); };
    d.chainPreampDb = [&w]() -> float { std::lock_guard<std::mutex> lk(w.mu); return w.chainPreampDb; };
    return d;
}

/** K29: a két csippanás helye a helyi mérőjel-fájlban ([kezdet, vég), minta). */
struct ChirpSpots { size_t a1, b1, a2, b2; };
static ChirpSpots chirpSpots(double sweepSec, double tailSec, bool both) {
    using MS = MeasurementSession;
    auto f = [](double s) { return static_cast<size_t>(s * MS::kRate); };
    const size_t len = f(remote_align::kPilotSec), sweep = static_cast<size_t>(std::round(sweepSec * MS::kRate));
    const size_t gap = f(tailSec > MS::kTailSec ? tailSec + 0.5 : 1.0);   // a két sweep közti szünet
    const size_t end = MS::kWarmupFrames + MS::kWarmupGapFrames + f(MS::kLeadSec) + (both ? 2 * sweep + gap : sweep);
    const size_t a1 = MS::kWarmupFrames + f(MS::kChirpGapSec), a2 = end + f(tailSec) + f(MS::kChirpAfterTailSec);
    return { a1, a1 + len, a2, a2 + len };
}
/** A két csippanás kivágva: ami marad, a K29 előtti jel (a sweep, a zaj és a csendek a helyükön). */
static std::vector<float> withoutChirps(std::vector<float> x, const ChirpSpots& c) {
    for (size_t i = 0; i < x.size(); ++i)
        if ((i >= c.a1 && i < c.b1) || (i >= c.a2 && i < c.b2)) x[i] = 0.0f;
    return x;
}

static std::string waitFor(FakeWorld& w, MeasurementSession& s, const char* type, double maxSec) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(maxSec * 1000));
    const std::string key = std::string("\"type\":\"") + type + "\"";
    while (std::chrono::steady_clock::now() < until) {
        {
            std::lock_guard<std::mutex> lk(w.mu);
            for (const auto& p : w.posts) if (p.find(key) != std::string::npos) return p;
        }
        if (!s.busy()) {
            std::lock_guard<std::mutex> lk(w.mu);
            for (const auto& p : w.posts) if (p.find(key) != std::string::npos) return p;
            return std::string();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return std::string();
}

/** Állapotra vár: amíg legalább n üzenet tartalmazza a needle-t (vagy maxSec lejár); a talált darabszám. */
static int waitPosts(FakeWorld& w, const char* needle, int n, double maxSec) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(maxSec * 1000));
    int c = 0;
    for (;;) {
        c = 0;
        {
            std::lock_guard<std::mutex> lk(w.mu);
            for (const auto& p : w.posts) if (p.find(needle) != std::string::npos) ++c;
        }
        if (c >= n || std::chrono::steady_clock::now() >= until) return c;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

static double jsonNum(const std::string& j, const std::string& key) {
    const auto p = j.find("\"" + key + "\":");
    return p == std::string::npos ? NAN : std::atof(j.c_str() + p + key.size() + 3);
}

static std::vector<double> jsonArr(const std::string& j, const std::string& key) {
    std::vector<double> v;
    auto p = j.find("\"" + key + "\":[");
    if (p == std::string::npos) return v;
    p += key.size() + 4;
    while (p < j.size() && j[p] != ']') {
        if (j.compare(p, 4, "null") == 0) {   // érvénytelen érték (R3a: nincs fázis / késés)
            v.push_back(NAN);
            p += 4;
            if (p < j.size() && j[p] == ',') ++p;
            continue;
        }
        char* e = nullptr;
        v.push_back(std::strtod(j.c_str() + p, &e));
        if (e == j.c_str() + p) break;
        p = static_cast<size_t>(e - j.c_str());
        if (p < j.size() && j[p] == ',') ++p;
    }
    return v;
}

static void testMeasurementSession() {
    std::printf("[6] Mérésvezénylő: lejátszás + felvétel + lánc kikapcsolása / visszaállítása (álmikrofonnal)\n");
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;           // a jobb hangszóró 1 ms-mal (≈ 34 cm) távolabb
    w.roomR.invertPolarity = true;    // fordítva bekötött jobb hangszóró
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    MeasurementSession s(fakeDeps(w));

    const std::string list = s.listInputsJson();
    CHECK(list.find("\"id\":\"mic1\"") != std::string::npos && list.find("\"available\":true") != std::string::npos,
          "eszközlista: %s", list.c_str());

    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    std::string err;
    CHECK(s.startMeasurement(cfg, "mic1", err), "a bal csatorna mérése elindul");
    std::string err2;
    CHECK(!s.startMeasurement(cfg, "mic1", err2) && err2 == "BUSY", "második indítás futás közben: BUSY");
    std::string res = waitFor(w, s, "measurement_result", 15.0);
    CHECK(!res.empty(), "bal: eredmény érkezett");
    {
        std::lock_guard<std::mutex> lk(w.mu);
        CHECK(w.bypassOn == 1 && w.bypassOff == 1 && !w.lastBypass, "a lánc mérési módba került, majd visszaállt (%d/%d)", w.bypassOn, w.bypassOff);
        CHECK(!w.playedL.empty() && !w.playedR.empty(), "a mérőjel a lejátszón szólt");
        float pkR = 0.0f;
        for (float v : w.playedR) pkR = std::max(pkR, std::fabs(v));
        CHECK(pkR == 0.0f, "bal mérésnél a jobb csatorna néma");
        bool progress = false;
        for (const auto& p : w.posts) if (p.find("measurement_progress") != std::string::npos && p.find("level_db") != std::string::npos) progress = true;
        CHECK(progress, "haladás + mikrofonszint üzenetek");
        w.posts.clear();
    }
    CHECK(jsonNum(res, "delay_ms") == 0.0, "egyetlen mérés nem ad késleltetés-korrekciót");
    CHECK(res.find("\"freqs\":[") != std::string::npos && res.find("\"bands\":[") != std::string::npos, "eredmény: görbe és sávok");

    CHECK(res.find("lr_delay_ms") == std::string::npos, "egy csatorna mérése nem ad bal–jobb összevetést");

    // Mindkét csatorna egy felvételben: bal, szünet, jobb – a különbség mintapontos
    cfg.channel = "both";
    CHECK(s.startMeasurement(cfg, "mic1", err), "a két csatorna mérése elindul");
    res = waitFor(w, s, "measurement_result", 20.0);
    CHECK(!res.empty(), "mindkét csatorna: eredmény érkezett");
    {
        std::lock_guard<std::mutex> lk(w.mu);
        // a sweepek a bemelegítő zaj (K1) után: a keresés a zaj vége után kezdődik
        size_t firstL = MeasurementSession::kWarmupFrames, firstR = MeasurementSession::kWarmupFrames;
        const auto L = withoutChirps(w.playedL, chirpSpots(cfg.durationSec, cfg.tailSec, true));   // K29: a csippanás a balon szól
        while (firstL < L.size() && L[firstL] == 0.0f) ++firstL;
        while (firstR < w.playedR.size() && w.playedR[firstR] == 0.0f) ++firstR;
        CHECK(firstR > firstL + 48000, "a jobb sweep a bal után szól (%zu / %zu minta)", firstL, firstR);
    }
    const double lr = jsonNum(res, "lr_delay_ms");
    std::printf("   -> bal–jobb különbség: %.3f ms (szoba: +1,000 ms)\n", lr);
    CHECK(std::fabs(lr - 1.0) < 0.05, "a bal–jobb késleltetés-különbség helyes: %.3f ms", lr);
    CHECK(res.find("\"lr_polarity_differs\":true") != std::string::npos, "az eltérő polaritás felismerve");
    CHECK(res.find("polaritása eltér") != std::string::npos, "az összefoglaló figyelmeztet a bekötésre");
    CHECK(res.find("measured_left_dbs") != std::string::npos && res.find("measured_right_dbs") != std::string::npos,
          "mindkét csatorna görbéje az eredményben");

    // Leállítás mérés közben: nincs eredmény, a lánc visszaáll
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    cfg.durationSec = 3.0f;
    CHECK(s.startMeasurement(cfg, "mic1", err), "harmadik mérés elindul");
    std::this_thread::sleep_for(std::chrono::milliseconds(900));
    s.stop();
    const std::string st = waitFor(w, s, "measurement_stopped", 5.0);
    CHECK(!st.empty(), "leállítva: measurement_stopped");
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    {
        std::lock_guard<std::mutex> lk(w.mu);
        bool result = false;
        for (const auto& p : w.posts) if (p.find("measurement_result") != std::string::npos) result = true;
        CHECK(!result, "leállítás után nincs eredmény");
        CHECK(w.bypassOn == w.bypassOff && !w.lastBypass, "leállítás után a lánc visszaállt (%d/%d)", w.bypassOn, w.bypassOff);
        w.posts.clear();
    }

    // Szintpróba: mic_level üzenetek, leállítható
    CHECK(s.startLevelCheck("mic1", -20.0f, "both", err), "a szintpróba elindul");
    waitPosts(w, "\"type\":\"mic_level\"", 2, 6.0);   // a bemelegítés (K1) után jön az első
    s.stop();
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    {
        std::lock_guard<std::mutex> lk(w.mu);
        int levels = 0;
        for (const auto& p : w.posts) if (p.find("\"type\":\"mic_level\"") != std::string::npos) ++levels;
        CHECK(levels >= 2, "szintpróba: %d mic_level üzenet", levels);
        CHECK(w.bypassOn == w.bypassOff && !w.lastBypass, "szintpróba után a lánc visszaállt");
        w.posts.clear();
    }

    // Mikrofon-engedély hiánya: érthető hiba, a lánc érintetlen
    w.failMic = true;
    const int onBefore = w.bypassOn;
    CHECK(s.startMeasurement(cfg, "mic1", err), "indítás engedély nélkül");
    const std::string e = waitFor(w, s, "measurement_error", 5.0);
    CHECK(e.find("MIC_permission") != std::string::npos, "hiba: MIC_permission (%s)", e.c_str());
    CHECK(w.bypassOn == onBefore, "mikrofonhiba esetén a lánc nem változott");
}

static void testRealisticMicClickDcAndCal() {
    std::printf("[7] Valósághű álmikrofon: induláskori kattanás, DC-eltolás, 150 ms USB-késés, +100 ppm drift, mikrofon-kalibráció\n");
    auto runOnce = [](FakeWorld& w, MeasureConfig cfg) -> std::string {
        w.posts.clear();
        MeasurementSession s(fakeDeps(w));
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "mérés elindul (%s)", err.c_str());
        std::string res = waitFor(w, s, "measurement_result", 15.0);
        if (res.empty()) {
            std::lock_guard<std::mutex> lk(w.mu);
            for (const auto& p : w.posts) {
                if (p.find("measurement_error") != std::string::npos) {
                    std::printf("   -> váratlan hiba: %s\n", p.c_str());
                }
            }
        }
        return res;
    };

    MeasureConfig baseCfg;
    baseCfg.durationSec = 1.0f;
    baseCfg.channel = "left";
    baseCfg.targetType = "flat";
    baseCfg.smoothingFraction = 12;

    // 7a) Referencia (sík szoba, tiszta mikrofon)
    FakeWorld wRef;
    wRef.roomL.acousticFilters.clear();
    wRef.roomL.noiseLevel = 0.0f;
    const std::string resRef = runOnce(wRef, baseCfg);
    CHECK(!resRef.empty(), "7a referencia sikeres");
    const auto fRef = jsonArr(resRef, "freqs");
    const auto mRef = jsonArr(resRef, "measured_dbs");
    CHECK(fRef.size() > 100 && fRef.size() == mRef.size(), "7a görbe érvényes (%zu)", fRef.size());

    auto maxDiff = [&](const std::vector<double>& m, double fLo = 30.0, double fHi = 16000.0) {
        double md = 0.0;
        for (size_t i = 0; i < fRef.size() && i < m.size(); ++i) {
            if (fRef[i] >= fLo && fRef[i] <= fHi) md = std::max(md, std::fabs(m[i] - mRef[i]));
        }
        return md;
    };

    // 7b) Induláskori 0 dBFS kattanás (első 50 ms-ban): nincs téves MIC_CLIPPING / NOISY_ROOM, görbe ±0,3 dB
    FakeWorld wClick = {};
    wClick.roomL.acousticFilters.clear();
    wClick.roomL.noiseLevel = 0.0f;
    wClick.startClick = true;
    const std::string resClick = runOnce(wClick, baseCfg);
    CHECK(!resClick.empty(), "7b kattanás mellett nincs téves hiba");
    const double dClick = maxDiff(jsonArr(resClick, "measured_dbs"));
    std::printf("   -> kattanás eltérés a referenciától: %.3f dB\n", dClick);
    CHECK(dClick < 0.3, "7b kattanás mellett a görbe változatlan (±0,3 dB, mért: %.3f)", dClick);

    // 7c) DC-eltolás (+0,15): nincs téves NOISY_ROOM / MIC_CLIPPING, görbe ±0,3 dB
    FakeWorld wDc = {};
    wDc.roomL.acousticFilters.clear();
    wDc.roomL.noiseLevel = 0.0f;
    wDc.dcOffset = 0.15f;
    const std::string resDc = runOnce(wDc, baseCfg);
    CHECK(!resDc.empty(), "7c DC-eltolás mellett nincs téves hiba");
    const double dDc = maxDiff(jsonArr(resDc, "measured_dbs"));
    std::printf("   -> DC-eltolás eltérés a referenciától: %.3f dB\n", dDc);
    CHECK(dDc < 0.3, "7c DC-eltolás mellett a görbe változatlan (±0,3 dB, mért: %.3f)", dDc);

    // 7d) 150 ms USB-késés + +100 ppm órajel-eltérés
    FakeWorld wUsb = {};
    wUsb.roomL.acousticFilters.clear();
    wUsb.roomL.noiseLevel = 0.0f;
    wUsb.usbLatencyMs = 150.0f;
    wUsb.clockDriftPpm = 100.0;
    const std::string resUsb = runOnce(wUsb, baseCfg);
    CHECK(!resUsb.empty(), "7d 150 ms USB-késés + 100 ppm drift sikeres");
    const auto mUsb = jsonArr(resUsb, "measured_dbs");
    const double dUsbMid = maxDiff(mUsb, 40.0, 5000.0);
    const double dUsbHi = maxDiff(mUsb, 40.0, 12000.0);
    std::printf("   -> 150 ms USB-késés + 100 ppm drift eltérés: 40-5k %.3f dB, 40-12k %.3f dB\n", dUsbMid, dUsbHi);
    CHECK(dUsbMid < 0.4 && dUsbHi < 1.3, "7d USB-késés + drift görbe stabil (40-5k: %.3f, 40-12k: %.3f)", dUsbMid, dUsbHi);

    // 7e) Ismert mikrofon-frekvenciamenet (+3 dB 10 kHz-en, -2 dB 30 Hz-en): kalibráció nélkül látszik, fájllal sík (±0,5 dB)
    FakeWorld wMic = {};
    wMic.roomL.acousticFilters.clear();
    wMic.roomL.noiseLevel = 0.0f;
    wMic.micResponse = {
        { 1, 10000.0f, +3.0f, 1.5f },
        { 1, 30.0f, -2.0f, 1.5f }
    };
    const std::string resNoCal = runOnce(wMic, baseCfg);
    CHECK(!resNoCal.empty(), "7e kalibrálatlan mikrofon mérése sikeres");
    const auto mNoCal = jsonArr(resNoCal, "measured_dbs");
    auto atF = [&](const std::vector<double>& m, double targetF) {
        double best = 1e9, v = 0.0;
        for (size_t i = 0; i < fRef.size() && i < m.size(); ++i) {
            double d = std::fabs(std::log(fRef[i] / targetF));
            if (d < best) { best = d; v = m[i]; }
        }
        return v;
    };
    const double uncal10k = atF(mNoCal, 10000.0);
    const double uncal30 = atF(mNoCal, 30.0);
    std::printf("   -> mikrofon kalibráció nélkül: 30 Hz %+.2f dB, 10 kHz %+.2f dB\n", uncal30, uncal10k);
    CHECK(uncal10k > 2.0 && uncal30 < -1.2, "7e kalibráció nélkül látszik a mikrofon saját menete");

    // Kalibrációs fájl előállítása az ismert szűrők analitikus menete alapján
    MeasureConfig calCfg = baseCfg;
    for (int i = 0; i < 60; ++i) {
        const float f = static_cast<float>(20.0 * std::pow(20000.0 / 20.0, static_cast<double>(i) / 59.0));
        float db = 0.0f;
        for (const auto& b : wMic.micResponse) db += roomFilterDb(b, f);
        calCfg.micCal.push_back({ f, db, 0.0f });
    }
    const std::string resCal = runOnce(wMic, calCfg);
    CHECK(!resCal.empty(), "7e kalibrált mikrofon mérése sikeres");
    const auto mCal = jsonArr(resCal, "measured_dbs");
    const double cal10k = atF(mCal, 10000.0);
    const double cal30 = atF(mCal, 30.0);
    std::printf("   -> mikrofon kalibrációval: 30 Hz %+.2f dB, 10 kHz %+.2f dB\n", cal30, cal10k);
    CHECK(std::fabs(cal10k) < 0.5 && std::fabs(cal30) < 0.5, "7e kalibrációval az eredmény sík (±0,5 dB)");

    // 0°/90° keverés dokumentálása: ha 0°-os (magasban +3 dB eltérésű) fájlt adunk meg a fenti mikrofonhoz
    MeasureConfig wrongAngleCfg = baseCfg;
    wrongAngleCfg.micCal = { {20.0f, 0.0f, 0.0f}, {1000.0f, 0.0f, 0.0f}, {10000.0f, 0.0f, 0.0f}, {20000.0f, 0.0f, 0.0f} };
    const std::string resWrong = runOnce(wMic, wrongAngleCfg);
    const double wrong10k = atF(jsonArr(resWrong, "measured_dbs"), 10000.0);
    std::printf("   -> 0°/90° keverés (eltérő kalibrációs fájl): 10 kHz %+.2f dB eltérés\n", wrong10k);
    CHECK(std::fabs(wrong10k - cal10k) > 2.0, "7e rossz szögű fájl mérhető eltérést ad");
}

static void testTargetCurveAndAutoEqLimitsAndVarSmooth() {
    std::printf("[8] Célgörbe modell, korrekciós határok, összegzett preamp és változó simítás\n");

    auto makeFlat = []() {
        std::vector<FreqPoint> pts;
        for (int i = 0; i < 240; ++i) {
            const float f = static_cast<float>(20.0 * std::pow(20000.0 / 20.0, static_cast<double>(i) / 239.0));
            pts.push_back({ f, 0.0f, 0.0f });
        }
        return pts;
    };

    // 8a) Egységes célgörbe (balanced: 20 Hz +4 dB, 160..1000 Hz 0 dB, 20 kHz -3 dB)
    {
        MeasurementManager mgr;
        MeasureConfig cfg;
        cfg.targetType = "room_balanced";
        MeasureResult res;
        res.smoothedResponse = makeFlat();
        mgr.finalize(cfg, res);
        const float t20 = respAt(res.targetCurve, 20.0f);
        const float t200 = respAt(res.targetCurve, 200.0f);
        const float t1k = respAt(res.targetCurve, 1000.0f);
        const float t20k = respAt(res.targetCurve, 20000.0f);
        std::printf("   -> balanced cél: 20 Hz %+.2f, 200 Hz %+.2f, 1 kHz %+.2f, 20 kHz %+.2f dB\n", t20, t200, t1k, t20k);
        CHECK(std::fabs(t20 - 4.0f) < 0.2f && std::fabs(t200) < 0.2f && std::fabs(t1k) < 0.2f && std::fabs(t20k - (-3.0f)) < 0.2f,
              "8a balanced célgörbe: +4 dB @ 20 Hz, 0 dB @ 160-1k Hz, -3 dB @ 20 kHz");
    }

    // 8b) Hangszóró alsó határa alatt (50 Hz alatti esés) tilos emelni
    {
        auto pts = makeFlat();
        for (auto& p : pts) {
            if (p.freq < 55.0f) {
                const double oct = std::log2(55.0 / p.freq);
                p.magDb = static_cast<float>(-18.0 * oct); // 40 Hz: -8.3 dB, 20 Hz: -26 dB
            }
        }
        auto eq = calculateAutoEq(pts, {}, 10, 3.0f, -24.0f);
        for (const auto& b : eq.bands) {
            if (b.gainDb > 0.1f) {
                CHECK(b.freq >= 45.0f, "8b nincs emelés a hangszóró alsó határa alatt (%.1f Hz, %+.2f dB)", b.freq, b.gainDb);
            }
        }
    }

    // 8c) Mély, keskeny kioltás (Q=6, -10 dB @ 120 Hz): nincs keskeny emelés (Q <= 3) és összefoglaló figyelmeztet
    {
        auto pts = makeFlat();
        for (auto& p : pts) {
            const double w = p.freq / 120.0;
            p.magDb -= static_cast<float>(10.0 / (1.0 + 36.0 * (w - 1.0 / w) * (w - 1.0 / w)));
        }
        MeasurementManager mgr;
        MeasureConfig cfg;
        cfg.targetType = "flat";
        MeasureResult res;
        res.smoothedResponse = pts;
        mgr.finalize(cfg, res);
        for (const auto& b : res.correctionBands) {
            if (b.gainDb > 0.1f) {
                CHECK(b.q <= 3.05f, "8c nincs keskeny emelés (%.1f Hz, %+.2f dB, Q=%.2f)", b.freq, b.gainDb, b.q);
            }
        }
        CHECK(res.humanSummaryHu.find("EQ nem javítja") != std::string::npos,
              "8c összefoglaló szól a kihagyott mély kioltásról (%s)", res.humanSummaryHu.c_str());
    }

    // 8d) Felső korrekciós határ (500 Hz fölött csak széles Q <= 1 és kis ±2.5 dB sáv, vagy semmi)
    {
        auto pts = makeFlat();
        for (auto& p : pts) {
            const double w2k = p.freq / 2000.0;
            p.magDb += static_cast<float>(7.0 / (1.0 + 25.0 * (w2k - 1.0 / w2k) * (w2k - 1.0 / w2k)));
        }
        auto eq = calculateAutoEq(pts, {}, 10, 3.0f, -24.0f);
        for (const auto& b : eq.bands) {
            if (b.freq > 500.0f) {
                CHECK(b.q <= 1.05f && std::fabs(b.gainDb) <= 2.6f,
                      "8d 500 Hz fölött csak széles, kis sáv (%.1f Hz, %+.2f dB, Q=%.2f)", b.freq, b.gainDb, b.q);
            }
        }
    }

    // 8e) Összegzett emelés <= maxBoostDb ÉS targetPreampDb <= -(max összegzett emelés)
    {
        auto pts = makeFlat();
        for (auto& p : pts) {
            if (p.freq >= 55.0f && p.freq <= 260.0f) p.magDb = -5.5f;
        }
        auto eq = calculateAutoEq(pts, {}, 10, 3.0f, -24.0f);
        float maxSumBoost = 0.0f;
        for (const auto& p : pts) {
            float sum = 0.0f;
            for (const auto& b : eq.bands) sum += evalFilterDb(b, p.freq);
            if (sum > maxSumBoost) maxSumBoost = sum;
        }
        std::printf("   -> összegzett max emelés: %+.2f dB, targetPreampDb: %+.2f dB\n", maxSumBoost, eq.targetPreampDb);
        CHECK(maxSumBoost <= 3.1f, "8e összegzett emelés <= 3.0 dB (mért: %.2f dB)", maxSumBoost);
        CHECK(eq.targetPreampDb <= -maxSumBoost + 0.05f, "8e targetPreampDb <= -maxBoost (%.2f vs %.2f)", eq.targetPreampDb, -maxSumBoost);
    }

    // 8f) Változó simítás (smoothingFraction == -1): 80 Hz-en finom (1/24), 5 kHz-en durva (1/3)
    {
        auto pts = makeFlat();
        for (auto& p : pts) {
            const double w80 = p.freq / 80.0;
            const double w5k = p.freq / 5000.0;
            p.magDb += static_cast<float>(8.0 / (1.0 + 64.0 * (w80 - 1.0 / w80) * (w80 - 1.0 / w80)));
            p.magDb += static_cast<float>(8.0 / (1.0 + 64.0 * (w5k - 1.0 / w5k) * (w5k - 1.0 / w5k)));
        }
        auto smVar = smoothSpectrum(pts, -1);
        auto sm24 = smoothSpectrum(pts, 24);
        auto sm3 = smoothSpectrum(pts, 3);
        const float v80 = respAt(smVar, 80.0f), v80_24 = respAt(sm24, 80.0f);
        const float v5k = respAt(smVar, 5000.0f), v5k_3 = respAt(sm3, 5000.0f);
        std::printf("   -> változó simítás: 80 Hz %+.2f (1/24: %+.2f), 5 kHz %+.2f (1/3: %+.2f) dB\n", v80, v80_24, v5k, v5k_3);
        CHECK(std::fabs(v80 - v80_24) < 0.05f && std::fabs(v5k - v5k_3) < 0.05f && v5k < v80 - 1.5f,
              "8f változó simítás: 80 Hz=1/24 (%.2f vs %.2f), 5 kHz=1/3 (%.2f vs %.2f)", v80, v80_24, v5k, v5k_3);
    }
}

// M1: az automatikus korrekció ne vágjon a simított többletnél mélyebben, és a módustartomány (300 Hz) fölött
// legfeljebb 4 dB-t. A motor útját követi: nyers görbe -> „Változó” simítás (a felület alapja) -> finalize().
static void testM1AutoEqCutCap() {
    std::printf("[8m] M1: vágáskorlát (simított többlet, 300 Hz fölött legfeljebb -4 dB), a valódi módus vágása megmarad\n");

    auto makeRaw = [](auto shape) {
        std::vector<FreqPoint> pts;
        for (int i = 0; i < 240; ++i) {
            const float f = static_cast<float>(20.0 * std::pow(20000.0 / 20.0, static_cast<double>(i) / 239.0));
            pts.push_back({ f, static_cast<float>(shape(static_cast<double>(f))), 0.0f });
        }
        return pts;
    };
    // Peaking jellegű csúcs (dB) a log-frekvencián: q a csúcs élessége
    auto bump = [](double f, double f0, double db, double q) {
        const double w = f / f0;
        return db / (1.0 + q * q * (w - 1.0 / w) * (w - 1.0 / w));
    };
    auto run = [](const std::vector<FreqPoint>& raw) {
        MeasurementManager mgr;
        MeasureConfig cfg;
        cfg.targetType = "flat";
        cfg.smoothingFraction = -1;       // „Változó”: 200 Hz alatt 1/24 oktáv
        MeasureResult res;
        res.rawResponse = raw;
        res.smoothedResponse = smoothSpectrum(raw, cfg.smoothingFraction);
        mgr.finalize(cfg, res);
        return res;
    };
    auto totalAt = [](const std::vector<AutoEqBand>& bands, float f) {
        float s = 0.0f;
        for (const auto& b : bands) s += evalFilterDb(b, f);
        return s;
    };
    auto printBands = [](const char* tag, const std::vector<AutoEqBand>& bands) {
        for (const auto& b : bands) std::printf("   -> %s: %.1f Hz %+.2f dB Q %.2f\n", tag, b.freq, b.gainDb, b.q);
    };

    // Egy rácspontnyi (1/24 oktávos) tüske a görbén: a nem módusjellegű, gyorsan lecsengő csúcs nyers képe
    auto spikeAt = [](std::vector<FreqPoint> pts, float f0, float db) {
        size_t k = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (std::fabs(std::log(pts[i].freq / f0)) < std::fabs(std::log(pts[k].freq / f0))) k = i;
        }
        pts[k].magDb += db;
        return pts;
    };
    const auto flat = makeRaw([](double) { return 0.0; });

    // 8m-1) Keskeny, nem módusjellegű csúcs 400 Hz-en: nyersen +6,8 dB, 1/6 oktávra simítva ~+4,6 dB.
    //       Javítás előtt -6,8 dB-es (Q 10) vágást kapott; most az összegzett vágás ott legfeljebb 4 dB.
    {
        const auto raw = spikeAt(flat, 400.0f, 6.8f);
        const float ex6 = respAt(smoothSpectrum(raw, 6), 400.0f);
        const auto res = run(raw);
        printBands("8m-1", res.correctionBands);
        const float t400 = totalAt(res.correctionBands, 400.0f);
        std::printf("   -> 8m-1: 1/6 okt. többlet 400 Hz-en %+.2f dB, összegzett vágás ott %+.2f dB\n", ex6, t400);
        CHECK(ex6 > 3.5f && ex6 < 5.0f, "8m-1 a próbacsúcs 1/6 oktávra simítva ~+4 dB (kapott: %+.2f)", ex6);
        CHECK(t400 >= -4.05f, "8m-1 a keskeny 400 Hz-es csúcs nem kap 4 dB-nél mélyebb vágást (kapott: %+.2f dB)", t400);
        for (const auto& b : res.correctionBands) {
            CHECK(b.gainDb >= -4.05f || b.freq < 300.0f,
                  "8m-1 300 Hz fölött nincs 4 dB-nél mélyebb sáv (%.1f Hz %+.2f dB)", b.freq, b.gainDb);
        }
    }

    // 8m-2) Széles (+7 dB, Q 2) csúcs 400 Hz-en: a vágás megvan, de a 300 Hz fölötti sávok összegzett vágása a
    //       300–500 Hz-es zónában sehol nem mélyebb 4 dB-nél, és a Q <= 3. (A 300 Hz alatti, módustartománybeli sáv
    //       szoknyája ezen felül beleszámíthat; az összes sáv együtt 400 Hz-en legfeljebb ~5 dB-t vághat.)
    {
        const auto raw = makeRaw([&](double f) { return bump(f, 400.0, 7.0, 2.0); });
        const auto res = run(raw);
        printBands("8m-2", res.correctionBands);
        std::vector<AutoEqBand> above;
        for (const auto& b : res.correctionBands) if (b.freq > 300.0f) above.push_back(b);
        float zoneMin = 0.0f;
        for (const auto& p : raw) {
            if (p.freq > 300.0f && p.freq <= 500.0f) zoneMin = std::min(zoneMin, totalAt(above, p.freq));
        }
        const float t400 = totalAt(res.correctionBands, 400.0f);
        std::printf("   -> 8m-2: 300 Hz fölötti sávok vágása a zónában legfeljebb %+.2f dB; összes sáv 400 Hz-en %+.2f dB\n",
                    zoneMin, t400);
        CHECK(zoneMin >= -4.05f, "8m-2 a 300 Hz fölötti sávok összegzett vágása legfeljebb 4 dB (kapott: %+.2f dB)", zoneMin);
        CHECK(t400 >= -5.0f && t400 <= -3.0f, "8m-2 széles 400 Hz-es csúcs: -3..-5 dB vágás (kapott: %+.2f dB)", t400);
        for (const auto& b : res.correctionBands) {
            if (b.freq > 300.0f && b.freq <= 500.0f) {
                CHECK(b.q <= 3.01f, "8m-2 300 Hz fölött a vágás Q-ja legfeljebb 3 (%.1f Hz Q %.2f)", b.freq, b.q);
            }
        }
    }

    // 8m-3) Valódi módus: +10 dB 120 Hz-en (Q 5). A vágás megmarad (legalább 8,5 dB), de nem mélyebb a többletnél.
    {
        const auto raw = makeRaw([&](double f) { return bump(f, 120.0, 10.0, 5.0); });
        const auto res = run(raw);
        printBands("8m-3", res.correctionBands);
        const float t120 = totalAt(res.correctionBands, 120.0f);
        std::printf("   -> 8m-3: összegzett vágás 120 Hz-en %+.2f dB\n", t120);
        CHECK(t120 <= -8.5f && t120 >= -10.3f, "8m-3 a 120 Hz-es módus vágása megmarad (-8,5..-10,3 dB, kapott: %+.2f dB)", t120);
        // A csúcs Q-ja a görbe félérték-szélességéből értendő (RBJ szerint): a motor-Q-t erre számítjuk vissza
        float qMode = 0.0f;
        for (const auto& b : res.correctionBands)
            if (std::fabs(b.freq - 120.0f) < 6.0f) qMode = static_cast<float>(bellQEngineToRbj(b.q, b.gainDb));
        CHECK(qMode >= 3.5f && qMode <= 7.0f, "8m-3 a módus vágásának Q-ja a csúcséhoz közeli (kapott: %.2f)", qMode);
    }

    // 8m-4) Keskeny csúcs a módustartományban (200 Hz, nyersen +9 dB): a „Változó” simítás itt nem simít, a vágás
    //       mégse legyen mélyebb az 1/6 oktávos többletnél (~+6,5 dB). Javítás előtt -9 dB-t kapott.
    {
        const auto raw = spikeAt(flat, 200.0f, 9.0f);
        const float ex6 = respAt(smoothSpectrum(raw, 6), 200.0f);
        const auto res = run(raw);
        printBands("8m-4", res.correctionBands);
        const float t200 = totalAt(res.correctionBands, 200.0f);
        std::printf("   -> 8m-4: 1/6 okt. többlet 200 Hz-en %+.2f dB, összegzett vágás ott %+.2f dB\n", ex6, t200);
        CHECK(ex6 < 7.5f, "8m-4 a próbacsúcs 1/6 oktávra simítva jóval kisebb a nyersnél (kapott: %+.2f)", ex6);
        CHECK(t200 < -2.0f, "8m-4 a keskeny módustartománybeli csúcs kap vágást (kapott: %+.2f dB)", t200);
        CHECK(t200 >= -ex6 - 0.3f, "8m-4 a vágás nem mélyebb a simított többletnél (%+.2f dB vs %+.2f dB)", t200, -ex6);
    }

    // 8m-5) Völgyet továbbra sem emel: keskeny -10 dB-es kioltás 150 Hz-en
    {
        const auto raw = makeRaw([&](double f) { return bump(f, 150.0, -10.0, 6.0); });
        const auto res = run(raw);
        for (const auto& b : res.correctionBands) {
            CHECK(!(b.gainDb > 0.1f && b.q > 3.05f), "8m-5 nincs keskeny emelés (%.1f Hz %+.2f dB Q %.2f)", b.freq, b.gainDb, b.q);
        }
        CHECK(totalAt(res.correctionBands, 150.0f) <= 3.05f, "8m-5 a kioltásnál legfeljebb +3 dB");
    }
}

static void testMultiPointPowerAvgAndRecompute() {
    std::printf("[9] Több mérési pont teljesítményátlaga (5 pont), pont törlése és measurement_recompute\n");
    FakeWorld w;
    w.roomL.noiseLevel = 0.0f;
    MeasurementSession s(fakeDeps(w));

    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.smoothingFraction = 12;

    auto atF = [](const std::vector<double>& freqs, const std::vector<double>& vals, double targetF) {
        double best = 1e9, v = 0.0;
        for (size_t i = 0; i < freqs.size() && i < vals.size(); ++i) {
            double d = std::fabs(std::log(freqs[i] / targetF));
            if (d < best) { best = d; v = vals[i]; }
        }
        return v;
    };

    // 5 pont: a 3. pontban mély (-18 dB) kioltás 80 Hz-en, a többiben sík (0 dB)
    // Teljesítményátlag 80 Hz-en: 10*log10((4*1 + 10^-1.8)/5) ≈ -0.95 dB (dB-átlag -3.6 dB lenne!)
    std::string lastRes;
    for (int pt = 0; pt < 5; ++pt) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        w.roomL.acousticFilters.clear();
        if (pt == 2) {
            w.roomL.acousticFilters = { { 1, 80.0f, -18.0f, 3.0f } };
        }
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err, /*append=*/pt > 0), "pont %d elindul (%s)", pt + 1, err.c_str());
        lastRes = waitFor(w, s, "measurement_result", 15.0);
        CHECK(!lastRes.empty(), "pont %d eredmény érkezett", pt + 1);
    }

    CHECK(s.pointCount() == 5, "5 pont van tárolva (kapott: %zu)", s.pointCount());
    CHECK(static_cast<int>(jsonNum(lastRes, "point_count")) == 5, "JSON point_count == 5");
    const auto f5 = jsonArr(lastRes, "freqs");
    const auto m5 = jsonArr(lastRes, "measured_dbs");
    const double v80_5 = atF(f5, m5, 80.0);
    std::printf("   -> 5 pontos teljesítményátlag 80 Hz-en: %+.2f dB (várt ~ -1.0 dB, NEM -3.6 dB)\n", v80_5);
    CHECK(v80_5 > -2.0 && v80_5 < -0.3, "teljesítményátlag: egy pont mély kioltása nem dominál (80 Hz: %.2f dB)", v80_5);

    // 3. pont (id=3) törlése -> marad 4 sík pont, 80 Hz ~ 0 dB
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    std::string derr;
    CHECK(s.deletePoint(3, cfg, derr), "3. pont törlése sikeres (%s)", derr.c_str());
    const std::string resAfterDel = waitFor(w, s, "measurement_result", 2.0);
    CHECK(!resAfterDel.empty(), "törlés után új eredmény érkezett");
    CHECK(static_cast<int>(jsonNum(resAfterDel, "point_count")) == 4, "törlés után point_count == 4");
    const double v80_4 = atF(jsonArr(resAfterDel, "freqs"), jsonArr(resAfterDel, "measured_dbs"), 80.0);
    std::printf("   -> rossz pont törlése után 80 Hz: %+.2f dB\n", v80_4);
    CHECK(std::fabs(v80_4) < 0.5, "rossz pont törlése után sík (80 Hz: %.2f dB)", v80_4);

    // measurement_recompute: célváltás flat -> egyéni (+5 dB mély, -2.5 dB magas, 180 Hz töréspont)
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    MeasureConfig cfg2 = cfg;
    cfg2.targetType = "room_balanced";
    cfg2.customTargetParams = true;
    cfg2.targetBassDb = 5.0f;
    cfg2.targetTrebleDb = -2.5f;
    cfg2.targetKneeHz = 180.0f;
    std::string rerr;
    CHECK(s.recompute(cfg2, rerr), "recompute sikeres (%s)", rerr.c_str());
    const std::string resRec = waitFor(w, s, "measurement_result", 2.0);
    CHECK(!resRec.empty(), "recompute eredmény érkezett");
    CHECK(resRec.find("\"recomputed\":true") != std::string::npos, "recomputed:true jelzés megvan");
    const auto fR = jsonArr(resRec, "freqs");
    const auto tR = jsonArr(resRec, "target_dbs");
    const double t20 = atF(fR, tR, 20.0), t20k = atF(fR, tR, 20000.0);
    const double recPreamp = jsonNum(resRec, "recommended_preamp_db");
    std::printf("   -> recompute cél: 20 Hz %+.2f dB, 20 kHz %+.2f dB; javasolt preamp: %+.2f dB\n", t20, t20k, recPreamp);
    CHECK(std::fabs(t20 - 5.0) < 0.2 && std::fabs(t20k - (-2.5)) < 0.2, "recompute új célgörbe helyes");
    CHECK(resRec.find("\"bands\":[{") != std::string::npos, "recompute új sávokat generált a mélyemeléshez");
    CHECK(recPreamp <= -1.0, "recompute pozitív emeléshez negatív recommended_preamp_db jár (%.2f)", recPreamp);
}

static void testLevelCheckAgcDetection() {
    std::printf("[10] Szintpróba: automatikus erősítés (AGC) észlelése a 6 dB-es lépcsővel\n");
    auto runCheck = [](bool agcOn) -> bool {
        FakeWorld w;
        w.enableAgc = agcOn;
        MeasurementSession s(fakeDeps(w));
        std::string err;
        CHECK(s.startLevelCheck("mic1", -20.0f, "left", err), "szintpróba indul (agc=%d)", agcOn ? 1 : 0);
        // a 45. szintüzenet már a lépcső után jön (100 ms-os ütem, az idő a bemelegítés végétől számít): állapotra vár
        waitPosts(w, "\"type\":\"mic_level\"", 45, 15.0);
        s.stop();
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> lk(w.mu);
        for (const auto& p : w.posts) {
            if (p.find("\"agc_warning\":true") != std::string::npos) return true;
        }
        return false;
    };

    const bool warnOff = runCheck(false);
    const bool warnOn = runCheck(true);
    std::printf("   -> AGC ki: figyelmeztetés=%d (várt 0); AGC be: figyelmeztetés=%d (várt 1)\n", warnOff ? 1 : 0, warnOn ? 1 : 0);
    CHECK(!warnOff, "10a AGC nélkül nincs téves figyelmeztetés");
    CHECK(warnOn, "10b AGC mellett figyelmeztetés érkezik");
}

// K10: a mikrofonhoz el nem jutó (vagy a zajba vesző) tesztjelnél a szobazaj nem esik 6 dB-t: ez nem automatikus
// erősítés, nem jelezhetünk. A tiszta jel 2 dB-es eséssel jelez, a 6 dB-es nem.
static void testK10LevelStepNeedsSignal() {
    std::printf("[K10] Szintpróba: csak elég erős tesztjelnél ítélünk az automatikus erősítésről\n");

    // (a) A valódi munkamenet: a mikrofon csak -40 dBFS-es szobazajt hall (lépés nélkül)
    for (const float noise : { 0.01f, 0.03f }) {
        FakeWorld w;
        w.micNoisePeak = noise;
        w.micHearGain = 0.0f;
        MeasurementSession s(fakeDeps(w));
        std::string err;
        CHECK(s.startLevelCheck("mic1", -20.0f, "left", err), "K10a a szintpróba elindul");
        // a 45. szintüzenet már a lépcső utáni ítélet után jön
        CHECK(waitPosts(w, "\"type\":\"mic_level\"", 45, 20.0) >= 45, "K10a megjöttek a szintüzenetek");
        s.stop();
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> lk(w.mu);
        bool warned = false;
        for (const auto& p : w.posts) warned = warned || p.find("\"agc_warning\":true") != std::string::npos;
        std::printf("   -> csak szobazaj (%.1f dBFS): figyelmeztetés=%d (várt 0)\n", peakDbfs(noise), warned ? 1 : 0);
        CHECK(!warned, "K10a csak zajra nincs „automatikus erősítés” jelzés (%.1f dBFS)", peakDbfs(noise));
    }

    // (b) A döntés tiszta függvénye
    using MS = MeasurementSession;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto clean2 = MS::judgeLevelStep(-20.0f, -22.0f, -70.0f);
    CHECK(clean2.judged && clean2.agcWarning && std::fabs(clean2.dropDb - 2.0f) < 1e-4f, "K10b tiszta jel 2 dB eséssel jelez");
    const auto clean6 = MS::judgeLevelStep(-20.0f, -26.0f, -70.0f);
    CHECK(clean6.judged && !clean6.agcWarning, "K10b tiszta jel 6 dB eséssel nem jelez");
    CHECK(MS::judgeLevelStep(-20.0f, -20.0f, -32.0f).judged, "K10b pontosan 12 dB-es távolságnál még ítélünk");
    CHECK(!MS::judgeLevelStep(-20.0f, -20.0f, -31.9f).judged, "K10b 12 dB alatt nem ítélünk");
    CHECK(!MS::judgeLevelStep(-50.0f, -52.0f, -90.0f).judged, "K10b -45 dBFS alatti felvételről nem ítélünk");
    CHECK(!MS::judgeLevelStep(-20.0f, -22.0f, nan).judged, "K10b ismeretlen zajszintnél nem ítélünk");
}

static std::vector<AutoEqBand> jsonBandArr(const std::string& j, const std::string& key) {
    std::vector<AutoEqBand> out;
    auto p = j.find("\"" + key + "\":[");
    if (p == std::string::npos) return out;
    p += key.size() + 4;
    while (p < j.size() && j[p] != ']') {
        const auto objStart = j.find('{', p);
        if (objStart == std::string::npos) break;
        const auto arrEnd = j.find(']', p);
        if (arrEnd != std::string::npos && objStart > arrEnd) break;
        const auto objEnd = j.find('}', objStart);
        if (objEnd == std::string::npos) break;
        const std::string sub = j.substr(objStart, objEnd - objStart + 1);
        AutoEqBand b{};
        const double t = jsonNum(sub, "type");
        const double f = jsonNum(sub, "freq");
        const double g = jsonNum(sub, "gainDb");
        const double q = jsonNum(sub, "q");
        b.type = std::isnan(t) ? 1 : static_cast<int>(t);
        b.freq = std::isnan(f) ? 1000.0f : static_cast<float>(f);
        b.gainDb = std::isnan(g) ? 0.0f : static_cast<float>(g);
        b.q = std::isnan(q) ? 1.0f : static_cast<float>(q);
        out.push_back(b);
        p = objEnd + 1;
    }
    return out;
}

static float evalBandsAt(const std::vector<AutoEqBand>& bands, float f) {
    float sum = 0.0f;
    for (const auto& b : bands) sum += evalFilterDb(b, f);
    return sum;
}

/** A bal–jobb igazítás alapja: a pontok saját lr_* mezői, az előjelük, és hogy több pontnál a hallgatóhelyé (az első ponté) számít. */
static void testPointLr() {
    std::printf("[Bal–jobb igazítás] A pontok saját késés- és szintkülönbsége\n");
    // A `list` tömb i. elemének szövege (a pontok elemeiben nincs beágyazott objektum)
    auto item = [](const std::string& res, const char* list, int i) {
        size_t a = res.find(std::string("\"") + list + "\":[");
        if (a == std::string::npos) return std::string();
        a = res.find('[', a);
        const size_t end = res.find(']', a);
        for (;; --i) {
            const size_t b = res.find('{', a), e = res.find('}', a);
            if (b == std::string::npos || e == std::string::npos || b > end) return std::string();
            if (i == 0) return res.substr(b, e - b + 1);
            a = e + 1;
        }
    };
    auto db = [](float v) { return std::pow(10.0f, v / 20.0f); };
    // A kimeneti fokozat, amit a felület az igazításkor beállít; csak a nem nyers (ellenőrző) mérésnél szól, mint a motorban
    ee_analyzer::ParamData set = ee_analyzer::transparentParams();
    auto depsOf = [&](FakeWorld& w, const std::string& store) {
        SessionDeps d = fakeDeps(w);
        d.playFile = [&w, &set, play = d.playFile](const std::string& path, std::string& err) {
            if (!play(path, err)) return false;
            std::lock_guard<std::mutex> lk(w.mu);
            if (w.lastMode == MeasureBypass::Full) return true;
            ee_analyzer::outstage::OutStage out;
            out.setSampleRate(48000);
            out.update(set);
            out.settle();
            out.processChannels(w.playedL.data(), w.playedR.data(), std::min(w.playedL.size(), w.playedR.size()));
            return true;
        };
        d.storeDir = store;
        return d;
    };
    auto run = [](FakeWorld& w, MeasurementSession& s, const MeasureConfig& cfg, bool append, bool verify = false) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err, append, verify), "a mérés elindul (%s)", err.c_str());
        const std::string res = waitFor(w, s, "measurement_result", 20.0);
        CHECK(!res.empty(), "eredmény érkezett");
        return res;
    };
    MeasureConfig cfg;
    cfg.channel = "both";
    cfg.durationSec = 0.5f;
    cfg.targetType = "flat";
    cfg.smoothingFraction = 12;

    // 1) Előjel mind a négy esetben, a valódi kimeneti fokozattal visszamérve: az igazítás után a különbség eltűnik
    for (const double late : { +1.0, -1.0 })         // pozitív: a jobb érkezik később
        for (const float loud : { +2.0f, -2.0f }) {  // pozitív: a jobb a hangosabb
            FakeWorld w;
            w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
            w.roomL.delayMs = 3.0f + static_cast<float>(late < 0 ? 1.0 : 0.0);
            w.roomR.delayMs = 3.0f + static_cast<float>(late > 0 ? 1.0 : 0.0);
            w.gainR = db(loud);
            MeasurementSession s(depsOf(w, ""));
            const std::string res = run(w, s, cfg, false);
            const std::string p = item(res, "points", 0);
            const double d = jsonNum(p, "lr_delay_ms"), l = jsonNum(p, "lr_level_diff_db");
            CHECK(std::fabs(d - late) < 0.05 && std::fabs(l - static_cast<double>(loud)) < 0.35,
                  "a pont száma: %+.2f ms, %+.2f dB (szoba: %+.0f ms, %+.0f dB)", d, l, late, static_cast<double>(loud));
            CHECK(p.find("\"lr_polarity_differs\":false") != std::string::npos, "a pont polaritása");
            const std::string rest = res.substr(res.find("\"freqs\":["));
            CHECK(jsonNum(rest, "lr_delay_ms") == d && jsonNum(rest, "lr_level_diff_db") == l, "egyetlen pontnál ugyanaz, mint az összesített mező");
            // Ugyanez a szabály van a felületen (gui5/src/dsp/lrAlign.ts): a korábban érkező oldal késik, a hangosabb halkul
            set.chDelayMs[0] = static_cast<float>(std::max(0.0, d));
            set.chDelayMs[1] = static_cast<float>(std::max(0.0, -d));
            set.chGainDb[0] = static_cast<float>(std::min(0.0, l));
            set.chGainDb[1] = static_cast<float>(std::min(0.0, -l));
            const std::string after = run(w, s, cfg, false, true);
            const std::string q = item(after, "verify_points", 0);
            const double d2 = jsonNum(q, "lr_delay_ms"), l2 = jsonNum(q, "lr_level_diff_db");
            std::printf("   -> %+.2f ms, %+.2f dB; igazítás után %+.2f ms, %+.2f dB\n", d, l, d2, l2);
            CHECK(std::fabs(d2) < 0.05 && std::fabs(l2) < 0.2, "igazítás után nincs különbség (%+.2f ms, %+.2f dB)", d2, l2);
            CHECK(jsonNum(item(after, "points", 0), "lr_delay_ms") == d, "a nyers pont száma az ellenőrzés után is a régi");
        }
    set = ee_analyzer::transparentParams();

    // 2) Több pontnál mindegyik a saját számát viszi; az első törlése után nincs mihez igazítani, újraindítás után sem
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.delayMs = 3.0f;
        w.roomR.delayMs = 4.0f;
        w.gainR = db(-2.0f);
        const std::string store = testTempDir() + "/lrpont";
        std::filesystem::remove_all(store);
        auto s = std::make_unique<MeasurementSession>(depsOf(w, store));
        run(w, *s, cfg, false);
        w.roomR.delayMs = 6.0f;   // a második hely: 3 ms és +4 dB
        w.gainR = db(4.0f);
        const std::string res = run(w, *s, cfg, true);
        const std::string a = item(res, "points", 0), b = item(res, "points", 1);
        CHECK(std::fabs(jsonNum(a, "lr_delay_ms") - 1.0) < 0.05 && std::fabs(jsonNum(a, "lr_level_diff_db") + 2.0) < 0.35, "az első pont a sajátja: %s", a.c_str());
        CHECK(std::fabs(jsonNum(b, "lr_delay_ms") - 3.0) < 0.05 && std::fabs(jsonNum(b, "lr_level_diff_db") - 4.0) < 0.35, "a második is: %s", b.c_str());
        CHECK(std::fabs(jsonNum(res.substr(res.find("\"freqs\":[")), "lr_delay_ms") - 2.0) < 0.05, "az összesített mező továbbra is átlag");
        auto again = [&] {   // újraindítás a mentésből
            s.reset();
            s = std::make_unique<MeasurementSession>(depsOf(w, store));
            { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
            std::string err;
            CHECK(s->recompute(cfg, err), "újraszámolás a mentésből (%s)", err.c_str());
            return waitFor(w, *s, "measurement_result", 10.0);
        };
        const std::string back = again();
        CHECK(jsonNum(item(back, "points", 0), "lr_delay_ms") == jsonNum(a, "lr_delay_ms") &&
                  jsonNum(item(back, "points", 0), "lr_level_diff_db") == jsonNum(a, "lr_level_diff_db"), "a mentésből ugyanaz");
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        std::string err;
        CHECK(s->deletePoint(static_cast<int>(jsonNum(a, "id")), cfg, err), "az első pont törlése (%s)", err.c_str());
        const std::string gone = waitFor(w, *s, "measurement_result", 10.0);
        CHECK(!item(gone, "points", 0).empty() && item(gone, "points", 0).find("lr_") == std::string::npos, "a hallgatóhely nélkül nincs pontonkénti szám");
        CHECK(gone.find("\"lr_delay_ms\":") != std::string::npos, "a tájékoztató összesített mező marad");
        const std::string gone2 = again();
        CHECK(!item(gone2, "points", 0).empty() && item(gone2, "points", 0).find("lr_") == std::string::npos, "újraindítás után sem");
        cfg.channel = "left";
        CHECK(item(run(w, *s, cfg, false), "points", 0).find("lr_") == std::string::npos, "egy csatorna mérésénél nincs");
    }
}
static void testPerChannelAutoEq() {
    std::printf("[11] Csatornánkénti auto-EQ (T1–T4): eltérő L/R módusok, normalizálás, közös preamp, recompute\n");

    auto runBoth = [](FakeWorld& w, MeasurementSession& s, const MeasureConfig& cfg) -> std::string {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "both mérés elindul (%s)", err.c_str());
        std::string res = waitFor(w, s, "measurement_result", 20.0);
        CHECK(!res.empty(), "both mérési eredmény érkezett");
        return res;
    };

    // T1: bal +8 dB @ 60 Hz, jobb +8 dB @ 90 Hz -> bands_left vág ~60 Hz és nem ~90 Hz, bands_right fordítva
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 60.0f, +8.0f, 4.0f } };
        w.roomR.acousticFilters = { { 1, 90.0f, +8.0f, 4.0f } };
        MeasurementSession s(fakeDeps(w));

        MeasureConfig cfg;
        cfg.channel = "both";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 12;

        const std::string res = runBoth(w, s, cfg);
        CHECK(res.find("\"bands_left\":[") != std::string::npos, "T1: bands_left mező jelen van");
        CHECK(res.find("\"bands_right\":[") != std::string::npos, "T1: bands_right mező jelen van");
        CHECK(res.find("\"skipped_dips_left\":[") != std::string::npos, "T1: skipped_dips_left mező jelen van");
        CHECK(res.find("\"skipped_dips_right\":[") != std::string::npos, "T1: skipped_dips_right mező jelen van");
        CHECK(!std::isnan(jsonNum(res, "speaker_low_cutoff_left_hz")), "T1: speaker_low_cutoff_left_hz jelen van");
        CHECK(!std::isnan(jsonNum(res, "speaker_low_cutoff_right_hz")), "T1: speaker_low_cutoff_right_hz jelen van");
        CHECK(!std::isnan(jsonNum(res, "lr_level_diff_db")), "T1: lr_level_diff_db jelen van");

        const auto bL = jsonBandArr(res, "bands_left");
        const auto bR = jsonBandArr(res, "bands_right");
        const auto bC = jsonBandArr(res, "bands");
        CHECK(!bL.empty() && !bR.empty() && !bC.empty(), "T1: bands_left (%zu), bands_right (%zu) és bands (%zu) nem üres",
              bL.size(), bR.size(), bC.size());

        bool lCut60 = false, lCut90 = false, rCut90 = false, rCut60 = false;
        for (const auto& b : bL) {
            if (std::fabs(b.freq - 60.0f) < 10.0f && b.gainDb < -3.0f) lCut60 = true;
            if (std::fabs(b.freq - 90.0f) < 12.0f && b.gainDb < -2.0f) lCut90 = true;
        }
        for (const auto& b : bR) {
            if (std::fabs(b.freq - 90.0f) < 10.0f && b.gainDb < -3.0f) rCut90 = true;
            if (std::fabs(b.freq - 60.0f) < 12.0f && b.gainDb < -2.0f) rCut60 = true;
        }
        std::printf("   -> T1: L(60=%d, 90=%d), R(90=%d, 60=%d)\n", lCut60, lCut90, rCut90, rCut60);
        CHECK(lCut60 && !lCut90, "T1: bands_left vág ~60 Hz-en és nem vág ~90 Hz-en");
        CHECK(rCut90 && !rCut60, "T1: bands_right vág ~90 Hz-en és nem vág ~60 Hz-en");

        // T4: measurement_recompute után a csatornánkénti sávok is a csúszkákhoz igazodnak
        const float eqL35Before = evalBandsAt(bL, 35.0f);
        const float eqR35Before = evalBandsAt(bR, 35.0f);
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        MeasureConfig cfg2 = cfg;
        cfg2.targetType = "room_balanced";
        cfg2.customTargetParams = true;
        cfg2.targetBassDb = 6.0f;
        cfg2.targetTrebleDb = -3.0f;
        cfg2.targetKneeHz = 180.0f;
        std::string rerr;
        CHECK(s.recompute(cfg2, rerr), "T4: recompute sikeres (%s)", rerr.c_str());
        const std::string resRec = waitFor(w, s, "measurement_result", 3.0);
        CHECK(!resRec.empty() && resRec.find("\"recomputed\":true") != std::string::npos, "T4: recompute eredmény érkezett");
        const auto bL2 = jsonBandArr(resRec, "bands_left");
        const auto bR2 = jsonBandArr(resRec, "bands_right");
        const float eqL35After = evalBandsAt(bL2, 35.0f);
        const float eqR35After = evalBandsAt(bR2, 35.0f);
        const float eqL60After = evalBandsAt(bL2, 60.0f);
        const float eqR60After = evalBandsAt(bR2, 60.0f);
        std::printf("   -> T4: 35 Hz L %+.2f->%+.2f dB, R %+.2f->%+.2f dB; 60 Hz L %+.2f vs R %+.2f dB\n",
                    eqL35Before, eqL35After, eqR35Before, eqR35After, eqL60After, eqR60After);
        CHECK(eqL35After > eqL35Before + 1.5f, "T4: recompute frissíti bands_left sávokat a mély csúszkához");
        CHECK(eqR35After > eqR35Before + 1.5f, "T4: recompute frissíti bands_right sávokat a mély csúszkához");
        CHECK(eqL60After < eqR60After - 3.0f, "T4: recompute megőrzi a bal/jobb csatornák eltérését");
    }

    // T2: a jobb csatorna széles sávban +2 dB-lel hangosabb, egyébként azonos
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 70.0f, +6.0f, 3.5f } };
        w.roomR.acousticFilters = { { 1, 70.0f, +6.0f, 3.5f } };
        w.gainL = 1.0f;
        w.gainR = std::pow(10.0f, 2.0f / 20.0f); // +2.0 dB széles sávban a jobb oldalon
        MeasurementSession s(fakeDeps(w));

        MeasureConfig cfg;
        cfg.channel = "both";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 12;

        const std::string res = runBoth(w, s, cfg);
        const double diffDb = jsonNum(res, "lr_level_diff_db");
        const auto freqs = jsonArr(res, "freqs");
        const auto bL = jsonBandArr(res, "bands_left");
        const auto bR = jsonBandArr(res, "bands_right");

        double maxLrEqDiff = 0.0;
        double sumMidL = 0.0, sumMidR = 0.0;
        int cntMid = 0;
        for (double f : freqs) {
            const float eL = evalBandsAt(bL, static_cast<float>(f));
            const float eR = evalBandsAt(bR, static_cast<float>(f));
            if (f >= 30.0 && f <= 16000.0) maxLrEqDiff = std::max(maxLrEqDiff, static_cast<double>(std::fabs(eL - eR)));
            if (f >= 300.0 && f <= 3000.0) { sumMidL += eL; sumMidR += eR; ++cntMid; }
        }
        const double meanMidL = cntMid > 0 ? sumMidL / cntMid : 0.0;
        const double meanMidR = cntMid > 0 ? sumMidR / cntMid : 0.0;
        std::printf("   -> T2: lr_level_diff_db=%+.2f dB, max|eqL-eqR|=%.2f dB, középátlag L=%+.2f / R=%+.2f dB\n",
                    diffDb, maxLrEqDiff, meanMidL, meanMidR);
        CHECK(!std::isnan(diffDb) && std::fabs(diffDb - 2.0) < 0.35,
              "T2: lr_level_diff_db ≈ +2.0 dB (mért: %.2f)", diffDb);
        CHECK(maxLrEqDiff < 0.8, "T2: a két sávkészlet (közel) azonos (max eltérés: %.2f dB)", maxLrEqDiff);
        CHECK(std::fabs(meanMidL) < 0.35 && std::fabs(meanMidR) < 0.35,
              "T2: nincs szélessávú szintkiegyenlítő sáv (L=%.2f, R=%.2f dB)", meanMidL, meanMidR);
    }

    // T3: közös preamp = a két csatorna összegzett pozitív csúcsa közül a nagyobb, negatív előjellel
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 100.0f, -6.0f, 0.9f } }; // széles mélyedés -> ~+3 dB emelés L-en
        w.roomR.acousticFilters = { { 1, 80.0f, +6.0f, 4.0f } };  // csak kiemelés -> 0 dB emelés R-en
        MeasurementSession s(fakeDeps(w));

        MeasureConfig cfg;
        cfg.channel = "both";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 12;

        const std::string res = runBoth(w, s, cfg);
        const auto freqs = jsonArr(res, "freqs");
        const auto bL = jsonBandArr(res, "bands_left");
        const auto bR = jsonBandArr(res, "bands_right");
        float maxPosL = 0.0f, maxPosR = 0.0f;
        for (double f : freqs) {
            maxPosL = std::max(maxPosL, evalBandsAt(bL, static_cast<float>(f)));
            maxPosR = std::max(maxPosR, evalBandsAt(bR, static_cast<float>(f)));
        }
        const double recPreamp = jsonNum(res, "recommended_preamp_db");
        const double expected = -static_cast<double>(std::max(maxPosL, maxPosR));
        std::printf("   -> T3: maxPosL=%+.2f dB, maxPosR=%+.2f dB, recommended_preamp_db=%+.2f dB (várt %+.2f)\n",
                    maxPosL, maxPosR, recPreamp, expected);
        CHECK(maxPosL > 2.0f && maxPosR < 0.3f, "T3: bal csatornán érdemi emelés, jobbon ~0 (L=%.2f, R=%.2f)", maxPosL, maxPosR);
        CHECK(!std::isnan(recPreamp) && std::fabs(recPreamp - expected) < 0.15,
              "T3: közös preamp = -max(peakL, peakR) (kapott: %.2f, várt: %.2f)", recPreamp, expected);
    }
}

// ---- R0: az impulzusválasz megtartása ----

/** A paritástesztek felvétele: 0,6 s csend, a sweep, a szintetikus szoba (mint az [5] tesztben). */
static std::vector<float> r0Recording(const MeasureConfig& cfg, uint32_t sr, const SyntheticRoom& room) {
    const float amp = std::pow(10.0f, cfg.levelDb / 20.0f);
    auto sweep = generateLogSweep(cfg.startFreq, cfg.endFreq, cfg.durationSec, sr, amp);
    std::vector<float> in(static_cast<size_t>(0.6 * sr), 0.0f);
    in.insert(in.end(), sweep.begin(), sweep.end());
    return room.simulateResponse(in, sr);
}

static bool sameFloats(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

static bool sameCurve(const std::vector<FreqPoint>& a, const std::vector<FreqPoint>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::memcmp(&a[i].freq, &b[i].freq, 4) != 0 || std::memcmp(&a[i].magDb, &b[i].magDb, 4) != 0) return false;
    return true;
}

static void testR0Parity() {
    std::printf("[12] R0 paritás: a görbék és a sávok az aranyértékkel (2026-12-21, elő-rész) azonosak; a keepIr nem változtat\n");
    const uint32_t sr = 48000;
    // A görbéknél a módosítás előtti (1d68577) kód kimenete (WSL, g++ 15.2, -O2): minden 10. görbepont. Tűrés 1e-3 dB,
    // mert a libm az utolsó jegyekben platformonként eltérhet.
    // 2026-12-21 (elő-rész, deconvPreMs): a csúcs előtti rész 5 ms helyett 100 ms, ezért a basszus (az első 8 pont,
    // 20–~200 Hz) szándékosan kb. +0,36…+0,4 dB-lel feljebb került: a régi érték a levágás okozta hiba volt (a sík
    // hurok ezt méri, [13a]). A 200 Hz feletti pontok 0,007 dB-en belül a régiek. A sávok és az előerősítés emiatt
    // változtak (a 0/0 eset első sávja 44,9 Hz −5,45 dB Q 5,31 helyett −5,67 dB Q 5,01).
    static const float goldCurve[2][24] = {
        {0.45977366f,0.180684209f,0.935110688f,4.42614412f,0.207064271f,-0.769833207f,-4.36149597f,-1.65327668f,-0.406160355f,
         -0.139489174f,-0.0495772362f,-0.0131826401f,0.00632512569f,0.0167651176f,0.0206532478f,0.0189409256f,0.0139795542f,
         0.0040166378f,-0.0673947334f,-0.258136749f,-0.787605762f,-1.75538063f,-2.59438801f,-2.91884398f},
        {0.459852934f,0.180763483f,0.935189962f,4.42622328f,0.207143545f,-0.769753933f,-4.36141682f,-1.65319741f,-0.40608108f,
         -0.1394099f,-0.049497962f,-0.0129648447f,0.00611329079f,0.0165630579f,0.0195994377f,0.0204926729f,0.0167571306f,
         0.000184893608f,-0.065128684f,-0.2600317f,-0.793186903f,-1.75358117f,-2.58955479f,-2.91792846f},
    };
    static const std::vector<AutoEqBand> goldBands[2] = {
        {{1,44.9256554f,-5.6710515f,7.32906771f},{1,106.921112f,3.0f,2.26770043f},{1,20000.0f,2.5f,0.943404198f},
         {1,13344.3613f,0.793609619f,0.917164028f},{1,92.5341339f,-0.864920855f,3.28734708f},{1,116.605858f,0.573485255f,2.19085097f},
         {1,46.2430763f,-0.484332502f,4.11939955f},{1,20.0f,-0.363650113f,10.0f}},
        {{1,44.9256554f,-3.22784996f,10.0f},{1,28.2916069f,3.0f,1.65071654f},{1,138.686493f,1.90412498f,1.22110403f},
         {1,46.2430763f,-1.30906141f,7.13428116f},{1,4714.27539f,-1.32437837f,0.40357849f},{1,179.889114f,-0.708265066f,2.11689568f},
         {1,42.4023399f,-0.502818584f,10.0f},{1,11548.7842f,0.491298854f,0.915344536f},{1,151.248505f,0.402131677f,0.597018123f},
         {1,226.685272f,-0.387618989f,1.03274655f}},
    };
    // A sávok aranyértéke 2026-12-18 (M1) óta az M1-es kód kimenete: a vágás Q-ja a rácspontok közt interpolált
    // félérték-szélességből jön, és a vágás legfeljebb a simított többlet (300 Hz fölött legfeljebb 4 dB). Ezért a sávok
    // a régi (1d68577) kódéhoz képest szándékosan változtak; pl. a 0/0 eset első sávja 44,9 Hz -5,67 dB Q 4,32 helyett
    // -5,45 dB Q 5,31, és az 1/1 esetben az előerősítés -3,00 helyett -2,99 dB. A görbék aranyértéke 2026-12-21-ig változatlan volt (lásd fent: elő-rész). Az R0
    // célja (a keepIr semmit nem változtat) a keep=0 és a keep=1 eredmény bitre azonos voltának ellenőrzésével is megmarad.
    // 2026-12-22 (W1): a javaslat a motor harangképletével számol, ezért a sávok aranyértéke újra változott; a görbéké
    // nem. Az első sáv frekvenciája és erősítése ugyanaz, a Q-ja a régi Q (5,010) átszámítva a motor Q-jára (7,329,
    // bellQRbjToEngine); a későbbi, kis sávok a pontosabban számolt maradékból adódnak. Az előerősítés a 0/0 esetben
    // -3,00 helyett -2,99 dB (az emelési korlát 0,01 dB-es tartaléka).
    static const float goldPreamp[2] = { -2.98992491f, -2.94787955f };
    std::vector<AutoEqBand> gotBands[2][2];
    float gotPreamp[2][2] = {};
    for (int sc = 0; sc < 2; ++sc) {
        for (int keep = 0; keep < 2; ++keep) {
            MeasureConfig cfg;
            cfg.levelDb = -20.0f;
            cfg.durationSec = 3.0f;
            cfg.smoothingFraction = sc == 0 ? 12 : -1;
            cfg.targetType = sc == 0 ? "flat" : "room_balanced";
            cfg.keepIr = keep == 1;
            SyntheticRoom room;
            room.noiseLevel = 0.0002f;
            cfg.noiseRms = 0.0002f / std::sqrt(3.0f);
            MeasurementManager mgr;
            MeasureResult r = mgr.processMeasurement(cfg, sr, r0Recording(cfg, sr, room));
            CHECK(r.success && r.smoothedResponse.size() == 240, "paritás %d/%d: sikeres, 240 pont", sc, keep);
            CHECK(std::fabs(r.measuredDelayMs - 615.001587f) < 1e-3f, "paritás: érkezés %.6f ms", r.measuredDelayMs);
            for (int i = 0; i < 24; ++i)
                CHECK(std::fabs(r.smoothedResponse[static_cast<size_t>(i) * 10].magDb - goldCurve[sc][i]) < 1e-3f,
                      "paritás %d/%d: a görbe %d. pontja %.6f (régi: %.6f)", sc, keep, i * 10,
                      r.smoothedResponse[static_cast<size_t>(i) * 10].magDb, goldCurve[sc][i]);
            gotBands[sc][keep] = r.correctionBands;
            gotPreamp[sc][keep] = r.recommendedPreampDb;
            CHECK(keep == 1 ? !r.longIr.empty() : r.longIr.empty(), "a hosszú IR csak keepIr esetén van meg");
        }
        // keepIr: a sávok és az előerősítés bitre azonosak
        const auto& b0 = gotBands[sc][0];
        const auto& b1 = gotBands[sc][1];
        bool same = b0.size() == b1.size() && std::memcmp(&gotPreamp[sc][0], &gotPreamp[sc][1], sizeof(float)) == 0;
        for (size_t i = 0; same && i < b0.size(); ++i) {
            same = b0[i].type == b1[i].type && std::memcmp(&b0[i].freq, &b1[i].freq, sizeof(float)) == 0 &&
                   std::memcmp(&b0[i].gainDb, &b1[i].gainDb, sizeof(float)) == 0 && std::memcmp(&b0[i].q, &b1[i].q, sizeof(float)) == 0;
        }
        CHECK(same, "paritás %d: a keepIr nélküli és a keepIr-es sávok és előerősítés bitre azonosak", sc);
    }
    // Aranyérték: eltérésnél a mostani kimenetet C++ formában kiírja (az aranyérték frissítéséhez), utána bukik
    bool goldOk = true;
    for (int sc = 0; sc < 2; ++sc) {
        const auto& a = gotBands[sc][0];
        goldOk = goldOk && a.size() == goldBands[sc].size() && std::fabs(gotPreamp[sc][0] - goldPreamp[sc]) < 1e-3f;
        for (size_t i = 0; goldOk && i < a.size(); ++i) {
            const auto& g = goldBands[sc][i];
            goldOk = a[i].type == g.type && std::fabs(a[i].freq - g.freq) < 1e-3f * g.freq &&
                     std::fabs(a[i].gainDb - g.gainDb) < 1e-3f && std::fabs(a[i].q - g.q) < 1e-3f;
        }
    }
    if (!goldOk) {
        for (int sc = 0; sc < 2; ++sc) {
            std::printf("   ARANY sc=%d előerősítés %.9gf, sávok:", sc, gotPreamp[sc][0]);
            for (const auto& b : gotBands[sc][0]) std::printf(" {%d,%.9gf,%.9gf,%.9gf},", b.type, b.freq, b.gainDb, b.q);
            std::printf("\n");
        }
    }
    CHECK(std::fabs(gotBands[0][0][0].q - bellQRbjToEngine(5.01035976, -5.6710515)) < 1e-3,
          "paritás: az első sáv Q-ja a W1 előtti Q átszámítva (%.4f)", gotBands[0][0][0].q);
    CHECK(goldOk, "paritás: a sávok és az előerősítés az aranyértékkel egyeznek (a mostani kimenet fent, ARANY sorok)");

    // A 300 ms-os ablakos szelet: régi értékek, és ugyanabban a buildben a hosszú IR kérése bitre nem változtatja
    MeasureConfig cfg;
    cfg.levelDb = -20.0f;
    cfg.durationSec = 3.0f;
    SyntheticRoom room;
    room.noiseLevel = 0.0002f;
    const auto rec = r0Recording(cfg, sr, room);
    const auto inv = generateInverseFilter(cfg.startFreq, cfg.endFreq, cfg.durationSec, sr, std::pow(10.0f, -1.0f));
    const FarinaResult f0 = farinaDeconvolve(rec, inv, sr);
    const FarinaResult f1 = farinaDeconvolve(rec, inv, sr, 5.0, 300.0, true);
    CHECK(f0.ir.size() == 14640 && f0.peakInIr == 240, "a szelet hossza és csúcsa a régi (%zu, %zu)", f0.ir.size(), f0.peakInIr);
    CHECK(std::fabs(f0.arrivalSamples - 29520.076) < 1e-3, "érkezés a régi: %.6f", f0.arrivalSamples);
    static const float goldIr[] = { -0.0f, -0.000835981569f, -0.000457998598f, -0.000204785392f, -0.000151023618f,
        -0.000183933327f, -0.000100310375f, 3.08951057e-05f, -1.22052472e-06f, -1.76395952e-05f, 3.03540073e-05f,
        3.2339608e-06f, -2.6880632e-06f, 4.85265036e-06f, -3.99347016e-07f };
    for (size_t i = 0; i < sizeof(goldIr) / sizeof(goldIr[0]); ++i)
        CHECK(std::fabs(f0.ir[i * 997] - goldIr[i]) < 1e-7f + 1e-4f * std::fabs(goldIr[i]), "a szelet %zu. mintája a régi", i * 997);
    CHECK(sameFloats(f0.ir, f1.ir) && f0.peakInIr == f1.peakInIr && f0.arrivalSamples == f1.arrivalSamples &&
              f0.peakValue == f1.peakValue && f0.snrDb == f1.snrDb,
          "wantLong = true mellett a 300 ms-os szelet bitre azonos");
    CHECK(f0.longIr.empty() && !f1.longIr.empty(), "a hosszú IR csak kérésre készül");

    // analyzeRecording keepIr nélkül és vele: a nyers és a simított görbe bitre azonos
    MeasureConfig c0;
    c0.levelDb = -20.0f;
    c0.durationSec = 3.0f;
    c0.noiseRms = 0.0002f / std::sqrt(3.0f);
    MeasureConfig c1 = c0;
    c1.keepIr = true;
    MeasurementManager mgr;
    const MeasureResult a0 = mgr.analyzeRecording(c0, sr, rec), a1 = mgr.analyzeRecording(c1, sr, rec);
    CHECK(a0.success && a1.success && sameCurve(a0.rawResponse, a1.rawResponse) &&
              sameCurve(a0.smoothedResponse, a1.smoothedResponse) && a0.measuredDelayMs == a1.measuredDelayMs &&
              a0.snrDb == a1.snrDb,
          "analyzeRecording: keepIr be / ki mellett a görbék bitre azonosak");
    std::printf("   -> 2 forgatókönyv × keepIr be/ki: görbe (24 pont) és %zu + %zu sáv a régivel egyezik; szelet bitre azonos\n",
                goldBands[0].size(), goldBands[1].size());
}

/**
 * Elő-rész (L0b, 2026-12-21): sík hurokban a mért basszus 25–250 Hz-en ±0,1 dB-en belül van (a régi 5 / 10 ms-os
 * elő-résszel 3 s-os sweepnél 20–260 Hz-en −0,49 dB-ig ment). A módusos szobán az analitikus menethez mért hibát
 * csak kiírja. Rövid sweepnél (1 s) az elő-rész a 2. harmonikus miatt rövidebb (deconvPreMs).
 */
static void testPreRollFlatLoop() {
    std::printf("[13a] Elő-rész: sík hurokban a basszus ±0,1 dB-en belül (25–250 Hz), az elő-rész a sweephez igazodik\n");
    const uint32_t sr = 48000;
    // A csúcs előtti rész: 3 s-os sweepnél 100 ms, 1 s-osnál 45,6 ms, 0,5 s-osnál 22,8 ms; legalább a régi érték
    CHECK(std::fabs(deconvPreMs(3.0, 10.0, 20000.0, 5.0) - 100.0) < 1e-9, "3 s: 100 ms");
    CHECK(std::fabs(deconvPreMs(1.0, 10.0, 20000.0, 5.0) - 500.0 * std::log(2.0) / std::log(2000.0)) < 1e-9, "1 s: 45,6 ms");
    CHECK(std::fabs(deconvPreMs(0.1, 10.0, 20000.0, kLongIrPreMs) - kLongIrPreMs) < 1e-12, "rövid sweep: legalább a régi");
    CHECK(deconvPreMs(0.0, 10.0, 20000.0, 5.0) == 5.0 && deconvPreMs(3.0, 0.0, 20000.0, 5.0) == 5.0 &&
              deconvPreMs(3.0, 100.0, 50.0, 5.0) == 5.0,
          "rossz bemenetnél a legkisebb érték");

    auto flatRun = [&](float sec, double& maxDev, double& at) {
        MeasureConfig cfg;
        cfg.levelDb = -20.0f;
        cfg.durationSec = sec;
        cfg.keepIr = true;
        cfg.noiseRms = 0.0001f / std::sqrt(3.0f);
        SyntheticRoom room;
        room.acousticFilters.clear();
        room.noiseLevel = 0.0001f;
        MeasurementManager mgr;
        const MeasureResult r = mgr.analyzeRecording(cfg, sr, r0Recording(cfg, sr, room));
        CHECK(r.success && !r.rawResponse.empty(), "sík hurok %.1f s: sikeres", sec);
        maxDev = 0.0;
        at = 0.0;
        for (const auto& p : r.rawResponse) {
            if (p.freq < 25.0f || p.freq > 250.0f) continue;
            if (std::fabs(p.magDb) > maxDev) { maxDev = std::fabs(p.magDb); at = p.freq; }
        }
        const double preMs = deconvPreMs(sec, cfg.startFreq, cfg.endFreq, kLongIrPreMs);
        CHECK(std::fabs(r.longIrPeak - preMs * 0.001 * sr) <= 1.0, "%.1f s: a csúcs a hosszú IR-ben %.1f ms-nál (%.2f)",
              sec, preMs, r.longIrPeak);
        CHECK(r.longIrPre == static_cast<size_t>(std::lround(preMs * 0.001 * sr)), "%.1f s: a tárolt elő-rész %zu minta",
              sec, r.longIrPre);
    };
    double d3 = 0.0, f3 = 0.0, d1 = 0.0, f1 = 0.0;
    flatRun(3.0f, d3, f3);
    flatRun(1.0f, d1, f1);
    std::printf("   -> sík hurok, 25–250 Hz legnagyobb eltérés: 3 s: %.3f dB (%.1f Hz), 1 s: %.3f dB (%.1f Hz)\n", d3, f3, d1, f1);
    CHECK(d3 <= 0.1, "3 s-os sweep: a basszus ±0,1 dB-en belül (%.3f dB, %.1f Hz)", d3, f3);
    // 1 s-nál a maradék (kb. 0,5 dB 25 Hz-en) a rövid sweep sávszél-hullámzása és a rövidebb elő-rész; a régi kód
    // ugyanitt 20–40 Hz-en −0,92 dB-ig ment (L0b mérés)
    CHECK(d1 <= 0.6, "1 s-os sweep: a basszus ±0,6 dB-en belül (%.3f dB, %.1f Hz)", d1, f1);

    // Módusos szoba (45 Hz +6 dB Q5, 120 Hz −5 dB Q3): eltérés az analitikus menettől (csak kiírás; a rács a
    // calculateFrequencyResponse sávátlaga, ezért a keskeny módusnál a pontos érték nem összevethető)
    MeasureConfig cfg;
    cfg.levelDb = -20.0f;
    cfg.durationSec = 3.0f;
    cfg.noiseRms = 0.0001f / std::sqrt(3.0f);
    SyntheticRoom room;
    room.noiseLevel = 0.0001f;
    MeasurementManager mgr;
    const MeasureResult r = mgr.analyzeRecording(cfg, sr, r0Recording(cfg, sr, room));
    CHECK(r.success, "módusos szoba: sikeres");
    double worst = 0.0, worstF = 0.0;
    for (const auto& p : r.rawResponse) {
        if (p.freq < 25.0f || p.freq > 250.0f) continue;
        float ref = 0.0f;
        for (const auto& b : room.acousticFilters) ref += roomFilterDb(b, p.freq);
        if (std::fabs(p.magDb - ref) > worst) { worst = std::fabs(p.magDb - ref); worstF = p.freq; }
    }
    std::printf("   -> módusos szoba, 25–250 Hz: legnagyobb eltérés az analitikus menettől %.3f dB (%.1f Hz)\n", worst, worstF);
}

static double energyBetween(const std::vector<float>& ir, size_t a, size_t b) {
    double e = 0.0;
    for (size_t i = a; i < b && i < ir.size(); ++i) e += static_cast<double>(ir[i]) * ir[i];
    return e;
}

static void testR0LongIrAndReverbRoom() {
    std::printf("[13] R0 hosszú IR zengő szintetikus szobán: csúcs a beállított késésnél, ablak nélküli lecsengés\n");
    const uint32_t sr = 48000;
    MeasureConfig cfg;
    cfg.levelDb = -20.0f;
    cfg.durationSec = 3.0f;
    cfg.keepIr = true;
    cfg.noiseRms = 0.0001f / std::sqrt(3.0f);
    SyntheticRoom room;
    room.delayMs = 15.0f;
    room.noiseLevel = 0.0001f;
    room.reverbBands = { { 1000.0f, 0.5f, -10.0f } };   // 1 kHz-es oktávsáv, T60 = 0,5 s
    room.reflections = { { 4.0f, 0.3f } };
    const auto rec = r0Recording(cfg, sr, room);
    MeasurementManager mgr;
    const MeasureResult r = mgr.analyzeRecording(cfg, sr, rec);
    CHECK(r.success && !r.longIr.empty(), "a zengő szoba mérése sikeres, a hosszú IR megvan (%s: %s)", r.errorCode.c_str(),
          r.errorMessage.c_str());
    // A beállított késés: 0,6 s csend + 15 ms = 29 520 minta a felvétel elejétől
    const double arrival = r.measuredDelayMs * sr / 1000.0;
    CHECK(std::fabs(arrival - 29520.0) <= 1.0, "az érkezés ±1 mintán belül: %.3f (várt: 29520)", arrival);
    const size_t pk = static_cast<size_t>(std::lround(r.longIrPeak));
    // 3 s-os sweepnél az elő-rész 100 ms (deconvPreMs; 2026-12-21 előtt 10 ms)
    CHECK(std::fabs(r.longIrPeak - 4800.0) <= 1.0, "a csúcs a hosszú IR-ben 100 ms-nál (±1 minta): %.3f", r.longIrPeak);
    float mx = 0.0f;
    size_t mi = 0;
    for (size_t i = 0; i < r.longIr.size(); ++i) if (std::fabs(r.longIr[i]) > mx) { mx = std::fabs(r.longIr[i]); mi = i; }
    CHECK(mi == pk, "a hosszú IR legnagyobb mintája a csúcsnál (%zu / %zu)", mi, pk);
    // Hossz: a felvétel vége (a sweep után ~1 s lecsengés), jóval hosszabb a 300 ms-os szeletnél
    CHECK(r.longIr.size() > static_cast<size_t>(0.9 * sr), "a hosszú IR hossza %.2f s", static_cast<double>(r.longIr.size()) / sr);
    // A korai visszaverődés 4 ms-nál látszik
    const size_t refl = pk + 192;
    float rm = 0.0f;
    for (size_t i = refl - 3; i <= refl + 3; ++i) rm = std::max(rm, std::fabs(r.longIr[i]));
    CHECK(rm > 0.15f * mx, "a 4 ms-os visszaverődés látszik (%.3f a csúcs arányában)", rm / mx);
    // Lecsengés: 100–200 ms és 300–400 ms közti energia aránya T60 = 0,5 s mellett 60·0,2/0,5 = 24 dB
    const double e1 = energyBetween(r.longIr, pk + sr / 10, pk + sr / 5);
    const double e2 = energyBetween(r.longIr, pk + 3 * sr / 10, pk + 2 * sr / 5);
    const double dropDb = 10.0 * std::log10(e1 / std::max(e2, 1e-30));
    std::printf("   -> érkezés %.3f minta, csúcs %.3f, hossz %.2f s, lecsengés 0,2 s alatt %.1f dB (várt: 24)\n", arrival,
                r.longIrPeak, static_cast<double>(r.longIr.size()) / sr, dropDb);
    CHECK(e2 > 0.0 && std::fabs(dropDb - 24.0) < 3.0, "a farok a beállított T60 szerint cseng le: %.1f dB", dropDb);
    // Zengés nélkül a szimulátor kimenete a régi (a zengés opciója alapból ki)
    SyntheticRoom plain;
    const auto a = plain.simulateResponse(std::vector<float>(1000, 0.1f), sr);
    CHECK(a.size() == 1000 + 720 + sr, "zengés nélkül a kimenet hossza a régi");
}

/** RBJ peaking biquad analitikus átvitele (a teszt saját képlete, az Audio EQ Cookbook szerint). */
static std::complex<double> peakingResponse(double f0, double gainDb, double q, double f, double fs) {
    const double w0 = 2.0 * M_PI * f0 / fs, alpha = std::sin(w0) / (2.0 * q), A = std::pow(10.0, gainDb / 40.0);
    const double b0 = 1 + alpha * A, b1 = -2 * std::cos(w0), b2 = 1 - alpha * A;
    const double a0 = 1 + alpha / A, a1 = -2 * std::cos(w0), a2 = 1 - alpha / A;
    const std::complex<double> z1 = std::polar(1.0, -2.0 * M_PI * f / fs), z2 = z1 * z1;
    return (b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2);
}

static double wrapDeg(double d) {
    while (d > 180.0) d -= 360.0;
    while (d < -180.0) d += 360.0;
    return d;
}

static void testR0ComplexResponse() {
    std::printf("[14] R0 komplex frekvenciamenet: késés-eltávolítás, fázis, kibontás, ismert biquad\n");
    const uint32_t sr = 48000;
    // (a) Dirac egész késéssel: a késés levonása után 0 fok és sík amplitúdó
    std::vector<float> d(48000, 0.0f);
    d[1000] = 1.0f;
    ComplexResponse c = computeComplexResponse(d, 1000.0, sr);
    CHECK(c.ok && c.freq.size() > 500 && c.freq.front() == 10.0f && c.freq.back() <= 20000.0f,
          "1/48 oktávos rács 10 Hz – 20 kHz (%zu pont)", c.freq.size());
    double maxPh = 0.0, maxDb = 0.0;
    for (size_t i = 0; i < c.freq.size(); ++i) {
        maxPh = std::max(maxPh, std::fabs(static_cast<double>(c.phaseDeg[i])));
        maxDb = std::max(maxDb, std::fabs(static_cast<double>(c.magDb[i])));
    }
    CHECK(maxPh < 0.5 && maxDb < 0.01, "Dirac: fázis %.3f°, amplitúdó %.4f dB", maxPh, maxDb);
    // (b) Tört késés (Hann-ablakos sinc, 1000,3 minta): a levont tört késés után a fázis ~0 (15 kHz-ig)
    std::vector<float> fd(48000, 0.0f);
    for (int k = -128; k <= 128; ++k) {
        const double x = k - 0.3;
        const double s = std::fabs(x) < 1e-12 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
        const double w = 0.5 * (1.0 + std::cos(M_PI * x / 129.0));
        fd[static_cast<size_t>(1000 + k)] = static_cast<float>(s * w);
    }
    c = computeComplexResponse(fd, 1000.3, sr);
    maxPh = 0.0;
    for (size_t i = 0; i < c.freq.size(); ++i)
        if (c.freq[i] <= 15000.0f) maxPh = std::max(maxPh, std::fabs(static_cast<double>(c.phaseDeg[i])));
    CHECK(maxPh < 1.0, "tört késés (0,3 minta) levonva: fázis legfeljebb %.3f°", maxPh);
    // (c) Késés levonás nélkül: a kibontott fázis −360·f·τ/fs (10 minta, 10 kHz-en −750°)
    std::vector<float> dl(4096, 0.0f);
    dl[10] = 1.0f;
    c = computeComplexResponse(dl, 0.0, sr);
    double worst = 0.0;
    for (size_t i = 0; i < c.freq.size(); ++i) {
        const double expect = -360.0 * c.freq[i] * 10.0 / sr;
        worst = std::max(worst, std::fabs(c.phaseUnwrappedDeg[i] - expect));
        CHECK(std::fabs(wrapDeg(c.phaseDeg[i] - c.phaseUnwrappedDeg[i])) < 1e-3, "a burkolt és a kibontott fázis 360°-ban egyezik");
    }
    CHECK(worst < 1.0, "kibontott fázis: legnagyobb eltérés %.3f° (10 minta késés)", worst);
    // (d) Ismert peaking biquad (100 Hz, +6 dB, Q 2) a szimulátorból: amplitúdó és fázis az analitikushoz
    SyntheticRoom room;
    room.delayMs = 0.0f;
    room.noiseLevel = 0.0f;
    room.acousticFilters = { { 1, 100.0f, 6.0f, 2.0f } };
    std::vector<float> in(96000, 0.0f);
    in[2000] = 1.0f;
    const auto h = room.simulateResponse(in, sr);
    c = computeComplexResponse(h, 2000.0, sr);
    double ref = 0.0;
    int refN = 0;
    for (size_t i = 0; i < c.freq.size(); ++i)
        if (c.freq[i] >= 300.0f && c.freq[i] <= 3000.0f) { ref += 20.0 * std::log10(std::abs(peakingResponse(100, 6, 2, c.freq[i], sr))); ++refN; }
    ref /= refN;
    double wDb = 0.0, wPh = 0.0;
    for (size_t i = 0; i < c.freq.size(); ++i) {
        if (c.freq[i] < 20.0f) continue;
        const auto H = peakingResponse(100, 6, 2, c.freq[i], sr);
        wDb = std::max(wDb, std::fabs(c.magDb[i] - (20.0 * std::log10(std::abs(H)) - ref)));
        wPh = std::max(wPh, std::fabs(wrapDeg(c.phaseDeg[i] - std::arg(H) * 180.0 / M_PI)));
    }
    std::printf("   -> Dirac 0°, tört késés %.2f°, biquad: amplitúdó ±%.3f dB, fázis ±%.3f°\n", maxPh, wDb, wPh);
    CHECK(wDb < 0.1 && wPh < 1.0, "biquad: amplitúdó %.3f dB, fázis %.3f° eltérés (20 Hz – 20 kHz)", wDb, wPh);
}

static void testR0IrStoreAndFrames() {
    std::printf("[15] R0 IR mentése: bitre azonos visszaolvasás, AEIR keret, tartalom-azonosító, sorszám ütközésnél\n");
    using namespace ee_analyzer;
    // A tartalom-azonosító ugyanaz, mint a felületé (gui5 computeIrContentId; az értékek a TS kódból)
    IrData t1;
    t1.sampleRate = 48000;
    t1.left = { 0.5f, -0.25f, 0.001f, 0.0f, 1.0f };
    CHECK(irContentId(t1) == "9d53631ed5a2b3a8", "azonosító (mono) = a felületé: %s", irContentId(t1).c_str());
    IrData t2;
    t2.sampleRate = 44100;
    t2.left = { 0.5f, -0.25f };
    t2.right = { 1.0f, 2.0f };
    CHECK(irContentId(t2) == "78be3023780bd0d7", "azonosító (sztereó) = a felületé: %s", irContentId(t2).c_str());

    // Valódi mért hosszú IR (zengő szobán), bitre azonos visszaolvasás a tár formátumán és az AEIR kereten át
    const uint32_t sr = 48000;
    MeasureConfig cfg;
    cfg.levelDb = -20.0f;
    cfg.durationSec = 2.0f;
    cfg.keepIr = true;
    SyntheticRoom room;
    room.noiseLevel = 0.0001f;
    room.reverbBands = { { 250.0f, 0.6f, -12.0f }, { 2000.0f, 0.4f, -12.0f } };
    MeasurementManager mgr;
    const MeasureResult r = mgr.analyzeRecording(cfg, sr, r0Recording(cfg, sr, room));
    CHECK(r.success && r.longIr.size() > 1000, "mért IR a teszthez");
    IrData ir;
    ir.sampleRate = sr;
    ir.name = "Szobamérés 1 – bal";
    ir.left = r.longIr;
    IrData back;
    CHECK(decodeIrFile(encodeIrFile(ir), back, 262144) && back.sampleRate == sr && back.name == ir.name &&
              sameFloats(back.left, ir.left) && back.right.empty(),
          "tár (ir.bin formátum): bitre azonos visszaolvasás (%zu minta)", ir.frames());
    IrData viaMsg;
    const std::string aeir = encodeIrMessage(ir);
    CHECK(aeir.compare(0, 4, "AEIR") == 0 && parseIrMessage(aeir, viaMsg, 262144) && viaMsg.sampleRate == sr &&
              viaMsg.name == ir.name && sameFloats(viaMsg.left, ir.left),
          "AEIR keret (motor → felület): a parseIrMessage bitre azonosan olvassa vissza");
    IrData st = ir;
    st.right = r.longIr;
    st.right[0] = 0.25f;
    IrData stBack;
    CHECK(parseIrMessage(encodeIrMessage(st), stBack, 262144) && sameFloats(stBack.left, st.left) &&
              sameFloats(stBack.right, st.right),
          "AEIR keret sztereóban is bitre azonos");

    // Mentés felülírás nélkül (memóriabeli tár, a valódi storeIrUnique-kal)
    std::map<std::string, std::string> store;
    int saves = 0;
    auto load = [&](const std::string& id) { auto it = store.find(id); return it == store.end() ? std::string() : it->second; };
    auto save = [&](const std::string& id, const std::string& b) { ++saves; store[id] = b; return true; };
    bool wrote = false;
    const std::string id1 = storeIrUnique(ir, load, save, wrote);
    CHECK(id1 == irContentId(ir) && wrote && store.size() == 1, "első mentés: a tartalom-azonosító (%s)", id1.c_str());
    const std::string id2 = storeIrUnique(ir, load, save, wrote);
    CHECK(id2 == id1 && !wrote && saves == 1, "ugyanaz az IR újra: nincs írás, ugyanaz az azonosító");
    // Ütközés: az azonosítón már MÁS tartalom van (pl. egy régi fájl) → sorszámos azonosító, a régi érintetlen
    std::map<std::string, std::string> s2;
    s2[irContentId(ir)] = "valami más";
    auto load2 = [&](const std::string& id) { auto it = s2.find(id); return it == s2.end() ? std::string() : it->second; };
    auto save2 = [&](const std::string& id, const std::string& b) { s2[id] = b; return true; };
    const std::string id3 = storeIrUnique(ir, load2, save2, wrote);
    CHECK(id3 == irContentId(ir) + "2" && wrote && s2[irContentId(ir)] == "valami más" && isValidIrId(id3),
          "ütközés: sorszámos azonosító (%s), a meglévő fájl bájtjai változatlanok", id3.c_str());
    s2[irContentId(ir) + "3"] = "harmadik";
    IrData other = ir;
    other.name = "Szobamérés 1 – bal (másik név)";
    const std::string id4 = storeIrUnique(other, load2, save2, wrote);
    CHECK(id4 != id3 && id4 != irContentId(ir) && wrote && s2[id3] == encodeIrFile(ir),
          "más névvel: új azonosító (%s), a korábbi nem íródik felül", id4.c_str());
    auto saveFail = [&](const std::string&, const std::string&) { return false; };
    std::map<std::string, std::string> s3;
    auto load3 = [&](const std::string& id) { auto it = s3.find(id); return it == s3.end() ? std::string() : it->second; };
    CHECK(storeIrUnique(ir, load3, saveFail, wrote).empty() && !wrote, "sikertelen írás: üres azonosító (hiba)");
}

static void testR0SessionKeepIrAndLimit() {
    std::printf("[16] R0 mérésvezénylő: IR megtartása, zengés mód, komplex válasz, legfeljebb 10 pont IR-je\n");
    // 10 pontos korlát a valódi dropOldestIrs-szel (11 mérés valós időben túl lassú volna)
    struct P { int id; std::vector<MeasurementSession::StoredIr> irs; };
    std::vector<P> pts;
    for (int i = 1; i <= 11; ++i) pts.push_back({ i, { { "left", std::vector<float>(8, 1.0f), 0.0 } } });
    pts.insert(pts.begin(), P{ 0, {} });   // egy IR nélküli régi pont (keepIr nélküli mérés)
    const int dropped = MeasurementSession::dropOldestIrs(pts, MeasurementSession::kMaxIrPoints);
    size_t withIr = 0;
    for (const auto& p : pts) withIr += p.irs.empty() ? 0 : 1;
    CHECK(dropped == 1 && pts[1].irs.empty() && withIr == 10 && pts.size() == 12,
          "a 11. IR-es pontnál a legrégebbi IR-je törlődik (id %d), a pontok megmaradnak", dropped);
    CHECK(MeasurementSession::dropOldestIrs(pts, MeasurementSession::kMaxIrPoints) == 0, "a korláton belül nem töröl");

    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    MeasurementSession s(fakeDeps(w));
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "both";
    cfg.targetType = "flat";
    cfg.keepIr = true;
    std::string err;
    CHECK(s.startMeasurement(cfg, "mic1", err), "mérés keepIr-rel");
    std::string res = waitFor(w, s, "measurement_result", 20.0);
    CHECK(!res.empty() && res.find("\"has_ir\":true") != std::string::npos, "az eredmény pontja has_ir jelzést kap");
    CHECK(std::fabs(jsonNum(res, "lr_delay_ms") - 1.0) < 0.05, "a bal–jobb különbség változatlan: %.3f ms", jsonNum(res, "lr_delay_ms"));
    const int pid = static_cast<int>(jsonNum(res.substr(res.find("\"points\":[")), "id"));
    MeasurementSession::StoredIr irL, irR, none;
    CHECK(s.getIr(pid, "left", irL) && s.getIr(pid, "right", irR) && !s.getIr(pid, "mono", none) && !s.getIr(pid + 99, "left", none),
          "a pont bal és jobb IR-je lekérhető, a nem létező nem");
    const std::string cr = s.responseJson(pid, "left", {});
    CHECK(cr.find("\"type\":\"measurement_response\"") != std::string::npos && jsonArr(cr, "f").size() > 500 &&
              jsonArr(cr, "ph_unwrap").size() == jsonArr(cr, "f").size() && jsonArr(cr, "db").size() == jsonArr(cr, "f").size(),
          "komplex válasz JSON: f, db, ph, ph_unwrap");
    CHECK(s.responseJson(pid + 99, "left", {}).empty(), "nem létező pontra nincs válasz");
    std::printf("   -> alapmód: bal IR %.2f s, jobb IR %.2f s\n", irL.ir.size() / 48000.0, irR.ir.size() / 48000.0);

    // keepIr nélkül: a régi formátum (nincs has_ir), és nincs IR
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    MeasureConfig c0 = cfg;
    c0.keepIr = false;
    c0.channel = "left";
    CHECK(s.startMeasurement(c0, "mic1", err), "mérés keepIr nélkül");
    res = waitFor(w, s, "measurement_result", 15.0);
    CHECK(!res.empty() && res.find("has_ir") == std::string::npos && res.find("ir_dropped") == std::string::npos,
          "keepIr nélkül a points formátuma a régi");

    // Zengés mód "mindkettő" csatornán: hosszabb szünet és lecsengés; a bal–jobb különbség helyes, a bal IR hosszú
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    MeasureConfig cz = cfg;
    cz.tailSec = 2.0f;
    w.roomL.reverbBands = w.roomR.reverbBands = { { 500.0f, 0.8f, -15.0f } };
    CHECK(s.startMeasurement(cz, "mic1", err), "zengés mód elindul");
    res = waitFor(w, s, "measurement_result", 25.0);
    CHECK(!res.empty(), "zengés mód: eredmény");
    {
        std::lock_guard<std::mutex> lk(w.mu);
        size_t endL = w.playedL.size(), firstR = MeasurementSession::kWarmupFrames;   // a bemelegítő zaj után
        const auto L = withoutChirps(w.playedL, chirpSpots(cz.durationSec, cz.tailSec, true));   // K29: a csippanás a balon szól
        while (endL > 0 && L[endL - 1] == 0.0f) --endL;
        while (firstR < w.playedR.size() && w.playedR[firstR] == 0.0f) ++firstR;
        CHECK(firstR > endL + static_cast<size_t>(2.4 * 48000), "zengés módban a szünet ≥ 2,5 s (%zu minta)", firstR - endL);
    }
    CHECK(std::fabs(jsonNum(res, "lr_delay_ms") - 1.0) < 0.05, "zengés mód: bal–jobb különbség %.3f ms", jsonNum(res, "lr_delay_ms"));
    const int pz = static_cast<int>(jsonNum(res.substr(res.rfind("{\"id\":")), "id"));
    CHECK(s.getIr(pz, "left", irL) && s.getIr(pz, "right", irR), "zengés mód: mindkét IR megvan");
    std::printf("   -> zengés mód: bal IR %.2f s, jobb IR %.2f s\n", irL.ir.size() / 48000.0, irR.ir.size() / 48000.0);
    CHECK(irL.ir.size() > static_cast<size_t>(1.9 * 48000), "zengés mód: a bal IR a teljes lecsengést tartalmazza (%.2f s)",
          irL.ir.size() / 48000.0);
}

// ---- R1: elemzések a mért IR-ből ----

/** Exponenciálisan lecsengő fehér zaj (LCG, rögzített mag): e^(−6,908·t/T) amplitúdó a pre-edik mintától. */
static std::vector<float> expNoiseIr(double T, double lenSec, size_t pre, double floorRms = 0.0, uint32_t seed = 99) {
    const uint32_t sr = 48000;
    std::vector<float> h(static_cast<size_t>(lenSec * sr), 0.0f);
    uint32_t s = seed, s2 = seed ^ 0xA5A5A5u;
    const double k = 6.907755 / T / sr;
    for (size_t i = 0; i < h.size(); ++i) {
        double v = 0.0;
        if (i >= pre) {
            s = s * 1664525u + 1013904223u;
            v = (static_cast<double>(s >> 8) / 8388608.0 - 1.0) * std::sqrt(3.0) * std::exp(-k * static_cast<double>(i - pre));
        }
        if (floorRms > 0.0) {
            s2 = s2 * 1664525u + 1013904223u;
            v += (static_cast<double>(s2 >> 8) / 8388608.0 - 1.0) * std::sqrt(3.0) * floorRms;
        }
        h[i] = static_cast<float>(v);
    }
    return h;
}

static const BandAcoustics* bandAt(const AcousticsResult& a, double fc) {
    for (const auto& b : a.bands) if (b.nominal == fc) return &b;
    return nullptr;
}

static void testR1AcousticsKnownRt() {
    std::printf("[17] R1 utózengés: ismert T60-ú szintetikus IR-en EDT/T20/T30 (±5 %%), C50/C80/D50/Ts az elmélethez\n");
    const uint32_t sr = 48000;
    // (a) Szélessávú exponenciális zaj, T = 0,5 s: az elméleti értékek (a = 13,82·t/T)
    const double T = 0.5;
    const auto h = expNoiseIr(T, 1.5, 480);
    const AcousticsResult a = computeAcoustics(h, 480.0, sr, false);
    CHECK(a.ok && a.bands.size() == 8, "oktávsávok: 63 Hz – 8 kHz (%zu)", a.bands.size());
    const BandAcoustics& bb = a.broadband;
    const double c80 = 10.0 * std::log10(std::exp(13.8155 * 0.08 / T) - 1.0);
    const double c50 = 10.0 * std::log10(std::exp(13.8155 * 0.05 / T) - 1.0);
    const double d50 = 1.0 - std::exp(-13.8155 * 0.05 / T);
    const double ts = 1000.0 * T / 13.8155;
    std::printf("   -> szélessáv: EDT %.3f, T20 %.3f, T30 %.3f s; C50 %.2f (%.2f), C80 %.2f (%.2f) dB, D50 %.3f (%.3f), "
                "Ts %.1f (%.1f) ms, INR %.0f dB\n",
                bb.edt.sec, bb.t20.sec, bb.t30.sec, bb.c50, c50, bb.c80, c80, bb.d50, d50, bb.tsMs, ts, bb.inrDb);
    CHECK(bb.edt.status == "ok" && bb.t20.status == "ok" && bb.t30.status == "ok", "szélessáv: mindhárom érvényes");
    CHECK(std::fabs(bb.edt.sec / T - 1.0) < 0.05 && std::fabs(bb.t20.sec / T - 1.0) < 0.05 &&
              std::fabs(bb.t30.sec / T - 1.0) < 0.05,
          "szélessáv: EDT %.3f, T20 %.3f, T30 %.3f (várt %.3f ±5 %%)", bb.edt.sec, bb.t20.sec, bb.t30.sec, T);
    CHECK(std::fabs(bb.c80 - c80) < 0.5 && std::fabs(bb.c50 - c50) < 0.5, "C50/C80 az elméleti értéken ±0,5 dB");
    CHECK(std::fabs(bb.d50 - d50) < 0.02 && std::fabs(bb.tsMs - ts) < 2.0, "D50 ±0,02, Ts ±2 ms");
    CHECK(bb.t20.xi < 10.0 && bb.t20.r < -0.99 && bb.hasCurvature && std::fabs(bb.curvaturePct) < 5.0,
          "egyenes lecsengés: ξ %.2f ‰, r %.4f, görbület %.1f %%", bb.t20.xi, bb.t20.r, bb.curvaturePct);
    CHECK(std::fabs(a.onsetMs) < 0.2, "a közvetlen hang érkezése a csúcsnál (%.3f ms)", a.onsetMs);

    // (b) Sávonként más T60 (125 Hz: 0,8 s; 1 kHz: 0,5 s; 4 kHz: 0,35 s), determinisztikusan: közvetlen hang +
    //     sávközepi „módusok” (exponenciálisan lecsengő szinuszok). A sáv energiája így pontosan e^(−13,8·t/T)
    //     szerint esik (zajnál egyetlen realizáció maga is eltér a névlegestől, lásd (c)).
    const struct { double fc, T; } want[] = { { 125, 0.8 }, { 1000, 0.5 }, { 4000, 0.35 } };
    std::vector<float> ir(static_cast<size_t>(1.6 * sr), 0.0f);
    ir[480] = 1.0f;
    for (const auto& w : want)
        for (size_t i = 480; i < ir.size(); ++i) {
            const double t = (i - 480.0) / sr;
            ir[i] += static_cast<float>(0.2 * std::sin(2.0 * M_PI * w.fc * t) * std::exp(-6.907755 * t / w.T));
        }
    const AcousticsResult oct = computeAcoustics(ir, 480.0, sr, false);
    const AcousticsResult thd = computeAcoustics(ir, 480.0, sr, true);
    CHECK(oct.ok && thd.ok && thd.bands.size() == 24, "harmadoktáv: 50 Hz – 10 kHz (%zu)", thd.bands.size());
    for (const auto& w : want) {
        const BandAcoustics* o = bandAt(oct, w.fc);
        const BandAcoustics* t = bandAt(thd, w.fc);
        CHECK(o && t, "a %.0f Hz-es sáv megvan", w.fc);
        std::printf("   -> %5.0f Hz: oktáv EDT %.3f, T20 %.3f, T30 %.3f; harmadoktáv T20 %.3f, T30 %.3f (várt %.2f), "
                    "INR %.0f dB\n", w.fc, o->edt.sec, o->t20.sec, o->t30.sec, t->t20.sec, t->t30.sec, w.T, o->inrDb);
        CHECK(o->t20.status == "ok" && o->t30.status == "ok" && std::fabs(o->t20.sec / w.T - 1.0) < 0.05 &&
                  std::fabs(o->t30.sec / w.T - 1.0) < 0.05,
              "oktáv %.0f Hz: T20 %.3f, T30 %.3f (várt %.2f ±5 %%)", w.fc, o->t20.sec, o->t30.sec, w.T);
        CHECK(t->t20.status == "ok" && t->t30.status == "ok" && std::fabs(t->t20.sec / w.T - 1.0) < 0.05 &&
                  std::fabs(t->t30.sec / w.T - 1.0) < 0.05,
              "harmadoktáv %.0f Hz: T20 %.3f, T30 %.3f (várt %.2f ±5 %%)", w.fc, t->t20.sec, t->t30.sec, w.T);
        CHECK(!o->filterLimited, "%.0f Hz: B·T ≥ 16, a szűrő nem korlátoz", w.fc);
    }

    // (c) A szimulátor zajos zengő farka (sávszűrt, e^(−6,91·t/T) burkolójú zaj). Egyetlen zajrealizáció lecsengése
    //     maga is ingadozik, annál jobban, minél kisebb a sávszélesség és a T szorzata: a szimulátor 125 Hz-es farka
    //     (≈ 0,64 oktáv) szűrés nélkül elemezve is ≈ 0,70 s-ot ad 0,8 helyett. Ezért a sávszűrt eredményt ugyanennek a
    //     realizációnak a szűretlen (szélessávú) elemzéséhez mérjük (±5 %), a névlegeshez csak lazán (±20 %).
    std::vector<float> in(481, 0.0f);
    in[480] = 1.0f;
    for (const auto& w : want) {
        SyntheticRoom room;
        room.delayMs = 0.0f;
        room.noiseLevel = 0.0f;
        room.acousticFilters.clear();
        room.reverbBands = { { static_cast<float>(w.fc), static_cast<float>(w.T), 0.0f } };
        const auto rir = room.simulateResponse(in, sr);
        std::vector<double> tailOnly(rir.begin(), rir.end());
        tailOnly[480] = 0.0;   // a közvetlen hang nélkül: a farok saját lecsengése
        const BandAcoustics truth = analyzeDecay(tailOnly, 480, sr);
        const AcousticsResult own = computeAcoustics(rir, 480.0, sr, false);
        const BandAcoustics* o = bandAt(own, w.fc);
        CHECK(truth.t20.status == "ok" && truth.t30.status == "ok" && o && o->t20.status == "ok" && o->t30.status == "ok",
              "zajos farok %.0f Hz: érvényes", w.fc);
        std::printf("   -> zajos farok %5.0f Hz: sávszűrve T20 %.3f, T30 %.3f; a realizáció saját lecsengése T20 %.3f, "
                    "T30 %.3f (névleges %.2f)\n", w.fc, o->t20.sec, o->t30.sec, truth.t20.sec, truth.t30.sec, w.T);
        CHECK(std::fabs(o->t20.sec / truth.t20.sec - 1.0) < 0.05 && std::fabs(o->t30.sec / truth.t30.sec - 1.0) < 0.05,
              "zajos farok %.0f Hz: a sávszűrt érték a realizációéhoz ±5 %%", w.fc);
        CHECK(std::fabs(o->t20.sec / w.T - 1.0) < 0.20 && std::fabs(o->t30.sec / w.T - 1.0) < 0.20,
              "zajos farok %.0f Hz: a névlegeshez ±20 %%", w.fc);
    }
    SyntheticRoom room;
    room.delayMs = 0.0f;
    room.noiseLevel = 0.0f;
    room.acousticFilters.clear();
    // A szűrő saját lecsengése: harmadoktávban 50 Hz-en egy rövid (0,15 s) zengés B·T < 16 → jelzés
    SyntheticRoom shortRoom = room;
    shortRoom.reverbBands = { { 50.0f, 0.15f, 0.0f } };
    const AcousticsResult sh = computeAcoustics(shortRoom.simulateResponse(in, sr), 480.0, sr, true);
    const BandAcoustics* b50 = bandAt(sh, 50);
    CHECK(b50 && b50->filterLimited, "50 Hz harmadoktáv, T ≈ 0,15 s: filter_limited jelzés (B·T = %.1f)",
          b50 ? b50->bandwidthHz * b50->t20.sec : 0.0);
}

static void testR1NoiseFloorValidity() {
    std::printf("[18] R1 zajpadló: −40 dB-es zajnál a T30 „nem megbízható” (null), a T20-ra szám jön\n");
    const uint32_t sr = 48000;
    const double T = 0.5;
    const auto h = expNoiseIr(T, 1.5, 480, 0.01);   // a zaj energiája −40 dB a lecsengés kezdetéhez képest
    const AcousticsResult a = computeAcoustics(h, 480.0, sr, false);
    const BandAcoustics& bb = a.broadband;
    std::printf("   -> INR %.1f dB, csonkítás %.0f ms; T20 %s %.3f s, T30 %s, EDT %s %.3f s\n", bb.inrDb, bb.crossMs,
                bb.t20.status.c_str(), bb.t20.sec, bb.t30.status.c_str(), bb.edt.status.c_str(), bb.edt.sec);
    CHECK(bb.lundebyOk && bb.inrDb > 37.0 && bb.inrDb < 43.0, "INR ≈ 40 dB: %.1f", bb.inrDb);
    CHECK(bb.t30.status == "low_inr", "T30: low_inr (%s)", bb.t30.status.c_str());
    CHECK(bb.t20.status == "ok" && std::fabs(bb.t20.sec / T - 1.0) < 0.05, "T20 a zaj ellenére ±5 %%-on belül: %.3f",
          bb.t20.sec);
    // A csonkítási pont ott, ahol a lecsengés eléri a zajt: 40 dB / (60 dB / 0,5 s) ≈ 333 ms
    CHECK(std::fabs(bb.crossMs - 333.0) < 60.0, "csonkítási pont %.0f ms (várt ≈ 333)", bb.crossMs);
    // A JSON-ban a T30 értéke null, az állapota low_inr
    AnalysisRequest rq;
    rq.kind = "acoustics";
    const std::string j = analysisResultJson(rq, 7, "left", "r1", h, 480.0, sr);
    CHECK(j.find("\"t30\":{\"status\":\"low_inr\",\"s\":null") != std::string::npos, "JSON: t30 null, low_inr");
    CHECK(j.find("\"t20\":{\"status\":\"ok\",\"s\":0.") != std::string::npos && j.find("\"req\":\"r1\"") != std::string::npos &&
              j.find("\"bands\":\"octave\"") != std::string::npos && j.find("\"point_id\":7") != std::string::npos,
          "JSON: t20 szám, req, bands, point_id");
    // Zajmentes, csak zaj: nincs lecsengés → no_decay, a paraméterek null-ok (nincs kitalált szám)
    std::vector<float> flat(48000);
    uint32_t s = 5;
    for (auto& v : flat) { s = s * 1664525u + 1013904223u; v = static_cast<float>(s >> 8) / 8388608.0f - 1.0f; }
    const BandAcoustics nz = computeAcoustics(flat, 0.0, sr, false).broadband;
    CHECK(nz.t20.status != "ok" && nz.t30.status != "ok", "csak zaj: T20 %s, T30 %s", nz.t20.status.c_str(),
          nz.t30.status.c_str());
}

static void testR1Etc() {
    std::printf("[19] R1 ETC: két ismert késésű visszaverődés csúcsa ±0,1 ms-on belül, a szintjük a csúcshoz képest\n");
    const uint32_t sr = 48000;
    SyntheticRoom room;
    room.delayMs = 0.0f;
    room.noiseLevel = 0.0f;
    room.acousticFilters.clear();
    room.reflections = { { 4.0f, 0.5f }, { 7.3f, 0.3f } };   // 7,3 ms = 350,4 minta → kerekítve 350 (7,2917 ms)
    std::vector<float> in(1001, 0.0f);
    in[1000] = 1.0f;
    const auto ir = room.simulateResponse(in, sr);
    const EtcView e = computeEtc(ir, 1000.0, sr, 5.0, 300.0, 3000);
    CHECK(e.curve.ok && e.curve.v.size() <= 3000 && std::fabs(e.curve.t0Ms + 5.0) < 1e-9, "ETC görbe: %zu pont, t0 %.3f ms",
          e.curve.v.size(), e.curve.t0Ms);
    auto findPeak = [&](double t) -> const EtcPeak* {
        for (const auto& p : e.peaks) if (std::fabs(p.tMs - t) < 0.1) return &p;
        return nullptr;
    };
    const EtcPeak* p0 = findPeak(0.0);
    const EtcPeak* p1 = findPeak(4.0);
    const EtcPeak* p2 = findPeak(350.0 / 48.0);
    for (const auto& p : e.peaks) std::printf("   -> csúcs %.4f ms, %.2f dB\n", p.tMs, p.db);
    CHECK(p0 && p1 && p2, "a közvetlen hang, a 4 ms-os és a 7,29 ms-os visszaverődés a csúcsok között");
    CHECK(std::fabs(p1->db - 20.0 * std::log10(0.5)) < 0.5 && std::fabs(p2->db - 20.0 * std::log10(0.3)) < 0.5,
          "a szintek: %.2f dB (−6,02), %.2f dB (−10,46)", p1->db, p2->db);
    // A görbe a csúcsnál 0 dB, 5 ms-mal előtte mély (egy ideális Dirac Hilbert-burkolója 1/(π·n) szerint cseng, ehhez
    // jön a visszaverődéseké és a csúcstartó ritkítás: ≈ −48 dB)
    const size_t i0 = static_cast<size_t>(std::lround(5.0 / e.curve.dtMs));
    CHECK(e.curve.v[i0] > -0.01f && e.curve.v[0] < -40.0f, "a görbe 0 dB a csúcsnál (%.2f), 5 ms-mal előtte %.1f dB",
          e.curve.v[i0], e.curve.v[0]);
}

static void testR1Step() {
    std::printf("[20] R1 lépésválasz: késleltetett Dirac → egységugrás; fordított polaritás → −1\n");
    const uint32_t sr = 48000;
    std::vector<float> d(9600, 0.0f);
    d[1000] = 1.0f;
    const TimeCurve s = computeStep(d, 1000.0, sr, 5.0, 50.0, 3000);
    CHECK(s.ok && std::fabs(s.t0Ms + 5.0) < 1e-9 && std::fabs(s.dtMs - 1000.0 / sr) < 1e-9, "egyenletes rács, minden minta");
    double worst = 0.0;
    for (size_t i = 0; i < s.v.size(); ++i) {
        const double t = s.t0Ms + i * s.dtMs;
        const double want = t >= -1e-9 ? 1.0 : 0.0;
        worst = std::max(worst, std::fabs(s.v[i] - want));
    }
    CHECK(worst < 1e-6, "egységugrás (legnagyobb eltérés %.2e)", worst);
    d[1000] = -0.3f;
    const TimeCurve n = computeStep(d, 1000.0, sr, 5.0, 50.0, 3000);
    CHECK(n.ok && std::fabs(n.v.back() + 1.0f) < 1e-6 && n.v.front() == 0.0f, "fordított polaritás: −1 (%.3f)", n.v.back());
    // Ritkítás: 2000 ms-os ablak is legfeljebb 3000 pont
    std::vector<float> longIr(48000 * 3, 0.0f);
    longIr[480] = 1.0f;
    const TimeCurve l = computeStep(longIr, 480.0, sr, 5.0, 2000.0, 3000);
    CHECK(l.ok && l.v.size() <= 3000 && l.v.size() > 2900, "ritkítás: %zu pont", l.v.size());
}

static void testR1Csd() {
    std::printf("[21] R1 vízesés (CSD): Dirac → sík első szelet; lecsengő 100 Hz-es módus → a T60 szerinti esés\n");
    const uint32_t sr = 48000;
    std::vector<float> d(48000, 0.0f);
    d[1000] = 1.0f;
    CsdParams p;
    const CsdView c = computeCsd(d, 1000.0, sr, p);
    CHECK(c.ok && c.db.size() == 30 && c.freq.size() == 200 && c.tMs.size() == 30, "30 szelet × 200 pont");
    CHECK(std::fabs(c.freq.front() - 20.0f) < 1e-3f && std::fabs(c.freq.back() - 20000.0f) < 0.5f, "20 Hz – 20 kHz");
    double flat = 0.0;
    for (float v : c.db[0]) flat = std::max(flat, std::fabs(static_cast<double>(v)));
    CHECK(flat < 0.1, "Dirac: az első szelet sík (±%.3f dB)", flat);
    CHECK(c.db[1][100] <= -149.0f, "Dirac: a második szeletben nincs energia (%.1f dB)", c.db[1][100]);
    // Lecsengő módus: sin(2π·100·t)·e^(−6,908·t/T), T = 0,6 s → 200 ms alatt 20 dB esés 100 Hz-en
    const double T = 0.6;
    std::vector<float> m(48000 * 2, 0.0f);
    for (size_t i = 1000; i < m.size(); ++i) {
        const double t = (i - 1000.0) / sr;
        m[i] = static_cast<float>(std::sin(2.0 * M_PI * 100.0 * t) * std::exp(-6.907755 * t / T));
    }
    CsdParams q;
    q.startMs = 0.0;
    q.rangeMs = 200.0;
    q.slices = 3;
    q.fMin = 50.0;
    q.fMax = 200.0;
    q.points = 61;
    const CsdView cm = computeCsd(m, 1000.0, sr, q);
    size_t k100 = 0;
    for (size_t i = 0; i < cm.freq.size(); ++i)
        if (std::fabs(cm.freq[i] - 100.0f) < std::fabs(cm.freq[k100] - 100.0f)) k100 = i;
    const double drop1 = cm.db[0][k100] - cm.db[1][k100], drop2 = cm.db[0][k100] - cm.db[2][k100];
    std::printf("   -> 100 Hz: 0 ms %.2f dB, 100 ms %.2f dB, 200 ms %.2f dB (várt esés 10 és 20 dB)\n", cm.db[0][k100],
                cm.db[1][k100], cm.db[2][k100]);
    CHECK(std::fabs(cm.tMs[1] - 100.0f) < 1e-3f && std::fabs(drop1 - 10.0) < 1.0 && std::fabs(drop2 - 20.0) < 1.0,
          "a módus a T60 szerint cseng le: %.2f és %.2f dB", drop1, drop2);
    CHECK(std::fabs(cm.db[0][k100]) < 0.5, "a módus az első szelet csúcsa (%.2f dB)", cm.db[0][k100]);
}

/** A vízesés a gyorsítás (FftPlan) előtti alakjában, szeletenként fftRadix2-vel: az összevetés alapja. */
static CsdView csdReference(const std::vector<float>& ir, double peakPos, uint32_t sr, const CsdParams& p) {
    CsdView out;
    const double fMax = std::min(p.fMax, 0.5 * sr * 0.999), rise = p.riseMs * 0.001 * sr, win = p.windowMs * 0.001 * sr, tail = 0.25 * win;
    const size_t span = static_cast<size_t>(std::ceil(rise + win)) + 2;
    size_t n = 1;
    while (n < 2 * span) n <<= 1;
    const double binHz = static_cast<double>(sr) / static_cast<double>(n);
    const double half = std::pow(2.0, 0.5 / ((p.points - 1) / std::log2(fMax / p.fMin)));
    for (int i = 0; i < p.points; ++i)
        out.freq.push_back(static_cast<float>(p.fMin * std::pow(fMax / p.fMin, static_cast<double>(i) / (p.points - 1))));
    double ref = -1e300;
    for (int s = 0; s < p.slices; ++s) {
        const double c = peakPos + (p.startMs + p.rangeMs * s / (p.slices - 1)) * 0.001 * sr;
        std::vector<std::complex<double>> X(n);
        const long first = static_cast<long>(std::ceil(c - rise));
        for (size_t j = 0; j < span; ++j) {
            const long idx = first + static_cast<long>(j);
            if (idx < 0 || idx >= static_cast<long>(ir.size())) continue;
            const double tau = static_cast<double>(idx) - c;
            double w = 0.0;
            if (tau >= -rise && tau < 0.0) w = 0.5 * (1.0 - std::cos(M_PI * (tau + rise) / rise));
            else if (tau >= 0.0 && tau < win - tail) w = 1.0;
            else if (tau >= 0.0 && tau < win) w = 0.5 * (1.0 + std::cos(M_PI * (tau - (win - tail)) / tail));
            X[j] = ir[static_cast<size_t>(idx)] * w;
        }
        fftRadix2(X, false);
        std::vector<float> mag;
        for (float fq : out.freq) {
            const double f = fq;
            size_t k0 = static_cast<size_t>(std::ceil(f / half / binHz)), k1 = static_cast<size_t>(std::floor(f * half / binHz));
            if (k1 >= n / 2) k1 = n / 2 - 1;
            if (k0 > k1) k0 = k1 = std::min(n / 2 - 1, static_cast<size_t>(std::llround(f / binHz)));
            double pw = 0.0;
            for (size_t k = k0; k <= k1; ++k) pw += std::norm(X[k]);
            pw /= static_cast<double>(k1 - k0 + 1);
            mag.push_back(static_cast<float>(10.0 * std::log10(std::max(pw, 1e-300))));
        }
        if (s == 0) for (float m : mag) ref = std::max(ref, static_cast<double>(m));
        for (float& m : mag) m = static_cast<float>(std::max(-150.0, m - ref));
        out.db.push_back(std::move(mag));
    }
    return out;
}

static void testCsdDense() {
    std::printf("[21b] Sűrű vízesés: a kimenet a régi számításéval azonos, 120 × 240 véges érték, szeletenként megszakítható\n");
    // Összeszorzott-összeadott művelet (FMA) nélkül a két számítás bitre azonos; ahol a fordító összevonhat, 1–2 ulp az eltérés
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(__FMA__) && !defined(__AVX2__)
    const double tol = 0.0;
#else
    const double tol = 3e-5;
#endif
    auto room = [](uint32_t sr) {   // közvetlen hang + lecsengő zaj + 38 Hz-es zengés, a hang előtt csend
        std::mt19937 g(7);
        std::vector<float> v(sr * 2, 0.0f);
        const size_t p = sr / 10;
        for (size_t i = p; i < v.size(); ++i) {
            const double t = static_cast<double>(i - p) / sr, r = static_cast<double>(g()) / 4294967296.0 - 0.5;
            v[i] = static_cast<float>(0.8 * r * std::exp(-14.0 * t) + 0.4 * std::sin(2.0 * M_PI * 38.0 * t) * std::exp(-5.0 * t) + 1e-5 * r);
        }
        v[p] = 1.0f;
        return v;
    };
    struct Case { uint32_t sr; int slices, points; double windowMs, fMin, fMax; };
    for (const Case& k : { Case{ 48000, 30, 200, 300.0, 20.0, 20000.0 }, Case{ 48000, 120, 240, 300.0, 10.0, 200.0 },
                           Case{ 48000, 12, 60, 5.0, 100.0, 20000.0 }, Case{ 192000, 120, 240, 300.0, 20.0, 20000.0 } }) {
        const std::vector<float> ir = room(k.sr);
        CsdParams p;
        p.slices = k.slices;
        p.points = k.points;
        p.windowMs = k.windowMs;
        p.fMin = k.fMin;
        p.fMax = k.fMax;
        const CsdView c = computeCsd(ir, k.sr / 10 + 0.3, k.sr, p), o = csdReference(ir, k.sr / 10 + 0.3, k.sr, p);
        bool shape = c.ok && c.db.size() == static_cast<size_t>(k.slices) && c.tMs.size() == c.db.size() && c.freq == o.freq, finite = true;
        double worst = 0.0;
        float lo = 0.0f;
        for (size_t s = 0; shape && s < c.db.size(); ++s) {
            shape = c.db[s].size() == static_cast<size_t>(k.points);
            for (size_t i = 0; shape && i < c.db[s].size(); ++i) {
                finite = finite && std::isfinite(c.db[s][i]);
                worst = std::max(worst, std::fabs(static_cast<double>(c.db[s][i]) - o.db[s][i]));
                lo = std::min(lo, c.db[s][i]);
            }
        }
        CHECK(shape && finite && worst <= tol && lo < -20.0f, "%u Hz, %d × %d, ablak %.0f ms: helyes méret, véges, eltérés a régitől %.1e dB (határ %.0e), alja %.0f dB",
              k.sr, k.slices, k.points, k.windowMs, worst, tol, lo);
    }

    // Megszakítás: az 5. szelet előtt kérjük, több szelet nem készül
    const std::vector<float> ir = room(48000);
    AnalysisRequest rq;
    rq.kind = "csd";
    rq.csd.slices = kCsdMaxSlices;
    rq.csd.points = kCsdMaxPoints;
    int asked = 0;
    const std::string none = analysisResultJson(rq, 1, "left", "", ir, 4800.0, 48000, {}, 0.0, nullptr, [&] { return ++asked >= 5; });
    CHECK(none.empty() && asked == 5, "megszakítás: nincs válasz, és az %d. kérdésnél abbamarad", asked);
    const std::string js = analysisResultJson(rq, 1, "left", "", ir, 4800.0, 48000, {}, 0.0, nullptr, [] { return false; });
    CHECK(js == analysisResultJson(rq, 1, "left", "", ir, 4800.0, 48000) && std::count(js.begin(), js.end(), '[') == 3 + kCsdMaxSlices &&
              js.find("null") == std::string::npos,
          "120 × 240 JSON: %zu bájt, null nélkül", js.size());
}

static void testR1SessionAndJson() {
    std::printf("[22] R1 a mérésvezénylőn át: mért IR (zengés mód) → analysis_result mind a 4 fajtára\n");
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomL.noiseLevel = 0.0f;
    w.roomL.acousticFilters.clear();
    w.roomL.reverbBands = { { 1000.0f, 0.5f, -6.0f } };
    w.roomL.reflections = { { 4.0f, 0.4f } };
    MeasurementSession s(fakeDeps(w));
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.keepIr = true;
    cfg.tailSec = 2.0f;
    std::string err;
    CHECK(s.startMeasurement(cfg, "mic1", err), "mérés keepIr-rel, zengés módban");
    const std::string res = waitFor(w, s, "measurement_result", 25.0);
    CHECK(!res.empty(), "mérési eredmény");
    const int pid = static_cast<int>(jsonNum(res.substr(res.find("\"points\":[")), "id"));
    MeasurementSession::StoredIr ir;
    CHECK(s.getIr(pid, "left", ir), "a pont IR-je megvan");

    AnalysisRequest rq;
    rq.kind = "acoustics";
    const AcousticsResult a = computeAcoustics(ir.ir, ir.peak, MeasurementSession::kRate, false);
    const BandAcoustics* b1k = bandAt(a, 1000);
    CHECK(b1k && b1k->t20.status == "ok" && std::fabs(b1k->t20.sec / 0.5 - 1.0) < 0.05,
          "mért IR, 1 kHz oktáv: T20 %.3f s (várt 0,5 ±5 %%)", b1k ? b1k->t20.sec : 0.0);
    std::printf("   -> mért IR %.2f s; 1 kHz: T20 %.3f, T30 %s %.3f s, INR %.0f dB, C80 %.2f dB\n", ir.ir.size() / 48000.0,
                b1k->t20.sec, b1k->t30.status.c_str(), b1k->t30.sec, b1k->inrDb, b1k->c80);
    const std::string ja = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, MeasurementSession::kRate);
    CHECK(ja.find("{\"type\":\"analysis_result\",\"kind\":\"acoustics\"") == 0 &&
              ja.find("\"items\":[{\"fc\":63") != std::string::npos && ja.find("\"broadband\":{\"fc\":null") != std::string::npos &&
              ja.find("\"req\"") == std::string::npos,
          "acoustics JSON: items, broadband, req nélkül");
    rq.kind = "etc";
    const std::string je = analysisResultJson(rq, pid, "left", "a1", ir.ir, ir.peak, MeasurementSession::kRate);
    const auto etcDb = jsonArr(je, "db");
    bool refl = false;
    for (size_t p = je.find("\"t_ms\":"); p != std::string::npos; p = je.find("\"t_ms\":", p + 1))
        refl = refl || std::fabs(std::atof(je.c_str() + p + 7) - 4.0) < 0.1;
    CHECK(!etcDb.empty() && etcDb.size() <= 3000 && refl, "etc JSON: %zu pont, a 4 ms-os visszaverődés a csúcsok között",
          etcDb.size());
    rq.kind = "step";
    const std::string js = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, MeasurementSession::kRate);
    const size_t nStep = jsonArr(js, "v").size();
    CHECK((nStep == 2641 || nStep == 2642) && std::fabs(jsonNum(js, "t0_ms") + 5.0) < 0.05,
          "step JSON: −5…+50 ms minden minta (%zu pont), t0 %.3f ms", nStep, jsonNum(js, "t0_ms"));
    rq.kind = "csd";
    const std::string jc = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, MeasurementSession::kRate);
    CHECK(jsonArr(jc, "t_ms").size() == 30 && jsonArr(jc, "f").size() == 200 &&
              std::count(jc.begin(), jc.end(), '[') == 1 + 2 + 30,
          "csd JSON: 30 szelet × 200 pont");
    rq.kind = "valami";
    CHECK(analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, MeasurementSession::kRate).empty(),
          "ismeretlen fajta: nincs válasz");
    rq.kind = "etc";
    CHECK(analysisResultJson(rq, pid, "left", "", {}, 0.0, MeasurementSession::kRate).empty(), "üres IR: nincs válasz");
}

// ---------------------------------------------------------------------------------------------------------------
// R3a: fázis, csoportkésleltetés, minimál- és többletfázis, FDW, minimálfázisú IR
// Az együtthatók a W3C Audio EQ Cookbook (2021) képletei (peaking EQ és mindentáteresztő), az elvárt értékek ezek
// analitikus átvitele: H(z) = (b0 + b1·z⁻¹ + b2·z⁻²) / (a0 + a1·z⁻¹ + a2·z⁻²).

struct Biquad {
    double b[3];
    double a[3];
};

static Biquad cookbookPeaking(double f0, double gainDb, double q, double fs) {
    const double w0 = 2.0 * M_PI * f0 / fs, alpha = std::sin(w0) / (2.0 * q), A = std::pow(10.0, gainDb / 40.0);
    return { { 1 + alpha * A, -2 * std::cos(w0), 1 - alpha * A }, { 1 + alpha / A, -2 * std::cos(w0), 1 - alpha / A } };
}

static Biquad cookbookAllpass(double f0, double q, double fs) {
    const double w0 = 2.0 * M_PI * f0 / fs, alpha = std::sin(w0) / (2.0 * q);
    return { { 1 - alpha, -2 * std::cos(w0), 1 + alpha }, { 1 + alpha, -2 * std::cos(w0), 1 - alpha } };
}

static std::complex<double> biquadAt(const Biquad& q, double f, double fs) {
    const std::complex<double> z1 = std::polar(1.0, -2.0 * M_PI * f / fs);
    return (q.b[0] + q.b[1] * z1 + q.b[2] * z1 * z1) / (q.a[0] + q.a[1] * z1 + q.a[2] * z1 * z1);
}

/** Közvetlen I. alakú szűrés (double) helyben. */
static void biquadRun(std::vector<double>& s, const Biquad& q) {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (double& v : s) {
        const double x = v;
        const double y = (q.b[0] * x + q.b[1] * x1 + q.b[2] * x2 - q.a[1] * y1 - q.a[2] * y2) / q.a[0];
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        v = y;
    }
}

/** Dirac a `at` helyen, a szűrőláncon át, float IR-ként. */
static std::vector<float> chainIr(const std::vector<Biquad>& chain, size_t len, size_t at = 0) {
    std::vector<double> s(len, 0.0);
    s[at] = 1.0;
    for (const auto& q : chain) biquadRun(s, q);
    return std::vector<float>(s.begin(), s.end());
}

/** A lánc analitikus fázisa (rad) és csoportkésleltetése (minta, középponti differenciával). */
static std::complex<double> chainAt(const std::vector<Biquad>& chain, double f, double fs) {
    std::complex<double> h(1.0, 0.0);
    for (const auto& q : chain) h *= biquadAt(q, f, fs);
    return h;
}
static double chainGd(const std::vector<Biquad>& chain, double f, double fs) {
    const double d = f * 1e-5;
    const double dp = std::arg(chainAt(chain, f + d, fs) / chainAt(chain, f - d, fs));
    return -dp / (2.0 * M_PI * 2.0 * d / fs);
}
/** A rácspont értéke ugyanúgy, mint a motorban: a ±1/96 oktávos sávban |H|²-tel súlyozott átlag (128 pontból). */
static double chainGdBand(const std::vector<Biquad>& chain, double f, double fs) {
    double num = 0.0, den = 0.0;
    for (int i = 0; i < 128; ++i) {
        const double fi = f * std::pow(2.0, (i / 127.0 - 0.5) / 48.0);
        const double p = std::norm(chainAt(chain, fi, fs));
        num += p * chainGd(chain, fi, fs);
        den += p;
    }
    return num / den;
}

static void testR3aDelayAndGroupDelay() {
    std::printf("[23] R3a tiszta késés: lineáris fázis, a csoportkésleltetés a késés (egész és tört minta)\n");
    const uint32_t sr = 48000;
    // (a) 37 minta késés, referencia az IR eleje (0): kibontott fázis −360·f·37/fs, csoportkésleltetés 37 minta
    std::vector<float> d(4096, 0.0f);
    d[37] = 1.0f;
    PhaseAnalysis p = computePhaseAnalysis(d, 0.0, sr);
    CHECK(p.ok && p.freq.size() == p.gdMs.size() && p.freq.size() > 500, "fázis-elemzés (%zu pont)", p.freq.size());
    double wPh = 0.0, wGd = 0.0, wMin = 0.0, wExGd = 0.0;
    const double tau = 37.0 * 1000.0 / sr;
    for (size_t i = 0; i < p.freq.size(); ++i) {
        const double expect = -360.0 * p.freq[i] * 37.0 / sr;
        wPh = std::max(wPh, std::fabs(p.phaseUnwrappedDeg[i] - expect));
        wGd = std::max(wGd, std::fabs(p.gdMs[i] - tau));
        wMin = std::max(wMin, std::fabs(static_cast<double>(p.minPhaseDeg[i])));
        wExGd = std::max(wExGd, std::fabs(p.excessGdMs[i] - tau));
    }
    std::printf("   -> 37 minta: fázis ±%.3f°, csoportkésl. ±%.5f ms, minimálfázis ±%.3f°, többlet-késl. ±%.5f ms\n", wPh,
                wGd, wMin, wExGd);
    CHECK(wPh < 0.5, "lineáris fázis: legnagyobb eltérés %.3f°", wPh);
    CHECK(wGd < 1e-4, "csoportkésleltetés = 0,771 ms (eltérés %.6f ms)", wGd);
    CHECK(wMin < 0.5 && wExGd < 1e-4, "a késés teljes egészében többletfázis (minimál %.3f°, többlet-késl. %.6f ms)",
          wMin, wExGd);
    // (b) ugyanez a fő csúcshoz igazítva: a fázis és a csoportkésleltetés ~0
    p = computePhaseAnalysis(d, 37.0, sr);
    double zPh = 0.0, zGd = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i) {
        zPh = std::max(zPh, std::fabs(static_cast<double>(p.phaseDeg[i])));
        zGd = std::max(zGd, std::fabs(static_cast<double>(p.gdMs[i])));
    }
    CHECK(zPh < 0.5 && zGd < 1e-4, "a csúcshoz igazítva: fázis %.3f°, késl. %.6f ms", zPh, zGd);
    // (c) tört késés (Hann-ablakos sinc, 1000,3 minta): csoportkésleltetés 1000,3 minta 15 kHz-ig, kibontás nélkül
    std::vector<float> fd(8192, 0.0f);
    for (int k = -128; k <= 128; ++k) {
        const double x = k - 0.3;
        const double s = std::fabs(x) < 1e-12 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
        const double w = 0.5 * (1.0 + std::cos(M_PI * x / 129.0));
        fd[static_cast<size_t>(1000 + k)] = static_cast<float>(s * w);
    }
    p = computePhaseAnalysis(fd, 0.0, sr);
    double wFr = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i)
        if (p.freq[i] <= 15000.0f) wFr = std::max(wFr, std::fabs(p.gdMs[i] * sr / 1000.0 - 1000.3));
    const double at1k = computeGroupDelayAt(fd, 1000.0, sr);
    std::printf("   -> tört késés: csoportkésl. 1000,3 ± %.4f minta (15 kHz-ig); egy frekvencián (1 kHz) %.4f minta\n", wFr, at1k);
    CHECK(wFr < 0.05 && std::fabs(at1k - 1000.3) < 0.05, "tört késés: %.4f minta eltérés", wFr);
}

static void testR3aMinPhaseBiquadAndAllpass() {
    std::printf("[24] R3a minimálfázisú biquad (többletfázis ≈ 0), mindentáteresztő (a többletfázisban jelenik meg)\n");
    const double sr = 48000.0;
    const std::vector<Biquad> mp = { cookbookPeaking(100, 6, 2, sr), cookbookPeaking(3000, -8, 4, sr) };
    const std::vector<Biquad> ap = { cookbookAllpass(1000, 0.7, sr) };
    std::vector<Biquad> mixed = mp;
    mixed.push_back(ap[0]);

    // (a) minimálfázisú lánc: mért fázis = minimálfázis = analitikus; többletfázis és -késleltetés ≈ 0
    const auto h = chainIr(mp, 96000);
    PhaseAnalysis p = computePhaseAnalysis(h, 0.0, 48000);
    CHECK(p.ok, "fázis-elemzés a biquad-láncon");
    double wPh = 0.0, wMin = 0.0, wEx = 0.0, wExGd = 0.0, wGd = 0.0, wMinGd = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i) {
        if (p.freq[i] < 20.0f) continue;
        const double f = p.freq[i];
        const double phi = std::arg(chainAt(mp, f, sr)) * 180.0 / M_PI;
        const double gd = chainGdBand(mp, f, sr) * 1000.0 / sr;
        wPh = std::max(wPh, std::fabs(wrapDeg(p.phaseDeg[i] - phi)));
        wMin = std::max(wMin, std::fabs(wrapDeg(p.minPhaseDeg[i] - phi)));
        wEx = std::max(wEx, std::fabs(static_cast<double>(p.excessPhaseDeg[i])));
        wExGd = std::max(wExGd, std::fabs(static_cast<double>(p.excessGdMs[i])));
        // tűrés: 0,005 ms (0,24 minta, a binek diszkrét átlagolása) + 1 %
        wGd = std::max(wGd, std::fabs(p.gdMs[i] - gd) / (0.005 + 0.01 * std::fabs(gd)));
        wMinGd = std::max(wMinGd, std::fabs(p.minGdMs[i] - gd) / (0.005 + 0.01 * std::fabs(gd)));
    }
    std::printf("   -> minimálfázisú lánc: fázis ±%.3f°, minimál ±%.3f°, többlet ±%.3f°, többlet-késl. ±%.5f ms;"
                " csoportkésl. a tűrés %.0f %%-a, minimál-késl. a tűrés %.0f %%-a (tűrés 0,005 ms + 1 %%)\n", wPh, wMin,
                wEx, wExGd, 100.0 * wGd, 100.0 * wMinGd);
    CHECK(wPh < 1.0 && wMin < 1.0, "mért és minimálfázis az analitikushoz (%.3f°, %.3f°)", wPh, wMin);
    CHECK(wEx < 1.0 && wExGd < 0.005, "többletfázis ≈ 0 (%.3f°, %.5f ms)", wEx, wExGd);
    CHECK(wGd < 1.0 && wMinGd < 1.0, "csoportkésleltetés a számolthoz (a tűrés %.2f / %.2f része)", wGd, wMinGd);
    // a 100 Hz-es kiemelés csoportkésleltetése (pozitív, ms nagyságrend) – hogy a teszt nem a 0-t méri
    size_t i100 = 0;
    for (size_t i = 0; i < p.freq.size(); ++i)
        if (std::fabs(p.freq[i] - 100.0f) < std::fabs(p.freq[i100] - 100.0f)) i100 = i;
    std::printf("   -> 100 Hz: csoportkésl. %.4f ms (számolt %.4f ms)\n", p.gdMs[i100],
                chainGd(mp, p.freq[i100], sr) * 1000.0 / sr);
    CHECK(p.gdMs[i100] > 0.3, "a 100 Hz-es kiemelés késleltetése mérhető (%.3f ms)", p.gdMs[i100]);

    // (b) tiszta mindentáteresztő: sík amplitúdó, minimálfázis ≈ 0, a teljes fázis a többletfázisban
    const auto ha = chainIr(ap, 48000);
    p = computePhaseAnalysis(ha, 0.0, 48000);
    double wMag = 0.0, wMinA = 0.0, wExA = 0.0, wExGdA = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i) {
        if (p.freq[i] < 20.0f) continue;
        const double f = p.freq[i];
        wMag = std::max(wMag, std::fabs(static_cast<double>(p.magDb[i])));
        wMinA = std::max(wMinA, std::fabs(static_cast<double>(p.minPhaseDeg[i])));
        wExA = std::max(wExA, std::fabs(wrapDeg(p.excessPhaseDeg[i] - std::arg(chainAt(ap, f, sr)) * 180.0 / M_PI)));
        const double gd = chainGdBand(ap, f, sr) * 1000.0 / sr;
        wExGdA = std::max(wExGdA, std::fabs(p.excessGdMs[i] - gd) / (0.005 + 0.01 * std::fabs(gd)));
    }
    const double exHi = p.excessPhaseDeg.back();
    std::printf("   -> mindentáteresztő: amplitúdó ±%.4f dB, minimál ±%.3f°, többlet ±%.3f° (20 kHz: %.1f°), "
                "többlet-késl. a tűrés %.0f %%-a\n", wMag, wMinA, wExA, exHi, 100.0 * wExGdA);
    CHECK(wMag < 0.01 && wMinA < 1.0, "mindentáteresztő: sík amplitúdó, minimálfázis ≈ 0");
    CHECK(wExA < 1.0 && wExGdA < 1.0, "a mindentáteresztő a többletfázisban (%.3f°, a tűrés %.2f része)", wExA, wExGdA);
    CHECK(exHi < -270.0, "a többletfázis kibontva −360° felé tart (20 kHz: %.1f°)", exHi);

    // (c) vegyes lánc: a minimálfázis a kiemeléseké, a többletfázis a mindentáteresztőé
    const auto hm = chainIr(mixed, 96000);
    p = computePhaseAnalysis(hm, 0.0, 48000);
    double wMinM = 0.0, wExM = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i) {
        if (p.freq[i] < 20.0f) continue;
        const double f = p.freq[i];
        wMinM = std::max(wMinM, std::fabs(wrapDeg(p.minPhaseDeg[i] - std::arg(chainAt(mp, f, sr)) * 180.0 / M_PI)));
        wExM = std::max(wExM, std::fabs(wrapDeg(p.excessPhaseDeg[i] - std::arg(chainAt(ap, f, sr)) * 180.0 / M_PI)));
    }
    std::printf("   -> vegyes lánc: minimálfázis ±%.3f°, többletfázis ±%.3f°\n", wMinM, wExM);
    CHECK(wMinM < 1.0 && wExM < 1.0, "vegyes lánc szétválasztva (%.3f°, %.3f°)", wMinM, wExM);

    // (d) minimálfázisú IR a vegyes láncból (késéssel és visszaverődéssel): amplitúdó ±0,1 dB, többletfázis ≈ 0
    std::vector<double> sig(96000, 0.0);
    sig[100] = 1.0;
    sig[100 + 240] = -0.4;   // 5 ms-os visszaverődés
    for (const auto& q : mixed) biquadRun(sig, q);
    const std::vector<float> orig(sig.begin(), sig.end());
    const std::vector<float> mpIr = minimumPhaseIr(orig, 48000);
    CHECK(mpIr.size() == orig.size(), "a minimálfázisú IR hossza az eredetié");
    const PhaseAnalysis po = computePhaseAnalysis(orig, 100.0, 48000);
    const PhaseAnalysis pm = computePhaseAnalysis(mpIr, 0.0, 48000);
    double wDb = 0.0, wExMp = 0.0;
    for (size_t i = 0; i < po.freq.size(); ++i) {
        if (po.freq[i] < 20.0f) continue;
        wDb = std::max(wDb, std::fabs(static_cast<double>(pm.magDb[i] - po.magDb[i])));
        wExMp = std::max(wExMp, std::fabs(static_cast<double>(pm.excessPhaseDeg[i])));
    }
    auto e99 = [](const std::vector<float>& v) {
        double tot = 0.0, acc = 0.0;
        for (float x : v) tot += static_cast<double>(x) * x;
        for (size_t i = 0; i < v.size(); ++i) {
            acc += static_cast<double>(v[i]) * v[i];
            if (acc >= 0.99 * tot) return i;
        }
        return v.size();
    };
    std::printf("   -> minimálfázisú IR: amplitúdó ±%.4f dB (20 Hz – 20 kHz), többletfázis ±%.3f°, 99 %% energia: "
                "%zu → %zu minta\n", wDb, wExMp, e99(orig), e99(mpIr));
    CHECK(wDb < 0.1, "a generált minimálfázisú IR amplitúdója ±0,1 dB-en belül (%.4f dB)", wDb);
    CHECK(wExMp < 2.0, "a generált IR minimálfázisú (többletfázis %.3f°)", wExMp);
    CHECK(e99(mpIr) < e99(orig), "a minimálfázisú IR energiája előbbre kerül");
    CHECK(minimumPhaseIr({}).empty() && minimumPhaseIr(std::vector<float>(64, 0.0f)).empty(),
          "üres vagy csupa nulla IR: nincs minimálfázisú IR");
}

static void testR3aFdwAndWindow() {
    std::printf("[25] R3a frekvenciafüggő ablak: N ciklusos ablak frekvenciánként, a késői visszaverődés kiesik\n");
    const uint32_t sr = 48000;
    // Az ablak súlyfüggvénye: 1 a referencián, a jobb oldal végén 0, előtte pozitív
    CHECK(fdwWeight(0.0, 10.0, 100.0) == 1.0 && fdwWeight(100.0, 10.0, 100.0) == 0.0 &&
              fdwWeight(99.9, 10.0, 100.0) > 0.0 && fdwWeight(-10.0, 10.0, 100.0) == 0.0 &&
              fdwWeight(-5.0, 10.0, 100.0) > 0.4,
          "az FDW-ablak alakja");
    // Dirac 10 ms-nál, 0,5-ös visszaverődés 10 ms-mal később
    std::vector<float> ir(48000, 0.0f);
    ir[480] = 1.0f;
    ir[960] = 0.5f;
    const double cycles = 15.0;
    const FdwResult r = computeFdw(ir, 480.0, sr, cycles);
    CHECK(r.ok && r.winMs.size() == r.freq.size() && r.cycles == cycles, "FDW (%zu pont)", r.freq.size());
    double wWin = 0.0;
    double hiLo = 1e9, hiHi = -1e9, loLo = 1e9, loHi = -1e9;
    for (size_t i = 0; i < r.freq.size(); ++i) {
        const double f = r.freq[i];
        if (f >= 20.0) wWin = std::max(wWin, std::fabs(r.winMs[i] / (cycles * 1000.0 / f) - 1.0));
        if (f >= 2000.0) { hiLo = std::min(hiLo, static_cast<double>(r.magDb[i])); hiHi = std::max(hiHi, static_cast<double>(r.magDb[i])); }
        if (f >= 20.0 && f <= 150.0) { loLo = std::min(loLo, static_cast<double>(r.magDb[i])); loHi = std::max(loHi, static_cast<double>(r.magDb[i])); }
    }
    size_t i1k = 0;
    for (size_t i = 0; i < r.freq.size(); ++i)
        if (std::fabs(r.freq[i] - 1000.0f) < std::fabs(r.freq[i1k] - 1000.0f)) i1k = i;
    std::printf("   -> ablak = %.0f ciklus (rel. eltérés %.2e; 1 kHz: %.3f ms); hullámosság 2 kHz felett %.4f dB, "
                "20–150 Hz %.2f dB\n", cycles, wWin, r.winMs[i1k], hiHi - hiLo, loHi - loLo);
    CHECK(wWin < 1e-4, "az ablak hossza frekvenciánként %.0f ciklus (rel. %.2e)", cycles, wWin);
    CHECK(hiHi - hiLo < 0.05, "2 kHz felett (ablak < 7,5 ms) a 10 ms-os visszaverődés kiesik (%.4f dB)", hiHi - hiLo);
    CHECK(loHi - loLo > 6.0, "mélyen (ablak ≥ 100 ms) a fésűszűrés megmarad (%.2f dB)", loHi - loLo);
    // A rendelkezésre álló IR-nél hosszabb ablak az IR végéig tart
    CHECK(std::fabs(r.winMs.front() - (47999.0 - 480.0) / 48.0) < 0.01, "10 Hz-en az ablak az IR végéig: %.2f ms",
          r.winMs.front());
    // Fázis: a referenciához igazítva a Dirac fázisa 0
    std::vector<float> dirac(48000, 0.0f);
    dirac[480] = 1.0f;
    const FdwResult rd = computeFdw(dirac, 480.0, sr, 6.0);
    double wPh = 0.0, wDb = 0.0;
    for (size_t i = 0; i < rd.freq.size(); ++i) {
        wPh = std::max(wPh, std::fabs(static_cast<double>(rd.phaseDeg[i])));
        wDb = std::max(wDb, std::fabs(static_cast<double>(rd.magDb[i])));
    }
    CHECK(wPh < 0.01 && wDb < 0.01, "Dirac: fázis %.4f°, amplitúdó %.4f dB", wPh, wDb);
    CHECK(!computeFdw(dirac, 480.0, sr, 0.0).ok && !computeFdw({}, 0.0, sr, 15.0).ok, "érvénytelen bemenet: nincs eredmény");

    // Rögzített ablak (window_ms) a fázisfajtáknál: 5 ms-os ablak → a 10 ms-os visszaverődés kiesik
    const PhaseAnalysis pw = computePhaseAnalysis(ir, 480.0, sr, 5.0);
    const PhaseAnalysis pf = computePhaseAnalysis(ir, 480.0, sr, 0.0);
    double rW = 0.0, rF = 0.0, mn = 1e9, mx = -1e9;
    for (size_t i = 0; i < pw.freq.size(); ++i) {
        rW = std::max(rW, std::fabs(static_cast<double>(pw.magDb[i])));
        mn = std::min(mn, static_cast<double>(pf.magDb[i]));
        mx = std::max(mx, static_cast<double>(pf.magDb[i]));
    }
    rF = mx - mn;
    std::printf("   -> 5 ms-os ablak: hullámosság %.4f dB (ablak nélkül %.2f dB)\n", rW, rF);
    CHECK(pw.ok && pw.windowMs == 5.0 && rW < 0.01 && rF > 6.0, "a rögzített ablak kizárja a visszaverődést");
}

static void testR3aSessionAndJson() {
    std::printf("[26] R3a a mérésvezénylőn át: mért IR → analysis_result az 5 új fajtára, minimálfázisú IR ±0,1 dB\n");
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomL.noiseLevel = 0.0f;
    w.roomL.acousticFilters = { { 1, 100.0f, 6.0f, 2.0f } };
    w.roomL.reverbBands.clear();
    w.roomL.reflections = { { 4.0f, 0.4f } };
    MeasurementSession s(fakeDeps(w));
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.keepIr = true;
    std::string err;
    CHECK(s.startMeasurement(cfg, "mic1", err), "mérés keepIr-rel");
    const std::string res = waitFor(w, s, "measurement_result", 25.0);
    CHECK(!res.empty(), "mérési eredmény");
    const int pid = static_cast<int>(jsonNum(res.substr(res.find("\"points\":[")), "id"));
    MeasurementSession::StoredIr ir;
    CHECK(s.getIr(pid, "left", ir), "a pont IR-je megvan");
    const uint32_t sr = MeasurementSession::kRate;

    AnalysisRequest rq;
    rq.kind = "phase";
    const std::string jp = analysisResultJson(rq, pid, "left", "p1", ir.ir, ir.peak, sr);
    const size_t nf = jsonArr(jp, "f").size();
    CHECK(jp.find("{\"type\":\"analysis_result\",\"kind\":\"phase\"") == 0 && jp.find("\"req\":\"p1\"") != std::string::npos &&
              nf > 500 && jsonArr(jp, "db").size() == nf && jsonArr(jp, "ph").size() == nf &&
              jsonArr(jp, "ph_unwrap").size() == nf && jsonNum(jp, "window_ms") == 0.0,
          "phase JSON: f/db/ph/ph_unwrap (%zu pont), window_ms 0", nf);
    rq.kind = "group_delay";
    rq.windowMs = 50.0;
    const std::string jg = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, sr);
    rq.kind = "min_phase";
    const std::string jm = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, sr);
    rq.kind = "excess";
    const std::string jx = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, sr);
    const auto gd = jsonArr(jg, "gd_ms"), mgd = jsonArr(jm, "gd_ms"), xgd = jsonArr(jx, "gd_ms");
    CHECK(gd.size() == nf && mgd.size() == nf && xgd.size() == nf && jsonArr(jm, "ph").size() == nf &&
              jsonArr(jx, "ph").size() == nf && jsonNum(jg, "window_ms") == 50.0,
          "group_delay / min_phase / excess JSON, window_ms 50");
    double wSum = 0.0;
    size_t valid = 0;
    for (size_t i = 0; i < nf; ++i) {
        if (!std::isfinite(gd[i]) || !std::isfinite(mgd[i]) || !std::isfinite(xgd[i])) continue;
        wSum = std::max(wSum, std::fabs(gd[i] - mgd[i] - xgd[i]));
        ++valid;
    }
    CHECK(valid > nf / 2 && wSum < 2e-4, "többlet-késl. = mért − minimál (eltérés %.6f ms, %zu pont)", wSum, valid);
    rq.kind = "fdw";
    rq.cycles = 6.0;
    const std::string jf = analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, sr);
    const auto fw = jsonArr(jf, "win_ms"), ff = jsonArr(jf, "f");
    CHECK(jsonNum(jf, "cycles") == 6.0 && fw.size() == nf && ff.size() == nf && jsonArr(jf, "ph").size() == nf &&
              std::fabs(fw[nf / 2] - 6000.0 / ff[nf / 2]) < 0.01,
          "fdw JSON: cycles 6, win_ms = 6/f");
    rq.cycles = 1e6;   // a határra vág
    CHECK(jsonNum(analysisResultJson(rq, pid, "left", "", ir.ir, ir.peak, sr), "cycles") == kFdwMaxCycles,
          "fdw: a ciklusszám a felső határra vágva");

    // A pont a mérőjel hosszát is megőrzi; ebből a minimálfázis érvényes sávja (1 s: 20 Hz – 17,2 kHz)
    const PhaseBand band = sweepValidBand(ir.sweepSec);
    CHECK(ir.sweepSec == 1.0 && std::fabs(band.hi - 17200.0) < 100.0, "a pont sweep-hossza %.2f s, érvényes sáv %.1f Hz – "
          "%.0f Hz", ir.sweepSec, band.lo, band.hi);
    // Minimálfázisú IR a mért IR-ből: amplitúdó ±0,1 dB a sávban (a sávszélektől 1/48 oktávval beljebb: a rácspont
    // ±1/96 oktávos sávja ne lógjon a tartott tartományba)
    const std::vector<float> mpIr = minimumPhaseIr(ir.ir, sr, band);
    const PhaseAnalysis po = computePhaseAnalysis(ir.ir, ir.peak, sr, 0.0, {}, 10.0, 20000.0, 48, band);
    const PhaseAnalysis pm = computePhaseAnalysis(mpIr, 0.0, sr, 0.0, {}, 10.0, 20000.0, 48, band);
    const double edge = std::pow(2.0, 1.0 / 48.0);
    double wDb = 0.0, wEx = 0.0;
    for (size_t i = 0; i < po.freq.size(); ++i) {
        if (po.freq[i] >= band.lo * edge && po.freq[i] <= band.hi / edge)
            wDb = std::max(wDb, std::fabs(static_cast<double>(pm.magDb[i] - po.magDb[i])));
        // A modell (késés + 100 Hz-es kiemelés + 0,4-es visszaverődés) minimálfázisú: a többletfázis ≈ 0. 200 Hz alatt
        // az 1 s-os sweep dekonvolúciója maga is torzít (25 Hz-en a mért amplitúdó 1,7 dB-lel eltér a modelltől);
        // ez a mérőjel hosszának korlátja, a felület alapból 3 s-mal mér (élő próba).
        if (po.freq[i] >= 200.0f && po.freq[i] <= 15000.0f && std::isfinite(po.excessPhaseDeg[i]))
            wEx = std::max(wEx, std::fabs(static_cast<double>(po.excessPhaseDeg[i])));
    }
    std::printf("   -> mért IR %.2f s: %zu pont; minimálfázisú IR amplitúdója ±%.4f dB; többletfázis 200 Hz – 15 kHz "
                "±%.3f°\n", ir.ir.size() / 48000.0, nf, wDb, wEx);
    CHECK(mpIr.size() == ir.ir.size() && wDb < 0.1, "a mért IR minimálfázisú változata ±0,1 dB (%.4f dB)", wDb);
    CHECK(wEx < 3.0, "a mérésvezénylőn át mért minimálfázisú modell többletfázisa ≈ 0 (%.3f°)", wEx);
}

static void testR3aBandEdgeHold() {
    std::printf("[27] R3a a mérőjel sávján kívüli szakadék nem ad ál-többletfázist (sávszél-tartás)\n");
    // Az érvényes sáv a sweep hosszából (a 20 ms-os ki-/beúsztatás alatt bejárt frekvenciák nélkül)
    const PhaseBand b3 = sweepValidBand(3.0), b05 = sweepValidBand(0.5), b0 = sweepValidBand(0.0);
    std::printf("   -> érvényes sáv: 3 s %.2f Hz – %.0f Hz, 0,5 s %.2f Hz – %.0f Hz, ismeretlen %.0f Hz – %.0f Hz\n", b3.lo,
                b3.hi, b05.lo, b05.hi, b0.lo, b0.hi);
    CHECK(std::fabs(b3.hi - 20000.0 * std::pow(2000.0, -0.02 / 3.0)) < 1.0 && b3.lo == kSweepEvalLoHz &&
              b05.hi < 15000.0 && b05.hi > 14500.0 && b05.lo == kSweepEvalLoHz && b0.lo == kSweepEvalLoHz &&
              b0.hi == kSweepEndHz,
          "sweepValidBand: f2·(f2/f1)^(−fade/T), alul 20 Hz, ismeretlen hossznál 20 Hz – 20 kHz");
    // Lineáris fázisú, 20 kHz-en sávkorlátos Dirac (mint a dekonvolvált IR): 20 kHz felett −140 dB, késés 1000 minta
    const uint32_t sr = 48000;
    const size_t n = 65536;
    const double delay = 1000.0;
    std::vector<std::complex<double>> X(n);
    for (size_t k = 0; k <= n / 2; ++k) {
        const double f = static_cast<double>(k) * sr / n;
        const double mag = f <= 20000.0 ? 1.0 : 1e-7;
        X[k] = std::polar(mag, -2.0 * M_PI * static_cast<double>(k) * delay / n);
        if (k > 0 && k < n / 2) X[n - k] = std::conj(X[k]);
    }
    std::vector<std::complex<double>> xt = X;
    fftRadix2(xt, true);
    std::vector<float> ir(n / 2);
    for (size_t i = 0; i < ir.size(); ++i) ir[i] = static_cast<float>(xt[i].real());

    const PhaseBand band = sweepValidBand(0.0);   // 20 Hz – 20 kHz
    const PhaseAnalysis p = computePhaseAnalysis(ir, delay, sr, 0.0, {}, 10.0, 20000.0, 48, band);
    double wPh = 0.0, wEx = 0.0, wMin = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i) {
        if (p.freq[i] < 20.0f || p.freq[i] > 15000.0f) continue;
        wPh = std::max(wPh, std::fabs(static_cast<double>(p.phaseDeg[i])));
        wMin = std::max(wMin, std::fabs(static_cast<double>(p.minPhaseDeg[i])));
        wEx = std::max(wEx, std::fabs(static_cast<double>(p.excessPhaseDeg[i])));
    }
    // Tartás nélkül ugyanez a spektrum 15 kHz-en nagy minimálfázist adna
    std::vector<std::complex<double>> Xs(n);
    for (size_t i = 0; i < ir.size(); ++i) Xs[i] = ir[i];
    fftRadix2(Xs, false);
    const size_t k15 = static_cast<size_t>(std::llround(15000.0 * n / sr));
    const double rawMin15 = minimumPhaseSpectrum(Xs).phase[k15] * 180.0 / M_PI;
    const double heldMin15 = minimumPhaseSpectrum(Xs, sr, band.lo, band.hi).phase[k15] * 180.0 / M_PI;
    std::printf("   -> 20 Hz – 15 kHz: mért fázis ±%.3f°, minimál ±%.3f°, többlet ±%.3f°; 15 kHz minimálfázis tartás "
                "nélkül %.1f°, tartással %.2f°\n", wPh, wMin, wEx, rawMin15, heldMin15);
    CHECK(wPh < 0.5, "a lineáris fázisú IR fázisa a referenciához 0 (%.3f°)", wPh);
    CHECK(wMin < 2.0 && wEx < 2.0, "sávszél-tartással a minimál- és a többletfázis ≈ 0 (%.3f°, %.3f°)", wMin, wEx);
    CHECK(std::fabs(rawMin15) > 30.0, "a teszt érzékeny: tartás nélkül a szakadék nagy fázist ad (%.1f°)", rawMin15);
    // A minimálfázisú IR amplitúdója a sávban változatlan
    const std::vector<float> mpIr = minimumPhaseIr(ir, sr, band);
    const PhaseAnalysis pm = computePhaseAnalysis(mpIr, 0.0, sr, 0.0, {}, 10.0, 20000.0, 48, band);
    double wDb = 0.0;
    for (size_t i = 0; i < p.freq.size(); ++i)
        if (p.freq[i] >= 20.0f && p.freq[i] <= 19000.0f)
            wDb = std::max(wDb, std::fabs(static_cast<double>(pm.magDb[i] - p.magDb[i])));
    CHECK(wDb < 0.1, "a minimálfázisú IR amplitúdója a sávban ±0,1 dB (%.4f dB)", wDb);
}

static void testJ4aMeasuredRawCurves() {
    std::printf("[28] J4a simítatlan mért görbe (measured_raw*_dbs) a measurement_result üzenetben\n");

    auto buildCurve = [](const std::vector<double>& freqs, const std::vector<double>& dbs) {
        std::vector<FreqPoint> out;
        out.reserve(freqs.size());
        for (size_t i = 0; i < freqs.size(); ++i)
            out.push_back({ static_cast<float>(freqs[i]), static_cast<float>(dbs[i]), 0.0f });
        return out;
    };

    auto maxDiffAfterSmooth = [&](const std::vector<double>& freqs, const std::vector<double>& raw,
                                  const std::vector<double>& smoothed, int frac) {
        CHECK(raw.size() == freqs.size() && smoothed.size() == freqs.size() && !freqs.empty(),
              "görbehosszak egyeznek (freqs=%zu, raw=%zu, smoothed=%zu)", freqs.size(), raw.size(), smoothed.size());
        const auto resmoothed = smoothSpectrum(buildCurve(freqs, raw), frac);
        double maxErr = 0.0;
        for (size_t i = 0; i < freqs.size(); ++i)
            maxErr = std::max(maxErr, std::fabs(static_cast<double>(resmoothed[i].magDb) - smoothed[i]));
        return maxErr;
    };

    // 1. Egy csatorna, smoothingFraction = 6: measured_raw_dbs megvan, smoothSpectrum(raw, 6) == measured_dbs (±0,02 dB)
    {
        FakeWorld w;
        w.roomL.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 100.0f, +6.0f, 3.0f }, { 1, 1000.0f, -10.0f, 5.0f } };
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 6;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "28.1 mérés indul (%s)", err.c_str());
        const std::string res = waitFor(w, s, "measurement_result", 15.0);
        CHECK(!res.empty(), "28.1 eredmény érkezett");
        const auto f = jsonArr(res, "freqs");
        const auto sm = jsonArr(res, "measured_dbs");
        const auto raw = jsonArr(res, "measured_raw_dbs");
        CHECK(raw.size() == f.size() && !raw.empty(), "28.1 measured_raw_dbs hossza == freqs (%zu vs %zu)", raw.size(), f.size());
        const double maxErr = maxDiffAfterSmooth(f, raw, sm, 6);
        std::printf("   -> 28.1 (1 csatorna, 1/6 okt): %zu pont, max eltérés smoothSpectrum(raw, 6) vs measured_dbs = %.4f dB\n",
                    f.size(), maxErr);
        CHECK(maxErr <= 0.02, "28.1 smoothSpectrum(nyers, 6) ±0,02 dB-en belül (kapott: %.4f dB)", maxErr);
    }

    // 2. Tényleg simítatlan: keskeny, mély 1 kHz bemélyedés (−18 dB, Q=8), smoothingFraction = 3
    {
        FakeWorld w;
        w.roomL.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 1000.0f, -18.0f, 8.0f } };
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 3;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "28.2 mérés indul (%s)", err.c_str());
        const std::string res = waitFor(w, s, "measurement_result", 15.0);
        CHECK(!res.empty(), "28.2 eredmény érkezett");
        const auto f = jsonArr(res, "freqs");
        const auto sm = jsonArr(res, "measured_dbs");
        const auto raw = jsonArr(res, "measured_raw_dbs");
        CHECK(raw.size() == f.size(), "28.2 measured_raw_dbs hossza egyezik");
        double minRaw = 1e9, minSm = 1e9;
        for (size_t i = 0; i < f.size(); ++i) {
            if (f[i] >= 800.0 && f[i] <= 1250.0) {
                minRaw = std::min(minRaw, raw[i]);
                minSm = std::min(minSm, sm[i]);
            }
        }
        const double diffDepth = minSm - minRaw;
        const double maxErr = maxDiffAfterSmooth(f, raw, sm, 3);
        std::printf("   -> 28.2 (keskeny bemélyedés 1 kHz, 1/3 okt): min(raw)=%.2f dB, min(measured)=%.2f dB, különbség=%.2f dB (maxErr=%.4f dB)\n",
                    minRaw, minSm, diffDepth, maxErr);
        CHECK(diffDepth >= 3.0, "28.2 nyers minimum legalább 3 dB-lel mélyebb a simítottnál (raw=%.2f, sm=%.2f, diff=%.2f dB)",
              minRaw, minSm, diffDepth);
        CHECK(maxErr <= 0.02, "28.2 smoothSpectrum(nyers, 3) ±0,02 dB-en belül (kapott: %.4f dB)", maxErr);
    }

    // 3. Több pont (3 pont, az egyikben 1 kHz −18 dB Q=8): teljesítményátlag és smoothSpectrum-egyezés
    {
        FakeWorld w;
        w.roomL.noiseLevel = 0.0f;
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 6;
        std::string lastRes;
        for (int pt = 0; pt < 3; ++pt) {
            w.roomL.acousticFilters.clear();
            if (pt == 1) w.roomL.acousticFilters = { { 1, 1000.0f, -18.0f, 8.0f } };
            { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
            std::string err;
            CHECK(s.startMeasurement(cfg, "mic1", err, /*append=*/pt > 0), "28.3 pont %d indul (%s)", pt + 1, err.c_str());
            lastRes = waitFor(w, s, "measurement_result", 15.0);
            CHECK(!lastRes.empty(), "28.3 pont %d eredmény érkezett", pt + 1);
        }
        const auto f = jsonArr(lastRes, "freqs");
        const auto sm = jsonArr(lastRes, "measured_dbs");
        const auto raw = jsonArr(lastRes, "measured_raw_dbs");
        const double maxErr = maxDiffAfterSmooth(f, raw, sm, 6);
        const double raw1k = respAt(buildCurve(f, raw), 1000.0f);
        std::printf("   -> 28.3 (3 pont, egy bemélyedéssel): 1 kHz nyers átlag=%+.2f dB (várt ~ -1,7 dB, > -3 dB), maxErr=%.4f dB\n",
                    raw1k, maxErr);
        CHECK(maxErr <= 0.02, "28.3 3 pontos smoothSpectrum(nyers, 6) ±0,02 dB-en belül (kapott: %.4f dB)", maxErr);
        CHECK(raw1k > -3.0 && raw1k < -0.5, "28.3 3 pontos teljesítményátlag 1 kHz-en: %+.2f dB (egy mély pont nem viszi −3 dB alá)", raw1k);
    }

    // 4. „both”: measured_raw_left_dbs és measured_raw_right_dbs csatornánként is ±0,02 dB-en belül
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 60.0f, +8.0f, 4.0f }, { 1, 1000.0f, -14.0f, 6.0f } };
        w.roomR.acousticFilters = { { 1, 90.0f, +7.0f, 4.0f }, { 1, 2000.0f, -12.0f, 6.0f } };
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.channel = "both";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 6;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "28.4 both mérés indul (%s)", err.c_str());
        const std::string res = waitFor(w, s, "measurement_result", 20.0);
        CHECK(!res.empty(), "28.4 both eredmény érkezett");
        const auto f = jsonArr(res, "freqs");
        const auto sm = jsonArr(res, "measured_dbs");
        const auto raw = jsonArr(res, "measured_raw_dbs");
        const auto smL = jsonArr(res, "measured_left_dbs");
        const auto smR = jsonArr(res, "measured_right_dbs");
        const auto rawL = jsonArr(res, "measured_raw_left_dbs");
        const auto rawR = jsonArr(res, "measured_raw_right_dbs");
        CHECK(rawL.size() == f.size() && rawR.size() == f.size(),
              "28.4 measured_raw_left/right_dbs jelen van és egyezik a freqs hosszával (%zu, %zu vs %zu)",
              rawL.size(), rawR.size(), f.size());
        const double errAll = maxDiffAfterSmooth(f, raw, sm, 6);
        const double errL = maxDiffAfterSmooth(f, rawL, smL, 6);
        const double errR = maxDiffAfterSmooth(f, rawR, smR, 6);
        std::printf("   -> 28.4 (both, 1/6 okt): maxErr közös=%.4f dB, bal=%.4f dB, jobb=%.4f dB\n", errAll, errL, errR);
        CHECK(errAll <= 0.02 && errL <= 0.02 && errR <= 0.02,
              "28.4 both csatornánkénti smoothSpectrum ±0,02 dB (közös=%.4f, L=%.4f, R=%.4f)", errAll, errL, errR);
    }

    // 5. recompute más simítással (6 -> 12): measured_dbs változik, measured_raw_dbs alakja ±0,02 dB-en belül állandó
    {
        FakeWorld w;
        w.roomL.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 1000.0f, -18.0f, 8.0f }, { 1, 80.0f, +8.0f, 5.0f } };
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 1.0f;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 6;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "28.5 mérés indul (%s)", err.c_str());
        const std::string res6 = waitFor(w, s, "measurement_result", 15.0);
        CHECK(!res6.empty(), "28.5 kezdő eredmény érkezett");

        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        MeasureConfig cfg12 = cfg;
        cfg12.smoothingFraction = 12;
        CHECK(s.recompute(cfg12, err), "28.5 recompute 1/12 indul (%s)", err.c_str());
        const std::string res12 = waitFor(w, s, "measurement_result", 3.0);
        CHECK(!res12.empty(), "28.5 recompute 1/12 eredmény érkezett");

        const auto f = jsonArr(res12, "freqs");
        const auto sm6 = jsonArr(res6, "measured_dbs");
        const auto sm12 = jsonArr(res12, "measured_dbs");
        const auto raw6 = jsonArr(res6, "measured_raw_dbs");
        const auto raw12 = jsonArr(res12, "measured_raw_dbs");
        CHECK(raw6.size() == f.size() && raw12.size() == f.size(), "28.5 nyers görbék hossza egyezik");

        double maxSmChange = 0.0;
        double sumRawDiff = 0.0;
        for (size_t i = 0; i < f.size(); ++i) {
            maxSmChange = std::max(maxSmChange, std::fabs(sm12[i] - sm6[i]));
            sumRawDiff += (raw12[i] - raw6[i]);
        }
        const double meanRawShift = sumRawDiff / static_cast<double>(f.size());
        double maxShapeDev = 0.0;
        for (size_t i = 0; i < f.size(); ++i)
            maxShapeDev = std::max(maxShapeDev, std::fabs((raw12[i] - raw6[i]) - meanRawShift));
        const double maxErr12 = maxDiffAfterSmooth(f, raw12, sm12, 12);
        std::printf("   -> 28.5 (recompute 1/6 -> 1/12): max |Δmeasured|=%.2f dB, nyers eltolás=%+.4f dB, alakeltérés=%.4f dB, maxErr12=%.4f dB\n",
                    maxSmChange, meanRawShift, maxShapeDev, maxErr12);
        CHECK(maxSmChange > 0.5, "28.5 measured_dbs érdemben megváltozott (max %.2f dB)", maxSmChange);
        CHECK(std::fabs(meanRawShift) <= 1.0, "28.5 nyers görbe átlagos eltolása <= 1 dB (kapott: %+.4f dB)", meanRawShift);
        CHECK(maxShapeDev <= 0.02, "28.5 nyers görbe alakja változatlan ±0,02 dB-en belül (kapott: %.4f dB)", maxShapeDev);
        CHECK(maxErr12 <= 0.02, "28.5 smoothSpectrum(új nyers, 12) == measured_dbs ±0,02 dB (kapott: %.4f dB)", maxErr12);
    }
}

/**
 * J2: álmikrofon, amelynek az indítása „beragad” (a rendszerhívás nem tér vissza, amíg a kaput ki nem nyitjuk). Ugyanazt
 * a kézfogást használja, mint a WASAPI-felvevő (mic_start_handshake.hpp): időtúllépésnél "timeout", a szál leválik.
 */
struct HangGate {
    std::mutex m;
    std::condition_variable cv;
    bool open = false;
    std::atomic<int> alive{0};        // még élő (beragadt vagy takarító) szálak
    std::atomic<int> lateStarted{0};  // lemondás után mégis „elindult” szálak (nem szabad felvenniük)
    void release() {
        { std::lock_guard<std::mutex> lk(m); open = true; }
        cv.notify_all();
    }
};

class HangingMic final : public MicCapture {
public:
    HangingMic(std::shared_ptr<HangGate> g, int timeoutMs) : gate_(std::move(g)), timeoutMs_(timeoutMs) {}
    std::vector<InputDevice> listInputs(bool) override { return {}; }
    bool start(const std::string&, uint32_t, double, std::string& error) override {
        auto hs = std::make_shared<MicStartHandshake>();
        auto g = gate_;
        g->alive++;
        std::thread([hs, g] {
            {
                std::unique_lock<std::mutex> lk(g->m);
                g->cv.wait(lk, [&] { return g->open; });
            }
            if (hs->markStarted()) g->lateStarted++;
            hs->markEnded();
            g->alive--;
        }).detach();
        return hs->wait(std::chrono::milliseconds(timeoutMs_), error) == MicStartHandshake::Outcome::Started;
    }
    std::vector<float> stop() override { return {}; }
    bool running() const override { return false; }
    float takePeak() override { return 0.0f; }
    size_t recordedFrames() const override { return 0; }

private:
    std::shared_ptr<HangGate> gate_;
    int timeoutMs_;
};

// K9: AUDCLNT_E_DEVICE_INVALIDATED az eszköz lekérése utáni lépéseknél → egyszer újrapróbáljuk (a valódi
// `openWasapiWithRetry`, ál-megnyitóval).
static void testK9MicStartRetry() {
    std::printf("[K9] Mikrofonindítás: érvénytelenné vált eszköznél egy újrapróbálás\n");
    const int32_t invalid = static_cast<int32_t>(0x88890004u);
    struct Run {
        int opens = 0, waits = 0;
        WasapiOpenResult result;
    };
    // a kísérletek eredményei sorban; `keepGoing`: a várakozás alatt nem mondott le a hívó
    auto run = [](const std::vector<WasapiOpenResult>& attempts, bool keepGoing) {
        Run r;
        r.result = openWasapiWithRetry(
            [&] { return attempts[std::min<size_t>(static_cast<size_t>(r.opens++), attempts.size() - 1)]; },
            [&](const WasapiOpenResult&) { ++r.waits; return keepGoing; });
        return r;
    };
    const WasapiOpenResult ok{ true };
    auto failAt = [](WasapiStep st, uint32_t hr) { return WasapiOpenResult{ false, false, st, static_cast<int32_t>(hr) }; };

    for (const WasapiStep st : { WasapiStep::Activate, WasapiStep::Initialize, WasapiStep::GetService, WasapiStep::Start }) {
        const Run r = run({ failAt(st, 0x88890004u), ok }, true);
        CHECK(r.result.ok && r.opens == 2 && r.waits == 1, "K9 %s érvénytelen, majd siker: elindul (%d kísérlet)",
              wasapiStepName(st), r.opens);
    }
    const Run twice = run({ failAt(WasapiStep::Start, 0x88890004u), failAt(WasapiStep::Activate, 0x88890004u), ok }, true);
    CHECK(!twice.result.ok && twice.opens == 2 && twice.result.step == WasapiStep::Activate && twice.result.hr == invalid,
          "K9 kétszer érvénytelen: hiba a második kísérlet lépésével (%d kísérlet)", twice.opens);
    for (const uint32_t other : { 0x8889000Au, 0x80070005u, 0x80004005u }) {   // foglalt, tiltott, E_FAIL
        const Run r = run({ failAt(WasapiStep::Initialize, other), ok }, true);
        CHECK(!r.result.ok && r.opens == 1 && r.waits == 0, "K9 0x%08X: nincs újrapróbálás", other);
    }
    CHECK(run({ failAt(WasapiStep::GetDevice, 0x88890004u), ok }, true).opens == 1, "K9 eszközlekérés: nincs újrapróbálás");
    CHECK(run({ ok }, true).opens == 1, "K9 siker elsőre: egy kísérlet");
    const Run gone = run({ failAt(WasapiStep::Start, 0x88890004u), ok }, false);
    CHECK(!gone.result.ok && gone.opens == 1, "K9 a várakozás alatt lemondott hívó: nincs második kísérlet");
    CHECK(run({ WasapiOpenResult{ false, true }, ok }, true).opens == 1, "K9 lemondott kísérlet: nincs újrapróbálás");

    // A napló az új kísérlet lépéseit mutatja, az előzőéit nem
    WasapiStartTrace t;
    for (int i = 0; i < kWasapiStepCount; ++i) t.set(static_cast<WasapiStep>(i), 0);
    t.restartFromDevice();
    t.set(WasapiStep::GetDevice, static_cast<int32_t>(0x80070490u));
    const std::string line = formatWasapiStartLog(t, "no_device", 320, false);
    CHECK(line.find("Enumerator=0x00000000 GetDevice=0x80070490 |") != std::string::npos, "K9 napló: %s", line.c_str());
    std::printf("   -> újrapróbálás csak érvénytelenné vált eszköznél, egyszer\n");
}

static void testJ2WasapiErrorsAndStartTimeout() {
    std::printf("[29] J2 mikrofonindítás: HRESULT -> hibakód, naplósor, időtúllépés leválasztott szállal, MIC_timeout\n");

    // 29.1 Leképezés. A HRESULT-ok itt szándékosan literálok (a Windows-fejlécek értékei), nem a fejléc állandói.
    struct Case { WasapiStep step; uint32_t hr; const char* code; };
    const Case cases[] = {
        { WasapiStep::GetDevice, 0x80070490u, "no_device" },    // E_NOTFOUND (nincs aktív felvevő végpont / rossz azonosító)
        { WasapiStep::Activate, 0x88890004u, "no_device" },     // AUDCLNT_E_DEVICE_INVALIDATED (kihúzva / újracsatlakozik)
        { WasapiStep::Initialize, 0x88890004u, "no_device" },
        { WasapiStep::Activate, 0x80070005u, "permission" },    // E_ACCESSDENIED (adatvédelmi tiltás)
        { WasapiStep::Initialize, 0x80070005u, "permission" },
        { WasapiStep::Initialize, 0x8889000Au, "busy" },        // AUDCLNT_E_DEVICE_IN_USE
        { WasapiStep::Activate, 0x8889000Au, "busy" },
        { WasapiStep::Initialize, 0x8889000Eu, "busy" },        // AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED
        { WasapiStep::Initialize, 0x88890008u, "format" },      // AUDCLNT_E_UNSUPPORTED_FORMAT
        { WasapiStep::Enumerator, 0x80040154u, "backend" },     // REGDB_E_CLASSNOTREG
        { WasapiStep::Activate, 0x80004005u, "backend" },       // E_FAIL (régen: „busy”)
        { WasapiStep::Initialize, 0x80070057u, "backend" },     // E_INVALIDARG (régen: „format”)
        { WasapiStep::Initialize, 0x88890010u, "backend" },     // AUDCLNT_E_SERVICE_NOT_RUNNING
        { WasapiStep::Start, 0x8889000Fu, "backend" },          // AUDCLNT_E_ENDPOINT_CREATE_FAILED
        { WasapiStep::GetDevice, 0x00000000u, "no_device" },    // S_OK, de nincs eszköz
        { WasapiStep::Start, 0x00000000u, "backend" },
    };
    for (const auto& c : cases) {
        const std::string got = wasapiStartErrorCode(c.step, static_cast<int32_t>(c.hr));
        CHECK(got == c.code, "29.1 %s 0x%08X -> %s (várt: %s)", wasapiStepName(c.step), c.hr, got.c_str(), c.code);
    }
    CHECK(hrHex(static_cast<int32_t>(0x88890004u)) == "0x88890004", "29.1 hex: %s", hrHex(static_cast<int32_t>(0x88890004u)).c_str());
    std::printf("   -> 29.1 %zu HRESULT -> kód eset rendben\n", sizeof(cases) / sizeof(cases[0]));

    // 29.2 Naplósor: a feloldott eszköz, a lépések HRESULT-ja hexában, az idő és az eredmény
    {
        WasapiStartTrace t;
        t.requestedDefault = true;
        t.deviceId = "{0.0.1.00000000}.{abc}";
        t.deviceName = "Mikrofon (USB Audio)";
        t.set(WasapiStep::Enumerator, 0);
        t.set(WasapiStep::GetDevice, 0);
        const std::string to = formatWasapiStartLog(t, "timeout", 10003, true);
        std::printf("   -> 29.2 %s\n", to.c_str());
        CHECK(to.find("\"Mikrofon (USB Audio)\" (alapértelmezett)") != std::string::npos, "29.2 név és alapértelmezett: %s", to.c_str());
        CHECK(to.find("id={0.0.1.00000000}.{abc}") != std::string::npos, "29.2 feloldott azonosító: %s", to.c_str());
        CHECK(to.find("GetDevice=0x00000000 Activate=függőben") != std::string::npos, "29.2 függő lépés: %s", to.c_str());
        CHECK(to.find("| 10003 ms | timeout") != std::string::npos, "29.2 idő és eredmény: %s", to.c_str());

        t.set(WasapiStep::Activate, 0);
        t.set(WasapiStep::Initialize, static_cast<int32_t>(0x88890008u));
        const std::string fe = formatWasapiStartLog(t, wasapiStartErrorCode(WasapiStep::Initialize, static_cast<int32_t>(0x88890008u)), 57, false);
        std::printf("   -> 29.2 %s\n", fe.c_str());
        CHECK(fe.find("Initialize=0x88890008 |") != std::string::npos && fe.find("GetService") == std::string::npos &&
              fe.find("függőben") == std::string::npos, "29.2 hibás lépés a végén, a többi nincs kiírva: %s", fe.c_str());
        CHECK(fe.find("| 57 ms | format") != std::string::npos, "29.2 hibakód: %s", fe.c_str());
    }

    // 29.3 Kézfogás: indulás és hiba időben
    {
        auto hs = std::make_shared<MicStartHandshake>();
        std::thread th([hs] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); hs->markStarted(); });
        std::string err;
        CHECK(hs->wait(std::chrono::milliseconds(5000), err) == MicStartHandshake::Outcome::Started && err.empty(), "29.3 indulás");
        th.join();
        auto hf = std::make_shared<MicStartHandshake>();
        std::thread tf([hf] { hf->markFailed("permission"); hf->markFailed("busy"); });
        CHECK(hf->wait(std::chrono::milliseconds(5000), err) == MicStartHandshake::Outcome::Failed && err == "permission",
              "29.3 hiba: az első kód marad (%s)", err.c_str());
        tf.join();
        CHECK(!hf->abandoned(), "29.3 hibánál nincs lemondás");
    }

    // 29.4 Kézfogás: a beragadt szál időtúllépés után leválik; a hívó állapota megszűnhet, a szál később sem indul el,
    // és a saját példányát maga engedi el (a weak_ptr lejár).
    {
        auto gate = std::make_shared<HangGate>();
        auto hs = std::make_shared<MicStartHandshake>();
        std::weak_ptr<MicStartHandshake> weak = hs;
        gate->alive++;
        std::thread([hs, gate] {
            {
                std::unique_lock<std::mutex> lk(gate->m);
                gate->cv.wait(lk, [&] { return gate->open; });
            }
            if (hs->markStarted()) gate->lateStarted++;
            hs->markEnded();
            gate->alive--;
        }).detach();
        std::string err;
        const auto t0 = std::chrono::steady_clock::now();
        const auto out = hs->wait(std::chrono::milliseconds(150), err);
        const double waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(out == MicStartHandshake::Outcome::TimedOut && err == "timeout", "29.4 időtúllépés: %s", err.c_str());
        CHECK(waited >= 140.0 && waited < 5000.0, "29.4 a hívó a határig vár, nem tovább (%.0f ms)", waited);
        CHECK(hs->abandoned(), "29.4 lemondott");
        hs.reset();   // a hívó oldala megszűnik (mint a felvevő objektum), a szál még fut
        CHECK(!weak.expired(), "29.4 a leválasztott szál életben tartja a saját állapotát");
        gate->release();
        for (int i = 0; i < 250 && (gate->alive.load() > 0 || !weak.expired()); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK(gate->alive.load() == 0, "29.4 a leválasztott szál véget ért");
        CHECK(gate->lateStarted.load() == 0, "29.4 lemondás után a szál nem indult el");
        CHECK(weak.expired(), "29.4 a szál a végén elengedte az állapotot (nincs szivárgás)");
    }

    // 29.5 A mérésvezénylőn át: MIC_timeout (step "microphone"), a lánc érintetlen, és utána új mérés nem kap BUSY-t
    {
        FakeWorld w;
        auto gate = std::make_shared<HangGate>();
        SessionDeps d = fakeDeps(w);
        d.makeMic = [gate]() -> std::unique_ptr<MicCapture> { return std::make_unique<HangingMic>(gate, 200); };
        {
            MeasurementSession s(d);
            MeasureConfig cfg;
            cfg.durationSec = 1.0f;
            cfg.channel = "left";
            cfg.targetType = "flat";
            for (int round = 1; round <= 2; ++round) {
                std::string err;
                CHECK(s.startMeasurement(cfg, "default", err), "29.5 %d. mérés elindul (nem BUSY: %s)", round, err.c_str());
                const std::string e = waitFor(w, s, "measurement_error", 5.0);
                CHECK(e.find("\"error\":\"MIC_timeout\"") != std::string::npos && e.find("\"step_id\":\"microphone\"") != std::string::npos,
                      "29.5 %d. MIC_timeout: %s", round, e.c_str());
                CHECK(e.find("nem indult el időben") != std::string::npos, "29.5 magyarázó szöveg: %s", e.c_str());
                for (int i = 0; i < 250 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
                CHECK(!s.busy(), "29.5 %d. a mérés véget ért, a vezénylő szabad", round);
                std::lock_guard<std::mutex> lk(w.mu);
                CHECK(w.bypassOn == 0 && w.bypassOff == 0, "29.5 a lánc nem került mérési módba");
                w.posts.clear();
            }
        }
        CHECK(gate->alive.load() == 2, "29.5 a két beragadt indítás még függ (%d)", gate->alive.load());
        gate->release();
        for (int i = 0; i < 250 && gate->alive.load() > 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK(gate->alive.load() == 0 && gate->lateStarted.load() == 0, "29.5 a leválasztott szálak elindulás nélkül kiléptek");
        std::printf("   -> 29.5 két egymás utáni időtúllépés: MIC_timeout, BUSY nélkül\n");
    }
}

// ---- K1: bemelegítés a mérőjel és a szintpróba elején ----

struct K1Run {
    std::string res;                          // measurement_result (üres: nem jött)
    std::string err;                          // az első measurement_error, ha jött
    MeasurementSession::StoredIr irL, irR;
    bool hasL = false, hasR = false;
    std::string respL;                        // measurement_response a bal (egycsatornás méréskor az egyetlen) IR-ből
    std::vector<float> playedL, playedR;      // a lejátszott mérőjel-WAV
    std::vector<std::pair<double, std::string>> timed;   // (idő az indítástól, üzenet)
};

/** Egy mérés a valódi MeasurementSession-nel, bemelegítéssel vagy anélkül (SessionDeps::warmup). */
static K1Run k1Measure(FakeWorld& w, const MeasureConfig& cfg, bool warmup, double maxSec = 40.0) {
    K1Run r;
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    SessionDeps d = fakeDeps(w);
    d.warmup = warmup;
    const auto t0 = std::chrono::steady_clock::now();
    auto timed = std::make_shared<std::vector<std::pair<double, std::string>>>();
    d.post = [&w, t0, timed](const std::string& s) {
        std::lock_guard<std::mutex> lk(w.mu);
        w.posts.push_back(s);
        timed->push_back({ std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), s });
    };
    MeasurementSession s(d);
    std::string err;
    CHECK(s.startMeasurement(cfg, "mic1", err), "K1: a mérés elindul (%s)", err.c_str());
    r.res = waitFor(w, s, "measurement_result", maxSec);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    {
        std::lock_guard<std::mutex> lk(w.mu);
        for (const auto& p : w.posts)
            if (r.err.empty() && p.find("measurement_error") != std::string::npos) r.err = p;
        r.playedL = w.playedL;
        r.playedR = w.playedR;
        r.timed = *timed;
    }
    if (!r.res.empty()) {
        const int pid = static_cast<int>(jsonNum(r.res.substr(r.res.find("\"points\":[")), "id"));
        r.hasL = s.getIr(pid, cfg.channel == "right" ? "right" : "left", r.irL);
        if (cfg.channel == "both") r.hasR = s.getIr(pid, "right", r.irR);
        r.respL = s.responseJson(pid, cfg.channel == "right" ? "right" : "left", {});
    }
    return r;
}

/** Két eredmény görbéjének (key) legnagyobb eltérése dB-ben fLo..fHi között; 1e9, ha valamelyik hiányzik. */
static double k1CurveDiff(const std::string& a, const std::string& b, const char* key, double fLo = 30.0, double fHi = 16000.0,
                          const char* freqKey = "freqs", double* atHz = nullptr) {
    const auto fa = jsonArr(a, freqKey), ma = jsonArr(a, key), fb = jsonArr(b, freqKey), mb = jsonArr(b, key);
    if (fa.size() < 100 || fa.size() != ma.size() || fb.size() != fa.size() || mb.size() != ma.size()) return 1e9;
    double md = 0.0;
    for (size_t i = 0; i < fa.size(); ++i)
        if (fa[i] >= fLo && fa[i] <= fHi && !std::isnan(ma[i]) && !std::isnan(mb[i]) && std::fabs(ma[i] - mb[i]) > md) {
            md = std::fabs(ma[i] - mb[i]);
            if (atHz) *atHz = fa[i];
        }
    return md;
}

/** Két hosszú IR eltérése az első len mintán (mindkettő 10 ms-mal a csúcs előtt kezdődik), a csúcshoz viszonyítva, dB. */
static double k1IrDiffDb(const MeasurementSession::StoredIr& a, const MeasurementSession::StoredIr& b, size_t len) {
    len = std::min({ len, a.ir.size(), b.ir.size() });
    const size_t pa = static_cast<size_t>(std::lround(a.peak));
    if (len == 0 || pa >= a.ir.size()) return 0.0;
    double ss = 0.0;
    for (size_t i = 0; i < len; ++i) ss += (static_cast<double>(a.ir[i]) - b.ir[i]) * (static_cast<double>(a.ir[i]) - b.ir[i]);
    return 20.0 * std::log10(std::max(1e-12, std::sqrt(ss / static_cast<double>(len)) / std::fabs(a.ir[pa])));
}

// S3 / L1: a Windows-mikrofon nyers (RAW) módjának döntései – platformfüggetlen rész (mic_raw_state.hpp, apo_names.hpp)
static void testS3MicRawState() {
    std::printf("[S3] Nyers mikrofonmód: hangjavítás-besorolás, RAW-visszalépés, naplósor\n");

    // S3.1 Hangjavítások a Registry szerint. Az első eset a tulajdonos gépén mért valódi lánc (L0, 2026-12-21).
    {
        CaptureFxRegistry r;
        r.keyReadable = true;   // Disable_SysFx nincs: a Windows alapja, bekapcsolva
        r.apoClasses = {"EqualizerAPO Pre-Mix Class", "RtkRecSFX2 Class", "RtkRecVolMFX2 Class", "RtkRecMFX2 Class",
                        "RtkRecInvVolMFX2 Class", "RtkRecEFX2 Class"};
        const MicFxResult f = classifyCaptureFx(r);
        CHECK(f.fx == MicFx::On && f.eqApo && f.vendorApos == 5, "S3.1 valódi lánc: fx=%s eqapo=%d gyártói=%d\n",
              micFxName(f.fx), f.eqApo, f.vendorApos);
        r.disableSysFx = 1;
        const MicFxResult off = classifyCaptureFx(r);
        CHECK(off.fx == MicFx::Off && !off.eqApo && off.vendorApos == 0, "S3.1 kikapcsolt hangjavítás: fx=%s eqapo=%d\n",
              micFxName(off.fx), off.eqApo);
        r.disableSysFx = 0;
        CHECK(classifyCaptureFx(r).fx == MicFx::On, "S3.1 Disable_SysFx = 0: bekapcsolva\n");
    }
    {
        CaptureFxRegistry r;
        r.keyMissing = true;
        CHECK(classifyCaptureFx(r).fx == MicFx::Off, "S3.1 nincs FxProperties kulcs: off\n");
        CaptureFxRegistry u;   // a kulcs nem olvasható
        CHECK(classifyCaptureFx(u).fx == MicFx::Unknown, "S3.1 olvashatatlan kulcs: unknown\n");
        CaptureFxRegistry e;
        e.keyReadable = true;
        CHECK(classifyCaptureFx(e).fx == MicFx::Off, "S3.1 üres lánc: off\n");
        e.apoClasses = {"WM LFX APO", "Microsoft Audio Engine"};
        CHECK(classifyCaptureFx(e).fx == MicFx::Unknown, "S3.1 csak rendszerszintű APO: unknown\n");
        e.apoClasses = {"EqualizerAPO Post-Mix Class"};
        const MicFxResult q = classifyCaptureFx(e);
        CHECK(q.fx == MicFx::On && q.eqApo && q.vendorApos == 0, "S3.1 csak Equalizer APO: on, eqapo\n");
    }
    // A közös osztálynév-szűrő keskeny és széles szövegre egyformán dönt (a lejátszóoldal a szélest használja)
    CHECK(aqulify::apo::isVendorApoClassName(std::string("RtkRecSFX2 Class")) && aqulify::apo::isVendorApoClassName(std::wstring(L"RtkRecSFX2 Class")) &&
              !aqulify::apo::isVendorApoClassName(std::string("EqualizerAPO Pre-Mix Class")) &&
              !aqulify::apo::isVendorApoClassName(std::wstring(L"WM GFX APO")) && !aqulify::apo::isVendorApoClassName(std::string()) &&
              aqulify::apo::isEqApoClassName(std::wstring(L"EqualizerAPO Pre-Mix Class")) && !aqulify::apo::isEqApoClassName(std::string("Equalizer")),
          "S3.1 osztálynév-szűrő\n");

    // S3.2 Visszalépés RAW nélkül: csak formátum- vagy illesztőhibánál
    struct Fb { uint32_t hr; bool retry; };
    const Fb fbs[] = {
        {0x88890027u, true},    // AUDCLNT_E_RAW_MODE_UNSUPPORTED
        {0x80070057u, true},    // E_INVALIDARG
        {0x88890008u, true},    // AUDCLNT_E_UNSUPPORTED_FORMAT
        {0x80004005u, true},    // E_FAIL
        {0x80070005u, false},   // E_ACCESSDENIED: RAW nélkül is tiltott
        {0x88890004u, false},   // AUDCLNT_E_DEVICE_INVALIDATED
        {0x8889000Au, false},   // AUDCLNT_E_DEVICE_IN_USE
        {0x80070490u, false},   // E_NOTFOUND
        {0x00000000u, false},   // S_OK
    };
    for (const auto& c : fbs)
        CHECK(rawFallbackNeeded(static_cast<int32_t>(c.hr)) == c.retry, "S3.2 0x%08X -> újrapróba %d (várt %d)\n", c.hr,
              rawFallbackNeeded(static_cast<int32_t>(c.hr)), c.retry);
    CHECK(wasapi_hr::kRawModeUnsupported == static_cast<int32_t>(0x88890027u), "S3.2 RAW-hibakód állandója\n");

    // S3.3 Naplósor: RAW-rész a lépések után, az idő előtt; NotApplicable-nél a sor bitre a régi
    {
        WasapiStartTrace t;
        t.deviceId = "{0.0.1.00000000}.{abc}";
        t.deviceName = "Mikrofon tömb";
        for (int i = 0; i < kWasapiStepCount; ++i) t.set(static_cast<WasapiStep>(i), 0);
        CHECK(formatWasapiStartLog(t, "ok", 41, false) == formatWasapiStartLog(t, "ok", 41, false, formatMicRawLog(MicRawInfo{})),
              "S3.3 NotApplicable: a naplósor változatlan\n");
        MicRawInfo a;
        a.state = MicRawState::Active;
        a.reported = RawReported::Yes;
        a.fx.fx = MicFx::On;
        a.fx.eqApo = true;
        a.fx.vendorApos = 5;
        const std::string la = formatWasapiStartLog(t, "ok", 41, false, formatMicRawLog(a));
        std::printf("   -> S3.3 %s\n", la.c_str());
        CHECK(la.find("Start=0x00000000 | raw=active bejelentve=igen fx=on eqapo=igen gyartoi_apo=5 | 41 ms | ok") !=
                  std::string::npos, "S3.3 aktív RAW: %s\n", la.c_str());
        MicRawInfo u;
        u.state = MicRawState::Unsupported;
        u.hrRequest = static_cast<int32_t>(0x88890027u);
        u.fx.fx = MicFx::Unknown;
        CHECK(formatMicRawLog(u) == "raw=unsupported(0x88890027) bejelentve=? fx=unknown", "S3.3 elutasítva: %s\n",
              formatMicRawLog(u).c_str());
        MicRawInfo f;
        f.state = MicRawState::Failed;
        f.hrRawInit = static_cast<int32_t>(0x80070057u);
        f.reported = RawReported::No;
        f.fx.fx = MicFx::Off;
        CHECK(formatMicRawLog(f) == "raw=failed(0x80070057) bejelentve=nem fx=off", "S3.3 RAW-val bukott: %s\n",
              formatMicRawLog(f).c_str());
    }

    // S3.4 A felvevő alapértéke: nem Windows-felvevő (és telefonos mikrofon) NotApplicable
    {
        struct Dummy final : MicCapture {
            std::vector<InputDevice> listInputs(bool) override { return {}; }
            bool start(const std::string&, uint32_t, double, std::string&) override { return false; }
            std::vector<float> stop() override { return {}; }
            bool running() const override { return false; }
            float takePeak() override { return 0.0f; }
            size_t recordedFrames() const override { return 0; }
        } d;
        CHECK(d.rawInfo().state == MicRawState::NotApplicable, "S3.4 alapérték: NotApplicable\n");
    }
    std::printf("   -> S3 rendben\n");
}

// ---------------------------------------------------------------------------------------------------------------
// S3 L2: brummbecslés és -kivonás (room/hum_remove.hpp). Szintetikus felvétel a mérés fájlelrendezésével: 1,5 s
// csend, 3 s-os 10 Hz – 20 kHz sweep −20 dBFS-en (both: 1 s szünet és a második sweep), 1,5 s farok; 100 ms
// rendszerkésés; +8 dB-es, 50 Hz-es szobamódus (Q = 4); fehér zaj −60 dBFS (RMS). A brumm külön harmonikusonként
// készül, így a kivonás utáni maradék harmonikusonként mérhető.
namespace s3hum {

constexpr uint32_t kSr = 48000;

struct HumSpec {
    double f0 = 50.0;                         // Hz a felvétel elején
    double driftHzPerSec = 0.0;               // lineáris vándorlás
    double ampDbfs[3] = {-35.0, -35.0, -35.0};// csúcsamplitúdó harmonikusonként (≤ −200: nincs)
    double phase[3] = {0.0, 0.0, 0.0};
    double amDepth = 0.0, amHz = 0.2;         // szinuszos amplitúdó-ingadozás
    double stepAtSec = -1.0;                  // ugrás (a kapu próbája): ettől kezdve
    double stepGain = 1.0, stepPhaseRad = 0.0;
};

struct Rec {
    std::vector<float> clean;                 // sweep a szobán át + zaj (brumm nélkül)
    std::vector<float> total;                 // clean + brumm
    std::vector<double> hk[3];                // a brumm harmonikusonként
    aqulify::room::hum::Window E, K, F;
};

inline Rec build(bool both, const HumSpec* hum, uint32_t seed, double noiseRms = 0.001) {
    namespace hr = aqulify::room::hum;
    const auto sweep = generateLogSweep(10.0f, 20000.0f, 3.0f, kSr, 0.1f);
    const size_t lead = static_cast<size_t>(1.5 * kSr), gap = static_cast<size_t>(1.0 * kSr);
    const size_t tail = static_cast<size_t>(1.5 * kSr), lat = static_cast<size_t>(0.1 * kSr);
    const size_t total = lead + sweep.size() + (both ? gap + sweep.size() : 0) + tail;
    std::vector<double> file(total, 0.0);
    for (size_t i = 0; i < sweep.size(); ++i) {
        file[lead + i] += sweep[i];
        if (both) file[lead + sweep.size() + gap + i] += sweep[i];
    }
    // Szobamódus: RBJ csúcsszűrő, a késleltetett jelen
    const double A = std::pow(10.0, 8.0 / 40.0), w0 = 2.0 * M_PI * 50.0 / kSr, al = std::sin(w0) / (2.0 * 4.0);
    const double a0 = 1.0 + al / A;
    const double b0 = (1.0 + al * A) / a0, b1 = -2.0 * std::cos(w0) / a0, b2 = (1.0 - al * A) / a0;
    const double a1 = -2.0 * std::cos(w0) / a0, a2 = (1.0 - al / A) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Rec r;
    r.clean.resize(total);
    uint64_t st = 0x9E3779B97F4A7C15ull ^ seed;
    auto uni = [&]() {
        st ^= st << 13; st ^= st >> 7; st ^= st << 17;
        return (static_cast<double>(st >> 11) + 0.5) / 9007199254740992.0;
    };
    for (size_t i = 0; i < total; ++i) {
        const double x = i >= lat ? file[i - lat] : 0.0;
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        const double g = std::sqrt(-2.0 * std::log(uni())) * std::cos(2.0 * M_PI * uni());
        r.clean[i] = static_cast<float>(y + noiseRms * g);
    }
    r.total = r.clean;
    for (int k = 0; k < 3; ++k) r.hk[k].assign(total, 0.0);
    if (hum) {
        for (size_t i = 0; i < total; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const bool after = hum->stepAtSec >= 0.0 && t >= hum->stepAtSec;
            const double ph = 2.0 * M_PI * (hum->f0 * t + 0.5 * hum->driftHzPerSec * t * t) +
                              (after ? hum->stepPhaseRad : 0.0);
            const double g = (1.0 + hum->amDepth * std::sin(2.0 * M_PI * hum->amHz * t)) * (after ? hum->stepGain : 1.0);
            double s = 0.0;
            for (int k = 0; k < 3; ++k) {
                if (hum->ampDbfs[k] <= -200.0) continue;
                r.hk[k][i] = g * std::pow(10.0, hum->ampDbfs[k] / 20.0) * std::cos((k + 1) * ph + hum->phase[k]);
                s += r.hk[k][i];
            }
            r.total[i] = static_cast<float>(static_cast<double>(r.clean[i]) + s);
        }
    }
    const size_t w08 = static_cast<size_t>(0.8 * kSr);
    r.E = hr::Window{static_cast<size_t>(0.4 * kSr), w08};
    r.F = hr::Window{total - w08, w08};
    // K: a két sweep közti szünet (a késéssel): a bal sweep érkezésének vége után 0,4 s-tól a jobb sweep érkezése
    // előtt 0,1 s-ig (0,5 s)
    r.K = both ? hr::Window{lead + sweep.size() + lat + static_cast<size_t>(0.4 * kSr), gap - static_cast<size_t>(0.5 * kSr)}
               : hr::Window{};
    return r;
}

/** Csillapítás (dB) a k. harmonikuson a [from, to) tartományban: a valódi brumm és a modell különbségéből. */
inline double attenuationDb(const Rec& r, const aqulify::room::hum::Fit& f, int k, size_t from, size_t to) {
    const auto m = aqulify::room::hum::render(f, from, to - from, k + 1);
    double e = 0.0, d = 0.0;
    for (size_t i = from; i < to; ++i) {
        e += r.hk[k][i] * r.hk[k][i];
        const double q = r.hk[k][i] - m[i - from];
        d += q * q;
    }
    return 10.0 * std::log10(e / std::max(1e-300, d));
}

/** A mérés dekonvolúciós útja (analyzeRecording: DC-eltávolítás, inverz szűrő, csúcs előtti rész, 300 ms). */
inline FarinaResult deconv(const std::vector<float>& x) {
    std::vector<float> y(x.size());
    double mean = 0.0;
    for (float v : x) mean += v;
    mean /= static_cast<double>(x.size());
    for (size_t i = 0; i < x.size(); ++i) y[i] = static_cast<float>(x[i] - mean);
    const auto inv = generateInverseFilter(10.0f, 20000.0f, 3.0f, kSr, 0.1f);
    return farinaDeconvolve(y, inv, kSr, deconvPreMs(3.0, 10.0, 20000.0, 5.0), 300.0);
}

inline std::complex<double> responseAt(const FarinaResult& r, double f) {
    std::complex<double> acc(0.0, 0.0);
    for (size_t k = 0; k < r.ir.size(); ++k) acc += static_cast<double>(r.ir[k]) * std::polar(1.0, -2.0 * M_PI * f * k / kSr);
    return acc;
}

/** A két felvétel simított görbéjének legnagyobb eltérése (dB) a kiértékelt sávban (20 Hz – 20 kHz). */
inline double curveDiffDb(const std::vector<float>& a, const std::vector<float>& b) {
    const auto ra = deconv(a), rb = deconv(b);
    const auto sa = smoothSpectrum(calculateFrequencyResponse(ra.ir, kSr, 240), 6);
    const auto sb = smoothSpectrum(calculateFrequencyResponse(rb.ir, kSr, 240), 6);
    double m = 0.0;
    for (size_t i = 0; i < sa.size() && i < sb.size(); ++i)
        if (sa[i].freq >= 20.0f && sa[i].freq <= 20000.0f) m = std::max(m, std::abs(static_cast<double>(sa[i].magDb) - sb[i].magDb));
    return m;
}

/** Saját véletlenforrás (xorshift64, Box–Muller) a ventilátor- és zúgásmodellekhez. */
struct Rng {
    uint64_t st;
    explicit Rng(uint32_t seed) : st(0xD1B54A32D192ED03ull ^ (static_cast<uint64_t>(seed) * 0x9E3779B97F4A7C15ull)) { next(); }
    uint64_t next() { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }
    double uni() { return (static_cast<double>(next() >> 11) + 0.5) / 9007199254740992.0; }
    double gauss() { return std::sqrt(-2.0 * std::log(uni())) * std::cos(2.0 * M_PI * uni()); }
};

/**
 * L4: ventilátorszerű zúgás a felvételhez (a clean nem változik): lassan (≈ 0,5 Hz-es aluláteresztővel) ingadozó szint
 * (amFluct relatív szórás) és frekvencia (fmJitterHz szórás), −6 dB-es 2. harmonikussal; véletlen kezdőfázissal.
 */
inline void addFan(Rec& r, double f0, double levelDbfs, double amFluct, double fmJitterHz, uint32_t seed) {
    Rng g(seed);
    const double alpha = 1.0 - std::exp(-2.0 * M_PI * 0.5 / kSr);
    const double norm = std::sqrt(alpha / (2.0 - alpha));   // az aluláteresztő kimenetének szórása egységnyi bemenetre
    double na = norm * g.gauss(), nf = norm * g.gauss(), ph = 2.0 * M_PI * g.uni();
    const double A = std::pow(10.0, levelDbfs / 20.0);
    for (size_t i = 0; i < r.total.size(); ++i) {
        na += alpha * (g.gauss() - na);
        nf += alpha * (g.gauss() - nf);
        ph += 2.0 * M_PI * (f0 + fmJitterHz * nf / norm) / kSr;
        const double amp = A * std::max(0.0, 1.0 + amFluct * na / norm);
        r.total[i] += static_cast<float>(amp * (std::cos(ph) + 0.5 * std::cos(2.0 * ph)));
    }
}

/** L4: mély szobazaj (morajlás): 100 Hz-es egypólusú aluláteresztős zaj, rms szórással, a clean-hez és a total-hoz is. */
inline void addRumble(Rec& r, double rms, uint32_t seed) {
    Rng g(seed);
    const double alpha = 1.0 - std::exp(-2.0 * M_PI * 100.0 / kSr);
    const double norm = std::sqrt(alpha / (2.0 - alpha));
    double y = norm * g.gauss();
    for (size_t i = 0; i < r.total.size(); ++i) {
        y += alpha * (g.gauss() - y);
        const float v = static_cast<float>(rms * y / norm);
        r.clean[i] += v;
        r.total[i] += v;
    }
}

}  // namespace s3hum

// S3 L4: a brummkapu a valódi felvételek után (frekvenciahatár, összefüggő keresés, 5 mHz/s, két ablaknál szigorúbb
// amplitúdó-kapu). Arányok sok véletlen indulással, 50 és 60 Hz-en, „both” módban (E+K és K+F, mint a mérés).
static void testS3HumGateL4() {
    namespace hr = aqulify::room::hum;
    using namespace s3hum;
    std::printf("[S3 L4] Brummkapu: ventilátorszerű zúgás, gyenge valódi brumm, vándorlás\n");
    constexpr int kSeeds = 40;
    const double noise65 = std::pow(10.0, -65.0 / 20.0);   // −65 dBFS (RMS) fehér zaj
    // Egy felvétel „both” módú értékelése, ahogy a mérés: észlelés E-n, illesztés E+K és K+F. accepted: legalább az
    // egyik szakasz modellje átment a kapun (ott kivonna); detected: a felület brummot jelezne.
    struct Out { bool detected = false, accepted = false; };
    auto judge = [&](const Rec& r) {
        Out o;
        const auto det = hr::detect(r.total, r.E, kSr);
        o.detected = det.mainsHz != 0;
        if (!o.detected) return o;
        const auto a = hr::fit(r.total, kSr, {r.E, r.K}, det), b = hr::fit(r.total, kSr, {r.K, r.F}, det);
        o.accepted = (a.ok && !a.rejected) || (b.ok && !b.rejected);
        return o;
    };

    // H8–H10: ventilátorszerű zúgás (nem brumm). H8: a hálózati sávon kívül (49,75 / 59,75 Hz) erős vonallal;
    // H9: a sávon belül (49,87 / 59,87 Hz), ingadozó szinttel és frekvenciával; H10: az első valódi felvételhez
    // hasonló gyenge vonal (−72 dBFS, mély morajlásban: a vonal +13–20 dB) 49,755 / 59,755 Hz-en.
    struct FanCase { const char* name; double off, level, am, fm, rumble; int maxAccept; int maxDetect; };
    const FanCase fans[] = {
        {"H8 sávon kívüli ventilátor (-60 dBFS)", -0.25, -60.0, 0.3, 0.02, 0.0, 0, kSeeds / 20},
        {"H9 sávon belüli, ingadozó ventilátor (-60 dBFS)", -0.13, -60.0, 0.3, 0.02, 0.0, kSeeds / 2, kSeeds},
        {"H10 gyenge, morajlásban (-72 dBFS)", -0.245, -72.0, 0.1, 0.01, std::pow(10.0, -70.0 / 20.0), kSeeds / 20, kSeeds / 10},
    };
    for (const auto& fc : fans) {
        for (double mains : {50.0, 60.0}) {
            int det = 0, acc = 0;
            for (int s = 0; s < kSeeds; ++s) {
                Rec r = build(true, nullptr, 1000u + static_cast<uint32_t>(s), noise65);
                if (fc.rumble > 0.0) addRumble(r, fc.rumble, 3000u + static_cast<uint32_t>(s));
                addFan(r, mains + fc.off, fc.level, fc.am, fc.fm, 2000u + static_cast<uint32_t>(s) + (mains > 55 ? 500u : 0u));
                const Out o = judge(r);
                det += o.detected;
                acc += o.accepted;
            }
            std::printf("   %s, %.2f Hz: brummnak jelezve %d/%d, kivonásra elfogadva %d/%d\n", fc.name, mains + fc.off, det,
                        kSeeds, acc, kSeeds);
            CHECK(acc <= fc.maxAccept && det <= fc.maxDetect, "%s %.2f Hz: jelezve %d, elfogadva %d (határ %d / %d)\n", fc.name,
                  mains + fc.off, det, acc, fc.maxDetect, fc.maxAccept);
        }
    }

    // H9b: a sávon belüli ventilátort két rövid ablakból nem mindig lehet elválasztani a brummtól. Ha a kapu
    // átengedi, a hatása (egycsatornás mérés, a valódi hatásbecslővel) a 0,5 dB-es ajánlási küszöb alatt marad: a
    // felület a kivonást nem ajánlja fel (és alapból ki is van kapcsolva).
    {
        int acc = 0, offered = 0;
        double maxEff = 0.0;
        for (int s = 0; s < 10; ++s) {
            Rec r = build(false, nullptr, 8000u + static_cast<uint32_t>(s), noise65);
            addFan(r, 49.87, -60.0, 0.3, 0.02, 8500u + static_cast<uint32_t>(s));
            const auto det = hr::detect(r.total, r.E, kSr);
            const auto f = hr::fit(r.total, kSr, {r.E, r.F}, det);
            if (!f.ok || f.rejected) continue;
            ++acc;
            const auto e = hr::effect(r.total, 0, f, kSr, hr::EffectParams{});
            maxEff = std::max(maxEff, e.ok ? e.maxDb : 0.0);
            offered += hr::shouldOffer(e);
        }
        std::printf("   H9b sávon belüli ventilátor, egycsatornás: átengedve %d/10, legnagyobb becsült hatás %.3f dB, ajánlva %d\n",
                    acc, maxEff, offered);
        CHECK(offered == 0, "H9b: %d átengedett ventilátornál a felület felajánlaná a kivonást\n", offered);
    }

    // H11: valódi, gyenge brumm: 49,95–50,05 (59,95–60,05) Hz, ±1 mHz/s vándorlás, −70 / −80 / −85 dBFS, −65 dBFS
    // zajban: a szakaszok legalább 95 %-a átmegy a kapun
    for (double mains : {50.0, 60.0}) {
        int segs = 0, pass = 0;
        for (int s = 0; s < kSeeds; ++s) {
            Rng g(4000u + static_cast<uint32_t>(s) + (mains > 55 ? 500u : 0u));
            HumSpec h;
            h.f0 = mains - 0.05 + 0.1 * g.uni();
            h.driftHzPerSec = 0.001 * (2.0 * g.uni() - 1.0);
            h.ampDbfs[0] = -70.0; h.ampDbfs[1] = -80.0; h.ampDbfs[2] = -85.0;
            for (double& p : h.phase) p = 2.0 * M_PI * g.uni();
            const Rec r = build(true, &h, 5000u + static_cast<uint32_t>(s), noise65);
            const auto det = hr::detect(r.total, r.E, kSr);
            if (det.mainsHz != static_cast<int>(mains)) { segs += 2; continue; }
            for (const auto& wsel : {std::vector<hr::Window>{r.E, r.K}, std::vector<hr::Window>{r.K, r.F}}) {
                const auto f = hr::fit(r.total, kSr, wsel, det);
                ++segs;
                pass += f.ok && !f.rejected;
                if (f.rejected) std::printf("     (H11 %.0f Hz/%d: elvetve: %s, f0 %.4f ±%.4f, valódi %.4f)\n", mains, s,
                                            hr::rejectReasonText(f.reason), f.f0, f.freqSigmaHz, h.f0);
            }
        }
        std::printf("   H11 valódi gyenge brumm %.0f Hz: átengedve %d/%d szakasz\n", mains, pass, segs);
        CHECK(pass * 100 >= segs * 95, "H11 %.0f Hz: csak %d/%d szakasz ment át\n", mains, pass, segs);
    }

    // H12: a kivonás a görbén nem ront (egycsatornás mérés, E+F): a kivont felvétel görbéje a brumm nélkülihez legalább
    // olyan közel van, mint a brummos (0,01 dB tűréssel)
    {
        int worse = 0;
        double maxBefore = 0.0, maxAfter = 0.0;
        for (int s = 0; s < 6; ++s) {
            Rng g(6000u + static_cast<uint32_t>(s));
            HumSpec h;
            h.f0 = 49.95 + 0.1 * g.uni();
            h.ampDbfs[0] = -70.0; h.ampDbfs[1] = -80.0; h.ampDbfs[2] = -85.0;
            for (double& p : h.phase) p = 2.0 * M_PI * g.uni();
            const Rec r = build(false, &h, 7000u + static_cast<uint32_t>(s), noise65);
            const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
            std::vector<float> sub = r.total;
            const bool did = hr::subtract(sub, 0, f);
            const double before = curveDiffDb(r.total, r.clean), after = curveDiffDb(sub, r.clean);
            maxBefore = std::max(maxBefore, before);
            maxAfter = std::max(maxAfter, after);
            if (!did || after > before + 0.01) ++worse;
        }
        std::printf("   H12: görbeeltérés a brumm nélkülitől: kivonás előtt legfeljebb %.3f dB, után %.3f dB\n", maxBefore, maxAfter);
        CHECK(worse == 0, "H12: %d esetben nem futott a kivonás, vagy rontott a görbén\n", worse);
    }

    // H13: vándorlás az új, 5 mHz/s-os határ fölött (10 mHz/s, erős brumm): elvetés, „túl gyorsan vándorol” okkal
    {
        HumSpec h;
        h.f0 = 49.98;
        h.driftHzPerSec = 0.010;
        const Rec r = build(false, &h, 81u);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
        std::printf("   H13: 10 mHz/s: becsült %.2f mHz/s -> %s\n", 1000.0 * f.driftRawHzPerSec,
                    f.rejected ? hr::rejectReasonText(f.reason) : "ÁTENGEDVE");
        CHECK(f.ok && f.rejected && f.reason == hr::RejectReason::Drift, "H13: a 10 mHz/s-os vándorlás nem lett elvetve\n");
    }
    // H14: kisebb (0,5 rad-os) fázisugrás a sweep közben, erős brummnál: a régi fáziskapu (0,3 rad ablakonként)
    // átengedné, az összefüggő keresés (a fázisok csak a tartományon kívül egyeznének) elveti
    {
        HumSpec h;
        h.stepAtSec = 3.0; h.stepPhaseRad = 0.5;
        const Rec r = build(false, &h, 82u);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
        std::printf("   H14: 0,5 rad-os fázisugrás -> %s\n", f.rejected ? hr::rejectReasonText(f.reason) : "ÁTENGEDVE");
        CHECK(f.ok && f.rejected && f.reason == hr::RejectReason::Incoherent, "H14: a 0,5 rad-os fázisugrás nem lett elvetve\n");
    }
    std::printf("   -> S3 L4 rendben\n");
}

static void testS3HumRemove() {
    namespace hr = aqulify::room::hum;
    using namespace s3hum;
    std::printf("[S3 L2] Brumm: észlelés, illesztés, kapu, hatásbecslés, kivonás\n");

    // H1: 50 Hz + 100 + 150 Hz, állandó, három különböző fázissorral; a +8 dB-es 50 Hz-es szobamódus nem sérülhet
    const double phases[3][3] = {{0.0, 0.0, 0.0}, {1.3, -2.1, 0.7}, {2.9, 0.4, -1.6}};
    for (int pi = 0; pi < 3; ++pi) {
        HumSpec h;
        h.f0 = 50.03;
        for (int k = 0; k < 3; ++k) h.phase[k] = phases[pi][k];
        const Rec r = build(false, &h, 11u + static_cast<uint32_t>(pi));
        const auto det = hr::detect(r.total, r.E, kSr);
        CHECK(det.mainsHz == 50, "H1 észlelés: %d Hz (%.1f dB)\n", det.mainsHz, det.lineDb);
        CHECK(std::abs(det.coarseHz - 50.03) < 0.1, "H1 durva frekvencia: %.4f\n", det.coarseHz);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, det);
        CHECK(f.ok && !f.rejected, "H1 illesztés: ok=%d elvetve=%d (fázis %.3f, ampl. %.3f)\n", f.ok, f.rejected,
              f.maxPhaseDevRad, f.maxAmpDevRel);
        CHECK(std::abs(f.f0 - 50.03) < 0.001 && std::abs(f.driftHzPerSec) < 0.001, "H1 f0 = %.5f, vándorlás %.5f\n",
              f.f0, f.driftHzPerSec);
        const size_t from = r.E.start, to = r.F.start + r.F.count;
        const double a1 = attenuationDb(r, f, 0, from, to), a2 = attenuationDb(r, f, 1, from, to),
                     a3 = attenuationDb(r, f, 2, from, to);
        std::printf("   H1/%d: %.1f dB vonal, csillapítás %.1f / %.1f / %.1f dB (k = 1/2/3)\n", pi, det.lineDb, a1, a2, a3);
        CHECK(a1 >= 25.0 && a2 >= 15.0 && a3 >= 15.0, "H1 csillapítás: %.1f / %.1f / %.1f dB\n", a1, a2, a3);
        std::vector<float> sub = r.total;
        CHECK(hr::subtract(sub, 0, f), "H1: a kivonás nem futott le\n");
        const auto rc = deconv(r.clean), rs = deconv(sub);
        CHECK(rc.ok && rs.ok && std::abs(rc.arrivalSamples - rs.arrivalSamples) < 0.01, "H1: a csúcs elmozdult\n");
        const auto hc = responseAt(rc, 50.0), hs = responseAt(rs, 50.0);
        const double dDb = 20.0 * std::log10(std::abs(hs) / std::abs(hc));
        const double dDeg = std::arg(hs / hc) * 180.0 / M_PI;
        std::printf("   H1/%d: szobamódus 50 Hz-en: %.3f dB, %.3f fok eltérés a brumm nélkülihez képest\n", pi, dDb, dDeg);
        CHECK(std::abs(dDb) < 0.2 && std::abs(dDeg) < 2.0, "H1 szobamódus: %.3f dB, %.3f fok\n", dDb, dDeg);
    }

    // H2: 60 Hz-es hálózat (60 / 120 / 180 Hz)
    {
        HumSpec h;
        h.f0 = 59.97;
        h.phase[0] = 0.5; h.phase[1] = 1.0; h.phase[2] = 1.5;
        const Rec r = build(false, &h, 21u);
        const auto det = hr::detect(r.total, r.E, kSr);
        CHECK(det.mainsHz == 60, "H2 észlelés: %d Hz\n", det.mainsHz);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, det);
        CHECK(f.ok && !f.rejected, "H2 illesztés\n");
        const double a1 = attenuationDb(r, f, 0, r.E.start, r.F.start + r.F.count);
        std::printf("   H2: 60 Hz, f0 = %.4f Hz, csillapítás %.1f dB (k = 1)\n", f.f0, a1);
        CHECK(a1 >= 25.0, "H2 csillapítás: %.1f dB\n", a1);
    }

    // H3: brumm nélkül nincs észlelés, és a felvétel bitre változatlan marad
    {
        const Rec r = build(false, nullptr, 31u);
        const auto det = hr::detect(r.total, r.E, kSr);
        CHECK(det.mainsHz == 0, "H3 téves észlelés: %d Hz (%.1f dB)\n", det.mainsHz, det.lineDb);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, det);
        CHECK(!f.ok, "H3: brumm nélkül nem lehet modell\n");
        std::vector<float> sub = r.total;
        CHECK(!hr::subtract(sub, 0, f), "H3: a kivonás nem futhat\n");
        CHECK(std::memcmp(sub.data(), r.total.data(), sub.size() * sizeof(float)) == 0, "H3: a felvétel megváltozott\n");
        CHECK(!hr::effect(r.total, 0, f, kSr, hr::EffectParams{}).ok, "H3: modell nélkül nincs hatásbecslés\n");
        // A durva észlelő a mérőjel nélküli zajos ablakon sem jelez (az F ablak is)
        CHECK(hr::detect(r.total, r.F, kSr).mainsHz == 0, "H3 téves észlelés az F ablakban\n");
    }

    // H4: lineáris vándorlás (5 mHz/s) és 3 %-os amplitúdó-ingadozás: a modell követi, a kapu átengedi
    {
        HumSpec h;
        h.f0 = 49.98;
        h.driftHzPerSec = 0.005;
        const Rec r = build(false, &h, 41u);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
        CHECK(f.ok && !f.rejected, "H4 vándorlás: elvetve (fázis %.3f)\n", f.maxPhaseDevRad);
        const double a1 = attenuationDb(r, f, 0, r.E.start, r.F.start + r.F.count);
        std::printf("   H4: vándorlás %.2f mHz/s (valódi 5), csillapítás %.1f dB (k = 1)\n", 1000.0 * f.driftHzPerSec, a1);
        CHECK(std::abs(f.driftHzPerSec - 0.005) < 0.0005 && a1 >= 20.0, "H4 vándorlás: %.5f Hz/s, %.1f dB\n",
              f.driftHzPerSec, a1);
    }
    {
        HumSpec h;
        h.amDepth = 0.03;
        const Rec r = build(false, &h, 42u);
        const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
        CHECK(f.ok && !f.rejected, "H4 ingadozás: elvetve (ampl. %.3f)\n", f.maxAmpDevRel);
        const double a1 = attenuationDb(r, f, 0, r.E.start, r.F.start + r.F.count);
        std::printf("   H4: 3 %%-os ingadozás, csillapítás %.1f dB (k = 1)\n", a1);
        CHECK(a1 >= 20.0, "H4 ingadozás: %.1f dB\n", a1);
    }

    // H5: nem állandó brumm (fázisugrás 1 rad, ill. amplitúdó-ugrás ×2 a sweep közben): a kapu elveti, nincs kivonás
    {
        HumSpec hp;
        hp.stepAtSec = 3.0; hp.stepPhaseRad = 1.0;
        HumSpec ha;
        ha.stepAtSec = 3.0; ha.stepGain = 2.0;
        for (const HumSpec* h : {&hp, &ha}) {
            const Rec r = build(false, h, 51u);
            const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
            std::printf("   H5: %s: fázis %.3f rad, ampl. %.3f -> %s\n", h == &hp ? "fázisugrás" : "amplitúdó-ugrás",
                        f.maxPhaseDevRad, f.maxAmpDevRel, f.rejected ? "elvetve" : "ÁTENGEDVE");
            CHECK(f.ok && f.rejected, "H5: a kapu nem vetette el a nem állandó brummot\n");
            std::vector<float> sub = r.total;
            CHECK(!hr::subtract(sub, 0, f) &&
                  std::memcmp(sub.data(), r.total.data(), sub.size() * sizeof(float)) == 0, "H5: elvetett modell kivonva\n");
        }
        // Egy ablakból az állandóság nem ellenőrizhető
        HumSpec h;
        const Rec r = build(false, &h, 52u);
        const auto f = hr::fit(r.total, kSr, {r.E}, hr::detect(r.total, r.E, kSr));
        CHECK(f.ok && f.rejected, "H5: egy ablakkal nem lehet kivonás\n");
    }

    // H6: „both” mód, szakaszonként (E+K a bal, K+F a jobb szakaszhoz). Állandó brummnál mindkettő ok; ha a
    // fázis a jobb sweep közben ugrik, csak a jobb szakasz modelljét veti el a kapu.
    {
        HumSpec h;
        h.f0 = 50.01;
        h.phase[1] = 0.8;
        const Rec r = build(true, &h, 61u);
        const auto det = hr::detect(r.total, r.E, kSr);
        const auto fl = hr::fit(r.total, kSr, {r.E, r.K}, det), fr = hr::fit(r.total, kSr, {r.K, r.F}, det);
        CHECK(fl.ok && !fl.rejected && fr.ok && !fr.rejected, "H6: both, állandó brumm elvetve\n");
        const double al = attenuationDb(r, fl, 0, r.E.start, r.K.start + r.K.count);
        const double ar = attenuationDb(r, fr, 0, r.K.start, r.F.start + r.F.count);
        std::printf("   H6: both, csillapítás bal %.1f dB, jobb %.1f dB (k = 1)\n", al, ar);
        CHECK(al >= 25.0 && ar >= 25.0, "H6 csillapítás: %.1f / %.1f dB\n", al, ar);
        HumSpec hj = h;
        hj.stepAtSec = 7.0; hj.stepPhaseRad = 1.0;
        const Rec rj = build(true, &hj, 62u);
        const auto dj = hr::detect(rj.total, rj.E, kSr);
        const auto gl = hr::fit(rj.total, kSr, {rj.E, rj.K}, dj), gr = hr::fit(rj.total, kSr, {rj.K, rj.F}, dj);
        CHECK(gl.ok && !gl.rejected && gr.ok && gr.rejected, "H6: fázisugrás a jobb szakaszban: bal %d, jobb %d\n",
              gl.rejected, gr.rejected);
    }

    // H7: a hatásbecslés (a modellből, a mérés útján) a valódi hatással (brummos és brumm nélküli felvétel görbéje)
    // ±0,3 dB-en belül egyezik; erős és gyenge brummnál
    {
        const double levels[2] = {-35.0, -55.0};
        for (double lv : levels) {
            HumSpec h;
            h.ampDbfs[0] = lv; h.ampDbfs[1] = lv - 6.0; h.ampDbfs[2] = lv - 10.0;
            h.phase[0] = 0.3;
            const Rec r = build(false, &h, 71u);
            const auto f = hr::fit(r.total, kSr, {r.E, r.F}, hr::detect(r.total, r.E, kSr));
            CHECK(f.ok, "H7 (%.0f dBFS): nincs modell\n", lv);
            const auto e = hr::effect(r.total, 0, f, kSr, hr::EffectParams{});
            const double truth = curveDiffDb(r.total, r.clean);
            std::printf("   H7: brumm %.0f dBFS: becsült hatás %.3f dB (%.0f Hz), valódi %.3f dB, ajánlat: %s\n", lv,
                        e.maxDb, e.atHz, truth, hr::shouldOffer(e) ? "igen" : "nem");
            CHECK(e.ok && std::abs(e.maxDb - truth) <= 0.3, "H7: becsült %.3f, valódi %.3f dB\n", e.maxDb, truth);
            CHECK(hr::shouldOffer(e) == (e.maxDb >= hr::kOfferDb), "H7: ajánlat\n");
        }
    }
    std::printf("   -> S3 L2 rendben\n");
}

// S3 L3: a brummkivonás és a RAW-állapot a mérésvezénylőben (álmikrofonnal, a valódi runMeasurement úton)
static void testS3SessionHumAndRaw() {
    std::printf("[S3 L3] Mérés: remove_hum, hum_* és mic_raw / mic_fx mezők\n");
    {
        // A mezők alakja (mic_level és measurement_result közös építője)
        MicRawInfo i;
        CHECK(micRawJsonFields(i).empty(), "L3.1: NotApplicable-nél nincs mező\n");
        i.state = MicRawState::Active;
        i.fx.fx = MicFx::On;
        CHECK(micRawJsonFields(i) == ",\"mic_raw\":\"active\"", "L3.1 active: %s\n", micRawJsonFields(i).c_str());
        i.state = MicRawState::Failed;
        CHECK(micRawJsonFields(i) == ",\"mic_raw\":\"failed\",\"mic_fx\":\"on\"", "L3.1 failed: %s\n", micRawJsonFields(i).c_str());
    }
    auto has = [](const std::string& j, const char* k) { return j.find(k) != std::string::npos; };
    auto lowDiff = [](const std::string& a, const std::string& b) {
        // A két görbe legnagyobb eltérése 30–300 Hz között (a brumm ide hat)
        const auto fa = jsonArr(a, "freqs"), ma = jsonArr(a, "measured_dbs"), mb = jsonArr(b, "measured_dbs");
        double m = 0.0;
        for (size_t i = 0; i < fa.size() && i < ma.size() && i < mb.size(); ++i)
            if (fa[i] >= 30.0 && fa[i] <= 300.0) m = std::max(m, std::fabs(ma[i] - mb[i]));
        return m;
    };
    FakeWorld w;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    MeasurementSession s(fakeDeps(w));
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    std::string err;
    auto measure = [&](bool removeHum, const char* what) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        MeasureConfig c = cfg;
        c.removeHum = removeHum;
        CHECK(s.startMeasurement(c, "mic1", err), "%s: indul (%s)\n", what, err.c_str());
        const std::string r = waitFor(w, s, "measurement_result", 25.0);
        CHECK(!r.empty(), "%s: nincs eredmény\n", what);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return r;
    };

    // L3.2: brumm nélkül nincs hum_* és mic_raw mező (Linuxos / NotApplicable mikrofon), remove_hum mellett sem
    const std::string clean = measure(false, "L3.2 brumm nélkül");
    const std::string cleanRm = measure(true, "L3.2 brumm nélkül, remove_hum");
    CHECK(!has(clean, "hum_") && !has(clean, "mic_raw") && !has(cleanRm, "hum_") && !has(cleanRm, "mic_raw"),
          "L3.2: brumm nélkül nem lehet új mező\n");

    // L3.3: brumm (−40 dBFS, 50 + 100 Hz): kivonás nélkül csak jelzés; remove_hum-mal kivonva, a görbe a brumm nélkülihez közelít
    w.humAmp = 0.01;
    const std::string with = measure(false, "L3.3 brumm, kivonás nélkül");
    CHECK(has(with, "\"hum_hz\":50") && has(with, "\"hum_removed\":false") && has(with, "\"hum_rejected\":false") &&
          has(with, "\"hum_effect_db\":"), "L3.3 mezők: %s\n", with.substr(0, 200).c_str());
    const double eff = jsonNum(with, "hum_effect_db");
    const std::string removed = measure(true, "L3.3 brumm, remove_hum");
    CHECK(has(removed, "\"hum_removed\":true"), "L3.3: a kivonás nem történt meg\n");
    const double dWith = lowDiff(with, clean), dRem = lowDiff(removed, clean);
    std::printf("   L3.3: hatás %.2f dB; a görbe eltérése a brumm nélkülitől 30–300 Hz-en: %.2f dB kivonás nélkül, %.2f dB kivonással\n",
                eff, dWith, dRem);
    CHECK(eff >= 0.5 && dWith >= 0.5 && dRem < 0.5 * dWith && dRem < 0.3, "L3.3: hatás %.2f, eltérés %.2f / %.2f dB\n", eff, dWith, dRem);

    // L3.4: "both" mód, szakaszonkénti modell
    cfg.channel = "both";
    const std::string bothRm = measure(true, "L3.4 both, remove_hum");
    CHECK(has(bothRm, "\"hum_hz\":50") && has(bothRm, "\"hum_removed\":true"), "L3.4 both: %s\n", bothRm.substr(0, 200).c_str());
    cfg.channel = "left";

    // L3.5: RAW-állapot (Windows-felvevő helyett az álmikrofon adja): a mérés eredményében és a szintpróbában is
    w.humAmp = 0.0;
    w.raw.state = MicRawState::Unsupported;
    w.raw.fx.fx = MicFx::On;
    const std::string rawRes = measure(false, "L3.5 RAW nélkül");
    CHECK(has(rawRes, "\"mic_raw\":\"unsupported\",\"mic_fx\":\"on\"") && !has(rawRes, "hum_"), "L3.5 eredmény\n");
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    CHECK(s.startLevelCheck("mic1", -20.0f, "left", err), "L3.5: a szintpróba indul\n");
    CHECK(waitPosts(w, "\"type\":\"mic_level\"", 1, 6.0) >= 1, "L3.5: nincs mic_level\n");
    s.stop();
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::string lvl;
    {
        std::lock_guard<std::mutex> lk(w.mu);
        for (const auto& p : w.posts) if (p.find("\"type\":\"mic_level\"") != std::string::npos) { lvl = p; break; }
    }
    CHECK(has(lvl, "\"mic_raw\":\"unsupported\",\"mic_fx\":\"on\""), "L3.5 mic_level: %s\n", lvl.c_str());
    std::printf("   -> S3 L3 rendben\n");
}

static void testK1Warmup() {
    std::printf("[30] K1 bemelegítés: a mérőjel-WAV szerkezete, összevetés a bemelegítés nélküli méréssel, pattanás\n");
    using MS = MeasurementSession;
    const size_t W = MS::kWarmupFrames, G = MS::kWarmupGapFrames, F = MS::kWarmupFadeFrames;
    const size_t lead = static_cast<size_t>(MS::kLeadSec * MS::kRate);

    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;            // a jobb 1 ms-mal később
    w.roomR.invertPolarity = true;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.smoothingFraction = 12;
    cfg.keepIr = true;

    // 30.1 A mérőjel-WAV szerkezete: [zaj W][csend G][csend lead][sweep]
    const K1Run a = k1Measure(w, cfg, true);
    CHECK(!a.res.empty(), "30.1 bemelegítéssel eredmény jött (%s)", a.err.c_str());
    const float amp = static_cast<float>(std::pow(10.0, cfg.levelDb / 20.0));   // ahogy a motor számolja
    const auto sweep = generateLogSweep(cfg.startFreq, cfg.endFreq, cfg.durationSec, MS::kRate, amp);
    const size_t sw = W + G + lead;
    CHECK(a.playedL.size() > sw + sweep.size() && a.playedR.size() == a.playedL.size(), "30.1 a WAV elég hosszú (%zu)", a.playedL.size());
    CHECK(a.playedL[0] == 0.0f && a.playedL[W - 1] == 0.0f, "30.1 a zaj Hann-felfutással kezdődik és lecsengéssel ér véget (0 / 0)");
    size_t nz = 0;
    double pk = 0.0, ssMid = 0.0, ssIn = 0.0, ssOut = 0.0, ssSw = 0.0;
    for (size_t i = 0; i < W; ++i) {
        const double v = a.playedL[i];
        nz += v != 0.0 ? 1 : 0;
        pk = std::max(pk, std::fabs(v));
        if (i < F) ssIn += v * v;
        else if (i >= W - F) ssOut += v * v;
        else ssMid += v * v;
    }
    for (float v : sweep) ssSw += static_cast<double>(v) * v;
    const double rmsMid = std::sqrt(ssMid / static_cast<double>(W - 2 * F));
    const double sweepRms = std::sqrt(ssSw / static_cast<double>(sweep.size()));
    const double relDb = 20.0 * std::log10(rmsMid / sweepRms);
    std::printf("   -> bemelegítés: %zu minta zaj (%.2f s), RMS %+.2f dB a sweephez képest, csúcs %.1f dBFS (mérési szint %.1f dBFS)\n",
                W, W / 48000.0, relDb, 20.0 * std::log10(pk), cfg.levelDb);
    CHECK(nz + 4 >= W, "30.1 a zaj végig szól (%zu / %zu nem nulla minta)", nz, W);
    CHECK(std::fabs(relDb - MS::kWarmupRelDb) < 0.05, "30.1 a zaj RMS-e %.1f dB-lel a sweep alatt (mért: %+.2f)", -MS::kWarmupRelDb, relDb);
    CHECK(pk < amp * 0.5, "30.1 a zaj csúcsa a mérési szint alatt (%.4f < %.4f)", pk, amp * 0.5);
    CHECK(std::sqrt(ssIn / F) < 0.8 * rmsMid && std::sqrt(ssOut / F) < 0.8 * rmsMid, "30.1 felfutás és lecsengés látszik az RMS-ben");
    bool silent = true;
    // K29: a csendben az első csippanás szól (testK29TimingChirps vizsgálja), a többi része csend
    const auto quiet = withoutChirps(a.playedL, chirpSpots(cfg.durationSec, cfg.tailSec, false));
    for (size_t i = W; i < sw; ++i) silent = silent && quiet[i] == 0.0f && a.playedR[i] == 0.0f;
    CHECK(silent, "30.1 a zaj után %.1f + %.1f s csend", MS::kWarmupGapSec, MS::kLeadSec);
    bool same = true;
    for (size_t i = 0; i < sweep.size(); ++i) same = same && a.playedL[sw + i] == sweep[i];
    CHECK(same, "30.1 a sweep bitre a generateLogSweep kimenete, a %zu. mintától (%.2f s)", sw, sw / 48000.0);
    float pkR = 0.0f;
    for (float v : a.playedR) pkR = std::max(pkR, std::fabs(v));
    CHECK(pkR == 0.0f, "30.1 bal mérésnél a jobb csatorna (a bemelegítés alatt is) néma");

    // 30.2 Ugyanez bemelegítés nélkül: az IR, a késés és a frekvenciamenet egyezik
    const K1Run a0 = k1Measure(w, cfg, false);
    CHECK(!a0.res.empty(), "30.2 bemelegítés nélkül eredmény jött (%s)", a0.err.c_str());
    same = a0.playedL.size() > lead + sweep.size() && a0.playedL[0] == 0.0f;
    for (size_t i = 0; same && i < sweep.size(); ++i) same = a0.playedL[lead + i] == sweep[i];
    CHECK(same, "30.2 bemelegítés nélkül a sweep a 0,5 s csend után (a régi felépítés)");
    const double dCurve = k1CurveDiff(a.res, a0.res, "measured_dbs");
    CHECK(a.hasL && a0.hasL, "30.2 mindkét mérés IR-je megvan");
    const double dPeak = std::fabs(a.irL.peak - a0.irL.peak);
    const double dIr = k1IrDiffDb(a.irL, a0.irL, 4800);
    const double dDelay = std::fabs(jsonNum(a.respL, "delay_ms") - jsonNum(a0.respL, "delay_ms"));
    // A komplex menet 20 Hz – 16 kHz között: a 20 kHz-es sávszélen (a sweep 20 ms-os lecsengése) kevés az energia, ott
    // a két mérés zaja (nem a bemelegítés) dönt
    double dRespHz = 0.0;
    const double dResp = k1CurveDiff(a.respL, a0.respL, "db", 20.0, 16000.0, "f", &dRespHz);
    std::printf("   -> bal, A/B: görbe %.3f dB, IR-csúcs %.4f minta, IR-eltérés (100 ms) %.1f dB, késés %.4f ms, komplex menet %.3f dB"
                " (%.0f Hz), IR hossza %.3f / %.3f s\n",
                dCurve, dPeak, dIr, dDelay, dResp, dRespHz, a.irL.ir.size() / 48000.0, a0.irL.ir.size() / 48000.0);
    CHECK(dCurve < 0.1, "30.2 a frekvenciamenet egyezik (%.3f dB)", dCurve);
    CHECK(dPeak < 0.02 && dIr < -40.0, "30.2 az IR csúcsa és alakja egyezik (%.4f minta, %.1f dB)", dPeak, dIr);
    CHECK(dDelay < 0.01 && dResp < 0.1, "30.2 a késés és a komplex menet egyezik (%.4f ms, %.3f dB)", dDelay, dResp);
    CHECK(std::fabs(jsonNum(a.res, "peak_db") - jsonNum(a0.res, "peak_db")) < 0.3, "30.2 a csúcsszint egyezik");
    CHECK(jsonNum(a.res, "snr_db") > 40.0 && jsonNum(a0.res, "snr_db") > 40.0, "30.2 jel-zaj viszony > 40 dB (%.1f / %.1f)",
          jsonNum(a.res, "snr_db"), jsonNum(a0.res, "snr_db"));

    // 30.3 Folyamatjelzés: a lejátszás alatt nő, 0,45 fölé nem megy, és nem áll meg
    {
        std::vector<std::pair<double, double>> pp;   // (idő, progress) a sweep_playback lépésben
        bool inRange = true;
        for (const auto& t : a.timed) {
            if (t.second.find("\"type\":\"measurement_progress\"") == std::string::npos) continue;
            const double p = jsonNum(t.second, "progress");
            inRange = inRange && p >= 0.0 && p <= 1.0;
            if (t.second.find("\"step_id\":\"sweep_playback\"") != std::string::npos && t.second.find("level_db") != std::string::npos)
                pp.push_back({ t.first, p });
        }
        bool mono = true;
        double maxGap = 0.0;
        for (size_t i = 1; i < pp.size(); ++i) {
            mono = mono && pp[i].second >= pp[i - 1].second;
            maxGap = std::max(maxGap, pp[i].first - pp[i - 1].first);
        }
        std::printf("   -> folyamatjelzés: %zu lejátszási üzenet, %.3f .. %.3f, legnagyobb szünet %.2f s\n", pp.size(),
                    pp.empty() ? 0.0 : pp.front().second, pp.empty() ? 0.0 : pp.back().second, maxGap);
        CHECK(inRange, "30.3 minden measurement_progress 0..1 között");
        CHECK(pp.size() >= 25 && mono && pp.back().second <= 0.4501 && pp.back().second > 0.44,
              "30.3 a lejátszás alatt monoton, 0,45-ig ér (%zu üzenet)", pp.size());
        CHECK(maxGap < 1.0, "30.3 a folyamatjelzés nem áll meg (legnagyobb szünet %.2f s)", maxGap);
    }

    // 30.4 "both": a bemelegítés mindkét csatornán (rögzített mag: bitre ugyanaz a zaj), a bal–jobb különbség és a
    // görbék egyeznek a bemelegítés nélküli méréssel
    cfg.channel = "both";
    const K1Run c = k1Measure(w, cfg, true);
    const K1Run c0 = k1Measure(w, cfg, false);
    CHECK(!c.res.empty() && !c0.res.empty(), "30.4 both: eredmény bemelegítéssel és nélküle (%s %s)", c.err.c_str(), c0.err.c_str());
    same = c.playedL.size() > W;
    for (size_t i = 0; same && i < W; ++i) same = c.playedL[i] == a.playedL[i] && c.playedR[i] == a.playedL[i];
    CHECK(same, "30.4 both: a bemelegítő zaj mindkét csatornán, bitre ugyanaz, mint a bal mérésnél");
    const double lrW = jsonNum(c.res, "lr_delay_ms"), lr0 = jsonNum(c0.res, "lr_delay_ms");
    const double dL = k1CurveDiff(c.res, c0.res, "measured_left_dbs"), dR = k1CurveDiff(c.res, c0.res, "measured_right_dbs");
    std::printf("   -> both, A/B: bal–jobb %.3f / %.3f ms, görbe bal %.3f, jobb %.3f dB\n", lrW, lr0, dL, dR);
    CHECK(std::fabs(lrW - 1.0) < 0.05 && std::fabs(lrW - lr0) < 0.02, "30.4 both: a bal–jobb különbség helyes és egyezik (%.3f / %.3f ms)", lrW, lr0);
    CHECK(c.res.find("\"lr_polarity_differs\":true") != std::string::npos, "30.4 both: az eltérő polaritás felismerve");
    CHECK(dL < 0.1 && dR < 0.1, "30.4 both: a csatornánkénti görbék egyeznek (%.3f / %.3f dB)", dL, dR);
    CHECK(c.hasL && c.hasR && c0.hasL && c0.hasR && std::fabs(c.irR.peak - c0.irR.peak) < 0.02 &&
              k1IrDiffDb(c.irR, c0.irR, 4800) < -40.0, "30.4 both: a jobb IR is egyezik");

    // 30.5 "zengés" mód (tailSec 2 s) "both"-tal: a hosszabb szünet és a vágás is a bemelegítéssel együtt tolódik
    cfg.tailSec = 2.0f;
    w.roomL.reverbBands = w.roomR.reverbBands = { { 500.0f, 0.8f, -15.0f } };
    const K1Run z = k1Measure(w, cfg, true);
    const K1Run z0 = k1Measure(w, cfg, false);
    CHECK(!z.res.empty() && !z0.res.empty(), "30.5 zengés: eredmény bemelegítéssel és nélküle (%s %s)", z.err.c_str(), z0.err.c_str());
    const double lzW = jsonNum(z.res, "lr_delay_ms"), lz0 = jsonNum(z0.res, "lr_delay_ms");
    const double dzL = k1CurveDiff(z.res, z0.res, "measured_left_dbs"), dzR = k1CurveDiff(z.res, z0.res, "measured_right_dbs");
    const double dzIr = (z.hasL && z0.hasL) ? k1IrDiffDb(z.irL, z0.irL, static_cast<size_t>(0.3 * 48000)) : 0.0;
    std::printf("   -> zengés, A/B: bal–jobb %.3f / %.3f ms, görbe %.3f / %.3f dB, bal IR %.2f / %.2f s, IR-eltérés (300 ms) %.1f dB\n",
                lzW, lz0, dzL, dzR, z.irL.ir.size() / 48000.0, z0.irL.ir.size() / 48000.0, dzIr);
    CHECK(std::fabs(lzW - 1.0) < 0.05 && std::fabs(lzW - lz0) < 0.02, "30.5 zengés: a bal–jobb különbség helyes (%.3f / %.3f ms)", lzW, lz0);
    CHECK(dzL < 0.15 && dzR < 0.15, "30.5 zengés: a görbék egyeznek (%.3f / %.3f dB)", dzL, dzR);
    CHECK(z.hasL && z0.hasL && z.irL.ir.size() > static_cast<size_t>(1.9 * 48000) && dzIr < -35.0,
          "30.5 zengés: a bal IR a teljes lecsengést tartalmazza, és egyezik (%.2f s, %.1f dB)", z.irL.ir.size() / 48000.0, dzIr);
    w.roomL.reverbBands.clear();
    w.roomR.reverbBands.clear();

    // 30.6 Pattanás a lejátszás legelején (a kimenet megnyitása), utána a működő kimenet zaja. Összevetés egy olyan
    // világgal, ahol ugyanekkora zaj a felvétel elejétől szól, pattanás nélkül: bemelegítéssel a jel-zaj viszony, a
    // csúcsszint és a görbe ugyanaz (a zajmérés a működő kimenet zaját látja, a pattanás nincs a kiértékelésben).
    {
        MeasureConfig pc = cfg;
        pc.channel = "left";
        pc.tailSec = 1.5f;
        pc.keepIr = false;
        FakeWorld wp, wr;
        for (FakeWorld* x : { &wp, &wr }) {
            x->roomL.delayMs = 3.0f;
            x->roomL.noiseLevel = x->roomR.noiseLevel = 0.0f;
        }
        wp.playPop = 0.5f;          // −6 dBFS-es lökés a kimenet megnyitásakor
        // a működő kimenet zaja (a lejátszás előtt nincs): kb. 14 dB-lel az alapzaj fölött, így a rossz helyről mért zaj
        // jól látszik, a görbét viszont alig zavarja (a két világ zajmintája különböző)
        wp.outputHiss = 0.0005f;
        wr.stationaryNoise = 0.0005f;
        const K1Run p = k1Measure(wp, pc, true);
        const K1Run r = k1Measure(wr, pc, true);
        const K1Run p0 = k1Measure(wp, pc, false);
        CHECK(!p.res.empty() && !r.res.empty() && !p0.res.empty(), "30.6 pattanás: minden mérés lefutott (%s %s %s)",
              p.err.c_str(), r.err.c_str(), p0.err.c_str());
        const double snrP = jsonNum(p.res, "snr_db"), snrR = jsonNum(r.res, "snr_db"), snrP0 = jsonNum(p0.res, "snr_db");
        const double pkP = jsonNum(p.res, "peak_db"), pkRf = jsonNum(r.res, "peak_db"), pkP0 = jsonNum(p0.res, "peak_db");
        const double dP = k1CurveDiff(p.res, r.res, "measured_dbs");
        std::printf("   -> pattanás: SNR %.1f dB (állandó zajjal %.1f, bemelegítés nélkül %.1f), csúcs %.1f dBFS (%.1f, %.1f), görbe %.3f dB\n",
                    snrP, snrR, snrP0, pkP, pkRf, pkP0, dP);
        CHECK(std::fabs(snrP - snrR) < 1.5, "30.6 a háttérzaj a bemelegítés utáni csendből: SNR %.1f ≈ %.1f dB", snrP, snrR);
        CHECK(std::fabs(pkP - pkRf) < 0.5, "30.6 a pattanás nincs a kiértékelt szakaszban: csúcs %.1f ≈ %.1f dBFS", pkP, pkRf);
        CHECK(dP < 0.3, "30.6 a görbe a pattanás mellett is ugyanaz (%.3f dB)", dP);
        CHECK(pkP0 > pkRf + 6.0, "30.6 bemelegítés nélkül a pattanás a kiértékelésbe kerül (csúcs %.1f dBFS)", pkP0);
    }

    // 30.7 Szintpróba: rövidebb bemelegítés, utána a szintpróba jele változatlanul; szintüzenet csak utána
    {
        const size_t LW = MS::kLevelWarmupFrames, LG = MS::kLevelWarmupGapFrames;
        FakeWorld wl;
        MeasurementSession s(fakeDeps(wl));
        std::string err;
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(s.startLevelCheck("mic1", -20.0f, "left", err), "30.7 a szintpróba elindul");
        waitPosts(wl, "\"type\":\"mic_level\"", 1, 8.0);
        const double tFirst = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        waitPosts(wl, "\"type\":\"mic_level\"", 3, 8.0);
        s.stop();
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> lk(wl.mu);
        double remaining = -1.0;
        for (const auto& p : wl.posts)
            if (p.find("\"type\":\"mic_level\"") != std::string::npos) { remaining = jsonNum(p, "remaining"); break; }
        std::printf("   -> szintpróba: első szintüzenet %.2f s után (bemelegítés %.1f s), hátralévő %.2f s\n",
                    tFirst, (LW + LG) / 48000.0, remaining);
        CHECK(tFirst >= (LW + LG) / 48000.0 - 0.05, "30.7 a bemelegítés alatt nincs szintüzenet (%.2f s)", tFirst);
        CHECK(remaining > 14.0 && remaining <= 15.0, "30.7 a hátralévő idő a szintpróba jelétől számít (%.2f s)", remaining);
        const auto& L = wl.playedL;
        const float lamp = static_cast<float>(std::pow(10.0, -20.0f / 20.0));   // ahogy a motor számolja
        const size_t n = static_cast<size_t>(18.0 * 48000);
        const auto pink = MS::pinkNoise(n, 12345);
        float ppk = 0.0f;
        for (float v : pink) ppk = std::max(ppk, std::fabs(v));
        CHECK(L.size() == LW + LG + n, "30.7 a WAV hossza: bemelegítés + szintpróba (%zu)", L.size());
        double lss = 0.0, wss = 0.0, wpk = 0.0;
        const size_t fade = 4800, stepStart = static_cast<size_t>(2.2 * 48000);
        for (size_t i = fade; i < stepStart; ++i) lss += static_cast<double>(pink[i]) * pink[i];
        const double levelRms = std::sqrt(lss / static_cast<double>(stepStart - fade)) / ppk * lamp;
        for (size_t i = F; i + F < LW; ++i) wss += static_cast<double>(L[i]) * L[i];
        for (size_t i = 0; i < LW; ++i) wpk = std::max(wpk, std::fabs(static_cast<double>(L[i])));
        const double wRel = 20.0 * std::log10(std::sqrt(wss / static_cast<double>(LW - 2 * F)) / levelRms);
        std::printf("   -> szintpróba bemelegítése: RMS %+.2f dB a szintpróba jeléhez képest, csúcs %.1f dBFS\n", wRel, 20.0 * std::log10(wpk));
        CHECK(L[0] == 0.0f && L[LW - 1] == 0.0f && std::fabs(wRel - MS::kWarmupRelDb) < 0.05 && wpk < lamp,
              "30.7 a szintpróba bemelegítése: Hann-szélek, %.1f dB-lel halkabb, csúcs a mérési szint alatt (%+.2f dB)", -MS::kWarmupRelDb, wRel);
        bool sil = true, eq = true;
        for (size_t i = LW; i < LW + LG; ++i) sil = sil && L[i] == 0.0f;
        for (size_t i = fade; i < stepStart; ++i) eq = eq && L[LW + LG + i] == pink[i] / ppk * lamp * 1.0f;
        CHECK(sil && eq, "30.7 a bemelegítés után csend, majd a szintpróba jele bitre a régi");
        float r = 0.0f;
        for (float v : wl.playedR) r = std::max(r, std::fabs(v));
        CHECK(r == 0.0f, "30.7 bal szintpróbánál a jobb csatorna néma");
    }
}

// ---- K22: a mérés ablakai a lejátszás valódi késéséhez igazodnak ----

struct K22Case {
    const char* name;
    const char* channel;                      // "left" | "right" | "both" | "sum" (ellenőrző mérésként, egy bal pont után)
    float delayMs;                            // a hang késése a playFile-hoz képest (a hamis láncban)
    float tailSec = 1.5f;
    std::function<void(FakeWorld&)> setup{};  // további beállítás
    bool level = false;                       // szintpróba, nem mérés
    // eredmény
    std::string res{}, err{};
    MeasurementSession::StoredIr irL{}, irR{};
    bool hasL = false, hasR = false;
    double recSec = 0.0;                      // a felvétel hossza a lejátszás kérésétől
    int warned = 0;
};

static void k22Run(K22Case& c, size_t idx) {
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;                   // a jobb 1 ms-mal később
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.roomL.reflections = w.roomR.reflections = { { 4.0f, 0.4f } };
    w.usbLatencyMs = c.delayMs;
    if (c.setup) c.setup(w);
    SessionDeps d = fakeDeps(w);
    // Saját mappa: a mérőjel-fájl neve rögzített, és több mérés fut egyszerre
    d.tempDir = (std::filesystem::path(testTempDir()) / ("k22-" + std::to_string(idx))).string();
    std::error_code ec;
    std::filesystem::create_directories(d.tempDir, ec);
    MeasurementSession s(d);
    std::string e;
    if (c.level) {
        if (!s.startLevelCheck("mic1", -20.0f, "left", e)) { c.err = e; return; }
        waitPosts(w, "\"type\":\"mic_level\"", 45 + static_cast<int>(c.delayMs / 100.0f), 30.0);
        s.stop();
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        c.warned = waitPosts(w, "\"agc_warning\":true", 1, 0.0) > 0 ? 1 : 0;
        return;
    }
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.targetType = "flat";
    cfg.smoothingFraction = 12;
    cfg.keepIr = true;
    cfg.tailSec = c.tailSec;
    cfg.removeHum = w.humAmp != 0.0;
    const bool sum = std::string(c.channel) == "sum";
    cfg.channel = sum ? "left" : c.channel;
    if (!s.startMeasurement(cfg, "mic1", e)) { c.err = e; return; }
    c.res = waitFor(w, s, "measurement_result", 60.0);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (sum && !c.res.empty()) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        cfg.channel = "sum";
        if (!s.startMeasurement(cfg, "mic1", e, false, true)) { c.err = e; c.res.clear(); return; }
        c.res = waitFor(w, s, "measurement_result", 60.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::lock_guard<std::mutex> lk(w.mu);
    for (const auto& p : w.posts)
        if (c.err.empty() && p.find("measurement_error") != std::string::npos) c.err = p;
    c.recSec = (static_cast<double>(w.lastRecFrames) - w.playAtFrames) / 48000.0;
    if (c.res.empty() || sum) return;
    const int pid = static_cast<int>(jsonNum(c.res.substr(c.res.find("\"points\":[")), "id"));
    if (cfg.channel != "right") c.hasL = s.getIr(pid, "left", c.irL);
    if (cfg.channel != "left") c.hasR = s.getIr(pid, "right", c.irR);
}

/**
 * Azonos-e a két görbe 20 Hz-től a sweep végéig: ahol a jel a közép −6 dB-jénél erősebb, 0,2 dB-en, a völgyekben
 * (az összegnél fésűszűrő) és a sávszél lefutásán, ahol az álmikrofon zaja számít, 0,7 dB-en belül. A 20 kHz-es rácspont (a sweep vége) −100 dB körüli zaj, ott nincs
 * mit összevetni. maxDb / atHz: a legnagyobb eltérés a −6 dB fölötti részen.
 */
static bool k22SameCurve(const std::string& a, const std::string& ref, const char* key, double& maxDb, double& atHz) {
    const auto f = jsonArr(ref, "freqs"), ma = jsonArr(a, key), mr = jsonArr(ref, key);
    if (f.size() < 200 || ma.size() != f.size() || mr.size() != f.size()) return false;
    bool ok = true;
    for (size_t i = 0; i < f.size() && f[i] < 19500.0; ++i) {
        const double d = std::fabs(ma[i] - mr[i]);
        const bool strong = mr[i] > -6.0;
        if (!(d < (strong ? 0.2 : 0.7))) ok = false;
        if (strong && d > maxDb) { maxDb = d; atHz = f[i]; }
    }
    return ok;
}

static void testK22StartDelay() {
    std::printf("[K22] A mérés a lejátszás valódi késéséhez igazodik (0–2,9 s), csonka jelből nincs eredmény\n");
    using MS = MeasurementSession;
    const auto t0 = std::chrono::steady_clock::now();

    // (a) A becslő magában: visszhangos, zajos felvétel, tetszőleges polaritás; zajra és csendre nincs találat
    {
        const auto noise = MS::warmupNoise(MS::kWarmupFrames, MS::kWarmupFadeFrames, 0.01, 0.1);
        std::mt19937 rng(77);
        std::normal_distribution<float> g(0.0f, 1.0f);
        const size_t want = 65472;   // 1,364 s
        std::vector<float> rec(static_cast<size_t>(4.6 * 48000), 0.0f);
        for (size_t i = 0; i < noise.size(); ++i) {
            const size_t p = want + i;
            rec[p] -= noise[i];                                                       // fordított polaritás
            for (size_t r : { 700u, 1900u, 5200u, 9100u }) if (p + r < rec.size()) rec[p + r] += 0.5f * noise[i];
        }
        std::vector<float> only(rec.size());
        for (size_t i = 0; i < rec.size(); ++i) {
            only[i] = 0.02f * g(rng) + 0.05f * static_cast<float>(std::sin(2.0 * M_PI * 50.0 * i / 48000.0));   // a zaj a jelnél hangosabb
            rec[i] += only[i];
        }
        const auto h = MS::measureStartDelay(noise, rec, 0);
        std::printf("   -> becslő: %zu minta (várt %zu), pontszám %.1f\n", h.samples, want, h.score);
        CHECK(h.ok && std::llabs(static_cast<long long>(h.samples) - static_cast<long long>(want)) <= 2,
              "K22a a késés 2 mintán belül, a jelnél hangosabb zaj és brumm mellett (%zu)", h.samples);
        CHECK(!MS::measureStartDelay(noise, only, 0).ok, "K22a csak zajra nincs találat");
        // Valódi arányok (2026-12-23, laptop + USB DAC): a bemelegítő zaj 16 dB-lel az 50 (60) Hz-es brumm alatt, a többi
        // zaj 13 dB-lel a brumm alatt, és a brumm szintje közben 6 dB-t ugrik. A mért három késéssel.
        for (const double ms : { 1316.0, 1364.0, 1371.0 })
            for (const double mains : { 50.0, 60.0 }) {
                const size_t d = static_cast<size_t>(std::lround(ms * 48.0));
                const double hum = 0.01 * std::pow(10.0, 16.0 / 20.0), other = hum * std::pow(10.0, -13.0 / 20.0);   // RMS
                std::vector<float> x(rec.size());
                for (size_t i = 0; i < x.size(); ++i) {
                    const double ph = 2.0 * M_PI * mains * static_cast<double>(i) / 48000.0 + 0.7;
                    const double lvl = hum * std::sqrt(2.0) * (i < x.size() / 2 ? 1.0 : 0.5);
                    x[i] = static_cast<float>(lvl * (std::sin(ph) + 0.1 * std::sin(2.0 * ph) + 0.1 * std::sin(3.0 * ph)) + other * g(rng));
                }
                const auto none = MS::measureStartDelay(noise, x, 0);
                for (size_t i = 0; i < noise.size(); ++i) x[d + i] += noise[i];
                const auto hh = MS::measureStartDelay(noise, x, 0);
                std::printf("   -> becslő, %.0f Hz-es brumm 16 dB-lel a zaj fölött, %.0f ms: %.2f ms, pontszám %.1f (zaj nélkül %.1f)\n", mains, ms,
                            hh.samples / 48.0, hh.score, none.score);
                CHECK(hh.ok && std::llabs(static_cast<long long>(hh.samples) - static_cast<long long>(d)) <= 2,
                      "K22a %.0f Hz-es brumm alatt is 2 mintán belül (%.0f ms: %.2f ms)", mains, ms, hh.samples / 48.0);
                CHECK(!none.ok, "K22a csak brummra és zajra nincs találat (%.1f)", none.score);
            }
        CHECK(!MS::measureStartDelay(noise, std::vector<float>(rec.size(), 0.0f), 0).ok, "K22a csendre nincs találat");
    }

    auto hum = [](FakeWorld& w) { w.humAmp = 0.01; };
    auto mute = [](FakeWorld& w) { w.muteFrames = 96000; };
    std::vector<K22Case> cs;
    auto add = [&](K22Case c) { cs.push_back(std::move(c)); return cs.size() - 1; };
    std::vector<size_t> both, left, right, sum, tail, humC;
    for (float d : { 0.0f, 300.0f, 500.0f, 990.0f, 1360.0f, 2000.0f, 2900.0f }) both.push_back(add({ "both", "both", d }));
    for (float d : { 0.0f, 1360.0f, 2900.0f }) left.push_back(add({ "bal", "left", d }));
    for (float d : { 0.0f, 1360.0f, 2900.0f }) right.push_back(add({ "jobb", "right", d }));
    for (float d : { 0.0f, 1360.0f }) sum.push_back(add({ "összeg", "sum", d }));
    for (float d : { 0.0f, 990.0f, 1360.0f, 2900.0f }) tail.push_back(add({ "zengés", "both", d, 3.0f }));
    for (float d : { 0.0f, 1360.0f, 2000.0f }) humC.push_back(add({ "brumm", "both", d, 1.5f, hum }));
    const size_t soft = add({ "lágy indulás", "both", 1360.0f, 1.5f, [](FakeWorld& w) { w.softStartMs = 400.0f; } });
    const size_t muted = add({ "néma bemelegítés", "both", 1360.0f, 1.5f, mute });
    const size_t mutedL = add({ "néma bemelegítés, bal", "left", 2000.0f, 1.5f, mute });
    const size_t noSnap = add({ "utólag mért késés", "both", 1360.0f, 1.5f, [](FakeWorld& w) { w.noSnapshot = true; } });
    std::vector<size_t> bad;
    bad.push_back(add({ "3,5 s késés", "both", 3500.0f }));
    bad.push_back(add({ "3,5 s késés, bal", "left", 3500.0f }));
    bad.push_back(add({ "8 s késés", "both", 8000.0f }));
    bad.push_back(add({ "elakadó felvétel", "both", 1360.0f, 1.5f, [](FakeWorld& w) { w.micStallSec = 7.5; } }));
    bad.push_back(add({ "0,6 s kiesés a zaj után", "both", 300.0f, 1.5f, [](FakeWorld& w) { w.jumpMs = 600.0f; } }));
    bad.push_back(add({ "nincs hang", "both", 10.0f, 1.5f, [](FakeWorld& w) { w.gainL = w.gainR = 0.0f; } }));
    std::vector<size_t> lvl;
    auto agc = [](FakeWorld& w) { w.enableAgc = true; };
    for (float d : { 10.0f, 1360.0f, 2000.0f }) {
        K22Case a{ "szintpróba", "left", d }, b{ "szintpróba, AGC", "left", d, 1.5f, agc };
        a.level = b.level = true;
        lvl.push_back(add(a));
        lvl.push_back(add(b));
    }
    // A mérések valós idejűek, de többnyire várnak: egyszerre több fut
    std::atomic<size_t> next{ 0 };
    std::vector<std::thread> pool;
    for (int t = 0; t < 8; ++t)
        pool.emplace_back([&] { for (size_t i; (i = next++) < cs.size();) k22Run(cs[i], i); });
    for (auto& t : pool) t.join();

    // (b) Azonos eredmény minden késéssel
    // fromSweep: a késést a sweep adta (20 ms-mal korábbra); longest: a felvétel a leghosszabb ideig tart
    auto same = [&](const std::vector<size_t>& ids, bool fromSweep = false, bool longest = false) {
        const K22Case& r = cs[ids[0]];
        CHECK(!r.res.empty(), "K22b %s: a viszonyítási mérés sikeres (%s)", r.name, r.err.c_str());
        const bool two = std::string(r.channel) == "both", sumMode = std::string(r.channel) == "sum";
        for (size_t id : ids) {
            const K22Case& c = cs[id];
            CHECK(!c.res.empty(), "K22b %s, %.0f ms: van eredmény (%s)", c.name, c.delayMs, c.err.c_str());
            double at = 0.0, dC = 0.0;
            bool ok = k22SameCurve(c.res, r.res, sumMode ? "verify_measured_dbs" : "measured_dbs", dC, at);
            for (const char* k : { "measured_left_dbs", "measured_right_dbs" })
                if (two) ok = k22SameCurve(c.res, r.res, k, dC, at) && ok;
            const char* snrKey = sumMode ? "verify_snr_db" : "snr_db";
            const double dSnr = std::fabs(jsonNum(c.res, snrKey) - jsonNum(r.res, snrKey));
            const double postL = c.hasL ? c.irL.ir.size() / 48000.0 - c.irL.peak / 48000.0 : 0.0;
            const double postR = c.hasR ? c.irR.ir.size() / 48000.0 - c.irR.peak / 48000.0 : 0.0;
            std::printf("   -> %-22s %4.0f ms: görbe %.3f dB, SNR %+.2f dB, IR a csúcs után %.3f / %.3f s, felvétel +%.2f s\n", c.name,
                        c.delayMs, dC, dSnr, postL, postR, c.recSec - r.recSec);
            CHECK(ok, "K22b %s, %.0f ms: a görbe 20 kHz-ig azonos (%.3f dB, %.0f Hz)", c.name, c.delayMs, dC, at);
            CHECK(dSnr < 0.3, "K22b %s, %.0f ms: a jel-zaj viszony nem függ a késéstől (%.2f dB)", c.name, c.delayMs, dSnr);
            CHECK(jsonNum(c.res, snrKey) > (std::string(c.name) == "brumm" ? 15.0 : 40.0), "K22b %s, %.0f ms: a jel-zaj viszony jó (brummnál > 15 dB)", c.name, c.delayMs);
            if (std::string(c.name) != "brumm") CHECK(c.res.find("\"hum_hz\"") == std::string::npos, "K22b %s, %.0f ms: nincs téves brummjelzés", c.name, c.delayMs);
            if (sumMode) continue;
            const double wantL = (two ? (c.tailSec > 1.5f ? c.tailSec + 0.5 : 1.0) : c.tailSec) - (fromSweep ? 0.04 : 0.02);
            // 2,9 s-nál a hamis lejátszó fájlolvasása is a késésbe számít, és ami a felvétel felső korlátján túl van, az a
            // felvétel végi lecsengésből hiányzik
            const double cap = c.delayMs >= 2900.0f ? 0.12 : 0.0;
            if (std::string(c.channel) != "right") CHECK(c.hasL && postL > wantL - (two ? 0.0 : cap) && postL < wantL + 0.15,
                "K22b %s, %.0f ms: a bal hosszú IR teljes (%.3f s, várt %.3f s)", c.name, c.delayMs, postL, wantL);
            if (std::string(c.channel) != "left") CHECK(c.hasR && postR > c.tailSec - 0.02 - cap && postR < c.tailSec + 0.15,
                "K22b %s, %.0f ms: a jobb hosszú IR teljes (%.3f s)", c.name, c.delayMs, postR);
            if (two) CHECK(std::fabs(jsonNum(c.res, "lr_delay_ms") - 1.0) < 0.02, "K22b %s, %.0f ms: a bal–jobb különbség 1 ms (%.3f)",
                           c.name, c.delayMs, jsonNum(c.res, "lr_delay_ms"));
            // A mérés csak a tényleges késéssel hosszabb (a 0,1 s-os lépés és a terhelés ráhagyásával)
            CHECK(c.recSec - r.recSec < (longest ? MS::kMaxExtraRecSec : c.delayMs * 0.001) + 0.35, "K22b %s, %.0f ms: a felvétel csak a késéssel hosszabb (%+.2f s)",
                  c.name, c.delayMs, c.recSec - r.recSec);
        }
    };
    same(both);
    same(left);
    same(right);
    same(sum);
    same(tail);
    // (c) Lágyan induló kimenet, kihallhatatlan bemelegítés (a sweep adja a késést), felvétel közben nem olvasható mikrofon
    same({ both[0], soft });
    same({ both[0], muted }, true, true);
    same({ left[0], mutedL }, true, true);
    same({ both[0], noSnap }, false, true);
    // (d) Brumm: a jelzés, a kapu és a kivonás nem függ a késéstől (kivonás nélkül a brumm fázisa is számítana a görbében)
    same(humC);
    for (size_t id : humC) {
        const std::string& j = cs[id].res;
        CHECK(j.find("\"hum_hz\":50") != std::string::npos && j.find("\"hum_rejected\":false") != std::string::npos &&
                  j.find("\"hum_removed\":true") != std::string::npos, "K22d brumm %.0f ms késéssel is jelezve és kivonva", cs[id].delayMs);
    }
    // (e) Csonka vagy hiányzó jelből hiba lesz, nem eredmény; csak a meglévő kódokkal
    for (size_t id : bad) {
        const K22Case& c = cs[id];
        const auto p = c.err.find("\"error\":\"");
        const std::string code = p == std::string::npos ? "" : c.err.substr(p + 9, c.err.find('"', p + 9) - p - 9);
        std::printf("   -> %s: %s\n", c.name, code.c_str());
        CHECK(c.res.empty() && (code == "NO_SIGNAL" || code == "MIC_TOO_QUIET" || code == "NO_INPUT_DEVICE" || code == "NOISY_ROOM"),
              "K22e %s: hiba, nem „Kész” (%s)", c.name, c.err.c_str());
    }
    // (f) Szintpróba: a 6 dB-es lépcsőt a késés helyén nézi
    for (size_t i = 0; i < lvl.size(); ++i) {
        const K22Case& c = cs[lvl[i]];
        CHECK(c.err.empty() && c.warned == static_cast<int>(i % 2), "K22f %s, %.0f ms: figyelmeztetés = %d", c.name, c.delayMs, c.warned);
    }
    std::printf("   -> K22 rendben (%.0f s)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
}

// ---- K29: két halk csippanás a helyi mérőjelben (megakadás, óraeltérés) ----

/** 24 dB/oktávos mélysugárzó: 25–120 Hz. */
static void k29Sub(std::vector<float>& x) {
    auto run = [&x](bool high, double f0, double q) {
        const double w = 2.0 * M_PI * f0 / 48000.0, al = std::sin(w) / (2.0 * q), cw = std::cos(w), a0 = 1.0 + al;
        const double b1 = (high ? -(1.0 + cw) : 1.0 - cw) / a0, b0 = std::fabs(b1) / 2.0;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (auto& v : x) {
            const double y = b0 * v + b1 * x1 + b0 * x2 + 2.0 * cw / a0 * y1 - (1.0 - al) / a0 * y2;
            x2 = x1; x1 = v; y2 = y1; y1 = y;
            v = static_cast<float>(y);
        }
    };
    for (double q : { 0.5412, 1.3066 }) { run(false, 120.0, q); run(true, 25.0, q); }
}

struct K29Case {
    const char* name;
    const char* channel;
    double sec = 1.0;                         // a sweep hossza
    std::function<void(FakeWorld&, const ChirpSpots&)> setup{};
    bool chirp = true;
    bool verify = false;                      // az utána következő ellenőrző mérés és „Hozzáadás” is
    // eredmény
    std::string res{}, err{}, resAdd{}, resVerify{};
    MeasurementSession::ChirpCheck chk{};
    std::vector<float> irL{}, irR{};
    std::vector<float> playedL{}, playedR{};
    double lastProgress = 0.0;
};

static void k29Run(K29Case& c, size_t idx) {
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;                   // a jobb 1 ms-mal később
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.roomL.reflections = w.roomR.reflections = { { 4.0f, 0.4f } };
    w.usbLatencyMs = 1364.0f;                 // a valódi próbán mért késés
    w.noiseFromPlay = true;
    MeasureConfig cfg;
    cfg.channel = c.channel;
    cfg.durationSec = static_cast<float>(c.sec);
    cfg.targetType = "flat";
    cfg.smoothingFraction = 12;
    cfg.keepIr = true;
    if (c.setup) c.setup(w, chirpSpots(c.sec, cfg.tailSec, std::string(c.channel) == "both"));
    SessionDeps d = fakeDeps(w);
    d.timingChirp = c.chirp;
    d.tempDir = (std::filesystem::path(testTempDir()) / ("k29-" + std::to_string(idx))).string();
    std::error_code ec;
    std::filesystem::create_directories(d.tempDir, ec);
    MeasurementSession s(d);
    std::string e;
    auto measure = [&](bool append, bool verify) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        std::string r;
        if (!s.startMeasurement(cfg, "mic1", e, append, verify)) { c.err = e; return r; }
        r = waitFor(w, s, "measurement_result", 60.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::lock_guard<std::mutex> lk(w.mu);
        for (const auto& p : w.posts) {
            if (c.err.empty() && p.find("measurement_error") != std::string::npos) c.err = p;
            if (p.find("sweep_playback") != std::string::npos && p.find("level_db") != std::string::npos) c.lastProgress = jsonNum(p, "progress");
        }
        return r;
    };
    c.res = measure(false, false);
    c.chk = s.lastChirps();
    {
        std::lock_guard<std::mutex> lk(w.mu);
        c.playedL = w.playedL;
        c.playedR = w.playedR;
    }
    if (c.res.empty()) return;
    const int pid = static_cast<int>(jsonNum(c.res.substr(c.res.find("\"points\":[")), "id"));
    MeasurementSession::StoredIr ir;
    if (cfg.channel != "right" && s.getIr(pid, "left", ir)) c.irL = ir.ir;
    if (cfg.channel != "left" && s.getIr(pid, "right", ir)) c.irR = ir.ir;
    if (c.verify) {
        c.resAdd = measure(true, false);
        c.resVerify = measure(false, true);
    }
}

/** A legnagyobb eltérés két görbe között [lo, hi]-ban, ahol a viszonyítási görbe −12 dB fölött van. */
static double k29Diff(const std::string& a, const std::string& ref, const char* key, double lo = 30.0, double hi = 18000.0) {
    const auto f = jsonArr(ref, "freqs"), ma = jsonArr(a, key), mr = jsonArr(ref, key);
    if (f.size() < 200 || ma.size() != f.size() || mr.size() != f.size()) return 999.0;
    double m = 0.0;
    for (size_t i = 0; i < f.size(); ++i)
        if (f[i] >= lo && f[i] <= hi && mr[i] > -12.0) m = std::max(m, std::fabs(ma[i] - mr[i]));
    return m;
}

static void testK29TimingChirps() {
    std::printf("[K29] Két halk csippanás a helyi mérésben: megakadás, óraeltérés; ha nem hallatszik, minden a régi\n");
    using MS = MeasurementSession;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<K29Case> cs;
    auto add = [&](const char* n, const char* ch, double sec, std::function<void(FakeWorld&, const ChirpSpots&)> f = {}, bool chirp = true) {
        K29Case c{ n, ch, sec, std::move(f), chirp };
        cs.push_back(std::move(c));
        return cs.size() - 1;
    };
    // A bitre összevetett mérések felvétele egyforma hosszú, és a hang pontosan a kéréskor indul: valós időben mindkettő
    // futásonként szór, és a késés mérése ezektől is függ (a K29 előtt is)
    auto fixTime = [](FakeWorld& w) { w.recTotal = 14 * 48000; w.playAtRequest = true; };
    auto pad = [=](FakeWorld& w, const ChirpSpots&) { fixTime(w); };
    auto muteBoth = [=](FakeWorld& w, const ChirpSpots& c) { fixTime(w); w.silenced = { { c.a1, c.b1 }, { c.a2, c.b2 } }; };
    auto subPad = [=](FakeWorld& w, const ChirpSpots&) { w.speaker = k29Sub; fixTime(w); };
    auto subMute = [&](FakeWorld& w, const ChirpSpots& c) { w.speaker = k29Sub; muteBoth(w, c); };
    auto sub = [](FakeWorld& w, const ChirpSpots&) { w.speaker = k29Sub; };
    auto drift = [](double ppm) { return [ppm](FakeWorld& w, const ChirpSpots&) { w.micPpm = ppm; }; };
    // a sweep közepén (egy oldalnál 6 s-os sweep, a fájl 6. másodperce)
    auto jump = [](float ms, size_t at) { return [=](FakeWorld& w, const ChirpSpots&) { w.jumpMs = ms; w.jumpAt = at; }; };

    // (a) hibátlan mérés
    const size_t okL = add("bal", "left", 1.0, pad), okR = add("jobb", "right", 1.0), okB = add("két oldal", "both", 1.0, pad);
    cs[okL].verify = true;
    const size_t oldL = add("bal, régi jel", "left", 1.0, pad, false), oldB = add("két oldal, régi jel", "both", 1.0, pad, false);
    // (b) nem hallatszó csippanás: bitre a régi eredmény
    const size_t muL = add("bal, néma csippanás", "left", 1.0, muteBoth), muB = add("két oldal, néma csippanás", "both", 1.0, muteBoth);
    const size_t suO = add("mélysugárzó, régi jel", "left", 1.0, subPad, false), suM = add("mélysugárzó, néma csippanás", "left", 1.0, subMute);
    const size_t su = add("mélysugárzó", "left", 1.0, sub);
    const size_t fr = add("csak elöl", "left", 1.0, [](FakeWorld& w, const ChirpSpots& c) { w.silenced = { { c.a2, c.b2 } }; });
    const size_t bk = add("csak hátul", "left", 1.0, [](FakeWorld& w, const ChirpSpots& c) { w.silenced = { { c.a1, c.b1 } }; });
    const size_t late = add("késve induló kimenet", "both", 1.0, [](FakeWorld& w, const ChirpSpots&) { w.softStartMs = 400.0f; });
    const size_t later = add("az első csippanás után induló kimenet", "left", 1.0, [](FakeWorld& w, const ChirpSpots&) { w.softStartMs = 1900.0f; });
    // (c) óraeltérés
    const size_t rL = add("bal 6 s", "left", 6.0), rB = add("két oldal 6 s", "both", 6.0);
    std::vector<size_t> dL, dB, dOld;
    const double ppms[] = { 50.0, 100.0, 200.0, -100.0 };
    for (double p : ppms) {
        dL.push_back(add("bal, óraeltérés", "left", 6.0, drift(p)));
        dB.push_back(add("két oldal, óraeltérés", "both", 6.0, drift(p)));
        dOld.push_back(add("bal, óraeltérés, régi jel", "left", 6.0, drift(p), false));
    }
    const size_t far = add("400 ppm", "left", 6.0, drift(400.0));
    // (d) megakadás a sweepben
    std::vector<size_t> bad;
    for (float ms : { 3.0f, 5.0f, 20.0f, 100.0f, 200.0f }) bad.push_back(add("megakadás, bal", "left", 6.0, jump(ms, 288000)));
    for (float ms : { 5.0f, 20.0f }) bad.push_back(add("megakadás, két oldal", "both", 6.0, jump(ms, 288000)));
    const size_t j3B = add("3 ms megakadás, két oldal", "both", 6.0, jump(3.0f, 288000));
    // (e) zajos és brummos szoba
    auto noisy = [](FakeWorld& w, const ChirpSpots&) { w.stationaryNoise = 0.012f; };
    auto humR = [](FakeWorld& w, const ChirpSpots&) { w.humAmp = 0.02; w.humOdd = 0.3; };
    const size_t nz = add("zajos szoba", "left", 6.0, noisy), nzD = add("zajos szoba, 100 ppm", "left", 6.0,
        [](FakeWorld& w, const ChirpSpots&) { w.stationaryNoise = 0.012f; w.micPpm = 100.0; });
    const size_t hm = add("brummos szoba", "both", 6.0, humR);
    const size_t hmD = add("brummos szoba, 100 ppm", "both", 6.0, [](FakeWorld& w, const ChirpSpots&) { w.humAmp = 0.02; w.humOdd = 0.3; w.micPpm = 100.0; });

    std::atomic<size_t> next{ 0 };
    std::vector<std::thread> pool;
    for (int t = 0; t < 8; ++t)
        pool.emplace_back([&] { for (size_t i; (i = next++) < cs.size();) k29Run(cs[i], i); });
    for (auto& t : pool) t.join();
    for (const auto& c : cs)
        if (c.chirp) std::printf("   -> %-38s %s%s\n", c.name, c.chk.used ? MS::chirpLogText(c.chk).c_str() : "-", c.err.empty() ? "" : " [hiba]");

    // Bitre azonos-e két mérés eredménye
    auto sameAsOld = [](const K29Case& a, const K29Case& b) {
        bool same = !a.irL.empty() && a.irL == b.irL && a.irR == b.irR;
        for (const char* k : { "freqs", "measured_dbs", "measured_left_dbs", "measured_right_dbs" }) same = same && jsonArr(a.res, k) == jsonArr(b.res, k);
        for (const char* k : { "snr_db", "peak_db", "lr_delay_ms" })
            same = same && (a.res.find(k) == std::string::npos ? b.res.find(k) == std::string::npos : jsonNum(a.res, k) == jsonNum(b.res, k));
        return same;
    };
    // Két IR legnagyobb eltérése a csúcshoz képest (dB)
    auto irDiffDb = [](const std::vector<float>& a, const std::vector<float>& b) {
        if (a.empty() || a.size() != b.size()) return 999.0;
        double m = 0.0, pk = 1e-30;
        for (size_t i = 0; i < a.size(); ++i) {
            m = std::max(m, std::fabs(static_cast<double>(a[i]) - b[i]));
            pk = std::max(pk, std::fabs(static_cast<double>(b[i])));
        }
        return m > 0.0 ? 20.0 * std::log10(m / pk) : -300.0;
    };

    // (a) A jel: a csippanás a mért oldalon (két oldalnál a balon), 12 dB-lel a sweep csúcsa alatt; minden más bitre a régi
    const float amp = static_cast<float>(std::pow(10.0, MeasureConfig{}.levelDb / 20.0));
    const auto beep = remote_align::pilotSignal(amp * static_cast<float>(std::pow(10.0, MS::kChirpRelDb / 20.0)));
    float pk = 0.0f;
    for (float v : beep) pk = std::max(pk, std::fabs(v));
    CHECK(beep.size() == 9600 && 20.0 * std::log10(pk / amp) <= -12.0 + 1e-3 && beep.front() == 0.0f && std::fabs(beep.back()) < 1e-4f && std::fabs(beep[48]) < 0.01f * pk + 1e-6f,
          "K29a 0,2 s, a csúcsa legalább 12 dB-lel a sweepé alatt (%.2f dB), lágy fel- és lefutás", 20.0 * std::log10(pk / amp));
    for (size_t id : { okL, okR, okB }) {
        const K29Case& c = cs[id];
        const auto sp = chirpSpots(c.sec, 1.5, id == okB);
        const auto& on = id == okR ? c.playedR : c.playedL;
        const auto& off = id == okR ? c.playedL : c.playedR;
        bool same = on.size() > sp.b2, quiet = true;
        for (size_t i = 0; same && i < beep.size(); ++i) {
            same = on[sp.a1 + i] == beep[i] && on[sp.a2 + i] == beep[i];
            quiet = quiet && off[sp.a1 + i] == 0.0f && off[sp.a2 + i] == 0.0f;
        }
        CHECK(same && quiet, "K29a %s: a két csippanás a helyén, csak a mért oldalon", c.name);
        CHECK(!c.res.empty() && c.chk.front && c.chk.back && std::fabs(c.chk.ppm) < 1.0 && !c.chk.fixed, "K29a %s: mindkettő megvan, nincs javítás (%.2f ppm; %s)", c.name, c.chk.ppm, c.err.c_str());
        CHECK(c.lastProgress > 0.43 && c.lastProgress <= 0.4501, "K29a %s: a haladásjelző a felvétel végén ér a végére (%.3f)", c.name, c.lastProgress);
    }
    for (const auto& [n, o] : { std::pair{ okL, oldL }, std::pair{ okB, oldB } }) {
        const auto sp = chirpSpots(1.0, 1.5, n == okB);
        const auto L = withoutChirps(cs[n].playedL, sp);
        const auto& O = cs[o].playedL;
        bool same = O.size() <= L.size() && cs[n].playedR.size() == L.size();
        for (size_t i = 0; same && i < L.size(); ++i)
            same = L[i] == (i < O.size() ? O[i] : 0.0f) && cs[n].playedR[i] == (i < O.size() ? cs[o].playedR[i] : 0.0f);
        CHECK(same, "K29a %s: a csippanásokon kívül minden minta bitre a régi, a helyén", cs[n].name);
        // A hallatszó csippanás a szobaszűrők parányi utócsengésével benne van a felvételben, ezért itt nem bitre azonos
        const double di = std::max(irDiffDb(cs[n].irL, cs[o].irL), n == okB ? irDiffDb(cs[n].irR, cs[o].irR) : -300.0);
        const double dc = k29Diff(cs[n].res, cs[o].res, "measured_dbs"), ds = jsonNum(cs[n].res, "snr_db") - jsonNum(cs[o].res, "snr_db");
        std::printf("   -> %s, hallatszó csippanás a régi jelhez képest: IR %.1f dB, görbe %.4f dB, jel-zaj %+.4f dB\n", cs[n].name, di, dc, ds);
        CHECK(di < -100.0 && dc < 0.02 && std::fabs(ds) < 0.02, "K29a %s: a hallatszó csippanás az eredményt nem változtatja (IR %.1f dB, görbe %.4f dB, jel-zaj %+.4f dB)", cs[n].name, di, dc, ds);
    }
    CHECK(!cs[okL].resAdd.empty() && cs[okL].resAdd.find("\"point_count\":2") != std::string::npos && k29Diff(cs[okL].resAdd, cs[okL].res, "measured_dbs") < 0.02,
          "K29a „Hozzáadás”: két pont, azonos görbe (%s)", cs[okL].err.c_str());
    // Lánc nélkül az ellenőrző görbe a korrekció nélkülivel egyezik
    const auto vf = jsonArr(cs[okL].resVerify, "verify_measured_dbs"), vm = jsonArr(cs[okL].resVerify, "measured_dbs"), fq = jsonArr(cs[okL].resVerify, "freqs");
    double dV = vf.size() > 200 && vf.size() == vm.size() && vf.size() == fq.size() ? 0.0 : 999.0;
    for (size_t i = 0; dV < 999.0 && i < vf.size(); ++i)
        if (fq[i] >= 30.0 && fq[i] <= 18000.0 && vm[i] > -12.0) dV = std::max(dV, std::fabs(vf[i] - vm[i]));
    CHECK(dV < 0.1, "K29a ellenőrző mérés: azonos görbe (%.3f dB; %s)", dV, cs[okL].err.c_str());

    // (b) Nem hallatszó csippanásnál a régi út bitre
    for (const auto& [n, o] : { std::pair{ muL, oldL }, std::pair{ muB, oldB }, std::pair{ suM, suO } }) {
        CHECK(!cs[n].res.empty() && !cs[n].chk.front && !cs[n].chk.back && !cs[n].chk.fixed, "K29b %s: egyik sem hallatszik, van eredmény (%s)", cs[n].name, cs[n].err.c_str());
        CHECK(sameAsOld(cs[n], cs[o]), "K29b %s: a görbe, a jel-zaj viszony és az IR bitre a régi", cs[n].name);
    }
    CHECK(!cs[su].res.empty() && !cs[su].chk.front && !cs[su].chk.back, "K29b mélysugárzón a csippanás nem szól, van eredmény (%s)", cs[su].err.c_str());
    const double dSub = k29Diff(cs[su].res, cs[suO].res, "measured_dbs", 20.0, 200.0), dSnr = jsonNum(cs[su].res, "snr_db") - jsonNum(cs[suO].res, "snr_db");
    CHECK(dSub < 0.001 && std::fabs(dSnr) < 0.01, "K29b mélysugárzó: a görbe %.5f dB-en, a jel-zaj viszony %.4f dB-en belül a régi", dSub, dSnr);
    CHECK(!cs[fr].res.empty() && cs[fr].chk.front && !cs[fr].chk.back && !cs[bk].res.empty() && !cs[bk].chk.front && cs[bk].chk.back, "K29b ha csak az egyik hallatszik: mai út, és a naplóból látszik, melyik");
    CHECK(MS::chirpLogText(cs[fr].chk).find("elöl megvan") != std::string::npos && MS::chirpLogText(cs[fr].chk).find("hátul NINCS") != std::string::npos &&
              MS::chirpLogText(cs[bk].chk).find("elöl NINCS") != std::string::npos && MS::chirpLogText(cs[bk].chk).find("hátul megvan") != std::string::npos, "K29b naplósor");
    CHECK(!cs[late].res.empty() && cs[late].chk.front && cs[late].chk.back && std::fabs(cs[late].chk.ppm) < 1.0 && k29Diff(cs[late].res, cs[okB].res, "measured_dbs") < 0.02, "K29b késve induló kimenet (%s)", cs[late].err.c_str());
    CHECK(!cs[later].res.empty() && !cs[later].chk.front && cs[later].chk.back && k29Diff(cs[later].res, cs[okL].res, "measured_dbs") < 0.02, "K29b az első csippanást elnyelő kimenet: mai út (%s)", cs[later].err.c_str());

    // (c) Óraeltérés: mérve és javítva
    for (size_t i = 0; i < dL.size(); ++i) {
        const K29Case &l = cs[dL[i]], &b = cs[dB[i]], &o = cs[dOld[i]];
        CHECK(!l.res.empty() && !b.res.empty() && !o.res.empty() && l.chk.fixed && b.chk.fixed, "K29c %.0f ppm: javítva (%s %s)", ppms[i], l.err.c_str(), b.err.c_str());
        CHECK(std::fabs(l.chk.ppm - ppms[i]) < 1.0 && std::fabs(b.chk.ppm - ppms[i]) < 1.0, "K29c %.0f ppm: mérve %.2f és %.2f", ppms[i], l.chk.ppm, b.chk.ppm);
        const double e = k29Diff(l.res, cs[rL].res, "measured_dbs"), e0 = k29Diff(o.res, cs[rL].res, "measured_dbs");
        const double eL = k29Diff(b.res, cs[rB].res, "measured_left_dbs"), eR = k29Diff(b.res, cs[rB].res, "measured_right_dbs"), lr = jsonNum(b.res, "lr_delay_ms");
        std::printf("   -> %+.0f ppm: a görbe hibája %.3f dB (javítás nélkül %.2f dB); két oldal %.3f / %.3f dB, bal–jobb %.3f ms\n", ppms[i], e, e0, eL, eR, lr);
        CHECK(e < 0.2 && eL < 0.2 && eR < 0.2 && e < e0, "K29c %.0f ppm: a görbe a javítás után egyezik (%.3f, %.3f, %.3f dB)", ppms[i], e, eL, eR);
        CHECK(std::fabs(lr - 1.0) < 0.03, "K29c %.0f ppm: a bal–jobb különbség helyes (%.3f ms)", ppms[i], lr);
    }
    // (d) Megakadás vagy túl nagy eltérés: NO_SIGNAL, nincs eredmény
    bad.push_back(far);
    for (size_t id : bad)
        CHECK(cs[id].res.empty() && cs[id].err.find("\"NO_SIGNAL\"") != std::string::npos, "K29d %s: NO_SIGNAL (%.0f ppm; %s)", cs[id].name, cs[id].chk.ppm, cs[id].err.c_str());
    // Ismert korlát: két oldalnál (16 s a két csippanás között) a 3 ms-os megakadás óraeltérésnek látszik
    CHECK(!cs[j3B].res.empty() && cs[j3B].chk.fixed && std::fabs(cs[j3B].chk.ppm - 189.0) < 5.0, "K29d két oldalnál 3 ms óraeltérésnek látszik (%.1f ppm)", cs[j3B].chk.ppm);

    // (e) Zajos és brummos szoba
    for (size_t id : { nz, nzD, hm, hmD }) {
        const K29Case& c = cs[id];
        const double want = id == nzD || id == hmD ? 100.0 : 0.0;
        CHECK(!c.res.empty() && c.chk.front && c.chk.back && std::fabs(c.chk.ppm - want) < 3.0, "K29e %s: mindkettő megvan, %.2f ppm (%s)", c.name, c.chk.ppm, c.err.c_str());
        std::printf("   -> %s: jel-zaj %.1f dB, eltérés a csendes mérés görbéjétől %.2f dB\n", c.name, jsonNum(c.res, "snr_db"),
                    k29Diff(c.res, cs[id == hm || id == hmD ? rB : rL].res, "measured_dbs", 200.0, 18000.0));
    }
    std::printf("   -> K29 rendben (%.0f s)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
}

/**
 * U1: ellenőrző mérés ("verify"). (a) A lánc beállítása a két mérési módban (measureBypassParams, a valódi függvény).
 * (b) A mérésvezénylő: verify-nál a lánc a Verify módot kapja, a pontok külön listában maradnak, a verify_* mezők egy
 * ismert hibájú hamis szobán (+8 dB módus 60 Hz-en) helyesek, és a lánc a végén, leállításkor és lejátszási hibánál
 * is visszaáll. A hamis lánc (fakeDeps) a „beállított” korrekciót csak Off és Verify módban alkalmazza.
 */
static void testU1VerifyMeasurement() {
    std::printf("[U1] Ellenőrző mérés: kétszintű mérési mód, elkülönített pontok, verify_* mezők\n");

    // (a) measureBypassParams: minden kapcsoló be, nem alapértékek
    {
        using namespace ee_analyzer;
        ParamData sv{};
        sv.flags = kFlagEq | kFlagCrossfeed | kFlagConvolver | kFlagLimiter | kFlagBass | kFlagMagic | kFlagMono |
                   kFlagAutogain | kFlagOutStage | kFlagLoudness | kFlagStereoTools | kFlagInitialized;
        sv.preampDb = -6.5f;
        sv.subsonicHz = 25;
        sv.numBands = 1;
        sv.bands[0].freq = 60.0f;
        sv.bands[0].gainDb = -8.0f;
        sv.eqCompare = 1;
        sv.convCompare = 1;
        sv.monoCompare = 1;
        sv.chDelayMs[1] = 1.5f;
        const ParamData full = measureBypassParams(sv, MeasureBypass::Full);
        const uint32_t oldMask = kFlagEq | kFlagCrossfeed | kFlagConvolver | kFlagBass | kFlagMagic | kFlagMono |
                                 kFlagAutogain | kFlagOutStage | kFlagLoudness | kFlagStereoTools;
        CHECK(full.flags == (sv.flags & ~oldMask) && full.preampDb == 0.0f && full.subsonicHz == 0,
              "U1.1 Full: a régi maszk (csak a limiter és a jelzőbit marad), előerősítés 0, mélyvágás ki (flags %#x)", full.flags);
        ParamData fullRest = full;   // a többi mező érintetlen
        fullRest.flags = sv.flags; fullRest.preampDb = sv.preampDb; fullRest.subsonicHz = sv.subsonicHz;
        CHECK(std::memcmp(&fullRest, &sv, sizeof(ParamData)) == 0, "U1.1 Full: más mező nem változik");

        const ParamData ver = measureBypassParams(sv, MeasureBypass::Verify);
        const uint32_t verOff = kFlagCrossfeed | kFlagBass | kFlagMagic | kFlagLoudness | kFlagStereoTools | kFlagAutogain |
                                kFlagMono;
        CHECK(ver.flags == (sv.flags & ~verOff), "U1.2 Verify: csak a hangszínező modulok és a Mono kapcsolnak ki (flags %#x)", ver.flags);
        CHECK(!(ver.flags & kFlagMono), "U1.2 Verify: a Mono-keverés ki (a bal mérés mélyén ne szóljon a jobb hangszóró)");
        CHECK((ver.flags & (kFlagEq | kFlagConvolver | kFlagOutStage | kFlagLimiter)) ==
                  (kFlagEq | kFlagConvolver | kFlagOutStage | kFlagLimiter),
              "U1.2 Verify: az EQ, a konvolver, a kimeneti fokozat és a limiter bent marad");
        CHECK(ver.subsonicHz == 0, "U1.2 Verify: a mélyvágás ki, mint a Full módban (a mérés nyers; %d Hz)", ver.subsonicHz);
        {   // S10-M1: a közös fázissimítás korrekció: a nyers (Full) mérésnél ki, az ellenőrzőnél bent marad
            ParamData ps = sv;
            ps.set(kFlagPhaseSmooth, true);
            ps.psCount = 2;
            const ParamData psFull = measureBypassParams(ps, MeasureBypass::Full);
            const ParamData psVer = measureBypassParams(ps, MeasureBypass::Verify);
            CHECK(!psFull.has(kFlagPhaseSmooth) && psVer.has(kFlagPhaseSmooth) && psVer.psCount == 2,
                  "U1.S10 a fázissimítás a Full mérésnél ki, a Verify mérésnél bent marad");
        }
        {   // A Felharmonikusok hangszínező modul: mindkét mérésnél ki
            ParamData hm = sv;
            hm.set(kFlagHarmonics, true);
            CHECK(!measureBypassParams(hm, MeasureBypass::Full).has(kFlagHarmonics) &&
                      !measureBypassParams(hm, MeasureBypass::Verify).has(kFlagHarmonics),
                  "U1 a Felharmonikusok a Full és a Verify mérésnél is ki");
            hm.set(kFlagCompressor, true);
            CHECK(!measureBypassParams(hm, MeasureBypass::Full).has(kFlagCompressor) &&
                      !measureBypassParams(hm, MeasureBypass::Verify).has(kFlagCompressor),
                  "U1 a Kompresszor a Full és a Verify mérésnél is ki");
        }
        CHECK(ver.preampDb == -6.5f && ver.numBands == 1 && ver.bands[0].gainDb == -8.0f && ver.chDelayMs[1] == 1.5f,
              "U1.2 Verify: az előerősítés, a sávok és a kimeneti késleltetés a felhasználóé");
        // Full és Verify között csak a korrekció a különbség: a Verify-ból a korrekciót kivéve a Full-t kapjuk
        ParamData verNoCorr = ver;
        verNoCorr.flags &= ~(kFlagEq | kFlagConvolver | kFlagOutStage);
        verNoCorr.preampDb = 0.0f;
        verNoCorr.eqCompare = full.eqCompare; verNoCorr.convCompare = full.convCompare; verNoCorr.monoCompare = full.monoCompare;
        CHECK(verNoCorr.flags == full.flags && verNoCorr.subsonicHz == full.subsonicHz,
              "U1.2 Verify: a korrekción kívül ugyanaz kapcsol ki, mint a Full módban (flags %#x / %#x)", verNoCorr.flags,
              full.flags);
        CHECK(ver.eqCompare == 0 && ver.convCompare == 0 && ver.monoCompare == 0,
              "U1.2 Verify: a bent maradó modulok A/B kapcsolója ki (a korrekciót mérjük, nem az eredeti jelet)");
        const ParamData off = measureBypassParams(sv, MeasureBypass::Off);
        CHECK(std::memcmp(&off, &sv, sizeof(ParamData)) == 0, "U1.3 Off: a beállítás változatlan");
    }

    auto atF = [](const std::vector<double>& freqs, const std::vector<double>& vals, double targetF) {
        double best = 1e9, v = NAN;
        for (size_t i = 0; i < freqs.size() && i < vals.size(); ++i) {
            const double d = std::fabs(std::log(freqs[i] / targetF));
            if (d < best) { best = d; v = vals[i]; }
        }
        return v;
    };
    auto modesTail = [](FakeWorld& w, size_t n) {
        std::lock_guard<std::mutex> lk(w.mu);
        std::vector<MeasureBypass> t;
        for (size_t i = w.modes.size() > n ? w.modes.size() - n : 0; i < w.modes.size(); ++i) t.push_back(w.modes[i]);
        return t;
    };
    auto clearPosts = [](FakeWorld& w) { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
    using MB = MeasureBypass;

    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f } };   // ismert hiba: +8 dB módus 60 Hz-en
    w.chainTonal = { { 5, 100.0f, 6.0f, 0.7f } };              // hangszínező modul (mély polc): mérésnél nem szólhat
    SessionDeps deps = fakeDeps(w);
    deps.warmup = false;   // gyorsabb; a bemelegítést a K1 szakasz ellenőrzi
    MeasurementSession s(std::move(deps));
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.smoothingFraction = 6;
    std::string err;

    // Korrekció nélküli pont nélkül nincs ellenőrző mérés, és a lánchoz sem nyúl
    CHECK(!s.startMeasurement(cfg, "mic1", err, false, true) && err == "NO_POINTS", "U1.4 pont nélkül: NO_POINTS (%s)", err.c_str());
    CHECK(w.modes.empty() && !s.busy(), "U1.4 pont nélkül a lánc érintetlen, nem fut semmi");

    // Korrekció nélküli mérés: Full, utána Off; az eredményben nincs verify_* mező
    // a „beállított” korrekció (a Full mód nem hallja): a terem módusának pontos ellentettje a motor harangjával
    w.chainEq = { { 1, 60.0f, -8.0f, static_cast<float>(bellQRbjToEngine(4.0, -8.0)) } };
    CHECK(s.startMeasurement(cfg, "mic1", err), "U1.5 korrekció nélküli mérés indul");
    const std::string base = waitFor(w, s, "measurement_result", 15.0);
    CHECK(!base.empty(), "U1.5 eredmény érkezett");
    CHECK((modesTail(w, 2) == std::vector<MB>{ MB::Full, MB::Off }), "U1.5 a lánc: Full, majd Off");
    CHECK(base.find("verify") == std::string::npos, "U1.5 verify nélkül nincs verify mező (a régi eredmény)");
    const double base60 = atF(jsonArr(base, "freqs"), jsonArr(base, "measured_dbs"), 60.0);
    CHECK(base60 > 4.0, "U1.5 a korrekció nélküli görbe a módust mutatja (60 Hz: %+.2f dB)", base60);

    // Ellenőrző mérés: Verify, utána Off; a korrekció hallatszik, a pont külön marad
    clearPosts(w);
    w.chainPreampDb = -6.0f;   // a negatív előerősítés is bent van
    CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "U1.6 ellenőrző mérés indul (%s)", err.c_str());
    const std::string ver = waitFor(w, s, "measurement_result", 15.0);
    CHECK(!ver.empty(), "U1.6 eredmény érkezett");
    CHECK((modesTail(w, 2) == std::vector<MB>{ MB::Verify, MB::Off }) && !w.lastBypass, "U1.6 a lánc: Verify, majd Off");
    CHECK(s.pointCount() == 1 && s.verifyPointCount() == 1, "U1.7 a pontok külön: %zu korrekció nélküli, %zu ellenőrző",
          s.pointCount(), s.verifyPointCount());
    CHECK(static_cast<int>(jsonNum(ver, "point_count")) == 1 && static_cast<int>(jsonNum(ver, "verify_point_count")) == 1,
          "U1.7 point_count = 1, verify_point_count = 1");
    CHECK(ver.find("\"points\":[{\"id\":1,") != std::string::npos && ver.find("\"verify_points\":[{\"id\":2,") != std::string::npos,
          "U1.7 a points a korrekció nélküli (1), a verify_points az ellenőrző pontot (2) sorolja");
    CHECK(ver.find("\"verify\":true") != std::string::npos && ver.find("\"recomputed\":true") != std::string::npos,
          "U1.8 verify: true és recomputed: true (a régi kliens a meglévő eredményt frissíti)");
    const auto vf = jsonArr(ver, "freqs");
    const double ver60base = atF(vf, jsonArr(ver, "measured_dbs"), 60.0);
    const double ver60 = atF(vf, jsonArr(ver, "verify_measured_dbs"), 60.0);
    CHECK(jsonArr(ver, "verify_measured_dbs").size() == vf.size(), "U1.9 verify_measured_dbs a freqs rácsán (%zu)", vf.size());
    CHECK(std::fabs(ver60base - base60) < 0.01, "U1.9 a measured_dbs a korrekció nélküli marad (%+.2f = %+.2f dB)", ver60base, base60);
    CHECK(std::fabs(ver60) < 1.0, "U1.9 a verify_measured_dbs a korrekciót mutatja (60 Hz: %+.2f dB)", ver60);
    const double rAfter = jsonNum(ver, "verify_residual_rms_db"), rBefore = jsonNum(ver, "verify_before_residual_rms_db");
    std::printf("   -> maradék hiba 30–500 Hz (1/6 okt.): előtte %.2f dB, utána %.2f dB; SNR-romlás %.2f dB, előerősítés %.2f dB\n",
                rBefore, rAfter, jsonNum(ver, "verify_snr_drop_db"), jsonNum(ver, "verify_preamp_db"));
    CHECK(rBefore > 1.5 && rAfter < 0.5 && rBefore - rAfter > 1.0, "U1.10 a maradék hiba RMS-e csökkent (%.2f -> %.2f dB)", rBefore, rAfter);
    CHECK(std::fabs(jsonNum(ver, "verify_preamp_db") + 6.0) < 0.01, "U1.11 verify_preamp_db = -6");
    CHECK(jsonNum(ver, "verify_snr_drop_db") > 4.0 && ver.find("\"verify_low_snr\":true") != std::string::npos,
          "U1.11 a negatív előerősítés rontotta a jel-zaj viszonyt: verify_low_snr (%.2f dB)", jsonNum(ver, "verify_snr_drop_db"));
    CHECK(ver.find("\"verify_residual_band_hz\":[30.00,500.00]") != std::string::npos, "U1.11 verify_residual_band_hz");
    CHECK(ver.find("verify_measured_left_dbs") == std::string::npos, "U1.11 egy csatornánál nincs bal/jobb ellenőrző görbe");

    // Újraszámolás: a verify_* mezők megmaradnak, de "verify": true nincs (nem ellenőrző mérés váltotta ki)
    clearPosts(w);
    CHECK(s.recompute(cfg, err), "U1.12 recompute");
    const std::string rec = waitFor(w, s, "measurement_result", 3.0);
    CHECK(rec.find("\"verify_point_count\":1") != std::string::npos && rec.find("\"verify\":true") == std::string::npos,
          "U1.12 recompute: a verify_* mezők megvannak, verify: true nincs");

    // Leállítás ellenőrző mérés közben: a lánc visszaáll, új pont nem kerül be
    clearPosts(w);
    {
        MeasureConfig lc = cfg;
        lc.durationSec = 3.0f;
        CHECK(s.startMeasurement(lc, "mic1", err, true, true), "U1.13 hosszú ellenőrző mérés indul");
    }
    CHECK(waitPosts(w, "measurement_progress", 3, 5.0) >= 3, "U1.13 a mérés fut");
    s.stop();
    CHECK(!waitFor(w, s, "measurement_stopped", 5.0).empty(), "U1.13 measurement_stopped");
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK((modesTail(w, 2) == std::vector<MB>{ MB::Verify, MB::Off }) && w.bypassOn == w.bypassOff,
          "U1.13 leállítás után a lánc visszaállt (%d/%d)", w.bypassOn, w.bypassOff);
    CHECK(s.verifyPointCount() == 1 && s.pointCount() == 1, "U1.13 leállítás után nincs új pont");

    // Lejátszási hiba ellenőrző mérésnél: hibaüzenet, a lánc visszaáll
    clearPosts(w);
    w.failPlay = true;
    CHECK(s.startMeasurement(cfg, "mic1", err, true, true), "U1.14 ellenőrző mérés indul (a lejátszás hibás lesz)");
    const std::string pe = waitFor(w, s, "measurement_error", 5.0);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    w.failPlay = false;
    CHECK(pe.find("PLAYBACK_FAILED") != std::string::npos, "U1.14 hiba: PLAYBACK_FAILED");
    CHECK((modesTail(w, 2) == std::vector<MB>{ MB::Verify, MB::Off }) && w.bypassOn == w.bypassOff,
          "U1.14 lejátszási hiba után a lánc visszaállt");
    CHECK(s.verifyPointCount() == 1, "U1.14 hiba után nincs új ellenőrző pont");

    // Ellenőrző pont törlése azonosítóval: a verify_* mezők eltűnnek, a korrekció nélküli pont marad
    clearPosts(w);
    CHECK(s.deletePoint(2, cfg, err), "U1.15 az ellenőrző pont (2) törlése");
    const std::string del = waitFor(w, s, "measurement_result", 3.0);
    CHECK(!del.empty() && del.find("verify") == std::string::npos && s.pointCount() == 1 && s.verifyPointCount() == 0,
          "U1.15 törlés után a régi eredmény, verify mező nélkül");

    // Két csatorna: bal / jobb ellenőrző görbe és maradék; új korrekció nélküli mérés törli az ellenőrző pontokat
    // A hamis lánc a 60 Hz-es sávot mindkét csatornára teszi; a jobb csatornán egy második, nem korrigált módus is van
    w.roomR = w.roomL;
    w.roomR.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f }, { 1, 200.0f, 6.0f, 4.0f } };
    w.chainPreampDb = 0.0f;
    MeasureConfig bc = cfg;
    bc.channel = "both";
    clearPosts(w);
    CHECK(s.startMeasurement(bc, "mic1", err), "U1.16 korrekció nélküli mérés, két csatorna");
    CHECK(!waitFor(w, s, "measurement_result", 15.0).empty(), "U1.16 eredmény");
    clearPosts(w);
    CHECK(s.startMeasurement(bc, "mic1", err, false, true), "U1.16 ellenőrző mérés, két csatorna");
    const std::string vb = waitFor(w, s, "measurement_result", 15.0);
    CHECK(!vb.empty() && vb.find("\"verify_measured_left_dbs\":[") != std::string::npos &&
              vb.find("\"verify_measured_right_dbs\":[") != std::string::npos,
          "U1.16 verify_measured_left_dbs / _right_dbs");
    const double rl = jsonNum(vb, "verify_residual_rms_left_db"), rr = jsonNum(vb, "verify_residual_rms_right_db");
    const double bl = jsonNum(vb, "verify_before_residual_rms_left_db"), br = jsonNum(vb, "verify_before_residual_rms_right_db");
    std::printf("   -> két csatorna: bal %.2f -> %.2f dB, jobb %.2f -> %.2f dB (a jobb 200 Hz-es módusára nincs sáv)\n", bl, rl, br, rr);
    CHECK(bl > 1.5 && rl < 0.7, "U1.16 bal: a korrekció javított (%.2f -> %.2f dB)", bl, rl);
    CHECK(br > rr + 0.5 && rr > rl + 0.8, "U1.16 jobb: részben javult, a nem korrigált módus megmaradt (%.2f -> %.2f dB)", br, rr);
    CHECK(jsonNum(vb, "verify_snr_drop_db") < 3.0 && vb.find("\"verify_low_snr\":false") != std::string::npos,
          "U1.16 előerősítés nélkül nincs SNR-figyelmeztetés");
    clearPosts(w);
    CHECK(s.startMeasurement(cfg, "mic1", err), "U1.17 új korrekció nélküli mérés (append nélkül)");
    const std::string nb = waitFor(w, s, "measurement_result", 15.0);
    CHECK(!nb.empty() && nb.find("verify") == std::string::npos && s.verifyPointCount() == 0,
          "U1.17 az új korrekció nélküli mérés törölte a régi ellenőrzést");
}

// ---- U2: a finomító kör (refine_eq.hpp) ----

namespace {

ee_analyzer::EqBandPod u2Bell(float f, float g, float q) {
    ee_analyzer::EqBandPod b{};
    b.type = 1;
    b.mode = 0;
    b.slope = 0;
    b.freq = f;
    b.gainDb = g;
    b.q = q;
    return b;
}

/** A motor rácsa (240 pont, 20 Hz – 20 kHz, log-egyenletes), rajta egy (terem)görbe a megadott szűrők összegéből. */
std::vector<FreqPoint> u2Curve(const std::vector<AutoEqBand>& filters) {
    std::vector<FreqPoint> c(240);
    for (int i = 0; i < 240; ++i) {
        c[i].freq = static_cast<float>(20.0 * std::pow(1000.0, i / 239.0));
        float v = 0.0f;
        for (const auto& b : filters) v += roomFilterDb(b, c[i].freq);
        c[i].magDb = v;
    }
    return c;
}

float u2EqAt(const std::vector<ee_analyzer::EqBandPod>& bs, float f) {
    float v = 0.0f;
    for (const auto& b : bs)
        if (chainBandEvaluable(b)) v += evalFilterDb(toAutoEqBand(b), f);
    return v;
}

float u2PeakBoost(const std::vector<ee_analyzer::EqBandPod>& bs) {
    float pk = 0.0f;
    for (const auto& p : u2Curve({})) pk = std::max(pk, u2EqAt(bs, p.freq));
    return pk;
}

/** Egy sávlista a JSON-ból ("key":[{...},...]); a mode / slope / width, ha van. */
std::vector<ee_analyzer::EqBandPod> u2JsonBands(const std::string& j, const std::string& key) {
    std::vector<ee_analyzer::EqBandPod> out;
    auto p = j.find("\"" + key + "\":[");
    if (p == std::string::npos) return out;
    p += key.size() + 4;
    const auto end = j.find(']', p);
    while (p < end) {
        const auto ob = j.find('{', p);
        if (ob == std::string::npos || ob > end) break;
        const auto cb = j.find('}', ob);
        const std::string o = j.substr(ob, cb - ob + 1);
        auto field = [&](const char* k, double def) {
            const auto q = o.find(std::string("\"") + k + "\":");
            return q == std::string::npos ? def : std::atof(o.c_str() + q + std::strlen(k) + 3);
        };
        ee_analyzer::EqBandPod b{};
        b.type = static_cast<int32_t>(field("type", 1));
        b.freq = static_cast<float>(field("freq", 1000));
        b.gainDb = static_cast<float>(field("gainDb", 0));
        b.q = static_cast<float>(field("q", 1));
        b.mode = static_cast<int32_t>(field("mode", 0));
        b.slope = static_cast<int32_t>(field("slope", 0));
        b.width = static_cast<float>(field("width", 4));
        out.push_back(b);
        p = cb + 1;
    }
    return out;
}

std::string u2JsonStr(const std::string& j, const std::string& key) {
    const auto p = j.find("\"" + key + "\":\"");
    if (p == std::string::npos) return {};
    const auto s = p + key.size() + 4;
    return j.substr(s, j.find('"', s) - s);
}

/** A 60 Hz-hez legközelebbi sáv indexe (-1: nincs sáv). */
int u2Nearest(const std::vector<ee_analyzer::EqBandPod>& bs, float f) {
    int best = -1;
    double d = 1e9;
    for (size_t i = 0; i < bs.size(); ++i) {
        const double x = std::fabs(std::log2(bs[i].freq / f));
        if (x < d) { d = x; best = static_cast<int>(i); }
    }
    return best;
}

}  // namespace

static void testU2Refine() {
    std::printf("[U2] Finomító kör: csillapítás, kis lépés, korlátok, leállás, a valódi mérésvezénylőn 3 kör\n");
    using ee_analyzer::EqBandPod;
    const std::vector<FreqPoint> flat = u2Curve({});
    const AutoEqLimits lim{};

    // (a) A lánc EQ-ja a paraméterblokkból
    {
        ee_analyzer::ParamData p{};
        p.flags = ee_analyzer::kFlagEq;
        p.numBands = 2;
        p.bands[0] = u2Bell(60.0f, -6.0f, 4.0f);
        p.bands[1].type = 3; p.bands[1].mode = 3; p.bands[1].slope = 1; p.bands[1].freq = 8000.0f;
        p.eqSplit = 1;
        p.numBandsR = 1;
        p.bandsR[0] = u2Bell(90.0f, -3.0f, 2.0f);
        const ChainEq c = chainEqFromParams(p);
        CHECK(c.eqOn && c.split && c.bands.size() == 2 && c.bandsR.size() == 1 && c.bands[1].mode == 3 &&
                  c.bands[1].slope == 1 && c.bandsR[0].freq == 90.0f,
              "U2.1 chainEqFromParams: EQ be, split, a sávok a módjukkal együtt");
        p.flags = 0;
        p.eqSplit = 0;
        const ChainEq c2 = chainEqFromParams(p);
        CHECK(!c2.eqOn && !c2.split && c2.bandsR.empty(), "U2.1 kikapcsolt EQ, közös sávok: nincs jobb lista");
        CHECK(!chainBandRefinable(p.bands[1], lim) && chainBandRefinable(p.bands[0], lim) &&
                  !chainBandRefinable(u2Bell(1000.0f, -2.0f, 1.0f), lim),
              "U2.1 állítható: csak a korrekciós sávbeli peaking (RLC BT, x1)");
    }

    // (b) Leállási feltételek (a sorrend a kiírt ok elsőbbsége)
    {
        CHECK(refineStopReason(2, 2.0, 1.75, NAN) == RefineStop::NoImprovement, "U2.2 0,25 dB javulás: no_improvement");
        CHECK(refineStopReason(2, 2.0, 1.65, NAN) == RefineStop::None, "U2.2 0,35 dB javulás: tovább");
        CHECK(refineStopReason(2, 1.0, 1.4, NAN) == RefineStop::NoImprovement, "U2.2 romlás: no_improvement");
        CHECK(refineStopReason(1, 2.0, 1.9, NAN) == RefineStop::None,
              "U2.2 az 1. körnél (az egy körös javaslat mérése) nincs javulásvizsgálat");
        CHECK(refineStopReason(2, 3.0, 1.0, 1.2) == RefineStop::BelowSpread, "U2.2 a maradék a szórás alatt: below_spread");
        CHECK(refineStopReason(2, 3.0, 1.0, 0.8) == RefineStop::None, "U2.2 a maradék a szórás fölött: tovább");
        CHECK(refineStopReason(3, 3.0, 1.0, NAN) == RefineStop::MaxRounds, "U2.2 a 3. kör mérése: max_rounds");
        CHECK(refineStopReason(2, NAN, 1.0, NAN) == RefineStop::None, "U2.2 ismeretlen előző RMS: tovább");
        CHECK(std::string(refineStopName(RefineStop::BelowSpread)) == "below_spread" &&
                  std::string(refineStopName(RefineStop::NothingToRefine)) == "nothing_to_refine",
              "U2.2 az okok neve");
    }

    // (c) Csillapítás: a maradék egy pontos −2,5 dB-es cut-igény a meglévő sáv helyén. Teljes lépés (1,0) mellett a
    // sáv −2,5 dB-t mozdul; a motor csillapításával ennek 60 %-át. A korrekciós sáv fölötti kézi sávok változatlanok.
    {
        const std::vector<EqBandPod> chain = { u2Bell(60.0f, -4.0f, 4.0f), u2Bell(1000.0f, -2.0f, 1.0f),
                                               [] { EqBandPod b{}; b.type = 3; b.mode = 3; b.slope = 1; b.freq = 8000.0f;
                                                    b.gainDb = 1.0f; b.q = 0.7f; b.width = 2.0f; return b; }() };
        const auto verify = u2Curve({ { 1, 60.0f, 2.5f, 4.0f } });   // a cél (0 dB) fölött: −2,5 dB-es igény
        const RefineResult d = refineEq(verify, flat, chain, 20.0f, 10, 3.0f, -24.0f, lim);
        const RefineResult full = refineEq(verify, flat, chain, 20.0f, 10, 3.0f, -24.0f, lim, 1.0f);
        CHECK(d.changed && full.changed && d.bands.size() == 3 && d.added == 0, "U2.3 van finomítás, új sáv nélkül");
        const float dd = d.bands[0].gainDb - chain[0].gainDb, df = full.bands[0].gainDb - chain[0].gainDb;
        std::printf("   -> 60 Hz: csillapítva %+.2f dB, teljes lépéssel %+.2f dB (arány %.2f); várható maradék %.2f dB\n", dd,
                    df, dd / df, d.predictedRmsDb);
        CHECK(df < -2.0f && df > -3.0f, "U2.3 teljes lépés: a hiba egészét veszi (%.2f dB)", df);
        CHECK(dd / df > 0.55f && dd / df < 0.65f, "U2.3 a csillapítás 60 %% (%.2f)", dd / df);
        CHECK(std::fabs(kRefineDamping - 0.6f) < 1e-6f, "U2.3 kRefineDamping = 0,6");
        CHECK(sameEqBand(d.bands[1], chain[1]) && sameEqBand(d.bands[2], chain[2]),
              "U2.3 a korrekciós sáv fölötti és a más módú sávok változatlanok");
        CHECK(d.preampDb == 0.0f, "U2.3 csak vágás: az előerősítés 0 (%.2f)", d.preampDb);
    }

    // (d) Kis lépés: nagy igény (−10 dB 70 Hz-en) mellett is legfeljebb 3 dB, 1/6 oktáv és 1,5-szeres Q egy körben
    {
        const std::vector<EqBandPod> chain = { u2Bell(60.0f, -2.0f, 4.0f) };
        const RefineResult r = refineEq(u2Curve({ { 1, 70.0f, 10.0f, 4.0f } }), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim, 1.0f);
        CHECK(r.changed && r.added == 0 && r.bands.size() == 1, "U2.4 a meglévő sáv viszi (70 Hz 1/3 oktávon belül)");
        const auto& b = r.bands[0];
        std::printf("   -> nagy igény: %.1f Hz %+.2f dB Q %.2f\n", b.freq, b.gainDb, b.q);
        CHECK(b.gainDb >= -5.01f && b.gainDb < -4.0f, "U2.4 erősítés legfeljebb 3 dB-t lép (%.2f)", b.gainDb);
        CHECK(b.freq <= 60.0f * std::pow(2.0f, 1.0f / 6.0f) + 0.01f && b.freq > 61.0f, "U2.4 frekvencia legfeljebb 1/6 oktáv (%.1f)", b.freq);
        CHECK(b.q >= 4.0f / 1.5f - 0.01f && b.q <= 6.01f, "U2.4 Q legfeljebb 1,5-szeres (%.2f)", b.q);
    }

    // (e) Emelési korlát: a lánc már +2,5 dB-t emel 200 Hz-en; a maradék még +4 dB-t kérne. A teljes EQ összegzett
    // emelése sehol sem lépi túl a +3 dB-t (amennyit az egy körös javaslat engedne).
    {
        const std::vector<EqBandPod> chain = { u2Bell(200.0f, 2.5f, 1.0f) };
        const RefineResult r = refineEq(u2Curve({ { 1, 200.0f, -4.0f, 1.0f } }), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim);
        const float pk = u2PeakBoost(r.bands);
        std::printf("   -> emelés: %+.2f dB -> összegzett csúcs %+.2f dB, előerősítés %.2f dB\n", chain[0].gainDb, pk, r.preampDb);
        CHECK(r.changed && pk > 2.6f && pk <= 3.02f, "U2.5 az összegzett emelés legfeljebb +3 dB (%.2f)", pk);
        CHECK(std::fabs(r.preampDb + pk) < 0.05f, "U2.5 az új előerősítés = −(legnagyobb összegzett emelés) (%.2f)", r.preampDb);
        // Ahol a felhasználó lánca már most többet emel, ott a finomítás nem emel tovább
        const std::vector<EqBandPod> over = { u2Bell(200.0f, 4.5f, 1.0f) };
        const RefineResult r2 = refineEq(u2Curve({ { 1, 200.0f, -3.0f, 1.0f } }), flat, over, 20.0f, 10, 3.0f, -24.0f, lim);
        CHECK(u2PeakBoost(r2.bands) <= 4.5f + 0.02f, "U2.5 a kézi +4,5 dB fölé sem megy (%.2f)", u2PeakBoost(r2.bands));
    }

    // (f) Keskeny völgy (+9 dB-es igény, Q 8, 140 Hz): nem emeli, a meglévő 100 Hz-es sáv sem mozdul felé
    {
        const std::vector<EqBandPod> chain = { u2Bell(100.0f, -3.0f, 2.0f) };
        const RefineResult r = refineEq(u2Curve({ { 1, 140.0f, -9.0f, 8.0f } }), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim);
        const float at = u2EqAt(r.bands, 140.0f) - u2EqAt(chain, 140.0f);
        std::printf("   -> keskeny völgy: változás 140 Hz-en %+.3f dB, kihagyott völgyek: %zu (%.0f Hz)\n", at,
                    r.skippedDips.size(), r.skippedDips.empty() ? 0.0f : r.skippedDips[0]);
        CHECK(!r.changed && std::fabs(at) < 0.05f, "U2.6 a keskeny völgyet nem emeli (%.3f dB)", at);
        CHECK(r.skippedDips.size() == 1 && std::fabs(std::log2(r.skippedDips[0] / 140.0f)) < 0.2f,
              "U2.6 a völgy a kihagyottak között");
    }
    // (f2) Túl mély kézi vágás (140 Hz, −6 dB, Q 6) sík teremben: a maradékban keskeny „völgy”, de azt a vágás okozza,
    // ezért a vágás visszavehető (ez nem emelés a terem kioltásába), és nem kerül a kihagyott völgyek közé
    {
        const std::vector<EqBandPod> chain = { u2Bell(140.0f, -6.0f, 6.0f) };
        const RefineResult r = refineEq(u2Curve(asRoomFilters({ { 1, 140.0f, -6.0f, 6.0f } })), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim);
        const float g = r.bands.empty() ? 0.0f : r.bands[0].gainDb;
        std::printf("   -> túl mély vágás: -6,00 -> %+.2f dB, kihagyott völgyek: %zu, összegzett csúcs %+.2f dB\n", g,
                    r.skippedDips.size(), u2PeakBoost(r.bands));
        CHECK(r.changed && g > -4.5f && g <= -2.9f, "U2.6b a túl mély vágást visszaveszi (%.2f dB)", g);
        CHECK(r.skippedDips.empty(), "U2.6b a vágás okozta völgy nem kihagyott völgy");
        CHECK(u2PeakBoost(r.bands) <= 0.05f, "U2.6b a visszavétel nem emel (%.2f)", u2PeakBoost(r.bands));
    }
    // (f3) Széles, túl mély kézi vágás (100 Hz, −6 dB, Q 1) sík teremben: a maradék +6 dB-t kér, ami a +3 dB-es
    // emelési korlát fölött van, de a meglévő vágás visszavétele, nem emelés. A meglévő sáv lép (a 3 dB-es lépéshatárig),
    // új emelő sáv nem kell, és a teljes EQ sehol sem emel
    {
        const std::vector<EqBandPod> chain = { u2Bell(100.0f, -6.0f, 1.0f) };
        const RefineResult r = refineEq(u2Curve(asRoomFilters({ { 1, 100.0f, -6.0f, 1.0f } })), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim);
        const float g = r.bands.empty() ? 0.0f : r.bands[0].gainDb;
        std::printf("   -> széles túl mély vágás: -6,00 -> %+.2f dB, új sáv: %d, összegzett csúcs %+.2f dB\n", g, r.added,
                    u2PeakBoost(r.bands));
        CHECK(r.changed && g >= -3.3f && g <= -2.9f, "U2.6c a meglévő sáv lép vissza a 0 felé (%.2f dB)", g);
        CHECK(r.added == 0, "U2.6c nincs új sáv (%d)", r.added);
        CHECK(u2PeakBoost(r.bands) <= 0.05f, "U2.6c a visszavétel nem emel (%.2f)", u2PeakBoost(r.bands));
    }

    // (g) A hangfal alsó határa (a korrekció nélküli mérésből, itt 60 Hz) alatt nincs új emelés
    {
        const RefineResult r = refineEq(u2Curve({ { 1, 40.0f, -4.0f, 1.0f } }), flat, {}, 60.0f, 10, 3.0f, -24.0f, lim);
        bool lowBoost = false;
        for (const auto& b : r.bands) lowBoost = lowBoost || (b.gainDb > 0.0f && b.freq < 60.0f);
        CHECK(!lowBoost && r.bands.empty(), "U2.7 a hangfal határa alatt nincs emelés (%zu sáv)", r.bands.size());
        // Ugyanez a határ fölött: új, széles emelő sáv
        const RefineResult r2 = refineEq(u2Curve({ { 1, 120.0f, -4.0f, 1.0f } }), flat, {}, 60.0f, 10, 3.0f, -24.0f, lim);
        bool okBoost = r2.changed && r2.added >= 1 && r2.added == static_cast<int>(r2.bands.size());
        float maxG = 0.0f;
        for (const auto& b : r2.bands) {
            okBoost = okBoost && (b.gainDb <= 0.0f || (b.freq >= 60.0f && b.q <= lim.maxBoostQ + 1e-3f));
            maxG = std::max(maxG, b.gainDb);
        }
        for (const auto& b : r2.bands) std::printf("   -> határ fölött: %.1f Hz %+.2f dB Q %.2f\n", b.freq, b.gainDb, b.q);
        CHECK(okBoost && maxG > 0.5f && u2PeakBoost(r2.bands) <= 3.02f,
              "U2.7 a határ fölött új emelő sáv(ok), Q <= maxBoostQ, összegzetten <= +3 dB (%zu sáv)", r2.bands.size());
    }

    // (h) Új sáv: a maradék a meglévő sávtól messze (200 Hz, a 60 Hz-es sáv mellett)
    {
        const std::vector<EqBandPod> chain = { u2Bell(60.0f, -6.0f, 4.0f) };
        const RefineResult r = refineEq(u2Curve({ { 1, 200.0f, 3.0f, 2.0f } }), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim);
        CHECK(r.changed && r.added == 1 && r.bands.size() == 2, "U2.8 új sáv (%d)", r.added);
        const auto& nb = r.bands[1];
        std::printf("   -> új sáv: %.1f Hz %+.2f dB Q %.2f; a 60 Hz-es: %+.2f dB\n", nb.freq, nb.gainDb, nb.q, r.bands[0].gainDb);
        CHECK(std::fabs(std::log2(nb.freq / 200.0f)) < 0.2f && nb.gainDb < -1.2f && nb.gainDb > -2.5f,
              "U2.8 az új sáv a maradék helyén, csillapítva (%.2f dB)", nb.gainDb);
        CHECK(std::fabs(r.bands[0].gainDb + 6.0f) < 0.3f, "U2.8 a 60 Hz-es sáv (nincs ott hiba) alig mozdul");
    }

    // (i) A valódi mérésvezénylő, hamis szobával: +8 dB-es módus 60 Hz-en. A felhasználó a javaslatot fél erővel
    // alkalmazta; a finomítás ebből (a lánc mostani sávjaiból) indul. 1. ellenőrzés -> 2. kör javaslata; alkalmazva
    // a 2. kör javít; a 3. kör leáll.
    auto atF = [](const std::vector<double>& freqs, const std::vector<double>& vals, double targetF) {
        double best = 1e9, v = NAN;
        for (size_t i = 0; i < freqs.size() && i < vals.size(); ++i) {
            const double d = std::fabs(std::log(freqs[i] / targetF));
            if (d < best) { best = d; v = vals[i]; }
        }
        return v;
    };
    (void)atF;
    auto clearPosts = [](FakeWorld& w) { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
    auto toChain = [](const std::vector<EqBandPod>& bs) {
        std::vector<AutoEqBand> v;
        for (const auto& b : bs) v.push_back(toAutoEqBand(b));
        return v;
    };
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f } };
    SessionDeps deps = fakeDeps(w);
    deps.warmup = false;
    deps.chainEq = [&w]() {
        std::lock_guard<std::mutex> lk(w.mu);
        ChainEq c;
        c.eqOn = true;
        for (const auto& b : w.chainEq) c.bands.push_back(u2Bell(b.freq, b.gainDb, b.q));
        return c;
    };
    MeasurementSession s(std::move(deps));
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.smoothingFraction = 6;
    std::string err;
    auto measure = [&](bool append, bool verify) {
        clearPosts(w);
        CHECK(s.startMeasurement(cfg, "mic1", err, append, verify), "U2 mérés indul (%s)", err.c_str());
        const std::string r = waitFor(w, s, "measurement_result", 20.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!r.empty(), "U2 eredmény érkezett");
        return r;
    };

    const std::string base = measure(false, false);
    CHECK(base.find("refine_") == std::string::npos && base.find("verify_round") == std::string::npos,
          "U2.9 korrekció nélküli eredményben nincs refine_* mező");
    const auto prop = u2JsonBands(base, "bands");
    const int pi = u2Nearest(prop, 60.0f);
    CHECK(pi >= 0 && prop[pi].gainDb < -5.0f, "U2.9 az egy körös javaslat vág 60 Hz-en (%zu sáv)", prop.size());
    std::vector<EqBandPod> half = prop;
    for (auto& b : half) b.gainDb *= 0.5f;   // a felhasználó fél erővel alkalmazta
    w.chainEq = toChain(half);

    const std::string v1 = measure(false, true);
    const double rms1 = jsonNum(v1, "verify_residual_rms_db");
    CHECK(static_cast<int>(jsonNum(v1, "verify_round")) == 1 && static_cast<int>(jsonNum(v1, "refine_round")) == 2 &&
              v1.find("refine_stop_reason") == std::string::npos,
          "U2.9 1. ellenőrzés: verify_round 1, refine_round 2 (%s)", u2JsonStr(v1, "refine_stop_reason").c_str());
    const auto ref2 = u2JsonBands(v1, "refine_bands");
    CHECK(ref2.size() == half.size(), "U2.10 a finomítás a lánc sávjaiból indul (%zu = %zu sáv)", ref2.size(), half.size());
    const float gHalf = half[pi].gainDb, gProp = prop[pi].gainDb, gRef = ref2[pi].gainDb;
    const float frac = (gRef - gHalf) / (gProp - gHalf);
    std::printf("   -> 60 Hz: javaslat %+.2f, alkalmazva %+.2f, a 2. kör javaslata %+.2f dB (a hiány %.0f %%-a); maradék %.2f dB, várható %.2f dB\n",
                gProp, gHalf, gRef, 100.0 * frac, rms1, jsonNum(v1, "refine_predicted_rms_db"));
    CHECK(frac > 0.35f && frac < 0.85f, "U2.10 csillapított lépés a lánc értékétől a cél felé (%.2f)", frac);
    CHECK(std::fabs(jsonNum(v1, "refine_damping") - 0.6) < 1e-6 && static_cast<int>(jsonNum(v1, "refine_max_rounds")) == 3,
          "U2.10 refine_damping 0,60, refine_max_rounds 3");
    CHECK(jsonNum(v1, "refine_preamp_db") == 0.0 && v1.find("\"refine_skipped_dips\":[]") != std::string::npos,
          "U2.10 csak vágás: refine_preamp_db 0; nincs kihagyott völgy");

    // Ugyanazzal a lánccal megismételt ellenőrzés ugyanaz a kör
    const std::string v1b = measure(false, true);
    CHECK(static_cast<int>(jsonNum(v1b, "verify_round")) == 1 && std::isnan(jsonNum(v1b, "refine_prev_rms_db")),
          "U2.11 ismételt ellenőrzés változatlan lánccal: ugyanaz a kör (verify_round %d)", static_cast<int>(jsonNum(v1b, "verify_round")));

    // A 2. kör alkalmazása és mérése: javít
    w.chainEq = toChain(ref2);
    const std::string v2 = measure(false, true);
    const double rms2 = jsonNum(v2, "verify_residual_rms_db");
    std::printf("   -> 2. kör: maradék %.2f -> %.2f dB (előző a mezőben %.2f); %s\n", rms1, rms2, jsonNum(v2, "refine_prev_rms_db"),
                v2.find("refine_round") != std::string::npos ? "a 3. kör javaslata kész" : u2JsonStr(v2, "refine_stop_reason").c_str());
    CHECK(static_cast<int>(jsonNum(v2, "verify_round")) == 2 && std::fabs(jsonNum(v2, "refine_prev_rms_db") - rms1) < 0.02,
          "U2.12 2. kör: verify_round 2, refine_prev_rms_db = az 1. kör maradéka");
    CHECK(rms2 < rms1 - 0.3, "U2.12 a 2. kör javít (%.2f -> %.2f dB)", rms1, rms2);
    CHECK(static_cast<int>(jsonNum(v2, "refine_round")) == 3, "U2.12 a 2. kör után van 3. kör (%s)",
          u2JsonStr(v2, "refine_stop_reason").c_str());

    // A 3. kör alkalmazása és mérése: leáll (legfeljebb 3 kör)
    w.chainEq = toChain(u2JsonBands(v2, "refine_bands"));
    const std::string v3 = measure(false, true);
    const std::string why = u2JsonStr(v3, "refine_stop_reason");
    std::printf("   -> 3. kör: maradék %.2f -> %.2f dB; leállás: %s\n", rms2, jsonNum(v3, "verify_residual_rms_db"), why.c_str());
    CHECK(static_cast<int>(jsonNum(v3, "verify_round")) == 3 && v3.find("refine_bands") == std::string::npos &&
              v3.find("refine_round") == std::string::npos,
          "U2.13 a 3. kör leáll: nincs újabb javaslat");
    // A 3. körben két feltétel is teljesül (a javulás < 0,3 dB, és ez a 3. kör); a kiírt ok az elsőbbség szerinti
    CHECK(why == "no_improvement" && jsonNum(v3, "refine_prev_rms_db") - jsonNum(v3, "refine_rms_db") < 0.3,
          "U2.13 a leállás oka az eredményben: no_improvement (%s)", why.c_str());

    // Új, korrekció nélküli mérés: a körök újrakezdődnek
    measure(false, false);
    const std::string n1 = measure(false, true);
    CHECK(static_cast<int>(jsonNum(n1, "verify_round")) == 1, "U2.14 új korrekció nélküli mérés után az 1. kör jön");

    // Két ellenőrző pont (két mikrofonhely): a szórás a pontok közti eltérésből
    w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f }, { 1, 150.0f, 4.0f, 2.0f } };
    const std::string n2 = measure(true, true);
    w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f } };
    const double sp = jsonNum(n2, "refine_spread_db");
    std::printf("   -> két pont: szórás %.2f dB, maradék %.2f dB, %s\n", sp, jsonNum(n2, "refine_rms_db"),
                n2.find("refine_round") != std::string::npos ? "finomítás" : u2JsonStr(n2, "refine_stop_reason").c_str());
    CHECK(static_cast<int>(jsonNum(n2, "verify_round")) == 1 && sp > 0.3,
          "U2.15 két ellenőrző pontnál refine_spread_db (%.2f dB)", sp);
    CHECK(jsonNum(n2, "refine_rms_db") < sp && u2JsonStr(n2, "refine_stop_reason") == "below_spread" &&
              n2.find("refine_bands") == std::string::npos,
          "U2.15 a maradék a pontok közti szórásnál kisebb: below_spread, nincs javaslat");

    // A lánc EQ-ja nélkül (SessionDeps::chainEq üres) nincs finomító mező: az U1 eredménye változatlan
    {
        FakeWorld w0;
        w0.roomL = w.roomL;
        SessionDeps d0 = fakeDeps(w0);
        d0.warmup = false;
        MeasurementSession s0(std::move(d0));
        CHECK(s0.startMeasurement(cfg, "mic1", err), "U2.16 mérés");
        CHECK(!waitFor(w0, s0, "measurement_result", 20.0).empty(), "U2.16 eredmény");
        while (s0.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        { std::lock_guard<std::mutex> lk(w0.mu); w0.posts.clear(); }
        CHECK(s0.startMeasurement(cfg, "mic1", err, false, true), "U2.16 ellenőrző mérés");
        const std::string r0 = waitFor(w0, s0, "measurement_result", 20.0);
        CHECK(r0.find("verify_point_count") != std::string::npos && r0.find("refine_") == std::string::npos &&
                  r0.find("verify_round") == std::string::npos,
              "U2.16 a lánc ismerete nélkül nincs refine_* és verify_round mező");
        while (s0.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// ---- F0: az ellenőrző pont IR-je (F0a) és a bal IR teljes hossza két csatornánál (F0b) ----

static void testF0VerifyIrAndLeftLength() {
    std::printf("[F0] Ellenőrző pont IR-je (F0a), a bal IR hossza két csatornánál (F0b)\n");
    auto atF = [](const std::vector<double>& freqs, const std::vector<double>& vals, double targetF) {
        double best = 1e9, v = NAN;
        for (size_t i = 0; i < freqs.size() && i < vals.size(); ++i) {
            const double d = std::fabs(std::log(freqs[i] / targetF));
            if (d < best) { best = d; v = vals[i]; }
        }
        return v;
    };
    // A komplex válasz (responseJson) szintje f-en, 1 kHz-hez képest
    auto relDb = [&](const std::string& cr, double f) {
        const auto fr = jsonArr(cr, "f"), db = jsonArr(cr, "db");
        return atF(fr, db, f) - atF(fr, db, 1000.0);
    };
    auto clearPosts = [](FakeWorld& w) { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
    auto lastPost = [](FakeWorld& w) {   // hibakereséshez: a legutolsó nem-folyamatjelző üzenet
        std::lock_guard<std::mutex> lk(w.mu);
        for (auto it = w.posts.rbegin(); it != w.posts.rend(); ++it)
            if (it->find("measurement_progress") == std::string::npos) return *it;
        return std::string("(nincs)");
    };
    auto lastId = [](const std::string& res, const char* list) {
        const auto p = res.find(std::string("\"") + list + "\":[");
        if (p == std::string::npos) return -1;
        const auto e = res.find(']', p);
        const auto q = res.rfind("{\"id\":", e);
        return q == std::string::npos || q < p ? -1 : std::atoi(res.c_str() + q + 6);
    };

    // (F0a) Egy csatorna: korrekció nélküli pont IR-rel, utána ellenőrző mérés IR-rel. A terem +8 dB-es módusát
    // (60 Hz) a „beállított” korrekció kivágja: az ellenőrző pont IR-je ezt mutatja, a korrekció nélküli nem.
    {
        FakeWorld w;
        w.roomL.delayMs = 3.0f;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f } };
        w.chainEq = { { 1, 60.0f, -8.0f, static_cast<float>(bellQRbjToEngine(4.0, -8.0)) } };
        SessionDeps deps = fakeDeps(w);
        deps.warmup = false;
        MeasurementSession s(std::move(deps));
        MeasureConfig cfg;
        cfg.durationSec = 0.5f;
        cfg.channel = "left";
        cfg.targetType = "flat";
        cfg.keepIr = true;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "F0a.1 korrekció nélküli mérés keepIr-rel");
        const std::string base = waitFor(w, s, "measurement_result", 15.0);
        const int p1 = lastId(base, "points");
        MeasurementSession::StoredIr ir1, irV, none;
        CHECK(p1 > 0 && s.getIr(p1, "left", ir1), "F0a.1 a korrekció nélküli pont IR-je megvan (id %d; utolsó üzenet: %.200s)",
              p1, lastPost(w).c_str());

        clearPosts(w);
        CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "F0a.2 ellenőrző mérés keepIr-rel (%s)", err.c_str());
        const std::string ver = waitFor(w, s, "measurement_result", 15.0);
        const int v1 = lastId(ver, "verify_points");
        CHECK(!ver.empty() && v1 > p1 && s.verifyPointCount() == 1, "F0a.2 ellenőrző pont (id %d; utolsó üzenet: %.300s)", v1,
              lastPost(w).c_str());
        CHECK(s.getIr(v1, "left", irV) && !irV.ir.empty() && !s.getIr(v1, "right", none),
              "F0a.3 az ellenőrző pont bal IR-je lekérhető (%.2f s), más csatornáé nem", irV.ir.size() / 48000.0);
        // A csúcs előtti rész 0,5 s-os sweepnél 22,8 ms (deconvPreMs; 2026-12-21 előtt 10 ms); az export a régi 10 ms-tól
        const double preV = deconvPreMs(0.5, cfg.startFreq, cfg.endFreq, kLongIrPreMs) * 48.0;
        CHECK(std::fabs(irV.sweepSec - 0.5) < 1e-6 && std::fabs(irV.peak - preV) < 2.0 &&
                  irV.pre == static_cast<size_t>(std::lround(preV)) &&
                  MeasurementSession::irExportStart(irV) == irV.pre - 480,
              "F0a.3 az IR adatai: mérőjel %.2f s, csúcs %.1f minta (%.1f ms), export %zu mintától", irV.sweepSec, irV.peak,
              preV / 48.0, MeasurementSession::irExportStart(irV));
        CHECK(s.getIr(p1, "left", none) && ver.find("ir_dropped_point_id") == std::string::npos,
              "F0a.3 a korrekció nélküli pont IR-je megmaradt, nincs ir_dropped_point_id");
        const std::string cr1 = s.responseJson(p1, "left", {}), crV = s.responseJson(v1, "left", {});
        CHECK(!crV.empty() && crV.find("\"point_id\":" + std::to_string(v1)) != std::string::npos,
              "F0a.4 a komplex válasz az ellenőrző pontra is elkészül");
        const double b60 = relDb(cr1, 60.0), v60 = relDb(crV, 60.0);
        std::printf("   -> 60 Hz (1 kHz-hez): korrekció nélkül %+.2f dB, az ellenőrző pont IR-jéből %+.2f dB\n", b60, v60);
        CHECK(b60 > 6.0 && std::fabs(v60) < 1.0,
              "F0a.4 az ellenőrző pont IR-je a korrekcióval mért terem (60 Hz: %+.2f / %+.2f dB)", b60, v60);
        AnalysisRequest rq;
        rq.kind = "etc";
        CHECK(!analysisResultJson(rq, v1, "left", "", irV.ir, irV.peak, MeasurementSession::kRate).empty(),
              "F0a.5 az ellenőrző pont IR-jéből elemzés készül (etc)");

        // keepIr nélküli ellenőrző pont: nincs IR (a régi viselkedés)
        clearPosts(w);
        MeasureConfig c0 = cfg;
        c0.keepIr = false;
        CHECK(s.startMeasurement(c0, "mic1", err, true, true), "F0a.6 ellenőrző mérés keepIr nélkül, hozzáfűzve");
        const std::string v0 = waitFor(w, s, "measurement_result", 15.0);
        const int v2 = lastId(v0, "verify_points");
        CHECK(v2 > v1 && !s.getIr(v2, "left", none) && s.getIr(v1, "left", none),
              "F0a.6 keepIr nélkül nincs IR (id %d), a korábbi ellenőrző ponté megmarad", v2);
        CHECK(s.responseJson(v2, "left", {}).empty(), "F0a.6 IR nélküli ellenőrző pontra nincs komplex válasz");

        // Törlés és új kör: az IR a ponttal együtt megy
        clearPosts(w);
        CHECK(s.deletePoint(v1, cfg, err), "F0a.7 az ellenőrző pont törlése");
        waitFor(w, s, "measurement_result", 3.0);
        CHECK(!s.getIr(v1, "left", none) && s.getIr(p1, "left", none), "F0a.7 törlés után az IR-je sincs meg, a korrekció nélkülié igen");
        clearPosts(w);
        CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "F0a.8 új, nem hozzáfűzött ellenőrző mérés");
        const std::string v3r = waitFor(w, s, "measurement_result", 15.0);
        const int v3 = lastId(v3r, "verify_points");
        CHECK(v3 > v2 && !s.getIr(v2, "left", none) && s.getIr(v3, "left", none) && s.verifyPointCount() == 1,
              "F0a.8 az új kör pontjának IR-je megvan (id %d), a régieké nem", v3);
        clearPosts(w);
        CHECK(s.startMeasurement(cfg, "mic1", err, false, false), "F0a.9 új korrekció nélküli mérés (append nélkül)");
        waitFor(w, s, "measurement_result", 15.0);
        CHECK(!s.getIr(v3, "left", none) && s.verifyPointCount() == 0, "F0a.9 a korrekció nélküli új mérés az ellenőrző IR-t is törli");
    }

    // (F0b) Két csatorna nagy (300 ms) rendszerkéséssel: a bal IR a régi vágásnál ~0,2 s volt (0,5 s − késés), most
    // a szünet − késés − 10 ms. 30 Hz-en 6 periódus 200 ms: ennek legalább háromszorosa kell. A jobb elemzése a régi.
    for (const bool verify : { false, true }) {
        FakeWorld w;
        w.usbLatencyMs = 300.0f;
        w.roomL.delayMs = 3.0f;
        w.roomR.delayMs = 4.0f;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.reflections = w.roomR.reflections = { { 4.0f, 0.4f } };
        SessionDeps deps = fakeDeps(w);
        deps.warmup = false;
        MeasurementSession s(std::move(deps));
        MeasureConfig cfg;
        cfg.durationSec = 0.5f;
        cfg.channel = "both";
        cfg.targetType = "flat";
        cfg.keepIr = true;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "F0b.1 két csatornás mérés keepIr-rel");
        std::string res = waitFor(w, s, "measurement_result", 15.0);
        int pid = lastId(res, "points");
        if (verify) {
            clearPosts(w);
            CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "F0b.1 két csatornás ellenőrző mérés keepIr-rel");
            res = waitFor(w, s, "measurement_result", 15.0);
            pid = lastId(res, "verify_points");
        }
        const char* tag = verify ? "ellenőrző" : "korrekció nélküli";
        MeasurementSession::StoredIr irL, irR;
        CHECK(pid > 0 && s.getIr(pid, "left", irL) && s.getIr(pid, "right", irR), "F0b.2 %s pont: mindkét IR megvan", tag);
        const double lenL = irL.ir.size() / 48000.0, lenR = irR.ir.size() / 48000.0;
        const double postL = (irL.ir.size() - irL.peak) / 48000.0;
        std::printf("   -> %s pont, 300 ms késés: bal IR %.3f s (a csúcs után %.3f s), jobb IR %.3f s\n", tag, lenL, postL, lenR);
        // Várt: a csúcs után 1,0 s szünet − 0,303 s késés − 0,010 s tartalék ≈ 0,687 s. Az álvilág lejátszása a
        // felvétel számlálójához képest néhány ms-mal később indulhat (terhelésnél több), ez csak rövidíthet.
        const double expPost = 1.0 - 0.303 - MeasurementSession::kSplitGuardSec;
        CHECK(postL > expPost - 0.06 && postL < expPost + 0.002,
              "F0b.3 a bal IR a csúcs után a szünet − késés − tartalék hosszú (%.3f s, várt ≈ %.3f s)", postL, expPost);
        CHECK(postL >= 3.0 * 6.0 / 30.0, "F0b.3 30 Hz-en 6 periódus (0,2 s) legalább háromszor elfér (%.3f s)", postL);
        CHECK(lenR > 1.1, "F0b.4 a jobb IR a régi, teljes utófutással (%.3f s)", lenR);
        CHECK(std::fabs(jsonNum(res, "lr_delay_ms") - 1.0) < 0.05, "F0b.4 a bal–jobb különbség változatlan (%.3f ms)",
              jsonNum(res, "lr_delay_ms"));
        // A bal IR-ben nincs a jobb sweepből semmi: a csúcs után 50 ms-tól a végéig minden minta a csúcs 1 %-a alatt
        float pk = 0.0f, tail = 0.0f;
        const size_t from = static_cast<size_t>(irL.peak) + 2400;
        for (size_t i = 0; i < irL.ir.size(); ++i) {
            pk = std::max(pk, std::fabs(irL.ir[i]));
            if (i >= from) tail = std::max(tail, std::fabs(irL.ir[i]));
        }
        CHECK(pk > 0.0f && tail < 0.01f * pk, "F0b.5 a bal IR vége tiszta (a jobb sweep nem került bele): %.2e / %.2e",
              tail, pk);
    }
}

/**
 * B1: a pontok közös többletfázisa (terv 4.2 szintetikus szoba és az átadó elvárásai).
 * Szintetikus szoba: két módus (minimálfázis), közös 2. rendű AP 60 Hz-en (Q 0,7), közös 4. rendű AP 2,5 kHz-en,
 * 95 Hz-es mesterséges völgy, pontonként eltérő kései visszaverődések (rögzített maggal) és egy csak egy ponton
 * lévő 3 kHz-es AP. Külön alesetek ellenőrzik a leave-one-out szűrést és a 0,9 / 0,95 koherencia-küszöböt.
 */
static void testB1ExcessCommon() {
    std::printf("[B1] Közös többletfázis (szintetikus szoba, völgymaszk, koherencia, leave-one-out)\n");
    constexpr uint32_t sr = 48000;
    constexpr size_t irLen = 24000;   // 500 ms
    constexpr size_t peakAt = 480;    // 10 ms

    auto inAnyBand = [](const std::vector<FreqBand>& bands, double f) {
        for (const auto& b : bands) {
            if (f >= b.loHz && f <= b.hiHz) return true;
        }
        return false;
    };
    auto nearestIdx = [](const std::vector<float>& freq, double target) {
        size_t best = 0;
        double bestErr = 1e9;
        for (size_t i = 0; i < freq.size(); ++i) {
            const double e = std::fabs(std::log(static_cast<double>(freq[i]) / target));
            if (e < bestErr) { bestErr = e; best = i; }
        }
        return best;
    };
    // Egyszerű rögzített magú LCG (determinisztikus visszaverődésekhez)
    uint32_t rng = 0xB1052026u;
    auto nextRand = [&rng]() -> double {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<double>(rng & 0xFFFFFFu) / static_cast<double>(0x1000000u);
    };
    auto addReflections = [&](std::vector<float>& ir, int count, double maxAmp) {
        for (int k = 0; k < count; ++k) {
            const double ms = 3.0 + nextRand() * 12.0;   // 3–15 ms
            const size_t idx = peakAt + static_cast<size_t>(std::llround(ms * 1e-3 * sr));
            const double sign = nextRand() < 0.5 ? -1.0 : 1.0;
            const double amp = sign * (0.04 + nextRand() * maxAmp);
            if (idx < ir.size()) ir[idx] += static_cast<float>(amp);
        }
    };

    // 1. Segédfüggvények: komplex FDW és log-rács → FFT interpoláció
    {
        std::vector<float> impulse(irLen, 0.0f);
        impulse[peakAt] = 1.0f;
        const ComplexFdwResult fdw = computeFdwComplex(impulse, static_cast<double>(peakAt), sr, kExcessDefaultCycles);
        CHECK(fdw.ok && fdw.freq.size() > 900 && fdw.H.size() == fdw.freq.size(),
              "B1.1 komplex FDW sűrű rácson (%zu pont)", fdw.freq.size());
        double maxPhErr = 0.0, maxMagErr = 0.0;
        const std::vector<float> fFloat(fdw.freq.begin(), fdw.freq.end());
        const double refMag = std::abs(fdw.H[nearestIdx(fFloat, 1000.0)]);
        for (size_t i = 0; i < fdw.freq.size(); ++i) {
            if (fdw.freq[i] < 40.0 || fdw.freq[i] > 15000.0) continue;
            maxPhErr = std::max(maxPhErr, std::fabs(std::arg(fdw.H[i]) * 180.0 / M_PI));
            maxMagErr = std::max(maxMagErr, std::fabs(20.0 * std::log10(std::abs(fdw.H[i]) / refMag)));
        }
        CHECK(maxPhErr < 0.5 && maxMagErr < 0.2,
              "B1.1 tiszta impulzus FDW: fázishiba %.3f°, amplitúdóhiba %.3f dB", maxPhErr, maxMagErr);
        std::vector<double> mags(fdw.freq.size());
        for (size_t i = 0; i < fdw.freq.size(); ++i) mags[i] = std::abs(fdw.H[i]);
        const auto X = interpLogMagToFftSpectrum(fdw.freq, mags, 65536, sr);
        CHECK(X.size() == 65536 && std::abs(X[1000]) > 0.0, "B1.1 log-rács → FFT interpoláció");
    }

    // 2. Kevesebb mint 3 pont → notEnoughPoints
    {
        std::vector<float> impulse(irLen, 0.0f);
        impulse[peakAt] = 1.0f;
        std::vector<ExcessPointInput> two = {
            { 1, impulse, static_cast<double>(peakAt), 0.5 },
            { 2, impulse, static_cast<double>(peakAt), 0.5 },
        };
        const ExcessCommonResult r2 = computeExcessCommon(two, sr);
        CHECK(!r2.ok && r2.notEnoughPoints, "B1.2 2 pontnál notEnoughPoints");
    }

    // 3. Fő szintetikus szoba (terv 4.2): N = 4 pont
    const Biquad ap60 = cookbookAllpass(60.0, 0.7, sr);
    // 2,5 kHz-en 4. rendű (két kaszkádolt 2. rendű) közös mindentáteresztő: Q = 1,5 (a 2–5 kHz-es átlaglevonás
    // után is ≥ 0,2 ms maradjon a csúcs; Q = 0,707-nél az analitikus 0,36 ms-ból csak ~0,16 ms maradna).
    const Biquad ap2500 = cookbookAllpass(2500.0, 1.5, sr);
    // 3 kHz-en csak az egyik ponton lévő keskeny AP (a 2,5 kHz-es sávnál r ≥ 0,95 maradjon, 3 kHz-en < 0,95).
    const Biquad ap3000 = cookbookAllpass(3000.0, 10.0, sr);
    const std::vector<Biquad> commonChain = {
        cookbookPeaking(55.0, 8.0, 4.0, sr),    // 1. minimálfázisú módus
        cookbookPeaking(130.0, 5.0, 3.5, sr),   // 2. minimálfázisú módus
        cookbookPeaking(95.0, -18.0, 4.0, sr),  // 95 Hz-es mesterséges völgy (6 ciklusos FDW-ben is ≥ 6 dB)
        ap60,                                   // közös 2. rendű mindentáteresztő 60 Hz-en, Q 0,7
        ap2500, ap2500,                         // közös 4. rendű mindentáteresztő 2,5 kHz-en
    };
    std::vector<ExcessPointInput> pts;
    for (int p = 0; p < 4; ++p) {
        std::vector<Biquad> chain = commonChain;
        if (p == 3) {   // csak az egyik ponton lévő 3 kHz-es mindentáteresztő
            chain.push_back(ap3000);
        }
        std::vector<float> ir = chainIr(chain, irLen, peakAt);
        // Alacsony amplitúdójú kései visszaverődések (a közös fázis magas koherenciájú maradjon)
        addReflections(ir, 5, 0.04);
        pts.push_back({ p + 1, std::move(ir), static_cast<double>(peakAt), 0.0 });
    }

    // 3a. Alapértelmezett felső határ (band_hi = 500 Hz)
    ExcessCommonParams pDef;
    const ExcessCommonResult rDef = computeExcessCommon(pts, sr, pDef);
    CHECK(rDef.ok && !rDef.notEnoughPoints && rDef.pointIds.size() == 4, "B1.3a alap elemzés sikeres (4 pont)");
    const size_t i60 = nearestIdx(rDef.freq, 60.0);
    const size_t i95 = nearestIdx(rDef.freq, 95.0);
    const double expGd60Ms = chainGd({ ap60 }, 60.0, sr) * 1000.0 / sr;
    const double gotGd60Ms = rDef.excessGdMs[i60];
    std::printf("   -> 60 Hz: excess_gd = %.2f ms (analitikus AP60 = %.2f ms), r = %.4f, spread = %.2f°\n",
                gotGd60Ms, expGd60Ms, rDef.coherence[i60], rDef.spreadDeg[i60]);
    std::printf("   -> 95 Hz: dipMask = %u\n", static_cast<unsigned>(rDef.dipMask[i95]));
    std::printf("   -> correctable (50..500 Hz):");
    for (const auto& b : rDef.correctable) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
    std::printf("\n");
    CHECK(gotGd60Ms > 0.0 && std::fabs(gotGd60Ms - expGd60Ms) < 3.5,
          "B1.3a 60 Hz közös többlet-csoportkésleltetés előjele és nagysága: %.2f ms (várt ≈ %.2f ms)",
          gotGd60Ms, expGd60Ms);
    CHECK(inAnyBand(rDef.correctable, 60.0), "B1.3a a 60 Hz körüli sáv javítható");
    CHECK(rDef.dipMask[i95] == 1 && !inAnyBand(rDef.correctable, 95.0),
          "B1.3a a 95 Hz-es mesterséges völgy kimaszkolva");
    CHECK(!inAnyBand(rDef.correctable, 2500.0), "B1.3a a 2,5 kHz-es sáv alap band_hi (500 Hz) mellett NEM javítható");
    CHECK(!inAnyBand(rDef.correctable, 3000.0), "B1.3a a 3 kHz-es (nem közös) sáv NEM javítható");
    // JSON kimenet ellenőrzése (kötelező kulcsok mind megvannak)
    const std::string js = excessCommonResultJson(rDef, 0, "left", "b1test", sr);
    CHECK(js.find("\"kind\":\"excess_common\"") != std::string::npos &&
              js.find("\"freq\":[") != std::string::npos &&
              js.find("\"excess_deg\":[") != std::string::npos &&
              js.find("\"excess_gd_ms\":[") != std::string::npos &&
              js.find("\"spread_deg\":[") != std::string::npos &&
              js.find("\"coherence\":[") != std::string::npos &&
              js.find("\"correctable\":[") != std::string::npos &&
              js.find("\"point_ids\":[1,2,3,4]") != std::string::npos &&
              js.find("\"loo_ok\":") != std::string::npos,
          "B1.3a JSON kimenet tartalmazza az összes előírt mezőt");

    // B1b: dip_bands, raw_correctable, loo_fail_ids, params (csak bővítés)
    {
        std::printf("   -> B1b dip_bands:");
        for (const auto& b : rDef.dipBands) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
        std::printf("\n");
        CHECK(inAnyBand(rDef.dipBands, 95.0), "B1b.1 a 95 Hz-es völgy benne van a dip_bands-ben");
        bool maskMatch = true;
        for (size_t j = 0; j < rDef.freq.size(); ++j) {
            // a freq float, a sávszélek double: relatív 1e-6 tűrés (a rácslépés ~0,7 %)
            const double f = rDef.freq[j];
            bool inBand = false;
            for (const auto& b : rDef.dipBands)
                if (f >= b.loHz * (1.0 - 1e-6) && f <= b.hiHz * (1.0 + 1e-6)) inBand = true;
            if (inBand != (rDef.dipMask[j] != 0)) { maskMatch = false; break; }
        }
        CHECK(maskMatch, "B1b.1 a dip_bands pontosan a völgymaszk szakaszai");
        bool superset = true;
        for (const auto& c : rDef.correctable) {
            bool found = false;
            for (const auto& r : rDef.rawCorrectable)
                if (c.loHz >= r.loHz - 1e-6 && c.hiHz <= r.hiHz + 1e-6) found = true;
            if (!found) superset = false;
        }
        CHECK(superset && rDef.rawCorrectable.size() >= rDef.correctable.size() && !rDef.rawCorrectable.empty(),
              "B1b.2 raw_correctable ⊇ correctable");
        CHECK(rDef.looFailIds.empty() == rDef.looOk, "B1b.3 loo_fail_ids üres ⇔ loo_ok (%zu, loo_ok=%d)",
              rDef.looFailIds.size(), rDef.looOk ? 1 : 0);
        CHECK(rDef.usedBandLoHz == 50.0 && rDef.usedBandHiHz == 500.0 && rDef.usedCycles == 6.0,
              "B1b.4 params: a használt sáv és ciklus (%.1f..%.1f Hz, %.1f)", rDef.usedBandLoHz, rDef.usedBandHiHz,
              rDef.usedCycles);
        CHECK(js.find("\"dip_bands\":[[") != std::string::npos &&
                  js.find("\"raw_correctable\":[[") != std::string::npos &&
                  js.find("\"loo_fail_ids\":[") != std::string::npos &&
                  js.find("\"params\":{\"band_lo\":50.00,\"band_hi\":500.00,\"cycles\":6.00,\"coh_lo\":0.9000,"
                          "\"coh_hi\":0.9500,\"coh_split_hz\":500.00,\"min_gd_ms\":0.2000,\"min_span_oct\":0.333333}")
                      != std::string::npos &&
                  js.find("\"loo_ok\":") < js.find("\"dip_bands\":"),
              "B1b.5 JSON: a négy új mező a régiek után");
        // A vágott értékek kerülnek a params-ba (band_lo 5 -> 20, band_hi 9000 -> 5000, cycles 0,5 -> 1)
        ExcessCommonParams pClamp;
        pClamp.bandLoHz = 5.0;
        pClamp.bandHiHz = 9000.0;
        pClamp.cycles = 0.5;
        const ExcessCommonResult rClamp = computeExcessCommon(pts, sr, pClamp);
        CHECK(rClamp.ok && rClamp.usedBandLoHz == kExcessMinBandLoHz && rClamp.usedBandHiHz == kExcessMaxBandHiHz &&
                  rClamp.usedCycles == kExcessMinCycles,
              "B1b.4 params a vágás utáni értékek (%.1f..%.1f Hz, %.2f ciklus)", rClamp.usedBandLoHz,
              rClamp.usedBandHiHz, rClamp.usedCycles);
    }

    // 3b. Magas felső határ (band_hi = 5000 Hz)
    ExcessCommonParams pHi;
    pHi.bandHiHz = 5000.0;
    const ExcessCommonResult rHi = computeExcessCommon(pts, sr, pHi);
    CHECK(rHi.ok, "B1.3b magas band_hi elemzés sikeres");
    const size_t i2500 = nearestIdx(rHi.freq, 2500.0);
    const size_t i3000 = nearestIdx(rHi.freq, 3000.0);
    std::printf("   -> 2,5 kHz: gd = %.3f ms, r = %.4f | 3 kHz: gd = %.3f ms, r = %.4f\n",
                rHi.excessGdMs[i2500], rHi.coherence[i2500], rHi.excessGdMs[i3000], rHi.coherence[i3000]);
    std::printf("   -> correctable (50..5000 Hz):");
    for (const auto& b : rHi.correctable) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
    std::printf("\n");
    CHECK(inAnyBand(rHi.correctable, 60.0), "B1.3b a 60 Hz körüli sáv továbbra is javítható");
    CHECK(rHi.dipMask[i95] == 1 && !inAnyBand(rHi.correctable, 95.0), "B1.3b a 95 Hz továbbra is kimaszkolva");
    CHECK(inAnyBand(rHi.correctable, 2500.0), "B1.3b a 2,5 kHz-es sáv magas band_hi mellett javítható");
    CHECK(!inAnyBand(rHi.correctable, 3000.0), "B1.3b a 3 kHz-es (nem közös) sáv magas band_hi mellett SEM javítható");

    // 3c. 20 Hz-es alsó határ (a gui5 kérése, 2026-12-21) és a rövid sweep védelme (3 s alatt legalább 30 Hz)
    {
        ExcessCommonParams p20;
        p20.bandLoHz = 20.0;
        const ExcessCommonResult r20 = computeExcessCommon(pts, sr, p20);
        std::printf("   -> B1.3c20 correctable (20..500 Hz):");
        for (const auto& b : r20.correctable) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
        std::printf("\n");
        CHECK(r20.ok && r20.usedBandLoHz == 20.0, "B1.3c20 a 20 Hz-es kérés: használt alsó határ %.1f Hz",
              r20.usedBandLoHz);
        CHECK(inAnyBand(r20.correctable, 40.0) && !inAnyBand(rDef.correctable, 40.0),
              "B1.3c20 a közös 60 Hz-es AP 40 Hz-es része csak 20 Hz-es határral javítható");
        CHECK(inAnyBand(r20.correctable, 60.0) && r20.dipMask[i95] == 1 && !inAnyBand(r20.correctable, 95.0),
              "B1.3c20 a 60 Hz javítható, a 95 Hz-es völgy továbbra is kimaszkolva");
        const std::string js20 = excessCommonResultJson(r20, 0, "left", "b1c20", sr);
        CHECK(js20.find("\"params\":{\"band_lo\":20.00,") != std::string::npos, "B1.3c20 JSON params.band_lo = 20");

        auto withSweep = [&](double s0, double sRest) {
            std::vector<ExcessPointInput> v = pts;
            for (size_t k = 0; k < v.size(); ++k) v[k].sweepSec = (k == 0) ? s0 : sRest;
            return v;
        };
        // Egy 2 s-os pont elég ahhoz, hogy a határ 30 Hz legyen, és ez a params-ban vissza is menjen
        const ExcessCommonResult rShort = computeExcessCommon(withSweep(2.0, 3.0), sr, p20);
        const std::string jsShort = excessCommonResultJson(rShort, 0, "left", "b1short", sr);
        CHECK(rShort.ok && rShort.usedBandLoHz == kExcessShortSweepBandLoHz &&
                  jsShort.find("\"params\":{\"band_lo\":30.00,") != std::string::npos,
              "B1.3d rövid (2 s) sweep: az alsó határ 30 Hz, és a params.band_lo is ezt mondja (%.1f)",
              rShort.usedBandLoHz);
        bool below30 = false;
        for (const auto& b : rShort.correctable) below30 = below30 || b.loHz < kExcessShortSweepBandLoHz - 1e-9;
        CHECK(!below30, "B1.3d rövid sweepnél nincs 30 Hz alatti javítható sáv");
        // 3 s-os (a gui5 kérése), 8 s-os (zengés mód) és ismeretlen (0) hossz: marad 20 Hz
        const ExcessCommonResult r3 = computeExcessCommon(withSweep(3.0, 8.0), sr, p20);
        const ExcessCommonResult rUnk = computeExcessCommon(withSweep(0.0, 0.0), sr, p20);
        const ExcessCommonResult r3f = computeExcessCommon(withSweep(static_cast<double>(2.999f), 3.0), sr, p20);
        CHECK(r3.usedBandLoHz == 20.0 && rUnk.usedBandLoHz == 20.0 && r3f.usedBandLoHz == 20.0,
              "B1.3d 3 s, 8 s, float-kerekített 3 s és ismeretlen hossz: marad 20 Hz (%.1f, %.1f, %.1f)",
              r3.usedBandLoHz, rUnk.usedBandLoHz, r3f.usedBandLoHz);
        // A rövid sweep csak emel: az 50 Hz-es kérés 50 marad
        const ExcessCommonResult r50 = computeExcessCommon(withSweep(2.0, 2.0), sr, pDef);
        CHECK(r50.usedBandLoHz == 50.0, "B1.3d rövid sweep 50 Hz-es kérésnél: marad 50 Hz (%.1f)", r50.usedBandLoHz);
    }

    // 4. Leave-one-out: olyan 1 pontos eltérés 250 Hz körül, amelynél a 4 pontos koherencia éppen 0,90 fölött marad,
    //    egy jó pont kihagyásával pedig 0,90 alá, de a kihagyott részhalmaz lazább (0,85-ös) küszöbe fölött marad.
    //    B1-ben ez kiesett (loo_ok: false, [1, 2, 3]); a B1c hiszterézise mellett a sáv megáll (a 4 pontos r ≥ 0,90
    //    legfeljebb ~60° eltérést enged, a 3 pontos r ≥ 0,85 ~68°-ot).
    {
        const Biquad ap250 = cookbookAllpass(250.0, 0.7, sr);
        const Biquad ap250Shift = cookbookAllpass(380.0, 0.7, sr);   // ~58–62° eltérés: 4 ponton r ≥ 0,90, 3 ponton < 0,90
        std::vector<ExcessPointInput> looPts;
        for (int p = 0; p < 4; ++p) {
            std::vector<Biquad> chain = { ap60, (p == 3) ? ap250Shift : ap250 };
            looPts.push_back({ p + 1, chainIr(chain, irLen, peakAt), static_cast<double>(peakAt), 0.0 });
        }
        ExcessCommonParams lp;
        lp.bandLoHz = 120.0;
        lp.bandHiHz = 500.0;
        const ExcessCommonResult lr = computeExcessCommon(looPts, sr, lp);
        const size_t i250 = nearestIdx(lr.freq, 250.0);
        std::printf("   -> LOO aleset (120..500 Hz, 250 Hz r=%.4f): raw=%zu, loo=%zu, loo_ok=%d\n",
                    lr.coherence[i250], lr.rawCorrectable.size(), lr.correctable.size(), lr.looOk ? 1 : 0);
        for (const auto& b : lr.rawCorrectable) std::printf("      raw: [%.1f, %.1f]\n", b.loHz, b.hiHz);
        for (const auto& b : lr.correctable) std::printf("      loo: [%.1f, %.1f]\n", b.loHz, b.hiHz);
        CHECK(lr.ok && inAnyBand(lr.rawCorrectable, 220.0) && inAnyBand(lr.correctable, 220.0) && lr.looOk &&
                  lr.looFailIds.empty(),
              "B1.4 (B1c) a 4 pontból 3-mal egyező, tűrésen belüli rész megáll (220 Hz raw-ban és loo-ban is; loo_ok=%d)",
              lr.looOk ? 1 : 0);
        CHECK(lr.looFailIds.empty() == lr.looOk, "B1b.3 loo_fail_ids üres ⇔ loo_ok (LOO aleset)");
        const std::string ljs = excessCommonResultJson(lr, 0, "left", "b1b", sr);
        CHECK(ljs.find("\"loo_fail_ids\":[]") != std::string::npos &&
                  ljs.find("\"params\":{\"band_lo\":120.00,\"band_hi\":500.00,") != std::string::npos,
              "B1b.6 JSON loo_fail_ids és params a LOO alesetben");
    }

    // 4b. B1c: a B3 álszobája (terv-s10 1.2) és egy csak egy ponton létező sáv
    {
        // A B3 élő próbájának jelútja: közös 100 Hz-es AP (Q 0,7), utána pontonként eltérő AP (Q 2,0).
        const Biquad c100 = cookbookAllpass(100.0, 0.7, sr);
        const double perPt[5] = { 250.0, 330.0, 420.0, 560.0, 700.0 };
        for (const int n : { 3, 5 }) {
            std::vector<ExcessPointInput> b3;
            for (int p = 0; p < n; ++p) {
                const std::vector<Biquad> chain = { c100, cookbookAllpass(perPt[p], 2.0, sr) };
                b3.push_back({ p + 1, chainIr(chain, irLen, peakAt), static_cast<double>(peakAt), 0.0 });
            }
            const ExcessCommonResult r = computeExcessCommon(b3, sr);
            std::printf("   -> B1c B3 álszoba, %d pont: loo_ok=%d, fail=%zu, raw:", n, r.looOk ? 1 : 0,
                        r.looFailIds.size());
            for (const auto& b : r.rawCorrectable) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
            std::printf(" corr:");
            for (const auto& b : r.correctable) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
            std::printf("\n");
            // A B1-kód itt 3 pontnál 200,1 → 190,3 Hz-et és [2]-t, 5 pontnál 195,8 → 188,9 Hz-et és [2, 3, 4]-et adott
            // (ugyanaz, mint a B3 élő próbája).
            const bool oneBand = r.correctable.size() == 1 && r.rawCorrectable.size() == 1;
            CHECK(r.ok && r.looOk && r.looFailIds.empty() && oneBand,
                  "B1c.1 B3 álszoba %d ponttal: a kihagyásos próba megáll (loo_ok=%d)", n, r.looOk ? 1 : 0);
            // A felső szél a 0,2 ms-os zajküszöbön lankásan metsz, ezért a kihagyáskor néhány rácspontot mozdulhat;
            // a tűrés (≤ 1/6 okt.) miatt a próba így is megáll.
            CHECK(oneBand && r.correctable[0].loHz < 55.0 && r.correctable[0].hiHz > 180.0 &&
                      r.correctable[0].hiHz < 230.0 &&
                      std::log2(r.rawCorrectable[0].hiHz / r.correctable[0].hiHz) <= kExcessLooMaxEdgeOct,
                  "B1c.2 B3 álszoba %d ponttal: a javítható sáv kb. 50–200 Hz, a felső széle legfeljebb 1/6 oktávot "
                  "szűkül", n);
        }
        // 5 kHz-es felső határral: a kihagyásos próba csak szűkíthet, új sávot nem hoz be.
        // Megjegyzés: a 2–5 kHz-es késéslevonás álsávjai (kb. 620–925 Hz és 3,6–5 kHz, B1-jelentés 3.2)
        // a B1c előtti kódban is a javíthatók között voltak (régi kód, ugyanez a bemenet: azonos sávok);
        // ezt nem a B1c okozza, és nem is a B1c javítja.
        {
            ExcessCommonParams pHi5;
            pHi5.bandHiHz = 5000.0;
            const ExcessCommonResult rh = computeExcessCommon(pts, sr, pHi5);
            bool subset = true;
            for (const auto& c : rh.correctable) {
                bool in = false;
                for (const auto& w : rh.rawCorrectable)
                    if (c.loHz >= w.loHz - 1e-6 && c.hiHz <= w.hiHz + 1e-6) in = true;
                subset = subset && in;
            }
            CHECK(rh.ok && subset && inAnyBand(rh.correctable, 2500.0),
                  "B1c.5 5 kHz-ig: minden javítható sáv a nyers sávokon belül van, a 2,5 kHz-es valódi sáv javítható");
        }

        // Csak az 1. ponton van széles, kis fázisú többletkésés (600 Hz-es AP alsó része, Q 0,5); a 2. és 3. pont tiszta.
        // A teljes halmaz átlaga ≥ 0,2 ms és r ≥ 0,90, de az 1. pont nélkül nem marad semmi: nem áll meg.
        std::vector<ExcessPointInput> one;
        for (int p = 0; p < 3; ++p) {
            std::vector<Biquad> chain;
            if (p == 0) chain.push_back(cookbookAllpass(600.0, 0.5, sr));
            one.push_back({ p + 1, chainIr(chain, irLen, peakAt), static_cast<double>(peakAt), 0.0 });
        }
        const ExcessCommonResult ro = computeExcessCommon(one, sr);
        std::printf("   -> B1c egy ponton létező sáv: loo_ok=%d, fail:", ro.looOk ? 1 : 0);
        for (int id : ro.looFailIds) std::printf(" %d", id);
        std::printf(", raw:");
        for (const auto& b : ro.rawCorrectable) std::printf(" [%.1f, %.1f]", b.loHz, b.hiHz);
        std::printf(", corr: %zu\n", ro.correctable.size());
        CHECK(ro.ok && !ro.rawCorrectable.empty() && ro.correctable.empty() && !ro.looOk &&
                  ro.looFailIds == std::vector<int>({ 1 }),
              "B1c.3 a csak az 1. ponton létező sáv nem áll meg: loo_ok=0, loo_fail_ids = [1], nincs javítható sáv");
        const std::string ojs = excessCommonResultJson(ro, 0, "left", "b1c", sr);
        CHECK(ojs.find("\"loo_ok\":false") != std::string::npos && ojs.find("\"loo_fail_ids\":[1]") != std::string::npos,
              "B1c.3 JSON: loo_ok false, loo_fail_ids [1]");

        // A tűrés közvetlenül (a valódi bandsStable): ≥ 80% megmarad, a szél ≤ 1/6 oktáv
        using excess_detail::bandsStable;
        const std::vector<FreqBand> raw = { { 50.0, 200.0 } };
        CHECK(bandsStable(raw, { { 50.0, 190.3 } }), "B1c.4 a B3 3 pontos szélmozgása (0,07 okt.) tűrésen belül");
        CHECK(!bandsStable(raw, { { 50.0, 170.0 } }), "B1c.4 0,23 oktávos felső szélmozgás: nem stabil");
        CHECK(!bandsStable(raw, { { 60.0, 200.0 } }), "B1c.4 0,26 oktávos alsó szélmozgás: nem stabil");
        CHECK(!bandsStable(raw, { { 50.0, 85.0 }, { 115.0, 200.0 } }),
              "B1c.4 a sáv közepéből 0,44 oktáv hiányzik (a 2 okt. 78%%-a marad): nem stabil");
        CHECK(bandsStable(raw, { { 50.0, 95.0 }, { 105.0, 200.0 } }),
              "B1c.4 a sáv közepéből 0,14 oktáv hiányzik (93%% marad): stabil");
        CHECK(!bandsStable(raw, {}), "B1c.4 a sáv teljesen eltűnik: nem stabil");
        CHECK(bandsStable({}, {}), "B1c.4 üres nyers sávlista: stabil");
    }

    // 5. Koherencia-küszöb éles teszt (3. mutáns ellen: 0,7 helyett 0,9 kötelező)
    {
        const Biquad apA = cookbookAllpass(220.0, 0.7, sr);
        const Biquad apB = cookbookAllpass(340.0, 0.7, sr);   // 2–2 pont közt r ≈ 0,80–0,85 (0,7 < r < 0,9)
        std::vector<ExcessPointInput> cohPts;
        for (int p = 0; p < 4; ++p) {
            std::vector<Biquad> chain = { (p < 2) ? apA : apB };
            cohPts.push_back({ p + 1, chainIr(chain, irLen, peakAt), static_cast<double>(peakAt), 0.0 });
        }
        ExcessCommonParams cp;
        cp.bandLoHz = 120.0;
        cp.bandHiHz = 500.0;
        const ExcessCommonResult cr = computeExcessCommon(cohPts, sr, cp);
        const size_t i250 = nearestIdx(cr.freq, 250.0);
        std::printf("   -> Koherencia aleset (250 Hz): r=%.4f, gd=%.2f ms, correctable=%zu\n",
                    cr.coherence[i250], cr.excessGdMs[i250], cr.correctable.size());
        CHECK(cr.ok && cr.coherence[i250] > 0.72 && cr.coherence[i250] < 0.89 &&
                  !inAnyBand(cr.correctable, 250.0),
              "B1.5 r=%.3f (0,7 és 0,9 között) 250 Hz-en nem kerül be a javítható sávba (sávok: %zu)",
              cr.coherence[i250], cr.correctable.size());
    }

    // 6. MeasurementSession::getPointIrs: csak korrekció nélküli pontok és filterIds szűrés
    {
        FakeWorld w;
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.channel = "left";
        cfg.durationSec = 0.5;
        cfg.keepIr = true;
        std::string err;
        for (int i = 0; i < 3; ++i) {
            CHECK(s.startMeasurement(cfg, "mic1", err, i > 0, false), "B1.6 korrekció nélküli pont %d", i + 1);
            waitFor(w, s, "measurement_result", 15.0);
            while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "B1.6 ellenőrző pont IR-rel");
        waitFor(w, s, "measurement_result", 15.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const auto all = s.getPointIrs("left");
        CHECK(all.size() == 3, "B1.6 getPointIrs csak a 3 korrekció nélküli pontot adja (%zu)", all.size());
        const auto two = s.getPointIrs("left", { all[0].pointId, all[2].pointId });
        CHECK(two.size() == 2 && two[0].pointId == all[0].pointId && two[1].pointId == all[2].pointId,
              "B1.6 getPointIrs filterIds szűrés működik (%zu)", two.size());
    }
}

// ---- K2, 2. lépés: telefonos felvevő (AEMR, hub, igazítás, útvonal-próba, munkamenet ál-telefonnal) ----
namespace k2remote {

namespace fsx = std::filesystem;

/** Saját ideiglenes mappa (létrehozva). */
static fsx::path mkTemp(const char* tag) {
    fsx::path p = k2cal::tempDir(tag);
    fsx::create_directories(p);
    return p;
}

using JV = ee_analyzer::json::Value;
using Hub = RemoteMicHub;

static JV pj(const std::string& s) {
    JV v;
    ee_analyzer::json::parse(s, v);
    return v;
}

static std::string announceJson(bool armed, const std::string& key = "phone:abc:usb:umik-1", bool platformOk = true,
                                bool unprocessed = true, const std::string& rates = "[48000]",
                                const std::string& kind = "usb") {
    return std::string("{\"type\":\"remote_mic_announce\",\"armed\":") + (armed ? "true" : "false") +
           ",\"sdk\":34,\"unprocessed_prop\":" + (unprocessed ? "true" : "false") + ",\"mics\":[{\"mic_key\":\"" + key +
           "\",\"name_hu\":\"USB-mikrofon\",\"name_en\":\"USB microphone\",\"kind\":\"" +
           kind + "\",\"location\":\"\",\"native_rates\":" + rates + ",\"platform_ok\":" + (platformOk ? "true" : "false") +
           ",\"platform_reason\":\"" + (platformOk ? "" : "P4: AGC") + "\"}]}";
}

/** A felvétel AEMR keretekben (64 KiB-os darabok, az utolsó EOF a teljes mintaszámmal), ahogy a telefon küldi. */
static std::vector<std::string> aemrFrames(const std::string& sid, uint32_t sr, const std::vector<float>& x, bool i16 = false) {
    std::vector<std::string> out;
    const size_t bps = i16 ? 2 : 4, per = remote_mic::kMaxFrameData / bps;
    size_t off = 0;
    do {
        const size_t n = std::min(per, x.size() - off);
        remote_mic::AemrFrame f;
        f.ver = 1;
        f.fmt = i16 ? remote_mic::kFmtI16 : remote_mic::kFmtF32;
        f.sr = sr;
        f.sessionId = sid;
        f.offset = off;
        const bool last = off + n >= x.size();
        f.flags = last ? remote_mic::kFlagEof : 0;
        f.total = last ? x.size() : 0;
        f.data.resize(n * bps);
        for (size_t i = 0; i < n; ++i) {
            if (i16) {
                const int16_t s = static_cast<int16_t>(std::lrint(std::clamp(x[off + i], -1.0f, 1.0f) * 32767.0f));
                std::memcpy(&f.data[2 * i], &s, 2);
            } else {
                std::memcpy(&f.data[4 * i], &x[off + i], 4);
            }
        }
        out.push_back(remote_mic::encodeAemr(f));
        off += n;
    } while (off < x.size());
    return out;
}

/** Munkamenet nyitása a hubon egy szálban (prepare → ready); a munkamenet azonosítója. */
static std::string openSession(Hub& h, uint64_t serial, double maxSec = 5.0, uint32_t rate = 48000) {
    std::string err;
    CHECK(h.beginSession("phone:abc:usb:umik-1", maxSec, "measure", err), "munkamenet indul (%s)", err.c_str());
    std::string sid;
    for (const auto& m : h.takeOutbound()) {
        const JV v = pj(m.second);
        if (v.get("type") && v.get("type")->str == "remote_mic_prepare") sid = v.get("session_id")->str;
    }
    CHECK(sid.size() == 32, "a prepare 32 hexás munkamenet-azonosítót visz (%s)", sid.c_str());
    h.onReady(serial, pj("{\"session_id\":\"" + sid + "\",\"ok\":true,\"actual_rate\":" + std::to_string(rate) + "}"));
    uint32_t r = 0;
    CHECK(h.waitReady(100, r, err) && r == rate, "ready megérkezett (%s)", err.c_str());
    return sid;
}

static bool outHas(const std::vector<std::pair<uint64_t, std::string>>& o, uint64_t serial, const std::string& needle) {
    for (const auto& m : o) if (m.first == serial && m.second.find(needle) != std::string::npos) return true;
    return false;
}

/** AEMR-kodek és a hub szabályai (terv 7.5): bejelentés, élesítés, munkamenet, méret- és időkorlátok. */
static void codecAndHub() {
    std::printf("[K2/2a] AEMR-kodek és a telefonos hub (jogosultság, munkamenet, korlátok)\n");
    using namespace remote_mic;
    AemrFrame f;
    f.ver = 1; f.fmt = kFmtF32; f.sr = 48000; f.sessionId = "abc"; f.offset = 5; f.total = 0;
    f.data = std::string(8, '\0');
    std::string b = encodeAemr(f), e;
    AemrFrame g;
    CHECK(b.size() == kHeaderBytes + 3 + 8 && parseAemr(b, g, e) && g.sessionId == "abc" && g.offset == 5 && g.data.size() == 8,
          "AEMR oda-vissza (36 bájtos fejléc)");
    CHECK(!parseAemr(b.substr(0, 20), g, e) && e == "short", "rövid keret: short");
    std::string bad = b; bad[0] = 'X';
    CHECK(!parseAemr(bad, g, e) && e == "magic", "rossz azonosító: magic");
    bad = b; bad[4] = 2;
    CHECK(!parseAemr(bad, g, e) && e == "version", "ismeretlen verzió");
    CHECK(!parseAemr(b + "x", g, e) && e == "length", "a fejléc szerinti hossz nem egyezik");
    AemrFrame big = f; big.data = std::string(kMaxFrameData + 4, '\0');
    CHECK(!parseAemr(encodeAemr(big), g, e) && e == "too_large", "64 KiB fölötti keret: too_large");
    AemrFrame mis = f; mis.data = std::string(6, '\0');
    CHECK(!parseAemr(encodeAemr(mis), g, e) && e == "misaligned", "nem egész minta: misaligned");
    AemrFrame fmt = f; fmt.fmt = 3;
    CHECK(!parseAemr(encodeAemr(fmt), g, e) && e == "format", "ismeretlen mintaformátum");
    AemrFrame noid = f; noid.sessionId = "";
    CHECK(!parseAemr(encodeAemr(noid), g, e) && e == "too_large", "üres munkamenet-azonosító elutasítva");
    AemrFrame why = f; why.flags = kFlagPlatformFail; why.data = std::string(kMaxReasonBytes + 1, 'a');
    CHECK(!parseAemr(encodeAemr(why), g, e) && e == "too_large", "túl hosszú platformok elutasítva");

    // Bejelentés: csak érvényes, teljes lista
    auto hub = std::make_shared<Hub>();
    CHECK(hub->announce(7, "dev", pj(announceJson(true))).empty(), "érvényes bejelentés elfogadva");
    CHECK(hub->announce(8, "d2", pj(announceJson(true, "pc:abc"))) == "invalid", "nem phone: kulcs elutasítva");
    CHECK(hub->announce(8, "d2", pj(announceJson(true, "phone:x", true, true, "[48000]", "speaker"))) == "invalid",
          "ismeretlen kind elutasítva");
    CHECK(hub->announce(8, "d2", pj(announceJson(true, "phone:x", true, true, "[5000]"))) == "invalid", "8 kHz alatti ráta elutasítva");
    CHECK(hub->announce(8, "d2", pj(announceJson(true, "phone:x\x01"))) == "invalid", "vezérlőkarakter a kulcsban elutasítva");
    CHECK(hub->announce(8, "d2", pj("{\"mics\":[]}")) == "invalid", "armed nélkül elutasítva");
    {
        std::string many = "{\"armed\":true,\"mics\":[";
        for (int i = 0; i < 17; ++i)
            many += std::string(i ? "," : "") + "{\"mic_key\":\"phone:a:" + std::to_string(i) +
                    "\",\"name_hu\":\"m\",\"kind\":\"usb\",\"platform_ok\":true}";
        many += "]}";
        CHECK(hub->announce(8, "d2", pj(many)) == "invalid", "16 fölötti mikrofonszám elutasítva");
    }
    CHECK(hub->find("phone:abc:usb:umik-1").found && hub->find("phone:abc:usb:umik-1").serial == 7,
          "az elutasított bejelentések nem rontották el az érvényeset");
    {   // Öröklés nincs (2026-12-20): a régi product_key mező – bármilyen formában – csendben figyelmen kívül marad, és két
        // telefon azonos nevű USB-mikrofonja nem osztozik a kalibrációs kötésen (a cal_id csak a saját mic_key-ből jön)
        Hub h;
        std::string two = announceJson(true);
        two.insert(two.find("\"name_hu\""), "\"product_key\":\"nem-termekkulcs\",");
        CHECK(h.announce(7, "dev", pj(two)).empty(), "product_key előtag nélkül: figyelmen kívül marad, nem invalid");
        std::string other = announceJson(true, "phone:d2:usb:umik-1");
        other.insert(other.find("\"name_hu\""), "\"product_key\":42,");
        CHECK(h.announce(8, "d2", pj(other)).empty(), "product_key nem szöveg: figyelmen kívül marad, nem invalid");
        for (const std::string& v : { std::string("\"product:\""), "\"" + std::string(300, 'x') + "\"", std::string("null"),
                                      std::string("{\"a\":1}") }) {
            Hub hv;
            std::string a = announceJson(true);
            a.insert(a.find("\"name_hu\""), "\"product_key\":" + v + ",");
            CHECK(hv.announce(7, "dev", pj(a)).empty() && hv.find("phone:abc:usb:umik-1").found,
                  "product_key = %.12s…: a bejelentés elfogadva, a mikrofon a listában", v.c_str());
        }
        const std::string js = h.inputsJson([](const std::string& micKey) {
            return micKey == "phone:abc:usb:umik-1" ? std::string("calA") : std::string();
        });
        const size_t a = js.find("\"id\":\"remote:phone:abc:usb:umik-1\""), b = js.find("\"id\":\"remote:phone:d2:usb:umik-1\"");
        CHECK(a != std::string::npos && b != std::string::npos, "mindkét telefon mikrofonja a listában: %s", js.c_str());
        const std::string elemA = js.substr(a, js.find('}', a) - a), elemB = js.substr(b, js.find('}', b) - b);
        CHECK(elemA.find("\"cal_id\":\"calA\"") != std::string::npos && elemB.find("\"cal_id\"") == std::string::npos,
              "azonos terméknevű USB-mikrofon a másik telefonon: nincs cal_id (nincs öröklés)");
    }

    std::string err;
    // Nem élesített telefon
    auto h2 = std::make_shared<Hub>();
    h2->announce(7, "dev", pj(announceJson(false)));
    CHECK(!h2->beginSession("phone:abc:usb:umik-1", 5.0, "measure", err) && err == "not_armed", "nem élesített telefon: not_armed");
    h2->announce(7, "dev", pj(announceJson(true, "phone:abc:usb:umik-1", false)));
    CHECK(!h2->beginSession("phone:abc:usb:umik-1", 5.0, "measure", err) && err == "platform", "platform_ok:false: platform");
    CHECK(!h2->beginSession("phone:nincs", 5.0, "measure", err) && err == "no_device", "ismeretlen mikrofon: no_device");
    h2->announce(7, "dev", pj(announceJson(true)));
    CHECK(!h2->beginSession("phone:abc:usb:umik-1", 200.0, "measure", err) && err == "too_large", "túl hosszú felvétel: too_large");

    // Ready-időtúllépés: a telefon nem válaszol → timeout, és a telefon remote_mic_done-t kap
    CHECK(h2->beginSession("phone:abc:usb:umik-1", 5.0, "measure", err), "munkamenet indul");
    CHECK(!h2->beginSession("phone:abc:usb:umik-1", 5.0, "measure", err) && err == "busy", "egyszerre egy munkamenet: busy");
    uint32_t r = 0;
    CHECK(!h2->waitReady(100, r, err) && err == "timeout", "ready nélkül: timeout");
    auto o = h2->takeOutbound();
    CHECK(outHas(o, 7, "remote_mic_prepare") && outHas(o, 7, "\"error\":\"timeout\"") && !h2->sessionActive(),
          "timeout után a telefon remote_mic_done-t kap, a munkamenet lezárul");

    // Idegen kliens és rossz munkamenet: válasz a küldőnek, a futó munkamenet érintetlen
    std::string sid = openSession(*h2, 7);
    CHECK(h2->onReady(9, pj("{\"session_id\":\"" + sid + "\",\"ok\":true,\"actual_rate\":48000}")).find("invalid_session") != std::string::npos,
          "idegen kliens ready-je: invalid_session");
    const std::vector<float> tone(1000, 0.25f);
    CHECK(h2->onBinary(9, aemrFrames(sid, 48000, tone)[0]).find("invalid_session") != std::string::npos,
          "idegen kliens AEMR-je: invalid_session");
    CHECK(h2->onBinary(7, aemrFrames("ffffffffffffffffffffffffffffffff", 48000, tone)[0]).find("invalid_session") != std::string::npos,
          "rossz munkamenet-azonosító: invalid_session");
    CHECK(h2->recording(), "a futó munkamenet érintetlen");
    // Rendes feltöltés, int16-tal
    h2->requestStop(false);
    for (const auto& fr : aemrFrames(sid, 48000, tone, true)) h2->onBinary(7, fr);
    std::vector<float> got;
    CHECK(h2->waitEof(500, got, r, err) && got.size() == 1000 && std::fabs(got[10] - 0.25f) < 1e-3f && r == 48000,
          "EOF: a felvétel megérkezett (%zu minta, %s)", got.size(), err.c_str());
    h2->endSession(true, 12.345, "");
    o = h2->takeOutbound();
    CHECK(outHas(o, 7, "remote_mic_stop") && outHas(o, 7, "\"discard\":false") && outHas(o, 7, "\"ok\":true,\"drift_ppm\":12.35") &&
              !h2->sessionActive(),
          "stop (discard:false), majd done ok + drift_ppm; a munkamenet lezárult");
    CHECK(h2->onBinary(7, aemrFrames(sid, 48000, tone)[0]).find("invalid_session") != std::string::npos,
          "lezárt munkamenetre érkező keret: invalid_session");

    // Hézag a mintákban (offset), overrun, platformhiba (0x04), túl nagy felvétel, eltűnt telefon, EOF-időtúllépés
    auto expectFail = [&](const char* what, const std::function<void(const std::string&)>& feed, const char* code) {
        const std::string s = openSession(*h2, 7, 1.0);
        feed(s);
        std::vector<float> x;
        uint32_t rr = 0;
        std::string e2;
        CHECK(!h2->waitEof(100, x, rr, e2) && e2 == code && x.empty(), "%s: %s (kapott: %s)", what, code, e2.c_str());
        h2->endSession(false, NAN, e2);
        CHECK(outHas(h2->takeOutbound(), 7, std::string("\"error\":\"") + code + "\""), "%s: done hibakóddal", what);
    };
    expectFail("hézag", [&](const std::string& s) {
        auto fr = aemrFrames(s, 48000, std::vector<float>(40000, 0.1f));
        h2->onBinary(7, fr[1]);
    }, "invalid");
    expectFail("overrun", [&](const std::string& s) {
        AemrFrame q; q.ver = 1; q.fmt = kFmtF32; q.sr = 48000; q.sessionId = s; q.flags = kFlagOverrun; q.data = std::string(8, '\0');
        h2->onBinary(7, encodeAemr(q));
    }, "overrun");
    expectFail("platformhiba", [&](const std::string& s) {
        AemrFrame q; q.ver = 1; q.fmt = kFmtF32; q.sr = 48000; q.sessionId = s; q.flags = kFlagPlatformFail; q.data = "P4: AGC";
        h2->onBinary(7, encodeAemr(q));
    }, "platform");
    CHECK(h2->platformReason() == "P4: AGC", "a 0x04 keret oka megmarad (%s)", h2->platformReason().c_str());
    expectFail("túl nagy felvétel", [&](const std::string& s) {
        for (const auto& fr : aemrFrames(s, 48000, std::vector<float>(48000 * 4, 0.1f))) h2->onBinary(7, fr);
    }, "too_large");
    expectFail("más ráta a keretben", [&](const std::string& s) {
        h2->onBinary(7, aemrFrames(s, 44100, std::vector<float>(100, 0.1f))[0]);
    }, "invalid");
    expectFail("eltűnt telefon", [&](const std::string&) { h2->dropClient(7); }, "gone");
    CHECK(!h2->find("phone:abc:usb:umik-1").found, "a lecsatlakozott telefon mikrofonja kikerült");
    h2->announce(7, "dev", pj(announceJson(true)));
    expectFail("EOF-időtúllépés", [&](const std::string&) {}, "timeout");

    // Útvonal-tár: 7 napig érvényes, tartós, sérült fájlnál üres
    const fsx::path dir = mkTemp("k2r");
    const std::string store = (dir / "remote-mic-path.json").string();
    {
        Hub h;
        h.setStorageFile(store);
        CHECK(h.pathOf("phone:abc:usb:umik-1").path == "untested", "próba nélkül: untested");
        h.setPathResult("phone:abc:usb:umik-1", RemotePathRecord{ "verified_behavior", "verified_behavior", 0, 48000 });
        CHECK(Hub::pathVerified(h.pathOf("phone:abc:usb:umik-1")), "az igazolt út érvényes");
        h.setClockOffsetForTest(8LL * 24 * 3600);
        CHECK(h.pathOf("phone:abc:usb:umik-1").path == "untested", "7 nap után újra untested");
    }
    {
        Hub h;
        h.setStorageFile(store);
        CHECK(h.pathOf("phone:abc:usb:umik-1").path == "verified_behavior", "az eredmény újraindítás után is megvan");
        h.announce(7, "dev", pj(announceJson(true)));
        const std::string js = h.inputsJson([](const std::string& micKey) {
            return micKey == "phone:abc:usb:umik-1" ? std::string("cal1") : std::string();
        });
        CHECK(js.find("\"id\":\"remote:phone:abc:usb:umik-1\"") != std::string::npos && js.find("\"remote\":true") != std::string::npos &&
                  js.find("\"path\":\"verified_behavior\"") != std::string::npos && js.find("\"rate\":48000") != std::string::npos &&
                  js.find("\"recommended\":true") != std::string::npos && js.find("\"cal_id\":\"cal1\"") != std::string::npos &&
                  js.find("\"kind\":\"usb\"") != std::string::npos && js.find("\"path_date\":") != std::string::npos,
              "audio_devices telefonos elem a 7.3 mezőivel: %s", js.c_str());
        CHECK(h.inputsJson(nullptr).find("\"recommended\":false") != std::string::npos, "kalibráció nélkül nem „ajánlott”");
    }
    {
        std::ofstream(store, std::ios::binary | std::ios::trunc) << "{sérült";
        Hub h;
        h.setStorageFile(store);
        CHECK(h.pathOf("phone:abc:usb:umik-1").path == "untested", "sérült tárfájl: untested");
    }
    CHECK(chooseRate({}) == 48000 && chooseRate({ 44100, 96000 }) == 44100 && chooseRate({ 96000, 192000 }) == 96000 &&
              chooseRate({ 8000, 16000 }) == 0,
          "ráta-választás (48 kHz, 44,1 kHz, a legkisebb ≥ 44,1 kHz)");
    fsx::remove_all(dir);
}

/** A telefon felvétele a 48 kHz-es "világból": prepend s előtte, majd átmintavételezés pr·(1 + ε)-ra. */
static std::vector<float> phoneRecord(const std::vector<float>& world48, uint32_t pr, double ppm, double prependSec = 0.7,
                                      float noise = 1e-4f) {
    std::vector<float> w(static_cast<size_t>(prependSec * 48000), 0.0f);
    w.insert(w.end(), world48.begin(), world48.end());
    uint32_t s = 99;
    for (auto& v : w) { s = s * 1664525u + 1013904223u; v += (static_cast<float>(s >> 8) / 8388608.0f - 1.0f) * noise; }
    std::vector<float> out;
    CHECK(remote_align::resampleOnce(w, 48000.0, pr * (1.0 + ppm * 1e-6), out), "a telefon szimulációja");
    return out;
}

/** A próbajel a szobán át (3 ms késés), mono összegként. */
static std::vector<float> worldOf(const std::vector<float>& stereo) {
    const size_t n = stereo.size() / 2, d = 144;
    std::vector<float> w(n + d, 0.0f);
    for (size_t i = 0; i < n; ++i) w[i + d] = 0.8f * (stereo[2 * i] + stereo[2 * i + 1]);
    return w;
}

/** Igazítás: óraeltérés (előjellel), átmintavételezés, a pilotok a fájlbeli helyükre kerülnek. */
static void alignOffline() {
    std::printf("[K2/2b] Óraeltérés és időigazítás a pilotokkal (+50 / +100 / −100 ppm, 48 és 44,1 kHz)\n");
    const auto plan = MeasurementSession::buildPathTest(-20.0f, "left", true);
    const std::vector<float> world = worldOf(plan.stereo);
    const std::vector<float> inv48 = generateInverseFilter(remote_align::kPilotF1, remote_align::kPilotF2, remote_align::kPilotSec, 48000, plan.amp);
    struct C { uint32_t pr; double ppm; };
    for (const C c : { C{ 48000, 50.0 }, C{ 48000, 100.0 }, C{ 44100, 100.0 }, C{ 48000, -100.0 } }) {
        const auto rec = phoneRecord(world, c.pr, c.ppm);
        const auto al = remote_align::alignRecording(rec, c.pr, plan.p1, plan.p2, plan.amp);
        CHECK(al.ok, "igazítás (%u Hz, %+.0f ppm): %s", c.pr, c.ppm, al.error.c_str());
        std::printf("   -> %u Hz, %+.0f ppm: becsült %+.2f ppm\n", c.pr, c.ppm, al.driftPpm);
        CHECK(std::fabs(al.driftPpm - c.ppm) < 1.0, "a becsült óraeltérés előjelre és értékre helyes (%.3f vs %.1f)", al.driftPpm, c.ppm);
        // A két pilot a fájlbeli helyén (a hang terjedése a pilothoz mérve kiesik)
        const auto h1 = remote_align::findPilot(al.rec48, plan.p1 - 2400, plan.p1 + 2400 + 9600, inv48);
        const auto h2 = remote_align::findPilot(al.rec48, plan.p2 - 2400, plan.p2 + 2400 + 9600, inv48);
        const double e1 = plan.p1 - 2400 + h1.at - plan.p1, e2 = plan.p2 - 2400 + h2.at - plan.p2;
        CHECK(h1.ok && h2.ok && std::fabs(e1) <= 1.0 && std::fabs(e2) <= 1.0,
              "a pilotok a helyükön (1.: %.2f, 2.: %.2f minta eltérés)", e1, e2);
    }
    const auto far = remote_align::alignRecording(phoneRecord(world, 48000, 550.0), 48000, plan.p1, plan.p2, plan.amp);
    CHECK(!far.ok && far.error == "MIC_CLOCK_DRIFT" && far.driftPpm > 500.0, "550 ppm: MIC_CLOCK_DRIFT (%s, %.1f)", far.error.c_str(), far.driftPpm);
    std::vector<float> silent(48000 * 25, 0.0f);
    const auto none = remote_align::alignRecording(phoneRecord(silent, 48000, 0.0), 48000, plan.p1, plan.p2, plan.amp);
    CHECK(!none.ok && none.error == "MIC_PILOT_MISSING", "pilot nélkül: MIC_PILOT_MISSING");
}

/** Útvonal-próba: tiszta út, AGC, zajkapu, szintfüggő erősítés, túl halk, vágás, nagy óraeltérés. */
static void pathTestOffline() {
    std::printf("[K2/2c] Útvonal-próba kiértékelése (J1–J8, JG; AGC-s és kapuzott hamis felvétel)\n");
    const auto plan = MeasurementSession::buildPathTest(-20.0f, "both", true);
    CHECK(plan.bStart - plan.aStart == 9 * 48000 && plan.p2 - plan.bStart == 9 * 48000, "két 9 s-os blokk");
    const std::vector<float> world = worldOf(plan.stereo);
    auto run = [&](const std::vector<float>& rec, uint32_t pr, bool unproc) {
        return MeasurementSession::evaluatePathTest(plan, rec, pr, unproc);
    };
    auto checkOf = [](const MeasurementSession::PathOutcome& o, const char* id) {
        for (const auto& c : o.v.checks) if (c.id == id) return c;
        return path_test::Check{};
    };
    // Tiszta út (+100 ppm): igazolt; P2 nélkül "verified_behavior"
    {
        const auto o = run(phoneRecord(world, 48000, 100.0), 48000, true);
        std::printf("   -> tiszta: %s (%s); J1 %.2f, J2 %.2f, J3 %.2f, J4 %.1f, J6 %.1f, J7 %.2f, J8 %.1f, JG %.2f\n", o.v.path.c_str(),
                    o.v.reason.c_str(), checkOf(o, "J1").value, checkOf(o, "J2").value, checkOf(o, "J3").value,
                    checkOf(o, "J4").value, checkOf(o, "J6").value, checkOf(o, "J7").value, checkOf(o, "J8").value,
                    checkOf(o, "JG").value);
        CHECK(o.v.path == "verified" && o.aligned, "tiszta út: verified (%s, %s)", o.v.path.c_str(), o.v.reason.c_str());
        CHECK(std::fabs(checkOf(o, "J8").value - 100.0) < 1.0 && checkOf(o, "J8").ok == 1, "J8 = az óraeltérés");
        const std::string cj = path_test::checksJson(o.v.checks);
        CHECK(cj.find("\"J1\":{\"value\":") == 1 && cj.find("\"JG\":") != std::string::npos && cj.find("\"ok\":true") != std::string::npos,
              "a checks JSON alakja: %s", cj.c_str());
        const auto o2 = run(phoneRecord(world, 44100, -60.0), 44100, false);
        CHECK(o2.v.path == "verified_behavior", "P2 nélkül, tiszta úton (44,1 kHz): verified_behavior (%s, %s)", o2.v.path.c_str(),
              o2.v.reason.c_str());
    }
    // AGC (0,5 s-os időállandó, mint az álmikrofonban): tiltás
    {
        auto rec = phoneRecord(world, 48000, 50.0);
        double env = 0.05;
        const double a = 1.0 / (0.5 * 48000.0);
        for (auto& v : rec) {
            env += a * (std::fabs(v) - env);
            v = static_cast<float>(std::clamp(v * std::clamp(0.05 / std::max(0.002, env), 0.2, 6.0), -0.9, 0.9));
        }
        const auto o = run(rec, 48000, true);
        CHECK(o.v.path == "blocked" && (checkOf(o, "J1").ok == 0 || checkOf(o, "J2").ok == 0 || checkOf(o, "J3").ok == 0),
              "AGC-s felvétel: tiltás J1–J3-mal (%s, %s)", o.v.path.c_str(), o.v.reason.c_str());
    }
    // Zajkapu (a csend digitális nulla): tiltás J5-tel
    {
        auto rec = phoneRecord(world, 48000, 0.0);
        for (auto& v : rec) if (std::fabs(v) < 0.002f) v = 0.0f;
        const auto o = run(rec, 48000, true);
        CHECK(o.v.path == "blocked" && checkOf(o, "J5").ok == 0, "kapuzott felvétel: tiltás J5-tel (%s, %s)", o.v.path.c_str(),
              o.v.reason.c_str());
    }
    // Szintfüggő erősítés (a halkabb blokkot a kodek felhúzza 4 dB-lel): csak a JG bukik
    {
        std::vector<float> wg = world;
        const float g = std::pow(10.0f, 4.0f / 20.0f);
        for (size_t i = plan.bStart; i < plan.p2 && i < wg.size(); ++i) wg[i] *= g;
        const auto o = run(phoneRecord(wg, 48000, 0.0), 48000, true);
        CHECK(o.v.path == "blocked" && o.v.reason == "JG", "szintfüggő erősítés: tiltás JG-vel (%s, %s)", o.v.path.c_str(),
              o.v.reason.c_str());
    }
    // Túl halk (erős alapzaj): nem eldönthető
    {
        const auto o = run(phoneRecord(world, 48000, 0.0, 0.7, 0.03f), 48000, true);
        CHECK(o.v.path == "inconclusive" && o.v.reason == "too_quiet", "erős alapzaj: too_quiet (%s, %s)", o.v.path.c_str(),
              o.v.reason.c_str());
    }
    // Vágás: nem eldönthető
    {
        auto rec = phoneRecord(world, 48000, 0.0);
        for (auto& v : rec) v = std::clamp(v * 30.0f, -1.0f, 1.0f);
        const auto o = run(rec, 48000, true);
        CHECK(o.v.path == "inconclusive" && o.v.reason == "clipping", "vágott felvétel: clipping (%s, %s)", o.v.path.c_str(),
              o.v.reason.c_str());
    }
    // Nagy óraeltérés: tiltás J8-cal
    {
        const auto o = run(phoneRecord(world, 48000, 550.0), 48000, true);
        CHECK(o.v.path == "blocked" && o.v.reason == "J8" && checkOf(o, "J8").ok == 0, "550 ppm: tiltás J8-cal (%s)", o.v.reason.c_str());
    }
}

/** K24: a nullasorozatok mérése a naplóhoz, és az útvonal-próba naplója (számok, eszköznév nélkül). */
static void testK24ZeroLog() {
    std::printf("[K24] Nullasorozatok és az útvonal-próba naplója\n");
    using remote_align::zeroStats;
    using remote_align::zeroRunRatio;
    std::mt19937 rng(2424);
    std::normal_distribution<double> g(0.0, 1.0);
    const double sigma = std::pow(10.0, -67.0 / 20.0);
    auto noise = [&](size_t n) {
        std::vector<float> x(n);
        for (auto& v : x) do { v = static_cast<float>(sigma * g(rng)); } while (v == 0.0f);
        return x;
    };
    // (a) Ismert helyű és hosszú sorozatok egy 1 s-os ablakban, amely a felvétel 1000. mintájánál kezdődik
    {
        std::vector<float> x = noise(50000);
        const std::vector<std::pair<size_t, size_t>> put = { { 480, 64 }, { 4800, 63 }, { 9600, 100 }, { 24000, 960 } };
        for (const auto& p : put) std::fill_n(x.begin() + static_cast<std::ptrdiff_t>(1000 + p.first), p.second, 0.0f);
        const auto s = zeroStats(x, 1000, 49000);
        CHECK(s.total == 48000 && s.runs == 3 && s.longest == 960 && s.inRuns == 1124 && s.zeros == 1187,
              "K24a szám, leghosszabb, minták (%zu, %zu, %zu, %zu)", s.runs, s.longest, s.inRuns, s.zeros);
        CHECK(s.first.size() == 3 && s.first[0].at == 480 && s.first[0].len == 64 && s.first[1].at == 9600 && s.first[1].len == 100 &&
                  s.first[2].at == 24000 && s.first[2].len == 960, "K24a a helyek és a hosszak pontosak");
        CHECK(std::fabs(20.0 * std::log10(s.rms) + 67.0) < 0.3, "K24a RMS (%.2f dBFS)", 20.0 * std::log10(s.rms));
        const std::string t = remote_align::zeroStatsText(s, 48000);
        std::printf("   -> %s\n", t.c_str());
        CHECK(t.find("3 db, a leghosszabb 960 minta (20.00 ms)") != std::string::npos &&
                  t.find("sorozatok: 10.00 ms-nál 64 minta, 200.00 ms-nál 100 minta, 500.00 ms-nál 960 minta") != std::string::npos,
              "K24a a naplósor a mért értékeket írja");
        // 8-nál több sorozat: mind számít, de csak az első 8 helye íródik ki
        std::vector<float> y = noise(48000);
        for (size_t i = 0; i < 12; ++i) std::fill_n(y.begin() + static_cast<std::ptrdiff_t>(i * 4000 + 10), 70, 0.0f);
        const auto m = zeroStats(y, 0, y.size());
        CHECK(m.runs == 12 && m.first.size() == 8 && m.first[7].at == 28010, "K24a 12 sorozatból az első 8 helye (%zu, %zu)", m.runs, m.first.size());
    }
    // (b) 16 bitre kerekített, −67 dBFS-es zaj: sok egyedi nulla, sorozat nincs, a legkisebb érték 1/32768
    {
        std::vector<float> x = noise(48000);
        for (auto& v : x) v = static_cast<float>(std::lround(v * 32768.0f)) / 32768.0f;
        const auto s = zeroStats(x, 0, x.size());
        const double ratio = static_cast<double>(s.zeros) / 48000.0;
        std::printf("   -> 16 bites zaj: %.2f %% nulla, %zu sorozat, legkisebb érték %.4f / 32768\n", 100.0 * ratio, s.runs, s.minAbs * 32768.0);
        CHECK(ratio > 0.01 && s.runs == 0 && s.longest == 0 && s.first.empty(), "K24b sok egyedi nulla, 0 sorozat (%.4f, %zu)", ratio, s.runs);
        CHECK(s.minAbs == 1.0 / 32768.0, "K24b a legkisebb érték 1 LSB");
    }
    // (c) Az ablak szélére eső sorozat: csak az ablakba eső része számít; csupa nulla és üres ablak
    {
        std::vector<float> x = noise(20000);
        std::fill_n(x.begin() + 900, 200, 0.0f);      // 900..1099: az ablakban 100 minta
        std::fill_n(x.begin() + 10950, 200, 0.0f);    // 10950..11149: az ablakban 50 minta (sorozatnak kevés)
        const auto s = zeroStats(x, 1000, 11000);
        CHECK(s.runs == 1 && s.first[0].at == 0 && s.first[0].len == 100 && s.zeros == 150, "K24c az ablak elejére eső sorozat (%zu, %zu)", s.runs, s.zeros);
        const auto e = zeroStats(x, 1000, 11080);
        CHECK(e.runs == 2 && e.first[1].at == 9950 && e.first[1].len == 130, "K24c az ablak végére eső sorozat (%zu)", e.runs);
        const std::vector<float> z(1000, 0.0f);
        const auto a = zeroStats(z, 0, 5000);
        CHECK(a.total == 1000 && a.runs == 1 && a.longest == 1000 && a.rms == 0.0 && a.minAbs == 0.0, "K24c csupa nulla ablak");
        CHECK(zeroStats(z, 1000, 2000).total == 0 && !remote_align::zeroStatsText(zeroStats(z, 1000, 2000), 48000).empty(), "K24c üres ablak");
    }
    // (d) A zeroRunRatio a régi érték (kézzel számolt esetek), és a napló aránya ugyanez
    {
        std::vector<float> x = noise(10000);
        std::fill_n(x.begin() + 100, 64, 0.0f);
        std::fill_n(x.begin() + 500, 63, 0.0f);
        std::fill_n(x.begin() + 9900, 100, 0.0f);
        CHECK(zeroRunRatio(x, 0, 10000) == 164.0 / 10000.0 && zeroRunRatio(x, 0, 9950) == 64.0 / 9950.0 && zeroRunRatio(x, 9, 9) == 1.0 &&
                  zeroRunRatio(x, 0, 10000, 65) == 100.0 / 10000.0, "K24d a zeroRunRatio értéke a régi");
        for (size_t to : { 9950ul, 9980ul, 10000ul }) {
            const auto s = zeroStats(x, 50, to);
            CHECK(static_cast<double>(s.inRuns) / static_cast<double>(s.total) == zeroRunRatio(x, 50, to), "K24d a napló aránya = zeroRunRatio");
        }
    }
    // Az útvonal-próba naplója: tiltásnál és nem eldönthetőnél is ítélet, ok, értékek
    {
        const auto plan = MeasurementSession::buildPathTest(-20.0f, "both", true);
        const std::vector<float> world = worldOf(plan.stereo);
        auto rec = phoneRecord(world, 48000, 0.0);
        for (auto& v : rec) if (std::fabs(v) < 0.002f) v = 0.0f;
        const auto o = MeasurementSession::evaluatePathTest(plan, rec, 48000, true);
        const std::string t = MeasurementSession::pathTestLog(o, 48000);
        std::printf("%s", t.c_str());
        for (const char* id : { " J1=", " J2=", " J3=", " J4=", " J5=", " J6=", " J7=", " J8=", " JG=", "1. előcsend: ", "2. előcsend: " })
            CHECK(t.find(id) != std::string::npos, "K24e a naplóban: %s", id);
        CHECK(t.find("blocked (") != std::string::npos && t.find("BUKOTT") != std::string::npos && o.zerosA.runs > 0 &&
                  static_cast<double>(o.zerosA.inRuns) / static_cast<double>(o.zerosA.total) >= path_test::kJ5MaxZero, "K24e tiltás a mért sorozatokkal");
        const std::vector<float> quiet(48000 * 25, 0.0f);
        const auto n = MeasurementSession::evaluatePathTest(plan, phoneRecord(quiet, 48000, 0.0), 48000, true);
        const std::string tn = MeasurementSession::pathTestLog(n, 48000);
        std::printf("%s", tn.c_str());
        CHECK(tn.find("inconclusive (pilot_missing)") != std::string::npos && tn.find("MIC_PILOT_MISSING") != std::string::npos, "K24e nem eldönthető ág a naplóban");
        const auto q = MeasurementSession::evaluatePathTest(plan, phoneRecord(world, 48000, 0.0, 0.7, 0.03f), 48000, true);
        const std::string tq = MeasurementSession::pathTestLog(q, 48000);
        CHECK(tq.find("inconclusive (too_quiet)") != std::string::npos && tq.find("2. előcsend: ") != std::string::npos, "K24e túl halk: az értékek a naplóban");
    }
}

/**
 * K25: a valódi telefon halk csendje (2026-12-23): −68,5 dBFS (12,3 LSB), mélyhang-túlsúlyos zaj. Hozzáadja a felvételhez,
 * és az összeget 16 bites lépésekre kerekíti. FELTEVÉS: a kétlépcsős kerekítés (kerekítés, 1-nél alig kisebb szorzás,
 * levágás); az összes nulla mért arányát (9–10 %) ez adja vissza, de a telefon belső útja nem ismert.
 */
static void addQuietPhoneFloor(std::vector<float>& x, uint32_t seed, double rmsLsb = 12.3) {
    const size_t n = size_t{ 1 } << 17;   // 2,7 s-os, varratmentesen ismétlődő zaj
    std::mt19937 rng(seed);
    std::normal_distribution<double> g;
    std::vector<std::complex<double>> X(n);
    for (size_t k = 1; k < n / 2; ++k) {
        const double f = static_cast<double>(k) * 48000.0 / static_cast<double>(n);
        if (f >= 20.0 && f < 3000.0) X[k] = std::complex<double>(g(rng), g(rng)) * std::sqrt(100.0 / f / (1.0 + std::pow(f / 300.0, 8.0)));
    }
    fftRadix2(X, false);
    double ss = 0.0;
    for (const auto& v : X) ss += v.real() * v.real();
    const double gain = rmsLsb / 12.3, k = rmsLsb / std::sqrt(ss / static_cast<double>(n));
    for (size_t i = 0; i < x.size(); ++i) {
        const double lsb = static_cast<double>(x[i]) * 32768.0 + X[i % n].real() * k + 0.35 * gain * g(rng);
        x[i] = static_cast<float>(std::trunc(0.99 * std::round(lsb)) / 32768.0);
    }
}

/** FNV-1a 64 a mérőjel-fájl bájtjain (^ a méret), mint a lenyomatok felvételekor. */
static uint64_t fnvFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::string b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : b) { h ^= c; h *= 1099511628211ull; }
    return h ^ b.size();
}

struct NullMic : MicCapture {
    std::vector<InputDevice> listInputs(bool) override { return {}; }
    bool start(const std::string&, uint32_t, double, std::string&) override { run = true; return true; }
    std::vector<float> stop() override { run = false; return std::vector<float>(48000, 0.0f); }
    bool running() const override { return run; }
    float takePeak() override { return 0.0f; }
    size_t recordedFrames() const override { return 0; }
    bool run = false;
};

/**
 * A helyi mérés jele a K29 csippanásain kívül bitre a K2/2 előtti kódon felvett lenyomatoké: a két csippanás kivágása és
 * a fájl végi többletcsend levágása után a lenyomat a régi. Kikapcsolt csippanással a fájl eleve bitre a régi.
 */
static void goldenLocalSignal() {
    std::printf("[K2/2d] A helyi mérés és szintpróba jele bitre változatlan (lenyomat a K2/2 előtti kódról)\n");
    const fsx::path dir = mkTemp("k2g");
    uint64_t last = 0;
    MeasurementSession* sp = nullptr;
    SessionDeps d;
    d.makeMic = [] { return std::unique_ptr<MicCapture>(new NullMic()); };
    std::string played;
    d.playFile = [&](const std::string& p, std::string&) {
        last = fnvFile(p);
        played = p + ".masolat";
        std::error_code ec;
        fsx::copy_file(p, played, fsx::copy_options::overwrite_existing, ec);
        if (sp) sp->stop();
        return true;
    };
    d.stopPlayback = [] {};
    d.tempDir = dir.string();
    MeasurementSession s(d);
    d.timingChirp = false;
    MeasurementSession sOff(d);
    struct C { const char* ch; float dur, tail, level; uint64_t want; };
    const C cs[] = { { "left", 3.0f, 1.5f, -20.0f, 0xdbba22946f212729ull }, { "right", 1.0f, 1.5f, -12.0f, 0xb001c37216a0b63dull },
                     { "both", 3.0f, 1.5f, -20.0f, 0x22e4d253036e34bfull }, { "both", 2.0f, 3.0f, -30.0f, 0x0e6a782315f56d93ull } };
    for (const auto& c : cs) {
        MeasureConfig cfg;
        cfg.channel = c.ch;
        cfg.durationSec = c.dur;
        cfg.tailSec = c.tail;
        cfg.levelDb = c.level;
        std::string err;
        last = 0;
        sp = &sOff;
        CHECK(sOff.startMeasurement(cfg, "", err), "helyi mérés indul");
        while (sOff.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(last == c.want, "csippanás nélkül a helyi mérőjel bitre a régi: 0x%016llx", static_cast<unsigned long long>(last));
        last = 0;
        sp = &s;
        CHECK(s.startMeasurement(cfg, "", err), "helyi mérés indul");
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(last != 0 && last != c.want, "a helyi mérőjelben ott a csippanás");
        std::vector<float> L, R;
        CHECK(readStereoFloatWav(played, L, R), "a lejátszott fájl olvasható");
        const auto sp4 = chirpSpots(c.dur, c.tail, std::string(c.ch) == "both");
        L = withoutChirps(L, sp4);
        R = withoutChirps(R, sp4);
        const size_t extra = sp4.b2 + static_cast<size_t>(MeasurementSession::kChirpRecTailSec * 48000) - (sp4.a2 - static_cast<size_t>(MeasurementSession::kChirpAfterTailSec * 48000));
        CHECK(L.size() > extra, "a fájl elég hosszú");
        std::vector<float> st;
        for (size_t i = 0; i + extra < L.size(); ++i) { st.push_back(L[i]); st.push_back(R[i]); }
        CHECK(writeStereoFloatWav(played, st, 48000), "a kivágott fájl írható");
        last = fnvFile(played);
        CHECK(last == c.want, "a csippanások nélkül a helyi mérőjel (%s %.1f s, %.1f s, %.0f dB) bitre a régi: 0x%016llx", c.ch, c.dur, c.tail, c.level,
              static_cast<unsigned long long>(last));
    }
    std::string err;
    last = 0;
    s.startLevelCheck("", -20.0f, "both", err);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(last == 0xc538d8e07433bebfull, "helyi szintpróba jele bitre a régi: 0x%016llx", static_cast<unsigned long long>(last));
    fsx::remove_all(dir);
}

/** Ál-telefon: a hub kimenő üzeneteire válaszol, a FakeWorld hangját veszi, a végén AEMR-ben feltölti. */
struct FakePhone {
    std::shared_ptr<Hub> hub;
    FakeWorld* w = nullptr;
    uint64_t serial = 7;
    uint32_t rate = 48000;
    double ppm = 0.0;
    bool respond = true;
    std::function<void(std::vector<float>&)> tweak;   // K25: a feltöltés előtt a felvételen (a telefon rátáján)
    std::atomic<bool> quit{ false };
    std::thread th;
    std::mutex mu;
    std::vector<std::string> got;

    void start() { th = std::thread([this] { run(); }); }
    ~FakePhone() {
        quit = true;
        if (th.joinable()) th.join();
    }
    /** Vár (legfeljebb sec másodpercig), amíg a telefon olyan üzenetet kap, amelyben needle szerepel. */
    bool saw(const std::string& needle, double sec = 2.0) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(sec);
        do {
            {
                std::lock_guard<std::mutex> lk(mu);
                for (const auto& g : got) if (g.find(needle) != std::string::npos) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        } while (std::chrono::steady_clock::now() < until);
        return false;
    }
    void clear() {
        std::lock_guard<std::mutex> lk(mu);
        got.clear();
    }
    void run() {
        std::unique_ptr<FakeMic> mic;
        std::string sid;
        auto lastLevel = std::chrono::steady_clock::now();
        while (!quit) {
            for (const auto& m : hub->takeOutbound()) {
                {
                    std::lock_guard<std::mutex> lk(mu);
                    got.push_back(m.second);
                }
                if (m.first != serial) continue;
                const JV v = pj(m.second);
                const std::string type = v.get("type") ? v.get("type")->str : "";
                if (type == "remote_mic_prepare") {
                    if (!respond) continue;
                    sid = v.get("session_id")->str;
                    mic = std::make_unique<FakeMic>(*w);
                    std::string e;
                    mic->start("", 48000, 0.0, e);
                    hub->onReady(serial, pj("{\"session_id\":\"" + sid + "\",\"ok\":true,\"actual_rate\":" + std::to_string(rate) + "}"));
                } else if (type == "remote_mic_stop" && mic) {
                    const std::vector<float> o = mic->stop();
                    mic.reset();
                    if (v.get("discard") && v.get("discard")->b) continue;
                    std::vector<float> ph;
                    remote_align::resampleOnce(o, 48000.0, rate * (1.0 + ppm * 1e-6), ph);
                    if (tweak) tweak(ph);
                    for (const auto& fr : aemrFrames(sid, rate, ph)) hub->onBinary(serial, fr);
                }
            }
            if (mic && std::chrono::steady_clock::now() - lastLevel > std::chrono::milliseconds(200)) {
                const float pk = mic->takePeak();
                hub->onLevel(serial, pj("{\"session_id\":\"" + sid + "\",\"peak_db\":" +
                                        std::to_string(20.0 * std::log10(std::max(pk, 1e-6f))) + ",\"frames\":1000}"));
                lastLevel = std::chrono::steady_clock::now();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
};

/** K25: digitális csend: a 16 bites kerekítés rövid nullasorozatai nem, a kapu és a pufferkiesés igen. */
static void testK25DigitalSilence() {
    std::printf("[K25] Digitális csend: a 16 bites kerekítés rövid nullasorozatai nem számítanak\n");
    using remote_align::digitalSilenceRatio;
    // (a) A határ időben 10 ms: 48 kHz-en 480, 44,1 kHz-en 441 minta; egyetlen ilyen sorozat is átlépi a küszöböt
    for (const auto& c : { std::pair<uint32_t, size_t>{ 48000, 480 }, { 44100, 441 }, { 96000, 960 } }) {
        std::vector<float> x(c.first * 14 / 10, 1e-3f);
        std::fill_n(x.begin() + 5000, c.second - 1, 0.0f);
        const double below = digitalSilenceRatio(x, 0, x.size(), c.first);
        x[5000 + c.second - 1] = 0.0f;
        const double at = digitalSilenceRatio(x, 0, x.size(), c.first);
        CHECK(below == 0.0 && at >= path_test::kJ5MaxZero, "K25a %u Hz: %zu minta alatt nem, attól igen (%.5f, %.5f)", c.first, c.second, below, at);
    }
    // (b) Útvonal-próba: a mért eset szimulációja átmegy, a 64 mintás szabály viszont tiltaná; kapu és kiesés: tiltás J5-tel
    const auto plan = MeasurementSession::buildPathTest(-20.0f, "both", true);
    const std::vector<float> world = worldOf(plan.stereo);
    auto j5 = [](const MeasurementSession::PathOutcome& o) {
        for (const auto& c : o.v.checks) if (c.id == "J5") return c;
        return path_test::Check{};
    };
    auto ratio64 = [](const remote_align::ZeroStats& s) { return static_cast<double>(s.inRuns) / static_cast<double>(s.total); };
    const auto clean = [&] { auto r = phoneRecord(world, 48000, 0.0, 0.7, 0.0f); addQuietPhoneFloor(r, 2511); return r; }();
    const auto o = MeasurementSession::evaluatePathTest(plan, clean, 48000, true);
    std::printf("%s", MeasurementSession::pathTestLog(o, 48000).c_str());
    CHECK(std::fabs(20.0 * std::log10(o.zerosA.rms) + 68.5) < 1.0 && std::max(ratio64(o.zerosA), ratio64(o.zerosB)) >= path_test::kJ5MaxZero,
          "K25b a szimulált csend olyan, mint a mért (%.1f dBFS, 64+ arány %.5f / %.5f)", 20.0 * std::log10(o.zerosA.rms),
          ratio64(o.zerosA), ratio64(o.zerosB));
    CHECK(o.v.path == "verified" && j5(o).ok == 1 && j5(o).value == 0.0, "K25b a halk 16 bites csend átmegy (%s, %s)", o.v.path.c_str(), o.v.reason.c_str());
    const size_t mid = static_cast<size_t>(0.7 * 48000) + plan.aStart + 48000;   // az 1. előcsend közepe
    for (const size_t len : { 480u, 960u, 1920u }) {   // 10, 20 és 40 ms-os kiesés nullával kitöltve
        auto r = clean;
        std::fill_n(r.begin() + static_cast<std::ptrdiff_t>(mid), len, 0.0f);
        const auto b = MeasurementSession::evaluatePathTest(plan, r, 48000, true);
        CHECK(b.v.path == "blocked" && b.v.reason == "J5", "K25b %zu mintás kiesés: tiltás (%s, %s)", len, b.v.path.c_str(), b.v.reason.c_str());
    }
    {
        auto r = clean;
        for (auto& v : r) if (std::fabs(v) < 0.002f) v = 0.0f;   // zajkapu: a csend végig nulla
        const auto b = MeasurementSession::evaluatePathTest(plan, r, 48000, true);
        CHECK(b.v.path == "blocked" && j5(b).ok == 0, "K25b zajkapu: tiltás (%s, %s)", b.v.path.c_str(), b.v.reason.c_str());
    }
    // (c) Valódi mérés ál-telefonnal: ugyanez a szabály (a csend átmegy; kapu és kiesés: MIC_DIGITAL_SILENCE)
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    auto hub = std::make_shared<Hub>();
    SessionDeps d = fakeDeps(w);
    d.remoteHub = hub;
    MeasurementSession s(std::move(d));
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    const auto inv = generateInverseFilter(remote_align::kPilotF1, remote_align::kPilotF2, remote_align::kPilotSec, 48000,
                                           static_cast<float>(std::pow(10.0, cfg.levelDb / 20.0)));
    for (const char* mode : { "csend", "kiesés", "kapu" }) {
        const std::string m = mode;
        FakePhone phone;
        phone.hub = hub;
        phone.w = &w;
        std::atomic<bool> pilot{ false };
        phone.tweak = [&](std::vector<float>& x) {
            // Olyan csend kell, amelyet a régi, 64 mintás szabály megállítana (a mérés helyén: az 1. pilot után 0,3 – 1,25 s)
            const auto h = remote_align::findPilot(x, 0, x.size(), inv);
            const size_t end1 = static_cast<size_t>(h.at) + 9600;
            if (!h.ok || end1 + 60000 > x.size()) return;
            std::vector<float> dry = x;
            std::fill_n(dry.begin() + static_cast<std::ptrdiff_t>(end1) + 14000, 46000, 0.0f);   // itt csak a telefon zaja legyen
            for (uint32_t seed = 2512; seed < 2532 && !pilot; ++seed) {
                x = dry;
                addQuietPhoneFloor(x, seed);
                pilot = remote_align::zeroRunRatio(x, end1 + 14500, end1 + 59900) >= 1.5 * path_test::kJ5MaxZero;
            }
            // Az 1. pilot vége után 0,5 s-mal: az előcsend vizsgált részének közepe táján
            if (m == "kiesés") std::fill_n(x.begin() + static_cast<std::ptrdiff_t>(end1) + 24000, 960, 0.0f);
            if (m == "kapu") for (auto& v : x) if (std::fabs(v) < 0.002f) v = 0.0f;
        };
        phone.start();
        hub->announce(7, "dev", pj(announceJson(true)));
        hub->setPathResult("phone:abc:usb:umik-1", RemotePathRecord{ "verified", "verified", 0, 48000 });
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        std::string err;
        CHECK(s.startMeasurement(cfg, "remote:phone:abc:usb:umik-1", err), "K25c mérés indul (%s)", mode);
        const std::string got = waitFor(w, s, m == "csend" ? "measurement_result" : "measurement_error", 40.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(pilot, "K25c a pilot megvan, és a csendben van 64+ mintás nullasorozat (%s)", mode);
        if (m == "csend") CHECK(got.find("\"remote_mic\":true") != std::string::npos, "K25c a halk csend nem állítja meg a mérést (%.200s)", got.c_str());
        else CHECK(got.find("MIC_DIGITAL_SILENCE") != std::string::npos, "K25c %s: MIC_DIGITAL_SILENCE (%.200s)", mode, got.c_str());
    }
}

static void sessionWithFakePhone() {
    std::printf("[K2/2e] Munkamenet ál-telefonnal: útvonal-próba, mérés (+50 / +100 ppm), U1, szintpróba, hibák\n");
    auto setRoom = [](FakeWorld& w) {
        w.roomL.delayMs = 3.0f;
        w.roomR.delayMs = 4.0f;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    };
    // Helyi viszonyítás ugyanabban a szobában
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    std::string err;
    std::string localRes;
    std::vector<float> localPlayed;
    {
        FakeWorld wl;
        setRoom(wl);
        MeasurementSession s(fakeDeps(wl));
        CHECK(s.startMeasurement(cfg, "mic1", err), "helyi viszonyító mérés");
        localRes = waitFor(wl, s, "measurement_result", 20.0);
        CHECK(!localRes.empty() && localRes.find("remote_mic") == std::string::npos, "helyi eredmény remote_mic mező nélkül");
        std::lock_guard<std::mutex> lk(wl.mu);
        localPlayed = wl.playedL;
    }
    const size_t p1 = MeasurementSession::kWarmupFrames + MeasurementSession::kWarmupGapFrames;
    const auto pilot = remote_align::pilotSignal(static_cast<float>(std::pow(10.0, cfg.levelDb / 20.0)));
    for (size_t i = 0; i < pilot.size(); ++i)
        CHECK(localPlayed[p1 + i] == 0.0f, "helyi mérésnél nincs pilot (%zu. minta)", i);

    FakeWorld w;
    setRoom(w);
    auto hub = std::make_shared<Hub>();
    SessionDeps d = fakeDeps(w);
    d.remoteHub = hub;
    MeasurementSession s(std::move(d));
    FakePhone phone;
    phone.hub = hub;
    phone.w = &w;
    phone.ppm = 100.0;
    phone.start();
    const std::string dev = "remote:phone:abc:usb:umik-1";

    // Igazolatlan út: nem mér
    hub->announce(7, "dev", pj(announceJson(true)));
    CHECK(s.startMeasurement(cfg, dev, err), "indítás");
    std::string e = waitFor(w, s, "measurement_error", 5.0);
    CHECK(e.find("MIC_PATH_UNVERIFIED") != std::string::npos, "igazolatlan úton nincs mérés: %s", e.c_str());
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // Nem élesített telefon: az útvonal-próba not_armed
    hub->announce(7, "dev", pj(announceJson(false)));
    CHECK(s.startMicPathTest(dev, "both", -20.0f, err), "útvonal-próba indul");
    e = waitFor(w, s, "mic_path_result", 5.0);
    CHECK(e.find("\"ok\":false") != std::string::npos && e.find("\"reason\":\"not_armed\"") != std::string::npos, "nem élesített: %s", e.c_str());
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // Útvonal-próba végig (valós idő, kb. 23 s): igazolt, és a bemenetlista frissül
    hub->announce(7, "dev", pj(announceJson(true)));
    std::ostringstream log;   // K24: a motor naplója a próba alatt
    std::streambuf* const oldBuf = std::cout.rdbuf(log.rdbuf());
    const bool started = s.startMicPathTest(dev, "both", -20.0f, err);
    if (started) e = waitFor(w, s, "mic_path_result", 60.0);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::cout.rdbuf(oldBuf);
    CHECK(started, "útvonal-próba indul");
    CHECK(log.str().find("Útvonal-próba: verified") != std::string::npos && log.str().find("2. előcsend: ") != std::string::npos,
          "K24 a sikeres próba is a naplóban: %s", log.str().c_str());
    CHECK(log.str().find("abc") == std::string::npos && log.str().find("umik") == std::string::npos, "K24 a naplóban nincs eszközazonosító");
    std::printf("   -> %s\n", e.c_str());
    CHECK(e.find("\"ok\":true") != std::string::npos && e.find("\"reason\":\"verified\"") != std::string::npos &&
              e.find("\"suggest_input\":null") != std::string::npos,
          "útvonal-próba: igazolt");
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(hub->pathOf("phone:abc:usb:umik-1").path == "verified", "az eredmény a mic_key alatt");
    CHECK(waitPosts(w, "\"path\":\"verified\"", 1, 1.0) >= 1, "friss audio_devices az igazolt úttal");
    CHECK(phone.saw("\"purpose\":\"path_test\"") && phone.saw("\"ok\":true,\"drift_ppm\":"), "prepare path_test és done ok a telefonnak");
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // Mérés +100 ppm-mel, 48 kHz: a görbe a helyivel egyezik, a pilot a fájlban, remote_mic mezők
    auto compare = [&](const std::string& res, double ppm) {
        CHECK(res.find("\"remote_mic\":true") != std::string::npos && res.find("\"remote_mic_path\":\"verified\"") != std::string::npos,
              "remote_mic mezők: %.300s", res.c_str());
        const double dr = jsonNum(res, "remote_mic_drift_ppm");
        CHECK(std::fabs(dr - ppm) < 2.0, "remote_mic_drift_ppm %.2f (várt %.0f)", dr, ppm);
        const auto f = jsonArr(res, "freqs"), a = jsonArr(res, "measured_dbs"), b = jsonArr(localRes, "measured_dbs");
        CHECK(!f.empty() && a.size() == f.size() && b.size() == f.size(), "görbék (%zu/%zu/%zu)", f.size(), a.size(), b.size());
        double worst = 0.0, low = 0.0;   // K30: 100 Hz alatt külön (itt a szimulált telefon átvitele sík)
        size_t lowN = 0;
        for (size_t i = 0; i < f.size(); ++i) {
            if (f[i] >= 100.0 && f[i] <= 16000.0) worst = std::max(worst, std::fabs(a[i] - b[i]));
            if (f[i] >= 20.0 && f[i] < 100.0) { low = std::max(low, std::fabs(a[i] - b[i])); ++lowN; }
        }
        std::printf("   -> %+.0f ppm: a görbe legnagyobb eltérése a helyitől 100 Hz – 16 kHz: %.3f dB, 20 – 100 Hz: %.3f dB\n", ppm, worst, low);
        CHECK(worst < 1.0, "a telefonos görbe egyezik a helyivel (%.3f dB)", worst);
        CHECK(lowN > 40 && low < 1.0, "a telefonos görbe 20 – 100 Hz között is egyezik a helyivel (%.3f dB, %zu pont)", low, lowN);
    };
    CHECK(s.startMeasurement(cfg, dev, err), "telefonos mérés indul");
    std::string res = waitFor(w, s, "measurement_result", 40.0);
    CHECK(!res.empty(), "telefonos mérés: eredmény (%s)", waitFor(w, s, "measurement_error", 0.1).c_str());
    compare(res, 100.0);
    {
        std::lock_guard<std::mutex> lk(w.mu);
        for (size_t i = 0; i < pilot.size(); ++i) CHECK(w.playedL[p1 + i] == pilot[i], "a pilot a telefonos mérőjelben (%zu)", i);
        uint64_t fp = 1469598103934665603ull;   // FNV-1a a két csatorna mintáin: a K29 előtti kódon felvett lenyomat
        for (const auto* ch : { &w.playedL, &w.playedR })
            for (float v : *ch) { uint32_t u; std::memcpy(&u, &v, 4); for (int b = 0; b < 32; b += 8) { fp ^= (u >> b) & 0xFF; fp *= 1099511628211ull; } }
        CHECK(fp == 0x4a57a151111030b8ull, "a telefonos mérőjel bitre a régi: 0x%016llx", static_cast<unsigned long long>(fp));
    }
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // U1 ellenőrző mérés a telefonos mikrofonnal
    CHECK(s.startMeasurement(cfg, dev, err, false, true), "ellenőrző mérés indul");
    res = waitFor(w, s, "measurement_result", 40.0);
    CHECK(res.find("\"verify\":true") != std::string::npos && res.find("\"remote_mic\":true") != std::string::npos,
          "U1 a telefonos mikrofonnal: %.200s", res.c_str());
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // +50 ppm, 44,1 kHz-es telefon
    phone.rate = 44100;
    phone.ppm = 50.0;
    hub->announce(7, "dev", pj(announceJson(true, "phone:abc:usb:umik-1", true, true, "[44100]")));
    CHECK(s.startMeasurement(cfg, dev, err), "44,1 kHz-es telefonos mérés indul");
    res = waitFor(w, s, "measurement_result", 40.0);
    CHECK(!res.empty(), "44,1 kHz: eredmény (%s)", waitFor(w, s, "measurement_error", 0.1).c_str());
    compare(res, 50.0);
    CHECK(phone.saw("\"rate\":44100"), "a prepare a telefon natív rátáját kéri");
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // Szintpróba: remote_mic:true a mic_level-ben, a telefon eldobja a felvételt
    phone.clear();
    CHECK(s.startLevelCheck(dev, -20.0f, "left", err), "telefonos szintpróba indul");
    CHECK(waitPosts(w, "\"remote_mic\":true", 1, 10.0) >= 1, "mic_level remote_mic:true");
    s.stop();
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(phone.saw("\"discard\":true") && phone.saw("remote_mic_done"), "leállítás: stop discard:true és done a telefonnak");
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }

    // A telefon nem válaszol: 5 s után MIC_timeout, a telefon done-t kap
    phone.respond = false;
    phone.clear();
    CHECK(s.startMeasurement(cfg, dev, err), "indítás válasz nélküli telefonnal");
    e = waitFor(w, s, "measurement_error", 10.0);
    CHECK(e.find("MIC_timeout") != std::string::npos, "ready nélkül: MIC_timeout (%s)", e.c_str());
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(phone.saw("\"error\":\"timeout\""), "a telefon remote_mic_done timeout-ot kap");
}

/**
 * K30: a telefonos mérés csak nézhető. Ha a sorozatban telefonos pont van, a görbék megmaradnak, de a motor nem ad sávot,
 * előerősítést, mélyvágást, basszus-bemenetet és finomítást. A telefonos pont törlése után az eredmény betűre az, ami a
 * telefonos pont nélkül volt.
 */
static void testK30PhoneViewOnly() {
    std::printf("[K30] Telefonos mérés: a görbe látszik, korrekció nem készül belőle\n");
    FakeWorld w;
    w.roomL.delayMs = w.roomR.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f }, { 1, 320.0f, 6.0f, 2.0f } };
    w.roomR.acousticFilters = { { 1, 90.0f, 7.0f, 4.0f } };
    auto hub = std::make_shared<Hub>();
    auto deps = [&](bool store) {
        SessionDeps d = fakeDeps(w);
        d.remoteHub = hub;
        d.chainEq = [&w]() {
            std::lock_guard<std::mutex> lk(w.mu);
            ChainEq c;
            c.eqOn = true;
            for (const auto& b : w.chainEq) {
                ee_analyzer::EqBandPod p{};
                p.type = b.type; p.freq = b.freq; p.gainDb = b.gainDb; p.q = b.q; p.width = 4.0f;
                c.bands.push_back(p);
            }
            return c;
        };
        if (store) d.storeDir = testTempDir() + "/k30";
        return d;
    };
    auto sess = std::make_unique<MeasurementSession>(deps(false));
    FakePhone phone;
    phone.hub = hub;
    phone.w = &w;
    phone.start();
    hub->announce(7, "dev", pj(announceJson(true)));
    hub->setPathResult("phone:abc:usb:umik-1", RemotePathRecord{ "verified", "verified", 0, 48000 });
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "both";
    cfg.targetType = "flat";
    cfg.keepIr = true;
    std::string err;
    auto measure = [&](bool remote, bool append, bool verify) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        CHECK(sess->startMeasurement(cfg, remote ? "remote:phone:abc:usb:umik-1" : "mic1", err, append, verify), "K30 mérés indul (%s)", err.c_str());
        const std::string r = waitFor(w, *sess, "measurement_result", 40.0);
        while (sess->busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!r.empty() && (r.find("\"remote_mic\":true") != std::string::npos) == remote, "K30 eredmény (%.200s)", r.c_str());
        return r;
    };
    auto recompute = [&] {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        CHECK(sess->recompute(cfg, err), "K30 újraszámolás (%s)", err.c_str());
        return waitFor(w, *sess, "measurement_result", 5.0);
    };
    auto has = [](const std::string& j, const char* t) { return j.find(t) != std::string::npos; };
    auto viewOnly = [&](const std::string& r, const char* what) {
        CHECK(has(r, "\"bands\":[]") && has(r, "\"bands_left\":[]") && has(r, "\"bands_right\":[]"), "K30 %s: nincs sáv", what);
        CHECK(jsonNum(r, "recommended_preamp_db") == 0.0 && jsonNum(r, "recommended_subsonic_hz") == 0.0, "K30 %s: nincs előerősítés és mélyvágás", what);
        CHECK(has(r, "\"skipped_dips\":[]") && !has(r, "Javaslat:") && !has(r, "Korrekció alkalmazása") && !has(r, "korrekció nem szükséges"),
              "K30 %s: a szövegben sincs javaslat, és azt sem mondja, hogy nem kell korrekció", what);
        CHECK(has(r, "korrekció nem készül belőle") && has(r, "no correction is made from it"), "K30 %s: az összefoglaló kimondja, miért", what);
        CHECK(jsonArr(r, "measured_dbs").size() == jsonArr(r, "freqs").size() && jsonArr(r, "measured_left_dbs").size() > 100, "K30 %s: a görbék megvannak", what);
        CHECK(!std::isnan(jsonNum(r, "lr_delay_ms")), "K30 %s: a bal–jobb késés megmarad", what);
        CHECK(sess->bassPairInputs({}).empty(), "K30 %s: nincs bemenet a basszus-javaslathoz", what);
        // Részletes korrekció: a válasz megmondja, miért nincs, és szűrő sem készül
        MeasurementSession::DetailedInput in;
        DetailedIrs irs;
        std::string e;
        int bad = 0;
        CHECK(sess->detailedInput({}, cfg, in, e, bad), "K30 %s: a kérés érvényes (%s)", what, e.c_str());
        const std::string d = runDetailedJob(in, 0, "", "", nullptr, irs);
        CHECK(has(d, "\"verdict\":[\"none\",\"phone_mic\"]") && has(d, "\"freqs\":[]") && has(d, "\"filter_left_dbs\":[]") && has(d, "\"loo_points\":[]") &&
                  has(d, "\"gain_cost_db\":null") && irs.detailed[0].empty() && irs.simple[0].empty(),
              "K30 %s: nincs részletes korrekció (%.300s)", what, d.c_str());
    };

    // Helyi sorozat: van javaslat
    const std::string first = measure(false, false, false);
    const auto bl = jsonBandArr(first, "bands_left");
    CHECK(!jsonBandArr(first, "bands").empty() && evalBandsAt(bl, 60.0f) < -5.0f && has(first, "Javaslat:"), "K30 helyi mikrofon: van javaslat");
    CHECK(sess->bassPairInputs({}).size() == 1, "K30 helyi mikrofon: van bemenet a basszus-javaslathoz");
    const std::string local = recompute();

    // Vegyes sorozat, újraszámolva is; a telefonos pont törlése után az eredmény betűre a régi
    viewOnly(measure(true, true, false), "vegyes sorozat");
    viewOnly(recompute(), "vegyes sorozat újraszámolva");
    { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
    CHECK(sess->deletePoint(2, cfg, err), "K30 a telefonos pont törölhető (%s)", err.c_str());
    const std::string again = waitFor(w, *sess, "measurement_result", 5.0);
    CHECK(!local.empty() && again == local, "K30 a telefonos pont törlése után az eredmény betűre a helyi sorozaté");
    CHECK(sess->bassPairInputs({}).size() == 1, "K30 a törlés után a basszus-javaslat bemenete is megvan");

    // Finomítás: helyi ellenőrzésből van ajánlat; telefonosból nincs, és a telefonos kör nem számít körnek
    auto setChain = [&](float g) { std::lock_guard<std::mutex> lk(w.mu); w.chainEq = { { 1, 60.0f, g, 4.0f } }; };
    setChain(-3.0f);
    const std::string v1 = measure(false, false, true);
    CHECK(has(v1, "\"refine_round\":2") && has(v1, "\"refine_bands\":[{") && !std::isnan(jsonNum(v1, "verify_residual_rms_db")), "K30 helyi ellenőrzés: van finomítás");
    setChain(-4.0f);
    const std::string vp = measure(true, false, true);
    CHECK(!has(vp, "refine_round") && !has(vp, "refine_bands") && !has(vp, "refine_preamp_db") && u2JsonStr(vp, "refine_stop_reason") == "nothing_to_refine",
          "K30 telefonos ellenőrzés: nincs finomítás (%s)", u2JsonStr(vp, "refine_stop_reason").c_str());
    CHECK(!has(vp, "residual_rms") && has(vp, "\"verify_low_snr\":false") && !jsonArr(vp, "verify_measured_dbs").empty(),
          "K30 telefonos ellenőrzés: a görbe látszik, értékelés nincs");
    CHECK(jsonBandArr(vp, "bands_left").size() == bl.size() && jsonNum(vp, "recommended_preamp_db") == jsonNum(local, "recommended_preamp_db"),
          "K30 telefonos ellenőrzés: a helyi mérés javaslata megmarad");
    setChain(-5.0f);
    const std::string v2 = measure(false, false, true);
    CHECK(static_cast<int>(jsonNum(v2, "verify_round")) == 2 && std::fabs(jsonNum(v2, "refine_prev_rms_db") - jsonNum(v1, "verify_residual_rms_db")) < 0.02,
          "K30 a következő helyi ellenőrzés a 2. kör, az előző helyi körrel összevetve (%d, %.2f)", static_cast<int>(jsonNum(v2, "verify_round")),
          jsonNum(v2, "refine_prev_rms_db"));

    viewOnly(measure(true, false, false), "telefonos sorozat");

    // Visszatöltés: a telefonos pont a program újraindítása után sem ad javaslatot
    sess = std::make_unique<MeasurementSession>(deps(true));
    measure(false, false, false);
    measure(true, true, false);
    CHECK(sess->waitSaved(5000), "K30 a mérések mentve");
    sess.reset();
    sess = std::make_unique<MeasurementSession>(deps(true));
    CHECK(sess->waitSaved(5000) && sess->pointCount() == 2, "K30 a két pont visszatöltve (%zu)", sess->pointCount());
    const std::string back = recompute();
    CHECK(has(back, "\"restored\":true") && !has(back, "\"remote_mic\""), "K30 visszatöltött eredmény");
    viewOnly(back, "visszatöltött vegyes sorozat");

    // Brummos helyi pont: a helyi eredményben van védett sáv, a telefonossal vegyesben nincs (ott javaslat sincs)
    { std::lock_guard<std::mutex> lk(w.mu); w.chainEq.clear(); w.humAmp = 0.015; }
    CHECK(has(measure(false, false, false), "\"guard_zones\":[{"), "K30 brummos helyi mérés: van védett sáv");
    { std::lock_guard<std::mutex> lk(w.mu); w.humAmp = 0.0; }
    const std::string mixedHum = measure(true, true, false);
    viewOnly(mixedHum, "brummos vegyes sorozat");
    CHECK(!has(mixedHum, "guard_zones"), "K30 brummos vegyes sorozat: nincs védett sáv");
    std::printf("   -> K30 rendben\n");
}

} // namespace k2remote

/** S2b: a javasolt védő mélyvágás (recommendSubsonicHz) és a measurement_result recommended_subsonic_hz mezője. */
static void testSubsonicRecommend() {
    std::printf("[S2b] Javasolt mélyvágás: ≤ 0,3 dB veszteség a hangfal alsó pontján (Butterworth-4), kizárások, JSON\n");
    namespace mono = ee_analyzer::mono;
    auto lossAt = [](int fc, double f, double sr) { return -20.0 * std::log10(std::abs(mono::subsonicResponse(fc, sr, f))); };

    // 1. A terv táblázata (f6 -> javaslat); a rács alja itt 10 Hz, az SNR 30 dB
    const std::array<std::array<double, 2>, 7> table{ { { 20, 0 }, { 30, 21 }, { 40, 28 }, { 55, 39 }, { 80, 57 }, { 90, 60 }, { 24, 0 } } };
    for (const auto& t : table) {
        const int got = recommendSubsonicHz(t[0], 30.0, 10.0);
        CHECK(got == static_cast<int>(t[1]), "f6 %.0f Hz -> javaslat %d Hz (várt %.0f)", t[0], got, t[1]);
    }
    // 2. Maximalitás a valódi szűrővel, minden rátán: a javasolt fc-n ≤ 0,3 dB, fc+1-en > 0,3 dB (vagy fc = 60)
    int bad = 0, cases = 0;
    for (double f6 = 24.5; f6 < 120.0; f6 += 0.37) {
        const int fc = recommendSubsonicHz(f6, 30.0, 10.0);
        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 }) {
            ++cases;
            const bool okHere = fc >= 10 && lossAt(fc, f6, sr) <= 0.3 + 1e-4;
            const bool maximal = fc == 60 || lossAt(fc + 1, f6, sr) > 0.3 - 1e-4;
            if (!okHere || !maximal) ++bad;
        }
    }
    CHECK(bad == 0, "maximalitás: %d / %d esetben a javasolt fc-n ≤ 0,3 dB és fc+1-en > 0,3 dB (vagy 60 Hz), 44,1–384 kHz",
          cases - bad, cases);
    // 3. Kizárások: rács alja, alacsony SNR, nincs alsó pont (300 Hz), nem véges bemenet
    CHECK(recommendSubsonicHz(55.0, 30.0, 55.0) == 0, "f6 a rács alján: nincs javaslat");
    CHECK(recommendSubsonicHz(55.0, 11.9, 10.0) == 0 && recommendSubsonicHz(55.0, 12.0, 10.0) == 39,
          "SNR 11,9 dB: nincs javaslat; 12 dB: 39 Hz");
    CHECK(recommendSubsonicHz(300.0, 30.0, 10.0) == 0 && recommendSubsonicHz(NAN, 30.0, 10.0) == 0 &&
          recommendSubsonicHz(55.0, NAN, 10.0) == 0, "300 Hz (nincs alsó pont) és NaN: nincs javaslat");

    // 4. A mérési eredmény mezője: kalibráció nélkül 0, kalibrálttal alsó vágású és sík hangfal. A szintetikus szoba
    //    csak csúcs- és magas polcszűrőt ismer, ezért a mély esést +12 dB-es magas polc adja (a középsávhoz mérve a mély
    //    12 dB-lel lejjebb van)
    auto measure = [](FakeWorld& w, const char* channel, bool calibrated) {
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.durationSec = 1.0f;
        cfg.channel = channel;
        cfg.targetType = "flat";
        cfg.smoothingFraction = 12;
        if (calibrated) cfg.micCal = { { 20.0f, 0.0f }, { 1000.0f, 0.0f }, { 20000.0f, 0.0f } };
        std::string err;
        const bool started = s.startMeasurement(cfg, "mic1", err);
        CHECK(started, "S2b mérés elindul (%s, %s)", channel, err.c_str());
        return started ? waitFor(w, s, "measurement_result", 20.0) : std::string();
    };
    {
        FakeWorld wUncal;
        wUncal.roomL.noiseLevel = wUncal.roomR.noiseLevel = 0.0f;
        wUncal.roomL.acousticFilters = { { 3, 70.0f, +12.0f, 0.71f } };
        const std::string resUncal = measure(wUncal, "left", false);
        const double f6Uncal = jsonNum(resUncal, "speaker_low_cutoff_hz");
        const double recUncal = jsonNum(resUncal, "recommended_subsonic_hz");
        CHECK(!resUncal.empty() && f6Uncal > 24.0 && recUncal == 0.0,
              "kalibráció nélkül (f6 %.1f Hz): recommended_subsonic_hz 0 (kapott %.0f)", f6Uncal, recUncal);

        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 3, 70.0f, +12.0f, 0.71f } };
        const std::string res = measure(w, "left", true);
        const double f6 = jsonNum(res, "speaker_low_cutoff_hz"), snr = jsonNum(res, "snr_db");
        const std::vector<double> fr = jsonArr(res, "freqs");
        const double rec = jsonNum(res, "recommended_subsonic_hz");
        const int want = fr.empty() ? -1 : recommendSubsonicHz(f6, snr, fr.front());
        std::printf("   -> alsó vágású hangfal: f6 %.1f Hz, SNR %.1f dB, javaslat %.0f Hz (kalibráció nélkül: %.0f Hz)\n",
                    f6, snr, rec, recUncal);
        CHECK(!res.empty() && f6 > 24.0 && rec > 0 && static_cast<int>(rec) == want,
              "alsó vágású hangfal: f6 %.1f Hz, SNR %.1f dB -> recommended_subsonic_hz %.0f (a függvényé: %d)", f6, snr, rec, want);
    }
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters.clear();
        w.roomR.acousticFilters.clear();
        const std::string res = measure(w, "left", true);
        const std::vector<double> fr = jsonArr(res, "freqs");
        CHECK(!res.empty() && jsonNum(res, "recommended_subsonic_hz") == 0.0 && !fr.empty() &&
              jsonNum(res, "speaker_low_cutoff_hz") <= fr.front() + 1e-3,
              "sík hangfal (az alsó pont a rács alja, %.1f Hz): recommended_subsonic_hz 0", fr.empty() ? 0.0 : fr.front());
    }
    {   // „both”: a kisebbik alsó pont számít
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters = { { 3, 110.0f, +12.0f, 0.71f } };
        w.roomR.acousticFilters = { { 3, 50.0f, +12.0f, 0.71f } };
        const std::string res = measure(w, "both", true);
        const double fl = jsonNum(res, "speaker_low_cutoff_left_hz"), fr6 = jsonNum(res, "speaker_low_cutoff_right_hz");
        const double favg = jsonNum(res, "speaker_low_cutoff_hz"), snr = jsonNum(res, "snr_db");
        const std::vector<double> fr = jsonArr(res, "freqs");
        const double rec = jsonNum(res, "recommended_subsonic_hz");
        const int want = fr.empty() ? -1 : recommendSubsonicHz(std::min({ fl, fr6, favg }), snr, fr.front());
        const int wantLeft = fr.empty() ? -1 : recommendSubsonicHz(fl, snr, fr.front());
        std::printf("   -> both: bal f6 %.1f, jobb %.1f, átlag %.1f Hz -> javaslat %.0f Hz (a balból %d lenne)\n",
                    fl, fr6, favg, rec, wantLeft);
        CHECK(!res.empty() && fl > fr6 && rec > 0 && static_cast<int>(rec) == want && want < wantLeft,
              "both: bal f6 %.1f, jobb %.1f, átlag %.1f Hz -> javaslat %.0f (a kisebbikből: %d; a balból %d lenne)",
              fl, fr6, favg, rec, want, wantLeft);
    }
}

// ---- Basszus-összhang L0: bal–jobb páros közös időalapon (bass_pair.hpp, MeasurementSession::bassPairs) ----

/** Független, egyszerű DFT (a vizsgált kódtól külön): Σ x[n]·e^{−j2πfn/sr}, a 0. mintára vonatkoztatva. */
static std::complex<double> plainDft(const std::vector<float>& x, double f, double sr) {
    std::complex<double> acc(0.0, 0.0);
    for (size_t n = 0; n < x.size(); ++n) {
        const double a = -2.0 * M_PI * f * static_cast<double>(n) / sr;
        acc += static_cast<double>(x[n]) * std::complex<double>(std::cos(a), std::sin(a));
    }
    return acc;
}

static void testL0BassPair() {
    std::printf("[L0] Basszus-összhang: bal–jobb páros közös időalapon\n");

    // 1. A függvény önmagában, analitikus esettel: bal = δ a 480. mintán, jobb = −0,5·δ a 300. mintán (a saját csúcsa),
    //    a jobb 2 ms-mal később érkezik → H_R / H_L = −0,5 · e^{−jω·96} minden frekvencián.
    {
        std::vector<float> l(4800, 0.0f), r(4800, 0.0f);
        l[480] = 1.0f;
        r[300] = -0.5f;
        const BassPair p = computeBassPair(l, 480.0, r, 300.0, 2.0, 48000);
        CHECK(p.ok && p.freq.size() == 112 && p.hL.size() == 112 && p.hR.size() == 112,
              "1.1 a rács 10–250 Hz, 1/24 oktáv: 112 pont (%zu)", p.freq.size());
        double maxMag = 0.0, maxPh = 0.0;
        for (size_t i = 0; i < p.freq.size(); ++i) {
            const double w = 2.0 * M_PI * p.freq[i] / 48000.0;
            const std::complex<double> want = -0.5 * std::polar(1.0, -w * 96.0);
            const std::complex<double> got = p.hR[i] / p.hL[i];
            maxMag = std::max(maxMag, std::fabs(20.0 * std::log10(std::abs(got) / std::abs(want))));
            maxPh = std::max(maxPh, std::fabs(wrapDeg(std::arg(got / want) * 180.0 / M_PI)));
            maxMag = std::max(maxMag, std::fabs(20.0 * std::log10(std::abs(p.hL[i]))));   // |H_L| = 1 (0 dB)
        }
        CHECK(maxMag < 1e-6 && maxPh < 1e-6, "1.2 analitikus arány: %.2e dB, %.2e fok", maxMag, maxPh);

        // Rossz bemenetek: megnevezett hiba, nincs csendes siker
        CHECK(computeBassPair({}, 0.0, r, 300.0, 2.0, 48000).error == "NO_IR", "1.3 üres bal IR: NO_IR");
        CHECK(computeBassPair(l, 5000.0, r, 300.0, 2.0, 48000).error == "NO_IR", "1.4 a csúcs az IR-en kívül: NO_IR");
        CHECK(computeBassPair(l, 480.0, r, 300.0, NAN, 48000).error == "BAD_PARAMS", "1.5 NaN késés: BAD_PARAMS");
        CHECK(computeBassPair(l, 480.0, r, 300.0, 2.0, 0).error == "BAD_PARAMS", "1.6 0 Hz mintavétel: BAD_PARAMS");
        CHECK(computeBassPair(l, 480.0, r, 300.0, 2.0, 400).error == "BAD_PARAMS", "1.7 fMax a Nyquist fölött: BAD_PARAMS");

        // Mikrofon-kalibráció: mindkét csatornán ugyanannyi (az arány nem változik), az amplitúdó a kalibrációval csökken
        const std::vector<FreqPoint> cal = { { 10.0f, 3.0f, 0.0f }, { 1000.0f, 3.0f, 0.0f } };
        const BassPair pc = computeBassPair(l, 480.0, r, 300.0, 2.0, 48000, cal);
        CHECK(pc.ok && std::fabs(20.0 * std::log10(std::abs(pc.hL[50])) + 3.0) < 1e-4 &&
                  std::abs(pc.hR[50] / pc.hL[50] - p.hR[50] / p.hL[50]) < 1e-9,
              "1.8 kalibráció: −3 dB mindkét csatornán, az arány változatlan");
    }

    // 2. A valódi „both” mérésen át (MeasurementSession, álmikrofon, szintetikus szoba). A bal és a jobb hangszóró
    //    különböző késéssel (3,0 / 6,7 ms), fordított jobb polaritással és eltérő szinttel szól. A mért páros H_R/H_L
    //    aránya egyezzen a szoba valódi arányával: a közös rendszerkésés és a mérőút saját átvitele (G) mindkét
    //    csatornán azonos, ezért az arányból kiesik. Ugyanígy a bal+jobb összeg is a valódi összeg × G.
    //    A mérőút G-je (L0b): az L0-ban sík szobán is kb. 2 dB-es hullámzás volt 20–250 Hz-en; oka a dekonvolvált IR
    //    csúcs előtti részének levágása (10 ms) és a rövid sweep sávszéle. A hosszabb elő-résszel (deconvPreMs) 40 Hz
    //    fölött ±0,07 dB; a maradék 28–32 Hz-en van (2.4a ellenőrzi).
    auto runBoth = [](bool modes, double& maxMag, double& maxPh, double& sumErr, int& pidOut,
                      std::unique_ptr<MeasurementSession>& keep, std::unique_ptr<FakeWorld>& keepW, double& gRipple,
                      float sweepSec) {
        keepW = std::make_unique<FakeWorld>();
        FakeWorld& w = *keepW;
        w.roomL.delayMs = 3.0f;
        w.roomR.delayMs = 6.7f;             // 321,6 → 322 minta: a különbség 178 minta (3,708 ms)
        w.roomR.invertPolarity = true;
        w.gainR = 0.7f;                     // −3,1 dB
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters.clear();
        w.roomR.acousticFilters.clear();
        if (modes) {
            w.roomL.acousticFilters = { { 1, 45.0f, 6.0f, 5.0f }, { 1, 120.0f, -5.0f, 3.0f } };
            w.roomR.acousticFilters = { { 1, 63.0f, 8.0f, 4.0f }, { 1, 95.0f, -8.0f, 4.0f } };
        }
        keep = std::make_unique<MeasurementSession>(fakeDeps(w));
        MeasurementSession& s = *keep;
        MeasureConfig cfg;
        cfg.durationSec = sweepSec;
        cfg.channel = "both";
        cfg.targetType = "flat";
        cfg.keepIr = true;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "2.1 both mérés keepIr-rel (%s)", err.c_str());
        const std::string res = waitFor(w, s, "measurement_result", 20.0);
        CHECK(!res.empty(), "2.2 both eredmény érkezett");
        pidOut = static_cast<int>(jsonNum(res.substr(res.find("\"points\":[")), "id"));
        const auto pairs = s.bassPairs({}, {});
        CHECK(pairs.size() == 1 && pairs[0].pointId == pidOut && pairs[0].pair.ok, "2.3 a pont párosa elkészült (%s)",
              pairs.empty() ? "nincs" : pairs[0].pair.error.c_str());
        const BassPair& p = pairs[0].pair;
        // A szoba valódi átvitele csatornánként: egységimpulzus a szimulátoron át, a gain-nel, független DFT-vel
        std::vector<float> imp(48000, 0.0f);
        imp[0] = 1.0f;
        std::vector<float> tL = w.roomL.simulateResponse(imp, 48000), tR = w.roomR.simulateResponse(imp, 48000);
        for (auto& v : tL) v *= w.gainL;
        for (auto& v : tR) v *= w.gainR;
        maxMag = maxPh = sumErr = 0.0;
        double gLo = 1e9, gHi = -1e9;
        for (size_t i = 0; i < p.freq.size(); ++i) {
            const double f = p.freq[i];
            if (f < 20.0) continue;   // a mérés kiértékelt sávja 20 Hz-től
            const std::complex<double> TL = plainDft(tL, f, 48000.0), TR = plainDft(tR, f, 48000.0);
            if (f >= 25.0) {   // a mérőút saját átvitele (G = H_L / T_L) 25–250 Hz-en
                const double gDb = 20.0 * std::log10(std::abs(p.hL[i] / TL));
                gLo = std::min(gLo, gDb);
                gHi = std::max(gHi, gDb);
            }
            const std::complex<double> ratio = (p.hR[i] / p.hL[i]) / (TR / TL);
            maxMag = std::max(maxMag, std::fabs(20.0 * std::log10(std::abs(ratio))));
            maxPh = std::max(maxPh, std::fabs(wrapDeg(std::arg(ratio) * 180.0 / M_PI)));
            // Az összeg a G-hez (= H_L/T_L) mérve; a mély kioltásnál (az összeg ≥ 10 dB-lel a nagyobbik csatorna
            // alatt) a kis arányhiba felnagyítódik, ott nem vizsgáljuk
            const double big = std::max(std::abs(TL), std::abs(TR));
            if (std::abs(TL + TR) < big * 0.316) continue;
            const std::complex<double> G = p.hL[i] / TL;
            sumErr = std::max(sumErr, std::fabs(20.0 * std::log10(std::abs((p.hL[i] + p.hR[i]) / ((TL + TR) * G)))));
        }
        gRipple = gHi - gLo;
    };

    double mm = 0.0, mp = 0.0, se = 0.0, gr = 0.0;
    int pid = 0;
    std::unique_ptr<MeasurementSession> sp;
    std::unique_ptr<FakeWorld> wp;
    // 2a. Módus nélküli szoba: a páros időalapja és polaritása pontos (a hiba a számábrázolás nagyságrendje)
    runBoth(false, mm, mp, se, pid, sp, wp, gr, 1.0f);
    std::printf("   -> sík szoba, 20–250 Hz: H_R/H_L eltérés max %.4f dB, %.3f fok; az összeg G-hez mérve %.4f dB; "
                "G hullámzása 25–250 Hz-en (csúcstól csúcsig) %.3f dB\n", mm, mp, se, gr);
    CHECK(mm < 0.02 && mp < 0.2 && se < 0.02, "2.4 sík szoba: a bal–jobb arány és az összeg pontos (%.4f dB, %.3f fok, %.4f dB)",
          mm, mp, se);
    // 2.4a A mérőút G-je 25–250 Hz-en. Mérve (2026-12-21): 40 Hz fölött ±0,07 dB-en belül; a maradék egy keskeny
    //      eltérés 28–32 Hz-en (a szintetikus mérőút sávszéle), csúcstól csúcsig 3 s-nál 0,57 dB, 1 s-nál 0,91 dB.
    //      L0-ban (10 ms-os elő-rész) 1 s-nál kb. 2 dB volt. A bal és a jobb csatornát ugyanaz a G terheli, így a
    //      H_R/H_L arányt nem torzítja (2.4).
    {
        double m3 = 0.0, p3 = 0.0, s3 = 0.0, g3 = 0.0;
        int pid3 = 0;
        std::unique_ptr<MeasurementSession> sp3;
        std::unique_ptr<FakeWorld> wp3;
        runBoth(false, m3, p3, s3, pid3, sp3, wp3, g3, 3.0f);
        std::printf("   -> sík szoba, 3 s-os sweep: G hullámzása 25–250 Hz-en (csúcstól csúcsig) %.3f dB\n", g3);
        CHECK(g3 < 0.8 && gr < 1.2, "2.4a a mérőút G-je 25–250 Hz-en: 3 s-nál %.3f dB (< 0,8), 1 s-nál %.3f dB (< 1,2)", g3, gr);
    }
    // 2b. Eltérő módusok a két csatornán: a mérőút a módusos válaszon kis maradékot hagy. L0-ban 0,27 dB és 2,2 fok
    //     volt (10 ms-os elő-rész); a hosszabb elő-résszel (L0b) 0,06 dB és 0,4 fok. A tűrés ennek kb. 2,5-szerese.
    runBoth(true, mm, mp, se, pid, sp, wp, gr, 1.0f);
    std::printf("   -> módusos szoba, 20–250 Hz: H_R/H_L eltérés max %.3f dB, %.2f fok; az összeg G-hez mérve %.3f dB\n", mm, mp, se);
    CHECK(mm < 0.15 && mp < 1.0 && se < 0.15, "2.5 módusos szoba: a bal–jobb arány és az összeg (%.3f dB, %.2f fok, %.3f dB)",
          mm, mp, se);
    MeasurementSession& s = *sp;
    FakeWorld& w = *wp;
    std::string err;
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.targetType = "flat";
    cfg.keepIr = true;

    // 3. Külön mért bal pont (nem „both”): nincs ismert érkezési különbség → megnevezett hiba
    MeasureConfig cl = cfg;
    cl.channel = "left";
    CHECK(s.startMeasurement(cl, "mic1", err, true), "3.1 bal mérés hozzáfűzve (%s)", err.c_str());
    CHECK(waitPosts(w, "\"type\":\"measurement_result\"", 2, 20.0) >= 2, "3.2 bal eredmény érkezett");
    const auto pairs2 = s.bassPairs({}, {});
    CHECK(pairs2.size() == 2 && pairs2[0].pair.ok && !pairs2[1].pair.ok && pairs2[1].pair.error == "NOT_BOTH",
          "3.3 a csak bal pont: NOT_BOTH");
    CHECK(s.bassPairs({ pid }, {}).size() == 1, "3.4 azonosító szerinti szűrés");
}

// ============================================================ L1: basszus-összhang optimalizáló
namespace l1 {

// Szintetikus módusos szoba: 2 hangszóró, 5 pont a hallgatóhely körül, módusok 40 / 63 / 95 / 140 Hz-en.
// H_c,m(f) = [közvetlen hang + Σ_n A·φ_n(forrás)·φ_n(pont)·rezonancia_n(f)] · a hangszóró 35 Hz-es felüláteresztője.
// φ_n(p) = cos(2π f_n p_tengely / 343): a módus alakja a tengelye mentén. A 63 és a 140 Hz-es (y irányú) módusnál a két
// hangszóró ellentétes fázisban gerjeszt, így az „együtt” összegben ott kioltás / erősítés a pontok szerint változik.
struct Mode { double f, q; int axis; };
static const Mode kModes[4] = { { 40.0, 6.0, 0 }, { 63.0, 7.0, 1 }, { 95.0, 8.0, 0 }, { 140.0, 9.0, 1 } };
static const double kSpk[2][2] = { { 0.5, 0.8 }, { 0.5, 2.8 } };
static const double kPts[5][2] = { { 3.2, 1.8 }, { 3.5, 1.8 }, { 2.9, 1.8 }, { 3.2, 2.1 }, { 3.2, 1.5 } };

static std::complex<double> roomH(int c, int m, double f) {
    using C = std::complex<double>;
    const double w = 2.0 * M_PI * f;
    auto dist = [](const double* a, const double* b) {
        const double dx = a[0] - b[0], dy = a[1] - b[1];
        return std::sqrt(dx * dx + dy * dy + 0.25);
    };
    const double dc = dist(kSpk[c], kPts[m]), dl = dist(kSpk[0], kPts[m]);
    C h = std::polar(1.0 / dc, -w * (dc - dl) / 343.0);
    for (const Mode& md : kModes) {
        const double phs = std::cos(2.0 * M_PI * md.f * kSpk[c][md.axis] / 343.0);
        const double phr = std::cos(2.0 * M_PI * md.f * kPts[m][md.axis] / 343.0);
        const double x = f / md.f;
        const C res = C(0.0, x / md.q) / C(1.0 - x * x, x / md.q);
        h += 1.2 * phs * phr * res;
    }
    const double x = f / 35.0;
    const C hp = C(-x * x, 0.0) / C(1.0 - x * x, x / 0.7071);
    return h * hp;
}

static std::vector<BassPair> roomPairs() {
    std::vector<BassPair> v;
    const int count = static_cast<int>(std::floor(std::log2(kBassPairFMaxHz / kBassPairFMinHz) * kBassPairPpo + 1e-9)) + 1;
    for (int m = 0; m < 5; ++m) {
        BassPair p;
        p.ok = true;
        for (int i = 0; i < count; ++i) {
            const double f = kBassPairFMinHz * std::pow(2.0, static_cast<double>(i) / kBassPairPpo);
            p.freq.push_back(f);
            p.hL.push_back(roomH(0, m, f));
            p.hR.push_back(roomH(1, m, f));
        }
        v.push_back(p);
    }
    return v;
}

/** Egy szinuszos jel amplitúdója DFT-vel a [from, to) szakaszon (egész számú periódusra vágva). */
static double toneAmplitude(const std::vector<float>& x, double f, double sr, size_t from, size_t to) {
    const double per = sr / f;
    const size_t n = static_cast<size_t>(std::floor((to - from) / per) * per);
    std::complex<double> acc(0.0, 0.0);
    for (size_t i = 0; i < n; ++i) acc += static_cast<double>(x[from + i]) * std::polar(1.0, -2.0 * M_PI * f * (from + i) / sr);
    return 2.0 * std::abs(acc) / static_cast<double>(n);
}

static ee_analyzer::ParamData eqParams(const std::vector<AutoEqBand>& l, const std::vector<AutoEqBand>& r, int eqMode,
                                       int decramp = 0) {
    using namespace ee_analyzer;
    ParamData d = transparentParams();
    d.set(kFlagEq, true);
    d.eqMode = eqMode;
    d.eqDecramp = decramp;
    auto put = [](EqBandPod* arr, uint32_t& n, const std::vector<AutoEqBand>& bs) {
        n = static_cast<uint32_t>(bs.size());
        for (size_t i = 0; i < bs.size(); ++i) {
            arr[i] = EqBandPod{};
            arr[i].type = bs[i].type;
            arr[i].mode = static_cast<int32_t>(EqFilterMode::RlcBt);
            arr[i].slope = 0;
            arr[i].freq = bs[i].freq;
            arr[i].gainDb = bs[i].gainDb;
            arr[i].q = bs[i].q;
        }
    };
    put(d.bands, d.numBands, l);
    if (!r.empty()) {
        d.eqSplit = 1;
        put(d.bandsR, d.numBandsR, r);
    }
    return d;
}

/** A motor EQ-jának impulzusválasza (mindkét csatornán impulzus), n mintára. */
static void engineImpulse(const ee_analyzer::ParamData& d, uint32_t sr, size_t n, std::vector<float>& L, std::vector<float>& R,
                          size_t& latency) {
    ee_analyzer::ee::Equalizer eq;
    eq.prepare(sr);
    eq.setSampleRate(sr);
    eq.update(d);
    L.assign(n, 0.0f);
    R.assign(n, 0.0f);
    L[0] = R[0] = 1.0f;
    for (size_t off = 0; off < n; off += 512) eq.process(L.data() + off, R.data() + off, std::min<size_t>(512, n - off));
    latency = eq.latency();
}

static std::complex<double> dftAtDelay(const std::vector<float>& y, double f, double sr, double delay) {
    std::complex<double> acc(0.0, 0.0);
    for (size_t i = 0; i < y.size(); ++i) acc += static_cast<double>(y[i]) * std::polar(1.0, -2.0 * M_PI * f * (i - delay) / sr);
    return acc;
}

} // namespace l1

/**
 * Basszus-összhang L4: összeg-mérés ("sum") a valódi MeasurementSession-nel. Verify nélkül nem indul (BAD_PARAMS); verify
 * mellett ugyanaz a sweep egyszerre szól a két csatornán, csatornánként az egycsatornás mérés szintje −6 dB-lel
 * (a két koherens hangszóró összege így nem hangosabb); a pont ellenőrző pont ("mono" IR-rel), a finomítás kimarad.
 */
static void testL4SumMeasure() {
    std::printf("\n[L4] Összeg-mérés: verify-kapu, egyszerre szóló, −6 dB-es csatornák, finomítás nélkül\n");
    FakeWorld w;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    SessionDeps deps = fakeDeps(w);
    deps.warmup = false;
    deps.chainEq = [] { ChainEq c; c.eqOn = true; return c; };
    MeasurementSession s(std::move(deps));
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.targetType = "flat";
    cfg.keepIr = true;
    std::string err;
    auto clearPosts = [&w] { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
    auto peakOf = [](const std::vector<float>& x) { float p = 0.0f; for (float v : x) p = std::max(p, std::fabs(v)); return p; };
    auto firstNonZero = [](const std::vector<float>& x) { size_t i = 0; while (i < x.size() && x[i] == 0.0f) ++i; return i; };

    cfg.channel = "sum";
    CHECK(!s.startMeasurement(cfg, "mic1", err, false, true) && err == "NO_POINTS",
          "L4.1 korrekció nélküli pont nélkül az összeg-mérés sem indul (%s)", err.c_str());
    err.clear();
    CHECK(!s.startMeasurement(cfg, "mic1", err, false, false) && err == "BAD_PARAMS" && !s.busy(),
          "L4.2 verify nélkül BAD_PARAMS, nincs mérés (%s)", err.c_str());

    cfg.channel = "left";
    clearPosts();
    CHECK(s.startMeasurement(cfg, "mic1", err, false, false), "L4.3 bal mérés indul (%s)", err.c_str());
    CHECK(!waitFor(w, s, "measurement_result", 20.0).empty(), "L4.3 bal eredmény");
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    float pkSingle = 0.0f;
    { std::lock_guard<std::mutex> lk(w.mu); pkSingle = peakOf(w.playedL); }

    cfg.channel = "sum";
    clearPosts();
    CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "L4.4 összeg-mérés indul (%s)", err.c_str());
    const std::string r = waitFor(w, s, "measurement_result", 20.0);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    float pkL = 0.0f, pkR = 0.0f;
    size_t f0L = 0, f0R = 0;
    {
        std::lock_guard<std::mutex> lk(w.mu);
        pkL = peakOf(w.playedL);
        pkR = peakOf(w.playedR);
        f0L = firstNonZero(w.playedL);
        f0R = firstNonZero(w.playedR);
    }
    const double relL = 20.0 * std::log10(std::max(1e-9f, pkL) / pkSingle);
    const double relR = 20.0 * std::log10(std::max(1e-9f, pkR) / pkSingle);
    std::printf("   -> csúcs: egycsatornás %.4f; összeg-mérés bal %.4f (%+.2f dB), jobb %.4f (%+.2f dB); kezdet %zu / %zu\n",
                pkSingle, pkL, relL, pkR, relR, f0L, f0R);
    CHECK(pkSingle > 0.0f && relL <= -6.0 + 0.05 && relR <= -6.0 + 0.05 && relL >= -6.5 && relR >= -6.5,
          "L4.5 csatornánkénti csúcs <= az egycsatornás - 6 dB (bal %+.2f, jobb %+.2f dB)", relL, relR);
    CHECK(f0L == f0R && f0L < w.playedL.size(), "L4.6 a két csatorna egyszerre indul (%zu = %zu)", f0L, f0R);
    CHECK(r.find("\"channel\":\"sum\"") != std::string::npos && r.find("\"verify_point_count\":1") != std::string::npos &&
              r.find("\"point_count\":1") != std::string::npos,
          "L4.7 ellenőrző pont (a nyers pontok száma 1 maradt)");
    CHECK(r.find("\"refine_stop_reason\":\"channel_mismatch\"") != std::string::npos && r.find("\"refine_bands\"") == std::string::npos,
          "L4.8 a finomító kör kimarad: channel_mismatch");
    CHECK(s.verifyPointCount() == 1 && s.pointCount() == 1, "L4.9 1 ellenőrző és 1 nyers pont");
}

/**
 * W1: a szobakorrekció javaslata ugyanazzal a harangképlettel számol, amit a motor megszólaltat. Minden összevetés a
 * motor valódi EQ-jának válaszával (ee::Equalizer::response) történik, nem a számolás saját képletével.
 */
static void testW1EngineFormula() {
    std::printf("[W1] A javaslat görbéje = a motor EQ-jának válasza (ee::Equalizer::response)\n");
    using namespace l1;
    namespace eea = ee_analyzer;
    std::vector<float> fr;
    for (int i = 0; i < 240; ++i) fr.push_back(static_cast<float>(20.0 * std::pow(1000.0, i / 239.0)));
    auto engineDb = [&](const std::vector<AutoEqBand>& bs, uint32_t sr) {
        std::vector<float> mag(fr.size(), 0.0f), ph(fr.size());
        if (!bs.empty()) eea::ee::Equalizer::response(eqParams(bs, {}, 0), sr, fr.data(), fr.size(), mag.data(), ph.data());
        return mag;
    };
    auto modelDb = [&](const std::vector<AutoEqBand>& bs, size_t i, double fs) {
        float s = 0.0f;
        for (const auto& b : bs) s += evalFilterDb(b, fr[i], fs);
        return s;
    };
    constexpr double kTolDb = 0.05;

    // 1. Egyedi harangok: keskeny és széles, −24 .. +6 dB, a hallható sáv elejétől a Nyquist közeléig
    for (uint32_t sr : { 48000u, 96000u }) {
        double worst = 0.0, rbjWorst12 = 0.0;
        for (float f0 : { 30.0f, 60.0f, 200.0f, 1000.0f, 12000.0f })
            for (float g : { -24.0f, -12.0f, -6.0f, -3.0f, 3.0f, 6.0f })
                for (float q : { 0.3f, 0.7f, 1.0f, 2.0f, 4.0f, 10.0f }) {
                    const std::vector<AutoEqBand> bs = { { 1, f0, g, q } };
                    const auto e = engineDb(bs, sr);
                    for (size_t i = 0; i < fr.size(); ++i) {
                        worst = std::max(worst, static_cast<double>(std::fabs(modelDb(bs, i, sr) - e[i])));
                        if (g == -12.0f && f0 < 1000.0f)
                            rbjWorst12 = std::max(rbjWorst12, static_cast<double>(std::fabs(evalRbjBellDb(bs[0], fr[i]) - e[i])));
                    }
                }
        std::printf("   -> egyedi harangok, %u Hz: legnagyobb eltérés %.4f dB (a régi, RBJ képlettel -12 dB-nél %.2f dB volt)\n",
                    sr, worst, rbjWorst12);
        CHECK(worst <= kTolDb, "W1.1 evalFilterDb = a motor harangja (%u Hz: %.4f dB)", sr, worst);
        CHECK(rbjWorst12 > 1.5, "W1.1 az RBJ képlet -12 dB-nél láthatóan eltér, a próba érzékeny (%.2f dB)", rbjWorst12);
    }

    // 2. A Q átszámítása: a motor az átszámított Q-val pontosan a kívánt (RBJ szerinti) alakot szólaltatja meg
    {
        double worst = 0.0;
        for (float g : { -15.0f, -12.0f, -6.0f, -1.0f, 3.0f })
            for (float q : { 0.5f, 1.0f, 3.0f, 8.0f }) {
                const AutoEqBand shape{ 1, 80.0f, g, q };
                AutoEqBand b = shape;
                b.q = static_cast<float>(bellQRbjToEngine(q, g));
                CHECK(std::fabs(bellQEngineToRbj(b.q, g) - q) < 1e-4, "W1.2 az átszámítás megfordítható (%.1f dB, Q %.1f)", g, q);
                const auto e = engineDb({ b }, 48000);
                for (size_t i = 0; i < fr.size() && fr[i] < 1000.0f; ++i)
                    worst = std::max(worst, static_cast<double>(std::fabs(evalRbjBellDb(shape, fr[i]) - e[i])));
            }
        std::printf("   -> átszámított Q-val a motor a kívánt alakot adja: legnagyobb eltérés %.4f dB\n", worst);
        CHECK(worst <= kTolDb, "W1.2 bellQRbjToEngine: a megszólaló alak a kívánt (%.4f dB)", worst);
    }

    // 3. Teljes javaslatok szintetikus szobákra (a mérés útján: „Változó” simítás, finalize)
    struct Room { const char* name; std::vector<AutoEqBand> filters; double maxRms; };   // maxRms: 30–500 Hz, 0 = nem vizsgált
    const std::vector<Room> rooms = {
        { "SyntheticRoom alap", SyntheticRoom{}.acousticFilters, 0.0 },
        { "60 Hz +8 Q4", { { 1, 60.0f, 8.0f, 4.0f } }, 0.15 },
        { "50 Hz +12 Q4", { { 1, 50.0f, 12.0f, 4.0f } }, 0.25 },
        { "45 Hz +12 Q8 (keskeny)", { { 1, 45.0f, 12.0f, 8.0f } }, 0.6 },
        { "70 Hz +12 Q1 (széles)", { { 1, 70.0f, 12.0f, 1.0f } }, 0.2 },
        { "38/62/110 Hz módusok", { { 1, 38.0f, 12.0f, 6.0f }, { 1, 62.0f, 9.0f, 5.0f }, { 1, 82.0f, -6.0f, 3.0f }, { 1, 110.0f, 7.0f, 4.0f } }, 0.0 },
        { "100 Hz -6 Q0,9 (emelés)", { { 1, 100.0f, -6.0f, 0.9f } }, 0.0 },
        { "magas völgyek (emelés)", { { 1, 9000.0f, -4.0f, 0.8f }, { 1, 17000.0f, -5.0f, 0.8f } }, 0.0 },
    };
    for (const auto& room : rooms) {
        MeasurementManager mgr;
        MeasureConfig cfg;
        cfg.targetType = "flat";
        cfg.smoothingFraction = -1;
        MeasureResult res;
        for (float f : fr) {
            float v = 0.0f;
            for (const auto& b : room.filters) v += roomFilterDb(b, f);
            res.rawResponse.push_back({ f, v, 0.0f });
        }
        res.smoothedResponse = smoothSpectrum(res.rawResponse, cfg.smoothingFraction);
        mgr.finalize(cfg, res);
        const auto& bands = res.correctionBands;
        CHECK(!bands.empty(), "W1.3 %s: van javaslat", room.name);

        const auto e48 = engineDb(bands, 48000), e96 = engineDb(bands, 96000);
        double d48 = 0.0, d96 = 0.0, bass96 = 0.0, ss = 0.0;
        int cnt = 0;
        for (size_t i = 0; i < fr.size(); ++i) {
            const float m48 = modelDb(bands, i, 48000.0);
            d48 = std::max(d48, static_cast<double>(std::fabs(m48 - e48[i])));
            d96 = std::max(d96, static_cast<double>(std::fabs(modelDb(bands, i, 96000.0) - e96[i])));
            if (fr[i] <= 500.0f) {
                float s48 = 0.0f, s96 = 0.0f;   // a mély sávok a mintavételtől függetlenek
                for (const auto& b : bands)
                    if (b.freq <= 500.0f) { s48 += evalFilterDb(b, fr[i]); s96 += evalFilterDb(b, fr[i], 96000.0); }
                bass96 = std::max(bass96, static_cast<double>(std::fabs(s48 - s96)));
                if (fr[i] >= 30.0f) {
                    const double r = res.smoothedResponse[i].magDb + e48[i];
                    ss += r * r;
                    ++cnt;
                }
            }
        }
        const double rms = std::sqrt(ss / cnt);
        std::printf("   -> %-24s %zu sáv: javaslat–motor 48 kHz %.4f dB, 96 kHz %.4f dB; maradék (motorral) %.2f dB\n", room.name,
                    bands.size(), d48, d96, rms);
        CHECK(d48 <= kTolDb && d96 <= kTolDb, "W1.3 %s: a javaslat görbéje = a motoré (%.4f / %.4f dB)", room.name, d48, d96);
        CHECK(bass96 <= kTolDb, "W1.3 %s: 500 Hz alatt a 48 kHz-es számítás 96 kHz-en is érvényes (%.4f dB)", room.name, bass96);
        if (room.maxRms > 0.0)
            CHECK(rms < room.maxRms, "W1.3 %s: a megszólaló maradék kicsi (%.3f dB)", room.name, rms);

        // A mai korlátok a megszólaló görbére, a motor minden mintavételén: emelés és a hozzá adott előerősítés
        for (uint32_t sr : { 44100u, 48000u, 96000u, 192000u, 384000u }) {
            const auto e = engineDb(bands, sr);
            const float up = *std::max_element(e.begin(), e.end());
            CHECK(up <= cfg.maxBoostDb + 0.02f, "W1.4 %s: %u Hz-en az összegzett emelés legfeljebb %.1f dB (%.3f)", room.name, sr,
                  cfg.maxBoostDb, up);
            CHECK(res.recommendedPreampDb <= -up + 0.03f, "W1.4 %s: %u Hz-en az előerősítés fedezi az emelést (%.2f / %.3f)",
                  room.name, sr, res.recommendedPreampDb, up);
        }
        const AutoEqLimits lim{};
        for (const auto& b : bands) {
            const float qMax = b.freq > lim.fullCorrectionMaxHz ? lim.highMaxQ
                               : b.gainDb > 0.0f                ? lim.maxBoostQ
                               : b.freq > lim.modalMaxHz        ? lim.aboveModalMaxQ
                                                                : lim.maxCutQ;
            CHECK(b.q <= qMax + 1e-4f && b.q >= 0.0f, "W1.4 %s: a kiadott Q a korlátok között (%.1f Hz Q %.2f)", room.name, b.freq, b.q);
        }
    }

    // 4. Finomító kör: a csillapított új sáv ugyanolyan széles, mint a javasolt (a Q-t a mintakeresés igazítja)
    {
        const std::vector<FreqPoint> flat = u2Curve({});
        const auto ver = u2Curve({ { 1, 80.0f, 12.0f, 3.0f } });
        const AutoEqLimits lim{};
        const AutoEqResult one = calculateAutoEq(ver, flat, 1, 3.0f, -24.0f, lim);
        const RefineResult r = refineEq(ver, flat, {}, 20.0f, 1, 3.0f, -24.0f, lim);
        CHECK(one.bands.size() == 1 && r.added == 1 && r.bands.size() == 1, "W1.5 egy új sáv");
        const double shape0 = bellQEngineToRbj(one.bands[0].q, one.bands[0].gainDb);
        const double shape1 = bellQEngineToRbj(r.bands[0].q, r.bands[0].gainDb);
        std::printf("   -> finomítás: javasolt %+.2f dB Q %.2f (alak-Q %.2f), csillapítva %+.2f dB Q %.2f (alak-Q %.2f)\n",
                    one.bands[0].gainDb, one.bands[0].q, shape0, r.bands[0].gainDb, r.bands[0].q, shape1);
        // A mintakeresés a skálázott célhoz illeszt (kisebb erősítésnél a görbe alakja kissé más), ezért 10 % tűrés
        CHECK(std::fabs(shape1 / shape0 - 1.0) < 0.10, "W1.5 a csillapított sáv szélessége a javasolté (%.2f / %.2f)", shape1, shape0);
    }

    // 5. Útonkénti EQ (keresztváltó): RBJ harang. A híd az átszámított Q-t adja át; a két görbe azonos
    {
        const AutoEqBand b{ 1, 80.0f, -12.0f, 4.0f };
        eea::multiout::Biquad bq;
        bq.eqBand(1, b.freq, b.gainDb, bellQEngineToRbj(b.q, b.gainDb), 48000.0);
        const auto e = engineDb({ b }, 48000);
        double worst = 0.0;
        for (size_t i = 0; i < fr.size(); ++i)
            worst = std::max(worst, std::fabs(20.0 * std::log10(std::abs(bq.eval(fr[i], 48000.0))) - e[i]));
        std::printf("   -> útonkénti EQ az átszámított Q-val: legnagyobb eltérés a fő EQ-tól %.4f dB\n", worst);
        CHECK(worst <= kTolDb, "W1.6 az útonkénti EQ az átszámított Q-val a fő EQ görbéjét adja (%.4f dB)", worst);
    }

    // 6. Tájékoztató: a polcok közelítő képlete nem a motoré (a javaslat nem ad polcot)
    for (int type : { 5, 3 })
        for (float q : { 0.5f, 0.7f, 1.0f, 2.0f }) {
            const std::vector<AutoEqBand> bs = { { type, type == 5 ? 100.0f : 5000.0f, 6.0f, q } };
            const auto e = engineDb(bs, 48000);
            double worst = 0.0, at = 0.0;
            for (size_t i = 0; i < fr.size(); ++i) {
                const double d = std::fabs(modelDb(bs, i, 48000.0) - e[i]);
                if (d > worst) { worst = d; at = fr[i]; }
            }
            std::printf("   -> tájékoztató: %s polc +6 dB Q %.1f: a közelítő képlet eltérése a motortól %.2f dB (%.0f Hz-en)\n",
                        type == 5 ? "alsó" : "felső", q, worst, at);
        }
}

static void testL1BassJoint() {
    std::printf("[L1] Basszus-összhang: együttes optimalizáló (bass_joint.hpp)\n");
    using namespace l1;
    namespace eea = ee_analyzer;

    // 1. A minimálfázisú modell a motor szűrőivel számol: harang és alsó polc (RLC BT, x1), decramp nélkül és x4-gyel
    {
        const std::vector<AutoEqBand> bs = { { 1, 40.0f, 5.0f, 6.0f }, { 5, 60.0f, -4.0f, 0.7f }, { 1, 120.0f, -8.0f, 2.5f } };
        for (int dec : { 0, 3 }) {
            const eea::ParamData d = eqParams(bs, {}, 0, dec);
            const double fs = 48000.0 * eea::ee::Equalizer::decrampFactor(dec, 48000);
            std::vector<float> f, mag(64), ph(64);
            for (int i = 0; i < 64; ++i) f.push_back(static_cast<float>(12.0 * std::pow(2.0, i / 12.0)));
            eea::ee::Equalizer::response(d, 48000, f.data(), f.size(), mag.data(), ph.data());
            double dm = 0.0, dp = 0.0;
            for (size_t i = 0; i < f.size(); ++i) {
                std::complex<double> h(1.0, 0.0);
                for (const auto& b : bs) h *= bassBandResponse(b, fs, f[i]);
                dm = std::max(dm, std::fabs(20.0 * std::log10(std::abs(h)) - mag[i]));
                double e = std::arg(h) * 180.0 / M_PI - ph[i];
                while (e > 180.0) e -= 360.0;
                while (e < -180.0) e += 360.0;
                dp = std::max(dp, std::fabs(e));
            }
            std::printf("   -> minimálfázisú modell a motor görbéjéhez (decramp %d): max %.4f dB, %.3f fok\n", dec, dm, dp);
            CHECK(dm < 0.02 && dp < 0.2, "1.1 a szakaszok komplex átvitele = a motoré (decramp %d: %.4f dB, %.3f fok)", dec, dm, dp);
        }
        // Tájékoztató: ugyanaz a harang a motor képletével (evalFilterDb is ezzel számol) és a szokásos (RBJ) Q-val
        const AutoEqBand b{ 1, 40.0f, 6.0f, 4.0f };
        const double eng = 20.0 * std::log10(std::abs(bassBandResponse(b, 48000.0, 46.0)));
        std::printf("   -> tájékoztató: 40 Hz, +6 dB, Q 4 harang 46 Hz-en: motor %.2f dB, evalFilterDb %.2f dB, RBJ %.2f dB\n", eng,
                    evalFilterDb(b, 46.0f), evalRbjBellDb(b, 46.0f));
    }

    // 2. Mély biquad nagy mintavételen (a terv kérése: 384 kHz, 15 Hz): a modell és a motor görbéje pontos.
    //    A motor IIR-je a float együtthatók miatt mély frekvencián, nagy mintavételen pontatlan volt (a régi kódon a
    //    bassIirPrecise tartományán kívül 12,3 dB-ig). A double kaszkád (ee_dsp_lsp.cpp, DoubleIir) óta a tartományon
    //    kívül is pontos: a 2.3 ennek az őre. A bassIirPrecise korlátja (szobakorrekció) egyelőre változatlan.
    {
        double worstIn = 0.0, worstOut = 0.0;
        int nIn = 0, nOut = 0;
        for (uint32_t srr : { 48000u, 96000u, 192000u, 384000u })
            for (double ff : { 15.0, 20.0, 30.0, 40.0, 60.0 })
                for (double qq : { 1.0, 4.0, 10.0 }) {
                    const std::vector<AutoEqBand> bs = { { 1, static_cast<float>(ff), 6.0f, static_cast<float>(qq) } };
                    const eea::ParamData d = eqParams(bs, {}, 0);
                    float fq = static_cast<float>(ff), mag = 0.0f, ph = 0.0f;
                    eea::ee::Equalizer::response(d, srr, &fq, 1, &mag, &ph);
                    const double model = 20.0 * std::log10(std::abs(bassBandResponse(bs[0], srr, ff)));
                    CHECK(std::fabs(model - 6.0) < 0.01 && std::fabs(mag - 6.0) < 0.05,
                          "2.1 a modell és a motor görbéje a középfrekvencián +6 dB (%u Hz, %.0f Hz, Q %.0f: %.3f / %.3f)", srr, ff,
                          qq, model, mag);
                    eea::ee::Equalizer eq;
                    eq.prepare(srr);
                    eq.setSampleRate(srr);
                    eq.update(d);
                    const size_t n = srr * 3;
                    std::vector<float> L(n), R(n);
                    for (size_t i = 0; i < n; ++i) L[i] = R[i] = static_cast<float>(0.1 * std::sin(2.0 * M_PI * ff * i / srr));
                    for (size_t off = 0; off < n; off += 1024) eq.process(L.data() + off, R.data() + off, std::min<size_t>(1024, n - off));
                    const double err = std::fabs(20.0 * std::log10(toneAmplitude(L, ff, srr, n / 2, n) / 0.1) - 6.0);
                    if (bassIirPrecise(ff, qq, srr)) { worstIn = std::max(worstIn, err); ++nIn; }
                    else { worstOut = std::max(worstOut, err); ++nOut; }
                }
        std::printf("   -> motor IIR, +6 dB harang 15–60 Hz, Q 1/4/10, 48–384 kHz: a pontos tartományban (%d pont) max %.3f dB "
                    "eltérés; azon kívül (%d pont) max %.3f dB\n", nIn, worstIn, nOut, worstOut);
        CHECK(worstIn < 0.3 && nIn >= 35,"2.2 a pontos tartományban a motor kimenete a várt (%.3f dB, %d pont)", worstIn, nIn);
        CHECK(worstOut < 0.3 && nOut >= 15,
              "2.3 a tartományon kívül is pontos (%.3f dB, %d pont): a double IIR-kaszkád (V2) őre; a float úton itt "
              "12 dB-ig tért el", worstOut, nOut);
        CHECK(bassIirPrecise(15.0, 10.0, 48000.0) && !bassIirPrecise(15.0, 4.0, 384000.0),
              "2.4 48 kHz-en 15 Hz Q 10 pontos, 384 kHz-en 15 Hz Q 4 nem");
    }

    // 3. A lineáris fázisú modell a motor valódi FFT-kernelének nagyságmenete (48 kHz, 4096 minta)
    {
        CHECK(bassFirRankFor(44100) == static_cast<int>(eea::ee::Equalizer::firRankFor(44100)) &&
                  bassFirRankFor(48000) == static_cast<int>(eea::ee::Equalizer::firRankFor(48000)) &&
                  bassFirRankFor(96000) == static_cast<int>(eea::ee::Equalizer::firRankFor(96000)) &&
                  bassFirRankFor(192000) == static_cast<int>(eea::ee::Equalizer::firRankFor(192000)) &&
                  bassFirRankFor(384000) == static_cast<int>(eea::ee::Equalizer::firRankFor(384000)),
              "3.0 a kernel rangja = Equalizer::firRankFor");
        for (uint32_t srr : { 44100u, 48000u, 88200u, 96000u, 176400u, 192000u, 384000u })
            for (int dec = 0; dec <= 5; ++dec)
                CHECK(bassDecrampFactor(dec, srr) == static_cast<int>(eea::ee::Equalizer::decrampFactor(dec, srr)),
                      "3.0 bassDecrampFactor = Equalizer::decrampFactor (%u Hz, %d)", srr, dec);
        const std::vector<AutoEqBand> bL = { { 1, 40.0f, 6.0f, 10.0f }, { 1, 80.0f, -6.0f, 3.0f } };
        const std::vector<AutoEqBand> bR = { { 1, 63.0f, 4.0f, 5.0f }, { 5, 50.0f, -3.0f, 0.7f } };
        std::vector<float> L, R;
        size_t lat = 0;
        // A javaslat „Végig lineáris” mély sávokkal szól (K21): a modell minden sávot a kernelben számol
        eea::ParamData lin = eqParams(bL, bR, static_cast<int>(eea::EqMode::Fft));
        lin.set(eea::kFlagEqLinearBass, true);
        engineImpulse(lin, 48000, 4 * 4096, L, R, lat);
        std::vector<float> exL, exR;   // ugyanez pontos mély sávokkal: a mély, keskeny sávokat IIR számolja
        size_t exLat = 0;
        engineImpulse(eqParams(bL, bR, static_cast<int>(eea::EqMode::Fft)), 48000, 65536, exL, exR, exLat);
        BassLinearKernel kern;
        kern.build(48000.0, 12, 300.0);
        double dModel = 0.0, dIdeal = 0.0, fWorst = 0.0, exModel = 0.0, exIdeal = 0.0;
        for (double f = 20.0; f <= 250.0; f *= std::pow(2.0, 1.0 / 48.0)) {
            for (int c = 0; c < 2; ++c) {
                const auto& bs = c == 0 ? bL : bR;
                const double eng = 20.0 * std::log10(std::abs(dftAtDelay(c == 0 ? L : R, f, 48000.0, static_cast<double>(lat))));
                const double mdl = 20.0 * std::log10(std::abs(kern.response(bs, f)));
                double ideal = 0.0;
                for (const auto& b : bs) ideal += 20.0 * std::log10(std::abs(bassBandResponse(b, 48000.0, f)));
                dModel = std::max(dModel, std::fabs(eng - mdl));
                const double ex = 20.0 * std::log10(std::abs(dftAtDelay(c == 0 ? exL : exR, f, 48000.0, static_cast<double>(exLat))));
                exModel = std::max(exModel, std::fabs(ex - mdl));
                exIdeal = std::max(exIdeal, std::fabs(ex - ideal));
                if (std::fabs(eng - ideal) > dIdeal) { dIdeal = std::fabs(eng - ideal); fWorst = f; }
            }
        }
        std::printf("   -> FFT-kernel (késés %zu minta): a modell eltérése max %.4f dB; az ideális |F|-é max %.2f dB (%.1f Hz)\n",
                    lat, dModel, dIdeal, fWorst);
        CHECK(lat == 6144, "3.1 az FFT-mód késése 1,5·N = 6144 minta (%zu)", lat);
        CHECK(dModel < 0.05, "3.2 a lineáris modell a motor kernelének valódi nagyságmenete (%.4f dB)", dModel);
        CHECK(dIdeal > 1.0, "3.3 a nagy Q-jú 40 Hz-es szakasznál a kernel láthatóan eltér az ideálistól (%.2f dB)", dIdeal);
        std::printf("   -> pontos mély sávokkal a motor eltérése a lineáris modelltől max %.2f dB, a névleges görbétől %.2f dB\n",
                    exModel, exIdeal);
        CHECK(exModel > 1.0 && exIdeal < 0.3,
              "3.5 pontos mély sávokkal a motor nem ezt a modellt szólaltatja meg (%.2f dB, a névlegestől %.2f dB): a "
              "lineáris fázisú javaslathoz „Végig lineáris” beállítás kell", exModel, exIdeal);
        // A két csatorna késése azonos (külön sávokkal is): a kernel közepe mindkettőnél ugyanott van
        auto centroid = [](const std::vector<float>& y) {
            double s = 0.0, w = 0.0;
            for (size_t i = 0; i < y.size(); ++i) { s += static_cast<double>(y[i]) * y[i] * i; w += static_cast<double>(y[i]) * y[i]; }
            return s / w;
        };
        const double cL = centroid(L), cR = centroid(R);
        std::printf("   -> a kernel közepe: bal %.2f, jobb %.2f minta\n", cL, cR);
        CHECK(std::fabs(cL - cR) < 0.5 && std::fabs(cL - static_cast<double>(lat)) < 1.0,
              "3.4 lineáris fázisnál a két csatorna késése azonos (%.2f / %.2f, késés %zu)", cL, cR, lat);
        // Tájékoztató: az SPM és a FIR mód eltérése az FFT-modelltől (ezekre nincs saját modell)
        for (int mode : { static_cast<int>(eea::EqMode::Spm), static_cast<int>(eea::EqMode::Fir) }) {
            std::vector<float> L2, R2;
            size_t lat2 = 0;
            eea::ParamData d2 = eqParams(bL, {}, mode);
            d2.set(eea::kFlagEqLinearBass, true);   // FIR: minden sáv a kernelben; SPM módban nincs hatása
            engineImpulse(d2, 48000, 6 * 4096, L2, R2, lat2);
            double dd = 0.0;
            for (double f = 20.0; f <= 250.0; f *= std::pow(2.0, 1.0 / 48.0)) {
                const double eng = 20.0 * std::log10(std::abs(dftAtDelay(L2, f, 48000.0, static_cast<double>(lat2))));
                dd = std::max(dd, std::fabs(eng - 20.0 * std::log10(std::abs(kern.response(bL, f)))));
            }
            std::printf("   -> tájékoztató: %s mód eltérése az FFT-modelltől 20–250 Hz-en max %.2f dB\n",
                        mode == static_cast<int>(eea::EqMode::Spm) ? "SPM" : "FIR", dd);
        }
    }

    // 4. Hibás bemenet: megnevezett hiba, nem csendes siker
    const std::vector<BassPair> pts = roomPairs();
    {
        BassJointConfig cfg;
        CHECK(optimizeBassJoint({}, {}, cfg).error == "NO_POINTS", "4.1 üres bemenet: NO_POINTS");
        CHECK(optimizeBassJoint({ pts[0] }, {}, cfg).error == "TOO_FEW_POINTS", "4.2 egy pont: TOO_FEW_POINTS");
        std::vector<BassPair> bad = pts;
        bad[1].hR[5] = std::complex<double>(NAN, 0.0);
        CHECK(optimizeBassJoint(bad, {}, cfg).error == "BAD_POINT", "4.3 NaN: BAD_POINT");
        BassJointConfig c2 = cfg;
        c2.maxSections = 31;
        CHECK(optimizeBassJoint(pts, {}, c2).error == "BAD_PARAMS", "4.4 31 szakasz: BAD_PARAMS");
        c2 = cfg;
        c2.maxBoostDb = 9.5;
        CHECK(optimizeBassJoint(pts, {}, c2).error == "BAD_PARAMS", "4.5 +9,5 dB emelés: BAD_PARAMS");
        CHECK(optimizeBassJoint(pts, std::vector<double>(3, 0.0), cfg).error == "BAD_TARGET", "4.6 rossz célgörbe: BAD_TARGET");
    }

    // 5. A szintetikus szoba, Automatikus mód
    BassJointConfig cfg;
    cfg.subsonicHz = 25.0;
    const auto t0 = std::chrono::steady_clock::now();
    const std::clock_t c0 = std::clock();
    const BassJointResult r = optimizeBassJoint(pts, {}, cfg);
    const double cpu = static_cast<double>(std::clock() - c0) / CLOCKS_PER_SEC;
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.ok && r.minPhase.ok && r.linearPhase.ok, "5.1 az optimalizálás lefutott (%s)", r.error.c_str());
    for (const BassModelResult* mr : { &r.minPhase, &r.linearPhase }) {
        std::printf("   -> %s: együtt RMS %.2f -> %.2f dB (-%.0f %%), mind a 3 helyzet %.2f -> %.2f dB; sávok %zu + %zu; "
                    "emelés %.2f / %.2f dB; preamp %.2f dB; LOO átlag %+.2f, legrosszabb %+.2f dB (újraindítás %d, Q-határ %.1f); "
                    "LM-lépés %d\n",
                    bassPlayModeName(mr->mode), mr->rmsTogetherBeforeDb, mr->rmsTogetherAfterDb,
                    100.0 * (1.0 - mr->rmsTogetherAfterDb / mr->rmsTogetherBeforeDb), mr->rmsBeforeDb, mr->rmsDb,
                    mr->ch[0].bands.size(), mr->ch[1].bands.size(), mr->ch[0].maxBoostDb, mr->ch[1].maxBoostDb, mr->preampDb,
                    mr->looMeanChangeDb, mr->looWorstChangeDb, mr->looRestarts, mr->qMaxUsed, mr->lmIterations);
        for (int c = 0; c < 2; ++c) {
            std::printf("      %s:", c == 0 ? "bal " : "jobb");
            for (const auto& b : mr->ch[c].bands) std::printf(" [%s %.1f Hz %+.1f dB Q %.2f]", b.type == 5 ? "polc" : "harang", b.freq, b.gainDb, b.q);
            std::printf("\n");
        }
        // korlátok
        for (int c = 0; c < 2; ++c) {
            const auto& bs = mr->ch[c].bands;
            CHECK(bs.size() <= 30, "5.2 legfeljebb 30 sáv csatornánként (%zu)", bs.size());
            for (const auto& b : bs) {
                CHECK(b.q <= 10.0f + 1e-4f && b.q >= 0.5f - 1e-4f, "5.3 Q 0,5..10 (%.3f)", b.q);
                CHECK(b.gainDb <= 6.0f + 1e-4f && b.gainDb >= -15.0f - 1e-4f, "5.4 szakaszerősítés -15..+6 dB (%.2f)", b.gainDb);
            }
            double mx = -1e9, mxSub = -1e9;
            for (double f = 10.0; f <= 500.0; f *= std::pow(2.0, 1.0 / 96.0)) {
                double db = 0.0;
                for (const auto& b : bs) db += 20.0 * std::log10(std::abs(bassBandResponse(b, 48000.0, f)));
                mx = std::max(mx, db);
                if (f < cfg.subsonicHz) mxSub = std::max(mxSub, db);
            }
            CHECK(mx <= 6.0 + 0.02, "5.5 az eredő emelés legfeljebb +6 dB (%.3f dB, 1/96 oktávos rácson)", mx);
            CHECK(mxSub <= kBassSubsonicTolDb + 0.02, "5.6 a mélyvágás (25 Hz) alatt nincs emelés (%.3f dB)", mxSub);
        }
        CHECK(mr->rmsTogetherAfterDb <= 0.7 * mr->rmsTogetherBeforeDb, "5.7 az „együtt” RMS legalább 30 %%-kal csökken (%.2f -> %.2f dB)",
              mr->rmsTogetherBeforeDb, mr->rmsTogetherAfterDb);
        CHECK(mr->looPassed && mr->looWorstChangeDb <= kBassLooMaxWorseDb && mr->looBeforeDb.size() == 5,
              "5.8 a kihagyott pont legfeljebb 1,5 dB-t romlik (legrosszabb %+.2f dB)", mr->looWorstChangeDb);
        CHECK(mr->preampDb <= 0.0 && std::fabs(mr->preampDb + std::max(0.0, std::max(mr->ch[0].maxBoostDb, mr->ch[1].maxBoostDb))) < 1e-9,
              "5.9 az előerősítés a legnagyobb emelés ellentettje");
    }
    const BassPlayMode want = r.linearPhase.rmsDb < r.minPhase.rmsDb ? BassPlayMode::LinearPhase : BassPlayMode::MinPhase;
    CHECK(r.chosen == want, "5.10 az Automatikus mód a kisebb J-t adót választja (min %.3f, lin %.3f dB -> %s)", r.minPhase.rmsDb,
          r.linearPhase.rmsDb, bassPlayModeName(r.chosen));
    std::printf("   -> Automatikus: minimálfázis %.2f dB, lineáris fázis %.2f dB, választva: %s; futásidő %.1f s (CPU %.1f s)\n",
                r.minPhase.rmsDb, r.linearPhase.rmsDb, bassPlayModeName(r.chosen), wall, cpu);

    // 6. Azonos maggal bitre azonos eredmény
    {
        const BassJointResult r2 = optimizeBassJoint(pts, {}, cfg);
        bool same = r2.ok && r2.chosen == r.chosen;
        const BassModelResult* a[2] = { &r.minPhase, &r.linearPhase };
        const BassModelResult* b[2] = { &r2.minPhase, &r2.linearPhase };
        for (int i = 0; i < 2 && same; ++i) {
            same = std::memcmp(&a[i]->rmsDb, &b[i]->rmsDb, sizeof(double)) == 0;
            for (int c = 0; c < 2 && same; ++c) {
                same = a[i]->ch[c].bands.size() == b[i]->ch[c].bands.size();
                for (size_t k = 0; same && k < a[i]->ch[c].bands.size(); ++k)
                    same = std::memcmp(&a[i]->ch[c].bands[k], &b[i]->ch[c].bands[k], sizeof(AutoEqBand)) == 0;
            }
        }
        CHECK(same, "6.1 azonos maggal bitre azonos eredmény");
    }

    // 7. 384 kHz, minimálfázis: csak a motor IIR-jének pontos tartományába eső szakasz jöhet ki, és a sáv fölött
    //    (250–500 Hz) a szűrő gyakorlatilag 0 dB (ott a szobakorrekció másik része dolgozik)
    {
        BassJointConfig c3 = cfg;
        c3.sampleRate = 384000.0;
        c3.mode = BassPlayMode::MinPhase;
        const BassJointResult r3 = optimizeBassJoint(pts, {}, c3);
        CHECK(r3.ok && r3.minPhase.ok && r3.chosen == BassPlayMode::MinPhase && !r3.linearPhase.ok,
              "7.1 csak minimálfázis kérve: csak az fut le");
        int n = 0;
        for (int c = 0; c < 2; ++c)
            for (const auto& b : r3.minPhase.ch[c].bands) {
                CHECK(bassIirPrecise(b.freq, b.q, 384000.0), "7.2 384 kHz-en a szakasz a motor pontos tartományában (%.1f Hz, Q %.2f)",
                      b.freq, b.q);
                ++n;
            }
        std::printf("   -> 384 kHz, minimálfázis: együtt %.2f -> %.2f dB, %d sáv; a sáv fölött legfeljebb %.2f / %.2f dB\n",
                    r3.minPhase.rmsTogetherBeforeDb, r3.minPhase.rmsTogetherAfterDb, n, r3.minPhase.ch[0].aboveBandMaxDb,
                    r3.minPhase.ch[1].aboveBandMaxDb);
        CHECK(r3.minPhase.rmsTogetherAfterDb <= 0.7 * r3.minPhase.rmsTogetherBeforeDb, "7.3 384 kHz-en is legalább 30 %% javulás");
        for (const BassModelResult* mr : { &r.minPhase, &r.linearPhase, &r3.minPhase })
            CHECK(mr->ch[0].aboveBandMaxDb < 1.0 && mr->ch[1].aboveBandMaxDb < 1.0,
                  "7.4 a sáv fölött (250–500 Hz) legfeljebb 1 dB eltérés (%.2f / %.2f dB)", mr->ch[0].aboveBandMaxDb,
                  mr->ch[1].aboveBandMaxDb);
    }

    // 8. Teljes mono-keverés 100 Hz-ig: a „csak bal / csak jobb” helyzet a határ alatt nem számít, a korlátok tartanak
    {
        BassJointConfig c4 = cfg;
        c4.mono.on = true;
        c4.mono.amount = 1.0;
        c4.mono.freqHz = 100.0;
        c4.mode = BassPlayMode::MinPhase;
        const BassJointResult r4 = optimizeBassJoint(pts, {}, c4);
        CHECK(r4.ok && r4.minPhase.ok, "8.1 mono-keveréssel is lefut (%s)", r4.error.c_str());
        CHECK(r4.minPhase.singleWeightBelowMix == 0.0 && r4.minPhase.scenarioWeight[1] > 0.0,
              "8.2 a határ alatt a „csak bal / csak jobb” súlya 0, fölötte nem (%.3g / %.3g)", r4.minPhase.singleWeightBelowMix,
              r4.minPhase.scenarioWeight[1]);
        for (int c = 0; c < 2; ++c)
            CHECK(r4.minPhase.ch[c].maxBoostDb <= 6.02 && r4.minPhase.ch[c].bands.size() <= 30, "8.4 korlátok mono-keveréssel");
        std::printf("   -> mono-keverés 100 Hz-ig: együtt %.2f -> %.2f dB, sávok %zu + %zu\n", r4.minPhase.rmsTogetherBeforeDb,
                    r4.minPhase.rmsTogetherAfterDb, r4.minPhase.ch[0].bands.size(), r4.minPhase.ch[1].bands.size());
    }
}

// ---- S5-1: polaritás- és késésellenőrzés (alignment_analysis.hpp) ----

/** Független RBJ-aluláteresztő biquad (kettős pontosság, DF1) a teszthez; a vizsgált kódtól külön. */
static void s5LowpassInPlace(std::vector<double>& x, double fc, double q, double sr) {
    const double w0 = 2.0 * M_PI * fc / sr, al = std::sin(w0) / (2.0 * q), c = std::cos(w0);
    const double a0 = 1.0 + al;
    const double b0 = (1.0 - c) / 2.0 / a0, b1 = (1.0 - c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - al) / a0;
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
    for (auto& v : x) {
        const double y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = y;
    }
}

/** Ugyanannak a biquadnak az analitikus átvitele az f frekvencián (z = e^{jω}). */
static std::complex<double> s5LowpassH(double f, double fc, double q, double sr) {
    const double w0 = 2.0 * M_PI * fc / sr, al = std::sin(w0) / (2.0 * q), c = std::cos(w0);
    const double a0 = 1.0 + al;
    const double b0 = (1.0 - c) / 2.0 / a0, b1 = (1.0 - c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - al) / a0;
    const std::complex<double> z1 = std::polar(1.0, -2.0 * M_PI * f / sr), z2 = z1 * z1;
    return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
}

static void testS5Alignment() {
    std::printf("[S5-1] Polaritás- és késésellenőrzés (alignment_analysis.hpp)\n");
    // 1/24 oktávos rács 10–250 Hz (mint a computeBassPair-é)
    std::vector<double> fr;
    for (int i = 0; i < 112; ++i) fr.push_back(10.0 * std::pow(2.0, i / 24.0));
    const size_t n = fr.size();
    using C = std::complex<double>;

    // 1. Sáv-konstruktivitás analitikus esetekben
    {
        std::vector<C> a(n), b(n);
        for (size_t i = 0; i < n; ++i) { a[i] = std::polar(1.0 + 0.3 * std::sin(0.2 * i), 0.05 * i); b[i] = a[i] * 0.6; }
        const auto jp = bandConstructivity(fr, a, b, 40.0, 160.0, 1);
        const auto jm = bandConstructivity(fr, a, b, 40.0, 160.0, -1);
        // Fázisban: |A+B| = |A|+|B| → J = 1; ellenfázisban (|A|−|B|)²/(|A|+|B|)² = (0,4/1,6)² = 0,0625
        CHECK(jp.ok && std::fabs(jp.j - 1.0) < 1e-12 && jp.points == 49, "1.1 fázisban J = 1 (%.6f, %d pont)", jp.j, jp.points);
        CHECK(jm.ok && std::fabs(jm.j - 0.0625) < 1e-12, "1.2 ellenfázisban J = 0,0625 (%.6f)", jm.j);
        // A B ág 2 ms-mal korábban érkezik (B = A·e^{+jω·2 ms}): δ = 2 ms késleltetéssel újra fázisban
        std::vector<C> bl(n);
        for (size_t i = 0; i < n; ++i) bl[i] = a[i] * std::polar(0.6, 2.0 * M_PI * fr[i] * 0.002);
        const auto j0 = bandConstructivity(fr, a, bl, 40.0, 160.0, 1, 0.0);
        const auto j2 = bandConstructivity(fr, a, bl, 40.0, 160.0, 1, 2.0);
        CHECK(j0.ok && j2.ok && std::fabs(j2.j - 1.0) < 1e-9 && j0.j < 0.9, "1.3 késés: J(δ=0) = %.4f, J(δ=2 ms) = %.9f", j0.j, j2.j);
        // Korlátok tetszőleges (determinisztikus, álvéletlen) bemenetre
        uint32_t seed = 12345u;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return static_cast<double>(seed >> 8) / 16777216.0; };
        for (int t = 0; t < 50; ++t) {
            std::vector<C> x(n), y(n);
            for (size_t i = 0; i < n; ++i) { x[i] = C(rnd() - 0.5, rnd() - 0.5); y[i] = C(rnd() - 0.5, rnd() - 0.5) * 3.0; }
            const auto r1 = bandConstructivity(fr, x, y, 20.0, 250.0, 1, rnd() * 10.0);
            const auto r2 = bandConstructivity(fr, x, y, 20.0, 250.0, -1);
            CHECK(r1.ok && r2.ok && r1.j >= 0.0 && r1.j <= 1.0 && r2.j >= 0.0 && r2.j <= 1.0, "1.4 J ∈ [0, 1] (%d. eset)", t);
        }
        // Rossz bemenetek: megnevezett hiba
        std::vector<C> shortB(n - 1, C(1.0, 0.0));
        CHECK(bandConstructivity(fr, a, shortB, 40.0, 160.0).error == "BAD_PARAMS", "1.5 eltérő hossz: BAD_PARAMS");
        CHECK(bandConstructivity(fr, a, b, 40.0, 160.0, 0).error == "BAD_PARAMS", "1.6 p = 0: BAD_PARAMS");
        CHECK(bandConstructivity(fr, a, b, 160.0, 40.0).error == "BAD_PARAMS", "1.7 fordított sáv: BAD_PARAMS");
        CHECK(bandConstructivity(fr, a, b, 40.0, 160.0, 1, NAN).error == "BAD_PARAMS", "1.8 NaN késés: BAD_PARAMS");
        std::vector<C> nanA = a;
        nanA[60] = C(NAN, 0.0);
        CHECK(bandConstructivity(fr, nanA, b, 40.0, 160.0).error == "BAD_PARAMS", "1.9 NaN a bemenetben: BAD_PARAMS");
        CHECK(bandConstructivity(fr, a, b, 100.0, 105.0).error == "BAND_TOO_NARROW", "1.10 túl keskeny sáv: BAND_TOO_NARROW");
        std::vector<C> zero(n, C(0.0, 0.0));
        CHECK(bandConstructivity(fr, zero, zero, 40.0, 160.0).error == "NO_SIGNAL", "1.11 csupa nulla: NO_SIGNAL");
    }

    // 2. Bal–jobb polaritás-ellenőrzés (40–160 Hz, +0,25)
    {
        std::vector<C> hl(n), hr(n);
        for (size_t i = 0; i < n; ++i) hl[i] = std::polar(1.0, -2.0 * M_PI * fr[i] * 0.004);
        // 2.1 Fordított bekötés: H_R = −0,8·H_L, és a szélessávú csúcs-előjel is eltér → mindkét tanú
        for (size_t i = 0; i < n; ++i) hr[i] = -0.8 * hl[i];
        auto c = checkLrPolarity(fr, hl, hr, true);
        CHECK(c.ok && c.bassWitness && c.broadbandWitness && c.level == LrPolarityLevel::Both &&
                  std::string(lrPolarityLevelName(c.level)) == "both" && c.jInverted - c.jNormal > 0.9,
              "2.1 fordított bekötés: both (J+ %.3f, J− %.3f)", c.jNormal, c.jInverted);
        // 2.2 „Szobahatás”: helyes bekötés, de a jobb 5 ms-mal később érkezik → 100 Hz-en ellenfázis; a csúcs-előjel egyezik
        for (size_t i = 0; i < n; ++i) hr[i] = hl[i] * std::polar(1.0, -2.0 * M_PI * fr[i] * 0.005);
        c = checkLrPolarity(fr, hl, hr, false);
        std::printf("   -> 5 ms-os eltolás 40–160 Hz-en: J(+1) = %.3f, J(−1) = %.3f\n", c.jNormal, c.jInverted);
        CHECK(c.ok && c.bassWitness && !c.broadbandWitness && c.level == LrPolarityLevel::BassOnly &&
                  std::string(lrPolarityLevelName(c.level)) == "bass_only",
              "2.2 csak a basszus-tanú: bass_only (J+ %.3f, J− %.3f)", c.jNormal, c.jInverted);
        // 2.3 Ugyanez a küszöb alatt: 0,5 ms-os eltolás → nincs basszus-tanú
        for (size_t i = 0; i < n; ++i) hr[i] = 0.9 * hl[i] * std::polar(1.0, -2.0 * M_PI * fr[i] * 0.0005);
        c = checkLrPolarity(fr, hl, hr, false);
        CHECK(c.ok && !c.bassWitness && c.level == LrPolarityLevel::None && std::string(lrPolarityLevelName(c.level)) == "none",
              "2.3 kis eltolás: none (J+ %.3f, J− %.3f)", c.jNormal, c.jInverted);
        c = checkLrPolarity(fr, hl, hr, true);
        CHECK(c.ok && c.level == LrPolarityLevel::BroadbandOnly && std::string(lrPolarityLevelName(c.level)) == "broadband_only",
              "2.4 csak a szélessávú tanú: broadband_only");
        // 2.5 A küszöb éle: a különbség pontosan a küszöb körül (a margó paraméterrel)
        for (size_t i = 0; i < n; ++i) hr[i] = hl[i] * std::polar(1.0, -2.0 * M_PI * fr[i] * 0.005);
        const auto base = checkLrPolarity(fr, hl, hr, false);
        const double d = base.jInverted - base.jNormal;
        CHECK(checkLrPolarity(fr, hl, hr, false, 40.0, 160.0, d - 1e-6).bassWitness &&
                  !checkLrPolarity(fr, hl, hr, false, 40.0, 160.0, d + 1e-6).bassWitness,
              "2.5 a küszöb éle (különbség %.4f)", d);
        // 2.6 Rossz bemenet: hiba, a szélessávú tanú megmarad, a szint none
        c = checkLrPolarity(fr, hl, hr, true, 40.0, 160.0, -0.1);
        CHECK(!c.ok && c.error == "BAD_PARAMS" && c.broadbandWitness && c.level == LrPolarityLevel::None, "2.6 rossz margó");
        c = checkLrPolarity(fr, hl, hr, true, 100.0, 102.0);
        CHECK(!c.ok && c.error == "BAND_TOO_NARROW" && c.broadbandWitness, "2.7 túl keskeny sáv");
    }

    // 3. Sávos késésbecslés
    {
        // 3.1 Tiszta késés, változó amplitúdóval: pontos
        std::vector<C> h(n);
        for (size_t i = 0; i < n; ++i) h[i] = std::polar(0.2 + std::fabs(std::sin(0.3 * i)), -2.0 * M_PI * fr[i] * 0.0124);
        auto d = estimateBandDelayMs(fr, h, 30.0, 100.0);
        CHECK(d.ok && std::fabs(d.delayMs - 12.4) < 1e-6, "3.1 tiszta 12,4 ms: %.9f ms", d.delayMs);
        // 3.2 Sávkorlátos út: impulzus a 595. mintán (12,396 ms, 48 kHz), két 80 Hz-es Butterworth-biquaddal (LR4
        //     aluláteresztő). A becslés a késés + a szűrő sávbeli csoportkésése. Az elvárt érték független: a szűrő
        //     képletéből (s5LowpassH) számolt csoportkésés |H|²-tel súlyozott átlaga a sávban (a fázis a képleten,
        //     kis lépésű különbséggel deriválva). A becslő lineáris illesztés, nem átlag, ezért a tűrés 0,1 ms
        //     (mért eltérés: 0,013 ms; a súlyozatlan illesztés 0,19 ms-ot tévedne, azt a teszt így kiszűri).
        const double sr = 48000.0;
        std::vector<double> x(48000, 0.0);
        x[595] = 1.0;
        s5LowpassInPlace(x, 80.0, M_SQRT1_2, sr);
        s5LowpassInPlace(x, 80.0, M_SQRT1_2, sr);
        std::vector<float> xf(x.begin(), x.end());
        std::vector<C> hm(n);
        for (size_t i = 0; i < n; ++i) hm[i] = plainDft(xf, fr[i], sr);
        d = estimateBandDelayMs(fr, hm, 30.0, 100.0);
        // Független elvárt érték: a |H|²-tel súlyozott lineáris illesztés a szűrő analitikus (kibontott) fázisára
        std::vector<C> ha(n);
        for (size_t i = 0; i < n; ++i) {
            const C hf = s5LowpassH(fr[i], 80.0, M_SQRT1_2, sr);
            ha[i] = hf * hf * std::polar(1.0, -2.0 * M_PI * fr[i] * 595.0 / sr);
        }
        double maxDiff = 0.0;
        for (size_t i = 0; i < n; ++i)
            if (fr[i] >= 30.0 && fr[i] <= 100.0) maxDiff = std::max(maxDiff, std::abs(hm[i] - ha[i]) / std::abs(ha[i]));
        // A csoportkésés a szűrő képletéből (dφ/dω analitikusan, kis lépésű központi különbséggel a képleten)
        double sw = 0.0, sgd = 0.0;
        for (size_t i = 0; i < n; ++i) {
            if (fr[i] < 30.0 || fr[i] > 100.0) continue;
            const double df = 1e-3;
            const double p1 = std::arg(ha[i] * std::conj(s5LowpassH(fr[i] + df, 80.0, M_SQRT1_2, sr) *
                                                         s5LowpassH(fr[i] + df, 80.0, M_SQRT1_2, sr) *
                                                         std::polar(1.0, -2.0 * M_PI * (fr[i] + df) * 595.0 / sr)));
            const double gd = p1 / (2.0 * M_PI * df) * 1000.0;   // ms
            sw += std::norm(ha[i]);
            sgd += std::norm(ha[i]) * gd;
        }
        const double gdMean = sgd / sw;
        int pk = 0;
        for (int i = 1; i < static_cast<int>(x.size()); ++i) if (std::fabs(x[i]) > std::fabs(x[pk])) pk = i;
        const double peakMs = pk * 1000.0 / sr;
        std::printf("   -> 80 Hz-es LR4 után 30–100 Hz-en: becslés %.3f ms, elvárt (késés + a szűrő átlagos csoportkésése) %.3f ms, "
                    "a fő csúcs %.3f ms, a DFT és a képlet eltérése %.1e\n", d.delayMs, gdMean, peakMs, maxDiff);
        CHECK(maxDiff < 1e-3, "3.2a a szintetikus út átvitele egyezik a képlettel (%.1e)", maxDiff);
        CHECK(d.ok && std::fabs(d.delayMs - gdMean) < 0.1, "3.2b a becslés a sáv átlagos csoportkésése: %.3f ms (elvárt %.3f ms ± 0,1)",
              d.delayMs, gdMean);
        CHECK(d.delayMs > 12.4 + 1.0, "3.2c a szűrő saját késése benne van (%.3f ms > 13,4 ms)", d.delayMs);
        // 3.3 Rossz bemenetek
        CHECK(estimateBandDelayMs(fr, h, 100.0, 102.0).error == "BAND_TOO_NARROW", "3.3 túl keskeny sáv");
        std::vector<C> zero(n, C(0.0, 0.0));
        CHECK(estimateBandDelayMs(fr, zero, 30.0, 100.0).error == "NO_SIGNAL", "3.4 csupa nulla: NO_SIGNAL");
        std::vector<double> badF = fr;
        badF[50] = badF[49];
        CHECK(estimateBandDelayMs(badF, h, 30.0, 100.0).error == "BAD_PARAMS", "3.5 nem növekvő rács: BAD_PARAMS");
    }

    // 4. A valódi „both” mérésen át (MeasurementSession, álmikrofon, szintetikus szoba): a computeBassPair párosából
    //    és a mérés szélessávú csúcs-előjeléből. A két hangfal 0,3 ms-mal tér el (kis távolságkülönbség).
    auto runBothS5 = [](bool invertR, LrPolarityCheck& out, bool& broadband) {
        FakeWorld w;
        w.roomL.delayMs = 3.0f;
        w.roomR.delayMs = 3.3f;
        w.roomR.invertPolarity = invertR;
        w.gainR = 0.8f;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.roomL.acousticFilters.clear();
        w.roomR.acousticFilters.clear();
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.durationSec = 1.0f;
        cfg.channel = "both";
        cfg.targetType = "flat";
        cfg.keepIr = true;
        std::string err;
        CHECK(s.startMeasurement(cfg, "mic1", err), "4.1 both mérés keepIr-rel (%s)", err.c_str());
        const std::string res = waitFor(w, s, "measurement_result", 20.0);
        CHECK(!res.empty(), "4.2 both eredmény érkezett");
        const bool hasTrue = res.find("\"lr_polarity_differs\":true") != std::string::npos;
        const bool hasFalse = res.find("\"lr_polarity_differs\":false") != std::string::npos;
        CHECK(hasTrue != hasFalse, "4.3 a mérés kiírja a szélessávú előjel-összevetést");
        broadband = hasTrue;
        const auto pairs = s.bassPairs({}, {});
        CHECK(pairs.size() == 1 && pairs[0].pair.ok, "4.4 a pont párosa elkészült");
        out = checkLrPolarity(pairs[0].pair.freq, pairs[0].pair.hL, pairs[0].pair.hR, broadband);
    };
    {
        LrPolarityCheck c;
        bool bb = false;
        runBothS5(true, c, bb);
        std::printf("   -> mért, fordított jobb: J(+1) = %.3f, J(−1) = %.3f, szélessávú: %s, szint: %s\n", c.jNormal,
                    c.jInverted, bb ? "igen" : "nem", lrPolarityLevelName(c.level));
        CHECK(c.ok && bb && c.level == LrPolarityLevel::Both, "4.5 mért fordított bekötés: both (%s)", lrPolarityLevelName(c.level));
        runBothS5(false, c, bb);
        std::printf("   -> mért, helyes bekötés: J(+1) = %.3f, J(−1) = %.3f, szélessávú: %s, szint: %s\n", c.jNormal,
                    c.jInverted, bb ? "igen" : "nem", lrPolarityLevelName(c.level));
        CHECK(c.ok && !bb && c.level == LrPolarityLevel::None, "4.6 mért helyes bekötés: none (%s)", lrPolarityLevelName(c.level));
    }

    // 5. S5-2: a négy mező a valódi measurement_result üzenetben
    {
        auto setup = [](FakeWorld& w) {
            w.roomL.delayMs = 3.0f;
            w.roomR.delayMs = 3.3f;
            w.gainR = 0.8f;
            w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
            w.roomL.acousticFilters.clear();
            w.roomR.acousticFilters.clear();
        };
        auto clearPosts = [](FakeWorld& w) { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
        auto level = [](const std::string& j) {
            const std::string k = "\"lr_polarity_level\":\"";
            const auto p = j.find(k);
            return p == std::string::npos ? std::string() : j.substr(p + k.size(), j.find('"', p + k.size()) - p - k.size());
        };
        auto noFields = [](const std::string& j) {
            return j.find("lr_bass_") == std::string::npos && j.find("lr_polarity_level") == std::string::npos;
        };
        MeasureConfig cfg;
        cfg.durationSec = 1.0f;
        cfg.channel = "both";
        cfg.targetType = "flat";
        cfg.keepIr = true;
        std::string err;

        FakeWorld w;
        setup(w);
        w.roomR.invertPolarity = true;
        MeasurementSession s(fakeDeps(w));
        CHECK(s.startMeasurement(cfg, "mic1", err), "5.1 both mérés indul (%s)", err.c_str());
        const std::string raw = waitFor(w, s, "measurement_result", 20.0);
        CHECK(level(raw) == "both", "5.1 fordított jobb: lr_polarity_level both (%s)", level(raw).c_str());
        CHECK(raw.find("\"lr_bass_band_hz\":[40,160]") != std::string::npos, "5.2 lr_bass_band_hz: [40,160]");
        const double jn = jsonNum(raw, "lr_bass_j_normal"), ji = jsonNum(raw, "lr_bass_j_inverted");
        const auto pairs = s.bassPairs({}, {});
        CHECK(pairs.size() == 1 && pairs[0].pair.ok, "5.3 a pont párosa elkészült");
        const auto ref = checkLrPolarity(pairs[0].pair.freq, pairs[0].pair.hL, pairs[0].pair.hR, true);
        CHECK(std::fabs(jn - ref.jNormal) < 6e-4 && std::fabs(ji - ref.jInverted) < 6e-4 && ji > jn + 0.5,
              "5.3 a J értékek a pont párosáéi: %.3f / %.3f (várt %.4f / %.4f)", jn, ji, ref.jNormal, ref.jInverted);
        CHECK(raw.find("\"lr_polarity_differs\":true") != std::string::npos, "5.4 az lr_polarity_differs változatlanul kimegy");

        // Újraszámolás (más simítás): a mezők a mérésből megmaradnak
        clearPosts(w);
        MeasureConfig rc = cfg;
        rc.smoothingFraction = 12;
        CHECK(s.recompute(rc, err), "5.5 recompute (%s)", err.c_str());
        const std::string re = waitFor(w, s, "measurement_result", 20.0);
        CHECK(level(re) == "both" && std::fabs(jsonNum(re, "lr_bass_j_normal") - jn) < 1e-9, "5.5 újraszámolás után ugyanaz");

        // Második, egyező polaritású pont: a mezők az első pontéi maradnak (nincs összevonás)
        clearPosts(w);
        w.roomR.invertPolarity = false;
        CHECK(s.startMeasurement(cfg, "mic1", err, true), "5.6 második pont indul (%s)", err.c_str());
        const std::string two = waitFor(w, s, "measurement_result", 20.0);
        CHECK(jsonNum(two, "point_count") == 2.0 && level(two) == "both" && std::fabs(jsonNum(two, "lr_bass_j_normal") - jn) < 1e-9,
              "5.6 két pontnál az első ponté (%s)", level(two).c_str());

        // Ellenőrző mérés, közben „megfordított” (most már egyező) jobb csatornával: az ellenőrző pont mezői
        clearPosts(w);
        CHECK(s.startMeasurement(cfg, "mic1", err, false, true), "5.7 ellenőrző mérés indul (%s)", err.c_str());
        const std::string ver = waitFor(w, s, "measurement_result", 20.0);
        CHECK(ver.find("\"verify\":true") != std::string::npos && level(ver) == "none" &&
                  jsonNum(ver, "lr_bass_j_normal") > jsonNum(ver, "lr_bass_j_inverted") + 0.5,
              "5.7 ellenőrző eredmény: az ellenőrző pont szintje, none (%s)", level(ver).c_str());
        CHECK(ver.find("\"lr_polarity_differs\":true") != std::string::npos, "5.7 az lr_polarity_differs a nyers pontoké marad");
        clearPosts(w);
        CHECK(s.recompute(cfg, err), "5.8 recompute az ellenőrzés után (%s)", err.c_str());
        CHECK(level(waitFor(w, s, "measurement_result", 20.0)) == "both", "5.8 újraszámolt eredmény: ismét a nyers ponté");

        // Bal oldali ellenőrző mérés: nincs páros, ezért nincs mező (a nyers pontét nem adja ki ellenőrzésként)
        clearPosts(w);
        MeasureConfig lc = cfg;
        lc.channel = "left";
        CHECK(s.startMeasurement(lc, "mic1", err, false, true), "5.9 bal ellenőrző mérés indul (%s)", err.c_str());
        CHECK(noFields(waitFor(w, s, "measurement_result", 20.0)), "5.9 bal ellenőrző mérésnél nincs mező");

        // Megtartott IR nélkül nincs mező, a régi mezők megvannak
        FakeWorld w2;
        setup(w2);
        w2.roomR.invertPolarity = true;
        MeasurementSession s2(fakeDeps(w2));
        MeasureConfig nk = cfg;
        nk.keepIr = false;
        CHECK(s2.startMeasurement(nk, "mic1", err), "5.10 mérés IR megtartása nélkül (%s)", err.c_str());
        const std::string old = waitFor(w2, s2, "measurement_result", 20.0);
        CHECK(!old.empty() && noFields(old) && old.find("\"lr_polarity_differs\":true") != std::string::npos,
              "5.10 IR nélkül: nincs új mező, a régi megvan");
    }
}

// S1: a „hangzást megőrző” cél ("room_preserve"): a mérés saját széles burkolója (preserve_target.hpp)
static void testS1PreserveTarget() {
    std::printf("[S1] Hangzást megőrző cél (room_preserve): csúcs, hangszín-trend, rossz mikrofon, bal–jobb, finomító kör\n");
    auto rawOf = [](auto shape) {
        std::vector<FreqPoint> pts;
        for (int i = 0; i < 240; ++i) {
            const double f = 20.0 * std::pow(1000.0, i / 239.0);
            pts.push_back({ static_cast<float>(f), static_cast<float>(shape(f)), 0.0f });
        }
        return pts;
    };
    // A motor útja: simítatlan görbe -> „Változó” simítás -> 0 dB-re igazítás -> finalize()
    auto propose = [](std::vector<FreqPoint> raw, const char* target) {
        MeasurementManager mgr;
        MeasureConfig cfg;
        cfg.targetType = target;
        MeasureResult r;
        r.smoothedResponse = smoothSpectrum(raw, -1);
        const float ref = midbandMeanDb(r.smoothedResponse);
        for (auto& p : r.smoothedResponse) p.magDb -= ref;
        for (auto& p : raw) p.magDb -= ref;
        r.rawResponse = std::move(raw);
        mgr.finalize(cfg, r);
        return r;
    };
    // A korrekció által okozott meredekség-változás 100 Hz és 10 kHz között (illesztett egyenes, dB a két dekádra)
    auto tiltDb = [](const MeasureResult& r) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0, n = 0;
        for (const auto& p : r.smoothedResponse) {
            if (p.freq < 100.0f || p.freq > 10000.0f) continue;
            const double x = std::log10(p.freq), y = evalBandsAt(r.correctionBands, p.freq);
            sx += x; sy += y; sxx += x * x; sxy += x * y; n += 1.0;
        }
        return 2.0 * (n * sxy - sx * sy) / (n * sxx - sx * sx);
    };
    auto mode = [](double f) { return static_cast<double>(evalRbjBellDb({ 1, 45.0f, 8.0f, 5.0f }, static_cast<float>(f))); };
    // Erősen hibás, de lassú mikrofon: −10 dB 20 Hz-en, +6 dB 10 kHz-en
    auto badMic = [](double f) {
        double y = 0.0;
        if (f < 200.0) y -= 10.0 * std::pow(std::log10(200.0 / f), 1.5);
        if (f > 1000.0) y += 6.0 * std::sin(1.5708 * std::min(1.0, std::log10(f / 1000.0)));
        return y;
    };

    // (a) +8 dB-es módus 45 Hz-en és −4 dB/dekádos mikrofonhiba: a csúcs legalább 5 dB-t csökken, a trend marad
    {
        const auto r = propose(rawOf([&](double f) { return mode(f) - 4.0 * std::log10(f / 1000.0); }), "room_preserve");
        const float cut = evalBandsAt(r.correctionBands, 45.0f);
        const double tilt = tiltDb(r);
        std::printf("   -> 45 Hz: %+.2f dB, a 100 Hz – 10 kHz meredekség változása %+.3f dB; cél 100 Hz: %+.2f, 10 kHz: %+.2f dB\n",
                    cut, tilt, respAt(r.targetCurve, 100.0f), respAt(r.targetCurve, 10000.0f));
        CHECK(cut <= -5.0f && cut >= -8.5f, "S1a a szobacsúcs legalább 5 dB-t csökken (%.2f dB)", cut);
        CHECK(std::fabs(tilt) < 0.5, "S1a a széles meredekség 0,5 dB-nél kevesebbet változik (%.3f dB)", tilt);
        CHECK(std::fabs(respAt(r.targetCurve, 100.0f) - respAt(r.targetCurve, 10000.0f) - 8.0f) < 1.0f,
              "S1a a cél követi a mért lejtést");
        // Csak lejtés, csúcs nélkül: nincs mit korrigálni (a rács szélein sem)
        const auto s0 = propose(rawOf([](double f) { return -4.0 * std::log10(f / 1000.0); }), "room_preserve");
        CHECK(s0.correctionBands.empty(), "S1a egyenletes lejtésre nincs javaslat (%zu sáv)", s0.correctionBands.size());
    }
    // A sáv széleinek meredek esése (hangfal alul, a mérőjel vége fölül) nem húzza le a célt: ott nincs széles vágás
    {
        const auto r = propose(rawOf([](double f) {
            return -10.0 * std::log10(1.0 + std::pow(45.0 / f, 8.0)) - 10.0 * std::log10(1.0 + std::pow(f / 17000.0, 40.0)) -
                   2.0 * std::log10(f / 1000.0);
        }), "room_preserve");
        float worst = 0.0f, at = 0.0f;
        for (const auto& p : r.smoothedResponse) {
            const float g = std::fabs(evalBandsAt(r.correctionBands, p.freq));
            if (g > worst) { worst = g; at = p.freq; }
        }
        std::printf("   -> meredek sávszélek: a legnagyobb javaslat %.2f dB (%.0f Hz), %zu sáv\n", worst, at, r.correctionBands.size());
        CHECK(worst < 1.5f, "S1a a sávszélek esése nem okoz széles korrekciót (%.2f dB, %.0f Hz)", worst, at);
    }
    // (b) Ugyanaz a szoba lapos és erősen hibás mikrofonnal: közel azonos javaslat; a rögzített célnál nem az
    {
        auto maxDiff = [&](const char* target) {
            const auto a = propose(rawOf(mode), target);
            const auto b = propose(rawOf([&](double f) { return mode(f) + badMic(f); }), target);
            float d = 0.0f;
            for (const auto& p : a.smoothedResponse)
                d = std::max(d, std::fabs(evalBandsAt(a.correctionBands, p.freq) - evalBandsAt(b.correctionBands, p.freq)));
            return d;
        };
        const float dp = maxDiff("room_preserve"), db = maxDiff("room_balanced");
        std::printf("   -> lapos / hibás mikrofon javaslatának legnagyobb eltérése: %.2f dB (room_balanced: %.2f dB)\n", dp, db);
        CHECK(dp < 1.0f, "S1b a mikrofon lassú hibája alig változtat a javaslaton (%.2f dB)", dp);
        CHECK(db > 2.0f, "S1b ellenpróba: a rögzített célnál a mikrofon hibája beleszól (%.2f dB)", db);
    }
    // A korlátok: a hangfal alsó határa alatt nincs emelés, összegzetten legfeljebb +3 dB; keskeny kioltás nem töltődik
    {
        const auto r = propose(rawOf([](double f) {
            return -10.0 * std::log10(1.0 + std::pow(50.0 / f, 8.0)) + evalRbjBellDb({ 1, 65.0f, 8.0f, 5.0f }, static_cast<float>(f)) +
                   evalRbjBellDb({ 1, 140.0f, -14.0f, 8.0f }, static_cast<float>(f)) + evalRbjBellDb({ 1, 250.0f, -5.0f, 0.9f }, static_cast<float>(f));
        }), "room_preserve");
        float peak = 0.0f;
        for (const auto& p : r.smoothedResponse) peak = std::max(peak, evalBandsAt(r.correctionBands, p.freq));
        std::printf("   -> hangfal határa %.0f Hz, 65 Hz: %+.2f dB, legnagyobb emelés %+.2f dB\n", r.speakerLowCutoffHz,
                    evalBandsAt(r.correctionBands, 65.0f), peak);
        for (const auto& b : r.correctionBands)
            CHECK(b.gainDb <= 0.0f || b.freq >= r.speakerLowCutoffHz, "S1 nincs emelés a hangfal határa alatt (%.1f Hz)", b.freq);
        CHECK(peak <= 3.02f && evalBandsAt(r.correctionBands, 65.0f) < -5.0f, "S1 az emelési korlát érvényes (%.2f dB)", peak);
        CHECK(evalBandsAt(r.correctionBands, 140.0f) < 1.0f, "S1 a keskeny kioltást nem tölti fel");
    }
    // (e) A többi célnál a közös alapgörbe nem szól bele: bitre azonos eredmény
    for (const char* target : { "flat", "room_balanced", "room_warm", "bass_boost", "ismeretlen" }) {
        MeasureConfig cfg;
        cfg.targetType = target;
        MeasurementManager mgr;
        MeasureResult a;
        a.smoothedResponse = a.rawResponse = rawOf([&](double f) { return mode(f) + badMic(f); });
        MeasureResult b = a;
        const auto other = rawOf([](double f) { return 0.01 * f; });
        mgr.finalize(cfg, a);
        mgr.finalize(cfg, b, nullptr, &other);
        bool same = a.correctionBands.size() == b.correctionBands.size() && a.recommendedPreampDb == b.recommendedPreampDb;
        for (size_t i = 0; same && i < a.correctionBands.size(); ++i)
            same = a.correctionBands[i].freq == b.correctionBands[i].freq && a.correctionBands[i].gainDb == b.correctionBands[i].gainDb &&
                   a.correctionBands[i].q == b.correctionBands[i].q;
        for (size_t i = 0; same && i < a.targetCurve.size(); ++i) same = a.targetCurve[i].magDb == b.targetCurve[i].magDb;
        CHECK(same, "S1e %s: az alapgörbe nem változtat rajta", target);
    }

    // (c), (d) A valódi mérésvezénylő: eltérő bal és jobb hangfal, lejtő mikrofon, IR megtartva, 3 pont
    FakeWorld w;
    w.roomL.delayMs = w.roomR.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.roomL.acousticFilters = { { 1, 60.0f, 8.0f, 4.0f }, { 1, 180.0f, 3.0f, 1.0f } };
    w.roomR.acousticFilters = { { 1, 90.0f, 7.0f, 4.0f } };
    w.micResponse = { { 3, 3000.0f, 5.0f, 0.71f } };
    SessionDeps deps = fakeDeps(w);
    deps.warmup = false;
    deps.chainEq = [&w]() {
        std::lock_guard<std::mutex> lk(w.mu);
        ChainEq c;
        c.eqOn = true;
        for (const auto& b : w.chainEq) c.bands.push_back(u2Bell(b.freq, b.gainDb, b.q));
        return c;
    };
    MeasurementSession s(std::move(deps));
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.keepIr = true;
    cfg.channel = "both";
    cfg.targetType = "room_preserve";
    cfg.smoothingFraction = -1;
    std::string err;
    auto clearPosts = [&] { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
    auto measure = [&](bool append, bool verify) {
        clearPosts();
        CHECK(s.startMeasurement(cfg, "mic1", err, append, verify), "S1 mérés indul (%s)", err.c_str());
        const std::string r = waitFor(w, s, "measurement_result", 20.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!r.empty(), "S1 eredmény érkezett");
        return r;
    };
    measure(false, false);
    measure(true, false);
    const std::string base = measure(true, false);
    const auto freqs = jsonArr(base, "freqs"), target = jsonArr(base, "target_dbs");
    const auto mL = jsonArr(base, "measured_left_dbs"), mR = jsonArr(base, "measured_right_dbs");
    const auto bL = jsonBandArr(base, "bands_left"), bR = jsonBandArr(base, "bands_right");
    CHECK(freqs.size() > 100 && target.size() == freqs.size() && mL.size() == freqs.size() && mR.size() == freqs.size(), "S1c görbék");
    double d0 = 0.0, d1 = 0.0;
    int n = 0;
    for (size_t i = 0; i < freqs.size(); ++i) {
        if (freqs[i] < 30.0 || freqs[i] > 300.0) continue;
        const float f = static_cast<float>(freqs[i]);
        const double a = mL[i] - mR[i], b = a + evalBandsAt(bL, f) - evalBandsAt(bR, f);
        d0 += a * a; d1 += b * b; ++n;
    }
    d0 = std::sqrt(d0 / n);
    d1 = std::sqrt(d1 / n);
    std::printf("   -> bal–jobb eltérés 30–300 Hz között (RMS): %.2f -> %.2f dB\n", d0, d1);
    CHECK(d1 < 0.6 * d0, "S1c a bal–jobb eltérés csökken (%.2f -> %.2f dB)", d0, d1);

    // A mikrofon polca (+5 dB 3 kHz fölött) és a mérőjel vége: a magas sáv hangszíne marad
    float hiEq = 0.0f;
    for (double f : freqs)
        if (f > 1000.0) hiEq = std::max({ hiEq, std::fabs(evalBandsAt(bL, static_cast<float>(f))), std::fabs(evalBandsAt(bR, static_cast<float>(f))) });
    std::printf("   -> legnagyobb korrekció 1 kHz fölött: %.2f dB\n", hiEq);
    CHECK(hiEq < 1.5f, "S1c a magas sáv hangszíne marad (%.2f dB)", hiEq);

    // Az újraszámolás más simítással is ugyanazt a célt használja
    auto recompute = [&](const MeasureConfig& c) {
        clearPosts();
        CHECK(s.recompute(c, err), "S1 újraszámolás (%s)", err.c_str());
        return waitFor(w, s, "measurement_result", 5.0);
    };
    MeasureConfig sm3 = cfg;
    sm3.smoothingFraction = 3;
    CHECK(jsonArr(recompute(sm3), "target_dbs") == target, "S1d a cél független a választott simítástól");

    // (d) Finomító kör: a javaslat 60 %-a szól; az ellenőrző mérések után a cél betűre ugyanaz, a maradék csökken
    auto toChain = [](const std::vector<ee_analyzer::EqBandPod>& bs) {
        std::vector<AutoEqBand> v;
        for (const auto& b : bs) v.push_back(toAutoEqBand(b));
        return v;
    };
    std::vector<AutoEqBand> part = jsonBandArr(base, "bands");
    for (auto& b : part) b.gainDb *= 0.5f;
    { std::lock_guard<std::mutex> lk(w.mu); w.chainEq = part; }
    const std::string v1 = measure(false, true);
    CHECK(jsonArr(v1, "target_dbs") == target, "S1d az ellenőrző mérés nem csúsztatja el a célt");
    CHECK(v1.find("\"refine_bands\":[") != std::string::npos, "S1d van 2. kör");
    { std::lock_guard<std::mutex> lk(w.mu); w.chainEq = toChain(u2JsonBands(v1, "refine_bands")); }
    const std::string v2 = measure(false, true);
    CHECK(jsonArr(v2, "target_dbs") == target, "S1d a 2. kör sem csúsztatja el a célt");
    const double r1 = jsonNum(v1, "verify_residual_rms_db"), r2 = jsonNum(v2, "verify_residual_rms_db");
    std::printf("   -> finomító kör: maradék %.2f -> %.2f -> %.2f dB\n", jsonNum(v1, "verify_before_residual_rms_db"), r1, r2);
    CHECK(r1 < jsonNum(v1, "verify_before_residual_rms_db") && r2 < r1, "S1d a finomító kör a rögzített célhoz közelít");
    // Ellenpróba: a már korrigált görbéből számolt cél más volna
    {
        const auto vm = jsonArr(v2, "verify_measured_dbs");
        std::vector<FreqPoint> c;
        for (size_t i = 0; i < freqs.size(); ++i) c.push_back({ static_cast<float>(freqs[i]), static_cast<float>(vm[i]), 0.0f });
        const auto moved = buildPreserveTarget(c);
        double d = 0.0;
        for (size_t i = 0; i < freqs.size(); ++i) d = std::max(d, std::fabs(moved[i].magDb - target[i]));
        std::printf("   -> a korrigált görbéből számolt cél %.2f dB-lel térne el\n", d);
        CHECK(d > 0.4, "S1d ellenpróba: az újraszámolt cél elcsúszna (%.2f dB)", d);
    }

    // Basszus-összhang: a célja ugyanez a görbe a saját sávrácsán (nem 0 dB)
    {
        BassJointJob job;
        job.raws = s.bassPairInputs({});
        job.targetCfg = cfg;
        job.preserveRef = s.preserveReference();
        job.cfg.maxSections = 4;
        job.cfg.mode = BassPlayMode::MinPhase;
        std::string code;
        int bad = 0;
        const std::string j = runBassJointJob(job, 0, "both", "", code, bad);
        CHECK(!j.empty(), "S1 bass_joint fut (%s)", code.c_str());
        const auto bf = jsonArr(j, "freq"), bt = jsonArr(j, "target_db");
        std::vector<FreqPoint> full;
        for (size_t i = 0; i < freqs.size(); ++i) full.push_back({ static_cast<float>(freqs[i]), static_cast<float>(target[i]), 0.0f });
        double worst = bf.empty() || bt.size() != bf.size() ? 99.0 : 0.0, biggest = 0.0;
        for (size_t i = 0; i < bt.size() && i < bf.size(); ++i) {
            worst = std::max(worst, std::fabs(bt[i] - MeasurementSession::interpDb(full, static_cast<float>(bf[i]))));
            biggest = std::max(biggest, std::fabs(bt[i]));
        }
        CHECK(worst < 0.03 && biggest > 0.5, "S1 bass_joint: a szobakorrekció célja (eltérés %.3f, legnagyobb érték %.2f dB)", worst, biggest);
    }
}
#include "test_room_persist.hpp"   // N8: a mérések megőrzése
#include "test_room_detailed.hpp"  // Részletes korrekció (detailed_eq.hpp)

/**
 * K23: a zajhatár és a kiírt jel-zaj viszony a hálózati brumm nélküli zajjal számol; a részleges ellenőrző kör azonos
 * helyekkel vetődik össze, és a javulás hiánya csak teljes kör után ok a leállásra.
 */
struct K23Noise {
    const char* name;
    const char* channel;
    double humSnr, noiseSnr;                  // a mérőjel ennyi dB-lel a brumm, illetve a szélessávú zaj fölött (NAN: nincs)
    double hz = 50.0;
    bool pass = true;
    double jumpAt = 0.0, jumpGain = 1.0;      // a brumm szintje ennyi mp-nél ennyiszeres lesz
    bool removeHum = false;
    float levelDb = -20.0f;                   // a mérőjel szintje
    std::string res{}, err{};
};

static void k23Run(K23Noise& c, double sigRms, size_t idx) {
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    w.stationaryNoise = static_cast<float>(std::sqrt(3.0) * sigRms * std::pow(10.0, -(std::isnan(c.noiseSnr) ? 50.0 : c.noiseSnr) / 20.0));
    // A brumm: alap, 2. harmonikus (fele), és a 3–9. páratlanok (0,2): az RMS-e humAmp · √(0,5 + 0,125 + 4 · 0,02)
    if (!std::isnan(c.humSnr)) w.humAmp = sigRms * std::pow(10.0, -c.humSnr / 20.0) / std::sqrt(0.705);
    w.humOdd = 0.2;
    w.humHz = c.hz;
    w.humJumpSec = c.jumpAt;
    w.humJumpGain = c.jumpGain;
    SessionDeps d = fakeDeps(w);
    d.tempDir = (std::filesystem::path(testTempDir()) / ("k23-" + std::to_string(idx))).string();
    std::error_code ec;
    std::filesystem::create_directories(d.tempDir, ec);
    MeasurementSession s(d);
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.targetType = "flat";
    cfg.channel = c.channel;
    cfg.levelDb = c.levelDb;
    cfg.removeHum = c.removeHum;
    std::string e;
    if (!s.startMeasurement(cfg, "mic1", e)) { c.err = e; return; }
    c.res = waitFor(w, s, "measurement_result", 60.0);
    while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::lock_guard<std::mutex> lk(w.mu);
    for (const auto& p : w.posts)
        if (c.err.empty() && p.find("measurement_error") != std::string::npos) c.err = p;
}

static void testK23HumNoise() {
    std::printf("[K23a] A zajhatár a hálózati brumm nélküli zajjal számol\n");
    // A szétválasztó: szélessávú zajból nem vesz el (fehér és mély hangok felé emelkedő), a brummot kiveszi
    {
        std::mt19937 rng(2323);
        std::normal_distribution<double> g(0.0, 1.0);
        const hum::Window win{ 0, 9600 };
        double worst = 0.0;
        for (int t = 0; t < 40; ++t) {
            std::vector<float> x(9600);
            double lp = 0.0;
            for (auto& v : x) { lp = 0.997 * lp + g(rng); v = static_cast<float>((t % 2 ? lp * 0.1 : g(rng)) * 0.01); }
            const double all = hum::splitNoise(x, win, 0.0, 48000).rms;
            for (double f0 : { 50.0, 59.95 }) worst = std::max(worst, 20.0 * std::log10(all / hum::splitNoise(x, win, f0, 48000).rms));
        }
        std::printf("   -> brumm nélküli zaj (fehér és barna, 80 eset): legfeljebb %.3f dB-lel kisebb\n", worst);
        CHECK(worst < 0.5, "K23a a szélessávú zaj nem csökken (%.3f dB)", worst);
        for (double f0 : { 49.9, 50.0, 60.08 }) {
            std::vector<float> x(9600);
            double nn = 0.0;
            for (size_t i = 0; i < x.size(); ++i) {
                const double ph = 2.0 * M_PI * f0 * static_cast<double>(i) / 48000.0 + 0.3, v = 0.001 * g(rng);
                nn += v * v;
                x[i] = static_cast<float>(0.01 * std::sqrt(2.0) * (std::sin(ph) + 0.3 * std::sin(3.0 * ph + 1.0) + 0.1 * std::sin(15.0 * ph)) + v);
            }
            nn = std::sqrt(nn / 9600.0);
            const auto n = hum::splitNoise(x, win, f0, 48000);
            const double dN = 20.0 * std::log10(n.rms / nn), dH = 20.0 * std::log10(n.humRms / (0.01 * std::sqrt(1.1)));
            std::printf("   -> %.2f Hz-es brumm 20 dB-lel a zaj fölött: zaj %+.2f dB, brumm %+.2f dB\n", f0, dN, dH);
            CHECK(std::fabs(dN) < 0.3 && std::fabs(dH) < 0.1, "K23a %.2f Hz: a zaj és a brumm szétválik (%.2f / %.2f dB)", f0, dN, dH);
        }
    }

    // A mérőjel szintje: csendes mérésből
    K23Noise ref{ "viszonyítás", "left", NAN, 40.0 };
    k23Run(ref, 0.1, 0);
    CHECK(!ref.res.empty(), "K23a viszonyítás: %s", ref.err.c_str());
    const double sig = 0.1 * std::pow(10.0, (jsonNum(ref.res, "snr_db") - 40.0) / 20.0);
    std::vector<K23Noise> cs = {
        { "brumm 8 dB, 50 Hz", "left", 8.0, NAN },
        { "brumm 8 dB, 60 Hz", "left", 8.0, NAN, 60.0 },
        { "brumm 8 dB, mindkettő", "both", 8.0, NAN },
        { "szélessávú 8 dB", "left", NAN, 8.0, 50.0, false },
        { "szélessávú 8 dB, kivonással", "left", NAN, 8.0, 50.0, false, 0.0, 1.0, true },
        { "brumm 5 + szélessávú 14 dB", "left", 5.0, 14.0 },
        { "brumm 5 + szélessávú 14 dB, 60 Hz", "left", 5.0, 14.0, 60.0 },
        { "brumm 5 + szélessávú 10 dB", "left", 5.0, 10.0, 50.0, false },
        { "ugró brumm 14 -> 8 dB, kivonással", "left", 14.0, 20.0, 50.0, true, 4.0, 2.0, true },
        { "ugró brumm 8 -> 14 dB, kivonással", "left", 8.0, 20.0, 50.0, true, 4.0, 0.5, true },
        { "brumm a mérőjel fölött", "left", -2.0, NAN, 50.0, false },
        { "állandó brumm, kivonással", "left", 8.0, 20.0, 50.0, true, 0.0, 1.0, true },
    };
    std::atomic<size_t> next{ 0 };
    std::vector<std::thread> pool;
    for (int t = 0; t < 6; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < cs.size();) k23Run(cs[i], sig, i + 1); });
    for (auto& t : pool) t.join();
    for (const auto& c : cs) {
        const double snr = c.res.empty() ? NAN : jsonNum(c.res, "snr_db");
        const std::string code = c.err.empty() ? "" : u2JsonStr(c.err, "error");
        std::printf("   -> %-36s %s%s, SNR %.1f dB%s\n", c.name, c.res.empty() ? "hiba " : "kész", code.c_str(), snr,
                    c.res.find("\"hum_rejected\":true") != std::string::npos ? ", a kapu elutasította" : "");
        if (!c.pass) { CHECK(c.res.empty() && code == "NOISY_ROOM", "K23a %s: NOISY_ROOM", c.name); continue; }
        CHECK(!c.res.empty(), "K23a %s: átmegy (%s)", c.name, c.err.c_str());
        CHECK(c.res.find("\"hum_hz\":" + std::to_string(static_cast<int>(c.hz))) != std::string::npos &&
                  c.res.find("\"hum_effect_db\":") != std::string::npos, "K23a %s: a brumm jelzése megmarad", c.name);
        // A kiírt viszony a szélessávú zajhoz képest: ±1 dB (ugró brummnál, ahol a jelből óvatosan vonunk ki, −1,5 dB)
        if (!std::isnan(c.noiseSnr)) CHECK(snr > c.noiseSnr - (c.jumpAt > 0.0 ? 1.5 : 1.0) && snr < c.noiseSnr + 1.0,
                                           "K23a %s: a kiírt SNR a brumm nélküli zajé (%.1f dB)", c.name, snr);
    }
}

static void testK23PartialRound() {
    std::printf("[K23b] Részleges ellenőrző kör: azonos helyek összevetése\n");
    using ee_analyzer::EqBandPod;
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    SessionDeps deps = fakeDeps(w);
    deps.warmup = false;
    deps.tempDir = (std::filesystem::path(testTempDir()) / "k23-kor").string();
    std::error_code ec;
    std::filesystem::create_directories(deps.tempDir, ec);
    deps.chainEq = [&w]() {
        std::lock_guard<std::mutex> lk(w.mu);
        ChainEq c;
        c.eqOn = true;
        for (const auto& b : w.chainEq) c.bands.push_back(u2Bell(b.freq, b.gainDb, b.q));
        return c;
    };
    MeasurementSession s(std::move(deps));
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.channel = "left";
    cfg.targetType = "flat";
    cfg.smoothingFraction = 6;
    std::string err;
    // Az 1. hely módusa a legerősebb: az egyhelyes érték rosszabb a háromhelyes átlagnál
    const float mode[3] = { 13.0f, 6.0f, 5.0f };
    auto measure = [&](int place, bool verify) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); w.roomL.acousticFilters = { { 1, 60.0f, mode[place], 4.0f } }; }
        CHECK(s.startMeasurement(cfg, "mic1", err, place > 0, verify), "K23b mérés indul (%s)", err.c_str());
        const std::string r = waitFor(w, s, "measurement_result", 20.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!r.empty(), "K23b eredmény érkezett");
        return r;
    };
    auto setChain = [&](const std::vector<EqBandPod>& bs) {
        std::lock_guard<std::mutex> lk(w.mu);
        w.chainEq.clear();
        for (const auto& b : bs) w.chainEq.push_back(toAutoEqBand(b));
    };
    auto stopOf = [](const std::string& r) { return u2JsonStr(r, "refine_stop_reason"); };

    // Az 1. hely nyers maradéka a saját görbéjéből (a cél 0 dB, a görbe 1/6 oktávos): ezt kell a részleges körnek „előtte”-ként adnia
    const std::string b1 = measure(0, false);
    double ss = 0.0;
    int n = 0;
    {
        const auto f = jsonArr(b1, "freqs"), m = jsonArr(b1, "measured_dbs");
        for (size_t i = 0; i < f.size() && i < m.size(); ++i) if (f[i] >= 30.0 && f[i] <= 500.0) { ss += m[i] * m[i]; ++n; }
    }
    const double raw1 = std::sqrt(ss / std::max(1, n));
    measure(1, false);
    const std::string b3 = measure(2, false);
    std::vector<EqBandPod> chain = u2JsonBands(b3, "bands");
    for (auto& b : chain) b.gainDb *= 0.4f;   // a felhasználó gyengébben alkalmazta: van mit javítani

    setChain(chain);
    const std::string r1a = measure(0, true);
    const double before1 = jsonNum(r1a, "verify_before_residual_rms_db"), res1 = jsonNum(r1a, "verify_residual_rms_db");
    measure(1, true);
    const std::string r1c = measure(2, true);
    const double before3 = jsonNum(r1c, "verify_before_residual_rms_db"), res3 = jsonNum(r1c, "verify_residual_rms_db");
    std::printf("   -> 1. kör: nyers %.2f dB az 1. helyen (várt %.2f), %.2f dB három helyen; maradék %.2f / %.2f dB\n", before1, raw1,
                before3, res1, res3);
    CHECK(std::fabs(before1 - raw1) < 0.05, "K23b az 1. hely után a nyers érték is az 1. helyé (%.2f / %.2f dB)", before1, raw1);
    CHECK(before1 > before3 + 0.5, "K23b a teljes körnél a három hely átlaga (%.2f / %.2f dB)", before1, before3);

    // 2. kör, erősebb vágással: az 1. helyen javul, de a maradéka nagyobb az előző kör háromhelyes átlagánál
    for (auto& b : chain) b.gainDb *= 1.35f;
    setChain(chain);
    const std::string r2a = measure(0, true);
    const double cur2 = jsonNum(r2a, "refine_rms_db"), prev2 = jsonNum(r2a, "refine_prev_rms_db");
    std::printf("   -> 2. kör, 1. hely: %.2f -> %.2f dB; leállás: „%s”\n", prev2, cur2, stopOf(r2a).c_str());
    CHECK(static_cast<int>(jsonNum(r2a, "verify_round")) == 2 && cur2 > res3 - 0.3, "K23b a régi összevetés itt leállna (%.2f / %.2f dB)", cur2, res3);
    CHECK(std::fabs(prev2 - res1) < 0.02 && cur2 < prev2 - 0.3, "K23b az előző kör 1. helyével vetjük össze (%.2f / %.2f dB)", prev2, res1);
    CHECK(stopOf(r2a) != "no_improvement", "K23b a 2. kör 1. helye után nincs no_improvement");
    measure(1, true);
    const std::string r2c = measure(2, true);
    CHECK(std::fabs(jsonNum(r2c, "refine_prev_rms_db") - res3) < 0.02 && stopOf(r2c) != "no_improvement",
          "K23b a teljes, javuló 2. kör az 1. teljes körrel vetődik össze, nincs no_improvement (%s)", stopOf(r2c).c_str());

    // 3. kör, érdemi változás nélkül: csak a teljes kör után no_improvement
    for (auto& b : chain) b.gainDb += 0.1f;
    setChain(chain);
    const std::string r3a = measure(0, true), r3b = measure(1, true), r3c = measure(2, true);
    std::printf("   -> 3. kör javulás nélkül: „%s”, „%s”, „%s”\n", stopOf(r3a).c_str(), stopOf(r3b).c_str(), stopOf(r3c).c_str());
    CHECK(jsonNum(r3a, "refine_prev_rms_db") - jsonNum(r3a, "refine_rms_db") < 0.3 && stopOf(r3a) != "no_improvement" &&
              stopOf(r3b) != "no_improvement", "K23b javulás nélkül sem áll le no_improvement-tel részleges kör után");
    CHECK(stopOf(r3c) == "no_improvement", "K23b teljes kör után, javulás nélkül: no_improvement (%s)", stopOf(r3c).c_str());
}

/**
 * A szoba zengései és az állandó zajok (room_resonances.hpp). A számított szoba útja a mérésé: mérőjel a szobán át,
 * zajjal és brummal, majd farinaDeconvolve; a csend ugyanabból a felvételből jön.
 */
namespace zenges {

struct Mode { double hz, t60, gain, phase; };   // gain: a csúcs magassága a közvetlen hanghoz képest

struct Setup {
    uint32_t sr = 48000;
    std::vector<Mode> modes;
    double noiseRms = 0.0;
    double humAmp = 0.0, humHz = 50.0;   // állandó szinusz a mikrofonnál, a felvétel elejétől a végéig
    double sweepSec = 3.0, tailSec = 1.5;
    unsigned seed = 1;
};

struct Take {
    std::vector<float> before, after, ir, inv, slice;
    double peak = 0.0;
};

constexpr double kLead = 1.0, kDelay = 0.013, kF1 = 10.0, kF2 = 20000.0;
constexpr float kAmp = 0.1f;

static std::vector<double> convolve(const std::vector<float>& a, const std::vector<double>& b) {
    size_t n = 1;
    while (n < a.size() + b.size()) n <<= 1;
    std::vector<std::complex<double>> A(n), B(n);
    for (size_t i = 0; i < a.size(); ++i) A[i] = a[i];
    for (size_t i = 0; i < b.size(); ++i) B[i] = b[i];
    fftRadix2(A, false);
    fftRadix2(B, false);
    for (size_t i = 0; i < n; ++i) A[i] *= B[i];
    fftRadix2(A, true);
    std::vector<double> y(a.size() + b.size() - 1);
    for (size_t i = 0; i < y.size(); ++i) y[i] = A[i].real();
    return y;
}

static Take record(const Setup& s) {
    const double fs = s.sr;
    std::vector<double> h(static_cast<size_t>((kDelay + 2.5) * fs), 0.0);
    const size_t d0 = static_cast<size_t>(std::lround(kDelay * fs));
    h[d0] = 1.0;
    for (const auto& m : s.modes) {
        const double d = std::log(1000.0) / m.t60, A = 2.0 * d * m.gain / fs;
        for (size_t i = d0; i < h.size(); ++i) {
            const double t = static_cast<double>(i - d0) / fs;
            h[i] += A * std::exp(-d * t) * std::cos(2.0 * M_PI * m.hz * t + m.phase);
        }
    }
    const auto sweep = generateLogSweep(kF1, kF2, s.sweepSec, s.sr, kAmp);
    const auto wet = convolve(sweep, h);
    const size_t lead = static_cast<size_t>(kLead * fs);
    std::vector<float> rec(lead + sweep.size() + static_cast<size_t>(s.tailSec * fs), 0.0f);
    std::mt19937 rng(s.seed);
    std::normal_distribution<double> g(0.0, 1.0);
    for (size_t i = 0; i < rec.size(); ++i) {
        double v = i >= lead && i - lead < wet.size() ? wet[i - lead] : 0.0;
        v += s.humAmp * std::sin(2.0 * M_PI * s.humHz * static_cast<double>(i) / fs + 0.7);
        if (s.noiseRms > 0.0) v += s.noiseRms * g(rng);
        rec[i] = static_cast<float>(v);
    }
    Take t;
    const size_t w = static_cast<size_t>(0.8 * fs);
    t.before.assign(rec.begin() + static_cast<std::ptrdiff_t>(lead - w), rec.begin() + static_cast<std::ptrdiff_t>(lead));
    t.after.assign(rec.end() - static_cast<std::ptrdiff_t>(w), rec.end());
    t.inv = generateInverseFilter(kF1, kF2, s.sweepSec, s.sr, kAmp);
    const FarinaResult f = farinaDeconvolve(rec, t.inv, s.sr, deconvPreMs(s.sweepSec, kF1, kF2, 5.0), 300.0, true,
                                            deconvPreMs(s.sweepSec, kF1, kF2, kLongIrPreMs));
    CHECK(f.ok, "zengés: a dekonvolúció sikerül");
    t.ir = f.longIr;
    t.peak = f.longPeak;
    t.slice = f.ir;
    return t;
}

static std::vector<FreqPoint> grid240() {
    std::vector<FreqPoint> g;
    for (int i = 0; i < 240; ++i) g.push_back({ static_cast<float>(20.0 * std::pow(1000.0, i / 239.0)), 0.0f, 0.0f });
    return g;
}

static NoiseProfile profile(const Take& t, uint32_t sr) { return computeNoiseProfile(t.before, t.after, sr, t.inv, grid240()); }

static const Resonance* nearest(const ResonanceResult& r, double hz, double tol) {
    const Resonance* best = nullptr;
    for (const auto& i : r.items)
        if (std::fabs(i.hz - hz) <= tol && (!best || std::fabs(i.hz - hz) < std::fabs(best->hz - hz))) best = &i;
    return best;
}

static const SteadyNoise* noiseAt(const std::vector<SteadyNoise>& v, double hz) {
    for (const auto& s : v)
        if (std::fabs(s.hz - hz) < 0.5) return &s;
    return nullptr;
}

static void print(const ResonanceResult& r) {
    for (const auto& i : r.items) {
        std::string fl;
        for (const auto& n : resonanceFlagNames(i.flags)) fl += " " + n;
        std::printf("      %7.2f ± %.2f Hz  %+5.1f dB  T60 %.3f ± %.3f s  zaj fölött %.0f dB, illesztés %.0f dB%s%s\n", i.hz, i.hzErr,
                    i.levelDb, i.t60Sec, i.t60ErrSec, i.snrDb, i.fitDb, i.reliable ? "" : "  ≈", fl.c_str());
    }
    for (const auto& s : r.noises)
        std::printf("      állandó zaj: %.2f Hz (%d Hz × %d), %.0f dB a környezete fölött%s\n", s.hz, s.mainsHz, s.harmonic, s.lineDb,
                    s.uncertain ? ", bizonytalan" : "");
}

static const std::vector<Mode> kRoom = { { 37.6, 0.80, 2.5, 0.4 }, { 62.0, 0.50, 3.0, 2.0 }, { 88.0, 0.40, 2.0, -1.0 },
                                         { 121.0, 0.30, 2.2, 0.0 }, { 135.0, 0.35, 2.5, -2.2 } };

/** Minden módus megvan, a tűrésen belül, megbízható jelzéssel; más megbízható tétel nincs. */
static void checkRoom(const ResonanceResult& r, const std::vector<Mode>& room, double hzTol, double relTol, const char* what) {
    CHECK(r.ok, "%s: van eredmény (%s)", what, r.reason.c_str());
    for (const auto& m : room) {
        const Resonance* f = nearest(r, m.hz, 2.0);
        CHECK(f, "%s: a %.1f Hz-es zengés megvan", what, m.hz);
        CHECK(std::fabs(f->hz - m.hz) <= hzTol, "%s: %.1f Hz helye (%.2f Hz)", what, m.hz, f->hz);
        CHECK(std::fabs(f->t60Sec / m.t60 - 1.0) <= relTol, "%s: %.1f Hz lecsengése (%.3f s, várt %.3f s)", what, m.hz, f->t60Sec, m.t60);
        CHECK(f->reliable, "%s: %.1f Hz megbízható", what, m.hz);
    }
    for (const auto& i : r.items) {
        const bool real = std::any_of(room.begin(), room.end(), [&](const Mode& m) { return std::fabs(m.hz - i.hz) < 2.0; });
        CHECK(real || !i.reliable, "%s: nincs kitalált megbízható zengés (%.1f Hz)", what, i.hz);
    }
}

static void knownModes() {
    std::printf("[Zengés 1] Számított szoba ismert zengésekkel\n");
    Setup s;
    s.modes = kRoom;
    s.noiseRms = 0.0001;
    const Take t = record(s);
    const NoiseProfile np = profile(t, s.sr);
    CHECK(np.ok && np.lines.empty(), "a tiszta csendben nincs állandó vonal");
    const ResonanceResult r = computeResonances(t.ir, t.peak, s.sr, &np);
    print(r);
    checkRoom(r, kRoom, 0.3, 0.03, "számított szoba");
    CHECK(r.items.size() == kRoom.size() && r.noises.empty(), "pontosan %zu zengés, állandó zaj nélkül", kRoom.size());
    CHECK(std::fabs(r.preMs - 100.0) < 0.1 && std::fabs(r.preMinHz - 50.0) < 0.1, "a csúcs előtti rész 0,1 s, 50 Hz-től használható");
    // A szint: a szoba képletből számolt átvitele a ±fél oktávos környezet mediánjához képest
    auto roomDb = [&](double f) {
        std::complex<double> H(1.0, 0.0);
        for (const auto& m : kRoom) {
            const double d = std::log(1000.0) / m.t60;
            const std::complex<double> j(0.0, 1.0);
            H += d * m.gain * (std::polar(1.0, m.phase) / (d + j * (2.0 * M_PI * (f - m.hz))) +
                               std::polar(1.0, -m.phase) / (d + j * (2.0 * M_PI * (f + m.hz))));
        }
        return 20.0 * std::log10(std::abs(H));
    };
    for (const auto& m : kRoom) {
        const Resonance* f = nearest(r, m.hz, 1.0);
        std::vector<double> nb;
        const double skip = std::max(2.2 / m.t60, m.hz * 0.0595);
        for (double q = m.hz / std::sqrt(2.0); q <= m.hz * std::sqrt(2.0); q *= 1.005)
            if (std::fabs(q - m.hz) > skip) nb.push_back(roomDb(q));
        std::sort(nb.begin(), nb.end());
        const double want = roomDb(m.hz) - nb[nb.size() / 2];
        CHECK(std::fabs(f->levelDb - want) < 1.0, "%.1f Hz szintje a környezetéhez képest %.1f dB (várt %.1f dB)", m.hz, f->levelDb, want);
    }
    // Egymáshoz közeli két zengés (4 Hz): vagy jó az érték, vagy nem megbízható
    s.modes = { { 60.0, 0.50, 2.5, 0.0 }, { 64.0, 0.45, 2.5, 1.5 }, { 110.0, 0.40, 2.0, 0.0 } };
    const Take t2 = record(s);
    const ResonanceResult r2 = computeResonances(t2.ir, t2.peak, s.sr);
    print(r2);
    CHECK(nearest(r2, 60.0, 0.5) || nearest(r2, 64.0, 0.5), "a közeli zengések közül legalább egy megvan");
    for (const auto& i : r2.items) {
        if (!i.reliable) continue;
        const bool good = std::any_of(s.modes.begin(), s.modes.end(), [&](const Mode& m) {
            return std::fabs(m.hz - i.hz) < 0.3 && std::fabs(i.t60Sec / m.t60 - 1.0) < 0.1;
        });
        CHECK(good, "közeli zengések: ami megbízható, az jó is (%.2f Hz, %.3f s)", i.hz, i.t60Sec);
    }
}

static void sampleRates() {
    std::printf("[Zengés 2] 44,1–192 kHz\n");
    for (uint32_t sr : { 44100u, 88200u, 96000u, 192000u }) {
        Setup s;
        s.sr = sr;
        s.modes = kRoom;
        s.noiseRms = 0.0001;
        s.humAmp = 0.003;
        const Take t = record(s);
        const NoiseProfile np = profile(t, sr);
        const ResonanceResult r = computeResonances(t.ir, t.peak, sr, &np);
        const std::string what = std::to_string(sr) + " Hz";
        checkRoom(r, kRoom, 0.3, 0.05, what.c_str());
        CHECK(noiseAt(r.noises, 50.0) && !nearest(r, 50.0, 2.0), "%s: az 50 Hz-es brumm zaj, nem zengés", what.c_str());
    }
    std::printf("   -> 4 mintavétel: minden zengés 0,3 Hz-en és 5 %%-on belül\n");
}

static void steadyNoise() {
    std::printf("[Zengés 3] Állandó zaj és zengés szétválasztása\n");
    // Erős 50 Hz-es brumm
    Setup s;
    s.modes = kRoom;
    s.noiseRms = 0.0001;
    s.humAmp = 0.01;
    const Take t = record(s);
    const NoiseProfile np = profile(t, s.sr);
    CHECK(np.ok && np.lines.size() == 1 && std::fabs(np.lines[0].hz - 50.0) < 0.05 && np.lines[0].mainsHz == 50 &&
              np.lines[0].harmonic == 1 && !np.lines[0].uncertain, "a csendben egyetlen vonal: 50 Hz, hálózati, igazolt");
    for (int withProfile = 1; withProfile >= 0; --withProfile) {
        const ResonanceResult r = computeResonances(t.ir, t.peak, s.sr, withProfile ? &np : nullptr);
        std::printf("   -> %s\n", withProfile ? "a mérés előtti csenddel:" : "csak az impulzusválaszból:");
        print(r);
        checkRoom(r, kRoom, 0.3, 0.05, "brumm mellett");
        const SteadyNoise* h = noiseAt(r.noises, 50.0);
        CHECK(h && h->inIr && h->mainsHz == 50 && h->before == Seen::Yes && !h->uncertain, "az 50 Hz állandó zaj, előtte is ott volt");
        CHECK(!nearest(r, 50.0, 2.5), "az 50 Hz nincs a zengések között");
    }
    // 30 Hz-es állandó zaj: csak az impulzusválaszból bizonytalan (0,1 s-ba 3 periódus fér), a csenddel biztos
    s.humHz = 30.0;
    const Take t30 = record(s);
    const NoiseProfile np30 = profile(t30, s.sr);
    const ResonanceResult a = computeResonances(t30.ir, t30.peak, s.sr);
    const ResonanceResult b = computeResonances(t30.ir, t30.peak, s.sr, &np30);
    print(a);
    const SteadyNoise *na = noiseAt(a.noises, 30.0), *nb = noiseAt(b.noises, 30.0);
    CHECK(na && na->before == Seen::Unknown && na->uncertain && na->mainsHz == 0, "30 Hz csak a válaszból: bizonytalan");
    CHECK(nb && nb->before == Seen::Yes && !nb->uncertain, "30 Hz a mérés előtti csenddel: igazolt");
    CHECK(!nearest(a, 30.0, 2.5) && !nearest(b, 30.0, 2.5), "a 30 Hz-es zaj egyik esetben sem zengés");
    checkRoom(b, kRoom, 0.3, 0.05, "30 Hz-es zaj mellett");
    // Brumm pontosan egy zengésen: megbízhatónak nem mondhatja
    s.humHz = 50.0;
    s.modes = { { 50.0, 0.6, 2.5, 0.0 }, { 88.0, 0.4, 2.0, 0.0 } };
    for (double amp : { 0.001, 0.01 }) {
        s.humAmp = amp;
        const Take tm = record(s);
        const NoiseProfile pm = profile(tm, s.sr);
        const ResonanceResult r = computeResonances(tm.ir, tm.peak, s.sr, &pm);
        print(r);
        CHECK(noiseAt(r.noises, 50.0), "brumm egy zengésen: a zaj megvan");
        const Resonance* f = nearest(r, 50.0, 2.5);
        CHECK(!f || (!f->reliable && (f->flags & kResNearNoise)), "brumm egy zengésen: a zengés bizonytalan");
        const Resonance* o = nearest(r, 88.0, 0.3);
        CHECK(o && std::fabs(o->t60Sec / 0.4 - 1.0) < 0.05, "a távoli zengést nem érinti");
    }
    // Hosszan zengő, de lecsengő módus nem állandó zaj
    s.modes = { { 45.0, 2.0, 2.5, 0.0 }, { 88.0, 0.4, 2.0, 0.0 } };
    s.humAmp = 0.0;
    const Take tl = record(s);
    const ResonanceResult l = computeResonances(tl.ir, tl.peak, s.sr);
    print(l);
    CHECK(l.noises.empty(), "a 2 s-os lecsengés nem állandó zaj");
    const Resonance* f = nearest(l, 45.0, 0.3);
    CHECK(f && std::fabs(f->t60Sec / 2.0 - 1.0) < 0.1, "a 2 s-os lecsengés megvan");
}

static void noisyAndShort() {
    std::printf("[Zengés 4] Zajos mérés és rövid ablak: a bizonytalan érték jelölve\n");
    int reliable = 0, uncertain = 0, reliableQuiet = 0;
    for (double noise : { 0.0003, 0.003, 0.01, 0.03 })
        for (unsigned seed = 1; seed <= 4; ++seed) {
            Setup s;
            s.modes = kRoom;
            s.noiseRms = noise;
            s.seed = seed;
            const Take t = record(s);
            const NoiseProfile np = profile(t, s.sr);
            const ResonanceResult r = computeResonances(t.ir, t.peak, s.sr, &np);
            CHECK(r.ok, "zajos mérésből is van válasz");
            for (const auto& i : r.items) {
                if (!i.reliable) { ++uncertain; CHECK(i.flags != 0, "a bizonytalannak van oka"); continue; }
                ++reliable;
                if (noise < 0.001) ++reliableQuiet;
                const bool good = std::any_of(kRoom.begin(), kRoom.end(), [&](const Mode& m) {
                    return std::fabs(m.hz - i.hz) < 1.5 * i.hzErr && std::fabs(i.t60Sec - m.t60) < 1.5 * i.t60ErrSec;
                });
                CHECK(good, "zaj %.4f, mag %u: ami megbízható, az jó is (%.2f Hz, %.3f s)", noise, seed, i.hz, i.t60Sec);
            }
        }
    std::printf("   -> 16 zajos mérés: %d megbízható (mind jó), %d bizonytalan\n", reliable, uncertain);
    CHECK(reliableQuiet == 4 * static_cast<int>(kRoom.size()), "kis zajnál minden zengés megbízható (%d)", reliableQuiet);
    CHECK(uncertain > 0, "nagy zajnál van bizonytalan");
    // Szoba nélkül, csak zaj: nincs megbízható zengés
    for (unsigned seed = 1; seed <= 6; ++seed) {
        Setup s;
        s.noiseRms = 0.003;
        s.seed = seed;
        const Take t = record(s);
        const ResonanceResult r = computeResonances(t.ir, t.peak, s.sr);
        CHECK(r.ok && std::none_of(r.items.begin(), r.items.end(), [](const Resonance& i) { return i.reliable; }),
              "zengés nélküli szobában nincs megbízható zengés (mag %u)", seed);
    }
    // Rövid ablak: 0,33 s válasz a csúcs után
    Setup s;
    s.modes = kRoom;
    s.noiseRms = 0.0001;
    Take t = record(s);
    t.ir.resize(static_cast<size_t>(t.peak + 0.33 * s.sr));
    const ResonanceResult r = computeResonances(t.ir, t.peak, s.sr);
    print(r);
    CHECK(r.ok && r.windowMs < 400.0, "a rövid válaszból is van eredmény");
    for (const auto& i : r.items) CHECK(!i.reliable && (i.flags & kResShortWindow), "rövid ablak: %.1f Hz bizonytalan", i.hz);
}

/** Valószerű szoba: téglalap, sok (részben egymásba érő) módus. A „megbízható” jelzés itt a legkönnyebben téved. */
static void crowdedRooms() {
    std::printf("[Zengés 5] Sok módusú szobák: mennyire igaz a „megbízható”\n");
    int good = 0, bad = 0, unsure = 0;
    for (unsigned s = 1; s <= 16; ++s) {
        std::mt19937 rng(1000 + s);
        auto u = [&rng] { return static_cast<double>(rng()) / 4294967296.0; };
        double L[3];
        L[0] = 3.5 + 2.5 * u();
        L[1] = 2.8 + 1.7 * u();
        L[2] = 2.4 + 0.5 * u();
        const double tLow = 0.5 + 0.5 * u(), tHigh = 0.2 + 0.25 * u();
        Setup q;
        for (int a = 0; a < 8; ++a)
            for (int b = 0; b < 7; ++b)
                for (int c = 0; c < 6; ++c) {
                    const double f = 171.5 * std::sqrt(a * a / (L[0] * L[0]) + b * b / (L[1] * L[1]) + c * c / (L[2] * L[2]));
                    if (f < 18.0 || f > 260.0) continue;
                    Mode m;
                    m.hz = f;
                    m.t60 = (tLow + (tHigh - tLow) * std::min(1.0, (f - 18.0) / 150.0)) * (0.85 + 0.3 * u());
                    m.gain = 0.3 + 2.5 * u() * u();
                    m.phase = 2.0 * M_PI * u();
                    q.modes.push_back(m);
                }
        q.noiseRms = 0.001;
        q.humAmp = 0.002;
        q.seed = s;
        const Take t = record(q);
        const NoiseProfile np = profile(t, q.sr);
        const ResonanceResult r = computeResonances(t.ir, t.peak, q.sr, &np);
        const SteadyNoise* h = noiseAt(r.noises, 50.0);
        CHECK(h && !h->uncertain, "%u. szoba: a brumm megvan", s);
        for (const auto& i : r.items) {
            if (!i.reliable) { ++unsure; continue; }
            const bool ok = std::any_of(q.modes.begin(), q.modes.end(), [&](const Mode& m) {
                return std::fabs(m.hz - i.hz) < 2.0 * i.hzErr + 0.1 && std::fabs(i.t60Sec / m.t60 - 1.0) < 0.2;
            });
            ++(ok ? good : bad);
        }
    }
    std::printf("   -> 16 szoba: megbízható és jó %d, megbízható és téves %d, bizonytalan %d\n", good, bad, unsure);
    CHECK(good >= 8, "van megbízható zengés (%d)", good);
    CHECK(bad * 10 <= good + bad, "a megbízható értékek legfeljebb tizede téves (%d / %d)", bad, good + bad);
}

static void badInput() {
    std::printf("[Zengés 6] Üres és hibás bemenet\n");
    const uint32_t sr = 48000;
    std::vector<float> ir(sr, 0.0f);
    auto reason = [&](const std::vector<float>& x, double pk, uint32_t r, ResonanceParams p = {}) {
        const ResonanceResult q = computeResonances(x, pk, r, nullptr, p);
        CHECK(!q.ok && q.items.empty() && q.noises.empty(), "hibás bemenetből nincs lista");
        return q.reason;
    };
    CHECK(reason({}, 0.0, sr) == "empty", "üres válasz");
    CHECK(reason(ir, 4800.0, sr) == "silent", "csupa nulla");
    ir[4800] = 1.0f;
    CHECK(reason(ir, 4800.0, 0) == "bad_input" && reason(ir, 4800.0, 4000) == "bad_input", "hibás mintavétel");
    CHECK(reason(ir, -1.0, sr) == "bad_input" && reason(ir, 1e9, sr) == "bad_input" && reason(ir, NAN, sr) == "bad_input", "hibás csúcshely");
    ResonanceParams p;
    p.fMin = 300.0;
    CHECK(reason(ir, 4800.0, sr, p) == "bad_input", "fordított sáv");
    CHECK(reason(std::vector<float>(ir.begin(), ir.begin() + 9600), 4800.0, sr) == "short_ir", "rövid válasz");
    CHECK(reason({ 1.0f, 0.5f, 0.1f }, 0.0, sr) == "short_ir", "három minta");
    ir[100] = NAN;
    CHECK(reason(ir, 4800.0, sr) == "not_finite", "nem szám");
    ir[100] = 0.0f;
    const ResonanceResult one = computeResonances(ir, 4800.0, sr);   // egyetlen impulzus: nincs mit felsorolni
    CHECK(one.ok && one.items.empty() && one.noises.empty(), "puszta impulzus: üres lista");

    const auto inv = generateInverseFilter(kF1, kF2, 1.0, sr, kAmp);
    std::vector<float> q(sr / 2);
    std::mt19937 rng(5);
    std::normal_distribution<float> g(0.0f, 0.001f);
    for (auto& v : q) v = g(rng);
    auto why = [&](const std::vector<float>& b, uint32_t r, const std::vector<float>& i, const std::vector<FreqPoint>& gr) {
        const NoiseProfile n = computeNoiseProfile(b, {}, r, i, gr);
        CHECK(!n.ok && n.curve.empty() && n.lines.empty(), "hibás bemenetből nincs zajgörbe");
        return n.reason;
    };
    CHECK(why({}, sr, inv, grid240()) == "no_silence", "nincs csend");
    CHECK(why(std::vector<float>(100, 0.1f), sr, inv, grid240()) == "short_silence", "rövid csend");
    CHECK(why(std::vector<float>(sr / 2, 0.25f), sr, inv, grid240()) == "digital_silence", "digitális csend");
    CHECK(why(q, sr, {}, grid240()) == "bad_input" && why(q, sr, inv, {}) == "bad_input" && why(q, 0, inv, grid240()) == "bad_input", "hiányzó adat");
    std::vector<float> bad = q;
    bad[7] = INFINITY;
    CHECK(why(bad, sr, inv, grid240()) == "not_finite", "nem véges minta");
    const NoiseProfile shortOne = computeNoiseProfile(std::vector<float>(q.begin(), q.begin() + 9600), {}, sr, inv, grid240());
    CHECK(shortOne.ok && shortOne.uncertain && shortOne.segments == 1 && std::fabs(shortOne.trustLowHz - 20.0) < 0.1,
          "0,2 s-os csend: van görbe, bizonytalan jelzéssel, 20 Hz-től");
}

static void noiseCurve() {
    std::printf("[Zengés 7] Zajgörbe: annyi, amennyi zaj a mért görbében tényleg van\n");
    // A dekonvolúció lineáris: a zajos és a zajtalan felvétel szeletének különbsége a zaj járuléka
    for (uint32_t sr : { 48000u, 96000u }) {
        Setup s;
        s.sr = sr;
        s.modes = kRoom;
        const Take clean = record(s);
        const auto grid = grid240();
        std::vector<double> real(grid.size(), 0.0), est(grid.size(), 0.0);
        double humReal = 0.0, humEst = 0.0;
        const int runs = sr == 48000 ? 8 : 4;
        size_t i50 = 0;
        for (size_t i = 0; i < grid.size(); ++i)
            if (std::fabs(grid[i].freq - 50.0f) < std::fabs(grid[i50].freq - 50.0f)) i50 = i;
        for (int k = 0; k < runs; ++k) {
            s.noiseRms = 0.002;
            s.humAmp = 0.0;
            s.seed = 100 + static_cast<unsigned>(k);
            for (int hum = 0; hum < 2; ++hum) {
                if (hum) { s.noiseRms = 0.00002; s.humAmp = 0.004; }
                const Take t = record(s);
                CHECK(t.slice.size() == clean.slice.size() && std::fabs(t.peak - clean.peak) < 1.0, "azonos szelet");
                std::vector<float> diff(t.slice.size());
                for (size_t i = 0; i < diff.size(); ++i) diff[i] = t.slice[i] - clean.slice[i];
                const auto fr = calculateFrequencyResponse(diff, sr, 240);
                const NoiseProfile np = profile(t, sr);
                CHECK(np.ok && np.curve.size() == grid.size() && np.segments == 3 && !np.uncertain, "a görbe a kapott rácson van");
                if (hum) {
                    humReal += std::pow(10.0, fr[i50].magDb / 10.0) / runs;
                    humEst += std::pow(10.0, np.curve[i50].magDb / 10.0) / runs;
                } else {
                    for (size_t i = 0; i < grid.size(); ++i) {
                        real[i] += std::pow(10.0, fr[i].magDb / 10.0);
                        est[i] += std::pow(10.0, np.curve[i].magDb / 10.0);
                    }
                }
            }
        }
        double worst = 0.0;
        for (size_t a = 0; a + 48 <= grid.size(); a += 48) {   // két oktávonként
            double r = 0.0, e = 0.0;
            for (size_t i = a; i < a + 48; ++i) { r += real[i]; e += est[i]; }
            const double d = 10.0 * std::log10(e / r);
            std::printf("   -> %u Hz, %5.0f–%5.0f Hz: becslés − tényleges %+.2f dB\n", sr, grid[a].freq, grid[a + 47].freq, d);
            worst = std::max(worst, std::fabs(d));
        }
        const double dh = 10.0 * std::log10(humEst / humReal);
        std::printf("   -> 50 Hz-es brumm szintje: %+.2f dB\n", dh);
        CHECK(worst < 1.5, "a zajgörbe a tényleges zajjal egyezik (%.2f dB)", worst);
        CHECK(std::fabs(dh) < 1.0, "a brumm szintje a mért görbe skáláján (%.2f dB)", dh);
    }
    // A 0 dB és a kalibráció ugyanúgy hat, mint a mért görbén
    Setup s;
    s.noiseRms = 0.002;
    const Take t = record(s);
    NoiseProfileParams p;
    p.refDb = 7.0;
    const auto plain = profile(t, s.sr);
    const auto moved = computeNoiseProfile(t.before, t.after, s.sr, t.inv, grid240(), { { 20.0f, 3.0f, 0.0f }, { 20000.0f, 3.0f, 0.0f } }, p);
    for (size_t i = 0; i < plain.curve.size(); ++i)
        CHECK(std::fabs(plain.curve[i].magDb - moved.curve[i].magDb - 10.0f) < 0.01f, "a szintigazítás és a kalibráció levonva");
}

/** Mennyi látszik a csúcs ELŐTT akkor is, ha ott nincs semmi: a dekonvolúció szétterülése a sáv alján (kiírás). */
static void preRollSpread() {
    std::printf("[Zengés 8] A csúcs előtti 0,1 s a sáv alján, zaj nélkül\n");
    for (double sec : { 1.0, 3.0, 8.0 }) {
        Setup s;
        s.modes = kRoom;
        s.sweepSec = sec;
        const Take t = record(s);
        const ResonanceResult r = computeResonances(t.ir, t.peak, s.sr);
        const reso::LowBand lb = reso::lowBand(t.ir, s.sr, t.peak);
        const size_t pre = lb.at(-0.004), a = lb.at(0.02), b = lb.at(0.02 + r.preMs * 0.001);
        std::printf("   -> %.0f s-os mérőjel: a csúcs előtt %.0f ms, %.0f Hz-től használható;", sec, r.preMs, r.preMinHz);
        for (double f : { 20.0, 25.0, 30.0, 37.6, 50.0, 60.0 }) {
            const double w = 2.0 * M_PI * f / lb.fs;
            std::printf(" %.0f Hz: %.0f dB", f, 20.0 * std::log10(reso::fitSine(lb.y, { { 0, pre } }, w).amp / reso::fitSine(lb.y, { { a, b } }, w).amp));
        }
        std::printf("\n");
        print(r);
        CHECK(r.ok && r.noises.empty(), "%.0f s: a szétterülés nem állandó zaj", sec);
        if (sec > 1.0) { checkRoom(r, kRoom, 0.3, 0.05, "más hosszú mérőjel"); continue; }
        // Az 1 s-os mérőjel pontatlanabb: minden zengés szerepel, és ami megbízható, az jó is
        for (const auto& m : kRoom) {
            const Resonance* f = nearest(r, m.hz, 3.0);
            CHECK(f, "1 s-os mérőjel: a %.1f Hz-es zengés szerepel", m.hz);
            CHECK(!f->reliable || (std::fabs(f->hz - m.hz) < 0.3 && std::fabs(f->t60Sec / m.t60 - 1.0) < 0.05), "1 s-os mérőjel: %.1f Hz", m.hz);
        }
    }
}

/** Futási idő processzoridőben (nem teszt). */
static void timing() {
    for (uint32_t sr : { 48000u, 192000u })
        for (double tail : { 1.5, 4.0 }) {
            Setup s;
            s.sr = sr;
            s.tailSec = tail;
            s.modes = kRoom;
            s.modes.insert(s.modes.end(), { { 45.0, 0.6, 2.0, 1.0 }, { 71.0, 0.5, 2.0, 0.0 }, { 80.0, 0.4, 2.0, 2.0 }, { 99.0, 0.4, 2.0, 1.0 },
                                            { 110.0, 0.35, 2.0, 0.5 }, { 148.0, 0.3, 2.0, 0.0 }, { 160.0, 0.3, 2.0, 1.2 }, { 175.0, 0.3, 2.0, 2.2 } });
            s.noiseRms = 0.0003;
            s.humAmp = 0.003;
            const Take t = record(s);
            constexpr int kRuns = 10;
            std::clock_t c = std::clock();
            NoiseProfile np;
            for (int i = 0; i < kRuns; ++i) np = profile(t, sr);
            const double a = 1000.0 * static_cast<double>(std::clock() - c) / CLOCKS_PER_SEC / kRuns;
            c = std::clock();
            size_t n = 0;
            for (int i = 0; i < kRuns; ++i) n = computeResonances(t.ir, t.peak, sr, &np).items.size();
            const double b = 1000.0 * static_cast<double>(std::clock() - c) / CLOCKS_PER_SEC / kRuns;
            std::printf("%6u Hz, %.1f s válasz: zajgörbe %.1f ms, zengések %.1f ms processzoridő (%zu tétel)\n", sr,
                        static_cast<double>(t.ir.size()) / sr, a, b, n);
        }
}

/**
 * A bekötés a mérésvezénylőn át: a csend elemzése a ponttal él (mentésben is), a "resonances" válasz és a noise_dbs.
 * A 37 Hz-es zengés egy csengő szűrő: a pólusának csillapítása π·f / (Q·A), ahol A = 10^(dB/40).
 */
static void session() {
    std::printf("[Zengés 9] A mérésvezénylőben: resonances válasz, noise_dbs, mentés\n");
    namespace js = ee_analyzer::json;
    FakeWorld w;
    w.roomL.delayMs = w.roomR.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    // 5 kHz fölött mindkét hangfal 60 dB-lel halkabb: ott a mért görbe csak zaj, így a zajgörbének egyeznie kell vele. Egy
    // zajminta pontonként több dB-t szór: a széles sáv (9–19 kHz, 26 pont) átlaga már tized dB-ekre pontos.
    const std::vector<AutoEqBand> room = { { 1, 37.0f, 12.0f, 6.0f }, { 3, 5000.0f, -30.0f, 0.71f }, { 3, 5000.0f, -30.0f, 0.71f } };
    w.roomL.acousticFilters = w.roomR.acousticFilters = room;
    w.gainR = 2.0f;
    w.stationaryNoise = 0.001f;
    w.humAmp = 0.002;
    const std::string store = testTempDir() + "/zenges";
    auto deps = [&] {
        SessionDeps d = fakeDeps(w);
        d.storeDir = store;
        return d;
    };
    auto s = std::make_unique<MeasurementSession>(deps());
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "both";
    cfg.targetType = "flat";
    cfg.keepIr = true;
    std::string err;
    auto measure = [&](const MeasureConfig& c, bool append) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        CHECK(s->startMeasurement(c, "mic1", err, append), "mérés indul (%s)", err.c_str());
        const std::string r = waitFor(w, *s, "measurement_result", 40.0);
        while (s->busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!r.empty(), "eredmény érkezett (%s)", waitFor(w, *s, "measurement_error", 0.1).c_str());
        js::Value v;
        CHECK(js::parse(r, v), "az eredmény érvényes JSON");
        return r;
    };
    auto recompute = [&](const MeasureConfig& c) {
        { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
        CHECK(s->recompute(c, err), "újraszámolás (%s)", err.c_str());
        return waitFor(w, *s, "measurement_result", 5.0);
    };
    auto meanDb = [](const std::string& r, const char* key, double lo, double hi) {
        const auto f = jsonArr(r, "freqs"), d = jsonArr(r, key);
        double p = 0.0;
        int n = 0;
        for (size_t i = 0; i < f.size() && i < d.size(); ++i)
            if (f[i] >= lo && f[i] <= hi) { p += std::pow(10.0, d[i] / 10.0); ++n; }
        return n ? 10.0 * std::log10(p / n) : NAN;
    };
    auto answer = [&](int id, const char* ch, bool withNoise = true) {
        StoredIr ir;
        NoiseProfile np;
        CHECK(s->getIr(id, ch, ir, &np), "a pont IR-je megvan (%d, %s)", id, ch);
        AnalysisRequest rq;
        rq.kind = "resonances";
        const std::string j = analysisResultJson(rq, id, ch, "z1", ir.ir, ir.peak, MeasurementSession::kRate, {}, ir.sweepSec, withNoise ? &np : nullptr);
        js::Value v;
        CHECK(js::parse(j, v) && v.get("items") && v.get("noises"), "resonances: érvényes JSON: %.200s", j.c_str());
        return std::make_pair(j, v);
    };
    auto numOf = [](const js::Value& o, const char* k) { return o.get(k) ? o.get(k)->numberOr(NAN) : NAN; };
    auto at = [&](const js::Value& list, double hz, double tol) -> const js::Value* {
        for (const auto& e : list.arr) if (std::fabs(numOf(e, "hz") - hz) <= tol) return &e;
        return nullptr;
    };
    constexpr int kId = 1;

    const std::string r1 = measure(cfg, false);
    CHECK(jsonArr(r1, "noise_dbs").size() == jsonArr(r1, "freqs").size() && jsonArr(r1, "freqs").size() > 200, "noise_dbs a freqs rácsán");
    const double nz = meanDb(r1, "noise_dbs", 9000, 19000), ms = meanDb(r1, "measured_dbs", 9000, 19000);
    const double hum = meanDb(r1, "noise_dbs", 48.5, 51.5), side = meanDb(r1, "noise_dbs", 66, 74);
    std::printf("   -> 9–19 kHz: zajgörbe %.1f dB, a mért görbe (csak zaj) %.1f dB; 50 Hz %.1f dB, 70 Hz %.1f dB\n", nz, ms, hum, side);
    CHECK(std::fabs(nz - ms) < 2.0, "a zajgörbe a mért görbe skáláján van (%.2f / %.2f dB)", nz, ms);
    CHECK(hum > side + 6.0, "a brumm látszik a zajgörbén (%.1f / %.1f dB)", hum, side);

    const double t60 = 2.0 * std::log(1000.0) * 6.0 * std::pow(10.0, 12.0 / 40.0) / (2.0 * M_PI * 37.0);
    for (const char* ch : { "left", "right" }) {
        const auto [j, v] = answer(kId, ch);
        if (std::string(ch) == "left") std::printf("   -> %s\n", j.c_str());
        CHECK(j.rfind("{\"type\":\"analysis_result\",\"kind\":\"resonances\",\"point_id\":1,\"channel\":\"" + std::string(ch) + "\",\"req\":\"z1\",\"sr\":48000,\"window_ms\":", 0) == 0,
              "a válasz fejléce");
        const js::Value* m = at(*v.get("items"), 37.0, 1.0);
        CHECK(m && std::fabs(numOf(*m, "hz") - 37.0) < 0.5 && std::fabs(numOf(*m, "t60_s") / t60 - 1.0) < 0.15, "%s: 37 Hz, T60 %.2f s (várt %.2f)", ch,
              m ? numOf(*m, "t60_s") : 0.0, t60);
        for (const char* k : { "hz_err", "level_db", "t60_err_s", "snr_db", "reliable", "flags" }) CHECK(m->get(k), "zengés: %s mező", k);
        const js::Value* h = at(*v.get("noises"), 50.0, 0.3);
        CHECK(h && numOf(*h, "mains_hz") == 50.0 && numOf(*h, "harmonic") == 1.0 && h->get("before")->stringOr("") == "yes" && h->get("after")->stringOr("") == "yes" &&
                  h->get("uncertain") && !h->get("uncertain")->b,
              "%s: az 50 Hz biztos állandó zaj", ch);
        CHECK(at(*v.get("noises"), 100.0, 0.3), "%s: a 100 Hz-es felharmonikus is", ch);
        CHECK(!at(*v.get("items"), 50.0, 1.5) && !at(*v.get("items"), 100.0, 1.5), "%s: a brumm nem zengés", ch);
    }
    // A csend adata nélkül (régi mentés): az 1 s-os mérőjel rövid előrészéből nem dönthető el, hogy előtte is szólt-e
    const auto bare = answer(kId, "left", false);
    if (const js::Value* h = at(*bare.second.get("noises"), 50.0, 0.5))
        CHECK(h->get("before")->stringOr("") != "yes" && h->get("uncertain")->b, "a csend adata nélkül bizonytalan");

    // Mentés és visszatöltés: betűre ugyanaz az eredmény és a zengéslista
    CHECK(s->waitSaved(5000), "mentve");
    const std::string b1 = recompute(cfg), l1 = answer(kId, "left").first;
    s.reset();
    s = std::make_unique<MeasurementSession>(deps());
    CHECK(s->waitSaved(5000) && s->pointCount() == 1, "visszatöltve");
    CHECK(persist::without(recompute(cfg), ",\"restored\":true") == persist::without(b1, ",\"restored\":true"), "a visszatöltött eredmény betűre azonos");
    CHECK(answer(kId, "left").first == l1, "a visszatöltött zengéslista betűre azonos");

    // Kivont brumm: a zajgörbében és a zajlistában sincs (a mért görbében sem maradt)
    MeasureConfig rem = cfg;
    rem.removeHum = true;
    { std::lock_guard<std::mutex> lk(w.mu); w.humAmp = 0.01; }
    const std::string r2 = measure(rem, true);
    CHECK(r2.find("\"hum_removed\":true") != std::string::npos && jsonArr(r2, "noise_dbs").size() == jsonArr(r2, "freqs").size(), "két pont: van zajgörbe, a brumm kivonva");
    CHECK(!at(*answer(2, "left").second.get("noises"), 50.0, 1.0), "kivont brumm: nincs a zajok között");

    // A régi kliens (keep_ir nélkül): nincs új mező, és a vegyes sorozatnak sincs zajgörbéje
    MeasureConfig old = cfg;
    old.keepIr = false;
    CHECK(measure(old, true).find("noise_dbs") == std::string::npos, "egy zajelemzés nélküli pont mellett nincs zajgörbe");
    CHECK(measure(old, false).find("noise_dbs") == std::string::npos, "keep_ir nélkül nincs zajgörbe");
    CHECK(s->waitSaved(5000) && persist::slurp(store + "/session.json").find("\"noise\"") == std::string::npos, "keep_ir nélkül a mentésben sincs");

    // Rövid csend: a nem megbízható pontok helyén null
    {
        StoredPoint p;
        p.rawResponse = grid240();
        p.noise.ok = true;
        p.noise.curve = p.rawResponse;
        p.noise.trustLowHz = 40.0;
        const auto q = MeasurementSession::noiseOnGrid({ p }, p.rawResponse, 6, 3.0f);
        bool good = q.size() == 240;
        for (size_t i = 0; good && i < q.size(); ++i) good = p.rawResponse[i].freq < 40.0f ? std::isnan(q[i]) : std::fabs(q[i] + 3.0f) < 1e-3f;
        CHECK(good, "a megbízhatósági határ alatt nincs érték");
    }
}

static void all() {
    knownModes();
    sampleRates();
    steadyNoise();
    noisyAndShort();
    crowdedRooms();
    badInput();
    noiseCurve();
    preRollSpread();
    session();
}

}  // namespace zenges

/** Az impulzusválasz idő–frekvencia képe (ir_spectrogram.hpp). */
namespace kep {

static size_t col(const SpectrogramView& v, double hz) {
    size_t b = 0;
    for (size_t k = 0; k < v.freq.size(); ++k)
        if (std::fabs(std::log(v.freq[k] / hz)) < std::fabs(std::log(v.freq[b] / hz))) b = k;
    return b;
}
static size_t row(const SpectrogramView& v, double ms) {
    size_t b = 0;
    for (size_t i = 0; i < v.tMs.size(); ++i)
        if (std::fabs(v.tMs[i] - ms) < std::fabs(v.tMs[b] - ms)) b = i;
    return b;
}
/** Kép egyetlen frekvencia körül: a rács közepe pontosan hz. */
static SpectrogramParams around(double hz) {
    SpectrogramParams p;
    p.fMin = hz / 2.0;
    p.fMax = hz * 2.0;
    p.points = 41;
    return p;
}

static void ideal() {
    std::printf("[Kép 1] Impulzus, lecsengő módus és állandó szinusz, számított értékekkel\n");
    for (const uint32_t sr : { 44100u, 48000u, 96000u }) {
        const size_t pk = sr / 10;                       // 0,1 s elő-rész
        std::vector<float> d(pk + 2 * sr, 0.0f);
        d[pk] = 1.0f;
        const auto v = computeSpectrogram(d, static_cast<double>(pk), sr);
        CHECK(v.ok && v.tMs.size() == 120 && v.freq.size() == 120 && v.db.size() == 120 && v.noiseDb.empty(), "%u Hz: 120 × 120 cella", sr);
        const size_t z = row(v, 0.0);
        CHECK(v.tMs[z] == 0.0f && v.tMs.front() >= -100.0f && v.tMs.front() < -80.0f && std::fabs(v.tMs.back() - 800.0f) < 0.1f, "%u Hz: −100 … 800 ms, a 0 a rácson", sr);
        float flat = 0.0f, before = -999.0f;
        for (float x : v.db[z]) flat = std::max(flat, std::fabs(x));
        for (size_t i = 0; i < z; ++i) for (float x : v.db[i]) if (std::isfinite(x)) before = std::max(before, x);
        CHECK(flat < 0.1f, "%u Hz: az impulzus képe t = 0-nál sík (±%.3f dB)", sr, flat);
        CHECK(before < -90.0f, "%u Hz: a megérkezés előtt nincs semmi (%.1f dB)", sr, before);
        // Az elő-rész alján nem dönthető el: ott minden időpontban null, fölötte mindenhol érték
        CHECK(v.preMinHz > 50.0 && v.preMinHz < 55.0, "%u Hz: a határ %.1f Hz", sr, v.preMinHz);
        for (size_t i = 0; i < v.tMs.size(); ++i)
            for (size_t k = 0; k < v.freq.size(); ++k)
                CHECK(std::isnan(v.db[i][k]) == (i < z && v.freq[k] < v.preMinHz), "%u Hz: null csak a megérkezés előtt, %.1f Hz-en (%.0f ms)", sr, v.freq[k], v.tMs[i]);

        for (const double hz : { 40.0, 60.0, 150.0, 1000.0 }) {   // 60 Hz: a megérkezés előtt rövidebb az ablak
            const double T = 0.6;
            std::vector<float> m(d.size(), 0.0f);
            for (size_t i = pk; i < m.size(); ++i) {
                const double t = static_cast<double>(i - pk) / sr;
                m[i] = static_cast<float>(0.01 * std::exp(-std::log(1000.0) * t / T) * std::sin(2.0 * M_PI * hz * t));
            }
            const auto q = computeSpectrogram(m, static_cast<double>(pk), sr, around(hz));
            const size_t c = col(q, hz), a = row(q, 250.0), b = row(q, 650.0);
            const double slope = (q.db[a][c] - q.db[b][c]) / (q.tMs[b] - q.tMs[a]) * 1000.0;
            CHECK(std::fabs(slope * T / 60.0 - 1.0) < 0.02, "%u Hz: a %.0f Hz-es módus esése %.1f dB/s (várt %.1f)", sr, hz, slope, 60.0 / T);
            for (size_t i = 0; i < row(q, 0.0); ++i) CHECK(!(q.db[i][c] > -90.0f), "%u Hz: a %.0f Hz-es zengés a megérkezés előtt nem látszik (%.1f dB)", sr, hz, q.db[i][c]);

            // Állandó szinusz: vízszintes csík, a megérkezés előtt is, ugyanazon a szinten; a zaj adatából számolt szint is ez
            const double A = 0.001;
            auto s = d;
            for (size_t i = 0; i < s.size(); ++i) s[i] += static_cast<float>(A * std::sin(2.0 * M_PI * hz * static_cast<double>(i) / sr + 0.3));
            NoiseProfile n;
            n.ok = true;
            n.floorHz = { 20.0, 20000.0 };
            n.floorPow = { 1e-20, 1e-20 };
            n.lines.push_back({ hz, 0.01, 40.0, A, 0, 0, Seen::Yes, Seen::Yes, false, false });
            const auto l = computeSpectrogram(s, static_cast<double>(pk), sr, around(hz), &n);
            const size_t lc = col(l, hz);
            CHECK(l.noiseDb.size() == l.freq.size(), "van zajsor");
            // Csak a megérkezés előtt szóló hang a t ≥ 0 oldalon nem látszik
            auto e = d;
            for (size_t i = 0; i < pk; ++i) e[i] += static_cast<float>(0.001 * std::sin(2.0 * M_PI * hz * static_cast<double>(i) / sr));
            const auto x0 = computeSpectrogram(d, static_cast<double>(pk), sr, around(hz)), x1 = computeSpectrogram(e, static_cast<double>(pk), sr, around(hz));
            for (size_t i = row(x0, 0.0); i < x0.tMs.size() && hz < 500.0 && x0.db[i][lc] > -20.0f; ++i)
                CHECK(std::fabs(x1.db[i][lc] - x0.db[i][lc]) < 1.0f, "%u Hz: a %.0f Hz-es korábbi hang átlóg (%.0f ms: %.2f / %.2f dB)", sr, hz, x0.tMs[i], x1.db[i][lc], x0.db[i][lc]);
            for (size_t i = 0; i < l.tMs.size(); ++i) {
                if (std::fabs(l.tMs[i]) < 0.55 * l.winMs[lc] && l.tMs[i] >= 0.0f) continue;   // itt a közvetlen hang is az ablakban van
                if (std::isnan(l.db[i][lc])) { CHECK(hz < l.preMinHz && l.tMs[i] < 0.0f, "null csak a határ alatt"); continue; }
                CHECK(std::fabs(l.db[i][lc] - l.noiseDb[lc]) < 0.5f, "%u Hz: a %.0f Hz-es állandó csík %.0f ms-nál %.2f dB (a zaj adatából %.2f)", sr, hz, l.tMs[i], l.db[i][lc], l.noiseDb[lc]);
            }
        }
    }
}

/** A mérés útján: szoba, zaj és brumm; a csend elemzéséből számolt zajsor a kép végén mért szinttel egyezik. */
static void measured() {
    std::printf("[Kép 2] A mérés útján: 37,6 Hz-es zengés és 50 Hz-es brumm\n");
    zenges::Setup s;
    s.modes = { { 37.6, 0.35, 3.0, 0.4 }, { 88.0, 0.30, 2.0, -1.0 } };
    s.noiseRms = 0.0005;
    s.humAmp = 0.004;
    s.tailSec = 2.5;
    const zenges::Take t = zenges::record(s);
    const NoiseProfile np = zenges::profile(t, s.sr);
    CHECK(np.ok, "a csend elemezhető");
    SpectrogramParams p;
    p.rangeMs = 1600.0;
    const auto v = computeSpectrogram(t.ir, t.peak, s.sr, p, &np);
    CHECK(v.ok && v.noiseDb.size() == v.freq.size(), "van kép és zajsor");
    const size_t h = col(v, 50.0), a = row(v, 1200.0);
    double late = 0.0;
    int n = 0;
    for (size_t i = a; i < v.tMs.size(); ++i, ++n) late += std::pow(10.0, v.db[i][h] / 10.0);
    late = 10.0 * std::log10(late / n);
    std::printf("   -> brumm (%.1f Hz): a kép végén %.1f dB, a csendből %.1f dB\n", v.freq[h], late, v.noiseDb[h]);
    CHECK(std::fabs(late - v.noiseDb[h]) < 1.5, "az 50 Hz-es csík a zaj szintjén (%.2f / %.2f dB)", late, v.noiseDb[h]);
    // A mélytől a magasig: a kép vége csak zaj, oktávonként összevetve
    for (double f = 160.0; f < 12000.0; f *= 2.0) {
        double x = 0.0, y = 0.0;
        for (size_t k = col(v, f); k < col(v, 2.0 * f); ++k) {
            y += std::pow(10.0, v.noiseDb[k] / 10.0);
            for (size_t i = a; i < v.tMs.size(); ++i) x += std::pow(10.0, v.db[i][k] / 10.0) / n;
        }
        CHECK(std::fabs(10.0 * std::log10(x / y)) < 2.0, "%.0f Hz-es oktáv: a kép vége %.2f dB-re a csend szintjétől", f, 10.0 * std::log10(x / y));
    }
    // A zengés a hang után lecseng, a brumm nem
    const size_t c = col(v, 37.6);
    CHECK(v.db[row(v, 100.0)][c] - v.db[row(v, 500.0)][c] > 25.0f, "a 37,6 Hz-es zengés elhalkul");
    CHECK(std::fabs(v.db[row(v, 700.0)][h] - v.db[row(v, 1500.0)][h]) < 3.0f, "a brumm nem");
}

static void limitsAndJson() {
    std::printf("[Kép 3] Méretkorlát, hibás bemenet, rövid válasz, JSON\n");
    std::vector<float> d(96000, 0.0f);
    d[4800] = 1.0f;
    SpectrogramParams p;
    p.slices = 100000;
    p.points = 100000;
    p.rangeMs = 1e9;
    auto v = computeSpectrogram(d, 4800.0, 48000, p);
    CHECK(v.ok && v.freq.size() == 240 && v.tMs.size() == 125 && v.tMs.size() * v.freq.size() <= static_cast<size_t>(kSpecMaxCells) && v.tMs.back() < 1900.0f,
          "a méret korlátos (%zu × %zu, %.0f ms)", v.tMs.size(), v.freq.size(), v.tMs.back());
    p.slices = p.points = -5;
    p.rangeMs = -1.0;
    v = computeSpectrogram(d, 4800.0, 48000, p);
    CHECK(v.ok && v.freq.size() == 10 && v.tMs.size() == 10, "legalább 10 × 10");
    const SpectrogramParams def;
    CHECK(!computeSpectrogram({}, 0.0, 48000).ok && !computeSpectrogram(d, -1.0, 48000).ok && !computeSpectrogram(d, 96000.0, 48000).ok &&
              !computeSpectrogram(d, NAN, 48000).ok && !computeSpectrogram(d, 4800.0, 0).ok && !computeSpectrogram(std::vector<float>(96000, 0.0f), 4800.0, 48000).ok,
          "üres, néma és hibás bemenet: nincs kép");
    auto bad = d;
    bad[9] = NAN;
    CHECK(!computeSpectrogram(bad, 4800.0, 48000).ok, "nem véges minta: nincs kép");
    CHECK(!computeSpectrogram(std::vector<float>(d.begin(), d.begin() + 9600), 4800.0, 48000).ok, "0,1 s-os válasz: nincs kép");
    p = def;
    p.fMin = 500.0;
    p.fMax = 400.0;
    CHECK(!computeSpectrogram(d, 4800.0, 48000, p).ok, "fordított sáv: nincs kép");
    v = computeSpectrogram(d, 0.0, 48000);
    CHECK(v.ok && v.tMs[0] == 0.0f, "elő-rész nélkül t = 0-nál kezdődik");

    AnalysisRequest rq;
    rq.kind = "spectrogram";
    NoiseProfile n;
    n.ok = true;
    n.floorHz = { 20.0, 20000.0 };
    n.floorPow = { 1e-9, 1e-9 };
    n.trustLowHz = 30.0;
    namespace js = ee_analyzer::json;
    for (const bool noisy : { false, true }) {
        const std::string j = analysisResultJson(rq, 3, "left", "k", d, 4800.0, 48000, {}, 3.0, noisy ? &n : nullptr);
        js::Value o;
        CHECK(js::parse(j, o) && j.rfind("{\"type\":\"analysis_result\",\"kind\":\"spectrogram\",\"point_id\":3,\"channel\":\"left\",\"req\":\"k\",\"sr\":48000,", 0) == 0,
              "érvényes JSON: %.120s", j.c_str());
        const auto len = [&](const char* k) { return o.get(k) && o.get(k)->type == js::Value::Type::Array ? o.get(k)->arr.size() : 0; };
        CHECK(len("t_ms") == 120 && len("f") == 120 && len("win_ms") == 120 && len("db") == 120 && o.get("db")->arr[7].arr.size() == 120 && o.get("pre_ms") &&
                  o.get("pre_min_hz"),
              "a mezők");
        CHECK((o.get("noise_db") != nullptr) == noisy && (!noisy || (len("noise_db") == 120 && o.get("noise_db")->arr[0].type == js::Value::Type::Null &&
                                                                       o.get("noise_db")->arr[60].type == js::Value::Type::Number)),
              "noise_db csak zajadattal, a megbízhatósági határ alatt null");
        CHECK(o.get("db")->arr[0].arr[0].type == js::Value::Type::Null && o.get("db")->arr[0].arr[119].type == js::Value::Type::Number, "a megérkezés előtt a mélyben null");
    }
    rq.spec.points = rq.spec.slices = 1000;
    const std::string big = analysisResultJson(rq, 3, "left", "", d, 4800.0, 48000);
    std::printf("   -> a legnagyobb válasz %zu bájt\n", big.size());
    CHECK(!big.empty() && big.size() < 300000, "a legnagyobb válasz is 300 kB alatt (%zu)", big.size());
}

/** Futási idő processzoridőben (nem teszt). */
static void timing() {
    std::vector<float> d(4800 + 48000 * 4, 0.0f);
    uint32_t r = 1;
    for (auto& x : d) { r = r * 1664525u + 1013904223u; x = static_cast<float>(r >> 8) * 1e-9f; }
    d[4800] = 1.0f;
    for (const int n : { 120, 240 }) {
        SpectrogramParams p;
        p.slices = p.points = n;
        p.rangeMs = n == 120 ? 800.0 : 3000.0;
        const std::clock_t c = std::clock();
        size_t cells = 0;
        for (int i = 0; i < 5; ++i) { const auto v = computeSpectrogram(d, 4800.0, 48000, p); cells = v.tMs.size() * v.freq.size(); }
        std::printf(" 48000 Hz, kép %zu cella, %.0f ms: %.1f ms processzoridő\n", cells, p.rangeMs, 1000.0 * static_cast<double>(std::clock() - c) / CLOCKS_PER_SEC / 5);
    }
}

static void all() {
    ideal();
    measured();
    limitsAndJson();
}

}  // namespace kep

/**
 * Brumm-védelem: ki nem vont hálózati brumm mellett a brumm hatássávjában sem a javaslat, sem a finomító kör nem vág és
 * nem emel. A brumm adata pontonként él, a mentett mérésben is.
 */
static float eqAbsMax(const std::vector<AutoEqBand>& bs, float lo, float hi) {
    float m = 0.0f;
    for (float f = lo; f <= hi; f *= 1.005f) {
        float s = 0.0f;
        for (const auto& b : bs) s += evalFilterDb(b, f);
        m = std::max(m, std::fabs(s));
    }
    return m;
}

static void testHumGuardMath() {
    std::printf("[Brumm-védelem 1] Hatássáv, javaslat, finomítás\n");
    using ee_analyzer::EqBandPod;
    namespace hr = hum;
    const AutoEqLimits lim{};

    // (a) A hatássáv a valódi torzítást fedi: ahol a brumm bármelyik fázisban ≥ 0,5 dB-lel módosítja a görbét, az a
    // sávban van; és nem sokkal szélesebb nála
    for (const double dbfs : { -45.0, -35.0, -28.0 }) {
        std::vector<float> clean;
        std::vector<GuardBand> z;
        std::vector<double> worst;
        std::vector<FreqPoint> grid;
        for (int p = 0; p < 6; ++p) {
            s3hum::HumSpec h;
            h.f0 = 49.97;
            h.ampDbfs[0] = dbfs; h.ampDbfs[1] = dbfs - 6.0; h.ampDbfs[2] = -300.0;
            h.phase[0] = h.phase[1] = p * M_PI / 3.0;
            const auto r = s3hum::build(false, &h, 11);
            const auto a = smoothSpectrum(calculateFrequencyResponse(s3hum::deconv(r.total).ir, 48000, 240), 6);
            const auto b = smoothSpectrum(calculateFrequencyResponse(s3hum::deconv(r.clean).ir, 48000, 240), 6);
            grid = a;
            worst.resize(a.size(), 0.0);
            for (size_t i = 0; i < a.size(); ++i) worst[i] = std::max(worst[i], static_cast<double>(std::fabs(a[i].magDb - b[i].magDb)));
            const auto det = hr::detect(r.total, r.E, 48000);
            CHECK(det.mainsHz == 50, "%.0f dBFS-es brumm észlelve", dbfs);
            const auto amp = hr::splitNoise(r.total, r.F, det.localHz, 48000).lineAmp;
            CHECK(amp.size() == 20 && std::fabs(20.0 * std::log10(amp[0]) - dbfs) < 0.3 && std::fabs(20.0 * std::log10(amp[1]) - dbfs + 6.0) < 0.3,
                  "a vonalak amplitúdója (%.2f / %.2f dBFS)", 20.0 * std::log10(amp[0]), 20.0 * std::log10(amp[1]));
            const auto one = hr::affectedBands(r.total, amp, det.localHz, 50, 48000, { 10.0f, 20000.0f, 3.0f, -20.0f, 6 });
            z.insert(z.end(), one.begin(), one.end());
        }
        z = mergeGuards(z);
        CHECK(!z.empty() && z[0].lineHz == 50.0f && z[0].loHz < 50.0f && z[0].hiHz > 50.0f, "%.0f dBFS: van sáv 50 Hz körül", dbfs);
        double lo = 1e9, hi = 0.0;
        for (size_t i = 0; i < grid.size(); ++i) {
            if (worst[i] < hr::kOfferDb || grid[i].freq > 300.0f) continue;
            CHECK(inGuard(grid[i].freq, z), "%.0f dBFS: %.1f Hz-en %.2f dB a torzítás, a sávon kívül", dbfs, grid[i].freq, worst[i]);
            if (grid[i].freq < 75.0f) { lo = std::min(lo, static_cast<double>(grid[i].freq)); hi = std::max(hi, static_cast<double>(grid[i].freq)); }
        }
        const double extra = std::log2(z[0].hiHz / z[0].loHz) - std::log2(hi / lo);
        std::printf("   -> brumm %.0f dBFS: sáv %.1f–%.1f Hz (%.2f oktáv), a ≥ 0,5 dB-es torzítás %.1f–%.1f Hz; sávok: %zu\n", dbfs, z[0].loHz,
                    z[0].hiHz, std::log2(z[0].hiHz / z[0].loHz), lo, hi, z.size());
        CHECK(extra < 0.25, "%.0f dBFS: a sáv %.2f oktávval szélesebb a torzításnál", dbfs, extra);
    }
    {
        s3hum::HumSpec h;
        for (double& a : h.ampDbfs) a = -300.0;
        const auto none = s3hum::build(false, &h, 12);
        CHECK(hr::splitNoise(none.total, none.F, 50.0, 48000).lineAmp.empty(), "brumm nélkül nincs vonal");
        h.ampDbfs[0] = -66.0;
        const auto weak = s3hum::build(false, &h, 12, 0.0001);
        const auto amp = hr::splitNoise(weak.total, weak.F, 50.0, 48000).lineAmp;
        CHECK(!amp.empty() && amp[0] > 0.0, "a gyenge brumm vonala megvan");
        CHECK(hr::affectedBands(weak.total, amp, 50.0, 50, 48000, { 10.0f, 20000.0f, 3.0f, -20.0f, 6 }).empty(), "a hatástalan brummnak nincs sávja");
        CHECK(hr::affectedBands(weak.total, {}, 50.0, 50, 48000, {}).empty(), "vonal nélkül nincs sáv");

        // Csak a mérőjel előtt szóló, lecsengő 50 Hz (zengő szobamódus a bemelegítő zaj után) nem brumm
        s3hum::HumSpec steady;
        steady.stepAtSec = 3.0; steady.stepGain = 2.0;
        const auto on = s3hum::build(false, &steady, 13);
        const auto both = hr::steadyLines(on.total, on.E, on.F, 50.0, 48000);
        CHECK(both.size() == 20 && std::fabs(20.0 * std::log10(both[0]) - (-35.0 + 6.02)) < 0.3, "ugró brumm: a nagyobbik szint (%.2f dBFS)",
              both.empty() ? 0.0 : 20.0 * std::log10(both[0]));
        auto ring = none.total;
        for (size_t i = 0; i < ring.size(); ++i) {
            const double t = static_cast<double>(i) / 48000.0;
            ring[i] += static_cast<float>(0.03 * std::exp(-t / 0.25) * std::cos(2.0 * M_PI * 50.0 * t));
        }
        const auto inE = hr::splitNoise(ring, none.E, 50.0, 48000).lineAmp;
        CHECK(!inE.empty() && inE[0] > 0.0, "a lecsengés a mérőjel előtti csendben vonalnak látszik");
        const auto rl = hr::steadyLines(ring, none.E, none.F, 50.0, 48000);
        CHECK(std::none_of(rl.begin(), rl.end(), [](double a) { return a > 0.0; }), "a szobamódus lecsengése nem brumm");
        for (size_t i = 0; i < ring.size(); ++i) ring[i] += static_cast<float>(0.01 * std::cos(2.0 * M_PI * 150.0 * static_cast<double>(i) / 48000.0));
        const auto mix = hr::steadyLines(ring, none.E, none.F, 50.0, 48000);
        CHECK(mix.size() == 20 && mix[0] == 0.0 && std::fabs(mix[2] - 0.01) < 0.001, "folyamatos 150 Hz és lecsengő 50 Hz: csak a 150 Hz brumm");
    }

    {
        const auto need = [](int hz, double db, bool removed, bool rejected, int sm) { return MeasurementSession::humNeedsGuard({ hz, db, removed, rejected }, sm); };
        CHECK(need(50, 0.5, false, false, 6) && need(60, NAN, false, false, -1) && need(50, 0.0, false, true, 6) && need(50, 0.1, false, false, 3),
              "véd: érdemi vagy ismeretlen hatás, elvetett brumm, széles simítás");
        CHECK(!need(0, NAN, false, false, 6) && !need(50, 3.0, true, false, 6) && !need(50, 0.49, false, false, 6) && !need(50, 0.49, false, false, -1),
              "nem véd: nincs brumm, kivont brumm, hatástalan brumm");
    }

    // (b) A sávok egyesítése és a görbe áthidalása
    {
        const auto m = mergeGuards({ { 95.0f, 105.0f, 100.0f }, { 46.0f, 52.0f, 50.0f }, { 47.0f, 55.0f, 50.0f } });
        CHECK(m.size() == 2 && m[0].loHz == 46.0f && m[0].hiHz == 55.0f && m[1].lineHz == 100.0f, "mergeGuards: növekvő, átfedés nélkül");
        std::vector<FreqPoint> c = { { 40, 1, 0 }, { 50, 9, 0 }, { 62.5f, 3, 0 } };
        const auto b = bridgeGuards(c, { { 45, 55, 50 } });
        CHECK(std::fabs(b[1].magDb - 2.0f) < 1e-4f && b[0].magDb == 1.0f && b[2].magDb == 3.0f, "bridgeGuards: log-frekvencián egyenes (%.3f)", b[1].magDb);
        CHECK(bridgeGuards(c, { { 30, 55, 50 } })[0].magDb == 3.0f && bridgeGuards(c, { { 30, 70, 50 } })[1].magDb == 9.0f, "bridgeGuards: a görbe szélén és teljes fedésnél");
    }

    // (c) Javaslat: a védett sávban nincs szűrő, a szomszédos módust akkor is javítja, és a sáv adata semmit nem változtat
    const std::vector<GuardBand> z = { { 46.0f, 54.0f, 50.0f } };
    {
        const auto curve = u2Curve({ { 1, 50.0f, 9.0f, 6.0f }, { 1, 37.0f, 8.0f, 5.0f }, { 1, 90.0f, 7.0f, 4.0f } });
        const auto plain = calculateAutoEq(curve, {}, 10, 3.0f, -24.0f);
        CHECK(eqAbsMax(plain.bands, 49.0f, 51.0f) > 5.0f, "védelem nélkül vágna (%.1f dB)", eqAbsMax(plain.bands, 49.0f, 51.0f));
        const auto g = calculateAutoEq(curve, {}, 10, 3.0f, -24.0f, lim, {}, z);
        for (const auto& b : g.bands) CHECK(!inGuard(b.freq, z), "szűrő a védett sávban: %.1f Hz", b.freq);
        const float inZone = eqAbsMax(g.bands, 46.0f, 54.0f), at37 = u2EqAt([&] { std::vector<EqBandPod> v; for (const auto& b : g.bands) v.push_back(u2Bell(b.freq, b.gainDb, b.q)); return v; }(), 37.0f);
        std::printf("   -> javaslat: 50 Hz körül legfeljebb %.2f dB (védelem nélkül %.1f), 37 Hz-en %.1f dB\n", inZone, eqAbsMax(plain.bands, 49.0f, 51.0f), at37);
        CHECK(inZone <= lim.guardMaxDb + 0.05f, "a védett sávban legfeljebb 1 dB (%.2f)", inZone);
        CHECK(at37 < -3.0f && eqAbsMax(g.bands, 88.0f, 92.0f) > 5.0f, "a szomszédos módusokat javítja (%.1f dB)", at37);
        auto other = curve;
        for (auto& p : other) if (inGuard(p.freq, z)) p.magDb = -30.0f;
        const auto g2 = calculateAutoEq(other, {}, 10, 3.0f, -24.0f, lim, other, z), g1 = calculateAutoEq(curve, {}, 10, 3.0f, -24.0f, lim, curve, z);
        CHECK(!g1.bands.empty() && g1.bands.size() == g2.bands.size() && std::memcmp(g1.bands.data(), g2.bands.data(), g1.bands.size() * sizeof(AutoEqBand)) == 0 &&
                  g1.speakerLowCutoffHz == g2.speakerLowCutoffHz && g2.skippedDips.empty(),
              "a sáv tartalma a javaslatot nem változtatja");
        // Kis hangfal: a brumm nem látszhat a hangfal alsó határának
        auto small = u2Curve({});
        for (auto& p : small) { if (p.freq < 90.0f) p.magDb = -24.0f * std::log2(90.0f / p.freq); if (inGuard(p.freq, z)) p.magDb = 2.0f; }
        CHECK(calculateAutoEq(small, {}, 10, 3.0f, -24.0f).speakerLowCutoffHz < 50.0f && calculateAutoEq(small, {}, 10, 3.0f, -24.0f, lim, {}, z).speakerLowCutoffHz > 70.0f,
              "a hangfal alsó határa a brummtól független");
        // A hangzást megőrző cél és az összefoglaló: a sáv tartalma ott sem számít
        MeasureConfig pc;
        pc.targetType = "room_preserve";
        MeasureResult ra, rb;
        ra.smoothedResponse = ra.rawResponse = curve;
        rb.smoothedResponse = rb.rawResponse = other;
        const EqGuard eg{ z, true };
        MeasurementManager mgr;
        mgr.finalize(pc, ra, nullptr, nullptr, &eg);
        mgr.finalize(pc, rb, nullptr, nullptr, &eg);
        for (size_t i = 0; i < curve.size(); ++i)
            if (!inGuard(curve[i].freq, z)) CHECK(std::fabs(ra.targetCurve[i].magDb - rb.targetCurve[i].magDb) < 0.35f, "megőrző cél: %.1f Hz-en %.2f dB az eltérés", curve[i].freq, ra.targetCurve[i].magDb - rb.targetCurve[i].magDb);
        CHECK(ra.humanSummaryHu.find("50 Hz körül (46–54 Hz) nem javítottunk: ott hálózati brumm van a mérésben, nem a szoba hangja.") != std::string::npos, "%s", ra.humanSummaryHu.c_str());
        MeasureResult quiet;
        quiet.smoothedResponse = quiet.rawResponse = u2Curve({});
        pc.targetType = "flat";
        mgr.finalize(pc, quiet, nullptr, nullptr, &eg);
        CHECK(quiet.humanSummaryHu.find("Máshol a mért görbe közel van a célhoz") != std::string::npos && quiet.humanSummaryHu.find("• A mért görbe közel") == std::string::npos,
              "nem állítja, hogy az egész görbe jó: %s", quiet.humanSummaryHu.c_str());
        // Mélyedés a brumm alatt: emelés sincs
        const auto dip = calculateAutoEq(u2Curve({ { 1, 50.0f, -4.0f, 1.0f } }), {}, 10, 3.0f, -24.0f, lim, {}, z);
        CHECK(eqAbsMax(dip.bands, 46.0f, 54.0f) <= lim.guardMaxDb + 0.05f, "emelés sincs (%.2f dB)", eqAbsMax(dip.bands, 46.0f, 54.0f));
    }

    // (d) Véletlen szobák és sávok: a korlát mindig áll, a finomítás után is
    {
        std::mt19937 rng(4711);
        auto u = [&](double a, double b) { return a + (b - a) * (static_cast<double>(rng()) / 4294967296.0); };
        const std::vector<FreqPoint> flat = u2Curve({});
        float worst = 0.0f, worstRef = 0.0f, edge = 0.0f;   // edge: a sáv széléig, a rácspontok között is
        auto onGrid = [&](const std::vector<AutoEqBand>& bs, const std::vector<GuardBand>& g) {
            float m = 0.0f;
            for (const auto& p : flat) {
                if (!inGuard(p.freq, g)) continue;
                float s = 0.0f;
                for (const auto& b : bs) s += evalFilterDb(b, p.freq);
                m = std::max(m, std::fabs(s));
            }
            return m;
        };
        int refined = 0;
        for (int t = 0; t < 60; ++t) {
            std::vector<AutoEqBand> m;
            for (int k = 0; k < 5; ++k) m.push_back({ 1, static_cast<float>(25.0 * std::pow(8.0, u(0, 1))), static_cast<float>(u(-6, 11)), static_cast<float>(u(1.5, 8)) });
            const float half = static_cast<float>(std::pow(2.0, u(0.05, 0.25)));
            const std::vector<GuardBand> g = { { 50.0f / half, 50.0f * half, 50.0f }, { 98.0f, 103.0f, 100.0f } };
            const auto curve = smoothSpectrum(u2Curve(m), 6);
            const auto eq = calculateAutoEq(curve, {}, 10, 3.0f, -24.0f, lim, {}, g);
            for (const auto& b : eq.bands) CHECK(!inGuard(b.freq, g), "%d. szoba: szűrő a védett sávban (%.1f Hz)", t, b.freq);
            worst = std::max(worst, onGrid(eq.bands, g));
            // Az ellenőrző kör: a lánc a javaslat 60 %-a, és egy sáv a zóna szélénél
            std::vector<EqBandPod> chain;
            for (const auto& b : eq.bands) chain.push_back(u2Bell(b.freq, 0.6f * b.gainDb, b.q));
            chain.push_back(u2Bell(g[0].loHz * 0.98f, -0.5f, 6.0f));
            auto ver = curve;
            for (auto& p : ver) p.magDb += u2EqAt(chain, p.freq);
            const auto r = refineEq(ver, flat, chain, 20.0f, 10, 3.0f, -24.0f, lim, kRefineDamping, g);
            refined += r.changed;
            std::vector<AutoEqBand> rb;
            for (const auto& b : r.bands) { rb.push_back(toAutoEqBand(b)); CHECK(!inGuard(b.freq, g), "%d. szoba: finomított sáv a védett sávban (%.1f Hz)", t, b.freq); }
            worstRef = std::max(worstRef, onGrid(rb, g));
            for (const auto& b : g) edge = std::max({ edge, eqAbsMax(eq.bands, b.loHz, b.hiHz), eqAbsMax(rb, b.loHz, b.hiHz) });
        }
        std::printf("   -> 60 véletlen szoba: a védett sávokban legfeljebb %.2f dB a javaslatban, %.2f dB finomítás után (a sáv legszélén %.2f dB; %d szobában volt finomítás)\n", worst, worstRef, edge, refined);
        CHECK(worst <= 1.01f && worstRef <= 1.02f && edge < 1.6f && refined > 40, "a korlát minden szobában áll (%.2f / %.2f dB)", worst, worstRef);
    }

    // (e) Finomítás: a védett sávban lévő kézi sávhoz nem nyúl, új sávot nem tesz oda, a szomszédos sáv nem megy bele
    {
        const std::vector<FreqPoint> flat = u2Curve({});
        const auto ver = u2Curve({ { 1, 50.0f, 6.0f, 4.0f } });
        CHECK(refineEq(ver, flat, {}, 20.0f, 10, 3.0f, -24.0f, lim).added > 0, "védelem nélkül új sáv kerülne 50 Hz-re");
        CHECK(!refineEq(u2Curve({ { 1, 50.0f, 6.0f, 9.0f } }), flat, {}, 20.0f, 10, 3.0f, -24.0f, lim, kRefineDamping, { { 40.0f, 62.0f, 50.0f } }).changed, "csak brumm: nincs mit finomítani");
        const std::vector<EqBandPod> chain = { u2Bell(50.0f, -5.0f, 4.0f), u2Bell(44.5f, -2.0f, 4.0f), u2Bell(120.0f, -1.0f, 3.0f) };
        const auto r = refineEq(u2Curve({ { 1, 50.0f, 6.0f, 4.0f }, { 1, 120.0f, 5.0f, 3.0f } }), flat, chain, 20.0f, 10, 3.0f, -24.0f, lim, kRefineDamping, z);
        CHECK(r.changed && sameEqBand(r.bands[0], chain[0]), "a védett sávban lévő kézi sáv változatlan");
        CHECK(r.bands[1].freq < 46.0f && r.bands[2].gainDb < -2.0f, "a szomszédos sáv kívül marad (%.1f Hz), a távoli finomodik (%.1f dB)", r.bands[1].freq, r.bands[2].gainDb);
        for (float f = 46.0f; f <= 54.0f; f += 0.5f)
            CHECK(std::fabs(u2EqAt(r.bands, f)) <= std::max(1.0f, std::fabs(u2EqAt(chain, f))) + 0.05f, "%.1f Hz-en nem vág többet a mostaninál", f);
    }
}

static void testHumGuardSession() {
    std::printf("[Brumm-védelem 2] A mérésvezénylőben: pontonként, mentéssel, finomítással\n");
    FakeWorld w;
    w.roomL.delayMs = w.roomR.delayMs = 3.0f;
    w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
    // Valódi módus épp 50 Hz-en: brumm nélkül javítja, brumm mellett nem nyúl hozzá
    w.roomL.acousticFilters = { { 1, 50.0f, 8.0f, 4.0f }, { 1, 130.0f, 7.0f, 4.0f } };
    w.roomR.acousticFilters = { { 1, 50.0f, 6.0f, 4.0f }, { 1, 150.0f, 7.0f, 4.0f } };
    const std::string store = testTempDir() + "/brumm";
    auto deps = [&] {
        SessionDeps d = fakeDeps(w);
        d.storeDir = store;
        d.chainEq = [&w]() {
            std::lock_guard<std::mutex> lk(w.mu);
            ChainEq c;
            c.eqOn = true;
            for (const auto& b : w.chainEq) c.bands.push_back(u2Bell(b.freq, b.gainDb, b.q));
            return c;
        };
        return d;
    };
    auto s = std::make_unique<MeasurementSession>(deps());
    MeasureConfig cfg;
    cfg.durationSec = 1.0f;
    cfg.channel = "both";
    cfg.targetType = "flat";
    cfg.keepIr = true;   // a Részletes korrekció bemenete
    std::string err;
    auto has = [](const std::string& j, const char* t) { return j.find(t) != std::string::npos; };
    auto clear = [&] { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); };
    auto measure = [&](double humAmp, bool append, bool removeHum = false, bool verify = false) {
        clear();
        { std::lock_guard<std::mutex> lk(w.mu); w.humAmp = humAmp; }
        MeasureConfig c = cfg;
        c.removeHum = removeHum;
        CHECK(s->startMeasurement(c, "mic1", err, append, verify), "mérés indul (%s)", err.c_str());
        const std::string r = waitFor(w, *s, "measurement_result", 40.0);
        while (s->busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(!r.empty(), "eredmény érkezett (%s)", waitFor(w, *s, "measurement_error", 0.1).c_str());
        return r;
    };
    auto recompute = [&] {
        clear();
        CHECK(s->recompute(cfg, err), "újraszámolás (%s)", err.c_str());
        return waitFor(w, *s, "measurement_result", 5.0);
    };
    // A kiírt sáv: „50 Hz körül (lo–hi Hz)”
    auto zoneOf = [](const std::string& j) {
        const char* key = "50 Hz körül (";
        const size_t p = j.find(key);
        GuardBand b{};
        if (p != std::string::npos) std::sscanf(j.c_str() + p + std::strlen(key), "%f–%f", &b.loHz, &b.hiHz);
        return b;
    };
    auto isGuarded = [&](const std::string& r, const char* what) {
        const GuardBand z = zoneOf(r);
        CHECK(z.loHz > 38.0f && z.loHz < 50.0f && z.hiHz > 50.0f && z.hiHz < 64.0f, "%s: a kiírt sáv %.0f–%.0f Hz (hatás %.2f dB): %s", what, z.loHz, z.hiHz, jsonNum(r, "hum_effect_db"), r.substr(r.find("human_summary_hu")).c_str());
        CHECK(has(r, "nem javítottunk: ott") && has(r, "No correction around 50 Hz ("), "%s: az összefoglaló megmondja, hol és miért", what);
        for (const char* k : { "bands", "bands_left", "bands_right" }) {
            const auto bs = jsonBandArr(r, k);
            for (const auto& b : bs) CHECK(b.freq < z.loHz + 1.0f || b.freq > z.hiHz - 1.0f, "%s: %s, szűrő a védett sávban (%.1f Hz)", what, k, b.freq);
            CHECK(eqAbsMax(bs, 48.5f, 51.5f) <= 1.05f, "%s: %s, 50 Hz-en %.2f dB", what, k, eqAbsMax(bs, 48.5f, 51.5f));
        }
        CHECK(eqAbsMax(jsonBandArr(r, "bands_left"), 125.0f, 135.0f) > 3.0f, "%s: a 130 Hz-es módust javítja", what);
        // A grafikon sávja ugyanaz, mint a szövegé (az egész Hz-re kifelé kerekített)
        ee_analyzer::json::Value j;
        CHECK(ee_analyzer::json::Parser(r).parse(j), "%s: érvényes JSON", what);
        const ee_analyzer::json::Value* zones = j.get("guard_zones");
        CHECK(zones && !zones->arr.empty(), "%s: guard_zones", what);
        double prev = 0.0;
        bool found = false;
        for (const auto& g : zones->arr) {
            CHECK(g.obj.size() == 4 && g.get("lo_hz") && g.get("hi_hz") && g.get("line_hz") && g.get("reason"), "%s: a sáv négy mezője", what);
            const double lo = g.get("lo_hz")->num, hi = g.get("hi_hz")->num;
            CHECK(g.get("reason")->str == "hum" && lo > prev && hi > lo, "%s: %.2f–%.2f Hz, ok: %s", what, lo, hi, g.get("reason")->str.c_str());
            prev = hi;
            if (lo < 50.0 && hi > 50.0) found = std::floor(lo) == z.loHz && std::ceil(hi) == z.hiHz && g.get("line_hz")->num == 50.0;
        }
        CHECK(found, "%s: a guard_zones sávja a kiírt %.0f–%.0f Hz", what, z.loHz, z.hiHz);
        return z;
    };
    auto isFree = [&](const std::string& r, const char* what) {
        CHECK(!has(r, "nem javítottunk: ott") && !has(r, "No correction around") && !has(r, "guard"), "%s: nincs védett sáv", what);
        CHECK(eqAbsMax(jsonBandArr(r, "bands_left"), 49.0f, 51.0f) > 4.0f, "%s: az 50 Hz-es módust javítja (%.1f dB)", what, eqAbsMax(jsonBandArr(r, "bands_left"), 49.0f, 51.0f));
    };

    // Részletes korrekció ugyanebből az állapotból: az Egyszerű görbéje a kiírt javaslaté, a védett sáv is ugyanaz
    auto sameSimple = [&](const std::string& r, const char* what, bool humPresent) {
        MeasurementSession::DetailedInput in;
        DetailedIrs irs;
        std::string e;
        int bad = 0;
        CHECK(s->detailedInput({}, cfg, in, e, bad), "%s: a Részletes bemenete (%s)", what, e.c_str());
        const std::string d = runDetailedJob(in, 0, "both", "", nullptr, irs);
        const auto f = jsonArr(d, "freqs");
        CHECK(f.size() == detailedGrid().size() && !irs.detailed[1].empty() && !irs.simple[1].empty(), "%s: van részletes korrekció", what);
        double worst = 0.0;
        for (const char* side : { "left", "right" }) {
            const auto c = jsonArr(d, std::string("simple_") + side + "_dbs");
            const auto bs = jsonBandArr(r, std::string("bands_") + side);
            for (size_t i = 0; i < f.size(); ++i) worst = std::max(worst, std::fabs(c[i] - static_cast<double>(evalBandsAt(bs, static_cast<float>(f[i])))));
        }
        CHECK(worst < 0.1, "%s: az összevetés Egyszerűje a program javaslata (legnagyobb eltérés %.3f dB)", what, worst);
        CHECK(in.guard.empty() != humPresent, "%s: %zu védett sáv (50 Hz és esetleg a felharmonikusai)", what, in.guard.size());
        if (!humPresent) { CHECK(has(d, "\"guard_zones\":[]"), "%s: üres guard_zones", what); return; }
        const GuardBand z = zoneOf(r);
        CHECK(std::floor(in.guard[0].loHz) == z.loHz && std::ceil(in.guard[0].hiHz) == z.hiHz,
              "%s: a védett sáv a kiírt (%.1f–%.1f Hz)", what, in.guard[0].loHz, in.guard[0].hiHz);
        // A mező betűre a mérési eredményé
        const auto zonesOf = [](const std::string& j) {
            const size_t a = j.find("\"guard_zones\":[");
            return a == std::string::npos ? std::string("nincs") : j.substr(a, j.find(']', a) - a);
        };
        CHECK(zonesOf(d) == zonesOf(r), "%s: a guard_zones ugyanaz, mint a mérési eredményben: %s", what, zonesOf(d).c_str());
        const auto c = jsonArr(d, "filter_left_dbs");
        double lo = 1e9, hi = -1e9;
        for (size_t i = 0; i < f.size(); ++i)
            if (f[i] > in.guard[0].loHz * 1.05 && f[i] < in.guard[0].hiHz / 1.05) { lo = std::min(lo, c[i]); hi = std::max(hi, c[i]); }
        CHECK(hi - lo < 0.3 && lo > -4.0, "%s: a Részletes a sávban nem követi a brummot (%.2f … %.2f dB)", what, lo, hi);
        std::printf("   -> %s: az Egyszerű eltérése a javaslattól %.3f dB; a Részletes a védett sávban %.2f … %.2f dB\n", what, worst, lo, hi);
    };

    const std::string clean = measure(0.0, false);
    isFree(clean, "brumm nélkül");
    sameSimple(clean, "brumm nélkül", false);
    isFree(measure(0.0008, false), "elhanyagolható brumm");
    // A határ közelében a hatás a brumm fázisától függ, de a kiírt hatás és a védelem mindig egybevág
    for (const double amp : { 0.0032, 0.0042 }) {
        const std::string r = measure(amp, false);
        const bool isHum = has(r, "\"hum_hz\":50"), guarded = has(r, "nem javítottunk: ott"), rejected = has(r, "\"hum_rejected\":true");
        std::printf("   -> gyenge brumm (%.4f): hatás %.2f dB, védett sáv: %s\n", amp, jsonNum(r, "hum_effect_db"), guarded ? "van" : "nincs");
        CHECK(isHum && (rejected || jsonNum(r, "hum_effect_db") >= 0.5 || !guarded), "gyenge brumm: a felület szerint hatástalan, mégis véd (%.2f dB)", jsonNum(r, "hum_effect_db"));
    }
    const std::string removed = measure(0.01, false, true);
    CHECK(has(removed, "\"hum_removed\":true"), "a brumm kivonva");
    isFree(removed, "kivont brumm");

    const std::string first = measure(0.015, false);                      // 1. pont: brummos
    CHECK(has(first, "\"hum_hz\":50") && has(first, "\"hum_removed\":false"), "brumm, kivonás nélkül");
    const GuardBand z = isGuarded(first, "brummos pont");
    CHECK(has(first, "kapcsold be a brumm kivonását") && has(first, "turn on hum removal"), "az összefoglaló megmondja a teendőt");
    std::printf("   -> brummos mérés: védett sáv %.0f–%.0f Hz, hatás %.1f dB\n", z.loHz, z.hiHz, jsonNum(first, "hum_effect_db"));

    // A 2. pont brummtalan: a legutóbbi mérésben nincs brumm, de az 1. ponté megmarad
    const std::string mixed = measure(0.0, true);
    CHECK(!has(mixed, "\"hum_hz\"") && jsonNum(mixed, "point_count") == 2.0, "a legutóbbi mérésben nincs brumm");
    isGuarded(mixed, "vegyes sorozat");
    sameSimple(mixed, "vegyes sorozat", true);

    // Szélesebb simítás: szélesebb sáv
    cfg.smoothingFraction = 3;
    const std::string wide = recompute();
    const GuardBand z3 = isGuarded(wide, "1/3 oktávos simítás");
    sameSimple(wide, "1/3 oktávos simítás", true);
    CHECK(z3.loHz < z.loHz && z3.hiHz > z.hiHz, "1/3 oktávnál a sáv szélesebb (%.0f–%.0f Hz)", z3.loHz, z3.hiHz);
    cfg.smoothingFraction = 6;

    // Hangzást megőrző cél: a brumm a célba sem kerül
    cfg.targetType = "room_preserve";
    const std::string kept = recompute();
    CHECK(has(kept, "nem javítottunk: ott"), "megőrző célnál is véd");
    sameSimple(kept, "megőrző cél", true);
    cfg.targetType = "flat";

    // Finomító kör brummmentes ellenőrzéssel: a korrekció nélküli pontok brummja akkor is véd
    auto refined = [&](const std::string& r, const char* what) {
        CHECK(has(r, "\"refine_round\":"), "%s: van finomítás (%s)", what, u2JsonStr(r, "refine_stop_reason").c_str());
        for (const char* k : { "refine_bands", "refine_bands_left", "refine_bands_right" }) {
            std::vector<AutoEqBand> bs;
            for (const auto& b : u2JsonBands(r, k)) bs.push_back(toAutoEqBand(b));
            CHECK(!bs.empty() && eqAbsMax(bs, 48.5f, 51.5f) <= 1.1f, "%s: %s 50 Hz-en %.2f dB", what, k, eqAbsMax(bs, 48.5f, 51.5f));
            for (const auto& b : bs) CHECK(b.freq < z.loHz + 1.0f || b.freq > z.hiHz - 1.0f, "%s: %s, sáv a védettben (%.1f Hz)", what, k, b.freq);
        }
    };
    { std::lock_guard<std::mutex> lk(w.mu); w.chainEq = { { 1, 140.0f, -2.0f, 3.0f } }; }
    const std::string v1 = measure(0.0, false, false, true);
    refined(v1, "finomítás, brummtalan ellenőrzés");
    CHECK(!has(v1, "Az ellenőrző mérésben"), "az ellenőrzés brummtalan: nincs róla mondat");

    // Mentés és visszatöltés: a védelem a program újraindítása után is él
    CHECK(s->waitSaved(5000), "mentve");
    const std::string before = recompute();
    CHECK(s->waitSaved(5000), "mentve");
    s.reset();
    s = std::make_unique<MeasurementSession>(deps());
    CHECK(s->waitSaved(5000) && s->pointCount() == 2, "visszatöltve (%zu pont)", s->pointCount());
    const std::string back = recompute();
    isGuarded(back, "visszatöltés után");
    CHECK(jsonBandArr(back, "bands_left").size() == jsonBandArr(before, "bands_left").size() && zoneOf(back).loHz == zoneOf(before).loHz, "a javaslat a visszatöltés előtti");

    // A brummos pont törlése után a védelem megszűnik
    clear();
    std::vector<int> ids;
    { const auto p = back.find("\"points\":[{\"id\":"); ids.push_back(std::atoi(back.c_str() + p + 16)); }
    CHECK(s->deletePoint(ids[0], cfg, err), "a brummos pont törölhető (%s)", err.c_str());
    isFree(waitFor(w, *s, "measurement_result", 5.0), "a brummos pont törlése után");

    // Csak az ellenőrző mérés brummos: a javaslat szabad, a finomítás véd
    const std::string v2 = measure(0.015, false, false, true);
    refined(v2, "finomítás, brummos ellenőrzés");
    CHECK(!has(v2, "guard_zones"), "csak az ellenőrző mérés brummos: a javaslatnak nincs védett sávja");
    CHECK(has(v2, "Az ellenőrző mérésben 50 Hz körül (") && has(v2, "a finomítás ott nem változtat") && has(v2, "verification measurement contains hum around 50 Hz ("),
          "az összefoglaló szól az ellenőrző mérés brummjáról");

    // Nem állandó zúgás: a kivonás elvetve, a védelem akkor is él, és a szöveg mást tanácsol
    { std::lock_guard<std::mutex> lk(w.mu); w.chainEq.clear(); w.humJumpSec = 3.5; w.humJumpGain = 2.0; }
    const std::string jump = measure(0.01, false, true);
    CHECK(has(jump, "\"hum_rejected\":true") && has(jump, "\"hum_removed\":false"), "az ugró brumm nem vonható ki");
    isGuarded(jump, "ugró brumm");
    CHECK(has(jump, "nem vonható ki: szüntesd meg") && !has(jump, "kapcsold be a brumm kivonását"), "ugró brumm: a teendő a megszüntetés");
}

/**
 * Zajhibánál a mért viszony és a hiány: a kért szintet a kiírt need_db-vel emelve a mérés átmegy, 2,5 dB-lel kevesebbel
 * (a ráhagyás alatt) még nem. A felület ebből ajánl hangosabb újramérést.
 */
static void testNoisyNeedDb() {
    std::printf("[2a/1] Zajhiba: snr_db és need_db\n");
    K23Noise ref{ "viszonyítás", "left", NAN, 40.0 };
    k23Run(ref, 0.1, 200);
    CHECK(!ref.res.empty(), "2a viszonyítás: %s", ref.err.c_str());
    const double sig = 0.1 * std::pow(10.0, (jsonNum(ref.res, "snr_db") - 40.0) / 20.0);
    std::vector<K23Noise> cs = {
        { "szélessávú zaj, 9 dB", "left", NAN, 9.0, 50.0, false },
        { "szélessávú zaj, 5 dB", "right", NAN, 5.0, 50.0, false },
        { "szélessávú zaj, 8 dB, mindkettő", "both", NAN, 8.0, 50.0, false },
        { "brumm 5 + szélessávú 9 dB", "left", 5.0, 9.0, 50.0, false },
        { "brumm a mérőjel fölött", "left", -2.0, NAN, 50.0, false },
        { "a zaj hangosabb a mérőjelnél", "left", NAN, -5.0, 50.0, false },
    };
    const auto runAll = [&](std::vector<K23Noise>& v, size_t idx) {
        std::atomic<size_t> next{ 0 };
        std::vector<std::thread> pool;
        for (int t = 0; t < 6; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < v.size();) k23Run(v[i], sig, idx + i); });
        for (auto& t : pool) t.join();
    };
    runAll(cs, 210);
    std::vector<K23Noise> again;
    for (const auto& c : cs) {
        CHECK(c.res.empty() && u2JsonStr(c.err, "error") == "NOISY_ROOM", "2a %s: NOISY_ROOM (%s)", c.name, c.err.c_str());
        const double snr = jsonNum(c.err, "snr_db"), need = jsonNum(c.err, "need_db");
        std::printf("   -> %-36s SNR %.1f dB, hiány %.1f dB\n", c.name, snr, need);
        CHECK(std::isfinite(snr), "2a %s: van snr_db", c.name);
        // A kiírt viszonyban a felvétel a mérőjelet és a zajt együtt tartalmazza
        if (!std::isnan(c.noiseSnr))
            CHECK(std::fabs(snr - 10.0 * std::log10(1.0 + std::pow(10.0, c.noiseSnr / 10.0))) < 1.0, "2a %s: a mért viszony (%.1f dB)", c.name, snr);
        if (c.noiseSnr < 0.0) {
            CHECK(c.err.find("need_db") == std::string::npos, "2a %s: a hiány nem becsülhető, nincs is kiírva", c.name);
            continue;
        }
        CHECK(need > 1.0 && need < 14.0, "2a %s: van need_db (%.1f)", c.name, need);
        for (const double d : { need, need - 2.5 }) {
            K23Noise n = c;
            n.err.clear();
            n.levelDb = static_cast<float>(-20.0 + d);
            n.pass = d == need;
            again.push_back(n);
        }
    }
    runAll(again, 230);
    for (const auto& c : again) {
        if (c.pass) CHECK(!c.res.empty(), "2a %s: a kiírt hiánnyal hangosabb mérés (%.1f dBFS) átmegy (%s)", c.name, c.levelDb, c.err.c_str());
        else CHECK(c.res.empty() && u2JsonStr(c.err, "error") == "NOISY_ROOM", "2a %s: %.1f dBFS még kevés (%s)", c.name, c.levelDb, c.err.c_str());
    }

    // Más hibánál az üzenet bitre a régi
    {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.gainL = w.gainR = 0.02f;
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.durationSec = 1.0f;
        cfg.channel = "left";
        std::string e;
        CHECK(s.startMeasurement(cfg, "mic1", e), "2a halk mérés indul (%s)", e.c_str());
        const std::string err = waitFor(w, s, "measurement_error", 30.0);
        CHECK(err == "{\"type\":\"measurement_error\",\"step_id\":\"analysis\",\"error\":\"MIC_TOO_QUIET\",\"message\":\"A mikrofon jele túl halk. "
                     "Növeld a mikrofon érzékenységét vagy a hangerőt.\"}", "2a halk jel: az üzenet bitre a régi (%s)", err.c_str());
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

/** 12 dB-nél nagyobb bal–jobb szintkülönbség: az összefoglaló figyelmeztet, melyik oldal a halk. */
static void testLrLevelWarning() {
    std::printf("[2a/2] Nagy bal–jobb szintkülönbség: figyelmeztetés\n");
    struct Case { float l, r; const char* hu; const char* en; };
    for (const Case& c : { Case{ 0.0f, -14.0f, "a jobb hangszóró 14 dB-lel halkabb a balnál", "the right speaker is 14 dB quieter than the left one" },
                           Case{ -14.0f, 0.0f, "a bal hangszóró 14 dB-lel halkabb a jobbnál", "the left speaker is 14 dB quieter than the right one" },
                           Case{ 0.0f, -11.0f, nullptr, nullptr } }) {
        FakeWorld w;
        w.roomL.noiseLevel = w.roomR.noiseLevel = 0.0f;
        w.gainL = std::pow(10.0f, c.l / 20.0f);
        w.gainR = std::pow(10.0f, c.r / 20.0f);
        MeasurementSession s(fakeDeps(w));
        MeasureConfig cfg;
        cfg.durationSec = 1.0f;
        cfg.channel = "both";
        cfg.targetType = "flat";
        std::string e;
        CHECK(s.startMeasurement(cfg, "mic1", e), "2a bal–jobb mérés indul (%s)", e.c_str());
        std::string r = waitFor(w, s, "measurement_result", 30.0);
        while (s.busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (const char* what : { "mérés", "újraszámolás" }) {
            CHECK(std::fabs(jsonNum(r, "lr_level_diff_db") - (c.r - c.l)) < 0.35, "2a %s: lr_level_diff_db %.2f (várt %.0f)", what, jsonNum(r, "lr_level_diff_db"), c.r - c.l);
            const bool warns = r.find("dB-lel halkabb a") != std::string::npos || r.find("dB quieter than") != std::string::npos;
            if (c.hu) CHECK(r.find(c.hu) != std::string::npos && r.find(c.en) != std::string::npos, "2a %s: figyelmeztet (%s)", what, r.substr(r.find("human_summary_hu")).c_str());
            else CHECK(!warns, "2a %s: 11 dB-nél nem figyelmeztet", what);
            { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
            CHECK(s.recompute(cfg, e), "2a újraszámolás (%s)", e.c_str());
            r = waitFor(w, s, "measurement_result", 5.0);
        }
    }
}

static void testUniqueTempWavs() {
    std::printf("[TempWav] Egyedi, kizárólagos mérőjel-fájlok, párhuzamos mérés és 24 órás takarítás\n");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
                         ("aq-test-unique-wav-" + std::to_string(AQ_TEST_GETPID()) + "-" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    struct DirClean {
        fs::path d;
        ~DirClean() { std::error_code ec; fs::remove_all(d, ec); }
    } clean{ dir };

    // 1. Kizárólagos létrehozás: meglévő fájlt és symlinket nem ír felül
    {
        const fs::path existing = dir / "mar-letezik.wav";
        {
            std::ofstream f(existing, std::ios::binary);
            f << "EREDETI";
        }
        bool exists = false;
        const std::vector<float> dummy(16, 0.25f);
        CHECK(!writeStereoFloatWavExclusive(existing.string(), dummy, 48000, &exists) && exists,
              "meglévő fájl felülírását el kell utasítani");
        std::ifstream in(existing, std::ios::binary);
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(content == "EREDETI", "a meglévő fájl tartalma nem változhat");
#ifndef _WIN32
        const fs::path target = dir / "symlink-cel.txt";
        {
            std::ofstream f(target, std::ios::binary);
            f << "CEL";
        }
        const fs::path link = dir / "symlink.wav";
        std::error_code ec;
        fs::create_symlink(target, link, ec);
        if (!ec) {
            bool symExists = false;
            CHECK(!writeStereoFloatWavExclusive(link.string(), dummy, 48000, &symExists),
                  "szimbolikus hivatkozáson át nem írhat");
            std::ifstream tin(target, std::ios::binary);
            std::string tcontent((std::istreambuf_iterator<char>(tin)), std::istreambuf_iterator<char>());
            CHECK(tcontent == "CEL", "a symlink célja érintetlen maradt");
        }
#endif
    }

    // 2. Induláskori takarítás: csak 1 napnál régebbi saját fájl törlődik
    {
        const fs::path oldOwn = dir / "aqulify-meresi-jel-999-1-deadbeef.wav";
        const fs::path freshOwn = dir / "aqulify-szintproba-999-2-cafebabe.wav";
        const fs::path oldForeign = dir / "mas-program.wav";
        for (const auto& p : { oldOwn, freshOwn, oldForeign }) {
            std::ofstream f(p, std::ios::binary);
            f << "x";
        }
        const auto now = fs::file_time_type::clock::now();
        std::error_code ec;
        fs::last_write_time(oldOwn, now - std::chrono::hours(25), ec);
        CHECK(!ec, "mtime beállítása oldOwn-ra");
        fs::last_write_time(freshOwn, now - std::chrono::hours(1), ec);
        fs::last_write_time(oldForeign, now - std::chrono::hours(48), ec);

        // A MeasurementSession konstruktor induláskor takarít
        FakeWorld wClean;
        auto dClean = fakeDeps(wClean);
        dClean.tempDir = dir.string();
        {
            MeasurementSession sClean(std::move(dClean));
            (void)sClean;
        }
        CHECK(!fs::exists(oldOwn), "25 órás saját ideiglenes WAV törlődött induláskor");
        CHECK(fs::exists(freshOwn), "1 órás saját ideiglenes WAV megmaradt");
        CHECK(fs::exists(oldForeign), "48 órás idegen WAV megmaradt");
        fs::remove(freshOwn, ec);
        fs::remove(oldForeign, ec);
    }

    // 3. Két párhuzamos mérés közös ideiglenes mappával (a régi fix nevű kódon elbukna)
    {
        FakeWorld w1, w2;
        auto d1 = fakeDeps(w1);
        auto d2 = fakeDeps(w2);
        d1.tempDir = dir.string();
        d2.tempDir = dir.string();

        std::mutex barMu;
        std::condition_variable barCv;
        int arrived = 0;
        std::string wav1, wav2;
        bool bothExistTogether = false;

        auto wrapPlay = [&](std::function<bool(const std::string&, std::string&)> orig, std::string& slot) {
            return [&, orig = std::move(orig)](const std::string& p, std::string& err) -> bool {
                {
                    std::unique_lock<std::mutex> lk(barMu);
                    slot = p;
                    ++arrived;
                    barCv.notify_all();
                    barCv.wait_for(lk, std::chrono::seconds(5), [&] { return arrived >= 2; });
                    if (arrived >= 2 && !wav1.empty() && !wav2.empty()) {
                        bothExistTogether = fs::exists(wav1) && fs::exists(wav2);
                    }
                }
                return orig(p, err);
            };
        };
        d1.playFile = wrapPlay(std::move(d1.playFile), wav1);
        d2.playFile = wrapPlay(std::move(d2.playFile), wav2);

        MeasurementSession s1(std::move(d1));
        MeasurementSession s2(std::move(d2));
        MeasureConfig cfg;
        cfg.durationSec = 1.0f;
        cfg.channel = "left";
        cfg.targetType = "flat";
        std::string e1, e2;
        CHECK(s1.startMeasurement(cfg, "mic1", e1), "1. mérés elindult (%s)", e1.c_str());
        CHECK(s2.startMeasurement(cfg, "mic1", e2), "2. mérés elindult (%s)", e2.c_str());

        // Megvárjuk, hogy mindkettő eljusson a playFile-ig, majd megszakítjuk a másodikat, az elsőt lefutni hagyjuk
        {
            std::unique_lock<std::mutex> lk(barMu);
            barCv.wait_for(lk, std::chrono::seconds(5), [&] { return arrived >= 2; });
        }
        s2.stop();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while ((s1.busy() || s2.busy()) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        CHECK(!s1.busy() && !s2.busy(), "mindkét mérés lezárult");
        CHECK(!wav1.empty() && !wav2.empty(), "mindkét mérés létrehozta a WAV fájlt");
        CHECK(wav1 != wav2, "a két párhuzamos mérés különböző fájlnéven futott (%s vs %s)", wav1.c_str(), wav2.c_str());
        CHECK(bothExistTogether, "a két WAV fájl egyszerre létezett a közös mappában");
        CHECK(!fs::exists(wav1) && !fs::exists(wav2), "a mérés végén és megszakításnál is törlődött mindkét fájl");
    }
}

int main(int argc, char** argv) {
    // "test_room persist": csak a mérések megőrzése (a mutánspróbákhoz; "persist fast": a valós idejű mérések nélkül, "persist restart": csak az újraindítás)
    if (argc > 1 && std::string(argv[1]) == "persist") {
        if (argc > 2 && std::string(argv[2]) == "restart") persist::sessionRestart();
        else persist::all(!(argc > 2 && std::string(argv[2]) == "fast"));
        std::printf("\nSIKER: a mérések megőrzése sikeres\n");
        return 0;
    }
    if (argc > 2 && std::string(argv[1]) == "persist-child") return persist::killChild(argv[2]);   // a SIGKILL-próba gyermeke
    if (argc > 1 && std::string(argv[1]) == "persist-time") {   // időmérés, nem teszt
        persist::timing(argc > 2 ? argv[2] : nullptr);
        return 0;
    }
    // "test_room detailed": csak a Részletes korrekció szakasza
    if (argc > 1 && std::string(argv[1]) == "detailed") {
        detailed::all();
        std::printf("\nSIKER: a Részletes korrekció szakasza sikeres\n");
        return 0;
    }
    // "test_room k9" / "k10": csak a mikrofonindítás újrapróbálása / a szintpróba ítélete
    if (argc > 1 && std::string(argv[1]) == "k9") {
        testK9MicStartRetry();
        std::printf("\nSIKER: a K9 szakasz sikeres\n");
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "k10") {
        testLevelCheckAgcDetection();
        testK10LevelStepNeedsSignal();
        std::printf("\nSIKER: a K10 szakasz sikeres\n");
        return 0;
    }
    // "test_room s5": csak az S5-1 szakasz (a mutánspróbához)
    if (argc > 1 && std::string(argv[1]) == "s5") {
        testS5Alignment();
        std::printf("\nSIKER: az S5-1 szakasz sikeres\n");
        return 0;
    }
    // "test_room lr": csak a bal–jobb igazítás pontonkénti számai
    if (argc > 1 && std::string(argv[1]) == "lr") {
        testPointLr();
        std::printf("\nSIKER: a bal–jobb igazítás szakasza sikeres\n");
        return 0;
    }
    // "test_room l4": csak a basszus-összhang L4 szakasza (a mutánspróbához)
    if (argc > 1 && std::string(argv[1]) == "l4") {
        testL4SumMeasure();
        std::printf("\nSIKER: az L4 szakasz sikeres\n");
        return 0;
    }
    // "test_room l1": csak a basszus-összhang L1 szakasza (a mutánspróbához)
    if (argc > 1 && std::string(argv[1]) == "l1") {
        testL1BassJoint();
        std::printf("\nSIKER: az L1 szakasz sikeres\n");
        return 0;
    }
    // "test_room w1": csak a W1 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "w1") {
        testW1EngineFormula();
        std::printf("\nSIKER: a W1 szakasz sikeres\n");
        return 0;
    }
    // "test_room l0": csak a basszus-összhang L0 szakasza (a mutánspróbához)
    if (argc > 1 && std::string(argv[1]) == "l0") {
        testL0BassPair();
        std::printf("\nSIKER: az L0 szakasz sikeres\n");
        return 0;
    }
    // "test_room b1": csak a B1 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "b1") {
        testB1ExcessCommon();
        std::printf("\nSIKER: a B1 szakasz sikeres\n");
        return 0;
    }
    // "test_room f0": csak az F0 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "f0") {
        testF0VerifyIrAndLeftLength();
        std::printf("\nSIKER: az F0 szakasz sikeres\n");
        return 0;
    }
    // "test_room k2r": csak a K2/2 telefonos felvevő (a mutánspróbákhoz; "k2r fast": a valós idejű munkamenet nélkül)
    if (argc > 1 && std::string(argv[1]) == "k2r") {
        k2remote::codecAndHub();
        k2remote::alignOffline();
        k2remote::pathTestOffline();
        k2remote::testK24ZeroLog();
        k2remote::goldenLocalSignal();
        if (!(argc > 2 && std::string(argv[2]) == "fast")) k2remote::sessionWithFakePhone();
        std::printf("\nSIKER: a K2/2 telefonos felvevő sikeres\n");
        return 0;
    }
    // "test_room k2cal": csak a K2/1 kalibrációolvasó és -tár (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "k2cal") {
        k2cal::parseVectors();
        k2cal::storeBasics();
        k2cal::storeLimitsAndBadInputs();
        k2cal::storeAtomicAndCorruption();
        k2cal::storeResolveAndMeasureConfig();
        std::printf("\nSIKER: a K2/1 kalibrációolvasó és -tár sikeres\n");
        return 0;
    }
    // "test_room elo": csak az elő-rész szakasza (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "elo") {
        testPreRollFlatLoop();
        std::printf("\nSIKER: az elő-rész szakasza sikeres\n");
        return 0;
    }
    // "test_room u1": csak az U1 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "u1") {
        testU1VerifyMeasurement();
        std::printf("\nSIKER: az U1 szakasz sikeres\n");
        return 0;
    }
    // "test_room u2": csak az U2 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "u2") {
        testU2Refine();
        std::printf("\nSIKER: az U2 szakasz sikeres\n");
        return 0;
    }
    // "test_room k1": csak a K1 szakasz (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "k1") {
        testK1Warmup();
        std::printf("\nSIKER: a K1 szakasz sikeres\n");
        return 0;
    }
    // "test_room k24": a nullasorozatok és az útvonal-próba naplója
    if (argc > 1 && std::string(argv[1]) == "k24") {
        k2remote::testK24ZeroLog();
        std::printf("\nSIKER: a K24 szakasz sikeres\n");
        return 0;
    }
    // "test_room k25": digitális csend a telefonos mikrofonnál (16 bites kerekítés, kapu, pufferkiesés)
    if (argc > 1 && std::string(argv[1]) == "k25") {
        k2remote::testK25DigitalSilence();
        std::printf("\nSIKER: a K25 szakasz sikeres\n");
        return 0;
    }
    // "test_room k30": a telefonos mérésből nem készül korrekció (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "k30") {
        k2remote::testK30PhoneViewOnly();
        std::printf("\nSIKER: a K30 szakasz sikeres\n");
        return 0;
    }
    // "test_room k23": a brumm nélküli zajhatár és a részleges ellenőrző kör
    if (argc > 1 && std::string(argv[1]) == "k23") {
        testK23HumNoise();
        testK23PartialRound();
        std::printf("\nSIKER: a K23 szakasz sikeres\n");
        return 0;
    }
    // "test_room 2a": a zajhiba hiányzó szintje és a bal–jobb figyelmeztetés
    if (argc > 1 && std::string(argv[1]) == "2a") {
        testNoisyNeedDb();
        testLrLevelWarning();
        std::printf("\nSIKER: a 2a szakasz sikeres\n");
        return 0;
    }
    // "test_room brumm": a brumm-védelem ("brumm fast": a valós idejű mérések nélkül)
    if (argc > 1 && std::string(argv[1]) == "brumm") {
        testHumGuardMath();
        if (!(argc > 2 && std::string(argv[2]) == "fast")) testHumGuardSession();
        std::printf("\nSIKER: a brumm-védelem szakasza sikeres\n");
        return 0;
    }
    // "test_room k22": csak a lejátszás késéséhez igazított mérés (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "k22") {
        testK22StartDelay();
        std::printf("\nSIKER: a K22 szakasz sikeres\n");
        return 0;
    }
    // "test_room k29": a két csippanás a helyi mérésben
    if (argc > 1 && std::string(argv[1]) == "k29") {
        testK29TimingChirps();
        std::printf("\nSIKER: a K29 szakasz sikeres\n");
        return 0;
    }
    // "test_room s1": csak a hangzást megőrző cél (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "s1") {
        testS1PreserveTarget();
        std::printf("\nSIKER: az S1 szakasz sikeres\n");
        return 0;
    }
    // "test_room m1": csak az automatikus korrekció szakaszai (a mutánspróbákhoz)
    if (argc > 1 && std::string(argv[1]) == "m1") {
        testSmoothingAndAutoEq();
        testTargetCurveAndAutoEqLimitsAndVarSmooth();
        testM1AutoEqCutCap();
        testPerChannelAutoEq();
        std::printf("\nSIKER: az M1 szakasz sikeres\n");
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "csd") {   // "test_room csd": csak a vízesés
        testR1Csd();
        testCsdDense();
        std::printf("\nSIKER: a vízesés szakasza sikeres\n");
        return 0;
    }
    // "test_room kep": az impulzusválasz idő–frekvencia képe ("kep ido": processzoridő, nem teszt)
    if (argc > 1 && std::string(argv[1]) == "kep") {
        if (argc > 2 && std::string(argv[2]) == "ido") { kep::timing(); return 0; }
        kep::all();
        std::printf("\nSIKER: a kép szakasz sikeres\n");
        return 0;
    }
    // "test_room zenges": a szoba zengései, az állandó zajok és a zajgörbe ("zenges ido": processzoridő, nem teszt; "zenges munkamenet": csak a bekötés)
    if (argc > 1 && std::string(argv[1]) == "zenges") {
        if (argc > 2 && std::string(argv[2]) == "ido") { zenges::timing(); return 0; }
        if (argc > 2 && std::string(argv[2]) == "munkamenet") { zenges::session(); std::printf("\nSIKER: a zengés bekötése sikeres\n"); return 0; }
        zenges::all();
        std::printf("\nSIKER: a zengés szakasz sikeres\n");
        return 0;
    }
    std::printf("==========================================\n");
    std::printf("Aqulify Szobamérő Mag Tesztek (include/room/)\n");
    std::printf("==========================================\n");

    testSweepAndInverse();
    testSyntheticRoomDeconvolution();
    testSmoothingAndAutoEq();
    testMicCalibration();
    k2cal::parseVectors();
    k2cal::storeBasics();
    k2cal::storeLimitsAndBadInputs();
    k2cal::storeAtomicAndCorruption();
    k2cal::storeResolveAndMeasureConfig();
    testProcessMeasurementEndToEnd();
    testMeasurementSession();
    testRealisticMicClickDcAndCal();
    testTargetCurveAndAutoEqLimitsAndVarSmooth();
    testM1AutoEqCutCap();
    testMultiPointPowerAvgAndRecompute();
    testLevelCheckAgcDetection();
    testK10LevelStepNeedsSignal();
    testPerChannelAutoEq();
    testPointLr();
    testSubsonicRecommend();
    testR0Parity();
    testPreRollFlatLoop();
    testR0LongIrAndReverbRoom();
    testR0ComplexResponse();
    testR0IrStoreAndFrames();
    testR0SessionKeepIrAndLimit();
    persist::all(true);
    testR1AcousticsKnownRt();
    testR1NoiseFloorValidity();
    testR1Etc();
    testR1Step();
    testR1Csd();
    testCsdDense();
    testR1SessionAndJson();
    testR3aDelayAndGroupDelay();
    testR3aMinPhaseBiquadAndAllpass();
    testR3aFdwAndWindow();
    testR3aSessionAndJson();
    testR3aBandEdgeHold();
    testJ4aMeasuredRawCurves();
    testJ2WasapiErrorsAndStartTimeout();
    testK9MicStartRetry();
    testS3MicRawState();
    testS3HumRemove();
    testS3HumGateL4();
    testS3SessionHumAndRaw();
    testK1Warmup();
    testK22StartDelay();
    testK29TimingChirps();
    testK23HumNoise();
    testK23PartialRound();
    testNoisyNeedDb();
    testLrLevelWarning();
    testHumGuardMath();
    testHumGuardSession();
    testU1VerifyMeasurement();
    testU2Refine();
    testF0VerifyIrAndLeftLength();
    testB1ExcessCommon();
    testL0BassPair();
    testL1BassJoint();
    testW1EngineFormula();
    testL4SumMeasure();
    testS5Alignment();
    testS1PreserveTarget();
    detailed::all();
    zenges::all();
    kep::all();
    k2remote::codecAndHub();
    k2remote::alignOffline();
    k2remote::pathTestOffline();
    k2remote::testK24ZeroLog();
    k2remote::goldenLocalSignal();
    k2remote::sessionWithFakePhone();
    k2remote::testK25DigitalSilence();
    k2remote::testK30PhoneViewOnly();
    testUniqueTempWavs();

    std::printf("\n==========================================\n");
    std::printf("SIKER: Minden szobamérő mag teszt sikeres!\n");
    std::printf("==========================================\n");
    return 0;
}
