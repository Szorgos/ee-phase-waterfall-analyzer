#pragma once
/**
 * @file remote_mic_align.hpp
 * @brief Telefonos felvétel igazítása a motor lejátszásához (K2, 2. lépés): óraeltérés-becslés két pilotjelből,
 *        egyetlen libsoxr-átmintavételezés 48 kHz-re, és időigazítás az első pilot csúcsához.
 *
 * A telefon a saját órájával vesz fel (névleges ráta: pr), a motor a hangkártya órájával játszik (48 kHz). A
 * mérőjel-fájlban két rövid pilot (log sweep) szól ismert helyen: P1 és P2 (48 kHz-es mintában). A felvételben a
 * két pilot távolsága (a telefon mintáiban) d; ha a telefon órája ε-nal gyorsabb, d = (P2 − P1) · pr / 48000 · (1 + ε).
 * A felvételt a pr · (1 + ε) → 48000 arányú átmintavételezés hozza a motor időskálájára; utána az első pilotot újra
 * megkeressük, és a felvételt úgy toljuk, hogy a pilot a fájlbeli helyére (P1) essen. A kimenet 0. mintája így a
 * mérőjel-fájl 0. mintája, mint a helyi mérésnél a framesAtPlay-től vágott felvétel.
 *
 * A pilot a hangszórón át, akusztikusan érkezik: az igazítás a hang terjedési idejét is kiveszi (a mérés késése a
 * pilothoz mért; a measurement_result delay_ms-e úgyis 0).
 *
 * A helyi mikrofon mérése ugyanezt használja a két halk csippanással (K29), saját korlátokkal (AlignLimits).
 *
 * A mérés háttérszálán fut (FFT és soxr), nem a valós idejű szálon.
 */
#include "deconv.hpp"
#include "sweep.hpp"

#include <soxr.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace aqulify::room::remote_align {

constexpr double kPilotF1 = 1000.0;      // a pilot 1–20 kHz-es: a telefon hangszórója és mikrofonja ezt biztosan viszi
constexpr double kPilotF2 = 20000.0;
constexpr double kPilotSec = 0.2;
constexpr double kPilotGapSec = 0.8;     // csend az első pilot után (a pilot és a terem lecsengése)
constexpr double kPilotTailSec = 1.0;    // felvétel a második pilot után
constexpr double kSearchSec = 8.0;       // az első pilotot a felvétel első (P1 + ennyi) másodpercében keressük
constexpr double kMinSnrDb = 15.0;       // a pilot csúcsa ennyivel a korreláció átlagos szintje fölött
constexpr double kMaxDriftPpm = 500.0;   // J8: ennél nagyobb óraeltérésnél a felvétel érvénytelen
constexpr double kSearchDriftPpm = 600.0;// a második pilot keresési ablaka (a küszöb fölött is megtalálja)
constexpr double kSearchSlackSec = 0.05; // ± ennyi a második pilot várt helye körül (a csúcs keresésének ráhagyása)

/** A pilot (48 kHz-en) a mérési amplitúdón. */
inline std::vector<float> pilotSignal(float amp) { return generateLogSweep(kPilotF1, kPilotF2, kPilotSec, 48000, amp); }

/** Egy pilot találata egy szakaszban: a pilot kezdete a szakasz elejéhez képest (tört mintával), és a csúcs aránya. */
struct PilotHit {
    bool ok = false;
    double at = 0.0;
    double snrDb = 0.0;
};

/**
 * A pilot keresése x[from, to)-ban az inverz szűrővel vett lineáris konvolúció (FFT) csúcsán. A legkorábbi olyan
 * csúcsot választja, amely a legnagyobb fele fölött van: a pilot mindig a mérőjel előtt szól, így a mérőjel (ha a
 * szakaszba lóg) a gyengébb, elkent korrelációja miatt sem téveszti meg. SNR: csúcs² / a korreláció átlagos
 * teljesítménye a lineáris részen.
 */
