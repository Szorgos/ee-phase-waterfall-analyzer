#pragma once
/**
 * @file measurement_session.hpp
 * @brief A szobamérés lefolytatása a motorban: mérőjel lejátszása a motor saját lejátszóján, közben felvétel a
 *        mikrofonról, majd kiértékelés (measurement_manager.hpp).
 *
 * Menete (startMeasurement):
 *  1. a gépen szóló zene szünetel; a mikrofon felvétele indul;
 *  2. a DSP-lánc mérési módba kerül (bypassChain(Full): az EQ, a konvolver, a hangszínező modulok és a kimeneti
 *     késleltetés ki; a keresztváltó és a limiter marad – a hangszórók védelme). Ellenőrző mérésnél (U1, verify)
 *     bypassChain(Verify): ugyanaz kapcsol ki, mint Full-nál (a hangszínező modulok, a Mono-keverés és a
 *     mélyvágás), de a korrekció (EQ, konvolver, előerősítés, kimeneti fokozat) bent marad (measure_bypass.hpp);
 *  3. a mérőjel (log sweep egy ideiglenes WAV fájlból) a meglévő lejátszón szól, a választott csatorná(ko)n. A fájl
 *     bemelegítéssel kezdődik (K1): halk rózsaszín zaj, utána csend. A kimenet megnyitásának, a DAC
 *     újraszinkronizálásának és az erősítő ébredésének kattanása így a bemelegítésre esik. A háttérzaj a bemelegítés
 *     utáni csendből jön, amikor a kimenet már működik, és a kiértékelés is csak ott kezdődik;
 *  4. a lejátszás és a felvétel leáll, a lánc visszaáll (bypassChain(Off)) – hiba és leállítás esetén is;
 *  5. a felvétel kiértékelése a háttérszálon; az eredmény JSON-üzenetként a post-on át a felületre megy.
 *
 * Ellenőrző mérés (U1, startMeasurement(..., verify = true)): a pontjai külön listába kerülnek (verifyPoints_), és
 * soha nem keverednek a korrekció nélküli pontokkal (points_): azokból készül a görbe, a cél és a javaslat, ezekből
 * csak a verify_* eredménymezők (resultJson). Ellenőrző mérés csak korrekció nélküli pont mellett indul (NO_POINTS).
 * F0a: keepIr mellett az ellenőrző pont IR-je is megmarad (külön, legfeljebb kMaxIrPoints pontnál); a getIr, a
 * responseJson és rajtuk át a híd IR- és elemzőüzenetei a közös azonosítóval ezt is megtalálják.
 *
 * Finomító kör (U2, refine_eq.hpp): ha a motor ismeri a lánc EQ-ját (SessionDeps::chainEq), az ellenőrző pontokból a
 * lánc mostani sávjainak finomítása is az eredménybe kerül (refine_*), vagy a leállás oka. Egy ellenőrző pontsor egy
 * kör: append nélküli új ellenőrző mérés megváltozott lánccal új kört kezd (az előző kör görbéje a verifyHistory_-ba
 * kerül); ugyanazzal a lánccal megismételve a kör pontjait cseréli.
 *
 * Szintellenőrzés (startLevelCheck): rövidebb bemelegítés után rózsaszín zaj a mérés szintjén, közben a mikrofon
 * szintje 100 ms-onként ("mic_level", a bemelegítés alatt nem); legfeljebb 15 s, vagy amíg a felület le nem állítja.
 *
 * Megőrzés (N8, measurement_store.hpp): ha a SessionDeps::storeDir meg van adva, a mérés állapota minden változás után,
 * az eredmény kiküldését követően lemezre kerül (külön mentőszálon), és a következő példány ezzel indul. Csak ekkor
 * mennek ki az eredmény megőrzésről szóló mezői (measured_at, mic_*, output_name, restored, algo_old, save_state, tune).
 *
 * Minden visszahívás a munkaszálról hívódik: a post-nak szálbiztosnak kell lennie (ws_bridge: postBroadcast).
 * Platformfüggő rész nincs: a mikrofont a makeMic adja (mic_capture.hpp), a lejátszást a playFile.
 */
#include "alignment_analysis.hpp"
#include "bass_pair.hpp"
#include "complex_response.hpp"
#include "hum_remove.hpp"
#include "measure_bypass.hpp"
#include "measurement_archive.hpp"
#include "measurement_manager.hpp"
#include "measurement_store.hpp"
#include "mic_capture.hpp"
#include "mic_path_test.hpp"
#include "refine_eq.hpp"
#include "remote_mic_align.hpp"
#include "remote_mic_capture.hpp"
#include "start_delay.hpp"
#include "stored_point.hpp"
#include "sub_align.hpp"
#include "sweep.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace aqulify::room {

struct SessionDeps {
    std::function<void(MeasureBypass mode)> bypassChain;                       // mérési mód (Full / Verify) be, Off: ki
    // Opcionális (U1): a lánc mérés alatt érvényes előerősítése (dB). Ellenőrző mérésnél a negatív előerősítés is
    // bent van; a verify_preamp_db és a verify_low_snr mező ebből számol. Üres: a mezők nem mennek ki.
    std::function<float()> chainPreampDb;
    // Opcionális (U2): a lánc EQ-ja (be van-e kapcsolva, külön bal / jobb, a sávok). Ellenőrző mérés indulásakor
    // pillanatkép készül róla: a finomítás ebből, a mérés alatt ténylegesen szóló sávokból indul. Üres: nincs
    // finomítás (nincs refine_* és verify_round mező). Ugyanez a helyzet, ha nullopt-ot ad: a korrekció nem az EQ-n szól
    // (bekapcsolt Convolver), ezért EQ-sávot finomítani nem lehet; az ellenőrző görbe és az eltérés ilyenkor is megvan.
    std::function<std::optional<ChainEq>()> chainEq;
    std::function<bool(const std::string& path, std::string& error)> playFile; // a motor lejátszója
    std::function<void()> stopPlayback;
    std::function<void()> pauseMedia;                                          // a szóló zene szüneteltetése
    std::function<std::unique_ptr<MicCapture>()> makeMic;
    std::function<void(const std::string& json)> post;                         // szálbiztos küldés a felületre
    std::string tempDir;                                                       // üres: a rendszer ideiglenes mappája
    // Bemelegítés a mérőjel és a szintpróba elején (K1). A motor nem állítja (mindig be); a felületről és a
    // WS-ről nem kapcsolható. Csak a test_room kapcsolja ki a bemelegítés előtti viselkedéssel való összevetéshez.
    bool warmup = true;
    // K29: a két halk csippanás a helyi mérőjelben. Ez sem állítható a felületről: csak a test_room kapcsolja ki, a
    // csippanás nélküli jellel való összevetéshez.
    bool timingChirp = true;
    // K2: a telefonos mérőmikrofonok (üres: nincs telefonos bemenet). A "remote:<mic_key>" bemenet ezen át vesz fel.
    std::shared_ptr<RemoteMicHub> remoteHub;
    // K2: a mikrofon saját kalibrációs kötése (mic_key) → cal_id vagy üres (az audio_devices cal_id-jéhez és az
    // ajánlási sorrendhez; terméknév szerinti öröklés nincs). Üres függvény: nincs cal_id.
    std::function<std::string(const std::string&)> calIdOf;
    // N8: a mérések megőrzésének mappája (UTF-8). Üres: nincs megőrzés, és az eredmény bitre a régi.
    std::string storeDir;
    MeasStoreOptions storeOptions;
    // Mérések tára (M1): opcionális tár-beállítások (határok, teszt-illesztések).
    ArchiveOptions archiveOptions;
    // N8, opcionális: a szóló kimenet olvasható neve. A startMeasurement hívójának szálán hívódik (nem a munkaszálon).
    std::function<std::string()> outputName;
    // 2.1 mélynyomó-illesztés L2, opcionális: a motor aktuális mintavételi frekvenciája (Hz); üres: 48000 Hz.
    std::function<double()> sampleRate;
};

/** JSON-szöveg idézőjelek közé, a szükséges escape-ekkel. */
inline std::string jsonStr(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o += static_cast<char>(c);
        }
    }
    return o + "\"";
}

