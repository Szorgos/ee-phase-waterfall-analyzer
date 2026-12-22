/**
 * @file test_load_advisor_actions.cpp
 * @brief Egységtesztek a könnyítő lépések beírásához és visszavonásához (include/load_advisor_actions.hpp, 3b lépés).
 *
 * A tesztek a valódi planStep() / ActionLog kódot hívják a valódi beállítás-szerkezeteken (audioopt::AudioOptions,
 * ParamData); a `tier` lépés eredményét a fokozat valódi felismerője (liveq::matchTierParams, matchesUpsample)
 * ellenőrzi, a JSON-t a motor valódi olvasója (mini_json.hpp). A pillanatkép-fájl tesztje valódi fájlt ír egy saját
 * ideiglenes mappába, és a végén törli.
 */
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "audio_options.hpp"
#include "live_quality.hpp"
#include "load_advisor_actions.hpp"
#include "mini_json.hpp"
#include "overload_policy.hpp"
#include "param_block.hpp"

#if defined(_WIN32)
#include <process.h>
#define AQ_GETPID _getpid
#else
#include <unistd.h>
#define AQ_GETPID getpid
#endif

namespace {

using namespace ee_analyzer;
using namespace ee_analyzer::load::overload;

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  [HIBA] %s\n", label);
    }
}

/** Kiinduló beállítás: felmintavételezés be, FFT-DD motor, referencia szűrő, automatikus szálak, nincs korlát. */
audioopt::AudioOptions baseOpts() {
    audioopt::AudioOptions o;
    o.upsampleRule = audioopt::UpsampleRule::MaxOutput;
    o.upsampleEngine = 2;
    o.upsamplePreset = 4;
    o.upsampleThreads = 0;
    o.upsampleMaxRate = 0;
    o.upsampleSystemAudio = true;
    o.preload = false;
    return o;
}

/** Kiinduló lánc: a „Legjobb” fokozat mezői, bekapcsolt ditherrel. */
ParamData bestParams() {
    ParamData p{};
    p.ditherMode = 1;
    liveq::applyTier(p, liveq::kTierBest);
    return p;
}

Option opt(StepId id, bool hasValue = false, int64_t from = 0, int64_t to = 0) {
    Option o;
    o.id = id;
    o.hasValue = hasValue;
    o.from = from;
    o.to = to;
    o.paths = kPathPlayer;
    return o;
}

/** Egy lépés úgy, ahogy a motor csinálja: terv, felvétel, beírás. */
bool applyStep(ActionLog& log, const Option& o, audioopt::AudioOptions& opts, ParamData& p, int64_t nowUnix = 1000) {
    AppliedEntry e;
    if (!planStep(o, opts, p, e)) return false;
    log.record(e, nowUnix);
    writeEntry(e, opts, p);
    return true;
}

bool sameParams(const ParamData& a, const ParamData& b) { return std::memcmp(&a, &b, sizeof(ParamData)) == 0; }

const FieldChange* findChange(const AppliedEntry& e, Field f) {
    for (const FieldChange& c : e.changes) {
        if (c.field == f) return &c;
    }
    return nullptr;
}

