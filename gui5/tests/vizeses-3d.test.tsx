/**
 * A mért vízesés forgatható 3D képe: a felület ismert bemenetre, a kamera és az illesztés, a kijelölés, a feliratok, a rajzoló
 * erőforrásai (hamis three.js-szel: jsdomban nincs WebGL), a kezelés, és az álló kép WebGL nélkül.
 * A `csd_left.json` és a `resonances_left.json` a valódi motor válasza.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisCsdResult, AnalysisResonancesResult, ClientMessage } from "@/ws/protocol";

(globalThis as unknown as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sent: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sent.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));
const downloads: Array<[string, string]> = [];
vi.mock("@/dsp/presets", async (orig) => ({ ...(await orig<object>()), triggerTextDownload: (name: string, text: string) => void downloads.push([name, text]) }));

import { useChartPrefs } from "@/components/chart/chartPrefs";
import {
  anchorsOf,
  BOX_D,
  BOX_H_MAX,
  BOX_H_MIN,
  BOX_W,
  buildModel,
  CAMERA_HOME,
  CAMERA_LIMITS,
  CAMERA_PRESETS,
  clampCamera,
  fitHeight,
  flankColumns,
  flankX,
  framePoints,
  freqU,
  heightAt,
  layoutLabels,
  levelAlphas,
  lineLevel,
  pick,
  placeCamera,
  project,
  ridgeEnd,
  ridgesOf,
  timeU,
  viewportOf,
  zoomAt,
  type WaterfallWindow,
} from "@/dsp/waterfall3d";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { HEAT_EDGE, heatColors } from "@/theme/heatRamp";
import { readMeasurePrefs, useMeasureStore } from "@/views/measure/measureStore";
import { cssToHex, lookOf, sliceOutlines } from "@/views/measure/waterfallPaint";
import { bodyArrays, clipAtFloor, curtainArrays, edgeStrips, stripArrays } from "@/views/measure/waterfallScene";
import { Waterfall3D } from "@/views/measure/Waterfall3D";
import { click, loadI18nAndRo, q, resetMeasure } from "./measureHarness";

const fx = <T,>(n: string): T => JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis", n), "utf8")) as T;
const REAL = fx<AnalysisCsdResult>("csd_left.json");
const RES = fx<AnalysisResonancesResult>("resonances_left.json");
const POINT = REAL.point_id;
const WIN: WaterfallWindow = { x: [20, 20000], y: [-45, 0], t: [0, 300] };

/** Ismert felület: két zengés (50 Hz lassan, 1 kHz gyorsan hal el), alattuk −100 dB. A hosszú ablak miatt itt nincs lépcső. */
const RATE = { 50: 100, 1000: 300 } as const; // dB / s
const known = (): AnalysisCsdResult => {
  // a rács két pontja pontosan 50 Hz és 1 kHz
  const step = 20 ** (1 / 104);
  const f = Array.from({ length: 240 }, (_, k) => 50 * step ** (k - 32));
  const t_ms = Array.from({ length: 121 }, (_, i) => 2.5 * i);
  const bump = (hz: number, f0: number) => Math.min(100, 400 * Math.abs(Math.log10(hz / f0)));
  return { ...REAL, window_ms: 30000, t_ms, f, db: t_ms.map((ms) => f.map((hz) => Math.max(-100, ...Object.entries(RATE).map(([f0, r]) => (-r * ms) / 1000 - bump(hz, Number(f0)))))) };
};
const KNOWN = known();
const M = buildModel(KNOWN, WIN);