/** 32 bites lebegőpontos, sztereó WAV fejléc összeállítása (44 bájt). */
inline void buildStereoFloatWavHeader(uint8_t hdr[44], uint32_t dataBytes, uint32_t sr) {
    auto put32 = [&](size_t off, uint32_t v) {
        hdr[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        hdr[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        hdr[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        hdr[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };
    auto put16 = [&](size_t off, uint16_t v) {
        hdr[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        hdr[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    std::memcpy(hdr + 0, "RIFF", 4);
    put32(4, 36u + dataBytes);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    put32(16, 16u);
    put16(20, 3u);      // IEEE float
    put16(22, 2u);      // sztereó
    put32(24, sr);
    put32(28, sr * 8u);
    put16(32, 8u);
    put16(34, 32u);
    std::memcpy(hdr + 36, "data", 4);
    put32(40, dataBytes);
}

/**
 * 32 bites lebegőpontos, sztereó WAV kizárólagos létrehozása és írása:
 * meglévő fájlt vagy szimbolikus hivatkozást nem ír felül (POSIX: O_CREAT|O_EXCL|O_NOFOLLOW,
 * Windows: CREATE_NEW | FILE_FLAG_OPEN_REPARSE_POINT).
 */
inline bool writeStereoFloatWavExclusive(const std::string& path, const std::vector<float>& interleaved, uint32_t sr,
                                         bool* alreadyExists = nullptr) {
    if (alreadyExists) *alreadyExists = false;
    const uint32_t dataBytes = static_cast<uint32_t>(interleaved.size() * sizeof(float));
    uint8_t hdr[44];
    buildStereoFloatWavHeader(hdr, dataBytes, sr);

#ifdef _WIN32
    const int wn = MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
    if (wn <= 0) return false;
    std::wstring wpath(static_cast<size_t>(wn), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), wpath.data(), wn);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (alreadyExists && (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS)) *alreadyExists = true;
        return false;
    }
    auto writeAll = [&](const uint8_t* p, size_t n) -> bool {
        size_t off = 0;
        while (off < n) {
            const DWORD chunk = static_cast<DWORD>((std::min)(n - off, size_t{ 1u << 24 }));
            DWORD written = 0;
            if (!WriteFile(h, p + off, chunk, &written, nullptr) || written == 0) return false;
            off += written;
        }
        return true;
    };
    const bool ok = writeAll(hdr, sizeof(hdr)) &&
                    writeAll(reinterpret_cast<const uint8_t*>(interleaved.data()), dataBytes);
    CloseHandle(h);
    if (!ok) DeleteFileW(wpath.c_str());
    return ok;
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) {
        if (alreadyExists && errno == EEXIST) *alreadyExists = true;
        return false;
    }
    auto writeAll = [&](const uint8_t* p, size_t n) -> bool {
        size_t off = 0;
        while (off < n) {
            const ssize_t w = ::write(fd, p + off, n - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (w == 0) return false;
            off += static_cast<size_t>(w);
        }
        return true;
    };
    const bool ok = writeAll(hdr, sizeof(hdr)) &&
                    writeAll(reinterpret_cast<const uint8_t*>(interleaved.data()), dataBytes);
    const int closeRc = ::close(fd);
    if (!ok || closeRc != 0) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return false;
    }
    return true;
#endif
}

/** 32 bites lebegőpontos, sztereó WAV írása. */
inline bool writeStereoFloatWav(const std::string& path, const std::vector<float>& interleaved, uint32_t sr) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const uint32_t dataBytes = static_cast<uint32_t>(interleaved.size() * sizeof(float));
    uint8_t hdr[44];
    buildStereoFloatWavHeader(hdr, dataBytes, sr);
    f.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    f.write(reinterpret_cast<const char*>(interleaved.data()), dataBytes);
    return static_cast<bool>(f);
}

/** RAII őr ideiglenes mérőjel-WAV fájlhoz: kilépéskor, hibánál és megszakításnál is törli a fájlt. */
struct TempWavGuard {
    std::string path;
    TempWavGuard() = default;
    explicit TempWavGuard(std::string p) : path(std::move(p)) {}
    TempWavGuard(const TempWavGuard&) = delete;
    TempWavGuard& operator=(const TempWavGuard&) = delete;
    TempWavGuard(TempWavGuard&& o) noexcept : path(std::move(o.path)) { o.path.clear(); }
    TempWavGuard& operator=(TempWavGuard&& o) noexcept {
        if (this != &o) {
            remove();
            path = std::move(o.path);
            o.path.clear();
        }
        return *this;
    }
    ~TempWavGuard() { remove(); }
    bool empty() const { return path.empty(); }
    void remove() {
        if (path.empty()) return;
        std::error_code ec;
        std::filesystem::remove(path, ec);
        path.clear();
    }
};

/** Folyamatonként és mérésenként egyedi, kizárólagosan létrehozott ideiglenes WAV fájl. */
inline TempWavGuard createUniqueTempWav(const std::filesystem::path& dir, const char* prefix,
                                        const std::vector<float>& interleaved, uint32_t sr) {
    static std::atomic<uint64_t> gSeq{ 0 };
#ifdef _WIN32
    const uint64_t pid = static_cast<uint64_t>(GetCurrentProcessId());
#else
    const uint64_t pid = static_cast<uint64_t>(::getpid());
#endif
    std::random_device rd;
    for (int attempt = 0; attempt < 32; ++attempt) {
        const uint64_t seq = ++gSeq;
        const uint64_t rnd = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()) ^
                             static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        char nameBuf[128];
        std::snprintf(nameBuf, sizeof(nameBuf), "aqulify-%s-%llu-%llu-%08llx.wav", prefix,
                      static_cast<unsigned long long>(pid), static_cast<unsigned long long>(seq),
                      static_cast<unsigned long long>(rnd & 0xFFFFFFFFull));
        const std::string full = (dir / nameBuf).string();
        bool exists = false;
        if (writeStereoFloatWavExclusive(full, interleaved, sr, &exists)) {
            return TempWavGuard(full);
        }
        if (!exists) return TempWavGuard{};
    }
    return TempWavGuard{};
}

/** A saját mérési ideiglenes WAV fájlnév felismerése (takarításhoz). */
inline bool isOwnTempWavName(const std::string& name) {
    if (name.size() < 12 || name.rfind(".wav") != name.size() - 4) return false;
    static constexpr const char* kPrefixes[] = {
        "aqulify-meresi-jel",
        "aqulify-subalign-jel",
        "aqulify-szintproba",
        "aqulify-utvonalproba",
    };
    for (const char* pref : kPrefixes) {
        const size_t plen = std::strlen(pref);
        if (name.rfind(pref, 0) == 0 && (name.size() == plen + 4 || name[plen] == '-')) return true;
    }
    return false;
}

/** Induláskor törli az egy napnál régebbi, bent maradt saját ideiglenes mérőjel-fájlokat (symlinkhez nem nyúl). */
inline void cleanupOldTempWavs(const std::filesystem::path& dir,
                               std::chrono::hours maxAge = std::chrono::hours(24)) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (dir.empty() || !fs::exists(dir, ec) || ec) return;
    const auto now = fs::file_time_type::clock::now();
    for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path p = it->path();
        const std::string name = p.filename().string();
        if (!isOwnTempWavName(name)) continue;
        std::error_code stEc;
        const fs::file_status st = fs::symlink_status(p, stEc);
        if (stEc || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        std::error_code tmEc;
        const auto mtime = fs::last_write_time(p, tmEc);
        if (tmEc) continue;
        if (now > mtime && (now - mtime) > maxAge) {
            std::error_code rmEc;
            fs::remove(p, rmEc);
        }
    }
}

class MeasurementSession {
public:
    static constexpr uint32_t kRate = 48000;
    static constexpr double kLeadSec = 0.5;        // csend közvetlenül a sweep előtt
    static constexpr double kTailSec = 1.5;        // a mérőjel utáni felvétel (lecsengés + rendszerkésés)
    static constexpr double kNoiseWindowSec = 0.20;// a háttérzaj a sweep előtti utolsó 200 ms csendből (a fájl szerint)

    // Bemelegítés (K1). A mérőjel-fájl eleje: [zaj kWarmupSec][csend kWarmupGapSec][csend kLeadSec][sweep]. Egyetlen
    // fájl, ezért a kimenet a bemelegítés és a sweep között nem nyílik újra. A zaj szintje a mérési szinthez kötött:
    // RMS-e kWarmupRelDb-lel a sweep RMS-e alatt, a csúcsa legfeljebb a mérési szint (a sweep csúcsa).
    static constexpr double kWarmupSec = 1.5;      // halk rózsaszín zaj (a felfutással és a lecsengéssel együtt)
    static constexpr double kWarmupFadeSec = 0.3;  // Hann-felfutás az elején, Hann-lecsengés a végén
    static constexpr double kWarmupGapSec = 1.0;   // csend a zaj után: a zaj és a terem lecsengése ne lógjon a zajmérésbe
    static constexpr double kWarmupRelDb = -20.0;  // a zaj RMS-e a mérőjel (sweep / szintpróbazaj) RMS-éhez képest
    static constexpr double kLevelWarmupSec = 1.0; // szintpróba: rövidebb bemelegítés
    static constexpr double kLevelWarmupGapSec = 0.3;
    static constexpr uint32_t kWarmupSeed = 20261217u;   // rögzített mag: a bemelegítő zaj minden mérésnél ugyanaz
    static constexpr size_t kWarmupFrames = static_cast<size_t>(kWarmupSec * kRate);
    static constexpr size_t kWarmupGapFrames = static_cast<size_t>(kWarmupGapSec * kRate);
    static constexpr size_t kWarmupFadeFrames = static_cast<size_t>(kWarmupFadeSec * kRate);
    static constexpr size_t kLevelWarmupFrames = static_cast<size_t>(kLevelWarmupSec * kRate);
    static constexpr size_t kLevelWarmupGapFrames = static_cast<size_t>(kLevelWarmupGapSec * kRate);

    // K29: két halk csippanás a helyi mikrofonos mérőjelben (a telefonos pilot jele, kChirpRelDb-lel halkabban). A kettő
    // távolságából látszik, ha a lejátszás közben megakadt, és javítható a mikrofon és a DAC órájának eltérése. Az első
    // a bemelegítő zaj utáni csendben szól: a zaj, a sweep és a zajmérő ablak helye a fájlban a régi. A második a
    // kiértékelt lecsengés után. Ha bármelyik nem hallatszik (pl. mélysugárzó), a mérés a K22 szerint megy tovább.
    static constexpr double kChirpRelDb = -12.0;         // a csúcsa a sweep csúcsához képest
    static constexpr double kChirpGapSec = 0.1;          // a bemelegítő zaj vége és az első csippanás között
    static constexpr double kChirpAfterTailSec = 0.15;   // a lecsengés vége után (a kiértékelt rész legfeljebb 0,1 s-mal hosszabb)
    static constexpr double kChirpRecTailSec = 0.5;      // felvétel a második csippanás után
    static constexpr double kChirpSearchSec = 0.1;       // ± ennyi az első csippanás keresése a mért késés körül
    static constexpr double kChirpSlackSec = 0.3;        // ± ennyi a másodiké (a kArrivalTolSec-nél nagyobb)
    // Ennél nagyobb eltérés megakadásnak számít. Két csippanásból a rövid megakadás és az óraeltérés nem különböztethető
    // meg: 9 s-os távolságnál 300 ppm = 2,7 ms.
    static constexpr double kChirpMaxDriftPpm = 300.0;
    static constexpr double kChirpMinFixPpm = 2.0;       // ez alatt a felvétel érintetlen marad (12 s-os sweepnél 24 µs)
    static constexpr double kEvalSlackSec = 0.1;         // a kiértékelt rész legfeljebb ennyivel hosszabb a kért lecsengésnél

    static constexpr double kMaxTailSec = 4.0;     // "zengés" mód: a leghosszabb lecsengés (a konvolver-tár 5,46 s-ig fogad)
    static constexpr size_t kMaxIrPoints = 10;     // ennyi pont IR-je marad meg; a régebbieké törlődik (a pont marad)
    // F0b: "both" mérésnél a bal szakasz vége ennyivel a jobb sweep lejátszásának kezdete előtt (az óraeltérés és a
    // nulla késésű hurok tartaléka; a valódi rendszerkésés ennél nagyobb)
    static constexpr double kSplitGuardSec = 0.010;

    // K22: a lejátszás valódi késése a helyi mikrofonnál (start_delay.hpp). A mérés ablakai ehhez igazodnak, és a
    // felvétel ennyivel tovább tart.
    static constexpr double kMaxStartDelaySec = 3.0;     // ennél nagyobb késésnél hiba
    // A felvétel legfeljebb ennyivel hosszabb: a fájl végén 3 s csend van, és a lejátszást annak vége előtt kell leállítani
    static constexpr double kMaxExtraRecSec = 2.9;
    static constexpr double kMinDecaySec = 0.3;          // az utolsó sweep vége után legalább ennyi felvétel kell (a szelet hossza)
    static constexpr double kArrivalTolSec = 0.25;       // a sweep ennél messzebb nem érkezhet a mért késés szerinti helyétől

    // K10: a szintpróba 6 dB-es lépcsőjének ítélete (automatikus erősítés).
    static constexpr int kLevelNoiseSlices = 5;          // a zajszint a lejátszás előtti csendből: ennyi 100 ms-os csúcs
    static constexpr float kLevelMinSnrDb = 12.0f;       // ennyivel kell a jelnek a zaj fölött lennie az ítélethez
    static constexpr float kLevelMinPeakDb = -45.0f;     // ennél halkabb felvételről sem ítélünk
    struct LevelStepVerdict {
        bool judged = false;       // a tesztjel elég erős volt-e az ítélethez
        float dropDb = 6.0f;       // a mért esés (csak judged mellett érvényes)
        bool agcWarning = false;
    };
    /**
     * `hiDb` / `loDb`: a csúcsok mediánja a lépcső előtt és alatt, `noiseDb`: a zajszint (NaN: nem ismert), mind dBFS.
     * Ha a jel nincs elég messze a zaj fölött (halk, vagy el sem jut a mikrofonhoz), a szobazaj nem esik 6 dB-t a
     * lépcsővel együtt: ebből nem következik automatikus erősítés, ezért nem jelzünk.
     */
    static LevelStepVerdict judgeLevelStep(float hiDb, float loDb, float noiseDb) {
        LevelStepVerdict v;
        if (!(hiDb > kLevelMinPeakDb && hiDb - noiseDb >= kLevelMinSnrDb)) return v;   // NaN zajszint: sem ítélünk
        v.judged = true;
        v.dropDb = hiDb - loDb;
        v.agcWarning = std::fabs(v.dropDb - 6.0f) > 1.5f;
        return v;
    }

    /**
     * K22: a bemelegítő zaj késése a rec[from]-tól (0..kMaxStartDelaySec). Két félben keres, mert a helyes félben a
     * keresett zaj mellett a sweep még nincs a vizsgált részben (a fájlban a zaj után legalább 1,5 s csend van).
     */
    static start_delay::Hit measureStartDelay(const std::vector<float>& noise, const std::vector<float>& rec, size_t from) {
        const size_t mid = static_cast<size_t>(kMaxStartDelaySec / 2 * kRate), top = static_cast<size_t>(kMaxStartDelaySec * kRate);
        const auto a = start_delay::findReferenceDelay(noise, rec, from, 0, mid, kRate);
        const auto b = start_delay::findReferenceDelay(noise, rec, from, mid, top, kRate);
        return b.score > a.score ? b : a;
    }

    using StoredIr = room::StoredIr;   // stored_point.hpp

    /**
     * Az exportált IR (measurement_ir_get / _save, és a measurement_response késése) kezdete a tárolt IR-ben: a régi,
     * rögzített elő-rész (kLongIrPreMs) szerint, így az export a hosszabb elő-rész mellett is a régi mintákat adja.
     */
    static size_t irExportStart(const StoredIr& s) {
        const size_t legacy = static_cast<size_t>(std::round(kLongIrPreMs * 0.001 * kRate));
        return (std::min)(s.ir.size(), s.pre > legacy ? s.pre - legacy : size_t{0});
    }

    explicit MeasurementSession(SessionDeps d) : d_(std::move(d)) {
        try { cleanupOldTempWavs(tempDir()); } catch (...) {}   // egy olvashatatlan nevű idegen fájl ne akadályozza az indulást
        if (!d_.storeDir.empty()) restore();
    }
    ~MeasurementSession() {
        stop();
        join();
        if (persist_) persist_->shutdown(kSaveWaitMs);
    }
    MeasurementSession(const MeasurementSession&) = delete;
    MeasurementSession& operator=(const MeasurementSession&) = delete;

    bool busy() const { return busy_.load(); }

    /** {"type":"audio_devices","inputs":[{id,name,default}]} – a monitorok nélkül. */
    std::string listInputsJson() {
        std::ostringstream o;
        o << "{\"type\":\"audio_devices\",\"inputs\":[";
        auto mic = d_.makeMic ? d_.makeMic() : nullptr;
        bool first = true;
        if (mic) {
            for (const auto& in : mic->listInputs(false)) {
                if (!first) o << ',';
                first = false;
                o << "{\"id\":" << jsonStr(in.id) << ",\"name\":" << jsonStr(in.name)
                  << ",\"default\":" << (in.isDefault ? "true" : "false") << '}';
            }
        }
        // K2: a telefonos mikrofonok (a terv 7.3 opcionális mezőivel); telefon nélkül a lista bitre a régi
        std::string rem = d_.remoteHub ? d_.remoteHub->inputsJson(d_.calIdOf) : std::string();
        if (!rem.empty() && first) rem.erase(0, 1);   // nincs helyi elem: a vezető vessző nem kell
        o << rem;
        o << "],\"available\":" << ((mic || !rem.empty()) ? "true" : "false") << '}';
        return o.str();
    }

    /**
     * K2: a telefonos mikrofon útvonal-próbája (start_mic_path_test) a háttérben; az eredmény "mic_path_result".
     * false: már fut egy mérés (error = "BUSY").
     */
    bool startMicPathTest(const std::string& device, const std::string& channel, float levelDb, std::string& error) {
        if (!begin(error)) return false;
        worker_ = std::thread([this, device, channel, levelDb] { runPathTest(device, channel, levelDb); finish(); });
        return true;
    }

    /** K2: az útvonal-próba jele és a helyek a 48 kHz-es fájlban (fájlmintában). */
    struct PathPlan {
        size_t p1 = 0, aStart = 0, bStart = 0, p2 = 0, end = 0;
        float amp = 0.0f;
        std::vector<float> stereo;   // váltott bal / jobb minták (a fájl tartalma)
    };

    /**
     * K2: az útvonal-próba jele (48 kHz-es fájl):
     *   [bemelegítés][csend][pilot 1][kPilotGapSec csend][blokk L 9 s][blokk L−10 dB 9 s][pilot 2][kPilotTailSec][3 s]
     * A lépcsőjel a kért csatorná(ko)n, a pilot a mért (bal, "right"-nál a jobb) csatornán.
     */
    static PathPlan buildPathTest(float levelDb, const std::string& channel, bool warmup) {
        PathPlan p;
        p.amp = static_cast<float>(std::pow(10.0, std::clamp(levelDb, -60.0f, -6.0f) / 20.0));
        const float amp2 = static_cast<float>(p.amp * std::pow(10.0, -path_test::kLevel2Db / 20.0));
        const std::vector<float> blockA = path_test::stepBlock(p.amp, path_test::kSeed);
        // Ugyanaz a zaj, pontosan −10 dB-lel: a JG így csak az út erősítését méri (a csúcsra normált zaj RMS-e magonként
        // eltér, két különböző mag ezt az eltérést a JG-be vinné)
        const std::vector<float> blockB = path_test::stepBlock(amp2, path_test::kSeed);
        const std::vector<float> pilot = remote_align::pilotSignal(p.amp);
        const size_t warmNoise = warmup ? kWarmupFrames : 0;
        p.p1 = warmup ? kWarmupFrames + kWarmupGapFrames : 0;
        p.aStart = p.p1 + pilot.size() + static_cast<size_t>(remote_align::kPilotGapSec * kRate);
        p.bStart = p.aStart + blockA.size();
        p.p2 = p.bStart + blockB.size();
        p.end = p.p2 + pilot.size() + static_cast<size_t>(remote_align::kPilotTailSec * kRate);
        const size_t total = p.end + static_cast<size_t>(3.0 * kRate);
        p.stereo.assign(total * 2, 0.0f);
        const bool L = wantL(channel), R = wantR(channel);
        if (warmNoise > 0) {
            // A zaj RMS-e kWarmupRelDb-lel a lépcsőjel (L szakasz) RMS-e alatt, a csúcsa legfeljebb amp
            const double lRms = path_test::rms(blockA, path_test::sec(path_test::kPre), path_test::sec(path_test::kPre + path_test::kL1));
            const auto wn = warmupNoise(warmNoise, kWarmupFadeFrames, lRms * std::pow(10.0, kWarmupRelDb / 20.0), p.amp);
            for (size_t i = 0; i < warmNoise; ++i) {
                if (L) p.stereo[i * 2] = wn[i];
                if (R) p.stereo[i * 2 + 1] = wn[i];
            }
        }
        const size_t pc = channel == "right" ? 1 : 0;
        for (size_t i = 0; i < pilot.size(); ++i) {
            p.stereo[(p.p1 + i) * 2 + pc] = pilot[i];
            p.stereo[(p.p2 + i) * 2 + pc] = pilot[i];
        }
        for (size_t i = 0; i < blockA.size(); ++i) {
            if (L) { p.stereo[(p.aStart + i) * 2] = blockA[i]; p.stereo[(p.bStart + i) * 2] = blockB[i]; }
            if (R) { p.stereo[(p.aStart + i) * 2 + 1] = blockA[i]; p.stereo[(p.bStart + i) * 2 + 1] = blockB[i]; }
        }
        return p;
    }

    /** K2: az útvonal-próba kiértékelése (a v.checks üres, ha a pilot sem található). */
    struct PathOutcome {
        path_test::Verdict v;
        double driftPpm = NAN;
        bool aligned = false;
        std::string alignError;
        remote_align::ZeroStats zerosA, zerosB;   // K24: a két előcsend a telefon eredeti mintáin (a naplóhoz)
    };

    /**
     * K24: az útvonal-próba a motor naplójához: az ítélet, az ok és minden mért érték. Csak számok és rögzített szavak:
     * a mikrofon neve vagy azonosítója nem kerül bele.
     */
    static std::string pathTestLog(const PathOutcome& o, uint32_t rate) {
        std::string s = "[Mérés] Útvonal-próba: " + o.v.path + (o.v.reason.empty() ? "" : " (" + o.v.reason + ")") +
                        ", telefon " + std::to_string(rate) + " Hz\n[Mérés]   ellenőrzések:";
        char b[96];
        for (const auto& c : o.v.checks) {
            const char* ok = c.ok < 0 ? "nem eldönthető" : (c.ok ? "jó" : "BUKOTT");
            if (std::isfinite(c.value)) std::snprintf(b, sizeof(b), " %s=%.5g %s;", c.id.c_str(), c.value, ok);
            else std::snprintf(b, sizeof(b), " %s=? %s;", c.id.c_str(), ok);
            s += b;
        }
        if (o.v.checks.empty()) s += " nem futottak le";
        if (!o.aligned) return s + "\n[Mérés]   igazítás: " + o.alignError + ", ezért az előcsendek nem mérhetők\n";
        s += "\n[Mérés]   1. előcsend: " + remote_align::zeroStatsText(o.zerosA, rate);
        s += "\n[Mérés]   2. előcsend: " + remote_align::zeroStatsText(o.zerosB, rate);
        return s + "\n";
    }

    /**
     * K2: a telefon felvételének (rate: a telefon rátája) kiértékelése: igazítás a pilotokkal (J8), a két blokk
     * (J1–J4, J6, J7, JG) a 48 kHz-re igazított felvételen, a J5 a telefon eredeti mintáin (a nullák ott pontosak).
     * Ha a pilot nem található: nem eldönthető ("clipping" vagy "pilot_missing"); ha az óraeltérés túl nagy: tiltás
     * ("J8").
     */
    static PathOutcome evaluatePathTest(const PathPlan& p, const std::vector<float>& rec, uint32_t rate, bool unprocessedProp) {
        PathOutcome o;
        float rawPeak = 0.0f;
        for (float v : rec) rawPeak = std::max(rawPeak, std::fabs(v));
        const double peakDb = path_test::db(rawPeak);
        remote_align::AlignResult al = remote_align::alignRecording(rec, rate, p.p1, p.p2, p.amp);
        o.driftPpm = al.driftPpm;
        o.aligned = al.ok;
        o.alignError = al.error;
        if (!al.ok && al.error != "MIC_CLOCK_DRIFT") {
            o.v.path = "inconclusive";
            o.v.reason = peakDb >= path_test::kClipDb ? "clipping" : "pilot_missing";
            return o;
        }
        path_test::BlockEval ea, eb;
        double zA = 1.0, zB = 1.0;
        if (al.ok) {
            const size_t g = path_test::sec(path_test::kGuardSec), pre = path_test::sec(path_test::kPre);
            zA = remote_align::digitalSilenceRatio(rec, al.phoneIndexOf(p.aStart + g, p.p1), al.phoneIndexOf(p.aStart + pre - g, p.p1), rate);
            zB = remote_align::digitalSilenceRatio(rec, al.phoneIndexOf(p.bStart + g, p.p1), al.phoneIndexOf(p.bStart + pre - g, p.p1), rate);
            o.zerosA = remote_align::zeroStats(rec, al.phoneIndexOf(p.aStart + g, p.p1), al.phoneIndexOf(p.aStart + pre - g, p.p1));
            o.zerosB = remote_align::zeroStats(rec, al.phoneIndexOf(p.bStart + g, p.p1), al.phoneIndexOf(p.bStart + pre - g, p.p1));
            ea = path_test::evalBlock(al.rec48, p.aStart);
            eb = path_test::evalBlock(al.rec48, p.bStart);
        }
        o.v = path_test::judge(ea, eb, zA, zB, al.driftPpm, peakDb, unprocessedProp);
        if (!al.ok) {   // J8: túl nagy óraeltérés → tiltás (a felvétel nem igazítható)
            o.v.path = "blocked";
            o.v.reason = "J8";
        }
        return o;
    }

    /** 2.1 mélynyomó-illesztés L2 (A út): egy felvétel környezete (kimenet, mintavétel, mikrofon). */
    struct SubAlignEnv {
        std::string outputName;
        std::string micId;
        double sampleRate = 48000.0;
        bool sameAs(const SubAlignEnv& o) const {
            return outputName == o.outputName && micId == o.micId &&
                   std::fabs(sampleRate - o.sampleRate) < 1.0;
        }
    };

    /** 2.1 mélynyomó-illesztés L2 (A út): egy megtartott felvétel abszolút dB görbéje (normalizálás előtti skálán). */
    struct SubAlignRecording {
        bool valid = false;
        std::vector<double> freq;
        std::vector<double> magDb;
        std::vector<double> leftMagDb;
        std::vector<double> rightMagDb;
        double snrDb = 0.0;
        double peakDb = -100.0;
        SubAlignEnv env;
    };

    /** 2.1 mélynyomó-illesztés L2 (A út): szálbiztos pillanatkép az elemző munkaszál számára. */
    struct SubAlignSnapshot {
        SubAlignRecording mains;
        SubAlignRecording sub;
        SubAlignRecording together0;
        SubAlignRecording together180;
        SubAlignEnv currentEnv;
    };

    /** 2.1 mélynyomó-illesztés L2: az aktuális környezet lekérdezése (a hívó szálán). */
    SubAlignEnv currentSubAlignEnv(const std::string& device) const {
        SubAlignEnv e;
        e.outputName = d_.outputName ? d_.outputName() : std::string();
        const double sr = d_.sampleRate ? d_.sampleRate() : 48000.0;
        e.sampleRate = (std::isfinite(sr) && sr >= 8000.0) ? sr : 48000.0;
        e.micId = (device.empty() || device == "default") ? std::string("default") : device;
        return e;
    }

    /** 2.1 mélynyomó-illesztés L2: a megtartott 2.1 felvételek kimásolása az elemző munkaszálnak. */
    SubAlignSnapshot subAlignSnapshot(const std::string& device = std::string()) const {
        SubAlignSnapshot snap;
        snap.currentEnv = currentSubAlignEnv(device);
        std::lock_guard<std::mutex> lk(pointsMu_);
        snap.mains = subAlignMains_;
        snap.sub = subAlignSub_;
        snap.together0 = subAlignTogether0_;
        snap.together180 = subAlignTogether180_;
        return snap;
    }

    /**
     * Mérés indítása a háttérben; false: már fut egy mérés (error = "BUSY"). append=true: hozzáfűzi a pontokhoz.
     * verify=true (U1): ellenőrző mérés a korrekcióval (bypassChain(Verify)); a pont az ellenőrző pontok közé kerül
     * (append=false: azok törlődnek előtte). Korrekció nélküli pont nélkül nem indul (error = "NO_POINTS").
     * cfg.subRole nem üres (2.1 L2 A út): "mains" | "sub" | "together_0" | "together_180" külön munkamenet-állapotba.
     */
    bool startMeasurement(const MeasureConfig& cfg, const std::string& device, std::string& error, bool append = false,
                          bool verify = false, const std::string& subRole = {}) {
        if (!subRole.empty()) {
            const std::string& role = subRole;
            const bool isMains = role == "mains";
            const bool isSub = role == "sub";
            const bool isTog = role == "together_0" || role == "together_180";
            if ((!isMains && !isSub && !isTog) || verify) {
                error = "BAD_PARAMS";
                return false;
            }
            if (isMains && cfg.channel != "both") {
                error = "BAD_PARAMS";
                return false;
            }
            if ((isSub || isTog) && cfg.channel != "sum") {
                error = "BAD_PARAMS";
                return false;
            }
            const SubAlignEnv env = currentSubAlignEnv(device);
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                if (!subAlignLevelChecked_) {
                    error = "LEVEL_CHECK_REQUIRED";
                    return false;
                }
                if (isSub && !subAlignMains_.valid) {
                    error = "NO_POINTS";
                    return false;
                }
                if (isSub && !env.sameAs(subAlignMains_.env)) {
                    error = "ENV_CHANGED";
                    return false;
                }
                if (isTog) {
                    if (subAlignMains_.valid && !env.sameAs(subAlignMains_.env)) {
                        error = "ENV_CHANGED";
                        return false;
                    }
                    const SubAlignRecording& other = (role == "together_0") ? subAlignTogether180_ : subAlignTogether0_;
                    if (other.valid && !env.sameAs(other.env)) {
                        error = "ENV_CHANGED";
                        return false;
                    }
                }
                // Más kimenet vagy mikrofon más hangerő: a szintpróba csak arra érvényes, amivel készült
                if (!env.sameAs(subAlignLevelEnv_)) {
                    error = "LEVEL_CHECK_REQUIRED";
                    return false;
                }
            }
            if (!begin(error)) return false;
            MeasureConfig scfg = cfg;
            scfg.levelDb = std::clamp(scfg.levelDb, -60.0f, -6.0f);
            if (isMains) scfg.keepIr = true;
            if (isSub) {
                scfg.startFreq = 10.0f;
                scfg.endFreq = 300.0f;
            }
            worker_ = std::thread([this, scfg, device, env, subRole] {
                runSubAlignMeasurement(scfg, device, env, subRole);
                finish();
            });
            return true;
        }
        // Basszus-összhang L4: az összeg-mérés ("sum") csak ellenőrző mérésként indul (a nyers pontok nem változnak)
        if (cfg.channel == "sum" && !verify) {
            error = "BAD_PARAMS";
            return false;
        }
        if (!begin(error)) return false;
        if (verify && pointCount() == 0) {
            finish();
            error = "NO_POINTS";
            return false;
        }
        const std::string output = persist_ && d_.outputName ? d_.outputName() : std::string();
        worker_ = std::thread([this, cfg, device, append, verify, output] {
            runMeasurement(cfg, device, append, verify, output);
            finish();
        });
        return true;
    }

    /** N8: a visszatöltött mérés beállítása (a kalibrációval), ha volt mentett mérés. Az induláskor, egyszer kérdezi a híd. */
    bool restoredConfig(MeasureConfig& out) const {
        if (hasRestoredCfg_) out = restoredCfg_;
        return hasRestoredCfg_;
    }

    /** N8: ",\"save_state\":\"…\"" vagy üres. noPoints: a pont nélküli hibához (NO_POINTS), ahol a "saved" nem mond semmit. */
    std::string saveStateJson(bool noPoints = false) const {
        const SaveState s = persist_ ? persist_->state() : SaveState::None;
        return s == SaveState::None || (noPoints && s == SaveState::Saved) ? std::string() : std::string(",\"save_state\":\"") + saveStateName(s) + "\"";
    }

    bool persists() const { return persist_ != nullptr; }

    /** Megvárja a függő betöltést és mentést (teszt, időmérés). */
    bool waitSaved(int ms) const { return !persist_ || persist_->waitIdle(ms); }

    /** A tárolt mérési pontok teljesítményátlagának, célgörbéjének és EQ-sávjainak újraszámítása. */
    bool recompute(const MeasureConfig& cfg, std::string& error) {
        if (busy()) { error = "BUSY"; return false; }
        if (!recomputeAndPost(cfg, true, nullptr)) { error = "NO_POINTS"; return false; }
        if (persist_) persist_->submitConfig(cfg);
        return true;
    }

    /** Egy rossz mérési pont törlése ID alapján; ha marad pont, újraszámol és küldi az új eredményt. */
    bool deletePoint(int pointId, const MeasureConfig& cfg, std::string& error) {
        if (busy()) { error = "BUSY"; return false; }
        bool found = false;
        bool emptyAfter = false;
        std::string arcId;
        MeasState updatedForArchive;
        {
            std::lock_guard<std::mutex> rl(resultMu_);   // egy épp készülő (N8: megismételt) eredmény előbb menjen ki
            std::lock_guard<std::mutex> lk(pointsMu_);
            auto byId = [pointId](const StoredPoint& p) { return p.id == pointId; };
            auto it = std::remove_if(points_.begin(), points_.end(), byId);
            if (it != points_.end()) {
                points_.erase(it, points_.end());
                found = true;
            } else {
                // U1: az azonosítók a két listában közös számlálóból jönnek, így egy ellenőrző pont is törölhető
                auto vit = std::remove_if(verifyPoints_.begin(), verifyPoints_.end(), byId);
                if (vit != verifyPoints_.end()) {
                    verifyPoints_.erase(vit, verifyPoints_.end());
                    found = true;
                }
            }
            emptyAfter = points_.empty();
            // Korrekció nélküli pont nélkül az ellenőrző pontoknak nincs viszonyítási alapja (cél, előtte-RMS)
            if (emptyAfter) {
                verifyPoints_.clear();
                verifyHistory_.clear();   // U2: a körök is
                currentArchiveId_.clear();
            } else if (found && !currentArchiveId_.empty() && persist_ && archive_) {
                arcId = currentArchiveId_;
                updatedForArchive = snapshotStateLocked(cfg);
            }
        }
        if (!found) { error = "NOT_FOUND"; return false; }
        if (persist_) persist_->announce();
        if (emptyAfter) post("{\"type\":\"measurement_points_updated\",\"point_count\":0,\"points\":[]}");
        else recomputeAndPost(cfg, true, nullptr);
        if (!arcId.empty()) scheduleArchiveUpdate(arcId, std::move(updatedForArchive));
        savePoints(cfg);
        return true;
    }

    /**
     * Összes tárolt mérési pont törlése (új munkamenet indításához).
     * forget=false: ha van pont és be van kapcsolva a tár, a régi állapot előbb a tárba kerül (auto: true).
     * forget=true: végleges törlés, nem kerül a tárba.
     */
    void clearPoints(bool forget = false) {
        MeasState prevForArchive;
        bool needAutoSave = false;
        {
            std::lock_guard<std::mutex> rl(resultMu_);
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (!forget && !points_.empty() && persist_ && archive_) {
                prevForArchive = snapshotStateLocked(lastSavedCfg_);
                needAutoSave = true;
            }
            points_.clear();
            verifyPoints_.clear();
            verifyHistory_.clear();
            lastAux_ = MeasAux{};
            currentArchiveId_.clear();
            subAlignMains_ = {};
            subAlignSub_ = {};
            subAlignTogether0_ = {};
            subAlignTogether180_ = {};
        }
        if (needAutoSave) scheduleArchiveAutoSave(std::move(prevForArchive));
        savePoints(MeasureConfig{});
    }

    // ---------------------------------------------------------------- Mérések tára (M1)

    std::string currentArchiveId() const {
        std::lock_guard<std::mutex> lk(pointsMu_);
        return currentArchiveId_;
    }

    /** A tár listája (csak a kérő kliensnek, a mentőszálon). */
    void archiveList(std::function<void(const std::string&)> reply) {
        if (!persist_ || !archive_) {
            if (reply) reply(MeasurementArchive::errorJson("list", "", ArchiveError::Failed));
            return;
        }
        persist_->enqueue([this, reply = std::move(reply)](MeasurementStore&) {
            const std::string cur = currentArchiveId();
            const std::string json = archive_->listJson(cur);
            persist_->withCallbackLock([&] { if (reply) reply(json); });
        }, false);
    }

    /** A mostani állapot elmentése a tárba (`auto: false`), siker esetén friss lista minden kliensnek. */
    void archiveSave(const std::string& name, const MeasureConfig& cfg, std::function<void(const std::string&)> reply) {
        if (!persist_ || !archive_) {
            if (reply) reply(MeasurementArchive::errorJson("save", "", ArchiveError::Failed));
            return;
        }
        if (busy()) {
            if (reply) reply(MeasurementArchive::errorJson("save", "", ArchiveError::Busy));
            return;
        }
        if (!archive_detail::isValidArchiveName(name)) {
            if (reply) reply(MeasurementArchive::errorJson("save", "", ArchiveError::BadParams));
            return;
        }
        MeasState snap;
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (points_.empty()) {
                if (reply) reply(MeasurementArchive::errorJson("save", "", ArchiveError::NoPoints));
                return;
            }
            snap = snapshotStateLocked(cfg);
        }
        persist_->enqueue([this, name, snap = std::move(snap), reply = std::move(reply)](MeasurementStore& store) {
            const auto r = archive_->save(snap, name, false, &store);
            if (r.error != ArchiveError::None) {
                const std::string errJson = MeasurementArchive::errorJson("save", "", r.error);
                persist_->withCallbackLock([&] { if (reply) reply(errJson); });
                return;
            }
            persist_->withCallbackLock([&] {
                {
                    std::lock_guard<std::mutex> lk(pointsMu_);
                    if (!points_.empty()) currentArchiveId_ = r.id;
                }
                post(archive_->listJson(currentArchiveId()));
            });
        });
    }

    /**
     * Bejegyzés megnyitása a tárból: előtte a mostani állapot a tárba kerül (ha van pont és még nincs ott),
     * utána a megnyitott mérés az aktív helyére kerül, és kimegy a `measurement_result` (`archive_id` mezővel)
     * és a friss lista minden kliensnek.
     */
    void archiveOpen(const std::string& id, std::function<void(const std::string&)> reply,
                     std::function<void(const MeasureConfig&)> onConfigOpened = nullptr) {
        if (!persist_ || !archive_) {
            if (reply) reply(MeasurementArchive::errorJson("open", id, ArchiveError::Failed));
            return;
        }
        if (!archive_detail::isValidArchiveId(id)) {
            if (reply) reply(MeasurementArchive::errorJson("open", id, ArchiveError::BadParams));
            return;
        }
        if (busy()) {
            if (reply) reply(MeasurementArchive::errorJson("open", id, ArchiveError::Busy));
            return;
        }
        persist_->enqueue([this, id, reply = std::move(reply), onCfg = std::move(onConfigOpened)](MeasurementStore& store) {
            if (busy()) {
                const std::string ej = MeasurementArchive::errorJson("open", id, ArchiveError::Busy);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }
            // Először ellenőrizzük a célbejegyzést, hogy hibás cél miatt ne mentsük feleslegesen az aktuálisat
            const ArchiveEntry* target = archive_->find(id);
            if (!target) {
                const std::string ej = MeasurementArchive::errorJson("open", id, ArchiveError::NotFound);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }
            if (target->newerVersion) {
                const std::string ej = MeasurementArchive::errorJson("open", id, ArchiveError::NewerVersion);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }
            if (target->broken) {
                const std::string ej = MeasurementArchive::errorJson("open", id, ArchiveError::Broken);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }

            // Előtte a mostani állapot a tárba kerül, ha van pont és még nincs ott
            MeasState prev;
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                if (!points_.empty()) prev = snapshotStateLocked(lastSavedCfg_);
            }
            if (!prev.points.empty()) {
                const auto sr = archive_->save(prev, "", true, &store);
                if (sr.error != ArchiveError::None) {
                    const std::string ej = MeasurementArchive::errorJson("open", id, sr.error);
                    persist_->withCallbackLock([&] { if (reply) reply(ej); });
                    return;
                }
            }

            MeasState opened;
            ArchiveError err = ArchiveError::None;
            if (!archive_->open(id, opened, err)) {
                const std::string ej = MeasurementArchive::errorJson("open", id, err);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }

            persist_->withCallbackLock([&] {
                if (busy()) {
                    if (reply) reply(MeasurementArchive::errorJson("open", id, ArchiveError::Busy));
                    return;
                }
                MeasureConfig cfg;
                if (opened.hasCfg) cfg = opened.cfg;
                else if (!opened.points.empty()) cfg.channel = opened.points.front().channel;
                {
                    std::lock_guard<std::mutex> rl(resultMu_);
                    std::lock_guard<std::mutex> lk(pointsMu_);
                    points_ = std::move(opened.points);
                    verifyPoints_ = std::move(opened.verifyPoints);
                    verifyHistory_ = std::move(opened.history);
                    lastAux_ = opened.aux;
                    nextPointId_ = opened.nextPointId;
                    currentArchiveId_ = id;
                    lastResultCfg_ = cfg;
                    lastSavedCfg_ = cfg;
                    hasLastSavedCfg_ = true;
                    if (!cfg.channel.empty() && cfg.channel != "sum") savedChannel_ = cfg.channel;
                    subAlignMains_ = {};
                    subAlignSub_ = {};
                    subAlignTogether0_ = {};
                    subAlignTogether180_ = {};
                }
                if (onCfg) onCfg(cfg);
                persist_->announce();
                recomputeAndPost(cfg, true, nullptr);
                savePoints(cfg);
                post(archive_->listJson(id));
            });
        });
    }

    /** Bejegyzés átnevezése a mentőszálon; siker esetén friss lista minden kliensnek. */
    void archiveRename(const std::string& id, const std::string& name, std::function<void(const std::string&)> reply) {
        if (!persist_ || !archive_) {
            if (reply) reply(MeasurementArchive::errorJson("rename", id, ArchiveError::Failed));
            return;
        }
        if (!archive_detail::isValidArchiveId(id) || !archive_detail::isValidArchiveName(name)) {
            if (reply) reply(MeasurementArchive::errorJson("rename", id, ArchiveError::BadParams));
            return;
        }
        persist_->enqueue([this, id, name, reply = std::move(reply)](MeasurementStore&) {
            ArchiveError err = ArchiveError::None;
            if (!archive_->rename(id, name, err)) {
                const std::string ej = MeasurementArchive::errorJson("rename", id, err);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }
            const std::string lj = archive_->listJson(currentArchiveId());
            persist_->withCallbackLock([&] { post(lj); });
        });
    }

    /** Bejegyzés végleges törlése a tárból; siker esetén friss lista minden kliensnek. */
    void archiveDelete(const std::string& id, std::function<void(const std::string&)> reply) {
        if (!persist_ || !archive_) {
            if (reply) reply(MeasurementArchive::errorJson("delete", id, ArchiveError::Failed));
            return;
        }
        if (!archive_detail::isValidArchiveId(id)) {
            if (reply) reply(MeasurementArchive::errorJson("delete", id, ArchiveError::BadParams));
            return;
        }
        persist_->enqueue([this, id, reply = std::move(reply)](MeasurementStore&) {
            ArchiveError err = ArchiveError::None;
            if (!archive_->remove(id, err)) {
                const std::string ej = MeasurementArchive::errorJson("delete", id, err);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }
            persist_->withCallbackLock([&] {
                std::string cur;
                {
                    std::lock_guard<std::mutex> lk(pointsMu_);
                    if (currentArchiveId_ == id) currentArchiveId_.clear();
                    cur = currentArchiveId_;
                }
                post(archive_->listJson(cur));
            });
        });
    }

    /** Összevető görbe (és T20 lecsengés, ha van IR) megnyitás nélkül, csak a kérő kliensnek. */
    void archiveCurve(const std::string& id, const std::string& req, std::function<void(const std::string&)> reply) {
        if (!persist_ || !archive_) {
            if (reply) reply(MeasurementArchive::errorJson("curve", id, ArchiveError::Failed));
            return;
        }
        if (!archive_detail::isValidArchiveId(id)) {
            if (reply) reply(MeasurementArchive::errorJson("curve", id, ArchiveError::BadParams));
            return;
        }
        persist_->enqueue([this, id, req, reply = std::move(reply)](MeasurementStore&) {
            std::string json;
            ArchiveError err = ArchiveError::None;
            if (!archive_->curveJson(id, req, json, err)) {
                const std::string ej = MeasurementArchive::errorJson("curve", id, err);
                persist_->withCallbackLock([&] { if (reply) reply(ej); });
                return;
            }
            persist_->withCallbackLock([&] { if (reply) reply(json); });
        }, false);
    }

    /** S1: a "room_preserve" cél alapgörbéje a mostani korrekció nélküli pontokból; pont nélkül üres. */
    std::vector<FreqPoint> preserveReference() const {
        std::vector<StoredPoint> pts;
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            for (const auto& p : points_) pts.push_back(withoutIrs(p));
        }
        return preserveReference(pts);
    }

    /** A korrekció nélküli pontok száma (az ellenőrző pontok nélkül). */
    size_t pointCount() const {
        std::lock_guard<std::mutex> lk(pointsMu_);
        return points_.size();
    }

    /** Az ellenőrző (verify) pontok száma (U1). */
    size_t verifyPointCount() const {
        std::lock_guard<std::mutex> lk(pointsMu_);
        return verifyPoints_.size();
    }

    // U1: a maradék hiba (verify_residual_rms_db) sávja és simítása; rögzített, a felület simításától független
    static constexpr double kResidualLowHz = 30.0;
    static constexpr double kResidualHighHz = 500.0;
    static constexpr int kResidualSmoothing = 6;          // 1/6 oktáv
    static_assert(kResidualLowHz == kRefineBandLowHz && kResidualHighHz == kRefineBandHighHz,
                  "a finomítás (U2) a maradék RMS sávjában dolgozik");
    // verify_low_snr: negatív előerősítés mellett ennyivel (dB) romlott a jel-zaj viszony a korrekció nélkülihez képest
    static constexpr double kVerifySnrDropWarnDb = 3.0;
    static constexpr double kVerifyPreampWarnDb = -0.5;   // ennél negatívabb előerősítés számít

    /**
     * A maradék hiba RMS-e (dB): a görbe kResidualSmoothing-os simítás és 300 Hz – 3 kHz 0 dB-re igazítás után,
     * a célgörbe pontjain (log-frekvencián egyenletes rács) kResidualLowHz..kResidualHighHz között. A görbe a cél
     * rácsára log-frekvenciás lineáris interpolációval kerül. NaN: nincs pont a sávban.
     */
    static double residualRmsDb(const std::vector<FreqPoint>& raw, const std::vector<FreqPoint>& target) {
        if (raw.empty() || target.empty()) return NAN;
        std::vector<FreqPoint> s = smoothSpectrum(raw, kResidualSmoothing);
        const float ref = midbandMeanDb(s);
        double ss = 0.0;
        int n = 0;
        for (const auto& t : target) {
            if (t.freq < kResidualLowHz || t.freq > kResidualHighHz) continue;
            const double d = static_cast<double>(interpDb(s, t.freq)) - ref - t.magDb;
            ss += d * d;
            ++n;
        }
        return n > 0 ? std::sqrt(ss / n) : NAN;
    }

    /**
     * U2: a maradék hibához használt görbe a cél teljes rácsán: kResidualSmoothing-os simítás, 300 Hz – 3 kHz 0 dB-re
     * igazítás (mint a residualRmsDb-ben). A cél − görbe különbség a finomítás bemenete. Üres: nincs görbe vagy cél.
     */
    static std::vector<FreqPoint> residualGridCurve(const std::vector<FreqPoint>& raw, const std::vector<FreqPoint>& target) {
        if (raw.empty() || target.empty()) return {};
        const std::vector<FreqPoint> s = smoothSpectrum(raw, kResidualSmoothing);
        const float ref = midbandMeanDb(s);
        std::vector<FreqPoint> out = target;
        for (auto& p : out) {
            p.magDb = interpDb(s, p.freq) - ref;
            p.phaseDeg = 0.0f;
        }
        return out;
    }

    /**
     * U2: a pontok közti szórás. Pontonként a residualGridCurve görbe, frekvenciánként a pontok szórása (n − 1-es
     * nevezővel), ennek RMS-e kResidualLowHz..kResidualHighHz között a cél rácsán. NaN: 2-nél kevesebb pont.
     */
    static double pointSpreadRmsDb(const std::vector<std::vector<FreqPoint>>& raws, const std::vector<FreqPoint>& target) {
        if (raws.size() < 2 || target.empty()) return NAN;
        std::vector<std::vector<FreqPoint>> cs;
        for (const auto& r : raws) {
            if (r.empty()) return NAN;
            cs.push_back(residualGridCurve(r, target));
        }
        double ss = 0.0;
        int n = 0;
        for (size_t i = 0; i < target.size(); ++i) {
            if (target[i].freq < kResidualLowHz || target[i].freq > kResidualHighHz) continue;
            double m = 0.0;
            for (const auto& c : cs) m += c[i].magDb;
            m /= static_cast<double>(cs.size());
            double v = 0.0;
            for (const auto& c : cs) v += (c[i].magDb - m) * (c[i].magDb - m);
            ss += v / static_cast<double>(cs.size() - 1);
            ++n;
        }
        return n > 0 ? std::sqrt(ss / n) : NAN;
    }

    /** A görbe értéke f-nél (log-frekvenciás lineáris interpoláció; a széleken az utolsó érték). */
    static float interpDb(const std::vector<FreqPoint>& c, float f) {
        if (c.empty()) return 0.0f;
        if (f <= c.front().freq) return c.front().magDb;
        if (f >= c.back().freq) return c.back().magDb;
        const auto it = std::lower_bound(c.begin(), c.end(), f, [](const FreqPoint& p, float v) { return p.freq < v; });
        if (it->freq == f) return it->magDb;
        const auto lo = it - 1;
        const double t = (std::log(f) - std::log(lo->freq)) / (std::log(it->freq) - std::log(lo->freq));
        return static_cast<float>(lo->magDb + t * (it->magDb - lo->magDb));
    }

    /** Nyers (nem normált) rózsaszín zaj, Paul Kellet-féle szűrővel, rögzített maggal (determinisztikus). */
    static std::vector<float> pinkNoise(size_t n, uint32_t seed) {
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> u(-1.0f, 1.0f);
        std::vector<float> pink(n);
        float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
        for (size_t i = 0; i < n; ++i) {
            const float w = u(rng);
            b0 = 0.99886f * b0 + w * 0.0555179f; b1 = 0.99332f * b1 + w * 0.0750759f;
            b2 = 0.96900f * b2 + w * 0.1538520f; b3 = 0.86650f * b3 + w * 0.3104856f;
            b4 = 0.55000f * b4 + w * 0.5329522f; b5 = -0.7616f * b5 - w * 0.0168980f;
            pink[i] = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f;
            b6 = w * 0.115926f;
        }
        return pink;
    }

    /**
     * Bemelegítő zaj (K1): n minta rózsaszín zaj, az első és az utolsó fade mintán Hann-felfutással és -lecsengéssel
     * (az első és az utolsó minta 0). A felfutás és a lecsengés közti rész RMS-e targetRms; ha így a csúcs a
     * peakCap fölé menne, a zaj halkabb lesz (a csúcs = peakCap). A mérési szálon készül, nem a valós idejű szálon.
     */
    static std::vector<float> warmupNoise(size_t n, size_t fade, double targetRms, double peakCap) {
        std::vector<float> v = pinkNoise(n, kWarmupSeed);
        if (n == 0) return v;
        fade = std::min(fade, n / 2);
        double mean = 0.0;
        for (float x : v) mean += x;
        mean /= static_cast<double>(n);
        // az RMS a felfutás és a lecsengés közti részen (ha az üres, az egészen)
        const bool mid = n > 2 * fade;
        const size_t a = mid ? fade : 0, b = mid ? n - fade : n;
        double ss = 0.0, pk = 0.0;
        for (size_t i = a; i < b; ++i) ss += (v[i] - mean) * (v[i] - mean);
        const double rms = std::sqrt(ss / static_cast<double>(b - a));
        for (float x : v) pk = std::max(pk, std::fabs(x - mean));
        double g = rms > 0.0 ? targetRms / rms : 0.0;
        if (pk * g > peakCap) g = pk > 0.0 ? peakCap / pk : 0.0;
        for (size_t i = 0; i < n; ++i) {
            double w = 1.0;
            if (fade > 0 && i < fade) w = 0.5 * (1.0 - std::cos(M_PI * static_cast<double>(i) / static_cast<double>(fade)));
            else if (fade > 0 && i >= n - fade)
                w = 0.5 * (1.0 - std::cos(M_PI * static_cast<double>(n - 1 - i) / static_cast<double>(fade)));
            v[i] = static_cast<float>((v[i] - mean) * g * w);
        }
        return v;
    }

    /**
     * Legfeljebb maxPts pont IR-je marad: a legrégebbi(ek)é törlődik, a pont maga (és vele az átlag, a görbe és a
     * sávok) marad. @return a legutolsó olyan pont azonosítója, amelyiknek az IR-je most törlődött (0: egyik sem).
     */
    template <class P>
    static int dropOldestIrs(std::vector<P>& pts, size_t maxPts) {
        int dropped = 0;
        size_t withIr = 0;
        for (const auto& p : pts) withIr += p.irs.empty() ? 0 : 1;
        for (auto& p : pts) {
            if (withIr <= maxPts) break;
            if (p.irs.empty()) continue;
            p.irs.clear();
            p.irs.shrink_to_fit();
            dropped = p.id;
            --withIr;
        }
        return dropped;
    }

    /**
     * Egy pont megtartott IR-je ("left" / "right" / "mono"); false: nincs ilyen pont, vagy az IR-je nincs meg.
     * F0a: az ellenőrző pontoké is (az azonosító a két listában közös számlálóból jön, így egyértelmű).
     * noise: ha kell, a pont csendjének elemzése is (ok = false, ha nincs), ugyanazon zár alatt.
     */
    bool getIr(int pointId, const std::string& channel, StoredIr& out, NoiseProfile* noise = nullptr) const {
        std::lock_guard<std::mutex> lk(pointsMu_);
        for (const auto* list : { &points_, &verifyPoints_ }) {
            for (const auto& p : *list) {
                if (p.id != pointId) continue;
                for (const auto& s : p.irs) {
                    if (s.channel != channel || s.ir.empty()) continue;
                    out = s;
                    if (noise) *noise = p.noise;
                    return true;
                }
                return false;
            }
        }
        return false;
    }

    /** B1: egy korrekció nélküli pont megtartott IR-je és azonosítója (többpontos elemzéshez). */
    struct PointIrItem {
        int pointId = 0;
        StoredIr ir;
    };

    /**
     * B1: egy csatorna korrekció nélküli pontjainak megtartott IR-jei egyetlen zár alatt.
     * Ha filterIds nem üres, csak az abban szereplő azonosítójú pontok kerülnek bele.
     */
    std::vector<PointIrItem> getPointIrs(const std::string& channel, const std::vector<int>& filterIds = {}) const {
        std::vector<PointIrItem> out;
        std::lock_guard<std::mutex> lk(pointsMu_);
        for (const auto& p : points_) {
            if (!filterIds.empty() && std::find(filterIds.begin(), filterIds.end(), p.id) == filterIds.end())
                continue;
            for (const auto& s : p.irs) {
                if (s.channel == channel && !s.ir.empty()) {
                    out.push_back({ p.id, s });
                    break;
                }
            }
        }
        return out;
    }

    /** Basszus-összhang (L0): egy korrekció nélküli pont bal–jobb párosa közös időalapon (bass_pair.hpp). */
    struct BassPairItem {
        int pointId = 0;
        BassPair pair;   // ok = false: error = "NOT_BOTH" (nem „both” mérés) | "NO_IR" (nincs meg mindkét IR) | …
    };

    /**
     * A korrekció nélküli pontok bal–jobb párosa (ha filterIds nem üres, csak azoké). A párost csak a „both” mérés
     * adhatja: a két csatorna egy felvételben szólt, így az érkezési különbségük (LrCompare) ismert. Külön mért bal és
     * jobb pont között ez nem ismert, ezért az ilyen pont "NOT_BOTH" hibát kap. Az IR-ek a zár alatt másolódnak, a
     * számítás a zár után fut.
     */
    std::vector<BassPairItem> bassPairs(const std::vector<int>& filterIds, const std::vector<FreqPoint>& micCal) const {
        return computeBassPairs(bassPairInputs(filterIds), micCal);
    }

    /** A bal–jobb páros nyers bemenete egy pontra (a zár alatt kimásolva; a számítás bárhol futhat, a mérőhöz nem nyúl). */
    struct BassPairRaw {
        int id = 0;
        bool both = false;
        double delayMs = 0.0;
        StoredIr l, r;
        bool hasL = false, hasR = false;
    };

    /** L2: a korrekció nélküli pontok nyers IR-párosa (csak másolás, a zár alatt); a számítást a computeBassPairs végzi. */
    std::vector<BassPairRaw> bassPairInputs(const std::vector<int>& filterIds) const {
        using Raw = BassPairRaw;
        std::vector<Raw> raws;
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (anyPhonePoint(points_)) return raws;   // K30: telefonos ponttal nincs basszus-javaslat (NO_POINTS)
            for (const auto& p : points_) {
                if (!filterIds.empty() && std::find(filterIds.begin(), filterIds.end(), p.id) == filterIds.end())
                    continue;
                Raw w;
                w.id = p.id;
                w.both = p.lr.valid;
                w.delayMs = p.lr.delayMs;
                for (const auto& s : p.irs) {
                    if (s.ir.empty()) continue;
                    if (s.channel == "left" && !w.hasL) { w.l = s; w.hasL = true; }
                    else if (s.channel == "right" && !w.hasR) { w.r = s; w.hasR = true; }
                }
                raws.push_back(std::move(w));
            }
        }
        return raws;
    }

    /** Részletes korrekció (detailed_json.hpp): a számítás bemenete, a mérőtől független másolat. */
    struct DetailedInput {
        std::vector<StoredPoint> pts;     // a „both” pontok, megtartott IR-rel
        bool phoneMic = false;            // telefonos mérés: nincs korrekció, a pts IR nélküli (K30)
        std::vector<GuardBand> guard;     // a pontok ki nem vont brummja: ugyanaz, amit a javaslat is kerül
        std::vector<FreqPoint> target;    // a javaslat célgörbéje
        MeasureConfig cfg;
    };

    /**
     * A Részletes korrekció bemenete a korrekció nélküli pontokból (ids üres: mind). Az IR-ek a zár alatt másolódnak.
     * Hiba: false, és err = "NO_POINTS" | "BAD_POINT" (egy kért pont nincs meg, vagy nem „both”, vagy nincs meg mindkét
     * IR-je; badPoint az azonosítója) | "IR_NOT_FOUND" (egyetlen pont sem használható). Kérés nélkül a nem használható
     * pontok kimaradnak.
     */
    bool detailedInput(const std::vector<int>& ids, const MeasureConfig& cfg, DetailedInput& out, std::string& err, int& badPoint) const {
        std::vector<StoredPoint> all;
        out = {};
        out.cfg = cfg;
        badPoint = 0;
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (points_.empty()) { err = "NO_POINTS"; return false; }
            out.phoneMic = anyPhonePoint(points_);
            for (int id : ids) {
                if (std::none_of(points_.begin(), points_.end(), [id](const StoredPoint& p) { return p.id == id; })) {
                    err = "BAD_POINT";
                    badPoint = id;
                    return false;
                }
            }
            for (const auto& p : points_) {
                all.push_back(withoutIrs(p));
                const bool asked = std::find(ids.begin(), ids.end(), p.id) != ids.end();
                if (!ids.empty() && !asked) continue;
                if (out.phoneMic) { out.pts.push_back(all.back()); continue; }
                const auto has = [&p](const char* ch) {
                    return std::any_of(p.irs.begin(), p.irs.end(), [ch](const StoredIr& s) { return s.channel == ch && !s.ir.empty(); });
                };
                if (has("left") && has("right") && !p.rawLeft.empty() && !p.rawRight.empty()) out.pts.push_back(p);
                else if (asked) { err = "BAD_POINT"; badPoint = p.id; return false; }
            }
        }
        if (out.pts.empty()) { err = "IR_NOT_FOUND"; return false; }
        if (out.phoneMic) return true;
        // A cél és a védett sávok, ahogy a javaslat készül (recomputeAndPost); a cél mindig az összes pontból
        out.guard = humGuard({ &out.pts }, cfg.smoothingFraction).bands;
        out.target = buildTargetCurve(isPreserveTarget(cfg) ? bridgeGuards(preserveReference(all), humGuard({ &all }, cfg.smoothingFraction).bands)
                                                            : out.pts.front().rawLeft, cfg);
        return true;
    }

    /** A nyers páros bemenetekből a BassPair-ek (állapot nélküli, bármely szálon hívható). */
    static std::vector<BassPairItem> computeBassPairs(const std::vector<BassPairRaw>& raws, const std::vector<FreqPoint>& micCal) {
        std::vector<BassPairItem> out;
        out.reserve(raws.size());
        for (const auto& w : raws) {
            BassPairItem it;
            it.pointId = w.id;
            if (!w.both) it.pair.error = "NOT_BOTH";
            else if (!w.hasL || !w.hasR) it.pair.error = "NO_IR";
            else it.pair = computeBassPair(w.l.ir, w.l.peak, w.r.ir, w.r.peak, w.delayMs, kRate, micCal);
            out.push_back(std::move(it));
        }
        return out;
    }

    /**
     * A pont IR-jéből számolt komplex frekvenciamenet JSON-ja ("measurement_response"), vagy üres, ha nincs IR.
     * Késés: az exportált IR elejétől (10 ms a csúcs előtt, irExportStart) mért csúcshely ms-ban, mint eddig. A
     * menet a teljes tárolt IR-ből számol (a hosszabb elő-részből pontosabb a basszus); a fázis a csúcshoz viszonyított.
     */
    std::string responseJson(int pointId, const std::string& channel, const std::vector<FreqPoint>& micCal) const {
        StoredIr s;
        if (!getIr(pointId, channel, s)) return {};
        const ComplexResponse cr = computeComplexResponse(s.ir, s.peak, kRate, micCal);
        if (!cr.ok) return {};
        const double delaySamples = cr.delaySamples - static_cast<double>(irExportStart(s));
        std::ostringstream o;
        o.setf(std::ios::fixed);
        o << "{\"type\":\"measurement_response\",\"point_id\":" << pointId << ",\"channel\":" << jsonStr(channel);
        o.precision(4);
        o << ",\"sr\":" << kRate << ",\"delay_ms\":" << (delaySamples * 1000.0 / kRate);
        auto arr = [&](const char* key, const std::vector<float>& v, int prec) {
            o.precision(prec);
            o << ",\"" << key << "\":[";
            for (size_t i = 0; i < v.size(); ++i) o << (i ? "," : "") << v[i];
            o << ']';
        };
        arr("f", cr.freq, 3);
        arr("db", cr.magDb, 3);
        arr("ph", cr.phaseDeg, 2);
        arr("ph_unwrap", cr.phaseUnwrappedDeg, 2);
        o << '}';
        return o.str();
    }

    /** Szintellenőrzés: rózsaszín zaj a megadott szinten és csatornán, közben "mic_level" üzenetek. */
    bool startLevelCheck(const std::string& device, float levelDb, const std::string& channel, std::string& error) {
        const SubAlignEnv env = currentSubAlignEnv(device);
        if (!begin(error)) return false;
        worker_ = std::thread([this, device, levelDb, channel, env] { runLevelCheck(device, levelDb, channel, env); finish(); });
        return true;
    }

    /** Leállítás (a munkaszál a lánc visszaállítása után ér véget). */
    void stop() {
        stopReq_ = true;
        // K2: a telefonra várakozás (ready, feltöltés) se tartson tovább; csak futó mérésnél (a munkamenet közben él)
        if (d_.remoteHub && busy()) d_.remoteHub->cancel();
    }