const AppliedEntry* findEntry(const ActionLog& log, StepId id) {
    for (const AppliedEntry& e : log.entries()) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

// 1. A lépések a megfelelő mezőt írják, és csak azt.
void testPlan() {
    std::printf("[1] A lépések terve: melyik mező, milyen értékre\n");
    const audioopt::AudioOptions o = baseOpts();
    const ParamData p = bestParams();
    {
        AppliedEntry e;
        check(planStep(opt(StepId::TwoThreads), o, p, e), "two_threads: tervezhető");
        const FieldChange* c = findChange(e, Field::UpsampleThreads);
        check(e.changes.size() == 1 && c && c->before == 0 && c->after == 2, "two_threads: upsampleThreads 0 -> 2");
    }
    {
        AppliedEntry e;
        check(planStep(opt(StepId::Engine, true, 2, 1), o, p, e), "engine: tervezhető");
        const FieldChange* c = findChange(e, Field::UpsampleEngine);
        check(e.changes.size() == 1 && c && c->before == 2 && c->after == 1, "engine: upsampleEngine 2 -> 1");
        check(e.hasValue && e.from == 2 && e.to == 1, "engine: a from / to a lépésé");
    }
    {
        AppliedEntry e;
        check(planStep(opt(StepId::MaxRate, true, 352800, 192000), o, p, e), "max_rate: tervezhető");
        const FieldChange* c = findChange(e, Field::UpsampleMaxRate);
        check(e.changes.size() == 1 && c && c->before == 0 && c->after == 192000, "max_rate: upsampleMaxRate 0 -> 192000");
    }
    {
        AppliedEntry e;
        check(planStep(opt(StepId::LiveOff), o, p, e), "live_off: tervezhető");
        const FieldChange* c = findChange(e, Field::UpsampleSystemAudio);
        check(e.changes.size() == 1 && c && c->before == 1 && c->after == 0, "live_off: upsampleSystemAudio ki");
    }
    {
        AppliedEntry e;
        check(planStep(opt(StepId::UpsampleOff), o, p, e), "upsample_off: tervezhető");
        const FieldChange* c = findChange(e, Field::UpsampleRule);
        check(e.changes.size() == 1 && c && c->after == static_cast<int64_t>(audioopt::UpsampleRule::Off),
              "upsample_off: upsampleRule = Off");
    }
    {
        AppliedEntry e;
        check(planStep(opt(StepId::Preload), o, p, e), "preload: tervezhető");
        const FieldChange* c = findChange(e, Field::Preload);
        check(e.changes.size() == 1 && c && c->before == 0 && c->after == 1, "preload: bekapcsol");
    }
    {
        // Ami már az új értéken áll, ott nincs változó mező (csak a futó adatfolyam nem vette még át).
        audioopt::AudioOptions o2 = o;
        o2.upsampleThreads = 2;
        AppliedEntry e;
        check(planStep(opt(StepId::TwoThreads), o2, p, e) && e.changes.empty(), "már beírt érték: a terv üres, de érvényes");
    }
    {
        // Érvénytelen érték: nincs terv, és a beállítás nem változik.
        audioopt::AudioOptions o2 = o;
        ParamData p2 = p;
        AppliedEntry e;
        check(!planStep(opt(StepId::MaxRate, true, 352800, 100000), o2, p2, e), "max_rate: nem választható korlát elutasítva");
        check(!planStep(opt(StepId::MaxRate, true, 352800, 0), o2, p2, e), "max_rate: 0 (korlát nélkül) nem könnyítés");
        check(!planStep(opt(StepId::MaxRate, true, 352800, -96000), o2, p2, e), "max_rate: negatív érték elutasítva");
        check(!planStep(opt(StepId::Engine, true, 2, 3), o2, p2, e), "engine: 3 nincs");
        check(!planStep(opt(StepId::Engine, true, 2, -1), o2, p2, e), "engine: -1 nincs");
        check(!planStep(opt(StepId::Tier, true, 3, 0), o2, p2, e), "tier: 0 (Egyéni) nem cél");
        check(!planStep(opt(StepId::Tier, true, 3, 4), o2, p2, e), "tier: 4 nincs");
        check(!applyStepTo(opt(StepId::MaxRate, true, 0, 12345), o2, p2), "applyStepTo: érvénytelen értéknél hamis");
        check(o2 == o && sameParams(p2, p), "elutasított lépés semmit nem ír");
    }
    {
        // Minden választható, nem nulla korlát elfogadott; a létra értékei köztük vannak.
        bool all = true;
        for (const int r : audioopt::kUpsampleMaxRateChoices) all = all && (r == 0 ? !isValidMaxRate(r) : isValidMaxRate(r));
        for (const uint32_t r : kCapLadderHz) all = all && isValidMaxRate(r);
        check(all, "a választható korlátok és a létra értékei érvényesek, a 0 nem");
    }
}

// 2. A `tier` lépés a valódi fokozat-kódúton megy.
void testTier() {
    std::printf("[2] A fokozat-lépés a valódi fokozat-alkalmazót hívja\n");
    audioopt::AudioOptions o = baseOpts(); // motor 2, előbeállítás 4: a „Legjobb” szűrője nem (az motor 0)
    o.upsampleEngine = liveq::preset(liveq::kTierBest).upsampleEngine;
    audioopt::applyUpsamplePreset(o, liveq::preset(liveq::kTierBest).upsamplePreset);
    ParamData p = bestParams();
    check(liveq::matchTierParams(p) == liveq::kTierBest && liveq::matchesUpsample(o, liveq::kTierBest),
          "kiindulás: „Legjobb”");
    const ParamData pBefore = p;
    const audioopt::AudioOptions oBefore = o;
    ActionLog log;
    check(applyStep(log, opt(StepId::Tier, true, 3, 2), o, p), "tier best -> balanced: alkalmazva");
    check(liveq::matchTierParams(p) == liveq::kTierBalanced, "a mentett mezők a „Kiegyensúlyozott” fokozatéi");
    check(liveq::matchesUpsample(o, liveq::kTierBalanced), "a felmintavételezési szűrő is a fokozaté");
    check(p.qualityTier == liveq::kTierBalanced, "a qualityTier mező is átírva");
    {
        // Ugyanaz, mint amit a set_quality_tier írna (közös függvény): összevetés a közvetlen hívással.
        ParamData direct = pBefore;
        audioopt::AudioOptions directO = oBefore;
        liveq::applyTierWithUpsample(direct, directO, liveq::kTierBalanced);
        check(sameParams(direct, p) && directO == o, "bájtra az, amit a fokozatváltás ír");
    }
    const AppliedEntry* e = findEntry(log, StepId::Tier);
    check(e != nullptr && findChange(*e, Field::QualityTier) && findChange(*e, Field::UpsamplePreset),
          "a pillanatkép a fokozatmezőket és a szűrő előbeállítását is tartalmazza");
    check(o.upsamplePassbandEnd == 0.95 && o.upsampleStopbandBegin == 1.0 && o.upsamplePrecision == 28 && o.upsamplePhase == 25.0,
          "a szűrő tényleges értékei a Köztesé");
    {
        const FieldChange* pb = e ? findChange(*e, Field::UpsamplePassbandEnd) : nullptr;
        const FieldChange* pr = e ? findChange(*e, Field::UpsamplePrecision) : nullptr;
        const FieldChange* ph = e ? findChange(*e, Field::UpsamplePhase) : nullptr;
        check(pb && pb->before == 997000 && pb->after == 950000 && pr && pr->before == 32 && pr->after == 28 && ph &&
                  ph->before == 50000000 && ph->after == 25000000,
              "a pillanatkép a szűrő tényleges értékeit is tartalmazza");
    }
    check(e != nullptr && findChange(*e, Field::DitherMode) != nullptr, "bekapcsolt dithernél a dither módja is benne van");

    // Visszavonás: minden vissza.
    const ActionLog::Change ch = log.undoAll(o, p);
    check(ch.opts && ch.params && !ch.stream, "visszavonás: hangopció és fokozatmező is változott; a futó átalakítót nem érinti");
    check(sameParams(p, pBefore) && o == oBefore, "visszavonás után bájtra az eredeti beállítás");
    check(o.upsamplePassbandEnd == 0.997 && o.upsampleStopbandBegin == 1.0 && o.upsamplePrecision == 32 && o.upsamplePhase == 50.0,
          "visszavonás után a szűrő tényleges értékei újra a Referenciáé");
    check(log.empty() && log.json().empty(), "a lista kiürült");

    // Kikapcsolt dither: a fokozat nem írja, a pillanatképben sincs.
    ParamData q = bestParams();
    q.ditherMode = 0;
    audioopt::AudioOptions o2 = oBefore;
    ActionLog log2;
    check(applyStep(log2, opt(StepId::Tier, true, 3, 2), o2, q) && q.ditherMode == 0, "kikapcsolt dither kikapcsolva marad");
    const AppliedEntry* e2 = findEntry(log2, StepId::Tier);
    check(e2 != nullptr && findChange(*e2, Field::DitherMode) == nullptr, "kikapcsolt dithernél nincs dither-mező a pillanatképben");

    // Kézi szűrőhossz (upsampleTaps): a tier lépés 0-ra állítja, elmenti a pillanatképbe, és visszavonáskor visszaírja.
    {
        audioopt::AudioOptions oT = oBefore;
        oT.upsampleEngine = 1;
        oT.upsamplePreset = 3;
        oT.upsampleTaps = 4096;
        oT.upsamplePassbandEnd = 0.912345;
        oT.upsampleStopbandBegin = 1.054321;
        oT.upsamplePrecision = 24;
        oT.upsamplePhase = 33.25;
        ParamData pT = bestParams();
        const audioopt::AudioOptions oTBefore = oT;
        ActionLog logT;
        check(applyStep(logT, opt(StepId::Tier, true, 3, 2), oT, pT), "tier kézi taps=4096 mellett: alkalmazva");
        check(oT.upsampleTaps == 0 && liveq::matchesUpsample(oT, liveq::kTierBalanced),
              "tier alkalmazása után upsampleTaps=0 és a szűrő a fokozaté");
        const AppliedEntry* eT = findEntry(logT, StepId::Tier);
        const FieldChange* fcTaps = eT ? findChange(*eT, Field::UpsampleTaps) : nullptr;
        check(fcTaps != nullptr && fcTaps->before == 4096 && fcTaps->after == 0,
              "a pillanatkép rögzíti az upsampleTaps változását (4096 -> 0)");

        // Pillanatkép mentés és visszatöltés (fieldName / fieldFromName kerek út)
        const std::string snapPath = (std::filesystem::temp_directory_path() / "aq_laa_taps_snap.json").string();
        check(logT.saveToFile(snapPath), "upsampleTaps pillanatkép menthető");
        ActionLog loaded;
        check(loaded.loadFromFile(snapPath), "upsampleTaps pillanatkép visszatölthető");
        std::error_code ec;
        std::filesystem::remove(snapPath, ec);
        const ActionLog::Change chT = loaded.undoAll(oT, pT);
        check(chT.opts && oT.upsampleTaps == 4096 && oT == oTBefore,
              "visszavonás után a kézi upsampleTaps (4096) és az AudioOptions is visszaáll");
        check(oT.upsamplePassbandEnd == 0.912345 && oT.upsampleStopbandBegin == 1.054321 && oT.upsamplePrecision == 24 &&
                  oT.upsamplePhase == 33.25,
              "visszatöltött pillanatképből is pontosan visszaáll a kézi szűrő négy értéke");

        audioopt::AudioOptions dA = oBefore, dB = oBefore;
        dB.upsampleTaps = 512;
        check(loadSettingsDiffer(dA, dB), "loadSettingsDiffer észleli az upsampleTaps változását");
    }
}

// 2b. A javítás előtti pillanatkép-fájl (a négy tényleges szűrőérték nélkül) továbbra is betölthető és visszavonható.
void testOldSnapshot() {
    std::printf("[2b] Régi pillanatkép a tényleges szűrőértékek nélkül\n");
    ActionLog log;
    check(log.deserialize(R"({"v":1,"appliedAt":1000,"entries":[{"id":"tier","hasValue":true,"from":3,"to":2,"fields":[)"
                          R"({"f":"upsamplePreset","b":4,"a":1},{"f":"playerEqRank","b":16,"a":13},{"f":"qualityTier","b":3,"a":2}]}]})"),
          "a régi fájl betölthető");
    audioopt::AudioOptions o;   // a régi motor: a sorszám 1, az értékek végig a Köztesé
    ParamData p = bestParams();
    liveq::applyTier(p, liveq::kTierBalanced);
    const ActionLog::Change ch = log.undoAll(o, p);
    audioopt::AudioOptions want;
    want.upsamplePreset = 4;
    check(ch.opts && ch.params && o == want && p.playerEqRank == 16 && p.qualityTier == 3,
          "visszavonva pontosan a régi mentés áll vissza (sorszám 4, változatlan szűrőértékek)");
}

// 3. Mezőnkénti visszavonás: a kézzel átállított mezőt nem írja felül.
void testFieldLevelUndo() {
    std::printf("[3] Mezőnkénti visszavonás (K6)\n");
    {
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        const ParamData pBefore = p;
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p, 500);
        applyStep(log, opt(StepId::MaxRate, true, 352800, 192000), o, p, 600);
        check(log.entries().size() == 2 && log.appliedAt() == 500, "két könnyítés; az appliedAt az elsőé");
        o.upsampleMaxRate = 96000; // a felhasználó közben kézzel átállította
        check(log.prune(o, p), "külső váltás után a lista változik");
        check(log.entries().size() == 1 && findEntry(log, StepId::TwoThreads) && !findEntry(log, StepId::MaxRate),
              "csak a kézzel átállított mező bejegyzése esik ki");
        check(!log.prune(o, p), "változás nélkül a lista nem változik");
        const ActionLog::Change ch = log.undoAll(o, p);
        check(ch.opts && !ch.params && ch.stream, "visszavonás: hangopció változott, a futó átalakítót érinti");
        check(o.upsampleThreads == 0, "a tanácsadó mezője visszaállt");
        check(o.upsampleMaxRate == 96000, "a kézzel átállított mező marad");
        check(sameParams(p, pBefore), "a lánc nem változott");
    }
    {
        // Visszavonás prune() nélkül is mezőnkénti (ha a külső váltás jelzése elmaradna, a kézi érték akkor is marad).
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p);
        applyStep(log, opt(StepId::Engine, true, 2, 1), o, p);
        o.upsampleEngine = 0; // kézi váltás, jelzés nélkül
        log.undoAll(o, p);
        check(o.upsampleEngine == 0, "a kézi érték prune() nélkül sem íródik felül");
        check(o.upsampleThreads == 0, "a másik mező visszaáll");
        check(log.empty(), "visszavonás után a lista üres");
    }
    {
        // Ha a felhasználó kézzel VISSZA állította az eredetire: a bejegyzés kiesik, a visszavonás nem ír.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::Engine, true, 2, 1), o, p);
        o.upsampleEngine = 2;
        check(log.prune(o, p) && log.empty(), "kézi visszaállítás után a bejegyzés kiesik");
        const ActionLog::Change ch = log.undoAll(o, p);
        check(!ch.any() && o.upsampleEngine == 2, "üres listánál a visszavonás semmit nem ír");
    }
    {
        // Fokozat: ha a felhasználó maga vált fokozatot, a `tier` bejegyzés kiesik; a többi marad.
        audioopt::AudioOptions o = baseOpts();
        o.upsampleEngine = 0;
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p);
        applyStep(log, opt(StepId::Tier, true, 3, 2), o, p);
        liveq::applyTierWithUpsample(p, o, liveq::kTierLow); // kézi fokozatváltás
        check(log.prune(o, p), "kézi fokozatváltás: a lista változik");
        check(!findEntry(log, StepId::Tier) && findEntry(log, StepId::TwoThreads), "a tier bejegyzés kiesik, a két szál marad");
        const ParamData pManual = p;
        log.undoAll(o, p);
        check(sameParams(p, pManual), "a kézi fokozat a visszavonás után is marad");
        check(o.upsampleThreads == 0, "a két szál visszaáll");
    }
    {
        // Dither: a kikapcsolása nem fokozatváltás; a bejegyzés marad, a dither kikapcsolva marad.
        // A tulajdonos 2. döntése szerint a Legjobb felismerése szigorú: ditherMode=0-val „Egyéni”,
        // de a többi fokozatmező visszaállt a Legjobb értékeire.
        audioopt::AudioOptions o = baseOpts();
        o.upsampleEngine = 0;
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::Tier, true, 3, 2), o, p);
        p.ditherMode = 0;
        check(!log.prune(o, p) && findEntry(log, StepId::Tier), "a dither kikapcsolása után a tier bejegyzés marad");
        log.undoAll(o, p);
        check(liveq::matchTierParams(p) == liveq::kTierNone, "szigorú Legjobb: kikapcsolt ditherrel visszavonás után „Egyéni”");
        check(p.eqMode == 3 && p.playerEqRank == 16 && p.loudMode == 7 && p.limOversampling == 22,
              "a többi fokozatmező visszaáll a Legjobb értékeire");
        check(p.ditherMode == 0, "a kikapcsolt dithert a visszavonás nem kapcsolja vissza");
    }
    {
        // drop(): a megnevezett lépés bejegyzése esik ki.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p);
        applyStep(log, opt(StepId::LiveOff), o, p);
        check(log.drop(StepId::LiveOff) && log.entries().size() == 1 && !log.drop(StepId::LiveOff), "drop: egyszer hat");
    }
}