describe("Felület", () => {
  it("a gerinc addig ér, ameddig a hang a küszöb fölött van: 50 Hz végig, 1 kHz 150 ms-ig, a kettő között semmi", () => {
    expect(M.t[ridgeEnd(M, 50)]).toBe(300); // −30 dB a végén
    expect(M.t[ridgeEnd(M, 1000)]).toBeGreaterThan(142); // −45 dB-t 150 ms-nál éri el
    expect(M.t[ridgeEnd(M, 1000)]).toBeLessThanOrEqual(150);
    expect(ridgeEnd(M, 250)).toBe(-1);
    expect(heightAt(M, freqU(M, 50), 0)).toBeCloseTo(1, 1);
    expect(heightAt(M, freqU(M, 50), 0.5)).toBeCloseTo((-15 + 45) / 45, 1);
    expect(heightAt(M, freqU(M, 250), 0.5)).toBeLessThan(0);
  });

  it("a küszöb alatti rész kimarad a geometriából; a metszés pontos, nem a következő rácspontra kerekített", () => {
    const b = bodyArrays(M);
    const grid = M.ns * M.nc;
    // minden kirajzolt csúcs a padlón vagy fölötte van; a metszésnél új csúcsok állnak, pontosan a padlón
    const used = [...new Set(b.index)];
    expect(used.every((v) => b.pos[v * 3 + 1]! >= 0)).toBe(true);
    const added = used.filter((v) => v >= grid + 2 * M.nc + 4 * M.ns);
    expect(added.length).toBeGreaterThan(200);
    expect(added.every((v) => b.pos[v * 3 + 1] === 0)).toBe(true);
    // a legelső szeleten az 1 kHz-es hang jobb széle: −45 dB-nél, 1 kHz-től log10-ben 45/400 = 0,1125-re
    const edge0 = Math.max(...added.filter((v) => b.pos[v * 3 + 2]! < 1e-6).map((v) => b.pos[v * 3]!));
    expect(Math.abs(edge0 - BOX_W * freqU(M, 1000 * 10 ** 0.1125))).toBeLessThan(0.01);
    const xs = b.index.filter((v) => v < grid).map((v) => (BOX_W * (v % M.nc)) / (M.nc - 1));
    const u = (hz: number) => BOX_W * freqU(M, hz);
    expect(xs.some((x) => Math.abs(x - u(50)) < 0.1)).toBe(true);
    expect(xs.some((x) => x > u(120) && x < u(500))).toBe(false);
    // elölről hátrafelé: a falak után az utolsó (legkésőbbi) szelet háromszögei jönnek először
    const firstSurface = b.index.find((v) => v < grid)!;
    expect(Math.floor(firstSurface / M.nc)).toBeGreaterThanOrEqual(M.ns - 2);
    expect(b.index[0]!).toBeGreaterThanOrEqual(grid);
    // a szelet körvonala a padlón a −45 dB-es ponton ér véget: 1 kHz-től log10-ben 45/400 = 0,1125
    const vp = viewportOf(1200, 500, 10);
    const placed = placeCamera(CAMERA_HOME, framePoints(M, 4), vp);
    const right = sliceOutlines(M, placed, 4, 0).at(-1)!;
    const edge = project(placed, [u(1000 * 10 ** 0.1125), 0, 0]);
    expect(Math.abs(right.at(-1)![0] - edge[0])).toBeLessThan(1.5);
    expect(Math.abs(right.at(-1)![1] - edge[1])).toBeLessThan(0.5);
  });

  it("az élek közt nincs végig a küszöb alatti szakasz; a ritkítás szintje elölről számol", () => {
    const strips = edgeStrips(M);
    for (const s of strips) {
      expect(s.points.some((p) => p[1] > 0)).toBe(true);
      expect(s.points.every((p) => p[1] >= 0)).toBe(true);
    }
    // a szelet éle a padlón kezdődik és ott ér véget (kivéve a kép szélén)
    const inner = strips.find((x) => x.points[0]![0] > 0.01 && x.points.at(-1)![0] < BOX_W - 0.01)!;
    expect([inner.points[0]![1], inner.points.at(-1)![1]]).toEqual([0, 0]);
    expect([0, 1, 2, 3, 4, 8].map((j) => lineLevel(120 - j, 121))).toEqual([0, 3, 2, 3, 1, 0]);
    expect(levelAlphas(10, 2.4)).toEqual([1, 1, 1, 1]);
    expect(levelAlphas(0.1, 2.4)).toEqual([1, 0, 0, 0]);
    const mid = levelAlphas(1.2, 2.4);
    expect(mid[1]).toBe(1);
    expect(mid[2]).toBeGreaterThan(0); // átúszik, nem ugrik
    expect(mid[2]).toBeLessThan(1);
  });

  it("a motor lépcsői: egy FFT-rekeszhez egy támpont tartozik, a rekesz frekvenciáján; a felület nem lő túl a mért értékeken", () => {
    const a = anchorsOf(REAL.f, REAL.sr, REAL.window_ms);
    expect(a.length).toBeLessThan(REAL.f.length);
    // ahol a motor ugyanazt az értéket adta két szomszédos ponton, ott csak az egyik maradt támpontnak
    const kept = new Set(a.map((x) => x.i));
    for (let i = 1; i < 12; i++) if (REAL.db[0]![i] === REAL.db[0]![i - 1]) expect(kept.has(i) && kept.has(i - 1), `${i}`).toBe(false);
    a.forEach((x, i) => i > 0 && expect(x.f).toBeGreaterThan(a[i - 1]!.f));
    a.forEach((x) => expect(Math.abs(Math.log2(x.f / REAL.f[x.i]!))).toBeLessThan(0.06));
    const m = buildModel(REAL, WIN);
    for (let s = 0; s < m.ns; s++) {
      const row = REAL.db[m.source[s]!]!.map((v) => Math.min(0, v ?? -150));
      const max = Math.max(...row);
      expect(m.top[s]! * 45 - 45).toBeLessThanOrEqual(max + 1e-3);
    }
  });

  it("a tartomány vág: a szeletek az időből, az oszlopok a frekvenciából; adat nélküli rész nem rajzolódik ki", () => {
    const m = buildModel(KNOWN, { x: [30, 300], y: [-20, 0], t: [50, 200] });
    expect([m.t[0], m.t[m.ns - 1]]).toEqual([50, 200]);
    expect(heightAt(m, freqU(m, 50), 0)).toBeCloseTo((-5 + 20) / 20, 1);
    const wide = buildModel({ ...KNOWN, f: KNOWN.f.slice(80), db: KNOWN.db.map((r) => r.slice(80).map(() => -1)) }, WIN);
    expect(heightAt(wide, freqU(wide, 50), 0)).toBeLessThan(0);
    expect(heightAt(wide, freqU(wide, 1000), 0)).toBeGreaterThan(0.9);
    expect(buildModel(KNOWN, { ...WIN, t: [500, 900] }).ns).toBe(0);
  });

  it("a kért gerincek: a leghosszabb megbízható zengések elöl, legfeljebb három, és a biztos állandó zajok", () => {
    const item = (hz: number, t60: number, reliable = true, level_db = 3) => ({ ...RES.items[0]!, hz, t60_s: t60, reliable, level_db, flags: [] });
    const r = { ...RES, items: [item(30, 0.4), item(60, 0.9), item(120, 0.5), item(180, 0.3), item(70, 2, false, 9)] } as AnalysisResonancesResult;
    expect(ridgesOf(r, WIN.x).filter((x) => !x.noise).map((x) => [x.hz, x.t60])).toEqual([[60, 0.9], [120, 0.5], [30, 0.4]]);
    expect(ridgesOf({ ...r, items: [item(70, 2, false, 9), item(90, 2, false, 2)] } as AnalysisResonancesResult, WIN.x).filter((x) => !x.noise)).toEqual([{ hz: 70, noise: false, t60: null }]);
    expect(ridgesOf(r, [100, 200]).every((x) => x.hz >= 100 && x.hz <= 200)).toBe(true);
    expect(ridgesOf(null, WIN.x)).toEqual([]);
  });
});

