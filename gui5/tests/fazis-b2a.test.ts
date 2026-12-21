/**
 * B2a: a közös többletfázis adatrétege (terv: `_eszkozok/terv-fazis-b2-2026-12-21.md`, 4. és 9. pont, B2a).
 * - A levezetés (`dsp/excessCommon.ts`) a motor VALÓDI kimenetén fut: `fixtures/excess-common-b1.json`, amelyet a
 *   `fixtures/gen_excess_common.cpp` állít elő a motor `computeExcessCommon` + `excessCommonResultJson` kódjával a B1
 *   szintetikus szobáin. A B1b nélküli (régebbi motor) változat ugyanez a válasz a négy B1b-mező nélkül.
 * - A tároló a valódi `useToolsStore`, elkapott `sendEngineMessage`-dzsel.
 * - Az állandó-egyezési teszt a C++ fejlécből (`include/room/excess_common.hpp`) olvassa ki a motor állandóit.
 */
import fs from "node:fs";
import path from "node:path";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import type {
  AnalysisExcessCommonResult,
  ClientMessage,
  MeasurementPointSummary,
  MeasurementResultMessage,
} from "@/ws/protocol";

const sent: ClientMessage[] = [];
let sendOk = true;
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    if (!sendOk) return false;
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
  switchToClassicUi: () => {},
}));

import {
  EXCESS_COMMON_CAP,
  EXCESS_CONST,
  classifyExcessCommon,
  dipBandsInBand,
  excessBandList,
  excessCommonKey,
  excessCommonPointIds,
  excessCommonRequest,
  excessSummary,
  excessThresholds,
  pointNumbers,
  type ExcessClassification,
  type ExcessCommonRequest,
} from "@/dsp/excessCommon";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";

// ---------------------------------------------------------------------------------------------------------------
// Fixtúrák: a motor valódi válaszai

type Case = "b13a" | "b13b" | "b13c" | "b14" | "b15" | "b15hi" | "b13c20";
const FX = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "fixtures/excess-common-b1.json"), "utf8")
) as Record<Case, AnalysisExcessCommonResult>;
/** A kérések, amelyekkel a generátor a motort hívta (B1b nélkül a levezetés ezekből veszi a sávot). */
const REQ: Record<Case, Pick<ExcessCommonRequest, "bandLoHz" | "bandHiHz" | "cycles">> = {
  b13a: { bandLoHz: 50, bandHiHz: 500, cycles: 6 },
  b13b: { bandLoHz: 50, bandHiHz: 5000, cycles: 6 },
  b13c: { bandLoHz: 50, bandHiHz: 200, cycles: 6 },
  b14: { bandLoHz: 120, bandHiHz: 500, cycles: 6 },
  b15: { bandLoHz: 120, bandHiHz: 500, cycles: 6 },
  b15hi: { bandLoHz: 500, bandHiHz: 5000, cycles: 6 },
  // A felület 20 Hz-es kérése (2026-12-21)
  b13c20: { bandLoHz: 20, bandHiHz: 500, cycles: 6 },
};
const CASES = Object.keys(REQ) as Case[];

/** A régebbi (B1b előtti) motor válasza: ugyanaz, a négy B1b-mező nélkül. */
function legacy(r: AnalysisExcessCommonResult): AnalysisExcessCommonResult {
  const { dip_bands: _d, raw_correctable: _r, loo_fail_ids: _l, params: _p, ...rest } = r;
  return rest as AnalysisExcessCommonResult;
}
const clone = (r: AnalysisExcessCommonResult) => JSON.parse(JSON.stringify(r)) as AnalysisExcessCommonResult;

function idxNear(r: AnalysisExcessCommonResult, f: number): number {
  let best = 0;
  r.freq.forEach((x, i) => {
    if (Math.abs(Math.log(x / f)) < Math.abs(Math.log(r.freq[best]! / f))) best = i;
  });
  return best;
}
const at = (cls: ExcessClassification, r: AnalysisExcessCommonResult, f: number) => cls.points[idxNear(r, f)]!;
const inBands = (f: number, bands: ReadonlyArray<readonly [number, number]>) =>
  bands.some((b) => f >= b[0] - 0.006 && f <= b[1] + 0.006);

// ---------------------------------------------------------------------------------------------------------------

