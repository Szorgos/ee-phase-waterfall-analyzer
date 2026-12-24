/**
 * „Zaj vagy zengés” nézet, zajgörbe és idő–frekvencia kép, a valódi store-on és a valódi komponenseken át.
 * A fixture-ek (`fixtures/room-analysis/{resonances_left,spectrogram_left,noise_result}.json`) a valódi motor válaszai:
 * elszigetelt PipeWire-ben, 37, 68 és 124 Hz-en zengő szűrőláncon át mért hurok, 50 és 100 Hz-es brummal és egy 87,4 Hz-es
 * nem hálózati zajjal. Nem kézzel írt adatok; a noise_result.json a measurement_result mezőinek egy része.
 */
import fs from "node:fs";
import path from "node:path";
import { act } from "react";
import { createRoot, type Root } from "react-dom/client";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import type { AnalysisResonancesResult, AnalysisSpectrogramResult, ClientMessage, MeasurementResultMessage } from "@/ws/protocol";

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

import { hasRoomNoiseCurve, ROOM_CURVE_RANGE_DB, roomRangeWithNoise } from "@/components/dialogs/RoomCurveCanvas";
import { useChartPrefs } from "@/components/chart/chartPrefs";
import {
  cellValue,
  decayTimeText,
  defaultCell,
  hzText,
  levelText,
  nearestIndex,
  noiseHzText,
  SPECTROGRAM_REQUEST,
  spectrogramOk,
  stepCell,
} from "@/dsp/noiseRing";
import { useAppStore } from "@/store/appStore";
import { useDspStore } from "@/store/dspStore";
import { useToolsStore } from "@/store/toolsStore";
import { useMeasureStore } from "@/views/measure/measureStore";
import { viewRequests } from "@/views/measure/measureViews";
import { click, loadI18nAndRo, q, renderMeasure, resetMeasure } from "./measureHarness";

const fx = <T,>(n: string): T => JSON.parse(fs.readFileSync(path.resolve(__dirname, "fixtures/room-analysis", n), "utf8")) as T;
const RES = fx<AnalysisResonancesResult>("resonances_left.json");
const SPEC = fx<AnalysisSpectrogramResult>("spectrogram_left.json");
const RESULT = fx<MeasurementResultMessage>("noise_result.json");
const POINT = RES.point_id;
const ALL_CAPS = ["library", "room_analysis", "room_resonances", "room_spectrogram"];

type Req = Extract<ClientMessage, { type: "analysis_request"; point_id: number }>;
const reqs = () => sent.filter((m) => m.type === "analysis_request") as Req[];
const lastReq = () => reqs()[reqs().length - 1]!;

function setRoom(patch: Partial<ReturnType<typeof useToolsStore.getState>["room"]>) {
  useToolsStore.setState((prev) => ({ room: { ...prev.room, ...patch } }));
}

let container: HTMLDivElement;
let root: Root;
const deliver = (msg: object) => act(() => useToolsStore.getState().ingestServerMessage({ ...msg, req: lastReq().req } as never));
const fail = (kind: string, error: string) =>
  act(() =>
    useToolsStore.getState().ingestServerMessage({
      type: "measurement_error",
      step_id: `analysis_${kind}`,
      error,
      point_id: POINT,
      channel: "left",
      kind,
      req: lastReq().req,
      message: "",
    } as never)
  );
const rows = (id: string) => [...document.querySelectorAll(`[data-testid="${id}"]`)].map((r) => [...r.children].map((c) => c.textContent!.trim()));

beforeAll(loadI18nAndRo);
beforeEach(() => {
  sent.length = 0;
  localStorage.clear();
  useChartPrefs.setState({ hidden: {}, table: {}, zoom: {} });
  useAppStore.setState({ lang: "hu", connectionPhase: "connected" });
  useDspStore.setState({ caps: ALL_CAPS });
  setRoom({
    result: { ...RESULT, channel: "left" },
    pointCount: 1,
    points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: true }],
    analysis: {},
    measureError: null,
    sweepRunning: false,
    pointsSyncing: false,
  });
  container = document.createElement("div");
  document.body.appendChild(container);
  root = createRoot(container);
});
afterEach(() => {
  act(() => root.unmount());
  container.remove();
});

