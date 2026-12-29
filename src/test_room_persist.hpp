#pragma once
/**
 * @file test_room_persist.hpp
 * @brief A szobamérések megőrzésének (N8, measurement_store.hpp) tesztjei. A test_room.cpp része: annak álmikrofonját,
 *        állejátszóját és segédeit használja, önállóan nem fordítható.
 */
#ifndef _WIN32
#include <csignal>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace persist {

namespace fs = std::filesystem;
namespace det = meas_store_detail;
using aqulify::durable::Status;

/** Egyedi mappa a teszt ideiglenes könyvtárában. */
static fs::path newDir(const char* name) {
    static int n = 0;
    return det::pathFromUtf8(testTempDir()) / ("persist-" + std::to_string(++n) + "-" + name) / "measurements";
}
static std::string u8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return { reinterpret_cast<const char*>(s.data()), s.size() };
}
static std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return { std::istreambuf_iterator<char>(f), {} };
}
static void spit(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
static std::set<std::string> names(const fs::path& dir) {
    std::set<std::string> s;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) s.insert(u8(e.path().filename()));
    return s;
}
static std::string join(const std::set<std::string>& s) {
    std::string o;
    for (const auto& x : s) o += x + " ";
    return o;
}

// ---- bitre pontos összevetés. A strukturált kötés miatt egy új, itt nem kezelt mezővel a teszt nem fordul le.

template <class T> static bool bits(const T& a, const T& b) {
    if constexpr (std::is_floating_point_v<T>) {
        if (std::isnan(a) && std::isnan(b)) return true;
    }
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}
static bool same(const std::vector<FreqPoint>& a, const std::vector<FreqPoint>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const FreqPoint& x, const FreqPoint& y) {
        return bits(x.freq, y.freq) && bits(x.magDb, y.magDb) && bits(x.phaseDeg, y.phaseDeg);
    });
}
static bool same(const std::vector<ee_analyzer::EqBandPod>& a, const std::vector<ee_analyzer::EqBandPod>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) { return bits(x, y); });
}
static bool same(const ChainEq& a, const ChainEq& b) {
    const auto& [on, sp, bs, br] = a;
    return on == b.eqOn && sp == b.split && same(bs, b.bands) && same(br, b.bandsR);
}
static bool same(const StoredIr& a, const StoredIr& b) {
    const auto& [ch, ir, peak, sweep, pre] = a;
    return ch == b.channel && ir.size() == b.ir.size() && (ir.empty() || std::memcmp(ir.data(), b.ir.data(), ir.size() * 4) == 0) &&
           bits(peak, b.peak) && bits(sweep, b.sweepSec) && pre == b.pre;
}
static const char* diff(const StoredPoint& a, const StoredPoint& b) {
    const auto& [id, ch, raw, rl, rr, snr, peak, lr, lrBass, irs, hasIr, pre, chain, hasChain, meta, added, phone, hum, humBands, noise] = a;
    const auto& [lv, ld, lp] = lr;
    const auto& [bv, bn, bi, bl] = lrBass;
    const auto& [at, mid, mname, cal, out, algo, restored] = meta;
    (void)hasIr;      // az újraszámoló másolat jelzője, nem mentődik
    (void)restored;   // a betöltés állítja
    if (added != b.added) return "added";
    if (phone != b.phoneMic) return "phoneMic";
    if (hum.hz != b.hum.hz || !bits(hum.effectDb, b.hum.effectDb) || hum.removed != b.hum.removed || hum.rejected != b.hum.rejected) return "hum";
    if (humBands.size() != b.humBands.size()) return "humBands száma";
    for (size_t i = 0; i < humBands.size(); ++i) {
        const auto& [lo, hi, line] = humBands[i];
        if (!bits(lo, b.humBands[i].loHz) || !bits(hi, b.humBands[i].hiHz) || !bits(line, b.humBands[i].lineHz)) return "humBands";
    }
    {
        const auto& [ok, reason, curveN, sigma, win, segs, res, trust, unc, lines, checked, fHz, fPow] = noise;
        const NoiseProfile& n = b.noise;
        (void)reason; (void)sigma;   // nem mentődik
        if (ok != n.ok) return "noise.ok";
        if (ok && (!same(curveN, n.curve) || !bits(win, n.windowMs) || segs != n.segments || !bits(res, n.resolutionHz) || !bits(trust, n.trustLowHz) ||
                   unc != n.uncertain || checked != n.linesChecked || fHz != n.floorHz || fPow != n.floorPow || lines.size() != n.lines.size()))
            return "noise";
        for (size_t i = 0; ok && i < lines.size(); ++i) {
            const auto& [hz, he, db, amp, mains, harm, bef, aft, inIr, u] = lines[i];
            const SteadyNoise& m = n.lines[i];
            (void)inIr;   // a zengéslista számolja
            if (!bits(hz, m.hz) || !bits(he, m.hzErr) || !bits(db, m.lineDb) || !bits(amp, m.irAmp) || mains != m.mainsHz || harm != m.harmonic ||
                bef != m.before || aft != m.after || u != m.uncertain)
                return "noise.lines";
        }
    }
    if (id != b.id) return "id";
    if (ch != b.channel) return "channel";
    if (!same(raw, b.rawResponse)) return "rawResponse";
    if (!same(rl, b.rawLeft)) return "rawLeft";
    if (!same(rr, b.rawRight)) return "rawRight";
    if (!bits(snr, b.snrDb)) return "snrDb";
    if (!bits(peak, b.peakLevelDbfs)) return "peakLevelDbfs";
    if (lv != b.lr.valid || (lv && (!bits(ld, b.lr.delayMs) || lp != b.lr.polarityDiffers))) return "lr";
    if (bv != b.lrBass.valid || (bv && (!bits(bn, b.lrBass.jNormal) || !bits(bi, b.lrBass.jInverted) || bl != b.lrBass.level)))
        return "lrBass";
    if (irs.size() != b.irs.size()) return "irs száma";
    for (size_t i = 0; i < irs.size(); ++i) if (!same(irs[i], b.irs[i])) return "irs";
    if (!bits(pre, b.chainPreampDb)) return "chainPreampDb";
    if (hasChain != b.hasChain || (hasChain && !same(chain, b.chain))) return "chain";
    if (at != b.meta.measuredAt || mid != b.meta.micId || mname != b.meta.micName || cal != b.meta.calId ||
        out != b.meta.outputName || algo != b.meta.algo)
        return "meta";
    return nullptr;
}
static const char* diff(const MeasState& a, const MeasState& b) {
    const auto& [pts, vpts, hist, aux, cfg, hasCfg, next] = a;
    const auto& [raw, hum] = aux;
    if (pts.size() != b.points.size() || vpts.size() != b.verifyPoints.size()) return "pontok száma";
    for (size_t i = 0; i < pts.size(); ++i) if (const char* d = diff(pts[i], b.points[i])) return d;
    for (size_t i = 0; i < vpts.size(); ++i) if (const char* d = diff(vpts[i], b.verifyPoints[i])) return d;
    if (hist.size() != b.history.size()) return "körök száma";
    for (size_t i = 0; i < hist.size(); ++i) {
        const auto& [c, hc, r, l, rr, p, pl, pr] = hist[i];   // p, pl, pr: nem mentődik (K23)
        (void)p; (void)pl; (void)pr;
        const VerifySet& h = b.history[i];
        if (hc != h.hasChain || (hc && !same(c, h.chain)) || !same(r, h.raw) || !same(l, h.rawL) || !same(rr, h.rawR)) return "history";
    }
    if (raw.state != b.aux.raw.state || raw.hrRequest != b.aux.raw.hrRequest || raw.hrRawInit != b.aux.raw.hrRawInit ||
        raw.reported != b.aux.raw.reported || raw.fx.fx != b.aux.raw.fx.fx || raw.fx.eqApo != b.aux.raw.fx.eqApo ||
        raw.fx.vendorApos != b.aux.raw.fx.vendorApos)
        return "aux.raw";
    if (hum.hz != b.aux.hum.hz || !bits(hum.effectDb, b.aux.hum.effectDb) || hum.removed != b.aux.hum.removed || hum.rejected != b.aux.hum.rejected)
        return "aux.hum";
    if (hasCfg != b.hasCfg || det::configJson(cfg) != det::configJson(b.cfg) || !same(cfg.micCal, b.cfg.micCal)) return "config";
    if (next != b.nextPointId) return "nextPointId";
    return nullptr;
}

