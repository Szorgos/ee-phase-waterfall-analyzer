/**
 * J4b: megjelenítési simításválasztó a gui5 Mérés nézetében (valódi komponensekkel és a motor referenciaadatával).
 * Ellenőrzi:
 * 1. TS `smoothSpectrum` egyezése a C++ referenciaadattal (`r240`, `r48`, minden fokozat ±0,001 dB, `0`-nál bemenet);
 * 2. `null` / nem véges pontok kizárása az átlagból és megőrzése a kimenetben;
 * 3. a szerződés a felületen (`measured_raw_dbs` + `displaySmoothing="6"` vs `measured_dbs` ±0,02 dB);
 * 4. Frekvenciamenet: mért és korrigált változik, célgörbe nem, 0 WS-üzenet, osztott mód és telefonos select;
 * 5. tartalék nyers görbe nélkül (tiltott választó, magyarázó szöveg, `measured_dbs`), valamint dialógus mód;
 * 6. FDW amplitúdó simul; FDW fázis, Fázis és Csoportkésleltetés tiltott + felirat; más nézetben nincs választó;
 * 7. `displaySmoothing` megmarad `localStorage`-ban, érvénytelen értékből `"var"` lesz;
 * 8. szöveges export első `#`-sora és képexport lábléce kiírja a simítást;
 * 9. mentés (`CorrectionPanel` `saveSession`) → betöltés (`loadSavedMeasurement`) megőrzi a nyers görbét.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisFdwResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

(globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean }).IS_REACT_ACT_ENVIRONMENT = true;

const sentMessages: ClientMessage[] = [];
vi.mock("@/ws/session", () => ({
  sendEngineMessage: (msg: ClientMessage) => {
    sentMessages.push(msg);
    return true;
  },
  sendEngineBinary: () => true,
  changeLanguageAndSync: () => {},
  changeTargetAndReconnect: () => {},
}));

const textDownloads: { name: string; content: string }[] = [];
vi.mock("@/dsp/presets", async (orig) => {
  const real = await orig<typeof import("@/dsp/presets")>();
  return { ...real, triggerTextDownload: (name: string, content: string) => textDownloads.push({ name, content }) };
});

import { useChartPrefs, readCursorPrefs } from "@/components/chart/chartPrefs";
import { RoomCurveCanvas } from "@/components/dialogs/RoomCurveCanvas";
import { analysisKey, FDW_DEFAULT_CYCLES } from "@/dsp/roomAnalysis";
import { gridPointsPerOctave, smoothingHasEffect, smoothSpectrum } from "@/dsp/roomSmoothing";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { CorrectionPanel } from "@/views/measure/CorrectionPanel";
import { MeasureStage } from "@/views/measure/MeasureStage";
import { readMeasurePrefs, useMeasureStore } from "@/views/measure/measureStore";
import { useT } from "@/views/measure/useMeasureModel";
import { enableView, resetMeasure } from "./measureHarness";

interface CppGrid {
  f: number[];
  db: number[];
  smoothed: Record<string, number[]>;
}
interface CppRefData {
  source: string;
  r240: CppGrid;
  r48: CppGrid;
}

const cppRef: CppRefData = JSON.parse(
  fs.readFileSync(path.resolve(process.cwd(), "tests/fixtures/room-smoothing-cpp.json"), "utf8")
) as CppRefData;

interface DrawCall {
  canvas: HTMLCanvasElement;
  op: string;
  args: unknown[];
}
let drawCalls: DrawCall[] = [];
let imageCanvas: HTMLCanvasElement | null = null;

function fakeContext(canvas: HTMLCanvasElement) {
  const state: Record<string, unknown> = {};
  return new Proxy(state, {
    get(target, prop: string) {
      if (prop in target) return target[prop];
      return (...args: unknown[]) => {
        drawCalls.push({ canvas, op: prop, args });
        return prop === "measureText" ? { width: String(args[0]).length * 6 } : undefined;
      };
    },
  });
}

const fillTexts = (canvas?: HTMLCanvasElement) =>
  drawCalls.filter((c) => c.op === "fillText" && (!canvas || c.canvas === canvas)).map((c) => String(c.args[0]));

const q = <E extends Element = HTMLElement>(id: string) =>
  document.querySelector<E & HTMLElement>(`[data-testid="${id}"]`);

function mockMedia(phone: boolean) {
  vi.stubGlobal("matchMedia", (query: string) => ({
    matches: phone && query.includes("767"),
    media: query,
    addEventListener() {},
    removeEventListener() {},
  }));
}

function makeRoomResult(overrides: Partial<MeasurementResultMessage> = {}): MeasurementResultMessage {
  const f = cppRef.r240.f;
  const raw = cppRef.r240.db;
  const sm6 = cppRef.r240.smoothed["6"]!;
  const target = f.map(() => 0);
  return {
    type: "measurement_result",
    channel: "left",
    snr_db: 42,
    peak_db: -6,
    recommended_preamp_db: -3,
    speaker_low_cutoff_hz: 40,
    point_count: 1,
    points: [{ id: 1, snr_db: 42, peak_db: -6, channel: "left", has_ir: true }],
    freqs: f,
    measured_dbs: sm6,
    measured_raw_dbs: raw,
    target_dbs: target,
    bands: [{ freq: 1000, gainDb: -4.0, q: 2.0, type: "peaking" }],
    ...overrides,
  };
}

/** A szöveges exportból kiolvassa a megjegyzéssorokat és az adatsorok oszlopait. */
function parseExport(content: string): { comments: string[]; rows: number[][] } {
  const lines = content.trim().split("\n");
  const comments: string[] = [];
  const rows: number[][] = [];
  for (const line of lines) {
    if (line.startsWith("#")) comments.push(line);
    else rows.push(line.split("\t").map((s) => (s === "nan" ? NaN : Number(s))));
  }
  return { comments, rows };
}