describe("A fixture-ek a motor válaszai", () => {
  it("a mért szoba: 37, 68 és 124 Hz-es zengés (egy megbízható, kettő bizonytalan), 50 és 100 Hz-es brumm, 87 Hz-es más zaj", () => {
    expect(RES.items.map((r) => [Math.round(r.hz / 2) * 2, r.reliable])).toEqual([[38, false], [68, true], [124, false]]);
    expect(RES.noises.filter((n) => n.mains_hz === 50).map((n) => n.harmonic)).toEqual([1, 2]);
    expect(RES.noises.some((n) => n.mains_hz === null && Math.abs(n.hz - 87.4) < 0.5)).toBe(true);
    expect(spectrogramOk(SPEC)).toBe(true);
    expect(SPEC.noise_db).toHaveLength(SPEC.f.length);
    expect(RESULT.noise_dbs).toHaveLength(RESULT.freqs.length);
  });
});

describe("Kérés: csak képességgel, és csak a nyitott nézetben", () => {
  it("régi motornál a nézet nem látszik, és kérés sem megy", () => {
    useDspStore.setState({ caps: ["library", "room_analysis"] });
    resetMeasure("noise");
    renderMeasure(root);
    expect(q("meas-stage")?.getAttribute("data-view")).toBe("response");
    expect(reqs()).toHaveLength(0);
    // a Lecsengés oldal az „Egymás mellett” elrendezéssel nyílik, a „Zaj vagy zengés” füle nélkül
    click(q("btn-meas-page-decay"));
    expect(q("meas-decay")).not.toBeNull();
    expect(q("meas-view-noise")).toBeNull();
    expect(q("meas-view-spectrogram")).toBeNull();
    click(q("meas-view-csd"));
    expect(q("meas-stage")?.getAttribute("data-view")).toBe("csd");
    expect(reqs().map((r) => r.kind)).toEqual(["csd"]);
  });

  it("a Frekvenciamenet alatt csak a görbe saját spektrogramja kér; a „Zaj vagy zengés” listája ott nem megy ki", () => {
    // A terv képe: a görbe alatt a spektrogram áll, közös frekvenciatengellyel (a kérése a görbe tartományával megy)
    resetMeasure("response");
    renderMeasure(root);
    expect(reqs().map((r) => r.kind)).toEqual(["spectrogram"]);
    expect(lastReq()).toMatchObject({ point_id: POINT, channel: "left", f_min: 20, f_max: 20000 });
    expect(q("noise-modes")).toBeNull();
  });

  it("más nézetben nem megy ki; megnyitva előbb a lista, a válasza után a kép kérése", () => {
    resetMeasure("etc");
    renderMeasure(root);
    const go = (view: "etc" | "noise") => act(() => useMeasureStore.getState().setView(view));
    expect(reqs().map((r) => r.kind)).toEqual(["etc"]);
    fail("etc", "ANALYSIS_FAILED");
    sent.length = 0;
    go("noise");
    expect(reqs()).toHaveLength(1);
    expect(lastReq()).toMatchObject({ kind: "resonances", point_id: POINT, channel: "left" });
    expect("range_ms" in lastReq()).toBe(false);
    deliver(RES);
    expect(reqs()).toHaveLength(2);
    expect(lastReq()).toMatchObject({ kind: "spectrogram", point_id: POINT, channel: "left", ...SPECTROGRAM_REQUEST });
    deliver(SPEC);
    expect(q("meas-status")?.textContent).toMatch(/Kész/);
    // visszatérve nem kér újra
    go("etc");
    go("noise");
    expect(reqs()).toHaveLength(2);
  });

  it("csak room_resonances mellett a lista van, a kép nincs, és nem is kéri", () => {
    useDspStore.setState({ caps: ALL_CAPS.filter((c) => c !== "room_spectrogram") });
    resetMeasure("noise");
    renderMeasure(root);
    deliver(RES);
    expect(reqs().map((r) => r.kind)).toEqual(["resonances"]);
    expect(q("noise-modes")).not.toBeNull();
    expect(q("room-spectrogram-wrap")).toBeNull();
  });

  it("a kérések listája a képességből jön", () => {
    const p = { channel: "left", bands: "octave" } as never;
    const pts = [{ id: 4, snr_db: 1, peak_db: 1, has_ir: true }] as never;
    const kinds = (caps: string[]) => viewRequests("noise", pts, new Set([4]), 4, p, caps).map((r) => r.kind);
    expect(kinds(["room_resonances"])).toEqual(["resonances"]);
    expect(kinds(["room_resonances", "room_spectrogram"])).toEqual(["resonances", "spectrogram"]);
  });
});

