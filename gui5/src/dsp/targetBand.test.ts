/**
 * Beépített célok (`builtinTargets`), célsáv-számítások (`targetBand`) és a közös canvas-rajzoló
 * (`TargetBandLayer`) egységtesztjei (V3 3b-1, alterv 6. pont).
 */
import { describe, expect, it } from "vitest";
import {
  drawExpectedExcursion,
  drawTargetBands,
  TARGET_BAND_DASHES,
  type DrawableTargetBand,
} from "@/components/charts/TargetBandLayer";
import {
  BUILTIN_HP_TARGETS,
  BUILTIN_ROOM_TARGETS,
  evalRoomTargetAt,
  evaluateBuiltinTarget,
  ROOM_TARGET_LIMITS,
} from "@/dsp/builtinTargets";
import { compileBands, evalCompiledAt } from "@/dsp/eqMath";
import { interpolateLogF, makeLogGrid } from "@/dsp/headphoneTarget";
import {
  applyTiltDb,
  buildTargetBand,
  computeExpectedCurve,
  evaluateBandExcursions,
  normalizeCurveDb,
  referenceLevelDb,
  resolveNormMode,
  toleranceHalfWidthDb,
  yAxisLabelKeyForNorm,
} from "@/dsp/targetBand";
import { targetGrid } from "@/dsp/targetLibrary";
import type { EqBandPayload } from "@/ws/protocol";

describe("builtinTargets – motor szobacél-képlet és beépített fejhallgató-célok", () => {
  it("a szobaképlet egyezik a motor buildTargetCurve képletével (include/room/measurement_manager.hpp:101-139)", () => {
    const balanced = { model: "room_balanced" as const, bassDb: 4, trebleDb: -3, kneeHz: 160 };
    expect(evalRoomTargetAt(10, balanced)).toBeCloseTo(4, 5);
    expect(evalRoomTargetAt(20, balanced)).toBeCloseTo(4, 5);
    // 56.57 Hz = sqrt(20 * 160), log-közép -> pontosan +2 dB
    expect(evalRoomTargetAt(Math.sqrt(20 * 160), balanced)).toBeCloseTo(2, 4);
    expect(evalRoomTargetAt(160, balanced)).toBeCloseTo(0, 5);
    expect(evalRoomTargetAt(500, balanced)).toBeCloseTo(0, 5);
    expect(evalRoomTargetAt(1000, balanced)).toBeCloseTo(0, 5);
    // 4472.14 Hz = sqrt(1000 * 20000), log-közép -> pontosan -1.5 dB
    expect(evalRoomTargetAt(Math.sqrt(1000 * 20000), balanced)).toBeCloseTo(-1.5, 4);
    expect(evalRoomTargetAt(20000, balanced)).toBeCloseTo(-3, 5);
    expect(evalRoomTargetAt(24000, balanced)).toBeCloseTo(-3, 5);

    const flat = { model: "flat" as const, bassDb: 4, trebleDb: -3, kneeHz: 160 };
    for (const f of [10, 20, 100, 1000, 10000, 24000]) {
      expect(evalRoomTargetAt(f, flat)).toBe(0);
    }
  });

  it("minden beépített szobacél (6 db) a motor paraméterhatárain belül van", () => {
    expect(BUILTIN_ROOM_TARGETS).toHaveLength(6);
    for (const r of BUILTIN_ROOM_TARGETS) {
      expect(r.roomParams.bassDb).toBeGreaterThanOrEqual(ROOM_TARGET_LIMITS.bassMin);
      expect(r.roomParams.bassDb).toBeLessThanOrEqual(ROOM_TARGET_LIMITS.bassMax);
      expect(r.roomParams.trebleDb).toBeGreaterThanOrEqual(ROOM_TARGET_LIMITS.trebleMin);
      expect(r.roomParams.trebleDb).toBeLessThanOrEqual(ROOM_TARGET_LIMITS.trebleMax);
      expect(r.roomParams.kneeHz).toBeGreaterThanOrEqual(ROOM_TARGET_LIMITS.kneeMin);
      expect(r.roomParams.kneeHz).toBeLessThanOrEqual(ROOM_TARGET_LIMITS.kneeMax);
    }
  });

  it("a beépített fejhallgató/IEM célok csúcshelye ±1/24 oktávon belül van és 1 kHz-en normalizálva 0 dB", () => {
    const grid = targetGrid();
    const hpNeutral = BUILTIN_HP_TARGETS.find((d) => d.id === "hp_neutral")!;
    const iemNeutral = BUILTIN_HP_TARGETS.find((d) => d.id === "iem_neutral")!;

    for (const [def, expectedPeakHz] of [
      [hpNeutral, 2700],
      [iemNeutral, 2900],
    ] as const) {
      const raw = evaluateBuiltinTarget(def, grid);
      const { db: norm1k } = normalizeCurveDb(grid, raw, "1k");
      expect(interpolateLogF({ freq: grid, db: norm1k }, [1000])[0]).toBeCloseTo(0, 5);

      let peakIdx = 0;
      for (let i = 1; i < grid.length; i++) {
        if (norm1k[i]! > norm1k[peakIdx]!) peakIdx = i;
      }
      const peakF = grid[peakIdx]!;
      const diffOct = Math.abs(Math.log2(peakF / expectedPeakHz));
      expect(diffOct).toBeLessThanOrEqual(1 / 24 + 0.02);
    }
  });
});