function clickExport(testId = "room-curve-canvas"): { comments: string[]; rows: number[][] } {
  textDownloads.length = 0;
  const btn = q(`${testId}-export`);
  expect(btn).not.toBeNull();
  act(() => btn!.click());
  expect(textDownloads.length).toBe(1);
  return parseExport(textDownloads[0]!.content);
}

function CorrectionWrapper() {
  const t = useT();
  return <CorrectionPanel t={t} />;
}

beforeAll(() => {
  enableView("csd"); // a vízesés a felületen ki van kapcsolva, a kódja megmaradt
  const code = fs.readFileSync(path.resolve(process.cwd(), "../gui_i18n.js"), "utf8");
  const sandbox = { window: {} as Record<string, unknown> };
  vm.runInNewContext(code, sandbox);
  window.AQ_I18N = sandbox.window.AQ_I18N as Record<string, Record<string, string>>;
});

let host: HTMLDivElement;
let root: Root;

beforeEach(() => {
  drawCalls = [];
  sentMessages.length = 0;
  textDownloads.length = 0;
  imageCanvas = null;
  localStorage.clear();
  resetMeasure("response");
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {}, cursor: readCursorPrefs() });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected", activeView: "tools", toolsPage: "measure" });
  useDspStore.setState({ caps: ["library", "room_analysis", "room_phase"] });
  useToolsStore.setState((s) => ({
    room: {
      ...s.room,
      result: null,
      points: [],
      pointCount: 0,
      analysis: {},
      smoothing: 6,
      eqMode: "common",
      loadedFromFile: false,
      pointsSyncing: false,
      resultAt: Date.now(),
    },
  }));
  vi.stubGlobal(
    "ResizeObserver",
    class {
      observe() {}
      disconnect() {}
    }
  );
  mockMedia(false);
  vi.spyOn(HTMLCanvasElement.prototype, "getContext").mockImplementation(function (this: HTMLCanvasElement) {
    return fakeContext(this) as unknown as CanvasRenderingContext2D;
  } as unknown as HTMLCanvasElement["getContext"]);
  HTMLCanvasElement.prototype.toBlob = function (cb: BlobCallback, type?: string) {
    imageCanvas = this;
    cb(new Blob(["png"], { type: type ?? "image/png" }));
  };
  vi.spyOn(Element.prototype, "getBoundingClientRect").mockReturnValue({
    x: 0,
    y: 0,
    left: 0,
    top: 0,
    right: 700,
    bottom: 300,
    width: 700,
    height: 300,
    toJSON: () => ({}),
  } as DOMRect);
  URL.createObjectURL = () => "blob:j4b";
  URL.revokeObjectURL = () => {};
  vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(() => {});
  host = document.createElement("div");
  document.body.appendChild(host);
  root = createRoot(host);
});