describe("B2a: a motor állandóinak tükre", () => {
  it("az EXCESS_CONST egyezik az include/room/excess_common.hpp constexpr-jeivel (és mindet lefedi)", () => {
    const hpp = fs.readFileSync(path.resolve(process.cwd(), "../include/room/excess_common.hpp"), "utf8");
    const map: Record<string, keyof typeof EXCESS_CONST> = {
      kExcessPpo: "ppo",
      kExcessFMinHz: "fMinHz",
      kExcessFMaxHz: "fMaxHz",
      kExcessDefaultCycles: "defaultCycles",
      kExcessMinCycles: "minCycles",
      kExcessMaxCycles: "maxCycles",
      kExcessDefaultBandLoHz: "defaultBandLoHz",
      kExcessDefaultBandHiHz: "defaultBandHiHz",
      kExcessMinBandLoHz: "minBandLoHz",
      kExcessMaxBandHiHz: "maxBandHiHz",
      kExcessShortSweepSec: "shortSweepSec",
      kExcessShortSweepBandLoHz: "shortSweepBandLoHz",
      kExcessCoherenceSplitHz: "cohSplitHz",
      kExcessCoherenceLo: "cohLo",
      kExcessCoherenceHi: "cohHi",
      kExcessDipSmoothOct: "dipSmoothOct",
      kExcessDipDepthDb: "dipDepthDb",
      kExcessDipMaskHalfOct: "dipMaskHalfOct",
      kExcessMinGdMs: "minGdMs",
      kExcessMinSpanOct: "minSpanOct",
      kExcessDelayFitLoHz: "delayFitLoHz",
      kExcessDelayFitHiHz: "delayFitHiHz",
      kExcessMinPoints: "minPoints",
      kExcessLooCoherenceLo: "looCohLo",
      kExcessLooCoherenceHi: "looCohHi",
      kExcessLooMinGdMs: "looMinGdMs",
      kExcessLooMinKeep: "looMinKeep",
      kExcessLooMaxEdgeOct: "looMaxEdgeOct",
    };
    const found: string[] = [];
    for (const m of hpp.matchAll(/constexpr\s+\w+\s+(kExcess\w+)\s*=\s*([^;]+);/g)) {
      const name = m[1]!;
      const expr = m[2]!.trim();
      const frac = /^([\d.]+)\s*\/\s*([\d.]+)$/.exec(expr);
      const val = frac ? Number(frac[1]) / Number(frac[2]) : Number(expr);
      expect(Number.isFinite(val), `${name} = ${expr}`).toBe(true);
      expect(map[name], `${name} nincs tükrözve`).toBeDefined();
      expect(EXCESS_CONST[map[name]!], name).toBeCloseTo(val, 12);
      found.push(name);
    }
    expect(found.sort()).toEqual(Object.keys(map).sort());
  });

  it("a fixtúra params-a (B1b) ugyanezeket a küszöböket mondja", () => {
    for (const c of CASES) {
      const p = FX[c].params!;
      expect([p.coh_lo, p.coh_hi, p.coh_split_hz, p.min_gd_ms]).toEqual([
        EXCESS_CONST.cohLo,
        EXCESS_CONST.cohHi,
        EXCESS_CONST.cohSplitHz,
        EXCESS_CONST.minGdMs,
      ]);
      expect(p.min_span_oct).toBeCloseTo(EXCESS_CONST.minSpanOct, 5);
      expect([p.band_lo, p.band_hi, p.cycles]).toEqual([REQ[c].bandLoHz, REQ[c].bandHiHz, REQ[c].cycles]);
    }
  });

  it("B1b nélkül a sáv a kérésből jön, a motor vágásával (20–5000 Hz, 1–200 ciklus)", () => {
    const thr = excessThresholds(legacy(FX.b13a), { bandLoHz: 5, bandHiHz: 9000, cycles: 0.5 });
    expect(thr).toMatchObject({ bandLoHz: 20, bandHiHz: 5000, cycles: 1, fromEngine: false });
    expect(excessThresholds(FX.b13a, { bandLoHz: 5, bandHiHz: 9000, cycles: 0.5 })).toMatchObject({
      bandLoHz: 50,
      bandHiHz: 500,
      fromEngine: true,
    });
  });
});