describe("targetBand – tűréssáv, normalizálás, dőlés, várható görbe és kilépés", () => {
  it("a tűréssáv szélessége a megadott frekvenciákon és előbeállításokon pontos", () => {
    expect(toleranceHalfWidthDb(500, "headphone", "normal")).toBeCloseTo(2, 6);
    expect(toleranceHalfWidthDb(1000, "headphone", "normal")).toBeCloseTo(2, 6);
    expect(toleranceHalfWidthDb(8000, "headphone", "normal")).toBeCloseTo(3, 6);
    expect(toleranceHalfWidthDb(20000, "headphone", "normal")).toBeCloseTo(3, 6);
    expect(toleranceHalfWidthDb(Math.sqrt(1000 * 8000), "headphone", "normal")).toBeCloseTo(2.5, 5);

    expect(toleranceHalfWidthDb(50, "room", "normal")).toBeCloseTo(3, 6);
    expect(toleranceHalfWidthDb(100, "room", "normal")).toBeCloseTo(3, 6);
    expect(toleranceHalfWidthDb(200, "room", "normal")).toBeCloseTo(2, 6);
    expect(toleranceHalfWidthDb(1000, "room", "normal")).toBeCloseTo(2, 6);
    expect(toleranceHalfWidthDb(5000, "room", "normal")).toBeCloseTo(2, 6);
    expect(toleranceHalfWidthDb(10000, "room", "normal")).toBeCloseTo(3, 6);

    expect(toleranceHalfWidthDb(1000, "headphone", "tight")).toBeCloseTo(1, 6);
    expect(toleranceHalfWidthDb(1000, "headphone", "wide")).toBeCloseTo(3, 6);
  });

  it("a normalizálás 500 Hz-en, 1 kHz-en, 200–4000 Hz-en és 300–3000 Hz-en is 0 dB-t ad", () => {
    const grid = makeLogGrid(20, 20000, 24);
    const raw = grid.map((f) => 72 + 3 * Math.sin(Math.log2(f / 100)));

    const n500 = normalizeCurveDb(grid, raw, "500").db;
    expect(interpolateLogF({ freq: grid, db: n500 }, [500])[0]).toBeCloseTo(0, 6);

    const n1k = normalizeCurveDb(grid, raw, "1k").db;
    expect(interpolateLogF({ freq: grid, db: n1k }, [1000])[0]).toBeCloseTo(0, 6);

    const nHp = normalizeCurveDb(grid, raw, "band_200_4k").db;
    expect(referenceLevelDb(grid, nHp, "band_200_4k")).toBeCloseTo(0, 6);

    const nRoom = normalizeCurveDb(grid, raw, "band_300_3k").db;
    expect(referenceLevelDb(grid, nRoom, "band_300_3k")).toBeCloseTo(0, 6);

    // Dőlés 1 kHz körül: 1 kHz marad 0, 2 kHz -> -1 dB, 500 Hz -> +1 dB (-1 dB/okt mellett)
    const tilted = applyTiltDb(grid, n1k, -1, 1000);
    expect(interpolateLogF({ freq: grid, db: tilted }, [1000])[0]).toBeCloseTo(0, 5);
    expect(
      interpolateLogF({ freq: grid, db: tilted }, [2000])[0]! -
        interpolateLogF({ freq: grid, db: n1k }, [2000])[0]!
    ).toBeCloseTo(-1, 5);
    expect(
      interpolateLogF({ freq: grid, db: tilted }, [500])[0]! -
        interpolateLogF({ freq: grid, db: n1k }, [500])[0]!
    ).toBeCloseTo(1, 5);
  });

  it("várható görbe (V = M + EQ, preamp nélkül) egy ismert EQ-sávra és kilépés-jelzés a határon", () => {
    const grid = makeLogGrid(20, 20000, 24);
    const measurement = { freq: grid, db: grid.map(() => 80) }; // lapos 80 dB mérés
    const bands: EqBandPayload[] = [
      { type: 1, mode: 0, slope: 0, freq: 100, gain: 6, q: 1.0, width: 4 },
    ];
    const exp = computeExpectedCurve({
      grid,
      measurement,
      bands,
      sampleRate: 48000,
      norm: "1k",
      eqEnabled: true,
    });

    // A 100 Hz-hez legközelebbi rácsponton egzaktul, 100 Hz-en interpolálva 0.01 dB-en belül egyezik az eqMath-tal
    const compiled = compileBands(bands, 48000);
    const idx100 = grid.reduce((best, f, i) => (Math.abs(f - 100) < Math.abs(grid[best]! - 100) ? i : best), 0);
    const f100Grid = grid[idx100]!;
    const eqAtGrid = evalCompiledAt(compiled, f100Grid, 48000).magDb;
    const eq100 = evalCompiledAt(compiled, 100, 48000).magDb;
    const eq1k = evalCompiledAt(compiled, 1000, 48000).magDb;
    expect(exp.expectedDb[idx100]).toBeCloseTo(eqAtGrid - eq1k, 2);
    expect(interpolateLogF({ freq: exp.freq, db: exp.expectedDb }, [100])[0]).toBeCloseTo(
      eq100 - eq1k,
      2
    );
    expect(interpolateLogF({ freq: exp.freq, db: exp.expectedDb }, [1000])[0]).toBeCloseTo(0, 5);

    // Kilépés ellenőrzése lapos ±2 dB-es célsávon
    const band = buildTargetBand({
      freq: grid,
      rawCenterDb: grid.map(() => 0),
      kind: "headphone",
      tolerance: "normal",
      norm: "1k",
    });
    const exc = evaluateBandExcursions(exp.expectedDb, band.lo, band.hi);
    const idx1k = grid.reduce((best, f, i) => (Math.abs(f - 1000) < Math.abs(grid[best]! - 1000) ? i : best), 0);
    expect(exc[idx100]!.side).toBe("above");
    expect(exc[idx100]!.deltaDb).toBeGreaterThan(3);
    expect(exc[idx1k]!.side).toBe("inside");
    expect(exc[idx1k]!.deltaDb).toBe(0);

    // Határeset: pontosan a határon még bent van, 0.01-tel alatta már below
    const edge = evaluateBandExcursions([2, 2.01, -2, -2.01], [-2, -2, -2, -2], [2, 2, 2, 2]);
    expect(edge.map((e) => e.side)).toEqual(["inside", "above", "inside", "below"]);
  });

  it("resolveNormMode és yAxisLabelKeyForNorm a tényleges beállítást tükrözi", () => {
    expect(resolveNormMode("band", false, "room")).toBe("1k");
    expect(resolveNormMode("band", true, "room")).toBe("band_300_3k");
    expect(resolveNormMode("band", true, "headphone")).toBe("band_200_4k");
    expect(resolveNormMode("500", true, "room")).toBe("500");

    expect(yAxisLabelKeyForNorm("1k", false)).toBe("eqTarget.yAxisPlain");
    expect(yAxisLabelKeyForNorm("1k", true)).toBe("eqTarget.yAxis1k");
    expect(yAxisLabelKeyForNorm("500", true)).toBe("eqTarget.yAxis500");
    expect(yAxisLabelKeyForNorm("band_300_3k", true)).toBe("eqTarget.yAxisBandRoom");
    expect(yAxisLabelKeyForNorm("band_200_4k", true)).toBe("eqTarget.yAxisBandHp");
  });
});