afterEach(async () => {
  await act(async () => root.unmount());
  host.remove();
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
});

describe("J4b: TS simító és C++ referenciaadat", () => {
  it("1. a TS smoothSpectrum minden rácson és minden fokozaton ±0,001 dB-en belül a C++ kimenetét adja; 0-nál a bemenetet", () => {
    const grids: Array<[string, CppGrid]> = [
      ["r240", cppRef.r240],
      ["r48", cppRef.r48],
    ];
    for (const [name, grid] of grids) {
      for (const [key, expected] of Object.entries(grid.smoothed)) {
        const frac = Number(key);
        const got = smoothSpectrum(grid.f, grid.db, frac);
        expect(got.length).toBe(expected.length);
        let maxErr = 0;
        for (let i = 0; i < expected.length; i++) {
          const err = Math.abs(got[i]! - expected[i]!);
          if (err > maxErr) maxErr = err;
        }
        console.log(`[J4b.1] ${name} frac=${key}: n=${got.length}, maxErr=${maxErr.toExponential(3)} dB`);
        if (frac === 0) {
          expect(got).toEqual(grid.db);
        } else {
          expect(maxErr, `${name} frac=${key} maxErr=${maxErr}`).toBeLessThanOrEqual(0.001);
        }
      }
    }
  });

  it("2. null és nem véges pont kimarad a szomszédok átlagából és null marad a kimenetben", () => {
    const f = [100, 110, 120, 130, 140];
    const dbWithNull: Array<number | null> = [0, 0, null, 0, 0];
    // Kiemelt szomszéd nélkül: a null pont helyére nagy érték nem számíthat be; pontosan azonos a kihagyott tömb átlagával
    const out = smoothSpectrum(f, dbWithNull, 3);
    expect(out[2]).toBeNull();
    expect(out[0]).not.toBeNull();
    expect(out[1]).not.toBeNull();
    expect(out[3]).not.toBeNull();
    expect(out[4]).not.toBeNull();

    // Ha a 2. indexen 30 dB-es csúcs helyett null áll, a szomszédoknál az átlag ugyanaz, mintha a 2. pont nem is lenne a rácsban
    const fNo2 = [100, 110, 130, 140];
    const dbNo2 = [1, -2, 3, -1];
    const dbNull2: Array<number | null> = [1, -2, null, 3, -1];
    const outNo2 = smoothSpectrum(fNo2, dbNo2, 3);
    const outNull2 = smoothSpectrum(f, dbNull2, 3);
    expect(outNull2[2]).toBeNull();
    expect(outNull2[0]!).toBeCloseTo(outNo2[0]!, 10);
    expect(outNull2[1]!).toBeCloseTo(outNo2[1]!, 10);
    expect(outNull2[3]!).toBeCloseTo(outNo2[2]!, 10);
    expect(outNull2[4]!).toBeCloseTo(outNo2[3]!, 10);

    // 0 (nincs simítás) és NaN / Infinity is null marad
    const outZero = smoothSpectrum(f, [1, NaN, null, Infinity, -1], 0);
    expect(outZero).toEqual([1, null, null, null, -1]);
  });
});