inline PilotHit findPilot(const std::vector<float>& x, size_t from, size_t to, const std::vector<float>& inv) {
    PilotHit h;
    to = std::min(to, x.size());
    if (from >= to || inv.empty() || to - from < inv.size()) return h;
    const size_t len = to - from;
    const size_t total = len + inv.size() - 1;
    size_t n = 1;
    while (n < total) n <<= 1;
    std::vector<std::complex<double>> A(n), B(n);
    for (size_t i = 0; i < len; ++i) A[i] = x[from + i];
    for (size_t i = 0; i < inv.size(); ++i) B[i] = inv[i];
    fftRadix2(A, false);
    fftRadix2(B, false);
    for (size_t i = 0; i < n; ++i) A[i] *= B[i];
    fftRadix2(A, true);
    // A pilot k-ban kezdődik → csúcs k + lin0-nál. A lineáris rész: [lin0, len): ott a teljes pilot a szakaszban van.
    const size_t lin0 = inv.size() - 1;
    double maxAbs = 0.0, pw = 0.0;
    for (size_t i = lin0; i < len; ++i) {
        const double a = std::abs(A[i].real());
        maxAbs = std::max(maxAbs, a);
        pw += a * a;
    }
    if (maxAbs <= 0.0 || len <= lin0) return h;
    pw /= static_cast<double>(len - lin0);
    // A legkorábbi, a maximum felét elérő minta, onnan a helyi csúcs (legfeljebb 2 ms-on belül)
    size_t peak = lin0;
    for (size_t i = lin0; i < len; ++i) {
        if (std::abs(A[i].real()) >= 0.5 * maxAbs) { peak = i; break; }
    }
    const size_t look = std::max<size_t>(4, inv.size() / 100);
    for (size_t i = peak; i < std::min(len, peak + look); ++i)
        if (std::abs(A[i].real()) > std::abs(A[peak].real())) peak = i;
    double frac = 0.0;
    if (peak > 0 && peak + 1 < total) {
        const double y0 = std::abs(A[peak - 1].real()), y1 = std::abs(A[peak].real()), y2 = std::abs(A[peak + 1].real());
        const double den = y0 - 2.0 * y1 + y2;
        if (std::abs(den) > 1e-30) frac = std::clamp(0.5 * (y0 - y2) / den, -0.5, 0.5);
    }
    const double pk = std::abs(A[peak].real());
    h.snrDb = pw > 0.0 ? 10.0 * std::log10(pk * pk / pw) : 90.0;
    h.at = static_cast<double>(peak) - static_cast<double>(lin0) + frac;
    h.ok = h.snrDb >= kMinSnrDb;
    return h;
}

/** Egyetlen átmintavételezés (libsoxr, nagyon jó minőség): inRate → outRate, egy csatorna. */
inline bool resampleOnce(const std::vector<float>& in, double inRate, double outRate, std::vector<float>& out) {
    out.clear();
    if (in.empty() || !(inRate > 0.0) || !(outRate > 0.0)) return false;
    const size_t olen = static_cast<size_t>(std::ceil(static_cast<double>(in.size()) * outRate / inRate)) + 64;
    out.resize(olen);
    size_t idone = 0, odone = 0;
    const soxr_io_spec_t io = soxr_io_spec(SOXR_FLOAT32_I, SOXR_FLOAT32_I);
    const soxr_quality_spec_t q = soxr_quality_spec(SOXR_VHQ, SOXR_HI_PREC_CLOCK);
    const soxr_runtime_spec_t rt = soxr_runtime_spec(1);
    const soxr_error_t e = soxr_oneshot(inRate, outRate, 1, in.data(), in.size(), &idone, out.data(), olen, &odone, &io, &q, &rt);
    if (e) { out.clear(); return false; }
    out.resize(odone);
    return true;
}