describe("A két lista", () => {
  const open = (res: AnalysisResonancesResult) => {
    resetMeasure("noise");
    renderMeasure(root);
    deliver(res);
  };

  it("minden zengés a motor adatával; a bizonytalannál szó áll, szám nem", () => {
    open(RES);
    const m = rows("noise-mode-row");
    expect(m).toHaveLength(RES.items.length);
    RES.items.forEach((r, i) => {
      expect(m[i]![0]).toBe(hzText(r.hz, "hu"));
      expect(m[i]![1]).toBe(levelText(r.level_db, "hu"));
      if (r.reliable) expect(m[i]![2]).toBe(`${r.t60_s!.toFixed(1).replace(".", ",")} s`);
      else expect(m[i]![2]).toBe("bizonytalan");
    });
    const advice = q("noise-advice")!.textContent!;
    for (const w of ["hangelnyelő", "korrekció", "forrását"]) expect(advice, w).toContain(w);
  });

  it("helyet nem javasolunk a hangfalnak vagy a fotelnek, a nézetben és a súgójában sem", () => {
    const placement = /fotel|hangfal|áthelyez|arrébb|chair|speaker|\bmov(e|ing)\b/i;
    for (const lang of ["hu", "en"]) {
      const dict = JSON.parse(fs.readFileSync(path.resolve(__dirname, "../../i18n/gui", `${lang}.json`), "utf8")) as Record<string, string>;
      const texts = Object.entries(dict).filter(([k]) => k.startsWith("noise.") || k === "meas.help.noise");
      expect(texts.length).toBeGreaterThan(20);
      for (const [k, v] of texts) expect(v, `${lang} ${k}`).not.toMatch(placement);
    }
  });

  it("bizonytalan zengés: a motor száma nem jelenik meg, akkor sem, ha küld", () => {
    const item = { ...RES.items[0]!, reliable: false, t60_s: 3.21, flags: ["unstable" as const] };
    open({ ...RES, items: [item, { ...item, hz: 71.23, t60_s: null, flags: ["no_decay" as const] }] });
    expect(rows("noise-mode-row").map((r) => r[2])).toEqual(["bizonytalan", "bizonytalan"]);
    expect(q("noise-modes")!.textContent).not.toMatch(/3,2/);
  });

  it("állandó zaj: névleges hálózati frekvencia és „hálózati brumm”, a többi „más, például ventilátor”", () => {
    open(RES);
    const l = rows("noise-line-row");
    expect(l).toHaveLength(RES.noises.length);
    RES.noises.forEach((n, i) => {
      expect(l[i]![0]).toBe(n.mains_hz ? `${n.mains_hz * n.harmonic!} Hz` : hzText(n.hz, "hu"));
      expect(l[i]![1]).toContain(n.mains_hz ? "hálózati brumm" : "más, például ventilátor");
      expect(l[i]![1]!.includes("bizonytalan")).toBe(n.uncertain);
    });
  });

  it("üres listák: mondat, nem üres táblázat", () => {
    open({ ...RES, items: [], noises: [] });
    expect(q("noise-modes-empty")?.textContent).toContain("Nem látszik");
    expect(q("noise-lines-empty")?.textContent).toContain("Nem látszik");
    expect(q("noise-modes")!.querySelector("table")).toBeNull();
  });

  it("a lista hibája a helyén jelenik meg, a kép ettől még elkészül; az „Újra” csak a hibásat kéri újra", () => {
    resetMeasure("noise");
    renderMeasure(root);
    fail("resonances", "ANALYSIS_FAILED");
    expect(q("noise-list-state")?.getAttribute("data-state")).toBe("error");
    expect(lastReq().kind).toBe("spectrogram");
    deliver(SPEC);
    expect(q("room-spectrogram")).not.toBeNull();
    sent.length = 0;
    click(q("noise-list-retry"));
    expect(reqs().map((r) => r.kind)).toEqual(["resonances"]);
  });

  it("impulzusválasz nélkül az ok látszik, és kérés nem megy", () => {
    setRoom({ points: [{ id: POINT, snr_db: 40, peak_db: -10, has_ir: false }] });
    resetMeasure("noise");
    renderMeasure(root);
    expect(q("room-spectrogram-state")?.textContent).toContain("megőrzött impulzusválasz");
    expect(reqs()).toHaveLength(0);
  });
});