// ---- mesterséges állapot, minden mező kitöltve

struct Rng {
    uint32_t s = 1;
    uint32_t u() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(u() / 4294967296.0); }
};
static std::vector<FreqPoint> curve(Rng& r, size_t n) {
    std::vector<FreqPoint> c(n);
    for (size_t i = 0; i < n; ++i) c[i] = { 20.0f * std::pow(1000.0f, static_cast<float>(i) / n), r.f(-80, 20), r.f(-180, 180) };
    return c;
}
static ChainEq chain(Rng& r) {
    ChainEq c;
    c.eqOn = c.split = true;
    for (int i = 0; i < 3; ++i) {
        ee_analyzer::EqBandPod b;
        b.type = i + 1; b.mode = i; b.slope = 3 - i; b.freq = r.f(20, 20000); b.gainDb = r.f(-20, 6); b.q = r.f(0.3f, 9); b.width = r.f(1, 5);
        b.reserved = i * 7;
        (i < 2 ? c.bands : c.bandsR).push_back(b);
    }
    return c;
}
/** Az azonosítóból számolt impulzusválasz: a tartalma bármelyik folyamatban ellenőrizhető. */
static std::vector<float> irOf(int id, int ch, size_t n) {
    Rng r{ static_cast<uint32_t>(id * 7919 + ch * 104729 + 1) };
    std::vector<float> v(n);
    for (auto& x : v) x = r.f(-1, 1);
    return v;
}
static StoredPoint point(int id, bool verify, size_t irSamples = 4000) {
    Rng r{ static_cast<uint32_t>(id * 31337 + 5) };
    StoredPoint p;
    p.id = id;
    p.channel = "both";
    p.rawResponse = curve(r, 60);
    p.rawLeft = curve(r, 60);
    p.rawRight = curve(r, 60);
    p.snrDb = r.f(20, 60);
    p.peakLevelDbfs = r.f(-30, -3);
    p.lr = { true, 0.1 + id / 3.0, true };
    p.lrBass = { true, 1.0 / (id + 2), 1.0 - 0.1 / id, static_cast<LrPolarityLevel>(id / 2 % 4) };
    if (irSamples > 0) {
        p.irs.push_back({ "left", irOf(id, 0, irSamples), irSamples / 7.0, 1.0 / 3.0, irSamples / 8 });
        p.irs.push_back({ "right", irOf(id, 1, irSamples), irSamples / 9.0, 1.0 / 3.0, irSamples / 10 });
    }
    if (verify) {
        p.chainPreampDb = r.f(-9, 0);
        p.chain = chain(r);
        p.hasChain = true;
    }
    p.meta = { 1700000000LL + id, "usb-\"mic\"\\1", "Mérő mikrofon Ő", std::string(64, 'a'), "Külső DAC", 0, false };
    return p;
}
/** A csend elemzése a pont "raw" görbéjének rácsán, minden mentett mező kitöltve. */
static NoiseProfile noiseFor(const std::vector<FreqPoint>& raw) {
    Rng r{ 777 };
    NoiseProfile n;
    n.ok = true;
    for (const auto& p : raw) {
        n.curve.push_back({ p.freq, r.f(-90, -20), 0.0f });
        n.floorHz.push_back(p.freq);
        n.floorPow.push_back(static_cast<float>(1e-12 * r.f(0.1f, 9.0f)));
    }
    n.windowMs = 400.0 / 3.0;
    n.segments = 3;
    n.resolutionHz = 10.0 / 3.0;
    n.trustLowHz = 30.0 + 0.1;
    n.uncertain = n.linesChecked = true;
    n.lines.push_back({ 49.97 + 0.1 + 0.2, 0.05, 31.0 / 3.0, 1.0 / 7e5, 50, 1, Seen::Yes, Seen::Yes, false, false });
    n.lines.push_back({ 87.3, 0.4, 13.0, 1e-7, 0, 0, Seen::Yes, Seen::No, false, true });
    return n;
}
static MeasState fullState() {
    Rng r{ 99 };
    MeasState s;
    for (int id : { 1, 2, 4 }) s.points.push_back(point(id, false));
    for (int id : { 5, 6 }) s.verifyPoints.push_back(point(id, true));
    // szélső értékek: NaN, −0, denormális, a legnagyobb véges és a kerekítésre érzékeny szám
    s.points[0].rawResponse[3].magDb = NAN;
    s.points[0].rawResponse[4].magDb = -0.0f;
    s.points[0].rawResponse[5].magDb = 1.4e-45f;
    s.points[0].rawResponse[6].magDb = std::nextafter(0.1f, 1.0f);
    s.points[1].snrDb = NAN;
    s.points[1].chainPreampDb = NAN;
    s.points[1].meta.micId = "remote:phone:abc:usb:mic";   // K30: a telefonos jelleg betöltés után is megvan
    s.points[1].phoneMic = true;
    s.points[1].added = s.points[2].added = s.verifyPoints[1].added = true;
    s.points[0].hum = { 50, 0.1 + 0.2, false, true };        // a pont saját brummja és a védett sávjai
    s.points[0].humBands = { { std::nextafter(46.1f, 50.0f), 54.3f, 50.0f }, { 97.7f, 102.9f, 100.0f } };
    s.points[1].hum = { 60, NAN, true, false };              // kivont brumm: sáv nélkül
    s.verifyPoints[0].hum = { 50, 1.5, false, false };
    s.verifyPoints[0].humBands = { { 47.0f, 53.0f, 50.0f } };
    s.points[0].noise = noiseFor(s.points[0].rawResponse);
    s.verifyPoints[1].noise = noiseFor(s.verifyPoints[1].rawResponse);
    s.points[2].lr = {};
    s.points[2].lrBass = {};
    s.points[2].irs.clear();
    s.points[2].irs.push_back({ "mono", irOf(4, 2, 1234), 0.1 + 0.2, 0.7, 17 });
    s.history.push_back({ chain(r), true, curve(r, 40), curve(r, 40), curve(r, 40) });
    s.history.push_back({ {}, false, curve(r, 40), {}, {} });
    s.aux.raw = { MicRawState::Failed, INT32_MIN, static_cast<int32_t>(0x80070057), RawReported::No, { MicFx::On, true, 5 } };
    s.aux.hum = { 50, 0.1 + 0.2, true, true };
    s.cfg.channel = "right";
    s.cfg.durationSec = 1.7f;
    s.cfg.tailSec = 2.1f;
    s.cfg.keepIr = s.cfg.removeHum = s.cfg.customTargetParams = true;
    s.cfg.smoothingFraction = -1;
    s.cfg.targetType = "room_warm";
    s.cfg.targetBassDb = 5.1f;
    s.cfg.targetTrebleDb = -2.3f;
    s.cfg.targetKneeHz = 133.3f;
    s.cfg.micCal = curve(r, 30);
    s.cfg.calId = std::string(64, 'b');
    s.cfg.calFile = "mérő \"90°\".txt";
    s.cfg.calAngle = 90;
    s.hasCfg = true;
    s.nextPointId = 12;
    return s;
}

/** Betöltés az impulzusválaszokkal együtt, ahogy a mentőszál csinálja. */
static SaveState loadAll(MeasurementStore& st, MeasState& s) {
    const SaveState r = st.load(s);
    for (auto* list : { &s.points, &s.verifyPoints })
        for (auto& p : *list)
            for (auto it = p.irs.begin(); it != p.irs.end();)
                it = st.loadIr(det::irFileName(p.id, it->channel), it->ir) ? it + 1 : p.irs.erase(it);
    return r;
}
static SaveState loadAll(const fs::path& dir, MeasState& s, MeasStoreOptions o = {}) {
    MeasurementStore st(u8(dir), std::move(o));
    return loadAll(st, s);
}