private:
    /** U1: az ellenőrző pontok kiértékelése a resultJson-nak (csak ha van ellenőrző pont). */
    struct VerifyBlock {
        bool fromVerifyMeasurement = false;            // az eredményt ellenőrző mérés váltotta ki ("verify": true)
        std::vector<StoredPoint> pts;                  // id, snr_db, peak_db
        std::vector<FreqPoint> measured;               // a korrekció nélküli eredmény freqs-rácsán, cfg-simítással
        std::vector<FreqPoint> measuredL, measuredR;   // csak ha minden ellenőrző pont "both"
        double residualRms = NAN, beforeResidualRms = NAN;
        double residualRmsL = NAN, residualRmsR = NAN, beforeResidualRmsL = NAN, beforeResidualRmsR = NAN;
        float snrDb = 0.0f, snrDropDb = 0.0f;
        float preampDb = NAN;                          // a legnegatívabb ismert előerősítés (NaN: nem ismert)
        bool lowSnr = false;
        // U2: a finomító kör (csak ha minden ellenőrző pontnál ismert a lánc EQ-ja)
        bool hasRefine = false;
        int round = 0;                                 // a mért kör (1: az egy körös javaslat korrekciója)
        RefineStop stop = RefineStop::None;
        double refineRms = NAN, refinePrevRms = NAN, refineSpread = NAN, refinePredicted = NAN;
        bool refineAttempted = false;                  // a finomítás lefutott (nem állt le előtte)
        bool hasAvgBands = false, hasLrBands = false;
        std::vector<ee_analyzer::EqBandPod> refineBands, refineBandsL, refineBandsR;
        float refinePreampDb = 0.0f;
        std::vector<float> refineSkippedDips;
        std::vector<GuardBand> humOnlyHere;            // csak az ellenőrző mérés brummja miatt védett sávok (a szöveghez)
    };

    SessionDeps d_;
    std::thread worker_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> stopReq_{false};
    mutable std::mutex pointsMu_;
    std::vector<StoredPoint> points_;
    std::vector<StoredPoint> verifyPoints_;   // U1: ellenőrző pontok, külön lista (soha nem kerülnek a points_ közé)
    std::vector<VerifySet> verifyHistory_;    // U2: a korábbi ellenőrző körök (a mostani a verifyPoints_)
    // 2.1 mélynyomó-illesztés L2 (A út): külön munkamenet-állapot (a szobakorrekciós points_ listát nem érinti)
    bool subAlignLevelChecked_ = false;
    SubAlignEnv subAlignLevelEnv_;             // a szintpróba környezete
    SubAlignRecording subAlignMains_;
    SubAlignRecording subAlignSub_;
    SubAlignRecording subAlignTogether0_;
    SubAlignRecording subAlignTogether180_;
    int nextPointId_ = 1;                     // közös számláló: az azonosító a két listában együtt egyedi
    int irDroppedPointId_ = 0;   // a legutóbbi mérésnél IR-jét vesztett pont (0: nem esett ki), a következő eredménybe

    MeasAux lastAux_;                 // pointsMu_ védi
    MicRawInfo lastRawMic_;           // a legutóbbi playAndRecord helyi mikrofonja (csak a munkaszálon)

    // N8: megőrzés
    static constexpr int kSaveWaitMs = 3000;   // leálláskor legfeljebb ennyit vár a függő írásra
    std::unique_ptr<MeasurementPersister> persist_;
    std::unique_ptr<MeasurementArchive> archive_;   // M1: csak a restore()-ból és a mentőszálról használható
    std::string currentArchiveId_;                  // pointsMu_ védi: a megnyitott / elmentett tárbeli azonosító
    MeasureConfig lastSavedCfg_;                    // pointsMu_ védi: a legutóbb mentett beállítás (auto-mentéshez)
    bool hasLastSavedCfg_ = false;                  // pointsMu_ védi
    MeasureConfig restoredCfg_;       // csak a konstruktor írja
    bool hasRestoredCfg_ = false;
    std::mutex resultMu_;             // egyszerre egy eredmény készül (a mentőszál is küldhet); a pointsMu_ előtt zárandó
    MeasureConfig lastResultCfg_;     // resultMu_ védi: a legutóbbi eredmény beállítása, a megismételt eredményhez
    bool resultPosted_ = false;       // pointsMu_ védi: ment már ki eredmény (a később betöltött IR-ekhez újat kell küldeni)
    std::string savedChannel_ = "both";   // pointsMu_ védi: az összeg-mérés után is a nyers pontok csatornája mentődik

    /** N8: a mentett mérés visszatöltése és a mentőszál indítása (csak a konstruktorból). */
    void restore() {
        persist_ = std::make_unique<MeasurementPersister>(d_.storeDir, d_.storeOptions);
        MeasState st;
        persist_->load(st);
        points_ = std::move(st.points);
        verifyPoints_ = std::move(st.verifyPoints);
        verifyHistory_ = std::move(st.history);
        lastAux_ = st.aux;
        nextPointId_ = st.nextPointId;
        if (st.hasCfg) {
            restoredCfg_ = lastResultCfg_ = lastSavedCfg_ = st.cfg;
            hasRestoredCfg_ = hasLastSavedCfg_ = true;
            savedChannel_ = st.cfg.channel;
        }
        ArchiveOptions aopt = d_.archiveOptions;
        if (aopt.app.empty()) aopt.app = d_.storeOptions.app;
        archive_ = std::make_unique<MeasurementArchive>(d_.storeDir + "/archive", std::move(aopt));
        // A tár beolvasása sok mérésnél lassú lehet: a mentőszálon az első feladat, az indulás nem vár rá
        persist_->enqueue([this](MeasurementStore& store) {
            archive_->scan();
            MeasState now;
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                if (points_.empty() || !currentArchiveId_.empty()) return;
                now = snapshotStateLocked(lastSavedCfg_);
            }
            // Ha az aktív állapot megegyezik egy tárbeli bejegyzéssel, újraindítás után is felismerjük (nem duplázódik)
            const std::string id = archive_->findByFingerprint(archive_detail::stateFingerprint(now, store.irShaMap()));
            if (id.empty()) return;
            std::lock_guard<std::mutex> lk(pointsMu_);
            const bool same = points_.size() == now.points.size() && !points_.empty() && points_.back().id == now.points.back().id;
            if (same && currentArchiveId_.empty()) currentArchiveId_ = id;
        });
        MeasurementPersister::Callbacks cb;
        cb.irsLoaded = [this](std::vector<MeasurementPersister::LoadedIr> irs) { return takeLoadedIrs(std::move(irs)); };
        cb.busy = [this] { return busy(); };
        cb.repost = [this] { recomputeAndPost(MeasureConfig{}, true, nullptr, false, true); };
        persist_->start(std::move(cb));
    }

    /** M1: pillanatkép a pointsMu_ alatt (az archívumba mentéshez; a lemezen már lévő IR-eket a mentőszál pótolja). */
    MeasState snapshotStateLocked(const MeasureConfig& cfg) const {
        MeasState s;
        auto copy = [](const std::vector<StoredPoint>& from, std::vector<StoredPoint>& to) {
            to.reserve(from.size());
            for (const auto& p : from) {
                StoredPoint c = withoutIrs(p);
                for (const auto& ir : p.irs) c.irs.push_back(ir);
                to.push_back(std::move(c));
            }
        };
        copy(points_, s.points);
        copy(verifyPoints_, s.verifyPoints);
        s.history = verifyHistory_;
        s.aux = lastAux_;
        s.nextPointId = nextPointId_;
        if (!points_.empty()) {
            s.cfg = cfg;
            s.hasCfg = true;
            if (cfg.channel == "sum") s.cfg.channel = savedChannel_;
        }
        return s;
    }

    /** M1: automatikus megőrzés a mentőszálon; hibánál üzenetet küld, de az új mérést/törlést nem akadályozza. */
    void scheduleArchiveAutoSave(MeasState prev) {
        if (!persist_ || !archive_ || prev.points.empty()) return;
        persist_->enqueue([this, prev = std::move(prev)](MeasurementStore& store) {
            const auto r = archive_->save(prev, "", true, &store);
            if (r.error != ArchiveError::None) {
                const std::string ej = MeasurementArchive::errorJson("auto_save", "", r.error);
                persist_->withCallbackLock([&] { post(ej); });
            } else if (!r.deduplicated) {
                const std::string lj = archive_->listJson(currentArchiveId());
                persist_->withCallbackLock([&] { post(lj); });
            }
        });
    }

    /** M1: megnyitott tárbeli bejegyzés frissítése a mentőszálon (új pont / törölt pont esetén). */
    void scheduleArchiveUpdate(const std::string& id, MeasState cur) {
        if (!persist_ || !archive_ || id.empty() || cur.points.empty()) return;
        persist_->enqueue([this, id, cur = std::move(cur)](MeasurementStore& store) {
            const auto r = archive_->update(id, cur, &store);
            if (r.error != ArchiveError::None) {
                const std::string ej = MeasurementArchive::errorJson("auto_save", id, r.error);
                persist_->withCallbackLock([&] { post(ej); });
            } else {
                const std::string lj = archive_->listJson(currentArchiveId());
                persist_->withCallbackLock([&] { post(lj); });
            }
        });
    }

    /** N8: a háttérben betöltött impulzusválaszok átvétele; igaz: már ment ki eredmény nélkülük. */
    bool takeLoadedIrs(std::vector<MeasurementPersister::LoadedIr> irs) {
        std::lock_guard<std::mutex> lk(pointsMu_);
        for (auto& in : irs) {
            for (auto* list : { &points_, &verifyPoints_ }) {
                for (auto& p : *list) {
                    if (p.id != in.pointId) continue;
                    for (auto it = p.irs.begin(); it != p.irs.end();) {
                        if (it->channel != in.channel || !it->ir.empty()) { ++it; continue; }
                        if (in.ok) { it->ir = std::move(in.ir); break; }
                        it = p.irs.erase(it);
                    }
                }
            }
        }
        return resultPosted_;
    }

    /** N8: az állapot átadása a mentőszálnak. Az impulzusválaszok közül csak a lemezen még nem lévők adata másolódik. */
    void savePoints(const MeasureConfig& cfg) {
        if (!persist_) return;
        MeasState s;
        auto copy = [this](const std::vector<StoredPoint>& from, std::vector<StoredPoint>& to) {
            to.reserve(from.size());
            for (const auto& p : from) {
                StoredPoint c = withoutIrs(p);
                for (const auto& ir : p.irs)
                    c.irs.push_back({ ir.channel, persist_->isSaved(p.id, ir.channel) ? std::vector<float>() : ir.ir, ir.peak,
                                      ir.sweepSec, ir.pre });
                to.push_back(std::move(c));
            }
        };
        std::lock_guard<std::mutex> lk(pointsMu_);
        copy(points_, s.points);
        copy(verifyPoints_, s.verifyPoints);
        s.history = verifyHistory_;
        s.aux = lastAux_;
        s.nextPointId = nextPointId_;
        if (!points_.empty()) {
            s.cfg = cfg;
            s.hasCfg = true;
            if (cfg.channel == "sum") s.cfg.channel = savedChannel_;
            else savedChannel_ = cfg.channel;
            lastSavedCfg_ = s.cfg;
            hasLastSavedCfg_ = true;
        }
        persist_->submit(std::move(s));
    }

    /** Másolat az impulzusválaszok nélkül (azok több MB-osak; az újraszámolás a csúszkáknál gyakori). */
    static StoredPoint withoutIrs(const StoredPoint& p) {
        StoredPoint c;
        c.id = p.id;
        c.channel = p.channel;
        c.rawResponse = p.rawResponse;
        c.rawLeft = p.rawLeft;
        c.rawRight = p.rawRight;
        c.snrDb = p.snrDb;
        c.peakLevelDbfs = p.peakLevelDbfs;
        c.lr = p.lr;
        c.lrBass = p.lrBass;
        c.chainPreampDb = p.chainPreampDb;
        c.chain = p.chain;
        c.hasChain = p.hasChain;
        c.meta = p.meta;
        c.added = p.added;
        c.phoneMic = p.phoneMic;
        c.hum = p.hum;
        c.humBands = p.humBands;
        c.noise = p.noise;
        c.hasIr = std::any_of(p.irs.begin(), p.irs.end(), [](const StoredIr& s) { return !s.ir.empty(); });
        return c;
    }

    /** N8: mikor és mivel készül a mostani pont. A mikrofonnevet a felvétel után kérdezi (egyes gépeken ez néhány tized mp). */
    PointMeta pointMeta(const MeasureConfig& cfg, const std::string& device, const std::string& output) {
        PointMeta m;
        m.measuredAt = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        m.micId = device;
        m.calId = cfg.calId;
        m.outputName = output;
        if (RemoteMicHub::isRemoteInput(device)) {
            if (d_.remoteHub) m.micName = d_.remoteHub->find(RemoteMicHub::micKeyOf(device)).mic.nameHu;
            return m;
        }
        const auto mic = d_.makeMic ? d_.makeMic() : nullptr;
        if (!mic) return m;
        const bool def = device.empty() || device == "default";
        for (const auto& in : mic->listInputs(false)) {
            if (def ? !in.isDefault : in.id != device) continue;
            m.micId = in.id;
            m.micName = in.name;
            break;
        }
        return m;
    }

    bool begin(std::string& error) {
        bool expected = false;
        if (!busy_.compare_exchange_strong(expected, true)) { error = "BUSY"; return false; }
        join();
        stopReq_ = false;
        return true;
    }
    void finish() { busy_ = false; }
    void join() { if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) worker_.join(); }

    void post(const std::string& s) { if (d_.post) d_.post(s); }

    static constexpr float kSnrShownMinDb = -20.0f;   // ez alatt a felvételben nincs mérőjel, a szám nem jelent semmit

    /** extra: további mezők, vesszővel kezdve (üresen az üzenet bitre a régi). */
    void postError(const std::string& step, const std::string& code, const std::string& msg, const std::string& extra = {}) {
        post("{\"type\":\"measurement_error\",\"step_id\":" + jsonStr(step) + ",\"error\":" + jsonStr(code) +
             ",\"message\":" + jsonStr(msg) + extra + "}");
    }

    /** A kiértékelés hibája; zajhibánál a mért jel-zaj viszonnyal és azzal, hogy hány dB-lel hangosabb mérés kell. */
    void postAnalysisError(const MeasureResult& r, const char* prefix = "") {
        std::ostringstream o;
        o.setf(std::ios::fixed);
        o.precision(1);
        if (r.errorCode == "NOISY_ROOM") {
            if (r.snrDb > kSnrShownMinDb) appendNum(o, "snr_db", r.snrDb);
            appendNum(o, "need_db", r.needDb);
        }
        postError("analysis", r.errorCode.empty() ? "ANALYSIS_FAILED" : r.errorCode, prefix + r.errorMessage, o.str());
    }

    std::filesystem::path tempDir() const {
        namespace fs = std::filesystem;
        std::error_code ec;
        return d_.tempDir.empty() ? fs::temp_directory_path(ec) : fs::path(d_.tempDir);
    }

    TempWavGuard createTempWav(const char* prefix, const std::vector<float>& interleaved, uint32_t sr) const {
        return createUniqueTempWav(tempDir(), prefix, interleaved, sr);
    }

    static bool wantL(const std::string& ch) { return ch != "right"; }
    static bool wantR(const std::string& ch) { return ch != "left"; }

    /** A mikrofonhiba-kódok közérthető magyarázata (a felület a kód szerint fordít). */
    static std::string micErrorText(const std::string& code) {
        if (code == "no_device") return "A kiválasztott mikrofon nem található.";
        if (code == "busy") return "A mikrofont egy másik program használja.";
        if (code == "permission") return "A mikrofon használata nincs engedélyezve (rendszerbeállítások / adatvédelem).";
        if (code == "format") return "A mikrofon nem tud 48 kHz-en felvenni.";
        if (code == "timeout") return "A mikrofon nem indult el időben.";
        // K2: telefonos mikrofon
        if (code == "not_armed") return "A telefonon a mérőmikrofon nincs élesítve (nyisd meg a telefonon a mérést).";
        if (code == "platform") return "A telefon szerint ezen az úton a felvétel nem nyers.";
        if (code == "gone") return "A telefon kapcsolata megszakadt.";
        if (code == "overrun") return "A telefonon a felvételből minták vesztek el.";
        if (code == "too_large") return "A telefonos felvétel túl hosszú.";
        if (code == "invalid") return "A telefonos felvétel hibásan érkezett.";
        return "A mikrofon nem indítható.";
    }

    /** K2: telefonos felvétel a playAndRecord-hoz (a mikrofon a hívónál marad: ráta, hiba, lezárás). */
    struct RemoteRec {
        std::string purpose = "measure";   // "measure" | "path_test" (remote_mic_prepare purpose)
        bool discard = false;              // a felvétel nem kell (szintpróba)
        std::unique_ptr<RemoteMicCapture> mic;
    };

    void postMicError(const std::string& err, const std::string& platformReason) {
        std::string text = micErrorText(err);
        if (err == "platform" && !platformReason.empty()) text += " (" + platformReason + ")";
        postError("microphone", "MIC_" + err, text);
    }

