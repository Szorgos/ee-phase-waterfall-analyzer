/**
 * @file test_measurement_archive.cpp
 * @brief Mérések tára (M1): egységtesztek (MeasurementArchive, MeasurementStore) és élő WebSocket-teszt valódi
 *        hídon és digitális hurkon.
 *
 * Ellenőrzi:
 *   1. Régi program által írt session.json változatlan betöltése;
 *   2. Mentés, duplikátum-elkerülés, megnyitás bitre azonos impulzusválasszal, frissítés, átnevezés, törlés;
 *   3. Rossz azonosítók (../, üres, túl hosszú, nagybetűs) és rossz nevek (vezérlőkarakter, >80 bájt, hibás UTF-8);
 *   4. Betelt tár (ARCHIVE_FULL – darabszám és bájthatár) és kevés hely (LOW_SPACE); régi mérés soha nem törlődik;
 *   5. Írás közbeni leállás minden lépésnél (FaultHook: open, data, sync, rename, dir_rename) és takarítás induláskor;
 *   6. Sérült (BROKEN) és újabb formátumú (NEWER_VERSION) bejegyzések (meta.json és session.json);
 *   7. Összevető görbe (measurement_archive_curve): 20 Hz–20 kHz 1/24 oktáv, 0 dB-re igazítva, decay IR-rel / nélkül;
 *   8. Élő WebSocket: state.caps, automatikus megőrzés új mérésnél és törlésnél, forget:true, megnyitás + elemzés,
 *      megnyitott mérés módosítása (append + delete_point), jogosultság (vendég vs admin telefon), BUSY.
 */

#include "ws_bridge.hpp"
#include "room/measurement_archive.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace ee_analyzer;
using namespace aqulify::room;

namespace {

int gFail = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[HIBA] %s\n", msg);
        ++gFail;
    }
}

std::string utf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