describe("Kamera", () => {
  const sizes = [[680, 440], [1380, 500], [420, 700]] as const;

  it("minden nézőpontból, minden méretben a margókon belül marad az egész kép", () => {
    for (const [w, h] of sizes)
      for (const az of [-60, -20, 0, 10, 45, 60])
        for (const el of [5, 22, 50, 75]) {
          const vp = viewportOf(w, h, az);
          const boxH = fitHeight(w, h, M);
          const pts = framePoints(M, boxH);
          const placed = placeCamera({ ...CAMERA_HOME, az, el }, pts, vp);
          let touch = Infinity;
          for (const p of pts) {
            const [x, y, z] = project(placed, p);
            expect(z, `${w} ${az} ${el}`).toBeGreaterThan(0);
            for (const gap of [x - vp.m.l, w - vp.m.r - x, y - vp.m.t, h - vp.m.b - y]) {
              expect(gap, `${w}×${h} ${az}/${el}`).toBeGreaterThan(-0.01);
              touch = Math.min(touch, gap);
            }
          }
          expect(touch).toBeLessThan(0.01); // és ki is tölti a helyet
        }
  });

  it("forgatás közben nem ugrik a kép: a feliratok oldalváltása körül a margó folyamatosan változik", () => {
    const boxH = fitHeight(900, 480, M);
    const pts = framePoints(M, boxH);
    let prev: number[] | null = null;
    for (let az = -12; az <= 4; az += 0.25) {
      const now = project(placeCamera({ ...CAMERA_HOME, az }, pts, viewportOf(900, 480, az)), [BOX_W / 2, boxH / 2, BOX_D / 2]);
      if (prev) expect(Math.hypot(now[0]! - prev[0]!, now[1]! - prev[1]!), `${az}`).toBeLessThan(6);
      prev = now;
    }
    expect([viewportOf(900, 480, 10).m, viewportOf(900, 480, -30).m].map((m) => [m.l, m.r])).toEqual([[26, 62], [62, 26]]);
  });

  it("a felület magassága a kép arányához igazodik, a határok közt", () => {
    const tall = fitHeight(680, 500, M);
    const wide = fitHeight(1380, 500, M);
    expect(tall).toBeGreaterThan(wide);
    for (const v of [tall, wide]) {
      expect(v).toBeGreaterThanOrEqual(BOX_H_MIN);
      expect(v).toBeLessThanOrEqual(BOX_H_MAX);
    }
  });

  it("határok: ±60° és 5–75°; hibás vagy hiányzó érték helyett az alap", () => {
    expect(clampCamera({ az: 200, el: -40, zoom: 99, px: 50, py: NaN })).toEqual({ az: 60, el: 5, zoom: CAMERA_LIMITS.zoom[1], px: CAMERA_LIMITS.pan, py: 0 });
    expect(clampCamera(null)).toEqual(CAMERA_HOME);
    for (const p of Object.values(CAMERA_PRESETS)) expect(clampCamera({ ...CAMERA_HOME, ...p })).toMatchObject(p);
  });

  it("a közelítés a mutató alatti pontot a helyén tartja", () => {
    const vp = viewportOf(900, 480, 10);
    const pts = framePoints(M, 4);
    const a = placeCamera(CAMERA_HOME, pts, vp);
    const [dx, dy] = [210, -90];
    const cam = zoomAt(CAMERA_HOME, a, 1.5, dx, dy);
    const b = placeCamera(cam, pts, vp);
    const under = (c: typeof a) => {
      const sx = (dx / c.scale) * c.dist;
      const sy = (-dy / c.scale) * c.dist;
      return [0, 1, 2].map((i) => c.target[i]! + c.right[i]! * sx + c.up[i]! * sy);
    };
    under(a).forEach((v, i) => expect(under(b)[i]!).toBeCloseTo(v, 6));
    expect(zoomAt(CAMERA_HOME, a, 1000, 0, 0).zoom).toBe(CAMERA_LIMITS.zoom[1]);
  });

  it("kijelölés: egy gerinc vetülete ugyanarra a gerincre talál vissza; mellette, a padlón nincs találat", () => {
    const vp = viewportOf(900, 480, 10);
    const boxH = 4;
    const c = placeCamera(CAMERA_HOME, framePoints(M, boxH), vp);
    const [u, v] = [freqU(M, 50), 0.6];
    const [x, y] = project(c, [BOX_W * u, boxH * heightAt(M, u, v), BOX_D * v]);
    const hit = pick(M, c, boxH, x, y + 1)!;
    expect(Math.abs(hit.u - u)).toBeLessThan(0.02);
    expect(Math.abs(hit.v - v)).toBeLessThan(0.08);
    const floor = project(c, [BOX_W * freqU(M, 5000), 0, BOX_D * 0.9]);
    expect(pick(M, c, boxH, floor[0], floor[1])).toBeNull();
    expect(pick(M, c, boxH, 2, 2)).toBeNull();
  });
});

