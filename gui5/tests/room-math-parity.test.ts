import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { beforeAll, describe, expect, it } from "vitest";
import {
  computeRoomAbMidbandDeltaDb,
  computeRoomCorrectedCurve,
  computeRoomPreampDb,
  measurementBandToEqPayload,
} from "@/dsp/roomMath";
import { engineBellQToRbj } from "@/dsp/eqMath";
import type { MeasurementResultMessage } from "@/ws/protocol";

/**
 * Kiemel egy névvel ellátott JS függvényt (`function <name>(...) { ... }`) zárójelezés-számlálással
 * a régi `gui_integrated_system.html` befagyasztott, szó szerinti részletéből (`fixtures/legacy-4x/legacy-4x.js`),
 * hogy a teszt a RÉGI 4.0-s kódot futtassa.
 */
function extractJsFunction(source: string, fnName: string): string {
  const sig = `function ${fnName}(`;
  const start = source.indexOf(sig);
  if (start < 0) throw new Error(`Nem található a régi HTML-ben: ${sig}`);
  const braceStart = source.indexOf("{", start);
  if (braceStart < 0) throw new Error(`Nincs nyitó kapcsos zárójel: ${fnName}`);

  let depth = 0;
  let inSingle = false;
  let inDouble = false;
  let inTemplate = false;
  let inLineComment = false;
  let inBlockComment = false;

  for (let i = braceStart; i < source.length; i++) {
    const ch = source[i]!;
    const next = source[i + 1] ?? "";
    const prev = source[i - 1] ?? "";

    if (inLineComment) {
      if (ch === "\n") inLineComment = false;
      continue;
    }
    if (inBlockComment) {
      if (ch === "*" && next === "/") {
        inBlockComment = false;
        i++;
      }
      continue;
    }
    if (inSingle) {
      if (ch === "'" && prev !== "\\") inSingle = false;
      continue;
    }
    if (inDouble) {
      if (ch === '"' && prev !== "\\") inDouble = false;
      continue;
    }
    if (inTemplate) {
      if (ch === "`" && prev !== "\\") inTemplate = false;
      continue;
    }

    if (ch === "/" && next === "/") {
      inLineComment = true;
      i++;
      continue;
    }
    if (ch === "/" && next === "*") {
      inBlockComment = true;
      i++;
      continue;
    }
    if (ch === "'") {
      inSingle = true;
      continue;
    }
    if (ch === '"') {
      inDouble = true;
      continue;
    }
    if (ch === "`") {
      inTemplate = true;
      continue;
    }

    if (ch === "{") depth++;
    else if (ch === "}") {
      depth--;
      if (depth === 0) {
        return source.slice(start, i + 1);
      }
    }
  }
  throw new Error(`Nem zárult le a függvény: ${fnName}`);
}

interface LegacyRoomRuntime {
  normBand: (b: Record<string, unknown>, i: number) => Record<string, unknown>;
  computeRwPreampDb: (bandsL: unknown, bandsR: unknown) => number;
  computeRwAbMidbandDeltaDb: (bandsL: unknown, bandsR: unknown, preampDb: number) => number;
  computeCorrectedFromLegacy: (
    freqs: number[],
    baseMeasured: number[],
    bandList: unknown[]
  ) => number[] | null;
  setContext: (measuredData: MeasurementResultMessage | null, headroomDb: number) => void;
}