struct TempDir {
    fs::path path;
    explicit TempDir(const char* tag) {
        std::random_device rd;
        const auto rnd = static_cast<unsigned long long>(rd()) ^
                         static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count());
        path = fs::temp_directory_path() / (std::string("aq-merestar-") + tag + "-" + std::to_string(rnd));
        std::error_code ec;
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

/** Szintetikus, valósághű exponenciális lecsengésű impulzusválasz (RT60 ~ rt60Sec, 48 kHz). */
std::vector<float> makeDecayIr(double rt60Sec, size_t samples = 48000, size_t peakIdx = 480, uint32_t seed = 42) {
    std::vector<float> ir(samples, 0.0f);
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    if (peakIdx < samples) ir[peakIdx] = 0.8f;
    const double tau = rt60Sec / (3.0 * std::log(10.0));   // e^(-t/tau) -> -60 dB at t = rt60Sec
    for (size_t i = peakIdx + 1; i < samples; ++i) {
        const double t = static_cast<double>(i - peakIdx) / 48000.0;
        ir[i] = static_cast<float>(0.35 * std::exp(-t / tau) * u(rng));
    }
    return ir;
}

/** Szintetikus, de teljesen érvényes MeasState teszthez (opcionális IR-rel és bal/jobb görbékkel). */
MeasState makeSampleState(int id, float dbOffset, bool withLr, bool withIr, int64_t measuredAt,
                          const std::string& outputName = "Teszt DAC", const std::string& micName = "Teszt Mik") {
    MeasState st;
    st.hasCfg = true;
    st.cfg.channel = withLr ? "both" : "left";
    st.cfg.durationSec = 1.0f;
    st.cfg.tailSec = 1.5f;
    st.cfg.keepIr = withIr;
    st.cfg.smoothingFraction = 6;
    st.cfg.targetType = "room_balanced";
    st.cfg.calId = "cal-1";
    st.cfg.calFile = "umik.txt";
    st.cfg.calAngle = 0;

    StoredPoint p;
    p.id = id;
    p.channel = st.cfg.channel;
    p.snrDb = 42.5f;
    p.peakLevelDbfs = -14.0f;
    p.meta.measuredAt = measuredAt;
    p.meta.micId = "mic-1";
    p.meta.micName = micName;
    p.meta.calId = "cal-1";
    p.meta.outputName = outputName;
    p.meta.algo = kMeasureAlgo;

    for (int k = 0; k < 240; ++k) {
        const float f = static_cast<float>(20.0 * std::pow(2.0, static_cast<double>(k) / 24.0));
        const float base = dbOffset + 2.0f * std::sin(static_cast<float>(k) * 0.1f);
        p.rawResponse.push_back({ f, base, 0.0f });
        if (withLr) {
            p.rawLeft.push_back({ f, base + 1.5f, 0.0f });
            p.rawRight.push_back({ f, base - 1.5f, 0.0f });
        }
    }
    if (withIr) {
        if (withLr) {
            p.irs.push_back({ "left", makeDecayIr(0.55, 48000, 480, static_cast<uint32_t>(id * 10 + 1)), 480.0, 1.0, 480 });
            p.irs.push_back({ "right", makeDecayIr(0.55, 48000, 480, static_cast<uint32_t>(id * 10 + 2)), 480.0, 1.0, 480 });
        } else {
            p.irs.push_back({ "left", makeDecayIr(0.60, 48000, 480, static_cast<uint32_t>(id * 10 + 3)), 480.0, 1.0, 480 });
        }
    }
    st.points.push_back(std::move(p));
    st.nextPointId = id + 1;
    return st;
}

// ---------------------------------------------------------------- Egységtesztek

void testLegacySessionFormatUnchanged() {
    TempDir td("legacy");
    // A régi program által írt session.json (v=1, kind=room, archive mezők nélkül)
    MeasState orig = makeSampleState(1, 0.0f, true, true, 1735000000);
    {
        MeasurementStore store(utf8(td.path), MeasStoreOptions{});
        const auto r = store.save(orig);
        check(r.state == SaveState::Saved, "legacy: MeasurementStore.save sikeres");
    }
    // A session.json nem tartalmazhat archívum-specifikus mezőt
    std::string rawJson;
    {
        std::ifstream f(td.path / "session.json", std::ios::binary);
        rawJson.assign(std::istreambuf_iterator<char>(f), {});
    }
    check(rawJson.find("\"v\":1") != std::string::npos && rawJson.find("\"kind\":\"room\"") != std::string::npos,
          "legacy: session.json formátuma v=1, kind=room");
    check(rawJson.find("archive") == std::string::npos, "legacy: session.json-ban nincs archive mező");

    MeasurementStore reader(utf8(td.path), MeasStoreOptions{});
    MeasState loaded;
    check(reader.load(loaded) == SaveState::Saved, "legacy: régi session.json változatlanul betöltődik");
    check(loaded.points.size() == 1 && loaded.points[0].id == 1 && loaded.points[0].irs.size() == 2,
          "legacy: pontok és IR metaadatok megvannak");
    std::vector<float> irL;
    check(reader.loadIr("p1-left.ir", irL) && irL.size() == orig.points[0].irs[0].ir.size() &&
              std::memcmp(irL.data(), orig.points[0].irs[0].ir.data(), irL.size() * sizeof(float)) == 0,
          "legacy: bal IR bitre azonos");
}

void testArchiveCoreOpsAndBitExactIr() {
    TempDir td("core");
    int64_t fakeNow = 1735200000;
    ArchiveOptions opt;
    opt.nowSec = [&] { return fakeNow; };
    MeasurementArchive arc(utf8(td.path / "archive"), opt);
    arc.scan();
    check(arc.entries().empty() && arc.totalBytes() == 0, "core: üres tár");

    const MeasState st1 = makeSampleState(1, 0.0f, true, true, 1735100000, "DAC A", "UMIK-1");
    const auto r1 = arc.save(st1, "Nappali alap", false);
    check(r1.error == ArchiveError::None && !r1.id.empty() && !r1.deduplicated, "core: 1. mentés sikeres");
    check(arc.entries().size() == 1 && arc.totalBytes() > 0, "core: 1 bejegyzés a listában");
    check(arc.entries()[0].name == "Nappali alap" && !arc.entries()[0].isAuto && arc.entries()[0].points == 1 &&
              arc.entries()[0].channels == "both" && arc.entries()[0].outputName == "DAC A" &&
              arc.entries()[0].micName == "UMIK-1" && arc.entries()[0].cal && !arc.entries()[0].broken,
          "core: bejegyzés metaadatai pontosak");

    // Azonos állapot ismételt mentése nem duplázódik
    fakeNow += 10;
    const auto rDup = arc.save(st1, "", true);
    check(rDup.error == ArchiveError::None && rDup.deduplicated && rDup.id == r1.id && arc.entries().size() == 1,
          "core: azonos állapot nem duplázódik");

    // Megnyitás: bitre azonos impulzusválaszok
    MeasState opened;
    ArchiveError err = ArchiveError::None;
    check(arc.open(r1.id, opened, err) && err == ArchiveError::None, "core: megnyitás sikeres");
    check(opened.points.size() == 1 && opened.points[0].irs.size() == 2, "core: megnyitott IR-ek darabszáma");
    for (size_t i = 0; i < 2; ++i) {
        const auto& a = st1.points[0].irs[i].ir;
        const auto& b = opened.points[0].irs[i].ir;
        check(a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0,
              "core: megnyitott IR bitre azonos az eredetivel");
    }

    // Megnyitott bejegyzés frissítése (új pont hozzáadása, majd törlése)
    MeasState st1Mod = st1;
    StoredPoint p2 = makeSampleState(2, -1.0f, true, false, 1735100060).points[0];
    st1Mod.points.push_back(p2);
    st1Mod.nextPointId = 3;
    fakeNow += 10;
    const auto ru = arc.update(r1.id, st1Mod);
    check(ru.error == ArchiveError::None && arc.entries().size() == 1 && arc.entries()[0].points == 2,
          "core: frissítés új ponttal nem dupláz, pontszám 2");

    // Átnevezés
    check(arc.rename(r1.id, "Nappali új név", err) && err == ArchiveError::None, "core: átnevezés sikeres");
    check(arc.entries()[0].name == "Nappali új név", "core: új név a listában");

    // Újraindítás (új MeasurementArchive példány scan-nel)
    MeasurementArchive arc2(utf8(td.path / "archive"), opt);
    arc2.scan();
    check(arc2.entries().size() == 1 && arc2.entries()[0].id == r1.id && arc2.entries()[0].name == "Nappali új név" &&
              arc2.entries()[0].points == 2 && !arc2.entries()[0].broken,
          "core: újraindítás után minden megvan");

    // Törlés
    check(arc2.remove(r1.id, err) && err == ArchiveError::None && arc2.entries().empty() && arc2.totalBytes() == 0,
          "core: törlés sikeres, tár üres");
    check(!fs::exists(td.path / "archive" / r1.id), "core: mappa eltűnt a lemezről");
}

void testInvalidIdsAndNames() {
    TempDir td("badid");
    MeasurementArchive arc(utf8(td.path / "archive"));
    arc.scan();
    const MeasState st = makeSampleState(1, 0.0f, false, false, 1735100000);
    const auto ok = arc.save(st, "Valid", false);
    check(ok.error == ArchiveError::None, "badid: érvényes mentés");

    const std::vector<std::string> badIds = {
        "", "..", "../etc", "a/b", "a\\b", ".tmp-1", "UPPER", "has space",
        std::string(33, 'a')
    };
    for (const auto& bid : badIds) {
        MeasState out;
        ArchiveError err = ArchiveError::None;
        std::string cj;
        check(!arc.open(bid, out, err) && err == ArchiveError::BadParams, "badid: open elutasítja a rossz id-t");
        check(!arc.rename(bid, "X", err) && err == ArchiveError::BadParams, "badid: rename elutasítja a rossz id-t");
        check(!arc.remove(bid, err) && err == ArchiveError::BadParams, "badid: remove elutasítja a rossz id-t");
        check(!arc.curveJson(bid, "r1", cj, err) && err == ArchiveError::BadParams, "badid: curve elutasítja a rossz id-t");
    }

    // Rossz nevek: >80 bájt, vezérlőkarakter, hibás UTF-8
    ArchiveError err = ArchiveError::None;
    check(!arc.rename(ok.id, std::string(81, 'x'), err) && err == ArchiveError::BadParams, "badid: >80 bájtos név elutasítva");
    check(!arc.rename(ok.id, std::string("a\nb"), err) && err == ArchiveError::BadParams, "badid: vezérlőkarakter elutasítva");
    check(!arc.rename(ok.id, std::string("\xFF\xFE"), err) && err == ArchiveError::BadParams, "badid: hibás UTF-8 elutasítva");
    check(arc.entries().size() == 1 && arc.entries()[0].name == "Valid", "badid: meglévő bejegyzés sértetlen");
}

void testLimitsArchiveFullAndLowSpace() {
    TempDir td("limits");
    int64_t fakeNow = 1735200000;
    uint64_t fakeFree = 500ull << 20;
    ArchiveOptions opt;
    opt.maxEntries = 2;
    opt.maxTotalBytes = 10ull << 20;
    opt.minFreeBytes = 100ull << 20;
    opt.freeBytes = [&](const fs::path&) { return fakeFree; };
    opt.nowSec = [&] { return ++fakeNow; };

    MeasurementArchive arc(utf8(td.path / "archive"), opt);
    arc.scan();

    const auto r1 = arc.save(makeSampleState(1, 0.0f, false, false, 1735100001), "M1", false);
    const auto r2 = arc.save(makeSampleState(2, 1.0f, false, false, 1735100002), "M2", false);
    check(r1.error == ArchiveError::None && r2.error == ArchiveError::None, "limits: 2 bejegyzés belefér");

    // 3. bejegyzés: maxEntries = 2 -> ARCHIVE_FULL, régi nem törlődik
    const auto r3 = arc.save(makeSampleState(3, 2.0f, false, false, 1735100003), "M3", false);
    check(r3.error == ArchiveError::ArchiveFull, "limits: maxEntries túllépés -> ARCHIVE_FULL");
    check(arc.entries().size() == 2 && arc.find(r1.id) != nullptr && arc.find(r2.id) != nullptr,
          "limits: régi mérések nem törlődtek");

    // Kevés szabad hely -> LOW_SPACE
    fakeFree = 50ull << 20;
    const auto rLow = arc.save(makeSampleState(4, 3.0f, false, false, 1735100004), "M4", false);
    check(rLow.error == ArchiveError::LowSpace, "limits: <100 MB szabad hely -> LOW_SPACE");

    // Bájthatár túllépés -> ARCHIVE_FULL
    TempDir td2("bytelim");
    ArchiveOptions opt2;
    opt2.maxEntries = 200;
    opt2.maxTotalBytes = 50000;   // egy IR-es mérés ~192 KB, biztosan nagyobb
    opt2.minFreeBytes = 100ull << 20;
    opt2.freeBytes = [](const fs::path&) { return 500ull << 20; };
    MeasurementArchive arcB(utf8(td2.path / "archive"), opt2);
    arcB.scan();
    const auto rBig = arcB.save(makeSampleState(1, 0.0f, false, true, 1735100005), "Nagy", false);
    check(rBig.error == ArchiveError::ArchiveFull && arcB.entries().empty(), "limits: bájthatár -> ARCHIVE_FULL");
}

void testCrashFaultHooksAtEveryStep() {
    const std::vector<std::pair<std::string, std::string>> steps = {
        { "open", ".ir" },
        { "data", ".ir" },
        { "sync", ".ir" },
        { "rename", ".ir" },
        { "open", "session.json" },
        { "data", "session.json" },
        { "sync", "session.json" },
        { "rename", "session.json" },
        { "open", "meta.json" },
        { "data", "meta.json" },
        { "sync", "meta.json" },
        { "rename", "meta.json" },
        { "dir_rename", "" }
    };

    for (const auto& [step, fileMatch] : steps) {
        TempDir td("crash");
        // Legyen már egy ép bejegyzés a tárban
        {
            MeasurementArchive base(utf8(td.path / "archive"));
            base.scan();
            const auto ok = base.save(makeSampleState(1, 0.0f, false, true, 1735100000), "Ep", false);
            check(ok.error == ArchiveError::None, "crash: alap bejegyzés létrehozva");
        }
        bool triggered = false;
        ArchiveOptions opt;
        opt.fault = [&](const char* s, const fs::path& target) {
            const std::string t = utf8(target);
            if (!triggered && step == s && (fileMatch.empty() || t.find(fileMatch) != std::string::npos)) {
                triggered = true;
                return aqulify::durable::Status::Crashed;
            }
            return aqulify::durable::Status::Ok;
        };
        MeasurementArchive arc(utf8(td.path / "archive"), opt);
        arc.scan();
        const auto cr = arc.save(makeSampleState(2, 3.0f, false, true, 1735100100), "Megszakadt", false);
        check(triggered && cr.crashed, "crash: FaultHook elsült a célzott lépésnél");

        // Újraindítás: félbemaradt .tmp* eltűnik, a korábbi ép bejegyzés megmarad
        MeasurementArchive rec(utf8(td.path / "archive"));
        rec.scan();
        check(rec.entries().size() == 1 && rec.entries()[0].name == "Ep" && !rec.entries()[0].broken,
              "crash: újraindítás után csak az ép bejegyzés marad");
        bool anyTmp = false;
        for (const auto& de : fs::directory_iterator(td.path / "archive")) {
            const std::string fn = utf8(de.path().filename());
            if (fn.rfind(".tmp", 0) == 0) anyTmp = true;
        }
        check(!anyTmp, "crash: félbemaradt .tmp mappa eltűnt induláskor");
    }
}

void testBrokenAndNewerVersionEntries() {
    TempDir td("broken");
    const fs::path arcDir = td.path / "archive";
    std::string goodId;
    {
        MeasurementArchive arc(utf8(arcDir));
        arc.scan();
        const auto r = arc.save(makeSampleState(1, 0.0f, false, false, 1735100000), "Jo", false);
        goodId = r.id;
    }

    // 1. Sérült meta.json
    fs::create_directories(arcDir / "20261226-010101-bad1");
    std::ofstream(arcDir / "20261226-010101-bad1" / "meta.json") << "{nem valid json";
    // 2. Sérült session.json (ép meta.json)
    fs::create_directories(arcDir / "20261226-010102-bad2");
    std::ofstream(arcDir / "20261226-010102-bad2" / "meta.json")
        << R"({"v":1,"id":"20261226-010102-bad2","name":"Serult","saved_at":1735200001,"auto":false})";
    std::ofstream(arcDir / "20261226-010102-bad2" / "session.json") << "rossz";
    // 3. Újabb verziójú meta.json (v: 2)
    fs::create_directories(arcDir / "20261226-010103-new1");
    std::ofstream(arcDir / "20261226-010103-new1" / "meta.json")
        << R"({"v":2,"id":"20261226-010103-new1","name":"Jovo","saved_at":1735200002,"auto":false})";
    // 4. Újabb verziójú session.json (v: 2)
    fs::create_directories(arcDir / "20261226-010104-new2");
    std::ofstream(arcDir / "20261226-010104-new2" / "meta.json")
        << R"({"v":1,"id":"20261226-010104-new2","name":"JovoSess","saved_at":1735200003,"auto":false})";
    std::ofstream(arcDir / "20261226-010104-new2" / "session.json") << R"({"v":2,"kind":"room"})";

    MeasurementArchive arc(utf8(arcDir));
    arc.scan();
    check(arc.entries().size() == 5, "broken: mind az 5 bejegyzés listázva (semmi nem törlődött magától)");
    check(arc.find(goodId) && !arc.find(goodId)->broken, "broken: az ép bejegyzés sértetlen");
    check(arc.find("20261226-010101-bad1")->broken, "broken: sérült meta -> broken:true");
    check(arc.find("20261226-010102-bad2")->broken, "broken: sérült session -> broken:true");
    check(arc.find("20261226-010103-new1")->broken && arc.find("20261226-010103-new1")->newerVersion,
          "broken: újabb meta -> broken+newerVersion");
    check(arc.find("20261226-010104-new2")->broken && arc.find("20261226-010104-new2")->newerVersion,
          "broken: újabb session -> broken+newerVersion");

    MeasState out;
    ArchiveError err = ArchiveError::None;
    std::string cj;
    check(!arc.open("20261226-010101-bad1", out, err) && err == ArchiveError::Broken, "broken: open -> BROKEN");
    check(!arc.open("20261226-010102-bad2", out, err) && err == ArchiveError::Broken, "broken: open bad session -> BROKEN");
    check(!arc.open("20261226-010103-new1", out, err) && err == ArchiveError::NewerVersion, "broken: open newer meta -> NEWER_VERSION");
    check(!arc.open("20261226-010104-new2", out, err) && err == ArchiveError::NewerVersion, "broken: open newer session -> NEWER_VERSION");
    check(!arc.curveJson("20261226-010104-new2", "r", cj, err) && err == ArchiveError::NewerVersion, "broken: curve -> NEWER_VERSION");
    // Sérült bejegyzés kézzel törölhető
    check(arc.remove("20261226-010101-bad1", err) && err == ArchiveError::None, "broken: sérült bejegyzés törölhető");
    check(arc.entries().size() == 4, "broken: 4 bejegyzés maradt");
}

void testCurveAndDecayCalculation() {
    TempDir td("curve");
    MeasurementArchive arc(utf8(td.path / "archive"));
    arc.scan();

    // 1. IR nélküli egycsatornás mérés, +4 dB eltolással (a hangerő nem számít: a görbe a középsávhoz igazodik)
    const auto rNoIr = arc.save(makeSampleState(1, 4.0f, false, false, 1735100000), "NoIR", false);
    std::string j1;
    ArchiveError err = ArchiveError::None;
    check(arc.curveJson(rNoIr.id, "req-1", j1, err) && err == ArchiveError::None, "curve: IR nélküli görbe sikeres");
    json::Value v1;
    check(json::Parser(j1).parse(v1), "curve: érvényes JSON (IR nélkül)");
    check(v1.get("type")->stringOr("") == "measurement_archive_curve" && v1.get("req")->stringOr("") == "req-1",
          "curve: type és req pontos");
    check(v1.get("left_db")->type == json::Value::Type::Null && v1.get("right_db")->type == json::Value::Type::Null,
          "curve: egycsatornásnál left_db/right_db null");
    check(v1.get("decay") == nullptr, "curve: IR nélkül nincs decay mező");
    const json::Value* freq1 = v1.get("freq");
    const json::Value* avg1 = v1.get("avg_db");
    check(freq1 && avg1 && freq1->arr.size() == 240 && avg1->arr.size() == 240, "curve: 240 pontos 1/24 oktávos rács");
    check(std::fabs(freq1->arr.front().num - 20.0) < 0.05 && freq1->arr.back().num > 19800.0 && freq1->arr.back().num <= 20000.1,
          "curve: 20 Hz – 20 kHz tartomány");
    // Ugyanaz a mérés 9 dB-lel halkabban: ugyanaz a görbe, a 300 Hz – 3 kHz sáv teljesítményátlaga 0 dB
    const auto rQuiet = arc.save(makeSampleState(1, -5.0f, false, false, 1735100005), "Halk", false);
    std::string jq;
    json::Value vq;
    check(arc.curveJson(rQuiet.id, "req-q", jq, err) && json::Parser(jq).parse(vq), "curve: halkabb mérés görbéje");
    const json::Value* avgQ = vq.get("avg_db");
    double worst = 0.0, power = 0.0;
    int mid = 0;
    for (size_t i = 0; avgQ && i < avg1->arr.size(); ++i) {
        worst = std::max(worst, std::fabs(avg1->arr[i].num - avgQ->arr[i].num));
        if (freq1->arr[i].num >= 300.0 && freq1->arr[i].num <= 3000.0) { power += std::pow(10.0, avg1->arr[i].num / 10.0); ++mid; }
    }
    check(avgQ && worst < 0.02, "curve: a hangerő nem látszik a görbében");
    check(std::fabs(10.0 * std::log10(power / std::max(1, mid))) < 0.4, "curve: a középsáv 0 dB-en van");

    // 2. IR-es sztereó mérés (0,55 s RT60) -> van left_db, right_db és decay
    const auto rIr = arc.save(makeSampleState(2, -2.0f, true, true, 1735100010), "WithIR", false);
    std::string j2;
    check(arc.curveJson(rIr.id, "req-2", j2, err) && err == ArchiveError::None, "curve: IR-es görbe sikeres");
    json::Value v2;
    check(json::Parser(j2).parse(v2), "curve: érvényes JSON (IR-rel)");
    check(v2.get("left_db")->type == json::Value::Type::Array && v2.get("right_db")->type == json::Value::Type::Array,
          "curve: both mérésnél left_db és right_db tömb");
    const json::Value* dec = v2.get("decay");
    check(dec && dec->type == json::Value::Type::Object, "curve: IR-rel van decay mező");
    const json::Value* bh = dec ? dec->get("bands_hz") : nullptr;
    const json::Value* ts = dec ? dec->get("t_s") : nullptr;
    check(bh && ts && bh->arr.size() == 6 && ts->arr.size() == 6, "curve: 6 oktávsávos decay");
    int okBands = 0;
    if (ts) {
        for (const auto& x : ts->arr) {
            if (x.type == json::Value::Type::Number && x.num > 0.25 && x.num < 1.2) ++okBands;
        }
    }
    check(okBands >= 4, "curve: a szintetikus 0,55 s IR T20 értékei reálisak (legalább 4 sávban)");
}

// ---------------------------------------------------------------- Élő WebSocket kliens és digitális hurok

net::socket_t wsConnect(int port, const std::string& path = "/") {
    net::socket_t s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kInvalidSocket) return net::kInvalidSocket;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        net::closeSocket(s);
        return net::kInvalidSocket;
    }
    const std::string req =
        "GET " + path + " HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    if (::send(s, req.data(), static_cast<int>(req.size()), 0) != static_cast<int>(req.size())) {
        net::closeSocket(s);
        return net::kInvalidSocket;
    }
    std::string hdr;
    char c = 0;
    while (hdr.find("\r\n\r\n") == std::string::npos && hdr.size() < 4096) {
        if (::recv(s, &c, 1, 0) != 1) { net::closeSocket(s); return net::kInvalidSocket; }
        hdr.push_back(c);
    }
    if (hdr.find("101 ") == std::string::npos) { net::closeSocket(s); return net::kInvalidSocket; }
    return s;
}