// 4. Egy mezőnek egy gazdája van; azonos lépések összeolvadnak.
void testOwnership() {
    std::printf("[4] Egy mező, egy gazda\n");
    {
        // Motor kétszer: FFT-DD -> FFT64 -> libsoxr. Egy bejegyzés, a visszavonás az EREDETI motorra visz.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::Engine, true, 2, 1), o, p, 100);
        applyStep(log, opt(StepId::Engine, true, 1, 0), o, p, 200);
        check(log.entries().size() == 1, "azonos lépés: egy bejegyzés");
        const AppliedEntry* e = findEntry(log, StepId::Engine);
        check(e && e->from == 2 && e->to == 0, "a from az első lépésé, a to az utolsóé");
        check(log.appliedAt() == 100, "az appliedAt az első lépés ideje marad");
        log.undoAll(o, p);
        check(o.upsampleEngine == 2, "a visszavonás az eredeti motorra visz");
    }
    {
        // Korlát kétszer: 192 -> 96 kHz.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::MaxRate, true, 352800, 192000), o, p);
        applyStep(log, opt(StepId::MaxRate, true, 176400, 96000), o, p);
        const AppliedEntry* e = findEntry(log, StepId::MaxRate);
        check(log.entries().size() == 1 && e && e->from == 352800 && e->to == 96000, "korlát: egy bejegyzés, 352,8 -> 96 kHz");
        log.undoAll(o, p);
        check(o.upsampleMaxRate == 0, "a visszavonás a korlát nélküli állapotra visz");
    }
    {
        // Motor, majd fokozat: a fokozat is írja a motort. A mező a fokozathoz kerül, az eredeti értékkel.
        audioopt::AudioOptions o = baseOpts(); // motor 2, előbeállítás 4
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::Engine, true, 2, 1), o, p);
        applyStep(log, opt(StepId::Tier, true, 3, 2), o, p); // motor 1 -> 0
        check(!findEntry(log, StepId::Engine), "a motor-bejegyzés mező nélkül maradt: kiesik");
        const AppliedEntry* e = findEntry(log, StepId::Tier);
        const FieldChange* c = e ? findChange(*e, Field::UpsampleEngine) : nullptr;
        check(c && c->before == 2 && c->after == 0, "a motor mező a fokozatnál van, az eredeti (tanácsadó előtti) értékkel");
        // Minden mezőnek pontosan egy gazdája van.
        int owners = 0;
        for (const AppliedEntry& x : log.entries()) owners += findChange(x, Field::UpsampleEngine) ? 1 : 0;
        check(owners == 1, "a motor mezőnek egyetlen gazdája van");
        log.undoAll(o, p);
        check(o.upsampleEngine == 2 && o.upsamplePreset == 4, "a visszavonás a tanácsadó előtti szűrőre visz");
    }
    {
        // Üres terv (már beírt érték): a lista nem változik.
        audioopt::AudioOptions o = baseOpts();
        o.upsampleThreads = 2;
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p);
        check(log.empty() && log.appliedAt() == 0, "változó mező nélkül nincs bejegyzés");
    }
}