public:
    /** K29: a két csippanásból mért időzítés (a naplóhoz és a test_room-hoz; a WS-en nem megy ki). */
    struct ChirpCheck {
        bool used = false;                 // volt csippanás a mérőjelben, és a felvétel késése ismert
        bool front = false, back = false;  // hallatszik-e az első, ill. a második
        double frontDb = 0.0, backDb = 0.0;
        double ppm = NAN;                  // csak ha mindkettő megvan
        bool fixed = false;                // a felvétel át lett mintavételezve
        bool over = false;                 // a határ fölött: hiba
    };
    /** Egy naplósor a két csippanásról. */
    static std::string chirpLogText(const ChirpCheck& c) {
        char b[320];
        if (c.front && c.back) {
            std::snprintf(b, sizeof(b), "[Mérés] Csippanás: elöl megvan (%.0f dB), hátul megvan (%.0f dB); óraeltérés %+.1f ppm; %s.",
                          c.frontDb, c.backDb, c.ppm,
                          c.over ? "a határ fölött van, a mérés hibával zárul"
                                 : (c.fixed ? "a felvétel javítva"
                                            : (std::fabs(c.ppm) < kChirpMinFixPpm ? "javítás nem kell" : "a javítás nem sikerült, a mérés csippanás nélkül megy tovább")));
        } else {
            std::snprintf(b, sizeof(b), "[Mérés] Csippanás: elöl %s (%.0f dB), hátul %s (%.0f dB); óraeltérés nem mérhető, nincs javítás%s.",
                          c.front ? "megvan" : "NINCS", c.frontDb, c.back ? "megvan" : "NINCS", c.backDb,
                          c.front != c.back ? " (csak az egyik hallatszik: megakadás is lehet)" : "");
        }
        return b;
    }
    /** A legutóbbi helyi mérés csippanásai; csak akkor olvasható, ha nem fut mérés. */
    const ChirpCheck& lastChirps() const { return chirps_; }