describe("B2a: a levezetés a motor valódi kimenetén (B1 szobák)", () => {
  it("a „javítható” állapot pontosan a motor correctable-je (B1b-vel és nélküle is)", () => {
    for (const c of CASES) {
      for (const r of [FX[c], legacy(FX[c])]) {
        const cls = classifyExcessCommon(r, REQ[c]);
        const thr = cls.thresholds;
        cls.points.forEach((p, j) => {
          const f = r.freq[j]!;
          const inBand = f >= thr.bandLoHz && f <= thr.bandHiHz;
          expect(p.state === "outside", `${c} ${f} Hz sávon kívül`).toBe(!inBand);
          if (inBand) expect(p.state === "correctable", `${c} ${f} Hz`).toBe(inBands(f, r.correctable));
        });
      }
    }
  });

  it("invariánsok: „nincs mit javítani” csak |τ| < 0,2 ms, „gyenge egyezés” csak r < küszöb (500 Hz fölött 0,95)", () => {
    let nothing = 0;
    let weak = 0;
    for (const c of CASES) {
      for (const r of [FX[c], legacy(FX[c])]) {
        const cls = classifyExcessCommon(r, REQ[c]);
        cls.points.forEach((p, j) => {
          const f = r.freq[j]!;
          const gd = r.excess_gd_ms[j];
          const rr = r.coherence[j];
          if (p.code === "below_gd") {
            nothing++;
            expect(Math.abs(gd!), `${c} ${f} Hz`).toBeLessThan(EXCESS_CONST.minGdMs);
          }
          if (typeof gd === "number" && Math.abs(gd) >= EXCESS_CONST.minGdMs + 0.0001) {
            expect(p.state, `${c} ${f} Hz τ ${gd} ms`).not.toBe("nothing");
          }
          if (p.code === "weak_agreement") {
            weak++;
            const thr = f > 500 ? 0.95 : 0.9;
            expect(p.threshold, `${c} ${f} Hz`).toBe(thr);
            expect(rr!, `${c} ${f} Hz`).toBeLessThan(thr);
          }
        });
      }
    }
    expect(nothing).toBeGreaterThan(0);
    expect(weak).toBeGreaterThan(0);
  });

  it("negatív közös késés (≤ −0,2 ms) sem „nincs mit javítani” (B1.3b, B1b nélkül: völgy vagy kihagyás)", () => {
    const r = legacy(FX.b13b);
    const cls = classifyExcessCommon(r, REQ.b13b);
    const neg = cls.points.filter(
      (p, j) => p.state !== "outside" && p.state !== "correctable" && (r.excess_gd_ms[j] ?? 0) <= -0.2
    );
    expect(neg.length).toBeGreaterThan(0);
    for (const p of neg) expect(p.code).toBe("dip_or_loo");
  });

  it("B1.3a: a 95 Hz-es völgy „völgy” (B1b), B1b nélkül loo_ok: false mellett „völgy vagy egy pont kihagyása”", () => {
    expect(FX.b13a.loo_ok).toBe(false);
    expect(at(classifyExcessCommon(FX.b13a, REQ.b13a), FX.b13a, 95)).toEqual({ state: "not_correctable", code: "dip" });
    const old = legacy(FX.b13a);
    expect(at(classifyExcessCommon(old, REQ.b13a), old, 95)).toEqual({ state: "not_correctable", code: "dip_or_loo" });
  });

  it("B1.3 szoba 50–200 Hz-en (loo_ok: true): B1b nélkül a 95 Hz „völgy közelében”, B1b-vel „völgy”", () => {
    expect(FX.b13c.loo_ok).toBe(true);
    const old = legacy(FX.b13c);
    const clsOld = classifyExcessCommon(old, REQ.b13c);
    expect(at(clsOld, old, 95).code).toBe("near_dip");
    expect(clsOld.points.some((p) => p.code === "dip_or_loo")).toBe(false);
    expect(at(classifyExcessCommon(FX.b13c, REQ.b13c), FX.b13c, 95).code).toBe("dip");
  });

  it("B1.4: a 207–231 Hz „egy pont kihagyásakor eltűnt”, a [1, 2, 3] pont nélkül nem áll meg (nem „hibás pont”)", () => {
    const r = FX.b14;
    const cls = classifyExcessCommon(r, REQ.b14);
    const p220 = at(cls, r, 220);
    expect(p220).toEqual({ state: "not_correctable", code: "loo_dropped", withoutIds: [1, 2, 3] });
    // A sávlista sora: pontosan a raw − correctable rész
    const rows = excessBandList(r, cls).rows;
    expect(rows.map((x) => [x.state, x.code])).toEqual([
      ["correctable", "correctable"],
      ["not_correctable", "loo_dropped"],
      ["not_correctable", "weak_agreement"],
      ["not_correctable", "too_narrow"],
    ]);
    const near = (a: number, b: number) => Math.abs(a - b) < 0.006;
    expect(near(rows[0]!.loHz, r.correctable[0]![0]) && near(rows[0]!.hiHz, r.correctable[0]![1])).toBe(true);
    // A „kihagyáskor eltűnt” sor: a correctable vége után kezdődik, és a raw_correctable végéig tart (206 → 231 Hz)
    expect(rows[1]!.loHz).toBeGreaterThan(r.correctable[0]![1]);
    expect(near(rows[1]!.hiHz, r.raw_correctable![0]![1])).toBe(true);
    expect([Math.round(rows[1]!.loHz), Math.round(rows[1]!.hiHz)]).toEqual([207, 231]);
    expect(rows[1]!.withoutIds).toEqual([1, 2, 3]);
    // Az eltérő pont a 4.: a lista mégsem azt nevezi meg (a felirat ezért csak „N. pont nélkül nem áll meg”)
    expect(rows[1]!.withoutIds).not.toContain(4);
    // B1b nélkül a kettő nem választható szét, és pontot sem mondunk
    const old = legacy(r);
    const pOld = at(classifyExcessCommon(old, REQ.b14), old, 220);
    expect(pOld).toEqual({ state: "not_correctable", code: "dip_or_loo" });
  });

  it("a loo_fail_ids csak akkor kerül egy sávrészhez, ha a kihagyás egyetlen szakaszt érintett (B1.3b: több → null)", () => {
    const r = FX.b13b;
    const cls = classifyExcessCommon(r, REQ.b13b);
    const dropped = cls.points.filter((p) => p.code === "loo_dropped");
    expect(dropped.length).toBeGreaterThan(1);
    for (const p of dropped) expect(p.withoutIds).toBeNull();
    // Az összegzés viszont kimondja, mely pontok kihagyásakor tűnt el valami
    expect(excessSummary(r, cls).looFailIds).toEqual([1, 2, 3, 4]);
    // B1.3a: egyetlen eltűnt szakasz (238 Hz) → a pontok hozzá tartoznak
    const a = classifyExcessCommon(FX.b13a, REQ.b13a);
    expect(at(a, FX.b13a, 238)).toEqual({ state: "not_correctable", code: "loo_dropped", withoutIds: [1, 2] });
  });

  it("B1.5: 250 Hz-en „gyenge egyezés” (r 0,83, kell 0,90); a sáv legkisebb r-je a sorban", () => {
    const r = FX.b15;
    const cls = classifyExcessCommon(r, REQ.b15);
    const j = idxNear(r, 250);
    expect(cls.points[j]).toEqual({ state: "not_correctable", code: "weak_agreement", threshold: 0.9 });
    expect(r.coherence[j]!.toFixed(2)).toBe("0.83");
    const row = excessBandList(r, cls).rows.find((x) => x.loHz <= 250 && x.hiHz >= 250)!;
    expect(row.code).toBe("weak_agreement");
    const inRow = r.coherence.filter((_, i) => r.freq[i]! >= row.loHz && r.freq[i]! <= row.hiHz);
    expect(row.minR).toBe(Math.min(...inRow.map(Number)));
  });

  it("500 Hz fölött a küszöb 0,95: a 0,90 ≤ r < 0,95 rácspontok „gyenge egyezés” (B1b-vel és nélküle)", () => {
    for (const r of [FX.b15hi, legacy(FX.b15hi)]) {
      const cls = classifyExcessCommon(r, REQ.b15hi);
      const mid = cls.points.filter((_, j) => {
        const rr = r.coherence[j];
        return r.freq[j]! > 500 && r.freq[j]! <= 5000 && typeof rr === "number" && rr >= 0.9 && rr < 0.95;
      });
      expect(mid.length).toBeGreaterThan(10);
      for (const p of mid) expect(p).toEqual({ state: "not_correctable", code: "weak_agreement", threshold: 0.95 });
    }
  });

  it("B1.3b: a 3 kHz-es sáv „nincs mit javítani” (a közös késés < 0,2 ms)", () => {
    const r = FX.b13b;
    expect(at(classifyExcessCommon(r, REQ.b13b), r, 3000)).toEqual({ state: "nothing", code: "below_gd" });
  });

  it("a dip_bands a vizsgált sávra vágva (a mérőjel szélén élőben látott 15,5–19,9 kHz-es völgy kimarad)", () => {
    const r = clone(FX.b13a);
    r.dip_bands = [...r.dip_bands!, [15453.84, 19896.97]];
    const thr = excessThresholds(r, REQ.b13a);
    expect(dipBandsInBand(r, thr)).toEqual([[80, 105.26]]);
    expect(dipBandsInBand(r, { ...thr, bandLoHz: 90 })).toEqual([[90, 105.26]]);
    // A sávon kívüli völgy semmit nem változtat a levezetésen
    expect(classifyExcessCommon(r, REQ.b13a).points).toEqual(classifyExcessCommon(FX.b13a, REQ.b13a).points);
  });

  it("nincs adat (null) → „nincs érvényes mérési adat”; a küszöbön lévő kerekített r → „a küszöbön”", () => {
    const r = clone(FX.b15);
    const j = idxNear(r, 300);
    r.coherence[j] = null;
    expect(classifyExcessCommon(r, REQ.b15).points[j]).toEqual({ state: "not_correctable", code: "no_data" });
    const r2 = clone(FX.b15);
    r2.coherence[j] = 0.9;
    expect(classifyExcessCommon(r2, REQ.b15).points[j]).toEqual({
      state: "not_correctable",
      code: "at_threshold",
      which: "r",
      threshold: 0.9,
    });
  });

  it("B1.4/B1.5: a sáv végén lévő, 1/3 oktávnál rövidebb jó szakasz „túl keskeny”", () => {
    for (const c of ["b14", "b15"] as const) {
      const r = FX[c];
      const p = at(classifyExcessCommon(r, REQ[c]), r, 490);
      expect(p).toEqual({ state: "not_correctable", code: "too_narrow" });
    }
  });

  it("a sávlista: egymás melletti, 1/12 oktávnál rövidebb szakaszok egy „vegyes” sorba kerülnek", () => {
    // Szintetikus rács a motor rácsán (96/okt.): 3-3 rácspontonként váltakozó jó és gyenge egyezés, 300–400 Hz
    const freq: number[] = [];
    for (let i = 0; ; i++) {
      const f = 10 * 2 ** (i / 96);
      if (f > 20000) break;
      freq.push(Number(f.toFixed(3)));
    }
    const band = freq.map((f) => f >= 300 && f <= 400);
    let k = 0;
    const coherence = freq.map((_, j) => (band[j] ? (Math.floor(k++ / 3) % 2 ? 0.5 : 0.99) : 0.99));
    const r: AnalysisExcessCommonResult = {
      ...clone(FX.b15),
      freq,
      coherence,
      excess_gd_ms: freq.map(() => 1),
      excess_deg: freq.map(() => 0),
      spread_deg: freq.map(() => 0),
      correctable: [],
      raw_correctable: [],
      dip_bands: [],
      loo_fail_ids: [],
      loo_ok: true,
      params: { ...FX.b15.params!, band_lo: 300, band_hi: 400 },
    };
    const rows = excessBandList(r, classifyExcessCommon(r)).rows;
    expect(rows).toHaveLength(1);
    expect(rows[0]).toMatchObject({ state: "mixed", code: "mixed" });
    expect(rows[0]!.count).toBeGreaterThan(5);
  });

  it("összegzés: a motor sávjai, a 3 pontos szigorú próba, és B1b nélkül nincs pontmegnevezés", () => {
    const s = excessSummary(FX.b14, classifyExcessCommon(FX.b14, REQ.b14));
    expect(s).toMatchObject({ pointCount: 4, strictLoo: false, looOk: false, looFailIds: [1, 2, 3], hasB1b: true });
    expect(s.correctable).toEqual(FX.b14.correctable);
    const three = { ...FX.b15, point_ids: [1, 2, 3] };
    expect(excessSummary(three, classifyExcessCommon(three, REQ.b15)).strictLoo).toBe(true);
    const old = legacy(FX.b14);
    expect(excessSummary(old, classifyExcessCommon(old, REQ.b14)).looFailIds).toBeNull();
  });

  it("pontszám a feliratban: a pontlista sorszáma, nem az azonosító", () => {
    const pts: MeasurementPointSummary[] = [
      { id: 4, snr_db: 40, peak_db: -10, has_ir: true },
      { id: 7, snr_db: 40, peak_db: -10, has_ir: true },
    ];
    expect(pointNumbers([7, 4, 9], pts)).toEqual([2, 1, null]);
  });
});