// 5. Sikertelen alkalmazás: csak az utolsó lépés íródik vissza.
void testRollback() {
    std::printf("[5] Sikertelen alkalmazás visszaírása\n");
    {
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p, 100);
        log.commitLast();
        applyStep(log, opt(StepId::MaxRate, true, 352800, 192000), o, p, 200);
        const ActionLog::Change ch = log.rollbackLast(o, p);
        check(ch.opts && ch.stream && !ch.params, "a visszaírás hangopciót változtat");
        check(o.upsampleMaxRate == 0 && o.upsampleThreads == 2, "csak az utolsó lépés mezője áll vissza");
        check(log.entries().size() == 1 && findEntry(log, StepId::TwoThreads) && log.appliedAt() == 100,
              "a lista a lépés előtti állapot");
        check(!log.rollbackLast(o, p).any() && o.upsampleThreads == 2, "második visszaírás nem hat");
    }
    {
        // Visszaigazolt lépést a visszaírás nem érint.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::TwoThreads), o, p);
        log.commitLast();
        check(!log.rollbackLast(o, p).any() && o.upsampleThreads == 2 && log.entries().size() == 1,
              "visszaigazolás után nincs mit visszaírni");
    }
    {
        // Összeolvadt lépés: motor 2 -> 1 (visszaigazolva), majd 1 -> 0 sikertelen: a motor 1 marad.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::Engine, true, 2, 1), o, p, 100);
        log.commitLast();
        applyStep(log, opt(StepId::Engine, true, 1, 0), o, p, 200);
        log.rollbackLast(o, p);
        const AppliedEntry* e = findEntry(log, StepId::Engine);
        check(o.upsampleEngine == 1 && e && e->from == 2 && e->to == 1, "a korábbi, visszaigazolt lépés érvényben marad");
        log.undoAll(o, p);
        check(o.upsampleEngine == 2, "utána a visszavonás az eredetire visz");
    }
    {
        // Ha a felhasználó közben kézzel átállította, a visszaírás nem írja felül.
        audioopt::AudioOptions o = baseOpts();
        ParamData p = bestParams();
        ActionLog log;
        applyStep(log, opt(StepId::MaxRate, true, 352800, 192000), o, p);
        o.upsampleMaxRate = 96000;
        const ActionLog::Change ch = log.rollbackLast(o, p);
        check(!ch.any() && o.upsampleMaxRate == 96000 && log.empty(), "a kézi érték a visszaírásnál is marad");
    }
    {
        // Fokozat visszaírása: a fokozatmezők és a szűrő is.
        audioopt::AudioOptions o = baseOpts();
        o.upsampleEngine = 0;
        ParamData p = bestParams();
        const ParamData pBefore = p;
        const audioopt::AudioOptions oBefore = o;
        ActionLog log;
        applyStep(log, opt(StepId::Tier, true, 3, 2), o, p);
        const ActionLog::Change ch = log.rollbackLast(o, p);
        check(ch.params && ch.opts && !ch.stream && sameParams(p, pBefore) && o == oBefore, "fokozat: bájtra visszaírva");
    }
}