private:
    ChirpCheck chirps_;   // a mérés munkaszála írja

    /**
     * K29: a két csippanás keresése, és ha mindkettő megvan, az óraeltérés javítása. atPlay: a hang mért érkezése a
     * felvételben (K22), p1 / p2: a csippanások helye a fájlban. Javítás után a felvétel a fájl időskáláján van
     * (atPlay = 0), különben mindkettő érintetlen. false: az eltérés a határ fölött van.
     */
    bool checkChirps(std::vector<float>& rec, size_t& atPlay, size_t p1, size_t p2, float amp) {
        ChirpCheck c;
        c.used = true;
        const size_t len = static_cast<size_t>(remote_align::kPilotSec * kRate);
        const size_t near1 = static_cast<size_t>(kChirpSearchSec * kRate), near2 = static_cast<size_t>(kChirpSlackSec * kRate);
        remote_align::AlignLimits lim;
        lim.maxDriftPpm = kChirpMaxDriftPpm;
        lim.minFixPpm = kChirpMinFixPpm;
        lim.slackSec = kChirpSlackSec;
        lim.from1 = atPlay + p1 > near1 ? atPlay + p1 - near1 : 0;
        lim.to1 = atPlay + p1 + len + near1;
        remote_align::AlignResult al = remote_align::alignRecording(rec, kRate, p1, p2, amp, lim);
        c.front = al.pilot1Ok;
        c.back = al.pilot2Ok;
        c.frontDb = al.pilot1Snr;
        c.backDb = al.pilot2Snr;
        c.ppm = al.driftPpm;
        c.over = al.error == "MIC_CLOCK_DRIFT";
        if (!c.front) {   // csak a naplóhoz: a hátsó megvan-e
            const auto inv = generateInverseFilter(remote_align::kPilotF1, remote_align::kPilotF2, remote_align::kPilotSec, kRate, amp);
            const auto h = remote_align::findPilot(rec, atPlay + p2 - near2, atPlay + p2 + len + near2, inv);
            c.back = h.ok;
            c.backDb = h.snrDb;
        }
        if (al.ok && al.resampled) {
            rec = std::move(al.rec48);
            atPlay = 0;
            c.fixed = true;
        }
        chirps_ = c;
        std::cout << chirpLogText(c) + "\n" << std::flush;
        return !c.over;
    }

    /** K22: a futó helyi felvétel a playAndRecord onTick-jének (telefonnál üres). */
    struct LiveRec {
        const MicCapture* mic = nullptr;
        size_t atPlay = 0;                 // a lejátszás kérésekor felvett minták száma
        size_t frames() const {
            const size_t n = mic ? mic->recordedFrames() : 0;
            return n > atPlay ? n - atPlay : 0;
        }
        double sec() const { return static_cast<double>(frames()) / kRate; }
    };

    /**
     * Közös rész: felvétel indul, kis csend (háttérzaj), mérési mód, lejátszás; onTick 100 ms-onként (false: vége).
     * Visszaadja a felvételt és a lejátszás indulásakor felvett minták számát; hiba esetén üres.
     */
    bool playAndRecord(const std::string& device, const std::string& wavPath, double recordSec,
                       const std::function<bool(double elapsed, float peak)>& onTick,
                       std::vector<float>& recorded, size_t& framesAtPlay, std::string& step,
                       int preSilentMs = 450, MeasureBypass mode = MeasureBypass::Full, RemoteRec* remote = nullptr,
                       std::vector<float>* quietPeaks = nullptr, LiveRec* live = nullptr) {
        if (d_.pauseMedia) d_.pauseMedia();
        // K2: telefonos bemenetnél a RemoteMicCapture vesz fel (a felvétel a végén, AEMR keretekben érkezik)
        RemoteMicCapture* rmic = nullptr;
        std::unique_ptr<MicCapture> mic;
        if (remote) {
            if (d_.remoteHub) {
                auto m = std::make_unique<RemoteMicCapture>(d_.remoteHub, remote->purpose, remote->discard);
                rmic = m.get();
                mic = std::move(m);
            }
        } else {
            mic = d_.makeMic ? d_.makeMic() : nullptr;
        }
        if (!mic) {
            postError("microphone", "NO_INPUT_DEVICE", "Ezen a gépen a mikrofonfelvétel nem érhető el.");
            return false;
        }
        std::string err;
        lastRawMic_ = MicRawInfo{};
        // K22: helyi mikrofonnál a puffer a késéssel hosszabb felvételnek is elég
        const double bufSec = recordSec + 3.0 + (rmic ? 0.0 : kMaxStartDelaySec);
        if (!mic->start(device == "default" ? std::string() : device, kRate, bufSec, err)) {
            if (rmic) {
                if (stopReq_) {   // a várakozás közben leállították
                    step = "stopped";
                    post("{\"type\":\"measurement_stopped\"}");
                } else {
                    step = "error";
                    postMicError(err, rmic->platformReason());
                }
                remote->mic.reset(static_cast<RemoteMicCapture*>(mic.release()));
            } else {
                postError("microphone", "MIC_" + err, micErrorText(err));
            }
            return false;
        }
        // A mikrofon indulásának kivárása (mérésnél 450 ms, szintpróbánál 200 ms). A háttérzajt a mérés már nem
        // innen, hanem a bemelegítés utáni csendből méri (runMeasurement), mert itt a kimenet még nem működik.
        // S3 L3: a helyi mikrofon RAW-állapota (Windows; máshol NotApplicable) a mic_level / measurement_result mezőihez
        if (!rmic) lastRawMic_ = mic->rawInfo();
        if (preSilentMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(preSilentMs));
        mic->takePeak();
        // K10: zajszint a lejátszás ELŐTTI valódi csendből (100 ms-os csúcsok). Nem a bemelegítésből: ott halk zaj szól,
        // amit egy automatikus erősítés a tesztjel szintjére húzhatna. Az üres olvasás (nincs adat) nem számít.
        for (int i = 0; quietPeaks && i < kLevelNoiseSlices && !stopReq_; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const float p = mic->takePeak();
            if (p > 0.0f) quietPeaks->push_back(p);
        }
        if (d_.bypassChain) d_.bypassChain(mode);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));   // a paraméterek érvénybe lépése
        framesAtPlay = mic->recordedFrames();
        if (live && !rmic) *live = LiveRec{ mic.get(), framesAtPlay };
        std::string perr;
        const bool played = d_.playFile && d_.playFile(wavPath, perr);
        bool ok = played;
        if (!played) postError("playback", "PLAYBACK_FAILED", "A mérőjel nem játszható le: " + perr);
        const auto t0 = std::chrono::steady_clock::now();
        while (ok) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (stopReq_) { ok = false; break; }
            const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!mic->running()) {
                // Telefonnál a megszakadás oka (gone, platform …) a stop() után ismert: ott megy ki a hiba
                if (!rmic) postError("microphone", "MIC_STOPPED", "A mikrofon felvétele megszakadt.");
                ok = false;
                break;
            }
            if (!onTick(el, mic->takePeak())) break;
        }
        if (live) live->mic = nullptr;
        if (d_.stopPlayback) d_.stopPlayback();
        if (d_.bypassChain) d_.bypassChain(MeasureBypass::Off);
        if (rmic) {
            // K2: a telefon a felvételt most tölti fel (legfeljebb 15 s); hibánál vagy leállításnál nem várunk rá
            if (ok) {
                recorded = rmic->stop();
                if (!remote->discard && recorded.empty()) {
                    postMicError(rmic->error().empty() ? std::string("invalid") : rmic->error(), rmic->platformReason());
                    ok = false;
                }
            } else {
                if (!stopReq_ && !rmic->running()) {
                    // a telefon oldalán szakadt meg (a munkamenet már hibás: a stop() nem vár)
                    (void)rmic->stop();
                    postMicError(rmic->error().empty() ? std::string("gone") : rmic->error(), rmic->platformReason());
                }
                rmic->abort("cancelled");
            }
            framesAtPlay = 0;
            remote->mic.reset(static_cast<RemoteMicCapture*>(mic.release()));
        } else {
            recorded = mic->stop();
        }
        step = ok ? "done" : (stopReq_ ? "stopped" : "error");
        if (stopReq_) post("{\"type\":\"measurement_stopped\"}");
        return ok;
    }

    /**
     * Mérés. "left" / "right": egy sweep azon a csatornán. "both": egy felvételben előbb a bal, kGapSec szünet után
     * a jobb csatorna sweepje – a két sweep távolsága a fájlban mintapontos, így a bal–jobb érkezési különbség és
     * polaritás összevethető (két külön mérésnél a lejátszás indulásának ütemezése ezt elrontaná). Pontosság: a
     * mikrofon és a hangkártya órájának eltérése (tipikusan 20–100 ppm) a két sweep kezdete közti ~(T + 1) s alatt
     * legfeljebb néhány tized ms. "sum" (L4, csak ellenőrző mérés): ugyanaz a sweep egyszerre mindkét csatornán,
     * csatornánként kSumAttenuation-nel halkabban; egy felvétel, egy válasz ("mono" IR) – a két hangszóró összege.
     */
    static constexpr double kGapSec = 1.0;
    /** L4: az összeg-mérés ("sum") csatornánkénti szintje az egycsatornáshoz képest (0,5 = −6,02 dB). */
    static constexpr float kSumAttenuation = 0.5f;

    void runMeasurement(MeasureConfig cfg, const std::string& device, bool append, bool verify, const std::string& output) {
        chirps_ = ChirpCheck{};
        const MeasureConfig requested = cfg;   // N8: ez mentődik (a híd az újraszámoláshoz ugyanezt tartja meg)
        // F0a: keepIr mellett az ellenőrző pont IR-je is megmarad (getIr, responseJson, elemzés: a közös azonosítóval)
        // A negatív előerősítés ellenőrző mérésnél bent van (a Verify mód nem nyúl hozzá): a mérés előtti érték érvényes
        const float chainPreamp = (verify && d_.chainPreampDb) ? d_.chainPreampDb() : NAN;
        // U2: a lánc EQ-ja, ahogy az ellenőrző mérés alatt szól (a Verify mód nem nyúl hozzá); a finomítás ebből indul
        const std::optional<ChainEq> chainSnap = verify && d_.chainEq ? d_.chainEq() : std::nullopt;
        // Basszus-összhang L4, "sum": ugyanaz a sweep egyszerre mindkét csatornán, csatornánként kSumAttenuation-nel
        // (−6,02 dB) halkabban, így két koherensen összeadódó hangszóró együtt sem hangosabb az egycsatornás mérésnél.
        // A bemelegítő zaj és a (telefonos) pilot is ebből a szintből számol.
        const bool sum = cfg.channel == "sum";
        const float amp = static_cast<float>(std::pow(10.0, std::clamp(cfg.levelDb, -60.0f, -6.0f) / 20.0)) *
                          (sum ? kSumAttenuation : 1.0f);
        const auto sweep = generateLogSweep(cfg.startFreq, cfg.endFreq, cfg.durationSec, kRate, amp);
        const bool both = cfg.channel != "left" && cfg.channel != "right" && !sum;
        // "Zengés" mód: hosszabb lecsengés, és "mindkettő" módban a szünet is nő, hogy a bal csatorna lecsengése is a
        // bal felvételbe essen. Alapértéknél (1,5 s) a szünet és a vágás helye a sweephez képest a régi.
        const double tailSec = std::clamp(static_cast<double>(cfg.tailSec), kTailSec, kMaxTailSec);
        const bool longTail = tailSec > kTailSec;
        // Bemelegítés (K1): a fájl elején a zaj és utána a csend; a sweep és minden további hely ennyivel később jön
        const size_t warmNoise = d_.warmup ? kWarmupFrames : 0;
        const size_t warm = d_.warmup ? kWarmupFrames + kWarmupGapFrames : 0;
        const size_t lead = static_cast<size_t>(kLeadSec * kRate);
        // K2, csak telefonos bemenetnél: iker-pilot az óraeltéréshez és az időigazításhoz (remote_mic_align.hpp). Az
        // első a bemelegítés utáni csend végén (P1), utána kPilotGapSec csend; a második a lecsengés végén (P2). Helyi
        // mikrofonnál két halk csippanás szól helyette (K29, lent).
        const bool remote = RemoteMicHub::isRemoteInput(device);
        RemotePathRecord remotePath;
        if (remote) {
            const std::string key = RemoteMicHub::micKeyOf(device);
            if (!d_.remoteHub) {
                postError("microphone", "NO_INPUT_DEVICE", "Ezen a gépen a telefonos mikrofon nem érhető el.");
                return;
            }
            // Csak igazolt nyers úton mér (terv 4.): előbb útvonal-próba kell (start_mic_path_test)
            remotePath = d_.remoteHub->pathOf(key);
            if (!RemoteMicHub::pathVerified(remotePath)) {
                postError("microphone", "MIC_PATH_UNVERIFIED",
                          "A telefonos mikrofon útja nincs igazolva: előbb futtasd le az útvonal-próbát.");
                return;
            }
        }
        // K29: helyi mikrofonnál ugyanez a jel halkabban, a bemelegítő zaj utáni csendben és a kiértékelt rész után; a
        // sweep helyét nem tolja el
        const bool chirp = !remote && d_.warmup && d_.timingChirp;
        const float chirpAmp = amp * static_cast<float>(std::pow(10.0, kChirpRelDb / 20.0));
        const std::vector<float> pilot = remote ? remote_align::pilotSignal(amp)
                                                : (chirp ? remote_align::pilotSignal(chirpAmp) : std::vector<float>());
        const size_t pilotFrames = pilot.size();
        const size_t pilotGap = static_cast<size_t>(remote_align::kPilotGapSec * kRate);
        // az 1. pilot (csippanás) kezdete a fájlban
        const size_t p1 = chirp ? warmNoise + static_cast<size_t>(kChirpGapSec * kRate) : warm;
        const size_t pilotBlock = remote ? pilotFrames + pilotGap : 0;
        const size_t sweepStart = warm + pilotBlock + lead;            // a (bal) sweep kezdete a fájlban
        const size_t gap = static_cast<size_t>((longTail ? tailSec + 0.5 : kGapSec) * kRate);
        const size_t splitOff = longTail ? static_cast<size_t>(tailSec * kRate) : gap / 2;   // a vágás a bal sweep vége után
        const size_t secondStart = sweepStart + sweep.size() + gap;    // a jobb sweep kezdete a fájlban ("both")
        const size_t signalEnd = both ? secondStart + sweep.size() : sweepStart + sweep.size();
        // K2: a 2. pilot a lecsengés végén; utána kPilotTailSec felvétel (telefonnál). K29: a csippanás kicsit később
        const size_t tailFrames = static_cast<size_t>(tailSec * kRate);
        const size_t p2 = signalEnd + tailFrames + (chirp ? static_cast<size_t>(kChirpAfterTailSec * kRate) : 0);
        const double pilotTailSec = remote ? remote_align::kPilotTailSec : kChirpRecTailSec;
        // A fájl hosszabb, mint a felvétel: a lejátszást a felvétel végén mi állítjuk le (nincs fájlvége-esemény)
        const size_t total = pilotFrames > 0 ? p2 + pilotFrames + static_cast<size_t>((pilotTailSec + 3.0) * kRate)
                                             : signalEnd + static_cast<size_t>((tailSec + 3.0) * kRate);
        std::vector<float> st(total * 2, 0.0f);
        if (pilotFrames > 0) {
            const size_t pc = cfg.channel == "right" ? 1 : 0;   // a pilot a mért (bal, ill. jobb) csatornán
            for (size_t i = 0; i < pilotFrames; ++i) {
                st[(p1 + i) * 2 + pc] = pilot[i];
                st[(p2 + i) * 2 + pc] = pilot[i];
            }
        }
        std::vector<float> warmRef;   // K22: a bemelegítő zaj a valódi késés méréséhez (csak helyi mikrofonnál)
        if (warmNoise > 0) {
            // A zaj a mért csatorná(ko)n szól; RMS-e kWarmupRelDb-lel a sweep RMS-e alatt, a csúcsa legfeljebb amp
            double ss = 0.0;
            for (float v : sweep) ss += static_cast<double>(v) * v;
            const double sweepRms = sweep.empty() ? 0.0 : std::sqrt(ss / static_cast<double>(sweep.size()));
            const auto wn = warmupNoise(warmNoise, kWarmupFadeFrames, sweepRms * std::pow(10.0, kWarmupRelDb / 20.0), amp);
            for (size_t i = 0; i < warmNoise; ++i) {
                if (wantL(cfg.channel)) st[i * 2] = wn[i];
                if (wantR(cfg.channel)) st[i * 2 + 1] = wn[i];
            }
            if (!remote) warmRef = wn;
        }
        for (size_t i = 0; i < sweep.size(); ++i) {
            if (both) {
                st[(sweepStart + i) * 2] = sweep[i];
                st[(secondStart + i) * 2 + 1] = sweep[i];
            } else if (sum) {
                st[(sweepStart + i) * 2] = sweep[i];
                st[(sweepStart + i) * 2 + 1] = sweep[i];
            } else {
                st[(sweepStart + i) * 2 + (cfg.channel == "right" ? 1 : 0)] = sweep[i];
            }
        }
        TempWavGuard wavGuard = createTempWav("meresi-jel", st, kRate);
        if (wavGuard.empty()) {
            postError("preparing", "TEMP_FILE", "Az ideiglenes mérőjel-fájl nem írható.");
            return;
        }
        const std::string& wav = wavGuard.path;
        // A felvétel hossza a bemelegítéssel nő (a signalEnd már tartalmazza); a 2. pilotig (csippanásig) és utána
        const double evalSec = static_cast<double>(signalEnd) / kRate + tailSec;   // helyi mérésnél a kiértékelt rész vége
        const double recordSec = pilotFrames > 0 ? static_cast<double>(p2 + pilotFrames) / kRate + pilotTailSec : evalSec;
        std::vector<float> rec;
        size_t atPlay = 0;
        std::string step;
        RemoteRec rr;
        rr.purpose = "measure";
        // K22: a valódi késés a már felvett bemelegítő zajból, amint az a legnagyobb késéssel is beérkezett; a felvétel
        // csak ennyivel hosszabb. Ha így nem mérhető, a leghosszabb ideig vesz fel, és a végén a teljes felvétel dönt.
        const bool align = !warmRef.empty();
        const size_t delayWin = static_cast<size_t>(kMaxStartDelaySec * kRate) + warmRef.size();
        start_delay::Hit delay;
        bool delayTried = false;
        double extraSec = 0.0;
        float prMax = 0.0f;
        LiveRec live;
        const bool ok = playAndRecord(device, wav, recordSec, [&](double el, float peak) {
            if (align && !delayTried && live.frames() >= delayWin) {
                delayTried = true;
                const auto part = live.mic->snapshot(live.atPlay, delayWin);
                if (part.size() == delayWin) delay = measureStartDelay(warmRef, part, 0);
                extraSec = delay.ok ? std::min(kMaxExtraRecSec, static_cast<double>(delay.samples) / kRate) : kMaxExtraRecSec;
            }
            // A késés mérésekor a hossz megnő: a folyamatjelző ettől nem léphet vissza
            const float pr = prMax = std::max(prMax, static_cast<float>(std::min(1.0, el / (recordSec + extraSec))));
            std::ostringstream o;
            o << "{\"type\":\"measurement_progress\",\"step_id\":\"sweep_playback\",\"progress\":" << (0.05f + 0.4f * pr)
              << ",\"level_db\":" << peakDbfs(peak) << ",\"status\":" << jsonStr("Mérőjel lejátszása és felvétele...") << "}";
            post(o.str());
            if (el < recordSec) return true;
            // A felvett minták döntenek (a lejátszás kérésétől), de ha a felvétel elakadna, az idő is korlátoz
            return align && el < recordSec + kMaxExtraRecSec && (!delayTried || live.sec() < recordSec + extraSec);
        }, rec, atPlay, step, 450, verify ? MeasureBypass::Verify : MeasureBypass::Full, remote ? &rr : nullptr, nullptr, &live);
        std::error_code ec;
        std::filesystem::remove(wav, ec);
        if (!ok) return;

        if (remote) {
            // K2: óraeltérés (J8) és időigazítás a pilotokkal; utána a felvétel a fájl időskáláján van (atPlay = 0)
            const uint32_t phoneRate = rr.mic->rate();
            remote_align::AlignResult al = remote_align::alignRecording(rec, phoneRate, p1, p2, amp);
            if (!al.ok) {
                rr.mic->finish(false, al.driftPpm, al.error);
                if (al.error == "MIC_CLOCK_DRIFT") {
                    char b[160];
                    std::snprintf(b, sizeof(b), "A telefon és a hangkártya órája túl nagy mértékben eltér (%.0f ppm).", al.driftPpm);
                    postError("microphone", al.error, b);
                } else if (al.error == "RESAMPLE") {
                    postError("microphone", "MIC_RESAMPLE", "A telefon felvétele nem alakítható át 48 kHz-re.");
                } else {
                    postError("microphone", al.error,
                              "A telefon felvételében nem található az időzítőjel (túl halk, vagy nem ez a mikrofon vette).");
                }
                return;
            }
            // J5 az előcsendre (terv 4.3): a telefon eredeti mintáin, az 1. pilot utáni csendben (a sweep előtt)
            const size_t zA = al.phoneIndexOf(p1 + pilotFrames + static_cast<size_t>(0.3 * kRate), p1);
            const size_t zB = al.phoneIndexOf(sweepStart - static_cast<size_t>(0.05 * kRate), p1);
            const double zr = remote_align::digitalSilenceRatio(rec, zA, zB, phoneRate);
            const double noiseDb = path_test::rmsDb(rec, zA, zB);
            if (zr >= path_test::kJ5MaxZero || noiseDb <= path_test::kJ5MinNoiseDb) {
                // K24: a mért értékek a naplóba (csak számok)
                std::cout << "[Mérés] MIC_DIGITAL_SILENCE, telefon " << rr.mic->rate() << " Hz, óraeltérés " << std::lround(al.driftPpm)
                          << " ppm; előcsend: " << remote_align::zeroStatsText(remote_align::zeroStats(rec, zA, zB), rr.mic->rate())
                          << '\n' << std::flush;
                rr.mic->finish(false, al.driftPpm, "digital_silence");
                postError("microphone", "MIC_DIGITAL_SILENCE",
                          "A telefon felvételében digitális csend van (zajkapu, vagy nincs bedugva a mikrofon).");
                return;
            }
            rec = std::move(al.rec48);
            // A 2. pilot nem kerül a kiértékelésbe: a felvétel ott ér véget, ahol a helyi mérésnél
            if (rec.size() > p2) rec.resize(p2);
            atPlay = 0;
            cfg.remoteMic = true;
            cfg.remoteMicDriftPpm = static_cast<float>(al.driftPpm);
            cfg.remoteMicPath = remotePath.path;
            rr.mic->finish(true, al.driftPpm, std::string());
        }

        // K22: a helyi felvételnél az atPlay innentől a hang valódi érkezése: a mért késéssel eltolva. Minden ablak ebből
        // számol. Ha a bemelegítő zaj nem hallható ki (nagyon halk, vagy a csatornák kioltják egymást), a 20 dB-lel
        // hangosabb sweep adja a késést. Ha az sem található, nincs mit kiértékelni: a mérés hibával zárul (lásd lent).
        const bool delayLost = align && [&] {
            const char* from = "bemelegítő zaj";
            if (!delay.ok) delay = measureStartDelay(warmRef, rec, atPlay);
            if (!delay.ok) {
                const auto inv = generateInverseFilter(cfg.startFreq, cfg.endFreq, cfg.durationSec, kRate, amp);
                delay = start_delay::findSweepDelay(rec, atPlay, inv, sweepStart, both ? secondStart - sweepStart : 0, kRate);
                from = "mérőjel";
            }
            const long ms = std::lround(static_cast<double>(delay.samples) * 1000.0 / kRate);
            if (delay.ok) std::cout << "[Mérés] A hang késése a lejátszás kérésétől a mikrofonig: " << ms << " ms (" << from << ").\n" << std::flush;
            else std::cout << "[Mérés] A hang késése nem mérhető: a jel nem található a felvételben.\n" << std::flush;
            return !delay.ok;
        }();
        if (align && !delayLost) {
            atPlay += delay.samples;
            // Csonka jelből nincs eredmény: az utolsó sweepnek és a lecsengés elejének bele kell férnie
            if (delay.samples > static_cast<size_t>(kMaxStartDelaySec * kRate) ||
                atPlay + signalEnd + static_cast<size_t>(kMinDecaySec * kRate) > rec.size()) {
                postError("analysis", "NO_SIGNAL", "A mérőjel túl későn ért a mikrofonhoz, a vége lemaradt a felvételről. Mérj újra.");
                return;
            }
            // K29: megakadás és óraeltérés a két csippanásból
            if (chirp && !checkChirps(rec, atPlay, p1, p2, chirpAmp)) {
                postError("analysis", "NO_SIGNAL", "A mérőjel nem a várt helyen érkezett (a lejátszás közben megszakadt). Mérj újra.");
                return;
            }
            // A késéstől független hossz: a végén legfeljebb kEvalSlackSec-kal több, mint a kért lecsengés. A második
            // csippanás ez után szól, ezért nem kerül a kiértékelésbe.
            rec.resize(std::min(rec.size(), atPlay + static_cast<size_t>((evalSec + kEvalSlackSec) * kRate)));
        }

        // A felvétel atPlay. mintája a fájl 0. mintája (helyi mikrofonnál a mért késéssel igazítva, K22).
        // Háttérzaj: a sweep előtti utolsó kNoiseWindowSec csendből (a fájl szerint), DC-eltávolítással. Ekkor a
        // kimenet és az erősítő már működik (a kimenet megnyitásakor zajosabb lehet, mint előtte), és a bemelegítő zaj
        // a fájlban kWarmupGapSec + kLeadSec − kNoiseWindowSec = 1,3 s-mal korábban véget ért.
        const size_t noiseEnd = atPlay + sweepStart;
        const size_t nn = std::min(noiseEnd, rec.size());
        const size_t noiseWin = static_cast<size_t>(kNoiseWindowSec * kRate);
        const size_t nStart = nn > noiseWin ? (nn - noiseWin) : 0;
        const size_t nCount = nn - nStart;
        if (nCount > 0) {
            double mean = 0.0;
            for (size_t i = nStart; i < nn; ++i) mean += rec[i];
            mean /= static_cast<double>(nCount);
            double ns = 0.0;
            for (size_t i = nStart; i < nn; ++i) {
                const double d = static_cast<double>(rec[i]) - mean;
                ns += d * d;
            }
            cfg.noiseRms = static_cast<float>(std::sqrt(ns / static_cast<double>(nCount)));
        } else {
            cfg.noiseRms = 0.0f;
        }
        cfg.durationSec = static_cast<float>(sweep.size()) / kRate;

        // S3 L3: hálózati brumm (hum_remove.hpp, terv 4. pont) a mérőjel nélküli ablakokból, a felvétel időskáláján
        // (a vágás előtt). E: a sweep előtti csend utolsó 0,8 s-a (az előző jel – bemelegítő zaj, csippanás vagy 1. pilot –
        // vége után legalább 0,3 s-mal); F: a felvétel utolsó 0,8 s-a (a mérőjel vége után legalább 0,5 s-mal); K ("both"):
        // a két sweep közti szünet második fele. A noiseRms a kivonás előtti felvételből számolt (fent), így a jel-zaj
        // viszony nem szépül. A modell kivonása csak remove_hum mellett, és ha a kapu átengedi.
        // K23: a zajhatár és a kiírt jel-zaj viszony a brumm nélküli zajjal számol, remove_hum és a kapu döntése nélkül is.
        MeasAux aux;
        aux.raw = remote ? MicRawInfo{} : lastRawMic_;
        double humLineHz = 0.0;   // K23: a brumm frekvenciája, ha a zajablakban is ott van
        hum::Fit humA, humB;   // egycsatornás: humA (E + F); "both": humA a bal (E + K), humB a jobb (K + F) szakaszhoz
        std::vector<double> humLinesA, humLinesB;   // a brummvonalak amplitúdója ugyanezekben a szakaszokban
        double humF0 = 0.0;
        hum::Window quietBefore, quietAfter;   // a zengések zajelemzéséhez: a mérőjel előtti és utáni csend
        {
            const size_t w08 = static_cast<size_t>(0.8 * kRate);
            const size_t prevEnd = pilotFrames > 0 ? p1 + pilotFrames : warmNoise;
            const size_t eMin = prevEnd > 0 ? atPlay + prevEnd + static_cast<size_t>(0.3 * kRate) : atPlay;
            auto win = [&](size_t s, size_t e) {
                e = std::min(e, rec.size());
                return e > s ? hum::Window{ s, e - s } : hum::Window{};
            };
            const size_t eEnd = atPlay + sweepStart;
            const hum::Window wE = win(std::max(eMin, eEnd > w08 ? eEnd - w08 : 0), eEnd);
            const size_t fMin = atPlay + signalEnd + static_cast<size_t>(0.5 * kRate);
            const hum::Window wF = win(std::max(fMin, rec.size() > w08 ? rec.size() - w08 : 0), rec.size());
            quietBefore = wE;
            quietAfter = wF;
            const hum::Detection det = hum::detect(rec, wE, kRate);
            if (det.mainsHz != 0) {
                const hum::NoiseSplit ns = hum::splitNoise(rec, hum::Window{ nStart, nCount }, det.localHz, kRate);
                if (ns.humRms > 0.0) {
                    cfg.noiseRms = std::max(1e-9f, static_cast<float>(ns.rms));
                    humLineHz = det.localHz;
                }
                if (both) {
                    const size_t kEnd = atPlay + secondStart;
                    const hum::Window wK = win(kEnd - gap / 2, kEnd);
                    humA = hum::fit(rec, kRate, { wE, wK }, det);
                    humB = hum::fit(rec, kRate, { wK, wF }, det);
                } else {
                    humA = hum::fit(rec, kRate, { wE, wF }, det);
                }
                humF0 = det.localHz;
                if (both) {
                    const size_t kEnd = atPlay + secondStart;
                    const hum::Window wK = win(kEnd - gap / 2, kEnd);
                    humLinesA = hum::steadyLines(rec, wE, wK, humF0, kRate);
                    humLinesB = hum::steadyLines(rec, wK, wF, humF0, kRate);
                } else {
                    humLinesA = hum::steadyLines(rec, wE, wF, humF0, kRate);
                }
                aux.hum.hz = det.mainsHz;
                aux.hum.rejected = humA.rejected || (both && humB.rejected);
            }
        }
        const hum::EffectParams humParams{ cfg.startFreq, cfg.endFreq, cfg.durationSec, cfg.levelDb, cfg.smoothingFraction };
        // Hatásbecslés és (kérésre, a kapu engedélyével) kivonás egy kiértékelendő szeleten; a szelet 0. mintája a
        // felvétel off. mintája. "both" módban csak akkor von ki, ha mindkét szakasz modellje átment a kapun.
        auto humStep = [&](std::vector<float>& seg, size_t off, const hum::Fit& f) {
            if (aux.hum.hz == 0 || !f.ok) return;
            const hum::Effect e = hum::effect(seg, off, f, kRate, humParams);
            if (e.ok) aux.hum.effectDb = std::isfinite(aux.hum.effectDb) ? std::max(aux.hum.effectDb, e.maxDb) : e.maxDb;
            if (cfg.removeHum && !aux.hum.rejected && hum::subtract(seg, off, f)) aux.hum.removed = true;
        };
        // A ki nem vont brumm hatássávjai a ponthoz (a javaslat védelméhez)
        auto addHumBands = [&](StoredPoint& p, const std::vector<float>& seg, const std::vector<double>& lines) {
            if (!humNeedsGuard(aux.hum, cfg.smoothingFraction)) return;
            for (const auto& b : hum::affectedBands(seg, lines, humF0, aux.hum.hz, kRate, humParams)) p.humBands.push_back(b);
        };

        // K23: a brumm a kiértékelt szakaszban (a kivonás után, ha volt), a sweep előtti és a szakasz végi csendből. A
        // brumm szintje ugorhat, ezért a nagyobbik számít: így a mérőjel szintje nem lehet a brummtól jobb.
        auto humIn = [&](const std::vector<float>& seg, size_t sweepPos) {
            double h = 0.0;
            for (const size_t end : { std::min(sweepPos, seg.size()), seg.size() })
                if (humLineHz > 0.0 && end >= noiseWin)
                    h = std::max(h, hum::splitNoise(seg, hum::Window{ end - noiseWin, noiseWin }, humLineHz, kRate).humRms);
            return static_cast<float>(h);
        };

        // A csend elemzése (zajgörbe, állandó vonalak) a ponthoz, a mért görbe rácsán és 0 dB-jén (refDb). A megtartott
        // impulzusválaszhoz tartozik: keepIr nélkül (régi kliens) nem készül, és az eredmény bitre a régi. Ha a brumm ki lett
        // vonva, a csendből is kivonjuk: így az elemzés arról szól, ami a kiértékelt felvételben maradt.
        std::vector<float> silenceB, silenceA;
        if (cfg.keepIr) {
            auto cut = [&](const hum::Window& q) {
                const auto b = rec.begin() + static_cast<std::ptrdiff_t>(q.start);
                return std::vector<float>(b, b + static_cast<std::ptrdiff_t>(q.count));
            };
            silenceB = cut(quietBefore);
            silenceA = cut(quietAfter);
        }
        auto addNoise = [&](StoredPoint& p, float refDb) {
            if (!cfg.keepIr) return;
            if (aux.hum.removed) {
                hum::subtract(silenceB, quietBefore.start, humA);
                hum::subtract(silenceA, quietAfter.start, both ? humB : humA);
            }
            // Ugyanaz az inverz szűrő és ablak, mint az analyzeRecording-ban (az összeg-mérés halkítása ott sincs benne)
            const float refAmp = static_cast<float>(std::pow(10.0, std::clamp(cfg.levelDb, -60.0f, -6.0f) / 20.0));
            NoiseProfileParams np;
            np.preMs = deconvPreMs(cfg.durationSec, cfg.startFreq, cfg.endFreq, 5.0);
            np.refDb = refDb;
            p.noise = computeNoiseProfile(silenceB, silenceA, kRate,
                                          generateInverseFilter(cfg.startFreq, cfg.endFreq, cfg.durationSec, kRate, refAmp),
                                          p.rawResponse, cfg.micCal, np);
        };

        // A kiértékelés a bemelegítő zaj utáni csend felénél kezdődik (a fájl szerint): a sweep előtt így
        // kWarmupGapSec / 2 + kLeadSec csend marad. Ami előtte van (a mikrofon indulása, a kimenet megnyitásának
        // kattanása, a bemelegítés), az nem kerül a szint- és zajellenőrzésbe és a dekonvolúcióba. Bemelegítés nélkül
        // (csak a test_room-ban) a lejátszás kezdetétől. Innentől minden hely ehhez a ponthoz képest számít.
        // K2, telefonnál: az 1. pilot utáni csend felénél (a pilot és a bemelegítés kimarad)
        const size_t originInFile = remote ? p1 + pilotFrames + pilotGap / 2
                                           : (d_.warmup ? kWarmupFrames + kWarmupGapFrames / 2 : 0);
        const size_t origin = std::min(rec.size(), atPlay + originInFile);
        rec.erase(rec.begin(), rec.begin() + static_cast<std::ptrdiff_t>(origin));
        const size_t sweepAt = sweepStart - originInFile;              // a (bal) sweep kezdete a kiértékelt felvételben

        MeasurementManager mgr;
        auto progress = [&](const std::string& s, float p, const std::string& txt) {
            std::ostringstream o;
            o << "{\"type\":\"measurement_progress\",\"step_id\":" << jsonStr(s) << ",\"progress\":" << (0.45f + 0.5f * p)
              << ",\"status\":" << jsonStr(txt) << "}";
            post(o.str());
        };

        if (delayLost) {   // K22: a szint- és zajellenőrzés adja a pontosabb okot (halk, túlvezérelt, zajos …)
            cfg.humRms = humIn(rec, sweepAt);
            const MeasureResult res = mgr.analyzeRecording(cfg, kRate, rec, progress);
            if (!res.success && !res.errorCode.empty()) postAnalysisError(res);
            else postError("analysis", "NO_SIGNAL", "A felvételben nem található a mérőjel.");
            return;
        }
        // K22: a sweep a mért késés szerinti helyén érkezett-e (at: ott a kiértékelt szakaszban). Ha nem, a lejátszás
        // közben megszakadt vagy elcsúszott, és a szakaszból kilógó rész hiányozna.
        auto inPlace = [&](const MeasureResult& r, size_t at) {
            if (!align || std::fabs(static_cast<double>(r.measuredDelayMs) * 0.001 - static_cast<double>(at) / kRate) <= kArrivalTolSec)
                return true;
            postError("analysis", "NO_SIGNAL", "A mérőjel nem a várt helyen érkezett (a lejátszás közben megszakadt). Mérj újra.");
            return false;
        };

        StoredPoint pt;
        pt.channel = cfg.channel;
        if (persist_) pt.meta = pointMeta(cfg, device, output);
        pt.phoneMic = remote;
        if (!both) {
            humStep(rec, origin, humA);
            cfg.humRms = humIn(rec, sweepAt);
            MeasureResult res = mgr.analyzeRecording(cfg, kRate, rec, progress);
            if (!res.success) {
                postAnalysisError(res);
                return;
            }
            if (!inPlace(res, sweepAt)) return;
            addHumBands(pt, rec, humLinesA);
            pt.rawResponse = std::move(res.rawResponse);
            addNoise(pt, res.midbandLevelDb);
            pt.snrDb = res.snrDb;
            pt.peakLevelDbfs = res.peakLevelDbfs;
            if (cfg.keepIr && !res.longIr.empty())
                pt.irs.push_back({ cfg.channel == "left" ? "left" : (cfg.channel == "right" ? "right" : "mono"),
                                   std::move(res.longIr), res.longIrPeak, static_cast<double>(cfg.durationSec),
                                   res.longIrPre });
        } else {
            // "both": a jobb szakasz a két sweep közti szünet közepénél kezdődik (a késés már az origin-ben van, K22);
            // zengés módban a bal sweep vége után tailSec-nél (a jobb sweep előtt 0,5 s-mal). Ez a vágás a régi.
            const size_t split = std::min(rec.size(), sweepAt + sweep.size() + splitOff);
            // F0b: a bal szakasz tovább tart, a jobb sweep lejátszásának kezdete előtt kSplitGuardSec-ig. A jobb
            // hangszóró hangja ennél korábban nem érkezhet meg (a rendszerkésés nem negatív), így a bal szakaszban
            // csak a bal lecsengése és csend van. A bal hosszú IR a csúcs után szünet − kSplitGuardSec hosszú, a mért
            // késéstől függetlenül (bemelegítés nélkül, csak a test_room-ban, a késés levonódik). A két szakasz
            // átfedhet: a jobb elemzése (és az érkezési különbség) a régi vágásból számol, változatlanul.
            const size_t secondAt = sweepAt + sweep.size() + gap;          // a jobb sweep kezdete a kiértékelt felvételben
            const size_t guard = static_cast<size_t>(kSplitGuardSec * kRate);
            const size_t splitL = std::min(rec.size(), std::max(split, secondAt > guard ? secondAt - guard : 0));
            std::vector<float> recL(rec.begin(), rec.begin() + static_cast<std::ptrdiff_t>(splitL));
            std::vector<float> recR(rec.begin() + static_cast<std::ptrdiff_t>(split), rec.end());
            humStep(recL, origin, humA);
            humStep(recR, origin + split, humB);
            cfg.humRms = humIn(recL, sweepAt);
            MeasureResult rl = mgr.analyzeRecording(cfg, kRate, recL, progress);
            if (!rl.success) {
                postAnalysisError(rl, "Bal csatorna: ");
                return;
            }
            MeasureConfig cr = cfg;
            cr.noiseRms = 0.0f;   // a jobb szakasz elején a bal lecsengése szól: a zajszint a bal elejéről már ismert
            MeasureResult rr = mgr.analyzeRecording(cr, kRate, recR, progress);
            if (!rr.success) {
                postAnalysisError(rr, "Jobb csatorna: ");
                return;
            }
            if (!inPlace(rl, sweepAt) || !inPlace(rr, secondAt - split)) return;
            addHumBands(pt, recL, humLinesA);
            addHumBands(pt, recR, humLinesB);
            // Érkezési különbség: a jobb a fájlban (secondStart − sweepStart) mintával később indult, mint a bal
            const double arrL = rl.measuredDelayMs;
            const double arrR = rr.measuredDelayMs + (static_cast<double>(split) - static_cast<double>(secondStart - sweepStart)) * 1000.0 / kRate;
            pt.lr = LrCompare{ true, arrR - arrL, rl.invertedPolarity != rr.invertedPolarity };
            // A bal–jobb relatív szintkülönbséget megőrizzük a tárolt pontban, hogy többpontos átlag után
            // pontosan kiszámítható legyen a lr_level_diff_db, és az egyes csatornák külön normalizálhatók legyenek.
            const float commonMid = 0.5f * (rl.midbandLevelDb + rr.midbandLevelDb);
            const float offL = rl.midbandLevelDb - commonMid;
            const float offR = rr.midbandLevelDb - commonMid;
            pt.rawLeft = std::move(rl.rawResponse);
            pt.rawRight = std::move(rr.rawResponse);
            for (auto& p : pt.rawLeft) p.magDb += offL;
            for (auto& p : pt.rawRight) p.magDb += offR;
            // Bal + jobb egyesítése teljesítményátlaggal (energiában)
            pt.rawResponse = powerAveragePositions({ pt.rawLeft, pt.rawRight });
            addNoise(pt, commonMid);
            pt.snrDb = std::min(rl.snrDb, rr.snrDb);
            pt.peakLevelDbfs = std::max(rl.peakLevelDbfs, rr.peakLevelDbfs);
            if (cfg.keepIr) {
                const double sec = static_cast<double>(cfg.durationSec);
                if (!rl.longIr.empty()) pt.irs.push_back({ "left", std::move(rl.longIr), rl.longIrPeak, sec, rl.longIrPre });
                if (!rr.longIr.empty()) pt.irs.push_back({ "right", std::move(rr.longIr), rr.longIrPeak, sec, rr.longIrPre });
                // S5-2: polaritás-ellenőrzés a pont saját párosából (a mérés munkaszálán, egyszer; az újraszámolás másolja)
                if (pt.irs.size() == 2) pt.lrBass = lrBassCheck(pt.irs[0], pt.irs[1], pt.lr, cfg.micCal);
            }
        }

        pt.hum = aux.hum;
        pt.humBands = mergeGuards(std::move(pt.humBands));

        if (verify) {
            pt.chainPreampDb = chainPreamp;
            pt.chain = chainSnap.value_or(ChainEq{});
            pt.hasChain = chainSnap.has_value();
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                if (!append) {
                    // U2: megváltozott lánccal új kör kezdődik (az eddigi a körök közé kerül); ugyanazzal a lánccal
                    // az ismételt mérés a kör pontjait cseréli (törölt pontsornál a legutóbbi lezárt kört)
                    // K30: a telefonos kör nem számít körnek (nincs belőle finomítás, és a maradéka sem vethető össze).
                    // Ugyanígy az a kör sem, amelyben bekapcsolt Convolverrel mért pont van (hasChain = false)
                    const bool eqRound = std::all_of(verifyPoints_.begin(), verifyPoints_.end(), [](const StoredPoint& p) { return p.hasChain; });
                    if (!verifyPoints_.empty() && eqRound && !anyPhonePoint(verifyPoints_)) {
                        if (!sameRound(verifyPoints_.back(), pt.hasChain, pt.chain))
                            verifyHistory_.push_back(summarizeVerify(verifyPoints_));
                    } else if (!verifyHistory_.empty() &&
                               sameRound(verifyHistory_.back().hasChain, verifyHistory_.back().chain, pt.hasChain, pt.chain)) {
                        verifyHistory_.pop_back();
                    }
                    verifyPoints_.clear();
                }
                pt.id = nextPointId_++;
                pt.added = !verifyPoints_.empty();
                verifyPoints_.push_back(std::move(pt));
                lastAux_ = aux;
                // F0a: az ellenőrző pontoknál is legfeljebb kMaxIrPoints IR marad (külön korlát, hogy az ellenőrzés ne
                // vegye el a korrekció nélküli pontok IR-jét). Az ir_dropped_point_id csak a korrekció nélküli
                // pontokról szól (a felület a points listában keresi), ezért ezt nem jelentjük benne.
                dropOldestIrs(verifyPoints_, kMaxIrPoints);
            }
            // Megnyitott tárbeli mérés frissítése ellenőrző pont hozzáadása után
            std::string arcId;
            MeasState arcSnap;
            if (persist_ && archive_) {
                std::lock_guard<std::mutex> lk(pointsMu_);
                if (!currentArchiveId_.empty() && !points_.empty()) {
                    arcId = currentArchiveId_;
                    arcSnap = snapshotStateLocked(requested);
                }
            }
            // Az eredmény a korrekció nélküli pontokból újraszámolt teljes eredmény (recomputed: true) és a verify_*
            // mezők. Ha közben a korrekció nélküli pontok elfogytak, nincs mihez viszonyítani.
            if (persist_) persist_->announce();
            if (!recomputeAndPost(cfg, true, progress, true))
                postError("analysis", "NO_POINTS", "Az ellenőrző méréshez nincs korrekció nélküli mérési pont.");
            if (!arcId.empty()) scheduleArchiveUpdate(arcId, std::move(arcSnap));
            savePoints(requested);
            return;
        }
        MeasState prevForArchive;
        bool needAutoSave = false;
        std::string arcUpdateId;
        MeasState arcUpdateSnap;
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (!append) {
                if (!points_.empty() && persist_ && archive_) {
                    prevForArchive = snapshotStateLocked(hasLastSavedCfg_ ? lastSavedCfg_ : requested);
                    needAutoSave = true;
                }
                points_.clear();
                verifyPoints_.clear();   // U1: új korrekció nélküli mérés: a régi ellenőrzés már nem rá vonatkozik
                verifyHistory_.clear();  // U2: a körök is újrakezdődnek
                currentArchiveId_.clear();
            }
            pt.id = nextPointId_++;
            pt.added = !points_.empty();
            points_.push_back(std::move(pt));
            irDroppedPointId_ = dropOldestIrs(points_, kMaxIrPoints);
            lastAux_ = aux;
            if (append && !currentArchiveId_.empty() && persist_ && archive_) {
                arcUpdateId = currentArchiveId_;
                arcUpdateSnap = snapshotStateLocked(requested);
            }
        }
        // N8: az eredmény előbb megy ki, a mentés utána: lassú lemez nem késlelteti
        if (persist_) persist_->announce();
        recomputeAndPost(cfg, false, progress);
        if (needAutoSave) scheduleArchiveAutoSave(std::move(prevForArchive));
        if (!arcUpdateId.empty()) scheduleArchiveUpdate(arcUpdateId, std::move(arcUpdateSnap));
        savePoints(requested);
    }

    /**
     * 2.1 mélynyomó-illesztés L2 (A út): egy mérési lépés végrehajtása ("mains" | "sub" | "together_0" | "together_180").
     * A szintkorlát (−6 dBFS), a háttérzaj-mérés, a késésigazítás és a MeasureBypass::Full (mélyvágás ki, utána vissza)
     * a mai szabályok szerint fut. A normál szobakorrekciós pontokat (points_) nem módosítja.
     */
    void runSubAlignMeasurement(MeasureConfig cfg, const std::string& device, const SubAlignEnv& env,
                                const std::string& role) {
        const bool isMains = role == "mains";
        const bool isSub = role == "sub";
        const bool both = isMains;
        const bool sum = !isMains;

        const float sweepAmp = static_cast<float>(std::pow(10.0, std::clamp(cfg.levelDb, -60.0f, -6.0f) / 20.0));
        const float amp = sweepAmp * (sum ? kSumAttenuation : 1.0f);
        const auto sweep = generateLogSweep(cfg.startFreq, cfg.endFreq, cfg.durationSec, kRate, amp);

        const double tailSec = std::clamp(static_cast<double>(cfg.tailSec), kTailSec, kMaxTailSec);
        const size_t warmNoise = d_.warmup ? kWarmupFrames : 0;
        const size_t warm = d_.warmup ? kWarmupFrames + kWarmupGapFrames : 0;
        const size_t lead = static_cast<size_t>(kLeadSec * kRate);
        const bool remote = RemoteMicHub::isRemoteInput(device);
        if (remote) {
            postError("microphone", "NO_INPUT_DEVICE", "A 2.1 illesztés ebben a lépésben helyi mikrofonnal mér.");
            return;
        }
        const size_t sweepStart = warm + lead;
        const size_t gap = static_cast<size_t>(kGapSec * kRate);
        const size_t splitOff = gap / 2;
        const size_t secondStart = sweepStart + sweep.size() + gap;
        const size_t signalEnd = both ? secondStart + sweep.size() : sweepStart + sweep.size();
        const size_t tailFrames = static_cast<size_t>(tailSec * kRate);

        // "sub" (10–300 Hz fő sweep) után egy rövid, −6 dB-rel halkabb 300–3000 Hz némítás-ellenőrző próba a
        // checkIsolation középsávjához (300–3000 Hz): a mélynyomót nem terheli, a bekapcsolva maradt hangfalat lebuktatja.
        constexpr float kProbeF1 = 300.0f;
        constexpr float kProbeF2 = 3000.0f;
        constexpr float kProbeDurSec = 0.4f;
        constexpr double kProbeTailSec = 0.25;
        std::vector<float> probeSweep;
        size_t probeStart = 0;
        size_t probeEnd = 0;
        if (isSub) {
            probeSweep = generateLogSweep(kProbeF1, kProbeF2, kProbeDurSec, kRate, amp * 0.5f);
            probeStart = signalEnd + tailFrames;
            probeEnd = probeStart + probeSweep.size() + static_cast<size_t>(kProbeTailSec * kRate);
        }

        const size_t contentEnd = isSub ? probeEnd : (signalEnd + tailFrames);
        const size_t total = contentEnd + static_cast<size_t>(3.0 * kRate);
        std::vector<float> st(total * 2, 0.0f);

        std::vector<float> warmRef;
        if (warmNoise > 0) {
            double ss = 0.0;
            for (float v : sweep) ss += static_cast<double>(v) * v;
            const double sweepRms = sweep.empty() ? 0.0 : std::sqrt(ss / static_cast<double>(sweep.size()));
            const auto wn = warmupNoise(warmNoise, kWarmupFadeFrames, sweepRms * std::pow(10.0, kWarmupRelDb / 20.0), amp);
            for (size_t i = 0; i < warmNoise; ++i) {
                st[i * 2] = wn[i];
                st[i * 2 + 1] = wn[i];
            }
            warmRef = wn;
        }
        for (size_t i = 0; i < sweep.size(); ++i) {
            if (both) {
                st[(sweepStart + i) * 2] = sweep[i];
                st[(secondStart + i) * 2 + 1] = sweep[i];
            } else {
                st[(sweepStart + i) * 2] = sweep[i];
                st[(sweepStart + i) * 2 + 1] = sweep[i];
            }
        }
        if (isSub) {
            for (size_t i = 0; i < probeSweep.size(); ++i) {
                st[(probeStart + i) * 2] = probeSweep[i];
                st[(probeStart + i) * 2 + 1] = probeSweep[i];
            }
        }

        TempWavGuard wavGuard = createTempWav("subalign-jel", st, kRate);
        if (wavGuard.empty()) {
            postError("preparing", "TEMP_FILE", "Az ideiglenes mérőjel-fájl nem írható.");
            return;
        }
        const std::string& wav = wavGuard.path;

        const double evalSec = static_cast<double>(contentEnd) / kRate;
        const double recordSec = evalSec;
        std::vector<float> rec;
        size_t atPlay = 0;
        std::string step;
        const bool align = !warmRef.empty();
        const size_t delayWin = static_cast<size_t>(kMaxStartDelaySec * kRate) + warmRef.size();
        start_delay::Hit delay;
        bool delayTried = false;
        double extraSec = 0.0;
        float prMax = 0.0f;
        LiveRec live;
        const bool ok = playAndRecord(device, wav, recordSec, [&](double el, float peak) {
            if (align && !delayTried && live.frames() >= delayWin) {
                delayTried = true;
                const auto part = live.mic->snapshot(live.atPlay, delayWin);
                if (part.size() == delayWin) delay = measureStartDelay(warmRef, part, 0);
                extraSec = delay.ok ? std::min(kMaxExtraRecSec, static_cast<double>(delay.samples) / kRate) : kMaxExtraRecSec;
            }
            const float pr = prMax = std::max(prMax, static_cast<float>(std::min(1.0, el / (recordSec + extraSec))));
            std::ostringstream o;
            o << "{\"type\":\"measurement_progress\",\"step_id\":\"sweep_playback\",\"progress\":" << (0.05f + 0.4f * pr)
              << ",\"level_db\":" << peakDbfs(peak) << ",\"status\":" << jsonStr("Mérőjel lejátszása és felvétele...") << "}";
            post(o.str());
            if (el < recordSec) return true;
            return align && el < recordSec + kMaxExtraRecSec && (!delayTried || live.sec() < recordSec + extraSec);
        }, rec, atPlay, step, 450, MeasureBypass::Full, nullptr, nullptr, &live);
        std::error_code ec;
        std::filesystem::remove(wav, ec);
        if (!ok) return;

        const bool delayLost = align && [&] {
            if (!delay.ok) delay = measureStartDelay(warmRef, rec, atPlay);
            if (!delay.ok) {
                const auto inv = generateInverseFilter(cfg.startFreq, cfg.endFreq, cfg.durationSec, kRate, amp);
                delay = start_delay::findSweepDelay(rec, atPlay, inv, sweepStart, both ? secondStart - sweepStart : 0, kRate);
            }
            return !delay.ok;
        }();
        if (align && !delayLost) {
            atPlay += delay.samples;
            if (delay.samples > static_cast<size_t>(kMaxStartDelaySec * kRate) ||
                atPlay + signalEnd + static_cast<size_t>(kMinDecaySec * kRate) > rec.size()) {
                postError("analysis", "NO_SIGNAL", "A mérőjel túl későn ért a mikrofonhoz, a vége lemaradt a felvételről. Mérj újra.");
                return;
            }
            rec.resize(std::min(rec.size(), atPlay + static_cast<size_t>((evalSec + kEvalSlackSec) * kRate)));
        }

        // Háttérzaj mérése a sweep előtti csendből
        const size_t noiseEnd = atPlay + sweepStart;
        const size_t nn = std::min(noiseEnd, rec.size());
        const size_t noiseWin = static_cast<size_t>(kNoiseWindowSec * kRate);
        const size_t nStart = nn > noiseWin ? (nn - noiseWin) : 0;
        const size_t nCount = nn - nStart;
        if (nCount > 0) {
            double mean = 0.0;
            for (size_t i = nStart; i < nn; ++i) mean += rec[i];
            mean /= static_cast<double>(nCount);
            double ns = 0.0;
            for (size_t i = nStart; i < nn; ++i) {
                const double d = static_cast<double>(rec[i]) - mean;
                ns += d * d;
            }
            cfg.noiseRms = static_cast<float>(std::sqrt(ns / static_cast<double>(nCount)));
        } else {
            cfg.noiseRms = 0.0f;
        }
        cfg.durationSec = static_cast<float>(sweep.size()) / kRate;

        const size_t originInFile = d_.warmup ? kWarmupFrames + kWarmupGapFrames / 2 : 0;
        const size_t origin = std::min(rec.size(), atPlay + originInFile);
        rec.erase(rec.begin(), rec.begin() + static_cast<std::ptrdiff_t>(origin));
        const size_t sweepAt = sweepStart - originInFile;

        MeasurementManager mgr;
        auto progress = [&](const std::string& s, float p, const std::string& txt) {
            std::ostringstream o;
            o << "{\"type\":\"measurement_progress\",\"step_id\":" << jsonStr(s) << ",\"progress\":" << (0.45f + 0.5f * p)
              << ",\"status\":" << jsonStr(txt) << "}";
            post(o.str());
        };

        if (delayLost) {
            const MeasureResult res = mgr.analyzeRecording(cfg, kRate, rec, progress);
            if (!res.success && !res.errorCode.empty()) postAnalysisError(res);
            else postError("analysis", "NO_SIGNAL", "A felvételben nem található a mérőjel.");
            return;
        }

        auto fmtNum = [](std::ostringstream& o, double v, int prec) {
            if (!std::isfinite(v)) { o << "null"; return; }
            char b[48];
            std::snprintf(b, sizeof(b), "%.*f", prec, v);
            o << b;
        };
        // A generateInverseFilter az impulzus csúcsát (a teljes Nyquist-sáv integrálját) normálja 1-re, ezért a
        // sávon belüli abszolút FFT-szint (fs/2)/(f2-f1) tényezővel magasabb. Ezt levonva bármely (f1, f2) sweep
        // (10–20000 Hz, 10–300 Hz, 300–3000 Hz) közös, egzakt abszolút dB skálán van.
        auto sweepBwCorrDb = [](double f1, double f2) {
            return 20.0 * std::log10((0.5 * static_cast<double>(kRate)) / std::max(1.0, f2 - f1));
        };

        if (isMains) {
            const size_t split = std::min(rec.size(), sweepAt + sweep.size() + splitOff);
            const size_t secondAt = sweepAt + sweep.size() + gap;
            const size_t guard = static_cast<size_t>(kSplitGuardSec * kRate);
            const size_t splitL = std::min(rec.size(), std::max(split, secondAt > guard ? secondAt - guard : 0));
            std::vector<float> recL(rec.begin(), rec.begin() + static_cast<std::ptrdiff_t>(splitL));
            std::vector<float> recR(rec.begin() + static_cast<std::ptrdiff_t>(split), rec.end());
            MeasureResult rl = mgr.analyzeRecording(cfg, kRate, recL, progress);
            if (!rl.success) { postAnalysisError(rl, "Bal csatorna: "); return; }
            MeasureConfig cr = cfg;
            cr.noiseRms = 0.0f;
            MeasureResult rr = mgr.analyzeRecording(cr, kRate, recR, progress);
            if (!rr.success) { postAnalysisError(rr, "Jobb csatorna: "); return; }

            // Abszolút (normalizálás előtti) dB görbék megőrzése a hangfal + mélynyomó közös skálájához
            const double bwCorr = sweepBwCorrDb(cfg.startFreq, cfg.endFreq);
            const float commonMid = 0.5f * (rl.midbandLevelDb + rr.midbandLevelDb);
            const float offL = rl.midbandLevelDb - commonMid;
            const float offR = rr.midbandLevelDb - commonMid;
            std::vector<FreqPoint> rawL = std::move(rl.rawResponse);
            std::vector<FreqPoint> rawR = std::move(rr.rawResponse);
            for (auto& p : rawL) p.magDb += offL;
            for (auto& p : rawR) p.magDb += offR;
            const std::vector<FreqPoint> rawAvg = powerAveragePositions({ rawL, rawR });

            SubAlignRecording sr;
            sr.valid = true;
            sr.env = env;
            sr.snrDb = std::min(rl.snrDb, rr.snrDb);
            sr.peakDb = std::max(rl.peakLevelDbfs, rr.peakLevelDbfs);
            sr.freq.reserve(rawAvg.size());
            sr.magDb.reserve(rawAvg.size());
            sr.leftMagDb.reserve(rawAvg.size());
            sr.rightMagDb.reserve(rawAvg.size());
            for (size_t i = 0; i < rawAvg.size(); ++i) {
                sr.freq.push_back(static_cast<double>(rawAvg[i].freq));
                sr.magDb.push_back(static_cast<double>(rawAvg[i].magDb) + static_cast<double>(commonMid) - bwCorr);
                sr.leftMagDb.push_back(static_cast<double>(i < rawL.size() ? rawL[i].magDb : rawAvg[i].magDb) + static_cast<double>(commonMid) - bwCorr);
                sr.rightMagDb.push_back(static_cast<double>(i < rawR.size() ? rawR[i].magDb : rawAvg[i].magDb) + static_cast<double>(commonMid) - bwCorr);
            }
            const SpeakerCutoffResult cut = estimateSpeakerLowCutoff(sr.freq, sr.leftMagDb, sr.rightMagDb);
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                subAlignMains_ = std::move(sr);
                subAlignSub_ = {};
                subAlignTogether0_ = {};
                subAlignTogether180_ = {};
            }
            std::ostringstream o;
            o << "{\"type\":\"sub_align_measured\",\"role\":\"mains\",\"ok\":true,\"snr_db\":";
            fmtNum(o, std::min(rl.snrDb, rr.snrDb), 1);
            o << ",\"peak_db\":";
            fmtNum(o, std::max(rl.peakLevelDbfs, rr.peakLevelDbfs), 1);
            if (cut.ok) {
                o << ",\"speaker_low_cutoff_hz\":";
                fmtNum(o, cut.lowCutoffHz, 1);
                o << ",\"speaker_slope_db_per_oct\":";
                fmtNum(o, cut.slopeDbPerOct, 1);
                o << ",\"speaker_steep_rolloff\":" << (cut.steepRolloff ? "true" : "false");
            }
            o << '}';
            post(o.str());
            return;
        }

        if (isSub) {
            SubAlignRecording mainsCopy;
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                mainsCopy = subAlignMains_;
            }
            if (!mainsCopy.valid) {
                postError("sub_align_isolation", "NO_POINTS", "Előbb a hangfalak mérése szükséges.");
                return;
            }
            if (!env.sameAs(mainsCopy.env)) {
                postError("sub_align_isolation", "ENV_CHANGED", "A kimenet, a mintavétel vagy a mikrofon megváltozott.");
                return;
            }

            // A lemaradt némítás-próba üres sávot adna, vagyis tévesen „a hangfalak némák” eredményt
            if (rec.size() < probeStart - originInFile + probeSweep.size()) {
                postError("analysis", "NO_SIGNAL", "A felvétel vége lemaradt. Mérj újra.");
                return;
            }

            // Fő 10–300 Hz szakasz elválasztása a 300–3000 Hz némítás-ellenőrző próbától
            const size_t mainEnd = std::min(rec.size(), probeStart - originInFile);
            std::vector<float> recMain(rec.begin(), rec.begin() + static_cast<std::ptrdiff_t>(mainEnd));
            MeasureResult res = mgr.analyzeRecording(cfg, kRate, recMain, progress);
            if (!res.success) { postAnalysisError(res); return; }

            // Abszolút 20–300 Hz válasz visszaállítása (sávszélesség-korrekcióval a közös skálára)
            const float mainBwCorr = static_cast<float>(sweepBwCorrDb(cfg.startFreq, cfg.endFreq));
            std::vector<FreqPoint> mainAbs = res.rawResponse;
            for (auto& p : mainAbs) p.magDb += res.midbandLevelDb - mainBwCorr;

            // 300–3000 Hz némítás-próba dekonvolúciója (azonos abszolút skálán)
            const float probeBwCorr = static_cast<float>(sweepBwCorrDb(kProbeF1, kProbeF2));
            std::vector<FreqPoint> probeAbs;
            const size_t probeAt = probeStart - originInFile;
            if (probeAt < rec.size()) {
                std::vector<float> recProbe(rec.begin() + static_cast<std::ptrdiff_t>(probeAt), rec.end());
                double pMean = 0.0;
                for (float v : recProbe) pMean += v;
                if (!recProbe.empty()) pMean /= static_cast<double>(recProbe.size());
                for (float& v : recProbe) v = static_cast<float>(static_cast<double>(v) - pMean);

                const auto probeInv = generateInverseFilter(kProbeF1, kProbeF2, kProbeDurSec, kRate, sweepAmp * 0.5f);
                const FarinaResult pRes = farinaDeconvolve(recProbe, probeInv, kRate, 5.0, 150.0, false);
                if (pRes.ok) {
                    probeAbs = calculateFrequencyResponse(pRes.ir, kRate, 240);
                    if (!cfg.micCal.empty()) applyMicCalibration(probeAbs, cfg.micCal);
                    for (auto& p : probeAbs) p.magDb -= probeBwCorr;
                }
            }

            // Közös rácsra illesztés (mainsCopy.freq) a checkIsolation-höz és az elemzéshez
            std::vector<double> subOnMains(mainsCopy.freq.size(), -120.0);
            for (size_t i = 0; i < mainsCopy.freq.size(); ++i) {
                const float f = static_cast<float>(mainsCopy.freq[i]);
                if (f <= 300.0f && !mainAbs.empty()) {
                    subOnMains[i] = static_cast<double>(interpDb(mainAbs, f));
                } else if (f > 300.0f && !probeAbs.empty()) {
                    subOnMains[i] = static_cast<double>(interpDb(probeAbs, f));
                }
            }

            const IsolationCheckResult iso = checkIsolation(mainsCopy.freq, mainsCopy.magDb, mainsCopy.snrDb,
                                                            subOnMains, static_cast<double>(res.snrDb));
            if (!iso.ok) {
                std::ostringstream extra;
                extra << ",\"mid_drop_db\":"; fmtNum(extra, iso.midDropDb, 2);
                extra << ",\"deep_bass_diff_db\":"; fmtNum(extra, iso.deepBassDiffDb, 2);
                extra << ",\"mains_snr_db\":"; fmtNum(extra, iso.mainsSnrDb, 1);
                extra << ",\"sub_snr_db\":"; fmtNum(extra, iso.subSnrDb, 1);
                postError("sub_align_isolation", isolationStatusName(iso.status), "", extra.str());
                return;
            }

            SubAlignRecording sr;
            sr.valid = true;
            sr.env = env;
            sr.snrDb = static_cast<double>(res.snrDb);
            sr.peakDb = static_cast<double>(res.peakLevelDbfs);
            sr.freq = mainsCopy.freq;
            sr.magDb = std::move(subOnMains);
            {
                std::lock_guard<std::mutex> lk(pointsMu_);
                subAlignSub_ = std::move(sr);
            }
            std::ostringstream o;
            o << "{\"type\":\"sub_align_measured\",\"role\":\"sub\",\"ok\":true,\"isolation\":\"ok\",\"snr_db\":";
            fmtNum(o, res.snrDb, 1);
            o << ",\"peak_db\":"; fmtNum(o, res.peakLevelDbfs, 1);
            o << ",\"mid_drop_db\":"; fmtNum(o, iso.midDropDb, 2);
            o << ",\"deep_bass_diff_db\":"; fmtNum(o, iso.deepBassDiffDb, 2);
            o << '}';
            post(o.str());
            return;
        }

        // together_0 / together_180: együtt mért felvétel (sum, 10–20000 Hz)
        MeasureResult res = mgr.analyzeRecording(cfg, kRate, rec, progress);
        if (!res.success) { postAnalysisError(res); return; }

        const double togBwCorr = sweepBwCorrDb(cfg.startFreq, cfg.endFreq);
        SubAlignRecording sr;
        sr.valid = true;
        sr.env = env;
        sr.snrDb = static_cast<double>(res.snrDb);
        sr.peakDb = static_cast<double>(res.peakLevelDbfs);
        sr.freq.reserve(res.rawResponse.size());
        sr.magDb.reserve(res.rawResponse.size());
        for (const auto& p : res.rawResponse) {
            sr.freq.push_back(static_cast<double>(p.freq));
            sr.magDb.push_back(static_cast<double>(p.magDb) + static_cast<double>(res.midbandLevelDb) - togBwCorr);
        }
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (role == "together_0") subAlignTogether0_ = std::move(sr);
            else subAlignTogether180_ = std::move(sr);
        }
        std::ostringstream o;
        o << "{\"type\":\"sub_align_measured\",\"role\":" << jsonStr(role) << ",\"ok\":true,\"snr_db\":";
        fmtNum(o, res.snrDb, 1);
        o << ",\"peak_db\":"; fmtNum(o, res.peakLevelDbfs, 1);
        o << '}';
        post(o.str());
    }

    /** S5-2: a bal és a jobb IR közös időalapú párosának polaritás-ellenőrzése; hibánál valid = false (nincs mező). */
    static LrBassCheck lrBassCheck(const StoredIr& l, const StoredIr& r, const LrCompare& lr,
                                   const std::vector<FreqPoint>& micCal) {
        LrBassCheck out;
        const BassPair p = computeBassPair(l.ir, l.peak, r.ir, r.peak, lr.delayMs, kRate, micCal);
        if (!p.ok) return out;
        const LrPolarityCheck c = checkLrPolarity(p.freq, p.hL, p.hR, lr.polarityDiffers);
        if (!c.ok) return out;
        out.valid = true;
        out.jNormal = c.jNormal;
        out.jInverted = c.jInverted;
        out.level = c.level;
        return out;
    }

    /** U2: ugyanaz a kör-e (a lánc EQ-ja ugyanaz; ismeretlen láncnál nincs kör-nyilvántartás: mindig ugyanaz). */
    static bool sameRound(bool hasA, const ChainEq& a, bool hasB, const ChainEq& b) {
        if (!hasA || !hasB) return hasA == hasB;
        return sameChainEq(a, b);
    }
    static bool sameRound(const StoredPoint& p, bool hasB, const ChainEq& b) { return sameRound(p.hasChain, p.chain, hasB, b); }

    /** U2: egy lezárt ellenőrző pontsor összefoglalója (a lánc és a pontok simítatlan teljesítményátlaga). */
    static VerifySet summarizeVerify(const std::vector<StoredPoint>& vp) {
        VerifySet s;
        if (vp.empty()) return s;
        s.chain = vp.back().chain;
        s.hasChain = vp.back().hasChain;
        std::vector<std::vector<FreqPoint>> raw, rl, rr;
        for (const auto& p : vp) {
            raw.push_back(p.rawResponse);
            if (!p.rawLeft.empty() && !p.rawRight.empty()) {
                rl.push_back(p.rawLeft);
                rr.push_back(p.rawRight);
            }
        }
        s.raw = powerAveragePositions(raw);
        if (rl.size() == vp.size()) {
            s.rawL = powerAveragePositions(rl);
            s.rawR = powerAveragePositions(rr);
            s.ptsL = std::move(rl);
            s.ptsR = std::move(rr);
        }
        s.pts = std::move(raw);
        return s;
    }

    /**
     * A tárolt pontok simítása, teljesítményátlagolása, 0 dB-re igazítása és kiértékelése (finalize).
     * repeat (N8): a legutóbbi eredmény megismétlése annak a beállításával (a cfg-t nem használja).
     */
    bool recomputeAndPost(const MeasureConfig& reqCfg, bool isRecompute,
                          MeasurementManager::ProgressCallback progress, bool fromVerify = false, bool repeat = false) {
        std::lock_guard<std::mutex> rl(resultMu_);
        const MeasureConfig cfg = repeat ? lastResultCfg_ : reqCfg;
        std::vector<StoredPoint> pts;
        std::vector<StoredPoint> vpts;   // U1: az ellenőrző pontok másolata (üres: nincs verify_* mező)
        std::vector<VerifySet> hist;     // U2: a korábbi ellenőrző körök
        int irDropped = 0;
        MeasAux aux;                     // S3 L3: a legutóbbi mérés mikrofonállapota és brummja
        std::string archiveId;           // M1: ha a tárban lévő mérést nézzük
        {
            std::lock_guard<std::mutex> lk(pointsMu_);
            if (points_.empty()) return false;
            hist = verifyHistory_;
            vpts.reserve(verifyPoints_.size());
            for (const auto& p : verifyPoints_) vpts.push_back(withoutIrs(p));
            pts.reserve(points_.size());
            for (const auto& p : points_) pts.push_back(withoutIrs(p));
            irDropped = irDroppedPointId_;
            irDroppedPointId_ = 0;
            aux = lastAux_;
            archiveId = currentArchiveId_;
            resultPosted_ = true;
        }
        lastResultCfg_ = cfg;

        std::vector<std::vector<FreqPoint>> smoothedAll, rawAll;
        std::vector<std::vector<FreqPoint>> smoothedL, smoothedR, rawL, rawR;
        smoothedAll.reserve(pts.size());
        rawAll.reserve(pts.size());
        float minSnr = pts[0].snrDb;
        float maxPeak = pts[0].peakLevelDbfs;
        bool allHaveLr = true;
        double sumLrDelay = 0.0;
        bool anyPolarityDiff = false;

        for (const auto& pt : pts) {
            rawAll.push_back(pt.rawResponse);
            smoothedAll.push_back(smoothSpectrum(pt.rawResponse, cfg.smoothingFraction));
            if (!pt.rawLeft.empty() && !pt.rawRight.empty()) {
                rawL.push_back(pt.rawLeft);
                rawR.push_back(pt.rawRight);
                smoothedL.push_back(smoothSpectrum(pt.rawLeft, cfg.smoothingFraction));
                smoothedR.push_back(smoothSpectrum(pt.rawRight, cfg.smoothingFraction));
            }
            minSnr = std::min(minSnr, pt.snrDb);
            maxPeak = std::max(maxPeak, pt.peakLevelDbfs);
            if (pt.lr.valid) {
                sumLrDelay += pt.lr.delayMs;
                anyPolarityDiff = anyPolarityDiff || pt.lr.polarityDiffers;
            } else {
                allHaveLr = false;
            }
        }

        MeasureResult avg;
        avg.smoothedResponse = powerAveragePositions(smoothedAll);
        // A pontok simítatlan görbéinek teljesítményátlaga; ugyanazzal a refDb-vel igazítjuk, mint a simítottat,
        // ezért cfg.smoothingFraction-nel simítva a measured_dbs görbét adja.
        avg.rawResponse = powerAveragePositions(rawAll);
        avg.snrDb = minSnr;
        avg.peakLevelDbfs = maxPeak;

        // A 300 Hz – 3 kHz középtartomány 0 dB-re igazítása (többpontos átlag után is pontos)
        const float refDb = midbandMeanDb(avg.smoothedResponse);
        for (auto& p : avg.smoothedResponse) p.magDb -= refDb;
        for (auto& p : avg.rawResponse) p.magDb -= refDb;

        MeasureResult avgL, avgR;
        const MeasureResult* pL = nullptr;
        const MeasureResult* pR = nullptr;
        float lrLevelDiffDb = 0.0f;
        if (smoothedL.size() == pts.size() && smoothedR.size() == pts.size()) {
            avgL.smoothedResponse = powerAveragePositions(smoothedL);
            avgR.smoothedResponse = powerAveragePositions(smoothedR);
            avgL.rawResponse = powerAveragePositions(rawL);
            avgR.rawResponse = powerAveragePositions(rawR);
            avgL.snrDb = minSnr;
            avgL.peakLevelDbfs = maxPeak;
            avgR.snrDb = minSnr;
            avgR.peakLevelDbfs = maxPeak;
            // Csatornánkénti normalizálás a saját 300 Hz – 3 kHz átlaghoz, hogy az EQ ne egyenlítse ki a szinteltérést
            const float refL = midbandMeanDb(avgL.smoothedResponse);
            const float refR = midbandMeanDb(avgR.smoothedResponse);
            lrLevelDiffDb = refR - refL;
            for (auto& p : avgL.smoothedResponse) p.magDb -= refL;
            for (auto& p : avgR.smoothedResponse) p.magDb -= refR;
            // Csatornánkénti simítatlan átlag: ugyanaz a refL / refR levonva, így cfg.smoothingFraction-nel simítva
            // a measured_left_dbs / measured_right_dbs görbéket adja.
            for (auto& p : avgL.rawResponse) p.magDb -= refL;
            for (auto& p : avgR.rawResponse) p.magDb -= refR;
            pL = &avgL;
            pR = &avgR;
        }

        const std::vector<float> noiseDbs = noiseOnGrid(pts, avg.smoothedResponse, cfg.smoothingFraction, refDb);

        LrCompare lr{};
        const LrCompare* pLr = nullptr;
        if (allHaveLr && !pts.empty()) {
            lr.valid = true;
            lr.delayMs = sumLrDelay / static_cast<double>(pts.size());
            lr.polarityDiffers = anyPolarityDiff;
            pLr = &lr;
        }

        MeasurementManager mgr;
        MeasureConfig effCfg = cfg;
        if (effCfg.channel.empty()) effCfg.channel = pts.back().channel;
        // S1: a "room_preserve" cél a korrekció nélküli pontokból jön (pts), soha nem az ellenőrző mérésből, ezért a
        // finomító kör és az újraszámolás ugyanazt a célt látja. A két csatorna és az átlag célja közös.
        std::vector<FreqPoint> preserveRef;
        if (isPreserveTarget(effCfg)) preserveRef = preserveReference(pts);
        const EqGuard guard = humGuard({ &pts }, effCfg.smoothingFraction);
        mgr.finalize(effCfg, avg, progress, &preserveRef, &guard);
        if (pL && pR) {
            mgr.finalize(effCfg, avgL, nullptr, &preserveRef, &guard);
            mgr.finalize(effCfg, avgR, nullptr, &preserveRef, &guard);
            // Közös előerősítés a két csatornára: a kettő közül a negatívabb, hogy az L/R egyensúly ne tolódjon el
            avg.recommendedPreampDb = std::min(avgL.recommendedPreampDb, avgR.recommendedPreampDb);
        }
        if (anyPhonePoint(pts)) {
            withoutSuggestion(avg);
            withoutSuggestion(avgL);
            withoutSuggestion(avgR);
        }
        // S5-2: a polaritás-ellenőrzés egyetlen helyről (a pontsor első pontjáról) szól, több pontot nem von össze.
        // Ellenőrző mérés eredményében az első ellenőrző ponté: az szólt a bekapcsolt lánccal (a szoftveres fordítással).
        LrBassCheck lrBass;
        if (!fromVerify) lrBass = pts.front().lrBass;
        else if (!vpts.empty()) lrBass = vpts.front().lrBass;

        VerifyBlock vb;
        const bool hasVerify = !vpts.empty();
        if (hasVerify) {
            vb = evaluateVerify(effCfg, avg, pL, pR, std::move(vpts), hist, pts);
            vb.fromVerifyMeasurement = fromVerify;
            if (!vb.humOnlyHere.empty()) {
                avg.humanSummaryHu += "\n• Az ellenőrző mérésben " + MeasurementManager::guardText(vb.humOnlyHere, true) +
                                      " brumm van: a finomítás ott nem változtat. Szüntesd meg a brummot, és ismételd meg az ellenőrzést.";
                avg.humanSummaryEn += "\n• The verification measurement contains hum " + MeasurementManager::guardText(vb.humOnlyHere, false) +
                                      ": the refinement changes nothing there. Eliminate the hum and repeat the verification.";
            }
        }
        post(resultJson(effCfg, avg, pLr, pL, pR, lrLevelDiffDb, pts, isRecompute, irDropped, hasVerify ? &vb : nullptr, &aux,
                        lrBass.valid ? &lrBass : nullptr, anyPhonePoint(pts) ? nullptr : &guard.bands, noiseDbs, archiveId));
        return true;
    }