describe("Feliratok", () => {
  const measure = (s: string) => s.length * 6.2;
  it("egyik nézőpontból sem csúsznak egymásra, és nem lógnak ki; a tengelyek vége mindig megvan alapnézetben", () => {
    const bands = [{ lo: 20, hi: 63, text: "mély basszus" }, { lo: 63, hi: 250, text: "basszus" }, { lo: 250, hi: 500, text: "alsó közép" }, { lo: 6300, hi: 20000, text: "magas" }];
    const ridges = [{ hz: 48, noise: false, t60: 0.9, text: "48 Hz · 0,9 s" }, { hz: 50, noise: true, t60: null, text: "50 Hz · zaj" }, { hz: 53, noise: false, t60: 0.5, text: "53 Hz · 0,5 s" }];
    for (const [w, h] of [[680, 440], [1380, 500], [460, 420]] as const)
      for (let az = -60; az <= 60; az += 12)
        for (const el of [5, 16, 22, 48, 75]) {
          const boxH = fitHeight(w, h, M);
          const placed = placeCamera({ ...CAMERA_HOME, az, el }, framePoints(M, boxH), viewportOf(w, h, az));
          const labels = layoutLabels({ model: M, placed, boxH, ridges, bands, cursor: null, measure });
          const boxes = labels.map((l) => ({ l, x: l.align === "left" ? l.x : l.align === "right" ? l.x - measure(l.text) : l.x - measure(l.text) / 2, w: measure(l.text) }));
          boxes.forEach((a, i) => {
            expect(a.x, `${w} ${az}/${el} ${a.l.text}`).toBeGreaterThanOrEqual(0);
            expect(a.x + a.w).toBeLessThanOrEqual(w);
            for (const b of boxes.slice(i + 1)) {
              const hit = a.x < b.x + b.w && b.x < a.x + a.w && Math.abs(a.l.y - b.l.y) < 11;
              expect(hit, `${w}×${h} ${az}/${el}: ${a.l.text} | ${b.l.text}`).toBe(false);
            }
          });
        }
    const placed = placeCamera(CAMERA_HOME, framePoints(M, 4.4), viewportOf(680, 440, 10));
    const texts = layoutLabels({ model: M, placed, boxH: 4.4, ridges, bands, cursor: null, measure }).map((l) => l.text);
    expect(texts).not.toContain("alsó közép"); // nem fér ki a saját sávja fölé
    for (const t of ["basszus", "magas", "20 Hz", "20 kHz", "0 dB", "300 ms", "48 Hz · 0,9 s", "50 Hz · zaj", "53 Hz · 0,5 s"]) expect(texts, t).toContain(t);
  });

  it("ha a felület a tartomány szélén is magas (mély tartomány), a szint és az idő felirata kitér az oldalfala elől", () => {
    // mindenhol erős, lassan elhaló hang: a jobb szélen a felület végig magas fal
    // (a tartomány a mért frekvenciákon belül ér véget, mint a motor válaszában: a szélső oszlopnak is van adata)
    const inner: WaterfallWindow = { ...WIN, x: [25, 16000] };
    const tall = buildModel({ ...KNOWN, db: KNOWN.t_ms.map((ms) => KNOWN.f.map(() => -6 - (40 * ms) / 1000)) }, inner);
    const lowEdge = buildModel(KNOWN, inner);
    expect(flankColumns(lowEdge, placeCamera(CAMERA_HOME, framePoints(lowEdge, 4), viewportOf(1004, 450, CAMERA_HOME.az)), 4, true)).toHaveLength(0);
    for (const [w, h] of [[1004, 450], [1380, 500], [760, 440]] as const) {
      const boxH = fitHeight(w, h, tall);
      const placed = placeCamera(CAMERA_HOME, framePoints(tall, boxH), viewportOf(w, h, CAMERA_HOME.az));
      const side = layoutLabels({ model: tall, placed, boxH, ridges: [], cursor: null, measure }).filter((l) => l.align === "left");
      const texts = side.map((l) => l.text);
      for (const t of ["0 dB", "−10", "−20", "−30", "0 ms", "300 ms"]) expect(texts, `${w}: ${t}`).toContain(t);
      const flank = flankColumns(tall, placed, boxH, true);
      expect(flank).toHaveLength(tall.ns);
      for (const l of side) {
        // a felirat dobozába (kis ráhagyással) egyetlen oldalfal-oszlop sem ér bele
        const inBox = (x: number) => x > l.x - 3 && x < l.x + measure(l.text) + 3;
        const hit = flank.filter((c) => l.y > c.top - 4 && l.y < c.bottom + 4 && (inBox(flankX(c, l.y - 4)) || inBox(flankX(c, l.y + 4))));
        expect(hit.length, `${w}×${h}: ${l.text} (${Math.round(l.x)}, ${Math.round(l.y)})`).toBe(0);
      }
      // ugyanez a kép alacsony széllel: a szintek ott a hátsó fal élénél állnak, itt kijjebb, de egy oszlopban
      const low = layoutLabels({ model: lowEdge, placed, boxH, ridges: [], cursor: null, measure });
      const x = (ls: typeof side, t: string) => ls.find((l) => l.text === t)!.x;
      const shift = x(side, "−20") - x(low, "−20");
      expect(shift).toBeGreaterThan(4);
      expect(x(side, "−10") - x(low, "−10")).toBeCloseTo(shift, 6);
    }
  });

  it("kurzornál a gerincek felirata helyett a kurzor szövege áll", () => {
    const placed = placeCamera(CAMERA_HOME, framePoints(M, 4), viewportOf(900, 480, 10));
    const l = layoutLabels({ model: M, placed, boxH: 4, ridges: [{ hz: 50, noise: true, t60: null, text: "50 Hz · zaj" }], cursor: { u: 0.98, v: 0.2, h: 0.5, text: "17 kHz · 60 ms · −20 dB" }, measure });
    expect(l.filter((x) => x.strong).map((x) => [x.text, x.align])).toEqual([["17 kHz · 60 ms · −20 dB", "right"]]);
  });
});

describe("Színek", () => {
  const colors = (bg: string, ink: string) => ({ bg, grid: bg, text: ink, strong: ink, mark: ink, series: [], tokens: {}, ui: { "--accent": "#9a4408" } });
  it("idő szerint a legkorábbi szelet van a háttérhez a legközelebb, mindkét témán és mindkét skálán; az él soha nem fekete", () => {
    const lum = (h: string) => [1, 3, 5].reduce((a, i, k) => a + parseInt(h.slice(i, i + 2), 16) * [0.2126, 0.7152, 0.0722][k]!, 0);
    for (const [bg, ink] of [["#fdfcf9", "#1e1915"], ["#1d1916", "#f4efe9"]] as const)
      for (const scale of ["tea", "multi"] as const) {
        const l = lookOf(colors(bg, ink), bg, "curtains", "time", scale);
        expect(Math.abs(lum(l.timeLut[0]!) - lum(bg))).toBeLessThan(Math.abs(lum(l.timeLut[255]!) - lum(bg)));
        expect(l.lut).toEqual(heatColors(scale, { bg }, 256));
        expect(lum(l.edgeDark)).toBeGreaterThan(25);
        expect([l.edgeDark, l.edgeLight]).toEqual([HEAT_EDGE[scale].dark, HEAT_EDGE[scale].light]);
      }
  });
  it("CSS-szín átváltása: a kártya háttere áttetszően is", () => {
    expect([cssToHex("rgb(29, 25, 22)", "#ffffff"), cssToHex("rgba(255, 255, 255, 0.5)", "#000000"), cssToHex("rgb(0 0 0 / 50%)", "#ffffff"), cssToHex("#ABCDEF", "#000000")]).toEqual(["#1d1916", "#808080", "#808080", "#abcdef"]);
  });
});

// ---------------------------------------------------------------- az összetevő