/** Az `applied` töredék elemzése a motor valódi olvasójával. */
bool parseApplied(const std::string& fragment, json::Value& root) {
    if (fragment.empty() || fragment[0] != ',') return false;
    return json::parse("{" + fragment.substr(1) + "}", root) && root.type == json::Value::Type::Object;
}

// 6. Az `applied` / `appliedAt` JSON (terv 5.1).
void testJson() {
    std::printf("[6] Az applied / appliedAt mezők\n");
    audioopt::AudioOptions o = baseOpts();
    o.upsampleEngine = 0;
    ParamData p = bestParams();
    ActionLog log;
    check(log.json().empty(), "üres listánál nincs kimenet");
    applyStep(log, opt(StepId::MaxRate, true, 352800, 192000), o, p, 1765700000);
    applyStep(log, opt(StepId::Tier, true, 3, 2), o, p, 1765700100);
    applyStep(log, opt(StepId::TwoThreads), o, p, 1765700200);
    const std::string j = log.json();
    std::printf("    minta: %s\n", j.c_str());
    check(j == ",\"applied\":[{\"id\":\"max_rate\",\"from\":352800,\"to\":192000},"
               "{\"id\":\"tier\",\"from\":\"best\",\"to\":\"balanced\"},{\"id\":\"two_threads\"}],\"appliedAt\":1765700000",
          "a kimenet a terv szerinti forma");
    json::Value root;
    check(parseApplied(j, root), "érvényes JSON");
    const json::Value* a = root.get("applied");
    check(a && a->type == json::Value::Type::Array && a->arr.size() == 3, "három elem");
    check(root.get("appliedAt") && root.get("appliedAt")->num == 1765700000.0, "appliedAt: az első lépés ideje");
    check(j.find("\"active\"") == std::string::npos && j.find("\"why\"") == std::string::npos &&
              j.find("\"stepText\"") == std::string::npos,
          "a telefonos app foglalt nevei nem szerepelnek");
    check(stepJson(StepId::Engine, true, 2, 1) == "{\"id\":\"engine\",\"from\":2,\"to\":1}", "engine: számok");
    check(stepJson(StepId::LiveOff, false, 7, 9) == "{\"id\":\"live_off\"}", "érték nélküli lépés: csak az id");
}