public:
    /**
     * Brumm-védelem: kell-e a mérés brummja ellen védeni. Kivont brummnál nem. Ha a brumm állandó, a hatásbecslés a valódi
     * eltérést adja: kOfferDb alatt a felület is azt írja, hogy a görbét nem befolyásolja, így nincs mit védeni. Elvetett
     * (nem állandó) brummnál a hatásbecslés nem megbízható, és az 1/6 oktávnál szélesebb simítással kapott kis hatás sem
     * mérvadó (a simítás utólag finomítható): ilyenkor a hatássáv (hum::affectedBands) dönt.
     */
    static bool humNeedsGuard(const HumReport& h, int smoothing) {
        if (h.hz == 0 || h.removed) return false;
        const bool coarse = smoothing > 0 && smoothing < hum::kBandSmoothing;
        return h.rejected || coarse || !(h.effectDb < hum::kOfferDb);
    }

private:
    /**
     * Brumm-védelem: a pontok ki nem vont brummjának sávjai együtt. Az átlagban egyetlen brummos pont is elég, hogy a sáv
     * ne a szobáról szóljon. A hatássáv 1/6 oktávos simításhoz tartozik (hum::kBandSmoothing); a felület ennél szélesebb
     * simítása a brummot is szélesebben keni szét, ezért a sáv a két félszélesség különbségével nő.
     */
    static EqGuard humGuard(std::initializer_list<const std::vector<StoredPoint>*> lists, int smoothing) {
        EqGuard g;
        for (const auto* pts : lists) {
            for (const auto& p : *pts) {
                g.bands.insert(g.bands.end(), p.humBands.begin(), p.humBands.end());
                if (!p.humBands.empty() && p.hum.rejected) g.removable = false;
            }
        }
        if (smoothing > 0 && smoothing < hum::kBandSmoothing) {
            const float k = static_cast<float>(std::pow(2.0, 0.5 / smoothing - 0.5 / hum::kBandSmoothing));
            for (auto& b : g.bands) { b.loHz /= k; b.hiHz *= k; }
        }
        g.bands = mergeGuards(std::move(g.bands));
        return g;
    }

    /**
     * K30: a telefonos mérés csak nézhető (a telefon a mélyet és a magasat levághatja). A görbék maradnak, a javaslat
     * üres; a szöveges összefoglaló minden kliensnek megmondja, miért.
     */
    static void withoutSuggestion(MeasureResult& r) {
        r.correctionBands.clear();
        r.skippedDips.clear();
        r.recommendedPreampDb = 0.0f;
        const std::string snr = std::to_string(static_cast<int>(std::round(r.snrDb)));
        r.humanSummaryHu = "A mérés elkészült (jel-zaj viszony: " + snr +
                           " dB).\n• A telefonos mérés kísérleti, csak tájékoztató: korrekció nem készül belőle.";
        r.humanSummaryEn = "Measurement complete (signal-to-noise ratio: " + snr +
                           " dB).\n• Phone measurement is experimental and for information only: no correction is made from it.";
    }

    /**
     * S1: a "room_preserve" cél alapgörbéje a korrekció nélküli pontokból: a pontok simítatlan teljesítményátlaga; ha
     * minden pontnak megvan a bal és a jobb görbéje, a két csatorna külön 0 dB-re igazított (300 Hz – 3 kHz) átlagának
     * közös energiaátlaga. A felület simításától független.
     */
    static std::vector<FreqPoint> preserveReference(const std::vector<StoredPoint>& pts) {
        std::vector<std::vector<FreqPoint>> all, l, r;
        for (const auto& p : pts) {
            all.push_back(p.rawResponse);
            if (p.rawLeft.empty() || p.rawRight.empty()) continue;
            l.push_back(p.rawLeft);
            r.push_back(p.rawRight);
        }
        auto normalized = [](const std::vector<std::vector<FreqPoint>>& c) {
            std::vector<FreqPoint> a = powerAveragePositions(c);
            const float ref = midbandMeanDb(smoothSpectrum(a, 6));
            for (auto& p : a) p.magDb -= ref;
            return a;
        };
        if (pts.empty() || l.size() != pts.size()) return normalized(all);
        return powerAveragePositions({ normalized(l), normalized(r) });
    }