/** Az igazítás eredménye. */
struct AlignResult {
    bool ok = false;
    std::string error;          // "MIC_PILOT_MISSING", "MIC_CLOCK_DRIFT", "RESAMPLE"
    double driftPpm = NAN;      // a telefon órája ennyivel gyorsabb (+) vagy lassabb (−) a motorénál
    double pilot1Snr = 0.0, pilot2Snr = 0.0;
    bool pilot1Ok = false, pilot2Ok = false;
    bool resampled = false;     // false és ok: az eltérés AlignLimits::minFixPpm alatti, a rec48 üres (a felvétel jó, ahogy van)
    double pilot1AtPhone = 0.0; // az 1. pilot kezdete a telefon felvételében (telefonminta)
    double phonePerFile = 0.0;  // telefonminta / fájlminta (pr / 48000 · (1 + ε))
    std::vector<float> rec48;   // a felvétel a motor időskáláján: rec48[i] = a mérőjel-fájl i. mintájakor szóló hang

    /** A mérőjel-fájl f. mintájának helye a telefon eredeti felvételében (a J5-höz: a nullák ott pontosak). */
    size_t phoneIndexOf(size_t f, size_t p1File) const {
        const double v = pilot1AtPhone + (static_cast<double>(f) - static_cast<double>(p1File)) * phonePerFile;
        return v > 0.0 ? static_cast<size_t>(v) : 0;
    }
};

/** Az igazítás korlátai. Az alapértékek a telefonos útéi; a helyi mikrofon (K29) sajátot ad. */
struct AlignLimits {
    double maxDriftPpm = kMaxDriftPpm;
    double minFixPpm = 0.0;              // ennél kisebb eltérésnél nincs átmintavételezés
    double slackSec = kSearchSlackSec;   // a 2. pilot keresési ráhagyása
    size_t from1 = 0, to1 = 0;           // az 1. pilot keresési szakasza a felvételben; to1 = 0: az elejétől (P1 + kSearchSec)-ig
};

/**
 * Igazítás. rec: a telefon felvétele (ráta: pr); p1File / p2File: a két pilot kezdete a mérőjel-fájlban (48 kHz);
 * amp: a pilot amplitúdója. A kimenet a mérőjel-fájl időskáláján van (lásd fent); az első pilot előtti hiányzó rész
 * nullával töltődik (ha a telefon a fájl eleje után kezdett felvenni).
 */
