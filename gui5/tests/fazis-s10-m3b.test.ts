/**
 * S10-M3b (vállalt kockázat): a hibás terület sávozása.
 *  - a túllógás ott van, ahol a beállítás utáni görbe a segédvonal fölé megy, a segédvonal és a görbe között;
 *  - a völgy nélküli késés ott, ahol a szűrő völgyön kívül jelentősen késleltet, a mért és a beállított görbe között;
 *  - helyes beállításnál nincs sávozás; egy kapcsolóval kivehető; számot vagy feliratot nem rajzol.
 */
import { describe, expect, it } from "vitest";
import { addedGdMs, helperLineMs, psBand, PS_WARN, type PhaseSmoothSection } from "@/dsp/phaseSmooth";
import { highlightSpans, PHASE_SMOOTH_HIGHLIGHT, phaseSmoothHighlightLayer } from "@/views/measure/phaseSmoothHighlight";
import type { AnalysisExcessCommonResult } from "@/ws/protocol";

const SR = 48000;
const GOOD: PhaseSmoothSection = { f0: 40, q: 2 };
function grid(): number[] {
  const out: number[] = [];
  for (let i = 0; ; i++) {
    const f = 10 * Math.pow(2, i / 96);
    if (f > 20000) break;
    out.push(f);
  }
  return out;
}
function fixture(): AnalysisExcessCommonResult {
  const freq = grid();
  const ap = addedGdMs(freq, [GOOD], SR);
  const n = freq.length;
  return {
    type: "analysis_result",
    kind: "excess_common",
    point_id: -1,
    channel: "left",
    sr: SR,
    freq,
    excess_gd_ms: ap.map((a) => 40 - a),
    excess_deg: new Array(n).fill(0),
    spread_deg: new Array(n).fill(5),
    coherence: new Array(n).fill(0.98),
    correctable: [[30, 60]],
    point_ids: [1, 2, 3, 4],
    loo_ok: true,
    dip_bands: [],
    raw_correctable: [[30, 60]],
    loo_fail_ids: [],
  };
}
const BAND = psBand(30, 500)!;

describe("S10-M3b: sávozás helye", () => {
  it("helyes beállításnál nincs sávozás", () => {
    const res = fixture();
    expect(highlightSpans(res, [GOOD], BAND, helperLineMs(res, BAND))).toEqual([]);
    expect(highlightSpans(res, [], BAND, helperLineMs(res, BAND))).toEqual([]);
  });

  it("túllógás: a segédvonal fölötti rész, a segédvonal és a görbe között; völgy nélküli késés a völgyön kívül", () => {
    const res = fixture();
    const helper = helperLineMs(res, BAND)!;
    // Keskeny (Q = 2,5) szakasz: a fő hatása a 150 Hz körüli, völgyön kívüli rész (egy Q = 1-esé 30 Hz-ig ér)
    const secs = [GOOD, { f0: 150, q: 2.5 }];
    const spans = highlightSpans(res, secs, BAND, helper);
    const add = addedGdMs(res.freq, secs, SR);
    const over = spans.filter((s) => s.kind === "over");
    const noV = spans.filter((s) => s.kind === "no_valley");
    expect(over.length).toBeGreaterThan(0);
    expect(noV.length).toBeGreaterThan(0);
    for (const s of over) {
      s.x.forEach((f, k) => {
        expect(f).toBeGreaterThanOrEqual(30);
        expect(f).toBeLessThanOrEqual(300);
        expect(s.bottom[k]).toBe(helper);
        expect(s.top[k]!).toBeGreaterThan(helper + PS_WARN.overMs);
      });
    }
    for (const s of noV) {
      s.x.forEach((f, k) => {
        // A völgyön (30–60 Hz) kívül, a sávon belül; a sáv a mért és a beállított görbe között
        expect(f > 60 && f <= 300).toBe(true);
        const i = res.freq.indexOf(f);
        expect(s.bottom[k]).toBe(res.excess_gd_ms[i]);
        expect(s.top[k]! - s.bottom[k]!).toBeCloseTo(add[i]!, 9);
        expect(add[i]!).toBeGreaterThan(PS_WARN.sigMs);
      });
    }
    // A 150 Hz-es szakasz közepe a völgy nélküli részben van
    expect(noV.some((s) => s.x[0]! <= 150 && s.x[s.x.length - 1]! >= 150)).toBe(true);
  });

  it("egy kapcsolóval kivehető, és nem rajzol szöveget", () => {
    const res = fixture();
    const spans = highlightSpans(res, [{ f0: 150, q: 1 }], BAND, helperLineMs(res, BAND));
    expect(PHASE_SMOOTH_HIGHLIGHT).toBe(true);
    expect(phaseSmoothHighlightLayer(spans, false)).toBeNull();
    expect(phaseSmoothHighlightLayer([], true)).toBeNull();
    const layer = phaseSmoothHighlightLayer(spans, true)!;
    const calls: string[] = [];
    const ctx = new Proxy(
      {},
      {
        get: (_t, p) => (typeof p === "string" && !["strokeStyle", "globalAlpha", "lineWidth", "fillStyle"].includes(p)
          ? (..._a: unknown[]) => calls.push(p)
          : undefined),
        set: () => true,
      }
    ) as unknown as CanvasRenderingContext2D;
    layer(ctx, {
      plot: { l: 0, t: 0, w: 600, h: 300 },
      xOf: (f) => Math.log10(f / 10) * 180,
      yOf: (v) => 300 - v * 5,
      domain: [10, 20000],
      yRange: [0, 60],
      colors: { text: "#000", ui: { "--warn": "#c80" } } as never,
    });
    expect(calls).toContain("clip");
    expect(calls).toContain("stroke");
    expect(calls).not.toContain("fillText");
  });
});
