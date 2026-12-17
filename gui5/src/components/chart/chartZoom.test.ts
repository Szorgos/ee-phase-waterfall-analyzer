/**
 * J3: tiszta egységtesztek a mérési grafikonok nagyító segédjére (`chartZoom.ts`, DOM nélkül).
 * Ellenőrzi: a kurzor alatti érték helyben marad log- és lineáris tengelyen, a 64× és a teljes tartomány határai
 * tartanak, az eltolás a tartományon belül marad, a szorítás és a visszaállítás működik.
 */
import { describe, expect, it } from "vitest";
import {
  CHART_ZOOM_FACTOR,
  CHART_ZOOM_MAX,
  clampRangeToBounds,
  freqTicksForView,
  panXRange,
  resetChartZoom,
  resolveChartZoom,
  zoomXRange,
  zoomYRange,
} from "@/components/chart/chartZoom";

describe("J3: chartZoom tiszta matematika", () => {
  it("log-frekvenciatengelyen a kurzor alatti frekvencia nagyítás után is ugyanazon a helyen marad", () => {
    const full: [number, number] = [20, 20000];
    // 1 kHz relatív helye a 20–20000 Hz log-skálán
    const anchorF = 1000;
    const frac = (Math.log10(anchorF) - Math.log10(full[0])) / (Math.log10(full[1]) - Math.log10(full[0]));
    const next = zoomXRange(full, null, frac, 2, "logFreq")!;
    expect(next).not.toBeNull();
    // A nagyított tartományban 1 kHz pontosan ugyanezen a `frac` arányon áll
    const fracAfter = (Math.log10(anchorF) - Math.log10(next[0])) / (Math.log10(next[1]) - Math.log10(next[0]));
    expect(fracAfter).toBeCloseTo(frac, 9);
    // A dekád-szélesség pontosan a felére szűkült
    const spanBefore = Math.log10(full[1]) - Math.log10(full[0]);
    const spanAfter = Math.log10(next[1]) - Math.log10(next[0]);
    expect(spanBefore / spanAfter).toBeCloseTo(2, 9);
  });

  it("lineáris időtengelyen a kurzor alatti időpont nagyítás után is ugyanott marad", () => {
    const full: [number, number] = [0, 200];
    const frac = 0.35; // 70 ms
    const anchorMs = full[0] + frac * (full[1] - full[0]);
    const next = zoomXRange(full, null, frac, 4, "linTime")!;
    expect(next).not.toBeNull();
    const fracAfter = (anchorMs - next[0]) / (next[1] - next[0]);
    expect(fracAfter).toBeCloseTo(frac, 9);
    expect(next[1] - next[0]).toBeCloseTo(50, 9);
  });

  it("64× felső határ és teljes tartomány alsó határ: log- és lineáris tengelyen is tart", () => {
    const fullLog: [number, number] = [20, 20000];
    let zLog: [number, number] | null = null;
    for (let i = 0; i < 60; i++) zLog = zoomXRange(fullLog, zLog, 0.5, CHART_ZOOM_FACTOR, "logFreq");
    expect(zLog).not.toBeNull();
    const fullLogSpan = Math.log10(fullLog[1]) - Math.log10(fullLog[0]);
    const zLogSpan = Math.log10(zLog![1]) - Math.log10(zLog![0]);
    expect(fullLogSpan / zLogSpan).toBeCloseTo(CHART_ZOOM_MAX, 6);

    // Kicsinyítéssel a teljes tartománynál szélesebbre nem megy: visszaáll null-ra
    expect(zoomXRange(fullLog, null, 0.5, 1 / CHART_ZOOM_FACTOR, "logFreq")).toBeNull();
    let outLog = zLog;
    for (let i = 0; i < 80; i++) outLog = zoomXRange(fullLog, outLog, 0.5, 1 / CHART_ZOOM_FACTOR, "logFreq");
    expect(outLog).toBeNull();

    const fullLin: [number, number] = [-10, 190];
    let zLin: [number, number] | null = null;
    for (let i = 0; i < 60; i++) zLin = zoomXRange(fullLin, zLin, 0.25, CHART_ZOOM_FACTOR, "linTime");
    expect(zLin).not.toBeNull();
    expect((fullLin[1] - fullLin[0]) / (zLin![1] - zLin![0])).toBeCloseTo(CHART_ZOOM_MAX, 6);
    expect(zLin![0]).toBeGreaterThanOrEqual(fullLin[0]);
    expect(zLin![1]).toBeLessThanOrEqual(fullLin[1]);
  });

  it("eltolás (panXRange): a teljes tartományon belül marad, a nagyítás mértéke nem változik", () => {
    const full: [number, number] = [20, 20000];
    const start = zoomXRange(full, null, 0.5, 4, "logFreq")!;
    const startSpan = Math.log10(start[1]) - Math.log10(start[0]);

    const right = panXRange(full, start, 0.25, "logFreq")!;
    expect(right[0]).toBeGreaterThan(start[0]);
    expect(Math.log10(right[1]) - Math.log10(right[0])).toBeCloseTo(startSpan, 9);

    // Jobb szélnek tolva megáll 20 kHz-nél
    const farRight = panXRange(full, start, 50, "logFreq")!;
    expect(farRight[1]).toBeCloseTo(20000, 6);
    expect(Math.log10(farRight[1]) - Math.log10(farRight[0])).toBeCloseTo(startSpan, 9);

    // Bal szélnek tolva megáll 20 Hz-nél
    const farLeft = panXRange(full, start, -50, "logFreq")!;
    expect(farLeft[0]).toBeCloseTo(20, 6);
    expect(Math.log10(farLeft[1]) - Math.log10(farLeft[0])).toBeCloseTo(startSpan, 9);

    // Teljes nézetben az eltolás null marad
    expect(panXRange(full, null, 0.2, "logFreq")).toBeNull();
  });

  it("Y-nagyítás (zoomYRange): a kurzor magasságánál nagyít, a teljes y-tartománynál szélesebbre nem", () => {
    const fullY: [number, number] = [-24, 24];
    const frac = 0.75; // +12 dB
    const anchorY = fullY[0] + frac * (fullY[1] - fullY[0]);
    const next = zoomYRange(fullY, null, frac, 2)!;
    expect(next).not.toBeNull();
    expect(next[1] - next[0]).toBeCloseTo(24, 9);
    expect((anchorY - next[0]) / (next[1] - next[0])).toBeCloseTo(frac, 9);
    expect(next[0]).toBeGreaterThanOrEqual(fullY[0]);
    expect(next[1]).toBeLessThanOrEqual(fullY[1]);

    // Kicsinyítéssel visszaáll null-ra
    expect(zoomYRange(fullY, next, frac, 0.4)).toBeNull();
  });

  it("szorítás új, kisebb adattartományra és visszaállítás teljes nézetre", () => {
    // Új, kisebb időtartományba beszorul a mentett nagyítás
    expect(clampRangeToBounds([0, 100], [50, 150], false)).toEqual([50, 100]);
    // Ha az új tartomány teljesen lefedi a mentettet, teljes nézet (null)
    expect(clampRangeToBounds([60, 90], [50, 150], false)).toBeNull();
    // Ha az új tartomány nem fedi át a mentettet, visszaáll (null)
    expect(clampRangeToBounds([200, 300], [50, 100], false)).toBeNull();

    const resolved = resolveChartZoom([0, 100], [-12, 12], { x: [20, 80], y: [-6, 6] }, "linTime");
    expect(resolved).toEqual({ x: [20, 80], y: [-6, 6], isZoomed: true });

    const reset = resetChartZoom();
    expect(reset).toEqual({ x: null, y: null });
    expect(resolveChartZoom([0, 100], [-12, 12], reset, "linTime")).toEqual({ x: null, y: null, isZoomed: false });
  });

  it("freqTicksForView: mély nagyításnál 1-2-5 frekvenciaosztást ad, alapnézetben a szabványos sort", () => {
    const deep = freqTicksForView(1100, 1800, true);
    expect(deep.length).toBeGreaterThanOrEqual(3);
    expect(deep.every((t) => t.value >= 1100 && t.value <= 1800)).toBe(true);
    expect(deep.some((t) => t.label.endsWith("k"))).toBe(true);

    const base = freqTicksForView(20, 20000, false);
    expect(base.map((t) => t.label)).toEqual(["20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k"]);
  });
});