describe("A kép", () => {
  const open = (spec: AnalysisSpectrogramResult = SPEC, res = RES) => {
    resetMeasure("noise");
    renderMeasure(root);
    deliver(res);
    deliver(spec);
  };
  const key = (k: string, shiftKey = false) =>
    act(() => {
      q("room-spectrogram-wrap")!.dispatchEvent(new KeyboardEvent("keydown", { key: k, shiftKey, bubbles: true, cancelable: true }));
    });
  const text = () => q("room-spectrogram-cursor")!.textContent!;
  const db = (v: number) => `${v.toFixed(1).replace(".", ",").replace("-", "−")} dB`;

  it("a kurzor szövege a motor cellája; kezdőhelye a legerősebb állandó zaj 400 ms-nál", () => {
    open();
    const c = defaultCell(SPEC, RES);
    expect(Math.abs(SPEC.f[c.fi]! - 50)).toBeLessThan(2);
    expect(text()).toContain(db(SPEC.db[c.ti]![c.fi]!));
    expect(text()).toContain(hzText(SPEC.f[c.fi]!, "hu"));
  });

  it("billentyűzet: ← → frekvencia, ↓ ↑ idő; legfelül a mérés előtti csend", () => {
    open();
    const c = defaultCell(SPEC, RES);
    key("ArrowDown");
    expect(text()).toContain(db(SPEC.db[c.ti + 1]![c.fi]!));
    key("ArrowRight", true);
    expect(text()).toContain(db(SPEC.db[c.ti + 1]![c.fi + 10]!));
    for (let i = 0; i < 13; i++) key("ArrowDown", true);
    expect(text()).toContain(`${Math.round(SPEC.t_ms[SPEC.t_ms.length - 1]!)} ms`);
    for (let i = 0; i < 13; i++) key("ArrowUp", true);
    expect(text()).toBe(`${hzText(SPEC.f[c.fi + 10]!, "hu")} · Csend a mérés előtt · ${db(SPEC.noise_db![c.fi + 10]!)}`);
    key("End");
    expect(text()).toContain(hzText(SPEC.f[SPEC.f.length - 1]!, "hu"));
    expect(q("room-spectrogram-wrap")?.getAttribute("data-locked")).toBe("true");
    key("Escape");
    expect(q("room-spectrogram-wrap")?.getAttribute("data-locked")).toBe("false");
  });

  it("a hang előtti rész: a szöveg megmondja, és ahol a motor null-t ad, „nem dönthető el”", () => {
    open();
    const fi = 0;
    expect(SPEC.db[0]![fi]).toBeNull();
    expect(SPEC.t_ms[0]!).toBeLessThan(0);
    key("Home");
    for (let i = 0; i < 13; i++) key("ArrowUp", true);
    key("ArrowDown");
    expect(text()).toContain("a hang előtt");
    expect(text()).toContain("nem dönthető el");
    expect(text()).not.toContain("dB");
  });

  it("csend adata nélkül (régi mérés) a legfelső sor a kép első időpontja, és felirat szól róla", () => {
    const { noise_db: _n, ...old } = SPEC;
    open(old as AnalysisSpectrogramResult);
    for (let i = 0; i < 13; i++) key("ArrowUp", true);
    expect(q("room-spectrogram-wrap")?.getAttribute("data-cell")).toMatch(/^0,/);
    expect(text()).not.toContain("Csend");
    expect(q("room-spectrogram-note")?.textContent).toContain("nincs meg a mérés előtti csend");
  });

  it("hibás méretű válaszból nem rajzol", () => {
    open({ ...SPEC, db: SPEC.db.slice(1) });
    expect(q("room-spectrogram")).toBeNull();
  });
});