// 7. Pillanatkép: sorosítás, hibás tartalom, fájl.
void testSnapshot() {
    std::printf("[7] Pillanatkép-fájl\n");
    audioopt::AudioOptions o = baseOpts();
    o.upsampleEngine = 0;
    ParamData p = bestParams();
    const audioopt::AudioOptions oBefore = o;
    const ParamData pBefore = p;
    ActionLog log;
    applyStep(log, opt(StepId::MaxRate, true, 352800, 192000), o, p, 111);
    applyStep(log, opt(StepId::Tier, true, 3, 2), o, p, 222);
    applyStep(log, opt(StepId::TwoThreads), o, p, 333);
    const std::string doc = log.serialize();

    {
        ActionLog b;
        check(b.deserialize(doc), "a sorosított lista visszaolvasható");
        check(b.serialize() == doc && b.json() == log.json() && b.appliedAt() == 111, "bájtra ugyanaz a lista");
        // A visszaolvasott listával a visszavonás az eredeti beállításra visz (ez a fájl célja).
        audioopt::AudioOptions o2 = o;
        ParamData p2 = p;
        b.undoAll(o2, p2);
        check(o2 == oBefore && sameParams(p2, pBefore), "újraindítás után is visszavonható: bájtra az eredeti beállítás");
    }
    {
        ActionLog e;
        ActionLog b;
        check(b.deserialize(e.serialize()) && b.empty(), "üres lista is érvényes dokumentum");
    }
    {
        // Hibás tartalom: hamis, és a lista ÜRES marad (hibás fájlból semmit nem állítunk vissza).
        struct Bad {
            const char* label;
            std::string text;
        };
        const std::string field = "{\"f\":\"upsampleThreads\",\"b\":0,\"a\":2}";
        const auto entry = [&](const std::string& id, const std::string& fields) {
            return "{\"id\":\"" + id + "\",\"hasValue\":false,\"from\":0,\"to\":0,\"fields\":[" + fields + "]}";
        };
        const auto docOf = [](const std::string& entries, const std::string& ver = "1") {
            return "{\"v\":" + ver + ",\"appliedAt\":5,\"entries\":[" + entries + "]}";
        };
        std::string many;
        for (size_t i = 0; i <= ActionLog::kMaxEntries; ++i) many += (i ? "," : "") + entry("two_threads", field);
        const Bad bad[] = {
            { "üres szöveg", "" },
            { "nem JSON", "valami" },
            { "csonka", doc.substr(0, doc.size() / 2) },
            { "nem objektum", "[1,2,3]" },
            { "ismeretlen verzió", docOf(entry("two_threads", field), "2") },
            { "hiányzó verzió", "{\"appliedAt\":5,\"entries\":[]}" },
            { "ismeretlen lépés", docOf(entry("precision", field)) },
            { "foglalt név lépésként", docOf(entry("la_action", field)) },
            { "ismeretlen mező", docOf(entry("two_threads", "{\"f\":\"volume\",\"b\":0,\"a\":2}")) },
            { "nem egész érték", docOf(entry("two_threads", "{\"f\":\"upsampleThreads\",\"b\":0.5,\"a\":2}")) },
            { "szöveg szám helyett", docOf(entry("two_threads", "{\"f\":\"upsampleThreads\",\"b\":\"0\",\"a\":2}")) },
            { "mező nélküli bejegyzés", docOf(entry("two_threads", "")) },
            { "egy mező két gazdával", docOf(entry("two_threads", field) + "," + entry("engine", field)) },
            { "ugyanaz a lépés kétszer", docOf(entry("two_threads", field) + "," +
                                               entry("two_threads", "{\"f\":\"preload\",\"b\":0,\"a\":1}")) },
            { "túl sok bejegyzés", docOf(many) },
            { "negatív appliedAt", "{\"v\":1,\"appliedAt\":-5,\"entries\":[]}" },
            { "entries nem tömb", "{\"v\":1,\"appliedAt\":5,\"entries\":{}}" },
        };
        for (const Bad& b : bad) {
            ActionLog l;
            l.deserialize(doc); // legyen benne valami: a hibás tartalomnak ki kell ürítenie
            const bool ok = l.deserialize(b.text);
            check(!ok && l.empty() && l.json().empty(), b.label);
        }
    }
    {
        // Valódi fájl: mentés, betöltés, felülírás, hiányzó és hibás fájl.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / ("aq-3b-test-actions-" + std::to_string(AQ_GETPID()));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        const std::string path = (dir / "load_advisor.json").string();
        {
            ActionLog b;
            check(b.loadFromFile(path) && b.empty(), "hiányzó fájl: üres lista, nem hiba");
        }
        check(log.saveToFile(path), "mentés sikerül");
        check(!fs::exists(path + ".tmp"), "ideiglenes fájl nem marad");
        {
            ActionLog b;
            check(b.loadFromFile(path) && b.serialize() == doc, "a fájlból ugyanaz a lista töltődik be");
            // Betöltés után: ami már nem a tanácsadó értékén áll, kiesik.
            audioopt::AudioOptions o3 = o;
            o3.upsampleThreads = 1;
            check(b.prune(o3, p) && !findEntry(b, StepId::TwoThreads) && b.entries().size() == 2,
                  "betöltés után a közben átállított mező bejegyzése kiesik");
        }
        {
            ActionLog e; // üres lista mentése felülírja a régit
            check(e.saveToFile(path), "üres lista mentése sikerül");
            ActionLog b;
            b.deserialize(doc);
            check(b.loadFromFile(path) && b.empty(), "a felülírt fájlból üres lista jön");
        }
        {
            std::ofstream f(path, std::ios::binary | std::ios::trunc);
            f << doc.substr(0, doc.size() - 7);
        }
        {
            ActionLog b;
            b.deserialize(doc);
            check(!b.loadFromFile(path) && b.empty(), "csonka fájl: hamis, üres lista");
        }
        check(!log.saveToFile((dir / "nincs-ilyen-mappa" / "x.json").string()), "nem írható helyre a mentés hamis");
        fs::remove_all(dir, ec);
        check(!fs::exists(dir), "a teszt ideiglenes mappája törölve");
    }
}