/** A program naplója (stderr) a teszt közben. */
struct LogCapture {
    std::stringstream text;
    std::streambuf* old;
    LogCapture() : old(std::cerr.rdbuf(text.rdbuf())) {}
    ~LogCapture() { std::cerr.rdbuf(old); }
};
/** A naplóba név, fájlnév, útvonal nem kerülhet (a hibajelentés a napló végét viszi). */
static void checkLogClean(const std::string& log) {
    for (const char* bad : { "mikrofon", "Mikrofon", "DAC", "usb-", ".ir", ".json", "/", "\\", "mérő" })
        CHECK(log.find(bad) == std::string::npos, "a naplóban nem lehet „%s”: %s", bad, log.c_str());
}

static void roundTrip() {
    std::printf("[P1] Megőrzés: minden mező bitre azonos visszaolvasás után\n");
    const fs::path dir = newDir("kör");
    const MeasState a = fullState();
    {
        MeasurementStore st(u8(dir), {});
        MeasState none;
        CHECK(st.load(none) == SaveState::None && none.points.empty() && none.nextPointId == 1, "üres mappa: üres indulás");
        CHECK(st.save(a).state == SaveState::Saved, "mentés");
    }
    MeasState b;
    CHECK(loadAll(dir, b) == SaveState::Saved, "betöltés");
    const char* d = diff(a, b);
    CHECK(!d, "eltérő mező: %s", d);
    CHECK(b.points[0].noise.ok && b.points[0].noise.lines.size() == 2 && !b.points[1].noise.ok, "a csend elemzése visszajön, ahol volt");
    {
        // Régi mentés (a mező nélkül) és hibás zajelemzés: a mérés betöltődik, a pont zajgörbe nélkül ép
        const std::string text = slurp(dir / "session.json");
        const size_t at = text.find(",\"noise\":{"), end = text.find("]]}", at) + 3;
        CHECK(at != std::string::npos && end > at + 100, "a lista tartalmazza a zajelemzést");
        const std::string field = text.substr(at, end - at);
        auto put = [&](const std::string& to) { std::string t = text; return t.replace(at, field.size(), to); };
        auto sub = [&](const std::string& from, const std::string& to) {
            std::string f = field;
            const size_t p = f.find(from);
            CHECK(p != std::string::npos, "a teszt mintája megvan: %s", from.c_str());
            return put(f.replace(p, from.size(), to));
        };
        const std::string bad[] = { put(""), put(",\"noise\":7"), put(",\"noise\":{}"), sub("\"db\":[", "\"db\":[1,"),
                                    sub("\"floor\":[", "\"floor\":[-1,"), sub("\"segments\":3", "\"segments\":0.5"),
                                    sub("\"lines\":[[", "\"lines\":[[1],["), sub(",50,1,2,2,", ",50,1,3,2,"), sub("\"uncertain\":true", "\"uncertain\":1") };
        for (const std::string& t : bad) {
            const fs::path d2 = newDir("zaj");
            spit(d2 / "session.json", t);
            MeasState s2;
            MeasurementStore st2(u8(d2), {});
            CHECK(st2.load(s2) == SaveState::Saved && s2.points.size() == 3 && !s2.points[0].noise.ok && s2.verifyPoints[1].noise.ok &&
                      same(s2.points[0].rawResponse, a.points[0].rawResponse),
                  "zajelemzés nélkül vagy hibással is ép a mérés");
        }
    }
    CHECK(b.points[0].meta.restored && b.verifyPoints[1].meta.restored, "a visszatöltött pontok jelöltek");
    const std::set<std::string> want{ "session.json", "p1-left.ir", "p1-right.ir", "p2-left.ir", "p2-right.ir", "p4-mono.ir",
                                      "p5-left.ir", "p5-right.ir", "p6-left.ir", "p6-right.ir" };
    CHECK(names(dir) == want, "a várt fájlok: %s", join(names(dir)).c_str());
#ifndef _WIN32
    struct stat sb {};
    ::stat(dir.c_str(), &sb);
    CHECK((sb.st_mode & 0777) == 0700, "a mappa joga 0700 (%o)", sb.st_mode & 0777);
    for (const auto& n : names(dir)) {
        ::stat((dir / n).c_str(), &sb);
        CHECK((sb.st_mode & 0777) == 0600, "a fájlok joga 0600 (%s: %o)", n.c_str(), sb.st_mode & 0777);
    }
#endif
    // Újramentés a már lemezen lévő impulzusválaszok adata nélkül: a hivatkozás megmarad, .ir nem íródik újra
    int irWrites = 0;
    MeasStoreOptions o;
    o.fault = [&](const char* step, const fs::path& t) {
        if (std::string(step) == "open" && t.extension() == ".ir") ++irWrites;
        return Status::Ok;
    };
    MeasurementStore st(u8(dir), o);
    MeasState c;
    st.load(c);
    c.cfg.targetBassDb = 1.5f;
    CHECK(st.save(c).state == SaveState::Saved && irWrites == 0, "a célgörbe mentése nem ír impulzusválaszt (%d)", irWrites);
    MeasState e;
    loadAll(dir, e);
    CHECK(e.cfg.targetBassDb == 1.5f && e.points[0].irs.size() == 2 && same(e.points[0].irs[1], a.points[0].irs[1]), "a hivatkozások megmaradtak");
}

/** Megszakítás (összeomlás) és hiba minden írási lépésnél. */
static void interrupted() {
    std::printf("[P2] Megőrzés: megszakítás és hiba minden írási és törlési lépésnél\n");
    MeasState a = fullState(), b = a;
    b.points.erase(b.points.begin());            // törölt pont + új pont + új beállítás
    b.points.push_back(point(12, false));
    b.nextPointId = 13;
    b.cfg.calFile = "másik.txt";
    int oldStates = 0, newStates = 0, steps = 0;
    for (const Status how : { Status::Crashed, Status::Failed }) {
        for (int at = 0;; ++at) {
            const fs::path dir = newDir("lépés");
            CHECK(MeasurementStore(u8(dir), {}).save(a).state == SaveState::Saved, "kiinduló mentés");
            int calls = 0;
            bool fired = false;
            MeasStoreOptions o;
            o.fault = [&](const char*, const fs::path&) {
                if (calls++ != at) return Status::Ok;
                fired = true;
                return how;
            };
            MeasurementStore st(u8(dir), o);
            MeasState cur;
            st.load(cur);
            LogCapture log;
            const auto r = st.save(b);
            checkLogClean(log.text.str());
            if (!fired) {
                CHECK(r.state == SaveState::Saved, "hiba nélkül mentve");
                break;
            }
            ++steps;
            MeasurementStore after(u8(dir), {});
            MeasState got;
            CHECK(loadAll(after, got) == SaveState::Saved, "a(z) %d. lépésnél megszakítva is betölthető", at);
            // A mappában maradt új .ir után az azonosító szándékosan továbblép (a fájl nem íródhat felül)
            CHECK(got.nextPointId == 12 || got.nextPointId == 13, "az azonosító: %d", got.nextPointId);
            MeasState old = a;
            old.nextPointId = got.nextPointId;
            const bool isOld = !diff(old, got), isNew = !diff(b, got);
            CHECK(isOld || isNew, "a(z) %d. lépésnél: a régi (%s) vagy az új (%s) állapot ép", at, diff(a, got), diff(b, got));
            (isOld ? oldStates : newStates)++;
            // az induló motor eltakarítja a maradékot, és a mentés folytatható
            after.removeLeftovers();
            const std::set<std::string> n = names(dir);
            CHECK(n.size() == 1 + 9u && !n.count("p12-left.ir.tmp") && !n.count("session.json.tmp"), "nincs árva fájl: %s", join(n).c_str());
            CHECK(after.save(b).state == SaveState::Saved, "a mentés megismételhető");
            MeasState again;
            loadAll(dir, again);
            CHECK(!diff(b, again) && names(dir).size() == 10, "a megismételt mentés teljes: %s", join(names(dir)).c_str());
        }
    }
    std::printf("   -> %d megszakítás: %d× a régi, %d× az új állapot\n", steps, oldStates, newStates);
    CHECK(oldStates >= 8 && newStates >= 2, "a megszakítás a lista cseréje elé és mögé is esett");
}