describe("Zajgörbe a mért görbe alatt", () => {
  const legendBox = () => q("room-curve-canvas-toggle-noise") as HTMLInputElement;

  it("alapból nem látszik; a jelmagyarázatban kapcsolható, és a tartomány lefelé bővül, hogy a zaj beleférjen", () => {
    resetMeasure("response");
    renderMeasure(root);
    const range = () => q("room-curve-canvas-wrap")!.getAttribute("data-y-range");
    // a görbe alatti spektrogram a nézet megnyitásakor kér; a zajgörbe kapcsolása ehhez nem tesz hozzá
    const before = reqs().length;
    expect(range()).toBe(ROOM_CURVE_RANGE_DB.join(","));
    expect(legendBox().checked).toBe(false);
    act(() => legendBox().click());
    expect(legendBox().checked).toBe(true);
    const want = roomRangeWithNoise(RESULT.noise_dbs!);
    expect(range()).toBe(want.join(","));
    expect(want[0]).toBeLessThan(-30);
    act(() => legendBox().click());
    expect(range()).toBe(ROOM_CURVE_RANGE_DB.join(","));
    expect(reqs()).toHaveLength(before);
  });

  it("noise_dbs nélkül (régi motor, vegyes sorozat) vagy hibás hossznál nincs a listán", () => {
    expect(hasRoomNoiseCurve(RESULT)).toBe(true);
    expect(hasRoomNoiseCurve({ ...RESULT, noise_dbs: undefined })).toBe(false);
    expect(hasRoomNoiseCurve({ ...RESULT, noise_dbs: [1, 2] })).toBe(false);
    expect(hasRoomNoiseCurve({ ...RESULT, noise_dbs: RESULT.freqs.map(() => null) })).toBe(false);
    const { noise_dbs: _n, ...old } = RESULT;
    setRoom({ result: old as MeasurementResultMessage });
    resetMeasure("response");
    renderMeasure(root);
    expect(q("room-curve-canvas-legend")!.textContent).not.toContain("csendből");
  });

  it("ahol a motor null-t küld, ott nincs érték (a vonal megszakad), és a tartomány korlátos", () => {
    const n = RESULT.noise_dbs!.length;
    const holes = RESULT.noise_dbs!.map((v, i) => (i < n / 2 ? null : v));
    setRoom({ result: { ...RESULT, noise_dbs: holes } });
    resetMeasure("response");
    renderMeasure(root);
    act(() => legendBox().click());
    const wrap = q("room-curve-canvas-wrap")!;
    const row = () => q("room-curve-canvas-value-noise")!.textContent!;
    // a kurzor a bal szélen (null) és a jobb szélen (van érték)
    act(() => void wrap.dispatchEvent(new KeyboardEvent("keydown", { key: "Home", bubbles: true })));
    expect(row()).toBe("–");
    act(() => void wrap.dispatchEvent(new KeyboardEvent("keydown", { key: "End", bubbles: true })));
    expect(row()).toMatch(/\d dB/);
    expect(roomRangeWithNoise([null, -500])).toEqual([-90, 20]);
    expect(roomRangeWithNoise([-12])).toEqual([-30, 20]);
  });
});

describe("Számok és feliratok", () => {
  it("frekvencia, szint, idő a nyelv tizedesjelével", () => {
    expect([hzText(36.84, "hu"), hzText(50, "hu"), hzText(99.99, "hu"), hzText(121.4, "en")]).toEqual(["36,8 Hz", "50 Hz", "100 Hz", "121 Hz"]);
    expect(noiseHzText({ ...RES.noises[0]!, hz: 149.93, mains_hz: 50, harmonic: 3 }, "hu")).toBe("150 Hz");
    expect([levelText(9.94, "hu"), levelText(-0.4, "en")]).toEqual(["+9,9 dB", "−0.4 dB"]);
    const r = { ...RES.items[0]!, reliable: true };
    expect(decayTimeText({ ...r, t60_s: 0.714 }, "hu")).toBe("0,7 s");
    expect(decayTimeText({ ...r, t60_s: 0.06 }, "en")).toBe("< 0.1 s");
    expect(decayTimeText({ ...r, t60_s: 0.7, reliable: false }, "hu")).toBeNull();
    expect(decayTimeText({ ...r, t60_s: null }, "hu")).toBeNull();
  });

  it("a legközelebbi cella és a lépések a kép szélén megállnak", () => {
    expect(nearestIndex([20, 40, 80], 57, true)).toBe(2);
    expect(nearestIndex([20, 40, 80], 56, true)).toBe(1);
    const last = { ti: SPEC.t_ms.length - 1, fi: SPEC.f.length - 1 };
    expect(stepCell(SPEC, last, "ArrowRight", true)).toEqual(last);
    expect(stepCell(SPEC, last, "ArrowDown", false)).toEqual(last);
    for (const k of ["ArrowLeft", "ArrowUp"]) expect(stepCell(SPEC, { ti: -1, fi: 0 }, k, false), k).toEqual({ ti: -1, fi: 0 });
    expect(stepCell(SPEC, last, "Tab", false)).toBeNull();
    expect(cellValue(SPEC, { ti: -1, fi: 3 })).toBe(SPEC.noise_db![3]);
  });
});