describe("J4b: Mérés nézet simításválasztó, Frekvenciamenet, FDW, Export és Mentés", () => {
  it("3. szerződés a felületen: room.smoothing=6 és displaySmoothing='6' mellett a kirajzolt mért görbe ±0,02 dB-en belül a measured_dbs", () => {
    const res = makeRoomResult();
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: res, points: res.points, pointCount: 1, smoothing: 6, eqMode: "common" },
    }));
    useMeasureStore.getState().setPref("displaySmoothing", "6");

    act(() => root.render(<MeasureStage />));
    const { rows } = clickExport("room-curve-canvas");
    expect(rows.length).toBe(cppRef.r240.f.length);

    let maxErr = 0;
    for (let i = 0; i < rows.length; i++) {
      // Oszlopok: [freq, measured, target, corrected]
      const err = Math.abs(rows[i]![1]! - res.measured_dbs[i]!);
      if (err > maxErr) maxErr = err;
    }
    console.log(`[J4b.3] felületi szerződés (r240, 1/6): n=${rows.length}, maxErr=${maxErr.toFixed(6)} dB`);
    expect(maxErr).toBeLessThanOrEqual(0.02);
  });

  it("4. Frekvenciamenet: váltásra a mért és a korrigált görbe változik, a célgörbe nem, WS nem megy ki; osztott mód és telefonos select", () => {
    const res = makeRoomResult();
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: res, points: res.points, pointCount: 1, smoothing: 6, eqMode: "common" },
    }));
    act(() => root.render(<MeasureStage />));

    // Feliratok és súgók
    expect(q("meas-smooth-var")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("meas-smooth-none")?.getAttribute("title")).toContain("a mért pontok úgy, ahogy vannak");
    expect(q("meas-smooth-6")?.getAttribute("title")).toContain("korrekciót nem változtatja");

    // Váltás „Nincs”-re, majd „1/3”-ra
    sentMessages.length = 0;
    act(() => q("meas-smooth-none")!.click());
    const expNone = clickExport("room-curve-canvas");

    act(() => q("meas-smooth-3")!.click());
    const expThird = clickExport("room-curve-canvas");

    expect(sentMessages.length).toBe(0);

    let maxMeasDiff = 0;
    let maxCorrDiff = 0;
    let maxTargetDiff = 0;
    for (let i = 0; i < expNone.rows.length; i++) {
      maxMeasDiff = Math.max(maxMeasDiff, Math.abs(expNone.rows[i]![1]! - expThird.rows[i]![1]!));
      maxTargetDiff = Math.max(maxTargetDiff, Math.abs(expNone.rows[i]![2]! - expThird.rows[i]![2]!));
      maxCorrDiff = Math.max(maxCorrDiff, Math.abs(expNone.rows[i]![3]! - expThird.rows[i]![3]!));
    }
    expect(maxMeasDiff).toBeGreaterThan(5.0);
    expect(maxCorrDiff).toBeGreaterThan(5.0);
    expect(maxTargetDiff).toBe(0);

    // Osztott (both + split) mód: mindkét csatorna simul
    const rawR = cppRef.r240.db.map((v) => v + 1.5);
    const splitRes = makeRoomResult({
      channel: "both",
      measured_left_dbs: cppRef.r240.smoothed["6"]!,
      measured_right_dbs: cppRef.r240.smoothed["6"]!.map((v) => v + 1.5),
      measured_raw_left_dbs: cppRef.r240.db,
      measured_raw_right_dbs: rawR,
      bands_left: [{ freq: 1000, gainDb: -3, q: 2, type: "peaking" }],
      bands_right: [{ freq: 2000, gainDb: -2, q: 2, type: "peaking" }],
    });
    act(() => {
      useToolsStore.setState((s) => ({
        room: { ...s.room, result: splitRes, eqMode: "split" },
      }));
    });
    act(() => q("meas-smooth-none")!.click());
    const splitNone = clickExport("room-curve-canvas");
    act(() => q("meas-smooth-3")!.click());
    const splitThird = clickExport("room-curve-canvas");
    expect(sentMessages.length).toBe(0);
    // Oszlopok: [freq, measL, measR, target, corrL, corrR]
    let maxDiffL = 0;
    let maxDiffR = 0;
    let maxTgt = 0;
    for (let i = 0; i < splitNone.rows.length; i++) {
      maxDiffL = Math.max(maxDiffL, Math.abs(splitNone.rows[i]![1]! - splitThird.rows[i]![1]!));
      maxDiffR = Math.max(maxDiffR, Math.abs(splitNone.rows[i]![2]! - splitThird.rows[i]![2]!));
      maxTgt = Math.max(maxTgt, Math.abs(splitNone.rows[i]![3]! - splitThird.rows[i]![3]!));
    }
    expect(maxDiffL).toBeGreaterThan(5.0);
    expect(maxDiffR).toBeGreaterThan(5.0);
    expect(maxTgt).toBe(0);

    // Telefonos elrendezés: aq-select (meas-smooth-select)
    mockMedia(true);
    act(() => root.render(<MeasureStage key="phone" />));
    const sel = q<HTMLSelectElement>("meas-smooth-select");
    expect(sel).not.toBeNull();
    expect(sel!.value).toBe("3");
    act(() => {
      sel!.value = "6";
      sel!.dispatchEvent(new Event("change", { bubbles: true }));
    });
    expect(useMeasureStore.getState().displaySmoothing).toBe("6");
    expect(sentMessages.length).toBe(0);
  });

  it("5. tartalék nyers görbe nélkül: tiltott választó, magyarázó szöveg, measured_dbs; dialógus mód változatlan", () => {
    const oldRes = makeRoomResult({ measured_raw_dbs: undefined });
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: oldRes, points: oldRes.points, pointCount: 1, eqMode: "common" },
    }));
    useMeasureStore.getState().setPref("displaySmoothing", "none");
    act(() => root.render(<MeasureStage />));

    expect((q("meas-smooth-none") as HTMLButtonElement).disabled).toBe(true);
    expect((q("meas-smooth-6") as HTMLButtonElement).disabled).toBe(true);
    expect(q("meas-smooth-reason")?.textContent).toContain("régebbi mérés vagy mentés");

    // A kirajzolt görbe a measured_dbs, nem változott; és nincs hamis simítási export-megjegyzés
    const exp = clickExport("room-curve-canvas");
    expect(exp.comments.length).toBe(1); // csak az oszlopfejléc
    for (let i = 0; i < exp.rows.length; i++) {
      expect(Math.abs(exp.rows[i]![1]! - oldRes.measured_dbs[i]!)).toBeLessThanOrEqual(0.001);
    }

    // RoomCurveCanvas displaySmoothing prop nélkül (RoomCorrectionDialog): nyers görbe ellenére is measured_dbs-t rajzol
    const withRaw = makeRoomResult();
    act(() => root.render(<RoomCurveCanvas result={withRaw} eqMode="common" />));
    const dlgExp = clickExport("room-curve-canvas");
    for (let i = 0; i < dlgExp.rows.length; i++) {
      expect(Math.abs(dlgExp.rows[i]![1]! - withRaw.measured_dbs[i]!)).toBeLessThanOrEqual(0.001);
    }
  });

  it("6. FDW amplitúdó simul; FDW fázis, Fázis és Csoportkésleltetés tiltott + felirat; más nézetben nincs választó", () => {
    const res = makeRoomResult();
    const fdwDb: Array<number | null> = [...cppRef.r48.db];
    fdwDb[10] = null;
    const fdwRes: AnalysisFdwResult = {
      type: "analysis_result",
      req_id: 1,
      kind: "fdw",
      point_id: 1,
      channel: "left",
      cycles: FDW_DEFAULT_CYCLES,
      f: cppRef.r48.f,
      db: fdwDb,
      ph: cppRef.r48.f.map((_, i) => ((i * 7) % 360) - 180),
      win_ms: cppRef.r48.f.map(() => 6),
    };
    const fdwKey = analysisKey(1, "left", "fdw", "octave", { cycles: FDW_DEFAULT_CYCLES });
    useToolsStore.setState((s) => ({
      room: {
        ...s.room,
        result: res,
        points: res.points,
        pointCount: 1,
        analysis: { [fdwKey]: { req: 1, status: "ok", result: fdwRes, at: Date.now() } },
      },
    }));

    // FDW amplitúdó
    useMeasureStore.getState().setView("fdw");
    useMeasureStore.getState().setPref("fdwPart", "mag");
    useMeasureStore.getState().setPref("displaySmoothing", "none");
    act(() => root.render(<MeasureStage />));

    expect((q("meas-smooth-3") as HTMLButtonElement).disabled).toBe(false);
    expect(q("meas-smooth-reason")).toBeNull();
    const fdwNone = clickExport("room-fdw-mag-canvas");
    expect(Number.isNaN(fdwNone.rows[10]![1]!)).toBe(true);

    sentMessages.length = 0;
    act(() => q("meas-smooth-3")!.click());
    const fdwThird = clickExport("room-fdw-mag-canvas");
    expect(sentMessages.length).toBe(0);
    expect(Number.isNaN(fdwThird.rows[10]![1]!)).toBe(true);
    let maxFdwDiff = 0;
    for (let i = 0; i < fdwNone.rows.length; i++) {
      if (i === 10) continue;
      maxFdwDiff = Math.max(maxFdwDiff, Math.abs(fdwNone.rows[i]![1]! - fdwThird.rows[i]![1]!));
    }
    expect(maxFdwDiff).toBeGreaterThan(5.0);
    expect(fdwThird.comments[0]).toBe("# Simítás: 1/3 okt.");

    // FDW fázis: tiltva + ok
    act(() => q("meas-fdw-phase")!.click());
    expect((q("meas-smooth-6") as HTMLButtonElement).disabled).toBe(true);
    expect(q("meas-smooth-reason")?.textContent).toBe("A fázist nem simítjuk.");
    const fdwPhExp = clickExport("room-fdw-phase-canvas");
    expect(fdwPhExp.comments.length).toBe(1); // fázisnál nincs simítási megjegyzés

    // Fázis és Csoportkésleltetés: tiltva + ok (magyarul és angolul is)
    for (const v of ["phase", "group_delay"] as const) {
      act(() => useMeasureStore.getState().setView(v));
      expect((q("meas-smooth-6") as HTMLButtonElement).disabled, v).toBe(true);
      expect(q("meas-smooth-reason")?.textContent, v).toBe("A fázist nem simítjuk.");
    }
    act(() => useAppStore.setState({ lang: "en" }));
    expect(q("meas-smooth-reason")?.textContent).toBe("Phase is not smoothed.");
    act(() => useAppStore.setState({ lang: "hu" }));

    // Idő, Lecsengés, Vízesés, Utózengés: nem jelenik meg
    for (const v of ["etc", "step", "csd", "acoustics"] as const) {
      act(() => useMeasureStore.getState().setView(v));
      expect(q("meas-smooth-group"), v).toBeNull();
    }
  });

  it("7. displaySmoothing megmarad a böngészőtárban, érvénytelen tárolt értékből 'var' lesz", () => {
    expect(readMeasurePrefs().displaySmoothing).toBe("var");
    useMeasureStore.getState().setPref("displaySmoothing", "3");
    expect(readMeasurePrefs().displaySmoothing).toBe("3");

    localStorage.setItem("aqulify_measure_view", JSON.stringify({ view: "response", displaySmoothing: "invalid_99" }));
    expect(readMeasurePrefs().displaySmoothing).toBe("var");
  });

  it("8. szöveges export megjegyzéssora és képexport lábléce kiírja a simítást", async () => {
    const res = makeRoomResult();
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: res, points: res.points, pointCount: 1, eqMode: "common" },
    }));
    act(() => root.render(<MeasureStage />));

    // „Változó”, „Nincs”, „1/6” szöveges export
    expect(clickExport("room-curve-canvas").comments[0]).toBe("# Simítás: változó (alul 1/24, felül 1/3 okt.)");
    act(() => q("meas-smooth-none")!.click());
    expect(clickExport("room-curve-canvas").comments[0]).toBe("# Simítás: nincs (rács: 24 pont/oktáv)");
    act(() => q("meas-smooth-6")!.click());
    expect(clickExport("room-curve-canvas").comments[0]).toBe("# Simítás: 1/6 okt.");

    // Képexport lábléce: tartalmazza a tartományt ÉS a simítást
    drawCalls = [];
    act(() => q("room-curve-canvas-image")!.click());
    await act(async () => {
      q("room-curve-canvas-image-save")!.click();
      await Promise.resolve();
    });
    expect(imageCanvas).not.toBeNull();
    const imgTexts = fillTexts(imageCanvas!);
    const footer = imgTexts.find((s) => s.includes("Simítás: 1/6 okt."));
    expect(footer).toBeDefined();
    expect(footer!).toContain("20,0 Hz");
    expect(footer!).toContain("20,0 kHz");
  });

  it("9. mentés -> betöltés: a nyers görbe megmarad, és a betöltött mérésen működik a simítás; Korrekció panel új felirata", () => {
    const res = makeRoomResult();
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: res, points: res.points, pointCount: 1, eqMode: "common" },
    }));

    // Korrekció panel: új felirat + mentés
    act(() => root.render(<CorrectionWrapper />));
    act(() => q("btn-room-adv-toggle")!.click());
    expect(host.textContent).toContain("A korrekció simítása:");

    textDownloads.length = 0;
    act(() => q("btn-room-save-session")!.click());
    expect(textDownloads.length).toBe(1);
    const saved = JSON.parse(textDownloads[0]!.content) as MeasurementResultMessage & { eq_mode?: "common" | "split" };
    expect(Array.isArray(saved.measured_raw_dbs)).toBe(true);
    expect(saved.measured_raw_dbs!.length).toBe(res.freqs.length);

    // Törlés, majd betöltés a mentett fájlból
    act(() => {
      useToolsStore.setState((s) => ({
        room: { ...s.room, result: null, points: [], pointCount: 0, loadedFromFile: false },
      }));
    });
    act(() => useToolsStore.getState().loadSavedMeasurement(saved, saved.eq_mode));
    expect(useToolsStore.getState().room.loadedFromFile).toBe(true);

    // A betöltött mérésen a simítás működik
    act(() => root.render(<MeasureStage />));
    expect((q("meas-smooth-none") as HTMLButtonElement).disabled).toBe(false);
    expect(q("meas-smooth-reason")).toBeNull();
    act(() => q("meas-smooth-none")!.click());
    const afterNone = clickExport("room-curve-canvas");
    act(() => q("meas-smooth-3")!.click());
    const afterThird = clickExport("room-curve-canvas");
    let maxDiff = 0;
    for (let i = 0; i < afterNone.rows.length; i++) {
      maxDiff = Math.max(maxDiff, Math.abs(afterNone.rows[i]![1]! - afterThird.rows[i]![1]!));
    }
    expect(maxDiff).toBeGreaterThan(5.0);

    // Régi mentés (nyers görbe nélkül) betöltése -> tartalék
    const legacy = { ...saved };
    delete legacy.measured_raw_dbs;
    act(() => useToolsStore.getState().loadSavedMeasurement(legacy, legacy.eq_mode));
    expect((q("meas-smooth-none") as HTMLButtonElement).disabled).toBe(true);
    expect(q("meas-smooth-reason")?.textContent).toContain("régebbi mérés vagy mentés");
  });
});