/** Hamis three.js: csak azt jegyzi, mi készült, mi szabadult fel, és hányszor volt rajzolás. */
function fakeThree() {
  const log = { geometries: 0, geometriesFreed: 0, materials: 0, materialsFreed: 0, textures: 0, texturesFreed: 0, renders: 0, freed: 0, lost: 0, sizes: [] as number[][], cameras: [] as number[][] };
  class Vec {
    v: number[];
    constructor(...v: number[]) { this.v = v; }
    set(...v: number[]) { this.v = v; return this; }
    clone() { return new Vec(...this.v); }
    copy(o: Vec) { this.v = [...o.v]; return this; }
    multiplyScalar(k: number) { this.v = this.v.map((x) => x * k); return this; }
  }
  const T = {
    DoubleSide: 2, RGBAFormat: 1, LinearFilter: 1,
    Scene: class { children: unknown[] = []; add(o: unknown) { this.children.push(o); } remove(o: unknown) { this.children = this.children.filter((c) => c !== o); } },
    PerspectiveCamera: class { position = new Vec(); up = new Vec(); updateProjectionMatrix() {} updateMatrixWorld() {} lookAt() {} },
    Color: Vec, Vector2: Vec, Vector4: Vec,
    DataTexture: class { image: { data: Uint8Array }; constructor(data: Uint8Array) { this.image = { data }; log.textures++; } dispose() { log.texturesFreed++; } },
    BufferAttribute: class { constructor(public array: unknown, public size: number) {} },
    BufferGeometry: class { attrs: Record<string, unknown> = {}; constructor() { log.geometries++; } setAttribute(n: string, a: unknown) { this.attrs[n] = a; } setIndex() {} dispose() { log.geometriesFreed++; } },
    ShaderMaterial: class { constructor(p: object) { Object.assign(this, p); log.materials++; } dispose() { log.materialsFreed++; } },
    Mesh: class { visible = true; constructor(public geometry: unknown, public material: unknown) {} },
    WebGLRenderer: class {
      domElement: HTMLCanvasElement;
      constructor(p: { canvas: HTMLCanvasElement }) { this.domElement = p.canvas; }
      setPixelRatio() {}
      setSize(w: number, h: number) { log.sizes.push([w, h]); }
      setClearColor() {}
      render(_s: unknown, c: { position: Vec }) { log.renders++; log.cameras.push([...c.position.v]); }
      dispose() { log.freed++; }
      forceContextLoss() { log.lost++; }
    },
  };
  return { T, log };
}

type Req = Extract<ClientMessage, { type: "analysis_request"; point_id: number }>;
const reqs = () => sent.filter((m) => m.type === "analysis_request") as Req[];
const deliver = (msg: object) => act(() => useToolsStore.getState().ingestServerMessage({ ...msg, req: reqs()[reqs().length - 1]!.req } as never));
const frames = (ms = 60) => act(() => new Promise<void>((r) => setTimeout(r, ms)));
let container: HTMLDivElement;
let root: Root;
let ops: string[] = [];

beforeAll(() => {
  loadI18nAndRo();
  const rec: Record<string, unknown> = {
    measureText: (s: string) => ({ width: s.length * 6 }),
    createLinearGradient: () => ({ addColorStop: () => {} }),
    getTransform: () => ({ a: 2 }),
    fillText: (s: string) => void ops.push(`text ${s}`),
    drawImage: () => void ops.push("drawImage"),
    fill: () => void ops.push("fill"),
  };
  const store: Record<string | symbol, unknown> = {};
  const ctx = new Proxy(store, { get: (t, p) => (p in rec ? rec[p as string] : p in t ? t[p] : () => undefined), set: (t, p, v) => ((t[p] = v), true) });
  HTMLCanvasElement.prototype.getContext = (() => ctx) as unknown as HTMLCanvasElement["getContext"];
  Element.prototype.getBoundingClientRect = () => ({ left: 0, top: 0, right: 900, bottom: 420, width: 900, height: 420, x: 0, y: 0, toJSON: () => ({}) }) as DOMRect;
  Element.prototype.setPointerCapture = () => {};
});
beforeEach(() => {
  sent.length = 0;
  ops = [];
  localStorage.clear();
  delete window.THREE;
  useChartPrefs.setState({ zoom: {}, table: {} });
  resetMeasure("response");
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_resonances"], wfLevel: 3 });
  useToolsStore.setState((prev) => ({
    room: { ...prev.room, result: { channel: "left", point_count: 1 } as never, pointCount: 1, points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }], analysis: {}, measureError: null, sweepRunning: false, pointsSyncing: false },
  }));
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

const wrap = () => q("room-csd-canvas-wrap")!;
const pointer = (type: string, x: number, y: number, more: Record<string, unknown> = {}) =>
  act(() => {
    const { pointerId = 1, pointerType = "mouse", ...init } = more;
    const e = new MouseEvent(type, { clientX: x, clientY: y, bubbles: true, cancelable: true, ...init });
    Object.defineProperties(e, { pointerId: { value: pointerId }, pointerType: { value: pointerType } });
    wrap().dispatchEvent(e);
  });
const press = (key: string, shiftKey = false) => act(() => void wrap().dispatchEvent(new KeyboardEvent("keydown", { key, shiftKey, bubbles: true, cancelable: true })));
const camera = () => {
  act(() => root.render(<></>)); // kilépéskor a függő mentés is érvényes
  return readMeasurePrefs().csdCamera;
};
const show = async (three: ReturnType<typeof fakeThree> | null, result: AnalysisCsdResult = KNOWN) => {
  if (three) window.THREE = three.T as never;
  act(() => root.render(<Waterfall3D />));
  deliver(result);
  deliver(RES);
  await frames();
};