// ---------------------------------------------------------------------------------------------------------------
// Tároló

const FREQS = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
function measResult(
  points: Array<{ id: number; has_ir?: boolean }>,
  extra: Partial<MeasurementResultMessage> = {}
): MeasurementResultMessage {
  return {
    type: "measurement_result",
    channel: "both",
    freqs: FREQS,
    measured_dbs: FREQS.map(() => 0),
    target_dbs: FREQS.map(() => 0),
    bands: [],
    snr_db: 40,
    peak_db: -10,
    recommended_preamp_db: 0,
    speaker_low_cutoff_hz: 30,
    point_count: points.length,
    points: points.map((p) => ({ id: p.id, snr_db: 40, peak_db: -10, has_ir: p.has_ir ?? true })),
    ...extra,
  } as MeasurementResultMessage;
}
const ingest = (m: unknown) => useToolsStore.getState().ingestServerMessage(m as never);
const excessReqs = () =>
  sent.filter((m) => m.type === "analysis_request" && (m as { kind?: string }).kind === "excess_common") as Array<
    Extract<ClientMessage, { kind: "excess_common" }>
  >;
const room = () => useToolsStore.getState().room;
/** A motor hibaüzenete, ahogy a híd küldi (ws_bridge.hpp, analysisErrorJson); `req` nélkül is jöhet. */
const excessError = (error: string, channel: string, req?: string) => ({
  type: "measurement_error",
  step_id: "analysis_excess_common",
  error,
  point_id: 0,
  channel,
  kind: "excess_common",
  ...(req ? { req } : {}),
  message: "",
});
const request = (ids: number[], ch: "left" | "right" = "left", hi?: number) =>
  useToolsStore.getState().requestExcessCommon(ch, ids, hi);