static void damaged() {
    std::printf("[P3] Megőrzés: csonka, hibás, túl nagy és újabb verziójú fájlok, idegen fájlnevek\n");
    const MeasState a = fullState();
    const fs::path src = newDir("ép");
    MeasurementStore(u8(src), {}).save(a);
    const std::string good = slurp(src / "session.json");
    LogCapture log;

    // csonkítás és véletlen bájthibák: soha nem omlik össze; ami nem tölthető be, félreteszi
    Rng r{ 4242 };
    const fs::path dir = newDir("hibás");
    int bad = 0, ok = 0;
    for (int i = 0; i < 500; ++i) {
        fs::remove_all(dir);
        std::string t = good;
        if (i < 100) t.resize(t.size() * i / 100);
        else for (int k = 0; k < 1 + i % 4; ++k) t[r.u() % t.size()] = static_cast<char>(i % 2 ? "0123456789{}[],:\"-e"[r.u() % 19] : r.u());
        spit(dir / "session.json", t);
        MeasurementStore st(u8(dir), {});
        MeasState s;
        const SaveState res = st.load(s);
        if (res == SaveState::Corrupt) {
            ++bad;
            CHECK(s.points.empty() && s.nextPointId == 1 && slurp(dir / "session.json.bad") == t && !fs::exists(dir / "session.json"),
                  "a hibás lista .bad néven megmarad, az indulás üres");
        } else if (res == SaveState::Saved) {
            ++ok;
        } else {
            CHECK(res == SaveState::NewerVersion, "váratlan állapot");
        }
    }
    CHECK(bad > 150, "a hibák többsége észlelt (%d hibás, %d olvasható)", bad, ok);

    // célzott hibák
    auto swap = [&](const std::string& from, const std::string& to) {
        std::string t = good;
        const size_t p = t.find(from);
        CHECK(p != std::string::npos, "a teszt mintája megvan: %s", from.c_str());
        return t.replace(p, from.size(), to);
    };
    std::string many = "{\"v\":1,\"kind\":\"room\",\"rate\":48000,\"next_point_id\":500,\"aux\":";
    many += det::auxJson({}) + ",\"verify_history\":[],\"verify_points\":[],\"points\":[";
    for (int i = 1; i <= 101; ++i) many += (i > 1 ? "," : "") + det::pointJson(point(i, false, 0), "");
    many += "]}";
    const struct { const char* what; std::string text; } cases[] = {
        { "üres fájl", "" },
        { "végtelen szám", swap("\"snr_db\":", "\"snr_db\":1e999,\"x\":") },
        { "szám helyett szöveg", swap("\"next_point_id\":12", "\"next_point_id\":\"12\"") },
        { "ismétlődő azonosító", swap("{\"id\":2,", "{\"id\":1,") },
        { "hiányzó kalibrációs görbe pontja", swap("\"cal\":{\"f\":[", "\"cal\":{\"f\":[20,") },
        { "verzió nélkül", swap("\"v\":1,", "") },
        { "más fajta", swap("\"room\"", "\"more\"") },
        { "fordított brummsáv", swap(",100]]}", ",100],[53,47,50]]}") },
        { "brummsáv szám nélkül", swap(",100]]}", ",\"100\"]]}") },
        { "101 pont", many },
        { "8 MB fölött", good + std::string(8u << 20, ' ') },
    };
    for (const auto& c : cases) {
        fs::remove_all(dir);
        spit(dir / "session.json", c.text);
        spit(dir / "p1-left.ir", "x");
        MeasState s;
        MeasurementStore st(u8(dir), {});
        CHECK(st.load(s) == SaveState::Corrupt && s.points.empty() && s.nextPointId == 2, "%s: hibás, üres indulás", c.what);
        CHECK(fs::exists(dir / "session.json.bad") && fs::exists(dir / "p1-left.ir"), "%s: a fájlok megmaradnak", c.what);
        // a következő mentés után újra rendben
        MeasState n;
        n.points.push_back(point(s.nextPointId, false));
        n.nextPointId = s.nextPointId + 1;
        CHECK(st.save(n).state == SaveState::Saved, "%s: utána menthető", c.what);
        MeasState back;
        CHECK(loadAll(dir, back) == SaveState::Saved && !diff(n, back), "%s: és visszatölthető", c.what);
    }

    // impulzusválasz: csonka, sérült, hiányzó, idegen név, más ráta: a pont és a görbéje megmarad
    auto copySrc = [&] { fs::remove_all(dir); fs::create_directories(dir.parent_path()); fs::copy(src, dir); };
    auto expectIrs = [&](const char* what, size_t left) {
        MeasState s;
        CHECK(loadAll(dir, s) == SaveState::Saved && s.points.size() == 3 && same(s.points[0].rawResponse, a.points[0].rawResponse), "%s: a pont megvan", what);
        CHECK(s.points[0].irs.size() == left && s.points[1].irs.size() == (left == 0 ? 0 : 2), "%s: %zu impulzusválasz maradt", what, s.points[0].irs.size());
    };
    copySrc();
    fs::resize_file(dir / "p1-left.ir", 100);
    expectIrs("csonka .ir", 1);
    copySrc();
    { std::string t = slurp(dir / "p1-right.ir"); t[5000] ^= 1; spit(dir / "p1-right.ir", t); }
    expectIrs("egy bitben sérült .ir", 1);
    copySrc();
    fs::remove(dir / "p1-left.ir");
    expectIrs("hiányzó .ir", 1);
    copySrc();
    spit(dir / "session.json", swap("p1-left.ir", "../p1-left.ir"));
    fs::copy(dir / "p1-left.ir", dir.parent_path() / "p1-left.ir", fs::copy_options::overwrite_existing);
    expectIrs("útvonal a fájlnévben", 1);
    spit(dir / "session.json", swap("p1-left.ir", "p2-left.ir"));
    expectIrs("másik pont fájlja", 1);
    spit(dir / "session.json", swap("\"rate\":48000", "\"rate\":96000"));
    expectIrs("más mintavétel", 0);
    CHECK(fs::exists(dir.parent_path() / "p1-left.ir"), "a mappán kívüli fájl érintetlen");

    // ismeretlen mező, azonos verzió: kihagyja
    spit(dir / "session.json", swap("\"kind\":\"room\"", "\"kind\":\"room\",\"jövő\":[1,{\"a\":null}]"));
    { MeasState s; CHECK(loadAll(dir, s) == SaveState::Saved && !diff(a, s), "ismeretlen mező kihagyva"); }

    // régi mentés, a pontonkénti brumm előttről: a "hum" mező nélkül; minden más megvan, a pontnak nincs védett sávja
    {
        std::string t = good;
        int cut = 0;
        for (size_t p; (p = t.find(",\"hum\":{")) != std::string::npos; ++cut) t.erase(p, t.find("]}", p) + 2 - p);
        CHECK(cut == 3 && t.find("\"hum\"") == std::string::npos, "régi mentés: %d brummos pont mezője kivéve", cut);
        spit(dir / "session.json", t);
        MeasState want = a, s;
        for (auto* list : { &want.points, &want.verifyPoints }) for (auto& p : *list) { p.hum = {}; p.humBands.clear(); }
        CHECK(loadAll(dir, s) == SaveState::Saved, "régi mentés: betöltve");
        CHECK(!diff(want, s), "régi mentés: eltérő mező: %s", diff(want, s));
    }

    // újabb verzió: félreteszi, a hozzá tartozó .ir fájlokat a takarítás és az új mérés sem bántja; kétszer is
    copySrc();
    const std::string newer = swap("\"v\":1", "\"v\":2");
    for (const char* aside : { "session-newer.json", "session-newer-2.json" }) {
        spit(dir / "session.json", newer);
        MeasurementStore st(u8(dir), {});
        MeasState s;
        CHECK(st.load(s) == SaveState::NewerVersion && s.points.empty() && slurp(dir / aside) == newer, "újabb verzió: %s", aside);
        st.removeLeftovers();
        MeasState n;
        n.points.push_back(point(s.nextPointId, false));
        n.nextPointId = s.nextPointId + 1;
        CHECK(n.points[0].id > 6 && st.save(n).state == SaveState::Saved, "új mérés az újabb verzió mellé (azonosító: %d)", n.points[0].id);
        CHECK(slurp(dir / "p1-left.ir") == slurp(src / "p1-left.ir") && fs::exists(dir / "p6-right.ir"), "az újabb verzió fájljai megmaradtak");
        CHECK(st.save({}).state == SaveState::Saved && fs::exists(dir / "p1-left.ir") && fs::exists(dir / aside), "az összes törlése után is");
    }
    // idegen fájlokhoz a takarítás nem nyúl
    for (const char* n : { "p01-left.ir", "p0-left.ir", "p9-bal.ir", "jegyzet.txt", "p9-left.ir.txt", "más.json.tmp" }) spit(dir / n, "x");
    spit(dir / "p999-left.ir", "x");
    MeasurementStore st(u8(dir), {});
    MeasState s;
    st.load(s);
    CHECK(s.nextPointId == 1000, "az azonosító a mappában talált fájlokon túl folytatódik (%d)", s.nextPointId);
    st.removeLeftovers();
    const auto n = names(dir);
    CHECK(!n.count("p999-left.ir") && n.count("p01-left.ir") && n.count("p0-left.ir") && n.count("p9-bal.ir") && n.count("jegyzet.txt") &&
              n.count("p9-left.ir.txt") && n.count("más.json.tmp"),
          "csak a saját árva fájl törlődik: %s", join(n).c_str());
    checkLogClean(log.text.str());
}