void wsSendText(net::socket_t s, const std::string& text) {
    std::vector<uint8_t> f;
    f.push_back(0x81);
    const size_t n = text.size();
    if (n < 126) {
        f.push_back(static_cast<uint8_t>(0x80 | n));
    } else if (n <= 65535) {
        f.push_back(0x80 | 126);
        f.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
        f.push_back(static_cast<uint8_t>(n & 0xFF));
    } else {
        f.push_back(0x80 | 127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<uint8_t>((n >> (i * 8)) & 0xFF));
    }
    const uint8_t mask[4] = { 0x12, 0x34, 0x56, 0x78 };
    for (int i = 0; i < 4; ++i) f.push_back(mask[i]);
    for (size_t i = 0; i < n; ++i) f.push_back(static_cast<uint8_t>(text[i]) ^ mask[i & 3]);
    size_t sent = 0;
    while (sent < f.size()) {
        const int r = static_cast<int>(::send(s, reinterpret_cast<const char*>(f.data() + sent),
                                               static_cast<int>(f.size() - sent), 0));
        if (r <= 0) break;
        sent += static_cast<size_t>(r);
    }
}

std::string wsWaitFor(net::socket_t s, const std::string& needle, int ms) {
    // Várakozás select-tel: Windowson az időtúllépéssel visszatérő recv (SO_RCVTIMEO) után adat veszhet el
    using clk = std::chrono::steady_clock;
    const auto end = clk::now() + std::chrono::milliseconds(ms);
    bool closed = false;
    const auto readExact = [&](char* dst, size_t n, bool started) {
        const auto limit = started ? std::max(end, clk::now()) + std::chrono::seconds(5) : end;
        size_t done = 0;
        while (done < n) {
            fd_set rd;
            FD_ZERO(&rd);
            FD_SET(s, &rd);
            timeval tv{ 0, 100000 };
            const bool ready = ::select(static_cast<int>(s) + 1, &rd, nullptr, nullptr, &tv) > 0;
            const int r = ready ? static_cast<int>(::recv(s, dst + done, static_cast<int>(n - done), 0)) : -1;
            if (r > 0) { done += static_cast<size_t>(r); continue; }
            if (r == 0) { closed = true; return false; }
            if (clk::now() >= (done > 0 ? std::max(limit, end + std::chrono::seconds(5)) : limit)) return false;
        }
        return true;
    };
    std::string payload;
    while (!closed && clk::now() < end) {
        unsigned char h[10] = {};
        if (!readExact(reinterpret_cast<char*>(h), 2, false)) break;
        const int op = h[0] & 0x0F;
        uint64_t len = h[1] & 0x7F;
        const size_t ext = len == 126 ? 2 : len == 127 ? 8 : 0;
        if (ext > 0) {
            if (!readExact(reinterpret_cast<char*>(h), ext, true)) break;
            len = 0;
            for (size_t i = 0; i < ext; ++i) len = (len << 8) | h[i];
        }
        if (len > (64u << 20)) break;
        payload.resize(static_cast<size_t>(len));
        if (len > 0 && !readExact(payload.data(), payload.size(), true)) break;
        if (op == 1 && payload.find(needle) != std::string::npos) return payload;
    }
    return "";
}