describe("Önálló nézet, 3D", () => {
  it("maga kéri a képet, utána a feliratokhoz a listát; csak változáskor rajzol", async () => {
    const f = fakeThree();
    await show(f);
    expect(reqs().map((r) => r.kind)).toEqual(["csd", "resonances"]);
    expect(wrap().dataset.mode).toBe("3d");
    const n = f.log.renders;
    expect(n).toBeGreaterThan(0);
    await frames(120);
    expect(f.log.renders).toBe(n);
    press("ArrowLeft");
    await frames();
    expect(f.log.renders).toBe(n + 1);
    expect(f.log.cameras[n]).not.toEqual(f.log.cameras[n - 1]);
  });

  it("kilépéskor minden geometria, anyag, textúra és a WebGL-kapcsolat felszabadul; változatváltáskor sem marad ott régi", async () => {
    const f = fakeThree();
    await show(f);
    for (const s of ["lines", "surface", "curtains"]) click(q(`csd-style-${s}`));
    pointer("pointermove", 200, 200);
    await frames();
    act(() => root.render(<></>));
    expect(f.log.geometries).toBeGreaterThan(5);
    expect([f.log.geometriesFreed, f.log.materialsFreed, f.log.texturesFreed]).toEqual([f.log.geometries, f.log.materials, f.log.textures]);
    expect([f.log.freed, f.log.lost]).toEqual([1, 1]);
  });

  it("húzás forgat, a határokon megáll; Shift + húzás eltol; a nézőpont megmarad", async () => {
    await show(fakeThree());
    pointer("pointerdown", 400, 200);
    pointer("pointermove", 300, 180);
    pointer("pointerup", 300, 180);
    pointer("pointerdown", 400, 200, { shiftKey: true });
    pointer("pointermove", 460, 200, { shiftKey: true });
    pointer("pointerup", 460, 200, { shiftKey: true });
    const c = camera();
    expect(c.az).toBeCloseTo(10 + 100 * 0.35, 3);
    expect(c.el).toBeCloseTo(22 - 20 * 0.3, 3);
    expect(c.px).toBeLessThan(0);
    // újranyitva onnan folytatja; nagy húzás a határig megy
    await show(null);
    pointer("pointerdown", 400, 200);
    pointer("pointermove", -3000, 3000);
    pointer("pointerup", -3000, 3000);
    expect(camera()).toMatchObject({ az: 60, el: 75 });
  });

  it("görgő: egy fok kb. 6%, három sem ugrik nagyot; két ujj széthúzása közelít; dupla kattintás és Home visszaáll", async () => {
    await show(fakeThree());
    const wheel = (deltaY: number, ctrlKey = false) => {
      const e = new WheelEvent("wheel", { deltaY, ctrlKey, bubbles: true, cancelable: true });
      act(() => void wrap().dispatchEvent(e));
      return e.defaultPrevented;
    };
    expect([wheel(-100), wheel(-100), wheel(-100)]).toEqual([true, true, true]);
    await frames(350);
    const z3 = useMeasureStore.getState().csdCamera.zoom;
    expect(z3).toBeGreaterThan(1.12);
    expect(z3).toBeLessThan(1.25);
    const touch = { pointerType: "touch" };
    pointer("pointerdown", 400, 200, { ...touch, pointerId: 5 });
    pointer("pointerdown", 500, 200, { ...touch, pointerId: 6 });
    pointer("pointermove", 550, 200, { ...touch, pointerId: 6 });
    pointer("pointerup", 550, 200, { ...touch, pointerId: 6 });
    pointer("pointerup", 400, 200, { ...touch, pointerId: 5 });
    await frames(350);
    const c = useMeasureStore.getState().csdCamera;
    expect(c.zoom / z3).toBeCloseTo(1.5, 2);
    expect(c.az).toBeCloseTo(10, 6); // két ujj nem forgat
    expect((q("csd-view-home") as HTMLButtonElement).disabled).toBe(false);
    act(() => void wrap().dispatchEvent(new MouseEvent("dblclick", { bubbles: true, cancelable: true })));
    await frames(700);
    expect((q("csd-view-home") as HTMLButtonElement).disabled).toBe(true);
  });

  it("görgethető oldalon (wheelZoom „ctrl”) a sima görgő az oldalé", async () => {
    window.THREE = fakeThree().T as never;
    act(() => root.render(<Waterfall3D wheelZoom="ctrl" />));
    deliver(KNOWN);
    await frames();
    const plain = new WheelEvent("wheel", { deltaY: 100, bubbles: true, cancelable: true });
    act(() => void wrap().dispatchEvent(plain));
    expect(plain.defaultPrevented).toBe(false);
  });

  it("gyorsgombok: Szemből, Oldalról, Felülről; a benyomott gomb a tényleges nézet", async () => {
    await show(fakeThree());
    expect(q("csd-view-front")?.getAttribute("aria-pressed")).toBe("true");
    for (const [id, text] of [["side", "Oldalról"], ["top", "Felülről"]] as const) {
      expect(q(`csd-view-${id}`)?.textContent).toBe(text);
      click(q(`csd-view-${id}`));
      await frames(700);
      expect(q(`csd-view-${id}`)?.getAttribute("aria-pressed")).toBe("true");
      expect(useMeasureStore.getState().csdCamera).toMatchObject(CAMERA_PRESETS[id]);
    }
    press("ArrowUp");
    expect(q("csd-view-top")?.getAttribute("aria-pressed")).toBe("true"); // 75° fölé nem megy
    press("ArrowDown");
    expect(q("csd-view-top")?.getAttribute("aria-pressed")).toBe("false");
  });

  it("kurzor: a motor mért értékét mondja, nem a kirajzolt felületét; kattintás rögzít, Esc elenged, Shift + nyíl léptet", async () => {
    await show(fakeThree());
    const boxH = fitHeight(900, 420, M);
    const placed = placeCamera(CAMERA_HOME, framePoints(M, boxH), viewportOf(900, 420, 10));
    const u = freqU(M, 50);
    const [x, y] = project(placed, [BOX_W * u, boxH * heightAt(M, u, 0.7), BOX_D * 0.7]);
    pointer("pointermove", x, y + 1);
    const [ti, fi] = wrap().dataset.cell!.split(",").map(Number) as [number, number];
    expect(Math.abs(Math.log2(KNOWN.f[fi]! / 50))).toBeLessThan(0.15);
    const said = (t: number, f: number) => `${KNOWN.db[t]![f]!.toFixed(1).replace(".", ",").replace("-", "−")} dB`;
    expect(q("room-csd-canvas-cursor")!.textContent).toContain(said(ti, fi));
    pointer("pointerdown", x, y + 1);
    pointer("pointerup", x, y + 1);
    expect(wrap().dataset.locked).toBe("true");
    pointer("pointermove", 850, 100);
    expect(wrap().dataset.cell).toBe(`${ti},${fi}`);
    press("ArrowDown", true);
    expect(wrap().dataset.cell).toBe(`${ti + 1},${fi}`);
    expect(q("room-csd-canvas-cursor")!.textContent).toContain(said(ti + 1, fi));
    press("Escape");
    expect(wrap().dataset.cell).toBeUndefined();
    expect(wrap().dataset.locked).toBe("false");
  });

  it("rajzmód, színezés és skála: három, két és két választás; megmarad, ismeretlen tárolt érték helyett az alap", async () => {
    await show(fakeThree());
    expect(["curtains", "surface", "lines"].map((s) => q(`csd-style-${s}`)?.textContent)).toEqual(["Függönyök", "Lágy felület", "Csak élek"]);
    expect(q("csd-style-curtains")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("csd-color-time")?.getAttribute("aria-pressed")).toBe("true");
    click(q("csd-style-lines"));
    click(q("csd-color-level"));
    click(q("heat-scale-multi"));
    expect(readMeasurePrefs()).toMatchObject({ csdStyle: "lines", csdColor: "level", heatScale: "multi" });
    localStorage.setItem("aqulify_measure_view", JSON.stringify({ csdStyle: "x", csdColor: 1, csdCamera: { az: "a", el: 500 } }));
    expect(readMeasurePrefs()).toMatchObject({ csdStyle: "curtains", csdColor: "time", csdCamera: { ...CAMERA_HOME, el: 75 } });
  });

  it("képmentés: ugyanabból a nézőpontból, feliratokkal, a kért méretben; utána a képernyő mérete visszaáll", async () => {
    const f = fakeThree();
    await show(f);
    click(q("csd-view-side"));
    await frames(700);
    click(q("room-csd-canvas-image"));
    await frames();
    ops = [];
    const before = f.log.sizes.length;
    const cam = f.log.cameras.at(-1)!;
    await act(async () => q("room-csd-canvas-image-save")!.click());
    await frames();
    expect(ops).toContain("drawImage");
    expect(ops).toContain("text 300 ms");
    expect(ops.some((o) => o.startsWith("text Vízesés"))).toBe(true);
    const shot = f.log.cameras.slice(-2)[0]!;
    expect(Math.sign(shot[0]! - BOX_W / 2)).toBe(Math.sign(cam[0]! - BOX_W / 2)); // ugyanarról az oldalról
    expect(f.log.sizes.length).toBeGreaterThan(before + 1);
    expect(f.log.sizes.at(-1)).toEqual([900, 420]);
  });

  it("elejtett videokártya: az álló képre vált, felirattal", async () => {
    const f = fakeThree();
    await show(f);
    ops = [];
    act(() => void q("room-csd-canvas-gl")!.dispatchEvent(new Event("webglcontextlost", { cancelable: true })));
    await frames();
    expect(wrap().dataset.mode).toBe("still");
    expect(q("room-csd-canvas-gl")).toBeNull();
    expect(q("room-csd-canvas-hint")?.textContent).toContain("nincs 3D gyorsítás");
    expect(ops.filter((o) => o === "fill").length).toBeGreaterThan(20);
  });
});