static void limits() {
    std::printf("[P4] Megőrzés: 100 pont, 64 MB, betelt lemez\n");
    const fs::path dir = newDir("határ");
    MeasStoreOptions o;
    o.maxTotalBytes = 100000;   // egy pont ~32 000 bájt impulzusválasz + a lista
    uint64_t freeB = UINT64_MAX;
    o.freeBytes = [&](const fs::path&) { return freeB; };
    MeasurementStore st(u8(dir), o);
    MeasState s = {}, got;
    for (int i = 1; i <= 4; ++i) s.points.push_back(point(i, false));
    s.nextPointId = 5;
    LogCapture log;
    CHECK(st.save(s).state == SaveState::Full, "a határ fölötti pontnál full");
    CHECK(loadAll(dir, got, o) == SaveState::Saved && got.points.size() == 2 && got.points[1].id == 2 && !diff(s.points[1], got.points[1]),
          "a régebbi pontok maradnak (%zu)", got.points.size());
    uint64_t total = 0;
    for (const auto& e : fs::directory_iterator(dir)) total += fs::file_size(e.path());
    CHECK(total <= o.maxTotalBytes, "a mappa a határon belül (%llu)", static_cast<unsigned long long>(total));
    s.points.erase(s.points.begin());
    CHECK(st.save(s).state == SaveState::Full && loadAll(dir, got, o) == SaveState::Saved && got.points.back().id == 3, "törlés után a kimaradt pont is bekerül");

    freeB = 50ull << 20;
    s.points.pop_back();
    s.points.push_back(point(9, false, 100));
    CHECK(st.save(s).state == SaveState::Failed, "100 MB szabad hely alatt nem ment új pontot");
    CHECK(loadAll(dir, got, o) == SaveState::Saved && got.points.size() == 2 && got.points[0].id == 2, "a korábbi mentés ép");
    s.points = { point(2, false) };
    CHECK(st.save(s).state == SaveState::Saved && loadAll(dir, got, o) == SaveState::Saved && got.points.size() == 1 && !fs::exists(dir / "p3-left.ir"),
          "törölni ekkor is lehet");

    // az alapértékek: 101. pont, túl hosszú impulzusválasz
    const fs::path d2 = newDir("száz");
    MeasState many;
    for (int i = 1; i <= 101; ++i) many.points.push_back(point(i, false, 0));
    many.nextPointId = 102;
    CHECK(MeasurementStore(u8(d2), {}).save(many).state == SaveState::Full && loadAll(d2, got) == SaveState::Saved && got.points.size() == 100, "100 pont");
    MeasState longIr;
    longIr.points = { point(1, false, 8 * 48000 + 1), point(2, false, 100) };
    longIr.nextPointId = 3;
    CHECK(MeasurementStore(u8(d2), {}).save(longIr).state == SaveState::Full && loadAll(d2, got) == SaveState::Saved && got.points.size() == 1 && got.points[0].id == 2,
          "8 s-nál hosszabb impulzusválasz nem mentődik, a többi pont igen");
    const MeasStoreOptions def;
    CHECK(def.maxPoints == 100 && def.maxTotalBytes == 64ull * 1024 * 1024 && def.minFreeBytes == 100ull * 1024 * 1024, "a jóváhagyott határok");

    // az összes törlése akkor is törli a listát, ha írni már nem lehet
    MeasStoreOptions of;
    of.fault = [](const char* step, const fs::path&) { return std::string(step) == "sync" ? Status::Failed : Status::Ok; };
    MeasurementStore sf(u8(d2), of);
    sf.load(got);
    CHECK(sf.save({}).state == SaveState::Saved && names(d2).empty(), "betelt lemezen is törölhető minden: %s", join(names(d2)).c_str());
    checkLogClean(log.text.str());
}

// ---- a valódi mérésvezénylővel

