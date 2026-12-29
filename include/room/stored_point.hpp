#pragma once
/**
 * @file stored_point.hpp
 * @brief A szobamérés megtartott adatai: a mérési pontok, az ellenőrző körök és a legutóbbi mérés kísérőadatai.
 *
 * A mérésvezénylő (measurement_session.hpp) ezekkel dolgozik, a tár (measurement_store.hpp) ezeket menti. Új mező
 * felvételekor a tár írója és olvasója is bővítendő: a tár strukturált kötéssel bontja fel ezeket a típusokat, ezért
 * egy itt felvett, de ott kihagyott mezővel a program nem fordul le.
 */
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "alignment_analysis.hpp"
#include "mic_raw_state.hpp"
#include "refine_eq.hpp"
#include "room_resonances.hpp"
#include "smoothing.hpp"

namespace aqulify::room {

/**
 * A kiértékelés sorszáma. Növelendő, ha a számítás úgy változik, hogy egy régi és egy új pont már nem átlagolható
 * össze: a régebbi pontokra ebből tudja a felület, hogy új pontot ne adjon hozzájuk (algo_old).
 */
constexpr int kMeasureAlgo = 1;

/** Egy pont megtartott hosszú IR-je egy csatornán ("left", "right" vagy "mono"). */
struct StoredIr {
    std::string channel;
    std::vector<float> ir;   // üres: a tárból még nem töltődött be (a többi mező ilyenkor is érvényes)
    double peak = 0.0;
    double sweepSec = 0.0;   // R3a: a mérőjel hossza (a minimálfázis érvényes sávjához, sweepValidBand)
    size_t pre = 0;          // az IR kezdete és az egész mintás csúcs távolsága (mintában, deconvPreMs szerint)
};

/** „both” mérésnél a bal és a jobb hangszóró összevetése. */
struct LrCompare { bool valid = false; double delayMs = 0.0; bool polarityDiffers = false; };

/** S5-2: egy „both” pont polaritás-ellenőrzése (checkLrPolarity), a méréskor számolva; IR nélkül valid = false. */
struct LrBassCheck {
    bool valid = false;
    double jNormal = 0.0, jInverted = 0.0;
    LrPolarityLevel level = LrPolarityLevel::None;
};

/** N8: mikor és mivel készült a pont (csak bekapcsolt megőrzésnél töltődik ki). */
struct PointMeta {
    long long measuredAt = 0;    // Unix-másodperc (0: ismeretlen)
    std::string micId, micName;
    std::string calId;           // a kalibrációtár azonosítója (üres: nem a tárból jött, vagy nem volt)
    std::string outputName;      // a kimenet olvasható neve a mérés indításakor
    int algo = kMeasureAlgo;
    bool restored = false;       // ebben a futásban lemezről töltődött (nem mentődik)
};

/** S3 L3: egy mérés brummja (hum_remove.hpp) a measurement_result hum_* mezőihez. */
struct HumReport {
    int hz = 0;                   // 0: nem volt brumm (a hum_* mezők nem mennek ki: az eredmény bitre a régi)
    double effectDb = NAN;        // a hatásbecslés legnagyobb értéke (both: a két szakaszé közül a nagyobb)
    bool removed = false;         // a kivonás megtörtént
    bool rejected = false;        // a kapu elvetette (nem állandó a brumm): nincs kivonás
};

struct StoredPoint {
    int id = 0;
    std::string channel;
    std::vector<FreqPoint> rawResponse;
    std::vector<FreqPoint> rawLeft;
    std::vector<FreqPoint> rawRight;
    float snrDb = 0.0f;
    float peakLevelDbfs = -100.0f;
    LrCompare lr{};
    LrBassCheck lrBass{};        // S5-2: csak "both" + keepIr mérésnél; az IR későbbi eldobása után is megmarad
    std::vector<StoredIr> irs;   // csak keepIr esetén (legfeljebb kMaxIrPoints pontnál)
    bool hasIr = false;          // csak az újraszámoló másolatban (az IR-ek nélkül másolunk)
    float chainPreampDb = NAN;   // U1, csak ellenőrző pontnál: a lánc előerősítése a mérés alatt (NaN: ismeretlen)
    ChainEq chain;               // U2, csak ellenőrző pontnál: a lánc EQ-ja a mérés alatt (pillanatkép)
    bool hasChain = false;       // a chain ismert (SessionDeps::chainEq megvan)
    PointMeta meta;              // N8
    // Meglévő pontsorhoz hozzáadott pont, tehát nem a hallgatóhely (az a sor első mérése). Ha az első pontot törölték, egy ilyen
    // áll a sor elején: a bal–jobb igazításnak ekkor nincs alapja. A régi mentésekben nincs meg, ott az első pont számít annak.
    bool added = false;
    bool phoneMic = false;       // K30: telefonos mikrofonnal készült (nem mentődik külön: a tár a mic_id-ből tudja)
    HumReport hum{};                 // a pont saját brummja (a régi mentésekben nincs: hz = 0)
    std::vector<GuardBand> humBands; // a brumm hatássávjai (hum::affectedBands); üres: nincs érdemi hatás, vagy ki lett vonva
    // A mérőjel előtti csend elemzése, csak keepIr mérésnél (a régi mentésekben nincs: ok = false). "both" mérésnél egy
    // van belőle: a csend közös, a skálája a rawResponse / rawLeft / rawRight közös 0 dB-je. Kivont brumm nélkül értendő.
    NoiseProfile noise{};
};

/** K30: telefonos bemenet-e ("remote:<mic_key>", mint RemoteMicHub::isRemoteInput). */
inline bool isPhoneMicId(const std::string& id) { return id.size() > 7 && id.compare(0, 7, "remote:") == 0; }

/** K30: van-e a pontok között telefonos mikrofonnal mért. */
inline bool anyPhonePoint(const std::vector<StoredPoint>& pts) {
    return std::any_of(pts.begin(), pts.end(), [](const StoredPoint& p) { return p.phoneMic; });
}

/** U2: egy lezárt ellenőrző kör (pontsor) a következő kör javulásának méréséhez. */
struct VerifySet {
    ChainEq chain;
    bool hasChain = false;
    std::vector<FreqPoint> raw, rawL, rawR;   // a pontok simítatlan teljesítményátlaga (L/R: ha minden pont "both")
    // K23: ugyanez helyenként (a mérés sorrendjében), hogy részleges kör is azonos helyekkel vethető össze. Csak a futó
    // munkamenetben: fájlba nem kerül, betöltés után üres.
    std::vector<std::vector<FreqPoint>> pts{}, ptsL{}, ptsR{};
};


/** S3 L3: a legutóbbi sikeres mérés mikrofonállapota és brummja (az újraszámolt eredményben is ez megy ki). */
struct MeasAux {
    MicRawInfo raw;               // NotApplicable: nincs mic_raw / mic_fx mező
    HumReport hum;
};

} // namespace aqulify::room