inline AlignResult alignRecording(const std::vector<float>& rec, uint32_t pr, size_t p1File, size_t p2File, float amp,
                                  const AlignLimits& lim = {}) {
    AlignResult r;
    if (pr == 0 || p2File <= p1File || rec.empty()) { r.error = "MIC_PILOT_MISSING"; return r; }
    const double ratio = static_cast<double>(pr) / 48000.0;   // telefonminta / motorminta (névlegesen)
    const std::vector<float> invPr = generateInverseFilter(kPilotF1, kPilotF2, kPilotSec, pr, amp);
    const size_t pilotPr = static_cast<size_t>(std::round(kPilotSec * pr));

    // 1. pilot: a felvétel elejétől (P1 + kSearchSec)-ig, vagy a megadott szakaszban
    const size_t end1 = lim.to1 > 0 ? lim.to1
                                    : static_cast<size_t>((static_cast<double>(p1File) / 48000.0 + kSearchSec) * pr) + pilotPr;
    PilotHit h1 = findPilot(rec, lim.from1, end1, invPr);
    h1.at += static_cast<double>(lim.from1);
    r.pilot1Snr = h1.snrDb;
    r.pilot1Ok = h1.ok;
    if (!h1.ok) { r.error = "MIC_PILOT_MISSING"; return r; }

    // 2. pilot: a várt helyen ± (kSearchDriftPpm + slackSec)
    const double dNom = static_cast<double>(p2File - p1File) * ratio;   // a két pilot távolsága (telefonminta)
    const double e2 = h1.at + dNom;
    const double w = dNom * kSearchDriftPpm * 1e-6 + lim.slackSec * pr;
    const size_t s2 = e2 - w > 0.0 ? static_cast<size_t>(e2 - w) : 0;
    const size_t t2 = static_cast<size_t>(e2 + w) + pilotPr + 1;
    const PilotHit h2 = findPilot(rec, s2, t2, invPr);
    r.pilot2Snr = h2.snrDb;
    r.pilot2Ok = h2.ok;
    if (!h2.ok) { r.error = "MIC_PILOT_MISSING"; return r; }
    const double a2 = static_cast<double>(s2) + h2.at;

    // Óraeltérés: a telefon (1 + ε)-szor annyi mintát vett, mint névlegesen
    const double eps = (a2 - h1.at) / dNom - 1.0;
    r.driftPpm = eps * 1e6;
    r.pilot1AtPhone = h1.at;
    r.phonePerFile = ratio * (1.0 + eps);
    if (std::fabs(r.driftPpm) > lim.maxDriftPpm) { r.error = "MIC_CLOCK_DRIFT"; return r; }
    if (std::fabs(r.driftPpm) < lim.minFixPpm) { r.ok = true; return r; }

    // Egyetlen átmintavételezés: a telefon valódi rátája pr · (1 + ε) → 48 kHz
    std::vector<float> y;
    if (!resampleOnce(rec, static_cast<double>(pr) * (1.0 + eps), 48000.0, y)) { r.error = "RESAMPLE"; return r; }

    // Az 1. pilot újra, 48 kHz-en (a soxr késése és a tört minta így nem számít)
    const std::vector<float> inv48 = generateInverseFilter(kPilotF1, kPilotF2, kPilotSec, 48000, amp);
    const double b1e = h1.at / (ratio * (1.0 + eps));
    const size_t pilot48 = static_cast<size_t>(std::round(kPilotSec * 48000.0));
    const size_t s1 = b1e > 0.05 * 48000.0 ? static_cast<size_t>(b1e - 0.05 * 48000.0) : 0;
    const PilotHit g1 = findPilot(y, s1, static_cast<size_t>(b1e + 0.05 * 48000.0) + pilot48 + 1, inv48);
    if (!g1.ok) { r.error = "MIC_PILOT_MISSING"; return r; }
    const double b1 = static_cast<double>(s1) + g1.at;

    // Eltolás: a pilot a fájlbeli helyére (P1) kerül
    const long long shift = static_cast<long long>(std::llround(b1 - static_cast<double>(p1File)));
    if (shift >= 0) {
        const size_t sh = std::min(y.size(), static_cast<size_t>(shift));
        r.rec48.assign(y.begin() + static_cast<std::ptrdiff_t>(sh), y.end());
    } else {
        r.rec48.assign(static_cast<size_t>(-shift), 0.0f);
        r.rec48.insert(r.rec48.end(), y.begin(), y.end());
    }
    r.resampled = true;
    r.ok = true;
    return r;
}

/** A legalább minRun hosszú, csupa nulla sorozatokba eső minták aránya x[from, to)-ban (a telefon eredeti mintáin). */
inline double zeroRunRatio(const std::vector<float>& x, size_t from, size_t to, size_t minRun = 64) {
    to = std::min(to, x.size());
    if (from >= to) return 1.0;
    size_t inRuns = 0, run = 0;
    for (size_t i = from; i < to; ++i) {
        if (x[i] == 0.0f) {
            ++run;
        } else {
            if (run >= minRun) inRuns += run;
            run = 0;
        }
    }
    if (run >= minRun) inRuns += run;
    return static_cast<double>(inRuns) / static_cast<double>(to - from);
}

/**
 * J5 / MIC_DIGITAL_SILENCE (K25): ennél rövidebb nullasorozat nem számít digitális csendnek. A 16 bites bemenet halk,
 * mélyhang-túlsúlyos zajban magától is ad rövid nullasorozatokat, mert a jel a nullaátmenetnél sokáig a legkisebb lépés
 * alatt marad. Valódi telefonon, −68,5 dBFS-es csendben a leghosszabb 85 minta volt (1,8 ms, 48 kHz). Szimulációban,
 * 1200 darab 1,4 s-os ablakban a leghosszabb 247 minta ezen a szinten, 358 minta −71,5 dBFS-nél (a szimuláció
 * kétlépcsős kerekítése feltevés). A zajkapu és a legalább 10 ms-os kiesés fennakad; a rövidebb, nullával kitöltött
 * kiesést ez a szabály nem veszi észre.
 */