static std::string lastPost(FakeWorld& w, const char* type) {
    const std::string key = std::string("\"type\":\"") + type + "\"";
    std::lock_guard<std::mutex> lk(w.mu);
    for (auto it = w.posts.rbegin(); it != w.posts.rend(); ++it) if (it->find(key) != std::string::npos) return *it;
    return {};
}
static void clearPosts(FakeWorld& w) { std::lock_guard<std::mutex> lk(w.mu); w.posts.clear(); }
static std::string without(std::string s, const std::string& part) {
    for (size_t p; (p = s.find(part)) != std::string::npos;) s.erase(p, part.size());
    return s;
}
static bool waitIdle(MeasurementSession& s) {
    for (int i = 0; i < 3000 && s.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return !s.busy();
}
static std::string measure(FakeWorld& w, MeasurementSession& s, const MeasureConfig& c, bool append, bool verify = false) {
    clearPosts(w);
    std::string err;
    CHECK(s.startMeasurement(c, "mic1", err, append, verify), "a mérés elindul (%s)", err.c_str());
    const std::string r = waitFor(w, s, "measurement_result", 40.0);
    CHECK(!r.empty(), "van eredmény: %s", lastPost(w, "measurement_error").c_str());
    CHECK(waitIdle(s), "a munkaszál véget ért");
    return r;
}

static void sessionRestart() {
    std::printf("[P5] Megőrzés: 3 mérő és 2 ellenőrző pont, kalibrációval, a mérésvezénylő újraindítása után\n");
    const fs::path dir = newDir("munkamenet");
    FakeWorld w;
    w.roomL.delayMs = 3.0f;
    w.roomR.delayMs = 4.0f;
    ChainEq eq;
    eq.eqOn = true;
    ee_analyzer::EqBandPod band;
    band.freq = 80.0f; band.gainDb = -4.0f; band.q = 2.0f;
    eq.bands = { band };
    auto deps = [&](bool store) {
        SessionDeps d = fakeDeps(w);
        d.chainEq = [&] { return eq; };
        d.outputName = [] { return std::string("Teszt DAC"); };
        if (store) d.storeDir = u8(dir);
        d.storeOptions.tuneDelayMs = 50;
        d.storeOptions.app = "9.9.9";
        return d;
    };
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.keepIr = true;
    cfg.smoothingFraction = 12;
    cfg.targetType = "room_warm";
    cfg.micCal = { { 20.0f, -6.0f, 0.0f }, { 200.0f, 1.0f, 0.0f }, { 2000.0f, 0.0f, 0.0f }, { 20000.0f, 4.0f, 0.0f } };
    cfg.calId = std::string(64, 'c');
    cfg.calFile = "sajat.txt";
    cfg.calAngle = 90;
    LogCapture log;

    std::string before;
    std::vector<std::pair<int, std::string>> irKeys;
    std::vector<StoredIr> irs;
    std::vector<std::string> responses;
    const long long t0 = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    {
        MeasurementSession s(deps(true));
        CHECK(s.persists() && !s.restoredConfig(cfg) && s.saveStateJson().empty(), "üres tárral indul");
        const std::string r1 = measure(w, s, cfg, false);
        CHECK(r1.find("\"save_state\"") == std::string::npos, "az első eredmény a mentés előtt megy ki, állapot nélkül");
        CHECK(jsonNum(r1, "measured_at") >= t0 && r1.find("\"mic_id\":\"mic1\",\"mic_name\":\"Teszt mikrofon\",\"cal_id\":\"ccc") != std::string::npos &&
                  r1.find("\"output_name\":\"Teszt DAC\"") != std::string::npos && r1.find("\"restored\"") == std::string::npos &&
                  r1.find("\"algo_old\"") == std::string::npos &&
                  r1.find("\"tune\":{\"target\":\"room_warm\",\"target_bass_db\":6.00,\"target_treble_db\":-3.00,\"target_knee_hz\":160.00,\"smoothing\":12}") != std::string::npos,
              "az új mezők: %.400s … %s", r1.c_str(), r1.substr(r1.find("\"output_name\""), 200).c_str());
        CHECK(s.waitSaved(5000), "mentve");
        CHECK(waitPosts(w, "\"measurement_result\"", 2, 0.3) == 1, "sikeres mentés után nincs második eredmény");
        CHECK(s.saveStateJson() == ",\"save_state\":\"saved\"" && s.saveStateJson(true).empty(), "az állapot: saved");
        measure(w, s, cfg, true);
        MeasureConfig left = cfg;
        left.channel = "left";
        measure(w, s, left, true);
        measure(w, s, cfg, false, true);
        eq.bands[0].gainDb = -5.0f;   // új lánc: új kör, az előző a körök közé kerül
        measure(w, s, cfg, false, true);
        measure(w, s, cfg, true, true);
        // a híd az utolsó kérés beállításával számol újra
        std::string err;
        clearPosts(w);
        // előbb a mentés vége: amíg tart, az eredményben szándékosan nincs save_state
        CHECK(s.waitSaved(5000) && s.recompute(cfg, err), "újraszámolás a mentés után");
        before = lastPost(w, "measurement_result");
        for (const char* want : { "\"point_count\":3", "\"verify_point_count\":2", "\"verify_round\":2", "\"save_state\":\"saved\"" })
            CHECK(before.find(want) != std::string::npos, "3 mérő, 2 ellenőrző pont, 2. kör, mentve: hiányzik: %s", want);
        for (int id : { 1, 2, 3, 5, 6 })
            for (const char* ch : { "left", "right" }) {
                StoredIr ir;
                if (id == 3 && std::string(ch) == "right") continue;
                CHECK(s.getIr(id, ch, ir), "impulzusválasz: %d %s", id, ch);
                irKeys.emplace_back(id, ch);
                irs.push_back(ir);
                responses.push_back(s.responseJson(id, ch, cfg.micCal));
            }
    }
    const std::string list = slurp(dir / "session.json");
    CHECK(list.find("\"app\":\"9.9.9\"") != std::string::npos && names(dir).size() == 1 + irs.size(), "a lemezen: %s", join(names(dir)).c_str());

    {
        // lassú meghajtó: az induláskor kért eredmény az impulzusválaszok nélkül megy ki, betöltésük után magától jön az új
        SessionDeps d = deps(true);
        d.storeOptions.fault = [](const char* step, const fs::path&) {
            if (std::string(step) == "read") std::this_thread::sleep_for(std::chrono::milliseconds(60));
            return Status::Ok;
        };
        clearPosts(w);
        MeasurementSession s(std::move(d));
        std::string err;
        CHECK(s.recompute(cfg, err), "eredmény a betöltés közben");
        CHECK(lastPost(w, "measurement_result").find("has_ir") == std::string::npos, "addig nincs has_ir");
        CHECK(waitPosts(w, "\"has_ir\":true", 1, 10.0) == 1 && s.waitSaved(5000) && waitPosts(w, "\"measurement_result\"", 3, 0.2) == 2, "utána egy új eredmény has_ir-rel");
    }
    {
        MeasurementSession s(deps(true));
        MeasureConfig rc;
        CHECK(s.restoredConfig(rc), "a mentett beállítás visszajön");
        CHECK(same(rc.micCal, cfg.micCal) && rc.calId == cfg.calId && rc.calFile == cfg.calFile && rc.calAngle == 90 && rc.targetType == "room_warm" &&
                  rc.smoothingFraction == 12 && rc.keepIr,
              "a kalibrációval, a célgörbével és a simítással együtt");
        CHECK(s.waitSaved(5000), "az impulzusválaszok betöltve");
        clearPosts(w);
        std::string err;
        CHECK(s.recompute(rc, err), "újraszámolás a visszatöltött pontokból");
        const std::string after = lastPost(w, "measurement_result");
        CHECK(after.find("\"restored\":true") != std::string::npos, "restored jelzés");
        CHECK(without(after, ",\"restored\":true") == before, "a visszatöltött eredmény betűre azonos (%zu / %zu bájt)", after.size(), before.size());
        for (size_t i = 0; i < irs.size(); ++i) {
            StoredIr ir;
            CHECK(s.getIr(irKeys[i].first, irKeys[i].second, ir) && same(ir, irs[i]), "az impulzusválasz bitre azonos (%d)", irKeys[i].first);
            CHECK(s.responseJson(irKeys[i].first, irKeys[i].second, rc.micCal) == responses[i], "a kalibrált válasz azonos (%d)", irKeys[i].first);
        }
        CHECK(s.responseJson(1, "left", {}) != responses[0], "ellenpróba: kalibráció nélkül más lenne a válasz");
        CHECK(slurp(dir / "session.json") == list, "változatlan újraszámolás nem ír a lemezre");

        // összevont célgörbe-mentés: a csúszka 20 lépése legfeljebb néhány írás, és az utolsó érték marad meg
        MeasureConfig tuned = rc;
        tuned.customTargetParams = true;
        for (int i = 0; i < 20; ++i) { tuned.targetBassDb = 0.25f * i; CHECK(s.recompute(tuned, err), "csúszka"); }
        CHECK(s.waitSaved(5000), "mentve");
        MeasState st;
        loadAll(dir, st);
        CHECK(st.cfg.targetBassDb == 4.75f && st.cfg.customTargetParams && st.points.size() == 3, "az utolsó célgörbe mentve");

        // az új pont azonosítója nem ütközik, és a visszatöltött pontokhoz adódik
        const std::string r = measure(w, s, cfg, true);
        CHECK(r.find("{\"id\":7,") != std::string::npos && r.find("\"point_count\":4") != std::string::npos, "az új pont azonosítója 7");
        CHECK(s.waitSaved(5000) && fs::exists(dir / "p7-left.ir"), "mentve");

        // pont törlése: a lemezről is
        CHECK(s.deletePoint(1, rc, err) && s.deletePoint(5, rc, err) && s.waitSaved(5000), "törlés");
        const auto n = names(dir);
        CHECK(!n.count("p1-left.ir") && !n.count("p1-right.ir") && !n.count("p5-left.ir") && n.count("p2-left.ir"), "a törölt pont fájljai eltűntek: %s", join(n).c_str());
        CHECK(slurp(dir / "session.json").find("\"id\":1,") == std::string::npos, "a listából is");
    }
    {
        MeasurementSession s(deps(true));
        std::string err;
        CHECK(s.pointCount() == 3 && s.verifyPointCount() == 1, "a törölt pontok nem jönnek vissza (%zu, %zu)", s.pointCount(), s.verifyPointCount());
        s.clearPoints();
        // M1: az összes törlése (forget nélkül) a régi mérést az archive almappába menti, a gyökérben csak az üres lista marad
        const std::set<std::string> afterClear{ "archive", "session.json" };
        CHECK(s.waitSaved(5000) && names(dir) == afterClear,
              "az összes törlése után csak az üres lista és az archive marad: %s", join(names(dir)).c_str());
        const std::string t = slurp(dir / "session.json");
        CHECK(t.find("mikrofon") == std::string::npos && t.find("sajat.txt") == std::string::npos && t.find("DAC") == std::string::npos && t.size() < 300,
              "az üres listában nincs mért adat és név: %s", t.c_str());
    }
    {
        MeasurementSession s(deps(true));
        std::string err;
        CHECK(s.pointCount() == 0 && !s.recompute(cfg, err) && err == "NO_POINTS" && s.saveStateJson(true).empty(), "üres indulás, NO_POINTS");
        const std::string r = measure(w, s, cfg, false);
        CHECK(r.find("{\"id\":8,") != std::string::npos, "az azonosító az összes törlése után sem ismétlődik");
    }
    {
        // megőrzés nélkül: egyetlen új mező sincs, és a lemezre semmi nem kerül
        const auto n = names(dir);
        MeasurementSession s(deps(false));
        const std::string r = measure(w, s, cfg, false);
        for (const char* f : { "measured_at", "mic_id", "mic_name", "output_name", "restored", "algo_old", "save_state", "tune" })
            CHECK(r.find("\"" + std::string(f) + "\"") == std::string::npos, "megőrzés nélkül nincs %s", f);
        CHECK(!s.persists() && names(dir) == n, "megőrzés nélkül nincs írás");
    }
    checkLogClean(log.text.str());
}

/** A „room_preserve” cél: a mentés csak a nevét viszi, újraindítás után a pontokból ugyanaz a görbe áll elő. */
static void sessionPreserve() {
    std::printf("[P5b] Megőrzés: hangzást megőrző cél az újraindítás és az ellenőrző mérés után\n");
    const fs::path dir = newDir("hangzas");
    FakeWorld w;
    auto deps = [&] {
        SessionDeps d = fakeDeps(w);
        d.storeDir = u8(dir);
        d.storeOptions.tuneDelayMs = 20;
        return d;
    };
    auto target = [](const std::string& r) {
        const size_t a = r.find("\"target_dbs\":[");
        return a == std::string::npos ? std::string() : r.substr(a, r.find("]", a) - a);
    };
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.targetType = "room_preserve";
    std::string before, err;
    {
        MeasurementSession s(deps());
        before = target(measure(w, s, cfg, false));
        CHECK(before.size() > 200 && before.find_first_of("123456789", 14) != std::string::npos, "a cél nem üres és nem csupa nulla");
        CHECK(target(measure(w, s, cfg, false, true)) == before, "az ellenőrző mérés után a cél ugyanaz");
        CHECK(s.waitSaved(5000), "mentve");
    }
    MeasurementSession s(deps());
    MeasureConfig rc;
    CHECK(s.restoredConfig(rc) && rc.targetType == "room_preserve", "a cél neve visszajön");
    CHECK(s.waitSaved(5000), "betöltve");
    clearPosts(w);
    CHECK(s.recompute(rc, err), "újraszámolás");
    const std::string after = lastPost(w, "measurement_result");
    CHECK(target(after) == before && after.find("\"tune\":{\"target\":\"room_preserve\"") != std::string::npos, "újraindítás után betűre ugyanaz a cél");
    MeasureConfig warm = rc;
    warm.targetType = "room_warm";
    CHECK(s.recompute(warm, err) && target(lastPost(w, "measurement_result")) != before, "ellenpróba: más célnál más a görbe");
}

/** Sikertelen és be nem férő mentés: a mérés eredménye kimegy, utána egy második jelzi a hibát. */
static void sessionFailures() {
    std::printf("[P6] Megőrzés: sikertelen mentés, betelt tár, lassú lemez, hibás lista a mérésvezénylőben\n");
    const fs::path dir = newDir("hiba");
    FakeWorld w;
    std::atomic<bool> broken{ true };
    std::atomic<int> sleepMs{ 0 };
    auto deps = [&] {
        SessionDeps d = fakeDeps(w);
        d.storeDir = u8(dir);
        d.storeOptions.tuneDelayMs = 20;
        d.storeOptions.maxTotalBytes = 200000;
        d.storeOptions.fault = [&](const char* step, const fs::path&) {
            if (sleepMs > 0 && std::string(step) == "open") std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs.load()));
            return broken && std::string(step) == "data" ? Status::Failed : Status::Ok;
        };
        return d;
    };
    MeasureConfig cfg;
    cfg.durationSec = 0.5f;
    cfg.channel = "left";
    std::chrono::steady_clock::time_point t0;
    LogCapture log;
    {
        MeasurementSession s(deps());
        const std::string r = measure(w, s, cfg, false);
        CHECK(r.find("\"save_state\"") == std::string::npos && r.find("\"point_count\":1") != std::string::npos, "az eredmény a mentés hibája mellett is kimegy");
        CHECK(waitPosts(w, "\"save_state\":\"failed\"", 1, 5.0) == 1 && waitPosts(w, "\"measurement_result\"", 3, 0.3) == 2, "egyetlen második eredmény: failed");
        CHECK(names(dir).empty(), "félkész fájl nem marad: %s", join(names(dir)).c_str());
        // a hiba elmúltával a következő újraszámolás menti, és ezt is jelzi
        broken = false;
        clearPosts(w);
        std::string err;
        CHECK(s.recompute(cfg, err) && waitPosts(w, "\"save_state\":\"saved\"", 1, 5.0) == 1, "később sikerül: saved");
        CHECK(fs::exists(dir / "session.json"), "a pont a lemezre került");
        // betelt tár
        MeasureConfig ir = cfg;
        ir.keepIr = true;
        measure(w, s, ir, true);
        CHECK(waitPosts(w, "\"save_state\":\"full\"", 1, 5.0) == 1, "nem fér be: full");
        StoredIr x;
        CHECK(s.pointCount() == 2 && s.getIr(2, "left", x), "a be nem férő pont a memóriában él");
    }
    {
        MeasurementSession s(deps());
        CHECK(s.pointCount() == 1, "újraindítás után a mentett pont van meg");
        // leállítás lassú lemez mellett: legfeljebb ~3 s, összeomlás nélkül
        sleepMs = 4000;
        std::string err;
        CHECK(s.deletePoint(1, cfg, err), "törlés");
        t0 = std::chrono::steady_clock::now();
    }
    const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(waited > 2.5 && waited < 3.9, "a leállás legfeljebb 3 s-ot vár (%.2f s)", waited);
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));   // a leválasztott mentés a saját adatán fejezi be
    sleepMs = 0;
    {
        MeasState st;
        loadAll(dir, st);
        CHECK(st.points.empty(), "a lassú mentés is befejeződött");
        spit(dir / "session.json", "{\"v\":1,");
        MeasurementSession s(deps());
        CHECK(s.pointCount() == 0 && s.saveStateJson(true) == ",\"save_state\":\"corrupt\"", "hibás lista: corrupt, üres indulás");
        const std::string r = measure(w, s, cfg, false);
        CHECK(s.waitSaved(5000) && s.saveStateJson() == ",\"save_state\":\"saved\"" && r.find("\"restored\"") == std::string::npos, "utána az új mérés menthető");
    }
    {
        spit(dir / "session.json", "{\"v\":3}");
        MeasurementSession s(deps());
        CHECK(s.saveStateJson(true) == ",\"save_state\":\"newer_version\"" && fs::exists(dir / "session-newer.json"), "újabb verzió: newer_version");
    }
    checkLogClean(log.text.str());
}