function loadLegacyRoomRuntime(): LegacyRoomRuntime {
  // A 4.x felület megszűnt: a régi forrás befagyasztott, szó szerinti részlete (3dc4864)
  const htmlPath = path.resolve(__dirname, "fixtures/legacy-4x/legacy-4x.js");
  const html = fs.readFileSync(htmlPath, "utf8");

  const normBandSrc = extractJsFunction(html, "normBand");
  const evalBiquadSrc = extractJsFunction(html, "evalBiquad");
  const curvePeakDbForSrc = extractJsFunction(html, "curvePeakDbFor");
  const computeRwPreampDbSrc = extractJsFunction(html, "computeRwPreampDb");
  const computeRwAbMidbandDeltaDbSrc = extractJsFunction(html, "computeRwAbMidbandDeltaDb");
  const drawRwCurvesSrc = extractJsFunction(html, "drawRwCurves");
  // Kiemeljük a drawRwCurves belső computeCorrected függvényét közvetlenül a régi HTML-ből
  const computeCorrectedSrc = extractJsFunction(drawRwCurvesSrc, "computeCorrected");

  let activeMeasuredData: MeasurementResultMessage | null = null;
  let activeHeadroom = -4.0;

  const sandbox: Record<string, unknown> = {
    Math,
    Array,
    Number,
    Object,
    parseFloat,
    currentDecramp: 0,
    LEGACY_TYPES: { peaking: 1, lowshelf: 5, highshelf: 3, lowpass: 4, highpass: 2 },
    document: {
      getElementById: (id: string) =>
        id === "rwHeadroomSlider" ? { value: String(activeHeadroom) } : null,
    },
    __getMeasuredData: () => activeMeasuredData,
    __setMeasuredData: (d: MeasurementResultMessage | null, h: number) => {
      activeMeasuredData = d;
      activeHeadroom = h;
    },
  };

  const script = `
    let rwMeasuredData = null;
    ${normBandSrc}
    ${evalBiquadSrc}
    ${curvePeakDbForSrc}
    ${computeRwPreampDbSrc}
    ${computeRwAbMidbandDeltaDbSrc}

    function runLegacyComputeCorrected(freqs, baseMeasured, bandList) {
      ${computeCorrectedSrc}
      return computeCorrected(baseMeasured, bandList);
    }

    function __syncContext(d, h) {
      rwMeasuredData = d;
      __setMeasuredData(d, h);
    }

    ({
      normBand,
      computeRwPreampDb,
      computeRwAbMidbandDeltaDb,
      computeCorrectedFromLegacy: runLegacyComputeCorrected,
      setContext: __syncContext,
    });
  `;

  return vm.runInNewContext(script, sandbox) as LegacyRoomRuntime;
}

/**
 * A régi felület a motor RLC (BT) harangjának Q-ját RBJ-Q-ként rajzolta. Az 5.3.0 óta az új felület a motor képletét
 * használja (`eq-harang-motor.test.ts`), ezért a régi kód itt az átszámított Q-t kapja; minden más egyezik.
 */
function withEngineQ<T extends { type?: number; gainDb?: number; gain?: number; q?: number }>(
  arr: ReadonlyArray<T> | undefined
): T[] {
  return (arr ?? []).map((b) =>
    (b.type || 1) === 1 ? { ...b, q: engineBellQToRbj(b.q || 1.0, b.gainDb ?? b.gain ?? 0) } : b
  );
}

function makeLogFreqs(count = 80): number[] {
  const lo = Math.log10(20);
  const hi = Math.log10(20000);
  return Array.from({ length: count }, (_, i) =>
    Number(Math.pow(10, lo + ((hi - lo) * i) / (count - 1)).toFixed(2))
  );
}