describe("J4 javítókör: a rácson hatástalan fokozat (élő próba H1) és a „Nincs” export-szövege", () => {
  const TOO_FINE_12 = "Ezen a mérésen az 1/12 érdemben nem változtat a görbén (24 pont/oktáv).";

  it("10. rácssűrűség: 24 pont/oktávon az 1/12 nem simít érdemben (a C++ referencia szerint sem), 48-on igen", () => {
    expect(gridPointsPerOctave(cppRef.r240.f)).toBeCloseTo(24, 0);
    expect(gridPointsPerOctave(cppRef.r48.f)).toBeCloseTo(48, 0);
    expect(smoothingHasEffect(cppRef.r240.f, "12")).toBe(false);
    for (const v of ["none", "6", "3", "var"] as const) expect(smoothingHasEffect(cppRef.r240.f, v), v).toBe(true);
    expect(smoothingHasEffect(cppRef.r48.f, "12")).toBe(true);

    // A motor simítója (C++ referencia) igazolja: a 240 pontos rácson az 1/12 a nyers görbe, a 48 pont/oktávoson nem.
    const maxDev = (g: CppGrid) => Math.max(...g.smoothed["12"]!.map((v, i) => Math.abs(v - g.db[i]!)));
    const dev240 = maxDev(cppRef.r240);
    const dev48 = maxDev(cppRef.r48);
    console.log(`[J4.10] 1/12 eltérés a nyers görbétől: r240 ${dev240.toFixed(6)} dB, r48 ${dev48.toFixed(3)} dB`);
    expect(dev240).toBeLessThan(0.01);
    expect(dev48).toBeGreaterThan(1.0);
  });

  it("11. Frekvenciamenet: az 1/12 tiltott, súgóval; a tárolt 1/12 „Nincs”-ként látszik, felirattal; FDW-n az 1/12 választható, a „Nincs” exportja a valódi rácsot írja", () => {
    const res = makeRoomResult();
    useToolsStore.setState((s) => ({
      room: { ...s.room, result: res, points: res.points, pointCount: 1, eqMode: "common" },
    }));
    useMeasureStore.getState().setPref("displaySmoothing", "12");
    act(() => root.render(<MeasureStage />));

    const b12 = q("meas-smooth-12") as HTMLButtonElement;
    expect(b12.disabled).toBe(true);
    expect(b12.getAttribute("title")).toBe(TOO_FINE_12);
    for (const v of ["none", "6", "3", "var"]) expect((q(`meas-smooth-${v}`) as HTMLButtonElement).disabled, v).toBe(false);

    // A tárolt 1/12 itt „Nincs”-ként látszik: ez van kiemelve, a felirat megmondja, és a görbe a nyers görbe.
    expect(q("meas-smooth-none")?.getAttribute("aria-pressed")).toBe("true");
    expect(q("meas-smooth-12")?.getAttribute("aria-pressed")).toBe("false");
    expect(q("meas-smooth-reason")?.textContent).toBe(TOO_FINE_12);
    const exp = clickExport("room-curve-canvas");
    expect(exp.comments[0]).toBe("# Simítás: nincs (rács: 24 pont/oktáv)");
    for (let i = 0; i < exp.rows.length; i++) expect(Math.abs(exp.rows[i]![1]! - res.measured_raw_dbs![i]!)).toBeLessThanOrEqual(0.001);
    // A tárolt érték nem íródik felül (az FDW-n visszakapja), és másik fokozatra váltva a felirat eltűnik.
    expect(useMeasureStore.getState().displaySmoothing).toBe("12");
    act(() => q("meas-smooth-6")!.click());
    expect(q("meas-smooth-reason")).toBeNull();
    expect(clickExport("room-curve-canvas").comments[0]).toBe("# Simítás: 1/6 okt.");

    // Telefon: a lenyílóban az 1/12 tiltott, a tárolt 1/12 „Nincs”-ként áll.
    act(() => useMeasureStore.getState().setPref("displaySmoothing", "12"));
    mockMedia(true);
    act(() => root.render(<MeasureStage key="phone" />));
    const sel = q<HTMLSelectElement>("meas-smooth-select")!;
    expect(sel.value).toBe("none");
    expect(sel.querySelector<HTMLOptionElement>('option[value="12"]')!.disabled).toBe(true);
    expect(sel.querySelector<HTMLOptionElement>('option[value="6"]')!.disabled).toBe(false);

    // FDW (1/48 oktávos rács): az 1/12 választható és simít; a „Nincs” exportja 48 pont/oktávot ír.
    const fdwRes: AnalysisFdwResult = {
      type: "analysis_result",
      req_id: 1,
      kind: "fdw",
      point_id: 1,
      channel: "left",
      cycles: FDW_DEFAULT_CYCLES,
      f: cppRef.r48.f,
      db: [...cppRef.r48.db],
      ph: cppRef.r48.f.map(() => 0),
      win_ms: cppRef.r48.f.map(() => 6),
    };
    const fdwKey = analysisKey(1, "left", "fdw", "octave", { cycles: FDW_DEFAULT_CYCLES });
    act(() => {
      useToolsStore.setState((s) => ({
        room: { ...s.room, analysis: { [fdwKey]: { req: 1, status: "ok", result: fdwRes, at: Date.now() } } },
      }));
      useMeasureStore.getState().setView("fdw");
      useMeasureStore.getState().setPref("fdwPart", "mag");
      useMeasureStore.getState().setPref("displaySmoothing", "none");
    });
    mockMedia(false);
    act(() => root.render(<MeasureStage key="fdw" />));
    expect((q("meas-smooth-12") as HTMLButtonElement).disabled).toBe(false);
    const fdwNone = clickExport("room-fdw-mag-canvas");
    expect(fdwNone.comments[0]).toBe("# Simítás: nincs (rács: 48 pont/oktáv)");
    act(() => q("meas-smooth-12")!.click());
    expect(q("meas-smooth-12")?.getAttribute("aria-pressed")).toBe("true");
    const fdw12 = clickExport("room-fdw-mag-canvas");
    expect(fdw12.comments[0]).toBe("# Simítás: 1/12 okt.");
    let maxDiff = 0;
    for (let i = 0; i < fdwNone.rows.length; i++) maxDiff = Math.max(maxDiff, Math.abs(fdwNone.rows[i]![1]! - fdw12.rows[i]![1]!));
    expect(maxDiff).toBeGreaterThan(1.0);
  });
});