json::Value jnum(double v) {
    json::Value x;
    x.type = json::Value::Type::Number;
    x.num = v;
    return x;
}

json::Value jstr(const char* s) {
    json::Value x;
    x.type = json::Value::Type::String;
    x.str = s;
    return x;
}

// 8. Az üzenet mezőinek elemzése.
void testMessageParsing() {
    std::printf("[8] A load_advisor_apply mezői\n");
    {
        static const char* const kNames[] = { "two_threads", "engine", "max_rate", "live_off", "tier", "upsample_off", "preload" };
        bool all = true;
        for (const char* n : kNames) {
            StepId id = StepId::Preload;
            all = all && stepIdFromName(n, id) && std::string(stepIdName(id)) == n;
        }
        check(all, "mind a hét lépés neve oda-vissza egyezik");
        StepId id = StepId::Tier;
        check(!stepIdFromName("precision", id) && !stepIdFromName("", id) && !stepIdFromName("la_action", id) &&
                  !stepIdFromName("Two_Threads", id) && !stepIdFromName("lower_target", id),
              "ismeretlen, kivett és régi nevek elutasítva");
    }
    int64_t v = -1;
    {
        const json::Value best = jstr("best"), bal = jstr("balanced"), low = jstr("low"), custom = jstr("custom");
        const json::Value two = jnum(2);
        check(parseStepTo(StepId::Tier, &bal, v) && v == static_cast<int64_t>(Tier::Balanced), "tier: balanced");
        check(parseStepTo(StepId::Tier, &low, v) && v == static_cast<int64_t>(Tier::Low), "tier: low");
        check(parseStepTo(StepId::Tier, &best, v) && v == static_cast<int64_t>(Tier::Best), "tier: best");
        check(!parseStepTo(StepId::Tier, &custom, v), "tier: custom nem cél");
        check(!parseStepTo(StepId::Tier, &two, v), "tier: szám nem fogadható el");
        check(!parseStepTo(StepId::Tier, nullptr, v), "tier: hiányzó érték");
    }
    {
        const json::Value r = jnum(192000), frac = jnum(192000.5), neg = jnum(-1), huge = jnum(1e18), s = jstr("192000");
        json::Value b;
        b.type = json::Value::Type::Bool;
        b.b = true;
        check(parseStepTo(StepId::MaxRate, &r, v) && v == 192000, "max_rate: egész szám");
        check(!parseStepTo(StepId::MaxRate, &frac, v), "max_rate: tört elutasítva");
        check(!parseStepTo(StepId::MaxRate, &neg, v), "max_rate: negatív elutasítva");
        check(!parseStepTo(StepId::MaxRate, &huge, v), "max_rate: képtelenül nagy elutasítva");
        check(!parseStepTo(StepId::MaxRate, &s, v), "max_rate: szöveg elutasítva");
        check(!parseStepTo(StepId::MaxRate, &b, v), "max_rate: logikai érték elutasítva");
        check(!parseStepTo(StepId::MaxRate, nullptr, v), "max_rate: hiányzó érték");
        const json::Value e = jnum(1);
        check(parseStepTo(StepId::Engine, &e, v) && v == 1, "engine: egész szám");
        check(!parseStepTo(StepId::Engine, nullptr, v), "engine: hiányzó érték");
    }
    {
        const json::Value junk = jstr("bármi");
        check(parseStepTo(StepId::TwoThreads, nullptr, v) && v == 0, "érték nélküli lépés: a mező elhagyható");
        check(parseStepTo(StepId::LiveOff, &junk, v) && v == 0, "érték nélküli lépés: a mező nem számít");
        check(parseStepTo(StepId::Preload, nullptr, v) && parseStepTo(StepId::UpsampleOff, nullptr, v), "preload, upsample_off: érték nélkül");
    }
}