describe("Szobakorrekció kliensoldali matematika egyezése a régi 4.0 felülettel (vm-ből futtatva)", () => {
  let legacy: LegacyRoomRuntime;
  const freqs = makeLogFreqs(80);
  const baseMeasuredL = freqs.map((f) => Number((2.5 * Math.sin(Math.log2(f / 40))).toFixed(2)));
  const baseMeasuredR = freqs.map((f) => Number((2.0 * Math.cos(Math.log2(f / 55))).toFixed(2)));
  const targetDbs = freqs.map(() => 0);

  beforeAll(() => {
    legacy = loadLegacyRoomRuntime();
  });

  function toLegacyNormBands(
    arr: ReadonlyArray<{ type?: number; freq: number; gainDb?: number; gain?: number; q?: number }> | undefined
  ) {
    return withEngineQ(arr).map((b, i) =>
      legacy.normBand(
        {
          freq: b.freq,
          gain: typeof b.gainDb === "number" ? b.gainDb : (b.gain ?? 0),
          q: b.q,
          type: b.type || 1,
          mode: 0,
          slope: 0,
        },
        i
      )
    );
  }

  it("measurementBandToEqPayload pontosan mode: 0 (RlcBt), type || 1, q || 1.0 és gainDb/gain fallback", () => {
    expect(measurementBandToEqPayload({ type: 1, freq: 12000, gainDb: 6.5, q: 12 })).toEqual({
      type: 1,
      mode: 0,
      slope: 0,
      freq: 12000,
      gain: 6.5,
      q: 12,
      width: 4.0,
    });
    expect(
      measurementBandToEqPayload({ type: 0, freq: 800, gainDb: undefined as unknown as number, gain: -3.2, q: 0 })
    ).toEqual({
      type: 1,
      mode: 0,
      slope: 0,
      freq: 800,
      gain: -3.2,
      q: 1.0,
      width: 4.0,
    });
  });

  it("1. Fixture: közös (common) szobamérés – preamp, korrigált görbe és A/B delta eltérés ≤ 0,01 dB", () => {
    const res: MeasurementResultMessage = {
      type: "measurement_result",
      channel: "both",
      snr_db: 40.2,
      peak_db: -15.0,
      recommended_preamp_db: -5.0,
      speaker_low_cutoff_hz: 42,
      point_count: 3,
      points: [{ id: 1, snr_db: 40.2, peak_db: -15.0 }],
      freqs,
      measured_dbs: baseMeasuredL,
      target_dbs: targetDbs,
      bands: [
        { type: 1, freq: 54, gainDb: -7.4, q: 4.5 },
        { type: 1, freq: 112, gainDb: 3.2, q: 2.1 },
        { type: 1, freq: 145, gainDb: 2.4, q: 2.6 },
        { type: 1, freq: 420, gainDb: -2.1, q: 1.8 },
        { type: 3, freq: 6500, gainDb: -1.8, q: 0.71 },
      ],
    };

    const legacyBands = toLegacyNormBands(res.bands);

    for (const headroom of [-4.0, -6.0, -1.0]) {
      legacy.setContext(res, headroom);
      const oldPreamp = legacy.computeRwPreampDb(legacyBands, null);
      const newPreamp = computeRoomPreampDb(res, "common", headroom);
      expect(Math.abs(newPreamp - oldPreamp)).toBeLessThanOrEqual(0.01);

      const oldAb = legacy.computeRwAbMidbandDeltaDb(legacyBands, null, oldPreamp);
      const newAb = computeRoomAbMidbandDeltaDb(res, "common", newPreamp);
      expect(Math.abs(newAb - oldAb)).toBeLessThanOrEqual(0.01);
    }

    const oldCorr = legacy.computeCorrectedFromLegacy(freqs, baseMeasuredL, withEngineQ(res.bands))!;
    const newCorr = computeRoomCorrectedCurve(baseMeasuredL, res.bands, freqs)!;
    expect(newCorr.length).toBe(oldCorr.length);
    let maxCurveDiff = 0;
    for (let i = 0; i < oldCorr.length; i++) {
      maxCurveDiff = Math.max(maxCurveDiff, Math.abs(newCorr[i]! - oldCorr[i]!));
    }
    expect(maxCurveDiff).toBeLessThanOrEqual(0.01);
  });

  it("2. Fixture: split L/R mérés – preamp, bal/jobb korrigált görbe és A/B delta eltérés ≤ 0,01 dB", () => {
    const res: MeasurementResultMessage = {
      type: "measurement_result",
      channel: "both",
      snr_db: 42.0,
      peak_db: -14.0,
      recommended_preamp_db: -6.0,
      speaker_low_cutoff_hz: 40,
      point_count: 2,
      points: [
        { id: 1, snr_db: 42.5, peak_db: -14.0 },
        { id: 2, snr_db: 41.5, peak_db: -14.2 },
      ],
      freqs,
      measured_dbs: baseMeasuredL,
      target_dbs: targetDbs,
      measured_left_dbs: baseMeasuredL,
      measured_right_dbs: baseMeasuredR,
      bands: [{ type: 1, freq: 60, gainDb: -6.0, q: 4.0 }],
      bands_left: [
        { type: 1, freq: 52, gainDb: -8.1, q: 5.2 },
        { type: 1, freq: 130, gainDb: 3.8, q: 2.9 },
        { type: 5, freq: 90, gainDb: 1.9, q: 0.71 },
      ],
      bands_right: [
        { type: 1, freq: 58, gainDb: -6.2, q: 4.4 },
        { type: 1, freq: 195, gainDb: 4.1, q: 3.3 },
        { type: 1, freq: 2400, gainDb: -1.7, q: 2.2 },
      ],
    };

    const legacyL = toLegacyNormBands(res.bands_left);
    const legacyR = toLegacyNormBands(res.bands_right);

    for (const headroom of [-4.0, -7.5]) {
      legacy.setContext(res, headroom);
      const oldPreamp = legacy.computeRwPreampDb(legacyL, legacyR);
      const newPreamp = computeRoomPreampDb(res, "split", headroom);
      expect(Math.abs(newPreamp - oldPreamp)).toBeLessThanOrEqual(0.01);

      const oldAb = legacy.computeRwAbMidbandDeltaDb(legacyL, legacyR, oldPreamp);
      const newAb = computeRoomAbMidbandDeltaDb(res, "split", newPreamp);
      expect(Math.abs(newAb - oldAb)).toBeLessThanOrEqual(0.01);
    }

    const oldCorrL = legacy.computeCorrectedFromLegacy(freqs, baseMeasuredL, withEngineQ(res.bands_left))!;
    const newCorrL = computeRoomCorrectedCurve(baseMeasuredL, res.bands_left, freqs)!;
    const oldCorrR = legacy.computeCorrectedFromLegacy(freqs, baseMeasuredR, withEngineQ(res.bands_right))!;
    const newCorrR = computeRoomCorrectedCurve(baseMeasuredR, res.bands_right, freqs)!;

    let maxDiff = 0;
    for (let i = 0; i < freqs.length; i++) {
      maxDiff = Math.max(
        maxDiff,
        Math.abs(newCorrL[i]! - oldCorrL[i]!),
        Math.abs(newCorrR[i]! - oldCorrR[i]!)
      );
    }
    expect(maxDiff).toBeLessThanOrEqual(0.01);
  });

  it("3. Fixture: nagy Q-jú 10 kHz feletti kiemelés – 600 pontos rács, korrigált görbe és A/B delta eltérés ≤ 0,01 dB", () => {
    const res: MeasurementResultMessage = {
      type: "measurement_result",
      channel: "both",
      snr_db: 44.0,
      peak_db: -13.0,
      recommended_preamp_db: -9.5,
      speaker_low_cutoff_hz: 45,
      point_count: 1,
      points: [{ id: 1, snr_db: 44.0, peak_db: -13.0 }],
      freqs,
      measured_dbs: baseMeasuredL,
      target_dbs: targetDbs,
      bands: [
        { type: 1, freq: 11850, gainDb: 7.4, q: 14.0 },
        { type: 1, freq: 15600, gainDb: 6.2, q: 16.0 },
        { type: 1, freq: 16100, gainDb: 3.1, q: 11.0 },
        { type: 1, freq: 1400, gainDb: -2.4, q: 3.5 },
      ],
    };

    const legacyBands = toLegacyNormBands(res.bands);
    legacy.setContext(res, -4.0);
    const oldPreamp = legacy.computeRwPreampDb(legacyBands, null);
    const newPreamp = computeRoomPreampDb(res, "common", -4.0);
    expect(oldPreamp).toBeLessThan(-10.0);
    expect(Math.abs(newPreamp - oldPreamp)).toBeLessThanOrEqual(0.01);

    const oldAb = legacy.computeRwAbMidbandDeltaDb(legacyBands, null, oldPreamp);
    const newAb = computeRoomAbMidbandDeltaDb(res, "common", newPreamp);
    expect(Math.abs(newAb - oldAb)).toBeLessThanOrEqual(0.01);

    const oldCorr = legacy.computeCorrectedFromLegacy(freqs, baseMeasuredL, withEngineQ(res.bands))!;
    const newCorr = computeRoomCorrectedCurve(baseMeasuredL, res.bands, freqs)!;
    let maxDiff = 0;
    for (let i = 0; i < freqs.length; i++) {
      maxDiff = Math.max(maxDiff, Math.abs(newCorr[i]! - oldCorr[i]!));
    }
    expect(maxDiff).toBeLessThanOrEqual(0.01);
  });

  it("4. Fixture: üres sávok recommended_preamp_db tartalékkal (L20971–20974) – eltérés ≤ 0,01 dB", () => {
    const resNeg: MeasurementResultMessage = {
      type: "measurement_result",
      channel: "both",
      snr_db: 39.0,
      peak_db: -16.0,
      recommended_preamp_db: -3.2,
      speaker_low_cutoff_hz: 50,
      point_count: 1,
      points: [{ id: 1, snr_db: 39.0, peak_db: -16.0 }],
      freqs,
      measured_dbs: baseMeasuredL,
      target_dbs: targetDbs,
      bands: [],
      bands_left: [],
      bands_right: [],
    };

    for (const eqMode of ["common", "split"] as const) {
      legacy.setContext(resNeg, -4.0);
      const oldPreamp = legacy.computeRwPreampDb([], eqMode === "split" ? [] : null);
      const newPreamp = computeRoomPreampDb(resNeg, eqMode, -4.0);
      expect(oldPreamp).toBe(-7.2);
      expect(Math.abs(newPreamp - oldPreamp)).toBeLessThanOrEqual(0.01);

      const oldAb = legacy.computeRwAbMidbandDeltaDb([], eqMode === "split" ? [] : null, oldPreamp);
      const newAb = computeRoomAbMidbandDeltaDb(resNeg, eqMode, newPreamp);
      expect(Math.abs(newAb - oldAb)).toBeLessThanOrEqual(0.01);
    }

    // Ha a tartalék is 0 dB -> 0.0 dB
    const resZero: MeasurementResultMessage = { ...resNeg, recommended_preamp_db: 0 };
    legacy.setContext(resZero, -4.0);
    expect(computeRoomPreampDb(resZero, "common", -4.0)).toBe(legacy.computeRwPreampDb([], null));
  });
});