/** A leállás legfeljebb ~3 s-ot vár a lemezre; a leválasztott mentőszál a mérésvezénylőhöz már nem nyúl. */
static void slowShutdown() {
    std::printf("[P7] Megőrzés: leállítás lassú lemez mellett\n");
    const fs::path dir = newDir("lassú");
    std::atomic<int> called{ 0 };
    auto alive = std::make_shared<std::atomic<bool>>(false);
    {
        MeasStoreOptions o;
        o.fault = [](const char* step, const fs::path& t) {
            if (std::string(step) == "open" && t.filename() == "session.json") std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            return Status::Ok;
        };
        auto p = std::make_unique<MeasurementPersister>(u8(dir), o);
        MeasState s;
        p->load(s);
        p->start({ {}, {}, [&] { ++called; } });
        s.points.push_back(point(1, false));
        s.nextPointId = 2;
        p->submit(s);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const auto t0 = std::chrono::steady_clock::now();
        p->shutdown(300);
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(sec >= 0.25 && sec < 1.2, "a várakozás korlátos (%.2f s)", sec);
        p.reset();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    MeasState got;
    CHECK(loadAll(dir, got) == SaveState::Saved && got.points.size() == 1 && called == 0, "a függő írás a leválasztás után is befejeződött, visszahívás nélkül");
    {
        // rendes leállás: a függő mentést (a 2 s-os összevonásban várót is) megvárja
        MeasurementPersister p(u8(dir), {});
        MeasState s;
        p.load(s);
        p.start({});
        s.cfg.targetBassDb = 1.25f;
        p.submitConfig(s.cfg);
        const auto t0 = std::chrono::steady_clock::now();
        p.shutdown(3000);
        CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 1.5, "nem várja ki az összevonás idejét");
    }
    loadAll(dir, got);
    CHECK(got.cfg.targetBassDb == 1.25f && got.points[0].irs.size() == 2, "a leállás előtti célgörbe is mentve");
}