public:
    /**
     * A mérés előtti csend zajgörbéje a mért görbe rácsán és skáláján (measurement_result "noise_dbs"): ennyi zaj van a
     * mért görbében. Ugyanúgy készül, mint a mért görbe: pontonként simítás, a pontok teljesítményátlaga, refDb levonva.
     * NaN: ott nem megbízható (túl rövid volt a csend). Üres, ha bármelyik pontnak nincs zajelemzése: a hiányos átlag
     * más pontokról szólna, mint a mért görbe.
     */
    static std::vector<float> noiseOnGrid(const std::vector<StoredPoint>& pts, const std::vector<FreqPoint>& grid, int smoothing,
                                          float refDb) {
        std::vector<std::vector<FreqPoint>> curves;
        double trustLow = 0.0;
        for (const auto& p : pts) {
            if (!p.noise.ok || p.noise.curve.size() != grid.size()) return {};
            curves.push_back(smoothSpectrum(p.noise.curve, smoothing));
            trustLow = std::max(trustLow, p.noise.trustLowHz);
        }
        const std::vector<FreqPoint> avg = powerAveragePositions(curves);
        if (avg.size() != grid.size()) return {};
        std::vector<float> out;
        out.reserve(avg.size());
        for (const auto& p : avg) out.push_back(static_cast<double>(p.freq) < trustLow ? NAN : p.magDb - refDb);
        return out;
    }