bool waitMeasureIdle(net::socket_t s, int timeoutMs = 15000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= end) return false;
        const int remMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end - now).count());
        wsSendText(s, R"({"type":"measurement_delete_point","point_id":-1})");
        const std::string r = wsWaitFor(s, "\"measurement_error\"", std::max(remMs, 100));
        if (r.find("\"NOT_FOUND\"") != std::string::npos) return true;
        if (r.empty()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

/** Egyszerű digitális hurok: a lejátszott WAV-ot a mikrofonba adja (kis szimulált lecsengéssel). */
struct SimpleLoop {
    std::mutex mu;
    double gain = 1.0;
    std::vector<float> played;
    bool playing = false;
    std::chrono::steady_clock::time_point playStart{};
    std::chrono::steady_clock::time_point recStart{};

    void startRec() {
        std::lock_guard<std::mutex> lk(mu);
        played.clear();
        playing = false;
        recStart = std::chrono::steady_clock::now();
    }

    bool play(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.seekg(44, std::ios::beg);
        std::vector<float> st;
        float buf[4096];
        while (f.read(reinterpret_cast<char*>(buf), sizeof(buf)) || f.gcount() > 0) {
            const size_t n = static_cast<size_t>(f.gcount()) / sizeof(float);
            st.insert(st.end(), buf, buf + n);
        }
        const size_t frames = st.size() / 2;
        double g;
        {
            std::lock_guard<std::mutex> lk(mu);
            g = gain;
        }
        std::vector<float> mono(frames, 0.0f);
        for (size_t i = 0; i < frames; ++i) mono[i] = static_cast<float>(g * 0.5 * (st[i * 2] + st[i * 2 + 1]));
        std::lock_guard<std::mutex> lk(mu);
        played = std::move(mono);
        playing = true;
        playStart = std::chrono::steady_clock::now();
        return true;
    }

    void stopPlay() {
        std::lock_guard<std::mutex> lk(mu);
        playing = false;
    }

    std::vector<float> captureAll() {
        std::lock_guard<std::mutex> lk(mu);
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - recStart).count();
        const size_t total = static_cast<size_t>(std::max(0.0, elapsed) * 48000.0);
        std::vector<float> out(total, 0.0f);
        if (!played.empty()) {
            const double offSec = std::chrono::duration<double>(playStart - recStart).count();
            const size_t off = static_cast<size_t>(std::max(0.0, offSec) * 48000.0);
            for (size_t i = 0; i < played.size() && off + i < out.size(); ++i) out[off + i] = played[i];
        }
        return out;
    }
};