describe("Ami a korábbi vízesés nézetből megmaradt: táblázat, szövegexport, hangnév", () => {
  it("Táblázat: a motor számai soronként egy frekvenciával, oszloponként egy szelettel; a 3D rajzoló addig felszabadul", async () => {
    // kisebb válasz, hogy a táblázat a tesztben gyorsan felépüljön: minden 10. szelet, minden 6. frekvencia
    const tenth = <V,>(xs: readonly V[], n: number) => xs.filter((_, i) => i % n === 0);
    const SMALL: AnalysisCsdResult = { ...KNOWN, t_ms: tenth(KNOWN.t_ms, 10), f: tenth(KNOWN.f, 6), db: tenth(KNOWN.db, 10).map((r) => tenth(r, 6)) };
    const f = fakeThree();
    await show(f, SMALL);
    click(q("room-csd-canvas-table-toggle"));
    expect([f.log.freed, q("room-csd-canvas-gl")]).toEqual([1, null]);
    const rows = [...q("room-csd-canvas-table")!.querySelectorAll("tbody tr")];
    const first = SMALL.f.findIndex((v) => v >= 20 * 0.999);
    expect(rows).toHaveLength(SMALL.f.length - first);
    const cells = [...rows[0]!.children].map((c) => c.textContent);
    expect(cells).toHaveLength(1 + SMALL.t_ms.length);
    expect(cells[1]).toBe(`${SMALL.db[0]![first]!.toFixed(1).replace(".", ",").replace("-", "−")} dB`);
    expect(q("room-csd-canvas-table-toggle")?.getAttribute("aria-pressed")).toBe("true");
    click(q("room-csd-canvas-table-toggle"));
    await frames();
    expect(wrap().dataset.mode).toBe("3d");
    act(() => useChartPrefs.setState({ table: {} }));
  });

  it("Export: szövegfájl a beállított tartománnyal az első sorban, a pont nevével és a szelet idejével az oszlopok fölött", async () => {
    await show(fakeThree());
    downloads.length = 0;
    click(q("room-csd-canvas-export"));
    const [name, text] = downloads[0]!;
    expect(name).toBe("aqulify_room_csd_left.txt");
    const lines = text.trimEnd().split("\n");
    expect(lines[0]).toMatch(/^# Tartomány: 20,0 Hz – 20,0 kHz$/);
    const head = lines[1]!.split("\t");
    expect(head[0]).toBe("# Frekvencia (Hz)");
    expect(head[1]).toBe("1. pont · 0,0 ms – Szint (dB)");
    expect(head).toHaveLength(1 + KNOWN.t_ms.length);
    const first = KNOWN.f.findIndex((v) => v >= 20 * 0.999);
    expect(lines[2]!.split("\t").slice(0, 2)).toEqual([KNOWN.f[first]!.toPrecision(6), KNOWN.db[0]![first]!.toFixed(4)]);
    expect(lines).toHaveLength(2 + KNOWN.f.length - first);
  });

  it("„Kurzor és sávok”: a hangnév a kurzor sorában van, a képen álló feliratban nincs; kikapcsolható", async () => {
    await show(fakeThree());
    expect(q("room-csd-canvas-cursor")!.textContent).toMatch(/Hz · [A-H][♯♭]?\d \([+−]\d+ cent\) · /);
    expect(q("room-csd-canvas-cursor-settings")).toBeNull();
    click(q("room-csd-canvas-cursor-toggle"));
    expect(q("room-csd-canvas-cursor-settings")).not.toBeNull();
    act(() => useChartPrefs.getState().setCursorPref("noteOn", false));
    expect(q("room-csd-canvas-cursor")!.textContent).not.toContain("cent");
    act(() => useChartPrefs.getState().setCursorPref("noteOn", true));
    // a sávok neve a képre kerül, és ki is kapcsolható
    await frames();
    expect(ops).toContain("text basszus");
    ops = [];
    act(() => useChartPrefs.getState().setCursorPref("bandsOn", false));
    await frames();
    expect(ops.length).toBeGreaterThan(5);
    expect(ops).not.toContain("text basszus");
    act(() => useChartPrefs.getState().setCursorPref("bandsOn", null));
  });
});

describe("WebGL nélkül és alacsony grafikánál", () => {
  it("ha a WebGL nem indul: álló, szemből nézett kép, forgatógombok nélkül; a kurzor működik", async () => {
    const f = fakeThree();
    f.T.WebGLRenderer = class { constructor() { throw new Error("nincs WebGL"); } } as never;
    await show(f);
    expect(wrap().dataset.mode).toBe("still");
    expect(q("csd-view-front")).toBeNull();
    expect(ops.filter((o) => o === "fill").length).toBeGreaterThan(20);
    for (const t of ["text 20 Hz", "text 0 dB", "text 300 ms"]) expect(ops).toContain(t);
    pointer("pointerdown", 400, 200);
    pointer("pointermove", 300, 100);
    pointer("pointerup", 300, 100);
    press("ArrowDown");
    expect(wrap().dataset.cell).toBeDefined();
    expect(camera()).toEqual(CAMERA_HOME);
  });

  it("a „2D” minőségi fokozaton a three.js be sem töltődik, és a felirat ezt mondja", async () => {
    const f = fakeThree();
    act(() => useDspStore.setState({ wfLevel: 1 }));
    await show(f);
    expect(f.log.renders).toBe(0);
    expect(wrap().dataset.mode).toBe("still");
    expect(q("room-csd-canvas-hint")?.textContent).toContain("2D");
  });
});

describe("Metszés a padlónál", () => {
  it("egy háromszög, ami átlóg: a fenti része marad, a metszéspontok adatai arányosak; a közös élen egy csúcs készül", () => {
    // két háromszög közös éllel (1–2); a 0. és a 3. csúcs fent, az 1. és a 2. lent
    const pos = new Float32Array([0, 2, 0, 4, -2, 0, 0, -2, 4, 4, 6, 4]);
    const tag = new Float32Array([10, 20, 30, 40]);
    const r = clipAtFloor([[pos, 3], [tag, 1]], [0, 1, 2, 2, 1, 3]);
    const [p, t] = r.arrays as [Float32Array, Float32Array];
    expect(r.index).toHaveLength(3 + 3);
    expect(new Set(r.index).size).toBe(6); // 0, 3 és négy metszéspont
    for (const v of r.index) expect(p[v * 3 + 1]!).toBeGreaterThanOrEqual(0);
    const cuts = [...new Set(r.index.filter((v) => v >= 4))].map((v) => [p[v * 3], p[v * 3 + 1], p[v * 3 + 2], t[v]]);
    expect(cuts).toContainEqual([2, 0, 0, 15]); // a 0–1 él felezőpontja
    expect(cuts).toContainEqual([0, 0, 2, 20]); // a 0–2 él felezőpontja
    expect(cuts).toContainEqual([4, 0, 1, 25]); // a 3–1 él negyede
  });

  it("ami végig lent van, kimarad; ami végig fent (vagy a padlón) van, változatlan; a körüljárás iránya megmarad", () => {
    const pos = new Float32Array([0, -1, 0, 1, -1, 0, 0, -1, 1, 0, 0, 0, 1, 0, 0, 0, 3, 1]);
    const r = clipAtFloor([[pos, 3]], [0, 1, 2, 3, 4, 5]);
    expect(r.index).toEqual([3, 4, 5]);
    expect(r.arrays[0]).toHaveLength(pos.length);
    const one = clipAtFloor([[new Float32Array([0, 1, 0, 1, -1, 0, 0, -1, 1]), 3]], [0, 1, 2]);
    expect(one.index[0]).toBe(0);
    const q = one.arrays[0]!;
    const [a, b, c] = one.index.map((v) => [q[v * 3]!, q[v * 3 + 1]!, q[v * 3 + 2]!]) as [number[], number[], number[]];
    // a normális x-összetevőjének előjele ugyanaz, mint az eredeti háromszögé
    const nx = (u: number[], v: number[], w: number[]) => (v[1]! - u[1]!) * (w[2]! - u[2]!) - (v[2]! - u[2]!) * (w[1]! - u[1]!);
    expect(Math.sign(nx(a, b, c))).toBe(Math.sign(nx([0, 1, 0], [1, -1, 0], [0, -1, 1])));
  });

  it("a „Csak élek” függönyei is a padlónál érnek véget", () => {
    const c = curtainArrays(M);
    expect(c.index.length).toBeGreaterThan(1000);
    expect(c.index.every((v) => c.pos[v * 3 + 1]! >= 0)).toBe(true);
  });
});

describe("Szalagok", () => {
  it("pontonként két csúcs, a szomszédokkal; a végpont önmaga szomszédja", () => {
    const a = stripArrays([{ points: [[0, 0, 0], [1, 0, 0], [2, 1, 0]], t: 0.5, level: 2 }]);
    expect(a.pos.length).toBe(18);
    expect([...a.side]).toEqual([-1, 1, -1, 1, -1, 1]);
    expect([...a.prev.slice(0, 3), ...a.next.slice(0, 3)]).toEqual([0, 0, 0, 1, 0, 0]);
    expect([...a.next.slice(12, 15)]).toEqual([2, 1, 0]);
    expect(a.index).toHaveLength(12);
    expect(timeU(M, 150)).toBeCloseTo(0.5, 9);
  });
});