interface RecordedOp {
  op: "fill" | "stroke";
  style: string;
  dash: number[];
  alpha: number;
}

function makeRecordingCtx(): { ctx: CanvasRenderingContext2D; ops: RecordedOp[] } {
  const ops: RecordedOp[] = [];
  const stateStack: Array<{ fillStyle: string; strokeStyle: string; dash: number[]; alpha: number }> = [];
  let cur = { fillStyle: "", strokeStyle: "", dash: [] as number[], alpha: 1 };

  const ctx = {
    get fillStyle() {
      return cur.fillStyle;
    },
    set fillStyle(v: string) {
      cur.fillStyle = v;
    },
    get strokeStyle() {
      return cur.strokeStyle;
    },
    set strokeStyle(v: string) {
      cur.strokeStyle = v;
    },
    get globalAlpha() {
      return cur.alpha;
    },
    set globalAlpha(v: number) {
      cur.alpha = v;
    },
    lineWidth: 1,
    save: () => {
      stateStack.push({ ...cur, dash: [...cur.dash] });
    },
    restore: () => {
      const prev = stateStack.pop();
      if (prev) cur = prev;
    },
    beginPath: () => {},
    closePath: () => {},
    rect: () => {},
    clip: () => {},
    moveTo: () => {},
    lineTo: () => {},
    setLineDash: (d: number[]) => {
      cur.dash = [...d];
    },
    fill: () => {
      ops.push({ op: "fill", style: cur.fillStyle, dash: [...cur.dash], alpha: cur.alpha });
    },
    stroke: () => {
      ops.push({ op: "stroke", style: cur.strokeStyle, dash: [...cur.dash], alpha: cur.alpha });
    },
  } as unknown as CanvasRenderingContext2D;

  return { ctx, ops };
}