private:
    /** Teljesítményátlag és 300 Hz – 3 kHz 0 dB-re igazítás (mint a korrekció nélküli görbénél). */
    static std::vector<FreqPoint> averageNormalized(const std::vector<std::vector<FreqPoint>>& curves) {
        std::vector<FreqPoint> a = powerAveragePositions(curves);
        const float ref = midbandMeanDb(a);
        for (auto& p : a) p.magDb -= ref;
        return a;
    }

    /** A görbe átvétele a grid frekvenciáira (azonos rácsnál változatlan értékek). */
    static std::vector<FreqPoint> onGrid(const std::vector<FreqPoint>& c, const std::vector<FreqPoint>& grid) {
        std::vector<FreqPoint> out = grid;
        for (auto& p : out) { p.magDb = interpDb(c, p.freq); p.phaseDeg = 0.0f; }
        return out;
    }

    /**
     * U1: az ellenőrző pontok kiértékelése. A görbe ugyanúgy készül, mint a korrekció nélküli (pontonként
     * cfg-simítás, teljesítményátlag, 0 dB-re igazítás), és annak freqs-rácsára kerül. A maradék hiba a cél
     * (r.targetCurve) és a 1/6 oktávra simított görbe különbségének RMS-e 30–500 Hz-en (residualRmsDb), előtte
     * (a korrekció nélküli pontok) és utána (az ellenőrző pontok) ugyanazzal a módszerrel.
     */
    static VerifyBlock evaluateVerify(const MeasureConfig& cfg, const MeasureResult& r, const MeasureResult* rl,
                                      const MeasureResult* rr, std::vector<StoredPoint> vpts,
                                      const std::vector<VerifySet>& hist = {},
                                      const std::vector<StoredPoint>& basePts = {}) {
        VerifyBlock vb;
        std::vector<std::vector<FreqPoint>> sm, raw, smL, smR, rawL, rawR;
        float minSnr = vpts.front().snrDb;
        float preamp = NAN;
        for (const auto& p : vpts) {
            sm.push_back(smoothSpectrum(p.rawResponse, cfg.smoothingFraction));
            raw.push_back(p.rawResponse);
            if (!p.rawLeft.empty() && !p.rawRight.empty()) {
                smL.push_back(smoothSpectrum(p.rawLeft, cfg.smoothingFraction));
                smR.push_back(smoothSpectrum(p.rawRight, cfg.smoothingFraction));
                rawL.push_back(p.rawLeft);
                rawR.push_back(p.rawRight);
            }
            minSnr = std::min(minSnr, p.snrDb);
            if (!std::isnan(p.chainPreampDb)) preamp = std::isnan(preamp) ? p.chainPreampDb : std::min(preamp, p.chainPreampDb);
        }
        const auto& grid = r.smoothedResponse;
        vb.measured = onGrid(averageNormalized(sm), grid);
        vb.residualRms = residualRmsDb(powerAveragePositions(raw), r.targetCurve);
        // K23: részleges körnél a korrekció nélküli görbe is csak a most megmért helyekből (a k. ellenőrző hely a k.
        // korrekció nélküli mérés helye)
        const size_t nv = vpts.size();
        const bool partial = nv < basePts.size();
        auto before = [&](const std::vector<FreqPoint>& all, std::vector<FreqPoint> StoredPoint::*which) {
            if (!partial) return residualRmsDb(all, r.targetCurve);
            std::vector<std::vector<FreqPoint>> b;
            for (size_t i = 0; i < nv; ++i) b.push_back(basePts[i].*which);
            return residualRmsDb(powerAveragePositions(b), r.targetCurve);
        };
        vb.beforeResidualRms = before(r.rawResponse, &StoredPoint::rawResponse);
        if (smL.size() == vpts.size() && smR.size() == vpts.size()) {
            vb.measuredL = onGrid(averageNormalized(smL), grid);
            vb.measuredR = onGrid(averageNormalized(smR), grid);
            vb.residualRmsL = residualRmsDb(powerAveragePositions(rawL), r.targetCurve);
            vb.residualRmsR = residualRmsDb(powerAveragePositions(rawR), r.targetCurve);
            if (rl && rr) {
                vb.beforeResidualRmsL = before(rl->rawResponse, &StoredPoint::rawLeft);
                vb.beforeResidualRmsR = before(rr->rawResponse, &StoredPoint::rawRight);
            }
        }
        vb.snrDb = minSnr;
        vb.snrDropDb = r.snrDb - minSnr;
        vb.preampDb = preamp;
        vb.lowSnr = !std::isnan(preamp) && preamp < kVerifyPreampWarnDb && vb.snrDropDb >= kVerifySnrDropWarnDb;
        // K30: ha a nyers vagy az ellenőrző mérés telefonos, a görbe látszik, de nincs belőle eltérés, hangerőtanács és
        // finomítás. A verify_residual_rms_* ilyenkor nem megy ki (a felület ebből ismeri fel a telefonos kört).
        if (anyPhonePoint(vpts) || anyPhonePoint(basePts)) {
            vb.residualRms = vb.residualRmsL = vb.residualRmsR = NAN;
            vb.beforeResidualRms = vb.beforeResidualRmsL = vb.beforeResidualRmsR = NAN;
            vb.lowSnr = false;
        }
        bool allChain = true;
        for (const auto& p : vpts) allChain = allChain && p.hasChain;
        if (allChain) evaluateRefine(vb, cfg, r, rl, rr, vpts, raw, rawL, rawR, hist, basePts);
        vb.pts = std::move(vpts);
        return vb;
    }

    /**
     * U2: a finomító kör (refine_eq.hpp). A mért kör a korábbi körök száma + 1. Melyik görbe melyik láncsávokból
     * indul: közös EQ-nál az átlaggörbe (refine_bands) a közös sávokból, és ha minden pont "both", a bal és a jobb
     * görbe is (refine_bands_left / _right), mint az egy körös javaslatnál; külön bal / jobb EQ-nál "both" pontokkal a
     * bal és a jobb görbe a saját sávjaiból, egy csatornás pontokkal az átlaggörbe a mért csatorna sávjaiból. A
     * leállás mértéke az átlaggörbe maradéka (ha az átlag nem finomítható: a bal és a jobb maradék négyzetes átlaga).
     */
    static void evaluateRefine(VerifyBlock& vb, const MeasureConfig& cfg, const MeasureResult& r, const MeasureResult* rl,
                               const MeasureResult* rr, const std::vector<StoredPoint>& vpts,
                               const std::vector<std::vector<FreqPoint>>& raw,
                               const std::vector<std::vector<FreqPoint>>& rawL,
                               const std::vector<std::vector<FreqPoint>>& rawR, const std::vector<VerifySet>& hist,
                               const std::vector<StoredPoint>& basePts) {
        using ee_analyzer::EqBandPod;
        if (vpts.empty()) return;
        vb.hasRefine = true;
        vb.round = static_cast<int>(hist.size()) + 1;
        if (anyPhonePoint(vpts) || anyPhonePoint(basePts)) { vb.stop = RefineStop::NothingToRefine; return; }   // K30
        const ChainEq& chain = vpts.front().chain;
        std::string vch = vpts.front().channel;
        for (const auto& p : vpts) {
            if (!sameChainEq(p.chain, chain)) { vb.stop = RefineStop::ChainChanged; return; }
            if (p.channel != vch) vch = "mixed";
        }
        // L4: az összeg-mérés (a két hangszóró együtt) egyik EQ-görbének sem a mérése: nincs finomítás
        for (const auto& p : vpts) {
            if (p.channel == "sum") { vb.stop = RefineStop::ChannelMismatch; return; }
        }
        const bool lrAvail = rawL.size() == vpts.size() && rawR.size() == vpts.size();
        const std::vector<EqBandPod> none;
        const bool split = chain.eqOn && chain.split;
        const std::vector<EqBandPod>& eqL = chain.eqOn ? chain.bands : none;
        const std::vector<EqBandPod>& eqR = chain.eqOn ? (split ? chain.bandsR : chain.bands) : none;
        const std::vector<EqBandPod>* avgStart = nullptr;
        if (!split || vch == "left") avgStart = &eqL;
        else if (vch == "right") avgStart = &eqR;
        const bool doAvg = avgStart != nullptr;
        const bool doLr = lrAvail;
        if (!doAvg && !doLr) { vb.stop = RefineStop::ChannelMismatch; return; }

        const auto& tgt = r.targetCurve;
        auto comb = [](double a, double b) { return std::isfinite(a) && std::isfinite(b) ? std::sqrt(0.5 * (a * a + b * b)) : NAN; };
        auto spreadOf = [&](const std::vector<std::vector<FreqPoint>>& v, int which) {
            if (v.size() >= 2) return pointSpreadRmsDb(v, tgt);
            std::vector<std::vector<FreqPoint>> b;
            for (const auto& p : basePts) {
                const auto& c = which == 0 ? p.rawResponse : (which == 1 ? p.rawLeft : p.rawRight);
                if (c.empty()) return static_cast<double>(NAN);
                b.push_back(c);
            }
            return pointSpreadRmsDb(b, tgt);
        };
        // K23: az előző kör maradéka ugyanazokból a helyekből. Ha az előző körben nem volt meg minden most mért hely
        // (vagy részleges körnél nem tudjuk, mert a kör mentésből jött), nincs összevetés.
        const bool complete = vpts.size() >= basePts.size();
        auto prevRms = [&](const std::vector<FreqPoint>& avg, const std::vector<std::vector<FreqPoint>>& at) -> double {
            const size_t n = vpts.size();
            if (at.empty() ? complete : at.size() == n) return residualRmsDb(avg, tgt);
            if (at.size() < n) return NAN;
            return residualRmsDb(powerAveragePositions({ at.begin(), at.begin() + static_cast<std::ptrdiff_t>(n) }), tgt);
        };
        if (doAvg) {
            vb.refineRms = vb.residualRms;
            vb.refinePrevRms = hist.empty() ? NAN : prevRms(hist.back().raw, hist.back().pts);
            vb.refineSpread = spreadOf(raw, 0);
        } else {
            vb.refineRms = comb(vb.residualRmsL, vb.residualRmsR);
            vb.refinePrevRms = hist.empty() ? NAN
                                            : comb(prevRms(hist.back().rawL, hist.back().ptsL), prevRms(hist.back().rawR, hist.back().ptsR));
            vb.refineSpread = comb(spreadOf(rawL, 1), spreadOf(rawR, 2));
        }
        // K23: a javulás hiánya csak akkor ok a leállásra, ha minden hely megvan
        vb.stop = refineStopReason(vb.round, complete ? vb.refinePrevRms : NAN, vb.refineRms, vb.refineSpread);
        if (vb.stop != RefineStop::None) return;

        vb.refineAttempted = true;
        // A korrekció nélküli mérés brummja is véd: a javaslat ott nem változtatott, és új korrekció nélküli mérésig nem is fog
        const EqGuard guard = humGuard({ &basePts, &vpts }, cfg.smoothingFraction);
        const EqGuard known = humGuard({ &basePts }, cfg.smoothingFraction);
        for (const auto& b : humGuard({ &vpts }, cfg.smoothingFraction).bands)
            if (std::none_of(known.bands.begin(), known.bands.end(), [&](const GuardBand& k) { return b.loHz <= k.hiHz && b.hiHz >= k.loHz; }))
                vb.humOnlyHere.push_back(b);
        auto addDips = [&](const std::vector<float>& d) {
            for (float f : d) {
                bool dup = false;
                for (float e : vb.refineSkippedDips) dup = dup || std::fabs(std::log2(f / std::max(1.0f, e))) < 0.35f;
                if (!dup) vb.refineSkippedDips.push_back(f);
            }
        };
        auto run = [&](const std::vector<FreqPoint>& curveRaw, const std::vector<EqBandPod>& start, float cutoff) {
            RefineResult rr0 = refineEq(residualGridCurve(curveRaw, tgt), tgt, start, cutoff, cfg.maxBands, cfg.maxBoostDb,
                                        cfg.maxCutDb, cfg.eqLimits, kRefineDamping, guard.bands);
            addDips(rr0.skippedDips);
            return rr0;
        };
        bool changed = false;
        RefineResult ra, rlr, rrr;
        if (doAvg) {
            ra = run(powerAveragePositions(raw), *avgStart, r.speakerLowCutoffHz);
            changed = changed || ra.changed;
        }
        if (doLr) {
            rlr = run(powerAveragePositions(rawL), eqL, rl ? rl->speakerLowCutoffHz : r.speakerLowCutoffHz);
            rrr = run(powerAveragePositions(rawR), eqR, rr ? rr->speakerLowCutoffHz : r.speakerLowCutoffHz);
            changed = changed || rlr.changed || rrr.changed;
        }
        if (!changed) { vb.stop = RefineStop::NothingToRefine; return; }
        if (doAvg) {
            vb.hasAvgBands = true;
            vb.refineBands = std::move(ra.bands);
            vb.refinePreampDb = ra.preampDb;
            vb.refinePredicted = ra.predictedRmsDb;
        }
        if (doLr) {
            vb.hasLrBands = true;
            vb.refineBandsL = std::move(rlr.bands);
            vb.refineBandsR = std::move(rrr.bands);
            // Közös előerősítés a két csatornára (mint az egy körös javaslatnál): a kettő közül a negatívabb
            vb.refinePreampDb = std::min(rlr.preampDb, rrr.preampDb);
            if (!doAvg) vb.refinePredicted = comb(rlr.predictedRmsDb, rrr.predictedRmsDb);
        }
    }

    void runLevelCheck(const std::string& device, float levelDb, const std::string& channel, const SubAlignEnv& env) {
        const double secs = 15.0;
        const float amp = static_cast<float>(std::pow(10.0, std::clamp(levelDb, -60.0f, -6.0f) / 20.0));
        // Rózsaszín zaj (Paul Kellet-féle szűrő), a csúcs a mérés szintjére normálva
        const size_t n = static_cast<size_t>((secs + 3.0) * kRate);
        const std::vector<float> pink = pinkNoise(n, 12345);
        float pk = 0.0f;
        for (float v : pink) pk = std::max(pk, std::fabs(v));
        const size_t fade = kRate / 10;
        // 2,2 s .. 4,2 s között −6 dB lépcső (20 ms átmenettel) az automatikus erősítés (AGC) észlelésére
        const size_t stepStart = static_cast<size_t>(2.2 * kRate);
        const size_t stepEnd = static_cast<size_t>(4.2 * kRate);
        const size_t ramp = kRate / 50; // 20 ms
        const float halfGain = 0.5011872f; // -6.0 dB
        // Bemelegítés (K1): rövidebb zaj és csend a fájl elején; a szintpróba jele és az időzítése ennyivel később jön
        const size_t warmNoise = d_.warmup ? kLevelWarmupFrames : 0;
        const size_t warm = d_.warmup ? kLevelWarmupFrames + kLevelWarmupGapFrames : 0;
        const double warmSec = static_cast<double>(warm) / kRate;
        std::vector<float> st((warm + n) * 2, 0.0f);
        if (warmNoise > 0) {
            double ss = 0.0;   // a szintpróbazaj RMS-e (a felfutás után, a lépcső előtt)
            for (size_t i = fade; i < stepStart; ++i) ss += static_cast<double>(pink[i]) * pink[i];
            const double rms = std::sqrt(ss / static_cast<double>(stepStart - fade)) / pk * amp;
            const auto wn = warmupNoise(warmNoise, kWarmupFadeFrames, rms * std::pow(10.0, kWarmupRelDb / 20.0), amp);
            for (size_t i = 0; i < warmNoise; ++i) {
                if (wantL(channel)) st[i * 2] = wn[i];
                if (wantR(channel)) st[i * 2 + 1] = wn[i];
            }
        }
        for (size_t i = 0; i < n; ++i) {
            float g = 1.0f;
            if (i >= stepStart && i < stepEnd) {
                if (i < stepStart + ramp) {
                    const float t = static_cast<float>(i - stepStart) / ramp;
                    g = 1.0f - (1.0f - halfGain) * t;
                } else if (i + ramp > stepEnd) {
                    const float t = static_cast<float>(stepEnd - i) / ramp;
                    g = 1.0f - (1.0f - halfGain) * t;
                } else {
                    g = halfGain;
                }
            }
            float v = pink[i] / pk * amp * g;
            if (i < fade) v *= static_cast<float>(i) / fade;
            if (wantL(channel)) st[(warm + i) * 2] = v;
            if (wantR(channel)) st[(warm + i) * 2 + 1] = v;
        }
        TempWavGuard wavGuard = createTempWav("szintproba", st, kRate);
        if (wavGuard.empty()) {
            postError("level_check", "TEMP_FILE", "Az ideiglenes tesztjel-fájl nem írható.");
            return;
        }
        const std::string& wav = wavGuard.path;
        std::vector<float> rec;
        size_t atPlay = 0;
        std::string step;
        // K2: telefonos bemenetnél a telefon a felvételt eldobja (csak a szintet küldi)
        const bool remote = RemoteMicHub::isRemoteInput(device);
        RemoteRec rr;
        rr.purpose = "measure";
        rr.discard = true;
        float hold = 0.0f;
        std::vector<std::pair<double, float>> levels;   // (idő a szintpróba jelétől, szint): a lépcső ítéletéhez
        // K22: a hang valódi késése a fájl elejéből (bemelegítés és a lépcső előtti zaj), hogy a lépcsőt a helyén nézzük
        std::vector<float> ref;
        if (warm > 0 && !remote) {
            ref.resize(warm + static_cast<size_t>(0.9 * kRate));
            for (size_t i = 0; i < ref.size(); ++i) ref[i] = st[i * 2 + (wantL(channel) ? 0 : 1)];
        }
        const size_t delayWin = static_cast<size_t>(kMaxStartDelaySec * kRate) + ref.size();
        bool delayTried = ref.empty(), delayLost = false;
        double shift = 0.0;
        LiveRec live;
        std::vector<float> quietPeaks;   // K10: a lejátszás előtti csend csúcsai (a zajszinthez)
        bool agcChecked = false;
        bool agcWarning = false;
        float measuredDropDb = 6.0f;
        bool sawValidLevel = false;
        auto medianOf = [](std::vector<float>& v) -> float {
            std::sort(v.begin(), v.end());
            return v[v.size() / 2];
        };
        playAndRecord(device, wav, warmSec + secs, [&](double elFile, float peak) {
            // A bemelegítés alatt nincs szintüzenet: a kimenet megnyitásának kattanása ne kerüljön a szintmérőre
            // (és a tartott csúcsba). Az idő innentől a szintpróba jelének kezdetétől számít.
            const double el = elFile - warmSec;
            if (el < 0.0) return true;
            hold = std::max(peak, hold * 0.7f);
            const float curDb = peakDbfs(peak);
            if (curDb > -80.0f && curDb < -0.5f) sawValidLevel = true;
            if (!agcChecked) levels.push_back({ el, curDb });
            if (!delayTried && live.frames() >= delayWin) {
                delayTried = true;
                const double openSec = live.sec() - elFile;   // a kérés és a lejátszás elindulása között (a számítás előtt mérve)
                const auto part = live.mic->snapshot(live.atPlay, delayWin);
                if (part.size() == delayWin) {
                    const auto d = start_delay::findReferenceDelay(ref, part, 0, 0, static_cast<size_t>(kMaxStartDelaySec * kRate), kRate);
                    delayLost = !d.ok;
                    // Az el a lejátszás elindultától, a késés a kérésétől számít
                    if (d.ok) shift = static_cast<double>(d.samples) / kRate - openSec;
                }
            }
            std::vector<float> hiDbs, loDbs;
            if (!agcChecked && delayTried && el - shift >= 4.0) {
                for (const auto& l : levels) {
                    const double t = l.first - shift;
                    if (t >= 0.6 && t < 2.0) hiDbs.push_back(l.second);
                    else if (t >= 2.8 && t < 4.0) loDbs.push_back(l.second);
                }
            }
            // Ha a jel helye nem mérhető, nem ítélünk (a lépcső helye bizonytalan volna)
            if (!agcChecked && !delayLost && hiDbs.size() >= 5 && loDbs.size() >= 5) {
                agcChecked = true;
                const float noiseDb = quietPeaks.empty()
                                          ? std::numeric_limits<float>::quiet_NaN()
                                          : static_cast<float>(peakDbfs(medianOf(quietPeaks)));
                const LevelStepVerdict v = judgeLevelStep(medianOf(hiDbs), medianOf(loDbs), noiseDb);
                if (v.judged) {
                    measuredDropDb = v.dropDb;
                    agcWarning = v.agcWarning;
                }
            }
            std::ostringstream o;
            o << "{\"type\":\"mic_level\",\"peak_db\":" << curDb << ",\"hold_db\":" << peakDbfs(hold)
              << ",\"remaining\":" << std::max(0.0, secs - el);
            if (agcWarning) o << ",\"agc_warning\":true,\"agc_drop_db\":" << measuredDropDb;
            if (remote) o << ",\"remote_mic\":true";   // K2: a szint a telefon remote_mic_level üzeneteiből jön
            o << micRawJsonFields(lastRawMic_);       // S3 L3: csak Windowson, helyi mikrofonnál
            o << "}";
            post(o.str());
            return el < secs;
        }, rec, atPlay, step, 200, MeasureBypass::Full, remote ? &rr : nullptr, &quietPeaks, &live);
        std::error_code ec;
        std::filesystem::remove(wav, ec);
        // K2: a szintpróba felvétele nem kell (a telefon nem tölti fel); a munkamenet itt zárul
        if (remote && rr.mic) rr.mic->finish(step == "done", NAN, step == "done" ? std::string() : std::string("cancelled"));
        if (sawValidLevel && step != "error") {
            std::lock_guard<std::mutex> lk(pointsMu_);
            subAlignLevelChecked_ = true;
            subAlignLevelEnv_ = env;
        }
        if (step == "done") post("{\"type\":\"mic_level_done\"}");
    }

    /** K2: a mic_path_result üzenet (a checks már JSON; suggest_input: a következő igazolt mikrofon, vagy null). */
    void postPathResult(const std::string& micKey, bool ok, const std::string& checksJson, const std::string& reason) {
        std::string suggest;
        if (!ok && d_.remoteHub) suggest = d_.remoteHub->suggestInput(micKey, d_.calIdOf);
        std::ostringstream o;
        o << "{\"type\":\"mic_path_result\",\"mic_key\":" << jsonStr(micKey) << ",\"ok\":" << (ok ? "true" : "false")
          << ",\"checks\":" << (checksJson.empty() ? std::string("{}") : checksJson) << ",\"reason\":" << jsonStr(reason)
          << ",\"suggest_input\":" << (suggest.empty() ? std::string("null") : jsonStr(suggest)) << '}';
        post(o.str());
    }

    /**
     * K2: útvonal-próba (terv 4.2). A jel (48 kHz-es fájl):
     *   [bemelegítés][csend][pilot 1][kPilotGapSec csend][blokk L 9 s][blokk L−10 dB 9 s][pilot 2][kPilotTailSec]
     * A felvételt a pilotokkal igazítjuk (J8), a blokkokat a path_test::evalBlock értékeli, a J5 a telefon eredeti
     * mintáin (a két előcsendben) számol. Igazolt vagy tiltott ítéletnél az eredmény a mic_key alatt tárolódik; a
     * nem eldönthető (túl halk, vágás) nem írja felül a korábbit. A végén friss audio_devices megy ki.
     */
    void runPathTest(const std::string& device, const std::string& channel, float levelDb) {
        const std::string key = RemoteMicHub::micKeyOf(device);
        if (!d_.remoteHub || key.empty()) { postPathResult(key, false, "", "no_device"); return; }
        const RemoteMicHub::MicRef ref = d_.remoteHub->find(key);
        if (!ref.found) { postPathResult(key, false, "", "no_device"); return; }
        if (!ref.armed) { postPathResult(key, false, "", "not_armed"); return; }
        if (!ref.mic.platformOk) {
            // A telefon maga jelentette (P-ellenőrzés): tiltás a mért J-próba nélkül
            const std::string why = ref.mic.platformReason.empty() ? "platform" : "platform: " + ref.mic.platformReason;
            d_.remoteHub->setPathResult(key, RemotePathRecord{ "blocked", why, 0, 0 });
            postPathResult(key, false, "", why);
            post(listInputsJson());
            return;
        }
        PathPlan plan = buildPathTest(levelDb, channel, d_.warmup);
        TempWavGuard wavGuard = createTempWav("utvonalproba", plan.stereo, kRate);
        if (wavGuard.empty()) {
            postPathResult(key, false, "", "temp_file");
            return;
        }
        const std::string& wav = wavGuard.path;
        plan.stereo = std::vector<float>();
        const double recordSec = static_cast<double>(plan.end) / kRate;
        std::vector<float> rec;
        size_t atPlay = 0;
        std::string step;
        RemoteRec rr;
        rr.purpose = "path_test";
        const bool ok = playAndRecord(device, wav, recordSec, [&](double el, float) { return el < recordSec; },
                                      rec, atPlay, step, 450, MeasureBypass::Full, &rr);
        std::error_code ec;
        std::filesystem::remove(wav, ec);
        if (!ok) {
            std::string why = step == "stopped" ? "stopped" : "recording";
            if (step != "stopped" && rr.mic && !rr.mic->error().empty()) why = rr.mic->error();
            // K24: a telefon szövege (platform-ok, hibaszöveg) nem kerül a naplóba, csak a saját szavaink
            std::cout << "[Mérés] Útvonal-próba: nincs kiértékelhető felvétel ("
                      << (why == "stopped" || why == "platform" ? why : std::string("recording")) << ")\n" << std::flush;
            if (why == "platform") {
                const std::string pr = rr.mic ? rr.mic->platformReason() : std::string();
                why = pr.empty() ? "platform" : "platform: " + pr;
                d_.remoteHub->setPathResult(key, RemotePathRecord{ "blocked", why, 0, 0 });
                post(listInputsJson());
            }
            postPathResult(key, false, "", why);
            return;
        }
        const uint32_t phoneRate = rr.mic->rate();
        const PathOutcome out = evaluatePathTest(plan, rec, phoneRate, ref.unprocessedProp);
        std::cout << pathTestLog(out, phoneRate) << std::flush;   // K24
        rr.mic->finish(out.aligned, out.driftPpm, out.aligned ? std::string() : out.alignError);
        const bool verified = out.v.path == "verified" || out.v.path == "verified_behavior";
        if (verified || out.v.path == "blocked")
            d_.remoteHub->setPathResult(key, RemotePathRecord{ out.v.path, out.v.reason, 0, phoneRate });
        postPathResult(key, verified, out.v.checks.empty() ? std::string() : path_test::checksJson(out.v.checks), out.v.reason);
        post(listInputsJson());
    }

    static void appendCurve(std::ostringstream& o, const char* key, const std::vector<FreqPoint>& c) {
        o << ",\"" << key << "\":[";
        for (size_t i = 0; i < c.size(); ++i) o << (i ? "," : "") << c[i].magDb;
        o << ']';
    }

    static void appendBands(std::ostringstream& o, const char* key, const std::vector<AutoEqBand>& bs) {
        o << ",\"" << key << "\":[";
        for (size_t i = 0; i < bs.size(); ++i) {
            const auto& b = bs[i];
            o << (i ? "," : "") << "{\"type\":" << b.type << ",\"freq\":" << b.freq
              << ",\"gainDb\":" << b.gainDb << ",\"q\":" << b.q << '}';
        }
        o << ']';
    }

    static void appendFloats(std::ostringstream& o, const char* key, const std::vector<float>& vs) {
        o << ",\"" << key << "\":[";
        for (size_t i = 0; i < vs.size(); ++i) o << (i ? "," : "") << vs[i];
        o << ']';
    }

    /**
     * A points / verify_points egy elemének saját bal–jobb számai (a bal–jobb igazításhoz; a lap alján lévő lr_* mezők több pontnál
     * átlagok). Előjel, mint ott: pozitív, ha a jobb érkezik később, ill. a jobb a hangosabb. Csak "both" pontnál, és csak
     * amíg a sor első pontja a hallgatóhely (StoredPoint::added): különben nincs mező, és a felület nem ajánl igazítást.
     */
    static void appendPointLr(std::ostringstream& o, const std::vector<StoredPoint>& pts, size_t i, int smoothingFraction) {
        const StoredPoint& p = pts[i];
        if (pts.front().added || !p.lr.valid || !std::isfinite(p.lr.delayMs) || p.rawLeft.empty() || p.rawRight.empty()) return;
        // Ugyanúgy, mint a több pontból számolt lr_level_diff_db: egyetlen pontnál a kettő azonos
        const float level = midbandMeanDb(smoothSpectrum(p.rawRight, smoothingFraction)) - midbandMeanDb(smoothSpectrum(p.rawLeft, smoothingFraction));
        if (!std::isfinite(level)) return;
        o << ",\"lr_delay_ms\":" << p.lr.delayMs << ",\"lr_level_diff_db\":" << level
          << ",\"lr_polarity_differs\":" << (p.lr.polarityDiffers ? "true" : "false");
    }

    static constexpr float kLrLevelWarnDb = 12.0f;   // ennél nagyobb bal–jobb szintkülönbségnél figyelmeztet

    /** Szám mező, csak ha véges (JSON-ban nincs NaN). */
    static void appendNum(std::ostringstream& o, const char* key, double v) {
        if (std::isfinite(v)) o << ",\"" << key << "\":" << v;
    }

    /**
     * S3 L3: a measurement_result mic_raw / mic_fx és hum_* mezői (terv 6. pont). A hum_* csak észlelt brummnál megy
     * ki (hum_hz 50 vagy 60); a hum_effect_db csak ha a hatásbecslés lefutott.
     */
    static void appendMeasAux(std::ostringstream& o, const MeasAux& a) {
        o << micRawJsonFields(a.raw);
        if (a.hum.hz == 0) return;
        o << ",\"hum_hz\":" << a.hum.hz;
        appendNum(o, "hum_effect_db", a.hum.effectDb);
        o << ",\"hum_removed\":" << (a.hum.removed ? "true" : "false")
          << ",\"hum_rejected\":" << (a.hum.rejected ? "true" : "false");
    }

    /**
     * N8: a megőrzés mezői. A save_state a mostani pontok mentéséről szól; amíg az nem ért véget, nem megy ki (a sikertelen
     * mentésről külön, megismételt eredmény szól). A tune a kérések mezőneveivel a ténylegesen használt célgörbe.
     */
    void appendPersist(std::ostringstream& o, const MeasureConfig& cfg, const std::vector<StoredPoint>& pts, const VerifyBlock* vb) const {
        const auto prec = o.precision(2);
        if (!pts.back().meta.outputName.empty()) o << ",\"output_name\":" << jsonStr(pts.back().meta.outputName);
        auto any = [&](auto pred) {
            return std::any_of(pts.begin(), pts.end(), pred) || (vb && std::any_of(vb->pts.begin(), vb->pts.end(), pred));
        };
        if (any([](const StoredPoint& p) { return p.meta.restored; })) o << ",\"restored\":true";
        if (any([](const StoredPoint& p) { return p.meta.algo < kMeasureAlgo; })) o << ",\"algo_old\":true";
        o << saveStateJson();
        const TargetShape t = targetShape(cfg);
        o << ",\"tune\":{\"target\":" << jsonStr(cfg.targetType) << ",\"target_bass_db\":" << t.bassDb
          << ",\"target_treble_db\":" << t.trebleDb << ",\"target_knee_hz\":" << t.kneeHz << ",\"smoothing\":";
        if (cfg.smoothingFraction < 0) o << "\"var\"";
        else o << cfg.smoothingFraction;
        o << '}';
        o.precision(prec);
    }

    /** U1: az ellenőrző mérés mezői (a leírás: a jelentés WS-mezők része). */
    static void appendVerify(std::ostringstream& o, const VerifyBlock& vb, int smoothingFraction) {
        if (vb.fromVerifyMeasurement) o << ",\"verify\":true";
        o << ",\"verify_point_count\":" << vb.pts.size() << ",\"verify_points\":[";
        for (size_t i = 0; i < vb.pts.size(); ++i) {
            o << (i ? "," : "") << "{\"id\":" << vb.pts[i].id << ",\"snr_db\":" << vb.pts[i].snrDb
              << ",\"peak_db\":" << vb.pts[i].peakLevelDbfs;
            if (vb.pts[i].meta.measuredAt > 0) o << ",\"measured_at\":" << vb.pts[i].meta.measuredAt;   // N8
            appendPointLr(o, vb.pts, i, smoothingFraction);
            o << '}';
        }
        o << ']';
        appendCurve(o, "verify_measured_dbs", vb.measured);
        if (!vb.measuredL.empty() && !vb.measuredR.empty()) {
            appendCurve(o, "verify_measured_left_dbs", vb.measuredL);
            appendCurve(o, "verify_measured_right_dbs", vb.measuredR);
        }
        appendNum(o, "verify_residual_rms_db", vb.residualRms);
        appendNum(o, "verify_before_residual_rms_db", vb.beforeResidualRms);
        appendNum(o, "verify_residual_rms_left_db", vb.residualRmsL);
        appendNum(o, "verify_residual_rms_right_db", vb.residualRmsR);
        appendNum(o, "verify_before_residual_rms_left_db", vb.beforeResidualRmsL);
        appendNum(o, "verify_before_residual_rms_right_db", vb.beforeResidualRmsR);
        o << ",\"verify_residual_band_hz\":[" << kResidualLowHz << ',' << kResidualHighHz << ']';
        o << ",\"verify_snr_db\":" << vb.snrDb << ",\"verify_snr_drop_db\":" << vb.snrDropDb;
        appendNum(o, "verify_preamp_db", vb.preampDb);
        o << ",\"verify_low_snr\":" << (vb.lowSnr ? "true" : "false");
        if (vb.hasRefine) appendRefine(o, vb);
    }

    /**
     * U2: a teljes, alkalmazható sávlista (apply_measurement "bands" / "bands_r"). A mode, a slope és a width is
     * benne van, hogy a finomítás által nem állított sávok (pl. kézi polc más módban) változatlanul térjenek vissza.
     */
    static void appendChainBands(std::ostringstream& o, const char* key, const std::vector<ee_analyzer::EqBandPod>& bs) {
        const auto prec = o.precision(4);
        o << ",\"" << key << "\":[";
        for (size_t i = 0; i < bs.size(); ++i) {
            const auto& b = bs[i];
            o << (i ? "," : "") << "{\"type\":" << b.type << ",\"freq\":" << b.freq << ",\"gainDb\":" << b.gainDb
              << ",\"q\":" << b.q << ",\"mode\":" << b.mode << ",\"slope\":" << b.slope << ",\"width\":" << b.width << '}';
        }
        o << ']';
        o.precision(prec);
    }

    /** U2: a finomító kör mezői (a leírás: a jelentés WS-mezők része). */
    static void appendRefine(std::ostringstream& o, const VerifyBlock& vb) {
        o << ",\"verify_round\":" << vb.round;
        appendNum(o, "refine_rms_db", vb.refineRms);
        appendNum(o, "refine_prev_rms_db", vb.refinePrevRms);
        appendNum(o, "refine_spread_db", vb.refineSpread);
        o << ",\"refine_damping\":" << kRefineDamping << ",\"refine_max_rounds\":" << kRefineMaxRounds;
        if (vb.stop != RefineStop::None) {
            o << ",\"refine_stop_reason\":" << jsonStr(refineStopName(vb.stop));
        } else {
            o << ",\"refine_round\":" << (vb.round + 1);
            if (vb.hasAvgBands) appendChainBands(o, "refine_bands", vb.refineBands);
            if (vb.hasLrBands) {
                appendChainBands(o, "refine_bands_left", vb.refineBandsL);
                appendChainBands(o, "refine_bands_right", vb.refineBandsR);
            }
            o << ",\"refine_preamp_db\":" << vb.refinePreampDb;
            appendNum(o, "refine_predicted_rms_db", vb.refinePredicted);
        }
        if (vb.refineAttempted) appendFloats(o, "refine_skipped_dips", vb.refineSkippedDips);
    }

    /**
     * Az eredmény JSON-ja a felület formátumában (freqs, measured_dbs, target_dbs, bands, ...). "both" mérésnél a
     * két csatorna görbéje és csatornánkénti sávjai is (measured_left_dbs / measured_right_dbs, bands_left / bands_right,
     * lr_level_diff_db) és a bal–jobb összevetés (lr_*).
     */
    std::string resultJson(const MeasureConfig& cfg, const MeasureResult& r, const LrCompare* lr,
                           const MeasureResult* rl, const MeasureResult* rr, float lrLevelDiffDb,
                           const std::vector<StoredPoint>& pts, bool isRecompute, int irDroppedPointId = 0,
                           const VerifyBlock* vb = nullptr, const MeasAux* aux = nullptr,
                           const LrBassCheck* lrBass = nullptr, const std::vector<GuardBand>* guard = nullptr,
                           const std::vector<float>& noiseDbs = {}, const std::string& archiveId = {}) {
        std::ostringstream o;
        o.setf(std::ios::fixed);
        o.precision(2);
        o << "{\"type\":\"measurement_result\",\"channel\":" << jsonStr(cfg.channel) << ",\"snr_db\":" << r.snrDb
          << ",\"peak_db\":" << r.peakLevelDbfs
          << ",\"recommended_preamp_db\":" << r.recommendedPreampDb
          << ",\"speaker_low_cutoff_hz\":" << r.speakerLowCutoffHz
          << ",\"point_count\":" << pts.size()
          << ",\"recomputed\":" << (isRecompute ? "true" : "false")
          << ",\"points\":[";
        for (size_t i = 0; i < pts.size(); ++i) {
            o << (i ? "," : "") << "{\"id\":" << pts[i].id << ",\"snr_db\":" << pts[i].snrDb
              << ",\"peak_db\":" << pts[i].peakLevelDbfs;
            if (pts[i].hasIr) o << ",\"has_ir\":true";   // csak ha van: IR nélkül a régi formátum marad
            const PointMeta& m = pts[i].meta;            // N8: csak bekapcsolt megőrzésnél van kitöltve
            if (m.measuredAt > 0) o << ",\"measured_at\":" << m.measuredAt;
            if (!m.micId.empty()) o << ",\"mic_id\":" << jsonStr(m.micId);
            if (!m.micName.empty()) o << ",\"mic_name\":" << jsonStr(m.micName);
            if (!m.calId.empty()) o << ",\"cal_id\":" << jsonStr(m.calId);
            appendPointLr(o, pts, i, cfg.smoothingFraction);
            o << '}';
        }
        o << ']';
        if (irDroppedPointId > 0) o << ",\"ir_dropped_point_id\":" << irDroppedPointId;
        appendFloats(o, "skipped_dips", r.skippedDips);
        o << ",\"freqs\":[";
        for (size_t i = 0; i < r.smoothedResponse.size(); ++i) o << (i ? "," : "") << r.smoothedResponse[i].freq;
        o << ']';
        appendCurve(o, "measured_dbs", r.smoothedResponse);
        // J4a: opcionális simítatlan mért görbe ugyanazon a freqs-rácson (cfg.smoothingFraction-nel simítva a
        // measured_dbs-t adja); csak egyező hossznál megy ki.
        if (r.rawResponse.size() == r.smoothedResponse.size()) {
            appendCurve(o, "measured_raw_dbs", r.rawResponse);
        }
        // A mérés előtti csend zajgörbéje a freqs rácsán; csak keepIr mérésnél (nélküle az eredmény bitre a régi)
        if (!noiseDbs.empty() && noiseDbs.size() == r.smoothedResponse.size()) {
            o << ",\"noise_dbs\":[";
            for (size_t i = 0; i < noiseDbs.size(); ++i) {
                o << (i ? "," : "");
                if (std::isfinite(noiseDbs[i])) o << noiseDbs[i];
                else o << "null";
            }
            o << ']';
        }
        appendCurve(o, "target_dbs", r.targetCurve);
        if (rl && rr) {
            appendCurve(o, "measured_left_dbs", rl->smoothedResponse);
            appendCurve(o, "measured_right_dbs", rr->smoothedResponse);
            if (rl->rawResponse.size() == rl->smoothedResponse.size() &&
                rr->rawResponse.size() == rr->smoothedResponse.size()) {
                appendCurve(o, "measured_raw_left_dbs", rl->rawResponse);
                appendCurve(o, "measured_raw_right_dbs", rr->rawResponse);
            }
            appendBands(o, "bands_left", rl->correctionBands);
            appendBands(o, "bands_right", rr->correctionBands);
            appendFloats(o, "skipped_dips_left", rl->skippedDips);
            appendFloats(o, "skipped_dips_right", rr->skippedDips);
            o << ",\"speaker_low_cutoff_left_hz\":" << rl->speakerLowCutoffHz
              << ",\"speaker_low_cutoff_right_hz\":" << rr->speakerLowCutoffHz
              << ",\"lr_level_diff_db\":" << lrLevelDiffDb;
        }
        appendBands(o, "bands", r.correctionBands);
        // Egy csatorna mérésének késleltetése / polaritása nem korrekció (a rendszer késése és a mikrofon polaritása
        // ismeretlen): a felület 0-t kap. A bal–jobb különbség ("both") külön mezőben, tájékoztatásul.
        o << ",\"delay_ms\":0,\"inverted\":false";
        // S2b: javasolt védő mélyvágás (Hz, 0 = nincs javaslat) a hangfal alsó pontjából; kétcsatornás mérésnél a
        // kisebbik alsó pont számít, hogy a tűrés mindkét hangfalra teljesüljön. K30: telefonos ponttal nincs javaslat.
        // Kalibráció nélküli mérésnél sincs javaslat, mert a mért alsó határ a mikrofon esését is tartalmazza.
        const bool calibrated = !cfg.micCal.empty() || !cfg.calId.empty() ||
            (!pts.empty() && std::all_of(pts.begin(), pts.end(), [](const StoredPoint& p) { return !p.meta.calId.empty(); }));
        if (anyPhonePoint(pts) || !calibrated) {
            o << ",\"recommended_subsonic_hz\":0";
        } else {
            double f6 = r.speakerLowCutoffHz;
            if (rl && rr) f6 = std::min({ f6, static_cast<double>(rl->speakerLowCutoffHz), static_cast<double>(rr->speakerLowCutoffHz) });
            const double gridLo = r.smoothedResponse.empty() ? 0.0 : static_cast<double>(r.smoothedResponse.front().freq);
            o << ",\"recommended_subsonic_hz\":" << recommendSubsonicHz(f6, r.snrDb, gridLo);
        }
        if (vb) appendVerify(o, *vb, cfg.smoothingFraction);   // U1: csak ha van ellenőrző pont; nélküle az eredmény bitre a régi
        // K2: a kalibrációtárból alkalmazott kalibráció (a cal_points útján nincs; nélküle az eredmény bitre a régi)
        if (!cfg.calId.empty()) {
            o << ",\"cal_id\":" << jsonStr(cfg.calId) << ",\"cal_file\":" << jsonStr(cfg.calFile) << ",\"cal_angle\":";
            if (cfg.calAngle >= 0) o << cfg.calAngle; else o << "null";
        }
        // K2: telefonos mikrofonnal mért eredmény (helyi mikrofonnál nincs: az eredmény bitre a régi)
        if (cfg.remoteMic) {
            o << ",\"remote_mic\":true,\"remote_mic_drift_ppm\":" << cfg.remoteMicDriftPpm
              << ",\"remote_mic_path\":" << jsonStr(cfg.remoteMicPath);
        }
        if (persist_) appendPersist(o, cfg, pts, vb);   // N8: megőrzés nélkül az eredmény bitre a régi
        if (!archiveId.empty()) o << ",\"archive_id\":" << jsonStr(archiveId);   // M1: megnyitott / tárbeli mérés
        if (aux) appendMeasAux(o, *aux);   // S3 L3: csak Windows-mikrofonnál, ill. észlelt brummnál (különben bitre a régi)
        // A brumm-védelem sávjai a grafikonhoz: ahol a javaslat nem változtat. Csak ha van ilyen (különben bitre a régi);
        // telefonos ponttal nincs javaslat, ezért védett sáv sincs.
        if (guard && !guard->empty()) o << ",\"guard_zones\":" << guardZonesJson(*guard);
        std::string hu = r.humanSummaryHu, en = r.humanSummaryEn;
        if (lr && lr->valid) {
            const double diff = lr->delayMs;   // pozitív: a jobb hang később érkezik
            o << ",\"lr_delay_ms\":" << diff << ",\"lr_polarity_differs\":" << (lr->polarityDiffers ? "true" : "false");
            std::ostringstream h, e;
            h.setf(std::ios::fixed); h.precision(2); e.setf(std::ios::fixed); e.precision(2);
            const int cm = static_cast<int>(std::round(std::fabs(diff) * 34.3));
            if (std::fabs(diff) >= 0.1) {
                h << "\n• Bal–jobb összevetés: a " << (diff > 0 ? "jobb" : "bal") << " hangszóró hangja kb. "
                  << std::fabs(diff) << " ms-mal (kb. " << cm << " cm-rel) később ér a mikrofonhoz.";
                e << "\n• Left–right comparison: the " << (diff > 0 ? "right" : "left") << " speaker arrives about "
                  << std::fabs(diff) << " ms (about " << cm << " cm) later at the microphone.";
            } else {
                h << "\n• Bal–jobb összevetés: a két hangszóró hangja egyszerre érkezik.";
                e << "\n• Left–right comparison: both speakers arrive at the same time.";
            }
            if (lr->polarityDiffers) {
                h << "\n• Figyelem: a két hangszóró polaritása eltér – ellenőrizd a hangszórókábelek bekötését (+/−).";
                e << "\n• Warning: the two speakers have opposite polarity – check the speaker wiring (+/−).";
            }
            hu += h.str();
            en += e.str();
        }
        // Ekkora különbséget a hangfalak elhelyezése már nem magyaráz (a szám a felületnek: lr_level_diff_db)
        if (rl && rr && std::fabs(lrLevelDiffDb) > kLrLevelWarnDb) {
            const std::string db = std::to_string(static_cast<int>(std::round(std::fabs(lrLevelDiffDb))));
            const bool right = lrLevelDiffDb < 0.0f;   // a jobb a halkabb
            hu += std::string("\n• Figyelem: a ") + (right ? "jobb" : "bal") + " hangszóró " + db + " dB-lel halkabb a " +
                  (right ? "balnál" : "jobbnál") + ". Lehet, hogy nem szól rendesen, vagy rossz a bekötése.";
            en += std::string("\n• Warning: the ") + (right ? "right" : "left") + " speaker is " + db + " dB quieter than the " +
                  (right ? "left" : "right") + " one. It may not be playing properly, or its wiring may be wrong.";
        }
        // S5-2: csak megtartott IR-es "both" pontnál (nélküle az eredmény bitre a régi)
        if (lrBass) {
            o.precision(3);
            o << ",\"lr_bass_j_normal\":" << lrBass->jNormal << ",\"lr_bass_j_inverted\":" << lrBass->jInverted;
            o.precision(2);
            o << ",\"lr_polarity_level\":" << jsonStr(lrPolarityLevelName(lrBass->level)) << ",\"lr_bass_band_hz\":["
              << static_cast<int>(kLrPolarityFLoHz) << ',' << static_cast<int>(kLrPolarityFHiHz) << ']';
        }
        o << ",\"human_summary_hu\":" << jsonStr(hu) << ",\"human_summary_en\":" << jsonStr(en) << '}';
        return o.str();
    }
};

} // namespace aqulify::room