const keyOf = (ids: number[], ch: "left" | "right" = "left", hi = 500) =>
  excessCommonKey(excessCommonRequest(ch, ids, hi));

describe("B2a: a tároló (requestExcessCommon, válasz, hiba, érvénytelenítés)", () => {
  beforeEach(() => {
    sendOk = true;
    useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
    useDspStore.setState({ caps: ["room_analysis", "room_phase", EXCESS_COMMON_CAP] });
    useToolsStore.getState().clearMeasurementPoints();
    sent.length = 0;
  });
  afterEach(() => {
    vi.useRealTimers();
  });

  it("a pontok: a látható, IR-es pontok növekvő sorrendben; az ellenőrző pontok nem", () => {
    ingest(
      measResult([{ id: 5 }, { id: 2 }, { id: 3, has_ir: false }, { id: 1 }], {
        verify: true,
        verify_point_count: 1,
        verify_points: [{ id: 9, snr_db: 40, peak_db: -10 }],
      })
    );
    expect(excessCommonPointIds(room().points)).toEqual([1, 2, 5]);
    expect(excessCommonPointIds(room().points, { 2: true })).toEqual([1, 5]);
  });

  it("a kérés mezőnként; ugyanazt nem küldi kétszer; más felső határ új kérés", () => {
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }, { id: 4 }]));
    expect(request([4, 2, 1, 2])).toBe("sent");
    expect(excessReqs()).toHaveLength(1);
    const m = excessReqs()[0]!;
    expect(m).toEqual({
      type: "analysis_request",
      kind: "excess_common",
      channel: "left",
      req: m.req,
      point_ids: [1, 2, 4],
      band_lo: 20,
      band_hi: 500,
      cycles: 6,
    });
    expect(m.req).toMatch(/^[A-Za-z0-9_-]{1,32}$/);
    expect(room().excessCommon[keyOf([1, 2, 4])]).toMatchObject({ status: "pending", req: m.req, result: null });
    expect(request([1, 2, 4])).toBe("cached");
    expect(excessReqs()).toHaveLength(1);
    expect(request([1, 2, 4], "left", 1000)).toBe("sent");
    expect(excessReqs()[1]).toMatchObject({ band_hi: 1000, point_ids: [1, 2, 4] });
    expect(request([1, 2, 4], "right")).toBe("sent");
    expect(excessReqs()[2]).toMatchObject({ channel: "right" });
  });

  it("3 pont alatt nincs kérés; az IR nélküli és az ellenőrző pont nem számít bele a 3-ba", () => {
    ingest(
      measResult([{ id: 1 }, { id: 2 }, { id: 3, has_ir: false }], {
        verify: true,
        verify_point_count: 1,
        verify_points: [{ id: 4, snr_db: 40, peak_db: -10 }],
      })
    );
    expect(request([1, 2])).toBe("too_few");
    expect(request([1, 2, 3])).toBe("too_few");
    expect(request([1, 2, 4])).toBe("too_few");
    expect(request([1, 2, 3, 4])).toBe("too_few");
    expect(excessReqs()).toHaveLength(0);
    expect(room().excessCommon).toEqual({});
  });

  it("a motor képessége nélkül nem kér (régebbi motor)", () => {
    useDspStore.setState({ caps: ["room_analysis", "room_phase"] });
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
    expect(request([1, 2, 3])).toBe("no_cap");
    expect(excessReqs()).toHaveLength(0);
  });

  it("a válasz a req szerint párosul; idegen vagy elavult válasz nem kerül be", () => {
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }, { id: 4 }]));
    request([1, 2, 3, 4]);
    const req = excessReqs()[0]!.req!;
    ingest({ ...FX.b13a, req: "idegen" });
    expect(room().excessCommon[keyOf([1, 2, 3, 4])]!.status).toBe("pending");
    ingest({ ...FX.b13a, req });
    const e = room().excessCommon[keyOf([1, 2, 3, 4])]!;
    expect(e.status).toBe("ok");
    expect(e.result).toEqual({ ...FX.b13a, req });
    expect(e.request).toEqual({ channel: "left", pointIds: [1, 2, 3, 4], bandLoHz: 20, bandHiHz: 500, cycles: 6 });
    // A ponthoz kötött elemzések és a mérés állapota érintetlen
    expect(room().analysis).toEqual({});
    expect(room().measureError).toBeNull();
  });

  it("a hibakódok a saját bejegyzésükhöz kerülnek; req nélkül a csatorna függő kérései kapják; újrapróbálás", () => {
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
    request([1, 2, 3]);
    request([1, 2, 3], "right");
    const [l, rr] = excessReqs();
    ingest(excessError("BUSY", "left", l!.req));
    expect(room().excessCommon[keyOf([1, 2, 3])]).toMatchObject({ status: "error", error: "BUSY" });
    expect(room().excessCommon[keyOf([1, 2, 3], "right")]!.status).toBe("pending");
    expect(room().measureError).toBeNull();
    // req nélküli hiba (pl. jogosultság): a jobb csatorna függő kérése kapja
    ingest(excessError("UNAUTHORIZED", "right"));
    expect(room().excessCommon[keyOf([1, 2, 3], "right")]).toMatchObject({ status: "error", error: "UNAUTHORIZED" });
    // A késve érkező válasz a már hibás kéréshez nem írja felül
    ingest({ ...FX.b13a, req: rr!.req, channel: "right" });
    expect(room().excessCommon[keyOf([1, 2, 3], "right")]!.status).toBe("error");
    // „Újra”: hibás bejegyzésnél új kérés megy
    expect(request([1, 2, 3])).toBe("sent");
    const retry = excessReqs()[2]!;
    expect(retry.req).not.toBe(l!.req);
    ingest(excessError("NOT_ENOUGH_POINTS", "left", retry.req));
    expect(room().excessCommon[keyOf([1, 2, 3])]).toMatchObject({ status: "error", error: "NOT_ENOUGH_POINTS" });
  });

  it("újrapróbáláskor a korábbi eredmény a számolás alatt megmarad; nem küldhető kérés → NOT_SENT", () => {
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
    request([1, 2, 3]);
    const req = excessReqs()[0]!.req!;
    ingest({ ...FX.b15, req });
    // Kész eredmény: nincs újrakérés
    expect(request([1, 2, 3])).toBe("cached");
    // Hiba után (pl. a felület kézi „Újra”-ja egy hibás bejegyzésen) a régi eredmény megmarad
    useToolsStore.setState((s) => ({
      room: {
        ...s.room,
        excessCommon: { [keyOf([1, 2, 3])]: { ...s.room.excessCommon[keyOf([1, 2, 3])]!, status: "error", error: "BUSY" } },
      },
    }));
    sendOk = false;
    expect(request([1, 2, 3])).toBe("not_sent");
    expect(room().excessCommon[keyOf([1, 2, 3])]).toMatchObject({ status: "error", error: "NOT_SENT" });
    sendOk = true;
    expect(request([1, 2, 3])).toBe("sent");
    expect(room().excessCommon[keyOf([1, 2, 3])]).toMatchObject({ status: "pending" });
    expect(room().excessCommon[keyOf([1, 2, 3])]!.result).toEqual({ ...FX.b15, req });
  });

  it("időkorlát: 60 s után TIMEOUT, és a késői válasz már nem írja felül", () => {
    vi.useFakeTimers();
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
    request([1, 2, 3]);
    const req = excessReqs()[0]!.req!;
    vi.advanceTimersByTime(59_000);
    expect(room().excessCommon[keyOf([1, 2, 3])]!.status).toBe("pending");
    vi.advanceTimersByTime(1_500);
    expect(room().excessCommon[keyOf([1, 2, 3])]).toMatchObject({ status: "error", error: "TIMEOUT" });
    ingest({ ...FX.b15, req });
    expect(room().excessCommon[keyOf([1, 2, 3])]!.status).toBe("error");
  });

  it("pont törlésekor a régi eredmény eldobódik (és a függő kérés válasza sem kerül vissza)", () => {
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }, { id: 4 }]));
    request([1, 2, 3, 4]);
    request([1, 3, 4]);
    const [a, b] = excessReqs();
    ingest({ ...FX.b13a, req: a!.req });
    expect(room().excessCommon[keyOf([1, 2, 3, 4])]!.status).toBe("ok");
    // A 2. pont törlése: a motor új pontlistát küld
    ingest({ type: "measurement_points_updated", point_count: 3, points: room().points.filter((p) => p.id !== 2) });
    expect(room().excessCommon[keyOf([1, 2, 3, 4])]).toBeUndefined();
    // A 2. pontot nem használó (függő) kérés marad
    expect(room().excessCommon[keyOf([1, 3, 4])]!.status).toBe("pending");
    ingest({ ...FX.b13a, req: a!.req });
    expect(room().excessCommon[keyOf([1, 2, 3, 4])]).toBeUndefined();
    ingest({ ...FX.b14, req: b!.req });
    expect(room().excessCommon[keyOf([1, 3, 4])]!.status).toBe("ok");
  });

  it("a motor elvesztette egy pont IR-jét (has_ir: false) → eldobódik; változatlan pontlistánál marad", () => {
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
    request([1, 2, 3]);
    ingest({ ...FX.b15, req: excessReqs()[0]!.req });
    ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }], { recomputed: true }));
    expect(room().excessCommon[keyOf([1, 2, 3])]!.status).toBe("ok");
    ingest(measResult([{ id: 1 }, { id: 2, has_ir: false }, { id: 3 }], { recomputed: true }));
    expect(room().excessCommon).toEqual({});
  });

  it("új sorozat, fájlbetöltés, törlés és újracsatlakozás: a tároló ürül", () => {
    const fill = () => {
      ingest(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
      request([1, 2, 3]);
      expect(Object.keys(room().excessCommon)).toHaveLength(1);
    };
    fill();
    useToolsStore.getState().startMeasurement();
    expect(room().excessCommon).toEqual({});
    fill();
    useToolsStore.getState().loadSavedMeasurement(measResult([{ id: 1 }, { id: 2 }, { id: 3 }]));
    expect(room().excessCommon).toEqual({});
    fill();
    useToolsStore.getState().clearMeasurementPoints();
    expect(room().excessCommon).toEqual({});
    fill();
    const req = excessReqs().at(-1)!.req;
    useToolsStore.getState().syncMeasurementPoints();
    expect(room().excessCommon).toEqual({});
    // A lezárt kérés késői válasza nem kerül be
    ingest({ ...FX.b15, req });
    expect(room().excessCommon).toEqual({});
  });
});