// 9. Mi számít terhelést érintő beállításnak.
void testLoadSettings() {
    std::printf("[9] Terhelést érintő beállítások\n");
    const audioopt::AudioOptions o = baseOpts();
    {
        audioopt::AudioOptions b = o;
        check(!loadSettingsDiffer(o, b), "azonos beállítás: nincs eltérés");
        b.replayGain = 2;
        b.keepAwake = !b.keepAwake;
        b.netRecv = !b.netRecv;
        b.loadAdvisor = !b.loadAdvisor;
        b.preload = !b.preload;
        check(!loadSettingsDiffer(o, b), "ReplayGain, ébren tartás, hálózati vevő, a kapcsoló és az előbetöltés nem számít");
    }
    const auto differs = [&](void (*mut)(audioopt::AudioOptions&)) {
        audioopt::AudioOptions b = o;
        mut(b);
        return loadSettingsDiffer(o, b) && loadSettingsDiffer(b, o);
    };
    check(differs([](audioopt::AudioOptions& b) { b.upsampleRule = audioopt::UpsampleRule::Off; }), "a felmintavételezés kapcsolója számít");
    check(differs([](audioopt::AudioOptions& b) { b.upsampleEngine = 0; }), "a motor számít");
    check(differs([](audioopt::AudioOptions& b) { b.upsamplePreset = 1; }), "a szűrő előbeállítása számít");
    check(differs([](audioopt::AudioOptions& b) { b.upsamplePrecision = 24; }), "a pontosság számít");
    check(differs([](audioopt::AudioOptions& b) { b.upsampleThreads = 2; }), "a szálak száma számít");
    check(differs([](audioopt::AudioOptions& b) { b.upsampleMaxRate = 192000; }), "a felső korlát számít");
    check(differs([](audioopt::AudioOptions& b) { b.upsampleSystemAudio = false; }), "a rendszerhang felmintavételezése számít");
    check(differs([](audioopt::AudioOptions& b) { b.rateMode = audioopt::RateMode::Fixed; }), "a rátamód számít");
    check(differs([](audioopt::AudioOptions& b) { b.exclusive = !b.exclusive; }), "a kizárólagos mód számít");

    const ParamData p = bestParams();
    {
        ParamData q = p;
        check(!loadSettingsDiffer(p, q), "azonos lánc: nincs eltérés");
        q.preampDb = 3.0f;
        q.set(kFlagEq, !q.has(kFlagEq));
        check(!loadSettingsDiffer(p, q), "az EQ állítása nem terhelést érintő váltás");
        q = p;
        liveq::applyTier(q, liveq::kTierLow);
        check(loadSettingsDiffer(p, q), "a fokozat számít");
        q = p;
        q.set(kFlagConvolver, !q.has(kFlagConvolver));
        check(loadSettingsDiffer(p, q), "a konvolver kapcsolója számít");
    }
}

} // namespace

int main() {
    std::printf("=== test_load_advisor_actions: könnyítő lépések, visszavonás, pillanatkép ===\n");
    testPlan();
    testTier();
    testOldSnapshot();
    testFieldLevelUndo();
    testOwnership();
    testRollback();
    testJson();
    testSnapshot();
    testMessageParsing();
    testLoadSettings();
    std::printf("\nEredmény: %d OK, %d HIBA\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