class LoopMic final : public MicCapture {
public:
    explicit LoopMic(std::shared_ptr<SimpleLoop> l) : l_(std::move(l)) {}
    std::vector<InputDevice> listInputs(bool) override { return { { "hurok", "Teszt Hurok Mik", true, false } }; }
    bool start(const std::string&, uint32_t, double, std::string&) override {
        l_->startRec();
        running_ = true;
        return true;
    }
    std::vector<float> stop() override {
        running_ = false;
        return l_->captureAll();
    }
    bool running() const override { return running_; }
    float takePeak() override { return 0.1f; }
    size_t recordedFrames() const override {
        std::lock_guard<std::mutex> lk(l_->mu);
        const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - l_->recStart).count();
        return static_cast<size_t>(std::max(0.0, el) * 48000.0);
    }
    std::vector<float> snapshot(size_t from, size_t maxFrames) const override {
        const auto all = l_->captureAll();
        if (from >= all.size()) return {};
        const size_t n = std::min(maxFrames, all.size() - from);
        return std::vector<float>(all.begin() + static_cast<std::ptrdiff_t>(from),
                                  all.begin() + static_cast<std::ptrdiff_t>(from + n));
    }
private:
    std::shared_ptr<SimpleLoop> l_;
    std::atomic<bool> running_{false};
};