describe("TargetBandLayer – rögzítő canvas-kontextus (R20 és max 3 sáv)", () => {
  const mkBand = (id: string, active: boolean, shift = 0): DrawableTargetBand => ({
    id,
    active,
    freq: [20, 100, 1000, 10000, 20000],
    lo: [-2 + shift, -2 + shift, -2 + shift, -3 + shift, -3 + shift],
    center: [0 + shift, 0 + shift, 0 + shift, 0 + shift, 0 + shift],
    hi: [2 + shift, 2 + shift, 2 + shift, 3 + shift, 3 + shift],
  });

  it("legfeljebb 3 sáv rajzolódik (a 4. nem), a kitöltés csak az aktív sávnál van, és minden középvonal szaggatott", () => {
    const { ctx, ops } = makeRecordingCtx();
    const bands: DrawableTargetBand[] = [
      mkBand("b1", true, 0),
      mkBand("b2", false, 2),
      mkBand("b3", false, -2),
      mkBand("b4", false, 5), // 4. sáv: nem rajzolódhat ki
    ];

    const drawn = drawTargetBands({
      ctx,
      plot: { x: 40, y: 10, w: 600, h: 300 },
      freqToX: (f) => 40 + (Math.log10(f / 20) / 3) * 600,
      dbToY: (d) => 160 - d * 10,
      bands,
      tokens: { inkMuted: "#A9B5C6", isDark: true },
    });

    expect(drawn).toBe(3);
    const fills = ops.filter((o) => o.op === "fill");
    expect(fills).toHaveLength(1); // csak az aktív sáv kitöltött
    expect(fills[0]!.style).toBe("#A9B5C6");
    expect(fills[0]!.alpha).toBeLessThan(0.25);

    // 3 sáv × (2 határvonal + 1 középvonal) = 9 stroke művelet
    const strokes = ops.filter((o) => o.op === "stroke");
    expect(strokes).toHaveLength(9);

    // Mindhárom eltérő szaggatási minta megjelenik, üres középvonal nélkül
    for (const expectedDash of TARGET_BAND_DASHES) {
      expect(strokes.some((s) => JSON.stringify(s.dash) === JSON.stringify(expectedDash))).toBe(true);
    }

    // R20: semleges --ink-muted, sehol nincs --ok vagy --danger szín
    const forbidden = ["#22C55E", "#4ADE80", "#EF4444", "#F87171", "#15803D", "#B91C1C"];
    for (const o of ops) {
      expect(forbidden).not.toContain(o.style.toUpperCase());
    }
  });

  it("drawExpectedExcursion csak a sávból kilépő szakaszt tölti ki a görbe színével (R20)", () => {
    const { ctx, ops } = makeRecordingCtx();
    const segs = drawExpectedExcursion({
      ctx,
      plot: { x: 40, y: 10, w: 600, h: 300 },
      freqToX: (f) => 40 + (Math.log10(f / 20) / 3) * 600,
      dbToY: (d) => 160 - d * 10,
      freq: [20, 100, 1000, 5000, 20000],
      expectedDb: [0, 5, 0, -5, 0], // 100 Hz-en felül, 5 kHz-en alul lép ki
      lo: [-2, -2, -2, -2, -2],
      hi: [2, 2, 2, 2, 2],
      curveColor: "#60A5FA",
    });
    expect(segs).toBe(2);
    expect(ops).toHaveLength(2);
    expect(ops.every((o) => o.op === "fill" && o.style === "#60A5FA")).toBe(true);

    // Ha minden pont a sávon belül van: 0 kitöltés
    const inside = makeRecordingCtx();
    const zeroSegs = drawExpectedExcursion({
      ctx: inside.ctx,
      plot: { x: 40, y: 10, w: 600, h: 300 },
      freqToX: (f) => 40 + (Math.log10(f / 20) / 3) * 600,
      dbToY: (d) => 160 - d * 10,
      freq: [20, 100, 1000, 5000, 20000],
      expectedDb: [0, 1.5, 0, -1.5, 0],
      lo: [-2, -2, -2, -2, -2],
      hi: [2, 2, 2, 2, 2],
      curveColor: "#60A5FA",
    });
    expect(zeroSegs).toBe(0);
    expect(inside.ops).toHaveLength(0);
  });
});