/** Egy erősen terhelt gyermekfolyamat állapota: a k. mentés után a pontok a k-ból számolhatók. */
static MeasState killState(int k) {
    MeasState s;
    for (int id = std::max(1, k - 3); id <= k; ++id) s.points.push_back(point(id, false, 20000));
    s.cfg.calAngle = k % 360;
    s.hasCfg = true;
    s.nextPointId = k + 1;
    return s;
}
static int killChild(const std::string& dir) {
    MeasurementStore st(dir, {});
    MeasState s;
    st.load(s);
    for (int k = s.nextPointId;; ++k) {
        if (st.save(killState(k)).state != SaveState::Saved) return 2;
        std::printf("%d\n", k);
        std::fflush(stdout);
    }
}

static void killedProcess() {
#if defined(__linux__)
    std::printf("[P8] Megőrzés: külön folyamat erőszakos leállítása (SIGKILL) mentés közben\n");
    const fs::path dir = newDir("kill");
    int last = 0, leftovers = 0;
    Rng r{ 77 };
    for (int round = 0; round < 40; ++round) {
        int out[2];
        CHECK(::pipe(out) == 0, "pipe");
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_adddup2(&fa, out[1], 1);
        posix_spawn_file_actions_addclose(&fa, out[0]);
        const std::string d = u8(dir);
        char* argv[] = { const_cast<char*>("test_room"), const_cast<char*>("persist-child"), const_cast<char*>(d.c_str()), nullptr };
        pid_t pid = 0;
        CHECK(::posix_spawn(&pid, "/proc/self/exe", &fa, nullptr, argv, environ) == 0, "a gyermekfolyamat elindul");
        posix_spawn_file_actions_destroy(&fa);
        ::close(out[1]);
        char c = 0;
        CHECK(::read(out[0], &c, 1) == 1, "a gyermekfolyamat ment");   // legalább egy mentés kész
        std::this_thread::sleep_for(std::chrono::microseconds(500 + r.u() % 40000));
        ::kill(pid, SIGKILL);
        std::string text(1, c);
        char buf[256];
        for (ssize_t n; (n = ::read(out[0], buf, sizeof(buf))) > 0;) text.append(buf, static_cast<size_t>(n));
        ::close(out[0]);
        int status = 0;
        ::waitpid(pid, &status, 0);
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL, "a folyamatot a SIGKILL állította le");
        const size_t end = text.rfind('\n');
        const size_t beg = end == std::string::npos || end == 0 ? 0 : text.rfind('\n', end - 1) + 1;
        const int reported = std::atoi(text.c_str() + beg);   // az utolsó, biztosan kész mentés
        MeasurementStore st(d, {});
        MeasState got;
        CHECK(loadAll(st, got) == SaveState::Saved, "%d. leállítás után betölthető", round);
        const int k = got.points.back().id;
        CHECK(got.nextPointId > k, "az azonosító nem ismétlődhet");
        got.nextPointId = k + 1;   // félbemaradt mentés .ir fájlja miatt szándékosan nagyobb is lehet
        CHECK(k >= reported && k <= reported + 1 && k > last, "a kész mentés nem veszett el (jelentett: %d, lemezen: %d)", reported, k);
        const char* df = diff(killState(k), got);
        CHECK(!df, "a(z) %d. állapot ép (eltérés: %s)", k, df);
        const size_t before = names(dir).size();
        st.removeLeftovers();
        CHECK(names(dir).size() == 1 + 2 * got.points.size(), "takarítás után nincs árva fájl: %s", join(names(dir)).c_str());
        leftovers += before != names(dir).size();
        last = k;
    }
    std::printf("   -> 40 leállítás, %d mentés, %d alkalommal maradt eltakarítandó fájl\n", last, leftovers);
#endif
}

/** Mérés, nem teszt: a mentés és a betöltés ideje (test_room persist-time [mappa]). */
static void timing(const char* where) {
    const fs::path dir = where ? det::pathFromUtf8(where) / "measurements" : newDir("idő");
    auto ms = [](auto f) {
        const auto t = std::chrono::steady_clock::now();
        const std::clock_t c = std::clock();
        f();
        return std::pair<double, double>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(),
                                         1000.0 * static_cast<double>(std::clock() - c) / CLOCKS_PER_SEC);
    };
    auto run = [&](const char* what, MeasState s) {
        fs::remove_all(dir);
        std::vector<double> save, cpu, tune, load, irs;
        for (int i = 0; i < 9; ++i) {
            fs::remove_all(dir);
            MeasurementStore st(u8(dir), {});
            const auto a = ms([&] { CHECK(st.save(s).state == SaveState::Saved, "mentés"); });
            s.cfg.targetBassDb += 0.01f;
            const auto b = ms([&] { st.save(s); });
            MeasurementStore rd(u8(dir), {});
            MeasState got;
            const auto c = ms([&] { rd.load(got); });
            const auto d = ms([&] { std::vector<float> v; for (const auto& p : got.points) for (const auto& ir : p.irs) rd.loadIr(det::irFileName(p.id, ir.channel), v); });
            save.push_back(a.first); cpu.push_back(a.second); tune.push_back(b.first); load.push_back(c.first); irs.push_back(d.first);
        }
        uint64_t bytes = 0;
        for (const auto& e : fs::directory_iterator(dir)) bytes += fs::file_size(e.path());
        auto med = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
        auto mx = [](const std::vector<double>& v) { return *std::max_element(v.begin(), v.end()); };
        std::printf("%-28s %7.2f MB (lista %6.0f kB) | teljes mentés %6.1f ms (max %6.1f, CPU %5.1f) | csak lista %5.1f (max %5.1f) | lista betöltése %5.1f (max %5.1f) | IR-ek %5.1f (max %5.1f)\n",
                    what, bytes / 1048576.0, fs::file_size(dir / "session.json") / 1024.0, med(save), mx(save), med(cpu), med(tune), mx(tune), med(load), mx(load), med(irs), mx(irs));
    };
    auto build = [](int n, size_t ir, size_t curvePts) {
        MeasState s;
        for (int i = 1; i <= n; ++i) {
            StoredPoint p = point(i, false, ir);
            Rng r{ static_cast<uint32_t>(i) };
            p.rawResponse = curve(r, curvePts); p.rawLeft = curve(r, curvePts); p.rawRight = curve(r, curvePts);
            s.points.push_back(std::move(p));
        }
        s.hasCfg = true;
        s.nextPointId = n + 1;
        return s;
    };
    run("1 pont, 2 × 0,6 s", build(1, 28800, 480));
    run("5 pont, 2 × 0,6 s", build(5, 28800, 480));
    run("10 pont, 2 × 4 s (zengés)", build(10, 4 * 48000, 480));
}

static void all(bool realTime) {
    roundTrip();
    interrupted();
    damaged();
    limits();
    slowShutdown();
    killedProcess();
    if (!realTime) return;
    sessionFailures();
    sessionRestart();
    sessionPreserve();
}

}  // namespace persist