void testLiveWebSocketArchive() {
    TempDir td("ws");
    const fs::path measDir = td.path / "measurements";
    auto loop = std::make_shared<SimpleLoop>();

    ParamData params{};
    BridgeCallbacks cb;
    cb.pullAudio = [](float*, size_t) -> size_t { return 0; };
    cb.getParams = [&] { return params; };
    cb.setParams = [&](const ParamData& p) { params = p; };
    cb.setMeasureMode = [](MeasureBypass) {};
    cb.measurementsDir = [&] { return utf8(measDir); };
    cb.makeMicCapture = [&] { return std::make_unique<LoopMic>(loop); };
    cb.playerOpen = [&](const std::string& path, std::string&) { return loop->play(path); };
    cb.playerStop = [&] { loop->stopPlay(); };
    cb.currentOutputDevice = [] {
        ee_analyzer::autoprofile::OutputDevice d;
        d.desc = "Teszt DAC";
        return d;
    };
    cb.sampleRate = [] { return 48000.0; };

    constexpr int kPort = 28947;
    WebSocketBridge bridge(kPort);
    const bool started = bridge.start(cb);
    check(started, "ws: híd elindult szabad próbaporton");
    if (!started) return;
    const int port = kPort;

    net::socket_t s = wsConnect(port);
    check(s != net::kInvalidSocket, "ws: helyi kliens csatlakozott");
    if (s == net::kInvalidSocket) { bridge.stop(); return; }

    // 1. state.caps tartalmazza a "measurement_archive"-ot
    const std::string st = wsWaitFor(s, "\"caps\"", 5000);
    check(st.find("\"measurement_archive\"") != std::string::npos, "ws: state.caps tartalmazza a measurement_archive-ot");
    check(st.find("\"measurement_persist\"") != std::string::npos, "ws: state.caps tartalmazza a measurement_persist-et");

    // 2. Üres tár listázása és üres mentés -> NO_POINTS
    wsSendText(s, R"({"type":"measurement_archive_list"})");
    const std::string l0 = wsWaitFor(s, "\"measurement_archive\"", 5000);
    check(l0.find("\"items\":[]") != std::string::npos && l0.find("\"current_id\":null") != std::string::npos,
          "ws: üres tár listázása pontos");
    wsSendText(s, R"({"type":"measurement_archive_save","name":"Ures"})");
    const std::string e0 = wsWaitFor(s, "\"measurement_archive_error\"", 5000);
    check(e0.find("\"NO_POINTS\"") != std::string::npos, "ws: pont nélküli mentés -> NO_POINTS");

    // 3. 1. mérés (both, keep_ir: true) és kézi mentés névvel
    wsSendText(s, R"({"type":"start_measurement","channel":"both","duration":0.5,"level_db":-20,"keep_ir":true,"input_device":"hurok"})");
    const std::string m1 = wsWaitFor(s, "\"measurement_result\"", 30000);
    check(!m1.empty() && m1.find("\"point_count\":1") != std::string::npos, "ws: 1. mérés elkészült");
    check(waitMeasureIdle(s), "ws: 1. mérés munkaszála befejeződött");

    wsSendText(s, R"({"type":"measurement_archive_save","name":"Nappali 1"})");
    const std::string l1 = wsWaitFor(s, "\"measurement_archive\"", 5000);
    json::Value vl1;
    check(json::Parser(l1).parse(vl1), "ws: mentés utáni lista érvényes JSON");
    const json::Value* items1 = vl1.get("items");
    check(items1 && items1->arr.size() == 1, "ws: 1 bejegyzés a tárban");
    const std::string id1 = (items1 && !items1->arr.empty()) ? items1->arr[0].get("id")->stringOr("") : std::string();
    check(!id1.empty() && vl1.get("current_id")->stringOr("") == id1, "ws: current_id az új bejegyzésé");

    // Ismételt mentés ugyanarra az állapotra: nem duplázódik
    wsSendText(s, R"({"type":"measurement_archive_save","name":"Nappali 1"})");
    const std::string l1b = wsWaitFor(s, "\"measurement_archive\"", 5000);
    json::Value vl1b;
    check(json::Parser(l1b).parse(vl1b) && vl1b.get("items")->arr.size() == 1, "ws: ismételt mentés nem dupláz");

    // 4. 2. mérés (append: false, más szint) -> az 1. már a tárban van (nem duplázódik)
    loop->gain = 0.7;
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"keep_ir":true,"input_device":"hurok"})");
    const std::string m2 = wsWaitFor(s, "\"measurement_result\"", 30000);
    check(!m2.empty(), "ws: 2. mérés elkészült");
    check(waitMeasureIdle(s), "ws: 2. mérés idle");

    // 5. 3. mérés (append: false, megint más szint) -> a 2. mérés magától a tárba kerül (auto: true)!
    loop->gain = 0.5;
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"keep_ir":false,"input_device":"hurok"})");
    const std::string m3 = wsWaitFor(s, "\"measurement_result\"", 30000);
    check(!m3.empty(), "ws: 3. mérés elkészült");
    check(waitMeasureIdle(s), "ws: 3. mérés idle");

    // Várjuk meg, hogy a 2. mérés auto-mentése beérjen a listába
    std::string lAuto;
    const auto autoEnd = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < autoEnd) {
        wsSendText(s, R"({"type":"measurement_archive_list"})");
        lAuto = wsWaitFor(s, "\"measurement_archive\"", 2000);
        json::Value v;
        if (json::Parser(lAuto).parse(v) && v.get("items") && v.get("items")->arr.size() == 2) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    json::Value vAuto;
    check(json::Parser(lAuto).parse(vAuto) && vAuto.get("items")->arr.size() == 2,
          "ws: új mérésnél a korábbi magától a tárba került (2 bejegyzés)");

    // 6. measurement_clear_points (forget nélkül) -> a 3. mérés is a tárba kerül (3 bejegyzés)
    wsSendText(s, R"({"type":"measurement_clear_points"})");
    check(!wsWaitFor(s, "\"measurement_points_updated\"", 5000).empty(), "ws: clear_points válasz");
    std::string lClr;
    const auto clrEnd = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < clrEnd) {
        wsSendText(s, R"({"type":"measurement_archive_list"})");
        lClr = wsWaitFor(s, "\"measurement_archive\"", 2000);
        json::Value v;
        if (json::Parser(lClr).parse(v) && v.get("items") && v.get("items")->arr.size() == 3) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    json::Value vClr;
    check(json::Parser(lClr).parse(vClr) && vClr.get("items")->arr.size() == 3,
          "ws: clear_points (forget nélkül) megőrizte a 3. mérést a tárban");

    // 7. 4. mérés + measurement_clear_points {"forget": true} -> NEM kerül a tárba (marad 3)
    loop->gain = 0.4;
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":0.5,"level_db":-20,"keep_ir":false,"input_device":"hurok"})");
    check(!wsWaitFor(s, "\"measurement_result\"", 30000).empty(), "ws: 4. mérés elkészült");
    check(waitMeasureIdle(s), "ws: 4. mérés idle");
    wsSendText(s, R"({"type":"measurement_clear_points","forget":true})");
    check(!wsWaitFor(s, "\"measurement_points_updated\"", 5000).empty(), "ws: forget clear_points válasz");
    wsSendText(s, R"({"type":"measurement_archive_list"})");
    const std::string lFgt = wsWaitFor(s, "\"measurement_archive\"", 5000);
    json::Value vFgt;
    check(json::Parser(lFgt).parse(vFgt) && vFgt.get("items")->arr.size() == 3,
          "ws: forget:true nem mentett a tárba (maradt 3 bejegyzés)");

    // 8. Megnyitás (id1) -> measurement_result "archive_id"-val + friss lista + elemzés a megnyitott mérésen
    wsSendText(s, "{\"type\":\"measurement_archive_open\",\"id\":\"" + id1 + "\"}");
    const std::string mrOpen = wsWaitFor(s, "\"measurement_result\"", 10000);
    check(!mrOpen.empty() && mrOpen.find("\"archive_id\":\"" + id1 + "\"") != std::string::npos,
          "ws: open -> measurement_result tartalmazza az archive_id-t");
    const std::string lOpen = wsWaitFor(s, "\"measurement_archive\"", 5000);
    check(lOpen.find("\"current_id\":\"" + id1 + "\"") != std::string::npos, "ws: open -> friss lista current_id-val");

    // Elemzés a megnyitott mérésen: measurement_response_get + analysis_request acoustics
    wsSendText(s, R"({"type":"measurement_response_get","point_id":1,"channel":"left"})");
    const std::string resp = wsWaitFor(s, "\"measurement_response\"", 5000);
    check(!resp.empty() && resp.find("\"point_id\":1") != std::string::npos, "ws: megnyitott mérés IR frekvenciamenete működik");

    wsSendText(s, R"({"type":"analysis_request","kind":"acoustics","point_id":1,"channel":"left","req":"ac1"})");
    const std::string ac = wsWaitFor(s, "\"analysis_result\"", 10000);
    check(!ac.empty() && ac.find("\"kind\":\"acoustics\"") != std::string::npos, "ws: megnyitott mérésen az acoustics elemzés működik");

    // 9. Összevető görbe megnyitás nélkül (measurement_archive_curve)
    wsSendText(s, "{\"type\":\"measurement_archive_curve\",\"id\":\"" + id1 + "\",\"req\":\"c1\"}");
    const std::string cv = wsWaitFor(s, "\"measurement_archive_curve\"", 10000);
    check(!cv.empty() && cv.find("\"req\":\"c1\"") != std::string::npos && cv.find("\"freq\":[") != std::string::npos &&
              cv.find("\"avg_db\":[") != std::string::npos && cv.find("\"decay\":{") != std::string::npos,
          "ws: measurement_archive_curve visszaadja a görbét és a decay-t");

    // 10. Megnyitott mérés módosítása (append: true -> 2 pont, majd delete_point -> 1 pont): a bejegyzés frissül
    wsSendText(s, R"({"type":"start_measurement","channel":"both","duration":0.5,"level_db":-20,"keep_ir":false,"append":true,"input_device":"hurok"})");
    check(!wsWaitFor(s, "\"measurement_result\"", 30000).empty(), "ws: append mérés megnyitott bejegyzésen");
    check(waitMeasureIdle(s), "ws: append mérés idle");
    std::string lUpd;
    const auto updEnd = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < updEnd) {
        wsSendText(s, R"({"type":"measurement_archive_list"})");
        lUpd = wsWaitFor(s, "\"measurement_archive\"", 2000);
        json::Value v;
        if (json::Parser(lUpd).parse(v) && v.get("items")) {
            bool ok2 = false;
            for (const auto& it : v.get("items")->arr) {
                if (it.get("id")->stringOr("") == id1 && it.get("points")->num == 2.0) ok2 = true;
            }
            if (ok2 && v.get("items")->arr.size() == 3) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    json::Value vUpd;
    bool foundPts2 = false;
    if (json::Parser(lUpd).parse(vUpd) && vUpd.get("items")) {
        for (const auto& it : vUpd.get("items")->arr) {
            if (it.get("id")->stringOr("") == id1 && it.get("points")->num == 2.0) foundPts2 = true;
        }
    }
    check(foundPts2 && vUpd.get("items")->arr.size() == 3, "ws: megnyitott mérés bővítése frissítette a bejegyzést duplázás nélkül");

    // Megnyitott mérésből pont törlése -> a bejegyzés 1 pontra frissül
    wsSendText(s, R"({"type":"measurement_delete_point","point_id":2})");
    check(!wsWaitFor(s, "\"measurement_result\"", 5000).empty(), "ws: delete_point válasz");
    std::string lUpd1;
    const auto upd1End = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < upd1End) {
        wsSendText(s, R"({"type":"measurement_archive_list"})");
        lUpd1 = wsWaitFor(s, "\"measurement_archive\"", 2000);
        json::Value v;
        if (json::Parser(lUpd1).parse(v) && v.get("items")) {
            bool ok1 = false;
            for (const auto& it : v.get("items")->arr) {
                if (it.get("id")->stringOr("") == id1 && it.get("points")->num == 1.0) ok1 = true;
            }
            if (ok1 && v.get("items")->arr.size() == 3) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    json::Value vUpd1;
    bool foundPts1 = false;
    if (json::Parser(lUpd1).parse(vUpd1) && vUpd1.get("items")) {
        for (const auto& it : vUpd1.get("items")->arr) {
            if (it.get("id")->stringOr("") == id1 && it.get("points")->num == 1.0) foundPts1 = true;
        }
    }
    check(foundPts1 && vUpd1.get("items")->arr.size() == 3, "ws: megnyitott mérés ponttörlése frissítette a bejegyzést");

    // 10b. Futó mérés közben measurement_archive_open -> BUSY
    wsSendText(s, R"({"type":"start_measurement","channel":"left","duration":3.0,"level_db":-20,"keep_ir":false,"input_device":"hurok"})");
    (void)wsWaitFor(s, "\"measurement_progress\"", 5000);
    wsSendText(s, "{\"type\":\"measurement_archive_open\",\"id\":\"" + id1 + "\"}");
    const std::string eBusy = wsWaitFor(s, "\"measurement_archive_error\"", 5000);
    check(eBusy.find("\"BUSY\"") != std::string::npos, "ws: futó mérés közben open -> BUSY");
    wsSendText(s, R"({"type":"stop_measurement"})");
    check(waitMeasureIdle(s), "ws: leállított mérés idle");

    // 11. Rossz id WS-en keresztül -> BAD_PARAMS
    wsSendText(s, R"({"type":"measurement_archive_open","id":"../secret"})");
    const std::string eBad = wsWaitFor(s, "\"measurement_archive_error\"", 5000);
    check(eBad.find("\"BAD_PARAMS\"") != std::string::npos, "ws: ../secret id -> BAD_PARAMS");

    // 12. Jogosultság: vendég telefon rename/delete -> UNAUTHORIZED; admin telefon -> sikeres
    wsSendText(s, R"({"type":"set_remote","enabled":true,"port":28995})");
    const std::string remSt = wsWaitFor(s, "\"enabled\":true", 3000);
    int remPort = 28995;
    {
        json::Value rv;
        if (json::Parser(remSt).parse(rv) && rv.get("port")) remPort = static_cast<int>(rv.get("port")->num);
    }
    wsSendText(s, R"({"type":"remote_new_code"})");
    std::string code;
    const auto cEnd = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (code.size() != 6 && std::chrono::steady_clock::now() < cEnd) {
        const std::string m = wsWaitFor(s, "\"code\":\"", 500);
        json::Value v;
        if (json::Parser(m).parse(v) && v.get("code")) code = v.get("code")->stringOr("");
    }
    net::socket_t g = code.size() == 6 ? wsConnect(remPort, "/?pair=" + code + "&client=aqulify_remote&name=Vendeg")
                                       : net::kInvalidSocket;
    check(g != net::kInvalidSocket, "ws: vendég telefon csatlakozott");
    if (g != net::kInvalidSocket) {
        std::string devId;
        const std::string paired = wsWaitFor(g, "\"type\":\"paired\"", 3000);
        {
            json::Value pv;
            if (json::Parser(paired).parse(pv) && pv.get("id")) devId = pv.get("id")->stringOr("");
        }
        wsSendText(g, "{\"type\":\"measurement_archive_rename\",\"id\":\"" + id1 + "\",\"name\":\"Tilos\"}");
        check(wsWaitFor(g, "\"UNAUTHORIZED\"", 3000).find("\"UNAUTHORIZED\"") != std::string::npos,
              "ws: vendég rename -> UNAUTHORIZED");
        wsSendText(g, "{\"type\":\"measurement_archive_delete\",\"id\":\"" + id1 + "\"}");
        check(wsWaitFor(g, "\"UNAUTHORIZED\"", 3000).find("\"UNAUTHORIZED\"") != std::string::npos,
              "ws: vendég delete -> UNAUTHORIZED");

        // Admin jog megadása -> rename és delete sikeres
        wsSendText(s, "{\"type\":\"remote_set_admin\",\"id\":\"" + devId + "\",\"admin\":true}");
        // Megvárjuk, hogy a híd feldolgozza az admin jogot (egy ártalmatlan listázással szinkronizálunk)
        wsSendText(s, R"({"type":"measurement_archive_list"})");
        (void)wsWaitFor(s, "\"measurement_archive\"", 2000);

        wsSendText(g, "{\"type\":\"measurement_archive_rename\",\"id\":\"" + id1 + "\",\"name\":\"Admin nev\"}");
        const std::string lRen = wsWaitFor(g, "\"Admin nev\"", 5000);
        check(!lRen.empty(), "ws: admin telefon átnevezhet");

        wsSendText(g, "{\"type\":\"measurement_archive_delete\",\"id\":\"" + id1 + "\"}");
        const std::string lDel = wsWaitFor(g, "\"measurement_archive\"", 5000);
        json::Value vDel;
        check(json::Parser(lDel).parse(vDel) && vDel.get("items")->arr.size() == 2 &&
                  vDel.get("current_id")->type == json::Value::Type::Null,
              "ws: admin telefon törölhet, current_id null lett");
        net::closeSocket(g);
    }

    net::closeSocket(s);
    bridge.stop();
}

} // namespace

int main() {
#ifdef _WIN32
    WSADATA wd{};
    WSAStartup(MAKEWORD(2, 2), &wd);
#endif
    testLegacySessionFormatUnchanged();
    testArchiveCoreOpsAndBitExactIr();
    testInvalidIdsAndNames();
    testLimitsArchiveFullAndLowSpace();
    testCrashFaultHooksAtEveryStep();
    testBrokenAndNewerVersionEntries();
    testCurveAndDecayCalculation();
    testLiveWebSocketArchive();

    if (gFail > 0) {
        std::fprintf(stderr, "ÖSSZESEN %d HIBA.\n", gFail);
        return 1;
    }
    std::printf("test_measurement_archive: MINDEN TESZT SIKERES.\n");
    return 0;
}