constexpr double kDigitalSilenceSec = 0.010;

/** J5: a digitális csendbe eső minták aránya; az útvonal-próba és a mérés közös szabálya. rate: a telefon rátája. */
inline double digitalSilenceRatio(const std::vector<float>& x, size_t from, size_t to, uint32_t rate) {
    return zeroRunRatio(x, from, to, std::max<size_t>(1, static_cast<size_t>(std::lround(kDigitalSilenceSec * rate))));
}

/** K24: egy ablak nullái és szintje a motor naplójához (csak számok, hangminta nem). */
struct ZeroStats {
    struct Run { size_t at = 0, len = 0; };   // at: az ablak elejétől
    size_t total = 0;                         // az ablak hossza (minta)
    size_t zeros = 0;                         // az összes nulla
    size_t runs = 0, inRuns = 0, longest = 0; // a legalább minRun hosszú sorozatok száma, mintái, a leghosszabb
    std::vector<Run> first;                   // az első legfeljebb kMaxRuns sorozat
    double rms = 0.0, peak = 0.0;
    double minAbs = 0.0;                      // a legkisebb nem nulla |minta| (16 bites forrásnál 1/32768 többszöröse)
    static constexpr size_t kMaxRuns = 8;
};

inline ZeroStats zeroStats(const std::vector<float>& x, size_t from, size_t to, size_t minRun = 64) {
    ZeroStats s;
    to = std::min(to, x.size());
    if (from >= to) return s;
    s.total = to - from;
    double ss = 0.0;
    size_t run = 0;
    auto close = [&](size_t end) {
        if (run >= minRun) {
            ++s.runs;
            s.inRuns += run;
            s.longest = std::max(s.longest, run);
            if (s.first.size() < ZeroStats::kMaxRuns) s.first.push_back({ end - run - from, run });
        }
        run = 0;
    };
    for (size_t i = from; i < to; ++i) {
        if (x[i] == 0.0f) { ++s.zeros; ++run; continue; }
        close(i);
        const double a = std::fabs(static_cast<double>(x[i]));
        ss += a * a;
        s.peak = std::max(s.peak, a);
        s.minAbs = s.minAbs > 0.0 ? std::min(s.minAbs, a) : a;
    }
    close(to);
    s.rms = std::sqrt(ss / static_cast<double>(s.total));
    return s;
}

/** A ZeroStats egy naplósorban; rate: a telefon mintavételi rátája. */
inline std::string zeroStatsText(const ZeroStats& s, uint32_t rate) {
    if (s.total == 0 || rate == 0) return "nincs adat (az ablak kívül esik a felvételen)";
    const double ms = 1000.0 / rate, pct = 100.0 / static_cast<double>(s.total);
    auto db = [](double v) { return v > 0.0 ? 20.0 * std::log10(v) : -999.0; };   // -999: csupa nulla
    char b[400];
    std::snprintf(b, sizeof(b),
                  "%zu minta (%.0f ms); 64+ mintás nullasorozat: %zu db, a leghosszabb %zu minta (%.2f ms), arány %.4f%%; "
                  "összes nulla %.4f%%; RMS %.1f dBFS, csúcs %.1f dBFS; legkisebb nem nulla érték %.3g (%.3f x 1/32768)",
                  s.total, static_cast<double>(s.total) * ms, s.runs, s.longest, static_cast<double>(s.longest) * ms,
                  static_cast<double>(s.inRuns) * pct, static_cast<double>(s.zeros) * pct, db(s.rms), db(s.peak), s.minAbs, s.minAbs * 32768.0);
    std::string o = b;
    for (size_t i = 0; i < s.first.size(); ++i) {
        std::snprintf(b, sizeof(b), "%s%.2f ms-nál %zu minta", i ? ", " : "; sorozatok: ", static_cast<double>(s.first[i].at) * ms, s.first[i].len);
        o += b;
    }
    return o;
}

} // namespace aqulify::room::remote_align
